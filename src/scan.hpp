#pragma once

#include "pm/lang/lang.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace pm::lang {

struct Token {
    enum class Kind { Text, Ref };
    Kind kind = Kind::Text;
    std::string text;
    Reference ref;
};

std::vector<Token> tokenize(std::string_view text, std::size_t base_offset);
bool sole_reference(std::string_view body, const Reference& ref);

} // namespace pm::lang
