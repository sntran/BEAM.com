/* arm_neon.h for TinyCC, which has no vector types: the few functions that
   NIF packages use without a choice, in plain C. The first user is ffc.h of
   jiffy 2. Code that needs more gets an error about a type. */
#ifndef BEAM_COM_ARM_NEON_H
#define BEAM_COM_ARM_NEON_H
#include <stdint.h>
#include <string.h>

typedef struct { uint16_t v[8]; } uint16x8_t;
typedef struct { uint8_t v[8]; } uint8x8_t;
typedef struct { uint64_t v[1]; } uint64x1_t;

static inline uint16x8_t vld1q_u16(uint16_t const *p) {
    uint16x8_t r;
    memcpy(&r, p, sizeof(r));
    return r;
}

static inline uint16x8_t vmovq_n_u16(uint16_t x) {
    uint16x8_t r;
    for (int i = 0; i < 8; i++) r.v[i] = x;
    return r;
}

static inline uint16x8_t vsubq_u16(uint16x8_t a, uint16x8_t b) {
    for (int i = 0; i < 8; i++) a.v[i] = (uint16_t)(a.v[i] - b.v[i]);
    return a;
}

static inline uint16x8_t vcltq_u16(uint16x8_t a, uint16x8_t b) {
    for (int i = 0; i < 8; i++) a.v[i] = a.v[i] < b.v[i] ? 0xFFFF : 0;
    return a;
}

static inline uint16_t vminvq_u16(uint16x8_t a) {
    uint16_t r = a.v[0];
    for (int i = 1; i < 8; i++) if (a.v[i] < r) r = a.v[i];
    return r;
}

static inline uint8x8_t vmovn_u16(uint16x8_t a) {
    uint8x8_t r;
    for (int i = 0; i < 8; i++) r.v[i] = (uint8_t)a.v[i];
    return r;
}

static inline uint64x1_t vreinterpret_u64_u8(uint8x8_t a) {
    uint64x1_t r;
    memcpy(&r, &a, sizeof(r));
    return r;
}

static inline uint64_t vget_lane_u64(uint64x1_t a, int lane) {
    (void)lane;
    return a.v[0];
}
#endif
