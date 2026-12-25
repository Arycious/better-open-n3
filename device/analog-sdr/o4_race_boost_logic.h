/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * o4_race_boost_logic.h — Pure, host-testable policy & math for the volatile
 * DJI O4 Race Mode Boost test switch on DJI Goggles N3 (e3t_zv300).
 *
 * Modes:
 *   0 = OFF         : 100 % Stock DJI passthrough (50.17 Hz, 3.0 ms phase)
 *   1 = CLEAN       : Stock 50.17 Hz + tight VSYNC phase (~0.60 ms, 0 judder, 0 tearing)
 *   2 = 60HZ        : Native 60.00 Hz @ stock 148.5 MHz + zero per-frame pacer sleep
 *   3 = 67HZ        : Safe stock-PLL 148.5 MHz 66.88 Hz 3:2-lock (auto-fallback 60 Hz) + zero pacer sleep
 *   4 = BRECHSTANGE : Safe stock-PLL 66.88 Hz (auto-fallback 60 Hz) + zero pacer sleep +
 *                     2:1 scanbeam-interleaved NV12 front-buffer tearline scanout
 */
#ifndef O4_RACE_BOOST_LOGIC_H
#define O4_RACE_BOOST_LOGIC_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

enum {
    O4_BOOST_OFF         = 0,
    O4_BOOST_CLEAN       = 1,
    O4_BOOST_60HZ        = 2,
    O4_BOOST_67HZ        = 3,
    O4_BOOST_BRECHSTANGE = 4,
    O4_BOOST_MAX_MODE    = 4
};

#define O4_DISP_RES_60HZ_NATIVE 2022u /* boe_ek7930_re[native]: 148.500 MHz, 2200x1125 = 60.000000 Hz */
#define O4_DISP_RES_60HZ_FALLBK 1920u /* DUSS_DISP_RES_1920X1080_60_0000HZ generic fallback (0x780) */
#define O4_DISP_RES_50HZ_RACE   1956u /* DUSS_DISP_RES_1920X1080_50_1672HZ active in Stock O4 Race Mode */

#define O4_SLEEP_WINDOW_MIN_US  300u
#define O4_SLEEP_WINDOW_MAX_US  25000u
/* Disassembly of DisplaySink::onVsyncFrameCallback (0x1dc40..0x1e11c) proved DJI has ZERO
 * VSYNC reset below 1000 us (log-only), while live N3 hardware phase jitter is +-100 us.
 * Trimming 2400 us leaves ~600 us (6x hardware jitter margin) and saves an extra -0.55 ms. */
#define O4_DEFAULT_TRIM_US      2400u
#define O4_DEFAULT_MIN_SLEEP_US 100u

typedef struct {
    int      mode;
    int      preset;
    uint32_t phase_trim_us;
    uint32_t min_sleep_us;
} o4_boost_conf_t;

static inline void o4_boost_conf_default(o4_boost_conf_t *cfg)
{
    cfg->mode          = O4_BOOST_OFF;
    cfg->preset        = O4_BOOST_67HZ;
    cfg->phase_trim_us = O4_DEFAULT_TRIM_US;
    cfg->min_sleep_us  = O4_DEFAULT_MIN_SLEEP_US;
}

/* Pack/unpack o4_boost_conf_t into a single lock-free atomic uint64_t for zero-mutex hot paths. */
static inline uint64_t o4_boost_pack_conf(const o4_boost_conf_t *cfg)
{
    if (!cfg) return 0ULL;
    uint64_t m  = (uint64_t)(uint8_t)(cfg->mode < 0 ? 0 : cfg->mode);
    uint64_t tr = (uint64_t)(cfg->phase_trim_us & 0xffffu);
    uint64_t mn = (uint64_t)(cfg->min_sleep_us & 0xffffu);
    uint64_t pr = (uint64_t)(uint8_t)(cfg->preset < 1 ? O4_BOOST_67HZ : cfg->preset);
    return m | (tr << 8) | (mn << 24) | (pr << 40);
}

static inline o4_boost_conf_t o4_boost_unpack_conf(uint64_t packed)
{
    o4_boost_conf_t cfg;
    if (packed == 0ULL) {
        o4_boost_conf_default(&cfg);
        return cfg;
    }
    cfg.mode          = (int)(packed & 0xffULL);
    cfg.phase_trim_us = (uint32_t)((packed >> 8) & 0xffffULL);
    cfg.min_sleep_us  = (uint32_t)((packed >> 24) & 0xffffULL);
    cfg.preset        = (int)((packed >> 40) & 0xffULL);
    if (cfg.mode > O4_BOOST_MAX_MODE) cfg.mode = O4_BOOST_OFF;
    if (cfg.preset < O4_BOOST_CLEAN || cfg.preset > O4_BOOST_MAX_MODE) cfg.preset = O4_BOOST_67HZ;
    return cfg;
}

static inline void o4_boost_parse_conf(const char *text, o4_boost_conf_t *cfg)
{
    o4_boost_conf_default(cfg);
    if (!text) return;
    int has_preset = 0;

    const char *p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        if (*p == '#') {
            while (*p && *p != '\n') ++p;
            continue;
        }
        const char *line_end = p;
        while (*line_end && *line_end != '\n' && *line_end != '\r') ++line_end;

        if (strncmp(p, "mode=", 5) == 0) {
            long v = strtol(p + 5, NULL, 10);
            if (v < O4_BOOST_OFF) v = O4_BOOST_OFF;
            if (v > O4_BOOST_MAX_MODE) v = O4_BOOST_MAX_MODE;
            cfg->mode = (int)v;
        } else if (strncmp(p, "preset=", 7) == 0) {
            long v = strtol(p + 7, NULL, 10);
            if (v < O4_BOOST_CLEAN) v = O4_BOOST_CLEAN;
            if (v > O4_BOOST_MAX_MODE) v = O4_BOOST_MAX_MODE;
            cfg->preset = (int)v;
            has_preset = 1;
        } else if (strncmp(p, "phase_trim_us=", 14) == 0) {
            long v = strtol(p + 14, NULL, 10);
            if (v < 0) v = 0;
            if (v > 2800) v = 2800;
            cfg->phase_trim_us = (uint32_t)v;
        } else if (strncmp(p, "min_sleep_us=", 13) == 0) {
            long v = strtol(p + 13, NULL, 10);
            if (v < 50) v = 50;
            if (v > 1500) v = 1500;
            cfg->min_sleep_us = (uint32_t)v;
        }
        p = line_end;
    }
    if (!has_preset && cfg->mode >= O4_BOOST_CLEAN) {
        cfg->preset = cfg->mode;
    }
}

/* Initial VSYNC phase-lock sleep trim (DisplaySink::displayVsyncCtrl+0x578, 0x1e8f8). */
static inline uint32_t o4_boost_trim_sleep_us(uint32_t raw_us, const o4_boost_conf_t *cfg)
{
    if (!cfg || cfg->mode <= O4_BOOST_OFF) return raw_us;
    if (raw_us < O4_SLEEP_WINDOW_MIN_US || raw_us > O4_SLEEP_WINDOW_MAX_US) return raw_us;
    if (cfg->mode == O4_BOOST_BRECHSTANGE) {
        return raw_us < cfg->min_sleep_us ? raw_us : cfg->min_sleep_us;
    }
    uint32_t floor_us = cfg->min_sleep_us;
    if (raw_us <= cfg->phase_trim_us + floor_us) return floor_us;
    return raw_us - cfg->phase_trim_us;
}

/* Per-frame pacer sleep trim (DisplaySink::displayVsyncCtrl+0x8a8, 0x1ec28):
 * - Mode 0 (OFF): untouched (stock 12.0 ms floor + async offset).
 * - Mode 1 (CLEAN, 50.17 Hz sync): shifts the 12.0 ms floor down by phase_trim_us so early-decoded
 *   frames cannot oversleep past our tightened VSYNC phase; returns 0 us (skip syscall) when <= trim.
 * - Modes 2/3/4 (60 Hz / 67 Hz / Brechstange): returns 0 us immediately so every decoded 100.33 fps
 *   frame hits VOP0's Latest-Frame-Wins slot or live front-buffer without artificial holdback. */
static inline uint32_t o4_boost_trim_frame_pacer_us(uint32_t raw_us, const o4_boost_conf_t *cfg)
{
    if (!cfg || cfg->mode <= O4_BOOST_OFF) return raw_us;
    if (raw_us > 40000u) return raw_us;
    if (cfg->mode >= O4_BOOST_60HZ) return 0u;
    if (raw_us <= cfg->phase_trim_us) return 0u;
    return raw_us - cfg->phase_trim_us;
}

static inline uint32_t o4_boost_select_disp_res(uint32_t orig_res, int mode)
{
    if (mode >= O4_BOOST_60HZ &&
        orig_res != O4_DISP_RES_60HZ_NATIVE &&
        orig_res != O4_DISP_RES_60HZ_FALLBK) {
        return O4_DISP_RES_60HZ_NATIVE;
    }
    return orig_res;
}

static inline int o4_boost_wants_67hz_panel(int mode)
{
    return (mode == O4_BOOST_67HZ || mode == O4_BOOST_BRECHSTANGE) ? 1 : 0;
}

/* Stock 60.000000 Hz BOE EK7930 timing: 148,500 kHz / (2200 * 1125) = 60.000000 Hz. */
static inline void o4_boost_build_60hz_timing(uint32_t timing[13])
{
    static const uint32_t k60[13] = {
        148500u, 1920u, 2110u, 2112u, 2200u, 0u,
        1080u, 1092u, 1094u, 1125u, 0u, 0u, 0u
    };
    memcpy(timing, k60, sizeof(k60));
}

/* Safe stock-PLL 66.87695 Hz (tight 3:2 harmonic match to 100.33445 Hz O4 Race Mode = 66.8896 Hz):
 * Uses STOCK 148,500 kHz pixel clock (ZERO PLL overclock!), VFP=4 (verified in n3_lcd_regs.h),
 * stock HBP=88, HSW=2, VSW=2, 16-px aligned HFP=16 (HTOTAL=2026), and safer VBP=10 (VTOTAL=1096).
 * 148,500,000 / (2026 * 1096) = 66.87695 Hz (14.953 ms/frame). */
static inline void o4_boost_build_67hz_timing(uint32_t timing[13])
{
    static const uint32_t k67[13] = {
        148500u, 1920u, 1936u, 1938u, 2026u, 0u,
        1080u, 1084u, 1086u, 1096u, 0u, 0u, 0u
    };
    memcpy(timing, k67, sizeof(k67));
}

static inline void o4_boost_copy_row(uint8_t * __restrict dst,
                                     const uint8_t * __restrict src,
                                     uint32_t n)
{
#if defined(__aarch64__)
    uint32_t i = 0;
    for (; i + 64u <= n; i += 64u) {
        __builtin_prefetch(src + i + 256u, 0, 0);
        uint8x16_t a = vld1q_u8(src + i);
        uint8x16_t b = vld1q_u8(src + i + 16u);
        uint8x16_t c = vld1q_u8(src + i + 32u);
        uint8x16_t d = vld1q_u8(src + i + 48u);
        vst1q_u8(dst + i, a);
        vst1q_u8(dst + i + 16u, b);
        vst1q_u8(dst + i + 32u, c);
        vst1q_u8(dst + i + 48u, d);
    }
    /* Fast NEON vector tails (1440 = 22*64 + 32 hits the 32-byte vector tail with ZERO memcpy!). */
    if (i + 32u <= n) {
        uint8x16_t a = vld1q_u8(src + i);
        uint8x16_t b = vld1q_u8(src + i + 16u);
        vst1q_u8(dst + i, a);
        vst1q_u8(dst + i + 16u, b);
        i += 32u;
    }
    if (i + 16u <= n) {
        vst1q_u8(dst + i, vld1q_u8(src + i));
        i += 16u;
    }
    if (__builtin_expect(i < n, 0)) {
        memcpy(dst + i, src + i, n - i);
    }
#else
    memcpy(dst, src, n);
#endif
}

/* 64-Scanline Burst-Aligned Band Interleaved NV12 Copy:
 * Copies 64 contiguous Luma rows (32 UV rows) followed immediately by their matching 32 Chroma
 * rows, then drains Cortex-A55 Outer-Shareable Write-Combining buffers (`dmb oshst`).
 * - Reduces LPDDR4 Y<->UV row-buffer switches from 1,080/frame to 17/frame.
 * - When strides match and row padding <= 128 B (e.g. O4 1440x1080 stride 1536 = 24*64 B),
 *   copies each band as one contiguous 64-byte-aligned NEON stream (zero partial WC flushes!).
 * - Keeps Luma and Chroma synchronized within 64 scanlines (< 0.9 ms scanout) with screen
 *   center ready in ~0.6 ms. */
static inline void o4_boost_copy_nv12(
    uint8_t * __restrict dst, uint32_t dst_y_stride, uint32_t dst_uv_off, uint32_t dst_uv_stride,
    const uint8_t * __restrict src, uint32_t src_y_stride, uint32_t src_uv_off, uint32_t src_uv_stride,
    uint32_t w, uint32_t h)
{
    const uint32_t uv_h = h >> 1;
    uint8_t * __restrict duv = dst + dst_uv_off;
    const uint8_t * __restrict suv = src + src_uv_off;
    const int fast_band_y  = (dst_y_stride == src_y_stride && (dst_y_stride - w) <= 128u);
    const int fast_band_uv = (dst_uv_stride == src_uv_stride && (dst_uv_stride - w) <= 128u);

    for (uint32_t by0 = 0; by0 < uv_h; by0 += 32u) {
        const uint32_t buv = (by0 + 32u <= uv_h) ? 32u : (uv_h - by0);
        const uint32_t y0  = by0 << 1;
        const uint32_t by_rows = buv << 1;

        if (fast_band_y) {
            uint32_t bytes = (by_rows - 1u) * dst_y_stride + w;
            o4_boost_copy_row(dst + (size_t)y0 * dst_y_stride,
                              src + (size_t)y0 * src_y_stride, bytes);
        } else {
            for (uint32_t r = 0; r < by_rows; ++r) {
                o4_boost_copy_row(dst + (size_t)(y0 + r) * dst_y_stride,
                                  src + (size_t)(y0 + r) * src_y_stride, w);
            }
        }

        if (fast_band_uv) {
            uint32_t bytes = (buv - 1u) * dst_uv_stride + w;
            o4_boost_copy_row(duv + (size_t)by0 * dst_uv_stride,
                              suv + (size_t)by0 * src_uv_stride, bytes);
        } else {
            for (uint32_t r = 0; r < buv; ++r) {
                o4_boost_copy_row(duv + (size_t)(by0 + r) * dst_uv_stride,
                                  suv + (size_t)(by0 + r) * src_uv_stride, w);
            }
        }
#if defined(__aarch64__)
        __asm__ volatile("dmb oshst" ::: "memory");
#endif
    }

    if (__builtin_expect((h & 1u) != 0u, 0)) {
        uint32_t last_y = h - 1u;
        o4_boost_copy_row(dst + (size_t)last_y * dst_y_stride,
                          src + (size_t)last_y * src_y_stride, w);
    }
}

#endif /* O4_RACE_BOOST_LOGIC_H */
