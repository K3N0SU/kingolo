#include "kernel.h"
#include "arch/io.h"
#include "drv/rtc.h"

static uint8_t cmos(uint8_t reg)
{
    outb(0x70, reg);
    return inb(0x71);
}

static int bcd(int v) { return (v & 15) + (v >> 4) * 10; }

static int weekday(int y, int m, int d)
{
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

void rtc_read(DateTime *out)
{
    static DateTime cached;
    static uint64_t last = (uint64_t)-1;
    uint64_t now = time_ms();
    if (last != (uint64_t)-1 && now - last < 500) {
        *out = cached;
        return;
    }
    last = now;
    for (int i = 0; i < 1000 && (cmos(0x0A) & 0x80); i++) {}
    int sec = cmos(0x00), min = cmos(0x02), hour = cmos(0x04), day = cmos(0x07), mon = cmos(0x08), year = cmos(0x09);
    uint8_t b = cmos(0x0B);
    if (!(b & 0x04)) {
        sec = bcd(sec);
        min = bcd(min);
        int pm = hour & 0x80;
        hour = bcd(hour & 0x7F) | pm;
        day = bcd(day);
        mon = bcd(mon);
        year = bcd(year);
    }
    if (!(b & 0x02) && (hour & 0x80)) hour = ((hour & 0x7F) + 12) % 24;
    cached.sec = sec;
    cached.min = min;
    cached.hour = hour & 0x7F;
    cached.day = day;
    cached.month = mon;
    cached.year = 2000 + year;
    cached.weekday = weekday(cached.year, mon, day);
    *out = cached;
}
