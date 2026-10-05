#pragma once
#include "Parameters.h"
#include "axon/pultec_eq.hpp"
#include "axon/ssl_channel_eq.hpp"

namespace strip {
// The channel EQ from Axon: three independent banks (Stereo, then Mid, then Side), each with HPF, LF, LMF, HMF, HF
// and LPF, in either of two voicings (Classic: textbook cascade, Broad: fitted to measured console curves).
// Minimum-phase IIR, no latency. A bank whose bands are all flat costs only the filters' multiplies.
class EqSection {
public:
    void prepare(double rate) noexcept { for (auto& b : banks_) b.prepare(rate); rate_ = rate; }
    void reset() noexcept { for (auto& b : banks_) b.reset(); }
    void set(const Values& v) noexcept;
    void process(float* l, float* r, int n) noexcept { for (auto& b : banks_) b.process(l, r, n); }
    // The bank's own response in dB (a bank's Mid and Side curves apply to those components, not to left and right).
    double magnitudeDb(uint32_t bank, double hz) const noexcept { return banks_[bank].magnitude_db(hz); }
    static nablafx::SslEqParamsRT resolve(const Values& v, uint32_t bank) noexcept;
private:
    double rate_ = 48000;
    std::array<nablafx::SslChannelEq, bankCount> banks_;
};

// The program EQ from Axon: a passive tube program EQ (EQP-1A style) modelled from measured curves: stepped
// frequencies, 0-10 dials, and the interacting low boost and attenuation. With every dial at 0 it is exactly the input.
class ProgramSection {
public:
    void prepare(double rate) noexcept { eq_.prepare(rate); }
    void reset() noexcept { eq_.reset(); }
    void set(const Values& v) noexcept { eq_.set_params(resolve(v)); }
    void process(float* l, float* r, int n) noexcept { eq_.process(l, r, n); }
    double magnitudeDb(double hz) const noexcept { return eq_.magnitude_db(hz); }
    static nablafx::PultecParamsRT resolve(const Values& v) noexcept;
private:
    nablafx::PultecEq eq_;
};
} // namespace strip
