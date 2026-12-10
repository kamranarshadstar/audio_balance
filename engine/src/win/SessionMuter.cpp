#include "SessionMuter.h"

#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

namespace vgr::win {

namespace {

// Event context passed to SetMasterVolume so other mixer clients can tell the change came from us.
constexpr GUID kContext = {0x5F1C7B2A, 0x4E0D, 0x4C9B, {0x9A, 0x61, 0x3D, 0x7E, 0x12, 0x88, 0x4B, 0xC5}};
constexpr GUID kIID_ISimpleAudioVolume = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};
constexpr GUID kIID_IAudioSessionNotification = {0x641DD20B, 0x4D41, 0x49CC, {0xAB, 0xA3, 0x17, 0x4B, 0x94, 0x77, 0xBB, 0x08}};

std::wstring stateFile()
{
    wchar_t buf[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    std::wstring dir = std::wstring(buf) + L"\\VocalRider";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\attenuated-sessions.txt";
}

std::wstring takeString(LPWSTR s)
{
    std::wstring r = s ? s : L"";
    if (s) CoTaskMemFree(s);
    return r;
}

// pid plus all of its descendants (process-loopback "include tree" semantics).
std::vector<DWORD> processTree(DWORD root)
{
    std::vector<std::pair<DWORD, DWORD>> procs; // pid, parent
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do procs.emplace_back(pe.th32ProcessID, pe.th32ParentProcessID);
            while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    std::vector<DWORD> tree{root};
    for (size_t i = 0; i < tree.size(); ++i)
        for (const auto& p : procs)
            if (p.second == tree[i] && p.first != root && std::find(tree.begin(), tree.end(), p.first) == tree.end())
                tree.push_back(p.first);
    return tree;
}

using SessionFn = std::function<void(IAudioSessionControl*, IAudioSessionControl2*, ISimpleAudioVolume*)>;

void forEachSession(IMMDeviceEnumerator* en, const SessionFn& fn)
{
    ComPtr<IMMDeviceCollection> coll;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, coll.put()))) return;
    UINT count = 0;
    coll->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(coll->Item(i, dev.put()))) continue;
        ComPtr<IAudioSessionManager2> mgr;
        if (FAILED(dev->Activate(kIID_IAudioSessionManager2, CLSCTX_ALL, nullptr, mgr.putVoid()))) continue;
        ComPtr<IAudioSessionEnumerator> sessions;
        if (FAILED(mgr->GetSessionEnumerator(sessions.put()))) continue;
        int n = 0;
        sessions->GetCount(&n);
        for (int s = 0; s < n; ++s) {
            ComPtr<IAudioSessionControl> ctl;
            if (FAILED(sessions->GetSession(s, ctl.put()))) continue;
            ComPtr<IAudioSessionControl2> ctl2;
            if (FAILED(ctl->QueryInterface(kIID_IAudioSessionControl2, ctl2.putVoid()))) continue;
            ComPtr<ISimpleAudioVolume> vol;
            if (FAILED(ctl->QueryInterface(kIID_ISimpleAudioVolume, vol.putVoid()))) continue;
            fn(ctl.get(), ctl2.get(), vol.get());
        }
    }
}

bool closeTo(float a, float b) { return std::fabs(a - b) <= std::max(1e-9f, std::fabs(b) * 1e-3f); }

// IAudioSessionNotification: wakes the engine's supervisor when an app opens a new session.
class NewSessionNotifier final : public IAudioSessionNotification {
public:
    explicit NewSessionNotifier(HANDLE wake) : wake_(wake) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        if (sameGuid(riid, kIID_IUnknown) || sameGuid(riid, kIID_IAudioSessionNotification)) {
            *ppv = static_cast<IAudioSessionNotification*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&ref_)); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }
    HRESULT STDMETHODCALLTYPE OnSessionCreated(IAudioSessionControl*) override
    {
        SetEvent(wake_);
        return S_OK;
    }

private:
    LONG ref_ = 1;
    HANDLE wake_;
};

} // namespace

bool SessionMuter::matches(DWORD sessionPid, const std::vector<DWORD>& tree) const
{
    if (target_ == Target::ProcessTree) return std::find(tree.begin(), tree.end(), sessionPid) != tree.end();
    if (target_ == Target::EverythingExceptSelf) return sessionPid != GetCurrentProcessId();
    return false;
}

void SessionMuter::configure(IMMDeviceEnumerator* en, Target target, DWORD pid)
{
    if (target == target_ && pid == pid_) return;
    restoreAll(en);
    target_ = target;
    pid_ = pid;
}

bool SessionMuter::update(IMMDeviceEnumerator* en)
{
    if (target_ == Target::None) return false;
    const std::vector<DWORD> tree = target_ == Target::ProcessTree ? processTree(pid_) : std::vector<DWORD>{};
    bool added = false, changed = false;
    forEachSession(en, [&](IAudioSessionControl* ctl, IAudioSessionControl2* ctl2, ISimpleAudioVolume* vol) {
        DWORD pid = 0;
        ctl2->GetProcessId(&pid); // the system-sounds session has no single process: still matched in "everything" mode
        if (!matches(pid, tree)) return;
        AudioSessionState st = AudioSessionStateInactive;
        if (SUCCEEDED(ctl->GetState(&st)) && st == AudioSessionStateExpired) return;
        LPWSTR raw = nullptr;
        if (FAILED(ctl2->GetSessionInstanceIdentifier(&raw))) return;
        const std::wstring inst = takeString(raw);
        float level = 1.0f;
        if (FAILED(vol->GetMasterVolume(&level))) return;

        auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.instanceId == inst; });
        if (it != entries_.end()) {
            if (closeTo(level, it->setLevel)) return;
            // The app (e.g. its own volume slider) or the user changed the level: adopt it as the
            // new level to give back, and attenuate it again.
            it->userLevel = level;
            it->setLevel = level * kAttenuation;
            vol->SetMasterVolume(it->setLevel, &kContext);
            changed = true;
            return;
        }
        Entry e;
        e.instanceId = inst;
        raw = nullptr;
        ctl2->GetSessionIdentifier(&raw);
        e.sessionId = takeString(raw);
        e.userLevel = level;
        e.setLevel = level * kAttenuation;
        if (FAILED(vol->SetMasterVolume(e.setLevel, &kContext))) return;
        entries_.push_back(std::move(e));
        added = changed = true;
    });
    if (changed) persist();
    return added;
}

void SessionMuter::restoreAll(IMMDeviceEnumerator* en)
{
    if (!entries_.empty()) {
        forEachSession(en, [&](IAudioSessionControl*, IAudioSessionControl2* ctl2, ISimpleAudioVolume* vol) {
            LPWSTR raw = nullptr;
            if (FAILED(ctl2->GetSessionInstanceIdentifier(&raw))) return;
            const std::wstring inst = takeString(raw);
            auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.instanceId == inst; });
            if (it != entries_.end()) vol->SetMasterVolume(it->userLevel, &kContext);
        });
    }
    entries_.clear();
    persist();
}

void SessionMuter::persist() const
{
    const std::wstring path = stateFile();
    if (path.empty()) return;
    if (entries_.empty()) {
        DeleteFileW(path.c_str());
        return;
    }
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return;
    for (const auto& e : entries_) fwprintf(f, L"%.9g\t%ls\n", static_cast<double>(e.userLevel), e.sessionId.c_str());
    fclose(f);
}

void SessionMuter::recoverFromPreviousRun(IMMDeviceEnumerator* en)
{
    const std::wstring path = stateFile();
    if (path.empty()) return;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return;
    std::vector<std::pair<float, std::wstring>> saved;
    wchar_t line[4096];
    while (fgetws(line, 4096, f)) {
        std::wstring s = line;
        while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
        const size_t tab = s.find(L'\t');
        if (tab == std::wstring::npos) continue;
        saved.emplace_back(static_cast<float>(_wtof(s.substr(0, tab).c_str())), s.substr(tab + 1));
    }
    fclose(f);
    forEachSession(en, [&](IAudioSessionControl*, IAudioSessionControl2* ctl2, ISimpleAudioVolume* vol) {
        LPWSTR raw = nullptr;
        if (FAILED(ctl2->GetSessionIdentifier(&raw))) return;
        const std::wstring id = takeString(raw);
        float level = 1.0f;
        vol->GetMasterVolume(&level);
        for (const auto& s : saved) {
            // Only touch sessions that are still at our attenuated level.
            if (s.second == id && level <= std::max(s.first, 1e-6f) * kAttenuation * 1.01f) {
                vol->SetMasterVolume(s.first > 0.0f ? s.first : 1.0f, &kContext);
                break;
            }
        }
    });
    DeleteFileW(path.c_str());
}

void SessionMuter::watch(IMMDeviceEnumerator* en, HANDLE wake)
{
    unwatch();
    auto* n = new NewSessionNotifier(wake);
    notifier_ = n;
    ComPtr<IMMDeviceCollection> coll;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, coll.put()))) return;
    UINT count = 0;
    coll->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(coll->Item(i, dev.put()))) continue;
        IAudioSessionManager2* mgr = nullptr;
        if (FAILED(dev->Activate(kIID_IAudioSessionManager2, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&mgr)))) continue;
        // Notifications only start after the session list has been enumerated once.
        ComPtr<IAudioSessionEnumerator> sessions;
        mgr->GetSessionEnumerator(sessions.put());
        if (SUCCEEDED(mgr->RegisterSessionNotification(n))) watched_.push_back(mgr);
        else mgr->Release();
    }
}

void SessionMuter::unwatch()
{
    for (IAudioSessionManager2* mgr : watched_) {
        mgr->UnregisterSessionNotification(notifier_);
        mgr->Release();
    }
    watched_.clear();
    if (notifier_) {
        notifier_->Release();
        notifier_ = nullptr;
    }
}

} // namespace vgr::win
