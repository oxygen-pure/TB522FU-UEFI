#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>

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
static void LogChar(char c) { if (gPos >= (int)sizeof(gBuf)-1) FlushLog(); gBuf[gPos++] = c; }
static void LogStr(const char *s) { while (*s) LogChar(*s++); }
static void LogHex(UINT32 v)
{
    static const char h[] = "0123456789abcdef";
    LogStr("0x");
    for (int i = 28; i >= 0; i -= 4) LogChar(h[(v >> i) & 0xF]);
}
static void LogDec(UINT32 v)
{
    char tmp[16]; int n = 0;
    if (!v) { LogChar('0'); return; }
    while (v && n < 16) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n--) LogChar(tmp[n]);
}
static void LogLine(const char *s) { LogStr(s); LogChar('\r'); LogChar('\n'); FlushLog(); }
static void LogHr(const char *name, HRESULT hr) { LogStr(name); LogStr(" hr="); LogHex((UINT32)hr); LogLine(""); }
static void LogWide(const char *name, LPCWSTR w)
{
    LogStr(name); LogStr("=");
    if (!w) { LogLine("<null>"); return; }
    for (; *w; w++) { wchar_t c = *w; LogChar((c >= 32 && c < 127) ? (char)c : '?'); }
    LogLine("");
}

static HRESULT Run(void)
{
    HRESULT hr = S_OK;
    IMMDeviceEnumerator *en = NULL;
    IMMDeviceCollection *col = NULL;
    IMMDevice *dev = NULL;
    IAudioClient *client = NULL;
    IAudioCaptureClient *cap = NULL;
    WAVEFORMATEX *pwfx = NULL;
    HANDLE evt = NULL;
    HANDLE raw = INVALID_HANDLE_VALUE;
    UINT32 count = 0;

    gLog = CreateFileW(L"C:\\Windows\\Temp\\miccap.log", GENERIC_WRITE, FILE_SHARE_READ,
                       NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    LogLine("miccap start");
    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    LogHr("CoInitializeEx", hr);
    if (FAILED(hr)) return hr;

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator), (void **)&en);
    LogHr("CoCreateInstance", hr);
    if (FAILED(hr)) goto done;
    hr = en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col);
    LogHr("EnumAudioEndpoints", hr);
    if (FAILED(hr)) goto done;
    hr = col->GetCount(&count);
    LogStr("capture_devices="); LogDec(count); LogLine("");
    if (count == 0) { hr = E_FAIL; goto done; }
    /* choose the Mojito endpoint if multiple (there is only one here) */
    {
        UINT32 pick = 0;
        for (UINT32 i = 0; i < count; i++) {
            IMMDevice *d = NULL;
            if (SUCCEEDED(col->Item(i, &d)) && d) {
                LPWSTR id = NULL;
                if (SUCCEEDED(d->GetId(&id)) && id) {
                    LogStr("dev["); LogDec(i); LogStr("] ");
                    LogWide("id", id);
                    CoTaskMemFree(id);
                }
                if (i == 0) { dev = d; pick = i; }
                else d->Release();
            }
        }
        LogStr("pick="); LogDec(pick); LogLine("");
    }
    if (!dev) { hr = E_FAIL; goto done; }
    hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void **)&client);
    LogHr("Activate", hr);
    if (FAILED(hr)) goto done;
    hr = client->GetMixFormat(&pwfx);
    LogHr("GetMixFormat", hr);
    if (FAILED(hr)) goto done;
    LogStr("wFormatTag="); LogHex(pwfx->wFormatTag);
    LogStr(" nChannels="); LogDec(pwfx->nChannels);
    LogStr(" nSamplesPerSec="); LogDec(pwfx->nSamplesPerSec);
    LogStr(" wBitsPerSample="); LogDec(pwfx->wBitsPerSample);
    LogStr(" nBlockAlign="); LogDec(pwfx->nBlockAlign);
    LogStr(" nAvgBytesPerSec="); LogDec(pwfx->nAvgBytesPerSec);
    LogLine("");
    if (pwfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE && pwfx->cbSize >= 22) {
        WAVEFORMATEXTENSIBLE *we = (WAVEFORMATEXTENSIBLE *)pwfx;
        LogStr("wValidBits="); LogDec(we->Samples.wValidBitsPerSample);
        LogStr(" channelMask="); LogHex(we->dwChannelMask); LogLine("");
    }

    evt = CreateEventW(NULL, FALSE, FALSE, NULL);
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                            10000000, 0, pwfx, NULL);
    LogHr("Initialize", hr);
    if (FAILED(hr)) goto done;
    hr = client->SetEventHandle(evt);
    LogHr("SetEventHandle", hr);
    if (FAILED(hr)) goto done;
    hr = client->GetService(__uuidof(IAudioCaptureClient), (void **)&cap);
    LogHr("GetServiceCapture", hr);
    if (FAILED(hr)) goto done;

    raw = CreateFileW(L"C:\\Windows\\Temp\\miccap.raw", GENERIC_WRITE, FILE_SHARE_READ,
                      NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    hr = client->Start();
    LogHr("Start", hr);
    if (FAILED(hr)) goto done;

    {
        ULONGLONG t0 = GetTickCount64();
        UINT64 totalFrames = 0, totalBytes = 0, silentPackets = 0, discPackets = 0;
        UINT64 nzSamples = 0, totalSamples = 0, sumAbs = 0;
        UINT32 peak = 0;
        UINT32 loops = 0, pkts = 0;
        while (GetTickCount64() - t0 < 3500) {
            DWORD wr = WaitForSingleObject(evt, 100);
            if (wr != WAIT_OBJECT_0 && wr != WAIT_TIMEOUT) break;
            for (;;) {
                UINT32 nframes = 0;
                hr = cap->GetNextPacketSize(&nframes);
                if (FAILED(hr) || nframes == 0) break;
                BYTE *data = NULL;
                UINT32 nf = 0; DWORD flags = 0;
                UINT64 devpos = 0, qpc = 0;
                hr = cap->GetBuffer(&data, &nf, &flags, &devpos, &qpc);
                if (FAILED(hr)) { LogHr("GetBuffer", hr); break; }
                UINT32 bytes = nf * pwfx->nBlockAlign;
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) silentPackets++;
                if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) discPackets++;
                if (pkts < 8) {
                    LogStr("pkt "); LogDec(pkts);
                    LogStr(" nf="); LogDec(nf);
                    LogStr(" flags="); LogHex(flags);
                    LogStr(" bytes="); LogDec(bytes);
                    LogStr(" devpos="); LogHex((UINT32)devpos);
                    LogLine("");
                }
                if (raw != INVALID_HANDLE_VALUE && bytes) {
                    DWORD bw = 0;
                    WriteFile(raw, data, bytes, &bw, NULL);
                }
                totalFrames += nf;
                totalBytes += bytes;
                if (pwfx->wBitsPerSample == 16) {
                    const SHORT *s = (const SHORT *)data;
                    UINT32 n = bytes / 2;
                    totalSamples += n;
                    for (UINT32 i = 0; i < n; i++) {
                        LONG v = s[i];
                        UINT32 a = (v < 0) ? (UINT32)(-v) : (UINT32)v;
                        if (v) nzSamples++;
                        sumAbs += a;
                        if (a > peak) peak = a;
                    }
                } else if (pwfx->wBitsPerSample == 32) {
                    const FLOAT *f = (const FLOAT *)data;
                    UINT32 n = bytes / 4;
                    totalSamples += n;
                    for (UINT32 i = 0; i < n; i++) {
                        FLOAT fv = f[i];
                        LONG v = (LONG)(fv * 32768.0f);
                        UINT32 a = (v < 0) ? (UINT32)(-v) : (UINT32)v;
                        if (fv != 0.0f) nzSamples++;
                        sumAbs += a;
                        if (a > peak) peak = a;
                    }
                }
                cap->ReleaseBuffer(nf);
                pkts++;
            }
            loops++;
        }
        LogStr("frames="); LogDec((UINT32)totalFrames);
        LogStr(" bytes="); LogDec((UINT32)totalBytes);
        LogStr(" pkts="); LogDec(pkts);
        LogStr(" loops="); LogDec(loops); LogLine("");
        LogStr("samples16or32="); LogDec((UINT32)totalSamples);
        LogStr(" nz="); LogDec((UINT32)nzSamples);
        LogStr(" avgAbs="); LogDec(totalSamples ? (UINT32)(sumAbs / totalSamples) : 0);
        LogStr(" peak="); LogDec(peak);
        LogStr(" silent="); LogDec((UINT32)silentPackets);
        LogStr(" disc="); LogDec((UINT32)discPackets); LogLine("");
    }
    client->Stop();
    LogLine("stopped");
done:
    if (raw != INVALID_HANDLE_VALUE) CloseHandle(raw);
    if (evt) CloseHandle(evt);
    if (cap) cap->Release();
    if (client) client->Release();
    if (pwfx) CoTaskMemFree(pwfx);
    if (dev) dev->Release();
    if (col) col->Release();
    if (en) en->Release();
    CoUninitialize();
    LogLine("miccap done");
    if (gLog != INVALID_HANDLE_VALUE) CloseHandle(gLog);
    return hr;
}

extern "C" void __cdecl mainCRTStartup(void)
{
    HRESULT hr = Run();
    ExitProcess(FAILED(hr) ? 1 : 0);
}
