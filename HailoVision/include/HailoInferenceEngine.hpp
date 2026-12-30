#pragma once
#include "Detection.hpp"
#include <memory>
namespace hv {
class HailoInferenceEngine {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    HailoInferenceEngine(const std::string &hef,unsigned in_flight=1,bool float_input=false,float confidence=.5F,float iou=.7F);
    ~HailoInferenceEngine();
    const TensorSpec &input() const;
    const std::vector<TensorSpec> &outputs() const;
    bool wait_ready(std::chrono::milliseconds timeout);
    void submit(Frame frame,Prepared prepared);
    std::shared_ptr<InferenceResult> receive(std::chrono::milliseconds timeout);
    std::size_t pending() const;
    std::uint64_t completed() const;
    std::size_t dropped() const;
    void drain();void shutdown();
};
}
