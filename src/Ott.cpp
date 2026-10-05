#include "Ott.h"

namespace strip {
namespace {
// Each band's thresholds (the level its detector reads), a little lower up the spectrum, where music carries less energy.
constexpr double downDb[3] {-20, -24, -30}, upDb[3] {-34, -38, -44};
constexpr double kneeDb = 6;
// Base attack and release in seconds: slower below, faster above.
constexpr double baseAttack[3] {.020, .008, .003}, baseRelease[3] {.200, .110, .050};
constexpr double ln10over20 = .11512925464970229;
}

void Ott::prepare(double rate) noexcept {
    rate_ = rate;
    set(s_);
    reset();
}

void Ott::reset() noexcept {
    for (auto& x : xo_) x.clear();
    power_.fill(0); levelDb_.fill(-120); gainDb_.fill(0);
}

void Ott::set(const OttSettings& s) noexcept {
    s_ = s;
    s_.depth = std::clamp(s.depth, 0., 1.); s_.time = std::clamp(s.time, 0., 1.);
    s_.upward = std::clamp(s.upward, 0., 1.); s_.downward = std::clamp(s.downward, 0., 1.);
    s_.mix = std::clamp(s.mix, 0., 1.);
    // Depth sets the ratios: downward up to 8:1, upward (compressing what is below) up to 4:1.
    downSlope_ = s_.downward*s_.depth*(1-1./8);
    upSlope_ = s_.upward*s_.depth*(1-1./4);
    // Time 50% is the base times; 0% is four times slower, 100% four times faster.
    const double scale = std::pow(2., (.5-s_.time)*4);
    for (size_t b = 0; b < 3; ++b) { attack_[b] = timeCoefficient(baseAttack[b]*scale, rate_); release_[b] = timeCoefficient(baseRelease[b]*scale, rate_); }
    inGain_ = dbToGain(s.inDb); outGain_ = dbToGain(s.outDb);
    for (size_t b = 0; b < 3; ++b) bandGain_[b] = dbToGain(s.bandDb[b]);
    const double low = std::clamp(s.lowHz, 20., .45*rate_), high = std::clamp(s.highHz, low*1.5, .48*rate_);
    for (auto& x : xo_) x.set(low, high, rate_);
}

double Ott::curve(double level, int band) const noexcept {
    const size_t b = static_cast<size_t>(band);
    double gain = 0;
    // Downward: turn down what is above the threshold.
    const double d = level-downDb[b];
    if (2*d > kneeDb) gain -= downSlope_*d;
    else if (2*d > -kneeDb) gain -= downSlope_*(d+kneeDb/2)*(d+kneeDb/2)/(2*kneeDb);
    // Upward: turn up what is below the threshold, never by more than the limit, and not at all in the noise.
    const double u = upDb[b]-level;
    double up = 0;
    if (2*u > kneeDb) up = upSlope_*u;
    else if (2*u > -kneeDb) up = upSlope_*(u+kneeDb/2)*(u+kneeDb/2)/(2*kneeDb);
    up = std::min(up, maxBoostDb_*s_.depth);
    up *= std::clamp((level-s_.floorDb)/6., 0., 1.);
    return gain+up;
}

void Ott::process(float* l, float* r, int n) noexcept {
    const float in = static_cast<float>(inGain_), out = static_cast<float>(outGain_), mix = static_cast<float>(s_.mix);
    for (int i = 0; i < n; ++i) {
        float wet[2] {0, 0}, dry[2] {0, 0};
        float band[2][3];
        const float input[2] {l[i], r ? r[i] : l[i]};
        for (int c = 0; c < (r ? 2 : 1); ++c) xo_[static_cast<size_t>(c)].process(input[c], band[c][0], band[c][1], band[c][2]);
        if (!r) { band[1][0] = band[0][0]; band[1][1] = band[0][1]; band[1][2] = band[0][2]; }
        for (size_t b = 0; b < 3; ++b) {
            // The detector reads the driven band, both channels together.
            const double x0 = static_cast<double>(band[0][b])*in, x1 = static_cast<double>(band[1][b])*in;
            const double p = .5*(x0*x0+x1*x1);
            power_[b] += (p > power_[b] ? attack_[b] : release_[b])*(p-power_[b]);
            if (power_[b] < 1e-20) power_[b] = 0;
            levelDb_[b] = power_[b] > 1e-14 ? 10*std::log10(power_[b]) : -140.;
            gainDb_[b] = curve(levelDb_[b], static_cast<int>(b));
            const float g = static_cast<float>(std::exp(gainDb_[b]*ln10over20)*bandGain_[b])*in;
            wet[0] += band[0][b]*g; wet[1] += band[1][b]*g;
            dry[0] += band[0][b]; dry[1] += band[1][b];
        }
        l[i] = clean((dry[0]+mix*(wet[0]-dry[0]))*out);
        if (r) r[i] = clean((dry[1]+mix*(wet[1]-dry[1]))*out);
    }
}
} // namespace strip
