#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#define htons kg_htons
#define ntohs kg_ntohs
#define htonl kg_htonl
#define ntohl kg_ntohl
#include "net/net.h"
#undef htons
#undef ntohs
#undef htonl
#undef ntohl

static int read_text(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    return (int)n;
}

int net_init(void) { return 0; }
void net_poll(void) {}

void net_ip_str(uint32_t ip, char *buf, size_t cap)
{
    snprintf(buf, cap, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

static int primary(char *name, size_t ncap, uint32_t *ip, int *prefix)
{
    struct ifaddrs *list, *a;
    if (getifaddrs(&list)) return 0;
    int found = 0;
    for (a = list; a && !found; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        if ((a->ifa_flags & IFF_LOOPBACK) || !(a->ifa_flags & IFF_UP)) continue;
        snprintf(name, ncap, "%s", a->ifa_name);
        *ip = ntohl(((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr);
        uint32_t m = a->ifa_netmask ? ntohl(((struct sockaddr_in *)a->ifa_netmask)->sin_addr.s_addr) : 0;
        *prefix = __builtin_popcount(m);
        found = 1;
    }
    freeifaddrs(list);
    return found;
}

int net_up(void)
{
    char n[32];
    uint32_t ip;
    int p;
    return primary(n, sizeof n, &ip, &p);
}

void net_status(char *buf, size_t cap)
{
    char ifn[32], ips[20], gws[20] = "none", dns[64] = "none", mac[32] = "?", path[128], route[4096];
    uint32_t ip;
    int prefix;
    if (!primary(ifn, sizeof ifn, &ip, &prefix)) {
        snprintf(buf, cap, "down: no interface has an address yet");
        return;
    }
    net_ip_str(ip, ips, sizeof ips);
    if (read_text("/proc/net/route", route, sizeof route) > 0) {
        for (char *l = strchr(route, '\n'); l && *l; l = strchr(l + 1, '\n')) {
            char dev[32];
            unsigned dest, gw;
            if (sscanf(l + 1, "%31s %x %x", dev, &dest, &gw) == 3 && dest == 0) {
                net_ip_str(ntohl(gw), gws, sizeof gws);
                break;
            }
        }
    }
    char rc[2048];
    if (read_text("/etc/resolv.conf", rc, sizeof rc) > 0) {
        char *p = strstr(rc, "nameserver");
        if (p) sscanf(p + 10, "%63s", dns);
    }
    snprintf(path, sizeof path, "/sys/class/net/%s/address", ifn);
    if (read_text(path, mac, sizeof mac) > 0) mac[strcspn(mac, "\n")] = 0;
    snprintf(buf, cap, "%s/%d gw %s dns %s mac %s (%s)", ips, prefix, gws, dns, mac, ifn);
}

int net_resolve(const char *host, uint32_t *ip)
{
    struct addrinfo hints = { .ai_family = AF_INET }, *res;
    if (getaddrinfo(host, NULL, &hints, &res) || !res) return -1;
    *ip = ntohl(((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(res);
    return 0;
}

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static uint16_t csum(const void *d, size_t n)
{
    const uint8_t *p = d;
    uint32_t s = 0;
    for (size_t i = 0; i + 1 < n; i += 2) s += (uint32_t)(p[i] << 8 | p[i + 1]);
    if (n & 1) s += (uint32_t)p[n - 1] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return htons((uint16_t)~s);
}

int net_ping(const char *host, int count, char *out, size_t cap)
{
    size_t len = 0;
#define OUT(...) (len += (size_t)snprintf(out + len, len < cap ? cap - len : 0, __VA_ARGS__))
    out[0] = 0;
    uint32_t ip;
    if (net_resolve(host, &ip)) { OUT("ping: cannot resolve %s\n", host); return -1; }
    char ips[20];
    net_ip_str(ip, ips, sizeof ips);
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (s < 0) { OUT("ping: %s\n", strerror(errno)); return -1; }
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(ip) };
    OUT("PING %s (%s): 56 data bytes\n", host, ips);
    int got = 0;
    double mn = 1e9, mx = 0, sum = 0;
    for (int seq = 1; seq <= count; seq++) {
        uint8_t pkt[64] = { 0 };
        struct icmphdr *h = (struct icmphdr *)pkt;
        h->type = ICMP_ECHO;
        h->un.echo.sequence = htons((uint16_t)seq);
        h->checksum = csum(pkt, sizeof pkt);
        double t = now_ms();
        if (sendto(s, pkt, sizeof pkt, 0, (struct sockaddr *)&to, sizeof to) < 0) { OUT("ping: %s\n", strerror(errno)); break; }
        for (;;) {
            int left = (int)(1000 - (now_ms() - t));
            struct pollfd pf = { s, POLLIN, 0 };
            if (left <= 0 || poll(&pf, 1, left) <= 0) { OUT("Request timeout for icmp_seq %d\n", seq); break; }
            uint8_t r[256];
            ssize_t n = recv(s, r, sizeof r, 0);
            if (n >= (ssize_t)sizeof(struct icmphdr) && ((struct icmphdr *)r)->type == ICMP_ECHOREPLY &&
                ntohs(((struct icmphdr *)r)->un.echo.sequence) == seq) {
                double rtt = now_ms() - t;
                OUT("%d bytes from %s: icmp_seq=%d time=%.2f ms\n", (int)n, ips, seq, rtt);
                got++;
                sum += rtt;
                if (rtt < mn) mn = rtt;
                if (rtt > mx) mx = rtt;
                break;
            }
        }
        if (seq < count) usleep(200000);
    }
    close(s);
    OUT("--- %s ping statistics ---\n%d packets transmitted, %d received, %d%% packet loss\n", host, count, got,
        count ? (count - got) * 100 / count : 0);
    if (got) OUT("rtt min/avg/max = %.2f/%.2f/%.2f ms\n", mn, sum / got, mx);
#undef OUT
    return got;
}

int net_http_get(const char *url, char **body, size_t *len, char *err, size_t errcap)
{
    *body = NULL;
    *len = 0;
    if (strncmp(url, "http://", 7)) {
        snprintf(err, errcap, strncmp(url, "https://", 8) ? "only http:// URLs" : "https needs TLS; open it in Chromium");
        return -1;
    }
    char host[256], port[8] = "80";
    const char *h = url + 7, *path = strchr(h, '/');
    size_t hl = path ? (size_t)(path - h) : strlen(h);
    if (hl >= sizeof host) { snprintf(err, errcap, "host name too long"); return -1; }
    memcpy(host, h, hl);
    host[hl] = 0;
    char *colon = strchr(host, ':');
    if (colon) { snprintf(port, sizeof port, "%s", colon + 1); *colon = 0; }
    if (!path) path = "/";

    struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM }, *res, *a;
    if (getaddrinfo(host, port, &hints, &res)) { snprintf(err, errcap, "cannot resolve %s", host); return -1; }
    int s = -1;
    for (a = res; a && s < 0; a = a->ai_next) {
        s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s < 0) continue;
        struct timeval tv = { 15, 0 };
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (connect(s, a->ai_addr, a->ai_addrlen)) { close(s); s = -1; }
    }
    freeaddrinfo(res);
    if (s < 0) { snprintf(err, errcap, "cannot connect to %s", host); return -1; }
    char req[1024];
    int rl = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Kingolo/0.4\r\nAccept: text/html, */*\r\nConnection: close\r\n\r\n", path, host);
    if (send(s, req, (size_t)rl, 0) != rl) { close(s); snprintf(err, errcap, "send failed"); return -1; }
    size_t cap = 65536, n = 0;
    char *buf = malloc(cap);
    for (;;) {
        if (n + 4096 > cap) { cap *= 2; char *nb = realloc(buf, cap); if (!nb) break; buf = nb; }
        ssize_t r = recv(s, buf + n, cap - n - 1, 0);
        if (r <= 0) break;
        n += (size_t)r;
        if (n > (32u << 20)) break;
    }
    close(s);
    buf[n] = 0;
    int status = 0;
    char *hdr_end = strstr(buf, "\r\n\r\n");
    if (sscanf(buf, "HTTP/%*s %d", &status) != 1 || !hdr_end) {
        free(buf);
        snprintf(err, errcap, "no HTTP response");
        return -1;
    }
    size_t off = (size_t)(hdr_end + 4 - buf);
    memmove(buf, buf + off, n - off + 1);
    *body = buf;
    *len = n - off;
    return status;
}

void net_stats(uint64_t *rx_bytes, uint64_t *tx_bytes, uint64_t *rx_pkts, uint64_t *tx_pkts)
{
    *rx_bytes = *tx_bytes = *rx_pkts = *tx_pkts = 0;
    char ifn[32], p[160], v[32];
    uint32_t ip;
    int prefix;
    if (!primary(ifn, sizeof ifn, &ip, &prefix)) return;
    const char *names[] = { "rx_bytes", "tx_bytes", "rx_packets", "tx_packets" };
    uint64_t *dst[] = { rx_bytes, tx_bytes, rx_pkts, tx_pkts };
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "/sys/class/net/%s/statistics/%s", ifn, names[i]);
        if (read_text(p, v, sizeof v) > 0) *dst[i] = strtoull(v, NULL, 10);
    }
}
