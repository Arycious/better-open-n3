/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_field_stream.h — Standalone On-Goggles Field Live-Stream HTTP/MJPEG Server,
 * USB-C Plug & Play (DHCP + mDNS), Dual-Source Switcher (DJI O4 Digital + 5.8 GHz Analog),
 * and Offline Mobile WebPlayer for DJI Goggles N3 (e3t_zv300, fw 01.00.0900).
 *
 * Runs as an isolated background CFS worker process (`n3_analog_disp --field-stream`)
 * pinned to Cores 1-2 (`nice +10`) so Core 3 `SCHED_FIFO 20` 60 FPS goggles rendering
 * and Core 0 Sparrow2 USB RX are never blocked by network I/O or client disconnects.
 *
 * Serves both our native Motorola Android 10 Companion App (`OpenN3Field-Motorola.apk`)
 * and any zero-install mobile browser (`http://n3.local:8080` or `http://192.168.60.2:8080`)
 * across BOTH flight modes:
 *   - 5.8 GHz Analog FPV (`sdr-shm.bin` + 3x3 supersampled Custom OSD / Custom Font)
 *   - Native DJI O4 Digital & DJI Goggles UI (`dji-live-tap.bin` from `mod_n3_menu.so`)
 *
 * License: GPL-3.0-or-later, see LICENSE; linking permission in THIRD_PARTY_NOTICES.md 1.1.
 */
#ifndef N3_FIELD_STREAM_H
#define N3_FIELD_STREAM_H

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET n3_sock_t;
#define N3_INVALID_SOCK INVALID_SOCKET
static inline void n3_sock_close(n3_sock_t s) { if (s != INVALID_SOCKET) closesocket(s); }
static inline int n3_sock_set_nonblock(n3_sock_t s) { u_long m = 1; return ioctlsocket(s, FIONBIO, &m); }
static inline int n3_sock_wouldblock(void) { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK; }
static inline void n3_sleep_ms(unsigned ms) { Sleep(ms); }
#else
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
typedef int n3_sock_t;
#define N3_INVALID_SOCK (-1)
static inline void n3_sock_close(n3_sock_t s) { if (s >= 0) close(s); }
static inline int n3_sock_set_nonblock(n3_sock_t s)
{
    int fl = fcntl(s, F_GETFL, 0);
    return fl < 0 ? -1 : fcntl(s, F_SETFL, fl | O_NONBLOCK);
}
static inline int n3_sock_wouldblock(void) { return errno == EAGAIN || errno == EWOULDBLOCK; }
static inline void n3_sleep_ms(unsigned ms) { usleep(ms * 1000u); }
#endif

#include "n3_conf.h"
#include "n3_ui_draw.h"
#include "n3_jpeg_enc.h"
#include "n3_dhcp_plugplay.h"
#include "n3_dji_tap.h"
#include "n3_aoa_stream.h"

#define FIELD_STREAM_DEFAULT_PORT 8080
#define FIELD_STREAM_MAX_CLIENTS  4
#define FIELD_STREAM_JPEG_CAP     (768u * 1024u)
#define FIELD_STREAM_INFO_FILE    "/data/local/tmp/odji/field_stream.status"
#define FIELD_STREAM_W            1280
#define FIELD_STREAM_H            720

static const char *const k_fs_boost_labels[4] = {
    "Balanced", "Race Low-Lat", "Crisp HQ", "Weak-Sig DX"
};

/* Embedded offline responsive Mobile & Stylus WebPlayer (zero external CDNs, works 100% offline) */
static const char k_n3_field_webapp_html[] =
"<!DOCTYPE html><html lang=\"de\"><head><meta charset=\"utf-8\">"
"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no,viewport-fit=cover\">"
"<meta name=\"apple-mobile-web-app-capable\" content=\"yes\">"
"<meta name=\"apple-mobile-web-app-status-bar-style\" content=\"black-translucent\">"
"<title>OpenN3 Field Live</title><style>"
"*{box-sizing:border-box;margin:0;padding:0;-webkit-tap-highlight-color:transparent;touch-action:manipulation}"
"html,body{width:100%;height:100%;height:100dvh;background:#090c10;color:#e8edf2;font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif;overflow:hidden}"
"body{display:flex;flex-direction:column;padding-top:env(safe-area-inset-top,0px);padding-bottom:env(safe-area-inset-bottom,0px)}"
"body.scroll{height:auto;min-height:100dvh;overflow-y:auto}"
".top{flex:0 0 auto;display:flex;align-items:center;justify-content:space-between;padding:6px 10px;background:#10151b;border-bottom:1px solid #222b35;gap:8px;overflow-x:auto;white-space:nowrap;-webkit-overflow-scrolling:touch}"
".brand{font-weight:700;font-size:13px;color:#f2c94c;display:flex;align-items:center;gap:6px;flex:0 0 auto}"
".dot{width:8px;height:8px;border-radius:50%;background:#4cc38a;display:inline-block;box-shadow:0 0 8px #4cc38a}"
".pills{display:flex;gap:5px;flex-wrap:nowrap;font-size:11px;flex:0 0 auto}"
".pill{background:#1a222c;padding:3px 7px;border-radius:99px;border:1px solid #2a3441;font-variant-numeric:tabular-nums}"
".pill b{color:#fff}.pill.mode b{color:#5ac8fa}"
".stage{position:relative;flex:1 1 auto;min-height:0;width:100%;display:flex;align-items:center;justify-content:center;background:#000;overflow:hidden}"
"#vid{width:100%;height:100%;max-width:100%;max-height:100%;object-fit:contain;display:block;background:#000}"
"body.fs{padding:0;overflow:hidden}body.fs .top,body.fs .bar,body.fs .drawer{display:none!important}"
"body.fs .stage{position:fixed;inset:0;width:100vw;height:100vh;height:100dvh;z-index:999}"
"body.fs #vid{position:fixed;top:50%;left:50%;width:100vw;height:100vh;height:100dvh;max-width:none;max-height:none;-webkit-transform:translate(-50%,-50%);transform:translate(-50%,-50%);object-fit:contain}"
"body.fs.rot90 #vid{width:100vh;width:100dvh;height:100vw;-webkit-transform:translate(-50%,-50%) rotate(90deg);transform:translate(-50%,-50%) rotate(90deg)}"
"body.fs.rot270 #vid{width:100vh;width:100dvh;height:100vw;-webkit-transform:translate(-50%,-50%) rotate(-90deg);transform:translate(-50%,-50%) rotate(-90deg)}"
".fshud{display:none;position:fixed;right:calc(12px + env(safe-area-inset-right,0px));bottom:calc(14px + env(safe-area-inset-bottom,0px));z-index:1001;gap:8px;opacity:.92;transition:opacity .2s}"
"body.fs .fshud{display:flex}body.fs .fshud.hide{opacity:0;pointer-events:none}"
".fshud button{background:rgba(16,21,27,.82);border:1px solid rgba(255,255,255,.25);backdrop-filter:blur(6px);padding:8px 14px;font-size:12px}"
".bar{flex:0 0 auto;display:grid;grid-template-columns:repeat(3,1fr);gap:6px;padding:8px 10px;background:#10151b;border-top:1px solid #222b35}"
"button,select,input{background:#1d2530;color:#e8edf2;border:1px solid #313d4d;border-radius:8px;padding:7px 8px;font-size:12px;font-weight:600;min-height:36px;width:100%;text-align:center}"
"button:active{transform:scale(0.97)}"
"button.pri{background:#f2c94c;color:#11161c;border-color:#f2c94c}"
"button.rec{background:#ff5252;color:#fff;border-color:#ff5252}"
"@media (min-width:640px){.bar{display:flex;justify-content:center;flex-wrap:wrap}.bar button,.bar select{width:auto;padding:8px 14px}}"
".drawer{display:none;padding:12px;background:#121820;border-top:1px solid #26303c;gap:12px;grid-template-columns:repeat(auto-fit,minmax(260px,1fr))}"
".drawer.open{display:grid}"
".card{background:#18202a;border:1px solid #283342;border-radius:10px;padding:12px;display:flex;flex-direction:column;gap:8px}"
".card h3{font-size:13px;color:#9fb0bf;text-transform:uppercase;letter-spacing:.5px}"
".row{display:flex;gap:8px;align-items:center}"
".row label{font-size:12px;color:#9fb0bf;min-width:78px}"
".row input,.row select{flex:1;min-width:0}"
".grid40{display:grid;grid-template-columns:repeat(8,1fr);gap:4px}"
".grid40 button{padding:7px 2px;font-size:11px;text-align:center;min-height:36px}"
".grid40 button.on{background:#f2c94c;color:#111}"
".boost4{display:grid;grid-template-columns:repeat(2,1fr);gap:6px}"
".boost4 button.on{background:#4cc38a;color:#0b1218;border-color:#4cc38a}"
".msg{font-size:12px;color:#4cc38a;min-height:16px}"
"</style></head><body>"
"<div class=\"top\">"
"<div class=\"brand\"><span class=\"dot\" id=\"ldot\"></span>OpenN3 Live</div>"
"<div class=\"pills\">"
"<span class=\"pill mode\">Modus <b id=\"pmod\">--</b></span>"
"<span class=\"pill\">CH <b id=\"pch\">--</b></span>"
"<span class=\"pill\">RSSI <b id=\"pdb\">--</b></span>"
"<span class=\"pill\">Akku <b id=\"pbat\">--</b></span>"
"<span class=\"pill\">OSD <b id=\"posd\">--</b></span>"
"</div></div>"
"<div class=\"stage\" id=\"stg\" onclick=\"tapStage()\" ondblclick=\"flipRot()\"><img id=\"vid\" alt=\"Live Goggles Stream\"></div>"
"<div class=\"fshud\" id=\"fshud\">"
"<button onclick=\"event.stopPropagation();exitFull()\">Beenden</button>"
"</div>"
"<div class=\"bar\">"
"<button class=\"pri\" onclick=\"goFull()\">Vollbild</button>"
"<button id=\"bosd\" onclick=\"togStreamOsd()\">OSD: Ein</button>"
"<select id=\"sfps\" onchange=\"reloadStream()\"><option value=\"20\" selected>720p HD (20 FPS)</option><option value=\"30\">720p (30 FPS)</option><option value=\"15\">720p Eco (15 FPS)</option></select>"
"<button onclick=\"snap()\">Foto</button>"
"<button id=\"brec\" onclick=\"togRec()\">Clip REC</button>"
"<button onclick=\"togDrawer()\">Men&uuml; &amp; Kanal</button>"
"</div>"
"<div class=\"drawer\" id=\"drw\">"
"<div class=\"card\"><h3>Custom OSD &amp; 10 Presets</h3>"
"<div class=\"row\"><label>OSD Modus</label><select id=\"omode\">"
"<option value=\"0\">Aus</option><option value=\"1\">Stock OpenN3</option><option value=\"2\">Custom Layout</option>"
"<option value=\"3\">1. Betaflight Classic</option><option value=\"4\">2. HDZero Pro Race</option>"
"<option value=\"5\">3. DJI O4 Modern</option><option value=\"6\">4. INAV Long-Range Wing</option>"
"<option value=\"7\">5. Walksnail Cyber Neon</option><option value=\"8\">6. F-16 Fighter HUD</option>"
"<option value=\"9\">7. Cinema 2.35:1 Clean</option><option value=\"10\">8. TinyWhoop Arcade</option>"
"<option value=\"11\">9. TBS Crossfire Purist</option><option value=\"12\">10. OpenN3 Pro+</option>"
"</select></div>"
"<div class=\"row\"><label>Callsign</label><input id=\"ocs\" maxlength=\"24\" placeholder=\"PILOT\"></div>"
"<div class=\"row\"><label>Drohne</label><input id=\"ocr\" maxlength=\"24\" placeholder=\"N3 FPV\"></div>"
"<div class=\"row\"><label>Visier</label><select id=\"oret\">"
"<option value=\"0\">Aus</option><option value=\"1\">Dot</option><option value=\"2\">Crosshair +</option>"
"<option value=\"3\">Race Gate [.]</option><option value=\"4\">Fighter HUD</option><option value=\"5\">Circle Dot</option><option value=\"6\">Cinema 2.35:1</option>"
"</select></div>"
"<div class=\"row\"><button class=\"pri\" style=\"flex:1\" onclick=\"saveOsd()\">Live auf Goggles anwenden</button></div>"
"<div class=\"row\"><label>.n3font</label><input type=\"file\" id=\"ffont\" accept=\".n3font\" onchange=\"upFont(this)\"></div>"
"<div class=\"msg\" id=\"omsg\"></div></div>"
"<div class=\"card\"><h3>Analog Latenz &amp; Bild-Boost</h3>"
"<div class=\"boost4\">"
"<button id=\"bp0\" onclick=\"setBoost(0)\">Balanced (QUAD4R)</button>"
"<button id=\"bp1\" onclick=\"setBoost(1)\">Race Low-Latency</button>"
"<button id=\"bp2\" onclick=\"setBoost(2)\">Crisp HQ (+Farbe)</button>"
"<button id=\"bp3\" onclick=\"setBoost(3)\">Weak-Signal DX</button>"
"</div>"
"<h3 style=\"margin-top:6px\">5.8 GHz Kanalwahl &amp; Scan</h3>"
"<div class=\"grid40\" id=\"cgrid\"></div>"
"<div class=\"row\" style=\"margin-top:4px\"><button style=\"flex:1\" onclick=\"scanCh()\">Kanal automatisch suchen (Scan)</button></div>"
"</div></div>"
"<script>"
"let showOsd=1,mrec=null,chunks=[],raf=0,curCh='',rot=0,isFs=0,hudT=0,autoFs=0,sensOn=0,prefSide=90,tiltCand=0,tiltAt=0,lastTap=0;"
"const bands=['R','F','E','B','A'],vid=document.getElementById('vid'),fshud=document.getElementById('fshud');"
"function reloadStream(){const fps=document.getElementById('sfps').value;vid.src='/stream.mjpeg?osd='+showOsd+'&fps='+fps+'&t='+Date.now();}"
"function togDrawer(){const d=document.getElementById('drw');const op=d.classList.toggle('open');document.body.classList.toggle('scroll',op);}"
"vid.onerror=()=>setTimeout(reloadStream,800);"
"document.addEventListener('visibilitychange',()=>{if(!document.hidden)reloadStream();});"
"window.addEventListener('pageshow',()=>reloadStream());"
"window.addEventListener('focus',()=>reloadStream());"
"window.addEventListener('online',()=>reloadStream());"
"function togStreamOsd(){showOsd=showOsd?0:1;document.getElementById('bosd').textContent='OSD: '+(showOsd?'Ein':'Clean');reloadStream();}"
"function showFsHud(){fshud.classList.remove('hide');clearTimeout(hudT);hudT=setTimeout(()=>fshud.classList.add('hide'),3000);}"
"function isPort(){return window.innerHeight>window.innerWidth;}"
"function applyFs(){const p=isPort();const r=(isFs&&p)?rot:0;document.body.classList.toggle('fs',!!isFs);document.body.classList.toggle('rot90',r===90);document.body.classList.toggle('rot270',r===270);if(isFs)showFsHud();}"
"function flipRot(){if(!isFs||!isPort())return;prefSide=(prefSide===90)?270:90;rot=prefSide;applyFs();}"
"function tapStage(){enableTilt();const now=Date.now();if(isFs&&now-lastTap<320){lastTap=0;flipRot();return;}lastTap=now;if(!isFs)return;if(fshud.classList.contains('hide'))showFsHud();else fshud.classList.add('hide');}"
"function onMotion(e){const g=e.accelerationIncludingGravity;if(!g||g.x==null||g.y==null)return;if(!isPort()){rot=0;applyFs();return;}const ax=Math.abs(g.x),ay=Math.abs(g.y);let want=rot;if(ax>5.8&&ay<4.8)want=(g.x>0)?270:90;else if(ay>6.2&&ax<4.5)want=0;if(want!==tiltCand){tiltCand=want;tiltAt=Date.now();return;}if(Date.now()-tiltAt<220)return;if(want!==0){prefSide=want;if(!isFs){isFs=1;autoFs=1;}if(rot!==want){rot=want;applyFs();}}else if(autoFs){autoFs=0;isFs=0;rot=0;applyFs();}}"
"async function enableTilt(){if(sensOn)return;try{if(typeof DeviceMotionEvent!=='undefined'&&typeof DeviceMotionEvent.requestPermission==='function'){const st=await DeviceMotionEvent.requestPermission();if(st!=='granted')return;}if(typeof DeviceMotionEvent!=='undefined'){window.addEventListener('devicemotion',onMotion,true);sensOn=1;}}catch(e){}}"
"function onViewportOrient(){if(!isPort()){rot=0;if(!isFs){isFs=1;autoFs=1;}applyFs();}else if(autoFs&&!rot){autoFs=0;isFs=0;applyFs();}else{applyFs();}}"
"window.addEventListener('resize',onViewportOrient);window.addEventListener('orientationchange',()=>setTimeout(onViewportOrient,120));"
"async function goFull(){await enableTilt();isFs=isFs?0:1;autoFs=0;rot=(isFs&&isPort())?prefSide:0;applyFs();try{if(isFs){const el=document.documentElement;if(el.requestFullscreen)await el.requestFullscreen();else if(el.webkitRequestFullscreen)el.webkitRequestFullscreen();if(screen.orientation&&screen.orientation.lock)screen.orientation.lock('landscape').catch(()=>{});}else if(document.fullscreenElement)await document.exitFullscreen();}catch(e){}try{if(navigator.wakeLock)await navigator.wakeLock.request('screen');}catch(e){}}"
"function exitFull(){isFs=0;autoFs=0;rot=0;applyFs();try{if(document.fullscreenElement)document.exitFullscreen();}catch(e){}try{if(screen.orientation&&screen.orientation.unlock)screen.orientation.unlock();}catch(e){}}"
"document.addEventListener('keydown',e=>{if(e.key==='Escape'&&isFs)exitFull();});"
"document.addEventListener('fullscreenchange',()=>{if(!document.fullscreenElement&&isFs&&!rot){isFs=0;applyFs();}});"
"if(typeof DeviceMotionEvent!=='undefined'&&typeof DeviceMotionEvent.requestPermission!=='function'){window.addEventListener('devicemotion',onMotion,true);sensOn=1;}"
"function snap(){const c=document.createElement('canvas');c.width=vid.naturalWidth||1280;c.height=vid.naturalHeight||720;c.getContext('2d').drawImage(vid,0,0);const a=document.createElement('a');a.download='N3_'+Date.now()+'.jpg';a.href=c.toDataURL('image/jpeg',0.95);a.click();}"
"function togRec(){const b=document.getElementById('brec');if(mrec){mrec.stop();return;}const c=document.createElement('canvas');c.width=vid.naturalWidth||1280;c.height=vid.naturalHeight||720;const ctx=c.getContext('2d');function draw(){ctx.drawImage(vid,0,0,c.width,c.height);raf=requestAnimationFrame(draw);}draw();const st=c.captureStream(30);mrec=new MediaRecorder(st);chunks=[];mrec.ondataavailable=e=>{if(e.data.size)chunks.push(e.data);};mrec.onstop=()=>{cancelAnimationFrame(raf);const bl=new Blob(chunks,{type:mrec.mimeType||'video/webm'});const a=document.createElement('a');a.download='N3_Flight_'+Date.now()+'.webm';a.href=URL.createObjectURL(bl);a.click();mrec=null;b.className='';b.textContent='Clip REC';};mrec.start(500);b.className='rec';b.textContent='STOP REC';}"
"async function saveOsd(){const body='mode='+document.getElementById('omode').value+'&callsign='+encodeURIComponent(document.getElementById('ocs').value)+'&craft='+encodeURIComponent(document.getElementById('ocr').value)+'&reticle='+document.getElementById('oret').value;const r=await fetch('/api/osd',{method:'POST',body});document.getElementById('omsg').textContent=r.ok?'Gespeichert!':'Fehler';}"
"async function setBoost(p){await fetch('/api/boost',{method:'POST',body:'profile='+p});poll();}"
"async function upFont(inp){if(!inp.files.length)return;const buf=await inp.files[0].arrayBuffer();const r=await fetch('/api/font',{method:'POST',body:buf});document.getElementById('omsg').textContent=r.ok?'Custom Font aktiviert!':'Ungueltige .n3font Datei';}"
"async function tune(b,c){await fetch('/api/tune',{method:'POST',body:'band='+b+'&ch='+c});}"
"async function scanCh(){await fetch('/api/scan',{method:'POST'});}"
"const cg=document.getElementById('cgrid');bands.forEach(b=>{for(let c=1;c<=8;c++){const bt=document.createElement('button');bt.id='ch_'+b+c;bt.textContent=b+c;bt.onclick=()=>tune(b,c);cg.appendChild(bt);}});"
"let firstLoad=true;"
"async function poll(){try{const r=await fetch('/api/status');const j=await r.json();"
"document.getElementById('ldot').style.background='#4cc38a';"
"document.getElementById('pmod').textContent=j.video_source||'DJI / Analog';"
"document.getElementById('pch').textContent=j.channel+(j.mhz?' '+j.mhz:'');"
"document.getElementById('pdb').textContent=j.rssi_db+' dBm';"
"document.getElementById('pbat').textContent=j.goggles_mv>0?(j.goggles_mv/1000).toFixed(1)+'V ('+j.batt_pct+'%)':'--';"
"document.getElementById('posd').textContent=j.osd_name||'Stock';"
"for(let i=0;i<4;i++){const el=document.getElementById('bp'+i);if(el)el.className=(j.boost_profile===i)?'on':'';}"
"if(curCh!==j.channel){if(curCh&&document.getElementById('ch_'+curCh))document.getElementById('ch_'+curCh).className='';curCh=j.channel;if(document.getElementById('ch_'+curCh))document.getElementById('ch_'+curCh).className='on';}"
"if(firstLoad){firstLoad=false;document.getElementById('omode').value=String(j.osd_mode);document.getElementById('ocs').value=j.callsign||'';document.getElementById('ocr').value=j.craft||'';document.getElementById('oret').value=String(j.reticle||0);}"
"}catch(e){document.getElementById('ldot').style.background='#ff5252';}}"
"reloadStream();poll();setInterval(poll,750);try{if(navigator.wakeLock)navigator.wakeLock.request('screen');}catch(e){}"
"</script></body></html>";

typedef struct {
    n3_sock_t fd;
    int active;
    int streaming;   /* 1: receiving multipart MJPEG frames */
    int want_osd;    /* 1: stream with OSD, 0: clean feed */
    int max_fps;     /* client-requested FPS cap (5..60) */
    uint64_t next_send_us;
    uint64_t last_ok_us;
} n3_fs_client;

typedef struct {
    int port;
    int default_fps;
    int default_osd;
    int quality;
    const char *shm_path;
    const char *dji_tap_path;
    const char *dji_grap_path;
    const char *cmd_path;
    const char *osd_conf_path;
    const char *font_path;
    const char *status_path;
    const char *out_status_path;
    int enable_plugplay_net; /* 1: start USB-RNDIS DHCP (:67) + mDNS (:5353) */
    int max_loops;           /* 0 = run until stopped; >0 = bounded loops for unit tests */
} n3_fs_options;

static int n3_fs_detect_ip(char out[32])
{
    snprintf(out, 32, "192.168.60.2");
    int is_usb_host = 0;
#if !defined(_WIN32) && defined(SIOCGIFADDR)
    /* Prefer live USB-Host tether/Ethernet interfaces (usb0 / eth0) for Motorola/iPhone, then rndis0 for PC */
    static const char *const ifaces[] = { "usb0", "eth0", "rndis0", "wlan0" };
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    for (unsigned i = 0; i < sizeof ifaces / sizeof ifaces[0]; i++) {
        char sysp[48];
        snprintf(sysp, sizeof sysp, "/sys/class/net/%s", ifaces[i]);
        if (access(sysp, F_OK) != 0) continue;
        struct ifreq ifr;
        memset(&ifr, 0, sizeof ifr);
        snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", ifaces[i]);
        if (ioctl(s, SIOCGIFADDR, &ifr) == 0) {
            struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
            const char *ip = inet_ntoa(sin->sin_addr);
            if (ip && ip[0] && strcmp(ip, "0.0.0.0") != 0 && strcmp(ip, "127.0.0.1") != 0) {
                snprintf(out, 32, "%s", ip);
                is_usb_host = (i <= 1);
                break;
            }
        }
    }
    close(s);
#endif
    return is_usb_host;
}

static int n3_fs_send_all(n3_sock_t fd, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t sent = 0;
    int spins = 0;
    while (sent < len) {
#ifdef _WIN32
        int n = send(fd, (const char *)(p + sent), (int)(len - sent), 0);
#else
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
#endif
        if (n > 0) {
            sent += (size_t)n;
            spins = 0;
            continue;
        }
        if (n < 0 && n3_sock_wouldblock() && ++spins <= 40) {
            n3_sleep_ms(2);
            continue;
        }
        return -1;
    }
    return 0;
}

static void n3_fs_url_decode(char *dst, size_t cap, const char *src, size_t slen)
{
    size_t j = 0;
    for (size_t i = 0; i < slen && j + 1 < cap; i++) {
        char c = src[i];
        if (c == '+') {
            dst[j++] = ' ';
        } else if (c == '%' && i + 2 < slen) {
            char hex[3] = { src[i + 1], src[i + 2], 0 };
            char *end = NULL;
            long v = strtol(hex, &end, 16);
            if (end == hex + 2 && v >= 32 && v < 127) dst[j++] = (char)v;
            i += 2;
        } else if ((unsigned char)c >= 32 && (unsigned char)c < 127) {
            dst[j++] = c;
        }
    }
    dst[j] = '\0';
}

static int n3_fs_query_param(const char *query, const char *key, char *out, size_t cap)
{
    if (!query || !key) return 0;
    size_t kl = strlen(key);
    const char *p = query;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t flen = amp ? (size_t)(amp - p) : strlen(p);
        if (flen > kl + 1 && !strncmp(p, key, kl) && p[kl] == '=') {
            n3_fs_url_decode(out, cap, p + kl + 1, flen - kl - 1);
            return 1;
        } else if (flen == kl + 1 && !strncmp(p, key, kl) && p[kl] == '=') {
            out[0] = '\0';
            return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    return 0;
}

static int n3_fs_conf_set_str(const char *path, const char *key, const char *value)
{
    char buf[CONF_MAX + 1], line[96], tmp[192], clean[48];
    n3_osd_clean_str(clean, sizeof clean, value ? value : "");
    int n = conf_read(path, buf);
    if (n < 0) return 0;
    int len = snprintf(line, sizeof line, "%s=%s\n", key, clean);
    int tlen = snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (len >= (int)sizeof line || tlen >= (int)sizeof tmp) return 0;

    char *at = conf_line(buf, key);
    size_t head = at ? (size_t)(at - buf) : (size_t)n;
    const char *rest = at ? strchr(at, '\n') : NULL;
    rest = rest ? rest + 1 : "";
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return 0;
    int ok = write(fd, buf, (unsigned)head) == (int)head;
    if (ok && head && buf[head - 1] != '\n') ok = write(fd, "\n", 1) == 1;
    ok = ok && write(fd, line, (unsigned)len) == len;
    ok = ok && write(fd, rest, (unsigned)strlen(rest)) == (int)strlen(rest);
    if (close(fd)) ok = 0;
    if (ok && rename(tmp, path) == 0) return 1;
    unlink(tmp);
    return 0;
}

/* Convert live Analog SHM3 slot (SHM3_FMT_YUV 4:2:2 rows or BGRA32) into 640x360 studio YUV420 planes. */
static void n3_fs_extract_clean_yuv420(const sdr_shm3_t *shm,
                                       uint8_t *y_out, uint8_t *cb_out, uint8_t *cr_out)
{
    if (!shm || shm->magic != 0x53484d33u) {
        memset(y_out, 24, FIELD_STREAM_W * FIELD_STREAM_H);
        memset(cb_out, 128, (FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
        memset(cr_out, 128, (FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
        return;
    }
    uint32_t sidx = __atomic_load_n(&shm->active_slot, __ATOMIC_ACQUIRE) % 3u;
    const sdr_shm3_slot_t *sl = &shm->slot[sidx];
    uint32_t sw = sl->w, sh = sl->h, sstride = sl->stride, sfmt = sl->fmt;
    if (sw == 0 || sh == 0 || sw > 640u || sh > 576u || sstride < sw || sstride > 640u) {
        memset(y_out, 24, FIELD_STREAM_W * FIELD_STREAM_H);
        memset(cb_out, 128, (FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
        memset(cr_out, 128, (FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
        return;
    }

    if (sfmt & 16u /* SHM3_FMT_YUV */) {
        /* Smooth bilinear upscale/resample from Analog 640x480/576 4:2:2 -> 960x540 YUV420 */
        const uint8_t *base = (const uint8_t *)shm->pixels[sidx];
        const size_t pitch = (size_t)(2u * sstride);
        const uint32_t sw_c = sw >> 1;
        for (int dy = 0; dy < FIELD_STREAM_H; dy++) {
            uint32_t fy_fp = ((uint32_t)dy * (sh - 1u) * 256u) / (uint32_t)(FIELD_STREAM_H - 1);
            uint32_t sy0 = fy_fp >> 8;
            uint32_t sy1 = (sy0 + 1u < sh) ? (sy0 + 1u) : sy0;
            uint32_t wy1 = fy_fp & 255u, wy0 = 256u - wy1;
            const uint8_t *r0 = base + (size_t)sy0 * pitch;
            const uint8_t *r1 = base + (size_t)sy1 * pitch;
            uint8_t *ydst = y_out + dy * FIELD_STREAM_W;
            for (int dx = 0; dx < FIELD_STREAM_W; dx++) {
                uint32_t fx_fp = ((uint32_t)dx * (sw - 1u) * 256u) / (uint32_t)(FIELD_STREAM_W - 1);
                uint32_t sx0 = fx_fp >> 8;
                uint32_t sx1 = (sx0 + 1u < sw) ? (sx0 + 1u) : sx0;
                uint32_t wx1 = fx_fp & 255u, wx0 = 256u - wx1;
                uint32_t t0 = r0[sx0] * wx0 + r0[sx1] * wx1;
                uint32_t t1 = r1[sx0] * wx0 + r1[sx1] * wx1;
                ydst[dx] = (uint8_t)((t0 * wy0 + t1 * wy1 + 32768u) >> 16);
            }
            if ((dy & 1) == 0) {
                const uint8_t *cb0 = r0 + 640, *cr0 = r0 + 960;
                const uint8_t *cb1 = r1 + 640, *cr1 = r1 + 960;
                uint8_t *cbd = cb_out + (dy >> 1) * (FIELD_STREAM_W / 2);
                uint8_t *crd = cr_out + (dy >> 1) * (FIELD_STREAM_W / 2);
                for (int cx = 0; cx < FIELD_STREAM_W / 2; cx++) {
                    uint32_t fx_fp = ((uint32_t)cx * (sw_c - 1u) * 256u) / (uint32_t)(FIELD_STREAM_W / 2 - 1);
                    uint32_t sx0 = fx_fp >> 8;
                    uint32_t sx1 = (sx0 + 1u < sw_c) ? (sx0 + 1u) : sx0;
                    uint32_t wx1 = fx_fp & 255u, wx0 = 256u - wx1;
                    uint32_t b0 = cb0[sx0] * wx0 + cb0[sx1] * wx1;
                    uint32_t b1 = cb1[sx0] * wx0 + cb1[sx1] * wx1;
                    uint32_t r_0 = cr0[sx0] * wx0 + cr0[sx1] * wx1;
                    uint32_t r_1 = cr1[sx0] * wx0 + cr1[sx1] * wx1;
                    cbd[cx] = (uint8_t)((b0 * wy0 + b1 * wy1 + 32768u) >> 16);
                    crd[cx] = (uint8_t)((r_0 * wy0 + r_1 * wy1 + 32768u) >> 16);
                }
            }
        }
        return;
    }

    const uint32_t *pix = shm->pixels[sidx];
    for (int dy = 0; dy < FIELD_STREAM_H; dy += 2) {
        uint32_t sy0 = ((uint32_t)dy * sh) / FIELD_STREAM_H;
        uint32_t sy1 = ((uint32_t)(dy + 1) * sh) / FIELD_STREAM_H;
        const uint32_t *r0 = pix + (size_t)sy0 * sstride;
        const uint32_t *r1 = pix + (size_t)sy1 * sstride;
        uint8_t *y0 = y_out + dy * FIELD_STREAM_W;
        uint8_t *y1 = y_out + (dy + 1) * FIELD_STREAM_W;
        uint8_t *cbd = cb_out + (dy >> 1) * (FIELD_STREAM_W / 2);
        uint8_t *crd = cr_out + (dy >> 1) * (FIELD_STREAM_W / 2);
        for (int dx = 0; dx < FIELD_STREAM_W; dx += 2) {
            uint32_t sx0 = ((uint32_t)dx * sw) / FIELD_STREAM_W;
            uint32_t sx1 = ((uint32_t)(dx + 1) * sw) / FIELD_STREAM_W;
            overlay_px p00 = overlay_px_of(r0[sx0] | 0xFF000000u);
            overlay_px p01 = overlay_px_of(r0[sx1] | 0xFF000000u);
            overlay_px p10 = overlay_px_of(r1[sx0] | 0xFF000000u);
            overlay_px p11 = overlay_px_of(r1[sx1] | 0xFF000000u);
            y0[dx] = p00.y; y0[dx + 1] = p01.y;
            y1[dx] = p10.y; y1[dx + 1] = p11.y;
            cbd[dx >> 1] = (uint8_t)(((int)p00.cb + p01.cb + p10.cb + p11.cb + 2) >> 2);
            crd[dx >> 1] = (uint8_t)(((int)p00.cr + p01.cr + p10.cr + p11.cr + 2) >> 2);
        }
    }
}

/* Gentle edge-crispening pass on 1280x720 Y plane (runs only in background n3_field_srv, Cores 1-2). */
static void n3_fs_sharpen_y_gentle(uint8_t *y, int w, int h)
{
    static uint8_t prev_row[FIELD_STREAM_W];
    static uint8_t cur_row[FIELD_STREAM_W];
    if (!y || w < 8 || h < 4 || w > FIELD_STREAM_W) return;
    memcpy(prev_row, y, (size_t)w);
    for (int r = 1; r < h - 1; r++) {
        uint8_t *dst = y + (size_t)r * (size_t)w;
        const uint8_t *nxt = y + (size_t)(r + 1) * (size_t)w;
        memcpy(cur_row, dst, (size_t)w);
        for (int c = 1; c < w - 1; c++) {
            int center = cur_row[c];
            int avg4 = (prev_row[c] + nxt[c] + cur_row[c - 1] + cur_row[c + 1] + 2) >> 2;
            int diff = center - avg4;
            /* Subtle crispening (3/16) with deadband to avoid amplifying sensor noise */
            if (diff > 2 || diff < -2) {
                int v = center + ((diff * 3) >> 4);
                if (v < 16) v = 16; else if (v > 235) v = 235;
                dst[c] = (uint8_t)v;
            }
        }
        memcpy(prev_row, cur_row, (size_t)w);
    }
}

/* Extract live DJI O4 Digital (VIDEO0) + optional DJI OSD/Menu (GRAP0) into 1280x720 YUV420 planes.
 * Runs exclusively in background n3_field_srv (Cores 1-2, nice +10) — zero stall on dji_glasses! */
static int n3_fs_extract_dji_composite_yuv420(const n3_dji_tap_shm_t *vshm, int video_live,
                                              const n3_dji_grap_shm_t *gshm, int grap_valid,
                                              uint8_t *y_out, uint8_t *cb_out, uint8_t *cr_out)
{
    static n3_dji_tap_frame_t tmp;
    int have_v = (video_live && vshm && __atomic_load_n(&vshm->magic, __ATOMIC_ACQUIRE) == N3_DJI_TAP_MAGIC);
    int have_g = (grap_valid && gshm && __atomic_load_n(&gshm->magic, __ATOMIC_ACQUIRE) == N3_DJI_GRAP_MAGIC);
    if (!have_v && !have_g) return 0;

    if (have_v) {
        uint32_t vs = __atomic_load_n(&vshm->active_slot, __ATOMIC_ACQUIRE) & 1u;
        memcpy(&tmp, &vshm->slot[vs], sizeof tmp);
        n3_fs_sharpen_y_gentle(tmp.y, N3_DJI_TAP_W, N3_DJI_TAP_H);
        if (have_g) {
            uint32_t gs = __atomic_load_n(&gshm->active_slot, __ATOMIC_ACQUIRE) & 1u;
            n3_dji_tap_blend_grap0_yuv420(gshm->slot[gs], 0, &tmp);
        }
    } else {
        uint32_t gs = __atomic_load_n(&gshm->active_slot, __ATOMIC_ACQUIRE) & 1u;
        n3_dji_tap_blend_grap0_yuv420(gshm->slot[gs], 1, &tmp);
    }
    memcpy(y_out, tmp.y, N3_DJI_TAP_Y_SZ);
    memcpy(cb_out, tmp.cb, N3_DJI_TAP_C_SZ);
    memcpy(cr_out, tmp.cr, N3_DJI_TAP_C_SZ);
    return 1;
}

static int n3_fs_client_alive(n3_sock_t fd)
{
#ifndef _WIN32
    struct pollfd pfd = { .fd = fd, .events = POLLIN | POLLERR | POLLHUP };
#ifdef POLLRDHUP
    pfd.events |= POLLRDHUP;
#endif
    if (poll(&pfd, 1, 0) > 0) {
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL
#ifdef POLLRDHUP
                           | POLLRDHUP
#endif
                           ))
            return 0;
        if (pfd.revents & POLLIN) {
            char b;
            ssize_t r = recv(fd, &b, 1, MSG_PEEK | MSG_DONTWAIT);
            if (r == 0) return 0;
            if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) return 0;
        }
    }
#else
    (void)fd;
#endif
    return 1;
}

/* Burn 1920x1080 ui_list onto 1280x720 YUV420 via exact 3:2 resampling on active ui.area bands. */
static void n3_fs_burn_osd_yuv420(const ui_list *ui, uint8_t *y_plane, uint8_t *cb_plane, uint8_t *cr_plane)
{
    if (!ui || !ui->areas || !ui->count) return;
    uint8_t y1920[1920];
    uint8_t uv1920[1920];

    for (unsigned ry = 0; ry < FIELD_STREAM_H; ry += 2) {
        const unsigned disp_y0 = (ry * 3u) >> 1;
        const unsigned disp_y1 = disp_y0 + 3u;
        int active = 0;
        for (unsigned a = 0; a < ui->areas; a++) {
            if (disp_y1 >= ui->area[a].first * UI_SCALE && disp_y0 < ui->area[a].end * UI_SCALE) { active = 1; break; }
        }
        if (!active) continue;

        for (unsigned sub_row = 0; sub_row < 2; sub_row++) {
            unsigned cy = ry + sub_row;
            unsigned sy = (cy * 3u) >> 1;
            uint8_t *yd = y_plane + cy * FIELD_STREAM_W;
            for (unsigned g = 0; g < 640u; g++) {
                uint8_t v0 = yd[g * 2u], v1 = yd[g * 2u + 1u];
                y1920[g * 3u]      = v0;
                y1920[g * 3u + 1u] = (uint8_t)(((unsigned)v0 + (unsigned)v1 + 1u) >> 1);
                y1920[g * 3u + 2u] = v1;
            }
            ui_compose(y1920, (int)sy, 0, ui);
            for (unsigned g = 0; g < 640u; g++) {
                unsigned a = y1920[g * 3u], b = y1920[g * 3u + 1u], c = y1920[g * 3u + 2u];
                yd[g * 2u]      = (uint8_t)((a * 5u + b * 3u + 4u) >> 3);
                yd[g * 2u + 1u] = (uint8_t)((b * 3u + c * 5u + 4u) >> 3);
            }
        }

        uint8_t *cbd = cb_plane + (ry >> 1) * (FIELD_STREAM_W / 2);
        uint8_t *crd = cr_plane + (ry >> 1) * (FIELD_STREAM_W / 2);
        for (unsigned g = 0; g < 320u; g++) {
            uint8_t u0 = cbd[g * 2u], u1 = cbd[g * 2u + 1u];
            uint8_t v0 = crd[g * 2u], v1 = crd[g * 2u + 1u];
            unsigned o = g * 6u;
            uv1920[o]     = u0; uv1920[o + 1u] = v0;
            uv1920[o + 2u] = (uint8_t)(((unsigned)u0 + (unsigned)u1 + 1u) >> 1);
            uv1920[o + 3u] = (uint8_t)(((unsigned)v0 + (unsigned)v1 + 1u) >> 1);
            uv1920[o + 4u] = u1; uv1920[o + 5u] = v1;
        }
        ui_compose(uv1920, (int)((ry * 3u) & ~1u), 1, ui);
        for (unsigned g = 0; g < 320u; g++) {
            unsigned o = g * 6u;
            unsigned u0 = uv1920[o], v0 = uv1920[o + 1u];
            unsigned u1 = uv1920[o + 2u], v1 = uv1920[o + 3u];
            unsigned u2 = uv1920[o + 4u], v2 = uv1920[o + 5u];
            cbd[g * 2u]      = (uint8_t)((u0 * 5u + u1 * 3u + 4u) >> 3);
            cbd[g * 2u + 1u] = (uint8_t)((u1 * 3u + u2 * 5u + 4u) >> 3);
            crd[g * 2u]      = (uint8_t)((v0 * 5u + v1 * 3u + 4u) >> 3);
            crd[g * 2u + 1u] = (uint8_t)((v1 * 3u + v2 * 5u + 4u) >> 3);
        }
    }
}

/* Query remaining Goggles SD recording time (returns minutes + 1, or 0 if unavailable).
 * Assumes 12 Mbps 1080p60 DVR (~90 MB/min). Throttled by callers to every 5 s. */
static inline int n3_fs_sd_free_min_p1(void)
{
#ifndef _WIN32
    static const char *const k_paths[] = { "/storage/sdcard0", "/mnt/media_rw/sdcard0", "/sdcard" };
    struct statvfs sv;
    for (unsigned i = 0; i < 3u; i++) {
        if (statvfs(k_paths[i], &sv) == 0 && sv.f_blocks > 0 && sv.f_frsize > 0) {
            uint64_t avail_bytes = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize;
            uint64_t free_min = avail_bytes / (90ULL * 1024ULL * 1024ULL);
            if (free_min > 9999ULL) free_min = 9999ULL;
            return (int)free_min + 1;
        }
    }
#endif
    return 0;
}

static void n3_fs_write_status_file(const char *path, int active, int port, int clients,
                                    int watching, int usb_plugged, unsigned dhcp_acks,
                                    const char *ip, const char *vsrc, int aoa_conn, unsigned aoa_frames,
                                    int stream_kbps, int sd_free_p1)
{
    if (!path || !path[0]) return;
    char tmp[192], text[384];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int len = snprintf(text, sizeof text,
                       "active=%d\nport=%d\nclients=%d\nwatching=%d\nusb=%d\ndhcp_acks=%u\nip=%s\nsource=%s\naoa=%d\naoa_frames=%u\nkbps=%d\nsd_min=%d\n",
                       active, port, clients, watching, usb_plugged, dhcp_acks,
                       ip ? ip : "192.168.60.2", vsrc ? vsrc : "Standby", aoa_conn, aoa_frames,
                       stream_kbps, sd_free_p1 > 0 ? (sd_free_p1 - 1) : -1);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return;
#ifndef _WIN32
    (void)fchmod(fd, 0666);
#endif
    int ok = write(fd, text, (unsigned)len) == len;
    if (close(fd) == 0 && ok) (void)rename(tmp, path);
    else unlink(tmp);
}

#ifndef _WIN32
typedef struct {
    const n3_dji_tap_shm_t *shm;
    ino_t ino;
} n3_dji_tap_link;

typedef struct {
    const n3_dji_grap_shm_t *shm;
    ino_t ino;
} n3_dji_grap_link;

static void n3_fs_attach_dji_tap(const char *path, n3_dji_tap_link *lnk)
{
    if (!path || !path[0] || !lnk) return;
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < (off_t)sizeof(n3_dji_tap_shm_t)) return;
    if (lnk->shm && lnk->ino == st.st_ino) return;
    if (lnk->shm) {
        munmap((void *)lnk->shm, sizeof(n3_dji_tap_shm_t));
        lnk->shm = NULL;
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    void *p = mmap(NULL, sizeof(n3_dji_tap_shm_t), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (p != MAP_FAILED && p) {
        lnk->shm = (const n3_dji_tap_shm_t *)p;
        lnk->ino = st.st_ino;
    }
}

static void n3_fs_attach_dji_grap(const char *path, n3_dji_grap_link *lnk)
{
    if (!path || !path[0] || !lnk) return;
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < (off_t)sizeof(n3_dji_grap_shm_t)) return;
    if (lnk->shm && lnk->ino == st.st_ino) return;
    if (lnk->shm) {
        munmap((void *)lnk->shm, sizeof(n3_dji_grap_shm_t));
        lnk->shm = NULL;
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    void *p = mmap(NULL, sizeof(n3_dji_grap_shm_t), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (p != MAP_FAILED && p) {
        lnk->shm = (const n3_dji_grap_shm_t *)p;
        lnk->ino = st.st_ino;
    }
}
#endif

static int n3_field_stream_serve_ex(const n3_fs_options *opt,
                                    const sdr_shm3_t *injected_shm,
                                    const n3_dji_tap_shm_t *injected_dji_tap,
                                    volatile int *stop_flag)
{
#ifdef _WIN32
    WSADATA wsa;
    (void)WSAStartup(MAKEWORD(2, 2), &wsa);
#elif defined(__linux__)
    /* Background CFS isolation on Cores 1-2 (`nice +10`): protects Core 3 60 FPS display */
    cpu_set_t mask;
    CPU_ZERO(&mask);
    CPU_SET(1, &mask);
    CPU_SET(2, &mask);
    (void)sched_setaffinity(0, sizeof mask, &mask);
    struct sched_param sp = { .sched_priority = 0 };
    (void)sched_setscheduler(0, SCHED_OTHER, &sp);
    (void)setpriority(PRIO_PROCESS, 0, 10);
    signal(SIGPIPE, SIG_IGN);
#endif

    n3_sock_t lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd == N3_INVALID_SOCK) return 1;
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons((uint16_t)opt->port);
    if (bind(lfd, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(lfd, 8) < 0) {
        n3_sock_close(lfd);
        return 1;
    }
    (void)n3_sock_set_nonblock(lfd);

    /* Best-effort port 80 alias so http://view.local works directly without typing :8080 */
    n3_sock_t lfd80 = N3_INVALID_SOCK;
    if (opt->enable_plugplay_net && opt->port != 80) {
        n3_sock_t s80 = socket(AF_INET, SOCK_STREAM, 0);
        if (s80 != N3_INVALID_SOCK) {
            setsockopt(s80, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
            struct sockaddr_in sa80;
            memset(&sa80, 0, sizeof sa80);
            sa80.sin_family = AF_INET;
            sa80.sin_addr.s_addr = htonl(INADDR_ANY);
            sa80.sin_port = htons(80);
            if (bind(s80, (struct sockaddr *)&sa80, sizeof sa80) == 0 && listen(s80, 8) == 0) {
                (void)n3_sock_set_nonblock(s80);
                lfd80 = s80;
            } else {
                n3_sock_close(s80);
            }
        }
    }

    n3_dhcp_server dhcp = { .fd = N3_DHCP_BAD_SOCK };
    n3_mdns_server mdns = { .fd = N3_DHCP_BAD_SOCK };
    n3_aoa_link aoa;
    n3_aoa_init(&aoa);
    if (opt->enable_plugplay_net) {
        (void)n3_dhcp_start(&dhcp, 67, 68, "rndis0");
        (void)n3_mdns_start(&mdns, 5353, NULL);
    }

    n3_jpeg_ctx jctx;
    n3_jpeg_init(&jctx, opt->quality > 0 ? opt->quality : 92, 1);

    uint8_t *y_clean  = (uint8_t *)malloc(FIELD_STREAM_W * FIELD_STREAM_H);
    uint8_t *cb_clean = (uint8_t *)malloc((FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
    uint8_t *cr_clean = (uint8_t *)malloc((FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
    uint8_t *y_osd    = (uint8_t *)malloc(FIELD_STREAM_W * FIELD_STREAM_H);
    uint8_t *cb_osd   = (uint8_t *)malloc((FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
    uint8_t *cr_osd   = (uint8_t *)malloc((FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
    uint8_t *jpg_clean = (uint8_t *)malloc(FIELD_STREAM_JPEG_CAP);
    uint8_t *jpg_osd   = (uint8_t *)malloc(FIELD_STREAM_JPEG_CAP);
    if (!y_clean || !cb_clean || !cr_clean || !y_osd || !cb_osd || !cr_osd || !jpg_clean || !jpg_osd) {
        free(y_clean); free(cb_clean); free(cr_clean);
        free(y_osd); free(cb_osd); free(cr_osd);
        free(jpg_clean); free(jpg_osd);
        n3_dhcp_stop(&dhcp);
        n3_mdns_stop(&mdns);
        n3_sock_close(lfd80);
        n3_sock_close(lfd);
        return 1;
    }

    n3_fs_client clients[FIELD_STREAM_MAX_CLIENTS];
    for (int i = 0; i < FIELD_STREAM_MAX_CLIENTS; i++) {
        clients[i].fd = N3_INVALID_SOCK;
        clients[i].active = 0;
    }

    n3_osd_config osd_cfg;
    n3_osd_load_conf_file(&osd_cfg, opt->osd_conf_path);
    n3_custom_font_store font_store = {0};
    if (opt->font_path && n3_custom_font_load_file(&font_store, opt->font_path))
        ui_active_custom_font = &font_store.pack;

    struct stat osd_st = {0}, font_st = {0};
    if (opt->osd_conf_path) (void)stat(opt->osd_conf_path, &osd_st);
    if (opt->font_path) (void)stat(opt->font_path, &font_st);

#ifndef _WIN32
    shm_link slink = {0};
    n3_dji_tap_link dlink = {0};
    n3_dji_grap_link glink = {0};
    batt_state batt = {0};
#endif
    const sdr_shm3_t *shm = injected_shm;
    const n3_dji_tap_shm_t *dji_tap = injected_dji_tap;
    const n3_dji_grap_shm_t *dji_grap = NULL;
    int goggles_mv = 0, goggles_pct = -1;
    int sd_free_p1 = n3_fs_sd_free_min_p1();
    int live_kbps = 0;
    uint64_t kbps_bytes = 0, kbps_win_us = 0;
    char ch_name[8] = "R5";
    unsigned ch_mhz = 5806;
    int rssi_db = -90, hsync = 0;
    char live_ip[32] = "192.168.60.2";
    const char *video_source = "Standby";
    n3_fs_detect_ip(live_ip);

    uint64_t start_us = now_us();
    uint64_t next_meta_us = 0, next_frame_check_us = 0, warmup_until_us = 0;
    uint64_t next_status_write_us = 0, next_beacon_us = 0, next_batt_us = 0;
    (void)next_batt_us;
    int last_pub_clients = -1, last_pub_watching = -1, last_pub_usb = -1, last_pub_aoa = -1;
    uint32_t last_encoded_commit = 0xFFFFFFFFu;
    uint32_t prev_analog_seq = 0xFFFFFFFFu;
    uint64_t last_analog_change_us = 0;
    size_t jpg_clean_len = 0, jpg_osd_len = 0;
    int usb_plugged = n3_usb_rndis_plugged();
    int usb_host_net = 0;
    int aoa_connected = 0;
    int loops = 0;

    n3_fs_write_status_file(opt->out_status_path, 1, opt->port, 0, 0, usb_plugged, dhcp.acks_sent, live_ip, video_source, 0, 0u, 0, sd_free_p1);
    last_pub_clients = 0; last_pub_watching = 0; last_pub_usb = usb_plugged; last_pub_aoa = 0;
    next_status_write_us = start_us + 8000000ULL;

    while (!(stop_flag && *stop_flag)) {
        if (opt->max_loops > 0 && ++loops > opt->max_loops) break;
#ifndef _WIN32
        if (!injected_shm && !injected_dji_tap &&
            (access("/data/local/tmp/odji/no_menu", F_OK) == 0 ||
             access("/data/local/tmp/odji/vendor_txn", F_OK) == 0))
            break;
#endif
        uint64_t now = now_us();

        /* Poll non-blocking USB-C Plug & Play DHCP (rndis0 only, never on usb0 router!) + mDNS + USB-AOA/modeswitch */
        if (opt->enable_plugplay_net) {
            if (!usb_host_net) n3_dhcp_poll(&dhcp, 0);
            n3_mdns_poll(&mdns, 0);
            if (!injected_shm && !injected_dji_tap) {
                int was_aoa = aoa_connected;
                aoa_connected = n3_aoa_poll_connect(&aoa, now);
                if (aoa_connected != was_aoa) {
                    last_encoded_commit = 0xFFFFFFFFu;
                    next_meta_us = 0; /* immediately wake up DJI tap / status file */
                }
            }
        }

        /* Determine whether Analog SHM3 is actively producing fresh frames (< 650 ms) */
        int analog_live = 0;
        if (shm && shm->magic == 0x53484d33u) {
            uint32_t aseq = __atomic_load_n(&shm->commit_seq, __ATOMIC_ACQUIRE);
            if (aseq != prev_analog_seq) {
                prev_analog_seq = aseq;
                last_analog_change_us = now;
            }
            if (injected_shm || (last_analog_change_us && (now - last_analog_change_us) <= 650000ULL))
                analog_live = 1;
        }
        int dji_video_live = (!analog_live && dji_tap &&
                              __atomic_load_n(&dji_tap->magic, __ATOMIC_ACQUIRE) == N3_DJI_TAP_MAGIC &&
                              (injected_dji_tap || (dji_tap->ts_us && now >= dji_tap->ts_us && (now - dji_tap->ts_us) <= 1500000ULL)));
        int dji_grap_valid = (!analog_live && dji_grap &&
                              __atomic_load_n(&dji_grap->magic, __ATOMIC_ACQUIRE) == N3_DJI_GRAP_MAGIC &&
                              __atomic_load_n(&dji_grap->commit_seq, __ATOMIC_ACQUIRE) > 0u);
        int dji_live = dji_video_live || dji_grap_valid;

        if (analog_live) video_source = "5.8G Analog";
        else if (dji_video_live) video_source = (dji_tap->source_mode == N3_DJI_SRC_O4) ? "DJI O4 Digital" : "DJI Menu";
        else if (dji_grap_valid) video_source = "DJI Menu";
        else video_source = "DJI / Standby";

        /* 1. Periodic metadata, hot-reload of osd.conf / custom font, and status publish.
         * Low-power idle design: 2 Hz while streaming, <= 0.5 Hz with zero system.log reads when idle! */
        if (now >= next_meta_us) {
            int n_stream = aoa_connected ? 1 : 0;
            for (int i = 0; i < FIELD_STREAM_MAX_CLIENTS; i++)
                if (clients[i].active && clients[i].streaming) n_stream++;
            int watching = (n_stream > 0 || now < warmup_until_us) ? 1 : 0;
            next_meta_us = now + (watching ? 500000ULL : 2000000ULL);

            struct stat st;
            if (opt->osd_conf_path && stat(opt->osd_conf_path, &st) == 0 &&
                (st.st_mtime != osd_st.st_mtime || st.st_size != osd_st.st_size)) {
                osd_st = st;
                n3_osd_load_conf_file(&osd_cfg, opt->osd_conf_path);
                last_encoded_commit = 0xFFFFFFFFu;
                /* If user turned Stream screen OFF in either Goggles menu, shut down cleanly */
                if (!injected_shm && !injected_dji_tap && !osd_cfg.field_stream)
                    break;
            }
            if (watching) {
                if (opt->font_path) {
                    if (stat(opt->font_path, &st) == 0) {
                        if (st.st_mtime != font_st.st_mtime || st.st_size != font_st.st_size || !font_store.loaded) {
                            font_st = st;
                            if (n3_custom_font_load_file(&font_store, opt->font_path))
                                ui_active_custom_font = &font_store.pack;
                            last_encoded_commit = 0xFFFFFFFFu;
                        }
                    } else if (font_store.loaded) {
                        n3_custom_font_free(&font_store);
                        ui_active_custom_font = NULL;
                        last_encoded_commit = 0xFFFFFFFFu;
                    }
                }
                if (opt->status_path) {
                    char sbuf[1024];
                    if (conf_read(opt->status_path, sbuf) > 0) {
                        tuned_channel tc;
                        char tmp_nm[4];
                        if (status_tuned(sbuf, tmp_nm, &tc)) {
                            snprintf(ch_name, sizeof ch_name, "%s", tmp_nm);
                            if (tc.band >= 0 && tc.band < MENU_BANDS && tc.ch >= 0 && tc.ch < MENU_CHANNELS)
                                ch_mhz = k_ui_mhz[tc.band][tc.ch];
                        }
                        hsync = status_sync(sbuf);
                    }
                }
#ifndef _WIN32
                if (!injected_shm && opt->shm_path) {
                    if (shm_attach(opt->shm_path, &slink) > 0) shm = slink.shm;
                    else if (slink.shm) shm = slink.shm;
                }
                if (!injected_dji_tap && opt->dji_tap_path) {
                    n3_fs_attach_dji_tap(opt->dji_tap_path, &dlink);
                    dji_tap = dlink.shm;
                }
                if (!injected_dji_tap && opt->dji_grap_path) {
                    n3_fs_attach_dji_grap(opt->dji_grap_path, &glink);
                    dji_grap = glink.shm;
                }
                if (now >= next_batt_us) {
                    next_batt_us = now + 5000000ULL;
                    int lfd_log = open("/blackbox/system/system.log", O_RDONLY | O_CLOEXEC);
                    if (lfd_log >= 0) {
                        char ltail[4096];
                        off_t end = lseek(lfd_log, 0, SEEK_END);
                        if (end > 0) {
                            off_t off = end > 4000 ? end - 4000 : 0;
                            lseek(lfd_log, off, SEEK_SET);
                            ssize_t gn = read(lfd_log, ltail, sizeof ltail - 1);
                            if (gn > 0) {
                                ltail[gn] = '\0';
                                batt_feed(&batt, ltail, (size_t)gn, now);
                                goggles_mv = batt_mv(&batt, now);
                                goggles_pct = batt_pct(&batt, now);
                            }
                        }
                        close(lfd_log);
                    }
                    sd_free_p1 = n3_fs_sd_free_min_p1();
                }
#endif
                if (analog_live && shm) {
                    if (shm->freq_mhz) ch_mhz = shm->freq_mhz;
                    rssi_db = shm->signal_db;
                    hsync = (int)shm->hsync_score;
                }
            }
            usb_plugged = n3_usb_rndis_plugged();
            int is_usb_host = n3_fs_detect_ip(live_ip);
            usb_host_net = is_usb_host;
            n3_mdns_set_ip_str(&mdns, live_ip);
            if (opt->enable_plugplay_net && is_usb_host && now >= next_beacon_us) {
                n3_beacon_send(live_ip, opt->port);
                n3_mdns_announce(&mdns);
                next_beacon_us = now + 5000000ULL;
            }
            if (n_stream != last_pub_clients || watching != last_pub_watching ||
                usb_plugged != last_pub_usb || aoa_connected != last_pub_aoa || now >= next_status_write_us) {
                n3_fs_write_status_file(opt->out_status_path, 1, opt->port, n_stream, watching,
                                        usb_plugged, dhcp.acks_sent, live_ip, video_source,
                                        aoa_connected, aoa.frames_sent, live_kbps, sd_free_p1);
                last_pub_clients = n_stream;
                last_pub_watching = watching;
                last_pub_usb = usb_plugged;
                last_pub_aoa = aoa_connected;
                next_status_write_us = now + (watching ? 2000000ULL : 10000000ULL);
            }
        }

        /* 2. Accept any incoming HTTP connections (on primary :8080 and optional :80 alias) */
        for (;;) {
            struct sockaddr_in peer;
            socklen_t plen = sizeof peer;
            n3_sock_t cfd = accept(lfd, (struct sockaddr *)&peer, &plen);
            if (cfd == N3_INVALID_SOCK && lfd80 != N3_INVALID_SOCK) {
                plen = sizeof peer;
                cfd = accept(lfd80, (struct sockaddr *)&peer, &plen);
            }
            if (cfd == N3_INVALID_SOCK) break;
            setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
            (void)n3_sock_set_nonblock(cfd);

            char req[4096];
            int rlen = 0;
            for (int tries = 0; tries < 25 && rlen < (int)sizeof req - 1; tries++) {
#ifdef _WIN32
                int got = recv(cfd, req + rlen, (int)sizeof req - 1 - rlen, 0);
#else
                ssize_t got = recv(cfd, req + rlen, sizeof req - 1 - (size_t)rlen, MSG_DONTWAIT);
#endif
                if (got > 0) {
                    rlen += (int)got;
                    req[rlen] = '\0';
                    const char *hdr_end = strstr(req, "\r\n\r\n");
                    if (hdr_end) {
                        const char *cl = strstr(req, "Content-Length:");
                        if (!cl) cl = strstr(req, "content-length:");
                        int need_body = cl ? atoi(cl + 15) : 0;
                        int have_body = rlen - (int)(hdr_end + 4 - req);
                        if (need_body <= 0 || have_body >= need_body || need_body > 262144) break;
                    }
                } else {
                    n3_sleep_ms(4);
                }
            }
            req[rlen] = '\0';
            if (rlen <= 0) { n3_sock_close(cfd); continue; }

            char method[12] = "", target[256] = "";
            if (sscanf(req, "%11s %255s", method, target) != 2) { n3_sock_close(cfd); continue; }
            char *qmark = strchr(target, '?');
            const char *query = "";
            if (qmark) { *qmark = '\0'; query = qmark + 1; }
            const char *hdr_end = strstr(req, "\r\n\r\n");
            const char *body = hdr_end ? (hdr_end + 4) : "";
            size_t body_in_req = hdr_end ? (size_t)(rlen - (int)(body - req)) : 0;

            if (!strcmp(method, "GET") && (!strcmp(target, "/") || !strcmp(target, "/index.html"))) {
                /* Immediately arm dji_tap warmup so DJI O4 frames are flowing before /stream.mjpeg connects */
                warmup_until_us = now + 6000000ULL;
                n3_fs_write_status_file(opt->out_status_path, 1, opt->port, aoa_connected ? 1 : 0, 1,
                                        usb_plugged, dhcp.acks_sent, live_ip, video_source,
                                        aoa_connected, aoa.frames_sent, live_kbps, sd_free_p1);
                char hdr[256];
                size_t hlen = sizeof k_n3_field_webapp_html - 1;
                int n = snprintf(hdr, sizeof hdr,
                                 "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                                 "Cache-Control: no-store\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", hlen);
                (void)n3_fs_send_all(cfd, hdr, (size_t)n);
                (void)n3_fs_send_all(cfd, k_n3_field_webapp_html, hlen);
                n3_sock_close(cfd);
            } else if (!strcmp(method, "GET") && !strcmp(target, "/api/status")) {
                int n_stream = 0;
                for (int i = 0; i < FIELD_STREAM_MAX_CLIENTS; i++)
                    if (clients[i].active && clients[i].streaming) n_stream++;
                int mode_idx = osd_cfg.mode >= 0 && osd_cfg.mode < OSD_MODE_COUNT ? osd_cfg.mode : 1;
                int bp = osd_cfg.analog_boost >= 0 && osd_cfg.analog_boost < 4 ? osd_cfg.analog_boost : 0;
                char json[640], hdr[256];
                int jlen = snprintf(json, sizeof json,
                    "{\"video_source\":\"%s\",\"analog_live\":%s,\"dji_live\":%s,"
                    "\"channel\":\"%s\",\"mhz\":%u,\"rssi_db\":%d,\"hsync\":%d,"
                    "\"goggles_mv\":%d,\"batt_pct\":%d,\"sd_free_min\":%d,\"stream_kbps\":%d,\"osd_mode\":%d,\"osd_name\":\"%s\","
                    "\"boost_profile\":%d,\"boost_name\":\"%s\","
                    "\"callsign\":\"%s\",\"craft\":\"%s\",\"reticle\":%d,"
                    "\"clients\":%d,\"usb_plugged\":%s,\"ip\":\"%s\",\"port\":%d}",
                    video_source, analog_live ? "true" : "false", dji_live ? "true" : "false",
                    analog_live ? ch_name : (dji_live ? "O4" : ch_name),
                    analog_live ? ch_mhz : 0u,
                    analog_live ? rssi_db : 0, analog_live ? hsync : 100,
                    goggles_mv, goggles_pct >= 0 ? goggles_pct : n3_osd_batt_pct(goggles_mv),
                    sd_free_p1 > 0 ? (sd_free_p1 - 1) : -1, live_kbps, mode_idx, k_osd_mode_names[mode_idx],
                    bp, k_fs_boost_labels[bp],
                    osd_cfg.callsign, osd_cfg.craft, osd_cfg.reticle,
                    n_stream, usb_plugged ? "true" : "false", live_ip, opt->port);
                int n = snprintf(hdr, sizeof hdr,
                    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n"
                    "Cache-Control: no-store\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", jlen);
                (void)n3_fs_send_all(cfd, hdr, (size_t)n);
                (void)n3_fs_send_all(cfd, json, (size_t)jlen);
                n3_sock_close(cfd);
            } else if (!strcmp(method, "POST") && !strcmp(target, "/api/osd")) {
                char val[48];
                if (opt->osd_conf_path) {
                    if (n3_fs_query_param(body, "mode", val, sizeof val)) {
                        int m = atoi(val);
                        if (m >= 0 && m < OSD_MODE_COUNT) conf_set_int(opt->osd_conf_path, "mode", m);
                    }
                    if (n3_fs_query_param(body, "reticle", val, sizeof val)) {
                        int rt = atoi(val);
                        if (rt >= 0 && rt < OSD_RETICLE_COUNT) conf_set_int(opt->osd_conf_path, "reticle", rt);
                    }
                    if (n3_fs_query_param(body, "callsign", val, sizeof val))
                        n3_fs_conf_set_str(opt->osd_conf_path, "callsign", val);
                    if (n3_fs_query_param(body, "craft", val, sizeof val))
                        n3_fs_conf_set_str(opt->osd_conf_path, "craft", val);
                    n3_osd_load_conf_file(&osd_cfg, opt->osd_conf_path);
                    last_encoded_commit = 0xFFFFFFFFu;
                }
                static const char ok_resp[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: 11\r\nConnection: close\r\n\r\n{\"ok\":true}";
                (void)n3_fs_send_all(cfd, ok_resp, sizeof ok_resp - 1);
                n3_sock_close(cfd);
            } else if (!strcmp(method, "POST") && !strcmp(target, "/api/boost")) {
                char val[16];
                int ok_b = 0;
                if (opt->osd_conf_path && n3_fs_query_param(body, "profile", val, sizeof val)) {
                    int bp = atoi(val);
                    if (bp >= 0 && bp < 4) {
                        conf_set_int(opt->osd_conf_path, "analog_boost", bp);
                        osd_cfg.analog_boost = bp;
                        ok_b = 1;
                    }
                }
                const char *resp = ok_b
                    ? "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: 11\r\nConnection: close\r\n\r\n{\"ok\":true}"
                    : "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\nContent-Length: 12\r\nConnection: close\r\n\r\n{\"ok\":false}";
                (void)n3_fs_send_all(cfd, resp, strlen(resp));
                n3_sock_close(cfd);
            } else if (!strcmp(method, "POST") && !strcmp(target, "/api/font")) {
                const char *cl = strstr(req, "Content-Length:");
                if (!cl) cl = strstr(req, "content-length:");
                int total = cl ? atoi(cl + 15) : (int)body_in_req;
                int font_ok = 0;
                if (total >= (int)(N3FN_BASE_BYTES + 4u) && total <= 262144 && opt->font_path) {
                    uint8_t *fbuf = (uint8_t *)malloc((size_t)total);
                    if (fbuf) {
                        size_t copied = body_in_req < (size_t)total ? body_in_req : (size_t)total;
                        memcpy(fbuf, body, copied);
                        int tries = 0;
                        while (copied < (size_t)total && tries++ < 200) {
#ifdef _WIN32
                            int gn = recv(cfd, (char *)(fbuf + copied), (int)((size_t)total - copied), 0);
#else
                            ssize_t gn = recv(cfd, fbuf + copied, (size_t)total - copied, 0);
#endif
                            if (gn > 0) copied += (size_t)gn;
                            else n3_sleep_ms(5);
                        }
                        if (copied == (size_t)total && n3_custom_font_parse(&font_store, fbuf, copied)) {
                            char tmpf[192];
                            snprintf(tmpf, sizeof tmpf, "%s.tmp", opt->font_path);
                            FILE *fp = fopen(tmpf, "wb");
                            if (fp && fwrite(fbuf, 1, copied, fp) == copied && fclose(fp) == 0) {
                                remove(opt->font_path);
                                if (rename(tmpf, opt->font_path) == 0) {
                                    ui_active_custom_font = &font_store.pack;
                                    last_encoded_commit = 0xFFFFFFFFu;
                                    font_ok = 1;
                                }
                            } else if (fp) {
                                fclose(fp);
                            }
                        }
                        free(fbuf);
                    }
                }
                const char *resp = font_ok
                    ? "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: 11\r\nConnection: close\r\n\r\n{\"ok\":true}"
                    : "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\nContent-Length: 12\r\nConnection: close\r\n\r\n{\"ok\":false}";
                (void)n3_fs_send_all(cfd, resp, strlen(resp));
                n3_sock_close(cfd);
            } else if (!strcmp(method, "POST") && !strcmp(target, "/api/tune")) {
                char bstr[8] = "", cstr[8] = "";
                int tuned_ok = 0;
                if (n3_fs_query_param(body, "band", bstr, sizeof bstr) &&
                    n3_fs_query_param(body, "ch", cstr, sizeof cstr)) {
                    tuned_channel tc = grid_place((char[4]){ bstr[0], cstr[0], 0, 0 });
                    int ci = atoi(cstr) - 1;
                    if (tc.band >= 0 && tc.band < MENU_BANDS && ci >= 0 && ci < MENU_CHANNELS && opt->cmd_path) {
                        unsigned mhz = k_ui_mhz[tc.band][ci];
                        FILE *cf = fopen(opt->cmd_path, "ab");
                        if (cf) {
                            fprintf(cf, "set-mode analog band %c ch %d freq %u\n", bstr[0], ci + 1, mhz);
                            fclose(cf);
                            snprintf(ch_name, sizeof ch_name, "%c%d", bstr[0], ci + 1);
                            ch_mhz = mhz;
                            tuned_ok = 1;
                        }
                    }
                }
                const char *resp = tuned_ok
                    ? "HTTP/1.1 200 OK\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK"
                    : "HTTP/1.1 400 Bad Request\r\nContent-Length: 3\r\nConnection: close\r\n\r\nERR";
                (void)n3_fs_send_all(cfd, resp, strlen(resp));
                n3_sock_close(cfd);
            } else if (!strcmp(method, "POST") && !strcmp(target, "/api/scan")) {
                if (opt->cmd_path) {
                    FILE *cf = fopen(opt->cmd_path, "ab");
                    if (cf) { fprintf(cf, "search common\n"); fclose(cf); }
                }
                static const char ok_resp[] = "HTTP/1.1 200 OK\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK";
                (void)n3_fs_send_all(cfd, ok_resp, sizeof ok_resp - 1);
                n3_sock_close(cfd);
            } else if (!strcmp(method, "GET") && (!strcmp(target, "/frame.jpg") || !strcmp(target, "/stream.mjpeg"))) {
                char vbuf[16];
                int want_osd = opt->default_osd;
                int fps = opt->default_fps > 0 ? opt->default_fps : 30;
                if (n3_fs_query_param(query, "osd", vbuf, sizeof vbuf)) want_osd = atoi(vbuf) != 0;
                if (n3_fs_query_param(query, "fps", vbuf, sizeof vbuf)) {
                    int f = atoi(vbuf);
                    if (f >= 5 && f <= 60) fps = f;
                }

                if (!strcmp(target, "/frame.jpg")) {
                    warmup_until_us = now + 4000000ULL;
                    if (analog_live) {
                        n3_fs_extract_clean_yuv420(shm, y_clean, cb_clean, cr_clean);
                    } else if (!n3_fs_extract_dji_composite_yuv420(dji_tap, dji_video_live, dji_grap, dji_grap_valid,
                                                                   y_clean, cb_clean, cr_clean)) {
                        n3_fs_extract_clean_yuv420(NULL, y_clean, cb_clean, cr_clean);
                    }
                    const uint8_t *yp = y_clean, *cbp = cb_clean, *crp = cr_clean;
                    /* For DJI O4 Digital, native DJI OSD is already composited from GRAP0 unless Custom OSD >= 2 is active */
                    int burn_custom = want_osd && (analog_live ? (osd_cfg.mode != OSD_MODE_OFF) : (osd_cfg.mode >= OSD_MODE_CUSTOM));
                    if (burn_custom) {
                        memcpy(y_osd, y_clean, FIELD_STREAM_W * FIELD_STREAM_H);
                        memcpy(cb_osd, cb_clean, (FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
                        memcpy(cr_osd, cr_clean, (FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
                        n3_menu dummy_m = { .page = MP_CLOSED };
                        hud_view dummy_h = { .bars = analog_live ? (rssi_db >= -45 ? 4 : rssi_db >= -55 ? 3 : rssi_db >= -62 ? 2 : rssi_db >= -68 ? 1 : 0) : 4, .warn = WARN_NONE, .card = 0 };
                        ui_view uv = {
                            .menu = &dummy_m, .hud = &dummy_h,
                            .channel = analog_live ? ch_name : "O4",
                            .mhz = analog_live ? ch_mhz : 0u,
                            .db = analog_live ? rssi_db : -40,
                            .rec_s = -1, .batt_mv = goggles_mv, .batt_pct = goggles_pct, .status_line = 1,
                            .osd_mode = osd_cfg.mode, .flight_s = (int)((now - start_us) / 1000000ULL),
                            .phone_stream_on = 1, .phone_clients = 1,
                            .sd_free_min_p1 = sd_free_p1, .stream_kbps = live_kbps, .osd_cfg = &osd_cfg,
                            .value = { [SET_ANTENNA] = analog_live ? "Quad" : "O4" }
                        };
                        ui_list ulist;
                        ui_draw(&ulist, &uv);
                        n3_fs_burn_osd_yuv420(&ulist, y_osd, cb_osd, cr_osd);
                        yp = y_osd; cbp = cb_osd; crp = cr_osd;
                    }
                    size_t jlen = n3_jpeg_encode_yuv420(&jctx, yp, FIELD_STREAM_W, cbp, crp, FIELD_STREAM_W / 2,
                                                        FIELD_STREAM_W, FIELD_STREAM_H, jpg_osd, FIELD_STREAM_JPEG_CAP);
                    char hdr[256];
                    int n = snprintf(hdr, sizeof hdr,
                        "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nAccess-Control-Allow-Origin: *\r\n"
                        "Cache-Control: no-store\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", jlen);
                    (void)n3_fs_send_all(cfd, hdr, (size_t)n);
                    if (jlen) (void)n3_fs_send_all(cfd, jpg_osd, jlen);
                    n3_sock_close(cfd);
                } else {
                    int slot = -1;
                    for (int i = 0; i < FIELD_STREAM_MAX_CLIENTS; i++) {
                        if (!clients[i].active) { slot = i; break; }
                    }
                    if (slot < 0) {
                        n3_sock_close(clients[0].fd);
                        slot = 0;
                    }
                    static const char mjpeg_hdr[] =
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: multipart/x-mixed-replace; boundary=n3frame\r\n"
                        "Access-Control-Allow-Origin: *\r\n"
                        "Cache-Control: no-store, no-cache, must-revalidate, max-age=0\r\n"
                        "Pragma: no-cache\r\nConnection: close\r\n\r\n";
                    if (n3_fs_send_all(cfd, mjpeg_hdr, sizeof mjpeg_hdr - 1) == 0) {
                        (void)n3_sock_set_nonblock(cfd);
#ifndef _WIN32
                        (void)setsockopt(cfd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
#ifdef TCP_USER_TIMEOUT
                        unsigned uto = 3000u;
                        (void)setsockopt(cfd, IPPROTO_TCP, TCP_USER_TIMEOUT, &uto, sizeof uto);
#endif
#endif
                        clients[slot] = (n3_fs_client){
                            .fd = cfd, .active = 1, .streaming = 1,
                            .want_osd = want_osd, .max_fps = fps, .next_send_us = 0, .last_ok_us = now
                        };
                        last_encoded_commit = 0xFFFFFFFFu;
                        /* Immediately publish clients>=1 so DJI O4 dji_tap wakes up within 100 ms */
                        int n_stream = aoa_connected ? 1 : 0;
                        for (int i = 0; i < FIELD_STREAM_MAX_CLIENTS; i++)
                            if (clients[i].active && clients[i].streaming) n_stream++;
                        n3_fs_write_status_file(opt->out_status_path, 1, opt->port, n_stream, 1,
                                                usb_plugged, dhcp.acks_sent, live_ip, video_source,
                                                aoa_connected, aoa.frames_sent, live_kbps, sd_free_p1);
                    } else {
                        n3_sock_close(cfd);
                    }
                }
            } else {
                static const char nf[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nNot Found";
                (void)n3_fs_send_all(cfd, nf, sizeof nf - 1);
                n3_sock_close(cfd);
            }
        }

        /* 3. Broadcast latest MJPEG frame to active streaming clients + USB-AOA host link */
        int need_clean = 0, need_osd = 0, active_clients = 0;
        int osd_applicable = analog_live ? (osd_cfg.mode != OSD_MODE_OFF) : (osd_cfg.mode >= OSD_MODE_CUSTOM);
        for (int i = 0; i < FIELD_STREAM_MAX_CLIENTS; i++) {
            if (!clients[i].active) continue;
            if (!n3_fs_client_alive(clients[i].fd) ||
                (clients[i].last_ok_us && (now - clients[i].last_ok_us) > 5000000ULL)) {
                n3_sock_close(clients[i].fd);
                clients[i].fd = N3_INVALID_SOCK;
                clients[i].active = 0;
                continue;
            }
            active_clients++;
            if (now >= clients[i].next_send_us) {
                if (clients[i].want_osd && osd_applicable) need_osd = 1;
                else need_clean = 1;
            }
        }

        int aoa_want_frame = (aoa_connected && now >= aoa.next_send_us && now >= aoa.backoff_until_us);
        int aoa_use_osd = (opt->default_osd && osd_applicable);
        if (aoa_want_frame) {
            if (aoa_use_osd) need_osd = 1;
            else need_clean = 1;
        }

        if ((need_clean || need_osd) && now >= next_frame_check_us) {
            next_frame_check_us = now + 8000ULL;
            uint32_t cur_commit;
            if (analog_live && shm) {
                cur_commit = 0x40000000u ^ __atomic_load_n(&shm->commit_seq, __ATOMIC_ACQUIRE);
            } else if (dji_live) {
                uint32_t vseq = (dji_video_live && dji_tap) ? __atomic_load_n(&dji_tap->commit_seq, __ATOMIC_ACQUIRE) : 0u;
                uint32_t gseq = (dji_grap_valid && dji_grap) ? __atomic_load_n(&dji_grap->commit_seq, __ATOMIC_ACQUIRE) : 0u;
                cur_commit = 0x80000000u ^ (vseq * 2654435761u) ^ gseq;
            } else {
                cur_commit = (uint32_t)(now / 66000ULL);
            }

            if (cur_commit != last_encoded_commit || (need_clean && !jpg_clean_len) || (need_osd && !jpg_osd_len)) {
                if (analog_live) {
                    n3_fs_extract_clean_yuv420(shm, y_clean, cb_clean, cr_clean);
                } else if (!n3_fs_extract_dji_composite_yuv420(dji_tap, dji_video_live, dji_grap, dji_grap_valid,
                                                               y_clean, cb_clean, cr_clean)) {
                    n3_fs_extract_clean_yuv420(NULL, y_clean, cb_clean, cr_clean);
                }
                jpg_clean_len = jpg_osd_len = 0;
                if (need_clean) {
                    jpg_clean_len = n3_jpeg_encode_yuv420(&jctx, y_clean, FIELD_STREAM_W,
                                                          cb_clean, cr_clean, FIELD_STREAM_W / 2,
                                                          FIELD_STREAM_W, FIELD_STREAM_H,
                                                          jpg_clean, FIELD_STREAM_JPEG_CAP);
                }
                if (need_osd) {
                    memcpy(y_osd, y_clean, FIELD_STREAM_W * FIELD_STREAM_H);
                    memcpy(cb_osd, cb_clean, (FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
                    memcpy(cr_osd, cr_clean, (FIELD_STREAM_W / 2) * (FIELD_STREAM_H / 2));
                    n3_menu dummy_m = { .page = MP_CLOSED };
                    hud_view dummy_h = {
                        .bars = analog_live ? (rssi_db >= -45 ? 4 : rssi_db >= -55 ? 3 : rssi_db >= -62 ? 2 : rssi_db >= -68 ? 1 : 0) : 4,
                        .warn = analog_live ? ((!shm || hsync < 20) ? WARN_NO_SIGNAL : (hsync < 60 ? WARN_WEAK : WARN_NONE)) : WARN_NONE,
                        .card = 0
                    };
                    ui_view uv = {
                        .menu = &dummy_m, .hud = &dummy_h,
                        .channel = analog_live ? ch_name : "O4",
                        .mhz = analog_live ? ch_mhz : 0u,
                        .db = analog_live ? rssi_db : -40,
                        .rec_s = (analog_live && shm && (shm->hud_meta & (1u << 10))) ? (int)((shm->hud_meta >> 11) & 0x1fffu) : -1,
                        .batt_mv = goggles_mv, .batt_pct = goggles_pct, .status_line = 1,
                        .osd_mode = osd_cfg.mode, .flight_s = (int)((now - start_us) / 1000000ULL),
                        .phone_stream_on = 1, .phone_clients = active_clients,
                        .sd_free_min_p1 = sd_free_p1, .stream_kbps = live_kbps, .osd_cfg = &osd_cfg,
                        .value = { [SET_ANTENNA] = analog_live ? "Quad" : "O4" }
                    };
                    ui_list ulist;
                    ui_draw(&ulist, &uv);
                    n3_fs_burn_osd_yuv420(&ulist, y_osd, cb_osd, cr_osd);
                    jpg_osd_len = n3_jpeg_encode_yuv420(&jctx, y_osd, FIELD_STREAM_W,
                                                        cb_osd, cr_osd, FIELD_STREAM_W / 2,
                                                        FIELD_STREAM_W, FIELD_STREAM_H,
                                                        jpg_osd, FIELD_STREAM_JPEG_CAP);
                }
                last_encoded_commit = cur_commit;
            }

            for (int i = 0; i < FIELD_STREAM_MAX_CLIENTS; i++) {
                if (!clients[i].active || now < clients[i].next_send_us) continue;
                const int use_osd = clients[i].want_osd && osd_applicable;
                const uint8_t *jptr = use_osd ? jpg_osd : jpg_clean;
                const size_t jlen = use_osd ? jpg_osd_len : jpg_clean_len;
                if (!jlen) continue;
                char part_hdr[128];
                int phlen = snprintf(part_hdr, sizeof part_hdr,
                    "--n3frame\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n", jlen);
                if (n3_fs_send_all(clients[i].fd, part_hdr, (size_t)phlen) < 0 ||
                    n3_fs_send_all(clients[i].fd, jptr, jlen) < 0 ||
                    n3_fs_send_all(clients[i].fd, "\r\n", 2) < 0) {
                    n3_sock_close(clients[i].fd);
                    clients[i].fd = N3_INVALID_SOCK;
                    clients[i].active = 0;
                } else {
                    uint64_t step = 1000000ULL / (uint64_t)(clients[i].max_fps > 0 ? clients[i].max_fps : 30);
                    clients[i].next_send_us = now + step;
                    clients[i].last_ok_us = now;
                    kbps_bytes += (uint64_t)jlen;
                }
            }

            if (aoa_want_frame && aoa_connected) {
                const uint8_t *jptr = aoa_use_osd ? jpg_osd : jpg_clean;
                const size_t jlen = aoa_use_osd ? jpg_osd_len : jpg_clean_len;
                if (jlen) {
                    int sr = n3_aoa_send_payload(&aoa, jptr, jlen, N3_AOA_FLAG_JPEG, now);
                    if (sr < 0) {
                        aoa_connected = 0;
                        next_meta_us = 0;
                    } else if (sr > 0) {
                        uint64_t astep = 1000000ULL / 25ULL;
                        aoa.next_send_us = now + astep;
                        kbps_bytes += (uint64_t)jlen;
                    }
                }
            }
        }
        if (kbps_win_us == 0) kbps_win_us = now;
        if (now - kbps_win_us >= 1000000ULL) {
            uint64_t dt_ms = (now - kbps_win_us) / 1000ULL;
            live_kbps = dt_ms > 0 ? (int)((kbps_bytes * 8ULL) / dt_ms) : 0;
            kbps_bytes = 0;
            kbps_win_us = now;
        }

        if (aoa_connected && now >= aoa.next_status_us && now >= aoa.backoff_until_us) {
            int mode_idx = osd_cfg.mode >= 0 && osd_cfg.mode < OSD_MODE_COUNT ? osd_cfg.mode : 1;
            int bp = osd_cfg.analog_boost >= 0 && osd_cfg.analog_boost < 4 ? osd_cfg.analog_boost : 0;
            char sjson[512];
            int slen = snprintf(sjson, sizeof sjson,
                "{\"video_source\":\"%s\",\"analog_live\":%s,\"dji_live\":%s,"
                "\"channel\":\"%s\",\"mhz\":%u,\"rssi_db\":%d,"
                "\"goggles_mv\":%d,\"batt_pct\":%d,\"osd_mode\":%d,\"osd_name\":\"%s\","
                "\"boost_profile\":%d,\"aoa\":true,\"frames\":%u}",
                video_source, analog_live ? "true" : "false", dji_live ? "true" : "false",
                analog_live ? ch_name : (dji_live ? "O4" : ch_name),
                analog_live ? ch_mhz : 0u, analog_live ? rssi_db : 0,
                goggles_mv, n3_osd_batt_pct(goggles_mv), mode_idx, k_osd_mode_names[mode_idx],
                bp, aoa.frames_sent);
            if (slen > 0) {
                int sr = n3_aoa_send_payload(&aoa, (const uint8_t *)sjson, (size_t)slen, N3_AOA_FLAG_STATUS, now);
                if (sr < 0) {
                    aoa_connected = 0;
                    next_meta_us = 0;
                }
            }
            aoa.next_status_us = now + 1000000ULL;
        }

        if (active_clients || (aoa_connected && now >= aoa.backoff_until_us)) {
            n3_sleep_ms(6);
        } else if (aoa_connected) {
            n3_sleep_ms(40);
        } else if (opt->max_loops > 0 || now < warmup_until_us) {
            n3_sleep_ms(20);
        } else {
#ifndef _WIN32
            /* True 0.00% CPU deep idle sleep until an HTTP, DHCP, or mDNS packet arrives! */
            struct pollfd pfds[4];
            int np = 0;
            pfds[np++] = (struct pollfd){ .fd = lfd, .events = POLLIN };
            if (lfd80 != N3_INVALID_SOCK) pfds[np++] = (struct pollfd){ .fd = lfd80, .events = POLLIN };
            if (dhcp.fd != N3_DHCP_BAD_SOCK) pfds[np++] = (struct pollfd){ .fd = dhcp.fd, .events = POLLIN };
            if (mdns.fd != N3_DHCP_BAD_SOCK) pfds[np++] = (struct pollfd){ .fd = mdns.fd, .events = POLLIN };
            (void)poll(pfds, (nfds_t)np, 2000);
#else
            n3_sleep_ms(25);
#endif
        }
    }

    for (int i = 0; i < FIELD_STREAM_MAX_CLIENTS; i++) {
        if (clients[i].active) n3_sock_close(clients[i].fd);
    }
    n3_aoa_close(&aoa);
    n3_dhcp_stop(&dhcp);
    n3_mdns_stop(&mdns);
    n3_sock_close(lfd80);
    n3_sock_close(lfd);
#ifndef _WIN32
    if (dlink.shm) munmap((void *)dlink.shm, sizeof(n3_dji_tap_shm_t));
    if (glink.shm) munmap((void *)glink.shm, sizeof(n3_dji_grap_shm_t));
#endif
    n3_fs_write_status_file(opt->out_status_path, 0, opt->port, 0, 0, 0, dhcp.acks_sent, live_ip, "Stopped", 0, aoa.frames_sent, 0, sd_free_p1);
    n3_custom_font_free(&font_store);
    ui_active_custom_font = NULL;
    free(y_clean); free(cb_clean); free(cr_clean);
    free(y_osd); free(cb_osd); free(cr_osd);
    free(jpg_clean); free(jpg_osd);
    return 0;
}

static inline int n3_field_stream_serve(const n3_fs_options *opt, const sdr_shm3_t *injected_shm, volatile int *stop_flag)
{
    return n3_field_stream_serve_ex(opt, injected_shm, NULL, stop_flag);
}

/* SELinux-clean built-in BusyBox udhcpc callback (`udhcpc -s /vendor/odji_n3_analog_disp`).
 * Applies the DHCP-leased IP + netmask to usb0/eth0 directly via SIOCSIFADDR/SIOCSIFNETMASK
 * so zero executable scripts are ever needed on /data (`system_data_file` is noexec in start_dji_system). */
static int n3_udhcpc_hook_main(const char *ev)
{
    if (!ev || (strcmp(ev, "bound") != 0 && strcmp(ev, "renew") != 0))
        return 0;
#if !defined(_WIN32) && defined(SIOCSIFADDR)
    const char *iface = getenv("interface");
    const char *ip = getenv("ip");
    const char *mask = getenv("subnet");
    if (!iface || !iface[0] || !ip || !ip[0]) return 0;
    if (!mask || !mask[0]) mask = "255.255.255.0";

    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 1;

    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", iface);
    struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
    sin->sin_family = AF_INET;
    if (inet_aton(ip, &sin->sin_addr)) {
        (void)ioctl(s, SIOCSIFADDR, &ifr);
    }
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", iface);
    sin = (struct sockaddr_in *)&ifr.ifr_netmask;
    sin->sin_family = AF_INET;
    if (inet_aton(mask, &sin->sin_addr)) {
        (void)ioctl(s, SIOCSIFNETMASK, &ifr);
    }
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", iface);
    if (ioctl(s, SIOCGIFFLAGS, &ifr) == 0) {
        ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
        (void)ioctl(s, SIOCSIFFLAGS, &ifr);
    }
    close(s);
#endif
    return 0;
}

static int n3_field_stream_cli_main(int argc, char **argv)
{
#ifdef __linux__
    /* Rename comm and argv[0] immediately so upstream pgrep checks for
     * n3_analog_disp (MENU_IDLE_CHECK, ANALOG_LIVE_CHECK, uninstall) never
     * misidentify the standalone field-stream daemon as an active Analog session. */
    (void)prctl(PR_SET_NAME, "n3_field_srv", 0, 0, 0);
    if (argc > 0 && argv[0]) {
        size_t n0 = strlen(argv[0]);
        memset(argv[0], 0, n0);
        if (n0 >= 12) memcpy(argv[0], "n3_field_srv", 12);
        else if (n0 > 0) memcpy(argv[0], "n3_fs", n0 < 5 ? n0 : 5);
    }
#endif
    n3_fs_options opt = {
        .port = FIELD_STREAM_DEFAULT_PORT,
        .default_fps = 30,
        .default_osd = 1,
        .quality = 78,
        .shm_path = "/data/local/tmp/odji/sdr-shm.bin",
        .dji_tap_path = N3_DJI_TAP_PATH,
        .dji_grap_path = N3_DJI_GRAP_PATH,
        .cmd_path = "/data/local/tmp/odji/analog.cmd",
        .osd_conf_path = OSD_CONF_PATH,
        .font_path = OSD_CUSTOM_FONT_PATH,
        .status_path = "/data/local/tmp/odji/analog.status",
        .out_status_path = FIELD_STREAM_INFO_FILE,
        .enable_plugplay_net = 1,
        .max_loops = 0,
    };
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc) opt.port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) opt.default_fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--osd") && i + 1 < argc) opt.default_osd = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--quality") && i + 1 < argc) opt.quality = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shm") && i + 1 < argc) opt.shm_path = argv[++i];
        else if (!strcmp(argv[i], "--dji-tap") && i + 1 < argc) opt.dji_tap_path = argv[++i];
        else if (!strcmp(argv[i], "--cmd") && i + 1 < argc) opt.cmd_path = argv[++i];
        else if (!strcmp(argv[i], "--no-net")) opt.enable_plugplay_net = 0;
    }
    if (opt.port < 1025 || opt.port > 65535) opt.port = FIELD_STREAM_DEFAULT_PORT;
    if (opt.default_fps < 5 || opt.default_fps > 60) opt.default_fps = 30;
    return n3_field_stream_serve(&opt, NULL, NULL);
}

#endif /* N3_FIELD_STREAM_H */
