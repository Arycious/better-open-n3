# SPDX-License-Identifier: GPL-3.0-or-later
"""Find the goggles on USB without ADB, admin rights or a special driver.

Windows lists every USB device it has ever seen in the registry; cfgmgr32 says
which of them are plugged in now. Reading both takes a few milliseconds.
"""

from __future__ import annotations

import sys
from typing import Callable, Iterator, Literal

UsbState = Literal["absent", "no_interface", "needs_driver", "ready", "unknown"]

_ENUM = r"SYSTEM\CurrentControlSet\Enum\USB"
_GOGGLES = "VID_2CA3&PID_0020"
_CONTROL = f"{_GOGGLES}&MI_04"  # the interface that turns ADB on
_INTEGRA_HALO = "VID_2CA3&PID_0021"  # DJI Goggles Integra / Goggles 2 in HaloOS UVC+ADB / FastUSB mode
_INTEGRA_HALO_ADB = f"{_INTEGRA_HALO}&MI_02"
GogglesUsbModel = Literal["n3", "integra_halo", ""]


def _instances(hardware_id: str) -> Iterator[tuple[str, str]]:
    """Yield (instance ID, bound service) for every remembered device with this ID."""
    import winreg

    try:
        root = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, rf"{_ENUM}\{hardware_id}")
    except FileNotFoundError:
        return
    with root:
        for i in range(winreg.QueryInfoKey(root)[0]):
            name = winreg.EnumKey(root, i)
            service = ""
            try:
                with winreg.OpenKey(root, name) as key:
                    service = str(winreg.QueryValueEx(key, "Service")[0])
            except OSError:
                pass  # no driver bound
            yield rf"USB\{hardware_id}\{name}", service


def _present(instance_id: str) -> bool:
    import ctypes

    node = ctypes.c_ulong()
    # CM_LOCATE_DEVNODE_NORMAL (0) finds only devices that are plugged in.
    return ctypes.windll.cfgmgr32.CM_Locate_DevNodeW(ctypes.byref(node), ctypes.c_wchar_p(instance_id), 0) == 0


_LIBUSB_SERVICES = frozenset({"winusb", "libusbk", "libusb0"})


def goggles_on_usb(
    instances: Callable[[str], Iterator[tuple[str, str]]] = _instances,
    present: Callable[[str], bool] = _present,
) -> UsbState:
    """Say whether the goggles are plugged in and whether the app can turn ADB on."""
    if sys.platform != "win32" and instances is _instances:
        return "unknown"
    try:
        services = [svc for ident, svc in instances(_CONTROL) if present(ident)]
        if services:
            return "ready" if any(s.lower() in _LIBUSB_SERVICES for s in services) else "needs_driver"
        return "no_interface" if any(present(ident) for ident, _ in instances(_GOGGLES)) else "absent"
    except OSError:
        return "unknown"


def integra_halo_on_usb(
    instances: Callable[[str], Iterator[tuple[str, str]]] = _instances,
    present: Callable[[str], bool] = _present,
) -> bool:
    """True when DJI Goggles Integra / Goggles 2 in HaloOS mode (VID_2CA3&PID_0021) are plugged in."""
    if sys.platform != "win32" and instances is _instances:
        return False
    try:
        return any(present(ident) for ident, _ in instances(_INTEGRA_HALO)) or any(
            present(ident) for ident, _ in instances(_INTEGRA_HALO_ADB)
        )
    except OSError:
        return False


def detect_goggles_usb_model(
    instances: Callable[[str], Iterator[tuple[str, str]]] = _instances,
    present: Callable[[str], bool] = _present,
) -> GogglesUsbModel:
    """Identify which DJI goggles USB product ID is currently attached (without touching ADB)."""
    if sys.platform != "win32" and instances is _instances:
        return ""
    try:
        has_n3 = any(present(ident) for ident, _ in instances(_GOGGLES))
        has_integra = integra_halo_on_usb(instances=instances, present=present)
        if has_integra and not has_n3:
            return "integra_halo"
        if has_n3:
            return "n3"
        return ""
    except OSError:
        return ""
