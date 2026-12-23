#ifndef CLOUD_DENSITY_FLOW_H
#define CLOUD_DENSITY_FLOW_H

#include "cloud_density_scene.h"
#include "cloud_engine.h"






typedef enum cdf_renderer {
    CDF_RENDER_CURRENT = 0,
    CDF_RENDER_LEGACY = 1
} cdf_renderer;

typedef enum cdf_motion_mode {
    CDF_MOTION_GENTLE = 0,
    CDF_MOTION_PHYSICS = 1
} cdf_motion_mode;

#define CDF_WIND_COLUMNS 32u
#define CDF_WIND_ROWS 18u
#define CDF_WIND_CELLS (CDF_WIND_COLUMNS * CDF_WIND_ROWS)

typedef struct cdf_scene {
    cd_stack image;
    ce_world **worlds;
    double accumulator;
    unsigned renderer;
    unsigned motion_mode;
    unsigned configured_layers;
    unsigned authored_styles;
    uint8_t **shape_maps;
    ce_wind_cell *wind_map;
    ce_wind_cell *wind_maps;
} cdf_scene;





int cdf_prepare(cdf_scene *scene, uint32_t seed, unsigned count);
int cdf_prewarm_step(cdf_scene *scene, void *scratch, size_t bytes);
int cdf_init_count(cdf_scene *scene, uint32_t seed, unsigned count, void *scratch, size_t bytes);
int cdf_resize(cdf_scene *scene, unsigned count, void *scratch, size_t bytes);
int cdf_remap(cdf_scene *scene, const int *order, unsigned count, void *scratch, size_t bytes);
int cdf_init(cdf_scene *scene, uint32_t seed, void *scratch, size_t bytes);
int cdf_clone_image(cdf_scene *destination, const cdf_scene *source);
int cdf_clone(cdf_scene *destination, const cdf_scene *source);
void cdf_destroy(cdf_scene *scene);



int cdf_reset(cdf_scene *scene, uint32_t seed, void *scratch, size_t bytes);




void cdf_advance(cdf_scene *scene, float seconds);
unsigned cdf_advance_limited(cdf_scene *scene, float seconds, unsigned physics_ticks);


int cdf_emit(cdf_scene *scene, float normalized_x, float normalized_y);

int cdf_set_renderer(cdf_scene *scene, unsigned renderer);

int cdf_set_motion_mode(cdf_scene *scene, unsigned mode);
unsigned cdf_get_motion_mode(const cdf_scene *scene);
int cdf_get_layer_configuration(const cdf_scene *scene, unsigned layer, ce_config *configuration);
int cdf_configure_layer(cdf_scene *scene, unsigned layer, const ce_config *configuration);
int cdf_set_layer_style(cdf_scene *scene, unsigned layer, const cd_style *style);
int cdf_set_layer_shape(cdf_scene *scene, unsigned layer, const uint8_t *mask,
                         size_t count, void *scratch, size_t scratch_bytes);
const uint8_t *cdf_get_layer_shape(const cdf_scene *scene, unsigned layer);
int cdf_shape_position(const cdf_scene *scene, unsigned layer, float x, float y,
                         float position[2]);
int cdf_paint_wind(cdf_scene *scene, float x, float y, float radius,
                    float velocity_x, float velocity_y, float opacity);
int cdf_erase_wind(cdf_scene *scene, float x, float y, float radius, float opacity);
void cdf_clear_wind_map(cdf_scene *scene);
int cdf_sample_wind(const cdf_scene *scene, float x, float y,
                     float *velocity_x, float *velocity_y, float *weight);
int cdf_mean_wind(const cdf_scene *scene, float *velocity_x,
                   float *velocity_y, float *speed);
int cdf_paint_layer_wind(cdf_scene *scene, unsigned layer, float x, float y, float radius,
                          float velocity_x, float velocity_y, float opacity);
int cdf_erase_layer_wind(cdf_scene *scene, unsigned layer, float x, float y,
                          float radius, float opacity);
void cdf_clear_layer_wind_map(cdf_scene *scene, unsigned layer);
int cdf_sample_layer_wind(const cdf_scene *scene, unsigned layer, float x, float y,
                           float *velocity_x, float *velocity_y, float *weight);
int cdf_mean_layer_wind(const cdf_scene *scene, unsigned layer, float *velocity_x,
                         float *velocity_y, float *speed);
const ce_wind_cell *cdf_get_layer_wind_map(const cdf_scene *scene, unsigned layer);
int cdf_set_layer_wind_map(cdf_scene *scene, unsigned layer,
                            const ce_wind_cell *cells, size_t count);

int cdf_render(const cdf_scene *scene, uint8_t *out, uint8_t *scratch,
                unsigned width, unsigned height, size_t stride);
int cdf_render_transparent(const cdf_scene *scene, uint8_t *out, uint8_t *scratch,
                            unsigned width, unsigned height, size_t stride);
int cdf_render_layer(const cdf_scene *scene, unsigned layer, uint8_t *out,
                      unsigned width, unsigned height, size_t stride);

unsigned cdf_palette(const cdf_scene *scene, uint8_t palette[768]);

size_t cdf_state_bytes(const cdf_scene *scene);
int cdf_write_state(const cdf_scene *scene, void *output, size_t bytes);
int cdf_read_state(cdf_scene *scene, const void *data, size_t bytes, void *scratch, size_t scratch_bytes);

size_t cdf_memory_bytes(const cdf_scene *scene);

#endif
