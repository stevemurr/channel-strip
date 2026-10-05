#include "Signals.h"
#include "Clipper.h"
#include "Gate.h"
#include "Ott.h"

// ---------------------------------------------------------------- gate
Gate makeGate(const GateSettings& s, double rate = 48000) { Gate g; g.prepare(rate); g.set(s); return g; }

// A burst of sine with a silence either side: loud (-10 dB) in the middle, quiet (-70 dB) outside.
std::vector<float> burst(double loudDb, double quietDb, double rate = 48000, double hz = 440) {
    std::vector<float> x;
    for (auto part : {std::pair<double, double> {quietDb, .3}, {loudDb, .3}, {quietDb, .6}}) {
        const auto s = sine(hz, dbToGain(part.first), part.second, rate);
        x.insert(x.end(), s.begin(), s.end());
    }
    return x;
}

void gateOpensAndCloses() {
    const double rate = 48000;
    GateSettings s; s.thresholdDb = -40; s.rangeDb = 50; s.attackMs = .5; s.holdMs = 20; s.releaseMs = 80; s.hysteresisDb = 3;
    Gate g = makeGate(s);
    const auto in = burst(-10, -70);
    const auto out = run(g, in);
    auto level = [&](double from, double to, const std::vector<float>& x) { return db(rms(x, static_cast<size_t>(from*rate), static_cast<size_t>(to*rate))); };
    const double quietBefore = level(.1, .25, out)-level(.1, .25, in), loud = level(.35, .55, out)-level(.35, .55, in), quietAfter = level(.9, 1.1, out)-level(.9, 1.1, in);
    std::printf("gate: %.1f dB below the threshold before the burst, %.2f dB during it, %.1f dB after\n", quietBefore, loud, quietAfter);
    CHECK(std::abs(quietBefore+50) < 2 && std::abs(loud) < .2 && std::abs(quietAfter+50) < 2);
    // The attack: within a few milliseconds of the burst the gain is back to unity.
    const size_t start = static_cast<size_t>(.3*rate);
    const double rising = db(rms(out, start+static_cast<size_t>(.005*rate), start+static_cast<size_t>(.015*rate))/rms(in, start+static_cast<size_t>(.005*rate), start+static_cast<size_t>(.015*rate)));
    CHECK(rising > -1);
    // The hold: for 20 ms after the burst it is still open (the gain fell -50 dB only after that, over the release).
    const size_t end = static_cast<size_t>(.6*rate);
    const double during = db(rms(out, end+static_cast<size_t>(.002*rate), end+static_cast<size_t>(.015*rate))/rms(in, end+static_cast<size_t>(.002*rate), end+static_cast<size_t>(.015*rate)));
    const double later = db(rms(out, end+static_cast<size_t>(.3*rate), end+static_cast<size_t>(.31*rate))/rms(in, end+static_cast<size_t>(.3*rate), end+static_cast<size_t>(.31*rate)));
    std::printf("gate: gain %.1f dB in the hold, %.1f dB 300 ms later\n", during, later);
    CHECK(during > -3 && later < -45);
}

void gateHysteresisHoldAndLink() {
    const double rate = 48000;
    // Between the close level and the threshold it stays open once open, and stays shut once shut.
    GateSettings s; s.thresholdDb = -30; s.rangeDb = 60; s.hysteresisDb = 6; s.holdMs = 0; s.attackMs = .1; s.releaseMs = 20;
    auto middle = [&](double precedingDb) {
        Gate g = makeGate(s);
        std::vector<float> in = sine(500, dbToGain(precedingDb), .3, rate), tail = sine(500, dbToGain(-33), .3, rate);
        in.insert(in.end(), tail.begin(), tail.end());
        const auto out = run(g, in);
        return db(rms(out, static_cast<size_t>(.5*rate), static_cast<size_t>(.6*rate))/rms(in, static_cast<size_t>(.5*rate), static_cast<size_t>(.6*rate)));
    };
    const double afterLoud = middle(-10), afterQuiet = middle(-60);
    std::printf("gate hysteresis: a -33 dB signal (threshold -30, close -36): %.1f dB after loud, %.1f dB after quiet\n", afterLoud, afterQuiet);
    CHECK(afterLoud > -1 && afterQuiet < -40);
    // Linked stereo: the louder channel holds both open, and both get the same gain.
    Gate g = makeGate(GateSettings {});
    auto loud = sine(300, .5, .3, rate), quiet = sine(300, dbToGain(-70), .3, rate);
    for (size_t i = 0; i < loud.size(); i += 100) g.process(loud.data()+i, quiet.data()+i, 100);
    CHECK(rms(quiet, 14400-2400, 14400) > rms(sine(300, dbToGain(-70), .05, rate), 0, 2400)*.9);          // the quiet side was not gated alone
    // The sidechain high-pass keeps rumble from opening it: 50 Hz at -20 dB with the filter at 300 Hz stays shut.
    GateSettings hp; hp.thresholdDb = -30; hp.scHpfHz = 300; hp.rangeDb = 50; hp.attackMs = .1; hp.releaseMs = 20; hp.holdMs = 0;
    Gate gh = makeGate(hp);
    const auto rumble = run(gh, sine(50, dbToGain(-24), 1., rate));
    CHECK(db(rms(rumble, 24000, 48000)/rms(sine(50, dbToGain(-24), 1., rate), 24000, 48000)) < -20);
    Gate open = makeGate(GateSettings {}); GateSettings off; off.rangeDb = 0; open.set(off);
    const auto same = run(open, sine(80, .3, .5, rate));
    CHECK(rms(same, 0, same.size()) > rms(sine(80, .3, .5, rate), 0, same.size())*.999);                  // Range 0 is transparent
}

// ---------------------------------------------------------------- OTT
Ott makeOtt(const OttSettings& s, double rate = 48000) { Ott o; o.prepare(rate); o.set(s); return o; }
double levelOf(const std::vector<float>& x, double fromS, double rate = 48000) { return db(rms(x, static_cast<size_t>(fromS*rate), x.size())); }

void ottCompressesFromBothSides() {
    const double rate = 48000;
    OttSettings s; s.depth = 1; s.time = .8;
    // Three levels of the same mid-band tone: quiet, middling and loud. A compressor from both sides narrows the spread.
    double inLevel[3], outLevel[3];
    int k = 0;
    for (double d : {-52., -32., -8.}) {
        Ott o = makeOtt(s);
        const auto in = sine(1000, dbToGain(d), 2., rate);
        const auto out = run(o, in);
        inLevel[k] = levelOf(in, 1.); outLevel[k] = levelOf(out, 1.); ++k;
    }
    std::printf("OTT: levels in %.1f / %.1f / %.1f dB, out %.1f / %.1f / %.1f dB\n", inLevel[0], inLevel[1], inLevel[2], outLevel[0], outLevel[1], outLevel[2]);
    CHECK(outLevel[0] > inLevel[0]+8);                              // the quiet one is turned up
    CHECK(outLevel[2] < inLevel[2]-4);                              // the loud one is turned down
    CHECK(outLevel[2]-outLevel[0] < (inLevel[2]-inLevel[0])*.55);   // so the 44 dB between them has come down a lot
    // Depth 0 is no dynamics at all: the level comes through at any input level, the band gains being 0 dB.
    OttSettings flat; flat.depth = 0;
    for (double d : {-50., -20., -3.}) {
        Ott o = makeOtt(flat);
        const auto in = sine(1000, dbToGain(d), 1.5, rate);
        const auto out = run(o, in);
        CHECK(std::abs(levelOf(out, .5)-levelOf(in, .5)) < .05);
    }
    // The floor: a signal far below it is not lifted; with the floor out of the way it is.
    OttSettings lowFloor; lowFloor.depth = 1; lowFloor.floorDb = -90;
    OttSettings highFloor = lowFloor; highFloor.floorDb = -60;
    const auto hiss = sine(1000, dbToGain(-78), 2., rate);
    Ott a = makeOtt(lowFloor), b = makeOtt(highFloor);
    const double lifted = levelOf(run(a, hiss), 1.)-levelOf(hiss, 1.), held = levelOf(run(b, hiss), 1.)-levelOf(hiss, 1.);
    std::printf("OTT floor: a -78 dB signal is lifted %.1f dB with the floor at -90, %.1f dB at -60\n", lifted, held);
    CHECK(lifted > 8 && held < 1);
}

void ottBandsTimeAndMix() {
    const double rate = 48000;
    // Band gains are per band: +12 dB on the lows lifts a 40 Hz tone 12 dB (no dynamics) and leaves a 4 kHz tone alone.
    OttSettings s; s.depth = 0; s.bandDb[0] = 12;
    Ott o = makeOtt(s), p = makeOtt(s);
    const auto low = sine(40, .1, 1.5, rate), high = sine(4000, .1, 1.5, rate);
    CHECK(std::abs(levelOf(run(o, low), .5)-levelOf(low, .5)-12) < .3 && std::abs(levelOf(run(p, high), .5)-levelOf(high, .5)) < .3);
    // Mix 0 is the unprocessed bands, flat in level; the in and out gains do what they say on the wet.
    OttSettings dry; dry.depth = 1; dry.mix = 0; dry.inDb = 12;
    Ott d = makeOtt(dry);
    const auto tone = sine(700, .2, 1.5, rate);
    CHECK(std::abs(levelOf(run(d, tone), .5)-levelOf(tone, .5)) < .05);
    OttSettings out6; out6.depth = 0; out6.outDb = -6;
    Ott q = makeOtt(out6);
    CHECK(std::abs(levelOf(run(q, tone), .5)-levelOf(tone, .5)+6) < .05);
    // Time: fast settles quicker than slow after a step up in level.
    auto settle = [&](double time) {
        OttSettings t; t.depth = 1; t.time = time;
        Ott e = makeOtt(t);
        auto x = sine(1000, dbToGain(-45), .5, rate), loud = sine(1000, dbToGain(-6), 1.5, rate);
        x.insert(x.end(), loud.begin(), loud.end());
        const auto y = run(e, x);
        // time after the step until the output envelope is within 3 dB of its final level
        const double finalDb = levelOf(y, 1.8);
        for (size_t i = 24000; i < y.size(); i += 240) if (std::abs(db(rms(y, i, i+240))-finalDb) < 3 && std::abs(db(rms(y, i+240, i+480))-finalDb) < 3) return static_cast<double>(i-24000)/rate;
        return 9.;
    };
    const double fast = settle(1), slow = settle(0);
    std::printf("OTT time: settles in %.3f s at Time 100%%, %.3f s at 0%%\n", fast, slow);
    CHECK(fast < slow*.5);
    // Stability: loud noise at the most extreme settings is finite and bounded, mono and stereo.
    OttSettings wild; wild.depth = 1; wild.time = 1; wild.inDb = 24; wild.outDb = 24; wild.bandDb[0] = wild.bandDb[1] = wild.bandDb[2] = 24; wild.floorDb = -90;
    Ott w = makeOtt(wild);
    auto n = noise(96000, .9f, 3), m = noise(96000, .9f, 4);
    float peak = 0;
    for (size_t i = 0; i < n.size(); i += 128) w.process(n.data()+i, m.data()+i, 128);
    for (float v : n) { CHECK(std::isfinite(v)); peak = std::max(peak, std::abs(v)); }
    CHECK(peak < .9*dbToGain(72)*1.5);                          // +24 dB in, band and out: the most it can ever add
}

// ---------------------------------------------------------------- clipper
Clipper makeClipper(const ClipperSettings& s, double rate = 48000) { Clipper c; c.prepare(rate); c.set(s); return c; }

void clipperCurve() {
    const double T = .5;
    // Hard clip: the identity below the ceiling, the ceiling above, odd.
    CHECK(Clipper::curve(.3, T, 0) == .3 && Clipper::curve(.9, T, 0) == T && Clipper::curve(-.9, T, 0) == -T);
    // A knee: continuous, smooth, never above the ceiling, and under the line inside it.
    double previous = 0;
    for (double x = 0; x < 2; x += .001) {
        const double y = Clipper::curve(x, T, .6);
        CHECK(y <= T+1e-12 && y >= previous-1e-12 && y <= x+1e-12);
        previous = y;
    }
    CHECK(Clipper::curve(.3*T, T, .6) == .3*T);                          // below T-w (here .2) untouched
    CHECK(Clipper::curve(T, T, .6) < T && Clipper::curve(T, T, .6) > .8*T);
    CHECK(std::abs(Clipper::curve(1.7*T+1e-9, T, .6)-T) < 1e-6);        // reaches the ceiling at T+w
}

// Under the threshold the clipper is exactly the input with no oversampling, and level-exact (within a fraction of a dB
// across the band) with it; the delta is silent, and Mix 0 is the input.
void clipperIsTransparentBelowThreshold() {
    const double rate = 48000;
    ClipperSettings s; s.thresholdDb = 0; s.knee = .3; s.oversampleStages = 0;
    Clipper c = makeClipper(s);
    const auto quiet = sine(900, .2, .5, rate);
    const auto out = run(c, quiet);
    for (size_t i = 0; i < out.size(); ++i) CHECK(std::abs(out[i]-quiet[i]) < 1e-6f);
    ClipperSettings d = s; d.delta = true;
    Clipper cd = makeClipper(d);
    for (float v : run(cd, quiet)) CHECK(std::abs(v) < 1e-6f);
    for (int stages : {1, 2, 3, 4}) {
        ClipperSettings o = s; o.oversampleStages = stages;
        for (double hz : {100., 2000., 9000., 15000.}) {
            Clipper co = makeClipper(o);
            const auto in = sine(hz, .2, 1., rate);
            const auto y = run(co, in);
            CHECK(std::abs(db(amplitudeAt(y, 24000, 48000, hz, rate)/amplitudeAt(in, 24000, 48000, hz, rate))) < .05);
        }
    }
    ClipperSettings m = s; m.thresholdDb = -30; m.mix = 0;
    Clipper cm = makeClipper(m);
    const auto loud = sine(900, .8, .5, rate);
    for (float v : run(cm, loud)) CHECK(std::isfinite(v));
    const auto dry = run(cm, loud);
    for (size_t i = 0; i < dry.size(); ++i) CHECK(std::abs(dry[i]-loud[i]) < 1e-6f);                       // Mix 0
}

void clipperClips() {
    const double rate = 48000;
    ClipperSettings s; s.thresholdDb = -12; s.knee = 0; s.oversampleStages = 2;
    Clipper c = makeClipper(s);
    const auto in = sine(700, .9, 1., rate);
    const auto out = run(c, in);
    float peak = 0; for (size_t i = 12000; i < out.size(); ++i) peak = std::max(peak, std::abs(out[i]));
    const double T = dbToGain(-12);
    std::printf("clipper: -12 dB threshold (%.3f), peak out %.3f, overshoot %.2f dB\n", T, static_cast<double>(peak), db(peak/T));
    CHECK(peak < T*1.12 && peak > T*.9);
    CHECK(std::abs(c.overDb()-11.1) < .5);                            // 0.9 against 0.251: the loudest sample was 11.1 dB over
    // A knee rounds the corners: the low harmonics stay, the upper ones (what makes a hard clip fizz) fall away.
    auto harmonic = [&](double knee, int h) {
        ClipperSettings k = s; k.knee = knee; k.thresholdDb = -6;
        Clipper ck = makeClipper(k);
        const auto y = run(ck, sine(1000, 1., 1., rate));
        return db(amplitudeAt(y, 24000, 48000, 1000.*h, rate)/amplitudeAt(y, 24000, 48000, 1000, rate));
    };
    const double hard7 = harmonic(0, 7), soft7 = harmonic(.6, 7), hard9 = harmonic(0, 9), soft9 = harmonic(.6, 9);
    std::printf("clipper: 7th harmonic %.1f dBc with a hard knee, %.1f with a wide one; 9th %.1f against %.1f\n", hard7, soft7, hard9, soft9);
    CHECK(soft7 < hard7-15 && soft9 < hard9-15 && std::abs(harmonic(.6, 3)-harmonic(0, 3)) < 3);
    // Wet gain and PCM ceiling.
    ClipperSettings g = s; g.wetGainDb = 6;
    Clipper cg = makeClipper(g);
    const auto outg = run(cg, in);
    CHECK(std::abs(db(rms(outg, 12000, 48000)/rms(out, 12000, 48000))-6) < .2);
    ClipperSettings p = s; p.thresholdDb = 0; p.pcm = true; p.pcmCeilingDb = -3; p.knee = 0; p.wetGainDb = 12;
    Clipper cp = makeClipper(p);
    const auto outp = run(cp, in);
    float ppeak = 0; for (float v : outp) ppeak = std::max(ppeak, std::abs(v));
    CHECK(ppeak <= dbToGain(-3)+1e-6f);
}

// Hard clipping makes harmonics that fall by only 6 dB an octave. Oversampling and the anti-aliased clip have to keep
// what folds back from landing as inharmonic tones.
void clipperDoesNotAlias() {
    const double rate = 48000;
    struct Case { double f0; int stages; double limit; };
    for (const Case& test : {Case {1003, 2, -55}, Case {2503, 2, -48}, Case {5003, 2, -40}, Case {5003, 3, -48}, Case {5003, 0, -10}}) {
        ClipperSettings s; s.thresholdDb = -24; s.knee = 0; s.oversampleStages = test.stages;
        Clipper c = makeClipper(s);
        const auto y = run(c, sine(test.f0, .6, 1., rate));
        constexpr size_t n = 32768;
        const auto sp = spectrum(y, 8000, n);
        const double bin = rate/static_cast<double>(n);
        double fundamental = 0, worst = 0, worstAt = 0;
        for (size_t i = 0; i < sp.size(); ++i) if (std::abs(static_cast<double>(i)*bin-test.f0) < 4*bin) fundamental = std::max(fundamental, sp[i]);
        for (size_t i = 0; i < sp.size(); ++i) {
            const double hz = static_cast<double>(i)*bin;
            if (hz < 200 || hz > 16000) continue;
            double nearest = 1e9;
            for (int k = 1; k*test.f0 < 24000; ++k) nearest = std::min(nearest, std::abs(hz-k*test.f0));
            if (nearest < 12*bin) continue;
            if (sp[i] > worst) { worst = sp[i]; worstAt = hz; }
        }
        std::printf("clipper %2dx, %.0f Hz tone, hard clip 24 dB over: strongest inharmonic component %.1f dBc (at %.0f Hz)\n",
                    1 << test.stages, test.f0, db(worst/fundamental), worstAt);
        CHECK(db(worst/fundamental) < test.limit);
    }
}

void clipperMultiband() {
    const double rate = 48000;
    // A bass tone and a hi-hat-ish tone together, both over the threshold: clipped as one signal, the loud bass chews
    // the highs (intermodulation); clipped per band it does not.
    auto both = [&]() { auto a = sine(80, .5, 1.5, rate), b = sine(6000, .3, 1.5, rate); for (size_t i = 0; i < a.size(); ++i) a[i] += b[i]; return a; };
    auto highAmplitude = [&](double blend, double tilt) {
        ClipperSettings s; s.thresholdDb = -12; s.knee = 0; s.blend = blend; s.tilt = tilt; s.oversampleStages = 2;
        Clipper c = makeClipper(s);
        const auto y = run(c, both());
        return amplitudeAt(y, 24000, 72000, 6000, rate);
    };
    const double whole = highAmplitude(0, 0), banded = highAmplitude(1, 0);
    std::printf("clipper multiband: the 6 kHz component is %.3f clipped as one signal, %.3f clipped per band\n", whole, banded);
    CHECK(banded > whole*1.3);
    // The tilt moves where it bites: positive clips the highs harder, negative the lows.
    const double highsHard = highAmplitude(1, 1), highsEasy = highAmplitude(1, -1);
    CHECK(highsEasy > highsHard*1.5);
    // Small signals pass through the split at the same level: no comb, whatever the blend.
    for (double blend : {0., .25, .5, 1.}) {
        ClipperSettings s; s.thresholdDb = 0; s.blend = blend; s.oversampleStages = 1;
        for (double hz : {60., 500., 3000., 12000.}) {
            Clipper c = makeClipper(s);
            const auto in = sine(hz, .1, 1., rate);
            const auto y = run(c, in);
            CHECK(std::abs(db(amplitudeAt(y, 24000, 48000, hz, rate)/amplitudeAt(in, 24000, 48000, hz, rate))) < .1);
        }
    }
}

void clipperDeltaAndMono() {
    const double rate = 48000;
    ClipperSettings s; s.thresholdDb = -12; s.knee = .2; s.oversampleStages = 2;
    const auto in = sine(500, .8, 1., rate);
    Clipper a = makeClipper(s);
    ClipperSettings d = s; d.delta = true;
    Clipper b = makeClipper(d);
    const auto clipped = run(a, in), delta = run(b, in);
    // What it keeps and what it removes add up to the input (both went through the same oversampling).
    ClipperSettings plain = s; plain.thresholdDb = 0; plain.knee = 0;
    Clipper c = makeClipper(plain);
    const auto through = run(c, in);
    double worst = 0;
    for (size_t i = 12000; i < in.size(); ++i) worst = std::max(worst, static_cast<double>(std::abs(clipped[i]+delta[i]-through[i])));
    std::printf("clipper delta: clipped + delta differs from the unclipped pass by at most %.2e\n", worst);
    CHECK(worst < 1e-4 && rms(delta, 12000, 48000) > .05);
    // Stereo channels are independent and mono (no right channel) works.
    Clipper st = makeClipper(s), mono = makeClipper(s);
    auto l = in, r = sine(500, .2, 1., rate), m = in;
    for (size_t i = 0; i < l.size(); i += 128) { const int n = static_cast<int>(std::min<size_t>(128, l.size()-i)); st.process(l.data()+i, r.data()+i, n); mono.process(m.data()+i, nullptr, n); }
    for (size_t i = 0; i < l.size(); ++i) CHECK(l[i] == m[i]);
    CHECK(rms(r, 12000, 48000) < rms(l, 12000, 48000));
}

void clipperStability() {
    for (int stages : {0, 2, 4}) for (double blend : {0., 1.}) {
        ClipperSettings s; s.thresholdDb = -24; s.knee = 1; s.blend = blend; s.tilt = 1; s.oversampleStages = stages; s.wetGainDb = 24;
        Clipper c = makeClipper(s, stages == 4 ? 96000 : 44100);
        auto n = noise(44100, 1.f, 9), m = noise(44100, 1.f, 10);
        for (size_t i = 0; i < n.size(); i += 64) c.process(n.data()+i, m.data()+i, static_cast<int>(std::min<size_t>(64, n.size()-i)));
        float peak = 0;
        for (float v : n) { CHECK(std::isfinite(v)); peak = std::max(peak, std::abs(v)); }
        CHECK(peak < 30);
    }
}

int main() {
    gateOpensAndCloses(); gateHysteresisHoldAndLink();
    ottCompressesFromBothSides(); ottBandsTimeAndMix();
    clipperCurve(); clipperIsTransparentBelowThreshold(); clipperClips(); clipperDoesNotAlias(); clipperMultiband(); clipperDeltaAndMono(); clipperStability();
    std::cout << "Dynamics: gate, OTT and clipper passed\n";
}
