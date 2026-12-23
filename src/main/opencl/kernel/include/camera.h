#ifndef CHUNKYCLPLUGIN_CAMERA_H
#define CHUNKYCLPLUGIN_CAMERA_H

#include "../opencl.h"
#include "rt.h"
#include "random.h"

Ray Camera_preGenerated(__global const float* rays, int index) {
    Ray ray;
    ray.origin = vload3(index * 2, rays);
    ray.direction = vload3(index * 2 + 1, rays);
    return ray;
}

Ray Camera_pinHole(float x, float y, Random random, __global const float* projectorSettings) {
    Ray ray;
    float aperature = projectorSettings[0];
    float subjectDistance = projectorSettings[1];
    float fovTan = projectorSettings[2];
    float shiftX = projectorSettings[3];
    float shiftY = projectorSettings[4];

    ray.origin = (float3) (0, 0, 0);
    ray.direction = (float3) (fovTan * (x + shiftX), fovTan * (y - shiftY), 1);

    if (aperature > 0) {
        ray.direction *= subjectDistance / ray.direction.z;

        float r = sqrt(Random_nextFloat(random)) * aperature;
        float theta = Random_nextFloat(random) * M_PI_F * 2.0f;
        float rx = cos(theta) * r;
        float ry = sin(theta) * r;

        ray.direction -= (float3) (rx, ry, 0);
        ray.origin += (float3) (rx, ry, 0);
    }

    return ray;
}

typedef struct {
    __global const int* projectorType;
    __global const float* settings;
    __global const int* canvas;
} Camera;

Camera Camera_new(__global const int* projectorType, __global const float* settings, __global const int* canvas) {
    Camera camera;
    camera.projectorType = projectorType;
    camera.settings = settings;
    camera.canvas = canvas;
    return camera;
}

// The ray through a random point of a pixel.
Ray Camera_ray(Camera self, int gid, Random random) {
    if (*self.projectorType == -1) {
        return Camera_preGenerated(self.settings, gid);
    }

    int width = self.canvas[0];
    int fullWidth = self.canvas[2];
    int fullHeight = self.canvas[3];
    int cropX = self.canvas[4];
    int cropY = self.canvas[5];

    float halfWidth = fullWidth / (2.0f * fullHeight);
    float invHeight = 1.0f / fullHeight;
    float x = -halfWidth + ((gid % width) + Random_nextFloat(random) + cropX) * invHeight;
    float y = -0.5f + ((gid / width) + Random_nextFloat(random) + cropY) * invHeight;
    Ray ray = Camera_pinHole(x, y, random, self.settings + 12);

    float3 m1s = vload3(1, self.settings);
    float3 m2s = vload3(2, self.settings);
    float3 m3s = vload3(3, self.settings);
    ray.direction = normalize((float3) (dot(m1s, ray.direction), dot(m2s, ray.direction), dot(m3s, ray.direction)));
    ray.origin = (float3) (dot(m1s, ray.origin), dot(m2s, ray.origin), dot(m3s, ray.origin)) + vload3(0, self.settings);
    return ray;
}

#endif
