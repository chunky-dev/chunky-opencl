#ifndef CHUNKYCLPLUGIN_FOG_H
#define CHUNKYCLPLUGIN_FOG_H

#include "../opencl.h"
#include "random.h"
#include "settings.h"

// Port of Chunky's Fog class.
#define FOG_NONE 0
#define FOG_UNIFORM 1
#define FOG_LAYERED 2

#define FOG_EXTINCTION_FACTOR 0.04f
#define FOG_LIMIT 30000.0f

// Prevents numerical errors or division by 0 when dy is close to 0.
float _Fog_clampDy(float dy) {
    const float epsilon = 0.00001f;
    if (dy > 0) {
        if (dy < epsilon) {
            return epsilon;
        }
    } else if (dy > -epsilon) {
        return -epsilon;
    }
    return dy;
}

// Cumulative distribution function of the logistic distribution that describes the density of a fog layer.
float _Fog_cdf(float layerY, float breadthInv, float y) {
    return 1.0f / (1.0f + exp((layerY - y) * breadthInv));
}

// The fraction of the light that is not absorbed by layered fog on the way from height y1 to y2.
float _Fog_layeredExtinction(Settings settings, float dy, float y1, float y2) {
    float total = 0;
    for (int i = 0; i < settings.fogLayerCount; i++) {
        float layerY = as_float(settings.fogLayers[i * 4]);
        float breadthInv = as_float(settings.fogLayers[i * 4 + 2]);
        float density = as_float(settings.fogLayers[i * 4 + 3]);
        total += density * (_Fog_cdf(layerY, breadthInv, y1) - _Fog_cdf(layerY, breadthInv, y2));
    }
    return exp(total / _Fog_clampDy(dy));
}

// Pick the distance along a ray at which the scattering of layered fog is sampled. Only works for one layer, like
// Chunky's.
float _Fog_sampleLayeredOffset(Settings settings, Random random, float y1, float y2, float dy) {
    if (settings.fogLayerCount == 0) {
        return EPS;
    }
    float layerY = as_float(settings.fogLayers[0]);
    float breadth = as_float(settings.fogLayers[1]);
    float breadthInv = as_float(settings.fogLayers[2]);
    float y1v = _Fog_cdf(layerY, breadthInv, y1);
    float y2v = _Fog_cdf(layerY, breadthInv, y2);
    float middle = y1v + Random_nextFloat(random) * (y2v - y1v);
    middle = clamp(middle, 1e-7f, 1 - 1e-7f);
    // Quantile function of the logistic distribution.
    float offsetY = log(middle / (1 - middle)) * breadth + layerY;
    return (offsetY - y1) / _Fog_clampDy(dy);
}

// The distance from the start of a segment at which the sun is tested to find out how much of the fog is lit.
// `distance` is the distance to the end of the segment, `startY` and `endY` the heights of its end points.
float Fog_sampleGroundScatterOffset(Settings settings, Random random, float distance, float startY, float endY, float dy) {
    if (settings.fogMode == FOG_UNIFORM) {
        return clamp(distance * Random_nextFloat(random), EPS, fmax(distance - EPS, EPS));
    }
    return _Fog_sampleLayeredOffset(settings, random, startY, endY, dy);
}

float Fog_sampleSkyScatterOffset(Settings settings, Random random, float y1, float dy) {
    float y2 = dy > 0 ? settings.fogYMax : settings.fogYMin;
    return _Fog_sampleLayeredOffset(settings, random, y1, y2, dy);
}

// The fog between the start and the end of a segment of a path that ends at a surface. The fog absorbs the light that
// comes from the surface (multiply with `extinction`) and scatters light from the sun into the ray (add `inscatter`).
// `scatterLight` is the sun light that reaches the sampled point (rgb: tint, w: visibility).
void Fog_ground(Settings settings, float airDistance, float startY, float endY, float dy, float4 scatterLight,
        float scatterOffset, float* extinction, float3* inscatter) {
    *extinction = 1;
    *inscatter = (float3) (0);
    if (settings.fogMode == FOG_UNIFORM) {
        float fogDensity = settings.fogUniformDensity * FOG_EXTINCTION_FACTOR;
        float e = exp(-airDistance * fogDensity);
        *extinction = e;
        if (scatterLight.w > EPS) {
            float scatter = scatterLight.w;
            if (settings.flags & FLAG_FAST_FOG) {
                scatter *= (1 - e);
            } else {
                scatter *= airDistance * fogDensity * exp(-scatterOffset * fogDensity);
            }
            *inscatter = scatterLight.xyz * settings.fogColor * scatter;
        }
    } else if (settings.fogMode == FOG_LAYERED) {
        float e = _Fog_layeredExtinction(settings, dy, startY, endY);
        *extinction = e;
        if (scatterLight.w > EPS) {
            *inscatter = scatterLight.xyz * settings.fogColor * ((1 - e) * scatterLight.w);
        }
    }
}

// Apply the sky fog to the color of the sky seen along a ray that starts at height y1 and goes in `direction`.
float3 Fog_sky(Settings settings, float3 direction, float y1, float4 scatterLight, float3 color) {
    if (settings.fogMode == FOG_UNIFORM) {
        if (settings.fogUniformDensity > 0) {
            float fog;
            if (direction.y > 0) {
                fog = 1 - direction.y;
                fog *= fog;
            } else {
                fog = 1;
            }
            fog *= settings.fogSkyDensity;
            return (1 - fog) * color + fog * settings.fogColor;
        }
    } else if (settings.fogMode == FOG_LAYERED) {
        float dy = direction.y;
        float e = _Fog_layeredExtinction(settings, dy, y1, y1 + dy * FOG_LIMIT);
        color *= e;
        if (scatterLight.w > EPS) {
            color += scatterLight.xyz * settings.fogColor * ((1 - e) * scatterLight.w);
        }
    }
    return color;
}

#endif
