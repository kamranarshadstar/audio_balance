#include "Devices.h"

#include <algorithm>
#include <cwctype>

namespace vgr::win {

namespace {

std::wstring propString(IPropertyStore* store, const PROPERTYKEY& key)
{
    PROPVARIANT v;
    PropVariantInit(&v);
    std::wstring s;
    if (SUCCEEDED(store->GetValue(key, &v)) && v.vt == VT_LPWSTR && v.pwszVal) s = v.pwszVal;
    PropVariantClear(&v);
    return s;
}

std::wstring lower(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

std::wstring idOf(IMMDevice* dev)
{
    CoTaskMemPtr mem;
    LPWSTR id = nullptr;
    if (FAILED(dev->GetId(&id)) || !id) return {};
    mem.p = id;
    return id;
}

void describe(IMMDevice* dev, DeviceEntry& e)
{
    ComPtr<IPropertyStore> store;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, store.put()))) {
        e.name = propString(store.get(), kPKEY_FriendlyName);
        const std::wstring en = lower(propString(store.get(), kPKEY_EnumeratorName));
        const std::wstring nm = lower(e.name);
        e.isBluetooth = en.find(L"bth") != std::wstring::npos || nm.find(L"bluetooth") != std::wstring::npos ||
                        nm.find(L"hands-free") != std::wstring::npos || nm.find(L"airpods") != std::wstring::npos;
    }
    if (e.name.empty()) e.name = e.id;
}

std::wstring processName(DWORD pid)
{
    std::wstring name;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) {
        wchar_t buf[MAX_PATH];
        DWORD len = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, buf, &len)) {
            name.assign(buf, len);
            const size_t slash = name.find_last_of(L"\\/");
            if (slash != std::wstring::npos) name = name.substr(slash + 1);
        }
        CloseHandle(h);
    }
    if (name.empty()) name = L"PID " + std::to_wstring(pid);
    return name;
}

} // namespace

std::vector<DeviceEntry> listDevices(IMMDeviceEnumerator* en, EDataFlow flow)
{
    std::vector<DeviceEntry> out;
    const std::wstring def = defaultDeviceId(en, flow);
    ComPtr<IMMDeviceCollection> coll;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, coll.put()))) return out;
    UINT count = 0;
    coll->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(coll->Item(i, dev.put()))) continue;
        DeviceEntry e;
        e.id = idOf(dev.get());
        if (e.id.empty()) continue;
        describe(dev.get(), e);
        e.isDefault = (e.id == def);
        out.push_back(std::move(e));
    }
    std::stable_sort(out.begin(), out.end(), [](const DeviceEntry& a, const DeviceEntry& b) { return a.isDefault > b.isDefault; });
    return out;
}

std::wstring defaultDeviceId(IMMDeviceEnumerator* en, EDataFlow flow)
{
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(flow, eMultimedia, dev.put()))) return {};
    return idOf(dev.get());
}

std::wstring deviceName(IMMDeviceEnumerator* en, const std::wstring& id)
{
    ComPtr<IMMDevice> dev;
    if (id.empty() || FAILED(en->GetDevice(id.c_str(), dev.put()))) return {};
    DeviceEntry e;
    e.id = id;
    describe(dev.get(), e);
    return e.name;
}

bool deviceIsActive(IMMDeviceEnumerator* en, const std::wstring& id)
{
    ComPtr<IMMDevice> dev;
    if (id.empty() || FAILED(en->GetDevice(id.c_str(), dev.put()))) return false;
    DWORD state = 0;
    return SUCCEEDED(dev->GetState(&state)) && state == DEVICE_STATE_ACTIVE;
}

std::vector<ProcessEntry> listAudioProcesses(IMMDeviceEnumerator* en)
{
    std::vector<ProcessEntry> out;
    const DWORD self = GetCurrentProcessId();
    ComPtr<IMMDeviceCollection> coll;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, coll.put()))) return out;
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
            if (ctl2->IsSystemSoundsSession() == S_OK) continue;
            DWORD pid = 0;
            if (FAILED(ctl2->GetProcessId(&pid)) || pid == 0 || pid == self) continue;
            AudioSessionState st = AudioSessionStateInactive;
            ctl->GetState(&st);
            auto it = std::find_if(out.begin(), out.end(), [&](const ProcessEntry& p) { return p.pid == pid; });
            if (it != out.end()) {
                it->active = it->active || st == AudioSessionStateActive;
                continue;
            }
            ProcessEntry p;
            p.pid = pid;
            p.active = st == AudioSessionStateActive;
            p.name = processName(pid);
            out.push_back(std::move(p));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const ProcessEntry& a, const ProcessEntry& b) {
        if (a.active != b.active) return a.active > b.active;
        return a.name < b.name;
    });
    return out;
}

} // namespace vgr::win
