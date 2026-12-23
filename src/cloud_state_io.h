#ifndef CLOUD_STATE_IO_H
#define CLOUD_STATE_IO_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

typedef struct cs_io { uint8_t *data; size_t at, size; int reading, failed; } cs_io;
static inline void cs_bytes(cs_io *s, void *p, size_t n) {
    if (s->failed || n > s->size - s->at) { s->failed = 1; return; }
    if (s->reading) memcpy(p, s->data + s->at, n); else memcpy(s->data + s->at, p, n);
    s->at += n;
}
static inline void cs_u64(cs_io *s, uint64_t *v, unsigned n) {
    uint8_t b[8]; unsigned i;
    if (!s->reading) for (i = 0; i < n; ++i) b[i] = (uint8_t)(*v >> (i * 8));
    cs_bytes(s, b, n);
    if (s->reading && !s->failed) { *v = 0; for (i = 0; i < n; ++i) *v |= (uint64_t)b[i] << (i * 8); }
}
static inline void cs_u32(cs_io *s, uint32_t *v) {
    uint64_t value = *v; cs_u64(s, &value, 4); if (s->reading) *v = (uint32_t)value;
}
static inline void cs_float(cs_io *s, float *v) {
    uint32_t bits; memcpy(&bits, v, 4); cs_u32(s, &bits);
    if (s->reading) { memcpy(v, &bits, 4); if (!isfinite(*v)) s->failed = 1; }
}
static inline void cs_double(cs_io *s, double *v) {
    uint64_t bits; memcpy(&bits, v, 8); cs_u64(s, &bits, 8);
    if (s->reading) { memcpy(v, &bits, 8); if (!isfinite(*v)) s->failed = 1; }
}
static inline uint32_t cs_crc(const uint8_t *p, size_t n) {
    uint32_t crc = UINT32_MAX; size_t i; unsigned bit;
    for (i = 0; i < n; ++i) { crc ^= p[i]; for (bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & (0u - (crc & 1u))); }
    return ~crc;
}
#endif
