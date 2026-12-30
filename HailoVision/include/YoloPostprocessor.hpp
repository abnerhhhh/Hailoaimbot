#pragma once
#include "Detection.hpp"
#include <array>
#include <set>
namespace hv {
struct RawHead { int stride{}; std::vector<cv::Size2f> anchors; };
struct PostprocessOptions {
    float confidence=.5F, iou=.7F;
    std::vector<std::string> labels{"body"}; std::set<int> classes;
    std::string mode="auto"; bool raw_logits=true; std::vector<RawHead> raw_heads;
};
class YoloPostprocessor {
    PostprocessOptions options_;
    void add(std::vector<Detection>&,int,float,float,float,float,float,const Transform&) const;
public:
    explicit YoloPostprocessor(PostprocessOptions options):options_(std::move(options)) {}
    std::vector<Detection> process(const std::vector<Tensor>&,const Transform&) const;
    static std::vector<Detection> capture_coordinates(const std::vector<Detection>&,const Frame&);
};
}
