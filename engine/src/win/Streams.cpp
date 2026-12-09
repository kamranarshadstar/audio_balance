#include "Streams.h"

#include "../../include/vgr/vgr_api.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

namespace vgr::win {

namespace {

constexpr REFERENCE_TIME kHnsPerMs = 10000;

// Layout-compatible with AUDIOCLIENT_ACTIVATION_PARAMS (audioclientactivationparams.h, SDK 10.0.19041+),
// defined locally so older SDKs and MinGW can build.
struct ProcessLoopbackParams {
    DWORD targetProcessId;
    int processLoopbackMode; // 0 = include target tree, 1 = exclude target tree
};
struct ActivationParams {
    int activationType; // 1 = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK
    ProcessLoopbackParams loopback;
};
static_assert(sizeof(ActivationParams) == 12, "ActivationParams layout");

using ActivateAudioInterfaceAsyncFn = HRESULT(WINAPI*)(LPCWSTR, REFIID, PROPVARIANT*,
                                                      IActivateAudioInterfaceCompletionHandler*,
                                                      IActivateAudioInterfaceAsyncOperation**);

ActivateAudioInterfaceAsyncFn activateFn()
{
    static ActivateAudioInterfaceAsyncFn fn = [] {
        HMODULE m = LoadLibraryW(L"Mmdevapi.dll");
        return m ? reinterpret_cast<ActivateAudioInterfaceAsyncFn>(
                       reinterpret_cast<void*>(GetProcAddress(m, "ActivateAudioInterfaceAsync")))
                 : nullptr;
    }();
    return fn;
}

// Completion handler for ActivateAudioInterfaceAsync. Must be agile (free-threaded): the
// callback arrives on an arbitrary MTA worker thread.
class ActivationHandler final : public IActivateAudioInterfaceCompletionHandler {
public:
    ActivationHandler() { done_ = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~ActivationHandler() { if (done_) CloseHandle(done_); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        if (sameGuid(riid, kIID_IUnknown) || sameGuid(riid, kIID_IActivateAudioInterfaceCompletionHandler) ||
            sameGuid(riid, kIID_IAgileObject)) {
            *ppv = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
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

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override
    {
        HRESULT hrActivate = E_FAIL;
        IUnknown* unk = nullptr;
        HRESULT hr = op->GetActivateResult(&hrActivate, &unk);
        if (SUCCEEDED(hr)) hr = hrActivate;
        if (SUCCEEDED(hr) && unk) hr = unk->QueryInterface(kIID_IAudioClient, client_.putVoid());
        if (unk) unk->Release();
        result_ = hr;
        SetEvent(done_);
        return S_OK;
    }

    HANDLE done() const { return done_; }
    HRESULT result() const { return result_; }
    ComPtr<IAudioClient>& client() { return client_; }

private:
    LONG ref_ = 1;
    HANDLE done_ = nullptr;
    volatile HRESULT result_ = E_PENDING;
    ComPtr<IAudioClient> client_;
};

HRESULT activateProcessLoopback(DWORD pid, bool exclude, ComPtr<IAudioClient>& client)
{
    auto fn = activateFn();
    if (!fn) return E_NOTIMPL;
    ActivationParams params{};
    params.activationType = 1;
    params.loopback.targetProcessId = pid;
    params.loopback.processLoopbackMode = exclude ? 1 : 0;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    auto* handler = new ActivationHandler();
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT hr = fn(L"VAD\\Process_Loopback", kIID_IAudioClient, &pv, handler, &op);
    if (SUCCEEDED(hr)) {
        if (WaitForSingleObject(handler->done(), 5000) != WAIT_OBJECT_0) hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        else hr = handler->result();
        if (SUCCEEDED(hr)) client = handler->client();
    }
    if (op) op->Release();
    handler->Release();
    return hr;
}

HRESULT getDevice(IMMDeviceEnumerator* en, EDataFlow flow, const std::wstring& id, ComPtr<IMMDevice>& dev,
                  std::wstring& resolvedId)
{
    HRESULT hr = id.empty() ? en->GetDefaultAudioEndpoint(flow, eMultimedia, dev.put())
                            : en->GetDevice(id.c_str(), dev.put());
    if (FAILED(hr)) return hr;
    DWORD state = 0;
    if (FAILED(dev->GetState(&state)) || state != DEVICE_STATE_ACTIVE) return E_NOTFOUND;
    LPWSTR s = nullptr;
    if (SUCCEEDED(dev->GetId(&s)) && s) {
        resolvedId = s;
        CoTaskMemFree(s);
    }
    return S_OK;
}

} // namespace

bool processLoopbackSupported()
{
    // Process loopback needs Windows 10 build 20348 (Server) / 19041 (2004) or later.
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto rtl = ntdll ? reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion"))) : nullptr;
    if (!rtl) return activateFn() != nullptr;
    OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof(vi);
    rtl(&vi);
    return activateFn() != nullptr && (vi.dwMajorVersion > 10 || (vi.dwMajorVersion == 10 && vi.dwBuildNumber >= 19041));
}

bool parseFormat(const WAVEFORMATEX* wf, StreamFormat& out)
{
    if (!wf || wf->nChannels == 0) return false;
    out.rate = wf->nSamplesPerSec;
    out.channels = wf->nChannels;
    out.blockAlign = wf->nBlockAlign;
    bool isFloat = wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    bool isPcm = wf->wFormatTag == WAVE_FORMAT_PCM;
    int validBits = wf->wBitsPerSample;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        isFloat = sameGuid(ext->SubFormat, kSubtypeFloat);
        isPcm = sameGuid(ext->SubFormat, kSubtypePcm);
        if (ext->Samples.wValidBitsPerSample) validBits = ext->Samples.wValidBitsPerSample;
    }
    if (isFloat && wf->wBitsPerSample == 32) out.type = SampleType::Float32;
    else if (isPcm && wf->wBitsPerSample == 16) out.type = SampleType::Int16;
    else if (isPcm && wf->wBitsPerSample == 24) out.type = SampleType::Int24;
    else if (isPcm && wf->wBitsPerSample == 32) out.type = validBits == 24 ? SampleType::Int24In32 : SampleType::Int32;
    else return false;
    return true;
}

void CaptureStream::close()
{
    if (client) client->Stop();
    capture.reset();
    client.reset();
    if (event) { CloseHandle(event); event = nullptr; }
}

void RenderStream::close()
{
    if (client) client->Stop();
    render.reset();
    client.reset();
    if (event) { CloseHandle(event); event = nullptr; }
}

HRESULT openCapture(IMMDeviceEnumerator* en, int sourceType, const std::wstring& deviceId, DWORD pid,
                    CaptureStream& out, std::wstring& err)
{
    out.close();
    out.resolvedDeviceId.clear();
    out.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HRESULT hr;
    const REFERENCE_TIME bufferHns = 20 * kHnsPerMs;

    if (sourceType == VGR_SRC_PROCESS || sourceType == VGR_SRC_SYSTEM_EXCLUDE_SELF) {
        if (!processLoopbackSupported()) {
            err = L"per-application capture needs Windows 10 version 2004 or newer";
            return E_NOTIMPL;
        }
        const bool exclude = sourceType == VGR_SRC_SYSTEM_EXCLUDE_SELF;
        const DWORD target = exclude ? GetCurrentProcessId() : pid;
        if (!exclude && target == 0) { err = L"no application selected"; return E_INVALIDARG; }
        hr = activateProcessLoopback(target, exclude, out.client);
        if (FAILED(hr)) { err = L"could not attach to application audio: " + hrMessage(hr); return hr; }
        // Process loopback has no mix format: we choose one and let Windows convert.
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        wf.nChannels = 2;
        wf.nSamplesPerSec = 48000;
        wf.wBitsPerSample = 32;
        wf.nBlockAlign = 8;
        wf.nAvgBytesPerSec = 48000 * 8;
        hr = out.client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                    AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                    bufferHns, 0, &wf, nullptr);
        if (FAILED(hr)) { err = L"application capture init failed: " + hrMessage(hr); return hr; }
        parseFormat(&wf, out.format);
        out.eventDriven = true;
    } else {
        const bool loopback = sourceType == VGR_SRC_RENDER_LOOPBACK;
        ComPtr<IMMDevice> dev;
        hr = getDevice(en, loopback ? eRender : eCapture, deviceId, dev, out.resolvedDeviceId);
        if (FAILED(hr)) { err = L"source device unavailable: " + hrMessage(hr); return hr; }
        hr = dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, out.client.putVoid());
        if (FAILED(hr)) { err = L"cannot open source device: " + hrMessage(hr); return hr; }
        WAVEFORMATEX* mix = nullptr;
        hr = out.client->GetMixFormat(&mix);
        if (FAILED(hr)) { err = L"cannot query source format: " + hrMessage(hr); return hr; }
        CoTaskMemPtr mixMem;
        mixMem.p = mix;
        if (!parseFormat(mix, out.format)) { err = L"unsupported source sample format"; return AUDCLNT_E_UNSUPPORTED_FORMAT; }
        const DWORD base = loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0;
        hr = out.client->Initialize(AUDCLNT_SHAREMODE_SHARED, base | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, bufferHns, 0, mix, nullptr);
        out.eventDriven = SUCCEEDED(hr);
        if (FAILED(hr)) {
            // Older systems refuse event callbacks on loopback streams: fall back to polling.
            out.client.reset();
            hr = dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, out.client.putVoid());
            if (SUCCEEDED(hr)) hr = out.client->Initialize(AUDCLNT_SHAREMODE_SHARED, base, bufferHns, 0, mix, nullptr);
            if (FAILED(hr)) { err = L"source init failed: " + hrMessage(hr); return hr; }
        }
    }

    if (out.eventDriven) {
        hr = out.client->SetEventHandle(out.event);
        if (FAILED(hr)) { err = L"source event setup failed: " + hrMessage(hr); return hr; }
    }
    out.client->GetBufferSize(&out.bufferFrames);
    if (out.bufferFrames == 0) out.bufferFrames = out.format.rate / 10;
    hr = out.client->GetService(kIID_IAudioCaptureClient, out.capture.putVoid());
    if (FAILED(hr)) { err = L"capture service unavailable: " + hrMessage(hr); return hr; }
    return S_OK;
}

HRESULT openRender(IMMDeviceEnumerator* en, const std::wstring& deviceId, double bufferMs, RenderStream& out,
                   std::wstring& err)
{
    out.close();
    out.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ComPtr<IMMDevice> dev;
    std::wstring resolved;
    HRESULT hr = getDevice(en, eRender, deviceId, dev, resolved);
    if (FAILED(hr)) { err = L"output device unavailable: " + hrMessage(hr); return hr; }
    hr = dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, out.client.putVoid());
    if (FAILED(hr)) { err = L"cannot open output device: " + hrMessage(hr); return hr; }
    WAVEFORMATEX* mix = nullptr;
    hr = out.client->GetMixFormat(&mix);
    if (FAILED(hr)) { err = L"cannot query output format: " + hrMessage(hr); return hr; }
    CoTaskMemPtr mixMem;
    mixMem.p = mix;
    if (!parseFormat(mix, out.format)) { err = L"unsupported output sample format"; return AUDCLNT_E_UNSUPPORTED_FORMAT; }
    const double ms = std::clamp(bufferMs, 10.0, 200.0);
    hr = out.client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                static_cast<REFERENCE_TIME>(ms * kHnsPerMs), 0, mix, nullptr);
    if (FAILED(hr)) { err = L"output init failed: " + hrMessage(hr); return hr; }
    hr = out.client->SetEventHandle(out.event);
    if (FAILED(hr)) { err = L"output event setup failed: " + hrMessage(hr); return hr; }
    out.client->GetBufferSize(&out.bufferFrames);
    REFERENCE_TIME lat = 0;
    if (SUCCEEDED(out.client->GetStreamLatency(&lat))) out.streamLatencyMs = lat / 10000.0;
    hr = out.client->GetService(kIID_IAudioRenderClient, out.render.putVoid());
    if (FAILED(hr)) { err = L"render service unavailable: " + hrMessage(hr); return hr; }
    return S_OK;
}

namespace {
inline float readSample(const BYTE* p, SampleType t)
{
    switch (t) {
    case SampleType::Float32: { float v; std::memcpy(&v, p, 4); return v; }
    case SampleType::Int16: { int16_t v; std::memcpy(&v, p, 2); return v / 32768.0f; }
    case SampleType::Int24: {
        const int32_t v = static_cast<int32_t>((static_cast<uint32_t>(p[0]) << 8) | (static_cast<uint32_t>(p[1]) << 16) |
                                               (static_cast<uint32_t>(p[2]) << 24));
        return v / 2147483648.0f;
    }
    case SampleType::Int32:
    case SampleType::Int24In32: { int32_t v; std::memcpy(&v, p, 4); return v / 2147483648.0f; }
    }
    return 0.0f;
}

inline void writeSample(BYTE* p, SampleType t, float x)
{
    x = std::clamp(x, -1.0f, 1.0f);
    switch (t) {
    case SampleType::Float32: std::memcpy(p, &x, 4); break;
    case SampleType::Int16: { const int16_t v = static_cast<int16_t>(std::lrint(x * 32767.0f)); std::memcpy(p, &v, 2); break; }
    case SampleType::Int24: {
        const int32_t v = static_cast<int32_t>(std::lrint(x * 8388607.0f));
        p[0] = static_cast<BYTE>(v & 0xFF); p[1] = static_cast<BYTE>((v >> 8) & 0xFF); p[2] = static_cast<BYTE>((v >> 16) & 0xFF);
        break;
    }
    case SampleType::Int32:
    case SampleType::Int24In32: { const int32_t v = static_cast<int32_t>(std::lrint(static_cast<double>(x) * 2147483392.0)); std::memcpy(p, &v, 4); break; }
    }
}

inline int bytesPerSample(SampleType t) { return t == SampleType::Int16 ? 2 : (t == SampleType::Int24 ? 3 : 4); }
} // namespace

void toStereo(const BYTE* src, UINT32 frames, const StreamFormat& f, float* dst)
{
    const int bps = bytesPerSample(f.type);
    const int ch = f.channels;
    constexpr float k = 0.70710678f;
    for (UINT32 i = 0; i < frames; ++i) {
        const BYTE* fr = src + static_cast<size_t>(i) * f.blockAlign;
        auto s = [&](int c) { return readSample(fr + c * bps, f.type); };
        float l, r;
        if (ch == 1) { l = r = s(0); }
        else if (ch == 2) { l = s(0); r = s(1); }
        else {
            // FL FR C LFE BL BR SL SR (LFE dropped)
            const float c = s(2) * k;
            l = s(0) + c;
            r = s(1) + c;
            if (ch >= 6) { l += k * s(4); r += k * s(5); }
            if (ch >= 8) { l += k * s(6); r += k * s(7); }
        }
        dst[2 * i] = l;
        dst[2 * i + 1] = r;
    }
}

void fromStereo(const float* src, UINT32 frames, const StreamFormat& f, BYTE* dst)
{
    const int bps = bytesPerSample(f.type);
    const int ch = f.channels;
    for (UINT32 i = 0; i < frames; ++i) {
        BYTE* fr = dst + static_cast<size_t>(i) * f.blockAlign;
        const float l = src[2 * i], r = src[2 * i + 1];
        if (ch == 1) {
            writeSample(fr, f.type, 0.5f * (l + r));
            continue;
        }
        writeSample(fr, f.type, l);
        writeSample(fr + bps, f.type, r);
        for (int c = 2; c < ch; ++c) writeSample(fr + c * bps, f.type, 0.0f);
    }
}

} // namespace vgr::win
