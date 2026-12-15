#include <string.h>
#include "kernel.h"
#include "net/netpriv.h"

#define CACHE_N 16
#define PEND_N 4
#define ENTRY_TTL_MS (10 * 60 * 1000)

typedef struct { uint32_t ip; uint8_t mac[6]; uint64_t at; } Entry;
typedef struct { uint32_t ip; uint64_t at; size_t len; uint8_t data[1500]; } Pending;

static Entry cache[CACHE_N];
static Pending pend[PEND_N];
static uint32_t last_req_ip;
static uint64_t last_req_at;

static const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static void send_arp(uint16_t op, const uint8_t tha[6], uint32_t tpa, const uint8_t dst[6])
{
    uint8_t p[28];
    wr16(p, 1);
    wr16(p + 2, ETH_IP);
    p[4] = 6;
    p[5] = 4;
    wr16(p + 6, op);
    memcpy(p + 8, g_net.mac, 6);
    wr32(p + 14, g_net.ip);
    memcpy(p + 18, tha, 6);
    wr32(p + 24, tpa);
    eth_send(dst, ETH_ARP, p, sizeof p);
}

static void learn(uint32_t ip, const uint8_t mac[6])
{
    if (!ip) return;
    Entry *slot = NULL;
    for (int i = 0; i < CACHE_N; i++) {
        if (cache[i].ip == ip) { slot = &cache[i]; break; }
        if (!slot || cache[i].at < slot->at) slot = &cache[i];
    }
    slot->ip = ip;
    memcpy(slot->mac, mac, 6);
    slot->at = time_ms();

    for (int i = 0; i < PEND_N; i++) {
        if (pend[i].len && pend[i].ip == ip) {
            eth_send(mac, ETH_IP, pend[i].data, pend[i].len);
            pend[i].len = 0;
        }
    }
}

int arp_resolve(uint32_t ip, uint8_t mac[6])
{
    if (ip == IP_BROADCAST || (g_net.mask && (ip | g_net.mask) == IP_BROADCAST)) {
        memcpy(mac, bcast, 6);
        return 1;
    }
    uint64_t now = time_ms();
    for (int i = 0; i < CACHE_N; i++) {
        if (cache[i].ip == ip && now - cache[i].at < ENTRY_TTL_MS) {
            memcpy(mac, cache[i].mac, 6);
            return 1;
        }
    }
    if (ip != last_req_ip || now - last_req_at > 250) {
        static const uint8_t zero[6];
        send_arp(1, zero, ip, bcast);
        last_req_ip = ip;
        last_req_at = now;
    }
    return 0;
}

void arp_queue(uint32_t ip, const void *payload, size_t len)
{
    if (len > sizeof pend[0].data) return;
    Pending *slot = &pend[0];
    for (int i = 0; i < PEND_N; i++) {
        if (!pend[i].len) { slot = &pend[i]; break; }
        if (pend[i].at < slot->at) slot = &pend[i];
    }
    slot->ip = ip;
    slot->at = time_ms();
    slot->len = len;
    memcpy(slot->data, payload, len);
}

void arp_input(const uint8_t *p, size_t len)
{
    if (len < 28 || rd16(p) != 1 || rd16(p + 2) != ETH_IP || p[4] != 6 || p[5] != 4) return;
    uint16_t op = rd16(p + 6);
    uint32_t spa = rd32(p + 14), tpa = rd32(p + 24);
    const uint8_t *sha = p + 8;

    int for_us = g_net.ip && tpa == g_net.ip;
    int known = 0;
    for (int i = 0; i < CACHE_N; i++) if (cache[i].ip == spa) known = 1;
    if (for_us || known || op == 2) learn(spa, sha);

    if (op == 1 && for_us) send_arp(2, sha, spa, sha);
}

void arp_tick(void)
{
    uint64_t now = time_ms();
    for (int i = 0; i < PEND_N; i++) {
        if (!pend[i].len) continue;
        if (now - pend[i].at > 3000) pend[i].len = 0;
        else arp_resolve(pend[i].ip, (uint8_t[6]){ 0 });
    }
}
