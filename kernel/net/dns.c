#include <string.h>
#include <ctype.h>
#include "kernel.h"
#include "net/netpriv.h"

#define CACHE_N 8
#define TRY_MS 3000

static struct { char name[64]; uint32_t ip; uint64_t expires; } cache[CACHE_N];
static struct { uint16_t id, port; int done, rcode; uint32_t ip, ttl; } q;

int dns_encode_name(const char *name, uint8_t *out, size_t cap)
{
    size_t n = 0, total = strlen(name);
    if (total && name[total - 1] == '.') total--;
    if (total == 0 || total > 253) return -1;
    const char *s = name;
    while (s < name + total) {
        const char *dot = s;
        while (dot < name + total && *dot != '.') dot++;
        size_t ll = (size_t)(dot - s);
        if (ll == 0 || ll > 63 || n + 1 + ll + 1 > cap) return -1;
        out[n++] = (uint8_t)ll;
        memcpy(out + n, s, ll);
        n += ll;
        s = dot < name + total ? dot + 1 : dot;
    }
    out[n++] = 0;
    return (int)n;
}

static size_t skip_name(const uint8_t *m, size_t len, size_t off)
{
    for (int guard = 0; guard < 128 && off < len; guard++) {
        uint8_t l = m[off];
        if (l == 0) return off + 1;
        if ((l & 0xC0) == 0xC0) return off + 2 <= len ? off + 2 : 0;
        if (l & 0xC0) return 0;
        off += 1 + l;
    }
    return 0;
}

static void on_reply(uint32_t src, uint16_t sport, uint16_t dport, const uint8_t *m, size_t len)
{
    (void)dport;
    if (src != g_net.dns || sport != 53 || len < 12 || q.done) return;
    if (rd16(m) != q.id || !(m[2] & 0x80)) return;
    q.rcode = m[3] & 15;
    q.done = 1;
    if (q.rcode) return;
    unsigned qd = rd16(m + 4), an = rd16(m + 6);
    size_t off = 12;
    for (unsigned i = 0; i < qd; i++) {
        off = skip_name(m, len, off);
        if (!off || off + 4 > len) return;
        off += 4;
    }
    for (unsigned i = 0; i < an; i++) {
        off = skip_name(m, len, off);
        if (!off || off + 10 > len) return;
        uint16_t type = rd16(m + off), cls = rd16(m + off + 2);
        uint32_t ttl = rd32(m + off + 4);
        uint16_t rdlen = rd16(m + off + 8);
        off += 10;
        if (off + rdlen > len) return;
        if (type == 1 && cls == 1 && rdlen == 4) {
            q.ip = rd32(m + off);
            if (ttl < 30) ttl = 30;
            if (ttl > 3600) ttl = 3600;
            q.ttl = ttl;
            return;
        }
        off += rdlen;
    }
}

static int send_query(const char *name)
{
    uint8_t m[12 + 256 + 4];
    memset(m, 0, 12);
    wr16(m, q.id);
    m[2] = 0x01;
    wr16(m + 4, 1);
    int n = dns_encode_name(name, m + 12, 256);
    if (n < 0) return -1;
    wr16(m + 12 + n, 1);
    wr16(m + 12 + n + 2, 1);
    return udp_send(g_net.dns, q.port, 53, m, 12 + (size_t)n + 4);
}

int dns_lookup(const char *name, uint32_t *ip)
{
    if (!g_net.up || !g_net.dns) return -1;
    char key[64];
    size_t kl = strlen(name);
    int cacheable = kl < sizeof key;
    if (cacheable) {
        for (size_t i = 0; i <= kl; i++) key[i] = (char)tolower((unsigned char)name[i]);
        uint64_t now = time_ms();
        for (int i = 0; i < CACHE_N; i++) {
            if (cache[i].expires > now && strcmp(cache[i].name, key) == 0) {
                *ip = cache[i].ip;
                return 0;
            }
        }
    }

    q.port = udp_ephemeral();
    if (udp_bind(q.port, on_reply) < 0) return -1;
    int result = -1;
    for (int attempt = 0; attempt < 2 && result < 0; attempt++) {
        q.id = (uint16_t)net_random();
        q.done = 0;
        q.rcode = 0;
        q.ip = 0;
        q.ttl = 0;
        if (send_query(name) < 0) break;
        uint64_t deadline = time_ms() + TRY_MS;
        while (!q.done && time_ms() < deadline) net_poll();
        if (!q.done) continue;
        if (q.rcode == 0 && q.ip) {
            *ip = q.ip;
            result = 0;
        } else {
            break;
        }
    }
    udp_unbind(q.port);

    if (result == 0 && cacheable) {
        int slot = 0;
        for (int i = 1; i < CACHE_N; i++) if (cache[i].expires < cache[slot].expires) slot = i;
        memcpy(cache[slot].name, key, kl + 1);
        cache[slot].ip = *ip;
        cache[slot].expires = time_ms() + (uint64_t)q.ttl * 1000;
    }
    return result;
}
