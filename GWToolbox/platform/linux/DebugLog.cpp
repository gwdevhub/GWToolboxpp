#include "DebugLog.h"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <system_error>

namespace fs = std::filesystem;

namespace {

constexpr std::uintmax_t max_log_bytes = 1024 * 1024;

std::mutex log_mutex;

fs::path stateDirectory()
{
    if (const char* state = std::getenv("XDG_STATE_HOME"); state && *state) {
        return fs::path(state) / "GWToolbox";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return fs::path(home) / ".local" / "state" / "GWToolbox";
    }
    return fs::temp_directory_path() / "GWToolbox";
}

void rotateIfLarge(const fs::path& path)
{
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size < max_log_bytes) {
        return;
    }
    fs::path previous = path;
    previous += ".1";
    fs::rename(path, previous, ec);
}

}

fs::path debugLogPath()
{
    return stateDirectory() / "launcher.log";
}

void logLine(const std::string& line)
{
    std::lock_guard lock(log_mutex);
    const fs::path path = debugLogPath();
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    rotateIfLarge(path);

    std::ofstream out(path, std::ios::app);
    if (!out) {
        return;
    }
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    out << std::put_time(std::localtime(&now), "%F %T") << "  " << line << '\n';
}
