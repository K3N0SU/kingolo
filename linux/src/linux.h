#ifndef KINGOLO_LINUX_H
#define KINGOLO_LINUX_H
#define KINGOLO_EXIT_POWEROFF 10
#define KINGOLO_EXIT_REBOOT 11
void plat_boot(void);
void plat_spawn(const char *cmd);
#endif
