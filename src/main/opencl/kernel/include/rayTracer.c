#include "../opencl.h"
#include "kernel.h"
#include "camera.h"
#include "sky.h"
#include "pathTracer.h"

// The path tracer: adds samples to the image. The arguments up to `biomeData` are the same as those of the preview.
__kernel void render(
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

    __global const int* randomSeed,
    __global const int* bufferSpp,
    __global const int* canvasConfig,
    __global float* res
) {
    int gid = get_global_id(0);

    Scene scene = Scene_new(worldData, bPalette, quadModels, aabbModels, worldBvhData, actorBvhData, bvhTrigs, matPalette,
            settingsData, biomeData);
    Sun sun = Sun_new(sunData);

    Camera camera = Camera_new(projectorType, cameraSettings, canvasConfig);

    // The number of samples that are in the buffer already, and the number of samples to add.
    int spp = bufferSpp[0];
    int samples = bufferSpp[1];
    float3 color = PathTracer_render(scene, textureAtlas, skyTexture, skyApparentTexture, sun, camera, gid, *randomSeed, samples);

    float3 bufferColor = vload3(gid, res);
    bufferColor = (bufferColor * spp + color) / (spp + samples);
    vstore3(bufferColor, gid, res);
}
