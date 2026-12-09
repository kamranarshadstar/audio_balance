// WASAPI stream setup (shared mode, event driven) and sample-format conversion.
#pragma once

#include "ComUtil.h"

#include <cstdint>
#include <string>

namespace vgr::win {

enum class SampleType { Float32, Int16, Int24, Int32, Int24In32 };

struct StreamFormat {
    uint32_t rate = 48000;
    uint16_t channels = 2;
    uint16_t blockAlign = 8;
    SampleType type = SampleType::Float32;
};

bool parseFormat(const WAVEFORMATEX* wf, StreamFormat& out);

struct CaptureStream {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    HANDLE event = nullptr;
    bool eventDriven = false;
    StreamFormat format;
    UINT32 bufferFrames = 0;
    std::wstring resolvedDeviceId; // empty for process-loopback sources
    void close();
    ~CaptureStream() { close(); }
};

struct RenderStream {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> render;
    HANDLE event = nullptr;
    StreamFormat format;
    UINT32 bufferFrames = 0;
    double streamLatencyMs = 0.0;
    void close();
    ~RenderStream() { close(); }
};

// sourceType: vgr_source_type. deviceId empty = default endpoint of the relevant flow.
HRESULT openCapture(IMMDeviceEnumerator* en, int sourceType, const std::wstring& deviceId, DWORD pid,
                    CaptureStream& out, std::wstring& err);
HRESULT openRender(IMMDeviceEnumerator* en, const std::wstring& deviceId, double bufferMs, RenderStream& out,
                   std::wstring& err);

bool processLoopbackSupported();

// Converts `frames` device frames to interleaved stereo float (down-mixing surround / up-mixing mono).
void toStereo(const BYTE* src, UINT32 frames, const StreamFormat& f, float* dst);
// Writes interleaved stereo float to the device format (extra channels silent, mono = average).
void fromStereo(const float* src, UINT32 frames, const StreamFormat& f, BYTE* dst);

} // namespace vgr::win
