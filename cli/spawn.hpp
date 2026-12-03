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

/// Starts a process and returns immediately. Empty string on success.
std::string spawn_detached(const std::string& executable, const std::vector<std::string>& args,
                           const std::string& log_path);

} // namespace pm::lang::cli
