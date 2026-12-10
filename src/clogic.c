/* Precise Clock - pure logic. MIT License, Copyright (c) 2026 zmlworks */
#include <math.h>
#include <stdio.h>
#include <wchar.h>
#include "clogic.h"

#define NTP_EPOCH_SEC 9435484800LL   /* 1601-01-01 -> 1900-01-01 */

long long cl_ntp_to_ft(unsigned long long ntp)
{
    long long sec = (long long)(ntp >> 32), frac = (long long)(ntp & 0xFFFFFFFFu);
    return (sec + NTP_EPOCH_SEC) * CL_TICK + ((frac * CL_TICK + 0x80000000LL) >> 32);
}
unsigned long long cl_ft_to_ntp(long long ft)
{
    long long t = ft - NTP_EPOCH_SEC * CL_TICK;
    unsigned long long sec = (unsigned long long)(t / CL_TICK), sub = (unsigned long long)(t % CL_TICK);
    return sec << 32 | ((sub << 32) + CL_TICK / 2) / CL_TICK;
}
void cl_ntp_offset(long long t1, long long t2, long long t3, long long t4, long long *offset, long long *rtt)
{
    *offset = ((t2 - t1) + (t3 - t4)) / 2;
    *rtt = (t4 - t1) - (t3 - t2);
}
int cl_sync_health(int synced, long long age_ms, long long rtt_ms, long long interval_ms)
{
    if (!synced) return 0;
    return age_ms <= 2 * interval_ms + 10 * 60000LL && rtt_ms <= 200 ? 2 : 1;
}

int cl_round_cs(long long ms)
{
    return (int)(ms >= 0 ? (ms + 5) / 10 : -((-ms + 5) / 10));
}
int cl_set_offset_cs(long long precise_ms)
{
    long long r = precise_ms % 60000;            /* ms into the minute */
    if (r < 0) r += 60000;
    return cl_round_cs(r < 30000 ? -r : 60000 - r);
}
void cl_split_cs(int cs, int *neg, int *h, int *m, int *scs)
{
    long long a = cs < 0 ? -(long long)cs : cs;
    *neg = cs < 0;
    *h = (int)(a / 360000);
    *m = (int)(a / 6000 % 60);
    *scs = (int)(a % 6000);
}
int cl_hms_to_cs(int neg, int h, int m, long long scs)
{
    long long v = h * 360000LL + m * 6000LL + scs;
    if (v > 99LL * 360000) v = 99LL * 360000;
    return (int)(neg ? -v : v);
}
long long cl_parse_cs(const wchar_t *s)
{
    long long ip = 0, cs = 0;
    int nf = 0, dot = 0, third = 0;
    for (; *s; s++) {
        if (*s == L'.') dot = 1;
        else if (*s >= L'0' && *s <= L'9') {
            int d = *s - L'0';
            if (!dot) { if (ip < 1000000) ip = ip * 10 + d; }
            else if (nf < 2) { cs = cs * 10 + d; nf++; }
            else if (nf == 2) { third = d; nf++; }
        }
    }
    if (nf == 1) cs *= 10;
    return ip * 100 + cs + (third >= 5);
}
void cl_fmt_diff(wchar_t *s, size_t n, int cs)
{
    int neg, h, m, sc, f;
    size_t j = 0;
    cl_split_cs(cs, &neg, &h, &m, &sc);
    if (!cs) { swprintf(s, n, L"±0秒"); return; }
    j += swprintf(s + j, n - j, L"%ls", neg ? L"−" : L"+");
    if (h) j += swprintf(s + j, n - j, L"%d時間", h);
    if (m) j += swprintf(s + j, n - j, L"%d分", m);
    f = sc % 100;
    if (sc || (!h && !m)) {
        if (!f) swprintf(s + j, n - j, L"%d秒", sc / 100);
        else if (f % 10 == 0) swprintf(s + j, n - j, L"%d.%d秒", sc / 100, f / 10);
        else swprintf(s + j, n - j, L"%d.%02d秒", sc / 100, f);
    }
}

long long cl_days_from_civil(int y, int m, int d)   /* H. Hinnant's algorithm */
{
    long long era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
int cl_alarm_shift(Alarm *a, int delta_cs)
{
    int mins = delta_cs >= 0 ? (delta_cs + 3000) / 6000 : -((-delta_cs + 3000) / 6000), t = a->hm + mins, d = t / 1440, k, nd = 0;
    if (!mins) return 0;
    if (t % 1440 < 0) d--;
    a->hm = ((t % 1440) + 1440) % 1440;
    d = ((d % 7) + 7) % 7;
    if (a->days) for (k = 0; k < 7; k++) if (a->days >> k & 1) nd |= 1 << (k + d) % 7;
    if (a->days) a->days = nd;
    a->conv = 1;
    return mins;
}
long long cl_alarm_next(const Alarm *a, long long wall)
{
    long long day = wall / 86400, t;
    int k;
    for (k = 0; k <= 8; k++) {
        t = (day + k) * 86400 + a->hm * 60LL;
        if (t <= wall) continue;
        if (a->days == 0 || a->days & (1 << (int)((day + k + 4) % 7))) return t;   /* 1970-01-01 was a Thursday */
    }
    return -1;
}
int cl_day_bit(int k) { return 1 << ((k + 1) % 7); }
void cl_days_label(wchar_t *s, size_t n, int days)
{
    static const wchar_t *nm = L"月火水木金土日";
    size_t j = 0;
    int k;
    if (days == 0) { swprintf(s, n, L"一回"); return; }
    if (days == 0x7F) { swprintf(s, n, L"毎日"); return; }
    if (days == 0x3E) { swprintf(s, n, L"平日"); return; }
    if (days == 0x41) { swprintf(s, n, L"土日"); return; }
    for (k = 0; k < 7 && j + 1 < n; k++) if (days & cl_day_bit(k)) s[j++] = nm[k];
    s[j] = 0;
}

short cl_beep_sample(long long n)
{
    const double PI = 3.14159265358979;
    long long p = n % CL_SR;                     /* 1 s cycle: 4 beeps of 70 ms every 130 ms */
    long long b = p / (CL_SR * 130 / 1000), q = p % (CL_SR * 130 / 1000), len = CL_SR * 70 / 1000, ramp = CL_SR * 3 / 1000;
    double t = (double)n / CL_SR, env, v;
    if (b >= 4 || q >= len) return 0;
    env = q < ramp ? (double)q / ramp : q > len - ramp ? (double)(len - q) / ramp : 1;
    v = sin(2 * PI * 2048 * t) + 0.25 * sin(2 * PI * 6144 * t);   /* piezo-ish: fundamental + 3rd harmonic */
    return (short)lrint(v / 1.25 * env * 0.40 * 32767);
}
