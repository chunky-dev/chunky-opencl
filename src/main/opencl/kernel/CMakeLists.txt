cmake_minimum_required(VERSION 3.23)
project(ChunkyCL)

set(CMAKE_C_STANDARD 99)

include_directories(include)

add_executable(kernel
        opencl.h
        include/biomes.h
        include/block.h
        include/bvh.h
        include/camera.h
        include/clouds.h
        include/constants.h
        include/features.h
        include/fog.h
        include/kernel.h
        include/material.h
        include/pathTracer.h
        include/preview.c
        include/primitives.h
        include/random.h
        include/rayTracer.c
        include/rt.h
        include/settings.h
        include/simplex.h
        include/sky.h
        include/textureAtlas.h
        include/utils.h
        include/water.h
        include/world.h
)
set_target_properties(kernel PROPERTIES LINKER_LANGUAGE C)
