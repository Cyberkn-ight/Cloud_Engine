#ifndef CLOUD_DENSITY_H
#define CLOUD_DENSITY_H

#include <stddef.h>
#include <stdint.h>



#define CD_WIDTH 256u
#define CD_HEIGHT 128u
#define CD_SHAPE_WIDTH 128u
#define CD_SHAPE_HEIGHT 72u
#define CD_SHAPE_BYTES (CD_SHAPE_WIDTH * CD_SHAPE_HEIGHT)
typedef struct cd_bank {
    uint16_t pixels[CD_WIDTH * CD_HEIGHT];
    uint32_t seed;
} cd_bank;

typedef struct cd_bake_stats {
    size_t authoring_scratch_bytes;
    double density_seconds, lighting_seconds, projection_seconds;


    unsigned medium_kernels, fine_kernels;
    float medium_min_pixels, medium_max_pixels, fine_min_pixels, fine_max_pixels;
} cd_bake_stats;


typedef enum cd_depth_profile {
    CD_DEPTH_DEFAULT = 0,
    CD_DEPTH_FAR = 1,
    CD_DEPTH_MIDDLE = 2,
    CD_DEPTH_NEAR = 3
} cd_depth_profile;

typedef enum cd_sampling {
    CD_SAMPLE_LINEAR = 0,
    CD_SAMPLE_CRISP = 1,
    CD_SAMPLE_NEAREST = 2
} cd_sampling;

typedef struct cd_style {
    uint8_t shadow[3], middle[3], highlight[3];
    uint8_t opacity, bands;
    uint8_t sampling;
    unsigned diagnostic;
    float offset_x, offset_y;
} cd_style;

#define CD_MOTION_COLUMNS 8u
#define CD_MOTION_ROWS 5u
#define CD_MOTION_NODES (CD_MOTION_COLUMNS * CD_MOTION_ROWS)
#define CD_MOTION_MAX_DISPLACEMENT 2.5f


typedef struct cd_motion {
    float x[CD_MOTION_NODES], y[CD_MOTION_NODES];
} cd_motion;

int cd_motion_is_valid(const cd_motion *motion);


int cd_motion_update(cd_motion *motion, const float targets[CD_MOTION_NODES][2],
                     float seconds);



size_t cd_bake_scratch_bytes(void);
size_t cd_bake_scratch_alignment(void);



int cd_bake_with_scratch(cd_bank *bank, uint32_t seed, cd_bake_stats *stats,
                         void *scratch, size_t scratch_bytes);


int cd_bake_depth_with_scratch(cd_bank *bank, uint32_t seed, cd_depth_profile depth,
                               cd_bake_stats *stats, void *scratch, size_t scratch_bytes);
int cd_bake_shape_with_scratch(cd_bank *bank, uint32_t seed, cd_depth_profile depth,
                               const uint8_t *shape, cd_bake_stats *stats,
                               void *scratch, size_t scratch_bytes);


int cd_bake(cd_bank *bank, uint32_t seed, cd_bake_stats *stats);
cd_style cd_style_default(void);

void cd_palette(const cd_style *style, uint8_t palette[16][3]);
int cd_render_cache(const cd_bank *bank, int legacy, uint8_t *rgba);



void cd_render(const cd_bank *bank, const cd_style *style, uint8_t *rgba,
               unsigned width, unsigned height, size_t stride);


void cd_render_motion(const cd_bank *bank, const cd_style *style, const cd_motion *motion,
                      uint8_t *rgba, unsigned width, unsigned height, size_t stride);




void cd_render_legacy_motion(const cd_bank *bank, const cd_style *style,
                              const cd_motion *motion,
                              uint8_t *rgba, unsigned width, unsigned height, size_t stride);

#endif
