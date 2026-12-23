#ifndef CHUNKYCLPLUGIN_OCTREE_H
#define CHUNKYCLPLUGIN_OCTREE_H

#include "../opencl.h"
#include "rt.h"
#include "constants.h"
#include "primitives.h"
#include "block.h"
#include "utils.h"

// The number of times that a walk may find the same cell again, because floats cannot move the ray past the face that
// it left the cell through, before it is moved to the cell behind that face. See AABB_coordinateBehind.
#define WALK_STUCK_LIMIT 3

typedef struct {
    __global const int* treeData;
    AABB bounds;
    int depth;
} Octree;

Octree Octree_create(__global const int* treeData, int depth) {
    Octree octree;
    octree.treeData = treeData;
    octree.depth = depth;
    octree.bounds = AABB_new(0, 1<<depth, 0, 1<<depth, 0, 1<<depth);
    return octree;
}

int Octree_get(Octree* self, int x, int y, int z) {
    int3 bp = (int3) (x, y, z);

    // Check inbounds
    int3 lv = bp >> self->depth;
    if ((lv.x != 0) | (lv.y != 0) | (lv.z != 0))
        return 0;

    int level = self->depth;
    int data = self->treeData[0];
    while (data > 0) {
        level--;
        lv = 1 & (bp >> level);
        data = self->treeData[data + ((lv.x << 2) | (lv.y << 1) | lv.z)];
    }
    return -data;
}

// March a ray through the octree, like Chunky's Octree.enterBlock. The ray is hit by a block if it enters the cell of the
// block from a cell with a different material (the boundary between two cells of the same material is invisible).
// The ray starts inside the block `ray.material`. Sets `record->prevBlock` and `record->block` if there is a hit.
bool Octree_octreeIntersect(Octree self, image2d_array_t atlas, BlockPalette palette, MaterialPalette materialPalette, int drawDepth, Ray ray, IntersectionRecord* record, MaterialSample* sample) {
    float distMarch = 0;

    float3 invD = 1 / ray.direction;
    float3 offsetD = ray.direction * OFFSET;

    int depth = self.depth;

    int curBlock = ray.material;
    int curClass = BlockPalette_mediumClass(palette, curBlock);

    // Check if we are in bounds
    if (!AABB_inside(self.bounds, ray.origin)) {
        // Attempt to intersect with the octree
        float dist = AABB_quick_intersect(self.bounds, ray.origin, invD);
        if (isnan(dist) || dist < 0) {
            return false;
        } else {
            distMarch += dist + OFFSET;
        }
    }

    // The axis and the coordinate of the cell that the ray entered when it left the previous cell (-1: unknown).
    int nextAxis = -1;
    int nextCoordinate = 0;
    int3 lastCell = (int3) (-1);
    int stuck = 0;

    for (int i = 0; i < drawDepth; i++) {
        if (distMarch > record->distance) {
            // There's already been a closer intersection!
            return false;
        }

        float3 pos = ray.origin + ray.direction * distMarch;
        int3 bp = intFloorFloat3(pos + offsetD);
        stuck = (bp.x == lastCell.x && bp.y == lastCell.y && bp.z == lastCell.z) ? stuck + 1 : 0;
        lastCell = bp;
        if (stuck >= WALK_STUCK_LIMIT) {
            bp = int3_advance(bp, nextAxis, nextCoordinate, ray.direction);
        }
        nextAxis = -1;

        // Check inbounds
        int3 lv = bp >> depth;
        if (lv.x != 0 || lv.y != 0 || lv.z != 0) {
            return false;
        }

        // Read the octree with depth
        int level = depth;
        int data = self.treeData[0];
        while (data > 0) {
            level--;
            lv = 1 & (bp >> level);
            data = self.treeData[data + ((lv.x << 2) | (lv.y << 1) | lv.z)];
        }
        data = -data;
        lv = bp >> level;

        int prevBlock = curBlock;
        int prevClass = curClass;
        int type = BlockPalette_type(palette, data);

        // Leaves of the octree can be larger than one block when the blocks in a region are identical. Blocks with a
        // model have to be intersected one block at a time, like Chunky does (Ray.exitBlock).
        bool singleBlock = false;

        if (type == BLOCK_TYPE_AABB_MODEL || type == BLOCK_TYPE_QUAD_MODEL || type == BLOCK_TYPE_LIGHT ||
                type == BLOCK_TYPE_WATER || type == BLOCK_TYPE_LAVA || type == BLOCK_TYPE_SPECIAL_MODEL) {
            singleBlock = true;
            // Blocks with a model are intersected locally. A ray that is inside of the block continues from where it is,
            // or it would find the same face again and again.
            float start = data == prevBlock ? distMarch : 0.0f;
            IntersectionRecord modelRecord = *record;
            modelRecord.distance -= start;
            modelRecord.prevBlock = prevBlock;
            MaterialSample modelSample = *sample;
            if (BlockPalette_intersectModel(palette, atlas, materialPalette, data, bp, ray, start, &modelRecord, &modelSample)) {
                if (data != prevBlock) {
                    *record = modelRecord;
                    *sample = modelSample;
                    record->block = data;
                    return true;
                }
                // A ray that is already inside of the block is not hit by it. Chunky moves the ray to the point where
                // it would have hit the block and keeps considering it to be inside of the block.
                curBlock = data;
                curClass = BlockPalette_mediumClass(palette, data);
                distMarch = start + fmax(modelRecord.distance, 0.0f) + OFFSET;
                continue;
            }
            // The ray left the block. Chunky considers the ray to be in air.
            curBlock = 0;
            curClass = 0;
        } else if (type == BLOCK_TYPE_CUBE) {
            curBlock = data;
            curClass = BlockPalette_mediumClass(palette, data);
            if (curClass != prevClass &&
                BlockPalette_intersectCube(palette, atlas, materialPalette, data, bp, ray, record, sample)) {
                record->prevBlock = prevBlock;
                record->block = data;
                return true;
            }
        } else {
            curBlock = 0;
            curClass = 0;
        }

        // Exit the current leaf (or block)
        AABB box;
        if (singleBlock) {
            box = AABB_new(bp.x, bp.x + 1, bp.y, bp.y + 1, bp.z, bp.z + 1);
        } else {
            box = AABB_new(lv.x << level, (lv.x + 1) << level,
                           lv.y << level, (lv.y + 1) << level,
                           lv.z << level, (lv.z + 1) << level);
        }
        int axis;
        distMarch += AABB_exit(box, pos + offsetD, invD, &axis) + OFFSET;
        nextAxis = axis;
        nextCoordinate = AABB_coordinateBehind(box, ray.direction, axis);
    }
    return false;
}

// The face through which a ray leaves a box, as a normal that faces against the ray.
float AABB_exitWithNormal(AABB self, float3 origin, float3 invD, float3* normal, int* axis) {
    float3 minVals = (float3) (self.xmin, self.ymin, self.zmin);
    float3 maxVals = (float3) (self.xmax, self.ymax, self.zmax);

    float3 t1s = (minVals - origin) * invD;
    float3 t2s = (maxVals - origin) * invD;

    float3 tmaxs = fmax(t1s, t2s);
    tmaxs = select(tmaxs, (float3) (INFINITY), isnan(tmaxs));
    float t = fmin(tmaxs.x, fmin(tmaxs.y, tmaxs.z));
    if (tmaxs.x <= tmaxs.y && tmaxs.x <= tmaxs.z) {
        *normal = (float3) (invD.x > 0 ? -1 : 1, 0, 0);
        *axis = 0;
    } else if (tmaxs.y <= tmaxs.z) {
        *normal = (float3) (0, invD.y > 0 ? -1 : 1, 0);
        *axis = 1;
    } else {
        *normal = (float3) (0, 0, invD.z > 0 ? -1 : 1);
        *axis = 2;
    }
    return t;
}

// Like Chunky's Octree.exitWater: march a ray that is inside of water through the water octree until it leaves the
// water, which is at the surface of the water or at the boundary with a cell without water. The ray starts inside the
// block `ray.material`. This only accepts hits that are closer than `record->distance` (by a margin).
bool Octree_exitWater(Octree self, BlockPalette palette, int drawDepth, Ray ray, IntersectionRecord* record, MaterialSample* sample) {
    float distMarch = 0;

    float3 invD = 1 / ray.direction;
    float3 offsetD = ray.direction * OFFSET;

    int depth = self.depth;
    float3 normal = -ray.direction;

    if (!AABB_inside(self.bounds, ray.origin)) {
        float dist = AABB_quick_intersect(self.bounds, ray.origin, invD);
        if (isnan(dist) || dist < 0) {
            return false;
        } else {
            distMarch += dist + OFFSET;
        }
    }

    // See AABB_coordinateBehind.
    int nextAxis = -1;
    int nextCoordinate = 0;
    int3 lastCell = (int3) (-1);
    int stuck = 0;

    for (int i = 0; i < drawDepth; i++) {
        float limit = record->distance - OFFSET;
        if (distMarch > limit) {
            return false;
        }

        float3 pos = ray.origin + ray.direction * distMarch;
        int3 bp = intFloorFloat3(pos + offsetD);
        stuck = (bp.x == lastCell.x && bp.y == lastCell.y && bp.z == lastCell.z) ? stuck + 1 : 0;
        lastCell = bp;
        if (stuck >= WALK_STUCK_LIMIT) {
            bp = int3_advance(bp, nextAxis, nextCoordinate, ray.direction);
        }
        nextAxis = -1;

        int3 lv = bp >> depth;
        if (lv.x != 0 || lv.y != 0 || lv.z != 0) {
            return false;
        }

        int level = depth;
        int data = self.treeData[0];
        while (data > 0) {
            level--;
            lv = 1 & (bp >> level);
            data = self.treeData[data + ((lv.x << 2) | (lv.y << 1) | lv.z)];
        }
        data = -data;
        lv = bp >> level;

        int type = BlockPalette_type(palette, data);
        if (type != BLOCK_TYPE_WATER) {
            // This cell has no water: the ray leaves the water at the boundary of the cell.
            float distance = fmax(distMarch, 0.0f);
            if (distance >= limit) {
                return false;
            }
            record->distance = distance;
            record->normal = normal;
            record->texCoord = (float2) (0, 0);
            record->material = BlockPalette_boundaryMaterial(palette, ray.material);
            record->prevBlock = ray.material;
            record->block = 0;
            sample->color = (float4) (1, 1, 1, 1);
            return true;
        }

        int waterData = palette.blockPalette[data + 1];
        AABB box;
        if (!Water_isFull(waterData)) {
            // Test if the ray hits the surface of the water in this block. If not, it continues to the next block.
            float t = limit;
            float3 surfaceNormal;
            // Chunky's WaterModel.intersectTop reads the corner heights from the wrong bits of the block data, so the
            // surface of the water is flat (at the height of level 0) when it is seen from below.
            if (Water_intersect(0, true, ray.origin - int3toFloat3(bp), ray.direction, &t, &surfaceNormal)) {
                record->distance = fmax(t, 0.0f);
                record->normal = surfaceNormal;
                record->texCoord = (float2) (0, 0);
                record->material = BlockPalette_exitMaterial(palette, data);
                record->prevBlock = ray.material;
                record->block = 0;
                sample->color = (float4) (1, 1, 1, 1);
                return true;
            }
            box = AABB_new(bp.x, bp.x + 1, bp.y, bp.y + 1, bp.z, bp.z + 1);
        } else {
            box = AABB_new(lv.x << level, (lv.x + 1) << level,
                           lv.y << level, (lv.y + 1) << level,
                           lv.z << level, (lv.z + 1) << level);
        }
        int axis;
        distMarch += AABB_exitWithNormal(box, pos + offsetD, invD, &normal, &axis) + OFFSET;
        nextAxis = axis;
        nextCoordinate = AABB_coordinateBehind(box, ray.direction, axis);
    }
    return false;
}

#endif
