#pragma once

#include <Modules/CharacterArchiveStore.h>
#include <Modules/CharacterArchiveTypes.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace QuestProgress::Archive {

struct CharacterArchiveServiceOptions {
    size_t max_queue_bytes = kDefaultMaxQueueBytes;
    size_t max_record_bytes = 1024u * 1024u;
    size_t rotate_after_records = 5000;
    int flush_interval_ms = kDefaultFlushIntervalMs;
    int write_retry_delay_ms = kDefaultWriteRetryDelayMs;
    bool sync_writer = false;
};

class CharacterArchiveService {
public:
    CharacterArchiveService() = default;
    ~CharacterArchiveService();

    CharacterArchiveService(const CharacterArchiveService&) = delete;
    CharacterArchiveService& operator=(const CharacterArchiveService&) = delete;

    void Configure(
        const std::filesystem::path& quest_progress_root,
        CharacterArchiveIo io,
        CharacterArchiveServiceOptions options = {});

    void SetCollecting(bool collecting);
    void StartCaptureSession(std::string_view session_id);
    void EndCaptureSession(bool unclean);

    [[nodiscard]] ArchiveEnqueueResult EnqueueOwnedRecord(ArchiveRecord record);
    [[nodiscard]] ArchiveEnqueueResult EnqueueStateSnapshot(
        std::string_view family,
        std::string_view account_uuid,
        std::string_view character_uuid,
        std::string_view observed_at,
        std::string_view source,
        std::string_view confidence,
        std::string_view availability,
        std::string_view payload_json,
        std::optional<uint32_t> map_id,
        std::string_view continent,
        bool force_baseline,
        std::string_view state_context = {});

    [[nodiscard]] ArchiveEnqueueResult EnqueueDistinctEvent(
        std::string_view family,
        std::string_view account_uuid,
        std::string_view character_uuid,
        std::string_view observed_at,
        std::string_view source,
        std::string_view confidence,
        std::string_view payload_json,
        std::optional<uint32_t> map_id,
        std::string_view continent,
        std::string_view event_key);

    [[nodiscard]] bool RecordGap(
        std::string_view gap_kind,
        std::string_view detail,
        std::string_view account_uuid,
        std::string_view character_uuid,
        std::string_view observed_at);

    void DrainForTests();
    [[nodiscard]] bool SealDurablePrefix(
        std::string_view account_uuid,
        std::string_view character_uuid,
        SealSnapshot* out_seal);
    [[nodiscard]] ArchiveExportResult ExportCharacterArchiveBundle(
        std::string_view account_uuid,
        std::string_view character_uuid,
        std::string_view created_at_utc,
        std::string_view export_uuid,
        std::string_view utc_compact);

    [[nodiscard]] bool RequestExportCharacterArchiveBundle(
        std::string_view account_uuid,
        std::string_view character_uuid,
        std::string_view created_at_utc,
        std::string_view export_uuid,
        std::string_view utc_compact);
    [[nodiscard]] std::optional<ArchiveExportResult> PollExportResult();
    [[nodiscard]] bool ExportPending() const;

    [[nodiscard]] ArchiveHealthSnapshot Health() const;
    [[nodiscard]] StreamReadResult ReadCharacterStreamForTests(
        std::string_view account_uuid,
        std::string_view character_uuid) const;
    [[nodiscard]] StreamReadResult ReadAccountStreamForTests(std::string_view account_uuid) const;

    void SetTestHooks(
        std::function<void()> before_persist,
        std::function<void()> after_persist,
        std::function<void()> before_seal_snapshot,
        std::function<void()> before_recover = {},
        std::function<void()> before_suppressed_flush = {});

    void Shutdown();

private:
    struct QueuedRecord {
        ArchiveRecord record;
        size_t bytes = 0;
        ArchiveScope scope = ArchiveScope::Character;
        std::string stream_key;
        bool user_supplied_record_id = false;
    };

    struct MetaWork {
        enum class Kind { Gap, SessionStart, SessionEnd } kind = Kind::Gap;
        std::string gap_kind;
        std::string detail;
        std::string account_uuid;
        std::string character_uuid;
        std::string observed_at;
        std::string session_id;
        bool unclean = false;
        size_t bytes = 0;
    };

    struct ExportRequest {
        std::string account_uuid;
        std::string character_uuid;
        std::string created_at_utc;
        std::string export_uuid;
        std::string utc_compact;
    };

    struct StreamCursor {
        uint64_t segment_index = 1;
        uint64_t records_in_segment = 0;
        bool recovered = false;
    };

    struct LastStateCache {
        std::string availability;
        std::string semantic_payload;
        std::optional<uint32_t> map_id;
        std::string continent;
    };

    struct SuppressedGapState {
        uint64_t count = 0;
        std::string first_observed_at;
        std::string last_observed_at;
        std::string account_uuid;
        std::string character_uuid;
        std::string session_id;
        bool dirty = false;
    };

    struct StartupDiskState {
        uint64_t max_sequence = 0;
        bool write_blocked = false;
        bool unclean = false;
        ArchiveHealthCode error = ArchiveHealthCode::Ok;
        std::string error_message;
        std::unordered_set<std::string> unpaired_sessions;
        std::string last_known_session_id;
        std::unordered_map<std::string, SuppressedGapState> suppressed;
    };

    void WriterLoop();
    void RunWriterPass(bool allow_retry_delay);
    void RunStartupRecoveryOwned();
    [[nodiscard]] StartupDiskState ReadStartupDiskState(
        const CharacterArchiveIo& io, const std::filesystem::path& archive_root) const;
    void PublishStartupDiskStateLocked(StartupDiskState disk);
    void AssignPendingSequencesLocked();
    [[nodiscard]] static size_t EstimateFinalRecordEnvelopeBytes(
        const ArchiveRecord& record, bool user_supplied_record_id);
    bool PersistRecordOwned(QueuedRecord& item);
    [[nodiscard]] bool PersistMetaOwned(const MetaWork& work);
    bool PerformSealOwned(SealSnapshot* out_seal);
    ArchiveExportResult PerformExportOwned(const ExportRequest& request);
    void CompleteExportLocked(ArchiveExportResult result);
    void FailSealLocked(std::string_view message);
    void ApplyRecoveryLocked(const std::string& stream_key, const StreamRecoveryState& recovered);
    void NoteSuppressedGapLocked(const MetaWork& work);
    [[nodiscard]] bool FlushSuppressedGapOwned();
    [[nodiscard]] bool HasDirtySuppressedLocked() const;
    [[nodiscard]] uint64_t TotalSuppressedCountLocked() const;
    [[nodiscard]] static std::string SuppressedScopeKey(
        std::string_view account_uuid, std::string_view character_uuid);
    [[nodiscard]] std::string StreamIdFor(
        ArchiveScope scope, std::string_view account, std::string_view character) const;
    [[nodiscard]] std::filesystem::path StreamDirFor(
        ArchiveScope scope, std::string_view account, std::string_view character) const;
    [[nodiscard]] std::filesystem::path MetaDirFor(
        ArchiveScope scope, std::string_view account, std::string_view character) const;
    void RotateOpenSegmentsLocked();
    [[nodiscard]] bool EnqueueMetaLocked(MetaWork work);
    [[nodiscard]] bool CaptureDirOwned(
        const CharacterArchiveIo& io,
        const std::filesystem::path& dir,
        std::string_view prefix,
        bool treat_as_observation_segments,
        SealSnapshot* seal,
        std::string* error_message);
    [[nodiscard]] static size_t EstimateMetaBytes(const MetaWork& work);

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    CharacterArchiveIo io_{};
    CharacterArchiveServiceOptions options_{};
    std::filesystem::path quest_progress_root_;
    std::filesystem::path archive_root_;
    std::deque<QueuedRecord> queue_;
    std::deque<MetaWork> meta_queue_;
    size_t queue_bytes_ = 0;
    uint64_t next_sequence_ = 1;
    uint64_t durable_sequence_ = 0;
    std::unordered_map<std::string, SuppressedGapState> suppressed_by_scope_;
    std::unordered_map<std::string, StreamCursor> stream_cursors_;
    std::unordered_set<std::string> unpaired_sessions_;
    bool collecting_ = false;
    bool paused_ = false;
    bool stop_ = false;
    bool writer_started_ = false;
    bool recovery_pending_ = false;
    bool unclean_session_ = false;
    bool write_blocked_ = false;
    bool in_flight_ = false;
    bool seal_requested_ = false;
    bool seal_done_ = false;
    bool seal_ok_ = false;
    SealSnapshot* seal_out_ = nullptr;
    std::string seal_account_uuid_;
    std::string seal_character_uuid_;
    bool export_requested_ = false;
    bool export_done_ = false;
    ExportRequest export_request_{};
    ArchiveExportResult export_result_{};
    std::string capture_session_id_;
    std::string last_known_session_id_;
    ArchiveHealthCode last_error_ = ArchiveHealthCode::Ok;
    std::string last_error_message_;
    std::unordered_map<std::string, LastStateCache> last_state_by_key_;
    std::function<void()> test_before_persist_;
    std::function<void()> test_after_persist_;
    std::function<void()> test_before_seal_snapshot_;
    std::function<void()> test_before_recover_;
    std::function<void()> test_before_suppressed_flush_;
    std::thread writer_;
};

}
