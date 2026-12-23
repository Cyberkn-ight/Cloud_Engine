#include "cloud_legacy_relief.h"

#include <math.h>

static uint32_t clr_hash(uint32_t x) {
    x ^= x >> 16; x *= UINT32_C(0x7feb352d);
    x ^= x >> 15; x *= UINT32_C(0x846ca68b);
    return x ^ (x >> 16);
}

static float clr_random(uint32_t x) {
    return (float)(clr_hash(x) >> 8) * (1.0f / 16777216.0f);
}

void clr_prepare(clr_relief *relief, uint32_t seed) {
    float jitter[64][2];
    float distance_x[16][9], distance_y[16][9];
    unsigned x, y;


    for (y = 0; y < 8; ++y) for (x = 0; x < 8; ++x) {
        uint32_t h = seed ^ (x * UINT32_C(0x9e3779b9)) ^
                           (y * UINT32_C(0x85ebca6b));
        jitter[y * 8 + x][0] = .6f * clr_random(h);
        jitter[y * 8 + x][1] = .6f * clr_random(h + 1u);
    }


    for (y = 0; y < 8; ++y) for (x = 0; x < 8; ++x) {
        int cx, cy;
        unsigned k = 0, sx, sy;
        for (cy = (int)y - 1; cy <= (int)y + 1; ++cy) {
            for (cx = (int)x - 1; cx <= (int)x + 1; ++cx, ++k) {
                const float *j = jitter[((uint32_t)cy & 7u) * 8u +
                                       ((uint32_t)cx & 7u)];

                float feature_x = (float)cx + .2f + j[0];
                float feature_y = (float)cy + .2f + j[1];
                for (sx = 0; sx < 16; ++sx) {
                    float dx = (float)(x * 16 + sx) / 16 - feature_x;
                    float dy = (float)(y * 16 + sx) / 16 - feature_y;
                    distance_x[sx][k] = dx * dx;
                    distance_y[sx][k] = dy * dy;
                }
            }
        }
        for (sy = 0; sy < 16; ++sy) for (sx = 0; sx < 16; ++sx) {
            float nearest = distance_x[sx][0] + distance_y[sy][0];
            float q;
            for (k = 1; k < 9; ++k) {
                float distance = distance_x[sx][k] + distance_y[sy][k];
                if (distance < nearest) nearest = distance;
            }


            q = 1 - nearest * 1.15f;
            if (q < 0) q = 0;
            relief->height[(y * 16 + sy) * CLR_SIDE + x * 16 + sx] =
                (uint8_t)(sqrtf(q) * 255 + .5f);
        }
    }
}

static float clr_mix(float a, float b, float t) {
    return a + (b - a) * t;
}

#if defined(_MSC_VER)
#define CLR_INLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define CLR_INLINE inline __attribute__((always_inline))
#else
#define CLR_INLINE inline
#endif

static CLR_INLINE float clr_sample(const clr_relief *relief, float x, float y,
                        float *gx, float *gy) {
    uint32_t ix, iy, jx, jy, left, right, down, up;
    int sx = (int)x, sy = (int)y;
    float fx, fy, a, b, c, d, da, db, dc, dd;
    const uint8_t *height = relief->height;
    if (x < (float)sx) --sx;
    if (y < (float)sy) --sy;
    fx = x - (float)sx; fy = y - (float)sy;
    ix = (uint32_t)sx & (CLR_SIDE - 1u);
    iy = (uint32_t)sy & (CLR_SIDE - 1u);
    jx = (ix + 1u) & (CLR_SIDE - 1u);
    jy = (iy + 1u) & (CLR_SIDE - 1u);
    a = height[iy * CLR_SIDE + ix] * (1.0f / 255.0f);
    b = height[iy * CLR_SIDE + jx] * (1.0f / 255.0f);
    c = height[jy * CLR_SIDE + ix] * (1.0f / 255.0f);
    d = height[jy * CLR_SIDE + jx] * (1.0f / 255.0f);
    left = (ix - 1u) & (CLR_SIDE - 1u);
    right = (jx + 1u) & (CLR_SIDE - 1u);
    down = (iy - 1u) & (CLR_SIDE - 1u);
    up = (jy + 1u) & (CLR_SIDE - 1u);


    da = b - height[iy * CLR_SIDE + left] * (1.0f / 255.0f);
    db = height[iy * CLR_SIDE + right] * (1.0f / 255.0f) - a;
    dc = d - height[jy * CLR_SIDE + left] * (1.0f / 255.0f);
    dd = height[jy * CLR_SIDE + right] * (1.0f / 255.0f) - c;
    *gx = clr_mix(clr_mix(da, db, fx), clr_mix(dc, dd, fx), fy) * .5f;
    da = c - height[down * CLR_SIDE + ix] * (1.0f / 255.0f);
    db = d - height[down * CLR_SIDE + jx] * (1.0f / 255.0f);
    dc = height[up * CLR_SIDE + ix] * (1.0f / 255.0f) - a;
    dd = height[up * CLR_SIDE + jx] * (1.0f / 255.0f) - b;
    *gy = clr_mix(clr_mix(da, db, fx), clr_mix(dc, dd, fx), fy) * .5f;
    return clr_mix(clr_mix(a, b, fx), clr_mix(c, d, fx), fy);
}

static CLR_INLINE float clr_finish(float height, float ax, float ay,
                                   float coverage, float gx, float gy) {
    const float detail = .8f;
    const float inverse_light = 1 / sqrtf(.6f * .6f + .65f * .65f + .65f * .65f);
    float nx = 8 * gx + 20 * detail * ax;
    float ny = 8 * gy + 20 * detail * ay;
    float diffuse = (-nx * (-.6f * inverse_light) - ny * (.65f * inverse_light) +
                     .62f * (.65f * inverse_light)) /
                    sqrtf(nx * nx + ny * ny + .3844f);
    float q = coverage + (height - .6f) * .3f * detail;
    float tone = .26f + .48f * diffuse + (height - .6f) * .48f * detail +
                 (q < 1 ? q : 1) * .1f;
    return tone < 0 ? 0 : tone > 1 ? 1 : tone;
}

float clr_shade(const clr_relief *relief, float tx, float ty,
                float coverage, float gx, float gy) {
    float ax0, ay0, ax1, ay1, ax2, ay2;
    float h0 = clr_sample(relief, tx, ty, &ax0, &ay0);
    float h1 = clr_sample(relief, 2 * tx + 31, 2 * ty + 53, &ax1, &ay1);
    float h2 = clr_sample(relief, 4 * tx + 71, 4 * ty + 19, &ax2, &ay2);
    return clr_finish(.7f * h0 + .24f * h1 + .06f * h2,
                      .7f * ax0 + .48f * ax1 + .24f * ax2,
                      .7f * ay0 + .48f * ay1 + .24f * ay2, coverage, gx, gy);
}

static CLR_INLINE float clr_sample_integer_x(const clr_relief *relief,
                    unsigned x, unsigned y, float fy, float *gx, float *gy) {
    unsigned ix = x & (CLR_SIDE - 1u), iy = y & (CLR_SIDE - 1u);
    unsigned left = (ix - 1u) & (CLR_SIDE - 1u);
    unsigned right = (ix + 1u) & (CLR_SIDE - 1u);
    unsigned jy = (iy + 1u) & (CLR_SIDE - 1u);
    unsigned down = (iy - 1u) & (CLR_SIDE - 1u);
    const uint8_t *height = relief->height;
    float a = height[iy * CLR_SIDE + ix] * (1.0f / 255.0f);
    float c = height[jy * CLR_SIDE + ix] * (1.0f / 255.0f);
    float dx0 = height[iy * CLR_SIDE + right] * (1.0f / 255.0f) -
                height[iy * CLR_SIDE + left] * (1.0f / 255.0f);
    float dy0 = c - height[down * CLR_SIDE + ix] * (1.0f / 255.0f);
    if (fy == 0) {
        *gx = dx0 * .5f;
        *gy = dy0 * .5f;
        return a;
    } else {
        unsigned up = (jy + 1u) & (CLR_SIDE - 1u);
        float dx1 = height[jy * CLR_SIDE + right] * (1.0f / 255.0f) -
                    height[jy * CLR_SIDE + left] * (1.0f / 255.0f);
        float dy1 = height[up * CLR_SIDE + ix] * (1.0f / 255.0f) - a;
        *gx = clr_mix(dx0, dx1, fy) * .5f;
        *gy = clr_mix(dy0, dy1, fy) * .5f;
        return clr_mix(a, c, fy);
    }
}

float clr_shade_grid(const clr_relief *relief, unsigned x, unsigned y,
                     float coverage, float gx, float gy) {
    unsigned row = 7 * y;
    float ax0, ay0, ax1, ay1, ax2, ay2;
    float h0 = x & 1u ? clr_sample(relief, (float)x * .5f, (float)y * .875f, &ax0, &ay0) :
        clr_sample_integer_x(relief, x >> 1, row >> 3, (float)(row & 7u) * .125f, &ax0, &ay0);
    float h1 = clr_sample_integer_x(relief, x + 31, (row >> 2) + 53,
                                    (float)(row & 3u) * .25f, &ax1, &ay1);
    float h2 = clr_sample_integer_x(relief, 2 * x + 71, (row >> 1) + 19,
                                    (float)(row & 1u) * .5f, &ax2, &ay2);
    return clr_finish(.7f * h0 + .24f * h1 + .06f * h2,
                      .7f * ax0 + .48f * ax1 + .24f * ax2,
                      .7f * ay0 + .48f * ay1 + .24f * ay2, coverage, gx, gy);
}
