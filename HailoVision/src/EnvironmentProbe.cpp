#include "EnvironmentProbe.hpp"
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include <opencv2/highgui.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sys/utsname.h>
#if HV_WITH_HAILORT
#include <hailo/hailort.hpp>
#endif

namespace hailovision {
#if HV_WITH_HAILORT
namespace {
void stream_info(std::ostream &out, const hailo_vstream_info_t &info, const char *direction) {
    const auto order = hailort::HailoRTCommon::get_format_order_str(info.format.order);
    out << direction << ".name=" << info.name << '\n'
        << direction << ".format_type=" << hailort::HailoRTCommon::get_format_type_str(info.format.type) << '\n'
        << direction << ".format_order=" << order << '\n';
    // The shape and nms_shape share a union. Never interpret an NMS stream as HWC.
    if (order.find("NMS") != std::string::npos) {
        out << direction << ".nms_classes=" << info.nms_shape.number_of_classes << '\n'
            << direction << ".nms_max_per_class=" << info.nms_shape.max_bboxes_per_class << '\n'
            << direction << ".nms_max_total=" << info.nms_shape.max_bboxes_total << '\n';
    } else {
        out << direction << ".shape_hwc=" << info.shape.height << ',' << info.shape.width << ',' << info.shape.features << '\n';
    }
    out << direction << ".quant_scale=" << info.quant_info.qp_scale << '\n'
        << direction << ".quant_zero_point=" << info.quant_info.qp_zp << '\n'
        << direction << ".quant_min=" << info.quant_info.limvals_min << '\n'
        << direction << ".quant_max=" << info.quant_info.limvals_max << '\n';
}
}
#endif

int check_environment(std::ostream &out, const std::string &hef_path) {
    utsname system{};
    if (uname(&system) != 0) throw std::runtime_error("uname failed");
    out << "project.version=" HV_VERSION "\nmode=environment-check\n"
        << "os.kernel=" << system.release << "\nos.arch=" << system.machine << '\n'
        << "cpp.standard=" << __cplusplus << '\n'
        << "opencv.headers=" << CV_VERSION << "\nopencv.runtime=" << cv::getVersionString() << '\n';
    if (cv::getVersionString() != CV_VERSION) throw std::runtime_error("OpenCV headers/runtime version mismatch");
    // Exercise actual OpenCV symbols without requiring a camera, display or GUI session.
    cv::Mat bgr(2, 2, CV_8UC3, cv::Scalar(10, 20, 30)), rgb;
    cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    if (rgb.at<cv::Vec3b>(0, 0) != cv::Vec3b(30, 20, 10)) throw std::runtime_error("OpenCV RGB check failed");
    out << "opencv.color_conversion=PASS\nhailort.enabled=" << HV_WITH_HAILORT << '\n';
#if HV_WITH_HAILORT
    hailo_version_t version{};
    const auto status = hailo_get_library_version(&version);
    if (status != HAILO_SUCCESS) throw std::runtime_error("hailo_get_library_version failed: " + std::to_string(status));
    const std::string runtime = std::to_string(version.major) + "." + std::to_string(version.minor) + "." + std::to_string(version.revision);
    out << "hailort.cmake_package=" HV_HAILORT_PACKAGE_VERSION "\nhailort.runtime=" << runtime << '\n';
    if (runtime != HV_HAILORT_PACKAGE_VERSION) throw std::runtime_error("HailoRT CMake package / loaded library mismatch");
    if (!hef_path.empty()) {
        auto hef = hailort::Hef::create(hef_path).expect("Unable to parse HEF");
        out << "hef.path=" << hef_path << '\n';
        const auto inputs = hef.get_input_vstream_infos().expect("Cannot query HEF input streams");
        const auto outputs = hef.get_output_vstream_infos().expect("Cannot query HEF output streams");
        if (inputs.empty() || outputs.empty()) throw std::runtime_error("HEF has no input/output streams");
        out << "hef.inputs=" << inputs.size() << "\nhef.outputs=" << outputs.size() << '\n';
        for (const auto &info : inputs) stream_info(out, info, "input");
        for (const auto &info : outputs) stream_info(out, info, "output");
        out << "hef.metadata_parse=PASS\n";
    }
#else
    if (!hef_path.empty()) throw std::runtime_error("HEF inspection needs HAILOVISION_WITH_HAILORT=ON");
    out << "hailort.hardware_test=NOT_RUN (backend disabled)\n";
#endif
    out << "inference.executed=false\nuart.transmitted=false\ncamera.opened=false\nlinked_runtime_check=PASS\n";
    return 0;
}
}
