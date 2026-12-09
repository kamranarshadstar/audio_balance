// Polyphase windowed-sinc stereo resampler with a continuously adjustable ratio.
//
// It bridges two independent hardware clocks: the capture side writes processed audio into a
// ring buffer at the capture rate, the render side pulls from it at the render rate. Besides the
// nominal ratio (e.g. 44.1 kHz -> 48 kHz, or a Bluetooth headset at 16 kHz), a small PI-controlled
// correction keeps the ring buffer fill at the requested latency so clock drift never causes
// periodic dropouts.
#pragma once

#include "RingBuffer.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace vgr {

class AdaptiveResampler {
public:
    static constexpr int kTaps = 32;      // per output sample
    static constexpr int kPhases = 256;   // table resolution (linearly interpolated)
    static constexpr int kStage = 256;    // frames staged per ring read

    // Allocates; call while the render thread is stopped.
    void prepare(double inRate, double outRate)
    {
        inRate_ = inRate;
        outRate_ = outRate;
        nominal_ = inRate / outRate;
        const double cutoff = std::min(1.0, outRate / inRate) * 0.91;
        table_.assign(static_cast<size_t>(kPhases + 1) * kTaps, 0.0f);
        const double pi = 3.14159265358979323846;
        const double beta = 8.0;
        auto bessel0 = [](double x) {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 30; ++k) {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        };
        const double i0b = bessel0(beta);
        for (int p = 0; p <= kPhases; ++p) {
            const double frac = static_cast<double>(p) / kPhases;
            double sum = 0.0;
            for (int k = 0; k < kTaps; ++k) {
                const double t = k - (kTaps / 2 - 1) - frac;
                const double x = cutoff * t;
                const double sinc = std::fabs(x) < 1e-9 ? 1.0 : std::sin(pi * x) / (pi * x);
                const double u = t / (kTaps / 2.0);
                const double win = std::fabs(u) >= 1.0 ? 0.0 : bessel0(beta * std::sqrt(1.0 - u * u)) / i0b;
                const double h = cutoff * sinc * win;
                table_[static_cast<size_t>(p) * kTaps + k] = static_cast<float>(h);
                sum += h;
            }
            for (int k = 0; k < kTaps; ++k) // unity DC gain at every phase
                table_[static_cast<size_t>(p) * kTaps + k] = static_cast<float>(table_[static_cast<size_t>(p) * kTaps + k] / sum);
        }
        hist_.assign(2 * kTaps * 2, 0.0f);
        stage_.assign(kStage * 2, 0.0f);
        reset();
    }

    void reset()
    {
        std::fill(hist_.begin(), hist_.end(), 0.0f);
        histPos_ = 0;
        frac_ = 0.0;
        stageCount_ = stagePos_ = 0;
        integ_ = 0.0;
        smoothedFill_ = -1.0;
        correction_ = 0.0;
        primed_ = false;
    }

    double nominalRatio() const { return nominal_; }
    double correction() const { return correction_; }
    bool primed() const { return primed_; }

    // Pull `frames` stereo output frames. targetFill is the desired ring latency in input frames.
    // Returns the number of underrun frames (filled with silence).
    int render(StereoRingBuffer& ring, float* out, int frames, double targetFill)
    {
        updateCorrection(ring, frames, targetFill);
        if (!primed_) {
            if (static_cast<double>(ring.available()) + (stageCount_ - stagePos_) >= targetFill) {
                primed_ = true;
            } else {
                std::fill(out, out + frames * 2, 0.0f);
                return frames;
            }
        }

        const double step = nominal_ * (1.0 + correction_);
        int underrun = 0;
        for (int i = 0; i < frames; ++i) {
            // Output sample sits between hist[kTaps/2-1] and hist[kTaps/2] at `frac_`.
            const double pf = frac_ * kPhases;
            int p = static_cast<int>(pf);
            if (p >= kPhases) p = kPhases - 1;
            const float w = static_cast<float>(pf - p);
            const float* h0 = &table_[static_cast<size_t>(p) * kTaps];
            const float* h1 = h0 + kTaps;
            const float* x = &hist_[histPos_ * 2];
            float accL = 0.0f, accR = 0.0f;
            for (int k = 0; k < kTaps; ++k) {
                const float h = h0[k] + w * (h1[k] - h0[k]);
                accL += h * x[2 * k];
                accR += h * x[2 * k + 1];
            }
            out[2 * i] = accL;
            out[2 * i + 1] = accR;

            frac_ += step;
            while (frac_ >= 1.0) {
                frac_ -= 1.0;
                float l, r;
                if (!nextInput(ring, l, r)) {
                    // Ran dry: emit silence for the rest and re-prime before resuming.
                    primed_ = false;
                    underrun = frames - i - 1;
                    std::fill(out + 2 * (i + 1), out + frames * 2, 0.0f);
                    frac_ = 0.0;
                    return underrun;
                }
                pushHist(l, r);
            }
        }
        return underrun;
    }

private:
    void updateCorrection(StereoRingBuffer& ring, int frames, double targetFill)
    {
        const double fill = static_cast<double>(ring.available()) + (stageCount_ - stagePos_);
        const double dt = frames / outRate_;
        if (smoothedFill_ < 0.0) smoothedFill_ = fill;
        const double a = 1.0 - std::exp(-dt / 0.5); // 0.5 s fill averaging (capture is bursty)
        smoothedFill_ += a * (fill - smoothedFill_);
        if (!primed_) { integ_ = 0.0; correction_ = 0.0; return; }

        // Shed excess latency instantly after a long stall (e.g. render device hiccup).
        const double excessLimit = targetFill * 3.0 + inRate_ * 0.15;
        if (fill > excessLimit) {
            const size_t drop = static_cast<size_t>(fill - targetFill);
            size_t fromStage = std::min<size_t>(drop, static_cast<size_t>(stageCount_ - stagePos_));
            stagePos_ += static_cast<int>(fromStage);
            ring.skip(drop - fromStage);
            smoothedFill_ = targetFill;
            integ_ = 0.0;
        }

        const double errSec = (smoothedFill_ - targetFill) / inRate_;
        integ_ = std::clamp(integ_ + errSec * dt, -0.05, 0.05);
        correction_ = std::clamp(0.4 * errSec + 0.08 * integ_, -0.01, 0.01);
    }

    bool nextInput(StereoRingBuffer& ring, float& l, float& r)
    {
        if (stagePos_ >= stageCount_) {
            stageCount_ = static_cast<int>(ring.read(stage_.data(), kStage));
            stagePos_ = 0;
            if (stageCount_ == 0) return false;
        }
        l = stage_[2 * stagePos_];
        r = stage_[2 * stagePos_ + 1];
        ++stagePos_;
        return true;
    }

    // History stored twice (mirror) so the kTaps window is always contiguous.
    void pushHist(float l, float r)
    {
        hist_[2 * histPos_] = l;
        hist_[2 * histPos_ + 1] = r;
        hist_[2 * (histPos_ + kTaps)] = l;
        hist_[2 * (histPos_ + kTaps) + 1] = r;
        histPos_ = (histPos_ + 1) % kTaps;
    }

    double inRate_ = 48000.0, outRate_ = 48000.0, nominal_ = 1.0;
    std::vector<float> table_, hist_, stage_;
    int histPos_ = 0;
    int stageCount_ = 0, stagePos_ = 0;
    double frac_ = 0.0, integ_ = 0.0, smoothedFill_ = -1.0, correction_ = 0.0;
    bool primed_ = false;
};

} // namespace vgr
