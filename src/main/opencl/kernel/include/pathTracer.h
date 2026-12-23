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
#include "camera.h"

// An upper bound for the number of rays of a path, so that kernels always terminate.
#define PATH_MAX_RAYS 512

// The origin of a ray that is reflected at a surface. Like Chunky, the ray is moved along the direction and, for the
// directions that are nearly tangent to the surface (which the correction of reflections that would go through the
// surface produces, and which are common on strongly tilted shading normals at grazing angles), also off the surface
// along the real normal: moving along such a direction is less than the spacing of floats at the height of the water.
//
// The normal of waves always points up out of the water. For a ray that hits the bottom of the water that is the wrong
// side of the surface, and Chunky moves the ray there: it is reflected, but it finds the water again at once and goes
// through it. The step has to be long enough for floats.
#define WAVE_OFFSET 1.0e-3f
float3 _PathTracer_reflectedOrigin(Material material, float3 hitPosition, float3 direction, float3 normal, float3 geomNormal,
        float incoming) {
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

// A ray towards the sun that has to be traced. If nothing is in the way, it adds `light` to the color of the pixel.
typedef struct {
    float3 origin;
    float3 direction;
    float3 light;
    int material;
    bool pending;
} ShadowRay;

// The fog on the way from the start of a path segment to its end at `endPoint`. Returns the fraction of the light from the
// end that makes it through the fog. The light of the sun that the fog scatters into the ray depends on a shadow ray from a
// random point of the segment, which is returned in `shadowRay` (`throughput` is the weight of the segment).
// `airDistance` is the distance through air (and water), `distance` the total length of the segment.
float PathTracer_segmentFog(Settings settings, Sun sun, Random random, float3 segOrigin, float3 direction, float airDistance,
        float distance, float3 endPoint, float3 throughput, ShadowRay* shadowRay) {
    if (!HAS_FEATURE(FEATURE_FOG) || settings.fogMode == FOG_NONE || airDistance <= 0) {
        return 1;
    }
    float offset = Fog_sampleGroundScatterOffset(settings, random, distance, segOrigin.y, endPoint.y, direction.y);
    float extinction;
    float3 inscatter;
    Fog_ground(settings, airDistance, segOrigin.y, endPoint.y, direction.y, (float4) (1, 1, 1, 1), offset, &extinction, &inscatter);
    shadowRay->origin = segOrigin + direction * offset;
    shadowRay->direction = Sun_sampleDirection(sun, random);
    shadowRay->light = throughput * inscatter;
    shadowRay->material = 0;
    shadowRay->pending = true;
    return extinction;
}

// The step between the seeds of the samples of a pixel.
#define SAMPLE_SEED_STEP 7919

// Trace a number of paths for a pixel and return the sum of the colors.
//
// There is only one loop: every iteration traces one ray, which can be a part of the path or a ray towards the sun, and when a
// path is finished the next one starts. A GPU runs many pixels in lockstep, so with a loop for every purpose all of them would
// have to wait for the slowest pixel at the end of every loop.
float3 PathTracer_render(
        Scene scene,
        image2d_array_t atlas,
        image2d_t skyTexture,
        image2d_t skyApparentTexture,
        Sun sun,
        Camera camera,
        int gid,
        unsigned int seed,
        int samples
) {
    Settings settings = scene.settings;
    float3 color = (float3) (0);

    // The state of the current path.
    unsigned int randomState;
    Random random = &randomState;
    Ray ray;
    float3 throughput;
    int depth;
    // True until the first diffuse reflection (Ray.specular).
    bool specular;
    // The distance that the ray has travelled since its last bounce (Ray.distance), and the part of it that was in air. The fog
    // depends on that.
    float distance;
    float airDistance;
    // Is the ray that is traced a shadow ray? The path goes on with `next` after the shadow rays, or ends.
    bool shadow;
    float3 shadowLight;
    Ray next;
    bool ended;
    ShadowRay fogRay;
    ShadowRay sunRay;

    // The number of rays of the current path, or the maximum if it is finished.
    int rays = PATH_MAX_RAYS;
    int sampleIndex = 0;

    while (true) {
        if (rays >= PATH_MAX_RAYS) {
            // Start the next path.
            if (sampleIndex >= samples) {
                break;
            }
            randomState = Random_seed(seed + sampleIndex * SAMPLE_SEED_STEP, gid);
            Random_nextState(random);
            ray = Camera_ray(camera, gid, random);
            // Rays that start under water start in the water block.
            ray.material = Scene_isInWater(scene, ray.origin) ? settings.waterBlock : 0;
            ray.flags = 0;
            ray.surface = (float3) (0, 1, 0);
            throughput = (float3) (1);
            depth = 0;
            specular = true;
            // Rays that start far away from the world start at the world instead, the distance until there still counts.
            distance = Scene_advanceToWorld(scene, &ray);
            airDistance = distance;
            shadow = false;
            shadowLight = (float3) (0);
            next = ray;
            ended = false;
            fogRay.pending = false;
            sunRay.pending = false;
            rays = 0;
            sampleIndex++;
        }
        rays++;

        // Light blocks are only visible to rays that have been diffusely reflected, and only if emitters are enabled.
        ray.flags &= ~RAY_HIDE_LIGHT;
        if (shadow || !(settings.flags & FLAG_EMITTERS_ENABLED) || depth >= settings.rayDepth - 1 || specular) {
            ray.flags |= RAY_HIDE_LIGHT;
        }

        IntersectionRecord record = IntersectionRecord_new();
        MaterialSample sample;
        Material material;
        bool hit = closestIntersect(scene, atlas, ray, &record, &sample, &material);

        if (settings.flags & FLAG_DEBUG_VIEW) {
            // The normals of what the camera sees.
            float3 surface = sample.color.xyz;
            return samples * (!hit ? (float3) (0, 0, 1) : (record.normal * 0.5f + 0.5f) *
                    (0.5f + 0.5f * clamp(sample.color.w, 0.0f, 1.0f)) * fmin(1.0f, surface.x + surface.y + surface.z + 0.2f));
        }

        if (shadow) {
            // PathTracer.getDirectLightAttenuation
            bool blocked = false;
            if (hit) {
                distance += record.distance;
                float alpha = sample.color.w;
                float through = 1 - alpha;
                if (BlockPalette_isWater(scene.blockPalette, record.prevBlock)) {
                    // Light is absorbed by the water.
                    through *= settings.waterVisibility == 0 ? 0 : exp(-distance / settings.waterVisibility);
                }
                if ((settings.flags & FLAG_STRICT_DIRECT_LIGHT) &&
                        BlockPalette_ior(scene.blockPalette, record.prevBlock) != material.ior) {
                    through = 0;
                }
                shadowLight *= (sample.color.xyz * alpha + (1 - alpha)) * through;
                blocked = through <= 0;
                if (!blocked) {
                    ray.origin += ray.direction * (record.distance + OFFSET);
                    ray.material = record.block;
                    continue;
                }
            }
            if (!blocked) {
                color += shadowLight;
            }
        } else if (!hit) {
            ended = true;
            float3 segOrigin = ray.origin - ray.direction * distance;
            if (BlockPalette_isWater(scene.blockPalette, ray.material)) {
                // Rays that leave the water without hitting anything see nothing, except for the fog.
                PathTracer_segmentFog(settings, sun, random, segOrigin, ray.direction, airDistance, distance, ray.origin,
                        throughput, &fogRay);
            } else if (depth == 0 && (settings.flags & FLAG_TRANSPARENT_SKY)) {
                // The sky is not drawn.
            } else {
                float3 sky;
                float3 sunColor;
                if (depth == 0 || specular) {
                    // The sky as the camera sees it, or in a reflection.
                    sky = Sky_lookup(depth == 0 ? skyApparentTexture : skyTexture, ray.direction);
                    if (Sun_intersect(sun, atlas, ray.direction, &sunColor)) {
                        sky += sunColor;
                    }
                } else {
                    // The sky as a source of light.
                    sky = Sky_lookup(skyTexture, ray.direction);
                    if ((settings.flags & FLAG_DIFFUSE_SUN) && Sun_intersectDiffuse(sun, atlas, ray.direction, &sunColor)) {
                        sky += sunColor * sun.luminosity;
                    }
                }
                float3 scattered = (float3) (0);
                if (HAS_FEATURE(FEATURE_FOG) && settings.fogMode != FOG_NONE && (depth == 0 || specular)) {
                    if (settings.fogMode == FOG_LAYERED) {
                        float offset = Fog_sampleSkyScatterOffset(settings, random, ray.origin.y, ray.direction.y);
                        sunRay.origin = segOrigin + ray.direction * offset;
                        sunRay.direction = Sun_sampleDirection(sun, random);
                        sunRay.material = 0;
                        sunRay.pending = true;
                        // The part of the light that the fog scatters.
                        scattered = Fog_sky(settings, ray.direction, ray.origin.y, (float4) (1, 1, 1, 1), (float3) (0));
                    }
                    sky = Fog_sky(settings, ray.direction, ray.origin.y, (float4) (0), sky);
                }
                float extinction = PathTracer_segmentFog(settings, sun, random, segOrigin, ray.direction, airDistance,
                        distance, ray.origin, throughput, &fogRay);
                color += throughput * sky * extinction;
                sunRay.light = throughput * scattered * extinction;
            }
        } else {
            float3 hitPosition = ray.origin + ray.direction * record.distance;
            int prevBlock = record.prevBlock;
            int curBlock = record.block;
            ray.surface = record.normal;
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

            float3 segOrigin = hitPosition - ray.direction * distance;
            if (depth + 1 >= settings.rayDepth) {
                // The surface is not shaded, but the fog in front of it still scatters light. (Chunky ignores this for all rays
                // but the first.)
                if (depth == 0) {
                    PathTracer_segmentFog(settings, sun, random, segOrigin, ray.direction, distance, distance, hitPosition,
                            throughput, &fogRay);
                }
                ended = true;
            } else {
                depth++;

                // Fog between the start of this path segment and the surface.
                throughput *= PathTracer_segmentFog(settings, sun, random, segOrigin, ray.direction, airDistance, distance,
                        hitPosition, throughput, &fogRay);
                airDistance = 0;

                if (BlockPalette_isWater(scene.blockPalette, prevBlock)) {
                    // The ray travelled through water: render the water fog effect.
                    throughput *= settings.waterVisibility == 0 ? 0 : exp(-distance / settings.waterVisibility);
                }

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
                    ray.origin = _PathTracer_reflectedOrigin(material, hitPosition, direction, hitNormal, geomNormal,
                            incoming);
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
                            float mult = fabs(cosine);
                            if (settings.flags & FLAG_SUN_LUMINOSITY) {
                                mult /= sun.luminosity;
                            }
                            sunRay.origin = frontLight ? hitPosition : hitPosition - normal * OFFSET;
                            sunRay.direction = sunDirection;
                            sunRay.light = throughput * albedo * sun.emittance * mult;
                            sunRay.material = prevBlock;
                            sunRay.pending = true;
                        }
                    }

                    throughput *= albedo;
                    float3 direction = _Material_diffuseReflection(record, random);
                    ray.origin = hitPosition + direction * OFFSET;
                    if (signbit(dot(geomNormal, direction)) == signbit(incoming)) {
                        // The new direction goes through the surface. Make it tangent to the surface, on the side of the ray.
                        // Chunky does this after moving the ray, so it starts behind the surface.
                        float factor = (incoming > 0 ? -EPS : EPS) - dot(direction, geomNormal);
                        direction = normalize(direction + factor * geomNormal);
                    }
                    ray.direction = direction;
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
                        ray.origin = _PathTracer_reflectedOrigin(material, hitPosition, direction, hitNormal, geomNormal,
                                incoming);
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
                            ray.origin = _PathTracer_reflectedOrigin(material, hitPosition, direction, hitNormal, geomNormal,
                                    incoming);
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
                next = ray;
            }
        }

        // The next ray.
        distance = 0;
        shadow = true;
        if (HAS_FEATURE(FEATURE_FOG) && fogRay.pending) {
            ray.origin = fogRay.origin + fogRay.direction * OFFSET;
            ray.direction = fogRay.direction;
            ray.material = fogRay.material;
            shadowLight = fogRay.light;
            fogRay.pending = false;
        } else if (sunRay.pending) {
            ray.origin = sunRay.origin + sunRay.direction * OFFSET;
            ray.direction = sunRay.direction;
            ray.material = sunRay.material;
            shadowLight = sunRay.light;
            sunRay.pending = false;
        } else if (ended) {
            rays = PATH_MAX_RAYS;
        } else {
            ray = next;
            shadow = false;
        }
    }

    return color;
}

#endif
