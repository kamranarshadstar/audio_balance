// wasapi_probe: integration test of the "no extra software" routing on a real Windows audio stack.
//
// It starts a child process that plays a tone, then checks:
//   1. per-app (process loopback) capture receives the tone,
//   2. after SessionMuter mutes the app, the speakers (endpoint loopback) go silent ...
//   3. ... while per-app and "all except VocalRider" capture STILL receive the tone,
//   4. restoreAll() and crash recovery bring the app's sound back.
// Exit code 0 = all checks passed. Needs a playback device (CI installs a virtual one).
#include "../src/win/SessionMuter.h"
#include "../src/win/Streams.h"
#include "../include/vgr/vgr_api.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace vgr::win;

namespace {

int playTone(double seconds)
{
    CoInit com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, en.putVoid()))) return 2;
    RenderStream r;
    std::wstring err;
    if (FAILED(openRender(en.get(), L"", 50.0, r, err))) { std::fwprintf(stderr, L"child: %ls\n", err.c_str()); return 3; }
    std::vector<float> buf(static_cast<size_t>(r.bufferFrames) * 2);
    double phase = 0;
    const double inc = 2 * 3.14159265358979 * 1000.0 / r.format.rate;
    r.client->Start();
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(seconds * 1000);
    while (GetTickCount64() < end) {
        WaitForSingleObject(r.event, 100);
        UINT32 pad = 0;
        r.client->GetCurrentPadding(&pad);
        const UINT32 n = r.bufferFrames - pad;
        if (!n) continue;
        BYTE* data = nullptr;
        if (FAILED(r.render->GetBuffer(n, &data))) break;
        for (UINT32 i = 0; i < n; ++i) {
            const float s = 0.25f * static_cast<float>(std::sin(phase));
            phase += inc;
            buf[2 * i] = s;
            buf[2 * i + 1] = s;
        }
        fromStereo(buf.data(), n, r.format, data);
        r.render->ReleaseBuffer(n, 0);
    }
    return 0;
}

// RMS (dBFS) of `ms` milliseconds captured from the given source.
double captureDb(IMMDeviceEnumerator* en, int sourceType, DWORD pid, int ms)
{
    CaptureStream c;
    std::wstring err;
    if (FAILED(openCapture(en, sourceType, L"", pid, c, err))) {
        std::fwprintf(stderr, L"  capture open failed: %ls\n", err.c_str());
        return -999;
    }
    std::vector<float> st(static_cast<size_t>(c.bufferFrames) * 2 + 4096);
    double acc = 0;
    size_t frames = 0;
    c.client->Start();
    const ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) {
        if (c.eventDriven) WaitForSingleObject(c.event, 50); else Sleep(5);
        UINT32 packet = 0;
        while (SUCCEEDED(c.capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 n = 0;
            DWORD flags = 0;
            if (FAILED(c.capture->GetBuffer(&data, &n, &flags, nullptr, nullptr))) break;
            const UINT32 m = std::min<UINT32>(n, static_cast<UINT32>(st.size() / 2));
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                toStereo(data, m, c.format, st.data());
                for (UINT32 i = 0; i < 2 * m; ++i) acc += static_cast<double>(st[i]) * st[i];
            }
            frames += m;
            c.capture->ReleaseBuffer(n);
        }
    }
    if (frames == 0 || acc <= 0) return -200;
    return 10.0 * std::log10(acc / (2.0 * frames));
}

// Sets the master volume of every session belonging to pid. Returns sessions touched.
int setSessionVolume(IMMDeviceEnumerator* en, DWORD pid, float v)
{
    static constexpr GUID kIID_ISimpleAudioVolume = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};
    int n = 0;
    ComPtr<IMMDeviceCollection> coll;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, coll.put()))) return 0;
    UINT cnt = 0;
    coll->GetCount(&cnt);
    for (UINT i = 0; i < cnt; ++i) {
        ComPtr<IMMDevice> dev;
        coll->Item(i, dev.put());
        ComPtr<IAudioSessionManager2> mgr;
        if (FAILED(dev->Activate(kIID_IAudioSessionManager2, CLSCTX_ALL, nullptr, mgr.putVoid()))) continue;
        ComPtr<IAudioSessionEnumerator> se;
        if (FAILED(mgr->GetSessionEnumerator(se.put()))) continue;
        int k = 0;
        se->GetCount(&k);
        for (int j = 0; j < k; ++j) {
            ComPtr<IAudioSessionControl> c;
            se->GetSession(j, c.put());
            ComPtr<IAudioSessionControl2> c2;
            if (FAILED(c->QueryInterface(kIID_IAudioSessionControl2, c2.putVoid()))) continue;
            DWORD p = 0;
            c2->GetProcessId(&p);
            if (p != pid) continue;
            ComPtr<ISimpleAudioVolume> vol;
            if (FAILED(c->QueryInterface(kIID_ISimpleAudioVolume, vol.putVoid()))) continue;
            vol->SetMasterVolume(v, nullptr);
            ++n;
        }
    }
    return n;
}

// Measures how long a session-volume change takes to show up in process-loopback capture.
void measureApplyLatency(IMMDeviceEnumerator* en, DWORD pid)
{
    CaptureStream c;
    std::wstring err;
    if (FAILED(openCapture(en, VGR_SRC_PROCESS, L"", pid, c, err))) return;
    std::vector<float> st(static_cast<size_t>(c.bufferFrames) * 2 + 4096);
    c.client->Start();
    LARGE_INTEGER freq, t0;
    QueryPerformanceFrequency(&freq);
    bool changed = false;
    const ULONGLONG end = GetTickCount64() + 1500;
    const ULONGLONG changeAt = GetTickCount64() + 500;
    double firstLowMs = -1, lastHighMs = -1e9;
    while (GetTickCount64() < end) {
        WaitForSingleObject(c.event, 20);
        if (!changed && GetTickCount64() >= changeAt) {
            QueryPerformanceCounter(&t0);
            setSessionVolume(en, pid, 0.001f);
            changed = true;
        }
        UINT32 packet = 0;
        while (SUCCEEDED(c.capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data; UINT32 n; DWORD flags; UINT64 qpc = 0;
            if (FAILED(c.capture->GetBuffer(&data, &n, &flags, nullptr, &qpc))) break;
            double peak = 0;
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                const UINT32 m = std::min<UINT32>(n, static_cast<UINT32>(st.size() / 2));
                toStereo(data, m, c.format, st.data());
                for (UINT32 i = 0; i < 2 * m; ++i) peak = std::max(peak, (double)std::fabs(st[i]));
            }
            if (changed) {
                // qpc is in 100 ns units
                const double relMs = (qpc / 1e4) - (t0.QuadPart * 1000.0 / freq.QuadPart);
                if (peak > 0.05) lastHighMs = std::max(lastHighMs, relMs + 1000.0 * n / c.format.rate);
                else if (peak > 0 && firstLowMs < 0) firstLowMs = relMs;
            }
            c.capture->ReleaseBuffer(n);
        }
    }
    std::printf("  volume change -> capture: last loud audio ends %.1f ms after the call, first quiet packet at %.1f ms\n",
                lastHighMs, firstLowMs);
    setSessionVolume(en, pid, 1.0f);
}

int g_fail = 0;
void expect(bool ok, const char* what, double db)
{
    std::printf("  [%s] %-58s %7.1f dBFS\n", ok ? " OK " : "FAIL", what, db);
    if (!ok) ++g_fail;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 2 && std::wstring(argv[1]) == L"--play") return playTone(argc >= 3 ? _wtof(argv[2]) : 20.0);

    CoInit com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, en.putVoid()))) {
        std::printf("no MMDeviceEnumerator\n");
        return 2;
    }
    ComPtr<IMMDevice> def;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, def.put()))) {
        std::printf("no playback device available - cannot run probe\n");
        return 2;
    }
    std::printf("process loopback supported: %s\n", processLoopbackSupported() ? "yes" : "no");

    SessionMuter::recoverFromPreviousRun(en.get());

    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(self) + L"\" --play 25";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::printf("cannot start tone child\n");
        return 2;
    }
    Sleep(1500);
    const DWORD child = pi.dwProcessId;
    constexpr double kAudible = -40.0, kSilent = -70.0;

    std::printf("Session volume vs per-app capture level (linearity):\n");
    {
        const float vols[] = {1.0f, 0.5f, 0.1f, 0.01f, 1e-3f, 1e-4f, 1e-5f, 1e-6f};
        double ref = 0;
        for (float v : vols) {
            setSessionVolume(en.get(), child, v);
            Sleep(200);
            const double a = captureDb(en.get(), VGR_SRC_PROCESS, child, 700);
            const double x = captureDb(en.get(), VGR_SRC_SYSTEM_EXCLUDE_SELF, 0, 700);
            if (v == 1.0f) ref = a;
            std::printf("  vol %-8g app %8.2f dBFS (delta %8.2f, expected %8.2f)   system %8.2f dBFS\n", v, a, a - ref,
                        20 * std::log10(v), x);
        }
        setSessionVolume(en.get(), child, 1.0f);
        Sleep(200);
    }
    measureApplyLatency(en.get(), child);
    measureApplyLatency(en.get(), child);

    std::printf("Before muting:\n");
    const double spk0 = captureDb(en.get(), VGR_SRC_RENDER_LOOPBACK, 0, 1000);
    expect(spk0 > kAudible, "speakers (endpoint loopback) hear the app", spk0);
    const double app0 = captureDb(en.get(), VGR_SRC_PROCESS, child, 1000);
    expect(app0 > kAudible, "per-app capture receives the app", app0);

    SessionMuter muter;
    muter.configure(en.get(), SessionMuter::Target::ProcessTree, child);
    muter.update(en.get());
    std::printf("After muting the app (%d session(s) muted):\n", muter.mutedCount());
    expect(muter.mutedCount() >= 1, "app session found and muted", muter.mutedCount());
    Sleep(300);
    const double spk = captureDb(en.get(), VGR_SRC_RENDER_LOOPBACK, 0, 1000);
    expect(spk < kSilent, "speakers are silent (original audio removed)", spk);
    const double app = captureDb(en.get(), VGR_SRC_PROCESS, child, 1000);
    expect(app > kAudible, "per-app capture STILL receives the app", app);
    const double sys = captureDb(en.get(), VGR_SRC_SYSTEM_EXCLUDE_SELF, 0, 1000);
    expect(sys > kAudible, "'all except VocalRider' capture STILL receives it", sys);

    muter.restoreAll(en.get());
    Sleep(300);
    std::printf("After restore:\n");
    const double back = captureDb(en.get(), VGR_SRC_RENDER_LOOPBACK, 0, 1000);
    expect(back > kAudible, "speakers hear the app again", back);

    // Crash recovery: mute, "crash" (forget the muter), recover from the state file.
    {
        SessionMuter crashy;
        crashy.configure(en.get(), SessionMuter::Target::EverythingExceptSelf, 0);
        crashy.update(en.get());
        Sleep(300);
        const double m = captureDb(en.get(), VGR_SRC_RENDER_LOOPBACK, 0, 800);
        expect(m < kSilent, "everything-mode mutes the speakers", m);
        // destructor intentionally does not restore: simulates a crash
    }
    SessionMuter::recoverFromPreviousRun(en.get());
    Sleep(300);
    const double rec = captureDb(en.get(), VGR_SRC_RENDER_LOOPBACK, 0, 1000);
    expect(rec > kAudible, "crash recovery unmutes the app", rec);

    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    std::printf(g_fail ? "PROBE FAILED (%d)\n" : "PROBE PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
