package dev.thatredox.chunkynative.opencl.renderer;

import dev.thatredox.chunkynative.common.export.primitives.PackedSettings;
import dev.thatredox.chunkynative.opencl.context.ContextManager;
import dev.thatredox.chunkynative.opencl.renderer.ClSceneLoader;
import dev.thatredox.chunkynative.opencl.renderer.scene.*;
import dev.thatredox.chunkynative.opencl.util.ClIntBuffer;
import dev.thatredox.chunkynative.opencl.util.ClMemory;
import org.jocl.*;
import se.llbit.chunky.renderer.DefaultRenderManager;
import se.llbit.chunky.renderer.Renderer;
import se.llbit.chunky.renderer.ResetReason;
import se.llbit.chunky.renderer.scene.Scene;
import se.llbit.log.Log;
import se.llbit.math.Ray;

import java.lang.reflect.Field;
import java.util.function.BooleanSupplier;

import static org.jocl.CL.*;

public class OpenClPreviewRenderer implements Renderer {
    private BooleanSupplier postRender = () -> true;

    @Override
    public String getId() {
        return "ChunkyClPreviewRenderer";
    }

    @Override
    public String getName() {
        return "Chunky CL Preview Renderer";
    }

    @Override
    public String getDescription() {
        return "A work in progress OpenCL renderer.";
    }

    @Override
    public void setPostRender(BooleanSupplier callback) {
        postRender = callback;
    }

    @Override
    public void render(DefaultRenderManager manager) throws InterruptedException {
        ContextManager context = ContextManager.get();
        ClSceneLoader sceneLoader = context.sceneLoader;

        cl_event[] renderEvent = new cl_event[1];
        Scene scene = manager.bufferedScene;
        int[] imageData = scene.getBackBuffer().data;

        // Ensure the scene is loaded
        if (!sceneLoader.ensureLoad(manager.bufferedScene)) {
            return;
        }

        // Load the kernel
        cl_kernel kernel = clCreateKernel(context.renderer.preview, "preview", null);

        ClCamera camera = new ClCamera(scene, context.context);
        ClMemory buffer = new ClMemory(clCreateBuffer(context.context.context, CL_MEM_WRITE_ONLY,
                (long) Sizeof.cl_int * imageData.length, null, null));
        ClIntBuffer clCanvasConfig = new ClIntBuffer(new int[] {
                scene.canvasConfig.getWidth(), scene.canvasConfig.getHeight(),
                scene.canvasConfig.getCropWidth(), scene.canvasConfig.getCropHeight(),
                scene.canvasConfig.getCropX(), scene.canvasConfig.getCropY()
        }, context.context);

        ClIntBuffer clSettings = new ClIntBuffer(new PackedSettings(scene, sceneLoader.getWaterBlock()), context.context);
        ClIntBuffer clPreviewData = new ClIntBuffer(previewData(scene), context.context);

        try (ClCamera ignored1 = camera;
             ClMemory ignored2 = buffer;
             ClIntBuffer ignored3 = clCanvasConfig;
             ClIntBuffer ignored4 = clSettings;
             ClIntBuffer ignored5 = clPreviewData) {

            // Generate the camera rays
            camera.generate(null, false);

            renderEvent[0] = new cl_event();

            int argIndex = SceneKernelArgs.set(kernel, sceneLoader, camera, clSettings);
            clSetKernelArg(kernel, argIndex++, Sizeof.cl_mem, Pointer.to(clCanvasConfig.get()));
            clSetKernelArg(kernel, argIndex++, Sizeof.cl_mem, Pointer.to(clPreviewData.get()));
            clSetKernelArg(kernel, argIndex++, Sizeof.cl_mem, Pointer.to(buffer.get()));
            clEnqueueNDRangeKernel(context.context.queue, kernel, 1, null,
                    new long[]{imageData.length}, null, 0, null,
                    renderEvent[0]);

            clEnqueueReadBuffer(context.context.queue, buffer.get(), CL_TRUE, 0,
                    (long) Sizeof.cl_int * imageData.length, Pointer.to(imageData),
                    1, renderEvent, null);

            manager.redrawScreen();
            postRender.getAsBoolean();
        }

        clReleaseKernel(kernel);
        clReleaseEvent(renderEvent[0]);
    }

    private static final int PREVIEW_SUBMERGED = 1;
    private static final int PREVIEW_HAVE_TARGET = 2;

    /**
     * The data that the preview needs in addition to the scene (see the preview kernel):
     * 0: The height of the bottom of the world, where the chunk pattern is drawn (float)
     * 1: Flags: 1 if the pattern is drawn as if it is under water, 2 if the camera targets a block
     * 2, 3, 4: The position of the block that the camera targets, which is highlighted.
     */
    private static int[] previewData(Scene scene) {
        int flags = 0;
        if (scene.isWaterPlaneEnabled()) {
            flags |= PREVIEW_SUBMERGED;
        }
        Ray target = new Ray();
        int tx = 0, ty = 0, tz = 0;
        if (scene.traceTarget(target)) {
            flags |= PREVIEW_HAVE_TARGET;
            tx = (int) Math.floor(target.o.x + target.d.x * Ray.OFFSET);
            ty = (int) Math.floor(target.o.y + target.d.y * Ray.OFFSET);
            tz = (int) Math.floor(target.o.z + target.d.z * Ray.OFFSET);
        }
        float floor = (float) (yMin(scene) - scene.getOrigin().y);
        return new int[] {Float.floatToIntBits(floor), flags, tx, ty, tz};
    }

    /** The lowest block of the loaded world (Scene.yMin, which has no getter). */
    private static int yMin(Scene scene) {
        try {
            Field field = Scene.class.getDeclaredField("yMin");
            field.setAccessible(true);
            return field.getInt(scene);
        } catch (NoSuchFieldException | IllegalAccessException e) {
            Log.error(e);
            return 0;
        }
    }

    @Override
    public boolean autoPostProcess() {
        return false;
    }

    @Override
    public void sceneReset(DefaultRenderManager manager, ResetReason reason, int resetCount) {
        ContextManager.get().sceneLoader.load(resetCount, reason, manager.bufferedScene);
    }
}

