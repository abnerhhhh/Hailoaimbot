#include "YoloPostprocessor.hpp"
#include "YoloPreprocessor.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
namespace hv {
std::vector<Detection> YoloPostprocessor::capture_coordinates(const std::vector<Detection>& detections,const Frame &frame) {
    if(frame.image.empty())throw std::invalid_argument("Empty source frame");
    const float sx=frame.capture_width>0?float(frame.capture_width)/frame.image.cols:1.F;
    const float sy=frame.capture_height>0?float(frame.capture_height)/frame.image.rows:1.F;
    auto result=detections;
    for(auto &d:result){d.box.x*=sx;d.box.width*=sx;d.box.y*=sy;d.box.height*=sy;}
    return result;
}
void YoloPostprocessor::add(std::vector<Detection>& out,int cls,float score,float y1,float x1,float y2,float x2,const Transform &t) const {
    if(std::isfinite(score)&&(score<0||score>1.00001F))throw std::runtime_error("Invalid confidence; check output format/activation profile");
    if (!std::isfinite(score)||score<options_.confidence || cls<0 || std::size_t(cls)>=options_.labels.size()) return;
    if (!options_.classes.empty()&&!options_.classes.contains(cls)) return;
    if (!std::isfinite(x1)||!std::isfinite(y1)||!std::isfinite(x2)||!std::isfinite(y2)) return;
    auto box=YoloPreprocessor::map_box(y1,x1,y2,x2,t);
    if (box.width>0&&box.height>0) out.push_back({cls,options_.labels[cls],score,box});
}
std::vector<Detection> YoloPostprocessor::process(const std::vector<Tensor>& tensors,const Transform &t) const {
    if (tensors.empty()) throw std::runtime_error("No output tensors");
    std::vector<Detection> out;
    if (tensors.size()==1 && tensors[0].spec.nms) {
        const auto &tensor=tensors[0];
        if (options_.mode!="auto" && options_.mode!="nms") throw std::runtime_error("HEF already has NMS; raw decoding forbidden");
        if (!tensor.spec.float32 || tensor.spec.classes!=options_.labels.size()) throw std::runtime_error("NMS class/format mismatch");
        // Hailo NMS BY CLASS: float count, then count * [ymin,xmin,ymax,xmax,score],
        // followed immediately by the next class. NOT Python's padded ndarray.
        std::size_t offset=0;
        auto read=[&]() {
            if (offset+sizeof(float)>tensor.buffer.size) throw std::runtime_error("Truncated NMS output");
            float value; std::memcpy(&value,tensor.buffer.data.get()+offset,sizeof(value)); offset+=sizeof(value); return value;
        };
        for (unsigned cls=0;cls<tensor.spec.classes;++cls) {
            float count=read();
            if (!std::isfinite(count)||count<0||count>tensor.spec.max_boxes||count!=std::floor(count))
                throw std::runtime_error("Invalid NMS count");
            for (unsigned i=0;i<unsigned(count);++i) {
                float y1=read(),x1=read(),y2=read(),x2=read(),score=read();
                add(out,int(cls),score,y1,x1,y2,x2,t);
            }
        }
    } else {
        if (options_.mode!="raw-yolov5" || options_.raw_heads.empty())
            throw std::runtime_error("Raw output requires explicit raw-yolov5 profile with verified strides/anchors");
        if (tensors.size()!=options_.raw_heads.size()) throw std::runtime_error("Raw head count mismatch");
        std::set<int> matched;
        auto activate=[&](float x) {return options_.raw_logits?1.F/(1.F+std::exp(-std::clamp(x,-80.F,80.F))):x;};
        for (const auto &tensor:tensors) {
            const auto &s=tensor.spec;
            const RawHead *head=nullptr;
            for (const auto &candidate:options_.raw_heads)
                if (s.width*candidate.stride==t.model_width && s.height*candidate.stride==t.model_height) {
                    if (head) throw std::runtime_error("Ambiguous raw head strides");
                    head=&candidate;
                }
            if (!head || !matched.insert(head->stride).second || !s.float32 ||
                s.channels!=int(head->anchors.size()*(5+options_.labels.size())) ||
                tensor.buffer.size!=std::size_t(s.height)*s.width*s.channels*sizeof(float))
                throw std::runtime_error("Raw YOLOv5 shape/profile mismatch");
            const auto *data=reinterpret_cast<const float*>(tensor.buffer.data.get());
            for (int y=0;y<s.height;++y) for (int x=0;x<s.width;++x)
                for (std::size_t a=0;a<head->anchors.size();++a) {
                    const auto *p=data+(std::size_t(y)*s.width+x)*s.channels+a*(5+options_.labels.size());
                    float objectness=activate(p[4]); if (objectness<options_.confidence) continue;
                    float cx=(activate(p[0])*2-.5F+x)*head->stride/t.model_width;
                    float cy=(activate(p[1])*2-.5F+y)*head->stride/t.model_height;
                    float w=std::pow(activate(p[2])*2,2)*head->anchors[a].width/t.model_width;
                    float h=std::pow(activate(p[3])*2,2)*head->anchors[a].height/t.model_height;
                    for (std::size_t cls=0;cls<options_.labels.size();++cls)
                        add(out,int(cls),objectness*activate(p[5+cls]),cy-h/2,cx-w/2,cy+h/2,cx+w/2,t);
                    if(out.size()>10000)throw std::runtime_error("Raw candidate limit exceeded; adjust confidence/profile");
                }
        }
        std::sort(out.begin(),out.end(),[](const auto&a,const auto&b){return a.confidence>b.confidence;});
        std::vector<Detection> kept;
        for (const auto &d:out) {
            bool suppressed=false;
            for (const auto &k:kept) if (d.class_id==k.class_id) {
                float inter=(d.box&k.box).area(), uni=d.box.area()+k.box.area()-inter;
                if (uni>0&&inter/uni>options_.iou) {suppressed=true;break;}
            }
            if (!suppressed) kept.push_back(d);
            if (kept.size()==1000) break;
        }
        out=std::move(kept);
    }
    // Rank retained boxes in source-image coordinates, after confidence-based NMS.
    const auto distance_squared=[&](const Detection &d){
        const double dx=double(d.box.x)+double(d.box.width)/2-double(t.source_width)/2;
        const double dy=double(d.box.y)+double(d.box.height)/2-double(t.source_height)/2;
        return dx*dx+dy*dy;
    };
    std::stable_sort(out.begin(),out.end(),[&](const auto &a,const auto &b){
        const auto da=distance_squared(a),db=distance_squared(b);
        return da==db?a.confidence>b.confidence:da<db;
    });
    return out;
}
}
