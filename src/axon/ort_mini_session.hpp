#pragma once

#include <algorithm>
#include <cassert>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <onnxruntime_cxx_api.h>
#include "meta.hpp"
#include "ort_path.hpp"

namespace nablafx {

// Fixed-shape composite models. All names, buffers and tensor wrappers are
// owned for the session lifetime. I/O binding reuses the output tensors
// discovered during activation, including dynamic outputs.
// ORT may still allocate internally; this removes wrapper allocations and warms
// its memory patterns before the audio thread first enters the model.
class OrtMiniSession {
public:
    OrtMiniSession(Ort::Env& env, const std::string& path, const PluginMeta& meta)
        : cpu_(Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeCPU)) {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(1);
        opts.SetInterOpNumThreads(1);
        opts.SetExecutionMode(ORT_SEQUENTIAL);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        session_ = std::make_unique<Ort::Session>(env, ort_model_path(path).c_str(), opts);
        Ort::AllocatorWithDefaultOptions allocator;
        const size_t ni = session_->GetInputCount(), no = session_->GetOutputCount();
        input_names_owned_.reserve(ni);
        input_storage_.resize(ni);
        inputs_.reserve(ni);
        for (size_t i = 0; i < ni; ++i) {
            input_names_owned_.emplace_back(session_->GetInputNameAllocated(i, allocator).get());
            // Keep the owning type info alive while inspecting its tensor view.
            auto type = session_->GetInputTypeInfo(i);
            if (type.GetTensorTypeAndShapeInfo().GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
                throw std::runtime_error("Axon model inputs must be float tensors");
            auto shape = type.GetTensorTypeAndShapeInfo().GetShape();
            if (input_names_owned_.back() == "audio_in" && shape.size() == 3 && shape[2] < 0)
                shape[2] = meta.trace_len; // fixed runtime window declared by the bundle
            size_t count = 1;
            for (auto d : shape) {
                if (d <= 0) throw std::runtime_error("Axon requires fixed input shapes: " + input_names_owned_.back());
                count *= static_cast<size_t>(d);
            }
            if (input_names_owned_.back() == "audio_in") {
                if (shape.size() != 3 || shape[1] != 1) throw std::runtime_error("audio_in must have shape [batch,1,time]");
                audio_idx_ = i;
                batch_ = shape[0];
                audio_len_ = shape[2];
            }
            if (input_names_owned_.back() == "controls") controls_idx_ = i;
            input_storage_[i].assign(count, 0.f);
            inputs_.emplace_back(Ort::Value::CreateTensor<float>(cpu_, input_storage_[i].data(), count,
                                                               shape.data(), shape.size()));
        }
        if (audio_idx_ >= ni || audio_len_ <= 0 || no == 0)
            throw std::runtime_error("model has no fixed audio_in");
        for (const auto& name : input_names_owned_) input_names_.push_back(name.c_str());
        for (size_t i = 0; i < no; ++i)
            output_names_owned_.emplace_back(session_->GetOutputNameAllocated(i, allocator).get());
        for (const auto& name : output_names_owned_) output_names_.push_back(name.c_str());

        // Learn output shapes and allocate them once. Subsequent runs write into
        // the SAME tensors, so state pointers below remain stable.
        outputs_ = session_->Run(run_options_, input_names_.data(), inputs_.data(), inputs_.size(),
                                 output_names_.data(), output_names_.size());
        for (const auto& state : meta.state_tensors) {
            const size_t ii = index_(input_names_owned_, state.name + "_in");
            const size_t oi = index_(output_names_owned_, state.name + "_out");
            if (outputs_[oi].GetTensorTypeAndShapeInfo().GetElementCount() != input_storage_[ii].size())
                throw std::runtime_error("state output shape mismatch: " + state.name);
            states_.push_back({ii, outputs_[oi].GetTensorData<float>()});
        }
        const auto audio_name = std::find(output_names_owned_.begin(), output_names_owned_.end(), "audio_out");
        output_idx_ = audio_name == output_names_owned_.end() ? 0 : size_t(audio_name - output_names_owned_.begin());
        output_data_ = outputs_[output_idx_].GetTensorData<float>();
        output_size_ = outputs_[output_idx_].GetTensorTypeAndShapeInfo().GetElementCount();
        binding_ = Ort::IoBinding(*session_);
        for (size_t i = 0; i < inputs_.size(); ++i) binding_.BindInput(input_names_[i], inputs_[i]);
        for (size_t i = 0; i < outputs_.size(); ++i) binding_.BindOutput(output_names_[i], outputs_[i]);
        for (int i = 0; i < 3; ++i) { swap_state(); forward_(); }
        reset_state();
    }

    int64_t audio_in_batch() const { return batch_; }

    void reset_state() {
        for (auto& input : input_storage_) std::fill(input.begin(), input.end(), 0.f);
    }

    void swap_state() {
        for (const auto& s : states_)
            std::copy_n(s.output, input_storage_[s.input].size(), input_storage_[s.input].data());
    }

    void run(const float* audio, int len, float* out, int out_len,
             const float* controls, int n_controls) {
        assert(batch_ == 1 && len == audio_len_);
        assert(n_controls == 0 || controls_idx_ < input_storage_.size());
        std::copy_n(audio, len, input_storage_[audio_idx_].data());
        if (n_controls > 0) {
            assert(size_t(n_controls) == input_storage_[controls_idx_].size());
            std::copy_n(controls, n_controls, input_storage_[controls_idx_].data());
        }
        forward_();
        const size_t count = std::min(size_t(out_len), output_size_);
        std::copy_n(output_data_, count, out);
        std::fill(out + count, out + out_len, 0.f);
    }

    void run_controller(const float* l, const float* r, int len,
                        float* params_l, float* params_r, int n_params) {
        assert(batch_ == 2 && len == audio_len_);
        assert(size_t(2 * n_params * len) <= output_size_);
        float* audio = input_storage_[audio_idx_].data();
        std::copy_n(l, len, audio);
        std::copy_n(r, len, audio + len);
        forward_();
        for (int c = 0; c < n_params; ++c) {
            params_l[c] = output_data_[c * len];
            params_r[c] = output_data_[(n_params + c) * len];
        }
    }

private:
    static size_t index_(const std::vector<std::string>& names, const std::string& name) {
        const auto it = std::find(names.begin(), names.end(), name);
        if (it == names.end()) throw std::runtime_error("missing model tensor: " + name);
        return size_t(it - names.begin());
    }
    void forward_() {
        // CPU provider only: bound memory is directly shared with the host and
        // Run is synchronous; no input/output synchronization copies are needed.
        session_->Run(run_options_, binding_);
    }

    Ort::MemoryInfo cpu_;
    Ort::RunOptions run_options_{nullptr};
    std::unique_ptr<Ort::Session> session_;
    std::vector<std::string> input_names_owned_, output_names_owned_;
    std::vector<const char*> input_names_, output_names_;
    std::vector<std::vector<float>> input_storage_;
    std::vector<Ort::Value> inputs_, outputs_;
    Ort::IoBinding binding_{nullptr};
    struct StateCopy { size_t input; const float* output; };
    std::vector<StateCopy> states_;
    size_t audio_idx_ = size_t(-1), controls_idx_ = size_t(-1), output_idx_ = 0, output_size_ = 0;
    int64_t batch_ = 0, audio_len_ = 0;
    const float* output_data_ = nullptr;
};

} // namespace nablafx
