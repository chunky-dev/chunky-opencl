package dev.thatredox.chunkynative.opencl.renderer;

import static org.jocl.CL.*;

import dev.thatredox.chunkynative.common.export.primitives.PackedSettings;
import dev.thatredox.chunkynative.opencl.context.ContextManager;
import dev.thatredox.chunkynative.opencl.renderer.ClSceneLoader;
import dev.thatredox.chunkynative.opencl.renderer.scene.*;
import dev.thatredox.chunkynative.opencl.util.ClIntBuffer;
import dev.thatredox.chunkynative.opencl.util.ClMemory;
import org.jocl.*;

import se.llbit.chunky.main.Chunky;
import se.llbit.chunky.renderer.*;
import se.llbit.chunky.renderer.scene.Scene;
import se.llbit.util.Mutable;
import se.llbit.util.TaskTracker;

import java.util.Arrays;
import java.util.Random;
import java.util.concurrent.ForkJoinTask;
import java.util.concurrent.locks.ReentrantLock;
import java.util.function.BooleanSupplier;

public class OpenClPathTracingRenderer implements Renderer {
    private static final boolean DEBUG = Boolean.getBoolean("chunkycl.debug");

    // The number of samples per kernel call is adjusted to the speed: a GPU works better if it has more to do, but it can not
    // draw the desktop in the meantime.
    private static final int MAX_SAMPLES_PER_CALL = 64;
    private static final long SHORT_CALL_NANOS = 15_000_000;
    private static final long LONG_CALL_NANOS = 50_000_000;

    private BooleanSupplier postRender = () -> true;

    @Override
    public String getId() {
        return "ChunkyClRenderer";
    }

    @Override
    public String getName() {
        return "ChunkyClRenderer";
    }

    @Override
    public String getDescription() {
        return "ChunkyClRenderer";
    }

    @Override
    public void setPostRender(BooleanSupplier callback) {
        postRender = callback;
    }

    @Override
    public void render(DefaultRenderManager manager) throws InterruptedException {
        ContextManager context = ContextManager.get();
        ClSceneLoader sceneLoader = context.sceneLoader;

        ReentrantLock renderLock = new ReentrantLock();
        cl_event[] renderEvent = new cl_event[1];
        Scene scene = manager.bufferedScene;

        double[] sampleBuffer = scene.getSampleBuffer();
        float[] passBuffer = new float[sampleBuffer.length];

        // Ensure the scene is loaded
        if (!sceneLoader.ensureLoad(manager.bufferedScene)) {
            return;
        }
        PackedSettings packedSettings = new PackedSettings(scene, sceneLoader.getWaterBlock());

        // Load the kernel
        int features = KernelFeatures.of(sceneLoader, packedSettings);
        cl_kernel kernel = clCreateKernel(context.renderer.pathTracer(features), "render", null);

        // Generate the camera
        ClCamera camera = new ClCamera(scene, context.context);
        ClMemory buffer = new ClMemory(clCreateBuffer(context.context.context, CL_MEM_READ_WRITE | CL_MEM_COPY_HOST_PTR,
                (long) Sizeof.cl_float * passBuffer.length, Pointer.to(passBuffer), null));
        ClMemory randomSeed = new ClMemory(
                clCreateBuffer(context.context.context, CL_MEM_READ_ONLY, Sizeof.cl_int, null, null));
        ClMemory bufferSpp = new ClMemory(
                clCreateBuffer(context.context.context, CL_MEM_READ_ONLY, 2 * Sizeof.cl_int, null, null));
        ClIntBuffer clCanvasConfig = new ClIntBuffer(new int[] {
                scene.canvasConfig.getWidth(), scene.canvasConfig.getHeight(),
                scene.canvasConfig.getCropWidth(), scene.canvasConfig.getCropHeight(),
                scene.canvasConfig.getCropX(), scene.canvasConfig.getCropY()
        }, context.context);
        if (DEBUG) {
            System.err.println("[ChunkyCL] features=" + features + " settings=" + packedSettings.pack() + " target=" + scene.getTargetSpp()
                    + " spp=" + scene.spp + " size=" + scene.canvasConfig.getWidth() + "x" + scene.canvasConfig.getHeight());
        }
        ClIntBuffer clSettings = new ClIntBuffer(packedSettings, context.context);

        try (ClCamera ignored1 = camera;
             ClMemory ignored2 = buffer;
             ClMemory ignored3 = randomSeed;
             ClMemory ignored4 = bufferSpp;
             ClIntBuffer ignored5 = clCanvasConfig;
             ClIntBuffer ignored6 = clSettings) {

            // Generate initial camera rays
            camera.generate(renderLock, true);

            // Number of samples accumulated on the GPU but not yet merged into the scene's sample buffer.
            int bufferSppReal = 0;
            // The number of samples that the next kernel call should add. All of them would have the same camera rays if
            // those are generated here.
            int samplesPerCall = 1;
            // Number of samples that have been (or are being) merged into the sample buffer.
            int logicalSpp = scene.spp;
            final int[] sceneSpp = {scene.spp};
            long lastMerge = 0;

            // Seed from the clock so resuming a render does not replay the same random sequence.
            Random rand = new Random(System.nanoTime());

            ForkJoinTask<?> cameraGenTask = Chunky.getCommonThreads().submit(() -> 0);
            ForkJoinTask<?> bufferMergeTask = Chunky.getCommonThreads().submit(() -> 0);

            // This is the main rendering loop. This deals with dispatching rendering tasks. The majority of time is spent
            // waiting for the OpenCL renderer to complete.
            while (logicalSpp < scene.getTargetSpp()) {
                // Do not go past the end of the render, or past a point where it is saved.
                int samples = 1;
                while (samples < samplesPerCall && !isMergeRequired(manager, scene, logicalSpp + bufferSppReal + samples)) {
                    samples++;
                }

                long callStart = System.nanoTime();
                renderLock.lock();
                renderEvent[0] = new cl_event();

                clEnqueueWriteBuffer(context.context.queue, randomSeed.get(), CL_TRUE, 0, Sizeof.cl_int,
                        Pointer.to(new int[]{rand.nextInt()}), 0, null, null);
                clEnqueueWriteBuffer(context.context.queue, bufferSpp.get(), CL_TRUE, 0, 2 * Sizeof.cl_int,
                        Pointer.to(new int[]{bufferSppReal, samples}), 0, null, null);

                int argIndex = SceneKernelArgs.set(kernel, sceneLoader, camera, clSettings);
                clSetKernelArg(kernel, argIndex++, Sizeof.cl_mem, Pointer.to(randomSeed.get()));
                clSetKernelArg(kernel, argIndex++, Sizeof.cl_mem, Pointer.to(bufferSpp.get()));
                clSetKernelArg(kernel, argIndex++, Sizeof.cl_mem, Pointer.to(clCanvasConfig.get()));
                clSetKernelArg(kernel, argIndex++, Sizeof.cl_mem, Pointer.to(buffer.get()));
                clEnqueueNDRangeKernel(context.context.queue, kernel, 1, null,
                        new long[]{passBuffer.length / 3}, null, 0, null,
                        renderEvent[0]);
                clWaitForEvents(1, renderEvent);
                renderLock.unlock();
                bufferSppReal += samples;
                long callTime = System.nanoTime() - callStart;
                if (callTime > LONG_CALL_NANOS) {
                    samplesPerCall = Math.max(samples / 2, 1);
                } else if (callTime < SHORT_CALL_NANOS && samples == samplesPerCall && !camera.needGenerate) {
                    samplesPerCall = Math.min(samples * 2, MAX_SAMPLES_PER_CALL);
                }

                if (camera.needGenerate && cameraGenTask.isDone()) {
                    cameraGenTask = Chunky.getCommonThreads().submit(() -> camera.generate(renderLock, true));
                }

                int nextSpp = logicalSpp + bufferSppReal;
                boolean mustMerge = isMergeRequired(manager, scene, nextSpp);
                if (!mustMerge) {
                    long now = System.currentTimeMillis();
                    boolean due = scene.shouldFinalizeBuffer()
                            ? bufferMergeTask.isDone()
                            : now - lastMerge > 100;
                    if (!due) continue;
                }

                // scene.spp only ever counts samples that are already in the sample buffer, so that the render
                // manager's callback (which saves snapshots/dumps and decides whether we are done) sees consistent data.
                bufferMergeTask.join();
                clEnqueueReadBuffer(context.context.queue, buffer.get(), CL_TRUE, 0,
                        (long) Sizeof.cl_float * passBuffer.length, Pointer.to(passBuffer),
                        0, null, null);
                if (DEBUG) {
                    int nan = 0, zero = 0;
                    double sum = 0;
                    for (float v : passBuffer) {
                        if (Float.isNaN(v) || Float.isInfinite(v)) nan++;
                        else { sum += v; if (v == 0) zero++; }
                    }
                    System.err.printf("[ChunkyCL] merge: passes=%d, values=%d, nan/inf=%d, zero=%d, mean=%.5f%n",
                            bufferSppReal, passBuffer.length, nan, zero, sum / Math.max(1, passBuffer.length - nan));
                }
                int sampSpp = sceneSpp[0];
                int passSpp = bufferSppReal;
                double sinv = 1.0 / (sampSpp + passSpp);
                bufferSppReal = 0;
                lastMerge = System.currentTimeMillis();
                boolean postProcess = mustMerge || scene.shouldFinalizeBuffer();

                bufferMergeTask = Chunky.getCommonThreads().submit(() -> {
                    Arrays.parallelSetAll(sampleBuffer, i -> (sampleBuffer[i] * sampSpp + passBuffer[i] * passSpp) * sinv);
                    sceneSpp[0] += passSpp;
                    scene.spp = sceneSpp[0];
                    if (postProcess) {
                        scene.postProcessFrame(TaskTracker.Task.NONE);
                        manager.redrawScreen();
                    }
                });
                logicalSpp += passSpp;
                if (mustMerge) bufferMergeTask.join();
                if (postRender.getAsBoolean()) break;
            }

            cameraGenTask.join();
            bufferMergeTask.join();
        }

        clReleaseKernel(kernel);
    }

    /** Is this number of samples per pixel the end of the render, or are they going to be saved? */
    private static boolean isMergeRequired(DefaultRenderManager manager, Scene scene, int spp) {
        SnapshotControl control = manager.getSnapshotControl();
        return spp >= scene.getTargetSpp() || control.saveSnapshot(scene, spp) || control.saveRenderDump(scene, spp);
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
