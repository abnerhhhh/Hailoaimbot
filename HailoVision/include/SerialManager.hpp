#pragma once
#include "Detection.hpp"
#include "LatestQueue.hpp"
#include <atomic>
#include <thread>
#include <termios.h>
namespace hv {
class SerialManager {
    int fd_=-1; termios previous_{}; bool saved_{},verify_echo_{};
    LatestQueue<std::string> queue_{1}; std::thread writer_;
    std::atomic<bool> stop_{false};
    void write_loop();
public:
    std::atomic<std::uint64_t> sent{},errors{},timeouts{},verified{};
    SerialManager(const std::string &device,int baud,bool verify_echo=false);
    ~SerialManager();
    SerialManager(const SerialManager&)=delete;
    SerialManager&operator=(const SerialManager&)=delete;
    void send(const std::vector<Detection>& detections,std::size_t max_detections=1);
    void finish();
    std::size_t dropped() const {return queue_.dropped();}
    static std::string encode(const std::vector<Detection>&,std::size_t max_detections=1);
    static bool loopback(const std::string &device,int baud);
};
}
