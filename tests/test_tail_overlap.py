# SPDX-License-Identifier: GPL-3.0-or-later
"""no_tail_overlap / set-tail-overlap: the last strip's rows go to the renderer while they are decoded, only in Low Latency with NTSC.
That the decoder's bytes stay the same is checked in sdr/cvbs/test_cvbs.c (test_rows_done)."""
from __future__ import annotations

import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1] / "device" / "analog-sdr"
DISP = (ROOT / "n3_analog_disp.c").read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")
DAEMON = (ROOT / "s2_sdr_daemon_n3.c").read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")


def test_only_in_low_latency_and_wired() -> None:
    assert "static volatile u32 g_tail_overlap = 1u;" in DAEMON
    assert "g_tail_overlap = path_exists(PATH_NO_TAIL_OVERLAP) ? 0u : 1u;" in DAEMON
    offset = re.search(r'starts_with\(line, "set-tail-overlap "\)\) \{\s*__atomic_store_n\(&g_tail_overlap, parse_dec\(line \+ (\d+)\)', DAEMON)
    assert offset and int(offset[1]) == len("set-tail-overlap ")
    assert "c.rows_done     = low_latency && g_locked_ntsc && __atomic_load_n(&g_tail_overlap, __ATOMIC_RELAXED) ? video_tail_rows : NULL;" in DAEMON
    assert "(std_ntsc && __atomic_load_n(&g_low_latency, __ATOMIC_RELAXED) && __atomic_load_n(&g_tail_overlap, __ATOMIC_RELAXED) ? SHM3_FLAG_TAIL : 0u) |" in DAEMON
    flag = re.compile(r"#define SHM3_FLAG_TAIL\s+\(1u << (\d+)\)")
    assert flag.search(DISP)[1] == flag.search((ROOT / "sdr" / "sdr_shm3.h").read_text(encoding="utf-8"))[1]


HARNESS = r"""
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
    gcc = shutil.which("gcc") or shutil.which("cc")
    if not gcc or sys.platform == "win32":
        pytest.skip("Host C compiler with pthreads unavailable")
    at = DISP.index("static int prestage_rows(")
    code = DISP[at:DISP.index("\n/* Output rows [y0, y1) of the YUV picture", at)]
    src, exe = tmp_path / "t.c", tmp_path / "t"
    src.write_text(HARNESS.replace("@CODE@", code), encoding="utf-8")
    subprocess.run([gcc, "-std=gnu11", "-O2", "-Wall", "-Werror", "-Wno-unused-function", src, "-pthread", "-o", exe], check=True, timeout=90)
    done = subprocess.run([exe], timeout=60, capture_output=True, text=True)
    assert done.returncode == 0, done.stdout + done.stderr
