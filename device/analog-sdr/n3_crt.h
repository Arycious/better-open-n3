/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_crt.h — Zero-Flip Single-Surface CRT Front-Buffer Beam-Racing State Machine
 * for DJI Goggles N3 (`LOW_LATENCY_CRT`, v0.6.3-better-n3.6).
 *
 * Pure C header (no OS/HAL dependencies) so host unit tests (`test_n3_beam.c`,
 * `tests/test_analog_crt_mode.py`) can exhaustively verify buffer pinning,
 * NBUFS wraparound safety, UV-neutral fast-mono tracking, and NTSC/PAL CRT phase windows.
 *
 * Physics & Safety:
 * - VIDEO0 scans its active uncached ION NV12 buffer continuously on every refresh
 *   without copying it, and holds that buffer until a newer `disp_push` replaces it.
 * - Pinning ONE active ION front-buffer eliminates:
 *     1. `BEAM_LATCH_US` (1.25 ms VSYNC push-latch deadline),
 *     2. `BEAM_CUT` (waiting for 128 camera lines / 8.1 ms before pushing),
 *     3. Double-buffer queue stalls (`BEAM_QUEUE`).
 * - With the LCD locked to 59.94006 Hz (NTSC, 16683 us) or 50.00000 Hz (PAL, 20000 us)
 *   at ~4.8-5.2 ms behind camera line 0 (`N3_CRT_*_TARGET_US` after prior field end),
 *   newly decoded 7-strip micro-strips (starting with a 24-line Strip 0 = 1.53 ms!)
 *   are scaled directly into the active ION front-buffer ahead of the LCD scan beam.
 * - Any menu open, warning card, HUD overlay, weak-signal fallback, stale signal, clip
 *   playback, or LCD timing quiet window immediately unpins `front_slot` and allocates
 *   a non-colliding `NBUFS` slot (`n3_crt_avoid_pinned_seq`) so VIDEO0 swaps tear-free
 *   on the next VSYNC and recycles the former front buffer cleanly.
 */
#ifndef N3_CRT_H
#define N3_CRT_H

#include <stdint.h>

#define N3_CRT_NTSC_PERIOD_US 16683u
#define N3_CRT_PAL_PERIOD_US  20000u

/* Target `(t_vsync - t_field_end) mod period` in microseconds:
 * - NTSC active field = 240 * 63.556 us = 15253 us, VBI = 1430 us (period 16683 us).
 *   `t_field_end(N-1) + 6200 us` == `t_line0(N) + 4770 us`!
 *   Strip 0 (24 lines) arrives by `t_line0 + 2300 us` and finishes 3-core decode+scale
 *   by `~3250 us`, giving ~1.5 ms margin before VSYNC starts row 0, and +3.6 ms margin
 *   at row 1079 (`t_line0 + 20370 us` vs `t_field_end + 1500 us = 16753 us`).
 * - PAL active field = 288 * 64.000 us = 18432 us, VBI = 1568 us (period 20000 us).
 *   `t_field_end(N-1) + 6800 us` == `t_line0(N) + 5232 us`! */
#define N3_CRT_NTSC_TARGET_US 6200
#define N3_CRT_NTSC_MIN_US    3200
#define N3_CRT_NTSC_MAX_US    10500

#define N3_CRT_PAL_TARGET_US  6800
#define N3_CRT_PAL_MIN_US     3500
#define N3_CRT_PAL_MAX_US     12500

typedef struct {
    int      front_slot;      /* pinned ION slot currently scanning on VIDEO0, or -1 */
    int      last_unpinned;   /* most recently unpinned slot (avoided on first post-CRT alloc) */
    int      uv_neutral;      /* 1 = pinned surface's UV plane is pre-filled with 0x80 (128) */
    int      is_pal;          /* 1 = active CRT stream is 288-line PAL, 0 = 240-line NTSC */
    uint32_t latches;         /* 1-time front-buffer pushes in this report window */
    uint32_t zero_flips;      /* fields streamed directly into front_slot with 0 disp_push calls */
    uint64_t tail_rows_sum;   /* display rows remaining at commit (0 when prestage+tail_follow finished all 1080) */
} n3_crt_state;

static inline void n3_crt_init(n3_crt_state *s)
{
    s->front_slot = -1;
    s->last_unpinned = -1;
    s->uv_neutral = 0;
    s->is_pal = 0;
    s->latches = 0;
    s->zero_flips = 0;
    s->tail_rows_sum = 0;
}

static inline int n3_crt_is_pinned(const n3_crt_state *s)
{
    return s->front_slot >= 0;
}

/* True when the live stream may use or remain in single-surface CRT front-buffer mode. */
static inline int n3_crt_eligible(int crt_want, int menu_open, int picture_only,
                                  int lcd_quiet, int not_playing_or_scanning, int video_locked_yuv_field)
{
    return crt_want && !menu_open && picture_only && !lcd_quiet &&
           not_playing_or_scanning && video_locked_yuv_field;
}

/* Record that `slot` has been pushed once to VIDEO0 as the persistent CRT front buffer. */
static inline void n3_crt_latch(n3_crt_state *s, int slot, int mono_fast, int is_pal)
{
    s->front_slot = slot;
    s->last_unpinned = -1;
    s->uv_neutral = mono_fast ? 1 : 0;
    s->is_pal = is_pal ? 1 : 0;
    s->latches++;
}

/* Returns 1 when `mono_fast` is active and the pinned front-buffer's UV plane must be cleared to 128 once. */
static inline int n3_crt_need_uv_clear(n3_crt_state *s, int mono_fast)
{
    if (!mono_fast) {
        s->uv_neutral = 0;
        return 0;
    }
    return s->front_slot >= 0 && !s->uv_neutral;
}

static inline void n3_crt_mark_uv_cleared(n3_crt_state *s)
{
    s->uv_neutral = 1;
}

static inline void n3_crt_note_field(n3_crt_state *s, uint32_t rem_rows)
{
    s->zero_flips++;
    s->tail_rows_sum += rem_rows;
}

/* Unpin the active CRT front-buffer; remembers `last_unpinned` so the next `next_surface`
 * call never blocks waiting for VIDEO0 to recycle the buffer it is still scanning! */
static inline int n3_crt_unpin(n3_crt_state *s)
{
    const int prev = s->front_slot;
    if (prev >= 0) s->last_unpinned = prev;
    s->front_slot = -1;
    s->uv_neutral = 0;
    return prev;
}

/* Adjust `surf_seq` if `surf_seq % nbufs` would hit a slot still pinned on VIDEO0. */
static inline uint32_t n3_crt_avoid_pinned_seq(uint32_t surf_seq, uint32_t nbufs, int avoid_slot)
{
    if (nbufs > 1u && avoid_slot >= 0 && (int)(surf_seq % nbufs) == avoid_slot)
        return surf_seq + 1u;
    return surf_seq;
}

static inline void n3_crt_report_reset(n3_crt_state *s)
{
    s->latches = 0;
    s->zero_flips = 0;
    s->tail_rows_sum = 0;
}

#endif /* N3_CRT_H */
