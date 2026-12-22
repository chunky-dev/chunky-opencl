#ifndef CHUNKYCLPLUGIN_SKY_H
#define CHUNKYCLPLUGIN_SKY_H

#include "../opencl.h"
#include "rt.h"
#include "textureAtlas.h"
#include "random.h"
#include "material.h"

// The sun. Layout of the packed data must match PackedSun.java.
typedef struct {
    int flags;
    int textureSize;
    int texture;
    float luminosity;
    float radius;
    float radiusCos;
    float3 su;
    float3 sv;
    float3 sw;
    float3 emittance;           // Light that the sun casts on surfaces
    float3 apparentBrightness;  // Brightness of the sun texture when seen directly
    float3 color;               // Sun color, used when the sun is seen through diffuse reflections
} Sun;

float3 _Sun_readFloat3(__global const int* data, int index) {
    return (float3) (as_float(data[index]), as_float(data[index + 1]), as_float(data[index + 2]));
}

Sun Sun_new(__global const int* data) {
    Sun sun;
    sun.flags = data[0];
    sun.textureSize = data[1];
    sun.texture = data[2];
    sun.luminosity = as_float(data[6]);
    sun.radius = as_float(data[8]);
    sun.radiusCos = cos(sun.radius);
    sun.emittance = _Sun_readFloat3(data, 9);
    sun.apparentBrightness = _Sun_readFloat3(data, 12);
    sun.color = _Sun_readFloat3(data, 15);

    float phi = as_float(data[4]);
    float theta = as_float(data[5]);
    float r = fabs(cos(phi));

    sun.sw = (float3) (cos(theta) * r, sin(phi), sin(theta) * r);
    if (fabs(sun.sw.x) > 0.1f) {
        sun.su = (float3) (0, 1, 0);
    } else {
        sun.su = (float3) (1, 0, 0);
    }
    sun.sv = normalize(cross(sun.sw, sun.su));
    sun.su = cross(sun.sv, sun.sw);

    return sun;
}

// Test if a ray in the given direction hits the sun disc. If so, returns true and the sun texture color in
// `texture` (not yet multiplied by any brightness).
bool _Sun_hit(Sun self, image2d_array_t atlas, float3 direction, float4* texture) {
    if (dot(direction, self.sw) < 0.5f) {
        return false;
    }

    float width = self.radius * 4;
    float width2 = width * 2;
    float a = M_PI_2_F - acos(clamp(dot(direction, self.su), -1.0f, 1.0f)) + width;
    if (a >= 0 && a < width2) {
        float b = M_PI_2_F - acos(clamp(dot(direction, self.sv), -1.0f, 1.0f)) + width;
        if (b >= 0 && b < width2) {
            *texture = Atlas_read_uv(a / width2, b / width2, self.texture, self.textureSize, atlas);
            return true;
        }
    }
    return false;
}

// The sun as seen directly or through specular reflections (Sun.intersect).
bool Sun_intersect(Sun self, image2d_array_t atlas, float3 direction, float3* out) {
    if (!(self.flags & 1)) {
        return false;
    }
    float4 texture;
    if (!_Sun_hit(self, atlas, direction, &texture)) {
        return false;
    }
    *out = texture.xyz * self.apparentBrightness * 10.0f;
    return true;
}

// The sun as seen through diffuse reflections (Sun.intersectDiffuse).
bool Sun_intersectDiffuse(Sun self, image2d_array_t atlas, float3 direction, float3* out) {
    float4 texture;
    if (!_Sun_hit(self, atlas, direction, &texture)) {
        return false;
    }
    *out = texture.xyz * self.color * 10.0f;
    return true;
}

// Get a random direction within the solid angle of the sun (Sun.getRandomSunDirection).
float3 Sun_sampleDirection(Sun self, Random random) {
    float x1 = Random_nextFloat(random);
    float x2 = Random_nextFloat(random);

    float cos_a = 1 - x1 + x1 * self.radiusCos;
    float sin_a = sqrt(fmax(0.0f, 1 - cos_a * cos_a));
    float phi = 2 * M_PI_F * x2;

    float3 u = self.su * (cos(phi) * sin_a);
    float3 v = self.sv * (sin(phi) * sin_a);
    float3 w = self.sw * cos_a;

    return normalize(u + v + w);
}

const sampler_t skySampler = CLK_NORMALIZED_COORDS_FALSE | CLK_ADDRESS_NONE | CLK_FILTER_NEAREST;

// Bilinearly interpolated lookup in an equirectangular sky texture. Wraps around horizontally and clamps vertically.
float3 Sky_lookup(image2d_t skyTexture, float3 direction) {
    int2 size = get_image_dim(skyTexture);

    float u = atan2(direction.z, direction.x) * (0.5f * M_1_PI_F);
    u -= floor(u);
    float v = (asin(clamp(direction.y, -1.0f, 1.0f)) + M_PI_2_F) * M_1_PI_F;

    float x = u * size.x - 0.5f;
    float y = v * size.y - 0.5f;
    float fx = x - floor(x);
    float fy = y - floor(y);
    int x0 = (int) floor(x);
    int y0 = (int) floor(y);

    int xa = ((x0 % size.x) + size.x) % size.x;
    int xb = (xa + 1) % size.x;
    int ya = clamp(y0, 0, size.y - 1);
    int yb = clamp(y0 + 1, 0, size.y - 1);

    float3 c00 = read_imagef(skyTexture, skySampler, (int2) (xa, ya)).xyz;
    float3 c10 = read_imagef(skyTexture, skySampler, (int2) (xb, ya)).xyz;
    float3 c01 = read_imagef(skyTexture, skySampler, (int2) (xa, yb)).xyz;
    float3 c11 = read_imagef(skyTexture, skySampler, (int2) (xb, yb)).xyz;

    return mix(mix(c00, c10, fx), mix(c01, c11, fx), fy);
}

#endif
