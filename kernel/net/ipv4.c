#include <string.h>
#include "kernel.h"
#include "net/netpriv.h"

uint32_t csum_add(uint32_t sum, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len > 1) {
        sum += (uint32_t)(p[0] << 8 | p[1]);
        p += 2;
        len -= 2;
    }
    if (len) sum += (uint32_t)p[0] << 8;
    return sum;
}

uint16_t csum_fold(uint32_t sum)
{
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

uint16_t ip_checksum(const void *data, size_t len) { return csum_fold(csum_add(0, data, len)); }

uint32_t csum_pseudo(uint32_t src, uint32_t dst, uint8_t proto, size_t len)
{
    uint8_t ph[12];
    wr32(ph, src);
    wr32(ph + 4, dst);
    ph[8] = 0;
    ph[9] = proto;
    wr16(ph + 10, (uint16_t)len);
    return csum_add(0, ph, sizeof ph);
}

int ip_send(uint32_t dst, uint8_t proto, const void *payload, size_t len)
{
    static uint16_t ident;
    static uint8_t pkt[1500];
    if (!g_net.nic || len > sizeof pkt - 20) return -1;

    uint8_t *h = pkt;
    h[0] = 0x45;
    h[1] = 0;
    wr16(h + 2, (uint16_t)(20 + len));
    wr16(h + 4, ident++);
    wr16(h + 6, 0x4000);
    h[8] = 64;
    h[9] = proto;
    wr16(h + 10, 0);
    wr32(h + 12, g_net.ip);
    wr32(h + 16, dst);
    wr16(h + 10, ip_checksum(h, 20));
    memcpy(pkt + 20, payload, len);

    uint32_t hop = dst;
    if (dst != IP_BROADCAST && g_net.gw && (dst & g_net.mask) != (g_net.ip & g_net.mask)) hop = g_net.gw;

    uint8_t mac[6];
    if (!arp_resolve(hop, mac)) {
        arp_queue(hop, pkt, 20 + len);
        return 0;
    }
    return eth_send(mac, ETH_IP, pkt, 20 + len);
}

void ip_input(const uint8_t *p, size_t len)
{
    if (len < 20 || (p[0] >> 4) != 4) return;
    size_t ihl = (size_t)(p[0] & 15) * 4;
    size_t total = rd16(p + 2);
    if (ihl < 20 || total < ihl || total > len) return;
    if (ip_checksum(p, ihl) != 0) return;
    if (rd16(p + 6) & 0x3FFF) return;

    uint32_t src = rd32(p + 12), dst = rd32(p + 16);
    if (g_net.up && dst != g_net.ip && dst != IP_BROADCAST && (dst | g_net.mask) != IP_BROADCAST) return;

    const uint8_t *pl = p + ihl;
    size_t plen = total - ihl;
    switch (p[9]) {
    case IP_ICMP: if (g_net.up) icmp_input(src, p[8], pl, plen); break;
    case IP_UDP: udp_input(src, dst, pl, plen); break;
    case IP_TCP: if (g_net.up) tcp_input(src, dst, pl, plen); break;
    }
}
