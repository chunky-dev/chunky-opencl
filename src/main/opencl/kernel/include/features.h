#ifndef CHUNKYCLPLUGIN_FEATURES_H
#define CHUNKYCLPLUGIN_FEATURES_H

// The kernels are compiled for the features that a scene uses, see KernelFeatures.java. Leaving out the rest makes them several
// times faster, even though the code would not run: a GPU has to reserve registers for all of the code of a kernel, and the
// more a kernel needs, the fewer pixels it works on at the same time.
#ifndef FEATURES
#define FEATURES 0xFFFF
#endif

// The lowest 8 bits are the types of blocks in the world (1 << BLOCK_TYPE_*). Water is one of them.
#define HAS_BLOCK_TYPE(type) ((FEATURES & (1 << (type))) != 0)

#define FEATURE_ENTITIES (1 << 8)
#define FEATURE_FOG (1 << 9)
#define FEATURE_CLOUDS (1 << 10)
#define FEATURE_WATER_PLANE (1 << 11)
#define FEATURE_WAVES (1 << 12)
#define FEATURE_LARGE_WORLD_NODES (1 << 13)
#define HAS_FEATURE(feature) ((FEATURES & (feature)) != 0)

#endif
