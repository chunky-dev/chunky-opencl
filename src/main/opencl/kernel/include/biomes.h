#ifndef CHUNKYCLPLUGIN_BIOMES_H
#define CHUNKYCLPLUGIN_BIOMES_H

#include "../opencl.h"
#include "material.h"

// Biome tints. The layout of the biome data must match PackedBiomes.java.
#define BIOMES_HEADER_SIZE 12
#define BIOMES_PALETTE_ENTRY_SIZE 12

// Grid value of chunks that are not loaded.
#define BIOMES_UNLOADED (-1)

// The grid entry of the chunk that contains `position` (in octree space). Positions outside of the grid are not loaded.
int Biomes_gridEntry(__global const int* data, float3 position, int* wx, int* wz) {
    *wx = (int) floor(position.x) + data[0];
    *wz = (int) floor(position.z) + data[1];
    int cx = (*wx >> 4) - data[2];
    int cz = (*wz >> 4) - data[3];
    if (cx >= 0 && cz >= 0 && cx < data[4] && cz < data[5]) {
        return data[data[7] + cz * data[4] + cx];
    }
    return BIOMES_UNLOADED;
}

// Is the chunk that contains `position` (in octree space) loaded? (Chunky's Scene.isChunkLoaded)
bool Biomes_isLoaded(__global const int* data, float3 position) {
    int wx, wz;
    return Biomes_gridEntry(data, position, &wx, &wz) != BIOMES_UNLOADED;
}

// The biome colors of the block that contains `position` (in octree space).
float3 Biomes_color(__global const int* data, int tintType, float3 position) {
    int wx, wz;
    int grid = Biomes_gridEntry(data, position, &wx, &wz);

    // Columns without data use the first palette entry.
    int entry = 0;
    if (grid != BIOMES_UNLOADED) {
        if (grid < 0) {
            entry = grid & 0x7FFFFFFF;
        } else {
            entry = data[data[8] + grid * 256 + (wz & 15) * 16 + (wx & 15)];
        }
    }

    int offset = BIOMES_HEADER_SIZE + entry * BIOMES_PALETTE_ENTRY_SIZE;
    switch (tintType) {
        case TINT_BIOME_GRASS:
            break;
        case TINT_BIOME_FOLIAGE:
            offset += 3;
            break;
        case TINT_BIOME_DRY_FOLIAGE:
            offset += 6;
            break;
        default:
            offset += 9;
            break;
    }
    return (float3) (as_float(data[offset]), as_float(data[offset + 1]), as_float(data[offset + 2]));
}

// The tint that has to be applied to the color of a surface of the given material.
// `position` is a point just behind the surface that was hit, which determines the block (and thus the biome).
float3 Material_biomeTint(Material material, __global const int* biomeData, float3 position) {
    switch (material.tint) {
        case TINT_BIOME_GRASS:
        case TINT_BIOME_FOLIAGE:
        case TINT_BIOME_DRY_FOLIAGE:
        case TINT_BIOME_WATER:
            return Biomes_color(biomeData, material.tint, position);
        default:
            return (float3) (1, 1, 1);
    }
}

#endif
