package dev.thatredox.chunkynative.opencl.renderer.export.textureexporter;

import se.llbit.chunky.resources.SolidColorTexture;
import se.llbit.math.Vector4;

import java.util.Arrays;

/**
 * A texture that has the same color everywhere. It is not loaded from a file, so its image is only a placeholder.
 */
public class SolidColorTextureExporter implements TextureExporter {
    private final byte[] texel;

    public SolidColorTextureExporter(SolidColorTexture texture) {
        Vector4 color = new Vector4();
        texture.getColor(0.5, 0.5, color);
        this.texel = new byte[] {
                SignTextureExporter.toSrgbByte((float) color.x),
                SignTextureExporter.toSrgbByte((float) color.y),
                SignTextureExporter.toSrgbByte((float) color.z),
                (byte) Math.round(color.w * 255.0)
        };
    }

    @Override
    public int getWidth() {
        return 1;
    }

    @Override
    public int getHeight() {
        return 1;
    }

    @Override
    public byte[] getTexture() {
        return texel;
    }

    @Override
    public int textureHashCode() {
        return Arrays.hashCode(texel);
    }

    @Override
    public boolean equals(TextureExporter other) {
        return other instanceof SolidColorTextureExporter
                && Arrays.equals(texel, ((SolidColorTextureExporter) other).texel);
    }
}
