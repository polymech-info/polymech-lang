#include "http.hpp"

#include "spawn.hpp"

#include "json/json_utils.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace pm::lang::cli {
namespace {

struct Endpoint {
    std::string host;
    int port = 0;
    bool loopback = false;
};

std::string env_or(const char* name, const char* fallback) {
    const char* value = std::getenv(name);
    if (!value || !*value) return fallback;
    return value;
}

bool parse_endpoint(const std::string& raw, Endpoint& out, std::string& error) {
    std::string text = raw;
    while (!text.empty() && text.back() == '/') text.pop_back();
    if (text.rfind("https://", 0) == 0) {
        error = "the agent server URL must be http";
        return false;
    }
    if (text.rfind("http://", 0) == 0) text = text.substr(7);
    else {
        error = "the agent server URL must start with http://";
        return false;
    }
    const auto slash = text.find('/');
    if (slash != std::string::npos) text = text.substr(0, slash);
    const auto colon = text.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= text.size()) {
        error = "the agent server URL needs a port";
        return false;
    }
    out.host = text.substr(0, colon);
    try {
        out.port = std::stoi(text.substr(colon + 1));
    } catch (...) {
        error = "the agent server port is not a number";
        return false;
    }
    if (out.port <= 0 || out.port > 65535) {
        error = "the agent server port is out of range";
        return false;
    }
    out.loopback = out.host == "127.0.0.1" || out.host == "localhost" || out.host == "::1";
    return true;
}

std::string message_content(const nlohmann::json& body) {
    if (!body.is_object() || !body.contains("choices") || !body["choices"].is_array() || body["choices"].empty())
        return {};
    const auto& choice = body["choices"].front();
    if (!choice.is_object() || !choice.contains("message") || !choice["message"].is_object()) return {};
    const auto& content = choice["message"]["content"];
    if (content.is_string()) return content.get<std::string>();
    if (!content.is_array()) return {};
    std::string text;
    for (const auto& part : content) {
        if (part.is_string()) text += part.get<std::string>();
        else if (part.is_object() && part.contains("text") && part["text"].is_string()) text += part["text"].get<std::string>();
    }
    return text;
}

std::string error_message(const nlohmann::json& body, int status) {
    if (body.is_object() && body.contains("error")) {
        if (body["error"].is_string()) return body["error"].get<std::string>();
        if (body["error"].is_object() && body["error"].contains("message") && body["error"]["message"].is_string())
            return body["error"]["message"].get<std::string>();
    }
    if (body.is_object() && body.contains("message") && body["message"].is_string()) return body["message"].get<std::string>();
    return "chat completions HTTP " + std::to_string(status);
}

std::string read_tail(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    const std::streamoff size = static_cast<std::streamoff>(in.tellg());
    if (size <= 0) return {};
    const std::streamoff start = size > 800 ? size - static_cast<std::streamoff>(800) : std::streamoff(0);
    in.seekg(start);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    std::string text = buffer.str();
    for (char& c : text) {
        if (c == '\r' || c == '\n') c = ' ';
    }
    return text;
}

struct Reply {
    int status = 0;
    std::string body;
    std::string error;
};

#if defined(_WIN32)

std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(size > 0 ? size : 0, L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

struct Internet {
    HINTERNET handle = nullptr;
    ~Internet() {
        if (handle) WinHttpCloseHandle(handle);
    }
};

Reply exchange(const Endpoint& endpoint, const wchar_t* method, const wchar_t* path, const std::string& payload,
               const std::string& key, int timeout_ms) {
    Reply reply;
    Internet session;
    session.handle = WinHttpOpen(L"pm-lang/0.1", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.handle) {
        reply.error = "WinHttpOpen failed";
        return reply;
    }
    const int connect_ms = timeout_ms < 2000 ? timeout_ms : 2000;
    WinHttpSetTimeouts(session.handle, connect_ms, connect_ms, timeout_ms, timeout_ms);
    Internet connection;
    connection.handle = WinHttpConnect(session.handle, widen(endpoint.host).c_str(), static_cast<INTERNET_PORT>(endpoint.port), 0);
    if (!connection.handle) {
        reply.error = "cannot connect to the agent server";
        return reply;
    }
    Internet request;
    request.handle = WinHttpOpenRequest(connection.handle, method, path, nullptr, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!request.handle) {
        reply.error = "WinHttpOpenRequest failed";
        return reply;
    }
    std::wstring headers = L"Content-Type: application/json\r\n";
    if (!key.empty()) {
        const std::wstring wide_key = widen(key);
        headers += L"Authorization: Bearer " + wide_key + L"\r\n";
        headers += L"x-api-key: " + wide_key + L"\r\n";
    }
    LPVOID data = payload.empty() ? WINHTTP_NO_REQUEST_DATA : static_cast<LPVOID>(const_cast<char*>(payload.data()));
    const BOOL sent = WinHttpSendRequest(request.handle, headers.c_str(), static_cast<DWORD>(-1), data,
                                         static_cast<DWORD>(payload.size()), static_cast<DWORD>(payload.size()), 0);
    if (!sent || !WinHttpReceiveResponse(request.handle, nullptr)) {
        reply.error = "the agent server did not answer";
        return reply;
    }
    DWORD status = 0;
    DWORD status_size = sizeof(status);
    WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &status_size, WINHTTP_NO_HEADER_INDEX);
    reply.status = static_cast<int>(status);
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.handle, &available) || available == 0) break;
        std::string chunk(available, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request.handle, chunk.data(), available, &read) || read == 0) break;
        reply.body.append(chunk.data(), read);
        if (reply.body.size() > 2u * 1024u * 1024u) break;
    }
    return reply;
}

#else

Reply exchange(const Endpoint& endpoint, const wchar_t* method, const wchar_t* path, const std::string& payload,
               const std::string& key, int timeout_ms) {
    Reply reply;
    std::string method_utf;
    std::string path_utf;
    for (const wchar_t* cursor = method; *cursor; ++cursor) method_utf.push_back(static_cast<char>(*cursor));
    for (const wchar_t* cursor = path; *cursor; ++cursor) path_utf.push_back(static_cast<char>(*cursor));
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* resolved = nullptr;
    if (getaddrinfo(endpoint.host.c_str(), std::to_string(endpoint.port).c_str(), &hints, &resolved) != 0 || !resolved) {
        reply.error = "cannot resolve the agent server";
        return reply;
    }
    int fd = -1;
    for (addrinfo* item = resolved; item; item = item->ai_next) {
        fd = socket(item->ai_family, item->ai_socktype, item->ai_protocol);
        if (fd < 0) continue;
        timeval budget{};
        budget.tv_sec = timeout_ms / 1000;
        budget.tv_usec = (timeout_ms % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &budget, sizeof(budget));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &budget, sizeof(budget));
        if (connect(fd, item->ai_addr, item->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(resolved);
    if (fd < 0) {
        reply.error = "cannot connect to the agent server";
        return reply;
    }
    std::ostringstream request;
    request << method_utf << " " << path_utf << " HTTP/1.1\r\nHost: " << endpoint.host << ":" << endpoint.port
            << "\r\nConnection: close\r\nContent-Type: application/json\r\n";
    if (!key.empty()) request << "Authorization: Bearer " << key << "\r\n" << "x-api-key: " << key << "\r\n";
    request << "Content-Length: " << payload.size() << "\r\n\r\n" << payload;
    const std::string bytes = request.str();
    std::size_t sent = 0;
    while (sent < bytes.size()) {
        const ssize_t wrote = send(fd, bytes.data() + sent, bytes.size() - sent, 0);
        if (wrote <= 0) {
            close(fd);
            reply.error = "the agent server did not answer";
            return reply;
        }
        sent += static_cast<std::size_t>(wrote);
    }
    std::string raw;
    char buffer[4096];
    while (raw.size() < 2u * 1024u * 1024u) {
        const ssize_t got = recv(fd, buffer, sizeof(buffer), 0);
        if (got <= 0) break;
        raw.append(buffer, static_cast<std::size_t>(got));
    }
    close(fd);
    const auto split = raw.find("\r\n\r\n");
    if (split == std::string::npos || raw.size() < 12) {
        reply.error = "the agent server returned an incomplete response";
        return reply;
    }
    const auto code = raw.find(' ');
    if (code != std::string::npos) reply.status = std::atoi(raw.c_str() + code + 1);
    reply.body = raw.substr(split + 4);
    return reply;
}

#endif

bool ready(const Endpoint& endpoint) {
    const Reply reply = exchange(endpoint, L"GET", L"/ready", {}, {}, 1500);
    if (reply.status != 200) return false;
    const nlohmann::json body = media::json::try_parse(reply.body);
    if (!media::json::parse_ok(body) || !body.is_object()) return true;
    if (body.contains("ready") && body["ready"].is_boolean() && !body["ready"].get<bool>()) return false;
    return true;
}

std::string session_id() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return "pm-lang-" + std::to_string(now);
}

} // namespace

Completion complete_text(const pm::lang::Prepared& prepared, int timeout_ms) {
    Completion completion;
    const std::string url = env_or("PM_LANG_TANIT_URL", "http://127.0.0.1:8097");
    const std::string key = env_or("PM_LANG_TANIT_KEY", "pm-lang-local");
    Endpoint endpoint;
    std::string error;
    if (!parse_endpoint(url, endpoint, error)) {
        completion.code = "backend";
        completion.message = error;
        return completion;
    }
    if (!ready(endpoint)) {
        if (!endpoint.loopback) {
            completion.code = "backend";
            completion.message = "agent server is not ready at " + url;
            return completion;
        }
        std::vector<std::string> args = prepared.args;
        args.push_back("--host");
        args.push_back(endpoint.host == "localhost" || endpoint.host == "::1" ? "127.0.0.1" : endpoint.host);
        args.push_back("--port");
        args.push_back(std::to_string(endpoint.port));
        if (!key.empty()) {
            args.push_back("--serve-api-key");
            args.push_back(key);
        }
        const auto log_path = std::filesystem::temp_directory_path() / ("pm-lang-tanit-" + std::to_string(endpoint.port) + ".log");
        const std::string spawned = spawn_detached(prepared.executable, args, log_path.string());
        if (!spawned.empty()) {
            completion.code = "spawn";
            completion.message = spawned;
            return completion;
        }
        const int budget = timeout_ms > 60000 ? 60000 : timeout_ms;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(budget);
        while (std::chrono::steady_clock::now() < deadline) {
            if (ready(endpoint)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        if (!ready(endpoint)) {
            const std::string tail = read_tail(log_path);
            completion.code = "backend";
            completion.message = "agent server did not become ready at " + url + (tail.empty() ? "" : ": " + tail);
            return completion;
        }
    }
    nlohmann::json body = prepared.request;
    body["stream"] = false;
    body["tanit"] = {{"session_id", session_id()}};
    const Reply reply = exchange(endpoint, L"POST", L"/v1/chat/completions", body.dump(), key, timeout_ms);
    if (!reply.error.empty()) {
        completion.code = "backend";
        completion.message = reply.error;
        return completion;
    }
    const nlohmann::json parsed = media::json::try_parse(reply.body);
    if (reply.status < 200 || reply.status >= 300 || !media::json::parse_ok(parsed)) {
        completion.code = "backend";
        completion.message = media::json::parse_ok(parsed) ? error_message(parsed, reply.status)
                                                           : ("chat completions HTTP " + std::to_string(reply.status));
        return completion;
    }
    completion.text = message_content(parsed);
    if (completion.text.empty()) {
        completion.code = "backend";
        completion.message = "the agent server returned an empty reply";
        return completion;
    }
    completion.ok = true;
    return completion;
}

} // namespace pm::lang::cli
