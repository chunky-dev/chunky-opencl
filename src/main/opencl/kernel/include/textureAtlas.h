#ifndef CHUNKYCL_TEXTURE_ATLAS_H
#define CHUNKYCL_TEXTURE_ATLAS_H

#include "../opencl.h"
#include "constants.h"

// Image sampler for texture atlases.
const sampler_t Atlas_sampler = CLK_NORMALIZED_COORDS_FALSE | CLK_ADDRESS_CLAMP_TO_EDGE | CLK_FILTER_NEAREST;

int4 _Atlas_position(float u, float v, int location, int size) {
    int width = (size >> 16) & 0xFFFF;
    int height = size & 0xFFFF;

    v = (1 - v);

    int x = clamp((int) ((u - EPS) * width), 0, width-1);
    int y = clamp((int) ((v - EPS) * height), 0, height-1);

    return (int4) (x + ((location >> 22) & 0x1FF) * 16, y + ((location >> 13) & 0x1FF) * 16, location & 0x1FFF, 0);
}

float4 Atlas_read_uv(float u, float v, int location, int size, image2d_array_t atlas) {
    // The atlas stores the textures in their original non-linear color space (see DefaultTextureExporter). Chunky
    // converts the RGB components to linear with (c / 255)^2.2. The alpha component is linear.
    float4 color = read_imagef(atlas, Atlas_sampler, _Atlas_position(u, v, location, size));
    color.xyz = native_powr(color.xyz, 2.2f);
    return color;
}

float Atlas_read_alpha(float u, float v, int location, int size, image2d_array_t atlas) {
    return read_imagef(atlas, Atlas_sampler, _Atlas_position(u, v, location, size)).w;
}

#endif
