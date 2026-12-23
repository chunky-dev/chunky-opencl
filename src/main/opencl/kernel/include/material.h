// This includes stuff regarding materials

#ifndef CHUNKYCLPLUGIN_MATERIAL_H
#define CHUNKYCLPLUGIN_MATERIAL_H

#include "../opencl.h"
#include "rt.h"
#include "textureAtlas.h"
#include "utils.h"
#include "constants.h"
#include "random.h"

typedef struct {
    __global const int* palette;
} MaterialPalette;

MaterialPalette MaterialPalette_new(__global const int* palette) {
    MaterialPalette p;
    p.palette = palette;
    return p;
}

// Material flags. Must be kept in sync with PackedMaterial.java.
#define MATERIAL_FLAG_COLOR_TEXTURE (1 << 2)
#define MATERIAL_FLAG_OPAQUE (1 << 3)
#define MATERIAL_FLAG_REFRACTIVE (1 << 4)
#define MATERIAL_FLAG_SUBSURFACE_SCATTERING (1 << 5)
#define MATERIAL_FLAG_WATER (1 << 6)
#define MATERIAL_FLAG_WATER_BOUNDARY (1 << 7)
#define MATERIAL_FLAG_KEEP_COLOR (1 << 8)

// Tint types. Must be kept in sync with PackedMaterial.java.
#define TINT_NONE 0
#define TINT_BIOME_FOLIAGE 1
#define TINT_BIOME_GRASS 2
#define TINT_BIOME_WATER 3
#define TINT_BIOME_DRY_FOLIAGE 4
#define TINT_CONSTANT 0xFF
#define TINT_LIGHT 0xFE

typedef struct {
    unsigned int flags;
    unsigned int tint;
    unsigned int textureSize;
    unsigned int color;
    float emittance;
    float specular;
    float metalness;
    float roughness;
    float ior;
    float3 tintColor;
} Material;

Material Material_get(MaterialPalette self, int material) {
    Material m;
    m.flags = self.palette[material + 0];
    m.tint = self.palette[material + 1];
    m.textureSize = self.palette[material + 2];
    m.color = self.palette[material + 3];
    m.emittance = as_float(self.palette[material + 4]);
    m.specular = as_float(self.palette[material + 5]);
    m.metalness = as_float(self.palette[material + 6]);
    m.roughness = as_float(self.palette[material + 7]);
    m.ior = as_float(self.palette[material + 8]);
    m.tintColor = (float3) (as_float(self.palette[material + 9]), as_float(self.palette[material + 10]),
                            as_float(self.palette[material + 11]));
    return m;
}

typedef struct {
    float4 color;
    float emittance;
    float specular;
    float metalness;
    float roughness;
    bool subsurface;  // MATERIAL_FLAG_SUBSURFACE_SCATTERING
} MaterialSample;

// Sample the color of a material at the given texture coordinates. Returns false if the sampled point is fully
// transparent. This only writes to `sample` if it returns true.
//
// Biome tints are not applied here because they depend on the position of the block, see Biomes.h.
bool Material_sample(Material self, image2d_array_t atlas, float2 uv, MaterialSample* sample) {
    float4 color;
    if (self.flags & MATERIAL_FLAG_COLOR_TEXTURE)
        color = Atlas_read_uv(uv.x, uv.y, self.color, self.textureSize, atlas);
    else
        color = colorFromArgb(self.color);

    if (color.w <= EPS) {
        return false;
    }

    if (self.tint == TINT_CONSTANT) {
        color.xyz *= self.tintColor;
    }

    sample->color = color;
    return true;
}

// Sample the color of a full block. Chunky does not discard the transparent parts of the textures of full blocks:
// the ray hits the block and decides what to do with the alpha value. Blocks that are opaque ignore the alpha of
// their texture. This always writes to `sample`.
void Material_sampleBlock(Material self, image2d_array_t atlas, float2 uv, MaterialSample* sample) {
    float4 color;
    if (self.flags & MATERIAL_FLAG_COLOR_TEXTURE)
        color = Atlas_read_uv(uv.x, uv.y, self.color, self.textureSize, atlas);
    else
        color = colorFromArgb(self.color);

    if (self.tint == TINT_CONSTANT) {
        color.xyz *= self.tintColor;
    }
    if (self.flags & MATERIAL_FLAG_OPAQUE) {
        color.w = 1;
    }
    sample->color = color;
}

// Fill in the properties of the sample that only depend on the material.
void Material_fillSample(Material self, MaterialSample* sample) {
    sample->emittance = self.emittance;
    sample->specular = self.specular;
    sample->metalness = self.metalness;
    sample->roughness = self.roughness;
    sample->subsurface = (self.flags & MATERIAL_FLAG_SUBSURFACE_SCATTERING) != 0;
}

float3 _Material_diffuseReflection(IntersectionRecord record, Random random) {
    float x1 = Random_nextFloat(random);
    float x2 = Random_nextFloat(random);
    float r = sqrt(x1);
    float theta = 2 * M_PI_F * x2;

    float tx = r * cos(theta);
    float ty = r * sin(theta);
    float tz = sqrt(1 - x1);

    // Transform from tangent space to world space
    float xx, xy, xz;
    float ux, uy, uz;
    float vx, vy, vz;

    if (fabs(record.normal.x) > 0.1) {
        xx = 0;
        xy = 1;
    } else {
        xx = 1;
        xy = 0;
    }
    xz = 0;

    ux = xy * record.normal.z - xz * record.normal.y;
    uy = xz * record.normal.x - xx * record.normal.z;
    uz = xx * record.normal.y - xy * record.normal.x;

    r = 1 / sqrt(ux*ux + uy*uy + uz*uz);

    ux *= r;
    uy *= r;
    uz *= r;

    vx = uy * record.normal.z - uz * record.normal.y;
    vy = uz * record.normal.x - ux * record.normal.z;
    vz = ux * record.normal.y - uy * record.normal.x;

    return (float3) (
        ux * tx + vx * ty + record.normal.x * tz,
        uy * tx + vy * ty + record.normal.y * tz,
        uz * tx + vz * ty + record.normal.z * tz
    );
}

float3 _Material_specularReflection(IntersectionRecord record, MaterialSample sample, Ray ray, Random random) {
    float3 direction = ray.direction + (record.normal * (-2 * dot(ray.direction, record.normal)));

    if (sample.roughness > 0) {
        float3 diffuseDirection = _Material_diffuseReflection(record, random);
        diffuseDirection *= sample.roughness;
        direction = diffuseDirection + direction * (1 - sample.roughness);
    }

    // After a reflection, the direction and the incoming direction must be on different sides of the surface. If
    // that is not the case (which can happen with rough reflections) the direction is pushed to the correct side.
    float incoming = dot(record.geomNormal, ray.direction);
    if (signbit(dot(record.geomNormal, direction)) == signbit(incoming)) {
        float factor = (incoming > 0 ? -EPS : EPS) - dot(record.geomNormal, direction);
        direction = normalize(direction + factor * record.geomNormal);
    }

    return normalize(direction);
}

typedef struct {
    float3 direction;
    float3 spectrum;
    bool specular;
} MaterialPdfSample;

MaterialPdfSample Material_samplePdf(Material self, IntersectionRecord record, MaterialSample sample, Ray ray, Random random) {
    MaterialPdfSample out;

    if (sample.metalness > 0 && sample.metalness > Random_nextFloat(random)) {
        // Metal reflection
        out.direction = _Material_specularReflection(record, sample, ray, random);
        out.spectrum = sample.color.xyz;
        out.specular = true;
        return out;
    } else if (sample.specular > 0 && sample.specular > Random_nextFloat(random)) {
        // Specular reflection
        out.direction = _Material_specularReflection(record, sample, ray, random);
        out.spectrum = 1;
        out.specular = true;
        return out;
    } else {
        // Diffuse reflection
        out.direction = _Material_diffuseReflection(record, random);
        out.spectrum = sample.color.xyz;
        out.specular = false;
        return out;
    }
}

#endif
