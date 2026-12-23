// SPDX-License-Identifier: GPL-3.0-or-later
package com.openn3display.field;

import android.Manifest;
import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.hardware.usb.UsbAccessory;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.Settings;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.FileInputStream;
import java.io.FileReader;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.HttpURLConnection;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.NetworkInterface;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.zip.CRC32;

/**
 * OpenN3 Field Companion for Motorola One (Android 10) + Built-in iPhone 16 Relay Server.
 *
 * Primary Mode (Zero-Tap Plug & Play USB-AOA):
 *   When DJI Goggles N3 are plugged into Motorola One over USB-C, Goggles N3 switch the phone
 *   into Android Open Accessory mode ("DJI" / "com.dji.logiclink") and stream CRC32-verified
 *   JPEG frames + telemetry JSON over 480 Mbps USB Bulk-OUT. This app:
 *     1. Auto-launches on USB-C plug-in (zero USB-Tethering needed!).
 *     2. Displays live DJI O4 Digital + DJI Menu + 5.8 GHz Analog fullscreen at 25 FPS (< 15 ms).
 *     3. Serves the offline Mobile WebPlayer + /stream.mjpeg + /frame.jpg + /api/status
 *        on http://<hotspot-ip>:8080 so an iPhone 16 Safari browser watches live simultaneously!
 *
 * Fallback Mode (HTTP / USB-Tethering):
 *   Automatically connects if a Goggles HTTP server is reachable over IP/Tethering.
 */
public class MainActivity extends Activity {

    private static final String ACTION_USB_PERMISSION = "com.openn3display.field.USB_PERMISSION";
    private static final String ACTION_USB_DEV_PERMISSION = "com.openn3display.field.USB_DEV_PERMISSION";
    private static final int REQ_CAMERA_PERM = 1001;
    private static final byte[] PKT_MAGIC = "N3F1PKT!".getBytes(StandardCharsets.US_ASCII);
    private static final int PKT_HDR_LEN = 28;
    private static final int PKT_CHUNK_MAX = 8100;
    private static final int PKT_MAX_FRAME = 768 * 1024;
    private static final int FLAG_JPEG = 0;
    private static final int FLAG_STATUS = 1;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private final AtomicBoolean running = new AtomicBoolean(true);
    private final ExecutorService proxyPool = Executors.newCachedThreadPool();

    private UsbManager usbManager;
    private LinearLayout topBar;
    private LinearLayout emptyPanel;
    private ImageView liveImageView;
    private WebView webView;
    private TextView statusText;
    private TextView relayText;
    private TextView diagText;

    // USB-AOA (Goggles N3) & USB-Host/UVC (Goggles Integra / Goggles 2 HaloOS) live state
    private final Object aoaOpenLock = new Object();
    private volatile ParcelFileDescriptor aoaPfd = null;
    private volatile boolean aoaConnected = false;
    private volatile boolean aoaPermissionAsked = false;
    private volatile boolean usbDevPermissionAsked = false;
    private volatile boolean cameraPermAsked = false;
    private IntegraUsbStreamer integraStreamer;
    private final AtomicLong aoaBytesRx = new AtomicLong(0);
    private final AtomicLong aoaFramesRx = new AtomicLong(0);
    private volatile long lastAoaFrameMs = 0;
    private volatile long integraFpsWindowStart = 0;
    private volatile int integraFpsFrames = 0;
    private volatile int measuredFps = 0;
    private volatile String activeTransportTag = "USB-AOA";

    // Shared latest JPEG + JSON status for Motorola UI and iPhone 16 HTTP/MJPEG clients
    private final Object frameLock = new Object();
    private volatile byte[] latestJpeg = null;
    private volatile long latestJpegSeq = 0;
    private volatile String latestStatusJson =
            "{\"video_source\":\"Standby\",\"channel\":\"--\",\"goggles_mv\":0,\"batt_pct\":0,\"aoa\":true}";
    private volatile String liveSourceLabel = "DJI / Analog";
    private volatile int liveBattPct = 0;
    private final AtomicBoolean decodeBusy = new AtomicBoolean(false);
    private final AtomicInteger httpViewers = new AtomicInteger(0);

    // Fallback HTTP/Tethering state
    private volatile String gogglesHost = null;
    private volatile int gogglesPort = 8080;
    private volatile String loadedUrl = null;
    private ServerSocket relayServer;
    private DatagramSocket beaconSock;

    private final BroadcastReceiver usbReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            String action = intent.getAction();
            if (ACTION_USB_PERMISSION.equals(action)) {
                aoaPermissionAsked = false;
                boolean granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false);
                UsbAccessory acc = intent.getParcelableExtra(UsbManager.EXTRA_ACCESSORY);
                if (granted && acc != null) {
                    openAoaAccessory(acc);
                } else {
                    updateStatusUi("USB-Zugriff abgelehnt - bitte 'Neu' tippen", "#FF5252");
                }
            } else if (ACTION_USB_DEV_PERMISSION.equals(action)) {
                usbDevPermissionAsked = false;
                boolean granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false);
                UsbDevice dev = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (granted && dev != null && integraStreamer != null) {
                    integraStreamer.startUsbDevice(dev);
                } else {
                    updateStatusUi("Integra USB-Zugriff abgelehnt - bitte 'Neu' tippen", "#FF5252");
                }
            } else if (UsbManager.ACTION_USB_ACCESSORY_ATTACHED.equals(action)) {
                UsbAccessory acc = intent.getParcelableExtra(UsbManager.EXTRA_ACCESSORY);
                if (acc != null) tryConnectAccessory(acc);
                else scanForUsbAccessory();
            } else if (UsbManager.ACTION_USB_ACCESSORY_DETACHED.equals(action)) {
                closeAoaAccessory();
            } else if (UsbManager.ACTION_USB_DEVICE_ATTACHED.equals(action)) {
                UsbDevice dev = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (dev != null && IntegraUsbStreamer.isDjiIntegraUsbDevice(dev)) {
                    tryConnectIntegraDevice(dev);
                } else {
                    scanForIntegraGoggles();
                }
            } else if (UsbManager.ACTION_USB_DEVICE_DETACHED.equals(action)) {
                UsbDevice dev = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (dev == null || IntegraUsbStreamer.isDjiIntegraUsbDevice(dev)) {
                    if (integraStreamer != null) integraStreamer.stop();
                }
            }
        }
    };

    private static final String IPHONE_WEBPLAYER_HTML =
            "<!DOCTYPE html><html lang=\"de\"><head><meta charset=\"utf-8\">"
            + "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no,viewport-fit=cover\">"
            + "<meta name=\"apple-mobile-web-app-capable\" content=\"yes\">"
            + "<title>OpenN3 Live (iPhone)</title><style>"
            + "*{box-sizing:border-box;margin:0;padding:0;-webkit-tap-highlight-color:transparent}"
            + "html,body{width:100%;height:100%;height:100dvh;background:#090c10;color:#e8edf2;font-family:-apple-system,BlinkMacSystemFont,sans-serif;overflow:hidden}"
            + "body{display:flex;flex-direction:column;padding-top:env(safe-area-inset-top,0px);padding-bottom:env(safe-area-inset-bottom,0px)}"
            + ".top{flex:0 0 auto;display:flex;align-items:center;justify-content:space-between;padding:6px 10px;background:#10151b;border-bottom:1px solid #222b35;gap:8px;overflow-x:auto;white-space:nowrap}"
            + ".brand{font-weight:700;font-size:13px;color:#f2c94c;display:flex;align-items:center;gap:6px;flex:0 0 auto}"
            + ".dot{width:8px;height:8px;border-radius:50%;background:#4cc38a;display:inline-block;box-shadow:0 0 8px #4cc38a}"
            + ".pills{display:flex;gap:5px;flex-wrap:nowrap;font-size:11px;flex:0 0 auto}"
            + ".pill{background:#1a222c;padding:3px 7px;border-radius:99px;border:1px solid #2a3441;font-variant-numeric:tabular-nums}"
            + ".pill b{color:#fff}.pill.mode b{color:#5ac8fa}"
            + ".stage{position:relative;flex:1 1 auto;min-height:0;width:100%;display:flex;align-items:center;justify-content:center;background:#000;overflow:hidden}"
            + "#vid{width:100%;height:100%;max-width:100%;max-height:100%;object-fit:contain;display:block;background:#000}"
            + "body.fs{padding:0;overflow:hidden}body.fs .top,body.fs .bar{display:none!important}"
            + "body.fs .stage{position:fixed;inset:0;width:100vw;height:100vh;height:100dvh;z-index:999}"
            + "body.fs #vid{position:fixed;top:50%;left:50%;width:100vw;height:100vh;height:100dvh;max-width:none;max-height:none;-webkit-transform:translate(-50%,-50%);transform:translate(-50%,-50%);object-fit:contain}"
            + "body.fs.rot90 #vid{width:100vh;width:100dvh;height:100vw;-webkit-transform:translate(-50%,-50%) rotate(90deg);transform:translate(-50%,-50%) rotate(90deg)}"
            + "body.fs.rot270 #vid{width:100vh;width:100dvh;height:100vw;-webkit-transform:translate(-50%,-50%) rotate(-90deg);transform:translate(-50%,-50%) rotate(-90deg)}"
            + ".fshud{display:none;position:fixed;right:calc(12px + env(safe-area-inset-right,0px));bottom:calc(14px + env(safe-area-inset-bottom,0px));z-index:1001;gap:8px;opacity:.92;transition:opacity .2s}"
            + "body.fs .fshud{display:flex}body.fs .fshud.hide{opacity:0;pointer-events:none}"
            + ".fshud button{background:rgba(16,21,27,.82);border:1px solid rgba(255,255,255,.25);padding:8px 14px;font-size:12px}"
            + ".bar{flex:0 0 auto;display:grid;grid-template-columns:repeat(3,1fr);gap:6px;padding:8px 10px;background:#10151b;border-top:1px solid #222b35}"
            + "button{background:#1d2530;color:#e8edf2;border:1px solid #313d4d;border-radius:8px;padding:8px 10px;font-size:12px;font-weight:600;min-height:36px;width:100%}"
            + "button.pri{background:#f2c94c;color:#11161c;border-color:#f2c94c}"
            + "</style></head><body>"
            + "<div class=\"top\"><div class=\"brand\"><span class=\"dot\" id=\"ldot\"></span>OpenN3 Live</div>"
            + "<div class=\"pills\">"
            + "<span class=\"pill mode\">Modus <b id=\"pmod\">--</b></span>"
            + "<span class=\"pill\">CH <b id=\"pch\">--</b></span>"
            + "<span class=\"pill\">Akku <b id=\"pbat\">--</b></span>"
            + "<span class=\"pill\">Link <b id=\"plink\">USB-AOA</b></span>"
            + "</div></div>"
            + "<div class=\"stage\" id=\"stg\" onclick=\"tapStage()\" ondblclick=\"flipRot()\"><img id=\"vid\" src=\"/stream.mjpeg\" alt=\"OpenN3 Live\"></div>"
            + "<div class=\"fshud\" id=\"fshud\">"
            + "<button onclick=\"event.stopPropagation();exitFull()\">Beenden</button></div>"
            + "<div class=\"bar\">"
            + "<button class=\"pri\" onclick=\"goFull()\">Vollbild</button>"
            + "<button onclick=\"reloadVid()\">Neu laden</button>"
            + "<button onclick=\"snap()\">Foto</button>"
            + "</div><script>"
            + "let rot=0,isFs=0,hudT=0,autoFs=0,sensOn=0,prefSide=90,tiltCand=0,tiltAt=0,lastTap=0;const vid=document.getElementById('vid'),fshud=document.getElementById('fshud');"
            + "function reloadVid(){vid.src='/stream.mjpeg?t='+Date.now();}"
            + "vid.onerror=()=>setTimeout(reloadVid,800);"
            + "document.addEventListener('visibilitychange',()=>{if(!document.hidden)reloadVid();});"
            + "window.addEventListener('pageshow',()=>reloadVid());"
            + "window.addEventListener('focus',()=>reloadVid());"
            + "window.addEventListener('online',()=>reloadVid());"
            + "function showFsHud(){fshud.classList.remove('hide');clearTimeout(hudT);hudT=setTimeout(()=>fshud.classList.add('hide'),3000);}"
            + "function isPort(){return window.innerHeight>window.innerWidth;}"
            + "function applyFs(){const p=isPort();const r=(isFs&&p)?rot:0;document.body.classList.toggle('fs',!!isFs);document.body.classList.toggle('rot90',r===90);document.body.classList.toggle('rot270',r===270);if(isFs)showFsHud();}"
            + "function flipRot(){if(!isFs||!isPort())return;prefSide=(prefSide===90)?270:90;rot=prefSide;applyFs();}"
            + "function tapStage(){enableTilt();const now=Date.now();if(isFs&&now-lastTap<320){lastTap=0;flipRot();return;}lastTap=now;if(!isFs)return;if(fshud.classList.contains('hide'))showFsHud();else fshud.classList.add('hide');}"
            + "function onMotion(e){const g=e.accelerationIncludingGravity;if(!g||g.x==null||g.y==null)return;if(!isPort()){rot=0;applyFs();return;}const ax=Math.abs(g.x),ay=Math.abs(g.y);let want=rot;if(ax>5.8&&ay<4.8)want=(g.x>0)?270:90;else if(ay>6.2&&ax<4.5)want=0;if(want!==tiltCand){tiltCand=want;tiltAt=Date.now();return;}if(Date.now()-tiltAt<220)return;if(want!==0){prefSide=want;if(!isFs){isFs=1;autoFs=1;}if(rot!==want){rot=want;applyFs();}}else if(autoFs){autoFs=0;isFs=0;rot=0;applyFs();}}"
            + "async function enableTilt(){if(sensOn)return;try{if(typeof DeviceMotionEvent!=='undefined'&&typeof DeviceMotionEvent.requestPermission==='function'){const st=await DeviceMotionEvent.requestPermission();if(st!=='granted')return;}if(typeof DeviceMotionEvent!=='undefined'){window.addEventListener('devicemotion',onMotion,true);sensOn=1;}}catch(e){}}"
            + "function onViewportOrient(){if(!isPort()){rot=0;if(!isFs){isFs=1;autoFs=1;}applyFs();}else if(autoFs&&!rot){autoFs=0;isFs=0;applyFs();}else{applyFs();}}"
            + "window.addEventListener('resize',onViewportOrient);window.addEventListener('orientationchange',()=>setTimeout(onViewportOrient,120));"
            + "async function goFull(){await enableTilt();isFs=isFs?0:1;autoFs=0;rot=(isFs&&isPort())?prefSide:0;applyFs();try{if(isFs){const el=document.documentElement;if(el.requestFullscreen)await el.requestFullscreen();else if(el.webkitRequestFullscreen)el.webkitRequestFullscreen();if(screen.orientation&&screen.orientation.lock)screen.orientation.lock('landscape').catch(()=>{});}else if(document.fullscreenElement)await document.exitFullscreen();}catch(e){}}"
            + "function exitFull(){isFs=0;autoFs=0;rot=0;applyFs();try{if(document.fullscreenElement)document.exitFullscreen();}catch(e){}try{if(screen.orientation&&screen.orientation.unlock)screen.orientation.unlock();}catch(e){}}"
            + "if(typeof DeviceMotionEvent!=='undefined'&&typeof DeviceMotionEvent.requestPermission!=='function'){window.addEventListener('devicemotion',onMotion,true);sensOn=1;}"
            + "function snap(){const a=document.createElement('a');a.download='N3_'+Date.now()+'.jpg';a.href='/frame.jpg?t='+Date.now();a.click();}"
            + "async function poll(){try{const r=await fetch('/api/status');const j=await r.json();"
            + "document.getElementById('ldot').style.background='#4cc38a';"
            + "document.getElementById('pmod').textContent=j.video_source||'DJI / Analog';"
            + "document.getElementById('pch').textContent=j.channel||'--';"
            + "document.getElementById('pbat').textContent=j.goggles_mv>0?(j.goggles_mv/1000).toFixed(1)+'V ('+j.batt_pct+'%)':'--';"
            + "document.getElementById('plink').textContent=(j.fps?j.fps+' FPS':'USB-AOA');"
            + "}catch(e){document.getElementById('ldot').style.background='#ff5252';}}"
            + "poll();setInterval(poll,1000);"
            + "</script></body></html>";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        usbManager = (UsbManager) getSystemService(Context.USB_SERVICE);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.parseColor("#090C10"));

        // Top bar (tap live video to hide/show for full-screen FPV)
        topBar = new LinearLayout(this);
        topBar.setOrientation(LinearLayout.HORIZONTAL);
        topBar.setGravity(Gravity.CENTER_VERTICAL);
        topBar.setBackgroundColor(Color.parseColor("#10151B"));
        int pad = dp(8);
        topBar.setPadding(pad, dp(6), pad, dp(6));

        LinearLayout infoCol = new LinearLayout(this);
        infoCol.setOrientation(LinearLayout.VERTICAL);
        topBar.addView(infoCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        statusText = new TextView(this);
        statusText.setText("Warte auf Goggles N3 oder Integra (HaloOS) per USB-C...");
        statusText.setTextColor(Color.parseColor("#F2C94C"));
        statusText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        infoCol.addView(statusText);

        relayText = new TextView(this);
        relayText.setText("iPhone 16 Relay: startet...");
        relayText.setTextColor(Color.parseColor("#5AC8FA"));
        relayText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        infoCol.addView(relayText);

        Button btnHotspot = makeBtn("Hotspot", "#1D2530", "#E8EDF2");
        btnHotspot.setOnClickListener(v -> openTetherSettings());
        topBar.addView(btnHotspot);

        Button btnReload = makeBtn("Neu", "#F2C94C", "#11161C");
        btnReload.setOnClickListener(v -> {
            aoaPermissionAsked = false;
            usbDevPermissionAsked = false;
            cameraPermAsked = false;
            loadedUrl = null;
            scanForUsbAccessory();
            scanForIntegraGoggles();
            if (!isDirectUsbActive() && gogglesHost != null) {
                loadGogglesStream(gogglesHost, gogglesPort);
            }
        });
        LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        rlp.leftMargin = dp(6);
        topBar.addView(btnReload, rlp);

        root.addView(topBar, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        // Waiting screen
        emptyPanel = new LinearLayout(this);
        emptyPanel.setOrientation(LinearLayout.VERTICAL);
        emptyPanel.setGravity(Gravity.CENTER);
        emptyPanel.setPadding(dp(24), dp(24), dp(24), dp(24));

        TextView guide = new TextView(this);
        guide.setTextColor(Color.parseColor("#E8EDF2"));
        guide.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        guide.setGravity(Gravity.CENTER);
        guide.setText(
                "OpenN3 Field Live (Goggles N3 + Integra / G2 HaloOS)\n\n"
                + "1. Goggles N3 ODER Goggles Integra (HaloOS) einfach per USB-C anstecken\n"
                + "   (N3: USB-AOA • Integra: HaloOS UVC oder Fast-USB Video)\n"
                + "2. Beim ersten Mal USB-/Kamera-Abfrage mit OK bestätigen\n"
                + "3. Live-Bild startet sofort auf dem Handy!\n\n"
                + "Für Zuschauer (iPhone / Android / Laptop):\n"
                + "WLAN-Hotspot am Handy einschalten, Freunde verbinden\n"
                + "und die blaue URL oben im Browser öffnen."
        );
        emptyPanel.addView(guide);

        diagText = new TextView(this);
        diagText.setTextColor(Color.parseColor("#9FB0BF"));
        diagText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        diagText.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams dlp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        dlp.topMargin = dp(14);
        emptyPanel.addView(diagText, dlp);

        Button bigHotspot = makeBtn("WLAN-Hotspot öffnen (für iPhone 16)", "#F2C94C", "#11161C");
        bigHotspot.setOnClickListener(v -> openTetherSettings());
        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        blp.topMargin = dp(18);
        emptyPanel.addView(bigHotspot, blp);

        root.addView(emptyPanel, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        // Native low-latency fullscreen ImageView for direct USB-AOA frames
        liveImageView = new ImageView(this);
        liveImageView.setBackgroundColor(Color.BLACK);
        liveImageView.setScaleType(ImageView.ScaleType.FIT_CENTER);
        liveImageView.setVisibility(View.GONE);
        liveImageView.setOnClickListener(v -> {
            topBar.setVisibility(topBar.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE);
        });
        root.addView(liveImageView, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        // Fallback WebView (used only if connected over HTTP/Tethering instead of USB-AOA)
        webView = new WebView(this);
        webView.setBackgroundColor(Color.BLACK);
        webView.setVisibility(View.GONE);
        WebSettings ws = webView.getSettings();
        ws.setJavaScriptEnabled(true);
        ws.setDomStorageEnabled(true);
        ws.setCacheMode(WebSettings.LOAD_NO_CACHE);
        ws.setMediaPlaybackRequiresUserGesture(false);
        webView.setWebViewClient(new WebViewClient());
        root.addView(webView, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        setContentView(root);

        integraStreamer = new IntegraUsbStreamer(this, usbManager, new IntegraUsbStreamer.Listener() {
            @Override
            public void onFrameJpeg(byte[] jpeg, String sourceLabel, String transportTag) {
                publishExternalJpegFrame(jpeg, sourceLabel, transportTag);
            }

            @Override
            public void onStatus(String message, String colorHex) {
                updateStatusUi(message, colorHex);
            }

            @Override
            public void onDisconnected() {
                ui.post(() -> {
                    if (!aoaConnected && gogglesHost == null) {
                        statusText.setText("Goggles getrennt - N3 oder Integra per USB-C verbinden");
                        statusText.setTextColor(Color.parseColor("#F2C94C"));
                        liveImageView.setVisibility(View.GONE);
                        emptyPanel.setVisibility(View.VISIBLE);
                        topBar.setVisibility(View.VISIBLE);
                    }
                });
            }
        });

        IntentFilter filter = new IntentFilter();
        filter.addAction(ACTION_USB_PERMISSION);
        filter.addAction(ACTION_USB_DEV_PERMISSION);
        filter.addAction(UsbManager.ACTION_USB_ACCESSORY_ATTACHED);
        filter.addAction(UsbManager.ACTION_USB_ACCESSORY_DETACHED);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        if (Build.VERSION.SDK_INT >= 33) {
            registerReceiver(usbReceiver, filter, Context.RECEIVER_EXPORTED);
        } else {
            registerReceiver(usbReceiver, filter);
        }

        handleUsbIntent(getIntent());
        startRelayServer();
        startBeaconListener();
        startMonitorLoop();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handleUsbIntent(intent);
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!isDirectUsbActive()) {
            scanForUsbAccessory();
            scanForIntegraGoggles();
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQ_CAMERA_PERM) {
            cameraPermAsked = false;
            if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
                scanForIntegraGoggles();
            } else {
                updateStatusUi("Kamera-Berechtigung für Integra UVC abgelehnt", "#FF5252");
            }
        }
    }

    private boolean isDirectUsbActive() {
        return aoaConnected || (integraStreamer != null && integraStreamer.isActive());
    }

    private void handleUsbIntent(Intent intent) {
        if (intent != null && UsbManager.ACTION_USB_ACCESSORY_ATTACHED.equals(intent.getAction())) {
            UsbAccessory acc = intent.getParcelableExtra(UsbManager.EXTRA_ACCESSORY);
            if (acc != null) {
                tryConnectAccessory(acc);
                return;
            }
        }
        if (intent != null && UsbManager.ACTION_USB_DEVICE_ATTACHED.equals(intent.getAction())) {
            UsbDevice dev = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
            if (dev != null && IntegraUsbStreamer.isDjiIntegraUsbDevice(dev)) {
                tryConnectIntegraDevice(dev);
                return;
            }
        }
        scanForUsbAccessory();
        scanForIntegraGoggles();
    }

    private void scanForIntegraGoggles() {
        if (isDirectUsbActive() || integraStreamer == null) return;
        // 1. Check if HaloOS Fast USB Video (0xFF/0x48/0x4F) is attached on USB Host
        if (usbManager != null) {
            HashMap<String, UsbDevice> devs = usbManager.getDeviceList();
            if (devs != null) {
                for (UsbDevice dev : devs.values()) {
                    if (IntegraUsbStreamer.isDjiIntegraUsbDevice(dev)
                            && IntegraUsbStreamer.hasHaloFastUsbInterface(dev)) {
                        tryConnectIntegraDevice(dev);
                        return;
                    }
                }
            }
        }
        // 2. Check Android Camera2 External UVC Camera (HaloOS default uvc,adb -> works for Isochronous + Bulk!)
        String extCamId = integraStreamer.findExternalUvcCameraId();
        if (extCamId != null) {
            if (checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
                if (integraStreamer.startExternalUvcCamera(extCamId)) return;
            } else if (!cameraPermAsked) {
                cameraPermAsked = true;
                updateStatusUi("Integra UVC erkannt - bitte Kamera-Zugriff erlauben...", "#F2C94C");
                ui.post(() -> requestPermissions(new String[]{Manifest.permission.CAMERA}, REQ_CAMERA_PERM));
                return;
            }
        }
        // 3. Fallback: USB Host UVC Bulk MJPEG on any attached DJI Integra / G2 device
        if (usbManager != null) {
            HashMap<String, UsbDevice> devs = usbManager.getDeviceList();
            if (devs != null) {
                for (UsbDevice dev : devs.values()) {
                    if (IntegraUsbStreamer.isDjiIntegraUsbDevice(dev)) {
                        tryConnectIntegraDevice(dev);
                        return;
                    }
                }
            }
        }
    }

    private void tryConnectIntegraDevice(UsbDevice dev) {
        if (usbManager == null || dev == null || isDirectUsbActive() || integraStreamer == null) return;
        // If it's a UVC device and Android Camera2 already exposes it as external camera, prefer Camera2!
        if (!IntegraUsbStreamer.hasHaloFastUsbInterface(dev)) {
            String extCamId = integraStreamer.findExternalUvcCameraId();
            if (extCamId != null) {
                if (checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
                    if (integraStreamer.startExternalUvcCamera(extCamId)) return;
                } else if (!cameraPermAsked) {
                    cameraPermAsked = true;
                    updateStatusUi("Integra UVC erkannt - bitte Kamera-Zugriff erlauben...", "#F2C94C");
                    ui.post(() -> requestPermissions(new String[]{Manifest.permission.CAMERA}, REQ_CAMERA_PERM));
                    return;
                }
            }
        }
        if (usbManager.hasPermission(dev)) {
            integraStreamer.startUsbDevice(dev);
        } else if (!usbDevPermissionAsked) {
            usbDevPermissionAsked = true;
            updateStatusUi("Bitte USB-Zugriff für DJI Goggles Integra erlauben...", "#F2C94C");
            Intent permIntent = new Intent(ACTION_USB_DEV_PERMISSION);
            permIntent.setPackage(getPackageName());
            int piFlags = Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;
            PendingIntent pi = PendingIntent.getBroadcast(this, 1, permIntent, piFlags);
            usbManager.requestPermission(dev, pi);
        }
    }

    private void publishExternalJpegFrame(byte[] jpeg, String sourceLabel, String transportTag) {
        synchronized (frameLock) {
            latestJpeg = jpeg;
            latestJpegSeq++;
            lastAoaFrameMs = System.currentTimeMillis();
            frameLock.notifyAll();
        }
        aoaBytesRx.addAndGet(jpeg.length);
        aoaFramesRx.incrementAndGet();
        liveSourceLabel = sourceLabel;
        activeTransportTag = transportTag;
        latestStatusJson = "{\"video_source\":\"" + sourceLabel + "\",\"channel\":\"" + transportTag
                + "\",\"goggles_mv\":0,\"batt_pct\":0,\"aoa\":true}";
        integraFpsFrames++;
        long nowMs = System.currentTimeMillis();
        if (integraFpsWindowStart == 0) integraFpsWindowStart = nowMs;
        if (nowMs - integraFpsWindowStart >= 1000) {
            measuredFps = (int) ((integraFpsFrames * 1000L) / Math.max(1L, nowMs - integraFpsWindowStart));
            integraFpsFrames = 0;
            integraFpsWindowStart = nowMs;
        }
        dispatchFrameToUi(jpeg);
    }

    private void scanForUsbAccessory() {
        if (usbManager == null || aoaConnected) return;
        UsbAccessory[] list = usbManager.getAccessoryList();
        if (list != null && list.length > 0) {
            tryConnectAccessory(list[0]);
        }
    }

    private void tryConnectAccessory(UsbAccessory acc) {
        if (usbManager == null || acc == null || aoaConnected) return;
        if (usbManager.hasPermission(acc)) {
            openAoaAccessory(acc);
        } else if (!aoaPermissionAsked) {
            aoaPermissionAsked = true;
            updateStatusUi("Bitte USB-Zugriff für Goggles N3 erlauben...", "#F2C94C");
            Intent permIntent = new Intent(ACTION_USB_PERMISSION);
            permIntent.setPackage(getPackageName());
            int piFlags = Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;
            PendingIntent pi = PendingIntent.getBroadcast(this, 0, permIntent, piFlags);
            usbManager.requestPermission(acc, pi);
        }
    }

    private void openAoaAccessory(UsbAccessory acc) {
        synchronized (aoaOpenLock) {
            if (aoaConnected) return;
            ParcelFileDescriptor pfd = usbManager.openAccessory(acc);
            if (pfd == null) {
                updateStatusUi("USB-AOA konnte nicht geöffnet werden - Kabel prüfen", "#FF5252");
                return;
            }
            aoaPfd = pfd;
            aoaConnected = true;
            aoaBytesRx.set(0);
            aoaFramesRx.set(0);
            updateStatusUi("USB-AOA verbunden - warte auf Goggles Video...", "#4CC38A");
            Thread reader = new Thread(() -> runAoaReader(pfd), "n3-aoa-rx");
            reader.setDaemon(true);
            reader.start();
        }
    }

    private void closeAoaAccessory() {
        synchronized (aoaOpenLock) {
            aoaConnected = false;
            aoaPermissionAsked = false;
            ParcelFileDescriptor pfd = aoaPfd;
            aoaPfd = null;
            if (pfd != null) {
                try { pfd.close(); } catch (Exception ignored) {}
            }
        }
        ui.post(() -> {
            if (gogglesHost == null) {
                statusText.setText("Goggles N3 getrennt - per USB-C verbinden");
                statusText.setTextColor(Color.parseColor("#F2C94C"));
                liveImageView.setVisibility(View.GONE);
                emptyPanel.setVisibility(View.VISIBLE);
                topBar.setVisibility(View.VISIBLE);
            }
        });
    }

    private boolean isAoaLive() {
        return isDirectUsbActive() || (latestJpeg != null && (System.currentTimeMillis() - lastAoaFrameMs) < 3500);
    }

    private void runAoaReader(ParcelFileDescriptor pfd) {
        byte[] usbBuf = new byte[16384];
        byte[] rxBuf = new byte[65536];
        int rxLen = 0;

        long curFrameId = -1;
        int curTotalLen = 0;
        int curChunkCnt = 0;
        int curFlags = 0;
        int curReceived = 0;
        byte[] frameAsm = new byte[PKT_MAX_FRAME];
        boolean[] chunkGot = new boolean[128];
        CRC32 crc32 = new CRC32();

        long fpsWindowStart = System.currentTimeMillis();
        int fpsFrames = 0;

        try (FileInputStream in = new FileInputStream(pfd.getFileDescriptor())) {
            while (running.get() && aoaConnected) {
                int n = in.read(usbBuf);
                if (n < 0) break;
                if (n == 0) continue;
                aoaBytesRx.addAndGet(n);

                // Append to sliding parse buffer
                if (rxLen + n > rxBuf.length) {
                    int drop = (rxLen + n) - rxBuf.length;
                    if (drop >= rxLen) {
                        rxLen = 0;
                    } else {
                        System.arraycopy(rxBuf, drop, rxBuf, 0, rxLen - drop);
                        rxLen -= drop;
                    }
                }
                int copy = Math.min(n, rxBuf.length - rxLen);
                System.arraycopy(usbBuf, 0, rxBuf, rxLen, copy);
                rxLen += copy;

                // Parse all complete packets from rxBuf
                int pos = 0;
                while (pos + PKT_HDR_LEN <= rxLen) {
                    if (!matchesMagic(rxBuf, pos)) {
                        pos++;
                        continue;
                    }
                    long frameId = getLe32(rxBuf, pos + 8);
                    int chunkIdx = getLe16(rxBuf, pos + 12);
                    int chunkCnt = getLe16(rxBuf, pos + 14);
                    int totalLen = (int) getLe32(rxBuf, pos + 16);
                    int chunkLen = getLe16(rxBuf, pos + 20);
                    int flags = getLe16(rxBuf, pos + 22);
                    long expectedCrc = getLe32(rxBuf, pos + 24);

                    if (chunkCnt < 1 || chunkCnt > 128 || chunkIdx >= chunkCnt
                            || totalLen <= 0 || totalLen > PKT_MAX_FRAME || chunkLen > PKT_CHUNK_MAX) {
                        pos++;
                        continue;
                    }
                    if (pos + PKT_HDR_LEN + chunkLen > rxLen) {
                        break; // wait for more bytes
                    }

                    crc32.reset();
                    crc32.update(rxBuf, pos + 8, 16);
                    crc32.update(rxBuf, pos + PKT_HDR_LEN, chunkLen);
                    if ((crc32.getValue() & 0xFFFFFFFFL) != expectedCrc) {
                        pos++;
                        continue;
                    }

                    // Valid packet!
                    int payloadOff = pos + PKT_HDR_LEN;
                    if (frameId != curFrameId) {
                        curFrameId = frameId;
                        curTotalLen = totalLen;
                        curChunkCnt = chunkCnt;
                        curFlags = flags;
                        curReceived = 0;
                        for (int i = 0; i < chunkCnt; i++) chunkGot[i] = false;
                    }
                    int dstOff = chunkIdx * PKT_CHUNK_MAX;
                    if (dstOff + chunkLen <= curTotalLen && !chunkGot[chunkIdx]) {
                        System.arraycopy(rxBuf, payloadOff, frameAsm, dstOff, chunkLen);
                        chunkGot[chunkIdx] = true;
                        curReceived++;
                    }
                    pos += PKT_HDR_LEN + chunkLen;

                    if (curReceived == curChunkCnt) {
                        if (curFlags == FLAG_JPEG && curTotalLen >= 4
                                && frameAsm[0] == (byte) 0xFF && frameAsm[1] == (byte) 0xD8) {
                            byte[] jpeg = new byte[curTotalLen];
                            System.arraycopy(frameAsm, 0, jpeg, 0, curTotalLen);
                            synchronized (frameLock) {
                                latestJpeg = jpeg;
                                latestJpegSeq++;
                                lastAoaFrameMs = System.currentTimeMillis();
                                frameLock.notifyAll();
                            }
                            aoaFramesRx.incrementAndGet();
                            fpsFrames++;
                            long nowMs = System.currentTimeMillis();
                            if (nowMs - fpsWindowStart >= 1000) {
                                measuredFps = (int) ((fpsFrames * 1000L) / Math.max(1L, nowMs - fpsWindowStart));
                                fpsFrames = 0;
                                fpsWindowStart = nowMs;
                            }
                            dispatchFrameToUi(jpeg);
                        } else if (curFlags == FLAG_STATUS) {
                            String json = new String(frameAsm, 0, curTotalLen, StandardCharsets.UTF_8);
                            latestStatusJson = json;
                            parseStatusSummary(json);
                        }
                        curFrameId = -1;
                    }
                }

                if (pos > 0) {
                    int rem = rxLen - pos;
                    if (rem > 0) System.arraycopy(rxBuf, pos, rxBuf, 0, rem);
                    rxLen = rem;
                }
            }
        } catch (Exception ignored) {
        } finally {
            closeAoaAccessory();
        }
    }

    private void dispatchFrameToUi(final byte[] jpeg) {
        if (!decodeBusy.compareAndSet(false, true)) return;
        proxyPool.execute(() -> {
            try {
                final Bitmap bmp = BitmapFactory.decodeByteArray(jpeg, 0, jpeg.length);
                if (bmp != null) {
                    ui.post(() -> {
                        if (emptyPanel.getVisibility() != View.GONE) emptyPanel.setVisibility(View.GONE);
                        if (webView.getVisibility() != View.GONE) webView.setVisibility(View.GONE);
                        if (liveImageView.getVisibility() != View.VISIBLE) liveImageView.setVisibility(View.VISIBLE);
                        liveImageView.setImageBitmap(bmp);
                    });
                }
            } catch (Exception ignored) {
            } finally {
                decodeBusy.set(false);
            }
        });
    }

    private void parseStatusSummary(String json) {
        String src = extractJsonString(json, "video_source");
        if (src != null && !src.isEmpty()) liveSourceLabel = src;
        int pct = extractJsonInt(json, "batt_pct");
        if (pct >= 0) liveBattPct = pct;
    }

    private static String extractJsonString(String json, String key) {
        String needle = "\"" + key + "\":\"";
        int s = json.indexOf(needle);
        if (s < 0) return null;
        s += needle.length();
        int e = json.indexOf('"', s);
        return e > s ? json.substring(s, e) : null;
    }

    private static int extractJsonInt(String json, String key) {
        String needle = "\"" + key + "\":";
        int s = json.indexOf(needle);
        if (s < 0) return -1;
        s += needle.length();
        int e = s;
        while (e < json.length() && (Character.isDigit(json.charAt(e)) || json.charAt(e) == '-')) e++;
        try {
            return Integer.parseInt(json.substring(s, e));
        } catch (Exception ex) {
            return -1;
        }
    }

    private static boolean matchesMagic(byte[] b, int off) {
        for (int i = 0; i < 8; i++) {
            if (b[off + i] != PKT_MAGIC[i]) return false;
        }
        return true;
    }

    private static int getLe16(byte[] b, int off) {
        return (b[off] & 0xFF) | ((b[off + 1] & 0xFF) << 8);
    }

    private static long getLe32(byte[] b, int off) {
        return (b[off] & 0xFFL)
                | ((b[off + 1] & 0xFFL) << 8)
                | ((b[off + 2] & 0xFFL) << 16)
                | ((b[off + 3] & 0xFFL) << 24);
    }

    private void updateStatusUi(final String text, final String colorHex) {
        ui.post(() -> {
            statusText.setText(text);
            statusText.setTextColor(Color.parseColor(colorHex));
        });
    }

    private Button makeBtn(String label, String bgHex, String fgHex) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setBackgroundColor(Color.parseColor(bgHex));
        b.setTextColor(Color.parseColor(fgHex));
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        b.setPadding(dp(10), dp(6), dp(10), dp(6));
        return b;
    }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private void openTetherSettings() {
        try {
            Intent intent = new Intent();
            intent.setComponent(new ComponentName("com.android.settings", "com.android.settings.TetherSettings"));
            startActivity(intent);
        } catch (Exception e) {
            try {
                startActivity(new Intent(Settings.ACTION_WIRELESS_SETTINGS));
            } catch (Exception e2) {
                try {
                    startActivity(new Intent(Settings.ACTION_SETTINGS));
                } catch (Exception ignored) {
                }
            }
        }
    }

    private void updateRelayBanner() {
        String wifiIp = findShareableLocalIp();
        int viewers = httpViewers.get();
        String vTag = viewers > 0 ? " (" + viewers + " aktiv)" : "";
        if (wifiIp != null) {
            relayText.setText("iPhone 16 Safari: http://" + wifiIp + ":8080" + vTag);
        } else {
            relayText.setText("iPhone 16: WLAN-Hotspot aktivieren -> :8080");
        }
    }

    private String findShareableLocalIp() {
        String fallback = null;
        try {
            Enumeration<NetworkInterface> nics = NetworkInterface.getNetworkInterfaces();
            while (nics != null && nics.hasMoreElements()) {
                NetworkInterface nic = nics.nextElement();
                if (!nic.isUp() || nic.isLoopback()) continue;
                String name = nic.getName();
                for (InetAddress addr : Collections.list(nic.getInetAddresses())) {
                    if (!(addr instanceof Inet4Address) || addr.isLoopbackAddress()) continue;
                    String ip = addr.getHostAddress();
                    if (ip == null || ip.equals(gogglesHost)) continue;
                    if (name.startsWith("ap") || name.startsWith("softap") || name.startsWith("wlan") || name.startsWith("swlan")) {
                        return ip;
                    }
                    if (!name.startsWith("rndis") && !name.startsWith("usb") && fallback == null) {
                        fallback = ip;
                    }
                }
            }
        } catch (Exception ignored) {
        }
        return fallback;
    }

    private void startMonitorLoop() {
        Thread t = new Thread(() -> {
            while (running.get()) {
                if (!isDirectUsbActive()) {
                    scanForUsbAccessory();
                    scanForIntegraGoggles();
                }
                final boolean liveDirect = isDirectUsbActive();
                final boolean liveIntegra = integraStreamer != null && integraStreamer.isActive();
                final long rxB = aoaBytesRx.get();
                final long rxF = aoaFramesRx.get();
                final int fps = measuredFps;
                final String src = liveSourceLabel;
                final String trTag = liveIntegra ? activeTransportTag : "USB-AOA";
                final int batt = liveBattPct;

                ui.post(() -> {
                    updateRelayBanner();
                    if (liveDirect) {
                        if (rxF > 0) {
                            String bStr = batt > 0 ? (" • " + batt + "%") : "";
                            statusText.setText("LIVE " + trTag + " • " + fps + " FPS • " + src + bStr);
                            statusText.setTextColor(Color.parseColor("#4CC38A"));
                        } else {
                            statusText.setText(trTag + " verbunden • warte auf Frames...");
                            statusText.setTextColor(Color.parseColor("#5AC8FA"));
                            diagText.setText(trTag + " aktiv | Empfangen: " + rxB + " B | Frames: " + rxF);
                        }
                    } else if (gogglesHost == null) {
                        diagText.setText("Status: Warte auf Goggles N3 oder Integra (HaloOS) per USB-C");
                    }
                });

                // HTTP/Tethering fallback only when neither USB-AOA nor Integra USB is active
                if (!liveDirect) {
                    if (gogglesHost == null || !checkGogglesApi(gogglesHost, gogglesPort)) {
                        if (gogglesHost != null) {
                            gogglesHost = null;
                            updateStatusUi("Warte auf Goggles N3 oder Integra (HaloOS) per USB-C...", "#F2C94C");
                        }
                        probeHttpFallback();
                    }
                }

                try {
                    Thread.sleep(liveDirect ? 1000 : 1500);
                } catch (InterruptedException ignored) {
                    break;
                }
            }
        }, "n3-monitor");
        t.setDaemon(true);
        t.start();
    }

    // ---- Built-in HTTP + MJPEG Server (0.0.0.0:8080) for iPhone 16 Safari ----

    private void startRelayServer() {
        Thread t = new Thread(() -> {
            try {
                relayServer = new ServerSocket();
                relayServer.setReuseAddress(true);
                relayServer.bind(new InetSocketAddress(8080));
                while (running.get()) {
                    Socket client = relayServer.accept();
                    proxyPool.execute(() -> handleRelayClient(client));
                }
            } catch (Exception ignored) {
            }
        }, "n3-relay-http");
        t.setDaemon(true);
        t.start();
    }

    private void handleRelayClient(Socket client) {
        try {
            client.setTcpNoDelay(true);
            client.setSoTimeout(3000);
            if (!isAoaLive() && gogglesHost != null) {
                proxyTcpToGoggles(client, gogglesHost, gogglesPort);
                return;
            }

            InputStream in = client.getInputStream();
            OutputStream out = client.getOutputStream();
            byte[] reqBuf = new byte[2048];
            int rlen = in.read(reqBuf);
            if (rlen <= 0) {
                client.close();
                return;
            }
            String reqLine = new String(reqBuf, 0, rlen, StandardCharsets.US_ASCII);
            int nl = reqLine.indexOf("\r\n");
            if (nl > 0) reqLine = reqLine.substring(0, nl);
            String[] parts = reqLine.split("\\s+");
            String path = parts.length >= 2 ? parts[1] : "/";
            int qm = path.indexOf('?');
            if (qm >= 0) path = path.substring(0, qm);

            if ("/stream.mjpeg".equals(path)) {
                serveAoaMjpegStream(client, out);
                return;
            }
            if ("/frame.jpg".equals(path)) {
                byte[] jpg = latestJpeg;
                if (jpg != null) {
                    String hdr = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nCache-Control: no-store\r\nContent-Length: "
                            + jpg.length + "\r\nConnection: close\r\n\r\n";
                    out.write(hdr.getBytes(StandardCharsets.US_ASCII));
                    out.write(jpg);
                    out.flush();
                } else {
                    sendSimpleResponse(out, "503 Service Unavailable", "text/plain", "No frame yet");
                }
                client.close();
                return;
            }
            if ("/api/status".equals(path)) {
                String base = latestStatusJson;
                if (base.endsWith("}")) {
                    base = base.substring(0, base.length() - 1) + ",\"fps\":" + measuredFps
                            + ",\"aoa_connected\":" + (aoaConnected ? "true" : "false") + "}";
                }
                sendSimpleResponse(out, "200 OK", "application/json", base);
                client.close();
                return;
            }

            if (isAoaLive()) {
                sendSimpleResponse(out, "200 OK", "text/html; charset=utf-8", IPHONE_WEBPLAYER_HTML);
            } else {
                String waitHtml = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
                        + "<meta name='viewport' content='width=device-width,initial-scale=1'></head>"
                        + "<body style='background:#090c10;color:#e8edf2;font-family:-apple-system,sans-serif;text-align:center;padding:40px'>"
                        + "<h2 style='color:#f2c94c'>OpenN3 + Integra Relay bereit</h2>"
                        + "<p style='margin-top:12px'>Bitte Goggles N3 oder Goggles Integra (HaloOS) per USB-C am Android-Handy anschliessen.</p>"
                        + "<p style='margin-top:8px;color:#9fb0bf;font-size:13px'>Sobald die Brille verbunden ist, startet der Live-Stream hier automatisch.</p>"
                        + "<script>setTimeout(()=>location.reload(),1500)</script></body></html>";
                sendSimpleResponse(out, "200 OK", "text/html; charset=utf-8", waitHtml);
            }
            client.close();
        } catch (Exception ignored) {
            try { client.close(); } catch (Exception ignored2) {}
        }
    }

    private void serveAoaMjpegStream(Socket client, OutputStream out) {
        httpViewers.incrementAndGet();
        try {
            client.setSoTimeout(0);
            String hdr = "HTTP/1.1 200 OK\r\n"
                    + "Content-Type: multipart/x-mixed-replace; boundary=n3frame\r\n"
                    + "Cache-Control: no-store, no-cache, must-revalidate, max-age=0\r\n"
                    + "Pragma: no-cache\r\nConnection: close\r\n\r\n";
            out.write(hdr.getBytes(StandardCharsets.US_ASCII));
            out.flush();

            long sentSeq = -1;
            while (running.get()) {
                byte[] frame;
                long seq;
                synchronized (frameLock) {
                    if (latestJpegSeq == sentSeq || latestJpeg == null) {
                        try { frameLock.wait(1000); } catch (InterruptedException ignored) { break; }
                    }
                    frame = latestJpeg;
                    seq = latestJpegSeq;
                }
                if (frame == null) {
                    if (!isDirectUsbActive()) break;
                    continue;
                }
                if (seq == sentSeq) continue;
                sentSeq = seq;
                String partHdr = "--n3frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                        + frame.length + "\r\n\r\n";
                out.write(partHdr.getBytes(StandardCharsets.US_ASCII));
                out.write(frame);
                out.write("\r\n".getBytes(StandardCharsets.US_ASCII));
                out.flush();
            }
        } catch (Exception ignored) {
        } finally {
            httpViewers.decrementAndGet();
            try { client.close(); } catch (Exception ignored) {}
        }
    }

    private static void sendSimpleResponse(OutputStream out, String status, String contentType, String body) throws Exception {
        byte[] bytes = body.getBytes(StandardCharsets.UTF_8);
        String hdr = "HTTP/1.1 " + status + "\r\nContent-Type: " + contentType
                + "\r\nAccess-Control-Allow-Origin: *\r\nCache-Control: no-store\r\nContent-Length: "
                + bytes.length + "\r\nConnection: close\r\n\r\n";
        out.write(hdr.getBytes(StandardCharsets.US_ASCII));
        out.write(bytes);
        out.flush();
    }

    // ---- Fallback HTTP / Tethering Discovery & Proxy ----

    private void loadGogglesStream(String host, int port) {
        final String url = "http://" + host + ":" + port + "/";
        gogglesHost = host;
        gogglesPort = port;
        ui.post(() -> {
            if (aoaConnected) return;
            statusText.setText("Goggles verbunden (HTTP): " + host + ":" + port);
            statusText.setTextColor(Color.parseColor("#4CC38A"));
            updateRelayBanner();
            if (!url.equals(loadedUrl)) {
                loadedUrl = url;
                emptyPanel.setVisibility(View.GONE);
                liveImageView.setVisibility(View.GONE);
                webView.setVisibility(View.VISIBLE);
                webView.loadUrl(url);
            }
        });
    }

    private void startBeaconListener() {
        Thread t = new Thread(() -> {
            try {
                beaconSock = new DatagramSocket(8081);
                beaconSock.setReuseAddress(true);
                beaconSock.setSoTimeout(1500);
                byte[] buf = new byte[256];
                while (running.get()) {
                    try {
                        DatagramPacket pkt = new DatagramPacket(buf, buf.length);
                        beaconSock.receive(pkt);
                        if (aoaConnected) continue;
                        String msg = new String(pkt.getData(), 0, pkt.getLength()).trim();
                        if (msg.startsWith("N3LIVE ")) {
                            String[] parts = msg.split("\\s+");
                            String ip = parts.length >= 2 ? parts[1] : pkt.getAddress().getHostAddress();
                            int port = parts.length >= 3 ? Integer.parseInt(parts[2]) : 8080;
                            if (checkGogglesApi(ip, port)) {
                                loadGogglesStream(ip, port);
                            }
                        }
                    } catch (Exception ignored) {
                    }
                }
            } catch (Exception ignored) {
            }
        }, "n3-beacon");
        t.setDaemon(true);
        t.start();
    }

    private void probeHttpFallback() {
        Set<String> candidates = new LinkedHashSet<>();
        candidates.add("192.168.60.2");
        try (BufferedReader br = new BufferedReader(new FileReader("/proc/net/arp"))) {
            String line;
            while ((line = br.readLine()) != null) {
                String[] f = line.trim().split("\\s+");
                if (f.length >= 6 && f[0].matches("\\d+\\.\\d+\\.\\d+\\.\\d+")) {
                    if (f[5].startsWith("rndis") || f[5].startsWith("usb") || f[5].startsWith("eth")) {
                        candidates.add(f[0]);
                    }
                }
            }
        } catch (Exception ignored) {
        }
        for (String ip : candidates) {
            if (aoaConnected) return;
            if (checkGogglesApi(ip, 8080)) {
                loadGogglesStream(ip, 8080);
                return;
            }
        }
    }

    private boolean checkGogglesApi(String host, int port) {
        HttpURLConnection conn = null;
        try {
            conn = (HttpURLConnection) new URL("http://" + host + ":" + port + "/api/status").openConnection();
            conn.setConnectTimeout(350);
            conn.setReadTimeout(350);
            if (conn.getResponseCode() != 200) return false;
            try (InputStream in = conn.getInputStream()) {
                byte[] b = new byte[256];
                int n = in.read(b);
                if (n <= 0) return false;
                String s = new String(b, 0, n);
                return s.contains("video_source") || s.contains("goggles_mv");
            }
        } catch (Exception e) {
            return false;
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    private void proxyTcpToGoggles(Socket client, String target, int port) {
        try (Socket upstream = new Socket()) {
            upstream.setTcpNoDelay(true);
            upstream.connect(new InetSocketAddress(target, port), 1500);
            Thread c2u = new Thread(() -> pipe(client, upstream));
            c2u.setDaemon(true);
            c2u.start();
            pipe(upstream, client);
        } catch (Exception ignored) {
        } finally {
            try { client.close(); } catch (Exception ignored) {}
        }
    }

    private void pipe(Socket src, Socket dst) {
        byte[] buf = new byte[16384];
        try {
            InputStream in = src.getInputStream();
            OutputStream out = dst.getOutputStream();
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
                out.flush();
            }
        } catch (Exception ignored) {
        } finally {
            try { dst.shutdownOutput(); } catch (Exception ignored) {}
        }
    }

    @Override
    protected void onDestroy() {
        running.set(false);
        try { unregisterReceiver(usbReceiver); } catch (Exception ignored) {}
        closeAoaAccessory();
        if (integraStreamer != null) integraStreamer.stop();
        try { if (beaconSock != null) beaconSock.close(); } catch (Exception ignored) {}
        try { if (relayServer != null) relayServer.close(); } catch (Exception ignored) {}
        proxyPool.shutdownNow();
        super.onDestroy();
    }
}
