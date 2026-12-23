# SPDX-License-Identifier: GPL-3.0-or-later
"""100 % brick-safe DJI Goggles Integra (e3t_zv901) & Goggles 2 (e3t_zv900) HaloOS integration.

Strict safety guarantees:
- NEVER touches /vendor, /system, /boot, /data/enable_uvc, or /blackbox/halo/halo_boot.sh.
- NEVER fires N3's blackbox 19/31 USB RCE or Sparrow2 binaries at an Integra/Goggles 2.
- Only performs read-only ADB telemetry/status checks, pushes standard Betaflight/HaloOS
  font PNG sheets (`font_24x36.png` & `font_36x54.png`) into `/blackbox/halo/fonts/bf_bn3_<slug>/`,
  and optionally toggles HaloOS's own `/blackbox/halo/halo_fastusb.sh`.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from typing import Callable
import zlib

from .config import StreamConfig
from .custom_osd import (
    BUILTIN_FONT_STYLES,
    N3FN_HEADER_BYTES,
    N3FN_REC_BYTES,
    UI_CHARS,
    compile_builtin_font,
    validate_n3fn_bytes,
)
from .paths import find_adb

HALO_DEVICE_IDS = frozenset({"e3t_zv901", "e3t_zv900", "e3t_zv900_a"})
HALO_ROOT = "/blackbox/halo"
HALO_FONTS_DIR = "/blackbox/halo/fonts"
HALO_FASTUSB_SH = "/blackbox/halo/halo_fastusb.sh"
HALO_ANALOG_SH = "/blackbox/halo/halo_analog.sh"
HALO_ANALOG_SH_BACKUP = "/blackbox/halo/halo_analog.sh.bn3.bak"
HALO_FONT_SLOTS = 256  # Standard Betaflight / WTFOS / HaloOS vertical strip: 256 glyphs
_BUF_COUNT_RE = re.compile(r'((?:\\?")bufferCount(?:\\?"):)(\d+)')


@dataclass(frozen=True)
class IntegraInfo:
    """Read-only snapshot of a connected DJI Goggles Integra / Goggles 2."""

    connected: bool = False
    serial: str = ""
    device_id: str = ""
    product_name: str = ""
    build_id: str = ""
    halo_installed: bool = False
    halo_version: str = ""
    usb_config: str = ""
    usb_state: str = ""
    fastusb_active: bool = False
    battery_mv: int | None = None
    battery_pct: int | None = None
    fonts_installed: tuple[str, ...] = ()
    analog_buffer_count: int | None = None
    analog_backup_exists: bool = False
    error: str = ""

    @property
    def summary_line(self) -> str:
        if not self.connected:
            return self.error or "Keine DJI Goggles Integra / Goggles 2 über ADB erkannt."
        halo_str = f"HaloOS {self.halo_version or 'aktiv'}" if self.halo_installed else "Stock (kein HaloOS)"
        usb_str = "Fast-USB Video" if self.fastusb_active else (self.usb_state or self.usb_config or "uvc,adb")
        bat_str = (
            f" • {self.battery_mv / 1000:.2f}V ({self.battery_pct}%)"
            if self.battery_mv and self.battery_pct is not None
            else (f" • {self.battery_pct}%" if self.battery_pct is not None else "")
        )
        buf_str = (
            f" • Analog-Buffer: {self.analog_buffer_count}"
            + (" (Low-Latency)" if self.analog_buffer_count and self.analog_buffer_count < 4 else " (Stock)")
            if self.analog_buffer_count is not None
            else ""
        )
        return f"{self.product_name} ({self.device_id}) • {halo_str} • USB: {usb_str}{bat_str}{buf_str}"


def is_integra_or_g2_device_id(dev_id: str) -> bool:
    return (dev_id or "").strip().lower() in HALO_DEVICE_IDS


def guard_block_n3_operation_on_integra(dev_id: str, op_name: str) -> tuple[bool, str]:
    """Fail-closed brick-safety guard blocking N3-only operations on Integra / Goggles 2."""
    if is_integra_or_g2_device_id(dev_id):
        return False, (
            f"BRICK-SAFETY BLOCK: '{op_name}' ist nur für DJI Goggles N3 (e3t_zv300) zulässig, "
            f"nicht für {dev_id} (Goggles Integra/2 haben keine Recovery-Partition). "
            "Nutze für die Integra ausschließlich die sicheren HaloOS-Funktionen im OSD-Tab."
        )
    return True, ""


def _product_label(dev_id: str) -> str:
    d = (dev_id or "").strip().lower()
    if d == "e3t_zv901":
        return "DJI Goggles Integra"
    if d in ("e3t_zv900", "e3t_zv900_a"):
        return "DJI Goggles 2"
    return dev_id or "Unknown"


def _run_adb(
    adb_exe: str,
    args: list[str],
    *,
    timeout: float = 10.0,
    runner: Callable[..., subprocess.CompletedProcess] | None = None,
) -> subprocess.CompletedProcess:
    if runner is not None:
        return runner([adb_exe, *args], timeout=timeout)
    flags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
    return subprocess.run(
        [adb_exe, *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
        creationflags=flags,
    )


def find_integra_serial(
    cfg: StreamConfig | None = None,
    *,
    adb_exe: str = "",
    runner: Callable[..., subprocess.CompletedProcess] | None = None,
) -> tuple[str, str]:
    """Scan online ADB devices and return ``(serial, ro.product.device)`` for an Integra/G2, or ``('', '')``."""
    exe = adb_exe or find_adb(cfg.adb_path if cfg else "")
    try:
        r = _run_adb(exe, ["devices"], timeout=5.0, runner=runner)
    except Exception:
        return "", ""
    if r.returncode != 0:
        return "", ""
    serials: list[str] = []
    for line in (r.stdout or "").splitlines()[1:]:
        parts = line.strip().split()
        if len(parts) >= 2 and parts[1] == "device":
            serials.append(parts[0])
    for ser in serials:
        try:
            pr = _run_adb(exe, ["-s", ser, "shell", "getprop ro.product.device"], timeout=4.0, runner=runner)
        except Exception:
            continue
        if pr.returncode == 0:
            dev_id = (pr.stdout or "").strip().splitlines()[0].strip() if (pr.stdout or "").strip() else ""
            if is_integra_or_g2_device_id(dev_id):
                return ser, dev_id
    return "", ""


def detect_integra(
    cfg: StreamConfig | None = None,
    *,
    adb_exe: str = "",
    runner: Callable[..., subprocess.CompletedProcess] | None = None,
) -> IntegraInfo:
    """Read-only probe of a connected DJI Goggles Integra / Goggles 2 over ADB."""
    exe = adb_exe or find_adb(cfg.adb_path if cfg else "")
    serial, dev_id = find_integra_serial(cfg, adb_exe=exe, runner=runner)
    if not serial:
        return IntegraInfo(connected=False)

    probe_sh = (
        "echo DEV=$(getprop ro.product.device); "
        "echo BUILD=$(getprop ro.build.display.id); "
        "echo USBCFG=$(getprop sys.usb.config); "
        "echo USBST=$(getprop sys.usb.state); "
        f"[ -d {HALO_ROOT} ] && echo HALO=1 || echo HALO=0; "
        f"echo HVER=$(cat {HALO_ROOT}/.halo_version 2>/dev/null | head -n 1); "
        f"[ -f {HALO_ROOT}/fastusb_on ] && echo FUSB=1 || echo FUSB=0; "
        f"echo FONTS=$(ls -1 {HALO_FONTS_DIR} 2>/dev/null | tr '\\n' ','); "
        f"echo ABUF=$(grep -o 'bufferCount\\\\\"*:[0-9]*' {HALO_ANALOG_SH} 2>/dev/null | head -n 1); "
        f"[ -f {HALO_ANALOG_SH_BACKUP} ] && echo ABAK=1 || echo ABAK=0; "
        "echo BAT=$(tail -c 2097152 /blackbox/system/system.log 2>/dev/null "
        "| grep 'IntegratedBatteryManager: voltage\\[' | tail -n 1)"
    )
    try:
        r = _run_adb(exe, ["-s", serial, "shell", probe_sh], timeout=8.0, runner=runner)
    except Exception as exc:
        return IntegraInfo(connected=False, error=f"Integra ADB-Abfrage fehlgeschlagen: {exc}")
    if r.returncode != 0:
        return IntegraInfo(connected=False, error=(r.stderr or r.stdout or "Integra ADB error").strip())

    kv: dict[str, str] = {}
    for line in (r.stdout or "").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            kv[k.strip()] = v.strip()

    real_dev = kv.get("DEV") or dev_id
    if not is_integra_or_g2_device_id(real_dev):
        return IntegraInfo(connected=False)

    bat_mv: int | None = None
    bat_pct: int | None = None
    bat_line = kv.get("BAT", "")
    m_v = re.search(r"voltage\[([0-9.]+)V\]", bat_line)
    if m_v:
        try:
            bat_mv = int(round(float(m_v.group(1)) * 1000))
        except ValueError:
            pass
    m_p = re.search(r"percent\[(\d+)\]", bat_line)
    if m_p:
        bat_pct = int(m_p.group(1))

    fonts = tuple(f.strip() for f in kv.get("FONTS", "").split(",") if f.strip())
    abuf_val: int | None = None
    m_buf = re.search(r":(\d+)", kv.get("ABUF", ""))
    if m_buf:
        abuf_val = int(m_buf.group(1))
    return IntegraInfo(
        connected=True,
        serial=serial,
        device_id=real_dev,
        product_name=_product_label(real_dev),
        build_id=kv.get("BUILD", ""),
        halo_installed=kv.get("HALO") == "1",
        halo_version=kv.get("HVER", ""),
        usb_config=kv.get("USBCFG", ""),
        usb_state=kv.get("USBST", ""),
        fastusb_active=kv.get("FUSB") == "1",
        battery_mv=bat_mv,
        battery_pct=bat_pct,
        fonts_installed=fonts,
        analog_buffer_count=abuf_val,
        analog_backup_exists=kv.get("ABAK") == "1",
    )


# ---------------------------------------------------------------------------
# Pure-Python HaloOS / Betaflight HD OSD PNG Font Sheet Compiler
# ---------------------------------------------------------------------------

def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    body = tag + payload
    crc = zlib.crc32(body) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + body + struct.pack(">I", crc)


def encode_rgba_png(width: int, height: int, rgba: bytes | bytearray) -> bytes:
    """Encode an 8-bit RGBA image to a valid PNG file using only Python stdlib."""
    stride = width * 4
    if len(rgba) != stride * height:
        raise ValueError(f"RGBA buffer size mismatch: got {len(rgba)}, expected {stride * height}")
    raw = bytearray((stride + 1) * height)
    mv = memoryview(rgba)
    dst_off = 0
    for y in range(height):
        raw[dst_off] = 0  # Filter type 0 (None)
        raw[dst_off + 1 : dst_off + 1 + stride] = mv[y * stride : (y + 1) * stride]
        dst_off += stride + 1
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=6)
    return b"\x89PNG\r\n\x1a\n" + _png_chunk(b"IHDR", ihdr) + _png_chunk(b"IDAT", idat) + _png_chunk(b"IEND", b"")


def _parse_n3fn_tier(data: bytes, tier: int) -> dict[int, tuple[int, int, int, int, bytes]]:
    """Decode one size tier (0=36px, 1=48px, 2=63px) of an N3FN binary into {cp: (w, h, x, y, nibbles)}."""
    ok, msg = validate_n3fn_bytes(data)
    if not ok:
        raise ValueError(f"Invalid N3FN binary: {msg}")
    gcnt = len(UI_CHARS)
    word_off = N3FN_HEADER_BYTES + 3 * gcnt * N3FN_REC_BYTES
    _, _, wcnt = struct.unpack_from("<HHI", data, 4)
    words = struct.unpack_from(f"<{wcnt}I", data, word_off)

    out: dict[int, tuple[int, int, int, int, bytes]] = {}
    rec_base = N3FN_HEADER_BYTES + tier * gcnt * N3FN_REC_BYTES
    for idx, cp in enumerate(UI_CHARS):
        w, h, _adv, gx, gy, _, at = struct.unpack_from("<BBBbb3sI", data, rec_base + idx * N3FN_REC_BYTES)
        if w == 0 or h == 0:
            out[cp] = (0, 0, gx, gy, b"")
            continue
        npx = w * h
        nib = bytearray(npx)
        for p in range(npx):
            nib_idx = at + p
            nib[p] = (words[nib_idx >> 3] >> ((nib_idx & 7) << 2)) & 0xF
        out[cp] = (w, h, gx, gy, bytes(nib))
    return out


def _hex_to_rgb(hex_color: str) -> tuple[int, int, int]:
    s = (hex_color or "#FFFFFF").strip().lstrip("#")
    if len(s) == 6:
        try:
            return int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16)
        except ValueError:
            pass
    return 255, 255, 255


def _render_halo_strip(
    glyphs: dict[int, tuple[int, int, int, int, bytes]],
    cell_w: int,
    cell_h: int,
    fg_rgb: tuple[int, int, int] = (255, 255, 255),
    outline_rgb: tuple[int, int, int] = (0, 0, 0),
) -> bytes:
    """Render a 256-glyph vertical HaloOS / Betaflight HD OSD RGBA PNG sheet."""
    sheet_h = cell_h * HALO_FONT_SLOTS
    rgba = bytearray(cell_w * sheet_h * 4)
    pad_x = 2 if cell_w <= 24 else 3
    pad_y = 3 if cell_h <= 36 else 4
    inner_w = cell_w - 2 * pad_x
    inner_h = cell_h - 2 * pad_y
    outline_r = 1 if cell_w <= 24 else 2

    # Compute uniform reference cap height from uppercase 'H'/'0' so punctuation stays properly scaled
    ref_heights = [glyphs[cp][1] for cp in (72, 48, 65) if cp in glyphs and glyphs[cp][1] > 0]
    ref_h = max(ref_heights) if ref_heights else max(1, inner_h)
    base_scale = inner_h / float(ref_h)
    baseline_y = cell_h - pad_y - max(2, cell_h // 9)

    fg_r, fg_g, fg_b = fg_rgb
    ol_r, ol_g, ol_b = outline_rgb

    def _paint_tile(slot: int, alpha_grid: bytearray) -> None:
        # Build dark outline dilation mask around non-zero glyph pixels for crisp sky readability
        tile_y0 = slot * cell_h
        for ty in range(cell_h):
            row_off = ty * cell_w
            dst_row = (tile_y0 + ty) * cell_w * 4
            for tx in range(cell_w):
                a_fg = alpha_grid[row_off + tx]
                if a_fg >= 220:
                    off = dst_row + tx * 4
                    rgba[off] = fg_r
                    rgba[off + 1] = fg_g
                    rgba[off + 2] = fg_b
                    rgba[off + 3] = 255
                    continue
                # Check neighborhood for dark crisp Betaflight outline
                max_nb = 0
                y_lo = max(0, ty - outline_r)
                y_hi = min(cell_h - 1, ty + outline_r)
                x_lo = max(0, tx - outline_r)
                x_hi = min(cell_w - 1, tx + outline_r)
                for ny in range(y_lo, y_hi + 1):
                    nrow = ny * cell_w
                    for nx in range(x_lo, x_hi + 1):
                        v = alpha_grid[nrow + nx]
                        if v > max_nb:
                            max_nb = v
                            if max_nb >= 200:
                                break
                    if max_nb >= 200:
                        break
                if a_fg == 0 and max_nb < 48:
                    continue
                # Composite foreground over black outline
                a_out = min(255, int(max_nb * 0.92))
                if a_fg > 0:
                    w_fg = a_fg / 255.0
                    a_tot = max(a_fg, a_out)
                    r = int(round(fg_r * w_fg + ol_r * (1.0 - w_fg)))
                    g = int(round(fg_g * w_fg + ol_g * (1.0 - w_fg)))
                    b = int(round(fg_b * w_fg + ol_b * (1.0 - w_fg)))
                    off = dst_row + tx * 4
                    rgba[off] = r
                    rgba[off + 1] = g
                    rgba[off + 2] = b
                    rgba[off + 3] = a_tot
                else:
                    off = dst_row + tx * 4
                    rgba[off] = ol_r
                    rgba[off + 1] = ol_g
                    rgba[off + 2] = ol_b
                    rgba[off + 3] = a_out

    for cp in range(33, 127):
        g = glyphs.get(cp)
        if not g:
            continue
        gw, gh, _gx, gy, nibs = g
        if gw == 0 or gh == 0 or not nibs:
            continue
        # Preserve relative scale across letters, shrinking horizontally only if wider than cell
        scale = min(base_scale, inner_w / float(gw), inner_h / float(gh))
        dw = max(1, min(inner_w, int(round(gw * scale))))
        dh = max(1, min(inner_h, int(round(gh * scale))))
        ox = (cell_w - dw) // 2
        # Baseline-aligned placement using glyph top bearing gy (negative above baseline)
        oy = int(round(baseline_y + gy * scale))
        oy = max(pad_y, min(cell_h - pad_y - dh, oy))

        alpha_grid = bytearray(cell_w * cell_h)
        sx_ratio = gw / float(dw)
        sy_ratio = gh / float(dh)
        for dy in range(dh):
            sy_f = (dy + 0.5) * sy_ratio - 0.5
            sy0 = max(0, min(gh - 1, int(sy_f)))
            sy1 = min(gh - 1, sy0 + 1)
            fy = max(0.0, min(1.0, sy_f - sy0))
            r0 = sy0 * gw
            r1 = sy1 * gw
            dst_r = (oy + dy) * cell_w
            for dx in range(dw):
                sx_f = (dx + 0.5) * sx_ratio - 0.5
                sx0 = max(0, min(gw - 1, int(sx_f)))
                sx1 = min(gw - 1, sx0 + 1)
                fx = max(0.0, min(1.0, sx_f - sx0))
                v00 = nibs[r0 + sx0]
                v10 = nibs[r0 + sx1]
                v01 = nibs[r1 + sx0]
                v11 = nibs[r1 + sx1]
                val = (
                    (v00 * (1.0 - fx) + v10 * fx) * (1.0 - fy)
                    + (v01 * (1.0 - fx) + v11 * fx) * fy
                )
                a = int(round(val * 17.0))
                if a > 255:
                    a = 255
                alpha_grid[dst_r + ox + dx] = a
        _paint_tile(cp, alpha_grid)

    # Add crisp Betaflight crosshair (0x72) and battery-level bars (0x90..0x96) so HUD icons are never blank
    ch_grid = bytearray(cell_w * cell_h)
    cx, cy = cell_w // 2, cell_h // 2
    arm = max(4, cell_w // 3)
    for dx in range(-arm, arm + 1):
        if abs(dx) >= 2:
            ch_grid[cy * cell_w + (cx + dx)] = 255
    for dy in range(-arm, arm + 1):
        if abs(dy) >= 2:
            ch_grid[(cy + dy) * cell_w + cx] = 255
    ch_grid[cy * cell_w + cx] = 255
    _paint_tile(0x72, ch_grid)

    for lvl in range(7):  # 0x90 (full) .. 0x96 (empty)
        b_grid = bytearray(cell_w * cell_h)
        bx0, bx1 = pad_x + 2, cell_w - pad_x - 2
        by0, by1 = pad_y + 4, cell_h - pad_y - 3
        # Battery cap
        for x in range(cx - 2, cx + 3):
            for y in range(max(1, by0 - 3), by0):
                b_grid[y * cell_w + x] = 255
        # Outline
        for x in range(bx0, bx1 + 1):
            b_grid[by0 * cell_w + x] = 255
            b_grid[by1 * cell_w + x] = 255
        for y in range(by0, by1 + 1):
            b_grid[y * cell_w + bx0] = 255
            b_grid[y * cell_w + bx1] = 255
        # Fill fraction
        fill_frac = max(0.0, (6 - lvl) / 6.0)
        inner_bh = max(1, (by1 - by0 - 3))
        fill_h = int(round(inner_bh * fill_frac))
        for y in range(by1 - 1 - fill_h, by1 - 1):
            for x in range(bx0 + 2, bx1 - 1):
                b_grid[y * cell_w + x] = 255
        _paint_tile(0x90 + lvl, b_grid)

    return encode_rgba_png(cell_w, sheet_h, rgba)


def export_n3font_to_halo_pngs(
    n3font_bytes: bytes,
    *,
    fg_color: str = "#FFFFFF",
) -> tuple[bytes, bytes]:
    """Convert any validated N3FN font pack into HaloOS `(font_24x36.png, font_36x54.png)` bytes."""
    fg_rgb = _hex_to_rgb(fg_color)
    g_small = _parse_n3fn_tier(n3font_bytes, 0)
    g_text = _parse_n3fn_tier(n3font_bytes, 1)
    png_24x36 = _render_halo_strip(g_small, 24, 36, fg_rgb=fg_rgb)
    png_36x54 = _render_halo_strip(g_text, 36, 54, fg_rgb=fg_rgb)
    return png_24x36, png_36x54


def halo_font_folder_name(style_id: str) -> str:
    """Deterministic safe HaloOS folder name under `/blackbox/halo/fonts/`."""
    slug = re.sub(r"[^a-z0-9_]+", "_", (style_id or "custom").strip().lower()).strip("_") or "custom"
    # Prefix with bf_ so HaloOS Betaflight OSD picker lists it automatically
    return f"bf_bn3_{slug[:28]}"


def export_builtin_font_to_halo_pngs(
    style_id: str,
    *,
    fg_color: str = "#FFFFFF",
) -> tuple[str, bytes, bytes]:
    """Compile one of our 30 built-in custom fonts directly to HaloOS `(folder_name, png_24x36, png_36x54)`."""
    pack = compile_builtin_font(style_id)
    if pack is None:
        # 'default' fallback -> use clean rubik_modern/cyber_mono procedural pack
        pack = compile_builtin_font("cyber_mono")
        assert pack is not None
    p24, p36 = export_n3font_to_halo_pngs(pack.data, fg_color=fg_color)
    return halo_font_folder_name(style_id), p24, p36


def export_halo_fonts_to_folder(
    dest_root: Path,
    font_ids: list[str] | tuple[str, ...] | None = None,
    *,
    fg_color: str = "#FFFFFF",
) -> list[Path]:
    """Write HaloOS font folders (`font_24x36.png` + `font_36x54.png`) to a local directory or SD card."""
    ids = list(font_ids) if font_ids else [fid for fid, _ in BUILTIN_FONT_STYLES if fid != "default"]
    dest_root.mkdir(parents=True, exist_ok=True)
    created: list[Path] = []
    for fid in ids:
        folder_name, p24, p36 = export_builtin_font_to_halo_pngs(fid, fg_color=fg_color)
        fdir = dest_root / folder_name
        fdir.mkdir(parents=True, exist_ok=True)
        (fdir / "font_24x36.png").write_bytes(p24)
        (fdir / "font_36x54.png").write_bytes(p36)
        created.append(fdir)
    return created


def sync_halo_font_bytes_to_integra(
    folder_name: str,
    png_24x36: bytes,
    png_36x54: bytes,
    cfg: StreamConfig | None = None,
    *,
    adb_exe: str = "",
    runner: Callable[..., subprocess.CompletedProcess] | None = None,
    on_log: Callable[[str], None] | None = None,
) -> tuple[bool, str]:
    """Push `font_24x36.png` & `font_36x54.png` safely into `/blackbox/halo/fonts/<folder_name>/`."""
    safe_name = re.sub(r"[^A-Za-z0-9_.-]+", "_", folder_name).strip("._")
    if not safe_name:
        return False, "Ungültiger HaloOS-Font-Ordnername."

    exe = adb_exe or find_adb(cfg.adb_path if cfg else "")
    info = detect_integra(cfg, adb_exe=exe, runner=runner)
    if not info.connected:
        return False, "Keine DJI Goggles Integra / Goggles 2 über ADB erkannt (USB-C anschließen, HaloOS aktiv)."
    if not info.halo_installed:
        return False, f"{info.product_name} erkannt, aber /blackbox/halo fehlt (bitte zuerst HaloOS installieren)."

    remote_dir = f"{HALO_FONTS_DIR}/{safe_name}"
    r_mk = _run_adb(exe, ["-s", info.serial, "shell", f"mkdir -p {remote_dir}"], timeout=8.0, runner=runner)
    if r_mk.returncode != 0:
        return False, f"Konnte {remote_dir} nicht anlegen: {(r_mk.stderr or r_mk.stdout).strip()}"

    with tempfile.TemporaryDirectory(prefix="halo_font_") as tmp:
        f24 = Path(tmp) / "font_24x36.png"
        f36 = Path(tmp) / "font_36x54.png"
        f24.write_bytes(png_24x36)
        f36.write_bytes(png_36x54)
        for local_f in (f24, f36):
            r_push = _run_adb(
                exe,
                ["-s", info.serial, "push", str(local_f), f"{remote_dir}/{local_f.name}"],
                timeout=15.0,
                runner=runner,
            )
            if r_push.returncode != 0:
                return False, f"ADB push fehlgeschlagen ({local_f.name}): {(r_push.stderr or r_push.stdout).strip()}"

    _run_adb(
        exe,
        ["-s", info.serial, "shell", f"chmod 644 {remote_dir}/font_24x36.png {remote_dir}/font_36x54.png"],
        timeout=8.0,
        runner=runner,
    )
    msg = (
        f"Integra HaloOS Font '{safe_name}' gespeichert ({remote_dir}) — "
        "0 /vendor-Writes, in HaloOS unter OSD -> Font auswählbar!"
    )
    if on_log:
        on_log(msg)
    return True, msg


def sync_all_builtin_fonts_to_integra(
    cfg: StreamConfig | None = None,
    *,
    fg_color: str = "#FFFFFF",
    adb_exe: str = "",
    runner: Callable[..., subprocess.CompletedProcess] | None = None,
    on_log: Callable[[str], None] | None = None,
    on_progress: Callable[[int, int, str], None] | None = None,
) -> tuple[bool, str]:
    """Compile and push all 30 Better Open N3 custom fonts to `/blackbox/halo/fonts/` on Integra."""
    exe = adb_exe or find_adb(cfg.adb_path if cfg else "")
    info = detect_integra(cfg, adb_exe=exe, runner=runner)
    if not info.connected:
        return False, "Keine DJI Goggles Integra / Goggles 2 über ADB erkannt."
    if not info.halo_installed:
        return False, f"{info.product_name} erkannt, aber /blackbox/halo fehlt."

    ids = [fid for fid, _ in BUILTIN_FONT_STYLES if fid != "default"]
    total = len(ids)
    pushed = 0
    for idx, fid in enumerate(ids, start=1):
        if on_progress:
            on_progress(idx, total, fid)
        folder_name, p24, p36 = export_builtin_font_to_halo_pngs(fid, fg_color=fg_color)
        ok, err = sync_halo_font_bytes_to_integra(
            folder_name,
            p24,
            p36,
            cfg,
            adb_exe=exe,
            runner=runner,
            on_log=None,
        )
        if not ok:
            return False, f"Abbruch nach {pushed}/{total} Fonts ({fid}): {err}"
        pushed += 1
    msg = f"Alle {pushed} Better Open N3 Custom Fonts erfolgreich auf {info.product_name} (/blackbox/halo/fonts/) gespeichert!"
    if on_log:
        on_log(msg)
    return True, msg


def set_integra_fastusb(
    enable: bool,
    cfg: StreamConfig | None = None,
    *,
    adb_exe: str = "",
    runner: Callable[..., subprocess.CompletedProcess] | None = None,
) -> tuple[bool, str]:
    """Safely toggle HaloOS's own `halo_fastusb.sh on|off` for high-bitrate Android USB video."""
    exe = adb_exe or find_adb(cfg.adb_path if cfg else "")
    info = detect_integra(cfg, adb_exe=exe, runner=runner)
    if not info.connected:
        return False, "Keine DJI Goggles Integra / Goggles 2 über ADB erkannt."
    if not info.halo_installed:
        return False, "HaloOS nicht auf der Brille gefunden."
    action = "on" if enable else "off"
    r = _run_adb(
        exe,
        ["-s", info.serial, "shell", f"[ -f {HALO_FASTUSB_SH} ] && /system/bin/sh {HALO_FASTUSB_SH} {action}"],
        timeout=25.0,
        runner=runner,
    )
    if r.returncode != 0:
        return False, f"halo_fastusb.sh {action} fehlgeschlagen: {(r.stderr or r.stdout).strip()}"
    return True, f"HaloOS Fast USB Video {'aktiviert' if enable else 'deaktiviert'} (bis Neustart)."


# ---------------------------------------------------------------------------
# Brick-Safe HaloOS Analog-Latency Live-Patch (halo_analog.sh bufferCount)
# ---------------------------------------------------------------------------

def patch_halo_analog_buffer_count_text(script_text: str, target_buffers: int) -> tuple[str, int]:
    """Rewrite `bufferCount` inside HaloOS `halo_analog.sh` without altering any other line."""
    val = int(target_buffers)
    if val not in (2, 3, 4):
        raise ValueError(f"Ungültige Pufferanzahl {val} (erlaubt: 2, 3 oder 4).")
    normalized = script_text.replace("\r\n", "\n")
    patched, count = _BUF_COUNT_RE.subn(rf"\g<1>{val}", normalized)
    if count < 1:
        raise ValueError("Kein 'bufferCount' in halo_analog.sh gefunden — Datei unverändert gelassen.")
    return patched, count


def apply_integra_analog_latency_patch(
    target_buffers: int,
    cfg: StreamConfig | None = None,
    *,
    adb_exe: str = "",
    runner: Callable[..., subprocess.CompletedProcess] | None = None,
    on_log: Callable[[str], None] | None = None,
) -> tuple[bool, str]:
    """Apply the reversible Analog-Latency Live-Patch (`bufferCount` 4 -> 2/3) to `/blackbox/halo/halo_analog.sh`.

    Safety:
    - Keeps an untouched original copy at `/blackbox/halo/halo_analog.sh.bn3.bak`.
    - Validates patched shell syntax with `sh -n` on the goggles BEFORE atomically replacing `halo_analog.sh`.
    - Never touches `/vendor`, `/system`, `/boot`, `/data/enable_uvc`, or `halo_boot.sh`.
    """
    val = int(target_buffers)
    if val not in (2, 3, 4):
        return False, "Erlaubte Werte für Analog-Buffer sind 2 (Race), 3 (Balanced) oder 4 (Stock)."

    exe = adb_exe or find_adb(cfg.adb_path if cfg else "")
    info = detect_integra(cfg, adb_exe=exe, runner=runner)
    if not info.connected:
        return False, "Keine DJI Goggles Integra / Goggles 2 über ADB erkannt."
    if not info.halo_installed:
        return False, f"{info.product_name} erkannt, aber /blackbox/halo fehlt."

    r_read = _run_adb(
        exe,
        ["-s", info.serial, "shell", f"[ -f {HALO_ANALOG_SH} ] && cat {HALO_ANALOG_SH}"],
        timeout=10.0,
        runner=runner,
    )
    if r_read.returncode != 0 or not (r_read.stdout or "").strip():
        return False, f"{HALO_ANALOG_SH} konnte nicht gelesen werden (HaloOS-Analog installiert?)."

    try:
        patched_text, count = patch_halo_analog_buffer_count_text(r_read.stdout, val)
    except ValueError as exc:
        return False, str(exc)

    # Create immutable original backup once if absent
    r_bak = _run_adb(
        exe,
        [
            "-s",
            info.serial,
            "shell",
            f"[ -f {HALO_ANALOG_SH_BACKUP} ] || cp -p {HALO_ANALOG_SH} {HALO_ANALOG_SH_BACKUP}",
        ],
        timeout=8.0,
        runner=runner,
    )
    if r_bak.returncode != 0:
        return False, f"Backup {HALO_ANALOG_SH_BACKUP} fehlgeschlagen: {(r_bak.stderr or r_bak.stdout).strip()}"

    remote_tmp = f"{HALO_ROOT}/.halo_analog.sh.bn3.tmp"
    with tempfile.TemporaryDirectory(prefix="halo_lat_") as tmp:
        local_tmp = Path(tmp) / "halo_analog.sh"
        local_tmp.write_bytes(patched_text.encode("utf-8"))
        r_push = _run_adb(exe, ["-s", info.serial, "push", str(local_tmp), remote_tmp], timeout=12.0, runner=runner)
        if r_push.returncode != 0:
            return False, f"ADB push fehlgeschlagen: {(r_push.stderr or r_push.stdout).strip()}"

    # Syntax-check on device BEFORE atomic swap!
    commit_sh = (
        f"if /system/bin/sh -n {remote_tmp} 2>/dev/null; then "
        f"chmod 755 {remote_tmp} && mv -f {remote_tmp} {HALO_ANALOG_SH} && echo PATCH_OK; "
        f"else rm -f {remote_tmp}; echo SYNTAX_ERR; exit 2; fi"
    )
    r_swap = _run_adb(exe, ["-s", info.serial, "shell", commit_sh], timeout=10.0, runner=runner)
    if r_swap.returncode != 0 or "PATCH_OK" not in (r_swap.stdout or ""):
        return False, f"Syntax-Check oder Aktivierung fehlgeschlagen — Original unverändert: {(r_swap.stderr or r_swap.stdout).strip()}"

    label = "Race Low-Latency (~16-32 ms Test)" if val == 2 else ("Balanced Low-Latency (~16 ms)" if val == 3 else "HaloOS Stock")
    msg = (
        f"Integra Live-Patch aktiv: halo_analog.sh bufferCount={val} ({label}, {count} Stellen). "
        "Original gesichert (.bn3.bak) — Analog in HaloOS einmal neu starten!"
    )
    if on_log:
        on_log(msg)
    return True, msg


def restore_integra_analog_latency_patch(
    cfg: StreamConfig | None = None,
    *,
    adb_exe: str = "",
    runner: Callable[..., subprocess.CompletedProcess] | None = None,
    on_log: Callable[[str], None] | None = None,
) -> tuple[bool, str]:
    """Restore the untouched original `/blackbox/halo/halo_analog.sh` from `.bn3.bak`."""
    exe = adb_exe or find_adb(cfg.adb_path if cfg else "")
    info = detect_integra(cfg, adb_exe=exe, runner=runner)
    if not info.connected:
        return False, "Keine DJI Goggles Integra / Goggles 2 über ADB erkannt."
    if not info.halo_installed:
        return False, f"{info.product_name} erkannt, aber /blackbox/halo fehlt."

    restore_sh = (
        f"if [ ! -f {HALO_ANALOG_SH_BACKUP} ]; then echo NO_BAK; exit 3; fi; "
        f"/system/bin/sh -n {HALO_ANALOG_SH_BACKUP} && "
        f"cp -f {HALO_ANALOG_SH_BACKUP} {HALO_ANALOG_SH} && "
        f"chmod 755 {HALO_ANALOG_SH} && rm -f {HALO_ANALOG_SH_BACKUP} && echo RESTORE_OK"
    )
    r = _run_adb(exe, ["-s", info.serial, "shell", restore_sh], timeout=10.0, runner=runner)
    if "NO_BAK" in (r.stdout or ""):
        return False, "Kein Backup (.bn3.bak) gefunden — halo_analog.sh ist bereits im Originalzustand."
    if r.returncode != 0 or "RESTORE_OK" not in (r.stdout or ""):
        return False, f"Wiederherstellung fehlgeschlagen: {(r.stderr or r.stdout).strip()}"
    msg = "Original halo_analog.sh (Stock bufferCount=4) wurde 1:1 wiederhergestellt."
    if on_log:
        on_log(msg)
    return True, msg
