#include "cloud_gif.h"

#include <stdlib.h>
#include <string.h>






#define GIF_HASH_SIZE 8192u
#define GIF_CACHE_SIZE 2048u

struct ce_gif_writer {
    FILE *file;
    uint32_t width, height, color_count;
    unsigned min_bits, bits, bit_count, block_count;
    uint32_t bit_buffer;
    int transparent_index, owns_file, failed;
    uint8_t palette[768];
    uint8_t block[255];
    uint32_t dictionary_key[GIF_HASH_SIZE];
    uint16_t dictionary_code[GIF_HASH_SIZE];
    uint32_t cache_key[GIF_CACHE_SIZE];
    uint8_t cache_value[GIF_CACHE_SIZE];
};

static float gif_mix(float a, float b, float t) { return a + (b - a) * t; }

uint32_t ce_gif_palette_from_style(const ce_render_style *style,
                                  uint8_t palette[768]) {
    uint32_t band, c, i;
    if (!style || !palette || style->bands < 2 || style->bands > 16) return 0;
    memset(palette, 0, 768);
    for (band = 0; band < style->bands; ++band) {
        float t = (float)band / (float)(style->bands - 1);
        for (c = 0; c < 3; ++c) {
            float value = t < 0.5f ? gif_mix(style->shadow[c], style->midtone[c], t * 2) :
                gif_mix(style->midtone[c], style->highlight[c], (t - 0.5f) * 2);
            palette[band * 3 + c] = (uint8_t)(value + 0.5f);
        }
    }
    for (i = 0; i < 128; ++i) for (c = 0; c < 3; ++c) {
        float value = gif_mix(style->sky_bottom[c], style->sky_top[c], (float)i / 127.0f);
        palette[((uint32_t)style->bands + i) * 3 + c] = (uint8_t)(value + 0.5f);
    }
    return (uint32_t)style->bands + 128u;
}

static int gif_write(ce_gif_writer *w, const void *data, size_t size) {
    if (w->failed) return 0;
    if (fwrite(data, 1, size, w->file) != size) { w->failed = 1; return 0; }
    return 1;
}

static int gif_byte(ce_gif_writer *w, unsigned value) {
    uint8_t byte = (uint8_t)value;
    return gif_write(w, &byte, 1);
}

static void gif_word(ce_gif_writer *w, unsigned value) {
    uint8_t bytes[2];
    bytes[0] = (uint8_t)value; bytes[1] = (uint8_t)(value >> 8);
    gif_write(w, bytes, sizeof(bytes));
}

static int gif_valid(uint32_t width, uint32_t height, const uint8_t *palette,
                     uint32_t count, int transparent) {
    return width > 0 && width <= 65535 && height > 0 && height <= 65535 &&
           palette && count >= 2 && count <= 256 &&
           transparent >= -1 && transparent < (int)count;
}

ce_gif_writer *ce_gif_begin(FILE *file, uint32_t width, uint32_t height,
                           const uint8_t *palette, uint32_t color_count,
                           int transparent_index, uint16_t loop_count) {
    ce_gif_writer *w;
    unsigned table_bits = 1;
    static const uint8_t application[] = {0x21, 0xff, 11, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 3, 1};
    if (!file || !gif_valid(width, height, palette, color_count, transparent_index)) return NULL;
    w = (ce_gif_writer *)calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->file = file; w->width = width; w->height = height;
    w->color_count = color_count; w->transparent_index = transparent_index;
    memcpy(w->palette, palette, (size_t)color_count * 3);
    while ((1u << table_bits) < color_count) ++table_bits;
    w->min_bits = table_bits < 2 ? 2 : table_bits;
    gif_write(w, "GIF89a", 6);
    gif_word(w, width); gif_word(w, height);
    gif_byte(w, 0xf0u | (table_bits - 1));
    gif_byte(w, transparent_index >= 0 ? (unsigned)transparent_index : 0);
    gif_byte(w, 0);
    gif_write(w, w->palette, (size_t)(1u << table_bits) * 3);
    gif_write(w, application, sizeof(application));
    gif_word(w, loop_count); gif_byte(w, 0);
    if (w->failed) { free(w); return NULL; }
    return w;
}

ce_gif_writer *ce_gif_open(const char *path, uint32_t width, uint32_t height,
                          const uint8_t *palette, uint32_t color_count,
                          int transparent_index, uint16_t loop_count) {
    FILE *file;
    ce_gif_writer *w;
    if (!path || !path[0] || !gif_valid(width, height, palette, color_count, transparent_index)) return NULL;
    file = fopen(path, "wb");
    if (!file) return NULL;
    w = ce_gif_begin(file, width, height, palette, color_count, transparent_index, loop_count);
    if (!w) { fclose(file); return NULL; }
    w->owns_file = 1;
    return w;
}

static uint8_t gif_quantize(ce_gif_writer *w, const uint8_t *rgba) {
    uint32_t rgb, key, slot, i, best_distance = UINT32_MAX;
    uint8_t best = 0;
    if (w->transparent_index >= 0 && rgba[3] < 128) return (uint8_t)w->transparent_index;
    rgb = (uint32_t)rgba[0] << 16 | (uint32_t)rgba[1] << 8 | rgba[2];
    key = rgb + 1;
    slot = (key * UINT32_C(2654435761)) >> 21;
    if (w->cache_key[slot] == key) return w->cache_value[slot];
    for (i = 0; i < w->color_count; ++i) {
        int r, g, b;
        uint32_t distance;
        if ((int)i == w->transparent_index) continue;
        r = (int)rgba[0] - w->palette[i * 3];
        g = (int)rgba[1] - w->palette[i * 3 + 1];
        b = (int)rgba[2] - w->palette[i * 3 + 2];
        distance = (uint32_t)(r * r + g * g + b * b);
        if (distance < best_distance) {
            best_distance = distance; best = (uint8_t)i;
            if (!distance) break;
        }
    }
    w->cache_key[slot] = key; w->cache_value[slot] = best;
    return best;
}

static void gif_flush_block(ce_gif_writer *w) {
    if (!w->block_count) return;
    gif_byte(w, w->block_count);
    gif_write(w, w->block, w->block_count);
    w->block_count = 0;
}

static void gif_data_byte(ce_gif_writer *w, uint8_t value) {
    w->block[w->block_count++] = value;
    if (w->block_count == sizeof(w->block)) gif_flush_block(w);
}

static void gif_code(ce_gif_writer *w, unsigned code) {
    w->bit_buffer |= (uint32_t)code << w->bit_count;
    w->bit_count += w->bits;
    while (w->bit_count >= 8) {
        gif_data_byte(w, (uint8_t)w->bit_buffer);
        w->bit_buffer >>= 8; w->bit_count -= 8;
    }
}

static unsigned gif_dictionary_slot(const ce_gif_writer *w, uint32_t key) {
    unsigned slot = (key * UINT32_C(2654435761)) >> 19;
    while (w->dictionary_key[slot] != UINT32_MAX && w->dictionary_key[slot] != key)
        slot = (slot + 1) & (GIF_HASH_SIZE - 1);
    return slot;
}

int ce_gif_frame(ce_gif_writer *w, const uint8_t *rgba,
                 size_t stride, uint16_t delay_cs) {
    unsigned clear, end, next, prefix = 0;
    uint32_t x, y;
    int first = 1;
    if (!w || !rgba || !delay_cs || w->failed || stride < (size_t)w->width * 4 ||
        (w->height > 1 && stride > (SIZE_MAX - (size_t)w->width * 4) / (w->height - 1)))
        return 0;


    gif_byte(w, 0x21); gif_byte(w, 0xf9); gif_byte(w, 4);
    gif_byte(w, w->transparent_index >= 0 ? 9 : 4);
    gif_word(w, delay_cs);
    gif_byte(w, w->transparent_index >= 0 ? (unsigned)w->transparent_index : 0);
    gif_byte(w, 0);
    gif_byte(w, 0x2c); gif_word(w, 0); gif_word(w, 0);
    gif_word(w, w->width); gif_word(w, w->height); gif_byte(w, 0);
    gif_byte(w, w->min_bits);
    clear = 1u << w->min_bits; end = clear + 1; next = end + 1;
    w->bits = w->min_bits + 1; w->bit_count = 0; w->bit_buffer = 0; w->block_count = 0;
    memset(w->dictionary_key, 0xff, sizeof(w->dictionary_key));
    gif_code(w, clear);
    for (y = 0; y < w->height && !w->failed; ++y) {
        const uint8_t *row = rgba + (size_t)y * stride;
        for (x = 0; x < w->width; ++x) {
            unsigned value = gif_quantize(w, row + (size_t)x * 4);
            uint32_t key;
            unsigned slot;
            if (first) { prefix = value; first = 0; continue; }
            key = (uint32_t)prefix << 8 | value;
            slot = gif_dictionary_slot(w, key);
            if (w->dictionary_key[slot] == key) {
                prefix = w->dictionary_code[slot];
                continue;
            }
            gif_code(w, prefix);
            if (next < 4096) {
                w->dictionary_key[slot] = key;
                w->dictionary_code[slot] = (uint16_t)next++;

                if (next > (1u << w->bits) && w->bits < 12) ++w->bits;
            } else {
                gif_code(w, clear);
                memset(w->dictionary_key, 0xff, sizeof(w->dictionary_key));
                next = end + 1; w->bits = w->min_bits + 1;
            }
            prefix = value;
        }
    }
    if (w->failed) return 0;
    gif_code(w, prefix);

    if (next == (1u << w->bits) && w->bits < 12) ++w->bits;
    gif_code(w, end);
    if (w->bit_count) gif_data_byte(w, (uint8_t)w->bit_buffer);
    gif_flush_block(w); gif_byte(w, 0);
    return !w->failed;
}

int ce_gif_close(ce_gif_writer *w) {
    int success;
    if (!w) return 0;
    gif_byte(w, 0x3b);
    success = !w->failed;
    if (fflush(w->file) != 0 || ferror(w->file)) success = 0;
    if (w->owns_file && fclose(w->file) != 0) success = 0;
    free(w);
    return success;
}

size_t ce_gif_memory_bytes(void) { return sizeof(ce_gif_writer); }
