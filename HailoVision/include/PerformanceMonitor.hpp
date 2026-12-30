#pragma once
#include "Detection.hpp"
#include <atomic>
#include <deque>
#include <mutex>
#include <ostream>
namespace hv {
class PerformanceMonitor {
    Clock::time_point start_=Clock::now(); mutable std::mutex mutex_;
    std::deque<double> runtime_ms_,age_ms_;
public:
    std::atomic<std::uint64_t> captured{},submitted{},completed{},processed{},rendered{},errors{},reconnects{},driver_dropped{};
    void start() {start_=Clock::now();}
    void latency(double runtime,double age);
    double seconds() const;
    void report(std::ostream&,std::size_t capture_drops,std::size_t result_drops,std::uint64_t uart_drops,std::uint64_t uart_errors,std::size_t display_drops=0) const;
};
}
