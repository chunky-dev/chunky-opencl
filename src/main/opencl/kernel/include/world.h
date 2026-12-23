#ifndef CHUNKYCLPLUGIN_WORLD_H
#define CHUNKYCLPLUGIN_WORLD_H

#include "../opencl.h"
#include "rt.h"
#include "constants.h"
#include "primitives.h"
#include "block.h"
#include "features.h"
#include "water.h"
#include "utils.h"

// The blocks and the water of the world, see WorldTree.java. This must match the layout of the data there.

// The flags of a cell. The lowest bits are the type of the block, see block.h.
#define CELL_TYPE_MASK 0xF
#define CELL_SEE_THROUGH (1 << 4)
#define CELL_WATER (1 << 5)
#define CELL_WATER_FULL (1 << 6)

// The number of cells that a ray goes through at most.
#define WORLD_MAX_STEPS 1024

typedef struct {
    __global const int* data;
    __global const int* cells;
    __global const int* grid;
    int gridSizeX;
    int gridSizeZ;
    // The world is empty outside of these bounds.
    int3 min;
    int3 max;
    // The size of Chunky's octree, which is larger than the bounds.
    int size;
    // Do the entries of the nodes at the bottom have 32 bits?
    bool largeNodes;
} World;

World World_new(__global const int* data) {
    World world;
    world.data = data;
    world.min = (int3) (data[0], data[1], data[2]);
    world.max = (int3) (data[3], data[4], data[5]);
    world.cells = data + data[6];
    world.grid = data + data[7];
    world.gridSizeX = data[8];
    world.gridSizeZ = data[9];
    world.size = data[10];
    world.largeNodes = data[11] != 0;
    return world;
}

bool _World_inside(int3 position, int3 min, int3 max) {
    return position.x >= min.x && position.y >= min.y && position.z >= min.z &&
            position.x < max.x && position.y < max.y && position.z < max.z;
}

bool World_contains(World self, int3 position) {
    return _World_inside(position, self.min, self.max);
}

int _World_child(int3 position, int level) {
    int3 child = (position >> level) & 3;
    return child.y << 4 | child.z << 2 | child.x;
}

// The leaf at a position inside of the bounds: the number of the cell times 16, plus the logarithm of the size of the cube
// that is filled with it.
int World_leaf(World self, int3 position) {
    int3 cube = (position - self.min) >> 4;
    int entry = self.grid[(cube.y * self.gridSizeZ + cube.z) * self.gridSizeX + cube.x];
    if (entry >= 0) {
        return entry;
    }
    entry = self.data[(entry & 0x7FFFFFFF) + _World_child(position, 2)];
    if (entry >= 0) {
        return entry;
    }

    __global const int* node = self.data + (entry & 0x7FFFFFFF);
    int child = _World_child(position, 0);
    if (HAS_FEATURE(FEATURE_LARGE_WORLD_NODES) && self.largeNodes) {
        entry = node[child];
    } else {
        entry = (node[child >> 1] >> ((child & 1) << 4)) & 0xFFFF;
    }
    // The number of the cell times 2, plus the logarithm of the size.
    return (entry >> 1) << 4 | (entry & 1);
}

// The block (pointer into the block palette) that contains the water at a position, or 0.
int World_water(World self, int3 position) {
    return World_contains(self, position) ? self.cells[(World_leaf(self, position) >> 4) * 4 + 3] : 0;
}

// The bounds of Chunky's octree.
AABB World_octreeBounds(World self) {
    return AABB_new(0, self.size, 0, self.size, 0, self.size);
}

float3 _World_axisNormal(int axis, float sign) {
    return (float3) (axis == 0 ? sign : 0, axis == 1 ? sign : 0, axis == 2 ? sign : 0);
}

int _World_maxAxis(float3 v) {
    return v.x >= v.y && v.x >= v.z ? 0 : v.y >= v.z ? 1 : 2;
}

float _World_component(float3 v, int axis) {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

// Walk through the world until the ray hits a block or the surface of water. This does what Chunky's Octree.enterBlock (for
// the blocks and for the water) and Octree.exitWater do, in one walk.
//
// The ray starts inside of the block `ray.material`. A block is hit when the ray comes from a cell with a different material,
// the boundary between two cells of the same material is invisible. Only accepts hits that are closer than the one in
// `record`. Sets `record->prevBlock` and `record->block`.
//
// With `skipTransparent`, the ray goes on where the texture of a full block is transparent (like the holes in leaves).
// Without it that is a hit with a transparent color, after which the ray has to be traced again.
bool World_intersect(World self, image2d_array_t atlas, BlockPalette palette, MaterialPalette materialPalette,
        bool skipTransparent, Ray ray, IntersectionRecord* record, MaterialSample* sample) {
    float3 origin = ray.origin;
    // Zeros would need special cases.
    float3 direction = select(ray.direction, copysign((float3) (1e-12f), ray.direction), fabs(ray.direction) < 1e-12f);
    float3 invD = 1 / direction;
    int3 forward = direction > 0;

    // There is nothing outside of the bounds, but a ray that is in water has to find out where it leaves the water.
    bool inWater = BlockPalette_isWater(palette, ray.material);
    int3 boundsMin = inWater ? (int3) (0) : self.min;
    int3 boundsMax = inWater ? (int3) (self.size) : self.max;

    // The distance at which the ray enters the current cell, and the axis of the face that it enters through.
    float enter;
    int axis;
    // The distance that the ray has walked. This is a little bit behind that face, or somewhere in the cell.
    float t = 0;

    float3 nearT = (convert_float3(select(boundsMax, boundsMin, forward)) - origin) * invD;
    float3 farT = (convert_float3(select(boundsMin, boundsMax, forward)) - origin) * invD;
    enter = fmax(nearT.x, fmax(nearT.y, nearT.z));
    float leave = fmin(farT.x, fmin(farT.y, farT.z));
    if (enter > leave || leave <= 0) {
        return false;
    }
    if (enter > 0) {
        t = enter + OFFSET;
    }
    int3 position = clamp(convert_int3_rtn(origin + direction * (t + OFFSET)), boundsMin, boundsMax - 1);
    bool findEntry = true;

    int curBlock = ray.material;
    int curClass = BlockPalette_mediumClass(palette, curBlock);

    // The sides of a block in water and the sides of the water are in the same place. Chunky shows the block, so the water
    // has to be closer by more than the rounding error, which grows with the size of the numbers. If the ray hits water, the
    // walk goes on until it is this far behind the surface.
    float margin = OFFSET + 1.0e-6f * fmax(fabs(origin.x), fmax(fabs(origin.y), fabs(origin.z)));
    float waterDistance = -1;

    bool hit = false;
    for (int i = 0; i < WORLD_MAX_STEPS && t <= record->distance; i++) {
        if (!_World_inside(position, boundsMin, boundsMax)) {
            break;
        }
        if (findEntry) {
            nearT = (convert_float3(select(position + 1, position, forward)) - origin) * invD;
            axis = _World_maxAxis(nearT);
            enter = _World_component(nearT, axis);
            findEntry = false;
        }

        int cell = 0;
        int level = 0;
        if (!inWater || World_contains(self, position)) {
            int leaf = World_leaf(self, position);
            cell = leaf >> 4;
            level = leaf & 0xF;
        }

        // The material that the ray comes from.
        int prevBlock = curBlock;
        int prevClass = curClass;
        curBlock = 0;
        curClass = 0;

        if (cell != 0 || inWater) {
            __global const int* data = self.cells + cell * 4;
            int flags = data[0];
            float side = _World_component(direction, axis) > 0 ? -1.0f : 1.0f;
            float3 cellOrigin = convert_float3(position);

            if (HAS_BLOCK_TYPE(BLOCK_TYPE_WATER) && waterDistance < 0) {
                float distance = record->distance * (1 - 1.0e-6f) - margin;
                float3 normal;
                int material;
                bool waterHit = false;
                if (inWater && !(flags & CELL_WATER)) {
                    // This cell has no water: the ray leaves the water at the boundary of the cell.
                    float boundary = i == 0 ? t : enter;
                    waterHit = boundary < distance;
                    distance = boundary;
                    normal = i == 0 ? -ray.direction : _World_axisNormal(axis, side);
                    material = BlockPalette_boundaryMaterial(palette, ray.material);
                } else if (inWater && !(flags & CELL_WATER_FULL)) {
                    // Chunky's WaterModel.intersectTop reads the corner heights from the wrong bits of the block data, so the
                    // surface of the water is flat (at the height of level 0) when it is seen from below.
                    level = 0;
                    waterHit = Water_intersectTop(origin - cellOrigin, direction, &distance, &normal);
                    material = BlockPalette_exitMaterial(palette, data[3]);
                } else if (!inWater && (flags & CELL_WATER)) {
                    level = 0;
                    waterHit = Water_intersect(palette.blockPalette[data[3] + 1], origin - cellOrigin, direction, &distance, &normal);
                    material = BlockPalette_enterMaterial(palette, data[3]);
                }
                if (waterHit) {
                    waterDistance = fmax(distance, 0.0f);
                    record->distance = waterDistance * (1 + 1.0e-6f) + margin;
                    record->normal = normal;
                    record->material = material;
                    record->coloring = COLORING_WHITE;
                    record->prevBlock = inWater || i == 0 ? ray.material : 0;
                    record->block = inWater ? 0 : data[3];
                    hit = true;
                }
            }

            int type = flags & CELL_TYPE_MASK;
            if (type != BLOCK_TYPE_INVISIBLE) {
                int block = data[1];
                bool blockHit = false;
                if (type == BLOCK_TYPE_CUBE) {
                    curBlock = block;
                    curClass = data[2];
                    if (curClass != prevClass && enter < record->distance) {
                        int material = palette.blockPalette[block + 1];
                        float2 texCoord = Cube_texCoord(axis, side < 0, origin + direction * enter - cellOrigin);
                        blockHit = !(skipTransparent && !inWater && (flags & CELL_SEE_THROUGH) &&
                                Material_alpha(materialPalette, material, atlas, texCoord) < EPS &&
                                BlockPalette_ior(palette, block) == BlockPalette_ior(palette, prevBlock));
                        if (blockHit) {
                            record->distance = fmax(enter, 0.0f);
                            record->normal = _World_axisNormal(axis, side);
                            record->texCoord = texCoord;
                            record->material = material;
                            record->coloring = COLORING_FULL_BLOCK;
                            record->prevBlock = prevBlock;
                        }
                    }
                } else {
                    // Leaves of the tree can be larger than one block when the blocks in a region are identical. Blocks with a
                    // model have to be intersected one block at a time, like Chunky does (Ray.exitBlock).
                    level = 0;
                    // A ray that is inside of the block continues from where it is, or it would find the same face again and
                    // again.
                    bool inside = block == prevBlock;
                    float start = inside ? t : 0.0f;
                    IntersectionRecord modelRecord = *record;
                    modelRecord.distance -= start;
                    modelRecord.prevBlock = prevBlock;
                    if (BlockPalette_intersectModel(palette, atlas, materialPalette, block, position, ray, start, &modelRecord, sample)) {
                        if (inside) {
                            // A ray that is already inside of the block is not hit by it. Chunky moves the ray to the point
                            // where it would have hit the block and keeps considering it to be inside of the block.
                            curBlock = block;
                            curClass = data[2];
                            t = start + fmax(modelRecord.distance, 0.0f) + OFFSET;
                            int3 next = convert_int3_rtn(origin + direction * (t + OFFSET));
                            findEntry = next.x != position.x || next.y != position.y || next.z != position.z;
                            position = next;
                            continue;
                        }
                        *record = modelRecord;
                        blockHit = true;
                    }
                    // Otherwise, the ray left the block. Chunky considers the ray to be in air.
                }
                if (blockHit) {
                    if (inWater && BlockPalette_isAir(palette, record->prevBlock)) {
                        record->prevBlock = ray.material;
                    }
                    record->block = block;
                    return true;
                }
            }
        }

        // Go to the next cell.
        int3 low = position & -(1 << level);
        int3 high = low + (1 << level);
        farT = (convert_float3(select(low, high, forward)) - origin) * invD;
        axis = farT.x <= farT.y && farT.x <= farT.z ? 0 : farT.y <= farT.z ? 1 : 2;
        enter = _World_component(farT, axis);
        t = enter + OFFSET;
        int3 next = clamp(convert_int3_rtn(origin + direction * enter), low, high - 1);
        int3 behind = select(low - 1, high, forward);
        position = (int3) (axis == 0 ? behind.x : next.x, axis == 1 ? behind.y : next.y, axis == 2 ? behind.z : next.z);
    }

    if (hit) {
        record->distance = waterDistance;
    }
    return hit;
}

#endif
