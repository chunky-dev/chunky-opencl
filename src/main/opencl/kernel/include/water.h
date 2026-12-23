// Water. This is a port of the geometry of Chunky's Water block, the water shaders and Scene.updateOpacity.

#ifndef CHUNKYCLPLUGIN_WATER_H
#define CHUNKYCLPLUGIN_WATER_H

#include "../opencl.h"
#include "rt.h"
#include "constants.h"
#include "settings.h"
#include "simplex.h"
#include "biomes.h"
#include "material.h"

// The data of a water block holds the height of its four corners (4 bits each, starting with the south west corner) and
// a flag that is set for blocks that are completely filled with water (because there is water above them).
#define WATER_FULL_BLOCK_BIT 16

bool Water_isFull(int data) {
    return (data >> WATER_FULL_BLOCK_BIT) & 1;
}

// The height of the water surface at a corner. Level 0 is the highest.
float _Water_height(int level) {
    return (14.0f - 1.75f * (float) (level % 8)) / 16.0f;
}

// Intersect a (double sided) triangle. Only writes `t` and `normal` for a hit that is closer than the current `t`.
// The normal faces the ray.
void _Water_triangle(float3 o, float3 d, float3 a, float3 b, float3 c, float* bestT, float3* normal) {
    float3 e1 = b - a;
    float3 e2 = c - a;
    float3 n = normalize(cross(e1, e2));
    float denom = dot(d, n);
    if (fabs(denom) <= EPS) {
        return;
    }
    float t = dot(a - o, n) / denom;
    if (t <= -EPS || t >= *bestT) {
        return;
    }
    float3 p = o + d * t - a;
    float uu = dot(e1, e1);
    float vv = dot(e2, e2);
    float uv = dot(e1, e2);
    float wu = dot(p, e1);
    float wv = dot(p, e2);
    float det = uv * uv - uu * vv;
    float s = (uv * wv - vv * wu) / det;
    float r = (uv * wu - uu * wv) / det;
    // A small tolerance makes sure that rays do not slip through the cracks between triangles.
    const float tolerance = 1e-5f;
    if (s >= -tolerance && r >= -tolerance && s + r <= 1 + tolerance) {
        *bestT = t;
        *normal = denom > 0 ? -n : n;
    }
}

// Intersect the geometry of a water block. `origin` is relative to the block. If there is a hit closer than `bestT`, this
// writes the distance and the normal (which faces the ray) and returns true. With `topOnly` only the surface is tested.
__attribute__((noinline))
bool Water_intersect(int data, bool topOnly, float3 origin, float3 direction, float* bestT, float3* normal) {
    if (Water_isFull(data)) {
        if (topOnly) {
            return false;
        }
        float3 t1s = (0 - origin) / direction;
        float3 t2s = (1 - origin) / direction;
        float3 tmins = fmin(t1s, t2s);
        float3 tmaxs = fmax(t1s, t2s);
        float tmin = fmax(tmins.x, fmax(tmins.y, tmins.z));
        float tmax = fmin(tmaxs.x, fmin(tmaxs.y, tmaxs.z));
        if (tmax < tmin) {
            return false;
        }

        // A ray that starts inside of the block hits the face that it exits through.
        float t;
        float3 axis;
        if (tmin >= -EPS) {
            t = tmin;
            axis = tmins.x >= tmins.y && tmins.x >= tmins.z ? (float3) (1, 0, 0)
                 : tmins.y >= tmins.z ? (float3) (0, 1, 0) : (float3) (0, 0, 1);
        } else {
            t = tmax;
            if (t < -EPS) {
                return false;
            }
            axis = tmaxs.x <= tmaxs.y && tmaxs.x <= tmaxs.z ? (float3) (1, 0, 0)
                 : tmaxs.y <= tmaxs.z ? (float3) (0, 1, 0) : (float3) (0, 0, 1);
        }
        if (t >= *bestT) {
            return false;
        }
        *bestT = t;
        *normal = -axis * sign(direction);
        // sign() is 0 for components that are 0, but the axis is 0 there anyway.
        return true;
    }

    float h0 = _Water_height((data >> 0) & 0xF);   // South west
    float h1 = _Water_height((data >> 4) & 0xF);   // South east
    float h2 = _Water_height((data >> 8) & 0xF);   // North east
    float h3 = _Water_height((data >> 12) & 0xF);  // North west

    float best = *bestT;
    float3 n = *normal;

    // The surface.
    _Water_triangle(origin, direction, (float3) (1, h1, 1), (float3) (1, h2, 0), (float3) (0, h0, 1), &best, &n);
    _Water_triangle(origin, direction, (float3) (0, h3, 0), (float3) (0, h0, 1), (float3) (1, h2, 0), &best, &n);

    if (!topOnly) {
        // The bottom.
        if (fabs(direction.y) > EPS) {
            float t = -origin.y / direction.y;
            if (t > -EPS && t < best) {
                float3 p = origin + direction * t;
                if (p.x >= 0 && p.x <= 1 && p.z >= 0 && p.z <= 1) {
                    best = t;
                    n = (float3) (0, direction.y > 0 ? -1 : 1, 0);
                }
            }
        }
        // West
        _Water_triangle(origin, direction, (float3) (0, h3, 0), (float3) (0, 0, 0), (float3) (0, h0, 1), &best, &n);
        _Water_triangle(origin, direction, (float3) (0, 0, 1), (float3) (0, h0, 1), (float3) (0, 0, 0), &best, &n);
        // East
        _Water_triangle(origin, direction, (float3) (1, h2, 0), (float3) (1, h1, 1), (float3) (1, 0, 0), &best, &n);
        _Water_triangle(origin, direction, (float3) (1, h1, 1), (float3) (1, 0, 1), (float3) (1, 0, 0), &best, &n);
        // North
        _Water_triangle(origin, direction, (float3) (0, h3, 0), (float3) (1, h2, 0), (float3) (0, 0, 0), &best, &n);
        _Water_triangle(origin, direction, (float3) (1, 0, 0), (float3) (0, 0, 0), (float3) (1, h2, 0), &best, &n);
        // South
        _Water_triangle(origin, direction, (float3) (0, h0, 1), (float3) (0, 0, 1), (float3) (1, h1, 1), &best, &n);
        _Water_triangle(origin, direction, (float3) (1, 0, 1), (float3) (1, h1, 1), (float3) (0, 0, 1), &best, &n);
    }

    if (best < *bestT) {
        *bestT = best;
        *normal = n;
        return true;
    }
    return false;
}

// The color and opacity of a water surface (Scene.updateOpacity). `position` is a point just behind the surface.
void Water_applySurface(Settings settings, Material material, __global const int* biomeData, float3 position,
                        MaterialSample* sample) {
    float3 color;
    if (settings.flags & FLAG_CUSTOM_WATER_COLOR) {
        color = settings.customWaterColor;
    } else if (material.flags & MATERIAL_FLAG_WATER_BOUNDARY) {
        // Chunky does not set a color for rays that leave the water at the boundary of the water octree, so the biome
        // color is applied to nothing.
        color = (float3) (0, 0, 0);
    } else if (material.flags & MATERIAL_FLAG_KEEP_COLOR) {
        color = sample->color.xyz * Biomes_color(biomeData, TINT_BIOME_WATER, position);
    } else {
        color = material.tintColor * Biomes_color(biomeData, TINT_BIOME_WATER, position);
    }
    sample->color = (float4) (color, settings.waterOpacity);
}

// The shading normal of the water surface at the given position (Chunky's simplex water shader).
float3 _Water_simplexNormal(Settings settings, float3 position) {
    float frequency = settings.simplexFrequency;
    float amplitude = settings.simplexAmplitude;
    float ddx = 0;
    float ddz = 0;
    for (int i = 0; i < settings.simplexIterations; i++) {
        float3 derivative;
        Simplex_calculate(position.x * frequency, position.z * frequency, settings.animationTime * settings.simplexSpeed,
                          &derivative);
        float ddxNext = ddx - amplitude * derivative.x;
        float ddzNext = ddz - amplitude * derivative.y;
        if (isnan(ddxNext + ddzNext)) {
            break;
        }
        ddx = ddxNext;
        ddz = ddzNext;
        frequency *= 2;
        amplitude *= 0.5f;
    }
    return normalize((float3) (-ddx, 1, -ddz));
}

// The shading normal of the water surface at the given position (WaterModel.doWaterDisplacement): the normal map is
// tiled every 16 blocks and every 2 blocks, the second layer counts half.
float3 _Water_tiledNormal(Settings settings, float3 position) {
    int w = settings.waterNormalMapWidth;
    __global const float* map = (__global const float*) settings.waterNormalMap;
    float x = position.x / 16 - floor(position.x / 16);
    float z = position.z / 16 - floor(position.z / 16);
    int u = (int) (x * w - EPS);
    int v = (int) ((1 - z) * w - EPS);
    float3 n = (float3) (map[(u * w + v) * 2], 0.15f, map[(u * w + v) * 2 + 1]);
    x = position.x / 2 - floor(position.x / 2);
    z = position.z / 2 - floor(position.z / 2);
    u = (int) (x * w - EPS);
    v = (int) ((1 - z) * w - EPS);
    n.x += map[(u * w + v) * 2] / 2;
    n.z += map[(u * w + v) * 2 + 1] / 2;
    return normalize(n);
}

// The shading normal of the water surface at the given position, for the selected water shader.
__attribute__((noinline))
float3 Water_shadingNormal(Settings settings, float3 position) {
    switch (settings.waterShader) {
        case WATER_SHADER_SIMPLEX:
            return _Water_simplexNormal(settings, position);
        case WATER_SHADER_TILED_NORMALMAP:
            return _Water_tiledNormal(settings, position);
        default:
            return (float3) (0, 1, 0);
    }
}

#endif
