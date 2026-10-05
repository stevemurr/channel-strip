#include "Gate.h"

namespace strip {
void Gate::prepare(double rate) noexcept {
    rate_ = rate;
    detectorRelease_ = timeCoefficient(.003, rate);
    set(s_);
    reset();
}

void Gate::reset() noexcept {
    for (auto& f : hpf_) f.clear();
    env_ = 0; gainDb_ = 0; holdLeft_ = 0; open_ = false; fresh_ = true;
}

void Gate::set(const GateSettings& s) noexcept {
    s_ = s;
    s_.thresholdDb = std::clamp(s.thresholdDb, -90., 0.);
    s_.rangeDb = std::clamp(s.rangeDb, 0., 90.);
    s_.hysteresisDb = std::clamp(s.hysteresisDb, 0., 24.);
    // Time constants, so that the glide closes 63% of the distance in the time set.
    attackCoef_ = timeCoefficient(std::max(s.attackMs, .005)*.001, rate_);
    releaseCoef_ = timeCoefficient(std::max(s.releaseMs, 1.)*.001, rate_);
    holdSamples_ = std::max(0., s.holdMs)*.001*rate_;
    const bool wasOn = hpfOn_;
    hpfOn_ = s.scHpfHz > 20.5;
    if (hpfOn_) for (auto& f : hpf_) f.set(s.scHpfHz, .70710678, rate_);
    if (hpfOn_ && !wasOn) for (auto& f : hpf_) f.clear();
}

void Gate::process(float* l, float* r, int n) noexcept {
    const double floorDb = -s_.rangeDb, closeDb = s_.thresholdDb-s_.hysteresisDb;
    if (fresh_) { gainDb_ = floorDb; fresh_ = false; }          // a gate that has just started is shut until the signal says otherwise
    for (int i = 0; i < n; ++i) {
        float a = l[i], b = r ? r[i] : l[i];
        if (hpfOn_) { a = hpf_[0].process(a).hp; b = r ? hpf_[1].process(b).hp : a; }
        const double level = std::max(std::abs(a), std::abs(b));
        env_ = level > env_ ? level : env_+detectorRelease_*(level-env_);
        env_ = std::abs(env_) < 1e-20 ? 0. : env_;
        const double db = env_ > 1e-9 ? 20*std::log10(env_) : -180.;
        if (db > s_.thresholdDb) { open_ = true; holdLeft_ = holdSamples_; }
        else if (open_ && db < closeDb) { if (holdLeft_ > 0) holdLeft_ -= 1; else open_ = false; }
        else if (open_) holdLeft_ = holdSamples_;                     // between close and open: still held open
        const double target = open_ ? 0. : floorDb;
        gainDb_ += (target > gainDb_ ? attackCoef_ : releaseCoef_)*(target-gainDb_);
        if (gainDb_ > -1e-4) gainDb_ = 0;
        if (gainDb_ < 0) {
            const float g = static_cast<float>(std::exp(gainDb_*.11512925464970229));       // 10^(dB/20)
            l[i] *= g; if (r) r[i] *= g;
        }
    }
}
} // namespace strip
