#pragma once
#include <iosfwd>
#include <string>

namespace hailovision {
// Link/version + HEF metadata inspection. Does not configure or own an NPU.
int check_environment(std::ostream &out, const std::string &hef_path);
}
