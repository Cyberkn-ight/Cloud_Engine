#include "cloud_density.h"
#include "cloud_legacy_relief.h"
#include "cloud_density_layout.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static double cd_now(void) {
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter); QueryPerformanceFrequency(&frequency);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
}
#else
static double cd_now(void) { return (double)clock() / CLOCKS_PER_SEC; }
#endif

enum { VX = CD_LAYOUT_WIDTH, VY = CD_LAYOUT_HEIGHT, VZ = 48, VOXELS = VX * VY * VZ };

static float cd_clamp(float x, float lo, float hi) {
    return x < lo ? lo : x > hi ? hi : x;
}
static float cd_mix(float a, float b, float t) { return a + (b - a) * t; }
static float cd_smooth(float t) { return t * t * (3 - 2 * t); }
static uint32_t cd_hash(uint32_t x) {
    x ^= x >> 16; x *= UINT32_C(0x7feb352d);
    x ^= x >> 15; x *= UINT32_C(0x846ca68b);
    return x ^ (x >> 16);
}
static float cd_random(uint32_t x) { return (float)(cd_hash(x) >> 8) / 16777216; }

static float cd_noise(float x, float y, float z, uint32_t seed) {
    int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
    float fx = cd_smooth(x - ix), fy = cd_smooth(y - iy), fz = cd_smooth(z - iz);
    float planes[2];
    unsigned k, j;
    for (k = 0; k < 2; ++k) {
        float rows[2];
        for (j = 0; j < 2; ++j) {
            uint32_t h = seed ^ ((uint32_t)ix * UINT32_C(0x9e3779b9)) ^
                (((uint32_t)iy + j) * UINT32_C(0x85ebca6b)) ^
                (((uint32_t)iz + k) * UINT32_C(0xc2b2ae35));
            uint32_t next = seed ^ (((uint32_t)ix + 1) * UINT32_C(0x9e3779b9)) ^
                (((uint32_t)iy + j) * UINT32_C(0x85ebca6b)) ^
                (((uint32_t)iz + k) * UINT32_C(0xc2b2ae35));
            rows[j] = cd_mix(cd_random(h), cd_random(next), fx);
        }
        planes[k] = cd_mix(rows[0], rows[1], fy);
    }
    return cd_mix(planes[0], planes[1], fz);
}




static void cd_form_guides(cd_layout *layout, float scale, uint32_t key,
                            cd_depth_profile depth) {
    cd_form *form = &layout->forms[layout->form_count++];
    float mirror = cd_random(key + 1) < .5f ? -1 : 1;
    float body_x = -5 + 8 * cd_random(key + 2);
    float body_y = 13 + 5 * cd_random(key + 3);
    float crown_x = body_x - 4 + 8 * cd_random(key + 4);
    float crown_y = body_y + 11 + 8 * cd_random(key + 5);
    float lo_x = 1000, hi_x = -1000, lo_y = 1000, hi_y = -1000;
    cd_shape_guide guides[8];
    unsigned count = depth == CD_DEPTH_MIDDLE || depth == CD_DEPTH_NEAR ? 8 : 6;
    unsigned i;
    form->first_guide = layout->count;




    guides[0] = (cd_shape_guide){0, 0, 27 + 3 * cd_random(key + 6),
                                      7 + 3 * cd_random(key + 7)};
    guides[1] = (cd_shape_guide){body_x, body_y,
        15 + 4 * cd_random(key + 8), 17 + 5 * cd_random(key + 9)};
    guides[2] = (cd_shape_guide){crown_x, crown_y,
        12 + 5 * cd_random(key + 10), 11 + 5 * cd_random(key + 11)};
    guides[3] = (cd_shape_guide){17 + 3 * cd_random(key + 12),
        8 + 8 * cd_random(key + 13), 11 + 3 * cd_random(key + 14),
        10 + 5 * cd_random(key + 15)};
    guides[4] = (cd_shape_guide){-18 - 3 * cd_random(key + 16),
        5 + 7 * cd_random(key + 17), 9 + 4 * cd_random(key + 18),
        9 + 4 * cd_random(key + 19)};
    guides[5] = (cd_shape_guide){20 + 5 * cd_random(key + 20),
        16 + 20 * cd_random(key + 21), 9 + 4 * cd_random(key + 22),
        10 + 4 * cd_random(key + 23)};
    if (depth != CD_DEPTH_DEFAULT) {


        guides[2].x -= 3 + 5 * cd_random(key + 24);
        guides[2].rx += 3 + 4 * cd_random(key + 25);
        guides[6] = (cd_shape_guide){-23 - 5 * cd_random(key + 26),
            18 + 12 * cd_random(key + 27), 11 + 5 * cd_random(key + 28),
            9 + 4 * cd_random(key + 29)};
        guides[7] = (cd_shape_guide){7 + 11 * cd_random(key + 30),
            34 + 7 * cd_random(key + 31), 10 + 6 * cd_random(key + 32),
            9 + 4 * cd_random(key + 33)};
        if (depth == CD_DEPTH_FAR) {


            guides[0].rx = 44 + 3 * cd_random(key + 34);
            guides[0].ry = 62 + 5 * cd_random(key + 35);
            guides[0].y = -34;
        }
    }
    for (i = 0; i < count; ++i) {
        cd_shape_guide guide = guides[i];


        guide.x *= scale * mirror; guide.y *= scale;
        guide.rx *= scale; guide.ry *= scale;
        lo_x = fminf(lo_x, guide.x - guide.rx); hi_x = fmaxf(hi_x, guide.x + guide.rx);
        lo_y = fminf(lo_y, guide.y - guide.ry); hi_y = fmaxf(hi_y, guide.y + guide.ry);
        layout->guides[layout->count++] = guide;
    }
    form->guide_count = layout->count - form->first_guide;
    form->half_width = (hi_x - lo_x) * .5f;
    form->half_height = (hi_y - lo_y) * .5f;
    form->y = (lo_y + hi_y) * .5f;

    for (i = form->first_guide; i < layout->count; ++i) {
        layout->guides[i].x -= (lo_x + hi_x) * .5f;
        layout->guides[i].y -= (lo_y + hi_y) * .5f;
    }
}

void cd_layout_generate(uint32_t seed, cd_layout *layout) {
    uint32_t key = seed ^ UINT32_C(0x6d2b79f5);
    float occupied = 0, center, gaps[2], baseline;
    unsigned clouds = 2, i;
    if (!layout) return;
    memset(layout, 0, sizeof(*layout));



    for (i = 0; i < clouds; ++i) {
        float scale = i ? .55f + .10f * cd_random(key + 3) :
                           1.12f + .11f * cd_random(key + 2);
        cd_form_guides(layout, scale, key + 701u * (i + 1), CD_DEPTH_DEFAULT);
        occupied += 2 * (layout->forms[i].half_width + CD_LAYOUT_DETAIL_MARGIN);
    }



    gaps[0] = 2 + (VX - occupied - 4) * (.1f + .8f * cd_random(key + 6));
    gaps[1] = VX - occupied - gaps[0];
    center = cd_random(key + 1) * VX;
    baseline = -6 + 5 * cd_random(key + 4);
    for (i = 0; i < clouds; ++i) {
        cd_form *form = &layout->forms[i];
        const cd_form *next = &layout->forms[(i + 1) % clouds];
        float bottom = baseline + 6 * cd_random(key + 877u * (i + 1));
        unsigned j;
        form->x = fmodf(center, (float)VX);
        form->y = bottom + form->half_height;
        for (j = form->first_guide; j < form->first_guide + form->guide_count; ++j) {
            layout->guides[j].x = fmodf(layout->guides[j].x + form->x + VX, (float)VX);
            layout->guides[j].y += form->y;
        }
        center += form->half_width + next->half_width + 2 * CD_LAYOUT_DETAIL_MARGIN + gaps[i];
    }
}

void cd_layout_generate_depth(uint32_t seed, cd_depth_profile depth, cd_layout *layout) {
    uint32_t key = seed ^ UINT32_C(0x6d2b79f5);
    unsigned clouds = depth == CD_DEPTH_FAR ? 3 : 2, i;
    float phase = cd_random(key + 1) * VX;
    if (!layout || depth < CD_DEPTH_DEFAULT || depth > CD_DEPTH_NEAR) return;
    if (depth == CD_DEPTH_DEFAULT) { cd_layout_generate(seed, layout); return; }
    memset(layout, 0, sizeof(*layout));
    for (i = 0; i < clouds; ++i) {
        float scale, center, bottom;
        cd_form *form;
        unsigned j;
        uint32_t h = key + 701u * (i + 1);
        if (depth == CD_DEPTH_FAR) {
            scale = .72f + .18f * cd_random(h + 40);
            center = phase + i * 64 + (cd_random(h + 41) - .5f) * 20;
            bottom = (i ? 36 : 48) + 12 * cd_random(h + 42);
        } else if (depth == CD_DEPTH_MIDDLE) {
            scale = i ? .85f + .15f * cd_random(h + 40) : 1.15f + .15f * cd_random(h + 40);
            center = phase + i * 104 + (cd_random(h + 41) - .5f) * 25;
            bottom = i ? 3 + 18 * cd_random(h + 42) : 27 + 20 * cd_random(h + 42);
        } else {
            scale = i ? .78f + .16f * cd_random(h + 40) : 1.45f + .18f * cd_random(h + 40);
            center = phase + i * 112 + (cd_random(h + 41) - .5f) * 24;
            bottom = i ? 30 + 26 * cd_random(h + 42) : -8 + 18 * cd_random(h + 42);
        }
        cd_form_guides(layout, scale, h, depth);
        form = &layout->forms[i];
        form->x = fmodf(center + VX, (float)VX);
        form->y = depth == CD_DEPTH_FAR ? bottom + form->y : bottom + form->half_height;
        for (j = form->first_guide; j < form->first_guide + form->guide_count; ++j) {
            layout->guides[j].x = fmodf(layout->guides[j].x + form->x + VX, (float)VX);
            layout->guides[j].y += form->y;
        }
    }
}

static float cd_placement(float x, float y, const cd_layout *layout) {
    float best = -100;
    unsigned k;
    for (k = 0; k < layout->count; ++k) {
        const cd_shape_guide *guide = &layout->guides[k];
        float dx = fabsf(x - guide->x);
        float dy = (y - guide->y) / guide->ry;
        dx = fminf(dx, VX - dx) / guide->rx;
        float q = 1 - dx * dx - dy * dy;
        if (q > best) best = q;
    }
    return best;
}

enum { CD_KERNEL_CAP = 8192, CD_PLANE = VX * VY };


typedef struct cd_kernel {
    int16_t x, y, z;
    uint8_t rx, ry, rz, strength;
} cd_kernel;

typedef struct cd_workspace {
    cd_kernel kernels[CD_KERNEL_CAP];
    union {
        uint16_t optical[2][CD_PLANE];
        uint16_t local_light[CD_WIDTH * CD_HEIGHT];
    } planes;
    union {
        uint8_t density[CD_PLANE];
        struct { uint32_t tone[CD_WIDTH], weight[CD_WIDTH]; } columns;
        uint8_t caps[(CD_WIDTH * CD_HEIGHT + 7) / 8];
    } scan;
    float transmission[CD_PLANE], radiance[CD_PLANE];
    float view_alpha[256], sunlight[257];
} cd_workspace;

size_t cd_bake_scratch_bytes(void) { return sizeof(cd_workspace); }

size_t cd_bake_scratch_alignment(void) {
    struct cd_workspace_alignment { char prefix; cd_workspace workspace; };
    return offsetof(struct cd_workspace_alignment, workspace);
}

static int cd_memory_overlap(const void *a, size_t a_bytes,
                             const void *b, size_t b_bytes) {
    uintptr_t first = (uintptr_t)a, second = (uintptr_t)b;
    return first >= second ? first - second < b_bytes : second - first < a_bytes;
}

static void cd_add_kernel(cd_workspace *work, unsigned *count,
                          float x, float y, float z, float rx, float ry,
                          float rz, float strength) {
    cd_kernel *kernel;
    if (*count >= CD_KERNEL_CAP) return;
    kernel = &work->kernels[(*count)++];
    kernel->x = (int16_t)lroundf(x * 128);
    kernel->y = (int16_t)lroundf(y * 128);
    kernel->z = (int16_t)lroundf(z * 128);
    kernel->rx = (uint8_t)lroundf(rx * 32);
    kernel->ry = (uint8_t)lroundf(ry * 32);
    kernel->rz = (uint8_t)lroundf(rz * 32);
    kernel->strength = (uint8_t)lroundf(strength * 255);
}

static float cd_shape_sample(const uint8_t *shape, float x, float y) {
    float px = cd_clamp(x * CD_SHAPE_WIDTH / VX - .5f, 0, CD_SHAPE_WIDTH - 1);
    float py = cd_clamp(y * CD_SHAPE_HEIGHT / VY - .5f, 0, CD_SHAPE_HEIGHT - 1);
    unsigned ix = (unsigned)px, iy = (unsigned)py;
    unsigned jx = ix + 1 < CD_SHAPE_WIDTH ? ix + 1 : ix;
    unsigned jy = iy + 1 < CD_SHAPE_HEIGHT ? iy + 1 : iy;
    return cd_mix(cd_mix(shape[iy * CD_SHAPE_WIDTH + ix], shape[iy * CD_SHAPE_WIDTH + jx], px - ix),
        cd_mix(shape[jy * CD_SHAPE_WIDTH + ix], shape[jy * CD_SHAPE_WIDTH + jx], px - ix), py - iy) / 255;
}

static unsigned cd_make_kernels(cd_workspace *work, uint32_t seed, cd_depth_profile depth,
                                  const uint8_t *shape) {
    cd_layout layout;
    unsigned layer, row, column, count = 0;
    cd_layout_generate_depth(seed, depth, &layout);
    for (layer = 0; layer < 5; ++layer)
        for (row = 0; row < 23; ++row) for (column = 0; column < 40; ++column) {
            uint32_t h = seed ^ (layer * 96697u + row * 917u + column * 313u);
            float x = ((float)column + cd_random(h) * .95f) * 4.8f;
            float y = ((float)row + cd_random(h + 1) * .95f) * 4.8f - 6;
            float radius = 2.4f + cd_random(h + 3) * 4.35f;
            float neighborhood = cd_noise(x / 22, y / 22, (float)layer * .4f, seed + 81);
            float roughness = cd_smooth(cd_clamp((neighborhood - .32f) / .36f, 0, 1));
            float front_shape = cd_noise(x / 27, y / 27, (float)layer * .2f, seed + 211);
            float rz = radius * (.65f + cd_random(h + 6) * .50f);
            float z = 9 + (float)layer * 6.4f + (front_shape - .5f) * 10 +
                (cd_random(h + 2) - .5f) * (1.0f + roughness * 7) +
                (rz - 4) * (1 - roughness);
            unsigned children, child;
            {
                float support = shape ? cd_shape_sample(shape, x, y) : cd_placement(x, y, &layout);
                if (shape) {
                    float nearby = fmaxf(fmaxf(cd_shape_sample(shape, x - 3, y), cd_shape_sample(shape, x + 3, y)),
                        fmaxf(cd_shape_sample(shape, x, y - 3), cd_shape_sample(shape, x, y + 3)));
                    float distance;
                    if (fmaxf(support, nearby) <= .001f) continue;
                    for (distance = 2; distance < 20; distance += 2)
                        if (fminf(fminf(cd_shape_sample(shape, x - distance, y), cd_shape_sample(shape, x + distance, y)),
                            fminf(cd_shape_sample(shape, x, y - distance), cd_shape_sample(shape, x, y + distance))) < .2f) break;
                    support = cd_clamp(distance / 20, 0, 1);
                    z -= support * 5;
                    rz *= .55f + .45f * support;
                }
                if (support < 0) continue;



                if (depth != CD_DEPTH_DEFAULT) {
                    float roundness = depth == CD_DEPTH_FAR ? .25f : .60f;
                    z = 25 + (z - 25) * (1 - roundness + roundness * sqrtf(support));
                }
            }
            if (cd_random(h + 4) > .53f + neighborhood * .43f) continue;
            cd_add_kernel(work, &count, x, y, z, radius,
                radius * (.9f + cd_random(h + 5) * .25f), rz, .8f);
#ifndef CD_NO_FINE
            children = roughness < .38f ? 0 : roughness < .72f ? 1 : 3;
            for (child = 0; child < children; ++child) {
                uint32_t c = h + 19u + child * 53u;
                float angle = cd_random(c) * 6.28318530718f;
                float distance = .55f + cd_random(c + 1) * .45f;
                float r = .65f + cd_random(c + 2) * .95f;
                float child_rz = r * (1.4f + cd_random(c + 5) * .8f);
                float surface_z = z - rz * sqrtf(fmaxf(.02f, 1 - distance * distance));
                cd_add_kernel(work, &count, x + cosf(angle) * radius * distance,
                    y + sinf(angle) * radius * distance,
                    surface_z + child_rz * .25f,
                    r, r * (1.05f + cd_random(c + 4) * .30f),
                    child_rz, .9f);
            }
#else
            (void)children; (void)child;
#endif
        }
    return count;
}

static void cd_density_plane(cd_workspace *work, unsigned count, unsigned z) {
    unsigned k;
    memset(work->scan.density, 0, sizeof(work->scan.density));
    for (k = 0; k < count; ++k) {
        const cd_kernel *kernel = &work->kernels[k];
        float cx = (float)kernel->x / 128, cy = (float)kernel->y / 128;
        float rx = (float)kernel->rx / 32, ry = (float)kernel->ry / 32;
        float dz = ((float)z + .5f - (float)kernel->z / 128) /
                   ((float)kernel->rz / 32);
        float cross_section = 1 - dz * dz;
        int x0, x1, y0, y1, x, y;
        if (cross_section <= 0) continue;
        x0 = (int)floorf(cx - rx);
        x1 = (int)ceilf(cx + rx);
        y0 = (int)fmaxf(0, floorf(cy - ry));
        y1 = (int)fminf(VY - 1, ceilf(cy + ry));
        for (y = y0; y <= y1; ++y) {
            float dy = ((float)y + .5f - cy) / ry;
            float row_section = cross_section - dy * dy;
            if (row_section <= 0) continue;
            for (x = x0; x <= x1; ++x) {
                float dx = ((float)x + .5f - cx) / rx;
                float q = row_section - dx * dx;
                size_t index;
                unsigned contribution, sum;
                if (q <= 0) continue;
                index = (size_t)y * VX + (unsigned)((x + VX) % VX);
                contribution = (unsigned)(kernel->strength * cd_smooth(q) + .5f);
                sum = work->scan.density[index] + contribution;
                work->scan.density[index] = (uint8_t)(sum > 255 ? 255 : sum);
            }
        }
    }
}

static float cd_optical_sample(const uint16_t *plane, float x, float y) {
    unsigned ix, iy, jx, jy;
    float fx, fy;
    if (y < 0 || y > VY - 1) return 0;
    if (x < 0) x += VX;
    else if (x >= VX) x -= VX;
    ix = (unsigned)x; iy = (unsigned)y;
    jx = ix + 1 < VX ? ix + 1 : 0; jy = iy + 1 < VY ? iy + 1 : iy;
    fx = x - ix; fy = y - iy;
    return cd_mix(cd_mix(plane[(size_t)iy * VX + ix], plane[(size_t)iy * VX + jx], fx),
                  cd_mix(plane[(size_t)jy * VX + ix], plane[(size_t)jy * VX + jx], fx), fy);
}

static float cd_float_sample(const float *plane, float x, float y) {
    unsigned ix, iy, jx, jy;
    float fx, fy;
    if (x < 0) x += VX;
    else if (x >= VX) x -= VX;
    y = cd_clamp(y, 0, VY - 1);
    ix = (unsigned)x; iy = (unsigned)y;
    jx = ix + 1 < VX ? ix + 1 : 0; jy = iy + 1 < VY ? iy + 1 : iy;
    fx = x - ix; fy = y - iy;
    return cd_mix(cd_mix(plane[(size_t)iy * VX + ix], plane[(size_t)iy * VX + jx], fx),
                  cd_mix(plane[(size_t)jy * VX + ix], plane[(size_t)jy * VX + jx], fx), fy);
}




static void cd_interior_highlights(cd_bank *bank, cd_workspace *work) {
    enum { RADIUS = 8, DIAMETER = RADIUS * 2 + 1, CELLS = CD_WIDTH * CD_HEIGHT };
    unsigned x, y, row;
    memset(&work->scan.columns, 0, sizeof(work->scan.columns));
    for (row = 0; row <= RADIUS; ++row) for (x = 0; x < CD_WIDTH; ++x) {
        unsigned pixel = bank->pixels[(size_t)row * CD_WIDTH + x];
        unsigned alpha = pixel >> 8;
        work->scan.columns.tone[x] += (pixel & 255) * alpha;
        work->scan.columns.weight[x] += alpha;
    }
    for (y = 0; y < CD_HEIGHT; ++y) {
        uint32_t light = 0, weight = 0;
        unsigned rows = (y + RADIUS < CD_HEIGHT ? y + RADIUS : CD_HEIGHT - 1) -
                        (y > RADIUS ? y - RADIUS : 0) + 1;
        unsigned k;
        for (k = 0; k < DIAMETER; ++k) {
            unsigned at = (CD_WIDTH + k - RADIUS) % CD_WIDTH;
            light += work->scan.columns.tone[at];
            weight += work->scan.columns.weight[at];
        }
        for (x = 0; x < CD_WIDTH; ++x) {
            unsigned mean = weight ? (light + weight / 2) / weight : 0;
            unsigned coverage = (weight + rows * DIAMETER / 2) / (rows * DIAMETER);
            unsigned remove = (x + CD_WIDTH - RADIUS) % CD_WIDTH;
            unsigned add = (x + RADIUS + 1) % CD_WIDTH;
            work->planes.local_light[(size_t)y * CD_WIDTH + x] =
                (uint16_t)(mean | (coverage << 8));
            light = light - work->scan.columns.tone[remove] + work->scan.columns.tone[add];
            weight = weight - work->scan.columns.weight[remove] + work->scan.columns.weight[add];
        }
        if (y + RADIUS + 1 < CD_HEIGHT) for (x = 0; x < CD_WIDTH; ++x) {
            unsigned pixel = bank->pixels[(size_t)(y + RADIUS + 1) * CD_WIDTH + x];
            unsigned alpha = pixel >> 8;
            work->scan.columns.tone[x] += (pixel & 255) * alpha;
            work->scan.columns.weight[x] += alpha;
        }
        if (y >= RADIUS) for (x = 0; x < CD_WIDTH; ++x) {
            unsigned pixel = bank->pixels[(size_t)(y - RADIUS) * CD_WIDTH + x];
            unsigned alpha = pixel >> 8;
            work->scan.columns.tone[x] -= (pixel & 255) * alpha;
            work->scan.columns.weight[x] -= alpha;
        }
    }



    memset(work->scan.caps, 0, sizeof(work->scan.caps));
    for (x = 0; x < CELLS; ++x) {
        unsigned pixel = bank->pixels[x], tone = pixel & 255;
        unsigned local = work->planes.local_light[x], mean = local & 255;
        unsigned discount = mean < 184 ? (184 - mean) * 9 / 10 : 0;
        if (discount > 31) discount = 31;
        if ((pixel >> 8) >= 230 && (tone >= 215 ||
            ((local >> 8) >= 216 && tone > mean + 10 && tone >= 214 - discount)))
            work->scan.caps[x >> 3] |= (uint8_t)(1u << (x & 7));
    }
    for (y = 0; y < CD_HEIGHT; ++y) for (x = 0; x < CD_WIDTH; ++x) {
        unsigned at = y * CD_WIDTH + x;
        unsigned neighbors[4], k;
        if ((bank->pixels[at] & 255) >= 215 ||
            !(work->scan.caps[at >> 3] & (1u << (at & 7)))) continue;
        neighbors[0] = y * CD_WIDTH + (x ? x - 1 : CD_WIDTH - 1);
        neighbors[1] = y * CD_WIDTH + (x + 1 < CD_WIDTH ? x + 1 : 0);
        neighbors[2] = y ? at - CD_WIDTH : at;
        neighbors[3] = y + 1 < CD_HEIGHT ? at + CD_WIDTH : at;
        for (k = 0; k < 4; ++k) {
            unsigned n = neighbors[k];
            if (n != at && (work->scan.caps[n >> 3] & (1u << (n & 7)))) {
                bank->pixels[at] = (uint16_t)((bank->pixels[at] & 0xff00u) | 232u);
                break;
            }
        }
    }
}

static int cd_bake_material(cd_bank *bank, uint32_t seed, cd_depth_profile depth,
                            const uint8_t *shape, cd_bake_stats *stats,
                            void *scratch, size_t scratch_bytes) {
    cd_workspace *work;
    cd_bake_stats measured;
    unsigned count, x, y, z;
    size_t i;
    double started;
    if (depth < CD_DEPTH_DEFAULT || depth > CD_DEPTH_NEAR ||
        !bank || !scratch || scratch_bytes < sizeof(*work) ||
        (uintptr_t)scratch % cd_bake_scratch_alignment() != 0 ||
        cd_memory_overlap(bank, sizeof(*bank), scratch, sizeof(*work)) ||
        (shape && (cd_memory_overlap(shape, CD_SHAPE_BYTES, scratch, sizeof(*work)) ||
                   cd_memory_overlap(shape, CD_SHAPE_BYTES, bank, sizeof(*bank)))) ||
        (stats && (cd_memory_overlap(stats, sizeof(*stats), scratch, sizeof(*work)) ||
                   cd_memory_overlap(stats, sizeof(*stats), bank, sizeof(*bank))))) return 0;
    work = (cd_workspace *)scratch;
    memset(&measured, 0, sizeof(measured));
    measured.authoring_scratch_bytes = sizeof(*work);
    started = cd_now();
    count = cd_make_kernels(work, seed, depth, shape);
    measured.medium_min_pixels = measured.fine_min_pixels = 100000;
    for (i = 0; i < count; ++i) {
        float diameter = (float)work->kernels[i].rx * (1024.0f / (32 * VX));
        if (work->kernels[i].strength == 204) {
            ++measured.medium_kernels;
            measured.medium_min_pixels = fminf(measured.medium_min_pixels, diameter);
            measured.medium_max_pixels = fmaxf(measured.medium_max_pixels, diameter);
        } else {
            ++measured.fine_kernels;
            measured.fine_min_pixels = fminf(measured.fine_min_pixels, diameter);
            measured.fine_max_pixels = fmaxf(measured.fine_max_pixels, diameter);
        }
    }
    if (!measured.fine_kernels) measured.fine_min_pixels = 0;
    for (i = 0; i < CD_PLANE; ++i) {
        work->transmission[i] = 1;
        work->radiance[i] = 0;
    }
    memset(work->planes.optical, 0, sizeof(work->planes.optical));
    for (i = 0; i < 256; ++i) work->view_alpha[i] = 1 - expf(-(float)i * (1.2f / 255));
    for (i = 0; i <= 256; ++i) {
        work->sunlight[i] = expf(-(float)i / 32);
    }
    measured.density_seconds = cd_now() - started;
    for (z = 0; z < VZ; ++z) {
        uint16_t *current = work->planes.optical[z & 1u];
        const uint16_t *previous = work->planes.optical[(z & 1u) ^ 1u];
        started = cd_now();
        cd_density_plane(work, count, z);
        if (shape) for (y = 0; y < VY; ++y) for (x = 0; x < VX; ++x) {
            i = (size_t)y * VX + x;
            work->scan.density[i] = (uint8_t)(work->scan.density[i] *
                cd_shape_sample(shape, (float)x + .5f, (float)y + .5f) + .5f);
        }
        measured.density_seconds += cd_now() - started;
        started = cd_now();
        for (y = 0; y < VY; ++y) for (x = 0; x < VX; ++x) {
            float incoming = z ? cd_optical_sample(previous,
                (float)x - 1.21f / 1.16f, (float)y + 1.43f / 1.16f) : 0;
            float delta, mid, sun, value, amount;
            unsigned index, code;
            i = (size_t)y * VX + x;


            delta = (float)work->scan.density[i] * (1.765f * 8192 / 255);
            current[i] = (uint16_t)cd_clamp(incoming + delta + .5f, 0, 65535);
            if (!work->scan.density[i] || work->transmission[i] < .003f) continue;
            mid = cd_clamp((incoming + delta * .5f) / 256, 0, 256);
            index = (unsigned)mid;
            code = index < 256 ? index + 1 : index;
            sun = cd_mix(work->sunlight[index], work->sunlight[code], mid - index);
            amount = work->view_alpha[work->scan.density[i]];
            value = .45f + sun * .55f;
            work->radiance[i] += work->transmission[i] * amount * value;
            work->transmission[i] *= 1 - amount;
        }
        measured.lighting_seconds += cd_now() - started;
    }
    started = cd_now();
    for (y = 0; y < CD_HEIGHT; ++y) for (x = 0; x < CD_WIDTH; ++x) {
        float px = ((float)x + .5f) * VX / CD_WIDTH - .5f;
        float py = ((float)y + .5f) * VY / CD_HEIGHT - .5f;
        float opacity = 1 - cd_float_sample(work->transmission, px, py);
        float radiance = cd_float_sample(work->radiance, px, py);
        float tone = opacity > .0001f ? radiance / opacity : 0;
        unsigned a = (unsigned)(cd_smooth(cd_clamp((opacity - .1f) / .55f, 0, 1)) * 255 + .5f);
        unsigned t = (unsigned)(cd_clamp(tone, 0, 1) * 255 + .5f);
        bank->pixels[(size_t)y * CD_WIDTH + x] = a ? (uint16_t)((a << 8) | t) : 0;
    }
    cd_interior_highlights(bank, work);
    measured.projection_seconds = cd_now() - started;
    bank->seed = seed;
    if (stats) *stats = measured;
    return 1;
}

int cd_bake_depth_with_scratch(cd_bank *bank, uint32_t seed, cd_depth_profile depth,
                               cd_bake_stats *stats, void *scratch, size_t scratch_bytes) {
    return cd_bake_material(bank, seed, depth, NULL, stats, scratch, scratch_bytes);
}

int cd_bake_shape_with_scratch(cd_bank *bank, uint32_t seed, cd_depth_profile depth,
                               const uint8_t *shape, cd_bake_stats *stats,
                               void *scratch, size_t scratch_bytes) {
    if (!shape) return 0;
    return cd_bake_material(bank, seed, depth, shape, stats, scratch, scratch_bytes);
}

int cd_bake_with_scratch(cd_bank *bank, uint32_t seed, cd_bake_stats *stats,
                         void *scratch, size_t scratch_bytes) {
    return cd_bake_depth_with_scratch(bank, seed, CD_DEPTH_DEFAULT, stats,
                                      scratch, scratch_bytes);
}

int cd_bake(cd_bank *bank, uint32_t seed, cd_bake_stats *stats) {
    void *scratch;
    int result;
    if (!bank) return 0;
    scratch = malloc(cd_bake_scratch_bytes());
    if (!scratch) return 0;
    result = cd_bake_with_scratch(bank, seed, stats, scratch, cd_bake_scratch_bytes());
    free(scratch);
    return result;
}

cd_style cd_style_default(void) {
    cd_style style = {{139,132,143}, {185,175,180}, {234,226,222}, 255, 6, CD_SAMPLE_CRISP, 0, 0, 0};
    return style;
}

int cd_motion_is_valid(const cd_motion *motion) {
    unsigned i;
    if (!motion) return 0;
    for (i = 0; i < CD_MOTION_NODES; ++i)
        if (!isfinite(motion->x[i]) || !isfinite(motion->y[i]) ||
            fabsf(motion->x[i]) > CD_MOTION_MAX_DISPLACEMENT ||
            fabsf(motion->y[i]) > CD_MOTION_MAX_DISPLACEMENT) return 0;
    return 1;
}

int cd_motion_update(cd_motion *motion, const float targets[CD_MOTION_NODES][2],
                     float seconds) {
    unsigned i;
    float blend;
    if (!targets || !cd_motion_is_valid(motion) || !isfinite(seconds) ||
        seconds < 0 || seconds > 3600) return 0;
    for (i = 0; i < CD_MOTION_NODES; ++i)
        if (!isfinite(targets[i][0]) || !isfinite(targets[i][1])) return 0;
    if (!seconds) return 1;
    blend = -expm1f(-seconds * .125f);
    for (i = 0; i < CD_MOTION_NODES; ++i) {
        float tx = cd_clamp(targets[i][0], -CD_MOTION_MAX_DISPLACEMENT, CD_MOTION_MAX_DISPLACEMENT);
        float ty = cd_clamp(targets[i][1], -CD_MOTION_MAX_DISPLACEMENT, CD_MOTION_MAX_DISPLACEMENT);
        motion->x[i] = cd_clamp(cd_mix(motion->x[i], tx, blend),
            -CD_MOTION_MAX_DISPLACEMENT, CD_MOTION_MAX_DISPLACEMENT);
        motion->y[i] = cd_clamp(cd_mix(motion->y[i], ty, blend),
            -CD_MOTION_MAX_DISPLACEMENT, CD_MOTION_MAX_DISPLACEMENT);
    }
    return 1;
}

void cd_palette(const cd_style *style, uint8_t palette[16][3]) {
    unsigned x, c;
    if (!style || !palette || style->bands < 2 || style->bands > 16) return;
    for (x = 0; x < style->bands; ++x) for (c = 0; c < 3; ++c) {
        float t = (float)x / (float)(style->bands - 1);
        float value = t < 0.5f ? cd_mix(style->shadow[c], style->middle[c], t * 2) :
            cd_mix(style->middle[c], style->highlight[c], (t - 0.5f) * 2);
        palette[x][c] = (uint8_t)(value + 0.5f);
    }
}

static void cd_render_material(const cd_bank *bank, const cd_style *style,
                                const cd_motion *motion, const uint8_t *light,
                                uint8_t *rgba, unsigned width, unsigned height, size_t stride) {
    unsigned x, y, c;
    uint8_t palette[16][3];
    uint8_t colors[256][3], flat[256], opacity[256];
    float ox, oy, highlight_start;
    if (!bank || !style || !rgba || !width || !height || width > 4096 || height > 4096 ||
        style->bands < 2 || style->bands > 16 || style->diagnostic > 2 ||
        style->sampling > CD_SAMPLE_NEAREST ||
        !isfinite(style->offset_x) || !isfinite(style->offset_y) ||
        fabsf(style->offset_x) > 100000 || fabsf(style->offset_y) > 100000 ||
        stride < (size_t)width * 4 ||
        (height > 1 && stride > (SIZE_MAX - (size_t)width * 4) / (height - 1)) ||
        (motion && !cd_motion_is_valid(motion))) return;
    if (motion) {
        for (x = 0; x < CD_MOTION_NODES; ++x)
            if (motion->x[x] != 0 || motion->y[x] != 0) break;
        if (x == CD_MOTION_NODES) motion = NULL;
    }
    if (!style->opacity) {
        for (y = 0; y < height; ++y) memset(rgba + (size_t)y * stride, 0, (size_t)width * 4);
        return;
    }
    ox = fmodf(style->offset_x, (float)CD_WIDTH);
    if (ox < 0) ox += CD_WIDTH;
    oy = cd_clamp(style->offset_y, -(float)CD_HEIGHT, (float)CD_HEIGHT);


    highlight_start = style->bands == 6 ? .84f : 1.0f;
    cd_palette(style, palette);
    for (x = 0; x < 256; ++x) {
        float tone = (float)x / 255;
        unsigned band = (unsigned)(tone * (style->bands - 1) + .5f);
        if (tone >= highlight_start) band = style->bands - 1;
        flat[x] = (uint8_t)(style->diagnostic == 1 ? 0 : style->diagnostic == 2 ? x : band);
        opacity[x] = (uint8_t)(((float)x / 255) * style->opacity + .5f);
        for (c = 0; c < 3; ++c) colors[x][c] = style->diagnostic == 1 ? 255 :
            style->diagnostic == 2 ? (uint8_t)x : palette[band][c];
    }
    for (y = 0; y < height; ++y) {
        float row_x[CD_MOTION_COLUMNS], row_y[CD_MOTION_COLUMNS];
        float base_y = cd_clamp(((float)(height - y - 1) + 0.5f) * CD_HEIGHT / height - 0.5f + oy, 0, CD_HEIGHT - 1);
        if (motion) {
            float gy = base_y * ((float)(CD_MOTION_ROWS - 1) / (CD_HEIGHT - 1));
            unsigned a = (unsigned)gy, b = a + 1 < CD_MOTION_ROWS ? a + 1 : a;
            float blend = cd_smooth(gy - a);
            for (c = 0; c < CD_MOTION_COLUMNS; ++c) {
                row_x[c] = cd_mix(motion->x[a * CD_MOTION_COLUMNS + c], motion->x[b * CD_MOTION_COLUMNS + c], blend);
                row_y[c] = cd_mix(motion->y[a * CD_MOTION_COLUMNS + c], motion->y[b * CD_MOTION_COLUMNS + c], blend);
            }
        }
        for (x = 0; x < width; ++x) {
            float px = ((float)x + 0.5f) * CD_WIDTH / width - 0.5f + ox;
            float py = base_y;
            if (px < 0) px += CD_WIDTH;
            if (px >= CD_WIDTH) px -= CD_WIDTH;
            if (motion) {
                float gx = px * ((float)CD_MOTION_COLUMNS / CD_WIDTH);
                unsigned a = (unsigned)gx, b = (a + 1) % CD_MOTION_COLUMNS;
                float blend = cd_smooth(gx - a);
                px += cd_mix(row_x[a], row_x[b], blend);
                py = cd_clamp(py + cd_mix(row_y[a], row_y[b], blend), 0, CD_HEIGHT - 1);
                if (px < 0) px += CD_WIDTH;
                if (px >= CD_WIDTH) px -= CD_WIDTH;
            }
            int ix = (int)px, iy = (int)py;
            float fx = px - ix, fy = py - iy, alpha = 0, tone = 0;
            unsigned tap, band;
            uint8_t *out = rgba + (size_t)y * stride + (size_t)x * 4;
            if (style->sampling == CD_SAMPLE_CRISP) {


                fx = cd_smooth(cd_clamp(fx * 2 - .5f, 0, 1));
                fy = cd_smooth(cd_clamp(fy * 2 - .5f, 0, 1));
            } else if (style->sampling == CD_SAMPLE_NEAREST) {
                fx = fx >= .5f ? 1 : 0;
                fy = fy >= .5f ? 1 : 0;
            }
            {
                unsigned jx = (unsigned)(ix + 1) % CD_WIDTH;
                unsigned jy = iy + 1 < (int)CD_HEIGHT ? (unsigned)(iy + 1) : (unsigned)iy;
                size_t at[4] = {(size_t)iy * CD_WIDTH + (unsigned)ix, (size_t)iy * CD_WIDTH + jx,
                    (size_t)jy * CD_WIDTH + (unsigned)ix, (size_t)jy * CD_WIDTH + jx};
                if ((fx == 0 || fx == 1) && (fy == 0 || fy == 1)) {
                    unsigned index = (fy == 1 ? 2 : 0) + (fx == 1 ? 1 : 0);
                    unsigned pixel = bank->pixels[at[index]];
                    unsigned code = light ? light[at[index]] : pixel & 255;
                    out[3] = opacity[pixel >> 8];
                    if (out[3]) memcpy(out, colors[code], 3);
                    else memset(out, 0, 4);
                    continue;
                }
                uint16_t packed[4] = {bank->pixels[at[0]], bank->pixels[at[1]],
                    bank->pixels[at[2]], bank->pixels[at[3]]};
                float weight[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
                if (!((packed[0] | packed[1] | packed[2] | packed[3]) >> 8)) {
                    memset(out, 0, 4); continue;
                }
                if ((packed[0] >> 8) == (packed[1] >> 8) &&
                    (packed[0] >> 8) == (packed[2] >> 8) &&
                    (packed[0] >> 8) == (packed[3] >> 8)) {
                    unsigned code[4];
                    for (tap = 0; tap < 4; ++tap)
                        code[tap] = light ? light[at[tap]] : packed[tap] & 255;
                    if (flat[code[0]] == flat[code[1]] && flat[code[0]] == flat[code[2]] &&
                        flat[code[0]] == flat[code[3]]) {
                        out[3] = opacity[packed[0] >> 8];
                        if (out[3]) memcpy(out, colors[code[0]], 3);
                        else memset(out, 0, 4);
                        continue;
                    }
                }
                for (tap = 0; tap < 4; ++tap) {
                    float coverage = (float)(packed[tap] >> 8) / 255;
                    alpha += weight[tap] * coverage;
                    if (light) tone += weight[tap] * coverage * (float)light[at[tap]] / 255;
                    else tone += weight[tap] * coverage * (float)(packed[tap] & 255) / 255;
                }
            }
            out[3] = (uint8_t)(alpha * style->opacity + 0.5f);
            if (!out[3]) { memset(out, 0, 4); continue; }
            tone /= alpha;
            band = (unsigned)(tone * (style->bands - 1) + 0.5f);
            if (tone >= highlight_start) band = style->bands - 1;
            for (c = 0; c < 3; ++c) out[c] = style->diagnostic == 1 ? 255 :
                style->diagnostic == 2 ? (uint8_t)(tone * 255 + 0.5f) :
                palette[band][c];
        }
    }
}

void cd_render_motion(const cd_bank *bank, const cd_style *style, const cd_motion *motion,
                      uint8_t *rgba, unsigned width, unsigned height, size_t stride) {
    cd_render_material(bank, style, motion, NULL, rgba, width, height, stride);
}




static float cd_legacy_volume_light(const uint16_t *row, const uint16_t *lower,
                                     const uint16_t *upper, unsigned x) {
    unsigned center = row[x], left = row[(x + CD_WIDTH - 8) % CD_WIDTH];
    unsigned right = row[(x + 8) % CD_WIDTH], down = lower[x], up = upper[x];
    unsigned weight = 4 * (center >> 8) + (left >> 8) + (right >> 8) +
                      (down >> 8) + (up >> 8);
    unsigned radiance = 4 * (center & 255) * (center >> 8) +
        (left & 255) * (left >> 8) + (right & 255) * (right >> 8) +
        (down & 255) * (down >> 8) + (up & 255) * (up >> 8);
    return weight ? (float)radiance / ((float)weight * 255) : 0;
}

static void cd_legacy_light(const cd_bank *bank, uint8_t light[CD_WIDTH * CD_HEIGHT]) {
    clr_relief relief;
    unsigned x, y;
    clr_prepare(&relief, bank->seed);



    for (y = 0; y < CD_HEIGHT; ++y) {
        const uint16_t *row = bank->pixels + (size_t)y * CD_WIDTH;
        const uint16_t *down = y > 0 ? row - CD_WIDTH : row;
        const uint16_t *up = y + 1 < CD_HEIGHT ? row + CD_WIDTH : row;
        const uint16_t *lower = bank->pixels + (size_t)(y > 8 ? y - 8 : 0) * CD_WIDTH;
        const uint16_t *upper = bank->pixels +
            (size_t)(y + 8 < CD_HEIGHT ? y + 8 : CD_HEIGHT - 1) * CD_WIDTH;
        for (x = 0; x < CD_WIDTH; ++x) {
            size_t i = (size_t)y * CD_WIDTH + x;
            float coverage = (float)(row[x] >> 8) / 255;
            if (coverage > 0) {
                unsigned left = (x + CD_WIDTH - 1) % CD_WIDTH, right = (x + 1) % CD_WIDTH;
                float gx = (float)((int)(row[right] >> 8) - (int)(row[left] >> 8)) / 255;
                float gy = (float)((int)(up[x] >> 8) - (int)(down[x] >> 8)) *
                            (64.0f / (72.0f * 255));
                float tone = clr_shade_grid(&relief, x, y, coverage, gx, gy);
                float volume = cd_legacy_volume_light(row, lower, upper, x);




                tone = .65f + 1.1f * (tone - .65f) + 1.2f * (volume - .635f);
                tone = cd_clamp(tone, .13f * cd_smooth(coverage), 1);
                light[i] = (uint8_t)(tone * 255 + .5f);
            } else light[i] = 0;
        }
    }
}

void cd_render_legacy_motion(const cd_bank *bank, const cd_style *style,
                              const cd_motion *motion,
                              uint8_t *rgba, unsigned width, unsigned height, size_t stride) {
    uint8_t light[CD_WIDTH * CD_HEIGHT];
    if (!bank) return;
    if (style && !style->opacity) {
        cd_render_material(bank, style, motion, NULL, rgba, width, height, stride);
        return;
    }
    cd_legacy_light(bank, light);
    cd_render_material(bank, style, motion, light, rgba, width, height, stride);
}

int cd_render_cache(const cd_bank *bank, int legacy, uint8_t *rgba) {
    uint8_t light[CD_WIDTH * CD_HEIGHT];
    size_t i;
    if (!bank || !rgba) return 0;
    if (legacy) cd_legacy_light(bank, light);
    for (i = 0; i < CD_WIDTH * CD_HEIGHT; ++i) {
        rgba[i * 4] = legacy ? light[i] : (uint8_t)bank->pixels[i];
        rgba[i * 4 + 1] = (uint8_t)(bank->pixels[i] >> 8);
        rgba[i * 4 + 2] = 0;
        rgba[i * 4 + 3] = 255;
    }
    return 1;
}

void cd_render(const cd_bank *bank, const cd_style *style, uint8_t *rgba,
               unsigned width, unsigned height, size_t stride) {
    cd_render_motion(bank, style, NULL, rgba, width, height, stride);
}
