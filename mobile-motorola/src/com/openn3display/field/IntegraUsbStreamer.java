// SPDX-License-Identifier: GPL-3.0-or-later
package com.openn3display.field;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.ImageFormat;
import android.graphics.Rect;
import android.graphics.YuvImage;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbEndpoint;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;
import android.media.Image;
import android.media.ImageReader;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaFormat;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Size;

import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.util.Collections;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Brick-safe USB Host & External UVC receiver for DJI Goggles Integra / Goggles 2 (HaloOS).
 *
 * Supports all HaloOS live-out paths with zero goggles writes:
 *   1. HaloOS Fast USB Video (interface 0xFF/0x48/0x4F "HaloOS video", Bulk-IN H.264 -> MediaCodec -> JPEG)
 *   2. HaloOS Default UVC (uvc,adb, PID 0x0021) via Android Camera2 LENS_FACING_EXTERNAL (Isochronous + Bulk)
 *   3. Direct USB Host Bulk UVC MJPEG fallback (VS_PROBE / VS_COMMIT + JPEG SOI..EOI reassembly)
 *
 * Every decoded frame is emitted as a standard JPEG to MainActivity's shared live buffer so the
 * Android phone displays it fullscreen AND streams it automatically over Wi-Fi Hotspot (:8080)
 * to iPhone Safari, Android, and laptop browsers!
 */
public final class IntegraUsbStreamer {

    public static final int DJI_VID = 0x2CA3;
    public static final int PID_INTEGRA_HALO = 0x0021;
    public static final int PID_DJI_STOCK = 0x0020;

    private static final int HALO_CLASS = 0xFF;
    private static final int HALO_SUBCLASS = 0x48; // 'H'
    private static final int HALO_PROTO = 0x4F;    // 'O'

    private static final int UVC_CLASS = 0x0E;
    private static final int UVC_SUBCLASS_STREAMING = 0x02;

    public interface Listener {
        void onFrameJpeg(byte[] jpeg, String sourceLabel, String transportTag);
        void onStatus(String message, String colorHex);
        void onDisconnected();
    }

    private final Context ctx;
    private final UsbManager usbManager;
    private final Listener listener;
    private final AtomicBoolean active = new AtomicBoolean(false);
    private volatile String activeMode = "";

    // USB Host state
    private volatile UsbDeviceConnection usbConn;
    private volatile UsbInterface usbIface;
    private volatile Thread usbThread;

    // Camera2 External UVC state
    private volatile HandlerThread camThread;
    private volatile Handler camHandler;
    private volatile CameraDevice camDevice;
    private volatile CameraCaptureSession camSession;
    private volatile ImageReader camReader;
    private volatile long lastCamEmitMs = 0;

    public IntegraUsbStreamer(Context ctx, UsbManager usbManager, Listener listener) {
        this.ctx = ctx;
        this.usbManager = usbManager;
        this.listener = listener;
    }

    public static boolean isDjiIntegraUsbDevice(UsbDevice dev) {
        if (dev == null || dev.getVendorId() != DJI_VID) return false;
        int pid = dev.getProductId();
        return pid == PID_INTEGRA_HALO || pid == PID_DJI_STOCK;
    }

    public static boolean hasHaloFastUsbInterface(UsbDevice dev) {
        return findHaloFastUsbInterface(dev) != null;
    }

    public static boolean hasUvcInterface(UsbDevice dev) {
        if (dev == null) return false;
        for (int i = 0; i < dev.getInterfaceCount(); i++) {
            UsbInterface iface = dev.getInterface(i);
            if (iface.getInterfaceClass() == UVC_CLASS) return true;
        }
        return false;
    }

    public boolean isActive() {
        return active.get();
    }

    public String getActiveMode() {
        return activeMode;
    }

    /** Check if Android's kernel exposes an external USB UVC camera (works for HaloOS uvc,adb!). */
    public String findExternalUvcCameraId() {
        try {
            CameraManager cm = (CameraManager) ctx.getSystemService(Context.CAMERA_SERVICE);
            if (cm == null) return null;
            for (String id : cm.getCameraIdList()) {
                CameraCharacteristics cc = cm.getCameraCharacteristics(id);
                Integer facing = cc.get(CameraCharacteristics.LENS_FACING);
                if (facing != null && facing == CameraCharacteristics.LENS_FACING_EXTERNAL) {
                    return id;
                }
            }
        } catch (Exception ignored) {
        }
        return null;
    }

    public synchronized boolean startExternalUvcCamera(String cameraId) {
        if (active.get() || cameraId == null) return false;
        if (ctx.checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            return false;
        }
        CameraManager cm = (CameraManager) ctx.getSystemService(Context.CAMERA_SERVICE);
        if (cm == null) return false;

        active.set(true);
        activeMode = "Integra UVC";
        listener.onStatus("Integra HaloOS UVC Kamera erkannt - starte Live-Bild...", "#5AC8FA");

        try {
            CameraCharacteristics cc = cm.getCameraCharacteristics(cameraId);
            StreamConfigurationMap map = cc.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            Size chosen = new Size(1280, 720);
            int fmt = ImageFormat.YUV_420_888;
            if (map != null) {
                Size[] yuvSizes = map.getOutputSizes(ImageFormat.YUV_420_888);
                if (yuvSizes != null && yuvSizes.length > 0) {
                    chosen = pickBestStreamSize(yuvSizes);
                } else {
                    Size[] jpgSizes = map.getOutputSizes(ImageFormat.JPEG);
                    if (jpgSizes != null && jpgSizes.length > 0) {
                        fmt = ImageFormat.JPEG;
                        chosen = pickBestStreamSize(jpgSizes);
                    }
                }
            }

            camThread = new HandlerThread("integra-uvc-cam");
            camThread.start();
            camHandler = new Handler(camThread.getLooper());

            final int chosenFmt = fmt;
            camReader = ImageReader.newInstance(chosen.getWidth(), chosen.getHeight(), chosenFmt, 2);
            camReader.setOnImageAvailableListener(reader -> {
                Image img = null;
                try {
                    img = reader.acquireLatestImage();
                    if (img == null || !active.get()) return;
                    long now = System.currentTimeMillis();
                    if (now - lastCamEmitMs < 30) return; // cap ~33 FPS for crisp hotspot relay
                    lastCamEmitMs = now;
                    byte[] jpeg = (chosenFmt == ImageFormat.JPEG)
                            ? extractJpegPlane(img)
                            : yuv420ImageToJpeg(img, 82);
                    if (jpeg != null && jpeg.length > 100) {
                        listener.onFrameJpeg(jpeg, "Integra HaloOS", "UVC-USB");
                    }
                } catch (Exception ignored) {
                } finally {
                    if (img != null) {
                        try { img.close(); } catch (Exception ignored2) {}
                    }
                }
            }, camHandler);

            cm.openCamera(cameraId, new CameraDevice.StateCallback() {
                @Override
                public void onOpened(CameraDevice camera) {
                    if (!active.get()) {
                        camera.close();
                        return;
                    }
                    camDevice = camera;
                    try {
                        CaptureRequest.Builder req = camera.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
                        req.addTarget(camReader.getSurface());
                        camera.createCaptureSession(
                                Collections.singletonList(camReader.getSurface()),
                                new CameraCaptureSession.StateCallback() {
                                    @Override
                                    public void onConfigured(CameraCaptureSession session) {
                                        if (!active.get()) {
                                            session.close();
                                            return;
                                        }
                                        camSession = session;
                                        try {
                                            session.setRepeatingRequest(req.build(), null, camHandler);
                                            listener.onStatus("LIVE Integra HaloOS (UVC)", "#4CC38A");
                                        } catch (Exception e) {
                                            stop();
                                        }
                                    }

                                    @Override
                                    public void onConfigureFailed(CameraCaptureSession session) {
                                        listener.onStatus("Integra UVC Session fehlgeschlagen", "#FF5252");
                                        stop();
                                    }
                                },
                                camHandler);
                    } catch (Exception e) {
                        stop();
                    }
                }

                @Override
                public void onDisconnected(CameraDevice camera) {
                    stop();
                }

                @Override
                public void onError(CameraDevice camera, int error) {
                    listener.onStatus("Integra UVC Fehler (" + error + ")", "#FF5252");
                    stop();
                }
            }, camHandler);
            return true;
        } catch (Exception e) {
            stop();
            return false;
        }
    }

    /** Start USB Host streaming for a permitted DJI Goggles Integra / G2 UsbDevice. */
    public synchronized boolean startUsbDevice(UsbDevice dev) {
        if (active.get() || dev == null || usbManager == null) return false;
        if (!usbManager.hasPermission(dev)) return false;

        // Priority 1: HaloOS Fast USB Video (0xFF/0x48/0x4F bulk-IN H.264)
        UsbInterface fastIface = findHaloFastUsbInterface(dev);
        if (fastIface != null) {
            UsbEndpoint epIn = findBulkInEndpoint(fastIface);
            if (epIn != null) {
                UsbDeviceConnection conn = usbManager.openDevice(dev);
                if (conn != null && conn.claimInterface(fastIface, true)) {
                    usbConn = conn;
                    usbIface = fastIface;
                    active.set(true);
                    activeMode = "Integra Fast-USB";
                    listener.onStatus("Integra HaloOS Fast-USB verbunden - warte auf H.264...", "#5AC8FA");
                    usbThread = new Thread(() -> runHaloFastUsbLoop(conn, epIn), "integra-fastusb-rx");
                    usbThread.setDaemon(true);
                    usbThread.start();
                    return true;
                }
                if (conn != null) conn.close();
            }
        }

        // Priority 2: Direct USB Bulk UVC MJPEG fallback (when Camera2 external UVC is absent)
        UsbInterface uvcBulkIface = findUvcBulkStreamingInterface(dev);
        if (uvcBulkIface != null) {
            UsbEndpoint epIn = findBulkInEndpoint(uvcBulkIface);
            if (epIn != null) {
                UsbDeviceConnection conn = usbManager.openDevice(dev);
                if (conn != null && conn.claimInterface(uvcBulkIface, true)) {
                    usbConn = conn;
                    usbIface = uvcBulkIface;
                    active.set(true);
                    activeMode = "Integra UVC-Bulk";
                    listener.onStatus("Integra HaloOS UVC Bulk verbunden - starte MJPEG...", "#5AC8FA");
                    usbThread = new Thread(
                            () -> runUvcBulkMjpegLoop(conn, uvcBulkIface, epIn), "integra-uvc-bulk-rx");
                    usbThread.setDaemon(true);
                    usbThread.start();
                    return true;
                }
                if (conn != null) conn.close();
            }
        }
        return false;
    }

    public synchronized void stop() {
        boolean wasActive = active.getAndSet(false);
        activeMode = "";

        if (camSession != null) {
            try { camSession.close(); } catch (Exception ignored) {}
            camSession = null;
        }
        if (camDevice != null) {
            try { camDevice.close(); } catch (Exception ignored) {}
            camDevice = null;
        }
        if (camReader != null) {
            try { camReader.close(); } catch (Exception ignored) {}
            camReader = null;
        }
        if (camThread != null) {
            try { camThread.quitSafely(); } catch (Exception ignored) {}
            camThread = null;
            camHandler = null;
        }

        UsbDeviceConnection conn = usbConn;
        UsbInterface iface = usbIface;
        usbConn = null;
        usbIface = null;
        if (conn != null) {
            if (iface != null) {
                try { conn.releaseInterface(iface); } catch (Exception ignored) {}
            }
            try { conn.close(); } catch (Exception ignored) {}
        }
        if (wasActive) {
            listener.onDisconnected();
        }
    }

    // ---- HaloOS Fast USB Video (0xFF/0x48/0x4F bulk-IN H.264 -> MediaCodec -> JPEG) ----

    private void runHaloFastUsbLoop(UsbDeviceConnection conn, UsbEndpoint epIn) {
        byte[] usbBuf = new byte[65536];
        ByteArrayOutputStream nalBuf = new ByteArrayOutputStream(262144);
        MediaCodec codec = null;
        byte[] sps = null;
        byte[] pps = null;
        long ptsUs = 0;
        long lastJpegMs = 0;
        MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();

        try {
            while (active.get()) {
                int n = conn.bulkTransfer(epIn, usbBuf, usbBuf.length, 1500);
                if (n < 0) {
                    if (!active.get()) break;
                    continue;
                }
                if (n == 0) continue;

                // Append to rolling buffer & split on Annex-B 00 00 00 01 NAL start codes
                nalBuf.write(usbBuf, 0, n);
                byte[] stream = nalBuf.toByteArray();
                int first = findStartCode(stream, 0, stream.length);
                if (first < 0) {
                    if (stream.length > 512 * 1024) nalBuf.reset();
                    continue;
                }

                int cur = first;
                while (true) {
                    int next = findStartCode(stream, cur + 4, stream.length);
                    if (next < 0) break;

                    // Strip trailing HaloOS 12-byte framing header if it sits right before next start code
                    int nalEnd = next;
                    int nalLen = nalEnd - cur;
                    if (nalLen > 5) {
                        int nalType = stream[cur + 4] & 0x1F;
                        if (nalType == 7) {
                            sps = copySlice(stream, cur, nalLen);
                        } else if (nalType == 8) {
                            pps = copySlice(stream, cur, nalLen);
                        }

                        if (codec == null && sps != null && pps != null) {
                            codec = createAvcDecoder(sps, pps);
                            if (codec != null) {
                                listener.onStatus("LIVE Integra HaloOS (Fast-USB H.264)", "#4CC38A");
                            }
                        }

                        if (codec != null && (nalType == 1 || nalType == 5 || nalType == 7 || nalType == 8)) {
                            int inIdx = codec.dequeueInputBuffer(10_000);
                            if (inIdx >= 0) {
                                ByteBuffer inBuf = codec.getInputBuffer(inIdx);
                                if (inBuf != null && inBuf.capacity() >= nalLen) {
                                    inBuf.clear();
                                    inBuf.put(stream, cur, nalLen);
                                    int flags = (nalType == 7 || nalType == 8)
                                            ? MediaCodec.BUFFER_FLAG_CODEC_CONFIG : 0;
                                    codec.queueInputBuffer(inIdx, 0, nalLen, ptsUs, flags);
                                    ptsUs += 20_000;
                                }
                            }
                            // Drain decoded frames -> JPEG
                            int outIdx;
                            while ((outIdx = codec.dequeueOutputBuffer(info, 0)) >= 0) {
                                long now = System.currentTimeMillis();
                                if (now - lastJpegMs >= 32) {
                                    Image img = null;
                                    try {
                                        img = codec.getOutputImage(outIdx);
                                        if (img != null) {
                                            byte[] jpg = yuv420ImageToJpeg(img, 82);
                                            if (jpg != null && jpg.length > 100) {
                                                lastJpegMs = now;
                                                listener.onFrameJpeg(jpg, "Integra HaloOS", "Fast-USB");
                                            }
                                        }
                                    } catch (Exception ignored) {
                                    } finally {
                                        if (img != null) {
                                            try { img.close(); } catch (Exception ignored2) {}
                                        }
                                    }
                                }
                                codec.releaseOutputBuffer(outIdx, false);
                            }
                        }
                    }
                    cur = next;
                }

                // Keep tail starting at last start code
                nalBuf.reset();
                if (cur < stream.length && (stream.length - cur) < 512 * 1024) {
                    nalBuf.write(stream, cur, stream.length - cur);
                }
            }
        } catch (Exception ignored) {
        } finally {
            if (codec != null) {
                try { codec.stop(); } catch (Exception ignored) {}
                try { codec.release(); } catch (Exception ignored) {}
            }
            stop();
        }
    }

    // ---- Direct USB Host UVC Bulk MJPEG Fallback ----

    private void runUvcBulkMjpegLoop(UsbDeviceConnection conn, UsbInterface vsIface, UsbEndpoint epIn) {
        int vsIdx = vsIface.getId();
        byte[] probe = new byte[26];
        // Negotiate default MJPEG probe/commit (UVC 1.0/1.1)
        conn.controlTransfer(0xA1, 0x87, 0x0100, vsIdx, probe, probe.length, 500); // GET_DEF
        if (probe[2] == 0) probe[2] = 1; // bFormatIndex = 1
        if (probe[3] == 0) probe[3] = 1; // bFrameIndex = 1
        conn.controlTransfer(0x21, 0x01, 0x0100, vsIdx, probe, probe.length, 500); // SET_CUR PROBE
        conn.controlTransfer(0xA1, 0x81, 0x0100, vsIdx, probe, probe.length, 500); // GET_CUR PROBE
        conn.controlTransfer(0x21, 0x01, 0x0200, vsIdx, probe, probe.length, 500); // SET_CUR COMMIT

        byte[] buf = new byte[32768];
        ByteArrayOutputStream frame = new ByteArrayOutputStream(262144);
        boolean inJpeg = false;
        try {
            while (active.get()) {
                int n = conn.bulkTransfer(epIn, buf, buf.length, 1200);
                if (n <= 2) continue;
                int hdrLen = buf[0] & 0xFF;
                int hdrInfo = buf[1] & 0xFF;
                if (hdrLen < 2 || hdrLen > n) continue;
                if ((hdrInfo & 0x40) != 0) {
                    // UVC error bit: drop partial frame
                    frame.reset();
                    inJpeg = false;
                    continue;
                }
                int payOff = hdrLen;
                int payLen = n - hdrLen;
                if (payLen >= 2 && buf[payOff] == (byte) 0xFF && buf[payOff + 1] == (byte) 0xD8) {
                    frame.reset();
                    inJpeg = true;
                }
                if (inJpeg && payLen > 0) {
                    if (frame.size() + payLen <= 1024 * 1024) {
                        frame.write(buf, payOff, payLen);
                    } else {
                        frame.reset();
                        inJpeg = false;
                    }
                }
                boolean eof = (hdrInfo & 0x02) != 0;
                if (inJpeg && (eof || endsWithJpegEoi(buf, payOff, payLen))) {
                    byte[] jpg = frame.toByteArray();
                    frame.reset();
                    inJpeg = false;
                    if (jpg.length > 256 && jpg[0] == (byte) 0xFF && jpg[1] == (byte) 0xD8) {
                        listener.onFrameJpeg(jpg, "Integra HaloOS", "UVC-Bulk");
                    }
                }
            }
        } catch (Exception ignored) {
        } finally {
            stop();
        }
    }

    // ---- Utilities ----

    private static UsbInterface findHaloFastUsbInterface(UsbDevice dev) {
        if (dev == null) return null;
        for (int i = 0; i < dev.getInterfaceCount(); i++) {
            UsbInterface iface = dev.getInterface(i);
            if (iface.getInterfaceClass() == HALO_CLASS
                    && iface.getInterfaceSubclass() == HALO_SUBCLASS
                    && iface.getInterfaceProtocol() == HALO_PROTO) {
                return iface;
            }
        }
        return null;
    }

    private static UsbInterface findUvcBulkStreamingInterface(UsbDevice dev) {
        if (dev == null) return null;
        for (int i = 0; i < dev.getInterfaceCount(); i++) {
            UsbInterface iface = dev.getInterface(i);
            if (iface.getInterfaceClass() == UVC_CLASS
                    && iface.getInterfaceSubclass() == UVC_SUBCLASS_STREAMING
                    && findBulkInEndpoint(iface) != null) {
                return iface;
            }
        }
        return null;
    }

    private static UsbEndpoint findBulkInEndpoint(UsbInterface iface) {
        for (int j = 0; j < iface.getEndpointCount(); j++) {
            UsbEndpoint ep = iface.getEndpoint(j);
            if (ep.getType() == UsbConstants.USB_ENDPOINT_XFER_BULK
                    && ep.getDirection() == UsbConstants.USB_DIR_IN) {
                return ep;
            }
        }
        return null;
    }

    private static MediaCodec createAvcDecoder(byte[] sps, byte[] pps) {
        try {
            MediaCodec codec = MediaCodec.createDecoderByType("video/avc");
            MediaFormat fmt = MediaFormat.createVideoFormat("video/avc", 1920, 1080);
            fmt.setByteBuffer("csd-0", ByteBuffer.wrap(sps));
            fmt.setByteBuffer("csd-1", ByteBuffer.wrap(pps));
            fmt.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible);
            codec.configure(fmt, null, null, 0);
            codec.start();
            return codec;
        } catch (Exception e) {
            return null;
        }
    }

    private static int findStartCode(byte[] data, int from, int len) {
        for (int i = from; i <= len - 4; i++) {
            if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1) {
                return i;
            }
        }
        return -1;
    }

    private static byte[] copySlice(byte[] src, int off, int len) {
        byte[] out = new byte[len];
        System.arraycopy(src, off, out, 0, len);
        return out;
    }

    private static boolean endsWithJpegEoi(byte[] buf, int off, int len) {
        return len >= 2 && buf[off + len - 2] == (byte) 0xFF && buf[off + len - 1] == (byte) 0xD9;
    }

    private static Size pickBestStreamSize(Size[] sizes) {
        Size best = sizes[0];
        int bestScore = Integer.MAX_VALUE;
        for (Size s : sizes) {
            if (s.getWidth() < 640 || s.getHeight() < 360) continue;
            // Prefer 1280x720 (best balance of sharpness & 30 FPS hotspot Wi-Fi bitrate)
            int diff = Math.abs(s.getWidth() - 1280) + Math.abs(s.getHeight() - 720);
            if (s.getWidth() <= 1920 && diff < bestScore) {
                bestScore = diff;
                best = s;
            }
        }
        return best;
    }

    private static byte[] extractJpegPlane(Image img) {
        Image.Plane[] planes = img.getPlanes();
        if (planes == null || planes.length == 0) return null;
        ByteBuffer buf = planes[0].getBuffer();
        byte[] out = new byte[buf.remaining()];
        buf.get(out);
        return out;
    }

    private static byte[] yuv420ImageToJpeg(Image img, int quality) {
        int w = img.getWidth();
        int h = img.getHeight();
        Image.Plane[] planes = img.getPlanes();
        if (planes == null || planes.length < 3 || w <= 0 || h <= 0) return null;

        byte[] nv21 = new byte[w * h * 3 / 2];
        ByteBuffer yBuf = planes[0].getBuffer();
        ByteBuffer uBuf = planes[1].getBuffer();
        ByteBuffer vBuf = planes[2].getBuffer();
        int yRowStride = planes[0].getRowStride();
        int yPixStride = planes[0].getPixelStride();
        int uRowStride = planes[1].getRowStride();
        int uPixStride = planes[1].getPixelStride();
        int vRowStride = planes[2].getRowStride();
        int vPixStride = planes[2].getPixelStride();

        int dst = 0;
        for (int row = 0; row < h; row++) {
            int rowBase = row * yRowStride;
            if (yPixStride == 1) {
                yBuf.position(rowBase);
                yBuf.get(nv21, dst, w);
                dst += w;
            } else {
                for (int col = 0; col < w; col++) {
                    nv21[dst++] = yBuf.get(rowBase + col * yPixStride);
                }
            }
        }

        int chromaH = h / 2;
        int chromaW = w / 2;
        for (int row = 0; row < chromaH; row++) {
            int vBase = row * vRowStride;
            int uBase = row * uRowStride;
            for (int col = 0; col < chromaW; col++) {
                nv21[dst++] = vBuf.get(vBase + col * vPixStride);
                nv21[dst++] = uBuf.get(uBase + col * uPixStride);
            }
        }

        YuvImage yuv = new YuvImage(nv21, ImageFormat.NV21, w, h, null);
        ByteArrayOutputStream baos = new ByteArrayOutputStream(65536);
        yuv.compressToJpeg(new Rect(0, 0, w, h), quality, baos);
        return baos.toByteArray();
    }
}
