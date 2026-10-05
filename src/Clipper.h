#pragma once
#include "Dsp.h"

namespace strip {
struct ClipperSettings {
    double thresholdDb = -6;       // the level above which the signal is clipped
    double knee = .25;             // 0..1: how wide the transition is, as a fraction of the threshold
    double blend = 0;              // 0..1: whole signal (0) against per band (1)
    double tilt = 0;               // -1..1: which bands clip harder (+: the highs)
    double lowHz = 200, highHz = 2500;
    int oversampleStages = 2;      // 0..4: off, 2x, 4x, 8x, 16x
    bool pcm = false;              // flatline at the ceiling, after everything
    double pcmCeilingDb = 0;
    bool delta = false;            // hear only what the clipper removed
    double wetGainDb = 0, mix = 1;
};

// An anti-aliased clipper in the manner of Bitwig's Over: a threshold and a knee, a blend between clipping the whole
// signal and clipping three bands separately (with a tilt that moves where the clipping bites), oversampling, a wet
// gain and a mix, a delta listen, and a flatline "PCM" ceiling at the very end.
//
// Everything nonlinear runs at the oversampled rate, and so does the split into bands, the delta and the mix, so
// the whole decision is made on one consistent signal and downsampled once. The clip itself uses first-order
// antiderivative anti-aliasing on top of the oversampling. The knee is a quadratic blend between the line and the
// ceiling (it is where the closed form of the integral stays easy):
//     f(u) = u                           u <= T-w
//          = u - (u-T+w)^2 / 4w          T-w < u < T+w          (u is |x|, f is odd)
//          = T                           u >= T+w
class Clipper {
public:
    void prepare(double rate) noexcept;
    void reset() noexcept;
    void set(const ClipperSettings& s) noexcept;
    void process(float* l, float* r, int n) noexcept;
    // How far above the threshold the loudest sample of the last block was, in dB (0 when nothing was clipped).
    float overDb() const noexcept { return overDb_; }
    // The curve, for the editor's transfer display: output for an input, at a threshold and knee.
    static double curve(double x, double threshold, double knee) noexcept;
private:
    struct Adaa {
        double prev = 0;
        double process(double x, double threshold, double width) noexcept;
    };
    struct Channel {
        OversamplerChain oversampler;
        Crossover3 split;
        Adaa full, band[3];
    };
    float step(Channel& c, float x) noexcept;
    static double integral(double u, double threshold, double width) noexcept;

    double rate_ = 48000;
    ClipperSettings s_;
    std::array<Channel, 2> ch_;
    double threshold_ = .5, width_ = .125, bandThreshold_[3] {.5, .5, .5};
    double wetGain_ = 1, mix_ = 1, pcmCeiling_ = 1;
    float overDb_ = 0;
};
} // namespace strip
