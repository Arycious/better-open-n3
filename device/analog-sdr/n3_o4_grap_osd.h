/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_o4_grap_osd.h — Brick-Safe Live DJI O4 Custom OSD Overlay on GRAP0 (1920x1080 ARGB8888).
 *
 * Runs inside `mod_n3_menu.so` (dji_glasses only, plane 5 GRAP0 — never touches VIDEO0 or /system).
 * Auto-hides whenever a DJI menu or popup is open (12-point center alpha check < 1 us).
 * All file I/O (osd.conf, custom.n3font, system.log battery, statvfs SD) runs exclusively on
 * the background `guard_loop` thread; the display push thread only performs lock-free trylock
 * ARGB writes inside small bounding boxes (< 0.3 ms).
 *
 * License: GPL-3.0-or-later, see LICENSE; linking permission in THIRD_PARTY_NOTICES.md 1.1.
 */
#ifndef N3_O4_GRAP_OSD_H
#define N3_O4_GRAP_OSD_H

#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include "n3_osd_warn_icons.h"

#define N3_O4_CONF_PATH "/data/dji/analog/osd.conf"
#define N3_O4_FONT_PATH "/data/dji/analog/custom.n3font"
#define N3_O4_SYS_LOG   "/blackbox/system/system.log"

#define N3_O4_GLYPHS    97
#define N3_O4_HDR_SZ    24u
#define N3_O4_REC_SZ    12u
#define N3_O4_BASE_SZ   (N3_O4_HDR_SZ + 3u * N3_O4_GLYPHS * N3_O4_REC_SZ)
#define N3_O4_MAX_WORDS 65536u

typedef struct {
    uint8_t w, h, adv;
    int8_t x, y;
    uint32_t at;
} n3_o4_glyph;

typedef struct {
    int loaded;
    int16_t up[3], down[3];
    n3_o4_glyph glyphs[3][N3_O4_GLYPHS];
    uint32_t *bits;
    uint32_t word_count;
} n3_o4_font;

static struct {
    pthread_mutex_t lock;
    int enabled;
    int reticle;
    int batt_view;
    int low_batt_mv;
    int test_warn; /* 0=normal, 1=force Blitz, 2=force Skull (live preview test) */
    uint32_t fg_col;
    uint32_t acc_col;
    uint32_t batt_col;
    uint32_t warn_col;
    char callsign[28];
    int batt_mv;     /* Goggles internal 2S Li-Ion mV */
    int batt_pct;    /* Goggles internal % */
    int uav_mv;      /* Connected drone 2S/3S/4S/6S mV from gs_fc third Battery */
    int sd_free_min; /* -1 = unavailable */
    uint64_t start_us;
    n3_o4_font font;
} g_n3_o4_osd = {
    .lock = PTHREAD_MUTEX_INITIALIZER,
    .enabled = 0,
    .reticle = 32,
    .batt_view = 3,
    .low_batt_mv = 7000,
    .fg_col = 0xFFF4F7FAu,
    .acc_col = 0xFFFF802Au,
    .batt_col = 0xFFFF802Au,
    .warn_col = 0xFFFF3838u,
    .callsign = "BRIGHT",
    .batt_mv = 0,
    .batt_pct = -1,
    .sd_free_min = -1,
};

static inline uint16_t n3_o4_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t n3_o4_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int n3_o4_load_font(n3_o4_font *f, const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return 0; }
    long sz = ftell(fp);
    if (sz < (long)(N3_O4_BASE_SZ + 4u) || sz > (long)(N3_O4_BASE_SZ + N3_O4_MAX_WORDS * 4u)) {
        fclose(fp);
        return 0;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(fp); return 0; }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (got != (size_t)sz || memcmp(buf, "N3FN", 4) != 0 || n3_o4_u16le(buf + 4) != 1u ||
        n3_o4_u16le(buf + 6) != N3_O4_GLYPHS) {
        free(buf);
        return 0;
    }
    uint32_t wc = n3_o4_u32le(buf + 8);
    if (wc == 0u || wc > N3_O4_MAX_WORDS || N3_O4_BASE_SZ + (size_t)wc * 4u > got) {
        free(buf);
        return 0;
    }
    uint32_t *bits = (uint32_t *)malloc((size_t)wc * 4u);
    if (!bits) { free(buf); return 0; }
    const uint8_t *bp = buf + N3_O4_BASE_SZ;
    for (uint32_t i = 0; i < wc; i++) bits[i] = n3_o4_u32le(bp + i * 4u);

    free(f->bits);
    f->bits = bits;
    f->word_count = wc;
    for (int s = 0; s < 3; s++) {
        f->up[s]   = (int16_t)n3_o4_u16le(buf + 12 + s * 2);
        f->down[s] = (int16_t)n3_o4_u16le(buf + 18 + s * 2);
    }
    const uint8_t *rp = buf + N3_O4_HDR_SZ;
    const uint64_t max_nib = (uint64_t)wc * 8ULL;
    for (int s = 0; s < 3; s++) {
        for (int g = 0; g < N3_O4_GLYPHS; g++, rp += N3_O4_REC_SZ) {
            n3_o4_glyph gl;
            gl.w = rp[0]; gl.h = rp[1]; gl.adv = rp[2];
            gl.x = (int8_t)rp[3]; gl.y = (int8_t)rp[4];
            gl.at = n3_o4_u32le(rp + 8);
            if ((uint64_t)gl.at + (uint64_t)gl.w * (uint64_t)gl.h > max_nib) {
                gl.w = 0; gl.h = 0; gl.at = 0;
            }
            f->glyphs[s][g] = gl;
        }
    }
    f->loaded = 1;
    free(buf);
    return 1;
}

static uint32_t n3_o4_parse_col(const char *v, uint32_t fb)
{
    char *end = NULL;
    unsigned long raw = strtoul(v, &end, 0);
    if (end == v) return fb;
    return (uint32_t)(0xFF000000u | (raw & 0x00FFFFFFu));
}

static int n3_o4_batt_cells(int mv)
{
    if (mv <= 8800) return 2;
    if (mv <= 13100) return 3;
    if (mv <= 17600) return 4;
    return 6;
}

/* Exact parser for DJI Goggles N3 system.log:
 * - Drone (2S/3S/4S/6S via Air Unit FC): "gs_fc: third Battery series:0, voltage:15.200000, warn:0"
 * - Goggles internal 2S Li-Ion:          "voltage[7.038000V], percent[48]" */
static void n3_o4_poll_batt_and_sd(int *out_mv, int *out_pct, int *out_uav_mv, int *out_sd_min)
{
    int uav_mv = 0;
    int fd = open(N3_O4_SYS_LOG, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char tail[16384];
        off_t end = lseek(fd, 0, SEEK_END);
        if (end > 0) {
            off_t off = end > 16000 ? end - 16000 : 0;
            lseek(fd, off, SEEK_SET);
            ssize_t gn = read(fd, tail, sizeof tail - 1);
            if (gn > 0) {
                tail[gn] = '\0';
                /* 1. Connected Drone Battery (4S/6S/etc.) — logged at ~50 Hz while Air Unit is linked */
                const char *p = tail;
                while ((p = strstr(p, "third Battery")) != NULL) {
                    const char *vp = strstr(p, "voltage:");
                    if (vp && (vp - p) < 48) {
                        char *ep = NULL;
                        double vf = strtod(vp + 8, &ep);
                        if (ep != vp + 8 && vf >= 5.0 && vf <= 27.0)
                            uav_mv = (int)(vf * 1000.0 + 0.5);
                    }
                    p += 13;
                }
                /* 2. Goggles internal 2S Li-Ion battery */
                p = tail;
                int last_mv = 0, last_pct = -1;
                while ((p = strstr(p, "voltage[")) != NULL) {
                    char *ep = NULL;
                    double vf = strtod(p + 8, &ep);
                    if (ep != p + 8 && vf >= 5.0 && vf <= 27.0)
                        last_mv = (int)(vf * 1000.0 + 0.5);
                    p += 8;
                }
                p = tail;
                while ((p = strstr(p, "percent[")) != NULL) {
                    int pct = atoi(p + 8);
                    if (pct >= 0 && pct <= 100) last_pct = pct;
                    p += 8;
                }
                if (last_mv > 0) *out_mv = last_mv;
                if (last_pct >= 0) *out_pct = last_pct;
            }
        }
        close(fd);
    }
    *out_uav_mv = uav_mv;

    static const char *const k_sd[] = { "/storage/sdcard0", "/mnt/media_rw/sdcard0", "/mnt/media_rw/emulated", "/sdcard" };
    struct statvfs sv;
    int sd_min = -1;
    for (unsigned i = 0; i < 4u; i++) {
        if (statvfs(k_sd[i], &sv) == 0 && sv.f_blocks > 0 && sv.f_frsize > 0) {
            uint64_t avail = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize;
            uint64_t mins = avail / (90ULL * 1024ULL * 1024ULL);
            if (mins > 9999ULL) mins = 9999ULL;
            sd_min = (int)mins;
            break;
        }
    }
    *out_sd_min = sd_min;
}

/* Called on background guard_loop (~3 Hz). Zero I/O on display thread. */
static void n3_o4_osd_bg_poll(int allow_overlay)
{
    static struct stat last_conf = {0}, last_font = {0};
    static uint64_t last_sys_us = 0;
    static int inited = 0;

    if (!allow_overlay) {
        __atomic_store_n(&g_n3_o4_osd.enabled, 0, __ATOMIC_RELAXED);
        return;
    }

    struct timespec ts = {0, 0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L);
    if (!g_n3_o4_osd.start_us) g_n3_o4_osd.start_us = now;

    struct stat st;
    if (stat(N3_O4_CONF_PATH, &st) == 0) {
        if (!inited || st.st_mtime != last_conf.st_mtime || st.st_size != last_conf.st_size) {
            last_conf = st;
            FILE *fp = fopen(N3_O4_CONF_PATH, "r");
            if (fp) {
                int mode = 1, reticle = 32, bv = 3, low_mv = 7000, twarn = 0;
                uint32_t fg = 0xFFF4F7FAu, acc = 0xFFFF802Au, bcol = 0xFFFF802Au, wcol = 0xFFFF3838u;
                char cs[28] = "BRIGHT";
                char line[128];
                while (fgets(line, sizeof line, fp)) {
                    char *nl = strpbrk(line, "\r\n");
                    if (nl) *nl = '\0';
                    char *eq = strchr(line, '=');
                    if (!eq) continue;
                    *eq = '\0';
                    const char *k = line, *v = eq + 1;
                    if (!strcmp(k, "mode")) mode = atoi(v);
                    else if (!strcmp(k, "reticle")) reticle = atoi(v);
                    else if (!strcmp(k, "batt_view")) bv = atoi(v);
                    else if (!strcmp(k, "low_batt_mv")) low_mv = atoi(v);
                    else if (!strcmp(k, "test_warn")) twarn = atoi(v);
                    else if (!strcmp(k, "fg_color")) fg = n3_o4_parse_col(v, fg);
                    else if (!strcmp(k, "accent_color")) acc = n3_o4_parse_col(v, acc);
                    else if (!strcmp(k, "batt_color")) bcol = n3_o4_parse_col(v, bcol);
                    else if (!strcmp(k, "warn_color")) wcol = n3_o4_parse_col(v, wcol);
                    else if (!strcmp(k, "callsign")) snprintf(cs, sizeof cs, "%s", v);
                }
                fclose(fp);
                pthread_mutex_lock(&g_n3_o4_osd.lock);
                g_n3_o4_osd.reticle = reticle;
                g_n3_o4_osd.batt_view = bv;
                g_n3_o4_osd.low_batt_mv = low_mv;
                g_n3_o4_osd.test_warn = twarn;
                g_n3_o4_osd.fg_col = fg;
                g_n3_o4_osd.acc_col = acc;
                g_n3_o4_osd.batt_col = bcol;
                g_n3_o4_osd.warn_col = wcol;
                snprintf(g_n3_o4_osd.callsign, sizeof g_n3_o4_osd.callsign, "%s", cs);
                __atomic_store_n(&g_n3_o4_osd.enabled, mode >= 2 ? 1 : 0, __ATOMIC_RELEASE);
                pthread_mutex_unlock(&g_n3_o4_osd.lock);
            }
        }
    } else {
        __atomic_store_n(&g_n3_o4_osd.enabled, 0, __ATOMIC_RELAXED);
    }

    if (stat(N3_O4_FONT_PATH, &st) == 0) {
        if (!inited || st.st_mtime != last_font.st_mtime || st.st_size != last_font.st_size) {
            last_font = st;
            pthread_mutex_lock(&g_n3_o4_osd.lock);
            (void)n3_o4_load_font(&g_n3_o4_osd.font, N3_O4_FONT_PATH);
            pthread_mutex_unlock(&g_n3_o4_osd.lock);
        }
    }

    if (!inited || (now - last_sys_us) >= 1000000ULL) {
        last_sys_us = now;
        int mv = g_n3_o4_osd.batt_mv, pct = g_n3_o4_osd.batt_pct, umv = 0, sdm = -1;
        n3_o4_poll_batt_and_sd(&mv, &pct, &umv, &sdm);
        pthread_mutex_lock(&g_n3_o4_osd.lock);
        g_n3_o4_osd.batt_mv = mv;
        g_n3_o4_osd.batt_pct = pct;
        g_n3_o4_osd.uav_mv = umv;
        g_n3_o4_osd.sd_free_min = sdm;
        pthread_mutex_unlock(&g_n3_o4_osd.lock);
    }
    inited = 1;
}

/* ---- Fast ARGB8888 drawing primitives on 1920x1080 GRAP0 ---- */

static inline void n3_o4_rect(uint8_t *va, uint32_t stride, int x, int y, int w, int h, uint32_t argb)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > 1920) w = 1920 - x;
    if (y + h > 1080) h = 1080 - y;
    if (w <= 0 || h <= 0) return;
    for (int r = 0; r < h; r++) {
        uint32_t *dst = (uint32_t *)(va + (size_t)(y + r) * stride) + x;
        for (int c = 0; c < w; c++) dst[c] = argb;
    }
}

static inline uint32_t n3_o4_alpha_px(uint32_t argb, int ink4)
{
    uint32_t a = (uint32_t)(ink4 * 17);
    return (a << 24) | (argb & 0x00FFFFFFu);
}

static void n3_o4_draw_nibble_icon(uint8_t *va, uint32_t stride, int x0, int y0,
                                   const uint8_t *buf, int iw, int ih, uint32_t argb)
{
    if (!buf) return;
    for (int gy = 0; gy < ih; gy++) {
        int dy = y0 + gy;
        if (dy < 0 || dy >= 1080) continue;
        uint32_t *row = (uint32_t *)(va + (size_t)dy * stride);
        for (int gx = 0; gx < iw; gx++) {
            int dx = x0 + gx;
            if (dx < 0 || dx >= 1920) continue;
            unsigned idx = (unsigned)(gy * iw + gx);
            int ink = (int)((buf[idx >> 1] >> ((idx & 1u) ? 4u : 0u)) & 15u);
            if (!ink) continue;
            row[dx] = (ink >= 14) ? (0xFF000000u | (argb & 0x00FFFFFFu)) : n3_o4_alpha_px(argb, ink);
        }
    }
}

static int n3_o4_measure_text(const n3_o4_font *f, int sz, const char *s)
{
    if (!f || !f->loaded || !s) return 0;
    if (sz < 0) sz = 0; else if (sz > 2) sz = 2;
    int w = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p >= 32 && *p < 127) w += f->glyphs[sz][*p - 32].adv;
    }
    return w;
}

static void n3_o4_draw_text_raw(uint8_t *va, uint32_t stride, const n3_o4_font *f, int sz,
                                int x0, int base_y, const char *s, uint32_t argb)
{
    if (!f || !f->loaded || !f->bits || !s) return;
    if (sz < 0) sz = 0; else if (sz > 2) sz = 2;
    int pen = x0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 32 || *p >= 127) continue;
        const n3_o4_glyph *g = &f->glyphs[sz][*p - 32];
        int gx0 = pen + g->x;
        int gy0 = base_y + g->y;
        uint32_t at = g->at;
        for (int r = 0; r < g->h; r++) {
            int dy = gy0 + r;
            if (dy < 0 || dy >= 1080) { at += g->w; continue; }
            uint32_t *row = (uint32_t *)(va + (size_t)dy * stride);
            for (int c = 0; c < g->w; c++, at++) {
                int dx = gx0 + c;
                if (dx < 0 || dx >= 1920) continue;
                uint32_t widx = at / 8u;
                if (widx >= f->word_count) continue;
                int ink = (int)((f->bits[widx] >> (4u * (at % 8u))) & 15u);
                if (!ink) continue;
                row[dx] = (ink >= 14) ? (0xFF000000u | (argb & 0x00FFFFFFu)) : n3_o4_alpha_px(argb, ink);
            }
        }
        pen += g->adv;
    }
}

static void n3_o4_draw_text(uint8_t *va, uint32_t stride, const n3_o4_font *f, int sz,
                            int x0, int base_y, const char *s, uint32_t argb)
{
    static const int8_t ko[4][2] = { { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 } };
    for (int i = 0; i < 4; i++)
        n3_o4_draw_text_raw(va, stride, f, sz, x0 + ko[i][0], base_y + ko[i][1], s, 0xFF0A0D10u);
    n3_o4_draw_text_raw(va, stride, f, sz, x0, base_y, s, argb);
}

static void n3_o4_draw_reticle32(uint8_t *va, uint32_t stride, uint32_t acc, uint32_t fg)
{
    const int cx = 960, cy = 540;
    const uint32_t dk = 0xFF080A0Du;
    /* Center orange dot with dark outline */
    n3_o4_rect(va, stride, cx - 5, cy - 5, 11, 11, dk);
    n3_o4_rect(va, stride, cx - 3, cy - 3, 7, 7, acc);
    /* Left & right T-blade horizon wings */
    n3_o4_rect(va, stride, cx - 58, cy - 3, 42, 7, dk);
    n3_o4_rect(va, stride, cx + 16, cy - 3, 42, 7, dk);
    n3_o4_rect(va, stride, cx - 56, cy - 1, 38, 3, fg);
    n3_o4_rect(va, stride, cx + 18, cy - 1, 38, 3, fg);
    /* Outer orange wing drop ticks */
    n3_o4_rect(va, stride, cx - 58, cy - 3, 5, 13, dk);
    n3_o4_rect(va, stride, cx + 53, cy - 3, 5, 13, dk);
    n3_o4_rect(va, stride, cx - 56, cy - 1, 3, 9, acc);
    n3_o4_rect(va, stride, cx + 53, cy - 1, 3, 9, acc);
    /* Lower vertical stem */
    n3_o4_rect(va, stride, cx - 3, cy + 12, 7, 26, dk);
    n3_o4_rect(va, stride, cx - 1, cy + 14, 3, 22, fg);
    n3_o4_rect(va, stride, cx - 1, cy + 28, 3, 8, acc);
    /* Two upper-outer vertical HUD bars (cx +/- 145, cy - 100..cy - 18) */
    for (int side = -1; side <= 1; side += 2) {
        int bx = cx + side * 145;
        n3_o4_rect(va, stride, bx - 3, cy - 102, 7, 86, dk);
        n3_o4_rect(va, stride, bx - 1, cy - 100, 3, 82, fg);
        n3_o4_rect(va, stride, bx - 1, cy - 100, 3, 14, acc);
        n3_o4_rect(va, stride, bx - 1, cy - 32, 3, 14, acc);
    }
}

/* Returns 1 if DJI settings menu / popup covers the central flight area (12-point sample < 1 us). */
static int n3_o4_menu_is_open(const uint8_t *va, uint32_t stride)
{
    static const int xs[4] = { 320, 640, 1280, 1600 };
    static const int ys[3] = { 260, 420, 620 };
    int opaque = 0;
    for (int j = 0; j < 3; j++) {
        const uint32_t *row = (const uint32_t *)(va + (size_t)ys[j] * stride);
        for (int i = 0; i < 4; i++) {
            if ((row[xs[i]] >> 24) > 140u) opaque++;
        }
    }
    return opaque >= 3;
}

static void n3_o4_draw_grap0_overlay(uint8_t *va, uint32_t w, uint32_t h, uint32_t stride, uint64_t now_us)
{
    if (!__atomic_load_n(&g_n3_o4_osd.enabled, __ATOMIC_ACQUIRE)) return;
    if (!va || w != 1920u || h != 1080u || stride < 1920u * 4u) return;
    if (n3_o4_menu_is_open(va, stride)) return;
    if (pthread_mutex_trylock(&g_n3_o4_osd.lock) != 0) return;

    const n3_o4_font *f = &g_n3_o4_osd.font;
    const uint32_t fg = g_n3_o4_osd.fg_col;
    const uint32_t acc = g_n3_o4_osd.acc_col;
    const uint32_t warn = g_n3_o4_osd.warn_col;

    /* 1. Center Reticle #32 + 2 vertical HUD bars */
    if (g_n3_o4_osd.reticle > 0)
        n3_o4_draw_reticle32(va, stride, acc, fg);

    /* 2. BRIGHT callsign centered at bottom-middle */
    if (f->loaded && g_n3_o4_osd.callsign[0]) {
        int tw = n3_o4_measure_text(f, 1, g_n3_o4_osd.callsign);
        int tx = (1920 - tw) / 2;
        n3_o4_rect(va, stride, tx - 8, 896, tw + 16, 58, 0x00000000u);
        n3_o4_draw_text(va, stride, f, 1, tx, 945, g_n3_o4_osd.callsign, fg);
    }

    /* 3. Blinking 116x116 Blitz / First Compact Skull above BRIGHT
     * Uses connected 2S/3S/4S/6S drone voltage when Air Unit is linked (3.50V/C Blitz, 3.30V/C Skull);
     * falls back to Goggles internal 2S Li-Ion % (<=20% Blitz, <=10% Skull) when drone is off. */
    {
        const int ix = (1920 - N3_WARN_ICON_W) / 2;
        const int iy = 708;
        n3_o4_rect(va, stride, ix, iy, N3_WARN_ICON_W, N3_WARN_ICON_H, 0x00000000u);
        int is_land = (g_n3_o4_osd.test_warn == 2);
        int is_low  = (g_n3_o4_osd.test_warn == 1);
        if (g_n3_o4_osd.test_warn == 0) {
            if (g_n3_o4_osd.uav_mv > 0) {
                int cmv = g_n3_o4_osd.uav_mv / n3_o4_batt_cells(g_n3_o4_osd.uav_mv);
                int low_cmv = g_n3_o4_osd.low_batt_mv > 4500 ? g_n3_o4_osd.low_batt_mv / 2 : g_n3_o4_osd.low_batt_mv;
                is_land = cmv <= 3300;
                is_low  = !is_land && cmv <= low_cmv;
            } else if (g_n3_o4_osd.batt_pct >= 0) {
                is_land = g_n3_o4_osd.batt_pct <= 10;
                is_low  = !is_land && g_n3_o4_osd.batt_pct <= 20;
            }
        }
        if (is_land || is_low) {
            unsigned ms = (unsigned)(now_us / 1000ULL);
            int on = is_land ? ((ms % 440u) < 270u) : ((ms % 850u) < 520u);
            if (on) {
                n3_o4_draw_nibble_icon(va, stride, ix, iy,
                                       k_n3_wicons[is_land ? N3_WICON_SKULL_PRI : N3_WICON_BOLT_PRI],
                                       N3_WARN_ICON_W, N3_WARN_ICON_H, is_land ? 0xFFFF3838u : 0xFFFF802Au);
                n3_o4_draw_nibble_icon(va, stride, ix, iy,
                                       k_n3_wicons[is_land ? N3_WICON_SKULL_HI : N3_WICON_BOLT_HI],
                                       N3_WARN_ICON_W, N3_WARN_ICON_H, is_land ? 0xFFFFFFFFu : 0xFFFFE66Du);
            }
        }
    }

    /* 4. Bottom-left: Style 3 Battery icon + clean per-cell voltage ONLY (e.g. "3.80/C")
     * Automatically shows live connected 2S/3S/4S/6S drone per-cell voltage, else Goggles per-cell! */
    if (f->loaded && (g_n3_o4_osd.uav_mv > 0 || g_n3_o4_osd.batt_mv > 0)) {
        int have_uav = g_n3_o4_osd.uav_mv > 0;
        int mv = have_uav ? g_n3_o4_osd.uav_mv : g_n3_o4_osd.batt_mv;
        int cells = n3_o4_batt_cells(mv);
        int cell_cv = (mv / cells + 5) / 10;
        int low_cmv = g_n3_o4_osd.low_batt_mv > 4500 ? g_n3_o4_osd.low_batt_mv / 2 : g_n3_o4_osd.low_batt_mv;
        int is_warn = have_uav ? ((mv / cells) <= low_cmv) : (g_n3_o4_osd.batt_pct >= 0 && g_n3_o4_osd.batt_pct <= 20);
        uint32_t vc = is_warn ? warn : g_n3_o4_osd.batt_col;
        char btxt[24];
        snprintf(btxt, sizeof btxt, "%d.%02d/C", cell_cv / 100, cell_cv % 100);
        n3_o4_rect(va, stride, 56, 962, 340, 88, 0x00000000u);
        n3_o4_draw_nibble_icon(va, stride, 66, 987, k_n3_hicons[N3_HICON_BATT_PRI], N3_HUD_ICON_W, N3_HUD_ICON_H, vc);
        n3_o4_draw_nibble_icon(va, stride, 66, 987, k_n3_hicons[N3_HICON_BATT_HI],  N3_HUD_ICON_W, N3_HUD_ICON_H, fg);
        n3_o4_draw_text(va, stride, f, 2, 120, 1032, btxt, vc);
    }

    /* 5. Top-left: Goggles SD Remaining Time + Flight Timer (with Style 3 icons) */
    if (f->loaded) {
        if (g_n3_o4_osd.sd_free_min >= 0) {
            char stxt[24];
            if (g_n3_o4_osd.sd_free_min >= 60)
                snprintf(stxt, sizeof stxt, "%dH%02dM", g_n3_o4_osd.sd_free_min / 60, g_n3_o4_osd.sd_free_min % 60);
            else if (g_n3_o4_osd.sd_free_min > 0)
                snprintf(stxt, sizeof stxt, "%d MIN", g_n3_o4_osd.sd_free_min);
            else
                snprintf(stxt, sizeof stxt, "FULL");
            n3_o4_rect(va, stride, 56, 130, 260, 56, 0x00000000u);
            n3_o4_draw_nibble_icon(va, stride, 66, 138, k_n3_hicons[N3_HICON_SD_PRI], N3_HUD_ICON_W, N3_HUD_ICON_H, acc);
            n3_o4_draw_nibble_icon(va, stride, 66, 138, k_n3_hicons[N3_HICON_SD_HI],  N3_HUD_ICON_W, N3_HUD_ICON_H, fg);
            n3_o4_draw_text(va, stride, f, 0, 120, 174, stxt, g_n3_o4_osd.sd_free_min <= 5 ? warn : fg);
        }
        int fs = g_n3_o4_osd.start_us && now_us >= g_n3_o4_osd.start_us
                 ? (int)((now_us - g_n3_o4_osd.start_us) / 1000000ULL) : 0;
        char ttxt[16];
        snprintf(ttxt, sizeof ttxt, "%02d:%02d", fs / 60, fs % 60);
        n3_o4_rect(va, stride, 56, 194, 260, 62, 0x00000000u);
        n3_o4_draw_nibble_icon(va, stride, 66, 204, k_n3_hicons[N3_HICON_TIMER_PRI], N3_HUD_ICON_W, N3_HUD_ICON_H, acc);
        n3_o4_draw_nibble_icon(va, stride, 66, 204, k_n3_hicons[N3_HICON_TIMER_HI],  N3_HUD_ICON_W, N3_HUD_ICON_H, fg);
        n3_o4_draw_text(va, stride, f, 1, 120, 243, ttxt, fg);
    }

    pthread_mutex_unlock(&g_n3_o4_osd.lock);
}

#endif /* N3_O4_GRAP_OSD_H */
