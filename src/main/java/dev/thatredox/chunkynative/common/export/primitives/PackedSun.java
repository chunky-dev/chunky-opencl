package dev.thatredox.chunkynative.common.export.primitives;

import dev.thatredox.chunkynative.common.export.texture.AbstractTextureLoader;
import dev.thatredox.chunkynative.common.export.Packer;
import it.unimi.dsi.fastutil.ints.IntArrayList;
import org.apache.commons.math3.util.FastMath;
import se.llbit.chunky.renderer.scene.Scene;
import se.llbit.chunky.renderer.scene.sky.Sun;
import se.llbit.math.Vector3;

public class PackedSun implements Packer {
    public final int flags;
    public final long texture;
    public final float intensity;
    public final float altitude;
    public final float azimuth;
    public final float luminosity;
    public final float radius;
    public final Vector3 emittance;
    public final Vector3 apparentTextureBrightness;
    public final Vector3 color;

    public PackedSun(Sun sun, AbstractTextureLoader texturePalette) {
        flags = sun.drawTexture() ? 1 : 0;
        texture = texturePalette.get(Sun.texture).get();
        intensity = (float) sun.getIntensity();
        altitude = (float) sun.getAltitude();
        azimuth = (float) sun.getAzimuth();
        luminosity = (float) sun.getLuminosity();
        radius = (float) sun.getSunRadius();
        emittance = new Vector3(sun.getEmittance());
        color = new Vector3(sun.getColor());

        // Mirrors Sun.initSun(): the apparent brightness of the sun texture.
        Vector3 apparent = sun.getEnableTextureModification() ? new Vector3(sun.getApparentColor()) : new Vector3(1, 1, 1);
        apparent.scale(FastMath.pow(sun.getApparentBrightness(), Scene.DEFAULT_GAMMA));
        apparentTextureBrightness = apparent;
    }

    /**
     * Pack the sun into ints.
     * 0: Flags. 1 if the sun texture should be drawn. 0 if not.
     * 1 & 2: Sun texture reference.
     * 3: float sun intensity
     * 4: float sun altitude
     * 5: float sun azimuth
     * 6: float sun luminosity
     * 7: (unused)
     * 8: float sun radius (radians)
     * 9-11: float emittance (rgb), the light the sun casts on surfaces
     * 12-14: float apparent texture brightness (rgb), used when the sun disc is seen directly
     * 15-17: float color (rgb), used when the sun disc is seen through diffuse reflections
     */
    @Override
    public IntArrayList pack() {
        IntArrayList out = new IntArrayList(18);
        out.add(flags);
        out.add((int) (texture >>> 32));
        out.add((int) texture);
        out.add(Float.floatToIntBits(intensity));
        out.add(Float.floatToIntBits(altitude));
        out.add(Float.floatToIntBits(azimuth));
        out.add(Float.floatToIntBits(luminosity));
        out.add(0);
        out.add(Float.floatToIntBits(radius));
        addVec(out, emittance);
        addVec(out, apparentTextureBrightness);
        addVec(out, color);
        return out;
    }

    private static void addVec(IntArrayList out, Vector3 v) {
        out.add(Float.floatToIntBits((float) v.x));
        out.add(Float.floatToIntBits((float) v.y));
        out.add(Float.floatToIntBits((float) v.z));
    }
}
