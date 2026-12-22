/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * n3_dhcp_plugplay.h — Lightweight RFC 2131 / RFC 2132 USB-RNDIS DHCP responder
 * for zero-touch Plug & Play between DJI Goggles N3 (192.168.60.2) and
 * Android / iOS / Tablet / Laptop USB-C hosts.
 *
 * Design:
 *   - Offers 192.168.60.10..192.168.60.25 (mask 255.255.255.0, lease 3600 s).
 *   - Intentionally OMITS Option 3 (Router / Default Gateway) and Option 6 (DNS)
 *     so a connected Android phone or iPhone keeps its 4G/5G/Wi-Fi internet
 *     connection alive while talking to http://192.168.60.2:8080!
 *   - Non-blocking poll interface (`n3_dhcp_poll`); gracefully stands down if
 *     UDP port 67 cannot be bound (e.g. unprivileged host test or port in use).
 *
 * License: GPL-3.0-or-later, see LICENSE; linking permission in THIRD_PARTY_NOTICES.md 1.1.
 */
#ifndef N3_DHCP_PLUGPLAY_H
#define N3_DHCP_PLUGPLAY_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET n3_dhcp_sock_t;
#define N3_DHCP_BAD_SOCK INVALID_SOCKET
static inline void n3_dhcp_close_fd(n3_dhcp_sock_t s) { if (s != INVALID_SOCKET) closesocket(s); }
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int n3_dhcp_sock_t;
#define N3_DHCP_BAD_SOCK (-1)
static inline void n3_dhcp_close_fd(n3_dhcp_sock_t s) { if (s >= 0) close(s); }
#endif

#define N3_DHCP_MAGIC_COOKIE 0x63825363u
#define N3_DHCP_DISCOVER     1u
#define N3_DHCP_OFFER        2u
#define N3_DHCP_REQUEST      3u
#define N3_DHCP_DECLINE      4u
#define N3_DHCP_ACK          5u
#define N3_DHCP_NAK          6u

#define N3_DHCP_MAX_LEASES   8

typedef struct {
    uint8_t mac[6];
    uint8_t host_octet; /* 10..25 -> 192.168.60.<host_octet> */
    int in_use;
} n3_dhcp_lease;

typedef struct {
    n3_dhcp_sock_t fd;
    uint16_t server_port;
    uint16_t client_port;
    uint8_t server_ip[4]; /* 192, 168, 60, 2 */
    n3_dhcp_lease leases[N3_DHCP_MAX_LEASES];
    unsigned offers_sent;
    unsigned acks_sent;
    uint8_t last_client_ip[4];
} n3_dhcp_server;

static uint8_t n3_dhcp_pick_octet(n3_dhcp_server *srv, const uint8_t mac[6])
{
    int free_slot = -1;
    for (int i = 0; i < N3_DHCP_MAX_LEASES; i++) {
        if (srv->leases[i].in_use && memcmp(srv->leases[i].mac, mac, 6) == 0)
            return srv->leases[i].host_octet;
        if (!srv->leases[i].in_use && free_slot < 0)
            free_slot = i;
    }
    int slot = free_slot >= 0 ? free_slot : 0;
    memcpy(srv->leases[slot].mac, mac, 6);
    srv->leases[slot].host_octet = (uint8_t)(10 + slot);
    srv->leases[slot].in_use = 1;
    return srv->leases[slot].host_octet;
}

/* Pure packet builder: parses a BOOTP/DHCP request in req[0..req_len) and builds
 * a DHCP OFFER or DHCP ACK in resp[0..resp_cap). Returns response byte length, or 0 to ignore. */
static size_t n3_dhcp_handle_packet(n3_dhcp_server *srv,
                                    const uint8_t *req, size_t req_len,
                                    uint8_t *resp, size_t resp_cap)
{
    if (!srv || !req || !resp || req_len < 240 || resp_cap < 300) return 0;
    if (req[0] != 1 /* BOOTREQUEST */ || req[1] != 1 /* Ethernet */ || req[2] != 6 /* MAC len */)
        return 0;
    uint32_t cookie = ((uint32_t)req[236] << 24) | ((uint32_t)req[237] << 16) |
                      ((uint32_t)req[238] << 8)  | (uint32_t)req[239];
    if (cookie != N3_DHCP_MAGIC_COOKIE) return 0;

    uint8_t msg_type = 0;
    uint8_t req_ip[4] = {0, 0, 0, 0};
    int has_req_ip = 0;
    size_t pos = 240;
    while (pos < req_len) {
        uint8_t opt = req[pos++];
        if (opt == 0xFFu) break;
        if (opt == 0x00u) continue;
        if (pos >= req_len) break;
        uint8_t olen = req[pos++];
        if (pos + olen > req_len) break;
        if (opt == 53u && olen == 1u) {
            msg_type = req[pos];
        } else if (opt == 50u && olen == 4u) {
            memcpy(req_ip, req + pos, 4);
            has_req_ip = 1;
        }
        pos += olen;
    }

    if (msg_type != N3_DHCP_DISCOVER && msg_type != N3_DHCP_REQUEST) return 0;

    const uint8_t *mac = req + 28;
    uint8_t octet = n3_dhcp_pick_octet(srv, mac);
    uint8_t reply_type = (msg_type == N3_DHCP_DISCOVER) ? N3_DHCP_OFFER : N3_DHCP_ACK;

    /* If client explicitly requested an IP on another subnet (e.g. stale Wi-Fi lease), NAK so it re-discovers cleanly */
    if (msg_type == N3_DHCP_REQUEST) {
        const uint8_t *check_ip = has_req_ip ? req_ip : (req + 12 /* ciaddr */);
        if ((check_ip[0] | check_ip[1] | check_ip[2] | check_ip[3]) != 0 &&
            (check_ip[0] != srv->server_ip[0] || check_ip[1] != srv->server_ip[1] ||
             check_ip[2] != srv->server_ip[2] || check_ip[3] == srv->server_ip[3])) {
            reply_type = N3_DHCP_NAK;
        }
    }

    memset(resp, 0, 300);
    resp[0] = 2; /* BOOTREPLY */
    resp[1] = 1; /* HTYPE Ethernet */
    resp[2] = 6; /* HLEN 6 */
    resp[3] = 0;
    memcpy(resp + 4, req + 4, 4);   /* XID */
    resp[10] = 0x80; resp[11] = 0;  /* Broadcast flag so unconfigured USB host receives it */

    if (reply_type != N3_DHCP_NAK) {
        /* YIADDR: 192.168.60.<octet> */
        resp[16] = srv->server_ip[0];
        resp[17] = srv->server_ip[1];
        resp[18] = srv->server_ip[2];
        resp[19] = octet;
        /* SIADDR: 192.168.60.2 */
        memcpy(resp + 20, srv->server_ip, 4);
    }
    memcpy(resp + 28, req + 28, 16); /* CHADDR */

    /* Magic cookie */
    resp[236] = 0x63; resp[237] = 0x82; resp[238] = 0x53; resp[239] = 0x63;
    size_t op = 240;

    /* Option 53: DHCP Message Type */
    resp[op++] = 53; resp[op++] = 1; resp[op++] = reply_type;
    /* Option 54: DHCP Server Identifier (192.168.60.2) */
    resp[op++] = 54; resp[op++] = 4;
    memcpy(resp + op, srv->server_ip, 4); op += 4;

    if (reply_type != N3_DHCP_NAK) {
        /* Option 51: IP Address Lease Time (3600 s) */
        resp[op++] = 51; resp[op++] = 4;
        resp[op++] = 0x00; resp[op++] = 0x00; resp[op++] = 0x0E; resp[op++] = 0x10;
        /* Option 1: Subnet Mask (255.255.255.0) — NO Option 3 Router so phone mobile data stays online! */
        resp[op++] = 1; resp[op++] = 4;
        resp[op++] = 255; resp[op++] = 255; resp[op++] = 255; resp[op++] = 0;
        /* Option 28: Broadcast Address (192.168.60.255) */
        resp[op++] = 28; resp[op++] = 4;
        resp[op++] = srv->server_ip[0]; resp[op++] = srv->server_ip[1];
        resp[op++] = srv->server_ip[2]; resp[op++] = 255;

        if (reply_type == N3_DHCP_OFFER) srv->offers_sent++;
        else {
            srv->acks_sent++;
            srv->last_client_ip[0] = srv->server_ip[0];
            srv->last_client_ip[1] = srv->server_ip[1];
            srv->last_client_ip[2] = srv->server_ip[2];
            srv->last_client_ip[3] = octet;
        }
    }
    resp[op++] = 0xFF; /* End option */
    if (op < 300) op = 300; /* RFC 1542 minimum BOOTP packet size */
    return op;
}

static int n3_dhcp_start(n3_dhcp_server *srv, uint16_t server_port, uint16_t client_port, const char *bind_iface)
{
    memset(srv, 0, sizeof *srv);
    srv->fd = N3_DHCP_BAD_SOCK;
    srv->server_port = server_port ? server_port : 67;
    srv->client_port = client_port ? client_port : 68;
    srv->server_ip[0] = 192; srv->server_ip[1] = 168; srv->server_ip[2] = 60; srv->server_ip[3] = 2;

    n3_dhcp_sock_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == N3_DHCP_BAD_SOCK) return 0;

    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof one);

#if defined(__linux__) && defined(SO_BINDTODEVICE)
    if (bind_iface && bind_iface[0]) {
        /* Best-effort bind to USB interface; fall back to INADDR_ANY if SELinux restricts SO_BINDTODEVICE */
        (void)setsockopt(s, SOL_SOCKET, SO_BINDTODEVICE, bind_iface, (socklen_t)(strlen(bind_iface) + 1));
    }
#else
    (void)bind_iface;
#endif

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons(srv->server_port);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0) {
        n3_dhcp_close_fd(s);
        return 0;
    }

#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
#else
    int fl = fcntl(s, F_GETFL, 0);
    if (fl >= 0) fcntl(s, F_SETFL, fl | O_NONBLOCK);
#endif
    srv->fd = s;
    return 1;
}

static void n3_dhcp_poll(n3_dhcp_server *srv, int loopback_test)
{
    if (!srv || srv->fd == N3_DHCP_BAD_SOCK) return;
    uint8_t req[600], resp[360];
    for (int iter = 0; iter < 4; iter++) {
        struct sockaddr_in peer;
        socklen_t plen = sizeof peer;
#ifdef _WIN32
        int n = recvfrom(srv->fd, (char *)req, sizeof req, 0, (struct sockaddr *)&peer, &plen);
#else
        ssize_t n = recvfrom(srv->fd, req, sizeof req, MSG_DONTWAIT, (struct sockaddr *)&peer, &plen);
#endif
        if (n <= 0) break;
        size_t rlen = n3_dhcp_handle_packet(srv, req, (size_t)n, resp, sizeof resp);
        if (!rlen) continue;

        struct sockaddr_in dst;
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_port = htons(srv->client_port);
        dst.sin_addr.s_addr = loopback_test ? htonl(0x7F000001u) : htonl(INADDR_BROADCAST);
        (void)sendto(srv->fd, (const char *)resp, (int)rlen, 0, (struct sockaddr *)&dst, sizeof dst);
    }
}

static void n3_dhcp_stop(n3_dhcp_server *srv)
{
    if (!srv) return;
    n3_dhcp_close_fd(srv->fd);
    srv->fd = N3_DHCP_BAD_SOCK;
}

/* ---- Zero-Config RFC 6762 mDNS Responder (n3.local / openn3.local -> 192.168.60.2) ---- */

typedef struct {
    n3_dhcp_sock_t fd;
    uint16_t port;
    uint8_t ip[4];
    unsigned answers_sent;
} n3_mdns_server;

static int n3_mdns_match_host(const uint8_t *pkt, size_t len, size_t *after_qname)
{
    /* QNAME starts at byte 12 as length-prefixed labels ending in 0x00 */
    char host[64];
    size_t hp = 0, pos = 12;
    while (pos < len) {
        uint8_t lab = pkt[pos++];
        if (lab == 0) {
            host[hp] = '\0';
            *after_qname = pos;
            return !strcmp(host, "view.local") || !strcmp(host, "n3.local") ||
                   !strcmp(host, "openn3.local") || !strcmp(host, "goggles.local");
        }
        if ((lab & 0xC0u) || pos + lab > len || hp + lab + 1 >= sizeof host)
            return 0;
        if (hp > 0) host[hp++] = '.';
        for (uint8_t i = 0; i < lab; i++) {
            unsigned char c = pkt[pos++];
            if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
            host[hp++] = (char)c;
        }
    }
    return 0;
}

/* Parses an mDNS query packet and writes an A-record response if it asks for n3.local / openn3.local. */
static size_t n3_mdns_handle_packet(n3_mdns_server *m,
                                    const uint8_t *req, size_t req_len,
                                    uint8_t *resp, size_t resp_cap)
{
    if (!m || !req || !resp || req_len < 18 || resp_cap < 128) return 0;
    /* Flags bit 15 (QR) must be 0 (query) */
    if (req[2] & 0x80u) return 0;
    uint16_t qdcount = (uint16_t)(((unsigned)req[4] << 8) | req[5]);
    if (qdcount == 0) return 0;

    size_t qend = 0;
    if (!n3_mdns_match_host(req, req_len, &qend) || qend + 4 > req_len) return 0;
    uint16_t qtype = (uint16_t)(((unsigned)req[qend] << 8) | req[qend + 1]);
    if (qtype != 1u /* A */ && qtype != 255u /* ANY */) return 0;

    size_t qname_len = qend - 12;
    if (12 + qname_len + 14 > resp_cap) return 0;

    memset(resp, 0, 12);
    resp[0] = req[0]; resp[1] = req[1]; /* ID (0 for standard mDNS, echoed for legacy unicast) */
    resp[2] = 0x84u;  resp[3] = 0x00u;  /* QR=1 (Response), AA=1 (Authoritative) */
    resp[6] = 0x00u;  resp[7] = 0x01u;  /* ANCOUNT = 1 */

    size_t p = 12;
    memcpy(resp + p, req + 12, qname_len);
    p += qname_len;
    /* Type A (1), Class IN | Cache-Flush (0x8001), TTL 120 s, RDLENGTH 4, IPv4 */
    resp[p++] = 0x00; resp[p++] = 0x01;
    resp[p++] = 0x80; resp[p++] = 0x01;
    resp[p++] = 0x00; resp[p++] = 0x00; resp[p++] = 0x00; resp[p++] = 120;
    resp[p++] = 0x00; resp[p++] = 0x04;
    memcpy(resp + p, m->ip, 4);
    p += 4;
    m->answers_sent++;
    return p;
}

static int n3_mdns_start(n3_mdns_server *m, uint16_t port, const uint8_t ip[4])
{
    memset(m, 0, sizeof *m);
    m->fd = N3_DHCP_BAD_SOCK;
    m->port = port ? port : 5353;
    if (ip) memcpy(m->ip, ip, 4);
    else { m->ip[0] = 192; m->ip[1] = 168; m->ip[2] = 60; m->ip[3] = 2; }

    n3_dhcp_sock_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == N3_DHCP_BAD_SOCK) return 0;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    sa.sin_port = htons(m->port);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0) {
        n3_dhcp_close_fd(s);
        return 0;
    }

    struct ip_mreq mreq;
    memset(&mreq, 0, sizeof mreq);
    mreq.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);
    (void)setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&mreq, sizeof mreq);

#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
#else
    int fl = fcntl(s, F_GETFL, 0);
    if (fl >= 0) fcntl(s, F_SETFL, fl | O_NONBLOCK);
#endif
    m->fd = s;
    return 1;
}

static void n3_mdns_poll(n3_mdns_server *m, int unicast_reply)
{
    if (!m || m->fd == N3_DHCP_BAD_SOCK) return;
    uint8_t req[512], resp[256];
    for (int iter = 0; iter < 4; iter++) {
        struct sockaddr_in peer;
        socklen_t plen = sizeof peer;
#ifdef _WIN32
        int n = recvfrom(m->fd, (char *)req, sizeof req, 0, (struct sockaddr *)&peer, &plen);
#else
        ssize_t n = recvfrom(m->fd, req, sizeof req, MSG_DONTWAIT, (struct sockaddr *)&peer, &plen);
#endif
        if (n <= 0) break;
        size_t rlen = n3_mdns_handle_packet(m, req, (size_t)n, resp, sizeof resp);
        if (!rlen) continue;
        /* Reply directly to peer (covers QU unicast queries & loopback) AND multicast 224.0.0.251:5353 */
        (void)sendto(m->fd, (const char *)resp, (int)rlen, 0, (struct sockaddr *)&peer, plen);
        if (!unicast_reply) {
            struct sockaddr_in mcast;
            memset(&mcast, 0, sizeof mcast);
            mcast.sin_family = AF_INET;
            mcast.sin_port = htons(m->port);
            mcast.sin_addr.s_addr = inet_addr("224.0.0.251");
            (void)sendto(m->fd, (const char *)resp, (int)rlen, 0, (struct sockaddr *)&mcast, sizeof mcast);
        }
    }
}

static void n3_mdns_stop(n3_mdns_server *m)
{
    if (!m) return;
    n3_dhcp_close_fd(m->fd);
    m->fd = N3_DHCP_BAD_SOCK;
}

static void n3_mdns_announce_one(n3_mdns_server *m, const uint8_t *qname, size_t qname_len)
{
    uint8_t pkt[64];
    if (12 + qname_len + 14 > sizeof pkt) return;
    memset(pkt, 0, sizeof pkt);
    pkt[2] = 0x84u; /* QR=1, AA=1 */
    pkt[7] = 0x01u; /* ANCOUNT = 1 */
    size_t p = 12;
    memcpy(pkt + p, qname, qname_len);
    p += qname_len;
    pkt[p++] = 0x00; pkt[p++] = 0x01; /* Type A */
    pkt[p++] = 0x80; pkt[p++] = 0x01; /* Class IN | Cache-Flush */
    pkt[p++] = 0x00; pkt[p++] = 0x00; pkt[p++] = 0x00; pkt[p++] = 120; /* TTL 120s */
    pkt[p++] = 0x00; pkt[p++] = 0x04; /* RDLENGTH 4 */
    memcpy(pkt + p, m->ip, 4);
    p += 4;

    struct sockaddr_in mcast;
    memset(&mcast, 0, sizeof mcast);
    mcast.sin_family = AF_INET;
    mcast.sin_port = htons(m->port);
    mcast.sin_addr.s_addr = inet_addr("224.0.0.251");
    (void)sendto(m->fd, (const char *)pkt, (int)p, 0, (struct sockaddr *)&mcast, sizeof mcast);
}

static void n3_mdns_announce(n3_mdns_server *m)
{
    if (!m || m->fd == N3_DHCP_BAD_SOCK) return;
    /* Gratuitous RFC 6762 A-record announcements for view.local and n3.local -> m->ip */
    static const uint8_t qname_view[] = { 4, 'v', 'i', 'e', 'w', 5, 'l', 'o', 'c', 'a', 'l', 0 };
    static const uint8_t qname_n3[]   = { 2, 'n', '3', 5, 'l', 'o', 'c', 'a', 'l', 0 };
    n3_mdns_announce_one(m, qname_view, sizeof qname_view);
    n3_mdns_announce_one(m, qname_n3, sizeof qname_n3);
}

static inline void n3_mdns_set_ip_str(n3_mdns_server *m, const char *ip_str)
{
    if (!m || !ip_str || !ip_str[0]) return;
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sscanf(ip_str, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a <= 255 && b <= 255 && c <= 255 && d <= 255) {
        int changed = (m->ip[0] != (uint8_t)a || m->ip[1] != (uint8_t)b ||
                       m->ip[2] != (uint8_t)c || m->ip[3] != (uint8_t)d);
        m->ip[0] = (uint8_t)a; m->ip[1] = (uint8_t)b; m->ip[2] = (uint8_t)c; m->ip[3] = (uint8_t)d;
        if (changed && m->fd != N3_DHCP_BAD_SOCK) {
            struct in_addr ifa;
            ifa.s_addr = inet_addr(ip_str);
            struct ip_mreq mreq;
            memset(&mreq, 0, sizeof mreq);
            mreq.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
            mreq.imr_interface = ifa;
            (void)setsockopt(m->fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&mreq, sizeof mreq);
            (void)setsockopt(m->fd, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&ifa, sizeof ifa);
            n3_mdns_announce(m);
        }
    }
}

/* Send a tiny 40-byte UDP discovery beacon on port 8081 so OpenN3Field on Motorola One
 * discovers the goggles IP in < 0.5 s over USB-Tethering (192.168.42.x / usb0 / eth0). */
static void n3_beacon_send(const char *ip_str, int http_port)
{
    if (!ip_str || !ip_str[0] || !strcmp(ip_str, "127.0.0.1")) return;
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sscanf(ip_str, "%u.%u.%u.%u", &a, &b, &c, &d) != 4 || a > 255 || b > 255 || c > 255 || d > 255)
        return;
    n3_dhcp_sock_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == N3_DHCP_BAD_SOCK) return;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof one);
    char msg[64];
    int mlen = snprintf(msg, sizeof msg, "N3LIVE %s %d\n", ip_str, http_port);
    uint8_t targets[3] = { 255, 129, 1 }; /* subnet broadcast, Android USB-tether GW (.129), standard GW (.1) */
    for (int i = 0; i < 3; i++) {
        char t_ip[32];
        snprintf(t_ip, sizeof t_ip, "%u.%u.%u.%u", a, b, c, (unsigned)targets[i]);
        struct sockaddr_in dst;
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_port = htons(8081);
        dst.sin_addr.s_addr = inet_addr(t_ip);
        (void)sendto(s, msg, mlen, 0, (struct sockaddr *)&dst, sizeof dst);
    }
    n3_dhcp_close_fd(s);
}

/* Returns 1 when USB network carrier (rndis0, usb0, or eth0) is physically connected. */
static int n3_usb_rndis_plugged(void)
{
#ifdef _WIN32
    return 0;
#else
    static const char *const paths[] = {
        "/sys/class/net/usb0/carrier",
        "/sys/class/net/eth0/carrier",
        "/sys/class/net/rndis0/carrier"
    };
    for (unsigned i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        int fd = open(paths[i], O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        char c = '0';
        ssize_t n = read(fd, &c, 1);
        close(fd);
        if (n == 1 && c == '1') return 1;
    }
    return 0;
#endif
}

#endif /* N3_DHCP_PLUGPLAY_H */
