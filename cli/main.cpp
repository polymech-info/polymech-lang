#include "pm/lang/lang.hpp"
#include "spawn.hpp"

#include "json/json_utils.hpp"

#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {

nlohmann::json diagnostics_json(const std::vector<pm::lang::Diagnostic>& diagnostics) {
    nlohmann::json array = nlohmann::json::array();
    for (const auto& diagnostic : diagnostics) {
        array.push_back({{"severity", diagnostic.severity},
                         {"code", diagnostic.code},
                         {"message", diagnostic.message},
                         {"offset", diagnostic.offset}});
    }
    return array;
}

nlohmann::json failure_json(const pm::lang::Error& error, const std::vector<pm::lang::Diagnostic>& diagnostics = {}) {
    nlohmann::json json = {{"ok", false}, {"code", error.code}, {"message", error.message}};
    if (!diagnostics.empty()) json["diagnostics"] = diagnostics_json(diagnostics);
    return json;
}

[[noreturn]] void emit(const nlohmann::json& json, int status) {
    std::cout << json.dump() << "\n";
    std::exit(status);
}

std::string read_file(const std::string& path, std::string& error) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        error = "cannot read " + path;
        return {};
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

nlohmann::json parse_scalar(const std::string& text, std::string& error) {
    if (!text.empty() && text[0] == '@') {
        std::string io_error;
        const std::string file = read_file(text.substr(1), io_error);
        if (!io_error.empty()) {
            error = io_error;
            return {};
        }
        const nlohmann::json parsed = media::json::try_parse(file);
        if (!media::json::parse_ok(parsed)) error = "invalid JSON in " + text.substr(1);
        return parsed;
    }
    if (!text.empty() && (text[0] == '{' || text[0] == '[' || text[0] == '"' || text[0] == '-' ||
                          (text[0] >= '0' && text[0] <= '9') || text == "true" || text == "false" || text == "null")) {
        const nlohmann::json parsed = media::json::try_parse(text);
        if (!media::json::parse_ok(parsed)) error = "invalid JSON value";
        return parsed;
    }
    return text;
}

std::string trim_copy(std::string text) {
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\n' || text[begin] == '\r'))
        ++begin;
    std::size_t end = text.size();
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' || text[end - 1] == '\r'))
        --end;
    return text.substr(begin, end - begin);
}

std::string final_text_of(const nlohmann::json& value) {
    if (!value.is_object()) return {};
    if (value.contains("final_text") && value["final_text"].is_string()) return value["final_text"].get<std::string>();
    if (value.contains("result") && value["result"].is_object()) return final_text_of(value["result"]);
    return {};
}

std::size_t match_object(const std::string& text, std::size_t open) {
    int depth = 0;
    bool in_string = false;
    bool escape = false;
    for (std::size_t i = open; i < text.size(); ++i) {
        const char c = text[i];
        if (in_string) {
            if (escape) escape = false;
            else if (c == '\\') escape = true;
            else if (c == '"') in_string = false;
            continue;
        }
        if (c == '"') {
            in_string = true;
            continue;
        }
        if (c == '{') ++depth;
        else if (c == '}') {
            --depth;
            if (depth == 0) return i + 1;
        }
    }
    return std::string::npos;
}

std::string extract_final_text(const std::string& text) {
    const nlohmann::json whole = media::json::try_parse(text);
    if (media::json::parse_ok(whole)) {
        const std::string found = final_text_of(whole);
        if (!found.empty()) return found;
    }
    std::string last;
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        if (text[cursor] != '{') {
            ++cursor;
            continue;
        }
        const std::size_t end = match_object(text, cursor);
        if (end == std::string::npos) {
            ++cursor;
            continue;
        }
        const nlohmann::json value = media::json::try_parse(text.substr(cursor, end - cursor));
        if (media::json::parse_ok(value)) {
            const std::string found = final_text_of(value);
            if (!found.empty()) last = found;
            cursor = end;
            continue;
        }
        ++cursor;
    }
    return last.empty() ? text : last;
}

pm::lang::Bindings bindings_from(const std::string& inputs_path, const std::vector<std::string>& inputs,
                                 const std::vector<std::string>& binds, std::string& error) {
    pm::lang::Bindings bindings;
    if (!inputs_path.empty()) {
        const std::string text = read_file(inputs_path, error);
        if (!error.empty()) return bindings;
        const nlohmann::json parsed = media::json::try_parse(text);
        if (!media::json::parse_ok(parsed) || !parsed.is_object()) {
            error = "inputs must be a JSON object";
            return bindings;
        }
        bindings.caller = parsed;
    }
    for (const auto& item : inputs) {
        const auto eq = item.find('=');
        if (eq == std::string::npos || eq == 0) {
            error = "input must be key=value";
            return bindings;
        }
        bindings.caller[item.substr(0, eq)] = parse_scalar(item.substr(eq + 1), error);
        if (!error.empty()) return bindings;
    }
    for (const auto& item : binds) {
        const auto eq = item.find('=');
        if (eq == std::string::npos || eq == 0) {
            error = "bind must be name=value";
            return bindings;
        }
        bindings.selected[item.substr(0, eq)] = parse_scalar(item.substr(eq + 1), error);
        if (!error.empty()) return bindings;
    }
    return bindings;
}

nlohmann::json block_json(const pm::lang::Block& block) {
    nlohmann::json refs = nlohmann::json::array();
    for (const auto& ref : block.references) refs.push_back(ref.raw);
    return {{"id", block.id},
            {"name", block.name},
            {"keyword", block.keyword},
            {"body", block.body},
            {"mode", block.mode},
            {"view_only", block.view_only},
            {"options", block.options},
            {"references", std::move(refs)},
            {"dependencies", block.dependencies},
            {"offset", block.offset}};
}

struct Flags {
    std::string file;
    std::string block;
    std::string inputs;
    std::vector<std::string> input;
    std::vector<std::string> bind;
    std::string tanit = "tanit-cli";
    std::string out_path;
    bool dry_run = false;
    bool execute = false;
};

void add_file(CLI::App* command, Flags& flags, bool block) {
    command->add_option("file", flags.file, "Markdown page")->required();
    if (block) command->add_option("--block", flags.block, "Block name or id")->required();
    command->add_option("--inputs", flags.inputs, "Caller inputs JSON file");
    command->add_option("--input", flags.input, "key=value caller override");
    command->add_option("--bind", flags.bind, "name=value selected block output");
}

std::string load_page(const Flags& flags, pm::lang::Document& document, pm::lang::Bindings& bindings) {
    std::string error;
    const std::string source = read_file(flags.file, error);
    if (!error.empty()) emit(failure_json(pm::lang::Error::failure("io", error)), 1);
    bindings = bindings_from(flags.inputs, flags.input, flags.bind, error);
    if (!error.empty()) emit(failure_json(pm::lang::Error::failure("invalid_inputs", error)), 1);
    if (pm::lang::Error parse_error = pm::lang::parse(source, document)) {
        nlohmann::json json = failure_json(parse_error, document.diagnostics);
        json["diagnostics"] = diagnostics_json(document.diagnostics);
        emit(json, 1);
    }
    return source;
}

} // namespace

int main(int argc, char** argv) {
    CLI::App app{"pm-lang"};
    app.require_subcommand(1);
    Flags flags;
    auto* parse_cmd = app.add_subcommand("parse", "Parse a page into blocks, inputs, and diagnostics");
    auto* resolve_cmd = app.add_subcommand("resolve", "Resolve one block against caller inputs and selected outputs");
    auto* order_cmd = app.add_subcommand("order", "Topological order of generation blocks");
    auto* prepare_cmd = app.add_subcommand("prepare", "Build the tanit-cli request for one block");
    auto* run_cmd = app.add_subcommand("run", "Run one text block through tanit-cli");
    auto* render_cmd = app.add_subcommand("render", "Write the resolved page next to its source");
    add_file(parse_cmd, flags, false);
    add_file(resolve_cmd, flags, true);
    add_file(order_cmd, flags, false);
    add_file(prepare_cmd, flags, true);
    add_file(run_cmd, flags, true);
    add_file(render_cmd, flags, false);
    run_cmd->add_option("--tanit", flags.tanit, "tanit-cli executable");
    run_cmd->add_flag("--dry-run", flags.dry_run, "Print the tanit-cli request without starting it");
    render_cmd->add_option("--tanit", flags.tanit, "tanit-cli executable");
    render_cmd->add_option("--out", flags.out_path, "Write resolved markdown to this file");
    render_cmd->add_flag("--run", flags.execute, "Execute runnable text blocks through tanit-cli");

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& error) {
        const int code = app.exit(error);
        return code == static_cast<int>(CLI::ExitCodes::Success) ? 0 : 2;
    }

    pm::lang::Document document;
    pm::lang::Bindings bindings;
    const std::string source = load_page(flags, document, bindings);

    if (parse_cmd->parsed()) {
        nlohmann::json blocks = nlohmann::json::array();
        for (const auto& block : document.blocks) blocks.push_back(block_json(block));
        emit({{"ok", true},
              {"inputs", document.inputs},
              {"document", document.document},
              {"ai", document.ai},
              {"blocks", std::move(blocks)},
              {"diagnostics", diagnostics_json(document.diagnostics)}},
             0);
    }

    if (order_cmd->parsed()) {
        pm::lang::Order order;
        if (pm::lang::Error error = pm::lang::run_order(document, order)) {
            nlohmann::json json = failure_json(error);
            json["cycle"] = order.cycle;
            emit(json, 1);
        }
        emit({{"ok", true}, {"order", order.generate}, {"views", order.views}}, 0);
    }

    if (resolve_cmd->parsed()) {
        pm::lang::Resolved resolved;
        if (pm::lang::Error error = pm::lang::resolve_block(document, flags.block, bindings, resolved))
            emit(failure_json(error, resolved.diagnostics), 1);
        emit({{"ok", true},
              {"block", resolved.block},
              {"mode", resolved.mode},
              {"view_only", resolved.view_only},
              {"prompt", resolved.prompt},
              {"bindings", resolved.bindings},
              {"dependencies", resolved.dependencies},
              {"diagnostics", diagnostics_json(resolved.diagnostics)}},
             0);
    }

    auto fill_prepared = [&](nlohmann::json& json, const pm::lang::Prepared& prepared) {
        json = {{"ok", true},
                {"executable", prepared.executable},
                {"args", prepared.args},
                {"prompt", prepared.prompt},
                {"operation", prepared.operation},
                {"model", prepared.model},
                {"runnable", prepared.runnable},
                {"stdin", prepared.stdin_prompt},
                {"bindings", prepared.bindings},
                {"options", prepared.options}};
    };

    if (prepare_cmd->parsed() || run_cmd->parsed()) {
        pm::lang::Prepared prepared;
        if (pm::lang::Error error = pm::lang::prepare(document, flags.block, bindings, prepared, flags.tanit))
            emit(failure_json(error), 1);
        if (prepare_cmd->parsed() || flags.dry_run) {
            nlohmann::json json;
            fill_prepared(json, prepared);
            if (flags.dry_run) json["dry_run"] = true;
            emit(json, 0);
        }
        if (!prepared.runnable) emit(failure_json(pm::lang::Error::failure("host_operation", "this fence is not a text backend run")), 1);
        const auto spawned = pm::lang::cli::capture(prepared.executable, prepared.args, prepared.prompt, 120000);
        if (!spawned.error.empty()) emit(failure_json(pm::lang::Error::failure("spawn", spawned.error)), 1);
        const nlohmann::json transcript = media::json::try_parse(spawned.out);
        std::string output = spawned.out;
        if (media::json::parse_ok(transcript) && transcript.is_object())
            output = transcript.value("final_text", spawned.out);
        const bool ok = spawned.status == 0;
        nlohmann::json json = {{"ok", ok},
                               {"block", flags.block},
                               {"status", spawned.status},
                               {"output", output},
                               {"prompt", prepared.prompt}};
        if (!ok) {
            json["code"] = "backend";
            json["message"] = spawned.err.empty() ? output : spawned.err;
        }
        emit(json, ok ? 0 : 1);
    }

    if (render_cmd->parsed()) {
        pm::lang::Bindings live = bindings;
        std::unordered_map<std::string, std::string> outputs;
        nlohmann::json results = nlohmann::json::object();
        pm::lang::Error run_error = pm::lang::Error::success();
        if (flags.execute) {
            pm::lang::Order order;
            if (pm::lang::Error error = pm::lang::run_order(document, order)) emit(failure_json(error), 1);
            for (const auto& id : order.generate) {
                pm::lang::Prepared prepared;
                if (pm::lang::prepare(document, id, live, prepared, flags.tanit)) continue;
                if (!prepared.runnable) continue;
                const auto spawned = pm::lang::cli::capture(prepared.executable, prepared.args, prepared.prompt, 180000);
                if (!spawned.error.empty() || spawned.status != 0) {
                    run_error = pm::lang::Error::failure("backend", spawned.error.empty() ? spawned.err : spawned.error);
                    continue;
                }
                const std::string text = trim_copy(extract_final_text(spawned.out));
                if (text.empty()) {
                    run_error = pm::lang::Error::failure("backend", "tanit-cli returned an empty reply");
                    continue;
                }
                outputs[id] = text;
                const pm::lang::Block* block = nullptr;
                for (const auto& candidate : document.blocks) {
                    if (candidate.id == id) block = &candidate;
                }
                if (block && !block->name.empty()) live.selected[block->name] = text;
                results[block && !block->name.empty() ? block->name : id] = text;
            }
        }
        std::string markdown;
        if (pm::lang::Error error = pm::lang::render_page(source, document, live, outputs, markdown))
            emit(failure_json(error), 1);
        if (flags.out_path.empty()) {
            nlohmann::json json = {{"ok", !run_error}, {"markdown", markdown}, {"results", results}};
            if (run_error) {
                json["code"] = run_error.code;
                json["message"] = run_error.message;
            }
            emit(json, run_error ? 1 : 0);
        }
        std::ofstream out(std::filesystem::path(flags.out_path), std::ios::binary);
        if (!out) emit(failure_json(pm::lang::Error::failure("io", "cannot write " + flags.out_path)), 1);
        out << markdown;
        nlohmann::json json = {{"ok", !run_error}, {"out", flags.out_path}, {"results", results}};
        if (run_error) {
            json["code"] = run_error.code;
            json["message"] = run_error.message;
        }
        emit(json, run_error ? 1 : 0);
    }

    return 2;
}
