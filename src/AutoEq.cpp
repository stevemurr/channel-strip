// ONNX Runtime is not linked: its library is opened when the models are loaded (see loadRuntime), so that the plugin
// scans and loads quickly and still loads, with the Auto EQ unavailable, if the library is missing. That is what
// ORT_API_MANUAL_INIT is for: the C++ wrapper then waits to be handed the API table.
#define ORT_API_MANUAL_INIT
#include "AutoEq.h"
#include "axon/iir_filterbank_eq.hpp"
#include "axon/meta.hpp"
#include "axon/ort_mini_session.hpp"
#include <array>
#include <dlfcn.h>
#include <mutex>
#include <vector>

namespace strip {
namespace {
constexpr const char* classDirs[AutoEq::classCount] {"auto_eq_bass", "auto_eq_drums", "auto_eq_vocals", "auto_eq_other", "auto_eq_full_mix"};
constexpr int maxBands = 64;
constexpr double envelopeSeconds = .5;               // the controller's peak-envelope decay, as in Axon
constexpr int curveEvery = 16;                       // blocks between refreshes of the published curve

// Opens the ONNX Runtime library in `dir` and hands its API table to the C++ wrapper. Once per process; instances share it.
bool loadRuntime(const std::string& dir, std::string& error) {
    static std::mutex mutex;
    static bool ready = false;
    std::lock_guard<std::mutex> lock(mutex);
    if (ready) return true;                               // a failure is not remembered: the next try may be given a better path
    const std::string path = dir+"/libonnxruntime.dylib";
    void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* why = dlerror();                      // reading it clears it: once only
        error = std::string("cannot open ")+path+": "+(why ? why : "unknown error");
        return false;
    }
    using GetBase = const OrtApiBase* (*)();
    auto* getBase = reinterpret_cast<GetBase>(dlsym(handle, "OrtGetApiBase"));
    const OrtApi* api = getBase ? getBase()->GetApi(ORT_API_VERSION) : nullptr;
    if (!api) { dlclose(handle); error = path+" is not a version of ONNX Runtime this plugin can use"; return false; }
    Ort::InitApi(api);
    ready = true;
    return true;
}
}

struct AutoEq::Impl {
    std::unique_ptr<Ort::Env> env;
    std::vector<nablafx::PluginMeta> metas;
    std::vector<std::unique_ptr<nablafx::OrtMiniSession>> sessions;
    nablafx::SpectralMaskEqParams geometry {};
    bool loaded = false, failed = false;
    int bands = 0;

    std::array<nablafx::IirFilterbankEq, 2> renderer;
    double rate = 48000;
    double envDecay = .99;
    // The class and controls now in force, and the ones the audio thread is using.
    std::atomic<int> wantClass {4};
    std::atomic<float> wantAmount {0}, wantRange {1};
    std::atomic<bool> wantFrozen {false};
    int cls = 4;
    float range = 1;
    double amountNow = 0;
    bool frozen = false, asleep = true;
    std::array<float, 2> peakEnv {};
    std::array<std::array<float, maxBands>, 2> params {}, held {};
    std::array<float, blockSize> stageL {}, stageR {}, wetL {}, wetR {};
    int staged = 0, blocksSinceCurve = 0;
    std::array<std::atomic<float>, curvePoints> published {};

    void clearRenderers() { for (auto& r : renderer) r.clear_history(); }
    void resetController() {
        for (auto& s : sessions) if (s) s->reset_state();
        peakEnv.fill(0.f);
    }
    void publish() {
        for (int i = 0; i < curvePoints; ++i) published[static_cast<size_t>(i)].store(static_cast<float>(renderer[0].magnitude_db(AutoEq::curveHz(i))), std::memory_order_relaxed);
    }

    // One finished block of input: ask the controller for each channel's curve and hand them to the filters.
    void runController(bool stereo) {
        if (frozen) {
            for (size_t c = 0; c < 2; ++c) { renderer[c].set_range_norm(range); renderer[c].set_params(held[c].data(), static_cast<size_t>(bands)); }
            return;
        }
        std::array<float, blockSize> ctrl[2];
        const float* block[2] {stageL.data(), stageR.data()};
        for (size_t c = 0; c < (stereo ? 2u : 1u); ++c) {
            // Peak-hold normalisation, as the models were trained: the block is scaled so the running peak sits at 0.5.
            float peak = 0.f;
            for (int i = 0; i < blockSize; ++i) peak = std::max(peak, std::abs(block[c][i]));
            float& env = peakEnv[c];
            env = peak > env ? peak : static_cast<float>(envDecay)*env+(1.f-static_cast<float>(envDecay))*peak;
            const float scale = env > 1e-6f ? .5f/env : 1.f;
            for (int i = 0; i < blockSize; ++i) ctrl[c][static_cast<size_t>(i)] = block[c][i]*scale;
        }
        if (!stereo) ctrl[1] = ctrl[0];
        auto& session = sessions[static_cast<size_t>(cls)];
        try {
            session->run_controller(ctrl[0].data(), ctrl[1].data(), blockSize, params[0].data(), params[1].data(), bands);
            session->swap_state();
        } catch (...) { failed = true; return; }
        if (!stereo) params[1] = params[0];
        held = params;
        for (size_t c = 0; c < 2; ++c) { renderer[c].set_range_norm(range); renderer[c].set_params(params[c].data(), static_cast<size_t>(bands)); }
    }
};

AutoEq::AutoEq() : impl_(std::make_unique<Impl>()) {}
AutoEq::~AutoEq() = default;

bool AutoEq::load(const std::string& resources, const std::string& runtime, std::string& error) {
    Impl& s = *impl_;
    if (s.loaded) return true;
    try {
        if (!loadRuntime(runtime, error)) return false;
        if (!s.env) s.env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "channel-strip");
        s.metas.clear(); s.sessions.clear();
        for (int i = 0; i < classCount; ++i) {
            const std::string dir = resources+"/"+classDirs[i];
            s.metas.push_back(nablafx::load_meta(dir+"/plugin_meta.json"));
            const auto& m = s.metas.back();
            if (m.dsp_blocks.empty() || !std::holds_alternative<nablafx::SpectralMaskEqParams>(m.dsp_blocks[0].params))
                throw std::runtime_error(std::string(classDirs[i])+" does not describe a spectral-mask EQ");
            const auto& g = std::get<nablafx::SpectralMaskEqParams>(m.dsp_blocks[0].params);
            if (g.n_bands > maxBands || g.n_bands <= 0) throw std::runtime_error(std::string(classDirs[i])+" declares too many bands");
            if (i == 0) s.geometry = g;
            else if (g.n_bands != s.geometry.n_bands || g.min_gain_db != s.geometry.min_gain_db || g.max_gain_db != s.geometry.max_gain_db ||
                     g.f_min != s.geometry.f_min || g.f_max != s.geometry.f_max || g.block_size != s.geometry.block_size)
                throw std::runtime_error("the class models do not share one band layout");
            s.sessions.push_back(std::make_unique<nablafx::OrtMiniSession>(*s.env, dir+"/model.onnx", m));
            if (s.sessions.back()->audio_in_batch() != 2) throw std::runtime_error(std::string(classDirs[i])+" is not a batch-2 export");
        }
        if (s.geometry.block_size != blockSize) throw std::runtime_error("the models expect a different block size than this plugin runs");
        s.bands = s.geometry.n_bands;
        s.loaded = true;
        return true;
    } catch (const std::exception& e) {
        error = e.what();
    } catch (...) {
        error = "unknown error loading the Auto EQ models";
    }
    s.sessions.clear(); s.loaded = false;
    return false;
}

bool AutoEq::available() const noexcept { return impl_->loaded && !impl_->failed; }
bool AutoEq::awake() const noexcept { return !impl_->asleep; }

void AutoEq::prepare(double rate) {
    Impl& s = *impl_;
    s.rate = rate;
    s.envDecay = std::exp(-1./std::max(1., rate*envelopeSeconds/blockSize));
    if (!s.loaded) return;
    nablafx::SpectralMaskEqParams g = s.geometry;
    g.sample_rate = static_cast<int>(std::lround(rate));
    for (auto& r : s.renderer) r.reset(g);
    reset();
}

void AutoEq::reset() noexcept {
    Impl& s = *impl_;
    for (auto& r : s.renderer) r.reset_state();
    s.resetController();
    s.staged = 0; s.blocksSinceCurve = 0; s.amountNow = 0; s.asleep = true; s.frozen = false; s.cls = 4; s.range = 1;
    s.params = {}; s.held = {};
    for (auto& f : s.params) for (int i = 0; i < maxBands; ++i) f[static_cast<size_t>(i)] = .5f;      // 0.5 is 0 dB
    s.held = s.params;
    for (auto& p : s.published) p.store(0.f, std::memory_order_relaxed);
}

void AutoEq::set(int cls, double amount, double range, bool frozen) noexcept {
    Impl& s = *impl_;
    s.wantClass.store(std::clamp(cls, 0, classCount-1), std::memory_order_relaxed);
    s.wantAmount.store(static_cast<float>(std::clamp(amount, 0., 1.)), std::memory_order_relaxed);
    s.wantRange.store(static_cast<float>(std::clamp(range, 0., 1.)), std::memory_order_relaxed);
    s.wantFrozen.store(frozen, std::memory_order_relaxed);
}

void AutoEq::process(float* l, float* r, int n) noexcept {
    Impl& s = *impl_;
    if (!available()) return;
    const double goal = s.wantAmount.load(std::memory_order_relaxed);
    if (goal <= 0 && s.amountNow <= 1e-6) {                  // nothing to hear: let the controller and filters sleep
        s.asleep = true; s.amountNow = 0;
        return;
    }
    const int cls = s.wantClass.load(std::memory_order_relaxed);
    const float range = s.wantRange.load(std::memory_order_relaxed);
    const bool frozen = s.wantFrozen.load(std::memory_order_relaxed);
    if (s.asleep) {                                          // waking: a clean start, the way Axon wakes it
        s.clearRenderers(); s.resetController(); s.staged = 0; s.cls = cls; s.asleep = false;
        for (auto& f : s.params) for (int i = 0; i < maxBands; ++i) f[static_cast<size_t>(i)] = .5f;
        s.held = s.params;
        for (size_t c = 0; c < 2; ++c) { s.renderer[c].set_range_norm(range); s.renderer[c].set_params(s.params[c].data(), static_cast<size_t>(s.bands)); }
    }
    if (cls != s.cls) { s.cls = cls; s.sessions[static_cast<size_t>(cls)]->reset_state(); s.peakEnv.fill(0.f); }   // a new class starts from a clean state
    if (frozen && !s.frozen) s.held = s.params;
    if (!frozen && s.frozen) { s.sessions[static_cast<size_t>(s.cls)]->reset_state(); s.peakEnv.fill(0.f); }       // thawing: solve afresh
    s.frozen = frozen; s.range = range;
    const double coef = timeCoefficient(.03, s.rate);
    const bool stereo = r != nullptr;
    int pos = 0;
    while (pos < n) {
        const int m = std::min(n-pos, blockSize-s.staged);
        for (int i = 0; i < m; ++i) { s.stageL[static_cast<size_t>(s.staged+i)] = l[pos+i]; s.stageR[static_cast<size_t>(s.staged+i)] = stereo ? r[pos+i] : l[pos+i]; }
        // Render this stretch with the filters as the last block left them.
        s.renderer[0].process(l+pos, s.wetL.data(), static_cast<size_t>(m));
        if (stereo) s.renderer[1].process(r+pos, s.wetR.data(), static_cast<size_t>(m));
        for (int i = 0; i < m; ++i) {
            follow(s.amountNow, goal, coef);
            const float a = static_cast<float>(s.amountNow);
            l[pos+i] += a*(s.wetL[static_cast<size_t>(i)]-l[pos+i]);
            if (stereo) r[pos+i] += a*(s.wetR[static_cast<size_t>(i)]-r[pos+i]);
        }
        s.staged += m; pos += m;
        if (s.staged == blockSize) {
            s.staged = 0;
            s.runController(stereo);
            if (++s.blocksSinceCurve >= curveEvery) { s.blocksSinceCurve = 0; s.publish(); }
        }
    }
}

void AutoEq::curve(float* out) const noexcept {
    for (int i = 0; i < curvePoints; ++i) out[i] = impl_->published[static_cast<size_t>(i)].load(std::memory_order_relaxed);
}
} // namespace strip
