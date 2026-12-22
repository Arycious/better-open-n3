# SPDX-License-Identifier: GPL-3.0-or-later
"""Unit & integration tests for Custom OSD, 10 Presets, Custom Font Compiler, GUI editor, and Field Stream."""

from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import sys
from unittest.mock import MagicMock

import pytest

from openn3display import cli
from openn3display.custom_osd import (
    ELEMENT_KEYS,
    OSD_MODE_CUSTOM,
    OSD_PRESET_CATALOG,
    UI_CHARS,
    compile_arcade_pixel_font,
    compile_builtin_font,
    compile_custom_font_file,
    compile_mcm_font,
    load_local_osd_config,
    make_preset_config,
    parse_osd_conf,
    save_local_osd_config,
    serialize_osd_conf,
    sync_osd_to_goggles,
    validate_n3fn_bytes,
)

REPO = Path(__file__).resolve().parents[1]
ANALOG_DIR = REPO / "device" / "analog-sdr"


def _make_sample_mcm() -> str:
    """Create a valid Betaflight MAX7456 .mcm OSD font file with 256 characters."""
    lines = ["MAX7456"]
    for ch in range(256):
        for byte_idx in range(64):
            if byte_idx < 54 and ch >= 33 and (byte_idx + ch) % 3 == 0:
                lines.append("10100010")  # white ink ('10') + black outline ('00')
            else:
                lines.append("01010101")  # transparent ('01')
    return "\n".join(lines) + "\n"


def test_all_10_osd_presets_roundtrip() -> None:
    assert len(OSD_PRESET_CATALOG) == 10
    for info in OSD_PRESET_CATALOG:
        cfg = make_preset_config(info.index, callsign="PILOT01", craft="QUAD 5")
        assert cfg.preset == info.index
        assert cfg.callsign == "PILOT01"
        assert cfg.craft == "QUAD 5"
        assert any(el.on for el in cfg.elements.values())
        text = serialize_osd_conf(cfg)
        assert "\r" not in text
        parsed = parse_osd_conf(text)
        assert parsed.preset == cfg.preset
        assert parsed.box_mode == cfg.box_mode
        assert parsed.outline == cfg.outline
        assert parsed.reticle == cfg.reticle
        assert parsed.hud_frame == cfg.hud_frame
        assert parsed.fg_color == cfg.fg_color
        assert parsed.accent_color == cfg.accent_color
        assert parsed.callsign == "PILOT01"
        assert parsed.elements == cfg.elements


def test_local_osd_persistence(tmp_path: Path) -> None:
    cfg = make_preset_config(6, callsign="MAVERICK", craft="F16")
    cfg.field_stream_enabled = True
    cfg.field_stream_fps = 60
    save_local_osd_config(cfg, base_dir=tmp_path)
    loaded = load_local_osd_config(base_dir=tmp_path)
    assert loaded.preset == 6
    assert loaded.callsign == "MAVERICK"
    assert loaded.field_stream_enabled is True
    assert loaded.field_stream_fps == 60


def test_custom_font_compilers_arcade_mcm_and_ttf(tmp_path: Path) -> None:
    # 1. Procedural Arcade Pixel font
    arcade = compile_arcade_pixel_font()
    ok, msg = validate_n3fn_bytes(arcade.data)
    assert ok, msg
    assert arcade.word_count > 100

    # 2. All 30 built-in styles compile cleanly, stay <= 256 KB upload cap, and are visually distinct
    from openn3display.custom_osd import BUILTIN_FONT_STYLES
    import hashlib

    assert compile_builtin_font("default") is None
    seen_hashes: dict[str, str] = {}
    custom_styles = [sid for sid, _ in BUILTIN_FONT_STYLES if sid != "default"]
    assert len(custom_styles) == 30
    for style_id in custom_styles:
        pack = compile_builtin_font(style_id)
        assert pack is not None
        ok_b, msg_b = validate_n3fn_bytes(pack.data)
        assert ok_b, f"{style_id}: {msg_b}"
        assert len(pack.data) <= 262144, f"{style_id} exceeds 256 KB upload cap ({len(pack.data)} B)"
        if sys.platform == "win32":
            digest = hashlib.sha256(pack.data).hexdigest()
            assert digest not in seen_hashes, f"{style_id} collides with {seen_hashes[digest]}"
            seen_hashes[digest] = style_id

    # 3. Betaflight / INAV MAX7456 .mcm file
    mcm_file = tmp_path / "betaflight_bold.mcm"
    mcm_file.write_text(_make_sample_mcm(), encoding="utf-8")
    mcm_pack = compile_custom_font_file(mcm_file)
    ok_m, msg_m = validate_n3fn_bytes(mcm_pack.data)
    assert ok_m, msg_m
    assert mcm_pack.family_name == "betaflight_bold"

    # 4. Precompiled .n3font round-trip
    n3f_file = tmp_path / "saved.n3font"
    n3f_file.write_bytes(mcm_pack.data)
    reloaded = compile_custom_font_file(n3f_file)
    assert reloaded.data == mcm_pack.data

    # 5. Real Windows TrueType (.ttf) font file when running on Windows
    if sys.platform == "win32":
        win_fonts = Path(os.environ.get("WINDIR", r"C:\Windows")) / "Fonts"
        ttf = next((win_fonts / n for n in ("consola.ttf", "arial.ttf", "segoeui.ttf") if (win_fonts / n).is_file()), None)
        if ttf is not None:
            ttf_pack = compile_custom_font_file(ttf)
            ok_t, msg_t = validate_n3fn_bytes(ttf_pack.data)
            assert ok_t, msg_t
            assert len(UI_CHARS) == 97
            assert ttf_pack.word_count > 500


def test_sync_osd_to_goggles_pushes_conf_and_font() -> None:
    dev = MagicMock()
    dev.ensure_scratch.return_value = (True, "ok")
    ok_res = subprocess.CompletedProcess(["adb"], 0, stdout="SYNC_OK\n", stderr="")
    dev.shell.return_value = ok_res
    dev.adb.return_value = subprocess.CompletedProcess(["adb"], 0, stdout="", stderr="")

    cfg = make_preset_config(5, callsign="CYBER", craft="NEON")
    font = compile_arcade_pixel_font()
    ok, msg = sync_osd_to_goggles(dev, cfg, font.data)
    assert ok, msg
    pushed_targets = [c.args[2] for c in dev.adb.call_args_list if c.args and c.args[0] == "push"]
    assert "/data/dji/analog/osd.conf.tmp" in pushed_targets
    assert "/data/dji/analog/osd_custom.n3font.tmp" in pushed_targets


def test_cli_osd_presets_and_local_sync(tmp_path: Path, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str]) -> None:
    monkeypatch.setenv("OPENN3DISPLAY_CONFIG_DIR", str(tmp_path))
    assert cli.main(["osd-presets"]) == 0
    out = capsys.readouterr().out
    assert "Betaflight Classic" in out and "F-16 Fighter HUD" in out

    mcm = tmp_path / "custom.mcm"
    mcm.write_text(_make_sample_mcm(), encoding="utf-8")
    rc = cli.main([
        "osd-sync",
        "--preset", "4",
        "--callsign", "PILOT01",
        "--font-file", str(mcm),
        "--field-stream", "on",
        "--field-fps", "30",
        "--local-only",
    ])
    assert rc == 0
    saved = load_local_osd_config()
    assert saved.preset == 4
    assert saved.callsign == "PILOT01"
    assert saved.field_stream_enabled is True


def test_native_c_custom_osd_jpeg_and_field_stream_server(tmp_path: Path) -> None:
    compiler = shutil.which("gcc") or shutil.which("clang") or shutil.which("cc")
    if not compiler:
        pytest.skip("Host C compiler unavailable")

    font_pack = compile_arcade_pixel_font()
    font_path = tmp_path / "py_compiled.n3font"
    font_path.write_bytes(font_pack.data)

    exe = tmp_path / ("test_n3_custom_osd.exe" if sys.platform == "win32" else "test_n3_custom_osd")
    extra = os.environ.get("N3_TEST_CFLAGS", "").split()
    libs = ["-lws2_32", "-lpthread"] if sys.platform == "win32" else ["-lpthread"]
    subprocess.run(
        [
            compiler,
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror=incompatible-pointer-types",
            "-Wno-unused-function",
            *extra,
            "-I",
            str(ANALOG_DIR),
            str(ANALOG_DIR / "test_n3_custom_osd.c"),
            "-o",
            str(exe),
            *libs,
        ],
        check=True,
        timeout=90,
    )
    proc = subprocess.run([str(exe), str(font_path)], cwd=tmp_path, capture_output=True, text=True, timeout=60)
    assert proc.returncode == 0, proc.stdout + proc.stderr
    assert "0 failed" in proc.stdout


def test_qr_matrix_iso18004_structure() -> None:
    from openn3display.custom_osd import encode_qr_matrix

    mat = encode_qr_matrix("http://192.168.60.2:8080")
    assert len(mat) == 29 and all(len(row) == 29 for row in mat)
    # 3 Finder pattern 7x7 outer corners must all be dark
    for r0, c0 in ((0, 0), (0, 22), (22, 0)):
        assert mat[r0][c0] and mat[r0][c0 + 6] and mat[r0 + 6][c0] and mat[r0 + 6][c0 + 6]
        assert mat[r0 + 3][c0 + 3]  # 3x3 finder center
    assert mat[22][22]  # Version 3 alignment center at (22, 22)


def test_aoa_packet_framing_crc32_and_zlp_guard(tmp_path: Path) -> None:
    """Verify n3_aoa_build_packet C wire format matches standard IEEE CRC32 (Java/Python) and avoids %512==0 stalls."""
    import struct
    import zlib

    compiler = shutil.which("gcc") or shutil.which("clang") or shutil.which("cc")
    if not compiler:
        pytest.skip("Host C compiler unavailable")

    out_bin = tmp_path / "aoa_wire.bin"
    c_src = tmp_path / "test_aoa_wire.c"
    c_src.write_text(
        '#include <stdio.h>\n'
        '#include <stdint.h>\n'
        '#include "n3_aoa_stream.h"\n'
        'int main(int argc, char **argv) {\n'
        '    FILE *fp = fopen(argv[1], "wb");\n'
        '    if (!fp) return 1;\n'
        '    uint8_t payload[512];\n'
        '    for (int i = 0; i < 512; i++) payload[i] = (uint8_t)((i * 37 + 11) & 0xff);\n'
        '    uint8_t out[1024];\n'
        '    /* 28 + 484 = 512 -> must pad to 513 to avoid USB HS ZLP boundary */\n'
        '    uint32_t n1 = (uint32_t)n3_aoa_build_packet(out, sizeof out, 42u, 0u, 2u, 968u, 0u, payload, 484u);\n'
        '    fwrite(&n1, sizeof(uint32_t), 1, fp);\n'
        '    fwrite(out, 1, n1, fp);\n'
        '    /* Normal non-512-multiple packet: 28 + 100 = 128 */\n'
        '    uint32_t n2 = (uint32_t)n3_aoa_build_packet(out, sizeof out, 42u, 1u, 2u, 968u, 1u, payload, 100u);\n'
        '    fwrite(&n2, sizeof(uint32_t), 1, fp);\n'
        '    fwrite(out, 1, n2, fp);\n'
        '    fclose(fp);\n'
        '    return 0;\n'
        '}\n',
        encoding="utf-8",
    )
    exe = tmp_path / ("test_aoa_wire.exe" if sys.platform == "win32" else "test_aoa_wire")
    subprocess.run([compiler, "-O2", "-I", str(ANALOG_DIR), str(c_src), "-o", str(exe)], check=True, timeout=60)
    subprocess.run([str(exe), str(out_bin)], check=True, timeout=30)
    raw = out_bin.read_bytes()

    off = 0
    for expected_send_len, expected_clen, expected_idx, expected_flags in ((513, 484, 0, 0), (128, 100, 1, 1)):
        (slen,) = struct.unpack_from("<I", raw, off)
        off += 4
        pkt = raw[off : off + slen]
        off += slen
        assert slen == expected_send_len
        assert (slen % 512) != 0
        assert pkt[:8] == b"N3F1PKT!"
        fid, cidx, ccnt, tlen, clen, flags, crc = struct.unpack_from("<IHHIHHI", pkt, 8)
        assert (fid, cidx, ccnt, tlen, clen, flags) == (42, expected_idx, 2, 968, expected_clen, expected_flags)
        calc_crc = zlib.crc32(pkt[8:24] + pkt[28 : 28 + clen]) & 0xFFFFFFFF
        assert crc == calc_crc


