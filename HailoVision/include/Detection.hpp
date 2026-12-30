#pragma once
#include <opencv2/core.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace hv {
using Clock = std::chrono::steady_clock;
struct Detection { int class_id{}; std::string name; float confidence{}; cv::Rect2f box; };
struct Frame {
    cv::Mat image; std::uint64_t id{}; Clock::time_point captured{};
    int capture_width{}, capture_height{}; // UART reference before reduced JPEG decoding.
};
struct Transform { float scale{}; int left{}, top{}, source_width{}, source_height{}, model_width{}, model_height{}; };
struct TensorSpec {
    std::string name; int height{}, width{}, channels{}; std::size_t bytes{};
    bool nms{}, float32{}; unsigned classes{}, max_boxes{};
};
struct Buffer {
    std::shared_ptr<std::uint8_t> data; std::size_t size{};
    static Buffer allocate(std::size_t size);
};
struct Tensor { TensorSpec spec; Buffer buffer; };
struct Prepared { cv::Mat rgb; Transform transform; };
struct InferenceResult {
    Frame frame; Transform transform; std::vector<Tensor> outputs;
    Clock::time_point submitted{}, completed{}; int status{};
};
struct DisplayResult { Frame frame; std::vector<Detection> detections; };
}
