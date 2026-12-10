/* Precise Clock - pure logic (no Windows calls), unit-tested on Linux. MIT License, Copyright (c) 2026 zmlworks */
#ifndef CLOGIC_H
#define CLOGIC_H
#include <stddef.h>

#define CL_TICK  10000000LL     /* FILETIME units (100 ns) per second */
#define CL_SR    22050          /* alarm sample rate */

/* NTP timestamps (seconds since 1900 << 32 | fraction) <-> FILETIME ticks (since 1601) */
long long cl_ntp_to_ft(unsigned long long ntp);
unsigned long long cl_ft_to_ntp(long long ft);
/* t1 client send, t2 server receive, t3 server send, t4 client receive (all ticks) */
void cl_ntp_offset(long long t1, long long t2, long long t3, long long t4, long long *offset, long long *rtt);
/* 0 = never synced, 1 = stale or poor round trip, 2 = healthy */
int cl_sync_health(int synced, long long age_ms, long long rtt_ms, long long interval_ms);

/* second-clock offset is kept in hundredths of a second (cs) */
int cl_round_cs(long long ms);                 /* ms -> 0.01 s, half away from zero */
int cl_set_offset_cs(long long precise_ms);    /* SET: target shows :00 now -> offset to the nearest minute */
void cl_fmt_diff(wchar_t *s, size_t n, int cs);          /* "+2.35秒" "−14時間" "+5時間30分" "+1分2.5秒" "±0秒" */
void cl_split_cs(int cs, int *neg, int *h, int *m, int *scs);   /* cs -> sign, hours, minutes, seconds in cs */
int cl_hms_to_cs(int neg, int h, int m, long long scs);
long long cl_parse_cs(const wchar_t *s);                  /* "2.345" -> 235 (seconds text to hundredths, rounded; junk is ignored) */

/* alarms: hm = minutes of day, days bit0 = Sunday .. bit6 = Saturday, 0 = once, 0x7F = every day */
typedef struct { int on, hm, days, conv; } Alarm;   /* conv: converted by an offset change, shown green until it next rings */
long long cl_days_from_civil(int y, int m, int d);       /* days since 1970-01-01 */
/* The offset clock's offset moved by delta_cs: shift the alarm by the delta rounded to whole minutes, so it rings at the same
   absolute moment (weekdays rotate when the day wraps). Returns the minutes applied; 0 leaves the alarm untouched. */
int cl_alarm_shift(Alarm *a, int delta_cs);
long long cl_alarm_next(const Alarm *a, long long wall);  /* next fire strictly after wall (local seconds since 1970) */
void cl_days_label(wchar_t *s, size_t n, int days);       /* "一回" "毎日" "平日" "土日" "月水金" */
int cl_day_bit(int k);                                    /* button k (0 = 月 .. 6 = 日) -> bit */

/* alarm sound: "pi-pi-pi-pi" piezo-like beep, 1 s cycle */
short cl_beep_sample(long long n);
#endif
