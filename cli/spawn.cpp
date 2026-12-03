#include "spawn.hpp"

#include <algorithm>
#include <chrono>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace pm::lang::cli {
namespace {

#if defined(_WIN32)

std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(size > 0 ? size : 0, L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

std::wstring quote_arg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    bool plain = true;
    for (wchar_t c : arg) {
        if (c == L' ' || c == L'\t' || c == L'\n' || c == L'\v' || c == L'"') plain = false;
    }
    if (plain) return arg;
    std::wstring out = L"\"";
    int slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        if (c == L'"') {
            out.append(static_cast<std::size_t>(slashes * 2 + 1), L'\\');
            out.push_back(L'"');
            slashes = 0;
            continue;
        }
        if (slashes) out.append(static_cast<std::size_t>(slashes), L'\\');
        slashes = 0;
        out.push_back(c);
    }
    if (slashes) out.append(static_cast<std::size_t>(slashes * 2), L'\\');
    out.push_back(L'"');
    return out;
}

std::wstring command_line(const std::string& executable, const std::vector<std::string>& args) {
    std::wstring command = quote_arg(widen(executable));
    for (const auto& arg : args) {
        command.push_back(L' ');
        command += quote_arg(widen(arg));
    }
    return command;
}

void drain(HANDLE handle, std::string& sink, std::size_t cap) {
    DWORD available = 0;
    if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr) || available == 0) return;
    std::string chunk(available, '\0');
    DWORD read = 0;
    if (!ReadFile(handle, chunk.data(), available, &read, nullptr) || read == 0) return;
    if (sink.size() < cap) sink.append(chunk.data(), std::min(static_cast<std::size_t>(read), cap - sink.size()));
}

#endif

} // namespace

Spawned capture(const std::string& executable, const std::vector<std::string>& args, const std::string& input,
                int timeout_ms) {
    Spawned spawned;
#if defined(_WIN32)
    SECURITY_ATTRIBUTES shared{};
    shared.nLength = sizeof(shared);
    shared.bInheritHandle = TRUE;
    HANDLE in_read = nullptr;
    HANDLE in_write = nullptr;
    HANDLE out_read = nullptr;
    HANDLE out_write = nullptr;
    HANDLE err_read = nullptr;
    HANDLE err_write = nullptr;
    if (!CreatePipe(&in_read, &in_write, &shared, 0) || !CreatePipe(&out_read, &out_write, &shared, 0) ||
        !CreatePipe(&err_read, &err_write, &shared, 0)) {
        spawned.error = "CreatePipe failed";
        return spawned;
    }
    SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0);

    std::wstring command = command_line(executable, args);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = in_read;
    startup.hStdOutput = out_write;
    startup.hStdError = err_write;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                        &process)) {
        spawned.error = "failed to start " + executable;
        CloseHandle(in_read);
        CloseHandle(in_write);
        CloseHandle(out_read);
        CloseHandle(out_write);
        CloseHandle(err_read);
        CloseHandle(err_write);
        return spawned;
    }
    CloseHandle(in_read);
    CloseHandle(out_write);
    CloseHandle(err_write);
    if (!input.empty()) {
        DWORD written = 0;
        WriteFile(in_write, input.data(), static_cast<DWORD>(input.size()), &written, nullptr);
    }
    CloseHandle(in_write);

    const auto started = std::chrono::steady_clock::now();
    const std::size_t cap = 1024u * 1024u;
    for (;;) {
        drain(out_read, spawned.out, cap);
        drain(err_read, spawned.err, cap);
        const DWORD wait = WaitForSingleObject(process.hProcess, 30);
        if (wait == WAIT_OBJECT_0) break;
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
        if (timeout_ms > 0 && elapsed.count() > timeout_ms) {
            TerminateProcess(process.hProcess, 1);
            spawned.error = "timed out waiting for " + executable;
            break;
        }
    }
    drain(out_read, spawned.out, cap);
    drain(err_read, spawned.err, cap);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    spawned.status = static_cast<int>(code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(out_read);
    CloseHandle(err_read);
    return spawned;
#else
    int in_pipe[2] = {-1, -1};
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0 || pipe(err_pipe) != 0) {
        spawned.error = "pipe failed";
        return spawned;
    }
    const pid_t pid = fork();
    if (pid < 0) {
        spawned.error = "fork failed";
        return spawned;
    }
    if (pid == 0) {
        dup2(in_pipe[0], STDIN_FILENO);
        dup2(out_pipe[1], STDOUT_FILENO);
        dup2(err_pipe[1], STDERR_FILENO);
        close(in_pipe[0]);
        close(in_pipe[1]);
        close(out_pipe[0]);
        close(out_pipe[1]);
        close(err_pipe[0]);
        close(err_pipe[1]);
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(executable.c_str()));
        std::vector<std::string> storage = args;
        for (auto& arg : storage) argv.push_back(arg.data());
        argv.push_back(nullptr);
        execvp(executable.c_str(), argv.data());
        _exit(127);
    }
    close(in_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[1]);
    if (!input.empty()) {
        const char* data = input.data();
        std::size_t left = input.size();
        while (left > 0) {
            const ssize_t wrote = write(in_pipe[1], data, left);
            if (wrote <= 0) break;
            data += wrote;
            left -= static_cast<std::size_t>(wrote);
        }
    }
    close(in_pipe[1]);
    const auto read_all = [](int fd, std::string& sink) {
        char buffer[4096];
        while (sink.size() < 1024u * 1024u) {
            const ssize_t got = read(fd, buffer, sizeof(buffer));
            if (got <= 0) break;
            sink.append(buffer, static_cast<std::size_t>(got));
        }
    };
    read_all(out_pipe[0], spawned.out);
    read_all(err_pipe[0], spawned.err);
    close(out_pipe[0]);
    close(err_pipe[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    spawned.status = WIFEXITED(status) ? WEXITSTATUS(status) : status;
    (void)timeout_ms;
    return spawned;
#endif
}

std::string spawn_detached(const std::string& executable, const std::vector<std::string>& args, const std::string& log_path) {
#if defined(_WIN32)
    SECURITY_ATTRIBUTES shared{};
    shared.nLength = sizeof(shared);
    shared.bInheritHandle = TRUE;
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &shared, OPEN_EXISTING, 0, nullptr);
    HANDLE log = CreateFileW(widen(log_path).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &shared,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nul == INVALID_HANDLE_VALUE || log == INVALID_HANDLE_VALUE) {
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
        return "cannot open the agent server log";
    }
    std::wstring command = command_line(executable, args);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = nul;
    startup.hStdOutput = log;
    startup.hStdError = log;
    PROCESS_INFORMATION process{};
    DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_BREAKAWAY_FROM_JOB;
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &startup, &process)) {
        std::wstring retry = command_line(executable, args);
        flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
        if (!CreateProcessW(nullptr, retry.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &startup, &process)) {
            CloseHandle(nul);
            CloseHandle(log);
            return "failed to start " + executable;
        }
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(nul);
    CloseHandle(log);
    return {};
#else
    const pid_t pid = fork();
    if (pid < 0) return "fork failed";
    if (pid == 0) {
        setsid();
        const int nul = open("/dev/null", O_RDWR);
        const int log = open(log_path.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (nul >= 0) dup2(nul, STDIN_FILENO);
        if (log >= 0) {
            dup2(log, STDOUT_FILENO);
            dup2(log, STDERR_FILENO);
        }
        std::vector<std::string> storage;
        storage.push_back(executable);
        storage.insert(storage.end(), args.begin(), args.end());
        std::vector<char*> argv;
        for (auto& arg : storage) argv.push_back(arg.data());
        argv.push_back(nullptr);
        execvp(storage.front().c_str(), argv.data());
        _exit(127);
    }
    return {};
#endif
}

} // namespace pm::lang::cli
