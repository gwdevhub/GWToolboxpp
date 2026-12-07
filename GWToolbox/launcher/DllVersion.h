#pragma once

#include <filesystem>
#include <string>

std::string PeFileVersion(const std::filesystem::path& file);
bool IsWin32DllFile(const std::filesystem::path& file, std::string& error);
