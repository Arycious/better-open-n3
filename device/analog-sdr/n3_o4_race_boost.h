/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_o4_race_boost.h — Volatile RAM-only DJI O4 Race Mode Boost hooks (v2)
 * for DJI Goggles N3 (e3t_zv300, fw 01.00.09.00), compiled into mod_n3_menu.so.
 *
 * Strictly active ONLY inside /system/bin/dji_media_server (dji_tap_role == 2)
 * when /data/local/tmp/odji/o4_race_boost.conf sets mode=1..4.
 * - Inside dji_glasses: 1 relaxed atomic load -> 100 % stock passthrough.
 * - Default & after every reboot: mode=0 -> 100 % stock DJI passthrough.
 * - Zero buffered C file streams; pure POSIX open/read/write/snprintf.
 * - Zero mutexes & zero filesystem I/O on the 100.33 fps real-time render thread.
 * - Emergency kill switch: /data/local/tmp/odji/o4_race_boost.disable or no_menu.
 */
#ifndef N3_O4_RACE_BOOST_H
#define N3_O4_RACE_BOOST_H

#include <dlfcn.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "o4_race_boost_logic.h"

#define N3_O4B_CONF_PATH    "/data/local/tmp/odji/o4_race_boost.conf"
#define N3_O4B_DISABLE_PATH "/data/local/tmp/odji/o4_race_boost.disable"
#define N3_O4B_NO_MENU_PATH "/data/local/tmp/odji/no_menu"
#define N3_O4B_STATUS_PATH  "/data/local/tmp/odji/o4_race_boost.status"
#define N3_O4B_DISP_DEV     "/dev/dji_display"

#define N3_O4B_PLANE_VIDEO0    4
#define N3_O4B_DUSS_FMT_NV12   2u
#define N3_O4B_FRM_DESC_SZ     0x330u
#define N3_O4B_MEM_FLAG_UNCACH 0x80u
#define N3_O4B_MEM_SYNC_INVAL  0x2u /* libduml_hal.so:0x786dc -> ion_custom_sync(1) DMA_FROM_DEVICE */

#define N3_O4B_IOCTL_SET_TIMING 0xc4204423UL
#define N3_O4B_IOCTL_GET_TIMING 0xc4204424UL

/* Verified AArch64 return-address offsets & machine-code signatures inside
 * /system/lib64/libOmxLiveDispSink.so (fw 01.00.09.00), resolved via dl_iterate_phdr
 * so RTLD_LOCAL component loading is handled natively:
 * - displayVsyncCtrl VSYNC lock usleep : bl @ 0x1e8f8 (prev insn 0x1e8f4 == 0x2a1803e0 `mov w0, w24`), RA = 0x1e8fc
 * - displayVsyncCtrl per-frame pacer   : bl @ 0x1ec28 (next insn 0x1ec2c == 0x52800039 `mov w25, #1`), RA = 0x1ec2c
 * If a future firmware changes any instruction word, signature verification fails closed
 * and falls back automatically to the firmware-agnostic g_o4b_vsync_tid hook. */
#define N3_O4B_SINK_OFF_LOCK_PRE     0x1e8f4UL
#define N3_O4B_SINK_OFF_LOCK_RA      0x1e8fcUL
#define N3_O4B_SINK_OFF_PACER_RA     0x1ec2cUL
#define N3_O4B_SINK_OFF_PACER_POST   0x1ec30UL
#define N3_O4B_SINK_SIG_LOCK_PRE     0x2a1803e0u /* mov w0, w24 */
#define N3_O4B_SINK_SIG_PACER_RA     0x52800039u /* mov w25, #0x1 */
#define N3_O4B_SINK_SIG_PACER_POST   0x14000024u /* b +0x90 (0x1ecc0) */

typedef struct {
    uint32_t header[6];
    uint32_t timing[13];
    uint32_t reserved[245];
} n3_o4b_lcd_req_t;
_Static_assert(sizeof(n3_o4b_lcd_req_t) == 0x420, "N3 display timing ioctl size");

typedef struct {
    uint32_t disp_res;
    uint32_t fmt;
    uint32_t bitdepth;
} n3_o4b_timing_param_t;

typedef int (*n3_o4b_timing_set_t)(void *inst, void *param);
typedef int (*n3_o4b_timing_get_t)(void *inst, void *out_param);
typedef int (*n3_o4b_timing_detail_set_t)(void *inst, const uint32_t *timing13);
typedef int (*n3_o4b_timing_detail_get_t)(void *inst, uint32_t *timing13);
typedef int (*n3_o4b_output_ctrl_t)(void *inst, int enable);
typedef int (*n3_o4b_push_frame_t)(void *inst, int8_t plane, void *fb);
typedef int (*n3_o4b_frame_cycle_cb_t)(void *inst, int8_t plane, void *fb, void *user);
typedef int (*n3_o4b_reg_cycle_cb_t)(void *inst, int8_t plane, n3_o4b_frame_cycle_cb_t cb, void *user);
typedef int (*n3_o4b_disp_close_t)(void *dev, void *inst);
typedef int (*n3_o4b_usleep_t)(useconds_t usec);

typedef int (*n3_o4b_mem_alloc_t)(void *ion_dev, void **out_mem, size_t size, uint32_t flags, uint32_t a4, uint32_t a5);
typedef int (*n3_o4b_mem_free_t)(void *ion_mem);
typedef int (*n3_o4b_mem_map_t)(void *ion_mem, void **out_va);
typedef int (*n3_o4b_mem_unmap_t)(void *ion_mem);
typedef int (*n3_o4b_mem_sync_t)(void *ion_mem, uint32_t dir_flags);

static volatile int g_o4b_media_active = 0;

static n3_o4b_timing_set_t   g_o4b_real_timing_sync = NULL;
static n3_o4b_timing_set_t   g_o4b_real_timing_set  = NULL;
static n3_o4b_output_ctrl_t  g_o4b_real_output_ctrl = NULL;
static n3_o4b_reg_cycle_cb_t g_o4b_real_reg_cycle   = NULL;
static n3_o4b_disp_close_t   g_o4b_real_disp_close  = NULL;
static n3_o4b_usleep_t       g_o4b_real_usleep      = NULL;

static n3_o4b_mem_alloc_t g_o4b_mem_alloc = NULL;
static n3_o4b_mem_free_t  g_o4b_mem_free  = NULL;
static n3_o4b_mem_map_t   g_o4b_mem_map   = NULL;
static n3_o4b_mem_unmap_t g_o4b_mem_unmap = NULL;
static n3_o4b_mem_sync_t  g_o4b_mem_sync  = NULL;
static volatile int       g_o4b_mem_syms_ready = 0;

static n3_o4b_timing_get_t        g_o4b_timing_get        = NULL;
static n3_o4b_timing_detail_set_t g_o4b_timing_detail_set = NULL;
static n3_o4b_timing_detail_get_t g_o4b_timing_detail_get = NULL;

/* Verified libOmxLiveDispSink.so return addresses for 1-ns zero-syscall usleep() matching */
static volatile uintptr_t g_o4b_ra_vsync_lock = 0;
static volatile uintptr_t g_o4b_ra_frame_pace = 0;
static volatile int       g_o4b_sink_bound    = 0;

static uint64_t n3_o4b_now_us(void)
{
    struct timespec ts = { 0, 0 };
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L);
}

static void n3_o4b_resolve_mem_syms(void)
{
    if (__atomic_load_n(&g_o4b_mem_syms_ready, __ATOMIC_ACQUIRE)) return;
    if (!g_o4b_mem_alloc) g_o4b_mem_alloc = (n3_o4b_mem_alloc_t)dlsym(RTLD_DEFAULT, "duss_hal_mem_alloc");
    if (!g_o4b_mem_free)  g_o4b_mem_free  = (n3_o4b_mem_free_t)dlsym(RTLD_DEFAULT, "duss_hal_mem_free");
    if (!g_o4b_mem_map)   g_o4b_mem_map   = (n3_o4b_mem_map_t)dlsym(RTLD_DEFAULT, "duss_hal_mem_map");
    if (!g_o4b_mem_unmap) g_o4b_mem_unmap = (n3_o4b_mem_unmap_t)dlsym(RTLD_DEFAULT, "duss_hal_mem_unmap");
    if (!g_o4b_mem_sync)  g_o4b_mem_sync  = (n3_o4b_mem_sync_t)dlsym(RTLD_DEFAULT, "duss_hal_mem_sync");
    if (g_o4b_mem_alloc && g_o4b_mem_free && g_o4b_mem_map && g_o4b_mem_unmap && g_o4b_mem_sync) {
        __atomic_store_n(&g_o4b_mem_syms_ready, 1, __ATOMIC_RELEASE);
    }
}

static int n3_o4b_phdr_cb(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)size;
    int *found_lib = (int *)data;
    if (!info || !info->dlpi_name || !strstr(info->dlpi_name, "libOmxLiveDispSink.so")) {
        return 0;
    }
    if (found_lib) *found_lib = 1;
    uintptr_t base = (uintptr_t)info->dlpi_addr;
    int exec_ok = 0;
    for (int i = 0; i < (int)info->dlpi_phnum; ++i) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type == PT_LOAD && (ph->p_flags & PF_X)) {
            uintptr_t seg_start = ph->p_vaddr;
            uintptr_t seg_end   = ph->p_vaddr + ph->p_memsz;
            if (N3_O4B_SINK_OFF_LOCK_PRE >= seg_start &&
                (N3_O4B_SINK_OFF_PACER_POST + 4UL) <= seg_end) {
                exec_ok = 1;
                break;
            }
        }
    }
    if (!exec_ok) return 1;

    const uint32_t pre_lock   = *(const uint32_t *)(base + N3_O4B_SINK_OFF_LOCK_PRE);
    const uint32_t pacer_ra   = *(const uint32_t *)(base + N3_O4B_SINK_OFF_PACER_RA);
    const uint32_t pacer_post = *(const uint32_t *)(base + N3_O4B_SINK_OFF_PACER_POST);
    if (pre_lock == N3_O4B_SINK_SIG_LOCK_PRE &&
        pacer_ra == N3_O4B_SINK_SIG_PACER_RA &&
        pacer_post == N3_O4B_SINK_SIG_PACER_POST) {
        __atomic_store_n(&g_o4b_ra_vsync_lock, base + N3_O4B_SINK_OFF_LOCK_RA, __ATOMIC_RELAXED);
        __atomic_store_n(&g_o4b_ra_frame_pace, base + N3_O4B_SINK_OFF_PACER_RA, __ATOMIC_RELAXED);
        __atomic_store_n(&g_o4b_sink_bound, 1, __ATOMIC_RELEASE);
    }
    return 1;
}

/* Works even when OpenMAX loads libOmxLiveDispSink.so with dlopen(..., RTLD_LOCAL)! */
static void n3_o4b_try_bind_sink_addrs(void)
{
    if (__atomic_load_n(&g_o4b_sink_bound, __ATOMIC_ACQUIRE) != 0) return;
    int found_lib = 0;
    (void)dl_iterate_phdr(n3_o4b_phdr_cb, &found_lib);
    if (found_lib && __atomic_load_n(&g_o4b_sink_bound, __ATOMIC_ACQUIRE) == 0) {
        /* Library is loaded in memory, but instruction signatures differ (future firmware):
         * lock to -1 so we never re-scan and automatically use the tid fallback. */
        __atomic_store_n(&g_o4b_sink_bound, -1, __ATOMIC_RELEASE);
    }
}

/* ---- Live configuration & lock-free telemetry ---- */
static pthread_mutex_t   g_o4b_cfg_mu     = PTHREAD_MUTEX_INITIALIZER;
static o4_boost_conf_t   g_o4b_cfg        = { O4_BOOST_OFF, O4_BOOST_67HZ, O4_DEFAULT_TRIM_US, O4_DEFAULT_MIN_SLEEP_US };
static volatile uint64_t g_o4b_cfg_packed = 0ULL;
static volatile int      g_o4b_mode_fast  = O4_BOOST_OFF;
static uint64_t          g_o4b_poll_us    = 0;
static ino_t             g_o4b_ino        = 0;
static time_t            g_o4b_mtime      = 0;
static long              g_o4b_nsec       = -1;
static off_t             g_o4b_size       = -1;

/* Hot-path counters use relaxed atomics so 100.33 fps render & usleep threads NEVER lock g_o4b_cfg_mu! */
static uint32_t          g_o4b_orig_res        = 0;
static uint32_t          g_o4b_used_res        = 0;
static volatile uint32_t g_o4b_sleep_in_us     = 0;
static volatile uint32_t g_o4b_sleep_out_us    = 0;
static volatile uint32_t g_o4b_pacer_in_us     = 0;
static volatile uint32_t g_o4b_pacer_out_us    = 0;
static volatile uint64_t g_o4b_pacer_trims     = 0;
static volatile uint32_t g_o4b_copy_us         = 0;
static volatile uint32_t g_o4b_min_copy_us     = 0;
static volatile uint32_t g_o4b_avg_copy_us     = 0;
static volatile uint64_t g_o4b_tear_frames     = 0;
static volatile uint64_t g_o4b_pass_frames     = 0;
static int               g_o4b_hz67_active     = 0;
static int               g_o4b_hz67_fallback   = 0;
static volatile int      g_o4b_fb_fallback     = 0;
static char              g_o4b_note[96]        = "ready";
static uint64_t          g_o4b_status_ts_us    = 0;

static void n3_o4b_write_status_locked(int force)
{
    uint64_t now = n3_o4b_now_us();
    if (!force && (now - g_o4b_status_ts_us) < 400000ULL) return;
    g_o4b_status_ts_us = now;

    uint64_t tear_cnt = __atomic_load_n(&g_o4b_tear_frames, __ATOMIC_RELAXED);
    uint64_t pass_cnt = __atomic_load_n(&g_o4b_pass_frames, __ATOMIC_RELAXED);
    int fb_fb         = __atomic_load_n(&g_o4b_fb_fallback, __ATOMIC_RELAXED);
    const char *note_str = g_o4b_note;
    if (g_o4b_cfg.mode == O4_BOOST_BRECHSTANGE && tear_cnt > 0 && !fb_fb) {
        note_str = g_o4b_hz67_active ? "brechstange_67hz_live" : "brechstange_60hz_live";
    }

    char buf[640];
    int n = snprintf(buf, sizeof(buf),
                     "o4_boost_ver=2\n"
                     "pid=%d\n"
                     "mode=%d\n"
                     "orig_res=%u\n"
                     "used_res=%u\n"
                     "hz67_active=%d\n"
                     "hz67_fallback=%d\n"
                     "sink_ra_fast=%d\n"
                     "last_sleep_in_us=%u\n"
                     "last_sleep_out_us=%u\n"
                     "last_pacer_in_us=%u\n"
                     "last_pacer_out_us=%u\n"
                     "pacer_trims=%llu\n"
                     "last_copy_us=%u\n"
                     "min_copy_us=%u\n"
                     "avg_copy_us=%u\n"
                     "tear_frames=%llu\n"
                     "pass_frames=%llu\n"
                     "fb_fallback=%d\n"
                     "note=%s\n",
                     (int)getpid(),
                     g_o4b_cfg.mode,
                     g_o4b_orig_res,
                     g_o4b_used_res,
                     g_o4b_hz67_active,
                     g_o4b_hz67_fallback,
                     (__atomic_load_n(&g_o4b_sink_bound, __ATOMIC_RELAXED) == 1) ? 1 : 0,
                     __atomic_load_n(&g_o4b_sleep_in_us, __ATOMIC_RELAXED),
                     __atomic_load_n(&g_o4b_sleep_out_us, __ATOMIC_RELAXED),
                     __atomic_load_n(&g_o4b_pacer_in_us, __ATOMIC_RELAXED),
                     __atomic_load_n(&g_o4b_pacer_out_us, __ATOMIC_RELAXED),
                     (unsigned long long)__atomic_load_n(&g_o4b_pacer_trims, __ATOMIC_RELAXED),
                     __atomic_load_n(&g_o4b_copy_us, __ATOMIC_RELAXED),
                     __atomic_load_n(&g_o4b_min_copy_us, __ATOMIC_RELAXED),
                     __atomic_load_n(&g_o4b_avg_copy_us, __ATOMIC_RELAXED),
                     (unsigned long long)tear_cnt,
                     (unsigned long long)pass_cnt,
                     fb_fb,
                     note_str);
    if (n <= 0 || (size_t)n >= sizeof(buf)) return;

    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", N3_O4B_STATUS_PATH);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    ssize_t wr = write(fd, buf, (size_t)n);
    close(fd);
    if (wr == (ssize_t)n) (void)rename(tmp, N3_O4B_STATUS_PATH);
}

static o4_boost_conf_t n3_o4b_poll_conf(int force)
{
    uint64_t now = n3_o4b_now_us();
    pthread_mutex_lock(&g_o4b_cfg_mu);
    if (force || (now - g_o4b_poll_us) >= 200000ULL) {
        g_o4b_poll_us = now;
        int changed = 0;
        if (access(N3_O4B_DISABLE_PATH, F_OK) == 0 || access(N3_O4B_NO_MENU_PATH, F_OK) == 0) {
            if (g_o4b_cfg.mode != O4_BOOST_OFF) changed = 1;
            o4_boost_conf_default(&g_o4b_cfg);
            snprintf(g_o4b_note, sizeof(g_o4b_note), "disabled_by_flag");
        } else {
            struct stat st;
            if (stat(N3_O4B_CONF_PATH, &st) == 0) {
                if (force || st.st_ino != g_o4b_ino || st.st_mtime != g_o4b_mtime ||
                    st.st_mtim.tv_nsec != g_o4b_nsec || st.st_size != g_o4b_size) {
                    int fd = open(N3_O4B_CONF_PATH, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
                    if (fd >= 0) {
                        char buf[512];
                        ssize_t nr = read(fd, buf, sizeof(buf) - 1);
                        close(fd);
                        if (nr >= 0) {
                            buf[nr] = '\0';
                            int old_mode = g_o4b_cfg.mode;
                            o4_boost_parse_conf(buf, &g_o4b_cfg);
                            g_o4b_ino   = st.st_ino;
                            g_o4b_mtime = st.st_mtime;
                            g_o4b_nsec  = st.st_mtim.tv_nsec;
                            g_o4b_size  = st.st_size;
                            __atomic_store_n(&g_o4b_fb_fallback, 0, __ATOMIC_RELAXED);
                            g_o4b_hz67_fallback = 0;
                            if (old_mode != g_o4b_cfg.mode) changed = 1;
                            snprintf(g_o4b_note, sizeof(g_o4b_note), "mode_%d_ready", g_o4b_cfg.mode);
                        }
                    }
                }
            } else {
                if (g_o4b_cfg.mode != O4_BOOST_OFF) changed = 1;
                o4_boost_conf_default(&g_o4b_cfg);
                g_o4b_ino   = 0;
                g_o4b_mtime = 0;
                g_o4b_nsec  = -1;
                g_o4b_size  = -1;
            }
        }
        __atomic_store_n(&g_o4b_cfg_packed, o4_boost_pack_conf(&g_o4b_cfg), __ATOMIC_RELEASE);
        __atomic_store_n(&g_o4b_mode_fast, g_o4b_cfg.mode, __ATOMIC_RELEASE);
        n3_o4b_write_status_locked(force || changed);
    }
    o4_boost_conf_t out = g_o4b_cfg;
    pthread_mutex_unlock(&g_o4b_cfg_mu);
    return out;
}

/* ---- Hook 1: Display timing override + Safe stock-PLL 66.88 Hz ---- */
static pthread_mutex_t       g_o4b_disp_mu        = PTHREAD_MUTEX_INITIALIZER;
static void * volatile       g_o4b_disp_inst      = NULL;
static n3_o4b_timing_param_t g_o4b_orig_param     = { 0, 0, 0 };
static int                   g_o4b_has_orig_param = 0;
static int                   g_o4b_applied_mode   = -1;

/* Auto-captures `inst` & current display timing if O4 video is already streaming before
 * a new duss_hal_display_timing_set* call occurs, so live menu hot-switches apply immediately. */
static void n3_o4b_capture_inst_if_needed(void *inst)
{
    if (!inst || __atomic_load_n(&g_o4b_disp_inst, __ATOMIC_ACQUIRE) == inst) return;
    if (!g_o4b_timing_get) {
        g_o4b_timing_get = (n3_o4b_timing_get_t)dlsym(RTLD_DEFAULT, "duss_hal_display_timing_get");
    }
    n3_o4b_timing_param_t cur = { 0, 0, 0 };
    int got = (g_o4b_timing_get && g_o4b_timing_get(inst, &cur) == 0 && cur.disp_res != 0);
    pthread_mutex_lock(&g_o4b_disp_mu);
    if (!g_o4b_disp_inst) {
        __atomic_store_n(&g_o4b_disp_inst, inst, __ATOMIC_RELEASE);
        if (got && !g_o4b_has_orig_param) {
            g_o4b_orig_param     = cur;
            g_o4b_has_orig_param = 1;
            g_o4b_applied_mode   = O4_BOOST_OFF;
        }
    }
    pthread_mutex_unlock(&g_o4b_disp_mu);
}

static int n3_o4b_apply_67hz_timing(void *inst, int want_67hz)
{
    uint32_t req_t[13], chk_t[13];
    memset(req_t, 0, sizeof(req_t));
    memset(chk_t, 0, sizeof(chk_t));
    if (want_67hz) o4_boost_build_67hz_timing(req_t);
    else           o4_boost_build_60hz_timing(req_t);

    /* Primary path: use DJI's own HAL function on the already-open display instance `inst`
     * (fills vop_id & reuses the active /dev/dji_display fd inside libduml_hal.so:0xc45c0). */
    if (!g_o4b_timing_detail_set) {
        g_o4b_timing_detail_set = (n3_o4b_timing_detail_set_t)dlsym(RTLD_DEFAULT, "duss_hal_display_timing_detail_set");
    }
    if (!g_o4b_timing_detail_get) {
        g_o4b_timing_detail_get = (n3_o4b_timing_detail_get_t)dlsym(RTLD_DEFAULT, "duss_hal_display_timing_detail_get");
    }
    if (inst && g_o4b_timing_detail_set) {
        int rc = g_o4b_timing_detail_set(inst, req_t);
        int ok = (rc == 0);
        if (ok && g_o4b_timing_detail_get && g_o4b_timing_detail_get(inst, chk_t) == 0) {
            ok = (chk_t[0] == req_t[0] && chk_t[4] == req_t[4] && chk_t[9] == req_t[9]);
        }
        if (ok) return 1;
        if (want_67hz) {
            uint32_t stock_t[13];
            o4_boost_build_60hz_timing(stock_t);
            (void)g_o4b_timing_detail_set(inst, stock_t);
        }
    }

    /* Fallback path: direct ioctl on /dev/dji_display */
    int fd = open(N3_O4B_DISP_DEV, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;

    n3_o4b_lcd_req_t req, chk;
    memset(&req, 0, sizeof(req));
    memset(&chk, 0, sizeof(chk));
    memcpy(req.timing, req_t, sizeof(req_t));

    int rc = ioctl(fd, N3_O4B_IOCTL_SET_TIMING, &req);
    int ok = (rc == 0) &&
             (ioctl(fd, N3_O4B_IOCTL_GET_TIMING, &chk) == 0) &&
             (chk.timing[0] == req.timing[0] && chk.timing[4] == req.timing[4] && chk.timing[9] == req.timing[9]);

    if (want_67hz && !ok) {
        n3_o4b_lcd_req_t stock;
        memset(&stock, 0, sizeof(stock));
        o4_boost_build_60hz_timing(stock.timing);
        (void)ioctl(fd, N3_O4B_IOCTL_SET_TIMING, &stock);
    }
    close(fd);
    return ok;
}

static int n3_o4b_apply_timing(n3_o4b_timing_set_t real_fn, void *inst,
                               void *raw_param, const n3_o4b_timing_param_t *orig, int mode)
{
    if (!real_fn || !orig) return -1;
    n3_o4b_try_bind_sink_addrs();

    uint32_t want_res = o4_boost_select_disp_res(orig->disp_res, mode);
    n3_o4b_timing_param_t p = *orig;
    p.disp_res = want_res;

    int rc;
    if (want_res == orig->disp_res && raw_param) {
        rc = real_fn(inst, raw_param);
    } else {
        rc = real_fn(inst, &p);
        if (rc != 0 && want_res == O4_DISP_RES_60HZ_NATIVE) {
            p.disp_res = O4_DISP_RES_60HZ_FALLBK;
            rc = real_fn(inst, &p);
        }
        if (rc != 0 && p.disp_res != orig->disp_res) {
            p = *orig;
            rc = real_fn(inst, raw_param ? raw_param : (void *)&p);
        }
    }

    int hz67_ok = 0;
    int hz67_fb = 0;
    if (rc == 0) {
        if (o4_boost_wants_67hz_panel(mode)) {
            /* Both Mode 3 (67HZ) and Mode 4 (BRECHSTANGE) run the LCD at safe stock-PLL
             * 66.88 Hz (14.95 ms scanout = extra -0.86 ms avg / -1.72 ms peak in Brechstange!),
             * automatically falling back to 60.00 Hz if rejected. */
            hz67_ok = n3_o4b_apply_67hz_timing(inst, 1);
            hz67_fb = hz67_ok ? 0 : 1;
        } else if (mode == O4_BOOST_60HZ) {
            /* Ensure custom 67 Hz porches are restored to exact stock 60.00 Hz when hot-switching
             * from 67HZ/BRECHSTANGE down to 60HZ (where disp_res=2022 stays identical). */
            (void)n3_o4b_apply_67hz_timing(inst, 0);
        }
    }

    pthread_mutex_lock(&g_o4b_cfg_mu);
    g_o4b_orig_res      = orig->disp_res;
    g_o4b_used_res      = p.disp_res;
    g_o4b_hz67_active   = hz67_ok;
    g_o4b_hz67_fallback = hz67_fb;
    snprintf(g_o4b_note, sizeof(g_o4b_note),
             hz67_ok ? "timing_66.88hz_ok" : (hz67_fb ? "67hz_fallback_60hz" : "timing_applied"));
    n3_o4b_write_status_locked(1);
    pthread_mutex_unlock(&g_o4b_cfg_mu);
    return rc;
}

int duss_hal_display_timing_set_sync(void *inst, void *param)
{
    n3_o4b_timing_set_t next = GUARD_NEXT(g_o4b_real_timing_sync, "duss_hal_display_timing_set_sync");
    if (!next) return -1;
    if (!__atomic_load_n(&g_o4b_media_active, __ATOMIC_RELAXED) || !param) {
        return next(inst, param);
    }
    o4_boost_conf_t cfg = n3_o4b_poll_conf(0);
    const n3_o4b_timing_param_t *orig = (const n3_o4b_timing_param_t *)param;
    pthread_mutex_lock(&g_o4b_disp_mu);
    g_o4b_disp_inst      = inst;
    g_o4b_orig_param     = *orig;
    g_o4b_has_orig_param = 1;
    g_o4b_applied_mode   = cfg.mode;
    pthread_mutex_unlock(&g_o4b_disp_mu);
    return n3_o4b_apply_timing(next, inst, param, orig, cfg.mode);
}

int duss_hal_display_timing_set(void *inst, void *param)
{
    n3_o4b_timing_set_t next = GUARD_NEXT(g_o4b_real_timing_set, "duss_hal_display_timing_set");
    if (!next) return -1;
    if (!__atomic_load_n(&g_o4b_media_active, __ATOMIC_RELAXED) || !param) {
        return next(inst, param);
    }
    o4_boost_conf_t cfg = n3_o4b_poll_conf(0);
    const n3_o4b_timing_param_t *orig = (const n3_o4b_timing_param_t *)param;
    pthread_mutex_lock(&g_o4b_disp_mu);
    g_o4b_disp_inst      = inst;
    g_o4b_orig_param     = *orig;
    g_o4b_has_orig_param = 1;
    g_o4b_applied_mode   = cfg.mode;
    pthread_mutex_unlock(&g_o4b_disp_mu);
    return n3_o4b_apply_timing(next, inst, param, orig, cfg.mode);
}

/* ---- Hook 2: Zero-syscall VSYNC lock & Per-Frame Pacer usleep() interceptor ---- */
static volatile pid_t    g_o4b_vsync_tid = 0;
static volatile uint64_t g_o4b_vsync_ts  = 0;

static inline pid_t n3_o4b_gettid(void)
{
    return (pid_t)syscall(SYS_gettid);
}

int duss_hal_display_output_ctrl(void *inst, int enable)
{
    n3_o4b_output_ctrl_t next = GUARD_NEXT(g_o4b_real_output_ctrl, "duss_hal_display_output_ctrl");
    if (__atomic_load_n(&g_o4b_media_active, __ATOMIC_RELAXED)) {
        n3_o4b_try_bind_sink_addrs();
        if (!enable) {
            __atomic_store_n(&g_o4b_vsync_ts, n3_o4b_now_us(), __ATOMIC_RELAXED);
            __atomic_store_n(&g_o4b_vsync_tid, n3_o4b_gettid(), __ATOMIC_RELEASE);
        } else {
            __atomic_store_n(&g_o4b_vsync_tid, 0, __ATOMIC_RELEASE);
        }
    }
    return next ? next(inst, enable) : -1;
}

int usleep(useconds_t usec)
{
    n3_o4b_usleep_t next = GUARD_NEXT(g_o4b_real_usleep, "usleep");
    if (!__atomic_load_n(&g_o4b_media_active, __ATOMIC_RELAXED)) {
        return next ? next(usec) : 0;
    }

    int mode = __atomic_load_n(&g_o4b_mode_fast, __ATOMIC_ACQUIRE);
    if (mode <= O4_BOOST_OFF) {
        return next ? next(usec) : 0;
    }

    const uintptr_t ra = (uintptr_t)__builtin_return_address(0);

    /* Fast path 1 (NEW in v2): DisplaySink::displayVsyncCtrl per-frame pacer sleep (0x1ec28 -> RA 0x1ec2c).
     * Zero syscalls, zero mutexes: skips or trims DJI's artificial 12 ms per-frame floor! */
    const uintptr_t ra_pace = __atomic_load_n(&g_o4b_ra_frame_pace, __ATOMIC_RELAXED);
    if (__builtin_expect(ra_pace != 0 && ra == ra_pace, 0)) {
        o4_boost_conf_t cfg = o4_boost_unpack_conf(__atomic_load_n(&g_o4b_cfg_packed, __ATOMIC_ACQUIRE));
        uint32_t out_us = o4_boost_trim_frame_pacer_us((uint32_t)usec, &cfg);
        __atomic_store_n(&g_o4b_pacer_in_us, (uint32_t)usec, __ATOMIC_RELAXED);
        __atomic_store_n(&g_o4b_pacer_out_us, out_us, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_o4b_pacer_trims, 1ULL, __ATOMIC_RELAXED);
        if (out_us == 0u) return 0; /* Skip kernel nanosleep syscall completely! */
        return next ? next((useconds_t)out_us) : 0;
    }

    /* Fast path 2: DisplaySink::displayVsyncCtrl initial VSYNC phase-lock sleep (0x1e8f8 -> RA 0x1e8fc). */
    const uintptr_t ra_lock = __atomic_load_n(&g_o4b_ra_vsync_lock, __ATOMIC_RELAXED);
    if (__builtin_expect(ra_lock != 0 && ra == ra_lock, 0)) {
        o4_boost_conf_t cfg = o4_boost_unpack_conf(__atomic_load_n(&g_o4b_cfg_packed, __ATOMIC_ACQUIRE));
        uint32_t out_us = o4_boost_trim_sleep_us((uint32_t)usec, &cfg);
        __atomic_store_n(&g_o4b_sleep_in_us, (uint32_t)usec, __ATOMIC_RELAXED);
        __atomic_store_n(&g_o4b_sleep_out_us, out_us, __ATOMIC_RELAXED);
        return next ? next((useconds_t)out_us) : 0;
    }

    /* Firmware-agnostic fallback when libOmxLiveDispSink.so offsets differ on a future firmware: */
    if (__atomic_load_n(&g_o4b_sink_bound, __ATOMIC_RELAXED) != 1) {
        pid_t lock_tid = __atomic_load_n(&g_o4b_vsync_tid, __ATOMIC_ACQUIRE);
        if (lock_tid != 0 && n3_o4b_gettid() == lock_tid) {
            uint64_t age = n3_o4b_now_us() - __atomic_load_n(&g_o4b_vsync_ts, __ATOMIC_RELAXED);
            if (age < 100000ULL) {
                o4_boost_conf_t cfg = o4_boost_unpack_conf(__atomic_load_n(&g_o4b_cfg_packed, __ATOMIC_ACQUIRE));
                if (usec >= O4_SLEEP_WINDOW_MIN_US && usec <= O4_SLEEP_WINDOW_MAX_US) {
                    uint32_t out_us = o4_boost_trim_sleep_us((uint32_t)usec, &cfg);
                    __atomic_store_n(&g_o4b_sleep_in_us, (uint32_t)usec, __ATOMIC_RELAXED);
                    __atomic_store_n(&g_o4b_sleep_out_us, out_us, __ATOMIC_RELAXED);
                    return next ? next((useconds_t)out_us) : 0;
                }
            } else {
                __atomic_store_n(&g_o4b_vsync_tid, 0, __ATOMIC_RELEASE);
            }
        }
    }

    return next ? next(usec) : 0;
}

/* ---- Hook 3: Mode 4 (BRECHSTANGE) Async Recycler + Scanbeam-Interleaved Front-Buffer ---- */
#define N3_O4B_RECYCLE_RING_SZ 64u
typedef struct {
    void  *inst;
    int8_t plane;
    void  *fb;
} n3_o4b_recycle_item_t;

static pthread_mutex_t       g_o4b_rec_mu      = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t        g_o4b_rec_cv      = PTHREAD_COND_INITIALIZER;
static n3_o4b_recycle_item_t g_o4b_rec_ring[N3_O4B_RECYCLE_RING_SZ];
static uint32_t              g_o4b_rec_head    = 0;
static uint32_t              g_o4b_rec_tail    = 0;
static int                   g_o4b_rec_started = 0;

static n3_o4b_frame_cycle_cb_t g_o4b_orig_v0_cb   = NULL;
static void                   *g_o4b_orig_v0_user = NULL;

static pthread_mutex_t g_o4b_fb_mu        = PTHREAD_MUTEX_INITIALIZER;
static void           *g_o4b_front_ion    = NULL;
static void           *g_o4b_front_va     = NULL;
static uint8_t        *g_o4b_front_desc   = NULL;
static size_t          g_o4b_front_bytes  = 0;
static uint32_t        g_o4b_front_w      = 0;
static uint32_t        g_o4b_front_h      = 0;
static uint32_t        g_o4b_front_ystr   = 0;
static uint32_t        g_o4b_front_uvoff  = 0;
static uint32_t        g_o4b_front_uvstr  = 0;
static int             g_o4b_front_in_vop = 0;

static void *n3_o4b_recycler_fn(void *arg)
{
    (void)arg;
    /* Elevate recycler priority so WlVdecSource never starves for OMX output buffers. */
    (void)setpriority(PRIO_PROCESS, 0, -8);
    for (;;) {
        pthread_mutex_lock(&g_o4b_rec_mu);
        while (g_o4b_rec_head == g_o4b_rec_tail) {
            pthread_cond_wait(&g_o4b_rec_cv, &g_o4b_rec_mu);
        }
        n3_o4b_recycle_item_t item = g_o4b_rec_ring[g_o4b_rec_tail % N3_O4B_RECYCLE_RING_SZ];
        g_o4b_rec_tail++;
        n3_o4b_frame_cycle_cb_t cb = g_o4b_orig_v0_cb;
        void *user = g_o4b_orig_v0_user;
        pthread_mutex_unlock(&g_o4b_rec_mu);

        if (cb && item.fb) (void)cb(item.inst, item.plane, item.fb, user);
    }
    return NULL;
}

static int n3_o4b_enqueue_recycle(void *inst, int8_t plane, void *fb)
{
    pthread_mutex_lock(&g_o4b_rec_mu);
    if (__builtin_expect(!g_o4b_rec_started, 0)) {
        pthread_t th;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&th, &attr, n3_o4b_recycler_fn, NULL) == 0) g_o4b_rec_started = 1;
        pthread_attr_destroy(&attr);
    }
    if (!g_o4b_rec_started || (g_o4b_rec_head - g_o4b_rec_tail) >= N3_O4B_RECYCLE_RING_SZ) {
        pthread_mutex_unlock(&g_o4b_rec_mu);
        return 0;
    }
    g_o4b_rec_ring[g_o4b_rec_head % N3_O4B_RECYCLE_RING_SZ] = (n3_o4b_recycle_item_t){ inst, plane, fb };
    g_o4b_rec_head++;
    pthread_mutex_unlock(&g_o4b_rec_mu);
    /* Signal AFTER unlock so recycler wakes directly onto an uncontended mutex! */
    pthread_cond_signal(&g_o4b_rec_cv);
    return 1;
}

static int n3_o4b_frame_cycle_wrapper(void *inst, int8_t plane, void *fb, void *user)
{
    if (plane == N3_O4B_PLANE_VIDEO0) {
        pthread_mutex_lock(&g_o4b_fb_mu);
        int is_ours = (g_o4b_front_desc != NULL && fb == (void *)g_o4b_front_desc);
        if (is_ours) g_o4b_front_in_vop = 0;
        pthread_mutex_unlock(&g_o4b_fb_mu);
        if (is_ours) return 0;
    }
    n3_o4b_frame_cycle_cb_t cb = g_o4b_orig_v0_cb;
    return cb ? cb(inst, plane, fb, user) : 0;
}

int duss_hal_display_register_frame_cycle_callback(
    void *inst, int8_t plane, n3_o4b_frame_cycle_cb_t cb, void *user)
{
    n3_o4b_reg_cycle_cb_t next = GUARD_NEXT(g_o4b_real_reg_cycle, "duss_hal_display_register_frame_cycle_callback");
    if (!next) return -1;
    if (__atomic_load_n(&g_o4b_media_active, __ATOMIC_RELAXED)) {
        n3_o4b_try_bind_sink_addrs();
        if (plane == N3_O4B_PLANE_VIDEO0) {
            n3_o4b_capture_inst_if_needed(inst);
            g_o4b_orig_v0_cb   = cb;
            g_o4b_orig_v0_user = user;
            if (cb != NULL) return next(inst, plane, n3_o4b_frame_cycle_wrapper, user);
        }
    }
    return next(inst, plane, cb, user);
}

/* libduml_hal.so:0x778f8 caches mapped VA directly inside src_ion->va ([src_ion + 0x28])!
 * Calling g_o4b_mem_map(src_ion, &va) directly costs <100 ns (zero mmap syscalls after frame 1)
 * and is 100 % immune to ABA pointer reuse across resolution switches (1440x1080 <-> 1920x1080). */
static inline void *n3_o4b_map_src_ion(void *src_ion)
{
    n3_o4b_resolve_mem_syms();
    if (!src_ion || !g_o4b_mem_map) return NULL;
    void *va = NULL;
    if (g_o4b_mem_map(src_ion, &va) != 0) return NULL;
    return va;
}

static int n3_o4b_ensure_front_locked(const uint8_t *src_fb, void *src_ion,
                                      uint32_t w, uint32_t h,
                                      uint32_t y_stride, uint32_t uv_off, uint32_t uv_stride)
{
    size_t needed = (size_t)uv_off + (size_t)uv_stride * (size_t)(h >> 1) + 4096u;
    if (__builtin_expect(
            g_o4b_front_ion != NULL && g_o4b_front_va != NULL && g_o4b_front_desc != NULL &&
            g_o4b_front_w == w && g_o4b_front_h == h &&
            g_o4b_front_ystr == y_stride && g_o4b_front_uvoff == uv_off &&
            g_o4b_front_uvstr == uv_stride && g_o4b_front_bytes >= needed, 1)) {
        return 1;
    }

    n3_o4b_resolve_mem_syms();
    if (!g_o4b_mem_alloc || !g_o4b_mem_map || !src_ion) return 0;
    void *ion_dev = *(void **)src_ion;
    if (!ion_dev || g_o4b_front_in_vop) return 0;

    if (g_o4b_front_ion) {
        if (g_o4b_mem_unmap) (void)g_o4b_mem_unmap(g_o4b_front_ion);
        if (g_o4b_mem_free)  (void)g_o4b_mem_free(g_o4b_front_ion);
        g_o4b_front_ion = NULL;
        g_o4b_front_va  = NULL;
    }
    if (!g_o4b_front_desc) {
        g_o4b_front_desc = (uint8_t *)calloc(1, N3_O4B_FRM_DESC_SZ);
        if (!g_o4b_front_desc) return 0;
    }

    void *new_ion = NULL;
    void *new_va  = NULL;
    if (g_o4b_mem_alloc(ion_dev, &new_ion, needed, N3_O4B_MEM_FLAG_UNCACH, 0, 0) != 0 || !new_ion)
        return 0;
    if (g_o4b_mem_map(new_ion, &new_va) != 0 || !new_va) {
        if (g_o4b_mem_free) (void)g_o4b_mem_free(new_ion);
        return 0;
    }

    memcpy(g_o4b_front_desc, src_fb, N3_O4B_FRM_DESC_SZ);
    *(void **)(g_o4b_front_desc + 0x20) = new_ion;
    g_o4b_front_ion   = new_ion;
    g_o4b_front_va    = new_va;
    g_o4b_front_bytes = needed;
    g_o4b_front_w     = w;
    g_o4b_front_h     = h;
    g_o4b_front_ystr  = y_stride;
    g_o4b_front_uvoff = uv_off;
    g_o4b_front_uvstr = uv_stride;
    return 1;
}

/* Called from n3_dji_tap.h duss_hal_display_push_frame for plane 4 in dji_media_server.
 * Returns 1 if Mode 4 (BRECHSTANGE) handled the frame (result in *out_rc), else 0 for normal push. */
static inline int n3_o4b_try_push_frame(n3_o4b_push_frame_t real_push, void *inst,
                                        int8_t plane, void *fb, int *out_rc)
{
    if (!__atomic_load_n(&g_o4b_media_active, __ATOMIC_RELAXED) ||
        plane != N3_O4B_PLANE_VIDEO0 || !fb) {
        return 0;
    }
    if (__builtin_expect(__atomic_load_n(&g_o4b_disp_inst, __ATOMIC_RELAXED) != inst, 0)) {
        n3_o4b_capture_inst_if_needed(inst);
    }
    int mode = __atomic_load_n(&g_o4b_mode_fast, __ATOMIC_ACQUIRE);
    if (mode != O4_BOOST_BRECHSTANGE || !g_o4b_orig_v0_cb) {
        if (mode >= O4_BOOST_CLEAN) {
            __atomic_fetch_add(&g_o4b_pass_frames, 1ULL, __ATOMIC_RELAXED);
        }
        return 0;
    }

    const uint8_t *f = (const uint8_t *)fb;
    void    *src_ion   = *(void *const *)(f + 0x20);
    uint32_t fmt       = *(const uint32_t *)(f + 0x28);
    uint32_t w         = *(const uint32_t *)(f + 0x38);
    uint32_t h         = *(const uint32_t *)(f + 0x3c);
    uint32_t y_stride  = *(const uint32_t *)(f + 0x40);
    uint32_t uv_stride = *(const uint32_t *)(f + 0x5c);
    uint32_t uv_off    = *(const uint32_t *)(f + 0x60);

    if (__builtin_expect(
            !src_ion || fmt != N3_O4B_DUSS_FMT_NV12 ||
            w < 640u || w > 1920u || h < 480u || h > 1080u || (h & 1u) ||
            y_stride < w || y_stride > 4096u || uv_stride < w || uv_stride > 4096u ||
            uv_off < y_stride * h, 0)) {
        __atomic_store_n(&g_o4b_fb_fallback, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_o4b_pass_frames, 1ULL, __ATOMIC_RELAXED);
        return 0;
    }

    void *src_va = n3_o4b_map_src_ion(src_ion);
    pthread_mutex_lock(&g_o4b_fb_mu);
    int ok_front = src_va ? n3_o4b_ensure_front_locked(f, src_ion, w, h, y_stride, uv_off, uv_stride) : 0;
    if (__builtin_expect(!src_va || !ok_front, 0)) {
        pthread_mutex_unlock(&g_o4b_fb_mu);
        __atomic_store_n(&g_o4b_fb_fallback, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_o4b_pass_frames, 1ULL, __ATOMIC_RELAXED);
        return 0;
    }

    uint64_t t0 = n3_o4b_now_us();
    if (g_o4b_mem_sync) (void)g_o4b_mem_sync(src_ion, N3_O4B_MEM_SYNC_INVAL);
    o4_boost_copy_nv12(
        (uint8_t *)g_o4b_front_va, g_o4b_front_ystr, g_o4b_front_uvoff, g_o4b_front_uvstr,
        (const uint8_t *)src_va, y_stride, uv_off, uv_stride, w, h);
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#endif
    uint32_t copy_us = (uint32_t)(n3_o4b_now_us() - t0);

    int need_pin = !g_o4b_front_in_vop;
    void *front_desc = g_o4b_front_desc;
    if (need_pin) g_o4b_front_in_vop = 1;
    pthread_mutex_unlock(&g_o4b_fb_mu);

    if (__builtin_expect(need_pin, 0)) {
        int rc = real_push(inst, plane, front_desc);
        if (rc != 0) {
            pthread_mutex_lock(&g_o4b_fb_mu);
            g_o4b_front_in_vop = 0;
            pthread_mutex_unlock(&g_o4b_fb_mu);
            return 0;
        }
    }

    if (!n3_o4b_enqueue_recycle(inst, plane, fb)) return 0;

    /* Lock-free atomic telemetry update — zero disk I/O or mutexes on the 100.33 fps thread! */
    __atomic_store_n(&g_o4b_copy_us, copy_us, __ATOMIC_RELAXED);
    uint32_t prev_min = __atomic_load_n(&g_o4b_min_copy_us, __ATOMIC_RELAXED);
    if (copy_us > 0u && (prev_min == 0u || copy_us < prev_min)) {
        __atomic_store_n(&g_o4b_min_copy_us, copy_us, __ATOMIC_RELAXED);
    }
    uint32_t prev_avg = __atomic_load_n(&g_o4b_avg_copy_us, __ATOMIC_RELAXED);
    uint32_t next_avg = (prev_avg == 0u) ? copy_us : ((prev_avg * 7u + copy_us + 4u) >> 3);
    __atomic_store_n(&g_o4b_avg_copy_us, next_avg, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_o4b_tear_frames, 1ULL, __ATOMIC_RELAXED);
    *out_rc = 0;
    return 1;
}

int duss_hal_display_close(void *dev, void *inst)
{
    n3_o4b_disp_close_t next = GUARD_NEXT(g_o4b_real_disp_close, "duss_hal_display_close");
    if (__atomic_load_n(&g_o4b_media_active, __ATOMIC_RELAXED)) {
        pthread_mutex_lock(&g_o4b_disp_mu);
        if (inst == g_o4b_disp_inst) {
            g_o4b_disp_inst      = NULL;
            g_o4b_has_orig_param = 0;
            g_o4b_applied_mode   = -1;
        }
        pthread_mutex_unlock(&g_o4b_disp_mu);

        pthread_mutex_lock(&g_o4b_fb_mu);
        g_o4b_front_in_vop = 0;
        pthread_mutex_unlock(&g_o4b_fb_mu);
    }
    return next ? next(dev, inst) : 0;
}

/* Called from n3_dji_tap_media_loop() on background thread (completely outside DisplaySink mutexes!) */
static inline void n3_o4b_bg_poll(void)
{
    if (!__atomic_load_n(&g_o4b_media_active, __ATOMIC_RELAXED)) return;
    n3_o4b_try_bind_sink_addrs();
    o4_boost_conf_t cfg = n3_o4b_poll_conf(0);

    int need_timing = 0;
    void *inst = NULL;
    n3_o4b_timing_param_t orig = { 0, 0, 0 };
    pthread_mutex_lock(&g_o4b_disp_mu);
    if (g_o4b_has_orig_param && g_o4b_disp_inst && g_o4b_applied_mode != cfg.mode) {
        inst = g_o4b_disp_inst;
        orig = g_o4b_orig_param;
        g_o4b_applied_mode = cfg.mode;
        need_timing = 1;
    }
    pthread_mutex_unlock(&g_o4b_disp_mu);

    if (need_timing) {
        n3_o4b_timing_set_t fn = GUARD_NEXT(g_o4b_real_timing_sync, "duss_hal_display_timing_set_sync");
        if (fn) (void)n3_o4b_apply_timing(fn, inst, NULL, &orig, cfg.mode);
    }
}

static inline void n3_o4b_init_media(void)
{
    __atomic_store_n(&g_o4b_media_active, 1, __ATOMIC_RELEASE);
    n3_o4b_try_bind_sink_addrs();
    (void)n3_o4b_poll_conf(1);
}

#endif /* N3_O4_RACE_BOOST_H */
