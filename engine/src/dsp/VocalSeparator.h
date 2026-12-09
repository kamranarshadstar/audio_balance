// Lightweight real-time vocal / backing estimator.
//
// Lead vocals in commercial mixes are almost always panned centre and are mostly coherent
// between L and R, while backing instruments, reverbs and stereo synths are spread out.
// Per STFT bin we compute the smoothed inter-channel similarity (Avendano & Jot)
//
//      psi = 2 |S_LR| / (S_LL + S_RR)      (1 = centred & coherent, 0 = one-sided / decorrelated)
//
// and turn it into a soft mask, further restricted to the vocal band (~150 Hz .. 8 kHz).
// The masked signal is the vocal estimate V; backing B = dry - V, so V + B reconstructs the
// (delayed) input exactly. Both channels share one complex FFT (L + iR packing).
//
// Latency: N samples (N = 512 @ 44.1/48 kHz -> 10.7 ms).
#pragma once

#include "Fft.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace vgr {

class VocalSeparator {
public:
    void prepare(double sampleRate)
    {
        rate_ = sampleRate;
        n_ = sampleRate > 100000.0 ? 2048 : (sampleRate > 60000.0 ? 1024 : 512);
        hop_ = n_ / 4;
        fifoLatency_ = n_ - hop_;
        latency_ = n_; // FIFO latency + one hop until the frame's output is read
        fft_.prepare(n_);

        window_.resize(n_);
        const double pi = 3.14159265358979323846;
        for (int i = 0; i < n_; ++i) // sqrt of periodic Hann: analysis * synthesis = Hann
            window_[i] = static_cast<float>(std::sqrt(0.5 - 0.5 * std::cos(2.0 * pi * i / n_)));

        const int bins = n_ / 2 + 1;
        band_.resize(bins);
        for (int k = 0; k < bins; ++k) {
            const double f = k * sampleRate / n_;
            double w;
            if (f < 90.0) w = 0.0;
            else if (f < 180.0) w = (f - 90.0) / 90.0;
            else if (f < 7000.0) w = 1.0;
            else if (f < 10000.0) w = 1.0 - (f - 7000.0) / 3000.0;
            else w = 0.0;
            band_[k] = static_cast<float>(w);
        }

        inL_.resize(n_); inR_.resize(n_);
        dryL_.resize(hop_); dryR_.resize(hop_);
        outVL_.resize(n_); outVR_.resize(n_);
        accL_.resize(2 * n_); accR_.resize(2 * n_);
        buf_.resize(n_);
        sll_.resize(bins); srr_.resize(bins); slr_.resize(bins); mask_.resize(bins);

        const double hopSec = hop_ / sampleRate;
        specSmooth_ = static_cast<float>(std::exp(-hopSec / 0.040)); // 40 ms cross-spectrum averaging
        reset();
    }

    void reset()
    {
        std::fill(inL_.begin(), inL_.end(), 0.0f);
        std::fill(inR_.begin(), inR_.end(), 0.0f);
        std::fill(outVL_.begin(), outVL_.end(), 0.0f);
        std::fill(outVR_.begin(), outVR_.end(), 0.0f);
        std::fill(accL_.begin(), accL_.end(), 0.0f);
        std::fill(accR_.begin(), accR_.end(), 0.0f);
        std::fill(sll_.begin(), sll_.end(), 0.0f);
        std::fill(srr_.begin(), srr_.end(), 0.0f);
        std::fill(slr_.begin(), slr_.end(), cfloat(0, 0));
        std::fill(mask_.begin(), mask_.end(), 0.0f);
        std::fill(dryL_.begin(), dryL_.end(), 0.0f);
        std::fill(dryR_.begin(), dryR_.end(), 0.0f);
        dryPos_ = 0;
        rover_ = fifoLatency_;
    }

    int latency() const { return latency_; }
    int fftSize() const { return n_; }

    // 0 = permissive (more bleed, fuller vocal) .. 1 = strict (only tightly centred content).
    void setStrength(float s) { strength_ = std::clamp(s, 0.0f, 1.0f); }

    // Test hook: force the mask to 1 everywhere (identity) to verify perfect reconstruction.
    void setForceUnityMask(bool on) { forceUnity_ = on; }

    // Processes one stereo frame. Outputs the dry input delayed by latency() and the vocal
    // estimate, both time-aligned.
    inline void process(float l, float r, float& dryL, float& dryR, float& vl, float& vr)
    {
        inL_[rover_] = l;
        inR_[rover_] = r;
        const int idx = rover_ - fifoLatency_;
        // Dry: FIFO gives N-hop of delay, a hop-long ring adds the rest.
        dryL = dryL_[dryPos_];
        dryR = dryR_[dryPos_];
        dryL_[dryPos_] = inL_[idx];
        dryR_[dryPos_] = inR_[idx];
        if (++dryPos_ >= hop_) dryPos_ = 0;
        vl = outVL_[idx];
        vr = outVR_[idx];
        if (++rover_ >= n_) {
            rover_ = fifoLatency_;
            processFrame();
        }
    }

private:
    void processFrame()
    {
        const int n = n_;
        for (int k = 0; k < n; ++k) buf_[k] = cfloat(inL_[k] * window_[k], inR_[k] * window_[k]);
        fft_.forward(buf_.data());

        const float a = specSmooth_;
        const float b = 1.0f - a;
        const float theta = 0.35f + 0.55f * strength_; // similarity needed before a bin counts as vocal
        const float invRange = 1.0f / std::max(1e-3f, 1.0f - theta);
        const int half = n / 2;

        for (int k = 0; k <= half; ++k) {
            const cfloat zk = buf_[k];
            const cfloat zn = (k == 0) ? buf_[0] : buf_[n - k];
            // Unpack L and R spectra from the packed transform.
            const cfloat L(0.5f * (zk.real() + zn.real()), 0.5f * (zk.imag() - zn.imag()));
            const cfloat R(0.5f * (zk.imag() + zn.imag()), -0.5f * (zk.real() - zn.real()));

            const float pl = L.real() * L.real() + L.imag() * L.imag();
            const float pr = R.real() * R.real() + R.imag() * R.imag();
            // L * conj(R)
            const cfloat x(L.real() * R.real() + L.imag() * R.imag(), L.imag() * R.real() - L.real() * R.imag());
            sll_[k] = a * sll_[k] + b * pl;
            srr_[k] = a * srr_[k] + b * pr;
            slr_[k] = cfloat(a * slr_[k].real() + b * x.real(), a * slr_[k].imag() + b * x.imag());

            float m = 1.0f;
            if (!forceUnity_) {
                const float denom = sll_[k] + srr_[k];
                const float psi = denom > 1e-20f ? 2.0f * std::abs(slr_[k]) / denom : 0.0f;
                float t = std::clamp((psi - theta) * invRange, 0.0f, 1.0f);
                t = t * t * (3.0f - 2.0f * t); // smoothstep
                const float target = t * band_[k];
                // Fast attack / slower release per bin to limit "musical noise".
                const float coef = target > mask_[k] ? 0.6f : 0.25f;
                mask_[k] += coef * (target - mask_[k]);
                m = mask_[k];
            }

            const cfloat vL(m * L.real(), m * L.imag());
            const cfloat vR(m * R.real(), m * R.imag());
            // Re-pack: Y = VL + i*VR (Hermitian parts give real vl and vr after the inverse).
            buf_[k] = cfloat(vL.real() - vR.imag(), vL.imag() + vR.real());
            if (k != 0 && k != half)
                buf_[n - k] = cfloat(vL.real() + vR.imag(), -vL.imag() + vR.real());
        }

        fft_.inverse(buf_.data());

        // Overlap-add. Hann^2-free scaling: sqrtHann*sqrtHann = Hann, Hann at 75% overlap sums to 2.
        const float scale = 0.5f / n;
        for (int k = 0; k < n; ++k) {
            accL_[k] += buf_[k].real() * window_[k] * scale;
            accR_[k] += buf_[k].imag() * window_[k] * scale;
        }
        for (int k = 0; k < hop_; ++k) {
            outVL_[k] = accL_[k];
            outVR_[k] = accR_[k];
        }
        std::copy(accL_.begin() + hop_, accL_.begin() + hop_ + n, accL_.begin());
        std::copy(accR_.begin() + hop_, accR_.begin() + hop_ + n, accR_.begin());
        for (int k = 0; k < fifoLatency_; ++k) {
            inL_[k] = inL_[k + hop_];
            inR_[k] = inR_[k + hop_];
        }
    }

    double rate_ = 48000.0;
    int n_ = 512, hop_ = 128, fifoLatency_ = 384, latency_ = 512, rover_ = 384, dryPos_ = 0;
    float strength_ = 0.5f;
    float specSmooth_ = 0.8f;
    bool forceUnity_ = false;
    Fft fft_;
    std::vector<float> window_, band_;
    std::vector<float> inL_, inR_, outVL_, outVR_, accL_, accR_, dryL_, dryR_;
    std::vector<cfloat> buf_;
    std::vector<float> sll_, srr_, mask_;
    std::vector<cfloat> slr_;
};

} // namespace vgr
