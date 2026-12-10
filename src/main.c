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
#define W_LOG 300
#define ARGB(a, r, g, b) ((ARGB)(((DWORD)(a) << 24) | ((DWORD)(r) << 16) | ((DWORD)(g) << 8) | (DWORD)(b)))
#define WM_APP_SYNC (WM_APP + 1)
#define MS 10000LL              /* FILETIME ticks per ms */
#define JUMP_LIMIT (50 * MS)    /* OS clock moved against the steady clock by more than this -> it was set */

/* ---------- buttons ---------- */
enum { B_PIN, B_CLOSE, B_ALM0, B_ALM1, B_ADJ, B_M1S, B_M01, B_SET, B_P01, B_P1S, B_EDIT };
enum { E_HM, E_HP, E_MM, E_MP, E_ONOFF, E_TEST, E_ONCE, E_DAILY, E_D0, E_N = E_D0 + 7 };
#define B_COUNT (B_EDIT + 2 * E_N)
typedef struct { float x, y, w, h; } RF;
static RF gBtn[B_COUNT], gLcd[2], gMini[2], gPie[2], gSecR[2];
static float gH = 200;

/* ---------- state ---------- */
typedef struct { int kind; int ds; wchar_t oname[40], zname[40], zone[128]; DYNAMIC_TIME_ZONE_INFORMATION tz; int tzok; } Second;
static const struct { const wchar_t *name, *key; } CITY[] = {
    { L"ニューヨーク", L"Eastern Standard Time" }, { L"シカゴ", L"Central Standard Time" },
    { L"ロサンゼルス", L"Pacific Standard Time" }, { L"ホノルル", L"Hawaiian Standard Time" },
    { L"ロンドン", L"GMT Standard Time" }, { L"パリ", L"Romance Standard Time" },
    { L"ベルリン", L"W. Europe Standard Time" }, { L"モスクワ", L"Russian Standard Time" },
    { L"ドバイ", L"Arabian Standard Time" }, { L"ニューデリー", L"India Standard Time" },
    { L"シンガポール", L"Singapore Standard Time" }, { L"北京", L"China Standard Time" },
    { L"ソウル", L"Korea Standard Time" }, { L"シドニー", L"AUS Eastern Standard Time" },
    { L"協定世界時", L"UTC" },
};
#define NCITY (int)(sizeof CITY / sizeof CITY[0])
enum { K_NONE, K_OFFSET, K_ZONE };
static HWND gWnd;
static Second gS = { K_OFFSET, 0, L"サーバー", L"ニューヨーク", L"Eastern Standard Time" };
static Alarm gA[2] = { { 0, 7 * 60, 0x7F }, { 0, 7 * 60, 0x7F } };
static long long gNext[2] = { -1, -1 };
static int gShowDate = 1, gShow[2] = { 1, 1 }, gTop, gAdj, gEdit[2], gRing = -1, gTest;
static int gHover = -1, gPress = -1, gSyncMin = 60;
static float gScale = 1;
static wchar_t gIni[MAX_PATH], gServer[128] = L"ntp.nict.jp";
static long long gNow, gLastSec = -1;
static int gLastStep = -1;
/* time sync */
static long long gOff;                       /* precise - system, ticks */
static int gSynced, gHaveErr;
static long long gSyncMono, gRtt, gJSys, gJMono, gLastAutoSync = -(1LL << 60);
static volatile LONG gBusy;
static GpFontFamily *gFam;
enum { TM_TICK = 1, TM_SYNC, TM_REPEAT, TM_RINGEND };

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

static int Visible(int i)
{
    int second = gS.kind != K_NONE && gShow[1];
    return i ? second : gShow[0] || !second;
}
/* local wall time of clock i at precise time `now` */
static int ClockLocal(int i, long long now, SYSTEMTIME *lt)
{
    long long ft = now + (i && gS.kind == K_OFFSET ? gS.ds * 100 * MS : 0);
    FILETIME f = { (DWORD)ft, (DWORD)((ULONGLONG)ft >> 32) };
    SYSTEMTIME u;
    FileTimeToSystemTime(&f, &u);
    if (i && gS.kind == K_ZONE)   /* the dynamic info starts with a plain TIME_ZONE_INFORMATION (current rules) */
        return gS.tzok && SystemTimeToTzSpecificLocalTime((TIME_ZONE_INFORMATION *)&gS.tz, &u, lt);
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
static void SetZone(const wchar_t *key)
{
    DWORD i;
    DYNAMIC_TIME_ZONE_INFORMATION d;
    gS.tzok = 0;
    for (i = 0; !EnumDynamicTimeZoneInformation(i, &d); i++)
        if (!wcscmp(d.TimeZoneKeyName, key)) { gS.tz = d; gS.tzok = 1; break; }
    lstrcpynW(gS.zone, key, 128);
}
static void Load(void)
{
    wchar_t *p, b[128];
    static const wchar_t *as[2] = { L"Alarm1", L"Alarm2" };
    int i;
    GetModuleFileNameW(NULL, gIni, MAX_PATH);
    if ((p = wcsrchr(gIni, L'\\'))) lstrcpyW(p + 1, L"PreciseClock.ini");
    GetPrivateProfileStringW(L"Clock", L"Server", L"ntp.nict.jp", gServer, 128, gIni);
    gSyncMin = IniInt(L"Clock", L"SyncMinutes", 60);
    if (gSyncMin < 10) gSyncMin = 10;
    gShowDate = IniInt(L"Clock", L"ShowDate", 1);
    gShow[0] = IniInt(L"Clock", L"ShowPrecise", 1);
    gShow[1] = IniInt(L"Clock", L"ShowSecond", 1);
    gTop = IniInt(L"Clock", L"Topmost", 0);
    gS.kind = IniInt(L"Second", L"Kind", K_OFFSET);
    gS.ds = IniInt(L"Second", L"Tenths", 0);
    GetPrivateProfileStringW(L"Second", L"Name", L"サーバー", gS.oname, 40, gIni);
    GetPrivateProfileStringW(L"Second", L"ZoneName", L"ニューヨーク", gS.zname, 40, gIni);
    GetPrivateProfileStringW(L"Second", L"Zone", L"Eastern Standard Time", b, 128, gIni);
    SetZone(b);
    for (i = 0; i < 2; i++) {
        int t = IniInt(as[i], L"Time", 700);
        gA[i].on = IniInt(as[i], L"On", 0);
        gA[i].hm = (t / 100 % 24) * 60 + t % 100 % 60;
        gA[i].days = IniInt(as[i], L"Days", 0x7F) & 0x7F;
    }
}
static void Save(void)
{
    static const wchar_t *as[2] = { L"Alarm1", L"Alarm2" };
    HANDLE f;
    int i;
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
    IniPut(L"Clock", L"ShowPrecise", gShow[0]);
    IniPut(L"Clock", L"ShowSecond", gShow[1]);
    IniPut(L"Clock", L"Topmost", gTop);
    IniPut(L"Second", L"Kind", gS.kind);
    IniPut(L"Second", L"Tenths", gS.ds);
    WritePrivateProfileStringW(L"Second", L"Name", gS.oname, gIni);
    WritePrivateProfileStringW(L"Second", L"ZoneName", gS.zname, gIni);
    WritePrivateProfileStringW(L"Second", L"Zone", gS.zone, gIni);
    for (i = 0; i < 2; i++) {
        IniPut(as[i], L"On", gA[i].on);
        IniPut(as[i], L"Time", gA[i].hm / 60 * 100 + gA[i].hm % 60);
        IniPut(as[i], L"Days", gA[i].days);
    }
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
static void Ring(int i)
{
    FLASHWINFO fi = { sizeof fi, gWnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0 };
    gRing = i;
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
}
static void ArmAlarms(void)
{
    SYSTEMTIME t;
    int i;
    for (i = 0; i < 2; i++) gNext[i] = ClockLocal(i, PreciseFt(), &t) ? cl_alarm_next(&gA[i], Wall(&t)) : -1;
}
static int CheckAlarms(long long now)   /* returns 1 when an alarm fired (the layout may change) */
{
    SYSTEMTIME t;
    long long w;
    int i, fired = 0;
    for (i = 0; i < 2; i++) {
        if (!gA[i].on || (i && gS.kind == K_NONE) || gNext[i] < 0 || !ClockLocal(i, now, &t)) continue;
        if ((w = Wall(&t)) < gNext[i]) continue;
        if (w - gNext[i] < 300) Ring(i);     /* woke from sleep long after: skip quietly */
        if (!gA[i].days) { gA[i].on = 0; Save(); }
        gNext[i] = cl_alarm_next(&gA[i], w);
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
/* HH:MM (leading hour blank) at x,y; returns the right edge */
static float HourMin(GpGraphics *g, GpBrush *on, GpBrush *off, int hh, int mm, float x, float y, float dw, float dh, float th, float gap, float colw)
{
    Digit(g, on, off, hh >= 10 ? hh / 10 : -1, x, y, dw, dh, th); x += dw + gap;
    Digit(g, on, off, hh % 10, x, y, dw, dh, th); x += dw + gap;
    Dot(g, on, x + colw / 2 - gap / 2, dh * 0.30f, th * 0.95f, dh, y);
    Dot(g, on, x + colw / 2 - gap / 2, dh * 0.72f, th * 0.95f, dh, y);
    x += colw;
    Digit(g, on, off, mm / 10, x, y, dw, dh, th); x += dw + gap;
    Digit(g, on, off, mm % 10, x, y, dw, dh, th);
    return x + dw;
}

/* LCD panel colours: a shade darker / dimmer than Keypad Timer's olive (176,188,156) */
#define LCD_BG   ARGB(255, 146, 156, 130)
#define LCD_INK  ARGB(255, 20, 24, 18)
#define LCD_OFF  ARGB(30, 24, 32, 20)
#define BEZEL0   ARGB(255, 46, 47, 50)
#define BEZEL1   ARGB(255, 246, 196, 140)   /* pale orange: the second (offset / world) clock */
#define TXT      ARGB(255, 44, 46, 50)

static int PieLit(int i)   /* lit wedges 1..10; offsets are whole 0.1 s, so both pies step together */
{
    long long t = gNow / (100 * MS) + (i && gS.kind == K_OFFSET ? gS.ds : 0);
    return (int)((t % 10 + 10) % 10) + 1;
}
static int gPieLit[2];
static void Wedge(GpGraphics *g, GpBrush *b, RF r, int k)   /* ring sector k of 10, clockwise from 12 o'clock */
{
    GpPath *p;
    float a = -90 + k * 36 + 2.5f, h = r.w * 0.16f;
    GdipCreatePath(FillModeAlternate, &p);
    GdipAddPathArc(p, r.x, r.y, r.w, r.h, a, 31);
    GdipAddPathArc(p, r.x + r.w / 2 - h, r.y + r.h / 2 - h, 2 * h, 2 * h, a + 31, -31);
    GdipClosePathFigure(p);
    GdipFillPath(g, b, p);
    GdipDeletePath(p);
}
/* incremental: within a second only the newly lit wedges are drawn; the whole pie when it restarts */
static void DrawPie(GpGraphics *g, int i, int full)
{
    RF r = gPie[i];
    GpSolidFill *on, *off, *bg;
    int k, lit = PieLit(i), from = gPieLit[i];
    GdipCreateSolidFill(LCD_INK, &on);
    if (full || lit < from) {
        GdipCreateSolidFill(LCD_OFF, &off);
        GdipCreateSolidFill(LCD_BG, &bg);
        GdipFillRectangle(g, (GpBrush *)bg, r.x - 1, r.y - 1, r.w + 2, r.h + 2);
        for (k = 0; k < 10; k++) Wedge(g, (GpBrush *)(k < lit ? on : off), r, k);
        GdipDeleteBrush((GpBrush *)off);
        GdipDeleteBrush((GpBrush *)bg);
    } else
        for (k = from; k < lit; k++) Wedge(g, (GpBrush *)on, r, k);
    gPieLit[i] = lit;
    GdipDeleteBrush((GpBrush *)on);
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
static void DrawSecs(GpGraphics *g, int i, int sec)   /* seconds: smaller digits, bottom-aligned */
{
    RF r = gSecR[i];
    GpSolidFill *on, *off;
    GdipCreateSolidFill(LCD_INK, &on);
    GdipCreateSolidFill(LCD_OFF, &off);
    Digit(g, (GpBrush *)on, (GpBrush *)off, sec / 10, r.x + 1, r.y + 1, 16, 30, 4);
    Digit(g, (GpBrush *)on, (GpBrush *)off, sec % 10, r.x + 20, r.y + 1, 16, 30, 4);
    GdipDeleteBrush((GpBrush *)on);
    GdipDeleteBrush((GpBrush *)off);
}
static void DrawClock(GpGraphics *g, int i)
{
    static const wchar_t *wd = L"日月火水木金土";
    RF r = gLcd[i], p = { r.x + 5, r.y + 5, r.w - 10, r.h - 10 };
    SYSTEMTIME t;
    GpSolidFill *on, *off;
    wchar_t s[80], d[24];
    int ok = ClockLocal(i, gNow, &t);
    float x;
    FillRRc(g, r, 8, i ? BEZEL1 : BEZEL0);
    FillRRc(g, p, 4, LCD_BG);
    GdipCreateSolidFill(LCD_INK, &on);
    GdipCreateSolidFill(LCD_OFF, &off);
    if (!ok) t = (SYSTEMTIME){ 0 };
    if (gShowDate && ok) {   /* month . day  weekday, small digits like a desk clock */
        float dw = 8.5f, dh = 14, th = 2.3f, y = p.y + 5;
        x = p.x + 8;
        Digit(g, (GpBrush *)on, (GpBrush *)off, t.wMonth >= 10 ? t.wMonth / 10 : -1, x, y, dw, dh, th); x += dw + 2;
        Digit(g, (GpBrush *)on, (GpBrush *)off, t.wMonth % 10, x, y, dw, dh, th); x += dw + 2;
        Dot(g, (GpBrush *)on, x + 1.5f, dh - 1.5f, 2.4f, dh, y); x += 5;
        Digit(g, (GpBrush *)on, (GpBrush *)off, t.wDay / 10, x, y, dw, dh, th); x += dw + 2;
        Digit(g, (GpBrush *)on, (GpBrush *)off, t.wDay % 10, x, y, dw, dh, th); x += dw + 5;
        d[0] = wd[t.wDayOfWeek]; d[1] = 0;
        Text(g, d, (RF){ x, y - 5, 24, dh + 10 }, 12.5f, LCD_INK, 0, 0);
    }
    if (i == 0) RadioMark(g, p.x + p.w - 30, p.y + 4, Health());
    else {
        SYSTEMTIME m;
        if (gS.kind == K_OFFSET) cl_fmt_offset(d, 24, gS.ds);
        else if (ok && ClockLocal(0, gNow, &m)) cl_fmt_zone_diff(d, 24, (int)((Wall(&t) - Wall(&m)) / 60));
        else lstrcpyW(d, L"?");
        swprintf(s, 80, L"%ls %ls", gS.kind == K_OFFSET ? gS.oname : gS.zname, d);
        Text(g, s, (RF){ p.x + 70, p.y + 3, p.w - 78, 18 }, 11.5f, LCD_INK, 2, 0);
    }
    x = HourMin(g, (GpBrush *)on, (GpBrush *)off, ok ? t.wHour : 0, ok ? t.wMinute : 0, p.x + 10, p.y + 25, 29, 48, 6.2f, 4, 11);
    gSecR[i] = (RF){ x + 6, p.y + 42, 41, 32 };
    DrawSecs(g, i, t.wSecond);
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
static void DrawMini(GpGraphics *g, int i)
{
    RF r = gMini[i], p = { r.x + 2.5f, r.y + 2.5f, r.w - 5, r.h - 5 };
    GpSolidFill *on, *off;
    wchar_t s[16];
    if (!(gA[i].on || gEdit[i] || gRing == i)) return;   /* enabled alarms are always shown */
    FillRRc(g, r, 5, i ? BEZEL1 : BEZEL0);
    FillRRc(g, p, 3, LCD_BG);
    if (gRing == i && (gNow / (500 * MS)) % 2) return;      /* blink while ringing */
    GdipCreateSolidFill(LCD_INK, &on);
    GdipCreateSolidFill(LCD_OFF, &off);
    Bell(g, (GpBrush *)(gA[i].on ? on : off), p.x + 10, p.y + 10);
    HourMin(g, (GpBrush *)on, (GpBrush *)off, gA[i].hm / 60, gA[i].hm % 60, p.x + 22, p.y + 3, 9.5f, 15, 2.4f, 2, 6);
    cl_days_label(s, 16, gA[i].days);
    Text(g, s, (RF){ p.x + 76, p.y, p.w - 80, p.h }, 11.5f, gA[i].on ? LCD_INK : ARGB(110, 20, 24, 18), 2, 0);
    GdipDeleteBrush((GpBrush *)on);
    GdipDeleteBrush((GpBrush *)off);
}

static int Active(int id)
{
    int k, e;
    if (id == B_ALM0 || id == B_ALM1) return gEdit[id - B_ALM0];
    if (id == B_ADJ) return gAdj;
    if (id < B_EDIT) return 0;
    k = (id - B_EDIT) / E_N; e = (id - B_EDIT) % E_N;
    if (e == E_ONOFF) return gA[k].on;
    if (e == E_TEST) return gTest;
    if (e == E_ONCE) return gA[k].days == 0;
    if (e == E_DAILY) return gA[k].days == 0x7F;
    if (e >= E_D0) return gA[k].days != 0x7F && (gA[k].days & cl_day_bit(e - E_D0));
    return 0;
}
static void Label(int id, wchar_t *s)
{
    static const wchar_t *top[] = { L"", L"", L"アラーム", L"アラーム", L"調整", L"−1秒", L"−0.1秒", L"SET", L"+0.1秒", L"+1秒" };
    static const wchar_t *ed[] = { L"時−", L"時+", L"分−", L"分+", L"", L"TEST", L"一回", L"毎日" };
    int k = (id - B_EDIT) / E_N, e = (id - B_EDIT) % E_N;
    if (id < B_EDIT) lstrcpyW(s, top[id]);
    else if (e == E_ONOFF) lstrcpyW(s, gA[k].on ? L"オン" : L"オフ");
    else if (e >= E_D0) { s[0] = L"月火水木金土日"[e - E_D0]; s[1] = 0; }
    else lstrcpyW(s, ed[e]);
}
static void DrawBtn(GpGraphics *g, int id)
{
    RF r = gBtn[id];
    wchar_t s[16];
    int act = Active(id);
    ARGB top = ARGB(255, 246, 247, 249), bot = ARGB(255, 196, 199, 205), ink = TXT;
    if (act) { top = ARGB(255, 92, 96, 104); bot = ARGB(255, 60, 63, 70); ink = ARGB(255, 250, 250, 252); }
    if (gHover == id) { top = Mix(top, 0xFFFFFFFF, 0.35f); bot = Mix(bot, 0xFFFFFFFF, 0.25f); }
    if (gPress == id) { ARGB u = top; top = Mix(bot, 0, 0.12f); bot = u; }
    FillRRc(g, r, 5, ARGB(255, 128, 131, 138));                                     /* rim */
    FillGrad(g, (RF){ r.x + 1, r.y + 1, r.w - 2, r.h - 2 }, 4, top, bot);
    Label(id, s);
    Text(g, s, r, id == B_SET ? 12 : 11.5f, ink, 1, 0);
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
static void DrawCase(GpGraphics *g) { FillGrad(g, (RF){ 0, 0, W_LOG, gH }, 0, ARGB(255, 226, 228, 232), ARGB(255, 178, 181, 187)); }   /* silver */
static void DrawAll(GpGraphics *g)
{
    int i;
    GpPen *pen;
    DrawCase(g);
    FillGrad(g, (RF){ 0, 0, W_LOG, 30 }, 0, ARGB(255, 248, 249, 251), ARGB(255, 200, 203, 209));  /* silver title bar */
    GdipCreatePen1(ARGB(255, 150, 153, 160), 1, UnitWorld, &pen);
    GdipDrawLine(g, pen, 0, 30, W_LOG, 30);
    GdipDeletePen(pen);
    Text(g, APPNAME, (RF){ 12, 4, 120, 22 }, 12, TXT, 0, 0);
    for (i = 0; i < 2; i++) if (Visible(i)) {
        DrawClock(g, i);
        DrawPie(g, i, 1);
        DrawMini(g, i);
    }
    for (i = 0; i < B_COUNT; i++) if (gBtn[i].w > 0) { if (i <= B_CLOSE) DrawSysBtn(g, i); else DrawBtn(g, i); }
}

/* ---------- layout (logical px at 96 dpi; the window height follows what is shown) ---------- */
static void Layout(void)
{
    float y = 38;
    int i, k;
    memset(gBtn, 0, sizeof gBtn);
    gBtn[B_PIN] = (RF){ W_LOG - 56, 5, 20, 20 };
    gBtn[B_CLOSE] = (RF){ W_LOG - 30, 5, 20, 20 };
    for (i = 0; i < 2; i++) {
        if (!Visible(i)) { gLcd[i] = gMini[i] = gPie[i] = (RF){ 0 }; continue; }
        gLcd[i] = (RF){ 10, y, W_LOG - 20, 90 };
        gPie[i] = (RF){ W_LOG - 56, y + 36, 34, 34 };
        y += 94;
        if (i && gAdj) {   /* offset buttons appear only after 調整 */
            float w = (W_LOG - 20 - 16) / 5.0f;
            for (k = 0; k < 5; k++) gBtn[B_M1S + k] = (RF){ 10 + k * (w + 4), y, w, 26 };
            y += 30;
        }
        gMini[i] = (RF){ 10, y, 150, 26 };
        if (i && gS.kind == K_OFFSET) gBtn[B_ADJ] = (RF){ W_LOG - 136, y, 58, 26 };
        gBtn[B_ALM0 + i] = (RF){ W_LOG - 74, y, 64, 26 };
        y += 30;
        if (gEdit[i]) {
            int b = B_EDIT + i * E_N;
            float dw = (W_LOG - 20 - 88) / 7.0f;
            for (k = 0; k < 4; k++) gBtn[b + E_HM + k] = (RF){ 10 + k * 40, y, 36, 26 };
            gBtn[b + E_ONOFF] = (RF){ 174, y, 54, 26 };
            gBtn[b + E_TEST] = (RF){ W_LOG - 66, y, 56, 26 };
            y += 30;
            gBtn[b + E_ONCE] = (RF){ 10, y, 40, 26 };
            gBtn[b + E_DAILY] = (RF){ 52, y, 40, 26 };
            for (k = 0; k < 7; k++) gBtn[b + E_D0 + k] = (RF){ 98 + k * dw, y, dw - 2, 26 };
            y += 30;
        }
        y += 6;
    }
    gH = y;
}

/* ---------- back buffer: full redraw once a second, only the pies in between ---------- */
static HDC gMdc;
static HBITMAP gBmp;
static GpBitmap *gBm;   /* GDI+ view of the DIB's pixels */
static int gBw, gBh;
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
/* level 0: only the pies (10x a second); 1: each second, the seconds digits, or the whole clock and alarm
   LCDs when that clock's minute turns (or it rings); 2: everything */
static void Redraw(int level)
{
    GpGraphics *g;
    int i;
    if (!gMdc || IsIconic(gWnd)) return;
    g = BeginDraw();
    if (level == 2) DrawAll(g);
    else for (i = 0; i < 2; i++) if (Visible(i)) {
        SYSTEMTIME t;
        int whole = 0;
        if (level == 1 && ClockLocal(i, gNow, &t) && t.wSecond && gRing != i) {
            GpSolidFill *bg;
            RF r = gSecR[i];
            GdipCreateSolidFill(LCD_BG, &bg);
            GdipFillRectangle(g, (GpBrush *)bg, r.x, r.y, r.w, r.h);
            GdipDeleteBrush((GpBrush *)bg);
            DrawSecs(g, i, t.wSecond);
            Invalidate(r);
        } else if (level == 1) {
            RF r[2] = { gLcd[i], gMini[i] };
            int k;
            for (k = 0; k < 2; k++) {   /* repaint the case under each panel first so the rounded edges stay clean */
                GdipSetClipRect(g, r[k].x, r[k].y, r[k].w, r[k].h, CombineModeReplace);
                DrawCase(g);
            }
            GdipResetClip(g);
            DrawClock(g, i);
            DrawMini(g, i);
            Invalidate(gLcd[i]);
            Invalidate(gMini[i]);
            whole = 1;
        }
        DrawPie(g, i, whole);
        Invalidate(gPie[i]);
    }
    GdipDeleteGraphics(g);
    if (level == 2) InvalidateRect(gWnd, NULL, FALSE);
}
static void Relayout(void)
{
    int w, h;
    RECT wr;
    Layout();
    w = (int)ceilf(W_LOG * gScale); h = (int)ceilf(gH * gScale);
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
    Redraw(2);
}

/* ---------- behaviour ---------- */
static void Tick(void)
{
    long long sec;
    int step, full = 0;
    CheckJump(0);
    gNow = PreciseFt();
    sec = gNow / CL_TICK;
    step = (int)(gNow / (100 * MS) % 10);
    if (sec != gLastSec) { gLastSec = sec; full = CheckAlarms(gNow) ? 2 : 1; }
    else if (gRing >= 0 && step == 5) full = 1;
    if (full) Redraw(full);
    else if (step != gLastStep) Redraw(0);
    gLastStep = step;
    SetTimer(gWnd, TM_TICK, (UINT)((100 * MS - gNow % (100 * MS)) / MS) + 1, NULL);   /* just after the next 0.1 s */
}
static void Edited(void) { ArmAlarms(); Redraw(2); }
static void EditStep(int id)
{
    int k = (id - B_EDIT) / E_N, e = (id - B_EDIT) % E_N;
    int d = e == E_HM ? -60 : e == E_HP ? 60 : e == E_MM ? -1 : 1;
    gA[k].hm = ((gA[k].hm + d) % 1440 + 1440) % 1440;
    gA[k].on = 1;   /* changing the time arms it */
    Edited();
}
static void SetOffset(int ds)
{
    gS.ds = ds;
    ArmAlarms();
    Save();
    Redraw(2);
}
static void Press(int id)   /* acts on button down (SET needs the exact moment) */
{
    int k = (id - B_EDIT) / E_N, e = (id - B_EDIT) % E_N;
    if (id == B_ALM0 || id == B_ALM1) { gEdit[id - B_ALM0] ^= 1; Relayout(); return; }
    if (id == B_ADJ) { gAdj ^= 1; Relayout(); return; }
    if (id >= B_M1S && id <= B_P1S) {
        static const int step[5] = { -10, -1, 0, 1, 10 };
        SetOffset(id == B_SET ? cl_set_offset_ds(PreciseFt() / MS) : gS.ds + step[id - B_M1S]);
        return;
    }
    if (id < B_EDIT) return;
    if (e <= E_MP) { EditStep(id); SetTimer(gWnd, TM_REPEAT, 400, NULL); return; }
    if (e == E_TEST) { gTest = 1; SoundStart(); Redraw(2); return; }   /* sounds only while held */
    if (e == E_ONOFF) gA[k].on ^= 1;
    else if (e == E_ONCE) { gA[k].days = 0; gA[k].on = 1; }
    else if (e == E_DAILY) { gA[k].days = 0x7F; gA[k].on = 1; }
    else {
        int b = cl_day_bit(e - E_D0);   /* from 一回 / 毎日 a day button picks just that day */
        gA[k].days = gA[k].days == 0 || gA[k].days == 0x7F ? b : gA[k].days ^ b;
        gA[k].on = 1;
    }
    Save();
    Edited();
}
static void Release(int id)
{
    KillTimer(gWnd, TM_REPEAT);
    if (id >= B_EDIT) {
        int e = (id - B_EDIT) % E_N;
        if (e == E_TEST) { gTest = 0; if (gRing < 0) SoundStop(); }
        if (e <= E_MP) Save();
    }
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

enum { M_DATE = 100, M_SHOW0, M_SHOW1, M_NONE, M_OFFSET, M_SYNC, M_EXIT, M_CITY = 200 };
static void Menu(void)
{
    HMENU m = CreatePopupMenu(), sub = CreatePopupMenu();
    wchar_t s[160];
    POINT pt;
    int i, cmd, z = gS.kind == K_ZONE;
    AppendMenuW(sub, MF_STRING | (gS.kind == K_NONE ? MF_CHECKED : 0), M_NONE, L"なし");
    swprintf(s, 160, L"ずれのある時計（%ls）", gS.oname);
    AppendMenuW(sub, MF_STRING | (gS.kind == K_OFFSET ? MF_CHECKED : 0), M_OFFSET, s);
    AppendMenuW(sub, MF_SEPARATOR, 0, NULL);
    for (i = 0; i < NCITY; i++)
        AppendMenuW(sub, MF_STRING | (z && !wcscmp(gS.zone, CITY[i].key) ? MF_CHECKED : 0), M_CITY + i, CITY[i].name);
    AppendMenuW(m, MF_STRING | (gShowDate ? MF_CHECKED : 0), M_DATE, L"月日・曜日を表示");
    AppendMenuW(m, MF_STRING | (gShow[0] ? MF_CHECKED : 0) | (Visible(1) ? 0 : MF_GRAYED), M_SHOW0, L"精確な時計を表示");
    AppendMenuW(m, MF_STRING | (gShow[1] && gS.kind ? MF_CHECKED : 0) | (gS.kind && gShow[0] ? 0 : MF_GRAYED), M_SHOW1, L"2つめの時計を表示");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, L"2つめの時計");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (gBusy ? MF_GRAYED : 0), M_SYNC, L"今すぐ時刻を合わせる");
    if (gSynced) {
        long long age = (Mono() - gSyncMono) / CL_TICK / 60;
        swprintf(s, 160, L"%ls: %lld分前  PCとの差 %+.3f秒  往復 %lldms", gServer, age, gOff / (double)CL_TICK, gRtt / MS);
    } else swprintf(s, 160, gHaveErr ? L"%ls: 合わせられません" : L"%ls: 合わせています…", gServer);
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, s);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, M_EXIT, L"終了");
    GetCursorPos(&pt);
    SetForegroundWindow(gWnd);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, gWnd, NULL);
    DestroyMenu(m);
    if (!cmd) return;
    if (cmd == M_EXIT) { PostMessageW(gWnd, WM_CLOSE, 0, 0); return; }
    if (cmd == M_SYNC) { StartSync(); return; }
    if (cmd == M_DATE) gShowDate ^= 1;
    else if (cmd == M_SHOW0) gShow[0] ^= 1;
    else if (cmd == M_SHOW1) gShow[1] ^= 1;
    else if (cmd == M_NONE) { gS.kind = K_NONE; gShow[0] = 1; }
    else if (cmd == M_OFFSET) { gS.kind = K_OFFSET; gShow[1] = 1; }
    else if (cmd >= M_CITY) {
        gS.kind = K_ZONE; gShow[1] = 1;
        lstrcpynW(gS.zname, CITY[cmd - M_CITY].name, 40);
        SetZone(CITY[cmd - M_CITY].key);
    }
    if (gS.kind != K_OFFSET) gAdj = 0;
    ArmAlarms();
    Save();
    Relayout();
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
    case WM_NCLBUTTONDBLCLK:
        return 0;
    case WM_NCLBUTTONDOWN:
        if (gRing >= 0) { StopRing(); Redraw(2); return 0; }   /* any click silences a ringing alarm */
        break;
    case WM_NCRBUTTONUP:
    case WM_RBUTTONUP:
        Menu();
        return 0;
    case WM_NCRBUTTONDOWN:
    case WM_CONTEXTMENU:
        return 0;
    case WM_LBUTTONDOWN:
        if (gRing >= 0) { StopRing(); Redraw(2); return 0; }
        if ((gPress = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp))) < 0) return 0;
        SetCapture(h);
        if (gPress > B_CLOSE) Press(gPress);
        Redraw(2);
        return 0;
    case WM_LBUTTONUP:
        id = gPress;
        gPress = -1;
        ReleaseCapture();
        if (id >= 0 && id <= B_CLOSE && id == HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp))) {
            if (id == B_CLOSE) { PostMessageW(h, WM_CLOSE, 0, 0); return 0; }
            gTop = !gTop; Topmost(); Save();
        }
        if (id > B_CLOSE) Release(id);
        Redraw(2);
        return 0;
    case WM_CAPTURECHANGED:
        if (gPress > B_CLOSE) { Release(gPress); gPress = -1; Redraw(2); }
        return 0;
    case WM_MOUSEMOVE:
        if ((id = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp))) != gHover) {
            TRACKMOUSEEVENT te = { sizeof te, TME_LEAVE, h, 0 };
            TrackMouseEvent(&te);
            gHover = id;
            Redraw(2);
        }
        return 0;
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
        if (gHover >= 0) { gHover = -1; Redraw(2); }
        break;
    case WM_TIMER:
        if (wp == TM_TICK) Tick();
        else if (wp == TM_SYNC) { KillTimer(h, TM_SYNC); StartSync(); }
        else if (wp == TM_REPEAT) { if (gPress >= B_EDIT) EditStep(gPress); SetTimer(h, TM_REPEAT, 70, NULL); }
        else if (wp == TM_RINGEND) { StopRing(); Redraw(2); }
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
        Redraw(2);
        return 0;
    }
    case WM_TIMECHANGE:     /* fires when the OS clock is stepped (not when w32time slews it) */
        CheckJump(1);
        ArmAlarms();
        Redraw(2);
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
        if (wp == SIZE_RESTORED) Redraw(2);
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
    gS.kind = K_OFFSET; gS.ds = -23;
    SetZone(L"Eastern Standard Time");
    if (!wcscmp(what, L"adjust")) gAdj = 1;
    if (!wcscmp(what, L"alarm")) {
        gA[0] = (Alarm){ 1, 7 * 60 + 30, 0x7F };
        gA[1] = (Alarm){ 1, 12 * 60 + 35, 0x3E };
        gEdit[1] = 1; gS.kind = K_ZONE; gTop = 1;
    }
    if (!wcscmp(what, L"single")) { gS.kind = K_NONE; gShowDate = 0; gSynced = 0; gA[0] = (Alarm){ 1, 6 * 60 + 45, 2 | 8 | 32 }; }
    if (!wcscmp(what, L"world")) { gS.kind = K_ZONE; gSyncMono = Mono() - 5 * 3600 * CL_TICK; }
    Layout();
    gScale = 2;
    GdipCreateBitmapFromScan0((INT)(W_LOG * 2), (INT)ceilf(gH * 2), 0, PixelFormat32bppPARGB, NULL, &bm);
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
    gWnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, APPNAME, WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
                           0, 0, 100, 100, NULL, NULL, hi, NULL);
    if (!gWnd) return 1;
    DwmSetWindowAttribute(gWnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof corner);
    gScale = GetDpiForWindow(gWnd) / 96.0f;
    Layout();
    w = (int)ceilf(W_LOG * gScale); h = (int)ceilf(gH * gScale);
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
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    timeEndPeriod(1);
    GdiplusShutdown(tok);
    return 0;
}
