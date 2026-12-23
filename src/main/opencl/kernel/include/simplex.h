// 3D simplex noise with analytic derivatives (sdnoise1234, public domain, by Stefan Gustavson). This is a port of
// Chunky's se.llbit.math.SimplexNoise, which the simplex water shader uses.

#ifndef CHUNKYCLPLUGIN_SIMPLEX_H
#define CHUNKYCLPLUGIN_SIMPLEX_H

#include "../opencl.h"

__constant uchar SIMPLEX_PERM[512] = {
    151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225,
    140, 36, 103, 30, 69, 142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148,
    247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219, 203, 117, 35, 11, 32,
    57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175,
    74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122,
    60, 211, 133, 230, 220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54,
    65, 25, 63, 161, 1, 216, 80, 73, 209, 76, 132, 187, 208, 89, 18, 169,
    200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173, 186, 3, 64,
    52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85, 212,
    207, 206, 59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170, 213,
    119, 248, 152, 2, 44, 154, 163, 70, 221, 153, 101, 155, 167, 43, 172, 9,
    129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232, 178, 185, 112, 104,
    218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191, 179, 162, 241,
    81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31, 181, 199, 106, 157,
    184, 84, 204, 176, 115, 121, 50, 45, 127, 4, 150, 254, 138, 236, 205, 93,
    222, 114, 67, 29, 24, 72, 243, 141, 128, 195, 78, 66, 215, 61, 156, 180,
    151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225,
    140, 36, 103, 30, 69, 142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148,
    247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219, 203, 117, 35, 11, 32,
    57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175,
    74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122,
    60, 211, 133, 230, 220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54,
    65, 25, 63, 161, 1, 216, 80, 73, 209, 76, 132, 187, 208, 89, 18, 169,
    200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173, 186, 3, 64,
    52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85, 212,
    207, 206, 59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170, 213,
    119, 248, 152, 2, 44, 154, 163, 70, 221, 153, 101, 155, 167, 43, 172, 9,
    129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232, 178, 185, 112, 104,
    218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191, 179, 162, 241,
    81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31, 181, 199, 106, 157,
    184, 84, 204, 176, 115, 121, 50, 45, 127, 4, 150, 254, 138, 236, 205, 93,
    222, 114, 67, 29, 24, 72, 243, 141, 128, 195, 78, 66, 215, 61, 156, 180
};

// The gradient directions: the midpoints of the 12 edges of a cube, with 4 repeats to make 16.
__constant char SIMPLEX_GRAD3[16][3] = {
    { 1, 0, 1 }, { 0, 1, 1 }, {-1, 0, 1 }, { 0,-1, 1 }, { 1, 0,-1 }, { 0, 1,-1 }, {-1, 0,-1 }, { 0,-1,-1 },
    { 1,-1, 0 }, { 1, 1, 0 }, {-1, 1, 0 }, {-1,-1, 0 }, { 1, 0, 1 }, {-1, 0, 1 }, { 0, 1,-1 }, { 0,-1,-1 }
};

float3 _Simplex_gradient(int hash) {
    return (float3) (SIMPLEX_GRAD3[hash & 15][0], SIMPLEX_GRAD3[hash & 15][1], SIMPLEX_GRAD3[hash & 15][2]);
}

// Computes the noise value at (x, y, z) and writes its derivatives to `derivative`.
float Simplex_calculate(float x, float y, float z, float3* derivative) {
    const float F3 = 1.0f / 3;
    const float G3 = 1.0f / 6;

    // Skew the input space to determine which simplex cell we're in.
    float s = (x + y + z) * F3;
    int i = (int) floor(x + s);
    int j = (int) floor(y + s);
    int k = (int) floor(z + s);

    float t = (i + j + k) * G3;
    float x0 = x - (i - t);
    float y0 = y - (j - t);
    float z0 = z - (k - t);

    // Determine which simplex we are in.
    int i1, j1, k1;
    int i2, j2, k2;
    if (x0 >= y0) {
        if (y0 >= z0) { i1 = 1; j1 = 0; k1 = 0; i2 = 1; j2 = 1; k2 = 0; }
        else if (x0 >= z0) { i1 = 1; j1 = 0; k1 = 0; i2 = 1; j2 = 0; k2 = 1; }
        else { i1 = 0; j1 = 0; k1 = 1; i2 = 1; j2 = 0; k2 = 1; }
    } else {
        if (y0 < z0) { i1 = 0; j1 = 0; k1 = 1; i2 = 0; j2 = 1; k2 = 1; }
        else if (x0 < z0) { i1 = 0; j1 = 1; k1 = 0; i2 = 0; j2 = 1; k2 = 1; }
        else { i1 = 0; j1 = 1; k1 = 0; i2 = 1; j2 = 1; k2 = 0; }
    }

    float x1 = x0 - i1 + G3;
    float y1 = y0 - j1 + G3;
    float z1 = z0 - k1 + G3;
    float x2 = x0 - i2 + 2 * G3;
    float y2 = y0 - j2 + 2 * G3;
    float z2 = z0 - k2 + 2 * G3;
    float x3 = x0 - 1 + 3 * G3;
    float y3 = y0 - 1 + 3 * G3;
    float z3 = z0 - 1 + 3 * G3;

    int ii = i & 0xff;
    int jj = j & 0xff;
    int kk = k & 0xff;

    float3 g0 = (float3) (0), g1 = (float3) (0), g2 = (float3) (0), g3 = (float3) (0);
    float t0 = 0.6f - x0 * x0 - y0 * y0 - z0 * z0;
    float t1 = 0.6f - x1 * x1 - y1 * y1 - z1 * z1;
    float t2 = 0.6f - x2 * x2 - y2 * y2 - z2 * z2;
    float t3 = 0.6f - x3 * x3 - y3 * y3 - z3 * z3;
    float t20 = 0, t40 = 0, t21 = 0, t41 = 0, t22 = 0, t42 = 0, t23 = 0, t43 = 0;
    float n0 = 0, n1 = 0, n2 = 0, n3 = 0;

    if (t0 < 0) {
        t0 = 0;
    } else {
        g0 = _Simplex_gradient(SIMPLEX_PERM[ii + SIMPLEX_PERM[jj + SIMPLEX_PERM[kk]]]);
        t20 = t0 * t0;
        t40 = t20 * t20;
        n0 = t40 * (g0.x * x0 + g0.y * y0 + g0.z * z0);
    }
    if (t1 < 0) {
        t1 = 0;
    } else {
        g1 = _Simplex_gradient(SIMPLEX_PERM[ii + i1 + SIMPLEX_PERM[jj + j1 + SIMPLEX_PERM[kk + k1]]]);
        t21 = t1 * t1;
        t41 = t21 * t21;
        n1 = t41 * (g1.x * x1 + g1.y * y1 + g1.z * z1);
    }
    if (t2 < 0) {
        t2 = 0;
    } else {
        g2 = _Simplex_gradient(SIMPLEX_PERM[ii + i2 + SIMPLEX_PERM[jj + j2 + SIMPLEX_PERM[kk + k2]]]);
        t22 = t2 * t2;
        t42 = t22 * t22;
        n2 = t42 * (g2.x * x2 + g2.y * y2 + g2.z * z2);
    }
    if (t3 < 0) {
        t3 = 0;
    } else {
        g3 = _Simplex_gradient(SIMPLEX_PERM[ii + 1 + SIMPLEX_PERM[jj + 1 + SIMPLEX_PERM[kk + 1]]]);
        t23 = t3 * t3;
        t43 = t23 * t23;
        n3 = t43 * (g3.x * x3 + g3.y * y3 + g3.z * z3);
    }

    float value = 28 * (n0 + n1 + n2 + n3);

    float temp0 = t20 * t0 * (g0.x * x0 + g0.y * y0 + g0.z * z0);
    float temp1 = t21 * t1 * (g1.x * x1 + g1.y * y1 + g1.z * z1);
    float temp2 = t22 * t2 * (g2.x * x2 + g2.y * y2 + g2.z * z2);
    float temp3 = t23 * t3 * (g3.x * x3 + g3.y * y3 + g3.z * z3);
    float3 d = (float3) (
        temp0 * x0 + temp1 * x1 + temp2 * x2 + temp3 * x3,
        temp0 * y0 + temp1 * y1 + temp2 * y2 + temp3 * y3,
        temp0 * z0 + temp1 * z1 + temp2 * z2 + temp3 * z3);
    d *= -8;
    d += g0 * t40 + g1 * t41 + g2 * t42 + g3 * t43;
    d *= 28;
    *derivative = d;
    return value;
}

#endif
