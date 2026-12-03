#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pm::lang {

/// `operator bool` is true on failure, so `if (auto bad = parse(...))` returns.
struct Error {
    bool ok = false;
    std::string code;
    std::string message;
    explicit operator bool() const { return ok; }

    static Error success() { return {}; }

    static Error failure(std::string code, std::string message) {
        Error error;
        error.ok = true;
        error.code = std::move(code);
        error.message = std::move(message);
        return error;
    }
};

struct Diagnostic {
    std::string severity;
    std::string code;
    std::string message;
    std::size_t offset = 0;
};

struct Reference {
    std::string raw;
    std::string root;
    std::vector<std::string> path;
    std::size_t offset = 0;
};

struct Block {
    std::string id;
    std::string name;
    std::string keyword;
    std::string body;
    std::string mode;
    bool view_only = false;
    nlohmann::json options = nlohmann::json::object();
    std::vector<Reference> references;
    std::vector<std::string> dependencies;
    std::size_t offset = 0;
    std::size_t end = 0;
};

struct Document {
    nlohmann::json inputs = nlohmann::json::object();
    nlohmann::json document = nlohmann::json::object();
    nlohmann::json ai = nlohmann::json::object();
    std::vector<Block> blocks;
    std::vector<Diagnostic> diagnostics;
    std::size_t body_offset = 0;
};

struct Limits {
    std::size_t max_source = 2u * 1024u * 1024u;
    std::size_t max_front_matter = 64u * 1024u;
    std::size_t max_prompt = 64u * 1024u;
    std::size_t max_blocks = 256;
    std::size_t max_refs = 128;
    int max_yaml_depth = 32;
};

struct Bindings {
    nlohmann::json caller = nlohmann::json::object();
    nlohmann::json selected = nlohmann::json::object();
};

struct Resolved {
    std::string block;
    std::string prompt;
    std::string mode;
    bool view_only = false;
    nlohmann::json bindings = nlohmann::json::object();
    std::vector<std::string> dependencies;
    std::vector<Diagnostic> diagnostics;
};

struct Order {
    std::vector<std::string> generate;
    std::vector<std::string> views;
    std::vector<std::string> cycle;
};

struct Prepared {
    std::string executable;
    std::vector<std::string> args;
    std::string prompt;
    std::string operation;
    std::string model;
    std::string transport;
    bool runnable = false;
    bool stdin_prompt = false;
    nlohmann::json request = nlohmann::json::object();
    nlohmann::json bindings = nlohmann::json::object();
    nlohmann::json options = nlohmann::json::object();
};

Error parse(std::string_view source, Document& out, const Limits& limits = {});

Error resolve_block(const Document& doc, std::string_view block, const Bindings& bindings, Resolved& out,
                    const Limits& limits = {});

Error run_order(const Document& doc, Order& out);

Error prepare(const Document& doc, std::string_view block, const Bindings& bindings, Prepared& out,
              std::string_view tanit = "tanit-cli", const Limits& limits = {});

/// Where a published page lives. `root` defaults to the input file's directory.
/// Created files are linked relative to `document`.
struct PublishPaths {
    std::string root;
    std::string document;
};

/// File stem for a generated image, speech, or video block.
std::string media_stem(const Document& doc, const Block& block);

/// Resolved page body. `outputs` replaces a block by id when that block was executed.
Error render_page(std::string_view source, const Document& doc, const Bindings& bindings,
                  const std::unordered_map<std::string, std::string>& outputs, std::string& markdown,
                  const PublishPaths& paths = {});

} // namespace pm::lang
