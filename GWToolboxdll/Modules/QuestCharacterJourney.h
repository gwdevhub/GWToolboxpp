#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace QuestProgress {

struct TitleStateRecord {
    uint32_t title_id = 0;
    uint32_t tier_index = 0;
    uint32_t current_points = 0;
    std::string last_observed_at;

    friend bool operator==(const TitleStateRecord& a, const TitleStateRecord& b)
    {
        return a.title_id == b.title_id
            && a.tier_index == b.tier_index
            && a.current_points == b.current_points
            && a.last_observed_at == b.last_observed_at;
    }
};

struct JourneyEventRecord {
    std::string kind;
    std::string subject_key;
    std::string observed_at;
    uint32_t title_id = 0;
    uint32_t tier_index = 0;
    uint32_t level = 0;
    uint32_t map_id = 0;
    uint32_t skill_id = 0;
    uint32_t hero_id = 0;
    uint32_t profession_id = 0;
    uint32_t percent = 0;
    uint32_t amount = 0;
};

struct TitleSnapshotInput {
    uint32_t title_id = 0;
    uint32_t tier_index = 0;
    uint32_t current_points = 0;
};

struct HomSnapshotRecord {
    std::string hom_code;
    std::string observed_at;
    uint32_t resilience_points = 0;
    uint32_t fellowship_points = 0;
    uint32_t honor_points = 0;
    uint32_t valor_points = 0;
    uint32_t devotion_points = 0;
    std::vector<uint8_t> resilience_dedicated;
    std::vector<uint8_t> fellowship_dedicated;
    std::vector<uint8_t> honor_dedicated;
    std::vector<uint8_t> valor_dedicated;
    std::vector<uint32_t> devotion_counts;

    friend bool operator==(const HomSnapshotRecord& a, const HomSnapshotRecord& b)
    {
        return a.hom_code == b.hom_code
            && a.resilience_points == b.resilience_points
            && a.fellowship_points == b.fellowship_points
            && a.honor_points == b.honor_points
            && a.valor_points == b.valor_points
            && a.devotion_points == b.devotion_points
            && a.resilience_dedicated == b.resilience_dedicated
            && a.fellowship_dedicated == b.fellowship_dedicated
            && a.honor_dedicated == b.honor_dedicated
            && a.valor_dedicated == b.valor_dedicated
            && a.devotion_counts == b.devotion_counts;
    }
};

struct FactionTotalsRecord {
    uint32_t kurzick = 0;
    uint32_t luxon = 0;
    uint32_t balthazar = 0;
    uint32_t imperial = 0;

    friend bool operator==(const FactionTotalsRecord& a, const FactionTotalsRecord& b)
    {
        return a.kurzick == b.kurzick
            && a.luxon == b.luxon
            && a.balthazar == b.balthazar
            && a.imperial == b.imperial;
    }
};

template <typename T>
struct RawFamilyObservation {
    bool context_available = false;
    bool sample_usable = false;
    T value{};

    friend bool operator==(const RawFamilyObservation& a, const RawFamilyObservation& b)
    {
        return a.context_available == b.context_available
            && a.sample_usable == b.sample_usable
            && a.value == b.value;
    }
};

using RawIdSetFamilyObservation = RawFamilyObservation<std::vector<uint32_t>>;
using RawFlagFamilyObservation = RawFamilyObservation<bool>;
using RawPercentFamilyObservation = RawFamilyObservation<uint32_t>;
using RawAmountFamilyObservation = RawFamilyObservation<uint32_t>;
using RawFactionFamilyObservation = RawFamilyObservation<FactionTotalsRecord>;

struct RawJourneyFloodObservation {
    std::string observed_at;
    RawIdSetFamilyObservation maps;
    RawIdSetFamilyObservation character_skills;
    RawIdSetFamilyObservation account_skills;
    RawIdSetFamilyObservation heroes;
    RawIdSetFamilyObservation professions;
    RawFlagFamilyObservation hard_mode;
    RawIdSetFamilyObservation vanquish_areas;
    RawPercentFamilyObservation cartography;
    RawAmountFamilyObservation skill_points;
    RawFactionFamilyObservation factions;

    friend bool operator==(const RawJourneyFloodObservation& a, const RawJourneyFloodObservation& b)
    {
        return a.observed_at == b.observed_at
            && a.maps == b.maps
            && a.character_skills == b.character_skills
            && a.account_skills == b.account_skills
            && a.heroes == b.heroes
            && a.professions == b.professions
            && a.hard_mode == b.hard_mode
            && a.vanquish_areas == b.vanquish_areas
            && a.cartography == b.cartography
            && a.skill_points == b.skill_points
            && a.factions == b.factions;
    }
};

struct JourneySnapshotResult {
    std::map<uint32_t, TitleStateRecord> titles;
    std::optional<uint32_t> level;
    std::optional<uint32_t> observed_map_id;
    std::optional<uint32_t> experience_total;
    std::optional<uint32_t> skill_points_earned;
    std::optional<FactionTotalsRecord> faction_totals;
    std::vector<JourneyEventRecord> new_events;
    RawJourneyFloodObservation raw_flood;
    bool identity_captured = false;
    std::string account_key;
    std::string character_key;
};

enum class JourneyUnlockIdKind : uint8_t {
    Map,
    Skill,
    Hero,
    Profession,
};

inline constexpr uint32_t kSkillPointThresholdAmounts[] = {1, 10, 25, 50, 100};

std::string BuildTitleSubjectKey(uint32_t title_id);
std::string BuildLevelSubjectKey(uint32_t level);
std::string BuildMapSubjectKey(uint32_t map_id);
std::string BuildVanquishSubjectKey(uint32_t map_id);
std::string BuildSkillSubjectKey(uint32_t skill_id);
std::string BuildHeroSubjectKey(uint32_t hero_id);
std::string BuildProfessionSubjectKey(uint32_t profession_id);
std::string BuildHardModeSubjectKey();
std::string BuildHomPointsSubjectKey(std::string_view category);
std::string BuildJourneyEventFingerprint(const JourneyEventRecord& event);

JourneySnapshotResult MergeJourneySnapshot(
    const std::map<uint32_t, TitleStateRecord>& previous_titles,
    std::optional<uint32_t> previous_level,
    const std::vector<JourneyEventRecord>& existing_events,
    const std::vector<TitleSnapshotInput>& title_inputs,
    uint32_t current_level,
    std::string_view observed_at_utc);

std::vector<JourneyEventRecord> BuildMapEnterEvents(
    std::optional<uint32_t> previous_map_id,
    uint32_t current_map_id,
    const std::vector<JourneyEventRecord>& existing_events,
    std::string_view observed_at_utc);

std::vector<JourneyEventRecord> BuildVanquishAreaEvents(
    const std::map<uint32_t, bool>& previous_vanquished,
    const std::vector<uint32_t>& currently_vanquished_map_ids,
    const std::vector<JourneyEventRecord>& existing_events,
    std::string_view observed_at_utc);

std::vector<JourneyEventRecord> BuildNewlySeenIdEvents(
    std::string_view kind,
    JourneyUnlockIdKind id_kind,
    const std::map<uint32_t, bool>& previous_seen,
    const std::vector<uint32_t>& current_ids,
    const std::vector<JourneyEventRecord>& existing_events,
    std::string_view observed_at_utc);

std::vector<JourneyEventRecord> BuildHardModeUnlockEvents(
    bool previously_unlocked_or_recorded,
    bool currently_unlocked,
    const std::vector<JourneyEventRecord>& existing_events,
    std::string_view observed_at_utc);

void CanonicalizeSortedUniqueIds(std::vector<uint32_t>& ids);

void NormalizeRawIdSetFamilyObservation(RawIdSetFamilyObservation& family);
void NormalizeRawFlagFamilyObservation(RawFlagFamilyObservation& family);
void NormalizeRawPercentFamilyObservation(RawPercentFamilyObservation& family);
void NormalizeRawAmountFamilyObservation(RawAmountFamilyObservation& family);
void NormalizeRawFactionFamilyObservation(RawFactionFamilyObservation& family);
void NormalizeRawJourneyFloodObservation(RawJourneyFloodObservation& observation);

RawIdSetFamilyObservation MakeRawIdSetFamilyObservation(
    bool context_available,
    bool sample_usable,
    std::vector<uint32_t> ids);
RawFlagFamilyObservation MakeRawFlagFamilyObservation(
    bool context_available,
    bool sample_usable,
    bool value);
RawPercentFamilyObservation MakeRawPercentFamilyObservation(
    bool context_available,
    bool sample_usable,
    uint32_t percent);
RawAmountFamilyObservation MakeRawAmountFamilyObservation(
    bool context_available,
    bool sample_usable,
    uint32_t amount);
RawFactionFamilyObservation MakeRawFactionFamilyObservation(
    bool context_available,
    bool sample_usable,
    FactionTotalsRecord totals);

bool IsGwcaArrayStructurallyValid(const void* buffer, size_t size, size_t capacity);

bool IsCartographyBufferUsable(
    const uint32_t* bits,
    size_t dword_count,
    size_t capacity,
    uint32_t width,
    uint32_t height);

bool IsBitsetStorageUsable(
    const uint32_t* words,
    size_t word_count,
    size_t capacity,
    bool allow_empty = false);
bool IsListStorageUsable(const void* buffer, size_t element_count);

RawIdSetFamilyObservation AssembleRawIdSetBitsetObservation(
    bool context_available,
    const uint32_t* words,
    size_t word_count,
    size_t capacity,
    bool allow_empty = false);

RawIdSetFamilyObservation AssembleRawIdSetListObservation(
    bool context_available,
    bool storage_usable,
    std::vector<uint32_t> ids);

uint32_t ComputeCartographyCoveragePercent(
    const uint32_t* bits,
    size_t dword_count,
    size_t capacity,
    uint32_t width,
    uint32_t height);

std::vector<JourneyEventRecord> BuildCartographyThresholdEvents(
    uint32_t previous_max_percent,
    uint32_t current_percent,
    uint32_t current_map_id,
    const std::vector<JourneyEventRecord>& existing_events,
    std::string_view observed_at_utc);

std::vector<JourneyEventRecord> BuildTimedMapClearEvents(
    std::string_view kind,
    uint32_t map_id,
    const std::vector<JourneyEventRecord>& existing_events,
    std::string_view observed_at_utc);

std::vector<JourneyEventRecord> BuildAbsoluteThresholdEvents(
    std::string_view kind,
    std::string_view subject_prefix,
    uint32_t previous_max_amount,
    uint32_t current_amount,
    const std::vector<uint32_t>& thresholds,
    const std::vector<JourneyEventRecord>& existing_events,
    std::string_view observed_at_utc);

std::vector<JourneyEventRecord> BuildHomPointsEvents(
    const std::optional<HomSnapshotRecord>& previous,
    const HomSnapshotRecord& current,
    const std::vector<JourneyEventRecord>& existing_events,
    std::string_view observed_at_utc);

uint32_t MaxCartographyPercentFromEvents(const std::vector<JourneyEventRecord>& events);

uint32_t MaxAmountFromJourneyEvents(
    const std::vector<JourneyEventRecord>& events,
    std::string_view kind,
    std::string_view subject_prefix);

std::map<uint32_t, bool> PriorIdsFromJourneyEvents(
    const std::vector<JourneyEventRecord>& events,
    std::string_view kind);

bool HasJourneyKind(const std::vector<JourneyEventRecord>& events, std::string_view kind);

void AppendUniqueJourneyEvents(
    std::vector<JourneyEventRecord>& into,
    const std::vector<JourneyEventRecord>& incoming);

void AppendJourneyEventsAddedSince(
    std::vector<JourneyEventRecord>& into,
    const std::vector<JourneyEventRecord>& before,
    const std::vector<JourneyEventRecord>& after);

} // namespace QuestProgress
