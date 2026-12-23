# OpenCL Plugin

This is a plugin for [Chunky](https://github.com/chunky-dev/chunky) which harnesses the power of the GPU with OpenCL 1.2+ to accelerate rendering.

#### The renderer aims to produce the same image as Chunky's CPU path tracer (see [Feature coverage](#feature-coverage)). It is still under development, so results may change between versions.

> ### This version (0.5.0) was built by Claude Code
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

This version aims to match the CPU renderer of **Chunky master, commit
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
(`chunky-opencl-0.5.0.jar` from the release, or `build/libs/chunky-opencl.jar` if you built it). Click on `Save` and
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

Million samples per second (one sample is one path for one pixel), at 640 x 360 on one AMD GPU (`gfx1100`), and with Chunky's own
renderer on an 8-core CPU (Ryzen 7 7800X3D, 16 threads):

| Scene | CPU (Chunky) | 0.3.0 (original) | 0.4.1 | 0.5.0 |
|---|---:|---:|---:|---:|
| Forest | 2.0 | 95 | 4.6 | 104 |
| Lake | 1.9 | 180 | 17 | 128 |
| Leaves, close up | 5.2 | 219 | 55 | 424 |
| Stained glass | 6.3 | 390 | 78 | 1083 |
| Armor stands over water | 1.7 | 442 | 28 | 256 |

Each number for the GPU is the best of two runs of 2 to 10 seconds, the CPU was measured once with 100 samples per pixel. The GPU was
shared with a desktop, which changed the numbers by up to 15% between days. Version 0.5.0 is slower than 0.3.0 where there is water,
because 0.3.0 has no waves, no refraction and no absorption of light in water.

**Correction:** the READMEs of 0.4.0 and 0.4.1 said that these versions are about 2 to 3.7 times slower than 0.3.0, and faster in
scenes with water. That was wrong, they are 4 to 21 times slower in the scenes above. The old numbers came from the "Average
samples per second" that Chunky prints after a render. It assumes one sample per pixel in every update, but the plugin does
many. The numbers above are the samples divided by the render time that Chunky saves with the scene.

Since 0.5.0, the program for the GPU is compiled for what is in the scene (see [Changes](#changes)). The first render of a scene with
a new combination of features therefore starts a moment later: about a second on the test machine.

Some settings have been added to improve render performance.
* Indoor scenes should disable sunlight under `Lighting`
* Draw depth may be adjusted under `Advanced`
* Draw entities may be unchecked under `Advanced`
* OpenCL Device selector under `Advanced`

## Feature coverage

The plugin was compared with the CPU renderer of Chunky master (see [Parity target](#parity-target)) by rendering the
same scenes with both and comparing the images area by area. See [How it was tested](#how-it-was-tested).

* Blocks: full blocks, all model types (quads, AABBs, triangles), animated quad textures (fire), partial lava,
  entities and actors (BVH), biome tints (grass, foliage, dry foliage, water)
* Blocks that Chunky draws with code of their own: slime and honey blocks, cauldrons with water, lava or powder snow, glass
  panes, the glow of redstone torches, repeaters and comparators, light blocks
* Colors of dyed sheep, beacon beams and lily pads, and the setting "Hide unknown blocks"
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
* The GPU calculates with 32 bit numbers, Chunky with 64 bit. Where a mob has two layers that are only a millionth of a block
  apart (a sheared sheep, for example), the plugin can show the wrong one of them.

## How it was tested

Everything was tested on a single machine: Linux (Fedora 44), one AMD GPU (`gfx1100`) with the ROCm OpenCL 2.0 driver,
and Java 17.

The images of both renderers were compared area by area: the mean difference of the color in tiles of 24 x 24 pixels, on a scale
from 0 to 1. A difference of 0.02 is hard to see. Tests before 0.5.0 only compared the mean brightness of whole images, which is
how the bugs listed under 0.5.0 went unnoticed.

* **All blocks of Minecraft 26.3**, one by one: 3,051 block states of 1,280 blocks, from above and from below. No block differs
  by more than 0.02 (the median is 0.0045, which includes the noise of the renderers). With 0.4.1 it was 104 blocks, seen from
  above only.
* 60 kinds of light sources, each in a dark room of its own, and 30 blocks that Chunky draws with data from the world (signs,
  banners, heads, campfires, beds, ...) by day and by night, and blocks in water, seen from above and from below: no tile is over 0.02.
* 39 scenes (water, glass, fog, clouds, skies, cameras, tone mapping, fire, lava, entities, very large coordinates, ...): no tile is
  over 0.02. Six of them needed 400 samples per pixel from the CPU renderer for that (instead of 24 to 64), because its noise was
  larger than the limit.
* 514 blocks of 88 mods with the [Mod Blocks](https://github.com/ads103/chunky-mod-blocks) plugin.
* The user interface of Chunky, driven by a program: fog, clouds, the water plane, the size of the picture and a material were
  changed during a render, and 60 changes were made in quick succession. The pictures matched the CPU renderer after every step.
* The preview was compared by its mean brightness on 10 scenes.

The program for the GPU also runs on PoCL, an OpenCL implementation for CPUs with a different compiler. With the same random numbers
it makes the same images there as on the GPU (14 scenes, the largest difference of a tile is 0.0013). In Chunky, PoCL crashed Java
on the test machine, unless Java was started with its own `libjsig.so` in `LD_PRELOAD`. It was only used for
tests.

Not tested: other GPUs than the one above (NVIDIA, Intel, other AMD generations), Windows, macOS, more than one device,
and subsurface scattering (no stock material enables it). The test scenes and scripts are not part of this repository.

## Compatibility

* Not compatible with the Denoising Plugin.
* Works with [Mod Blocks](https://github.com/ads103/chunky-mod-blocks), which renders the blocks of Minecraft mods. Use release
  0.5.0 or newer: 0.4.1 works as well, but it has the bugs below.

## Changes

### 0.5.0

**Speed:** 7 to 23 times faster than 0.4.1 in the scenes under [Performance](#performance). The images are the same.

* The program for the GPU is compiled without the parts that a scene does not use, for example water, entities, fog or clouds. Code
  that never runs still makes a GPU slower, because it has to keep registers free for it.
* The blocks and the water are in one tree instead of two octrees, so a ray goes through the world once. The tree has at most
  three levels, and needs about as much memory as the octrees did or less.
* There is a single loop for all rays: those towards the camera's view, those towards the sun, and those of the next sample. Before,
  the GPU often waited for a few slow pixels.
* Fog with a density of 0 is switched off. Chunky turns it on in scenes of older versions, where it cost a lot of time without a
  visible effect.
* The scene is only copied to the GPU once after a change, not twice. *

**Other devices:** the plugin did not start if the OpenCL compiler had any warning. That is the case for GPUs that can not calculate with
64 bit numbers, like many of Intel's. * This was found by checking the source code for such devices, it was not tested on one.
If no device was selected, the first one was used, even if that is a CPU. * Now it is the first GPU.

**Bugs** that made blocks look different than in Chunky's CPU renderer. The ones marked with * (also above) are in the original
version 0.3.0 too.

* Rays that hit a see-through block from the inside (leaves, stained glass blocks of mods, water, ...) got stuck there and
  gave up. The area behind such blocks was black or too dark, and it cost a lot of time. This bug came with 0.4.0.
* The texture was mirrored on the west, south and bottom side of all full blocks. *
* Slime blocks, honey blocks and all cauldrons were drawn as plain cubes. *
* Glass panes did not refract light in the clear part of the glass. *
* Redstone torches, repeaters and comparators had no glow. *
* The glowing parts of open eyeblossoms and firefly bushes did not emit light. *
* Lily pads were gray, dyed sheep were white and beacon beams had no color. *
* End gateways showed the pattern for a missing texture. *
* "Hide unknown blocks" had no effect. *
* Light blocks were too bright.
* The bottom of water was a mirror when seen from below, and too dark if the water has waves.
* Clouds near the horizon were too bright or too dark. Earlier tests did not notice this because their resource pack had no clouds.
* The sides of blocks in water (waterlogged slabs, stairs, ...) were a random mix of water and block.
* There was a band with a wrong color at the horizon of simulated skies.

The plugin can be built without a local copy of Chunky now (see [Development](#development)).

### 0.4.1

* The parts of a quad model that are outside of the block's cell are no longer drawn, like in Chunky's CPU renderer
  (`QuadModel`). This mostly matters for blocks of mods, whose models often reach a little into the next cell.

---

## Development
This project is setup to work with IntelliJ and CLion. The base directory is intended to be opened in IntelliJ and the `src/main/opencl` directory in CLion.

To build, use JDK 17 and run `./gradlew build`. The jar is `build/libs/chunky-opencl.jar`. Gradle downloads the build of Chunky
that is named under [Parity target](#parity-target) from the Maven repository of the Chunky team
(`se.llbit:chunky-core:2.5.0-SNAPSHOT.495.g5acb6c2` from `repo.lemaik.de`).

For hot reloading, add `-DchunkyClHotReload="<src/main/opencl directory>"` as a JVM option.

## Copyright & License
ChunkyCL is Copyright (c) 2021 - 2024, [ThatRedox](https://github.com/ThatRedox) and contributors.

Permission to modify and redistribute is granted under the terms of the GPLv3 license. See the file `LICENSE` for the full license.

ChunkyCL uses the following 3rd party libraries:
* [Chunky](https://github.com/chunky-dev/chunky/)
* [JOCL](http://www.jocl.org/)
* [OpenCL header from the LLVM Project](https://llvm.org)
