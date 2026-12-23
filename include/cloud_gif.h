#ifndef CLOUD_GIF_H
#define CLOUD_GIF_H





#include "cloud_engine.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ce_gif_writer ce_gif_writer;





uint32_t ce_gif_palette_from_style(const ce_render_style *style,
                                  uint8_t palette[768]);







ce_gif_writer *ce_gif_begin(FILE *file, uint32_t width, uint32_t height,
                           const uint8_t *palette, uint32_t color_count,
                           int transparent_index, uint16_t loop_count);
ce_gif_writer *ce_gif_open(const char *path, uint32_t width, uint32_t height,
                          const uint8_t *palette, uint32_t color_count,
                          int transparent_index, uint16_t loop_count);






int ce_gif_frame(ce_gif_writer *writer, const uint8_t *rgba,
                 size_t stride, uint16_t delay_cs);





int ce_gif_close(ce_gif_writer *writer);


size_t ce_gif_memory_bytes(void);

#ifdef __cplusplus
}
#endif
#endif
