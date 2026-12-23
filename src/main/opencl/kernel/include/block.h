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
#define BLOCK_TYPE_SPECIAL_MODEL 7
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

    Material material = Material_get(materialPalette, modelPointer);
    Material_sampleBlock(material, atlas, tempRecord.texCoord, sample);
    *record = tempRecord;
    return true;
}

// Intersect a block that Chunky draws with code of its own. Its model is a list of quads with special rules, see
// SpecialBlockModel.java. Sets `record->prevBlock` if the ray counts as being inside of the block after a reflection.
__attribute__((noinline))
bool BlockPalette_intersectSpecialModel(BlockPalette self, image2d_array_t atlas, MaterialPalette materialPalette, int block, int3 blockPosition, Ray ray, IntersectionRecord* record, MaterialSample* sample) {
    int modelPointer = self.blockPalette[block + 1];
    int quads = self.quadModels[modelPointer];

    bool hit = false;
    float4 coreColor = (float4) (0);
    float coreDistance = record->distance;
    int glowHits = 0;
    bool glow = false;

    for (int i = 0; i < quads; i++) {
        Quad q = Quad_new(self.quadModels, modelPointer + 1 + i * QUAD_SIZE);
        bool core = (q.flags & QUAD_CORE) != 0;

        float distance;
        float3 normal;
        float2 texCoord;
        if (!Quad_hit(q, ray, blockPosition, self.animationTime, core ? coreDistance : record->distance, &distance, &normal, &texCoord)) {
            continue;
        }
        if (q.flags & QUAD_GLOW) {
            // The glow is a box around the torch that is only visible from the inside, so a ray sees its far side.
            bool behind = dot(ray.direction, cross(q.xv, q.yv)) > 0;
            glowHits += behind ? -1 : 1;
            if (behind) {
                continue;
            }
        }

        Material material = Material_get(materialPalette, q.material);
        MaterialSample quadSample = *sample;
        if (material.flags & MATERIAL_FLAG_KEEP_COLOR) {
            // The surface of water in a cauldron has the color of what is behind it.
            if (!hit) {
                continue;
            }
        } else if (q.flags & QUAD_SHOW_TRANSPARENT) {
            Material_sampleBlock(material, atlas, texCoord, &quadSample);
        } else if (!Material_sample(material, atlas, texCoord, &quadSample)) {
            continue;
        }

        if (core) {
            coreColor = quadSample.color;
            coreDistance = distance;
            continue;
        }

        *sample = quadSample;
        record->distance = distance;
        record->normal = normal;
        record->texCoord = texCoord;
        record->material = q.material;
        if (q.flags & QUAD_CONTENT) {
            record->prevBlock = block;
        }
        glow = (q.flags & QUAD_GLOW) != 0;
        hit = true;
    }

    // Rays that start inside of the glow (for example on the torch) are not hit by it.
    if (!hit || (glow && (glowHits & 1))) {
        return false;
    }
    if (coreColor.w > 0) {
        // The core is visible through the shell, but it is not a surface of its own (ColorUtil.overlayColor).
        float4 shell = sample->color;
        float behind = (1 - shell.w) * coreColor.w;
        float alpha = behind + shell.w;
        sample->color = (float4) ((behind * coreColor.xyz + shell.w * shell.xyz) / alpha, alpha);
    }
    return true;
}

// Intersect a block that has a model (a block that is not a full cube) at the given position. `start` is where on the ray
// the test starts, the distance in `record` is measured from there.
bool BlockPalette_intersectModel(BlockPalette self, image2d_array_t atlas, MaterialPalette materialPalette, int block, int3 blockPosition, Ray ray, float start, IntersectionRecord* record, MaterialSample* sample) {
    int modelType = self.blockPalette[block + 0];
    int modelPointer = self.blockPalette[block + 1];

    bool hit = false;
    Ray tempRay = ray;
    tempRay.origin = ray.origin - int3toFloat3(blockPosition) + ray.direction * start;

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
        case BLOCK_TYPE_SPECIAL_MODEL:
            return BlockPalette_intersectSpecialModel(self, atlas, materialPalette, block, blockPosition, tempRay, record, sample);
        case BLOCK_TYPE_LIGHT: {
            if (!(ray.flags & RAY_PREVIEW)) {
                if (ray.flags & RAY_HIDE_LIGHT) {
                    return false;
                }
                // The light is a box in the middle of the block, which has to be ahead of the ray.
                AABB box = AABB_new(0.125, 0.875, 0.125, 0.875, 0.125, 0.875);
                float3 invDir = 1 / tempRay.direction;
                int axis;
                if (isnan(AABB_quick_intersect(box, tempRay.origin, invDir)) || AABB_exit(box, tempRay.origin, invDir, &axis) < 0) {
                    return false;
                }
            }
            // Like in Chunky, a ray that hits the box ends where it enters the block.
            IntersectionRecord tempRecord = *record;
            if (!AABB_full_intersect(AABB_new(0, 1, 0, 1, 0, 1), tempRay, &tempRecord)) {
                return false;
            }
            tempRecord.distance = fmax(tempRecord.distance, 0.0f);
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
