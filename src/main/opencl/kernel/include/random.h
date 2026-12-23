#ifndef CHUNKYCLPLUGIN_RANDOMNESS_H
#define CHUNKYCLPLUGIN_RANDOMNESS_H

typedef unsigned int* Random;

// PCG hash from
// https://www.reedbeta.com/blog/hash-functions-for-gpu-rendering/
unsigned int Random_hash(unsigned int input) {
    unsigned int state = input * 747796405u + 2891336453u;
    unsigned int word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// Create the initial random state for a pixel. Hashing both inputs makes sure that the random streams of
// different (pass, pixel) pairs are not shifted copies of each other.
unsigned int Random_seed(unsigned int passSeed, unsigned int pixel) {
    return Random_hash(pixel + 0x9E3779B9u * Random_hash(passSeed));
}

// Advance the state with a linear congruential step and return the PCG output hash of the new state.
// (The state itself must not be replaced by its hash, otherwise the sequence has no guaranteed period.)
unsigned int Random_nextState(Random random) {
    *random = *random * 747796405u + 2891336453u;
    unsigned int state = *random;
    unsigned int word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// Calculate the next float based on the formula on
// https://docs.oracle.com/javase/8/docs/api/java/util/Random.html#nextFloat--
float Random_nextFloat(Random random) {
    return (Random_nextState(random) >> 8) / ((float) (1 << 24));
}

#endif
