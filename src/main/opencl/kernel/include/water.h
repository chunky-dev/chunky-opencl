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
bool _Water_triangle(float3 o, float3 d, float3 a, float3 b, float3 c, float* bestT, float3* normal) {
    float3 e1 = b - a;
    float3 e2 = c - a;
    float3 n = normalize(cross(e1, e2));
    float denom = dot(d, n);
    if (fabs(denom) <= EPS) {
        return false;
    }
    float t = dot(a - o, n) / denom;
    if (t <= -EPS || t >= *bestT) {
        return false;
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
        return true;
    }
    return false;
}

// The triangles of the sides of water with a sloped surface. The corners are numbered: 0 south west, 1 south east, 2 north east,
// 3 north west, and the same plus 4 for the corners at the bottom.
#define WATER_TRIANGLES 10
__constant uchar Water_triangles[WATER_TRIANGLES * 3] = {
    1, 2, 0,  3, 0, 2,  // The surface
    3, 7, 0,  4, 0, 7,  // West
    2, 1, 6,  1, 5, 6,  // East
    3, 2, 7,  6, 7, 2,  // North
    0, 4, 1,  5, 1, 4,  // South
};

float3 _Water_corner(int data, int corner) {
    int i = corner & 3;
    return (float3) (i == 1 || i == 2 ? 1 : 0, corner >= 4 ? 0 : _Water_height((data >> (4 * i)) & 0xF), i < 2 ? 1 : 0);
}

// Intersect the surface of water of level 0 from below. This is where rays leave the water. `origin` is relative to the block.
bool Water_intersectTop(float3 origin, float3 direction, float* bestT, float3* normal) {
    float t = (_Water_height(0) - origin.y) / direction.y;
    if (t <= -EPS || t >= *bestT) {
        return false;
    }
    float3 p = origin + direction * t;
    // A small tolerance makes sure that rays do not slip through the cracks between blocks.
    const float tolerance = 1e-5f;
    if (fmin(p.x, p.z) < -tolerance || fmax(p.x, p.z) > 1 + tolerance) {
        return false;
    }
    *bestT = t;
    *normal = (float3) (0, direction.y > 0 ? -1 : 1, 0);
    return true;
}

// Intersect the geometry of a water block. `origin` is relative to the block. If there is a hit closer than `bestT`, this
// writes the distance and the normal (which faces the ray) and returns true.
bool Water_intersect(int data, float3 origin, float3 direction, float* bestT, float3* normal) {
    int level = data & 0xF;
    if (Water_isFull(data) || (data & 0xFFFF) == level * 0x1111) {
        // The water is a box.
        float height = Water_isFull(data) ? 1 : _Water_height(level);
        float3 t1s = (0 - origin) / direction;
        float3 t2s = ((float3) (1, height, 1) - origin) / direction;
        float3 tmins = fmin(t1s, t2s);
        float3 tmaxs = fmax(t1s, t2s);
        float tmin = fmax(tmins.x, fmax(tmins.y, tmins.z));
        float tmax = fmin(tmaxs.x, fmin(tmaxs.y, tmaxs.z));
        // A ray that starts inside of the block hits the face that it exits through.
        bool inside = tmin < -EPS;
        float t = inside ? tmax : tmin;
        if (tmax < tmin || t < -EPS || t >= *bestT) {
            return false;
        }
        float3 ts = inside ? -tmaxs : tmins;
        *normal = ts.x >= ts.y && ts.x >= ts.z ? (float3) (direction.x > 0 ? -1 : 1, 0, 0)
                : ts.y >= ts.z ? (float3) (0, direction.y > 0 ? -1 : 1, 0) : (float3) (0, 0, direction.z > 0 ? -1 : 1);
        *bestT = t;
        return true;
    }

    bool hit = false;
    for (int i = 0; i < WATER_TRIANGLES; i++) {
        hit |= _Water_triangle(origin, direction, _Water_corner(data, Water_triangles[i * 3]),
                _Water_corner(data, Water_triangles[i * 3 + 1]), _Water_corner(data, Water_triangles[i * 3 + 2]), bestT, normal);
    }
    // The bottom.
    if (fabs(direction.y) > EPS) {
        float t = -origin.y / direction.y;
        float3 p = origin + direction * t;
        if (t > -EPS && t < *bestT && p.x >= 0 && p.x <= 1 && p.z >= 0 && p.z <= 1) {
            *bestT = t;
            *normal = (float3) (0, direction.y > 0 ? -1 : 1, 0);
            hit = true;
        }
    }
    return hit;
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
