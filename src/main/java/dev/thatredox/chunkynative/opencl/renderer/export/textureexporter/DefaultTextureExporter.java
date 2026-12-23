package dev.thatredox.chunkynative.opencl.renderer.export.textureexporter;

import se.llbit.chunky.resources.AnimatedTexture;
import se.llbit.chunky.resources.Texture;

public class DefaultTextureExporter implements TextureExporter {
    protected final Texture texture;

    public DefaultTextureExporter(Texture texture) {
        this.texture = texture;
    }

    /**
     * An animated texture is a vertical strip of square frames. Chunky only shows the first frame of it, unless the
     * model that uses it selects a frame (see PackedQuadModel, which exports the whole strip as a plain texture).
     */
    private static int visibleHeight(Texture texture) {
        if (texture instanceof AnimatedTexture) {
            return Math.max(1, Math.min(texture.getWidth(), texture.getHeight()));
        }
        return texture.getHeight();
    }

    @Override
    public int getWidth() {
        return texture.getWidth();
    }

    @Override
    public int getHeight() {
        return visibleHeight(texture);
    }

    /**
     * The texture is exported exactly as it is stored by Chunky (8 bit non-linear RGBA). The kernels convert it to
     * linear color space when it is read, like Chunky does. Converting before upload would quantize the dark
     * colors to 8 bit linear.
     */
    @Override
    public byte[] getTexture() {
        int[] data = texture.getData();
        byte[] out = new byte[getHeight() * getWidth() * 4];
        int index = 0;
        for (int y = 0; y < getHeight(); y++) {
            for (int x = 0; x < getWidth(); x++) {
                int argb = data[getWidth() * y + x];
                out[index] = (byte) (argb >> 16);
                out[index+1] = (byte) (argb >> 8);
                out[index+2] = (byte) argb;
                out[index+3] = (byte) (argb >>> 24);
                index += 4;
            }
        }
        return out;
    }

    @Override
    public int textureHashCode() {
        int[] data = texture.getData();
        int n = getWidth() * getHeight();
        int h = 1;
        for (int i = 0; i < n; i++) {
            h = 31 * h + data[i];
        }
        return h;
    }

    @Override
    public boolean equals(TextureExporter other) {
        if (this.getWidth() != other.getWidth()) return false;
        if (this.getHeight() != other.getHeight()) return false;
        if (other instanceof DefaultTextureExporter) {
            // Only the visible rows count: the rest of an animated texture is not exported.
            int[] a = this.texture.getData();
            int[] b = ((DefaultTextureExporter) other).texture.getData();
            int n = getWidth() * getHeight();
            for (int i = 0; i < n; i++) {
                if (a[i] != b[i]) return false;
            }
            return true;
        }
        return false;
    }
}
