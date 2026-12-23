package dev.thatredox.chunkynative.common.export.primitives;

import dev.thatredox.chunkynative.common.export.texture.AbstractTextureLoader;
import dev.thatredox.chunkynative.common.export.Packer;
import dev.thatredox.chunkynative.util.Reflection;

import it.unimi.dsi.fastutil.ints.IntArrayList;
import se.llbit.chunky.PersistentSettings;
import se.llbit.chunky.model.Tint;
import se.llbit.chunky.resources.Texture;
import se.llbit.chunky.block.minecraft.Air;
import se.llbit.chunky.world.Material;
import se.llbit.chunky.world.material.BeaconBeamMaterial;
import se.llbit.chunky.world.material.DyedTextureMaterial;
import se.llbit.chunky.world.material.LilyPadMaterial;
import se.llbit.log.Log;
import se.llbit.math.ColorUtil;
import se.llbit.math.Vector4;

import java.util.Objects;

public class PackedMaterial implements Packer {
    /**
     * The size of a packed material in 32 bit words.
     */
    public static final int MATERIAL_DWORD_SIZE = 12;

    // Flags. Must be kept in sync with material.h.
    public static final int FLAG_COLOR_TEXTURE = 1 << 2;
    public static final int FLAG_OPAQUE = 1 << 3;
    public static final int FLAG_REFRACTIVE = 1 << 4;
    public static final int FLAG_SUBSURFACE_SCATTERING = 1 << 5;
    public static final int FLAG_WATER = 1 << 6;
    /**
     * Water surfaces where a ray leaves the water through the boundary of the water octree. Chunky does not set a color
     * for those, so they are black (with the opacity of water).
     */
    public static final int FLAG_WATER_BOUNDARY = 1 << 7;
    /** The surface of water in a cauldron. It has the color of the surface behind it. */
    public static final int FLAG_KEEP_COLOR = 1 << 8;

    // Tint types. Must be kept in sync with material.h.
    public static final int TINT_NONE = 0;
    public static final int TINT_BIOME_FOLIAGE = 1;
    public static final int TINT_BIOME_GRASS = 2;
    public static final int TINT_BIOME_WATER = 3;
    public static final int TINT_BIOME_DRY_FOLIAGE = 4;
    public static final int TINT_CONSTANT = 0xFF;
    /** Light blocks. Not a real tint, but it is a convenient place to mark the material. */
    public static final int TINT_LIGHT = 0xFE;

    public final int flags;
    public final int tintType;
    public final float[] tintColor = new float[3];

    public final long colorTexture;
    public final float emittance;
    public final float specular;
    public final float metalness;
    public final float roughness;
    public final float ior;

    public PackedMaterial(Texture texture, Tint tint, Material material, AbstractTextureLoader texMap) {
        this(texture, tint, TINT_NONE, material, texMap);
    }

    /**
     * The material of a water surface. Water has a constant color (the average color of its texture, which the kernel
     * multiplies with the water color of the biome) and an opacity that comes from the scene settings.
     *
     * @param fromBelow True for the material of the surface of the water as seen from inside of the water. Chunky
     *                  treats that like the surface of air.
     * @param boundary  Material for a ray that leaves the water at the boundary of a water block (not at the surface),
     *                  only with {@code fromBelow}.
     */
    public static PackedMaterial water(Material water, boolean fromBelow, boolean boundary) {
        Vector4 color = new Vector4();
        water.texture.getAvgColorLinear(color);
        float[] tint = new float[] {(float) color.x, (float) color.y, (float) color.z};
        if (fromBelow) {
            Air air = Air.INSTANCE;
            return new PackedMaterial(FLAG_WATER | (boundary ? FLAG_WATER_BOUNDARY : 0), TINT_NONE, 0, air.emittance, air.specular, air.metalness,
                    air.roughness, air.ior, tint);
        } else {
            int f = FLAG_WATER;
            if (water.refractive) f |= FLAG_REFRACTIVE;
            return new PackedMaterial(f, TINT_NONE, 0, water.emittance, water.specular, water.metalness,
                    water.roughness, water.ior, tint);
        }
    }

    /**
     * A copy of this material that ignores the alpha of its texture.
     */
    public PackedMaterial opaque() {
        return new PackedMaterial(flags | FLAG_OPAQUE, tintType, colorTexture, emittance, specular, metalness,
                roughness, ior, tintColor);
    }

    /**
     * A copy of this material (which has to be water) that has the color of the surface behind it.
     */
    public PackedMaterial keepColor() {
        return new PackedMaterial(flags | FLAG_KEEP_COLOR, tintType, colorTexture, emittance, specular, metalness,
                roughness, ior, tintColor);
    }

    private PackedMaterial(int flags, int tintType, long colorTexture, float emittance, float specular, float metalness,
                           float roughness, float ior, float[] tintColor) {
        this.flags = flags;
        this.tintType = tintType;
        this.colorTexture = colorTexture;
        this.emittance = emittance;
        this.specular = specular;
        this.metalness = metalness;
        this.roughness = roughness;
        this.ior = ior;
        System.arraycopy(tintColor, 0, this.tintColor, 0, 3);
    }

    public PackedMaterial(Material material, Tint tint, AbstractTextureLoader texMap) {
        this(material.texture, tint, material, texMap);
    }

    /**
     * Create a material with a special tint type (for example {@link #TINT_LIGHT}).
     */
    public PackedMaterial(Texture texture, int tintType, Material material, AbstractTextureLoader texMap) {
        this(texture, null, tintType, material, texMap);
    }

    private PackedMaterial(Texture texture, Tint tint, int specialTint, Material material, AbstractTextureLoader texMap) {
        int f = 0;
        boolean hasColorTexture = !PersistentSettings.getSingleColorTextures();
        if (hasColorTexture) f |= FLAG_COLOR_TEXTURE;
        if (material.opaque) f |= FLAG_OPAQUE;
        if (material.refractive) f |= FLAG_REFRACTIVE;
        if (material.subSurfaceScattering) f |= FLAG_SUBSURFACE_SCATTERING;
        if (material.isWater()) f |= FLAG_WATER;
        this.flags = f;

        int type = specialTint;
        if (tint != null) {
            switch (tint.type) {
                default:
                    Log.warn("Unsupported tint type " + tint.type);
                case NONE:
                    type = TINT_NONE;
                    break;
                case CONSTANT:
                    type = TINT_CONSTANT;
                    // The constant is stored as linear floats.
                    System.arraycopy(tint.tint, 0, tintColor, 0, 3);
                    break;
                case BIOME_FOLIAGE:
                    type = TINT_BIOME_FOLIAGE;
                    break;
                case BIOME_GRASS:
                    type = TINT_BIOME_GRASS;
                    break;
                case BIOME_WATER:
                    type = TINT_BIOME_WATER;
                    break;
                case BIOME_DRY_FOLIAGE:
                    type = TINT_BIOME_DRY_FOLIAGE;
                    break;
            }
        }
        float[] materialColor = colorOf(material);
        if (type == TINT_NONE && materialColor != null) {
            type = TINT_CONSTANT;
            System.arraycopy(materialColor, 0, tintColor, 0, 3);
        }
        this.tintType = type;

        this.colorTexture = hasColorTexture ? texMap.get(texture).get() : texture.getAvgColor();
        this.emittance = material.emittance;
        this.specular = material.specular;
        this.metalness = material.metalness;
        this.roughness = material.roughness;
        this.ior = material.ior;
    }

    /**
     * Some materials of entities multiply the color of their texture with a color of their own.
     *
     * @return The color in linear color space, or null if the material only has a texture.
     */
    private static float[] colorOf(Material material) {
        int rgb;
        if (material instanceof DyedTextureMaterial) {
            rgb = ((DyedTextureMaterial) material).getColorInt();
        } else if (material instanceof BeaconBeamMaterial) {
            rgb = ((BeaconBeamMaterial) material).getColorInt();
        } else if (material instanceof LilyPadMaterial) {
            try {
                return Reflection.getStaticFieldValue(LilyPadMaterial.class, "lilyPadColor", float[].class);
            } catch (RuntimeException e) {
                Log.warn("Could not get the color of lily pads. Is this a different version of Chunky?", e);
                return null;
            }
        } else {
            return null;
        }
        float[] color = new float[3];
        ColorUtil.getRGBComponents(rgb, color);
        ColorUtil.toLinear(color);
        return color;
    }

    /**
     * Materials are packed into {@link #MATERIAL_DWORD_SIZE} consecutive integers:
     * 0: Flags (see the FLAG_* constants)
     * 1: Tint type (see the TINT_* constants)
     * 2 & 3: Color texture reference
     * 4: float emittance
     * 5: float specular
     * 6: float metalness
     * 7: float roughness
     * 8: float index of refraction
     * 9-11: float rgb of the constant tint, in linear color space (only used with TINT_CONSTANT), or the average color
     *       of the texture for water (FLAG_WATER)
     */
    @Override
    public IntArrayList pack() {
        IntArrayList packed = new IntArrayList(MATERIAL_DWORD_SIZE);
        packed.add(flags);
        packed.add(tintType);
        packed.add((int) (this.colorTexture >>> 32));
        packed.add((int) this.colorTexture);
        packed.add(Float.floatToIntBits(emittance));
        packed.add(Float.floatToIntBits(specular));
        packed.add(Float.floatToIntBits(metalness));
        packed.add(Float.floatToIntBits(roughness));
        packed.add(Float.floatToIntBits(ior));
        packed.add(Float.floatToIntBits(tintColor[0]));
        packed.add(Float.floatToIntBits(tintColor[1]));
        packed.add(Float.floatToIntBits(tintColor[2]));
        return packed;
    }

    @Override
    public boolean equals(Object o) {
        if (this == o) return true;
        if (o == null || getClass() != o.getClass()) return false;
        PackedMaterial that = (PackedMaterial) o;
        return flags == that.flags && tintType == that.tintType && colorTexture == that.colorTexture
                && Float.compare(emittance, that.emittance) == 0 && Float.compare(specular, that.specular) == 0
                && Float.compare(metalness, that.metalness) == 0 && Float.compare(roughness, that.roughness) == 0
                && Float.compare(ior, that.ior) == 0 && java.util.Arrays.equals(tintColor, that.tintColor);
    }

    @Override
    public int hashCode() {
        return Objects.hash(flags, tintType, colorTexture, emittance, specular, metalness, roughness, ior,
                java.util.Arrays.hashCode(tintColor));
    }
}
