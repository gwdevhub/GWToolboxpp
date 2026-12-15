#include "stdafx.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <tuple>

#include <GWCA/Managers/SkillbarMgr.h>

#include <Logger.h>
#include <Modules/Resources.h>
#include <Utils/Json.h>
#include <Windows/Playbooks/PlaybookFile.h>
#include <Utils/TextUtils.h>

namespace {
    constexpr auto format_name = "gwtoolbox.playbook";
    constexpr uint32_t format_version = 1;
    constexpr SizeOptimisedJson json_opts{{.error_on_unknown_keys = false}};
    constexpr SizeOptimisedJson pretty_json_opts{{.error_on_unknown_keys = false, .prettify = true}};
    constexpr std::array profession_names = {
        "Warrior", "Ranger", "Monk", "Necromancer", "Mesmer", "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish",
    };

    GW::Constants::Profession ProfessionByName(const std::string& name)
    {
        const auto found = std::ranges::find(profession_names, name);
        if (found == profession_names.end()) return GW::Constants::Profession::None;
        return static_cast<GW::Constants::Profession>(found - profession_names.begin() + 1);
    }

    void ConvertLegacyProfessionNames(glz::generic& document)
    {
        if (!document.is_object()) return;
        auto& fields = document.get_object();
        const auto found = fields.find("professions");
        if (found == fields.end() || !found->second.is_array()) return;
        for (auto& entry : found->second.get_array()) {
            if (!entry.is_string()) continue;
            entry = static_cast<double>(std::to_underlying(ProfessionByName(entry.get_string())));
        }
    }

    uint32_t save_count = 0;
    std::optional<uint32_t> library_version;
    std::vector<PlaybookFile::Entry> library;

    bool ParsePlaybook(const std::string& text, PlaybookFile::Playbook& out, std::string& error)
    {
        glz::generic document;
        if (const auto ec = glz::read<json_opts>(document, text); ec) {
            error = glz::format_error(ec, text);
            return false;
        }
        ConvertLegacyProfessionNames(document);
        std::string converted;
        if (const auto ec = glz::write<json_opts>(document, converted); ec) {
            error = glz::format_error(ec, converted);
            return false;
        }
        PlaybookFile::Playbook parsed;
        if (const auto ec = glz::read<json_opts>(parsed, converted); ec) {
            error = glz::format_error(ec, converted);
            return false;
        }
        if (parsed.format != format_name || parsed.version != format_version) {
            error = "Not a playbook file this version understands";
            return false;
        }
        if (parsed.map_id == 0) {
            error = "Playbook has no map_id";
            return false;
        }
        if (parsed.min_team_size < 1 || parsed.max_team_size > PlaybookFile::max_team_players || parsed.min_team_size > parsed.max_team_size) {
            error = "Playbook team size must be between 1 and 12, with the minimum not above the maximum";
            return false;
        }
        out = std::move(parsed);
        return true;
    }

    std::string ReadWholeFile(const std::filesystem::path& path, bool& ok)
    {
        std::ifstream in(path, std::ios::binary);
        ok = static_cast<bool>(in);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }

    bool WritePlaybook(const std::filesystem::path& path, const PlaybookFile::Playbook& playbook, std::string& error)
    {
        const auto text = glz::write<pretty_json_opts>(playbook);
        if (!text) {
            error = glz::format_error(text.error());
            return false;
        }
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "Could not open " + TextUtils::WStringToString(path.filename().wstring()) + " for writing";
            return false;
        }
        out << *text;
        if (!out) {
            error = "Could not write " + TextUtils::WStringToString(path.filename().wstring());
            return false;
        }
        return true;
    }
}

namespace PlaybookFile {
    std::filesystem::path FolderPath()
    {
        const auto folder = Resources::GetSettingsFolderPath() / L"playbook";
        Resources::EnsureFolderExists(folder);
        return folder;
    }

    std::vector<std::string> ListFiles()
    {
        std::vector<std::string> files;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(FolderPath(), ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == L".json") {
                files.push_back(TextUtils::WStringToString(entry.path().filename().wstring()));
            }
        }
        std::ranges::sort(files);
        return files;
    }

    uint32_t Revision()
    {
        return save_count;
    }

    bool Load(const std::string& file_name, Playbook& out, std::string& error)
    {
        bool ok = false;
        const auto text = ReadWholeFile(FolderPath() / TextUtils::StringToWString(file_name), ok);
        if (!ok) {
            error = "Could not open " + file_name;
            return false;
        }
        return ParsePlaybook(text, out, error);
    }

    bool Save(const std::string& file_name, const Playbook& playbook, std::string& error)
    {
        if (!WritePlaybook(FolderPath() / TextUtils::StringToWString(file_name), playbook, error)) {
            return false;
        }
        save_count++;
        return true;
    }

    std::string FileStemFor(const std::string& title)
    {
        std::string stem = title;
        for (auto& c : stem) {
            if (std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos) c = '-';
        }
        const auto first = stem.find_first_not_of(' ');
        if (first == std::string::npos) return {};
        return stem.substr(first, stem.find_last_not_of(' ') - first + 1);
    }

    std::string TitleProblem(const std::string& title, const std::string& own_file_name)
    {
        const auto stem = FileStemFor(title);
        if (stem.empty()) return "Give the playbook a title";
        const auto key = TextUtils::ToLower(stem);
        for (const auto& entry : Library()) {
            if (entry.file_name == own_file_name) continue;
            if (TextUtils::ToLower(FileStemFor(entry.playbook.title)) == key) return "Another playbook is already called " + stem;
        }
        const auto file_name = stem + ".json";
        if (file_name != own_file_name && std::filesystem::exists(FolderPath() / TextUtils::StringToWString(file_name))) {
            return "A file called " + file_name + " already exists";
        }
        return {};
    }

    Playbook NewPlaybook(const uint32_t map_id)
    {
        Playbook playbook;
        playbook.format = format_name;
        playbook.version = format_version;
        playbook.order = static_cast<uint32_t>(Library().size());
        playbook.map_id = map_id;
        playbook.title = "New playbook";
        for (int n = 2; !TitleProblem(playbook.title, {}).empty(); n++) {
            playbook.title = "New playbook (" + std::to_string(n) + ")";
        }
        return playbook;
    }

    bool Rename(const std::string& file_name, const std::string& new_stem, std::string& new_name, std::string& error)
    {
        if (new_stem.find_first_not_of(' ') == std::string::npos || new_stem.find_first_of("\\/:*?\"<>|") != std::string::npos) {
            error = "A playbook name cannot be empty or contain \\ / : * ? \" < > |";
            return false;
        }
        new_name = new_stem + ".json";
        if (new_name == file_name) return true;

        const auto folder = FolderPath();
        if (std::filesystem::exists(folder / TextUtils::StringToWString(new_name))) {
            error = "A playbook named " + new_stem + " already exists";
            return false;
        }
        std::error_code ec;
        std::filesystem::rename(folder / TextUtils::StringToWString(file_name), folder / TextUtils::StringToWString(new_name), ec);
        if (ec) {
            error = "Could not rename " + file_name;
            return false;
        }
        save_count++;
        return true;
    }

    bool Delete(const std::string& file_name, std::string& error)
    {
        std::error_code ec;
        std::filesystem::remove(FolderPath() / TextUtils::StringToWString(file_name), ec);
        if (ec) {
            error = "Could not delete " + file_name;
            return false;
        }
        save_count++;
        return true;
    }

    void Reload()
    {
        save_count++;
    }

    const std::vector<Entry>& Library()
    {
        if (library_version == save_count) return library;
        library.clear();
        for (const auto& file_name : ListFiles()) {
            Playbook playbook;
            std::string error;
            if (!Load(file_name, playbook, error)) {
                Log::Error("Playbook %s: %s", file_name.c_str(), error.c_str());
                continue;
            }
            library.push_back({file_name, std::move(playbook)});
        }
        std::ranges::sort(library, [](const Entry& a, const Entry& b) {
            return std::tie(a.playbook.order, a.file_name) < std::tie(b.playbook.order, b.file_name);
        });
        library_version = save_count;
        return library;
    }

}
