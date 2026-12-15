#include "kernel.h"
#include "plat.h"
#include "arch/io.h"
#include "ui/ui.h"
#include "net/net.h"
#include <stdio.h>

void plat_power_off(void)
{
    kprintf("power: shutting down\n");
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    notify("Shutdown", "ACPI power-off was not accepted. It is safe to turn the machine off.");
}

void plat_reboot(void)
{
    kprintf("power: rebooting\n");
    outb(0xCF9, 0x0E);
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) {}
    outb(0x64, 0xFE);
}

int plat_battery(int *percent, int *charging)
{
    (void)percent;
    (void)charging;
    return 0;
}

int plat_network(char *name, int cap)
{
#ifdef KINGOLO_NO_NET
    (void)name;
    (void)cap;
    return 0;
#else
    if (!net_up()) return 0;
    snprintf(name, (size_t)cap, "Ethernet");
    return 1;
#endif
}
