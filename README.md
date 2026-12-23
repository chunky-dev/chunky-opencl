# OpenCL Plugin

This is a plugin for [Chunky](https://github.com/chunky-dev/chunky) which harnesses the power of the GPU with OpenCL 1.2+ to accelerate rendering.

#### The renderer aims to produce the same image as Chunky's CPU path tracer (see [Feature coverage](#feature-coverage)). It is still under development, so results may change between versions.

> ### This version (0.4.0) was built by Claude Code
> This is a fork of [chunky-dev/chunky-opencl](https://github.com/chunky-dev/chunky-opencl), which was written by
> [ThatRedox](https://github.com/ThatRedox) and contributors. It is not affiliated with or endorsed by the original
> project.
>
> Everything that differs from the original version 0.3.0 (the commits on the `parity-work` branch) was written by
> [Claude Code](https://claude.com/claude-code), Anthropic's AI coding agent (models: Claude Sonnet 5.5, and Claude
> Opus 5.6 for the changes after 0.4.0), at the request of [ads103](https://github.com/ads103). The goal was to bring
> the renderer to the level of the CPU renderer. Claude Code checked its work by rendering test scenes with both
> renderers and comparing the images (see [How it was tested](#how-it-was-tested)). Apart from that, the result has
> only had brief manual testing so far.
> Expect bugs.

## Parity target

Version 0.4.0 aims to match the CPU renderer of **Chunky master, commit
[`5acb6c2a`](https://github.com/chunky-dev/chunky/commit/5acb6c2ac915afd93582e4348f5667de0e2d256c)** (2026-11-21,
`git describe`: `2.4.1-495-g5acb6c2a`, built as `2.5.0-SNAPSHOT`). The plugin was built and tested against exactly that
build of Chunky. It uses Chunky's internal classes (scene loading, post-processing filters, the preview renderer), so
other versions of Chunky are untested and may fail to load the plugin or render differently. If the CPU renderer
changes, the plugin has to be compared with it again.

## Installation

### Note: This requires the `2.5.0` snapshots (see [Parity target](#parity-target)).
Download the jar of the [latest release](https://github.com/ads103/chunky-opencl-parity/releases) (it is marked as a
pre-release), or build the plugin yourself (see [Development](#development)). In the Chunky Launcher, expand
`Advanced Settings` and click on `Manage plugins`. In the `Plugin Manager` window click on `Add` and select the jar
(`chunky-opencl-0.4.0.jar` from the release, or `build/libs/chunky-opencl.jar` if you built it). Click on `Save` and
start Chunky as usual.

![image](https://user-images.githubusercontent.com/42661490/116319916-28ef2580-a76c-11eb-9f93-86d444a349fd.png)

Select `ChunkyCL` as your renderer for the scene in the `Advanced` tab.

![image](https://user-images.githubusercontent.com/42661490/122492084-fc040580-cf99-11eb-9b08-b166dc25db41.png)

### Linux: "Could not initialize native OpenCL library"
JOCL loads the OpenCL library by its unversioned name, `libOpenCL.so`. Some distributions only ship `libOpenCL.so.1`
unless the development package of the OpenCL ICD loader is installed (Fedora: `OpenCL-ICD-Loader-devel`, Debian and
Ubuntu: `ocl-icd-opencl-dev`). Without it, Chunky logs `Failed to load ChunkyCL. Could not load OpenCL native library`.
Either install that package, or create a symlink named `libOpenCL.so` that points at `libOpenCL.so.1` in a directory
and start Chunky with that directory in `LD_LIBRARY_PATH`.

## Performance

The original plugin (0.3.0) was measured at around 400 times the speed of the CPU renderer with a RTX 2070 on
2022-01-27. That figure has **not** been measured again for this version. This version does a lot more work per ray, and
the render kernel is much larger. On one AMD GPU (shared with a desktop, so the timings varied by up to 2x), a forest
scene rendered about 2 to 3.7 times slower than with 0.3.0. Scenes with water are faster, because 0.3.0 did not render
water. Reducing the cost of the kernel is open work.

Some settings have been added to improve render performance.
* Indoor scenes should disable sunlight under `Lighting`
* Draw depth may be adjusted under `Advanced`
* Draw entities may be unchecked under `Advanced`
* OpenCL Device selector under `Advanced`

## Feature coverage

The plugin was compared with the CPU renderer of Chunky master (see [Parity target](#parity-target)) scene by scene, by
rendering both with the same settings and comparing the mean linear brightness (the ratio is 1.00 within about 1% for
everything listed here, except where it says otherwise). See [How it was tested](#how-it-was-tested) for what that does
and does not show.

* Blocks: full blocks, all model types (quads, AABBs, triangles), animated quad textures (fire), partial lava,
  entities and actors (BVH), biome tints (grass, foliage, dry foliage, water)
* Water: water blocks with all water shaders (still, simplex, tiled normal map), water opacity, visibility and custom
  colour, the water plane ("water world", clipped or not), rays and cameras under water
* Glass, stained glass and ice (translucency, `fancierTranslucency`, `transmissivityCap`)
* Fog (uniform, layered, sky fog, fast fog) and clouds
* Skies: simulated (Preetham, Nishita), gradient, solid, equirectangular, angular and skybox images, rotation, mirror
  and exposure, sky light
* Sun: all sampling strategies (off, non-luminous, high quality, importance), the sun texture and `transparentSky`
* Cameras: pinhole, parallel, fisheye, panoramic, stereographic, ODS, slot, all with depth of field, shift and aperture
  shapes
* Post-processing: gamma, tone mapping 1 and 2, ACES, UE4 and Hable (with their presets), exposure, crop
* Emitters (`emitterIntensity`, material emittance), subsurface scattering (ported from the CPU code, not tested because
  no stock material enables it)
* The preview renders the same picture as the CPU preview: flat sun shading, the chunk map below the world, the
  highlight of the targeted block and the crosshair

### Known differences from the CPU renderer

* `Branch count` is ignored. The CPU renderer reuses the first camera ray several times, which only changes the noise.
* The emitter sampling strategy is ignored and emitters are always sampled by the path (the CPU's `None`). The CPU's
  emitter sampling is not an unbiased estimator (it is dimmer than `None`, by roughly the number of emitters nearby),
  so matching it would make images wrong.
* Importance sampling of the sun uses the plain sun sampling. The expected brightness is the same, only the noise
  differs.
* With `transmissivityCap` above 1, the CPU renderer normalises the energy of the transmitted light. The plugin does not,
  which is a difference of at most 1% in the test scenes.
* Animated textures other than quad models (for example water or lava textures) show their first frame, as in the CPU
  renderer.
* The CPU renderer colours the water plane with a texel of the water texture that depends on an uninitialised
  texture coordinate. The plugin uses the average texel colour.
* BVHs deeper than 64 levels (very large numbers of entities) are traversed incompletely, and a warning is logged.

## How it was tested

Everything was tested on a single machine: Linux (Fedora 44), one AMD GPU (`gfx1100`) with the ROCm OpenCL 2.0 driver,
and Java 17.

* About 40 test scenes (water, glass, fog, clouds, skies, cameras, tone mapping, fire, lava, entities, very large
  coordinates, ...) were rendered with the CPU renderer and with this plugin, using the same scene settings, and the
  mean linear brightness of the two images was compared. The ratio (plugin / CPU) is within 0.99 to 1.01 for all of them
  except for the cases listed under [Known differences](#known-differences-from-the-cpu-renderer). The images were also
  looked at by eye.
* The preview was compared the same way on 10 scenes.

A matching mean brightness shows that light is not lost or added on average. It does not show that every pixel is the
same, and the noise of the two renderers differs.

Not tested: GPUs other than the one above (NVIDIA, Intel, other AMD generations), Windows, macOS, more than one device,
and subsurface scattering (no stock material enables it). The kernels did not compile on the PoCL CPU OpenCL
implementation in these tests, which was already the case before the changes. The test scenes and scripts are not part
of this repository.

## Compatibility

* Not compatible with the Denoising Plugin.
* Works with [Mod Blocks](https://github.com/ads103/chunky-mod-blocks), which renders the blocks of Minecraft mods. This needs
  a build from after release 0.4.0 (see below).

## Changes since 0.4.0

These are on the `parity-work` branch and not in the 0.4.0 release jar.

* The parts of a quad model that are outside of the block's cell are no longer drawn, like in Chunky's CPU renderer
  (`QuadModel`). This mostly matters for blocks of mods, whose models often reach a little into the next cell.

---

## Development
This project is setup to work with IntelliJ and CLion. The base directory is intended to be opened in IntelliJ and the `src/main/opencl` directory in CLion.

To build, use JDK 17 and run `./gradlew build`. The jar is `build/libs/chunky-opencl.jar`. `build.gradle` takes Chunky
from the local Maven repository (`mavenLocal()`, `se.llbit:chunky-core:2.5.0-SNAPSHOT`), so Chunky has to be built from
the commit named under [Parity target](#parity-target) and published there first (the `publishToMavenLocal` task of the
Chunky checkout). Chunky's own Gradle 8.0.2 does not run on newer JDKs (JDK 25 fails), so use JDK 17 for that as well.

For hot reloading, add `-DchunkyClHotReload="<src/main/opencl directory>"` as a JVM option.

## Copyright & License
ChunkyCL is Copyright (c) 2021 - 2024, [ThatRedox](https://github.com/ThatRedox) and contributors.

Permission to modify and redistribute is granted under the terms of the GPLv3 license. See the file `LICENSE` for the full license.

ChunkyCL uses the following 3rd party libraries:
* [Chunky](https://github.com/chunky-dev/chunky/)
* [JOCL](http://www.jocl.org/)
* [OpenCL header from the LLVM Project](https://llvm.org)
