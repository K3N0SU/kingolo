#ifndef NET_NETPRIV_H
#define NET_NETPRIV_H
#include <stddef.h>
#include <stdint.h>
#include "net/net.h"

typedef struct {
    int nic;
    uint8_t mac[6];
    uint32_t ip, mask, gw, dns;
    int up;
} NetIf;
extern NetIf g_net;

extern uint64_t g_rx_bytes, g_tx_bytes, g_rx_pkts, g_tx_pkts;

#define ETH_IP 0x0800
#define ETH_ARP 0x0806
#define IP_ICMP 1
#define IP_TCP 6
#define IP_UDP 17
#define IP_BROADCAST 0xFFFFFFFFu

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static inline void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

uint32_t net_random(void);

int eth_send(const uint8_t dst[6], uint16_t type, const void *payload, size_t len);
void eth_input(const uint8_t *frame, size_t len);

int arp_resolve(uint32_t ip, uint8_t mac[6]);
void arp_queue(uint32_t ip, const void *payload, size_t len);
void arp_input(const uint8_t *p, size_t len);
void arp_tick(void);

uint32_t csum_add(uint32_t sum, const void *data, size_t len);
uint16_t csum_fold(uint32_t sum);
uint16_t ip_checksum(const void *data, size_t len);
uint32_t csum_pseudo(uint32_t src, uint32_t dst, uint8_t proto, size_t len);
int ip_send(uint32_t dst, uint8_t proto, const void *payload, size_t len);
void ip_input(const uint8_t *p, size_t len);

void icmp_input(uint32_t src, uint8_t ttl, const uint8_t *p, size_t len);
int icmp_echo_send(uint32_t dst, uint16_t id, uint16_t seq, size_t datalen);
int icmp_echo_got(uint16_t id, uint16_t seq, uint8_t *ttl);

typedef void (*UdpHandler)(uint32_t src, uint16_t sport, uint16_t dport, const uint8_t *data, size_t len);
int udp_bind(uint16_t port, UdpHandler h);
void udp_unbind(uint16_t port);
int udp_send(uint32_t dst, uint16_t sport, uint16_t dport, const void *data, size_t len);
void udp_input(uint32_t src, uint32_t dst, const uint8_t *p, size_t len);
uint16_t udp_ephemeral(void);

void dhcp_start(void);
void dhcp_tick(void);

int dns_lookup(const char *name, uint32_t *ip);
int dns_encode_name(const char *name, uint8_t *out, size_t cap);

enum { TCP_PENDING = 0, TCP_OPEN = 1, TCP_FAILED = -1 };
int tcp_connect(uint32_t ip, uint16_t port);
int tcp_status(int h);
int tcp_send(int h, const void *data, size_t len);
size_t tcp_recv(int h, void *buf, size_t cap);
int tcp_eof(int h);
void tcp_close(int h);
int tcp_closed(int h);
void tcp_release(int h);
void tcp_input(uint32_t src, uint32_t dst, const uint8_t *p, size_t len);
void tcp_tick(void);

#endif
