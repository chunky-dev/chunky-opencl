// This includes stuff regarding blocks and block palettes

#ifndef CHUNKYCLPLUGIN_BLOCK_H
#define CHUNKYCLPLUGIN_BLOCK_H

#include "../opencl.h"
#include "rt.h"
#include "utils.h"
#include "constants.h"
#include "textureAtlas.h"
#include "material.h"
#include "primitives.h"
#include "water.h"

typedef struct {
    __global const int* blockPalette;
    __global const int* quadModels;
    __global const int* aabbModels;
    MaterialPalette* materialPalette;
    float animationTime;  // Scene.getAnimationTime(), selects the frame of animated textures
} BlockPalette;

BlockPalette BlockPalette_new(__global const int* blockPalette, __global const int* quadModels, __global const int* aabbModels, MaterialPalette* materialPalette) {
    BlockPalette p;
    p.blockPalette = blockPalette;
    p.quadModels = quadModels;
    p.aabbModels = aabbModels;
    p.materialPalette = materialPalette;
    p.animationTime = 0;
    return p;
}

// The layout of a block in the block palette. Must match PackedBlock.java.
#define BLOCK_TYPE_INVISIBLE 0
#define BLOCK_TYPE_CUBE 1
#define BLOCK_TYPE_AABB_MODEL 2
#define BLOCK_TYPE_QUAD_MODEL 3
#define BLOCK_TYPE_LIGHT 4
#define BLOCK_TYPE_WATER 5
#define BLOCK_TYPE_LAVA 6
#define BLOCK_MEDIUM_REFRACTIVE 1
#define BLOCK_MEDIUM_WATER 2

// Octree value that does not represent a real block.
#define BLOCK_ANY_TYPE 0x7FFFFFFE

int BlockPalette_type(BlockPalette self, int block) {
    if (block == BLOCK_ANY_TYPE) return BLOCK_TYPE_INVISIBLE;
    return self.blockPalette[block + 0];
}

// Two blocks with the same medium class are the same material: rays do not hit the boundary between them.
int BlockPalette_mediumClass(BlockPalette self, int block) {
    if (block == BLOCK_ANY_TYPE) return 0;
    return self.blockPalette[block + 2];
}

int BlockPalette_mediumFlags(BlockPalette self, int block) {
    if (block == BLOCK_ANY_TYPE) return 0;
    return self.blockPalette[block + 3];
}

float BlockPalette_ior(BlockPalette self, int block) {
    if (block == BLOCK_ANY_TYPE) block = 0;
    return as_float(self.blockPalette[block + 4]);
}

// Fluids have two materials: the surface seen from outside the fluid and the surface seen from inside of it.
int BlockPalette_enterMaterial(BlockPalette self, int block) {
    return self.blockPalette[block + 6];
}

int BlockPalette_exitMaterial(BlockPalette self, int block) {
    return self.blockPalette[block + 7];
}

// The material for a ray that leaves water at the boundary of the water octree instead of at the surface.
int BlockPalette_boundaryMaterial(BlockPalette self, int block) {
    return self.blockPalette[block + 5];
}

bool BlockPalette_isWater(BlockPalette self, int block) {
    return (BlockPalette_mediumFlags(self, block) & BLOCK_MEDIUM_WATER) != 0;
}

// Chunky compares the material of a ray with Air to decide if it is in the open. Invisible blocks count as air.
bool BlockPalette_isAir(BlockPalette self, int block) {
    return BlockPalette_mediumClass(self, block) == 0;
}

// Intersect a block that is a full cube at the given position. This is called when a ray enters the cell of the block
// from a cell of a different material, so the ray hits the face that it enters through. The texture is allowed to be
// transparent.
bool BlockPalette_intersectCube(BlockPalette self, image2d_array_t atlas, MaterialPalette materialPalette, int block, int3 blockPosition, Ray ray, IntersectionRecord* record, MaterialSample* sample) {
    int modelPointer = self.blockPalette[block + 1];

    Ray tempRay = ray;
    tempRay.origin = ray.origin - int3toFloat3(blockPosition);

    IntersectionRecord tempRecord = *record;
    AABB box = AABB_new(0, 1, 0, 1, 0, 1);
    if (!AABB_full_intersect(box, tempRay, &tempRecord)) {
        return false;
    }
    tempRecord.distance = fmax(tempRecord.distance, 0.0f);
    tempRecord.material = modelPointer;

    if (tempRecord.normal.x > 0 || tempRecord.normal.z < 0) {
        tempRecord.texCoord.x = 1 - tempRecord.texCoord.x;
    }
    if (tempRecord.normal.y > 0) {
        tempRecord.texCoord.y = 1 - tempRecord.texCoord.y;
    }

    Material material = Material_get(materialPalette, modelPointer);
    Material_sampleBlock(material, atlas, tempRecord.texCoord, sample);
    *record = tempRecord;
    return true;
}

// Intersect a block that has a model (a block that is not a full cube) at the given position.
bool BlockPalette_intersectModel(BlockPalette self, image2d_array_t atlas, MaterialPalette materialPalette, int block, int3 blockPosition, Ray ray, IntersectionRecord* record, MaterialSample* sample) {
    int modelType = self.blockPalette[block + 0];
    int modelPointer = self.blockPalette[block + 1];

    bool hit = false;
    Ray tempRay = ray;
    tempRay.origin = ray.origin - int3toFloat3(blockPosition);

    switch (modelType) {
        default:
            return false;
        case BLOCK_TYPE_WATER:
        case BLOCK_TYPE_LAVA: {
            // Water, and lava that is not a full block, have the same shape (modelPointer is the water data).
            float t = record->distance;
            float3 normal;
            if (!Water_intersect(modelPointer, false, tempRay.origin, tempRay.direction, &t, &normal)) {
                return false;
            }
            int material = BlockPalette_enterMaterial(self, block);
            float2 uv = (float2) (0, 0);
            if (modelType == BLOCK_TYPE_LAVA) {
                float3 p = tempRay.origin + tempRay.direction * t;
                p -= floor(p);
                if (fabs(normal.x) > 0.5f && fabs(normal.y) < 0.5f) {
                    uv = (float2) (p.z, p.y);
                } else if (fabs(normal.z) > 0.5f && fabs(normal.y) < 0.5f) {
                    uv = (float2) (normal.z < 0 ? 1 - p.x : p.x, p.y);
                } else if (normal.y > 0) {
                    // Chunky maps the texture on the barycentric coordinates of the top triangles.
                    uv = (float2) (1 - p.z, 1 - p.x);
                } else {
                    uv = (float2) (p.x, p.z);
                }
                Material_sampleBlock(Material_get(materialPalette, material), atlas, uv, sample);
            } else {
                // The color of water depends on settings and the biome, it is filled in when the hit is accepted.
                sample->color = (float4) (1, 1, 1, 1);
            }
            record->distance = fmax(t, 0.0f);
            record->normal = normal;
            record->texCoord = uv;
            record->material = material;
            return true;
        }
        case BLOCK_TYPE_AABB_MODEL: {
            int boxes = self.aabbModels[modelPointer];
            for (int i = 0; i < boxes; i++) {
                int offset = modelPointer + 1 + i * TEX_AABB_SIZE;
                TexturedAABB box = TexturedAABB_new(self.aabbModels, offset);
                hit |= TexturedAABB_intersect(box, atlas, materialPalette, tempRay, record, sample);
            }
            return hit;
        }
        case BLOCK_TYPE_QUAD_MODEL: {
            int quads = self.quadModels[modelPointer];
            for (int i = 0; i < quads; i++) {
                int offset = modelPointer + 1 + i * QUAD_SIZE;
                Quad q = Quad_new(self.quadModels, offset);
                hit |= Quad_intersect(q, atlas, materialPalette, tempRay, blockPosition, self.animationTime, record, sample);
            }
            return hit;
        }
        case BLOCK_TYPE_LIGHT: {
            IntersectionRecord tempRecord = *record;
            if (ray.flags & RAY_PREVIEW) {
                AABB box = AABB_new(0, 1, 0, 1, 0, 1);
                hit = AABB_full_intersect(box, tempRay, &tempRecord);
            } else if (ray.flags & RAY_HIDE_LIGHT) {
                return false;
            } else {
                AABB box = AABB_new(0.125, 0.875, 0.125, 0.875, 0.125, 0.875);
                hit = AABB_full_intersect(box, tempRay, &tempRecord);
            }
            if (!hit) {
                return false;
            }
            tempRecord.material = modelPointer;

            // Only write to the output sample if this is actually a hit.
            MaterialSample lightSample;
            Material material = Material_get(materialPalette, modelPointer);
            if (!Material_sample(material, atlas, tempRecord.texCoord, &lightSample)) {
                return false;
            }
            if (!(ray.flags & RAY_PREVIEW)) {
                if (material.emittance < EPS) {
                    return false;
                }
                // Light blocks render as white boxes.
                lightSample.color = (float4) (1, 1, 1, 1);
            }
            *sample = lightSample;
            *record = tempRecord;
            return true;
        }
    }
}

#endif
