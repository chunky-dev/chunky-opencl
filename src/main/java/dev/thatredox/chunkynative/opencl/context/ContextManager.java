package dev.thatredox.chunkynative.opencl.context;

import dev.thatredox.chunkynative.opencl.renderer.ClSceneLoader;
import dev.thatredox.chunkynative.opencl.renderer.KernelFeatures;
import org.jocl.CLException;
import org.jocl.cl_program;
import se.llbit.log.Log;

import java.util.HashMap;
import java.util.Map;

public class ContextManager {
    public final Device device;
    public final ClContext context;
    public final Tonemap tonemap;
    public final Renderer renderer;

    public final ClSceneLoader sceneLoader;

    private static volatile ContextManager instance = new ContextManager(Device.getPreferredDevice());

    private ContextManager(Device device) {
        this.device = device;
        this.context = new ClContext(device);
        this.tonemap = new Tonemap(context);
        this.renderer = new Renderer(context);
        this.sceneLoader = new ClSceneLoader(context);
    }

    public static ContextManager get() {
        return instance;
    }

    public static synchronized void setDevice(Device device) {
        try {
            instance = new ContextManager(device);
        } catch (CLException e) {
            Log.error("Failed to set device", e);
        }
    }

    public static synchronized void reload() {
        setDevice(instance.device);
    }

    public static class Tonemap {
        public final cl_program simpleFilter;

        private Tonemap(ClContext context) {
            this.simpleFilter = KernelLoader.loadProgram(context, "tonemap", "post_processing_filter.c", "");
        }
    }

    public static class Renderer {
        private final ClContext context;
        private final Map<Integer, cl_program> pathTracers = new HashMap<>();
        /** The preview only draws one sample, so there is no need for a program that is made for the scene. */
        public final cl_program preview;

        private Renderer(ClContext context) {
            this.context = context;
            this.preview = load("preview.c", KernelFeatures.PREVIEW);
        }

        /**
         * The path tracer for scenes that only need the given features. It is compiled when it is used for the first time,
         * which can take a few seconds.
         *
         * @param features See {@link KernelFeatures}
         */
        public synchronized cl_program pathTracer(int features) {
            return pathTracers.computeIfAbsent(features, f -> load("rayTracer.c", f));
        }

        private cl_program load(String kernelName, int features) {
            return KernelLoader.loadProgram(context, "kernel", kernelName, "-DFEATURES=" + features);
        }
    }

}
