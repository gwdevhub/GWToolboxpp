#include "Installation.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "DllVersion.h"
#include "PathText.h"

namespace fs = std::filesystem;

namespace {

bool localDllOnly = false;

}

void SetLocalDllOnly(const bool enabled)
{
    localDllOnly = enabled;
}

fs::path FindInstalledDll()
{
    std::error_code ec;
    const fs::path local = LocalDllPath();
    if (localDllOnly) {
        return fs::is_regular_file(local, ec) ? local : fs::path{};
    }
    if (const auto saved = savedDllPath(); saved && fs::is_regular_file(*saved, ec)) {
        return *saved;
    }
    const fs::path candidates[] = {DefaultDllPath(), local};
    for (const fs::path& candidate : candidates) {
        if (!fs::is_regular_file(candidate, ec)) {
            continue;
        }
        // A settings file that can't be written must not hide the DLL.
        try {
            RecordInstalledDll(candidate);
        }
        catch (const std::exception&) {
        }
        return candidate;
    }
    return {};
}

fs::path SuggestedInstallDirectory()
{
    return DefaultDllPath().parent_path();
}

bool PrepareInstallDirectory(const fs::path& directory, std::string& error)
{
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec || !fs::is_directory(directory, ec)) {
        error = "The folder " + PathText(directory) + " couldn't be created.";
        return false;
    }
    const fs::path probe = directory / ".gwtoolbox-write-test";
    std::ofstream(probe) << "";
    const bool writable = fs::exists(probe, ec);
    fs::remove(probe, ec);
    if (!writable) {
        error = "The folder " + PathText(directory) + " isn't writable.";
        return false;
    }
    return true;
}

bool UseDll(const fs::path& dll, std::string& error)
{
    std::error_code ec;
    if (dll.extension() != ".dll" || !fs::is_regular_file(dll, ec)) {
        error = "Choose a GWToolboxdll.dll file.";
        return false;
    }
    if (!IsWin32DllFile(dll, error)) {
        return false;
    }
    try {
        RecordInstalledDll(dll);
    }
    catch (const std::exception& recording) {
        error = std::string("GWToolbox couldn't record the DLL's location. ") + recording.what();
        return false;
    }
    return true;
}
