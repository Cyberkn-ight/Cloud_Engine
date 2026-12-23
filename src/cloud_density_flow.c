#include "cloud_density_flow.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const unsigned cdf_width[CDS_LAYERS] = {64,96,128};
static const unsigned cdf_height[CDS_LAYERS] = {36,54,72};
static const float cdf_speed[CDS_LAYERS] = {.22f,.52f,1};

static float cdf_clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

static int cdf_ready(const cdf_scene *scene) {
    unsigned layer;
    if (!scene || !scene->image.count || scene->image.count > CD_MAX_LAYERS || scene->renderer > CDF_RENDER_LEGACY ||
        scene->motion_mode > CDF_MOTION_PHYSICS ||
        ((scene->configured_layers | scene->authored_styles) & ~((1u << scene->image.count) - 1u))) return 0;
    for (layer = 0; layer < scene->image.count; ++layer)
        if (!scene->worlds[layer] || scene->image.profiles[layer] >= CDS_LAYERS) return 0;
    return 1;
}

static ce_wind_cell *cdf_layer_map(cdf_scene *scene, unsigned layer) {
    return scene->wind_maps + layer * CDF_WIND_CELLS;
}

static const ce_wind_cell *cdf_const_layer_map(const cdf_scene *scene, unsigned layer) {
    return scene->wind_maps + layer * CDF_WIND_CELLS;
}

int cdf_get_layer_configuration(const cdf_scene *scene, unsigned layer, ce_config *configuration) {
    if (!cdf_ready(scene) || layer >= scene->image.count || !configuration ||
        ce_get_config(scene->worlds[layer], configuration) != CE_OK) return 0;
    if (!(scene->configured_layers & (1u << layer))) {
        configuration->wind_x = scene->image.wind * cdf_speed[scene->image.profiles[layer]];
        configuration->wind_y = 0;
    }
    return 1;
}

static void cdf_base_wind(const cdf_scene *scene, unsigned layer, float *x, float *y) {
    ce_config configuration;
    *x = scene->image.wind; *y = 0;
    if (scene->configured_layers & (1u << layer)) {
        if (ce_get_config(scene->worlds[layer], &configuration) == CE_OK) {
            *x = configuration.wind_x / cdf_speed[scene->image.profiles[layer]];
            *y = configuration.wind_y / cdf_speed[scene->image.profiles[layer]];
        }
    }
}

static int cdf_overlap(const void *a, size_t an, const void *b, size_t bn) {
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return a && b && (x <= y ? y - x < an : x - y < bn);
}

static int cdf_workspace_valid(const cdf_scene *scene, const void *scratch, size_t bytes) {
    size_t required = cd_bake_scratch_bytes(), n;
    unsigned i;
    if (!scene || !scratch || bytes < required || (uintptr_t)scratch % cd_bake_scratch_alignment() ||
        cdf_overlap(scene, sizeof(*scene), scratch, required)) return 0;
    n = scene->image.count;
    if (cdf_overlap(scene->image.banks, n * sizeof(cd_bank), scratch, required) ||
        cdf_overlap(scene->image.styles, n * sizeof(cd_style), scratch, required) ||
        cdf_overlap(scene->image.motion, n * sizeof(cd_motion), scratch, required) ||
        cdf_overlap(scene->image.profiles, n, scratch, required) ||
        cdf_overlap(scene->worlds, n * sizeof(ce_world *), scratch, required) ||
        cdf_overlap(scene->shape_maps, n * sizeof(uint8_t *), scratch, required) ||
        cdf_overlap(scene->wind_maps, n * CDF_WIND_CELLS * sizeof(ce_wind_cell), scratch, required)) return 0;
    for (i = 0; i < n; ++i)
        if (cdf_overlap(scene->worlds[i], ce_memory_bytes(scene->worlds[i]), scratch, required) ||
            cdf_overlap(scene->shape_maps[i], scene->shape_maps[i] ? CD_SHAPE_BYTES : 0, scratch, required)) return 0;
    return 1;
}

static void cdf_wind(cdf_scene *scene) {
    unsigned layer;
    for (layer = 0; layer < scene->image.count; ++layer) {
        float x, y, wind;
        ce_config configuration;
        cdf_base_wind(scene, layer, &x, &y);
        wind = x * cdf_speed[scene->image.profiles[layer]];
        y *= cdf_speed[scene->image.profiles[layer]];
        if ((scene->configured_layers & (1u << layer)) &&
            ce_get_config(scene->worlds[layer], &configuration) == CE_OK) {
            wind = configuration.wind_x; y = configuration.wind_y;
        }
        ce_set_wind(scene->worlds[layer], wind, y);
        ce_set_wind_shear(scene->worlds[layer], scene->image.deformation_enabled &&
            scene->motion_mode == CDF_MOTION_PHYSICS ? wind * .6f : 0);
    }
}

static int cdf_allocate(cdf_scene *scene, unsigned count) {
    if (!scene || scene->image.count || !count || count > CD_MAX_LAYERS) return 0;
    scene->image.count = count;
    scene->image.banks = (cd_bank *)calloc(count, sizeof(cd_bank));
    scene->image.styles = (cd_style *)calloc(count, sizeof(cd_style));
    scene->image.motion = (cd_motion *)calloc(count, sizeof(cd_motion));
    scene->image.profiles = (uint8_t *)calloc(count, 1);
    scene->worlds = (ce_world **)calloc(count, sizeof(ce_world *));
    scene->shape_maps = (uint8_t **)calloc(count, sizeof(uint8_t *));
    scene->wind_maps = (ce_wind_cell *)calloc(count * CDF_WIND_CELLS, sizeof(ce_wind_cell));
    if (!scene->image.banks || !scene->image.styles || !scene->image.motion ||
        !scene->image.profiles || !scene->worlds || !scene->shape_maps || !scene->wind_maps) {
        cdf_destroy(scene); return 0;
    }
    scene->wind_map = scene->wind_maps + (count - 1) * CDF_WIND_CELLS;
    return 1;
}

void cdf_destroy(cdf_scene *scene) {
    unsigned layer;
    if (!scene) return;
    for (layer = 0; layer < scene->image.count; ++layer) {
        if (scene->worlds) ce_destroy(scene->worlds[layer]);
        if (scene->shape_maps) free(scene->shape_maps[layer]);
    }
    free(scene->image.banks); free(scene->image.styles); free(scene->image.motion);
    free(scene->image.profiles); free(scene->worlds); free(scene->shape_maps); free(scene->wind_maps);
    memset(scene, 0, sizeof(*scene));
}

int cdf_prepare(cdf_scene *scene, uint32_t seed, unsigned count) {
    unsigned layer;
    if (!cdf_allocate(scene, count)) return 0;
    scene->image.seed = seed; scene->image.wind = 1.6f;
    scene->image.deformation_enabled = 1; scene->motion_mode = CDF_MOTION_PHYSICS;
    for (layer = 0; layer < count; ++layer) {
        scene->image.styles[layer] = cdv_default_style(layer);
        scene->image.profiles[layer] = (uint8_t)(layer % CDS_LAYERS);
        scene->image.banks[layer].seed = seed ^ cdv_default_salt(layer);
    }
    return 1;
}

int cdf_prewarm_step(cdf_scene *scene, void *scratch, size_t bytes) {
    unsigned layer, role;
    ce_config config = ce_config_default();
    if (!cdf_workspace_valid(scene, scratch, bytes) || !scene->image.count) return -1;
    for (layer = 0; layer < scene->image.count; ++layer) if (!scene->worlds[layer]) break;
    if (layer == scene->image.count) return 1;
    role = scene->image.profiles[layer];
    config.width = cdf_width[role]; config.height = cdf_height[role];
    config.seed = scene->image.banks[layer].seed;
    config.wind_x = scene->image.wind * cdf_speed[role];
    config.condensate_fall = .035f * (float)cdf_height[role] / 72;
    if (!cd_bake_depth_with_scratch(&scene->image.banks[layer], config.seed,
            (cd_depth_profile)(CD_DEPTH_FAR + role), NULL, scratch, bytes)) return -1;
    scene->worlds[layer] = ce_create(&config);
    if (!scene->worlds[layer]) return -1;
    return layer + 1 == scene->image.count ? 1 : 0;
}

int cdf_init_count(cdf_scene *scene, uint32_t seed, unsigned count, void *scratch, size_t bytes) {
    int status;
    if (!cdf_workspace_valid(scene, scratch, bytes) || !cdf_prepare(scene, seed, count)) return 0;
    do { status = cdf_prewarm_step(scene, scratch, bytes); } while (!status);
    if (status < 0) { cdf_destroy(scene); return 0; }
    return 1;
}

int cdf_init(cdf_scene *scene, uint32_t seed, void *scratch, size_t bytes) {
    return cdf_init_count(scene, seed, CDS_LAYERS, scratch, bytes);
}

static int cdf_copy(cdf_scene *destination, const cdf_scene *source, int physics) {
    unsigned layer, n;
    if (!destination || destination == source || !cdf_ready(source)) return 0;
    n = source->image.count;
    if (!cdf_allocate(destination, n)) return 0;
    memcpy(destination->image.banks, source->image.banks, n * sizeof(cd_bank));
    memcpy(destination->image.styles, source->image.styles, n * sizeof(cd_style));
    memcpy(destination->image.motion, source->image.motion, n * sizeof(cd_motion));
    memcpy(destination->image.profiles, source->image.profiles, n);
    destination->image.seed = source->image.seed; destination->image.wind = source->image.wind;
    destination->image.deformation_enabled = source->image.deformation_enabled;
    destination->image.custom_style_mask = source->image.custom_style_mask;
    destination->accumulator = source->accumulator; destination->renderer = source->renderer;
    destination->motion_mode = source->motion_mode;
    destination->configured_layers = source->configured_layers; destination->authored_styles = source->authored_styles;
    memcpy(destination->wind_maps, source->wind_maps, n * CDF_WIND_CELLS * sizeof(ce_wind_cell));
    for (layer = 0; layer < n; ++layer) {
        if (source->shape_maps[layer]) {
            destination->shape_maps[layer] = (uint8_t *)malloc(CD_SHAPE_BYTES);
            if (!destination->shape_maps[layer]) { cdf_destroy(destination); return 0; }
            memcpy(destination->shape_maps[layer], source->shape_maps[layer], CD_SHAPE_BYTES);
        }
        destination->worlds[layer] = physics ? ce_clone(source->worlds[layer]) : NULL;
        if (physics && !destination->worlds[layer]) { cdf_destroy(destination); return 0; }
    }
    return 1;
}

int cdf_clone(cdf_scene *destination, const cdf_scene *source) {
    return cdf_copy(destination, source, 1);
}

int cdf_clone_image(cdf_scene *destination, const cdf_scene *source) {
    return cdf_copy(destination, source, 0);
}

int cdf_reset(cdf_scene *scene, uint32_t seed, void *scratch, size_t bytes) {
    unsigned layer;
    if (!cdf_ready(scene) || !cdf_workspace_valid(scene, scratch, bytes) ||
        !isfinite(scene->image.wind) || fabsf(scene->image.wind) > 100) return 0;
    for (layer = 0; layer < scene->image.count; ++layer) {
        ce_config configuration;
        uint32_t bank_seed = scene->image.banks[layer].seed ^ scene->image.seed ^ seed;
        unsigned role = scene->image.profiles[layer];
        if (!(scene->authored_styles & (1u << layer))) scene->image.styles[layer] = cdv_default_style(role);
        memset(&scene->image.motion[layer], 0, sizeof(cd_motion));
        if (scene->shape_maps[layer]) {
            if (!cd_bake_shape_with_scratch(&scene->image.banks[layer], bank_seed,
                (cd_depth_profile)(CD_DEPTH_FAR + role), scene->shape_maps[layer], NULL, scratch, bytes)) return 0;
        } else if (!cd_bake_depth_with_scratch(&scene->image.banks[layer], bank_seed,
                (cd_depth_profile)(CD_DEPTH_FAR + role), NULL, scratch, bytes)) return 0;
        ce_get_config(scene->worlds[layer], &configuration);
        ce_reset(scene->worlds[layer], scene->configured_layers & (1u << layer) ? configuration.seed : bank_seed);
        if (scene->shape_maps[layer]) ce_seed_cloud_mask(scene->worlds[layer], scene->shape_maps[layer],
            CD_SHAPE_WIDTH, CD_SHAPE_HEIGHT, CD_SHAPE_WIDTH,
            scene->image.styles[layer].offset_x / CD_WIDTH, scene->image.styles[layer].offset_y / CD_HEIGHT);
    }
    scene->image.seed = seed; scene->accumulator = 0; cdf_wind(scene);
    return 1;
}

int cdf_remap(cdf_scene *scene, const int *order, unsigned count, void *scratch, size_t bytes) {
    cdf_scene next = {0};
    unsigned i, j, used = 0;
    if (!cdf_ready(scene) || !order || !count || count > CD_MAX_LAYERS ||
        !cdf_workspace_valid(scene, scratch, bytes)) return 0;
    for (i = 0; i < count; ++i) {
        if (order[i] < -1 || order[i] >= (int)scene->image.count) return 0;
        if (order[i] >= 0) {
            if (used & (1u << order[i])) return 0;
            used |= 1u << order[i];
        }
    }
    if (!cdf_prepare(&next, scene->image.seed, count)) return 0;
    next.image.wind = scene->image.wind; next.image.deformation_enabled = scene->image.deformation_enabled;
    next.accumulator = scene->accumulator; next.renderer = scene->renderer; next.motion_mode = scene->motion_mode;
    for (i = 0; i < count; ++i) {
        if (order[i] >= 0) {
            j = (unsigned)order[i];
            next.image.banks[i] = scene->image.banks[j]; next.image.styles[i] = scene->image.styles[j];
            next.image.motion[i] = scene->image.motion[j]; next.image.profiles[i] = scene->image.profiles[j];
            next.worlds[i] = scene->worlds[j]; next.shape_maps[i] = scene->shape_maps[j];
            memcpy(next.wind_maps + i * CDF_WIND_CELLS, scene->wind_maps + j * CDF_WIND_CELLS,
                CDF_WIND_CELLS * sizeof(ce_wind_cell));
            if (scene->configured_layers & (1u << j)) next.configured_layers |= 1u << i;
            if (scene->authored_styles & (1u << j)) next.authored_styles |= 1u << i;
            if (scene->image.custom_style_mask & (1u << j)) next.image.custom_style_mask |= 1u << i;
        }
    }
    for (i = 0; i < count; ++i) if (order[i] == -1) {
        int status = cdf_prewarm_step(&next, scratch, bytes);
        if (status < 0) {
            for (j = 0; j < count; ++j) if (order[j] >= 0) { next.worlds[j] = NULL; next.shape_maps[j] = NULL; }
            cdf_destroy(&next); return 0;
        }
    }
    for (i = 0; i < count; ++i) if (order[i] >= 0) {
        scene->worlds[order[i]] = NULL; scene->shape_maps[order[i]] = NULL;
    }
    cdf_destroy(scene); *scene = next;
    return 1;
}

int cdf_resize(cdf_scene *scene, unsigned count, void *scratch, size_t bytes) {
    int order[CD_MAX_LAYERS];
    unsigned i;
    if (!scene || !count || count > CD_MAX_LAYERS) return 0;
    if (scene->image.count == count) return 1;
    for (i = 0; i < count; ++i) order[i] = i < scene->image.count ? (int)i : -1;
    return cdf_remap(scene, order, count, scratch, bytes);
}

const uint8_t *cdf_get_layer_shape(const cdf_scene *scene, unsigned layer) {
    return cdf_ready(scene) && layer < scene->image.count ? scene->shape_maps[layer] : NULL;
}

int cdf_set_layer_shape(cdf_scene *scene, unsigned layer, const uint8_t *mask,
                         size_t count, void *scratch, size_t scratch_bytes) {
    uint8_t *copy = NULL;
    ce_config configuration;
    if (!cdf_ready(scene) || layer >= scene->image.count ||
        (count != 0 && (count != CD_SHAPE_BYTES || !mask)) ||
        !cdf_workspace_valid(scene, scratch, scratch_bytes)) return 0;
    if ((!count && !scene->shape_maps[layer]) ||
        (count && scene->shape_maps[layer] && !memcmp(mask, scene->shape_maps[layer], count))) return 1;
    if (count) {
        copy = (uint8_t *)malloc(count);
        if (!copy) return 0;
        memcpy(copy, mask, count);
        if (!cd_bake_shape_with_scratch(&scene->image.banks[layer], scene->image.banks[layer].seed,
                (cd_depth_profile)(CD_DEPTH_FAR + scene->image.profiles[layer]), copy, NULL, scratch, scratch_bytes)) {
            free(copy); return 0;
        }
        ce_seed_cloud_mask(scene->worlds[layer], copy, CD_SHAPE_WIDTH, CD_SHAPE_HEIGHT,
            CD_SHAPE_WIDTH, scene->image.styles[layer].offset_x / CD_WIDTH,
            scene->image.styles[layer].offset_y / CD_HEIGHT);
    } else {
        if (!cd_bake_depth_with_scratch(&scene->image.banks[layer], scene->image.banks[layer].seed,
                (cd_depth_profile)(CD_DEPTH_FAR + scene->image.profiles[layer]), NULL, scratch, scratch_bytes)) return 0;
        ce_get_config(scene->worlds[layer], &configuration);
        ce_reset(scene->worlds[layer], configuration.seed);
        cdf_wind(scene);
    }
    free(scene->shape_maps[layer]);
    scene->shape_maps[layer] = copy;
    return 1;
}

int cdf_shape_position(const cdf_scene *scene, unsigned layer, float x, float y, float position[2]) {
    const cd_style *style;
    float px, py;
    if (!cdf_ready(scene) || layer >= scene->image.count || !position ||
        !isfinite(x) || !isfinite(y) || x < 0 || x > 1 || y < 0 || y > 1) return 0;
    style = &scene->image.styles[layer];
    if (!isfinite(style->offset_x) || !isfinite(style->offset_y) ||
        !cd_motion_is_valid(&scene->image.motion[layer])) return 0;
    px = fmodf(x * CD_WIDTH - .5f + style->offset_x, (float)CD_WIDTH);
    if (px < 0) px += CD_WIDTH;
    py = cdf_clamp(y * CD_HEIGHT - .5f + style->offset_y, 0, CD_HEIGHT - 1);
    if (scene->image.deformation_enabled) {
        const cd_motion *motion = &scene->image.motion[layer];
        float gx = px * ((float)CD_MOTION_COLUMNS / CD_WIDTH);
        float gy = py * ((float)(CD_MOTION_ROWS - 1) / (CD_HEIGHT - 1));
        unsigned ax = (unsigned)gx, bx = (ax + 1) % CD_MOTION_COLUMNS;
        unsigned ay = (unsigned)gy, by = ay + 1 < CD_MOTION_ROWS ? ay + 1 : ay;
        float tx = gx - ax, ty = gy - ay, dx[2], dy[2];
        unsigned row;
        tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
        for (row = 0; row < 2; ++row) {
            unsigned a = (row ? by : ay) * CD_MOTION_COLUMNS + ax;
            unsigned b = (row ? by : ay) * CD_MOTION_COLUMNS + bx;
            dx[row] = motion->x[a] + (motion->x[b] - motion->x[a]) * tx;
            dy[row] = motion->y[a] + (motion->y[b] - motion->y[a]) * tx;
        }
        px += dx[0] + (dx[1] - dx[0]) * ty;
        py = cdf_clamp(py + dy[0] + (dy[1] - dy[0]) * ty, 0, CD_HEIGHT - 1);
    }
    position[0] = fmodf((px + .5f) / CD_WIDTH + 1, 1);
    position[1] = (py + .5f) / CD_HEIGHT;
    return 1;
}

static void cdf_targets(const cdf_scene *scene, unsigned layer,
                        float target[CD_MOTION_NODES][2]) {
    const cd_style *style = &scene->image.styles[layer];
    ce_config configuration;
    float world_width = (float)cdf_width[scene->image.profiles[layer]], world_height = (float)cdf_height[scene->image.profiles[layer]];
    float bulk_wind = scene->image.wind * cdf_speed[scene->image.profiles[layer]];
    unsigned column, row, samples = 0, node;
    uint64_t valid = 0;
    float mean_x = 0;
    if ((scene->configured_layers & (1u << layer)) &&
        ce_get_config(scene->worlds[layer], &configuration) == CE_OK) {
        world_width = configuration.width * configuration.cell_size;
        world_height = configuration.height * configuration.cell_size;
        bulk_wind = configuration.wind_x;
    }
    for (row = 0; row < CD_MOTION_ROWS; ++row)
        for (column = 0; column < CD_MOTION_COLUMNS; ++column) {
            const unsigned node = row * CD_MOTION_COLUMNS + column;
            const float cache_x = (float)column * CD_WIDTH / CD_MOTION_COLUMNS;
            const float cache_y = (float)row * (CD_HEIGHT - 1) / (CD_MOTION_ROWS - 1);
            const float x = (cache_x - style->offset_x) * world_width / CD_WIDTH;
            const float y = (cache_y - style->offset_y) * world_height / CD_HEIGHT;
            ce_sample sample;
            float humidity, vy;
            target[node][0] = target[node][1] = 0;
            if (ce_sample_at(scene->worlds[layer], x, y, &sample) != CE_OK) continue;
            humidity = .8f + .2f * cdf_clamp(sample.vapor, 0, 1);
            if (scene->motion_mode == CDF_MOTION_GENTLE) {
                float vx = sample.velocity_x - bulk_wind;
                target[node][0] = cdf_clamp(-vx * .6f * CD_WIDTH / world_width,
                    -CD_MOTION_MAX_DISPLACEMENT, CD_MOTION_MAX_DISPLACEMENT);
                target[node][1] = cdf_clamp(-sample.velocity_y * .6f * CD_HEIGHT / world_height -
                    sample.temperature * .75f * humidity,
                    -CD_MOTION_MAX_DISPLACEMENT, CD_MOTION_MAX_DISPLACEMENT);
                continue;
            }
            mean_x += sample.velocity_x;
            ++samples;
            valid |= UINT64_C(1) << node;
            target[node][0] = sample.velocity_x;
            vy = sample.velocity_y;
            target[node][1] = cdf_clamp(-vy * CD_HEIGHT / world_height -
                sample.temperature * .75f * humidity,
                -CD_MOTION_MAX_DISPLACEMENT, CD_MOTION_MAX_DISPLACEMENT);
        }
    if (scene->motion_mode == CDF_MOTION_GENTLE) return;
    mean_x = samples ? mean_x / samples : 0;
    for (node = 0; node < CD_MOTION_NODES; ++node)
        if (valid & (UINT64_C(1) << node))
            target[node][0] = cdf_clamp(-(target[node][0] - mean_x) *
                3 * CD_WIDTH / world_width,
                -CD_MOTION_MAX_DISPLACEMENT, CD_MOTION_MAX_DISPLACEMENT);
}

unsigned cdf_advance_limited(cdf_scene *scene, float seconds, unsigned physics_ticks) {
    const float fixed_dt = 1.0f / 30.0f;
    const double dt = (double)fixed_dt;
    unsigned layer, ticks = 0, solved = 0, cell;
    int mapped[CD_MAX_LAYERS] = {0}, any_mapped = 0;
    float drift_x[CD_MAX_LAYERS], mean_y, speed;
    if (!cdf_ready(scene) || !isfinite(seconds) || seconds <= 0 ||
        !isfinite(scene->image.wind) || fabsf(scene->image.wind) > 100 ||
        !isfinite(scene->accumulator) || scene->accumulator < 0 ||
        scene->accumulator >= dt) return 0;
    for (layer = 0; layer < scene->image.count; ++layer)
        if (!isfinite(scene->image.styles[layer].offset_x) ||
            !isfinite(scene->image.styles[layer].offset_y) ||
            fabsf(scene->image.styles[layer].offset_x) > 100000 ||
            fabsf(scene->image.styles[layer].offset_y) > 100000) return 0;
    for (layer = 0; layer < scene->image.count; ++layer) {
        const ce_wind_cell *map = cdf_const_layer_map(scene, layer);
        for (cell = 0; cell < CDF_WIND_CELLS; ++cell)
            if (map[cell].weight != 0) { mapped[layer] = 1; any_mapped = 1; break; }
        cdf_base_wind(scene, layer, &drift_x[layer], &mean_y);
        if (mapped[layer] && !cdf_mean_layer_wind(scene, layer, &drift_x[layer], &mean_y, &speed)) return 0;
    }
    scene->accumulator += seconds > .25f ? .25 : (double)seconds;
    cdf_wind(scene);
    while (ticks < 8 && scene->accumulator + dt * 1e-7 >= dt) {
        float targets[CD_MOTION_NODES][2];
        if (solved < physics_ticks) {
            for (layer = 0; layer < scene->image.count; ++layer) {
                if (mapped[layer]) {
                    ce_wind_field field;
                    field.width = CDF_WIND_COLUMNS; field.height = CDF_WIND_ROWS;
                    field.cells = cdf_const_layer_map(scene, layer); field.scale = cdf_speed[scene->image.profiles[layer]];
                    ce_advance_with_wind_field(scene->worlds[layer], fixed_dt, &field);
                } else ce_advance(scene->worlds[layer], fixed_dt);
            }
            ++solved;
        }
        if (any_mapped || scene->configured_layers) {
            for (layer = 0; layer < scene->image.count; ++layer) {
                float x = scene->image.styles[layer].offset_x - fixed_dt * drift_x[layer] * 2 * cdf_speed[scene->image.profiles[layer]];
                scene->image.styles[layer].offset_x = fmodf(x, (float)CD_WIDTH);
            }
        } else cdv_advance(&scene->image, fixed_dt);
        for (layer = 0; layer < scene->image.count; ++layer) {
            cdf_targets(scene, layer, targets);
            cd_motion_update(&scene->image.motion[layer],
                             (const float (*)[2])targets,
                             scene->image.deformation_enabled &&
                                scene->motion_mode == CDF_MOTION_PHYSICS ? fixed_dt * 4 : fixed_dt);
        }
        scene->accumulator -= dt;
        ++ticks;
    }
    if (scene->accumulator < 0) scene->accumulator = 0;
    return solved;
}

void cdf_advance(cdf_scene *scene, float seconds) {
    cdf_advance_limited(scene, seconds, 8);
}

int cdf_emit(cdf_scene *scene, float normalized_x, float normalized_y) {
    const unsigned near_layer = scene && scene->image.count ? scene->image.count - 1 : 0;
    ce_config configuration;
    float width = (float)cdf_width[scene->image.profiles[near_layer]], height = (float)cdf_height[scene->image.profiles[near_layer]], scale = 1;
    if (!cdf_ready(scene) || !isfinite(normalized_x) || !isfinite(normalized_y)) return 0;
    if ((scene->configured_layers & (1u << near_layer)) &&
        ce_get_config(scene->worlds[near_layer], &configuration) == CE_OK) {
        width = (float)configuration.width; height = (float)configuration.height;
        scale = configuration.cell_size;
    }
    return ce_emit(scene->worlds[near_layer], normalized_x * width * scale,
                   cdf_clamp(normalized_y, 0, 1) * height * scale,
                   14 * scale, .75f, 2) == CE_OK;
}

int cdf_set_renderer(cdf_scene *scene, unsigned renderer) {
    if (!cdf_ready(scene) || renderer > CDF_RENDER_LEGACY) return 0;
    scene->renderer = renderer;
    return 1;
}

int cdf_set_motion_mode(cdf_scene *scene, unsigned mode) {
    if (!cdf_ready(scene) || mode > CDF_MOTION_PHYSICS) return 0;
    scene->motion_mode = mode;
    cdf_wind(scene);
    return 1;
}

unsigned cdf_get_motion_mode(const cdf_scene *scene) {
    return cdf_ready(scene) ? scene->motion_mode : CDF_MOTION_GENTLE;
}

int cdf_configure_layer(cdf_scene *scene, unsigned layer, const ce_config *configuration) {
    ce_world *replacement;
    if (!cdf_ready(scene) || layer >= scene->image.count || !configuration) return 0;
    replacement = ce_create(configuration);
    if (!replacement) return 0;
    if (scene->shape_maps[layer])
        ce_seed_cloud_mask(replacement, scene->shape_maps[layer], CD_SHAPE_WIDTH, CD_SHAPE_HEIGHT,
            CD_SHAPE_WIDTH, scene->image.styles[layer].offset_x / CD_WIDTH,
            scene->image.styles[layer].offset_y / CD_HEIGHT);
    ce_destroy(scene->worlds[layer]);
    scene->worlds[layer] = replacement;
    scene->configured_layers |= 1u << layer;
    cdf_wind(scene);
    return 1;
}

int cdf_set_layer_style(cdf_scene *scene, unsigned layer, const cd_style *style) {
    int moved;
    if (!cdf_ready(scene) || layer >= scene->image.count || !style ||
        style->bands < 2 || style->bands > 16 || style->diagnostic > 2 ||
        style->sampling > CD_SAMPLE_NEAREST || !isfinite(style->offset_x) ||
        !isfinite(style->offset_y) || fabsf(style->offset_x) > 100000 ||
        fabsf(style->offset_y) > 100000) return 0;
    moved = scene->image.styles[layer].offset_x != style->offset_x ||
            scene->image.styles[layer].offset_y != style->offset_y;
    scene->image.styles[layer] = *style;
    if (moved && scene->shape_maps[layer])
        ce_seed_cloud_mask(scene->worlds[layer], scene->shape_maps[layer], CD_SHAPE_WIDTH, CD_SHAPE_HEIGHT,
            CD_SHAPE_WIDTH, style->offset_x / CD_WIDTH, style->offset_y / CD_HEIGHT);
    scene->image.custom_style_mask |= 1u << layer;
    scene->authored_styles |= 1u << layer;
    return 1;
}

static int cdf_wind_cell_valid(const ce_wind_cell *cell) {
    return isfinite(cell->x) && isfinite(cell->y) && isfinite(cell->weight) &&
        fabsf(cell->x) <= 100 && fabsf(cell->y) <= 100 &&
        cell->weight >= 0 && cell->weight <= 1;
}

static int cdf_brush_valid(const cdf_scene *scene, float x, float y,
                            float radius, float opacity) {
    return cdf_ready(scene) && isfinite(x) && isfinite(y) && isfinite(radius) &&
        isfinite(opacity) && x >= 0 && x <= 1 && y >= 0 && y <= 1 &&
        radius > 0 && radius <= 4 && opacity >= 0 && opacity <= 1;
}

static int cdf_brush(cdf_scene *scene, unsigned layer, float x, float y, float radius,
                       float velocity_x, float velocity_y, float opacity, int erase) {
    unsigned column, row, index;
    ce_wind_cell *map;
    double length;
    if (layer >= scene->image.count || !cdf_brush_valid(scene, x, y, radius, opacity) ||
        !isfinite(velocity_x) || !isfinite(velocity_y)) return 0;
    map = cdf_layer_map(scene, layer);
    for (index = 0; index < CDF_WIND_CELLS; ++index)
        if (!cdf_wind_cell_valid(&map[index])) return 0;
    if (!opacity) return 1;
    length = hypot((double)velocity_x, (double)velocity_y);
    if (length > 100) {
        velocity_x = (float)(velocity_x * (100 / length));
        velocity_y = (float)(velocity_y * (100 / length));
    }
    for (row = 0; row < CDF_WIND_ROWS; ++row)
        for (column = 0; column < CDF_WIND_COLUMNS; ++column) {
            float dx = fabsf(((float)column + .5f) / CDF_WIND_COLUMNS - x);
            float dy = ((float)row + .5f) / CDF_WIND_ROWS - y;
            float distance, falloff, amount;
            ce_wind_cell *cell = &map[row * CDF_WIND_COLUMNS + column];
            if (dx > .5f) dx = 1 - dx;
            dx *= (float)CDF_WIND_COLUMNS / CDF_WIND_ROWS;
            distance = sqrtf(dx * dx + dy * dy);
            if (distance >= radius) continue;
            falloff = 1 - distance / radius;
            amount = falloff * falloff * (3 - 2 * falloff) * opacity;
            if (erase) {
                cell->weight *= 1 - amount;
                if (cell->weight < .00001f) memset(cell, 0, sizeof(*cell));
            } else {
                float old_weight = cell->weight * (1 - amount);
                float weight = old_weight + amount;
                if (weight > 0) {
                    cell->x = cdf_clamp((cell->x * old_weight + velocity_x * amount) / weight, -100, 100);
                    cell->y = cdf_clamp((cell->y * old_weight + velocity_y * amount) / weight, -100, 100);
                    cell->weight = cdf_clamp(weight, 0, 1);
                }
            }
        }
    return 1;
}

int cdf_paint_wind(cdf_scene *scene, float x, float y, float radius,
                    float velocity_x, float velocity_y, float opacity) {
    unsigned layer, cell;
    if (!cdf_brush_valid(scene, x, y, radius, opacity) ||
        !isfinite(velocity_x) || !isfinite(velocity_y)) return 0;
    for (layer = 0; layer < scene->image.count; ++layer) {
        const ce_wind_cell *map = cdf_const_layer_map(scene, layer);
        for (cell = 0; cell < CDF_WIND_CELLS; ++cell)
            if (!cdf_wind_cell_valid(&map[cell])) return 0;
    }
    for (layer = 0; layer < scene->image.count; ++layer)
        cdf_brush(scene, layer, x, y, radius, velocity_x, velocity_y, opacity, 0);
    return 1;
}

int cdf_erase_wind(cdf_scene *scene, float x, float y, float radius, float opacity) {
    unsigned layer, cell;
    if (!cdf_brush_valid(scene, x, y, radius, opacity)) return 0;
    for (layer = 0; layer < scene->image.count; ++layer) {
        const ce_wind_cell *map = cdf_const_layer_map(scene, layer);
        for (cell = 0; cell < CDF_WIND_CELLS; ++cell)
            if (!cdf_wind_cell_valid(&map[cell])) return 0;
    }
    for (layer = 0; layer < scene->image.count; ++layer)
        cdf_brush(scene, layer, x, y, radius, 0, 0, opacity, 1);
    return 1;
}

void cdf_clear_wind_map(cdf_scene *scene) {
    if (!cdf_ready(scene)) return;
    memset(scene->wind_maps, 0, scene->image.count * CDF_WIND_CELLS * sizeof(ce_wind_cell));
}

int cdf_paint_layer_wind(cdf_scene *scene, unsigned layer, float x, float y, float radius,
                          float velocity_x, float velocity_y, float opacity) {
    return cdf_brush(scene, layer, x, y, radius, velocity_x, velocity_y, opacity, 0);
}

int cdf_erase_layer_wind(cdf_scene *scene, unsigned layer, float x, float y,
                          float radius, float opacity) {
    return cdf_brush(scene, layer, x, y, radius, 0, 0, opacity, 1);
}

void cdf_clear_layer_wind_map(cdf_scene *scene, unsigned layer) {
    if (cdf_ready(scene) && layer < scene->image.count)
        memset(cdf_layer_map(scene, layer), 0, (CDF_WIND_CELLS * sizeof(ce_wind_cell)));
}

const ce_wind_cell *cdf_get_layer_wind_map(const cdf_scene *scene, unsigned layer) {
    return cdf_ready(scene) && layer < scene->image.count ? cdf_const_layer_map(scene, layer) : NULL;
}

int cdf_set_layer_wind_map(cdf_scene *scene, unsigned layer,
                            const ce_wind_cell *cells, size_t count) {
    size_t i;
    if (!cdf_ready(scene) || layer >= scene->image.count || !cells || count != CDF_WIND_CELLS) return 0;
    for (i = 0; i < count; ++i) if (!cdf_wind_cell_valid(&cells[i])) return 0;
    memmove(cdf_layer_map(scene, layer), cells, (CDF_WIND_CELLS * sizeof(ce_wind_cell)));
    return 1;
}

int cdf_sample_layer_wind(const cdf_scene *scene, unsigned layer, float x, float y,
                     float *velocity_x, float *velocity_y, float *weight) {
    int ix;
    unsigned iy, dx, dy;
    const ce_wind_cell *map;
    float base_x, base_y;
    float px, py, fx, fy, sample_x = 0, sample_y = 0, sample_weight = 0;
    if (!cdf_ready(scene) || layer >= scene->image.count || !velocity_x || !velocity_y || !weight ||
        !isfinite(scene->image.wind) || fabsf(scene->image.wind) > 100 ||
        !isfinite(x) || !isfinite(y) || x < 0 || x > 1 || y < 0 || y > 1) return 0;
    map = cdf_const_layer_map(scene, layer);
    cdf_base_wind(scene, layer, &base_x, &base_y);
    px = x * CDF_WIND_COLUMNS - .5f;
    py = cdf_clamp(y * CDF_WIND_ROWS - .5f, 0, CDF_WIND_ROWS - 1);
    ix = (int)floorf(px); iy = (unsigned)py;
    fx = px - ix; fy = py - iy;
    for (dy = 0; dy < 2; ++dy) for (dx = 0; dx < 2; ++dx) {
        int sx = (ix + (int)dx) % (int)CDF_WIND_COLUMNS;
        unsigned sy = iy + dy < CDF_WIND_ROWS ? iy + dy : iy;
        const ce_wind_cell *cell;
        float coefficient;
        if (sx < 0) sx += CDF_WIND_COLUMNS;
        cell = &map[sy * CDF_WIND_COLUMNS + (unsigned)sx];
        if (!cdf_wind_cell_valid(cell)) return 0;
        coefficient = (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy) * cell->weight;
        sample_x += cell->x * coefficient;
        sample_y += cell->y * coefficient;
        sample_weight += coefficient;
    }
    *velocity_x = base_x * (1 - sample_weight) + sample_x;
    *velocity_y = base_y * (1 - sample_weight) + sample_y;
    *weight = sample_weight;
    return 1;
}

int cdf_mean_layer_wind(const cdf_scene *scene, unsigned layer, float *velocity_x,
                   float *velocity_y, float *speed) {
    unsigned i;
    const ce_wind_cell *map;
    float base_x, base_y;
    double x = 0, y = 0, squared = 0;
    if (!cdf_ready(scene) || layer >= scene->image.count || !velocity_x || !velocity_y || !speed ||
        !isfinite(scene->image.wind) || fabsf(scene->image.wind) > 100) return 0;
    map = cdf_const_layer_map(scene, layer);
    cdf_base_wind(scene, layer, &base_x, &base_y);
    for (i = 0; i < CDF_WIND_CELLS; ++i) {
        const ce_wind_cell *cell = &map[i];
        double vx, vy;
        if (!cdf_wind_cell_valid(cell)) return 0;
        vx = base_x * (1 - cell->weight) + cell->x * cell->weight;
        vy = base_y * (1 - cell->weight) + cell->y * cell->weight;
        x += vx; y += vy; squared += vx * vx + vy * vy;
    }
    *velocity_x = (float)(x / CDF_WIND_CELLS);
    *velocity_y = (float)(y / CDF_WIND_CELLS);
    *speed = (float)sqrt(squared / CDF_WIND_CELLS);
    return 1;
}

int cdf_sample_wind(const cdf_scene *scene, float x, float y,
                     float *velocity_x, float *velocity_y, float *weight) {
    return cdf_sample_layer_wind(scene, scene && scene->image.count ? scene->image.count - 1 : 0, x, y, velocity_x, velocity_y, weight);
}

int cdf_mean_wind(const cdf_scene *scene, float *velocity_x,
                   float *velocity_y, float *speed) {
    return cdf_mean_layer_wind(scene, scene && scene->image.count ? scene->image.count - 1 : 0, velocity_x, velocity_y, speed);
}

int cdf_render(const cdf_scene *scene, uint8_t *out, uint8_t *scratch,
                unsigned width, unsigned height, size_t stride) {
    if (!cdf_ready(scene) || scene->renderer > CDF_RENDER_LEGACY) return 0;
    if (scene->renderer == CDF_RENDER_CURRENT)
        return cdv_render(&scene->image, out, scratch, width, height, stride);
    return cdv_render_legacy(&scene->image, out, scratch, width, height, stride);
}

int cdf_render_transparent(const cdf_scene *scene, uint8_t *out, uint8_t *scratch,
                            unsigned width, unsigned height, size_t stride) {
    if (!cdf_ready(scene)) return 0;
    return cdv_render_transparent(&scene->image, scene->renderer == CDF_RENDER_LEGACY,
                                   out, scratch, width, height, stride);
}

int cdf_render_layer(const cdf_scene *scene, unsigned layer, uint8_t *out,
                      unsigned width, unsigned height, size_t stride) {
    if (!cdf_ready(scene) || layer >= scene->image.count) return 0;
    return cdv_render_layer(&scene->image, layer, scene->renderer == CDF_RENDER_LEGACY,
                             out, width, height, stride);
}

unsigned cdf_palette(const cdf_scene *scene, uint8_t palette[768]) {
    if (!cdf_ready(scene)) return 0;
    return scene->renderer == CDF_RENDER_LEGACY ?
        cdv_palette(&scene->image, 1, palette) : cdv_palette(&scene->image, 0, palette);
}

size_t cdf_memory_bytes(const cdf_scene *scene) {
    unsigned layer;
    size_t bytes = 0;
    if (!scene) return 0;
    bytes = sizeof(*scene) + scene->image.count * (sizeof(cd_bank) + sizeof(cd_style) + sizeof(cd_motion) + 1 + sizeof(ce_world *) + sizeof(uint8_t *) + CDF_WIND_CELLS * sizeof(ce_wind_cell));
    for (layer = 0; layer < scene->image.count; ++layer)
        bytes += ce_memory_bytes(scene->worlds[layer]);
    for (layer = 0; layer < scene->image.count; ++layer)
        if (scene->shape_maps[layer]) bytes += CD_SHAPE_BYTES;
    return bytes;
}

#include "cloud_state_io.h"

size_t cdf_state_bytes(const cdf_scene *scene) {
    unsigned layer;
    size_t bytes = 52;
    if (!cdf_ready(scene)) return 0;
    for (layer = 0; layer < scene->image.count; ++layer)
        bytes += 360 + CDF_WIND_CELLS * 12 + ce_state_bytes(scene->worlds[layer]) +
            (scene->shape_maps[layer] ? CD_SHAPE_BYTES : 0);
    return bytes;
}

static void cdf_state_style(cs_io *io, cd_style *style) {
    uint32_t diagnostic = style->diagnostic;
    cs_bytes(io, style->shadow, 3); cs_bytes(io, style->middle, 3); cs_bytes(io, style->highlight, 3);
    cs_bytes(io, &style->opacity, 1); cs_bytes(io, &style->bands, 1); cs_bytes(io, &style->sampling, 1);
    cs_u32(io, &diagnostic); style->diagnostic = diagnostic;
    cs_float(io, &style->offset_x); cs_float(io, &style->offset_y);
}

int cdf_write_state(const cdf_scene *scene, void *output, size_t bytes) {
    cs_io io;
    unsigned layer, i;
    uint32_t value, crc = 0;
    size_t size = cdf_state_bytes(scene);
    if (!size || !output || bytes < size) return 0;
    io.data = (uint8_t *)output; io.at = 0; io.size = size; io.reading = 0; io.failed = 0;
    cs_bytes(&io, (void *)"CDFSTATE", 8); value = 1; cs_u32(&io, &value); cs_u32(&io, &crc);
#define CDF_WRITE(value_) do { value = (uint32_t)(value_); cs_u32(&io, &value); } while (0)
    CDF_WRITE(scene->image.count); CDF_WRITE(scene->image.seed);
    cs_float(&io, (float *)&scene->image.wind); cs_double(&io, (double *)&scene->accumulator);
    CDF_WRITE(scene->renderer | (scene->motion_mode << 8) | (scene->image.deformation_enabled << 16));
    CDF_WRITE(scene->configured_layers); CDF_WRITE(scene->authored_styles); CDF_WRITE(scene->image.custom_style_mask);
    for (layer = 0; layer < scene->image.count; ++layer) {
        cd_style style = scene->image.styles[layer];
        CDF_WRITE(scene->image.banks[layer].seed); CDF_WRITE(scene->image.profiles[layer]);
        cdf_state_style(&io, &style);
        for (i = 0; i < CD_MOTION_NODES; ++i) {
            cs_float(&io, &scene->image.motion[layer].x[i]); cs_float(&io, &scene->image.motion[layer].y[i]);
        }
        for (i = 0; i < CDF_WIND_CELLS; ++i) {
            ce_wind_cell cell = scene->wind_maps[layer * CDF_WIND_CELLS + i];
            cs_float(&io, &cell.x); cs_float(&io, &cell.y); cs_float(&io, &cell.weight);
        }
        CDF_WRITE(scene->shape_maps[layer] ? CD_SHAPE_BYTES : 0);
        if (scene->shape_maps[layer]) cs_bytes(&io, scene->shape_maps[layer], CD_SHAPE_BYTES);
        value = (uint32_t)ce_state_bytes(scene->worlds[layer]); cs_u32(&io, &value);
        if (value > io.size - io.at || !ce_write_state(scene->worlds[layer], io.data + io.at, value)) return 0;
        io.at += value;
    }
#undef CDF_WRITE
    if (io.failed || io.at != size) return 0;
    crc = cs_crc(io.data + 16, size - 16); io.at = 12; cs_u32(&io, &crc);
    return 1;
}

int cdf_read_state(cdf_scene *scene, const void *data, size_t bytes, void *scratch, size_t scratch_bytes) {
    cdf_scene next = {0};
    cs_io io;
    uint32_t version = 0, crc = 0, count = 0, seed = 0, flags = 0, value = 0;
    unsigned layer, i;
    if (!cdf_workspace_valid(scene, scratch, scratch_bytes) || !data ||
        cdf_overlap(data, bytes, scratch, cd_bake_scratch_bytes()) || bytes < 52 ||
        bytes > 1024u * 1024u * 1024u || memcmp(data, "CDFSTATE", 8)) return 0;
    io.data = (uint8_t *)data; io.at = 8; io.size = bytes; io.reading = 1; io.failed = 0;
    cs_u32(&io, &version); cs_u32(&io, &crc);
    if (version != 1 || crc != cs_crc(io.data + 16, bytes - 16)) return 0;
    cs_u32(&io, &count); cs_u32(&io, &seed);
    if (!cdf_prepare(&next, seed, count)) return 0;
    cs_float(&io, &next.image.wind); cs_double(&io, &next.accumulator); cs_u32(&io, &flags);
    next.renderer = flags & 255; next.motion_mode = (flags >> 8) & 255;
    next.image.deformation_enabled = (int)(flags >> 16);
    cs_u32(&io, &next.configured_layers); cs_u32(&io, &next.authored_styles); cs_u32(&io, &next.image.custom_style_mask);
    if (io.failed || fabsf(next.image.wind) > 100 || next.accumulator < 0 || next.accumulator >= (double)(1.0f / 30) ||
        next.renderer > 1 || next.motion_mode > 1 || next.image.deformation_enabled > 1 ||
        ((next.configured_layers | next.authored_styles | next.image.custom_style_mask) & ~((1u << count) - 1))) goto failed;
    for (layer = 0; layer < count; ++layer) {
        uint32_t bank_seed = 0, profile = 0;
        cd_style *style = &next.image.styles[layer];
        cs_u32(&io, &bank_seed); cs_u32(&io, &profile);
        if (profile >= 3) goto failed;
        next.image.profiles[layer] = (uint8_t)profile;
        cdf_state_style(&io, style);
        if (style->bands < 2 || style->bands > 16 || style->sampling > CD_SAMPLE_NEAREST || style->diagnostic > 2 ||
            fabsf(style->offset_x) > 100000 || fabsf(style->offset_y) > 100000) goto failed;
        for (i = 0; i < CD_MOTION_NODES; ++i) {
            cs_float(&io, &next.image.motion[layer].x[i]); cs_float(&io, &next.image.motion[layer].y[i]);
        }
        if (!cd_motion_is_valid(&next.image.motion[layer])) goto failed;
        for (i = 0; i < CDF_WIND_CELLS; ++i) {
            ce_wind_cell *cell = &next.wind_maps[layer * CDF_WIND_CELLS + i];
            cs_float(&io, &cell->x); cs_float(&io, &cell->y); cs_float(&io, &cell->weight);
            if (!cdf_wind_cell_valid(cell)) goto failed;
        }
        cs_u32(&io, &value);
        if (value && value != CD_SHAPE_BYTES) goto failed;
        if (value) {
            next.shape_maps[layer] = (uint8_t *)malloc(value); if (!next.shape_maps[layer]) goto failed;
            cs_bytes(&io, next.shape_maps[layer], value);
        }
        cs_u32(&io, &value);
        if (io.failed || value > io.size - io.at) goto failed;
        next.worlds[layer] = ce_read_state(io.data + io.at, value);
        if (!next.worlds[layer]) goto failed;
        io.at += value;
        if (next.shape_maps[layer]) {
            if (!cd_bake_shape_with_scratch(&next.image.banks[layer], bank_seed,
                (cd_depth_profile)(CD_DEPTH_FAR + profile), next.shape_maps[layer], NULL, scratch, scratch_bytes)) goto failed;
        } else if (!cd_bake_depth_with_scratch(&next.image.banks[layer], bank_seed,
                (cd_depth_profile)(CD_DEPTH_FAR + profile), NULL, scratch, scratch_bytes)) goto failed;
    }
    if (io.failed || io.at != bytes) goto failed;
    cdf_destroy(scene); *scene = next;
    return 1;
failed:
    cdf_destroy(&next); return 0;
}
