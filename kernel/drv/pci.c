#include "kernel.h"
#include "arch/io.h"
#include "drv/pci.h"

#define CFG_ADDR 0xCF8
#define CFG_DATA 0xCFC

static uint32_t cfg_addr(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off)
{
    return 0x80000000u | (uint32_t)bus << 16 | (uint32_t)(dev & 31) << 11 | (uint32_t)(fn & 7) << 8 | (off & 0xFC);
}

uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off)
{
    uint64_t f = irq_save();
    outl(CFG_ADDR, cfg_addr(bus, dev, fn, off));
    uint32_t v = inl(CFG_DATA);
    irq_restore(f);
    return v;
}

void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v)
{
    uint64_t f = irq_save();
    outl(CFG_ADDR, cfg_addr(bus, dev, fn, off));
    outl(CFG_DATA, v);
    irq_restore(f);
}

uint16_t pci_read16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off)
{
    return (uint16_t)(pci_read32(bus, dev, fn, off) >> ((off & 2) * 8));
}

void pci_write16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint16_t v)
{
    uint32_t d = pci_read32(bus, dev, fn, off);
    int sh = (off & 2) * 8;
    d = (d & ~(0xFFFFu << sh)) | (uint32_t)v << sh;
    pci_write32(bus, dev, fn, off, d);
}

static int visit(uint8_t bus, uint8_t dev, uint8_t fn, int (*cb)(const PciDev *, void *), void *ctx, int *count)
{
    uint32_t id = pci_read32(bus, dev, fn, 0);
    if ((id & 0xFFFF) == 0xFFFF) return 0;
    uint32_t cls = pci_read32(bus, dev, fn, 8);
    PciDev d = {
        .bus = bus, .dev = dev, .fn = fn,
        .vendor = (uint16_t)id, .device = (uint16_t)(id >> 16),
        .class_code = (uint8_t)(cls >> 24), .subclass = (uint8_t)(cls >> 16), .prog_if = (uint8_t)(cls >> 8),
    };
    (*count)++;
    return cb(&d, ctx);
}

int pci_scan(int (*cb)(const PciDev *d, void *ctx), void *ctx)
{
    int count = 0;
    for (int bus = 0; bus < 256; bus++) {
        for (int dev = 0; dev < 32; dev++) {
            uint32_t id = pci_read32((uint8_t)bus, (uint8_t)dev, 0, 0);
            if ((id & 0xFFFF) == 0xFFFF) continue;
            if (visit((uint8_t)bus, (uint8_t)dev, 0, cb, ctx, &count)) return count;
            uint8_t hdr = (uint8_t)(pci_read32((uint8_t)bus, (uint8_t)dev, 0, 0x0C) >> 16);
            if (!(hdr & 0x80)) continue;
            for (int fn = 1; fn < 8; fn++)
                if (visit((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, cb, ctx, &count)) return count;
        }
    }
    return count;
}

typedef struct { uint16_t vendor, device; PciDev *out; int found; } FindCtx;

static int find_cb(const PciDev *d, void *ctx)
{
    FindCtx *f = ctx;
    if (d->vendor != f->vendor || d->device != f->device) return 0;
    *f->out = *d;
    f->found = 1;
    return 1;
}

int pci_find(uint16_t vendor, uint16_t device, PciDev *out)
{
    FindCtx f = { vendor, device, out, 0 };
    pci_scan(find_cb, &f);
    return f.found;
}

uint64_t pci_bar(const PciDev *d, int idx, int *is_io)
{
    if (idx < 0 || idx > 5) return 0;
    uint8_t off = (uint8_t)(0x10 + idx * 4);
    uint32_t lo = pci_read32(d->bus, d->dev, d->fn, off);
    if (lo & 1) {
        if (is_io) *is_io = 1;
        return lo & ~3u;
    }
    if (is_io) *is_io = 0;
    uint64_t base = lo & ~0xFu;
    if (((lo >> 1) & 3) == 2 && idx < 5)
        base |= (uint64_t)pci_read32(d->bus, d->dev, d->fn, (uint8_t)(off + 4)) << 32;
    return base;
}

void pci_enable(const PciDev *d)
{
    uint16_t cmd = pci_read16(d->bus, d->dev, d->fn, 4);
    cmd |= (1 << 1) | (1 << 2) | (1 << 10);
    pci_write32(d->bus, d->dev, d->fn, 4, cmd);
}
