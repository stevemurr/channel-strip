#include "Chain.h"

namespace strip {
GateSettings gateSettings(const Values& v) {
    GateSettings s;
    s.thresholdDb = v[GateThreshold]; s.rangeDb = v[GateRange]; s.attackMs = v[GateAttack]; s.holdMs = v[GateHold];
    s.releaseMs = v[GateRelease]; s.hysteresisDb = v[GateHysteresis]; s.scHpfHz = v[GateScHpf];
    return s;
}
OttSettings ottSettings(const Values& v) {
    OttSettings s;
    s.depth = v[OttDepth]*.01; s.time = v[OttTime]*.01; s.upward = v[OttUpward]*.01; s.downward = v[OttDownward]*.01;
    s.floorDb = v[OttFloor]; s.inDb = v[OttIn]; s.outDb = v[OttOut];
    s.bandDb[0] = v[OttLow]; s.bandDb[1] = v[OttMid]; s.bandDb[2] = v[OttHigh];
    s.lowHz = v[OttXLow]; s.highHz = v[OttXHigh]; s.mix = v[OttMix]*.01;
    return s;
}
ClipperSettings clipperSettings(const Values& v) {
    ClipperSettings s;
    s.thresholdDb = v[ClipThreshold]; s.knee = v[ClipKnee]*.01; s.blend = v[ClipBlend]*.01; s.tilt = v[ClipTilt]*.01;
    s.lowHz = v[ClipXLow]; s.highHz = v[ClipXHigh]; s.oversampleStages = static_cast<int>(v[ClipOversample]);
    s.pcm = v[ClipPcm] >= .5; s.pcmCeilingDb = v[ClipPcmCeiling]; s.delta = v[ClipDelta] >= .5;
    s.wetGainDb = v[ClipWetGain]; s.mix = v[ClipMix]*.01;
    return s;
}

bool Chain::loadAutoEq(const std::string& resourcesDir, const std::string& runtimeDir) {
    autoEqError_.clear();
    return autoEq_.load(resourcesDir, runtimeDir, autoEqError_);
}

void Chain::prepare(double rate) {
    rate_ = rate;
    smooth_ = timeCoefficient(.02, rate);
    stageCoef_ = timeCoefficient(.012, rate);
    peakDecay_ = std::exp(-1/(.35*rate));
    powerCoef_ = timeCoefficient(.4, rate); autoCoef_ = timeCoefficient(.15, rate); autoWeightCoef_ = timeCoefficient(.03, rate);
    gate_.prepare(rate); eq_.prepare(rate); program_.prepare(rate); autoEq_.prepare(rate); ott_.prepare(rate); clipper_.prepare(rate);
    reset();
}

void Chain::resetStage(uint32_t stage) noexcept {
    switch (stage) {
    case GateStage: gate_.reset(); break;
    case EqStage: eq_.reset(); break;
    case ProgramStage: program_.reset(); break;
    case AutoEqStage: autoEq_.reset(); break;
    case OttStage: ott_.reset(); break;
    default: clipper_.reset(); break;
    }
}

void Chain::reset() noexcept {
    for (uint32_t s = 0; s < StageCount; ++s) { resetStage(s); weight_[s] = on_[s] ? 1 : 0; running_[s] = on_[s]; }
    inputNow_ = inputGoal_; outputNow_ = outputGoal_; mixNow_ = mixGoal_; bypassNow_ = bypassGoal_;
    inputPeak_ = outputPeak_ = 0;
    dryPower_ = wetPower_ = 0; autoGoal_ = autoNow_ = 1; autoWeight_ = autoOn_ ? 1 : 0;
}

void Chain::buildOrder(const Values& v) noexcept {
    std::array<uint32_t, StageCount> o;
    size_t i = 0;
    const bool gateBefore = v[GatePos] < .5, ottBefore = v[OttPos] < .5;
    if (gateBefore) o[i++] = GateStage;
    if (ottBefore) o[i++] = OttStage;
    o[i++] = EqStage; o[i++] = ProgramStage; o[i++] = AutoEqStage;
    if (!gateBefore) o[i++] = GateStage;
    if (!ottBefore) o[i++] = OttStage;
    o[i++] = ClipStage;
    order_ = o;
}

void Chain::set(const Values& v, bool immediate) noexcept {
    inputGoal_ = dbToGain(v[Input]); outputGoal_ = dbToGain(v[Output]);
    mixGoal_ = std::clamp(v[Mix], 0., 100.)*.01; bypassGoal_ = v[Bypass] >= .5 ? 1 : 0;
    autoOn_ = v[AutoGain] >= .5;
    buildOrder(v);
    const std::array<bool, StageCount> want {v[GateOn] >= .5, v[EqOn] >= .5, v[ProgramOn] >= .5, v[AutoEqOn] >= .5, v[OttOn] >= .5, v[ClipOn] >= .5};
    on_ = want;
    gate_.set(gateSettings(v)); eq_.set(v); program_.set(v);
    autoEq_.set(static_cast<int>(v[AutoEqClass]), v[AutoEqAmount]*.01, v[AutoEqRange]*.01, v[AutoEqFreeze] >= .5);
    ott_.set(ottSettings(v)); clipper_.set(clipperSettings(v));
    if (immediate) {
        inputNow_ = inputGoal_; outputNow_ = outputGoal_; mixNow_ = mixGoal_; bypassNow_ = bypassGoal_; autoWeight_ = autoOn_ ? 1 : 0;
        for (uint32_t s = 0; s < StageCount; ++s) { weight_[s] = on_[s] ? 1 : 0; running_[s] = on_[s]; }
    }
}

void Chain::runStage(uint32_t stage, float* l, float* r, int n) noexcept {
    switch (stage) {
    case GateStage: gate_.process(l, r, n); break;
    case EqStage: eq_.process(l, r, n); break;
    case ProgramStage: program_.process(l, r, n); break;
    case AutoEqStage: autoEq_.process(l, r, n); break;
    case OttStage: ott_.process(l, r, n); break;
    default: clipper_.process(l, r, n); break;
    }
}

void Chain::process(float* l, float* r, int n) noexcept {
    for (int offset = 0; offset < n; offset += chunk) runChunk(l+offset, r+offset, std::min(chunk, n-offset));
}

void Chain::runChunk(float* l, float* r, int n) noexcept {
    float dryL[chunk], dryR[chunk], tmpL[chunk], tmpR[chunk];
    for (int i = 0; i < n; ++i) { dryL[i] = l[i]; dryR[i] = r[i]; }
    for (int i = 0; i < n; ++i) {
        follow(inputNow_, inputGoal_, smooth_);
        l[i] *= static_cast<float>(inputNow_); r[i] *= static_cast<float>(inputNow_);
    }
    for (uint32_t pos = 0; pos < StageCount; ++pos) {
        const uint32_t s = order_[pos];
        const double goal = on_[s] ? 1. : 0.;
        if (goal == 0 && weight_[s] <= 0) {
            if (running_[s]) { resetStage(s); running_[s] = false; }
            continue;
        }
        running_[s] = true;
        if (goal == 1 && weight_[s] >= 1) { runStage(s, l, r, n); continue; }
        // Fading in or out: the stage runs on a copy and the two are crossfaded.
        for (int i = 0; i < n; ++i) { tmpL[i] = l[i]; tmpR[i] = r[i]; }
        runStage(s, l, r, n);
        for (int i = 0; i < n; ++i) {
            follow(weight_[s], goal, stageCoef_);
            const float w = static_cast<float>(weight_[s]);
            l[i] = (1-w)*tmpL[i]+w*l[i]; r[i] = (1-w)*tmpR[i]+w*r[i];
        }
    }
    // Auto gain: the stages' output is scaled to the loudness of the dry. Both are measured over 0.4 s and the gain glides
    // over 150 ms; it only learns while the dry is audible, and holds its last gain when the input stops. Limited to +/-24 dB.
    for (int i = 0; i < n; ++i) {
        const float dryNow = .5f*(dryL[i]*dryL[i]+dryR[i]*dryR[i]), wetNow = .5f*(l[i]*l[i]+r[i]*r[i]);
        dryPower_ += powerCoef_*(dryNow-dryPower_); wetPower_ += powerCoef_*(wetNow-wetPower_);
        if (dryPower_ > 1e-6 && wetPower_ > 1e-12) autoGoal_ = std::clamp(std::sqrt(dryPower_/wetPower_), .0631, 15.85);
        follow(autoNow_, autoGoal_, autoCoef_);
        follow(autoWeight_, autoOn_ ? 1. : 0., autoWeightCoef_);
        if (autoWeight_ > 0) { const float a = static_cast<float>(1+autoWeight_*(autoNow_-1)); l[i] *= a; r[i] *= a; }
    }
    // Mix blends the chain back against the dry; Output is the final level; Bypass takes the dry around all of it. Written as
    // (1-k)*a + k*b so that both ends are exact: Mix 0% and Bypass are the dry signal bit for bit.
    for (int i = 0; i < n; ++i) {
        follow(mixNow_, mixGoal_, smooth_); follow(outputNow_, outputGoal_, smooth_); follow(bypassNow_, bypassGoal_, smooth_);
        const float m = static_cast<float>(mixNow_), o = static_cast<float>(outputNow_), b = static_cast<float>(bypassNow_);
        float outL = ((1-m)*dryL[i]+m*l[i])*o, outR = ((1-m)*dryR[i]+m*r[i])*o;
        outL = (1-b)*outL+b*dryL[i]; outR = (1-b)*outR+b*dryR[i];
        l[i] = clean(outL); r[i] = clean(outR);
        const float pin = std::max(std::abs(dryL[i]), std::abs(dryR[i])), pout = std::max(std::abs(l[i]), std::abs(r[i]));
        inputPeak_ = std::max(pin, inputPeak_*static_cast<float>(peakDecay_));
        outputPeak_ = std::max(pout, outputPeak_*static_cast<float>(peakDecay_));
    }
}

Status Chain::status() const noexcept {
    Status s;
    s.inputPeak = inputPeak_; s.outputPeak = outputPeak_;
    s.gateReductionDb = gate_.gainReductionDb();
    for (int b = 0; b < 3; ++b) s.ottBandDb[b] = ott_.bandGainDb(b);
    s.clipOverDb = clipper_.overDb();
    s.autoEqAvailable = autoEq_.available(); s.autoEqAwake = autoEq_.awake();
    return s;
}
} // namespace strip
