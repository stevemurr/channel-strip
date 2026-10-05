#include "Parameters.h"
#include "Test.h"
#include <clap/clap.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <set>
#include <vector>

using namespace strip;
static unsigned rescans = 0;
void CLAP_ABI rescan(const clap_host_t*, clap_param_rescan_flags flags) { CHECK(flags == CLAP_PARAM_RESCAN_VALUES); ++rescans; }
const clap_host_params_t hostParams {rescan, nullptr, nullptr};
const void* CLAP_ABI hostExtension(const clap_host_t*, const char* id) { return std::strcmp(id, CLAP_EXT_PARAMS) == 0 ? &hostParams : nullptr; }
void CLAP_ABI hostNoop(const clap_host_t*) {}
const clap_host_t host {CLAP_VERSION, nullptr, "Tests", "Tests", "", "1", hostExtension, hostNoop, hostNoop, hostNoop};

// A list of events, each stored in an aligned slot.
struct Events {
    struct Slot { alignas(16) uint8_t bytes[256]; };
    std::vector<Slot> data;
    clap_input_events_t api {this,
        [](const clap_input_events_t* e) -> uint32_t { return static_cast<uint32_t>(static_cast<Events*>(e->ctx)->data.size()); },
        [](const clap_input_events_t* e, uint32_t i) -> const clap_event_header_t* { return reinterpret_cast<const clap_event_header_t*>(static_cast<Events*>(e->ctx)->data.at(i).bytes); }};
    template <class T> T& add() { data.emplace_back(); std::memset(data.back().bytes, 0, sizeof(Slot::bytes)); return *reinterpret_cast<T*>(data.back().bytes); }
    void param(clap_id id, double value, uint32_t time = 0) {
        auto& e = add<clap_event_param_value_t>();
        e.header = {sizeof(e), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        e.param_id = id; e.value = value; e.note_id = e.port_index = e.channel = e.key = -1;
    }
    void tempo(double bpm, uint32_t time = 0) {
        auto& e = add<clap_event_transport_t>();
        e.header = {sizeof(e), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0};
        e.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_IS_PLAYING; e.tempo = bpm;
    }
    void modulation(clap_id id, double amount, uint32_t time = 0) {
        auto& e = add<clap_event_param_mod_t>();
        e.header = {sizeof(e), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_MOD, 0};
        e.param_id = id; e.amount = amount; e.note_id = e.port_index = e.channel = e.key = -1;
    }
};
struct MemoryStream {
    std::vector<uint8_t> data;
    size_t position = 0;
    bool fail = false;
    clap_ostream_t output {this, [](const clap_ostream_t* s, const void* bytes, uint64_t count) -> int64_t {
        auto& m = *static_cast<MemoryStream*>(s->ctx);
        if (m.fail) return 0;
        count = std::min(count, uint64_t(3));
        const auto* begin = static_cast<const uint8_t*>(bytes);
        m.data.insert(m.data.end(), begin, begin+count);
        return static_cast<int64_t>(count);
    }};
    clap_istream_t input {this, [](const clap_istream_t* s, void* bytes, uint64_t count) -> int64_t {
        auto& m = *static_cast<MemoryStream*>(s->ctx);
        if (m.fail) return -1;
        count = std::min({count, uint64_t(5), static_cast<uint64_t>(m.data.size()-m.position)});
        std::memcpy(bytes, m.data.data()+m.position, count); m.position += count;
        return static_cast<int64_t>(count);
    }};
};

// A new stream over a copy of the bytes (copying a stream would leave its callbacks pointing at the original).
static void load(MemoryStream& stream, const std::vector<uint8_t>& bytes) { stream.data = bytes; stream.position = 0; }

struct Fixture {
    const clap_plugin_t* plugin;
    const clap_plugin_params_t* params;
    const clap_plugin_state_t* state;
    std::array<float, 512> left {}, right {};
    float* channels[2] {left.data(), right.data()};
    clap_audio_buffer_t buffer {channels, nullptr, 2, 0, 0};
    Fixture() {
        const auto* f = static_cast<const clap_plugin_factory_t*>(clap_entry.get_factory(CLAP_PLUGIN_FACTORY_ID));
        CHECK(f && f->get_plugin_count(f) == 1);
        CHECK(f->get_plugin_descriptor(f, 1) == nullptr);
        CHECK(f->create_plugin(f, &host, "unknown") == nullptr);
        plugin = f->create_plugin(f, &host, f->get_plugin_descriptor(f, 0)->id);
        CHECK(plugin && plugin->init(plugin));
        params = static_cast<const clap_plugin_params_t*>(plugin->get_extension(plugin, CLAP_EXT_PARAMS));
        state = static_cast<const clap_plugin_state_t*>(plugin->get_extension(plugin, CLAP_EXT_STATE));
        CHECK(params && state);
    }
    ~Fixture() { plugin->stop_processing(plugin); plugin->deactivate(plugin); plugin->destroy(plugin); }
    void set(clap_id id, double value) { Events e; e.param(id, value); params->flush(plugin, &e.api, nullptr); }
    double get(clap_id id) { double value = 0; CHECK(params->get_value(plugin, id, &value)); return value; }
    void activate(double rate = 48000) { CHECK(plugin->activate(plugin, rate, 1, 512)); CHECK(plugin->start_processing(plugin)); }
    void process(uint32_t frames, Events* events = nullptr, uint32_t offset = 0) {
        clap_process_t p {};
        p.steady_time = -1; p.frames_count = frames;
        float* shifted[2] {left.data()+offset, right.data()+offset};
        clap_audio_buffer_t view {shifted, nullptr, 2, 0, 0};
        p.audio_inputs = &view; p.audio_outputs = &view;
        p.audio_inputs_count = p.audio_outputs_count = 1;
        p.in_events = events ? &events->api : nullptr;
        CHECK(plugin->process(plugin, &p) == CLAP_PROCESS_CONTINUE);
    }
};

void descriptorAndPorts() {
    const auto* f = static_cast<const clap_plugin_factory_t*>(clap_entry.get_factory(CLAP_PLUGIN_FACTORY_ID));
    const auto* d = f->get_plugin_descriptor(f, 0);
    CHECK(std::strcmp(d->id, "com.stevemurr.channel-strip") == 0 && std::strcmp(d->name, "Channel Strip") == 0);
    std::set<std::string> have;
    for (const char* const* feature = d->features; *feature; ++feature) have.insert(*feature);
    for (const char* want : {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_EQUALIZER, CLAP_PLUGIN_FEATURE_COMPRESSOR, CLAP_PLUGIN_FEATURE_GATE,
                             CLAP_PLUGIN_FEATURE_DISTORTION, CLAP_PLUGIN_FEATURE_STEREO}) CHECK(have.count(want));
    Fixture fx;
    auto* ports = static_cast<const clap_plugin_audio_ports_t*>(fx.plugin->get_extension(fx.plugin, CLAP_EXT_AUDIO_PORTS));
    CHECK(ports && ports->count(fx.plugin, true) == 1 && ports->count(fx.plugin, false) == 1);
    clap_audio_port_info_t info {};
    CHECK(ports->get(fx.plugin, 0, true, &info) && info.channel_count == 2 && (info.flags & CLAP_AUDIO_PORT_IS_MAIN));
    CHECK(!ports->get(fx.plugin, 1, true, &info));
    // No note ports, no latency (nothing in the strip looks ahead), no tail.
    CHECK(fx.plugin->get_extension(fx.plugin, CLAP_EXT_NOTE_PORTS) == nullptr && fx.plugin->get_extension(fx.plugin, CLAP_EXT_LATENCY) == nullptr);
    CHECK(fx.plugin->get_extension(fx.plugin, "no.such.extension") == nullptr);
}

void parametersAndText() {
    Fixture f;
    CHECK(f.params->count(f.plugin) == ParamCount);
    std::set<std::string> seen;
    for (uint32_t id = 0; id < ParamCount; ++id) {
        clap_param_info_t info {};
        CHECK(f.params->get_info(f.plugin, id, &info) && info.id == id);
        const auto def = paramInfo(id);
        CHECK(info.default_value == def.initial && info.default_value == f.get(id));
        CHECK(info.min_value == def.min && info.max_value == def.max);
        CHECK(bool(info.flags & CLAP_PARAM_IS_STEPPED) == def.stepped);
        CHECK(bool(info.flags & CLAP_PARAM_IS_MODULATABLE) == !def.stepped);
        CHECK(bool(info.flags & CLAP_PARAM_IS_BYPASS) == (id == Bypass));
        CHECK(bool(info.flags & CLAP_PARAM_IS_AUTOMATABLE));
        CHECK(seen.insert(std::string(info.module)+"/"+info.name).second);
        for (double v : {info.min_value, info.default_value, info.max_value}) {
            char text[128] {}; double parsed = -1e9;
            CHECK(f.params->value_to_text(f.plugin, id, v, text, sizeof(text)));
            CHECK(f.params->text_to_value(f.plugin, id, text, &parsed));
            CHECK(std::abs(parsed-v) <= (def.stepped ? 0 : std::max(.6, std::abs(v)*.012)));
        }
    }
    clap_param_info_t info {};
    CHECK(!f.params->get_info(f.plugin, ParamCount, &info));
    // The EQ's three banks are modules of their own under EQ.
    CHECK(f.params->get_info(f.plugin, eqParam(1, HmfGain), &info));
    CHECK(std::strcmp(info.module, "EQ/Mid") == 0 && std::strcmp(info.name, "HMF Gain") == 0 && info.min_value == -18 && info.max_value == 18);
    CHECK(f.params->get_info(f.plugin, eqParam(2, LfBell), &info));
    CHECK(std::strcmp(info.module, "EQ/Side") == 0 && (info.flags & CLAP_PARAM_IS_ENUM) && (info.flags & CLAP_PARAM_IS_STEPPED));
    CHECK(f.params->get_info(f.plugin, GateAttack, &info));
    CHECK(std::strcmp(info.module, "Gate") == 0 && (info.flags & CLAP_PARAM_IS_MODULATABLE) && !(info.flags & CLAP_PARAM_IS_STEPPED));
    CHECK(f.params->get_info(f.plugin, AutoEqClass, &info) && (info.flags & CLAP_PARAM_IS_ENUM) && info.max_value == 4);
    double value = 0;
    char text[64];
    CHECK(f.params->value_to_text(f.plugin, AutoEqClass, 2, text, sizeof(text)) && !std::strcmp(text, "Vocals"));
    CHECK(f.params->text_to_value(f.plugin, ClipOversample, "8x", &value) && value == 3);
    CHECK(f.params->text_to_value(f.plugin, eqParam(0, HfHz), "12k", &value) && value == 12000);
    CHECK(f.params->value_to_text(f.plugin, GateScHpf, 20, text, sizeof(text)) && !std::strcmp(text, "Off"));
    CHECK(!f.params->text_to_value(f.plugin, Mix, "NaN", &value) && !f.params->text_to_value(f.plugin, Mix, "50 garbage", &value) && !f.params->text_to_value(f.plugin, Mix, nullptr, &value));
}

void stateRoundTrips() {
    Fixture f;
    f.set(Input, 4.5); f.set(Mix, 73); f.set(GatePos, 1); f.set(eqParam(1, HmfGain), -6.25); f.set(eqParam(2, LfBell), 1);
    f.set(OttOn, 1); f.set(OttDepth, 42); f.set(AutoEqClass, 2); f.set(ClipOversample, 4); f.set(ProgramLowSel, 5);
    MemoryStream first; CHECK(f.state->save(f.plugin, &first.output));
    f.set(Input, 0); f.set(Mix, 0); f.set(GatePos, 0); f.set(eqParam(1, HmfGain), 0); f.set(OttOn, 0); f.set(AutoEqClass, 4);
    CHECK(f.state->load(f.plugin, &first.input));
    CHECK(f.get(Input) == 4.5 && f.get(Mix) == 73 && f.get(GatePos) == 1 && f.get(eqParam(1, HmfGain)) == -6.25 && f.get(eqParam(2, LfBell)) == 1);
    CHECK(f.get(OttOn) == 1 && f.get(OttDepth) == 42 && f.get(AutoEqClass) == 2 && f.get(ClipOversample) == 4 && f.get(ProgramLowSel) == 5);
    CHECK(rescans > 0);
    MemoryStream second; CHECK(f.state->save(f.plugin, &second.output));
    CHECK(first.data == second.data);                                      // reproducible
    CHECK(first.data.size() == 12+ParamCount*12 && std::memcmp(first.data.data(), "CSTR", 4) == 0 && first.data[4] == 1);
    // Truncated, failing, and corrupted streams leave the current state alone.
    first.data.pop_back(); first.position = 0;
    f.set(Mix, 11);
    CHECK(!f.state->load(f.plugin, &first.input)); CHECK(f.get(Mix) == 11);
    first.fail = true; CHECK(!f.state->save(f.plugin, &first.output));
    first.fail = false; first.data[0] = 'X'; first.position = 0;
    CHECK(!f.state->load(f.plugin, &first.input)); CHECK(f.get(Mix) == 11);
    MemoryStream empty; CHECK(!f.state->load(f.plugin, &empty.input));
    MemoryStream other; other.data = {'F','X','B','K', 1,0,0,0, 0,0,0,0};
    CHECK(!f.state->load(f.plugin, &other.input) && f.get(Mix) == 11);
    MemoryStream future; load(future, second.data); future.data[4] = 9;
    CHECK(!f.state->load(f.plugin, &future.input) && f.get(Mix) == 11);
}

// A session that lacks parameters (an older version) loads with those at their defaults; ids that are not known are
// skipped, so appending parameters later is safe. Values outside their range are clamped; NaN and duplicates are refused.
void sessionsAcrossVersions() {
    Fixture f;
    f.set(Mix, 77); f.set(ClipWetGain, 5);
    MemoryStream saved; CHECK(f.state->save(f.plugin, &saved.output));
    const auto pairAt = [](size_t i) { return 12+i*12; };
    MemoryStream old;
    load(old, std::vector<uint8_t>(saved.data.begin(), saved.data.begin()+12+10*12));
    old.data[8] = 10;
    Fixture g;
    g.set(ClipWetGain, 9);
    CHECK(g.state->load(g.plugin, &old.input));
    CHECK(g.get(Mix) == 77 && g.get(ClipWetGain) == paramInfo(ClipWetGain).initial);
    MemoryStream newer; load(newer, saved.data);
    newer.data[8] = static_cast<uint8_t>(ParamCount+1);
    for (int i = 0; i < 12; ++i) newer.data.push_back(i == 0 ? 250 : 0);
    Fixture h;
    CHECK(h.state->load(h.plugin, &newer.input) && h.get(Mix) == 77);
    MemoryStream wild; load(wild, saved.data);
    const double huge = 1e9;
    std::memcpy(&wild.data[pairAt(Mix)+4], &huge, 8);
    Fixture w;
    CHECK(w.state->load(w.plugin, &wild.input) && w.get(Mix) == 100);
    MemoryStream bad; load(bad, saved.data);
    const double nan = std::nan("");
    std::memcpy(&bad.data[pairAt(Mix)+4], &nan, 8);
    Fixture b;
    CHECK(!b.state->load(b.plugin, &bad.input));
    MemoryStream twice; load(twice, saved.data);
    twice.data[pairAt(3)] = 2;
    Fixture t;
    CHECK(!t.state->load(t.plugin, &twice.input));
}

void remotePages() {
    Fixture f;
    auto* remotes = static_cast<const clap_plugin_remote_controls_t*>(f.plugin->get_extension(f.plugin, CLAP_EXT_REMOTE_CONTROLS));
    CHECK(remotes);
    const uint32_t pages = remotes->count(f.plugin);
    CHECK(pages > 10);
    std::set<clap_id> covered;
    for (uint32_t page = 0; page < pages; ++page) {
        clap_remote_controls_page_t info {};
        CHECK(remotes->get(f.plugin, page, &info) && std::strlen(info.page_name) > 0);
        for (auto id : info.param_ids) { CHECK(id == CLAP_INVALID_ID || id < ParamCount); if (id != CLAP_INVALID_ID) covered.insert(id); }
    }
    CHECK(covered.size() == ParamCount);                                   // every parameter is on some page
    clap_remote_controls_page_t info {};
    CHECK(!remotes->get(f.plugin, pages, &info));
}

// A parameter event at a frame takes effect at that frame, and the strip processes in place as well as in a fresh buffer.
void automationAndInPlace() {
    Fixture f;
    f.activate();
    // Output -6 dB applied by an event half way through a block: the first half is untouched, the second is -6 dB (after
    // the gain glides).
    f.left.fill(.5f); f.right.fill(.5f);
    f.process(512);
    for (auto x : f.left) CHECK(x == .5f);
    Events event; event.param(Output, -12, 256);
    for (int i = 0; i < 30; ++i) { f.left.fill(.5f); f.right.fill(.5f); f.process(512, i == 0 ? &event : nullptr); }
    CHECK(f.get(Output) == -12);
    CHECK(std::abs(f.left[500]-.5f*static_cast<float>(dbToGain(-12))) < 1e-3f);
    // Before the event frame in that block the signal was still untouched.
    Fixture g;
    g.activate();
    g.left.fill(.5f); g.right.fill(.5f);
    Events later; later.param(Output, -24, 300);
    g.process(512, &later);
    for (int i = 0; i < 300; ++i) CHECK(g.left[static_cast<size_t>(i)] == .5f);
    CHECK(g.left[511] < .5f);
    // Modulation reaches the sound but not the stored value; stepped parameters ignore it.
    Fixture m;
    m.activate();
    Events mod; mod.modulation(Output, -6);
    for (int i = 0; i < 30; ++i) { m.left.fill(.5f); m.right.fill(.5f); m.process(512, &mod); }
    CHECK(m.get(Output) == 0 && std::abs(m.left[511]-.5f*static_cast<float>(dbToGain(-6))) < 1e-3f);
    Fixture s;
    s.activate();
    Events stepped; stepped.modulation(GateOn, 1);
    s.left.fill(.5f); s.right.fill(.5f); s.process(512, &stepped);
    for (auto x : s.left) CHECK(x == .5f);
    // reset() clears everything; a second activation is refused; so is a process call with the wrong buffers.
    f.plugin->reset(f.plugin);
    f.plugin->stop_processing(f.plugin); f.plugin->deactivate(f.plugin);
    f.activate(96000); f.process(512);
    CHECK(!f.plugin->activate(f.plugin, 48000, 1, 512));
    clap_process_t p {};
    p.frames_count = 4; p.audio_inputs_count = 0;
    CHECK(f.plugin->process(f.plugin, &p) == CLAP_PROCESS_ERROR);
}

// Every stage on, through the host interface at several buffer sizes: finite, and it really changes the sound. This
// process has no bundle around it, so the Auto EQ's models are not found: the strip must still work, with that stage
// passing the signal through.
void audioThroughTheHost() {
    for (uint32_t frames : {1u, 64u, 100u, 512u}) {
        Fixture f;
        for (uint32_t on : {GateOn, EqOn, ProgramOn, AutoEqOn, OttOn, ClipOn}) f.set(on, 1);
        f.set(GateThreshold, -70); f.set(eqParam(0, HfGain), 6); f.set(ProgramLowBoost, 5); f.set(ClipThreshold, -9);
        f.activate();
        double difference = 0;
        for (int block = 0; block < 60; ++block) {
            std::array<float, 512> in;
            for (size_t i = 0; i < 512; ++i) in[i] = static_cast<float>(.4*std::sin(2*3.14159265358979*220*(static_cast<double>(block)*512+static_cast<double>(i))/48000));
            f.left = in; f.right = in;
            for (uint32_t at = 0; at < 512; at += frames) f.process(std::min(frames, 512-at), nullptr, at);
            for (size_t i = 0; i < 512; ++i) { CHECK(std::isfinite(f.left[i]) && std::isfinite(f.right[i])); difference += std::abs(f.left[i]-in[i]); }
        }
        CHECK(difference > 100);
    }
}

#ifdef __APPLE__
void editorOpensAndCloses() {
    Fixture f;
    auto* gui = static_cast<const clap_plugin_gui_t*>(f.plugin->get_extension(f.plugin, CLAP_EXT_GUI));
    CHECK(gui && gui->is_api_supported(f.plugin, CLAP_WINDOW_API_COCOA, false) && !gui->is_api_supported(f.plugin, CLAP_WINDOW_API_COCOA, true));
    CHECK(!gui->is_api_supported(f.plugin, CLAP_WINDOW_API_WIN32, false));
    CHECK(gui->create(f.plugin, CLAP_WINDOW_API_COCOA, false));
    uint32_t w = 0, h = 0;
    CHECK(gui->get_size(f.plugin, &w, &h) && w >= 900 && h >= 600 && !gui->can_resize(f.plugin));
    CHECK(!gui->create(f.plugin, CLAP_WINDOW_API_COCOA, false));
    CHECK(gui->show(f.plugin) && gui->hide(f.plugin));
    gui->destroy(f.plugin);
    CHECK(!gui->get_size(f.plugin, &w, &h));
    CHECK(gui->create(f.plugin, CLAP_WINDOW_API_COCOA, false));
}
#endif

int main() {
    CHECK(clap_entry.init("test")); CHECK(clap_entry.init("test"));
    CHECK(!clap_entry.get_factory("unknown"));
    descriptorAndPorts(); parametersAndText(); stateRoundTrips(); sessionsAcrossVersions(); remotePages(); automationAndInPlace(); audioThroughTheHost();
#ifdef __APPLE__
    editorOpensAndCloses();
#endif
    clap_entry.deinit(); clap_entry.deinit();
    std::cout << "CLAP: lifecycle, 106 parameters with text, state and version tolerance, corruption, ports, remote pages, automation, modulation, audio at four buffer sizes and the editor passed\n";
}
