#include "Clipper.h"

namespace strip {
double Clipper::curve(double x, double T, double knee) noexcept {
    const double w = std::clamp(knee, 0., 1.)*T, u = std::abs(x);
    double f;
    if (w < 1e-9) f = std::min(u, T);
    else if (u <= T-w) f = u;
    else if (u < T+w) f = u-(u-T+w)*(u-T+w)/(4*w);
    else f = T;
    return x < 0 ? -f : f;
}

// What the clipper takes away: r(u) = u - f(u). It is zero until the knee starts, so the anti-aliasing below only ever
// touches the part that is actually clipped, and under the threshold the clipper is exactly the input.
//     r(u) = 0                      u <= T-w
//          = (u-T+w)^2 / 4w         T-w < u < T+w
//          = u - T                  u >= T+w
// and R(u), the integral of r from 0 to u (even in u):
double Clipper::integral(double u, double T, double w) noexcept {
    u = std::abs(u);
    if (w < 1e-9) return u <= T ? 0. : .5*(u-T)*(u-T);
    const double lo = T-w, hi = T+w;
    if (u <= lo) return 0.;
    if (u < hi) { const double d = u-lo; return d*d*d/(12*w); }
    return 2*w*w/3+.5*(u-hi)*(u-hi)+w*(u-hi);                    // R(hi) = (2w)^3/12w; r(hi) = w, and r then grows with slope 1
}

// First-order antiderivative anti-aliasing of the removed part: its average between this sample and the last, from the
// integral over the step. The output is the input minus that average.
double Clipper::Adaa::process(double x, double T, double w) noexcept {
    const double span = x-prev;
    double removed;
    if (std::abs(span) < 1e-7) removed = x-curve(.5*(x+prev), T, w/std::max(T, 1e-12));
    else removed = (integral(x, T, w)-integral(prev, T, w))/span;
    prev = x;
    return x-removed;
}

void Clipper::prepare(double rate) noexcept { rate_ = rate; set(s_); reset(); }

void Clipper::reset() noexcept {
    for (auto& c : ch_) { c.oversampler.clear(); c.split.clear(); c.full = {}; for (auto& b : c.band) b = {}; }
    overDb_ = 0;
}

void Clipper::set(const ClipperSettings& s) noexcept {
    s_ = s;
    s_.knee = std::clamp(s.knee, 0., 1.); s_.blend = std::clamp(s.blend, 0., 1.); s_.tilt = std::clamp(s.tilt, -1., 1.);
    s_.mix = std::clamp(s.mix, 0., 1.);
    const int stages = std::clamp(s.oversampleStages, 0, OversamplerChain::maxStages);
    threshold_ = dbToGain(std::clamp(s.thresholdDb, -48., 0.));
    width_ = s_.knee*threshold_;
    // The tilt moves the bands' thresholds in opposite directions: positive clips the highs harder and the lows less.
    const double tiltDb = s_.tilt*9;
    bandThreshold_[0] = threshold_*dbToGain(tiltDb); bandThreshold_[1] = threshold_; bandThreshold_[2] = threshold_*dbToGain(-tiltDb);
    wetGain_ = dbToGain(s.wetGainDb); mix_ = s_.mix; pcmCeiling_ = dbToGain(std::clamp(s.pcmCeilingDb, -24., 0.));
    const double highRate = rate_*std::pow(2., stages);
    const double low = std::clamp(s.lowHz, 20., .45*rate_), high = std::clamp(s.highHz, low*1.5, .48*rate_);
    for (auto& c : ch_) {
        if (c.oversampler.stages() != stages) { c.oversampler.setStages(stages); c.oversampler.clear(); c.split.clear(); }
        c.split.set(low, high, highRate);
    }
}

// One sample at the oversampled rate.
float Clipper::step(Channel& c, float x) noexcept {
    double wet;
    if (s_.blend <= 0) {
        wet = c.full.process(x, threshold_, width_);
    } else {
        // The whole-signal clip sees the split's own sum, so a partial blend does not comb against the bands.
        float lo, mid, hi;
        c.split.process(x, lo, mid, hi);
        const double fullband = c.full.process(static_cast<double>(lo)+mid+hi, threshold_, width_);
        double bands = 0;
        const float in[3] {lo, mid, hi};
        for (size_t b = 0; b < 3; ++b) bands += c.band[b].process(in[b], bandThreshold_[b], s_.knee*bandThreshold_[b]);
        wet = (1-s_.blend)*fullband+s_.blend*bands;
    }
    if (s_.delta) return static_cast<float>(x-wet);
    wet *= wetGain_;
    double out = x+mix_*(wet-x);
    if (s_.pcm) out = std::clamp(out, -pcmCeiling_, pcmCeiling_);
    return static_cast<float>(out);
}

void Clipper::process(float* l, float* r, int n) noexcept {
    float peak = 0;
    const float ceiling = static_cast<float>(pcmCeiling_);
    for (int i = 0; i < n; ++i) {
        for (int c = 0; c < (r ? 2 : 1); ++c) {
            float& sample = c ? r[i] : l[i];
            peak = std::max(peak, std::abs(sample));
            Channel& ch = ch_[static_cast<size_t>(c)];
            sample = clean(ch.oversampler.run(sample, [&](float x) { return step(ch, x); }));
            if (s_.pcm && !s_.delta) sample = std::clamp(sample, -ceiling, ceiling);         // flatline what the downsampling overshot
        }
    }
    overDb_ = peak > threshold_ ? static_cast<float>(20*std::log10(peak/threshold_)) : 0.f;
}
} // namespace strip
