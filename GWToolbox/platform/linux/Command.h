#pragma once

#include <chrono>
#include <string>
#include <vector>

struct CommandOutput {
    int exit_code = -1;
    bool timed_out = false;
    std::string text;
    std::string errors;
};

CommandOutput runCommand(const std::vector<std::string>& argv, const std::vector<std::string>& environment, std::chrono::seconds timeout, bool captureErrors = false);
std::vector<std::string> currentEnvironment();
std::string commandFailure(const std::string& what, const CommandOutput& output, bool last_line = false);
