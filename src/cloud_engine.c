#include "cloud_engine.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CE_TILE_X 256u
#define CE_TILE_Y 128u
#define CE_FIELDS 8u
#define CE_MAX_SCALAR 8.0f

struct ce_world {
    ce_config config;
    ce_stats stats;
    size_t bytes;
    void *allocation;
    double accumulator;
    float drift_x, drift_y, wind_x, wind_y, wind_shear;
    float *u, *v, *temperature, *vapor, *cloud;
    float *scratch0, *scratch1, *pressure;
    uint16_t billows[CE_TILE_X * CE_TILE_Y];
};

static float ce_clamp(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static float ce_mix(float a, float b, float t) { return a + (b - a) * t; }
static float ce_smooth(float t) { return t * t * (3.0f - 2.0f * t); }
static int ce_finite(float x) { return isfinite(x) != 0; }

static uint32_t ce_hash(uint32_t x) {
    x ^= x >> 16; x *= UINT32_C(0x7feb352d);
    x ^= x >> 15; x *= UINT32_C(0x846ca68b);
    return x ^ (x >> 16);
}

static float ce_random(uint32_t x) {
    return (float)(ce_hash(x) >> 8) * (1.0f / 16777216.0f);
}


static float ce_wrap(float x, float period) {
    float r;
    if (x >= 0.0f && x < period) return x;
    if (x >= period && x < period * 2.0f) return x - period;
    if (x < 0.0f && x >= -period) {
        r = x + period;
        return r >= period ? 0.0f : r;
    }
    r = fmodf(x, period);
    if (r < 0.0f) r += period;
    return r >= period ? 0.0f : r;
}

static int ce_config_valid(const ce_config *c) {
    if (!c || c->width < 8 || c->width > 1024 || c->height < 8 ||
        c->height > 1024 || c->pressure_iterations < 1 ||
        c->pressure_iterations > 80 || c->max_substeps < 1 ||
        c->max_substeps > 32) return 0;
#define CE_RANGE(member, lo, hi) \
    if (!ce_finite(c->member) || c->member < (lo) || c->member > (hi)) return 0
    CE_RANGE(cell_size, 0.001f, 1000.0f);
    CE_RANGE(fixed_dt, 0.001f, 1.0f);
    CE_RANGE(wind_x, -100000.0f, 100000.0f);
    CE_RANGE(wind_y, -100000.0f, 100000.0f);
    CE_RANGE(buoyancy, 0.0f, 1000.0f);
    CE_RANGE(latent_heat, 0.0f, 10.0f);
    CE_RANGE(cooling, 0.0f, 1000.0f);
    CE_RANGE(condensation_rate, 0.0f, 1000.0f);
    CE_RANGE(evaporation_rate, 0.0f, 1000.0f);
    CE_RANGE(velocity_damping, 0.0f, 1000.0f);
    CE_RANGE(condensate_fall, 0.0f, 100000.0f);
    CE_RANGE(coverage, 0.0f, 1.0f);
#undef CE_RANGE
    return 1;
}

ce_config ce_config_default(void) {
    ce_config c;
    memset(&c, 0, sizeof(c));
    c.width = 128; c.height = 72; c.seed = 7;
    c.pressure_iterations = 12; c.max_substeps = 4;
    c.cell_size = 1.0f; c.fixed_dt = 1.0f / 30.0f;
    c.wind_x = 1.6f; c.wind_y = 0.0f;
    c.buoyancy = 0.65f; c.latent_heat = 0.18f;
    c.cooling = 0.055f; c.condensation_rate = 1.8f;
    c.evaporation_rate = 0.14f; c.velocity_damping = 0.08f;
    c.condensate_fall = 0.035f; c.coverage = 0.68f;
    return c;
}

ce_render_style ce_render_style_default(void) {
    ce_render_style s;
    static const uint8_t colors[5][3] = {
        {100, 115, 132}, {27, 43, 60}, {139, 134, 145},
        {181, 173, 180}, {232, 225, 222}
    };
    memset(&s, 0, sizeof(s));
    memcpy(s.sky_bottom, colors[0], 3); memcpy(s.sky_top, colors[1], 3);
    memcpy(s.shadow, colors[2], 3); memcpy(s.midtone, colors[3], 3);
    memcpy(s.highlight, colors[4], 3);
    s.bands = 5; s.exposure = 1.0f; s.detail = 0.8f;
    s.light_x = -0.6f; s.light_y = 0.65f; s.light_z = 0.65f;
    return s;
}

size_t ce_memory_alignment(void) {
    struct ce_alignment_probe { char c; struct ce_world world; };
    return offsetof(struct ce_alignment_probe, world);
}

size_t ce_memory_required(const ce_config *config) {
    size_t cells, bytes;
    if (!ce_config_valid(config)) return 0;
    cells = (size_t)config->width * config->height;
    if (cells > (SIZE_MAX - sizeof(ce_world)) / (CE_FIELDS * sizeof(float)))
        return 0;
    bytes = sizeof(ce_world) + cells * CE_FIELDS * sizeof(float);
    return bytes;
}



static float ce_relief_noise(float x, float y, uint32_t cells, uint32_t seed) {
    float px = x * ((float)cells / 128.0f), py = y * ((float)cells / 128.0f);
    int ix = (int)floorf(px), iy = (int)floorf(py);
    uint32_t mask = cells - 1u;
    uint32_t x0 = (uint32_t)ix & mask, x1 = (x0 + 1u) & mask;
    uint32_t y0 = (uint32_t)iy & mask, y1 = (y0 + 1u) & mask;
    float fx = ce_smooth(px - (float)ix), fy = ce_smooth(py - (float)iy);
    float a = ce_random(seed ^ (x0 + y0 * cells) * UINT32_C(0x9e3779b9));
    float b = ce_random(seed ^ (x1 + y0 * cells) * UINT32_C(0x9e3779b9));
    float c = ce_random(seed ^ (x0 + y1 * cells) * UINT32_C(0x9e3779b9));
    float d = ce_random(seed ^ (x1 + y1 * cells) * UINT32_C(0x9e3779b9));
    return ce_mix(ce_mix(a, b, fx), ce_mix(c, d, fx), fy);
}



static uint16_t ce_paint_pack(float nx, float ny, float bias) {
    unsigned x = (unsigned)ce_clamp(nx * 15.0f + 15.5f, 0, 30);
    unsigned y = (unsigned)ce_clamp(ny * 15.0f + 15.5f, 0, 30);
    unsigned b = (unsigned)ce_clamp((bias - 0.04f) * 300.0f + 0.5f, 0, 63);
    return (uint16_t)(x | (y << 5) | (b << 10));
}

static void ce_paint_decode(unsigned code, float *nx, float *ny, float *nz) {
    float x = ((float)(code & 31u) - 15.0f) / 15.0f;
    float y = ((float)((code >> 5) & 31u) - 15.0f) / 15.0f;
    float radius = x * x + y * y;
    if (radius > 1) {
        float inverse = 1.0f / sqrtf(radius);
        *nx = x * inverse; *ny = y * inverse; *nz = 0;
    } else {
        *nx = x; *ny = y; *nz = sqrtf(1 - radius);
    }
}

static float ce_paint_proxy(uint16_t packed) {
    float nx, ny, nz;
    ce_paint_decode(packed & 1023u, &nx, &ny, &nz);
    return ce_clamp(0.04f + (float)(packed >> 10) / 300.0f +
        0.68f * ce_clamp(-nx * 0.546f + ny * 0.592f + nz * 0.592f, 0, 1), 0, 1);
}

static void ce_paint_sample(const ce_world *w, float x, float y,
                            const float *light, const float *cover,
                            float *irradiance, float *coverage, float *bias) {
    uint32_t ix, iy, jx, jy;
    uint16_t p[4];
    float fx, fy;
    x *= 2;
    ix = (uint32_t)x; iy = (uint32_t)y;
    fx = x - (float)ix; fy = y - (float)iy;
    ix &= CE_TILE_X - 1u; iy &= CE_TILE_Y - 1u;
    jx = (ix + 1u) & (CE_TILE_X - 1u); jy = (iy + 1u) & (CE_TILE_Y - 1u);
    p[0] = w->billows[iy * CE_TILE_X + ix]; p[1] = w->billows[iy * CE_TILE_X + jx];
    p[2] = w->billows[jy * CE_TILE_X + ix]; p[3] = w->billows[jy * CE_TILE_X + jx];
    *irradiance = ce_mix(ce_mix(light[p[0] & 1023u], light[p[1] & 1023u], fx),
                         ce_mix(light[p[2] & 1023u], light[p[3] & 1023u], fx), fy);
    *coverage = ce_mix(ce_mix(cover[p[0] & 1023u], cover[p[1] & 1023u], fx),
                       ce_mix(cover[p[2] & 1023u], cover[p[3] & 1023u], fx), fy);
    *bias = 0.04f + ce_mix(ce_mix((float)(p[0] >> 10), (float)(p[1] >> 10), fx),
                           ce_mix((float)(p[2] >> 10), (float)(p[3] >> 10), fx), fy) / 300.0f;
}

typedef struct ce_surface_lobe {
    float x, y, radius_x, radius_y, z, radius_z, bias;
    float axis_x, axis_y, axis_z, roundness;
} ce_surface_lobe;



static void ce_surface_normal(const ce_surface_lobe *lobe, float dx, float dy,
                               float dz, float *nx, float *ny, float *nz) {
    float ux = lobe->axis_z, uz = -lobe->axis_x;
    float inverse = 1.0f / sqrtf(ux * ux + uz * uz + 0.000001f);
    float vx, vy, vz, x, y, z;
    ux *= inverse; uz *= inverse;
    vx = lobe->axis_y * uz;
    vy = lobe->axis_z * ux - lobe->axis_x * uz;
    vz = -lobe->axis_y * ux;
    x = ux * dx + vx * dy + lobe->axis_x * dz;
    y = vy * dy + lobe->axis_y * dz;
    z = uz * dx + vz * dy + lobe->axis_z * dz;
    x = ce_mix(lobe->axis_x, x, lobe->roundness);
    y = ce_mix(lobe->axis_y, y, lobe->roundness);
    z = fmaxf(ce_mix(lobe->axis_z, z, lobe->roundness), 0.05f);
    inverse = 1.0f / sqrtf(x * x + y * y + z * z);
    *nx = x * inverse; *ny = y * inverse; *nz = z * inverse;
}




static void ce_make_billows(ce_world *w, uint32_t seed) {
    enum { ROOTS = 64, MEDIUM = 256, TOTAL = 1088, STRIP_ROWS = 16 };
    ce_surface_lobe lobes[TOTAL];
    uint16_t depth[CE_TILE_X * STRIP_ROWS];
    int8_t warp_x[CE_TILE_X * STRIP_ROWS], warp_y[CE_TILE_X * STRIP_ROWS];
    float aspect = ce_clamp((float)w->config.width / (float)w->config.height, 0.75f, 2.0f);
    uint32_t k, strip, x, y;
    for (k = 0; k < TOTAL; ++k) {
        ce_surface_lobe *lobe = &lobes[k];
        uint32_t h = ce_hash(seed ^ (k + 31u) * UINT32_C(0x85ebca6b));
        memset(lobe, 0, sizeof(*lobe));
        if (k < ROOTS) {
            lobe->x = ce_random(h) * 128; lobe->y = ce_random(h + 1u) * 128;
            lobe->radius_x = 4.0f + ce_random(h + 2u) * 7.5f;
            lobe->radius_y = lobe->radius_x * aspect * (0.85f + ce_random(h + 3u) * 0.25f);
            lobe->z = ce_random(h + 4u) * 2.0f;
            lobe->radius_z = lobe->radius_x * (0.7f + ce_random(h + 5u) * 0.25f);
            lobe->bias = 0.12f + ce_random(h + 6u) * 0.10f;
            lobe->axis_z = 1;

            lobe->roundness = 0.75f;
        } else {
            int micro = k >= ROOTS + MEDIUM;
            uint32_t mother_index = micro ? ROOTS + (k - ROOTS - MEDIUM) % MEDIUM :
                                            (k - ROOTS) % ROOTS;
            uint32_t root_index = mother_index < ROOTS ? mother_index :
                                                     (mother_index - ROOTS) % ROOTS;
            const ce_surface_lobe *mother = &lobes[mother_index];
            float angle, distance, dx, dy, dz, size;
            if (mother->radius_x <= 0 ||
                (lobes[root_index].bias < 0.145f && ce_random(h + 8u) < 0.75f)) continue;
            angle = ce_random(h) * 6.28318530718f;
            distance = 0.12f + ce_random(h + 1u) * 0.78f;
            dx = cosf(angle) * distance; dy = sinf(angle) * distance;
            dz = sqrtf(1 - distance * distance);
            size = micro ? 0.30f + ce_random(h + 2u) * 0.24f :
                           0.28f + ce_random(h + 2u) * 0.25f;
            lobe->x = ce_wrap(mother->x + dx * mother->radius_x, 128);
            lobe->y = ce_wrap(mother->y + dy * mother->radius_y, 128);
            lobe->radius_x = fmaxf(micro ? 0.80f : 1.8f, mother->radius_x * size);
            lobe->radius_y = lobe->radius_x * aspect * (0.86f + ce_random(h + 3u) * 0.23f);
            lobe->radius_z = mother->radius_z * lobe->radius_x / mother->radius_x;
            lobe->z = mother->z + mother->radius_z * dz -
                      lobe->radius_z * (0.40f + ce_random(h + 4u) * 0.22f);
            lobe->bias = ce_clamp(mother->bias + (ce_random(h + 6u) - 0.5f) * 0.035f, 0.08f, 0.25f);
            ce_surface_normal(mother, dx, dy, dz, &lobe->axis_x, &lobe->axis_y, &lobe->axis_z);
            lobe->roundness = micro ? 0.85f : 0.80f;
        }
    }
    for (strip = 0; strip < CE_TILE_Y; strip += STRIP_ROWS) {
        for (y = 0; y < STRIP_ROWS; ++y) for (x = 0; x < CE_TILE_X; ++x) {
            size_t i = y * CE_TILE_X + x;
            float px = (float)x * 0.5f, py = (float)(strip + y);
            float n = ce_relief_noise(px, py, 8, seed + 81u);
            warp_x[i] = (int8_t)((ce_relief_noise(px, py, 16, seed + 3u) - 0.5f) * 115.2f);
            warp_y[i] = (int8_t)((ce_relief_noise(px, py, 16, seed + 7u) - 0.5f) * 115.2f);
            depth[i] = 0;
            w->billows[(strip + y) * CE_TILE_X + x] = ce_paint_pack(0, 0, 0.12f + n * 0.08f);
        }
        for (k = 0; k < TOTAL; ++k) {
            const ce_surface_lobe *lobe = &lobes[k];
            int ix, iy, left, right, bottom, top;
            float warp_scale;
            if (lobe->radius_x <= 0) continue;
            warp_scale = fminf(lobe->radius_x / 12.0f, 1);
            if (k >= ROOTS + MEDIUM) warp_scale *= 0.4f;
            left = (int)floorf((lobe->x - lobe->radius_x - 2) * 2);
            right = (int)ceilf((lobe->x + lobe->radius_x + 2) * 2);
            bottom = (int)floorf(lobe->y - lobe->radius_y - 2);
            top = (int)ceilf(lobe->y + lobe->radius_y + 2);
            for (iy = bottom; iy <= top; ++iy) {
                uint32_t yy = (uint32_t)iy & (CE_TILE_Y - 1u);
                if (yy < strip || yy >= strip + STRIP_ROWS) continue;
                for (ix = left; ix <= right; ++ix) {
                    uint32_t xx = (uint32_t)ix & (CE_TILE_X - 1u);
                    size_t i = (yy - strip) * CE_TILE_X + xx;
                    float dx = ((float)ix * 0.5f - lobe->x +
                                warp_x[i] * (warp_scale / 32.0f)) / lobe->radius_x;
                    float dy = ((float)iy - lobe->y +
                                warp_y[i] * (warp_scale / 32.0f)) / lobe->radius_y;
                    float q = 1 - dx * dx - dy * dy, z, score, nx, ny, nz, bias;
                    uint16_t score_fixed;
                    if (q <= 0) continue;
                    z = sqrtf(q);
                    score = lobe->z + lobe->radius_z * z;
                    score_fixed = (uint16_t)ce_clamp(score * 2048.0f + 0.5f, 0, 65535);
                    if (score_fixed < depth[i]) continue;
                    depth[i] = score_fixed;
                    ce_surface_normal(lobe, dx, dy, z, &nx, &ny, &nz);
                    bias = lobe->bias + (ce_relief_noise((float)xx * 0.5f,
                        (float)yy, 16, seed + 91u) - 0.5f) * 0.025f;
                    w->billows[yy * CE_TILE_X + xx] = ce_paint_pack(nx, ny, bias);
                }
            }
        }
    }
}




static float ce_tile(const ce_world *w, float x, float y, float *gx, float *gy) {
    uint32_t ix, iy, jx, jy;
    int sx, sy;
    float fx, fy, a, b, c, d;
    x *= 2;
    sx = (int)x; sy = (int)y;
    if (x < (float)sx) --sx;
    if (y < (float)sy) --sy;
    fx = x - (float)sx; fy = y - (float)sy;
    ix = (uint32_t)sx & (CE_TILE_X - 1u); iy = (uint32_t)sy & (CE_TILE_Y - 1u);
    jx = (ix + 1u) & (CE_TILE_X - 1u); jy = (iy + 1u) & (CE_TILE_Y - 1u);
    a = ce_paint_proxy(w->billows[iy * CE_TILE_X + ix]);
    b = ce_paint_proxy(w->billows[iy * CE_TILE_X + jx]);
    c = ce_paint_proxy(w->billows[jy * CE_TILE_X + ix]);
    d = ce_paint_proxy(w->billows[jy * CE_TILE_X + jx]);
    if (gx) {
        uint32_t left = (ix - 1u) & (CE_TILE_X - 1u), right = (jx + 1u) & (CE_TILE_X - 1u);
        float da = b - ce_paint_proxy(w->billows[iy * CE_TILE_X + left]);
        float db = ce_paint_proxy(w->billows[iy * CE_TILE_X + right]) - a;
        float dc = d - ce_paint_proxy(w->billows[jy * CE_TILE_X + left]);
        float dd = ce_paint_proxy(w->billows[jy * CE_TILE_X + right]) - c;
        *gx = ce_mix(ce_mix(da, db, fx), ce_mix(dc, dd, fx), fy);
    }
    if (gy) {
        uint32_t down = (iy - 1u) & (CE_TILE_Y - 1u), up = (jy + 1u) & (CE_TILE_Y - 1u);
        float da = c - ce_paint_proxy(w->billows[down * CE_TILE_X + ix]);
        float db = d - ce_paint_proxy(w->billows[down * CE_TILE_X + jx]);
        float dc = ce_paint_proxy(w->billows[up * CE_TILE_X + ix]) - a;
        float dd = ce_paint_proxy(w->billows[up * CE_TILE_X + jx]) - b;
        *gy = ce_mix(ce_mix(da, db, fx), ce_mix(dc, dd, fx), fy) * 0.5f;
    }
    return ce_mix(ce_mix(a, b, fx), ce_mix(c, d, fx), fy);
}

static float ce_field(const ce_world *w, const float *field, float x, float y,
                      float *gx, float *gy) {
    uint32_t ix, iy, jx, jy, width = w->config.width;
    float fx, fy, a, b, c, d;
    x = ce_wrap(x, (float)width);
    y = ce_clamp(y, 0.0f, (float)(w->config.height - 1));
    ix = (uint32_t)x; iy = (uint32_t)y;
    jx = ix + 1 == width ? 0 : ix + 1;
    jy = iy + 1 == w->config.height ? iy : iy + 1;
    fx = x - (float)ix; fy = y - (float)iy;
    a = field[(size_t)iy * width + ix]; b = field[(size_t)iy * width + jx];
    c = field[(size_t)jy * width + ix]; d = field[(size_t)jy * width + jx];



    if (gx) {
        uint32_t left = ix ? ix - 1 : width - 1;
        uint32_t right = jx + 1 == width ? 0 : jx + 1;
        float da = b - field[(size_t)iy * width + left];
        float db = field[(size_t)iy * width + right] - a;
        float dc = d - field[(size_t)jy * width + left];
        float dd = field[(size_t)jy * width + right] - c;
        *gx = ce_mix(ce_mix(da, db, fx), ce_mix(dc, dd, fx), fy) * 0.5f;
    }
    if (gy) {
        uint32_t down = iy ? iy - 1 : iy;
        uint32_t up = jy + 1 == w->config.height ? jy : jy + 1;
        float da = c - field[(size_t)down * width + ix];
        float db = d - field[(size_t)down * width + jx];
        float dc = field[(size_t)up * width + ix] - a;
        float dd = field[(size_t)up * width + jx] - b;
        *gy = ce_mix(ce_mix(da, db, fx), ce_mix(dc, dd, fx), fy) * 0.5f;
    }
    return ce_mix(ce_mix(a, b, fx), ce_mix(c, d, fx), fy);
}

static float ce_saturation(float temperature, float altitude) {


    return ce_clamp(0.72f - 0.24f * altitude + 0.28f * temperature, 0.08f, 2.0f);
}

typedef struct ce_shape_lobe {
    float x, y, inverse_x, inverse_y, depth;
} ce_shape_lobe;

static ce_shape_lobe ce_shape_ellipse(float x, float y, float rx, float ry) {
    ce_shape_lobe lobe;
    lobe.x = ce_wrap(x, 1.0f); lobe.y = y;
    lobe.inverse_x = 1.0f / rx; lobe.inverse_y = 1.0f / ry;
    lobe.depth = fminf(rx, ry);
    return lobe;
}

static float ce_shape_distance(const ce_shape_lobe *lobe, float x, float y) {
    float dx = fabsf(x - lobe->x);
    float dy = (y - lobe->y) * lobe->inverse_y;
    if (dx > 0.5f) dx = 1.0f - dx;
    dx *= lobe->inverse_x;
    return (1.0f - dx * dx - dy * dy) * lobe->depth;
}

void ce_reset(ce_world *w, uint32_t seed) {
    uint32_t x, y, k, count = 0;
    ce_shape_lobe lobes[70];
    float anchors[4];
    float coverage, rise, aspect, initial_max_sq = 0;
    if (!w) return;
    w->config.seed = seed;
    memset(&w->stats, 0, sizeof(w->stats));
    w->accumulator = 0; w->drift_x = 0; w->drift_y = 0;
    w->wind_x = w->config.wind_x; w->wind_y = w->config.wind_y;
    w->wind_shear = 0;
    coverage = w->config.coverage;
    rise = (coverage - 0.68f) * 0.65f;
    aspect = ce_clamp((float)w->config.width / (float)w->config.height, 0.75f, 2.5f);
    ce_make_billows(w, seed);


    for (k = 0; k < 4; ++k) {
        uint32_t h = ce_hash(seed ^ (k + 1u) * UINT32_C(0x9e3779b9));
        uint32_t attempt, j;
        float cx = ce_random(h), base, top, lean, head_x, head_y, rx, ry;
        for (attempt = 0; attempt < 12; ++attempt) {
            int separated = 1;
            for (j = 0; j < k; ++j) {
                float separation = fabsf(cx - anchors[j]);
                separation = fminf(separation, 1.0f - separation);
                if (separation < 0.14f) separated = 0;
            }
            if (separated) break;
            cx = ce_random(h + 103u + attempt);
        }
        anchors[k] = cx;
        base = 0.10f + 0.06f * ce_random(h + 1u) + rise;
        top = 0.43f + 0.39f * ce_random(h + 2u) + rise;
        if (k == 0) top = fmaxf(top, 0.79f + rise);
        if (k == 1) top = fminf(top, 0.54f + rise);
        lean = (ce_random(h + 3u) - 0.5f) * 0.18f;
        rx = 0.085f + 0.065f * ce_random(h + 4u);
        ry = 0.095f + 0.055f * ce_random(h + 5u);
        head_x = cx + lean;
        head_y = top - ry;
        lobes[count++] = ce_shape_ellipse(cx + lean * 0.35f,
            base + (top - base) * 0.40f,
            rx * (1.08f + 0.36f * ce_random(h + 6u)), (top - base) * 0.55f);
        lobes[count++] = ce_shape_ellipse(head_x, head_y, rx, ry);
        for (j = 0; j < 8; ++j) {
            uint32_t child = h + 17u + j * 11u;
            float angle = ce_random(child) * 3.14159265359f;
            float child_rx = rx * (0.18f + 0.14f * ce_random(child + 1u));
            float child_ry = child_rx * aspect * (0.65f + 0.45f * ce_random(child + 2u));
            lobes[count++] = ce_shape_ellipse(
                head_x + cosf(angle) * rx * (0.90f + 0.16f * ce_random(child + 3u)),
                head_y + sinf(angle) * ry * (0.90f + 0.16f * ce_random(child + 4u)),
                child_rx, child_ry);
        }
        for (j = 0; j < 6; ++j) {
            uint32_t child = h + 173u + j * 13u;
            float level = 0.15f + 0.67f * ce_random(child);
            float child_rx = 0.025f + rx * (0.15f + 0.35f * ce_random(child + 1u));
            float side = ce_random(child + 2u) < 0.5f ? -1.0f : 1.0f;
            lobes[count++] = ce_shape_ellipse(
                cx + lean * level + side * rx * (0.55f + 0.35f * ce_random(child + 3u)),
                base + (top - base) * level,
                child_rx, child_rx * aspect * (0.8f + 0.55f * ce_random(child + 4u)));
        }
    }
    for (k = 0; k < 6; ++k) {
        uint32_t h = ce_hash(seed + 947u + k * 37u);
        lobes[count++] = ce_shape_ellipse(ce_random(h),
            0.18f + 0.10f * ce_random(h + 1u) + rise,
            0.11f + 0.15f * ce_random(h + 2u),
            0.15f + 0.10f * ce_random(h + 3u));
    }
    for (y = 0; y < w->config.height; ++y) for (x = 0; x < w->config.width; ++x) {
        size_t i = (size_t)y * w->config.width + x;
        float px = ((float)x + 0.5f) / (float)w->config.width;
        float py = ((float)y + 0.5f) / (float)w->config.height;
        float envelope = 0.10f + coverage * 0.18f + rise * 0.35f - py;
        float curl_x, curl_y;
        float lobe = ce_tile(w, px * 128.0f, py * 128.0f, &curl_x, &curl_y);
        float density;
        for (k = 0; k < count; ++k) {
            float dome = ce_shape_distance(&lobes[k], px, py);
            if (dome > envelope) envelope = dome;
        }
        density = coverage == 0 ? 0 : ce_clamp((envelope + (lobe - 0.55f) * 0.014f) * 10.0f, 0, 2);
        w->cloud[i] = density;
        w->temperature[i] = density * 0.035f;
        w->vapor[i] = ce_saturation(w->temperature[i], py) * (density > 0 ? 1.0f : 0.84f);


        w->u[i] = ce_clamp(w->config.wind_x + curl_y * (coverage > 0 ? 1.0f : 0.0f) * w->config.cell_size *
                          (128.0f / (float)w->config.height),
                          -2 * w->config.cell_size / w->config.fixed_dt,
                                                   2 * w->config.cell_size / w->config.fixed_dt);
        w->v[i] = (y == 0 || y + 1 == w->config.height) ? 0 :
            ce_clamp(w->config.wind_y - curl_x * (coverage > 0 ? 1.0f : 0.0f) * w->config.cell_size *
                     (128.0f / (float)w->config.width),
                     -2 * w->config.cell_size / w->config.fixed_dt,
                                       2 * w->config.cell_size / w->config.fixed_dt);
        initial_max_sq = fmaxf(initial_max_sq, w->u[i] * w->u[i] + w->v[i] * w->v[i]);
        w->scratch0[i] = 0; w->scratch1[i] = 0;
        w->pressure[i] = 0;
        w->stats.mean_condensate += density;
    }
    w->stats.mean_condensate /= (float)(w->config.width * w->config.height);
    w->stats.max_speed = sqrtf(initial_max_sq);
}

ce_result ce_seed_cloud_mask(ce_world *w, const uint8_t *mask,
                             uint32_t width, uint32_t height, size_t stride,
                             float offset_x, float offset_y) {
    uint32_t x, y;
    uintptr_t a = (uintptr_t)w, b = (uintptr_t)mask;
    size_t mask_bytes;
    float total = 0;
    if (!w || !mask || !width || width > 4096 || !height || height > 4096 ||
        stride < width || (height > 1 && stride > (SIZE_MAX - width) / (height - 1)) ||
        !ce_finite(offset_x) || !ce_finite(offset_y) ||
        fabsf(offset_x) > 100000 || fabsf(offset_y) > 100000) return CE_INVALID_ARGUMENT;
    mask_bytes = (size_t)(height - 1) * stride + width;
    if (a <= b ? b - a < w->bytes : a - b < mask_bytes) return CE_INVALID_ARGUMENT;
    for (y = 0; y < w->config.height; ++y) for (x = 0; x < w->config.width; ++x) {
        float px = ce_wrap(((float)x + .5f) / w->config.width + offset_x, 1) * width - .5f;
        float py = ce_clamp((((float)y + .5f) / w->config.height + offset_y) * height - .5f, 0, (float)(height - 1));
        int ix = (int)floorf(px);
        unsigned iy = (unsigned)py, left = ix < 0 ? width - 1 : (unsigned)ix;
        unsigned right = left + 1 < width ? left + 1 : 0;
        unsigned upper = iy + 1 < height ? iy + 1 : iy;
        float value = ce_mix(ce_mix(mask[(size_t)iy * stride + left], mask[(size_t)iy * stride + right], px - ix),
            ce_mix(mask[(size_t)upper * stride + left], mask[(size_t)upper * stride + right], px - ix), py - iy) / 255;
        float density = value * w->config.coverage * 2;
        size_t i = (size_t)y * w->config.width + x;
        w->cloud[i] = density;
        w->temperature[i] = density * .035f;
        w->vapor[i] = ce_saturation(w->temperature[i], ((float)y + .5f) / w->config.height) *
            (density > 0 ? 1 : .84f);
        total += density;
    }
    w->stats.mean_condensate = total / ((float)w->config.width * w->config.height);
    return CE_OK;
}

ce_world *ce_init(void *memory, size_t bytes, const ce_config *config) {
    ce_world *w;
    float *p;
    size_t required = ce_memory_required(config), cells;
    if (!required || !memory || bytes < required ||
        (uintptr_t)memory % ce_memory_alignment() != 0) return NULL;
    w = (ce_world *)memory;
    memset(w, 0, sizeof(*w));
    w->config = *config; w->bytes = required;
    cells = (size_t)config->width * config->height;
    p = (float *)(w + 1);
#define CE_BIND(member) w->member = p; p += cells
    CE_BIND(u); CE_BIND(v); CE_BIND(temperature); CE_BIND(vapor); CE_BIND(cloud);
    CE_BIND(scratch0); CE_BIND(scratch1); CE_BIND(pressure);
#undef CE_BIND
    ce_reset(w, config->seed);
    return w;
}

ce_world *ce_create(const ce_config *config) {
    size_t bytes = ce_memory_required(config);
    void *memory;
    ce_world *w;
    if (!bytes) return NULL;
    memory = malloc(bytes);
    if (!memory) return NULL;
    w = ce_init(memory, bytes, config);
    if (!w) { free(memory); return NULL; }
    w->allocation = memory;
    return w;
}

ce_world *ce_clone(const ce_world *source) {
    ce_world *copy;
    if (!source) return NULL;
    copy = (ce_world *)malloc(source->bytes);
    if (!copy) return NULL;
    memcpy(copy, source, source->bytes);


#define CE_REBASE(member) \
    copy->member = (float *)((unsigned char *)copy + \
        ((const unsigned char *)source->member - (const unsigned char *)source))
    CE_REBASE(u); CE_REBASE(v); CE_REBASE(temperature); CE_REBASE(vapor);
    CE_REBASE(cloud); CE_REBASE(scratch0); CE_REBASE(scratch1); CE_REBASE(pressure);
#undef CE_REBASE
    copy->allocation = copy;
    return copy;
}

void ce_destroy(ce_world *w) { if (w && w->allocation) free(w->allocation); }
size_t ce_memory_bytes(const ce_world *w) { return w ? w->bytes : 0; }

ce_result ce_get_config(const ce_world *w, ce_config *configuration) {
    if (!w || !configuration) return CE_INVALID_ARGUMENT;
    *configuration = w->config;
    return CE_OK;
}

void ce_set_wind(ce_world *w, float x, float y) {
    if (!w || !ce_finite(x) || !ce_finite(y)) return;
    w->wind_x = ce_clamp(x, -100000.0f, 100000.0f);
    w->wind_y = ce_clamp(y, -100000.0f, 100000.0f);
}

void ce_set_wind_shear(ce_world *w, float amplitude) {
    if (!w || !ce_finite(amplitude)) return;
    w->wind_shear = ce_clamp(amplitude, -100000.0f, 100000.0f);
}

static void ce_advect(ce_world *w, float *out, const float *in, float fall) {
    uint32_t x, y, width = w->config.width, height = w->config.height;
    float scale = w->config.fixed_dt / w->config.cell_size;
    for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
        size_t i = (size_t)y * width + x;
        out[i] = ce_field(w, in, (float)x - w->u[i] * scale,
                         (float)y - (w->v[i] - fall) * scale, NULL, NULL);
    }
}





static float ce_monotone_cubic(float a, float b, float c, float d, float t) {
    float delta = c - b, bound = fabsf(delta) * 2.0f;
    float m0 = (c - a) * 0.5f, m1 = (d - b) * 0.5f;
    float value;
    if (b == c) return b;
    if (m0 * delta <= 0) m0 = 0;
    else m0 = ce_clamp(m0, -bound, bound);
    if (m1 * delta <= 0) m1 = 0;
    else m1 = ce_clamp(m1, -bound, bound);
    value = b + t * (m0 + t * (3.0f * delta - 2.0f * m0 - m1 +
                         t * (m0 + m1 - 2.0f * delta)));

    return delta >= 0 ? ce_clamp(value, b, c) : ce_clamp(value, c, b);
}

static float ce_cubic_row(const float *row, uint32_t left, uint32_t center,
                          uint32_t right, uint32_t next, float t) {
    return ce_monotone_cubic(row[left], row[center], row[right], row[next], t);
}

static float ce_cubic_field(const ce_world *w, const float *field, float x, float y) {
    uint32_t width = w->config.width, height = w->config.height;
    uint32_t ix, iy, left, right, next, down, up, above;
    float fx, fy, a, b, c, d;
    x = ce_wrap(x, (float)width);
    y = ce_clamp(y, 0.0f, (float)(height - 1));
    ix = (uint32_t)x; iy = (uint32_t)y;
    fx = x - (float)ix; fy = y - (float)iy;
    left = ix ? ix - 1 : width - 1;
    right = ix + 1 == width ? 0 : ix + 1;
    next = right + 1 == width ? 0 : right + 1;
    down = iy ? iy - 1 : 0;
    up = iy + 1 == height ? iy : iy + 1;
    above = up + 1 == height ? up : up + 1;
    a = ce_cubic_row(field + (size_t)down * width, left, ix, right, next, fx);
    b = ce_cubic_row(field + (size_t)iy * width, left, ix, right, next, fx);
    c = ce_cubic_row(field + (size_t)up * width, left, ix, right, next, fx);
    d = ce_cubic_row(field + (size_t)above * width, left, ix, right, next, fx);
    return ce_monotone_cubic(a, b, c, d, fy);
}



static void ce_advect_scalar(ce_world *w, float **field, float fall) {
    uint32_t x, y, width = w->config.width, height = w->config.height;
    float scale = w->config.fixed_dt / w->config.cell_size;
    float *source = *field;
    for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
        size_t i = (size_t)y * width + x;
        w->scratch0[i] = ce_cubic_field(w, source,
            (float)x - w->u[i] * scale,
            (float)y - (w->v[i] - fall) * scale);
    }
    *field = w->scratch0;
    w->scratch0 = source;
}

static void ce_project(ce_world *w) {
    uint32_t x, y, pass, width = w->config.width, height = w->config.height;
    float *p = w->pressure, *next = w->scratch0;
    float h = w->config.cell_size;
    size_t cells = (size_t)width * height;
    memset(p, 0, cells * sizeof(float));
    for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
        size_t i = (size_t)y * width + x;
        size_t l = (size_t)y * width + (x ? x - 1 : width - 1);
        size_t r = (size_t)y * width + (x + 1 == width ? 0 : x + 1);
        size_t b = y ? i - width : i, t = y + 1 == height ? i : i + width;
        w->scratch1[i] = -0.5f * h * (w->u[r] - w->u[l] + w->v[t] - w->v[b]);
    }
    for (pass = 0; pass < w->config.pressure_iterations; ++pass) {
        for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
            size_t i = (size_t)y * width + x;
            size_t l = (size_t)y * width + (x ? x - 1 : width - 1);
            size_t r = (size_t)y * width + (x + 1 == width ? 0 : x + 1);
            size_t b = y ? i - width : i, t = y + 1 == height ? i : i + width;
            next[i] = 0.25f * (w->scratch1[i] + p[l] + p[r] + p[b] + p[t]);
        }
        { float *swap = p; p = next; next = swap; }
    }
    for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
        size_t i = (size_t)y * width + x;
        size_t l = (size_t)y * width + (x ? x - 1 : width - 1);
        size_t r = (size_t)y * width + (x + 1 == width ? 0 : x + 1);
        size_t b = y ? i - width : i, t = y + 1 == height ? i : i + width;
        w->u[i] -= 0.5f * (p[r] - p[l]) / h;
        w->v[i] = (y == 0 || y + 1 == height) ? 0 : w->v[i] - 0.5f * (p[t] - p[b]) / h;
    }
    w->pressure = p; w->scratch0 = next;
}

static int ce_wind_field_valid(const ce_wind_field *field) {
    size_t i, count;
    int active = 0;
    if (!field) return 1;
    if (!field->cells || !field->width || field->width > 1024 ||
        !field->height || field->height > 1024 || !ce_finite(field->scale) ||
        field->scale < 0 || field->scale > 1000) return 0;
    count = (size_t)field->width * field->height;
    for (i = 0; i < count; ++i) {
        const ce_wind_cell *cell = &field->cells[i];
        if (!ce_finite(cell->x) || !ce_finite(cell->y) || !ce_finite(cell->weight) ||
            fabsf(cell->x) > 100 || fabsf(cell->y) > 100 ||
            cell->weight < 0 || cell->weight > 1) return 0;
        if (cell->weight > 0) active = 1;
    }
    return active ? 2 : 1;
}

static void ce_wind_field_sample(const ce_wind_field *field, float x,
                                  const ce_wind_cell *lower, const ce_wind_cell *upper,
                                  float fy, float *wind_x, float *wind_y, float *coverage) {
    float px = x * field->width - .5f;
    int ix = (int)floorf(px);
    unsigned left = ix < 0 ? field->width - 1 : (unsigned)ix;
    unsigned right = left + 1 < field->width ? left + 1 : 0;
    const ce_wind_cell *corners[4] = {lower + left, lower + right, upper + left, upper + right};
    float fx = px - ix, weights[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    unsigned corner;
    *wind_x = *wind_y = *coverage = 0;
    for (corner = 0; corner < 4; ++corner) {
        const ce_wind_cell *cell = corners[corner];
        float weight = weights[corner] * cell->weight;
        *wind_x += cell->x * weight;
        *wind_y += cell->y * weight;
        *coverage += weight;
    }
}

static void ce_step(ce_world *w, const ce_wind_field *field) {
    uint32_t x, y, width = w->config.width, height = w->config.height;
    float dt = w->config.fixed_dt;
    float drag = w->wind_shear != 0 || field ? fmaxf(w->config.velocity_damping, .65f) :
                                    w->config.velocity_damping;
    float damp = 1.0f / (1.0f + drag * dt);
    float cool = 1.0f / (1.0f + w->config.cooling * dt);
    float condense = 1.0f - 1.0f / (1.0f + w->config.condensation_rate * dt);
    float evaporate = 1.0f - 1.0f / (1.0f + w->config.evaporation_rate * dt);
    float speed_limit = 2.0f * w->config.cell_size / dt;
    float max_sq = 0, total = 0;
    float *swap;
    size_t i, cells = (size_t)width * height;
    float wind_x = ce_clamp(w->wind_x, -speed_limit, speed_limit);
    float wind_y = ce_clamp(w->wind_y, -speed_limit, speed_limit);
    for (y = 0; y < height; ++y) {
        float row_wind = wind_x;
        const ce_wind_cell *lower = NULL, *upper = NULL;
        float fy = 0;
        if (w->wind_shear != 0)
            row_wind = ce_clamp(wind_x + w->wind_shear *
                (2 * ((float)y + .5f) / height - 1), -speed_limit, speed_limit);
        if (field) {
            float py = ce_clamp((((float)y + .5f) / height) * field->height - .5f,
                                0, (float)(field->height - 1));
            unsigned iy = (unsigned)py;
            unsigned next = iy + 1 < field->height ? iy + 1 : iy;
            fy = py - iy;
            lower = field->cells + (size_t)iy * field->width;
            upper = field->cells + (size_t)next * field->width;
        }
        for (x = 0; x < width; ++x) {
            float target_x = row_wind, target_y = wind_y;
            i = (size_t)y * width + x;
            if (field) {
                float map_x, map_y, coverage;
                ce_wind_field_sample(field, ((float)x + .5f) / width,
                    lower, upper, fy, &map_x, &map_y, &coverage);
                target_x = ce_clamp(row_wind * (1 - coverage) + map_x * field->scale,
                                    -speed_limit, speed_limit);
                target_y = ce_clamp(wind_y * (1 - coverage) + map_y * field->scale,
                                    -speed_limit, speed_limit);
            }
            w->u[i] = ce_clamp(target_x + (w->u[i] - target_x) * damp, -speed_limit, speed_limit);
            w->v[i] = ce_clamp(target_y + (w->v[i] - target_y) * damp +
                dt * w->config.buoyancy * (w->temperature[i] - 0.006f * w->cloud[i]),
                -speed_limit, speed_limit);
        }
    }
    ce_advect(w, w->scratch0, w->u, 0);
    ce_advect(w, w->scratch1, w->v, 0);
    swap = w->u; w->u = w->scratch0; w->scratch0 = swap;
    swap = w->v; w->v = w->scratch1; w->scratch1 = swap;
    ce_project(w);

    ce_advect_scalar(w, &w->temperature, 0);
    ce_advect_scalar(w, &w->vapor, 0);
    ce_advect_scalar(w, &w->cloud, ce_clamp(w->config.condensate_fall, 0, speed_limit));
    for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
        float saturation, delta, speed_sq;
        i = (size_t)y * width + x;
        w->temperature[i] *= cool;
        saturation = ce_saturation(w->temperature[i], ((float)y + 0.5f) / (float)height);
        delta = w->vapor[i] - saturation;
        if (delta > 0) delta *= condense;
        else {
            delta *= evaporate;
            if (delta < -w->cloud[i]) delta = -w->cloud[i];
        }
        w->vapor[i] = ce_clamp(w->vapor[i] - delta, 0, CE_MAX_SCALAR);
        w->cloud[i] = ce_clamp(w->cloud[i] + delta, 0, CE_MAX_SCALAR);
        w->temperature[i] = ce_clamp(w->temperature[i] + delta * w->config.latent_heat, -4, 4);
        w->u[i] = ce_clamp(w->u[i], -speed_limit, speed_limit);
        w->v[i] = ce_clamp(w->v[i], -speed_limit, speed_limit);
        speed_sq = w->u[i] * w->u[i] + w->v[i] * w->v[i];
        if (speed_sq > max_sq) max_sq = speed_sq;
        total += w->cloud[i];
    }
    w->drift_x = ce_wrap(w->drift_x + wind_x * dt / w->config.cell_size, (float)width);
    w->drift_y = ce_wrap(w->drift_y + wind_y * dt / w->config.cell_size, (float)height);
    ++w->stats.steps;
    w->stats.simulated_seconds = (double)w->stats.steps * (double)dt;
    w->stats.mean_condensate = total / (float)cells;
    w->stats.max_speed = sqrtf(max_sq);
}

uint32_t ce_advance_with_wind_field(ce_world *w, float elapsed, const ce_wind_field *field) {
    double dt, allowed;
    uint32_t steps = 0;
    int validity = ce_wind_field_valid(field);
    if (!w || !ce_finite(elapsed) || elapsed < 0 || !validity) return 0;
    if (validity == 1) field = NULL;
    dt = (double)w->config.fixed_dt;
    allowed = dt * w->config.max_substeps;
    w->accumulator += (double)elapsed;
    if (w->accumulator + dt * 1e-7 >= allowed + dt) {
        double remainder = fmod(w->accumulator, dt);
        if (remainder + dt * 1e-7 >= dt) remainder = 0;
        w->stats.dropped_seconds += w->accumulator - allowed - remainder;
        w->accumulator = allowed + remainder;
    }
    while (steps < w->config.max_substeps && w->accumulator + dt * 1e-7 >= dt) {
        ce_step(w, field); w->accumulator -= dt; ++steps;
    }

    if (w->accumulator < 0) w->accumulator = 0;
    return steps;
}

uint32_t ce_advance(ce_world *w, float elapsed) {
    return ce_advance_with_wind_field(w, elapsed, NULL);
}

ce_result ce_emit(ce_world *w, float x, float y, float radius, float vapor, float heat) {
    uint32_t ix, iy, width, height;
    float extent, px, py, r, gx, gy;
    if (!w || !ce_finite(x) || !ce_finite(y) || !ce_finite(radius) ||
        !ce_finite(vapor) || !ce_finite(heat) || radius <= 0 || vapor < 0)
        return CE_INVALID_ARGUMENT;
    width = w->config.width; height = w->config.height;
    extent = (float)width * w->config.cell_size;
    px = ce_wrap(x, extent) / w->config.cell_size;
    py = ce_clamp(y, 0, (float)height * w->config.cell_size) / w->config.cell_size;
    r = ce_clamp(radius / w->config.cell_size, 0.001f, (float)(width + height));
    vapor = fminf(vapor, CE_MAX_SCALAR); heat = ce_clamp(heat, -4, 4);
    for (iy = 0; iy < height; ++iy) {
        gy = ((float)iy + 0.5f - py) / r;
        if (fabsf(gy) >= 1) continue;
        for (ix = 0; ix < width; ++ix) {
            float d, amount;
            size_t i;
            gx = fabsf((float)ix + 0.5f - px);
            gx = fminf(gx, (float)width - gx) / r;
            d = gx * gx + gy * gy;
            if (d >= 1) continue;
            amount = (1 - d) * (1 - d);
            i = (size_t)iy * width + ix;
            w->vapor[i] = fminf(CE_MAX_SCALAR, w->vapor[i] + vapor * amount);
            w->temperature[i] = ce_clamp(w->temperature[i] + heat * amount, -4, 4);
        }
    }
    return CE_OK;
}

ce_result ce_sample_at(const ce_world *w, float x, float y, ce_sample *sample) {
    if (!w || !sample || !ce_finite(x) || !ce_finite(y)) return CE_INVALID_ARGUMENT;
    x = ce_wrap(x, (float)w->config.width * w->config.cell_size) / w->config.cell_size - 0.5f;
    y = ce_clamp(y, 0, (float)w->config.height * w->config.cell_size) / w->config.cell_size - 0.5f;
    sample->velocity_x = ce_field(w, w->u, x, y, NULL, NULL);
    sample->velocity_y = ce_field(w, w->v, x, y, NULL, NULL);
    sample->temperature = ce_field(w, w->temperature, x, y, NULL, NULL);
    sample->vapor = ce_field(w, w->vapor, x, y, NULL, NULL);
    sample->condensate = ce_field(w, w->cloud, x, y, NULL, NULL);
    return CE_OK;
}

ce_stats ce_get_stats(const ce_world *w) {
    ce_stats stats;
    memset(&stats, 0, sizeof(stats));
    return w ? w->stats : stats;
}

ce_result ce_render_rgba8(const ce_world *w, const ce_render_style *s,
                          uint8_t *pixels, uint32_t width, uint32_t height, size_t stride) {
    uint32_t x, y, c;
    float palette[16][3];
    float paint_light[1024], paint_cover[1024];
    float lx, ly, lz, inv_length, ox, oy, scale_x, scale_y;
    if (!w || !s || !pixels || !width || !height || width > 16384 || height > 16384 ||
        s->bands < 2 || s->bands > 16 || !ce_finite(s->exposure) || s->exposure <= 0 ||
        s->exposure > 16 || !ce_finite(s->detail) || s->detail < 0 || s->detail > 1 ||
        !ce_finite(s->light_x) || !ce_finite(s->light_y) || !ce_finite(s->light_z) ||
        fabsf(s->light_x) > 1000 || fabsf(s->light_y) > 1000 || fabsf(s->light_z) > 1000 ||
        !ce_finite(s->offset_x) || !ce_finite(s->offset_y)) return CE_INVALID_ARGUMENT;
    if (height > 1 && stride > (SIZE_MAX - (size_t)width * 4) / (height - 1))
        return CE_INVALID_ARGUMENT;
    if (stride < (size_t)width * 4)
        return CE_BUFFER_TOO_SMALL;
    lx = s->light_x; ly = s->light_y; lz = s->light_z;
    inv_length = sqrtf(lx * lx + ly * ly + lz * lz);
    if (inv_length < 0.0001f) return CE_INVALID_ARGUMENT;
    lx /= inv_length; ly /= inv_length; lz /= inv_length;
    for (x = 0; x < s->bands; ++x) for (c = 0; c < 3; ++c) {
        float t = (float)x / (float)(s->bands - 1);
        palette[x][c] = t < 0.5f ? ce_mix(s->shadow[c], s->midtone[c], t * 2) :
            ce_mix(s->midtone[c], s->highlight[c], (t - 0.5f) * 2);
    }
    ox = ce_wrap(s->offset_x, (float)w->config.width * w->config.cell_size) / w->config.cell_size;
    oy = ce_clamp(s->offset_y / w->config.cell_size, -(float)w->config.height, (float)w->config.height);
    scale_x = (float)w->config.width / (float)width;
    scale_y = (float)w->config.height / (float)height;
    if (s->detail > 0) for (x = 0; x < 1024; ++x) {
        float nx, ny, nz;
        ce_paint_decode(x, &nx, &ny, &nz);
        paint_light[x] = ce_clamp(nx * lx + ny * ly + nz * lz, 0, 1);
        paint_cover[x] = ce_clamp(-nx * 0.546f + ny * 0.592f + nz * 0.592f, 0, 1);
    }
    for (y = 0; y < height; ++y) {
        float sky[3], py = ((float)(height - 1 - y) + 0.5f) * scale_y - 0.5f + oy;
        float altitude = ((float)(height - 1 - y) + 0.5f) / (float)height;
        uint8_t *row = pixels + (size_t)y * stride;
        for (c = 0; c < 3; ++c) sky[c] = ce_mix(s->sky_bottom[c], s->sky_top[c], altitude);
        for (x = 0; x < width; ++x) {
            float px = ((float)x + 0.5f) * scale_x - 0.5f + ox;
            float gx, gy, q = ce_field(w, w->cloud, px, py, &gx, &gy);
            float alpha = 0, tone = 0;
            uint32_t band = 0;
            if (q > 0.015f) {
                float patch, coverage, base_coverage = 0.592f, bias = 0.15f;
                float diffuse = ce_clamp(lz, 0, 1), macro, coarse_tone;
                float edge = ce_clamp(1.0f - q * 2.5f, 0, 1);
                float slope = edge > 0 ? sqrtf(gx * gx + gy * gy) : 0;
                float tx = ce_wrap((px - w->drift_x) * (128.0f / (float)w->config.width), 128.0f);
                float ty = ce_wrap((py - w->drift_y) * (128.0f / (float)w->config.height), 128.0f);
                if (s->detail > 0) ce_paint_sample(w, tx, ty, paint_light, paint_cover,
                    &diffuse, &base_coverage, &bias);
                patch = ce_clamp(bias + diffuse * 0.76f, 0, 1);


                coverage = ce_clamp(bias + 0.68f * base_coverage, 0, 1);
                q -= (1 - coverage) * 0.9f * slope * edge * s->detail;
                alpha = edge > 0 ? ce_smooth(ce_clamp((q - 0.035f) * 2 /
                    (slope + 0.004f), 0, 1)) : 1;
                macro = (-gx * 1.4f * lx - gy * 1.4f * ly + 0.62f * lz) /
                    sqrtf(gx * gx * 1.96f + gy * gy * 1.96f + 0.3844f);
                coarse_tone = ce_clamp(0.35f + macro * 0.50f +
                    (q < 1.0f ? q : 1.0f) * 0.03f, 0, 1);
                tone = ce_clamp(ce_mix(coarse_tone, patch + macro * 0.035f,
                    s->detail) * s->exposure, 0, 1);
                band = (uint32_t)(tone * (float)(s->bands - 1) + 0.5f);
            }
            for (c = 0; c < 3; ++c) {
                float cloud = palette[band][c];
                float value = s->transparent_sky ? (alpha > 0 ? cloud : 0) : ce_mix(sky[c], cloud, alpha);
                row[(size_t)x * 4 + c] = (uint8_t)ce_clamp(value + 0.5f, 0, 255);
            }
            row[(size_t)x * 4 + 3] = s->transparent_sky ? (uint8_t)(alpha * 255 + 0.5f) : 255;
        }
    }
    return CE_OK;
}

#include "cloud_state_io.h"

static void ce_state_config(cs_io *io, ce_config *c) {
#define CS_UINT(name) cs_u32(io, &c->name)
#define CS_FLOAT(name) cs_float(io, &c->name)
    CS_UINT(width); CS_UINT(height); CS_UINT(seed); CS_UINT(pressure_iterations); CS_UINT(max_substeps);
    CS_FLOAT(cell_size); CS_FLOAT(fixed_dt); CS_FLOAT(wind_x); CS_FLOAT(wind_y); CS_FLOAT(buoyancy);
    CS_FLOAT(latent_heat); CS_FLOAT(cooling); CS_FLOAT(condensation_rate); CS_FLOAT(evaporation_rate);
    CS_FLOAT(velocity_damping); CS_FLOAT(condensate_fall); CS_FLOAT(coverage);
#undef CS_UINT
#undef CS_FLOAT
}

static void ce_state_payload(cs_io *io, ce_world *w) {
    float *fields[8] = {w->u, w->v, w->temperature, w->vapor, w->cloud, w->scratch0, w->scratch1, w->pressure};
    size_t i, n = (size_t)w->config.width * w->config.height;
    unsigned field;
    cs_u64(io, &w->stats.steps, 8); cs_double(io, &w->stats.simulated_seconds);
    cs_double(io, &w->stats.dropped_seconds); cs_float(io, &w->stats.max_speed); cs_float(io, &w->stats.mean_condensate);
    cs_double(io, &w->accumulator);
    cs_float(io, &w->drift_x); cs_float(io, &w->drift_y); cs_float(io, &w->wind_x);
    cs_float(io, &w->wind_y); cs_float(io, &w->wind_shear);
    for (field = 0; field < 8; ++field) for (i = 0; i < n; ++i) {
        cs_float(io, &fields[field][i]);
        if (io->reading && (fabsf(fields[field][i]) > 1e20f ||
            (field >= 2 && field <= 4 && (fields[field][i] > CE_MAX_SCALAR || fields[field][i] < (field == 2 ? -CE_MAX_SCALAR : 0))))) io->failed = 1;
    }
}

size_t ce_state_bytes(const ce_world *w) {
    return w ? 144 + (size_t)w->config.width * w->config.height * 32 : 0;
}

int ce_write_state(const ce_world *world, void *output, size_t bytes) {
    cs_io io;
    ce_config config;
    uint32_t version = 1, crc = 0;
    size_t size = ce_state_bytes(world);
    if (!world || !output || bytes < size ||
        ((uintptr_t)world <= (uintptr_t)output ? (uintptr_t)output - (uintptr_t)world < world->bytes : (uintptr_t)world - (uintptr_t)output < size) || sizeof(float) != 4 || sizeof(double) != 8) return 0;
    io.data = (uint8_t *)output; io.at = 0; io.size = size; io.reading = 0; io.failed = 0;
    cs_bytes(&io, (void *)"CESTATE1", 8); cs_u32(&io, &version); cs_u32(&io, &crc);
    config = world->config; ce_state_config(&io, &config);
    ce_state_payload(&io, (ce_world *)world);
    if (io.failed || io.at != size) return 0;
    crc = cs_crc(io.data + 16, size - 16); io.at = 12; cs_u32(&io, &crc);
    return 1;
}

ce_world *ce_read_state(const void *data, size_t bytes) {
    cs_io io;
    ce_config config = {0};
    ce_world *world;
    uint32_t version = 0, crc = 0;
    if (!data || bytes < 144 || bytes > 144 + 1024u * 1024u * 32u || memcmp(data, "CESTATE1", 8)) return NULL;
    io.data = (uint8_t *)data; io.at = 8; io.size = bytes; io.reading = 1; io.failed = 0;
    cs_u32(&io, &version); cs_u32(&io, &crc);
    if (version != 1 || crc != cs_crc(io.data + 16, bytes - 16)) return NULL;
    ce_state_config(&io, &config);
    if (io.failed || !ce_config_valid(&config) || bytes != 144 + (size_t)config.width * config.height * 32) return NULL;
    world = ce_create(&config); if (!world) return NULL;
    ce_state_payload(&io, world);
    if (io.failed || io.at != bytes || world->accumulator < 0 || world->accumulator >= config.fixed_dt ||
        world->stats.simulated_seconds < 0 || world->stats.dropped_seconds < 0 || world->stats.max_speed < 0 ||
        world->stats.mean_condensate < 0) { ce_destroy(world); return NULL; }
    return world;
}
