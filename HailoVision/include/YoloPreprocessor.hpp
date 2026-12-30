#pragma once
#include "Detection.hpp"
namespace hv {
class YoloPreprocessor {
public:
    static Prepared prepare(const cv::Mat &bgr, const TensorSpec &input, float float_scale=1.0F);
    static cv::Rect2f map_box(float ymin,float xmin,float ymax,float xmax,const Transform &t);
};
}
