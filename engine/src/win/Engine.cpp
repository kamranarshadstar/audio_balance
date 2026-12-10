#include "Engine.h"

#include "Devices.h"

#include <avrt.h>
#include <xmmintrin.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace vgr::win {

// ---- Device notifications ------------------------------------------------------------------------
class NotificationClient final : public IMMNotificationClient {
public:
    explicit NotificationClient(Engine* e) : engine_(e) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        if (sameGuid(riid, kIID_IUnknown) || sameGuid(riid, kIID_IMMNotificationClient)) {
            *ppv = static_cast<IMMNotificationClient*>(this);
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

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { engine_->onDeviceEvent(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { engine_->onDeviceEvent(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { engine_->onDeviceEvent(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { engine_->onDeviceEvent(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    LONG ref_ = 1;
    Engine* engine_;
};

namespace {

// Runs `fn` on a temporary MTA thread so callers (e.g. the WPF STA UI thread) never have to care
// about their own COM apartment.
template <class Fn>
void runInMta(Fn&& fn)
{
    std::thread t([&] {
        CoInit com;
        ComPtr<IMMDeviceEnumerator> en;
        if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, en.putVoid())))
            fn(en.get());
    });
    t.join();
}

struct RealtimeThreadScope {
    HANDLE task = nullptr;
    unsigned int csr = 0;
    RealtimeThreadScope()
    {
        DWORD idx = 0;
        task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &idx);
        if (!task) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        csr = _mm_getcsr();
        _mm_setcsr(csr | 0x8040); // flush-to-zero + denormals-are-zero: no denormal CPU spikes
    }
    ~RealtimeThreadScope()
    {
        _mm_setcsr(csr);
        if (task) AvRevertMmThreadCharacteristics(task);
    }
};

} // namespace

// ---- Engine -------------------------------------------------------------------------------------
Engine::Engine()
{
    wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    stopAudioEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

Engine::~Engine()
{
    stop();
    if (wakeEvent_) CloseHandle(wakeEvent_);
    if (stopAudioEvent_) CloseHandle(stopAudioEvent_);
}

int32_t Engine::enumDevices(int32_t flow, vgr_device_info* out, int32_t max)
{
    std::vector<DeviceEntry> list;
    runInMta([&](IMMDeviceEnumerator* en) { list = listDevices(en, flow == VGR_FLOW_CAPTURE ? eCapture : eRender); });
    int32_t n = 0;
    for (const auto& d : list) {
        if (n >= max) break;
        vgr_device_info& o = out[n++];
        copyStr(o.id, VGR_STR_LEN, d.id);
        copyStr(o.name, VGR_STR_LEN, d.name);
        o.is_default = d.isDefault ? 1 : 0;
        o.is_bluetooth = d.isBluetooth ? 1 : 0;
    }
    return n;
}

int32_t Engine::enumProcesses(vgr_process_info* out, int32_t max)
{
    std::vector<ProcessEntry> list;
    runInMta([&](IMMDeviceEnumerator* en) { list = listAudioProcesses(en); });
    int32_t n = 0;
    for (const auto& p : list) {
        if (n >= max) break;
        vgr_process_info& o = out[n++];
        o.pid = p.pid;
        o.active = p.active ? 1 : 0;
        copyStr(o.name, VGR_STR_LEN, p.name);
    }
    return n;
}

int32_t Engine::setSource(int32_t type, const wchar_t* deviceId, uint32_t pid)
{
    if (type < VGR_SRC_RENDER_LOOPBACK || type > VGR_SRC_SYSTEM_EXCLUDE_SELF) return -1;
    {
        std::lock_guard<std::mutex> lock(cfgMutex_);
        cfg_.sourceType = type;
        cfg_.sourceId = deviceId ? deviceId : L"";
        cfg_.pid = pid;
    }
    cfgDirty_ = true;
    SetEvent(wakeEvent_);
    return 0;
}

int32_t Engine::setOutput(const wchar_t* deviceId)
{
    {
        std::lock_guard<std::mutex> lock(cfgMutex_);
        cfg_.outputId = deviceId ? deviceId : L"";
    }
    cfgDirty_ = true;
    SetEvent(wakeEvent_);
    return 0;
}

int32_t Engine::start()
{
    if (running_.exchange(true)) return 0;
    quit_ = false;
    cfgDirty_ = true;
    state_ = VGR_STATE_STARTING;
    setMessage(L"Starting...");
    supervisor_ = std::thread([this] { supervisorLoop(); });
    return 0;
}

void Engine::stop()
{
    if (!running_.exchange(false)) return;
    quit_ = true;
    SetEvent(wakeEvent_);
    if (supervisor_.joinable()) supervisor_.join();
    state_ = VGR_STATE_STOPPED;
    setMessage(L"Stopped");
}

void Engine::onDeviceEvent()
{
    deviceVersion_.fetch_add(1);
    SetEvent(wakeEvent_);
}

void Engine::setMessage(const std::wstring& msg)
{
    std::lock_guard<std::mutex> lock(msgMutex_);
    message_ = msg;
}

void Engine::reportThreadError(HRESULT hr)
{
    long expected = 0;
    threadError_.compare_exchange_strong(expected, static_cast<long>(hr));
    SetEvent(wakeEvent_);
}

void Engine::getStatus(vgr_status* out)
{
    if (!out) return;
    Meters& m = processor_.meters();
    out->state = state_.load();
    out->using_fallback_output = usingFallback_.load();
    out->vocal_active = m.vocalActive.load(std::memory_order_relaxed);
    out->in_peak_db = m.inPeakDb.load(std::memory_order_relaxed);
    out->in_lufs = m.inLufs.load(std::memory_order_relaxed);
    out->vocal_lufs = m.vocalLufs.load(std::memory_order_relaxed);
    out->backing_lufs = m.backingLufs.load(std::memory_order_relaxed);
    out->out_peak_db = m.outPeakDb.load(std::memory_order_relaxed);
    out->out_lufs = m.outLufs.load(std::memory_order_relaxed);
    out->gain_db = m.gainDb.load(std::memory_order_relaxed);
    out->limiter_gr_db = m.limiterGrDb.load(std::memory_order_relaxed);
    const bool live = state_.load() == VGR_STATE_RUNNING;
    const double rate = statusRate_.load();
    if (live && rate > 0) {
        // Recompute so look-ahead / buffer slider changes show immediately.
        const double procMs = 1000.0 * baseLatencyFrames_.load() / rate + params_.get(VGR_P_LOOKAHEAD_MS);
        out->latency_ms = static_cast<float>(procMs + params_.get(VGR_P_BUFFER_MS) + latencyMs_.load());
    } else {
        out->latency_ms = 0.0f;
    }
    out->capture_rate = captureRate_.load();
    out->render_rate = renderRate_.load();
    out->underruns = underruns_.load();
    out->overruns = overruns_.load();
    out->restarts = restarts_.load();
    out->device_list_version = deviceVersion_.load();
    std::lock_guard<std::mutex> lock(msgMutex_);
    copyStr(out->message, VGR_STR_LEN, message_);
    copyStr(out->output_name, VGR_STR_LEN, outputName_);
    out->muted_sessions = mutedSessions_.load();
}

// ---- Supervisor -----------------------------------------------------------------------------------
void Engine::supervisorLoop()
{
    CoInit com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, en.putVoid()))) {
        state_ = VGR_STATE_ERROR;
        setMessage(L"Windows audio is unavailable (MMDeviceEnumerator)");
        return;
    }
    SessionMuter::recoverFromPreviousRun(en.get()); // undo mutes left by a crashed earlier run
    notifier_ = new NotificationClient(this);
    en->RegisterEndpointNotificationCallback(notifier_);

    using clock = std::chrono::steady_clock;
    auto nextRetry = clock::now();
    auto nextPreferredCheck = clock::now();
    auto nextMuteUpdate = clock::now();
    uint32_t seenWatchVersion = deviceVersion_.load();
    muter_.watch(en.get(), wakeEvent_);
    uint32_t seenDeviceVersion = deviceVersion_.load();
    bool needOpen = true;

    while (!quit_) {
        bool restart = false;
        if (cfgDirty_.exchange(false)) restart = true;
        if (streamsOpen_ && threadError_.load() != 0) {
            const HRESULT hr = static_cast<HRESULT>(threadError_.load());
            setMessage(L"Audio interrupted (" + hrMessage(hr) + L"), reconnecting...");
            restart = true;
        }
        const uint32_t dv = deviceVersion_.load();
        if (dv != seenDeviceVersion) {
            seenDeviceVersion = dv;
            if (streamsOpen_ && needsRestartForDefaults(en.get())) restart = true;
            if (!streamsOpen_) nextRetry = clock::now(); // a device appeared: try right away
        }
        if (streamsOpen_ && usingFallback_.load() && clock::now() >= nextPreferredCheck) {
            nextPreferredCheck = clock::now() + std::chrono::seconds(2);
            if (deviceIsActive(en.get(), preferredOutputId_)) restart = true; // e.g. Bluetooth headset came back
        }

        if (restart && streamsOpen_) {
            closeStreams();
            restarts_.fetch_add(1);
            needOpen = true;
            nextRetry = clock::now();
        }
        if (restart) needOpen = true;

        if (needOpen && clock::now() >= nextRetry) {
            std::wstring err;
            if (openStreams(en.get(), err)) {
                needOpen = false;
                state_ = VGR_STATE_RUNNING;
                setMessage(usingFallback_.load() ? L"Running (selected output unavailable - using default device)"
                                                 : L"Running");
            } else {
                closeStreams();
                state_ = VGR_STATE_WAITING_DEVICE;
                setMessage(err + L" - retrying...");
                nextRetry = clock::now() + std::chrono::seconds(1);
            }
        }
        if (dv != seenWatchVersion) { // devices changed: watch new endpoints for new app sessions
            seenWatchVersion = dv;
            muter_.watch(en.get(), wakeEvent_);
        }
        if (clock::now() >= nextMuteUpdate) {
            nextMuteUpdate = clock::now() + std::chrono::milliseconds(200);
            updateMuting(en.get());
        }
        WaitForSingleObject(wakeEvent_, 250);
    }

    compStartQpc_ = UINT64_MAX;
    muter_.configure(en.get(), SessionMuter::Target::None, 0); // give every app its own sound back
    muter_.unwatch();
    mutedSessions_ = 0;
    closeStreams();
    en->UnregisterEndpointNotificationCallback(notifier_);
    notifier_->Release();
    notifier_ = nullptr;
}

namespace {
uint64_t qpcNow100ns()
{
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return static_cast<uint64_t>((c.QuadPart / f.QuadPart) * 10000000ULL + (c.QuadPart % f.QuadPart) * 10000000ULL / f.QuadPart);
}
} // namespace

void Engine::updateMuting(IMMDeviceEnumerator* en)
{
    // Silence the originals only while VocalRider is (or is about to be, during a quick reconnect)
    // playing the processed version. If the output has been unavailable for a few seconds, give
    // the apps their own sound back so the user is never left in silence.
    const int st = state_.load();
    if (st == VGR_STATE_WAITING_DEVICE || st == VGR_STATE_ERROR) {
        if (waitingSince_ == std::chrono::steady_clock::time_point{}) waitingSince_ = std::chrono::steady_clock::now();
    } else {
        waitingSince_ = {};
    }
    const bool outputLost = waitingSince_ != std::chrono::steady_clock::time_point{} &&
                            std::chrono::steady_clock::now() - waitingSince_ > std::chrono::seconds(3);

    SessionMuter::Target target = SessionMuter::Target::None;
    DWORD pid = 0;
    if (!outputLost && params_.get(VGR_P_MUTE_ORIGINAL) >= 0.5f) {
        std::lock_guard<std::mutex> lock(cfgMutex_);
        if (cfg_.sourceType == VGR_SRC_PROCESS && cfg_.pid != 0) {
            target = SessionMuter::Target::ProcessTree;
            pid = cfg_.pid;
        } else if (cfg_.sourceType == VGR_SRC_SYSTEM_EXCLUDE_SELF) {
            target = SessionMuter::Target::EverythingExceptSelf;
        }
    }
    if (target != muter_.target()) compStartQpc_ = UINT64_MAX; // compensation off before levels come back
    muter_.configure(en, target, pid);
    muter_.update(en);
    const int n = muter_.attenuatedCount();
    if (n == 0) {
        compStartQpc_ = UINT64_MAX;
    } else if (compStartQpc_.load() == UINT64_MAX) {
        // Level changes reach the capture ~40 ms after the call (measured); start compensating
        // 150 ms later. Until then attenuated audio passes at unity gain: a brief dip, never a burst.
        compStartQpc_ = qpcNow100ns() + 150ULL * 10000ULL;
    }
    mutedSessions_ = n;
}

bool Engine::needsRestartForDefaults(IMMDeviceEnumerator* en)
{
    if (outputIsDefault_ && defaultDeviceId(en, eRender) != openedOutputId_) return true;
    if (sourceIsDefault_) {
        Config c;
        {
            std::lock_guard<std::mutex> lock(cfgMutex_);
            c = cfg_;
        }
        const EDataFlow flow = c.sourceType == VGR_SRC_CAPTURE_DEVICE ? eCapture : eRender;
        if (defaultDeviceId(en, flow) != openedSourceId_) return true;
    }
    // Opened devices that disappeared are reported by the audio threads (DEVICE_INVALIDATED),
    // but check explicitly too: a sleeping Bluetooth device may simply stop producing events.
    if (!openedOutputId_.empty() && !deviceIsActive(en, openedOutputId_)) return true;
    if (!openedSourceId_.empty() && !deviceIsActive(en, openedSourceId_)) return true;
    return false;
}

bool Engine::openStreams(IMMDeviceEnumerator* en, std::wstring& err)
{
    Config c;
    {
        std::lock_guard<std::mutex> lock(cfgMutex_);
        c = cfg_;
    }
    threadError_ = 0;

    // Resolve the output, falling back to the default device if the chosen one is missing.
    preferredOutputId_ = c.outputId;
    std::wstring outId = c.outputId;
    usingFallback_ = 0;
    if (!outId.empty() && !deviceIsActive(en, outId)) {
        outId.clear();
        usingFallback_ = 1;
    }
    outputIsDefault_ = outId.empty();
    const std::wstring resolvedOut = outId.empty() ? defaultDeviceId(en, eRender) : outId;
    if (resolvedOut.empty()) { err = L"No playback device available"; return false; }

    // Refuse a feedback loop: capturing a device's loopback while playing into that same device.
    if (c.sourceType == VGR_SRC_RENDER_LOOPBACK) {
        const std::wstring srcResolved = c.sourceId.empty() ? defaultDeviceId(en, eRender) : c.sourceId;
        if (srcResolved == resolvedOut) {
            err = L"Source and output are the same device (feedback loop). Route the source to a virtual cable or pick another output";
            return false;
        }
    }

    const double bufferMs = params_.get(VGR_P_BUFFER_MS);
    if (FAILED(openCapture(en, c.sourceType, c.sourceId, c.pid, cap_, err))) return false;
    if (FAILED(openRender(en, resolvedOut, std::max(20.0, bufferMs), ren_, err))) return false;
    openedSourceId_ = cap_.resolvedDeviceId;
    openedOutputId_ = resolvedOut;
    sourceIsDefault_ = c.sourceId.empty() &&
                       (c.sourceType == VGR_SRC_RENDER_LOOPBACK || c.sourceType == VGR_SRC_CAPTURE_DEVICE);

    // Allocate everything the real-time threads will touch, before they start.
    const double inRate = cap_.format.rate;
    const double outRate = ren_.format.rate;
    if (inRate != preparedRate_) {
        processor_.prepare(inRate); // also resets DSP state; same-rate restarts keep the fader position
        preparedRate_ = inRate;
    } else {
        processor_.flushAudio();
    }
    baseLatencyFrames_ = processor_.latencyFrames(0.0f);
    statusRate_ = inRate;
    ring_.prepare(static_cast<size_t>(inRate * 1.0) + 4096);
    resampler_.prepare(inRate, outRate);
    capIn_.assign(static_cast<size_t>(cap_.bufferFrames) * 2 + 4096, 0.0f);
    capOut_.assign(capIn_.size(), 0.0f);
    renBuf_.assign(static_cast<size_t>(ren_.bufferFrames) * 2 + 64, 0.0f);
    captureRate_ = cap_.format.rate;
    renderRate_ = ren_.format.rate;
    latencyMs_ = static_cast<float>(ren_.streamLatencyMs + 1000.0 * ren_.bufferFrames / outRate * 0.5 +
                                    1000.0 * cap_.bufferFrames / inRate * 0.5);
    {
        std::lock_guard<std::mutex> lock(msgMutex_);
        outputName_ = deviceName(en, resolvedOut);
    }

    ResetEvent(stopAudioEvent_);
    // Pre-roll the render buffer with silence so the first period never glitches.
    BYTE* data = nullptr;
    if (SUCCEEDED(ren_.render->GetBuffer(ren_.bufferFrames, &data)))
        ren_.render->ReleaseBuffer(ren_.bufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
    HRESULT hr = ren_.client->Start();
    if (FAILED(hr)) { err = L"output start failed: " + hrMessage(hr); return false; }
    hr = cap_.client->Start();
    if (FAILED(hr)) { err = L"source start failed: " + hrMessage(hr); ren_.client->Stop(); return false; }

    renderThread_ = std::thread([this] { renderLoop(); });
    captureThread_ = std::thread([this] { captureLoop(); });
    streamsOpen_ = true;
    return true;
}

void Engine::closeStreams()
{
    SetEvent(stopAudioEvent_);
    if (captureThread_.joinable()) captureThread_.join();
    if (renderThread_.joinable()) renderThread_.join();
    cap_.close();
    ren_.close();
    streamsOpen_ = false;
    openedSourceId_.clear();
    openedOutputId_.clear();
}

// ---- Real-time threads ------------------------------------------------------------------------------
void Engine::captureLoop()
{
    CoInit com;
    RealtimeThreadScope rt;
    std::array<float, VGR_PARAM_COUNT> snap;
    const HANDLE waits[2] = {stopAudioEvent_, cap_.event};
    const DWORD timeout = cap_.eventDriven ? 100 : 5;
    const UINT32 maxFrames = static_cast<UINT32>(capIn_.size() / 2);

    for (;;) {
        const DWORD w = WaitForMultipleObjects(cap_.eventDriven ? 2 : 1, waits, FALSE, timeout);
        if (w == WAIT_OBJECT_0) break;

        UINT32 packet = 0;
        HRESULT hr = cap_.capture->GetNextPacketSize(&packet);
        if (FAILED(hr)) { reportThreadError(hr); break; }
        while (packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 qpc = 0;
            hr = cap_.capture->GetBuffer(&data, &frames, &flags, nullptr, &qpc);
            if (FAILED(hr)) { reportThreadError(hr); return; }
            params_.snapshot(snap);
            if (qpc == 0) qpc = qpcNow100ns();
            const bool compensate = qpc >= compStartQpc_.load(std::memory_order_acquire);
            constexpr float kComp = 1.0f / SessionMuter::kAttenuation;
            UINT32 done = 0;
            while (done < frames) {
                const UINT32 n = std::min(frames - done, maxFrames);
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
                    std::fill(capIn_.begin(), capIn_.begin() + n * 2, 0.0f);
                else
                    toStereo(data + static_cast<size_t>(done) * cap_.format.blockAlign, n, cap_.format, capIn_.data());
                if (compensate) {
                    // Undo the -100 dB we applied in the volume mixer. Anything that would exceed
                    // +12 dBFS after compensation was not attenuated yet (an app just turned
                    // itself back up, or a brand-new session): drop it instead of blasting it.
                    float peak = 0.0f;
                    for (UINT32 i = 0; i < 2 * n; ++i) peak = std::max(peak, std::fabs(capIn_[i]));
                    if (peak * kComp > 4.0f) {
                        std::fill(capIn_.begin(), capIn_.begin() + 2 * n, 0.0f);
                        guardHits_.fetch_add(1, std::memory_order_relaxed);
                    } else {
                        for (UINT32 i = 0; i < 2 * n; ++i) capIn_[i] *= kComp;
                    }
                }
                processor_.process(capIn_.data(), capOut_.data(), static_cast<int>(n), snap);
                if (ring_.write(capOut_.data(), n) < n) overruns_.fetch_add(1, std::memory_order_relaxed);
                done += n;
            }
            hr = cap_.capture->ReleaseBuffer(frames);
            if (FAILED(hr)) { reportThreadError(hr); return; }
            hr = cap_.capture->GetNextPacketSize(&packet);
            if (FAILED(hr)) { reportThreadError(hr); return; }
        }
    }
}

void Engine::renderLoop()
{
    CoInit com;
    RealtimeThreadScope rt;
    const HANDLE waits[2] = {stopAudioEvent_, ren_.event};
    const double inRate = cap_.format.rate;
    const double outRate = ren_.format.rate;
    const UINT32 maxFrames = static_cast<UINT32>(renBuf_.size() / 2);
    double tonePhase = 0.0;
    double toneTime = 0.0;
    const double toneInc = 2.0 * 3.14159265358979323846 * 440.0 / outRate;
    int silentWakeups = 0;

    for (;;) {
        const DWORD w = WaitForMultipleObjects(2, waits, FALSE, 200);
        if (w == WAIT_OBJECT_0) break;
        if (w == WAIT_TIMEOUT) {
            // A healthy shared-mode stream signals every period. Two seconds of silence from the
            // device (Bluetooth sleep, driver hang) means it is gone: let the supervisor reopen it.
            if (++silentWakeups >= 10) { reportThreadError(AUDCLNT_E_DEVICE_INVALIDATED); break; }
            continue;
        }
        silentWakeups = 0;

        UINT32 padding = 0;
        HRESULT hr = ren_.client->GetCurrentPadding(&padding);
        if (FAILED(hr)) { reportThreadError(hr); break; }
        UINT32 avail = ren_.bufferFrames - padding;
        if (avail == 0) continue;
        avail = std::min(avail, maxFrames);
        BYTE* data = nullptr;
        hr = ren_.render->GetBuffer(avail, &data);
        if (FAILED(hr)) { reportThreadError(hr); break; }

        const double targetFill = params_.get(VGR_P_BUFFER_MS) * 0.001 * inRate;
        const bool wasPrimed = resampler_.primed();
        const int missing = resampler_.render(ring_, renBuf_.data(), static_cast<int>(avail), targetFill);
        if (missing > 0 && wasPrimed) underruns_.fetch_add(1, std::memory_order_relaxed);

        if (params_.get(VGR_P_TEST_TONE) >= 0.5f) {
            // 440 Hz at -20 dBFS, alternating left / right every second: checks routing and channels.
            for (UINT32 i = 0; i < avail; ++i) {
                const float s = 0.1f * static_cast<float>(std::sin(tonePhase));
                tonePhase += toneInc;
                if (tonePhase > 6.283185307179586) tonePhase -= 6.283185307179586;
                const bool left = std::fmod(toneTime, 2.0) < 1.0;
                toneTime += 1.0 / outRate;
                renBuf_[2 * i] += left ? s : 0.0f;
                renBuf_[2 * i + 1] += left ? 0.0f : s;
            }
        }

        fromStereo(renBuf_.data(), avail, ren_.format, data);
        hr = ren_.render->ReleaseBuffer(avail, 0);
        if (FAILED(hr)) { reportThreadError(hr); break; }
    }
}

} // namespace vgr::win
