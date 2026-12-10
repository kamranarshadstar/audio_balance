// Engine: owns the WASAPI streams, the two real-time threads and a supervisor thread that
// (re)opens devices, follows default-device changes and recovers from Bluetooth disconnects,
// sleeps and sample-rate switches.
//
//   capture thread (MMCSS "Pro Audio"):  WASAPI capture -> toStereo -> Processor -> ring.write
//   render thread  (MMCSS "Pro Audio"):  ring -> AdaptiveResampler -> test tone -> WASAPI render
//   supervisor thread (normal priority): open/close/restart, device notifications, status text
//
// The real-time threads never lock, allocate or do I/O. Configuration changes from the UI are
// stored under a mutex that only the supervisor reads, followed by a wake-up event.
#pragma once

#include "../dsp/AdaptiveResampler.h"
#include "../dsp/Params.h"
#include "../dsp/Processor.h"
#include "../dsp/RingBuffer.h"
#include "ComUtil.h"
#include "SessionMuter.h"
#include "Streams.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vgr::win {

class NotificationClient;

class Engine {
public:
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    int32_t enumDevices(int32_t flow, vgr_device_info* out, int32_t max);
    int32_t enumProcesses(vgr_process_info* out, int32_t max);
    int32_t setSource(int32_t type, const wchar_t* deviceId, uint32_t pid);
    int32_t setOutput(const wchar_t* deviceId);
    int32_t start();
    void stop();
    Params& params() { return params_; }
    void getStatus(vgr_status* out);

    // Called from the device-notification client (any thread, must not block).
    void onDeviceEvent();

private:
    struct Config {
        int sourceType = VGR_SRC_RENDER_LOOPBACK;
        std::wstring sourceId;
        DWORD pid = 0;
        std::wstring outputId;
    };

    void supervisorLoop();
    bool openStreams(IMMDeviceEnumerator* en, std::wstring& err);
    void closeStreams();
    bool needsRestartForDefaults(IMMDeviceEnumerator* en);
    void captureLoop();
    void renderLoop();
    void reportThreadError(HRESULT hr);
    void setMessage(const std::wstring& msg);

    Params params_;
    Processor processor_;
    StereoRingBuffer ring_;
    AdaptiveResampler resampler_;

    std::mutex cfgMutex_;
    Config cfg_;
    std::atomic<bool> cfgDirty_{false};

    std::mutex msgMutex_;
    std::wstring message_ = L"Stopped";
    std::wstring outputName_;

    std::thread supervisor_;
    std::thread captureThread_, renderThread_;
    HANDLE wakeEvent_ = nullptr;
    HANDLE stopAudioEvent_ = nullptr;
    std::atomic<bool> quit_{false};
    std::atomic<bool> running_{false};

    // Streams: touched by the supervisor only while the audio threads are stopped.
    CaptureStream cap_;
    RenderStream ren_;
    bool streamsOpen_ = false;
    std::wstring openedSourceId_, openedOutputId_;
    bool sourceIsDefault_ = false, outputIsDefault_ = false;
    std::wstring preferredOutputId_;
    std::vector<float> capIn_, capOut_, renBuf_;
    double preparedRate_ = 0.0;                 // supervisor-only
    std::atomic<double> statusRate_{0.0};       // for getStatus (UI thread)
    std::atomic<int> baseLatencyFrames_{0};

    std::atomic<int> state_{VGR_STATE_STOPPED};
    std::atomic<int> usingFallback_{0};
    std::atomic<long> threadError_{0};
    std::atomic<uint32_t> underruns_{0}, overruns_{0}, restarts_{0}, deviceVersion_{0};
    std::atomic<uint32_t> captureRate_{0}, renderRate_{0};
    std::atomic<float> latencyMs_{0.0f};

    NotificationClient* notifier_ = nullptr;
    SessionMuter muter_;                        // supervisor-only
    std::atomic<int> mutedSessions_{0};
    // Capture packets stamped at/after this time (100 ns QPC units) are multiplied by
    // 1/SessionMuter::kAttenuation. UINT64_MAX = compensation off.
    std::atomic<uint64_t> compStartQpc_{UINT64_MAX};
    std::atomic<uint32_t> guardHits_{0};
    std::chrono::steady_clock::time_point waitingSince_{};
    void updateMuting(IMMDeviceEnumerator* en);
};

} // namespace vgr::win
