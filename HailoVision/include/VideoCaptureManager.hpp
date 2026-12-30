#pragma once
#include "Detection.hpp"
#include "LatestQueue.hpp"
#include "PerformanceMonitor.hpp"
#include <atomic>
#include <condition_variable>
#include <thread>
namespace hv {
struct CaptureOptions {
    std::string source="/dev/video0",fourcc="MJPG";int width=1280,height=720,fps=60,buffers=2,decode_reduction=1;
    bool loop=false;std::size_t capacity=1;
};
class VideoCaptureManager {
    CaptureOptions options_;PerformanceMonitor &stats_;std::thread thread_;std::atomic<bool> stop_{false};
    std::mutex mutex_;std::condition_variable wake_;std::string error_;
    void worker();void camera(const std::string&);void file();
public:
    LatestQueue<Frame> frames;
    VideoCaptureManager(CaptureOptions options,PerformanceMonitor &stats);
    ~VideoCaptureManager();
    void start();void stop();std::string error();
};
}
