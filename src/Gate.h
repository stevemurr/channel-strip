#pragma once
#include "Dsp.h"

namespace strip {
struct GateSettings {
    double thresholdDb = -45, rangeDb = 40, attackMs = .5, holdMs = 40, releaseMs = 150, hysteresisDb = 3, scHpfHz = 20;
};

// A gate with a linked-stereo detector: the louder channel decides, and both get the same gain. The detector is a fast
// peak follower (optionally after a high-pass, to keep rumble from holding it open); it opens above the threshold and
// closes below threshold minus the hysteresis, after the hold. The gain glides in decibels, so a release is an even
// fade rather than a snap.
class Gate {
public:
    void prepare(double rate) noexcept;
    void reset() noexcept;
    void set(const GateSettings& s) noexcept;
    void process(float* l, float* r, int n) noexcept;
    float gainReductionDb() const noexcept { return static_cast<float>(-gainDb_); }       // 0 when open
    bool isOpen() const noexcept { return open_; }
private:
    double rate_ = 48000;
    GateSettings s_;
    double detectorRelease_ = .01, attackCoef_ = 1, releaseCoef_ = .001, holdSamples_ = 0;
    bool hpfOn_ = false;
    std::array<Svf, 2> hpf_;
    double env_ = 0, gainDb_ = 0, holdLeft_ = 0;
    bool open_ = false, fresh_ = true;                       // fresh: just reset, so it starts closed
};
} // namespace strip
