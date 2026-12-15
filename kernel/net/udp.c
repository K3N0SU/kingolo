#include <string.h>
#include "kernel.h"
#include "net/netpriv.h"

#define BIND_N 8

static struct { uint16_t port; UdpHandler h; } binds[BIND_N];

int udp_bind(uint16_t port, UdpHandler h)
{
    int free_slot = -1;
    for (int i = 0; i < BIND_N; i++) {
        if (binds[i].h && binds[i].port == port) { binds[i].h = h; return 0; }
        if (!binds[i].h && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return -1;
    binds[free_slot].port = port;
    binds[free_slot].h = h;
    return 0;
}

void udp_unbind(uint16_t port)
{
    for (int i = 0; i < BIND_N; i++)
        if (binds[i].port == port) { binds[i].port = 0; binds[i].h = NULL; }
}

uint16_t udp_ephemeral(void)
{
    static uint16_t next;
    if (!next) next = (uint16_t)(49152 + net_random() % 16000);
    uint16_t p = next++;
    if (next < 49152) next = 49152;
    return p;
}

int udp_send(uint32_t dst, uint16_t sport, uint16_t dport, const void *data, size_t len)
{
    uint8_t p[1480];
    if (len > sizeof p - 8) return -1;
    size_t n = 8 + len;
    wr16(p, sport);
    wr16(p + 2, dport);
    wr16(p + 4, (uint16_t)n);
    wr16(p + 6, 0);
    memcpy(p + 8, data, len);
    uint16_t c = csum_fold(csum_add(csum_pseudo(g_net.ip, dst, IP_UDP, n), p, n));
    wr16(p + 6, c ? c : 0xFFFF);
    return ip_send(dst, IP_UDP, p, n);
}

void udp_input(uint32_t src, uint32_t dst, const uint8_t *p, size_t len)
{
    if (len < 8) return;
    size_t n = rd16(p + 4);
    if (n < 8 || n > len) return;
    if (rd16(p + 6) && csum_fold(csum_add(csum_pseudo(src, dst, IP_UDP, n), p, n)) != 0) return;
    uint16_t sport = rd16(p), dport = rd16(p + 2);
    for (int i = 0; i < BIND_N; i++) {
        if (binds[i].h && binds[i].port == dport) {
            binds[i].h(src, sport, dport, p + 8, n - 8);
            return;
        }
    }
}
