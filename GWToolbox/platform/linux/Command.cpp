#include "Command.h"

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

std::vector<std::string> currentEnvironment()
{
    std::vector<std::string> entries;
    for (char** entry = environ; *entry != nullptr; ++entry) {
        entries.emplace_back(*entry);
    }
    return entries;
}

namespace {

bool readAvailable(const int fd, std::string& text)
{
    char buffer[4096];
    const ssize_t count = read(fd, buffer, sizeof buffer);
    if (count <= 0) {
        return false;
    }
    text.append(buffer, static_cast<size_t>(count));
    return true;
}

}

CommandOutput runCommand(const std::vector<std::string>& argv, const std::vector<std::string>& environment, const std::chrono::seconds timeout, const bool captureErrors)
{
    int output_fds[2];
    if (pipe2(output_fds, O_CLOEXEC) != 0) {
        return {};
    }
    int error_fds[2] = {-1, -1};
    if (captureErrors && pipe2(error_fds, O_CLOEXEC) != 0) {
        close(output_fds[0]);
        close(output_fds[1]);
        return {};
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, output_fds[1], 1);
    if (captureErrors) {
        posix_spawn_file_actions_adddup2(&actions, error_fds[1], 2);
    }
    else {
        posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    }

    std::vector<char*> args;
    for (const std::string& arg : argv) {
        args.push_back(const_cast<char*>(arg.c_str()));
    }
    args.push_back(nullptr);
    std::vector<char*> envp;
    for (const std::string& entry : environment) {
        envp.push_back(const_cast<char*>(entry.c_str()));
    }
    envp.push_back(nullptr);

    pid_t pid = 0;
    const int spawned = posix_spawnp(&pid, argv[0].c_str(), &actions, nullptr, args.data(), envp.data());
    posix_spawn_file_actions_destroy(&actions);
    close(output_fds[1]);
    if (captureErrors) {
        close(error_fds[1]);
    }
    if (spawned != 0) {
        close(output_fds[0]);
        if (captureErrors) {
            close(error_fds[0]);
        }
        return {};
    }

    CommandOutput output;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    bool timed_out = false;
    bool output_open = true;
    bool errors_open = captureErrors;
    while (output_open || errors_open) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (remaining.count() <= 0) {
            timed_out = true;
            break;
        }
        // poll ignores negative descriptors, which takes a finished pipe out of the wait.
        pollfd watch[2] = {{output_open ? output_fds[0] : -1, POLLIN, 0}, {errors_open ? error_fds[0] : -1, POLLIN, 0}};
        if (poll(watch, 2, static_cast<int>(remaining.count())) <= 0) {
            continue;
        }
        if (output_open && watch[0].revents != 0) {
            output_open = readAvailable(output_fds[0], output.text);
        }
        if (errors_open && watch[1].revents != 0) {
            errors_open = readAvailable(error_fds[0], output.errors);
        }
    }
    close(output_fds[0]);
    if (captureErrors) {
        close(error_fds[0]);
    }

    output.timed_out = timed_out;
    if (timed_out) {
        kill(pid, SIGKILL);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    output.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return output;
}

std::string commandFailure(const std::string& what, const CommandOutput& output, const bool last_line)
{
    std::string detail;
    std::istringstream lines(output.errors);
    for (std::string line; std::getline(lines, line);) {
        if (line.find_first_not_of(" \t\r") == std::string::npos) {
            continue;
        }
        detail = line;
        if (!last_line) {
            break;
        }
    }
    std::string message = what + " (exit " + std::to_string(output.exit_code) + ")";
    if (!detail.empty()) {
        message += ": " + detail;
    }
    return message + ".";
}
