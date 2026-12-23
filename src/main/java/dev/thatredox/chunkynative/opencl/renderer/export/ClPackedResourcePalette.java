package dev.thatredox.chunkynative.opencl.renderer.export;

import dev.thatredox.chunkynative.common.export.Packer;
import dev.thatredox.chunkynative.common.export.ResourcePalette;
import dev.thatredox.chunkynative.opencl.context.ClContext;
import dev.thatredox.chunkynative.opencl.util.ClIntBuffer;
import it.unimi.dsi.fastutil.ints.IntArrayList;
import org.jocl.cl_mem;

public class ClPackedResourcePalette<T extends Packer> implements ResourcePalette<T>, AutoCloseable {
    protected ClIntBuffer buffer = null;
    protected IntArrayList palette = new IntArrayList();
    protected final ClContext context;

    public ClPackedResourcePalette(ClContext context) {
        this.context = context;
    }

    @Override
    public int put(T resource) {
        if (buffer != null) throw new IllegalStateException("Attempted to modify a locked palette.");
        int ptr = palette.size();
        palette.addAll(resource.pack());
        return ptr;
    }

    public ClIntBuffer build() {
        if (buffer == null) {
            buffer = new ClIntBuffer(palette, context);
        }
        return buffer;
    }

    public cl_mem get() {
        return build().get();
    }

    @Override
    public void close() {
        if (buffer != null) {
            buffer.close();
        }
    }

    /**
     * Free the GPU buffer, which was built from the palette when it was first used. The scene loader calls this when
     * the palette is replaced, otherwise the buffer would stay on the GPU until the garbage collector gets to it.
     */
    @Override
    public void release() {
        close();
    }
}
