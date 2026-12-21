/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_jpeg_enc.h — Clean-room integer baseline JFIF/JPEG YCbCr 4:2:0 encoder
 * for DJI Goggles N3 field live-streaming (zero AnalG3N / sdr dependencies).
 *
 * Written strictly from ITU-T T.81 / ISO/IEC 10918-1 (baseline DCT + Annex K
 * quantization and Huffman specifications). Converts studio-range BT.601
 * YUV420 planes directly into full-range JFIF baseline JPEG frames.
 *
 * License: GPL-3.0-or-later, see LICENSE; linking permission in THIRD_PARTY_NOTICES.md 1.1.
 */
#ifndef N3_JPEG_ENC_H
#define N3_JPEG_ENC_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ITU-T T.81 Annex K.1 standard luminance & chrominance base quantization matrices */
static const uint8_t k_n3j_base_qy[64] = {
    16, 11, 10, 16,  24,  40,  51,  61,
    12, 12, 14, 19,  26,  58,  60,  55,
    14, 13, 16, 24,  40,  57,  69,  56,
    14, 17, 22, 29,  51,  87,  80,  62,
    18, 22, 37, 56,  68, 109, 103,  77,
    24, 35, 55, 64,  81, 104, 113,  92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103,  99
};

static const uint8_t k_n3j_base_qc[64] = {
    17, 18, 24, 47, 99, 99, 99, 99,
    18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99
};

/* Zig-zag scan order: natural 8x8 index for each zig-zag position 0..63 */
static const uint8_t k_n3j_zigzag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

/* ITU-T T.81 Annex K.3 canonical Huffman code lengths and symbol lists */
static const uint8_t k_n3j_dc_y_nrcodes[16] = { 0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0 };
static const uint8_t k_n3j_dc_y_values[12]  = { 0,1,2,3,4,5,6,7,8,9,10,11 };
static const uint8_t k_n3j_dc_c_nrcodes[16] = { 0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0 };
static const uint8_t k_n3j_dc_c_values[12]  = { 0,1,2,3,4,5,6,7,8,9,10,11 };

static const uint8_t k_n3j_ac_y_nrcodes[16] = { 0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,125 };
static const uint8_t k_n3j_ac_y_values[162] = {
    0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
    0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
    0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
    0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
    0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
    0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
    0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
    0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
    0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
    0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa
};

static const uint8_t k_n3j_ac_c_nrcodes[16] = { 0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119 };
static const uint8_t k_n3j_ac_c_values[162] = {
    0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
    0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
    0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
    0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
    0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
    0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
    0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
    0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
    0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
    0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa
};

typedef struct {
    uint16_t code[256];
    uint8_t  bits[256];
} n3j_huff_lut;

typedef struct {
    int quality;
    uint8_t qy_zig[64];
    uint8_t qc_zig[64];
    int32_t recip_y[64]; /* (1 << 19) / (8 * q) for 8x-scaled Loeffler/AAN integer FDCT */
    int32_t recip_c[64];
    int16_t y_level[256]; /* studio Y 16..235 -> centered full-range -128..127 */
    int16_t c_level[256]; /* studio C 16..240 -> centered full-range -128..127 */
    n3j_huff_lut h_dc_y, h_ac_y, h_dc_c, h_ac_c;
} n3_jpeg_ctx;

static void n3j_make_huff(n3j_huff_lut *lut, const uint8_t nrcodes[16], const uint8_t *vals)
{
    memset(lut, 0, sizeof *lut);
    uint16_t code = 0;
    int idx = 0;
    for (int len = 1; len <= 16; len++) {
        for (int k = 0; k < nrcodes[len - 1]; k++) {
            uint8_t sym = vals[idx++];
            lut->code[sym] = code++;
            lut->bits[sym] = (uint8_t)len;
        }
        code = (uint16_t)(code << 1);
    }
}

static void n3_jpeg_init(n3_jpeg_ctx *ctx, int quality, int studio_range)
{
    if (quality < 10) quality = 10;
    if (quality > 95) quality = 95;
    ctx->quality = quality;
    const int scale = quality < 50 ? (5000 / quality) : (200 - 2 * quality);

    /* AAN 1D scale factors in Q12 (cos(k*pi/16)*sqrt(2) with a0=1):
     * s0=4096, s1=5681, s2=5352, s3=4816, s4=4096, s5=3218, s6=2217, s7=1130 */
    static const int32_t aan_q12[8] = { 4096, 5681, 5352, 4816, 4096, 3218, 2217, 1130 };

    for (int z = 0; z < 64; z++) {
        int nat = k_n3j_zigzag[z];
        int qy = ((int)k_n3j_base_qy[nat] * scale + 50) / 100;
        int qc = ((int)k_n3j_base_qc[nat] * scale + 50) / 100;
        if (qy < 1) qy = 1;
        if (qy > 255) qy = 255;
        if (qc < 1) qc = 1;
        if (qc > 255) qc = 255;
        ctx->qy_zig[z] = (uint8_t)qy;
        ctx->qc_zig[z] = (uint8_t)qc;

        /* 2D AAN output at (r,c) is scaled by (aan[r]*aan[c]*8)/(4096*4096).
         * So divisor = q * 8 * aan[r] * aan[c] / 16777216. */
        int r = nat >> 3, c = nat & 7;
        uint64_t denom_y = ((uint64_t)qy * (uint64_t)aan_q12[r] * (uint64_t)aan_q12[c] * 8ULL + (1ULL << 23)) >> 24;
        uint64_t denom_c = ((uint64_t)qc * (uint64_t)aan_q12[r] * (uint64_t)aan_q12[c] * 8ULL + (1ULL << 23)) >> 24;
        if (!denom_y) denom_y = 1;
        if (!denom_c) denom_c = 1;
        ctx->recip_y[nat] = (int32_t)(((1ULL << 20) + denom_y / 2) / denom_y);
        ctx->recip_c[nat] = (int32_t)(((1ULL << 20) + denom_c / 2) / denom_c);
    }

    for (int v = 0; v < 256; v++) {
        if (studio_range) {
            int yf = ((v - 16) * 255 + 109) / 219;
            int cf = ((v - 128) * 255 + 112) / 224 + 128;
            if (yf < 0) yf = 0;
            if (yf > 255) yf = 255;
            if (cf < 0) cf = 0;
            if (cf > 255) cf = 255;
            ctx->y_level[v] = (int16_t)(yf - 128);
            ctx->c_level[v] = (int16_t)(cf - 128);
        } else {
            ctx->y_level[v] = (int16_t)(v - 128);
            ctx->c_level[v] = (int16_t)(v - 128);
        }
    }

    n3j_make_huff(&ctx->h_dc_y, k_n3j_dc_y_nrcodes, k_n3j_dc_y_values);
    n3j_make_huff(&ctx->h_ac_y, k_n3j_ac_y_nrcodes, k_n3j_ac_y_values);
    n3j_make_huff(&ctx->h_dc_c, k_n3j_dc_c_nrcodes, k_n3j_dc_c_values);
    n3j_make_huff(&ctx->h_ac_c, k_n3j_ac_c_nrcodes, k_n3j_ac_c_values);
}

/* Fast integer 8x8 AAN 2D FDCT (Arai, Agui, Nakajima 1988, fixed-point Q8 constants:
 * c4 = 181 (0.7071068*256), c6 = 98 (0.3826834*256), c2_m_c6 = 139 (0.5411961*256), c2_p_c6 = 334 (1.3065630*256)) */
static inline void n3j_fdct_8x8(int32_t blk[64])
{
    for (int i = 0; i < 8; i++) {
        int32_t *r = blk + i * 8;
        int32_t t0 = r[0] + r[7], t7 = r[0] - r[7];
        int32_t t1 = r[1] + r[6], t6 = r[1] - r[6];
        int32_t t2 = r[2] + r[5], t5 = r[2] - r[5];
        int32_t t3 = r[3] + r[4], t4 = r[3] - r[4];

        int32_t t10 = t0 + t3, t13 = t0 - t3;
        int32_t t11 = t1 + t2, t12 = t1 - t2;

        r[0] = t10 + t11;
        r[4] = t10 - t11;
        int32_t z1 = ((t12 + t13) * 181 + 128) >> 8;
        r[2] = t13 + z1;
        r[6] = t13 - z1;

        t10 = t4 + t5;
        t11 = t5 + t6;
        t12 = t6 + t7;
        int32_t z5 = ((t10 - t12) * 98 + 128) >> 8;
        int32_t z2 = ((t10 * 139 + 128) >> 8) + z5;
        int32_t z4 = ((t12 * 334 + 128) >> 8) + z5;
        int32_t z3 = (t11 * 181 + 128) >> 8;

        int32_t z11 = t7 + z3, z13 = t7 - z3;
        r[5] = z13 + z2;
        r[3] = z13 - z2;
        r[1] = z11 + z4;
        r[7] = z11 - z4;
    }

    for (int i = 0; i < 8; i++) {
        int32_t *c = blk + i;
        int32_t t0 = c[0] + c[56], t7 = c[0] - c[56];
        int32_t t1 = c[8] + c[48], t6 = c[8] - c[48];
        int32_t t2 = c[16] + c[40], t5 = c[16] - c[40];
        int32_t t3 = c[24] + c[32], t4 = c[24] - c[32];

        int32_t t10 = t0 + t3, t13 = t0 - t3;
        int32_t t11 = t1 + t2, t12 = t1 - t2;

        c[0]  = t10 + t11;
        c[32] = t10 - t11;
        int32_t z1 = ((t12 + t13) * 181 + 128) >> 8;
        c[16] = t13 + z1;
        c[48] = t13 - z1;

        t10 = t4 + t5;
        t11 = t5 + t6;
        t12 = t6 + t7;
        int32_t z5 = ((t10 - t12) * 98 + 128) >> 8;
        int32_t z2 = ((t10 * 139 + 128) >> 8) + z5;
        int32_t z4 = ((t12 * 334 + 128) >> 8) + z5;
        int32_t z3 = (t11 * 181 + 128) >> 8;

        int32_t z11 = t7 + z3, z13 = t7 - z3;
        c[40] = z13 + z2;
        c[24] = z13 - z2;
        c[8]  = z11 + z4;
        c[56] = z11 - z4;
    }
}

typedef struct {
    uint8_t *buf;
    size_t cap, pos;
    uint64_t bit_buf;
    int bit_cnt;
    int overflow;
} n3j_bitwriter;

static inline void n3j_put_byte(n3j_bitwriter *bw, uint8_t b)
{
    if (bw->pos < bw->cap) bw->buf[bw->pos++] = b;
    else bw->overflow = 1;
}

static inline void n3j_put_bytes(n3j_bitwriter *bw, const void *src, size_t n)
{
    if (bw->pos + n <= bw->cap) {
        memcpy(bw->buf + bw->pos, src, n);
        bw->pos += n;
    } else {
        bw->overflow = 1;
    }
}

static inline void n3j_put_u16be(n3j_bitwriter *bw, uint16_t v)
{
    n3j_put_byte(bw, (uint8_t)(v >> 8));
    n3j_put_byte(bw, (uint8_t)(v & 0xFF));
}

static inline void n3j_put_bits(n3j_bitwriter *bw, uint16_t code, int nbits)
{
    bw->bit_buf = (bw->bit_buf << nbits) | (uint64_t)(code & ((1u << nbits) - 1u));
    bw->bit_cnt += nbits;
    while (bw->bit_cnt >= 8) {
        bw->bit_cnt -= 8;
        uint8_t b = (uint8_t)((bw->bit_buf >> bw->bit_cnt) & 0xFFu);
        n3j_put_byte(bw, b);
        if (b == 0xFFu) n3j_put_byte(bw, 0x00u);
    }
}

static inline int n3j_mag_bits(unsigned v)
{
    return v ? (32 - __builtin_clz(v)) : 0;
}

static inline void n3j_encode_block(n3j_bitwriter *bw, int32_t blk[64], const int32_t recip[64],
                                    const n3j_huff_lut *hdc, const n3j_huff_lut *hac, int32_t *prev_dc)
{
    n3j_fdct_8x8(blk);

    int32_t qz[64];
    for (int z = 0; z < 64; z++) {
        int nat = k_n3j_zigzag[z];
        int32_t v = blk[nat];
        int32_t r = recip[nat];
        if (v >= 0) qz[z] = (int32_t)(((int64_t)v * r + (1LL << 19)) >> 20);
        else qz[z] = -(int32_t)(((int64_t)(-v) * r + (1LL << 19)) >> 20);
    }

    int32_t diff = qz[0] - *prev_dc;
    *prev_dc = qz[0];
    if (diff == 0) {
        n3j_put_bits(bw, hdc->code[0], hdc->bits[0]);
    } else {
        unsigned mag = (unsigned)(diff < 0 ? -diff : diff);
        int nb = n3j_mag_bits(mag);
        uint16_t val = (uint16_t)(diff < 0 ? (diff + (1 << nb) - 1) : diff);
        n3j_put_bits(bw, hdc->code[nb], hdc->bits[nb]);
        n3j_put_bits(bw, val, nb);
    }

    int last_nz = 63;
    while (last_nz > 0 && qz[last_nz] == 0) last_nz--;

    int zero_run = 0;
    for (int z = 1; z <= last_nz; z++) {
        int32_t ac = qz[z];
        if (ac == 0) {
            zero_run++;
            continue;
        }
        while (zero_run >= 16) {
            n3j_put_bits(bw, hac->code[0xF0], hac->bits[0xF0]);
            zero_run -= 16;
        }
        unsigned mag = (unsigned)(ac < 0 ? -ac : ac);
        int nb = n3j_mag_bits(mag);
        uint8_t sym = (uint8_t)((zero_run << 4) | nb);
        uint16_t val = (uint16_t)(ac < 0 ? (ac + (1 << nb) - 1) : ac);
        n3j_put_bits(bw, hac->code[sym], hac->bits[sym]);
        n3j_put_bits(bw, val, nb);
        zero_run = 0;
    }
    if (last_nz < 63)
        n3j_put_bits(bw, hac->code[0x00], hac->bits[0x00]); /* EOB */
}

static void n3j_write_dht_one(n3j_bitwriter *bw, uint8_t tc_th, const uint8_t nrcodes[16],
                              const uint8_t *vals, size_t nvals)
{
    n3j_put_u16be(bw, 0xFFC4u);
    n3j_put_u16be(bw, (uint16_t)(2 + 1 + 16 + nvals));
    n3j_put_byte(bw, tc_th);
    n3j_put_bytes(bw, nrcodes, 16);
    n3j_put_bytes(bw, vals, nvals);
}

/* Encode planar YUV420 (width & height multiples of 16) into a JFIF baseline JPEG.
 * Returns JPEG byte length, or 0 on invalid size / buffer overflow. */
static size_t n3_jpeg_encode_yuv420(const n3_jpeg_ctx *ctx,
                                    const uint8_t *y_plane, int y_stride,
                                    const uint8_t *cb_plane, const uint8_t *cr_plane, int c_stride,
                                    int width, int height,
                                    uint8_t *out_buf, size_t out_cap)
{
    if (!ctx || !y_plane || !cb_plane || !cr_plane || !out_buf) return 0;
    if (width <= 0 || height <= 0 || (width & 1) || (height & 1) || out_cap < 1024) return 0;

    n3j_bitwriter bw = { .buf = out_buf, .cap = out_cap, .pos = 0, .bit_buf = 0, .bit_cnt = 0, .overflow = 0 };

    /* SOI + APP0 (JFIF 1.01) */
    static const uint8_t jfif_hdr[20] = {
        0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0x00,
        0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00
    };
    n3j_put_bytes(&bw, jfif_hdr, sizeof jfif_hdr);

    /* DQT (table 0 = Y, table 1 = Cb/Cr) */
    n3j_put_u16be(&bw, 0xFFDBu);
    n3j_put_u16be(&bw, 2 + 65 + 65);
    n3j_put_byte(&bw, 0x00u);
    n3j_put_bytes(&bw, ctx->qy_zig, 64);
    n3j_put_byte(&bw, 0x01u);
    n3j_put_bytes(&bw, ctx->qc_zig, 64);

    /* SOF0 (Baseline DCT, 8-bit, 3 components, Y 2x2 : Cb 1x1 : Cr 1x1) */
    n3j_put_u16be(&bw, 0xFFC0u);
    n3j_put_u16be(&bw, 17);
    n3j_put_byte(&bw, 8);
    n3j_put_u16be(&bw, (uint16_t)height);
    n3j_put_u16be(&bw, (uint16_t)width);
    n3j_put_byte(&bw, 3);
    n3j_put_byte(&bw, 1); n3j_put_byte(&bw, 0x22u); n3j_put_byte(&bw, 0);
    n3j_put_byte(&bw, 2); n3j_put_byte(&bw, 0x11u); n3j_put_byte(&bw, 1);
    n3j_put_byte(&bw, 3); n3j_put_byte(&bw, 0x11u); n3j_put_byte(&bw, 1);

    /* DHT (4 canonical tables) */
    n3j_write_dht_one(&bw, 0x00u, k_n3j_dc_y_nrcodes, k_n3j_dc_y_values, sizeof k_n3j_dc_y_values);
    n3j_write_dht_one(&bw, 0x10u, k_n3j_ac_y_nrcodes, k_n3j_ac_y_values, sizeof k_n3j_ac_y_values);
    n3j_write_dht_one(&bw, 0x01u, k_n3j_dc_c_nrcodes, k_n3j_dc_c_values, sizeof k_n3j_dc_c_values);
    n3j_write_dht_one(&bw, 0x11u, k_n3j_ac_c_nrcodes, k_n3j_ac_c_values, sizeof k_n3j_ac_c_values);

    /* SOS */
    static const uint8_t sos_hdr[14] = {
        0xFF, 0xDA, 0x00, 0x0C, 0x03,
        0x01, 0x00, 0x02, 0x11, 0x03, 0x11,
        0x00, 0x3F, 0x00
    };
    n3j_put_bytes(&bw, sos_hdr, sizeof sos_hdr);

    int32_t dc_y = 0, dc_cb = 0, dc_cr = 0;
    int32_t blk[64];

    const int ch_h = height >> 1, ch_w = width >> 1;
    for (int my = 0; my < height; my += 16) {
        for (int mx = 0; mx < width; mx += 16) {
            const int fast_tile = (my + 16 <= height) && (mx + 16 <= width);
            /* 4 Y blocks in 2x2 MCU order: (0,0), (8,0), (0,8), (8,8) */
            for (int by = 0; by < 16; by += 8) {
                for (int bx = 0; bx < 16; bx += 8) {
                    if (fast_tile) {
                        const uint8_t *ys = y_plane + (my + by) * y_stride + (mx + bx);
                        for (int r = 0; r < 8; r++) {
                            const uint8_t *row = ys + r * y_stride;
                            int32_t *dst = blk + r * 8;
                            for (int c = 0; c < 8; c++) dst[c] = ctx->y_level[row[c]];
                        }
                    } else {
                        for (int r = 0; r < 8; r++) {
                            int ry = my + by + r;
                            if (ry >= height) ry = height - 1;
                            const uint8_t *row = y_plane + ry * y_stride;
                            int32_t *dst = blk + r * 8;
                            for (int c = 0; c < 8; c++) {
                                int cx = mx + bx + c;
                                if (cx >= width) cx = width - 1;
                                dst[c] = ctx->y_level[row[cx]];
                            }
                        }
                    }
                    n3j_encode_block(&bw, blk, ctx->recip_y, &ctx->h_dc_y, &ctx->h_ac_y, &dc_y);
                }
            }
            /* 1 Cb block + 1 Cr block */
            if (fast_tile) {
                const uint8_t *cbs = cb_plane + (my >> 1) * c_stride + (mx >> 1);
                const uint8_t *crs = cr_plane + (my >> 1) * c_stride + (mx >> 1);
                for (int r = 0; r < 8; r++) {
                    const uint8_t *row = cbs + r * c_stride;
                    int32_t *dst = blk + r * 8;
                    for (int c = 0; c < 8; c++) dst[c] = ctx->c_level[row[c]];
                }
                n3j_encode_block(&bw, blk, ctx->recip_c, &ctx->h_dc_c, &ctx->h_ac_c, &dc_cb);

                for (int r = 0; r < 8; r++) {
                    const uint8_t *row = crs + r * c_stride;
                    int32_t *dst = blk + r * 8;
                    for (int c = 0; c < 8; c++) dst[c] = ctx->c_level[row[c]];
                }
                n3j_encode_block(&bw, blk, ctx->recip_c, &ctx->h_dc_c, &ctx->h_ac_c, &dc_cr);
            } else {
                for (int r = 0; r < 8; r++) {
                    int ry = (my >> 1) + r;
                    if (ry >= ch_h) ry = ch_h - 1;
                    const uint8_t *row = cb_plane + ry * c_stride;
                    int32_t *dst = blk + r * 8;
                    for (int c = 0; c < 8; c++) {
                        int cx = (mx >> 1) + c;
                        if (cx >= ch_w) cx = ch_w - 1;
                        dst[c] = ctx->c_level[row[cx]];
                    }
                }
                n3j_encode_block(&bw, blk, ctx->recip_c, &ctx->h_dc_c, &ctx->h_ac_c, &dc_cb);

                for (int r = 0; r < 8; r++) {
                    int ry = (my >> 1) + r;
                    if (ry >= ch_h) ry = ch_h - 1;
                    const uint8_t *row = cr_plane + ry * c_stride;
                    int32_t *dst = blk + r * 8;
                    for (int c = 0; c < 8; c++) {
                        int cx = (mx >> 1) + c;
                        if (cx >= ch_w) cx = ch_w - 1;
                        dst[c] = ctx->c_level[row[cx]];
                    }
                }
                n3j_encode_block(&bw, blk, ctx->recip_c, &ctx->h_dc_c, &ctx->h_ac_c, &dc_cr);
            }
            if (bw.overflow) return 0;
        }
    }

    if (bw.bit_cnt > 0)
        n3j_put_bits(&bw, 0x7Fu, 8 - bw.bit_cnt); /* 1-bit padding per T.81 */

    /* EOI */
    n3j_put_u16be(&bw, 0xFFD9u);
    return bw.overflow ? 0 : bw.pos;
}

#endif /* N3_JPEG_ENC_H */
