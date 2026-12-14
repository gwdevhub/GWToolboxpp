#pragma once

#include <Modules/CharacterArchiveService.h>
#include <Modules/QuestCharacterJourney.h>
#include <Modules/QuestProgressJsonCodec.h>
#include <Modules/QuestProgressService.h>

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace QuestProgress::Archive {

struct ArchiveEvidenceObservation {
    uint32_t game_quest_id = 0;
    std::string evidence_kind;
    std::string observed_at;
};

struct ArchiveMilestoneHint {
    std::string kind;
    uint32_t map_id = 0;
    std::string observed_at;
};

[[nodiscard]] std::string BuildRawFloodPayloadJson(const RawJourneyFloodObservation& flood);
[[nodiscard]] std::string BuildQuestSnapshotPayloadJson(const QuestSnapshot& snap);
[[nodiscard]] std::string BuildMissionPayloadJson(const std::map<uint32_t, MissionRecord>& missions);
[[nodiscard]] std::string BuildHomPayloadJson(const HomSnapshotRecord& hom);
[[nodiscard]] std::string BuildJourneyFieldsPayloadJson(const JourneySnapshotResult& journey);
[[nodiscard]] std::string BuildJourneyEventPayloadJson(const JourneyEventRecord& ev);
[[nodiscard]] std::string BuildEvidencePayloadJson(const ArchiveEvidenceObservation& evidence);
[[nodiscard]] std::string BuildMilestoneHintPayloadJson(const ArchiveMilestoneHint& hint);

void IngestOwnedObservations(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::string_view observed_at,
    const QuestSnapshot* quest_snap,
    const std::map<uint32_t, MissionRecord>* missions,
    const JourneySnapshotResult* journey,
    const HomSnapshotRecord* hom,
    const std::vector<ArchiveEvidenceObservation>* evidence,
    const std::vector<ArchiveMilestoneHint>* hints,
    bool force_baselines);

}
