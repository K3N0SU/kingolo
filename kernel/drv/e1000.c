#include <stdio.h>
#include <string.h>
#include "kernel.h"
#include "drv/e1000.h"
#include "drv/pci.h"
#include "mm/mm.h"

enum {
    REG_CTRL = 0x0000, REG_STATUS = 0x0008, REG_EERD = 0x0014,
    REG_ICR = 0x00C0, REG_IMC = 0x00D8,
    REG_RCTL = 0x0100, REG_TCTL = 0x0400, REG_TIPG = 0x0410,
    REG_RDBAL = 0x2800, REG_RDBAH = 0x2804, REG_RDLEN = 0x2808, REG_RDH = 0x2810, REG_RDT = 0x2818,
    REG_TDBAL = 0x3800, REG_TDBAH = 0x3804, REG_TDLEN = 0x3808, REG_TDH = 0x3810, REG_TDT = 0x3818,
    REG_MTA = 0x5200, REG_RAL0 = 0x5400, REG_RAH0 = 0x5404,
};

#define CTRL_LRST (1u << 3)
#define CTRL_ASDE (1u << 5)
#define CTRL_SLU (1u << 6)
#define CTRL_RST (1u << 26)
#define CTRL_VME (1u << 30)
#define CTRL_PHY_RST (1u << 31)
#define STATUS_LU (1u << 1)

#define RCTL_EN (1u << 1)
#define RCTL_BAM (1u << 15)
#define RCTL_SECRC (1u << 26)

#define TCTL_EN (1u << 1)
#define TCTL_PSP (1u << 3)
#define TCTL_CT(x) ((uint32_t)(x) << 4)
#define TCTL_COLD(x) ((uint32_t)(x) << 12)
#define TCTL_RTLC (1u << 24)

#define DESC_DD 0x01
#define DESC_EOP 0x02
#define TXCMD_EOP 0x01
#define TXCMD_IFCS 0x02
#define TXCMD_RS 0x08

#define RX_N 32
#define TX_N 16
#define BUF_SZ 2048
#define MAX_FRAME 1514

typedef struct {
    uint64_t addr;
    uint16_t len, csum;
    uint8_t status, errors;
    uint16_t special;
} RxDesc;

typedef struct {
    uint64_t addr;
    uint16_t len;
    uint8_t cso, cmd, status, css;
    uint16_t special;
} TxDesc;

_Static_assert(sizeof(RxDesc) == 16 && sizeof(TxDesc) == 16, "descriptor layout");

static volatile uint8_t *mmio;
static volatile RxDesc *rx;
static volatile TxDesc *tx;
static uint8_t *rxbuf, *txbuf;
static unsigned rx_cur, tx_cur;
static uint8_t mac[6];
static int present;
static char name[48];

static inline void barrier(void) { __asm__ volatile("" ::: "memory"); }
static inline void mfence(void) { __asm__ volatile("mfence" ::: "memory"); }

static uint32_t rd(uint32_t reg) { return *(volatile uint32_t *)(mmio + reg); }
static void wr(uint32_t reg, uint32_t v) { *(volatile uint32_t *)(mmio + reg) = v; }

static void spin_ms(unsigned ms)
{
    uint64_t end = time_ms() + ms;
    while (time_ms() < end) __asm__ volatile("pause");
}

static int eeprom_read(uint8_t addr, uint16_t *out)
{
    wr(REG_EERD, (uint32_t)addr << 8 | 1);
    for (int i = 0; i < 100000; i++) {
        uint32_t v = rd(REG_EERD);
        if (v & (1u << 4)) {
            *out = (uint16_t)(v >> 16);
            return 0;
        }
    }
    return -1;
}

static void read_mac(void)
{
    uint32_t lo = rd(REG_RAL0), hi = rd(REG_RAH0);
    if ((hi & (1u << 31)) && (lo || (hi & 0xFFFF))) {
        for (int i = 0; i < 4; i++) mac[i] = (uint8_t)(lo >> (8 * i));
        mac[4] = (uint8_t)hi;
        mac[5] = (uint8_t)(hi >> 8);
        return;
    }
    for (int i = 0; i < 3; i++) {
        uint16_t w = 0;
        eeprom_read((uint8_t)i, &w);
        mac[i * 2] = (uint8_t)w;
        mac[i * 2 + 1] = (uint8_t)(w >> 8);
    }
}

static const uint16_t supported[] = { 0x100E, 0x100F, 0x1004, 0x1015 };

static int match_cb(const PciDev *d, void *ctx)
{
    if (d->vendor != 0x8086) return 0;
    for (size_t i = 0; i < ARRAY_LEN(supported); i++) {
        if (d->device == supported[i]) {
            *(PciDev *)ctx = *d;
            return 1;
        }
    }
    return 0;
}

int e1000_init(void)
{
    PciDev d = { 0 };
    pci_scan(match_cb, &d);
    if (d.vendor != 0x8086) return -1;

    int is_io = 0;
    uint64_t bar = pci_bar(&d, 0, &is_io);
    if (is_io || !bar) {
        kprintf("e1000: BAR0 unusable\n");
        return -1;
    }
    pci_enable(&d);
    mmio = (volatile uint8_t *)(uintptr_t)bar;

    wr(REG_IMC, 0xFFFFFFFF);
    wr(REG_RCTL, 0);
    wr(REG_TCTL, TCTL_PSP);
    spin_ms(2);
    wr(REG_CTRL, rd(REG_CTRL) | CTRL_RST);
    spin_ms(2);
    for (int i = 0; i < 1000 && (rd(REG_CTRL) & CTRL_RST); i++) spin_ms(1);
    wr(REG_IMC, 0xFFFFFFFF);
    (void)rd(REG_ICR);

    uint32_t ctrl = rd(REG_CTRL);
    ctrl &= ~(CTRL_LRST | CTRL_PHY_RST | CTRL_VME);
    ctrl |= CTRL_SLU | CTRL_ASDE;
    wr(REG_CTRL, ctrl);

    read_mac();
    wr(REG_RAL0, (uint32_t)mac[0] | (uint32_t)mac[1] << 8 | (uint32_t)mac[2] << 16 | (uint32_t)mac[3] << 24);
    wr(REG_RAH0, (uint32_t)mac[4] | (uint32_t)mac[5] << 8 | (1u << 31));
    for (int i = 0; i < 128; i++) wr(REG_MTA + i * 4, 0);

    rx = pmm_alloc(1);
    tx = pmm_alloc(1);
    rxbuf = pmm_alloc(RX_N * BUF_SZ / 4096);
    txbuf = pmm_alloc(TX_N * BUF_SZ / 4096);
    if (!rx || !tx || !rxbuf || !txbuf) {
        kprintf("e1000: out of memory for rings\n");
        return -1;
    }
    memset((void *)rx, 0, 4096);
    memset((void *)tx, 0, 4096);

    for (int i = 0; i < RX_N; i++) rx[i].addr = (uint64_t)(uintptr_t)(rxbuf + i * BUF_SZ);
    for (int i = 0; i < TX_N; i++) {
        tx[i].addr = (uint64_t)(uintptr_t)(txbuf + i * BUF_SZ);
        tx[i].status = DESC_DD;
    }
    mfence();

    uint64_t rxa = (uint64_t)(uintptr_t)rx, txa = (uint64_t)(uintptr_t)tx;
    wr(REG_RDBAL, (uint32_t)rxa);
    wr(REG_RDBAH, (uint32_t)(rxa >> 32));
    wr(REG_RDLEN, RX_N * sizeof(RxDesc));
    wr(REG_RDH, 0);
    wr(REG_RDT, RX_N - 1);
    rx_cur = 0;
    wr(REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);

    wr(REG_TDBAL, (uint32_t)txa);
    wr(REG_TDBAH, (uint32_t)(txa >> 32));
    wr(REG_TDLEN, TX_N * sizeof(TxDesc));
    wr(REG_TDH, 0);
    wr(REG_TDT, 0);
    tx_cur = 0;
    wr(REG_TIPG, 10 | 8u << 10 | 6u << 20);
    wr(REG_TCTL, TCTL_EN | TCTL_PSP | TCTL_CT(0x10) | TCTL_COLD(0x40) | TCTL_RTLC);

    for (int i = 0; i < 100 && !e1000_link_up(); i++) spin_ms(10);

    snprintf(name, sizeof name, "8086:%04x at %02x:%02x.%x", d.device, d.bus, d.dev, d.fn);
    present = 1;
    kprintf("e1000: %s mac %02x:%02x:%02x:%02x:%02x:%02x link %s\n", name,
            mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], e1000_link_up() ? "up" : "down");
    return 0;
}

int e1000_present(void) { return present; }
int e1000_link_up(void) { return mmio ? (rd(REG_STATUS) & STATUS_LU) != 0 : 0; }
void e1000_mac(uint8_t out[6]) { memcpy(out, mac, 6); }
const char *e1000_name(void) { return present ? name : "none"; }

int e1000_send(const void *frame, size_t len)
{
    if (!present || len == 0 || len > MAX_FRAME) return -1;
    volatile TxDesc *d = &tx[tx_cur];
    uint64_t deadline = time_ms() + 50;
    while (!(d->status & DESC_DD)) {
        if (time_ms() > deadline) return -1;
        __asm__ volatile("pause");
    }
    memcpy(txbuf + tx_cur * BUF_SZ, frame, len);
    d->len = (uint16_t)len;
    d->cso = 0;
    d->css = 0;
    d->special = 0;
    d->cmd = TXCMD_EOP | TXCMD_IFCS | TXCMD_RS;
    d->status = 0;
    mfence();
    tx_cur = (tx_cur + 1) % TX_N;
    wr(REG_TDT, tx_cur);
    return 0;
}

int e1000_poll(void *buf, size_t cap)
{
    for (;;) {
        if (!present) return 0;
        volatile RxDesc *d = &rx[rx_cur];
        uint8_t st = d->status;
        if (!(st & DESC_DD)) return 0;
        barrier();
        size_t len = d->len;
        int ok = (st & DESC_EOP) && !d->errors && len <= cap && len >= 14;
        if (ok) memcpy(buf, rxbuf + rx_cur * BUF_SZ, len);
        d->status = 0;
        d->errors = 0;
        mfence();
        wr(REG_RDT, rx_cur);
        rx_cur = (rx_cur + 1) % RX_N;
        if (ok) return (int)len;
    }
}
