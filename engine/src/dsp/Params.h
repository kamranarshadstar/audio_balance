// Parameter store shared between the UI/control thread (writer) and audio threads (readers).
// Each parameter is an independent std::atomic<float>; the audio thread takes a relaxed snapshot
// once per buffer, so there are no locks on the real-time path.
#pragma once

#include "../../include/vgr/vgr_api.h"
#include "Loudness.h"

#include <algorithm>
#include <array>
#include <atomic>

namespace vgr {

struct ParamInfo {
    float minValue, maxValue, defaultValue;
};

inline const ParamInfo& paramInfo(int id)
{
    static const ParamInfo table[VGR_PARAM_COUNT] = {
        /* VGR_P_MODE            */ {0.0f, 1.0f, 0.0f},
        /* VGR_P_TARGET_LUFS     */ {-40.0f, -6.0f, -18.0f},
        /* VGR_P_REL_OFFSET_DB   */ {-12.0f, 12.0f, 3.0f},
        /* VGR_P_MAX_BOOST_DB    */ {0.0f, 24.0f, 6.0f},
        /* VGR_P_MAX_CUT_DB      */ {0.0f, 24.0f, 9.0f},
        /* VGR_P_SPEED_DB_S      */ {0.5f, 60.0f, 6.0f},
        /* VGR_P_WINDOW_MS       */ {50.0f, 3000.0f, 400.0f},
        /* VGR_P_GATE_LUFS       */ {-90.0f, -20.0f, -50.0f},
        /* VGR_P_TOLERANCE_DB    */ {0.0f, 3.0f, 0.5f},
        /* VGR_P_SEPARATION      */ {0.0f, 1.0f, 0.5f},
        /* VGR_P_LOOKAHEAD_MS    */ {0.0f, 50.0f, 10.0f},
        /* VGR_P_LIMITER_ON      */ {0.0f, 1.0f, 1.0f},
        /* VGR_P_LIMITER_CEIL_DB */ {-12.0f, 0.0f, -1.0f},
        /* VGR_P_OUTPUT_GAIN_DB  */ {-24.0f, 12.0f, 0.0f},
        /* VGR_P_BYPASS          */ {0.0f, 1.0f, 0.0f},
        /* VGR_P_MUTE            */ {0.0f, 1.0f, 0.0f},
        /* VGR_P_TEST_TONE       */ {0.0f, 1.0f, 0.0f},
        /* VGR_P_BUFFER_MS       */ {5.0f, 500.0f, 30.0f},
        /* VGR_P_MUTE_ORIGINAL   */ {0.0f, 1.0f, 1.0f},
    };
    return table[std::clamp(id, 0, VGR_PARAM_COUNT - 1)];
}

class Params {
public:
    Params()
    {
        for (int i = 0; i < VGR_PARAM_COUNT; ++i) values_[i].store(paramInfo(i).defaultValue);
    }

    void set(int id, float v)
    {
        if (id < 0 || id >= VGR_PARAM_COUNT) return;
        const ParamInfo& info = paramInfo(id);
        if (!isFiniteBits(v)) v = info.defaultValue; // NaN/Inf guard
        values_[id].store(std::clamp(v, info.minValue, info.maxValue), std::memory_order_relaxed);
    }

    float get(int id) const
    {
        if (id < 0 || id >= VGR_PARAM_COUNT) return 0.0f;
        return values_[id].load(std::memory_order_relaxed);
    }

    void snapshot(std::array<float, VGR_PARAM_COUNT>& out) const
    {
        for (int i = 0; i < VGR_PARAM_COUNT; ++i) out[i] = values_[i].load(std::memory_order_relaxed);
    }

private:
    std::array<std::atomic<float>, VGR_PARAM_COUNT> values_;
};

// Meter values written by the audio thread (relaxed atomics) and polled by the UI.
struct Meters {
    std::atomic<float> inPeakDb{-120.0f};
    std::atomic<float> inLufs{-120.0f};
    std::atomic<float> vocalLufs{-120.0f};
    std::atomic<float> backingLufs{-120.0f};
    std::atomic<float> outPeakDb{-120.0f};
    std::atomic<float> outLufs{-120.0f};
    std::atomic<float> gainDb{0.0f};
    std::atomic<float> limiterGrDb{0.0f};
    std::atomic<int> vocalActive{0};
};

} // namespace vgr
