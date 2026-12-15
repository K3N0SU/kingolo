#ifndef DRV_RTC_H
#define DRV_RTC_H
typedef struct { int year, month, day, hour, min, sec, weekday; } DateTime;
void rtc_read(DateTime *t);
#endif
