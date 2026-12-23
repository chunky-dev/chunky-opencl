#include "../opencl.h"
#include "kernel.h"
#include "camera.h"
#include "sky.h"
#include "random.h"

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

// The number of surfaces that a ray goes through at most.
#define PREVIEW_MAX_SKIPS 64

// Flags in previewData[1]. Must match OpenClPreviewRenderer.java.
#define PREVIEW_SUBMERGED 1
#define PREVIEW_HAVE_TARGET 2

__kernel void preview(
    __global const int* projectorType,
    __global const float* cameraSettings,

    __global const int* worldData,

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

    Scene scene = Scene_new(worldData, bPalette, quadModels, aabbModels, worldBvhData, actorBvhData, bvhTrigs, matPalette,
            settingsData, biomeData);
    Sun sun = Sun_new(sunData);

    unsigned int randomState = Random_seed(0, gid);
    Random random = &randomState;
    Random_nextState(random);

    Ray ray = Camera_ray(Camera_new(projectorType, cameraSettings, canvasConfig), gid, random);

    IntersectionRecord record = IntersectionRecord_new();
    MaterialSample sample;
    Material material;

    ray.material = Scene_isInWater(scene, ray.origin) ? scene.settings.waterBlock : 0;
    ray.flags = RAY_PREVIEW;
    ray.surface = (float3) (0, 1, 0);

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
            if (AABB_inside(World_octreeBounds(scene.world), position)) {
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
