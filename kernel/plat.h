#ifndef PLAT_H
#define PLAT_H
void plat_power_off(void);
void plat_reboot(void);
int plat_battery(int *percent, int *charging);
int plat_network(char *name, int cap);
#endif
