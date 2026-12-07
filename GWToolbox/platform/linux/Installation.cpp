#include "Installation.h"

#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>

#include "Command.h"
#include "DllDownload.h"
#include "Download.h"
#include "LauncherPaths.h"
#include "LauncherSettings.h"
#include "Messages.h"
#include "Sha256.h"

namespace fs = std::filesystem;

namespace {

constexpr auto kCheckTimeout = std::chrono::seconds(60);
constexpr auto kReleasesUrl = "https://api.github.com/repos/gwdevhub/GWToolboxpp/releases?per_page=30";

}

fs::path launcherSettingsFile()
{
    return launcherDirectory() / "GWToolbox.json";
}

fs::path LocalDllPath()
{
    return launcherDirectory() / "GWToolboxdll.dll";
}

fs::path DefaultDllPath()
{
    return launcherDirectory() / "GWToolboxdll.dll";
}

bool FetchDllRelease(DllRelease& release, std::string& error)
{
    const auto listing = runCommand({"curl", "-fsSL", "-H", "Accept: application/vnd.github+json", "-H", "User-Agent: GWToolbox", kReleasesUrl},
                                    currentEnvironment(), kCheckTimeout, true);
    if (listing.exit_code != 0) {
        error = commandFailure("The GWToolbox release list couldn't be downloaded", listing);
        return false;
    }
    return DllReleaseFromListing(listing.text, release, error);
}

bool DownloadDllFile(const DllRelease& release, const fs::path& directory, const std::function<void(int)>& progress, std::string& error)
{
    if (release.sha256.empty()) {
        error = "GitHub did not provide a checksum for GWToolboxdll.dll.";
        return false;
    }

    const fs::path target = directory / "GWToolboxdll.dll";
    const fs::path partial = fs::path(target.string() + ".part");

    const CommandOutput download = downloadWithProgress(release.url, partial, release.size, progress);

    std::error_code ec;
    if (download.exit_code != 0) {
        fs::remove(partial, ec);
        error = commandFailure("GWToolboxdll.dll couldn't be downloaded", download);
        return false;
    }
    if (Sha256OfFile(partial) != release.sha256) {
        fs::remove(partial, ec);
        error = "GWToolboxdll.dll's checksum didn't match the release, so it wasn't installed.";
        return false;
    }
    fs::rename(partial, target, ec);
    if (ec) {
        fs::remove(partial, ec);
        error = "GWToolboxdll.dll couldn't be saved to " + target.string() + ": " + ec.message();
        return false;
    }
    try {
        RecordInstalledDll(target);
    }
    catch (const std::exception& recording) {
        error = std::string("GWToolboxdll.dll was installed, but GWToolbox couldn't record its location. ") + recording.what();
        return false;
    }
    return true;
}

