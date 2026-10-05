// Unit tests for the Program EQ stage (pultec_eq.hpp).
//
// Pure DSP. Verifies that the C++ reproduces scripts/fit_pultec_eq.py (golden
// vectors at 44.1/48/96 kHz), that it matches held-out MEASURED Warmy EP1A
// curves from the eqds dataset, and the engineering contracts: all-dials-0 is
// bit-transparent, stability over every detent/dial/bandwidth and rate,
// process() == magnitude_db(), the low boost/atten interaction is modelled
// (not a dB sum), and re-activation starts from clean filter state.

#include "../../src/axon/pultec_eq.hpp"
#include "pultec_eq_golden.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

using namespace nablafx;

namespace {

constexpr double kPi = 3.14159265358979323846;

PultecParamsRT params_from(const pultec_golden::Knobs& k) {
    PultecParamsRT p;
    p.lf_sel = k.lf_sel; p.lf_boost = (float)k.lf_boost; p.lf_atten = (float)k.lf_atten;
    p.hf_sel = k.hf_sel; p.hf_boost = (float)k.hf_boost; p.hf_bw = (float)k.hf_bw;
    p.hfa_sel = k.hfa_sel; p.hf_atten = (float)k.hf_atten;
    return p;
}

double goertzel(const std::vector<float>& x, int skip, double f, double fs) {
    const double w = 2.0 * kPi * f / fs, cw = std::cos(w), coeff = 2.0 * cw;
    double s1 = 0, s2 = 0;
    for (int i = skip; i < (int)x.size(); ++i) { double s0 = x[i] + coeff * s1 - s2; s2 = s1; s1 = s0; }
    const double re = s1 - s2 * cw, im = s2 * std::sin(w);
    return std::sqrt(re * re + im * im) / (0.5 * (x.size() - skip));
}

bool stable(const pultec::Coeffs& c) {
    return std::isfinite(c.a1) && std::isfinite(c.a2) && std::isfinite(c.b0) &&
           std::isfinite(c.b1) && std::isfinite(c.b2) &&
           std::fabs(c.a2) < 1.0 && std::fabs(c.a1) < 1.0 + c.a2;
}

double mag_at(const PultecParamsRT& p, double f, double fs) {
    PultecEq eq; eq.prepare(fs); eq.set_params(p); return eq.magnitude_db(f);
}

// --- tests -----------------------------------------------------------------

void test_matches_fit_script() {
    double worst = 0.0;
    for (const auto& g : pultec_golden::kModel) {
        PultecEq eq; eq.prepare(g.fs); eq.set_params(params_from(g.k));
        for (size_t i = 0; i < g.db.size(); ++i) {
            if (pultec_golden::kFreqs[i] >= 0.49 * g.fs) continue;
            worst = std::max(worst, std::fabs(eq.magnitude_db(pultec_golden::kFreqs[i]) - g.db[i]));
        }
    }
    printf("[golden] max |C++ - python| = %.2e dB\n", worst);
    assert(worst < 1e-4);
}

// Held-out measured curves (eval split): per-example RMS over 20 Hz-20 kHz,
// ignoring stop-band below -40 dB.
void test_matches_measured_device() {
    std::vector<double> rms;
    for (const auto& m : pultec_golden::kMeasured) {
        PultecEq eq; eq.prepare(48000.0); eq.set_params(params_from(m.k));
        double se = 0.0; int n = 0;
        for (size_t i = 0; i < m.db.size(); ++i) {
            if (m.db[i] < -40.0) continue;
            const double e = eq.magnitude_db(pultec_golden::kMeasFreqs[i]) - m.db[i];
            se += e * e; ++n;
        }
        rms.push_back(std::sqrt(se / std::max(n, 1)));
    }
    std::vector<double> s = rms; std::sort(s.begin(), s.end());
    printf("[measured] %zu held-out device curves: rms median %.3f max %.3f dB\n",
           s.size(), s[s.size() / 2], s.back());
    assert(s[s.size() / 2] < 0.2);    // fit report: eval median 0.10 dB
    assert(s.back() < 1.0);             // fit report: eval max 0.74 dB
}

void test_all_dials_zero_is_bit_transparent() {
    PultecEq eq; eq.prepare(48000.0);
    PultecParamsRT p; p.lf_sel = 6; p.hf_sel = 0; p.hfa_sel = 4; p.hf_bw = 0.f;   // selectors irrelevant at 0
    eq.set_params(p);
    std::mt19937 rng(3); std::uniform_real_distribution<float> U(-1.f, 1.f);
    std::vector<float> l(2048), r(2048);
    for (auto& v : l) v = U(rng);
    for (auto& v : r) v = U(rng);
    auto l2 = l, r2 = r;
    eq.process(l2.data(), r2.data(), (int)l2.size());
    for (size_t i = 0; i < l.size(); ++i) assert(l2[i] == l[i] && r2[i] == r[i]);
    assert(eq.magnitude_db(1000.0) == 0.0);
    printf("[identity] all dials at 0 is bit-transparent\n");
}

void test_stable_everywhere() {
    int n = 0;
    for (double fs : {22050.0, 44100.0, 48000.0, 96000.0, 192000.0}) {
        for (int sel = 0; sel < 7; ++sel)
            for (double b = 0.0; b <= 10.0; b += 0.5)
                for (double a = 0.0; a <= 10.0; a += 0.5) {
                    pultec::Coeffs c[2];
                    if (pultec::low(sel, b, a, fs, c)) { assert(stable(c[0]) && stable(c[1])); n += 2; }
                }
        for (int sel = 0; sel < 7; ++sel)
            for (double b = 0.5; b <= 10.0; b += 0.5)
                for (double bw = 0.0; bw <= 10.0; bw += 1.0) {
                    pultec::Coeffs c;
                    pultec::high(sel, b, bw, fs, &c); assert(stable(c)); ++n;
                }
        for (int sel = 0; sel < 5; ++sel)
            for (double a = 0.5; a <= 10.0; a += 0.5) {
                pultec::Coeffs c;
                pultec::atten(sel, a, fs, &c); assert(stable(c)); ++n;
            }
    }
    printf("[stability] %d section designs stable + finite (22.05-192 kHz, every detent/dial)\n", n);
}

void test_process_matches_magnitude() {
    const double fs = 48000.0;
    PultecParamsRT p; p.lf_sel = 2; p.lf_boost = 6.f; p.lf_atten = 4.f;
    p.hf_sel = 3; p.hf_boost = 5.f; p.hf_bw = 4.f; p.hfa_sel = 3; p.hf_atten = 3.f;
    PultecEq ref; ref.prepare(fs); ref.set_params(p);
    double worst = 0.0;
    for (double f : {40.0, 120.0, 400.0, 1500.0, 5000.0, 8000.0, 14000.0}) {
        std::vector<float> x(32768);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (float)(0.05 * std::sin(2.0 * kPi * f * i / fs));
        PultecEq eq; eq.prepare(fs); eq.set_params(p);
        eq.process(x.data(), nullptr, (int)x.size());
        const double meas = 20.0 * std::log10(goertzel(x, 16384, f, fs) / 0.05);
        worst = std::max(worst, std::fabs(meas - ref.magnitude_db(f)));
    }
    printf("[process] max |goertzel - magnitude_db| = %.3f dB\n", worst);
    assert(worst < 0.15);
}

// The device's low boost and atten interact: the combined curve differs from
// the dB sum of each alone. The model must reproduce that (it is the "trick").
void test_low_interaction_is_modelled() {
    const double fs = 48000.0;
    PultecParamsRT b; b.lf_sel = 1; b.lf_boost = 8.f;
    PultecParamsRT a; a.lf_sel = 1; a.lf_atten = 7.f;
    PultecParamsRT ab = b; ab.lf_atten = 7.f;
    double dev = 0.0;
    for (double f = 15.0; f < 5000.0; f *= 1.1)
        dev = std::max(dev, std::fabs(mag_at(ab, f, fs) - (mag_at(b, f, fs) + mag_at(a, f, fs))));
    printf("[trick] 30 Hz boost 8 + atten 7: max |combined - dB sum| = %.2f dB\n", dev);
    assert(dev > 1.0);
}

void test_reactivation_clears_state() {
    PultecEq eq; eq.prepare(48000.0);
    PultecParamsRT p; p.lf_boost = 7.f;
    eq.set_params(p);
    std::vector<float> x(4096, 0.5f);
    eq.process(x.data(), nullptr, (int)x.size());
    p.lf_boost = 0.f; eq.set_params(p);          // all dials 0: stage idle
    p.lf_boost = 7.f; p.lf_sel = 2; eq.set_params(p);  // wake up
    std::vector<float> z(1, 0.f);
    eq.process(z.data(), nullptr, 1);
    assert(z[0] == 0.f);
    printf("[reactivate] waking from all-dials-0 starts from clean state\n");
}

}  // namespace

int main() {
    test_matches_fit_script();
    test_matches_measured_device();
    test_all_dials_zero_is_bit_transparent();
    test_stable_everywhere();
    test_process_matches_magnitude();
    test_low_interaction_is_modelled();
    test_reactivation_clears_state();
    printf("ALL PROGRAM EQ TESTS PASSED\n");
    return 0;
}
