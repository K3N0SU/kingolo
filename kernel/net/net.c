#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "kernel.h"
#include "arch/io.h"
#include "drv/e1000.h"
#include "net/netpriv.h"

#define HTTP_TOTAL_MS 15000
#define CONNECT_MS 5000
#define HTTP_MAX (16u << 20)

NetIf g_net;

uint32_t net_random(void)
{
    static uint64_t s;
    if (!s) s = rdtsc() | 1;
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return (uint32_t)(s >> 16) ^ (uint32_t)rdtsc();
}

void net_ip_str(uint32_t ip, char *buf, size_t cap)
{
    snprintf(buf, cap, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

int net_init(void)
{
    if (g_net.nic) return 0;
    if (e1000_init() < 0) {
        kprintf("net: no supported network card\n");
        return -1;
    }
    e1000_mac(g_net.mac);
    g_net.nic = 1;
    dhcp_start();
    return 0;
}

void net_poll(void)
{
    static int busy;
    static uint8_t frame[2048];
    if (!g_net.nic || busy) return;
    busy = 1;
    for (int i = 0; i < 64; i++) {
        int n = e1000_poll(frame, sizeof frame);
        if (n <= 0) break;
        eth_input(frame, (size_t)n);
    }
    arp_tick();
    dhcp_tick();
    tcp_tick();
    busy = 0;
}

int net_up(void) { return g_net.up; }

void net_status(char *buf, size_t cap)
{
    if (!cap) return;
    if (!g_net.nic) {
        snprintf(buf, cap, "down: no network card (QEMU needs -nic user,model=e1000)");
        return;
    }
    const uint8_t *m = g_net.mac;
    char mac[18];
    snprintf(mac, sizeof mac, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    if (!e1000_link_up()) {
        snprintf(buf, cap, "down: link down, mac %s", mac);
        return;
    }
    if (!g_net.up) {
        snprintf(buf, cap, "down: waiting for DHCP, mac %s", mac);
        return;
    }
    char ip[16], gw[16], dns[16];
    net_ip_str(g_net.ip, ip, sizeof ip);
    net_ip_str(g_net.gw, gw, sizeof gw);
    net_ip_str(g_net.dns, dns, sizeof dns);
    snprintf(buf, cap, "%s/%d gw %s dns %s mac %s", ip, __builtin_popcount(g_net.mask), gw, dns, mac);
}

void net_stats(uint64_t *rx_bytes, uint64_t *tx_bytes, uint64_t *rx_pkts, uint64_t *tx_pkts)
{
    if (rx_bytes) *rx_bytes = g_rx_bytes;
    if (tx_bytes) *tx_bytes = g_tx_bytes;
    if (rx_pkts) *rx_pkts = g_rx_pkts;
    if (tx_pkts) *tx_pkts = g_tx_pkts;
}

static int parse_quad(const char *s, uint32_t *ip)
{
    uint32_t v = 0;
    for (int part = 0; part < 4; part++) {
        if (!isdigit((unsigned char)*s)) return 0;
        unsigned n = 0;
        for (int d = 0; isdigit((unsigned char)*s); d++, s++) {
            if (d == 3) return 0;
            n = n * 10 + (unsigned)(*s - '0');
        }
        if (n > 255) return 0;
        v = v << 8 | n;
        if (part < 3 && *s++ != '.') return 0;
    }
    if (*s) return 0;
    *ip = v;
    return 1;
}

int net_resolve(const char *host, uint32_t *ip)
{
    if (!host || !*host) return -1;
    if (parse_quad(host, ip)) return 0;
    return dns_lookup(host, ip);
}

static void outf(char *out, size_t cap, size_t *pos, const char *fmt, ...) __attribute__((format(gnu_printf, 4, 5)));
static void outf(char *out, size_t cap, size_t *pos, const char *fmt, ...)
{
    if (*pos + 1 >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out + *pos, cap - *pos, fmt, ap);
    va_end(ap);
    if (n > 0) *pos = MIN(*pos + (size_t)n, cap - 1);
}

int net_ping(const char *host, int count, char *out, size_t cap)
{
    size_t pos = 0;
    if (cap) out[0] = 0;
    if (!g_net.up) {
        outf(out, cap, &pos, "ping: network is down\n");
        return -1;
    }
    uint32_t ip;
    if (net_resolve(host, &ip) < 0) {
        outf(out, cap, &pos, "ping: cannot resolve %s\n", host);
        return -1;
    }
    if (count <= 0) count = 4;
    char ips[16];
    net_ip_str(ip, ips, sizeof ips);
    enum { DATA = 56 };
    outf(out, cap, &pos, "PING %s (%s): %d data bytes\n", host, ips, DATA);

    uint16_t id = (uint16_t)net_random();
    int got = 0;
    double tmin = 1e9, tmax = 0, tsum = 0;
    for (int seq = 1; seq <= count; seq++) {
        double t0 = time_msf();
        icmp_echo_send(ip, id, (uint16_t)seq, DATA);
        uint8_t ttl = 0;
        int ok = 0;
        while (time_msf() - t0 < 1000) {
            net_poll();
            if (icmp_echo_got(id, (uint16_t)seq, &ttl)) { ok = 1; break; }
        }
        double rtt = time_msf() - t0;
        if (ok) {
            got++;
            tsum += rtt;
            tmin = MIN(tmin, rtt);
            tmax = MAX(tmax, rtt);
            outf(out, cap, &pos, "%d bytes from %s: icmp_seq=%d ttl=%u time=%.2f ms\n", DATA + 8, ips, seq, ttl, rtt);
            uint64_t until = time_ms() + 200;
            while (seq < count && time_ms() < until) net_poll();
        } else {
            outf(out, cap, &pos, "Request timeout for icmp_seq %d\n", seq);
        }
    }
    outf(out, cap, &pos, "--- %s ping statistics ---\n", host);
    outf(out, cap, &pos, "%d packets transmitted, %d received, %d%% packet loss\n", count, got, (count - got) * 100 / count);
    if (got) outf(out, cap, &pos, "rtt min/avg/max = %.2f/%.2f/%.2f ms\n", tmin, tsum / got, tmax);
    return got;
}

static int set_err(char *err, size_t cap, const char *msg)
{
    if (err && cap) snprintf(err, cap, "%s", msg);
    return -1;
}

int net_http_get(const char *url, char **body, size_t *len, char *err, size_t errcap)
{
    if (body) *body = NULL;
    if (len) *len = 0;
    if (err && errcap) err[0] = 0;
    if (!body || !len) return set_err(err, errcap, "bad arguments");
    if (strncmp(url, "http://", 7) != 0)
        return set_err(err, errcap, strncmp(url, "https://", 8) == 0 ? "https is not supported" : "URL must start with http://");
    if (!g_net.up) return set_err(err, errcap, "network is down");

    const char *h = url + 7;
    size_t hl = strcspn(h, ":/?#");
    if (hl == 0 || hl >= 254) return set_err(err, errcap, "bad host in URL");
    char host[256];
    memcpy(host, h, hl);
    host[hl] = 0;
    const char *rest = h + hl;
    unsigned port = 80;
    if (*rest == ':') {
        char *end;
        long v = strtol(rest + 1, &end, 10);
        if (end == rest + 1 || v <= 0 || v > 65535) return set_err(err, errcap, "bad port in URL");
        port = (unsigned)v;
        rest = end;
    }
    const char *path = *rest == '/' || *rest == '?' ? rest : "/";
    size_t pl = strcspn(path, "#");

    uint64_t start = time_ms();
    uint32_t ip;
    if (net_resolve(host, &ip) < 0) {
        if (err && errcap) snprintf(err, errcap, "cannot resolve %s", host);
        return -1;
    }

    int c = tcp_connect(ip, (uint16_t)port);
    if (c < 0) return set_err(err, errcap, "no free connection slot");
    uint64_t conn_start = time_ms();
    while (tcp_status(c) == TCP_PENDING && time_ms() - conn_start < CONNECT_MS) net_poll();
    if (tcp_status(c) != TCP_OPEN) {
        tcp_release(c);
        return set_err(err, errcap, "connection failed or timed out");
    }

    char hosthdr[272];
    if (port == 80) snprintf(hosthdr, sizeof hosthdr, "%s", host);
    else snprintf(hosthdr, sizeof hosthdr, "%s:%u", host, port);
    char req[1024];
    int rl = snprintf(req, sizeof req,
                      "GET %s%.*s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Kingolo/" KINGOLO_VERSION
                      "\r\nAccept: */*\r\nConnection: close\r\n\r\n",
                      *path == '?' ? "/" : "", (int)pl, path, hosthdr);
    if (rl < 0 || (size_t)rl >= sizeof req) {
        tcp_release(c);
        return set_err(err, errcap, "URL too long");
    }
    size_t sent = 0;
    while (sent < (size_t)rl) {
        int n = tcp_send(c, req + sent, (size_t)rl - sent);
        if (n < 0) break;
        sent += (size_t)n;
        if (sent < (size_t)rl) net_poll();
    }
    if (sent < (size_t)rl) {
        tcp_release(c);
        return set_err(err, errcap, "connection lost while sending");
    }

    size_t cap = 16384, n = 0;
    char *buf = malloc(cap);
    if (!buf) {
        tcp_release(c);
        return set_err(err, errcap, "out of memory");
    }
    int timed_out = 0, too_big = 0;
    for (;;) {
        net_poll();
        for (;;) {
            if (cap - n < 4096) {
                if (cap >= HTTP_MAX) { too_big = 1; break; }
                char *nb = realloc(buf, cap * 2);
                if (!nb) { too_big = 1; break; }
                buf = nb;
                cap *= 2;
            }
            size_t got = tcp_recv(c, buf + n, cap - n - 1);
            if (!got) break;
            n += got;
        }
        if (too_big || tcp_eof(c)) break;
        if (time_ms() - start > HTTP_TOTAL_MS) { timed_out = 1; break; }
    }

    tcp_close(c);
    uint64_t close_deadline = time_ms() + 500;
    while (!tcp_closed(c) && time_ms() < close_deadline) net_poll();
    tcp_release(c);

    buf[n] = 0;
    char *hdr_end = strstr(buf, "\r\n\r\n");
    size_t skip = hdr_end ? (size_t)(hdr_end - buf) + 4 : 0;
    if (!hdr_end) {
        char *lf = strstr(buf, "\n\n");
        if (lf) { hdr_end = lf; skip = (size_t)(lf - buf) + 2; }
    }
    if (!hdr_end || strncmp(buf, "HTTP/", 5) != 0) {
        free(buf);
        return set_err(err, errcap, timed_out ? "timed out waiting for response" : n ? "malformed HTTP response" : "empty response");
    }
    const char *sp = strchr(buf, ' ');
    int status = sp && sp < hdr_end ? atoi(sp + 1) : 0;
    if (status < 100 || status > 999) {
        free(buf);
        return set_err(err, errcap, "malformed HTTP status line");
    }

    size_t blen = n - skip;
    memmove(buf, buf + skip, blen);
    buf[blen] = 0;
    *body = buf;
    *len = blen;
    if (err && errcap) {
        if (timed_out) snprintf(err, errcap, "timed out; body may be truncated");
        else if (too_big) snprintf(err, errcap, "response too large; body truncated");
    }
    return status;
}
