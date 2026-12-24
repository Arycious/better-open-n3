# SPDX-License-Identifier: GPL-3.0-or-later
"""The last rows of a field, with the code under test cut out of n3_analog_disp.c. After the commit three threads take them
from tail_rows. In Low Latency with NTSC the renderer scales them while the decoder draws them (tail_follow; off with
no_tail_overlap or set-tail-overlap 0; the decoder's side is test_rows_done in sdr/cvbs/test_cvbs.c)."""
from __future__ import annotations

import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1] / "device" / "analog-sdr"
DISP, DAEMON = ((ROOT / name).read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")
                for name in ("n3_analog_disp.c", "s2_sdr_daemon_n3.c"))


def _between(start: str, end: str) -> str:
    assert DISP.count(start) == 1, (DISP.count(start), start)
    at = DISP.index(start)
    return DISP[at:DISP.index(end, at)]


def _run(tmp_path: Path, code: str, *flags: str) -> None:
    gcc = shutil.which("gcc") or shutil.which("cc")
    if not gcc or sys.platform == "win32":
        pytest.skip("Host C compiler with pthreads unavailable")
    src, exe = tmp_path / "t.c", tmp_path / "t"
    src.write_text(code, encoding="utf-8")
    subprocess.run([gcc, "-std=gnu11", "-O2", *flags, "-Wall", "-Wno-unused", "-Wno-return-type", "-I", ROOT, src, "-lm", "-pthread",
                    "-o", exe], check=True, timeout=90)
    fixed = ["setarch", "-R"] if "-fsanitize=thread" in flags and shutil.which("setarch") else []  # ThreadSanitizer and new kernels' ASLR
    done = subprocess.run([*fixed, exe], timeout=300, capture_output=True, text=True)
    assert done.returncode == 0, done.stdout + done.stderr


SCALE = r"""
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#define UI_ON_TEXT(x, y, w, size, s) ((void)0)
#include "n3_conf.h"
#include "n3_ui_draw.h"
#include "n3_scale_yuv.h"
#include "n3_vsync.h"
#define DISP_H 1080
#define DISP_STRIDE 1920
#define SHM3_FMT_FIELD 1u
#define SHM3_FMT_PARITY 2u
static cubic_geometry yuv_geom[2];
static cubic_rows yuv_cache, yuv_cache_bot[2];
static void render_rows(const uint32_t *src, unsigned height, unsigned stride, const uint32_t *overlay,
                        const ui_list *ui, uint8_t *dst, int y0, int y1) { abort(); }
@OVERLAY@
@WORKERS@
@FINISH@
#define OUT (DISP_STRIDE * 1620u)
static uint32_t seed = 1;
static uint32_t rnd_of(uint32_t n) { return (n * 1664525u + 1013904223u) >> 8; }
static uint32_t rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }
/* taken[] is plain memory: a row taken twice is also a race for ThreadSanitizer. */
static pthread_barrier_t gate;
static int taken[DISP_H], bad;
static void *take(void *top)
{
    for (int n = 0; n < TAILS; n++) {
        const int first = (int)(rnd_of((uint32_t)n) % 540) * 2;
        int y0, y1;
        if (top) {
            memset(taken, 0, sizeof taken);
            __atomic_store_n(&tail_rows, (uint32_t)first | (uint32_t)DISP_H << 16, __ATOMIC_RELAXED);
        }
        pthread_barrier_wait(&gate);
        while (tail_take(!!top, &y0, &y1)) {
            if (y0 & 1 || y1 & 1 || y0 < first || y1 > DISP_H || y1 <= y0) { __atomic_store_n(&bad, 1, __ATOMIC_RELAXED); break; }
            for (int y = y0; y < y1; y++) taken[y]++;
        }
        pthread_barrier_wait(&gate);
        if (top) for (int y = 0; y < DISP_H; y++) if (taken[y] != (y >= first)) __atomic_store_n(&bad, 1, __ATOMIC_RELAXED);
    }
    return NULL;
}
int main(void)
{
    static uint8_t want[OUT], got[OUT];
    static uint32_t src[576 * 640], canvas[CANVAS_W * CANVAS_H];
    static cubic_rows one;
    static ui_list ui, none;
    const int heights[] = { 240, 288, 480, 576 };
    render_background = 1; /* this host's cores and priorities stay as they are */
    if (render_helpers_start() != 2) return 2;
    for (unsigned i = 0; i < CANVAS_W * 16; i++) canvas[i] = rnd() & 1 ? 0xff000000u | rnd() : 0;
    ui_banner(&ui, "Status 12.6 V | A1 5865");
    ui_fill(&ui, 0, 300, 640, 60, UI_PANEL);
    for (int n = 0; n < ROUNDS; n++) {
        const int h = heights[n % 4], aspect = n / 4 % 2, linear = n / 8 % 2, par = n / 16 % 2, over = n / 32 % 3;
        const int share = n % 5 != 0, field = h < 480;
        static const int starts[] = { 860, 0, 864, 900, 902, 962, 1010, 1078, 400 };
        const int from = starts[n % 9];
        if (n % 7 == 0) for (unsigned i = 0; i < 576 * 640; i++) src[i] = rnd() * 2654435761u;
        cubic_geometry *g = &yuv_geom[par];
        g->hlinear = g->vlinear = linear;
        g->height = 0;
        cubic_setup(g, h, aspect, field, par);
        live_overlay ov = { .strip = { .canvas = canvas }, .ui = over ? &ui : &none };
        if (over == 2) ov.strip.rect[ov.strip.count++] = (overlay_rect){0, 16, 0, 640};
        const int any = ov.strip.count || ov.ui->areas;
        if (ov.strip.count) overlay_yuv_prepare(&ov.strip);
        cubic_cache_reset(&one);
        cubic_render_rows(g, &one, (const uint8_t *)src, 1280, want, DISP_STRIDE, 0, from, NULL, NULL);
        cubic_render_rows(g, &one, (const uint8_t *)src, 1280, want, DISP_STRIDE, from, DISP_H,
                          any ? compose_live_row : NULL, &ov);
        for (int k = 0; any && k < (int)(ov.strip.count + ui.areas); k++) { /* areas above the tail */
            const overlay_rect *a = k < (int)ov.strip.count ? &ov.strip.rect[k] : &ui.area[k - ov.strip.count];
            int y0 = ((int)a->first * 3) & ~1, y1 = ((int)a->end * 3 + 1) & ~1;
            if (y1 > from) y1 = from;
            if (y0 < y1) cubic_render_rows(g, &one, (const uint8_t *)src, 1280, want, DISP_STRIDE, y0, y1,
                                           compose_live_row, &ov);
        }
        memset(got, 0xa5, sizeof got);
        cubic_cache_reset(&yuv_cache);
        cubic_render_rows(g, &yuv_cache, (const uint8_t *)src, 1280, got, DISP_STRIDE, 0, from, NULL, NULL);
        render_yuv_finish(src, (unsigned)h, 640, (field ? SHM3_FMT_FIELD : 0u) | (par ? SHM3_FMT_PARITY : 0u),
                          aspect, got, &ov, from, n % 3 == 0, share);
        if (memcmp(want, got, sizeof got)) {
            printf("round %d: h=%d aspect=%d linear=%d parity=%d overlay=%d from=%d share=%d differs\n",
                   n, h, aspect, linear, par, over, from, share);
            return 1;
        }
    }
    /* Every row once, whoever takes it: short tails and three threads with nothing else to do. */
    pthread_t taker[2];
    pthread_barrier_init(&gate, NULL, 3);
    for (int i = 0; i < 2; i++) pthread_create(&taker[i], NULL, take, (void *)(intptr_t)0);
    take((void *)1);
    for (int i = 0; i < 2; i++) pthread_join(taker[i], NULL);
    if (bad) return 3;
    puts("ok");
    return 0;
}
"""


@pytest.mark.parametrize("sanitizer", ["", "-fsanitize=thread"])
def test_three_threads_give_the_bytes_of_one(tmp_path: Path, sanitizer: str) -> None:
    code = (SCALE.replace("@OVERLAY@", _between("/* What goes on top of the picture:", "/* Dispatch half the rows"))
            .replace("@WORKERS@", _between("typedef struct {\n    const uint32_t *src;\n    unsigned height",
                                           "static void render_nv12("))
            .replace("@FINISH@", _between("/* Output rows [y0, y1) of the YUV picture", "#define NBUFS 4")))
    rounds = 960 if not sanitizer else 48
    if sanitizer:
        probe = subprocess.run([shutil.which("gcc") or "gcc", sanitizer, "-x", "c", "-", "-o", tmp_path / "probe"],
                               input=b"int main(void){return 0;}", capture_output=True) if shutil.which("gcc") else None
        if probe is None or probe.returncode:
            pytest.skip("ThreadSanitizer unavailable")
    _run(tmp_path, code.replace("ROUNDS", str(rounds)).replace("TAILS", "20000"), *([sanitizer] if sanitizer else []))


def test_only_in_low_latency_and_wired() -> None:
    assert "static volatile u32 g_tail_overlap = 1u;" in DAEMON
    assert "g_tail_overlap = path_exists(PATH_NO_TAIL_OVERLAP) ? 0u : 1u;" in DAEMON
    offset = re.search(r'starts_with\(line, "set-tail-overlap "\)\) \{\s*__atomic_store_n\(&g_tail_overlap, parse_dec\(line \+ (\d+)\)', DAEMON)
    assert offset and int(offset[1]) == len("set-tail-overlap ")
    assert "c.rows_done     = low_latency && g_locked_ntsc && __atomic_load_n(&g_tail_overlap, __ATOMIC_RELAXED) ? video_tail_rows : NULL;" in DAEMON
    assert "(std_ntsc && __atomic_load_n(&g_low_latency, __ATOMIC_RELAXED) && __atomic_load_n(&g_tail_overlap, __ATOMIC_RELAXED) ? SHM3_FLAG_TAIL : 0u) |" in DAEMON
    flag = re.compile(r"#define SHM3_FLAG_TAIL\s+\(1u << (\d+)\)")
    assert flag.search(DISP)[1] == flag.search((ROOT / "sdr" / "sdr_shm3.h").read_text(encoding="utf-8"))[1]


FOLLOW = r"""
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#define DISP_H 1080
#define PRESTAGE_ROWS 1010
#define SHM3_FLAG_TAIL (1u << 21)
typedef struct { uint32_t rows_ready, h; } sdr_shm3_slot_t;
typedef struct { uint32_t pub_seq, commit_seq, flags; sdr_shm3_slot_t slot[1]; } sdr_shm3_t;
typedef struct { uint32_t gen, slot; int done_y; } yuv_stage_t;
static volatile int g_stop;
static int calls;
static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
static uint64_t try_prestage_yuv(const sdr_shm3_t *shm, int a, int max, uint8_t *d, yuv_stage_t *st, uint32_t gen, uint32_t slot)
{
    (void)a; (void)d; (void)gen; (void)slot; calls++;
    int to = (int)__atomic_load_n(&shm->slot[0].rows_ready, __ATOMIC_ACQUIRE) * 9 / 2;
    if (to > max) to = max;
    if (to <= st->done_y) return 0;
    st->done_y = to;
    return 1;
}
@CODE@
static sdr_shm3_t shm;
static void pub(void) { __atomic_fetch_add(&shm.pub_seq, 1, __ATOMIC_RELEASE); syscall(SYS_futex, &shm.pub_seq, FUTEX_WAKE, 1, NULL, NULL, 0); }
static void *writer(void *p)
{
    (void)p;
    for (int r = 217; r <= 240; r++) { usleep(50); __atomic_store_n(&shm.slot[0].rows_ready, r, __ATOMIC_RELEASE); pub(); }
    usleep(500); /* the renderer has all rows before the commit */
    __atomic_fetch_add(&shm.commit_seq, 1, __ATOMIC_RELEASE); pub();
    return NULL;
}
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); return 1; } } while (0)
int main(void)
{
    yuv_stage_t st = { 5, 0, 900 };
    shm.slot[0].h = 240; shm.slot[0].rows_ready = 216;
    CHECK(prestage_rows(&shm) == PRESTAGE_ROWS && tail_follow(&shm, 0, 0, 1080, 0, &st) == 0 && !calls);       /* off */
    shm.flags = SHM3_FLAG_TAIL;
    CHECK(prestage_rows(&shm) == DISP_H);
    shm.slot[0].rows_ready = 128;
    CHECK(tail_follow(&shm, 0, 0, 1080, 0, &st) == 0 && !calls);                                                /* too early in the field */
    shm.slot[0].rows_ready = 216;
    uint64_t t = now_us();
    tail_follow(&shm, 0, 0, 1080, 0, &st); t = now_us() - t;
    CHECK(st.done_y == 972 && t >= TAIL_WAIT_US && t < 200000);                                                /* no commit: it gives up */
    pthread_t w;
    pthread_create(&w, NULL, writer, NULL);
    const uint64_t work = tail_follow(&shm, 0, 0, 1080, 0, &st);
    pthread_join(w, NULL);
    CHECK(work >= 1 && st.done_y > 972 && st.done_y <= 1080);                                                   /* rows scaled before the commit */
    calls = 0;
    CHECK(tail_follow(&shm, 0, 0, 1080, 0, &st) == 0 && !calls);                                               /* committed: back at once */
    puts("ok");
    return 0;
}
"""


def test_tail_follow(tmp_path: Path) -> None:
    code = _between("static int prestage_rows(", "\n/* Output rows [y0, y1) of the YUV picture")
    _run(tmp_path, FOLLOW.replace("@CODE@", code), "-Werror")
