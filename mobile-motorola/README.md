# OpenN3 Field — Android USB-AOA Live Viewer & iPhone/Browser Relay

Zero-tap Plug & Play Android companion app for **Better Open N3** (DJI Goggles N3, firmware `01.00.0900`).

## What it does

1. **Direct USB-C Plug & Play (USB-AOA, 480 Mbps — no USB Tethering needed):**
   - Plug your DJI Goggles N3 directly into any Android 8.0+ phone over USB-C.
   - The app launches automatically via `ACTION_USB_ACCESSORY_ATTACHED` (`DJI` / `com.dji.logiclink`), decodes CRC32-verified live JPEG frames + telemetry directly from the goggles, and displays **DJI O4 Digital + DJI OSD/Menu + 5.8 GHz Analog** fullscreen at low latency (< 15 ms).
   - Tap the video to hide/show the top bar for edge-to-edge fullscreen viewing.
2. **Built-in iPhone / Safari Wi-Fi Hotspot Relay (`:8080`):**
   - Turn on your Android phone's **Wi-Fi Hotspot** (tap **Hotspot** in the top bar).
   - Connect an **iPhone** (or tablet/laptop) to the hotspot and open the blue URL shown in the app (typically `http://192.168.43.1:8080`) in **Safari** — zero app install needed on iOS!

## Install (prebuilt APK)

Download `OpenN3Field-Android.apk` from the GitHub Releases page and either:
- Open it directly on your Android phone (allow *Install unknown apps*), **or**
- Install via ADB from a PC:
  ```powershell
  adb install -r OpenN3Field-Android.apk
  ```

## Build from source (Windows, no Gradle needed)

Requires JDK 17+ and Android SDK (`build-tools` + any `platforms/android-*`).

```powershell
.\mobile-motorola\build_apk.ps1
# Or build and install directly to a connected Android phone:
.\mobile-motorola\build_apk.ps1 -Install
```

License: **GPL-3.0-or-later** (see [LICENSE](../LICENSE)).
