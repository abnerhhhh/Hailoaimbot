#include "PerformanceMonitor.hpp"
#include <algorithm>
#include <numeric>
namespace hv {
void PerformanceMonitor::latency(double runtime,double age) {
    std::lock_guard lock(mutex_);
    if (runtime_ms_.size()==512) {runtime_ms_.pop_front();age_ms_.pop_front();}
    runtime_ms_.push_back(runtime);age_ms_.push_back(age);
}
double PerformanceMonitor::seconds() const {return std::chrono::duration<double>(Clock::now()-start_).count();}
void PerformanceMonitor::report(std::ostream &out,std::size_t capture_drops,std::size_t result_drops,std::uint64_t uart_drops,std::uint64_t uart_errors,std::size_t display_drops) const {
    std::lock_guard lock(mutex_);
    const double elapsed=std::max(seconds(),.000001);
    auto mean=[](const auto &v){return v.empty()?0.:std::accumulate(v.begin(),v.end(),0.)/v.size();};
    auto p95=[](const auto &v){std::vector<double>a(v.begin(),v.end());if(a.empty())return 0.;std::sort(a.begin(),a.end());return a[std::min(a.size()-1,std::size_t(.95*a.size()))];};
    out<<"{\"seconds\":"<<elapsed<<",\"captured\":"<<captured<<",\"submitted\":"<<submitted<<",\"completed\":"<<completed
       <<",\"processed\":"<<processed<<",\"rendered\":"<<rendered<<",\"capture_fps\":"<<captured/elapsed
       <<",\"inference_fps\":"<<completed/elapsed<<",\"full_fps\":"<<processed/elapsed
       <<",\"runtime_mean_ms\":"<<mean(runtime_ms_)<<",\"runtime_p95_ms\":"<<p95(runtime_ms_)
       <<",\"software_age_mean_ms\":"<<mean(age_ms_)<<",\"software_age_p95_ms\":"<<p95(age_ms_)
       <<",\"capture_queue_drops\":"<<capture_drops<<",\"result_queue_drops\":"<<result_drops
       <<",\"display_queue_drops\":"<<display_drops<<",\"driver_dropped\":"<<driver_dropped<<",\"reconnects\":"<<reconnects
       <<",\"errors\":"<<errors<<",\"uart_drops\":"<<uart_drops<<",\"uart_errors\":"<<uart_errors<<"}\n";
}
}
