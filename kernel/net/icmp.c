#include <string.h>
#include "kernel.h"
#include "net/netpriv.h"

static struct { uint16_t id, seq; uint8_t ttl; int got; } waiting;

void icmp_input(uint32_t src, uint8_t ttl, const uint8_t *p, size_t len)
{
    if (len < 8 || ip_checksum(p, len) != 0) return;
    uint8_t type = p[0];
    if (type == 8 && len <= 1480) {
        static uint8_t reply[1480];
        memcpy(reply, p, len);
        reply[0] = 0;
        wr16(reply + 2, 0);
        wr16(reply + 2, ip_checksum(reply, len));
        ip_send(src, IP_ICMP, reply, len);
    } else if (type == 0) {
        if (rd16(p + 4) == waiting.id && rd16(p + 6) == waiting.seq) {
            waiting.ttl = ttl;
            waiting.got = 1;
        }
    }
}

int icmp_echo_send(uint32_t dst, uint16_t id, uint16_t seq, size_t datalen)
{
    uint8_t p[8 + 512];
    if (datalen > sizeof p - 8) datalen = sizeof p - 8;
    p[0] = 8;
    p[1] = 0;
    wr16(p + 2, 0);
    wr16(p + 4, id);
    wr16(p + 6, seq);
    for (size_t i = 0; i < datalen; i++) p[8 + i] = (uint8_t)(0x10 + i);
    wr16(p + 2, ip_checksum(p, 8 + datalen));
    waiting.id = id;
    waiting.seq = seq;
    waiting.got = 0;
    return ip_send(dst, IP_ICMP, p, 8 + datalen);
}

int icmp_echo_got(uint16_t id, uint16_t seq, uint8_t *ttl)
{
    if (!waiting.got || waiting.id != id || waiting.seq != seq) return 0;
    if (ttl) *ttl = waiting.ttl;
    return 1;
}
