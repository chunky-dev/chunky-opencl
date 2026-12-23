package dev.thatredox.chunkynative.common.export.primitives;

import dev.thatredox.chunkynative.common.export.texture.AbstractTextureLoader;
import dev.thatredox.chunkynative.common.export.Packer;
import dev.thatredox.chunkynative.common.export.ResourcePalette;
import it.unimi.dsi.fastutil.ints.IntArrayList;
import se.llbit.chunky.model.Tint;
import se.llbit.chunky.resources.Texture;
import se.llbit.chunky.world.Material;
import se.llbit.math.Quad;

public class PackedQuad implements Packer {
    public final float[] vectors = new float[13];
    public final int material;
    public final int flags;

    public static final int FLAG_DOUBLE_SIDED = 1;
    public static final int FLAG_ANIMATED = 2;
    public static final int FLAG_ANIMATION_POSITIONAL = 4;

    // Flags of the quads of special models (SpecialBlockModel).
    /** The transparent parts of the texture count as hit. */
    public static final int FLAG_SHOW_TRANSPARENT = 8;
    /** The glow around a redstone torch. */
    public static final int FLAG_GLOW = 16;
    /** The core of a block. It is visible through the quads without this flag. */
    public static final int FLAG_CORE = 32;
    /** What is in the block. Rays that are reflected by it are considered to be inside of the block. */
    public static final int FLAG_CONTENT = 64;

    public PackedQuad(Quad quad, Texture texture, Tint tint, Material material,
                      AbstractTextureLoader texturePalette,
                      ResourcePalette<PackedMaterial> materialPalette) {
        this(quad, texture, tint, material, texturePalette, materialPalette, 0);
    }

    /**
     * @param animationFlags 0, or the flags of an animated quad (see {@link #animationFlags}).
     */
    public PackedQuad(Quad quad, Texture texture, Tint tint, Material material,
                      AbstractTextureLoader texturePalette,
                      ResourcePalette<PackedMaterial> materialPalette,
                      int animationFlags) {
        this(quad, new PackedMaterial(texture, tint, material, texturePalette), materialPalette, animationFlags);
    }

    /**
     * @param quadFlags The flags of the quad, except for {@link #FLAG_DOUBLE_SIDED}.
     */
    public PackedQuad(Quad quad, PackedMaterial material, ResourcePalette<PackedMaterial> materialPalette, int quadFlags) {
        this.vectors[0] = (float) quad.o.x;
        this.vectors[1] = (float) quad.o.y;
        this.vectors[2] = (float) quad.o.z;
        this.vectors[3] = (float) quad.xv.x;
        this.vectors[4] = (float) quad.xv.y;
        this.vectors[5] = (float) quad.xv.z;
        this.vectors[6] = (float) quad.yv.x;
        this.vectors[7] = (float) quad.yv.y;
        this.vectors[8] = (float) quad.yv.z;
        this.vectors[9] = (float) quad.uv.x;
        this.vectors[10] = (float) quad.uv.y;
        this.vectors[11] = (float) quad.uv.z;
        this.vectors[12] = (float) quad.uv.w;
        this.material = materialPalette.put(material);
        int flags = quadFlags;
        if (quad.doubleSided) {
            flags |= FLAG_DOUBLE_SIDED;
        }
        this.flags = flags;
    }

    /**
     * The flags of a quad with an animated texture: bit 1 = animated, bit 2 = the frame depends on the position of the
     * block, bits 8-19 = the number of frames and bits 20-31 = frames per second. The kernel selects the frame.
     */
    public static int animationFlags(int frames, int framerate, boolean positional) {
        if (frames < 1 || frames > 0xFFF) {
            throw new IllegalArgumentException("Unsupported number of animation frames: " + frames);
        }
        int rate = Math.max(0, Math.min(framerate, 0xFFF));
        return FLAG_ANIMATED | (positional ? FLAG_ANIMATION_POSITIONAL : 0) | (frames << 8) | (rate << 20);
    }

    /**
     * Pack this Quad. This will be compressed into 15 ints:
     * 0: Origin x
     * 1: Origin y
     * 2: Origin z
     * 3: XV x
     * 4: XV y
     * 5: XV z
     * 6: YV x
     * 7: YV y
     * 8: YV z
     * 9: UV X
     * 10: UV Y
     * 11: UV Z
     * 12: UV W
     * 13: Material reference
     * 14: Flags bitfield, see the FLAG_* constants. See animationFlags for the animation bits.
     */
    @Override
    public IntArrayList pack() {
        IntArrayList out = new IntArrayList(15);
        for (float i : vectors) out.add(Float.floatToIntBits(i));
        out.add(material);
        out.add(flags);
        return out;
    }
}
