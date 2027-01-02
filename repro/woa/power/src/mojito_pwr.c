// mojito_pwr: TB522FU (SM8750P) Windows power-mode CPU frequency driver via CPUCP's SCMI
// performance protocol (shmem 0x17B4E000, doorbell 0x17830000/+0x104; same SoC layout as
// nx789j-woa ui/power/nxclk/nxclk.c, MIT, Copyright (c) 2026 nx789j-woa contributors).
// Windows has no ACPI perf states on this platform (no _CPC / PEP), so this driver follows the
// Windows 11 Power mode overlay (Best power efficiency / Balanced / Best performance) and does
// DVFS through SCMI: every PeriodMs it reads per-CPU busy time, takes the busiest CPU of each
// cluster and picks the lowest SCMI level whose frequency covers busy * current * Headroom.
//   domain 0 = cpu0-5 (384 .. 3532.8 MHz, 16 levels), domain 1 = cpu6-7 (1017.6 .. 4473.6 MHz, 16 levels).
// Service key values (in, re-read every second, all optional):
//   Mode      0 = fixed (Level0 / Level1), 1 = auto (default), 2 = performance (always MaxLevel)
//   MinLevel0/1, MaxLevel0/1 (defaults 0 / 15), Level0/1 (mode 0), Headroom (percent, default 125),
//   DownHoldMs (default 200: a lower level must be wanted this long before stepping down),
//   Thermal: by default the driver does not throttle; Qualcomm's CPUCP/LMh firmware limits clocks itself (e.g.
//   both prime cores busy -> 4.09 GHz; 4.47 GHz only with one busy). Eco = 1 adds an eco cap: every 250 ms both
//   clusters drop one level while the TSENS hotspot is above ThermalC10 (900 = 90 C) and rise one while it is below
//   ThermalC10 - ThermalBandC10 (50), never below ThermalFloor (5). HotC10 (1150 = 115 C) is a last-resort
//   failsafe (cap level 4) that only matters if the firmware does not act.
// Out: Cur0/Cur1 (level), MHz0/MHz1, Util0/Util1 (percent), SocC10, Throttle, PeakThrottle, Sets, SetErrors,
//   Ticks, LastStatus.
#include <ntddk.h>

static const GUID kGuidPersonality = { 0x245d8541, 0x3943, 0x4422, { 0xb0, 0x25, 0x13, 0xa7, 0x84, 0xf6, 0x79, 0xb7 } };
static const GUID kGuidPowerSaving = { 0xe00958c0, 0xc213, 0x4ace, { 0xac, 0x77, 0xfe, 0xcc, 0xed, 0x2e, 0xee, 0xa5 } };
static const GUID kGuidAcDc        = { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48 } };
static const GUID kGuidEpp         = { 0x36687f9e, 0xe3a5, 0x4dbf, { 0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63 } };
static const GUID kGuidMinSavings  = { 0xa1841308, 0x3541, 0x4fab, { 0xbc, 0x81, 0xf7, 0x15, 0x56, 0xf2, 0x0b, 0x4a } };
static const GUID kGuidHighPerf    = { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c } };

static PVOID gCbReg[4];
static volatile LONG gAcDc = 0, gEnergySaver = 0, gEpp = 50, gPersonalityClass = 1, gOverlayClass = 1, gPowerCbCount = 0;
static volatile LONG gOverlayDirty = 0;

NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG Class, PVOID Buf, ULONG Len, PULONG Ret);

typedef struct {
    LARGE_INTEGER IdleTime, KernelTime, UserTime, DpcTime, InterruptTime;
    ULONG InterruptCount;
} PROC_PERF;

#define NCPU 8
static const ULONG kKHz[2][16] = {
    { 384000, 556800, 748800, 960000, 1152000, 1363200, 1555200, 1785600,
      1996800, 2227200, 2400000, 2745600, 2918400, 3072000, 3321600, 3532800 },
    { 1017600, 1209600, 1401600, 1689600, 1958400, 2246400, 2438400, 2649600,
      2841600, 3072000, 3283200, 3513600, 3840000, 4089600, 4281600, 4473600 },
};
static const ULONG kFirst[2] = { 0, 6 }, kCount[2] = { 6, 2 };

static volatile UCHAR *gShm, *gDb;
static volatile UCHAR *gTm[4];
static const ULONG kTmBase[4] = { 0x0C228000, 0x0C229000, 0x0C22A000, 0x0C22B000 };
static const ULONG kTmCount[4] = { 15, 7, 16, 9 };
static KEVENT gStop;
static PVOID gThread;
static UNICODE_STRING gKey;
static WCHAR gKeyBuf[256];

#define R32(off)    (*(volatile ULONG *)(gShm + (off)))

static ULONG gRsp[32], gRspWords;
static LONG Scmi(ULONG msg, const ULONG *in, ULONG n, ULONG *out1)
{
    static ULONG token = 0x300;
    ULONG i, t, hdr = msg | (0x13 << 10) | ((token++ & 0x3FF) << 18);
    for (t = 0; t < 100000 && !(R32(4) & 1); t++) KeStallExecutionProcessor(1);
    if (!(R32(4) & 1)) return -1000;
    R32(4) = 0;
    R32(0x10) = 0;
    R32(0x14) = 4 + 4 * n;
    R32(0x18) = hdr;
    for (i = 0; i < n; i++) R32(0x1C + 4 * i) = in[i];
    KeMemoryBarrier();
    *(volatile ULONG *)(gDb + 0x104) = 0;
    for (t = 0; t < 500000 && !(R32(4) & 1); t++) KeStallExecutionProcessor(1);
    if (!(R32(4) & 1) || R32(0x18) != hdr) return -1001;
    gRspWords = (R32(0x14) - 4) / 4;
    if (gRspWords > 32) gRspWords = 32;
    for (i = 0; i < gRspWords; i++) gRsp[i] = R32(0x1C + 4 * i);
    if (out1) *out1 = gRspWords > 1 ? gRsp[1] : 0;
    return (LONG)(gRspWords ? gRsp[0] : -1003);
}

static void RegSet(HANDLE h, PCWSTR n, ULONG v)
{
    UNICODE_STRING s;
    RtlInitUnicodeString(&s, n);
    ZwSetValueKey(h, &s, 0, REG_DWORD, &v, sizeof(v));
}

static ULONG RegGetD(HANDLE h, PCWSTR n, ULONG def)
{
    UNICODE_STRING s;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION k = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len;
    RtlInitUnicodeString(&s, n);
    if (!NT_SUCCESS(ZwQueryValueKey(h, &s, KeyValuePartialInformation, k, sizeof(buf), &len)) || k->Type != REG_DWORD)
        return def;
    return *(ULONG *)k->Data;
}

static HANDLE OpenKey(PUNICODE_STRING name, ACCESS_MASK acc)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE h;
    InitializeObjectAttributes(&oa, name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NT_SUCCESS(ZwOpenKey(&h, acc, &oa)) ? h : NULL;
}

static void CatW(WCHAR *d, ULONG cap, PCWSTR s)
{
    ULONG n = 0;
    while (n < cap && d[n]) n++;
    while (n + 1 < cap && *s) d[n++] = *s++;
    if (n < cap) d[n] = 0;
}

static HANDLE CreateKeyPath(PCWSTR path, ACCESS_MASK acc)
{
    UNICODE_STRING s;
    OBJECT_ATTRIBUTES oa;
    HANDLE h = NULL;
    ULONG disp;
    RtlInitUnicodeString(&s, path);
    InitializeObjectAttributes(&oa, &s, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateKey(&h, acc, &oa, 0, NULL, REG_OPTION_NON_VOLATILE, &disp))) return NULL;
    return h;
}

static void EnsureRegDword(HANDLE h, PCWSTR name, ULONG val)
{
    UNICODE_STRING s;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION k = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len;
    RtlInitUnicodeString(&s, name);
    if (NT_SUCCESS(ZwQueryValueKey(h, &s, KeyValuePartialInformation, k, sizeof(buf), &len))) return;
    ZwSetValueKey(h, &s, 0, REG_DWORD, &val, sizeof(val));
}

// Windows Settings only shows the Power mode row when PowerGetOverlaySchemes returns >= 2 overlays.
// UMPO validates each overlay by reading a processor setting value stored under that overlay scheme;
// a fresh install on this platform has empty overlay keys because Windows exposed no ACPI _CPC/PEP
// processor settings. Give the three standard overlays an EPP setting so Windows recognizes them all.
static void EnsureOverlaySchemes(void)
{
    static const WCHAR *const kOverlay[3] = {
        L"961cc777-2547-4f9d-8174-7d86181b8a7a",   // Best power efficiency
        L"3af9b8d9-7c97-431d-ad78-34a8bfea439f",   // High performance
        L"ded574b5-45a0-4f42-8737-46345c09c238",   // Best performance
    };
    static const ULONG kEpp[3][2] = { { 100, 100 }, { 0, 0 }, { 0, 0 } };
    static const WCHAR kBase[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control\\Power\\User\\PowerSchemes\\";
    WCHAR path[256];
    for (ULONG i = 0; i < 3; i++) {
        path[0] = 0;
        CatW(path, ARRAYSIZE(path), kBase);
        CatW(path, ARRAYSIZE(path), kOverlay[i]);
        CatW(path, ARRAYSIZE(path), L"\\54533251-82be-4824-96c1-47b60b740d00");
        HANDLE sub = CreateKeyPath(path, KEY_CREATE_SUB_KEY | KEY_QUERY_VALUE | KEY_SET_VALUE);
        if (!sub) continue;
        CatW(path, ARRAYSIZE(path), L"\\36687f9e-e3a5-4dbf-b1dc-15eb381c6863");
        HANDLE set = CreateKeyPath(path, KEY_QUERY_VALUE | KEY_SET_VALUE);
        if (set) {
            EnsureRegDword(set, L"ACSettingIndex", kEpp[i][0]);
            EnsureRegDword(set, L"DCSettingIndex", kEpp[i][1]);
            ZwClose(set);
        }
        ZwClose(sub);
    }
}

// SoC max temperature in 0.1 C straight from TSENS (same sensors as nxtemp), or -1000 if none valid
static LONG SocC10(void)
{
    LONG max = -1000;
    ULONG z, i;
    for (z = 0; z < 4; z++) {
        if (!gTm[z]) continue;
        for (i = 0; i < kTmCount[z]; i++) {
            ULONG v = *(volatile ULONG *)(gTm[z] + 0xA0 + 4 * i);
            LONG c = (LONG)(v & 0xFFF);
            if (!(v & (1u << 21))) continue;
            if (c & 0x800) c -= 0x1000;
            if (c > max) max = c;
        }
    }
    return max;
}

/* PowerSettingCb may run at DISPATCH_LEVEL; compare GUID fields directly
   instead of calling a memory helper from the callback. */
static LONG EqGuid(const GUID *a, const GUID *b)
{
    if (!a || !b) return 0;
    return a->Data1 == b->Data1 && a->Data2 == b->Data2 && a->Data3 == b->Data3 &&
           a->Data4[0] == b->Data4[0] && a->Data4[1] == b->Data4[1] &&
           a->Data4[2] == b->Data4[2] && a->Data4[3] == b->Data4[3] &&
           a->Data4[4] == b->Data4[4] && a->Data4[5] == b->Data4[5] &&
           a->Data4[6] == b->Data4[6] && a->Data4[7] == b->Data4[7];
}

static BOOLEAN StartsWithI(PCWSTR s, PCWSTR prefix)
{
    while (*prefix) {
        WCHAR a = *s++, b = *prefix++;
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return FALSE;
    }
    return TRUE;
}

static LONG ReadOverlayClass(void)
{
    UNICODE_STRING keyName, valName;
    HANDLE h;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 128];
    PKEY_VALUE_PARTIAL_INFORMATION k = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG len;
    LONG cls = 1;
    RtlInitUnicodeString(&keyName, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control\\Power\\User\\PowerSchemes");
    h = OpenKey(&keyName, KEY_QUERY_VALUE);
    if (!h) return 1;
    RtlInitUnicodeString(&valName, gAcDc == 0 ? L"ActiveOverlayAcPowerScheme" : L"ActiveOverlayDcPowerScheme");
    if (NT_SUCCESS(ZwQueryValueKey(h, &valName, KeyValuePartialInformation, k, sizeof(buf) - sizeof(WCHAR), &len)) &&
        k->Type == REG_SZ && k->DataLength >= 72) {
        PWSTR s = (PWSTR)k->Data;
        s[k->DataLength / sizeof(WCHAR)] = 0;
        if (*s == L'{') ++s;
        if (StartsWithI(s, L"961cc777-2547-4f9d-8174-7d86181b8a7a")) cls = 0;
        else if (StartsWithI(s, L"ded574b5-45a0-4f42-8737-46345c09c238") ||
                 StartsWithI(s, L"3af9b8d9-7c97-431d-ad78-34a8bfea439f") ||
                 StartsWithI(s, L"e9a42b02-d5df-448d-aa00-03f14749eb61")) cls = 2;
    }
    ZwClose(h);
    return cls;
}

static ULONG EffectivePowerMode(void)
{
    if (gEnergySaver || gOverlayClass == 0 || gPersonalityClass == 0) return 0;
    if (gOverlayClass == 2 || gPersonalityClass == 2) return 2;
    return 1;
}

static NTSTATUS PowerSettingCb(LPCGUID SettingGuid, PVOID Value, ULONG ValueLength, PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    if (!Value) return STATUS_SUCCESS;
    InterlockedIncrement(&gPowerCbCount);
    if (EqGuid(SettingGuid, &kGuidAcDc) && ValueLength >= sizeof(ULONG))
        gAcDc = (LONG)(*(ULONG *)Value);
    else if (EqGuid(SettingGuid, &kGuidPowerSaving) && ValueLength >= sizeof(ULONG))
        gEnergySaver = (LONG)(*(ULONG *)Value != 0);
    else if (EqGuid(SettingGuid, &kGuidEpp) && ValueLength >= sizeof(ULONG))
        gEpp = (LONG)(*(ULONG *)Value);
    else if (EqGuid(SettingGuid, &kGuidPersonality) && ValueLength >= sizeof(GUID)) {
        const GUID *g = (const GUID *)Value;
        gPersonalityClass = EqGuid(g, &kGuidMinSavings) ? 0 : EqGuid(g, &kGuidHighPerf) ? 2 : 1;
    }
    /* PoRegisterPowerSettingCallback may invoke this callback at
       DISPATCH_LEVEL; registry APIs and RtlCompareMemory-heavy key reads
       must stay in the PASSIVE worker thread. Mark dirty and let Worker
       refresh gOverlayClass and the derived config on its next tick. */
    InterlockedExchange(&gOverlayDirty, 1);
    return STATUS_SUCCESS;
}

typedef struct {
    ULONG mode, eco, minL[2], maxL[2], fixL[2], headroom, downHoldMs, target, band, floorL, hot, period, follow;
} CFG;

static void LoadCfg(HANDLE h, CFG *c)
{
    c->follow = RegGetD(h, L"FollowPowerMode", 1);
    c->mode = RegGetD(h, L"Mode", 1);
    c->minL[0] = RegGetD(h, L"MinLevel0", 0);
    c->minL[1] = RegGetD(h, L"MinLevel1", 0);
    c->maxL[0] = RegGetD(h, L"MaxLevel0", 15);
    c->maxL[1] = RegGetD(h, L"MaxLevel1", 15);
    c->fixL[0] = RegGetD(h, L"Level0", 11);
    c->fixL[1] = RegGetD(h, L"Level1", 9);
    c->headroom = RegGetD(h, L"Headroom", 125);
    c->downHoldMs = RegGetD(h, L"DownHoldMs", 200);
    c->eco = RegGetD(h, L"Eco", 0);
    c->target = RegGetD(h, L"ThermalC10", 900);
    c->band = RegGetD(h, L"ThermalBandC10", 50);
    c->floorL = RegGetD(h, L"ThermalFloor", 5);
    c->hot = RegGetD(h, L"HotC10", 1150);
    c->period = RegGetD(h, L"PeriodMs", 40);
    if (c->follow) {
        ULONG pm = EffectivePowerMode();
        if (pm == 0) {
            c->mode = 1; c->minL[0] = 0; c->minL[1] = 0; c->maxL[0] = 10; c->maxL[1] = 9; c->headroom = 115; c->eco = 1;
        } else if (pm == 2) {
            c->mode = 1; c->minL[0] = 8; c->minL[1] = 6; c->maxL[0] = 15; c->maxL[1] = 15; c->headroom = 160; c->eco = 0;
        } else {
            c->mode = 1; c->minL[0] = 0; c->minL[1] = 0; c->maxL[0] = 15; c->maxL[1] = 15; c->headroom = 125; c->eco = 0;
        }
    }
    for (ULONG d = 0; d < 2; d++) {
        if (c->maxL[d] > 15) c->maxL[d] = 15;
        if (c->minL[d] > c->maxL[d]) c->minL[d] = c->maxL[d];
        if (c->fixL[d] > 15) c->fixL[d] = 15;
    }
    if (c->period < 10) c->period = 10;
    if (c->period > 1000) c->period = 1000;
    if (c->headroom < 100) c->headroom = 100;
}

static void InitScmiDiag(HANDLE h)
{
    ULONG in;
    LONG s;
    s = Scmi(0x0, NULL, 0, NULL);
    RegSet(h, L"ScmiVerStatus", (ULONG)s);
    if (s == 0) RegSet(h, L"ScmiVersion", gRspWords > 1 ? gRsp[1] : 0);
    s = Scmi(0x1, NULL, 0, NULL);
    RegSet(h, L"ScmiDomStatus", (ULONG)s);
    if (s == 0) RegSet(h, L"ScmiDomains", gRspWords > 1 ? (gRsp[1] & 0xFFFF) : 0);
    for (ULONG d = 0; d < 2; d++) {
        in = d;
        s = Scmi(0x3, &in, 1, NULL);
        RegSet(h, d ? L"Dom1Status" : L"Dom0Status", (ULONG)s);
        if (s == 0 && gRspWords > 4) {
            RegSet(h, d ? L"Dom1Attr" : L"Dom0Attr", gRsp[1]);
            RegSet(h, d ? L"Dom1SustKHz" : L"Dom0SustKHz", gRsp[3]);
            RegSet(h, d ? L"Dom1SustLvl" : L"Dom0SustLvl", gRsp[4]);
        }
        s = Scmi(0x8, &in, 1, NULL);
        RegSet(h, d ? L"Dom1LevelStatus" : L"Dom0LevelStatus", (ULONG)s);
        if (s == 0 && gRspWords > 1) RegSet(h, d ? L"Dom1InitLevel" : L"Dom0InitLevel", gRsp[1]);
    }
}

static void Worker(PVOID ctx)
{
    static PROC_PERF prev[NCPU], cur[NCPU];
    CFG c;
    ULONG lvl[2] = { 16, 16 }, want, d, i, ret, ticks = 0, sets = 0, errs = 0, util[2] = { 0, 0 };
    ULONG downMs[2] = { 0, 0 };
    LONG last = 0, soc = -1000;
    ULONG thr = 0, peakThr = 0;
    BOOLEAN havePrev = FALSE;
    HANDLE h;
    UNREFERENCED_PARAMETER(ctx);
    KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);   // keep governing under full user load

    h = OpenKey(&gKey, KEY_ALL_ACCESS);
    if (!h) PsTerminateSystemThread(STATUS_UNSUCCESSFUL);
    InitScmiDiag(h);
    LoadCfg(h, &c);

    for (;;) {
        LARGE_INTEGER wait;
        ULONG cap[2];

        if (InterlockedExchange(&gOverlayDirty, 0) != 0) {
            gOverlayClass = ReadOverlayClass();
            LoadCfg(h, &c);
        }
        if (NT_SUCCESS(ZwQuerySystemInformation(8 /* SystemProcessorPerformanceInformation */, cur, sizeof(cur), &ret))) {
            if (havePrev) {
                for (d = 0; d < 2; d++) {
                    ULONG best = 0;
                    for (i = kFirst[d]; i < kFirst[d] + kCount[d] && i < ret / sizeof(PROC_PERF); i++) {
                        LONGLONG tot = (cur[i].KernelTime.QuadPart - prev[i].KernelTime.QuadPart) +
                                       (cur[i].UserTime.QuadPart - prev[i].UserTime.QuadPart);   // kernel includes idle
                        LONGLONG idle = cur[i].IdleTime.QuadPart - prev[i].IdleTime.QuadPart;
                        ULONG u = 0;
                        if (tot > 0) u = (ULONG)(((tot - idle) * 100) / tot);
                        if (u > 100) u = 100;
                        if (u > best) best = u;
                    }
                    util[d] = best;
                }
            }
            RtlCopyMemory(prev, cur, sizeof(cur));
            havePrev = TRUE;
        }

        // thermal: every 250 ms step the cap down one level while above target, up one while below target - band
        if (ticks % (250 / c.period ? 250 / c.period : 1) == 0) {
            soc = SocC10();
            if (!c.eco) thr = 0;   // default: leave throttling to Qualcomm's firmware (CPUCP / LMh)
            else if (soc < 0) thr = 0;   // no TSENS reading: keep max-level caps only, do not force floor
            else if (soc > (LONG)c.target) { if (thr < 15) thr++; }
            else if (soc < (LONG)(c.target - c.band)) { if (thr > 0) thr--; }
            if (thr > peakThr) peakThr = thr;
        }
        for (d = 0; d < 2; d++) {
            ULONG fl = c.floorL < c.maxL[d] ? c.floorL : c.maxL[d];
            cap[d] = c.maxL[d] > thr ? c.maxL[d] - thr : 0;
            if (cap[d] < fl) cap[d] = fl;
            if (soc >= (LONG)c.hot && cap[d] > 4) cap[d] = 4;   // last-resort failsafe, only if firmware fails
        }

        for (d = 0; d < 2; d++) {
            ULONG curL = lvl[d] < 16 ? lvl[d] : 8;
            if (c.mode == 0) want = c.fixL[d];
            else if (c.mode == 2) want = cap[d];
            else {
                // needed kHz = util * current kHz * headroom
                ULONGLONG need = (ULONGLONG)kKHz[d][curL] * util[d] * c.headroom / 10000;
                for (want = 0; want < 15 && kKHz[d][want] < need; want++) ;
                if (util[d] >= 95) want = 15;   // saturated: go straight to the top (capped below)
            }
            if (want < c.minL[d]) want = c.minL[d];
            if (want > cap[d]) want = cap[d];
            if (lvl[d] < 16 && want < lvl[d] && c.mode == 1) {
                // step down only after DownHoldMs, and one level-group at a time
                downMs[d] += c.period;
                if (downMs[d] < c.downHoldMs) continue;
                if (lvl[d] - want > 4) want = lvl[d] - 4;
            }
            downMs[d] = 0;
            if (want != lvl[d]) {
                ULONG set[2] = { d, want };
                last = Scmi(0x7, set, 2, NULL);
                if (last == 0) { lvl[d] = want; sets++; }
                else errs++;
            }
        }

        if (++ticks % 25 == 0) {
            gOverlayClass = ReadOverlayClass();
            LoadCfg(h, &c);
            for (d = 0; d < 2; d++) {
                ULONG l = lvl[d] < 16 ? lvl[d] : 0;
                RegSet(h, d ? L"Cur1" : L"Cur0", lvl[d]);
                RegSet(h, d ? L"MHz1" : L"MHz0", kKHz[d][l] / 1000);
                RegSet(h, d ? L"Util1" : L"Util0", util[d]);
            }
            RegSet(h, L"PowerMode", EffectivePowerMode());
            RegSet(h, L"AcDc", (ULONG)gAcDc);
            RegSet(h, L"EnergySaver", (ULONG)gEnergySaver);
            RegSet(h, L"Epp", (ULONG)gEpp);
            RegSet(h, L"OverlayClass", (ULONG)gOverlayClass);
            RegSet(h, L"PersonalityClass", (ULONG)gPersonalityClass);
            RegSet(h, L"PowerCbCount", (ULONG)gPowerCbCount);
            RegSet(h, L"EffEco", c.eco);
            RegSet(h, L"Throttle", thr);
            RegSet(h, L"PeakThrottle", peakThr);
            RegSet(h, L"SocC10", (ULONG)soc);
            RegSet(h, L"Sets", sets);
            RegSet(h, L"SetErrors", errs);
            RegSet(h, L"LastStatus", (ULONG)last);
            RegSet(h, L"Ticks", ticks);
        }
        wait.QuadPart = -10000LL * c.period;
        if (KeWaitForSingleObject(&gStop, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS) break;
    }
    ZwClose(h);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void Unload(PDRIVER_OBJECT d)
{
    UNREFERENCED_PARAMETER(d);
    for (ULONG i = 0; i < 4; i++) {
        if (gCbReg[i]) { PoUnregisterPowerSettingCallback(gCbReg[i]); gCbReg[i] = NULL; }
    }
    KeSetEvent(&gStop, 0, FALSE);
    if (gThread) {
        KeWaitForSingleObject(gThread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(gThread);
    }
    if (gShm && gDb) {   // leave sane boot-like clocks behind
        ULONG s0[2] = { 0, 11 }, s1[2] = { 1, 9 };
        Scmi(0x7, s0, 2, NULL);
        Scmi(0x7, s1, 2, NULL);
    }
    if (gShm) MmUnmapIoSpace((PVOID)gShm, 0x1000);
    if (gDb) MmUnmapIoSpace((PVOID)gDb, 0x1000);
    for (ULONG z = 0; z < 4; z++) if (gTm[z]) MmUnmapIoSpace((PVOID)gTm[z], 0x1000);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING reg)
{
    PHYSICAL_ADDRESS pa;
    HANDLE t;
    NTSTATUS st;

    d->DriverUnload = Unload;
    EnsureOverlaySchemes();
    gKey.Buffer = gKeyBuf;
    gKey.MaximumLength = sizeof(gKeyBuf);
    RtlCopyUnicodeString(&gKey, reg);
    pa.QuadPart = 0x17B4E000;
    gShm = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = 0x17830000;
    gDb = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!gShm || !gDb) {
        if (gShm) { MmUnmapIoSpace((PVOID)gShm, 0x1000); gShm = NULL; }
        if (gDb) { MmUnmapIoSpace((PVOID)gDb, 0x1000); gDb = NULL; }
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (ULONG z = 0; z < 4; z++) { pa.QuadPart = kTmBase[z]; gTm[z] = MmMapIoSpaceEx(pa, 0x1000, PAGE_READONLY | PAGE_NOCACHE); }
    KeInitializeEvent(&gStop, NotificationEvent, FALSE);
    gOverlayClass = ReadOverlayClass();
    (void)PoRegisterPowerSettingCallback(NULL, &kGuidPersonality, PowerSettingCb, NULL, &gCbReg[0]);
    (void)PoRegisterPowerSettingCallback(NULL, &kGuidPowerSaving, PowerSettingCb, NULL, &gCbReg[1]);
    (void)PoRegisterPowerSettingCallback(NULL, &kGuidAcDc,        PowerSettingCb, NULL, &gCbReg[2]);
    (void)PoRegisterPowerSettingCallback(NULL, &kGuidEpp,         PowerSettingCb, NULL, &gCbReg[3]);
    st = PsCreateSystemThread(&t, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, NULL);
    if (NT_SUCCESS(st)) {
        ObReferenceObjectByHandle(t, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, &gThread, NULL);
        ZwClose(t);
        return STATUS_SUCCESS;
    }
    /* Failure cleanup: unregister power callbacks and release all MMIO so
       a failed load leaves no callbacks referencing an unloaded driver. */
    for (ULONG i = 0; i < 4; i++) {
        if (gCbReg[i]) { PoUnregisterPowerSettingCallback(gCbReg[i]); gCbReg[i] = NULL; }
    }
    if (gShm) { MmUnmapIoSpace((PVOID)gShm, 0x1000); gShm = NULL; }
    if (gDb) { MmUnmapIoSpace((PVOID)gDb, 0x1000); gDb = NULL; }
    for (ULONG z = 0; z < 4; z++) {
        if (gTm[z]) { MmUnmapIoSpace((PVOID)gTm[z], 0x1000); gTm[z] = NULL; }
    }
    return st;
}

void *volatile MojitoRelocAnchor = (void *)DriverEntry;
