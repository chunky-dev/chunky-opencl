#ifndef CHUNKYCLPLUGIN_CLOUDS_H
#define CHUNKYCLPLUGIN_CLOUDS_H

#include "../opencl.h"
#include "settings.h"

// Port of Chunky's cloud layer (Sky.cloudIntersection). The clouds are a layer of 5 blocks thick boxes. A 256x256 bitmap
// of the clouds repeats over the world.
#define CLOUD_THICKNESS 5
#define CLOUD_MAX_STEPS 4096

int Clouds_get(Settings settings, int x, int z) {
    // Modulo 256 (works for negative numbers as well).
    int index = ((z & 255) << 8) | (x & 255);
    return (settings.cloudBits[index >> 5] >> (index & 31)) & 1;
}

bool _Clouds_in(Settings settings, float x, float z) {
    return Clouds_get(settings, (int) floor(x), (int) floor(z)) == 1;
}

// Find the next place where the ray enters (if it is outside of a cloud) or leaves (if it starts in a cloud) a cloud.
// `origin` is in octree space.
__attribute__((noinline))
bool Clouds_intersect(Settings settings, float3 origin, float3 direction, float limit, float* distance, float3* normal) {
    float ox = origin.x + settings.sceneOrigin.x;
    float oy = origin.y + settings.sceneOrigin.y;
    float oz = origin.z + settings.sceneOrigin.z;
    float offsetX = settings.cloudOffset.x;
    float offsetY = settings.cloudOffset.y;
    float offsetZ = settings.cloudOffset.z;
    float invSize = 1 / settings.cloudSize;
    float cloudTop = offsetY + CLOUD_THICKNESS;
    int target = 1;
    float tOffset = 0;
    if (oy < offsetY || oy > cloudTop) {
        if (fabs(direction.y) < EPS) {
            // Ignore almost horizontal intersections that result in a huge tOffset.
            return false;
        }
        if (direction.y > 0) {
            tOffset = (offsetY - oy) / direction.y;
        } else {
            tOffset = (cloudTop - oy) / direction.y;
        }
        if (tOffset < 0) {
            return false;
        }
        // The ray is entering the cloud layer.
        if (_Clouds_in(settings, (direction.x * tOffset + ox) * invSize + offsetX,
                (direction.z * tOffset + oz) * invSize + offsetZ)) {
            *normal = (float3) (0, -sign(direction.y), 0);
            *distance = tOffset;
            return true;
        }
    } else if (_Clouds_in(settings, ox * invSize + offsetX, oz * invSize + offsetZ)) {
        target = 0;
    }

    float tExit;
    if (direction.y > 0) {
        tExit = (cloudTop - oy) / direction.y - tOffset;
    } else {
        tExit = (offsetY - oy) / direction.y - tOffset;
    }
    if (limit < tExit) {
        tExit = limit;
    }

    float x0 = (ox + direction.x * tOffset) * invSize + offsetX;
    float z0 = (oz + direction.z * tOffset) * invSize + offsetZ;
    float xp = x0;
    float zp = z0;
    int ix = (int) floor(xp);
    int iz = (int) floor(zp);
    int xmod = (int) sign(direction.x);
    int zmod = (int) sign(direction.z);
    int xo = (1 + xmod) / 2;
    int zo = (1 + zmod) / 2;
    float dx = fabs(direction.x) * invSize;
    float dz = fabs(direction.z) * invSize;
    float t = 0;
    int i = 0;
    int nx = 0, nz = 0;
    if (dx > dz) {
        float m = dz / dx;
        float xrem = xmod * (ix + xo - xp);
        float zlimit = xrem * m;
        for (int steps = 0; t < tExit && steps < CLOUD_MAX_STEPS; steps++) {
            float zrem = zmod * (iz + zo - zp);
            if (zrem < zlimit) {
                iz += zmod;
                if (Clouds_get(settings, ix, iz) == target) {
                    t = i / dx + zrem / dz;
                    nx = 0;
                    nz = -zmod;
                    break;
                }
                ix += xmod;
                if (Clouds_get(settings, ix, iz) == target) {
                    t = (i + xrem) / dx;
                    nx = -xmod;
                    nz = 0;
                    break;
                }
            } else {
                ix += xmod;
                if (Clouds_get(settings, ix, iz) == target) {
                    t = (i + xrem) / dx;
                    nx = -xmod;
                    nz = 0;
                    break;
                }
                if (zrem <= m) {
                    iz += zmod;
                    if (Clouds_get(settings, ix, iz) == target) {
                        t = i / dx + zrem / dz;
                        nx = 0;
                        nz = -zmod;
                        break;
                    }
                }
            }
            t = i / dx;
            i += 1;
            zp = z0 + zmod * i * m;
        }
    } else {
        float m = dx / dz;
        float zrem = zmod * (iz + zo - zp);
        float xlimit = zrem * m;
        for (int steps = 0; t < tExit && steps < CLOUD_MAX_STEPS; steps++) {
            float xrem = xmod * (ix + xo - xp);
            if (xrem < xlimit) {
                ix += xmod;
                if (Clouds_get(settings, ix, iz) == target) {
                    t = i / dz + xrem / dx;
                    nx = -xmod;
                    nz = 0;
                    break;
                }
                iz += zmod;
                if (Clouds_get(settings, ix, iz) == target) {
                    t = (i + zrem) / dz;
                    nx = 0;
                    nz = -zmod;
                    break;
                }
            } else {
                iz += zmod;
                if (Clouds_get(settings, ix, iz) == target) {
                    t = (i + zrem) / dz;
                    nx = 0;
                    nz = -zmod;
                    break;
                }
                if (xrem <= m) {
                    ix += xmod;
                    if (Clouds_get(settings, ix, iz) == target) {
                        t = i / dz + xrem / dx;
                        nx = -xmod;
                        nz = 0;
                        break;
                    }
                }
            }
            t = i / dz;
            i += 1;
            xp = x0 + xmod * i * m;
        }
    }

    int ny = 0;
    if (target == 1) {
        if (t > tExit) {
            return false;
        }
        if (nx == 0 && ny == 0 && nz == 0) {
            return false;
        }
        *normal = (float3) (nx, ny, nz);
        *distance = t + tOffset;
        return true;
    } else {
        if (t > tExit) {
            nx = 0;
            ny = (int) sign(direction.y);
            nz = 0;
            t = tExit;
        } else {
            nx = -nx;
            nz = -nz;
        }
        if (nx == 0 && ny == 0 && nz == 0) {
            return false;
        }
        *normal = (float3) (nx, ny, nz);
        *distance = t;
        return true;
    }
}

#endif
