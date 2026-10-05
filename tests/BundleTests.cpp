// Opens the built ChannelStrip.clap with dlopen, as a host does, and runs audio through it. Nothing is linked: this
// proves that the bundle is self-contained: the Auto EQ's models are found in its Resources and ONNX Runtime in its
// Frameworks, from wherever the bundle happens to be.
#include "Test.h"
#include <clap/clap.h>
#include <dlfcn.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#ifndef STRIP_BUNDLE
#error "STRIP_BUNDLE must name the bundle"
#endif

const void* CLAP_ABI hostExtension(const clap_host_t*, const char*) { return nullptr; }
void CLAP_ABI hostNoop(const clap_host_t*) {}
const clap_host_t host {CLAP_VERSION, nullptr, "Tests", "Tests", "", "1", hostExtension, hostNoop, hostNoop, hostNoop};

struct Events {
    struct Slot { alignas(16) uint8_t bytes[256]; };
    std::vector<Slot> data;
    clap_input_events_t api {this,
        [](const clap_input_events_t* e) -> uint32_t { return static_cast<uint32_t>(static_cast<Events*>(e->ctx)->data.size()); },
        [](const clap_input_events_t* e, uint32_t i) -> const clap_event_header_t* { return reinterpret_cast<const clap_event_header_t*>(static_cast<Events*>(e->ctx)->data.at(i).bytes); }};
    void param(clap_id id, double value) {
        data.emplace_back(); std::memset(data.back().bytes, 0, sizeof(Slot::bytes));
        auto& e = *reinterpret_cast<clap_event_param_value_t*>(data.back().bytes);
        e.header = {sizeof(e), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        e.param_id = id; e.value = value; e.note_id = e.port_index = e.channel = e.key = -1;
    }
};

// Colored noise with a pulse now and then, dark enough that a program-following EQ has something to say.
std::vector<float> program(size_t n) {
    std::vector<float> x(n);
    uint32_t s = 12345; float a = 0, b = 0;
    for (size_t i = 0; i < n; ++i) {
        s = s*1664525u+1013904223u;
        const float noise = static_cast<float>(static_cast<int32_t>(s))/2147483648.f;
        a += .03f*(noise-a); b += .05f*(a-b);
        x[i] = 3.5f*b+((i/9600) % 5 == 0 ? .2f*noise : 0.f);
    }
    return x;
}

int main() {
    const std::string path = std::string(STRIP_BUNDLE)+"/Contents/MacOS/ChannelStrip";
    void* module = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module) { std::cerr << "dlopen failed: " << dlerror() << '\n'; return 1; }
    const auto* entry = static_cast<const clap_plugin_entry_t*>(dlsym(module, "clap_entry"));
    CHECK(entry && entry->init(path.c_str()));
    const auto* factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    CHECK(factory && factory->get_plugin_count(factory) == 1);
    // Plugin: with the Auto EQ only. If its models or runtime were not found, the stage would pass the audio through.
    const auto run = [&](bool autoEq) {
        const clap_plugin_t* plugin = factory->create_plugin(factory, &host, "com.stevemurr.channel-strip");
        CHECK(plugin && plugin->init(plugin));
        const auto* params = static_cast<const clap_plugin_params_t*>(plugin->get_extension(plugin, CLAP_EXT_PARAMS));
        CHECK(params && params->count(plugin) == 106);
        Events setup;
        // Ids: found by name, so this test does not depend on the enum.
        const auto idOf = [&](const char* module, const char* name) {
            for (uint32_t i = 0; i < params->count(plugin); ++i) { clap_param_info_t info {}; params->get_info(plugin, i, &info); if (!std::strcmp(info.module, module) && !std::strcmp(info.name, name)) return info.id; }
            std::cerr << "no parameter " << module << "/" << name << '\n'; std::exit(1);
        };
        if (autoEq) { setup.param(idOf("Auto EQ", "On"), 1); setup.param(idOf("Auto EQ", "Class"), 4); }
        params->flush(plugin, &setup.api, nullptr);
        const auto start = std::chrono::steady_clock::now();
        CHECK(plugin->activate(plugin, 48000, 1, 512) && plugin->start_processing(plugin));
        std::printf("bundle: activated in %.0f ms (models and runtime loaded from the bundle)\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count());
        const auto in = program(48000*5);
        std::vector<float> left = in, right = in;
        for (size_t at = 0; at < in.size(); at += 512) {
            const uint32_t frames = static_cast<uint32_t>(std::min<size_t>(512, in.size()-at));
            float* channels[2] {left.data()+at, right.data()+at};
            clap_audio_buffer_t buffer {channels, nullptr, 2, 0, 0};
            clap_process_t p {};
            p.steady_time = -1; p.frames_count = frames; p.audio_inputs = &buffer; p.audio_outputs = &buffer; p.audio_inputs_count = p.audio_outputs_count = 1;
            CHECK(plugin->process(plugin, &p) == CLAP_PROCESS_CONTINUE);
        }
        plugin->stop_processing(plugin); plugin->deactivate(plugin); plugin->destroy(plugin);
        double difference = 0, energy = 0;
        for (size_t i = 24000; i < in.size(); ++i) { CHECK(std::isfinite(left[i])); difference += std::abs(left[i]-in[i]); energy += std::abs(in[i]); }
        return difference/std::max(energy, 1e-9);
    };
    const double off = run(false), on = run(true);
    std::printf("bundle: the strip with nothing on changes the signal by %.2e of its level; with the Auto EQ on, by %.2f\n", off, on);
    CHECK(off == 0);
    CHECK(on > .1);
    entry->deinit();
    std::cout << "Bundle: opened from outside, models and ONNX Runtime found inside it, the Auto EQ ran\n";
}
