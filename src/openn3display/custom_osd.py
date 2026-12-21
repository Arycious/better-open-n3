# SPDX-License-Identifier: GPL-3.0-or-later
"""Custom OSD data model, 10 FPV/Aviation HUD presets, and N3FN custom font compiler.

Supports compiling TrueType/OpenType (.ttf/.otf), Betaflight/INAV MAX7456 (.mcm),
built-in procedural/system FPV font styles, and precompiled .n3font packs into the
bounds-checked N3FN 4-bit antialiased glyph binary read by n3_custom_osd.h on DJI Goggles N3.
"""

from __future__ import annotations

import ctypes
from dataclasses import dataclass, field, replace
import os
from pathlib import Path
import struct
import sys
from typing import Any

from .config import settings_file_path


def config_dir() -> Path:
    env = os.environ.get("OPENN3DISPLAY_CONFIG_DIR", "").strip()
    return Path(env) if env else settings_file_path().parent

OSD_CONF_FILENAME = "osd.conf"
OSD_FONT_FILENAME = "osd_custom.n3font"
DEVICE_OSD_CONF = "/data/dji/analog/osd.conf"
DEVICE_OSD_FONT = "/data/dji/analog/osd_custom.n3font"

CANVAS_W = 640
CANVAS_H = 360

UI_SMALL = 0
UI_TEXT = 1
UI_LARGE = 2

OSD_MODE_OFF = 0
OSD_MODE_STOCK = 1
OSD_MODE_CUSTOM = 2
OSD_MODE_PRESET_FIRST = 3

OSD_BOX_OUTLINE = 0
OSD_BOX_PILL = 1
OSD_BOX_SOLID = 2
OSD_BOX_BRACKET = 3

BOX_MODE_LABELS: tuple[tuple[int, str], ...] = (
    (OSD_BOX_OUTLINE, "Outlined (Betaflight)"),
    (OSD_BOX_PILL, "Dark Pill (DJI / Stock+)"),
    (OSD_BOX_SOLID, "Tactical Box (HUD)"),
    (OSD_BOX_BRACKET, "Cyber Brackets"),
)

RETICLE_LABELS: tuple[tuple[int, str], ...] = (
    (0, "Aus"),
    (1, "Center Dot"),
    (2, "Crosshair +"),
    (3, "Race Gate [ · ]"),
    (4, "Fighter Boresight"),
    (5, "Circle Dot"),
    (6, "Cinema 2.35:1"),
)

HUD_FRAME_LABELS: tuple[tuple[int, str], ...] = (
    (0, "Aus"),
    (1, "Compass / MHz Tape"),
    (2, "Pitch Ladder"),
    (3, "Cyber Corner Frame"),
    (4, "Full Tactical HUD"),
)

ANALOG_BOOST_LABELS: tuple[tuple[int, str], ...] = (
    (0, "Balanced (v0.6.1 QUAD4R + Auto-VOP)"),
    (1, "Race Ultra-Low-Latency (-3.5 ms)"),
    (2, "Crisp Freestyler HQ (+Schärfe & Chroma)"),
    (3, "Long-Range Weak-Signal DX (Max Sync)"),
)

ELEMENT_KEYS: tuple[str, ...] = (
    "callsign",
    "craft",
    "channel",
    "bars",
    "dbm",
    "batt",
    "timer",
    "rec",
    "ant",
    "stream",
)

ELEMENT_LABELS: dict[str, str] = {
    "callsign": "Pilot / Callsign",
    "craft": "Drohne / Freitext",
    "channel": "Kanal & Frequenz",
    "bars": "Signal-Balken",
    "dbm": "RSSI (dBm)",
    "batt": "Goggles Akku (V / %)",
    "timer": "Flug-Timer",
    "rec": "DVR Aufnahme",
    "ant": "Antennen-Modus",
    "stream": "Handy-Live-Badge",
}

UI_CHARS: tuple[int, ...] = tuple(range(32, 127)) + (0x2039, 0x203A)  # 97 glyphs matching n3_ui_font.h
FONT_PX_SIZES: tuple[int, int, int] = (36, 48, 63)
N3FN_MAGIC = b"N3FN"
N3FN_HEADER_BYTES = 24
N3FN_REC_BYTES = 12
N3FN_BASE_BYTES = N3FN_HEADER_BYTES + 3 * len(UI_CHARS) * N3FN_REC_BYTES
N3FN_MAX_WORDS = 131072


@dataclass(frozen=True)
class OsdElement:
    on: bool = True
    size: int = UI_TEXT
    x: int = 20
    y: int = 20


@dataclass(frozen=True)
class OsdPresetInfo:
    index: int  # 1..10
    name: str
    subtitle: str
    recommended_font: str


@dataclass
class OsdConfig:
    mode: int = OSD_MODE_CUSTOM
    preset: int = 1
    box_mode: int = OSD_BOX_OUTLINE
    outline: bool = True
    use_custom_font: bool = True
    reticle: int = 2
    hud_frame: int = 0
    fg_color: str = "#F4F7FA"
    accent_color: str = "#FFCA28"
    warn_color: str = "#FF5252"
    bg_color: str = "#10151B"
    low_batt_mv: int = 7000
    weak_dbm: int = -68
    callsign: str = "PILOT"
    craft: str = "N3 FPV"
    font_source: str = "default"  # "default", builtin:<id>, or local file path
    field_stream_enabled: bool = True
    field_stream_port: int = 8080
    field_stream_fps: int = 30
    field_stream_osd: bool = True
    analog_boost: int = 0
    elements: dict[str, OsdElement] = field(default_factory=dict)

    def __post_init__(self) -> None:
        for k in ELEMENT_KEYS:
            if k not in self.elements:
                self.elements[k] = OsdElement(on=False, size=UI_TEXT, x=20, y=20)

    def clone(self) -> OsdConfig:
        c = replace(self, elements=dict(self.elements))
        return c


OSD_PRESET_CATALOG: tuple[OsdPresetInfo, ...] = (
    OsdPresetInfo(1, "Betaflight Classic", "Klare weiße Schrift mit dunkler Kontur, Top-Callsign & Crosshair", "cyber_mono"),
    OsdPresetInfo(2, "HDZero Pro Race", "Minimalistisches Racing-HUD mit großem Top-Timer & Gate-Reticle", "racing_bold"),
    OsdPresetInfo(3, "DJI O4 Modern", "Elegante abgerundete Pill-Cards in Eisblau & Weiß", "default"),
    OsdPresetInfo(4, "INAV Long-Range Wing", "Kompass-/Frequenz-Leiste oben, Pitch-Ticks & Seiten-Telemetrie", "cyber_mono"),
    OsdPresetInfo(5, "Walksnail Cyber Neon", "Cyberpunk Cyan & Magenta mit futuristischen Eck-Brackets", "racing_bold"),
    OsdPresetInfo(6, "F-16 Fighter HUD", "Militärisches Phosphor-Grün mit taktischem Boresight-Visier", "military_hud"),
    OsdPresetInfo(7, "Cinema 2.35:1 Clean", "Anamorphe 2.35:1 Crop-Guides & dezente Rand-Telemetrie", "default"),
    OsdPresetInfo(8, "TinyWhoop Arcade", "Kontraststarkes Retro-Arcade-Gelb/Orange mit Pixel-Look", "arcade_pixel"),
    OsdPresetInfo(9, "TBS Crossfire Purist", "Null Ablenkung: nur RSSI dBm, Callsign und Goggles-Volt", "cyber_mono"),
    OsdPresetInfo(10, "OpenN3 Pro+", "Erweitertes OpenN3-Design mit dunklen Cards, Gold-Akzent & Voll-Telemetrie", "default"),
)

BUILTIN_FONT_STYLES: tuple[tuple[str, str], ...] = (
    ("default", "OpenN3 Roboto (Standard)"),
    ("cyber_mono", "Tech HUD Mono (Consolas / Digital)"),
    ("racing_bold", "Pro Race Bold (Bahnschrift / Euro)"),
    ("military_hud", "Fighter Stencil Mono"),
    ("arcade_pixel", "Retro Arcade 8-Bit Pixel"),
)


def _norm_hex(color: str, fallback: str = "#FFFFFF") -> str:
    s = (color or "").strip()
    if s.lower().startswith("0x"):
        s = s[2:]
    elif s.startswith("#"):
        s = s[1:]
    if len(s) == 8:
        s = s[2:]
    if len(s) != 6:
        return fallback
    try:
        int(s, 16)
        return "#" + s.upper()
    except ValueError:
        return fallback


def _hex_to_0x(color: str) -> str:
    h = _norm_hex(color)
    return "0x" + h[1:]


def _clean_ascii(s: str, max_len: int = 24) -> str:
    out = "".join(ch for ch in (s or "") if 32 <= ord(ch) < 127)
    return out[:max_len].strip() or ""


def make_preset_config(
    preset_index: int,
    *,
    callsign: str = "PILOT",
    craft: str = "N3 FPV",
    keep_stream: tuple[bool, int, int, bool] | None = None,
) -> OsdConfig:
    """Build one of the 10 researched OSD presets (coordinates match n3_custom_osd.h 1:1)."""
    idx = max(1, min(10, int(preset_index)))
    cs = _clean_ascii(callsign) or "PILOT"
    cr = _clean_ascii(craft) or "N3 FPV"

    base_el = {k: OsdElement(False, UI_TEXT, 20, 20) for k in ELEMENT_KEYS}
    cfg = OsdConfig(
        mode=OSD_MODE_CUSTOM,
        preset=idx,
        callsign=cs,
        craft=cr,
        elements=dict(base_el),
    )

    if idx == 1:  # Betaflight Classic
        cfg.box_mode, cfg.outline = OSD_BOX_OUTLINE, True
        cfg.fg_color, cfg.accent_color = "#F4F7FA", "#FFCA28"
        cfg.reticle, cfg.hud_frame = 2, 0
        cfg.elements.update({
            "callsign": OsdElement(True, UI_TEXT, 280, 16),
            "craft": OsdElement(False, UI_SMALL, 280, 36),
            "bars": OsdElement(True, UI_TEXT, 516, 16),
            "dbm": OsdElement(True, UI_TEXT, 548, 16),
            "rec": OsdElement(True, UI_TEXT, 20, 16),
            "stream": OsdElement(True, UI_SMALL, 20, 38),
            "batt": OsdElement(True, UI_LARGE, 20, 322),
            "channel": OsdElement(True, UI_TEXT, 270, 326),
            "timer": OsdElement(True, UI_TEXT, 532, 326),
            "ant": OsdElement(True, UI_SMALL, 554, 306),
        })
    elif idx == 2:  # HDZero Pro Race
        cfg.box_mode, cfg.outline = OSD_BOX_OUTLINE, True
        cfg.fg_color, cfg.accent_color = "#FFFFFF", "#00E5FF"
        cfg.reticle, cfg.hud_frame = 3, 0
        cfg.elements.update({
            "timer": OsdElement(True, UI_LARGE, 282, 14),
            "callsign": OsdElement(True, UI_SMALL, 20, 16),
            "dbm": OsdElement(True, UI_TEXT, 548, 16),
            "channel": OsdElement(True, UI_TEXT, 20, 326),
            "rec": OsdElement(True, UI_SMALL, 286, 330),
            "batt": OsdElement(True, UI_TEXT, 540, 326),
            "stream": OsdElement(True, UI_SMALL, 540, 306),
        })
    elif idx == 3:  # DJI O4 Modern
        cfg.box_mode, cfg.outline = OSD_BOX_PILL, False
        cfg.fg_color, cfg.accent_color, cfg.bg_color = "#EAF2F8", "#5AC8FA", "#10161E"
        cfg.reticle, cfg.hud_frame = 1, 0
        cfg.elements.update({
            "callsign": OsdElement(True, UI_SMALL, 20, 16),
            "stream": OsdElement(True, UI_SMALL, 456, 16),
            "rec": OsdElement(True, UI_TEXT, 538, 16),
            "bars": OsdElement(True, UI_TEXT, 20, 326),
            "channel": OsdElement(True, UI_TEXT, 56, 326),
            "dbm": OsdElement(True, UI_SMALL, 148, 326),
            "timer": OsdElement(True, UI_SMALL, 446, 326),
            "batt": OsdElement(True, UI_TEXT, 530, 326),
        })
    elif idx == 4:  # INAV Long-Range Wing
        cfg.box_mode, cfg.outline = OSD_BOX_OUTLINE, True
        cfg.fg_color, cfg.accent_color = "#E8F5E9", "#69F0AE"
        cfg.reticle, cfg.hud_frame = 4, 1
        cfg.elements.update({
            "callsign": OsdElement(True, UI_SMALL, 20, 16),
            "craft": OsdElement(True, UI_SMALL, 20, 34),
            "ant": OsdElement(True, UI_SMALL, 548, 16),
            "dbm": OsdElement(True, UI_TEXT, 20, 170),
            "batt": OsdElement(True, UI_TEXT, 544, 170),
            "bars": OsdElement(True, UI_TEXT, 20, 326),
            "channel": OsdElement(True, UI_TEXT, 58, 326),
            "rec": OsdElement(True, UI_SMALL, 286, 328),
            "stream": OsdElement(True, UI_SMALL, 440, 328),
            "timer": OsdElement(True, UI_TEXT, 532, 326),
        })
    elif idx == 5:  # Walksnail Cyber Neon
        cfg.box_mode, cfg.outline = OSD_BOX_BRACKET, True
        cfg.fg_color, cfg.accent_color, cfg.bg_color = "#00F0FF", "#FF3E9D", "#0C1018"
        cfg.reticle, cfg.hud_frame = 5, 3
        cfg.elements.update({
            "callsign": OsdElement(True, UI_TEXT, 28, 22),
            "stream": OsdElement(True, UI_SMALL, 276, 22),
            "dbm": OsdElement(True, UI_TEXT, 534, 22),
            "channel": OsdElement(True, UI_TEXT, 28, 318),
            "rec": OsdElement(True, UI_TEXT, 276, 318),
            "timer": OsdElement(True, UI_SMALL, 448, 320),
            "batt": OsdElement(True, UI_TEXT, 530, 318),
        })
    elif idx == 6:  # F-16 Fighter HUD
        cfg.box_mode, cfg.outline = OSD_BOX_SOLID, True
        cfg.fg_color, cfg.accent_color, cfg.bg_color = "#00FF66", "#76FF03", "#071A0E"
        cfg.reticle, cfg.hud_frame = 4, 4
        cfg.elements.update({
            "callsign": OsdElement(True, UI_SMALL, 26, 20),
            "channel": OsdElement(True, UI_TEXT, 274, 16),
            "ant": OsdElement(True, UI_SMALL, 540, 20),
            "dbm": OsdElement(True, UI_TEXT, 26, 172),
            "batt": OsdElement(True, UI_TEXT, 534, 172),
            "rec": OsdElement(True, UI_SMALL, 26, 322),
            "stream": OsdElement(True, UI_SMALL, 276, 322),
            "timer": OsdElement(True, UI_TEXT, 528, 320),
        })
    elif idx == 7:  # Cinema 2.35:1 Clean
        cfg.box_mode, cfg.outline = OSD_BOX_OUTLINE, True
        cfg.fg_color, cfg.accent_color = "#D0D8E0", "#F2C94C"
        cfg.reticle, cfg.hud_frame = 6, 0
        cfg.elements.update({
            "rec": OsdElement(True, UI_SMALL, 22, 334),
            "channel": OsdElement(True, UI_SMALL, 110, 334),
            "stream": OsdElement(True, UI_SMALL, 286, 334),
            "dbm": OsdElement(True, UI_SMALL, 486, 334),
            "batt": OsdElement(True, UI_SMALL, 558, 334),
        })
    elif idx == 8:  # TinyWhoop Arcade
        cfg.box_mode, cfg.outline = OSD_BOX_PILL, True
        cfg.fg_color, cfg.accent_color, cfg.bg_color = "#FFEA00", "#FF6D00", "#1A1026"
        cfg.reticle, cfg.hud_frame = 5, 0
        cfg.elements.update({
            "callsign": OsdElement(True, UI_LARGE, 266, 14),
            "bars": OsdElement(True, UI_TEXT, 20, 16),
            "dbm": OsdElement(True, UI_TEXT, 58, 16),
            "timer": OsdElement(True, UI_TEXT, 526, 16),
            "channel": OsdElement(True, UI_TEXT, 20, 324),
            "rec": OsdElement(True, UI_TEXT, 276, 324),
            "batt": OsdElement(True, UI_LARGE, 520, 320),
        })
    elif idx == 9:  # TBS Crossfire Purist
        cfg.box_mode, cfg.outline = OSD_BOX_OUTLINE, True
        cfg.fg_color, cfg.accent_color = "#FFFFFF", "#FFAB40"
        cfg.reticle, cfg.hud_frame = 0, 0
        cfg.elements.update({
            "dbm": OsdElement(True, UI_TEXT, 548, 16),
            "callsign": OsdElement(True, UI_TEXT, 20, 326),
            "channel": OsdElement(True, UI_SMALL, 130, 329),
            "rec": OsdElement(True, UI_SMALL, 286, 329),
            "batt": OsdElement(True, UI_TEXT, 548, 326),
        })
    else:  # 10: OpenN3 Pro+
        cfg.box_mode, cfg.outline = OSD_BOX_PILL, False
        cfg.fg_color, cfg.accent_color, cfg.bg_color = "#E8EDF2", "#F2C94C", "#10151B"
        cfg.reticle, cfg.hud_frame = 2, 0
        cfg.elements.update({
            "callsign": OsdElement(True, UI_TEXT, 20, 16),
            "craft": OsdElement(True, UI_SMALL, 132, 18),
            "stream": OsdElement(True, UI_SMALL, 452, 18),
            "ant": OsdElement(True, UI_SMALL, 548, 18),
            "bars": OsdElement(True, UI_TEXT, 20, 326),
            "channel": OsdElement(True, UI_TEXT, 56, 326),
            "dbm": OsdElement(True, UI_SMALL, 146, 326),
            "rec": OsdElement(True, UI_TEXT, 234, 326),
            "timer": OsdElement(True, UI_TEXT, 434, 326),
            "batt": OsdElement(True, UI_TEXT, 528, 326),
        })

    if keep_stream is not None:
        cfg.field_stream_enabled, cfg.field_stream_port, cfg.field_stream_fps, cfg.field_stream_osd = keep_stream
    return cfg


def serialize_osd_conf(cfg: OsdConfig) -> str:
    """Serialize OsdConfig to deterministic LF-only key=value osd.conf text."""
    lines = [
        "# OpenN3Display Custom OSD & Field Stream Config",
        "osd_v=1",
        f"mode={max(0, min(12, int(cfg.mode)))}",
        f"preset={max(1, min(10, int(cfg.preset)))}",
        f"box_mode={max(0, min(3, int(cfg.box_mode)))}",
        f"outline={1 if cfg.outline else 0}",
        f"use_custom_font={1 if cfg.use_custom_font else 0}",
        f"reticle={max(0, min(6, int(cfg.reticle)))}",
        f"hud_frame={max(0, min(4, int(cfg.hud_frame)))}",
        f"fg_color={_hex_to_0x(cfg.fg_color)}",
        f"accent_color={_hex_to_0x(cfg.accent_color)}",
        f"warn_color={_hex_to_0x(cfg.warn_color)}",
        f"bg_color={_hex_to_0x(cfg.bg_color)}",
        f"low_batt_mv={max(5500, min(9000, int(cfg.low_batt_mv)))}",
        f"weak_dbm={max(-95, min(-30, int(cfg.weak_dbm)))}",
        f"callsign={_clean_ascii(cfg.callsign)}",
        f"craft={_clean_ascii(cfg.craft)}",
        f"font_source={_clean_ascii(cfg.font_source, 120) or 'default'}",
        f"field_stream={1 if cfg.field_stream_enabled else 0}",
        f"field_port={max(1025, min(65535, int(cfg.field_stream_port)))}",
        f"field_fps={max(5, min(60, int(cfg.field_stream_fps)))}",
        f"field_osd={1 if cfg.field_stream_osd else 0}",
        f"analog_boost={max(0, min(3, int(cfg.analog_boost)))}",
    ]
    for key in ELEMENT_KEYS:
        el = cfg.elements.get(key, OsdElement(False, UI_TEXT, 20, 20))
        x = max(4, min(616, int(el.x)))
        y = max(6, min(344, int(el.y)))
        sz = max(0, min(2, int(el.size)))
        lines.append(f"{key}_on={1 if el.on else 0}")
        lines.append(f"{key}_x={x}")
        lines.append(f"{key}_y={y}")
        lines.append(f"{key}_sz={sz}")
    return "\n".join(lines) + "\n"


def parse_osd_conf(text: str) -> OsdConfig:
    """Parse osd.conf text back into OsdConfig (matches n3_osd_parse_conf)."""
    kv: dict[str, str] = {}
    for raw in (text or "").splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        k, v = line.split("=", 1)
        kv[k.strip()] = v.strip()

    preset = 1
    if "preset" in kv:
        try:
            preset = max(1, min(10, int(kv["preset"])))
        except ValueError:
            preset = 1
    cfg = make_preset_config(preset)

    def _int(name: str, lo: int, hi: int, default: int) -> int:
        if name not in kv:
            return default
        try:
            return max(lo, min(hi, int(kv[name], 0)))
        except ValueError:
            return default

    cfg.mode = _int("mode", 0, 12, OSD_MODE_CUSTOM)
    cfg.box_mode = _int("box_mode", 0, 3, cfg.box_mode)
    if "outline" in kv:
        cfg.outline = bool(_int("outline", 0, 1, 1))
    if "use_custom_font" in kv:
        cfg.use_custom_font = bool(_int("use_custom_font", 0, 1, 1))
    cfg.reticle = _int("reticle", 0, 6, cfg.reticle)
    cfg.hud_frame = _int("hud_frame", 0, 4, cfg.hud_frame)
    if "fg_color" in kv:
        cfg.fg_color = _norm_hex(kv["fg_color"], cfg.fg_color)
    if "accent_color" in kv:
        cfg.accent_color = _norm_hex(kv["accent_color"], cfg.accent_color)
    if "warn_color" in kv:
        cfg.warn_color = _norm_hex(kv["warn_color"], cfg.warn_color)
    if "bg_color" in kv:
        cfg.bg_color = _norm_hex(kv["bg_color"], cfg.bg_color)
    cfg.low_batt_mv = _int("low_batt_mv", 5500, 9000, cfg.low_batt_mv)
    cfg.weak_dbm = _int("weak_dbm", -95, -30, cfg.weak_dbm)
    if "callsign" in kv:
        cfg.callsign = _clean_ascii(kv["callsign"])
    if "craft" in kv:
        cfg.craft = _clean_ascii(kv["craft"])
    if "font_source" in kv:
        cfg.font_source = _clean_ascii(kv["font_source"], 120) or "default"
    if "field_stream" in kv:
        cfg.field_stream_enabled = bool(_int("field_stream", 0, 1, 1))
    cfg.field_stream_port = _int("field_port", 1025, 65535, cfg.field_stream_port)
    cfg.field_stream_fps = _int("field_fps", 5, 60, cfg.field_stream_fps)
    if "field_osd" in kv:
        cfg.field_stream_osd = bool(_int("field_osd", 0, 1, 1))
    cfg.analog_boost = _int("analog_boost", 0, 3, cfg.analog_boost)

    for key in ELEMENT_KEYS:
        cur = cfg.elements[key]
        on = bool(_int(f"{key}_on", 0, 1, 1 if cur.on else 0))
        x = _int(f"{key}_x", 4, 616, cur.x)
        y = _int(f"{key}_y", 6, 344, cur.y)
        sz = _int(f"{key}_sz", 0, 2, cur.size)
        cfg.elements[key] = OsdElement(on=on, size=sz, x=x, y=y)
    return cfg


def local_osd_conf_path(base_dir: Path | None = None) -> Path:
    return (base_dir or config_dir()) / OSD_CONF_FILENAME


def local_osd_font_path(base_dir: Path | None = None) -> Path:
    return (base_dir or config_dir()) / OSD_FONT_FILENAME


def load_local_osd_config(base_dir: Path | None = None) -> OsdConfig:
    p = local_osd_conf_path(base_dir)
    if not p.is_file():
        return make_preset_config(1)
    try:
        return parse_osd_conf(p.read_text(encoding="utf-8", errors="replace"))
    except Exception:
        return make_preset_config(1)


def save_local_osd_config(cfg: OsdConfig, base_dir: Path | None = None) -> Path:
    d = base_dir or config_dir()
    d.mkdir(parents=True, exist_ok=True)
    p = d / OSD_CONF_FILENAME
    p.write_bytes(serialize_osd_conf(cfg).encode("utf-8"))
    return p


# ---------------------------------------------------------------------------
# Universal Custom Font Compiler -> N3FN Binary Pack (.ttf / .otf / .mcm / procedural)
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class GlyphBitmap:
    w: int
    h: int
    adv: int
    x: int
    y: int  # offset from baseline (negative = above baseline, matching n3_ui_font.h)
    nibbles: bytes  # w * h values, each 0..15


@dataclass(frozen=True)
class CompiledFontPack:
    family_name: str
    data: bytes
    word_count: int


def pack_n3fn_binary(
    glyphs_by_size: tuple[list[GlyphBitmap], list[GlyphBitmap], list[GlyphBitmap]],
    up: tuple[int, int, int] = (36, 48, 63),
    down: tuple[int, int, int] = (12, 16, 21),
) -> bytes:
    """Pack 3 x 97 GlyphBitmaps into the bounds-checked N3FN binary format."""
    if any(len(glist) != len(UI_CHARS) for glist in glyphs_by_size):
        raise ValueError(f"Each font size must contain exactly {len(UI_CHARS)} glyphs")

    words: list[int] = []
    nibble_cursor = 0
    records = bytearray()

    for s in range(3):
        for g in glyphs_by_size[s]:
            w = max(0, min(160, int(g.w)))
            h = max(0, min(160, int(g.h)))
            adv = max(0, min(180, int(g.adv)))
            gx = max(-120, min(120, int(g.x)))
            gy = max(-120, min(120, int(g.y)))
            at = nibble_cursor
            if w > 0 and h > 0:
                if len(g.nibbles) != w * h:
                    raise ValueError("Glyph nibble buffer length mismatch")
                for nib in g.nibbles:
                    if nibble_cursor % 8 == 0:
                        words.append(0)
                    v = int(nib) & 0xF
                    words[-1] |= v << (4 * (nibble_cursor % 8))
                    nibble_cursor += 1
            records.extend(struct.pack("<BBBbb3sI", w, h, adv, gx, gy, b"\x00\x00\x00", at))

    if not words:
        words.append(0)
    if len(words) > N3FN_MAX_WORDS:
        raise ValueError(f"Compiled font exceeds N3FN word limit ({len(words)} > {N3FN_MAX_WORDS})")

    header = struct.pack(
        "<4sHHIhhh" "hhh",
        N3FN_MAGIC,
        1,
        len(UI_CHARS),
        len(words),
        max(1, min(120, int(up[0]))),
        max(1, min(120, int(up[1]))),
        max(1, min(120, int(up[2]))),
        max(0, min(60, int(down[0]))),
        max(0, min(60, int(down[1]))),
        max(0, min(60, int(down[2]))),
    )
    word_bytes = struct.pack(f"<{len(words)}I", *words)
    return header + bytes(records) + word_bytes


def validate_n3fn_bytes(data: bytes) -> tuple[bool, str]:
    """Offline structural & bounds validator matching C n3_custom_font_parse()."""
    if len(data) < N3FN_BASE_BYTES + 4:
        return False, "Font file is too short for an N3FN header"
    if data[:4] != N3FN_MAGIC:
        return False, "Missing N3FN magic header"
    ver, gcnt, wcnt, u0, u1, u2, d0, d1, d2 = struct.unpack_from("<HHIhhhhhh", data, 4)
    if ver != 1 or gcnt != len(UI_CHARS):
        return False, f"Unsupported N3FN version/glyph count ({ver}, {gcnt})"
    if wcnt < 1 or wcnt > N3FN_MAX_WORDS:
        return False, f"Invalid N3FN word count ({wcnt})"
    if len(data) != N3FN_BASE_BYTES + wcnt * 4:
        return False, "N3FN file size does not match word table length"
    if any(u <= 0 or u > 120 for u in (u0, u1, u2)) or any(d < 0 or d > 60 for d in (d0, d1, d2)):
        return False, "N3FN vertical metrics out of bounds"
    total_nibbles = wcnt * 8
    off = N3FN_HEADER_BYTES
    for _ in range(3 * len(UI_CHARS)):
        w, h, adv, _, _, _, at = struct.unpack_from("<BBBbb3sI", data, off)
        off += N3FN_REC_BYTES
        if w > 160 or h > 160 or adv > 180 or at + w * h > total_nibbles:
            return False, "N3FN glyph record exceeds bounds"
    return True, "Valid N3FN font pack"


# Compact procedural 5x7 crisp pixel font table for ASCII 32..126 + angle quotes (arcade_pixel & fallback)
_PIXEL_5X7: dict[int, tuple[int, ...]] = {
    32: (0, 0, 0, 0, 0, 0, 0),
    33: (0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04),
    34: (0x0A, 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00),
    35: (0x0A, 0x1F, 0x0A, 0x0A, 0x1F, 0x0A, 0x00),
    36: (0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04),
    37: (0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03),
    38: (0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D),
    39: (0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00),
    40: (0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02),
    41: (0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08),
    42: (0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00),
    43: (0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00),
    44: (0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08),
    45: (0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00),
    46: (0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C),
    47: (0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10),
    48: (0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E),
    49: (0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E),
    50: (0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F),
    51: (0x1F, 0x02, 0x04, 0x06, 0x01, 0x11, 0x0E),
    52: (0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02),
    53: (0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E),
    54: (0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E),
    55: (0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08),
    56: (0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E),
    57: (0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C),
    58: (0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00),
    59: (0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x04, 0x08),
    60: (0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02),
    61: (0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00),
    62: (0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08),
    63: (0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04),
    64: (0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E),
    65: (0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11),
    66: (0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E),
    67: (0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E),
    68: (0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C),
    69: (0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F),
    70: (0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10),
    71: (0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F),
    72: (0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11),
    73: (0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E),
    74: (0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C),
    75: (0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11),
    76: (0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F),
    77: (0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11),
    78: (0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11),
    79: (0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    80: (0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10),
    81: (0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D),
    82: (0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11),
    83: (0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E),
    84: (0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04),
    85: (0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    86: (0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04),
    87: (0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11),
    88: (0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11),
    89: (0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04),
    90: (0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F),
    91: (0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E),
    92: (0x10, 0x08, 0x08, 0x04, 0x02, 0x02, 0x01),
    93: (0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E),
    94: (0x04, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00),
    95: (0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F),
    0x2039: (0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02),
    0x203A: (0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08),
}


def compile_arcade_pixel_font(slant: int = 0) -> CompiledFontPack:
    """Compile a crisp 8-bit procedural Arcade Pixel N3FN font pack (cross-platform)."""
    scales = (4, 5, 7)  # 5x7 * scale -> 20x28, 25x35, 35x49 px
    by_size: list[list[GlyphBitmap]] = []
    for scale in scales:
        glist: list[GlyphBitmap] = []
        for cp in UI_CHARS:
            lookup = cp - 32 if 97 <= cp <= 122 else cp
            rows = _PIXEL_5X7.get(lookup, _PIXEL_5X7.get(63, (0, 0, 0, 0, 0, 0, 0)))
            if cp == 32:
                glist.append(GlyphBitmap(0, 0, 4 * scale, 0, 0, b""))
                continue
            gw = 5 * scale + (2 if slant else 0)
            gh = 7 * scale
            buf = bytearray(gw * gh)
            for ry in range(7):
                bits = rows[ry]
                for rx in range(5):
                    if (bits >> (4 - rx)) & 1:
                        sx_off = ((6 - ry) * slant) // 4
                        for dy in range(scale):
                            for dx in range(scale):
                                px = rx * scale + dx + sx_off
                                py = ry * scale + dy
                                if 0 <= px < gw and 0 <= py < gh:
                                    buf[py * gw + px] = 15
            glist.append(GlyphBitmap(gw, gh, gw + scale, 1, -gh, bytes(buf)))
        by_size.append(glist)
    raw = pack_n3fn_binary((by_size[0], by_size[1], by_size[2]))
    _, _, _, wcnt = struct.unpack_from("<4sHHI", raw, 0)
    return CompiledFontPack("Retro Arcade Pixel", raw, wcnt)


def compile_mcm_font(mcm_text: str, name: str = "Betaflight MCM") -> CompiledFontPack:
    """Compile a Betaflight / INAV MAX7456 .mcm OSD font file into an N3FN binary pack."""
    lines = [ln.strip() for ln in (mcm_text or "").splitlines() if ln.strip()]
    if not lines or lines[0] != "MAX7456":
        raise ValueError("Ungültige .mcm Datei (erwartet 'MAX7456' in Zeile 1)")
    bit_lines = lines[1:]
    if len(bit_lines) < 128 * 64:
        raise ValueError(f"Unvollständige .mcm Datei ({len(bit_lines)} Zeilen)")

    # Extract 12x18 ink masks for ASCII characters
    char_grids: dict[int, list[list[int]]] = {}
    for ch_idx in range(min(256, len(bit_lines) // 64)):
        chunk = bit_lines[ch_idx * 64 : ch_idx * 64 + 54]  # 54 bytes * 4 px = 216 px = 12x18
        pixels: list[int] = []
        for bstr in chunk:
            if len(bstr) < 8:
                bstr = bstr.ljust(8, "1")
            for pair in range(0, 8, 2):
                two = bstr[pair : pair + 2]
                # MAX7456: '10' = white ink (15), '00' = black border (5), '01'/'11' = transparent (0)
                pixels.append(15 if two == "10" else (4 if two == "00" else 0))
        grid = [pixels[r * 12 : (r + 1) * 12] for r in range(18)]
        char_grids[ch_idx] = grid

    target_heights = (30, 40, 54)
    by_size: list[list[GlyphBitmap]] = []
    for th in target_heights:
        tw = max(12, round(th * 12 / 18))
        glist: list[GlyphBitmap] = []
        for cp in UI_CHARS:
            idx = 60 if cp == 0x2039 else (62 if cp == 0x203A else cp)
            grid = char_grids.get(idx)
            if cp == 32 or grid is None:
                glist.append(GlyphBitmap(0, 0, max(8, tw // 2), 0, 0, b""))
                continue
            out = bytearray(tw * th)
            any_ink = False
            for y in range(th):
                sy = (y * 17.0) / max(1, th - 1)
                y0 = int(sy)
                y1 = min(17, y0 + 1)
                fy = sy - y0
                for x in range(tw):
                    sx = (x * 11.0) / max(1, tw - 1)
                    x0 = int(sx)
                    x1 = min(11, x0 + 1)
                    fx = sx - x0
                    v00, v10 = grid[y0][x0], grid[y0][x1]
                    v01, v11 = grid[y1][x0], grid[y1][x1]
                    val = round(
                        v00 * (1 - fx) * (1 - fy)
                        + v10 * fx * (1 - fy)
                        + v01 * (1 - fx) * fy
                        + v11 * fx * fy
                    )
                    v_clamped = max(0, min(15, int(val)))
                    if v_clamped:
                        any_ink = True
                    out[y * tw + x] = v_clamped
            if not any_ink:
                glist.append(GlyphBitmap(0, 0, max(8, tw // 2), 0, 0, b""))
            else:
                base_y = -round(th * 0.82)
                glist.append(GlyphBitmap(tw, th, tw + 2, 1, base_y, bytes(out)))
        by_size.append(glist)

    raw = pack_n3fn_binary((by_size[0], by_size[1], by_size[2]))
    _, _, _, wcnt = struct.unpack_from("<4sHHI", raw, 0)
    return CompiledFontPack(name, raw, wcnt)


# ---- Native Win32 GDI TrueType/OpenType (.ttf / .otf / system font) compiler ----

class _POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class _GLYPHMETRICS(ctypes.Structure):
    _fields_ = [
        ("gmBlackBoxX", ctypes.c_uint),
        ("gmBlackBoxY", ctypes.c_uint),
        ("gmptGlyphOrigin", _POINT),
        ("gmCellIncX", ctypes.c_short),
        ("gmCellIncY", ctypes.c_short),
    ]


class _FIXED(ctypes.Structure):
    _fields_ = [("fract", ctypes.c_ushort), ("value", ctypes.c_short)]


class _MAT2(ctypes.Structure):
    _fields_ = [("eM11", _FIXED), ("eM12", _FIXED), ("eM21", _FIXED), ("eM22", _FIXED)]


def _read_ttf_family_name(ttf_bytes: bytes) -> str:
    """Extract font family name (nameID 1 or 4) from an OpenType/TrueType 'name' table."""
    if len(ttf_bytes) < 12:
        return ""
    try:
        _, num_tables = struct.unpack_from(">IH", ttf_bytes, 0)
        name_off = name_len = 0
        for i in range(num_tables):
            tag, _, off, length = struct.unpack_from(">4sIII", ttf_bytes, 12 + i * 16)
            if tag == b"name":
                name_off, name_len = off, length
                break
        if not name_off or name_off + 6 > len(ttf_bytes):
            return ""
        _, count, str_off = struct.unpack_from(">HHH", ttf_bytes, name_off)
        best_1 = ""
        best_16 = ""
        for i in range(count):
            rec_pos = name_off + 6 + i * 12
            if rec_pos + 12 > min(len(ttf_bytes), name_off + name_len):
                break
            pid, eid, _, nid, slen, soff = struct.unpack_from(">HHHHHH", ttf_bytes, rec_pos)
            if nid not in (1, 16):
                continue
            raw_pos = name_off + str_off + soff
            if raw_pos + slen > len(ttf_bytes):
                continue
            raw = ttf_bytes[raw_pos : raw_pos + slen]
            if pid == 3 or (pid == 0):
                txt = raw.decode("utf-16-be", errors="ignore").strip("\x00 ").strip()
            elif pid == 1 and eid == 0:
                txt = raw.decode("mac_roman", errors="ignore").strip("\x00 ").strip()
            else:
                continue
            if txt:
                if nid == 16 and not best_16:
                    best_16 = txt
                elif nid == 1 and not best_1:
                    best_1 = txt
        return best_16 or best_1
    except Exception:
        return ""


def _compile_win32_gdi_font(
    family: str,
    *,
    font_file: Path | None = None,
    weight: int = 600,
    italic: int = 0,
) -> CompiledFontPack:
    """Render 36/48/63px 65-level antialiased glyphs via Win32 GDI GetGlyphOutlineW."""
    if sys.platform != "win32":
        return compile_arcade_pixel_font(slant=1 if italic else 0)

    gdi32 = ctypes.windll.gdi32
    FR_PRIVATE = 0x10
    GGO_GRAY8_BITMAP = 6
    GDI_ERROR = 0xFFFFFFFF

    added = 0
    if font_file is not None:
        added = gdi32.AddFontResourceExW(ctypes.c_wchar_p(str(font_file)), FR_PRIVATE, 0)
        if not added:
            raise ValueError(f"Windows konnte die Schriftdatei nicht laden: {font_file.name}")

    hdc = gdi32.CreateCompatibleDC(0)
    if not hdc:
        if added and font_file is not None:
            gdi32.RemoveFontResourceExW(ctypes.c_wchar_p(str(font_file)), FR_PRIVATE, 0)
        raise RuntimeError("CreateCompatibleDC failed")

    mat = _MAT2(_FIXED(0, 1), _FIXED(0, 0), _FIXED(0, 0), _FIXED(0, 1))
    by_size: list[list[GlyphBitmap]] = []
    try:
        for px in FONT_PX_SIZES:
            hfont = gdi32.CreateFontW(
                -int(px),
                0,
                0,
                0,
                int(weight),
                int(italic),
                0,
                0,
                1,  # DEFAULT_CHARSET
                0,
                0,
                5,  # CLEARTYPE/ANTIALIASED_QUALITY
                0,
                ctypes.c_wchar_p(family[:31]),
            )
            if not hfont:
                raise RuntimeError(f"CreateFontW failed for '{family}'")
            old = gdi32.SelectObject(hdc, hfont)
            try:
                glist: list[GlyphBitmap] = []
                for cp in UI_CHARS:
                    gm = _GLYPHMETRICS()
                    needed = gdi32.GetGlyphOutlineW(hdc, cp, GGO_GRAY8_BITMAP, ctypes.byref(gm), 0, None, ctypes.byref(mat))
                    if cp == 32 or needed == GDI_ERROR or needed <= 0 or gm.gmBlackBoxX == 0 or gm.gmBlackBoxY == 0:
                        adv = max(4, min(160, int(gm.gmCellIncX) if needed != GDI_ERROR and gm.gmCellIncX > 0 else px // 3))
                        glist.append(GlyphBitmap(0, 0, adv, 0, 0, b""))
                        continue
                    raw = (ctypes.c_ubyte * needed)()
                    rc = gdi32.GetGlyphOutlineW(hdc, cp, GGO_GRAY8_BITMAP, ctypes.byref(gm), needed, raw, ctypes.byref(mat))
                    if rc == GDI_ERROR:
                        glist.append(GlyphBitmap(0, 0, max(4, px // 3), 0, 0, b""))
                        continue
                    bw = min(160, int(gm.gmBlackBoxX))
                    bh = min(160, int(gm.gmBlackBoxY))
                    pitch = (int(gm.gmBlackBoxX) + 3) & ~3
                    nib = bytearray(bw * bh)
                    for row in range(bh):
                        base = row * pitch
                        out_row = row * bw
                        for col in range(bw):
                            v64 = raw[base + col]
                            nib[out_row + col] = 15 if v64 >= 64 else (v64 * 15 + 32) // 64
                    adv = max(1, min(180, int(gm.gmCellIncX)))
                    gx = max(-120, min(120, int(gm.gmptGlyphOrigin.x)))
                    gy = max(-120, min(120, -int(gm.gmptGlyphOrigin.y)))
                    glist.append(GlyphBitmap(bw, bh, adv, gx, gy, bytes(nib)))
                by_size.append(glist)
            finally:
                gdi32.SelectObject(hdc, old)
                gdi32.DeleteObject(hfont)
    finally:
        gdi32.DeleteDC(hdc)
        if added and font_file is not None:
            gdi32.RemoveFontResourceExW(ctypes.c_wchar_p(str(font_file)), FR_PRIVATE, 0)

    up = (36, 48, 63)
    down = (14, 18, 24)
    data = pack_n3fn_binary((by_size[0], by_size[1], by_size[2]), up=up, down=down)
    _, _, _, wcnt = struct.unpack_from("<4sHHI", data, 0)
    return CompiledFontPack(family, data, wcnt)


def compile_builtin_font(style_id: str) -> CompiledFontPack | None:
    """Compile one of the built-in font styles (None for 'default' stock Roboto)."""
    sid = (style_id or "default").strip().lower()
    if sid in ("default", ""):
        return None
    if sid == "arcade_pixel":
        return compile_arcade_pixel_font(slant=0)
    if sid == "cyber_mono":
        return _compile_win32_gdi_font("Consolas", weight=700)
    if sid == "racing_bold":
        return _compile_win32_gdi_font("Bahnschrift", weight=700, italic=1)
    if sid == "military_hud":
        return _compile_win32_gdi_font("Lucida Console", weight=700)
    return compile_arcade_pixel_font(slant=0)


def compile_custom_font_file(path: str | Path) -> CompiledFontPack:
    """Compile a user-selected .ttf, .otf, .mcm, or .n3font file into an N3FN font pack."""
    p = Path(path)
    if not p.is_file():
        raise FileNotFoundError(f"Schriftdatei nicht gefunden: {p}")
    ext = p.suffix.lower()
    raw = p.read_bytes()
    if ext == ".n3font" or raw[:4] == N3FN_MAGIC:
        ok, msg = validate_n3fn_bytes(raw)
        if not ok:
            raise ValueError(msg)
        _, _, _, wcnt = struct.unpack_from("<4sHHI", raw, 0)
        return CompiledFontPack(p.stem, raw, wcnt)
    if ext == ".mcm" or raw[:7] == b"MAX7456":
        return compile_mcm_font(raw.decode("utf-8", errors="replace"), name=p.stem)
    if ext in (".ttf", ".otf", ".ttc"):
        fam = _read_ttf_family_name(raw) or p.stem
        return _compile_win32_gdi_font(fam, font_file=p, weight=600)
    raise ValueError(f"Nicht unterstütztes Schriftformat '{ext}' (erlaubt: .ttf, .otf, .mcm, .n3font)")


def sync_osd_to_goggles(dev: Any, cfg: OsdConfig, font_bytes: bytes | None = None) -> tuple[bool, str]:
    """Push osd.conf, optional osd_custom.n3font, and field_stream flag to /data/dji/analog/."""
    ok, msg = dev.ensure_scratch()
    if not ok:
        return False, msg
    r_dir = dev.shell("mkdir -p /data/dji/analog")
    if r_dir.returncode != 0:
        return False, f"Konnte /data/dji/analog nicht anlegen: {(r_dir.stderr or r_dir.stdout).strip()}"

    import tempfile

    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)
        conf_file = tmp_dir / OSD_CONF_FILENAME
        conf_file.write_bytes(serialize_osd_conf(cfg).encode("utf-8"))
        r = dev.adb("push", str(conf_file), f"{DEVICE_OSD_CONF}.tmp", timeout=15.0)
        if r.returncode != 0:
            return False, f"OSD-Konfiguration konnte nicht kopiert werden: {(r.stderr or r.stdout).strip()}"
        if font_bytes:
            ok_fn, why = validate_n3fn_bytes(font_bytes)
            if not ok_fn:
                return False, f"Custom-Font Prüfung fehlgeschlagen: {why}"
            fn_file = tmp_dir / OSD_FONT_FILENAME
            fn_file.write_bytes(font_bytes)
            rf = dev.adb("push", str(fn_file), f"{DEVICE_OSD_FONT}.tmp", timeout=20.0)
            if rf.returncode != 0:
                return False, f"Custom-Font konnte nicht kopiert werden: {(rf.stderr or rf.stdout).strip()}"
            r_mv_fn = dev.shell(f"chmod 644 {DEVICE_OSD_FONT}.tmp && mv -f {DEVICE_OSD_FONT}.tmp {DEVICE_OSD_FONT}")
            if r_mv_fn.returncode != 0:
                return False, f"Custom-Font Aktivierung fehlgeschlagen: {(r_mv_fn.stderr or r_mv_fn.stdout).strip()}"
        elif cfg.font_source in ("default", ""):
            dev.shell(f"rm -f {DEVICE_OSD_FONT}")

    # Atomic rename of osd.conf + keep analog.conf strictly upstream-clean (only osd=0/1)
    osd_on = 0 if cfg.mode == OSD_MODE_OFF else 1
    apply_sh = (
        f"chmod 644 {DEVICE_OSD_CONF}.tmp && mv -f {DEVICE_OSD_CONF}.tmp {DEVICE_OSD_CONF} || exit 1\n"
        "CONF=/data/dji/analog/analog.conf\n"
        "if [ -f \"$CONF\" ]; then\n"
        "  grep -v -E '^osd=' \"$CONF\" > \"$CONF.tmp\" 2>/dev/null || true\n"
        f"  printf 'osd=%d\\n' {osd_on} >> \"$CONF.tmp\"\n"
        "  mv -f \"$CONF.tmp\" \"$CONF\"\n"
        "fi\n"
        "sync\n"
        "echo SYNC_OK\n"
    )
    r_fin = dev.shell(apply_sh, timeout=10.0)
    if r_fin.returncode != 0 or "SYNC_OK" not in (r_fin.stdout or ""):
        return False, f"OSD konnte auf den Goggles nicht aktiviert werden: {(r_fin.stderr or r_fin.stdout).strip()}"
    return True, "Custom-OSD, Font, Boost & Handy-Stream erfolgreich auf die Goggles synchronisiert!"


def encode_qr_matrix(text: str) -> list[list[bool]]:
    """Pure-Python ISO/IEC 18004 QR Code Version 3-L (29x29, up to 53 bytes) for offline UI scanning."""
    raw = text.encode("utf-8")[:53]
    bits: list[int] = [0, 1, 0, 0]  # Byte mode (0100)
    for shift in range(7, -1, -1):
        bits.append((len(raw) >> shift) & 1)
    for b in raw:
        for shift in range(7, -1, -1):
            bits.append((b >> shift) & 1)
    for _ in range(min(4, 55 * 8 - len(bits))):
        bits.append(0)
    while len(bits) % 8:
        bits.append(0)
    data: list[int] = []
    for i in range(0, len(bits), 8):
        v = 0
        for bit in bits[i : i + 8]:
            v = (v << 1) | bit
        data.append(v)
    pads = (0xEC, 0x11)
    while len(data) < 55:
        data.append(pads[(len(data) - len(bits) // 8) % 2])

    exp = [0] * 512
    log = [0] * 256
    x = 1
    for i in range(255):
        exp[i] = x
        log[x] = i
        x <<= 1
        if x & 0x100:
            x ^= 0x11D
    for i in range(255, 512):
        exp[i] = exp[i - 255]

    gen = [1]
    for i in range(15):
        nxt = [0] * (len(gen) + 1)
        for j, gv in enumerate(gen):
            nxt[j] ^= gv
            nxt[j + 1] ^= 0 if gv == 0 else exp[log[gv] + i]
        gen = nxt

    rem = [0] * 15
    for byte in data:
        factor = byte ^ rem[0]
        rem = rem[1:] + [0]
        if factor:
            lf = log[factor]
            for j in range(15):
                rem[j] ^= exp[lf + log[gen[j + 1]]]

    codewords = data + rem
    stream: list[int] = []
    for cw in codewords:
        for shift in range(7, -1, -1):
            stream.append((cw >> shift) & 1)
    for _ in range(7):
        stream.append(0)

    n = 29
    mat = [[False] * n for _ in range(n)]
    rsv = [[False] * n for _ in range(n)]

    def put_finder(r0: int, c0: int) -> None:
        for dr in range(-1, 8):
            for dc in range(-1, 8):
                r, c = r0 + dr, c0 + dc
                if 0 <= r < n and 0 <= c < n:
                    on = (0 <= dr <= 6 and (dr in (0, 6) or dc in (0, 6))) or (2 <= dr <= 4 and 2 <= dc <= 4)
                    if not (0 <= dr <= 6 and 0 <= dc <= 6):
                        on = False
                    mat[r][c] = on
                    rsv[r][c] = True

    put_finder(0, 0)
    put_finder(0, n - 7)
    put_finder(n - 7, 0)

    for dr in range(-2, 3):
        for dc in range(-2, 3):
            r, c = 22 + dr, 22 + dc
            mat[r][c] = max(abs(dr), abs(dc)) in (0, 2)
            rsv[r][c] = True

    for i in range(8, n - 8):
        mat[6][i] = mat[i][6] = (i % 2 == 0)
        rsv[6][i] = rsv[i][6] = True

    for i in range(9):
        if i != 6:
            rsv[8][i] = rsv[i][8] = True
    for i in range(8):
        rsv[8][n - 1 - i] = rsv[n - 1 - i][8] = True
    mat[n - 8][8] = True
    rsv[n - 8][8] = True

    idx = 0
    up = True
    col = n - 1
    while col > 0:
        if col == 6:
            col -= 1
        rows = range(n - 1, -1, -1) if up else range(n)
        for r in rows:
            for c in (col, col - 1):
                if not rsv[r][c]:
                    bit = stream[idx] if idx < len(stream) else 0
                    idx += 1
                    if (r + c) % 2 == 0:
                        bit ^= 1
                    mat[r][c] = bool(bit)
        up = not up
        col -= 2

    fmt_data = 0b01000  # EC Level L (01) + Mask 0 (000)
    d = fmt_data << 10
    for shift in range(4, -1, -1):
        if d & (1 << (shift + 10)):
            d ^= 0b10100110111 << shift
    fmt = ((fmt_data << 10) | d) ^ 0b101010000010010
    fbits = [bool((fmt >> i) & 1) for i in range(15)]

    pos_tl = [(8, 0), (8, 1), (8, 2), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8),
              (7, 8), (5, 8), (4, 8), (3, 8), (2, 8), (1, 8), (0, 8)]
    for i, (r, c) in enumerate(pos_tl):
        mat[r][c] = fbits[i]
    for i in range(7):
        mat[n - 1 - i][8] = fbits[i]
    for i in range(7, 15):
        mat[8][n - 15 + i] = fbits[i]
    return mat
