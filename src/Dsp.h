#pragma once
#include "Common.h"

namespace strip {
// A state-variable filter in the zero-delay-feedback (trapezoidal) form: stable under fast modulation, and the
// low-pass, band-pass and high-pass all come from the same state.
struct Svf {
    double g = 0, k = 1.4142, a1 = 0, a2 = 0, a3 = 0;
    double ic1 = 0, ic2 = 0;
    struct Out { float lp, bp, hp; };
    void set(double cutoff, double q, double rate) noexcept {
        g = std::tan(pi*std::min(cutoff, .49*rate)/rate);
        k = 1/q;
        a1 = 1/(1+g*(g+k)); a2 = g*a1; a3 = g*a2;
    }
    void clear() noexcept { ic1 = ic2 = 0; }
    Out process(float x) noexcept {
        const double v3 = x-ic2;
        const double v1 = a1*ic1+a2*v3;
        const double v2 = ic2+a2*ic1+a3*v3;
        ic1 = 2*v1-ic1; ic2 = 2*v2-ic2;
        if (std::abs(ic1) < 1e-20) ic1 = 0;
        if (std::abs(ic2) < 1e-20) ic2 = 0;
        return {static_cast<float>(v2), static_cast<float>(v1), static_cast<float>(x-k*v1-v2)};
    }
};

struct OnePole {
    float z = 0;
    float lowpass(float x, float coefficient) noexcept { z += coefficient*(x-z); z = tiny(z); return z; }
    float highpass(float x, float coefficient) noexcept { return x-lowpass(x, coefficient); }
};

// A 2x oversampler with no latency to speak of: two branches of allpass sections (see tools/gen_halfband.py).
// 80 dB down by 0.58 of the base rate, flat to 19.8 kHz at 48 kHz.
class Oversampler {
public:
    void clear() noexcept { for (auto& s : section_) s = {}; previous_ = 0; }
    // One input sample becomes two at the high rate.
    void up(float x, float& first, float& second) noexcept {
        first = run(0, x);
        second = run(1, x);
    }
    // Two samples at the high rate become one at the base rate.
    float down(float first, float second) noexcept {
        const float out = .5f*(run(2, first)+previous_);
        previous_ = run(3, second);
        return out;
    }
private:
    static constexpr int sectionsA = 3, sectionsB = 2;
    static constexpr double coefficientA[sectionsA] {0.061861712319425971, 0.43390374988559605, 0.87808803481475906};
    static constexpr double coefficientB[sectionsB] {0.22343256424115462, 0.65414024630636469};
    struct Section { double x1 = 0, y1 = 0; };
    // Chains 0 and 2 are the first branch, 1 and 3 the second: the up path and the down path each have their own state.
    float run(int chain, float x) noexcept {
        const bool first = chain == 0 || chain == 2;
        const int count = first ? sectionsA : sectionsB;
        const int base = chain*sectionsA;
        double v = x;
        for (int i = 0; i < count; ++i) {
            const double c = first ? coefficientA[i] : coefficientB[i];
            Section& s = section_[static_cast<size_t>(base+i)];
            const double y = c*v+s.x1-c*s.y1;
            s.x1 = v; s.y1 = std::abs(y) < 1e-20 ? 0. : y;
            v = s.y1;
        }
        return static_cast<float>(v);
    }
    std::array<Section, 4*sectionsA> section_ {};
    float previous_ = 0;
};

// Oversampling by 1, 2, 4, 8 or 16: a cascade of the 2x stage. `stages` = 0..4. A nonlinear function is handed to
// run(), called once per sample at the high rate. (The later stages could use looser filters, since the signal is
// already band-limited; they share the first stage's, which is simply better than it needs to be.)
class OversamplerChain {
public:
    static constexpr int maxStages = 4;
    void setStages(int stages) noexcept { stages_ = std::clamp(stages, 0, maxStages); }
    int stages() const noexcept { return stages_; }
    void clear() noexcept { for (auto& o : up_) o.clear(); for (auto& o : down_) o.clear(); }
    template <class F> float run(float x, F&& f) noexcept { return level(0, x, f); }
private:
    template <class F> float level(int depth, float x, F& f) noexcept {
        if (depth >= stages_) return f(x);
        float a, b;
        up_[static_cast<size_t>(depth)].up(x, a, b);
        const float ya = level(depth+1, a, f);
        const float yb = level(depth+1, b, f);
        return down_[static_cast<size_t>(depth)].down(ya, yb);
    }
    int stages_ = 0;
    std::array<Oversampler, maxStages> up_, down_;
};

// Two 2nd-order Butterworth sections in series: the 4th-order Linkwitz-Riley half of a crossover.
struct Lr4Section {
    Svf a, b;
    void set(double hz, double rate) noexcept { constexpr double q = .70710678118654752; a.set(hz, q, rate); b.set(hz, q, rate); }
    void clear() noexcept { a.clear(); b.clear(); }
    float low(float x) noexcept { return b.process(a.process(x).lp).lp; }
    float high(float x) noexcept { return b.process(a.process(x).hp).hp; }
};

// A three-band Linkwitz-Riley split for one channel. The three bands sum back to an allpass of the input (flat in
// magnitude), because the low band is run through the same allpass the upper split's low and high add up to.
class Crossover3 {
public:
    void set(double lowHz, double highHz, double rate) noexcept {
        lowLp_.set(lowHz, rate); lowHp_.set(lowHz, rate);
        highLp_.set(highHz, rate); highHp_.set(highHz, rate);
        alignLp_.set(highHz, rate); alignHp_.set(highHz, rate);
    }
    void clear() noexcept { lowLp_.clear(); lowHp_.clear(); highLp_.clear(); highHp_.clear(); alignLp_.clear(); alignHp_.clear(); }
    void process(float x, float& low, float& mid, float& high) noexcept {
        const float lo = lowLp_.low(x), rest = lowHp_.high(x);
        mid = highLp_.low(rest); high = highHp_.high(rest);
        low = alignLp_.low(lo)+alignHp_.high(lo);                 // the low band, given the high split's phase
    }
private:
    Lr4Section lowLp_, lowHp_, highLp_, highHp_, alignLp_, alignHp_;
};
} // namespace strip
