/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_aoa_stream.h — Direct USB-AOA (Android Open Accessory) Bulk-OUT Streamer
 * for DJI Goggles N3 (e3t_zv300) -> Android Companion App (Motorola One + iPhone Relay).
 *
 * Why USB-AOA?
 *   When an Android phone is plugged into the Goggles N3 USB-C port, the Goggles enter
 *   USB Host mode and the stock kernel `usb_aoa` driver switches the phone into Android
 *   Open Accessory mode (VID 0x18d1, PID 0x2d00/0x2d01, model="com.dji.logiclink"), which
 *   prevents Android USB-Tethering from enabling. Instead of fighting `usb_aoa`, we let it
 *   complete the AOA handshake, then detach `usb_aoa` from interface 0 via standard Linux
 *   `USBDEVFS_DISCONNECT` and stream self-framed, CRC32-verified JPEG + JSON status packets
 *   directly to the Android Bulk-OUT endpoint at 480 Mbps USB 2.0 High-Speed.
 *
 * Battery safety:
 *   Only scans `/sys/bus/usb/devices` on the low-rate idle tick (~0.5 Hz, pure sysfs RAM)
 *   and closes `/dev/bus/usb/...` immediately on disconnect so idle CPU remains 0.00%.
 *
 * License: GPL-3.0-or-later, see LICENSE.
 */
#ifndef N3_AOA_STREAM_H
#define N3_AOA_STREAM_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32) && defined(__linux__)
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#define N3_AOA_PKT_MAGIC      "N3F1PKT!"
#define N3_AOA_PKT_HDR_LEN    28u
#define N3_AOA_CHUNK_MAX      8100u /* 28 + 8100 = 8128 (not a multiple of 512 -> instant Android read) */
#define N3_AOA_MAX_FRAME_LEN  (256u * 1024u)
#define N3_AOA_FLAG_JPEG      0u
#define N3_AOA_FLAG_STATUS    1u

static inline void n3_aoa_put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static inline void n3_aoa_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static inline uint32_t n3_aoa_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

/* Build one self-contained AOA chunk packet into `out` (capacity >= N3_AOA_PKT_HDR_LEN + chunk_len + 1).
 * Appends 1 zero pad byte whenever total length is a multiple of 512 to prevent USB HS ZLP stalls.
 * Returns packet length in bytes, or 0 on invalid arguments. */
static inline size_t n3_aoa_build_packet(uint8_t *out, size_t out_cap,
                                         uint32_t frame_id, uint16_t chunk_idx, uint16_t chunk_cnt,
                                         uint32_t total_len, uint16_t flags,
                                         const uint8_t *payload, uint16_t chunk_len)
{
    if (!out || (!payload && chunk_len > 0) || chunk_len > N3_AOA_CHUNK_MAX || chunk_cnt == 0)
        return 0;
    size_t raw_len = N3_AOA_PKT_HDR_LEN + (size_t)chunk_len;
    size_t send_len = ((raw_len & 511u) == 0u) ? (raw_len + 1u) : raw_len;
    if (send_len > out_cap) return 0;

    memcpy(out, N3_AOA_PKT_MAGIC, 8);
    n3_aoa_put_le32(out + 8, frame_id);
    n3_aoa_put_le16(out + 12, chunk_idx);
    n3_aoa_put_le16(out + 14, chunk_cnt);
    n3_aoa_put_le32(out + 16, total_len);
    n3_aoa_put_le16(out + 20, chunk_len);
    n3_aoa_put_le16(out + 22, flags);

    if (chunk_len > 0) memcpy(out + N3_AOA_PKT_HDR_LEN, payload, chunk_len);
    uint32_t crc = n3_aoa_crc32_update(0u, out + 8, 16u);
    crc = n3_aoa_crc32_update(crc, payload, chunk_len);
    n3_aoa_put_le32(out + 24, crc);
    if (send_len > raw_len) out[raw_len] = 0u;
    return send_len;
}

typedef struct {
    int fd;
    unsigned ep_out;
    uint32_t frame_id;
    uint32_t frames_sent;
    uint32_t send_errs;
    uint64_t next_scan_us;
    uint64_t next_send_us;
    uint64_t next_status_us;
    uint64_t backoff_until_us;
    int connected;
    uint64_t next_msw_us;
    char dev_name[32];
} n3_aoa_link;

static inline void n3_aoa_init(n3_aoa_link *a)
{
    memset(a, 0, sizeof *a);
    a->fd = -1;
}

static inline void n3_aoa_close(n3_aoa_link *a)
{
#if !defined(_WIN32) && defined(__linux__)
    if (a && a->fd >= 0) {
        int iface = 0;
        (void)ioctl(a->fd, USBDEVFS_RELEASEINTERFACE, &iface);
        close(a->fd);
        a->fd = -1;
    }
#endif
    if (a) {
        a->connected = 0;
        a->ep_out = 0;
        a->dev_name[0] = '\0';
    }
}

#if !defined(_WIN32) && defined(__linux__)
static int n3_aoa_read_sysfs_str(const char *path, char *out, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0) return -1;
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) n--;
    out[n] = '\0';
    return (int)n;
}

/* Parse standard USB configuration descriptor stream to locate Interface 0 Bulk-OUT endpoint. */
static unsigned n3_aoa_find_bulk_out_ep(const char *dev_name)
{
    char path[160];
    uint8_t desc[512];
    snprintf(path, sizeof path, "/sys/bus/usb/devices/%s/descriptors", dev_name);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, desc, sizeof desc);
        close(fd);
        if (n > 18) {
            int in_if0 = 0;
            size_t off = 0;
            while (off + 2 <= (size_t)n) {
                uint8_t dlen = desc[off];
                uint8_t dtype = desc[off + 1];
                if (dlen < 2 || off + dlen > (size_t)n) break;
                if (dtype == 4 /* USB_DT_INTERFACE */ && dlen >= 9) {
                    in_if0 = (desc[off + 2] == 0);
                } else if (dtype == 5 /* USB_DT_ENDPOINT */ && dlen >= 7 && in_if0) {
                    uint8_t addr = desc[off + 2];
                    uint8_t attr = desc[off + 3];
                    if ((addr & 0x80u) == 0u && (attr & 0x03u) == 2u) {
                        return (unsigned)addr;
                    }
                }
                off += dlen;
            }
        }
    }

    /* Fallback: scan sysfs ep_* directories under <dev>:1.0 */
    snprintf(path, sizeof path, "/sys/bus/usb/devices/%s:1.0", dev_name);
    DIR *d = opendir(path);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strncmp(de->d_name, "ep_", 3) != 0) continue;
            char ep_path[224], val[32];
            snprintf(ep_path, sizeof ep_path, "%s/%s/type", path, de->d_name);
            if (n3_aoa_read_sysfs_str(ep_path, val, sizeof val) <= 0 || strcmp(val, "Bulk") != 0)
                continue;
            snprintf(ep_path, sizeof ep_path, "%s/%s/direction", path, de->d_name);
            if (n3_aoa_read_sysfs_str(ep_path, val, sizeof val) <= 0 || strcmp(val, "out") != 0)
                continue;
            snprintf(ep_path, sizeof ep_path, "%s/%s/bEndpointAddress", path, de->d_name);
            if (n3_aoa_read_sysfs_str(ep_path, val, sizeof val) > 0) {
                unsigned ep = (unsigned)strtoul(val, NULL, 16);
                if (ep > 0 && (ep & 0x80u) == 0u) {
                    closedir(d);
                    return ep;
                }
            }
        }
        closedir(d);
    }
    return 0x02u; /* Standard Android Qualcomm AOA Bulk-OUT default */
}

static void n3_aoa_try_unbind_driver(const char *dev_name)
{
    char ifname[48];
    snprintf(ifname, sizeof ifname, "%s:1.0", dev_name);
    int fd = open("/sys/bus/usb/drivers/usb_aoa/unbind", O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        (void)write(fd, ifname, strlen(ifname));
        close(fd);
    }
}

static int n3_usb_is_modeswitch_cdrom(unsigned long vid_v, unsigned long pid_v)
{
    /* Verified D-Link DWR-932 (2001:ac03 -> 2001:7e41 RNDIS) and sibling D-Link RNDIS CD-ROMs */
    if (vid_v == 0x2001ul &&
        (pid_v == 0xac03ul || pid_v == 0xa407ul || pid_v == 0xa706ul ||
         pid_v == 0xa707ul || pid_v == 0xa80bul || pid_v == 0xab00ul)) {
        return 1;
    }
    return 0;
}

/* Send standard 31-byte USB Mass Storage BOT SCSI START STOP UNIT (Eject) to switch
 * mobile Wi-Fi hotspots like D-Link DWR-932 (2001:ac03) from virtual CD-ROM to RNDIS (usb0). */
static void n3_usb_modeswitch_cdrom(const char *dev_name, int bus, int dev)
{
    char usb_node[64];
    snprintf(usb_node, sizeof usb_node, "/dev/bus/usb/%03d/%03d", bus, dev);
    int fd = open(usb_node, O_RDWR | O_CLOEXEC);
    if (fd < 0) return;

    struct usbdevfs_ioctl dis;
    memset(&dis, 0, sizeof dis);
    dis.ifno = 0;
    dis.ioctl_code = USBDEVFS_DISCONNECT;
    if (ioctl(fd, USBDEVFS_IOCTL, &dis) < 0 && errno != ENODATA) {
        char ifname[48];
        snprintf(ifname, sizeof ifname, "%s:1.0", dev_name);
        int ufd = open("/sys/bus/usb/drivers/usb-storage/unbind", O_WRONLY | O_CLOEXEC);
        if (ufd >= 0) {
            (void)write(ufd, ifname, strlen(ifname));
            close(ufd);
        }
    }

    int iface = 0;
    if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &iface) == 0) {
        unsigned ep_out = n3_aoa_find_bulk_out_ep(dev_name);
        static const uint8_t cbw_eject[31] = {
            0x55, 0x53, 0x42, 0x43, /* "USBC" */
            0x12, 0x34, 0x56, 0x78, /* tag */
            0x00, 0x00, 0x00, 0x00, /* transfer length = 0 */
            0x00,                   /* flags = OUT */
            0x00,                   /* LUN 0 */
            0x06,                   /* CDB length = 6 */
            0x1B, 0x00, 0x00, 0x00, 0x02, 0x00, /* SCSI START STOP UNIT: Eject */
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0
        };
        uint8_t buf[31];
        memcpy(buf, cbw_eject, sizeof buf);
        struct usbdevfs_bulktransfer bt;
        memset(&bt, 0, sizeof bt);
        bt.ep = ep_out;
        bt.len = sizeof buf;
        bt.timeout = 1000u;
        bt.data = buf;
        (void)ioctl(fd, USBDEVFS_BULK, &bt);
        (void)ioctl(fd, USBDEVFS_RELEASEINTERFACE, &iface);
    }
    close(fd);
}

/* Probe /sys/bus/usb/devices for an Android Open Accessory device (18d1:2d00..2d05)
 * or a mobile Wi-Fi hotspot in virtual CD-ROM mode (e.g. D-Link DWR-932 2001:ac03 -> RNDIS).
 * Returns 1 when an Android AOA device is connected and ready to stream, 0 otherwise. */
static int n3_aoa_poll_connect(n3_aoa_link *a, uint64_t now_us)
{
    if (!a) return 0;
    if (a->connected && a->fd >= 0) {
        /* Verify device still exists in sysfs on periodic tick */
        if (now_us >= a->next_scan_us) {
            a->next_scan_us = now_us + 1000000ULL;
            char p[128];
            snprintf(p, sizeof p, "/sys/bus/usb/devices/%s/idVendor", a->dev_name);
            if (access(p, F_OK) != 0) {
                n3_aoa_close(a);
                return 0;
            }
        }
        return 1;
    }

    if (now_us < a->next_scan_us) return 0;
    a->next_scan_us = now_us + 1000000ULL;

    DIR *dir = opendir("/sys/bus/usb/devices");
    if (!dir) return 0;

    struct dirent *de;
    char vid[16], pid[16], bus_s[16], dev_s[16], path[160];
    while ((de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.' || strchr(de->d_name, ':') != NULL) continue;
        snprintf(path, sizeof path, "/sys/bus/usb/devices/%s/idVendor", de->d_name);
        if (n3_aoa_read_sysfs_str(path, vid, sizeof vid) <= 0) continue;
        unsigned long vid_v = strtoul(vid, NULL, 16);

        snprintf(path, sizeof path, "/sys/bus/usb/devices/%s/idProduct", de->d_name);
        if (n3_aoa_read_sysfs_str(path, pid, sizeof pid) <= 0) continue;
        unsigned long pid_v = strtoul(pid, NULL, 16);

        if (n3_usb_is_modeswitch_cdrom(vid_v, pid_v)) {
            if (now_us >= a->next_msw_us) {
                snprintf(path, sizeof path, "/sys/bus/usb/devices/%s/busnum", de->d_name);
                if (n3_aoa_read_sysfs_str(path, bus_s, sizeof bus_s) <= 0) continue;
                snprintf(path, sizeof path, "/sys/bus/usb/devices/%s/devnum", de->d_name);
                if (n3_aoa_read_sysfs_str(path, dev_s, sizeof dev_s) <= 0) continue;
                int bus = atoi(bus_s), dev = atoi(dev_s);
                if (bus > 0 && dev > 0) {
                    a->next_msw_us = now_us + 3000000ULL;
                    n3_usb_modeswitch_cdrom(de->d_name, bus, dev);
                }
            }
            continue;
        }

        if (vid_v != 0x18d1ul || pid_v < 0x2d00ul || pid_v > 0x2d05ul) continue;

        snprintf(path, sizeof path, "/sys/bus/usb/devices/%s/busnum", de->d_name);
        if (n3_aoa_read_sysfs_str(path, bus_s, sizeof bus_s) <= 0) continue;
        snprintf(path, sizeof path, "/sys/bus/usb/devices/%s/devnum", de->d_name);
        if (n3_aoa_read_sysfs_str(path, dev_s, sizeof dev_s) <= 0) continue;

        int bus = atoi(bus_s), dev = atoi(dev_s);
        if (bus <= 0 || dev <= 0) continue;

        char usb_node[64];
        snprintf(usb_node, sizeof usb_node, "/dev/bus/usb/%03d/%03d", bus, dev);
        int fd = open(usb_node, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;

        /* Detach kernel `usb_aoa` driver from interface 0 (phone stays in AOA mode!) */
        struct usbdevfs_ioctl dis;
        memset(&dis, 0, sizeof dis);
        dis.ifno = 0;
        dis.ioctl_code = USBDEVFS_DISCONNECT;
        dis.data = NULL;
        if (ioctl(fd, USBDEVFS_IOCTL, &dis) < 0 && errno != ENODATA) {
            n3_aoa_try_unbind_driver(de->d_name);
        }

        int iface = 0;
        if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &iface) < 0) {
            /* Retry once after explicit sysfs unbind */
            n3_aoa_try_unbind_driver(de->d_name);
            if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &iface) < 0) {
                close(fd);
                continue;
            }
        }

        a->fd = fd;
        a->ep_out = n3_aoa_find_bulk_out_ep(de->d_name);
        snprintf(a->dev_name, sizeof a->dev_name, "%s", de->d_name);
        a->connected = 1;
        a->send_errs = 0;
        a->backoff_until_us = 0;
        a->next_send_us = 0;
        a->next_status_us = 0;
        closedir(dir);
        return 1;
    }

    closedir(dir);
    return 0;
}

/* Send one complete JPEG or JSON status payload over USB-AOA in self-framed chunks.
 * Returns 1 on success, 0 if temporarily backed off / timed out, -1 on fatal disconnect. */
static int n3_aoa_send_payload(n3_aoa_link *a, const uint8_t *data, size_t len,
                               uint16_t flags, uint64_t now_us)
{
    if (!a || !a->connected || a->fd < 0 || !data || len == 0 || len > N3_AOA_MAX_FRAME_LEN)
        return 0;
    if (now_us < a->backoff_until_us) return 0;

    uint8_t pkt[N3_AOA_PKT_HDR_LEN + N3_AOA_CHUNK_MAX + 4u];
    uint16_t chunk_cnt = (uint16_t)((len + N3_AOA_CHUNK_MAX - 1u) / N3_AOA_CHUNK_MAX);
    uint32_t fid = ++a->frame_id;
    size_t off = 0;

    for (uint16_t idx = 0; idx < chunk_cnt; idx++) {
        size_t rem = len - off;
        uint16_t clen = (uint16_t)(rem > N3_AOA_CHUNK_MAX ? N3_AOA_CHUNK_MAX : rem);
        size_t plen = n3_aoa_build_packet(pkt, sizeof pkt, fid, idx, chunk_cnt,
                                          (uint32_t)len, flags, data + off, clen);
        if (plen == 0) return 0;

        struct usbdevfs_bulktransfer bt;
        memset(&bt, 0, sizeof bt);
        bt.ep = a->ep_out;
        bt.len = (unsigned int)plen;
        bt.timeout = (idx == 0) ? 120u : 250u;
        bt.data = pkt;

        int r = ioctl(a->fd, USBDEVFS_BULK, &bt);
        if (r < 0) {
            int e = errno;
            if (e == ENODEV || e == ESHUTDOWN || e == ENOENT || e == EBADF) {
                n3_aoa_close(a);
                return -1;
            }
            if (e == EPIPE) {
                unsigned ep = a->ep_out;
                (void)ioctl(a->fd, USBDEVFS_CLEAR_HALT, &ep);
            }
            /* Phone app may not have called openAccessory() yet -> short backoff */
            a->send_errs++;
            a->backoff_until_us = now_us + 400000ULL;
            return 0;
        }
        off += clen;
    }

    if (flags == N3_AOA_FLAG_JPEG) a->frames_sent++;
    a->send_errs = 0;
    return 1;
}
#else
static inline int n3_aoa_poll_connect(n3_aoa_link *a, uint64_t now_us) { (void)a; (void)now_us; return 0; }
static inline int n3_aoa_send_payload(n3_aoa_link *a, const uint8_t *data, size_t len, uint16_t flags, uint64_t now_us)
{ (void)a; (void)data; (void)len; (void)flags; (void)now_us; return 0; }
#endif

#endif /* N3_AOA_STREAM_H */
