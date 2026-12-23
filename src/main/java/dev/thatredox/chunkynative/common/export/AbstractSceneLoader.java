package dev.thatredox.chunkynative.common.export;

import dev.thatredox.chunkynative.common.export.models.PackedAabbModel;
import dev.thatredox.chunkynative.common.export.models.PackedBvhNode;
import dev.thatredox.chunkynative.common.export.models.PackedQuadModel;
import dev.thatredox.chunkynative.common.export.models.PackedTriangleModel;
import dev.thatredox.chunkynative.common.export.primitives.PackedBiomes;
import dev.thatredox.chunkynative.common.export.primitives.PackedBlock;
import dev.thatredox.chunkynative.common.export.primitives.PackedMaterial;
import dev.thatredox.chunkynative.common.export.primitives.PackedSun;
import dev.thatredox.chunkynative.common.export.texture.AbstractTextureLoader;
import dev.thatredox.chunkynative.util.Reflection;
import se.llbit.chunky.renderer.ResetReason;
import se.llbit.chunky.block.Block;
import se.llbit.chunky.renderer.scene.Scene;
import se.llbit.chunky.renderer.scene.SceneEntities;
import se.llbit.chunky.renderer.scene.sky.Sun;
import se.llbit.log.Log;
import se.llbit.math.Octree;
import se.llbit.math.PackedOctree;
import se.llbit.math.bvh.BVH;
import se.llbit.math.bvh.BinaryBVH;
import se.llbit.math.primitive.TexturedTriangle;

import java.lang.ref.WeakReference;
import java.util.Arrays;
import java.util.List;

public abstract class AbstractSceneLoader {
    protected int modCount = 0;
    protected WeakReference<BVH> prevWorldBvh = new WeakReference<>(null, null);
    protected WeakReference<BVH> prevActorBvh = new WeakReference<>(null, null);
    protected WeakReference<Octree.OctreeImplementation> prevOctree = new WeakReference<>(null, null);
    protected WeakReference<Octree.OctreeImplementation> prevWaterOctree = new WeakReference<>(null, null);
    /** The blocks in Chunky's block palette, as they are in the world. */
    private WorldTree.Block[] worldBlocks = null;
    /** The block that rays that start under water are in. */
    protected int waterBlock = 0;

    protected AbstractTextureLoader texturePalette = null;
    protected ResourcePalette<PackedBlock> blockPalette = null;
    protected CachedResourcePalette<PackedMaterial> materialPalette = null;
    protected ResourcePalette<PackedAabbModel> aabbPalette = null;
    protected ResourcePalette<PackedQuadModel> quadPalette = null;
    protected ResourcePalette<PackedTriangleModel> trigPalette = null;
    protected int[] worldBvh = null;
    protected int[] actorBvh = null;
    protected PackedSun packedSun = null;
    protected int[] packedBiomes = null;
    protected PackedBiomes.Signature biomeSignature = null;
    /** The setting that the packed blocks were made with. */
    protected boolean hideUnknownBlocks = false;

    public boolean ensureLoad(Scene scene) {
        return this.ensureLoad(scene, false);
    }

    protected boolean ensureLoad(Scene scene, boolean force) {
        if (force ||
                this.texturePalette == null || this.blockPalette == null || this.materialPalette == null ||
                this.aabbPalette == null || this.quadPalette == null || this.trigPalette == null ||
                this.hideUnknownBlocks != scene.getHideUnknownBlocks() ||
                this.prevOctree.get() != scene.getWorldOctree().getImplementation() ||
                this.prevWaterOctree.get() != scene.getWaterOctree().getImplementation()) {
            this.modCount = -1;
            return this.load(0, ResetReason.SCENE_LOADED, scene);
        }
        return true;
    }

    /**
     * @return True if successfully loaded. False if loading failed.
     */
    public boolean load(int modCount, ResetReason resetReason, Scene scene) {
        // Already up to date
        if (this.modCount == modCount) {
            return true;
        }

        if (resetReason == ResetReason.NONE || resetReason == ResetReason.MODE_CHANGE) {
            this.modCount = modCount;
            return true;
        }

        AbstractTextureLoader texturePalette = this.createTextureLoader();
        ResourcePalette<PackedBlock> blockPalette = this.createBlockPalette();
        CachedResourcePalette<PackedMaterial> materialPalette = new CachedResourcePalette<>(this.createMaterialPalette());
        ResourcePalette<PackedAabbModel> aabbPalette = this.createAabbModelPalette();
        ResourcePalette<PackedQuadModel> quadPalette = this.createQuadModelPalette();
        ResourcePalette<PackedTriangleModel> trigPalette = this.createTriangleModelPalette();

        SceneEntities entities = Reflection.getFieldValue(scene, "entities", SceneEntities.class);
        BVH worldBvh = Reflection.getFieldValue(entities, "bvh", BVH.class);
        BVH actorBvh = Reflection.getFieldValue(entities, "actorBvh", BVH.class);

        boolean needTextureLoad = resetReason == ResetReason.SCENE_LOADED ||
                resetReason == ResetReason.MATERIALS_CHANGED ||
                hideUnknownBlocks != scene.getHideUnknownBlocks() ||
                prevWorldBvh.get() != worldBvh ||
                prevActorBvh.get() != actorBvh;

        if (needTextureLoad) {
            if (!(worldBvh instanceof BinaryBVH || worldBvh == BVH.EMPTY)) {
                Log.error("BVH implementation must extend BinaryBVH");
                return false;
            }
            if (!(actorBvh instanceof BinaryBVH || actorBvh == BVH.EMPTY)) {
                Log.error("BVH implementation must extend BinaryBVH");
                return false;
            }
            prevWorldBvh = new WeakReference<>(worldBvh, null);
            prevActorBvh = new WeakReference<>(actorBvh, null);
        }

        // Preload textures
        if (needTextureLoad) {
            scene.getPalette().getPalette().forEach(b -> PackedBlock.preloadTextures(b, texturePalette));
            if (worldBvh != BVH.EMPTY) preloadBvh((BinaryBVH) worldBvh, texturePalette);
            if (actorBvh != BVH.EMPTY) preloadBvh((BinaryBVH) actorBvh, texturePalette);
            texturePalette.get(Sun.texture);
            texturePalette.build();
        }

        boolean blocksChanged = false;
        int[] packedWorldBvh;
        int[] packedActorBvh;

        if (needTextureLoad) {
            List<Block> blocks = scene.getPalette().getPalette();
            int[] mediumClasses = PackedBlock.mediumClasses(blocks);
            WorldTree.Block[] worldBlocks = new WorldTree.Block[blocks.size()];
            hideUnknownBlocks = scene.getHideUnknownBlocks();
            for (int i = 0; i < worldBlocks.length; i++) {
                PackedBlock block = new PackedBlock(
                        blocks.get(i), mediumClasses[i], hideUnknownBlocks, texturePalette, materialPalette, aabbPalette, quadPalette);
                worldBlocks[i] = block.inWorld(blockPalette.put(block));
            }
            // The block of the water plane and of the water that rays start in. This is the water block of the scene's
            // palette (what Chunky's PreviewRayTracer uses for the plane), not Water.INSTANCE: the palette's block has
            // the default material properties (specular 0.255) and the material overrides of the scene.
            int newWaterBlock = blockPalette.put(new PackedBlock(
                    scene.getPalette().water, PackedBlock.MEDIUM_CLASS_WATER, false, texturePalette, materialPalette, aabbPalette, quadPalette));
            if (worldBvh != BVH.EMPTY) {
                packedWorldBvh = loadBvh((BinaryBVH) worldBvh, texturePalette, materialPalette, trigPalette);
            } else {
                packedWorldBvh = PackedBvhNode.EMPTY_NODE.node;
            }
            if (actorBvh != BVH.EMPTY) {
                packedActorBvh = loadBvh((BinaryBVH) actorBvh, texturePalette, materialPalette, trigPalette);
            } else {
                packedActorBvh = PackedBvhNode.EMPTY_NODE.node;
            }
            packedSun = new PackedSun(scene.sun(), texturePalette);

            if (this.texturePalette != null) this.texturePalette.release();
            if (this.blockPalette != null) this.blockPalette.release();
            if (this.materialPalette != null) this.materialPalette.release();
            if (this.aabbPalette != null) this.aabbPalette.release();
            if (this.quadPalette != null) this.quadPalette.release();
            if (this.trigPalette != null) this.trigPalette.release();

            this.texturePalette = texturePalette;
            this.blockPalette = blockPalette;
            this.materialPalette = materialPalette;
            this.aabbPalette = aabbPalette;
            this.quadPalette = quadPalette;
            this.trigPalette = trigPalette;
            this.worldBvh = packedWorldBvh;
            this.actorBvh = packedActorBvh;
            blocksChanged = !Arrays.equals(this.worldBlocks, worldBlocks);
            this.worldBlocks = worldBlocks;
            this.waterBlock = newWaterBlock;
        }

        // The world does not have to be loaded again for most changes of materials or entities.
        Octree.OctreeImplementation octree = scene.getWorldOctree().getImplementation();
        Octree.OctreeImplementation waterOctree = scene.getWaterOctree().getImplementation();
        if (resetReason == ResetReason.SCENE_LOADED || blocksChanged ||
                prevOctree.get() != octree || prevWaterOctree.get() != waterOctree) {
            if (!(octree instanceof PackedOctree && waterOctree instanceof PackedOctree)) {
                Log.error("The OpenCL renderer only works with the PACKED octree implementation (Chunky's default).");
                return false;
            }
            loadWorld(WorldTree.pack(((PackedOctree) octree).treeData, octree.getDepth(),
                    ((PackedOctree) waterOctree).treeData, waterOctree.getDepth(), this.worldBlocks));
            prevOctree = new WeakReference<>(octree, null);
            prevWaterOctree = new WeakReference<>(waterOctree, null);
        }

        // Biome colors only depend on the chunks that are loaded and on a setting, so they are not reloaded unless
        // those changed.
        PackedBiomes.Signature newBiomeSignature = PackedBiomes.signature(scene);
        if (packedBiomes == null || !newBiomeSignature.equals(biomeSignature)) {
            packedBiomes = PackedBiomes.pack(scene);
            biomeSignature = newBiomeSignature;
        }

        return true;
    }

    protected static void preloadBvh(BinaryBVH bvh, AbstractTextureLoader texturePalette) {
        Arrays.stream(bvh.packedPrimitives).flatMap(Arrays::stream).forEach(primitive -> {
            if (primitive instanceof TexturedTriangle) {
                texturePalette.get(((TexturedTriangle) primitive).material.texture);
            }
        });
    }

    /** The size of the stack that the kernels use to traverse a BVH (BVH_STACK_SIZE in bvh.h). */
    private static final int BVH_STACK_SIZE = 64;

    protected static int[] loadBvh(BinaryBVH bvh,
                                  AbstractTextureLoader texturePalette,
                                  ResourcePalette<PackedMaterial> materialPalette,
                                  ResourcePalette<PackedTriangleModel> trigPalette) {
        if (bvh.depth > BVH_STACK_SIZE) {
            Log.warn("A BVH is " + bvh.depth + " levels deep, but the OpenCL renderer can only traverse "
                    + BVH_STACK_SIZE + ". Some entities may not be rendered.");
        }
        int[] out = new int[bvh.packed.length];
        for (int i = 0; i < out.length; i += 7) {
            PackedBvhNode node = new PackedBvhNode(bvh.packed, i, bvh.packedPrimitives, texturePalette, materialPalette, trigPalette);
            System.arraycopy(node.pack().elements(), 0, out, i, 7);
        }
        return out;
    }

    /**
     * @param world The blocks and the water of the scene, see {@link WorldTree}.
     */
    protected abstract void loadWorld(int[] world);

    protected abstract AbstractTextureLoader createTextureLoader();
    protected abstract ResourcePalette<PackedBlock> createBlockPalette();
    protected abstract ResourcePalette<PackedMaterial> createMaterialPalette();
    protected abstract ResourcePalette<PackedAabbModel> createAabbModelPalette();
    protected abstract ResourcePalette<PackedQuadModel> createQuadModelPalette();
    protected abstract ResourcePalette<PackedTriangleModel> createTriangleModelPalette();
}
