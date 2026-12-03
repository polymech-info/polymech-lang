#include "catalog.hpp"

namespace pm::lang {
namespace {

constexpr FenceKeyword k_keywords[] = {
    {"ai", FenceKind::Text},
    {"excel", FenceKind::MediaOrView},
    {"table", FenceKind::MediaOrView},
    {"chart", FenceKind::MediaOrView},
    {"image", FenceKind::MediaOrView},
    {"video", FenceKind::MediaOrView},
    {"audio", FenceKind::MediaOrView},
    {"speech", FenceKind::Speech},
    {"transcribe", FenceKind::Transcribe},
    {"pdf", FenceKind::ViewOnly},
    {"office", FenceKind::ViewOnly},
    {"view", FenceKind::ViewOnly},
    {"download", FenceKind::ViewOnly},
    {"workflow", FenceKind::Unavailable},
};

} // namespace

const FenceKeyword* find_keyword(std::string_view name) {
    for (const auto& keyword : k_keywords) {
        if (keyword.name == name) return &keyword;
    }
    return nullptr;
}

bool reserved_namespace(std::string_view name) {
    return name == "document" || name == "input" || name == "blocks" || name == "meta";
}

bool text_backend(std::string_view keyword) {
    return keyword == "ai" || keyword == "excel" || keyword == "table" || keyword == "chart";
}

bool file_backend(std::string_view keyword) {
    return keyword == "image" || keyword == "speech" || keyword == "video";
}

} // namespace pm::lang
