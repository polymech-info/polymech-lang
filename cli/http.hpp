#pragma once

#include "pm/lang/lang.hpp"

#include <string>

namespace pm::lang::cli {

struct Completion {
    bool ok = false;
    std::string text;
    std::string code;
    std::string message;
};

/// Posts `prepared.request` to a loopback `tanit-cli llm agent --serve`.
/// Starts that process when `GET /ready` is down.
Completion complete_text(const pm::lang::Prepared& prepared, int timeout_ms);

} // namespace pm::lang::cli
