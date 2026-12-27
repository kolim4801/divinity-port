/*
 * Clean-room Bink 1 (BIKi / BIKf) video and RDFT/DCT audio decoder.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Implements the published Bink Video / Bink Audio bitstream specification
 * in standalone ISO C23 with zero external codec libraries.
 */

#include "divinity/media.h"

#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef DIV_M_PI
#define DIV_M_PI 3.14159265358979323846
#endif

/* =========================================================================
 * LSB-first bitstream reader (byte-safe, zero OOB reads)
 * ========================================================================= */

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t total_bits;
    size_t pos_bits;
} div_bink_br_t;

static void br_init(div_bink_br_t *br, const uint8_t *data, size_t size) {
    br->data = data;
    br->size = size;
    br->total_bits = size * 8u;
    br->pos_bits = 0u;
}

static size_t br_bits_left(const div_bink_br_t *br) {
    return br->pos_bits < br->total_bits ? br->total_bits - br->pos_bits : 0u;
}

static uint32_t br_read_byte(const div_bink_br_t *br, size_t byte_idx) {
    return byte_idx < br->size ? (uint32_t)br->data[byte_idx] : 0u;
}

static uint32_t br_peek(const div_bink_br_t *br, unsigned n) {
    if (n == 0u) return 0u;
    size_t byte_idx = br->pos_bits >> 3;
    unsigned bit_off = (unsigned)(br->pos_bits & 7u);
    uint64_t val = (uint64_t)br_read_byte(br, byte_idx)
                 | ((uint64_t)br_read_byte(br, byte_idx + 1u) << 8)
                 | ((uint64_t)br_read_byte(br, byte_idx + 2u) << 16)
                 | ((uint64_t)br_read_byte(br, byte_idx + 3u) << 24)
                 | ((uint64_t)br_read_byte(br, byte_idx + 4u) << 32);
    val >>= bit_off;
    uint32_t mask = (n >= 32u) ? 0xFFFFFFFFu : ((1u << n) - 1u);
    return (uint32_t)val & mask;
}

static uint32_t br_get(div_bink_br_t *br, unsigned n) {
    uint32_t v = br_peek(br, n);
    br->pos_bits += (size_t)n;
    return v;
}

static unsigned br_get1(div_bink_br_t *br) {
    if (br->pos_bits >= br->total_bits) {
        br->pos_bits += 1u;
        return 0u;
    }
    uint32_t b = (br->data[br->pos_bits >> 3] >> (br->pos_bits & 7u)) & 1u;
    br->pos_bits += 1u;
    return b;
}

static void br_skip(div_bink_br_t *br, size_t n) {
    br->pos_bits += n;
}

static void br_align32(div_bink_br_t *br) {
    size_t rem = br->pos_bits & 31u;
    if (rem != 0u) br->pos_bits += (32u - rem);
}

static uint32_t read_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t floor_log2_u32(uint32_t v) {
    uint32_t r = 0u;
    while (v > 1u) {
        v >>= 1;
        r++;
    }
    return r;
}

static uint8_t clamp_u8_int(int v) {
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (uint8_t)v;
}

/* =========================================================================
 * Bink 1 specification constants & tables
 * ========================================================================= */

static const uint16_t k_bink_crit_freqs[25] = {
    100u, 200u, 300u, 400u, 510u, 630u, 770u, 920u,
    1080u, 1270u, 1480u, 1720u, 2000u, 2320u, 2700u, 3150u,
    3700u, 4400u, 5300u, 6400u, 7700u, 9500u, 12000u, 15500u,
    24500u
};

static const uint8_t k_bink_aud_rle[16] = {
    2u, 3u, 4u, 5u, 6u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 32u, 64u
};

static const uint8_t k_bink_scan[64] = {
     0u,  1u,  8u,  9u,  2u,  3u, 10u, 11u,
     4u,  5u, 12u, 13u,  6u,  7u, 14u, 15u,
    20u, 21u, 28u, 29u, 22u, 23u, 30u, 31u,
    16u, 17u, 24u, 25u, 32u, 33u, 40u, 41u,
    34u, 35u, 42u, 43u, 48u, 49u, 56u, 57u,
    50u, 51u, 58u, 59u, 18u, 19u, 26u, 27u,
    36u, 37u, 44u, 45u, 38u, 39u, 46u, 47u,
    52u, 53u, 60u, 61u, 54u, 55u, 62u, 63u
};

static const uint8_t k_bink_rlelens[4] = { 4u, 8u, 12u, 32u };

static const uint8_t k_bink_tree_bits[16][16] = {
    { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F },
    { 0x00, 0x01, 0x03, 0x05, 0x07, 0x09, 0x0B, 0x0D, 0x0F, 0x13, 0x15, 0x17, 0x19, 0x1B, 0x1D, 0x1F },
    { 0x00, 0x02, 0x01, 0x09, 0x05, 0x15, 0x0D, 0x1D, 0x03, 0x13, 0x0B, 0x1B, 0x07, 0x17, 0x0F, 0x1F },
    { 0x00, 0x02, 0x06, 0x01, 0x09, 0x05, 0x0D, 0x1D, 0x03, 0x13, 0x0B, 0x1B, 0x07, 0x17, 0x0F, 0x1F },
    { 0x00, 0x04, 0x02, 0x06, 0x01, 0x09, 0x05, 0x0D, 0x03, 0x13, 0x0B, 0x1B, 0x07, 0x17, 0x0F, 0x1F },
    { 0x00, 0x04, 0x02, 0x0A, 0x06, 0x0E, 0x01, 0x09, 0x05, 0x0D, 0x03, 0x0B, 0x07, 0x17, 0x0F, 0x1F },
    { 0x00, 0x02, 0x0A, 0x06, 0x0E, 0x01, 0x09, 0x05, 0x0D, 0x03, 0x0B, 0x1B, 0x07, 0x17, 0x0F, 0x1F },
    { 0x00, 0x01, 0x05, 0x03, 0x13, 0x0B, 0x1B, 0x3B, 0x07, 0x27, 0x17, 0x37, 0x0F, 0x2F, 0x1F, 0x3F },
    { 0x00, 0x01, 0x03, 0x13, 0x0B, 0x2B, 0x1B, 0x3B, 0x07, 0x27, 0x17, 0x37, 0x0F, 0x2F, 0x1F, 0x3F },
    { 0x00, 0x01, 0x05, 0x0D, 0x03, 0x13, 0x0B, 0x1B, 0x07, 0x27, 0x17, 0x37, 0x0F, 0x2F, 0x1F, 0x3F },
    { 0x00, 0x02, 0x01, 0x05, 0x0D, 0x03, 0x13, 0x0B, 0x1B, 0x07, 0x17, 0x37, 0x0F, 0x2F, 0x1F, 0x3F },
    { 0x00, 0x01, 0x09, 0x05, 0x0D, 0x03, 0x13, 0x0B, 0x1B, 0x07, 0x17, 0x37, 0x0F, 0x2F, 0x1F, 0x3F },
    { 0x00, 0x02, 0x01, 0x03, 0x13, 0x0B, 0x1B, 0x3B, 0x07, 0x27, 0x17, 0x37, 0x0F, 0x2F, 0x1F, 0x3F },
    { 0x00, 0x01, 0x05, 0x03, 0x07, 0x27, 0x17, 0x37, 0x0F, 0x4F, 0x2F, 0x6F, 0x1F, 0x5F, 0x3F, 0x7F },
    { 0x00, 0x01, 0x05, 0x03, 0x07, 0x17, 0x37, 0x77, 0x0F, 0x4F, 0x2F, 0x6F, 0x1F, 0x5F, 0x3F, 0x7F },
    { 0x00, 0x02, 0x01, 0x05, 0x03, 0x07, 0x27, 0x17, 0x37, 0x0F, 0x2F, 0x6F, 0x1F, 0x5F, 0x3F, 0x7F },
};

static const uint8_t k_bink_tree_lens[16][16] = {
    { 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4 },
    { 1, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5 },
    { 2, 2, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5 },
    { 2, 3, 3, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5 },
    { 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5 },
    { 3, 3, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5 },
    { 2, 4, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5 },
    { 1, 3, 3, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6 },
    { 1, 2, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6 },
    { 1, 3, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6 },
    { 2, 2, 3, 4, 4, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6 },
    { 1, 4, 4, 4, 4, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6 },
    { 2, 2, 2, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6 },
    { 1, 3, 3, 3, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7 },
    { 1, 3, 3, 3, 5, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7 },
    { 2, 2, 3, 3, 3, 6, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7 },
};

static const uint8_t k_bink_patterns[16][64] = {
    { 0x00,0x08,0x10,0x18,0x20,0x28,0x30,0x38,0x39,0x31,0x29,0x21,0x19,0x11,0x09,0x01,
      0x02,0x0A,0x12,0x1A,0x22,0x2A,0x32,0x3A,0x3B,0x33,0x2B,0x23,0x1B,0x13,0x0B,0x03,
      0x04,0x0C,0x14,0x1C,0x24,0x2C,0x34,0x3C,0x3D,0x35,0x2D,0x25,0x1D,0x15,0x0D,0x05,
      0x06,0x0E,0x16,0x1E,0x26,0x2E,0x36,0x3E,0x3F,0x37,0x2F,0x27,0x1F,0x17,0x0F,0x07 },
    { 0x3B,0x3A,0x39,0x38,0x30,0x31,0x32,0x33,0x2B,0x2A,0x29,0x28,0x20,0x21,0x22,0x23,
      0x1B,0x1A,0x19,0x18,0x10,0x11,0x12,0x13,0x0B,0x0A,0x09,0x08,0x00,0x01,0x02,0x03,
      0x04,0x05,0x06,0x07,0x0F,0x0E,0x0D,0x0C,0x14,0x15,0x16,0x17,0x1F,0x1E,0x1D,0x1C,
      0x24,0x25,0x26,0x27,0x2F,0x2E,0x2D,0x2C,0x34,0x35,0x36,0x37,0x3F,0x3E,0x3D,0x3C },
    { 0x19,0x11,0x12,0x1A,0x1B,0x13,0x0B,0x03,0x02,0x0A,0x09,0x01,0x00,0x08,0x10,0x18,
      0x20,0x28,0x30,0x38,0x39,0x31,0x29,0x2A,0x32,0x3A,0x3B,0x33,0x2B,0x23,0x22,0x21,
      0x1D,0x15,0x16,0x1E,0x1F,0x17,0x0F,0x07,0x06,0x0E,0x0D,0x05,0x04,0x0C,0x14,0x1C,
      0x24,0x2C,0x34,0x3C,0x3D,0x35,0x2D,0x2E,0x36,0x3E,0x3F,0x37,0x2F,0x27,0x26,0x25 },
    { 0x03,0x0B,0x02,0x0A,0x01,0x09,0x00,0x08,0x10,0x18,0x11,0x19,0x12,0x1A,0x13,0x1B,
      0x23,0x2B,0x22,0x2A,0x21,0x29,0x20,0x28,0x30,0x38,0x31,0x39,0x32,0x3A,0x33,0x3B,
      0x3C,0x34,0x3D,0x35,0x3E,0x36,0x3F,0x37,0x2F,0x27,0x2E,0x26,0x2D,0x25,0x2C,0x24,
      0x1C,0x14,0x1D,0x15,0x1E,0x16,0x1F,0x17,0x0F,0x07,0x0E,0x06,0x0D,0x05,0x0C,0x04 },
    { 0x18,0x19,0x10,0x11,0x08,0x09,0x00,0x01,0x02,0x03,0x0A,0x0B,0x12,0x13,0x1A,0x1B,
      0x1C,0x1D,0x14,0x15,0x0C,0x0D,0x04,0x05,0x06,0x07,0x0E,0x0F,0x16,0x17,0x1E,0x1F,
      0x27,0x26,0x2F,0x2E,0x37,0x36,0x3F,0x3E,0x3D,0x3C,0x35,0x34,0x2D,0x2C,0x25,0x24,
      0x23,0x22,0x2B,0x2A,0x33,0x32,0x3B,0x3A,0x39,0x38,0x31,0x30,0x29,0x28,0x21,0x20 },
    { 0x00,0x01,0x02,0x03,0x08,0x09,0x0A,0x0B,0x10,0x11,0x12,0x13,0x18,0x19,0x1A,0x1B,
      0x20,0x21,0x22,0x23,0x28,0x29,0x2A,0x2B,0x30,0x31,0x32,0x33,0x38,0x39,0x3A,0x3B,
      0x04,0x05,0x06,0x07,0x0C,0x0D,0x0E,0x0F,0x14,0x15,0x16,0x17,0x1C,0x1D,0x1E,0x1F,
      0x24,0x25,0x26,0x27,0x2C,0x2D,0x2E,0x2F,0x34,0x35,0x36,0x37,0x3C,0x3D,0x3E,0x3F },
    { 0x06,0x07,0x0F,0x0E,0x0D,0x05,0x0C,0x04,0x03,0x0B,0x02,0x0A,0x09,0x01,0x00,0x08,
      0x10,0x18,0x11,0x19,0x12,0x1A,0x13,0x1B,0x14,0x1C,0x15,0x1D,0x16,0x1E,0x17,0x1F,
      0x27,0x2F,0x26,0x2E,0x25,0x2D,0x24,0x2C,0x23,0x2B,0x22,0x2A,0x21,0x29,0x20,0x28,
      0x31,0x30,0x38,0x39,0x3A,0x32,0x3B,0x33,0x3C,0x34,0x3D,0x35,0x36,0x37,0x3F,0x3E },
    { 0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,
      0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x1F,0x1E,0x1D,0x1C,0x1B,0x1A,0x19,0x18,
      0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x2F,0x2E,0x2D,0x2C,0x2B,0x2A,0x29,0x28,
      0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x3F,0x3E,0x3D,0x3C,0x3B,0x3A,0x39,0x38 },
    { 0x00,0x08,0x09,0x01,0x02,0x03,0x0B,0x0A,0x12,0x13,0x1B,0x1A,0x19,0x11,0x10,0x18,
      0x20,0x28,0x29,0x21,0x22,0x23,0x2B,0x2A,0x32,0x31,0x30,0x38,0x39,0x3A,0x3B,0x33,
      0x34,0x3C,0x3D,0x3E,0x3F,0x37,0x36,0x35,0x2D,0x2C,0x24,0x25,0x26,0x2E,0x2F,0x27,
      0x1F,0x17,0x16,0x1E,0x1D,0x1C,0x14,0x15,0x0D,0x0C,0x04,0x05,0x06,0x0E,0x0F,0x07 },
    { 0x18,0x19,0x10,0x11,0x08,0x09,0x00,0x01,0x02,0x03,0x0A,0x0B,0x12,0x13,0x1A,0x1B,
      0x1C,0x1D,0x14,0x15,0x0C,0x0D,0x04,0x05,0x06,0x07,0x0E,0x0F,0x16,0x17,0x1E,0x1F,
      0x26,0x27,0x2E,0x2F,0x36,0x37,0x3E,0x3F,0x3C,0x3D,0x34,0x35,0x2C,0x2D,0x24,0x25,
      0x22,0x23,0x2A,0x2B,0x32,0x33,0x3A,0x3B,0x38,0x39,0x30,0x31,0x28,0x29,0x20,0x21 },
    { 0x00,0x08,0x01,0x09,0x02,0x0A,0x03,0x0B,0x13,0x1B,0x12,0x1A,0x11,0x19,0x10,0x18,
      0x20,0x28,0x21,0x29,0x22,0x2A,0x23,0x2B,0x33,0x3B,0x32,0x3A,0x31,0x39,0x30,0x38,
      0x3C,0x34,0x3D,0x35,0x3E,0x36,0x3F,0x37,0x2F,0x27,0x2E,0x26,0x2D,0x25,0x2C,0x24,
      0x1F,0x17,0x1E,0x16,0x1D,0x15,0x1C,0x14,0x0C,0x04,0x0D,0x05,0x0E,0x06,0x0F,0x07 },
    { 0x00,0x08,0x10,0x18,0x19,0x1A,0x1B,0x13,0x0B,0x03,0x02,0x01,0x09,0x11,0x12,0x0A,
      0x04,0x0C,0x14,0x1C,0x1D,0x1E,0x1F,0x17,0x0F,0x07,0x06,0x05,0x0D,0x15,0x16,0x0E,
      0x24,0x2C,0x34,0x3C,0x3D,0x3E,0x3F,0x37,0x2F,0x27,0x26,0x25,0x2D,0x35,0x36,0x2E,
      0x20,0x28,0x30,0x38,0x39,0x3A,0x3B,0x33,0x2B,0x23,0x22,0x21,0x29,0x31,0x32,0x2A },
    { 0x00,0x08,0x09,0x01,0x02,0x03,0x0B,0x0A,0x13,0x1B,0x1A,0x12,0x11,0x10,0x18,0x19,
      0x21,0x20,0x28,0x29,0x2A,0x22,0x23,0x2B,0x33,0x3B,0x3A,0x32,0x31,0x39,0x38,0x30,
      0x34,0x3C,0x3D,0x35,0x36,0x3E,0x3F,0x37,0x2F,0x27,0x26,0x2E,0x2D,0x2C,0x24,0x25,
      0x1D,0x1C,0x14,0x15,0x16,0x1E,0x1F,0x17,0x0E,0x0F,0x07,0x06,0x05,0x0D,0x0C,0x04 },
    { 0x18,0x10,0x08,0x00,0x01,0x02,0x03,0x0B,0x13,0x1B,0x1A,0x19,0x11,0x0A,0x09,0x12,
      0x1C,0x14,0x0C,0x04,0x05,0x06,0x07,0x0F,0x17,0x1F,0x1E,0x1D,0x15,0x0E,0x0D,0x16,
      0x3C,0x34,0x2C,0x24,0x25,0x26,0x27,0x2F,0x37,0x3F,0x3E,0x3D,0x35,0x2E,0x2D,0x36,
      0x38,0x30,0x28,0x20,0x21,0x22,0x23,0x2B,0x33,0x3B,0x3A,0x39,0x31,0x2A,0x29,0x32 },
    { 0x00,0x08,0x09,0x01,0x02,0x0A,0x12,0x11,0x10,0x18,0x19,0x1A,0x1B,0x13,0x0B,0x03,
      0x07,0x06,0x0E,0x0F,0x17,0x16,0x15,0x0D,0x05,0x04,0x0C,0x14,0x1C,0x1D,0x1E,0x1F,
      0x3F,0x3E,0x36,0x37,0x2F,0x2E,0x2D,0x35,0x3D,0x3C,0x34,0x2C,0x24,0x25,0x26,0x27,
      0x38,0x30,0x31,0x39,0x3A,0x32,0x2A,0x29,0x28,0x20,0x21,0x22,0x23,0x2B,0x33,0x3B },
    { 0x00,0x01,0x08,0x09,0x10,0x11,0x18,0x19,0x20,0x21,0x28,0x29,0x30,0x31,0x38,0x39,
      0x3A,0x3B,0x32,0x33,0x2A,0x2B,0x22,0x23,0x1A,0x1B,0x12,0x13,0x0A,0x0B,0x02,0x03,
      0x04,0x05,0x0C,0x0D,0x14,0x15,0x1C,0x1D,0x24,0x25,0x2C,0x2D,0x34,0x35,0x3C,0x3D,
      0x3E,0x3F,0x36,0x37,0x2E,0x2F,0x26,0x27,0x1E,0x1F,0x16,0x17,0x0E,0x0F,0x06,0x07 }
};

static const int32_t k_bink_intra_quant[16][64] = {
{ 0x010000,0x016315,0x01E83D,0x02A535,0x014E7B,0x016577,0x02F1E6,0x02724C,
  0x010000,0x00EEDA,0x024102,0x017F9B,0x00BE80,0x00611E,0x01083C,0x00A552,
  0x021F88,0x01DC53,0x027FAD,0x01F697,0x014819,0x00A743,0x015A31,0x009688,
  0x02346F,0x030EE5,0x01FBFA,0x02C096,0x01D000,0x028396,0x019247,0x01F9AA,
  0x02346F,0x01FBFA,0x01DC53,0x0231B8,0x012F12,0x01E06C,0x00CB10,0x0119A8,
  0x01C48C,0x019748,0x014E86,0x0122AF,0x02C628,0x027F20,0x0297B5,0x023F32,
  0x025000,0x01AB6B,0x01D122,0x0159B3,0x012669,0x008D43,0x00EE1F,0x0075ED,
  0x01490C,0x010288,0x00F735,0x00EF51,0x00E0F1,0x0072AD,0x00A4D8,0x006517 },
{ 0x015555,0x01D971,0x028AFC,0x0386F1,0x01BDF9,0x01DC9F,0x03ED33,0x034311,
  0x015555,0x013E78,0x030158,0x01FF7A,0x00FE00,0x00817D,0x01604F,0x00DC6D,
  0x02D4B5,0x027B19,0x0354E7,0x029E1F,0x01B577,0x00DF04,0x01CD96,0x00C8B6,
  0x02F095,0x0413DC,0x02A54E,0x03AB73,0x026AAB,0x035A1E,0x02185E,0x02A238,
  0x02F095,0x02A54E,0x027B19,0x02ECF5,0x019418,0x028090,0x010EC0,0x01778A,
  0x025B66,0x021F0B,0x01BE09,0x018394,0x03B2E0,0x03542A,0x0374F1,0x02FEEE,
  0x031555,0x0239E4,0x026C2D,0x01CCEE,0x01888C,0x00BC59,0x013D7E,0x009D3C,
  0x01B6BB,0x0158B5,0x01499C,0x013F17,0x012BEC,0x0098E6,0x00DBCB,0x0086C9 },
{ 0x01AAAB,0x024FCE,0x032DBB,0x0468AD,0x022D78,0x0253C7,0x04E87F,0x0413D5,
  0x01AAAB,0x018E16,0x03C1AE,0x027F58,0x013D80,0x00A1DC,0x01B863,0x011388,
  0x0389E2,0x0319DF,0x042A21,0x0345A7,0x0222D4,0x0116C5,0x0240FC,0x00FAE3,
  0x03ACBA,0x0518D3,0x034EA1,0x04964F,0x030555,0x0430A5,0x029E76,0x034AC5,
  0x03ACBA,0x034EA1,0x0319DF,0x03A833,0x01F91E,0x0320B4,0x015270,0x01D56D,
  0x02F23F,0x02A6CE,0x022D8B,0x01E479,0x049F98,0x042935,0x04522D,0x03BEA9,
  0x03DAAB,0x02C85D,0x030738,0x02402A,0x01EAAF,0x00EB6F,0x018CDE,0x00C48A,
  0x022469,0x01AEE2,0x019C02,0x018EDD,0x0176E7,0x00BF20,0x0112BE,0x00A87B },
{ 0x020000,0x02C62A,0x03D07A,0x054A69,0x029CF6,0x02CAEF,0x05E3CC,0x04E499,
  0x020000,0x01DDB4,0x048204,0x02FF36,0x017D01,0x00C23C,0x021077,0x014AA3,
  0x043F0F,0x03B8A6,0x04FF5A,0x03ED2E,0x029032,0x014E86,0x02B461,0x012D11,
  0x0468DF,0x061DCA,0x03F7F5,0x05812C,0x03A000,0x05072C,0x03248D,0x03F353,
  0x0468DF,0x03F7F5,0x03B8A6,0x046370,0x025E24,0x03C0D8,0x019620,0x02334F,
  0x038919,0x032E91,0x029D0D,0x02455E,0x058C50,0x04FE3F,0x052F69,0x047E65,
  0x04A000,0x0356D6,0x03A243,0x02B365,0x024CD2,0x011A85,0x01DC3E,0x00EBD9,
  0x029218,0x020510,0x01EE69,0x01DEA2,0x01C1E2,0x00E559,0x0149B0,0x00CA2D },
{ 0x02AAAB,0x03B2E3,0x0515F8,0x070DE2,0x037BF2,0x03B93E,0x07DA65,0x068621,
  0x02AAAB,0x027CF0,0x0602B1,0x03FEF3,0x01FC01,0x0102FA,0x02C09F,0x01B8DA,
  0x05A96A,0x04F632,0x06A9CE,0x053C3E,0x036AED,0x01BE09,0x039B2D,0x01916B,
  0x05E129,0x0827B8,0x054A9C,0x0756E5,0x04D555,0x06B43B,0x0430BC,0x05446F,
  0x05E129,0x054A9C,0x04F632,0x05D9EB,0x032830,0x050121,0x021D80,0x02EF14,
  0x04B6CC,0x043E16,0x037C11,0x030728,0x0765C0,0x06A855,0x06E9E2,0x05FDDB,
  0x062AAB,0x0473C8,0x04D85A,0x0399DC,0x031118,0x0178B2,0x027AFD,0x013A77,
  0x036D76,0x02B16A,0x029337,0x027E2E,0x0257D8,0x0131CC,0x01B796,0x010D91 },
{ 0x038000,0x04DACA,0x06ACD5,0x094238,0x0492AE,0x04E322,0x0A4EA5,0x08900C,
  0x038000,0x0343FB,0x07E388,0x053E9F,0x029AC1,0x0153E8,0x039CD0,0x02429E,
  0x076E5B,0x068322,0x08BEDE,0x06DF11,0x047C57,0x02496B,0x04BBAB,0x020EDD,
  0x07B786,0x0AB421,0x06F1ED,0x09A20D,0x065800,0x08CC8E,0x057FF7,0x06E9D2,
  0x07B786,0x06F1ED,0x068322,0x07AE04,0x0424BF,0x06917B,0x02C6B8,0x03D9CB,
  0x062FEB,0x05917D,0x0492D7,0x03F964,0x09B58C,0x08BCEF,0x0912F8,0x07DD30,
  0x081800,0x05D7F7,0x065BF6,0x04B9F1,0x040670,0x01EE69,0x03416C,0x019CBC,
  0x047FAA,0x0388DC,0x036138,0x03459C,0x03134C,0x01915C,0x0240F5,0x0161CF },
{ 0x040000,0x058C54,0x07A0F4,0x0A94D3,0x0539EC,0x0595DD,0x0BC798,0x09C932,
  0x040000,0x03BB68,0x090409,0x05FE6D,0x02FA01,0x018477,0x0420EE,0x029547,
  0x087E1F,0x07714C,0x09FEB5,0x07DA5D,0x052064,0x029D0D,0x0568C3,0x025A21,
  0x08D1BE,0x0C3B94,0x07EFEA,0x0B0258,0x074000,0x0A0E59,0x06491A,0x07E6A7,
  0x08D1BE,0x07EFEA,0x07714C,0x08C6E0,0x04BC48,0x0781B1,0x032C3F,0x04669F,
  0x071232,0x065D22,0x053A1A,0x048ABC,0x0B18A0,0x09FC7F,0x0A5ED3,0x08FCC9,
  0x094000,0x06ADAC,0x074487,0x0566CA,0x0499A5,0x02350B,0x03B87B,0x01D7B3,
  0x052430,0x040A20,0x03DCD3,0x03BD45,0x0383C5,0x01CAB3,0x029361,0x01945A },
{ 0x050000,0x06EF69,0x098931,0x0D3A07,0x068867,0x06FB55,0x0EB97E,0x0C3B7E,
  0x050000,0x04AA42,0x0B450B,0x077E08,0x03B881,0x01E595,0x05292A,0x033A99,
  0x0A9DA7,0x094D9F,0x0C7E62,0x09D0F4,0x06687D,0x034450,0x06C2F4,0x02F0AA,
  0x0B062D,0x0F4A78,0x09EBE4,0x0DC2EE,0x091000,0x0C91EF,0x07DB61,0x09E050,
  0x0B062D,0x09EBE4,0x094D9F,0x0AF898,0x05EB59,0x09621D,0x03F74F,0x058046,
  0x08D6BE,0x07F46A,0x0688A0,0x05AD6B,0x0DDEC8,0x0C7B9F,0x0CF687,0x0B3BFB,
  0x0B9000,0x085917,0x0915A8,0x06C07D,0x05C00E,0x02C24D,0x04A69A,0x024D9F,
  0x066D3C,0x050CA7,0x04D407,0x04AC96,0x0464B6,0x023D5F,0x033839,0x01F971 },
{ 0x060000,0x08527E,0x0B716E,0x0FDF3C,0x07D6E1,0x0860CC,0x11AB63,0x0EADCB,
  0x060000,0x05991C,0x0D860D,0x08FDA3,0x047702,0x0246B3,0x063165,0x03DFEA,
  0x0CBD2E,0x0B29F1,0x0EFE0F,0x0BC78B,0x07B096,0x03EB93,0x081D24,0x038732,
  0x0D3A9C,0x12595D,0x0BE7DF,0x108384,0x0AE000,0x0F1585,0x096DA8,0x0BD9FA,
  0x0D3A9C,0x0BE7DF,0x0B29F1,0x0D2A50,0x071A6B,0x0B4289,0x04C25F,0x0699EE,
  0x0A9B4A,0x098BB2,0x07D727,0x06D01A,0x10A4F0,0x0EFABE,0x0F8E3C,0x0D7B2E,
  0x0DE000,0x0A0482,0x0AE6CA,0x081A2F,0x06E677,0x034F90,0x0594B9,0x02C38C,
  0x07B649,0x060F2F,0x05CB3C,0x059BE7,0x0545A7,0x02B00C,0x03DD11,0x025E87 },
{ 0x080000,0x0B18A8,0x0F41E8,0x1529A5,0x0A73D7,0x0B2BBB,0x178F2F,0x139264,
  0x080000,0x0776CF,0x120812,0x0BFCD9,0x05F402,0x0308EF,0x0841DC,0x052A8E,
  0x10FC3E,0x0EE297,0x13FD69,0x0FB4B9,0x0A40C8,0x053A1A,0x0AD186,0x04B442,
  0x11A37B,0x187727,0x0FDFD4,0x1604B0,0x0E8000,0x141CB1,0x0C9235,0x0FCD4D,
  0x11A37B,0x0FDFD4,0x0EE297,0x118DC0,0x09788F,0x0F0362,0x06587F,0x08CD3D,
  0x0E2463,0x0CBA43,0x0A7434,0x091577,0x163140,0x13F8FE,0x14BDA5,0x11F992,
  0x128000,0x0D5B58,0x0E890D,0x0ACD94,0x093349,0x046A15,0x0770F7,0x03AF65,
  0x0A4861,0x08143F,0x07B9A6,0x077A89,0x070789,0x039565,0x0526C2,0x0328B4 },
{ 0x0C0000,0x10A4FD,0x16E2DB,0x1FBE78,0x0FADC3,0x10C198,0x2356C7,0x1D5B96,
  0x0C0000,0x0B3237,0x1B0C1A,0x11FB46,0x08EE03,0x048D66,0x0C62CA,0x07BFD5,
  0x197A5D,0x1653E3,0x1DFC1E,0x178F16,0x0F612C,0x07D727,0x103A49,0x070E64,
  0x1A7539,0x24B2BB,0x17CFBD,0x210709,0x15C000,0x1E2B0A,0x12DB4F,0x17B3F4,
  0x1A7539,0x17CFBD,0x1653E3,0x1A54A0,0x0E34D7,0x168513,0x0984BE,0x0D33DC,
  0x153695,0x131765,0x0FAE4E,0x0DA033,0x2149E1,0x1DF57D,0x1F1C78,0x1AF65B,
  0x1BC000,0x140904,0x15CD94,0x10345E,0x0DCCEE,0x069F20,0x0B2972,0x058718,
  0x0F6C91,0x0C1E5E,0x0B9678,0x0B37CE,0x0A8B4E,0x056018,0x07BA22,0x04BD0E },
{ 0x110000,0x179466,0x206C0C,0x2CF87F,0x16362A,0x17BCED,0x321044,0x299714,
  0x110000,0x0FDC79,0x265125,0x19794E,0x0CA685,0x0672FB,0x118BF4,0x0AFA6D,
  0x241804,0x1FA181,0x2A7A80,0x21600A,0x15C9A9,0x0B1B77,0x16FD3C,0x09FF0D,
  0x257B66,0x33FD33,0x21BBA2,0x2EC9F7,0x1ED000,0x2ABCF9,0x1AB6B0,0x219444,
  0x257B66,0x21BBA2,0x1FA181,0x254D38,0x142030,0x1FE730,0x0D7C0E,0x12B423,
  0x1E0D52,0x1B0BCF,0x1636EE,0x134D9E,0x2F28A9,0x2A711B,0x2C12FF,0x263256,
  0x275000,0x1C621B,0x1EE33C,0x16F4DB,0x138CFB,0x09616E,0x0FD00C,0x07D4B7,
  0x15D9CE,0x112B06,0x106A80,0x0FE464,0x0EF004,0x079D77,0x0AF25B,0x06B67F },
{ 0x160000,0x1E83CF,0x29F53D,0x3A3286,0x1CBE90,0x1EB842,0x40C9C2,0x35D293,
  0x160000,0x1486BA,0x319630,0x20F756,0x105F06,0x085891,0x16B51E,0x0E3506,
  0x2EB5AA,0x28EF20,0x36F8E1,0x2B30FE,0x1C3225,0x0E5FC7,0x1DC030,0x0CEFB7,
  0x308193,0x4347AC,0x2BA786,0x3C8CE5,0x27E000,0x374EE7,0x229212,0x2B7494,
  0x308193,0x2BA786,0x28EF20,0x3045D0,0x1A0B89,0x29494D,0x11735D,0x183469,
  0x26E410,0x230039,0x1CBF8F,0x18FB09,0x3D0771,0x36ECBA,0x390986,0x316E52,
  0x32E000,0x24BB33,0x27F8E4,0x1DB557,0x194D09,0x0C23BB,0x1476A6,0x0A2256,
  0x1C470A,0x1637AD,0x153E87,0x1490FA,0x1354B9,0x09DAD6,0x0E2A94,0x08AFF0 },
{ 0x1C0000,0x26D64D,0x3566AA,0x4A11C2,0x249572,0x27190E,0x527525,0x44805E,
  0x1C0000,0x1A1FD6,0x3F1C3E,0x29F4F9,0x14D607,0x0A9F44,0x1CE683,0x1214F0,
  0x3B72D9,0x341911,0x45F6F0,0x36F889,0x23E2BB,0x124B5B,0x25DD54,0x1076E9,
  0x3DBC30,0x55A109,0x378F64,0x4D1069,0x32C000,0x46646C,0x2BFFB9,0x374E8E,
  0x3DBC30,0x378F64,0x341911,0x3D7020,0x2125F5,0x348BD6,0x1635BC,0x1ECE57,
  0x317F5B,0x2C8BEB,0x2496B6,0x1FCB22,0x4DAC61,0x45E778,0x4897C2,0x3EE97F,
  0x40C000,0x2EBFB5,0x32DFAE,0x25CF86,0x203380,0x0F734B,0x1A0B5F,0x0CE5E2,
  0x23FD53,0x1C46DC,0x1B09C4,0x1A2CE1,0x189A60,0x0C8AE2,0x1207A5,0x0B0E77 },
{ 0x220000,0x2F28CC,0x40D818,0x59F0FE,0x2C6C53,0x2F79DA,0x642089,0x532E29,
  0x220000,0x1FB8F1,0x4CA24B,0x32F29C,0x194D09,0x0CE5F7,0x2317E8,0x15F4DB,
  0x483007,0x3F4303,0x54F4FF,0x42C014,0x2B9351,0x1636EE,0x2DFA79,0x13FE1A,
  0x4AF6CC,0x67FA67,0x437743,0x5D93EE,0x3DA000,0x5579F1,0x356D61,0x432888,
  0x4AF6CC,0x437743,0x3F4303,0x4A9A70,0x284060,0x3FCE60,0x1AF81B,0x256845,
  0x3C1AA5,0x36179D,0x2C6DDD,0x269B3C,0x5E5152,0x54E237,0x5825FE,0x4C64AD,
  0x4EA000,0x38C437,0x3DC678,0x2DE9B5,0x2719F7,0x12C2DB,0x1FA018,0x0FA96E,
  0x2BB39B,0x22560C,0x20D500,0x1FC8C8,0x1DE007,0x0F3AEE,0x15E4B7,0x0D6CFE },
{ 0x2C0000,0x3D079E,0x53EA79,0x74650C,0x397D20,0x3D7083,0x819383,0x6BA525,
  0x2C0000,0x290D75,0x632C61,0x41EEAC,0x20BE0C,0x10B121,0x2D6A3B,0x1C6A0C,
  0x5D6B54,0x51DE40,0x6DF1C2,0x5661FB,0x38644B,0x1CBF8F,0x3B8060,0x19DF6D,
  0x610326,0x868F57,0x574F0B,0x7919CA,0x4FC000,0x6E9DCE,0x452423,0x56E928,
  0x610326,0x574F0B,0x51DE40,0x608BA0,0x341713,0x52929A,0x22E6BA,0x3068D2,
  0x4DC821,0x460071,0x397F1E,0x31F611,0x7A0EE2,0x6DD974,0x72130C,0x62DCA3,
  0x65C000,0x497665,0x4FF1C9,0x3B6AAE,0x329A12,0x184776,0x28ED4D,0x1444AC,
  0x388E14,0x2C6F5A,0x2A7D0F,0x2921F4,0x26A973,0x13B5AD,0x1C5528,0x115FDF }
};

static const int32_t k_bink_inter_quant[16][64] = {
{ 0x010000,0x017946,0x01A5A9,0x0248DC,0x016363,0x0152A7,0x0243EC,0x0209EA,
  0x012000,0x00E248,0x01BBDA,0x015CBC,0x00A486,0x0053E0,0x00F036,0x008095,
  0x01B701,0x016959,0x01B0B9,0x0153FD,0x00F8E7,0x007EE4,0x00EA30,0x007763,
  0x01B701,0x0260EB,0x019DE9,0x023E1B,0x017000,0x01FE6E,0x012DB5,0x01A27B,
  0x01E0D1,0x01B0B9,0x018A33,0x01718D,0x00D87A,0x014449,0x007B9A,0x00AB71,
  0x013178,0x0112EA,0x00AD08,0x009BB9,0x023D97,0x020437,0x021CCC,0x01E6B4,
  0x018000,0x012DB5,0x0146D9,0x0100CE,0x00CFD2,0x006E5C,0x00B0E4,0x005A2D,
  0x00E9CC,0x00B7B1,0x00846F,0x006B85,0x008337,0x0042E5,0x004A10,0x002831 },
{ 0x015555,0x01F708,0x023237,0x030BD0,0x01D9D9,0x01C389,0x03053B,0x02B7E3,
  0x018000,0x012DB5,0x024FCE,0x01D0FA,0x00DB5D,0x006FD5,0x014048,0x00AB71,
  0x024957,0x01E1CC,0x0240F7,0x01C551,0x014BDE,0x00A92F,0x013840,0x009F2F,
  0x024957,0x032BE4,0x0227E1,0x02FD7A,0x01EAAB,0x02A893,0x019247,0x022DF9,
  0x028116,0x0240F7,0x020D99,0x01ECBC,0x0120A3,0x01B061,0x00A4CE,0x00E497,
  0x01974B,0x016E8E,0x00E6B5,0x00CFA2,0x02FCC9,0x02B04A,0x02D110,0x0288F1,
  0x020000,0x019247,0x01B3CC,0x015668,0x011518,0x009325,0x00EBDA,0x00783D,
  0x0137BB,0x00F4ED,0x00B093,0x008F5C,0x00AEF4,0x005931,0x0062BF,0x003597 },
{ 0x01AAAB,0x0274CB,0x02BEC4,0x03CEC4,0x02504F,0x02346C,0x03C689,0x0365DC,
  0x01E000,0x017922,0x02E3C1,0x024539,0x011235,0x008BCA,0x01905A,0x00D64D,
  0x02DBAD,0x025A40,0x02D134,0x0236A5,0x019ED6,0x00D37B,0x018650,0x00C6FB,
  0x02DBAD,0x03F6DD,0x02B1D9,0x03BCD8,0x026555,0x0352B8,0x01F6D8,0x02B977,
  0x03215C,0x02D134,0x029100,0x0267EB,0x0168CC,0x021C7A,0x00CE01,0x011DBD,
  0x01FD1E,0x01CA31,0x012062,0x01038A,0x03BBFB,0x035C5C,0x038554,0x032B2D,
  0x028000,0x01F6D8,0x0220C0,0x01AC02,0x015A5E,0x00B7EF,0x0126D1,0x00964C,
  0x0185A9,0x013228,0x00DCB8,0x00B333,0x00DAB2,0x006F7D,0x007B6F,0x0042FC },
{ 0x020000,0x02F28D,0x034B52,0x0491B8,0x02C6C5,0x02A54E,0x0487D8,0x0413D5,
  0x024000,0x01C48F,0x0377B5,0x02B977,0x01490C,0x00A7BF,0x01E06C,0x01012A,
  0x036E03,0x02D2B3,0x036172,0x02A7FA,0x01F1CE,0x00FDC7,0x01D460,0x00EEC7,
  0x036E03,0x04C1D6,0x033BD1,0x047C37,0x02E000,0x03FCDD,0x025B6A,0x0344F5,
  0x03C1A1,0x036172,0x031466,0x02E31B,0x01B0F5,0x028892,0x00F735,0x0156E2,
  0x0262F1,0x0225D5,0x015A10,0x013772,0x047B2D,0x04086E,0x043998,0x03CD69,
  0x030000,0x025B6A,0x028DB3,0x02019B,0x019FA3,0x00DCB8,0x0161C7,0x00B45B,
  0x01D398,0x016F63,0x0108DD,0x00D70A,0x01066F,0x0085C9,0x00941F,0x005062 },
{ 0x02AAAB,0x03EE11,0x04646D,0x0617A0,0x03B3B2,0x038713,0x060A75,0x056FC6,
  0x030000,0x025B6A,0x049F9B,0x03A1F4,0x01B6BB,0x00DFAA,0x028090,0x0156E2,
  0x0492AE,0x03C399,0x0481ED,0x038AA2,0x0297BD,0x01525F,0x027080,0x013E5E,
  0x0492AE,0x0657C8,0x044FC1,0x05FAF4,0x03D555,0x055126,0x03248D,0x045BF2,
  0x05022D,0x0481ED,0x041B33,0x03D979,0x024147,0x0360C3,0x01499C,0x01C92E,
  0x032E96,0x02DD1C,0x01CD6A,0x019F43,0x05F991,0x056093,0x05A220,0x0511E1,
  0x040000,0x03248D,0x036799,0x02ACCF,0x022A2F,0x01264B,0x01D7B5,0x00F079,
  0x026F75,0x01E9D9,0x016127,0x011EB8,0x015DE9,0x00B262,0x00C57F,0x006B2D },
{ 0x038000,0x052876,0x05C3CF,0x07FF02,0x04DBD9,0x04A148,0x07EDBA,0x0722B4,
  0x03F000,0x0317FB,0x06117C,0x04C491,0x023FD5,0x01258F,0x0348BD,0x01C209,
  0x060085,0x04F0B9,0x05EA87,0x04A5F5,0x036728,0x01BC1C,0x0333A8,0x01A1DB,
  0x060085,0x085336,0x05A8AE,0x07D960,0x050800,0x06FA82,0x041FF9,0x05B8AE,
  0x0692DA,0x05EA87,0x0563B2,0x050D6E,0x02F5AD,0x046F00,0x01B09C,0x02580C,
  0x042D25,0x03C235,0x025D9B,0x022108,0x07D78F,0x070EC1,0x0764CA,0x06A777,
  0x054000,0x041FF9,0x0477F9,0x0382D0,0x02D75E,0x018242,0x026B1D,0x013B9F,
  0x03324A,0x0282ED,0x01CF83,0x017851,0x01CB42,0x00EA21,0x010336,0x008CAC },
{ 0x040000,0x05E519,0x0696A4,0x092370,0x058D8A,0x054A9C,0x090FB0,0x0827AA,
  0x048000,0x03891F,0x06EF69,0x0572EE,0x029218,0x014F7E,0x03C0D8,0x020254,
  0x06DC05,0x05A565,0x06C2E4,0x054FF3,0x03E39B,0x01FB8E,0x03A8C0,0x01DD8D,
  0x06DC05,0x0983AC,0x0677A2,0x08F86E,0x05C000,0x07F9B9,0x04B6D4,0x0689EB,
  0x078343,0x06C2E4,0x0628CC,0x05C635,0x0361EA,0x051124,0x01EE69,0x02ADC5,
  0x04C5E1,0x044BAA,0x02B41F,0x026EE5,0x08F65A,0x0810DD,0x087330,0x079AD1,
  0x060000,0x04B6D4,0x051B65,0x040337,0x033F47,0x01B970,0x02C38F,0x0168B6,
  0x03A730,0x02DEC6,0x0211BA,0x01AE14,0x020CDD,0x010B93,0x01283E,0x00A0C4 },
{ 0x050000,0x075E60,0x083C4D,0x0B6C4C,0x06F0ED,0x069D43,0x0B539C,0x0A3194,
  0x05A000,0x046B67,0x08AB44,0x06CFAA,0x03369E,0x01A35E,0x04B10F,0x0282E8,
  0x089307,0x070EBF,0x08739C,0x06A3F0,0x04DC82,0x027A72,0x0492F0,0x0254F0,
  0x089307,0x0BE497,0x08158B,0x0B3689,0x073000,0x09F827,0x05E489,0x082C66,
  0x096413,0x08739C,0x07B2FF,0x0737C2,0x043A64,0x06556D,0x026A04,0x035936,
  0x05F75A,0x055E94,0x036127,0x030A9E,0x0B33F1,0x0A1514,0x0A8FFC,0x098186,
  0x078000,0x05E489,0x06623F,0x050405,0x040F19,0x0227CC,0x037473,0x01C2E3,
  0x0490FC,0x039677,0x029629,0x021999,0x029015,0x014E78,0x01724E,0x00C8F5 },
{ 0x060000,0x08D7A6,0x09E1F6,0x0DB528,0x085450,0x07EFEA,0x0D9788,0x0C3B7E,
  0x06C000,0x054DAE,0x0A671E,0x082C66,0x03DB24,0x01F73E,0x05A145,0x03037D,
  0x0A4A08,0x087818,0x0A2455,0x07F7ED,0x05D569,0x02F955,0x057D20,0x02CC54,
  0x0A4A08,0x0E4582,0x09B373,0x0D74A5,0x08A000,0x0BF696,0x07123E,0x09CEE0,
  0x0B44E4,0x0A2455,0x093D32,0x08A950,0x0512DF,0x0799B6,0x02E59E,0x0404A7,
  0x0728D2,0x06717F,0x040E2F,0x03A657,0x0D7187,0x0C194B,0x0CACC8,0x0B683A,
  0x090000,0x07123E,0x07A918,0x0604D2,0x04DEEA,0x029629,0x042556,0x021D11,
  0x057AC8,0x044E28,0x031A97,0x02851E,0x03134C,0x01915C,0x01BC5D,0x00F126 },
{ 0x080000,0x0BCA33,0x0D2D48,0x1246E0,0x0B1B15,0x0A9538,0x121F5F,0x104F53,
  0x090000,0x07123E,0x0DDED2,0x0AE5DD,0x052430,0x029EFD,0x0781B1,0x0404A7,
  0x0DB80B,0x0B4ACB,0x0D85C7,0x0A9FE7,0x07C736,0x03F71D,0x075180,0x03BB1A,
  0x0DB80B,0x130757,0x0CEF44,0x11F0DC,0x0B8000,0x0FF372,0x096DA8,0x0D13D6,
  0x0F0686,0x0D85C7,0x0C5198,0x0B8C6A,0x06C3D4,0x0A2248,0x03DCD3,0x055B8A,
  0x098BC3,0x089754,0x05683E,0x04DDC9,0x11ECB4,0x1021B9,0x10E661,0x0F35A3,
  0x0C0000,0x096DA8,0x0A36CB,0x08066E,0x067E8E,0x0372E1,0x05871E,0x02D16B,
  0x074E60,0x05BD8B,0x042374,0x035C28,0x0419BB,0x021726,0x02507C,0x014188 },
{ 0x0C0000,0x11AF4C,0x13C3EC,0x1B6A50,0x10A89F,0x0FDFD4,0x1B2F0F,0x1876FD,
  0x0D8000,0x0A9B5D,0x14CE3C,0x1058CB,0x07B649,0x03EE7B,0x0B4289,0x0606FB,
  0x149410,0x10F030,0x1448AB,0x0FEFDA,0x0BAAD2,0x05F2AB,0x0AFA40,0x0598A7,
  0x149410,0x1C8B03,0x1366E6,0x1AE949,0x114000,0x17ED2B,0x0E247C,0x139DC1,
  0x1689C8,0x1448AB,0x127A63,0x11529F,0x0A25BE,0x0F336D,0x05CB3C,0x08094E,
  0x0E51A4,0x0CE2FE,0x081C5D,0x074CAE,0x1AE30E,0x183296,0x195991,0x16D074,
  0x120000,0x0E247C,0x0F5230,0x0C09A5,0x09BDD5,0x052C51,0x084AAC,0x043A21,
  0x0AF590,0x089C51,0x06352E,0x050A3B,0x062698,0x0322B9,0x0378BA,0x01E24D },
{ 0x110000,0x190DAC,0x1C0039,0x26D69C,0x17998C,0x167D16,0x2682AB,0x22A891,
  0x132000,0x0F06C3,0x1D797F,0x172876,0x0AECE7,0x0591D9,0x0FF398,0x0889E3,
  0x1D2717,0x17FEEF,0x1CBC47,0x1693CA,0x108754,0x086D1D,0x0F8D30,0x07ED98,
  0x1D2717,0x286F9A,0x1B7C71,0x261FD3,0x187000,0x21E552,0x140904,0x1BCA27,
  0x1FEDDC,0x1CBC47,0x1A2D62,0x188A62,0x0E6022,0x1588DA,0x083540,0x0B6284,
  0x1448FE,0x124192,0x0B7D84,0x0A574B,0x2616FF,0x2247AA,0x23E98D,0x2051FA,
  0x198000,0x140904,0x15B46F,0x110DAA,0x0DCCEE,0x07541E,0x0BBF1F,0x05FD04,
  0x0F868B,0x0C32C8,0x08CB57,0x0723D4,0x08B6AD,0x047130,0x04EB08,0x02AB42 },
{ 0x160000,0x206C0C,0x243C86,0x3242E8,0x1E8A79,0x1D1A59,0x31D646,0x2CDA25,
  0x18C000,0x13722A,0x2624C3,0x1DF820,0x0E2385,0x073537,0x14A4A7,0x0B0CCC,
  0x25BA1D,0x1F0DAE,0x252FE4,0x1D37BB,0x1563D6,0x0AE78E,0x142021,0x0A4288,
  0x25BA1D,0x345430,0x2391FB,0x31565C,0x1FA000,0x2BDD7A,0x19ED8D,0x23F68C,
  0x2951EF,0x252FE4,0x21E061,0x1FC224,0x129A87,0x1BDE47,0x0A9F44,0x0EBBBA,
  0x1A4058,0x17A026,0x0EDEAB,0x0D61E9,0x314AEF,0x2C5CBE,0x2E798A,0x29D380,
  0x210000,0x19ED8D,0x1C16AE,0x1611AE,0x11DC06,0x097BEA,0x0F3391,0x07BFE7,
  0x141787,0x0FC93E,0x0B617F,0x093D6D,0x0B46C1,0x05BFA8,0x065D55,0x037437 },
{ 0x1C0000,0x2943B2,0x2E1E7C,0x3FF810,0x26DEC9,0x250A43,0x3F6DCE,0x3915A3,
  0x1F8000,0x18BFD8,0x308BE1,0x262485,0x11FEA9,0x092C75,0x1A45EB,0x0E1049,
  0x300425,0x2785C6,0x2F5439,0x252FA8,0x1B393F,0x0DE0E4,0x199D41,0x0D0EDC,
  0x300425,0x4299B2,0x2D456E,0x3ECB00,0x284000,0x37D40F,0x20FFCB,0x2DC56D,
  0x3496D3,0x2F5439,0x2B1D93,0x286B74,0x17AD66,0x2377FE,0x0D84E2,0x12C062,
  0x21692A,0x1E11A5,0x12ECDA,0x110840,0x3EBC76,0x387608,0x3B2652,0x353BBA,
  0x2A0000,0x20FFCB,0x23BFC6,0x1C1681,0x16BAF1,0x0C1213,0x1358E8,0x09DCF8,
  0x19924F,0x141767,0x0E7C16,0x0BC28A,0x0E5A0D,0x075104,0x0819B2,0x04655D },
{ 0x220000,0x321B58,0x380072,0x4DAD38,0x2F3318,0x2CFA2D,0x4D0556,0x455122,
  0x264000,0x1E0D86,0x3AF2FE,0x2E50EB,0x15D9CE,0x0B23B2,0x1FE730,0x1113C7,
  0x3A4E2D,0x2FFDDF,0x39788E,0x2D2795,0x210EA8,0x10DA39,0x1F1A61,0x0FDB2F,
  0x3A4E2D,0x50DF33,0x36F8E1,0x4C3FA5,0x30E000,0x43CAA5,0x281209,0x37944D,
  0x3FDBB7,0x39788E,0x345AC4,0x3114C3,0x1CC044,0x2B11B4,0x106A80,0x16C509,
  0x2891FC,0x248324,0x16FB08,0x14AE97,0x4C2DFD,0x448F54,0x47D31B,0x40A3F5,
  0x330000,0x281209,0x2B68DF,0x221B53,0x1B99DB,0x0EA83B,0x177E3E,0x0BFA09,
  0x1F0D17,0x18658F,0x1196AE,0x0E47A8,0x116D5A,0x08E260,0x09D60F,0x055684 },
{ 0x2C0000,0x40D818,0x48790C,0x6485D0,0x3D14F2,0x3A34B2,0x63AC8D,0x59B44A,
  0x318000,0x26E454,0x4C4986,0x3BF03F,0x1C470A,0x0E6A6E,0x29494D,0x161998,
  0x4B743A,0x3E1B5C,0x4A5FC7,0x3A6F75,0x2AC7AC,0x15CF1D,0x284041,0x148510,
  0x4B743A,0x68A861,0x4723F6,0x62ACB8,0x3F4000,0x57BAF3,0x33DB1A,0x47ED19,
  0x52A3DE,0x4A5FC7,0x43C0C2,0x3F8448,0x25350D,0x37BC8E,0x153E87,0x1D7775,
  0x3480B0,0x2F404C,0x1DBD56,0x1AC3D2,0x6295DE,0x58B97B,0x5CF313,0x53A701,
  0x420000,0x33DB1A,0x382D5C,0x2C235D,0x23B80D,0x12F7D4,0x1E6723,0x0F7FCF,
  0x282F0E,0x1F927D,0x16C2FF,0x127AD9,0x168D83,0x0B7F50,0x0CBAAA,0x06E86E }
};

/* =========================================================================
 * Audio transforms (radix-2 FFT, inverse RDFT, inverse DCT-III)
 * ========================================================================= */

static void fft_radix2(double *re, double *im, size_t n, int dir) {
    for (size_t i = 1u, j = 0u; i < n; ++i) {
        size_t bit = n >> 1;
        while (j & bit) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            double tr = re[i]; re[i] = re[j]; re[j] = tr;
            double ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    for (size_t len = 2u; len <= n; len <<= 1) {
        double ang = (double)dir * (2.0 * DIV_M_PI / (double)len);
        double wlen_r = cos(ang);
        double wlen_i = sin(ang);
        size_t half = len >> 1;
        for (size_t i = 0u; i < n; i += len) {
            double wr = 1.0, wi = 0.0;
            for (size_t k = 0u; k < half; ++k) {
                double ur = re[i + k], ui = im[i + k];
                double vr = re[i + k + half] * wr - im[i + k + half] * wi;
                double vi = re[i + k + half] * wi + im[i + k + half] * wr;
                re[i + k] = ur + vr;
                im[i + k] = ui + vi;
                re[i + k + half] = ur - vr;
                im[i + k + half] = ui - vi;
                double nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }
}

/* Matches inverse RDFT (scale 0.5) on packed Bink coefficients:
 * input coeffs[0] = Re[0], coeffs[1] = Re[N/2],
 * coeffs[2k] = Re[k], coeffs[2k+1] = Im[k] (with sign flip matching spec). */
static void bink_irdft(const float *coeffs, float *out, size_t n) {
    double re[DIV_BINK_AUD_MAX_LEN];
    double im[DIV_BINK_AUD_MAX_LEN];
    size_t half = n >> 1;
    re[0] = (double)coeffs[0];
    im[0] = 0.0;
    re[half] = (double)coeffs[1];
    im[half] = 0.0;
    for (size_t k = 1u; k < half; ++k) {
        double cr = (double)coeffs[2u * k];
        double ci = -(double)coeffs[2u * k + 1u];
        re[k] = cr;
        im[k] = ci;
        re[n - k] = cr;
        im[n - k] = -ci;
    }
    fft_radix2(re, im, n, +1);
    for (size_t i = 0u; i < n; ++i) {
        out[i] = (float)(0.5 * re[i]);
    }
}

/* Fast length-N inverse DCT-III via N-point complex FFT (Makhoul mapping),
 * scaled by 1/N after doubling DC (matching Bink DCT normalization). */
static void bink_idct3(const float *coeffs, float *out, size_t n) {
    double re[DIV_BINK_AUD_MAX_LEN];
    double im[DIV_BINK_AUD_MAX_LEN];
    double dc = (double)coeffs[0] * 2.0;
    re[0] = dc * 0.5;
    im[0] = 0.0;
    double step = DIV_M_PI / (2.0 * (double)n);
    for (size_t k = 1u; k < n; ++k) {
        double angle = step * (double)k;
        double c = (double)coeffs[k];
        re[k] = c * cos(angle);
        im[k] = c * sin(angle);
    }
    fft_radix2(re, im, n, +1);
    double inv_n = 2.0 / (double)n;
    size_t half = n >> 1;
    for (size_t k = 0u; k < half; ++k) {
        out[2u * k] = (float)(re[k] * inv_n);
        out[2u * k + 1u] = (float)(re[n - 1u - k] * inv_n);
    }
}

/* =========================================================================
 * Bink Audio decoder (RDFT 0xE000 and DCT 0x7000)
 * ========================================================================= */

static float bink_get_float29(div_bink_br_t *br) {
    int power = (int)br_get(br, 5u);
    uint32_t mant = br_get(br, 23u);
    float f = ldexpf((float)mant, power - 23);
    if (br_get1(br)) f = -f;
    return f;
}

static int16_t float_to_s16(float x) {
    if (!isfinite(x)) return 0;
    if (x >= 1.0f) return 32767;
    if (x <= -1.0f) return -32768;
    float s = x * 32768.0f;
    if (s >= 32767.0f) return 32767;
    if (s <= -32768.0f) return -32768;
    return (int16_t)lrintf(s);
}

void div_bink_audio_decoder_init(div_bink_audio_decoder_t *dec) {
    if (!dec) return;
    memset(dec, 0, sizeof(*dec));
    dec->first = true;
}

void div_bink_audio_decoder_reset(div_bink_audio_decoder_t *dec) {
    if (!dec) return;
    memset(dec->previous, 0, sizeof(dec->previous));
    dec->first = true;
}

div_status_t div_bink_audio_decoder_configure(div_bink_audio_decoder_t *dec,
                                              const div_bink_header_t *hdr,
                                              uint32_t track_index) {
    if (!dec || !hdr || track_index >= hdr->audio_track_count) return DIV_ERR_INVALID;
    const div_bink_audio_track_t *t = &hdr->audio_tracks[track_index];
    if (!t->supported || t->sample_rate == 0u ||
        t->channels < 1u || t->channels > DIV_BINK_AUD_MAX_CH)
        return DIV_ERR_UNSUPPORTED;

    div_bink_audio_decoder_init(dec);
    dec->sample_rate = t->sample_rate;
    dec->channels = t->channels;
    dec->uses_dct = t->uses_dct;
    dec->version_b = (hdr->revision == 'b');

    uint32_t frame_len_bits;
    if (t->sample_rate < 22050u) frame_len_bits = 9u;
    else if (t->sample_rate < 44100u) frame_len_bits = 10u;
    else frame_len_bits = 11u;

    uint32_t eff_sr = t->sample_rate;
    if (!dec->uses_dct) {
        eff_sr *= t->channels;
        if (!dec->version_b && t->channels == 2u) {
            frame_len_bits += 1u;
        }
    }
    if (frame_len_bits > 11u) return DIV_ERR_UNSUPPORTED;

    dec->frame_len = 1u << frame_len_bits;
    dec->overlap_len = dec->frame_len / 16u;
    uint32_t internal_ch = dec->uses_dct ? dec->channels : 1u;
    dec->block_size = (dec->frame_len - dec->overlap_len) * internal_ch;

    if (!dec->uses_dct)
        dec->root = 2.0f / (sqrtf((float)dec->frame_len) * 32768.0f);
    else
        dec->root = (float)dec->frame_len / (sqrtf((float)dec->frame_len) * 32768.0f);

    for (uint32_t i = 0u; i < 96u; ++i) {
        dec->quant_table[i] = expf((float)i * 0.15289164787221953823f) * dec->root;
    }

    uint32_t sr_half = (eff_sr + 1u) / 2u;
    uint32_t nb;
    for (nb = 1u; nb < 25u; ++nb) {
        if (sr_half <= k_bink_crit_freqs[nb - 1u]) break;
    }
    dec->num_bands = nb;
    dec->bands[0] = 2u;
    for (uint32_t i = 1u; i < nb; ++i) {
        dec->bands[i] = ((uint32_t)k_bink_crit_freqs[i - 1u] * dec->frame_len / sr_half) & ~1u;
    }
    dec->bands[nb] = dec->frame_len;
    dec->first = true;
    dec->initialized = true;
    return DIV_OK;
}

static div_status_t bink_audio_decode_block(div_bink_audio_decoder_t *dec,
                                            div_bink_br_t *br,
                                            float out[DIV_BINK_AUD_MAX_CH][DIV_BINK_AUD_MAX_LEN]) {
    uint32_t internal_ch = dec->uses_dct ? dec->channels : 1u;
    float coeffs[DIV_BINK_AUD_MAX_LEN];

    if (dec->uses_dct) {
        if (br_bits_left(br) < 2u) return DIV_ERR_BOUNDS;
        br_skip(br, 2u);
    }

    for (uint32_t ch = 0u; ch < internal_ch; ++ch) {
        if (dec->version_b) {
            if (br_bits_left(br) < 64u) return DIV_ERR_BOUNDS;
            uint32_t u0 = br_get(br, 32u);
            uint32_t u1 = br_get(br, 32u);
            float f0 = 0.0f, f1 = 0.0f;
            memcpy(&f0, &u0, sizeof(f0));
            memcpy(&f1, &u1, sizeof(f1));
            coeffs[0] = f0 * dec->root;
            coeffs[1] = f1 * dec->root;
        } else {
            if (br_bits_left(br) < 58u) return DIV_ERR_BOUNDS;
            coeffs[0] = bink_get_float29(br) * dec->root;
            coeffs[1] = bink_get_float29(br) * dec->root;
        }

        if (br_bits_left(br) < (size_t)dec->num_bands * 8u) return DIV_ERR_BOUNDS;
        float quant[25];
        for (uint32_t i = 0u; i < dec->num_bands; ++i) {
            uint32_t v = br_get(br, 8u);
            if (v > 95u) v = 95u;
            quant[i] = dec->quant_table[v];
        }

        uint32_t k = 0u;
        float q = quant[0];
        uint32_t i = 2u;
        while (i < dec->frame_len) {
            uint32_t j;
            if (dec->version_b) {
                j = i + 16u;
            } else {
                if (br_bits_left(br) < 1u) return DIV_ERR_BOUNDS;
                if (br_get1(br)) {
                    if (br_bits_left(br) < 4u) return DIV_ERR_BOUNDS;
                    uint32_t idx = br_get(br, 4u);
                    j = i + (uint32_t)k_bink_aud_rle[idx] * 8u;
                } else {
                    j = i + 8u;
                }
            }
            if (j > dec->frame_len) j = dec->frame_len;
            if (br_bits_left(br) < 4u) return DIV_ERR_BOUNDS;
            unsigned width = br_get(br, 4u);
            if (width == 0u) {
                memset(&coeffs[i], 0, (size_t)(j - i) * sizeof(float));
                i = j;
                while (k < dec->num_bands && dec->bands[k] < i) {
                    q = quant[k++];
                }
            } else {
                while (i < j) {
                    if (k < dec->num_bands && dec->bands[k] == i) {
                        q = quant[k++];
                    }
                    if (br_bits_left(br) < width) return DIV_ERR_BOUNDS;
                    uint32_t mag = br_get(br, width);
                    if (mag != 0u) {
                        if (br_bits_left(br) < 1u) return DIV_ERR_BOUNDS;
                        coeffs[i] = br_get1(br) ? (-q * (float)mag) : (q * (float)mag);
                    } else {
                        coeffs[i] = 0.0f;
                    }
                    i++;
                }
            }
        }

        if (dec->uses_dct) {
            bink_idct3(coeffs, out[ch], dec->frame_len);
        } else {
            bink_irdft(coeffs, out[ch], dec->frame_len);
        }
    }

    uint32_t count = dec->overlap_len * internal_ch;
    for (uint32_t ch = 0u; ch < internal_ch; ++ch) {
        if (!dec->first) {
            uint32_t j = ch;
            for (uint32_t i = 0u; i < dec->overlap_len; ++i, j += internal_ch) {
                out[ch][i] = (dec->previous[ch][i] * (float)(count - j) +
                              out[ch][i] * (float)j) / (float)count;
            }
        }
        memcpy(dec->previous[ch], &out[ch][dec->frame_len - dec->overlap_len],
               (size_t)dec->overlap_len * sizeof(float));
    }
    dec->first = false;
    return DIV_OK;
}

div_status_t div_bink_audio_decode_packet(div_bink_audio_decoder_t *dec,
                                          const uint8_t *pkt_data, size_t pkt_size,
                                          int16_t **out_pcm, size_t *out_frames) {
    if (!dec || !dec->initialized || !pkt_data || !out_pcm || !out_frames)
        return DIV_ERR_INVALID;
    *out_pcm = NULL;
    *out_frames = 0u;
    if (pkt_size < 4u) return DIV_ERR_BOUNDS;

    uint32_t reported_bytes = read_u32_le(pkt_data);
    size_t sample_bytes = (size_t)dec->channels * sizeof(int16_t);
    size_t target_frames = sample_bytes > 0u ? (size_t)reported_bytes / sample_bytes : 0u;
    if (target_frames == 0u) return DIV_OK;

    div_bink_br_t br;
    br_init(&br, pkt_data, pkt_size);
    br_skip(&br, 32u);

    size_t frames_per_blk = dec->uses_dct
        ? (size_t)(dec->frame_len - dec->overlap_len)
        : (size_t)(dec->block_size / dec->channels);
    if (frames_per_blk == 0u) return DIV_ERR_INVALID;

    size_t cap = target_frames + frames_per_blk;
    if (cap > (size_t)SIZE_MAX / (dec->channels * sizeof(int16_t)))
        return DIV_ERR_BOUNDS;
    int16_t *pcm = (int16_t *)malloc(cap * dec->channels * sizeof(int16_t));
    if (!pcm) return DIV_ERR_INTERNAL;

    float blk_out[DIV_BINK_AUD_MAX_CH][DIV_BINK_AUD_MAX_LEN];
    size_t produced = 0u;
    while (produced < target_frames && br_bits_left(&br) >= 32u) {
        div_status_t st = bink_audio_decode_block(dec, &br, blk_out);
        if (st != DIV_OK) break;
        br_align32(&br);

        size_t to_copy = frames_per_blk;
        if (produced + to_copy > target_frames) to_copy = target_frames - produced;
        if (dec->uses_dct) {
            for (size_t i = 0u; i < to_copy; ++i) {
                for (uint32_t ch = 0u; ch < dec->channels; ++ch) {
                    pcm[(produced + i) * dec->channels + ch] = float_to_s16(blk_out[ch][i]);
                }
            }
        } else {
            size_t total_floats = to_copy * dec->channels;
            for (size_t i = 0u; i < total_floats; ++i) {
                pcm[produced * dec->channels + i] = float_to_s16(blk_out[0][i]);
            }
        }
        produced += to_copy;
    }

    *out_pcm = pcm;
    *out_frames = produced;
    return produced > 0u ? DIV_OK : DIV_ERR_INVALID;
}

div_status_t div_bink_decode_audio_all(const uint8_t *data, size_t data_size,
                                       uint32_t track_index, size_t max_out_frames,
                                       int16_t **out_pcm, size_t *out_frames,
                                       uint32_t *out_sample_rate, uint32_t *out_channels) {
    if (!data || !out_pcm || !out_frames) return DIV_ERR_INVALID;
    *out_pcm = NULL;
    *out_frames = 0u;
    if (out_sample_rate) *out_sample_rate = 0u;
    if (out_channels) *out_channels = 0u;

    div_bink_stream_t stream;
    div_status_t st = div_bink_open_memory(&stream, data, data_size);
    if (st != DIV_OK) return st;
    if (track_index >= stream.header.audio_track_count) return DIV_ERR_BOUNDS;

    div_bink_audio_decoder_t dec;
    st = div_bink_audio_decoder_configure(&dec, &stream.header, track_index);
    if (st != DIV_OK) return st;

    size_t ch = dec.channels;
    size_t cap = max_out_frames > 0u ? max_out_frames : 1048576u;
    int16_t *acc = NULL;
    size_t acc_len = 0u, acc_cap = 0u;

    for (uint32_t f = 0u; f < stream.header.frame_count && acc_len < cap; ++f) {
        st = div_bink_enqueue_next(&stream);
        if (st != DIV_OK) break;
        div_bink_packet_t pkt;
        while (div_bink_dequeue_packet(&stream, &pkt)) {
            if (!pkt.is_audio || pkt.audio_track_index != track_index || pkt.skipped_unsupported)
                continue;
            int16_t *chunk = NULL;
            size_t nframes = 0u;
            if (div_bink_audio_decode_packet(&dec, data + pkt.offset, pkt.size, &chunk, &nframes) != DIV_OK) {
                free(chunk);
                continue;
            }
            if (acc_len + nframes > cap) nframes = cap - acc_len;
            if (acc_len + nframes > acc_cap) {
                size_t ncap = acc_cap == 0u ? 16384u : acc_cap * 2u;
                while (ncap < acc_len + nframes) ncap *= 2u;
                if (ncap > cap) ncap = cap;
                int16_t *nbuf = (int16_t *)realloc(acc, ncap * ch * sizeof(int16_t));
                if (!nbuf) {
                    free(chunk);
                    free(acc);
                    return DIV_ERR_INTERNAL;
                }
                acc = nbuf;
                acc_cap = ncap;
            }
            memcpy(acc + acc_len * ch, chunk, nframes * ch * sizeof(int16_t));
            acc_len += nframes;
            free(chunk);
        }
    }

    *out_pcm = acc;
    *out_frames = acc_len;
    if (out_sample_rate) *out_sample_rate = dec.sample_rate;
    if (out_channels) *out_channels = dec.channels;
    return acc_len > 0u ? DIV_OK : DIV_ERR_INVALID;
}

/* =========================================================================
 * Bink 1 Video decoder (BIKi / BIKf)
 * ========================================================================= */

enum {
    BINK_FLAG_ALPHA = 0x00100000u
};

enum {
    BINK_SRC_BLOCK_TYPES = 0,
    BINK_SRC_SUB_BLOCK_TYPES,
    BINK_SRC_COLORS,
    BINK_SRC_PATTERN,
    BINK_SRC_X_OFF,
    BINK_SRC_Y_OFF,
    BINK_SRC_INTRA_DC,
    BINK_SRC_INTER_DC,
    BINK_SRC_RUN,
    BINK_NB_SRC
};

enum {
    BINK_BLK_SKIP = 0,
    BINK_BLK_SCALED,
    BINK_BLK_MOTION,
    BINK_BLK_RUN,
    BINK_BLK_RESIDUE,
    BINK_BLK_INTRA,
    BINK_BLK_FILL,
    BINK_BLK_INTER,
    BINK_BLK_PATTERN,
    BINK_BLK_RAW
};

static int32_t bink_mul_shift11(int32_t x, int32_t y) {
    uint32_t prod = (uint32_t)x * (uint32_t)y;
    return (prod & 0x80000000u)
        ? (int32_t)((prod >> 11) | 0xFFE00000u)
        : (int32_t)(prod >> 11);
}

static void bink_idct_1d_col(int32_t *dst, const int32_t *src) {
    if ((src[8] | src[16] | src[24] | src[32] | src[40] | src[48] | src[56]) == 0) {
        for (int i = 0; i < 8; ++i) dst[i * 8] = src[0];
        return;
    }
    const int32_t a0 = src[0] + src[32];
    const int32_t a1 = src[0] - src[32];
    const int32_t a2 = src[16] + src[48];
    const int32_t a3 = bink_mul_shift11(2896, src[16] - src[48]);
    const int32_t a4 = src[40] + src[24];
    const int32_t a5 = src[40] - src[24];
    const int32_t a6 = src[8] + src[56];
    const int32_t a7 = src[8] - src[56];
    const int32_t b0 = a4 + a6;
    const int32_t b1 = bink_mul_shift11(3784, a5 + a7);
    const int32_t b2 = bink_mul_shift11(-5352, a5) - b0 + b1;
    const int32_t b3 = bink_mul_shift11(2896, a6 - a4) - b2;
    const int32_t b4 = bink_mul_shift11(2217, a7) + b3 - b1;
    dst[0]  = a0 + a2 + b0;
    dst[8]  = a1 + a3 - a2 + b2;
    dst[16] = a1 - a3 + a2 + b3;
    dst[24] = a0 - a2 - b4;
    dst[32] = a0 - a2 + b4;
    dst[40] = a1 - a3 + a2 - b3;
    dst[48] = a1 + a3 - a2 - b2;
    dst[56] = a0 + a2 - b0;
}

static void bink_idct_1d_row_i32(int32_t *dst, const int32_t *src) {
    const int32_t a0 = src[0] + src[4];
    const int32_t a1 = src[0] - src[4];
    const int32_t a2 = src[2] + src[6];
    const int32_t a3 = bink_mul_shift11(2896, src[2] - src[6]);
    const int32_t a4 = src[5] + src[3];
    const int32_t a5 = src[5] - src[3];
    const int32_t a6 = src[1] + src[7];
    const int32_t a7 = src[1] - src[7];
    const int32_t b0 = a4 + a6;
    const int32_t b1 = bink_mul_shift11(3784, a5 + a7);
    const int32_t b2 = bink_mul_shift11(-5352, a5) - b0 + b1;
    const int32_t b3 = bink_mul_shift11(2896, a6 - a4) - b2;
    const int32_t b4 = bink_mul_shift11(2217, a7) + b3 - b1;
    dst[0] = (a0 + a2 + b0 + 0x7F) >> 8;
    dst[1] = (a1 + a3 - a2 + b2 + 0x7F) >> 8;
    dst[2] = (a1 - a3 + a2 + b3 + 0x7F) >> 8;
    dst[3] = (a0 - a2 - b4 + 0x7F) >> 8;
    dst[4] = (a0 - a2 + b4 + 0x7F) >> 8;
    dst[5] = (a1 - a3 + a2 - b3 + 0x7F) >> 8;
    dst[6] = (a1 + a3 - a2 - b2 + 0x7F) >> 8;
    dst[7] = (a0 + a2 - b0 + 0x7F) >> 8;
}

static void bink_idct_put(uint8_t *dst, uint32_t stride, const int32_t block[64]) {
    int32_t tmp[64], row[8];
    for (int i = 0; i < 8; ++i) bink_idct_1d_col(&tmp[i], &block[i]);
    for (int i = 0; i < 8; ++i) {
        bink_idct_1d_row_i32(row, &tmp[i * 8]);
        for (int j = 0; j < 8; ++j) {
            dst[(size_t)i * stride + (size_t)j] = (uint8_t)(row[j] & 0xFF);
        }
    }
}

static void bink_idct_add(uint8_t *dst, uint32_t stride, const int32_t block[64]) {
    int32_t tmp[64], row[8];
    for (int i = 0; i < 8; ++i) bink_idct_1d_col(&tmp[i], &block[i]);
    for (int i = 0; i < 8; ++i) {
        bink_idct_1d_row_i32(row, &tmp[i * 8]);
        for (int j = 0; j < 8; ++j) {
            uint8_t *p = &dst[(size_t)i * stride + (size_t)j];
            *p = (uint8_t)(((int)*p + row[j]) & 0xFF);
        }
    }
}

static void bink_scale_block_2x(const uint8_t src[64], uint8_t *dst, uint32_t stride) {
    for (int j = 0; j < 8; ++j) {
        uint8_t *d0 = dst + (size_t)(j * 2) * stride;
        uint8_t *d1 = d0 + stride;
        for (int i = 0; i < 8; ++i) {
            uint8_t v = src[j * 8 + i];
            d0[i * 2] = d0[i * 2 + 1] = d1[i * 2] = d1[i * 2 + 1] = v;
        }
    }
}

static void bink_copy_8x8(uint8_t *dst, const uint8_t *src, uint32_t stride) {
    uint8_t tmp[64];
    for (int i = 0; i < 8; ++i) {
        memcpy(tmp + i * 8, src + (size_t)i * stride, 8u);
    }
    for (int i = 0; i < 8; ++i) {
        memcpy(dst + (size_t)i * stride, tmp + i * 8, 8u);
    }
}

static void bink_fill_rect(uint8_t *dst, uint8_t val, uint32_t stride, int sz) {
    for (int i = 0; i < sz; ++i) {
        memset(dst + (size_t)i * stride, val, (size_t)sz);
    }
}

static void bink_add_residue(uint8_t *dst, const int16_t block[64], uint32_t stride) {
    for (int i = 0; i < 8; ++i) {
        uint8_t *d = dst + (size_t)i * stride;
        for (int j = 0; j < 8; ++j) {
            d[j] = (uint8_t)(((int)d[j] + (int)block[i * 8 + j]) & 0xFF);
        }
    }
}

static uint8_t bink_get_huff(div_bink_br_t *br, const div_bink_tree_t *tree) {
    int tn = tree->vlc_num;
    if (tn == 0) {
        return tree->syms[br_get(br, 4u)];
    }
    uint32_t peek = br_peek(br, 7u);
    for (int s = 0; s < 16; ++s) {
        unsigned len = k_bink_tree_lens[tn][s];
        uint32_t code = k_bink_tree_bits[tn][s];
        uint32_t mask = (1u << len) - 1u;
        if ((peek & mask) == code) {
            br_skip(br, len);
            return tree->syms[s];
        }
    }
    return tree->syms[0];
}

static void bink_merge_syms(div_bink_br_t *br, uint8_t *dst, const uint8_t *src, int size) {
    const uint8_t *src2 = src + size;
    int s1 = size, s2 = size;
    do {
        if (!br_get1(br)) {
            *dst++ = *src++;
            s1--;
        } else {
            *dst++ = *src2++;
            s2--;
        }
    } while (s1 > 0 && s2 > 0);
    while (s1-- > 0) *dst++ = *src++;
    while (s2-- > 0) *dst++ = *src2++;
}

static div_status_t bink_read_tree(div_bink_br_t *br, div_bink_tree_t *tree) {
    if (br_bits_left(br) < 4u) return DIV_ERR_BOUNDS;
    tree->vlc_num = (int)br_get(br, 4u);
    if (tree->vlc_num == 0) {
        for (int i = 0; i < 16; ++i) tree->syms[i] = (uint8_t)i;
        return DIV_OK;
    }
    uint8_t tmp1[16] = {0}, tmp2[16];
    if (br_get1(br)) {
        int len = (int)br_get(br, 3u);
        for (int i = 0; i <= len; ++i) {
            uint8_t sym = (uint8_t)br_get(br, 4u);
            tree->syms[i] = sym;
            tmp1[sym] = 1u;
        }
        for (int i = 0; i < 16 && len < 15; ++i) {
            if (!tmp1[i]) tree->syms[++len] = (uint8_t)i;
        }
    } else {
        int depth = (int)br_get(br, 2u);
        uint8_t *in = tmp1, *out = tmp2;
        for (int i = 0; i < 16; ++i) in[i] = (uint8_t)i;
        for (int i = 0; i <= depth; ++i) {
            int sz = 1 << i;
            for (int t = 0; t < 16; t += sz << 1) {
                bink_merge_syms(br, out + t, in + t, sz);
            }
            uint8_t *sw = in; in = out; out = sw;
        }
        memcpy(tree->syms, in, 16u);
    }
    return DIV_OK;
}

static void bink_init_lengths(div_bink_video_decoder_t *dec, uint32_t width, uint32_t bw) {
    width = (width + 7u) & ~7u;
    dec->bundle[BINK_SRC_BLOCK_TYPES].len = (int)floor_log2_u32((width >> 3) + 511u) + 1;
    dec->bundle[BINK_SRC_SUB_BLOCK_TYPES].len = (int)floor_log2_u32((width >> 4) + 511u) + 1;
    dec->bundle[BINK_SRC_COLORS].len = (int)floor_log2_u32(bw * 64u + 511u) + 1;
    int dc_len = (int)floor_log2_u32((width >> 3) + 511u) + 1;
    dec->bundle[BINK_SRC_INTRA_DC].len = dc_len;
    dec->bundle[BINK_SRC_INTER_DC].len = dc_len;
    dec->bundle[BINK_SRC_X_OFF].len = dc_len;
    dec->bundle[BINK_SRC_Y_OFF].len = dc_len;
    dec->bundle[BINK_SRC_PATTERN].len = (int)floor_log2_u32((bw << 3) + 511u) + 1;
    dec->bundle[BINK_SRC_RUN].len = (int)floor_log2_u32(bw * 48u + 511u) + 1;
}

static div_status_t bink_read_bundle_hdr(div_bink_br_t *br, div_bink_video_decoder_t *dec, int num) {
    if (num == BINK_SRC_COLORS) {
        for (int i = 0; i < 16; ++i) {
            div_status_t st = bink_read_tree(br, &dec->col_high[i]);
            if (st != DIV_OK) return st;
        }
        dec->col_lastval = 0;
    }
    if (num != BINK_SRC_INTRA_DC && num != BINK_SRC_INTER_DC) {
        div_status_t st = bink_read_tree(br, &dec->bundle[num].tree);
        if (st != DIV_OK) return st;
    }
    dec->bundle[num].cur_dec = dec->bundle[num].data;
    dec->bundle[num].cur_ptr = dec->bundle[num].data;
    return DIV_OK;
}

static bool bink_check_bundle(div_bink_br_t *br, div_bink_bundle_t *b, uint32_t *out_t) {
    if (!b->cur_dec || b->cur_dec > b->cur_ptr) return false;
    uint32_t t = br_get(br, (unsigned)b->len);
    if (t == 0u) {
        b->cur_dec = NULL;
        return false;
    }
    *out_t = t;
    return true;
}

static div_status_t bink_read_runs(div_bink_br_t *br, div_bink_bundle_t *b) {
    uint32_t t = 0u;
    if (!bink_check_bundle(br, b, &t)) return DIV_OK;
    if ((size_t)(b->data_end - b->cur_dec) < t) return DIV_ERR_BOUNDS;
    uint8_t *end = b->cur_dec + t;
    if (br_get1(br)) {
        uint8_t v = (uint8_t)br_get(br, 4u);
        memset(b->cur_dec, v, t);
        b->cur_dec = end;
    } else {
        while (b->cur_dec < end) {
            *b->cur_dec++ = bink_get_huff(br, &b->tree);
        }
    }
    return DIV_OK;
}

static div_status_t bink_read_motion(div_bink_br_t *br, div_bink_bundle_t *b) {
    uint32_t t = 0u;
    if (!bink_check_bundle(br, b, &t)) return DIV_OK;
    if ((size_t)(b->data_end - b->cur_dec) < t) return DIV_ERR_BOUNDS;
    uint8_t *end = b->cur_dec + t;
    if (br_get1(br)) {
        int v = (int)br_get(br, 4u);
        if (v != 0 && br_get1(br)) v = -v;
        memset(b->cur_dec, (uint8_t)(int8_t)v, t);
        b->cur_dec = end;
    } else {
        while (b->cur_dec < end) {
            int v = (int)bink_get_huff(br, &b->tree);
            if (v != 0 && br_get1(br)) v = -v;
            *b->cur_dec++ = (uint8_t)(int8_t)v;
        }
    }
    return DIV_OK;
}

static div_status_t bink_read_block_types(div_bink_br_t *br, div_bink_bundle_t *b) {
    uint32_t t = 0u;
    if (!bink_check_bundle(br, b, &t)) return DIV_OK;
    if ((size_t)(b->data_end - b->cur_dec) < t) return DIV_ERR_BOUNDS;
    uint8_t *end = b->cur_dec + t;
    if (br_get1(br)) {
        uint8_t v = (uint8_t)br_get(br, 4u);
        memset(b->cur_dec, v, t);
        b->cur_dec = end;
    } else {
        uint8_t last = 0u;
        while (b->cur_dec < end) {
            uint8_t v = bink_get_huff(br, &b->tree);
            if (v < 12u) {
                last = v;
                *b->cur_dec++ = v;
            } else {
                size_t run = k_bink_rlelens[v - 12u];
                if ((size_t)(end - b->cur_dec) < run) return DIV_ERR_BOUNDS;
                memset(b->cur_dec, last, run);
                b->cur_dec += run;
            }
        }
    }
    return DIV_OK;
}

static div_status_t bink_read_patterns(div_bink_br_t *br, div_bink_bundle_t *b) {
    uint32_t t = 0u;
    if (!bink_check_bundle(br, b, &t)) return DIV_OK;
    if ((size_t)(b->data_end - b->cur_dec) < t) return DIV_ERR_BOUNDS;
    uint8_t *end = b->cur_dec + t;
    while (b->cur_dec < end) {
        uint8_t lo = bink_get_huff(br, &b->tree);
        uint8_t hi = bink_get_huff(br, &b->tree);
        *b->cur_dec++ = (uint8_t)(lo | (hi << 4));
    }
    return DIV_OK;
}

static uint8_t bink_decode_color_byte(div_bink_br_t *br, div_bink_video_decoder_t *dec,
                                      div_bink_bundle_t *b) {
    int hi = (int)bink_get_huff(br, &dec->col_high[dec->col_lastval & 15]);
    dec->col_lastval = hi;
    int lo = (int)bink_get_huff(br, &b->tree);
    int v = (hi << 4) | lo;
    if (dec->revision < 'i') {
        int mag = v & 0x7F;
        if (v & 0x80) mag = -mag;
        v = mag + 0x80;
    }
    return (uint8_t)(v & 0xFF);
}

static div_status_t bink_read_colors(div_bink_br_t *br, div_bink_bundle_t *b,
                                     div_bink_video_decoder_t *dec) {
    uint32_t t = 0u;
    if (!bink_check_bundle(br, b, &t)) return DIV_OK;
    if ((size_t)(b->data_end - b->cur_dec) < t) return DIV_ERR_BOUNDS;
    uint8_t *end = b->cur_dec + t;
    if (br_get1(br)) {
        uint8_t v = bink_decode_color_byte(br, dec, b);
        memset(b->cur_dec, v, t);
        b->cur_dec = end;
    } else {
        while (b->cur_dec < end) {
            *b->cur_dec++ = bink_decode_color_byte(br, dec, b);
        }
    }
    return DIV_OK;
}

static div_status_t bink_read_dcs(div_bink_br_t *br, div_bink_bundle_t *b,
                                  int start_bits, int has_sign) {
    uint32_t len = 0u;
    if (!bink_check_bundle(br, b, &len)) return DIV_OK;
    if ((size_t)(b->data_end - b->cur_dec) < (size_t)len * 2u) return DIV_ERR_BOUNDS;
    int v = (int)br_get(br, (unsigned)(start_bits - has_sign));
    if (v != 0 && has_sign && br_get1(br)) v = -v;
    int16_t sv = (int16_t)v;
    memcpy(b->cur_dec, &sv, sizeof(sv));
    b->cur_dec += 2;
    uint32_t rem = len - 1u;
    for (uint32_t i = 0u; i < rem; i += 8u) {
        uint32_t chunk = (rem - i < 8u) ? (rem - i) : 8u;
        unsigned bsize = br_get(br, 4u);
        if (bsize != 0u) {
            for (uint32_t j = 0u; j < chunk; ++j) {
                int v2 = (int)br_get(br, bsize);
                if (v2 != 0 && br_get1(br)) v2 = -v2;
                v += v2;
                if (v < -32768 || v > 32767) return DIV_ERR_INVALID;
                sv = (int16_t)v;
                memcpy(b->cur_dec, &sv, sizeof(sv));
                b->cur_dec += 2;
            }
        } else {
            sv = (int16_t)v;
            for (uint32_t j = 0u; j < chunk; ++j) {
                memcpy(b->cur_dec, &sv, sizeof(sv));
                b->cur_dec += 2;
            }
        }
    }
    return DIV_OK;
}

static int bink_get_val(div_bink_video_decoder_t *dec, int src) {
    div_bink_bundle_t *b = &dec->bundle[src];
    if (src < BINK_SRC_X_OFF || src == BINK_SRC_RUN) {
        if (b->cur_ptr >= b->data_end) return 0;
        return *b->cur_ptr++;
    }
    if (src == BINK_SRC_X_OFF || src == BINK_SRC_Y_OFF) {
        if (b->cur_ptr >= b->data_end) return 0;
        return (int8_t)*b->cur_ptr++;
    }
    if ((size_t)(b->data_end - b->cur_ptr) < 2u) return 0;
    int16_t v = 0;
    memcpy(&v, b->cur_ptr, sizeof(v));
    b->cur_ptr += 2;
    return v;
}

static int bink_read_dct_coeffs(div_bink_br_t *br, int32_t block[64],
                                int *out_coef_count, int coef_idx[64]) {
    int coef_list[128], mode_list[128];
    int list_start = 64, list_end = 64;
    int coef_count = 0;
    if (br_bits_left(br) < 4u) return -1;

    coef_list[list_end] = 4;  mode_list[list_end++] = 0;
    coef_list[list_end] = 24; mode_list[list_end++] = 0;
    coef_list[list_end] = 44; mode_list[list_end++] = 0;
    coef_list[list_end] = 1;  mode_list[list_end++] = 3;
    coef_list[list_end] = 2;  mode_list[list_end++] = 3;
    coef_list[list_end] = 3;  mode_list[list_end++] = 3;

    int top_bits = (int)br_get(br, 4u);
    for (int bits = top_bits - 1; bits >= 0; --bits) {
        int list_pos = list_start;
        while (list_pos < list_end) {
            if (!(mode_list[list_pos] | coef_list[list_pos]) || !br_get1(br)) {
                list_pos++;
                continue;
            }
            int ccoef = coef_list[list_pos];
            int mode = mode_list[list_pos];
            if (mode == 0 || mode == 2) {
                if (mode == 0) {
                    coef_list[list_pos] = ccoef + 4;
                    mode_list[list_pos] = 1;
                } else {
                    coef_list[list_pos] = 0;
                    mode_list[list_pos++] = 0;
                }
                for (int i = 0; i < 4; ++i, ++ccoef) {
                    if (br_get1(br)) {
                        if (list_start <= 0) return -1;
                        coef_list[--list_start] = ccoef;
                        mode_list[list_start] = 3;
                    } else {
                        int t;
                        if (bits == 0) {
                            t = br_get1(br) ? -1 : 1;
                        } else {
                            t = (int)(br_get(br, (unsigned)bits) | (1u << bits));
                            if (br_get1(br)) t = -t;
                        }
                        if (ccoef < 0 || ccoef >= 64 || coef_count >= 64) return -1;
                        block[k_bink_scan[ccoef]] = t;
                        coef_idx[coef_count++] = ccoef;
                    }
                }
            } else if (mode == 1) {
                mode_list[list_pos] = 2;
                for (int i = 0; i < 3; ++i) {
                    ccoef += 4;
                    if (list_end >= 128) return -1;
                    coef_list[list_end] = ccoef;
                    mode_list[list_end++] = 2;
                }
            } else {
                int t;
                if (bits == 0) {
                    t = br_get1(br) ? -1 : 1;
                } else {
                    t = (int)(br_get(br, (unsigned)bits) | (1u << bits));
                    if (br_get1(br)) t = -t;
                }
                if (ccoef < 0 || ccoef >= 64 || coef_count >= 64) return -1;
                block[k_bink_scan[ccoef]] = t;
                coef_idx[coef_count++] = ccoef;
                coef_list[list_pos] = 0;
                mode_list[list_pos++] = 0;
            }
        }
    }
    *out_coef_count = coef_count;
    return (int)br_get(br, 4u);
}

static void bink_unquant(int32_t block[64], const int32_t quant[64],
                         int coef_count, const int coef_idx[64]) {
    block[0] = bink_mul_shift11(block[0], quant[0]);
    for (int i = 0; i < coef_count; ++i) {
        int idx = coef_idx[i];
        block[k_bink_scan[idx]] = bink_mul_shift11(block[k_bink_scan[idx]], quant[idx]);
    }
}

static void bink_read_residue(div_bink_br_t *br, int16_t block[64], int masks_count) {
    int coef_list[128], mode_list[128];
    int nz_coeff[64];
    int nz_count = 0;
    int list_start = 64, list_end = 64;

    coef_list[list_end] = 4;  mode_list[list_end++] = 0;
    coef_list[list_end] = 24; mode_list[list_end++] = 0;
    coef_list[list_end] = 44; mode_list[list_end++] = 0;
    coef_list[list_end] = 0;  mode_list[list_end++] = 2;

    unsigned start_shift = br_get(br, 3u);
    for (int mask = 1 << start_shift; mask > 0; mask >>= 1) {
        for (int i = 0; i < nz_count; ++i) {
            if (!br_get1(br)) continue;
            int idx = nz_coeff[i];
            if (block[idx] < 0) block[idx] = (int16_t)(block[idx] - mask);
            else block[idx] = (int16_t)(block[idx] + mask);
            if (--masks_count < 0) return;
        }
        int list_pos = list_start;
        while (list_pos < list_end) {
            if (!(coef_list[list_pos] | mode_list[list_pos]) || !br_get1(br)) {
                list_pos++;
                continue;
            }
            int ccoef = coef_list[list_pos];
            int mode = mode_list[list_pos];
            if (mode == 0 || mode == 2) {
                if (mode == 0) {
                    coef_list[list_pos] = ccoef + 4;
                    mode_list[list_pos] = 1;
                } else {
                    coef_list[list_pos] = 0;
                    mode_list[list_pos++] = 0;
                }
                for (int i = 0; i < 4; ++i, ++ccoef) {
                    if (br_get1(br)) {
                        if (list_start <= 0) return;
                        coef_list[--list_start] = ccoef;
                        mode_list[list_start] = 3;
                    } else {
                        if (ccoef < 0 || ccoef >= 64 || nz_count >= 64) return;
                        int p = k_bink_scan[ccoef];
                        nz_coeff[nz_count++] = p;
                        block[p] = (int16_t)(br_get1(br) ? -mask : mask);
                        if (--masks_count < 0) return;
                    }
                }
            } else if (mode == 1) {
                mode_list[list_pos] = 2;
                for (int i = 0; i < 3; ++i) {
                    ccoef += 4;
                    if (list_end >= 128) return;
                    coef_list[list_end] = ccoef;
                    mode_list[list_end++] = 2;
                }
            } else {
                if (ccoef < 0 || ccoef >= 64 || nz_count >= 64) return;
                int p = k_bink_scan[ccoef];
                nz_coeff[nz_count++] = p;
                block[p] = (int16_t)(br_get1(br) ? -mask : mask);
                coef_list[list_pos] = 0;
                mode_list[list_pos++] = 0;
                if (--masks_count < 0) return;
            }
        }
    }
}

static div_status_t bink_decode_plane(div_bink_video_decoder_t *dec, div_bink_br_t *br,
                                      uint8_t *cur_plane, uint8_t *prev_plane,
                                      uint32_t stride, uint32_t width, uint32_t height,
                                      bool use_prev) {
    uint32_t bw = (width + 7u) >> 3;
    uint32_t bh = (height + 7u) >> 3;
    if (bw == 0u || bh == 0u) return DIV_ERR_INVALID;
    uint32_t plane_w = width;
    if (plane_w < 8u) plane_w = 8u;

    bink_init_lengths(dec, plane_w, bw);
    for (int i = 0; i < BINK_NB_SRC; ++i) {
        div_status_t st = bink_read_bundle_hdr(br, dec, i);
        if (st != DIV_OK) return st;
    }

    uint8_t *ref_base = use_prev ? prev_plane : cur_plane;
    uint8_t *ref_end = ref_base + (size_t)(bw - 1u) * 8u + (size_t)(bh - 1u) * 8u * stride;

    int coordmap[64];
    for (int i = 0; i < 64; ++i) {
        coordmap[i] = (i & 7) + (i >> 3) * (int)stride;
    }

    int16_t res_blk[64];
    uint8_t ublock[64];
    int32_t dct_blk[64];
    int coef_idx[64];

    for (uint32_t by = 0u; by < bh; ++by) {
        div_status_t st;
        if ((st = bink_read_block_types(br, &dec->bundle[BINK_SRC_BLOCK_TYPES])) != DIV_OK) return st;
        if ((st = bink_read_block_types(br, &dec->bundle[BINK_SRC_SUB_BLOCK_TYPES])) != DIV_OK) return st;
        if ((st = bink_read_colors(br, &dec->bundle[BINK_SRC_COLORS], dec)) != DIV_OK) return st;
        if ((st = bink_read_patterns(br, &dec->bundle[BINK_SRC_PATTERN])) != DIV_OK) return st;
        if ((st = bink_read_motion(br, &dec->bundle[BINK_SRC_X_OFF])) != DIV_OK) return st;
        if ((st = bink_read_motion(br, &dec->bundle[BINK_SRC_Y_OFF])) != DIV_OK) return st;
        if ((st = bink_read_dcs(br, &dec->bundle[BINK_SRC_INTRA_DC], 11, 0)) != DIV_OK) return st;
        if ((st = bink_read_dcs(br, &dec->bundle[BINK_SRC_INTER_DC], 11, 1)) != DIV_OK) return st;
        if ((st = bink_read_runs(br, &dec->bundle[BINK_SRC_RUN])) != DIV_OK) return st;

        uint8_t *dst = cur_plane + (size_t)by * 8u * stride;
        uint8_t *prev = ref_base + (size_t)by * 8u * stride;

        for (uint32_t bx = 0u; bx < bw; ++bx, dst += 8, prev += 8) {
            int blk = bink_get_val(dec, BINK_SRC_BLOCK_TYPES);
            if (((by & 1u) || (bx & 1u)) && blk == BINK_BLK_SCALED) {
                bx++;
                dst += 8;
                prev += 8;
                continue;
            }
            switch (blk) {
            case BINK_BLK_SKIP:
                bink_copy_8x8(dst, prev, stride);
                break;
            case BINK_BLK_SCALED: {
                int sblk = bink_get_val(dec, BINK_SRC_SUB_BLOCK_TYPES);
                switch (sblk) {
                case BINK_BLK_RUN: {
                    const uint8_t *scan = k_bink_patterns[br_get(br, 4u)];
                    int i = 0;
                    do {
                        int run = bink_get_val(dec, BINK_SRC_RUN) + 1;
                        if (i + run > 64) return DIV_ERR_INVALID;
                        i += run;
                        if (br_get1(br)) {
                            uint8_t v = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                            for (int j = 0; j < run; ++j) ublock[*scan++] = v;
                        } else {
                            for (int j = 0; j < run; ++j) ublock[*scan++] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                        }
                    } while (i < 63);
                    if (i == 63) ublock[*scan++] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                    break;
                }
                case BINK_BLK_INTRA: {
                    memset(dct_blk, 0, sizeof(dct_blk));
                    dct_blk[0] = bink_get_val(dec, BINK_SRC_INTRA_DC);
                    int cc = 0;
                    int qi = bink_read_dct_coeffs(br, dct_blk, &cc, coef_idx);
                    if (qi < 0) return DIV_ERR_INVALID;
                    bink_unquant(dct_blk, k_bink_intra_quant[qi], cc, coef_idx);
                    bink_idct_put(ublock, 8u, dct_blk);
                    break;
                }
                case BINK_BLK_FILL: {
                    uint8_t v = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                    bink_fill_rect(dst, v, stride, 16);
                    break;
                }
                case BINK_BLK_PATTERN: {
                    uint8_t col[2];
                    col[0] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                    col[1] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                    for (int j = 0; j < 8; ++j) {
                        int v = bink_get_val(dec, BINK_SRC_PATTERN);
                        for (int i = 0; i < 8; ++i, v >>= 1) ublock[i + j * 8] = col[v & 1];
                    }
                    break;
                }
                case BINK_BLK_RAW:
                    for (int i = 0; i < 64; ++i) ublock[i] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                    break;
                default:
                    return DIV_ERR_INVALID;
                }
                if (sblk != BINK_BLK_FILL) {
                    bink_scale_block_2x(ublock, dst, stride);
                }
                bx++;
                dst += 8;
                prev += 8;
                break;
            }
            case BINK_BLK_MOTION: {
                int xoff = bink_get_val(dec, BINK_SRC_X_OFF);
                int yoff = bink_get_val(dec, BINK_SRC_Y_OFF);
                intptr_t off = (intptr_t)xoff + (intptr_t)yoff * (intptr_t)stride;
                const uint8_t *ref = prev + off;
                if (ref < ref_base || ref > ref_end) return DIV_ERR_BOUNDS;
                bink_copy_8x8(dst, ref, stride);
                break;
            }
            case BINK_BLK_RUN: {
                const uint8_t *scan = k_bink_patterns[br_get(br, 4u)];
                int i = 0;
                do {
                    int run = bink_get_val(dec, BINK_SRC_RUN) + 1;
                    if (i + run > 64) return DIV_ERR_INVALID;
                    i += run;
                    if (br_get1(br)) {
                        uint8_t v = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                        for (int j = 0; j < run; ++j) dst[coordmap[*scan++]] = v;
                    } else {
                        for (int j = 0; j < run; ++j) dst[coordmap[*scan++]] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                    }
                } while (i < 63);
                if (i == 63) dst[coordmap[*scan++]] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                break;
            }
            case BINK_BLK_RESIDUE: {
                int xoff = bink_get_val(dec, BINK_SRC_X_OFF);
                int yoff = bink_get_val(dec, BINK_SRC_Y_OFF);
                intptr_t off = (intptr_t)xoff + (intptr_t)yoff * (intptr_t)stride;
                const uint8_t *ref = prev + off;
                if (ref < ref_base || ref > ref_end) return DIV_ERR_BOUNDS;
                bink_copy_8x8(dst, ref, stride);
                memset(res_blk, 0, sizeof(res_blk));
                int mc = (int)br_get(br, 7u);
                bink_read_residue(br, res_blk, mc);
                bink_add_residue(dst, res_blk, stride);
                break;
            }
            case BINK_BLK_INTRA: {
                memset(dct_blk, 0, sizeof(dct_blk));
                dct_blk[0] = bink_get_val(dec, BINK_SRC_INTRA_DC);
                int cc = 0;
                int qi = bink_read_dct_coeffs(br, dct_blk, &cc, coef_idx);
                if (qi < 0) return DIV_ERR_INVALID;
                bink_unquant(dct_blk, k_bink_intra_quant[qi], cc, coef_idx);
                bink_idct_put(dst, stride, dct_blk);
                break;
            }
            case BINK_BLK_FILL: {
                uint8_t v = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                bink_fill_rect(dst, v, stride, 8);
                break;
            }
            case BINK_BLK_INTER: {
                int xoff = bink_get_val(dec, BINK_SRC_X_OFF);
                int yoff = bink_get_val(dec, BINK_SRC_Y_OFF);
                intptr_t off = (intptr_t)xoff + (intptr_t)yoff * (intptr_t)stride;
                const uint8_t *ref = prev + off;
                if (ref < ref_base || ref > ref_end) return DIV_ERR_BOUNDS;
                bink_copy_8x8(dst, ref, stride);
                memset(dct_blk, 0, sizeof(dct_blk));
                dct_blk[0] = bink_get_val(dec, BINK_SRC_INTER_DC);
                int cc = 0;
                int qi = bink_read_dct_coeffs(br, dct_blk, &cc, coef_idx);
                if (qi < 0) return DIV_ERR_INVALID;
                bink_unquant(dct_blk, k_bink_inter_quant[qi], cc, coef_idx);
                bink_idct_add(dst, stride, dct_blk);
                break;
            }
            case BINK_BLK_PATTERN: {
                uint8_t col[2];
                col[0] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                col[1] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                for (int i = 0; i < 8; ++i) {
                    int v = bink_get_val(dec, BINK_SRC_PATTERN);
                    uint8_t *d = dst + (size_t)i * stride;
                    for (int j = 0; j < 8; ++j, v >>= 1) d[j] = col[v & 1];
                }
                break;
            }
            case BINK_BLK_RAW:
                for (int i = 0; i < 8; ++i) {
                    for (int j = 0; j < 8; ++j) {
                        dst[(size_t)i * stride + (size_t)j] = (uint8_t)bink_get_val(dec, BINK_SRC_COLORS);
                    }
                }
                break;
            default:
                return DIV_ERR_INVALID;
            }
        }
    }

    br_align32(br);
    return DIV_OK;
}

void div_bink_video_decoder_init(div_bink_video_decoder_t *dec) {
    if (!dec) return;
    memset(dec, 0, sizeof(*dec));
}

void div_bink_video_decoder_free(div_bink_video_decoder_t *dec) {
    if (!dec) return;
    free(dec->cur_y);  free(dec->cur_u);  free(dec->cur_v);  free(dec->cur_a);
    free(dec->prev_y); free(dec->prev_u); free(dec->prev_v); free(dec->prev_a);
    free(dec->bundle_arena);
    memset(dec, 0, sizeof(*dec));
}

void div_bink_video_decoder_reset(div_bink_video_decoder_t *dec) {
    if (!dec) return;
    dec->has_prev = false;
    dec->frame_num = 0u;
    dec->col_lastval = 0;
}

div_status_t div_bink_video_decoder_configure(div_bink_video_decoder_t *dec,
                                              const div_bink_header_t *hdr) {
    if (!dec || !hdr || !hdr->video_supported ||
        hdr->width < 2u || hdr->height < 2u ||
        hdr->width > 16384u || hdr->height > 16384u)
        return DIV_ERR_INVALID;
    div_bink_video_decoder_free(dec);

    dec->width = hdr->width;
    dec->height = hdr->height;
    dec->revision = hdr->revision;
    dec->has_alpha = (hdr->video_flags & BINK_FLAG_ALPHA) != 0u;
    dec->swap_planes = (hdr->revision >= 'h');
    dec->is_full_range = (hdr->revision == 'k');

    /* Pad planes to 16px multiples so SCALED 16x16 blocks never touch OOB memory. */
    dec->y_stride = (hdr->width + 15u) & ~15u;
    dec->y_alloc_h = (hdr->height + 15u) & ~15u;
    uint32_t cw = (hdr->width + 1u) >> 1;
    uint32_t ch = (hdr->height + 1u) >> 1;
    dec->uv_stride = (cw + 15u) & ~15u;
    dec->uv_alloc_h = (ch + 15u) & ~15u;

    size_t y_bytes = (size_t)dec->y_stride * dec->y_alloc_h;
    size_t uv_bytes = (size_t)dec->uv_stride * dec->uv_alloc_h;
    size_t bw = (hdr->width + 7u) >> 3;
    size_t bh = (hdr->height + 7u) >> 3;
    size_t b_per = bw * bh * 64u;
    if (b_per == 0u || b_per > ((size_t)SIZE_MAX / 10u)) return DIV_ERR_BOUNDS;

    dec->cur_y = (uint8_t *)calloc(1u, y_bytes);
    dec->cur_u = (uint8_t *)calloc(1u, uv_bytes);
    dec->cur_v = (uint8_t *)calloc(1u, uv_bytes);
    dec->prev_y = (uint8_t *)calloc(1u, y_bytes);
    dec->prev_u = (uint8_t *)calloc(1u, uv_bytes);
    dec->prev_v = (uint8_t *)calloc(1u, uv_bytes);
    if (dec->has_alpha) {
        dec->cur_a = (uint8_t *)calloc(1u, y_bytes);
        dec->prev_a = (uint8_t *)calloc(1u, y_bytes);
    }
    dec->bundle_arena = (uint8_t *)calloc(10u, b_per);
    if (!dec->cur_y || !dec->cur_u || !dec->cur_v ||
        !dec->prev_y || !dec->prev_u || !dec->prev_v ||
        (dec->has_alpha && (!dec->cur_a || !dec->prev_a)) ||
        !dec->bundle_arena) {
        div_bink_video_decoder_free(dec);
        return DIV_ERR_INTERNAL;
    }

    for (size_t i = 0u; i < 10u; ++i) {
        dec->bundle[i].data = dec->bundle_arena + i * b_per;
        dec->bundle[i].data_end = dec->bundle[i].data + b_per;
    }
    dec->initialized = true;
    return DIV_OK;
}

static void bink_yuv_to_rgba(const div_bink_video_decoder_t *dec, uint8_t *rgba) {
    uint32_t w = dec->width, h = dec->height;
    for (uint32_t y = 0u; y < h; ++y) {
        const uint8_t *py = dec->cur_y + (size_t)y * dec->y_stride;
        const uint8_t *pu = dec->cur_u + (size_t)(y >> 1) * dec->uv_stride;
        const uint8_t *pv = dec->cur_v + (size_t)(y >> 1) * dec->uv_stride;
        const uint8_t *pa = dec->has_alpha ? (dec->cur_a + (size_t)y * dec->y_stride) : NULL;
        uint8_t *dst = rgba + (size_t)y * w * 4u;
        for (uint32_t x = 0u; x < w; ++x) {
            int Y = (int)py[x];
            int U = (int)pu[x >> 1] - 128;
            int V = (int)pv[x >> 1] - 128;
            int r, g, b;
            if (dec->is_full_range) {
                r = Y + ((359 * V) >> 8);
                g = Y - ((88 * U + 183 * V) >> 8);
                b = Y + ((454 * U) >> 8);
            } else {
                int c = Y - 16;
                r = (298 * c + 409 * V + 128) >> 8;
                g = (298 * c - 100 * U - 208 * V + 128) >> 8;
                b = (298 * c + 516 * U + 128) >> 8;
            }
            dst[x * 4u + 0u] = clamp_u8_int(r);
            dst[x * 4u + 1u] = clamp_u8_int(g);
            dst[x * 4u + 2u] = clamp_u8_int(b);
            dst[x * 4u + 3u] = pa ? pa[x] : 255u;
        }
    }
}

div_status_t div_bink_video_decode_packet(div_bink_video_decoder_t *dec,
                                          const uint8_t *pkt_data, size_t pkt_size,
                                          uint32_t frame_index,
                                          div_bink_video_frame_t *out_frame) {
    if (!dec || !dec->initialized || !pkt_data || !out_frame) return DIV_ERR_INVALID;
    memset(out_frame, 0, sizeof(*out_frame));

    div_bink_br_t br;
    br_init(&br, pkt_data, pkt_size);

    if (dec->has_alpha) {
        if (dec->revision >= 'i') br_skip(&br, 32u);
        div_status_t st = bink_decode_plane(dec, &br, dec->cur_a, dec->prev_a,
                                            dec->y_stride, dec->width, dec->height, dec->has_prev);
        if (st != DIV_OK) return st;
    }
    if (dec->revision >= 'i') br_skip(&br, 32u);

    uint8_t *cur_p[3] = { dec->cur_y, dec->cur_u, dec->cur_v };
    uint8_t *prev_p[3] = { dec->prev_y, dec->prev_u, dec->prev_v };

    for (int p = 0; p < 3; ++p) {
        int idx = (p == 0 || !dec->swap_planes) ? p : (p ^ 3);
        uint32_t stride = (p == 0) ? dec->y_stride : dec->uv_stride;
        uint32_t pw = (p == 0) ? dec->width : ((dec->width + 1u) >> 1);
        uint32_t ph = (p == 0) ? dec->height : ((dec->height + 1u) >> 1);
        div_status_t st = bink_decode_plane(dec, &br, cur_p[idx], prev_p[idx],
                                            stride, pw, ph, dec->has_prev);
        if (st != DIV_OK) return st;
        if (br_bits_left(&br) == 0u) break;
    }

    size_t rgba_size = (size_t)dec->width * dec->height * 4u;
    uint8_t *rgba = (uint8_t *)malloc(rgba_size);
    if (!rgba) return DIV_ERR_INTERNAL;
    bink_yuv_to_rgba(dec, rgba);

    /* Swap current and previous reference planes for the next frame. */
    uint8_t *t;
    t = dec->cur_y; dec->cur_y = dec->prev_y; dec->prev_y = t;
    t = dec->cur_u; dec->cur_u = dec->prev_u; dec->prev_u = t;
    t = dec->cur_v; dec->cur_v = dec->prev_v; dec->prev_v = t;
    if (dec->has_alpha) {
        t = dec->cur_a; dec->cur_a = dec->prev_a; dec->prev_a = t;
    }
    dec->has_prev = true;
    dec->frame_num++;

    out_frame->width = dec->width;
    out_frame->height = dec->height;
    out_frame->rgba = rgba;
    out_frame->rgba_size = rgba_size;
    out_frame->frame_index = frame_index;
    out_frame->has_alpha = dec->has_alpha;
    return DIV_OK;
}

div_status_t div_bink_decode_frame_n(const uint8_t *data, size_t data_size,
                                     uint32_t target_frame,
                                     div_bink_video_frame_t *out_frame) {
    if (!data || !out_frame) return DIV_ERR_INVALID;
    memset(out_frame, 0, sizeof(*out_frame));

    div_bink_stream_t stream;
    div_status_t st = div_bink_open_memory(&stream, data, data_size);
    if (st != DIV_OK) return st;
    if (!stream.header.video_supported) return DIV_ERR_UNSUPPORTED;
    if (target_frame >= stream.header.frame_count) return DIV_ERR_BOUNDS;

    div_bink_video_decoder_t dec;
    div_bink_video_decoder_init(&dec);
    st = div_bink_video_decoder_configure(&dec, &stream.header);
    if (st != DIV_OK) return st;

    st = div_bink_seek_keyframe(&stream, target_frame);
    if (st != DIV_OK) {
        div_bink_video_decoder_free(&dec);
        return st;
    }

    div_status_t final_st = DIV_ERR_INVALID;
    while (stream.next_frame_index <= target_frame) {
        uint32_t fidx = stream.next_frame_index;
        st = div_bink_enqueue_next(&stream);
        if (st != DIV_OK) {
            final_st = st;
            break;
        }
        div_bink_packet_t pkt;
        while (div_bink_dequeue_packet(&stream, &pkt)) {
            if (pkt.is_audio || pkt.skipped_unsupported) continue;
            div_bink_video_frame_t tmp = {0};
            st = div_bink_video_decode_packet(&dec, data + pkt.offset, pkt.size, fidx, &tmp);
            if (st != DIV_OK) {
                div_bink_video_frame_free(&tmp);
                final_st = st;
                goto done;
            }
            if (fidx == target_frame) {
                *out_frame = tmp;
                final_st = DIV_OK;
                goto done;
            }
            div_bink_video_frame_free(&tmp);
        }
    }

done:
    div_bink_video_decoder_free(&dec);
    return final_st;
}

void div_bink_video_frame_free(div_bink_video_frame_t *frame) {
    if (!frame) return;
    free(frame->rgba);
    memset(frame, 0, sizeof(*frame));
}
