#ifndef DRV_PCI_H
#define DRV_PCI_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t bus, dev, fn;
    uint16_t vendor, device;
    uint8_t class_code, subclass, prog_if;
} PciDev;

uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off);
void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v);
uint16_t pci_read16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off);
void pci_write16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint16_t v);

int pci_scan(int (*cb)(const PciDev *d, void *ctx), void *ctx);
int pci_find(uint16_t vendor, uint16_t device, PciDev *out);

uint64_t pci_bar(const PciDev *d, int idx, int *is_io);
void pci_enable(const PciDev *d);

#endif
