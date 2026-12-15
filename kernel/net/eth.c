#include <string.h>
#include "kernel.h"
#include "drv/e1000.h"
#include "net/netpriv.h"

uint64_t g_rx_bytes, g_tx_bytes, g_rx_pkts, g_tx_pkts;

int eth_send(const uint8_t dst[6], uint16_t type, const void *payload, size_t len)
{
    static uint8_t frame[1514];
    if (len > sizeof frame - 14) return -1;
    memcpy(frame, dst, 6);
    memcpy(frame + 6, g_net.mac, 6);
    wr16(frame + 12, type);
    memcpy(frame + 14, payload, len);
    size_t n = 14 + len;
    if (n < 60) {
        memset(frame + n, 0, 60 - n);
        n = 60;
    }
    if (e1000_send(frame, n) < 0) return -1;
    g_tx_bytes += n;
    g_tx_pkts++;
    return 0;
}

void eth_input(const uint8_t *f, size_t len)
{
    if (len < 14) return;
    g_rx_bytes += len;
    g_rx_pkts++;
    uint16_t type = rd16(f + 12);
    if (type == ETH_ARP) arp_input(f + 14, len - 14);
    else if (type == ETH_IP) ip_input(f + 14, len - 14);
}
