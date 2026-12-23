#ifndef CLOUD_DENSITY_SCENE_H
#define CLOUD_DENSITY_SCENE_H

#include "cloud_density.h"



#define CDS_LAYERS 3u

typedef struct cd_scene {
    cd_bank banks[CDS_LAYERS];
    cd_style styles[CDS_LAYERS];
    cd_motion motion[CDS_LAYERS];
    uint32_t seed;
    float wind;
    int deformation_enabled;
    unsigned custom_style_mask;
} cd_scene;

#define CD_MAX_LAYERS 24u

typedef struct cd_stack {
    cd_bank *banks;
    cd_style *styles;
    cd_motion *motion;
    uint8_t *profiles;
    unsigned count;
    uint32_t seed;
    float wind;
    int deformation_enabled;
    unsigned custom_style_mask;
} cd_stack;

cd_style cdv_default_style(unsigned layer);
uint32_t cdv_default_salt(unsigned layer);
void cdv_snapshot(const cd_stack *stack, cd_scene *scene);
void cdv_advance(cd_stack *scene, float seconds);
int cdv_render_style(const cd_stack *scene, unsigned layer, int legacy, cd_style *style);
int cdv_render(const cd_stack *scene, uint8_t *out, uint8_t *scratch, unsigned width, unsigned height, size_t stride);
int cdv_render_legacy(const cd_stack *scene, uint8_t *out, uint8_t *scratch, unsigned width, unsigned height, size_t stride);
int cdv_render_transparent(const cd_stack *scene, int legacy, uint8_t *out, uint8_t *scratch, unsigned width, unsigned height, size_t stride);
int cdv_render_layer(const cd_stack *scene, unsigned layer, int legacy, uint8_t *out, unsigned width, unsigned height, size_t stride);
unsigned cdv_palette(const cd_stack *scene, int legacy, uint8_t palette[768]);

int cds_render_style(const cd_scene *scene, unsigned layer, int legacy, cd_style *style);


int cds_generate(cd_scene *scene, uint32_t seed);


int cds_generate_with_scratch(cd_scene *scene, uint32_t seed,
                               void *scratch, size_t scratch_bytes);

void cds_advance(cd_scene *scene, float seconds);

int cds_render(const cd_scene *scene, uint8_t *out, uint8_t *scratch,
               unsigned width, unsigned height, size_t stride);

int cds_render_legacy(const cd_scene *scene,
                       uint8_t *out, uint8_t *scratch,
                       unsigned width, unsigned height, size_t stride);

int cds_render_transparent(const cd_scene *scene, int legacy,
                            uint8_t *out, uint8_t *scratch,
                            unsigned width, unsigned height, size_t stride);
int cds_render_layer(const cd_scene *scene, unsigned layer, int legacy,
                      uint8_t *out, unsigned width, unsigned height, size_t stride);

unsigned cds_palette(const cd_scene *scene, uint8_t palette[768]);

unsigned cds_palette_legacy(const cd_scene *scene, uint8_t palette[768]);

#endif
