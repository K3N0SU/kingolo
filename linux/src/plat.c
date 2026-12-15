#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <time.h>
#include <unistd.h>
#include "kernel.h"
#include "mm/mm.h"
#include "arch/cpu.h"
#include "drv/rtc.h"
#include "drv/sensors.h"
#include "sec/sec.h"
#include "plat.h"
#include "ui/ui.h"
#include "linux.h"

static BootInfo boot;
BootInfo *g_boot = &boot;

static char logbuf[32768];
static size_t loglen;

static void log_append(const char *s, size_t n)
{
    if (n >= sizeof logbuf) { s += n - (sizeof logbuf - 1); n = sizeof logbuf - 1; }
    if (loglen + n >= sizeof logbuf) {
        size_t drop = loglen + n - (sizeof logbuf - 1);
        memmove(logbuf, logbuf + drop, loglen - drop);
        loglen -= drop;
    }
    memcpy(logbuf + loglen, s, n);
    loglen += n;
    logbuf[loglen] = 0;
}

void kprintf(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof buf) n = sizeof buf - 1;
    fwrite(buf, 1, (size_t)n, stderr);
    log_append(buf, (size_t)n);
}

void panic(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("kingolo: fatal: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    abort();
}

const char *klog_text(void) { return logbuf; }

static struct timespec t0;
static uint64_t mhz_hz;

static double since_start(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)(t.tv_sec - t0.tv_sec) * 1000.0 + (double)(t.tv_nsec - t0.tv_nsec) / 1e6;
}

static int read_file(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    return (int)n;
}

static const char *cpuinfo_field(const char *name, char *out, size_t cap)
{
    static char info[65536];
    if (!info[0]) read_file("/proc/cpuinfo", info, sizeof info);
    const char *p = strstr(info, name);
    if (!p) return NULL;
    p = strchr(p, ':');
    if (!p) return NULL;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    size_t n = strcspn(p, "\n");
    if (n >= cap) n = cap - 1;
    memcpy(out, p, n);
    out[n] = 0;
    return out;
}

void time_init(void)
{
    clock_gettime(CLOCK_MONOTONIC, &t0);
    char v[64];
    mhz_hz = cpuinfo_field("cpu MHz", v, sizeof v) ? (uint64_t)(atof(v) * 1e6) : 0;
}

uint64_t time_ms(void) { return (uint64_t)since_start(); }
double time_msf(void) { return since_start(); }
uint64_t tsc_hz(void) { return mhz_hz; }
void cpu_idle_wait(void) { usleep(1000); }

double cpu_load(void)
{
    static unsigned long long pbusy, ptotal;
    static double load;
    static uint64_t last;
    uint64_t now = time_ms();
    if (last && now - last < 500) return load;
    last = now;
    char buf[512];
    if (read_file("/proc/stat", buf, sizeof buf) <= 0) return load;
    unsigned long long u, n, s, idle, io, irq, sirq, steal;
    if (sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &s, &idle, &io, &irq, &sirq, &steal) != 8) return load;
    unsigned long long total = u + n + s + idle + io + irq + sirq + steal, busy = total - idle - io;
    if (ptotal && total > ptotal) load = (double)(busy - pbusy) / (double)(total - ptotal);
    pbusy = busy;
    ptotal = total;
    return load;
}

HeapStats heap_stats(void)
{
    HeapStats h = { 0 };
    unsigned long size = 0, res = 0;
    char buf[128];
    if (read_file("/proc/self/statm", buf, sizeof buf) > 0) sscanf(buf, "%lu %lu", &size, &res);
    long page = sysconf(_SC_PAGESIZE);
    h.used = (size_t)res * (size_t)page;
    h.reserved = (size_t)size * (size_t)page;
    return h;
}

uint64_t pmm_free_bytes(void)
{
    char buf[4096], *p;
    if (read_file("/proc/meminfo", buf, sizeof buf) <= 0 || !(p = strstr(buf, "MemAvailable:"))) return 0;
    return strtoull(p + 13, NULL, 10) * 1024;
}

uint64_t irq_count(int irq)
{
    static char buf[65536];
    if (read_file("/proc/interrupts", buf, sizeof buf) <= 0) return 0;
    char key[16];
    snprintf(key, sizeof key, "\n%3d:", irq);
    char *p = strstr(buf, key);
    if (!p) return 0;
    p += strlen(key);
    uint64_t sum = 0;
    for (;;) {
        while (*p == ' ') p++;
        if (*p < '0' || *p > '9') break;
        sum += strtoull(p, &p, 10);
    }
    return sum;
}

void rtc_read(DateTime *t)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    t->year = tm.tm_year + 1900;
    t->month = tm.tm_mon + 1;
    t->day = tm.tm_mday;
    t->hour = tm.tm_hour;
    t->min = tm.tm_min;
    t->sec = tm.tm_sec;
    t->weekday = tm.tm_wday;
}

static char temp_path[256], model[96];
static int virt;

void sensors_init(void)
{
    char v[256];
    snprintf(model, sizeof model, "%s", cpuinfo_field("model name", v, sizeof v) ? v : "Unknown CPU");
    virt = cpuinfo_field("flags", v, sizeof v) && strstr(v, "hypervisor") != NULL;
    if (!virt) {
        char flags[4096];
        const char *f = cpuinfo_field("flags", flags, sizeof flags);
        virt = f && strstr(f, " hypervisor") != NULL;
    }
    DIR *d = opendir("/sys/class/hwmon");
    struct dirent *e;
    while (d && (e = readdir(d)) && !temp_path[0]) {
        char p[256], name[64];
        snprintf(p, sizeof p, "/sys/class/hwmon/%s/name", e->d_name);
        if (read_file(p, name, sizeof name) <= 0) continue;
        if (!strncmp(name, "coretemp", 8) || !strncmp(name, "k10temp", 7) || !strncmp(name, "zenpower", 8))
            snprintf(temp_path, sizeof temp_path, "/sys/class/hwmon/%s/temp1_input", e->d_name);
    }
    if (d) closedir(d);
    for (int i = 0; i < 16 && !temp_path[0]; i++) {
        char p[128], type[64];
        snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/type", i);
        if (read_file(p, type, sizeof type) <= 0) break;
        if (strstr(type, "x86_pkg_temp") || strstr(type, "cpu") || strstr(type, "acpitz"))
            snprintf(temp_path, sizeof temp_path, "/sys/class/thermal/thermal_zone%d/temp", i);
    }
    kprintf("sensors: %s, %ld threads, temperature %s\n", model, sysconf(_SC_NPROCESSORS_ONLN), temp_path[0] ? temp_path : "unavailable");
}

float sensors_cpu_temp(void)
{
    char v[32];
    if (!temp_path[0] || read_file(temp_path, v, sizeof v) <= 0) return -1;
    return (float)atol(v) / 1000.0f;
}

const char *sensors_cpu_model(void) { return model; }
int sensors_threads(void) { return (int)sysconf(_SC_NPROCESSORS_ONLN); }
int sensors_virtual(void) { return virt; }

static Hardening hard;

void harden_kernel(void)
{
    char f[4096];
    hard.nx = cpuinfo_field("flags", f, sizeof f) && strstr(f, " nx") != NULL;
    hard.wx = 1;
    hard.wp = 1;
}

const Hardening *hardening(void) { return &hard; }

void random_bytes(void *out, size_t n)
{
    uint8_t *p = out;
    while (n) {
        ssize_t r = getrandom(p, n, 0);
        if (r < 0) { if (errno == EINTR) continue; abort(); }
        p += r;
        n -= (size_t)r;
    }
}

const char *random_source(void) { return "Linux getrandom()"; }

static char cfgdir[512];

static void mkdirs(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(tmp, 0700); *p = '/'; }
    mkdir(tmp, 0700);
}

int nvram_save(const void *data, size_t len)
{
    char path[600], tmp[620];
    snprintf(path, sizeof path, "%s/saved.rk", cfgdir);
    if (!len) return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
    mkdirs(cfgdir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    int ok = fwrite(data, 1, len, f) == len;
    ok &= fflush(f) == 0 && fsync(fileno(f)) == 0;
    fclose(f);
    if (!ok || rename(tmp, path)) return -1;
    return 0;
}

int nvram_clear(void) { return nvram_save(NULL, 0); }

static void add_file(const char *src, const char *as)
{
    if (boot.nfiles >= MAX_BOOT_FILES) return;
    FILE *f = fopen(src, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *data = n > 0 && n < (256L << 20) ? malloc((size_t)n) : NULL;
    if (data && fread(data, 1, (size_t)n, f) == (size_t)n) {
        BootFile *b = &boot.files[boot.nfiles++];
        snprintf(b->path, sizeof b->path, "%s", as);
        b->data = data;
        b->size = (uint64_t)n;
    } else {
        free(data);
    }
    fclose(f);
}

static void add_dir(const char *dir, const char *as)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char src[512], dst[128];
        snprintf(src, sizeof src, "%s/%s", dir, e->d_name);
        snprintf(dst, sizeof dst, "%s/%s", as, e->d_name);
        struct stat st;
        if (!stat(src, &st) && S_ISREG(st.st_mode)) add_file(src, dst);
    }
    if (d) closedir(d);
}

void plat_boot(void)
{
    const char *home = getenv("HOME");
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) snprintf(cfgdir, sizeof cfgdir, "%s/kingolo", xdg);
    else snprintf(cfgdir, sizeof cfgdir, "%s/.config/kingolo", home ? home : "/tmp");
    struct sysinfo si;
    if (!sysinfo(&si)) boot.total_bytes = (uint64_t)si.totalram * si.mem_unit;

    const char *share = getenv("KINGOLO_DATA");
    if (!share) share = "/usr/share/kingolo";
    char p[512];
    snprintf(p, sizeof p, "%s/config/shell.rk", share);
    add_file(p, "config/shell.rk");
    snprintf(p, sizeof p, "%s/wallpapers", share);
    add_dir(p, "wallpapers");
    if (home) {
        snprintf(p, sizeof p, "%s/Pictures", home);
        add_dir(p, "wallpapers");
        snprintf(p, sizeof p, "%s/Wallpapers", home);
        add_dir(p, "wallpapers");
    }
    snprintf(p, sizeof p, "%s/saved.rk", cfgdir);
    add_file(p, "config/saved.rk");
    harden_kernel();
}

void theme_autosave(void);

void plat_power_off(void)
{
    theme_autosave();
    kprintf("power: shutting down\n");
    exit(KINGOLO_EXIT_POWEROFF);
}

void plat_reboot(void)
{
    theme_autosave();
    kprintf("power: rebooting\n");
    exit(KINGOLO_EXIT_REBOOT);
}

static int read_int_file(const char *path, int *out)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int ok = fscanf(f, "%d", out) == 1;
    fclose(f);
    return ok ? 0 : -1;
}

int plat_battery(int *percent, int *charging)
{
    DIR *d = opendir("/sys/class/power_supply");
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    char p[320], type[32];
    while ((e = readdir(d)) && !found) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/type", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        type[0] = 0;
        if (!fgets(type, sizeof type, f)) type[0] = 0;
        fclose(f);
        if (strncmp(type, "Battery", 7)) continue;
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/scope", e->d_name);
        f = fopen(p, "r");
        if (f) {
            char sc[16] = "";
            if (fgets(sc, sizeof sc, f) && !strncmp(sc, "Device", 6)) { fclose(f); continue; }
            fclose(f);
        }
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/capacity", e->d_name);
        if (read_int_file(p, percent)) continue;
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/status", e->d_name);
        f = fopen(p, "r");
        char st[32] = "";
        if (f) { if (!fgets(st, sizeof st, f)) st[0] = 0; fclose(f); }
        *charging = !strncmp(st, "Charging", 8) || !strncmp(st, "Full", 4);
        found = 1;
    }
    closedir(d);
    return found;
}

int plat_network(char *name, int cap)
{
    DIR *d = opendir("/sys/class/net");
    if (!d) return 0;
    struct dirent *e;
    int kind = 0;
    char p[320], st[16];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "lo")) continue;
        snprintf(p, sizeof p, "/sys/class/net/%s/operstate", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        st[0] = 0;
        if (!fgets(st, sizeof st, f)) st[0] = 0;
        fclose(f);
        if (strncmp(st, "up", 2)) continue;
        snprintf(p, sizeof p, "/sys/class/net/%s/wireless", e->d_name);
        struct stat sb;
        int wifi = stat(p, &sb) == 0;
        if (wifi || !kind) {
            kind = wifi ? 2 : 1;
            snprintf(name, (size_t)cap, "%s", wifi ? "Wi-Fi" : "Ethernet");
        }
    }
    closedir(d);
    return kind;
}
