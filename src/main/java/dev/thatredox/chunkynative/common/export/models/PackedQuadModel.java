package dev.thatredox.chunkynative.common.export.models;

import dev.thatredox.chunkynative.common.export.texture.AbstractTextureLoader;
import dev.thatredox.chunkynative.common.export.Packer;
import dev.thatredox.chunkynative.common.export.ResourcePalette;
import dev.thatredox.chunkynative.common.export.primitives.PackedMaterial;
import dev.thatredox.chunkynative.common.export.primitives.PackedQuad;
import it.unimi.dsi.fastutil.ints.IntArrayList;
import se.llbit.chunky.block.minecraft.FireflyBush;
import se.llbit.chunky.block.minecraft.OpenEyeblossom;
import se.llbit.chunky.model.AnimatedQuadModel;
import se.llbit.chunky.model.QuadModel;
import se.llbit.chunky.model.Tint;
import se.llbit.chunky.resources.AnimatedTexture;
import se.llbit.chunky.resources.Texture;
import se.llbit.chunky.world.Material;
import se.llbit.math.Quad;

public class PackedQuadModel implements Packer {
    public final PackedQuad[] quads;

    public PackedQuadModel(QuadModel model, Material material,
                           AbstractTextureLoader texturePalette,
                           ResourcePalette<PackedMaterial> materialPalette) {
        quads = new PackedQuad[model.getQuads().length];
        for (int i = 0; i < quads.length; i++) {
            Quad quad = model.getQuads()[i];
            Texture tex = model.getTextures()[i];
            Tint tint = null;
            if (model.getTints() != null) {
                tint = model.getTints()[i];
            }

            int animationFlags = animationFlags(model, tex);
            tex = exportedTexture(model, tex);

            quads[i] = new PackedQuad(quad, tex, tint, materialOf(tex, material), texturePalette, materialPalette, animationFlags);
        }
    }

    public PackedQuadModel(SpecialBlockModel model, AbstractTextureLoader texturePalette,
                           ResourcePalette<PackedMaterial> materialPalette) {
        quads = model.pack(texturePalette, materialPalette);
    }

    /**
     * The glowing parts of some plants have a material of their own (EmissiveSpriteModel and the flower pot).
     */
    private static Material materialOf(Texture texture, Material block) {
        if (texture == OpenEyeblossom.emissiveMaterial.texture) {
            return OpenEyeblossom.emissiveMaterial;
        } else if (texture == FireflyBush.emissiveMaterial.texture) {
            return FireflyBush.emissiveMaterial;
        }
        return block;
    }

    /**
     * The number of frames of the animation of a quad with the given texture, or 1 if it is not animated.
     */
    private static int animationFrames(QuadModel model, Texture tex) {
        if (model instanceof AnimatedQuadModel && tex instanceof AnimatedTexture) {
            return Math.max(1, tex.getHeight() / Math.max(1, Math.min(tex.getWidth(), tex.getHeight())));
        }
        return 1;
    }

    private static int animationFlags(QuadModel model, Texture tex) {
        int frames = animationFrames(model, tex);
        if (frames <= 1) {
            return 0;
        }
        AnimatedQuadModel.AnimationMode mode = ((AnimatedQuadModel) model).getAnimationMode();
        return PackedQuad.animationFlags(frames, mode.framerate, mode.positional);
    }

    /**
     * The texture that is exported for a quad of the model. The animation frames of an animated texture are a strip
     * of square images below each other. Chunky only shows the first frame of an animated texture, unless the model
     * selects a frame (AnimatedQuadModel). In that case the whole strip is exported (as a texture that is not
     * animated) and the kernel selects the frame.
     */
    public static Texture exportedTexture(QuadModel model, Texture tex) {
        if (animationFrames(model, tex) > 1) {
            return new Texture(tex.getBitmap());
        }
        return tex;
    }

    /**
     * Pack this Quad model into ints. The first integer specifies the number of
     * Quad models and the remaining integers are the {@code PackedQuad}'s.
     */
    @Override
    public IntArrayList pack() {
        IntArrayList out = new IntArrayList();
        out.add(quads.length);
        for (PackedQuad q: quads)
            out.addAll(q.pack());
        return out;
    }
}
