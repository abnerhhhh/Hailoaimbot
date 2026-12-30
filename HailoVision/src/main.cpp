#include "EnvironmentProbe.hpp"
#include "VideoCaptureManager.hpp"
#include "HailoInferenceEngine.hpp"
#include "YoloPreprocessor.hpp"
#include "YoloPostprocessor.hpp"
#include "SerialManager.hpp"
#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/imgcodecs.hpp>
#include <yaml-cpp/yaml.h>
#include <csignal>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>
namespace {
volatile std::sig_atomic_t interrupted=0;
void signal_handler(int){interrupted=1;}
struct Options {
    hv::CaptureOptions capture;hv::PostprocessOptions post;
    std::string hef="models/best2.hef",image,report,detections,snapshot,serial="/dev/serial0";
    double seconds=0,stats_interval=2;std::uint64_t frames=0;int baud=115200;unsigned in_flight=1,uart_max=1;
    bool check=false,capture_only=false,benchmark=false,uart=false,display=false,loopback=false,float_input=false,verify_echo=false;
    float float_scale=1;
};
void help(){
    std::cout<<"HailoVision " HV_VERSION " C++20 / HailoRT\n"
      "Usage: hailovision [--config config/config.yaml] [options]\n"
      " --hef FILE --video DEVICE|INDEX|FILE --width N --height N --fps N\n"
      " --fourcc MJPG|YUYV --capture-buffers N --loop --image FILE\n"
      " --decode-reduction 1|2|4 (MJPG UVC; UART stays in original capture coordinates)\n"
      " --conf F --iou F --classes 0,1 --in-flight 1|2 --postprocess auto|nms|raw-yolov5\n"
      " --serial DEVICE (enables UART) --baud N --uart --no-uart --uart-max N\n"
      " --display --no-display --capture-only --benchmark --seconds N --frames N\n"
      " --report FILE --detections FILE (JSONL) --snapshot FILE\n"
      " --stats-interval SECONDS (default 2; 0 disables periodic JSON statistics)\n"
      " --uart-loopback (TX/RX jumper only; sends a test line and verifies echo)\n"
      " --uart-verify-echo (TX/RX jumper only; verify each actual detection packet)\n"
      " --float-input --input-scale F (explicit FLOAT32 host format and scaling)\n"
      " --check-environment [--hef FILE] --help --version\n"
      "Defaults: best2, 720p60 MJPG, batch=1, in-flight=1, conf=.5, headless, UART off.\n"
      "Benchmark excludes capture/resize/host decoding/display/UART; runtime CPU NMS is included.\n";
}
template<class T>void yv(const YAML::Node &n,const char*k,T &v){if(n&&n[k])v=n[k].as<T>();}
void load_config(Options &o,const std::string &path){
    auto n=YAML::LoadFile(path);auto model=n["model"],cap=n["capture"],uart=n["uart"];
    yv(model,"hef",o.hef);yv(model,"confidence",o.post.confidence);
    if(model&&model["labels"])o.post.labels=model["labels"].as<std::vector<std::string>>();
    yv(cap,"source",o.capture.source);yv(cap,"width",o.capture.width);yv(cap,"height",o.capture.height);
    yv(cap,"fps",o.capture.fps);yv(cap,"fourcc",o.capture.fourcc);yv(cap,"driver_buffers",o.capture.buffers);
    yv(cap,"queue_capacity",o.capture.capacity);yv(cap,"loop",o.capture.loop);
    yv(cap,"decode_reduction",o.capture.decode_reduction);
    yv(uart,"enabled",o.uart);yv(uart,"device",o.serial);yv(uart,"baud",o.baud);yv(uart,"max_detections",o.uart_max);
    yv(n["inference"],"max_in_flight",o.in_flight);yv(n["inference"],"float_input",o.float_input);
    yv(n["inference"],"input_scale",o.float_scale);yv(n["display"],"enabled",o.display);
    auto post=n["postprocess"];yv(post,"mode",o.post.mode);yv(post,"raw_logits",o.post.raw_logits);yv(post,"iou",o.post.iou);
    if(post&&post["raw_heads"])for(const auto &head:post["raw_heads"]){
        hv::RawHead h;h.stride=head["stride"].as<int>();
        for(const auto &a:head["anchors"])h.anchors.emplace_back(a[0].as<float>(),a[1].as<float>());
        o.post.raw_heads.push_back(std::move(h));
    }
}
Options parse(int argc,char **argv){
    Options o;
    for(int i=1;i<argc;++i)if(std::string(argv[i])=="--config"){
        if(++i==argc)throw std::invalid_argument("--config needs a path");
        load_config(o,argv[i]);
    }
    for(int i=1;i<argc;++i){
        std::string a=argv[i];auto val=[&](){if(++i==argc)throw std::invalid_argument(a+" needs a value");return std::string(argv[i]);};
        if(a=="--help"||a=="-h"){help();std::exit(0);}else if(a=="--version"){std::cout<<HV_VERSION<<'\n';std::exit(0);}
        else if(a=="--config")val();else if(a=="--check-environment")o.check=true;
        else if(a=="--hef")o.hef=val();else if(a=="--video")o.capture.source=val();else if(a=="--image")o.image=val();
        else if(a=="--width")o.capture.width=std::stoi(val());else if(a=="--height")o.capture.height=std::stoi(val());
        else if(a=="--fps")o.capture.fps=std::stoi(val());else if(a=="--fourcc")o.capture.fourcc=val();
        else if(a=="--capture-buffers")o.capture.buffers=std::stoi(val());else if(a=="--seconds")o.seconds=std::stod(val());
        else if(a=="--decode-reduction")o.capture.decode_reduction=std::stoi(val());
        else if(a=="--frames")o.frames=std::stoull(val());else if(a=="--conf")o.post.confidence=std::stof(val());
        else if(a=="--stats-interval")o.stats_interval=std::stod(val());
        else if(a=="--iou")o.post.iou=std::stof(val());else if(a=="--in-flight")o.in_flight=std::stoul(val());
        else if(a=="--uart-max")o.uart_max=std::stoul(val());
        else if(a=="--classes"){std::istringstream in(val());std::string n;while(std::getline(in,n,','))o.post.classes.insert(std::stoi(n));}
        else if(a=="--postprocess")o.post.mode=val();else if(a=="--serial"){o.serial=val();o.uart=true;}
        else if(a=="--baud")o.baud=std::stoi(val());else if(a=="--uart")o.uart=true;else if(a=="--no-uart")o.uart=false;
        else if(a=="--display")o.display=true;else if(a=="--no-display")o.display=false;
        else if(a=="--capture-only")o.capture_only=true;else if(a=="--benchmark")o.benchmark=true;
        else if(a=="--uart-loopback")o.loopback=true;else if(a=="--loop")o.capture.loop=true;
        else if(a=="--uart-verify-echo"){o.verify_echo=true;o.uart=true;}
        else if(a=="--report")o.report=val();else if(a=="--detections")o.detections=val();else if(a=="--snapshot")o.snapshot=val();
        else if(a=="--float-input")o.float_input=true;else if(a=="--input-scale")o.float_scale=std::stof(val());
        else throw std::invalid_argument("Unknown argument: "+a);
    }
    if(o.capture.width<1||o.capture.height<1||o.capture.width>8192||o.capture.height>8192||o.capture.fps<1||o.capture.fps>240||
       o.capture.buffers<2||o.capture.buffers>8||o.capture.capacity<1||o.capture.capacity>8||o.in_flight<1||o.in_flight>8||
       !std::isfinite(o.seconds)||o.seconds<0||!std::isfinite(o.post.confidence)||o.post.confidence<0||o.post.confidence>1||
       !std::isfinite(o.post.iou)||o.post.iou<0||o.post.iou>1||!std::isfinite(o.float_scale)||o.float_scale<=0||
       !std::isfinite(o.stats_interval)||o.stats_interval<0)
        throw std::invalid_argument("Invalid dimensions/rate/buffer/threshold/duration");
    if(o.capture.fourcc!="MJPG"&&o.capture.fourcc!="YUYV")throw std::invalid_argument("fourcc must be MJPG or YUYV");
    if(o.capture.decode_reduction!=1&&o.capture.decode_reduction!=2&&o.capture.decode_reduction!=4)
        throw std::invalid_argument("decode-reduction must be 1, 2 or 4");
    if(o.capture.decode_reduction!=1&&o.capture.fourcc!="MJPG")throw std::invalid_argument("decode-reduction requires MJPG");
    if(o.benchmark&&o.capture_only)throw std::invalid_argument("benchmark and capture-only are separate modes");
    if((o.benchmark||o.capture_only)&&o.seconds==0&&o.frames==0)o.seconds=10;
    if(o.display&&!getenv("DISPLAY")&&!getenv("WAYLAND_DISPLAY"))throw std::runtime_error("No GUI session; use --no-display");
    return o;
}
std::string quote(const std::string &s){
    std::ostringstream out;out<<'"';for(unsigned char c:s){if(c=='"'||c=='\\')out<<'\\'<<char(c);
        else if(c<32)out<<"\\u00"<<"0123456789abcdef"[c>>4]<<"0123456789abcdef"[c&15];else out<<char(c);}out<<'"';return out.str();
}
void detections_json(std::ostream &out,const hv::Frame &f,const std::vector<hv::Detection>&d){
    out<<"{\"frame\":"<<f.id<<",\"width\":"<<f.image.cols<<",\"height\":"<<f.image.rows
       <<",\"capture_width\":"<<(f.capture_width?f.capture_width:f.image.cols)
       <<",\"capture_height\":"<<(f.capture_height?f.capture_height:f.image.rows)<<",\"detections\":[";
    bool comma=false;for(const auto &x:d){if(comma)out<<',';comma=true;out<<"{\"class_id\":"<<x.class_id<<",\"name\":"<<quote(x.name)
       <<",\"confidence\":"<<x.confidence<<",\"xyxy\":["<<x.box.x<<','<<x.box.y<<','<<x.box.x+x.box.width<<','<<x.box.y+x.box.height<<"]}";}
    out<<"]}\n";
}
void draw(hv::DisplayResult &r){
    for(const auto &d:r.detections){cv::rectangle(r.frame.image,d.box,{30,220,80},2);
        std::ostringstream label;label<<d.class_id<<' '<<d.name<<' '<<std::fixed<<std::setprecision(2)<<d.confidence;
        cv::putText(r.frame.image,label.str(),{int(d.box.x),std::max(16,int(d.box.y)-5)},cv::FONT_HERSHEY_SIMPLEX,.6,{30,220,80},2);}
}
}
int main(int argc,char **argv){
    try {
        auto o=parse(argc,argv);if(argc==1){help();return 0;}
        if(o.check){bool explicit_hef=false;for(int i=1;i<argc;++i)if(std::string(argv[i])=="--hef")explicit_hef=true;
            return hailovision::check_environment(std::cout,explicit_hef?o.hef:"");}
        if(o.loopback)return hv::SerialManager::loopback(o.serial,o.baud)?0:1;
        std::signal(SIGINT,signal_handler);std::signal(SIGTERM,signal_handler);cv::setNumThreads(2);
        hv::PerformanceMonitor stats;std::atomic<bool> stopping{false},producer_done{false},result_done{false};
        std::mutex failure_mutex;std::exception_ptr failure;
        auto record_failure=[&](){std::lock_guard lock(failure_mutex);if(!failure)failure=std::current_exception();++stats.errors;stopping=true;};
        std::unique_ptr<hv::HailoInferenceEngine> engine;
        if(!o.capture_only)engine=std::make_unique<hv::HailoInferenceEngine>(o.hef,o.in_flight,o.float_input,o.post.confidence,o.post.iou);
        if(!o.capture_only&&!o.benchmark){
            auto sidecar=std::filesystem::path(o.hef).replace_extension(".json");
            if(std::filesystem::exists(sidecar)){auto labels=YAML::LoadFile(sidecar.string())["classes"];
                if(labels&&labels.IsMap()){o.post.labels.clear();for(std::size_t i=0;i<labels.size();++i)o.post.labels.push_back(labels[std::to_string(i)].as<std::string>());}}
            for(const auto&s:engine->outputs())if(s.nms&&s.classes!=o.post.labels.size())throw std::runtime_error("Labels do not match HEF class count");
            if(o.post.labels.empty())throw std::runtime_error("Empty label list");
            for(int id:o.post.classes)if(id<0||std::size_t(id)>=o.post.labels.size())throw std::runtime_error("Invalid class filter ID");
        }
        hv::YoloPostprocessor post(o.post);std::unique_ptr<hv::SerialManager> serial;
        if(o.uart&&!o.benchmark&&!o.capture_only)serial=std::make_unique<hv::SerialManager>(o.serial,o.baud,o.verify_echo);
        std::ofstream detection_file;if(!o.detections.empty()){detection_file.open(o.detections);if(!detection_file)throw std::runtime_error("Cannot open detection log");}
        hv::LatestQueue<hv::DisplayResult> display(1);std::unique_ptr<hv::VideoCaptureManager> capture;
        if(!o.benchmark&&o.image.empty())capture=std::make_unique<hv::VideoCaptureManager>(o.capture,stats);
        bool snapshot_written=false;
        auto output_result=[&](hv::Frame frame,std::vector<hv::Detection> detections){
            if(serial){
                if((frame.capture_width>0&&frame.capture_width!=frame.image.cols)||
                   (frame.capture_height>0&&frame.capture_height!=frame.image.rows))
                    serial->send(hv::YoloPostprocessor::capture_coordinates(detections,frame),o.uart_max);
                else serial->send(detections,o.uart_max);
            }
            if(detection_file)detections_json(detection_file,frame,detections);
            if(!o.snapshot.empty()&&!snapshot_written){hv::DisplayResult annotated{frame,detections};annotated.frame.image=frame.image.clone();draw(annotated);
                if(!cv::imwrite(o.snapshot,annotated.frame.image))throw std::runtime_error("Snapshot write failed");
                snapshot_written=true;}
            if(o.display)display.push({std::move(frame),std::move(detections)});
        };
        cv::Mat benchmark_image;hv::Prepared benchmark_prepared;
        if(o.benchmark){
            benchmark_image=o.image.empty()?cv::Mat(engine->input().height,engine->input().width,CV_8UC3,cv::Scalar(114,114,114)):cv::imread(o.image);
            benchmark_prepared=hv::YoloPreprocessor::prepare(benchmark_image,engine->input(),o.float_scale);
            engine->submit({benchmark_image,0,hv::Clock::now()},benchmark_prepared);
            auto warmup=engine->receive(std::chrono::seconds(10));if(!warmup||warmup->status)throw std::runtime_error("Benchmark warmup failed");
        }
        const auto warmup_completed=engine?engine->completed():0;
        if(o.display){
            cv::namedWindow("HailoVision",cv::WINDOW_NORMAL|cv::WINDOW_GUI_NORMAL);
            cv::resizeWindow("HailoVision",960,540);
            cv::moveWindow("HailoVision",20,50);
        }
        stats.start();if(capture)capture->start();
        std::jthread consumer;
        if(engine)consumer=std::jthread([&](std::stop_token token){
            try {
                auto consume=[&](std::shared_ptr<hv::InferenceResult> r){
                    if(r->status)throw std::runtime_error("Async completion status="+std::to_string(r->status));
                    auto captured=r->frame.captured;
                    if(!o.benchmark){auto d=post.process(r->outputs,r->transform);++stats.processed;output_result(std::move(r->frame),std::move(d));}
                    stats.latency(std::chrono::duration<double,std::milli>(r->completed-r->submitted).count(),
                        o.benchmark?0:std::chrono::duration<double,std::milli>(hv::Clock::now()-captured).count());
                };
                while((!producer_done||engine->pending())&&!token.stop_requested()){
                    auto r=engine->receive(std::chrono::milliseconds(100));if(r)consume(std::move(r));
                }
                while(auto r=engine->receive(std::chrono::milliseconds(0)))consume(std::move(r));
            }catch(...){record_failure();}
            result_done=true;display.close();
        });
        std::jthread producer([&](std::stop_token token){
            try {
                std::uint64_t issued=0;
                while(!stopping&&!interrupted&&!token.stop_requested()){
                    if(o.seconds>0&&stats.seconds()>=o.seconds)break;
                    if(o.frames&&issued>=o.frames)break;
                    if(engine&&!engine->wait_ready(std::chrono::milliseconds(100)))continue;
                    std::optional<hv::Frame> f;
                    if(o.benchmark)f=hv::Frame{benchmark_image,issued+1,hv::Clock::now()};
                    else if(!o.image.empty()){
                        if(issued)break;
                        auto image=cv::imread(o.image);if(image.empty())throw std::runtime_error("Cannot read image");
                        f=hv::Frame{std::move(image),1,hv::Clock::now()};++stats.captured;
                    }else{f=capture->frames.pop();if(!f){if(capture->frames.finished())break;continue;}}
                    if(o.capture_only){++stats.processed;output_result(std::move(*f),{});}
                    else{auto p=o.benchmark?benchmark_prepared:hv::YoloPreprocessor::prepare(f->image,engine->input(),o.float_scale);
                        engine->submit(std::move(*f),std::move(p));++stats.submitted;}
                    ++issued;
                }
                if(engine)engine->drain();
            }catch(...){record_failure();}
            producer_done=true;if(!engine){result_done=true;display.close();}
        });
        auto last_stats=hv::Clock::now();
        try {
            while(!result_done&&!interrupted&&!stopping){
                if(engine)stats.completed=engine->completed()-warmup_completed;
                if(o.display){
                    auto r=display.pop();if(r){
                        // Draw readable overlays on small decoded frames without changing UART coordinates.
                        if(r->frame.image.cols<640){
                            float scale=640.F/r->frame.image.cols;
                            cv::resize(r->frame.image,r->frame.image,{640,int(std::lround(r->frame.image.rows*scale))});
                            for(auto &d:r->detections){d.box.x*=scale;d.box.y*=scale;d.box.width*=scale;d.box.height*=scale;}
                        }
                        draw(*r);std::ostringstream text;text<<std::fixed<<std::setprecision(1)
                        <<"Capture "<<stats.captured/std::max(.001,stats.seconds())<<" Infer "<<stats.completed/std::max(.001,stats.seconds())<<" FPS";
                        cv::putText(r->frame.image,text.str(),{8,24},cv::FONT_HERSHEY_SIMPLEX,.6,{0,220,255},2);
                        cv::imshow("HailoVision",r->frame.image);++stats.rendered;}
                    if(cv::waitKey(1)==27){stopping=true;break;}
                }else std::this_thread::sleep_for(std::chrono::milliseconds(50));
                if(o.stats_interval>0&&std::chrono::duration<double>(hv::Clock::now()-last_stats).count()>=o.stats_interval){
                    stats.report(std::cout,capture?capture->frames.dropped():0,engine?engine->dropped():0,
                        serial?serial->dropped():0,serial?serial->errors.load():0,display.dropped());
                    std::cout.flush();last_stats=hv::Clock::now();
                }
            }
        }catch(...){record_failure();}
        stopping=true;producer.join();if(consumer.joinable())consumer.join();
        if(capture)capture->stop();
        if(engine)engine->shutdown();
        if(serial)serial->finish();
        if(o.display)cv::destroyAllWindows();
        auto cap_drops=capture?capture->frames.dropped():0,result_drops=engine?engine->dropped():0;
        if(engine)stats.completed=engine->completed()-warmup_completed;
        std::cout<<"mode="<<(o.benchmark?"runtime-only-benchmark":o.capture_only?"capture-only":"inference")
                 <<" (software latency excludes unobserved HDMI/display buffering)\n";
        auto report=[&](std::ostream &out){stats.report(out,cap_drops,result_drops,serial?serial->dropped():0,serial?serial->errors.load():0,display.dropped());};
        report(std::cout);if(!o.report.empty()){std::ofstream file(o.report);if(!file)throw std::runtime_error("Cannot open report");report(file);}
        if(serial)std::cout<<"uart_sent_packets="<<serial->sent<<" uart_verified_echo_packets="<<serial->verified<<'\n';
        if(failure)std::rethrow_exception(failure);
        if(stats.captured==0&&!o.benchmark)throw std::runtime_error("No frames captured");
        if(engine&&stats.completed==0)throw std::runtime_error("No inference completed");
        if(serial&&serial->errors)throw std::runtime_error("UART writer failed; see report");
        return 0;
    }catch(const std::exception &e){std::cerr<<"ERROR: "<<e.what()<<'\n';return 1;}
}
