// A port of Chunky's CPU path tracer (se.llbit.chunky.renderer.scene.PathTracer). The CPU version is recursive, but every
// scattering event is an affine function of the color returned by the rest of the path:
//     color = additive + multiplier * nextColor
// so it is evaluated here iteratively by keeping a throughput (the product of all multipliers so far).

#ifndef CHUNKYCLPLUGIN_PATHTRACER_H
#define CHUNKYCLPLUGIN_PATHTRACER_H

#include "../opencl.h"
#include "rt.h"
#include "kernel.h"
#include "material.h"
#include "settings.h"
#include "sky.h"
#include "biomes.h"
#include "water.h"
#include "random.h"
#include "fog.h"

// Upper bounds on the number of loop iterations so that kernels always terminate.
#define PATH_MAX_ITERATIONS 512
#define SHADOW_MAX_ITERATIONS 128

// Calculate the attenuation of light travelling from `origin` in `direction` (towards the sun) through translucent
// geometry. The rgb components are the color tint and the w component is the fraction that is not absorbed.
// `medium` is the block that the ray starts inside. (PathTracer.getDirectLightAttenuation)
__attribute__((noinline))
float4 PathTracer_directLightAttenuation(Scene scene, image2d_array_t atlas, Settings settings,
        float3 origin, float3 direction, int medium) {
    float4 attenuation = (float4) (1, 1, 1, 1);

    Ray ray;
    ray.origin = origin;
    ray.direction = direction;
    ray.material = medium;
    ray.flags = RAY_HIDE_LIGHT;

    // Like Chunky, the distance is the distance since the start of the shadow ray.
    float distance = 0;

    for (int i = 0; i < SHADOW_MAX_ITERATIONS && attenuation.w > 0; i++) {
        ray.origin += direction * OFFSET;

        IntersectionRecord record = IntersectionRecord_new();
        MaterialSample sample;
        Material material;
        if (!closestIntersect(scene, atlas, ray, &record, &sample, &material)) {
            break;
        }
        distance += record.distance;

        float alpha = sample.color.w;
        float mult = 1 - alpha;
        attenuation.xyz *= sample.color.xyz * alpha + mult;
        attenuation.w *= mult;

        if (BlockPalette_isWater(scene.blockPalette, record.prevBlock)) {
            // Light is absorbed by the water.
            if (settings.waterVisibility == 0) {
                attenuation.w = 0;
            } else {
                attenuation.w *= exp(-distance / settings.waterVisibility);
            }
        }

        if ((settings.flags & FLAG_STRICT_DIRECT_LIGHT) &&
                BlockPalette_ior(scene.blockPalette, record.prevBlock) != material.ior) {
            attenuation.w = 0;
        }

        ray.origin += direction * record.distance;
        ray.material = record.block;
    }

    return attenuation;
}

// The origin of a ray that is reflected at a surface. Like Chunky, the ray is moved along the direction and, for the
// directions that are nearly tangent to the surface (which the correction of reflections that would go through the
// surface produces, and which are common on strongly tilted shading normals at grazing angles), also off the surface
// along the real normal: moving along such a direction is less than the spacing of floats at the height of the water.
//
// The normal of waves always points up out of the water. For a ray that hits the bottom of the water that is the wrong
// side of the surface, and Chunky moves the ray there: it is reflected, but it finds the water again at once and goes
// through it. The step has to be long enough for floats.
#define WAVE_OFFSET 1.0e-3f
float3 _PathTracer_reflectedOrigin(Material material, float3 hitPosition, float3 direction, float3 normal, float3 geomNormal, float incoming) {
    if ((material.flags & MATERIAL_FLAG_WATER) && dot(normal, geomNormal) * incoming > 0) {
        return hitPosition + normal * WAVE_OFFSET;
    }
    return hitPosition + direction * OFFSET + geomNormal * (incoming > 0 ? -OFFSET : OFFSET);
}

float _PathTracer_reassignTransmissivity(float from, float to, float other, float trans, float cap) {
    // Formula derived algebraically from this system:
    // (cap - to_new)/(cap - other_new) = (from - to)/(from - other), (cap + to_new + other_new)/3 = trans
    return (cap * (other - 2 * to + from) + (3 * trans) * (to - from)) / (other + to - 2 * from);
}

// The fraction of the samples that light a subsurface scattering material from behind (Scene.fSubSurface).
#define SUBSURFACE_PROBABILITY 0.3f

// The color that is transmitted through a translucent surface. (PathTracer.translucentRayColor)
float3 _PathTracer_transmission(float3 color, float absorption, Settings settings) {
    if (!(settings.flags & FLAG_FANCIER_TRANSLUCENCY)) {
        return (float3) (1 - absorption) + absorption * color;
    }

    float colorTrans = (color.x + color.y + color.z) / 3;
    float shouldTrans = 1 - absorption;
    float3 rgbTrans = (float3) (shouldTrans);
    if (colorTrans > 0) {
        rgbTrans = color * (shouldTrans / colorTrans);
    }

    float cap = settings.transmissivityCap;
    float maxTrans = fmax(rgbTrans.x, fmax(rgbTrans.y, rgbTrans.z));
    if (maxTrans > cap) {
        float3 t = rgbTrans;
        if (maxTrans == t.x) {
            rgbTrans.y = _PathTracer_reassignTransmissivity(t.x, t.y, t.z, shouldTrans, cap);
            rgbTrans.z = _PathTracer_reassignTransmissivity(t.x, t.z, t.y, shouldTrans, cap);
            rgbTrans.x = cap;
        } else if (maxTrans == t.y) {
            rgbTrans.x = _PathTracer_reassignTransmissivity(t.y, t.x, t.z, shouldTrans, cap);
            rgbTrans.z = _PathTracer_reassignTransmissivity(t.y, t.z, t.x, shouldTrans, cap);
            rgbTrans.y = cap;
        } else {
            rgbTrans.y = _PathTracer_reassignTransmissivity(t.z, t.y, t.x, shouldTrans, cap);
            rgbTrans.x = _PathTracer_reassignTransmissivity(t.z, t.x, t.y, shouldTrans, cap);
            rgbTrans.z = cap;
        }
    }
    return rgbTrans;
}

// The fog on the way from the start of a path segment to the surface at `endPoint`. Returns the fraction of the light of
// the surface that makes it through the fog and the light that the fog scatters into the ray.
// `airDistance` is the distance through air (and water), `distance` the total length of the segment.
__attribute__((noinline))
void _PathTracer_segmentFog(Scene scene, image2d_array_t atlas, Settings settings, Sun sun, Random random,
        float3 segOrigin, float3 segDirection, float airDistance, float distance, float3 endPoint,
        float3* inscatter, float* extinction) {
    *extinction = 1;
    *inscatter = (float3) (0);
    if (settings.fogMode == FOG_NONE || airDistance <= 0) {
        return;
    }
    // Test if the sun lights the fog at a random point of the segment, which gives the amount of inscatter.
    float offset = Fog_sampleGroundScatterOffset(settings, random, distance, segOrigin.y, endPoint.y, segDirection.y);
    float3 point = segOrigin + segDirection * offset;
    float3 sunDirection = Sun_sampleDirection(sun, random);
    float4 scatter = PathTracer_directLightAttenuation(scene, atlas, settings, point, sunDirection, 0);
    Fog_ground(settings, airDistance, segOrigin.y, endPoint.y, segDirection.y, scatter, offset, extinction, inscatter);
}

// Add the fog to the color of the sky seen by a ray.
__attribute__((noinline))
float3 _PathTracer_skyFog(Scene scene, image2d_array_t atlas, Settings settings, Sun sun, Random random,
        float3 segOrigin, float3 segDirection, Ray ray, float3 sky) {
    float4 scatter = (float4) (0);
    if (settings.fogMode == FOG_LAYERED) {
        float offset = Fog_sampleSkyScatterOffset(settings, random, ray.origin.y, ray.direction.y);
        float3 point = segOrigin + segDirection * offset;
        float3 sunDirection = Sun_sampleDirection(sun, random);
        scatter = PathTracer_directLightAttenuation(scene, atlas, settings, point, sunDirection, 0);
    }
    return Fog_sky(settings, ray.direction, ray.origin.y, scatter, sky);
}

// The fog code is large and rarely used, so it is not inlined into the path tracing loop. These wrappers skip the call
// when there is no fog.
void PathTracer_segmentFog(Scene scene, image2d_array_t atlas, Settings settings, Sun sun, Random random,
        float3 segOrigin, float3 segDirection, float airDistance, float distance, float3 endPoint,
        float3* inscatter, float* extinction) {
    *extinction = 1;
    *inscatter = (float3) (0);
    if (settings.fogMode != FOG_NONE && airDistance > 0) {
        _PathTracer_segmentFog(scene, atlas, settings, sun, random, segOrigin, segDirection, airDistance, distance,
                endPoint, inscatter, extinction);
    }
}

float3 PathTracer_skyFog(Scene scene, image2d_array_t atlas, Settings settings, Sun sun, Random random,
        float3 segOrigin, float3 segDirection, Ray ray, float3 sky) {
    if (settings.fogMode == FOG_NONE) {
        return sky;
    }
    return _PathTracer_skyFog(scene, atlas, settings, sun, random, segOrigin, segDirection, ray, sky);
}

// Trace a path and return the color that arrives at the start of the ray. The ray starts inside the block
// `ray.material` (0 is air).
float3 PathTracer_trace(
        Scene scene,
        image2d_array_t atlas,
        image2d_t skyTexture,
        image2d_t skyApparentTexture,
        Sun sun,
        Settings settings,
        Ray ray,
        Random random
) {
    float3 color = (float3) (0);
    float3 throughput = (float3) (1);
    int depth = 0;
    // True until the first diffuse reflection (Ray.specular).
    bool specular = true;
    // Rays that start far away from the world start at the world instead. The distance until there still counts.
    float skipped = Scene_advanceToWorld(scene, &ray);
    // The distance that the ray has travelled since its last bounce (Ray.distance).
    float distance = skipped;
    // The start of the current path segment (the part of the path between two bounces) and the distance that the
    // segment travelled through air. The fog of a segment depends on them.
    float3 segOrigin = ray.origin;
    float3 segDirection = ray.direction;
    float airDistance = 0;
    bool newSegment = true;

    for (int iteration = 0; iteration < PATH_MAX_ITERATIONS; iteration++) {
        if (newSegment) {
            segOrigin = ray.origin - ray.direction * skipped;
            segDirection = ray.direction;
            airDistance = skipped;
            skipped = 0;
            newSegment = false;
        }

        // Light blocks are only visible to rays that have been diffusely reflected, and only if emitters are enabled.
        ray.flags &= ~RAY_HIDE_LIGHT;
        if (!(settings.flags & FLAG_EMITTERS_ENABLED) || depth >= settings.rayDepth - 1 || specular) {
            ray.flags |= RAY_HIDE_LIGHT;
        }

        IntersectionRecord record = IntersectionRecord_new();
        MaterialSample sample;
        Material material;

        bool hit = closestIntersect(scene, atlas, ray, &record, &sample, &material);
        if (settings.flags & FLAG_DEBUG_VIEW) {
            if (!hit) return (float3) (0, 0, 1);
            return (record.normal * 0.5f + 0.5f) * (0.5f + 0.5f * clamp(sample.color.w, 0.0f, 1.0f)) * fmin(1.0f, sample.color.x + sample.color.y + sample.color.z + 0.2f);
        }

        if (!hit) {
            if (BlockPalette_isWater(scene.blockPalette, ray.material)) {
                // Rays that leave the water without hitting anything see nothing, except for the fog.
                float fogExtinction;
                float3 fogInscatter;
                PathTracer_segmentFog(scene, atlas, settings, sun, random, segOrigin, segDirection, airDistance,
                        distance, ray.origin, &fogInscatter, &fogExtinction);
                color += throughput * fogInscatter;
                break;
            }
            float3 sky;
            float3 sunColor;
            if (depth == 0) {
                // Direct sky hit.
                if (settings.flags & FLAG_TRANSPARENT_SKY) {
                    break;
                }
                sky = Sky_lookup(skyApparentTexture, ray.direction);
                if (Sun_intersect(sun, atlas, ray.direction, &sunColor)) {
                    sky += sunColor;
                }
            } else if (specular) {
                // Indirect sky hit - specular color.
                sky = Sky_lookup(skyTexture, ray.direction);
                if (Sun_intersect(sun, atlas, ray.direction, &sunColor)) {
                    sky += sunColor;
                }
            } else {
                // Indirect sky hit - diffuse color.
                sky = Sky_lookup(skyTexture, ray.direction);
                if ((settings.flags & FLAG_DIFFUSE_SUN) && Sun_intersectDiffuse(sun, atlas, ray.direction, &sunColor)) {
                    sky += sunColor * sun.luminosity;
                }
            }
            if (depth == 0 || specular) {
                sky = PathTracer_skyFog(scene, atlas, settings, sun, random, segOrigin, segDirection, ray, sky);
            }
            float fogExtinction;
            float3 fogInscatter;
            PathTracer_segmentFog(scene, atlas, settings, sun, random, segOrigin, segDirection, airDistance, distance,
                    ray.origin, &fogInscatter, &fogExtinction);
            color += throughput * (sky * fogExtinction + fogInscatter);
            break;
        }

        float3 hitPosition = ray.origin + ray.direction * record.distance;
        int prevBlock = record.prevBlock;
        int curBlock = record.block;
        distance += record.distance;
        if (BlockPalette_isAir(scene.blockPalette, prevBlock) || BlockPalette_isWater(scene.blockPalette, prevBlock)) {
            airDistance = distance;
        }

        float3 albedo = sample.color.xyz;
        float alpha = sample.color.w;

        float pSpecular = sample.specular;
        float pDiffuse = alpha;
        float pAbsorb = alpha;
        if (settings.flags & FLAG_FANCIER_TRANSLUCENCY) {
            float maxColor = fmax(albedo.x, fmax(albedo.y, albedo.z));
            pDiffuse = 1 - pow(1 - alpha, maxColor);
            pAbsorb = 1 - (1 - alpha) / (1 - pDiffuse + EPS);
        }

        float n1 = BlockPalette_ior(scene.blockPalette, prevBlock);
        float n2 = material.ior;

        if (alpha + pSpecular < EPS && n1 == n2) {
            // Transmission without refraction. This can happen when the ray passes through a transparent material into
            // another. It can also happen for example when passing through a transparent part of an otherwise solid
            // object. This is not a scattering event.
            ray.origin = hitPosition;
            ray.material = curBlock;
            continue;
        }

        if (depth + 1 >= settings.rayDepth) {
            if (depth == 0) {
                // The surface is not shaded, but the fog in front of it still scatters light. (Chunky ignores this for
                // all rays but the first.)
                float fogExtinction;
                float3 fogInscatter;
                PathTracer_segmentFog(scene, atlas, settings, sun, random, segOrigin, segDirection, distance, distance,
                        hitPosition, &fogInscatter, &fogExtinction);
                color += throughput * fogInscatter;
            }
            break;
        }
        depth++;

        {
            // Fog between the start of this path segment and the surface.
            float fogExtinction;
            float3 fogInscatter;
            PathTracer_segmentFog(scene, atlas, settings, sun, random, segOrigin, segDirection, airDistance, distance,
                    hitPosition, &fogInscatter, &fogExtinction);
            color += throughput * fogInscatter;
            throughput *= fogExtinction;
            newSegment = true;
        }

        if (BlockPalette_isWater(scene.blockPalette, prevBlock)) {
            // The ray travelled through water: render the water fog effect.
            if (settings.waterVisibility == 0) {
                break;
            }
            throughput *= exp(-distance / settings.waterVisibility);
        }
        distance = 0;

        // Like Chunky, use the normal that the hit function reports even if it is not facing the ray (for example when a
        // ray hits the inside of a box). Directions that end up on the wrong side of the surface are corrected below
        // using the normal of the real surface (the shading normal can be different, for example on waves).
        float3 hitNormal = record.normal;
        float3 geomNormal = record.geomNormal;
        float3 normal = hitNormal;
        float incoming = dot(geomNormal, ray.direction);

        float pMetal = sample.metalness;
        bool doMetal = pMetal > EPS && Random_nextFloat(random) < pMetal;
        if (doMetal || (pSpecular > EPS && Random_nextFloat(random) < pSpecular)) {
            // Specular reflection. Metals tint the reflection with the albedo.
            float3 direction = _Material_specularReflection(record, sample, ray, random);
            if (doMetal) {
                throughput *= albedo;
            }
            ray.direction = direction;
            ray.origin = _PathTracer_reflectedOrigin(material, hitPosition, direction, hitNormal, geomNormal, incoming);
            // The ray bounced back into the medium it came from.
            ray.material = prevBlock;
        } else if (Random_nextFloat(random) < pDiffuse) {
            // Diffuse reflection.
            if ((settings.flags & FLAG_EMITTERS_ENABLED) && sample.emittance > EPS) {
                // Quadratic emittance mapping, so a pixel that's 50% darker will emit only 25% as much light.
                color += throughput * albedo * albedo * (sample.emittance * settings.emitterIntensity);
            }

            if (settings.flags & FLAG_SUN_SAMPLING) {
                // Next event estimation: sample the sun directly.
                float3 sunDirection = Sun_sampleDirection(sun, random);
                float cosine = dot(sunDirection, normal);
                bool frontLight = cosine > 0;
                // Materials with subsurface scattering are also lit from behind, on a part of the samples.
                if (frontLight || (sample.subsurface && Random_nextFloat(random) < SUBSURFACE_PROBABILITY)) {
                    float3 lightOrigin = frontLight ? hitPosition : hitPosition - normal * OFFSET;
                    float4 attenuation = PathTracer_directLightAttenuation(
                            scene, atlas, settings, lightOrigin, sunDirection, prevBlock);
                    if (attenuation.w > 0) {
                        float mult = fabs(cosine);
                        if (settings.flags & FLAG_SUN_LUMINOSITY) {
                            mult /= sun.luminosity;
                        }
                        float3 direct = attenuation.xyz * (attenuation.w * mult);
                        color += throughput * albedo * direct * sun.emittance;
                    }
                }
            }

            throughput *= albedo;
            float3 direction = _Material_diffuseReflection(record, random);
            if (signbit(dot(geomNormal, direction)) == signbit(incoming)) {
                // The new direction goes through the surface. Make it tangent to the surface, on the side of the ray.
                float factor = (incoming > 0 ? -EPS : EPS) - dot(direction, geomNormal);
                direction = normalize(direction + factor * geomNormal);
            }
            ray.direction = direction;
            ray.origin = hitPosition + direction * OFFSET;
            ray.material = prevBlock;
            specular = false;
        } else if (n1 != n2) {
            // Refraction (and Fresnel reflection) at the boundary between two materials.
            bool doRefraction = (material.flags & MATERIAL_FLAG_REFRACTIVE) ||
                    (BlockPalette_mediumFlags(scene.blockPalette, prevBlock) & BLOCK_MEDIUM_REFRACTIVE);

            float n1n2 = n1 / n2;
            float cosTheta = -dot(hitNormal, ray.direction);
            float radicand = 1 - n1n2 * n1n2 * (1 - cosTheta * cosTheta);
            if (doRefraction && radicand < EPS) {
                // Total internal reflection.
                float3 direction = _Material_specularReflection(record, sample, ray, random);
                ray.direction = direction;
                ray.origin = _PathTracer_reflectedOrigin(material, hitPosition, direction, hitNormal, geomNormal, incoming);
                ray.material = prevBlock;
            } else {
                // Angle-dependent reflectance using the Fresnel equation approximation (Schlick).
                float a = n1n2 - 1;
                float b = n1n2 + 1;
                float R0 = a * a / (b * b);
                float c = 1 - cosTheta;
                float Rtheta = R0 + (1 - R0) * c * c * c * c * c;

                if (Random_nextFloat(random) < Rtheta) {
                    float3 direction = _Material_specularReflection(record, sample, ray, random);
                    ray.direction = direction;
                    ray.origin = _PathTracer_reflectedOrigin(material, hitPosition, direction, hitNormal, geomNormal, incoming);
                    ray.material = prevBlock;
                } else {
                    float3 direction = ray.direction;
                    float3 origin = hitPosition;
                    if (doRefraction) {
                        float t2 = sqrt(radicand);
                        if (cosTheta > 0) {
                            direction = n1n2 * ray.direction + (n1n2 * cosTheta - t2) * hitNormal;
                        } else {
                            direction = n1n2 * ray.direction - (-n1n2 * cosTheta - t2) * hitNormal;
                        }
                        direction = normalize(direction);

                        // Make sure that the refracted ray is on the other side of the surface than it came from.
                        if (signbit(dot(geomNormal, direction)) != signbit(incoming)) {
                            float factor = (incoming > 0 ? -EPS : EPS) - dot(direction, geomNormal);
                            direction = normalize(direction + factor * geomNormal);
                        }
                        origin = hitPosition + direction * OFFSET;
                    }
                    throughput *= _PathTracer_transmission(albedo, pAbsorb, settings);
                    ray.direction = direction;
                    ray.origin = origin;
                    ray.material = curBlock;
                }
            }
        } else {
            // Transmission without refraction.
            throughput *= _PathTracer_transmission(albedo, pAbsorb, settings);
            ray.origin = hitPosition + ray.direction * OFFSET;
            ray.material = curBlock;
        }
    }

    return color;
}

#endif
