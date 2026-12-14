#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace QuestProgress::Archive {

inline constexpr int kArchiveFormatVersion = 1;
inline constexpr char kArchiveFormatId[] = "gwtoolbox-character-archive";
inline constexpr size_t kDefaultMaxQueueBytes = 16u * 1024u * 1024u;
inline constexpr int kDefaultFlushIntervalMs = 1000;
inline constexpr int kDefaultWriteRetryDelayMs = 50;

enum class ArchiveScope {
    Character = 0,
    Account,
};

enum class ArchiveHealthCode {
    Ok = 0,
    Paused,
    QueueOverflow,
    OversizeRecord,
    WriteFailed,
    DiskFull,
    PermissionDenied,
    UncleanSession,
    CorruptSegment,
    ExportFailed,
    GapRecorded,
};

struct ArchiveRecord {
    int format_version = kArchiveFormatVersion;
    std::string family;
    std::string record_type;
    int payload_version = 1;
    std::string record_id;
    std::string capture_session_id;
    std::string stream_id;
    std::string sequence;
    std::string account_uuid;
    std::string character_uuid;
    std::string observed_at;
    std::string source;
    std::string confidence;
    std::optional<uint32_t> map_id;
    std::string continent = "unknown";
    std::string availability = "available";
    std::string payload_json = "{}";
};

struct ArchiveHealthSnapshot {
    bool collecting = false;
    bool writer_running = false;
    bool paused = false;
    uint64_t pending_records = 0;
    uint64_t pending_bytes = 0;
    uint64_t durable_sequence = 0;
    uint64_t last_enqueued_sequence = 0;
    ArchiveHealthCode last_error = ArchiveHealthCode::Ok;
    std::string last_error_message;
    std::string active_session_id;
    std::string coverage_summary;
};

struct ArchiveExportFileEntry {
    std::string relative_path;
    uint64_t size_bytes = 0;
    std::string sha256_hex;
    bool missing_or_corrupt = false;
};

struct ArchiveExportManifest {
    std::string format_id = kArchiveFormatId;
    int format_version = kArchiveFormatVersion;
    std::string created_at_utc;
    std::string export_uuid;
    std::string account_uuid;
    std::string character_uuid;
    uint64_t sequence_from = 0;
    uint64_t sequence_to = 0;
    std::string durable_watermark;
    std::vector<ArchiveExportFileEntry> files;
    std::string coverage_notes;
};

enum class ArchiveExportStatus {
    Ok = 0,
    RejectedIdentity,
    RejectedSession,
    FailedCreateStaging,
    FailedCopy,
    FailedHash,
    FailedPublish,
    FailedCleanup,
    FailedRead,
    FailedCorrupt,
    FailedSeal,
};

struct ArchiveExportResult {
    ArchiveExportStatus status = ArchiveExportStatus::RejectedIdentity;
    std::filesystem::path bundle_path;
    std::string message;
};

struct ArchiveEnqueueResult {
    bool accepted = false;
    bool duplicate_suppressed = false;
    bool overflow = false;
    bool oversize = false;
    bool gap_recorded = false;
    uint64_t sequence = 0;
    std::string record_id;
    std::string message;
};

struct SealedFileSnapshot {
    std::filesystem::path absolute_path;
    std::string relative_path;
    uint64_t size_bytes = 0;
    std::string sha256_hex;
};

struct SealSnapshot {
    uint64_t durable_sequence = 0;
    std::vector<SealedFileSnapshot> files;
};

}
