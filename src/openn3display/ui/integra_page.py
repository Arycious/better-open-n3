# SPDX-License-Identifier: GPL-3.0-or-later
"""Dedicated 100 % brick-safe DJI Goggles Integra / Goggles 2 (HaloOS) tab.

Combines all Integra features in one place:
- Read-only ADB status & brick-safety guard (Model, HaloOS version, USB mode, battery, bufferCount)
- Reversible Analog-Latency Live-Patch (`halo_analog.sh` bufferCount 4 -> 2/3 + 1-click Undo)
- 1-Click HaloOS Custom Font Compiler & Sync (all 30 Better Open N3 fonts + .ttf/.otf/.mcm)
- Phone / Wi-Fi Hotspot Spectator Stream setup (`OpenN3Field-Android.apk` + Fast-USB toggle)
"""

from __future__ import annotations

from pathlib import Path
import tkinter as tk
from tkinter import filedialog
from typing import Callable

from ..config import StreamConfig
from ..custom_osd import BUILTIN_FONT_STYLES, CompiledFontPack, compile_custom_font_file
from ..flow import Model
from ..integra import (
    IntegraInfo,
    export_halo_fonts_to_folder,
    export_n3font_to_halo_pngs,
    halo_font_folder_name,
)
from .pages import GAP, Act, Page, stack
from .theme import CARD, FG, OK, SOFT, SUB, Theme
from .widgets import Box, Button, Choice, Select, Text, frame, separator, small_button


class IntegraPage(Page):
    """All-in-one brick-safe control center for DJI Goggles Integra / Goggles 2 (HaloOS)."""

    name = "Integra"

    def __init__(
        self,
        parent: tk.Misc,
        theme: Theme,
        act: Act,
        *,
        on_scan: Callable[[], None],
        on_apply_latency: Callable[[int], None],
        on_restore_latency: Callable[[], None],
        on_sync_font: Callable[[str, bytes | None, str], None],
        on_sync_all_fonts: Callable[[str], None],
        on_set_fastusb: Callable[[bool], None],
        on_open_releases: Callable[[], None],
        on_log: Callable[[str], None],
    ) -> None:
        super().__init__(parent, theme, act)
        self._on_scan = on_scan
        self._on_apply_latency = on_apply_latency
        self._on_restore_latency = on_restore_latency
        self._on_sync_font = on_sync_font
        self._on_sync_all_fonts = on_sync_all_fonts
        self._on_set_fastusb = on_set_fastusb
        self._on_open_releases = on_open_releases
        self._on_log = on_log

        self._selected_buffers = 2
        self._selected_font = "monolith_rune"
        self._custom_font_pack: CompiledFontPack | None = None
        self._custom_font_name = ""

        px = theme.px

        # ---- Card 1: Integra Status & Brick-Safety ----
        self.status_card, st_in = self._panel()
        top = frame(st_in)
        top.pack(fill="x")
        words = frame(top)
        words.pack(side="left", fill="x", expand=True)
        Text(words, "DJI Goggles Integra / Goggles 2 (HaloOS)", theme.title).pack(anchor="w")
        Text(
            words,
            "Eigenständiger 100 % Brick-Safe Bereich für Integra (e3t_zv901) & Goggles 2 (e3t_zv900). "
            "Alle N3 /vendor- & Sparrow2-Operationen sind für diese Brillen automatisch gesperrt.",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(2), 0))
        self.scan_btn = Button(top, theme, "Integra suchen", self._scan_clicked)
        self.scan_btn.pack(side="right", padx=(px(12), 0))

        self._status_lbl = Text(
            st_in,
            "Bereit: Integra mit HaloOS per USB-C anschließen und auf 'Integra suchen' klicken.",
            theme.label_bold,
            fg=SUB,
            wrap=True,
        )
        self._status_lbl.pack(anchor="w", fill="x", pady=(px(12), px(4)))

        self._safety_lbl = Text(
            st_in,
            "Schutz aktiv: Schreibt niemals in /vendor, /system, /boot, /data/enable_uvc oder halo_boot.sh.",
            theme.small,
            fg=OK,
            wrap=True,
        )
        self._safety_lbl.pack(anchor="w", fill="x")

        # ---- Card 2: Analog-Latenz Live-Patch (halo_analog.sh bufferCount) ----
        self.latency_card, l_in = self._panel()
        Text(l_in, "Analog-Latenz Live-Patch (HaloOS)", theme.bold).pack(anchor="w")
        Text(
            l_in,
            "Reduziert die OMX-Display-Pufferkette in /blackbox/halo/halo_analog.sh (Standard: 4 Buffer → 2 oder 3 Buffer, "
            "spart bis zu ~16–32 ms Anzeigelatenz). Erstellt automatisch ein Original-Backup (.bn3.bak), prüft vor dem "
            "Tausch die Shell-Syntax (sh -n) und lässt sich jederzeit mit 1 Klick rückgängig machen.",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(2), px(10)))

        self.buf_choice = Choice(
            self._line(l_in, "Display-Puffer", 112),
            theme,
            [
                ("2", "2 Buffer (Race)", "Max. Low-Latency"),
                ("3", "3 Buffer (Safe)", "Balanced"),
                ("4", "4 Buffer (Stock)", "HaloOS Standard"),
            ],
            self._pick_buffers,
            height=46,
        )
        self.buf_choice.pack(side="left", fill="x", expand=True)
        self.buf_choice.choose("2")

        l_btns = frame(l_in)
        l_btns.pack(fill="x", pady=(px(12), 0))
        self.apply_lat_btn = Button(l_btns, theme, "Live-Patch anwenden", self._apply_latency_clicked)
        self.apply_lat_btn.pack(side="left", padx=(0, px(8)))
        self.restore_lat_btn = small_button(
            l_btns, theme, "Original wiederherstellen (Undo)", self._restore_latency_clicked
        )
        self.restore_lat_btn.pack(side="left")

        self._lat_lbl = Text(
            l_in,
            "Nach dem Anwenden einfach Analog im HaloOS-Menü einmal aus- und wieder einschalten.",
            theme.small,
            fg=SUB,
            wrap=True,
        )
        self._lat_lbl.pack(anchor="w", fill="x", pady=(px(8), 0))

        # ---- Card 3: 30 Custom FPV-Fonts -> HaloOS ----
        self.fonts_card, fn_in = self._panel()
        Text(fn_in, "30 Custom FPV-Fonts → HaloOS (/blackbox/halo/fonts/)", theme.bold).pack(anchor="w")
        Text(
            fn_in,
            "Exportiert unsere 30 Custom-Fonts (inkl. #29 Monolith Alien Rune) oder eigene .ttf/.otf/.mcm-Dateien "
            "als native HaloOS HD-OSD-Sheets (font_24x36.png & font_36x54.png) direkt auf die Integra.",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(2), px(8)))

        font_row = self._line(fn_in, "Font wählen", 112)
        self.font_select = Select(font_row, theme, self._pick_font)
        self.font_select.pack(side="left", fill="x", expand=True, padx=(0, px(8)))
        self._refresh_font_select()
        small_button(font_row, theme, "Eigene Datei (.ttf/.otf/.mcm)…", self._load_custom_font).pack(side="right")

        fn_btns = frame(fn_in)
        fn_btns.pack(fill="x", pady=(px(12), 0))
        Button(fn_btns, theme, "Gewählten Font → Integra", self._sync_one_clicked).pack(side="left", padx=(0, px(8)))
        small_button(fn_btns, theme, "Alle 30 Fonts → Integra", self._sync_all_clicked).pack(side="left", padx=(0, px(8)))
        small_button(fn_btns, theme, "Lokal für SD exportieren…", self._export_local_clicked).pack(side="left")

        self._font_lbl = Text(
            fn_in,
            "Danach in der Brille unter HaloOS › OSD › Font den gewünschten 'bf_bn3_…' Font auswählen.",
            theme.small,
            fg=SUB,
            wrap=True,
        )
        self._font_lbl.pack(anchor="w", fill="x", pady=(px(8), 0))

        # ---- Card 4: Handy-Live-Stream & WLAN-Hotspot für Freunde ----
        self.stream_card, s_in = self._panel()
        Text(s_in, "Handy-Live-Stream & Zuschauer-WLAN (Nur Android-App nötig!)", theme.bold).pack(anchor="w")
        Text(
            s_in,
            "Auf der Integra selbst muss für den Live-Stream nichts installiert werden! "
            "Dein Kollege braucht nur unsere universelle OpenN3Field-Android.apk auf seinem Android-Handy.",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(2), px(10)))

        guide = Box(s_in, theme, bg=SOFT, outside=CARD, radius=14)
        guide.pack(fill="x")
        g_in = frame(guide)
        g_in.pack(fill="x", padx=px(16), pady=px(12))
        Text(g_in, "Plug & Play Anleitung für deinen Kollegen:", theme.label_bold).pack(anchor="w")
        Text(
            g_in,
            "1. Nur 'OpenN3Field-Android.apk' auf dem Android-Handy installieren.\n"
            "2. Integra (HaloOS Standard-Modus uvc,adb ODER Fast USB video) per USB-C direkt ans Handy stecken.\n"
            "3. Kamera-/USB-Abfrage mit OK bestätigen → Live-Bild startet sofort auf dem Handy!\n"
            "4. Für Freunde (iPhone Safari / Android / Laptop): WLAN-Hotspot am Handy an → blaue http://<ip>:8080 URL im Browser öffnen.",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(4), 0))

        separator(s_in, theme).pack(fill="x", pady=(px(12), px(8)))
        s_btns = frame(s_in)
        s_btns.pack(fill="x")
        small_button(s_btns, theme, "HaloOS Fast-USB Video AN", lambda: self._fastusb_clicked(True)).pack(
            side="left", padx=(0, px(8))
        )
        small_button(s_btns, theme, "Zurück auf Standard UVC", lambda: self._fastusb_clicked(False)).pack(
            side="left", padx=(0, px(8))
        )
        small_button(s_btns, theme, "Android APK herunterladen (GitHub)", self._on_open_releases).pack(side="left")

        self._stream_lbl = Text(
            s_in,
            "Tipp: Im Standard-Modus (uvc,adb) klappt der Handy-Stream sofort ohne Umschalten. Fast-USB ist optional für H.264 High-Bitrate.",
            theme.small,
            fg=SUB,
            wrap=True,
        )
        self._stream_lbl.pack(anchor="w", fill="x", pady=(px(8), 0))

    # ----------------------------------------------------------------- Helpers & Callbacks

    def _refresh_font_select(self) -> None:
        opts = [(fid, lbl) for fid, lbl in BUILTIN_FONT_STYLES if fid != "default"]
        if self._custom_font_pack is not None and self._custom_font_name:
            opts.append(("__custom__", f"Datei: {self._custom_font_name}"))
        self.font_select.show(opts, self._selected_font)

    def _scan_clicked(self) -> None:
        self._status_lbl.configure(text="Suche DJI Goggles Integra / Goggles 2 über ADB…", fg=SUB)
        self._on_scan()

    def _pick_buffers(self, val: str) -> None:
        self._selected_buffers = int(val)

    def _apply_latency_clicked(self) -> None:
        self._lat_lbl.configure(
            text=f"Wende Live-Patch (bufferCount={self._selected_buffers}) mit Backup & Syntax-Check an…",
            fg=SUB,
        )
        self._on_apply_latency(self._selected_buffers)

    def _restore_latency_clicked(self) -> None:
        self._lat_lbl.configure(text="Stelle Original halo_analog.sh aus Backup wieder her…", fg=SUB)
        self._on_restore_latency()

    def _pick_font(self, style_id: str) -> None:
        self._selected_font = style_id

    def _load_custom_font(self) -> None:
        path = filedialog.askopenfilename(
            parent=self,
            title="Eigene Font-Datei für HaloOS wählen (.ttf, .otf, Betaflight .mcm, .n3font)",
            filetypes=[
                ("Alle OSD-Schriften", "*.ttf *.otf *.ttc *.mcm *.n3font"),
                ("TrueType / OpenType", "*.ttf *.otf *.ttc"),
                ("Betaflight / INAV OSD (.mcm)", "*.mcm"),
                ("OpenN3 Font Pack (.n3font)", "*.n3font"),
            ],
        )
        if not path:
            return
        try:
            pack = compile_custom_font_file(path)
        except Exception as exc:
            self.set_font_feedback(f"Font-Fehler: {exc}", ok=False)
            self._on_log(f"Integra custom font compile failed ({path}): {exc}")
            return
        self._custom_font_pack = pack
        self._custom_font_name = Path(path).name
        self._selected_font = "__custom__"
        self._refresh_font_select()
        self.set_font_feedback(f"Custom Font '{pack.family_name}' bereit für Integra HaloOS Export.", ok=True)

    def _sync_one_clicked(self) -> None:
        self._font_lbl.configure(text="Konvertiere Font zu HaloOS PNG (24×36 & 36×54) & übertrage…", fg=SUB)
        if self._selected_font == "__custom__" and self._custom_font_pack is not None:
            self._on_sync_font(Path(self._custom_font_name).stem, self._custom_font_pack.data, "#FFFFFF")
        else:
            self._on_sync_font(self._selected_font, None, "#FFFFFF")

    def _sync_all_clicked(self) -> None:
        self._font_lbl.configure(text="Konvertiere & übertrage alle 30 Custom Fonts auf Integra (HaloOS)…", fg=SUB)
        self._on_sync_all_fonts("#FFFFFF")

    def _export_local_clicked(self) -> None:
        dest = filedialog.askdirectory(
            parent=self,
            title="Zielordner für HaloOS Fonts wählen (z. B. SD-Karte / halo/fonts/)",
        )
        if not dest:
            return
        try:
            dest_p = Path(dest)
            if self._selected_font == "__custom__" and self._custom_font_pack is not None:
                folder = dest_p / halo_font_folder_name(Path(self._custom_font_name).stem)
                folder.mkdir(parents=True, exist_ok=True)
                p24, p36 = export_n3font_to_halo_pngs(self._custom_font_pack.data, fg_color="#FFFFFF")
                (folder / "font_24x36.png").write_bytes(p24)
                (folder / "font_36x54.png").write_bytes(p36)
                self.set_font_feedback(f"Custom Font lokal exportiert: {folder}", ok=True)
            else:
                created = export_halo_fonts_to_folder(dest_p, [self._selected_font], fg_color="#FFFFFF")
                self.set_font_feedback(f"HaloOS PNG-Font lokal exportiert: {created[0]}", ok=True)
        except Exception as exc:
            self.set_font_feedback(f"Export-Fehler: {exc}", ok=False)

    def _fastusb_clicked(self, enable: bool) -> None:
        self._stream_lbl.configure(
            text="Schalte HaloOS USB-Modus um (dauert ca. 2–5 Sekunden)…",
            fg=SUB,
        )
        self._on_set_fastusb(enable)

    # ----------------------------------------------------------------- Feedback setters

    def show_integra_info(self, info: IntegraInfo) -> None:
        self._status_lbl.configure(text=info.summary_line, fg=OK if info.connected else FG)
        if info.connected and info.analog_buffer_count in (2, 3, 4):
            self._selected_buffers = info.analog_buffer_count
            self.buf_choice.choose(str(info.analog_buffer_count))
            bak_note = " (Original-Backup .bn3.bak vorhanden)" if info.analog_backup_exists else ""
            self._lat_lbl.configure(
                text=f"Aktuell auf der Brille: bufferCount={info.analog_buffer_count}{bak_note}.",
                fg=OK if info.analog_buffer_count < 4 else SUB,
            )

    def set_latency_feedback(self, msg: str, *, ok: bool = True) -> None:
        self._lat_lbl.configure(text=msg, fg=OK if ok else FG)

    def set_font_feedback(self, msg: str, *, ok: bool = True) -> None:
        self._font_lbl.configure(text=msg, fg=OK if ok else FG)

    def set_stream_feedback(self, msg: str, *, ok: bool = True) -> None:
        self._stream_lbl.configure(text=msg, fg=OK if ok else FG)

    def show(self, m: Model, cfg: StreamConfig) -> None:
        if not self._present(m, None):
            return
        stack(
            [
                (self.status_card, True),
                (self.latency_card, True),
                (self.fonts_card, True),
                (self.stream_card, True),
            ],
            self.theme.px(GAP),
        )
