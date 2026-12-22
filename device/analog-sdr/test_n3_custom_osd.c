/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Native C unit & loopback integration tests for Custom OSD, 10 Presets,
 * N3FN custom font loader, clean-room JPEG encoder, and Field Stream HTTP/MJPEG server. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <fcntl.h>
#define O_NOFOLLOW 0
#define O_CLOEXEC _O_BINARY
static int test_win_rename(const char *from, const char *to) { remove(to); return (rename)(from, to); }
#define rename(a, b) test_win_rename(a, b)
#endif

static inline uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

/* Minimal SHM3 structs matching n3_analog_disp.c for standalone host testing */
typedef struct {
    volatile uint32_t gen;
    uint32_t w, h, stride;
    uint32_t frame_h;
    uint32_t fmt;
    volatile uint32_t rows_ready;
    uint32_t reserved0;
    uint64_t ts_us;
    uint32_t reserved[6];
} sdr_shm3_slot_t;

typedef struct {
    uint32_t magic, version, hdr_size, nslots;
    uint32_t max_w, max_h, ovl_w, ovl_h;
    volatile uint32_t pub_seq;
    volatile uint32_t commit_seq;
    volatile uint32_t active_slot;
    volatile uint32_t build_slot;
    uint32_t mode;
    uint32_t freq_mhz;
    int32_t  signal_db;
    uint32_t ant_sel;
    uint32_t hsync_score;
    uint32_t flags;
    uint32_t hud_meta;
    uint32_t present_mode;
    uint32_t scaler_mode;
    volatile uint32_t ovl_gen;
    uint64_t frame_ts_us;
    uint32_t reserved[8];
    sdr_shm3_slot_t slot[3];
    uint32_t reserved2[48];
    uint32_t ovl[640 * 16];
    uint32_t pixels[3][640 * 576];
} sdr_shm3_t;

#ifndef _WIN32
#include "n3_shm.h"
#endif
#include "n3_mjdec.h"
#include "n3_field_stream.h"
#include "n3_analog_boost.h"

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failures++; printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

typedef struct {
    uint8_t y[1080][1920];
    uint8_t uv[540][1920];
} test_frame_1080;

static test_frame_1080 g_fb;
static sdr_shm3_t g_fake_shm;

static void verify_1080_bounds_and_pixels(const ui_list *l)
{
    const uint8_t bg = 92;
    memset(&g_fb, bg, sizeof g_fb);
    for (int y = 0; y < 1080; y++) {
        ui_compose(g_fb.y[y], y, 0, l);
        if ((y & 1) == 0) ui_compose(g_fb.uv[y / 2], y, 1, l);
    }

    CHECK(l->areas <= UI_AREAS && l->count <= UI_ITEMS);
    for (unsigned i = 0; i < l->areas; i++) {
        const overlay_rect *r = &l->area[i];
        CHECK(r->first < r->end && r->left < r->right && r->end <= 360 && r->right <= 640);
        if (i > 0) CHECK(r->first >= l->area[i - 1].end);
    }

    int outside = 0, touched = 0;
    for (int y = 0; y < 1080; y++) {
        for (int x = 0; x < 1920; x++) {
            int in = 0, in_uv = 0;
            for (unsigned a = 0; a < l->areas; a++) {
                const overlay_rect *r = &l->area[a];
                int cols = x >= 3 * (int)r->left && x < 3 * (int)r->right;
                in |= cols && y >= 3 * (int)r->first && y < 3 * (int)r->end;
                in_uv |= (x | 1) >= 3 * (int)r->left && (x & ~1) < 3 * (int)r->right &&
                         (y | 1) >= 3 * (int)r->first && (y & ~1) < 3 * (int)r->end;
            }
            if (g_fb.y[y][x] != bg) {
                touched++;
                if (!in) outside++;
            }
            if (g_fb.uv[y / 2][x] != bg && !in_uv) outside++;
        }
    }
    CHECK(outside == 0);
    CHECK(touched > 100);
}

static void test_all_10_presets_and_styles(void)
{
    n3_menu m = { .page = MP_CLOSED };
    hud_view h = { .bars = 3, .warn = WARN_NONE, .card = 0 };
    ui_list list;

    for (int p = 1; p <= OSD_PRESET_COUNT; p++) {
        n3_osd_config cfg;
        n3_osd_apply_preset(&cfg, p);
        snprintf(cfg.callsign, sizeof cfg.callsign, "DOMINIK");
        snprintf(cfg.craft, sizeof cfg.craft, "APEX 5");
        ui_view v = {
            .menu = &m, .hud = &h, .channel = "R5", .mhz = 5806, .db = -48,
            .rec_s = 84, .batt_mv = 7920, .status_line = 1,
            .osd_mode = OSD_MODE_PRESET_FIRST + p - 1,
            .flight_s = 225, .phone_stream_on = 1, .phone_clients = 2,
            .osd_cfg = &cfg,
            .value = { [SET_ANTENNA] = "Dual" }
        };
        ui_draw(&list, &v);
        verify_1080_bounds_and_pixels(&list);
    }

    /* Parse osd.conf text with custom coordinates, colors, reticles & frames */
    n3_osd_config parsed;
    n3_osd_parse_conf(&parsed,
        "osd_v=1\nmode=2\npreset=5\nbox_mode=0\noutline=1\nreticle=4\nhud_frame=4\n"
        "fg_color=0x00FF88\naccent_color=0xFFAA00\ncallsign=ACE PILOT\ncraft=LONG RANGE\n"
        "callsign_on=1\ncallsign_x=260\ncallsign_y=20\ncallsign_sz=2\n"
        "batt_on=1\nbatt_x=510\nbatt_y=318\nbatt_sz=1\n");
    CHECK(parsed.mode == OSD_MODE_CUSTOM);
    CHECK(parsed.reticle == 4 && parsed.hud_frame == 4);
    CHECK(!strcmp(parsed.callsign, "ACE PILOT") && !strcmp(parsed.craft, "LONG RANGE"));
    CHECK(parsed.el[OSD_EL_CALLSIGN].x == 260 && parsed.el[OSD_EL_CALLSIGN].size == 2);

    ui_view cv = {
        .menu = &m, .hud = &h, .channel = "F4", .mhz = 5800, .db = -51,
        .rec_s = -1, .batt_mv = 6850, .status_line = 1,
        .osd_mode = OSD_MODE_CUSTOM, .flight_s = 90,
        .phone_stream_on = 1, .phone_clients = 0, .osd_cfg = &parsed,
        .value = { [SET_ANTENNA] = "Dual" }
    };
    ui_draw(&list, &cv);
    verify_1080_bounds_and_pixels(&list);
}

static void test_n3fn_font_loader(const char *optional_font_file)
{
    n3_custom_font_store st = {0};
    /* Reject malformed inputs safely */
    uint8_t bad[64] = "BAD!";
    CHECK(!n3_custom_font_parse(&st, NULL, 0));
    CHECK(!n3_custom_font_parse(&st, bad, sizeof bad));

    /* Synthesize a valid minimal N3FN binary in memory */
    const size_t total = N3FN_BASE_BYTES + 16 * 4;
    uint8_t *buf = (uint8_t *)calloc(1, total);
    CHECK(buf != NULL);
    memcpy(buf, "N3FN", 4);
    buf[4] = 1; buf[6] = UI_GLYPHS;
    buf[8] = 16; /* 16 words = 128 nibbles */
    /* up = 36, 48, 63; down = 12, 16, 21 */
    const int16_t ups[3] = { 36, 48, 63 }, dns[3] = { 12, 16, 21 };
    for (int i = 0; i < 3; i++) {
        buf[12 + i * 2] = (uint8_t)ups[i];
        buf[18 + i * 2] = (uint8_t)dns[i];
    }
    /* Give 'A' (index 33) an 8x8 solid block at nibble offset 0 */
    for (int s = 0; s < 3; s++) {
        for (int g = 0; g < UI_GLYPHS; g++) {
            uint8_t *r = buf + N3FN_HEADER_BYTES + (s * UI_GLYPHS + g) * N3FN_REC_BYTES;
            if (g == ('A' - 32)) {
                r[0] = 8; r[1] = 8; r[2] = 12; r[3] = 1; r[4] = (uint8_t)(-20);
            } else {
                r[0] = 0; r[1] = 0; r[2] = 10;
            }
        }
    }
    memset(buf + N3FN_BASE_BYTES, 0xFF, 8 * 4); /* 64 nibbles of 15 */
    CHECK(n3_custom_font_parse(&st, buf, total) == 1 && st.loaded == 1);

    /* Corrupt glyph 'A' offset beyond word_count -> must reject without leaking */
    uint8_t *ra = buf + N3FN_HEADER_BYTES + ('A' - 32) * N3FN_REC_BYTES;
    ra[8] = 200; /* 200 + 64 > 128 nibbles */
    n3_custom_font_store bad_st = {0};
    CHECK(n3_custom_font_parse(&bad_st, buf, total) == 0);
    free(buf);

    if (optional_font_file && optional_font_file[0]) {
        CHECK(n3_custom_font_load_file(&st, optional_font_file) == 1);
    }

    ui_active_custom_font = &st.pack;
    n3_menu m = { .page = MP_CLOSED };
    hud_view h = { .bars = 4, .warn = WARN_NONE, .card = 0 };
    n3_osd_config cfg;
    n3_osd_apply_preset(&cfg, 1);
    snprintf(cfg.callsign, sizeof cfg.callsign, "AAA");
    ui_view v = {
        .menu = &m, .hud = &h, .channel = "A1", .mhz = 5865, .db = -40,
        .rec_s = -1, .batt_mv = 8000, .status_line = 1,
        .osd_mode = OSD_MODE_CUSTOM, .osd_cfg = &cfg,
        .value = { [SET_ANTENNA] = "Dual" }
    };
    ui_list list;
    ui_draw(&list, &v);
    verify_1080_bounds_and_pixels(&list);
    ui_active_custom_font = NULL;
    n3_custom_font_free(&st);
}

static void test_jpeg_encoder_roundtrip(void)
{
    n3_jpeg_ctx ctx;
    n3_jpeg_init(&ctx, 82, 1);
    const int w = 640, h = 360;
    uint8_t *y = (uint8_t *)malloc(w * h);
    uint8_t *cb = (uint8_t *)malloc((w / 2) * (h / 2));
    uint8_t *cr = (uint8_t *)malloc((w / 2) * (h / 2));
    uint8_t *jpg = (uint8_t *)malloc(FIELD_STREAM_JPEG_CAP);
    uint32_t *argb = (uint32_t *)malloc(w * h * sizeof(uint32_t));
    CHECK(y && cb && cr && jpg && argb);

    /* Smooth gradient in studio YUV */
    for (int r = 0; r < h; r++) {
        for (int c = 0; c < w; c++) {
            y[r * w + c] = (uint8_t)(16 + ((c * 219) / w));
        }
    }
    for (int r = 0; r < h / 2; r++) {
        for (int c = 0; c < w / 2; c++) {
            cb[r * (w / 2) + c] = 128;
            cr[r * (w / 2) + c] = 128;
        }
    }

    size_t jlen = n3_jpeg_encode_yuv420(&ctx, y, w, cb, cr, w / 2, w, h, jpg, FIELD_STREAM_JPEG_CAP);
    CHECK(jlen > 1500 && jlen < FIELD_STREAM_JPEG_CAP);
    CHECK(jpg[0] == 0xFF && jpg[1] == 0xD8 && jpg[jlen - 2] == 0xFF && jpg[jlen - 1] == 0xD9);

    /* Decode with independent MIT n3_mjdec.h decoder! */
    int rc = mjd_decode(jpg, (mjd_u32)jlen, argb, w, h);
    CHECK(rc == 0);
    /* Left column should be near black (< 12), right column near white (> 242) */
    uint8_t left_luma = (uint8_t)((argb[180 * w + 4] >> 8) & 0xFF);
    uint8_t mid_luma  = (uint8_t)((argb[180 * w + 320] >> 8) & 0xFF);
    uint8_t right_luma = (uint8_t)((argb[180 * w + 635] >> 8) & 0xFF);
    CHECK(left_luma < 16 && mid_luma > 110 && mid_luma < 146 && right_luma > 238);

    free(y); free(cb); free(cr); free(jpg); free(argb);
}

typedef struct {
    n3_fs_options opt;
    volatile int stop;
    int rc;
} srv_thread_ctx;

static void *srv_worker(void *arg)
{
    srv_thread_ctx *sc = (srv_thread_ctx *)arg;
    sc->rc = n3_field_stream_serve(&sc->opt, &g_fake_shm, &sc->stop);
    return NULL;
}

static size_t http_req_loopback(int port, const char *req_str, uint8_t *out, size_t cap)
{
    n3_sock_t s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == N3_INVALID_SOCK) return 0;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(0x7F000001u);
    sa.sin_port = htons((uint16_t)port);
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0) {
        n3_sock_close(s);
        return 0;
    }
    (void)n3_fs_send_all(s, req_str, strlen(req_str));
    size_t tot = 0;
    while (tot + 1 < cap) {
#ifdef _WIN32
        int n = recv(s, (char *)(out + tot), (int)(cap - 1 - tot), 0);
#else
        ssize_t n = recv(s, out + tot, cap - 1 - tot, 0);
#endif
        if (n <= 0) break;
        tot += (size_t)n;
        /* For streaming MJPEG test, stop once we received >= 2 frames */
        if (strstr(req_str, "/stream.mjpeg") && tot > 4500) break;
    }
    out[tot] = 0;
    n3_sock_close(s);
    return tot;
}

static void test_field_stream_http_loopback(void)
{
#ifdef _WIN32
    WSADATA wsa;
    (void)WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    memset(&g_fake_shm, 0, sizeof g_fake_shm);
    g_fake_shm.magic = 0x53484d33u;
    g_fake_shm.commit_seq = 1;
    g_fake_shm.active_slot = 0;
    g_fake_shm.freq_mhz = 5806;
    g_fake_shm.signal_db = -47;
    g_fake_shm.hsync_score = 96;
    g_fake_shm.slot[0].w = 640;
    g_fake_shm.slot[0].h = 360;
    g_fake_shm.slot[0].stride = 640;
    g_fake_shm.slot[0].fmt = 16u; /* SHM3_FMT_YUV */
    uint8_t *raw = (uint8_t *)g_fake_shm.pixels[0];
    for (int y = 0; y < 360; y++) {
        memset(raw + y * 1280, (uint8_t)(40 + (y % 160)), 640);
        memset(raw + y * 1280 + 640, 128, 640);
    }

    remove("fs_test_osd.conf");
    remove("fs_test_analog.cmd");
    remove("fs_test.status");
    FILE *f = fopen("fs_test_osd.conf", "wb");
    fputs("osd_v=1\nmode=3\ncallsign=INIT\ncraft=QUAD\n", f);
    fclose(f);

    /* Find an available localhost port */
    int port = 18940;
    for (; port < 18990; port++) {
        n3_sock_t probe = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
        sa.sin_port = htons((uint16_t)port);
        if (bind(probe, (struct sockaddr *)&sa, sizeof sa) == 0) {
            n3_sock_close(probe);
            break;
        }
        n3_sock_close(probe);
    }

    srv_thread_ctx sc = {
        .opt = {
            .port = port,
            .default_fps = 30,
            .default_osd = 1,
            .quality = 78,
            .shm_path = NULL,
            .cmd_path = "fs_test_analog.cmd",
            .osd_conf_path = "fs_test_osd.conf",
            .font_path = "fs_test_none.n3font",
            .status_path = NULL,
            .out_status_path = "fs_test.status",
            .max_loops = 0,
        },
        .stop = 0,
        .rc = -1,
    };

    pthread_t th;
    CHECK(pthread_create(&th, NULL, srv_worker, &sc) == 0);
    n3_sleep_ms(60);

    uint8_t *resp = (uint8_t *)malloc(768 * 1024);
    CHECK(resp != NULL);

    /* 1. GET / -> offline WebApp HTML with zero external CDNs */
    size_t n = http_req_loopback(port, "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n", resp, 768 * 1024);
    CHECK(n > 1000 && strstr((char *)resp, "200 OK") != NULL);
    CHECK(strstr((char *)resp, "OpenN3 Live") != NULL);
    CHECK(strstr((char *)resp, "https://") == NULL && strstr((char *)resp, "http://") == NULL);

    /* 2. POST /api/osd -> live update mode & callsign */
    const char *post_osd =
        "POST /api/osd HTTP/1.1\r\nHost: localhost\r\nContent-Length: 43\r\n\r\n"
        "mode=8&callsign=DOMINIK&craft=5in&reticle=4";
    n = http_req_loopback(port, post_osd, resp, 768 * 1024);
    CHECK(n > 0 && strstr((char *)resp, "{\"ok\":true}") != NULL);

    /* 3. GET /api/status -> reflects updated Fighter HUD mode (8) & DOMINIK */
    n = http_req_loopback(port, "GET /api/status HTTP/1.1\r\nHost: localhost\r\n\r\n", resp, 768 * 1024);
    CHECK(n > 0 && strstr((char *)resp, "\"osd_mode\":8") != NULL);
    CHECK(strstr((char *)resp, "\"callsign\":\"DOMINIK\"") != NULL);

    /* 4. POST /api/tune -> appends tune command to analog.cmd */
    const char *post_tune =
        "POST /api/tune HTTP/1.1\r\nHost: localhost\r\nContent-Length: 11\r\n\r\nband=F&ch=4";
    n = http_req_loopback(port, post_tune, resp, 768 * 1024);
    CHECK(n > 0 && strstr((char *)resp, "200 OK") != NULL);
    char cmd_buf[256] = "";
    CHECK(conf_read("fs_test_analog.cmd", cmd_buf) > 0);
    CHECK(strstr(cmd_buf, "set-mode analog band F ch 4 freq 5800") != NULL);

    /* 5. GET /frame.jpg?osd=1 -> valid 1280x720 HD baseline JFIF JPEG (SOI + SOF0 1280x720 + EOI) */
    n = http_req_loopback(port, "GET /frame.jpg?osd=1 HTTP/1.1\r\nHost: localhost\r\n\r\n", resp, 768 * 1024);
    const char *hdr_end = strstr((char *)resp, "\r\n\r\n");
    CHECK(hdr_end != NULL);
    const uint8_t *jbody = (const uint8_t *)(hdr_end + 4);
    size_t jbody_len = n - (size_t)(jbody - resp);
    CHECK(jbody_len > 2000 && jbody[0] == 0xFF && jbody[1] == 0xD8);
    CHECK(jbody[jbody_len - 2] == 0xFF && jbody[jbody_len - 1] == 0xD9);
    int sof_w = 0, sof_h = 0;
    for (size_t i = 2; i + 9 < jbody_len; ) {
        if (jbody[i] != 0xFF) break;
        uint8_t mk = jbody[i + 1];
        if (mk == 0xDA || mk == 0xD9) break;
        size_t slen = ((size_t)jbody[i + 2] << 8) | jbody[i + 3];
        if (mk == 0xC0 && slen >= 11) {
            sof_h = ((int)jbody[i + 5] << 8) | jbody[i + 6];
            sof_w = ((int)jbody[i + 7] << 8) | jbody[i + 8];
            break;
        }
        i += 2 + slen;
    }
    CHECK(sof_w == FIELD_STREAM_W && sof_h == FIELD_STREAM_H);

    /* 6. POST /api/boost -> live update Analog Latency & Quality Boost profile */
    const char *post_boost =
        "POST /api/boost HTTP/1.1\r\nHost: localhost\r\nContent-Length: 9\r\n\r\nprofile=2";
    n = http_req_loopback(port, post_boost, resp, 768 * 1024);
    CHECK(n > 0 && strstr((char *)resp, "{\"ok\":true}") != NULL);
    n = http_req_loopback(port, "GET /api/status HTTP/1.1\r\nHost: localhost\r\n\r\n", resp, 768 * 1024);
    CHECK(n > 0 && strstr((char *)resp, "\"boost_profile\":2") != NULL);
    CHECK(strstr((char *)resp, "\"video_source\":\"5.8G Analog\"") != NULL);

    /* 7. GET /stream.mjpeg?osd=1&fps=60 -> multipart MJPEG boundary stream */
    g_fake_shm.commit_seq = 2;
    n = http_req_loopback(port, "GET /stream.mjpeg?osd=1&fps=60 HTTP/1.1\r\nHost: localhost\r\n\r\n", resp, 768 * 1024);
    CHECK(n > 4000 && strstr((char *)resp, "multipart/x-mixed-replace; boundary=n3frame") != NULL);
    CHECK(strstr((char *)resp, "--n3frame\r\nContent-Type: image/jpeg") != NULL);

    sc.stop = 1;
    pthread_join(th, NULL);
    CHECK(sc.rc == 0);

    free(resp);
    remove("fs_test_osd.conf");
    remove("fs_test_analog.cmd");
    remove("fs_test.status");
}

static void test_plugplay_dhcp_mdns_dji_tap_and_boost(void)
{
    /* 1. DHCP Discover -> Offer -> Request -> Ack (omits Option 3 Router & Option 6 DNS!) */
    n3_dhcp_server dhcp;
    memset(&dhcp, 0, sizeof dhcp);
    dhcp.server_ip[0] = 192; dhcp.server_ip[1] = 168; dhcp.server_ip[2] = 60; dhcp.server_ip[3] = 2;
    uint8_t req[300], resp[360];
    memset(req, 0, sizeof req);
    req[0] = 1; req[1] = 1; req[2] = 6;
    req[4] = 0x12; req[5] = 0x34; req[6] = 0x56; req[7] = 0x78;
    const uint8_t mac[6] = { 0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x33 };
    memcpy(req + 28, mac, 6);
    req[236] = 0x63; req[237] = 0x82; req[238] = 0x53; req[239] = 0x63;
    req[240] = 53; req[241] = 1; req[242] = N3_DHCP_DISCOVER; req[243] = 0xFF;

    size_t rlen = n3_dhcp_handle_packet(&dhcp, req, sizeof req, resp, sizeof resp);
    CHECK(rlen >= 300 && resp[0] == 2);
    CHECK(resp[16] == 192 && resp[17] == 168 && resp[18] == 60 && resp[19] == 10);

    /* Verify NO Option 3 (Router) and NO Option 6 (DNS) exist in DHCP options */
    int saw_opt3 = 0, saw_opt6 = 0, saw_opt1 = 0, saw_opt53 = 0;
    for (size_t p = 240; p < rlen && resp[p] != 0xFFu; ) {
        uint8_t opt = resp[p++];
        if (opt == 0) continue;
        uint8_t olen = resp[p++];
        if (opt == 3) saw_opt3 = 1;
        if (opt == 6) saw_opt6 = 1;
        if (opt == 1) saw_opt1 = 1;
        if (opt == 53 && olen == 1 && resp[p] == N3_DHCP_OFFER) saw_opt53 = 1;
        p += olen;
    }
    CHECK(saw_opt1 && saw_opt53 && !saw_opt3 && !saw_opt6);

    req[242] = N3_DHCP_REQUEST;
    req[243] = 50; req[244] = 4; req[245] = 192; req[246] = 168; req[247] = 60; req[248] = 10; req[249] = 0xFF;
    rlen = n3_dhcp_handle_packet(&dhcp, req, sizeof req, resp, sizeof resp);
    CHECK(rlen >= 300 && dhcp.acks_sent == 1 && dhcp.last_client_ip[3] == 10);

    /* 2. mDNS query for n3.local -> 192.168.60.2 */
    n3_mdns_server mdns;
    memset(&mdns, 0, sizeof mdns);
    mdns.ip[0] = 192; mdns.ip[1] = 168; mdns.ip[2] = 60; mdns.ip[3] = 2;
    const uint8_t mquery[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        2, 'n', '3', 5, 'l', 'o', 'c', 'a', 'l', 0,
        0x00, 0x01, 0x00, 0x01
    };
    uint8_t mresp[128];
    size_t mlen = n3_mdns_handle_packet(&mdns, mquery, sizeof mquery, mresp, sizeof mresp);
    CHECK(mlen >= 32 && mdns.answers_sent == 1);
    CHECK(mresp[mlen - 4] == 192 && mresp[mlen - 3] == 168 && mresp[mlen - 2] == 60 && mresp[mlen - 1] == 2);

    /* 3. DJI O4 Digital 1080p NV12 + GRAP0 ARGB8888 -> 960x540 YUV420 composition */
    uint8_t *nv12_y = (uint8_t *)malloc(1920 * 1080);
    uint8_t *nv12_uv = (uint8_t *)malloc(1920 * 540);
    uint8_t *grap_1080 = (uint8_t *)calloc(1920 * 1080, 4);
    uint32_t *grap_qhd = (uint32_t *)calloc(N3_DJI_TAP_W * N3_DJI_TAP_H, 4);
    n3_dji_tap_shm_t *tap = (n3_dji_tap_shm_t *)calloc(1, sizeof(n3_dji_tap_shm_t));
    CHECK(nv12_y && nv12_uv && grap_1080 && grap_qhd && tap);
    memset(nv12_y, 80, 1920 * 1080);
    memset(nv12_uv, 128, 1920 * 540);
    /* Paint bright white opaque DJI OSD box in top-left of 1080p GRAP0 */
    for (int y = 0; y < 90; y++) {
        uint32_t *row = (uint32_t *)(grap_1080 + y * 1920 * 4);
        for (int x = 0; x < 180; x++) row[x] = 0xFFFFFFFFu;
    }
    n3_dji_tap_downsample_grap0(grap_1080, 1920, 1080, 1920 * 4, grap_qhd);
    n3_dji_tap_downsample_nv12(nv12_y, nv12_uv, 1920, 1080, 1920, &tap->slot[0]);
    n3_dji_tap_blend_grap0_yuv420(grap_qhd, 0, &tap->slot[0]);
    CHECK(tap->slot[0].y[10 * N3_DJI_TAP_W + 10] > 220);   /* DJI OSD blended bright */
    CHECK(tap->slot[0].y[300 * N3_DJI_TAP_W + 450] == 80); /* underlying O4 video intact */
    CHECK(n3_dji_tap_status_wants_frames("active=1\nclients=0\nwatching=1\n") == 1);
    CHECK(n3_dji_tap_status_wants_frames("active=1\nclients=0\nwatching=0\n") == 0);
    free(nv12_y); free(nv12_uv); free(grap_1080); free(grap_qhd); free(tap);

    /* 4. Analog Latency & Quality Boost auto-VOP & uncapped late-latch rules */
    n3_dp_cfg none = { 0u, 0u }, manual = { 3u, 500u };
    n3_dp_cfg fifo_dec = n3_boost_auto_vop_decide(none, none, 1, 60, 18400ULL);
    CHECK(fifo_dec.cap == 2u && fifo_dec.wait_us == 1800u);
    n3_dp_cfg lw_dec = n3_boost_auto_vop_decide(none, fifo_dec, 1, 60, 12100ULL);
    CHECK(lw_dec.cap == 0u);
    n3_dp_cfg man_dec = n3_boost_auto_vop_decide(manual, fifo_dec, 1, 60, 18400ULL);
    CHECK(man_dec.cap == 3u && man_dec.wait_us == 500u);
    CHECK(n3_boost_prestage_cap(1, 1010, 1080) == 1080);
    CHECK(n3_boost_prestage_cap(0, 1010, 1080) == 1010);
}

static void test_warn_icons_sd_and_mbps(void)
{
    n3_menu m = { .page = MP_CLOSED };
    hud_view h = { .bars = 3, .warn = WARN_NONE, .card = 0 };
    n3_osd_config cfg;
    n3_osd_apply_preset(&cfg, 1);
    cfg.batt_view = 3;
    cfg.reticle = 32;
    snprintf(cfg.callsign, sizeof cfg.callsign, "BRIGHT");

    /* LOW BATT (6880 mV -> Blitz icon) + SD 42 MIN + LIVE 14.2 MBPS */
    ui_view v = {
        .menu = &m, .hud = &h, .channel = "R5", .mhz = 5806, .db = -48,
        .rec_s = -1, .batt_mv = 6880, .batt_pct = 24, .status_line = 1,
        .osd_mode = OSD_MODE_CUSTOM, .flight_s = 95,
        .phone_stream_on = 1, .phone_clients = 1,
        .sd_free_min_p1 = 43, .stream_kbps = 14200, .osd_cfg = &cfg,
        .value = { [SET_ANTENNA] = "Quad" }
    };
    ui_list list;
    ui_draw(&list, &v);
    verify_1080_bounds_and_pixels(&list);
    int saw_bolt = 0, saw_sd = 0, saw_mbps = 0, saw_batt_pct = 0, saw_hicon = 0;
    for (unsigned i = 0; i < list.count; i++) {
        if (list.item[i].text == 3 && (uint8_t)list.item[i].s[0] == N3_WICON_BOLT_PRI) saw_bolt = 1;
        if (list.item[i].text == 4 && (uint8_t)list.item[i].s[0] == N3_HICON_SD_PRI) saw_sd = 1;
        if (list.item[i].text == 4 && (uint8_t)list.item[i].s[0] == N3_HICON_BATT_PRI) saw_hicon = 1;
        if (list.item[i].text == 1 && strstr(list.item[i].s, "14.2 MB")) saw_mbps = 1;
        if (list.item[i].text == 1 && strstr(list.item[i].s, "24%")) saw_batt_pct = 1;
    }
    CHECK(saw_bolt && saw_sd && saw_mbps && saw_batt_pct && saw_hicon);

    /* Verify blink-off phase hides icon cleanly */
    v.anim_ms = 600;
    ui_draw(&list, &v);
    int saw_bolt_off = 0;
    for (unsigned i = 0; i < list.count; i++) {
        if (list.item[i].text == 3) saw_bolt_off = 1;
    }
    CHECK(!saw_bolt_off);

    /* Verify progressive Mbps blink: >30 Mbps steady, 25 Mbps slow blink, 5 Mbps fast blink */
    v.batt_mv = 7900;
    v.stream_kbps = 35000;
    v.anim_ms = 900;
    ui_draw(&list, &v);
    int saw_steady_35 = 0;
    for (unsigned i = 0; i < list.count; i++)
        if (list.item[i].text == 1 && strstr(list.item[i].s, "35.0 MB")) saw_steady_35 = 1;
    CHECK(saw_steady_35);

    /* At 5.0 Mbps (period ~346 ms, on_ms ~214 ms), anim_ms=260 must be in blink-OFF phase */
    v.stream_kbps = 5000;
    v.anim_ms = 260;
    ui_draw(&list, &v);
    int saw_5_off = 0;
    for (unsigned i = 0; i < list.count; i++)
        if (list.item[i].text == 1 && strstr(list.item[i].s, "5.0 MB")) saw_5_off = 1;
    CHECK(!saw_5_off);

    /* At 30.0 Mbps (period 1400 ms, on_ms 868 ms), anim_ms=260 must still be ON (slower blink) */
    v.stream_kbps = 30000;
    v.anim_ms = 260;
    ui_draw(&list, &v);
    int saw_30_on = 0;
    for (unsigned i = 0; i < list.count; i++)
        if (list.item[i].text == 1 && strstr(list.item[i].s, "30.0 MB")) saw_30_on = 1;
    CHECK(saw_30_on);

    /* LAND NOW (6500 mV -> 116x116 Skull icon) + REC with stacked SD remaining */
    v.anim_ms = 0;
    v.batt_mv = 6500;
    v.rec_s = 84;
    ui_draw(&list, &v);
    verify_1080_bounds_and_pixels(&list);
    int saw_skull = 0, saw_rec_tm = 0, saw_sd_stack = 0;
    for (unsigned i = 0; i < list.count; i++) {
        if (list.item[i].text == 3 && (uint8_t)list.item[i].s[0] == N3_WICON_SKULL_PRI) saw_skull = 1;
        if (list.item[i].text == 1 && strstr(list.item[i].s, "01:24")) saw_rec_tm = 1;
        if (list.item[i].text == 4 && (uint8_t)list.item[i].s[0] == N3_HICON_SD_PRI) saw_sd_stack = 1;
    }
    CHECK(saw_skull && saw_rec_tm && saw_sd_stack);

    /* Verify auto 4S / 6S cell detection for warnings (4S 13.8V -> Bolt, 6S 19.6V -> Skull) */
    v.batt_mv = 13800; /* 4S @ 3.45V/C -> LOW BATT Bolt */
    ui_draw(&list, &v);
    int saw_4s_bolt = 0;
    for (unsigned i = 0; i < list.count; i++)
        if (list.item[i].text == 3 && (uint8_t)list.item[i].s[0] == N3_WICON_BOLT_PRI) saw_4s_bolt = 1;
    CHECK(saw_4s_bolt);

    v.batt_mv = 19600; /* 6S @ 3.26V/C -> LAND NOW Skull */
    ui_draw(&list, &v);
    int saw_6s_skull = 0;
    for (unsigned i = 0; i < list.count; i++)
        if (list.item[i].text == 3 && (uint8_t)list.item[i].s[0] == N3_WICON_SKULL_PRI) saw_6s_skull = 1;
    CHECK(saw_6s_skull);
}

int main(int argc, char **argv)
{
    test_all_10_presets_and_styles();
    test_n3fn_font_loader(argc > 1 ? argv[1] : NULL);
    test_jpeg_encoder_roundtrip();
    test_field_stream_http_loopback();
    test_plugplay_dhcp_mdns_dji_tap_and_boost();
    test_warn_icons_sd_and_mbps();
    printf("test_n3_custom_osd: %d checks, %d failed\n", g_checks, g_failures);
    return (!g_checks || g_failures) ? 1 : 0;
}
