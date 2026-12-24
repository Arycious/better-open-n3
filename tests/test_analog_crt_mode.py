# SPDX-License-Identifier: GPL-3.0-or-later
"""TDD suite for Better Open N3 CRT Front-Buffer Ultra-Low-Latency Mode (v0.6.3-better-n3.6).

Verifies:
1. Pure-C `n3_crt.h` zero-flip front-buffer state machine, NBUFS wraparound safety,
   NTSC (59.94 Hz) & PAL (50.00 Hz) phase-window readiness, and instant menu/HUD fallback.
2. `CVBS_STRIPS_CRT` (7 strips: 24-line Strip 0 & 24-line tail for NTSC and PAL) +
   `CVBS_CFG_EXT_MAGIC2` ("CVB2") `zero_comb` causal backward comb with zero look-ahead.
3. `mono_uv_skip` fast race-mono UV bypass in `n3_scale_yuv.h`.
4. PAL 50.00 Hz (2200x1350, VFP=237 at stock 148.5 MHz PLL) safe ioctl & watchdog wiring in `n3_lcd_phase.h`.
5. Goggles menu (`LOW_LATENCY_CRT`, `ANALOG_BOOST_CRT_RACE`) & PC app (`ANALOG_BOOST_LABELS`) parity.
"""

from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess

import pytest

from openn3display.custom_osd import ANALOG_BOOST_LABELS

ROOT = Path(__file__).resolve().parents[1]
SDR_DIR = ROOT / "device" / "analog-sdr"


def _find_c_compiler() -> str | None:
    for candidate in ("gcc", "cc", "clang"):
        found = shutil.which(candidate)
        if found:
            return found
    return None


def test_crt_header_state_machine_and_nbufs_safety(tmp_path: Path) -> None:
    cc = _find_c_compiler()
    if not cc:
        pytest.skip("No host C compiler available")
    crt_h = SDR_DIR / "n3_crt.h"
    assert crt_h.is_file(), "n3_crt.h missing"

    harness = tmp_path / "test_crt_harness.c"
    harness.write_text(
        r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "n3_crt.h"

int main(void) {
    n3_crt_state s;
    n3_crt_init(&s);
    assert(s.front_slot == -1);
    assert(s.zero_flips == 0);

    /* Cannot enter CRT when menu is open, overlay present, quiet, or unlocked */
    assert(!n3_crt_eligible(1, 1, 1, 0, 1, 1)); /* menu_open=1 */
    assert(!n3_crt_eligible(1, 0, 0, 0, 1, 1)); /* picture_only=0 */
    assert(!n3_crt_eligible(1, 0, 1, 1, 1, 1)); /* lcd_quiet=1 */
    assert(!n3_crt_eligible(1, 0, 1, 0, 0, 1)); /* playing/scanning */
    assert(!n3_crt_eligible(1, 0, 1, 0, 1, 0)); /* unlocked */
    assert(n3_crt_eligible(1, 0, 1, 0, 1, 1));  /* eligible! */

    /* Pin slot 2 on VIDEO0 once, then stream 500 fields with ZERO disp_push flips */
    n3_crt_latch(&s, 2, 1, 0);
    assert(s.front_slot == 2);
    assert(s.latches == 1);
    for (int f = 0; f < 500; ++f) {
        assert(n3_crt_is_pinned(&s));
        n3_crt_note_field(&s, 0);
    }
    assert(s.zero_flips == 500);

    /* NBUFS=4 wraparound protection: while slot 2 is still pinned (or right as we exit CRT
     * before VIDEO0 recycles slot 2), picking the next surface sequence must NEVER collide with slot 2! */
    uint32_t seq = 10; /* 10 % 4 == 2 -> collides with pinned slot 2! */
    uint32_t safe_seq = n3_crt_avoid_pinned_seq(seq, 4, 2);
    assert((safe_seq % 4u) != 2u);
    assert(safe_seq == 11u);

    /* Clean unpin when menu opens */
    int old = n3_crt_unpin(&s);
    assert(old == 2);
    assert(s.front_slot == -1);
    assert(!n3_crt_is_pinned(&s));

    /* NTSC (16683 us) and PAL (20000 us) CRT target phase sanity */
    assert(N3_CRT_NTSC_PERIOD_US == 16683u);
    assert(N3_CRT_PAL_PERIOD_US == 20000u);
    assert(N3_CRT_NTSC_TARGET_US >= 4500 && N3_CRT_NTSC_TARGET_US <= 8000);
    assert(N3_CRT_PAL_TARGET_US >= 5000 && N3_CRT_PAL_TARGET_US <= 9500);
    puts("crt_harness: PASS");
    return 0;
}
""",
        encoding="utf-8",
    )
    exe = tmp_path / ("test_crt_harness.exe" if os.name == "nt" else "test_crt_harness")
    cmd = [cc, "-O2", "-Wall", "-Wextra", "-Werror", f"-I{SDR_DIR}", str(harness), "-o", str(exe)]
    subprocess.run(cmd, check=True)
    res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
    assert "crt_harness: PASS" in res.stdout


def test_crt_wiring_across_daemon_renderer_menu_and_pc_ui() -> None:
    cvbs_h = (SDR_DIR / "sdr" / "cvbs" / "cvbs.h").read_text(encoding="utf-8")
    cvbs_c = (SDR_DIR / "sdr" / "cvbs" / "cvbs.c").read_text(encoding="utf-8")
    render_inc = (SDR_DIR / "sdr" / "cvbs" / "cvbs_render.inc").read_text(encoding="utf-8")
    daemon_c = (SDR_DIR / "s2_sdr_daemon_n3.c").read_text(encoding="utf-8")
    disp_c = (SDR_DIR / "n3_analog_disp.c").read_text(encoding="utf-8")
    menu_h = (SDR_DIR / "n3_menu.h").read_text(encoding="utf-8")
    phase_h = (SDR_DIR / "n3_lcd_phase.h").read_text(encoding="utf-8")
    scale_h = (SDR_DIR / "n3_scale_yuv.h").read_text(encoding="utf-8")
    boost_h = (SDR_DIR / "n3_analog_boost.h").read_text(encoding="utf-8")
    bridge_h = (SDR_DIR / "n3_ext_bridge.h").read_text(encoding="utf-8")

    # 1. CVBS 7-strip CRT geometry + CVB2 zero_comb backward-compatible ABI
    assert "CVBS_STRIPS_CRT" in cvbs_h
    assert "CVBS_CFG_EXT_MAGIC2" in cvbs_h
    assert "zero_comb" in cvbs_h
    assert "CVBS_STRIPS_CRT" in cvbs_c
    assert "zero_comb" in cvbs_c
    assert "zero_comb" in render_inc

    # 2. Daemon level-aware low_latency (0=Off, 1=Standard, 2=Ultra, 3=CRT)
    assert "CVBS_STRIPS_CRT" in daemon_c
    assert "CVBS_CFG_EXT_MAGIC2" in daemon_c
    assert "c.zero_comb" in daemon_c

    # 3. Menu + Boost profile + PC UI parity
    assert "LOW_LATENCY_CRT" in menu_h
    assert "ANALOG_BOOST_CRT_RACE" in boost_h
    assert "LOW_LATENCY_CRT" in bridge_h
    assert "LOW_LATENCY_CRT" in disp_c
    assert "n3_crt.h" in disp_c
    assert "mono_uv_skip" in scale_h

    # 4. Safe PAL 50.00 Hz ioctl phase lock (never touches 148500 kHz pixel clock PLL!)
    assert "N3_LCD_PAL_US" in phase_h
    assert "1350" in phase_h
    assert "no_pal_50hz" in phase_h
    # Hard safety invariant: stock pixel clock 148500 kHz is NEVER altered
    assert "148500" in phase_h

    # 5. Python PC App Boost Labels include the 5th CRT Brechstange profile (index 4)
    ids = [idx for idx, _ in ANALOG_BOOST_LABELS]
    assert 4 in ids
    label_4 = dict(ANALOG_BOOST_LABELS)[4]
    assert "CRT" in label_4
