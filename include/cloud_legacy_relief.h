#ifndef CLOUD_LEGACY_RELIEF_H
#define CLOUD_LEGACY_RELIEF_H

#include <stdint.h>



#define CLR_SIDE 128u
typedef struct clr_relief {
    uint8_t height[CLR_SIDE * CLR_SIDE];
} clr_relief;

void clr_prepare(clr_relief *relief, uint32_t seed);




float clr_shade(const clr_relief *relief, float tx, float ty,
                float coverage, float gx, float gy);



float clr_shade_grid(const clr_relief *relief, unsigned x, unsigned y,
                     float coverage, float gx, float gy);

#endif
