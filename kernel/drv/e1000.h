#ifndef DRV_E1000_H
#define DRV_E1000_H
#include <stddef.h>
#include <stdint.h>

int e1000_init(void);
int e1000_present(void);
int e1000_link_up(void);
void e1000_mac(uint8_t mac[6]);
int e1000_send(const void *frame, size_t len);
int e1000_poll(void *buf, size_t cap);
const char *e1000_name(void);

#endif
