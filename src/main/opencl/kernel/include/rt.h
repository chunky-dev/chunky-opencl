#ifndef CHUNKYCLPLUGIN_WAVEFRONT_H
#define CHUNKYCLPLUGIN_WAVEFRONT_H

#include "../opencl.h"

#define RAY_HIDE_LIGHT 0b01  // Light blocks are not visible to this ray
#define RAY_PREVIEW  0b10

typedef struct {
    float3 origin;
    float3 direction;
    // The block (pointer into the block palette) that the ray is currently inside. 0 is air. Chunky tracks this
    // (Ray.currentMaterial) so rays do not hit the boundary between two cells of the same material.
    int material;
    int flags;
    // The normal of the last surface that the ray hit. If a ray leaves the water where it starts there is no new surface, and
    // Chunky uses this one.
    float3 surface;
} Ray;

typedef struct {
    float distance;
    // The material (pointer into the material palette) of the surface that was hit.
    int material;

    // The normal of the surface. This is the shading normal, which can differ from the geometry normal (water waves).
    float3 normal;
    // The normal of the real surface, which is used to keep rays from crossing the surface after a bounce.
    float3 geomNormal;
    float2 texCoord;
    // Where the color of the surface comes from, see COLORING_*.
    int coloring;

    // The blocks (pointers into the block palette) that the ray was inside before and after the hit.
    int prevBlock;
    int block;
} IntersectionRecord;

// The color of the material at the texture coordinates.
#define COLORING_TEXTURE 0
// The same, but a material that is opaque ignores the transparent parts of its texture.
#define COLORING_FULL_BLOCK 1
#define COLORING_WHITE 2
// The color is in the sample already.
#define COLORING_DONE 3

IntersectionRecord IntersectionRecord_new() {
    IntersectionRecord record;
    record.distance = HUGE_VALF;
    record.material = 0;
    record.normal = (float3) (0, 1, 0);
    record.geomNormal = (float3) (0, 1, 0);
    record.coloring = COLORING_TEXTURE;
    record.texCoord = (float2) (0, 0);
    record.prevBlock = 0;
    record.block = 0;
    return record;
}

#endif
