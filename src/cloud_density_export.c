#include "cloud_density_export.h"
#include "cloud_gif.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { CDE_FRAMES = 90, CDE_FPS = 15, CDE_MAX_LOOP_FRAMES = 54000 };

struct cde_export {
    cdf_scene snapshot;
    ce_gif_writer *writer;
    uint8_t *pixels;
    size_t frame_bytes;
    unsigned width, height, frames;
    int failed;
    unsigned total_frames, duration_centiseconds;
    int loop;
    float initial_x[CD_MAX_LAYERS], direction[CD_MAX_LAYERS];
    unsigned turns[CD_MAX_LAYERS];
    cd_motion *initial_motion;
};

static size_t cde_storage_bytes(const cde_export *job) {
    return sizeof(*job) + (job->initial_motion ? sizeof(cd_motion) * job->snapshot.image.count : 0);
}

static int cde_overlaps(const void *a, size_t a_bytes, const void *b, size_t b_bytes) {
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return x <= y ? y - x < a_bytes : x - y < b_bytes;
}

static int cde_scene_valid(const cdf_scene *scene) {
    const double fixed_dt = (double)(1.0f / 30.0f);
    unsigned i;
    float mean_x, mean_y, speed;
    if (!scene || !scene->image.count || scene->image.count > CD_MAX_LAYERS || scene->renderer > CDF_RENDER_LEGACY ||
        !isfinite(scene->image.wind) || fabsf(scene->image.wind) > 100 ||
        !isfinite(scene->accumulator) || scene->accumulator < 0 ||
        scene->accumulator >= fixed_dt ||
        scene->motion_mode > CDF_MOTION_PHYSICS ||
        (scene->image.custom_style_mask & ~((1u << scene->image.count) - 1u)) ||
        (scene->image.deformation_enabled != 0 && scene->image.deformation_enabled != 1)) return 0;
    for (i = 0; i < scene->image.count; ++i) {
        const cd_style *style = &scene->image.styles[i];
        if (!scene->worlds[i] || style->bands < 2 || style->bands > 16 ||
            style->diagnostic > 2 || style->sampling > CD_SAMPLE_NEAREST ||
            !isfinite(style->offset_x) || !isfinite(style->offset_y) ||
            fabsf(style->offset_x) > 100000 || fabsf(style->offset_y) > 100000 ||
            !cd_motion_is_valid(&scene->image.motion[i]) ||
            !cdf_mean_layer_wind(scene, i, &mean_x, &mean_y, &speed)) return 0;
    }
    return 1;
}

static cde_export *cde_begin_mode(const cdf_scene *scene, FILE *file,
                                  unsigned width, unsigned height, int loop) {
    cde_export *job;
    uint8_t palette[768];
    unsigned colors, layer, frames = CDE_FRAMES;
    float mean_x[CD_MAX_LAYERS] = {0}, mean_y, field_speed[CD_MAX_LAYERS];
    unsigned loop_turns[CD_MAX_LAYERS] = {0};
    if (!file || !width || !height || width > 2048 || height > 2048 ||
        !cde_scene_valid(scene)) return NULL;
    if (loop == 2 && (!scene->image.deformation_enabled ||
        scene->motion_mode != CDF_MOTION_PHYSICS)) return NULL;
    if (loop) {
        double speed;
        for (layer = 0; layer < scene->image.count; ++layer)
            if (!cdf_mean_layer_wind(scene, layer, &mean_x[layer], &mean_y, &field_speed[layer])) return NULL;
        speed = fabs((double)mean_x[scene->image.count - 1]);
        if (speed < .00001) for (layer = 0; layer < scene->image.count; ++layer)
            if (fabs((double)mean_x[layer]) > speed) speed = fabs((double)mean_x[layer]);
        if (loop == 2 && speed < .00001) for (layer = 0; layer < scene->image.count; ++layer)
            if (field_speed[layer] > speed) speed = field_speed[layer];
        double count;
        static const float profile_speed[3] = {.22f,.52f,1};
        static const unsigned profile_turns[3] = {1,2,4};
        if (scene->image.count == 3 && scene->image.profiles[0] == 0 && scene->image.profiles[1] == 1 && scene->image.profiles[2] == 2) {
            for (layer = 0; layer < 3; ++layer) loop_turns[layer] = profile_turns[layer];
            count = speed < .00001 ? 1 : ceil(512.0 * CDE_FPS / speed);
        } else {
            unsigned maximum_turns = 1;
            speed = 0;
            for (layer = 0; layer < scene->image.count; ++layer) {
                unsigned role = scene->image.profiles[layer];
                double effective = fabs((double)mean_x[layer] * profile_speed[role]);
                if (effective > speed) speed = effective;
                if (profile_turns[role] > maximum_turns) maximum_turns = profile_turns[role];
            }
            if (speed < .00001 && loop == 2) for (layer = 0; layer < scene->image.count; ++layer) {
                double effective = field_speed[layer] * profile_speed[scene->image.profiles[layer]];
                if (effective > speed) speed = effective;
            }
            for (layer = 0; layer < scene->image.count; ++layer) {
                double ratio = speed < .00001 ? 0 : fabs((double)mean_x[layer] * profile_speed[scene->image.profiles[layer]]) / speed;
                loop_turns[layer] = ratio < .00001 ? 0 : (unsigned)fmax(1, floor(ratio * maximum_turns + .5));
            }
            count = speed < .00001 ? 1 : ceil(128.0 * maximum_turns * CDE_FPS / speed);
        }
        if (count > CDE_MAX_LOOP_FRAMES) return NULL;
        frames = (unsigned)count;
        if (frames == 1) loop = 1;
    }
    job = (cde_export *)calloc(1, sizeof(*job) +
        (loop == 2 ? sizeof(cd_motion) * scene->image.count : 0));
    if (!job) return NULL;
    job->width = width; job->height = height;
    job->loop = loop;
    job->total_frames = frames;
    job->duration_centiseconds = loop && frames == 1 ? 600 :
        (unsigned)(((uint64_t)frames * 100u + CDE_FPS / 2u) / CDE_FPS);
    job->frame_bytes = (size_t)width * height * 4;
    job->pixels = (uint8_t *)malloc(job->frame_bytes);
    if (!job->pixels) goto failed;
    if (loop == 1) {
        if (!cdf_clone_image(&job->snapshot, scene)) goto failed;
    } else if (!cdf_clone(&job->snapshot, scene)) goto failed;
    if (loop) {
        for (layer = 0; layer < scene->image.count; ++layer) {
            job->direction[layer] = fabsf(mean_x[layer]) < .00001f ? 0 : mean_x[layer] < 0 ? -1 : 1;
            job->initial_x[layer] = scene->image.styles[layer].offset_x;
            job->turns[layer] = loop_turns[layer];
        }
    }
    if (loop == 2) {
        job->initial_motion = (cd_motion *)(job + 1);
        memcpy(job->initial_motion, scene->image.motion, sizeof(cd_motion) * job->snapshot.image.count);
    }
    colors = cdf_palette(scene, palette);
    if (colors < 2) goto failed;
    job->writer = ce_gif_begin(file, width, height, palette, colors, -1, 0);
    if (!job->writer) goto failed;
    return job;
failed:
    cde_finish(job);
    return NULL;
}

cde_export *cde_begin(const cdf_scene *scene, FILE *file,
                      unsigned width, unsigned height) {
    return cde_begin_mode(scene, file, width, height, 0);
}

cde_export *cde_begin_loop(const cdf_scene *scene, FILE *file,
                           unsigned width, unsigned height) {
    return cde_begin_mode(scene, file, width, height, 1);
}

cde_export *cde_begin_physics_loop(const cdf_scene *scene, FILE *file,
                                   unsigned width, unsigned height) {
    return cde_begin_mode(scene, file, width, height, 2);
}

static void cde_loop_pose(cde_export *job, unsigned frame) {
    unsigned layer;
    frame %= job->total_frames;
    for (layer = 0; layer < job->snapshot.image.count; ++layer) {
        double offset = job->initial_x[layer];
        if (frame) offset = fmod(offset - job->direction[layer] * (double)CD_WIDTH *
            job->turns[layer] * frame / job->total_frames, (double)CD_WIDTH);
        job->snapshot.image.styles[layer].offset_x = (float)offset;
    }
}

static void cde_loop_deformation(cde_export *job) {
    double duration = (double)job->total_frames / CDE_FPS;
    double elapsed = (double)(job->frames % job->total_frames) / CDE_FPS;
    double fade = fmin(6, duration * .25);
    double start = fmin(1, elapsed / fade);
    double end = fmin(1, (duration - elapsed) / fade);
    float blend = (float)((start * start * (3 - 2 * start)) *
                           (end * end * (3 - 2 * end)));
    unsigned layer, node;
    for (layer = 0; layer < job->snapshot.image.count; ++layer) {
        cd_motion *motion = &job->snapshot.image.motion[layer];
        const cd_motion *initial = &job->initial_motion[layer];
        for (node = 0; node < CD_MOTION_NODES; ++node) {
            float x = initial->x[node] + (motion->x[node] - initial->x[node]) * blend;
            float y = initial->y[node] + (motion->y[node] - initial->y[node]) * blend;
            motion->x[node] = x < -CD_MOTION_MAX_DISPLACEMENT ? -CD_MOTION_MAX_DISPLACEMENT :
                x > CD_MOTION_MAX_DISPLACEMENT ? CD_MOTION_MAX_DISPLACEMENT : x;
            motion->y[node] = y < -CD_MOTION_MAX_DISPLACEMENT ? -CD_MOTION_MAX_DISPLACEMENT :
                y > CD_MOTION_MAX_DISPLACEMENT ? CD_MOTION_MAX_DISPLACEMENT : y;
        }
    }
}

static int cde_scratch_valid(const cde_export *job, const uint8_t *scratch, size_t bytes) {
    unsigned i;
    if (!scratch || bytes < job->frame_bytes ||
        cde_overlaps(scratch, job->frame_bytes, job, cde_storage_bytes(job)) ||
        cde_overlaps(scratch, job->frame_bytes, job->pixels, job->frame_bytes) ||
        cde_overlaps(scratch, job->frame_bytes, job->writer, ce_gif_memory_bytes())) return 0;
    for (i = 0; i < job->snapshot.image.count; ++i)
        if (cde_overlaps(scratch, job->frame_bytes, job->snapshot.worlds[i],
                         ce_memory_bytes(job->snapshot.worlds[i]))) return 0;
    return 1;
}

int cde_step(cde_export *job, uint8_t *layer_scratch, size_t bytes) {
    unsigned begin, end;
    int rendered;
    cd_motion raw_motion[CD_MAX_LAYERS];
    if (!job || job->failed) return -1;
    if (job->frames == job->total_frames) return (int)job->total_frames;
    if (!cde_scratch_valid(job, layer_scratch, bytes)) return -1;
    if (job->frames && job->loop != 1) {
        cdf_advance(&job->snapshot, 1.0f / 30.0f);
        cdf_advance(&job->snapshot, 1.0f / 30.0f);
    }
    if (job->loop) cde_loop_pose(job, job->frames);
    if (job->loop == 2) {
        memcpy(raw_motion, job->snapshot.image.motion, (sizeof(cd_motion) * job->snapshot.image.count));
        cde_loop_deformation(job);
    }
    begin = (job->frames * 100u + CDE_FPS / 2u) / CDE_FPS;
    end = job->loop && job->total_frames == 1 ? job->duration_centiseconds :
        ((job->frames + 1u) * 100u + CDE_FPS / 2u) / CDE_FPS;
    rendered = job->loop == 1 ?
            (job->snapshot.renderer == CDF_RENDER_LEGACY ?
                cdv_render_legacy(&job->snapshot.image, job->pixels, layer_scratch,
                    job->width, job->height, (size_t)job->width * 4) :
                cdv_render(&job->snapshot.image, job->pixels, layer_scratch,
                    job->width, job->height, (size_t)job->width * 4)) :
            cdf_render(&job->snapshot, job->pixels, layer_scratch,
                    job->width, job->height, (size_t)job->width * 4);
    if (job->loop == 2)
        memcpy(job->snapshot.image.motion, raw_motion, (sizeof(cd_motion) * job->snapshot.image.count));
    if (!rendered ||
        !ce_gif_frame(job->writer, job->pixels, (size_t)job->width * 4,
                       (uint16_t)(end - begin))) {
        job->failed = 1;
        return -1;
    }
    return (int)++job->frames;
}

int cde_finish(cde_export *job) {
    int ok, writer_ok;
    if (!job) return 0;
    ok = job->frames == job->total_frames && !job->failed;
    writer_ok = job->writer ? ce_gif_close(job->writer) : 0;
    cdf_destroy(&job->snapshot);
    free(job->pixels);
    free(job);
    return ok && writer_ok;
}

size_t cde_memory_bytes(const cde_export *job) {
    size_t bytes;
    if (!job) return 0;
    bytes = cde_storage_bytes(job) + job->frame_bytes;
    bytes += cdf_memory_bytes(&job->snapshot) - sizeof(job->snapshot);
    if (job->writer) bytes += ce_gif_memory_bytes();
    return bytes;
}

unsigned cde_frames_written(const cde_export *job) {
    return job ? job->frames : 0;
}

unsigned cde_total_frames(const cde_export *job) {
    return job ? job->total_frames : 0;
}

unsigned cde_duration_centiseconds(const cde_export *job) {
    return job ? job->duration_centiseconds : 0;
}
