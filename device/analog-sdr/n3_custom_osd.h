/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_custom_osd.h — Clean-room Custom OSD engine, 10 FPV/Aviation HUD presets,
 * vector reticles/frames, and bounds-checked N3FN custom font loader for
 * DJI Goggles N3 (1920x1080 native draw, zero AnalG3N / sdr dependencies).
 *
 * License: GPL-3.0-or-later, see LICENSE; linking permission in THIRD_PARTY_NOTICES.md 1.1.
 */
#ifndef N3_CUSTOM_OSD_H
#define N3_CUSTOM_OSD_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "n3_conf.h"
#include "n3_ui_draw.h"

#define OSD_CONF_PATH        "/data/dji/analog/osd.conf"
#define OSD_CUSTOM_FONT_PATH "/data/dji/analog/osd_custom.n3font"

/* OSD Modes cycled via Picture > OSD (or configured from PC / Phone WebApp):
 *   0 = Off
 *   1 = Stock (classic OpenN3Display status corners)
 *   2 = Custom (user layout from osd.conf)
 *   3..12 = 10 Built-in FPV & Aviation HUD Presets */
enum {
    OSD_MODE_OFF = 0,
    OSD_MODE_STOCK = 1,
    OSD_MODE_CUSTOM = 2,
    OSD_MODE_PRESET_FIRST = 3,
    OSD_PRESET_COUNT = 10,
    OSD_MODE_COUNT = OSD_MODE_PRESET_FIRST + OSD_PRESET_COUNT /* 13 total modes (0..12) */
};

enum {
    OSD_BOX_OUTLINE = 0, /* crisp dark text outline, no background box (Betaflight / HDZero style) */
    OSD_BOX_PILL    = 1, /* rounded translucent/dark pill card (DJI O4 / Stock+ style) */
    OSD_BOX_SOLID   = 2, /* sharp tactical HUD box */
    OSD_BOX_BRACKET = 3  /* cyber / military corner-ticked badge */
};

enum {
    OSD_RETICLE_OFF        = 0,
    OSD_RETICLE_DOT        = 1,
    OSD_RETICLE_CROSS      = 2,
    OSD_RETICLE_BRACKETS   = 3,
    OSD_RETICLE_FIGHTER    = 4,
    OSD_RETICLE_CIRCLEDOT  = 5,
    OSD_RETICLE_CINEMA235  = 6,
    OSD_RETICLE_MONOLITH   = 7,
    OSD_RETICLE_DIAMOND    = 8,
    OSD_RETICLE_XWING      = 9,
    OSD_RETICLE_HEXLOCK    = 10,
    OSD_RETICLE_CHEVRON    = 11,
    OSD_RETICLE_CYBERGL    = 12,
    OSD_RETICLE_DELTA      = 13,
    OSD_RETICLE_STEALTHW   = 14,
    OSD_RETICLE_DUALARC    = 15,
    OSD_RETICLE_SCOPE      = 16,
    OSD_RETICLE_ALIENEYE   = 17,
    OSD_RETICLE_TWINBARS   = 18,
    OSD_RETICLE_TRISTAR    = 19,
    OSD_RETICLE_PREDATOR   = 20,
    OSD_RETICLE_QSHARDS    = 21,
    OSD_RETICLE_HORIZON    = 22,
    OSD_RETICLE_OCTAGON    = 23,
    OSD_RETICLE_PULSEWAVE  = 24,
    OSD_RETICLE_STARBURST  = 25,
    OSD_RETICLE_GLITCHMTX  = 26,
    OSD_RETICLE_ZERORING   = 27,
    OSD_RETICLE_NEEDLE     = 28,
    OSD_RETICLE_DASH       = 29,
    OSD_RETICLE_ZACKEN     = 30,
    OSD_RETICLE_SPIKECROSS = 31,
    OSD_RETICLE_TBLADE     = 32,
    OSD_RETICLE_RAZORFANG  = 33,
    OSD_RETICLE_COUNT      = 34
};

enum {
    OSD_FRAME_OFF      = 0,
    OSD_FRAME_COMPASS  = 1,
    OSD_FRAME_LADDER   = 2,
    OSD_FRAME_CYBER    = 3,
    OSD_FRAME_TACTICAL = 4,
    OSD_FRAME_COUNT    = 5
};

enum {
    OSD_EL_CALLSIGN = 0,
    OSD_EL_CRAFT    = 1,
    OSD_EL_CHANNEL  = 2,
    OSD_EL_BARS     = 3,
    OSD_EL_DBM      = 4,
    OSD_EL_BATT     = 5,
    OSD_EL_TIMER    = 6,
    OSD_EL_REC      = 7,
    OSD_EL_ANT      = 8,
    OSD_EL_STREAM   = 9,
    OSD_EL_COUNT    = 10
};

static const char *const k_osd_el_keys[OSD_EL_COUNT] = {
    "callsign", "craft", "channel", "bars", "dbm",
    "batt", "timer", "rec", "ant", "stream"
};

static const char *const k_osd_mode_names[OSD_MODE_COUNT] = {
    "Off",
    "Stock",
    "Custom",
    "Betaflight",
    "HDZero Race",
    "DJI Modern",
    "INAV Wing",
    "Cyber Neon",
    "Fighter HUD",
    "Cinema 2.35",
    "Whoop Arcade",
    "TBS Purist",
    "OpenN3 Pro+"
};

typedef struct {
    uint8_t on;
    uint8_t size; /* UI_SMALL (0), UI_TEXT (1), UI_LARGE (2) */
    short x, y;   /* 640x360 layout coordinates (top-left of element widget) */
} n3_osd_elem;

typedef struct {
    int mode;             /* 0..12 (OSD_MODE_*) */
    int preset;           /* 1..10 base preset index */
    int box_mode;         /* OSD_BOX_* */
    int outline;          /* 1: dark outline on text */
    int use_custom_font;  /* 1: render OSD text with loaded N3FN custom font when available */
    int reticle;          /* OSD_RETICLE_* */
    int hud_frame;        /* OSD_FRAME_* */
    uint32_t fg_color;    /* ARGB 0xFFRRGGBB */
    uint32_t accent_color;
    uint32_t batt_color;  /* 0 = use fg_color; non-zero = dedicated battery color */
    uint32_t warn_color;
    uint32_t bg_color;
    int low_batt_mv;      /* e.g. 7000 mV (7.0 V 2S warning threshold) */
    int batt_view;        /* 0: 7.9V 82%, 1: 7.9V 3.95V/C, 2: 3.95V/C 82%, 3: 7.9V 3.95V/C 82% */
    int weak_dbm;         /* e.g. -68 dBm */
    char callsign[28];
    char craft[28];
    int field_stream;     /* 1: Plug & Play screen stream active (default 1) */
    int field_port;       /* TCP port, default 8080 */
    int field_fps;        /* default stream FPS (5..60, default 30) */
    int field_osd;        /* 1: burn OSD into stream by default */
    int analog_boost;     /* 0..3: ANALOG_BOOST_* latency & quality profile */
    n3_osd_elem el[OSD_EL_COUNT];
} n3_osd_config;

/* ---- N3FN Custom Font Binary Loader ----
 * Header (24 bytes LE):
 *   0..3:  "N3FN"
 *   4..5:  uint16 version = 1
 *   6..7:  uint16 glyph_count = 97 (UI_GLYPHS)
 *   8..11: uint32 word_count (1..131072)
 *   12..17: int16 up[3]
 *   18..23: int16 down[3]
 * Records (3 * 97 * 12 = 3492 bytes):
 *   uint8 w, h, adv; int8 x, y; uint8 rsv[3]; uint32 LE at;
 * Words (word_count * 4 bytes):
 *   uint32 LE bits[word_count] (4-bit coverage nibbles, lowest first) */
#define N3FN_HEADER_BYTES 24u
#define N3FN_REC_BYTES    12u
#define N3FN_DIR_BYTES    (3u * UI_GLYPHS * N3FN_REC_BYTES)
#define N3FN_BASE_BYTES   (N3FN_HEADER_BYTES + N3FN_DIR_BYTES)
#define N3FN_MAX_WORDS    131072u

typedef struct {
    ui_font_pack pack;
    uint32_t *owned_bits;
    int loaded;
} n3_custom_font_store;

static inline uint16_t n3_rd_u16(const uint8_t *p)
{
    return (uint16_t)((unsigned)p[0] | ((unsigned)p[1] << 8));
}

static inline uint32_t n3_rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void n3_custom_font_free(n3_custom_font_store *st)
{
    if (!st) return;
    free(st->owned_bits);
    memset(st, 0, sizeof *st);
}

static int n3_custom_font_parse(n3_custom_font_store *st, const uint8_t *buf, size_t len)
{
    if (!st || !buf || len < N3FN_BASE_BYTES + 4u) return 0;
    if (memcmp(buf, "N3FN", 4) != 0) return 0;
    const uint16_t ver = n3_rd_u16(buf + 4);
    const uint16_t gcnt = n3_rd_u16(buf + 6);
    const uint32_t wcnt = n3_rd_u32(buf + 8);
    if (ver != 1u || gcnt != UI_GLYPHS || wcnt == 0u || wcnt > N3FN_MAX_WORDS) return 0;
    if (len != (size_t)N3FN_BASE_BYTES + (size_t)wcnt * 4u) return 0;

    ui_font_pack pack;
    memset(&pack, 0, sizeof pack);
    for (int s = 0; s < 3; s++) {
        int16_t up = (int16_t)n3_rd_u16(buf + 12 + s * 2);
        int16_t dn = (int16_t)n3_rd_u16(buf + 18 + s * 2);
        if (up <= 0 || up > 120 || dn < 0 || dn > 60) return 0;
        pack.up[s] = up;
        pack.down[s] = dn;
    }

    const uint64_t total_nibbles = (uint64_t)wcnt * 8ULL;
    const uint8_t *rec = buf + N3FN_HEADER_BYTES;
    for (int s = 0; s < 3; s++) {
        for (int g = 0; g < UI_GLYPHS; g++, rec += N3FN_REC_BYTES) {
            ui_glyph gl;
            gl.w = rec[0];
            gl.h = rec[1];
            gl.adv = rec[2];
            gl.x = (int8_t)rec[3];
            gl.y = (int8_t)rec[4];
            gl.at = n3_rd_u32(rec + 8);
            if (gl.w > 160u || gl.h > 160u || gl.adv > 180u) return 0;
            if ((uint64_t)gl.at + (uint64_t)gl.w * (uint64_t)gl.h > total_nibbles) return 0;
            pack.glyphs[s][g] = gl;
        }
    }

    uint32_t *bits = (uint32_t *)malloc((size_t)wcnt * sizeof(uint32_t));
    if (!bits) return 0;
    const uint8_t *wp = buf + N3FN_BASE_BYTES;
    for (uint32_t i = 0; i < wcnt; i++, wp += 4)
        bits[i] = n3_rd_u32(wp);

    free(st->owned_bits);
    st->owned_bits = bits;
    pack.bits = bits;
    pack.word_count = wcnt;
    st->pack = pack;
    st->loaded = 1;
    return 1;
}

static inline int n3_custom_font_load_file(n3_custom_font_store *st, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long sz = ftell(f);
    if (sz < (long)(N3FN_BASE_BYTES + 4u) || sz > (long)(N3FN_BASE_BYTES + N3FN_MAX_WORDS * 4u)) {
        fclose(f);
        return 0;
    }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    int ok = (got == (size_t)sz) && n3_custom_font_parse(st, buf, got);
    free(buf);
    return ok;
}

/* ---- 10 Researched Real-World FPV & Aviation OSD Presets ---- */
static void n3_osd_apply_preset(n3_osd_config *c, int preset_1based)
{
    const char *keep_cs = c->callsign[0] ? c->callsign : NULL;
    const char *keep_cr = c->craft[0] ? c->craft : NULL;
    char cs_buf[28] = "PILOT", cr_buf[28] = "N3 FPV";
    if (keep_cs) snprintf(cs_buf, sizeof cs_buf, "%s", keep_cs);
    if (keep_cr) snprintf(cr_buf, sizeof cr_buf, "%s", keep_cr);

    memset(c, 0, sizeof *c);
    if (preset_1based < 1 || preset_1based > OSD_PRESET_COUNT) preset_1based = 1;
    c->preset = preset_1based;
    c->mode = OSD_MODE_PRESET_FIRST + preset_1based - 1;
    c->use_custom_font = 1;
    c->low_batt_mv = 7000;
    c->batt_view = 1; /* show total + per-cell voltage (e.g. 7.9V 3.95V/C) */
    c->weak_dbm = -68;
    c->bg_color = UI_PANEL;
    c->warn_color = 0xFFFF5252u;
    snprintf(c->callsign, sizeof c->callsign, "%s", cs_buf);
    snprintf(c->craft, sizeof c->craft, "%s", cr_buf);

    switch (preset_1based) {
    case 1: /* 1. Betaflight Classic — crisp white outlined telemetry, no pill boxes */
        c->box_mode = OSD_BOX_OUTLINE; c->outline = 1;
        c->fg_color = 0xFFF4F7FAu; c->accent_color = 0xFFFFCA28u;
        c->reticle = OSD_RETICLE_CROSS; c->hud_frame = OSD_FRAME_OFF;
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_TEXT,  280,  16 };
        c->el[OSD_EL_CRAFT]    = (n3_osd_elem){ 0, UI_SMALL, 280,  36 };
        c->el[OSD_EL_BARS]     = (n3_osd_elem){ 1, UI_TEXT,  516,  16 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_TEXT,  548,  16 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_TEXT,   20,  16 };
        c->el[OSD_EL_STREAM]   = (n3_osd_elem){ 1, UI_SMALL,  20,  38 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_LARGE,  20, 322 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_TEXT,  270, 326 };
        c->el[OSD_EL_TIMER]    = (n3_osd_elem){ 1, UI_TEXT,  532, 326 };
        c->el[OSD_EL_ANT]      = (n3_osd_elem){ 1, UI_SMALL, 554, 306 };
        break;

    case 2: /* 2. HDZero Pro Race — minimalist high-speed race timer & gate reticle */
        c->box_mode = OSD_BOX_OUTLINE; c->outline = 1;
        c->fg_color = 0xFFFFFFFFu; c->accent_color = 0xFF00E5FFu;
        c->reticle = OSD_RETICLE_BRACKETS; c->hud_frame = OSD_FRAME_OFF;
        c->el[OSD_EL_TIMER]    = (n3_osd_elem){ 1, UI_LARGE, 282,  14 };
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_SMALL,  20,  16 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_TEXT,  548,  16 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_TEXT,   20, 326 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_SMALL, 286, 330 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_TEXT,  540, 326 };
        c->el[OSD_EL_STREAM]   = (n3_osd_elem){ 1, UI_SMALL, 540, 306 };
        break;

    case 3: /* 3. DJI O4 Modern — sleek rounded dark pills, ice-blue & white */
        c->box_mode = OSD_BOX_PILL; c->outline = 0;
        c->fg_color = 0xFFEAF2F8u; c->accent_color = 0xFF5AC8FAu; c->bg_color = 0xFF10161Eu;
        c->reticle = OSD_RETICLE_DOT; c->hud_frame = OSD_FRAME_OFF;
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_SMALL,  20,  16 };
        c->el[OSD_EL_STREAM]   = (n3_osd_elem){ 1, UI_SMALL, 456,  16 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_TEXT,  538,  16 };
        c->el[OSD_EL_BARS]     = (n3_osd_elem){ 1, UI_TEXT,   20, 326 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_TEXT,   56, 326 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_SMALL, 148, 326 };
        c->el[OSD_EL_TIMER]    = (n3_osd_elem){ 1, UI_SMALL, 446, 326 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_TEXT,  530, 326 };
        break;

    case 4: /* 4. INAV Long-Range Wing — compass header, pitch ladder, aviation telemetry */
        c->box_mode = OSD_BOX_OUTLINE; c->outline = 1;
        c->fg_color = 0xFFE8F5E9u; c->accent_color = 0xFF69F0AEu;
        c->reticle = OSD_RETICLE_FIGHTER; c->hud_frame = OSD_FRAME_COMPASS;
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_SMALL,  20,  16 };
        c->el[OSD_EL_CRAFT]    = (n3_osd_elem){ 1, UI_SMALL,  20,  34 };
        c->el[OSD_EL_ANT]      = (n3_osd_elem){ 1, UI_SMALL, 548,  16 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_TEXT,   20, 170 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_TEXT,  544, 170 };
        c->el[OSD_EL_BARS]     = (n3_osd_elem){ 1, UI_TEXT,   20, 326 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_TEXT,   58, 326 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_SMALL, 286, 328 };
        c->el[OSD_EL_STREAM]   = (n3_osd_elem){ 1, UI_SMALL, 440, 328 };
        c->el[OSD_EL_TIMER]    = (n3_osd_elem){ 1, UI_TEXT,  532, 326 };
        break;

    case 5: /* 5. Walksnail Cyber Neon — cyan & hot-magenta corner brackets */
        c->box_mode = OSD_BOX_BRACKET; c->outline = 1;
        c->fg_color = 0xFF00F0FFu; c->accent_color = 0xFFFF3E9Du; c->bg_color = 0xFF0C1018u;
        c->reticle = OSD_RETICLE_CIRCLEDOT; c->hud_frame = OSD_FRAME_CYBER;
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_TEXT,   28,  22 };
        c->el[OSD_EL_STREAM]   = (n3_osd_elem){ 1, UI_SMALL, 276,  22 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_TEXT,  534,  22 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_TEXT,   28, 318 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_TEXT,  276, 318 };
        c->el[OSD_EL_TIMER]    = (n3_osd_elem){ 1, UI_SMALL, 448, 320 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_TEXT,  530, 318 };
        break;

    case 6: /* 6. F-16 Fighter HUD — military phosphor green tactical symbology */
        c->box_mode = OSD_BOX_SOLID; c->outline = 1;
        c->fg_color = 0xFF00FF66u; c->accent_color = 0xFF76FF03u; c->bg_color = 0xFF071A0Eu;
        c->reticle = OSD_RETICLE_FIGHTER; c->hud_frame = OSD_FRAME_TACTICAL;
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_SMALL,  26,  20 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_TEXT,  274,  16 };
        c->el[OSD_EL_ANT]      = (n3_osd_elem){ 1, UI_SMALL, 540,  20 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_TEXT,   26, 172 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_TEXT,  534, 172 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_SMALL,  26, 322 };
        c->el[OSD_EL_STREAM]   = (n3_osd_elem){ 1, UI_SMALL, 276, 322 };
        c->el[OSD_EL_TIMER]    = (n3_osd_elem){ 1, UI_TEXT,  528, 320 };
        break;

    case 7: /* 7. Cinema 2.35:1 Clean — anamorphic guides, ultra-unobstructed view */
        c->box_mode = OSD_BOX_OUTLINE; c->outline = 1;
        c->fg_color = 0xFFD0D8E0u; c->accent_color = 0xFFF2C94Cu;
        c->reticle = OSD_RETICLE_CINEMA235; c->hud_frame = OSD_FRAME_OFF;
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_SMALL,  22, 334 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_SMALL, 110, 334 };
        c->el[OSD_EL_STREAM]   = (n3_osd_elem){ 1, UI_SMALL, 286, 334 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_SMALL, 486, 334 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_SMALL, 558, 334 };
        break;

    case 8: /* 8. TinyWhoop Arcade — bold gold & red arcade high-visibility */
        c->box_mode = OSD_BOX_PILL; c->outline = 1;
        c->fg_color = 0xFFFFEA00u; c->accent_color = 0xFFFF6D00u; c->bg_color = 0xFF1A1026u;
        c->reticle = OSD_RETICLE_CIRCLEDOT; c->hud_frame = OSD_FRAME_OFF;
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_LARGE, 266,  14 };
        c->el[OSD_EL_BARS]     = (n3_osd_elem){ 1, UI_TEXT,   20,  16 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_TEXT,   58,  16 };
        c->el[OSD_EL_TIMER]    = (n3_osd_elem){ 1, UI_TEXT,  526,  16 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_TEXT,   20, 324 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_TEXT,  276, 324 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_LARGE, 520, 320 };
        break;

    case 9: /* 9. TBS Crossfire Purist — veteran zero-clutter 3-corner readout */
        c->box_mode = OSD_BOX_OUTLINE; c->outline = 1;
        c->fg_color = 0xFFFFFFFFu; c->accent_color = 0xFFFFAB40u;
        c->reticle = OSD_RETICLE_OFF; c->hud_frame = OSD_FRAME_OFF;
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_TEXT,  548,  16 };
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_TEXT,   20, 326 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_SMALL, 130, 329 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_SMALL, 286, 329 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_TEXT,  548, 326 };
        break;

    case 10: /* 10. OpenN3 Pro+ — signature dark cards + gold accent + full telemetry */
    default:
        c->box_mode = OSD_BOX_PILL; c->outline = 0;
        c->fg_color = UI_FG; c->accent_color = UI_PICK; c->bg_color = UI_PANEL;
        c->reticle = OSD_RETICLE_CROSS; c->hud_frame = OSD_FRAME_OFF;
        c->el[OSD_EL_CALLSIGN] = (n3_osd_elem){ 1, UI_TEXT,   20,  16 };
        c->el[OSD_EL_CRAFT]    = (n3_osd_elem){ 1, UI_SMALL, 132,  18 };
        c->el[OSD_EL_STREAM]   = (n3_osd_elem){ 1, UI_SMALL, 452,  18 };
        c->el[OSD_EL_ANT]      = (n3_osd_elem){ 1, UI_SMALL, 548,  18 };
        c->el[OSD_EL_BARS]     = (n3_osd_elem){ 1, UI_TEXT,   20, 326 };
        c->el[OSD_EL_CHANNEL]  = (n3_osd_elem){ 1, UI_TEXT,   56, 326 };
        c->el[OSD_EL_DBM]      = (n3_osd_elem){ 1, UI_SMALL, 146, 326 };
        c->el[OSD_EL_REC]      = (n3_osd_elem){ 1, UI_TEXT,  234, 326 };
        c->el[OSD_EL_TIMER]    = (n3_osd_elem){ 1, UI_TEXT,  434, 326 };
        c->el[OSD_EL_BATT]     = (n3_osd_elem){ 1, UI_TEXT,  528, 326 };
        break;
    }
}

static void n3_osd_init_default(n3_osd_config *c)
{
    memset(c, 0, sizeof *c);
    n3_osd_apply_preset(c, 1);
    c->mode = OSD_MODE_STOCK; /* stock by default until user enables Custom or a Preset */
    c->field_stream = 1;      /* Plug & Play ON by default */
    c->field_port = 8080;
    c->field_fps = 30;
    c->field_osd = 1;
}

static uint32_t n3_osd_parse_color(const char *v, uint32_t fallback)
{
    char *end = NULL;
    unsigned long raw = strtoul(v, &end, 0);
    if (end == v) return fallback;
    return (uint32_t)(0xFF000000u | (raw & 0x00FFFFFFu));
}

static void n3_osd_clean_str(char *dst, size_t cap, const char *src)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && src[i] != '\r' && src[i] != '\n' && j + 1 < cap; i++) {
        unsigned char ch = (unsigned char)src[i];
        if (ch >= 32 && ch < 127) dst[j++] = (char)ch;
    }
    dst[j] = '\0';
}

/* Parse key=value osd.conf text into c. Preserves clean defaults for missing keys. */
static void n3_osd_parse_conf(n3_osd_config *c, const char *text)
{
    n3_osd_init_default(c);
    if (!text || !*text) return;

    /* First pass: check base preset so per-element overrides build on top of it */
    for (const char *p = text; p && *p; ) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 7 && !strncmp(p, "preset=", 7)) {
            int pr = atoi(p + 7);
            if (pr >= 1 && pr <= OSD_PRESET_COUNT) n3_osd_apply_preset(c, pr);
            break;
        }
        p = nl ? nl + 1 : NULL;
    }

    int saw_mode = 0, saw_osd_key = 0;
    const char *cur = text;
    while (cur && *cur) {
        const char *nl = strchr(cur, '\n');
        size_t len = nl ? (size_t)(nl - cur) : strlen(cur);
        char line[128];
        if (len >= sizeof line) len = sizeof line - 1;
        memcpy(line, cur, len);
        line[len] = '\0';
        if (len && line[len - 1] == '\r') line[len - 1] = '\0';
        cur = nl ? nl + 1 : NULL;

        if (line[0] == '#' || line[0] == '\0') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;

        if (!strcmp(k, "mode")) {
            int m = atoi(v);
            if (m >= 0 && m < OSD_MODE_COUNT) { c->mode = m; saw_mode = 1; }
        } else if (!strcmp(k, "field_stream")) {
            c->field_stream = atoi(v) ? 1 : 0;
        } else if (!strcmp(k, "field_port")) {
            int p = atoi(v);
            if (p >= 1025 && p <= 65535) c->field_port = p;
        } else if (!strcmp(k, "field_fps")) {
            int f = atoi(v);
            if (f >= 5 && f <= 60) c->field_fps = f;
        } else if (!strcmp(k, "field_osd")) {
            c->field_osd = atoi(v) ? 1 : 0;
        } else if (!strcmp(k, "analog_boost")) {
            int ab = atoi(v);
            if (ab >= 0 && ab <= 4) c->analog_boost = ab;
        } else if (!strcmp(k, "osd_v") || !strcmp(k, "preset")) {
            saw_osd_key = 1;
        } else if (!strcmp(k, "box_mode")) {
            int b = atoi(v);
            if (b >= 0 && b <= 3) { c->box_mode = b; saw_osd_key = 1; }
        } else if (!strcmp(k, "outline")) {
            c->outline = atoi(v) ? 1 : 0;
            saw_osd_key = 1;
        } else if (!strcmp(k, "use_custom_font")) {
            c->use_custom_font = atoi(v) ? 1 : 0;
            saw_osd_key = 1;
        } else if (!strcmp(k, "reticle")) {
            int r = atoi(v);
            if (r >= 0 && r < OSD_RETICLE_COUNT) { c->reticle = r; saw_osd_key = 1; }
        } else if (!strcmp(k, "hud_frame")) {
            int f = atoi(v);
            if (f >= 0 && f < OSD_FRAME_COUNT) { c->hud_frame = f; saw_osd_key = 1; }
        } else if (!strcmp(k, "fg_color")) {
            c->fg_color = n3_osd_parse_color(v, c->fg_color);
            saw_osd_key = 1;
        } else if (!strcmp(k, "accent_color")) {
            c->accent_color = n3_osd_parse_color(v, c->accent_color);
            saw_osd_key = 1;
        } else if (!strcmp(k, "batt_color")) {
            c->batt_color = (v[0] && strcmp(v, "0") != 0) ? n3_osd_parse_color(v, 0u) : 0u;
            saw_osd_key = 1;
        } else if (!strcmp(k, "warn_color")) {
            c->warn_color = n3_osd_parse_color(v, c->warn_color);
            saw_osd_key = 1;
        } else if (!strcmp(k, "bg_color")) {
            c->bg_color = n3_osd_parse_color(v, c->bg_color);
            saw_osd_key = 1;
        } else if (!strcmp(k, "low_batt_mv")) {
            int mv = atoi(v);
            if (mv >= 5500 && mv <= 9000) { c->low_batt_mv = mv; saw_osd_key = 1; }
        } else if (!strcmp(k, "batt_view")) {
            int bv = atoi(v);
            if (bv >= 0 && bv <= 3) { c->batt_view = bv; saw_osd_key = 1; }
        } else if (!strcmp(k, "weak_dbm")) {
            int db = atoi(v);
            if (db >= -95 && db <= -30) { c->weak_dbm = db; saw_osd_key = 1; }
        } else if (!strcmp(k, "callsign")) {
            n3_osd_clean_str(c->callsign, sizeof c->callsign, v);
            saw_osd_key = 1;
        } else if (!strcmp(k, "craft")) {
            n3_osd_clean_str(c->craft, sizeof c->craft, v);
            saw_osd_key = 1;
        } else {
            for (int i = 0; i < OSD_EL_COUNT; i++) {
                size_t kl = strlen(k_osd_el_keys[i]);
                if (strncmp(k, k_osd_el_keys[i], kl) != 0 || k[kl] != '_') continue;
                const char *sub = k + kl + 1;
                saw_osd_key = 1;
                if (!strcmp(sub, "on")) c->el[i].on = (uint8_t)(atoi(v) ? 1 : 0);
                else if (!strcmp(sub, "x")) {
                    int x = atoi(v);
                    if (x < 4) x = 4;
                    if (x > 616) x = 616;
                    c->el[i].x = (short)x;
                } else if (!strcmp(sub, "y")) {
                    int y = atoi(v);
                    if (y < 6) y = 6;
                    if (y > 344) y = 344;
                    c->el[i].y = (short)y;
                } else if (!strcmp(sub, "sz")) {
                    int sz = atoi(v);
                    if (sz >= 0 && sz <= 2) c->el[i].size = (uint8_t)sz;
                }
                break;
            }
        }
    }
    if (!saw_mode) c->mode = saw_osd_key ? OSD_MODE_CUSTOM : OSD_MODE_STOCK;
    /* If mode selects one of the 10 presets directly (3..12), load its preset geometry/style
     * while preserving the user's callsign, craft name, stream flags, and alarm thresholds. */
    if (c->mode >= OSD_MODE_PRESET_FIRST && c->mode < OSD_MODE_COUNT) {
        int keep_mv = c->low_batt_mv, keep_bv = c->batt_view, keep_db = c->weak_dbm, keep_font = c->use_custom_font;
        uint32_t keep_bc = c->batt_color;
        int keep_fs = c->field_stream, keep_fp = c->field_port, keep_ff = c->field_fps, keep_fo = c->field_osd;
        int keep_ab = c->analog_boost;
        char keep_cs[28], keep_cr[28];
        memcpy(keep_cs, c->callsign, sizeof keep_cs);
        memcpy(keep_cr, c->craft, sizeof keep_cr);
        int m = c->mode;
        n3_osd_apply_preset(c, m - OSD_MODE_PRESET_FIRST + 1);
        c->mode = m;
        c->low_batt_mv = keep_mv;
        c->batt_view = keep_bv;
        c->weak_dbm = keep_db;
        c->use_custom_font = keep_font;
        c->batt_color = keep_bc;
        c->field_stream = keep_fs;
        c->field_port = keep_fp;
        c->field_fps = keep_ff;
        c->field_osd = keep_fo;
        c->analog_boost = keep_ab;
        if (keep_cs[0]) memcpy(c->callsign, keep_cs, sizeof c->callsign);
        if (keep_cr[0]) memcpy(c->craft, keep_cr, sizeof c->craft);
    }
}

static inline int n3_osd_load_conf_file(n3_osd_config *c, const char *path)
{
    char buf[4097];
    int n = conf_read(path, buf);
    if (n <= 0) {
        n3_osd_init_default(c);
        return 0;
    }
    n3_osd_parse_conf(c, buf);
    return 1;
}

static inline int n3_osd_save_mode_file(const char *path, int mode)
{
    (void)conf_get_int;
    return conf_set_int(path, "mode", mode);
}

/* ---- Pixel-exact OSD drawing helpers (640x360 layout -> 1920x1080 native pixels) ---- */

static void n3_osd_px_rect(ui_list *l, int px, int py, int pw, int ph, uint32_t color)
{
    if (px < 0) { pw += px; px = 0; }
    if (py < 0) { ph += py; py = 0; }
    if (px + pw > (int)CANVAS_W * UI_SCALE) pw = (int)CANVAS_W * UI_SCALE - px;
    if (py + ph > (int)CANVAS_H * UI_SCALE) ph = (int)CANVAS_H * UI_SCALE - py;
    if (pw > 0 && ph > 0) ui_add(l, px, py, pw, ph, color);
}

static void n3_osd_unit_line_h(ui_list *l, int x, int y, int w, int thick_px, uint32_t color)
{
    n3_osd_px_rect(l, x * UI_SCALE, y * UI_SCALE, w * UI_SCALE, thick_px, color);
}

static void n3_osd_unit_line_v(ui_list *l, int x, int y, int h, int thick_px, uint32_t color)
{
    n3_osd_px_rect(l, x * UI_SCALE, y * UI_SCALE, thick_px, h * UI_SCALE, color);
}

static void n3_osd_draw_brackets(ui_list *l, int x, int y, int w, int h, uint32_t color)
{
    const int arm = 5;
    n3_osd_unit_line_h(l, x, y, arm, 2, color);
    n3_osd_unit_line_v(l, x, y, arm, 2, color);
    n3_osd_unit_line_h(l, x + w - arm, y, arm, 2, color);
    n3_osd_unit_line_v(l, x + w, y, arm, 2, color);
    n3_osd_unit_line_h(l, x, y + h, arm, 2, color);
    n3_osd_unit_line_v(l, x, y + h - arm + 1, arm, 2, color);
    n3_osd_unit_line_h(l, x + w - arm, y + h, arm, 2, color);
    n3_osd_unit_line_v(l, x + w, y + h - arm + 1, arm, 2, color);
}

static void n3_osd_draw_reticle(ui_list *l, int kind, uint32_t accent, uint32_t fg)
{
    const int cx = (int)CANVAS_W * UI_SCALE / 2, cy = (int)CANVAS_H * UI_SCALE / 2;
    switch (kind) {
    case OSD_RETICLE_DOT:
        n3_osd_px_rect(l, cx - 4, cy - 4, 8, 8, 0xFF101418u);
        n3_osd_px_rect(l, cx - 3, cy - 3, 6, 6, accent);
        break;
    case OSD_RETICLE_CROSS:
        n3_osd_px_rect(l, cx - 22, cy - 2, 16, 4, 0xFF101418u);
        n3_osd_px_rect(l, cx + 6,  cy - 2, 16, 4, 0xFF101418u);
        n3_osd_px_rect(l, cx - 2,  cy - 22, 4, 16, 0xFF101418u);
        n3_osd_px_rect(l, cx - 2,  cy + 6,  4, 16, 0xFF101418u);
        n3_osd_px_rect(l, cx - 21, cy - 1, 14, 2, accent);
        n3_osd_px_rect(l, cx + 7,  cy - 1, 14, 2, accent);
        n3_osd_px_rect(l, cx - 1,  cy - 21, 2, 14, accent);
        n3_osd_px_rect(l, cx - 1,  cy + 7,  2, 14, accent);
        break;
    case OSD_RETICLE_BRACKETS:
        n3_osd_draw_brackets(l, 292, 162, 56, 36, accent);
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, fg);
        break;
    case OSD_RETICLE_FIGHTER:
        /* Tactical W-boresight + horizon reference wings */
        n3_osd_px_rect(l, cx - 66, cy - 1, 36, 3, accent);
        n3_osd_px_rect(l, cx + 30, cy - 1, 36, 3, accent);
        n3_osd_px_rect(l, cx - 30, cy - 1, 3, 12, accent);
        n3_osd_px_rect(l, cx + 27, cy - 1, 3, 12, accent);
        n3_osd_px_rect(l, cx - 3,  cy - 3, 6, 6, fg);
        break;
    case OSD_RETICLE_CIRCLEDOT:
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, accent);
        n3_osd_px_rect(l, cx - 18, cy - 1, 8, 2, fg);
        n3_osd_px_rect(l, cx + 10, cy - 1, 8, 2, fg);
        n3_osd_px_rect(l, cx - 1, cy - 18, 2, 8, fg);
        n3_osd_px_rect(l, cx - 1, cy + 10, 2, 8, fg);
        break;
    case OSD_RETICLE_CINEMA235:
        /* Subtle 2.35:1 anamorphic crop ticks at y=44 and y=316 */
        n3_osd_unit_line_h(l, 40, 44, 24, 2, accent);
        n3_osd_unit_line_h(l, 576, 44, 24, 2, accent);
        n3_osd_unit_line_h(l, 40, 316, 24, 2, accent);
        n3_osd_unit_line_h(l, 576, 316, 24, 2, accent);
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, fg);
        break;
    case OSD_RETICLE_MONOLITH:
        /* 7. NERV Monolith Lock: brutalist thick corner slabs + razor horizon + floating core */
        n3_osd_px_rect(l, cx - 54, cy - 28, 22, 5, accent);
        n3_osd_px_rect(l, cx - 54, cy - 28, 2, 16, fg);
        n3_osd_px_rect(l, cx + 32, cy - 28, 22, 5, accent);
        n3_osd_px_rect(l, cx + 52, cy - 28, 2, 16, fg);
        n3_osd_px_rect(l, cx - 54, cy + 23, 22, 5, accent);
        n3_osd_px_rect(l, cx - 54, cy + 12, 2, 16, fg);
        n3_osd_px_rect(l, cx + 32, cy + 23, 22, 5, accent);
        n3_osd_px_rect(l, cx + 52, cy + 12, 2, 16, fg);
        n3_osd_px_rect(l, cx - 24, cy - 1, 12, 2, fg);
        n3_osd_px_rect(l, cx + 12, cy - 1, 12, 2, fg);
        n3_osd_px_rect(l, cx - 4, cy - 2, 8, 4, accent);
        break;
    case OSD_RETICLE_DIAMOND:
        /* 8. Cyber Diamond: hollow 45-deg diamond perimeter + pinpoint core */
        for (int i = 0; i <= 20; i += 2) {
            n3_osd_px_rect(l, cx - 20 + i, cy - i, 3, 3, accent);
            n3_osd_px_rect(l, cx + 20 - i, cy - i, 3, 3, accent);
            n3_osd_px_rect(l, cx - 20 + i, cy + i, 3, 3, accent);
            n3_osd_px_rect(l, cx + 20 - i, cy + i, 3, 3, accent);
        }
        n3_osd_px_rect(l, cx - 40, cy - 1, 12, 2, fg);
        n3_osd_px_rect(l, cx + 28, cy - 1, 12, 2, fg);
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, fg);
        break;
    case OSD_RETICLE_XWING:
        /* 9. X-Wing Tactical: open-center 45-deg diagonal blades */
        for (int i = 8; i <= 26; i += 2) {
            n3_osd_px_rect(l, cx - i, cy - i, 3, 3, accent);
            n3_osd_px_rect(l, cx + i - 2, cy - i, 3, 3, accent);
            n3_osd_px_rect(l, cx - i, cy + i - 2, 3, 3, accent);
            n3_osd_px_rect(l, cx + i - 2, cy + i - 2, 3, 3, accent);
        }
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, fg);
        break;
    case OSD_RETICLE_HEXLOCK:
        /* 10. Hex-Lock Telemetry: hexagonal side cheeks + top/bottom range ticks */
        n3_osd_px_rect(l, cx - 36, cy - 12, 3, 24, accent);
        n3_osd_px_rect(l, cx + 33, cy - 12, 3, 24, accent);
        for (int i = 0; i <= 14; i += 2) {
            n3_osd_px_rect(l, cx - 36 + i, cy - 12 - i, 3, 3, accent);
            n3_osd_px_rect(l, cx + 33 - i, cy - 12 - i, 3, 3, accent);
            n3_osd_px_rect(l, cx - 36 + i, cy + 12 + i, 3, 3, accent);
            n3_osd_px_rect(l, cx + 33 - i, cy + 12 + i, 3, 3, accent);
        }
        n3_osd_px_rect(l, cx - 8, cy - 28, 16, 2, fg);
        n3_osd_px_rect(l, cx - 8, cy + 27, 16, 2, fg);
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, fg);
        break;
    case OSD_RETICLE_CHEVRON:
        /* 11. Sniper Chevron: crisp apex ^ + vertical range-drop dots */
        for (int i = 0; i <= 18; i += 2) {
            n3_osd_px_rect(l, cx - i - 1, cy + i, 3, 3, accent);
            n3_osd_px_rect(l, cx + i - 1, cy + i, 3, 3, accent);
        }
        n3_osd_px_rect(l, cx - 2, cy + 18, 4, 4, fg);
        n3_osd_px_rect(l, cx - 2, cy + 32, 4, 4, fg);
        n3_osd_px_rect(l, cx - 10, cy + 33, 6, 2, accent);
        n3_osd_px_rect(l, cx + 4, cy + 33, 6, 2, accent);
        break;
    case OSD_RETICLE_CYBERGL:
        /* 12. Orbital Glitch Cross: asymmetric fractured cyber crosshair */
        n3_osd_px_rect(l, cx - 34, cy - 3, 20, 3, accent);
        n3_osd_px_rect(l, cx + 14, cy + 1, 20, 3, accent);
        n3_osd_px_rect(l, cx - 2, cy - 28, 3, 14, fg);
        n3_osd_px_rect(l, cx + 2, cy + 14, 3, 14, fg);
        n3_osd_px_rect(l, cx - 18, cy + 6, 8, 2, fg);
        n3_osd_px_rect(l, cx + 12, cy - 8, 8, 2, fg);
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, accent);
        break;
    case OSD_RETICLE_DELTA:
        /* 13. NERV Delta: inverted Neon-Genesis triangle lock + floating core */
        n3_osd_px_rect(l, cx - 26, cy - 18, 52, 3, accent);
        for (int i = 0; i <= 24; i += 3) {
            n3_osd_px_rect(l, cx - 26 + i, cy - 16 + (i * 3) / 2, 3, 4, accent);
            n3_osd_px_rect(l, cx + 23 - i, cy - 16 + (i * 3) / 2, 3, 4, accent);
        }
        n3_osd_px_rect(l, cx - 3, cy - 4, 6, 4, fg);
        break;
    case OSD_RETICLE_STEALTHW:
        /* 14. Stealth Wing W: angular F-117 gull-wing reticle */
        n3_osd_px_rect(l, cx - 54, cy - 1, 20, 3, accent);
        n3_osd_px_rect(l, cx + 34, cy - 1, 20, 3, accent);
        for (int i = 0; i <= 14; i += 2) {
            n3_osd_px_rect(l, cx - 34 + i, cy + i, 3, 3, accent);
            n3_osd_px_rect(l, cx + 32 - i, cy + i, 3, 3, accent);
            n3_osd_px_rect(l, cx - 20 + i, cy + 14 - i, 3, 3, fg);
            n3_osd_px_rect(l, cx + 18 - i, cy + 14 - i, 3, 3, fg);
        }
        n3_osd_px_rect(l, cx - 3, cy - 3, 6, 6, accent);
        break;
    case OSD_RETICLE_DUALARC:
        /* 15. Double Concentric Arcs: broken orbital compass rings */
        n3_osd_px_rect(l, cx - 14, cy - 28, 28, 3, accent);
        n3_osd_px_rect(l, cx - 14, cy + 26, 28, 3, accent);
        n3_osd_px_rect(l, cx - 28, cy - 14, 3, 28, accent);
        n3_osd_px_rect(l, cx + 26, cy - 14, 3, 28, accent);
        n3_osd_px_rect(l, cx - 10, cy - 16, 20, 2, fg);
        n3_osd_px_rect(l, cx - 10, cy + 15, 20, 2, fg);
        n3_osd_px_rect(l, cx - 16, cy - 8, 2, 16, fg);
        n3_osd_px_rect(l, cx + 15, cy - 8, 2, 16, fg);
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, accent);
        break;
    case OSD_RETICLE_SCOPE:
        /* 16. Cyber Target Scope: precision rangefinder stadia ticks */
        n3_osd_px_rect(l, cx - 44, cy - 1, 34, 2, fg);
        n3_osd_px_rect(l, cx + 10, cy - 1, 34, 2, fg);
        n3_osd_px_rect(l, cx - 1, cy - 34, 2, 24, fg);
        n3_osd_px_rect(l, cx - 1, cy + 10, 2, 24, fg);
        for (int t = 14; t <= 38; t += 12) {
            n3_osd_px_rect(l, cx - t, cy - 5, 2, 10, accent);
            n3_osd_px_rect(l, cx + t, cy - 5, 2, 10, accent);
        }
        for (int t = 14; t <= 26; t += 12) {
            n3_osd_px_rect(l, cx - 5, cy - t, 10, 2, accent);
            n3_osd_px_rect(l, cx - 5, cy + t, 10, 2, accent);
        }
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, accent);
        break;
    case OSD_RETICLE_ALIENEYE:
        /* 17. Alien Eye: cyber almond aperture + vertical slit pupil */
        for (int i = -24; i <= 24; i += 4) {
            int dy = 16 - (i * i) / 38;
            n3_osd_px_rect(l, cx + i - 1, cy - dy, 4, 3, accent);
            n3_osd_px_rect(l, cx + i - 1, cy + dy - 2, 4, 3, accent);
        }
        n3_osd_px_rect(l, cx - 1, cy - 11, 3, 22, fg);
        n3_osd_px_rect(l, cx - 36, cy - 1, 8, 2, fg);
        n3_osd_px_rect(l, cx + 28, cy - 1, 8, 2, fg);
        break;
    case OSD_RETICLE_TWINBARS:
        /* 18. Twin Vertical Bars: minimalist gate-framing columns */
        n3_osd_px_rect(l, cx - 28, cy - 22, 4, 44, accent);
        n3_osd_px_rect(l, cx + 24, cy - 22, 4, 44, accent);
        n3_osd_px_rect(l, cx - 24, cy - 22, 8, 2, fg);
        n3_osd_px_rect(l, cx - 24, cy + 20, 8, 2, fg);
        n3_osd_px_rect(l, cx + 16, cy - 22, 8, 2, fg);
        n3_osd_px_rect(l, cx + 16, cy + 20, 8, 2, fg);
        n3_osd_px_rect(l, cx - 3, cy - 3, 6, 6, accent);
        break;
    case OSD_RETICLE_TRISTAR:
        /* 19. Tri-Star Y: 3-way 120-deg converging cyber rays */
        n3_osd_px_rect(l, cx - 1, cy - 30, 3, 20, accent);
        for (int i = 8; i <= 24; i += 2) {
            n3_osd_px_rect(l, cx - i, cy + (i * 2) / 3, 3, 3, accent);
            n3_osd_px_rect(l, cx + i - 2, cy + (i * 2) / 3, 3, 3, accent);
        }
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, fg);
        break;
    case OSD_RETICLE_PREDATOR:
        /* 20. Predator Tri-Laser: iconic 3-dot triangular laser lock */
        n3_osd_px_rect(l, cx - 4, cy - 18, 8, 8, accent);
        n3_osd_px_rect(l, cx - 20, cy + 10, 8, 8, accent);
        n3_osd_px_rect(l, cx + 12, cy + 10, 8, 8, accent);
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, fg);
        n3_osd_px_rect(l, cx - 34, cy - 2, 6, 2, fg);
        n3_osd_px_rect(l, cx + 28, cy - 2, 6, 2, fg);
        break;
    case OSD_RETICLE_QSHARDS:
        /* 21. Quantum Corner Shards: inward-pointing diagonal arrowheads */
        for (int i = 0; i < 12; i += 3) {
            n3_osd_px_rect(l, cx - 24 - i, cy - 16 - i, 12 - i, 3, accent);
            n3_osd_px_rect(l, cx + 12 + i * 2, cy - 16 - i, 12 - i, 3, accent);
            n3_osd_px_rect(l, cx - 24 - i, cy + 14 + i, 12 - i, 3, accent);
            n3_osd_px_rect(l, cx + 12 + i * 2, cy + 14 + i, 12 - i, 3, accent);
        }
        n3_osd_px_rect(l, cx - 6, cy - 1, 12, 2, fg);
        break;
    case OSD_RETICLE_HORIZON:
        /* 22. Horizon Artificial Bar: wide FPV wing horizon + pitch ticks */
        n3_osd_px_rect(l, cx - 76, cy - 1, 56, 3, accent);
        n3_osd_px_rect(l, cx + 20, cy - 1, 56, 3, accent);
        n3_osd_px_rect(l, cx - 76, cy - 1, 3, 12, accent);
        n3_osd_px_rect(l, cx + 73, cy - 1, 3, 12, accent);
        n3_osd_px_rect(l, cx - 44, cy - 16, 16, 2, fg);
        n3_osd_px_rect(l, cx + 28, cy - 16, 16, 2, fg);
        n3_osd_px_rect(l, cx - 44, cy + 15, 16, 2, fg);
        n3_osd_px_rect(l, cx + 28, cy + 15, 16, 2, fg);
        n3_osd_px_rect(l, cx - 3, cy - 3, 6, 6, fg);
        break;
    case OSD_RETICLE_OCTAGON:
        /* 23. Cyber Octagon: heavy chamfered 8-sided tactical lock */
        n3_osd_px_rect(l, cx - 14, cy - 28, 28, 4, accent);
        n3_osd_px_rect(l, cx - 14, cy + 24, 28, 4, accent);
        n3_osd_px_rect(l, cx - 28, cy - 14, 4, 28, accent);
        n3_osd_px_rect(l, cx + 24, cy - 14, 4, 28, accent);
        for (int i = 2; i <= 12; i += 3) {
            n3_osd_px_rect(l, cx - 28 + i, cy - 14 - i, 4, 4, fg);
            n3_osd_px_rect(l, cx + 24 - i, cy - 14 - i, 4, 4, fg);
            n3_osd_px_rect(l, cx - 28 + i, cy + 12 + i, 4, 4, fg);
            n3_osd_px_rect(l, cx + 24 - i, cy + 12 + i, 4, 4, fg);
        }
        n3_osd_px_rect(l, cx - 2, cy - 2, 4, 4, accent);
        break;
    case OSD_RETICLE_PULSEWAVE:
        /* 24. Pulse Wave: minimalist ECG / oscilloscope heartbeat across center */
        n3_osd_px_rect(l, cx - 54, cy - 1, 28, 2, fg);
        n3_osd_px_rect(l, cx + 26, cy - 1, 28, 2, fg);
        for (int i = 0; i <= 8; i += 2) {
            n3_osd_px_rect(l, cx - 26 + i, cy - i, 3, 3, accent);
            n3_osd_px_rect(l, cx - 18 + i, cy - 8 + i * 2, 3, 3, accent);
            n3_osd_px_rect(l, cx - 10 + i, cy + 8 - i * 3, 3, 3, accent);
            n3_osd_px_rect(l, cx - 2 + i, cy - 16 + i * 3, 3, 3, accent);
            n3_osd_px_rect(l, cx + 6 + i, cy + 8 - i * 2, 3, 3, accent);
            n3_osd_px_rect(l, cx + 14 + i, cy - 8 + i, 3, 3, accent);
        }
        break;
    case OSD_RETICLE_STARBURST:
        /* 25. Starburst Micro: 8-ray compass burst with open center */
        n3_osd_px_rect(l, cx - 28, cy - 1, 14, 2, accent);
        n3_osd_px_rect(l, cx + 14, cy - 1, 14, 2, accent);
        n3_osd_px_rect(l, cx - 1, cy - 28, 2, 14, accent);
        n3_osd_px_rect(l, cx - 1, cy + 14, 2, 14, accent);
        for (int i = 10; i <= 20; i += 3) {
            n3_osd_px_rect(l, cx - i, cy - i, 3, 3, fg);
            n3_osd_px_rect(l, cx + i - 2, cy - i, 3, 3, fg);
            n3_osd_px_rect(l, cx - i, cy + i - 2, 3, 3, fg);
            n3_osd_px_rect(l, cx + i - 2, cy + i - 2, 3, 3, fg);
        }
        break;
    case OSD_RETICLE_GLITCHMTX:
        /* 26. Glitch Matrix: staggered cyberpunk pixel-cluster brackets */
        n3_osd_px_rect(l, cx - 42, cy - 18, 12, 4, accent);
        n3_osd_px_rect(l, cx - 36, cy - 10, 8, 3, fg);
        n3_osd_px_rect(l, cx - 46, cy + 8, 14, 3, fg);
        n3_osd_px_rect(l, cx - 38, cy + 15, 10, 4, accent);
        n3_osd_px_rect(l, cx + 30, cy - 18, 14, 4, accent);
        n3_osd_px_rect(l, cx + 34, cy - 10, 8, 3, fg);
        n3_osd_px_rect(l, cx + 28, cy + 8, 12, 3, fg);
        n3_osd_px_rect(l, cx + 32, cy + 15, 12, 4, accent);
        n3_osd_px_rect(l, cx - 5, cy - 1, 4, 2, accent);
        n3_osd_px_rect(l, cx + 2, cy + 1, 4, 2, fg);
        break;
    case OSD_RETICLE_ZERORING:
        /* 27. Zero-Void Ring: ultra-minimal hollow micro-ring (100% clear center) */
        n3_osd_px_rect(l, cx - 6, cy - 10, 12, 2, accent);
        n3_osd_px_rect(l, cx - 6, cy + 8, 12, 2, accent);
        n3_osd_px_rect(l, cx - 10, cy - 6, 2, 12, accent);
        n3_osd_px_rect(l, cx + 8, cy - 6, 2, 12, accent);
        n3_osd_px_rect(l, cx - 8, cy - 8, 3, 3, accent);
        n3_osd_px_rect(l, cx + 5, cy - 8, 3, 3, accent);
        n3_osd_px_rect(l, cx - 8, cy + 5, 3, 3, accent);
        n3_osd_px_rect(l, cx + 5, cy + 5, 3, 3, accent);
        break;
    case OSD_RETICLE_NEEDLE:
        /* 28. Needle Cross Pro: crisp diamond focus dot + 4 smooth 3-step tapered optical needles */
        /* Dark contrast halo */
        n3_osd_px_rect(l, cx - 3, cy - 3, 7, 7, 0xFF090C10u);
        n3_osd_px_rect(l, cx - 50, cy - 2, 36, 5, 0xFF090C10u);
        n3_osd_px_rect(l, cx + 15, cy - 2, 36, 5, 0xFF090C10u);
        n3_osd_px_rect(l, cx - 2, cy - 40, 5, 26, 0xFF090C10u);
        n3_osd_px_rect(l, cx - 2, cy + 15, 5, 26, 0xFF090C10u);
        /* 3-step tapered horizontal needles (3px outer -> 2px mid -> 1px needle tip) */
        n3_osd_px_rect(l, cx - 49, cy - 1, 10, 3, accent);
        n3_osd_px_rect(l, cx + 40, cy - 1, 10, 3, accent);
        n3_osd_px_rect(l, cx - 39, cy - 1, 14, 2, fg);
        n3_osd_px_rect(l, cx + 26, cy - 1, 14, 2, fg);
        n3_osd_px_rect(l, cx - 25, cy, 13, 1, fg);
        n3_osd_px_rect(l, cx + 13, cy, 13, 1, fg);
        /* 3-step tapered vertical needles */
        n3_osd_px_rect(l, cx - 1, cy - 39, 3, 8, accent);
        n3_osd_px_rect(l, cx - 1, cy + 32, 3, 8, accent);
        n3_osd_px_rect(l, cx - 1, cy - 31, 2, 10, fg);
        n3_osd_px_rect(l, cx - 1, cy + 22, 2, 10, fg);
        n3_osd_px_rect(l, cx, cy - 21, 1, 9, fg);
        n3_osd_px_rect(l, cx, cy + 13, 1, 9, fg);
        /* Glowing rounded/diamond orange focus pinpoint */
        n3_osd_px_rect(l, cx - 2, cy - 1, 5, 3, accent);
        n3_osd_px_rect(l, cx - 1, cy - 2, 3, 5, accent);
        n3_osd_px_rect(l, cx, cy, 1, 1, fg);
        break;
    case OSD_RETICLE_DASH:
        /* 29. Horizon Dash Pro: sleek tapered flight wings + micro-ticks + glowing focus pinpoint */
        n3_osd_px_rect(l, cx - 4, cy - 4, 9, 9, 0xFF090C10u);
        n3_osd_px_rect(l, cx - 64, cy - 2, 48, 5, 0xFF090C10u);
        n3_osd_px_rect(l, cx + 17, cy - 2, 48, 5, 0xFF090C10u);
        /* Tapered horizon wings: orange outer tip -> crisp white bar -> razor 1px inner needle */
        n3_osd_px_rect(l, cx - 63, cy - 1, 8, 3, accent);
        n3_osd_px_rect(l, cx + 56, cy - 1, 8, 3, accent);
        n3_osd_px_rect(l, cx - 55, cy - 1, 24, 2, fg);
        n3_osd_px_rect(l, cx + 32, cy - 1, 24, 2, fg);
        n3_osd_px_rect(l, cx - 31, cy, 16, 1, fg);
        n3_osd_px_rect(l, cx + 16, cy, 16, 1, fg);
        /* Subtle upward micro-ticks for instant level-roll cues */
        n3_osd_px_rect(l, cx - 42, cy - 4, 1, 3, fg);
        n3_osd_px_rect(l, cx + 42, cy - 4, 1, 3, fg);
        /* Glowing diamond focus dot with crisp white hot-core */
        n3_osd_px_rect(l, cx - 2, cy - 1, 5, 3, accent);
        n3_osd_px_rect(l, cx - 1, cy - 2, 3, 5, accent);
        n3_osd_px_rect(l, cx, cy, 1, 1, fg);
        break;
    case OSD_RETICLE_ZACKEN:
        /* 30. Lightning Zacken: focus dot + sharp horizontal jagged spikes left & right */
        n3_osd_px_rect(l, cx - 4, cy - 4, 8, 8, 0xFF0A0D12u);
        n3_osd_px_rect(l, cx - 3, cy - 3, 6, 6, accent);
        /* Left & right sleek sawtooth spikes (1px precision steps) */
        for (int i = 0; i < 8; i++) {
            n3_osd_px_rect(l, cx - 12 - i, cy - i, 2, 2, fg);
            n3_osd_px_rect(l, cx - 20 - i, cy - 7 + i * 2, 2, 2, accent);
            n3_osd_px_rect(l, cx - 28 - i, cy + 7 - i, 2, 2, fg);
            n3_osd_px_rect(l, cx + 11 + i, cy - i, 2, 2, fg);
            n3_osd_px_rect(l, cx + 19 + i, cy - 7 + i * 2, 2, 2, accent);
            n3_osd_px_rect(l, cx + 27 + i, cy + 7 - i, 2, 2, fg);
        }
        n3_osd_px_rect(l, cx - 52, cy - 1, 16, 2, fg);
        n3_osd_px_rect(l, cx + 36, cy - 1, 16, 2, fg);
        break;
    case OSD_RETICLE_SPIKECROSS:
        /* 31. Spike Cross: focus dot + sharp thin cross with barbed outer Zacken */
        n3_osd_px_rect(l, cx - 4, cy - 4, 8, 8, 0xFF0A0D12u);
        n3_osd_px_rect(l, cx - 3, cy - 3, 6, 6, accent);
        n3_osd_px_rect(l, cx - 42, cy - 1, 30, 2, fg);
        n3_osd_px_rect(l, cx + 12, cy - 1, 30, 2, fg);
        n3_osd_px_rect(l, cx - 1, cy - 28, 2, 17, fg);
        n3_osd_px_rect(l, cx - 1, cy + 11, 2, 17, fg);
        for (int i = 0; i < 8; i++) {
            n3_osd_px_rect(l, cx - 34 - i, cy - i - 1, 2, 2, accent);
            n3_osd_px_rect(l, cx - 34 - i, cy + i, 2, 2, accent);
            n3_osd_px_rect(l, cx + 33 + i, cy - i - 1, 2, 2, accent);
            n3_osd_px_rect(l, cx + 33 + i, cy + i, 2, 2, accent);
        }
        break;
    case OSD_RETICLE_TBLADE:
        /* 32. T-Blade Horizon Pro + 2 upper-outer vertical HUD bars */
        /* Dark contrast halo */
        n3_osd_px_rect(l, cx - 4, cy - 4, 9, 9, 0xFF090C10u);
        n3_osd_px_rect(l, cx - 58, cy - 2, 44, 5, 0xFF090C10u);
        n3_osd_px_rect(l, cx + 15, cy - 2, 44, 5, 0xFF090C10u);
        n3_osd_px_rect(l, cx - 2, cy + 12, 5, 24, 0xFF090C10u);
        /* 2 vertical side bars above & further outside the crosshair */
        n3_osd_px_rect(l, cx - 146, cy - 102, 5, 86, 0xFF090C10u);
        n3_osd_px_rect(l, cx + 142, cy - 102, 5, 86, 0xFF090C10u);
        n3_osd_px_rect(l, cx - 145, cy - 100, 2, 82, fg);
        n3_osd_px_rect(l, cx + 144, cy - 100, 2, 82, fg);
        /* Crisp orange top/bottom accents on the 2 vertical side bars */
        n3_osd_px_rect(l, cx - 145, cy - 101, 3, 12, accent);
        n3_osd_px_rect(l, cx + 143, cy - 101, 3, 12, accent);
        n3_osd_px_rect(l, cx - 145, cy - 26, 3, 8, accent);
        n3_osd_px_rect(l, cx + 143, cy - 26, 3, 8, accent);
        /* Crisp tapered horizon wings */
        n3_osd_px_rect(l, cx - 57, cy - 1, 28, 2, fg);
        n3_osd_px_rect(l, cx + 30, cy - 1, 28, 2, fg);
        n3_osd_px_rect(l, cx - 29, cy, 15, 1, fg);
        n3_osd_px_rect(l, cx + 15, cy, 15, 1, fg);
        /* Sharp orange outer wingtip hooks + inner range notches */
        n3_osd_px_rect(l, cx - 57, cy - 1, 3, 12, accent);
        n3_osd_px_rect(l, cx + 55, cy - 1, 3, 12, accent);
        n3_osd_px_rect(l, cx - 57, cy + 9, 8, 2, accent);
        n3_osd_px_rect(l, cx + 50, cy + 9, 8, 2, accent);
        n3_osd_px_rect(l, cx - 35, cy + 1, 2, 5, accent);
        n3_osd_px_rect(l, cx + 34, cy + 1, 2, 5, accent);
        /* Tapered vertical drop-needle + pitch tick */
        n3_osd_px_rect(l, cx - 1, cy + 13, 2, 11, fg);
        n3_osd_px_rect(l, cx, cy + 24, 1, 11, accent);
        n3_osd_px_rect(l, cx - 5, cy + 22, 11, 1, accent);
        /* Glowing diamond focus dot with crisp white hot-core */
        n3_osd_px_rect(l, cx - 2, cy - 1, 5, 3, accent);
        n3_osd_px_rect(l, cx - 1, cy - 2, 3, 5, accent);
        n3_osd_px_rect(l, cx, cy, 1, 1, fg);
        break;
    case OSD_RETICLE_RAZORFANG:
        /* 33. Razor Fang: focus dot + sharp horizontal arrow-fangs (<-- * -->) */
        n3_osd_px_rect(l, cx - 4, cy - 4, 8, 8, 0xFF0A0D12u);
        n3_osd_px_rect(l, cx - 3, cy - 3, 6, 6, accent);
        for (int i = 0; i < 10; i++) {
            n3_osd_px_rect(l, cx - 12 - i * 2, cy - i, 3, 2, fg);
            n3_osd_px_rect(l, cx - 12 - i * 2, cy + i - 1, 3, 2, fg);
            n3_osd_px_rect(l, cx + 10 + i * 2, cy - i, 3, 2, fg);
            n3_osd_px_rect(l, cx + 10 + i * 2, cy + i - 1, 3, 2, fg);
        }
        n3_osd_px_rect(l, cx - 48, cy - 1, 22, 2, accent);
        n3_osd_px_rect(l, cx + 26, cy - 1, 22, 2, accent);
        break;
    default:
        break;
    }
}

static void n3_osd_draw_hud_frame(ui_list *l, int kind, unsigned mhz, uint32_t accent, uint32_t fg, uint8_t text_flags)
{
    if (kind == OSD_FRAME_COMPASS || kind == OSD_FRAME_TACTICAL) {
        /* Top frequency / heading scale tape */
        n3_osd_unit_line_h(l, 190, 28, 260, 2, accent);
        for (int tx = 200; tx <= 440; tx += 20)
            n3_osd_unit_line_v(l, tx, (tx % 40 == 0) ? 21 : 24, (tx % 40 == 0) ? 7 : 4, 2, fg);
        n3_osd_unit_line_v(l, 320, 29, 5, 3, accent);
        if (mhz && kind == OSD_FRAME_COMPASS) {
            char ftxt[24];
            snprintf(ftxt, sizeof ftxt, "%u MHz", mhz);
            int tw = ui_text_width_ex(UI_SMALL, ftxt, (text_flags & UI_FLAG_CUSTOM_FONT) ? ui_active_custom_font : NULL);
            ui_text_styled(l, 320 - tw / 2, 17, UI_SMALL, ftxt, accent, text_flags);
        }
    }
    if (kind == OSD_FRAME_LADDER || kind == OSD_FRAME_TACTICAL) {
        /* Side pitch ladder reference ticks */
        for (int py = 110; py <= 250; py += 35) {
            if (py == 180) continue;
            n3_osd_unit_line_h(l, 168, py, 16, 2, accent);
            n3_osd_unit_line_h(l, 456, py, 16, 2, accent);
        }
    }
    if (kind == OSD_FRAME_CYBER) {
        n3_osd_draw_brackets(l, 16, 14, 608, 332, accent);
    }
}

static void n3_osd_draw_badge(ui_list *l, const n3_osd_config *cfg, int x, int y, int size,
                              const char *label, const char *val, uint32_t val_color, uint8_t text_flags)
{
    const ui_font_pack *fp = (text_flags & UI_FLAG_CUSTOM_FONT) ? ui_active_custom_font : NULL;
    const int has_lbl = label && label[0];
    const int lw = has_lbl ? ui_text_width_ex(UI_SMALL, label, fp) + 5 : 0;
    const int vw = ui_text_width_ex(size, val, fp);
    const int h = size == UI_LARGE ? 28 : size == UI_TEXT ? 23 : 19;
    const int pad = cfg->box_mode == OSD_BOX_OUTLINE ? 2 : 8;
    int w = pad + lw + vw + pad;
    if (x + w > 632) x = 632 - w;
    if (x < 4) x = 4;
    if (y + h > 356) y = 356 - h;
    if (y < 4) y = 4;

    if (cfg->box_mode == OSD_BOX_PILL) {
        ui_round(l, x, y, w, h, cfg->bg_color);
    } else if (cfg->box_mode == OSD_BOX_SOLID) {
        ui_fill(l, x, y, w, h, cfg->bg_color);
        n3_osd_unit_line_h(l, x, y, w, 2, cfg->accent_color);
    } else if (cfg->box_mode == OSD_BOX_BRACKET) {
        ui_fill(l, x, y, w, h, cfg->bg_color);
        n3_osd_draw_brackets(l, x, y, w - 1, h - 1, cfg->accent_color);
    }

    const int base = y + (size == UI_LARGE ? 22 : size == UI_TEXT ? 17 : 14);
    const uint8_t fl = (uint8_t)(text_flags | (cfg->box_mode == OSD_BOX_OUTLINE || cfg->outline ? UI_FLAG_OUTLINE : 0u));
    if (has_lbl) ui_text_styled(l, x + pad, base, UI_SMALL, label, cfg->accent_color, fl);
    ui_text_styled(l, x + pad + lw, base, size, val, val_color, fl);
}

/* Rebuilds non-overlapping, top-sorted overlay_rect areas in l->area[] covering all
 * ui_items emitted from start_idx..l->count-1 (plus any pre-existing menu panel area). */
static void n3_osd_finalize_areas(ui_list *l, unsigned keep_areas, unsigned start_idx)
{
    if (l->count <= start_idx) return;
    /* Mark which of the 360 canvas rows are touched, with their [min_x, max_x) span. */
    uint16_t row_lo[CANVAS_H], row_hi[CANVAS_H];
    for (unsigned r = 0; r < CANVAS_H; r++) { row_lo[r] = CANVAS_W; row_hi[r] = 0; }

    for (unsigned a = 0; a < keep_areas && a < l->areas; a++) {
        overlay_rect ar = overlay_clamp(l->area[a]);
        for (unsigned r = ar.first; r < ar.end; r++) {
            if (ar.left < row_lo[r]) row_lo[r] = (uint16_t)ar.left;
            if (ar.right > row_hi[r]) row_hi[r] = (uint16_t)ar.right;
        }
    }
    for (unsigned i = start_idx; i < l->count; i++) {
        const ui_item *it = &l->item[i];
        if (it->w <= 0 || it->h <= 0) continue;
        int x0 = it->x / UI_SCALE - 1;
        int y0 = it->y / UI_SCALE - 1;
        int x1 = (it->x + it->w + UI_SCALE - 1) / UI_SCALE + 1;
        int y1 = (it->y + it->h + UI_SCALE - 1) / UI_SCALE + 1;
        /* Even-pair alignment for 4:2:0 UV chroma safety */
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > (int)CANVAS_W) x1 = (int)CANVAS_W;
        if (y1 > (int)CANVAS_H) y1 = (int)CANVAS_H;
        for (int r = y0; r < y1; r++) {
            if ((uint16_t)x0 < row_lo[r]) row_lo[r] = (uint16_t)x0;
            if ((uint16_t)x1 > row_hi[r]) row_hi[r] = (uint16_t)x1;
        }
    }

    /* Group contiguous active rows (bridging tiny <=4-row gaps) into <= UI_AREAS bands */
    overlay_rect bands[UI_AREAS];
    unsigned nb = 0;
    unsigned r = 0;
    while (r < CANVAS_H) {
        while (r < CANVAS_H && row_lo[r] >= row_hi[r]) r++;
        if (r >= CANVAS_H) break;
        unsigned first = r, lo = row_lo[r], hi = row_hi[r], end = r + 1;
        r++;
        for (;;) {
            unsigned gap = 0;
            while (r + gap < CANVAS_H && row_lo[r + gap] >= row_hi[r + gap] && gap < 6u) gap++;
            if (r + gap >= CANVAS_H || row_lo[r + gap] >= row_hi[r + gap]) break;
            for (unsigned k = r; k <= r + gap; k++) {
                if (row_lo[k] < row_hi[k]) {
                    if (row_lo[k] < lo) lo = row_lo[k];
                    if (row_hi[k] > hi) hi = row_hi[k];
                }
            }
            r += gap;
            end = r + 1;
            r++;
        }
        if (nb == UI_AREAS) {
            /* Merge into last band so nothing is ever left outside area[] */
            if (lo < bands[nb - 1].left) bands[nb - 1].left = lo;
            if (hi > bands[nb - 1].right) bands[nb - 1].right = hi;
            bands[nb - 1].end = end;
        } else {
            bands[nb++] = (overlay_rect){ first, end, lo, hi };
        }
    }
    for (unsigned i = 0; i < nb; i++) l->area[i] = bands[i];
    l->areas = nb;
}

/* Auto-detect standard FPV Li-Ion/LiPo cell count (2S, 3S, 4S, 6S) with zero 4S/6S sag overlap. */
static int n3_osd_batt_cells(int mv)
{
    if (mv <= 8800) return 2;
    if (mv <= 13100) return 3;
    if (mv <= 17600) return 4;
    return 6;
}

/* Per-cell millivolts (works identically for 2S, 3S, 4S, 5S, and 6S packs). */
static int n3_osd_batt_cell_mv(int mv)
{
    return mv > 0 ? mv / n3_osd_batt_cells(mv) : 0;
}

/* Threshold per cell (mV/C): supports legacy 2S values (e.g. 7000 -> 3500) or direct per-cell (3500). */
static int n3_osd_low_cell_mv(const n3_osd_config *cfg)
{
    int th = (cfg && cfg->low_batt_mv > 0) ? cfg->low_batt_mv : 7000;
    return th > 4500 ? (th / 2) : th;
}

/* Estimate Li-Ion/LiPo percentage from per-cell voltage (3.20V/C = 0%, 4.15V/C = 100%) for any 2S..6S pack. */
static int n3_osd_batt_pct(int mv)
{
    int cmv = n3_osd_batt_cell_mv(mv);
    if (cmv <= 3200) return 0;
    if (cmv >= 4150) return 100;
    return (cmv - 3200) * 100 / 950;
}

static void n3_osd_draw_wicon(ui_list *l, int px, int py, int wicon_id, uint32_t color)
{
    if (wicon_id < 0 || wicon_id >= N3_WICON_COUNT) return;
    ui_item *it = ui_add(l, px, py, N3_WARN_ICON_W, N3_WARN_ICON_H, color);
    it->text = 3;
    it->s[0] = (char)wicon_id;
}

static void n3_osd_draw_hicon(ui_list *l, int px, int py, int hicon_id, uint32_t color)
{
    if (hicon_id < 0 || hicon_id >= N3_HICON_COUNT) return;
    ui_item *it = ui_add(l, px, py, N3_HUD_ICON_W, N3_HUD_ICON_H, color);
    it->text = 4;
    it->s[0] = (char)hicon_id;
}

/* Draws a 42x42 Style 3 Bold inline HUD icon (with subtle 2px dark shadow) + value text. */
static void n3_osd_draw_icon_badge(ui_list *l, const n3_osd_config *cfg, int x, int y, int size,
                                   int pri_id, uint32_t pri_col, int hi_id, uint32_t hi_col,
                                   const char *val, uint32_t val_color, uint8_t text_flags)
{
    const ui_font_pack *fp = (text_flags & UI_FLAG_CUSTOM_FONT) ? ui_active_custom_font : NULL;
    const int icon_u = (N3_HUD_ICON_W + UI_SCALE - 1) / UI_SCALE; /* 14 units */
    const int gap = 4;
    const int vw = ui_text_width_ex(size, val, fp);
    const int h = size == UI_LARGE ? 28 : size == UI_TEXT ? 23 : 19;
    const int pad = cfg->box_mode == OSD_BOX_OUTLINE ? 2 : 8;
    const int w = pad + icon_u + gap + vw + pad;
    if (x + w > 632) x = 632 - w;
    if (x < 4) x = 4;
    if (y + h > 356) y = 356 - h;
    if (y < 4) y = 4;

    if (cfg->box_mode == OSD_BOX_PILL) {
        ui_round(l, x, y, w, h, cfg->bg_color);
    } else if (cfg->box_mode == OSD_BOX_SOLID) {
        ui_fill(l, x, y, w, h, cfg->bg_color);
        n3_osd_unit_line_h(l, x, y, w, 2, cfg->accent_color);
    } else if (cfg->box_mode == OSD_BOX_BRACKET) {
        ui_fill(l, x, y, w, h, cfg->bg_color);
        n3_osd_draw_brackets(l, x, y, w - 1, h - 1, cfg->accent_color);
    }

    const int ipx = (x + pad) * UI_SCALE;
    const int ipy = y * UI_SCALE + (h * UI_SCALE - N3_HUD_ICON_H) / 2;
    /* Crisp dark drop shadow behind icon for bright-sky visibility */
    if (pri_id >= 0) n3_osd_draw_hicon(l, ipx + 2, ipy + 2, pri_id, 0xFF0A0D10u);
    if (hi_id >= 0)  n3_osd_draw_hicon(l, ipx + 2, ipy + 2, hi_id,  0xFF0A0D10u);
    if (pri_id >= 0) n3_osd_draw_hicon(l, ipx, ipy, pri_id, pri_col);
    if (hi_id >= 0)  n3_osd_draw_hicon(l, ipx, ipy, hi_id,  hi_col);

    const int base = y + (size == UI_LARGE ? 22 : size == UI_TEXT ? 17 : 14);
    const uint8_t fl = (uint8_t)(text_flags | (cfg->box_mode == OSD_BOX_OUTLINE || cfg->outline ? UI_FLAG_OUTLINE : 0u));
    ui_text_styled(l, x + pad + icon_u + gap, base, size, val, val_color, fl);
}

static void n3_osd_draw_warn_banner(ui_list *l, const ui_view *v, const n3_osd_config *cfg, uint8_t font_flag)
{
    (void)font_flag;
    if (v->menu->page != MP_CLOSED || v->searching || v->hud->card || v->batt_mv <= 0) return;
    const int cell_mv = n3_osd_batt_cell_mv(v->batt_mv);
    const int low_cmv = n3_osd_low_cell_mv(cfg);
    const int is_land = cell_mv <= 3300;
    const int is_low  = !is_land && cell_mv <= low_cmv;
    if (!is_land && !is_low) return;

    /* Clean blinking icon-only alert (faster urgent blink for Skull / Land Now) */
    const unsigned on_phase = is_land ? ((v->anim_ms % 440u) < 270u) : ((v->anim_ms % 850u) < 520u);
    if (!on_phase) return;

    const uint32_t pri_col = is_land ? 0xFFFF3838u : 0xFFFF802Au;
    const uint32_t hi_col  = is_land ? 0xFFFFFFFFu : 0xFFFFE66Du;

    const int ipx = ((int)CANVAS_W * UI_SCALE - N3_WARN_ICON_W) / 2;
    int ipy = 708; /* slightly higher above BRIGHT, well below center reticle */
    if (cfg->el[OSD_EL_CALLSIGN].on && cfg->el[OSD_EL_CALLSIGN].y >= 250) {
        ipy = cfg->el[OSD_EL_CALLSIGN].y * UI_SCALE - N3_WARN_ICON_H - 60;
        if (ipy < 590) ipy = 590;
    }

    n3_osd_draw_wicon(l, ipx, ipy, is_land ? N3_WICON_SKULL_PRI : N3_WICON_BOLT_PRI, pri_col);
    n3_osd_draw_wicon(l, ipx, ipy, is_land ? N3_WICON_SKULL_HI  : N3_WICON_BOLT_HI,  hi_col);
}

static void n3_osd_fmt_sd_min(char *out, size_t cap, int free_min, int short_form)
{
    if (free_min <= 0) {
        snprintf(out, cap, short_form ? "FULL" : "SD FULL");
    } else if (free_min >= 60) {
        snprintf(out, cap, short_form ? "%dH%02dM" : "SD %dH%02dM", free_min / 60, free_min % 60);
    } else {
        snprintf(out, cap, short_form ? "%dM" : "SD %d MIN", free_min);
    }
}

static void n3_custom_osd_draw(ui_list *l, const ui_view *v, const void *cfg_ptr)
{
    n3_osd_config local_cfg;
    const n3_osd_config *cfg = (const n3_osd_config *)cfg_ptr;
    if (!cfg) {
        n3_osd_apply_preset(&local_cfg, v->osd_mode >= OSD_MODE_PRESET_FIRST ? (v->osd_mode - OSD_MODE_PRESET_FIRST + 1) : 1);
        cfg = &local_cfg;
    } else if (v->osd_mode >= OSD_MODE_PRESET_FIRST && v->osd_mode < OSD_MODE_COUNT &&
               cfg->mode != v->osd_mode) {
        local_cfg = *cfg;
        n3_osd_apply_preset(&local_cfg, v->osd_mode - OSD_MODE_PRESET_FIRST + 1);
        local_cfg.mode = v->osd_mode;
        cfg = &local_cfg;
    }

    const unsigned keep_areas = l->areas;
    const unsigned start_idx = l->count;
    const uint8_t font_flag = (cfg->use_custom_font && ui_active_custom_font) ? UI_FLAG_CUSTOM_FONT : 0u;
    const uint8_t base_flags = (uint8_t)(font_flag | (cfg->outline || cfg->box_mode == OSD_BOX_OUTLINE ? UI_FLAG_OUTLINE : 0u));

    /* Only draw center reticle & HUD frame when the in-flight menu is closed so menu text stays unobstructed */
    if (v->menu->page == MP_CLOSED && !v->searching && !v->hud->card) {
        if (cfg->hud_frame > OSD_FRAME_OFF)
            n3_osd_draw_hud_frame(l, cfg->hud_frame, v->mhz, cfg->accent_color, cfg->fg_color, base_flags);
        if (cfg->reticle > OSD_RETICLE_OFF)
            n3_osd_draw_reticle(l, cfg->reticle, cfg->accent_color, cfg->fg_color);
    }

    char buf[48];
    /* 1. Callsign */
    if (cfg->el[OSD_EL_CALLSIGN].on && cfg->callsign[0]) {
        n3_osd_draw_badge(l, cfg, cfg->el[OSD_EL_CALLSIGN].x, cfg->el[OSD_EL_CALLSIGN].y,
                          cfg->el[OSD_EL_CALLSIGN].size, NULL, cfg->callsign, cfg->fg_color, font_flag);
    }
    /* 2. Craft / Custom Text */
    if (cfg->el[OSD_EL_CRAFT].on && cfg->craft[0]) {
        n3_osd_draw_badge(l, cfg, cfg->el[OSD_EL_CRAFT].x, cfg->el[OSD_EL_CRAFT].y,
                          cfg->el[OSD_EL_CRAFT].size, NULL, cfg->craft, cfg->accent_color, font_flag);
    }
    /* 3. Signal Bars */
    if (cfg->el[OSD_EL_BARS].on) {
        int bx = cfg->el[OSD_EL_BARS].x, by = cfg->el[OSD_EL_BARS].y;
        if (cfg->box_mode == OSD_BOX_PILL || cfg->box_mode == OSD_BOX_SOLID)
            ui_round(l, bx, by, 30, 22, cfg->bg_color);
        for (int i = 0; i < 4; i++) {
            uint32_t bc = i >= v->hud->bars ? 0xFF3A444Fu : (v->hud->bars <= 1 ? cfg->warn_color : cfg->accent_color);
            ui_fill(l, bx + 5 + i * 5, by + 17 - 3 * i - 3, 4, 4 + 3 * i, bc);
        }
    }
    /* 4. Channel + MHz (Style 3 RF Antenna icon instead of "CH") */
    if (cfg->el[OSD_EL_CHANNEL].on && v->channel && v->channel[0]) {
        if (v->mhz) snprintf(buf, sizeof buf, "%s %u", v->channel, v->mhz);
        else snprintf(buf, sizeof buf, "%s", v->channel);
        n3_osd_draw_icon_badge(l, cfg, cfg->el[OSD_EL_CHANNEL].x, cfg->el[OSD_EL_CHANNEL].y,
                               cfg->el[OSD_EL_CHANNEL].size,
                               N3_HICON_ANT_PRI, cfg->accent_color, N3_HICON_ANT_HI, cfg->fg_color,
                               buf, cfg->fg_color, font_flag);
    }
    /* 5. RSSI dBm */
    if (cfg->el[OSD_EL_DBM].on) {
        snprintf(buf, sizeof buf, "%d dBm", v->db);
        uint32_t dc = v->db <= cfg->weak_dbm ? cfg->warn_color : cfg->fg_color;
        n3_osd_draw_badge(l, cfg, cfg->el[OSD_EL_DBM].x, cfg->el[OSD_EL_DBM].y,
                          cfg->el[OSD_EL_DBM].size, NULL, buf, dc, font_flag);
    }
    /* 6. Goggles Battery Voltage (Style 3 Battery icon instead of "BAT") */
    if (cfg->el[OSD_EL_BATT].on && v->batt_mv > 0) {
        int pct = v->batt_pct >= 0 ? v->batt_pct : n3_osd_batt_pct(v->batt_mv);
        int cells = n3_osd_batt_cells(v->batt_mv);
        int cell_cv = (v->batt_mv / cells + 5) / 10; /* centivolts per cell, e.g. 395 -> 3.95V */
        if (cfg->batt_view == 1) {
            snprintf(buf, sizeof buf, "%d.%dV %d.%02dV/C",
                     v->batt_mv / 1000, (v->batt_mv / 100) % 10, cell_cv / 100, cell_cv % 100);
        } else if (cfg->batt_view == 2) {
            snprintf(buf, sizeof buf, "%d.%02dV/C %d%%", cell_cv / 100, cell_cv % 100, pct);
        } else if (cfg->batt_view == 3) {
            snprintf(buf, sizeof buf, "%d.%dV %d.%02d/C %d%%",
                     v->batt_mv / 1000, (v->batt_mv / 100) % 10, cell_cv / 100, cell_cv % 100, pct);
        } else {
            snprintf(buf, sizeof buf, "%d.%dV %d%%", v->batt_mv / 1000, (v->batt_mv / 100) % 10, pct);
        }
        uint32_t ok_col = cfg->batt_color ? cfg->batt_color : cfg->fg_color;
        uint32_t vc = n3_osd_batt_cell_mv(v->batt_mv) <= n3_osd_low_cell_mv(cfg) ? cfg->warn_color : ok_col;
        n3_osd_draw_icon_badge(l, cfg, cfg->el[OSD_EL_BATT].x, cfg->el[OSD_EL_BATT].y,
                               cfg->el[OSD_EL_BATT].size,
                               N3_HICON_BATT_PRI, vc, N3_HICON_BATT_HI, cfg->fg_color,
                               buf, vc, font_flag);
    }
    /* 7. Flight / Session Timer (Style 3 Stopwatch icon instead of "FLY") */
    if (cfg->el[OSD_EL_TIMER].on) {
        char tm[16];
        int fs = v->flight_s >= 0 ? v->flight_s : 0;
        snprintf(tm, sizeof tm, "%02d:%02d", fs / 60, fs % 60);
        n3_osd_draw_icon_badge(l, cfg, cfg->el[OSD_EL_TIMER].x, cfg->el[OSD_EL_TIMER].y,
                               cfg->el[OSD_EL_TIMER].size,
                               N3_HICON_TIMER_PRI, cfg->accent_color, N3_HICON_TIMER_HI, cfg->fg_color,
                               tm, cfg->fg_color, font_flag);
    }
    /* 8. DVR Recording Indicator & Goggles SD Remaining Recording Time (SD card stacked cleanly below REC) */
    int sd_stacked_below = 0;
    if (v->rec_s >= 0) {
        char tm[16];
        snprintf(tm, sizeof tm, "%02d:%02d", v->rec_s / 60, v->rec_s % 60);
        int rx = cfg->el[OSD_EL_REC].on ? cfg->el[OSD_EL_REC].x : 276;
        int ry = cfg->el[OSD_EL_REC].on ? cfg->el[OSD_EL_REC].y : 326;
        n3_osd_draw_icon_badge(l, cfg, rx, ry, cfg->el[OSD_EL_REC].size,
                               N3_HICON_REC_PRI, cfg->warn_color, -1, 0u,
                               tm, cfg->warn_color, font_flag);
        if (v->sd_free_min_p1 > 0 && ry < 260) {
            int fmin = v->sd_free_min_p1 - 1;
            n3_osd_fmt_sd_min(buf, sizeof buf, fmin, 1);
            uint32_t sc = fmin <= 5 ? cfg->warn_color : cfg->fg_color;
            n3_osd_draw_icon_badge(l, cfg, rx, ry + 24, UI_SMALL,
                                   N3_HICON_SD_PRI, cfg->accent_color, N3_HICON_SD_HI, cfg->fg_color,
                                   buf, sc, font_flag);
            sd_stacked_below = 1;
        }
    } else if (cfg->el[OSD_EL_REC].on && v->sd_free_min_p1 > 0) {
        int fmin = v->sd_free_min_p1 - 1;
        n3_osd_fmt_sd_min(buf, sizeof buf, fmin, 1);
        uint32_t sc = fmin <= 5 ? cfg->warn_color : cfg->fg_color;
        n3_osd_draw_icon_badge(l, cfg, cfg->el[OSD_EL_REC].x, cfg->el[OSD_EL_REC].y,
                               cfg->el[OSD_EL_REC].size,
                               N3_HICON_SD_PRI, cfg->accent_color, N3_HICON_SD_HI, cfg->fg_color,
                               buf, sc, font_flag);
    }
    /* 9. Antenna Diversity Mode (Style 3 RF Antenna icon instead of "ANT") */
    if (cfg->el[OSD_EL_ANT].on && v->value[SET_ANTENNA]) {
        n3_osd_draw_icon_badge(l, cfg, cfg->el[OSD_EL_ANT].x, cfg->el[OSD_EL_ANT].y,
                               cfg->el[OSD_EL_ANT].size,
                               N3_HICON_ANT_PRI, cfg->accent_color, N3_HICON_ANT_HI, cfg->fg_color,
                               v->value[SET_ANTENNA], cfg->accent_color, font_flag);
    }
    /* 10. Field Phone Live-Stream Badge (Style 3 Radar icon + progressive blink <= 30 MB) */
    if (cfg->el[OSD_EL_STREAM].on && v->phone_stream_on) {
        int show_stream = 1;
        uint32_t scol = (v->phone_clients > 0 || v->stream_kbps > 0) ? 0xFF4CC38Au : cfg->accent_color;
        if (v->stream_kbps > 0) {
            int mb10 = (v->stream_kbps + 50) / 100;
            snprintf(buf, sizeof buf, "%d.%d MB", mb10 / 10, mb10 % 10);
            if (v->stream_kbps <= 30000) {
                /* Progressive blink: starts slow at 30 MB (1400 ms) and accelerates down to 220 ms <= 2 MB */
                int clamped = v->stream_kbps < 2000 ? 2000 : v->stream_kbps;
                unsigned period_ms = 220u + (unsigned)(((clamped - 2000) * 1180) / 28000);
                unsigned on_ms = (period_ms * 62u) / 100u;
                show_stream = (v->anim_ms % period_ms) < on_ms;
                scol = v->stream_kbps <= 15000 ? 0xFFFF3838u : 0xFFFF802Au;
            }
        } else if (v->phone_clients > 0) {
            snprintf(buf, sizeof buf, "(%d)", v->phone_clients);
        } else {
            snprintf(buf, sizeof buf, ":8080");
        }
        if (show_stream) {
            int sy = cfg->el[OSD_EL_STREAM].y;
            if (sd_stacked_below && cfg->el[OSD_EL_REC].on &&
                abs(cfg->el[OSD_EL_STREAM].x - cfg->el[OSD_EL_REC].x) < 60 &&
                sy >= cfg->el[OSD_EL_REC].y + 14 && sy <= cfg->el[OSD_EL_REC].y + 42) {
                sy = cfg->el[OSD_EL_REC].y + 46;
            }
            n3_osd_draw_icon_badge(l, cfg, cfg->el[OSD_EL_STREAM].x, sy,
                                   cfg->el[OSD_EL_STREAM].size,
                                   N3_HICON_LIVE_PRI, scol, -1, 0u,
                                   buf, scol, font_flag);
        }
    }
    /* 11. Nano Banana Cyber-Mecha Battery Warning Banner (Blitz LOW BATT / Skull LAND NOW) */
    n3_osd_draw_warn_banner(l, v, cfg, font_flag);

    n3_osd_finalize_areas(l, keep_areas, start_idx);
}

#endif /* N3_CUSTOM_OSD_H */
