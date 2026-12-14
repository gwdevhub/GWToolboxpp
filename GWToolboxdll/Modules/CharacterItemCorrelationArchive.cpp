#include "CharacterItemCorrelationArchive.h"

#include <Modules/CharacterArchiveCodec.h>
#include <Modules/CharacterArchiveService.h>

#include <sstream>

namespace QuestProgress::Archive {
namespace {

std::string JsonStringArray(const std::vector<std::string>& values)
{
    std::ostringstream out;
    out << '[';
    for (size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            out << ',';
        }
        out << '"' << EscapeJsonString(values[i]) << '"';
    }
    out << ']';
    return out.str();
}

std::string OptionalU32Json(std::optional<uint32_t> value)
{
    if (!value.has_value()) {
        return "null";
    }
    return std::to_string(*value);
}

InventoryArchiveIngestResult FromEnqueue(const ArchiveEnqueueResult& r)
{
    InventoryArchiveIngestResult out;
    if (r.accepted) {
        out.accepted = 1;
    }
    else if (r.duplicate_suppressed) {
        out.suppressed = 1;
    }
    else if (r.gap_recorded) {
        out.gaps = 1;
        out.rejected = 1;
    }
    else {
        out.rejected = 1;
    }
    return out;
}

} // namespace

std::string BuildItemCorrelationPayloadJson(const OwnedItemCorrelationEvent& ev)
{
    std::ostringstream out;
    out << '{'
        << "\"schemaVersion\":1,"
        << "\"correlationKind\":\"" << EscapeJsonString(ev.correlation_kind) << "\","
        << "\"operation\":\"" << EscapeJsonString(ev.operation) << "\","
        << "\"status\":\"" << EscapeJsonString(ev.status) << "\","
        << "\"reason\":\"" << EscapeJsonString(ev.reason) << "\","
        << "\"matchKey\":" << (ev.match_key_json.empty() ? "{}" : ev.match_key_json) << ','
        << "\"captureSessionId\":\"" << EscapeJsonString(ev.capture_session_id) << "\","
        << "\"sessionGeneration\":" << ev.session_generation << ','
        << "\"mapEpoch\":" << ev.map_epoch << ','
        << "\"mapId\":" << OptionalU32Json(ev.map_id) << ','
        << "\"intentRecordIds\":" << JsonStringArray(ev.intent_record_ids) << ','
        << "\"outcomeRecordIds\":" << JsonStringArray(ev.outcome_record_ids) << ','
        << "\"supportingRecordIds\":" << JsonStringArray(ev.supporting_record_ids) << ','
        << "\"consumedPendingKeys\":" << JsonStringArray(ev.consumed_pending_keys)
        << '}';
    return out.str();
}

InventoryArchiveIngestResult IngestItemCorrelationEvent(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedItemCorrelationEvent& ev,
    std::string_view confidence)
{
    const auto payload = BuildItemCorrelationPayloadJson(ev);
    return FromEnqueue(archive.EnqueueDistinctEvent(
        kFamilyItemCorrelation,
        account_uuid,
        character_uuid,
        ev.observed_at,
        "item_correlation",
        confidence,
        payload,
        ev.map_id,
        "unknown",
        ev.record_id));
}

} // namespace QuestProgress::Archive
