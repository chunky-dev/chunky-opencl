package dev.thatredox.chunkynative.opencl.renderer.scene;


import static org.jocl.CL.*;

import dev.thatredox.chunkynative.opencl.context.ClContext;
import dev.thatredox.chunkynative.opencl.util.ClMemory;
import org.apache.commons.math3.util.FastMath;
import org.jocl.*;

import se.llbit.chunky.renderer.scene.Scene;
import se.llbit.chunky.renderer.scene.sky.Sky;
import se.llbit.chunky.renderer.scene.sky.SkyCache;
import se.llbit.chunky.resources.Texture;
import se.llbit.log.Log;
import se.llbit.math.Ray;

import java.lang.reflect.Field;
import java.util.stream.IntStream;

/**
 * The sky, baked into two equirectangular RGBA half-float textures (width = 2 * height):
 * <ul>
 *   <li>{@link #skyTexture}: the sky as seen through reflections and diffuse bounces
 *   ({@code Sky.getSkyColor}, which applies the sky exposure and sky light modifier).</li>
 *   <li>{@link #skyApparentTexture}: the sky as seen directly by the camera
 *   ({@code Sky.getApparentSkyColor}, which applies the apparent sky light modifier).</li>
 * </ul>
 * Neither texture includes the sun disc.
 */
public class ClSky implements AutoCloseable {
    /**
     * Smallest height of the textures. The sky changes quickly at the horizon, so it has to be finer than the sky cache
     * of Chunky (128 by default, simulated skies are interpolated from that): with 128 rows, the horizon of a Nishita
     * sky had a visible band where the color was wrong.
     */
    private static final int MIN_SKY_HEIGHT = 1024;
    /**
     * The resolution of an image sky follows the resolution of its images, up to this height (the baked texture is
     * twice as wide, with 8 bytes per pixel, and there are two of them).
     */
    private static final int MAX_IMAGE_SKY_HEIGHT = 2048;

    public final ClMemory skyTexture;
    public final ClMemory skyApparentTexture;
    private final ClContext context;

    public ClSky(Scene scene, ClContext context) {
        this.context = context;
        Sky sky = scene.sky();

        int height = Math.max(getTextureResolution(scene), MIN_SKY_HEIGHT);
        switch (sky.getSkyMode()) {
            case SKYMAP_EQUIRECTANGULAR:
            case SKYMAP_ANGULAR:
            case SKYBOX:
                height = Math.max(height, imageSkyHeight(sky));
                break;
            default:
                break;
        }
        int width = height * 2;

        this.skyTexture = bake(sky, width, height, false);
        this.skyApparentTexture = bake(sky, width, height, true);
    }

    private ClMemory bake(Sky sky, int width, int height, boolean apparent) {
        short[] texture = new short[width * height * 4];

        IntStream.range(0, height).parallel().forEach(j -> {
            Ray ray = new Ray();
            double phi = ((j + 0.5) / height) * FastMath.PI - FastMath.PI / 2;
            double r = FastMath.cos(phi);
            double y = FastMath.sin(phi);
            for (int i = 0; i < width; i++) {
                double theta = ((i + 0.5) / width) * 2 * FastMath.PI;
                ray.d.set(FastMath.cos(theta) * r, y, FastMath.sin(theta) * r);

                if (apparent) {
                    sky.getApparentSkyColor(ray, false);
                } else {
                    sky.getSkyColor(ray, false);
                }

                int offset = 4 * (j * width + i);
                texture[offset] = toHalf((float) ray.color.x);
                texture[offset + 1] = toHalf((float) ray.color.y);
                texture[offset + 2] = toHalf((float) ray.color.z);
                texture[offset + 3] = toHalf(1f);
            }
        });

        cl_image_format fmt = new cl_image_format();
        fmt.image_channel_data_type = CL_HALF_FLOAT;
        fmt.image_channel_order = CL_RGBA;

        cl_image_desc desc = new cl_image_desc();
        desc.image_type = CL_MEM_OBJECT_IMAGE2D;
        desc.image_width = width;
        desc.image_height = height;

        return new ClMemory(clCreateImage(context.context, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                fmt, desc, Pointer.to(texture), null));
    }

    /**
     * Convert a float to IEEE 754 half precision (round to nearest even, saturating to the largest
     * finite half). {@code Float.floatToFloat16} is not available before Java 20.
     */
    static short toHalf(float value) {
        int bits = Float.floatToRawIntBits(value);
        int sign = (bits >>> 16) & 0x8000;
        int abs = bits & 0x7FFFFFFF;

        if (abs >= 0x7F800000) {
            // Inf or NaN
            return (short) (sign | (abs > 0x7F800000 ? 0x7E00 : 0x7BFF));
        }
        if (abs >= 0x477FF000) {
            // Too large for half: saturate.
            return (short) (sign | 0x7BFF);
        }
        if (abs < 0x38800000) {
            // Subnormal half (or zero).
            if (abs < 0x33000000) return (short) sign;
            int exp = abs >>> 23;
            int mant = (abs & 0x007FFFFF) | 0x00800000;
            int shift = 126 - exp;
            int half = mant >>> shift;
            int rem = mant & ((1 << shift) - 1);
            int mid = 1 << (shift - 1);
            if (rem > mid || (rem == mid && (half & 1) != 0)) half++;
            return (short) (sign | half);
        }
        int half = ((abs - 0x38000000) >>> 13);
        int rem = abs & 0x1FFF;
        if (rem > 0x1000 || (rem == 0x1000 && (half & 1) != 0)) half++;
        return (short) (sign | half);
    }

    /**
     * The height of the texture that the sky of an image is baked into: the height of an equirectangular skymap, the
     * size of an angular skymap, or twice the size of the faces of a skybox. This keeps the details of the images
     * (a baked texture that is much coarser than them makes sharp edges stair-stepped).
     */
    private static int imageSkyHeight(Sky sky) {
        int size = 0;
        try {
            switch (sky.getSkyMode()) {
                case SKYMAP_EQUIRECTANGULAR:
                    size = skyTexture(sky, "skymap").getHeight();
                    break;
                case SKYMAP_ANGULAR: {
                    Texture t = skyTexture(sky, "skymap");
                    size = Math.max(t.getWidth(), t.getHeight());
                    break;
                }
                case SKYBOX: {
                    Field f = Sky.class.getDeclaredField("skybox");
                    f.setAccessible(true);
                    for (Texture face : (Texture[]) f.get(sky)) {
                        size = Math.max(size, 2 * Math.max(face.getWidth(), face.getHeight()));
                    }
                    break;
                }
                default:
                    break;
            }
        } catch (NoSuchFieldException | IllegalAccessException e) {
            Log.error(e);
        }
        return Math.min(size, MAX_IMAGE_SKY_HEIGHT);
    }

    private static Texture skyTexture(Sky sky, String field) throws NoSuchFieldException, IllegalAccessException {
        Field f = Sky.class.getDeclaredField(field);
        f.setAccessible(true);
        return (Texture) f.get(sky);
    }

    private static int getTextureResolution(Scene scene) {
        try {
            Sky sky = scene.sky();
            Field skyCacheField = sky.getClass().getDeclaredField("skyCache");
            skyCacheField.setAccessible(true);
            SkyCache skyCache = (SkyCache) skyCacheField.get(sky);

            return skyCache.getSkyResolution();
        } catch (NoSuchFieldException | IllegalAccessException e) {
            Log.error(e);
            throw new RuntimeException();
        }
    }

    @Override
    public void close() {
        skyTexture.close();
        skyApparentTexture.close();
    }
}
