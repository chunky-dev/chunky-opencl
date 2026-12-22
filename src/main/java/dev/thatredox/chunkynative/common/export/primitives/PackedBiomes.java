package dev.thatredox.chunkynative.common.export.primitives;

import it.unimi.dsi.fastutil.ints.IntArrayList;
import it.unimi.dsi.fastutil.objects.Object2IntOpenHashMap;
import se.llbit.chunky.renderer.scene.Scene;
import se.llbit.chunky.renderer.scene.biome.BiomeStructure;
import se.llbit.chunky.world.ChunkPosition;
import se.llbit.log.Log;
import se.llbit.math.Vector3i;

import java.lang.ref.WeakReference;
import java.util.Arrays;
import java.util.Collection;

import dev.thatredox.chunkynative.util.Reflection;

/**
 * Exports the biome colors (grass, foliage, dry foliage and water) of a scene.
 * <p>
 * Chunky stores a color for every column of the loaded world. Many columns share the same set of colors, so the
 * colors are stored in a palette. The columns reference the palette through a two level map, which is the same
 * structure that Chunky uses itself: a grid with one entry for every chunk, which either contains the palette index
 * of the entire chunk (if it is uniform), or points to a tile with the palette indices of its 16x16 columns.
 * <p>
 * Layout of the exported buffer (all values are 32 bit):
 * <pre>
 *  0: x coordinate of the octree origin in the world
 *  1: z coordinate of the octree origin in the world
 *  2: smallest chunk x coordinate in the grid (world coordinates)
 *  3: smallest chunk z coordinate in the grid (world coordinates)
 *  4: width of the grid in chunks
 *  5: depth of the grid in chunks
 *  6: number of palette entries
 *  7: offset of the grid in the buffer
 *  8: offset of the tiles in the buffer
 *  9-11: unused
 *  12...: the palette. Every entry is 12 floats: linear rgb of the grass, foliage, dry foliage and water color.
 *         Entry 0 is the color Chunky uses for columns that have no biome data.
 *  grid: for every chunk (x fastest). {@link #UNLOADED} (-1) if the chunk is not loaded. Otherwise, if negative, the
 *        lower 31 bits are the palette index of the whole chunk. Otherwise it is the number of the tile.
 *  tiles: 256 palette indices per tile (x fastest).
 * </pre>
 * Must be kept in sync with biomes.h.
 */
public final class PackedBiomes {
    public static final int HEADER_SIZE = 12;
    public static final int PALETTE_ENTRY_SIZE = 12;
    private static final int TILE_SIZE = 16 * 16;
    /** Grid value of the chunks that are not loaded. */
    public static final int UNLOADED = -1;

    private PackedBiomes() {}

    /**
     * The parts of a scene that its biome colors depend on. If two signatures are equal, the exported biome colors
     * are equal.
     */
    public static final class Signature {
        private final WeakReference<BiomeStructure>[] structures;
        private final boolean biomeColors;
        private final int originX;
        private final int originY;
        private final int originZ;
        private final int chunkCount;

        @SuppressWarnings("unchecked")
        private Signature(Scene scene) {
            this.structures = new WeakReference[4];
            String[] names = {"grassTexture", "foliageTexture", "dryFoliageTexture", "waterTexture"};
            for (int i = 0; i < 4; i++) {
                structures[i] = new WeakReference<>(
                        Reflection.getFieldValueNullable(scene, names[i], BiomeStructure.class), null);
            }
            this.biomeColors = scene.biomeColorsEnabled();
            Vector3i origin = scene.getOrigin();
            this.originX = origin.x;
            this.originY = origin.y;
            this.originZ = origin.z;
            this.chunkCount = scene.numberOfChunks();
        }

        @Override
        public boolean equals(Object o) {
            if (this == o) return true;
            if (!(o instanceof Signature)) return false;
            Signature that = (Signature) o;
            if (biomeColors != that.biomeColors || originX != that.originX || originY != that.originY ||
                    originZ != that.originZ || chunkCount != that.chunkCount) {
                return false;
            }
            for (int i = 0; i < 4; i++) {
                if (structures[i].get() != that.structures[i].get()) return false;
            }
            return true;
        }

        @Override
        public int hashCode() {
            return Arrays.hashCode(new int[] {biomeColors ? 1 : 0, originX, originY, originZ, chunkCount});
        }
    }

    public static Signature signature(Scene scene) {
        return new Signature(scene);
    }

    private static final class PaletteKey {
        final int[] values;

        PaletteKey(int[] values) {
            this.values = values;
        }

        @Override
        public boolean equals(Object o) {
            return o instanceof PaletteKey && Arrays.equals(values, ((PaletteKey) o).values);
        }

        @Override
        public int hashCode() {
            return Arrays.hashCode(values);
        }
    }

    private static final class Palette {
        final Object2IntOpenHashMap<PaletteKey> indices = new Object2IntOpenHashMap<>();
        final IntArrayList entries = new IntArrayList();

        // Identity of the arrays of the previous lookup, which is very likely to be the same for the next one.
        float[][] previous = new float[4][];
        int previousIndex = -1;

        int get(float[] grass, float[] foliage, float[] dryFoliage, float[] water) {
            if (previousIndex >= 0 && previous[0] == grass && previous[1] == foliage &&
                    previous[2] == dryFoliage && previous[3] == water) {
                return previousIndex;
            }

            int[] key = new int[PALETTE_ENTRY_SIZE];
            float[][] colors = {grass, foliage, dryFoliage, water};
            for (int c = 0; c < 4; c++) {
                for (int i = 0; i < 3; i++) {
                    key[c * 3 + i] = Float.floatToIntBits(colors[c][i]);
                }
            }
            PaletteKey paletteKey = new PaletteKey(key);
            int index = indices.getOrDefault(paletteKey, -1);
            if (index < 0) {
                index = entries.size() / PALETTE_ENTRY_SIZE;
                indices.put(paletteKey, index);
                for (int v : key) entries.add(v);
            }
            previous = colors;
            previousIndex = index;
            return index;
        }
    }

    /**
     * Export the biome colors of a scene.
     */
    public static int[] pack(Scene scene) {
        Vector3i origin = scene.getOrigin();
        Collection<ChunkPosition> chunks = scene.getChunks();

        Palette palette = new Palette();
        // Entry 0 is the color for columns without data. A position that is far outside of the scene is guaranteed to
        // have no data.
        int far = -(1 << 24);
        palette.get(scene.getGrassColor(far, 0, far), scene.getFoliageColor(far, 0, far),
                scene.getDryFoliageColor(far, 0, far), scene.getWaterColor(far, 0, far));

        // The grid is also needed if the biome colors are disabled: it tells which chunks are loaded (which the water
        // plane depends on). Columns of loaded chunks then simply use the default colors.
        boolean useBiomes = !chunks.isEmpty();

        int minChunkX = 0, minChunkZ = 0, gridWidth = 0, gridDepth = 0;
        int[] grid = new int[0];
        IntArrayList tiles = new IntArrayList();

        if (useBiomes) {
            minChunkX = Integer.MAX_VALUE;
            minChunkZ = Integer.MAX_VALUE;
            int maxChunkX = Integer.MIN_VALUE;
            int maxChunkZ = Integer.MIN_VALUE;
            for (ChunkPosition cp : chunks) {
                minChunkX = Math.min(minChunkX, cp.x);
                minChunkZ = Math.min(minChunkZ, cp.z);
                maxChunkX = Math.max(maxChunkX, cp.x);
                maxChunkZ = Math.max(maxChunkZ, cp.z);
            }
            gridWidth = maxChunkX - minChunkX + 1;
            gridDepth = maxChunkZ - minChunkZ + 1;
            long gridSize = (long) gridWidth * gridDepth;
            if (gridSize > (1 << 26)) {
                Log.warn("The loaded area is too large to export its biome colors. Biome colors are disabled and " +
                        "chunks are considered unloaded.");
                useBiomes = false;
                gridWidth = 0;
                gridDepth = 0;
            } else {
                grid = new int[(int) gridSize];
                // Chunks that are not loaded use the default entry.
                Arrays.fill(grid, UNLOADED);
            }
        }

        if (useBiomes) {
            // The 3D structures have a different color for every height. Use a typical surface height.
            boolean is3d = BiomeStructure.get(scene.getBiomeStructureImplementation()).is3d();
            if (is3d && scene.biomeColorsEnabled()) {
                Log.warn("The OpenCL renderer does not support 3D biome structures. It uses the biome colors at y=64.");
            }
            int y = is3d ? 64 - origin.y : 0;

            int[] tile = new int[TILE_SIZE];
            for (ChunkPosition cp : chunks) {
                boolean uniform = true;
                for (int lz = 0; lz < 16; lz++) {
                    int z = cp.z * 16 + lz - origin.z;
                    for (int lx = 0; lx < 16; lx++) {
                        int x = cp.x * 16 + lx - origin.x;
                        int index = palette.get(scene.getGrassColor(x, y, z), scene.getFoliageColor(x, y, z),
                                scene.getDryFoliageColor(x, y, z), scene.getWaterColor(x, y, z));
                        tile[lz * 16 + lx] = index;
                        if (index != tile[0]) uniform = false;
                    }
                }

                int gridIndex = (cp.z - minChunkZ) * gridWidth + (cp.x - minChunkX);
                if (uniform) {
                    grid[gridIndex] = tile[0] | Integer.MIN_VALUE;
                } else {
                    grid[gridIndex] = tiles.size() / TILE_SIZE;
                    tiles.addElements(tiles.size(), tile);
                }
            }
        }

        int paletteSize = palette.entries.size();
        int gridOffset = HEADER_SIZE + paletteSize;
        int tilesOffset = gridOffset + grid.length;
        int[] out = new int[tilesOffset + tiles.size() + 1];
        out[0] = origin.x;
        out[1] = origin.z;
        out[2] = minChunkX;
        out[3] = minChunkZ;
        out[4] = gridWidth;
        out[5] = gridDepth;
        out[6] = paletteSize / PALETTE_ENTRY_SIZE;
        out[7] = gridOffset;
        out[8] = tilesOffset;
        System.arraycopy(palette.entries.elements(), 0, out, HEADER_SIZE, paletteSize);
        System.arraycopy(grid, 0, out, gridOffset, grid.length);
        System.arraycopy(tiles.elements(), 0, out, tilesOffset, tiles.size());
        return out;
    }
}
