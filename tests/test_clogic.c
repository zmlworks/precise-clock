/* Unit tests for clogic.c (Linux/macOS C compiler). */
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <locale.h>
#include "../src/clogic.h"

static int fails, runs;
#define EQ(a, b) do { long long A_ = (a), B_ = (b); runs++; if (A_ != B_) { fails++; printf("FAIL %s:%d %s = %lld, want %lld\n", __FILE__, __LINE__, #a, A_, B_); } } while (0)
#define SEQ(a, b) do { runs++; if (wcscmp(a, b)) { fails++; printf("FAIL %s:%d got \"%ls\" want \"%ls\"\n", __FILE__, __LINE__, a, b); } } while (0)
#define MIN 60000LL

static void test_set(void)
{
    long long base = 1700000040000LL;   /* a whole minute (ms) */
    EQ(base % MIN, 0);
    EQ(cl_set_offset_ds(base), 0);
    EQ(cl_set_offset_ds(base + 2300), -23);    /* target hit :00 when precise was :02.3 -> target is 2.3 s behind */
    EQ(cl_set_offset_ds(base - 1700), 17);     /* precise :58.3 -> target 1.7 s ahead */
    EQ(cl_set_offset_ds(base + 29949), -299);
    EQ(cl_set_offset_ds(base + 29999), -300);
    EQ(cl_set_offset_ds(base + 30000), 300);   /* exactly half: rounds to the next minute */
    EQ(cl_set_offset_ds(base + 30001), 300);
    EQ(cl_set_offset_ds(base + 59951), 0);
    EQ(cl_set_offset_ds(base + 59949), 1);
    EQ(cl_set_offset_ds(base + 40), 0);
    EQ(cl_set_offset_ds(base + 50), -1);
    EQ(cl_set_offset_ds(-1000), 10);           /* negative input stays sane */
}
static void test_ds(void)
{
    wchar_t s[32];
    int ds = 0, i;
    EQ(cl_round_ds(0), 0); EQ(cl_round_ds(49), 0); EQ(cl_round_ds(50), 1); EQ(cl_round_ds(-50), -1); EQ(cl_round_ds(-149), -1);
    for (i = 0; i < 10; i++) ds += 1;         /* ten +0.1 s presses = exactly +1 s, no float drift */
    EQ(ds, 10);
    ds = -23 + 10 - 1;
    EQ(ds, -14);
    cl_fmt_offset(s, 32, 0); SEQ(s, L"±0秒");
    cl_fmt_offset(s, 32, -23); SEQ(s, L"−2.3秒");
    cl_fmt_offset(s, 32, 23); SEQ(s, L"+2.3秒");
    cl_fmt_offset(s, 32, -1); SEQ(s, L"−0.1秒");
    cl_fmt_offset(s, 32, 120); SEQ(s, L"+12秒");
    cl_fmt_zone_diff(s, 32, -14 * 60); SEQ(s, L"−14時間");
    cl_fmt_zone_diff(s, 32, -210); SEQ(s, L"−3時間30分");
    cl_fmt_zone_diff(s, 32, 60); SEQ(s, L"+1時間");
    cl_fmt_zone_diff(s, 32, 0); SEQ(s, L"±0時間");
}
static void test_ntp(void)
{
    long long t = 133000000000000000LL, off, rtt;   /* 2022-06 in FILETIME */
    unsigned long long n = cl_ft_to_ntp(t);
    long long d = cl_ntp_to_ft(n) - t;
    EQ(d >= -1 && d <= 1, 1);                       /* round trip within 100 ns */
    EQ(cl_ntp_to_ft(0), 9435484800LL * CL_TICK);    /* NTP era 0 = 1900-01-01 */
    EQ(cl_ntp_to_ft(1ULL << 31), 9435484800LL * CL_TICK + CL_TICK / 2);   /* fraction 0.5 s */
    /* server 250 ms ahead, 20 ms each way, 1 ms server processing */
    cl_ntp_offset(t, t + 200000 + 2500000, t + 210000 + 2500000, t + 410000, &off, &rtt);
    EQ(off, 2500000); EQ(rtt, 400000);
    /* asymmetric path: 30 ms out, 10 ms back, client 1 s ahead */
    cl_ntp_offset(t, t + 300000 - CL_TICK, t + 300000 - CL_TICK, t + 400000, &off, &rtt);
    EQ(off, -CL_TICK + 100000); EQ(rtt, 400000);   /* error is half the asymmetry (10 ms) */
    EQ(cl_sync_health(0, 0, 10, 3600000), 0);
    EQ(cl_sync_health(1, 60000, 15, 3600000), 2);
    EQ(cl_sync_health(1, 60000, 201, 3600000), 1);
    EQ(cl_sync_health(1, 3 * 3600000LL, 15, 3600000), 1);
}
static void test_alarm(void)
{
    long long thu = cl_days_from_civil(2026, 12, 10) * 86400;   /* Thursday 2026-12-10 00:00 */
    Alarm a = { 1, 7 * 60 + 30, 0 };
    wchar_t s[16];
    EQ(cl_days_from_civil(1970, 1, 1), 0);
    EQ(cl_days_from_civil(2000, 3, 1), 11017);
    EQ((cl_days_from_civil(2026, 12, 10) + 4) % 7, 4);           /* Thursday */
    EQ(cl_alarm_next(&a, thu + 3600), thu + 27000);              /* once, later today */
    EQ(cl_alarm_next(&a, thu + 27000), thu + 86400 + 27000);     /* exactly at fire -> tomorrow */
    EQ(cl_alarm_next(&a, thu + 26999), thu + 27000);
    a.days = 0x7F;
    EQ(cl_alarm_next(&a, thu + 30000), thu + 86400 + 27000);
    a.days = 0x3E;                                               /* weekdays */
    EQ(cl_alarm_next(&a, thu + 86400 + 30000), thu + 4 * 86400 + 27000);   /* Fri after 7:30 -> Mon */
    a.days = 1;                                                  /* Sunday only */
    EQ(cl_alarm_next(&a, thu), thu + 3 * 86400 + 27000);
    EQ(cl_alarm_next(&a, thu + 3 * 86400 + 27000), thu + 10 * 86400 + 27000);   /* a week later */
    a.days = 1 << 4; a.hm = 0;                                   /* Thursday 00:00, asked at Thu 00:00:00 -> next week */
    EQ(cl_alarm_next(&a, thu), thu + 7 * 86400);
    a.hm = 23 * 60 + 59; a.days = 1 << 6;                        /* Saturday 23:59 */
    EQ(cl_alarm_next(&a, thu), thu + 2 * 86400 + 86340);
    EQ(cl_day_bit(0), 2); EQ(cl_day_bit(6), 1);
    cl_days_label(s, 16, 0); SEQ(s, L"一回");
    cl_days_label(s, 16, 0x7F); SEQ(s, L"毎日");
    cl_days_label(s, 16, 0x3E); SEQ(s, L"平日");
    cl_days_label(s, 16, 0x41); SEQ(s, L"土日");
    cl_days_label(s, 16, 2 | 8 | 32); SEQ(s, L"月水金");
    cl_days_label(s, 16, 1 | 2); SEQ(s, L"月日");
}
static void test_beep(void)
{
    long long n, on = 0, peak = 0;
    for (n = 0; n < CL_SR; n++) { int v = cl_beep_sample(n); if (v) on++; if (v > peak) peak = v; if (-v > peak) peak = -v; }
    EQ(on > CL_SR * 250 / 1000 && on < CL_SR * 290 / 1000, 1);   /* 4 x 70 ms of sound per second */
    EQ(peak < 32767 / 2 && peak > 32767 / 4, 1);
    EQ(cl_beep_sample(CL_SR * 600 / 1000), 0);                  /* quiet tail */
    EQ(cl_beep_sample(0), 0);                                    /* starts from silence (ramp) */
}
int main(void)
{
    setlocale(LC_ALL, "C.UTF-8");
    test_set(); test_ds(); test_ntp(); test_alarm(); test_beep();
    printf("%d checks, %d failed\n", runs, fails);
    return fails != 0;
}
