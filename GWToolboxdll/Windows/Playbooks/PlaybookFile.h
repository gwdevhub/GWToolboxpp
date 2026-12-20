#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <GWCA/Constants/Constants.h>
#include <GWCA/Constants/Skills.h>

#include <glaze/glaze.hpp>

#include <Color.h>

namespace PlaybookFile {
    inline constexpr uint32_t max_team_players = 12;
    struct Point {
        float x = 0.f;
        float y = 0.f;
    };

    enum class EntryKind {
        instruction,
        line,
        circle,
        polygon
    };

    struct Card {
        std::string name;
        bool enabled = true;
        std::optional<bool> draw;
        EntryKind kind = EntryKind::instruction;
        Point location;
        float radius = GW::Constants::Range::Earshot;
        uint32_t thickness = 5;
        std::vector<Point> points;
        bool filled = false;
        bool direction = false;
        float arrow_size = 0.f;
        float arrow_spacing = 0.f;
        Colors::SettingColor color = 0xFFFFFFFF;
        std::vector<std::string> lines;
    };

    bool IsDrawn(const Card& card);

    struct Playbook {
        std::string format;
        uint32_t version = 0;
        uint32_t order = 0;
        bool enabled = true;
        uint32_t map_id = 0;
        uint32_t min_team_size = 1;
        uint32_t max_team_size = max_team_players;
        std::string title;
        std::string author;
        std::vector<GW::Constants::Profession> professions;
        std::vector<GW::Constants::SkillID> include_skills;
        std::vector<GW::Constants::SkillID> exclude_skills;
        std::vector<Card> cards;
    };

    struct Entry {
        std::string file_name;
        Playbook playbook;
    };

    std::filesystem::path FolderPath();
    uint32_t Revision();
    std::vector<std::string> ListFiles();
    const std::vector<Entry>& Library();
    void Reload();
    bool Load(const std::string& file_name, Playbook& out, std::string& error);
    bool Save(const std::string& file_name, const Playbook& playbook, std::string& error);
    Playbook NewPlaybook(uint32_t map_id);
    std::string FileStemFor(const std::string& title);
    std::string TitleProblem(const std::string& title, const std::string& own_file_name);
    bool Rename(const std::string& file_name, const std::string& new_stem, std::string& new_name, std::string& error);
    bool Delete(const std::string& file_name, std::string& error);
}

template <>
struct glz::meta<PlaybookFile::EntryKind> {
    static constexpr auto value = glz::enumerate(
        "instruction", PlaybookFile::EntryKind::instruction,
        "line", PlaybookFile::EntryKind::line,
        "circle", PlaybookFile::EntryKind::circle,
        "polygon", PlaybookFile::EntryKind::polygon);
};
