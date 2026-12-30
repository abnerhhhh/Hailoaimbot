#include "HailoInferenceEngine.hpp"
#include "LatestQueue.hpp"
#include <condition_variable>
#include <atomic>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stdexcept>
#if HV_WITH_HAILORT
#include <hailo/hailort.hpp>
#endif
namespace hv {
#if HV_WITH_HAILORT
struct HailoInferenceEngine::Impl {
    struct State {
        std::atomic<std::uint64_t> completions{};
        std::mutex mutex;std::condition_variable ready;std::size_t pending{};bool stopping{};int error{};
        const unsigned limit;LatestQueue<std::shared_ptr<InferenceResult>> done;
        explicit State(unsigned count):limit(count),done(count) {}
    };
    struct Job {
        std::shared_ptr<InferenceResult> result;Buffer input;
        hailort::ConfiguredInferModel::Bindings bindings;
    };
    // Declaration order matters: configured instance is destroyed before model/device.
    std::unique_ptr<hailort::VDevice> device;
    std::shared_ptr<hailort::InferModel> model;
    hailort::ConfiguredInferModel configured;
    std::shared_ptr<State> state;
    TensorSpec input_spec;std::vector<TensorSpec> output_specs;
    Impl(const std::string &path,unsigned count,bool float_input,float confidence,float iou) {
        if(!count||count>8)throw std::invalid_argument("in-flight must be 1..8");
        device=hailort::VDevice::create().expect("VDevice creation failed");
        model=device->create_infer_model(path).expect("HEF InferModel failed");
        model->set_batch_size(1);
        if(model->get_input_names().size()!=1)throw std::runtime_error("Only single RGB input supported");
        auto input=model->input().expect("Input metadata missing");
        auto shape=input.shape();auto format=input.format();
        if(shape.features!=3 || (format.type!=HAILO_FORMAT_TYPE_UINT8 && format.type!=HAILO_FORMAT_TYPE_FLOAT32))
            throw std::runtime_error("Unsupported input type/channels; explicit model contract required");
        // Host FLOAT32 conversion is explicit. best2 stays UINT8 0..255.
        input.set_format_type(float_input?HAILO_FORMAT_TYPE_FLOAT32:format.type);
        input.set_format_order(HAILO_FORMAT_ORDER_NHWC);
        input_spec={input.name(),int(shape.height),int(shape.width),3,input.get_frame_size(),false,
                    input.format().type==HAILO_FORMAT_TYPE_FLOAT32,0,0};
        for(const auto &name:model->get_output_names()) {
            auto output=model->output(name).expect("Output metadata missing");
            output.set_format_type(HAILO_FORMAT_TYPE_FLOAT32);
            TensorSpec spec;spec.name=name;spec.float32=true;spec.nms=output.is_nms();
            if(spec.nms) {
                auto order=output.format().order;
                if(order!=HAILO_FORMAT_ORDER_HAILO_NMS_BY_CLASS && order!=HAILO_FORMAT_ORDER_HAILO_NMS)
                    throw std::runtime_error("Unsupported NMS order (segmentation/by-score need a separate decoder)");
                output.set_format_order(HAILO_FORMAT_ORDER_HAILO_NMS_BY_CLASS);
                output.set_nms_score_threshold(confidence);
                output.set_nms_iou_threshold(iou);
                auto nms=output.get_nms_shape().expect("NMS metadata missing");
                spec.classes=nms.number_of_classes;spec.max_boxes=nms.max_bboxes_per_class;
            } else {
                output.set_format_order(HAILO_FORMAT_ORDER_NHWC);
                auto s=output.shape();spec.height=s.height;spec.width=s.width;spec.channels=s.features;
            }
            spec.bytes=output.get_frame_size();output_specs.push_back(spec);
            std::cerr<<"Output "<<name<<" bytes="<<spec.bytes<<" nms="<<spec.nms<<" classes="<<spec.classes<<'\n';
        }
        configured=model->configure().expect("InferModel configure failed");
        auto capacity=configured.get_async_queue_size().expect("Async queue size unavailable");
        if(count>capacity)throw std::runtime_error("Requested in-flight exceeds HailoRT queue capacity");
        state=std::make_shared<State>(count);
        std::cerr<<"Input "<<input_spec.width<<'x'<<input_spec.height<<" bytes="<<input_spec.bytes
                 <<" float32="<<input_spec.float32<<"; batch=1 in-flight="<<count<<'\n';
    }
};
HailoInferenceEngine::HailoInferenceEngine(const std::string&p,unsigned n,bool f,float c,float i):impl_(std::make_unique<Impl>(p,n,f,c,i)) {}
HailoInferenceEngine::~HailoInferenceEngine(){try{shutdown();}catch(const std::exception&e){std::cerr<<"NPU shutdown: "<<e.what()<<'\n';}}
const TensorSpec &HailoInferenceEngine::input() const{return impl_->input_spec;}
const std::vector<TensorSpec> &HailoInferenceEngine::outputs() const{return impl_->output_specs;}
bool HailoInferenceEngine::wait_ready(std::chrono::milliseconds timeout) {
    auto s=impl_->state;std::unique_lock lock(s->mutex);
    bool ready=s->ready.wait_for(lock,timeout,[&]{return s->stopping||s->error||s->pending<s->limit;});
    if(s->error)throw std::runtime_error("Async device failure: "+std::to_string(s->error));
    return ready&&!s->stopping;
}
void HailoInferenceEngine::submit(Frame frame,Prepared prepared) {
    auto s=impl_->state;
    auto job=std::make_shared<Impl::Job>();job->result=std::make_shared<InferenceResult>();
    job->result->frame=std::move(frame);job->result->transform=prepared.transform;
    job->input=Buffer::allocate(impl_->input_spec.bytes);
    if(prepared.rgb.total()*prepared.rgb.elemSize()!=job->input.size)throw std::runtime_error("Submission input size mismatch");
    std::memcpy(job->input.data.get(),prepared.rgb.data,job->input.size);
    job->bindings=impl_->configured.create_bindings().expect("Create bindings failed");
    auto check=[](hailo_status status){if(status!=HAILO_SUCCESS)throw hailort::hailort_error(status,"Set infer buffer failed");};
    check(job->bindings.input()->set_buffer(hailort::MemoryView(job->input.data.get(),job->input.size)));
    for(const auto &spec:impl_->output_specs) {
        auto buffer=Buffer::allocate(spec.bytes);
        check(job->bindings.output(spec.name)->set_buffer(hailort::MemoryView(buffer.data.get(),buffer.size)));
        job->result->outputs.push_back({spec,std::move(buffer)});
    }
    check(impl_->configured.wait_for_async_ready(std::chrono::milliseconds(1000)));
    {std::lock_guard lock(s->mutex);
        if(s->stopping||s->pending>=s->limit)throw std::runtime_error("No reserved async capacity");
        ++s->pending;
    }
    job->result->submitted=Clock::now();
    auto launched=impl_->configured.run_async(job->bindings,[s,job](const hailort::AsyncInferCompletionInfo &info){
        job->result->status=int(info.status);job->result->completed=Clock::now();
        if(info.status==HAILO_SUCCESS)++s->completions;
        // Keep callback short; never decode, draw, or touch UART here.
        s->done.push(job->result);
        {std::lock_guard lock(s->mutex);if(info.status!=HAILO_SUCCESS)s->error=int(info.status);--s->pending;}s->ready.notify_all();
    });
    if(!launched) {
        {std::lock_guard lock(s->mutex);--s->pending;}s->ready.notify_all();
        throw hailort::hailort_error(launched.status(),"run_async failed");
    }
    launched.value().detach(); // callback owns buffers/bindings until completion.
}
std::shared_ptr<InferenceResult> HailoInferenceEngine::receive(std::chrono::milliseconds timeout) {
    auto item=impl_->state->done.pop(timeout);return item?std::move(*item):nullptr;
}
std::size_t HailoInferenceEngine::pending() const {auto s=impl_->state;std::lock_guard lock(s->mutex);return s->pending;}
std::uint64_t HailoInferenceEngine::completed() const{return impl_->state->completions.load();}
std::size_t HailoInferenceEngine::dropped() const {return impl_->state->done.dropped();}
void HailoInferenceEngine::drain() {
    auto s=impl_->state;std::unique_lock lock(s->mutex);
    if(!s->ready.wait_for(lock,std::chrono::seconds(10),[&]{return s->pending==0;}))
        throw std::runtime_error("Timed out draining async jobs");
    if(s->error)throw std::runtime_error("Async completion failure: "+std::to_string(s->error));
}
void HailoInferenceEngine::shutdown() {
    if(!impl_||!impl_->state)return;
    auto s=impl_->state;
    {std::lock_guard lock(s->mutex);if(s->stopping)return;s->stopping=true;}s->ready.notify_all();
    auto status=impl_->configured.shutdown();drain();s->done.close();
    if(status!=HAILO_SUCCESS)throw hailort::hailort_error(status,"Configured model shutdown failed");
}
#else
struct HailoInferenceEngine::Impl {};
HailoInferenceEngine::HailoInferenceEngine(const std::string&,unsigned,bool,float,float){throw std::runtime_error("Built without HailoRT; use --capture-only or --uart-loopback");}
HailoInferenceEngine::~HailoInferenceEngine()=default;
const TensorSpec &HailoInferenceEngine::input()const{throw std::logic_error("No NPU backend");}
const std::vector<TensorSpec>&HailoInferenceEngine::outputs()const{throw std::logic_error("No NPU backend");}
bool HailoInferenceEngine::wait_ready(std::chrono::milliseconds){return false;}
void HailoInferenceEngine::submit(Frame,Prepared){throw std::logic_error("No NPU backend");}
std::shared_ptr<InferenceResult>HailoInferenceEngine::receive(std::chrono::milliseconds){return {};}
std::size_t HailoInferenceEngine::pending()const{return 0;}
std::uint64_t HailoInferenceEngine::completed()const{return 0;}
std::size_t HailoInferenceEngine::dropped()const{return 0;}
void HailoInferenceEngine::drain(){}
void HailoInferenceEngine::shutdown(){}
#endif
}
