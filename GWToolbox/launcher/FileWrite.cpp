#include "FileWrite.h"

#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

#include "PathText.h"

namespace fs = std::filesystem;

void writeFileBytes(const fs::path& path, const std::string_view content)
{
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("The file " + PathText(path) + " couldn't be opened for writing.");
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.close();
        if (!out) {
            throw std::runtime_error("The file " + PathText(path) + " couldn't be written.");
        }
    }

    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec) {
        throw std::runtime_error("The file " + PathText(path) + " couldn't be read back: " + ec.message());
    }
    if (size != content.size()) {
        throw std::runtime_error("The file " + PathText(path) + " was saved with " + std::to_string(size) + " of " +
                                 std::to_string(content.size()) + " bytes.");
    }
}

void replaceFileBytes(const fs::path& path, const std::string_view content)
{
    fs::path partial = path;
    partial += ".part";
    try {
        writeFileBytes(partial, content);
    }
    catch (...) {
        std::error_code ec;
        fs::remove(partial, ec);
        throw;
    }

    std::error_code ec;
    fs::rename(partial, path, ec);
    if (ec) {
        std::error_code cleanup;
        fs::remove(partial, cleanup);
        throw std::runtime_error("The file " + PathText(path) + " couldn't be replaced: " + ec.message());
    }
}
