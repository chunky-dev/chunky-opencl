#ifndef CHUNKYCL_KERNEL_H
#define CHUNKYCL_KERNEL_H

#include "../opencl.h"
#include "rt.h"
#include "world.h"
#include "block.h"
#include "constants.h"
#include "features.h"
#include "bvh.h"
#include "sky.h"
#include "settings.h"
#include "biomes.h"
#include "water.h"
#include "clouds.h"


typedef struct {
    World world;
    Bvh worldBvh;
    Bvh actorBvh;
    BlockPalette blockPalette;
    MaterialPalette materialPalette;
    __global const int* biomeData;
    Settings settings;
} Scene;

Scene Scene_new(
        __global const int* worldData,
        __global const int* bPalette,
        __global const int* quadModels,
        __global const int* aabbModels,
        __global const int* worldBvhData,
        __global const int* actorBvhData,
        __global const int* bvhTrigs,
        __global const int* matPalette,
        __global const int* settingsData,
        __global const int* biomeData
) {
    Scene scene;
    scene.settings = Settings_new(settingsData);
    scene.world = World_new(worldData);
    scene.worldBvh = Bvh_new(worldBvhData, bvhTrigs);
    scene.actorBvh = Bvh_new(actorBvhData, bvhTrigs);
    scene.blockPalette = BlockPalette_new(bPalette, quadModels, aabbModels, scene.settings.animationTime);
    scene.materialPalette = MaterialPalette_new(matPalette);
    scene.biomeData = biomeData;
    return scene;
}

// Find the closest intersection of a ray with the scene. The ray is inside the block `ray.material`. This follows
// Chunky's Scene.intersect and Scene.worldIntersection. The sample is filled in with the color of the surface that was
// hit, including biome tints, and `record->geomNormal` is set.
bool closestIntersect(Scene self, image2d_array_t atlas, Ray ray, IntersectionRecord* record, MaterialSample* sample, Material* mat) {
    IntersectionRecord tempRecord = *record;
    // Entities do not change the medium of the ray. The world overrides this if it finds a closer hit.
    tempRecord.prevBlock = ray.material;
    tempRecord.block = ray.material;

    bool hit = false;
    if (HAS_FEATURE(FEATURE_ENTITIES)) {
        // The two BVHs are walked in a loop, so that the (large) traversal code is only compiled once.
        for (int i = 0; i < 2; i++) {
            hit |= Bvh_intersect(i == 0 ? self.worldBvh : self.actorBvh, atlas, self.materialPalette, ray, &tempRecord);
        }
    }

    // The fog depends on how far the ray went through air, so it has to know about every block that the ray goes through.
    bool skipTransparent = !HAS_FEATURE(FEATURE_FOG) || self.settings.fogMode == 0;
    hit |= World_intersect(self.world, atlas, self.blockPalette, self.materialPalette, skipTransparent, ray, &tempRecord, sample);

    // Clouds are opaque white boxes in a layer that is a few blocks thick. They do not change the medium of the ray.
    bool cloudHit = false;
    bool planeHit = false;
    if (HAS_FEATURE(FEATURE_CLOUDS) && (self.settings.flags & FLAG_CLOUDS)) {
        float t;
        float3 cloudNormal;
        if (Clouds_intersect(self.settings, ray.origin, ray.direction, HUGE_VALF, &t, &cloudNormal) &&
                t < tempRecord.distance) {
            // Clouds near the horizon are so far away that floats are less precise than OFFSET. The hit has to be in front of
            // the cloud, or the next ray starts inside of it.
            float along = -dot(cloudNormal, ray.direction);
            if (along > 0) {
                float margin = OFFSET + 1.0e-6f * (fabs(dot(cloudNormal, ray.origin)) + t * along);
                t = fmax(t - margin / along, 0.0f);
            }
            tempRecord.distance = t;
            tempRecord.normal = cloudNormal;
            tempRecord.prevBlock = ray.material;
            tempRecord.block = ray.material;
            cloudHit = true;
            hit = true;
        }
    }

    // The water plane (Chunky's "water world" mode) is an infinite water surface.
    if (HAS_FEATURE(FEATURE_WATER_PLANE) && (self.settings.flags & FLAG_WATER_PLANE)) {
        float t = (self.settings.waterPlaneHeight - ray.origin.y) / ray.direction.y;
        // Unless the plane is clipped, it is hidden inside of loaded chunks.
        if (t > 0 && t < tempRecord.distance &&
                !((self.settings.flags & FLAG_WATER_PLANE_CLIP) &&
                  Biomes_isLoaded(self.biomeData, ray.origin + ray.direction * t))) {
            tempRecord.distance = t;
            tempRecord.prevBlock = ray.material;
            cloudHit = false;
            planeHit = true;
            if (ray.direction.y < 0) {
                // From above: the ray enters the water.
                tempRecord.normal = (float3) (0, 1, 0);
                tempRecord.block = self.settings.waterBlock;
                tempRecord.material = BlockPalette_enterMaterial(self.blockPalette, self.settings.waterBlock);
            } else {
                // From below: the ray leaves the water.
                tempRecord.normal = (float3) (0, -1, 0);
                tempRecord.block = 0;
                tempRecord.material = BlockPalette_exitMaterial(self.blockPalette, self.settings.waterBlock);
            }
            hit = true;
        }
    }

    if (!hit) {
        return false;
    }

    *record = tempRecord;
    record->geomNormal = record->normal;
    if (cloudHit) {
        // The cloud material is a plain white diffuse surface.
        mat->flags = MATERIAL_FLAG_OPAQUE;
        mat->tint = TINT_NONE;
        mat->textureSize = 0;
        mat->color = 0xFFFFFFFF;
        mat->emittance = 0;
        mat->specular = 0;
        mat->metalness = 0;
        mat->roughness = 0;
        mat->ior = 1.000293f;
        mat->tintColor = (float3) (1, 1, 1);
        Material_fillSample(*mat, sample);
        sample->color = (float4) (1, 1, 1, 1);
        return true;
    }
    *mat = Material_get(self.materialPalette, record->material);
    Material_fillSample(*mat, sample);
    if (planeHit || record->coloring == COLORING_WHITE) {
        sample->color = (float4) (1, 1, 1, 1);
    } else if (record->coloring != COLORING_DONE) {
        sample->color = Material_color(*mat, atlas, record->texCoord, record->coloring == COLORING_FULL_BLOCK);
    }

    // Biome tints depend on the block that was hit, which is found just behind the surface.
    float3 hitPosition = ray.origin + ray.direction * record->distance;
    float3 tintPosition = hitPosition + ray.direction * OFFSET;
    if ((HAS_BLOCK_TYPE(BLOCK_TYPE_WATER) || HAS_BLOCK_TYPE(BLOCK_TYPE_SPECIAL_MODEL)) && (mat->flags & MATERIAL_FLAG_WATER)) {
        Water_applySurface(self.settings, *mat, self.biomeData, tintPosition, sample);
        bool cauldron = (mat->flags & MATERIAL_FLAG_KEEP_COLOR) != 0;
        if (cauldron) {
            record->block = self.settings.waterBlock;
        }
        if (planeHit && !(self.settings.flags & FLAG_CUSTOM_WATER_COLOR) && !(mat->flags & MATERIAL_FLAG_WATER_BOUNDARY)) {
            sample->color.xyz *= self.settings.waterPlaneColorScale;
        }

        // Waves. The shader only changes the normal of the horizontal surface between water and air.
        bool waterSurface = (BlockPalette_isWater(self.blockPalette, record->block) && BlockPalette_isAir(self.blockPalette, record->prevBlock)) ||
                (BlockPalette_isAir(self.blockPalette, record->block) && BlockPalette_isWater(self.blockPalette, record->prevBlock)) ||
                cauldron;
        if (HAS_FEATURE(FEATURE_WAVES) && self.settings.waterShader != WATER_SHADER_STILL && !(ray.flags & RAY_PREVIEW) &&
                record->normal.y != 0 && waterSurface) {
            float3 wavePosition = hitPosition;
            if (cauldron) {
                // Chunky calculates the waves of the water in a cauldron for the point where the ray enters the block.
                float3 cell = floor(hitPosition);
                float entry = AABB_quick_intersect(AABB_new(cell.x, cell.x + 1, cell.y, cell.y + 1, cell.z, cell.z + 1),
                        ray.origin, 1 / ray.direction);
                wavePosition = ray.origin + ray.direction * (entry > 0 ? entry : 0.0f);
            }
            float3 normal = Water_shadingNormal(self.settings, wavePosition);
            if (BlockPalette_isAir(self.blockPalette, record->block)) {
                // Seen from below the surface faces down.
                normal = -normal;
            }
            record->normal = normal;
        }
    } else if (sample->color.w > 0) {
        // (The colour of a fully transparent texel is never used, for example the holes in leaves.)
        sample->color.xyz *= Material_biomeTint(*mat, self.biomeData, tintPosition);
    }
    return true;
}

// Positions are floats, so they are imprecise far away from the origin of the scene. The hit points of a ray that
// starts far outside of the world (the parallel projection starts a world diagonal away from the camera) would be off
// by more than OFFSET, which makes shadow rays hit the surface that they start on. Such a ray is moved to a few blocks
// before the world. The distance that it skipped is returned, because it counts for fog and absorption. A ray is not
// moved when something besides the world can be hit on the way (clouds and the water plane).
#define ADVANCE_MARGIN 8.0f
float Scene_advanceToWorld(Scene self, Ray* ray) {
    if (self.settings.flags & (FLAG_CLOUDS | FLAG_WATER_PLANE)) {
        return 0;
    }
    AABB bounds = World_octreeBounds(self.world);
    if (AABB_inside(bounds, ray->origin)) {
        return 0;
    }
    float dist = AABB_quick_intersect(bounds, ray->origin, 1 / ray->direction);
    if (isnan(dist) || dist < 8 * ADVANCE_MARGIN) {
        return 0;
    }
    float skipped = dist - ADVANCE_MARGIN;
    ray->origin += ray->direction * skipped;
    return skipped;
}

// Is the given point in water? (Chunky's Scene.isInWater)
bool Scene_isInWater(Scene self, float3 position) {
    if (HAS_FEATURE(FEATURE_WATER_PLANE) && (self.settings.flags & FLAG_WATER_PLANE) && position.y < self.settings.waterPlaneHeight) {
        if (!(self.settings.flags & FLAG_WATER_PLANE_CLIP) || !Biomes_isLoaded(self.biomeData, position)) {
            return true;
        }
    }
    if (!HAS_BLOCK_TYPE(BLOCK_TYPE_WATER)) {
        return false;
    }
    int3 bp = intFloorFloat3(position);
    int block = World_water(self.world, bp);
    if (block == 0) {
        return false;
    }
    int data = self.blockPalette.blockPalette[block + 1];
    return (position.y - bp.y) < 0.875f || Water_isFull(data);
}

#endif
