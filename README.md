<div align="center">

<img src="docs/images/banner.svg" alt="Better Open N3 — Enhanced OpenN3Display fork for DJI Goggles N3" width="100%">

<br><br>

![Base](https://img.shields.io/badge/upstream%20base-OpenN3Display%20v0.6.3-4cc38a)
![Goggles](https://img.shields.io/badge/goggles-DJI%20N3%20%2B%20Integra%20(HaloOS)-2a2d32)
![Firmware](https://img.shields.io/badge/firmware-01.00.0900-f0b64a)
![Live Stream](https://img.shields.io/badge/live%20stream-iPhone%20%7C%20Android%20%7C%20PC-6aa9ff)
![Custom OSD](https://img.shields.io/badge/custom%20OSD-30%20Fonts%20%7C%2033%20Reticles-ff802a)
![Analog](https://img.shields.io/badge/analog-CRT%20Zero--Flip%20~36%20ms*%20%7C%20Ultra%20~49%20ms-4cc38a)
[![License](https://img.shields.io/badge/license-GPL--3.0--or--later-8b909a)](#license)

**[What's New](#whats-new-in-better-open-n3)** · **[Analog Latency & v0.6.3-better-n3.6](#analog-latency--whats-new-in-v063-better-n36)** · **[Screenshots](#screenshots)** · **[Hardware Compatibility](#hardware-compatibility-app-free-live-stream)** · **[Complete Installation Guide](#complete-installation-guide)** · **[Upstream Updates](#keeping-up-to-date-with-upstream-openn3display-updates)** · **[Uninstall](#uninstall)**

</div>

---

**BrightDJI** *(formerly Better Open N3)* is an open-source, upstream-compatible multi-goggles enhancement suite built on **[nitinbngowda/OpenN3Display](https://github.com/nitinbngowda/OpenN3Display)** (synced with **`v0.6.3`**) for **DJI Goggles N3**, **DJI Goggles Integra / Goggles 2 (HaloOS)**, and upcoming **DJI FPV Goggles V2 / Goggles 3** integration.

It keeps **100 % of upstream OpenN3Display** (including the `v0.6.3` 40–50 ms Analog FPV pipeline, MRC4/DC noise fixes, sync holdover, 1080p60 MP4 replay, tile menu, and 25–30 ms PC simulator streaming) and adds **Zero-Flip CRT Front-Buffer Analog Racing (`LOW_LATENCY_CRT`)**, **Goggles-to-Phone / Wi-Fi Live Streaming (for BOTH DJI O4 Digital & 5.8 GHz Analog)**, a **full Custom OSD Studio** with **30 compiled FPV fonts**, **33 custom reticles**, **per-cell battery readout**, and **5 Analog Boost profiles**.

> [!IMPORTANT]
> Works on **DJI Goggles N3 firmware `01.00.0900` only**. Do **not** update your goggles to `01.00.1000` or newer.
> Zero `/system`, `/boot`, or `/recovery` writes. Automatic `/vendor` partition backups and one-click uninstall are built in — read [Safety & Recovery](docs/SAFETY.md) first.

---

## What's New in Better Open N3

Everything added on top of upstream **`OpenN3Display v0.6.3`**:

| Feature | Upstream `OpenN3Display v0.6.3` | **Better Open N3** |
| :--- | :--- | :--- |
| **DJI O4 Digital Race Mode Boost** | Stock `50.17 Hz` + `3.0 ms` phase (`~25–28 ms` G2G) | **Native `Race Mode Boost` switch injected directly below DJI's `Race Mode` toggle in `Transmission` (plus `Settings → Analog` & PC `Device` tab)!** 100 % RAM-only (`/data/local/tmp`, auto-resets to Stock on reboot, zero `/system` writes, zero PLL overclock, `< 200 ms` live hot-switch): **`1: Clean`** (`~−2.4 ms` `[LIVE]`, `0` judder, `0` tearing), **`2: 60 Hz`** (`~−4.5 ms` `[MODEL]`, native `60.00 Hz` + `0 µs` frame pacer), **`2+: 67 Hz`** (`~−6 ms` `[MODEL]`, stock-`148.5 MHz` `66.88 Hz` 3:2 lock with auto-`60 Hz` fallback), and **`3: Brechstange`** (`~−9 to −10.5 ms` `[MODEL]`, 64-line burst-aligned NV12 front-buffer tearline scanout, verified `[LIVE]`). |
| **Goggles → Phone / Spectator Live Stream** | Not included | **Live in BOTH DJI O4 Digital (Air Unit + DJI OSD/Menu) AND 5.8 GHz Analog!** Zero-stall NEON line-buffered Dual-SHM tap, `0.00 %` idle CPU (`poll()` deep sleep) when no viewer is connected. |
| **Pocket Wi-Fi Hotspot (`http://view.local`)** | Not included | Plug a **D-Link DWR-932** (or compatible USB RNDIS hotspot) directly into the goggles: automatic SCSI CD-ROM modeswitch (`2001:ac03` → `2001:7e41`), SELinux-clean built-in C `udhcpc` client, hot-plug mDNS **`http://view.local`** (Port `80` + `8080`), **zero app & zero router login** — up to 4 spectators on iPhone Safari / Android! |
| **Universal Android USB App + iPhone Relay** | Not included | **`OpenN3Field-Android.apk`** (Android 8–15, `targetSdkVersion=34`): supports **BOTH DJI Goggles N3** (480 Mbps USB-AOA) **AND DJI Goggles Integra / Goggles 2 (HaloOS)** (Camera2 External UVC + HaloOS Fast-USB H.264 MediaCodec + UVC Bulk fallback) — plug into any Android phone over USB-C and stream live via Wi-Fi Hotspot (`:8080`) to **iPhone Safari / Android / PC**! |
| **DJI Goggles Integra / G2 (HaloOS) Tab** | Not included | Dedicated **100 % brick-safe `Integra` tab** in `OpenN3Display.exe`: auto-detects `e3t_zv901` / `e3t_zv900` (`VID_2CA3&PID_0021`), hard-blocks all N3 `/vendor`/Sparrow2/RCE ops, includes the **reversible Analog-Latency Live-Patch (`halo_analog.sh` `bufferCount` 4 → 2/3 with `.bn3.bak` backup & `sh -n` syntax check)**, **HaloOS Fast-USB toggle**, and **1-click export of all 30 Custom FPV Fonts** (`font_24x36.png` & `font_36x54.png`) straight to `/blackbox/halo/fonts/`! |
| **Mobile Fullscreen & Auto-Rotate** | Not included | Built into both the WebPlayer (`http://view.local`) and Android APK: **1280×720 HD 3:2 anti-aliased JPEG Q92 + subtle edge-crispening** + automatic physical phone rotation (gravity sensor + native orientation + instant landscape fullscreen on iPhone Safari, double-tap flips 90°/270°). |
| **Custom OSD Designer + 10 Presets** | Stock corner status only | Visual Drag & Drop **OSD & Stream** editor in `OpenN3Display.exe` + 10 FPV/Aviation HUD presets (*Betaflight*, *HDZero Race*, *DJI O4 Modern*, *INAV Wing*, *Cyber Neon*, *F-16 HUD*, *Cinema 2.35*, *TinyWhoop*, *Crossfire Purist*, *OpenN3 Pro+*). |
| **30 Built-in Custom FPV Fonts + `.ttf`/`.otf`/`.mcm`** | Stock font only | **30 compiled `.n3font` packs** (`custom-fonts/01..30`, including 10 abstract/cyberpunk/PCB/Monolith designs) + compile your own `.ttf`, `.otf`, or Betaflight `.mcm` fonts directly in the app. |
| **33 Custom Reticles / Crosshairs** | None | **33 crisp 1:1 native 1920×1080 reticles** (`0 = Off`, `1–33`), including tapered optical needles, horizon bars, lightning spikes, and `T-Blade Horizon PRO` with upper-outer HUD bars. |
| **Per-Cell Battery Voltage & Dedicated Battery Color** | Pack % / total V | Shows **total + per-cell voltage** (e.g. `BAT 7.9V 3.95V/C`, auto `2S–6S` cell count) in a custom highlight color (e.g. orange `#FF802A`, auto-switching to red on low battery). |
| **Analog Low-Latency Engine (`Off` / `Standard` / `Ultra` / `CRT`) + PAL 50 Hz Lock** | `v0.6.3` baseline (`~71 ms` G2G) | Synced with upstream **PR #57 + PR #73** AND extended with **Zero-Flip `CRT` Front-Buffer Beam-Racing (`LOW_LATENCY_CRT`)**: pins **1 active VIDEO0 ION surface** (`0` `disp_push` calls & `0` VSYNC-latch wait in steady state, locking scanout ~4.8 ms behind line 0 → **`~35–39 ms` G2G `[MODEL]`**, vs `~49 ms` `[LIVE]` in `Ultra` and `~53.5 ms` `[LIVE]` in `Standard`), **7-Strip 3-Core Micro-Strips (`24`-line Strip 0 & `24`-line live tail for NTSC & PAL) with 8-row batched live streaming**, **Zero-Lookahead Causal Backward Comb (`CVB2`) + Causal NEON Grain Filter in CRT Color (`~40 %` less FM snow, `0 µs` look-ahead)**, **AArch64 FP16-NEON Clamp + Dead-Store Skip + `!color` Y-Only NEON + 2-Tap Horizontal Bilinear NEON (`−12 to −25 %` net CPU/RAM load, 100 % bit-identical)**, **Fast Race-Mono UV-Skip (`−35 %` scaler bandwidth)**, **Safe PAL `50.00000 Hz` (`2200×1350`) `ioctl` Phase-Lock with 950 ms VSYNC watchdog & auto-60 Hz restore** (zero PLL changes!), **PR #73 Light-Step Sync Fix**, and **5th 1-Click `CRT Brechstange` (`CRT Race`) Boost Profile**! |
| **Upstream Update Compatibility** | — | Modular header architecture + **`tools/sync_upstream.ps1`** + **`patches/better-open-n3-mini.patch`** so you keep receiving every future `OpenN3Display` release! |

---

## Screenshots

### Full 1920×1080 Custom OSD on DJI Goggles N3 (16:9 & 4:3 — 1:1 Native Render)

<sub>Example configuration: Callsign <b>BRIGHT</b> · Font <b>#29 Monolith Alien Rune</b> · Orange per-cell battery (<code>BAT 7.9V 3.95V/C</code>) · Reticle <b>#32 T-Blade Horizon PRO</b> + upper-outer vertical HUD bars. 4:3 & 16:9 picture shapes remain 100 % stock and unstretched.</sub>

<div align="center">
<table>
<tr>
<td width="50%"><img src="docs/better-open-n3/osd-full-16x9.png" alt="Full 1920x1080 Custom OSD in 16:9 on DJI Goggles N3"></td>
<td width="50%"><img src="docs/better-open-n3/osd-full-4x3.png" alt="Full 1920x1080 Custom OSD in 4:3 pillarboxed mode on DJI Goggles N3"></td>
</tr>
<tr>
<td align="center"><b>16:9 Fullscreen</b> (1920×1080 native OSD)</td>
<td align="center"><b>4:3 Centered</b> (zero stretching, identical aspect toggle)</td>
</tr>
</table>
</div>

### 30 Built-in Custom FPV OSD Fonts (1:1 Goggles N3 Pixel Renders)

All 30 fonts are precompiled in [`custom-fonts/`](custom-fonts/) (`< 205 KB` each) and built straight into the **OSD** tab of `OpenN3Display.exe`.

<div align="center">
<table>
<tr>
<td width="50%"><img src="docs/better-open-n3/osd-fonts-1-10.png" alt="Custom FPV OSD Fonts #01 to #10"></td>
<td width="50%"><img src="docs/better-open-n3/osd-fonts-ultra-26-30.png" alt="5 Ultra-Abstract Experimental FPV OSD Fonts #26 to #30"></td>
</tr>
<tr>
<td align="center"><b>#01 – #10:</b> Racing, Avionics &amp; Digital Cockpit LCD</td>
<td align="center"><b>#26 – #30:</b> Ultra-Abstract (Barcode, Origami, Star-Map, Monolith, Sonar)</td>
</tr>
</table>
</div>

<details>
<summary><b>Show all remaining fonts (#11 – #25: Military, Static-Buster, Retro Pixel, PCB Trace, Wireframe, Glitch)</b></summary>

<br>

<div align="center">
<table>
<tr>
<td width="50%"><img src="docs/better-open-n3/osd-fonts-11-20.png" alt="Custom FPV OSD Fonts #11 to #20"></td>
<td width="50%"><img src="docs/better-open-n3/osd-fonts-abstract-21-25.png" alt="5 Abstract FPV OSD Fonts #21 to #25"></td>
</tr>
<tr>
<td align="center"><b>#11 – #20:</b> Tactical, Cinema, Arcade Pixel, LED Dot-Matrix &amp; Scanline</td>
<td align="center"><b>#21 – #25:</b> PCB Circuit Trace, Hologram Wireframe, Glitch Shatter, Wipeout &amp; Diamond Shard</td>
</tr>
</table>
</div>

</details>

### 33 Custom Reticles / Fadenkreuze (1:1 + 3× Detail Loupe)

<div align="center">
<img src="docs/better-open-n3/osd-reticles-pro.png" alt="PRO Focus-Dot Reticles #28, #29, #32 with 1:1 and 3x Detail Loupe" width="92%">
<br>
<sub><b>PRO Focus-Dot Reticles (#28 Needle Cross, #29 Horizon Dash, #32 T-Blade Horizon)</b> — 1:1 native Goggles N3 view on the left, 3× pixel detail loupe on the right.</sub>
</div>

<details>
<summary><b>Show all 33 Reticles (#01 – #33)</b></summary>

<br>

<div align="center">
<table>
<tr>
<td width="50%"><img src="docs/better-open-n3/osd-reticles-1-12.png" alt="Reticles #01 to #12"></td>
<td width="50%"><img src="docs/better-open-n3/osd-reticles-13-27.png" alt="Reticles #13 to #27"></td>
</tr>
<tr>
<td align="center"><b>#01 – #12:</b> Classic &amp; Abstract Lock Reticles</td>
<td align="center"><b>#13 – #27:</b> Aviation, Cyber &amp; Minimalist Reticles</td>
</tr>
<tr>
<td colspan="2"><img src="docs/better-open-n3/osd-reticles-28-33.png" alt="Focus-Dot Reticles #28 to #33" width="85%"></td>
</tr>
<tr>
<td colspan="2" align="center"><b>#28 – #33:</b> Razor-Sharp Focus-Dot + Cross / Dash / Zacken Reticles</td>
</tr>
</table>
</div>

</details>

### Desktop App & On-Goggles In-Flight Menu (Upstream `v0.6.3` Tile UI)

<div align="center">
<table>
<tr>
<td width="50%"><img src="docs/images/app-stream.png" alt="OpenN3Display Stream page"></td>
<td width="50%"><img src="docs/images/app-analog.png" alt="OpenN3Display Analog page"></td>
</tr>
<tr>
<td align="center"><b>Stream</b> your PC screen (25–30 ms)</td>
<td align="center"><b>Analog</b> 5.8 GHz control &amp; channel scan</td>
</tr>
<tr>
<td colspan="2"><img src="docs/images/goggles-analog.png" alt="On-goggles Analog menu, channel grid and picture settings"></td>
</tr>
<tr>
<td colspan="2" align="center"><b>On the goggles:</b> `v0.6.3` in-flight menu, 40-channel grid, picture settings &amp; Settings › More › Stream screen / Boost profile</td>
</tr>
</table>
</div>

---

## Goggles → Phone & Wi-Fi Live Stream

Stream everything your DJI Goggles N3 see — **both DJI O4 Digital (Air Unit + DJI OSD/Menu) AND 5.8 GHz Analog FPV** — to spectators or your field phone with **zero PC required**:

```mermaid
flowchart LR
    G["DJI Goggles N3<br/>(DJI O4 Digital &amp; 5.8 GHz Analog)<br/>Zero-Stall Dual-SHM Tap + Port 80/8080"]
    G -->|"USB-C (Auto SCSI Modeswitch + DHCP + mDNS)"| R["D-Link DWR-932<br/>Mobile Wi-Fi Hotspot"]
    R -->|"Wi-Fi: http://view.local<br/>(Zero App, Fullscreen + 90° Rotate)"| I1["iPhone / Android<br/>Safari &amp; Chrome (up to 4 viewers)"]
    G -->|"USB-C Direct (480 Mbps USB-AOA)"| A["Any Android 8–15 Phone<br/>OpenN3Field-Android.apk"]
    A -->|"Optional Phone Wi-Fi Hotspot<br/>http://192.168.43.1:8080"| I2["iPhone Safari Relay"]
    G -->|"USB-C to PC"| P["Windows / Mac / Linux Browser<br/>http://192.168.60.2:8080"]
```

### Option 1: Pocket Wi-Fi Hotspot (`http://view.local`) — Best for iPhone & Multi-Spectator

Tested live on **D-Link DWR-932 (150 Mbps Mobile Wi-Fi Hotspot)** + **iPhone 16 Safari**:
1. Power on your **D-Link DWR-932** and connect your iPhone / Android phone to its Wi-Fi network.
2. Plug the D-Link directly into your **DJI Goggles N3** via USB-C (no SIM card or router admin login needed!).
3. The goggles automatically send the SCSI eject modeswitch (`2001:ac03` → `2001:7e41`), pull a DHCP IP via the built-in SELinux-clean C `udhcpc` hook, and announce **`view.local`** over mDNS.
4. Open **`http://view.local`** in **Safari** or **Chrome** — tap **Vollbild** or **Drehen 90°** to rotate fullscreen even when iPhone Rotation Lock is ON!

### Option 2: Direct USB-C to Any Android 8–15 Phone (Zero-Tap Plug & Play)

1. Install **`OpenN3Field-Android.apk`** (from [Releases](https://github.com/Arycious/BrightDJI/releases) or build via [`mobile-motorola/build_apk.ps1`](mobile-motorola/build_apk.ps1)).
2. Plug your Goggles N3 straight into your Android phone via USB-C and approve the one-time USB prompt — **no USB Tethering needed!**
3. The app streams live over **480 Mbps USB-AOA** with `< 15 ms` latency and **Fullscreen / 90° Rotate** controls.
4. **Bonus iPhone Relay:** Turn on your Android phone's Wi-Fi Hotspot and open the address shown in the blue bar (`http://192.168.43.1:8080`) on any iPhone in Safari.

### Option 3: Windows / Mac / Linux Browser

Plug your Goggles N3 into your computer and open **`http://192.168.60.2:8080`** in any browser.

---

## Hardware Compatibility (App-Free Live Stream)

Which hardware works **completely without installing any phone app** (pure Safari / Chrome browser via `http://view.local` or `http://192.168.60.2:8080`), and what **does not work**:

### ✅ Supported Hardware (App-Free Browser Stream)

| Hardware | Connection | Works Without App? | Notes |
| :--- | :--- | :---: | :--- |
| **D-Link DWR-932** *(150 Mbps Mobile Wi-Fi Hotspot)* | USB-C OTG data cable → Goggles N3 | **✅ Yes (Live-Verified!)** | Plug & Play! Automatic SCSI CD-ROM modeswitch (`2001:ac03` → `2001:7e41`), built-in DHCP + mDNS **`http://view.local`**, **no SIM card & no router admin login needed**, up to **4 phones simultaneously** (iPhone Safari + Android Chrome). |
| **USB RNDIS / CDC-ECM Pocket Wi-Fi Hotspots & Travel Routers** *(e.g. GL.iNet / OpenWrt travel routers in USB-RNDIS host/tether mode)* | USB-C OTG data cable → Goggles N3 | **✅ Yes** | Works whenever the device exposes a standard Linux `rndis_host` (`usb0`) or `cdc_ether` (`eth0`) interface with a DHCP server (built-in `udhcpc` + mDNS announces `http://view.local`). |
| **iPhone / iPad / Android / Tablet** *(as Wi-Fi viewer)* | Wi-Fi to D-Link DWR-932 (or Android Relay) | **✅ Yes** | Zero app install! Open **`http://view.local`** in Safari or Chrome — includes **Fullscreen** & **`Drehen 90°`** landscape button (works even with iPhone Rotation Lock ON). |
| **Windows / macOS / Linux PC** | Direct USB-C data cable → Goggles N3 | **✅ Yes** | Open **`http://192.168.60.2:8080`** in any browser. |

### ❌ NOT Supported for App-Free Direct USB-C (and Alternatives)

| Hardware | Why It Does NOT Work App-Free | Working Alternative |
| :--- | :--- | :--- |
| **iPhone directly via USB-C cable to Goggles N3** | iOS blocks automatic USB-RNDIS networking to uncertified USB hosts and does not support Android USB-AOA (`18d1:2d00`). | Use a **D-Link DWR-932** (`http://view.local`) **or** connect an Android phone (`OpenN3Field-Android.apk`) and open its Wi-Fi Hotspot relay in iPhone Safari. |
| **Android phone directly via USB-C *without* the app** | Android 10–15 blocks automatic USB Tethering (`rndis0`) over OTG (especially without active mobile data / SIM) and defaults to charging/MTP. | Install **`OpenN3Field-Android.apk`** (Zero-Tap 480 Mbps USB-AOA, no tethering needed!) **or** use a **D-Link DWR-932** for 100 % app-free Wi-Fi viewing. |
| **Locked MBIM / QMI-only LTE USB modems** *(or modems requiring proprietary Windows drivers)* | No standard Linux `rndis_host` / `cdc_ether` interface and non-standard USB modeswitch sequences. | Use a **D-Link DWR-932** or a standard USB-RNDIS/OpenWrt travel router. |
| **Charge-only USB cables / non-OTG adapters** | Missing USB `D+`/`D-` data pins or missing USB-C OTG host role resistor (`5.1 kΩ` CC pull-down). | Always use a **data-capable USB-C OTG cable** (USB-C to Micro-USB OTG for D-Link DWR-932, or USB-C-to-C data cable for Android/PC). |

---

## Custom OSD, 30 Fonts & 33 Reticles

- **Visual Drag & Drop Editor:** Open the **OSD** tab in `OpenN3Display.exe` to drag elements freely, choose from **10 presets**, **30 built-in fonts** (or load any `.ttf`, `.otf`, Betaflight `.mcm`, or `.n3font` file), **33 reticles**, custom **Callsign / Craft**, custom **Text / Accent / Battery colors**, and **Per-Cell Battery Format** (`7.9V 3.95V/C`, `3.95V/C 82%`, `7.9V 3.95/C 82%`, or `7.9V 82%`).
- **One-Click Sync:** Click **Auf Goggles speichern** (or run `openn3display osd-sync`) to push `/data/dji/analog/osd.conf` + `/data/dji/analog/osd_custom.n3font` safely to the goggles.
- **Upload Fonts Over Wi-Fi Too:** You can also upload any `.n3font` pack from [`custom-fonts/`](custom-fonts/) directly inside the mobile WebPlayer (`http://view.local`).

---

## Keeping Up to Date with Upstream OpenN3Display Updates

**Better Open N3** is intentionally engineered so you **never lose access to upstream developer updates** from [`nitinbngowda/OpenN3Display`](https://github.com/nitinbngowda/OpenN3Display):

- All new features live in **self-contained modular files** (`device/analog-sdr/n3_crt.h`, `n3_custom_osd.h`, `n3_field_stream.h`, `n3_aoa_stream.h`, `n3_dji_tap.h`, `n3_dhcp_plugplay.h`, `n3_jpeg_enc.h`, `n3_analog_boost.h`, `n3_ext_bridge.h`, `src/openn3display/custom_osd.py`, `src/openn3display/ui/osd_page.py`, `mobile-motorola/`).
- Only a **minimal surgical glue patch** (`patches/better-open-n3-mini.patch`) hooks into upstream files.
- `/data/dji/analog/analog.conf` remains **100 % upstream-clean**, so you can switch back and forth with the official `OpenN3Display.exe` anytime!

### Method 1: One-Command Upstream Sync (Recommended)

When `nitinbngowda/OpenN3Display` releases a new version (e.g. `v0.6.4`, `v0.7.0`, ...):

```powershell
# Fetches upstream/main, merges the latest OpenN3Display changes into Better Open N3,
# refreshes patches/better-open-n3-mini.patch, rebuilds ARM64 binaries + EXE, and runs tests:
.\tools\sync_upstream.ps1
```

### Method 2: Apply the Mini-Patch onto a Fresh Upstream `OpenN3Display` Clone

If you start from a brand-new clone of `nitinbngowda/OpenN3Display` and want to layer Better Open N3 on top:

```powershell
# 1. Clone official upstream OpenN3Display
git clone https://github.com/nitinbngowda/OpenN3Display.git
cd OpenN3Display

# 2. Add BrightDJI as a second remote and pull in the modular files + mini-patch
git remote add bright https://github.com/Arycious/BrightDJI.git
git fetch bright

# Option A (cleanest): merge bright/main directly
git merge bright/main

# Option B (patch-only): apply the exported mini-patch
git apply --3way patches/better-open-n3-mini.patch
```

### Method 3: Rebuild Everything After an Upstream Update

```powershell
# 1. ARM64 Goggles binaries (requires Android NDK 26+)
$env:ANDROID_NDK_HOME = "$env:LOCALAPPDATA\Android\Sdk\ndk\26.1.10909125"
.\device\analog-sdr\build_userspace.ps1 -Package

# 2. Run the full C + Python + license + persist test suite
python -m pytest -q tests/test_custom_osd_and_field_stream.py tests/test_goggles_ui.py tests/test_licenses.py tests/test_manifest_integrity.py tests/test_issue26_persist.py

# 3. Rebuild the Windows desktop app (outputs to dist\OpenN3Display.exe)
.\build_exe.ps1

# 4. (Optional) Rebuild the universal Android 8–15 APK
.\mobile-motorola\build_apk.ps1
```

> [!TIP]
> **Für Nutzer der fertigen `.exe`:** Du musst gar nichts selbst kompilieren! Lade einfach die neueste `OpenN3Display.exe` (und optional `OpenN3Field-Android.apk`) aus den **[Releases](https://github.com/Arycious/BrightDJI/releases)** herunter, verbinde deine Goggles N3 und klicke im **Analog**-Tab auf **Update now** — deine Kanäle, Aufnahmen, dein Custom-OSD und dein Font bleiben komplett erhalten.

---

## Complete Installation Guide

*(Komplette Schritt-für-Schritt-Anleitung — von 0 bis fertigem Analog-FPV, Custom OSD & Handy-Live-Stream)*

### Step 0 — Prerequisites & Safety Checklist

- **DJI Goggles N3** on **firmware `01.00.0900`** *(Settings › About — **never** update to `01.00.1000` or later!)*
- On the goggles: set **Settings › About › OTG Wired Connection** to **OFF**
- Charge goggles battery to **≥ 40 %** before installing
- **Windows 10 / 11 (x64)** PC + a **data-capable USB-C cable**
- Optional: **microSD card** in the goggles (for 1080p60 DVR recording), **D-Link DWR-932** pocket Wi-Fi hotspot (for app-free `http://view.local` on iPhone & Android), or any **Android 8–15** phone

### Step 1 — Download & Connect on Windows PC

1. Open **[Releases](https://github.com/Arycious/BrightDJI/releases)** and download:
   - **`OpenN3Display.exe`** (Windows 10/11 x64 — includes all ARM64 goggles binaries, 30 compiled fonts & 33 reticles)
   - **`OpenN3Field-Android.apk`** *(only needed if you want direct USB-C Android streaming without a D-Link hotspot)*
2. Power on your **DJI Goggles N3**, connect them to your Windows PC via USB-C, and launch **`OpenN3Display.exe`**.
3. If the app prompts for a USB driver, click **Install driver**, then click **Connect**.

### Step 2 — Safe Backup & Install on Goggles N3

1. Open the **Analog** tab in `OpenN3Display.exe` and click **Install** *(or **Update now** if updating from an older OpenN3Display version — do **not** uninstall first!)*.
2. The installer automatically:
   - creates verified backups of `/vendor` (`vendor.img` & `vendor_2.img`) in `C:\n3-backup`
   - verifies every file's SHA-256 checksum
   - installs the native **Settings › Analog** menu, `v0.6.3` 5.8 GHz analog receiver, Custom OSD engine, and zero-idle live stream server
   - remounts `/vendor` strictly read-only (`ro`)
3. **Restart your Goggles N3** when prompted (power off completely, then power back on).

> [!NOTE]
> On every cold boot of the goggles, DJI's stock menu appears first for ~15 seconds, followed by **one brief 2–3 second black screen** while `OpenN3Display` attaches the **Settings › Analog** menu (by design, keeping `/system` 100 % stock). Afterwards, both the goggles screen and phone stream stay completely stable.

### Step 3 — Set Up Your Custom OSD, Font & Reticle

1. Keep the goggles plugged into your PC and open the **OSD** tab in `OpenN3Display.exe`.
2. Customize your HUD:
   - Pick one of the **10 OSD Presets** and drag elements freely in the live 16:9 preview
   - Choose one of the **30 built-in fonts** (`01–30`) or click **Font-Datei (.ttf/.otf/.mcm)…** to compile your own font
   - Choose your **Fadenkreuz / Reticle** (`0 = Aus`, `1–33`), **Callsign**, **Akku-Format** *(e.g. `7.9V 3.95V/C` per-cell)*, and **Text / Accent / Battery colors**
   - Pick your **Analog-Boost** profile (*Balanced*, *Race LL* → Ultra, *Crisp HQ*, *Weak DX*, or ***CRT Race* → Zero-Flip CRT + PAL 50 Hz Lock**)
3. Click **Auf Goggles speichern** — your OSD, font, and stream settings sync instantly to `/data/dji/analog/`.

### Step 4 — Start Streaming to Your Phone (Pick Your Setup)

#### Setup A — App-Free Wi-Fi Stream via D-Link DWR-932 (iPhone & Android, up to 4 Spectators)
1. Charge & turn on the **D-Link DWR-932** *(no SIM card needed, no admin page needed!)*.
2. Connect your **iPhone** or **Android** phone to the D-Link's Wi-Fi network *(SSID & password are printed inside the D-Link battery cover)*.
3. Power on your **DJI Goggles N3** (wait ~15–20 s until boot finishes) and plug the **D-Link DWR-932** into the goggles' USB-C port using a **USB-C to Micro-USB OTG data cable**.
4. Wait ~8–10 seconds for the goggles to auto-modeswitch the D-Link and pull DHCP.
5. Open **`http://view.local`** in **iPhone Safari** or **Chrome** — your live goggles view appears immediately (both **DJI O4 Digital** and **5.8 GHz Analog**)!
6. Tap **Vollbild** or **`Drehen 90°`** for full-screen landscape viewing (works even when iPhone Rotation Lock is turned ON).

#### Setup B — Direct USB-C to Any Android 8–15 Phone + Optional iPhone Relay
1. Copy **`OpenN3Field-Android.apk`** to your Android phone and install it (allow "Install from unknown sources").
2. Plug your **DJI Goggles N3** directly into your Android phone via a **USB-C-to-C data cable** and approve the one-time USB accessory prompt — **no USB Tethering needed!**
3. The live goggles feed launches automatically over **480 Mbps USB-AOA** with Fullscreen & 90° Rotate controls.
4. *Optional iPhone Relay:* Turn on your Android phone's **Wi-Fi Hotspot**, connect an iPhone to it, and open the URL shown in the app's blue status bar (usually `http://192.168.43.1:8080`) in **iPhone Safari**.

#### Setup C — Windows / Mac / Linux PC Browser
1. Plug your **DJI Goggles N3** into your PC via USB-C and open **`http://192.168.60.2:8080`** in any browser.

### Step 5 — Flying & In-Goggles Controls

- **DJI O4 Digital:** Live phone streaming runs silently in the background (`0.00 %` idle CPU when nobody watches!). Toggle it anytime on the goggles under **Settings › Analog › Stream screen**.
- **5.8 GHz Analog FPV:** Open **Settings › Analog › Launch Analog** on the goggles:
  - Press **OK** to open the `v0.6.3` in-flight tile menu (40-channel grid, **Find channel**, **Record 1080p60 MP4**, **Shape `4:3` / `16:9`**, **Settings › More › Low Latency Mode (`Off` / `Standard` / `Ultra` / `CRT`), Stream screen & Boost profile (`CRT Race`)**).
  - Hold **Back** for **1.2 s** to leave Analog and return immediately to DJI O4.
- **PC Simulator Streaming (25–30 ms):** Plug goggles into your PC, open the **Stream** tab in `OpenN3Display.exe`, and click **Start streaming** (or press `Ctrl+Alt+S`).

---

## Analog Latency & What's New in `v0.6.3-better-n3.6`

### Gesamte Analog-Latenz im Vergleich (NTSC & PAL)

Wie hoch ist die **gesamte Glass-to-Glass-Latenz** (von der echten Bewegung vor der Kamera bis zum sichtbaren Pixel auf dem Goggles-Display) — und wie viel davon ist reine Goggles-Verarbeitung?

| Modus (Goggles-Menü) | NTSC Glass-to-Glass (Gesamt) | PAL Glass-to-Glass (Gesamt) | Reine Goggles-Pipeline *(RF → Decode → Scale → Scanout)* | Hardware-Last (CPU / RAM) | Besonderheiten |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **Upstream `v0.6.3` (`Off`)** | ~71 ms `[LIVE]` | ~75–85 ms `[LIVE]` | ~25–38 ms | 100 % (Baseline) | Stock 60 Hz LCD, volles 4×4 Catmull-Rom, max. Bildschärfe |
| **`Standard`** *(59,94 Hz Phase-Lock)* | **~53,5 ms** `[LIVE]` | ~58–66 ms `[MODEL]` | ~14–16 ms | ~85 % `[MODEL]` | −17,5 ms vs. Stock, **0 % Tearing**, 6-Strip BOB (NTSC & PAL) |
| **`Ultra`** *(Beam-Racing @ 560 Zeilen)* | **~49 ms** `[LIVE]` | ~54–62 ms `[MODEL]` | ~9–11 ms | ~82 % `[MODEL]` | −22 ms vs. Stock, auf Augenhöhe mit externen Analog-Modulen |
| **🆕 `CRT` / `CRT Race`** *(Zero-Flip Front-Buffer + PAL 50 Hz)* | **~35–39 ms** `[MODEL]` | **~42–46 ms** `[MODEL]` | **~4,5–6,0 ms** (NTSC)<br>**~6,5–8,5 ms** (PAL) | **~75–88 %** *(kühler als Stock!)* | **−32 bis −36 ms** (NTSC) / **−33 bis −39 ms** (PAL) vs. Stock, 0 `disp_push`-Flips, ruckelfreies PAL 50,00 Hz |

> [!NOTE]
> **Warum stehen bei Glass-to-Glass ~35–39 ms und bei der Pipeline ~4,5–6,0 ms?**
> Die **gesamte** Glass-to-Glass-Latenz einer analogen FPV-Strecke setzt sich physikalisch immer zusammen aus:
> 1. **FPV-Kamera** (Belichtung + Rolling-Shutter-Auslese): ~16,7 ms (NTSC) / ~20,0 ms (PAL)
> 2. **VTX → Sparrow2 RF/M7 → USB3-Stream**: ~5–6 ms
> 3. **Goggles-Pipeline (`Better Open N3` Decode + Scale + VOP Scanout)**: im `CRT`-Modus jetzt auf **~4,5–6,0 ms** (NTSC) bzw. **~6,5–8,5 ms** (PAL) gedrückt `[MODEL]`
> 4. **LCD-Panel-Reaktionszeit (Pixel-Umschaltzeit)**: ~8–10 ms
>
> *Ehrliche Transparenz:* `[LIVE]` kennzeichnet per 240-fps-LED-Bench gemessene Werte; `[MODEL]` kennzeichnet exakt berechnete Pipeline-/Timing-Werte des neuen `v0.6.3-better-n3.6` CRT-Stacks vor finaler 240-fps-LED-Messung.

### Alles, was in Patch `v0.6.3-better-n3.6` neu dazugekommen ist

1. **Zero-Flip `CRT` Front-Buffer Beam-Racing (`LOW_LATENCY_CRT`, [`n3_crt.h`](device/analog-sdr/n3_crt.h)):**
   - Pinnt eine einzige aktive VIDEO0-ION-Surface im Scanout (`0` `disp_push`-Flips und `0` VSYNC-Latch-Wartezeit im Steady-State).
   - Öffnest du das Menü, erscheint eine Warnung/HUD-Zeile, bricht das Signal weg (`ultra_held`), startet ein Scan oder wechselst du live zwischen NTSC ↔ PAL, entpinnt `n3_crt_unpin()` sofort und wechselt tear-free auf einen freien `NBUFS`-Puffer.
2. **7-Strip 3-Core Micro-Strips + 8-Zeilen-Batched-Streaming (`CVBS_STRIPS_CRT`):**
   - NTSC (`24/36/36/40/40/40/24 = 240`) & PAL (`24/48/48/48/48/48/24 = 288`): Strip 0 ist nach nur **1,53 ms** bereit und startet den 1080p-Scaler direkt hinter dem Decoder.
   - Strips 0–5 wecken den Display-Thread hardware-schonend in **8-Zeilen-Batches** (~20–35 Wakes/Feld statt 240+ → kein Syscall-/Cache-Thrashing), Strip 6 streamt zeilenweise ins Scanout-Ende.
3. **Zero-Lookahead Causal Backward Comb (`CVB2`) + Kausaler Grain-Filter für besseres Bild:**
   - Nutzt die bereits gecachte Vorzeile (`lam - comb_d`) → **0 Zukunftszeilen Wartezeit** (−63,5 µs NTSC / −128 µs PAL Look-ahead eliminiert).
   - Im CRT-Farbmodus bleibt der **100 % kausale NEON-Grain-Filter** aktiv (**~40 % weniger FM-Schnee bei `0 µs` Look-ahead**, kein Motion-Ghosting). Zusammen mit **Cored Peaking (`sharpness = 1`)** und aktiver Betaflight-OSD-Maske bleibt das Bild sauber und gestochen scharf.
4. **Sicheres PAL `50.00000 Hz` LCD Phase-Lock (`n3_lcd_phase.h`) — 100 % Brick-Safe:**
   - Schaltet das Display für PAL-Kameras exakt auf `50.00000 Hz` (`2200×1350`, `VFP = 237`) ausschließlich per Porch-Timing über den offiziellen Kernel-`ioctl` — **der `148.500 MHz` Pixel-Clock-PLL (`timing[0]`) bleibt zu 100 % unberührt!**
   - Eingebauter **950-ms-VSYNC-Watchdog** stellt bei jeder Abweichung sofort Stock `60 Hz` wieder her; optionales Opt-Out über `/data/local/tmp/odji/no_pal_50hz`.
5. **Hardware-entlastende NEON- & Cache-Optimierungen (−12 % bis −25 % CPU/RAM-Last, 100 % bit-identisch):**
   - **AArch64 FP16-NEON Clamp + Dead-Store-Skip (`cvbs_line.c`):** 16 Samples/Durchlauf vektoriell und ~650 KiB/Feld weniger tote `f32`-RAM-Writes im HYBRID-FP16-Pfad.
   - **`!color` Y-Only NEON-Fastpath (`cvbs_line.c`):** überspringt bei Mono / Colour-Killer alle Chroma-Matrizen & `recip16`.
   - **2-Tap-Bilinear-NEON (`n3_scale_yuv.h`):** halbiert die horizontale Skalier-Rechenarbeit in `Standard`, `Ultra` und `CRT` (16:9 & 4:3, OSD-Schutzmaske unverändert) bei **100 % Upstream-ABI-Parität** (alle 192 `golden_disp`-Hashes unverändert).
   - **Fast Race-Mono UV-Skip (`−35 %` Scaler-Bandbreite)** im B&W-CRT-Modus, **`ovl_dirty`-Skip** (spart 2,4 MB/s unnötige Overlay-Nullung) und kontiguitives NEON `cvbs_measure`.
6. **Neues 5. Boost-Profil `CRT Race` (`CRT Brechstange`):**
   - 1-Klick-Auswahl direkt in der Brille (**Settings › More › Boost profile › `CRT Race`** / **`Low Latency Mode › CRT`**) sowie im **OSD**-Tab von `OpenN3Display.exe`.
   - Die Brille bleibt dabei dank der NEON-Entlastungen **kühler** und hält das Linux-RT-Budget sicher ein (auch bei gleichzeitiger MP4-DVR-Aufnahme).

### From source (Developers)

```powershell
git clone https://github.com/Arycious/BrightDJI.git
cd BrightDJI
python -m pip install -r requirements.txt
python -m pip install -e .
python -m openn3display
```

---

## Command Line

All features are also available via `openn3display <command>`:

| Task | Commands |
|---|---|
| Custom OSD & Fonts | `osd-presets`, `osd-sync` |
| PC Stream | `stream`, `probe-gpu`, `restore` |
| Goggles & Backups | `status`, `enable-adb`, `backup-vendor`, `verify-backups`, `install-persist`, `uninstall-persist` |
| Analog FPV | `analog-status`, `analog-install`, `analog-update`, `analog-start`, `analog-stop`, `analog-tune`, `analog-scan`, `analog-dvr`, `analog-uninstall-all` |

---

## Uninstall

Click **Uninstall** on the **Device** page in `OpenN3Display.exe`, or run `openn3display analog-uninstall-all`, then restart the goggles. This restores your original `/vendor` backup and removes the Analog menu, field stream service, and Persistent Root cleanly. SD card recordings stay untouched.

---

## Documentation

| For users | |
|---|---|
| [Setup guide](docs/SETUP.md) | Installing, connecting, command line, building |
| [Safety & Recovery](docs/SAFETY.md) | What is written where, backups, getting back to stock |
| [Android Companion App](mobile-motorola/README.md) | Universal Android 8–15 USB-AOA & iPhone Safari relay |
| [Changelog](CHANGELOG.md) | Upstream `OpenN3Display` release history |

| For developers | |
|---|---|
| [Knowledge transfer](docs/AGENT_KT.md) | Ground rules, address map, known traps, code map |
| [Analog research](docs/ANALOG_RESEARCH.md) | Radio, decoder, recording and bench results |
| [Streaming research](docs/RESEARCH.md) | Latency measurements, display and encoder findings |
| [Hardware census](docs/HARDWARE_AND_HEADTRACKING.md) | What is inside the N3, and head tracking |
| [References](docs/REFERENCES.md) | Every project and tool this builds on |
| [Contributing](CONTRIBUTING.md) | Safety, licensing and tests |

## Credits & Upstream Support

Better Open N3 is built directly on top of **[OpenN3Display](https://github.com/nitinbngowda/OpenN3Display)** by **nitinbngowda** and the DJI goggles research community:

- **[OpenN3Display](https://github.com/nitinbngowda/OpenN3Display)** (GPL-3.0-or-later): the entire PC streaming engine, Sparrow2 5.8 GHz analog receiver, 60 fps display pipeline, DVR, tile menu, and safe `/vendor` installer. Support the upstream author: [![Buy me a coffee](https://img.shields.io/badge/Buy%20me%20a%20coffee-nitinbn-FFDD00?logo=buymeacoffee&logoColor=black)](https://buymeacoffee.com/nitinbn)
- **[OpenDJI](https://github.com/open-dji/OpenDJI)** (MIT): N3 root and ADB research, safe `/vendor` update method, file validator and first PC receiver.
- **AnalG3N** (GPL-3.0-or-later): Sparrow2 receiver and analog video decoder heritage.
- **djAI** (MIT), **OpenGoggles** (MIT), **analog-n3** (GPL-3.0-or-later), **E420Z**, **[ArmasF31](https://github.com/ArmasF31/dji-goggles-n3-pc-stream)**: community research and foundations.

## License

**Better Open N3** / **OpenN3Display** is free software under the **GNU General Public License, version 3 or later** ([LICENSE](LICENSE)).

- You may use, share, modify, and redistribute it under the same GPL-3.0-or-later terms.
- Programs linking DJI's or NVIDIA's closed libraries include the [GPL-3.0 Section 7 linking permission](THIRD_PARTY_NOTICES.md#11-linking-permission-gpl-30-section-7).
- Files from OpenDJI and djAI remain under **MIT** ([LICENSE-MIT](LICENSE-MIT)); see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the complete file-by-file manifest.
