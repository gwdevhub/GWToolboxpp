#pragma once

#include <filesystem>
#include <string_view>

void writeFileBytes(const std::filesystem::path& path, std::string_view content);

void replaceFileBytes(const std::filesystem::path& path, std::string_view content);
