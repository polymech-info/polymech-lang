#include "pm/lang/lang.hpp"
#include "http.hpp"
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

struct Flags {
    std::string file;
    std::string block;
    std::string inputs;
    std::vector<std::string> input;
    std::vector<std::string> bind;
    std::string tanit = "tanit-cli";
    std::string out_path;
    std::string root;
    bool dry_run = false;
    bool execute = false;
};

std::filesystem::path page_root(const Flags& flags) {
    if (!flags.root.empty()) return std::filesystem::absolute(flags.root);
    return std::filesystem::absolute(flags.file).parent_path();
}

std::filesystem::path page_document(const Flags& flags) {
    if (!flags.out_path.empty()) return std::filesystem::absolute(flags.out_path);
    return std::filesystem::absolute(flags.file);
}

std::string option_text(const nlohmann::json& options, const char* key) {
    if (!options.is_object() || !options.contains(key)) return {};
    const auto& value = options[key];
    if (value.is_string()) return value.get<std::string>();
    if (value.is_number_integer()) return std::to_string(value.get<int>());
    if (value.is_number_unsigned()) return std::to_string(value.get<unsigned>());
    if (value.is_number_float()) return std::to_string(value.get<double>());
    return {};
}

std::string media_extension(const std::string& operation) {
    if (operation == "video") return "mp4";
    if (operation == "speech" || operation == "audio") return "mp3";
    return "png";
}

std::string media_mime(const std::string& operation) {
    if (operation == "video") return "video/mp4";
    if (operation == "speech" || operation == "audio") return "audio/mpeg";
    return "image/png";
}

bool image_artifact(const nlohmann::json& value) {
    if (!value.is_object()) return false;
    const std::string mime = value.value("mime", std::string{});
    return mime.rfind("image/", 0) == 0;
}

std::string artifact_file(const nlohmann::json& value, const std::filesystem::path& root) {
    if (!value.is_object()) return {};
    const std::string path = value.value("path", std::string{});
    if (!path.empty() && std::filesystem::exists(path)) return path;
    std::string uri = value.value("uri", path);
    if (uri.rfind("asset://", 0) == 0) uri = uri.substr(8);
    if (uri.empty()) return {};
    const std::filesystem::path as_path(uri);
    if (as_path.is_absolute() && std::filesystem::exists(as_path)) return as_path.string();
    const auto beside = root / as_path.filename();
    if (std::filesystem::exists(beside)) return beside.string();
    return {};
}

std::string start_frame(const pm::lang::Prepared& prepared, const std::filesystem::path& root) {
    const std::string hint = option_text(prepared.options, "start_frame");
    if (!hint.empty()) {
        const std::string key = hint[0] == '@' ? hint : "@" + hint;
        if (prepared.bindings.contains(key)) {
            const std::string file = artifact_file(prepared.bindings[key], root);
            if (!file.empty()) return file;
        }
        if (std::filesystem::exists(hint)) return hint;
    }
    if (!prepared.bindings.is_object()) return {};
    for (const auto& item : prepared.bindings.items()) {
        const std::string file = artifact_file(item.value(), root);
        if (!file.empty() && image_artifact(item.value())) return file;
    }
    return {};
}

struct CreatedMedia {
    bool ok = false;
    std::string markdown;
    std::string href;
    std::string path;
    std::string mime;
    std::string code;
    std::string message;
};

pm::lang::cli::Spawned run_tanit(const pm::lang::Prepared& prepared, const std::vector<std::string>& args, int timeout_ms) {
    return pm::lang::cli::capture(prepared.executable, args, {}, timeout_ms);
}

CreatedMedia create_media(const pm::lang::Document& document, const pm::lang::Prepared& prepared, const pm::lang::Block& block,
                          const Flags& flags) {
    CreatedMedia created;
    const auto root = page_root(flags);
    std::error_code io;
    std::filesystem::create_directories(root, io);
    const std::string stem = pm::lang::media_stem(document, block);
    const auto destination = root / (stem + "." + media_extension(prepared.operation));
    std::vector<std::string> args = prepared.args;
    int timeout_ms = 180000;
    if (prepared.operation == "speech") {
        const auto script = std::filesystem::temp_directory_path() / ("pm-lang-" + stem + ".txt");
        std::ofstream text(script, std::ios::binary);
        if (!text) {
            created.code = "io";
            created.message = "cannot write the speech script";
            return created;
        }
        text << prepared.prompt;
        text.close();
        args.push_back("--text");
        args.push_back(script.string());
        args.push_back("--dst");
        args.push_back(destination.string());
        args.push_back("--model-id");
        args.push_back(prepared.model.empty() ? "tanit-speech-turbo" : prepared.model);
        const std::string voice = option_text(prepared.options, "voice");
        if (!voice.empty()) {
            args.push_back("--voice-id");
            args.push_back(voice);
        }
        timeout_ms = 120000;
    } else if (prepared.operation == "video") {
        args.push_back("--prompt");
        args.push_back(prepared.prompt);
        const std::string aspect = option_text(prepared.options, "aspect");
        const std::string ratio = aspect.empty() ? option_text(prepared.options, "aspect_ratio") : aspect;
        args.push_back("--aspect-ratio");
        args.push_back(ratio.empty() ? "16:9" : ratio);
        const std::string duration = option_text(prepared.options, "duration");
        args.push_back("--duration");
        args.push_back(duration.empty() ? "4" : duration);
        if (!prepared.model.empty()) {
            args.push_back("--model");
            args.push_back(prepared.model);
        }
        const std::string frame = start_frame(prepared, root);
        if (!frame.empty()) {
            args.push_back("--start-frame");
            args.push_back(frame);
        }
        args.push_back(destination.string());
        timeout_ms = 360000;
    } else {
        args.push_back("--prompt");
        args.push_back(prepared.prompt);
        const std::string aspect = option_text(prepared.options, "aspect");
        const std::string ratio = aspect.empty() ? option_text(prepared.options, "aspect_ratio") : aspect;
        if (!ratio.empty()) {
            args.push_back("--aspect-ratio");
            args.push_back(ratio);
        }
        if (!prepared.model.empty()) {
            args.push_back("--model");
            args.push_back(prepared.model);
        }
        args.push_back(destination.string());
    }
    auto spawned = run_tanit(prepared, args, timeout_ms);
    if (prepared.operation == "video" && spawned.error.empty() && spawned.status != 0) {
        std::vector<std::string> retry;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (args[i] == "--start-frame" && i + 1 < args.size()) {
                ++i;
                continue;
            }
            retry.push_back(args[i]);
        }
        if (retry.size() != args.size()) spawned = run_tanit(prepared, retry, timeout_ms);
    }
    if (!spawned.error.empty()) {
        created.code = "spawn";
        created.message = spawned.error;
        return created;
    }
    if (spawned.status != 0) {
        created.code = "backend";
        created.message = spawned.err.empty() ? spawned.out : spawned.err;
        return created;
    }
    std::string written = destination.string();
    const nlohmann::json transcript = media::json::try_parse(spawned.out);
    if (media::json::parse_ok(transcript) && transcript.is_object() && transcript.contains("outputs") &&
        transcript["outputs"].is_array() && !transcript["outputs"].empty() && transcript["outputs"].front().is_object()) {
        const std::string path = transcript["outputs"].front().value("path", std::string{});
        if (!path.empty()) written = path;
    }
    if (!std::filesystem::exists(written)) {
        created.code = "backend";
        created.message = prepared.operation + " was not written to " + destination.string();
        return created;
    }
    pm::lang::PublishPaths paths;
    paths.root = root.string();
    paths.document = page_document(flags).string();
    const std::string href = std::filesystem::relative(written, std::filesystem::path(paths.document).parent_path(), io).generic_string();
    created.href = href.empty() || io ? std::filesystem::path(written).filename().generic_string() : href;
    created.path = written;
    created.mime = media_mime(prepared.operation);
    if (prepared.operation == "image") created.markdown = "![" + stem + "](" + created.href + ")";
    else {
        std::string header = prepared.operation;
        if (!block.name.empty()) header += " " + block.name;
        created.markdown = "```" + header + "\n" + created.href + "\n```";
    }
    created.ok = true;
    return created;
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
    render_cmd->add_option("--root", flags.root, "Directory created media files are written into. Defaults to the input file's directory");
    render_cmd->add_flag("--run", flags.execute, "Execute text, image, speech, and video blocks");
    run_cmd->add_option("--root", flags.root, "Directory created media files are written into. Defaults to the input file's directory");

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
                {"transport", prepared.transport},
                {"request", prepared.request},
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
        const pm::lang::Block* block = nullptr;
        for (const auto& candidate : document.blocks) {
            if (candidate.id == flags.block || candidate.name == flags.block) block = &candidate;
        }
        if (prepared.transport == "file") {
            if (!block) emit(failure_json(pm::lang::Error::failure("unknown_block", "unknown block")), 1);
            const auto created = create_media(document, prepared, *block, flags);
            if (!created.ok)
                emit(failure_json(pm::lang::Error::failure(created.code.empty() ? "backend" : created.code, created.message)), 1);
            emit({{"ok", true},
                  {"block", flags.block},
                  {"output", created.markdown},
                  {"path", created.path},
                  {"href", created.href},
                  {"prompt", prepared.prompt}},
                 0);
        }
        const auto completed = pm::lang::cli::complete_text(prepared, 120000);
        if (!completed.ok)
            emit(failure_json(pm::lang::Error::failure(completed.code.empty() ? "backend" : completed.code, completed.message)), 1);
        emit({{"ok", true}, {"block", flags.block}, {"output", completed.text}, {"prompt", prepared.prompt}}, 0);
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
                const pm::lang::Block* block = nullptr;
                for (const auto& candidate : document.blocks) {
                    if (candidate.id == id) block = &candidate;
                }
                if (prepared.transport == "file") {
                    if (!block) continue;
                    const auto created = create_media(document, prepared, *block, flags);
                    if (!created.ok) {
                        run_error = pm::lang::Error::failure(created.code.empty() ? "backend" : created.code, created.message);
                        continue;
                    }
                    outputs[id] = created.markdown;
                    const std::string label = block->name.empty() ? id : block->name;
                    if (!block->name.empty()) {
                        live.selected[block->name] = {{"kind", "artifact"},
                                                      {"uri", created.href},
                                                      {"path", created.path},
                                                      {"mime", created.mime}};
                    }
                    results[label] = created.href;
                    continue;
                }
                const auto completed = pm::lang::cli::complete_text(prepared, 180000);
                if (!completed.ok) {
                    run_error = pm::lang::Error::failure(completed.code.empty() ? "backend" : completed.code, completed.message);
                    continue;
                }
                const std::string text = trim_copy(completed.text);
                if (text.empty()) {
                    run_error = pm::lang::Error::failure("backend", "the agent server returned an empty reply");
                    continue;
                }
                outputs[id] = text;
                if (block && !block->name.empty()) live.selected[block->name] = text;
                results[block && !block->name.empty() ? block->name : id] = text;
            }
        }
        pm::lang::PublishPaths paths;
        paths.root = page_root(flags).string();
        paths.document = page_document(flags).string();
        std::string markdown;
        if (pm::lang::Error error = pm::lang::render_page(source, document, live, outputs, markdown, paths))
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
