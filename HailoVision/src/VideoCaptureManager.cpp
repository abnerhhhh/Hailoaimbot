#include "VideoCaptureManager.hpp"
#include <opencv2/videoio.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <stdexcept>
namespace hv {
namespace {
int xioctl(int fd,unsigned long request,void *arg){int result;do{result=ioctl(fd,request,arg);}while(result<0&&errno==EINTR);return result;}
struct Camera {
    int fd=-1;std::vector<std::pair<void*,std::size_t>> maps;bool streaming{};
    ~Camera(){
        if(fd>=0){if(streaming){v4l2_buf_type type=V4L2_BUF_TYPE_VIDEO_CAPTURE;xioctl(fd,VIDIOC_STREAMOFF,&type);}
            for(auto [p,n]:maps)munmap(p,n);
            close(fd);}
    }
};
void require(bool condition,const std::string &message){if(!condition)throw std::runtime_error(message+": "+strerror(errno));}
}
VideoCaptureManager::VideoCaptureManager(CaptureOptions o,PerformanceMonitor &s):options_(std::move(o)),stats_(s),frames(options_.capacity) {}
VideoCaptureManager::~VideoCaptureManager(){stop();}
void VideoCaptureManager::start(){if(thread_.joinable())throw std::logic_error("Capture already started");thread_=std::thread(&VideoCaptureManager::worker,this);}
void VideoCaptureManager::stop(){stop_=true;wake_.notify_all();frames.close();if(thread_.joinable())thread_.join();}
std::string VideoCaptureManager::error(){std::lock_guard lock(mutex_);return error_;}
void VideoCaptureManager::worker() {
    std::string path=options_.source;
    if(!path.empty()&&path.find_first_not_of("0123456789")==std::string::npos)path="/dev/video"+path;
    struct stat info{};bool camera_source=path.rfind("/dev/",0)==0||(stat(path.c_str(),&info)==0&&S_ISCHR(info.st_mode));
    if(!camera_source) {
        if(options_.decode_reduction!=1){
            {std::lock_guard lock(mutex_);error_="JPEG decode reduction is only available for MJPG UVC sources";}
            ++stats_.errors;frames.close();return;
        }
        try{file();}catch(const std::exception &e){std::lock_guard lock(mutex_);error_=e.what();++stats_.errors;}
        frames.close();return;
    }
    while(!stop_) {
        try{camera(path);}
        catch(const std::exception &e){
            if(stop_)break;
            {std::lock_guard lock(mutex_);error_=e.what();}
            ++stats_.reconnects;std::cerr<<"Capture retry: "<<e.what()<<'\n';
            std::unique_lock lock(mutex_);wake_.wait_for(lock,std::chrono::seconds(1),[&]{return bool(stop_);});
        }
    }
    frames.close();
}
void VideoCaptureManager::camera(const std::string &path) {
    Camera camera;camera.fd=open(path.c_str(),O_RDWR|O_NONBLOCK|O_CLOEXEC);require(camera.fd>=0,"Open "+path);
    v4l2_capability caps{};require(xioctl(camera.fd,VIDIOC_QUERYCAP,&caps)==0,"V4L2 QUERYCAP");
    auto capabilities=(caps.capabilities&V4L2_CAP_DEVICE_CAPS)?caps.device_caps:caps.capabilities;
    if(!(capabilities&V4L2_CAP_VIDEO_CAPTURE)||!(capabilities&V4L2_CAP_STREAMING))throw std::runtime_error("Not a streaming VIDEO_CAPTURE device");
    v4l2_format fmt{};fmt.type=V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width=options_.width;fmt.fmt.pix.height=options_.height;
    fmt.fmt.pix.pixelformat=options_.fourcc=="YUYV"?V4L2_PIX_FMT_YUYV:V4L2_PIX_FMT_MJPEG;
    fmt.fmt.pix.field=V4L2_FIELD_ANY;require(xioctl(camera.fd,VIDIOC_S_FMT,&fmt)==0,"V4L2 S_FMT");
    if(fmt.fmt.pix.pixelformat!=V4L2_PIX_FMT_MJPEG&&fmt.fmt.pix.pixelformat!=V4L2_PIX_FMT_YUYV)throw std::runtime_error("Only MJPG/YUYV capture supported");
    if(options_.decode_reduction!=1 && fmt.fmt.pix.pixelformat!=V4L2_PIX_FMT_MJPEG)
        throw std::runtime_error("Reduced JPEG decode requires MJPG format");
    v4l2_streamparm parameters{};parameters.type=V4L2_BUF_TYPE_VIDEO_CAPTURE;
    parameters.parm.capture.timeperframe.numerator=1;parameters.parm.capture.timeperframe.denominator=options_.fps;
    require(xioctl(camera.fd,VIDIOC_S_PARM,&parameters)==0,"V4L2 S_PARM");
    std::cerr<<"V4L2 "<<path<<" negotiated "<<fmt.fmt.pix.width<<'x'<<fmt.fmt.pix.height<<" "
             <<parameters.parm.capture.timeperframe.denominator<<'/'<<parameters.parm.capture.timeperframe.numerator<<" fps\n";
    v4l2_requestbuffers request{};request.count=options_.buffers;request.type=V4L2_BUF_TYPE_VIDEO_CAPTURE;request.memory=V4L2_MEMORY_MMAP;
    require(xioctl(camera.fd,VIDIOC_REQBUFS,&request)==0&&request.count>=2,"V4L2 requires at least 2 driver buffers");
    for(unsigned i=0;i<request.count;++i){
        v4l2_buffer b{};b.type=request.type;b.memory=request.memory;b.index=i;
        require(xioctl(camera.fd,VIDIOC_QUERYBUF,&b)==0,"V4L2 QUERYBUF");
        auto *address=mmap(nullptr,b.length,PROT_READ|PROT_WRITE,MAP_SHARED,camera.fd,b.m.offset);
        require(address!=MAP_FAILED,"V4L2 mmap");camera.maps.emplace_back(address,b.length);
        require(xioctl(camera.fd,VIDIOC_QBUF,&b)==0,"V4L2 QBUF");
    }
    v4l2_buf_type type=V4L2_BUF_TYPE_VIDEO_CAPTURE;
    require(xioctl(camera.fd,VIDIOC_STREAMON,&type)==0,"V4L2 STREAMON");camera.streaming=true;
    {std::lock_guard lock(mutex_);error_.clear();}
    auto last_frame=Clock::now();bool logged_decoded_size=false;
    while(!stop_) {
        pollfd event{camera.fd,POLLIN,0};int ready=poll(&event,1,100);
        if(ready<0){if(errno==EINTR)continue;throw std::runtime_error("V4L2 poll failed");}
        if(!ready){if(Clock::now()-last_frame>std::chrono::seconds(3))throw std::runtime_error("V4L2 no frames for 3 seconds");continue;}
        if(event.revents&(POLLERR|POLLHUP|POLLNVAL))throw std::runtime_error("V4L2 disconnected");
        v4l2_buffer latest{};bool have=false;
        for(unsigned i=0;i<request.count;++i){
            v4l2_buffer b{};b.type=request.type;b.memory=request.memory;
            if(xioctl(camera.fd,VIDIOC_DQBUF,&b)<0){if(errno==EAGAIN)break;throw std::runtime_error("V4L2 DQBUF failed");}
            if(b.index>=camera.maps.size())throw std::runtime_error("V4L2 invalid buffer index");
            if(have){require(xioctl(camera.fd,VIDIOC_QBUF,&latest)==0,"V4L2 drop QBUF");++stats_.driver_dropped;}
            latest=b;have=true;
        }
        if(!have)continue;
        auto captured=Clock::now();last_frame=captured;
        auto [data,length]=camera.maps[latest.index];cv::Mat image;
        if(latest.bytesused>length)throw std::runtime_error("V4L2 invalid payload size");
        if(fmt.fmt.pix.pixelformat==V4L2_PIX_FMT_MJPEG){
            int flags=options_.decode_reduction==2?cv::IMREAD_REDUCED_COLOR_2:
                      options_.decode_reduction==4?cv::IMREAD_REDUCED_COLOR_4:cv::IMREAD_COLOR;
            image=cv::imdecode(cv::Mat(1,int(latest.bytesused),CV_8U,data),flags);
        }
        else {
            if(latest.bytesused<std::size_t(fmt.fmt.pix.bytesperline)*fmt.fmt.pix.height)throw std::runtime_error("Truncated YUYV frame");
            cv::cvtColor(cv::Mat(fmt.fmt.pix.height,fmt.fmt.pix.width,CV_8UC2,data,fmt.fmt.pix.bytesperline),image,cv::COLOR_YUV2BGR_YUY2);
        }
        require(xioctl(camera.fd,VIDIOC_QBUF,&latest)==0,"V4L2 return QBUF");
        if(image.empty()){++stats_.errors;continue;}
        if(!logged_decoded_size){
            std::cerr<<"Decoded frame "<<image.cols<<'x'<<image.rows<<"; UART reference "
                     <<fmt.fmt.pix.width<<'x'<<fmt.fmt.pix.height<<'\n';logged_decoded_size=true;
        }
        auto id=++stats_.captured;frames.push({std::move(image),id,captured,int(fmt.fmt.pix.width),int(fmt.fmt.pix.height)});
    }
}
void VideoCaptureManager::file() {
    cv::VideoCapture cap(options_.source);
    if(!cap.isOpened())throw std::runtime_error("Cannot open video file: "+options_.source);
    double rate=cap.get(cv::CAP_PROP_FPS);if(!(rate>0&&rate<1000))rate=options_.fps;
    auto next=Clock::now();
    while(!stop_) {
        cv::Mat image;
        if(!cap.read(image)||image.empty()){
            if(options_.loop&&cap.set(cv::CAP_PROP_POS_FRAMES,0))continue;
            break;
        }
        frames.push({std::move(image),++stats_.captured,Clock::now()});
        next+=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1/rate));
        std::unique_lock lock(mutex_);wake_.wait_until(lock,next,[&]{return bool(stop_);});
    }
}
}
