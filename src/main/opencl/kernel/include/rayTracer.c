#include "../opencl.h"
#include "octree.h"
#include "rt.h"
#include "block.h"
#include "material.h"
#include "kernel.h"
#include "camera.h"
#include "bvh.h"
#include "sky.h"
#include "settings.h"
#include "pathTracer.h"

Ray ray_to_camera(
        const __global int* projectorType,
        const __global float* cameraSettings,
        const __global int* canvasConfig,
        int gid,
        Random random
) {
    Ray ray;
    if (*projectorType != -1) {
        float3 cameraPos = vload3(0, cameraSettings);
        float3 m1s = vload3(1, cameraSettings);
        float3 m2s = vload3(2, cameraSettings);
        float3 m3s = vload3(3, cameraSettings);

        int width = canvasConfig[0];
        int height = canvasConfig[1];
        int fullWidth = canvasConfig[2];
        int fullHeight = canvasConfig[3];
        int cropX = canvasConfig[4];
        int cropY = canvasConfig[5];

        float halfWidth = fullWidth / (2.0 * fullHeight);
        float invHeight = 1.0 / fullHeight;
        float x = -halfWidth + ((gid % width) + Random_nextFloat(random) + cropX) * invHeight;
        float y = -0.5 + ((gid / width) + Random_nextFloat(random) + cropY) * invHeight;

        switch (*projectorType) {
            case 0:
                ray = Camera_pinHole(x, y, random, cameraSettings + 12);
                break;
        }

        ray.direction = normalize((float3) (
                dot(m1s, ray.direction),
                        dot(m2s, ray.direction),
                        dot(m3s, ray.direction)
        ));
        ray.origin = (float3) (
                dot(m1s, ray.origin),
                        dot(m2s, ray.origin),
                        dot(m3s, ray.origin)
        );

        ray.origin += cameraPos;
    } else {
        ray = Camera_preGenerated(cameraSettings, gid);
    }
    return ray;
}

__kernel void render(
    __global const int* projectorType,
    __global const float* cameraSettings,

    __global const int* octreeDepth,
    __global const int* octreeData,
    __global const int* waterOctreeDepth,
    __global const int* waterOctreeData,

    __global const int* bPalette,
    __global const int* quadModels,
    __global const int* aabbModels,

    __global const int* worldBvhData,
    __global const int* actorBvhData,
    __global const int* bvhTrigs,

    image2d_array_t textureAtlas,
    __global const int* matPalette,

    image2d_t skyTexture,
    image2d_t skyApparentTexture,
    __global const int* sunData,
    __global const int* settingsData,
    __global const int* biomeData,

    __global const int* randomSeed,
    __global const int* bufferSpp,
    __global const int* canvasConfig,
    __global float* res
) {
    int gid = get_global_id(0);

    Scene scene;
    scene.materialPalette = MaterialPalette_new(matPalette);
    scene.octree = Octree_create(octreeData, *octreeDepth);
    scene.waterOctree = Octree_create(waterOctreeData, *waterOctreeDepth);
    scene.biomeData = biomeData;
    scene.worldBvh = Bvh_new(worldBvhData, bvhTrigs, &scene.materialPalette);
    scene.actorBvh = Bvh_new(actorBvhData, bvhTrigs, &scene.materialPalette);
    scene.blockPalette = BlockPalette_new(bPalette, quadModels, aabbModels, &scene.materialPalette);
    scene.drawDepth = 1024;

    Sun sun = Sun_new(sunData);
    Settings settings = Settings_new(settingsData);
    scene.settings = settings;
    scene.blockPalette.animationTime = settings.animationTime;

    unsigned int randomState = Random_seed(*randomSeed, gid);
    Random random = &randomState;
    Random_nextState(random);
    Ray ray = ray_to_camera(projectorType, cameraSettings, canvasConfig, gid, random);

    // Rays that start under water start in the water block.
    ray.material = Scene_isInWater(scene, ray.origin) ? settings.waterBlock : 0;
    ray.flags = 0;

    float3 color = PathTracer_trace(scene, textureAtlas, skyTexture, skyApparentTexture, sun, settings, ray, random);

    int spp = *bufferSpp;
    float3 bufferColor = vload3(gid, res);
    bufferColor = (bufferColor * spp + color) / (spp + 1);
    vstore3(bufferColor, gid, res);
}

// The shading of the preview (Sun.flatShading): the light comes from the sun, and nothing is darker than the ambient
// light. The brightness of the sun is fixed (Sun.previewEmittance), whatever its intensity is in the scene.
#define PREVIEW_AMBIENT 0.3f
#define PREVIEW_EMITTANCE 1.6338118f  // pow(Sun.DEFAULT_INTENSITY, Scene.DEFAULT_GAMMA) = pow(1.25, 2.2)
float PreviewShading_factor(Sun sun, float3 normal) {
    return PREVIEW_EMITTANCE * fmax(PREVIEW_AMBIENT, dot(normal, sun.sw));
}

// The chunk pattern on the bottom of the world: the lines are 0.5 blocks wide, in the middle of the chunk borders.
#define PREVIEW_LINE_WIDTH 0.5f
#define PREVIEW_LINE_POSITION 7.75f

// Flags in previewData[1]. Must match OpenClPreviewRenderer.java.
#define PREVIEW_MAX_SKIPS 64
#define PREVIEW_SUBMERGED 1
#define PREVIEW_HAVE_TARGET 2

__kernel void preview(
    __global const int* projectorType,
    __global const float* cameraSettings,

    __global const int* octreeDepth,
    __global const int* octreeData,
    __global const int* waterOctreeDepth,
    __global const int* waterOctreeData,

    __global const int* bPalette,
    __global const int* quadModels,
    __global const int* aabbModels,

    __global const int* worldBvhData,
    __global const int* actorBvhData,
    __global const int* bvhTrigs,

    image2d_array_t textureAtlas,
    __global const int* matPalette,

    image2d_t skyTexture,
    image2d_t skyApparentTexture,
    __global const int* sunData,
    __global const int* settingsData,
    __global const int* biomeData,

    __global const int* canvasConfig,
    __global const int* previewData,
    __global int* res
) {
    int gid = get_global_id(0);

    int px = gid % canvasConfig[0] + canvasConfig[4];
    int py = gid / canvasConfig[0] + canvasConfig[5];

    // Crosshairs?
    if ((px == canvasConfig[2] / 2 && (py >= canvasConfig[3] / 2 - 5 && py <= canvasConfig[3] / 2 + 5)) ||
        (py == canvasConfig[3] / 2 && (px >= canvasConfig[2] / 2 - 5 && px <= canvasConfig[2] / 2 + 5))) {
        res[gid] = 0xFFFFFFFF;
        return;
    }

    Scene scene;
    scene.materialPalette = MaterialPalette_new(matPalette);
    scene.octree = Octree_create(octreeData, *octreeDepth);
    scene.waterOctree = Octree_create(waterOctreeData, *waterOctreeDepth);
    scene.biomeData = biomeData;
    scene.worldBvh = Bvh_new(worldBvhData, bvhTrigs, &scene.materialPalette);
    scene.actorBvh = Bvh_new(actorBvhData, bvhTrigs, &scene.materialPalette);
    scene.blockPalette = BlockPalette_new(bPalette, quadModels, aabbModels, &scene.materialPalette);
    scene.drawDepth = 1024;

    Sun sun = Sun_new(sunData);
    Settings settings = Settings_new(settingsData);
    scene.settings = settings;
    scene.blockPalette.animationTime = settings.animationTime;

    unsigned int randomState = Random_seed(0, gid);
    Random random = &randomState;
    Random_nextState(random);

    Ray ray = ray_to_camera(projectorType, cameraSettings, canvasConfig, gid, random);

    IntersectionRecord record = IntersectionRecord_new();
    MaterialSample sample;
    Material material;

    ray.material = Scene_isInWater(scene, ray.origin) ? settings.waterBlock : 0;
    ray.flags = RAY_PREVIEW;

    // PreviewRayTracer: the ray stops at the first surface that enters something that is not air, with a color that is
    // not fully transparent. It goes through everything else, including the water surface seen from below.
    bool hit = false;
    for (int i = 0; i < PREVIEW_MAX_SKIPS; i++) {
        hit = closestIntersect(scene, textureAtlas, ray, &record, &sample, &material);
        if (!hit) {
            break;
        }
        bool entersAir = ray.material != 0 && record.block != ray.material &&
                BlockPalette_isAir(scene.blockPalette, record.block);
        if (!entersAir && sample.color.w > 0) {
            break;
        }
        ray.origin += ray.direction * (record.distance + OFFSET);
        ray.material = record.block;
        record = IntersectionRecord_new();
        hit = false;
    }

    float3 color;
    if (hit) {
        color = sample.color.xyz * PreviewShading_factor(sun, record.geomNormal);

        // Highlight the block that the camera targets.
        if (previewData[1] & PREVIEW_HAVE_TARGET) {
            float3 hitPosition = ray.origin + ray.direction * (record.distance + OFFSET);
            int3 block = intFloorFloat3(hitPosition);
            if (block.x == previewData[2] && block.y == previewData[3] && block.z == previewData[4]) {
                color = (float3) (1) - color;
            }
        }
    } else {
        float t = (as_float(previewData[0]) - ray.origin.y) / ray.direction.y;
        if (ray.direction.y < 0 && t > 0) {
            // The chunk pattern on the bottom of the world (PreviewRayTracer.mapIntersection).
            float3 position = ray.origin + ray.direction * (t + OFFSET);
            bool submerged = (previewData[1] & PREVIEW_SUBMERGED) != 0;
            float xm = fmod(fmod(position.x, 16.0f) + 8.0f, 16.0f);
            float zm = fmod(fmod(position.z, 16.0f) + 8.0f, 16.0f);
            bool fill = (xm < PREVIEW_LINE_POSITION || xm > PREVIEW_LINE_POSITION + PREVIEW_LINE_WIDTH) &&
                        (zm < PREVIEW_LINE_POSITION || zm > PREVIEW_LINE_POSITION + PREVIEW_LINE_WIDTH);
            if (fill) {
                color = submerged ? (float3) (0.6f, 0.6f, 0.8f) : (float3) (0.8f, 0.8f, 0.8f);
            } else {
                color = submerged ? (float3) (0.05f, 0.05f, 0.25f) : (float3) (0.25f, 0.25f, 0.25f);
            }
            if (AABB_inside(scene.octree.bounds, position)) {
                color *= 0.75f;
            }
            color *= PreviewShading_factor(sun, (float3) (0, 1, 0));
        } else {
            color = Sky_lookup(skyApparentTexture, ray.direction);
            float3 sunColor;
            if (Sun_intersect(sun, textureAtlas, ray.direction, &sunColor)) {
                color += sunColor;
            }
        }
    }

    color = sqrt(color);
    int3 rgb = intFloorFloat3(clamp(color * 255.0f + 0.5f, 0.0f, 255.0f));
    res[gid] = 0xFF000000 | (rgb.x << 16) | (rgb.y << 8) | rgb.z;
}
