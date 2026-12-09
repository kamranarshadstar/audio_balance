// Look-ahead brickwall limiter.
// Gain = box-average( release( min-hold(required gain, L+1) ), L ), audio delayed by L.
// Because every hold value inside the box window already includes the peak, the smoothed gain
// at the moment the peak leaves the delay line is guaranteed <= the required gain - no overshoot,
// no clicks. A final clamp guards against float rounding.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace vgr {

class LookaheadLimiter {
public:
    void prepare(double rate, float lookaheadMs = 2.0f, float releaseMs = 80.0f)
    {
        L_ = std::max(1, static_cast<int>(rate * lookaheadMs / 1000.0));
        delayL_.assign(L_ + 1, 0.0f);
        delayR_.assign(L_ + 1, 0.0f);
        dqVal_.assign(L_ + 2, 1.0f);
        dqIdx_.assign(L_ + 2, 0);
        box_.assign(L_, 1.0f);
        releaseCoef_ = static_cast<float>(std::exp(-1.0 / (rate * releaseMs / 1000.0)));
        reset();
    }

    void reset()
    {
        std::fill(delayL_.begin(), delayL_.end(), 0.0f);
        std::fill(delayR_.begin(), delayR_.end(), 0.0f);
        std::fill(box_.begin(), box_.end(), 1.0f);
        boxSum_ = static_cast<double>(L_);
        dqHead_ = dqTail_ = 0;
        n_ = 0;
        dPos_ = 0;
        bPos_ = 0;
        rel_ = 1.0f;
        gain_ = 1.0f;
        minGainSinceRead_ = 1.0f;
    }

    int latency() const { return L_; }

    // Always runs (constant latency). When disabled the gain is forced to 1.
    inline void process(float& l, float& r, float ceiling, bool enabled)
    {
        const float peak = std::max(std::fabs(l), std::fabs(r));
        const float req = (enabled && peak > ceiling) ? ceiling / peak : 1.0f;

        // Sliding minimum over the last L+1 samples (monotonic deque in fixed arrays).
        const int cap = L_ + 2;
        while (dqTail_ != dqHead_) {
            const int last = (dqTail_ - 1 + cap) % cap;
            if (dqVal_[last] >= req) dqTail_ = last; else break;
        }
        dqVal_[dqTail_] = req;
        dqIdx_[dqTail_] = n_;
        dqTail_ = (dqTail_ + 1) % cap;
        while (dqIdx_[dqHead_] < n_ - L_) dqHead_ = (dqHead_ + 1) % cap;
        const float held = dqVal_[dqHead_];
        ++n_;

        // Instant attack, exponential release.
        rel_ = held < rel_ ? held : held + (rel_ - held) * releaseCoef_;

        // Box filter of length L.
        boxSum_ += rel_ - box_[bPos_];
        box_[bPos_] = rel_;
        if (++bPos_ >= L_) {
            bPos_ = 0;
            double s = 0.0; // periodic exact re-sum to avoid drift
            for (float v : box_) s += v;
            boxSum_ = s;
        }
        gain_ = static_cast<float>(boxSum_ / L_);

        // Delay line of L samples.
        delayL_[dPos_] = l;
        delayR_[dPos_] = r;
        int readPos = dPos_ - L_;
        if (readPos < 0) readPos += L_ + 1;
        float ol = delayL_[readPos] * gain_;
        float orr = delayR_[readPos] * gain_;
        if (++dPos_ > L_) dPos_ = 0;

        if (enabled) {
            ol = std::clamp(ol, -ceiling, ceiling);
            orr = std::clamp(orr, -ceiling, ceiling);
        }
        l = ol;
        r = orr;
        minGainSinceRead_ = std::min(minGainSinceRead_, gain_);
    }

    // Gain reduction (positive dB) seen since the last call; for metering.
    float takeGainReductionDb()
    {
        const float g = minGainSinceRead_;
        minGainSinceRead_ = 1.0f;
        return g < 0.999999f ? -20.0f * std::log10(std::max(g, 1e-6f)) : 0.0f;
    }

private:
    int L_ = 96;
    std::vector<float> delayL_, delayR_, dqVal_, box_;
    std::vector<long long> dqIdx_;
    int dqHead_ = 0, dqTail_ = 0, dPos_ = 0, bPos_ = 0;
    long long n_ = 0;
    double boxSum_ = 0.0;
    float releaseCoef_ = 0.999f, rel_ = 1.0f, gain_ = 1.0f, minGainSinceRead_ = 1.0f;
};

} // namespace vgr
