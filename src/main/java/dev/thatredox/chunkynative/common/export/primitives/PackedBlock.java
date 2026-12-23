package dev.thatredox.chunkynative.common.export.primitives;

import dev.thatredox.chunkynative.common.export.texture.AbstractTextureLoader;
import dev.thatredox.chunkynative.common.export.Packer;
import dev.thatredox.chunkynative.common.export.ResourcePalette;
import dev.thatredox.chunkynative.common.export.WorldTree;
import dev.thatredox.chunkynative.common.export.models.PackedAabbModel;
import dev.thatredox.chunkynative.common.export.models.PackedQuadModel;
import dev.thatredox.chunkynative.common.export.models.SpecialBlockModel;
import it.unimi.dsi.fastutil.ints.IntArrayList;
import se.llbit.chunky.block.AbstractModelBlock;
import se.llbit.chunky.block.Block;
import se.llbit.chunky.block.minecraft.Glass;
import se.llbit.chunky.block.minecraft.LightBlock;
import se.llbit.chunky.block.minecraft.Lava;
import se.llbit.chunky.block.minecraft.UnknownBlock;
import se.llbit.chunky.block.minecraft.Water;
import se.llbit.chunky.model.AABBModel;
import se.llbit.chunky.model.QuadModel;
import se.llbit.chunky.model.Tint;
import se.llbit.chunky.resources.Texture;
import se.llbit.math.Ray;

import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.stream.Stream;

public class PackedBlock implements Packer {
    /**
     * The size of a packed block in 32 bit words.
     */
    public static final int BLOCK_DWORD_SIZE = 8;

    // Flags describing the block as a medium. Must be kept in sync with block.h.
    public static final int MEDIUM_REFRACTIVE = 1;
    public static final int MEDIUM_WATER = 2;

    public final int modelType;
    public final int modelPointer;
    public final int mediumClass;
    public final int mediumFlags;
    public final float ior;
    /** Fluids have a material for their surface seen from outside and one for the surface seen from inside. */
    public final int enterMaterial;
    public final int exitMaterial;
    public final int boundaryMaterial;
    /** The flags of the cells of the world with this block, see {@link WorldTree}. */
    private final int cellFlags;

    /**
     * @param mediumClass Two blocks with the same medium class are the same material for the purpose of path
     *                    tracing: a ray does not hit the boundary between them (Material.isSameMaterial).
     * @param hideUnknownBlocks True if blocks that Chunky does not know are invisible (a setting of the scene).
     */
    public PackedBlock(Block block, int mediumClass, boolean hideUnknownBlocks, AbstractTextureLoader textureLoader,
                       ResourcePalette<PackedMaterial> materialPalette,
                       ResourcePalette<PackedAabbModel> aabbModels,
                       ResourcePalette<PackedQuadModel> quadModels) {
        this.mediumClass = mediumClass;
        this.ior = block.ior;
        int flags = 0;
        if (block.refractive) flags |= MEDIUM_REFRACTIVE;
        if (block.isWater()) flags |= MEDIUM_WATER;
        this.mediumFlags = flags;

        int enter = 0;
        int exit = 0;
        int boundary = 0;
        int cellFlags = 0;

        SpecialBlockModel specialModel = SpecialBlockModel.of(block);
        if (hideUnknownBlocks && block instanceof UnknownBlock) {
            modelType = 0;
            modelPointer = 0;
        } else if (specialModel != null) {
            modelType = 7;
            modelPointer = quadModels.put(new PackedQuadModel(specialModel, textureLoader, materialPalette));
        } else if (block instanceof Water) {
            modelType = 5;
            modelPointer = ((Water) block).data;
            enter = materialPalette.put(PackedMaterial.water(block, false, false));
            exit = materialPalette.put(PackedMaterial.water(block, true, false));
            boundary = materialPalette.put(PackedMaterial.water(block, true, true));
            if (((Water) block).isFullBlock()) cellFlags |= WorldTree.CELL_WATER_FULL;
        } else if (block instanceof Lava && !((Lava) block).isFullBlock()) {
            // Lava that is not a full block has the shape of water. Full blocks are normal cubes.
            modelType = 6;
            modelPointer = ((Lava) block).data;
            enter = materialPalette.put(new PackedMaterial(block, Tint.NONE, textureLoader).opaque());
        } else if (block instanceof LightBlock) {
            modelType = 4;
            modelPointer = materialPalette.put(new PackedMaterial(Texture.light, PackedMaterial.TINT_LIGHT,
                    block, textureLoader));
        } else if (block instanceof AbstractModelBlock) {
            AbstractModelBlock b = (AbstractModelBlock) block;
            if (b.getModel() instanceof AABBModel) {
                modelType = 2;
                modelPointer = aabbModels.put(new PackedAabbModel(
                        (AABBModel) b.getModel(), block, textureLoader, materialPalette));
            } else if (b.getModel() instanceof QuadModel) {
                modelType = 3;
                modelPointer = quadModels.put(new PackedQuadModel(
                        (QuadModel) b.getModel(), block, textureLoader, materialPalette));
            } else {
                throw new RuntimeException(String.format(
                        "Unknown model type for block %s: %s", block.name, b.getModel()));
            }
        } else if (block.invisible) {
            modelType = 0;
            modelPointer = 0;
        } else {
            modelType = 1;
            modelPointer = materialPalette.put(new PackedMaterial(block, Tint.NONE, textureLoader));
            // Nothing happens to a ray where the texture is transparent, unless it could be reflected there.
            if (!block.opaque && block.specular < Ray.EPSILON) cellFlags |= WorldTree.CELL_SEE_THROUGH;
        }
        this.enterMaterial = enter;
        this.exitMaterial = exit;
        this.boundaryMaterial = boundary;
        this.cellFlags = cellFlags;
    }

    /**
     * What the {@link WorldTree} has to know about this block.
     *
     * @param pointer The pointer to this block in the palette
     */
    public WorldTree.Block inWorld(int pointer) {
        return new WorldTree.Block(pointer, modelType, mediumClass, cellFlags);
    }

    /**
     * The medium class of blocks that are the same material as Air.
     */
    public static final int MEDIUM_CLASS_AIR = 0;
    /**
     * The medium class of all water blocks.
     */
    public static final int MEDIUM_CLASS_WATER = 1;

    /**
     * Assign the medium classes to a palette of blocks. Chunky considers two blocks the same material if they are the
     * same block (palette entry). Water blocks are all the same material and glass blocks of the same name too.
     * Invisible blocks (air) are the same material as air.
     */
    public static int[] mediumClasses(List<Block> blocks) {
        int[] classes = new int[blocks.size()];
        Map<String, Integer> glassClasses = new HashMap<>();
        int nextClass = 2;
        for (int i = 0; i < classes.length; i++) {
            Block block = blocks.get(i);
            if (block.invisible && !(block instanceof LightBlock)) {
                classes[i] = MEDIUM_CLASS_AIR;
            } else if (block.isWater()) {
                classes[i] = MEDIUM_CLASS_WATER;
            } else if (block instanceof Glass) {
                Integer glassClass = glassClasses.get(block.name);
                if (glassClass == null) {
                    glassClass = nextClass++;
                    glassClasses.put(block.name, glassClass);
                }
                classes[i] = glassClass;
            } else {
                classes[i] = nextClass++;
            }
        }
        return classes;
    }

    public static void preloadTextures(Block block, AbstractTextureLoader textureLoader) {
        SpecialBlockModel specialModel = SpecialBlockModel.of(block);
        if (specialModel != null) {
            specialModel.preloadTextures(textureLoader);
        } else if (block instanceof AbstractModelBlock) {
            AbstractModelBlock b = (AbstractModelBlock) block;
            Stream<Texture> textures;
            if (b.getModel() instanceof AABBModel) {
                textures = Arrays.stream(((AABBModel) b.getModel()).getTextures())
                        .flatMap(Arrays::stream)
                        .filter(Objects::nonNull);
            } else if (b.getModel() instanceof QuadModel) {
                QuadModel model = (QuadModel) b.getModel();
                textures = Arrays.stream(model.getTextures()).map(t -> PackedQuadModel.exportedTexture(model, t));
            } else {
                throw new RuntimeException(String.format(
                        "Unknown model type for block %s: %s", block.name, b.getModel()));
            }
            textures.forEach(textureLoader::get);
        } else if (!block.invisible && !(block instanceof Water)) {
            textureLoader.get(block.texture);
        }
    }

    /**
     * Pack this block into {@link #BLOCK_DWORD_SIZE} ints:
     * 0: The type of the model:
     *    0 - Invisible
     *    1 - Full size block
     *    2 - AABB model
     *    3 - Quad model
     *    4 - Light block
     *    5 - Water
     *    6 - Lava that is not a full block
     *    7 - Quad model with quads that follow special rules (SpecialBlockModel)
     * 1: A pointer to the model object in its respective palette. For water this is the data of the block.
     * 2: The medium class
     * 3: The medium flags (see the MEDIUM_* constants)
     * 4: The index of refraction (float)
     * 5: A pointer to the material of the boundary of the water, seen from inside (water only)
     * 6: A pointer to the material of the surface seen from outside (fluids only)
     * 7: A pointer to the material of the surface seen from inside (fluids only)
     */
    @Override
    public IntArrayList pack() {
        IntArrayList out = new IntArrayList(BLOCK_DWORD_SIZE);
        out.add(modelType);
        out.add(modelPointer);
        out.add(mediumClass);
        out.add(mediumFlags);
        out.add(Float.floatToIntBits(ior));
        out.add(boundaryMaterial);
        out.add(enterMaterial);
        out.add(exitMaterial);
        return out;
    }
}
