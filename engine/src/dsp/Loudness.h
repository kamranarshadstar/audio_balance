// ITU-R BS.1770 K-weighting and a sliding-window (momentary-style) loudness estimator.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace vgr {

// NaN/Inf test on the bit pattern: immune to fast-math compilers optimising `x != x` away.
inline bool isFiniteBits(float x)
{
    uint32_t u;
    std::memcpy(&u, &x, sizeof u);
    return (u & 0x7F800000u) != 0x7F800000u;
}

constexpr float kSilenceDb = -120.0f;

inline float powerToLufs(double meanSquare)
{
    if (meanSquare <= 1e-12) return kSilenceDb;
    return static_cast<float>(-0.691 + 10.0 * std::log10(meanSquare));
}

inline float linToDb(float x) { return x > 1e-6f ? 20.0f * std::log10(x) : kSilenceDb; }
inline float dbToLin(float db) { return std::pow(10.0f, db / 20.0f); }

// Transposed direct form II biquad in double precision (stable for low-frequency HPF).
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    inline double process(double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() { z1 = z2 = 0; }
};

// Two-stage K-weighting filter (pre-filter shelf + RLB high-pass), valid at any sample rate.
class KWeighting {
public:
    void prepare(double rate)
    {
        const double pi = 3.14159265358979323846;
        {   // high shelf
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan(pi * f0 / rate);
            const double Vh = std::pow(10.0, G / 20.0);
            const double Vb = std::pow(Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf_.b0 = (Vh + Vb * K / Q + K * K) / a0;
            shelf_.b1 = 2.0 * (K * K - Vh) / a0;
            shelf_.b2 = (Vh - Vb * K / Q + K * K) / a0;
            shelf_.a1 = 2.0 * (K * K - 1.0) / a0;
            shelf_.a2 = (1.0 - K / Q + K * K) / a0;
        }
        {   // high pass
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan(pi * f0 / rate);
            const double a0 = 1.0 + K / Q + K * K;
            hp_.b0 = 1.0; hp_.b1 = -2.0; hp_.b2 = 1.0;
            hp_.a1 = 2.0 * (K * K - 1.0) / a0;
            hp_.a2 = (1.0 - K / Q + K * K) / a0;
        }
        reset();
    }
    void reset() { shelf_.reset(); hp_.reset(); }
    inline double process(double x) { return hp_.process(shelf_.process(x)); }

private:
    Biquad shelf_, hp_;
};

// Sliding loudness window built from fixed-length blocks (e.g. 10 ms). Block powers are
// summed across channels (BS.1770 channel weights of 1.0 for L/R).
class SlidingLoudness {
public:
    static constexpr int kMaxBlocks = 300; // 3 s at 10 ms blocks

    void prepare() { blocks_.assign(kMaxBlocks, 0.0); reset(); }
    void reset()
    {
        std::fill(blocks_.begin(), blocks_.end(), 0.0);
        pos_ = 0;
        filled_ = 0;
    }

    void push(double blockMeanSquare)
    {
        blocks_[pos_] = blockMeanSquare;
        pos_ = (pos_ + 1) % kMaxBlocks;
        filled_ = std::min(filled_ + 1, kMaxBlocks);
    }

    // Mean square over the most recent `windowBlocks` blocks (re-summed: <= 300 adds per block).
    double meanSquare(int windowBlocks) const
    {
        const int n = std::max(1, std::min({windowBlocks, filled_, kMaxBlocks}));
        if (filled_ == 0) return 0.0;
        double sum = 0.0;
        int idx = pos_;
        for (int i = 0; i < n; ++i) {
            idx = (idx - 1 + kMaxBlocks) % kMaxBlocks;
            sum += blocks_[idx];
        }
        return sum / n;
    }

    float lufs(int windowBlocks) const { return powerToLufs(meanSquare(windowBlocks)); }

private:
    std::vector<double> blocks_;
    int pos_ = 0;
    int filled_ = 0;
};

} // namespace vgr
