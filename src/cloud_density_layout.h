#ifndef CLOUD_DENSITY_LAYOUT_H
#define CLOUD_DENSITY_LAYOUT_H


#include <stdint.h>
#include "cloud_density.h"

#define CD_LAYOUT_WIDTH 192u
#define CD_LAYOUT_HEIGHT 108u
#define CD_LAYOUT_MAX_GUIDES 18u
#define CD_LAYOUT_MAX_FORMS 3u
#define CD_LAYOUT_DETAIL_MARGIN 10.0f

typedef struct cd_shape_guide { float x, y, rx, ry; } cd_shape_guide;
typedef struct cd_form {
    unsigned first_guide, guide_count;
    float x, y, half_width, half_height;
} cd_form;

typedef struct cd_layout {
    cd_shape_guide guides[CD_LAYOUT_MAX_GUIDES];
    cd_form forms[CD_LAYOUT_MAX_FORMS];
    unsigned count, form_count;
} cd_layout;



void cd_layout_generate(uint32_t seed, cd_layout *layout);
void cd_layout_generate_depth(uint32_t seed, cd_depth_profile depth, cd_layout *layout);

#endif
