/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_dji_tap.h — Zero-stall, dual-SHM live DJI O4 Digital (`VIDEO0`) +
 * DJI Goggles UI/OSD (`GRAP0`) screen tap for DJI Goggles N3 (e3t_zv300, fw 01.00.0900).
 *
 * Loaded via `/vendor/mod_n3_menu.so` into:
 *   1. `dji_media_server` (`libOmxLiveDispSink.so`): captures `VIDEO0` (plane 4, NV12/NV21
 *      live DJI O4 Air Unit camera feed) at <= 20 FPS into `/data/local/tmp/odji/dji-live-tap.bin`.
 *   2. `dji_glasses` (`libdisp_eng.so`): captures `GRAP0` (plane 5, ARGB8888 DJI OSD & menus)
 *      at <= 10 FPS into `/data/local/tmp/odji/dji-grap-tap.bin`.
 *
 * Zero blending and zero JPEG encoding ever run inside `dji_glasses` or `dji_media_server`:
 * both processes only perform a fast decimated copy (< 1 ms) when `dji_tap_want == 1`, and
 * do a single relaxed atomic load (0.00 ms) when no phone viewer is connected. All alpha-
 * compositing and JPEG encoding run isolated in `n3_field_srv` (Cores 1-2, nice +10).
 *
 * License: GPL-3.0-or-later, see LICENSE; linking permission in THIRD_PARTY_NOTICES.md 1.1.
 */
#ifndef N3_DJI_TAP_HEADER
#define N3_DJI_TAP_HEADER

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#endif

#define N3_DJI_TAP_MAGIC  0x4E335450u /* "N3TP" — VIDEO0 YUV420 SHM */
#define N3_DJI_GRAP_MAGIC 0x4E334750u /* "N3GP" — GRAP0 ARGB8888 SHM */
#define N3_DJI_TAP_VER    3u          /* v3: 1280x720 HD 3:2 anti-aliased stream */
#define N3_DJI_TAP_W      1280u
#define N3_DJI_TAP_H      720u
#define N3_DJI_TAP_Y_SZ   (N3_DJI_TAP_W * N3_DJI_TAP_H)
#define N3_DJI_TAP_C_SZ   ((N3_DJI_TAP_W / 2u) * (N3_DJI_TAP_H / 2u))
#define N3_DJI_TAP_PATH   "/data/local/tmp/odji/dji-live-tap.bin"
#define N3_DJI_GRAP_PATH  "/data/local/tmp/odji/dji-grap-tap.bin"
#define N3_DJI_TAP_INFO   "/data/local/tmp/odji/dji_tap_info.txt"

#define N3_DJI_SRC_NONE   0u
#define N3_DJI_SRC_UI     1u /* DJI Goggles UI / menu only (no drone video yet) */
#define N3_DJI_SRC_O4     2u /* DJI O4 Digital live video + DJI OSD */

typedef struct {
    uint8_t y[N3_DJI_TAP_Y_SZ];
    uint8_t cb[N3_DJI_TAP_C_SZ];
    uint8_t cr[N3_DJI_TAP_C_SZ];
} n3_dji_tap_frame_t;

typedef struct {
    uint32_t magic;       /* N3_DJI_TAP_MAGIC */
    uint32_t version;     /* N3_DJI_TAP_VER */
    uint32_t active_slot; /* 0 or 1 */
    uint32_t commit_seq;  /* incremented atomically after slot is written */
    uint64_t ts_us;       /* monotonic timestamp in microseconds */
    uint32_t source_mode; /* N3_DJI_SRC_UI or N3_DJI_SRC_O4 */
    uint32_t src_w;
    uint32_t src_h;
    uint32_t reserved[7];
    n3_dji_tap_frame_t slot[2];
} n3_dji_tap_shm_t;

typedef struct {
    uint32_t magic;       /* N3_DJI_GRAP_MAGIC */
    uint32_t version;     /* N3_DJI_TAP_VER */
    uint32_t active_slot; /* 0 or 1 */
    uint32_t commit_seq;  /* incremented atomically after slot is written */
    uint64_t ts_us;       /* monotonic timestamp in microseconds */
    uint32_t src_w;
    uint32_t src_h;
    uint32_t reserved[8];
    uint32_t slot[2][N3_DJI_TAP_W * N3_DJI_TAP_H];
} n3_dji_grap_shm_t;

static inline uint64_t n3_tap_mono_us(void)
{
    struct timespec ts = {0, 0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L);
}

/* Fast branchless channel-wise ARGB blend: (5*a + 3*b + 4) >> 3 */
static inline uint32_t n3_argb_blend_5_3(uint32_t a, uint32_t b)
{
    uint32_t a0 = a & 0x00FF00FFu, b0 = b & 0x00FF00FFu;
    uint32_t a1 = (a >> 8) & 0x00FF00FFu, b1 = (b >> 8) & 0x00FF00FFu;
    uint32_t r0 = ((a0 * 5u + b0 * 3u + 0x00040004u) >> 3) & 0x00FF00FFu;
    uint32_t r1 = ((a1 * 5u + b1 * 3u + 0x00040004u) >> 3) & 0x00FF00FFu;
    return r0 | (r1 << 8);
}

/* Downsample 32-bit ARGB8888 plane (e.g. 1920x1080 stride 7680) into 1280x720 ARGB8888.
 * Exact 3:2 horizontal anti-aliased filter on 1920x1080 using L1-cached NEON memcpy rows. */
static inline void n3_dji_tap_downsample_grap0(const uint8_t *src, uint32_t sw, uint32_t sh, uint32_t stride_bytes,
                                               uint32_t *dst_out)
{
    if (!src || !dst_out || sw < 64u || sh < 64u || sw > 4096u || stride_bytes < sw * 4u) return;
    const int exact_3_2 = (sw == 1920u && N3_DJI_TAP_W == 1280u);
    uint16_t xmap[N3_DJI_TAP_W];
    if (!exact_3_2) {
        for (uint32_t dx = 0; dx < N3_DJI_TAP_W; dx++) xmap[dx] = (uint16_t)((dx * sw) / N3_DJI_TAP_W);
    }
    uint32_t row_buf[2048];
    const int use_buf = (sw <= 2048u);
    const size_t row_bytes = (size_t)sw * 4u;
    for (uint32_t dy = 0; dy < N3_DJI_TAP_H; dy++) {
        uint32_t sy = (sh == 1080u && N3_DJI_TAP_H == 720u) ? ((dy * 3u) >> 1) : ((dy * sh) / N3_DJI_TAP_H);
        const uint32_t *srow = (const uint32_t *)(src + (size_t)sy * stride_bytes);
        if (use_buf) {
            memcpy(row_buf, srow, row_bytes);
            srow = row_buf;
        }
        uint32_t *drow = dst_out + dy * N3_DJI_TAP_W;
        if (exact_3_2) {
            for (uint32_t g = 0; g < 640u; g++) {
                uint32_t p0 = srow[g * 3u];
                uint32_t p1 = srow[g * 3u + 1u];
                uint32_t p2 = srow[g * 3u + 2u];
                drow[g * 2u]      = n3_argb_blend_5_3(p0, p1);
                drow[g * 2u + 1u] = n3_argb_blend_5_3(p2, p1);
            }
        } else {
            for (uint32_t dx = 0; dx < N3_DJI_TAP_W; dx++)
                drow[dx] = srow[xmap[dx]];
        }
    }
}

/* Downsample semi-planar NV12/NV21 VIDEO0 plane into 1280x720 planar YUV420.
 * Exact 3:2 anti-aliased horizontal resampling on 1920x1080 with L1-cached NEON memcpy rows. */
static inline void n3_dji_tap_downsample_nv12_ex(const uint8_t *y_src, const uint8_t *uv_src,
                                                 uint32_t sw, uint32_t sh,
                                                 uint32_t y_stride, uint32_t uv_stride, int swap_uv,
                                                 n3_dji_tap_frame_t *out)
{
    if (!y_src || !uv_src || !out || sw < 64u || sh < 64u || sw > 4096u || y_stride < sw || uv_stride < sw) return;
    const int exact_3_2 = (sw == 1920u && N3_DJI_TAP_W == 1280u);
    uint16_t xmap_y[N3_DJI_TAP_W];
    uint16_t xmap_uv[N3_DJI_TAP_W / 2u];
    const uint32_t uv_w = sw / 2u;
    if (!exact_3_2) {
        for (uint32_t dx = 0; dx < N3_DJI_TAP_W; dx++) xmap_y[dx] = (uint16_t)((dx * sw) / N3_DJI_TAP_W);
        for (uint32_t cx = 0; cx < N3_DJI_TAP_W / 2u; cx++) xmap_uv[cx] = (uint16_t)(((cx * uv_w) / (N3_DJI_TAP_W / 2u)) * 2u);
    }

    uint8_t line_buf[4096];
    for (uint32_t dy = 0; dy < N3_DJI_TAP_H; dy++) {
        uint32_t sy = (sh == 1080u && N3_DJI_TAP_H == 720u) ? ((dy * 3u) >> 1) : ((dy * sh) / N3_DJI_TAP_H);
        memcpy(line_buf, y_src + (size_t)sy * y_stride, sw);
        uint8_t *drow = out->y + dy * N3_DJI_TAP_W;
        if (exact_3_2) {
            for (uint32_t g = 0; g < 640u; g++) {
                unsigned a = line_buf[g * 3u];
                unsigned b = line_buf[g * 3u + 1u];
                unsigned c = line_buf[g * 3u + 2u];
                drow[g * 2u]      = (uint8_t)((a * 5u + b * 3u + 4u) >> 3);
                drow[g * 2u + 1u] = (uint8_t)((b * 3u + c * 5u + 4u) >> 3);
            }
        } else {
            for (uint32_t dx = 0; dx < N3_DJI_TAP_W; dx++) {
                uint32_t sx = xmap_y[dx];
                uint32_t sx1 = (sx + 1u < sw) ? (sx + 1u) : sx;
                drow[dx] = (uint8_t)(((unsigned)line_buf[sx] + (unsigned)line_buf[sx1] + 1u) >> 1);
            }
        }
    }

    const uint32_t uv_h = sh / 2u;
    for (uint32_t cy = 0; cy < N3_DJI_TAP_H / 2u; cy++) {
        uint32_t sy = (sh == 1080u && N3_DJI_TAP_H == 720u) ? ((cy * 3u) >> 1) : (uv_h ? ((cy * uv_h) / (N3_DJI_TAP_H / 2u)) : 0u);
        memcpy(line_buf, uv_src + (size_t)sy * uv_stride, sw);
        uint8_t *dcb = out->cb + cy * (N3_DJI_TAP_W / 2u);
        uint8_t *dcr = out->cr + cy * (N3_DJI_TAP_W / 2u);
        if (exact_3_2) {
            for (uint32_t g = 0; g < 320u; g++) {
                uint32_t o = g * 6u;
                unsigned u0 = line_buf[o], v0 = line_buf[o + 1u];
                unsigned u1 = line_buf[o + 2u], v1 = line_buf[o + 3u];
                unsigned u2 = line_buf[o + 4u], v2 = line_buf[o + 5u];
                uint8_t bu0 = (uint8_t)((u0 * 5u + u1 * 3u + 4u) >> 3);
                uint8_t bu1 = (uint8_t)((u1 * 3u + u2 * 5u + 4u) >> 3);
                uint8_t bv0 = (uint8_t)((v0 * 5u + v1 * 3u + 4u) >> 3);
                uint8_t bv1 = (uint8_t)((v1 * 3u + v2 * 5u + 4u) >> 3);
                if (!swap_uv) {
                    dcb[g * 2u] = bu0; dcb[g * 2u + 1u] = bu1;
                    dcr[g * 2u] = bv0; dcr[g * 2u + 1u] = bv1;
                } else {
                    dcr[g * 2u] = bu0; dcr[g * 2u + 1u] = bu1;
                    dcb[g * 2u] = bv0; dcb[g * 2u + 1u] = bv1;
                }
            }
        } else if (!swap_uv) {
            for (uint32_t cx = 0; cx < N3_DJI_TAP_W / 2u; cx++) {
                uint16_t o = xmap_uv[cx];
                dcb[cx] = line_buf[o];
                dcr[cx] = line_buf[o + 1u];
            }
        } else {
            for (uint32_t cx = 0; cx < N3_DJI_TAP_W / 2u; cx++) {
                uint16_t o = xmap_uv[cx];
                dcr[cx] = line_buf[o];
                dcb[cx] = line_buf[o + 1u];
            }
        }
    }
}

static inline void n3_dji_tap_downsample_nv12(const uint8_t *y_src, const uint8_t *uv_src,
                                              uint32_t sw, uint32_t sh, uint32_t stride,
                                              n3_dji_tap_frame_t *out)
{
    n3_dji_tap_downsample_nv12_ex(y_src, uv_src, sw, sh, stride, stride, 0, out);
}

/* Alpha-blend 640x360 ARGB8888 GRAP0 OSD/Menu cache over 640x360 planar YUV420 frame.
 * Runs exclusively in background `n3_field_srv` (Cores 1-2, nice +10) — never in dji_glasses! */
static inline void n3_dji_tap_blend_grap0_yuv420(const uint32_t *grap640x360, int clear_bg, n3_dji_tap_frame_t *out)
{
    if (!out) return;
    if (clear_bg) {
        memset(out->y, 20, N3_DJI_TAP_Y_SZ);
        memset(out->cb, 132, N3_DJI_TAP_C_SZ);
        memset(out->cr, 126, N3_DJI_TAP_C_SZ);
    }
    if (!grap640x360) return;

    for (uint32_t cy = 0; cy < N3_DJI_TAP_H / 2u; cy++) {
        const uint32_t y0 = cy * 2u, y1 = y0 + 1u;
        const uint32_t *g0 = grap640x360 + y0 * N3_DJI_TAP_W;
        const uint32_t *g1 = grap640x360 + y1 * N3_DJI_TAP_W;
        uint8_t *ly0 = out->y + y0 * N3_DJI_TAP_W;
        uint8_t *ly1 = out->y + y1 * N3_DJI_TAP_W;
        uint8_t *lcb = out->cb + cy * (N3_DJI_TAP_W / 2u);
        uint8_t *lcr = out->cr + cy * (N3_DJI_TAP_W / 2u);

        for (uint32_t cx = 0; cx < N3_DJI_TAP_W / 2u; cx++) {
            const uint32_t x0 = cx * 2u, x1 = x0 + 1u;
            const uint32_t p00 = g0[x0], p01 = g0[x1], p10 = g1[x0], p11 = g1[x1];
            const unsigned a_any = (p00 >> 24) | (p01 >> 24) | (p10 >> 24) | (p11 >> 24);
            if (a_any <= 8u) continue;

            const uint32_t px[4] = { p00, p01, p10, p11 };
            uint8_t *ydst[4] = { &ly0[x0], &ly0[x1], &ly1[x0], &ly1[x1] };
            unsigned cb_acc = 0, cr_acc = 0, a_sum = 0;

            for (int k = 0; k < 4; k++) {
                const unsigned a = px[k] >> 24;
                if (a <= 8u) continue;
                const int r = (int)((px[k] >> 16) & 0xFFu);
                const int g = (int)((px[k] >> 8) & 0xFFu);
                const int b = (int)(px[k] & 0xFFu);
                int yv = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
                int cb = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
                int cr = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
                if (yv < 16) yv = 16; else if (yv > 235) yv = 235;
                if (cb < 16) cb = 16; else if (cb > 240) cb = 240;
                if (cr < 16) cr = 16; else if (cr > 240) cr = 240;
                *ydst[k] = (uint8_t)(((unsigned)yv * a + (unsigned)(*ydst[k]) * (255u - a) + 127u) / 255u);
                cb_acc += (unsigned)cb * a;
                cr_acc += (unsigned)cr * a;
                a_sum += a;
            }
            if (a_sum > 0) {
                const unsigned a_avg = (a_sum + 2u) >> 2;
                const unsigned cb_fg = cb_acc / a_sum;
                const unsigned cr_fg = cr_acc / a_sum;
                lcb[cx] = (uint8_t)((cb_fg * a_avg + (unsigned)lcb[cx] * (255u - a_avg) + 127u) / 255u);
                lcr[cx] = (uint8_t)((cr_fg * a_avg + (unsigned)lcr[cx] * (255u - a_avg) + 127u) / 255u);
            }
        }
    }
}

/* Parse field_stream.status text to determine whether a phone viewer is actively watching. */
static inline int n3_dji_tap_status_wants_frames(const char *buf)
{
    if (!buf || !strstr(buf, "active=1")) return 0;
    const char *W = strstr(buf, "watching=");
    if (W && atoi(W + 9) > 0) return 1;
    const char *C = strstr(buf, "clients=");
    if (C && atoi(C + 8) > 0) return 1;
    return 0;
}

#if defined(N3_DJI_TAP_ENABLE_HOOK)

#include "n3_o4_grap_osd.h"

typedef int (*n3_push_frame_fn_t)(void *, int8_t, void *);
typedef int (*n3_ion_map_fn_t)(void *, void **);

static n3_push_frame_fn_t stock_push_frame;
static n3_ion_map_fn_t    tap_ion_map;
static int                dji_tap_want;
static int                dji_tap_role; /* 1 = dji_glasses (GRAP0), 2 = dji_media_server (VIDEO0) */

#define N3_TAP_ION_CACHE_SLOTS 32
static struct {
    void *ion_mem;
    void *va;
    uint64_t last_us;
} g_tap_ion_cache[N3_TAP_ION_CACHE_SLOTS];

static pthread_mutex_t     g_tap_lock = PTHREAD_MUTEX_INITIALIZER;
static n3_dji_tap_shm_t   *g_tap_vshm = NULL;
static n3_dji_grap_shm_t  *g_tap_gshm = NULL;
static int                 g_tap_vshm_failed = 0;
static int                 g_tap_gshm_failed = 0;
static int                 g_tap_logged_v0 = 0;
static uint64_t            g_tap_last_pub_us = 0;
static uint64_t            g_tap_dyn_interval_us = 0;

/* Pre-fault every 4 KB page of SHM on the background thread so display push never page-faults. */
static void n3_dji_tap_prefault(void *p, size_t len)
{
    volatile uint8_t *b = (volatile uint8_t *)p;
    for (size_t off = 0; off < len; off += 4096u) {
        uint8_t v = b[off];
        b[off] = v;
    }
}

static n3_dji_tap_shm_t *n3_dji_tap_ensure_vshm(void)
{
    n3_dji_tap_shm_t *cur = __atomic_load_n(&g_tap_vshm, __ATOMIC_ACQUIRE);
    if (cur) return cur;
    if (g_tap_vshm_failed) return NULL;
    int fd = open(N3_DJI_TAP_PATH, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0666);
    if (fd < 0) { g_tap_vshm_failed = 1; return NULL; }
    (void)fchmod(fd, 0666);
    if (ftruncate(fd, (off_t)sizeof(n3_dji_tap_shm_t)) != 0) {
        close(fd); g_tap_vshm_failed = 1; return NULL;
    }
    void *p = mmap(NULL, sizeof(n3_dji_tap_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED || !p) { g_tap_vshm_failed = 1; return NULL; }
    n3_dji_tap_prefault(p, sizeof(n3_dji_tap_shm_t));
    n3_dji_tap_shm_t *shm = (n3_dji_tap_shm_t *)p;
    shm->version = N3_DJI_TAP_VER;
    __atomic_store_n(&shm->magic, N3_DJI_TAP_MAGIC, __ATOMIC_RELEASE);
    __atomic_store_n(&g_tap_vshm, shm, __ATOMIC_RELEASE);
    return shm;
}

static n3_dji_grap_shm_t *n3_dji_tap_ensure_gshm(void)
{
    n3_dji_grap_shm_t *cur = __atomic_load_n(&g_tap_gshm, __ATOMIC_ACQUIRE);
    if (cur) return cur;
    if (g_tap_gshm_failed) return NULL;
    int fd = open(N3_DJI_GRAP_PATH, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0666);
    if (fd < 0) { g_tap_gshm_failed = 1; return NULL; }
    (void)fchmod(fd, 0666);
    if (ftruncate(fd, (off_t)sizeof(n3_dji_grap_shm_t)) != 0) {
        close(fd); g_tap_gshm_failed = 1; return NULL;
    }
    void *p = mmap(NULL, sizeof(n3_dji_grap_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED || !p) { g_tap_gshm_failed = 1; return NULL; }
    n3_dji_tap_prefault(p, sizeof(n3_dji_grap_shm_t));
    n3_dji_grap_shm_t *shm = (n3_dji_grap_shm_t *)p;
    shm->version = N3_DJI_TAP_VER;
    __atomic_store_n(&shm->magic, N3_DJI_GRAP_MAGIC, __ATOMIC_RELEASE);
    __atomic_store_n(&g_tap_gshm, shm, __ATOMIC_RELEASE);
    return shm;
}

static void *n3_dji_tap_map_ion(void *ion_mem, uint64_t now)
{
    if (!ion_mem) return NULL;
    int free_idx = -1, oldest_idx = 0;
    uint64_t oldest_ts = UINT64_MAX;
    for (int i = 0; i < N3_TAP_ION_CACHE_SLOTS; i++) {
        if (g_tap_ion_cache[i].ion_mem == ion_mem) {
            g_tap_ion_cache[i].last_us = now;
            return g_tap_ion_cache[i].va;
        }
        if (!g_tap_ion_cache[i].ion_mem && free_idx < 0) free_idx = i;
        if (g_tap_ion_cache[i].last_us < oldest_ts) {
            oldest_ts = g_tap_ion_cache[i].last_us;
            oldest_idx = i;
        }
    }
    if (!tap_ion_map)
        tap_ion_map = (n3_ion_map_fn_t)dlsym(RTLD_DEFAULT, "duss_hal_mem_map");
    if (!tap_ion_map) return NULL;

    void *va = NULL;
    if (tap_ion_map(ion_mem, &va) != 0 || !va) return NULL;

    /* Never call duss_hal_mem_unmap() on eviction: dji_glasses / dji_media_server own
     * these ION handles and unmapping them could invalidate live display pointers. */
    int slot = free_idx >= 0 ? free_idx : oldest_idx;
    g_tap_ion_cache[slot].ion_mem = ion_mem;
    g_tap_ion_cache[slot].va = va;
    g_tap_ion_cache[slot].last_us = now;
    return va;
}

static inline uint32_t n3_tap_desc_u32(const void *desc, size_t off)
{
    uint32_t v = 0;
    memcpy(&v, (const uint8_t *)desc + off, sizeof v);
    return v;
}

static inline void *n3_tap_desc_ptr(const void *desc, size_t off)
{
    void *p = NULL;
    memcpy(&p, (const uint8_t *)desc + off, sizeof p);
    return p;
}

/* Called from guard_loop (dji_glasses) or media_loop (dji_media_server).
 * Uses stat() mtime cache so idle polling performs zero file open/read calls (saves battery). */
static void n3_dji_tap_poll_want(int allow_tap)
{
    static time_t last_mt = 0;
    static off_t last_sz = -1;
    if (!allow_tap) {
        __atomic_store_n(&dji_tap_want, 0, __ATOMIC_RELAXED);
        return;
    }
    struct stat st;
    if (stat("/data/local/tmp/odji/field_stream.status", &st) != 0) {
        last_mt = 0; last_sz = -1;
        __atomic_store_n(&dji_tap_want, 0, __ATOMIC_RELAXED);
        return;
    }
    time_t age = time(NULL) - st.st_mtime;
    if (age > 15) {
        __atomic_store_n(&dji_tap_want, 0, __ATOMIC_RELAXED);
        return;
    }
    if (st.st_mtime == last_mt && st.st_size == last_sz)
        return;
    int fd = open("/data/local/tmp/odji/field_stream.status", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        __atomic_store_n(&dji_tap_want, 0, __ATOMIC_RELAXED);
        return;
    }
    char buf[256];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) {
        __atomic_store_n(&dji_tap_want, 0, __ATOMIC_RELAXED);
        return;
    }
    last_mt = st.st_mtime;
    last_sz = st.st_size;
    buf[n] = '\0';
    int want = n3_dji_tap_status_wants_frames(buf);
    if (want) {
        g_tap_vshm_failed = 0;
        g_tap_gshm_failed = 0;
        /* Pre-map & pre-fault SHM off the real-time display thread BEFORE flipping dji_tap_want=1! */
        int role = __atomic_load_n(&dji_tap_role, __ATOMIC_ACQUIRE);
        if (role == 2) (void)n3_dji_tap_ensure_vshm();
        else (void)n3_dji_tap_ensure_gshm();
    }
    __atomic_store_n(&dji_tap_want, want, __ATOMIC_RELEASE);
}

#include "n3_o4_race_boost.h"

static void *n3_dji_tap_media_loop(void *unused)
{
    (void)unused;
    int fd = open("/data/local/tmp/odji/media_tap.pid", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        char pbuf[24];
        int pn = snprintf(pbuf, sizeof pbuf, "%d\n", (int)getpid());
        if (pn > 0) (void)write(fd, pbuf, (size_t)pn);
        close(fd);
    }
    while (1) {
        /* Exit immediately on /vendor update, uninstall, no_menu, or supervisor stop
         * so /vendor/mod_n3_menu.so is never left mapped during transactions. */
        if (access("/data/local/tmp/odji/vendor_txn", F_OK) == 0 ||
            access("/data/local/tmp/odji/no_menu", F_OK) == 0 ||
            access("/data/local/tmp/odji/media_tap_stop", F_OK) == 0 ||
            access("/data/local/tmp/odji/menu_supervisor.pid", F_OK) != 0) {
            unlink("/data/local/tmp/odji/media_tap.pid");
            _exit(0);
        }
        int analog_on = (access("/data/local/tmp/odji/analog-on", F_OK) == 0);
        n3_dji_tap_poll_want(!analog_on);
        n3_o4b_bg_poll();
        /* True low-power sleep: 1 Hz when idle, 4 Hz when streaming or O4 Race Boost active */
        int fast_poll = __atomic_load_n(&dji_tap_want, __ATOMIC_RELAXED) ||
                        __atomic_load_n(&g_o4b_mode_fast, __ATOMIC_RELAXED) > 0;
        usleep(fast_poll ? 250000 : 1000000);
    }
    return NULL;
}

static void n3_dji_tap_start_media_mode(void)
{
    char model[PROP_VALUE_MAX] = {0}, fw[PROP_VALUE_MAX] = {0};
    __system_property_get("ro.product.device", model);
    __system_property_get("dji.prop.external_version", fw);
    if (strcmp(model, "e3t_zv300") || strcmp(fw, "01.00.09.00"))
        return;
    __atomic_store_n(&dji_tap_role, 2, __ATOMIC_RELEASE);
    n3_o4b_init_media();
    pthread_t thr;
    if (pthread_create(&thr, NULL, n3_dji_tap_media_loop, NULL) == 0)
        pthread_detach(thr);
}

int duss_hal_display_push_frame(void *h, int8_t plane, void *desc)
{
    n3_push_frame_fn_t next = GUARD_NEXT(stock_push_frame, "duss_hal_display_push_frame");
    if (!next) return -1;

    /* Live DJI O4 Custom OSD Overlay on GRAP0 (dji_glasses only, plane 5 — never touches VIDEO0!) */
    if (plane == 5 && desc &&
        __atomic_load_n(&dji_tap_role, __ATOMIC_RELAXED) != 2 &&
        __atomic_load_n(&g_n3_o4_osd.enabled, __ATOMIC_RELAXED)) {
        if (pthread_mutex_trylock(&g_tap_lock) == 0) {
            void *omem   = n3_tap_desc_ptr(desc, 0x20);
            uint32_t ow  = n3_tap_desc_u32(desc, 0x38);
            uint32_t oh  = n3_tap_desc_u32(desc, 0x3c);
            uint32_t os  = n3_tap_desc_u32(desc, 0x40);
            uint32_t oo  = n3_tap_desc_u32(desc, 0x44);
            if (omem && ow == 1920u && oh == 1080u && os >= 1920u * 4u && os <= 1920u * 8u) {
                uint64_t tnow = n3_tap_mono_us();
                uint8_t *ova = (uint8_t *)n3_dji_tap_map_ion(omem, tnow);
                if (ova) n3_o4_draw_grap0_overlay(ova + oo, ow, oh, os, tnow);
            }
            pthread_mutex_unlock(&g_tap_lock);
        }
    }

    int rc = 0;
    if (!n3_o4b_try_push_frame(next, h, plane, desc, &rc)) {
        rc = next(h, plane, desc);
    }

    /* Fast path: single relaxed load — 0.00 ms overhead when no phone is watching */
    if (!__atomic_load_n(&dji_tap_want, __ATOMIC_RELAXED) || rc != 0 || !desc)
        return rc;
    if (plane != 4 && plane != 5)
        return rc;

    uint64_t now = n3_tap_mono_us();
    const uint64_t base_interval = (plane == 5) ? 160000ULL : 65000ULL; /* GRAP0 <= 6 Hz, VIDEO0 <= 15 Hz */
    const uint64_t min_interval = g_tap_dyn_interval_us > base_interval ? g_tap_dyn_interval_us : base_interval;
    if ((now - g_tap_last_pub_us) < min_interval)
        return rc;

    if (pthread_mutex_trylock(&g_tap_lock) != 0)
        return rc;

    void *ion_mem    = n3_tap_desc_ptr(desc, 0x20);
    uint32_t fmt     = n3_tap_desc_u32(desc, 0x28);
    uint32_t width   = n3_tap_desc_u32(desc, 0x38);
    uint32_t height  = n3_tap_desc_u32(desc, 0x3c);
    uint32_t y_str   = n3_tap_desc_u32(desc, 0x40);
    uint32_t y_off   = n3_tap_desc_u32(desc, 0x44);
    uint32_t p0_len  = n3_tap_desc_u32(desc, 0x50);
    uint32_t uv_str  = n3_tap_desc_u32(desc, 0x5c);
    uint32_t uv_off  = n3_tap_desc_u32(desc, 0x60);
    uint32_t nplanes = n3_tap_desc_u32(desc, 0xb0);

    int did_copy = 0;
    if (width >= 320u && width <= 4096u && height >= 240u && height <= 2160u && ion_mem) {
        if (plane == 5 && y_str >= width * 4u && y_str <= width * 8u) {
            /* GRAP0 (dji_glasses): fast L1-buffered 3x decimation ONLY — never open/ftruncate here! */
            n3_dji_grap_shm_t *gshm = __atomic_load_n(&g_tap_gshm, __ATOMIC_ACQUIRE);
            const uint8_t *va = gshm ? (const uint8_t *)n3_dji_tap_map_ion(ion_mem, now) : NULL;
            if (va && gshm) {
                uint32_t next_slot = (gshm->active_slot + 1u) & 1u;
                n3_dji_tap_downsample_grap0(va + y_off, width, height, y_str, gshm->slot[next_slot]);
                gshm->ts_us = now;
                gshm->src_w = width;
                gshm->src_h = height;
                __atomic_store_n(&gshm->active_slot, next_slot, __ATOMIC_RELEASE);
                __atomic_fetch_add(&gshm->commit_seq, 1u, __ATOMIC_RELEASE);
                g_tap_last_pub_us = now;
                did_copy = 1;
            }
        } else if (plane == 4 && y_str >= width && y_str <= width * 2u + 512u) {
            /* VIDEO0 (dji_media_server): live DJI O4 Air Unit camera feed (NV12/NV21) */
            n3_dji_tap_shm_t *vshm = __atomic_load_n(&g_tap_vshm, __ATOMIC_ACQUIRE);
            if (vshm && (fmt == 2u || fmt == 3u || nplanes == 2u)) {
                const uint8_t *va = (const uint8_t *)n3_dji_tap_map_ion(ion_mem, now);
                if (va) {
                    if (uv_str < width || uv_str > width * 2u + 512u) uv_str = y_str;
                    size_t calc_uv = (size_t)y_str * (size_t)height;
                    size_t uvo = (size_t)y_off + calc_uv;
                    if (uv_off >= y_off + calc_uv && uv_off <= y_off + (size_t)y_str * (size_t)(height + 128u))
                        uvo = (size_t)uv_off;
                    else if (p0_len >= calc_uv && p0_len <= (size_t)y_str * (size_t)(height + 128u))
                        uvo = (size_t)y_off + (size_t)p0_len;

                    uint32_t next_slot = (vshm->active_slot + 1u) & 1u;
                    n3_dji_tap_downsample_nv12_ex(va + y_off, va + uvo, width, height,
                                                  y_str, uv_str, (fmt == 3u), &vshm->slot[next_slot]);
                    vshm->ts_us = now;
                    vshm->source_mode = N3_DJI_SRC_O4;
                    vshm->src_w = width;
                    vshm->src_h = height;
                    __atomic_store_n(&vshm->active_slot, next_slot, __ATOMIC_RELEASE);
                    __atomic_fetch_add(&vshm->commit_seq, 1u, __ATOMIC_RELEASE);
                    g_tap_last_pub_us = now;
                    did_copy = 1;
                }
            }
        }
    }

    if (did_copy) {
        uint64_t dt = n3_tap_mono_us() - now;
        if (dt > 5000ULL) {
            /* Back off automatically if ION/CPU bus is busy so OMXLiveCompDisp never stalls */
            g_tap_dyn_interval_us = 120000ULL;
        } else if (g_tap_dyn_interval_us > base_interval) {
            g_tap_dyn_interval_us = (g_tap_dyn_interval_us > 10000ULL) ? (g_tap_dyn_interval_us - 10000ULL) : base_interval;
        }
    }

    pthread_mutex_unlock(&g_tap_lock);
    return rc;
}

#endif /* N3_DJI_TAP_ENABLE_HOOK */

#endif /* N3_DJI_TAP_HEADER */
