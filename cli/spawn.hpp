#pragma once

#include <string>
#include <vector>

namespace pm::lang::cli {

struct Spawned {
    int status = -1;
    std::string out;
    std::string err;
    std::string error;
};

Spawned capture(const std::string& executable, const std::vector<std::string>& args, const std::string& input,
                int timeout_ms);

} // namespace pm::lang::cli
