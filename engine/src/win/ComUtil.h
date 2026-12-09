// Small COM helpers + explicitly defined GUIDs so the engine builds with both MSVC and MinGW
// without depending on __uuidof or newer SDK headers.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <audioclient.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propidl.h>

#include <string>
#include <utility>

namespace vgr::win {

// ---- GUIDs -------------------------------------------------------------------------------------
inline constexpr GUID kCLSID_MMDeviceEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
inline constexpr GUID kIID_IMMDeviceEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
inline constexpr GUID kIID_IAudioClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
inline constexpr GUID kIID_IAudioCaptureClient = {0xC8ADBD64, 0xE71E, 0x48A0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}};
inline constexpr GUID kIID_IAudioRenderClient = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};
inline constexpr GUID kIID_IAudioSessionManager2 = {0x77AA99A0, 0x1BD6, 0x484F, {0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F}};
inline constexpr GUID kIID_IAudioSessionControl2 = {0xBFB7FF88, 0x7239, 0x4FC9, {0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D}};
inline constexpr GUID kIID_IMMNotificationClient = {0x7991EEC9, 0x7E89, 0x4D85, {0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0}};
inline constexpr GUID kIID_IActivateAudioInterfaceCompletionHandler = {0x41D949AB, 0x9862, 0x444A, {0x80, 0xF6, 0xC2, 0x61, 0x33, 0x4D, 0xA5, 0xEB}};
inline constexpr GUID kIID_IAgileObject = {0x94EA2B94, 0xE9CC, 0x49E0, {0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90}};
inline constexpr GUID kIID_IUnknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
inline constexpr GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
inline constexpr GUID kSubtypePcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

// PKEY_Device_FriendlyName / PKEY_Device_EnumeratorName (devpkey)
inline const PROPERTYKEY kPKEY_FriendlyName = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};
inline const PROPERTYKEY kPKEY_EnumeratorName = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 24};

inline bool sameGuid(const GUID& a, const GUID& b) { return IsEqualGUID(a, b) != 0; }

// ---- Minimal ComPtr ------------------------------------------------------------------------------
template <class T>
class ComPtr {
public:
    ComPtr() = default;
    ComPtr(const ComPtr& o) : p_(o.p_) { if (p_) p_->AddRef(); }
    ComPtr(ComPtr&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
    ~ComPtr() { reset(); }
    ComPtr& operator=(ComPtr o) noexcept { std::swap(p_, o.p_); return *this; }

    void reset() { if (p_) { p_->Release(); p_ = nullptr; } }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T** put() { reset(); return &p_; }
    void** putVoid() { reset(); return reinterpret_cast<void**>(&p_); }
    void attach(T* p) { reset(); p_ = p; }

private:
    T* p_ = nullptr;
};

// ---- Misc helpers --------------------------------------------------------------------------------
struct CoInit {
    HRESULT hr;
    CoInit() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~CoInit() { if (SUCCEEDED(hr)) CoUninitialize(); }
};

struct CoTaskMemPtr {
    void* p = nullptr;
    ~CoTaskMemPtr() { if (p) CoTaskMemFree(p); }
};

inline std::wstring hrMessage(HRESULT hr)
{
    switch (hr) {
    case AUDCLNT_E_DEVICE_INVALIDATED: return L"device was removed or its format changed";
    case AUDCLNT_E_DEVICE_IN_USE: return L"device is in exclusive use by another application";
    case AUDCLNT_E_UNSUPPORTED_FORMAT: return L"audio format not supported by the device";
    case AUDCLNT_E_SERVICE_NOT_RUNNING: return L"Windows Audio service is not running";
    case E_NOTFOUND: return L"device not found";
    case E_ACCESSDENIED: return L"access denied (check Windows microphone privacy settings)";
    default: break;
    }
    wchar_t buf[64];
    swprintf(buf, 64, L"HRESULT 0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

inline void copyStr(wchar_t* dst, size_t cap, const std::wstring& s)
{
    if (!cap) return;
    const size_t n = s.size() < cap - 1 ? s.size() : cap - 1;
    for (size_t i = 0; i < n; ++i) dst[i] = s[i];
    dst[n] = 0;
}

} // namespace vgr::win
