#include "pm/lang/lang.hpp"

#include "catalog.hpp"
#include "scan.hpp"

#include <algorithm>
#include <deque>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

namespace pm::lang {
namespace {

const Block* find_block(const Document& doc, std::string_view id_or_name) {
    for (const auto& block : doc.blocks) {
        if (block.name == id_or_name || block.id == id_or_name) return &block;
    }
    return nullptr;
}

bool has_error(const std::vector<Diagnostic>& diagnostics) {
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.severity == "error") return true;
    }
    return false;
}

Error first_error(const std::vector<Diagnostic>& diagnostics) {
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.severity == "error") return Error::failure(diagnostic.code, diagnostic.message);
    }
    return Error::success();
}

void add_diag(std::vector<Diagnostic>& diagnostics, std::string code, std::string message) {
    Diagnostic diagnostic;
    diagnostic.severity = "error";
    diagnostic.code = std::move(code);
    diagnostic.message = std::move(message);
    diagnostics.push_back(std::move(diagnostic));
}

bool artifact(const nlohmann::json& value) {
    if (!value.is_object()) return false;
    if (value.value("kind", std::string{}) == "artifact") return true;
    return value.contains("uri") && value.contains("mime") && value["mime"].is_string();
}

std::string mime_of(const nlohmann::json& value) {
    if (!value.is_object() || !value.contains("mime") || !value["mime"].is_string()) return {};
    return value["mime"].get<std::string>();
}

bool mime_starts(const nlohmann::json& value, std::string_view prefix) {
    const std::string mime = mime_of(value);
    return mime.size() >= prefix.size() && mime.compare(0, prefix.size(), prefix) == 0;
}

bool compatible_view(std::string_view keyword, const nlohmann::json& value) {
    if (value.is_null()) return false;
    if (keyword == "image") return mime_starts(value, "image/");
    if (keyword == "video") return mime_starts(value, "video/");
    if (keyword == "audio") return mime_starts(value, "audio/");
    if (keyword == "pdf") return mime_of(value) == "application/pdf";
    if (keyword == "download" || keyword == "office") return artifact(value);
    if (keyword == "view") return true;
    if (keyword == "excel" || keyword == "table") {
        if (value.is_array()) return true;
        if (!value.is_object() || artifact(value)) {
            const std::string mime = mime_of(value);
            return mime.find("sheet") != std::string::npos || mime.find("excel") != std::string::npos ||
                   mime.find("csv") != std::string::npos;
        }
        return true;
    }
    if (keyword == "chart") return value.is_array() || value.is_object();
    if (keyword == "ai") return value.is_string() || value.is_number() || value.is_boolean();
    return false;
}

std::string text_form(const nlohmann::json& value) {
    if (value.is_string()) return value.get<std::string>();
    if (value.is_number() || value.is_boolean() || value.is_null()) return value.dump();
    if (artifact(value)) {
        const std::string mime = mime_of(value);
        const std::string uri = value.value("uri", std::string{});
        return "[" + (mime.empty() ? std::string("artifact") : mime) + (uri.empty() ? "" : " " + uri) + "]";
    }
    return value.dump();
}

bool index_of(const std::string& text, std::size_t& index) {
    if (text.empty()) return false;
    index = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        index = index * 10 + static_cast<std::size_t>(c - '0');
    }
    return true;
}

bool walk_path(const nlohmann::json& root, const std::vector<std::string>& path, nlohmann::json& out) {
    nlohmann::json cursor = root;
    for (const auto& part : path) {
        if (cursor.is_array()) {
            std::size_t index = 0;
            if (!index_of(part, index) || index >= cursor.size()) return false;
            cursor = cursor[index];
            continue;
        }
        if (!cursor.is_object() || !cursor.contains(part)) return false;
        cursor = cursor[part];
    }
    out = std::move(cursor);
    return true;
}

nlohmann::json merged_inputs(const Document& doc, const Bindings& bindings, std::vector<Diagnostic>& diagnostics) {
    nlohmann::json merged = doc.inputs;
    if (!bindings.caller.is_object()) {
        add_diag(diagnostics, "invalid_inputs", "caller inputs must be a JSON object");
        return merged;
    }
    std::unordered_set<std::string> blocks;
    for (const auto& block : doc.blocks) {
        if (!block.name.empty()) blocks.insert(block.name);
    }
    for (const auto& item : bindings.caller.items()) {
        if (reserved_namespace(item.key())) {
            add_diag(diagnostics, "reserved_namespace", "caller cannot set `" + item.key() + "`");
            continue;
        }
        if (blocks.count(item.key())) {
            add_diag(diagnostics, "namespace_collision", "caller cannot overwrite block `" + item.key() + "`");
            continue;
        }
        merged[item.key()] = item.value();
    }
    return merged;
}

bool lookup_reference(const Document& doc, const nlohmann::json& inputs, const nlohmann::json& selected, const Reference& ref,
                      nlohmann::json& value, std::string& code) {
    if (ref.root == "meta") {
        code = "unresolved";
        return false;
    }
    if (ref.root == "document") return walk_path(doc.document, ref.path, value) ? true : (code = "unresolved", false);
    if (ref.root == "input") return walk_path(inputs, ref.path, value) ? true : (code = "unresolved", false);
    if (ref.root == "blocks") {
        if (ref.path.empty() || !selected.contains(ref.path.front())) {
            code = "unresolved";
            return false;
        }
        nlohmann::json block_value = selected[ref.path.front()];
        std::vector<std::string> rest(ref.path.begin() + 1, ref.path.end());
        if (!walk_path(block_value, rest, value)) {
            code = "path_mismatch";
            return false;
        }
        return true;
    }
    if (selected.contains(ref.root)) {
        if (!walk_path(selected[ref.root], ref.path, value)) {
            code = "path_mismatch";
            return false;
        }
        return true;
    }
    if (find_block(doc, ref.root)) {
        code = "unresolved";
        return false;
    }
    if (!inputs.contains(ref.root)) {
        code = "unresolved";
        return false;
    }
    if (!walk_path(inputs[ref.root], ref.path, value)) {
        code = "path_mismatch";
        return false;
    }
    return true;
}

std::string trim_view(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\n' || text[begin] == '\r'))
        ++begin;
    std::size_t end = text.size();
    while (end > begin &&
           (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' || text[end - 1] == '\r'))
        --end;
    return std::string(text.substr(begin, end - begin));
}

} // namespace

Error resolve_block(const Document& doc, std::string_view block_id, const Bindings& bindings, Resolved& out,
                    const Limits& limits) {
    out = Resolved{};
    const Block* block = find_block(doc, block_id);
    if (!block) return Error::failure("unknown_block", "unknown block");
    out.block = block->id;
    out.mode = block->mode;
    out.view_only = block->view_only;
    out.dependencies = block->dependencies;

    if (!bindings.selected.is_object()) return Error::failure("invalid_inputs", "selected values must be a JSON object");
    nlohmann::json inputs = merged_inputs(doc, bindings, out.diagnostics);
    if (has_error(out.diagnostics)) return first_error(out.diagnostics);

    const std::vector<Token> tokens = tokenize(block->body, block->offset);
    std::string prompt;
    bool saw_ref = false;
    nlohmann::json sole_value;
    for (const auto& token : tokens) {
        if (token.kind == Token::Kind::Text) {
            prompt += token.text;
            continue;
        }
        saw_ref = true;
        nlohmann::json value;
        std::string code;
        if (!lookup_reference(doc, inputs, bindings.selected, token.ref, value, code)) {
            add_diag(out.diagnostics, code, "unresolved reference " + token.ref.raw);
            prompt += token.ref.raw;
            continue;
        }
        if (block->view_only && !compatible_view(block->keyword, value)) {
            add_diag(out.diagnostics, "incompatible", token.ref.raw + " is not compatible with " + block->keyword);
            prompt += token.ref.raw;
            continue;
        }
        out.bindings[token.ref.raw] = value;
        sole_value = value;
        prompt += text_form(value);
    }
    if (block->view_only && !saw_ref)
        add_diag(out.diagnostics, "view_requires_reference", "a view needs a single compatible reference");
    if (!block->view_only && trim_view(prompt).empty())
        add_diag(out.diagnostics, "empty_prompt", "the block prompt is empty");
    if (prompt.size() > limits.max_prompt) add_diag(out.diagnostics, "prompt_limit", "resolved prompt exceeds the size limit");
    out.prompt = std::move(prompt);
    if (block->view_only && out.diagnostics.empty() && saw_ref) out.bindings["value"] = std::move(sole_value);
    return first_error(out.diagnostics);
}

Error run_order(const Document& doc, Order& out) {
    out = Order{};
    const std::size_t count = doc.blocks.size();
    std::vector<int> indegree(count, 0);
    std::vector<std::vector<std::size_t>> children(count);
    std::unordered_map<std::string, std::size_t> by_name;
    for (std::size_t i = 0; i < count; ++i) {
        if (!doc.blocks[i].name.empty()) by_name.emplace(doc.blocks[i].name, i);
    }
    for (std::size_t i = 0; i < count; ++i) {
        for (const auto& dep : doc.blocks[i].dependencies) {
            const auto found = by_name.find(dep);
            if (found == by_name.end()) continue;
            children[found->second].push_back(i);
            ++indegree[i];
        }
    }
    std::deque<std::size_t> queue;
    for (std::size_t i = 0; i < count; ++i) {
        if (indegree[i] == 0) queue.push_back(i);
    }
    std::vector<std::size_t> sorted;
    while (!queue.empty()) {
        const std::size_t index = queue.front();
        queue.pop_front();
        sorted.push_back(index);
        for (std::size_t child : children[index]) {
            if (--indegree[child] == 0) queue.push_back(child);
        }
    }
    if (sorted.size() != count) {
        std::unordered_set<std::size_t> done(sorted.begin(), sorted.end());
        for (std::size_t i = 0; i < count; ++i) {
            if (!done.count(i)) out.cycle.push_back(doc.blocks[i].id);
        }
        return Error::failure("cycle", "block references form a cycle");
    }
    for (std::size_t index : sorted) {
        if (doc.blocks[index].view_only) out.views.push_back(doc.blocks[index].id);
        else out.generate.push_back(doc.blocks[index].id);
    }
    return Error::success();
}

Error prepare(const Document& doc, std::string_view block_id, const Bindings& bindings, Prepared& out,
              std::string_view tanit, const Limits& limits) {
    out = Prepared{};
    Resolved resolved;
    if (Error error = resolve_block(doc, block_id, bindings, resolved, limits)) return error;
    const Block* block = find_block(doc, block_id);
    if (!block) return Error::failure("unknown_block", "unknown block");
    if (const FenceKeyword* keyword = find_keyword(block->keyword); keyword && keyword->kind == FenceKind::Unavailable)
        return Error::failure("unavailable", "fence `" + block->keyword + "` is not available");
    out.executable = std::string(tanit.empty() ? "tanit-cli" : tanit);
    out.prompt = resolved.prompt;
    out.operation = block->keyword;
    out.bindings = resolved.bindings;
    out.options = block->options;
    out.stdin_prompt = false;
    out.runnable = !block->view_only && (text_backend(block->keyword) || file_backend(block->keyword));
    if (block->options.contains("model") && block->options["model"].is_string())
        out.model = block->options["model"].get<std::string>();
    else if (doc.ai.contains("defaults") && doc.ai["defaults"].is_object() && doc.ai["defaults"].contains("model") &&
             doc.ai["defaults"]["model"].is_string())
        out.model = doc.ai["defaults"]["model"].get<std::string>();
    if (block->view_only) return Error::failure("view_only", "a view does not call the text backend");
    if (!out.runnable) return Error::success();
    if (file_backend(block->keyword)) {
        out.transport = "file";
        if (block->keyword == "speech")
            out.args = {"--log-level", "error", "audio", "tts", "--no-play", "--provider", "tanit"};
        else if (block->keyword == "video")
            out.args = {"--log-level", "error", "video", "create", "--json"};
        else out.args = {"--log-level", "error", "create", "--json"};
        return Error::success();
    }
    out.transport = "http";
    out.args = {"--no-gui", "--log-level", "error", "llm", "agent", "--serve", "--no-tools", "--no-planner",
                "--no-mcp", "--no-skills", "--consent-ui", "auto-deny", "--concurrency", "2"};
    out.request = {{"stream", false},
                   {"messages", nlohmann::json::array({{{"role", "system"},
                                                        {"content", "Reply with only the content the user requested."}},
                                                       {{"role", "user"}, {"content", out.prompt}}})}};
    if (!out.model.empty()) out.request["model"] = out.model;
    return Error::success();
}

std::string media_stem(const Document& doc, const Block& block) {
    auto sanitize = [](std::string name) {
        std::string stem;
        for (unsigned char c : name) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
                stem.push_back(static_cast<char>(c));
            else stem.push_back('_');
        }
        return stem;
    };
    if (!block.name.empty()) {
        const std::string stem = sanitize(block.name);
        return stem.empty() ? std::string("media") : stem;
    }
    int same = 0;
    int index = 0;
    for (const auto& other : doc.blocks) {
        if (other.keyword != block.keyword || !other.name.empty() || other.view_only) continue;
        ++same;
        if (other.id == block.id) index = same;
    }
    std::string stem = sanitize(block.keyword);
    if (stem.empty()) stem = "media";
    if (same > 1) stem += "-" + std::to_string(index);
    return stem;
}

namespace {

std::string trim_ends(std::string text) {
    std::size_t begin = 0;
    while (begin < text.size() &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\n' || text[begin] == '\r'))
        ++begin;
    std::size_t end = text.size();
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' || text[end - 1] == '\r'))
        --end;
    return text.substr(begin, end - begin);
}

std::string with_newline(std::string text) {
    text = trim_ends(std::move(text));
    if (!text.empty()) text.push_back('\n');
    return text;
}

std::string cell_text(const nlohmann::json& value) {
    std::string text = text_form(value);
    std::string out;
    for (char c : text) {
        if (c == '\n' || c == '\r') out.push_back(' ');
        else if (c == '|') out += "\\|";
        else out.push_back(c);
    }
    return out;
}

std::string file_name(std::string uri) {
    const std::string asset = "asset://";
    if (uri.rfind(asset, 0) == 0) uri = uri.substr(asset.size());
    while (!uri.empty() && (uri.back() == '/' || uri.back() == '\\')) uri.pop_back();
    const auto slash = uri.find_last_of("/\\");
    if (slash != std::string::npos) uri = uri.substr(slash + 1);
    return uri;
}

std::string markdown_alt(std::string text) {
    std::string out;
    for (char c : text) {
        if (c == '\n' || c == '\r' || c == '[' || c == ']') continue;
        out.push_back(c);
    }
    if (out.empty()) return "image";
    return out;
}

std::string markdown_target(std::string href) {
    if (href.find(' ') != std::string::npos || href.find('(') != std::string::npos) return "<" + href + ">";
    return href;
}

std::string publish_href(const std::string& uri, const PublishPaths& paths) {
    if (uri.rfind("http://", 0) == 0 || uri.rfind("https://", 0) == 0) return uri;
    const std::string name = file_name(uri);
    if (name.empty()) return {};
    std::filesystem::path file = name;
    if (!paths.root.empty()) file = std::filesystem::path(paths.root) / name;
    if (paths.document.empty()) return file.filename().generic_string();
    std::error_code error;
    const auto relative = std::filesystem::relative(file, std::filesystem::path(paths.document).parent_path(), error);
    if (error || relative.empty()) return file.filename().generic_string();
    return relative.generic_string();
}

std::string media_extension(std::string_view keyword) {
    if (keyword == "video") return "mp4";
    if (keyword == "speech" || keyword == "audio") return "mp3";
    return "png";
}

std::string planned_media(const Document& doc, const Block& block, const PublishPaths& paths) {
    const std::string stem = media_stem(doc, block);
    const std::string href = publish_href(stem + "." + media_extension(block.keyword), paths);
    const std::string target = markdown_target(href.empty() ? stem + "." + media_extension(block.keyword) : href);
    if (block.keyword == "image") return "![" + markdown_alt(stem) + "](" + target + ")";
    std::string header = block.keyword;
    if (!block.name.empty()) header += " " + block.name;
    return "```" + header + "\n" + target + "\n```";
}

std::string display_value(const nlohmann::json& value, const PublishPaths& paths) {
    if (artifact(value)) {
        const std::string mime = mime_of(value);
        const std::string href = publish_href(value.value("uri", std::string{}), paths);
        const std::string name = file_name(href.empty() ? value.value("uri", std::string{}) : href);
        std::string label = name;
        const auto dot = label.find_last_of('.');
        if (dot != std::string::npos && dot > 0) label = label.substr(0, dot);
        label = markdown_alt(label);
        if (mime.rfind("image/", 0) == 0) return "![" + label + "](" + markdown_target(href) + ")";
        return "[" + label + "](" + markdown_target(href) + ")";
    }
    if (value.is_array() && !value.empty() && value.front().is_array()) {
        std::string table = "|";
        for (const auto& cell : value.front()) table += " " + cell_text(cell) + " |";
        table += "\n|";
        for (std::size_t i = 0; i < value.front().size(); ++i) table += " --- |";
        table.push_back('\n');
        for (std::size_t row = 1; row < value.size(); ++row) {
            table.push_back('|');
            if (value[row].is_array()) {
                for (const auto& cell : value[row]) table += " " + cell_text(cell) + " |";
            } else {
                table += " " + cell_text(value[row]) + " |";
            }
            table.push_back('\n');
        }
        return table;
    }
    return text_form(value);
}

std::string substitute_text(std::string_view text, const Document& doc, const nlohmann::json& inputs,
                            const nlohmann::json& selected) {
    std::string out;
    for (const auto& token : tokenize(text, 0)) {
        if (token.kind == Token::Kind::Text) {
            out += token.text;
            continue;
        }
        nlohmann::json value;
        std::string code;
        if (!lookup_reference(doc, inputs, selected, token.ref, value, code)) {
            out += token.ref.raw;
            continue;
        }
        out += text_form(value);
    }
    return out;
}

bool opens_fence(std::string_view line, char& marker, int& count) {
    int indent = 0;
    while (indent < static_cast<int>(line.size()) && line[static_cast<std::size_t>(indent)] == ' ') ++indent;
    if (indent > 3 || indent >= static_cast<int>(line.size())) return false;
    const char kind = line[static_cast<std::size_t>(indent)];
    if (kind != '`' && kind != '~') return false;
    int ticks = 0;
    while (indent + ticks < static_cast<int>(line.size()) && line[static_cast<std::size_t>(indent + ticks)] == kind) ++ticks;
    if (ticks < 3) return false;
    if (kind == '`' && line.find('`', static_cast<std::size_t>(indent + ticks)) != std::string_view::npos) return false;
    marker = kind;
    count = ticks;
    return true;
}

bool closes_fence(std::string_view line, char marker, int count) {
    int indent = 0;
    while (indent < static_cast<int>(line.size()) && line[static_cast<std::size_t>(indent)] == ' ') ++indent;
    if (indent > 3) return false;
    int ticks = 0;
    while (indent + ticks < static_cast<int>(line.size()) && line[static_cast<std::size_t>(indent + ticks)] == marker) ++ticks;
    if (ticks < count) return false;
    for (std::size_t i = static_cast<std::size_t>(indent + ticks); i < line.size(); ++i) {
        if (line[i] != ' ' && line[i] != '\t') return false;
    }
    return true;
}

void append_prose(std::string_view text, std::string& out, const Document& doc, const nlohmann::json& inputs,
                  const nlohmann::json& selected) {
    bool in_fence = false;
    char marker = 0;
    int count = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        const std::size_t begin = i;
        while (i < text.size() && text[i] != '\n') ++i;
        std::size_t content_end = i;
        if (content_end > begin && text[content_end - 1] == '\r') --content_end;
        const std::string_view line = text.substr(begin, content_end - begin);
        const std::size_t stop = i < text.size() ? i + 1 : i;
        const std::string_view ending = text.substr(content_end, stop - content_end);
        i = stop;
        if (in_fence) {
            out.append(line);
            out.append(ending);
            if (closes_fence(line, marker, count)) in_fence = false;
            continue;
        }
        char opened = 0;
        int opened_count = 0;
        if (opens_fence(line, opened, opened_count)) {
            in_fence = true;
            marker = opened;
            count = opened_count;
            out.append(line);
            out.append(ending);
            continue;
        }
        out += substitute_text(line, doc, inputs, selected);
        out.append(ending);
    }
}

std::string block_text(std::string_view source, const Document& doc, const Block& block, const Bindings& bindings,
                       const std::unordered_map<std::string, std::string>& outputs, const PublishPaths& paths) {
    const auto produced = outputs.find(block.id);
    if (produced != outputs.end()) return with_newline(produced->second);
    if (file_backend(block.keyword) && !block.view_only) return with_newline(planned_media(doc, block, paths));
    if (block.end <= block.offset || block.end > source.size()) return {};
    const std::string original(source.substr(block.offset, block.end - block.offset));
    Resolved resolved;
    if (resolve_block(doc, block.id, bindings, resolved)) return original;
    if (block.view_only && resolved.bindings.contains("value"))
        return with_newline(display_value(resolved.bindings["value"], paths));
    if (!resolved.prompt.empty()) return with_newline(resolved.prompt);
    return original;
}

} // namespace

Error render_page(std::string_view source, const Document& doc, const Bindings& bindings,
                  const std::unordered_map<std::string, std::string>& outputs, std::string& markdown,
                  const PublishPaths& paths) {
    markdown.clear();
    std::vector<Diagnostic> ignored;
    const nlohmann::json inputs = merged_inputs(doc, bindings, ignored);
    const nlohmann::json selected = bindings.selected.is_object() ? bindings.selected : nlohmann::json::object();
    std::vector<std::size_t> order;
    order.reserve(doc.blocks.size());
    for (std::size_t i = 0; i < doc.blocks.size(); ++i) {
        if (doc.blocks[i].end > doc.blocks[i].offset) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return doc.blocks[a].offset < doc.blocks[b].offset; });
    std::size_t cursor = std::min(doc.body_offset, source.size());
    for (std::size_t index : order) {
        const Block& block = doc.blocks[index];
        if (block.offset < cursor || block.end > source.size()) continue;
        append_prose(source.substr(cursor, block.offset - cursor), markdown, doc, inputs, selected);
        markdown += block_text(source, doc, block, bindings, outputs, paths);
        cursor = block.end;
    }
    if (cursor < source.size()) append_prose(source.substr(cursor), markdown, doc, inputs, selected);
    if (has_error(ignored)) return first_error(ignored);
    return Error::success();
}

} // namespace pm::lang
