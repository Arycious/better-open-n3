/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_ext_bridge.h — Modular Mini-Patch Extension Bridge for `n3_analog_disp.c`
 * (Custom OSD, 10 Presets, Custom Font, Plug & Play Field Stream, Analog Latency/Quality Boost).
 *
 * Keeping all extension state & helpers in this standalone header keeps upstream
 * `n3_analog_disp.c` changes down to ~10 single-line hook calls so future upstream
 * OpenN3Display releases merge cleanly via `tools/sync_upstream.ps1`.
 *
 * License: GPL-3.0-or-later, see LICENSE; linking permission in THIRD_PARTY_NOTICES.md 1.1.
 */
#ifndef N3_EXT_BRIDGE_H
#define N3_EXT_BRIDGE_H

#include "n3_field_stream.h"
#include "n3_analog_boost.h"

static void save_analog_conf(const input_ctl_t *ic);

static struct {
    pthread_mutex_t lock;
    const char *shm_path;
    const char *cmd_path;
    uint64_t flight_start_us;
    int osd_mode;
    int field_stream;
    int field_port;
    int field_fps;
    int field_osd;
    int analog_boost;
    int low_lat_vop;
    n3_osd_config osd_snap;
    n3_osd_config bg_osd;
    int bg_have_osd;
    int bg_clients;
    int bg_usb;
    int bg_kbps;
    int bg_sd_free_p1;
    uint32_t bg_gen;
    uint32_t seen_gen;
    int seen_boost;
    int phone_clients;
    int phone_usb;
    int stream_kbps;
    int sd_free_p1;
    int prev_clients;
    int prev_usb;
    int toast_primed;
    n3_dp_cfg auto_vop;
    _Atomic int save_osd_mode_req;
    _Atomic int save_field_stream_req;
    _Atomic int save_boost_req;
    _Atomic int want_fs;
    _Atomic int want_port;
    _Atomic int want_fps;
    _Atomic int want_osd;
} g_n3_ext = {
    .lock = PTHREAD_MUTEX_INITIALIZER,
    .osd_mode = OSD_MODE_STOCK,
    .field_stream = 1,
    .field_port = FIELD_STREAM_DEFAULT_PORT,
    .field_fps = 30,
    .field_osd = 1,
    .analog_boost = ANALOG_BOOST_BALANCED,
    .low_lat_vop = 1,
    .seen_boost = -1,
    .save_osd_mode_req = -1,
    .save_field_stream_req = -1,
    .save_boost_req = -1,
    .want_fs = 1,
    .want_port = FIELD_STREAM_DEFAULT_PORT,
    .want_fps = 30,
    .want_osd = 1,
};

static n3_custom_font_store g_n3_ext_fonts[2];
static int g_n3_ext_font_slot = 0;

/* Double-fork + setsid detached launcher for `--field-stream` (zero posix_spawn, zero zombies). */
static void n3_ext_launch_field_srv(int port, int fps, int osd_on)
{
    char port_s[16], fps_s[16], osd_s[8];
    snprintf(port_s, sizeof port_s, "%d", port);
    snprintf(fps_s, sizeof fps_s, "%d", fps);
    snprintf(osd_s, sizeof osd_s, "%d", osd_on);
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        (void)setsid();
        pid_t gpid = fork();
        if (gpid == 0) {
            int null_fd = open("/dev/null", O_RDWR);
            if (null_fd >= 0) {
                (void)dup2(null_fd, STDIN_FILENO);
                (void)dup2(null_fd, STDOUT_FILENO);
                (void)dup2(null_fd, STDERR_FILENO);
                if (null_fd > 2) close(null_fd);
            }
            char *args[] = {
                "n3_field_srv", "--field-stream",
                "--shm", (char *)(g_n3_ext.shm_path ? g_n3_ext.shm_path : DEFAULT_SHM_PATH),
                "--cmd", (char *)(g_n3_ext.cmd_path ? g_n3_ext.cmd_path : DEFAULT_CMD_PATH),
                "--port", port_s, "--fps", fps_s, "--osd", osd_s, NULL
            };
            execv("/proc/self/exe", args);
        }
        _exit(0);
    }
    (void)waitpid(pid, NULL, 0);
}

static void n3_ext_apply_boost_to_ic(input_ctl_t *ic, int profile, int send_now)
{
    if (profile < 0 || profile >= ANALOG_BOOST_COUNT) profile = ANALOG_BOOST_BALANCED;
    g_n3_ext.analog_boost = profile;
    n3_boost_recipe rec = n3_boost_get_recipe(profile);
    g_n3_ext.low_lat_vop = rec.low_lat_vop;
    if (!send_now) return;

    ic->sharpness = rec.sharpness;
    ic->contrast = rec.contrast;
    ic->chroma_smooth = rec.chroma_smooth;
    ic->weak_adapt = rec.weak_adapt;
    ic->auto_level = rec.auto_level;
    ic->despike = rec.despike;
    ic->mono_comb = rec.mono_comb;

    /* CRT Race engages Zero-Flip CRT Mode + fast single-antenna Auto lock (< 0.5 ms arrival jitter);
     * Race Low-Lat engages Ultra Beam-Racing Mode. */
    const char *ant_override = "";
    if (profile == ANALOG_BOOST_CRT_RACE) {
        ic->menu.low_latency = LOW_LATENCY_CRT;
        ic->ant_mode = ANT_AUTO;
        ant_override = "set-antenna auto\n";
    } else if (profile == ANALOG_BOOST_RACE_LOWLAT) {
        ic->menu.low_latency = LOW_LATENCY_ULTRA;
    } else if (ic->menu.low_latency == LOW_LATENCY_ULTRA || ic->menu.low_latency == LOW_LATENCY_CRT) {
        ic->menu.low_latency = LOW_LATENCY_OFF;
    }

    char cmd[288];
    snprintf(cmd, sizeof cmd,
             "%sset-low-latency %d\nset-sharpness %d\nset-contrast %d\nset-chroma-smooth %d\n"
             "set-weak-adapt %d\nset-auto-level %d\nset-despike %d\nset-mono-comb %d\n",
             ant_override,
             ic->menu.low_latency == LOW_LATENCY_CRT ? 3 : !!ic->menu.low_latency,
             ic->sharpness, ic->contrast, ic->chroma_smooth,
             ic->weak_adapt, ic->auto_level, ic->despike, ic->mono_comb);
    send_analog_cmd(ic->cmd_path, cmd);
}

static void n3_ext_init(const char *shm_path, const char *cmd_path, int show_osd)
{
    g_n3_ext.shm_path = shm_path;
    g_n3_ext.cmd_path = cmd_path;
    g_n3_ext.flight_start_us = now_us();
    g_n3_ext.osd_mode = show_osd ? OSD_MODE_STOCK : OSD_MODE_OFF;
    n3_osd_init_default(&g_n3_ext.osd_snap);
    n3_osd_init_default(&g_n3_ext.bg_osd);
}

static void n3_ext_load_startup_conf(input_ctl_t *ic)
{
    if (n3_osd_load_conf_file(&g_n3_ext.osd_snap, OSD_CONF_PATH)) {
        g_n3_ext.bg_osd = g_n3_ext.osd_snap;
        g_n3_ext.bg_have_osd = 1;
        g_n3_ext.osd_mode = ic->show_osd ? g_n3_ext.osd_snap.mode : OSD_MODE_OFF;
        ic->show_osd = (g_n3_ext.osd_mode != OSD_MODE_OFF);
        g_n3_ext.field_stream = g_n3_ext.osd_snap.field_stream;
        g_n3_ext.field_port = g_n3_ext.osd_snap.field_port;
        g_n3_ext.field_fps = g_n3_ext.osd_snap.field_fps;
        g_n3_ext.field_osd = g_n3_ext.osd_snap.field_osd;
        g_n3_ext.analog_boost = g_n3_ext.osd_snap.analog_boost;
        g_n3_ext.seen_boost = g_n3_ext.analog_boost;
        if (g_n3_ext.analog_boost != ANALOG_BOOST_BALANCED)
            n3_ext_apply_boost_to_ic(ic, g_n3_ext.analog_boost, 1);
    } else {
        g_n3_ext.osd_mode = ic->show_osd ? OSD_MODE_STOCK : OSD_MODE_OFF;
    }
    if (n3_custom_font_load_file(&g_n3_ext_fonts[0], OSD_CUSTOM_FONT_PATH)) {
        ui_active_custom_font = &g_n3_ext_fonts[0].pack;
        g_n3_ext_font_slot = 0;
    }
    atomic_store(&g_n3_ext.want_port, g_n3_ext.field_port);
    atomic_store(&g_n3_ext.want_fps, g_n3_ext.field_fps);
    atomic_store(&g_n3_ext.want_osd, g_n3_ext.field_osd);
    atomic_store(&g_n3_ext.want_fs, g_n3_ext.field_stream);
}

/* Called once per 250 ms tick on `ui_reader_main` (background CFS thread). */
static void n3_ext_bg_poll(void)
{
    static struct stat last_osd = {0}, last_font = {0};
    static uint64_t last_spawn_us = 0, last_sd_us = 0;
    static int inited = 0, cached_sd_p1 = 0;
    struct stat st;

    int save_mode = atomic_exchange(&g_n3_ext.save_osd_mode_req, -1);
    if (save_mode >= 0) {
        (void)mkdir("/data/dji/analog", 0755);
        (void)n3_osd_save_mode_file(OSD_CONF_PATH, save_mode);
        if (stat(OSD_CONF_PATH, &st) == 0) last_osd = st;
        g_n3_ext.bg_osd.mode = save_mode;
    }
    int save_fs = atomic_exchange(&g_n3_ext.save_field_stream_req, -1);
    if (save_fs >= 0) {
        (void)mkdir("/data/dji/analog", 0755);
        (void)conf_set_int(OSD_CONF_PATH, "field_stream", save_fs != 0);
        if (stat(OSD_CONF_PATH, &st) == 0) last_osd = st;
        g_n3_ext.bg_osd.field_stream = save_fs != 0;
    }
    int save_bp = atomic_exchange(&g_n3_ext.save_boost_req, -1);
    if (save_bp >= 0) {
        (void)mkdir("/data/dji/analog", 0755);
        (void)conf_set_int(OSD_CONF_PATH, "analog_boost", save_bp);
        if (stat(OSD_CONF_PATH, &st) == 0) last_osd = st;
        g_n3_ext.bg_osd.analog_boost = save_bp;
    }

    int changed = 0;
    if (stat(OSD_CONF_PATH, &st) == 0) {
        if (!inited || st.st_mtime != last_osd.st_mtime || st.st_size != last_osd.st_size || st.st_ino != last_osd.st_ino) {
            last_osd = st;
            n3_osd_config tmp;
            if (n3_osd_load_conf_file(&tmp, OSD_CONF_PATH)) {
                pthread_mutex_lock(&g_n3_ext.lock);
                g_n3_ext.bg_osd = tmp;
                g_n3_ext.bg_have_osd = 1;
                g_n3_ext.bg_gen++;
                pthread_mutex_unlock(&g_n3_ext.lock);
                atomic_store(&g_n3_ext.want_fs, tmp.field_stream);
                atomic_store(&g_n3_ext.want_port, tmp.field_port);
                atomic_store(&g_n3_ext.want_fps, tmp.field_fps);
                atomic_store(&g_n3_ext.want_osd, tmp.field_osd);
                changed = 1;
            }
        }
    }
    (void)changed;

    if (stat(OSD_CUSTOM_FONT_PATH, &st) == 0) {
        if (!inited || st.st_mtime != last_font.st_mtime || st.st_size != last_font.st_size || st.st_ino != last_font.st_ino) {
            last_font = st;
            int next_slot = 1 - g_n3_ext_font_slot;
            if (n3_custom_font_load_file(&g_n3_ext_fonts[next_slot], OSD_CUSTOM_FONT_PATH)) {
                ui_active_custom_font = &g_n3_ext_fonts[next_slot].pack;
                g_n3_ext_font_slot = next_slot;
            }
        }
    } else if (ui_active_custom_font != NULL) {
        ui_active_custom_font = NULL;
    }
    inited = 1;

    int want_fs = atomic_load(&g_n3_ext.want_fs);
    int srv_alive = 0, clients = 0, usb_on = 0, kbps = 0;
    if (stat(FIELD_STREAM_INFO_FILE, &st) == 0 && (time(NULL) - st.st_mtime) <= 4) {
        char fbuf[320];
        long aval = 0, cval = 0, uval = 0, kval = 0;
        if (conf_read(FIELD_STREAM_INFO_FILE, fbuf) > 0) {
            if (status_int(fbuf, "active=", &aval) && aval > 0) srv_alive = 1;
            if (status_int(fbuf, "clients=", &cval) && cval >= 0) clients = (int)cval;
            if (status_int(fbuf, "usb=", &uval) && uval > 0) usb_on = 1;
            if (status_int(fbuf, "kbps=", &kval) && kval > 0) kbps = (int)kval;
        }
    }
    uint64_t tnow_sd = now_us();
    if (!inited || (tnow_sd - last_sd_us) >= 5000000ULL) {
        last_sd_us = tnow_sd;
        cached_sd_p1 = n3_fs_sd_free_min_p1();
    }
    if (want_fs && !srv_alive && access(PATH_DISP_STOP, F_OK) != 0) {
        uint64_t tnow = now_us();
        if (tnow - last_spawn_us >= 2500000ULL) {
            last_spawn_us = tnow;
            n3_ext_launch_field_srv(atomic_load(&g_n3_ext.want_port),
                                    atomic_load(&g_n3_ext.want_fps),
                                    atomic_load(&g_n3_ext.want_osd));
        }
    } else if (!want_fs) {
        clients = 0;
        kbps = 0;
    }

    pthread_mutex_lock(&g_n3_ext.lock);
    g_n3_ext.bg_clients = clients;
    g_n3_ext.bg_usb = usb_on;
    g_n3_ext.bg_kbps = kbps;
    g_n3_ext.bg_sd_free_p1 = cached_sd_p1;
    pthread_mutex_unlock(&g_n3_ext.lock);
}

static int n3_ext_handle_setting(input_ctl_t *ic, menu_setting_t set, int delta)
{
    if (set == SET_STATUS_LINE) {
        g_n3_ext.osd_mode = (g_n3_ext.osd_mode + OSD_MODE_COUNT + delta) % OSD_MODE_COUNT;
        ic->show_osd = (g_n3_ext.osd_mode != OSD_MODE_OFF);
        g_n3_ext.osd_snap.mode = g_n3_ext.osd_mode;
        atomic_store(&g_n3_ext.save_osd_mode_req, g_n3_ext.osd_mode);
        return 1;
    }
    if (set == SET_PHONE_STREAM) {
        g_n3_ext.field_stream = !g_n3_ext.field_stream;
        g_n3_ext.osd_snap.field_stream = g_n3_ext.field_stream;
        atomic_store(&g_n3_ext.want_fs, g_n3_ext.field_stream);
        atomic_store(&g_n3_ext.save_field_stream_req, g_n3_ext.field_stream);
        return 1;
    }
    if (set == SET_ANALOG_BOOST) {
        int bp = (g_n3_ext.analog_boost + ANALOG_BOOST_COUNT + delta) % ANALOG_BOOST_COUNT;
        n3_ext_apply_boost_to_ic(ic, bp, 1);
        g_n3_ext.osd_snap.analog_boost = bp;
        g_n3_ext.seen_boost = bp;
        atomic_store(&g_n3_ext.save_boost_req, bp);
        return 1;
    }
    return 0;
}

static void n3_ext_augment_view(input_ctl_t *ic, ui_view *v, uint64_t now)
{
    static char ph_lbl[24];
    int new_boost = -1;

    if (pthread_mutex_trylock(&g_n3_ext.lock) == 0) {
        g_n3_ext.phone_clients = g_n3_ext.bg_clients;
        g_n3_ext.phone_usb = g_n3_ext.bg_usb;
        g_n3_ext.stream_kbps = g_n3_ext.bg_kbps;
        g_n3_ext.sd_free_p1 = g_n3_ext.bg_sd_free_p1;
        if (g_n3_ext.bg_have_osd && g_n3_ext.bg_gen != g_n3_ext.seen_gen) {
            g_n3_ext.osd_snap = g_n3_ext.bg_osd;
            g_n3_ext.seen_gen = g_n3_ext.bg_gen;
            g_n3_ext.osd_mode = g_n3_ext.osd_snap.mode;
            ic->show_osd = (g_n3_ext.osd_mode != OSD_MODE_OFF);
            g_n3_ext.field_stream = g_n3_ext.osd_snap.field_stream;
            g_n3_ext.field_port = g_n3_ext.osd_snap.field_port;
            if (g_n3_ext.osd_snap.analog_boost != g_n3_ext.seen_boost) {
                g_n3_ext.seen_boost = g_n3_ext.osd_snap.analog_boost;
                new_boost = g_n3_ext.seen_boost;
            }
        }
        pthread_mutex_unlock(&g_n3_ext.lock);
    }

    if (new_boost >= 0) {
        n3_ext_apply_boost_to_ic(ic, new_boost, 1);
        save_analog_conf(ic);
    }

    if (!g_n3_ext.toast_primed) {
        g_n3_ext.prev_usb = g_n3_ext.phone_usb;
        g_n3_ext.prev_clients = g_n3_ext.phone_clients;
        g_n3_ext.toast_primed = 1;
    } else {
        if (g_n3_ext.field_stream && g_n3_ext.phone_clients > 0 && g_n3_ext.prev_clients == 0)
            dvr_notify("PHONE STREAM LIVE", 0, "Streaming screen to phone");
        else if (g_n3_ext.field_stream && g_n3_ext.phone_usb && !g_n3_ext.prev_usb)
            dvr_notify("PHONE USB PLUGGED", 0, "Phone connected: n3.local:8080");
        g_n3_ext.prev_usb = g_n3_ext.phone_usb;
        g_n3_ext.prev_clients = g_n3_ext.phone_clients;
    }

    const int eff_mode = ic->menu.low_latency ? OSD_MODE_OFF
                       : (ic->show_osd ? (g_n3_ext.osd_mode ? g_n3_ext.osd_mode : OSD_MODE_STOCK) : OSD_MODE_OFF);
    if (!g_n3_ext.field_stream) snprintf(ph_lbl, sizeof ph_lbl, "Off");
    else if (g_n3_ext.phone_clients > 0) snprintf(ph_lbl, sizeof ph_lbl, "Live (%d)", g_n3_ext.phone_clients);
    else snprintf(ph_lbl, sizeof ph_lbl, "On :%d", g_n3_ext.field_port);

    v->osd_mode = eff_mode;
    v->flight_s = now >= g_n3_ext.flight_start_us ? (int)((now - g_n3_ext.flight_start_us) / 1000000ULL) : 0;
    v->phone_stream_on = g_n3_ext.field_stream;
    v->phone_clients = g_n3_ext.phone_clients;
    v->stream_kbps = g_n3_ext.stream_kbps;
    v->sd_free_min_p1 = g_n3_ext.sd_free_p1;
    v->osd_cfg = &g_n3_ext.osd_snap;
    v->value[SET_STATUS_LINE] = ic->menu.low_latency ? "Off" : k_osd_mode_names[eff_mode];
    v->value[SET_PHONE_STREAM] = ph_lbl;
    v->value[SET_ANALOG_BOOST] = k_analog_boost_names[g_n3_ext.analog_boost % ANALOG_BOOST_COUNT];
}

static inline int n3_ext_prestage_limit(int default_prestage, int disp_h)
{
    return n3_boost_prestage_cap(g_n3_ext.low_lat_vop, default_prestage, disp_h);
}

static inline void n3_ext_update_vop_policy(n3_dp_cfg *active_dl, n3_dp_cfg manual_dl,
                                            uint32_t n_rec, uint64_t rec_min_us)
{
    g_n3_ext.auto_vop = n3_boost_auto_vop_decide(manual_dl, g_n3_ext.auto_vop,
                                                 g_n3_ext.low_lat_vop, n_rec, rec_min_us);
    *active_dl = g_n3_ext.auto_vop;
}

#endif /* N3_EXT_BRIDGE_H */
