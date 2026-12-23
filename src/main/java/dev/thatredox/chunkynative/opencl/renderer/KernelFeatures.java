package dev.thatredox.chunkynative.opencl.renderer;

import dev.thatredox.chunkynative.common.export.WorldTree;
import dev.thatredox.chunkynative.common.export.primitives.PackedSettings;

/**
 * The parts of the kernels that a scene needs. The kernels are compiled without the other parts, which makes them several
 * times faster: a GPU has to reserve registers for all of the code of a kernel, whether it runs or not, and the more
 * registers a kernel needs, the fewer pixels a GPU works on at the same time.
 * <p>
 * The features are the bits of a number. This must match features.h.
 */
public final class KernelFeatures {
    // Bits 0 to 7 are the types of the blocks in the world, see PackedBlock.
    private static final int WATER = 1 << 5;
    private static final int SPECIAL_BLOCKS = 1 << 7;

    public static final int ENTITIES = 1 << 8;
    private static final int FOG = 1 << 9;
    private static final int CLOUDS = 1 << 10;
    private static final int WATER_PLANE = 1 << 11;
    private static final int WAVES = 1 << 12;
    private static final int LARGE_WORLD_NODES = 1 << 13;

    /** Everything that the preview draws, for all scenes. */
    public static final int PREVIEW = 0xFFFF & ~(FOG | WAVES);

    private KernelFeatures() {
    }

    /** The features for a packed world, see {@link WorldTree}. */
    static int ofWorld(int[] world) {
        return WorldTree.blockTypes(world) | (WorldTree.hasLargeNodes(world) ? LARGE_WORLD_NODES : 0);
    }

    /** The features that the path tracer needs. */
    static int of(ClSceneLoader scene, PackedSettings settings) {
        int features = scene.getFeatures();
        if (settings.hasFog()) features |= FOG;
        if (settings.hasClouds()) features |= CLOUDS;
        if (settings.hasWaterPlane()) features |= WATER_PLANE | WATER;
        // Cauldrons, which can have water in them, are special blocks.
        if (settings.hasWaves() && (features & (WATER | SPECIAL_BLOCKS)) != 0) features |= WAVES;
        return features;
    }
}
