#include "Signals.h"
#include "Chain.h"
#include <chrono>

#ifndef STRIP_RESOURCES
#error "STRIP_RESOURCES must point at the resources directory"
#endif
#ifndef STRIP_RUNTIME
#error "STRIP_RUNTIME must point at the directory holding libonnxruntime.dylib"
#endif

using Setting = std::pair<uint32_t, double>;
Values settings(std::initializer_list<Setting> list) {
    Values v = defaults();
    for (const auto& [id, value] : list) v[id] = sanitize(id, value);
    return v;
}
// Owned by a pointer so a Chain (which holds the loaded models) is never copied.
std::unique_ptr<Chain> make(const Values& v, double rate = 48000) {
    auto c = std::make_unique<Chain>();
    std::string error;
    if (!c->loadAutoEq(STRIP_RESOURCES, STRIP_RUNTIME)) { std::cerr << "cannot load the models: " << c->autoEqError() << '\n'; std::exit(1); }
    c->prepare(rate); c->set(v, true);
    return c;
}
struct Stereo2 { std::vector<float> l, r; };
Stereo2 process(Chain& c, Stereo2 x, int block = 128) {
    for (size_t i = 0; i < x.l.size(); i += static_cast<size_t>(block)) c.process(x.l.data()+i, x.r.data()+i, static_cast<int>(std::min<size_t>(static_cast<size_t>(block), x.l.size()-i)));
    return x;
}
Stereo2 stereo(const std::vector<float>& l, const std::vector<float>& r) { return {l, r}; }
Stereo2 same(const std::vector<float>& x) { return {x, x}; }
double levelDb(const std::vector<float>& x, double fromSeconds, double rate = 48000) { return db(rms(x, static_cast<size_t>(fromSeconds*rate), x.size())); }

Values everything() {
    Values v = defaults();
    for (uint32_t s : {GateOn, EqOn, ProgramOn, AutoEqOn, OttOn, ClipOn}) v[s] = 1;
    v[GateThreshold] = -60; v[eqParam(0, LfGain)] = 3; v[eqParam(1, HmfGain)] = -2; v[eqParam(2, HfGain)] = 2; v[ProgramLowBoost] = 4; v[ProgramHighBoost] = 3;
    v[ClipThreshold] = -3; v[ClipBlend] = 50; v[OttDepth] = 60;
    return v;
}

// Everything off, Mix 100% and no gain: the signal passes untouched, bit for bit, with the Auto EQ asleep.
void neutralIsTransparent() {
    auto c = make(defaults());
    Rng rng;
    Stereo2 x; for (int i = 0; i < 50000; ++i) { x.l.push_back(rng.bipolar()); x.r.push_back(rng.bipolar()); }
    const auto y = process(*c, x, 100);
    CHECK(y.l == x.l && y.r == x.r);
}

void gainsMixAndBypass() {
    const auto in = noise(8000, .3f, 2);
    auto level = [&](Values v) { auto c = make(v); return levelDb(process(*c, same(in)).l, .05)-levelDb(in, .05); };
    CHECK(std::abs(level(settings({{Input, 6}}))-6) < .01 && std::abs(level(settings({{Output, -9}}))+9) < .01);
    // With Mix at 0 the dry comes through whatever the stages do, and the input trim does not touch it.
    Values wet = everything(); wet[Mix] = 0; wet[Input] = 12;
    auto dry = make(wet);
    const auto d = process(*dry, same(in));
    CHECK(d.l == in && d.r == in);
    // Bypass is the dry too, and takes Output with it.
    Values bypassed = everything(); bypassed[Bypass] = 1; bypassed[Output] = 12;
    auto b = make(bypassed);
    const auto y = process(*b, same(in));
    CHECK(y.l == in);
    // Toggling bypass crossfades: no jump.
    auto t = make(everything());
    float previous = 0; double worst = 0;
    for (size_t i = 0; i < 48000; i += 100) {
        if (i % 12000 == 6000) { Values v = everything(); v[Bypass] = (i/12000) % 2 == 0 ? 1 : 0; t->set(v); }
        auto x = sine(110, .3, 100./48000, 48000, 2*pi*110*static_cast<double>(i)/48000);
        auto r = x;
        t->process(x.data(), r.data(), 100);
        for (float v : x) { if (i > 1000) worst = std::max(worst, static_cast<double>(std::abs(v-previous))); previous = v; }
    }
    CHECK(worst < .15);
}

// A stage placed before the EQ hears the signal as it comes in; after it, as the EQ has left it.
void orderFollowsThePositions() {
    const double rate = 48000;
    // A -52 dB tone, and an EQ that lifts it by 18 dB: a gate at -40 dB shuts on it before the EQ, and opens after.
    Values v = settings({{GateOn, 1}, {EqOn, 1}, {GateThreshold, -40}, {GateRange, 60}, {GateRelease, 20}, {GateHold, 0},
                         {eqParam(0, HmfGain), 18}, {eqParam(0, HmfHz), 3000}, {eqParam(0, HmfQ), .7}});
    const auto in = sine(3000, dbToGain(-52), 1., rate);
    auto outLevel = [&](double pos) { Values w = v; w[GatePos] = pos; auto c = make(w); return levelDb(process(*c, same(in)).l, .5)-levelDb(in, .5); };
    const double before = outLevel(0), after = outLevel(1);
    std::printf("order: gate before the EQ %.1f dB, after the EQ %.1f dB (the EQ adds 18)\n", before, after);
    CHECK(before < -30 && after > 12);
    // The same for the OTT: it compresses the tone harder after the EQ has made it louder.
    Values o = settings({{OttOn, 1}, {EqOn, 1}, {OttDepth, 100}, {eqParam(0, HmfGain), 18}, {eqParam(0, HmfHz), 3000}, {eqParam(0, HmfQ), .7}});
    const auto loud = sine(3000, dbToGain(-34), 2., rate);
    auto ottLevel = [&](double pos) { Values w = o; w[OttPos] = pos; auto c = make(w); return levelDb(process(*c, same(loud)).l, 1.)-levelDb(loud, 1.); };
    const double preOtt = ottLevel(0), postOtt = ottLevel(1);
    std::printf("order: OTT before the EQ changes the level by %+.1f dB, after the EQ %+.1f dB\n", preOtt, postOtt);
    CHECK(std::abs(preOtt-postOtt) > 5);
}

// Each stage fades in and out: toggling it under a steady tone never steps further than a click would.
void stagesAreSmooth() {
    for (uint32_t stage : {GateOn, EqOn, ProgramOn, AutoEqOn, OttOn, ClipOn}) {
        Values v = everything();
        v[stage] = 0;
        auto c = make(v);
        double worst = 0; float previous = 0;
        for (size_t i = 0; i < 48000*3; i += 100) {
            if (i % 12000 == 0 && i > 0) { v[stage] = (i/12000) % 2; c->set(v); }
            auto x = sine(150, .3, 100./48000, 48000, 2*pi*150*static_cast<double>(i)/48000);
            auto r = x;
            c->process(x.data(), r.data(), 100);
            for (float s : x) { CHECK(std::isfinite(s)); if (i > 1000) worst = std::max(worst, static_cast<double>(std::abs(s-previous))); previous = s; }
        }
        std::printf("toggling %-11s: largest step between samples %.3f (the tone alone steps %.3f)\n", moduleOf(stage), worst, .3*2*pi*150/48000);
        CHECK(worst < .25);
    }
}

// Auto gain: with it on, the strip comes out as loud as the dry, whatever the stages do to the level.
void autoGainMatchesTheDry() {
    const double rate = 48000;
    const auto in = noise(static_cast<size_t>(rate*6), .25f, 4);
    auto measure = [&](Values v, bool on) {
        v[AutoGain] = on ? 1 : 0;
        auto c = make(v);
        const auto y = process(*c, same(in), 256);
        return levelDb(y.l, 4)-levelDb(in, 4);
    };
    struct Case { const char* name; Values v; };
    const Case cases[] {
        {"clipper at -24 dB", settings({{ClipOn, 1}, {ClipThreshold, -24}, {ClipKnee, 0}})},
        {"OTT at full depth", settings({{OttOn, 1}, {OttDepth, 100}, {OttOut, 9}})},
        {"gate, 12 dB of range", settings({{GateOn, 1}, {GateThreshold, -16}, {GateRange, 12}, {GateHold, 5}})},
        {"EQ lows +12 dB", settings({{EqOn, 1}, {eqParam(0, LfGain), 12}, {eqParam(0, LfHz), 300}})},
        {"program EQ", settings({{ProgramOn, 1}, {ProgramLowBoost, 8}, {ProgramHighBoost, 8}})},
        {"everything on", everything()},
    };
    for (const Case& test : cases) {
        const double off = measure(test.v, false), on = measure(test.v, true);
        std::printf("auto gain, %-26s: %+.1f dB without, %+.2f dB with\n", test.name, off, on);
        CHECK(std::abs(on) < .75);
    }
    Values changed = cases[0].v; changed[Mix] = 100; changed[Output] = -6;
    CHECK(std::abs(measure(changed, true)+6) < .75);
}

// The whole strip, Auto EQ included, must not depend on how the host chops up the audio.
void blockSizeIndependence() {
    const Values v = everything();
    const auto l = noise(48000*2, .3f, 6), r = noise(48000*2, .3f, 7);
    auto ref = make(v);
    const auto reference = process(*ref, stereo(l, r), 128);
    for (int block : {1, 33, 100, 127, 129, 480, 1000, 4096}) {
        auto c = make(v);
        const auto out = process(*c, stereo(l, r), block);
        CHECK(out.l == reference.l && out.r == reference.r);
    }
    CHECK(reference.l != l);
}

void resetAndStability() {
    // reset() makes it a fresh chain again: same input, same output, to the bit.
    const Values v = everything();
    const auto l = noise(30000, .4f, 8), r = noise(30000, .4f, 9);
    auto a = make(v), fresh = make(v);
    process(*a, stereo(l, r));
    a->reset(); a->set(v, true);
    const auto x = process(*a, stereo(l, r)), y = process(*fresh, stereo(l, r));
    CHECK(x.l == y.l && x.r == y.r);
    // Harsh settings at every sample rate: finite and bounded.
    for (double rate : {44100., 48000., 96000., 192000.}) {
        Values w = everything();
        w[OttDepth] = 100; w[OttTime] = 100; w[OttIn] = 12; w[ClipThreshold] = -24; w[ClipKnee] = 100; w[ClipOversample] = 4; w[ClipBlend] = 100; w[ClipTilt] = 100;
        w[eqParam(0, LfGain)] = 18; w[eqParam(0, HfGain)] = 18; w[eqParam(1, LmfGain)] = 18; w[eqParam(2, HmfGain)] = 18; w[ProgramLowBoost] = 10; w[ProgramHighBoost] = 10; w[AutoGain] = 1;
        auto c = make(w, rate);
        const auto n = noise(static_cast<size_t>(rate*2), .8f, 12);
        const auto out = process(*c, same(n), 256);
        float peak = 0;
        for (float s : out.l) { CHECK(std::isfinite(s)); peak = std::max(peak, std::abs(s)); }
        CHECK(peak < 100);
    }
    // Parameters moving while it runs, a different value every chunk, do not break it.
    auto c = make(everything());
    Rng rng;
    for (int i = 0; i < 400; ++i) {
        Values w = everything();
        for (uint32_t id = 0; id < ParamCount; ++id) w[id] = fromNormalized(id, static_cast<double>(rng.next()));
        c->set(w);
        auto n = noise(128, .5f, static_cast<uint32_t>(i)), m = n;
        c->process(n.data(), m.data(), 128);
        for (float s : n) CHECK(std::isfinite(s));
    }
}

void speed() {
    using clock = std::chrono::steady_clock;
    auto time = [&](Chain& c) {
        const auto in = noise(48000, .3f, 9);
        double best = 1e9;
        for (int pass = 0; pass < 5; ++pass) {
            auto l = in, r = in;
            const auto start = clock::now();
            for (size_t i = 0; i < l.size(); i += 128) c.process(l.data()+i, r.data()+i, 128);
            best = std::min(best, std::chrono::duration<double>(clock::now()-start).count());
        }
        return best;
    };
    auto all = make(everything()), off = make(defaults());
    const double busy = time(*all), idle = time(*off);
    std::printf("speed: one second of stereo audio takes %.1f ms with every stage on (%.0fx real time), %.2f ms with everything off\n", busy*1000, 1/busy, idle*1000);
#if defined(NDEBUG) && !defined(STRIP_SANITIZED)
    CHECK(1/busy > 8);
#endif
    CHECK(idle < busy*.1);
}

int main() {
    neutralIsTransparent(); gainsMixAndBypass(); orderFollowsThePositions(); stagesAreSmooth(); autoGainMatchesTheDry();
    blockSizeIndependence(); resetAndStability(); speed();
    std::cout << "Chain: transparency, gain/mix/bypass, stage order, smooth toggling, auto gain, block-size independence, reset and stability passed\n";
}
