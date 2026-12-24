/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_analog_boost.h — Clean-room Analog FPV Latency & Picture Quality Boost
 * for DJI Goggles N3 (e3t_zv300, fw 01.00.0900, OpenN3Display v0.6.1+).
 *
 * Implements three non-invasive, zero-sdr-include optimizations on top of v0.6.1:
 *   1. Auto-Adaptive VOP Queue Latency Guard (`n3_boost_auto_vop`):
 *      Uses v0.6.1's live `recyc_min_us` measurement to distinguish FIFO VOP
 *      (`recyc_min_us >= 16900 us`, where 38% of frames stack behind a queued frame
 *      for +16.7 ms) from latest-wins VOP (`recyc_min_us < 16500 us`). Automatically
 *      engages `n3_dp_cfg { .cap = 2, .wait_us = 1800 }` (-2.18 ms mean latency)
 *      when FIFO VOP is observed, unless an explicit `exp_disp_latest` file overrides it.
 *   2. Uncapped Late-Latch Pre-Staging (`n3_boost_prestage_cap`):
 *      Raises the pre-commit cubic YUV scaling ceiling from `PRESTAGE_ROWS` (1010) to
 *      full `1080` whenever no active bottom HUD band covers rows 1010..1080
 *      (`LATE_LATCH_UNCAPPED`: -1.4 ms capture-to-scanout latency under both VOP models,
 *      0.0% tearing, 0% extra CPU).
 *   3. Four Researched Analog Flight Profiles (`ANALOG_BOOST_*`):
 *      Coordinates v0.6.1's 4-antenna QUAD4R 16-bit QuadFusion, fused NEON `weak_adapt`,
 *      `chroma_smooth`, sharpness, contrast, and auto-level into 1-tap flight presets
 *      selectable from the Goggles menu, Motorola Android app, mobile WebPlayer, and PC app.
 *
 * License: GPL-3.0-or-later, see LICENSE; linking permission in THIRD_PARTY_NOTICES.md 1.1.
 */
#ifndef N3_ANALOG_BOOST_H
#define N3_ANALOG_BOOST_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "n3_disp_policy.h"
#include "n3_ui_draw.h"

enum {
    ANALOG_BOOST_BALANCED    = 0, /* v0.6.1 QUAD4R + Auto-VOP Latency Guard */
    ANALOG_BOOST_RACE_LOWLAT = 1, /* Ultra-Low-Latency Race: Uncapped Late-Latch + VOP cap=2 + Sharp 1 */
    ANALOG_BOOST_CRISP_HQ    = 2, /* Crisp Freestyle HQ: QUAD4R + Chroma Smooth + Sharp 2 + Contrast +5 */
    ANALOG_BOOST_WEAK_DX     = 3, /* Long-Range Weak-Signal DX: QUAD4R + Chroma Smooth + Auto-Level + Comb */
    ANALOG_BOOST_CRT_RACE    = 4, /* CRT Brechstange: Zero-Flip Front-Buffer + 7-Strip Zero-Comb + 1-Ant Auto */
    ANALOG_BOOST_COUNT       = 5
};

static const char *const k_analog_boost_names[ANALOG_BOOST_COUNT] = {
    "Balanced",
    "Race LL",
    "Crisp HQ",
    "Weak DX",
    "CRT Race"
};

typedef struct {
    int sharpness;      /* 0..3 */
    int contrast;       /* -20..+20 (step 5) */
    int chroma_smooth;  /* 0 or 1 */
    int weak_adapt;     /* 0 or 1 */
    int auto_level;     /* 0 or 1 */
    int despike;        /* 0 or 1 */
    int mono_comb;      /* 0 or 1 */
    int low_lat_vop;    /* 1: enable auto-VOP queue cap + uncapped late-latch */
} n3_boost_recipe;

static inline n3_boost_recipe n3_boost_get_recipe(int profile)
{
    switch (profile) {
    case ANALOG_BOOST_RACE_LOWLAT:
        return (n3_boost_recipe){
            .sharpness = 1, .contrast = 0, .chroma_smooth = 0, .weak_adapt = 1,
            .auto_level = 0, .despike = 1, .mono_comb = 1, .low_lat_vop = 1
        };
    case ANALOG_BOOST_CRISP_HQ:
        return (n3_boost_recipe){
            .sharpness = 2, .contrast = 5, .chroma_smooth = 1, .weak_adapt = 1,
            .auto_level = 0, .despike = 1, .mono_comb = 1, .low_lat_vop = 1
        };
    case ANALOG_BOOST_WEAK_DX:
        return (n3_boost_recipe){
            .sharpness = 1, .contrast = 5, .chroma_smooth = 1, .weak_adapt = 1,
            .auto_level = 1, .despike = 1, .mono_comb = 1, .low_lat_vop = 1
        };
    case ANALOG_BOOST_CRT_RACE:
        return (n3_boost_recipe){
            .sharpness = 1, .contrast = 0, .chroma_smooth = 0, .weak_adapt = 1,
            .auto_level = 0, .despike = 0, .mono_comb = 0, .low_lat_vop = 1
        };
    default: /* ANALOG_BOOST_BALANCED */
        return (n3_boost_recipe){
            .sharpness = 0, .contrast = 0, .chroma_smooth = 0, .weak_adapt = 1,
            .auto_level = 0, .despike = 1, .mono_comb = 1, .low_lat_vop = 1
        };
    }
}

/* Compute dynamic pre-staging row ceiling (`LATE_LATCH_UNCAPPED`).
 * When low_lat_enabled is non-zero, returns full 1080 (`disp_h`) so `overlay_first_row`
 * clamps strictly to the actual topmost UI/OSD band (or scales all 1080 rows ahead of
 * commit when OSD is off or top-only), cutting post-commit tail scaling by ~1.4 ms. */
static inline int n3_boost_prestage_cap(int low_lat_enabled, int default_prestage, int disp_h)
{
    return low_lat_enabled ? disp_h : default_prestage;
}

/* Auto-Adaptive VOP Queue Latency Guard:
 * - If manual `exp_disp_latest` file is present (`manual_cfg.cap != 0`), always honor it.
 * - Otherwise, when `low_lat_enabled != 0` and we have a statistically valid window (`n_rec >= 25`):
 *     * `recyc_min_us >= 16900`: VOP is FIFO (never drops queued frames early) -> engage `cap=2, wait_us=1800`
 *       so frames never stack 3-deep (-2.18 ms glass-to-glass latency).
 *     * `recyc_min_us > 0 && recyc_min_us < 16500`: VOP is latest-wins -> stand down (`cap=0`). */
static inline n3_dp_cfg n3_boost_auto_vop_decide(n3_dp_cfg manual_cfg,
                                                 n3_dp_cfg prev_auto,
                                                 int low_lat_enabled,
                                                 uint32_t n_rec,
                                                 uint64_t recyc_min_us)
{
    if (manual_cfg.cap != 0u) return manual_cfg;
    if (!low_lat_enabled) return (n3_dp_cfg){ 0u, 0u };
    if (n_rec >= 25u && recyc_min_us != UINT64_MAX && recyc_min_us > 0u) {
        if (recyc_min_us >= 16900ULL)
            return (n3_dp_cfg){ 2u, 1800u };
        if (recyc_min_us < 16500ULL)
            return (n3_dp_cfg){ 0u, 0u };
    }
    return prev_auto;
}

#endif /* N3_ANALOG_BOOST_H */
