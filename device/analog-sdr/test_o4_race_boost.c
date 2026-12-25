/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host unit tests for o4_race_boost_logic.h (v2) */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "o4_race_boost_logic.h"

static void test_conf_parser_and_atomic_pack(void)
{
    o4_boost_conf_t cfg;
    o4_boost_parse_conf(NULL, &cfg);
    assert(cfg.mode == O4_BOOST_OFF);
    assert(cfg.phase_trim_us == O4_DEFAULT_TRIM_US);
    assert(cfg.min_sleep_us == O4_DEFAULT_MIN_SLEEP_US);

    o4_boost_parse_conf("# test\nmode=4\npreset=2\nphase_trim_us=2500\nmin_sleep_us=120\n", &cfg);
    assert(cfg.mode == O4_BOOST_BRECHSTANGE);
    assert(cfg.preset == O4_BOOST_60HZ);
    assert(cfg.phase_trim_us == 2500u);
    assert(cfg.min_sleep_us == 120u);

    uint64_t packed = o4_boost_pack_conf(&cfg);
    o4_boost_conf_t unpacked = o4_boost_unpack_conf(packed);
    assert(unpacked.mode == O4_BOOST_BRECHSTANGE);
    assert(unpacked.preset == O4_BOOST_60HZ);
    assert(unpacked.phase_trim_us == 2500u);
    assert(unpacked.min_sleep_us == 120u);

    /* When mode>=1 and no preset= line, preset tracks mode */
    o4_boost_parse_conf("mode=1\n", &cfg);
    assert(cfg.mode == O4_BOOST_CLEAN && cfg.preset == O4_BOOST_CLEAN);

    /* Zero packed fallback -> safe defaults */
    unpacked = o4_boost_unpack_conf(0ULL);
    assert(unpacked.mode == O4_BOOST_OFF);
    assert(unpacked.phase_trim_us == O4_DEFAULT_TRIM_US);
    assert(unpacked.min_sleep_us == O4_DEFAULT_MIN_SLEEP_US);

    /* Out-of-range clamping */
    o4_boost_parse_conf("mode=99\nphase_trim_us=99999\nmin_sleep_us=1\n", &cfg);
    assert(cfg.mode == O4_BOOST_MAX_MODE);
    assert(cfg.phase_trim_us == 2800u);
    assert(cfg.min_sleep_us == 50u);

    o4_boost_parse_conf("mode=-5\nphase_trim_us=-10\nmin_sleep_us=9999\n", &cfg);
    assert(cfg.mode == O4_BOOST_OFF);
    assert(cfg.phase_trim_us == 0u);
    assert(cfg.min_sleep_us == 1500u);
}

static void test_sleep_and_pacer_trim(void)
{
    o4_boost_conf_t cfg;
    o4_boost_conf_default(&cfg);

    /* OFF = untouched on both VSYNC lock and per-frame pacer */
    assert(o4_boost_trim_sleep_us(3000u, &cfg) == 3000u);
    assert(o4_boost_trim_frame_pacer_us(1500u, &cfg) == 1500u);

    /* CLEAN = 3000 - 2400 = 600 us (6x above +-100 us hardware jitter!) */
    cfg.mode = O4_BOOST_CLEAN;
    assert(o4_boost_trim_sleep_us(3000u, &cfg) == 600u);
    assert(o4_boost_trim_sleep_us(1500u, &cfg) == 100u); /* Floor clamp */
    assert(o4_boost_trim_sleep_us(100u, &cfg) == 100u);  /* Outside VSYNC lock window */
    assert(o4_boost_trim_sleep_us(50000u, &cfg) == 50000u);

    /* CLEAN per-frame pacer: subtracts phase_trim_us (2400), 0 us skip when <= 2400 */
    assert(o4_boost_trim_frame_pacer_us(1800u, &cfg) == 0u);
    assert(o4_boost_trim_frame_pacer_us(2400u, &cfg) == 0u);
    assert(o4_boost_trim_frame_pacer_us(3000u, &cfg) == 600u);

    /* 60HZ / 67HZ / BRECHSTANGE per-frame pacer: ALWAYS 0 us (instant VOP push / front-buffer copy!) */
    cfg.mode = O4_BOOST_60HZ;
    assert(o4_boost_trim_frame_pacer_us(2500u, &cfg) == 0u);
    cfg.mode = O4_BOOST_67HZ;
    assert(o4_boost_trim_frame_pacer_us(3500u, &cfg) == 0u);

    /* BRECHSTANGE VSYNC lock = drops straight to floor (100 us), pacer = 0 us */
    cfg.mode = O4_BOOST_BRECHSTANGE;
    assert(o4_boost_trim_sleep_us(3000u, &cfg) == 100u);
    assert(o4_boost_trim_sleep_us(12000u, &cfg) == 100u);
    assert(o4_boost_trim_frame_pacer_us(4000u, &cfg) == 0u);
}

static void test_timing_selection_and_stock_pll(void)
{
    /* OFF & CLEAN preserve DJI's 50.167 Hz (1956) */
    assert(o4_boost_select_disp_res(O4_DISP_RES_50HZ_RACE, O4_BOOST_OFF) == O4_DISP_RES_50HZ_RACE);
    assert(o4_boost_select_disp_res(O4_DISP_RES_50HZ_RACE, O4_BOOST_CLEAN) == O4_DISP_RES_50HZ_RACE);
    assert(o4_boost_wants_67hz_panel(O4_BOOST_OFF) == 0);
    assert(o4_boost_wants_67hz_panel(O4_BOOST_CLEAN) == 0);
    assert(o4_boost_wants_67hz_panel(O4_BOOST_60HZ) == 0);

    /* 67HZ AND BRECHSTANGE both promote panel scanout to safe stock-PLL 66.88 Hz! */
    assert(o4_boost_wants_67hz_panel(O4_BOOST_67HZ) == 1);
    assert(o4_boost_wants_67hz_panel(O4_BOOST_BRECHSTANGE) == 1);

    /* 60HZ / 67HZ / BRECHSTANGE promote 50.167 Hz -> native 60.00 Hz base (2022) */
    assert(o4_boost_select_disp_res(O4_DISP_RES_50HZ_RACE, O4_BOOST_60HZ) == O4_DISP_RES_60HZ_NATIVE);
    assert(o4_boost_select_disp_res(O4_DISP_RES_50HZ_RACE, O4_BOOST_67HZ) == O4_DISP_RES_60HZ_NATIVE);
    assert(o4_boost_select_disp_res(O4_DISP_RES_50HZ_RACE, O4_BOOST_BRECHSTANGE) == O4_DISP_RES_60HZ_NATIVE);

    /* Already 60 Hz stays unchanged */
    assert(o4_boost_select_disp_res(O4_DISP_RES_60HZ_NATIVE, O4_BOOST_60HZ) == O4_DISP_RES_60HZ_NATIVE);
    assert(o4_boost_select_disp_res(O4_DISP_RES_60HZ_FALLBK, O4_BOOST_60HZ) == O4_DISP_RES_60HZ_FALLBK);

    /* Verify ZERO PLL overclock on both 60 Hz and 67 Hz timings! */
    uint32_t t60[13], t67[13];
    o4_boost_build_60hz_timing(t60);
    o4_boost_build_67hz_timing(t67);
    assert(t60[0] == 148500u);
    assert(t67[0] == 148500u); /* NEVER overclock pixel clock PLL! */

    /* Verify stock BOE EK7930 HBP=88, HSW=2, VFP=4, VSW=2, VBP=10 */
    assert(t67[1] == 1920u);
    assert(t67[4] - t67[3] == 88u);
    assert(t67[3] - t67[2] == 2u);
    assert(t67[6] == 1080u);
    assert(t67[7] - t67[6] == 4u);
    assert(t67[9] - t67[8] == 10u);

    double hz60 = (double)t60[0] * 1000.0 / ((double)t60[4] * (double)t60[9]);
    double hz67 = (double)t67[0] * 1000.0 / ((double)t67[4] * (double)t67[9]);
    assert(fabs(hz60 - 60.0) < 0.0001);
    assert(fabs(hz67 - 66.87695) < 0.001); /* tight 3:2 match to 100.33445 Hz */
}

static void test_nv12_interleaved_copy(void)
{
    /* Test fast-band 1440x1080 (stride 1536), packed 1920x1080, and wide-padding row-by-row (stride 1792) */
    const uint32_t cases[3][3] = {
        { 1440u, 1080u, 1536u },
        { 1920u, 1080u, 1920u },
        { 1440u, 1080u, 1792u },
    };
    for (int c = 0; c < 3; ++c) {
        const uint32_t w = cases[c][0], h = cases[c][1], stride = cases[c][2];
        const uint32_t uv_off = stride * h;
        const size_t total = (size_t)uv_off + (size_t)stride * (h / 2u);

        uint8_t *src = (uint8_t *)calloc(1, total);
        uint8_t *dst = (uint8_t *)calloc(1, total);
        assert(src && dst);

        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                src[y * stride + x] = (uint8_t)((x * 3u + y * 7u + (uint32_t)c) & 0xffu);
            }
        }
        for (uint32_t y = 0; y < h / 2u; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                src[uv_off + y * stride + x] = (uint8_t)((x * 5u + y * 11u + 17u) & 0xffu);
            }
        }

        o4_boost_copy_nv12(dst, stride, uv_off, stride, src, stride, uv_off, stride, w, h);

        for (uint32_t y = 0; y < h; ++y) {
            assert(memcmp(dst + y * stride, src + y * stride, w) == 0);
        }
        for (uint32_t y = 0; y < h / 2u; ++y) {
            assert(memcmp(dst + uv_off + y * stride, src + uv_off + y * stride, w) == 0);
        }

        free(src);
        free(dst);
    }
}

int main(void)
{
    test_conf_parser_and_atomic_pack();
    test_sleep_and_pacer_trim();
    test_timing_selection_and_stock_pll();
    test_nv12_interleaved_copy();
    printf("test_o4_race_boost: ALL PASSED\n");
    return 0;
}
