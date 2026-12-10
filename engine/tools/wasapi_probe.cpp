// wasapi_probe: integration test of VocalRider's built-in ("no extra software") routing on a real
// Windows audio stack. CI runs it on a runner with a virtual playback device.
//
// A child process plays a 1 kHz tone (launched outside our process tree, like a normal app). Then:
//   1. session volume -> per-app capture is exactly linear (the basis of attenuate/compensate),
//   2. SessionMuter attenuates the app by 100 dB (= inaudible on the speakers), per-app and
//      "everything except VocalRider" capture see exactly that, so compensation restores it,
//   3. an app changing its own volume is re-attenuated and its new level is what gets restored,
//   4. crash recovery gives the app its level back,
//   5. end to end through vocalrider_engine.dll: start -> app attenuated, engine input level equals
//      the original (compensated), stop -> app level restored.
// Exit code 0 = all checks passed.
#include "../include/vgr/vgr_api.h"
#include "../src/win/SessionMuter.h"
#include "../src/win/Streams.h"

#include <tlhelp32.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace vgr::win;

namespace {

constexpr GUID kIID_ISimpleAudioVolume = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};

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

// Calls fn(volume) for every session of `pid`.
template <class Fn>
int forPidSessions(IMMDeviceEnumerator* en, DWORD pid, Fn fn)
{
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
            fn(vol.get());
            ++n;
        }
    }
    return n;
}

float sessionLevel(IMMDeviceEnumerator* en, DWORD pid)
{
    float v = -1;
    forPidSessions(en, pid, [&](ISimpleAudioVolume* vol) { vol->GetMasterVolume(&v); });
    return v;
}

void setSessionLevel(IMMDeviceEnumerator* en, DWORD pid, float v)
{
    forPidSessions(en, pid, [&](ISimpleAudioVolume* vol) { vol->SetMasterVolume(v, nullptr); });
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

DWORD parentPid()
{
    DWORD self = GetCurrentProcessId(), parent = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == self) parent = pe.th32ParentProcessID;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return parent;
}

// Starts the tone player as a child of OUR parent, so it is not in our process tree (just like a
// real app is not in VocalRider's tree).
bool startPlayer(PROCESS_INFORMATION& pi)
{
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(self) + L"\" --play 60";
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<BYTE> attrBuf(size);
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    HANDLE parent = OpenProcess(PROCESS_CREATE_PROCESS, FALSE, parentPid());
    DWORD flags = 0;
    if (parent && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size) &&
        UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PARENT_PROCESS, &parent, sizeof(parent), nullptr, nullptr))
        flags = EXTENDED_STARTUPINFO_PRESENT;
    else
        std::printf("  (could not re-parent the player; system-mode checks may read silence)\n");
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr,
                                   reinterpret_cast<STARTUPINFOW*>(&si), &pi);
    if (flags) DeleteProcThreadAttributeList(si.lpAttributeList);
    if (parent) CloseHandle(parent);
    return ok != FALSE;
}

int g_fail = 0;
void expect(bool ok, const char* what, double value)
{
    std::printf("  [%s] %-62s %9.2f\n", ok ? " OK " : "FAIL", what, value);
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

    PROCESS_INFORMATION pi{};
    if (!startPlayer(pi)) { std::printf("cannot start tone player\n"); return 2; }
    Sleep(1500);
    const DWORD app = pi.dwProcessId;
    const float att = SessionMuter::kAttenuation;
    const double attDb = 20.0 * std::log10(att);

    std::printf("1. Session volume -> per-app capture (must be exactly linear):\n");
    const double ref = captureDb(en.get(), VGR_SRC_PROCESS, app, 800);
    expect(ref > -30, "app audible to per-app capture (dBFS)", ref);
    for (float v : {0.5f, 0.01f, 1e-5f}) {
        setSessionLevel(en.get(), app, v);
        Sleep(200);
        const double d = captureDb(en.get(), VGR_SRC_PROCESS, app, 600) - ref;
        char what[96];
        std::snprintf(what, sizeof what, "level %g -> capture change %.2f dB (dB)", v, 20 * std::log10(v));
        expect(std::fabs(d - 20 * std::log10(v)) < 0.1, what, d);
    }
    setSessionLevel(en.get(), app, 1.0f);
    Sleep(200);
    const double sysRef = captureDb(en.get(), VGR_SRC_SYSTEM_EXCLUDE_SELF, 0, 800);
    expect(std::fabs(sysRef - ref) < 1.0, "'all except VocalRider' capture hears the app (dBFS)", sysRef);

    std::printf("2. SessionMuter attenuation:\n");
    {
        SessionMuter m;
        m.configure(en.get(), SessionMuter::Target::ProcessTree, app);
        m.update(en.get());
        Sleep(300);
        expect(m.attenuatedCount() >= 1, "app session attenuated (count)", m.attenuatedCount());
        expect(std::fabs(sessionLevel(en.get(), app) - att) < att * 1e-3f, "mixer level = 1e-5 (x1e6)", sessionLevel(en.get(), app) * 1e6);
        const double a = captureDb(en.get(), VGR_SRC_PROCESS, app, 800) - ref;
        expect(std::fabs(a - attDb) < 0.1, "per-app capture down exactly 100 dB -> compensable (dB)", a);
        const double s = captureDb(en.get(), VGR_SRC_SYSTEM_EXCLUDE_SELF, 0, 800) - ref;
        expect(std::fabs(s - attDb) < 0.5, "system capture down exactly 100 dB -> compensable (dB)", s);

        std::printf("3. App changes its own volume while attenuated:\n");
        setSessionLevel(en.get(), app, 0.5f); // e.g. the app's own volume slider
        m.update(en.get());
        expect(std::fabs(sessionLevel(en.get(), app) - 0.5f * att) < att * 1e-3f, "re-attenuated to 0.5 x 1e-5 (x1e6)", sessionLevel(en.get(), app) * 1e6);
        m.restoreAll(en.get());
        expect(std::fabs(sessionLevel(en.get(), app) - 0.5f) < 1e-4f, "restore gives back the app's new level 0.5", sessionLevel(en.get(), app));
    }

    std::printf("4. Crash recovery:\n");
    {
        SessionMuter crashy;
        crashy.configure(en.get(), SessionMuter::Target::EverythingExceptSelf, 0);
        crashy.update(en.get());
        expect(sessionLevel(en.get(), app) < 1e-4f, "everything-mode attenuates the app (x1e6)", sessionLevel(en.get(), app) * 1e6);
        // leave scope without restoreAll(): simulates VocalRider being killed
    }
    SessionMuter::recoverFromPreviousRun(en.get());
    expect(std::fabs(sessionLevel(en.get(), app) - 0.5f) < 1e-4f, "recovery restores level 0.5", sessionLevel(en.get(), app));
    setSessionLevel(en.get(), app, 1.0f);

    std::printf("5. End to end through vocalrider_engine.dll (All system audio):\n");
    {
        vgr_engine* e = vgr_create();
        vgr_set_param(e, VGR_P_MUTE_ORIGINAL, 1.0f);
        vgr_set_source(e, VGR_SRC_SYSTEM_EXCLUDE_SELF, L"", 0);
        vgr_set_output(e, L"");
        vgr_start(e);
        vgr_status st{};
        for (int i = 0; i < 40; ++i) { // 4 s
            Sleep(100);
            vgr_get_status(e, &st);
        }
        std::wprintf(L"     engine: %ls | input %.1f LUFS | %d app(s) silenced | underruns %u\n", st.message, st.in_lufs,
                     st.muted_sessions, st.underruns);
        expect(st.state == VGR_STATE_RUNNING, "engine running", st.state);
        expect(st.muted_sessions >= 1, "engine silenced the app's original (count)", st.muted_sessions);
        expect(sessionLevel(en.get(), app) < 1e-4f, "app mixer level attenuated (x1e6)", sessionLevel(en.get(), app) * 1e6);
        // A 0.25-amplitude 1 kHz stereo tone reads about -12.6 LUFS; compensation must restore it.
        expect(st.in_lufs > -16.0f && st.in_lufs < -9.0f, "engine input = original level after compensation (LUFS)", st.in_lufs);
        vgr_stop(e);
        expect(std::fabs(sessionLevel(en.get(), app) - 1.0f) < 1e-4f, "stop restores the app's level", sessionLevel(en.get(), app));
        vgr_destroy(e);
    }

    TerminateProcess(pi.hProcess, 0);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    std::printf(g_fail ? "PROBE FAILED (%d)\n" : "PROBE PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
