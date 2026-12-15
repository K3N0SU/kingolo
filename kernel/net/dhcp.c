#include <string.h>
#include "kernel.h"
#include "net/netpriv.h"

#define CLIENT_PORT 68
#define SERVER_PORT 67
#define MAGIC 0x63825363u

enum { DISCOVER = 1, OFFER = 2, REQUEST = 3, DECLINE = 4, ACK = 5, NAK = 6 };
enum { S_IDLE, S_SELECTING, S_REQUESTING, S_BOUND };

static int state;
static uint32_t xid, offered, server_id;
static uint64_t next_try, renew_at;
static unsigned backoff_ms;
static int tries;

static size_t build(uint8_t *b, int type)
{
    memset(b, 0, 300);
    b[0] = 1;
    b[1] = 1;
    b[2] = 6;
    wr32(b + 4, xid);
    wr16(b + 10, 0x8000);
    memcpy(b + 28, g_net.mac, 6);
    wr32(b + 236, MAGIC);
    uint8_t *o = b + 240;
    *o++ = 53; *o++ = 1; *o++ = (uint8_t)type;
    *o++ = 61; *o++ = 7; *o++ = 1; memcpy(o, g_net.mac, 6); o += 6;
    if (type == REQUEST) {
        *o++ = 50; *o++ = 4; wr32(o, offered); o += 4;
        if (server_id) { *o++ = 54; *o++ = 4; wr32(o, server_id); o += 4; }
    }
    *o++ = 12; *o++ = 7; memcpy(o, "kingolo", 7); o += 7;
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 51;
    *o++ = 255;
    size_t n = (size_t)(o - b);
    return n < 300 ? 300 : n;
}

static void send_msg(int type)
{
    uint8_t b[400];
    size_t n = build(b, type);
    uint32_t saved = g_net.ip;
    if (state != S_BOUND) g_net.ip = 0;
    udp_send(IP_BROADCAST, CLIENT_PORT, SERVER_PORT, b, n);
    g_net.ip = saved;
}

static void schedule_retry(void)
{
    next_try = time_ms() + backoff_ms;
    if (backoff_ms < 16000) backoff_ms *= 2;
}

static void begin_discover(void)
{
    state = S_SELECTING;
    xid = net_random();
    offered = server_id = 0;
    backoff_ms = 1000;
    tries = 0;
    send_msg(DISCOVER);
    schedule_retry();
}

static void on_reply(uint32_t src, uint16_t sport, uint16_t dport, const uint8_t *b, size_t len)
{
    (void)src; (void)sport; (void)dport;
    if (len < 240 || b[0] != 2 || rd32(b + 4) != xid || rd32(b + 236) != MAGIC) return;
    if (memcmp(b + 28, g_net.mac, 6) != 0) return;

    int type = 0;
    uint32_t mask = 0, router = 0, dns = 0, sid = 0, lease = 0;
    for (size_t i = 240; i < len;) {
        uint8_t opt = b[i];
        if (opt == 255) break;
        if (opt == 0) { i++; continue; }
        if (i + 2 > len) break;
        size_t ol = b[i + 1];
        const uint8_t *v = b + i + 2;
        if (i + 2 + ol > len) break;
        switch (opt) {
        case 53: if (ol >= 1) type = v[0]; break;
        case 1: if (ol >= 4) mask = rd32(v); break;
        case 3: if (ol >= 4) router = rd32(v); break;
        case 6: if (ol >= 4) dns = rd32(v); break;
        case 51: if (ol >= 4) lease = rd32(v); break;
        case 54: if (ol >= 4) sid = rd32(v); break;
        }
        i += 2 + ol;
    }
    uint32_t yiaddr = rd32(b + 16);

    if (type == OFFER && state == S_SELECTING && yiaddr) {
        offered = yiaddr;
        server_id = sid;
        state = S_REQUESTING;
        backoff_ms = 1000;
        tries = 0;
        send_msg(REQUEST);
        schedule_retry();
    } else if (type == ACK && state == S_REQUESTING) {
        int was_up = g_net.up;
        g_net.ip = yiaddr;
        g_net.mask = mask ? mask : 0xFFFFFF00u;
        g_net.gw = router;
        g_net.dns = dns ? dns : router;
        g_net.up = 1;
        state = S_BOUND;
        if (!lease || lease > 7 * 86400) lease = 86400;
        renew_at = time_ms() + (uint64_t)lease * 500;
        if (!was_up) {
            char a[16], g[16], d[16];
            net_ip_str(g_net.ip, a, sizeof a);
            net_ip_str(g_net.gw, g, sizeof g);
            net_ip_str(g_net.dns, d, sizeof d);
            kprintf("net: dhcp lease %s gw %s dns %s (%us)\n", a, g, d, (unsigned)lease);
        }
    } else if (type == NAK && state == S_REQUESTING) {
        g_net.up = 0;
        g_net.ip = 0;
        begin_discover();
    }
}

void dhcp_start(void)
{
    udp_bind(CLIENT_PORT, on_reply);
    begin_discover();
}

void dhcp_tick(void)
{
    uint64_t now = time_ms();
    switch (state) {
    case S_SELECTING:
        if (now >= next_try) { send_msg(DISCOVER); schedule_retry(); }
        break;
    case S_REQUESTING:
        if (now < next_try) break;
        if (++tries > 4) {
            if (!g_net.up) begin_discover();
            else { state = S_BOUND; renew_at = now + 60000; }
        } else {
            send_msg(REQUEST);
            schedule_retry();
        }
        break;
    case S_BOUND:
        if (now >= renew_at) {
            xid = net_random();
            offered = g_net.ip;
            state = S_REQUESTING;
            backoff_ms = 1000;
            tries = 0;
            send_msg(REQUEST);
            schedule_retry();
        }
        break;
    }
}
