#include "HailoInferenceEngine.hpp"
#include "YoloPreprocessor.hpp"
#include "YoloPostprocessor.hpp"
#include <opencv2/imgcodecs.hpp>
#include <yaml-cpp/yaml.h>
#include <iostream>
#include <cmath>
int main(int argc,char **argv){
    try{
        if(argc!=4)throw std::invalid_argument("Usage: model_smoke HEF FIXTURE_DIRECTORY REFERENCE_JSON");
        hv::HailoInferenceEngine engine(argv[1],1);hv::PostprocessOptions options;hv::YoloPostprocessor post(options);
        auto reference=YAML::LoadFile(argv[3]);double sum_iou=0;unsigned matched=0;
        for(unsigned i=0;i<reference.size();++i){
            auto image=cv::imread(std::string(argv[2])+"/heldout-"+std::to_string(i)+".png");
            auto prepared=hv::YoloPreprocessor::prepare(image,engine.input());
            engine.submit({image,i,hv::Clock::now()},prepared);
            auto result=engine.receive(std::chrono::seconds(5));
            if(!result||result->status)throw std::runtime_error("Async inference failed");
            auto detections=post.process(result->outputs,result->transform);
            auto expected=reference[i];
            if(detections.size()!=expected.size())throw std::runtime_error("Detection count mismatch for image "+std::to_string(i));
            for(const auto &target:expected){
                cv::Rect2f box{target[0].as<float>(),target[1].as<float>(),target[2].as<float>()-target[0].as<float>(),target[3].as<float>()-target[1].as<float>()};
                float best=0,score_error=1;
                for(const auto &d:detections){
                    float intersection=(box&d.box).area(),iou=intersection/(box.area()+d.box.area()-intersection);
                    if(iou>best){best=iou;score_error=std::abs(d.confidence-target[4].as<float>());}
                }
                if(best<.98F||score_error>.015F)throw std::runtime_error("Reference box/score mismatch");
                sum_iou+=best;++matched;
            }
            std::cout<<"image="<<i<<" count="<<detections.size()<<" PASS\n";
        }
        engine.drain();std::cout<<"samples="<<reference.size()<<" matched_boxes="<<matched<<" mean_iou="<<(matched?sum_iou/matched:0)<<" PASS\n";
        return 0;
    }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
