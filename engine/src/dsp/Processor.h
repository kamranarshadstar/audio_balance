// The complete VocalRider DSP chain for one stereo stream. Real-time safe after prepare().
//
//   in -> VocalSeparator -> (dry D, vocal V, backing B = D - V)
//            |                       |
//            |  K-weighted 10 ms blocks -> sliding loudness -> GainRider (fader)
//            v                                                     |
//        look-ahead delay ---------------------> apply gain <-------+
//                                                   |
//          Static mode:   y = g * D                 |
//          Relative mode: y = B + g * V   (only the vocal is ridden against the music)
//                                                   v
//                       output gain -> bypass x-fade -> look-ahead limiter -> mute ramp -> out
#pragma once

#include "GainRider.h"
#include "Limiter.h"
#include "Loudness.h"
#include "Params.h"
#include "VocalSeparator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace vgr {

class Processor {
public:
    static constexpr float kMaxLookaheadMs = 50.0f;

    // Allocates. Call with audio threads stopped.
    void prepare(double sampleRate)
    {
        rate_ = sampleRate;
        sep_.prepare(sampleRate);
        blockSize_ = std::max(1, static_cast<int>(sampleRate / 100.0)); // 10 ms detector blocks
        rider_.prepare(static_cast<double>(blockSize_) / sampleRate);
        limiter_.prepare(sampleRate, 2.0f, 80.0f);
        for (auto* k : {&kvL_, &kvR_, &kbL_, &kbR_, &kdL_, &kdR_, &koL_, &koR_}) k->prepare(sampleRate);
        for (auto* s : {&vocalWin_, &gatedVocalWin_, &backWin_, &mixWin_, &outWin_}) s->prepare();
        laSize_ = static_cast<int>(sampleRate * kMaxLookaheadMs / 1000.0) + 2;
        la_.assign(static_cast<size_t>(laSize_) * 4, 0.0f);
        smoothCoef_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.02 * sampleRate)));
        rampStep_ = static_cast<float>(1.0 / (0.03 * sampleRate)); // 30 ms ramps
        prepared_ = true;
        reset();
    }

    void reset()
    {
        sep_.reset();
        rider_.reset();
        limiter_.reset();
        for (auto* k : {&kvL_, &kvR_, &kbL_, &kbR_, &kdL_, &kdR_, &koL_, &koR_}) k->reset();
        for (auto* s : {&vocalWin_, &gatedVocalWin_, &backWin_, &mixWin_, &outWin_}) s->reset();
        gatedCount_ = 0;
        hang_ = 0;
        std::fill(la_.begin(), la_.end(), 0.0f);
        laPos_ = 0;
        blockCount_ = 0;
        accV_ = accB_ = accD_ = accO_ = 0.0;
        inPeak_ = outPeak_ = 0.0f;
        gainLin_ = 1.0f;
        gainInc_ = 0.0f;
        outGain_ = 1.0f;
        modeBlend_ = -1.0f;
        bypassAmt_ = -1.0f;
        muteAmt_ = -1.0f;
        meterInPeakDb_ = meterOutPeakDb_ = kSilenceDb;
    }

    // Clears audio history (separator, look-ahead, limiter) but keeps the fader position and
    // loudness history - used when streams restart at the same rate (e.g. device switch).
    void flushAudio()
    {
        sep_.reset();
        limiter_.reset();
        std::fill(la_.begin(), la_.end(), 0.0f);
        laPos_ = 0;
    }

    double sampleRate() const { return rate_; }

    // Total processing latency in frames for the current look-ahead setting.
    int latencyFrames(float lookaheadMs) const
    {
        return sep_.latency() + lookaheadFrames(lookaheadMs) + limiter_.latency();
    }

    Meters& meters() { return meters_; }
    const GainRider& rider() const { return rider_; }

    // in/out: interleaved stereo, may alias. p: parameter snapshot.
    void process(const float* in, float* out, int frames, const std::array<float, VGR_PARAM_COUNT>& p)
    {
        if (!prepared_) {
            std::fill(out, out + frames * 2, 0.0f);
            return;
        }
        settings_.mode = p[VGR_P_MODE] >= 0.5f ? RideMode::RelativeToBacking : RideMode::StaticTarget;
        settings_.targetLufs = p[VGR_P_TARGET_LUFS];
        settings_.relativeOffsetDb = p[VGR_P_REL_OFFSET_DB];
        settings_.maxBoostDb = p[VGR_P_MAX_BOOST_DB];
        settings_.maxCutDb = p[VGR_P_MAX_CUT_DB];
        settings_.speedDbPerSec = p[VGR_P_SPEED_DB_S];
        settings_.gateLufs = p[VGR_P_GATE_LUFS];
        settings_.toleranceDb = p[VGR_P_TOLERANCE_DB];
        windowBlocks_ = std::clamp(static_cast<int>(p[VGR_P_WINDOW_MS] / 10.0f + 0.5f), 1, SlidingLoudness::kMaxBlocks);
        sep_.setStrength(p[VGR_P_SEPARATION]);

        const int la = lookaheadFrames(p[VGR_P_LOOKAHEAD_MS]);
        const float modeTarget = settings_.mode == RideMode::RelativeToBacking ? 1.0f : 0.0f;
        const float bypassTarget = p[VGR_P_BYPASS] >= 0.5f ? 1.0f : 0.0f;
        const float muteTarget = p[VGR_P_MUTE] >= 0.5f ? 1.0f : 0.0f;
        const float outGainTarget = dbToLin(p[VGR_P_OUTPUT_GAIN_DB]);
        const bool limOn = p[VGR_P_LIMITER_ON] >= 0.5f;
        const float ceiling = dbToLin(p[VGR_P_LIMITER_CEIL_DB]);
        if (modeBlend_ < 0.0f) modeBlend_ = modeTarget;
        if (bypassAmt_ < 0.0f) bypassAmt_ = bypassTarget;
        if (muteAmt_ < 0.0f) muteAmt_ = muteTarget;

        for (int i = 0; i < frames; ++i) {
            const float l = sanitize(in[2 * i]);
            const float r = sanitize(in[2 * i + 1]);
            inPeak_ = std::max(inPeak_, std::max(std::fabs(l), std::fabs(r)));

            float dl, dr, vl, vr;
            sep_.process(l, r, dl, dr, vl, vr);
            const float bl = dl - vl, br = dr - vr;

            // Detector (not delayed -> it "sees" the audio `la` frames early).
            {
                const double a = kvL_.process(vl), b = kvR_.process(vr);
                accV_ += a * a + b * b;
                const double c = kbL_.process(bl), d = kbR_.process(br);
                accB_ += c * c + d * d;
                const double e = kdL_.process(dl), f = kdR_.process(dr);
                accD_ += e * e + f * f;
            }

            // Look-ahead delay of dry and vocal.
            float* w = &la_[static_cast<size_t>(laPos_) * 4];
            w[0] = dl; w[1] = dr; w[2] = vl; w[3] = vr;
            int rp = laPos_ - la;
            if (rp < 0) rp += laSize_;
            const float* rd = &la_[static_cast<size_t>(rp) * 4];
            const float xl = rd[0], xr = rd[1], ul = rd[2], ur = rd[3];
            if (++laPos_ >= laSize_) laPos_ = 0;

            // Fader gain, interpolated across the block.
            gainLin_ += gainInc_;
            modeBlend_ = approach(modeBlend_, modeTarget, rampStep_);
            bypassAmt_ = approach(bypassAmt_, bypassTarget, rampStep_);
            muteAmt_ = approach(muteAmt_, muteTarget, rampStep_);
            outGain_ += smoothCoef_ * (outGainTarget - outGain_);

            const float g = gainLin_;
            const float aL = g * xl, aR = g * xr;                         // static: ride whole mix
            const float bL = xl + (g - 1.0f) * ul, bR = xr + (g - 1.0f) * ur; // relative: ride vocal only
            float yl = (aL + modeBlend_ * (bL - aL)) * outGain_;
            float yr = (aR + modeBlend_ * (bR - aR)) * outGain_;
            yl += bypassAmt_ * (xl - yl);
            yr += bypassAmt_ * (xr - yr);

            limiter_.process(yl, yr, ceiling, limOn && bypassAmt_ < 1.0f);
            const float m = 1.0f - muteAmt_;
            yl *= m;
            yr *= m;

            out[2 * i] = yl;
            out[2 * i + 1] = yr;
            outPeak_ = std::max(outPeak_, std::max(std::fabs(yl), std::fabs(yr)));
            {
                const double a = koL_.process(yl), b = koR_.process(yr);
                accO_ += a * a + b * b;
            }

            if (++blockCount_ >= blockSize_) endBlock();
        }
    }

private:
    static float sanitize(float x)
    {
        if (!isFiniteBits(x) || std::fabs(x) > 64.0f) return 0.0f; // NaN / garbage from a misbehaving driver
        return x;
    }

    static float approach(float v, float target, float step)
    {
        if (v < target) return std::min(target, v + step);
        if (v > target) return std::max(target, v - step);
        return v;
    }

    int lookaheadFrames(float ms) const
    {
        return std::clamp(static_cast<int>(rate_ * std::clamp(ms, 0.0f, kMaxLookaheadMs) / 1000.0), 0, laSize_ - 1);
    }

    void endBlock()
    {
        const double n = static_cast<double>(blockCount_);
        const double blockV = accV_ / n, blockD = accD_ / n;
        vocalWin_.push(blockV);
        backWin_.push(accB_ / n);
        mixWin_.push(blockD);
        outWin_.push(accO_ / n);
        accV_ = accB_ = accD_ = accO_ = 0.0;
        blockCount_ = 0;

        // Gated vocal loudness (BS.1770-style): only blocks where the vocal is really present
        // enter the rider's window, so pauses and decaying phrase tails never dilute the
        // measurement and drag the fader up while nobody is singing.
        const float vBlock = powerToLufs(blockV);
        const float mixBlock = powerToLufs(blockD);
        const float gated = gatedCount_ > 0 ? gatedVocalWin_.lufs(std::min(windowBlocks_, gatedCount_)) : kSilenceDb;
        const bool blockActive = vBlock > settings_.gateLufs && vBlock > mixBlock + settings_.presenceDb &&
                                 (gatedCount_ == 0 || vBlock > gated - kRelativeGateDb);
        if (blockActive) {
            gatedVocalWin_.push(blockV);
            gatedCount_ = std::min(gatedCount_ + 1, SlidingLoudness::kMaxBlocks);
            hang_ = kHangBlocks;
        } else if (hang_ > 0) {
            --hang_;
        }
        const bool present = blockActive || hang_ > 0;

        const float vocal = vocalWin_.lufs(windowBlocks_);
        const float back = backWin_.lufs(windowBlocks_);
        const float riderVocal = gatedCount_ > 0 ? gatedVocalWin_.lufs(std::min(windowBlocks_, gatedCount_)) : kSilenceDb;
        // Only re-aim on blocks that actually contain vocal; during the hang the fader just glides.
        const float gDb = rider_.updateWithPresence(settings_, riderVocal, back, blockActive);
        const float target = dbToLin(gDb);
        gainInc_ = (target - gainLin_) / static_cast<float>(blockSize_);

        // Meters: peaks fall back at ~20 dB/s.
        const float decay = 20.0f * blockSize_ / static_cast<float>(rate_);
        meterInPeakDb_ = std::max(linToDb(inPeak_), meterInPeakDb_ - decay);
        meterOutPeakDb_ = std::max(linToDb(outPeak_), meterOutPeakDb_ - decay);
        inPeak_ = outPeak_ = 0.0f;
        meters_.inPeakDb.store(meterInPeakDb_, std::memory_order_relaxed);
        meters_.outPeakDb.store(meterOutPeakDb_, std::memory_order_relaxed);
        meters_.inLufs.store(mixWin_.lufs(40), std::memory_order_relaxed);
        meters_.vocalLufs.store(vocal, std::memory_order_relaxed);
        meters_.backingLufs.store(back, std::memory_order_relaxed);
        meters_.outLufs.store(outWin_.lufs(40), std::memory_order_relaxed);
        meters_.gainDb.store(gDb, std::memory_order_relaxed);
        meters_.vocalActive.store(present ? 1 : 0, std::memory_order_relaxed);
        const float gr = limiter_.takeGainReductionDb();
        const float prevGr = meters_.limiterGrDb.load(std::memory_order_relaxed);
        meters_.limiterGrDb.store(std::max(gr, prevGr - decay), std::memory_order_relaxed);
    }

    static constexpr float kRelativeGateDb = 20.0f; // ignore blocks this far below the running vocal level
    static constexpr int kHangBlocks = 15;          // 150 ms "vocal present" hang for the indicator

    bool prepared_ = false;
    double rate_ = 48000.0;
    VocalSeparator sep_;
    GainRider rider_;
    RiderSettings settings_;
    LookaheadLimiter limiter_;
    KWeighting kvL_, kvR_, kbL_, kbR_, kdL_, kdR_, koL_, koR_;
    SlidingLoudness vocalWin_, gatedVocalWin_, backWin_, mixWin_, outWin_;
    int gatedCount_ = 0, hang_ = 0;
    std::vector<float> la_;
    int laSize_ = 1, laPos_ = 0;
    int blockSize_ = 480, blockCount_ = 0, windowBlocks_ = 40;
    double accV_ = 0, accB_ = 0, accD_ = 0, accO_ = 0;
    float inPeak_ = 0, outPeak_ = 0, meterInPeakDb_ = kSilenceDb, meterOutPeakDb_ = kSilenceDb;
    float gainLin_ = 1.0f, gainInc_ = 0.0f, outGain_ = 1.0f;
    float modeBlend_ = -1.0f, bypassAmt_ = -1.0f, muteAmt_ = -1.0f;
    float smoothCoef_ = 0.001f, rampStep_ = 0.001f;
    Meters meters_;
};

} // namespace vgr
