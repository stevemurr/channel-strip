#pragma once
#include "Common.h"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace strip {
// IDs are persistent: append, never reorder. Everything is off until you turn it on.
enum Stage : uint32_t { GateStage, EqStage, ProgramStage, AutoEqStage, OttStage, ClipStage, StageCount };

enum Param : uint32_t {
    // ---- master
    Input, Output, Mix, Bypass, AutoGain,
    GatePos,       // 0: before the EQ section, 1: after it
    OttPos,        // 0: before the EQ section, 1: after it
    // ---- gate
    GateOn, GateThreshold, GateRange, GateAttack, GateHold, GateRelease, GateHysteresis, GateScHpf,
    // ---- EQ (three banks follow EqVoicing)
    EqOn, EqVoicing,
    EqBankFirst,
    // ---- program EQ
    ProgramOn = EqBankFirst+3*16, ProgramLowSel, ProgramLowBoost, ProgramLowAtten, ProgramHighSel, ProgramHighBoost,
    ProgramBandwidth, ProgramAttenSel, ProgramHighAtten,
    // ---- auto EQ (neural)
    AutoEqOn, AutoEqAmount, AutoEqClass, AutoEqRange, AutoEqFreeze,
    // ---- OTT multiband compressor
    OttOn, OttDepth, OttTime, OttUpward, OttDownward, OttFloor, OttIn, OttOut, OttLow, OttMid, OttHigh, OttXLow, OttXHigh, OttMix,
    // ---- clipper
    ClipOn, ClipThreshold, ClipKnee, ClipBlend, ClipTilt, ClipXLow, ClipXHigh, ClipOversample, ClipPcm, ClipPcmCeiling,
    ClipDelta, ClipWetGain, ClipMix,
    ParamCount
};

// One EQ bank = these 16 parameters, three banks (Stereo, Mid, Side) in a row.
enum EqKey : uint32_t { HpfOn, HpfHz, LfGain, LfHz, LfBell, LmfGain, LmfHz, LmfQ, HmfGain, HmfHz, HmfQ, HfGain, HfHz, HfBell, LpfOn, LpfHz, EqKeyCount };
inline constexpr uint32_t bankCount = 3;
inline constexpr uint32_t eqParam(uint32_t bank, EqKey key) { return EqBankFirst+bank*EqKeyCount+key; }
inline constexpr bool isEqBankParam(uint32_t id) { return id >= EqBankFirst && id < EqBankFirst+bankCount*EqKeyCount; }
inline constexpr uint32_t bankOf(uint32_t id) { return (id-EqBankFirst)/EqKeyCount; }
inline constexpr EqKey eqKeyOf(uint32_t id) { return static_cast<EqKey>((id-EqBankFirst)%EqKeyCount); }
static_assert(ProgramOn == EqBankFirst+bankCount*EqKeyCount, "the EQ banks end where the program EQ begins");

inline constexpr std::array<const char*, StageCount> stageNames {"Gate", "EQ", "Program EQ", "Auto EQ", "OTT", "Clipper"};
inline constexpr std::array<const char*, bankCount> bankNames {"Stereo", "Mid", "Side"};

struct ParamInfo {
    const char* name;
    const char* unit;
    double min, max, initial;
    bool stepped = false, log = false;
};

inline constexpr std::array<const char*, 2> positionLabels {"Before EQ", "After EQ"};
inline constexpr std::array<const char*, 2> voicingLabels {"Classic", "Broad"};
inline constexpr std::array<const char*, 5> classLabels {"Bass", "Drums", "Vocals", "Other", "Full Mix"};
inline constexpr std::array<const char*, 7> lowFreqLabels {"20 Hz", "30 Hz", "60 Hz", "100 Hz", "200 Hz", "300 Hz", "600 Hz"};
inline constexpr std::array<const char*, 7> highFreqLabels {"3 kHz", "4 kHz", "5 kHz", "8 kHz", "10 kHz", "12 kHz", "16 kHz"};
inline constexpr std::array<const char*, 5> attenFreqLabels {"3 kHz", "4 kHz", "5 kHz", "10 kHz", "20 kHz"};
inline constexpr std::array<const char*, 5> oversampleLabels {"Off", "2x", "4x", "8x", "16x"};
inline constexpr double lowFreqHz[7] {20, 30, 60, 100, 200, 300, 600};
inline constexpr double highFreqHz[7] {3000, 4000, 5000, 8000, 10000, 12000, 16000};
inline constexpr double attenFreqHz[5] {3000, 4000, 5000, 10000, 20000};

// Choices: the labels a stepped parameter shows. Null for everything else.
inline const char* const* choiceLabels(uint32_t id, int& count) {
    count = 0;
    switch (id) {
    case GatePos: case OttPos: count = 2; return positionLabels.data();
    case EqVoicing: count = 2; return voicingLabels.data();
    case AutoEqClass: count = 5; return classLabels.data();
    case ProgramLowSel: count = 7; return lowFreqLabels.data();
    case ProgramHighSel: count = 7; return highFreqLabels.data();
    case ProgramAttenSel: count = 5; return attenFreqLabels.data();
    case ClipOversample: count = 5; return oversampleLabels.data();
    default: return nullptr;
    }
}
inline bool isSwitch(uint32_t id) {
    switch (id) {
    case Bypass: case AutoGain: case GateOn: case EqOn: case ProgramOn: case AutoEqOn: case AutoEqFreeze: case OttOn: case ClipOn:
    case ClipPcm: case ClipDelta: return true;
    default: break;
    }
    if (isEqBankParam(id)) { const EqKey k = eqKeyOf(id); return k == HpfOn || k == LpfOn || k == LfBell || k == HfBell; }
    return false;
}
inline const char* moduleOf(uint32_t id) {
    if (id <= OttPos) return "Master";
    if (id <= GateScHpf) return stageNames[GateStage];
    if (id < ProgramOn) return stageNames[EqStage];
    if (id <= ProgramHighAtten) return stageNames[ProgramStage];
    if (id <= AutoEqFreeze) return stageNames[AutoEqStage];
    if (id <= OttMix) return stageNames[OttStage];
    return stageNames[ClipStage];
}

inline ParamInfo paramInfo(uint32_t id) {
    if (isEqBankParam(id)) {
        switch (eqKeyOf(id)) {
        case HpfOn: return {"HPF", "", 0, 1, 0, true};
        case HpfHz: return {"HPF Freq", "Hz", 20, 500, 80, false, true};
        case LfGain: return {"LF Gain", "dB", -18, 18, 0};
        case LfHz: return {"LF Freq", "Hz", 30, 600, 100, false, true};
        case LfBell: return {"LF Bell", "", 0, 1, 0, true};
        case LmfGain: return {"LMF Gain", "dB", -18, 18, 0};
        case LmfHz: return {"LMF Freq", "Hz", 60, 3000, 500, false, true};
        case LmfQ: return {"LMF Q", "", .1, 4, 1, false, true};
        case HmfGain: return {"HMF Gain", "dB", -18, 18, 0};
        case HmfHz: return {"HMF Freq", "Hz", 400, 20000, 3000, false, true};
        case HmfQ: return {"HMF Q", "", .1, 4, 1, false, true};
        case HfGain: return {"HF Gain", "dB", -18, 18, 0};
        case HfHz: return {"HF Freq", "Hz", 1500, 20000, 10000, false, true};
        case HfBell: return {"HF Bell", "", 0, 1, 0, true};
        case LpfOn: return {"LPF", "", 0, 1, 0, true};
        case LpfHz: return {"LPF Freq", "Hz", 3000, 22000, 20000, false, true};
        default: break;
        }
    }
    switch (id) {
    case Input: return {"Input", "dB", -24, 24, 0};
    case Output: return {"Output", "dB", -24, 24, 0};
    case Mix: return {"Mix", "%", 0, 100, 100};
    case Bypass: return {"Bypass", "", 0, 1, 0, true};
    case AutoGain: return {"Auto Gain", "", 0, 1, 0, true};
    case GatePos: return {"Gate Position", "", 0, 1, 0, true};
    case OttPos: return {"OTT Position", "", 0, 1, 1, true};

    case GateOn: return {"On", "", 0, 1, 0, true};
    case GateThreshold: return {"Threshold", "dB", -80, 0, -45};
    case GateRange: return {"Range", "dB", 0, 80, 40};
    case GateAttack: return {"Attack", "ms", .01, 50, .5, false, true};
    case GateHold: return {"Hold", "ms", 0, 500, 40};
    case GateRelease: return {"Release", "ms", 5, 2000, 150, false, true};
    case GateHysteresis: return {"Hysteresis", "dB", 0, 12, 3};
    case GateScHpf: return {"Sidechain HPF", "Hz", 20, 1000, 20, false, true};

    case EqOn: return {"On", "", 0, 1, 0, true};
    case EqVoicing: return {"Voicing", "", 0, 1, 0, true};

    case ProgramOn: return {"On", "", 0, 1, 0, true};
    case ProgramLowSel: return {"Low Freq", "", 0, 6, 3, true};
    case ProgramLowBoost: return {"Low Boost", "", 0, 10, 0};
    case ProgramLowAtten: return {"Low Atten", "", 0, 10, 0};
    case ProgramHighSel: return {"High Freq", "", 0, 6, 3, true};
    case ProgramHighBoost: return {"High Boost", "", 0, 10, 0};
    case ProgramBandwidth: return {"Bandwidth", "", 0, 10, 10};
    case ProgramAttenSel: return {"Atten Sel", "", 0, 4, 2, true};
    case ProgramHighAtten: return {"High Atten", "", 0, 10, 0};

    case AutoEqOn: return {"On", "", 0, 1, 0, true};
    case AutoEqAmount: return {"Amount", "%", 0, 100, 100};
    case AutoEqClass: return {"Class", "", 0, 4, 4, true};
    case AutoEqRange: return {"Range", "%", 0, 100, 100};
    case AutoEqFreeze: return {"Freeze", "", 0, 1, 0, true};

    case OttOn: return {"On", "", 0, 1, 0, true};
    case OttDepth: return {"Depth", "%", 0, 100, 70};
    case OttTime: return {"Time", "%", 0, 100, 50};
    case OttUpward: return {"Upward", "%", 0, 100, 100};
    case OttDownward: return {"Downward", "%", 0, 100, 100};
    case OttFloor: return {"Floor", "dB", -90, -30, -60};
    case OttIn: return {"In", "dB", -24, 24, 0};
    case OttOut: return {"Out", "dB", -24, 24, 0};
    case OttLow: return {"Low", "dB", -24, 24, 0};
    case OttMid: return {"Mid", "dB", -24, 24, 0};
    case OttHigh: return {"High", "dB", -24, 24, 0};
    case OttXLow: return {"Low/Mid", "Hz", 40, 600, 120, false, true};
    case OttXHigh: return {"Mid/High", "Hz", 1000, 12000, 2500, false, true};
    case OttMix: return {"Mix", "%", 0, 100, 100};

    case ClipOn: return {"On", "", 0, 1, 0, true};
    case ClipThreshold: return {"Threshold", "dB", -24, 0, -6};
    case ClipKnee: return {"Knee", "%", 0, 100, 25};
    case ClipBlend: return {"Multiband", "%", 0, 100, 0};
    case ClipTilt: return {"Tilt", "%", -100, 100, 0};
    case ClipXLow: return {"Low/Mid", "Hz", 50, 1000, 200, false, true};
    case ClipXHigh: return {"Mid/High", "Hz", 1000, 12000, 2500, false, true};
    case ClipOversample: return {"Oversampling", "", 0, 4, 2, true};
    case ClipPcm: return {"PCM Clip", "", 0, 1, 0, true};
    case ClipPcmCeiling: return {"PCM Ceiling", "dB", -12, 0, 0};
    case ClipDelta: return {"Delta", "", 0, 1, 0, true};
    case ClipWetGain: return {"Wet Gain", "dB", -24, 24, 0};
    case ClipMix: return {"Mix", "%", 0, 100, 100};
    default: return {"", "", 0, 0, 0};
    }
}

using Values = std::array<double, ParamCount>;
inline Values defaults() noexcept {
    Values values {};
    for (uint32_t i = 0; i < ParamCount; ++i) values[i] = paramInfo(i).initial;
    return values;
}
inline double sanitize(uint32_t id, double value) noexcept {
    if (id >= ParamCount) return 0;
    const auto p = paramInfo(id);
    if (!std::isfinite(value)) value = p.initial;
    value = std::clamp(value, p.min, p.max);
    return p.stepped ? std::trunc(value) : value;
}
// Knob position <-> value. Log parameters are exponential across their range.
inline double toNormalized(uint32_t id, double value) noexcept {
    const auto p = paramInfo(id);
    value = std::clamp(value, p.min, p.max);
    return p.log ? std::log(value/p.min)/std::log(p.max/p.min) : (value-p.min)/(p.max-p.min);
}
inline double fromNormalized(uint32_t id, double position) noexcept {
    const auto p = paramInfo(id);
    position = std::clamp(position, 0., 1.);
    return p.log ? p.min*std::pow(p.max/p.min, position) : p.min+(p.max-p.min)*position;
}

// ---------------------------------------------------------------- text
inline int formatValue(char* out, size_t capacity, uint32_t id, double value) {
    value = sanitize(id, value);
    int count = 0;
    if (const char* const* labels = choiceLabels(id, count)) return std::snprintf(out, capacity, "%s", labels[static_cast<size_t>(value)]);
    if (isSwitch(id)) {
        if (isEqBankParam(id) && (eqKeyOf(id) == LfBell || eqKeyOf(id) == HfBell)) return std::snprintf(out, capacity, "%s", value ? "Bell" : "Shelf");
        return std::snprintf(out, capacity, "%s", value ? "On" : "Off");
    }
    const auto p = paramInfo(id);
    if (!std::strcmp(p.unit, "Hz")) {
        if (id == GateScHpf && value <= p.min) return std::snprintf(out, capacity, "Off");
        return value >= 1000 ? std::snprintf(out, capacity, "%.2f kHz", value*.001) : std::snprintf(out, capacity, "%.0f Hz", value);
    }
    if (!std::strcmp(p.unit, "ms")) {
        if (value >= 1000) return std::snprintf(out, capacity, "%.2f s", value*.001);
        return value < 10 ? std::snprintf(out, capacity, "%.2f ms", value) : std::snprintf(out, capacity, "%.0f ms", value);
    }
    if (!std::strcmp(p.unit, "dB")) {
        const bool signedRange = p.min < 0 && p.max > 0;
        return signedRange ? std::snprintf(out, capacity, "%+.1f dB", value) : std::snprintf(out, capacity, "%.1f dB", value);
    }
    if (!std::strcmp(p.unit, "%")) return id == ClipTilt ? std::snprintf(out, capacity, "%+.0f %%", value) : std::snprintf(out, capacity, "%.0f %%", value);
    if (isEqBankParam(id) && (eqKeyOf(id) == LmfQ || eqKeyOf(id) == HmfQ)) return std::snprintf(out, capacity, "%.2f", value);
    return std::snprintf(out, capacity, "%.1f", value);                           // the program EQ's 0-10 dials
}

// The inverse: "1.5k", "-3 dB", "250 ms", "70%", "after eq", choice names.
inline bool parseValue(uint32_t id, const char* text, double& out) {
    if (!text || id >= ParamCount) return false;
    while (*text == ' ') ++text;
    if (!*text) return false;
    const auto equal = [&](const char* word) {
        const char* a = text; const char* b = word;
        while (*a && *b && std::tolower(static_cast<unsigned char>(*a)) == std::tolower(static_cast<unsigned char>(*b))) { ++a; ++b; }
        return !*b && (!*a);
    };
    int count = 0;
    if (const char* const* labels = choiceLabels(id, count)) {
        for (int i = 0; i < count; ++i) if (equal(labels[i])) { out = i; return true; }
    } else if (isSwitch(id)) {
        if (equal("on") || equal("bell")) { out = 1; return true; }
        if (equal("off") || equal("shelf")) { out = 0; return true; }
    }
    if (id == GateScHpf && equal("off")) { out = paramInfo(id).min; return true; }
    char* end = nullptr;
    double v = std::strtod(text, &end);
    if (end == text || !std::isfinite(v)) return false;
    while (*end == ' ') ++end;
    char unit[8] {};
    size_t length = 0;
    for (; end[length] && end[length] != ' '; ++length) { if (length >= sizeof(unit)-1) return false; unit[length] = static_cast<char>(std::tolower(static_cast<unsigned char>(end[length]))); }
    for (const char* rest = end+length; *rest; ++rest) if (*rest != ' ') return false;
    static const char* const units[] {"", "%", "hz", "khz", "k", "ms", "s", "db", "x"};
    bool known = false;
    for (const char* u : units) known = known || !std::strcmp(unit, u);
    if (!known) return false;
    if (!std::strcmp(unit, "k") || !std::strcmp(unit, "khz")) v *= 1000;
    if (!std::strcmp(unit, "s") && !std::strcmp(paramInfo(id).unit, "ms")) v *= 1000;   // seconds, for the parameters that are in ms
    out = sanitize(id, v);
    return true;
}
} // namespace strip
