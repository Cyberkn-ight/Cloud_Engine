#ifndef CLOUD_ENGINE_H
#define CLOUD_ENGINE_H







#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(CE_SHARED)
# if defined(CE_BUILD)
#  define CE_API __declspec(dllexport)
# else
#  define CE_API __declspec(dllimport)
# endif
#elif defined(__GNUC__) && defined(CE_SHARED)
# define CE_API __attribute__((visibility("default")))
#else
# define CE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define CE_VERSION_MAJOR 1
#define CE_VERSION_MINOR 1
#define CE_VERSION_PATCH 5

typedef struct ce_world ce_world;

typedef enum ce_result {
    CE_OK = 0,
    CE_INVALID_ARGUMENT = 1,
    CE_BUFFER_TOO_SMALL = 2
} ce_result;

typedef struct ce_config {
    uint32_t width;
    uint32_t height;
    uint32_t seed;
    uint32_t pressure_iterations;
    uint32_t max_substeps;
    float cell_size;
    float fixed_dt;
    float wind_x;
    float wind_y;
    float buoyancy;
    float latent_heat;
    float cooling;
    float condensation_rate;
    float evaporation_rate;
    float velocity_damping;
    float condensate_fall;
    float coverage;
} ce_config;

typedef struct ce_render_style {
    uint8_t sky_bottom[3];
    uint8_t sky_top[3];
    uint8_t shadow[3];
    uint8_t midtone[3];
    uint8_t highlight[3];
    uint8_t bands;
    uint8_t transparent_sky;
    float exposure;
    float detail;
    float light_x;
    float light_y;
    float light_z;
    float offset_x;
    float offset_y;
} ce_render_style;

typedef struct ce_sample {
    float velocity_x;
    float velocity_y;
    float temperature;
    float vapor;
    float condensate;
} ce_sample;

typedef struct ce_wind_cell {
    float x, y, weight;
} ce_wind_cell;

typedef struct ce_wind_field {
    uint32_t width, height;
    const ce_wind_cell *cells;
    float scale;
} ce_wind_field;

typedef struct ce_stats {
    uint64_t steps;
    double simulated_seconds;
    double dropped_seconds;
    float max_speed;
    float mean_condensate;
} ce_stats;

CE_API ce_config ce_config_default(void);
CE_API ce_render_style ce_render_style_default(void);







CE_API size_t ce_memory_alignment(void);
CE_API size_t ce_memory_required(const ce_config *config);
CE_API ce_world *ce_init(void *memory, size_t bytes, const ce_config *config);
CE_API ce_world *ce_create(const ce_config *config);


CE_API ce_world *ce_clone(const ce_world *world);
CE_API size_t ce_state_bytes(const ce_world *world);
CE_API int ce_write_state(const ce_world *world, void *output, size_t bytes);
CE_API ce_world *ce_read_state(const void *data, size_t bytes);
CE_API void ce_destroy(ce_world *world);
CE_API size_t ce_memory_bytes(const ce_world *world);
CE_API ce_result ce_get_config(const ce_world *world, ce_config *configuration);
CE_API ce_result ce_seed_cloud_mask(ce_world *world, const uint8_t *mask,
                                    uint32_t width, uint32_t height, size_t stride,
                                    float offset_x, float offset_y);


CE_API void ce_reset(ce_world *world, uint32_t seed);


CE_API uint32_t ce_advance(ce_world *world, float elapsed_seconds);
CE_API uint32_t ce_advance_with_wind_field(ce_world *world, float elapsed_seconds,
                                          const ce_wind_field *field);
CE_API void ce_set_wind(ce_world *world, float x, float y);
CE_API void ce_set_wind_shear(ce_world *world, float amplitude);



CE_API ce_result ce_emit(ce_world *world, float x, float y, float radius,
                         float vapor, float heat);
CE_API ce_result ce_sample_at(const ce_world *world, float x, float y,
                              ce_sample *sample);
CE_API ce_stats ce_get_stats(const ce_world *world);






CE_API ce_result ce_render_rgba8(const ce_world *world,
                                const ce_render_style *style,
                                uint8_t *pixels, uint32_t width,
                                uint32_t height, size_t stride);

#ifdef __cplusplus
}
#endif
#endif
