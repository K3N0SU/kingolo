#ifndef DRV_VIRTIO_H
#define DRV_VIRTIO_H
#include <stdint.h>
#include "drv/pci.h"

typedef struct {
    uint64_t addr;
    uint32_t len;
    uint16_t flags, next;
} VqDesc;

enum { VQ_NEXT = 1, VQ_WRITE = 2 };

typedef struct {
    PciDev pci;
    volatile uint8_t *common, *notify, *isr, *device;
    uint32_t notify_mul;
} VirtioDev;

typedef struct {
    uint16_t size, index, avail_idx, last_used;
    VqDesc *desc;
    volatile uint16_t *avail;
    volatile uint32_t *used;
    volatile uint16_t *doorbell;
} Virtq;

int virtio_open(const PciDev *d, VirtioDev *v);
int virtio_queue(VirtioDev *v, int index, Virtq *q, int want);
void virtio_ready(VirtioDev *v);
void virtq_push(Virtq *q, uint16_t head);
void virtq_kick(Virtq *q);
int virtq_pop(Virtq *q, uint32_t *id, uint32_t *len);

#endif
