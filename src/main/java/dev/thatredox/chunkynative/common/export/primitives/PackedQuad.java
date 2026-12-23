package dev.thatredox.chunkynative.common.export.primitives;

import dev.thatredox.chunkynative.common.export.texture.AbstractTextureLoader;
import dev.thatredox.chunkynative.common.export.Packer;
import dev.thatredox.chunkynative.common.export.ResourcePalette;
import it.unimi.dsi.fastutil.ints.IntArrayList;
import se.llbit.chunky.model.Tint;
import se.llbit.chunky.resources.Texture;
import se.llbit.chunky.world.Material;
import se.llbit.math.Quad;
import se.llbit.math.Vector3;

public class PackedQuad implements Packer {
    /** The size of a packed quad in 32 bit words. */
    private static final int QUAD_DWORD_SIZE = 18;

    private final float[] vectors = new float[16];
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
        // What the kernel needs to find out where a ray hits the quad, so that it does not have to calculate it every time.
        Vector3 normal = new Vector3();
        normal.cross(quad.xv, quad.yv);
        double length = normal.length();
        // (A quad without an area is never hit.)
        normal.scale(length > 0 ? 1 / length : 0);
        put(0, normal, normal.dot(quad.o));
        putAxis(4, quad.xv, quad.o);
        putAxis(8, quad.yv, quad.o);
        this.vectors[12] = (float) quad.uv.x;
        this.vectors[13] = (float) quad.uv.y;
        this.vectors[14] = (float) quad.uv.z;
        this.vectors[15] = (float) quad.uv.w;
        this.material = materialPalette.put(material);
        int flags = quadFlags;
        if (quad.doubleSided) {
            flags |= FLAG_DOUBLE_SIDED;
        }
        this.flags = flags;
    }

    private void put(int index, Vector3 vector, double w) {
        vectors[index] = (float) vector.x;
        vectors[index + 1] = (float) vector.y;
        vectors[index + 2] = (float) vector.z;
        vectors[index + 3] = (float) w;
    }

    /** Scale a side of the quad, so that the product with a point is the position of the point along that side. */
    private void putAxis(int index, Vector3 side, Vector3 origin) {
        double lengthSquared = side.lengthSquared();
        Vector3 axis = new Vector3(side);
        axis.scale(lengthSquared > 0 ? 1 / lengthSquared : 0);
        put(index, axis, -axis.dot(origin));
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
     * Pack this quad into {@link #QUAD_DWORD_SIZE} ints:
     * 0-2: The normal (float xyz)
     * 3: The distance of the plane of the quad from the origin (float)
     * 4-7: The position of a point p along the first side of the quad, from 0 to 1, is dot(p, xyz) + w (float xyzw)
     * 8-11: The same for the second side
     * 12-15: The texture coordinates (float xyzw, see {@link Quad})
     * 16: Material reference
     * 17: Flags bitfield, see the FLAG_* constants. See animationFlags for the animation bits.
     */
    @Override
    public IntArrayList pack() {
        IntArrayList out = new IntArrayList(QUAD_DWORD_SIZE);
        for (float i : vectors) out.add(Float.floatToIntBits(i));
        out.add(material);
        out.add(flags);
        return out;
    }
}
