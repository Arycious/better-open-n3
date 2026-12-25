# SPDX-License-Identifier: GPL-3.0-or-later
"""Volatile RAM-only DJI O4 Race Mode Boost test controller (v2) for DJI Goggles N3 (e3t_zv300).

Controls the built-in `n3_o4_race_boost.h` hooks running inside `dji_media_server`
(loaded natively in `u:r:start_dji_system:s0` via `/vendor/mod_n3_menu.so`).
Mode state lives strictly in `/data/local/tmp/odji/o4_race_boost.conf`, so:
- Switching between Off / Clean / 60 Hz / 67 Hz / Brechstange happens LIVE (zero restarts!).
- A goggles reboot always returns 100 % to stock DJI (`mode=0`).
"""

from __future__ import annotations

from dataclasses import dataclass
import re
import time
from typing import Callable

from .device import DeviceController
from .integra import guard_block_n3_operation_on_integra

REMOTE_DIR = "/data/local/tmp/odji"
REMOTE_CONF = f"{REMOTE_DIR}/o4_race_boost.conf"
REMOTE_DISABLE = f"{REMOTE_DIR}/o4_race_boost.disable"
REMOTE_STATUS = f"{REMOTE_DIR}/o4_race_boost.status"
REMOTE_MEDIA_PID = f"{REMOTE_DIR}/media_tap.pid"

DEFAULT_PHASE_TRIM_US = 2400
DEFAULT_MIN_SLEEP_US = 100


@dataclass(frozen=True)
class O4BoostModeInfo:
    key: str
    mode_id: int
    chip_label: str
    chip_detail: str
    summary: str


O4_BOOST_MODES: tuple[O4BoostModeInfo, ...] = (
    O4BoostModeInfo(
        key="off",
        mode_id=0,
        chip_label="Aus",
        chip_detail="Stock DJI",
        summary="100 % Original DJI Race Mode (50,17 Hz, 3,0 ms VSYNC-Reserve + 12 ms Pacer). Live-Passthrough ohne Neustart.",
    ),
    O4BoostModeInfo(
        key="clean",
        mode_id=1,
        chip_label="1: Clean",
        chip_detail="~-2,4 ms · 0 Judder",
        summary="Stufe 1 Clean: Behält 50,17 Hz (0 Judder, 0 Tearing), kürzt VSYNC-Phase auf ~0,6 ms + kappt DJI's 12-ms-Frame-Pacer.",
    ),
    O4BoostModeInfo(
        key="60hz",
        mode_id=2,
        chip_label="2: 60 Hz",
        chip_detail="~-4,5 ms · 60 Hz",
        summary="Stufe 2 (60 Hz): Nativer 60,00-Hz-Takt (148,5 MHz) + 0 µs Per-Frame-Pacer + straffe Phase. +20 % flüssiger, minimaler 3:2-Judder.",
    ),
    O4BoostModeInfo(
        key="67hz",
        mode_id=3,
        chip_label="2+: 67 Hz",
        chip_detail="~-6 ms · 3:2 Lock",
        summary="Stufe 2+ (66,88 Hz): Stock-148,5-MHz-Takt (kein PLL-OC!) im 3:2-Lock + 0 µs Frame-Pacer (Auto-Fallback 60 Hz). ~-5,5 bis -6,5 ms, 0 Tearing.",
    ),
    O4BoostModeInfo(
        key="brechstange",
        mode_id=4,
        chip_label="3: Brechstange",
        chip_detail="~-9,5 ms · Tearline",
        summary="Stufe 3 Brechstange: 66,88 Hz (Auto-Fallback 60 Hz) + 0 µs Pacer + 2:1 Scanbeam-Interleaved NV12 Front-Buffer (~-9 bis -10,5 ms, horizontale Tearline).",
    ),
)

O4_BOOST_BY_KEY: dict[str, O4BoostModeInfo] = {m.key: m for m in O4_BOOST_MODES}
O4_BOOST_BY_ID: dict[int, O4BoostModeInfo] = {m.mode_id: m for m in O4_BOOST_MODES}


@dataclass(frozen=True)
class O4BoostStatus:
    connected: bool
    hook_ready: bool = False
    hook_ver: int = 0
    media_pid: int = 0
    mode_id: int = 0
    panel_hz: str = ""
    orig_res: int = 0
    used_res: int = 0
    hz67_active: bool = False
    hz67_fallback: bool = False
    sink_ra_fast: bool = False
    last_sleep_in_us: int = 0
    last_sleep_out_us: int = 0
    last_pacer_in_us: int = 0
    last_pacer_out_us: int = 0
    pacer_trims: int = 0
    last_copy_us: int = 0
    min_copy_us: int = 0
    avg_copy_us: int = 0
    tear_frames: int = 0
    pass_frames: int = 0
    fb_fallback: bool = False
    note: str = ""

    @property
    def mode_key(self) -> str:
        return O4_BOOST_BY_ID.get(self.mode_id, O4_BOOST_MODES[0]).key

    @property
    def summary_line(self) -> str:
        if not self.connected:
            return "Keine N3 über ADB erreichbar."
        hz = f" · Panel {self.panel_hz}" if self.panel_hz else ""
        if not self.hook_ready:
            return (
                f"O4-Boost-Modul noch nicht in /vendor/mod_n3_menu.so aktiv{hz} "
                "(einmal unter Analog → Update aktualisieren)."
            )
        info = O4_BOOST_BY_ID.get(self.mode_id, O4_BOOST_MODES[0])
        if self.mode_id == 0:
            ra_tag = " · RA-FastHook bereit" if self.sink_ra_fast else ""
            return f"Bereit (Stock DJI aktiv · PID {self.media_pid or '?'}{ra_tag}){hz}"
        parts = [f"Aktiv: {info.chip_label}"]
        if self.panel_hz:
            parts.append(f"Panel {self.panel_hz}")
        if self.last_sleep_in_us:
            parts.append(f"VSYNC-Sleep {self.last_sleep_in_us}→{self.last_sleep_out_us} µs")
        if self.pacer_trims:
            parts.append(
                f"Frame-Pacer {self.last_pacer_in_us}→{self.last_pacer_out_us} µs ({self.pacer_trims}×)"
            )
        if self.mode_id == 4:
            if self.fb_fallback:
                parts.append(f"Tearline-Fallback ({self.note})")
            else:
                shown_us = self.avg_copy_us or self.last_copy_us
                parts.append(f"Tearline {self.tear_frames} Frames ({shown_us} µs Copy)")
        elif self.mode_id == 3 and self.hz67_fallback:
            parts.append("67 Hz vom Treiber abgelehnt → 60 Hz Fallback")
        return " · ".join(parts)


def format_o4_boost_conf(
    mode_id: int,
    *,
    preset_id: int | None = None,
    phase_trim_us: int = DEFAULT_PHASE_TRIM_US,
    min_sleep_us: int = DEFAULT_MIN_SLEEP_US,
) -> str:
    mode_clamped = max(0, min(4, int(mode_id)))
    preset_raw = mode_clamped if (preset_id is None and mode_clamped >= 1) else (3 if preset_id is None else int(preset_id))
    preset_clamped = max(1, min(4, preset_raw))
    trim_clamped = max(0, min(2800, int(phase_trim_us)))
    min_clamped = max(50, min(1500, int(min_sleep_us)))
    return (
        "# OpenN3Display O4 Race Mode Boost v2 (volatile RAM-only test config)\n"
        f"mode={mode_clamped}\n"
        f"preset={preset_clamped}\n"
        f"phase_trim_us={trim_clamped}\n"
        f"min_sleep_us={min_clamped}\n"
    )


def _parse_active_panel_hz(timing_text: str) -> str:
    for line in timing_text.splitlines():
        if "active" in line:
            m = re.search(r"(\d+\.\d+)\s+\d+\s+\d+", line)
            if m:
                return f"{float(m.group(1)):.2f} Hz"
    return ""


def parse_o4_boost_status(
    *,
    media_tap_pid: int,
    status_text: str,
    timing_text: str,
    conf_text: str = "",
) -> O4BoostStatus:
    kv: dict[str, str] = {}
    for line in status_text.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            kv[k.strip()] = v.strip()

    conf_mode: int | None = None
    for line in conf_text.splitlines():
        s = line.strip()
        if s.startswith("mode="):
            try:
                conf_mode = int(s.split("=", 1)[1].strip())
            except ValueError:
                pass

    def _int(name: str, default: int = 0) -> int:
        try:
            return int(kv.get(name, str(default)))
        except ValueError:
            return default

    ver = _int("o4_boost_ver", 0)
    status_pid = _int("pid", 0)
    # Hook is ready when dji_media_server wrote o4_boost_ver>=1 AND matches the live media_tap PID
    hook_ready = ver >= 1 and (media_tap_pid == 0 or status_pid == media_tap_pid)
    mode_id = _int("mode", conf_mode if conf_mode is not None else 0)
    return O4BoostStatus(
        connected=True,
        hook_ready=hook_ready,
        hook_ver=ver,
        media_pid=status_pid or media_tap_pid,
        mode_id=mode_id if hook_ready else 0,
        panel_hz=_parse_active_panel_hz(timing_text),
        orig_res=_int("orig_res"),
        used_res=_int("used_res"),
        hz67_active=bool(_int("hz67_active")),
        hz67_fallback=bool(_int("hz67_fallback")),
        sink_ra_fast=bool(_int("sink_ra_fast")),
        last_sleep_in_us=_int("last_sleep_in_us"),
        last_sleep_out_us=_int("last_sleep_out_us"),
        last_pacer_in_us=_int("last_pacer_in_us"),
        last_pacer_out_us=_int("last_pacer_out_us"),
        pacer_trims=_int("pacer_trims"),
        last_copy_us=_int("last_copy_us"),
        min_copy_us=_int("min_copy_us"),
        avg_copy_us=_int("avg_copy_us"),
        tear_frames=_int("tear_frames"),
        pass_frames=_int("pass_frames"),
        fb_fallback=bool(_int("fb_fallback")),
        note=kv.get("note", ""),
    )


def _check_n3_guard(dev: DeviceController) -> tuple[bool, str]:
    r_dev = dev.shell("getprop ro.product.device", timeout=5.0)
    if r_dev.returncode != 0:
        return False, f"ADB nicht erreichbar: {(r_dev.stderr or r_dev.stdout or '').strip()}"
    dev_id = (r_dev.stdout or "").strip().splitlines()[0].strip() if (r_dev.stdout or "").strip() else ""
    return guard_block_n3_operation_on_integra(dev_id, "N3 O4 Race Mode Boost")


def read_o4_boost_status(dev: DeviceController) -> O4BoostStatus:
    """Read-only probe of current O4 Race Boost state and active panel Hz."""
    probe = (
        f"MP=$(cat {REMOTE_MEDIA_PID} 2>/dev/null); "
        "echo \"MEDIA_TAP_PID=${MP:-0}\"; "
        f"echo '===CONF==='; cat {REMOTE_CONF} 2>/dev/null; "
        f"echo '===STATUS==='; cat {REMOTE_STATUS} 2>/dev/null; "
        "echo '===TIMING==='; cat /proc/display/timing 2>/dev/null"
    )
    r = dev.shell(probe, timeout=6.0)
    if r.returncode != 0:
        return O4BoostStatus(connected=False, note=(r.stderr or r.stdout or "ADB Fehler").strip())

    out = r.stdout or ""
    media_tap_pid = 0
    for line in out.splitlines():
        if line.startswith("MEDIA_TAP_PID="):
            try:
                media_tap_pid = int(line.split("=", 1)[1].strip() or "0")
            except ValueError:
                media_tap_pid = 0

    def _section(start_tag: str, end_tag: str | None) -> str:
        if start_tag not in out:
            return ""
        part = out.split(start_tag, 1)[1]
        if end_tag and end_tag in part:
            part = part.split(end_tag, 1)[0]
        return part

    return parse_o4_boost_status(
        media_tap_pid=media_tap_pid,
        conf_text=_section("===CONF===", "===STATUS==="),
        status_text=_section("===STATUS===", "===TIMING==="),
        timing_text=_section("===TIMING===", None),
    )


def apply_o4_boost_mode(
    dev: DeviceController,
    mode_key: str,
    *,
    phase_trim_us: int = DEFAULT_PHASE_TRIM_US,
    on_log: Callable[[str], None] | None = None,
) -> tuple[bool, str, O4BoostStatus]:
    """Live hot-switch the volatile RAM-only O4 Race Boost mode on Goggles N3 (zero restarts)."""
    def _log(msg: str) -> None:
        if on_log:
            on_log(msg)

    info = O4_BOOST_BY_KEY.get(mode_key)
    if info is None:
        return False, f"Unbekannter Boost-Modus: {mode_key}", O4BoostStatus(connected=False)

    ok_guard, msg_guard = _check_n3_guard(dev)
    if not ok_guard:
        return False, msg_guard, O4BoostStatus(connected=False, note=msg_guard)

    conf_body = format_o4_boost_conf(info.mode_id, phase_trim_us=phase_trim_us)
    conf_escaped = conf_body.replace("'", "'\"'\"'")
    write_cmd = (
        f"mkdir -p {REMOTE_DIR} && chmod 777 {REMOTE_DIR} 2>/dev/null; rm -f {REMOTE_DISABLE} && "
        f"printf '%s' '{conf_escaped}' > {REMOTE_CONF}.tmp && "
        f"chmod 666 {REMOTE_CONF}.tmp && "
        f"mv {REMOTE_CONF}.tmp {REMOTE_CONF}"
    )
    r = dev.shell(write_cmd, timeout=6.0)
    if r.returncode != 0:
        st = read_o4_boost_status(dev)
        return False, f"Config schreiben fehlgeschlagen: {(r.stderr or r.stdout or '').strip()}", st

    # Wait up to 1.6s in 0.25s steps until dji_media_server confirms the new mode in .status
    st = read_o4_boost_status(dev)
    for _ in range(7):
        if st.hook_ready and st.mode_id == info.mode_id:
            break
        time.sleep(0.25)
        st = read_o4_boost_status(dev)

    if not st.hook_ready:
        msg = (
            f"Konfiguration ({info.chip_label}) vorgemerkt, aber das aktive /vendor/mod_n3_menu.so auf der Brille "
            "enthält das O4-Boost-Modul noch nicht. Bitte einmal unter Analog → Update aktualisieren."
        )
        _log(msg)
        return False, msg, st

    if info.mode_id == 0:
        _log(f"O4 Race Boost: Live zurück auf 100 % Stock DJI. {st.summary_line}")
        return True, f"Zurück auf 100 % Stock DJI! {st.summary_line}", st

    _log(f"O4 Race Boost: Live umgeschaltet auf {info.chip_label}. {st.summary_line}")
    return True, f"Live aktiv ({info.chip_label})! {st.summary_line}", st
