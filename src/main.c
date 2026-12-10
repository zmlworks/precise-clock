/*
 * 精確時計 (Precise Clock) - a 7-segment desk clock for Windows that keeps its own NTP offset.
 * Win32 + GDI+ (flat API), no runtime needed.  MIT License, Copyright (c) 2026 zmlworks
 * The OS clock is never changed: shown time = system time + offset measured by SNTP.
 */
#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <math.h>
#include <stdio.h>
#include "clogic.h"

#define APPNAME L"精確時計"
#define ARGB(a, r, g, b) ((ARGB)(((DWORD)(a) << 24) | ((DWORD)(r) << 16) | ((DWORD)(g) << 8) | (DWORD)(b)))
#define WM_APP_SYNC (WM_APP + 1)
#define MS 10000LL              /* FILETIME ticks per ms */
#define CS 100000LL             /* FILETIME ticks per 0.01 s */
#define JUMP_LIMIT (50 * MS)    /* OS clock moved against the steady clock by more than this -> it was set */
#define VERT_W 40               /* vertical date: month over day, the 24H / AM / PM legends between them */
#define TD_W 37                  /* hour and minute digits */
#define TD_H 62
#define SD_W 19                  /* seconds digits */
#define SD_H 34
#define PIE 14
#define MAXA 8                   /* alarms per clock */
#define MAXP 24                  /* presets shown in the menu */

/* ---------- buttons ---------- */
enum { B_PIN, B_CLOSE, B_P1S, B_M1S, B_SET, B_P01, B_M01, B_OK, B_COUNT };
typedef struct { float x, y, w, h; } RF;
static RF gBtn[B_COUNT], gLcd[2], gMini[2][MAXA], gPie[2], gSecR[2], gReg[2];
static float gW = 251, gH = 200;

/* ---------- state ---------- */
static HWND gWnd;
static HINSTANCE gInst;
static struct { int cs; wchar_t name[16]; } gS;   /* second clock: difference from the precise clock (0.01 s) and a name */
static Alarm gA[2][MAXA];
static int gAN[2];                 /* alarms per clock */
static long long gNext[2][MAXA];
static int gShowDate = 1, gShowWeek = 1, gShowPie = 1, gH24, gVert, gShow[2] = { 1, 1 }, gTop, gAdj, gRing = -1, gRingA, gTest;
static int gCsBase;   /* the offset the offset clock's alarms are written for */
static int gHover = -1, gPress = -1, gSyncMin = 60;
static float gScale = 1;
static wchar_t gIni[MAX_PATH], gServer[128] = L"ntp.nict.jp";
static long long gNow, gLastSec[2];
static int gLastStep[2];
/* time sync */
static long long gOff;                       /* precise - system, ticks */
static int gSynced, gHaveErr;
static long long gSyncMono, gRtt, gJSys, gJMono, gLastAutoSync = -(1LL << 60);
static volatile LONG gBusy;
static GpFontFamily *gFam;
enum { TM_TICK = 1, TM_SYNC, TM_RINGEND };

static long long SysFt(void)
{
    FILETIME f;
    GetSystemTimePreciseAsFileTime(&f);
    return (long long)((ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime);
}
static VOID (WINAPI *pQITP)(PULONGLONG);
static long long Mono(void)   /* steady clock that keeps counting across sleep (interrupt time), ticks */
{
    ULONGLONG v;
    LARGE_INTEGER c, f;
    if (pQITP) { pQITP(&v); return (long long)v; }
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return c.QuadPart / f.QuadPart * CL_TICK + c.QuadPart % f.QuadPart * CL_TICK / f.QuadPart;
}
static long long PreciseFt(void) { return SysFt() + gOff; }
static long long ClockFt(int i, long long now) { return now + (i ? gS.cs * CS : 0); }

static int Visible(int i) { return gShow[i]; }
static int ClockLocal(int i, long long now, SYSTEMTIME *lt)
{
    long long ft = ClockFt(i, now);
    FILETIME f = { (DWORD)ft, (DWORD)((ULONGLONG)ft >> 32) };
    SYSTEMTIME u;
    FileTimeToSystemTime(&f, &u);
    return SystemTimeToTzSpecificLocalTime(NULL, &u, lt);
}
static long long Wall(const SYSTEMTIME *t)
{
    return cl_days_from_civil(t->wYear, t->wMonth, t->wDay) * 86400 + t->wHour * 3600 + t->wMinute * 60 + t->wSecond;
}

/* ---------- ini (UTF-16 next to the exe, so Japanese names survive) ---------- */
static int IniInt(const wchar_t *sec, const wchar_t *key, int def)
{
    wchar_t b[32];
    GetPrivateProfileStringW(sec, key, L"", b, 32, gIni);
    return b[0] ? _wtoi(b) : def;
}
static void IniPut(const wchar_t *sec, const wchar_t *key, int v)
{
    wchar_t b[16];
    swprintf(b, 16, L"%d", v);
    WritePrivateProfileStringW(sec, key, b, gIni);
}
static const wchar_t *AS[2] = { L"Alarm1", L"Alarm2" };
static void Load(void)
{
    wchar_t *p;
    int i, k;
    GetModuleFileNameW(NULL, gIni, MAX_PATH);
    if ((p = wcsrchr(gIni, L'\\'))) lstrcpyW(p + 1, L"PreciseClock.ini");
    GetPrivateProfileStringW(L"Clock", L"Server", L"ntp.nict.jp", gServer, 128, gIni);
    gSyncMin = IniInt(L"Clock", L"SyncMinutes", 60);
    if (gSyncMin < 10) gSyncMin = 10;
    gShowDate = IniInt(L"Clock", L"ShowDate", 1);
    gShowWeek = IniInt(L"Clock", L"ShowWeek", 1);
    gShowPie = IniInt(L"Clock", L"ShowPie", 1);
    gH24 = IniInt(L"Clock", L"H24", 0);
    gVert = IniInt(L"Clock", L"VerticalDate", 0);
    gShow[0] = IniInt(L"Clock", L"ShowPrecise", 1);
    gShow[1] = IniInt(L"Clock", L"ShowSecond", 1);
    if (!gShow[0] && !gShow[1]) gShow[0] = gShow[1] = 1;
    gTop = IniInt(L"Clock", L"Topmost", 0);
    gS.cs = gCsBase = IniInt(L"Second", L"Centis", 0);
    GetPrivateProfileStringW(L"Second", L"Name", L"", gS.name, 16, gIni);
    for (i = 0; i < 2; i++) {
        gAN[i] = IniInt(AS[i], L"Count", 0);
        if (gAN[i] < 0) gAN[i] = 0;
        if (gAN[i] > MAXA) gAN[i] = MAXA;
        for (k = 0; k < gAN[i]; k++) {
            wchar_t key[16];
            int t;
            swprintf(key, 16, L"Time%d", k + 1); t = IniInt(AS[i], key, 700);
            gA[i][k].hm = (t / 100 % 24) * 60 + t % 100 % 60;
            swprintf(key, 16, L"On%d", k + 1); gA[i][k].on = IniInt(AS[i], key, 1) != 0;
            swprintf(key, 16, L"Days%d", k + 1); gA[i][k].days = IniInt(AS[i], key, 0x7F) & 0x7F;
            swprintf(key, 16, L"Conv%d", k + 1); gA[i][k].conv = IniInt(AS[i], key, 0) != 0;
        }
    }
}
static void Save(void)
{
    HANDLE f;
    int i, k;
    if (!gIni[0]) return;
    if (GetFileAttributesW(gIni) == INVALID_FILE_ATTRIBUTES &&
        (f = CreateFileW(gIni, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL)) != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(f, "\xFF\xFE", 2, &w, NULL);   /* UTF-16LE BOM: the profile API then keeps Unicode */
        CloseHandle(f);
    }
    WritePrivateProfileStringW(L"Clock", L"Server", gServer, gIni);
    IniPut(L"Clock", L"SyncMinutes", gSyncMin);
    IniPut(L"Clock", L"ShowDate", gShowDate);
    IniPut(L"Clock", L"ShowWeek", gShowWeek);
    IniPut(L"Clock", L"ShowPie", gShowPie);
    IniPut(L"Clock", L"H24", gH24);
    IniPut(L"Clock", L"VerticalDate", gVert);
    IniPut(L"Clock", L"ShowPrecise", gShow[0]);
    IniPut(L"Clock", L"ShowSecond", gShow[1]);
    IniPut(L"Clock", L"Topmost", gTop);
    IniPut(L"Second", L"Centis", gS.cs);
    WritePrivateProfileStringW(L"Second", L"Name", gS.name, gIni);
    for (i = 0; i < 2; i++) {
        WritePrivateProfileStringW(AS[i], NULL, NULL, gIni);   /* rewritten whole, so deleted alarms leave no keys */
        IniPut(AS[i], L"Count", gAN[i]);
        for (k = 0; k < gAN[i]; k++) {
            wchar_t key[16];
            swprintf(key, 16, L"On%d", k + 1); IniPut(AS[i], key, gA[i][k].on);
            swprintf(key, 16, L"Time%d", k + 1); IniPut(AS[i], key, gA[i][k].hm / 60 * 100 + gA[i][k].hm % 60);
            swprintf(key, 16, L"Days%d", k + 1); IniPut(AS[i], key, gA[i][k].days);
            swprintf(key, 16, L"Conv%d", k + 1); IniPut(AS[i], key, gA[i][k].conv);
        }
    }
}
/* OK in the adjust panel or the name dialog: the current name and difference become a preset (no name: the 無題 slot) */
static void SavePreset(void)
{
    Save();
    if (gS.name[0]) IniPut(L"Presets", gS.name, gS.cs);
    else IniPut(L"Untitled", L"Centis", gS.cs);
}

/* ---------- sound (synthesized, waveOut) ---------- */
#define ABUF (CL_SR / 10)
static HWAVEOUT gAWo;
static WAVEHDR gAH[4];
static short gABuf[4][ABUF];
static long long gASamp;
static const WAVEFORMATEX gFmt = { WAVE_FORMAT_PCM, 1, CL_SR, CL_SR * 2, 2, 16, 0 };
static void SoundFill(WAVEHDR *h)
{
    short *b = (short *)h->lpData;
    int n;
    for (n = 0; n < ABUF; n++) b[n] = cl_beep_sample(gASamp + n);
    gASamp += ABUF;
}
static void SoundStart(void)
{
    int i;
    if (gAWo) return;   /* already sounding (alarm and TEST share it) */
    if (waveOutOpen(&gAWo, WAVE_MAPPER, &gFmt, (DWORD_PTR)gWnd, 0, CALLBACK_WINDOW)) { gAWo = NULL; return; }
    gASamp = 0;
    for (i = 0; i < 4; i++) {
        gAH[i] = (WAVEHDR){ .lpData = (LPSTR)gABuf[i], .dwBufferLength = sizeof gABuf[i] };
        SoundFill(&gAH[i]);
        waveOutPrepareHeader(gAWo, &gAH[i], sizeof gAH[i]);
        waveOutWrite(gAWo, &gAH[i], sizeof gAH[i]);
    }
}
static void SoundStop(void)
{
    HWAVEOUT wo = gAWo;
    int i;
    if (!wo) return;
    gAWo = NULL;   /* MM_WOM_DONE from the reset below is ignored */
    waveOutReset(wo);
    for (i = 0; i < 4; i++) waveOutUnprepareHeader(wo, &gAH[i], sizeof gAH[i]);
    waveOutClose(wo);
}

static void Relayout(void);
static HWND gDlg;
static int gDlgKind, gDlgK;
static void Ring(int i, int k)
{
    FLASHWINFO fi = { sizeof fi, gWnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0 };
    gRing = i; gRingA = k;
    if (IsIconic(gWnd)) ShowWindow(gWnd, SW_SHOWNOACTIVATE);
    SoundStart();
    FlashWindowEx(&fi);
    SetTimer(gWnd, TM_RINGEND, 5 * 60000, NULL);   /* like a desk clock: stops by itself after 5 min */
}
static void StopRing(void)
{
    FLASHWINFO fi = { sizeof fi, gWnd, FLASHW_STOP, 0, 0 };
    gRing = -1;
    KillTimer(gWnd, TM_RINGEND);
    if (!gTest) SoundStop();
    FlashWindowEx(&fi);
    Relayout();   /* a finished once-alarm row disappears */
}
static void ConvertAlarms(void)   /* the offset moved: the offset clock's alarms keep their absolute moment (rounded to the minute) */
{
    int k;
    for (k = 0; k < gAN[1]; k++) cl_alarm_shift(&gA[1][k], gS.cs - gCsBase);
    gCsBase = gS.cs;
}
static void ArmAlarms(void)
{
    SYSTEMTIME t;
    int i, k;
    for (i = 0; i < 2; i++) {
        int ok = ClockLocal(i, PreciseFt(), &t);
        for (k = 0; k < gAN[i]; k++) gNext[i][k] = ok ? cl_alarm_next(&gA[i][k], Wall(&t)) : -1;
    }
}
static int CheckAlarm(int i, long long now)   /* returns 1 when one fired (the alarm rows may change) */
{
    SYSTEMTIME t;
    long long w;
    int k, fired = 0;
    if (!gAN[i] || !ClockLocal(i, now, &t)) return 0;
    w = Wall(&t);
    for (k = 0; k < gAN[i]; k++) {
        Alarm *a = &gA[i][k];
        if (!a->on || gNext[i][k] < 0 || w < gNext[i][k]) continue;
        if (w - gNext[i][k] < 300) { Ring(i, k); a->conv = 0; Save(); }     /* woke from sleep long after: skip quietly */
        if (!a->days) { a->on = 0; Save(); }
        gNext[i][k] = cl_alarm_next(a, w);
        fired = 1;
    }
    return fired;
}

/* ---------- SNTP (worker thread; result posted back) ---------- */
typedef struct { int ok; long long off, rtt; } SyncRes;
static unsigned long long Be64(const unsigned char *p)
{
    unsigned long long v = 0;
    int i;
    for (i = 0; i < 8; i++) v = v << 8 | p[i];
    return v;
}
static DWORD WINAPI SyncThread(LPVOID unused)
{
    WSADATA wd;
    ADDRINFOW hints = { 0 }, *ai = NULL, *a;
    SyncRes *r = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *r);
    int k, n = 0;
    (void)unused;
    r->rtt = 1LL << 60;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    if (!WSAStartup(MAKEWORD(2, 2), &wd)) {
        if (!GetAddrInfoW(gServer, L"123", &hints, &ai)) {
            for (a = ai; a && n < 2; a = a->ai_next, n++) {   /* first two addresses, 3 samples each */
                SOCKET s = socket(a->ai_family, SOCK_DGRAM, IPPROTO_UDP);
                DWORD to = 1000;
                if (s == INVALID_SOCKET) continue;
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof to);
                for (k = 0; k < 3; k++) {
                    unsigned char q[48] = { 0x23 }, p[68];   /* LI 0, version 4, client */
                    unsigned long long tx;
                    long long t1, t4, off, rtt;
                    int len, i;
                    if (k) Sleep(500);
                    t1 = SysFt();
                    tx = cl_ft_to_ntp(t1);
                    for (i = 0; i < 8; i++) q[40 + i] = (unsigned char)(tx >> (56 - 8 * i));
                    if (sendto(s, (const char *)q, 48, 0, a->ai_addr, (int)a->ai_addrlen) != 48) break;
                    len = recv(s, (char *)p, sizeof p, 0);
                    t4 = SysFt();
                    if (len < 48 || (p[0] & 7) != 4 || p[1] == 0 || p[1] > 15 || Be64(p + 24) != tx) continue;
                    cl_ntp_offset(t1, cl_ntp_to_ft(Be64(p + 32)), cl_ntp_to_ft(Be64(p + 40)), t4, &off, &rtt);
                    if (rtt >= 0 && rtt < r->rtt) { r->rtt = rtt; r->off = off; r->ok = 1; }   /* keep the fastest reply */
                }
                closesocket(s);
                if (r->ok) break;
            }
            FreeAddrInfoW(ai);
        }
        WSACleanup();
    }
    if (!PostMessageW(gWnd, WM_APP_SYNC, 0, (LPARAM)r)) HeapFree(GetProcessHeap(), 0, r);
    return 0;
}
static void StartSync(void)
{
    HANDLE t;
    if (InterlockedCompareExchange(&gBusy, 1, 0)) return;
    if ((t = CreateThread(NULL, 0, SyncThread, NULL, 0, NULL))) CloseHandle(t);
    else gBusy = 0;
}
static void JumpBase(void) { gJSys = SysFt(); gJMono = Mono(); }
/* The OS clock was stepped or slewed (w32time, user, resume) if it moved against the steady clock. */
static void CheckJump(int force)
{
    long long s = SysFt(), m = Mono(), d = (s - gJSys) - (m - gJMono);
    if (d > JUMP_LIMIT || d < -JUMP_LIMIT) {
        gOff -= d;   /* keep showing the same precise time right away */
        gJSys = s; gJMono = m;
        ArmAlarms();
        force = 1;
    }
    if (force && m - gLastAutoSync > 10 * 60 * CL_TICK) {   /* confirm by NTP, at most every 10 min */
        gLastAutoSync = m;
        SetTimer(gWnd, TM_SYNC, 2000, NULL);
    }
}
static int Health(void)
{
    return cl_sync_health(gSynced, (Mono() - gSyncMono) / MS, gRtt / MS, gSyncMin * 60000LL);
}


/* ---------- drawing ---------- */
static GpPath *RRect(RF r, float rad)
{
    GpPath *p;
    float d = rad * 2;
    GdipCreatePath(FillModeAlternate, &p);
    GdipAddPathArc(p, r.x, r.y, d, d, 180, 90);
    GdipAddPathArc(p, r.x + r.w - d, r.y, d, d, 270, 90);
    GdipAddPathArc(p, r.x + r.w - d, r.y + r.h - d, d, d, 0, 90);
    GdipAddPathArc(p, r.x, r.y + r.h - d, d, d, 90, 90);
    GdipClosePathFigure(p);
    return p;
}
static void FillRR(GpGraphics *g, RF r, float rad, GpBrush *b)
{
    GpPath *p = RRect(r, rad);
    GdipFillPath(g, b, p);
    GdipDeletePath(p);
}
static void FillRRc(GpGraphics *g, RF r, float rad, ARGB c)
{
    GpSolidFill *b;
    GdipCreateSolidFill(c, &b);
    FillRR(g, r, rad, (GpBrush *)b);
    GdipDeleteBrush((GpBrush *)b);
}
static void FillGrad(GpGraphics *g, RF r, float rad, ARGB top, ARGB bot)
{
    GpLineGradient *b;
    GpPointF p0 = { 0, r.y - 0.5f }, p1 = { 0, r.y + r.h + 0.5f };
    GdipCreateLineBrush(&p0, &p1, top, bot, WrapModeTileFlipXY, &b);
    if (rad > 0) FillRR(g, r, rad, (GpBrush *)b);
    else GdipFillRectangle(g, (GpBrush *)b, r.x, r.y, r.w, r.h);
    GdipDeleteBrush((GpBrush *)b);
}
static ARGB Mix(ARGB a, ARGB b, float t)
{
    ARGB r = a & 0xFF000000;
    int i;
    for (i = 0; i < 24; i += 8) r |= (ARGB)lrintf(((a >> i) & 255) + ((int)((b >> i) & 255) - (int)((a >> i) & 255)) * t) << i;
    return r;
}
/* align: 0 left, 1 center, 2 right */
static float Text(GpGraphics *g, const wchar_t *s, RF r, float size, ARGB c, int align, int measure)
{
    GpFont *f;
    GpStringFormat *sf;
    GpSolidFill *b;
    GpRectF lay = { r.x, r.y, r.w, r.h }, box = { 0, 0, 0, 0 };
    GdipCreateFont(gFam, size, FontStyleBold, UnitWorld, &f);
    GdipStringFormatGetGenericTypographic(&sf);
    GdipSetStringFormatFlags(sf, 0x1000 | 0x4000);   /* no wrap, no clip: a legend whose rect is a little tight is still drawn */
    GdipSetStringFormatAlign(sf, (StringAlignment)align);
    GdipSetStringFormatLineAlign(sf, StringAlignmentCenter);
    if (measure) GdipMeasureString(g, s, -1, f, &lay, sf, &box, NULL, NULL);
    else {
        GdipCreateSolidFill(c, &b);
        GdipDrawString(g, s, -1, f, &lay, sf, (GpBrush *)b);
        GdipDeleteBrush((GpBrush *)b);
    }
    GdipDeleteStringFormat(sf);
    GdipDeleteFont(f);
    return box.Width;
}


/* 7-segment digits (as in Keypad Timer): slanted, unlit segments stay faintly visible */
static const unsigned char SEG[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
#define SLANT 0.10f
static void Poly(GpGraphics *g, GpBrush *b, const float *uv, int n, float x, float y, float h)
{
    GpPointF p[6];
    int i;
    for (i = 0; i < n; i++) p[i] = (GpPointF){ x + uv[2 * i] + (h - uv[2 * i + 1]) * SLANT, y + uv[2 * i + 1] };
    GdipFillPolygon(g, b, p, n, FillModeAlternate);
}
static void Seg(GpGraphics *g, GpBrush *b, int horiz, float a0, float a1, float c, float t, float x, float y, float h)
{
    float q[12] = { a0, c, a0 + t / 2, c - t / 2, a1 - t / 2, c - t / 2, a1, c, a1 - t / 2, c + t / 2, a0 + t / 2, c + t / 2 };
    int i;
    if (!horiz) for (i = 0; i < 12; i += 2) { float u = q[i]; q[i] = q[i + 1]; q[i + 1] = u; }
    Poly(g, b, q, 6, x, y, h);
}
static void Digit(GpGraphics *g, GpBrush *on, GpBrush *off, int d, float x, float y, float w, float h, float t)
{
    const float k = t > 4 ? 1 : 0.6f, m = h / 2, l = t / 2, r = w - t / 2;
    unsigned s = d < 0 ? 0 : SEG[d];
    Seg(g, s & 0x01 ? on : off, 1, l + k, r - k, l, t, x, y, h);
    Seg(g, s & 0x02 ? on : off, 0, l + k, m - k, r, t, x, y, h);
    Seg(g, s & 0x04 ? on : off, 0, m + k, h - l - k, r, t, x, y, h);
    Seg(g, s & 0x08 ? on : off, 1, l + k, r - k, h - l, t, x, y, h);
    Seg(g, s & 0x10 ? on : off, 0, m + k, h - l - k, l, t, x, y, h);
    Seg(g, s & 0x20 ? on : off, 0, l + k, m - k, l, t, x, y, h);
    Seg(g, s & 0x40 ? on : off, 1, l + k, r - k, m, t, x, y, h);
}
static void Dot(GpGraphics *g, GpBrush *b, float cx, float cy, float s, float h, float y)
{
    float q[8] = { cx - s / 2, cy - s / 2, cx + s / 2, cy - s / 2, cx + s / 2, cy + s / 2, cx - s / 2, cy + s / 2 };
    Poly(g, b, q, 4, 0, y, h);
}
/* a tens digit that is only ever blank or 1: just the two right segments, in a narrow cell */
static float NarrowW(float th) { return th + 3.5f; }
static void One(GpGraphics *g, GpBrush *on, GpBrush *off, int lit, float x, float y, float h, float t)
{
    const float w = NarrowW(t), k = t > 4 ? 1 : 0.6f, m = h / 2, l = t / 2, r = w - t / 2;
    Seg(g, lit ? on : off, 0, l + k, m - k, r, t, x, y, h);
    Seg(g, lit ? on : off, 0, m + k, h - l - k, r, t, x, y, h);
}
/* HH:MM (leading hour blank) at x,y; returns the right edge; narrow: the hour tens is a narrow 1 */
static float HourMin(GpGraphics *g, GpBrush *on, GpBrush *off, int hh, int mm, float x, float y, float dw, float dh, float th, float gap, float colw, int narrow)
{
    if (narrow) { One(g, on, off, hh >= 10, x, y, dh, th); x += NarrowW(th) + gap; }
    else { Digit(g, on, off, hh >= 10 ? hh / 10 : -1, x, y, dw, dh, th); x += dw + gap; }
    Digit(g, on, off, hh % 10, x, y, dw, dh, th); x += dw + gap;
    Dot(g, on, x + colw / 2 - gap / 2, dh * 0.30f, th * 0.95f, dh, y);
    Dot(g, on, x + colw / 2 - gap / 2, dh * 0.72f, th * 0.95f, dh, y);
    x += colw;
    Digit(g, on, off, mm / 10, x, y, dw, dh, th); x += dw + gap;
    Digit(g, on, off, mm % 10, x, y, dw, dh, th);
    return x + dw;
}


#define FADE(c, a) (((c) & 0xFFFFFF) | (ARGB)(a) << 24)
/* LCD panel colours: well darker than Keypad Timer's olive (176,188,156) */
#define LCD_BG   ARGB(255, 126, 136, 111)
#define LCD_INK  ARGB(255, 32, 38, 28)
#define LCD_OFF  ARGB(30, 24, 32, 20)
#define BEZEL0   ARGB(255, 46, 47, 50)
#define BEZEL1   ARGB(255, 246, 196, 140)   /* pale orange: the second (offset) clock */
#define TXT      ARGB(255, 44, 46, 50)

/* weekday kanji 月火水木金土日 as 9x9 dot-matrix LCD glyphs (bit 8 = left column) */
static const unsigned short KAN[7][9] = {
    { 0x07E, 0x042, 0x07E, 0x042, 0x07E, 0x042, 0x082, 0x082, 0x106 },   /* 月 */
    { 0x010, 0x092, 0x092, 0x114, 0x010, 0x028, 0x044, 0x082, 0x101 },   /* 火 */
    { 0x010, 0x011, 0x1D2, 0x054, 0x058, 0x094, 0x092, 0x111, 0x030 },   /* 水 */
    { 0x010, 0x010, 0x1FF, 0x010, 0x038, 0x054, 0x092, 0x111, 0x010 },   /* 木 */
    { 0x010, 0x028, 0x044, 0x0FE, 0x010, 0x0FE, 0x092, 0x054, 0x1FF },   /* 金 */
    { 0x010, 0x010, 0x010, 0x0FE, 0x010, 0x010, 0x010, 0x010, 0x1FF },   /* 土 */
    { 0x0FE, 0x082, 0x082, 0x082, 0x0FE, 0x082, 0x082, 0x082, 0x0FE },   /* 日 */
};
/* k: 0 = 月 .. 6 = 日; off == NULL: no faint unlit cells */
static void Kanji(GpGraphics *g, GpBrush *on, GpBrush *off, int k, float x, float y, float h)
{
    GpRectF lit[81], dim[81];
    float c = h / 9, d = c * 0.84f;
    int r, col, nl = 0, nd = 0;
    for (r = 0; r < 9; r++)
        for (col = 0; col < 9; col++) {
            GpRectF q = { x + col * c + (c - d) / 2, y + r * c + (c - d) / 2, d, d };
            if (KAN[k][r] >> (8 - col) & 1) lit[nl++] = q; else dim[nd++] = q;
        }
    if (off) GdipFillRectangles(g, off, dim, nd);
    GdipFillRectangles(g, on, lit, nl);
}

/* ---------- case with a metallic flake: drawn once into a cached bitmap, then copied ---------- */
static GpBitmap *gCase;
static HBITMAP gCaseDib;
static int gBw, gBh;
static void FillGradRect(GpGraphics *g, RF r, ARGB top, ARGB bot)
{
    GpLineGradient *b;
    GpPointF p0 = { 0, r.y - 0.5f }, p1 = { 0, r.y + r.h + 0.5f };
    GdipCreateLineBrush(&p0, &p1, top, bot, WrapModeTileFlipXY, &b);
    GdipFillRectangle(g, (GpBrush *)b, r.x, r.y, r.w, r.h);
    GdipDeleteBrush((GpBrush *)b);
}
static void Shade(GpGraphics *g, RF r, float x0, float y0, float x1, float y1, ARGB a, ARGB b)   /* a gradient strip */
{
    GpLineGradient *br;
    GpPointF p0 = { x0, y0 }, p1 = { x1, y1 };
    GdipCreateLineBrush(&p0, &p1, a, b, WrapModeTileFlipXY, &br);
    GdipFillRectangle(g, (GpBrush *)br, r.x, r.y, r.w, r.h);
    GdipDeleteBrush((GpBrush *)br);
}
/* a desk-clock LCD frame: raised rim lit from above, a recessed step, the glass with an inner shadow top and left
   and a faint highlight bottom and right. Drawn once into the case bitmap. */
static void Bezel(GpGraphics *g, RF r, int i)
{
    const ARGB hi = i ? ARGB(255, 255, 226, 186) : ARGB(255, 104, 106, 112), lo = i ? ARGB(255, 208, 144, 86) : ARGB(255, 20, 21, 24);
    RF in = { r.x + 2.5f, r.y + 2.5f, r.w - 5, r.h - 5 }, p = { r.x + 5, r.y + 5, r.w - 10, r.h - 10 };
    GpPath *glass = RRect(p, 4);
    GpPen *pen;
    FillRRc(g, (RF){ r.x, r.y + 1.5f, r.w, r.h }, 8, ARGB(80, 0, 0, 0));   /* shadow on the case */
    FillGrad(g, r, 8, hi, lo);                                              /* raised rim */
    FillGrad(g, in, 6, lo, hi);                                             /* the step down to the glass, lit the other way */
    GdipCreatePen1(ARGB(150, 0, 0, 0), 1, UnitWorld, &pen);
    GdipDrawLine(g, pen, p.x + 3, p.y - 0.5f, p.x + p.w - 3, p.y - 0.5f);   /* edge of the recess: dark above, light below */
    GdipSetPenColor(pen, ARGB(110, 255, 255, 255));
    GdipDrawLine(g, pen, p.x + 3, p.y + p.h + 0.5f, p.x + p.w - 3, p.y + p.h + 0.5f);
    GdipDeletePen(pen);
    FillRRc(g, p, 4, LCD_BG);
    GdipSetClipPath(g, glass, CombineModeReplace);
    Shade(g, (RF){ p.x, p.y, p.w, 8 }, 0, p.y, 0, p.y + 8, ARGB(110, 0, 0, 0), ARGB(0, 0, 0, 0));
    Shade(g, (RF){ p.x, p.y, 6, p.h }, p.x, 0, p.x + 6, 0, ARGB(70, 0, 0, 0), ARGB(0, 0, 0, 0));
    Shade(g, (RF){ p.x, p.y + p.h - 3, p.w, 3 }, 0, p.y + p.h, 0, p.y + p.h - 3, ARGB(46, 255, 255, 255), ARGB(0, 255, 255, 255));
    Shade(g, (RF){ p.x + p.w - 3, p.y, 3, p.h }, p.x + p.w, 0, p.x + p.w - 3, 0, ARGB(30, 255, 255, 255), ARGB(0, 255, 255, 255));
    GdipResetClip(g);
    GdipDeletePath(glass);
}
static void MakeCase(void)
{
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), gBw, -gBh, 1, 32 } };
    void *bits;
    GpGraphics *g;
    GpPen *pen;
    unsigned *px, r = 20261210;
    int n;
    if (gCase) GdipDisposeImage((GpImage *)gCase);
    if (gCaseDib) DeleteObject(gCaseDib);
    gCaseDib = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    GdipCreateBitmapFromScan0(gBw, gBh, gBw * 4, PixelFormat32bppPARGB, (BYTE *)bits, &gCase);
    GdipGetImageGraphicsContext((GpImage *)gCase, &g);
    GdipScaleWorldTransform(g, gScale, gScale, MatrixOrderPrepend);
    FillGradRect(g, (RF){ 0, 0, gW, gH }, ARGB(255, 168, 171, 177), ARGB(255, 120, 123, 130));   /* darker silver */
    FillGradRect(g, (RF){ 0, 0, gW, 30 }, ARGB(255, 192, 195, 200), ARGB(255, 146, 149, 156));    /* title bar */
    GdipCreatePen1(ARGB(255, 120, 123, 130), 1, UnitWorld, &pen);
    GdipDrawLine(g, pen, 0, 30, gW, 30);
    GdipDeletePen(pen);
    GdipDeleteGraphics(g);
    px = bits;
    for (n = gBw * gBh; n > 0; n--, px++) {   /* ラメ: sparse light and dark specks */
        int v, d, c;
        r = r * 1664525u + 1013904223u;
        v = r >> 24;
        if (v >= 40) continue;
        d = v < 7 ? 22 + (int)(r >> 8 & 31) : v < 16 ? -(8 + (int)(r >> 8 & 15)) : (int)(r >> 8 & 15) - 7;
        for (c = 0; c < 24; c += 8) {
            int x = (int)(*px >> c & 255) + d;
            *px = (*px & ~(255u << c)) | (unsigned)(x < 0 ? 0 : x > 255 ? 255 : x) << c;
        }
    }
    GdipGetImageGraphicsContext((GpImage *)gCase, &g);   /* the LCD frames go on after the flakes, so the glass stays clean */
    GdipScaleWorldTransform(g, gScale, gScale, MatrixOrderPrepend);
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
    for (n = 0; n < 2; n++) if (gLcd[n].w > 0) Bezel(g, gLcd[n], n);
    GdipDeleteGraphics(g);
}
static void DrawCase(GpGraphics *g)
{
    GpMatrix *m;
    if (!gCase) return;
    GdipCreateMatrix(&m);
    GdipGetWorldTransform(g, m);
    GdipResetWorldTransform(g);   /* the cache is in device pixels */
    GdipDrawImageRectI(g, (GpImage *)gCase, 0, 0, gBw, gBh);
    GdipSetWorldTransform(g, m);
    GdipDeleteMatrix(m);
}

static void RadioMark(GpGraphics *g, float x, float y, int health)
{
    GpPen *mast, *wave;
    float cx = x + 13, cy = y + 4;
    int r;
    GdipCreatePen1(health ? LCD_INK : LCD_OFF, 1.6f, UnitWorld, &mast);
    GdipCreatePen1(health == 2 ? LCD_INK : LCD_OFF, 1.4f, UnitWorld, &wave);
    GdipSetPenLineJoin(mast, LineJoinRound);
    GdipDrawLine(g, mast, cx, cy, cx - 3.5f, y + 15);   /* a little radio tower */
    GdipDrawLine(g, mast, cx, cy, cx + 3.5f, y + 15);
    GdipDrawLine(g, mast, cx - 2, y + 10, cx + 2, y + 10);
    for (r = 4; r <= 10; r += 3) {                       /* waves both ways */
        GdipDrawArc(g, wave, cx - r, cy - r, 2.0f * r, 2.0f * r, -40, 80);
        GdipDrawArc(g, wave, cx - r, cy - r, 2.0f * r, 2.0f * r, 140, 80);
    }
    GdipDeletePen(mast);
    GdipDeletePen(wave);
}
static void DrawSecs(GpGraphics *g, int i, int sec)   /* seconds: smaller digits on the time's baseline */
{
    RF r = gSecR[i];   /* covers the slanted digits fully, so a redraw leaves nothing behind */
    GpSolidFill *on, *off;
    GdipCreateSolidFill(LCD_INK, &on);
    GdipCreateSolidFill(LCD_OFF, &off);
    Digit(g, (GpBrush *)on, (GpBrush *)off, sec / 10, r.x + 1, r.y + 1, SD_W, SD_H, 5);
    Digit(g, (GpBrush *)on, (GpBrush *)off, sec % 10, r.x + 4 + SD_W, r.y + 1, SD_W, SD_H, 5);
    GdipDeleteBrush((GpBrush *)on);
    GdipDeleteBrush((GpBrush *)off);
}

/* block widths: the date (month, day, then a column for the AM/PM or 24H legend above the weekday) or the vertical date, and the time.
   The divider sits 4 px from both sides. */
static float ColW(void) { return gShowWeek ? 31 : 21; }
static float DateW(void) { return NarrowW(3.8f) + 2 + 16 + 12 + 17 + 16 + 9 + 3 + ColW(); }
static float LeftW(void) { return gVert ? VERT_W + 9 : gShowDate ? DateW() + 9 : 0; }
static float TimeW(void) { return (gH24 ? TD_W : NarrowW(8.5f)) + 140; }
static void Legend(GpGraphics *g, const wchar_t *s, RF r, float size, int lit)   /* a printed LCD legend: lit or unlit */
{
    Text(g, s, r, size, lit ? LCD_INK : FADE(LCD_INK, 60), 1, 0);
}
static void DrawClock(GpGraphics *g, int i)   /* the bezel and glass are in the cached case bitmap */
{
    RF r = gLcd[i], p = { r.x + 5, r.y + 5, r.w - 10, r.h - 10 };
    SYSTEMTIME t;
    GpSolidFill *on, *off;
    int ok = ClockLocal(i, gNow, &t), hh;
    float x = p.x + 8, y = p.y + 9, base = y + TD_H, tx = x + LeftW();
    GdipCreateSolidFill(LCD_INK, &on);
    GdipCreateSolidFill(LCD_OFF, &off);
    if (!ok) t = (SYSTEMTIME){ 0 };
    hh = gH24 ? t.wHour : (t.wHour + 11) % 12 + 1;
    if (gVert || gShowDate) {   /* the date block, then a divider in the lit colour */
        const int c = gVert;
        const float dw = c ? 14 : 15, dh = c ? 25 : 31, th = c ? 3.5f : 3.8f, my = c ? y : base - dh, dy = base - dh;
        GpPen *pen;
        float mx = x;
        if (c) mx += dw - NarrowW(th);   /* vertical: the month's narrow 1 ends where the day's tens digit does, so the ones digits line up */
        One(g, (GpBrush *)on, (GpBrush *)off, t.wMonth >= 10, mx, my, dh, th); mx = c ? x + dw + 1.5f : mx + NarrowW(th) + 2;   /* month tens: blank or 1 */
        Digit(g, (GpBrush *)on, (GpBrush *)off, t.wMonth % 10, mx, my, dw, dh, th); mx += dw + 1;
        Text(g, L"月", (RF){ mx, my + dh - 10, 9, 10 }, 7, LCD_INK, 1, 0);
        mx = c ? x : mx + 12;   /* vertical: the day goes under the month; otherwise it follows */
        Digit(g, (GpBrush *)on, (GpBrush *)off, t.wDay >= 10 ? t.wDay / 10 : -1, mx, dy, dw, dh, th); mx += dw + (c ? 1.5f : 2);
        Digit(g, (GpBrush *)on, (GpBrush *)off, t.wDay % 10, mx, dy, dw, dh, th); mx += dw + 1;
        Text(g, L"日", (RF){ mx, dy + dh - 10, 9, 10 }, 7, LCD_INK, 1, 0);
        if (c) {   /* 24H AM PM between month and day */
            RF q = { x, y + dh, 15, dy - y - dh };
            Legend(g, L"24H", q, 7, gH24);
            q.x += 15; q.w = 12.5f;
            Legend(g, L"AM", q, 7, !gH24 && t.wHour < 12);
            q.x += 12.5f;
            Legend(g, L"PM", q, 7, !gH24 && t.wHour >= 12);
        } else {   /* the legend sits above the weekday */
            RF q = { x + DateW() - ColW(), y + 2, ColW(), 14 };
            if (gH24) { q.y += 7; Legend(g, L"24H", q, 9.5f, 1); }
            else {
                Legend(g, L"AM", q, 9.5f, t.wHour < 12);
                q.y += 14;
                Legend(g, L"PM", q, 9.5f, t.wHour >= 12);
            }
            if (gShowWeek) Kanji(g, (GpBrush *)on, (GpBrush *)off, (t.wDayOfWeek + 6) % 7, x + DateW() - ColW(), dy, dh);
        }
        GdipCreatePen1(LCD_INK, 1.3f, UnitWorld, &pen);
        GdipDrawLine(g, pen, tx - 4.5f, p.y + 12, tx - 4.5f, p.y + p.h - 12);
        GdipDeletePen(pen);
    }
    if (i == 0) RadioMark(g, p.x + p.w - 30, p.y + 4, Health());
    x = HourMin(g, (GpBrush *)on, (GpBrush *)off, ok ? hh : 0, ok ? t.wMinute : 0, tx, y, TD_W, TD_H, 8.5f, 5, 14, !gH24);
    gSecR[i] = (RF){ x + 8, base - SD_H - 1, 47, SD_H + 2 };
    DrawSecs(g, i, t.wSecond);
    if (!gH24 && !gVert && !gShowDate) {   /* no date block to carry the AM / PM legend */
        Legend(g, L"AM", (RF){ x + 8, y + 2, 22, 14 }, 9.5f, t.wHour < 12);
        Legend(g, L"PM", (RF){ x + 30, y + 2, 22, 14 }, 9.5f, t.wHour >= 12);
    }
    gPie[i] = gShowPie ? (RF){ x + 8 + 48, base - PIE, PIE, PIE } : (RF){ 0 };   /* small, right of the seconds, on the baseline */
    GdipDeleteBrush((GpBrush *)on);
    GdipDeleteBrush((GpBrush *)off);
}
static void Bell(GpGraphics *g, GpBrush *b, float cx, float cy)
{
    GpPointF q[4] = { { cx - 3.8f, cy - 1 }, { cx + 3.8f, cy - 1 }, { cx + 6, cy + 4.5f }, { cx - 6, cy + 4.5f } };
    GdipFillEllipse(g, b, cx - 4, cy - 6, 8, 8);
    GdipFillPolygon(g, b, q, 4, FillModeAlternate);
    GdipFillEllipse(g, b, cx - 1.6f, cy + 4.5f, 3.2f, 3.2f);
}

static void DrawMini(GpGraphics *g, int i, int k)   /* a disabled alarm: faded frame, no bell, text only slightly dimmed */
{
    RF r = gMini[i][k], p = { r.x + 2.5f, r.y + 2.5f, r.w - 5, r.h - 5 };
    const Alarm *a = &gA[i][k];
    ARGB ink = a->on ? LCD_INK : FADE(LCD_INK, 205), bz = i ? BEZEL1 : BEZEL0;
    GpSolidFill *on, *off;
    float x;
    int d;
    if (r.w <= 0) return;
    if (a->conv) bz = ARGB(255, 58, 168, 86);   /* converted by an offset change: green until it rings */
    FillRRc(g, r, 5, a->on ? bz : FADE(bz, a->conv ? 110 : 70));
    FillRRc(g, p, 3, LCD_BG);
    if (gRing == i && gRingA == k && (gNow / (500 * MS)) % 2) return;      /* blink while ringing */
    GdipCreateSolidFill(ink, &on);
    GdipCreateSolidFill(LCD_OFF, &off);
    if (a->on) Bell(g, (GpBrush *)on, p.x + 9, p.y + 9);
    x = HourMin(g, (GpBrush *)on, (GpBrush *)off, a->hm / 60, a->hm % 60, p.x + 20, p.y + 3, 9, 13, 2.3f, 2, 6, 0) + 8;
    if (!a->days) Text(g, L"一回", (RF){ x, p.y, 30, p.h }, 10, ink, 0, 0);
    else for (d = 0; d < 7; d++)   /* selected weekdays lit, the others faint */
        Kanji(g, (GpBrush *)(a->days & cl_day_bit(d) ? on : off), NULL, d, x + d * 12, p.y + 2.75f, 13.5f);
    GdipDeleteBrush((GpBrush *)on);
    GdipDeleteBrush((GpBrush *)off);
}

static void DrawBtn(GpGraphics *g, int id)
{
    static const wchar_t *lab[] = { L"", L"", L"+1秒", L"−1秒", L"SET", L"+0.1秒", L"−0.1秒", L"OK" };
    RF r = gBtn[id];
    ARGB top = ARGB(255, 246, 247, 249), bot = ARGB(255, 196, 199, 205), ink = TXT;
    if (gHover == id) { top = Mix(top, 0xFFFFFFFF, 0.35f); bot = Mix(bot, 0xFFFFFFFF, 0.25f); }
    if (gPress == id) { ARGB u = top; top = Mix(bot, 0, 0.12f); bot = u; }
    FillRRc(g, r, 5, ARGB(255, 108, 111, 118));                                     /* rim */
    FillGrad(g, (RF){ r.x + 1, r.y + 1, r.w - 2, r.h - 2 }, 4, top, bot);
    Text(g, lab[id], r, id == B_SET || id == B_OK ? 12 : 11, ink, 1, 0);
}
static void DrawSysBtn(GpGraphics *g, int id)
{
    RF r = gBtn[id];
    float cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    int on = id == B_PIN && gTop;
    ARGB ink = on ? ARGB(255, 250, 250, 252) : TXT;
    GpPen *pen;
    GpSolidFill *b;
    GdipCreateSolidFill(gPress == id ? ARGB(255, 120, 124, 132) : on ? ARGB(255, 72, 76, 84)
                        : gHover == id ? ARGB(255, 250, 251, 253) : ARGB(255, 206, 209, 214), &b);
    GdipFillEllipse(g, (GpBrush *)b, r.x, r.y, r.w, r.h);
    GdipDeleteBrush((GpBrush *)b);
    GdipCreatePen1(ink, 1.7f, UnitWorld, &pen);
    GdipSetPenLineJoin(pen, LineJoinRound);
    if (id == B_CLOSE) {
        GdipDrawLine(g, pen, cx - 4, cy - 4, cx + 4, cy + 4);
        GdipDrawLine(g, pen, cx + 4, cy - 4, cx - 4, cy + 4);
    } else {   /* push pin as in Keypad Timer / StickyBB: off = tilted outline, on = upright and filled */
        static const float shape[8][2] = { { -3.5f, -7 }, { 3.5f, -7 }, { 2.5f, -5.5f }, { 2.5f, -1 },
                                           { 5, 1.5f }, { -5, 1.5f }, { -2.5f, -1 }, { -2.5f, -5.5f } };
        const float u = 0.72f, c = on ? 1 : 0.7071f, sn = on ? 0 : 0.7071f;
        GpPointF pt[8];
        int k;
        for (k = 0; k < 8; k++) pt[k] = (GpPointF){ cx + u * (shape[k][0] * c - shape[k][1] * sn), cy + u * (shape[k][0] * sn + shape[k][1] * c) };
        if (on) {
            GdipCreateSolidFill(ink, &b);
            GdipFillPolygon(g, (GpBrush *)b, pt, 8, FillModeAlternate);
            GdipDeleteBrush((GpBrush *)b);
        }
        GdipSetPenWidth(pen, 1.2f);
        GdipDrawPolygon(g, pen, pt, 8);
        GdipSetPenWidth(pen, 1.7f);
        GdipDrawLine(g, pen, cx - 1.5f * u * sn, cy + 1.5f * u * c, cx - 7 * u * sn, cy + 7 * u * c);
    }
    GdipDeletePen(pen);
}

static int PieLit(int i)   /* lit wedges 1..10 of the clock's own 0.1 s step */
{
    return (int)(ClockFt(i, gNow) / (100 * MS) % 10) + 1;
}
static int gPieLit[2];
/* a solid pie: one 36-degree step per 0.1 s, clockwise from 12 o'clock; within a second only the new step is drawn */
static void DrawPie(GpGraphics *g, int i, int full)
{
    RF r = gPie[i];
    GpSolidFill *on;
    int lit = PieLit(i), from = gPieLit[i];
    if (r.w <= 0) return;
    GdipCreateSolidFill(LCD_INK, &on);
    if (full || lit < from) {
        GpSolidFill *off, *bg;
        GdipCreateSolidFill(LCD_OFF, &off);
        GdipCreateSolidFill(LCD_BG, &bg);
        GdipFillRectangle(g, (GpBrush *)bg, r.x - 1, r.y - 1, r.w + 2, r.h + 2);
        GdipFillEllipse(g, (GpBrush *)off, r.x, r.y, r.w, r.h);
        GdipDeleteBrush((GpBrush *)off);
        GdipDeleteBrush((GpBrush *)bg);
        from = 0;
    }
    if (lit > from) GdipFillPie(g, (GpBrush *)on, r.x, r.y, r.w, r.h, -90 + from * 36.0f, (lit - from) * 36.0f);
    gPieLit[i] = lit;
    GdipDeleteBrush((GpBrush *)on);
}
static void DrawAll(GpGraphics *g)
{
    int i, k;
    DrawCase(g);
    Text(g, APPNAME, (RF){ 12, 4, 120, 22 }, 12, TXT, 0, 0);
    if (Visible(1)) {   /* the second clock's name and difference sit above its frame, like a title */
        wchar_t s[64], d[40];
        cl_fmt_diff(d, 40, gS.cs);
        if (gS.name[0]) swprintf(s, 64, L"%ls（%ls）", gS.name, d);
        else lstrcpyW(s, d);
        Text(g, s, (RF){ gLcd[1].x + 6, gLcd[1].y - 26, gLcd[1].w - 12, 25 }, 15.5f, TXT, 0, 0);
    }
    for (i = 0; i < 2; i++) {
        if (Visible(i)) { DrawClock(g, i); DrawPie(g, i, 1); }
        for (k = 0; k < gAN[i]; k++) DrawMini(g, i, k);
    }
    for (i = 0; i < B_COUNT; i++) if (gBtn[i].w > 0) { if (i <= B_CLOSE) DrawSysBtn(g, i); else DrawBtn(g, i); }
}

/* ---------- layout (logical px at 96 dpi; the window follows what is shown) ---------- */
static void Layout(void)
{
    float y = 38;
    int i, k;
    memset(gBtn, 0, sizeof gBtn);
    memset(gMini, 0, sizeof gMini);
    gW = 20 + 10 + 8 + LeftW() + TimeW() + 55 + (gShowPie ? 15 : 0) + 8;   /* margins, bezel, LCD content */
    gBtn[B_PIN] = (RF){ gW - 56, 5, 20, 20 };
    gBtn[B_CLOSE] = (RF){ gW - 30, 5, 20, 20 };
    for (i = 0; i < 2; i++) {
        float y0 = y, mx = 10;
        int any = 0;
        gLcd[i] = gPie[i] = (RF){ 0 };   /* a hidden clock keeps its alarm rows */
        if (Visible(i)) {
            if (i) y += 26;   /* title row: name and difference */
            gLcd[i] = (RF){ 10, y, gW - 20, 90 };
            y += 94;
        }
        for (k = 0; k < gAN[i]; k++) {   /* enabled alarms, as many per row as fit */
            if (mx + 170 > gW - 10) { mx = 10; y += 28; }
            gMini[i][k] = (RF){ mx, y, 170, 24 };
            mx += 174; any = 1;
        }
        if (any) y += 28;
        if (i && gAdj && Visible(i)) {   /* adjust panel: +1/-1 | SET | +0.1/-0.1 | OK */
            float x = 10 + (gW - 20 - 272) / 2;
            gBtn[B_P1S] = (RF){ x, y, 64, 24 };
            gBtn[B_M1S] = (RF){ x, y + 28, 64, 24 };
            gBtn[B_SET] = (RF){ x + 68, y, 64, 52 };
            gBtn[B_P01] = (RF){ x + 136, y, 64, 24 };
            gBtn[B_M01] = (RF){ x + 136, y + 28, 64, 24 };
            gBtn[B_OK] = (RF){ x + 216, y, 56, 52 };
            y += 56;
        }
        gReg[i] = (RF){ 0, y0, gW, y - y0 };
    }
    gH = y + 6;
}

/* ---------- back buffer: full redraw on changes, only what moved in between ---------- */
static HDC gMdc;
static HBITMAP gBmp;
static GpBitmap *gBm;   /* GDI+ view of the DIB's pixels */
static GpGraphics *BeginDraw(void)
{
    GpGraphics *g;
    GdipGetImageGraphicsContext((GpImage *)gBm, &g);
    GdipScaleWorldTransform(g, gScale, gScale, MatrixOrderPrepend);
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
    GdipSetPixelOffsetMode(g, PixelOffsetModeHalf);
    GdipSetTextRenderingHint(g, TextRenderingHintAntiAlias);
    return g;
}
static void Invalidate(RF p)
{
    RECT rc = { (LONG)floorf((p.x - 2) * gScale), (LONG)floorf((p.y - 2) * gScale), (LONG)ceilf((p.x + p.w + 2) * gScale), (LONG)ceilf((p.y + p.h + 2) * gScale) };
    InvalidateRect(gWnd, &rc, FALSE);
}
static void RedrawAll(void)
{
    GpGraphics *g;
    if (!gMdc || IsIconic(gWnd)) return;
    gNow = PreciseFt();
    g = BeginDraw();
    DrawAll(g);
    GdipDeleteGraphics(g);
    InvalidateRect(gWnd, NULL, FALSE);
}
/* lv per clock: 1 = its pie (10x a second); 2 = a new second: the seconds digits, or the whole LCD and alarm
   row when its minute turns or it rings; 3 = the whole LCD and alarm row */
static void RedrawParts(const int *lv)
{
    GpGraphics *g;
    int i;
    if (!gMdc || IsIconic(gWnd)) return;
    g = BeginDraw();
    for (i = 0; i < 2; i++) {
        SYSTEMTIME t;
        int whole = lv[i] == 3 || (lv[i] == 2 && (!ClockLocal(i, gNow, &t) || t.wSecond == 0 || gRing == i));
        if (!lv[i]) continue;
        if (whole) {
            int k;
            for (k = -1; k < MAXA; k++) {   /* repaint the case under each panel first so the rounded edges stay clean */
                RF q = k < 0 ? gLcd[i] : gMini[i][k];
                if (q.w <= 0) continue;
                GdipSetClipRect(g, q.x - 1, q.y - 1, q.w + 2, q.h + 2, CombineModeReplace);
                DrawCase(g);
            }
            GdipResetClip(g);
            if (gLcd[i].w > 0) { DrawClock(g, i); Invalidate(gLcd[i]); }
            for (k = 0; k < MAXA; k++) if (gMini[i][k].w > 0) { DrawMini(g, i, k); Invalidate(gMini[i][k]); }
        } else if (lv[i] == 2) {   /* no glass fill: the cached panel (with its inner shadow) is not touched except where the digits are */
            GpSolidFill *bg;
            RF r = gSecR[i];
            GdipCreateSolidFill(LCD_BG, &bg);
            GdipFillRectangle(g, (GpBrush *)bg, r.x, r.y, r.w, r.h);
            GdipDeleteBrush((GpBrush *)bg);
            DrawSecs(g, i, t.wSecond);
            Invalidate(r);
        }
        DrawPie(g, i, whole);
        if (gPie[i].w > 0) Invalidate(gPie[i]);
    }
    GdipDeleteGraphics(g);
}
static void Relayout(void)
{
    int w, h;
    RECT wr;
    Layout();
    w = (int)ceilf(gW * gScale); h = (int)ceilf(gH * gScale);
    if (w != gBw || h != gBh) {
        BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, 32 } };
        void *bits;
        if (!gMdc) gMdc = CreateCompatibleDC(NULL);
        if (gBm) GdipDisposeImage((GpImage *)gBm);
        if (gBmp) DeleteObject(gBmp);
        gBmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        SelectObject(gMdc, gBmp);
        GdipCreateBitmapFromScan0(w, h, w * 4, PixelFormat32bppPARGB, (BYTE *)bits, &gBm);
        gBw = w; gBh = h;
        GetWindowRect(gWnd, &wr);
        SetWindowPos(gWnd, NULL, wr.left, wr.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    MakeCase();   /* the frames follow the layout */
    RedrawAll();
}

/* ---------- behaviour ---------- */
static void Tick(void)
{
    long long next;
    int i, lv[2] = { 0, 0 }, relay = 0;
    CheckJump(0);
    gNow = PreciseFt();
    next = 100 * MS - gNow % (100 * MS);   /* the base clock's 0.1 s drives both clocks' pies */
    for (i = 0; i < 2; i++) {
        long long t = ClockFt(i, gNow), sec = t / CL_TICK;
        int step = (int)(t / (100 * MS) % 10);
        int vis = Visible(i);   /* a hidden clock still runs its alarms; only a ringing row blinks */
        if (sec != gLastSec[i]) { gLastSec[i] = sec; relay |= CheckAlarm(i, gNow); lv[i] = gRing == i ? 3 : vis ? 2 : 0; }
        else if (step != gLastStep[i]) lv[i] = gRing == i && step % 5 == 0 ? 3 : vis ? gShowPie : 0;   /* the ringing row blinks at 0.5 s */
        gLastStep[i] = step;
        if (i && CL_TICK - t % CL_TICK < next) next = CL_TICK - t % CL_TICK;   /* only its own second digit needs an exact moment */
    }
    if (relay) Relayout(); else RedrawParts(lv);
    SetTimer(gWnd, TM_TICK, (UINT)(next / MS) + 1, NULL);   /* just after the next boundary */
}
static void SetOffset(int cs)   /* applies at once; saved by OK */
{
    gS.cs = cs;
    ArmAlarms();
    RedrawAll();
}
static void Press(int id)   /* acts on button down (SET needs the exact moment) */
{
    static const int step[5] = { 100, -100, 0, 10, -10 };   /* B_P1S .. B_M01 */
    if (id == B_OK) { gAdj = 0; ConvertAlarms(); ArmAlarms(); SavePreset(); Relayout(); }
    else SetOffset(id == B_SET ? cl_set_offset_cs(PreciseFt() / MS) : gS.cs + step[id - B_P1S]);
}
static void Topmost(void)
{
    SetWindowPos(gWnd, gTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
static int HitTest(int cx, int cy)
{
    float x = cx / gScale, y = cy / gScale;
    int i;
    for (i = 0; i < B_COUNT; i++)
        if (gBtn[i].w > 0 && x >= gBtn[i].x && x < gBtn[i].x + gBtn[i].w && y >= gBtn[i].y && y < gBtn[i].y + gBtn[i].h) return i;
    return -1;
}
static int ClockAt(POINT sp, int face)   /* which clock is under a screen point (face: only its LCD) */
{
    RECT wr;
    float x, y;
    int i;
    GetWindowRect(gWnd, &wr);
    x = (sp.x - wr.left) / gScale; y = (sp.y - wr.top) / gScale;
    for (i = 0; i < 2; i++) {
        RF r = face ? gLcd[i] : gReg[i];
        if (Visible(i) && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
    }
    return -1;
}

static int MiniAt(POINT sp, int *clk, int *k)   /* an alarm row under a screen point */
{
    RECT wr;
    float x, y;
    int i, n;
    GetWindowRect(gWnd, &wr);
    x = (sp.x - wr.left) / gScale; y = (sp.y - wr.top) / gScale;
    for (i = 0; i < 2; i++)
        for (n = 0; n < gAN[i]; n++) {
            RF r = gMini[i][n];
            if (r.w > 0 && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) { *clk = i; *k = n; return 1; }
        }
    return 0;
}

/* ---------- small dialogs (add an alarm, name and difference) ---------- */
enum { D_LCD = 10, D_HM, D_HP, D_MM, D_MP, D_ONCE, D_DAILY, D_DAY0, D_DAYS = D_DAY0 + 7, D_TEST, D_NAME, D_POS, D_NEG, D_OH, D_OM, D_OS };
#define BEIGE RGB(245, 236, 214)
static HBRUSH gBeige;
static int gDlgInit, gRep, gRepN, gRepMouse, gNewHm, gNewDays;
static HFONT gDlgFont;
static float gDs;
static HWND Ctl(const wchar_t *cls, const wchar_t *txt, DWORD st, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(wcscmp(cls, L"EDIT") ? 0 : WS_EX_CLIENTEDGE, cls, txt, WS_CHILD | WS_VISIBLE | st,
                             (int)(x * gDs), (int)(y * gDs), (int)(w * gDs), (int)(h * gDs), gDlg, (HMENU)(INT_PTR)id, gInst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)gDlgFont, TRUE);
    return c;
}
static WNDPROC gBtnProc;
static LRESULT CALLBACK TestProc(HWND h, UINT m, WPARAM w, LPARAM l)   /* TEST: sounds while the button is held */
{
    LRESULT r;
    if (m == WM_LBUTTONDOWN || (m == WM_KEYDOWN && w == VK_SPACE)) { gTest = 1; SoundStart(); }
    r = CallWindowProcW(gBtnProc, h, m, w, l);
    if (gTest && (m == WM_LBUTTONUP || m == WM_CAPTURECHANGED || m == WM_KEYUP || m == WM_KILLFOCUS)) {
        gTest = 0;
        if (gRing < 0) SoundStop();
    }
    return r;
}
static void Redraw(int id) { InvalidateRect(GetDlgItem(gDlg, id), NULL, FALSE); }
static void Step(int id)   /* hour or minute -/+ of the new alarm */
{
    int h = gNewHm / 60, m = gNewHm % 60;
    if (id == D_HM) h = (h + 23) % 24;
    else if (id == D_HP) h = (h + 1) % 24;
    else if (id == D_MM) m = (m + 59) % 60;
    else m = (m + 1) % 60;
    gNewHm = h * 60 + m;
    Redraw(D_LCD);
}
static void ShowDays(void)   /* the mode buttons and weekday switches follow gNewDays */
{
    int k;
    for (k = D_ONCE; k < D_DAYS; k++) Redraw(k);
}
static LRESULT CALLBACK RepProc(HWND h, UINT m, WPARAM w, LPARAM l)   /* -/+: one step on press, then repeats faster while held */
{
    LRESULT r;
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
        gRep = GetDlgCtrlID(h); gRepN = 0; gRepMouse = 1;
        Step(gRep);
        SetTimer(gDlg, 1, 450, NULL);
    } else if (gRep && (m == WM_LBUTTONUP || m == WM_CAPTURECHANGED)) {
        gRep = 0;
        KillTimer(gDlg, 1);
    }
    r = CallWindowProcW(gBtnProc, h, m, w, l);
    if (m == WM_LBUTTONUP) gRepMouse = 0;   /* the click it sent has been handled */
    return r;
}
static void OpenDlg(int kind, int k)
{
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU, ex = gTop ? WS_EX_TOPMOST : 0;
    UINT dpi = GetDpiForWindow(gWnd);
    NONCLIENTMETRICSW ncm = { sizeof ncm };
    wchar_t b[40];
    MONITORINFO mi = { sizeof mi };
    RECT wr, rc;
    int dx, dy, i, w = kind == 1 ? 350 : 292, h = kind == 1 ? 282 : 168, s, c, d, sc;
    if (gDlg) DestroyWindow(gDlg);
    gDlgKind = kind; gDlgK = k; gDs = dpi / 96.0f;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0, dpi);
    if (kind == 1) ncm.lfMessageFont.lfHeight = ncm.lfMessageFont.lfHeight * 5 / 4;   /* larger text */
    gDlgFont = CreateFontIndirectW(&ncm.lfMessageFont);
    rc = (RECT){ 0, 0, (int)(w * gDs), (int)(h * gDs) };
    AdjustWindowRectExForDpi(&rc, style, FALSE, ex, dpi);
    GetWindowRect(gWnd, &wr);
    GetMonitorInfoW(MonitorFromWindow(gWnd, MONITOR_DEFAULTTONEAREST), &mi);
    dx = wr.right + 8; dy = wr.top;   /* right of the clock, kept inside the work area */
    if (dx + rc.right - rc.left > mi.rcWork.right) dx = mi.rcWork.right - (rc.right - rc.left);
    if (dy + rc.bottom - rc.top > mi.rcWork.bottom) dy = mi.rcWork.bottom - (rc.bottom - rc.top);
    if (dx < mi.rcWork.left) dx = mi.rcWork.left;
    if (dy < mi.rcWork.top) dy = mi.rcWork.top;
    gDlg = CreateWindowExW(ex, L"zmlworks.PCDlg", kind == 1 ? (k ? L"アラームを追加（2つめの時計）" : L"アラームを追加（精確な時計）") : L"2つめの時計の名前と差",
                           style, dx, dy, rc.right - rc.left, rc.bottom - rc.top, gWnd, NULL, gInst, NULL);
    gDlgInit = 1;
    if (kind == 1) {
        static const int rep[4] = { D_HM, D_HP, D_MM, D_MP };
        static const int rx[4] = { 79, 124, 185, 230 };
        gNewHm = 7 * 60; gNewDays = 0x7F;
        Ctl(L"STATIC", NULL, SS_OWNERDRAW, 14, 14, 322, 72, D_LCD);
        for (i = 0; i < 4; i++) Ctl(L"BUTTON", i & 1 ? L"+" : L"−", BS_PUSHBUTTON | WS_TABSTOP, rx[i], 94, 40, 32, rep[i]);
        Ctl(L"BUTTON", NULL, BS_OWNERDRAW | WS_TABSTOP, 108, 140, 64, 32, D_ONCE);   /* centred pair */
        Ctl(L"BUTTON", NULL, BS_OWNERDRAW | WS_TABSTOP, 178, 140, 64, 32, D_DAILY);
        for (i = 0; i < 7; i++) Ctl(L"BUTTON", NULL, BS_OWNERDRAW | WS_TABSTOP, 26 + i * 43, 182, 40, 32, D_DAY0 + i);
        gBtnProc = (WNDPROC)SetWindowLongPtrW(Ctl(L"BUTTON", L"TEST（押している間）", BS_PUSHBUTTON | WS_TABSTOP, 14, 234, 150, 34, D_TEST),
                                              GWLP_WNDPROC, (LONG_PTR)TestProc);
        for (i = 0; i < 4; i++) SetWindowLongPtrW(GetDlgItem(gDlg, rep[i]), GWLP_WNDPROC, (LONG_PTR)RepProc);
        Ctl(L"BUTTON", L"追加", BS_DEFPUSHBUTTON | WS_TABSTOP, 184, 234, 70, 34, IDOK);
        Ctl(L"BUTTON", L"キャンセル", BS_PUSHBUTTON | WS_TABSTOP, 260, 234, 76, 34, IDCANCEL);
    } else {
        cl_split_cs(gS.cs, &s, &c, &d, &sc);
        Ctl(L"STATIC", L"名前", 0, 14, 17, 40, 18, -1);
        Ctl(L"EDIT", gS.name, ES_AUTOHSCROLL | WS_TABSTOP, 58, 14, 214, 22, D_NAME);
        SendDlgItemMessageW(gDlg, D_NAME, EM_LIMITTEXT, 12, 0);
        Ctl(L"STATIC", L"差", 0, 14, 53, 40, 18, -1);
        Ctl(L"BUTTON", L"+（進み）", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 58, 50, 90, 20, D_POS);
        Ctl(L"BUTTON", L"−（遅れ）", BS_AUTORADIOBUTTON, 154, 50, 90, 20, D_NEG);
        CheckRadioButton(gDlg, D_POS, D_NEG, s ? D_NEG : D_POS);
        Ctl(L"EDIT", L"", ES_NUMBER | ES_CENTER | WS_TABSTOP, 14, 80, 40, 22, D_OH);
        Ctl(L"STATIC", L"時間", 0, 58, 83, 34, 18, -1);
        Ctl(L"EDIT", L"", ES_NUMBER | ES_CENTER | WS_TABSTOP, 98, 80, 40, 22, D_OM);
        Ctl(L"STATIC", L"分", 0, 142, 83, 18, 18, -1);
        Ctl(L"EDIT", L"", ES_CENTER | WS_TABSTOP, 168, 80, 64, 22, D_OS);
        Ctl(L"STATIC", L"秒", 0, 236, 83, 18, 18, -1);
        SetDlgItemInt(gDlg, D_OH, c, FALSE); SetDlgItemInt(gDlg, D_OM, d, FALSE);
        swprintf(b, 40, sc % 100 ? L"%d.%02d" : L"%d", sc / 100, sc % 100);
        SetDlgItemTextW(gDlg, D_OS, b);
        Ctl(L"STATIC", L"精確な時計との差（秒は小数第2位まで）", 0, 14, 108, 264, 18, -1);
        Ctl(L"BUTTON", L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 124, 132, 74, 28, IDOK);
        Ctl(L"BUTTON", L"キャンセル", BS_PUSHBUTTON | WS_TABSTOP, 204, 132, 74, 28, IDCANCEL);
    }
    gDlgInit = 0;
    ShowWindow(gDlg, SW_SHOW);
}
static void AlarmCmd(int id)   /* the mode buttons and weekday switches of the add dialog */
{
    if (id == D_ONCE) gNewDays = 0;
    else if (id == D_DAILY) gNewDays = 0x7F;
    else if (id >= D_DAY0 && id < D_DAY0 + 7) gNewDays ^= cl_day_bit(id - D_DAY0);   /* none = once, all = every day */
    else if (id == D_HM || id == D_HP || id == D_MM || id == D_MP) { if (!gRepMouse) Step(id); return; }   /* the mouse already stepped on press */
    else return;
    ShowDays();
}
static void AddAlarm(void)
{
    int *n = &gAN[gDlgK];
    if (*n < MAXA) gA[gDlgK][(*n)++] = (Alarm){ 1, gNewHm, gNewDays };
    ArmAlarms();
    Save();
    Relayout();
}
static void ApplyOffset(void)
{
    wchar_t b[40], *p;
    GetDlgItemTextW(gDlg, D_NAME, gS.name, 16);
    for (p = gS.name; *p; p++) if (*p == L'=' || *p == L'[' || *p == L']' || *p == L';') *p = (wchar_t)(*p + 0xFEE0);   /* full width: keeps it a valid ini key */
    GetDlgItemTextW(gDlg, D_OS, b, 40);
    gS.cs = cl_hms_to_cs(IsDlgButtonChecked(gDlg, D_NEG), (int)GetDlgItemInt(gDlg, D_OH, NULL, FALSE),
                         (int)GetDlgItemInt(gDlg, D_OM, NULL, FALSE), cl_parse_cs(b));
    ConvertAlarms();
    ArmAlarms();
    SavePreset();
    Relayout();
}
static void DrawLcd(DRAWITEMSTRUCT *di)   /* the new alarm's time, in the clock's own digits */
{
    GpGraphics *g;
    GpSolidFill *on, *off;
    RF r = { 0, 0, (di->rcItem.right - di->rcItem.left) / gDs, (di->rcItem.bottom - di->rcItem.top) / gDs };
    GdipCreateFromHDC(di->hDC, &g);
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
    GdipScaleWorldTransform(g, gDs, gDs, MatrixOrderPrepend);
    FillRRc(g, r, 8, BEZEL0);
    FillRRc(g, (RF){ 5, 5, r.w - 10, r.h - 10 }, 4, LCD_BG);
    GdipCreateSolidFill(ARGB(255, 20, 24, 16), &on);   /* a little darker than the clock's ink: easy to read */
    GdipCreateSolidFill(ARGB(40, 20, 28, 16), &off);
    HourMin(g, (GpBrush *)on, (GpBrush *)off, gNewHm / 60, gNewHm % 60, 65, 9, 40, 56, 8, 5, 16, 0);
    GdipDeleteBrush((GpBrush *)on);
    GdipDeleteBrush((GpBrush *)off);
    GdipDeleteGraphics(g);
}
static LRESULT CALLBACK DlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    int id = LOWORD(wp);
    switch (msg) {
    case WM_COMMAND:
        if (gDlgInit) return 0;
        if (id == IDCANCEL) DestroyWindow(h);
        else if (gDlgKind == 2) { if (id == IDOK) { ApplyOffset(); DestroyWindow(h); } }
        else if (id == IDOK) { AddAlarm(); DestroyWindow(h); }
        else if (id != D_TEST && HIWORD(wp) == BN_CLICKED) AlarmCmd(id);
        return 0;
    case WM_TIMER:   /* held -/+: slow at first, then faster */
        if (gRep) { Step(gRep); gRepN++; SetTimer(h, 1, gRepN < 5 ? 200 : gRepN < 15 ? 90 : 40, NULL); }
        return 0;
    case WM_DRAWITEM: {   /* mode and weekday switches: dark = on, pale = off */
        DRAWITEMSTRUCT *di = (DRAWITEMSTRUCT *)lp;
        int k = (int)di->CtlID - D_DAY0, on, i;
        wchar_t n[3] = { 0 };
        HBRUSH b;
        if (di->CtlID == D_LCD) { DrawLcd(di); return TRUE; }
        if (di->CtlID == D_ONCE || di->CtlID == D_DAILY) {
            on = di->CtlID == D_ONCE ? gNewDays == 0 : gNewDays == 0x7F;
            lstrcpyW(n, di->CtlID == D_ONCE ? L"一回" : L"毎日");
        } else { on = (gNewDays & cl_day_bit(k)) != 0; n[0] = L"月火水木金土日"[k]; }
        b = CreateSolidBrush(on ? RGB(58, 62, 70) : RGB(226, 228, 232));
        FillRect(di->hDC, &di->rcItem, b);
        DeleteObject(b);
        b = CreateSolidBrush(RGB(150, 153, 160));
        FrameRect(di->hDC, &di->rcItem, b);
        DeleteObject(b);
        SetBkMode(di->hDC, TRANSPARENT);
        SetTextColor(di->hDC, on ? RGB(255, 255, 255) : RGB(140, 142, 150));
        SelectObject(di->hDC, gDlgFont);
        DrawTextW(di->hDC, n, -1, &di->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (di->itemState & ODS_FOCUS) { RECT r = di->rcItem; InflateRect(&r, -3, -3); DrawFocusRect(di->hDC, &r); }
        (void)i;
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        SetBkColor((HDC)wp, BEIGE);
        return (LRESULT)gBeige;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (gTest) { gTest = 0; if (gRing < 0) SoundStop(); }
        gRep = 0;
        DeleteObject(gDlgFont);
        gDlg = NULL;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---------- right-click menu: an alarm row, or the clock under the cursor plus the shared items ---------- */
enum { M_DATE = 100, M_ADD, M_ADJ, M_NAME, M_SYNC, M_EXIT, M_ATOG, M_ADEL, M_VWEEK, M_VPIE, M_V24, M_VVERT, M_PRESET };
static wchar_t gPn[MAXP + 1][16];
static int gPc[MAXP + 1];
static int Presets(HMENU sub)   /* saved names and differences, then 無題; returns how many */
{
    static wchar_t buf[4096];
    wchar_t *p, *next, s[64], d[40];
    int n = 0;
    GetPrivateProfileSectionW(L"Presets", buf, 4096, gIni);
    for (p = buf; *p && n < MAXP; p = next) {
        wchar_t *e = wcschr(p, L'=');
        next = p + lstrlenW(p) + 1;
        if (!e || e == p || e - p >= 16) continue;
        lstrcpynW(gPn[n], p, (int)(e - p) + 1);
        gPc[n] = _wtoi(e + 1);
        n++;
    }
    if (IniInt(L"Untitled", L"Centis", 1 << 30) != 1 << 30) { gPn[n][0] = 0; gPc[n] = IniInt(L"Untitled", L"Centis", 0); n++; }
    for (int k = 0; k < n; k++) {
        cl_fmt_diff(d, 40, gPc[k]);
        swprintf(s, 64, L"%ls（%ls）", gPn[k][0] ? gPn[k] : L"無題", d);
        AppendMenuW(sub, MF_STRING | (!wcscmp(gPn[k], gS.name) && gPc[k] == gS.cs ? MF_CHECKED : 0), M_PRESET + k, s);
    }
    return n;
}
static void Menu(void)
{
    HMENU m = CreatePopupMenu(), sub = NULL, view;
    wchar_t s[160];
    POINT pt;
    int cmd, c, ac, ak;
    GetCursorPos(&pt);
    if (MiniAt(pt, &ac, &ak)) {   /* right-click on an alarm row */
        SetForegroundWindow(gWnd);
        AppendMenuW(m, MF_STRING, M_ATOG, gA[ac][ak].on ? L"一時的に無効にする" : L"有効にする");
        AppendMenuW(m, MF_STRING, M_ADEL, L"削除");
        cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, gWnd, NULL);
        DestroyMenu(m);
        if (cmd == M_ATOG) gA[ac][ak].on ^= 1;
        else if (cmd == M_ADEL) {
            if (gRing == ac) StopRing();
            memmove(&gA[ac][ak], &gA[ac][ak + 1], (size_t)(gAN[ac] - ak - 1) * sizeof(Alarm));
            gAN[ac]--;
        } else return;
        ArmAlarms();   /* re-enabling schedules the next occurrence of its time */
        Save();
        Relayout();
        return;
    }
    c = ClockAt(pt, 0);
    if (c == 1) {   /* the offset clock: adjust first, then a separator */
        AppendMenuW(m, MF_STRING | (gAdj ? MF_CHECKED : 0), M_ADJ, L"調整");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    if (c >= 0) {
        AppendMenuW(m, MF_STRING | (gAN[c] < MAXA ? 0 : MF_GRAYED), M_ADD, L"アラームを追加…");
        if (c) {
            sub = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, M_NAME, L"名前と差の設定…");
            AppendMenuW(m, MF_POPUP | (Presets(sub) ? 0 : MF_GRAYED), (UINT_PTR)sub, L"プリセット");
        }
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    view = CreatePopupMenu();
    AppendMenuW(view, MF_STRING | (gShowDate ? MF_CHECKED : 0) | (gVert ? MF_GRAYED : 0), M_DATE, L"月日を表示");
    AppendMenuW(view, MF_STRING | (gShowWeek ? MF_CHECKED : 0) | (gVert || !gShowDate ? MF_GRAYED : 0), M_VWEEK, L"曜日を表示");
    AppendMenuW(view, MF_STRING | (gShowPie ? MF_CHECKED : 0), M_VPIE, L"円グラフを表示");
    AppendMenuW(view, MF_STRING | (gH24 ? MF_CHECKED : 0), M_V24, L"24時間表示（オフ：AM/PM）");
    AppendMenuW(view, MF_STRING | (gVert ? MF_CHECKED : 0), M_VVERT, L"日付を縦に表示");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)view, L"表示設定");
    AppendMenuW(m, MF_STRING | (gBusy ? MF_GRAYED : 0), M_SYNC, L"今すぐ時刻を合わせる");
    if (gSynced) swprintf(s, 160, L"%ls: %lld分前  PCとの差 %+.3f秒  往復 %lldms", gServer, (Mono() - gSyncMono) / CL_TICK / 60, gOff / (double)CL_TICK, gRtt / MS);
    else swprintf(s, 160, gHaveErr ? L"%ls: 合わせられません" : L"%ls: 合わせています…", gServer);
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, s);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, M_EXIT, L"終了");
    SetForegroundWindow(gWnd);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, gWnd, NULL);
    DestroyMenu(m);   /* also destroys the submenu */
    if (cmd == M_EXIT) PostMessageW(gWnd, WM_CLOSE, 0, 0);
    else if (cmd == M_SYNC) StartSync();
    else if (cmd == M_ADD) OpenDlg(1, c);
    else if (cmd == M_NAME) OpenDlg(2, 1);
    else if (cmd == M_ADJ) { gAdj ^= 1; Relayout(); }
    else if (cmd >= M_DATE && cmd < M_PRESET) {
        if (cmd == M_DATE) gShowDate ^= 1;
        else if (cmd == M_VWEEK) gShowWeek ^= 1;
        else if (cmd == M_VPIE) gShowPie ^= 1;
        else if (cmd == M_V24) gH24 ^= 1;
        else if (cmd == M_VVERT) gVert ^= 1;
        else return;
        Save();
        Relayout();
    }
    else if (cmd >= M_PRESET) { lstrcpyW(gS.name, gPn[cmd - M_PRESET]); gS.cs = gPc[cmd - M_PRESET]; ConvertAlarms(); ArmAlarms(); Save(); Relayout(); }
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    int id;
    switch (msg) {
    case WM_NCHITTEST: {   /* buttons are client area; everything else drags the window */
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &pt);
        return HitTest(pt.x, pt.y) >= 0 ? HTCLIENT : HTCAPTION;
    }
    case WM_NCLBUTTONDBLCLK: {   /* double-click a clock: keep only it; with one shown, bring both back */
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int c = ClockAt(pt, 1);
        if (c >= 0) {
            if (gShow[0] && gShow[1]) gShow[c ^ 1] = 0; else gShow[0] = gShow[1] = 1;
            Save();
            Relayout();
        }
        return 0;
    }
    case WM_NCLBUTTONDOWN:
        if (gRing >= 0) { StopRing(); return 0; }   /* any click silences a ringing alarm */
        break;
    case WM_NCRBUTTONUP:
    case WM_RBUTTONUP:
        Menu();
        return 0;
    case WM_NCRBUTTONDOWN:
    case WM_CONTEXTMENU:
        return 0;
    case WM_LBUTTONDOWN:
        if (gRing >= 0) { StopRing(); return 0; }
        if ((gPress = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp))) < 0) return 0;
        SetCapture(h);
        if (gPress > B_CLOSE) Press(gPress);
        RedrawAll();
        return 0;
    case WM_LBUTTONUP:
        id = gPress;
        gPress = -1;
        ReleaseCapture();
        if (id >= 0 && id <= B_CLOSE && id == HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp))) {
            if (id == B_CLOSE) { PostMessageW(h, WM_CLOSE, 0, 0); return 0; }
            gTop = !gTop; Topmost(); Save();
        }
        RedrawAll();
        return 0;
    case WM_CAPTURECHANGED:
        if (gPress >= 0) { gPress = -1; RedrawAll(); }
        return 0;
    case WM_MOUSEMOVE:
        if ((id = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp))) != gHover) {
            TRACKMOUSEEVENT te = { sizeof te, TME_LEAVE, h, 0 };
            TrackMouseEvent(&te);
            gHover = id;
            RedrawAll();
        }
        return 0;
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
        if (gHover >= 0) { gHover = -1; RedrawAll(); }
        break;
    case WM_TIMER:
        if (wp == TM_TICK) Tick();
        else if (wp == TM_SYNC) { KillTimer(h, TM_SYNC); StartSync(); }
        else if (wp == TM_RINGEND) StopRing();
        return 0;
    case WM_APP_SYNC: {
        SyncRes *r = (SyncRes *)lp;
        gBusy = 0;
        if (r->ok) {
            gOff = r->off; gRtt = r->rtt; gSynced = 1; gHaveErr = 0;
            gSyncMono = Mono();
            JumpBase();
            ArmAlarms();
        } else gHaveErr = 1;
        SetTimer(h, TM_SYNC, r->ok ? gSyncMin * 60000u : 5 * 60000u, NULL);   /* failed: retry in 5 min */
        HeapFree(GetProcessHeap(), 0, r);
        RedrawAll();
        return 0;
    }
    case WM_TIMECHANGE:     /* fires when the OS clock is stepped (not when w32time slews it) */
        CheckJump(1);
        ArmAlarms();
        RedrawAll();
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC) { CheckJump(0); SetTimer(h, TM_SYNC, 5000, NULL); }
        return TRUE;
    case MM_WOM_DONE:
        if ((HWAVEOUT)wp == gAWo) {
            SoundFill((WAVEHDR *)lp);
            waveOutWrite(gAWo, (WAVEHDR *)lp, sizeof(WAVEHDR));
        }
        return 0;
    case WM_SIZE:
        if (wp == SIZE_RESTORED) RedrawAll();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top,
               gMdc, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        gScale = HIWORD(wp) / 96.0f;
        SetWindowPos(h, NULL, r->left, r->top, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
        Relayout();
        return 0;
    }
    case WM_EXITSIZEMOVE: {
        RECT r;
        GetWindowRect(h, &r);
        Save();   /* creates the file with its BOM first */
        IniPut(L"Clock", L"X", r.left);
        IniPut(L"Clock", L"Y", r.top);
        return 0;
    }
    case WM_DESTROY:
        SoundStop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void InitGraphics(void)
{
    static const wchar_t *names[] = { L"Meiryo UI", L"Yu Gothic UI", L"Meiryo", L"Noto Sans CJK JP", L"Segoe UI" };
    int i;
    for (i = 0; i < 5 && GdipCreateFontFamilyFromName(names[i], NULL, &gFam) != Ok; i++) {}
    if (i == 5) GdipGetGenericFontFamilySansSerif(&gFam);
}

#ifdef SHOTS
/* Developer build: PreciseClock-shots.exe --shot out.png <state> renders a fixed moment to PNG at 2x. */
static int Shot(const wchar_t *file, const wchar_t *what)
{
    static const CLSID png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    SYSTEMTIME lt = { 2026, 12, 4, 10, 12, 34, 56, 0 }, u;   /* Thu 2026-12-10 12:34:56.63 local */
    FILETIME f;
    GpBitmap *bm;
    GpGraphics *g;
    TzSpecificLocalTimeToSystemTime(NULL, &lt, &u);
    SystemTimeToFileTime(&u, &f);
    gNow = (long long)((ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime) + 630 * MS;
    gIni[0] = 0;
    gSynced = 1; gRtt = 14 * MS; gSyncMono = Mono();
    gS.cs = -235;
    lstrcpyW(gS.name, L"サーバー");
    gA[0][0] = (Alarm){ 1, 7 * 60 + 30, 0x7F };       /* enabled */
    gA[0][1] = (Alarm){ 0, 12 * 60, 0x3E };            /* disabled */
    gA[1][0] = (Alarm){ 0, 12 * 60 + 35, 0 };          /* a once-alarm that has rung */
    gA[1][1] = (Alarm){ 1, 18 * 60 + 20, 0x1F, 1 };    /* converted by an offset change: green */
    gA[1][2] = (Alarm){ 0, 7 * 60 + 5, 0x3E, 1 };      /* converted and disabled */
    gAN[0] = 2; gAN[1] = 3;
    if (!wcscmp(what, L"adjust")) { gAdj = 1; gAN[0] = gAN[1] = 0; }
    if (!wcscmp(what, L"h24")) gH24 = 1;
    if (!wcscmp(what, L"vertical")) { gVert = 1; gAN[0] = 1; gAN[1] = 0; }
    if (!wcscmp(what, L"nopie")) { gShowPie = 0; gShowWeek = 0; }
    if (!wcscmp(what, L"hidden")) gShow[1] = 0;   /* the offset clock hidden, its alarm rows stay */
    if (!wcscmp(what, L"single")) { gShow[0] = 0; gSynced = 0; }
    gScale = 2;
    Layout();
    gBw = (int)ceilf(gW * 2); gBh = (int)ceilf(gH * 2);
    MakeCase();
    GdipCreateBitmapFromScan0(gBw, gBh, 0, PixelFormat32bppPARGB, NULL, &bm);
    GdipGetImageGraphicsContext((GpImage *)bm, &g);
    GdipScaleWorldTransform(g, 2, 2, MatrixOrderPrepend);
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
    GdipSetPixelOffsetMode(g, PixelOffsetModeHalf);
    GdipSetTextRenderingHint(g, TextRenderingHintAntiAlias);
    DrawAll(g);
    GdipDeleteGraphics(g);
    GdipSaveImageToFile((GpImage *)bm, file, &png, NULL);
    GdipDisposeImage((GpImage *)bm);
    return 0;
}
#endif

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE hp, PWSTR cmd, int show)
{
    WNDCLASSEXW wc = { sizeof wc };
    GdiplusStartupInput gin = { 1, NULL, FALSE, FALSE };
    ULONG_PTR tok;
    RECT wa;
    MSG m;
    POINT pos;
    int w, h, corner = 2 /* DWMWCP_ROUND */;
    (void)hp; (void)cmd;
    gInst = hi;
    pQITP = (VOID (WINAPI *)(PULONGLONG))(void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "QueryInterruptTimePrecise");
    GdiplusStartup(&tok, &gin, NULL);
    InitGraphics();
#ifdef SHOTS
    if (__argc >= 4 && !wcscmp(__wargv[1], L"--shot")) return Shot(__wargv[2], __wargv[3]);
#endif
    Load();
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"zmlworks.PreciseClock";
    RegisterClassExW(&wc);
    wc.lpfnWndProc = DlgProc;
    wc.hIcon = wc.hIconSm = NULL;
    wc.hbrBackground = gBeige = CreateSolidBrush(BEIGE);
    wc.lpszClassName = L"zmlworks.PCDlg";
    RegisterClassExW(&wc);
    gWnd = CreateWindowExW(WS_EX_APPWINDOW, L"zmlworks.PreciseClock", APPNAME, WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
                           0, 0, 100, 100, NULL, NULL, hi, NULL);
    if (!gWnd) return 1;
    DwmSetWindowAttribute(gWnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof corner);
    gScale = GetDpiForWindow(gWnd) / 96.0f;
    Layout();
    w = (int)ceilf(gW * gScale); h = (int)ceilf(gH * gScale);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    pos.x = IniInt(L"Clock", L"X", wa.right - w - 24);
    pos.y = IniInt(L"Clock", L"Y", wa.top + 24);
    if (!MonitorFromPoint(pos, MONITOR_DEFAULTTONULL)) { pos.x = wa.right - w - 24; pos.y = wa.top + 24; }
    SetWindowPos(gWnd, NULL, pos.x, pos.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    gScale = GetDpiForWindow(gWnd) / 96.0f;   /* may differ on the saved monitor */
    if (gTop) Topmost();
    timeBeginPeriod(1);   /* the 0.1 s ticks land within ~1 ms of the boundary */
    JumpBase();
    Relayout();
    ArmAlarms();
    ShowWindow(gWnd, show);
    StartSync();
    Tick();
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (gDlg && IsDialogMessageW(gDlg, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    timeEndPeriod(1);
    GdiplusShutdown(tok);
    return 0;
}
