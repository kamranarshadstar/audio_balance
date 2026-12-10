#include "SessionMuter.h"

#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <functional>

namespace vgr::win {

namespace {

// Event context passed to SetMute so other volume-mixer clients can tell the change came from us.
constexpr GUID kMuteContext = {0x5F1C7B2A, 0x4E0D, 0x4C9B, {0x9A, 0x61, 0x3D, 0x7E, 0x12, 0x88, 0x4B, 0xC5}};
inline constexpr GUID kIID_ISimpleAudioVolume = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};

std::wstring stateFile()
{
    wchar_t buf[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    std::wstring dir = std::wstring(buf) + L"\\VocalRider";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\muted-sessions.txt";
}

std::wstring takeString(LPWSTR s)
{
    std::wstring r = s ? s : L"";
    if (s) CoTaskMemFree(s);
    return r;
}

// pid plus all of its descendants (process loopback "include tree" semantics).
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

// Calls fn(control2, volume) for every session on every active playback device.
void forEachSession(IMMDeviceEnumerator* en, const std::function<void(IAudioSessionControl*, IAudioSessionControl2*, ISimpleAudioVolume*)>& fn)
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

void SessionMuter::update(IMMDeviceEnumerator* en)
{
    if (target_ == Target::None) return;
    const std::vector<DWORD> tree = target_ == Target::ProcessTree ? processTree(pid_) : std::vector<DWORD>{};
    bool changed = false;
    forEachSession(en, [&](IAudioSessionControl* ctl, IAudioSessionControl2* ctl2, ISimpleAudioVolume* vol) {
        DWORD pid = 0;
        ctl2->GetProcessId(&pid); // system-sounds session reports pid 0 / an error: still muted in "everything" mode
        if (!matches(pid, tree)) return;
        AudioSessionState st = AudioSessionStateInactive;
        if (SUCCEEDED(ctl->GetState(&st)) && st == AudioSessionStateExpired) return;
        LPWSTR raw = nullptr;
        if (FAILED(ctl2->GetSessionInstanceIdentifier(&raw))) return;
        const std::wstring inst = takeString(raw);
        auto known = [&](const std::wstring& id) {
            return std::any_of(muted_.begin(), muted_.end(), [&](const Entry& e) { return e.instanceId == id; }) ||
                   std::find(userMuted_.begin(), userMuted_.end(), id) != userMuted_.end();
        };
        if (known(inst)) {
            // Re-assert our mute if something (e.g. the app itself) unmuted the session.
            if (std::any_of(muted_.begin(), muted_.end(), [&](const Entry& e) { return e.instanceId == inst; })) {
                BOOL m = FALSE;
                if (SUCCEEDED(vol->GetMute(&m)) && !m) vol->SetMute(TRUE, &kMuteContext);
            }
            return;
        }
        BOOL already = FALSE;
        vol->GetMute(&already);
        if (already) {
            userMuted_.push_back(inst);
            return;
        }
        if (FAILED(vol->SetMute(TRUE, &kMuteContext))) return;
        raw = nullptr;
        ctl2->GetSessionIdentifier(&raw);
        muted_.push_back({inst, takeString(raw)});
        changed = true;
    });
    if (changed) persist();
}

void SessionMuter::restoreAll(IMMDeviceEnumerator* en)
{
    if (!muted_.empty()) {
        forEachSession(en, [&](IAudioSessionControl*, IAudioSessionControl2* ctl2, ISimpleAudioVolume* vol) {
            LPWSTR raw = nullptr;
            if (FAILED(ctl2->GetSessionInstanceIdentifier(&raw))) return;
            const std::wstring inst = takeString(raw);
            if (std::any_of(muted_.begin(), muted_.end(), [&](const Entry& e) { return e.instanceId == inst; }))
                vol->SetMute(FALSE, &kMuteContext);
        });
    }
    muted_.clear();
    userMuted_.clear();
    persist();
}

void SessionMuter::persist() const
{
    const std::wstring path = stateFile();
    if (path.empty()) return;
    if (muted_.empty()) {
        DeleteFileW(path.c_str());
        return;
    }
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return;
    for (const auto& e : muted_) {
        fwprintf(f, L"%ls\n", e.sessionId.c_str());
    }
    fclose(f);
}

void SessionMuter::recoverFromPreviousRun(IMMDeviceEnumerator* en)
{
    const std::wstring path = stateFile();
    if (path.empty()) return;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return;
    std::vector<std::wstring> ids;
    wchar_t line[2048];
    while (fgetws(line, 2048, f)) {
        std::wstring s = line;
        while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
        if (!s.empty()) ids.push_back(s);
    }
    fclose(f);
    forEachSession(en, [&](IAudioSessionControl*, IAudioSessionControl2* ctl2, ISimpleAudioVolume* vol) {
        LPWSTR raw = nullptr;
        if (FAILED(ctl2->GetSessionIdentifier(&raw))) return;
        const std::wstring id = takeString(raw);
        if (std::find(ids.begin(), ids.end(), id) != ids.end()) vol->SetMute(FALSE, &kMuteContext);
    });
    DeleteFileW(path.c_str());
}

} // namespace vgr::win
