#include <Modules/CharacterArchiveIngest.h>
#include <Modules/CharacterArchiveCodec.h>
#include <Modules/QuestCharacterJourney.h>
#include <Modules/QuestProgressJsonCodec.h>

#include <sstream>

namespace QuestProgress::Archive {
namespace {

void AppendIdArray(std::ostringstream& out, std::string_view key, const std::vector<uint32_t>& ids)
{
    out << "\"" << key << "\":[";
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i) {
            out << ',';
        }
        out << ids[i];
    }
    out << "]";
}

void AppendByteArray(std::ostringstream& out, std::string_view key, const std::vector<uint8_t>& values)
{
    out << "\"" << key << "\":[";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) {
            out << ',';
        }
        out << static_cast<unsigned>(values[i]);
    }
    out << "]";
}

void NoteEnqueue(CharacterArchiveService& archive, const ArchiveEnqueueResult& result,
    std::string_view account_uuid, std::string_view character_uuid, std::string_view observed_at,
    std::string_view family)
{
    if (result.accepted || result.duplicate_suppressed || result.gap_recorded) {
        return;
    }
    if (result.overflow || result.oversize) {
        return;
    }
    (void)archive.RecordGap(
        "enqueue_rejected",
        std::string(family) + ": " + result.message,
        account_uuid,
        character_uuid,
        observed_at);
}

} // namespace

std::string BuildRawFloodPayloadJson(const RawJourneyFloodObservation& flood)
{
    std::ostringstream out;
    out << "{";
    out << "\"maps\":{";
    out << "\"contextAvailable\":" << (flood.maps.context_available ? "true" : "false") << ',';
    out << "\"sampleUsable\":" << (flood.maps.sample_usable ? "true" : "false") << ',';
    AppendIdArray(out, "value", flood.maps.value);
    out << "}";
    out << ",\"characterSkills\":{";
    out << "\"contextAvailable\":" << (flood.character_skills.context_available ? "true" : "false") << ',';
    out << "\"sampleUsable\":" << (flood.character_skills.sample_usable ? "true" : "false") << ',';
    AppendIdArray(out, "value", flood.character_skills.value);
    out << "}";
    out << ",\"accountSkills\":{";
    out << "\"contextAvailable\":" << (flood.account_skills.context_available ? "true" : "false") << ',';
    out << "\"sampleUsable\":" << (flood.account_skills.sample_usable ? "true" : "false") << ',';
    AppendIdArray(out, "value", flood.account_skills.value);
    out << "}";
    out << ",\"heroes\":{";
    out << "\"contextAvailable\":" << (flood.heroes.context_available ? "true" : "false") << ',';
    out << "\"sampleUsable\":" << (flood.heroes.sample_usable ? "true" : "false") << ',';
    AppendIdArray(out, "value", flood.heroes.value);
    out << "}";
    out << ",\"professions\":{";
    out << "\"contextAvailable\":" << (flood.professions.context_available ? "true" : "false") << ',';
    out << "\"sampleUsable\":" << (flood.professions.sample_usable ? "true" : "false") << ',';
    AppendIdArray(out, "value", flood.professions.value);
    out << "}";
    out << ",\"hardMode\":{"
        << "\"contextAvailable\":" << (flood.hard_mode.context_available ? "true" : "false") << ','
        << "\"sampleUsable\":" << (flood.hard_mode.sample_usable ? "true" : "false") << ','
        << "\"value\":" << (flood.hard_mode.value ? "true" : "false") << "}";
    out << ",\"vanquishAreas\":{";
    out << "\"contextAvailable\":" << (flood.vanquish_areas.context_available ? "true" : "false") << ',';
    out << "\"sampleUsable\":" << (flood.vanquish_areas.sample_usable ? "true" : "false") << ',';
    AppendIdArray(out, "value", flood.vanquish_areas.value);
    out << "}";
    out << ",\"cartography\":{"
        << "\"contextAvailable\":" << (flood.cartography.context_available ? "true" : "false") << ','
        << "\"sampleUsable\":" << (flood.cartography.sample_usable ? "true" : "false") << ','
        << "\"value\":" << flood.cartography.value << ','
        << "\"meaning\":\"uint32_sample_not_full_foggrid\","
        << "\"continent\":\"unknown\""
        << "}";
    out << ",\"skillPoints\":{"
        << "\"contextAvailable\":" << (flood.skill_points.context_available ? "true" : "false") << ','
        << "\"sampleUsable\":" << (flood.skill_points.sample_usable ? "true" : "false") << ','
        << "\"value\":" << flood.skill_points.value << "}";
    out << ",\"factions\":{"
        << "\"contextAvailable\":" << (flood.factions.context_available ? "true" : "false") << ','
        << "\"sampleUsable\":" << (flood.factions.sample_usable ? "true" : "false") << ','
        << "\"kurzick\":" << flood.factions.value.kurzick << ','
        << "\"luxon\":" << flood.factions.value.luxon << ','
        << "\"imperial\":" << flood.factions.value.imperial << ','
        << "\"balthazar\":" << flood.factions.value.balthazar
        << "}";
    out << "}";
    return out.str();
}

std::string BuildQuestSnapshotPayloadJson(const QuestSnapshot& snap)
{
    std::ostringstream out;
    out << "{\"revision\":" << snap.revision << ",\"worldReady\":" << (snap.world_ready ? "true" : "false")
        << ",\"loading\":" << (snap.loading ? "true" : "false")
        << ",\"activeQuestId\":" << snap.selected_active_quest_id << ",\"quests\":[";
    for (size_t i = 0; i < snap.quests.size(); ++i) {
        const auto& q = snap.quests[i];
        if (i) {
            out << ',';
        }
        out << "{\"id\":" << q.game_quest_id
            << ",\"inLogCompleted\":" << (q.in_log_completed ? "true" : "false")
            << ",\"objectivesMissing\":" << (q.objectives_missing ? "true" : "false")
            << ",\"objectives\":[";
        for (size_t oi = 0; oi < q.objectives.size(); ++oi) {
            const auto& obj = q.objectives[oi];
            if (oi) {
                out << ',';
            }
            out << "{\"index\":" << obj.index
                << ",\"completed\":" << (obj.completed ? "true" : "false")
                << ",\"contentFingerprint\":\"" << EscapeJsonString(obj.content_fingerprint) << "\""
                << ",\"encodedContentUnits\":" << obj.encoded_content.size()
                << ",\"encodedContentHex\":\""
                << EscapeJsonString(::QuestProgress::EncodeContentToLeHex(obj.encoded_content)) << "\"}";
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

std::string BuildMissionPayloadJson(const std::map<uint32_t, MissionRecord>& missions)
{
    std::ostringstream out;
    out << "{\"missions\":[";
    bool first = true;
    for (const auto& [map_id, rec] : missions) {
        if (!first) {
            out << ',';
        }
        first = false;
        out << "{\"mapId\":" << map_id
            << ",\"completedNormal\":" << (rec.completed_normal ? "true" : "false")
            << ",\"completedHard\":" << (rec.completed_hard ? "true" : "false")
            << ",\"bonusNormal\":" << (rec.bonus_normal ? "true" : "false")
            << ",\"bonusHard\":" << (rec.bonus_hard ? "true" : "false") << "}";
    }
    out << "]}";
    return out.str();
}

std::string BuildHomPayloadJson(const HomSnapshotRecord& hom)
{
    std::ostringstream out;
    out << "{\"homCode\":\"" << EscapeJsonString(hom.hom_code) << "\","
        << "\"resiliencePoints\":" << hom.resilience_points << ','
        << "\"fellowshipPoints\":" << hom.fellowship_points << ','
        << "\"honorPoints\":" << hom.honor_points << ','
        << "\"valorPoints\":" << hom.valor_points << ','
        << "\"devotionPoints\":" << hom.devotion_points << ',';
    AppendByteArray(out, "resilienceDedicated", hom.resilience_dedicated);
    out << ',';
    AppendByteArray(out, "fellowshipDedicated", hom.fellowship_dedicated);
    out << ',';
    AppendByteArray(out, "honorDedicated", hom.honor_dedicated);
    out << ',';
    AppendByteArray(out, "valorDedicated", hom.valor_dedicated);
    out << ',';
    AppendIdArray(out, "devotionCounts", hom.devotion_counts);
    out << "}";
    return out.str();
}

std::string BuildJourneyFieldsPayloadJson(const JourneySnapshotResult& journey)
{
    std::ostringstream out;
    out << "{";
    if (journey.level) {
        out << "\"level\":" << *journey.level << ',';
    }
    if (journey.observed_map_id) {
        out << "\"mapId\":" << *journey.observed_map_id << ',';
    }
    if (journey.experience_total) {
        out << "\"experienceTotal\":" << *journey.experience_total << ',';
    }
    if (journey.skill_points_earned) {
        out << "\"skillPointsEarned\":" << *journey.skill_points_earned << ',';
    }
    out << "\"titles\":[";
    bool first_title = true;
    for (const auto& [title_id, title] : journey.titles) {
        if (!first_title) {
            out << ',';
        }
        first_title = false;
        out << "{\"titleId\":" << title_id
            << ",\"tierIndex\":" << title.tier_index
            << ",\"currentPoints\":" << title.current_points
            << ",\"lastObservedAt\":\"" << EscapeJsonString(title.last_observed_at) << "\"}";
    }
    out << "],\"identityCaptured\":" << (journey.identity_captured ? "true" : "false") << "}";
    return out.str();
}

std::string BuildJourneyEventPayloadJson(const JourneyEventRecord& ev)
{
    std::ostringstream out;
    out << "{\"kind\":\"" << EscapeJsonString(ev.kind) << "\","
        << "\"subjectKey\":\"" << EscapeJsonString(ev.subject_key) << "\","
        << "\"observedAt\":\"" << EscapeJsonString(ev.observed_at) << "\","
        << "\"titleId\":" << ev.title_id << ','
        << "\"tierIndex\":" << ev.tier_index << ','
        << "\"level\":" << ev.level << ','
        << "\"mapId\":" << ev.map_id << ','
        << "\"skillId\":" << ev.skill_id << ','
        << "\"heroId\":" << ev.hero_id << ','
        << "\"professionId\":" << ev.profession_id << ','
        << "\"percent\":" << ev.percent << ','
        << "\"amount\":" << ev.amount << ','
        << "\"fingerprint\":\"" << EscapeJsonString(BuildJourneyEventFingerprint(ev)) << "\"}";
    return out.str();
}

std::string BuildEvidencePayloadJson(const ArchiveEvidenceObservation& evidence)
{
    std::ostringstream out;
    out << "{\"gameQuestId\":" << evidence.game_quest_id
        << ",\"evidenceKind\":\"" << EscapeJsonString(evidence.evidence_kind) << "\","
        << "\"observedAt\":\"" << EscapeJsonString(evidence.observed_at) << "\"}";
    return out.str();
}

std::string BuildMilestoneHintPayloadJson(const ArchiveMilestoneHint& hint)
{
    std::ostringstream out;
    out << "{\"kind\":\"" << EscapeJsonString(hint.kind) << "\","
        << "\"mapId\":" << hint.map_id << ','
        << "\"observedAt\":\"" << EscapeJsonString(hint.observed_at) << "\"}";
    return out.str();
}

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
    bool force_baselines)
{
    if (quest_snap) {
        NoteEnqueue(
            archive,
            archive.EnqueueStateSnapshot(
                "quest_log",
                account_uuid,
                character_uuid,
                observed_at,
                "game_snapshot",
                "confirmed",
                quest_snap->world_ready ? "available" : "loading",
                BuildQuestSnapshotPayloadJson(*quest_snap),
                std::nullopt,
                "unknown",
                force_baselines),
            account_uuid,
            character_uuid,
            observed_at,
            "quest_log");
    }
    if (missions) {
        NoteEnqueue(
            archive,
            archive.EnqueueStateSnapshot(
                "mission_completion",
                account_uuid,
                character_uuid,
                observed_at,
                "mission_completion_data",
                "confirmed",
                "available",
                BuildMissionPayloadJson(*missions),
                std::nullopt,
                "unknown",
                force_baselines),
            account_uuid,
            character_uuid,
            observed_at,
            "mission_completion");
    }
    if (journey) {
        NoteEnqueue(
            archive,
            archive.EnqueueStateSnapshot(
                "journey_fields",
                account_uuid,
                character_uuid,
                observed_at,
                "game_snapshot",
                "confirmed",
                "available",
                BuildJourneyFieldsPayloadJson(*journey),
                journey->observed_map_id,
                "unknown",
                force_baselines),
            account_uuid,
            character_uuid,
            observed_at,
            "journey_fields");
        NoteEnqueue(
            archive,
            archive.EnqueueStateSnapshot(
                "raw_journey_flood",
                account_uuid,
                character_uuid,
                observed_at,
                "game_snapshot",
                "confirmed",
                journey->raw_flood.cartography.context_available ? "available" : "unavailable",
                BuildRawFloodPayloadJson(journey->raw_flood),
                journey->observed_map_id,
                "unknown",
                force_baselines),
            account_uuid,
            character_uuid,
            observed_at,
            "raw_journey_flood");
        {
            std::ostringstream account_payload;
            account_payload << "{\"contextAvailable\":"
                            << (journey->raw_flood.account_skills.context_available ? "true" : "false")
                            << ",\"sampleUsable\":"
                            << (journey->raw_flood.account_skills.sample_usable ? "true" : "false") << ',';
            AppendIdArray(account_payload, "value", journey->raw_flood.account_skills.value);
            account_payload << "}";
            NoteEnqueue(
                archive,
                archive.EnqueueStateSnapshot(
                    "raw_account_skills",
                    account_uuid,
                    "",
                    observed_at,
                    "game_snapshot",
                    "confirmed",
                    journey->raw_flood.account_skills.context_available ? "available" : "unavailable",
                    account_payload.str(),
                    std::nullopt,
                    "unknown",
                    force_baselines),
                account_uuid,
                "",
                observed_at,
                "raw_account_skills");
        }
        for (size_t i = 0; i < journey->new_events.size(); ++i) {
            const auto& ev = journey->new_events[i];
            const auto fingerprint = BuildJourneyEventFingerprint(ev);
            const auto event_key =
                fingerprint + "|" + std::string(observed_at) + "|" + std::to_string(i);
            NoteEnqueue(
                archive,
                archive.EnqueueDistinctEvent(
                    "journey_event",
                    account_uuid,
                    character_uuid,
                    observed_at,
                    "game_event",
                    "confirmed",
                    BuildJourneyEventPayloadJson(ev),
                    journey->observed_map_id,
                    "unknown",
                    event_key),
                account_uuid,
                character_uuid,
                observed_at,
                "journey_event");
        }
    }
    if (hom) {
        NoteEnqueue(
            archive,
            archive.EnqueueStateSnapshot(
                "hall_of_monuments",
                account_uuid,
                character_uuid,
                observed_at,
                "toolbox_existing_data",
                "probable",
                hom->hom_code.empty() ? "unavailable" : "available",
                BuildHomPayloadJson(*hom),
                std::nullopt,
                "unknown",
                force_baselines),
            account_uuid,
            character_uuid,
            observed_at,
            "hall_of_monuments");
    }
    if (evidence) {
        for (size_t i = 0; i < evidence->size(); ++i) {
            const auto& ev = (*evidence)[i];
            const auto key = std::string("evidence|") + std::to_string(ev.game_quest_id) + "|"
                + ev.evidence_kind + "|" + ev.observed_at + "|" + std::to_string(i);
            NoteEnqueue(
                archive,
                archive.EnqueueDistinctEvent(
                    "quest_evidence",
                    account_uuid,
                    character_uuid,
                    ev.observed_at.empty() ? observed_at : ev.observed_at,
                    "game_event",
                    "confirmed",
                    BuildEvidencePayloadJson(ev),
                    std::nullopt,
                    "unknown",
                    key),
                account_uuid,
                character_uuid,
                observed_at,
                "quest_evidence");
        }
    }
    if (hints) {
        for (size_t i = 0; i < hints->size(); ++i) {
            const auto& hint = (*hints)[i];
            const auto key = std::string("hint|") + hint.kind + "|" + std::to_string(hint.map_id) + "|"
                + hint.observed_at + "|" + std::to_string(i);
            NoteEnqueue(
                archive,
                archive.EnqueueDistinctEvent(
                    "journey_milestone_hint",
                    account_uuid,
                    character_uuid,
                    hint.observed_at.empty() ? observed_at : hint.observed_at,
                    "game_event",
                    "confirmed",
                    BuildMilestoneHintPayloadJson(hint),
                    hint.map_id,
                    "unknown",
                    key),
                account_uuid,
                character_uuid,
                observed_at,
                "journey_milestone_hint");
        }
    }
}

}
