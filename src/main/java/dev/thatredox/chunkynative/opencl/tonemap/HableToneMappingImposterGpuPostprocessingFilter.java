package dev.thatredox.chunkynative.opencl.tonemap;

import org.jocl.Pointer;
import org.jocl.Sizeof;
import org.jocl.cl_kernel;
import se.llbit.chunky.renderer.postprocessing.HableToneMappingFilter;
import se.llbit.chunky.renderer.postprocessing.PostProcessingFilter;
import se.llbit.chunky.resources.BitmapImage;
import se.llbit.util.Configurable;
import se.llbit.util.TaskTracker;

import static org.jocl.CL.clSetKernelArg;

/**
 * Chunky's Hable tone mapping on the GPU. It extends the CPU filter so that its configuration (which is stored in the
 * scene) keeps working, and uses the parameters of the CPU filter when it runs.
 */
public class HableToneMappingImposterGpuPostprocessingFilter extends HableToneMappingFilter implements PostProcessingFilter, Configurable {
    private class Inner extends SimpleGpuPostProcessingFilter {
        public Inner(String name, String description, String id) {
            super(name, description, id, "hable_filter");
        }

        @Override
        protected void addArguments(cl_kernel kernel) {
            HableToneMappingImposterGpuPostprocessingFilter f = HableToneMappingImposterGpuPostprocessingFilter.this;
            float a = f.getShoulderStrength();
            float b = f.getLinearStrength();
            float c = f.getLinearAngle();
            float d = f.getToeStrength();
            float e = f.getToeNumerator();
            float g = f.getToeDenominator();
            float w = f.getLinearWhitePointValue();
            // The same as HableToneMappingFilter.recalculateWhiteScale.
            float whiteScale = 1.0f / (((w * (a * w + c * b) + d * e) / (w * (a * w + b) + d * g)) - e / g);

            int arg = 5;
            setFloat(kernel, arg++, a);
            setFloat(kernel, arg++, b);
            setFloat(kernel, arg++, c);
            setFloat(kernel, arg++, d);
            setFloat(kernel, arg++, e);
            setFloat(kernel, arg++, g);
            setFloat(kernel, arg, whiteScale);
        }

        private void setFloat(cl_kernel kernel, int arg, float value) {
            clSetKernelArg(kernel, arg, Sizeof.cl_float, Pointer.to(new float[] { value }));
        }
    }

    private final Inner inner;

    public HableToneMappingImposterGpuPostprocessingFilter(HableToneMappingFilter imposter) {
        this.inner = new Inner(imposter.getName(), imposter.getDescription(), imposter.getId());
        this.setShoulderStrength(imposter.getShoulderStrength());
        this.setLinearStrength(imposter.getLinearStrength());
        this.setLinearAngle(imposter.getLinearAngle());
        this.setToeStrength(imposter.getToeStrength());
        this.setToeNumerator(imposter.getToeNumerator());
        this.setToeDenominator(imposter.getToeDenominator());
        this.setLinearWhitePointValue(imposter.getLinearWhitePointValue());
    }

    @Override
    public void processFrame(int width, int height, double[] input, BitmapImage output, double exposure, TaskTracker.Task task) {
        inner.processFrame(width, height, input, output, exposure, task);
    }

    @Override
    public String getName() {
        return inner.getName();
    }

    @Override
    public String getDescription() {
        return inner.getDescription();
    }

    @Override
    public String getId() {
        return inner.getId();
    }
}
