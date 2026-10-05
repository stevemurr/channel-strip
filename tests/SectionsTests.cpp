#include "Signals.h"
#include "Sections.h"

// Runs a stereo pair through the EQ section in blocks of 77.
struct Pair { std::vector<float> l, r; };
Pair through(EqSection& eq, Pair x) {
    for (size_t i = 0; i < x.l.size(); i += 77) eq.process(x.l.data()+i, x.r.data()+i, static_cast<int>(std::min<size_t>(77, x.l.size()-i)));
    return x;
}
Values eqOn(std::initializer_list<std::pair<uint32_t, double>> list, double voicing = 0) {
    Values v = defaults();
    v[EqOn] = 1; v[EqVoicing] = voicing;
    for (const auto& [id, value] : list) v[id] = sanitize(id, value);
    return v;
}
double gainDbAt(const Values& v, uint32_t bank, double hz, double rate = 48000) {
    EqSection eq; eq.prepare(rate); eq.set(v);
    const auto in = sine(hz, .1, 1.5, rate);
    Pair x {in, in};
    // The bank under test acts on the component it is named for.
    if (bank == 2) for (size_t i = 0; i < x.r.size(); ++i) x.r[i] = -x.l[i];
    const auto y = through(eq, x);
    const auto& out = y.l;
    return db(amplitudeAt(out, 24000, 72000, hz, rate)/amplitudeAt(in, 24000, 72000, hz, rate));
}

// Every band flat and every filter off: the EQ is the input, bit for bit, in both voicings.
void flatIsTransparent() {
    for (double voicing : {0., 1.}) {
        EqSection eq; eq.prepare(48000); eq.set(eqOn({}, voicing));
        Rng rng;
        Pair x; for (int i = 0; i < 20000; ++i) { x.l.push_back(rng.bipolar()); x.r.push_back(rng.bipolar()); }
        const auto y = through(eq, x);
        CHECK(y.l == x.l && y.r == x.r);
    }
    ProgramSection program; program.prepare(48000); program.set(defaults());
    Rng rng;
    std::vector<float> l, r; for (int i = 0; i < 20000; ++i) { l.push_back(rng.bipolar()); r.push_back(rng.bipolar()); }
    auto pl = l, pr = r;
    for (size_t i = 0; i < pl.size(); i += 77) program.process(pl.data()+i, pr.data()+i, static_cast<int>(std::min<size_t>(77, pl.size()-i)));
    CHECK(pl == l && pr == r);                                         // every dial at 0
}

// The gain a band is set to is the gain it makes, in both voicings, and the response the editor draws is the response heard.
void bandsDoWhatTheyAreSetTo() {
    struct Case { const char* name; Values v; double hz; double classic; };
    const Case cases[] {
        {"HMF +9 dB at 3 kHz", eqOn({{eqParam(0, HmfGain), 9}, {eqParam(0, HmfHz), 3000}, {eqParam(0, HmfQ), 1}}), 3000, 9},
        {"LMF -6 dB at 500 Hz", eqOn({{eqParam(0, LmfGain), -6}, {eqParam(0, LmfHz), 500}, {eqParam(0, LmfQ), 1}}), 500, -6},
        {"LF shelf +6 dB at 100 Hz (at 30 Hz)", eqOn({{eqParam(0, LfGain), 6}, {eqParam(0, LfHz), 100}}), 30, 6},
        {"HF shelf -6 dB at 8 kHz (at 18 kHz)", eqOn({{eqParam(0, HfGain), -6}, {eqParam(0, HfHz), 8000}}), 18000, -6},
        {"LF bell +8 dB at 120 Hz", eqOn({{eqParam(0, LfGain), 8}, {eqParam(0, LfHz), 120}, {eqParam(0, LfBell), 1}}), 120, 8},
    };
    for (const Case& test : cases) {
        EqSection eq; eq.prepare(48000); eq.set(test.v);
        const double heard = gainDbAt(test.v, 0, test.hz), drawn = eq.magnitudeDb(0, test.hz);
        std::printf("EQ classic, %-38s: heard %+.2f dB, drawn %+.2f dB (set %+.1f)\n", test.name, heard, drawn, test.classic);
        CHECK(std::abs(heard-drawn) < .15 && std::abs(heard-test.classic) < 1.5);
        Values broad = test.v; broad[EqVoicing] = 1;
        EqSection eb; eb.prepare(48000); eb.set(broad);
        const double heardBroad = gainDbAt(broad, 0, test.hz), drawnBroad = eb.magnitudeDb(0, test.hz);
        std::printf("EQ broad,   %-38s: heard %+.2f dB, drawn %+.2f dB\n", test.name, heardBroad, drawnBroad);
        CHECK(std::abs(heardBroad-drawnBroad) < .15);
    }
    // The filters: an HPF at 200 Hz takes a lot off 40 Hz and nothing off 5 kHz; the LPF the other way.
    const auto hp = eqOn({{eqParam(0, HpfOn), 1}, {eqParam(0, HpfHz), 200}}), lp = eqOn({{eqParam(0, LpfOn), 1}, {eqParam(0, LpfHz), 3000}});
    CHECK(gainDbAt(hp, 0, 40) < -20 && std::abs(gainDbAt(hp, 0, 5000)) < .2);
    CHECK(gainDbAt(lp, 0, 14000) < -20 && std::abs(gainDbAt(lp, 0, 300)) < .2);
    // The two voicings are not the same EQ.
    Values a = cases[0].v, b = a; b[EqVoicing] = 1;
    CHECK(std::abs(EqSection::resolve(a, 0).hmf_q-EqSection::resolve(b, 0).hmf_q) < 1e-6);        // the same knobs...
    EqSection ea, eb; ea.prepare(48000); eb.prepare(48000); ea.set(a); eb.set(b);
    CHECK(std::abs(ea.magnitudeDb(0, 6000)-eb.magnitudeDb(0, 6000)) > .3);                          // ...a different curve
}

// Three independent banks: Mid acts on (L+R)/2 only, Side on (L-R)/2 only, Stereo on each channel.
void banksActOnTheirOwnComponent() {
    const double rate = 48000;
    const auto tone = sine(1000, .1, 1.5, rate);
    auto levelOf = [&](const Values& v, bool side) {
        EqSection eq; eq.prepare(rate); eq.set(v);
        Pair x {tone, tone};
        if (side) for (size_t i = 0; i < x.r.size(); ++i) x.r[i] = -tone[i];
        const auto y = through(eq, x);
        return db(amplitudeAt(y.l, 24000, 72000, 1000, rate)/amplitudeAt(tone, 24000, 72000, 1000, rate));
    };
    const Values mid = eqOn({{eqParam(1, HmfGain), 10}, {eqParam(1, HmfHz), 1000}, {eqParam(1, HmfQ), 1}});
    const Values sideBank = eqOn({{eqParam(2, HmfGain), 10}, {eqParam(2, HmfHz), 1000}, {eqParam(2, HmfQ), 1}});
    const Values stereo = eqOn({{eqParam(0, HmfGain), 10}, {eqParam(0, HmfHz), 1000}, {eqParam(0, HmfQ), 1}});
    std::printf("EQ banks at 1 kHz +10 dB: Mid bank lifts a mid signal %+.1f dB and a side signal %+.1f dB; Side bank lifts mid %+.1f, side %+.1f; Stereo bank mid %+.1f, side %+.1f\n",
                levelOf(mid, false), levelOf(mid, true), levelOf(sideBank, false), levelOf(sideBank, true), levelOf(stereo, false), levelOf(stereo, true));
    CHECK(levelOf(mid, false) > 8 && std::abs(levelOf(mid, true)) < .05);
    CHECK(levelOf(sideBank, true) > 8 && std::abs(levelOf(sideBank, false)) < .05);
    CHECK(levelOf(stereo, false) > 8 && levelOf(stereo, true) > 8);
}

// The program EQ: the dials do what they say, with the low boost and cut interacting, and the response drawn is the one heard.
void programEq() {
    const double rate = 48000;
    auto level = [&](const Values& v, double hz) {
        ProgramSection p; p.prepare(rate); p.set(v);
        const auto in = sine(hz, .1, 1.5, rate);
        auto l = in, r = in;
        for (size_t i = 0; i < l.size(); i += 77) p.process(l.data()+i, r.data()+i, static_cast<int>(std::min<size_t>(77, l.size()-i)));
        return db(amplitudeAt(l, 24000, 72000, hz, rate)/amplitudeAt(in, 24000, 72000, hz, rate));
    };
    Values boost = defaults(); boost[ProgramLowSel] = 3; boost[ProgramLowBoost] = 8;                       // 100 Hz, boost 8
    Values both = boost; both[ProgramLowAtten] = 6;
    Values high = defaults(); high[ProgramHighSel] = 3; high[ProgramHighBoost] = 7; high[ProgramBandwidth] = 5;
    Values cut = defaults(); cut[ProgramAttenSel] = 2; cut[ProgramHighAtten] = 8;
    ProgramSection p; p.prepare(rate); p.set(boost);
    const double boosted = level(boost, 80), bothAt = level(both, 80), highAt = level(high, 8000), cutAt = level(cut, 12000);
    std::printf("program EQ: low boost 8 at 100 Hz gives %+.1f dB at 80 Hz (drawn %+.1f); with atten 6 as well %+.1f dB; high boost 7 at 8 kHz %+.1f dB; atten 8 above 5 kHz %+.1f dB at 12 kHz\n",
                boosted, p.magnitudeDb(80), bothAt, highAt, cutAt);
    CHECK(boosted > 5 && std::abs(boosted-p.magnitudeDb(80)) < .3);
    CHECK(highAt > 4 && cutAt < -3);
    CHECK(std::abs(bothAt-boosted) > 1.5);                              // boosting and cutting together is not the boost alone
    // Resolved settings read the dials as the selectors they are.
    Values sel = defaults(); sel[ProgramLowSel] = 6; sel[ProgramHighSel] = 0; sel[ProgramAttenSel] = 4;
    const auto r = ProgramSection::resolve(sel);
    CHECK(r.lf_sel == 6 && r.hf_sel == 0 && r.hfa_sel == 4);
}

int main() {
    flatIsTransparent(); bandsDoWhatTheyAreSetTo(); banksActOnTheirOwnComponent(); programEq();
    std::cout << "Sections: flat is transparent, bands do what they are set to in both voicings, banks act on their component, program EQ passed\n";
}
