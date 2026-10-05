#pragma once
#include "Dsp.h"
#include <atomic>
#include <memory>
#include <string>

namespace strip {
// Axon's neural Auto EQ. A small LSTM per signal class listens to the program (128 samples at a time, level-normalised by
// a half-second peak envelope) and says what 64 mel-spaced bands should do to balance it; a zero-latency bank of minimum-
// phase peaking filters, one per band, applies that, separately on each channel.
//
// There is no added latency: audio streams straight through the filters, and each finished block of 128 input samples is
// handed to the controller, whose answer takes effect from the next block. The curve moves slowly by design (the filters
// smooth it over about 25 ms), so a block of lag is inaudible.
//
// If the models or the ONNX Runtime library are missing the stage reports it and passes the signal through: the rest of
// the plugin is unaffected.
class AutoEq {
public:
    static constexpr int blockSize = 128, curvePoints = 96, classCount = 5;
    AutoEq();
    ~AutoEq();
    AutoEq(const AutoEq&) = delete;
    AutoEq& operator=(const AutoEq&) = delete;

    // Opens ONNX Runtime from `runtimeDir` (the bundle's Frameworks) and loads the five class models from the plugin's
    // Resources directory. Not real-time safe; once is enough.
    bool load(const std::string& resourcesDir, const std::string& runtimeDir, std::string& error);
    bool available() const noexcept;
    void prepare(double rate);
    void reset() noexcept;
    // class: 0 bass, 1 drums, 2 vocals, 3 other, 4 full mix. amount and range 0..1. Frozen holds the last curve.
    void set(int cls, double amount, double range, bool frozen) noexcept;
    void process(float* l, float* r, int n) noexcept;
    bool awake() const noexcept;
    // The left channel's curve in dB at curvePoints log-spaced frequencies from 20 Hz to 20 kHz (as of a moment ago).
    void curve(float* out) const noexcept;
    static double curveHz(int index) noexcept { return 20.*std::pow(1000., index/static_cast<double>(curvePoints-1)); }
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace strip
