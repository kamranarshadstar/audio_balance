// "Fader rider": moves a gain smoothly toward the level that puts the vocal on target,
// the way an engineer rides a fader - bounded travel, limited speed, a dead-band so it does not
// hunt, and it holds its position through pauses instead of pulling up the noise floor.
#pragma once

#include <algorithm>
#include <cmath>

namespace vgr {

enum class RideMode : int { StaticTarget = 0, RelativeToBacking = 1 };

struct RiderSettings {
    RideMode mode = RideMode::StaticTarget;
    float targetLufs = -18.0f;    // static target for the vocal
    float relativeOffsetDb = 3.0f; // vocal above backing (relative mode)
    float maxBoostDb = 6.0f;
    float maxCutDb = 9.0f;
    float speedDbPerSec = 6.0f;    // maximum fader travel speed
    float gateLufs = -50.0f;       // below this the vocal is considered absent -> hold
    float toleranceDb = 0.5f;      // dead-band around the target
    float presenceDb = -18.0f;     // vocal must be within this of the full mix to count as present
};

class GainRider {
public:
    void prepare(double updateIntervalSec)
    {
        dt_ = updateIntervalSec;
        reset();
    }

    void reset()
    {
        gainDb_ = 0.0f;
        aimDb_ = 0.0f;
        active_ = false;
    }

    // Called once per detector block. Presence is derived from the levels. Returns gain in dB.
    float update(const RiderSettings& s, float vocalLufs, float backingLufs, float mixLufs)
    {
        const bool present = vocalLufs > s.gateLufs && vocalLufs > mixLufs + s.presenceDb;
        return updateWithPresence(s, vocalLufs, backingLufs, present);
    }

    // Variant with externally decided presence (the Processor gates per block). vocalLufs should
    // then be a gated loudness that only contains blocks where the vocal was present.
    float updateWithPresence(const RiderSettings& s, float vocalLufs, float backingLufs, bool vocalPresent)
    {
        active_ = vocalPresent;

        if (vocalPresent) {
            float desired;
            if (s.mode == RideMode::RelativeToBacking) {
                // With no meaningful backing (a cappella, speech) fall back to holding.
                desired = backingLufs > s.gateLufs - 10.0f
                              ? (backingLufs + s.relativeOffsetDb) - vocalLufs
                              : aimDb_;
            } else {
                desired = s.targetLufs - vocalLufs;
            }
            desired = std::clamp(desired, -std::max(0.0f, s.maxCutDb), std::max(0.0f, s.maxBoostDb));
            // Dead-band: only re-aim once the error leaves the tolerance window.
            if (std::fabs(desired - aimDb_) > s.toleranceDb) aimDb_ = desired;
        }
        // Keep the aim inside the (possibly just changed) limits even while holding.
        aimDb_ = std::clamp(aimDb_, -std::max(0.0f, s.maxCutDb), std::max(0.0f, s.maxBoostDb));

        // Smooth approach (engineer's hand), then hard slew limit (max fader speed).
        const float tau = 0.12f;
        const float smoothStep = (aimDb_ - gainDb_) * (1.0f - std::exp(-static_cast<float>(dt_) / tau));
        const float maxStep = std::max(0.01f, s.speedDbPerSec) * static_cast<float>(dt_);
        gainDb_ += std::clamp(smoothStep, -maxStep, maxStep);
        return gainDb_;
    }

    float gainDb() const { return gainDb_; }
    float aimDb() const { return aimDb_; }
    bool vocalActive() const { return active_; }

private:
    double dt_ = 0.01;
    float gainDb_ = 0.0f;
    float aimDb_ = 0.0f;
    bool active_ = false;
};

} // namespace vgr
