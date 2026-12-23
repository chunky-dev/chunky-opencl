package dev.thatredox.chunkynative.common.export.models;

import dev.thatredox.chunkynative.common.export.ResourcePalette;
import dev.thatredox.chunkynative.common.export.primitives.PackedMaterial;
import dev.thatredox.chunkynative.common.export.primitives.PackedQuad;
import dev.thatredox.chunkynative.common.export.texture.AbstractTextureLoader;
import dev.thatredox.chunkynative.util.Reflection;
import se.llbit.chunky.block.AbstractModelBlock;
import se.llbit.chunky.block.Block;
import se.llbit.chunky.block.minecraft.Cauldron;
import se.llbit.chunky.block.minecraft.Honey;
import se.llbit.chunky.block.minecraft.Lava;
import se.llbit.chunky.block.minecraft.LavaCauldron;
import se.llbit.chunky.block.minecraft.PowderSnowCauldron;
import se.llbit.chunky.block.minecraft.Slime;
import se.llbit.chunky.block.minecraft.Water;
import se.llbit.chunky.model.BlockModel;
import se.llbit.chunky.model.QuadModel;
import se.llbit.chunky.model.Tint;
import se.llbit.chunky.model.minecraft.CauldronModel;
import se.llbit.chunky.model.minecraft.ComparatorModel1212;
import se.llbit.chunky.model.minecraft.GlassPaneModel;
import se.llbit.chunky.model.minecraft.HoneyBlockModel;
import se.llbit.chunky.model.minecraft.RedstoneRepeaterModel1212;
import se.llbit.chunky.model.minecraft.RedstoneTorchModel;
import se.llbit.chunky.model.minecraft.RedstoneWallTorchModel;
import se.llbit.chunky.model.minecraft.SlimeBlockModel;
import se.llbit.chunky.resources.Texture;
import se.llbit.chunky.world.Material;
import se.llbit.log.Log;
import se.llbit.math.Quad;

import java.util.ArrayList;
import java.util.List;

/**
 * The shape of a block that Chunky draws with an {@code intersect} method of its own. These are lists of quads like
 * {@link QuadModel}, but some of the quads follow special rules, which are flags of {@link PackedQuad}:
 * <ul>
 *     <li>Slime and honey: a core that shines through the shell around it.</li>
 *     <li>Cauldrons: the surface of the water, the lava or the powder snow in it.</li>
 *     <li>Glass panes: rays are refracted by the transparent parts too.</li>
 *     <li>Redstone torches (also those of repeaters and comparators): the glow around the torch.</li>
 * </ul>
 */
public class SpecialBlockModel {
    /** The core of slime blocks comes first in Chunky's list of quads, the core of honey blocks last. */
    private static final int LAYER_QUADS = 6;

    private static boolean warned = false;

    private static class Part {
        final Quad quad;
        final Texture texture;
        final Material material;
        final int flags;

        Part(Quad quad, Texture texture, Material material, int flags) {
            this.quad = quad;
            this.texture = texture;
            this.material = material;
            this.flags = flags;
        }
    }

    private final List<Part> parts = new ArrayList<>();

    private SpecialBlockModel() {
    }

    /**
     * @return The special model of a block, or null if Chunky draws the block like others of its kind.
     */
    public static SpecialBlockModel of(Block block) {
        try {
            if (block instanceof Slime) {
                return layered(block, SlimeBlockModel.class, true);
            } else if (block instanceof Honey) {
                return layered(block, HoneyBlockModel.class, false);
            } else if (block instanceof Cauldron) {
                return cauldron((Cauldron) block);
            }
        } catch (RuntimeException e) {
            // The shapes of these blocks are private fields. The block is drawn as a cube if they are not there.
            if (!warned) {
                Log.warn("Could not get the shape of " + block.name + ". Is this a different version of Chunky?", e);
                warned = true;
            }
            return null;
        }
        if (block instanceof AbstractModelBlock) {
            BlockModel model = ((AbstractModelBlock) block).getModel();
            if (model instanceof GlassPaneModel) {
                return quadModel(block, (QuadModel) model, PackedQuad.FLAG_SHOW_TRANSPARENT, 0);
            } else if (model instanceof RedstoneTorchModel || model instanceof RedstoneWallTorchModel ||
                    model instanceof RedstoneRepeaterModel1212 || model instanceof ComparatorModel1212) {
                return quadModel(block, (QuadModel) model, 0, PackedQuad.FLAG_GLOW);
            }
        }
        return null;
    }

    /**
     * @param flags     The flags of all quads
     * @param glowFlags Additional flags of the quads that are the glow around a redstone torch
     */
    private static SpecialBlockModel quadModel(Block block, QuadModel model, int flags, int glowFlags) {
        SpecialBlockModel special = new SpecialBlockModel();
        for (int i = 0; i < model.getQuads().length; i++) {
            Quad quad = model.getQuads()[i];
            // RedstoneTorchModel.GlowQuad is not public.
            boolean glow = quad.getClass().getSimpleName().equals("GlowQuad");
            special.parts.add(new Part(quad, model.getTextures()[i], block, glow ? flags | glowFlags : flags));
        }
        return special;
    }

    private static SpecialBlockModel layered(Block block, Class<?> model, boolean coreFirst) {
        SpecialBlockModel special = new SpecialBlockModel();
        Quad[] quads = Reflection.getStaticFieldValue(model, "quads", Quad[].class);
        Texture[] textures = Reflection.getStaticFieldValue(model, "tex", Texture[].class);
        for (int i = 0; i < quads.length; i++) {
            boolean core = (i < LAYER_QUADS) == coreFirst;
            special.parts.add(new Part(quads[i], textures[i], block, core ? PackedQuad.FLAG_CORE : 0));
        }
        return special;
    }

    private static SpecialBlockModel cauldron(Cauldron block) {
        SpecialBlockModel special = new SpecialBlockModel();
        Quad[] quads = Reflection.getStaticFieldValue(CauldronModel.class, "quads", Quad[].class);
        Texture[] textures = Reflection.getStaticFieldValue(CauldronModel.class, "tex", Texture[].class);
        Quad[] levels = Reflection.getStaticFieldValue(CauldronModel.class, "waterLevels", Quad[].class);
        for (int i = 0; i < quads.length; i++) {
            special.parts.add(new Part(quads[i], textures[i], block, 0));
        }
        int level = block.getLevel();
        Quad content = level >= 0 && level < levels.length ? levels[level] : null;
        if (content != null) {
            if (block instanceof LavaCauldron) {
                special.parts.add(new Part(content, Texture.lava, new Lava(7), PackedQuad.FLAG_CONTENT));
            } else if (block instanceof PowderSnowCauldron) {
                special.parts.add(new Part(content, Texture.powderSnow, block, 0));
            } else {
                // Water has no texture. It has the color of what is below it.
                special.parts.add(new Part(content, null, Water.INSTANCE, PackedQuad.FLAG_CONTENT));
            }
        }
        return special;
    }

    /** Pass the textures of this model to the texture loader. */
    public void preloadTextures(AbstractTextureLoader textureLoader) {
        for (Part part : parts) {
            if (part.texture != null) {
                textureLoader.get(part.texture);
            }
        }
    }

    PackedQuad[] pack(AbstractTextureLoader textureLoader, ResourcePalette<PackedMaterial> materialPalette) {
        PackedQuad[] quads = new PackedQuad[parts.size()];
        for (int i = 0; i < quads.length; i++) {
            Part part = parts.get(i);
            PackedMaterial material = part.texture == null
                    ? PackedMaterial.water(part.material, false, false).keepColor()
                    : new PackedMaterial(part.texture, Tint.NONE, part.material, textureLoader);
            quads[i] = new PackedQuad(part.quad, material, materialPalette, part.flags);
        }
        return quads;
    }
}
