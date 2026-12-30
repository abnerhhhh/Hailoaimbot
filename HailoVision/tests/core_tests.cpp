#include "YoloPreprocessor.hpp"
#include "YoloPostprocessor.hpp"
#include "VideoCaptureManager.hpp"
#include "SerialManager.hpp"
#include <opencv2/videoio.hpp>
#include <pty.h>
#include <unistd.h>
#include <poll.h>
#include <future>
#include <cstring>
#include <iostream>
#include <filesystem>
#include <cmath>
#include <limits>
namespace {
void check(bool value,const char *message){if(!value)throw std::runtime_error(message);}
template<class F>void rejects(F f){bool failed=false;try{f();}catch(const std::exception&){failed=true;}check(failed,"Expected rejection");}
hv::Tensor tensor(hv::TensorSpec spec,std::initializer_list<float> values){
    auto b=hv::Buffer::allocate(values.size()*sizeof(float));std::memcpy(b.data.get(),values.begin(),b.size);spec.bytes=b.size;return {spec,b};
}
void preprocess(){
    for(auto size:{cv::Size(1280,720),cv::Size(480,640),cv::Size(641,479)}){
        hv::TensorSpec spec{"input",640,640,3,640*640*3,false,false,0,0};
        cv::Mat bgr(size,CV_8UC3,cv::Scalar(10,20,30));auto p=hv::YoloPreprocessor::prepare(bgr,spec);
        check(p.rgb.at<cv::Vec3b>(320,320)==cv::Vec3b(30,20,10),"BGR/RGB mismatch");
        auto t=p.transform;auto box=hv::YoloPreprocessor::map_box(t.top/640.F,t.left/640.F,
            (t.top+size.height*t.scale)/640.F,(t.left+size.width*t.scale)/640.F,t);
        check(std::abs(box.x)<.001&&std::abs(box.y)<.001&&std::abs(box.width-size.width)<.01&&std::abs(box.height-size.height)<.01,"Letterbox mapping");
        spec.float32=true;spec.bytes*=4;auto f=hv::YoloPreprocessor::prepare(bgr,spec,1.F/255);
        check(std::abs(f.rgb.at<cv::Vec3f>(320,320)[0]-30.F/255)<.00001,"Float input scaling");
    }
}
void postprocess(){
    hv::PostprocessOptions options;options.confidence=.2;options.labels={"a","b"};
    hv::YoloPostprocessor post(options);hv::Transform t{.5F,0,140,1280,720,640,640};
    hv::TensorSpec spec{"nms",0,0,0,0,true,true,2,100};
    auto packed=tensor(spec,{0,1,140.F/640,0,500.F/640,1,.9F});
    auto d=post.process({packed},t);check(d.size()==1&&d[0].class_id==1,"Packed variable-length class layout");
    check(std::abs(d[0].box.width-1280)<.01&&std::abs(d[0].box.height-720)<.01,"NMS pixel mapping");
    auto truncated=tensor(spec,{0,1,.1F});rejects([&]{post.process({truncated},t);});
    auto corrupt=tensor(spec,{101});rejects([&]{post.process({corrupt},t);});
    auto nan=tensor(spec,{std::numeric_limits<float>::quiet_NaN()});rejects([&]{post.process({nan},t);});
    options.classes={0};check(hv::YoloPostprocessor(options).process({packed},t).empty(),"Class filtering");
    hv::PostprocessOptions raw;raw.mode="raw-yolov5";raw.confidence=.2;raw.raw_heads={{32,{{10,10},{10,10}}}};
    hv::TensorSpec rs{"head",1,1,12,0,false,true,0,0};
    auto head=tensor(rs,{0,0,0,0,0,0,0,0,0,0,0,0});
    auto boxes=hv::YoloPostprocessor(raw).process({head},{1,0,0,32,32,32,32});
    check(boxes.size()==1&&std::abs(boxes[0].confidence-.25)<.001,"Raw YOLOv5 sigmoid/objectness/NMS");
    check(std::abs(boxes[0].box.x-11)<.001&&std::abs(boxes[0].box.width-10)<.001,"Raw anchor decode");
    rejects([&]{post.process({head},t);});
}
void center_priority(){
    hv::PostprocessOptions options;options.confidence=.2F;options.labels={"a","b"};
    hv::TensorSpec spec{"nms",0,0,0,0,true,true,2,100};
    // 64x32 source letterboxed into 64x64: source center is (32,16).
    // A low-confidence center box is rejected; remaining classes compete by distance.
    auto packed=tensor(spec,{
        4,
        .4375F,0,.5625F,.125F,.99F,
        .4375F,.3125F,.5625F,.4375F,.7F,
        .4375F,.4375F,.5625F,.5625F,.6F,
        .4375F,.4375F,.5625F,.5625F,.1F,
        2,
        .4375F,.5625F,.5625F,.6875F,.8F,
        .625F,.4375F,.75F,.5625F,.95F});
    auto d=hv::YoloPostprocessor(options).process({packed},{1,0,16,64,32,64,64});
    check(d.size()==5,"Center priority must preserve confidence filtering");
    check(d[0].confidence==.6F&&d[1].confidence==.8F&&d[2].confidence==.7F&&
          d[3].confidence==.95F&&d[4].confidence==.99F,
          "Rank bbox centers by 2D source-image distance, then confidence on ties");
    check(hv::SerialManager::encode(d,1)=="28.0,36.0,12.0,20.0\n",
          "UART limit must select closest center instead of highest confidence");
    hv::Frame reduced{cv::Mat(32,64,CV_8UC3),1,hv::Clock::now(),128,64};
    check(hv::SerialManager::encode(hv::YoloPostprocessor::capture_coordinates(d,reduced),1)==
          "56.0,72.0,24.0,40.0\n","Reduced decode must preserve center-priority UART selection");
    options.classes={1};
    auto filtered=hv::YoloPostprocessor(options).process({packed},{1,0,16,64,32,64,64});
    check(filtered.size()==2&&filtered.front().confidence==.8F,"Center priority after class filtering");
    check(hv::YoloPostprocessor(options).process({tensor(spec,{0,0})},{1,0,16,64,32,64,64}).empty(),
          "Empty detections stay empty");
}
void queues(){
    hv::LatestQueue<int> q(1);q.push(1);q.push(2);check(q.dropped()==1,"Queue is not bounded");
    check(q.pop().value()==2,"Queue did not retain newest frame");
    auto waiter=std::async(std::launch::async,[&]{return q.pop(std::chrono::seconds(5));});
    q.close();check(waiter.wait_for(std::chrono::milliseconds(200))==std::future_status::ready,"Queue close did not wake waiter");
    check(!waiter.get()&&!q.push(3),"Closed queue accepted data");
}
void uart(){
    hv::Frame reduced{cv::Mat(360,640,CV_8UC3),1,hv::Clock::now(),1280,720};
    auto full=hv::YoloPostprocessor::capture_coordinates({{2,"body",.875F,{100,80,20,40}}},reduced);
    check(hv::SerialManager::encode(full)=="200.0,240.0,160.0,240.0\n","Reduced decode UART reference mapping");
    hv::Frame quarter{cv::Mat(180,320,CV_8UC3),1,hv::Clock::now(),1280,720};
    auto full_quarter=hv::YoloPostprocessor::capture_coordinates({{2,"body",.875F,{50,40,10,20}}},quarter);
    check(hv::SerialManager::encode(full_quarter)=="200.0,240.0,160.0,240.0\n","Quarter decode UART reference mapping");
    int master,slave;char name[128];check(openpty(&master,&slave,name,nullptr,nullptr)==0,"openpty failed");close(slave);
    {
        hv::SerialManager serial(name,115200);
        serial.send({{2,"body",.875F,{100,200,20,40}}});serial.finish();
        pollfd p{master,POLLIN,0};check(poll(&p,1,1000)>0,"PTY UART timeout");
        char data[256];auto n=read(master,data,sizeof(data));check(n>0&&std::string(data,n)=="100.0,120.0,200.0,240.0\n","UART x1,x2,y1,y2 protocol or writer failed");
        check(serial.errors==0,"UART errors");
    }
    close(master);
    check(openpty(&master,&slave,name,nullptr,nullptr)==0,"second openpty");close(slave);
    std::jthread echo([&]{
        pollfd p{master,POLLIN,0};if(poll(&p,1,1000)>0){char data[128];auto n=read(master,data,sizeof(data));if(n>0)write(master,data,n);}
    });
    check(hv::SerialManager::loopback(name,115200),"PTY full-duplex loopback");echo.join();close(master);
}
void file_capture(){
    auto path="/tmp/hailovision-test-"+std::to_string(getpid())+".avi";
    {cv::VideoWriter writer(path,cv::VideoWriter::fourcc('M','J','P','G'),30,{64,48});check(writer.isOpened(),"MJPG fixture writer");
        for(int i=0;i<4;++i)writer.write(cv::Mat(48,64,CV_8UC3,cv::Scalar(i*30,20,80)));}
    hv::CaptureOptions options;options.source=path;hv::PerformanceMonitor stats;hv::VideoCaptureManager capture(options,stats);
    capture.start();int count=0;
    while(!capture.frames.finished()){auto frame=capture.frames.pop();if(frame){++count;check(frame->image.size()==cv::Size(64,48),"File frame shape");}}
    capture.stop();std::filesystem::remove(path);check(count==4&&stats.captured==4,"File EOF/frame count");
    options.source="/dev/hailovision-nonexistent-camera";hv::VideoCaptureManager missing(options,stats);missing.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));auto before=hv::Clock::now();missing.stop();
    check(stats.reconnects>0&&hv::Clock::now()-before<std::chrono::seconds(1),"Reconnect backoff cannot be interrupted");
}
}
int main(){
    try{preprocess();postprocess();center_priority();queues();uart();file_capture();std::cout<<"PASS: preprocessing, packed NMS, raw YOLOv5, center priority, queue shutdown, PTY UART, file EOF, reconnect stop\n";return 0;}
    catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
