#include "cloud_density_scene.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t sky_bottom[3] = {100,115,132}, sky_top[3] = {27,43,60};

static uint8_t cds_mix(uint8_t back, uint8_t front, unsigned alpha) {
    return (uint8_t)(((unsigned)back * (255 - alpha) + (unsigned)front * alpha + 127) / 255);
}




static cd_style cds_material_style(const cd_scene *scene, unsigned layer, int legacy) {
    static const uint8_t colors[CDS_LAYERS][3][3] = {
        {{100,112,130}, {128,139,154}, {160,168,180}},
        {{100,108,125}, {151,151,165}, {204,201,209}},
        {{96,100,115}, {167,161,171}, {232,222,220}}
    };
    cd_style style = scene->styles[layer];
    if (legacy && !(scene->custom_style_mask & (1u << layer))) {
        memcpy(style.shadow, colors[layer][0], 3);
        memcpy(style.middle, colors[layer][1], 3);
        memcpy(style.highlight, colors[layer][2], 3);
        style.bands = 5;
    }
    return style;
}

int cds_render_style(const cd_scene *scene, unsigned layer, int legacy, cd_style *style) {
    if (!scene || !style || layer >= CDS_LAYERS) return 0;
    *style = cds_material_style(scene, layer, legacy);
    return 1;
}

int cds_generate_with_scratch(cd_scene *scene, uint32_t seed,
                               void *scratch, size_t scratch_bytes) {
    static const uint32_t salt[CDS_LAYERS] = {UINT32_C(0x9e3779b9), UINT32_C(0x85ebca6b), 0};
    static const uint8_t colors[CDS_LAYERS][3][3] = {
        {{100,112,130}, {128,139,154}, {160,168,180}},
        {{119,121,136}, {161,161,173}, {204,201,209}},
        {{142,136,145}, {184,177,181}, {231,224,222}}
    };
    static const uint8_t opacity[CDS_LAYERS] = {178,216,245};
    static const float offset_x[CDS_LAYERS] = {17,51,0}, offset_y[CDS_LAYERS] = {0,0,2};
    unsigned i;
    uintptr_t a = (uintptr_t)scene, b = (uintptr_t)scratch;
    size_t required = cd_bake_scratch_bytes();
    if (!scene || !scratch || scratch_bytes < required ||
        b % cd_bake_scratch_alignment() ||
        (a <= b ? b - a < sizeof(*scene) : a - b < required)) return 0;
    memset(scene, 0, sizeof(*scene));
    scene->seed = seed; scene->wind = 1.6f; scene->deformation_enabled = 1;
    for (i = 0; i < CDS_LAYERS; ++i) {
        scene->styles[i] = cd_style_default();
        memcpy(scene->styles[i].shadow, colors[i][0], 3);
        memcpy(scene->styles[i].middle, colors[i][1], 3);
        memcpy(scene->styles[i].highlight, colors[i][2], 3);
        scene->styles[i].opacity = opacity[i];
        scene->styles[i].offset_x = offset_x[i];
        scene->styles[i].offset_y = offset_y[i];
        if (!cd_bake_depth_with_scratch(&scene->banks[i], seed ^ salt[i],
                                         (cd_depth_profile)(CD_DEPTH_FAR + i), NULL,
                                         scratch, scratch_bytes)) return 0;
    }
    return 1;
}

int cds_generate(cd_scene *scene, uint32_t seed) {
    void *scratch;
    int ok;
    if (!scene) return 0;
    scratch = malloc(cd_bake_scratch_bytes());
    if (!scratch) return 0;
    ok = cds_generate_with_scratch(scene, seed, scratch, cd_bake_scratch_bytes());
    free(scratch);
    return ok;
}

void cds_advance(cd_scene *scene, float seconds) {
    static const float speed[CDS_LAYERS] = {.22f,.52f,1};
    unsigned i;
    if (!scene || !isfinite(seconds) || seconds < 0 || seconds > 3600 ||
        !isfinite(scene->wind) || fabsf(scene->wind) > 100) return;
    for (i = 0; i < CDS_LAYERS; ++i) {
        float x = scene->styles[i].offset_x - seconds * scene->wind * 2 * speed[i];
        scene->styles[i].offset_x = fmodf(x, (float)CD_WIDTH);
    }
}

static int cds_render_material(const cd_scene *scene,
                                 int legacy, int transparent,
                                 uint8_t *out, uint8_t *scratch,
                                 unsigned width, unsigned height, size_t stride) {
    unsigned x, y, c, layer;
    if (!scene || !out || !scratch || out == scratch || !width || !height ||
        width > 4096 || height > 4096 || stride < (size_t)width * 4 ||
        (height > 1 && stride > (SIZE_MAX - (size_t)width * 4) / (height - 1)) ||
        (scene->deformation_enabled != 0 && scene->deformation_enabled != 1) ||
        (scene->custom_style_mask & ~((1u << CDS_LAYERS) - 1u))) return 0;
    {
        uintptr_t a = (uintptr_t)out, b = (uintptr_t)scratch;
        size_t bytes = (size_t)(height - 1) * stride + (size_t)width * 4;
        if (a <= b ? b - a < bytes : a - b < bytes) return 0;
    }
    for (layer = 0; layer < CDS_LAYERS; ++layer) {
        const cd_style *style = &scene->styles[layer];
        if (style->bands < 2 || style->bands > 16 || style->diagnostic > 2 ||
            style->sampling > CD_SAMPLE_NEAREST ||
            !isfinite(style->offset_x) || !isfinite(style->offset_y) ||
            fabsf(style->offset_x) > 100000 || fabsf(style->offset_y) > 100000 ||
            (scene->deformation_enabled && !cd_motion_is_valid(&scene->motion[layer]))) return 0;
    }
    for (y = 0; y < height; ++y) {
        uint8_t sky[3], *row = out + (size_t)y * stride;
        if (transparent) { memset(row, 0, (size_t)width * 4); continue; }
        unsigned altitude = (unsigned)(((2u * (uint64_t)(height - 1 - y) + 1u) * 255u + height) /
                                       (2u * height));
        for (c = 0; c < 3; ++c) sky[c] = cds_mix(sky_bottom[c], sky_top[c], altitude);
        for (x = 0; x < width; ++x) {
            memcpy(row + (size_t)x * 4, sky, 3);
            row[(size_t)x * 4 + 3] = 255;
        }
    }
    for (layer = 0; layer < CDS_LAYERS; ++layer) {
        if (!scene->styles[layer].opacity) continue;
        if (legacy) {
            cd_style style = cds_material_style(scene, layer, 1);
            cd_render_legacy_motion(&scene->banks[layer], &style,
                scene->deformation_enabled ? &scene->motion[layer] : NULL,
                scratch, width, height, stride);
        } else cd_render_motion(&scene->banks[layer], &scene->styles[layer],
                         scene->deformation_enabled ? &scene->motion[layer] : NULL,
                         scratch, width, height, stride);
        for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
            size_t offset = (size_t)y * stride + (size_t)x * 4;
            unsigned alpha = scratch[offset + 3];
            if (alpha) {
                if (alpha == 255 || (transparent && !out[offset + 3])) {
                    memcpy(out + offset, scratch + offset, 4);
                    continue;
                }
                if (transparent) {
                    unsigned back = out[offset + 3] * (255 - alpha);
                    unsigned combined = alpha * 255 + back;
                    for (c = 0; c < 3; ++c)
                        out[offset + c] = (uint8_t)(((unsigned)scratch[offset + c] * alpha * 255 +
                            (unsigned)out[offset + c] * back + combined / 2) / combined);
                    out[offset + 3] = (uint8_t)((combined + 127) / 255);
                } else for (c = 0; c < 3; ++c)
                    out[offset + c] = cds_mix(out[offset + c], scratch[offset + c], alpha);
            }
        }
    }
    return 1;
}

int cds_render(const cd_scene *scene, uint8_t *out, uint8_t *scratch,
               unsigned width, unsigned height, size_t stride) {
    return cds_render_material(scene, 0, 0, out, scratch, width, height, stride);
}

int cds_render_legacy(const cd_scene *scene,
                       uint8_t *out, uint8_t *scratch,
                       unsigned width, unsigned height, size_t stride) {
    return cds_render_material(scene, 1, 0, out, scratch, width, height, stride);
}

int cds_render_transparent(const cd_scene *scene, int legacy,
                            uint8_t *out, uint8_t *scratch,
                            unsigned width, unsigned height, size_t stride) {
    return cds_render_material(scene, legacy != 0, 1, out, scratch, width, height, stride);
}

int cds_render_layer(const cd_scene *scene, unsigned layer, int legacy,
                      uint8_t *out, unsigned width, unsigned height, size_t stride) {
    cd_style style;
    if (!scene || layer >= CDS_LAYERS || !out || !width || !height ||
        width > 4096 || height > 4096 || stride < (size_t)width * 4 ||
        (height > 1 && stride > (SIZE_MAX - (size_t)width * 4) / (height - 1)) ||
        (scene->deformation_enabled != 0 && scene->deformation_enabled != 1) ||
        (scene->custom_style_mask & ~((1u << CDS_LAYERS) - 1u))) return 0;
    style = cds_material_style(scene, layer, legacy != 0);
    if (style.bands < 2 || style.bands > 16 || style.diagnostic > 2 ||
        style.sampling > CD_SAMPLE_NEAREST || !isfinite(style.offset_x) ||
        !isfinite(style.offset_y) || fabsf(style.offset_x) > 100000 ||
        fabsf(style.offset_y) > 100000 ||
        (scene->deformation_enabled && !cd_motion_is_valid(&scene->motion[layer]))) return 0;
    if (legacy) cd_render_legacy_motion(&scene->banks[layer], &style,
        scene->deformation_enabled ? &scene->motion[layer] : NULL, out, width, height, stride);
    else cd_render_motion(&scene->banks[layer], &style,
        scene->deformation_enabled ? &scene->motion[layer] : NULL, out, width, height, stride);
    return 1;
}

static unsigned cds_material_palette(const cd_scene *scene, int legacy,
                                      uint8_t palette[768]) {
    uint8_t bands[CDS_LAYERS][5][3], sky[3];
    unsigned i, c, band, layer, far, middle, near, count = 0;
    if (!scene || !palette) return 0;
    memset(palette, 0, 768);
    for (i = 0; i < 32; ++i) {
        for (c = 0; c < 3; ++c)
            palette[count * 3 + c] = cds_mix(sky_bottom[c], sky_top[c], (i * 255 + 15) / 31);
        ++count;
    }
    for (layer = 0; layer < CDS_LAYERS; ++layer) {
        cd_style style = cds_material_style(scene, layer, legacy);
        for (band = 0; band < 5; ++band) for (c = 0; c < 3; ++c) {



            if (legacy && band == 1)
                bands[layer][band][c] = (uint8_t)(((unsigned)style.shadow[c] + style.middle[c] + 1) / 2);
            else if (legacy && band == 3)
                bands[layer][band][c] = (uint8_t)(((unsigned)style.middle[c] + style.highlight[c] + 1) / 2);
            else if (band <= 2) bands[layer][band][c] = cds_mix(style.shadow[c], style.middle[c], band * 255 / 2);
            else bands[layer][band][c] = cds_mix(style.middle[c], style.highlight[c], (band - 2) * 255 / 2);
        }
    }
    for (c = 0; c < 3; ++c) sky[c] = cds_mix(sky_bottom[c], sky_top[c], 102);
    for (far = 0; far < 6; ++far) for (middle = 0; middle < 6; ++middle)
        for (near = 0; near < 6; ++near) {
            const unsigned choice[CDS_LAYERS] = {far, middle, near};
            uint8_t color[3];
            if (far == 5 && middle == 5 && near == 5) continue;
            memcpy(color, sky, 3);
            for (layer = 0; layer < CDS_LAYERS; ++layer) if (choice[layer] < 5)
                for (c = 0; c < 3; ++c)
                    color[c] = cds_mix(color[c], bands[layer][choice[layer]][c], scene->styles[layer].opacity);
            memcpy(palette + count * 3, color, 3); ++count;
        }
    return count;
}

unsigned cds_palette(const cd_scene *scene, uint8_t palette[768]) {
    return cds_material_palette(scene, 0, palette);
}

unsigned cds_palette_legacy(const cd_scene *scene, uint8_t palette[768]) {
    return cds_material_palette(scene, 1, palette);
}

static cd_style cdv_material_style(const cd_stack *scene, unsigned layer, int legacy) {
    static const uint8_t colors[CDS_LAYERS][3][3] = {
        {{100,112,130}, {128,139,154}, {160,168,180}},
        {{100,108,125}, {151,151,165}, {204,201,209}},
        {{96,100,115}, {167,161,171}, {232,222,220}}
    };
    cd_style style = scene->styles[layer];
    if (legacy && !(scene->custom_style_mask & (1u << layer))) {
        memcpy(style.shadow, colors[scene->profiles ? scene->profiles[layer] : layer % CDS_LAYERS][0], 3);
        memcpy(style.middle, colors[scene->profiles ? scene->profiles[layer] : layer % CDS_LAYERS][1], 3);
        memcpy(style.highlight, colors[scene->profiles ? scene->profiles[layer] : layer % CDS_LAYERS][2], 3);
        style.bands = 5;
    }
    return style;
}

int cdv_render_style(const cd_stack *scene, unsigned layer, int legacy, cd_style *style) {
    if (!scene || !scene->count || scene->count > CD_MAX_LAYERS || !style || layer >= scene->count) return 0;
    *style = cdv_material_style(scene, layer, legacy);
    return 1;
}

void cdv_advance(cd_stack *scene, float seconds) {
    static const float speed[CDS_LAYERS] = {.22f,.52f,1};
    unsigned i;
    if (!scene || !scene->count || scene->count > CD_MAX_LAYERS || !isfinite(seconds) || seconds < 0 || seconds > 3600 ||
        !isfinite(scene->wind) || fabsf(scene->wind) > 100) return;
    for (i = 0; i < scene->count; ++i) {
        float x = scene->styles[i].offset_x - seconds * scene->wind * 2 * speed[scene->profiles ? scene->profiles[i] : i % CDS_LAYERS];
        scene->styles[i].offset_x = fmodf(x, (float)CD_WIDTH);
    }
}

static int cdv_render_material(const cd_stack *scene,
                                 int legacy, int transparent,
                                 uint8_t *out, uint8_t *scratch,
                                 unsigned width, unsigned height, size_t stride) {
    unsigned x, y, c, layer;
    if (!scene || !scene->count || scene->count > CD_MAX_LAYERS || !out || !scratch || out == scratch || !width || !height ||
        width > 4096 || height > 4096 || stride < (size_t)width * 4 ||
        (height > 1 && stride > (SIZE_MAX - (size_t)width * 4) / (height - 1)) ||
        (scene->deformation_enabled != 0 && scene->deformation_enabled != 1) ||
        (scene->custom_style_mask & ~((1u << scene->count) - 1u))) return 0;
    {
        uintptr_t a = (uintptr_t)out, b = (uintptr_t)scratch;
        size_t bytes = (size_t)(height - 1) * stride + (size_t)width * 4;
        if (a <= b ? b - a < bytes : a - b < bytes) return 0;
    }
    for (layer = 0; layer < scene->count; ++layer) {
        const cd_style *style = &scene->styles[layer];
        if (style->bands < 2 || style->bands > 16 || style->diagnostic > 2 ||
            style->sampling > CD_SAMPLE_NEAREST ||
            !isfinite(style->offset_x) || !isfinite(style->offset_y) ||
            fabsf(style->offset_x) > 100000 || fabsf(style->offset_y) > 100000 ||
            (scene->deformation_enabled && !cd_motion_is_valid(&scene->motion[layer]))) return 0;
    }
    for (y = 0; y < height; ++y) {
        uint8_t sky[3], *row = out + (size_t)y * stride;
        if (transparent) { memset(row, 0, (size_t)width * 4); continue; }
        unsigned altitude = (unsigned)(((2u * (uint64_t)(height - 1 - y) + 1u) * 255u + height) /
                                       (2u * height));
        for (c = 0; c < 3; ++c) sky[c] = cds_mix(sky_bottom[c], sky_top[c], altitude);
        for (x = 0; x < width; ++x) {
            memcpy(row + (size_t)x * 4, sky, 3);
            row[(size_t)x * 4 + 3] = 255;
        }
    }
    for (layer = 0; layer < scene->count; ++layer) {
        if (!scene->styles[layer].opacity) continue;
        if (legacy) {
            cd_style style = cdv_material_style(scene, layer, 1);
            cd_render_legacy_motion(&scene->banks[layer], &style,
                scene->deformation_enabled ? &scene->motion[layer] : NULL,
                scratch, width, height, stride);
        } else cd_render_motion(&scene->banks[layer], &scene->styles[layer],
                         scene->deformation_enabled ? &scene->motion[layer] : NULL,
                         scratch, width, height, stride);
        for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
            size_t offset = (size_t)y * stride + (size_t)x * 4;
            unsigned alpha = scratch[offset + 3];
            if (alpha) {
                if (alpha == 255 || (transparent && !out[offset + 3])) {
                    memcpy(out + offset, scratch + offset, 4);
                    continue;
                }
                if (transparent) {
                    unsigned back = out[offset + 3] * (255 - alpha);
                    unsigned combined = alpha * 255 + back;
                    for (c = 0; c < 3; ++c)
                        out[offset + c] = (uint8_t)(((unsigned)scratch[offset + c] * alpha * 255 +
                            (unsigned)out[offset + c] * back + combined / 2) / combined);
                    out[offset + 3] = (uint8_t)((combined + 127) / 255);
                } else for (c = 0; c < 3; ++c)
                    out[offset + c] = cds_mix(out[offset + c], scratch[offset + c], alpha);
            }
        }
    }
    return 1;
}

int cdv_render(const cd_stack *scene, uint8_t *out, uint8_t *scratch,
               unsigned width, unsigned height, size_t stride) {
    return cdv_render_material(scene, 0, 0, out, scratch, width, height, stride);
}

int cdv_render_legacy(const cd_stack *scene,
                       uint8_t *out, uint8_t *scratch,
                       unsigned width, unsigned height, size_t stride) {
    return cdv_render_material(scene, 1, 0, out, scratch, width, height, stride);
}

int cdv_render_transparent(const cd_stack *scene, int legacy,
                            uint8_t *out, uint8_t *scratch,
                            unsigned width, unsigned height, size_t stride) {
    return cdv_render_material(scene, legacy != 0, 1, out, scratch, width, height, stride);
}

int cdv_render_layer(const cd_stack *scene, unsigned layer, int legacy,
                      uint8_t *out, unsigned width, unsigned height, size_t stride) {
    cd_style style;
    if (!scene || !scene->count || scene->count > CD_MAX_LAYERS || layer >= scene->count || !out || !width || !height ||
        width > 4096 || height > 4096 || stride < (size_t)width * 4 ||
        (height > 1 && stride > (SIZE_MAX - (size_t)width * 4) / (height - 1)) ||
        (scene->deformation_enabled != 0 && scene->deformation_enabled != 1) ||
        (scene->custom_style_mask & ~((1u << scene->count) - 1u))) return 0;
    style = cdv_material_style(scene, layer, legacy != 0);
    if (style.bands < 2 || style.bands > 16 || style.diagnostic > 2 ||
        style.sampling > CD_SAMPLE_NEAREST || !isfinite(style.offset_x) ||
        !isfinite(style.offset_y) || fabsf(style.offset_x) > 100000 ||
        fabsf(style.offset_y) > 100000 ||
        (scene->deformation_enabled && !cd_motion_is_valid(&scene->motion[layer]))) return 0;
    if (legacy) cd_render_legacy_motion(&scene->banks[layer], &style,
        scene->deformation_enabled ? &scene->motion[layer] : NULL, out, width, height, stride);
    else cd_render_motion(&scene->banks[layer], &style,
        scene->deformation_enabled ? &scene->motion[layer] : NULL, out, width, height, stride);
    return 1;
}


cd_style cdv_default_style(unsigned layer) {
    static const uint8_t colors[3][3][3] = {
        {{100,112,130}, {128,139,154}, {160,168,180}},
        {{119,121,136}, {161,161,173}, {204,201,209}},
        {{142,136,145}, {184,177,181}, {231,224,222}}
    };
    static const uint8_t opacity[3] = {178,216,245};
    static const float x[3] = {17,51,0}, y[3] = {0,0,2};
    cd_style style = cd_style_default();
    unsigned role = layer % 3;
    memcpy(style.shadow, colors[role][0], 3);
    memcpy(style.middle, colors[role][1], 3);
    memcpy(style.highlight, colors[role][2], 3);
    style.opacity = opacity[role]; style.offset_x = x[role]; style.offset_y = y[role];
    return style;
}

uint32_t cdv_default_salt(unsigned layer) {
    static const uint32_t salt[3] = {UINT32_C(0x9e3779b9), UINT32_C(0x85ebca6b), 0};
    return salt[layer % 3] ^ (UINT32_C(0x9e3779b9) * (layer / 3));
}

void cdv_snapshot(const cd_stack *stack, cd_scene *scene) {
    unsigned n = stack->count < CDS_LAYERS ? stack->count : CDS_LAYERS;
    memset(scene, 0, sizeof(*scene));
    memcpy(scene->banks, stack->banks, sizeof(cd_bank) * n);
    memcpy(scene->styles, stack->styles, sizeof(cd_style) * n);
    memcpy(scene->motion, stack->motion, sizeof(cd_motion) * n);
    scene->seed = stack->seed; scene->wind = stack->wind;
    scene->deformation_enabled = stack->deformation_enabled;
    scene->custom_style_mask = stack->custom_style_mask & 7u;
}

typedef struct cdv_box {
    unsigned begin, end, axis;
    uint64_t score;
} cdv_box;

static void cdv_measure(cdv_box *box, const uint8_t *pixels) {
    unsigned i, c, low[3] = {255,255,255}, high[3] = {0,0,0}, span = 0;
    for (i = box->begin; i < box->end; ++i) for (c = 0; c < 3; ++c) {
        unsigned value = pixels[i * 4 + c];
        if (value < low[c]) low[c] = value;
        if (value > high[c]) high[c] = value;
    }
    box->axis = 0;
    for (c = 0; c < 3; ++c) if (high[c] - low[c] > span) { span = high[c] - low[c]; box->axis = c; }
    box->score = (uint64_t)span * span * (box->end - box->begin);
}

unsigned cdv_palette(const cd_stack *scene, int legacy, uint8_t palette[768]) {
    unsigned i, c, count = 1;
    cdv_box boxes[224];
    uint8_t *pixels, *scratch;
    const size_t bytes = CD_WIDTH * CD_HEIGHT * 4;
    if (!scene || !scene->count || scene->count > CD_MAX_LAYERS || !palette) return 0;
    if (scene->count == 3 && (!scene->profiles || (scene->profiles[0] == 0 && scene->profiles[1] == 1 && scene->profiles[2] == 2))) {
        cd_scene *snapshot = (cd_scene *)malloc(sizeof(*snapshot));
        unsigned n;
        if (!snapshot) return 0;
        cdv_snapshot(scene, snapshot);
        n = legacy ? cds_palette_legacy(snapshot, palette) : cds_palette(snapshot, palette);
        free(snapshot);
        return n;
    }
    pixels = (uint8_t *)malloc(bytes * 2);
    if (!pixels) return 0;
    scratch = pixels + bytes;
    if (!cdv_render_material(scene, legacy, 0, pixels, scratch, CD_WIDTH, CD_HEIGHT, CD_WIDTH * 4)) {
        free(pixels); return 0;
    }
    boxes[0].begin = 0; boxes[0].end = CD_WIDTH * CD_HEIGHT;
    cdv_measure(&boxes[0], pixels);
    while (count < 224) {
        unsigned index = 0, axis, pivot = 0, cumulative = 0, histogram[256] = {0}, left, right, split;
        cdv_box *box;
        for (i = 1; i < count; ++i) if (boxes[i].score > boxes[index].score) index = i;
        box = &boxes[index]; if (!box->score) break;
        axis = box->axis;
        for (i = box->begin; i < box->end; ++i) ++histogram[pixels[i * 4 + axis]];
        while (pivot < 255 && cumulative + histogram[pivot] < (box->end - box->begin) / 2) cumulative += histogram[pivot++];
        while (pivot > 0) {
            unsigned upper = 0;
            for (i = pivot + 1; i < 256; ++i) upper += histogram[i];
            if (upper) break;
            --pivot;
        }
        left = box->begin; right = box->end;
        for (i = box->begin; i < box->end; ++i) {
            unsigned at = pixels[i * 4 + axis] <= pivot ? left++ : --right;
            memcpy(scratch + at * 4, pixels + i * 4, 4);
        }
        split = left;
        if (split == box->begin || split == box->end) { box->score = 0; continue; }
        memcpy(pixels + box->begin * 4, scratch + box->begin * 4, (box->end - box->begin) * 4);
        boxes[count].begin = split; boxes[count].end = box->end; box->end = split;
        cdv_measure(box, pixels); cdv_measure(&boxes[count], pixels); ++count;
    }
    memset(palette, 0, 768);
    for (i = 0; i < 32; ++i) for (c = 0; c < 3; ++c)
        palette[i * 3 + c] = cds_mix(sky_bottom[c], sky_top[c], (i * 255 + 15) / 31);
    for (i = 0; i < count; ++i) {
        unsigned sum[3] = {0}, at, n = boxes[i].end - boxes[i].begin;
        for (at = boxes[i].begin; at < boxes[i].end; ++at) for (c = 0; c < 3; ++c) sum[c] += pixels[at * 4 + c];
        for (c = 0; c < 3; ++c) palette[(i + 32) * 3 + c] = (uint8_t)((sum[c] + n / 2) / n);
    }
    free(pixels);
    return 32 + count;
}
