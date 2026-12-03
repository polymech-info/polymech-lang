#pragma once

#include <string_view>

namespace pm::lang {

enum class FenceKind { Text, MediaOrView, Speech, Transcribe, ViewOnly, Unavailable };

struct FenceKeyword {
    std::string_view name;
    FenceKind kind;
};

const FenceKeyword* find_keyword(std::string_view name);
bool reserved_namespace(std::string_view name);
bool text_backend(std::string_view keyword);
bool file_backend(std::string_view keyword);

} // namespace pm::lang
