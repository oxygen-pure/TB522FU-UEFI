#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

static HANDLE gLog = INVALID_HANDLE_VALUE;
static char gBuf[4096];
static int gPos = 0;

static void FlushLog(void)
{
    if (gLog != INVALID_HANDLE_VALUE && gPos > 0) {
        DWORD wr = 0;
        WriteFile(gLog, gBuf, (DWORD)gPos, &wr, NULL);
        gPos = 0;
    }
}
static void LogChar(char c)
{
    if (gPos >= (int)sizeof(gBuf) - 1) FlushLog();
    gBuf[gPos++] = c;
}
static void LogStr(const char *s)
{
    while (*s) LogChar(*s++);
}
static void LogHex(UINT32 v)
{
    static const char h[] = "0123456789abcdef";
    LogStr("0x");
    for (int i = 28; i >= 0; i -= 4) LogChar(h[(v >> i) & 0xF]);
}
static void LogDec(UINT32 v)
{
    char tmp[16];
    int n = 0;
    if (!v) { LogChar('0'); return; }
    while (v && n < 16) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n--) LogChar(tmp[n]);
}
static void LogLine(const char *s)
{
    LogStr(s);
    LogChar('\r'); LogChar('\n');
    FlushLog();
}
static void LogHr(const char *name, HRESULT hr)
{
    LogStr(name); LogStr(" hr="); LogHex((UINT32)hr); LogLine("");
}
static void LogWideAscii(const char *name, LPCWSTR w, UINT32 len)
{
    LogStr(name); LogStr("=");
    if (!w) { LogLine("<null>"); return; }
    for (UINT32 i = 0; i < len && w[i]; i++) {
        wchar_t c = w[i];
        if (c >= 32 && c < 127) LogChar((char)c);
        else if (c == '\r' || c == '\n') LogChar(' ');
        else LogChar('?');
    }
    LogChar('\r'); LogChar('\n'); FlushLog();
}

static bool WideContains(LPCWSTR hay, LPCWSTR needle)
{
    if (!hay || !needle) return false;
    for (; *hay; hay++) {
        LPCWSTR a = hay, b = needle;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b) return true;
    }
    return false;
}

static int Run(void)
{
    CreateDirectoryW(L"C:\\Windows\\Temp\\cam", NULL);
    gLog = CreateFileW(L"C:\\Windows\\Temp\\cam\\mftest_front.log", GENERIC_WRITE, FILE_SHARE_READ,
                       NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    LogLine("mftest start");
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    LogHr("CoInitializeEx", hr);
    hr = MFStartup(MF_VERSION);
    LogHr("MFStartup", hr);
    if (FAILED(hr)) return 1;

    IMFAttributes *attr = NULL;
    hr = MFCreateAttributes(&attr, 1);
    LogHr("MFCreateAttributes", hr);
    if (FAILED(hr)) return 2;
    attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);

    IMFActivate **devs = NULL;
    UINT32 count = 0;
    hr = MFEnumDeviceSources(attr, &devs, &count);
    LogHr("MFEnumDeviceSources", hr);
    LogStr("count="); LogDec(count); LogLine("");
    if (FAILED(hr) || count == 0) return 3;

    IMFActivate *chosen = NULL;
    for (UINT32 i = 0; i < count; i++) {
        WCHAR *name = NULL, *link = NULL;
        UINT32 nl = 0, ll = 0;
        if (SUCCEEDED(devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &nl))) {
            LogWideAscii("dev.name", name, nl);
            if (WideContains(name, L"Front") && WideContains(name, L"Mojito")) chosen = devs[i];
            CoTaskMemFree(name);
        }
        if (SUCCEEDED(devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &ll))) {
            LogWideAscii("dev.link", link, ll);
            CoTaskMemFree(link);
        }
    }
    if (!chosen) { LogLine("no chosen device"); return 4; }

    IMFMediaSource *src = NULL;
    hr = chosen->ActivateObject(IID_PPV_ARGS(&src));
    LogHr("ActivateObject", hr);
    if (FAILED(hr) || !src) return 5;

    IMFSourceReader *reader = NULL;
    hr = MFCreateSourceReaderFromMediaSource(src, NULL, &reader);
    LogHr("MFCreateSourceReader", hr);
    if (FAILED(hr) || !reader) return 6;

    IMFMediaType *mt = NULL;
    hr = MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, mt);
    LogHr("SetCurrentMediaType", hr);
    mt->Release();

    IMFMediaType *cur = NULL;
    hr = reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur);
    LogHr("GetCurrentMediaType", hr);
    if (SUCCEEDED(hr) && cur) {
        UINT32 w = 0, h = 0;
        MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h);
        LogStr("fmt="); LogDec(w); LogStr("x"); LogDec(h); LogLine("");
        cur->Release();
    }

    int got = 0;
    ULONGLONG t0 = GetTickCount64();
    for (int frames = 0; frames < 26; frames++) {
        DWORD streamIndex = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample *sample = NULL;
        hr = reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIndex, &flags, &ts, &sample);
        if (frames < 8 || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
            LogStr("ReadSample "); LogDec((UINT32)frames);
            LogStr(" hr="); LogHex((UINT32)hr);
            LogStr(" flags="); LogHex(flags);
            LogStr(" ts="); LogDec((UINT32)ts);
            LogStr(" sample="); LogHex((UINT32)(ULONG_PTR)sample);
            LogLine("");
        }
        if (FAILED(hr)) break;
        if (sample) {
            got++;
            IMFMediaBuffer *buf = NULL;
            HRESULT hr2 = sample->ConvertToContiguousBuffer(&buf);
            LogHr("ConvertToContiguousBuffer", hr2);
            if (SUCCEEDED(hr2) && buf) {
                BYTE *data = NULL; DWORD maxLen = 0, len = 0;
                hr2 = buf->Lock(&data, &maxLen, &len);
                LogHr("Lock", hr2);
                if (SUCCEEDED(hr2) && data) {
                    LogStr("buf len="); LogDec(len); LogStr(" max="); LogDec(maxLen); LogLine("");
                    if (got == 1 || got == 8 || got == 20) {
                        UINT32 mn = 255, mx = 0;
                        UINT64 sum = 0;
                        for (int i = 0; i < 1600 * 1200; i++) {
                            UINT32 v = data[i];
                            if (v < mn) mn = v;
                            if (v > mx) mx = v;
                            sum += v;
                        }
                        LogStr("frame"); LogDec((UINT32)got);
                        LogStr("stats min="); LogDec(mn);
                        LogStr(" max="); LogDec(mx);
                        LogStr(" mean="); LogDec((UINT32)(sum / (1600ULL * 1200ULL)));
                        LogLine("");
                    }
                    if (got == 1 || got == 8 || got == 20) {
                        LogStr("frame bytes=");
                        for (int i = 0; i < 16; i++) { LogHex(data[i]); LogChar(' '); }
                        LogLine("");
                        const WCHAR *fn = (got == 1) ? L"C:\\Windows\\Temp\\cam\\front_frame.yuy2"
                                                    : (got == 8) ? L"C:\\Windows\\Temp\\cam\\front_frame8.yuy2"
                                                                 : L"C:\\Windows\\Temp\\cam\\front_frame20.yuy2";
                        HANDLE f = CreateFileW(fn, GENERIC_WRITE,
                                               FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                        if (f != INVALID_HANDLE_VALUE) {
                            DWORD wr = 0;
                            WriteFile(f, data, len, &wr, NULL);
                            CloseHandle(f);
                            LogStr("wrote frame "); LogDec(wr); LogLine("");
                        }
                    }
                    buf->Unlock();
                }
                buf->Release();
            }
            sample->Release();
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { LogLine("EOS"); break; }
    }

    LogStr("got="); LogDec((UINT32)got);
    LogStr(" elapsed_ms="); LogDec((UINT32)(GetTickCount64() - t0));
    LogLine("");
    reader->Flush((DWORD)MF_SOURCE_READER_ALL_STREAMS);
    reader->Release();
    src->Shutdown();
    src->Release();
    for (UINT32 i = 0; i < count; i++) devs[i]->Release();
    CoTaskMemFree(devs);
    attr->Release();
    MFShutdown();
    CoUninitialize();
    LogLine("mftest done");
    FlushLog();
    if (gLog != INVALID_HANDLE_VALUE) CloseHandle(gLog);
    return 0;
}

static DWORD WINAPI Watchdog(LPVOID)
{
    Sleep(15000);
    ExitProcess(99);
    return 0;
}

extern "C" void __cdecl mainCRTStartup(void)
{
    CreateThread(NULL, 0, Watchdog, NULL, 0, NULL);
    int rc = Run();
    ExitProcess((UINT)rc);
}
