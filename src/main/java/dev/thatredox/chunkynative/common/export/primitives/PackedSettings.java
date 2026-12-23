package dev.thatredox.chunkynative.common.export.primitives;

import dev.thatredox.chunkynative.common.export.Packer;
import it.unimi.dsi.fastutil.ints.IntArrayList;
import se.llbit.chunky.block.minecraft.Water;
import se.llbit.chunky.renderer.SunSamplingStrategy;
import se.llbit.chunky.renderer.scene.Fog;
import se.llbit.chunky.renderer.scene.FogLayer;
import se.llbit.chunky.renderer.scene.Scene;
import se.llbit.chunky.world.Clouds;
import se.llbit.chunky.renderer.scene.SimplexWaterShader;
import se.llbit.chunky.renderer.scene.LegacyWaterShader;
import se.llbit.chunky.renderer.scene.StillWaterShader;
import se.llbit.chunky.resources.Texture;
import se.llbit.chunky.renderer.scene.WaterShader;
import se.llbit.log.Log;
import se.llbit.math.Vector3;

/**
 * Render settings that the kernels need. The layout must be kept in sync with {@code settings.h}.
 *
 * <pre>
 * 0: ray depth
 * 1: flags (see the FLAG_* constants)
 * 2: float emitter intensity
 * 3: float transmissivity cap
 * 4: the block that rays under water start in
 * 5: float water opacity
 * 6: float water visibility
 * 7-9: float rgb of the custom water color
 * 10: water shader (0 still, 1 simplex, 2 tiled normal map)
 * 11: simplex shader: number of iterations
 * 12: simplex shader: float base frequency
 * 13: simplex shader: float base amplitude
 * 14: simplex shader: float animation speed
 * 15: float animation time
 * 16: float height of the water plane in octree space
 * 17: fog mode (0 none, 1 uniform, 2 layered)
 * 18: float uniform fog density
 * 19: float sky fog density
 * 20-22: float rgb of the fog color
 * 23: float lowest y of the scene (the sky fog samples scattering between the camera and this or the highest y)
 * 24: float highest y of the scene
 * 25: number of fog layers
 * 26: float size of the clouds
 * 27-29: float offset of the clouds (the y is the height of the cloud layer)
 * 30-32: origin of the scene
 * 33: unused
 * 34...: the fog layers, 4 floats each: y in octree space, breadth, 1 / breadth, density
 * after the fog layers: if the clouds are enabled, the cloud bitmap (256x256 bits, row after row)
 * </pre>
 */
public class PackedSettings implements Packer {
    public static final int FLAG_EMITTERS_ENABLED = 1;
    public static final int FLAG_FANCIER_TRANSLUCENCY = 1 << 1;
    public static final int FLAG_TRANSPARENT_SKY = 1 << 2;
    public static final int FLAG_SUN_SAMPLING = 1 << 3;
    public static final int FLAG_DIFFUSE_SUN = 1 << 4;
    public static final int FLAG_STRICT_DIRECT_LIGHT = 1 << 5;
    public static final int FLAG_SUN_LUMINOSITY = 1 << 6;
    public static final int FLAG_IMPORTANCE_SAMPLING = 1 << 7;
    public static final int FLAG_CUSTOM_WATER_COLOR = 1 << 8;
    public static final int FLAG_WATER_PLANE = 1 << 9;
    public static final int FLAG_WATER_PLANE_CLIP = 1 << 10;
    public static final int FLAG_FAST_FOG = 1 << 11;
    public static final int FLAG_CLOUDS = 1 << 12;

    private static final int FOG_NONE = 0;
    private static final int FOG_UNIFORM = 1;
    private static final int FOG_LAYERED = 2;

    public static final int WATER_SHADER_STILL = 0;
    public static final int WATER_SHADER_SIMPLEX = 1;
    public static final int WATER_SHADER_TILED_NORMALMAP = 2;
    /** Debugging aid: camera rays return the hit normal (enabled with -Dchunkycl.debugView=true). */
    public static final int FLAG_DEBUG_VIEW = 1 << 30;

    private final int rayDepth;
    private final int flags;
    private final float emitterIntensity;
    private final float transmissivityCap;
    private final int waterBlock;
    private final float waterOpacity;
    private final float waterVisibility;
    private final float[] customWaterColor = new float[3];
    private final int waterShader;
    private int simplexIterations = 0;
    private float simplexFrequency = 0;
    private float simplexAmplitude = 0;
    private float simplexSpeed = 0;
    private final float animationTime;
    private final float waterPlaneHeight;
    private final float waterPlaneColorScale;
    private final int fogMode;
    private final float fogUniformDensity;
    private final float fogSkyDensity;
    private final float[] fogColor = new float[3];
    private final float fogYMin;
    private final float fogYMax;
    private final float[] fogLayers;
    private final float cloudSize;
    private final float[] cloudOffset = new float[3];
    private final int[] origin = new int[3];
    private final int[] cloudBits;
    // The normal map of the tiled normal map water shader (empty for the other shaders), see tiledNormalMap().
    private int[] waterNormalMap = new int[0];
    private int waterNormalMapWidth = 0;

    /**
     * @param waterBlock The block that rays under water start in
     */
    public PackedSettings(Scene scene, int waterBlock) {
        rayDepth = scene.getRayDepth();
        this.waterBlock = waterBlock;

        SunSamplingStrategy sun = scene.getSunSamplingStrategy();
        int f = 0;
        if (scene.getEmittersEnabled()) f |= FLAG_EMITTERS_ENABLED;
        if (scene.getFancierTranslucency()) f |= FLAG_FANCIER_TRANSLUCENCY;
        if (scene.transparentSky()) f |= FLAG_TRANSPARENT_SKY;
        if (sun.doSunSampling()) f |= FLAG_SUN_SAMPLING;
        if (sun.isDiffuseSun()) f |= FLAG_DIFFUSE_SUN;
        if (sun.isStrictDirectLight()) f |= FLAG_STRICT_DIRECT_LIGHT;
        if (sun.isSunLuminosity()) f |= FLAG_SUN_LUMINOSITY;
        if (sun.isImportanceSampling()) f |= FLAG_IMPORTANCE_SAMPLING;
        if (Boolean.getBoolean("chunkycl.debugView")) f |= FLAG_DEBUG_VIEW;
        if (scene.getUseCustomWaterColor()) f |= FLAG_CUSTOM_WATER_COLOR;
        if (scene.isWaterPlaneEnabled()) f |= FLAG_WATER_PLANE;
        if (scene.getWaterPlaneChunkClip()) f |= FLAG_WATER_PLANE_CLIP;
        if (scene.fog.fastFog()) f |= FLAG_FAST_FOG;
        boolean clouds = scene.sky().cloudsEnabled();
        if (clouds) f |= FLAG_CLOUDS;
        flags = f;

        waterOpacity = (float) scene.getWaterOpacity();
        waterVisibility = (float) scene.getWaterVisibility();
        Vector3 waterColor = scene.getWaterColor();
        customWaterColor[0] = (float) waterColor.x;
        customWaterColor[1] = (float) waterColor.y;
        customWaterColor[2] = (float) waterColor.z;
        animationTime = (float) scene.getAnimationTime();
        waterPlaneHeight = (float) (scene.getEffectiveWaterPlaneHeight() - scene.getOrigin().y);
        // Chunky shades the water plane with a texel of the water texture (the preview and the path tracer both call
        // Water.getColor(ray)), but the water blocks with the texture's alpha weighted average. The texel is not
        // premultiplied with the alpha, so the plane is brighter by 1 / average alpha.
        float averageAlpha = Water.INSTANCE.texture.getAvgColorLinear()[3];
        waterPlaneColorScale = averageAlpha > 0.001f ? 1 / averageAlpha : 1;
        WaterShader shader = scene.getCurrentWaterShader();
        if (shader instanceof StillWaterShader) {
            waterShader = WATER_SHADER_STILL;
        } else if (shader instanceof SimplexWaterShader) {
            waterShader = WATER_SHADER_SIMPLEX;
            SimplexWaterShader simplex = (SimplexWaterShader) shader;
            simplexIterations = simplex.iterations;
            simplexFrequency = (float) simplex.baseFrequency;
            simplexAmplitude = (float) simplex.baseAmplitude;
            simplexSpeed = (float) simplex.animationSpeed;
        } else if (shader instanceof LegacyWaterShader) {
            waterShader = WATER_SHADER_TILED_NORMALMAP;
            waterNormalMap = tiledNormalMap();
            waterNormalMapWidth = (int) Math.round(Math.sqrt(waterNormalMap.length / 2.0));
        } else {
            Log.warn("Water shader " + shader.getClass().getSimpleName() + " is not supported by the OpenCL renderer, " +
                    "the water surface will be flat.");
            waterShader = WATER_SHADER_STILL;
        }

        Fog fog = scene.fog;
        // Fog without a density has no effect, but it takes time: the kernel would trace more rays. Chunky switches it on for
        // the scenes that older versions have saved without fog.
        switch (fog.getFogMode()) {
            case UNIFORM:
                fogMode = fog.getUniformDensity() > 0 ? FOG_UNIFORM : FOG_NONE;
                break;
            case LAYERED:
                fogMode = fog.getFogLayers().stream().anyMatch(layer -> layer.density != 0) ? FOG_LAYERED : FOG_NONE;
                break;
            default:
                fogMode = FOG_NONE;
                break;
        }
        fogUniformDensity = (float) fog.getUniformDensity();
        fogSkyDensity = (float) fog.getSkyFogDensity();
        Vector3 color = fog.getFogColor();
        fogColor[0] = (float) color.x;
        fogColor[1] = (float) color.y;
        fogColor[2] = (float) color.z;
        fogYMin = scene.getYClipMin();
        fogYMax = scene.getYClipMax();
        fogLayers = new float[fog.getFogLayers().size() * 4];
        for (int i = 0; i < fog.getFogLayers().size(); i++) {
            FogLayer layer = fog.getFogLayers().get(i);
            fogLayers[i * 4] = (float) layer.yWithOrigin;
            fogLayers[i * 4 + 1] = (float) layer.breadth;
            fogLayers[i * 4 + 2] = (float) layer.breadthInv;
            fogLayers[i * 4 + 3] = (float) layer.density;
        }

        cloudSize = (float) scene.sky().cloudSize();
        cloudOffset[0] = (float) scene.sky().cloudXOffset();
        cloudOffset[1] = (float) scene.sky().cloudYOffset();
        cloudOffset[2] = (float) scene.sky().cloudZOffset();
        origin[0] = scene.getOrigin().x;
        origin[1] = scene.getOrigin().y;
        origin[2] = scene.getOrigin().z;
        if (clouds) {
            cloudBits = new int[256 * 256 / 32];
            for (int z = 0; z < 256; z++) {
                for (int x = 0; x < 256; x++) {
                    if (Clouds.getCloud(x, z) == 1) {
                        int index = z * 256 + x;
                        cloudBits[index >> 5] |= 1 << (index & 31);
                    }
                }
            }
        } else {
            cloudBits = new int[0];
        }

        emitterIntensity = (float) scene.getEmitterIntensity();
        transmissivityCap = (float) scene.getTransmissivityCap();
    }

    public boolean hasFog() {
        return fogMode != FOG_NONE;
    }

    public boolean hasClouds() {
        return (flags & FLAG_CLOUDS) != 0;
    }

    public boolean hasWaterPlane() {
        return (flags & FLAG_WATER_PLANE) != 0;
    }

    public boolean hasWaves() {
        return waterShader != WATER_SHADER_STILL;
    }

    @Override
    public IntArrayList pack() {
        IntArrayList out = new IntArrayList(35 + fogLayers.length + cloudBits.length + waterNormalMap.length);
        out.add(rayDepth);
        out.add(flags);
        out.add(Float.floatToIntBits(emitterIntensity));
        out.add(Float.floatToIntBits(transmissivityCap));
        out.add(waterBlock);
        out.add(Float.floatToIntBits(waterOpacity));
        out.add(Float.floatToIntBits(waterVisibility));
        out.add(Float.floatToIntBits(customWaterColor[0]));
        out.add(Float.floatToIntBits(customWaterColor[1]));
        out.add(Float.floatToIntBits(customWaterColor[2]));
        out.add(waterShader);
        out.add(simplexIterations);
        out.add(Float.floatToIntBits(simplexFrequency));
        out.add(Float.floatToIntBits(simplexAmplitude));
        out.add(Float.floatToIntBits(simplexSpeed));
        out.add(Float.floatToIntBits(animationTime));
        out.add(Float.floatToIntBits(waterPlaneHeight));
        out.add(fogMode);
        out.add(Float.floatToIntBits(fogUniformDensity));
        out.add(Float.floatToIntBits(fogSkyDensity));
        out.add(Float.floatToIntBits(fogColor[0]));
        out.add(Float.floatToIntBits(fogColor[1]));
        out.add(Float.floatToIntBits(fogColor[2]));
        out.add(Float.floatToIntBits(fogYMin));
        out.add(Float.floatToIntBits(fogYMax));
        out.add(fogLayers.length / 4);
        out.add(Float.floatToIntBits(cloudSize));
        for (float v : cloudOffset) out.add(Float.floatToIntBits(v));
        for (int v : origin) out.add(v);
        out.add(waterNormalMapWidth);
        out.add(Float.floatToIntBits(waterPlaneColorScale));
        for (float v : fogLayers) out.add(Float.floatToIntBits(v));
        for (int v : cloudBits) out.add(v);
        for (int v : waterNormalMap) out.add(v);
        return out;
    }

    private static int[] cachedTiledNormalMap = null;

    /**
     * Chunky's tiled normal map for the water: for every texel of water-height.png the change of the height towards
     * the next texel in both directions (WaterModel's static initializer), as the bits of floats. dx and dz for a texel
     * are stored together, the texel (u, v) is at index (u * width + v) * 2.
     */
    private static synchronized int[] tiledNormalMap() {
        if (cachedTiledNormalMap == null) {
            Texture height = new Texture("water-height");
            int w = height.getWidth();
            int[] map = new int[w * w * 2];
            for (int u = 0; u < w; u++) {
                for (int v = 0; v < w; v++) {
                    float h0 = (height.getColorWrapped(u, v) & 0xFF) / 255.f;
                    float hx1 = (height.getColorWrapped(u + 1, v) & 0xFF) / 255.f;
                    float hz1 = (height.getColorWrapped(u, v + 1) & 0xFF) / 255.f;
                    map[(u * w + v) * 2] = Float.floatToIntBits(hx1 - h0);
                    map[(u * w + v) * 2 + 1] = Float.floatToIntBits(hz1 - h0);
                }
            }
            cachedTiledNormalMap = map;
        }
        return cachedTiledNormalMap;
    }
}
