package dev.thatredox.chunkynative.common.export;

import it.unimi.dsi.fastutil.ints.IntArrayList;
import it.unimi.dsi.fastutil.longs.Long2IntOpenHashMap;

import java.util.Arrays;
import java.util.Objects;

/**
 * The world, in the form that the kernels walk through.
 * <p>
 * Chunky keeps the blocks and the water in two octrees. A GPU spends much of its time waiting for the memory, so this
 * merges them into one tree that needs fewer steps: a ray walks through the world once instead of twice, and finds a
 * block in at most three steps. These are a grid of cubes of 16 blocks, nodes that divide such a cube into 4x4x4 cubes
 * of 4 blocks, and nodes that divide those into 4x4x4 blocks.
 * <p>
 * An entry of the grid or of a node is
 * <ul>
 *   <li>negative: a pointer to a node, with the highest bit set, or</li>
 *   <li>a leaf: the number of a cell (see below) times 16, plus the binary logarithm of the size of the cube that is
 *   filled with it. That cube can be larger than the entry, then all entries in the cube are the same.</li>
 * </ul>
 * Most of the memory is used by the nodes at the bottom. Their entries have 16 bits: the number of a cell times 2, plus
 * 1 if a cube of 2 blocks is filled with it. A world with too many different cells for that has 32 bits there too.
 * <p>
 * A cell is a combination of a block and the water that is in the same place. Cell 0 is air without water. The layout of
 * the data must match world.h.
 */
public final class WorldTree {
    /** The binary logarithm of the size of the cubes in the grid. */
    private static final int GRID_LEVEL = 4;
    private static final int NODE_SIZE = 64;
    private static final int POINTER_BIT = 0x80000000;
    /** The largest number of a cell that fits into an entry with 16 bits. */
    private static final int MAX_SMALL_CELL = 0x7FFF;

    private static final int HEADER_SIZE = 12;
    private static final int CELL_SIZE = 4;

    // Flags of a cell. Must be kept in sync with world.h.
    /** The bits with the type of the block (the types of PackedBlock). */
    private static final int CELL_TYPE_MASK = 0xF;
    /** A full block that rays go through where its texture is transparent. */
    public static final int CELL_SEE_THROUGH = 1 << 4;
    /** There is water in the cell. */
    public static final int CELL_WATER = 1 << 5;
    /** The water fills the whole cell. */
    public static final int CELL_WATER_FULL = 1 << 6;

    private static final int TYPE_INVISIBLE = 0;
    private static final int TYPE_WATER = 5;

    /** For tests: use 32 bits for all entries. */
    private static final boolean FORCE_LARGE = Boolean.getBoolean("chunkycl.largeWorldNodes");

    /** What the tree has to know about a block. */
    public static final class Block {
        /** The pointer to the block in the packed block palette. */
        public final int pointer;
        /** The type of the block, see PackedBlock. */
        public final int type;
        /** The medium class of the block, see PackedBlock. */
        public final int mediumClass;
        /** {@link #CELL_SEE_THROUGH} and {@link #CELL_WATER_FULL}, if they apply. */
        public final int flags;

        public Block(int pointer, int type, int mediumClass, int flags) {
            this.pointer = pointer;
            this.type = type;
            this.mediumClass = mediumClass;
            this.flags = flags;
        }

        @Override
        public boolean equals(Object o) {
            if (!(o instanceof Block)) return false;
            Block that = (Block) o;
            return pointer == that.pointer && type == that.type && mediumClass == that.mediumClass && flags == that.flags;
        }

        @Override
        public int hashCode() {
            return Objects.hash(pointer, type, mediumClass, flags);
        }
    }

    /** A value of an octree that is not in the palette, which makes it air. */
    private static final int AIR = Integer.MIN_VALUE;

    private final Block[] palette;
    private final int[] blocks;
    private final int blocksDepth;
    private final int[] water;
    private final int waterDepth;

    /** The part of the grid that is not empty: the lowest and the highest coordinates. */
    private final int[] min = {Integer.MAX_VALUE, Integer.MAX_VALUE, Integer.MAX_VALUE};
    private final int[] max = {-1, -1, -1};

    private final IntArrayList cells = new IntArrayList();
    private final Long2IntOpenHashMap cellNumbers = new Long2IntOpenHashMap();

    /** The nodes of the two levels while they are made. */
    private final int[] upperNode = new int[NODE_SIZE];
    private final int[] lowerNode = new int[NODE_SIZE];

    /** The result, or null while the nodes are only counted. */
    private int[] out = null;
    /** The end of the part of the result that has been written. */
    private int end = 0;
    private long upperNodes = 0;
    private long lowerNodes = 0;
    /** True if the entries of the nodes at the bottom have 32 bits. */
    private boolean large = false;

    /**
     * Merge the octrees of a scene.
     *
     * @param blocks      The octree with the blocks. A positive value is a pointer to 8 children, everything else is a
     *                    leaf with the negated index of a block in the palette. Values without a block count as air.
     * @param blocksDepth The depth of the octree with the blocks.
     * @param water       The octree with the water.
     * @param waterDepth  The depth of the octree with the water.
     * @param palette     The blocks.
     */
    public static int[] pack(int[] blocks, int blocksDepth, int[] water, int waterDepth, Block[] palette) {
        return new WorldTree(blocks, blocksDepth, water, waterDepth, palette).pack();
    }

    /**
     * The types of the blocks in a packed world: bit n is set if there is a block of the type n (see PackedBlock).
     */
    public static int blockTypes(int[] world) {
        int types = 0;
        for (int cell = world[6]; cell < world[7]; cell += CELL_SIZE) {
            types |= 1 << (world[cell] & CELL_TYPE_MASK);
            if ((world[cell] & CELL_WATER) != 0) types |= 1 << TYPE_WATER;
        }
        return types;
    }

    /**
     * @return True if the entries of the nodes at the bottom of a packed world have 32 bits.
     */
    public static boolean hasLargeNodes(int[] world) {
        return world[11] != 0;
    }

    private WorldTree(int[] blocks, int blocksDepth, int[] water, int waterDepth, Block[] palette) {
        this.blocks = grow(blocks, blocksDepth);
        this.blocksDepth = Math.max(blocksDepth, GRID_LEVEL);
        this.water = grow(water, waterDepth);
        this.waterDepth = Math.max(waterDepth, GRID_LEVEL);
        this.palette = palette;
        cell(-1, -1);
    }

    /** Make an octree at least as large as a cube of the grid. */
    private static int[] grow(int[] tree, int depth) {
        for (; depth < GRID_LEVEL; depth++) {
            int root = tree.length;
            tree = Arrays.copyOf(tree, root + 8);
            Arrays.fill(tree, root, root + 8, AIR);
            tree[root] = tree[0];
            tree[0] = root;
        }
        return tree;
    }

    private int[] pack() {
        findBounds(blocks, blocks[0], blocksDepth, 0, 0, 0);
        findBounds(water, water[0], waterDepth, 0, 0, 0);
        if (max[0] < 0) {
            // There is nothing in the world.
            Arrays.fill(min, 0);
            Arrays.fill(max, 0);
        }

        // Count the nodes, and find all cells.
        int sizeX = max[0] - min[0] + 1;
        int sizeZ = max[2] - min[2] + 1;
        long gridSize = (long) sizeX * (max[1] - min[1] + 1) * sizeZ;
        packGrid();

        large = FORCE_LARGE || cells.size() / CELL_SIZE - 1 > MAX_SMALL_CELL;
        int cellsStart = HEADER_SIZE;
        int gridStart = cellsStart + cells.size();
        long size = gridStart + gridSize + upperNodes * NODE_SIZE + lowerNodes * (large ? NODE_SIZE : NODE_SIZE / 2);
        if (size > Integer.MAX_VALUE - 8) {
            throw new IllegalArgumentException("The world is too large.");
        }
        out = new int[(int) size];
        for (int axis = 0; axis < 3; axis++) {
            out[axis] = min[axis] << GRID_LEVEL;
            out[3 + axis] = (max[axis] + 1) << GRID_LEVEL;
        }
        out[6] = cellsStart;
        out[7] = gridStart;
        out[8] = sizeX;
        out[9] = sizeZ;
        out[10] = 1 << Math.max(blocksDepth, waterDepth);
        out[11] = large ? 1 : 0;
        cells.getElements(0, out, cellsStart, cells.size());
        end = gridStart + (int) gridSize;
        packGrid();
        return out;
    }

    private void packGrid() {
        int i = HEADER_SIZE + cells.size();
        for (int y = min[1]; y <= max[1]; y++) {
            for (int z = min[2]; z <= max[2]; z++) {
                for (int x = min[0]; x <= max[0]; x++) {
                    int entry = gridEntry(x, y, z);
                    if (out != null) out[i++] = entry;
                }
            }
        }
    }

    /** Extend the bounds with the cubes of the grid that are not empty in the given part of an octree. */
    private void findBounds(int[] tree, int value, int level, int x, int y, int z) {
        if (value > 0 && level > GRID_LEVEL) {
            for (int i = 0; i < 8; i++) {
                findBounds(tree, tree[value + i], level - 1, x << 1 | i >> 2, y << 1 | (i >> 1) & 1, z << 1 | i & 1);
            }
        } else if (value > 0 || (tree == blocks ? cell(-value, -1) : cell(-1, -value)) != 0) {
            int[] position = {x, y, z};
            int size = 1 << (level - GRID_LEVEL);
            for (int axis = 0; axis < 3; axis++) {
                min[axis] = Math.min(min[axis], position[axis] * size);
                max[axis] = Math.max(max[axis], (position[axis] + 1) * size - 1);
            }
        }
    }

    /** The level that the last call of {@link #find} reached. */
    private int foundLevel;

    /** The value of an octree for a cube of the grid. */
    private int find(int[] tree, int depth, int x, int y, int z) {
        int value = tree[0];
        int level = depth;
        int size = depth - GRID_LEVEL;
        if (x >> size != 0 || y >> size != 0 || z >> size != 0) {
            // The octrees can have different sizes.
            value = AIR;
            level = GRID_LEVEL;
        }
        while (value > 0 && level > GRID_LEVEL) {
            level--;
            int bit = level - GRID_LEVEL;
            value = tree[value + (((x >> bit) & 1) << 2 | ((y >> bit) & 1) << 1 | (z >> bit) & 1)];
        }
        foundLevel = level;
        return value;
    }

    private int gridEntry(int x, int y, int z) {
        int block = find(blocks, blocksDepth, x, y, z);
        int level = foundLevel;
        int waterBlock = find(water, waterDepth, x, y, z);
        level = Math.min(level, foundLevel);
        return entry(block, waterBlock, level);
    }

    /** The entry for a cube with the given values in the octrees. */
    private int entry(int block, int waterBlock, int level) {
        if (block <= 0 && waterBlock <= 0) {
            return leaf(cell(-block, -waterBlock), level);
        }

        // The cube is not the same everywhere. Two steps in the octrees are one step in this tree.
        int[] node = level == GRID_LEVEL ? upperNode : lowerNode;
        for (int i = 0; i < 8; i++) {
            int blockChild = child(blocks, block, i);
            int waterChild = child(water, waterBlock, i);
            boolean leaf = blockChild <= 0 && waterChild <= 0;
            int leafEntry = leaf ? entry(blockChild, waterChild, level - 1) : 0;
            for (int j = 0; j < 8; j++) {
                // The children in an octree are in the order x, y, z.
                int x = (i >> 2) << 1 | j >> 2;
                int y = ((i >> 1) & 1) << 1 | (j >> 1) & 1;
                int z = (i & 1) << 1 | j & 1;
                node[y << 4 | z << 2 | x] = leaf ? leafEntry :
                        entry(child(blocks, blockChild, j), child(water, waterChild, j), level - 2);
            }
        }

        boolean same = node[0] >= 0;
        for (int i = 1; same && i < NODE_SIZE; i++) {
            same = node[i] >= 0 && node[i] >> 4 == node[0] >> 4;
        }
        if (same) {
            // Different in the octrees but not here, for example two kinds of air.
            return leaf(node[0] >> 4, level);
        }
        return level == GRID_LEVEL ? addUpperNode(node) : addLowerNode(node);
    }

    private int addUpperNode(int[] entries) {
        upperNodes++;
        int start = end;
        if (out != null) {
            System.arraycopy(entries, 0, out, start, NODE_SIZE);
            end += NODE_SIZE;
        }
        return POINTER_BIT | start;
    }

    private int addLowerNode(int[] entries) {
        lowerNodes++;
        int start = end;
        if (out != null) {
            // All entries are leaves with the size 1 or 2.
            if (large) {
                for (int i = 0; i < NODE_SIZE; i++) {
                    out[end++] = smallLeaf(entries[i]);
                }
            } else {
                for (int i = 0; i < NODE_SIZE; i += 2) {
                    out[end++] = smallLeaf(entries[i]) | smallLeaf(entries[i + 1]) << 16;
                }
            }
        }
        return POINTER_BIT | start;
    }

    private static int smallLeaf(int leaf) {
        return leaf >> 4 << 1 | leaf & 1;
    }

    private static int child(int[] tree, int value, int index) {
        return value > 0 ? tree[value + index] : value;
    }

    private static int leaf(int cell, int level) {
        return cell << 4 | level;
    }

    /** The number of the cell with the given block and water (indices in the palette). */
    private int cell(int blockIndex, int waterIndex) {
        Block block = blockIndex >= 0 && blockIndex < palette.length ? palette[blockIndex] : null;
        if (block != null && block.type == TYPE_INVISIBLE) block = null;
        Block waterBlock = waterIndex >= 0 && waterIndex < palette.length ? palette[waterIndex] : null;
        if (waterBlock != null && waterBlock.type != TYPE_WATER) waterBlock = null;

        // The pointer of a block can be 0, so its presence is a part of the key.
        long key = (block == null ? 0L : block.pointer + 1L) << 32 | (waterBlock == null ? 0L : waterBlock.pointer + 1L);
        int number = cellNumbers.getOrDefault(key, -1);
        if (number < 0) {
            number = cells.size() / CELL_SIZE;
            cellNumbers.put(key, number);
            int flags = 0;
            if (block != null) flags |= block.type & CELL_TYPE_MASK | block.flags & CELL_SEE_THROUGH;
            if (waterBlock != null) flags |= CELL_WATER | waterBlock.flags & CELL_WATER_FULL;
            cells.add(flags);
            cells.add(block == null ? 0 : block.pointer);
            cells.add(block == null ? 0 : block.mediumClass);
            cells.add(waterBlock == null ? 0 : waterBlock.pointer);
        }
        return number;
    }
}
