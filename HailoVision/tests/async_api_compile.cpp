#include <hailo/hailort.hpp>
#include <chrono>
#include <iostream>

// Compile against the installed API. Deliberately never called: this test does
// not fabricate bindings, configure a device or claim an inference smoke test.
void verify_async_api_signatures(hailort::ConfiguredInferModel &model,
                                const hailort::ConfiguredInferModel::Bindings &bindings) {
    const auto ready = model.wait_for_async_ready(std::chrono::milliseconds(1000));
    if (ready != HAILO_SUCCESS) throw hailort::hailort_error(ready, "async not ready");
    auto job = model.run_async(bindings).expect("run_async unavailable");
    const auto completed = job.wait(std::chrono::milliseconds(1000));
    if (completed != HAILO_SUCCESS) throw hailort::hailort_error(completed, "async wait failed");
    model.shutdown();
}
int main() {
    hailo_version_t version{};
    if (hailo_get_library_version(&version) != HAILO_SUCCESS) return 1;
    std::cout << "Async API compile/link check only; no NPU inference executed.\n";
    return 0;
}
