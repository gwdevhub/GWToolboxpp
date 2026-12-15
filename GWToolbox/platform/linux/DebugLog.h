#pragma once

#include <filesystem>
#include <string>

std::filesystem::path debugLogPath();
void logLine(const std::string& line);
