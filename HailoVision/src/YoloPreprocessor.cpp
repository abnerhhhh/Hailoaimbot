#include "YoloPreprocessor.hpp"
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace hv {
Prepared YoloPreprocessor::prepare(const cv::Mat &bgr,const TensorSpec &input,float float_scale) {
    if (bgr.empty() || bgr.type()!=CV_8UC3 || input.width<=0 || input.height<=0 || input.channels!=3)
        throw std::invalid_argument("Preprocessing requires BGR8 and a positive RGB model shape");
    Transform t;
    t.source_width=bgr.cols; t.source_height=bgr.rows;
    t.model_width=input.width; t.model_height=input.height;
    t.scale=std::min(float(input.width)/bgr.cols,float(input.height)/bgr.rows);
    int w=std::lround(bgr.cols*t.scale), h=std::lround(bgr.rows*t.scale);
    t.left=int(std::round((input.width-w)/2.0-0.1));
    t.top=int(std::round((input.height-h)/2.0-0.1));
    cv::Mat resized,padded,rgb;
    if(w==bgr.cols&&h==bgr.rows)resized=bgr;
    else cv::resize(bgr,resized,{w,h});
    cv::copyMakeBorder(resized,padded,t.top,input.height-h-t.top,t.left,input.width-w-t.left,
                      cv::BORDER_CONSTANT,cv::Scalar(114,114,114));
    cv::cvtColor(padded,rgb,cv::COLOR_BGR2RGB);
    if (input.float32) rgb.convertTo(rgb,CV_32FC3,float_scale);
    if (!rgb.isContinuous()) rgb=rgb.clone();
    if (rgb.total()*rgb.elemSize()!=input.bytes) throw std::runtime_error("Input tensor byte size mismatch");
    return {std::move(rgb),t};
}
cv::Rect2f YoloPreprocessor::map_box(float ymin,float xmin,float ymax,float xmax,const Transform &t) {
    if (!(t.scale>0)) throw std::invalid_argument("Invalid letterbox transform");
    float x1=std::clamp((xmin*t.model_width-t.left)/t.scale,0.F,float(t.source_width));
    float y1=std::clamp((ymin*t.model_height-t.top)/t.scale,0.F,float(t.source_height));
    float x2=std::clamp((xmax*t.model_width-t.left)/t.scale,0.F,float(t.source_width));
    float y2=std::clamp((ymax*t.model_height-t.top)/t.scale,0.F,float(t.source_height));
    return {x1,y1,std::max(0.F,x2-x1),std::max(0.F,y2-y1)};
}
}
