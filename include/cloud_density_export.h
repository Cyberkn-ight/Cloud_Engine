#ifndef CLOUD_DENSITY_EXPORT_H
#define CLOUD_DENSITY_EXPORT_H

#include "cloud_density_flow.h"
#include <stdio.h>




typedef struct cde_export cde_export;




cde_export *cde_begin(const cdf_scene *scene, FILE *file,
                      unsigned width, unsigned height);

cde_export *cde_begin_loop(const cdf_scene *scene, FILE *file,
                           unsigned width, unsigned height);

cde_export *cde_begin_physics_loop(const cdf_scene *scene, FILE *file,
                                   unsigned width, unsigned height);







int cde_step(cde_export *job, uint8_t *layer_scratch, size_t bytes);




int cde_finish(cde_export *job);


size_t cde_memory_bytes(const cde_export *job);
unsigned cde_frames_written(const cde_export *job);

unsigned cde_total_frames(const cde_export *job);
unsigned cde_duration_centiseconds(const cde_export *job);

#endif
