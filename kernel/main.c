#include "kernel.h"
#include "sec/sec.h"
#include "drv/sensors.h"
#include "net/net.h"
#include "arch/cpu.h"
#include "mm/mm.h"
#include "drv/display.h"
#include "fs/vfs.h"
#include "ui/ui.h"

BootInfo *g_boot;

void kmain(BootInfo *info)
{
    g_boot = info;
    kprintf("\nKingolo %s\n", KINGOLO_VERSION);
    cpu_init();
    time_init();
    kprintf("tsc: %llu MHz\n", (unsigned long long)(tsc_hz() / 1000000));
    pmm_init();
    display_init();
    harden_kernel();
    sensors_init();
    net_init();
    vfs_init();
    shell_run();
}
