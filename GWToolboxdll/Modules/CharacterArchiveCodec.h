#pragma once

#include <Modules/CharacterArchiveTypes.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace QuestProgress::Archive {

struct SegmentDecodeResult {
    std::vector<ArchiveRecord> records;
    bool truncated_tail = false;
    bool corrupt_middle = false;
    bool incompatible_format = false;
    size_t corrupt_line_count = 0;
};

[[nodiscard]] std::string EscapeJsonString(std::string_view value);
[[nodiscard]] std::string EncodeRecordLine(const ArchiveRecord& record);
[[nodiscard]] std::optional<ArchiveRecord> DecodeRecordLine(std::string_view line);
[[nodiscard]] SegmentDecodeResult DecodeSegmentText(std::string_view utf8);
[[nodiscard]] std::string EncodeManifestJson(const ArchiveExportManifest& manifest);
[[nodiscard]] std::string EncodeCoverageJson(std::string_view notes, std::string_view status);
[[nodiscard]] std::string MakeRecordId(
    std::string_view stream_id,
    std::string_view capture_session_id,
    std::string_view sequence,
    std::string_view family,
    std::string_view record_type);
[[nodiscard]] std::string UInt64ToDecimalString(uint64_t value);
[[nodiscard]] bool ParseUInt64Decimal(std::string_view text, uint64_t* out);
[[nodiscard]] std::string SemanticPayloadForDedup(std::string_view payload_json);

}
