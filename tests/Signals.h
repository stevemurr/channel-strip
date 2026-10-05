#pragma once
#include "Test.h"
#include "Common.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

using namespace strip;

inline double rms(const std::vector<float>& x, size_t from, size_t to) {
    double sum = 0; for (size_t i = from; i < to; ++i) sum += static_cast<double>(x[i])*x[i];
    return std::sqrt(sum/static_cast<double>(std::max<size_t>(1, to-from)));
}
// Amplitude of the component at `hz` (a single-bin DFT over whole samples).
inline double amplitudeAt(const std::vector<float>& x, size_t from, size_t to, double hz, double rate) {
    double re = 0, im = 0;
    for (size_t i = from; i < to; ++i) { const double ph = 2*pi*hz*static_cast<double>(i)/rate; re += x[i]*std::cos(ph); im += x[i]*std::sin(ph); }
    return 2*std::sqrt(re*re+im*im)/static_cast<double>(to-from);
}
inline double db(double ratio) { return 20*std::log10(std::max(ratio, 1e-12)); }
inline std::vector<float> sine(double hz, double amplitude, double seconds, double rate = 48000, double phase = 0) {
    std::vector<float> x(static_cast<size_t>(seconds*rate));
    for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<float>(amplitude*std::sin(2*pi*hz*static_cast<double>(i)/rate+phase));
    return x;
}
inline std::vector<float> noise(size_t n, float amplitude = .3f, uint32_t seed = 1) {
    Rng r; r.state = 0x6d2b79f5u+seed*7919u;
    std::vector<float> x(n); for (auto& v : x) v = amplitude*r.bipolar();
    return x;
}
// Runs a stage over a mono signal in blocks of 100 (an awkward size on purpose).
template <class Stage> std::vector<float> run(Stage& stage, std::vector<float> x) {
    for (size_t i = 0; i < x.size(); i += 100) stage.process(x.data()+i, nullptr, static_cast<int>(std::min<size_t>(100, x.size()-i)));
    return x;
}
// Power spectrum of a Hann-windowed block (size a power of two), amplitude per bin relative to a full-scale sine.
inline std::vector<double> spectrum(const std::vector<float>& x, size_t from, size_t n) {
    std::vector<std::complex<double>> a(n);
    for (size_t i = 0; i < n; ++i) a[i] = x[from+i]*(.5-.5*std::cos(2*pi*static_cast<double>(i)/static_cast<double>(n)));
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const auto w = std::polar(1., -2*pi/static_cast<double>(len));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> k = 1;
            for (size_t j = 0; j < len/2; ++j) { const auto u = a[i+j], v = a[i+j+len/2]*k; a[i+j] = u+v; a[i+j+len/2] = u-v; k *= w; }
        }
    }
    std::vector<double> out(n/2);
    for (size_t i = 0; i < n/2; ++i) out[i] = 2*std::abs(a[i])/(static_cast<double>(n)*.5);
    return out;
}
