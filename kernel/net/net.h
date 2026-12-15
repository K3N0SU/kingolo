#ifndef NET_NET_H
#define NET_NET_H
#include <stddef.h>
#include <stdint.h>

static inline uint16_t htons(uint16_t v) { return (uint16_t)(v << 8 | v >> 8); }
static inline uint16_t ntohs(uint16_t v) { return htons(v); }
static inline uint32_t htonl(uint32_t v) { return __builtin_bswap32(v); }
static inline uint32_t ntohl(uint32_t v) { return __builtin_bswap32(v); }

int net_init(void);
void net_poll(void);
int net_up(void);
void net_status(char *buf, size_t cap);

int net_ping(const char *host, int count, char *out, size_t cap);

int net_resolve(const char *host, uint32_t *ip);

int net_http_get(const char *url, char **body, size_t *len, char *err, size_t errcap);

void net_stats(uint64_t *rx_bytes, uint64_t *tx_bytes, uint64_t *rx_pkts, uint64_t *tx_pkts);

void net_ip_str(uint32_t ip, char *buf, size_t cap);

#endif
