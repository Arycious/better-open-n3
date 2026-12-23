# SPDX-License-Identifier: GPL-3.0-or-later
"""Unit tests for 100 % brick-safe DJI Goggles Integra (e3t_zv901) HaloOS support."""

from __future__ import annotations

from pathlib import Path
import struct
import subprocess
import zlib

import pytest

from openn3display import compat, integra, usb_state
from openn3display.config import StreamConfig
from openn3display.custom_osd import BUILTIN_FONT_STYLES, compile_builtin_font
from openn3display.device import DeviceController
from openn3display.mod_manager import ModManager


def _png_info(data: bytes) -> tuple[int, int, int, int]:
    """Verify PNG signature + CRC of IHDR and return (width, height, bit_depth, color_type)."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    length, tag = struct.unpack_from(">I4s", data, 8)
    assert tag == b"IHDR" and length == 13
    payload = data[16 : 16 + 13]
    crc_got = struct.unpack_from(">I", data, 16 + 13)[0]
    assert crc_got == (zlib.crc32(tag + payload) & 0xFFFFFFFF)
    w, h, depth, ctype, _comp, _filt, _inter = struct.unpack(">IIBBBBB", payload)
    return w, h, depth, ctype


def test_usb_state_detects_integra_halo_pid_0021() -> None:
    def instances(hwid: str):
        if "PID_0021" in hwid:
            yield (r"USB\VID_2CA3&PID_0021\INT1", "WinUSB")

    assert usb_state.integra_halo_on_usb(instances=instances, present=lambda _id: True) is True
    assert usb_state.detect_goggles_usb_model(instances=instances, present=lambda _id: True) == "integra_halo"
    assert usb_state.goggles_on_usb(instances=instances, present=lambda _id: True) == "absent"


def test_usb_state_detects_n3_pid_0020() -> None:
    def instances(hwid: str):
        if "PID_0020" in hwid:
            yield (r"USB\VID_2CA3&PID_0020&MI_04\N3_1", "WinUSB")

    assert usb_state.integra_halo_on_usb(instances=instances, present=lambda _id: True) is False
    assert usb_state.detect_goggles_usb_model(instances=instances, present=lambda _id: True) == "n3"
    assert usb_state.goggles_on_usb(instances=instances, present=lambda _id: True) == "ready"


@pytest.mark.parametrize("dev_id", ["e3t_zv901", "e3t_zv900", "e3t_zv900_a"])
def test_brick_safety_guard_blocks_integra_and_g2(dev_id: str) -> None:
    ok, msg = integra.guard_block_n3_operation_on_integra(dev_id, "N3 /vendor write")
    assert not ok
    assert "BRICK-SAFETY BLOCK" in msg
    assert dev_id in msg


def test_brick_safety_guard_allows_n3() -> None:
    ok, msg = integra.guard_block_n3_operation_on_integra("e3t_zv300", "N3 /vendor write")
    assert ok and msg == ""


def test_run_in_dji_services_blocks_when_integra_halo_is_on_usb(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(usb_state, "detect_goggles_usb_model", lambda: "integra_halo")
    dev = DeviceController(StreamConfig())
    rc, err = dev.run_in_dji_services("id")
    assert rc == 1
    assert "BRICK-SAFETY BLOCK" in err


def test_mod_manager_backup_refuses_integra(monkeypatch: pytest.MonkeyPatch, tmp_path: Path) -> None:
    mm = ModManager(StreamConfig(backup_dir=str(tmp_path)))
    monkeypatch.setattr(
        mm.dev,
        "shell",
        lambda *_a, **_k: subprocess.CompletedProcess(["adb"], 0, "e3t_zv901\n", ""),
    )
    ok, msg = mm.backup_vendor_partitions(str(tmp_path))
    assert not ok
    assert "BRICK-SAFETY BLOCK" in msg


def test_compat_rejects_integra_for_n3_ops() -> None:
    class _FakeIntegraDev:
        def shell(self, _cmd: str, timeout: float = 6.0) -> subprocess.CompletedProcess:
            return subprocess.CompletedProcess(["adb"], 0, "DEV=e3t_zv901\nFW0=\n", "")

    res = compat.check_device_compatibility(_FakeIntegraDev(), allow_unknown_firmware=True)
    assert not res.ok
    assert res.device_id == "e3t_zv901"


def test_detect_integra_parses_live_halo_output() -> None:
    def fake_runner(cmd: list[str], timeout: float = 10.0) -> subprocess.CompletedProcess:
        if cmd[1:] == ["devices"]:
            return subprocess.CompletedProcess(cmd, 0, "List of devices attached\n4N3C999\tdevice\n", "")
        if cmd[1:] == ["-s", "4N3C999", "shell", "getprop ro.product.device"]:
            return subprocess.CompletedProcess(cmd, 0, "e3t_zv901\n", "")
        if len(cmd) >= 4 and cmd[3] == "shell":
            out = (
                "DEV=e3t_zv901\n"
                "BUILD=e3t_zv901-userdebug 9 PD1A.180720.031 39158 test-keys\n"
                "USBCFG=uvc,adb\n"
                "USBST=uvc,adb\n"
                "HALO=1\n"
                "HVER=0.9.157\n"
                "FUSB=0\n"
                "FONTS=bf_europa,inav_europa,marcopter,\n"
                "BAT=[Battery] IntegratedBatteryManager: voltage[7.174000V], percent[34]\n"
            )
            return subprocess.CompletedProcess(cmd, 0, out, "")
        raise AssertionError(f"Unexpected adb command: {cmd}")

    info = integra.detect_integra(adb_exe="adb", runner=fake_runner)
    assert info.connected is True
    assert info.serial == "4N3C999"
    assert info.device_id == "e3t_zv901"
    assert info.product_name == "DJI Goggles Integra"
    assert info.halo_installed is True
    assert info.halo_version == "0.9.157"
    assert info.usb_state == "uvc,adb"
    assert info.battery_mv == 7174
    assert info.battery_pct == 34
    assert info.fonts_installed == ("bf_europa", "inav_europa", "marcopter")
    assert "HaloOS 0.9.157" in info.summary_line


@pytest.mark.parametrize("style_id", ["monolith_rune", "digital_lcd", "arcade_pixel", "dot_matrix"])
def test_export_halo_png_sheets_valid_dimensions_and_rgba(style_id: str) -> None:
    folder, p24, p36 = integra.export_builtin_font_to_halo_pngs(style_id, fg_color="#FFFFFF")
    assert folder == f"bf_bn3_{style_id}"
    assert _png_info(p24) == (24, 36 * 256, 8, 6)
    assert _png_info(p36) == (36, 54 * 256, 8, 6)
    assert len(p24) > 2000
    assert len(p36) > 4000


def test_export_n3font_to_halo_pngs_local_folder(tmp_path: Path) -> None:
    pack = compile_builtin_font("monolith_rune")
    assert pack is not None
    p24, p36 = integra.export_n3font_to_halo_pngs(pack.data, fg_color="#FFCA28")
    assert _png_info(p24) == (24, 9216, 8, 6)
    assert _png_info(p36) == (36, 13824, 8, 6)

    created = integra.export_halo_fonts_to_folder(tmp_path, ["monolith_rune", "cyber_mono"])
    assert len(created) == 2
    for d in created:
        assert (d / "font_24x36.png").is_file()
        assert (d / "font_36x54.png").is_file()


def test_sync_halo_font_to_integra_never_touches_vendor_or_boot() -> None:
    recorded_cmds: list[list[str]] = []

    def fake_runner(cmd: list[str], timeout: float = 10.0) -> subprocess.CompletedProcess:
        recorded_cmds.append(cmd)
        if cmd[1:] == ["devices"]:
            return subprocess.CompletedProcess(cmd, 0, "List of devices attached\nINT99\tdevice\n", "")
        if cmd[1:] == ["-s", "INT99", "shell", "getprop ro.product.device"]:
            return subprocess.CompletedProcess(cmd, 0, "e3t_zv901\n", "")
        if len(cmd) >= 4 and cmd[3] == "shell" and "HVER=" in cmd[4]:
            return subprocess.CompletedProcess(cmd, 0, "DEV=e3t_zv901\nHALO=1\nHVER=0.9.157\n", "")
        return subprocess.CompletedProcess(cmd, 0, "", "")

    folder, p24, p36 = integra.export_builtin_font_to_halo_pngs("monolith_rune")
    ok, msg = integra.sync_halo_font_bytes_to_integra(folder, p24, p36, adb_exe="adb", runner=fake_runner)
    assert ok, msg
    assert "/blackbox/halo/fonts/bf_bn3_monolith_rune" in msg
    joined = "\n".join(" ".join(c) for c in recorded_cmds)
    assert "/vendor" not in joined
    assert "halo_boot.sh" not in joined
    assert "enable_uvc" not in joined
    assert "/blackbox/halo/fonts/bf_bn3_monolith_rune/font_24x36.png" in joined
    assert "/blackbox/halo/fonts/bf_bn3_monolith_rune/font_36x54.png" in joined


def test_all_30_builtin_fonts_listed_for_halo_export() -> None:
    non_default = [fid for fid, _ in BUILTIN_FONT_STYLES if fid != "default"]
    assert len(non_default) == 30
    assert "monolith_rune" in non_default


def test_patch_halo_analog_buffer_count_rewrites_both_pipelines_cleanly() -> None:
    sample = (
        '#!/system/bin/sh\n'
        'printf \'%s\\n\' "{\\"Nodes\\":[{\\"framerate\\":3932160,\\"bufferCount\\":4}]}" > $VPIPE\n'
        'printf \'%s\\n\' "{\\"Nodes\\":[{\\"framerate\\":3932160,\\"bufferCount\\":4}]}" > $VPIPE\n'
    )
    patched, count = integra.patch_halo_analog_buffer_count_text(sample, 2)
    assert count == 2
    assert '\\"bufferCount\\":2' in patched
    assert '\\"bufferCount\\":4' not in patched

    with pytest.raises(ValueError):
        integra.patch_halo_analog_buffer_count_text(sample, 1)
    with pytest.raises(ValueError):
        integra.patch_halo_analog_buffer_count_text("#!/system/bin/sh\necho hi\n", 2)


def test_apply_and_restore_integra_analog_latency_patch_safe_commands() -> None:
    cmds: list[list[str]] = []
    sample_script = (
        '#!/system/bin/sh\n'
        'printf \'%s\\n\' "{\\"portDef\\":[{\\"bufferCount\\":4}]}" > $VPIPE\n'
    )

    def fake_runner(cmd: list[str], timeout: float = 10.0) -> subprocess.CompletedProcess:
        cmds.append(cmd)
        if cmd[1:] == ["devices"]:
            return subprocess.CompletedProcess(cmd, 0, "List of devices attached\nINT42\tdevice\n", "")
        if cmd[1:] == ["-s", "INT42", "shell", "getprop ro.product.device"]:
            return subprocess.CompletedProcess(cmd, 0, "e3t_zv901\n", "")
        if len(cmd) >= 5 and "HVER=" in cmd[4]:
            return subprocess.CompletedProcess(
                cmd, 0, "DEV=e3t_zv901\nHALO=1\nHVER=0.9.157\nABUF=bufferCount\\\":4\nABAK=0\n", ""
            )
        if len(cmd) >= 5 and f"cat {integra.HALO_ANALOG_SH}" in cmd[4]:
            return subprocess.CompletedProcess(cmd, 0, sample_script, "")
        if len(cmd) >= 5 and "PATCH_OK" in cmd[4]:
            return subprocess.CompletedProcess(cmd, 0, "PATCH_OK\n", "")
        if len(cmd) >= 5 and "RESTORE_OK" in cmd[4]:
            return subprocess.CompletedProcess(cmd, 0, "RESTORE_OK\n", "")
        return subprocess.CompletedProcess(cmd, 0, "", "")

    ok, msg = integra.apply_integra_analog_latency_patch(2, adb_exe="adb", runner=fake_runner)
    assert ok, msg
    assert "bufferCount=2" in msg

    ok_r, msg_r = integra.restore_integra_analog_latency_patch(adb_exe="adb", runner=fake_runner)
    assert ok_r, msg_r
    assert "wiederhergestellt" in msg_r

    joined = "\n".join(" ".join(c) for c in cmds)
    assert "/vendor" not in joined
    assert "halo_boot.sh" not in joined
    assert "enable_uvc" not in joined
    assert "/system/bin/sh -n" in joined
    assert integra.HALO_ANALOG_SH_BACKUP in joined

