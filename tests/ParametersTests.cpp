#include "Parameters.h"
#include "Test.h"
#include <cstring>
#include <set>
#include <string>

using namespace strip;

void layoutIsStable() {
    // The EQ's three banks are 16 parameters each, in a row, and the program EQ begins where they end.
    CHECK(EqKeyCount == 16 && bankCount == 3 && EqBankFirst+48 == ProgramOn);
    CHECK(eqParam(0, HpfOn) == EqBankFirst && eqParam(2, LpfHz) == ProgramOn-1);
    for (uint32_t id = EqBankFirst; id < ProgramOn; ++id) CHECK(eqParam(bankOf(id), eqKeyOf(id)) == id && bankOf(id) < bankCount);
    CHECK(Input == 0 && Output == 1 && Mix == 2 && ParamCount == 106);
    // Every id belongs to exactly one module and has a name.
    for (uint32_t id = 0; id < ParamCount; ++id) { CHECK(std::strlen(moduleOf(id)) > 0 && std::strlen(paramInfo(id).name) > 0); }
    CHECK(!std::strcmp(moduleOf(GateOn), "Gate") && !std::strcmp(moduleOf(eqParam(1, LfGain)), "EQ") && !std::strcmp(moduleOf(ProgramLowBoost), "Program EQ"));
    CHECK(!std::strcmp(moduleOf(AutoEqClass), "Auto EQ") && !std::strcmp(moduleOf(OttMix), "OTT") && !std::strcmp(moduleOf(ClipOn), "Clipper") && !std::strcmp(moduleOf(AutoGain), "Master"));
}

void infoIsConsistent() {
    std::set<std::string> names;
    for (uint32_t id = 0; id < ParamCount; ++id) {
        const auto p = paramInfo(id);
        CHECK(p.min < p.max && p.initial >= p.min && p.initial <= p.max);
        CHECK(!p.log || p.min > 0);
        if (p.stepped) CHECK(p.min == std::trunc(p.min) && p.max == std::trunc(p.max) && p.initial == std::trunc(p.initial));
        std::string name = std::string(moduleOf(id))+"/"+p.name;
        if (isEqBankParam(id)) name += std::string("/")+bankNames[bankOf(id)];
        CHECK(names.insert(name).second);                                 // module/name (and bank) is unique for a host
        int count = 0;
        if (const char* const* labels = choiceLabels(id, count)) { CHECK(p.stepped && count == static_cast<int>(p.max)+1); for (int i = 0; i < count; ++i) CHECK(labels[i] && *labels[i]); }
    }
    // Everything starts off: a fresh instance does nothing until a stage is switched on.
    const auto d = defaults();
    for (uint32_t s : {GateOn, EqOn, ProgramOn, AutoEqOn, OttOn, ClipOn}) CHECK(d[s] == 0);
    CHECK(d[Mix] == 100 && d[Input] == 0 && d[Output] == 0 && d[Bypass] == 0 && d[AutoGain] == 0);
    CHECK(d[GatePos] == 0 && d[OttPos] == 1);                              // gate first, the compressor after the EQs
    for (uint32_t b = 0; b < bankCount; ++b) CHECK(d[eqParam(b, LfGain)] == 0 && d[eqParam(b, HmfGain)] == 0 && d[eqParam(b, HpfOn)] == 0);
}

void sanitizeAndNormalize() {
    for (uint32_t id = 0; id < ParamCount; ++id) {
        const auto p = paramInfo(id);
        CHECK(sanitize(id, std::nan("")) == sanitize(id, p.initial));
        CHECK(sanitize(id, 1e30) == p.max && sanitize(id, -1e30) == p.min);
        CHECK(sanitize(id, sanitize(id, p.initial*.7+p.min*.3)) == sanitize(id, p.initial*.7+p.min*.3));
        if (p.stepped) CHECK(sanitize(id, p.min+.9) == p.min);
        for (double position : {0., .25, .5, .75, 1.}) {
            const double v = fromNormalized(id, position);
            CHECK(v >= p.min-1e-9 && v <= p.max+1e-9 && std::abs(toNormalized(id, v)-position) < 1e-9);
        }
    }
    CHECK(sanitize(ParamCount, 5) == 0);
}

// What is shown can be typed back: format, then parse, lands within the rounding of what was displayed.
void textRoundTrips() {
    for (uint32_t id = 0; id < ParamCount; ++id) {
        const auto p = paramInfo(id);
        for (double v : {p.min, p.initial, p.max, p.min+(p.max-p.min)*.37, p.min+(p.max-p.min)*.81}) {
            const double value = sanitize(id, v);
            char text[64] {}; double parsed = -1e9;
            CHECK(formatValue(text, sizeof(text), id, value) > 0);
            if (!parseValue(id, text, parsed)) { std::cerr << "cannot parse \"" << text << "\" for \"" << moduleOf(id) << "/" << p.name << "\" (" << id << ")\n"; CHECK(false); }
            // Choices come back exactly; knobs to within the rounding of what was displayed (a % shows whole numbers, a kHz two decimals).
            const double tolerance = p.stepped ? 0 : std::max(p.max-p.min > 30 ? .6 : .06, std::abs(value)*.012);
            if (std::abs(parsed-value) > tolerance) { std::cerr << "\"" << text << "\" read back as " << parsed << ", was " << value << " (" << moduleOf(id) << "/" << p.name << ")\n"; CHECK(false); }
        }
    }
}

void textIsStrict() {
    double v = 0;
    CHECK(!parseValue(Mix, "abc", v) && !parseValue(Mix, "", v) && !parseValue(Mix, "50 garbage", v) && !parseValue(Mix, "nan", v) && !parseValue(Mix, "1 2", v) && !parseValue(Mix, nullptr, v));
    CHECK(parseValue(Mix, "70", v) && v == 70 && parseValue(Mix, "70 %", v) && v == 70 && parseValue(Mix, "70%", v) && v == 70);
    CHECK(parseValue(Input, "-6 dB", v) && v == -6 && parseValue(Input, "+3", v) && v == 3 && parseValue(Output, "99", v) && v == 24);
    CHECK(parseValue(eqParam(0, HmfHz), "1.5k", v) && v == 1500 && parseValue(eqParam(2, HmfHz), "2 kHz", v) && v == 2000 && parseValue(eqParam(0, HpfHz), "80", v) && v == 80);
    CHECK(parseValue(GateRelease, "0.25 s", v) && v == 250 && parseValue(GateRelease, "120 ms", v) && v == 120 && parseValue(GateAttack, ".5", v) && v == .5);
    CHECK(parseValue(GateScHpf, "off", v) && v == 20 && parseValue(GateScHpf, "300", v) && v == 300);
    CHECK(parseValue(AutoEqClass, "vocals", v) && v == 2 && parseValue(AutoEqClass, "Full Mix", v) && v == 4 && !parseValue(AutoEqClass, "strings", v));
    CHECK(parseValue(EqVoicing, "broad", v) && v == 1 && parseValue(GatePos, "After EQ", v) && v == 1 && parseValue(ClipOversample, "8x", v) && v == 3);
    CHECK(parseValue(ProgramLowSel, "300 Hz", v) && v == 5 && parseValue(ProgramHighSel, "16 kHz", v) && v == 6 && parseValue(ProgramAttenSel, "10 kHz", v) && v == 3);
    CHECK(parseValue(eqParam(1, LfBell), "bell", v) && v == 1 && parseValue(eqParam(1, HfBell), "shelf", v) && v == 0 && parseValue(GateOn, "on", v) && v == 1);
    CHECK(parseValue(ClipTilt, "-40", v) && v == -40 && parseValue(ClipThreshold, "-3.5 dB", v) && v == -3.5);
    char text[64];
    formatValue(text, sizeof(text), eqParam(0, HfHz), 12000); CHECK(!std::strcmp(text, "12.00 kHz"));
    formatValue(text, sizeof(text), eqParam(0, LfGain), 3.25); CHECK(!std::strcmp(text, "+3.3 dB") || !std::strcmp(text, "+3.2 dB"));
    formatValue(text, sizeof(text), GateScHpf, 20); CHECK(!std::strcmp(text, "Off"));
    formatValue(text, sizeof(text), eqParam(2, LfBell), 0); CHECK(!std::strcmp(text, "Shelf"));
    formatValue(text, sizeof(text), ClipOversample, 2); CHECK(!std::strcmp(text, "4x"));
    formatValue(text, sizeof(text), ClipTilt, 25); CHECK(!std::strcmp(text, "+25 %"));
    char small[4] {'x', 'x', 'x', 'x'};
    formatValue(small, sizeof(small), eqParam(0, HfHz), 12000);
    CHECK(small[3] == 0);                                                  // a tiny buffer truncates rather than overruns
}

int main() {
    layoutIsStable(); infoIsConsistent(); sanitizeAndNormalize(); textRoundTrips(); textIsStrict();
    std::cout << "Parameters: layout, ranges, text conversion and strict parsing passed\n";
}
