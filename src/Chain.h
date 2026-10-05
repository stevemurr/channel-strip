#pragma once
#include "AutoEq.h"
#include "Clipper.h"
#include "Gate.h"
#include "Ott.h"
#include "Sections.h"

namespace strip {
// How each stage's parameters become its settings: the chain uses these, and so do the editor's graphs, so that what is
// drawn is what the DSP does.
GateSettings gateSettings(const Values& v);
OttSettings ottSettings(const Values& v);
ClipperSettings clipperSettings(const Values& v);

// What the editor shows of the signal.
struct Status {
    float inputPeak = 0, outputPeak = 0;      // roughly 0..1
    float gateReductionDb = 0;                // how far the gate is closed now, in dB (0 when open)
    float ottBandDb[3] {0, 0, 0};             // what each OTT band is doing now (negative: turned down)
    float clipOverDb = 0;                     // how far over its threshold the clipper's loudest sample was
    bool autoEqAvailable = false, autoEqAwake = false;
};

// Input trim, then the stages, then (optionally) a gain that matches the loudness to the dry's, the Mix against the dry
// signal, Output and Bypass. The stages run in this order:
//     [Gate and OTT if set to come before the EQ]  EQ -> Program EQ -> Auto EQ  [Gate and OTT if set to come after]  Clipper
// (the Gate first, whichever side of the EQ they are on). Each stage fades in and out as it is switched, and a stage that
// is off costs nothing. There is no latency anywhere in it.
class Chain {
public:
    static constexpr int chunk = AutoEq::blockSize;
    // Loads the Auto EQ models: not real-time safe, so call it from activate or earlier. False means the Auto EQ stage will
    // pass the signal through (and error() says why).
    bool loadAutoEq(const std::string& resourcesDir, const std::string& runtimeDir);
    const std::string& autoEqError() const noexcept { return autoEqError_; }
    void prepare(double rate);
    void reset() noexcept;
    void set(const Values& values, bool immediate = false) noexcept;
    // In place. `r` may not be null.
    void process(float* l, float* r, int n) noexcept;
    Status status() const noexcept;
    void autoEqCurve(float* out) const noexcept { autoEq_.curve(out); }
private:
    void runChunk(float* l, float* r, int n) noexcept;
    void runStage(uint32_t stage, float* l, float* r, int n) noexcept;
    void resetStage(uint32_t stage) noexcept;
    void buildOrder(const Values& v) noexcept;

    double rate_ = 48000;
    double inputGoal_ = 1, outputGoal_ = 1, mixGoal_ = 1, bypassGoal_ = 0;
    double inputNow_ = 1, outputNow_ = 1, mixNow_ = 1, bypassNow_ = 0;
    double smooth_ = .001, stageCoef_ = .002;
    std::array<uint32_t, StageCount> order_ {EqStage, ProgramStage, AutoEqStage, GateStage, OttStage, ClipStage};
    std::array<bool, StageCount> on_ {};
    std::array<bool, StageCount> running_ {};
    std::array<double, StageCount> weight_ {};
    // Auto gain: slow power averages of the dry signal and of what the stages made of it, and the gain that equalises them.
    bool autoOn_ = false;
    double dryPower_ = 0, wetPower_ = 0, autoGoal_ = 1, autoNow_ = 1, powerCoef_ = .0001, autoCoef_ = .0001, autoWeight_ = 0, autoWeightCoef_ = .001;
    float inputPeak_ = 0, outputPeak_ = 0;
    double peakDecay_ = .9998;

    Gate gate_;
    EqSection eq_;
    ProgramSection program_;
    AutoEq autoEq_;
    Ott ott_;
    Clipper clipper_;
    std::string autoEqError_;
};
} // namespace strip
