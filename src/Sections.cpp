#include "Sections.h"

namespace strip {
nablafx::SslEqParamsRT EqSection::resolve(const Values& v, uint32_t bank) noexcept {
    const auto get = [&](EqKey key) { return static_cast<float>(v[eqParam(bank, key)]); };
    nablafx::SslEqParamsRT e;
    e.mode = bank == 0 ? nablafx::SslEqMode::Stereo : bank == 1 ? nablafx::SslEqMode::Mid : nablafx::SslEqMode::Side;
    e.voicing = v[EqVoicing] >= .5 ? nablafx::EqVoicing::Amek : nablafx::EqVoicing::Ssl;
    e.eq_on = true;                                  // the bands are active whenever the stage runs
    e.hpf_on = get(HpfOn) >= .5f; e.hpf_hz = get(HpfHz); e.hpf_q = 0.70710678f;
    e.lpf_on = get(LpfOn) >= .5f; e.lpf_hz = get(LpfHz); e.lpf_q = 0.70710678f;
    e.lf_gain = get(LfGain); e.lf_hz = get(LfHz); e.lf_q = 0.70710678f; e.lf_bellmix = get(LfBell) >= .5f ? 1.f : 0.f;
    e.lmf_gain = get(LmfGain); e.lmf_hz = get(LmfHz); e.lmf_q = get(LmfQ);
    e.hmf_gain = get(HmfGain); e.hmf_hz = get(HmfHz); e.hmf_q = get(HmfQ);
    e.hf_gain = get(HfGain); e.hf_hz = get(HfHz); e.hf_q = 0.70710678f; e.hf_bellmix = get(HfBell) >= .5f ? 1.f : 0.f;
    e.harmonic_mix = 0.f;                            // Axon's Colour is not wired to anything (its issue #27); not carried over
    return e;
}

void EqSection::set(const Values& v) noexcept {
    for (uint32_t b = 0; b < bankCount; ++b) banks_[b].set_params(resolve(v, b));
}

nablafx::PultecParamsRT ProgramSection::resolve(const Values& v) noexcept {
    nablafx::PultecParamsRT p;
    p.lf_sel = static_cast<int>(v[ProgramLowSel]); p.lf_boost = static_cast<float>(v[ProgramLowBoost]); p.lf_atten = static_cast<float>(v[ProgramLowAtten]);
    p.hf_sel = static_cast<int>(v[ProgramHighSel]); p.hf_boost = static_cast<float>(v[ProgramHighBoost]); p.hf_bw = static_cast<float>(v[ProgramBandwidth]);
    p.hfa_sel = static_cast<int>(v[ProgramAttenSel]); p.hf_atten = static_cast<float>(v[ProgramHighAtten]);
    return p;
}
} // namespace strip
