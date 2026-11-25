#include "pm/lang/lang.hpp"

#include "catalog.hpp"
#include "scan.hpp"

#include "string/string_utils.hpp"

#include <yaml-cpp/yaml.h>

#include <cctype>
#include <exception>
#include <string>
#include <unordered_set>
#include <utility>

namespace pm::lang {
namespace {

struct Line {
    std::size_t begin = 0;
    std::string_view text;
};

std::string trim_copy(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) ++begin;
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
    return std::string(text.substr(begin, end - begin));
}

void add_diag(Document& doc, std::string severity, std::string code, std::string message, std::size_t offset) {
    Diagnostic diagnostic;
    diagnostic.severity = std::move(severity);
    diagnostic.code = std::move(code);
    diagnostic.message = std::move(message);
    diagnostic.offset = offset;
    doc.diagnostics.push_back(std::move(diagnostic));
}

bool has_error(const Document& doc) {
    for (const auto& diagnostic : doc.diagnostics) {
        if (diagnostic.severity == "error") return true;
    }
    return false;
}

Error finish(const Document& doc) {
    for (const auto& diagnostic : doc.diagnostics) {
        if (diagnostic.severity == "error") return Error::failure(diagnostic.code, diagnostic.message);
    }
    return Error::success();
}

std::size_t line_end(std::string_view source, const Line& line) {
    std::size_t end = line.begin + line.text.size();
    if (end < source.size() && source[end] == '\r') ++end;
    if (end < source.size() && source[end] == '\n') ++end;
    return end;
}

std::vector<Line> split_lines(std::string_view source) {
    std::vector<Line> lines;
    std::size_t i = 0;
    while (i < source.size()) {
        const std::size_t begin = i;
        while (i < source.size() && source[i] != '\n') ++i;
        std::size_t content_end = i;
        if (content_end > begin && source[content_end - 1] == '\r') --content_end;
        lines.push_back(Line{begin, source.substr(begin, content_end - begin)});
        if (i < source.size() && source[i] == '\n') ++i;
    }
    return lines;
}

bool valid_name(std::string_view name) {
    if (name.empty() || !((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= 'a' && name[0] <= 'z') || name[0] == '_'))
        return false;
    for (unsigned char c : name) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

bool integer_scalar(std::string_view text) {
    if (text.empty()) return false;
    std::size_t i = (text[0] == '+' || text[0] == '-') ? 1 : 0;
    if (i >= text.size()) return false;
    for (; i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
    }
    return true;
}

bool float_scalar(std::string_view text) {
    if (text.empty()) return false;
    std::size_t i = (text[0] == '+' || text[0] == '-') ? 1 : 0;
    bool dot = false;
    bool digit = false;
    for (; i < text.size(); ++i) {
        if (text[i] >= '0' && text[i] <= '9') {
            digit = true;
            continue;
        }
        if (text[i] == '.' && !dot) {
            dot = true;
            continue;
        }
        if ((text[i] == 'e' || text[i] == 'E') && digit) {
            ++i;
            if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
            if (i >= text.size()) return false;
            for (; i < text.size(); ++i) {
                if (text[i] < '0' || text[i] > '9') return false;
            }
            return true;
        }
        return false;
    }
    return digit && dot;
}

nlohmann::json yaml_to_json(const YAML::Node& node, int depth, int max_depth, std::string& error) {
    if (!error.empty()) return {};
    if (depth > max_depth) {
        error = "yaml depth exceeded";
        return {};
    }
    if (!node || node.IsNull()) return nullptr;
    const std::string tag = node.Tag();
    if (!tag.empty() && tag != "?" && tag != "!" && tag.rfind("!!", 0) != 0) {
        error = "custom yaml tag";
        return {};
    }
    if (node.IsScalar()) {
        const std::string scalar = node.Scalar();
        if (scalar == "~" || scalar == "null" || scalar == "Null" || scalar == "NULL") return nullptr;
        if (scalar == "true" || scalar == "True" || scalar == "TRUE") return true;
        if (scalar == "false" || scalar == "False" || scalar == "FALSE") return false;
        try {
            if (integer_scalar(scalar)) return std::stoll(scalar);
            if (float_scalar(scalar)) return std::stod(scalar);
        } catch (const std::exception&) {
            return scalar;
        }
        return scalar;
    }
    if (node.IsSequence()) {
        nlohmann::json array = nlohmann::json::array();
        for (const auto& item : node) array.push_back(yaml_to_json(item, depth + 1, max_depth, error));
        return array;
    }
    if (node.IsMap()) {
        nlohmann::json object = nlohmann::json::object();
        for (auto it = node.begin(); it != node.end(); ++it) {
            if (!it->first.IsScalar()) {
                error = "yaml key must be a scalar";
                return {};
            }
            object[it->first.as<std::string>()] = yaml_to_json(it->second, depth + 1, max_depth, error);
        }
        return object;
    }
    error = "unsupported yaml node";
    return {};
}

bool blank_or_comment(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    return i == text.size() || text[i] == '#';
}

std::string unquote_scan(std::string_view text, std::string& error) {
    bool single = false;
    bool dbl = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (dbl && c == '\\' && i + 1 < text.size()) {
            ++i;
            continue;
        }
        if (!single && c == '"') {
            dbl = !dbl;
            continue;
        }
        if (!dbl && c == '\'') {
            single = !single;
            continue;
        }
        if (!single && !dbl && (c == '&' || c == '*' || c == '!')) {
            error = "yaml aliases and custom tags are not supported";
            return {};
        }
        if (!single && !dbl && c == '\t') {
            error = "tabs are not allowed in yaml indentation";
            return {};
        }
    }
    if (single || dbl) error = "unterminated yaml quote";
    return {};
}

bool duplicate_keys(std::string_view front, std::string& error) {
    struct Frame {
        int indent = -1;
        std::unordered_set<std::string> keys;
    };
    std::vector<Frame> frames(1);
    std::size_t i = 0;
    while (i <= front.size()) {
        const std::size_t begin = i;
        while (i < front.size() && front[i] != '\n') ++i;
        std::size_t end = i;
        if (end > begin && front[end - 1] == '\r') --end;
        const std::string_view line = front.substr(begin, end - begin);
        if (i < front.size() && front[i] == '\n') ++i;
        if (blank_or_comment(line)) {
            if (i >= front.size()) break;
            continue;
        }
        int indent = 0;
        while (indent < static_cast<int>(line.size()) && line[static_cast<std::size_t>(indent)] == ' ') ++indent;
        if (indent < static_cast<int>(line.size()) && line[static_cast<std::size_t>(indent)] == '\t') {
            error = "tabs are not allowed in yaml indentation";
            return false;
        }
        std::size_t cursor = static_cast<std::size_t>(indent);
        const bool sequence = cursor < line.size() && line[cursor] == '-';
        if (sequence) {
            ++cursor;
            while (cursor < line.size() && line[cursor] == ' ') ++cursor;
        }
        while (frames.size() > 1 && frames.back().indent >= indent) frames.pop_back();
        const auto colon = line.find(':', cursor);
        if (colon == std::string_view::npos) {
            if (i >= front.size()) break;
            continue;
        }
        const std::string key = trim_copy(line.substr(cursor, colon - cursor));
        if (key.empty() || key[0] == '#' || key[0] == '"' || key[0] == '\'') {
            if (i >= front.size()) break;
            continue;
        }
        if (sequence) frames.push_back(Frame{indent, {}});
        if (!frames.back().keys.insert(key).second) {
            error = "duplicate yaml key: " + key;
            return false;
        }
        const std::string rest = trim_copy(line.substr(colon + 1));
        const bool nested = rest.empty() || rest[0] == '#';
        if (nested) frames.push_back(Frame{indent, {}});
        if (i >= front.size()) break;
    }
    return true;
}

bool parse_header(std::string_view info, std::string& keyword, std::string& name, std::string& error) {
    const std::string trimmed = trim_copy(info);
    if (trimmed.empty()) return false;
    std::size_t split = 0;
    while (split < trimmed.size() && !std::isspace(static_cast<unsigned char>(trimmed[split]))) ++split;
    keyword = trimmed.substr(0, split);
    if (!find_keyword(keyword)) return false;
    std::size_t name_begin = split;
    while (name_begin < trimmed.size() && std::isspace(static_cast<unsigned char>(trimmed[name_begin]))) ++name_begin;
    if (name_begin == trimmed.size()) return true;
    std::size_t name_end = name_begin;
    while (name_end < trimmed.size() && !std::isspace(static_cast<unsigned char>(trimmed[name_end]))) ++name_end;
    name = trimmed.substr(name_begin, name_end - name_begin);
    if (!valid_name(name) || name_end != trimmed.size()) {
        error = "malformed fence header";
        name.clear();
    }
    return true;
}

bool blockquote_line(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size() && text[i] == ' ') ++i;
    return i < text.size() && text[i] == '>';
}

struct FenceOpen {
    char marker = 0;
    int count = 0;
    bool active = false;
    std::size_t offset = 0;
    std::string keyword;
    std::string name;
    bool bad_header = false;
};

bool opening_fence(std::string_view text, FenceOpen& open) {
    int indent = 0;
    while (indent < static_cast<int>(text.size()) && text[static_cast<std::size_t>(indent)] == ' ') ++indent;
    if (indent > 3 || indent >= static_cast<int>(text.size())) return false;
    const char marker = text[static_cast<std::size_t>(indent)];
    if (marker != '`' && marker != '~') return false;
    int count = 0;
    while (indent + count < static_cast<int>(text.size()) && text[static_cast<std::size_t>(indent + count)] == marker) ++count;
    if (count < 3) return false;
    const std::string_view info = text.substr(static_cast<std::size_t>(indent + count));
    if (marker == '`' && info.find('`') != std::string_view::npos) return false;
    open.marker = marker;
    open.count = count;
    return true;
}

bool closing_fence(std::string_view text, const FenceOpen& open) {
    int indent = 0;
    while (indent < static_cast<int>(text.size()) && text[static_cast<std::size_t>(indent)] == ' ') ++indent;
    if (indent > 3) return false;
    int count = 0;
    while (indent + count < static_cast<int>(text.size()) && text[static_cast<std::size_t>(indent + count)] == open.marker)
        ++count;
    if (count < open.count) return false;
    for (std::size_t i = static_cast<std::size_t>(indent + count); i < text.size(); ++i) {
        if (text[i] != ' ' && text[i] != '\t') return false;
    }
    return true;
}

void add_unique(std::vector<std::string>& deps, const std::string& name) {
    if (name.empty()) return;
    for (const auto& existing : deps) {
        if (existing == name) return;
    }
    deps.push_back(name);
}

void collect_refs(const std::vector<Token>& tokens, std::size_t max_refs, std::vector<Reference>& refs, bool& overflow) {
    for (const auto& token : tokens) {
        if (token.kind != Token::Kind::Ref) continue;
        if (refs.size() >= max_refs) {
            overflow = true;
            return;
        }
        refs.push_back(token.ref);
    }
}

void collect_option_refs(const nlohmann::json& value, std::size_t base, std::size_t max_refs, std::vector<Reference>& refs,
                         bool& overflow) {
    if (overflow) return;
    if (value.is_string()) {
        collect_refs(tokenize(value.get<std::string>(), base), max_refs, refs, overflow);
        return;
    }
    if (value.is_array()) {
        for (const auto& item : value) collect_option_refs(item, base, max_refs, refs, overflow);
        return;
    }
    if (value.is_object()) {
        for (const auto& item : value.items()) collect_option_refs(item.value(), base, max_refs, refs, overflow);
    }
}

std::string dependency_of(const Reference& ref, const std::unordered_set<std::string>& blocks) {
    if (ref.root == "document" || ref.root == "input" || ref.root == "meta") return {};
    if (ref.root == "blocks") {
        if (ref.path.empty() || !blocks.count(ref.path.front())) return {};
        return ref.path.front();
    }
    if (blocks.count(ref.root)) return ref.root;
    return {};
}

void assign_mode(Document& doc, Block& block, bool sole) {
    const FenceKeyword* keyword = find_keyword(block.keyword);
    std::string requested;
    if (block.options.contains("mode") && block.options["mode"].is_string()) requested = block.options["mode"].get<std::string>();
    if (!keyword || keyword->kind == FenceKind::Unavailable) {
        add_diag(doc, "error", "unavailable", "fence `" + block.keyword + "` is not available", block.offset);
        block.mode = "generate";
        return;
    }
    if (!requested.empty() && requested != "view" && requested != "generate") {
        add_diag(doc, "error", "invalid_mode", "mode must be view or generate", block.offset);
    }
    if (requested == "generate" && keyword->kind == FenceKind::ViewOnly) {
        add_diag(doc, "error", "no_generation", "fence `" + block.keyword + "` cannot generate", block.offset);
        block.mode = "view";
        block.view_only = true;
        return;
    }
    if (requested == "view" || keyword->kind == FenceKind::ViewOnly ||
        (requested.empty() && keyword->kind == FenceKind::MediaOrView && sole)) {
        block.mode = "view";
        block.view_only = true;
        if (!sole) add_diag(doc, "error", "view_requires_reference", "a view needs a single compatible reference", block.offset);
        return;
    }
    block.mode = "generate";
    block.view_only = false;
}

} // namespace

Error parse(std::string_view source, Document& out, const Limits& limits) {
    out = Document{};
    if (source.size() > limits.max_source) {
        add_diag(out, "error", "source_limit", "source exceeds the size limit", 0);
        return finish(out);
    }

    const std::vector<Line> lines = split_lines(source);
    std::size_t body_line = 0;
    std::string_view first = lines.empty() ? std::string_view{} : lines[0].text;
    if (first.size() >= 3 && static_cast<unsigned char>(first[0]) == 0xEF && static_cast<unsigned char>(first[1]) == 0xBB &&
        static_cast<unsigned char>(first[2]) == 0xBF) {
        first.remove_prefix(3);
    }
    if (!lines.empty() && first == "---") {
        std::size_t close = 1;
        while (close < lines.size() && lines[close].text != "---") ++close;
        if (close >= lines.size()) {
            add_diag(out, "error", "invalid_yaml", "front matter is missing its closing delimiter", lines[0].begin);
            return finish(out);
        }
        const std::size_t front_begin = lines[1].begin;
        const std::size_t front_end = lines[close].begin;
        if (front_end < front_begin || front_end - front_begin > limits.max_front_matter) {
            add_diag(out, "error", "front_matter_limit", "front matter exceeds the size limit", front_begin);
            return finish(out);
        }
        const std::string_view front = source.substr(front_begin, front_end - front_begin);
        std::string scan_error;
        unquote_scan(front, scan_error);
        if (scan_error.empty()) duplicate_keys(front, scan_error);
        if (!scan_error.empty()) {
            add_diag(out, "error", "invalid_yaml", scan_error, front_begin);
            return finish(out);
        }
        nlohmann::json root = nlohmann::json::object();
        if (!trim_copy(front).empty()) {
            try {
                std::string convert_error;
                root = yaml_to_json(YAML::Load(std::string(front)), 0, limits.max_yaml_depth, convert_error);
                if (!convert_error.empty() || !root.is_object()) {
                    add_diag(out, "error", "invalid_yaml",
                             convert_error.empty() ? "front matter must be a mapping" : convert_error, front_begin);
                    return finish(out);
                }
            } catch (const YAML::Exception& ex) {
                add_diag(out, "error", "invalid_yaml",
                         "invalid yaml: " + media::strutil::clip_text(ex.what(), 180), front_begin);
                return finish(out);
            }
        }
        for (const auto& item : root.items()) {
            if (reserved_namespace(item.key())) {
                add_diag(out, "error", "reserved_namespace", "front matter key `" + item.key() + "` is reserved", front_begin);
                continue;
            }
            if (item.key() == "ai") {
                if (!item.value().is_object()) {
                    add_diag(out, "error", "invalid_yaml", "ai must be a mapping", front_begin);
                    continue;
                }
                out.ai = item.value();
                continue;
            }
            out.inputs[item.key()] = item.value();
            out.document[item.key()] = item.value();
        }
        body_line = close + 1;
    }

    if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF &&
        static_cast<unsigned char>(source[1]) == 0xBB && static_cast<unsigned char>(source[2]) == 0xBF) {
        out.body_offset = 3;
    }
    if (body_line > 0) out.body_offset = line_end(source, lines[body_line - 1]);

    FenceOpen open;
    bool in_fence = false;
    std::string body;
    auto finish_fence = [&](std::size_t end_offset) {
        if (open.bad_header) {
            add_diag(out, "error", "invalid_header", "malformed " + open.keyword + " fence header", open.offset);
        } else if (open.active) {
            if (out.blocks.size() >= limits.max_blocks) {
                add_diag(out, "error", "block_limit", "too many blocks", open.offset);
            } else if (body.size() > limits.max_prompt) {
                add_diag(out, "error", "prompt_limit", "prompt exceeds the size limit", open.offset);
            } else {
                Block block;
                block.keyword = open.keyword;
                block.name = open.name;
                block.id = open.name.empty() ? "anon:" + std::to_string(open.offset) : open.name;
                block.body = body;
                block.offset = open.offset;
                block.end = end_offset;
                block.options = nlohmann::json::object();
                out.blocks.push_back(std::move(block));
            }
        }
        in_fence = false;
        open = FenceOpen{};
        body.clear();
    };

    for (std::size_t index = body_line; index < lines.size(); ++index) {
        const Line& line = lines[index];
        if (in_fence) {
            if (closing_fence(line.text, open)) {
                finish_fence(line_end(source, line));
                continue;
            }
            if (!body.empty()) body.push_back('\n');
            body.append(line.text);
            continue;
        }
        FenceOpen candidate;
        const bool fence = opening_fence(line.text, candidate);
        if (fence) {
            std::string keyword;
            std::string name;
            std::string header_error;
            int indent = 0;
            while (indent < static_cast<int>(line.text.size()) && line.text[static_cast<std::size_t>(indent)] == ' ') ++indent;
            const bool registered = parse_header(line.text.substr(static_cast<std::size_t>(indent + candidate.count)), keyword, name,
                                                 header_error);
            if (indent > 0 || blockquote_line(line.text)) {
                if (registered)
                    add_diag(out, "warning", "nested_fence", "nested " + keyword + " fence is ordinary code", line.begin);
            } else if (registered) {
                candidate.active = true;
                candidate.keyword = keyword;
                candidate.name = name;
                candidate.bad_header = !header_error.empty();
                candidate.offset = line.begin;
                open = candidate;
                in_fence = true;
                body.clear();
                continue;
            } else {
                open = candidate;
                in_fence = true;
                body.clear();
                continue;
            }
        }
    }
    if (in_fence) {
        if (open.active || open.bad_header)
            add_diag(out, "error", "unclosed_fence", "fence is missing its closing marker", open.offset);
        finish_fence(source.size());
    }

    if (out.ai.contains("blocks")) {
        if (!out.ai["blocks"].is_object()) {
            add_diag(out, "error", "invalid_yaml", "ai.blocks must be a mapping", 0);
        } else {
            for (const auto& item : out.ai["blocks"].items()) {
                Block* block = nullptr;
                for (auto& candidate : out.blocks) {
                    if (candidate.name == item.key()) block = &candidate;
                }
                if (!block) {
                    add_diag(out, "error", "unknown_block", "ai.blocks." + item.key() + " does not match a named block", 0);
                    continue;
                }
                if (!item.value().is_object()) {
                    add_diag(out, "error", "invalid_yaml", "ai.blocks." + item.key() + " must be a mapping", block->offset);
                    continue;
                }
                block->options = item.value();
            }
        }
    }

    std::unordered_set<std::string> names;
    std::unordered_set<std::string> input_keys;
    for (const auto& item : out.inputs.items()) input_keys.insert(item.key());
    for (auto& block : out.blocks) {
        bool overflow = false;
        const std::vector<Token> body_tokens = tokenize(block.body, block.offset);
        std::vector<Reference> body_refs;
        collect_refs(body_tokens, limits.max_refs, body_refs, overflow);
        const bool sole = body_refs.size() == 1 && sole_reference(block.body, body_refs.front());
        block.references = body_refs;
        collect_option_refs(block.options, block.offset, limits.max_refs, block.references, overflow);
        if (overflow) add_diag(out, "error", "ref_limit", "too many references in block", block.offset);
        assign_mode(out, block, sole);
        if (block.name.empty()) continue;
        if (reserved_namespace(block.name)) {
            add_diag(out, "error", "reserved_namespace", "block name `" + block.name + "` is reserved", block.offset);
            continue;
        }
        if (!names.insert(block.name).second)
            add_diag(out, "error", "duplicate_name", "duplicate block name `" + block.name + "`", block.offset);
        if (input_keys.count(block.name))
            add_diag(out, "error", "namespace_collision", "block `" + block.name + "` collides with an input", block.offset);
    }
    for (auto& block : out.blocks) {
        for (const auto& ref : block.references) add_unique(block.dependencies, dependency_of(ref, names));
    }
    return finish(out);
}

} // namespace pm::lang
