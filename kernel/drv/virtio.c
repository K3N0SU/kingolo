#include <string.h>
#include "kernel.h"
#include "mm/mm.h"
#include "drv/virtio.h"

#define C8(o) (*(volatile uint8_t *)(v->common + (o)))
#define C16(o) (*(volatile uint16_t *)(v->common + (o)))
#define C32(o) (*(volatile uint32_t *)(v->common + (o)))

static volatile uint8_t *bar_ptr(const PciDev *d, int bar, uint32_t off)
{
    int io = 0;
    uint64_t base = pci_bar(d, bar, &io);
    if (!base || io) return NULL;
    return (volatile uint8_t *)(uintptr_t)(base + off);
}

int virtio_open(const PciDev *d, VirtioDev *v)
{
    memset(v, 0, sizeof *v);
    v->pci = *d;
    pci_enable(d);
    if (!(pci_read16(d->bus, d->dev, d->fn, 0x06) & 0x10)) return -1;
    uint8_t p = (uint8_t)(pci_read32(d->bus, d->dev, d->fn, 0x34) & 0xFC);
    for (int guard = 0; p && guard < 48; guard++) {
        uint32_t h = pci_read32(d->bus, d->dev, d->fn, p);
        if ((h & 0xFF) == 0x09) {
            uint8_t type = (uint8_t)(h >> 24);
            int bar = (int)(pci_read32(d->bus, d->dev, d->fn, (uint8_t)(p + 4)) & 0xFF);
            uint32_t off = pci_read32(d->bus, d->dev, d->fn, (uint8_t)(p + 8));
            volatile uint8_t *ptr = bar_ptr(d, bar, off);
            if (type == 1 && !v->common) v->common = ptr;
            else if (type == 2 && !v->notify) {
                v->notify = ptr;
                v->notify_mul = pci_read32(d->bus, d->dev, d->fn, (uint8_t)(p + 16));
            } else if (type == 3 && !v->isr) v->isr = ptr;
            else if (type == 4 && !v->device) v->device = ptr;
        }
        p = (uint8_t)((h >> 8) & 0xFC);
    }
    if (!v->common || !v->notify) return -1;
    C8(0x14) = 0;
    for (int i = 0; i < 1000000 && C8(0x14); i++) __asm__ volatile("pause");
    C8(0x14) = 1;
    C8(0x14) = 1 | 2;
    C32(0x00) = 1;
    if (!(C32(0x04) & 1)) return -1;
    C32(0x08) = 0;
    C32(0x0C) = 0;
    C32(0x08) = 1;
    C32(0x0C) = 1;
    C8(0x14) = 1 | 2 | 8;
    if (!(C8(0x14) & 8)) return -1;
    return 0;
}

int virtio_queue(VirtioDev *v, int index, Virtq *q, int want)
{
    C16(0x16) = (uint16_t)index;
    uint16_t max = C16(0x18);
    if (!max) return -1;
    uint16_t n = (uint16_t)(max < want ? max : want);
    C16(0x18) = n;
    uint8_t *mem = pmm_alloc(3);
    if (!mem) return -1;
    memset(mem, 0, 3 * 4096);
    q->size = n;
    q->index = (uint16_t)index;
    q->avail_idx = 0;
    q->last_used = 0;
    q->desc = (VqDesc *)mem;
    q->avail = (volatile uint16_t *)(mem + 4096);
    q->used = (volatile uint32_t *)(mem + 8192);
    uint64_t a = (uintptr_t)mem, b = a + 4096, c = a + 8192;
    C32(0x20) = (uint32_t)a;
    C32(0x24) = (uint32_t)(a >> 32);
    C32(0x28) = (uint32_t)b;
    C32(0x2C) = (uint32_t)(b >> 32);
    C32(0x30) = (uint32_t)c;
    C32(0x34) = (uint32_t)(c >> 32);
    q->doorbell = (volatile uint16_t *)(v->notify + (uint32_t)C16(0x1E) * v->notify_mul);
    C16(0x1C) = 1;
    return 0;
}

void virtio_ready(VirtioDev *v) { C8(0x14) = 1 | 2 | 4 | 8; }

void virtq_push(Virtq *q, uint16_t head)
{
    q->avail[2 + q->avail_idx % q->size] = head;
    __sync_synchronize();
    q->avail_idx++;
    q->avail[1] = q->avail_idx;
    __sync_synchronize();
}

void virtq_kick(Virtq *q) { *q->doorbell = q->index; }

int virtq_pop(Virtq *q, uint32_t *id, uint32_t *len)
{
    __sync_synchronize();
    uint16_t idx = (uint16_t)(q->used[0] >> 16);
    if (idx == q->last_used) return 0;
    const volatile uint32_t *e = q->used + 1 + 2 * (q->last_used % q->size);
    if (id) *id = e[0];
    if (len) *len = e[1];
    q->last_used++;
    return 1;
}
