# SPDX-License-Identifier: GPL-3.0-or-later
"""Unit tests for the volatile RAM-only DJI O4 Race Mode Boost test switch (v2)."""

from __future__ import annotations

from dataclasses import dataclass
from unittest.mock import MagicMock

from openn3display.o4_race_boost import (
    DEFAULT_MIN_SLEEP_US,
    DEFAULT_PHASE_TRIM_US,
    O4_BOOST_MODES,
    REMOTE_CONF,
    apply_o4_boost_mode,
    format_o4_boost_conf,
    parse_o4_boost_status,
    read_o4_boost_status,
)


@dataclass
class _FakeResult:
    returncode: int = 0
    stdout: str = ""
    stderr: str = ""


def test_mode_catalog_and_conf_formatting() -> None:
    assert [m.key for m in O4_BOOST_MODES] == ["off", "clean", "60hz", "67hz", "brechstange"]
    assert [m.mode_id for m in O4_BOOST_MODES] == [0, 1, 2, 3, 4]
    assert DEFAULT_PHASE_TRIM_US == 2400
    assert DEFAULT_MIN_SLEEP_US == 100
    conf_default = format_o4_boost_conf(3)
    assert "phase_trim_us=2400\n" in conf_default
    assert "min_sleep_us=100\n" in conf_default

    conf = format_o4_boost_conf(4, phase_trim_us=2500, min_sleep_us=120)
    assert "mode=4\n" in conf
    assert "phase_trim_us=2500\n" in conf
    assert "min_sleep_us=120\n" in conf
    clamped = format_o4_boost_conf(99, phase_trim_us=99999, min_sleep_us=1)
    assert "mode=4\n" in clamped
    assert "phase_trim_us=2800\n" in clamped
    assert "min_sleep_us=50\n" in clamped


def test_parse_o4_boost_status_v2_ready_and_missing_hook() -> None:
    timing_50 = (
        "\t       CLK         FPS  HAC  HFP  HBP  HSW  VAC  VFP  VBP  VSW  RES TYPE\n"
        "VOP 0:\t 118800000   50.167224 1920  135   88    2 1080    8   14    2 1956 active\n"
    )
    st_old = parse_o4_boost_status(media_tap_pid=2840, status_text="", timing_text=timing_50)
    assert st_old.connected and not st_old.hook_ready
    assert st_old.panel_hz == "50.17 Hz"
    assert "Analog → Update" in st_old.summary_line

    timing_67 = "VOP 0:\t 148500000   66.876950 1920   16   88    2 1080    4   10    2 2022 active\n"
    status_txt = (
        "o4_boost_ver=2\npid=2840\nmode=4\norig_res=1956\nused_res=2022\n"
        "hz67_active=1\nhz67_fallback=0\nsink_ra_fast=1\n"
        "last_sleep_in_us=3012\nlast_sleep_out_us=100\n"
        "last_pacer_in_us=1420\nlast_pacer_out_us=0\npacer_trims=850\n"
        "last_copy_us=1210\ntear_frames=420\npass_frames=0\n"
        "fb_fallback=0\nnote=brechstange_67hz_live\n"
    )
    st_live = parse_o4_boost_status(
        media_tap_pid=2840, status_text=status_txt, timing_text=timing_67, conf_text="mode=4\n"
    )
    assert st_live.hook_ready and st_live.hook_ver == 2 and st_live.mode_key == "brechstange"
    assert st_live.sink_ra_fast and st_live.hz67_active
    assert st_live.panel_hz == "66.88 Hz"
    assert st_live.last_copy_us == 1210
    assert st_live.pacer_trims == 850
    assert "3: Brechstange" in st_live.summary_line
    assert "Frame-Pacer 1420→0 µs (850×)" in st_live.summary_line
    assert "1210 µs Copy" in st_live.summary_line


def test_o4_boost_blocks_integra_and_goggles2() -> None:
    dev = MagicMock()
    dev.shell.return_value = _FakeResult(0, "e3t_zv901\n")
    ok, msg, _st = apply_o4_boost_mode(dev, "clean")
    assert not ok
    assert "Integra" in msg or "gesperrt" in msg.lower() or "blocked" in msg.lower()


def test_o4_boost_live_hot_switch_without_restarts() -> None:
    cmds: list[str] = []
    dev = MagicMock()

    def fake_shell(cmd: str, timeout: float = 10.0) -> _FakeResult:
        cmds.append(cmd)
        if cmd == "getprop ro.product.device":
            return _FakeResult(0, "e3t_zv300\n")
        if "MEDIA_TAP_PID=" in cmd:
            return _FakeResult(
                0,
                "MEDIA_TAP_PID=2840\n===CONF===\nmode=2\n===STATUS===\n"
                "o4_boost_ver=2\npid=2840\nmode=2\norig_res=1956\nused_res=2022\nsink_ra_fast=1\n"
                "===TIMING===\nVOP 0:\t 148500000   60.000000 1920  190   88    2 1080   12   31    2 2022 active\n",
            )
        return _FakeResult(0, "")

    dev.shell.side_effect = fake_shell
    ok, msg, st = apply_o4_boost_mode(dev, "60hz")
    assert ok, msg
    assert st.hook_ready and st.mode_key == "60hz" and st.panel_hz == "60.00 Hz"
    assert any(REMOTE_CONF in c for c in cmds)
    assert not any("kill" in c or "setprop dji.media_server" in c for c in cmds)


def test_o4_boost_reports_when_vendor_menu_needs_update() -> None:
    dev = MagicMock()

    def fake_shell(cmd: str, timeout: float = 10.0) -> _FakeResult:
        if cmd == "getprop ro.product.device":
            return _FakeResult(0, "e3t_zv300\n")
        if "MEDIA_TAP_PID=" in cmd:
            return _FakeResult(0, "MEDIA_TAP_PID=2840\n===CONF===\nmode=1\n===STATUS===\n===TIMING===\n")
        return _FakeResult(0, "")

    dev.shell.side_effect = fake_shell
    ok, msg, st = apply_o4_boost_mode(dev, "clean")
    assert not ok
    assert not st.hook_ready
    assert "Analog → Update" in msg


def test_read_o4_boost_status_disconnected() -> None:
    dev = MagicMock()
    dev.shell.return_value = _FakeResult(1, "", "no devices/emulators found")
    st = read_o4_boost_status(dev)
    assert not st.connected
    assert "Keine N3" in st.summary_line
