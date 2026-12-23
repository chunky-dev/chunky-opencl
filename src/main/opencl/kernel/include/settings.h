#ifndef CHUNKYCLPLUGIN_SETTINGS_H
#define CHUNKYCLPLUGIN_SETTINGS_H

#include "../opencl.h"

// Render settings. Layout must match PackedSettings.java.
#define SETTING_RAY_DEPTH 0
#define SETTING_FLAGS 1
#define SETTING_EMITTER_INTENSITY 2
#define SETTING_TRANSMISSIVITY_CAP 3
#define SETTING_WATER_BLOCK 4
#define SETTING_WATER_OPACITY 5
#define SETTING_WATER_VISIBILITY 6
#define SETTING_WATER_COLOR 7
#define SETTING_WATER_SHADER 10
#define SETTING_SIMPLEX_ITERATIONS 11
#define SETTING_SIMPLEX_FREQUENCY 12
#define SETTING_SIMPLEX_AMPLITUDE 13
#define SETTING_SIMPLEX_SPEED 14
#define SETTING_ANIMATION_TIME 15
#define SETTING_WATER_PLANE_HEIGHT 16
#define SETTING_FOG_MODE 17
#define SETTING_FOG_UNIFORM_DENSITY 18
#define SETTING_FOG_SKY_DENSITY 19
#define SETTING_FOG_COLOR 20
#define SETTING_FOG_Y_MIN 23
#define SETTING_FOG_Y_MAX 24
#define SETTING_FOG_LAYER_COUNT 25
#define SETTING_CLOUD_SIZE 26
#define SETTING_CLOUD_OFFSET 27
#define SETTING_ORIGIN 30
#define SETTING_WATER_NORMAL_MAP_WIDTH 33
#define SETTING_WATER_PLANE_COLOR_SCALE 34
#define SETTING_FOG_LAYERS 35

#define FLAG_EMITTERS_ENABLED (1 << 0)
#define FLAG_FANCIER_TRANSLUCENCY (1 << 1)
#define FLAG_TRANSPARENT_SKY (1 << 2)
#define FLAG_SUN_SAMPLING (1 << 3)
#define FLAG_DIFFUSE_SUN (1 << 4)
#define FLAG_STRICT_DIRECT_LIGHT (1 << 5)
#define FLAG_SUN_LUMINOSITY (1 << 6)
#define FLAG_IMPORTANCE_SAMPLING (1 << 7)
#define FLAG_CUSTOM_WATER_COLOR (1 << 8)
#define FLAG_WATER_PLANE (1 << 9)
#define FLAG_WATER_PLANE_CLIP (1 << 10)
#define FLAG_FAST_FOG (1 << 11)
#define FLAG_CLOUDS (1 << 12)
#define FLAG_DEBUG_VIEW (1 << 30)

// Water shading strategies.
#define WATER_SHADER_STILL 0
#define WATER_SHADER_SIMPLEX 1
#define WATER_SHADER_TILED_NORMALMAP 2

typedef struct {
    int rayDepth;
    int flags;
    float emitterIntensity;
    float transmissivityCap;

    // The block (a pointer into the block palette) that represents water for rays that start under water.
    int waterBlock;
    float waterOpacity;
    float waterVisibility;
    float3 customWaterColor;
    int waterShader;
    int simplexIterations;
    float simplexFrequency;
    float simplexAmplitude;
    float simplexSpeed;
    float animationTime;

    // Height of the water plane (in octree space), if FLAG_WATER_PLANE is set.
    float waterPlaneHeight;
    // Chunky colours the water plane with an unmultiplied texel of the water texture, where the water blocks use the
    // average of the texture multiplied with its alpha. This is the factor between those two (1 / average alpha).
    float waterPlaneColorScale;

    // Fog (see fog.h).
    int fogMode;
    float fogUniformDensity;
    float fogSkyDensity;
    float3 fogColor;
    // The y range that the sky fog samples its scattering point in.
    float fogYMin;
    float fogYMax;
    int fogLayerCount;
    // For every layer: y (in octree space), breadth, 1 / breadth, density.
    __global const int* fogLayers;

    // Clouds: the size of a cloud cell, the offset of the cloud layer (the y is its height) and the bitmap of the clouds
    // (256x256 bits, row after row). The cloud layer uses world coordinates, so the origin of the scene is needed.
    float cloudSize;
    float3 cloudOffset;
    int3 sceneOrigin;
    __global const int* cloudBits;

    // The normal map of the tiled normal map water shader: width * width texels of two floats (dx, dz).
    int waterNormalMapWidth;
    __global const int* waterNormalMap;
} Settings;

Settings Settings_new(__global const int* data) {
    Settings s;
    s.rayDepth = data[SETTING_RAY_DEPTH];
    s.flags = data[SETTING_FLAGS];
    s.emitterIntensity = as_float(data[SETTING_EMITTER_INTENSITY]);
    s.transmissivityCap = as_float(data[SETTING_TRANSMISSIVITY_CAP]);
    s.waterBlock = data[SETTING_WATER_BLOCK];
    s.waterOpacity = as_float(data[SETTING_WATER_OPACITY]);
    s.waterVisibility = as_float(data[SETTING_WATER_VISIBILITY]);
    s.customWaterColor = (float3) (as_float(data[SETTING_WATER_COLOR]), as_float(data[SETTING_WATER_COLOR + 1]),
                                   as_float(data[SETTING_WATER_COLOR + 2]));
    s.waterShader = data[SETTING_WATER_SHADER];
    s.simplexIterations = data[SETTING_SIMPLEX_ITERATIONS];
    s.simplexFrequency = as_float(data[SETTING_SIMPLEX_FREQUENCY]);
    s.simplexAmplitude = as_float(data[SETTING_SIMPLEX_AMPLITUDE]);
    s.simplexSpeed = as_float(data[SETTING_SIMPLEX_SPEED]);
    s.animationTime = as_float(data[SETTING_ANIMATION_TIME]);
    s.waterPlaneHeight = as_float(data[SETTING_WATER_PLANE_HEIGHT]);
    s.waterPlaneColorScale = as_float(data[SETTING_WATER_PLANE_COLOR_SCALE]);
    s.fogMode = data[SETTING_FOG_MODE];
    s.fogUniformDensity = as_float(data[SETTING_FOG_UNIFORM_DENSITY]);
    s.fogSkyDensity = as_float(data[SETTING_FOG_SKY_DENSITY]);
    s.fogColor = (float3) (as_float(data[SETTING_FOG_COLOR]), as_float(data[SETTING_FOG_COLOR + 1]),
                           as_float(data[SETTING_FOG_COLOR + 2]));
    s.fogYMin = as_float(data[SETTING_FOG_Y_MIN]);
    s.fogYMax = as_float(data[SETTING_FOG_Y_MAX]);
    s.fogLayerCount = data[SETTING_FOG_LAYER_COUNT];
    s.fogLayers = data + SETTING_FOG_LAYERS;
    s.cloudSize = as_float(data[SETTING_CLOUD_SIZE]);
    s.cloudOffset = (float3) (as_float(data[SETTING_CLOUD_OFFSET]), as_float(data[SETTING_CLOUD_OFFSET + 1]),
                              as_float(data[SETTING_CLOUD_OFFSET + 2]));
    s.sceneOrigin = (int3) (data[SETTING_ORIGIN], data[SETTING_ORIGIN + 1], data[SETTING_ORIGIN + 2]);
    s.cloudBits = data + SETTING_FOG_LAYERS + 4 * s.fogLayerCount;
    s.waterNormalMapWidth = data[SETTING_WATER_NORMAL_MAP_WIDTH];
    s.waterNormalMap = s.cloudBits + ((s.flags & FLAG_CLOUDS) ? 256 * 256 / 32 : 0);
    return s;
}

#endif
