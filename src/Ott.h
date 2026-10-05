#pragma once
#include "Dsp.h"

namespace strip {
struct OttSettings {
    double depth = .7, time = .5, upward = 1, downward = 1;       // 0..1
    double floorDb = -60, inDb = 0, outDb = 0;
    double bandDb[3] {0, 0, 0};
    double lowHz = 120, highHz = 2500;
    double mix = 1;                                               // 0..1
};

// An "over the top" multiband compressor: three bands, and in each one compression from both sides at once. Above a
// threshold the band is turned down (downward compression); below another it is turned up (upward compression), so the
// quiet detail comes forward and the peaks come back, whatever the band is doing. Depth is how hard (the ratios),
// Time how fast (a scale on every band's attack and release), and the Floor is the level below which the upward gain
// fades out, so it does not lift the noise.
//
// The bands come from a Linkwitz-Riley split that sums flat. The Mix blends against the sum of the unprocessed bands,
// not the raw input, so a partial mix never combs against the split's own phase shift.
class Ott {
public:
    void prepare(double rate) noexcept;
    void reset() noexcept;
    void set(const OttSettings& s) noexcept;
    void process(float* l, float* r, int n) noexcept;
    // The gain, in dB, a band applies at a steady level (its static curve), for the editor's graph.
    double staticGainDb(double levelDb, int band) const noexcept { return curve(levelDb, band); }
    // Gain each band is applying now, in dB (negative: turned down), for the editor.
    float bandGainDb(int band) const noexcept { return static_cast<float>(gainDb_[static_cast<size_t>(band)]); }
private:
    // Static curve: downward above `down`, upward below `up`, a 6 dB soft knee at each.
    double curve(double levelDb, int band) const noexcept;
    double rate_ = 48000;
    OttSettings s_;
    std::array<Crossover3, 2> xo_;
    std::array<double, 3> power_ {}, levelDb_ {}, gainDb_ {};
    std::array<double, 3> attack_ {}, release_ {};
    double downSlope_ = .8, upSlope_ = .7, inGain_ = 1, outGain_ = 1;
    std::array<double, 3> bandGain_ {1, 1, 1};
    double maxBoostDb_ = 30;
};
} // namespace strip
