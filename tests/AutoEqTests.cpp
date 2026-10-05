#include "Signals.h"
#include "AutoEq.h"
#include <chrono>

#ifndef STRIP_RESOURCES
#error "STRIP_RESOURCES must point at the resources directory"
#endif
#ifndef STRIP_RUNTIME
#error "STRIP_RUNTIME must point at the directory holding libonnxruntime.dylib"
#endif

// Noise in three tonal colors: pink-ish (what music tends toward), dark (all lows) and bright (all highs).
std::vector<float> colored(const char* color, size_t n, uint32_t seed) {
    auto x = noise(n, .5f, seed);
    std::vector<float> y(n);
    float a = 0, b = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!std::strcmp(color, "dark")) { a += .02f*(x[i]-a); b += .02f*(a-b); y[i] = 3.f*b; }
        else if (!std::strcmp(color, "bright")) { y[i] = .8f*(x[i]-a); a = x[i]; }
        else { a = .97f*a+.03f*x[i]; b = .8f*b+.2f*a; y[i] = 2.5f*b+.2f*x[i]; }
    }
    return y;
}

AutoEq& shared() {
    static AutoEq* eq = [] {
        auto* e = new AutoEq();
        std::string error;
        const auto start = std::chrono::steady_clock::now();
        if (!e->load(STRIP_RESOURCES, STRIP_RUNTIME, error)) { std::cerr << "cannot load the models: " << error << '\n'; std::exit(1); }
        std::printf("auto EQ: five models loaded in %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count());
        return e;
    }();
    return *eq;
}

// Runs a signal through (fresh state) in blocks of `block`; returns the output.
std::vector<float> through(AutoEq& eq, std::vector<float> in, int block, int cls = 4, double amount = 1, double range = 1, bool frozen = false, double rate = 48000) {
    eq.prepare(rate);
    eq.set(cls, amount, range, frozen);
    std::vector<float> right = in;
    for (size_t i = 0; i < in.size(); i += static_cast<size_t>(block)) {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(block), in.size()-i));
        eq.process(in.data()+i, right.data()+i, n);
    }
    return in;
}
double curveDifference(const float* a, const float* b) {
    double sum = 0; for (int i = 0; i < AutoEq::curvePoints; ++i) sum += (a[i]-b[i])*(a[i]-b[i]);
    return std::sqrt(sum/AutoEq::curvePoints);
}

// First, before anything has loaded the runtime: with no ONNX Runtime library the stage says so and passes the signal
// through, and a later try with the right place still works.
void missingRuntimeFailsCleanly() {
    AutoEq eq;
    std::string error;
    CHECK(!eq.load(STRIP_RESOURCES, "/nonexistent/frameworks", error) && !eq.available());
    CHECK(error.find("libonnxruntime") != std::string::npos);
    eq.prepare(48000); eq.set(4, 1, 1, false);
    auto x = noise(4000, .3f, 5), y = x, r = x;
    eq.process(y.data(), r.data(), 4000);
    CHECK(x == y);
    std::printf("auto EQ: with no runtime library it reports \"%s\" and passes the signal through\n", error.c_str());
    std::string later;
    CHECK(eq.load(STRIP_RESOURCES, STRIP_RUNTIME, later) && eq.available());                       // and the failure was not remembered
}

void loadsOrFailsCleanly() {
    AutoEq& eq = shared();
    CHECK(eq.available());
    AutoEq missing;
    std::string error;
    CHECK(!missing.load("/nonexistent/place", STRIP_RUNTIME, error) && !error.empty() && !missing.available());
    // Unavailable: the signal passes untouched.
    missing.prepare(48000); missing.set(4, 1, 1, false);
    auto x = noise(4000, .3f, 5), y = x, r = x;
    missing.process(y.data(), r.data(), 4000);
    CHECK(x == y);
    std::printf("auto EQ: a missing model directory fails with \"%s\" and passes the signal through\n", error.c_str());
}

void passesThroughWhenOffOrFlat() {
    AutoEq& eq = shared();
    const auto in = colored("pink", 96000, 3);
    CHECK(through(eq, in, 128, 4, 0) == in);                         // amount 0: asleep, untouched
    CHECK(!eq.awake());
    CHECK(through(eq, in, 128, 4, 1, 0) == in);                      // range 0: every band flat, so the filters are the identity
}

// The curve moves with the material: dark and bright programs get different curves (Axon's tripwire is a 3 dB spread).
void followsTheProgram() {
    AutoEq& eq = shared();
    float curves[3][AutoEq::curvePoints];
    int k = 0;
    for (const char* color : {"pink", "dark", "bright"}) {
        through(eq, colored(color, 48000*6, 7), 512);
        eq.curve(curves[k++]);
    }
    const double darkVsBright = curveDifference(curves[1], curves[2]), darkVsPink = curveDifference(curves[0], curves[1]);
    double lowDark = 0, lowBright = 0, highDark = 0, highBright = 0;
    for (int i = 0; i < AutoEq::curvePoints; ++i) {
        const double hz = AutoEq::curveHz(i);
        if (hz < 300) { lowDark += curves[1][i]; lowBright += curves[2][i]; }
        if (hz > 4000) { highDark += curves[1][i]; highBright += curves[2][i]; }
    }
    std::printf("auto EQ: curves differ by %.1f dB rms between dark and bright material, %.1f between dark and pink\n", darkVsBright, darkVsPink);
    std::printf("auto EQ: the lows (under 300 Hz) are moved %+.0f dB in total on dark material against %+.0f on bright; the highs (over 4 kHz) %+.0f against %+.0f\n", lowDark, lowBright, highDark, highBright);
    CHECK(darkVsBright > 3 && darkVsPink > 3);
    // Dark material is told to come down in the lows and up in the highs, relative to bright material.
    CHECK(lowDark < lowBright && highDark > highBright);
}

// The output must not depend on how the host happens to chop up the audio.
void blockSizeIndependence() {
    AutoEq& eq = shared();
    const auto in = colored("pink", 48000*3, 11);
    const auto reference = through(eq, in, 128);
    for (int block : {1, 7, 64, 100, 127, 129, 480, 1024}) {
        const auto out = through(eq, in, block);
        CHECK(out == reference);
    }
    CHECK(reference != in);                                                // and it really is doing something
}

void classChangeFreezeAndMono() {
    AutoEq& eq = shared();
    // Changing class mid-stream does not click: the filters glide to the new curve.
    eq.prepare(48000); eq.set(0, 1, 1, false);
    auto x = colored("pink", 48000*4, 13);
    std::vector<float> r = x;
    float previous = 0, worst = 0, worstUnchanged = 0;
    double slew = 0;
    for (size_t i = 1; i < x.size(); ++i) slew = std::max(slew, static_cast<double>(std::abs(x[i]-x[i-1])));
    for (size_t i = 0; i < x.size(); i += 128) {
        if (i == 48000) eq.set(1, 1, 1, false);
        if (i == 96000) eq.set(2, 1, 1, false);
        const int n = static_cast<int>(std::min<size_t>(128, x.size()-i));
        eq.process(x.data()+i, r.data()+i, n);
    }
    for (size_t i = 1; i < x.size(); ++i) { worst = std::max(worst, std::abs(x[i]-x[i-1])); (void)previous; }
    (void)worstUnchanged;
    CHECK(worst < slew*6+.5);
    // Frozen holds the curve while the material changes; unfrozen follows.
    float held[AutoEq::curvePoints], after[AutoEq::curvePoints], live[AutoEq::curvePoints];
    eq.prepare(48000); eq.set(4, 1, 1, false);
    auto run = [&](std::vector<float> in, bool frozen) { eq.set(4, 1, 1, frozen); std::vector<float> rr = in; for (size_t i = 0; i < in.size(); i += 128) eq.process(in.data()+i, rr.data()+i, static_cast<int>(std::min<size_t>(128, in.size()-i))); };
    run(colored("dark", 48000*5, 21), false);
    run(colored("dark", 48000, 22), true);
    eq.curve(held);
    run(colored("bright", 48000*5, 23), true);
    eq.curve(after);
    run(colored("bright", 48000*5, 24), false);
    eq.curve(live);
    std::printf("auto EQ: frozen, the curve moved %.2f dB rms across a change of material; unfrozen, %.1f dB\n", curveDifference(held, after), curveDifference(after, live));
    CHECK(curveDifference(held, after) < .5 && curveDifference(after, live) > 2);
    // Mono (no right channel) works and matches the left channel of a stereo pair with identical channels.
    const auto in = colored("pink", 48000*2, 31);
    std::vector<float> mono = in, left = in, right = in;
    eq.prepare(48000); eq.set(4, 1, 1, false);
    for (size_t i = 0; i < mono.size(); i += 128) eq.process(mono.data()+i, nullptr, static_cast<int>(std::min<size_t>(128, mono.size()-i)));
    eq.prepare(48000); eq.set(4, 1, 1, false);
    for (size_t i = 0; i < left.size(); i += 128) eq.process(left.data()+i, right.data()+i, static_cast<int>(std::min<size_t>(128, left.size()-i)));
    CHECK(mono == left);
}

void sampleRatesAndStability() {
    AutoEq& eq = shared();
    for (double rate : {44100., 48000., 88200., 96000.}) {
        std::vector<float> loud = noise(static_cast<size_t>(rate*3), 1.f, 41);
        for (size_t i = static_cast<size_t>(rate); i < static_cast<size_t>(rate*1.5); ++i) loud[i] = 0;                  // a gap of silence
        const auto out = through(eq, loud, 256, 4, 1, 1, false, rate);
        float peak = 0;
        for (float v : out) { CHECK(std::isfinite(v)); peak = std::max(peak, std::abs(v)); }
        CHECK(peak < 12);
    }
    // Speed: one second of stereo.
    const auto in = colored("pink", 48000, 51);
    eq.prepare(48000); eq.set(4, 1, 1, false);
    std::vector<float> a = in, b = in;
    double best = 1e9;
    for (int pass = 0; pass < 5; ++pass) {
        const auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < a.size(); i += 128) eq.process(a.data()+i, b.data()+i, 128);
        best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count());
        a = in; b = in;
    }
    std::printf("auto EQ: one second of stereo takes %.1f ms (%.0fx real time)\n", best*1000, 1/best);
#if defined(NDEBUG) && !defined(STRIP_SANITIZED)
    CHECK(1/best > 20);
#endif
}

int main() {
    missingRuntimeFailsCleanly(); loadsOrFailsCleanly(); passesThroughWhenOffOrFlat(); followsTheProgram(); blockSizeIndependence(); classChangeFreezeAndMono(); sampleRatesAndStability();
    std::cout << "Auto EQ: loading, pass-through, following the program, block-size independence, class change, freeze, mono and stability passed\n";
}
