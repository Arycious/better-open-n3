# SPDX-License-Identifier: GPL-3.0-or-later
"""Interactive Custom OSD Editor (Drag & Drop, 10 Presets, Custom Font Import) & Field Phone Stream page."""

from __future__ import annotations

from pathlib import Path
import tkinter as tk
from tkinter import colorchooser, filedialog
from typing import Callable

from .. import flow
from ..config import StreamConfig
from ..custom_osd import (
    ANALOG_BOOST_LABELS,
    BATT_VIEW_LABELS,
    BOX_MODE_LABELS,
    BUILTIN_FONT_STYLES,
    CANVAS_H,
    CANVAS_W,
    ELEMENT_KEYS,
    ELEMENT_LABELS,
    HUD_FRAME_LABELS,
    OSD_BOX_BRACKET,
    OSD_BOX_OUTLINE,
    OSD_BOX_PILL,
    OSD_BOX_SOLID,
    OSD_MODE_CUSTOM,
    OSD_MODE_OFF,
    OSD_MODE_STOCK,
    OSD_PRESET_CATALOG,
    RETICLE_LABELS,
    UI_LARGE,
    UI_SMALL,
    UI_TEXT,
    CompiledFontPack,
    OsdConfig,
    OsdElement,
    compile_builtin_font,
    compile_custom_font_file,
    encode_qr_matrix,
    local_osd_font_path,
    make_preset_config,
    save_local_osd_config,
)
from ..flow import Model
from .pages import GAP, Act, Page, stack
from .theme import BLUE, CARD, FG, LINE, OK, SOFT, SUB, Theme
from .widgets import Box, Button, Choice, Select, Switch, Text, frame, separator, small_button

SAMPLE_TEXTS: dict[str, tuple[str, str]] = {
    "callsign": ("", "PILOT"),
    "craft": ("", "N3 FPV"),
    "channel": ("CH", "R5 5806"),
    "bars": ("", "▂▄▆█"),
    "dbm": ("", "-46 dBm"),
    "batt": ("BAT", "7.9V 82%"),
    "timer": ("FLY", "03:42"),
    "rec": ("", "REC 01:24"),
    "ant": ("ANT", "Dual"),
    "stream": ("", "LIVE :8080"),
}


class OsdPage(Page):
    """Visual Custom OSD Designer + 10 Presets + Font Compiler + Field Phone Stream Config."""

    name = "OSD"

    def __init__(
        self,
        parent: tk.Misc,
        theme: Theme,
        act: Act,
        osd_cfg: OsdConfig,
        on_sync_goggles: Callable[[OsdConfig, bytes | None], None],
        on_log: Callable[[str], None],
        on_integra_scan: Callable[[], None] | None = None,
        on_integra_sync_one: Callable[[OsdConfig, bytes | None], None] | None = None,
        on_integra_sync_all: Callable[[OsdConfig], None] | None = None,
    ) -> None:
        super().__init__(parent, theme, act)
        self.osd = osd_cfg
        self._on_sync_goggles = on_sync_goggles
        self._on_log = on_log
        self._on_integra_scan = on_integra_scan
        self._on_integra_sync_one = on_integra_sync_one
        self._on_integra_sync_all = on_integra_sync_all
        self._selected_el = "callsign"
        self._dragging_el: str | None = None
        self._drag_offset = (0, 0)
        self._el_boxes: dict[str, tuple[int, int, int, int]] = {}
        self._compiled_font: CompiledFontPack | None = None
        self._preview_family = "Segoe UI"
        self._suppress_entry = False

        # Restore previously compiled local custom font if present
        saved_font = local_osd_font_path()
        if saved_font.is_file() and self.osd.font_source not in ("default", ""):
            try:
                self._compiled_font = compile_custom_font_file(saved_font)
            except Exception:
                self._compiled_font = None
        self._update_preview_font_family()

        px = theme.px

        # ---- Card 1: Interactive Drag & Drop 16:9 FPV OSD Preview ----
        self.preview_card, p_in = self._panel()
        head = frame(p_in)
        head.pack(fill="x")
        title_box = frame(head)
        title_box.pack(side="left", fill="x", expand=True)
        Text(title_box, "Custom OSD Live-Editor", theme.title).pack(anchor="w")
        self._sub_lbl = Text(
            title_box,
            "Ziehe Elemente direkt mit der Maus im Vorschaubild an deine Wunschposition.",
            theme.small,
            fg=SUB,
            wrap=True,
        )
        self._sub_lbl.pack(anchor="w", fill="x", pady=(px(2), 0))
        self.sync_btn = Button(head, theme, "Auf Goggles speichern", self._sync_clicked)
        self.sync_btn.pack(side="right", padx=(px(12), 0))

        self._cw, self._ch = px(512), px(288)  # exact 16:9 scaled from 640x360 (0.8x * DPI)
        c_wrap = tk.Frame(p_in, bg=LINE, padx=1, pady=1)
        c_wrap.pack(pady=(px(14), px(10)))
        self.canvas = tk.Canvas(
            c_wrap,
            width=self._cw,
            height=self._ch,
            bg="#0d131a",
            bd=0,
            highlightthickness=0,
            cursor="hand2",
        )
        self.canvas.pack()
        self.canvas.bind("<ButtonPress-1>", self._on_canvas_down)
        self.canvas.bind("<B1-Motion>", self._on_canvas_drag)
        self.canvas.bind("<ButtonRelease-1>", self._on_canvas_up)

        # Element quick-inspector bar directly under the canvas
        insp = frame(p_in)
        insp.pack(fill="x", pady=(px(4), 0))
        self.el_select = Select(insp, theme, self._pick_element)
        self.el_select.pack(side="left", fill="x", expand=True, padx=(0, px(10)))
        Text(insp, "Sichtbar", theme.label, fg=SUB).pack(side="left", padx=(0, px(6)))
        self.el_switch = Switch(insp, theme, self._toggle_selected_element)
        self.el_switch.pack(side="left", padx=(0, px(12)))
        self.el_size = Choice(
            insp,
            theme,
            [("0", "S", ""), ("1", "M", ""), ("2", "L", "")],
            self._change_selected_size,
            height=38,
        )
        self.el_size.pack(side="left")

        self._status_lbl = Text(p_in, "", theme.small, fg=OK, wrap=True)
        self._status_lbl.pack(anchor="w", fill="x", pady=(px(8), 0))

        # ---- Card 2: 10 Built-in Presets, Custom Font File Loader & Styling ----
        self.style_card, s_in = self._panel()
        Text(s_in, "10 OSD-Presets, Eigener Font & Design", theme.bold).pack(anchor="w")
        Text(
            s_in,
            "Wähle eines der 10 vorgefertigten FPV-/HUD-Designs als Basis oder lade deine eigene Schriftdatei (.ttf, .otf, Betaflight .mcm).",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(2), px(6)))

        self.mode_choice = Choice(
            self._line(s_in, "OSD Modus", 108),
            theme,
            [(str(OSD_MODE_CUSTOM), "Custom OSD", ""), (str(OSD_MODE_STOCK), "Stock", ""), (str(OSD_MODE_OFF), "Aus", "")],
            self._set_mode,
            height=40,
        )
        self.mode_choice.pack(side="left", fill="x", expand=True)

        self.preset_select = Select(self._line(s_in, "10 Presets", 108), theme, self._apply_preset)
        self.preset_select.pack(side="left", fill="x", expand=True)
        self._preset_desc = Text(s_in, "", theme.small, fg=SUB, wrap=True)
        self._preset_desc.pack(anchor="w", fill="x", pady=(px(4), 0))

        font_row = self._line(s_in, "OSD Schrift", 108)
        self.font_select = Select(font_row, theme, self._pick_builtin_font)
        self.font_select.pack(side="left", fill="x", expand=True, padx=(0, px(8)))
        self.font_btn = small_button(font_row, theme, "Font-Datei (.ttf/.otf/.mcm)…", self._load_font_file)
        self.font_btn.pack(side="right")

        # Callsign & Craft inputs
        txt_row = self._line(s_in, "Callsign / Name", 108)
        self.callsign_var = tk.StringVar(value=self.osd.callsign)
        self.craft_var = tk.StringVar(value=self.osd.craft)
        self.callsign_entry = tk.Entry(
            txt_row,
            textvariable=self.callsign_var,
            bg=SOFT,
            fg=FG,
            insertbackground=FG,
            relief="flat",
            font=theme.body,
            width=14,
        )
        self.callsign_entry.pack(side="left", ipady=px(6), padx=(0, px(8)))
        self.craft_entry = tk.Entry(
            txt_row,
            textvariable=self.craft_var,
            bg=SOFT,
            fg=FG,
            insertbackground=FG,
            relief="flat",
            font=theme.body,
            width=16,
        )
        self.craft_entry.pack(side="left", fill="x", expand=True, ipady=px(6))
        self.callsign_var.trace_add("write", lambda *_: self._on_text_changed())
        self.craft_var.trace_add("write", lambda *_: self._on_text_changed())

        self.box_select = Select(self._line(s_in, "Box-Stil", 108), theme, self._set_box_mode)
        self.box_select.pack(side="left", fill="x", expand=True)

        self.reticle_select = Select(self._line(s_in, "Fadenkreuz", 108), theme, self._set_reticle)
        self.reticle_select.pack(side="left", fill="x", expand=True)

        self.frame_select = Select(self._line(s_in, "HUD-Rahmen", 108), theme, self._set_hud_frame)
        self.frame_select.pack(side="left", fill="x", expand=True)

        self.batt_view_select = Select(self._line(s_in, "Akku-Format", 108), theme, self._set_batt_view)
        self.batt_view_select.pack(side="left", fill="x", expand=True)

        col_row = self._line(s_in, "Farben", 108)
        self.fg_btn = small_button(col_row, theme, f"Text {self.osd.fg_color}", lambda: self._pick_color("fg"))
        self.fg_btn.pack(side="left", padx=(0, px(6)))
        self.acc_btn = small_button(col_row, theme, f"Akzent {self.osd.accent_color}", lambda: self._pick_color("accent"))
        self.acc_btn.pack(side="left", padx=(0, px(6)))
        self.batt_btn = small_button(col_row, theme, f"Akku {self.osd.batt_color or 'Auto'}", lambda: self._pick_color("batt"))
        self.batt_btn.pack(side="left", padx=(0, px(6)))
        small_button(col_row, theme, "Alle an", lambda: self._set_all_elements(True)).pack(side="left", padx=(0, px(6)))
        small_button(col_row, theme, "Reset", lambda: self._apply_preset(str(self.osd.preset))).pack(side="left")

        # ---- Card 3: Field Phone Live-Stream (Standalone On-Goggles WebServer) ----
        self.field_card, f_in = self._panel()
        f_top = frame(f_in)
        f_top.pack(fill="x")
        f_words = frame(f_top)
        f_words.pack(side="left", fill="x", expand=True)
        Text(f_words, "Handy-Live-Stream im Feld (Ohne PC)", theme.bold).pack(anchor="w")
        Text(
            f_words,
            "Startet direkt auf den Goggles einen Live-WebPlayer unter http://192.168.60.2:8080 (für Android & iPhone im Browser ohne App-Zwang).",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(2), 0))
        self.stream_switch = Switch(f_top, theme, self._toggle_field_stream)
        self.stream_switch.pack(side="right", padx=(px(12), 0))

        separator(f_in, theme).pack(fill="x", pady=(px(14), px(4)))

        self.fps_choice = Choice(
            self._line(f_in, "Stream FPS", 108),
            theme,
            [("15", "15 FPS (Eco)", ""), ("30", "30 FPS", ""), ("60", "60 FPS", "")],
            self._set_stream_fps,
            height=40,
        )
        self.fps_choice.pack(side="left", fill="x", expand=True)

        osd_s_row = self._line(f_in, "OSD im Stream", 108)
        self.stream_osd_switch = Switch(osd_s_row, theme, self._toggle_stream_osd)
        self.stream_osd_switch.pack(side="left")
        Text(
            osd_s_row,
            "Custom-OSD auch auf dem Handy anzeigen (funktioniert für 5.8 GHz Analog & DJI O4 Digital)",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(side="left", fill="x", expand=True, padx=(px(10), 0))

        self.boost_select = Select(self._line(f_in, "Analog-Boost", 108), theme, self._set_analog_boost)
        self.boost_select.pack(side="left", fill="x", expand=True)

        guide = Box(f_in, theme, bg=SOFT, outside=CARD, radius=14)
        guide.pack(fill="x", pady=(px(14), 0))
        g_in = frame(guide)
        g_in.pack(fill="x", padx=px(16), pady=px(12))

        qr_mat = encode_qr_matrix("http://192.168.60.2:8080")
        q_mod = max(3, px(3))
        q_pad = q_mod * 2
        q_sz = len(qr_mat) * q_mod + 2 * q_pad
        qr_cv = tk.Canvas(g_in, width=q_sz, height=q_sz, bg="#FFFFFF", highlightthickness=0, bd=0)
        qr_cv.pack(side="right", padx=(px(14), 0))
        for qr_r, row_vals in enumerate(qr_mat):
            for qr_c, dark in enumerate(row_vals):
                if dark:
                    x0 = q_pad + qr_c * q_mod
                    y0 = q_pad + qr_r * q_mod
                    qr_cv.create_rectangle(x0, y0, x0 + q_mod, y0 + q_mod, fill="#090C10", outline="")

        g_txt = frame(g_in)
        g_txt.pack(side="left", fill="both", expand=True)
        Text(g_txt, "Plug & Play Live-Stream auf jedes Smartphone (ohne PC):", theme.label_bold).pack(anchor="w")
        Text(
            g_txt,
            "1. USB-C Plug & Play (Android & iPhone): Handy per USB-C (oder Pocket-Router) an die Goggles N3 stecken → automatisches DHCP ohne Internet-Verlust!\n"
            "2. Einfach QR-Code scannen oder im Browser http://n3.local:8080 bzw. http://192.168.60.2:8080 öffnen.\n"
            "3. Direkt im Brillen-Menü schaltbar: Settings › Analog › Stream screen  (läuft bei DJI O4 Digital & 5.8 GHz Analog!)",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(4), 0))

        # ---- Card 4: DJI Goggles Integra / Goggles 2 (HaloOS) Brick-Safe Support ----
        self.integra_card, i_in = self._panel()
        i_top = frame(i_in)
        i_top.pack(fill="x")
        i_words = frame(i_top)
        i_words.pack(side="left", fill="x", expand=True)
        Text(i_words, "DJI Goggles Integra / Goggles 2 (HaloOS)", theme.bold).pack(anchor="w")
        Text(
            i_words,
            "100 % Brick-Safe: Exportiert unsere 30 Custom FPV-Fonts als native HaloOS PNG-Sheets (24×36 & 36×54) "
            "ausschließlich nach /blackbox/halo/fonts/ — niemals /vendor, /system oder halo_boot.sh.",
            theme.small,
            fg=SUB,
            wrap=True,
        ).pack(anchor="w", fill="x", pady=(px(2), 0))
        self.integra_scan_btn = small_button(i_top, theme, "Integra suchen", self._integra_scan_clicked)
        self.integra_scan_btn.pack(side="right", padx=(px(10), 0))

        self._integra_status_lbl = Text(
            i_in,
            "Bereit: Integra/G2 mit HaloOS per USB-C anschließen und 'Integra suchen' klicken (oder Fonts lokal für SD exportieren).",
            theme.small,
            fg=SUB,
            wrap=True,
        )
        self._integra_status_lbl.pack(anchor="w", fill="x", pady=(px(10), px(8)))

        i_btns = frame(i_in)
        i_btns.pack(fill="x")
        self.integra_sync_one_btn = small_button(
            i_btns, theme, "Aktuellen Font → Integra", self._integra_sync_one_clicked
        )
        self.integra_sync_one_btn.pack(side="left", padx=(0, px(8)))
        self.integra_sync_all_btn = small_button(
            i_btns, theme, "Alle 30 Fonts → Integra", self._integra_sync_all_clicked
        )
        self.integra_sync_all_btn.pack(side="left", padx=(0, px(8)))
        self.integra_export_btn = small_button(
            i_btns, theme, "HaloOS PNGs lokal exportieren…", self._integra_export_local_clicked
        )
        self.integra_export_btn.pack(side="left")

        self._refresh_controls()

    # ----------------------------------------------------------------- State & Persistence

    def _persist_local(self) -> None:
        try:
            save_local_osd_config(self.osd)
            if self._compiled_font is not None:
                local_osd_font_path().write_bytes(self._compiled_font.data)
            elif self.osd.font_source in ("default", "") and local_osd_font_path().is_file():
                local_osd_font_path().unlink(missing_ok=True)
        except Exception as exc:
            self._on_log(f"OSD save warning: {exc}")

    def _update_preview_font_family(self) -> None:
        src = self.osd.font_source
        preview_map = {
            "cyber_rog": "ROG Fonts",
            "digital_lcd": "Consolas",
            "ocr_avionics": "OCR A Extended",
            "agency_race": "Agency FB",
            "agency_turbo": "Agency FB",
            "din_autobahn": "Bahnschrift",
            "racing_bold": "Bahnschrift",
            "rubik_modern": "Rubik",
            "rubik_speed": "Rubik",
            "eras_moto": "Eras Bold ITC",
            "military_stencil": "Stencil",
            "military_hud": "Lucida Console",
            "cyber_mono": "Cascadia Mono",
            "cinema_gothic": "Century Gothic",
            "impact_static": "Impact",
            "whoop_round": "Arial Rounded MT Bold",
            "arcade_pixel": "Courier New",
            "arcade_turbo": "Courier New",
            "dot_matrix": "Courier New",
            "cyber_scanline": "Agency FB",
            "circuit_trace": "OCR A Extended",
            "holo_wireframe": "Impact",
            "glitch_shatter": "ROG Fonts",
            "alien_geometric": "OCR A Extended",
            "crystal_shard": "Courier New",
            "quantum_barcode": "Impact",
            "origami_shard": "ROG Fonts",
            "neural_starmap": "OCR A Extended",
            "monolith_rune": "OCR A Extended",
            "sonar_ripple": "Impact",
        }
        if src in preview_map:
            self._preview_family = preview_map[src]
        elif self._compiled_font is not None:
            self._preview_family = self._compiled_font.family_name or "Segoe UI"
        else:
            self._preview_family = "Segoe UI"

    def _refresh_controls(self) -> None:
        mode_key = str(
            self.osd.mode if self.osd.mode in (OSD_MODE_OFF, OSD_MODE_STOCK) else OSD_MODE_CUSTOM
        )
        self.mode_choice.choose(mode_key)

        preset_opts = [(str(p.index), f"{p.index}. {p.name}") for p in OSD_PRESET_CATALOG]
        self.preset_select.show(preset_opts, str(self.osd.preset))
        p_info = OSD_PRESET_CATALOG[max(0, min(9, self.osd.preset - 1))]
        self._preset_desc.configure(text=p_info.subtitle)

        font_opts = list(BUILTIN_FONT_STYLES)
        cur_font = self.osd.font_source or "default"
        if cur_font not in dict(font_opts):
            custom_lbl = f"Datei: {Path(cur_font).name}"
            font_opts.append((cur_font, custom_lbl))
        self.font_select.show(font_opts, cur_font)

        self.box_select.show([(str(k), lbl) for k, lbl in BOX_MODE_LABELS], str(self.osd.box_mode))
        self.reticle_select.show([(str(k), lbl) for k, lbl in RETICLE_LABELS], str(self.osd.reticle))
        self.frame_select.show([(str(k), lbl) for k, lbl in HUD_FRAME_LABELS], str(self.osd.hud_frame))
        self.batt_view_select.show([(str(k), lbl) for k, lbl in BATT_VIEW_LABELS], str(self.osd.batt_view))

        self.fg_btn.update_button(text=f"Text {self.osd.fg_color}")
        self.acc_btn.update_button(text=f"Akzent {self.osd.accent_color}")
        self.batt_btn.update_button(text=f"Akku {self.osd.batt_color or 'Auto'}")

        el_opts = [
            (k, f"{'●' if self.osd.elements[k].on else '○'}  {ELEMENT_LABELS[k]}")
            for k in ELEMENT_KEYS
        ]
        self.el_select.show(el_opts, self._selected_el)
        sel = self.osd.elements[self._selected_el]
        self.el_switch.show(sel.on)
        self.el_size.choose(str(sel.size))

        self.stream_switch.show(self.osd.field_stream_enabled)
        fps_str = str(self.osd.field_stream_fps if self.osd.field_stream_fps in (15, 30, 60) else 30)
        self.fps_choice.choose(fps_str)
        self.stream_osd_switch.show(self.osd.field_stream_osd)
        self.boost_select.show([(str(k), lbl) for k, lbl in ANALOG_BOOST_LABELS], str(self.osd.analog_boost))

        self._draw_preview()

    # ----------------------------------------------------------------- User Actions

    def _set_mode(self, val: str) -> None:
        self.osd.mode = int(val)
        self._persist_local()
        self._refresh_controls()

    def _apply_preset(self, val: str) -> None:
        idx = int(val)
        keep_stream = (
            self.osd.field_stream_enabled,
            self.osd.field_stream_port,
            self.osd.field_stream_fps,
            self.osd.field_stream_osd,
        )
        keep_font_src = self.osd.font_source
        has_user_file = keep_font_src not in dict(BUILTIN_FONT_STYLES) and Path(keep_font_src).suffix != ""
        new_cfg = make_preset_config(
            idx,
            callsign=self.osd.callsign,
            craft=self.osd.craft,
            keep_stream=keep_stream,
        )
        if has_user_file and self._compiled_font is not None:
            new_cfg.font_source = keep_font_src
        else:
            rec_font = OSD_PRESET_CATALOG[idx - 1].recommended_font
            new_cfg.font_source = rec_font
            self._compiled_font = compile_builtin_font(rec_font)
        self.osd = new_cfg
        self._update_preview_font_family()
        self._persist_local()
        self._status_lbl.configure(text=f"Preset '{OSD_PRESET_CATALOG[idx - 1].name}' geladen.")
        self._refresh_controls()

    def _pick_builtin_font(self, style_id: str) -> None:
        self.osd.font_source = style_id
        self.osd.use_custom_font = style_id != "default"
        if style_id in dict(BUILTIN_FONT_STYLES):
            self._compiled_font = compile_builtin_font(style_id)
        self._update_preview_font_family()
        self._persist_local()
        self._status_lbl.configure(text=f"OSD-Schrift gesetzt: {dict(BUILTIN_FONT_STYLES).get(style_id, style_id)}")
        self._refresh_controls()

    def _load_font_file(self) -> None:
        path = filedialog.askopenfilename(
            parent=self,
            title="Eigene OSD-Schriftdatei wählen (.ttf, .otf, Betaflight .mcm, .n3font)",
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
            self._status_lbl.configure(text=f"Font-Fehler: {exc}")
            self._on_log(f"Custom font load failed ({path}): {exc}")
            return
        self._compiled_font = pack
        self.osd.font_source = Path(path).name
        self.osd.use_custom_font = True
        self._update_preview_font_family()
        self._persist_local()
        kb = len(pack.data) / 1024.0
        self._status_lbl.configure(
            text=f"Custom Font '{pack.family_name}' kompiliert ({kb:.1f} KB, 36/48/63px Antialiased N3FN)."
        )
        self._refresh_controls()

    def _on_text_changed(self) -> None:
        if self._suppress_entry:
            return
        self.osd.callsign = self.callsign_var.get()[:24]
        self.osd.craft = self.craft_var.get()[:24]
        self._persist_local()
        self._draw_preview()

    def _set_box_mode(self, val: str) -> None:
        self.osd.box_mode = int(val)
        self.osd.mode = OSD_MODE_CUSTOM
        self._persist_local()
        self._refresh_controls()

    def _set_reticle(self, val: str) -> None:
        self.osd.reticle = int(val)
        self.osd.mode = OSD_MODE_CUSTOM
        self._persist_local()
        self._refresh_controls()

    def _set_hud_frame(self, val: str) -> None:
        self.osd.hud_frame = int(val)
        self.osd.mode = OSD_MODE_CUSTOM
        self._persist_local()
        self._refresh_controls()

    def _set_batt_view(self, val: str) -> None:
        self.osd.batt_view = max(0, min(3, int(val)))
        self.osd.mode = OSD_MODE_CUSTOM
        self._persist_local()
        self._refresh_controls()

    def _pick_color(self, which: str) -> None:
        initial = (
            self.osd.fg_color if which == "fg"
            else (self.osd.batt_color or "#FF802A") if which == "batt"
            else self.osd.accent_color
        )
        _, hex_col = colorchooser.askcolor(color=initial, parent=self, title="OSD-Farbe wählen")
        if not hex_col:
            return
        if which == "fg":
            self.osd.fg_color = hex_col.upper()
        elif which == "batt":
            self.osd.batt_color = hex_col.upper()
        else:
            self.osd.accent_color = hex_col.upper()
        self.osd.mode = OSD_MODE_CUSTOM
        self._persist_local()
        self._refresh_controls()

    def _set_all_elements(self, on: bool) -> None:
        for k in ELEMENT_KEYS:
            cur = self.osd.elements[k]
            self.osd.elements[k] = OsdElement(on=on, size=cur.size, x=cur.x, y=cur.y)
        self.osd.mode = OSD_MODE_CUSTOM
        self._persist_local()
        self._refresh_controls()

    def _pick_element(self, key: str) -> None:
        if key in ELEMENT_KEYS:
            self._selected_el = key
            self._refresh_controls()

    def _toggle_selected_element(self, on: bool) -> None:
        cur = self.osd.elements[self._selected_el]
        self.osd.elements[self._selected_el] = OsdElement(on=on, size=cur.size, x=cur.x, y=cur.y)
        self.osd.mode = OSD_MODE_CUSTOM
        self._persist_local()
        self._refresh_controls()

    def _change_selected_size(self, sz: str) -> None:
        cur = self.osd.elements[self._selected_el]
        self.osd.elements[self._selected_el] = OsdElement(on=cur.on, size=int(sz), x=cur.x, y=cur.y)
        self.osd.mode = OSD_MODE_CUSTOM
        self._persist_local()
        self._refresh_controls()

    def _toggle_field_stream(self, on: bool) -> None:
        self.osd.field_stream_enabled = on
        self._persist_local()
        self._refresh_controls()

    def _set_stream_fps(self, fps: str) -> None:
        self.osd.field_stream_fps = int(fps)
        self._persist_local()
        self._refresh_controls()

    def _toggle_stream_osd(self, on: bool) -> None:
        self.osd.field_stream_osd = on
        self._persist_local()
        self._refresh_controls()

    def _set_analog_boost(self, val: str) -> None:
        self.osd.analog_boost = max(0, min(3, int(val)))
        self._persist_local()
        self._refresh_controls()

    def _sync_clicked(self) -> None:
        self._persist_local()
        font_bytes = self._compiled_font.data if (self._compiled_font and self.osd.use_custom_font) else None
        self._on_sync_goggles(self.osd.clone(), font_bytes)

    def set_sync_feedback(self, msg: str) -> None:
        self._status_lbl.configure(text=msg)

    def set_integra_feedback(self, msg: str, *, ok: bool = True) -> None:
        self._integra_status_lbl.configure(text=msg, fg=OK if ok else SUB)

    def _integra_scan_clicked(self) -> None:
        if self._on_integra_scan is not None:
            self._integra_status_lbl.configure(text="Suche DJI Goggles Integra / Goggles 2 über ADB…", fg=SUB)
            self._on_integra_scan()

    def _integra_sync_one_clicked(self) -> None:
        self._persist_local()
        if self._on_integra_sync_one is not None:
            font_bytes = self._compiled_font.data if (self._compiled_font and self.osd.use_custom_font) else None
            self._integra_status_lbl.configure(text="Konvertiere Font zu HaloOS PNG (24×36 & 36×54) & übertrage…", fg=SUB)
            self._on_integra_sync_one(self.osd.clone(), font_bytes)

    def _integra_sync_all_clicked(self) -> None:
        self._persist_local()
        if self._on_integra_sync_all is not None:
            self._integra_status_lbl.configure(text="Konvertiere & übertrage alle 30 Custom Fonts auf Integra (HaloOS)…", fg=SUB)
            self._on_integra_sync_all(self.osd.clone())

    def _integra_export_local_clicked(self) -> None:
        from ..integra import export_halo_fonts_to_folder, export_n3font_to_halo_pngs, halo_font_folder_name

        dest = filedialog.askdirectory(
            parent=self,
            title="Zielordner für HaloOS Fonts wählen (z. B. SD-Karte / halo/fonts/)",
        )
        if not dest:
            return
        try:
            dest_p = Path(dest)
            if self._compiled_font is not None and self.osd.font_source not in dict(BUILTIN_FONT_STYLES):
                folder = dest_p / halo_font_folder_name(Path(self.osd.font_source).stem)
                folder.mkdir(parents=True, exist_ok=True)
                p24, p36 = export_n3font_to_halo_pngs(self._compiled_font.data, fg_color=self.osd.fg_color)
                (folder / "font_24x36.png").write_bytes(p24)
                (folder / "font_36x54.png").write_bytes(p36)
                self.set_integra_feedback(f"Custom Font lokal exportiert nach: {folder}", ok=True)
            else:
                fid = self.osd.font_source if self.osd.font_source in dict(BUILTIN_FONT_STYLES) else "monolith_rune"
                created = export_halo_fonts_to_folder(dest_p, [fid], fg_color=self.osd.fg_color)
                self.set_integra_feedback(f"HaloOS PNG-Font exportiert nach: {created[0]}", ok=True)
        except Exception as exc:
            self.set_integra_feedback(f"HaloOS Export-Fehler: {exc}", ok=False)
            self._on_log(f"HaloOS local export failed: {exc}")

    # ----------------------------------------------------------------- Drag & Drop Canvas

    def _to_canvas(self, ux: float, uy: float) -> tuple[int, int]:
        return round(ux * self._cw / CANVAS_W), round(uy * self._ch / CANVAS_H)

    def _to_units(self, cx: float, cy: float) -> tuple[int, int]:
        ux = max(6, min(600, round(cx * CANVAS_W / self._cw)))
        uy = max(8, min(340, round(cy * CANVAS_H / self._ch)))
        return ux, uy

    def _on_canvas_down(self, event: tk.Event) -> None:
        for key in reversed(ELEMENT_KEYS):
            box = self._el_boxes.get(key)
            if not box:
                continue
            x0, y0, x1, y1 = box
            if x0 <= event.x <= x1 and y0 <= event.y <= y1:
                self._selected_el = key
                self._dragging_el = key
                self._drag_offset = (event.x - x0, event.y - y0)
                self._refresh_controls()
                return

    def _on_canvas_drag(self, event: tk.Event) -> None:
        if not self._dragging_el:
            return
        nx = event.x - self._drag_offset[0]
        ny = event.y - self._drag_offset[1]
        ux, uy = self._to_units(nx, ny)
        cur = self.osd.elements[self._dragging_el]
        self.osd.elements[self._dragging_el] = OsdElement(on=True, size=cur.size, x=ux, y=uy)
        self.osd.mode = OSD_MODE_CUSTOM
        self._draw_preview()

    def _on_canvas_up(self, _event: tk.Event) -> None:
        if self._dragging_el:
            self._dragging_el = None
            self._persist_local()
            self._refresh_controls()

    def _draw_preview(self) -> None:
        c = self.canvas
        c.delete("all")
        self._el_boxes.clear()
        w, h = self._cw, self._ch

        # Simulated FPV sky + horizon + ground backdrop
        c.create_rectangle(0, 0, w, int(h * 0.52), fill="#162638", width=0)
        c.create_rectangle(0, int(h * 0.52), w, h, fill="#182019", width=0)
        c.create_line(0, int(h * 0.52), w, int(h * 0.52), fill="#293d4f", width=1)
        # Safe-zone subtle grid
        for frac in (0.25, 0.5, 0.75):
            c.create_line(int(w * frac), 0, int(w * frac), h, fill="#1d2c3a", dash=(2, 6))

        if self.osd.mode == OSD_MODE_OFF:
            c.create_text(w // 2, h // 2, text="OSD AUS", fill=SUB, font=self.theme.bold)
            return

        if self.osd.mode == OSD_MODE_STOCK:
            bx0, by0 = self._to_canvas(20, 326)
            bx1, by1 = self._to_canvas(130, 350)
            c.create_rectangle(bx0, by0, bx1, by1, fill="#10151B", outline="#2C353F")
            c.create_text((bx0 + bx1) // 2, (by0 + by1) // 2, text="▂▄▆█ R5 5806", fill=FG, font=self.theme.small)
            vx0, vy0 = self._to_canvas(520, 326)
            vx1, vy1 = self._to_canvas(620, 350)
            c.create_rectangle(vx0, vy0, vx1, vy1, fill="#10151B", outline="#2C353F")
            c.create_text((vx0 + vx1) // 2, (vy0 + vy1) // 2, text="Goggles 7.9 V", fill=FG, font=self.theme.small)
            return

        acc = self.osd.accent_color
        fg = self.osd.fg_color
        bg = self.osd.bg_color

        # HUD Frame
        hf = self.osd.hud_frame
        if hf in (1, 4):
            tx0, ty0 = self._to_canvas(190, 28)
            tx1, _ = self._to_canvas(450, 28)
            c.create_line(tx0, ty0, tx1, ty0, fill=acc, width=2)
            for ux in range(200, 441, 20):
                px_x, py_top = self._to_canvas(ux, 21 if ux % 40 == 0 else 24)
                c.create_line(px_x, py_top, px_x, ty0, fill=fg, width=1)
        if hf in (2, 4):
            for uy in (110, 145, 215, 250):
                lx0, ly = self._to_canvas(168, uy)
                lx1, _ = self._to_canvas(184, uy)
                rx0, _ = self._to_canvas(456, uy)
                rx1, _ = self._to_canvas(472, uy)
                c.create_line(lx0, ly, lx1, ly, fill=acc, width=2)
                c.create_line(rx0, ly, rx1, ly, fill=acc, width=2)
        if hf == 3:
            bx0, by0 = self._to_canvas(16, 14)
            bx1, by1 = self._to_canvas(624, 346)
            arm = self.theme.px(12)
            for cx, cy, dx, dy in ((bx0, by0, arm, arm), (bx1, by0, -arm, arm), (bx0, by1, arm, -arm), (bx1, by1, -arm, -arm)):
                c.create_line(cx, cy, cx + dx, cy, fill=acc, width=2)
                c.create_line(cx, cy, cx, cy + dy, fill=acc, width=2)

        # Center Reticle
        cx, cy = w // 2, h // 2
        rt = self.osd.reticle
        if rt == 1:
            c.create_oval(cx - 3, cy - 3, cx + 3, cy + 3, fill=acc, outline="#000")
        elif rt == 2:
            c.create_line(cx - 14, cy, cx - 4, cy, fill=acc, width=2)
            c.create_line(cx + 4, cy, cx + 14, cy, fill=acc, width=2)
            c.create_line(cx, cy - 14, cx, cy - 4, fill=acc, width=2)
            c.create_line(cx, cy + 4, cx, cy + 14, fill=acc, width=2)
        elif rt == 3:
            gx0, gy0 = self._to_canvas(292, 162)
            gx1, gy1 = self._to_canvas(348, 198)
            c.create_rectangle(gx0, gy0, gx1, gy1, outline=acc, width=1, dash=(6, 4))
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=fg, outline="")
        elif rt == 4:
            c.create_line(cx - 36, cy, cx - 14, cy, fill=acc, width=2)
            c.create_line(cx + 14, cy, cx + 36, cy, fill=acc, width=2)
            c.create_line(cx - 14, cy, cx - 14, cy + 7, fill=acc, width=2)
            c.create_line(cx + 14, cy, cx + 14, cy + 7, fill=acc, width=2)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=fg, outline="")
        elif rt == 5:
            c.create_oval(cx - 11, cy - 11, cx + 11, cy + 11, outline=fg, width=1)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=acc, outline="")
        elif rt == 6:
            for uy in (44, 316):
                _, py_line = self._to_canvas(0, uy)
                c.create_line(24, py_line, 52, py_line, fill=acc, width=2)
                c.create_line(w - 52, py_line, w - 24, py_line, fill=acc, width=2)
        elif rt == 7:  # NERV Monolith Lock
            for sx, sy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
                c.create_line(cx + sx * 22, cy + sy * 12, cx + sx * 12, cy + sy * 12, fill=acc, width=3)
                c.create_line(cx + sx * 22, cy + sy * 12, cx + sx * 22, cy + sy * 5, fill=fg, width=1)
            c.create_line(cx - 10, cy, cx - 4, cy, fill=fg, width=1)
            c.create_line(cx + 4, cy, cx + 10, cy, fill=fg, width=1)
            c.create_rectangle(cx - 2, cy - 1, cx + 2, cy + 1, fill=acc, outline="")
        elif rt == 8:  # Cyber Diamond
            c.create_polygon(cx, cy - 10, cx + 10, cy, cx, cy + 10, cx - 10, cy, outline=acc, fill="", width=2)
            c.create_line(cx - 18, cy, cx - 12, cy, fill=fg, width=1)
            c.create_line(cx + 12, cy, cx + 18, cy, fill=fg, width=1)
            c.create_oval(cx - 1, cy - 1, cx + 1, cy + 1, fill=fg, outline="")
        elif rt == 9:  # X-Wing Tactical
            for sx, sy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
                c.create_line(cx + sx * 4, cy + sy * 4, cx + sx * 12, cy + sy * 12, fill=acc, width=2)
            c.create_oval(cx - 1, cy - 1, cx + 1, cy + 1, fill=fg, outline="")
        elif rt == 10:  # Hex-Lock
            c.create_polygon(
                cx - 14, cy - 6, cx - 7, cy - 13, cx + 7, cy - 13, cx + 14, cy - 6,
                cx + 14, cy + 6, cx + 7, cy + 13, cx - 7, cy + 13, cx - 14, cy + 6,
                outline=acc, fill="", width=2,
            )
            c.create_oval(cx - 1, cy - 1, cx + 1, cy + 1, fill=fg, outline="")
        elif rt == 11:  # Sniper Chevron
            c.create_line(cx - 9, cy + 9, cx, cy, cx + 9, cy + 9, fill=acc, width=2)
            c.create_oval(cx - 1, cy + 8, cx + 1, cy + 10, fill=fg, outline="")
            c.create_oval(cx - 1, cy + 14, cx + 1, cy + 16, fill=fg, outline="")
        elif rt == 12:  # Orbital Glitch Cross
            c.create_line(cx - 16, cy - 2, cx - 6, cy - 2, fill=acc, width=2)
            c.create_line(cx + 6, cy + 2, cx + 16, cy + 2, fill=acc, width=2)
            c.create_line(cx - 1, cy - 14, cx - 1, cy - 6, fill=fg, width=2)
            c.create_line(cx + 1, cy + 6, cx + 1, cy + 14, fill=fg, width=2)
            c.create_oval(cx - 1, cy - 1, cx + 1, cy + 1, fill=acc, outline="")
        elif rt == 13:  # NERV Delta
            c.create_polygon(cx - 12, cy - 8, cx + 12, cy - 8, cx, cy + 10, outline=acc, fill="", width=2)
            c.create_oval(cx - 1, cy - 2, cx + 1, cy, fill=fg, outline="")
        elif rt == 14:  # Stealth Wing W
            c.create_line(cx - 24, cy, cx - 14, cy, cx - 7, cy + 7, cx, cy, cx + 7, cy + 7, cx + 14, cy, cx + 24, cy, fill=acc, width=2)
        elif rt == 15:  # Double Concentric
            c.create_oval(cx - 12, cy - 12, cx + 12, cy + 12, outline=acc, width=2, dash=(6, 4))
            c.create_oval(cx - 6, cy - 6, cx + 6, cy + 6, outline=fg, width=1)
        elif rt == 16:  # Cyber Target Scope
            c.create_line(cx - 20, cy, cx - 4, cy, fill=fg, width=1)
            c.create_line(cx + 4, cy, cx + 20, cy, fill=fg, width=1)
            c.create_line(cx, cy - 16, cx, cy - 4, fill=fg, width=1)
            c.create_line(cx, cy + 4, cx, cy + 16, fill=fg, width=1)
            for t in (8, 15):
                c.create_line(cx - t, cy - 3, cx - t, cy + 3, fill=acc, width=1)
                c.create_line(cx + t, cy - 3, cx + t, cy + 3, fill=acc, width=1)
        elif rt == 17:  # Alien Eye
            c.create_oval(cx - 12, cy - 7, cx + 12, cy + 7, outline=acc, width=2)
            c.create_line(cx, cy - 5, cx, cy + 5, fill=fg, width=2)
        elif rt == 18:  # Twin Vertical Bars
            c.create_line(cx - 12, cy - 10, cx - 12, cy + 10, fill=acc, width=2)
            c.create_line(cx + 12, cy - 10, cx + 12, cy + 10, fill=acc, width=2)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=acc, outline="")
        elif rt == 19:  # Tri-Star Y
            c.create_line(cx, cy - 14, cx, cy - 4, fill=acc, width=2)
            c.create_line(cx - 4, cy + 3, cx - 12, cy + 9, fill=acc, width=2)
            c.create_line(cx + 4, cy + 3, cx + 12, cy + 9, fill=acc, width=2)
            c.create_oval(cx - 1, cy - 1, cx + 1, cy + 1, fill=fg, outline="")
        elif rt == 20:  # Predator Tri-Laser
            for dx, dy in ((0, -8), (-8, 5), (8, 5)):
                c.create_oval(cx + dx - 2, cy + dy - 2, cx + dx + 2, cy + dy + 2, fill=acc, outline="")
        elif rt == 21:  # Quantum Corner Shards
            for sx, sy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
                c.create_polygon(cx + sx * 14, cy + sy * 10, cx + sx * 6, cy + sy * 10, cx + sx * 14, cy + sy * 4, fill=acc, outline="")
        elif rt == 22:  # Horizon Artificial Bar
            c.create_line(cx - 32, cy, cx - 8, cy, fill=acc, width=2)
            c.create_line(cx + 8, cy, cx + 32, cy, fill=acc, width=2)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=fg, outline="")
        elif rt == 23:  # Cyber Octagon
            c.create_polygon(
                cx - 6, cy - 13, cx + 6, cy - 13, cx + 13, cy - 6, cx + 13, cy + 6,
                cx + 6, cy + 13, cx - 6, cy + 13, cx - 13, cy + 6, cx - 13, cy - 6,
                outline=acc, fill="", width=2,
            )
            c.create_oval(cx - 1, cy - 1, cx + 1, cy + 1, fill=acc, outline="")
        elif rt == 24:  # Pulse Wave
            c.create_line(cx - 22, cy, cx - 10, cy, cx - 5, cy - 4, cx - 2, cy + 4, cx + 1, cy - 8, cx + 5, cy + 4, cx + 9, cy, cx + 22, cy, fill=acc, width=2)
        elif rt == 25:  # Starburst Micro
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                c.create_line(cx + dx * 5, cy + dy * 5, cx + dx * 12, cy + dy * 12, fill=acc, width=2)
            for dx, dy in ((1, 1), (-1, 1), (1, -1), (-1, -1)):
                c.create_line(cx + dx * 4, cy + dy * 4, cx + dx * 9, cy + dy * 9, fill=fg, width=1)
        elif rt == 26:  # Glitch Matrix
            c.create_rectangle(cx - 18, cy - 8, cx - 11, cy - 5, fill=acc, outline="")
            c.create_rectangle(cx - 15, cy + 5, cx - 9, cy + 8, fill=fg, outline="")
            c.create_rectangle(cx + 11, cy - 8, cx + 18, cy - 5, fill=acc, outline="")
            c.create_rectangle(cx + 9, cy + 5, cx + 15, cy + 8, fill=fg, outline="")
        elif rt == 27:  # Zero-Void Ring
            c.create_oval(cx - 5, cy - 5, cx + 5, cy + 5, outline=acc, width=2)
        elif rt == 28:  # Needle Cross
            c.create_line(cx - 18, cy, cx - 5, cy, fill=fg, width=1)
            c.create_line(cx + 5, cy, cx + 18, cy, fill=fg, width=1)
            c.create_line(cx, cy - 15, cx, cy - 5, fill=fg, width=1)
            c.create_line(cx, cy + 5, cx, cy + 15, fill=fg, width=1)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=acc, outline="")
        elif rt == 29:  # Horizon Dash
            c.create_line(cx - 24, cy, cx - 6, cy, fill=fg, width=2)
            c.create_line(cx + 6, cy, cx + 24, cy, fill=fg, width=2)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=acc, outline="")
        elif rt == 30:  # Lightning Zacken
            c.create_line(cx - 24, cy, cx - 16, cy, cx - 12, cy + 4, cx - 9, cy - 4, cx - 5, cy, fill=fg, width=1)
            c.create_line(cx + 5, cy, cx + 9, cy - 4, cx + 12, cy + 4, cx + 16, cy, cx + 24, cy, fill=fg, width=1)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=acc, outline="")
        elif rt == 31:  # Spike Cross
            c.create_line(cx - 20, cy, cx - 5, cy, fill=fg, width=1)
            c.create_line(cx + 5, cy, cx + 20, cy, fill=fg, width=1)
            c.create_line(cx, cy - 13, cx, cy - 5, fill=fg, width=1)
            c.create_line(cx, cy + 5, cx, cy + 13, fill=fg, width=1)
            c.create_line(cx - 20, cy - 4, cx - 15, cy, cx - 20, cy + 4, fill=acc, width=1)
            c.create_line(cx + 20, cy - 4, cx + 15, cy, cx + 20, cy + 4, fill=acc, width=1)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=acc, outline="")
        elif rt == 32:  # T-Blade Horizon + 2 upper-outer vertical bars
            c.create_line(cx - 22, cy, cx - 5, cy, fill=fg, width=1)
            c.create_line(cx + 5, cy, cx + 22, cy, fill=fg, width=1)
            c.create_line(cx, cy + 5, cx, cy + 13, fill=fg, width=1)
            c.create_line(cx - 22, cy, cx - 22, cy + 4, fill=acc, width=1)
            c.create_line(cx + 22, cy, cx + 22, cy + 4, fill=acc, width=1)
            c.create_line(cx - 46, cy - 34, cx - 46, cy - 6, fill=fg, width=1)
            c.create_line(cx + 46, cy - 34, cx + 46, cy - 6, fill=fg, width=1)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=acc, outline="")
        elif rt == 33:  # Razor Fang
            c.create_line(cx - 16, cy - 4, cx - 6, cy, cx - 16, cy + 4, fill=fg, width=1)
            c.create_line(cx + 16, cy - 4, cx + 6, cy, cx + 16, cy + 4, fill=fg, width=1)
            c.create_line(cx - 24, cy, cx - 12, cy, fill=acc, width=1)
            c.create_line(cx + 12, cy, cx + 24, cy, fill=acc, width=1)
            c.create_oval(cx - 2, cy - 2, cx + 2, cy + 2, fill=acc, outline="")

        # Draw each active OSD Element
        f_sizes = {UI_SMALL: 9, UI_TEXT: 11, UI_LARGE: 14}
        for key in ELEMENT_KEYS:
            el = self.osd.elements.get(key)
            if not el or not el.on:
                continue
            lbl, sample = SAMPLE_TEXTS[key]
            if key == "callsign":
                sample = self.osd.callsign or "PILOT"
            elif key == "craft":
                sample = self.osd.craft or "N3 FPV"
            elif key == "batt":
                sample = (
                    "7.9V 3.95V/C" if self.osd.batt_view == 1
                    else "3.95V/C 82%" if self.osd.batt_view == 2
                    else "7.9V 3.95/C 82%" if self.osd.batt_view == 3
                    else "7.9V 82%"
                )
            text_str = f"{lbl} {sample}".strip() if lbl else sample
            val_col = (
                self.osd.warn_color if key == "rec"
                else ("#4CC38A" if key == "stream" else (
                    (self.osd.batt_color or fg) if key == "batt"
                    else (acc if key in ("craft", "ant", "bars") else fg)
                ))
            )
            fnt = (self._preview_family, f_sizes.get(el.size, 11), "bold")
            px_x, px_y = self._to_canvas(el.x, el.y)

            tid = c.create_text(px_x + 6, px_y + 3, text=text_str, font=fnt, fill=val_col, anchor="nw")
            bbox = c.bbox(tid) or (px_x, px_y, px_x + 48, px_y + 18)
            c.delete(tid)
            bw = (bbox[2] - bbox[0]) + 12
            bh = (bbox[3] - bbox[1]) + 6
            if px_x + bw > w - 4:
                px_x = w - 4 - bw
            if px_y + bh > h - 4:
                px_y = h - 4 - bh

            if self.osd.box_mode == OSD_BOX_PILL:
                c.create_rectangle(px_x, px_y, px_x + bw, px_y + bh, fill=bg, outline="#2A3542", width=1)
            elif self.osd.box_mode == OSD_BOX_SOLID:
                c.create_rectangle(px_x, px_y, px_x + bw, px_y + bh, fill=bg, outline=acc, width=1)
            elif self.osd.box_mode == OSD_BOX_BRACKET:
                c.create_rectangle(px_x, px_y, px_x + bw, px_y + bh, fill=bg, outline=acc, dash=(4, 2))
            else:
                # Dark text outline shadow
                c.create_text(px_x + 7, px_y + 4, text=text_str, font=fnt, fill="#080B0F", anchor="nw")

            c.create_text(px_x + 6, px_y + 3, text=text_str, font=fnt, fill=val_col, anchor="nw")
            if key == self._selected_el:
                c.create_rectangle(px_x - 2, px_y - 2, px_x + bw + 2, px_y + bh + 2, outline=BLUE, width=1, dash=(3, 2))
            self._el_boxes[key] = (px_x, px_y, px_x + bw, px_y + bh)

    def show(self, m: Model, cfg: StreamConfig) -> None:
        if not self._present(m, None):
            return
        connected = m.goggles is not None
        can_sync = connected and flow.allowed(m, "sync_osd")
        self.sync_btn.update_button(
            text="Auf Goggles speichern" if connected else "Lokal gespeichert (Goggles verbinden)",
            enabled=can_sync,
            kind="main" if can_sync else "ghost",
        )
        stack(
            [
                (self.preview_card, True),
                (self.style_card, True),
                (self.field_card, True),
                (self.integra_card, True),
            ],
            self.theme.px(GAP),
        )
