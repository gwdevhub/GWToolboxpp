#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// path::string() is in the ANSI code page on Windows; the launcher's pages and JSON need UTF-8.
inline std::string PathText(const std::filesystem::path& path)
{
    const std::u8string utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}

inline std::filesystem::path PathFromText(const std::string_view utf8)
{
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}
