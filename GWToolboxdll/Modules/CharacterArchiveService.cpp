#include <Modules/CharacterArchiveService.h>
#include <Modules/QuestProgressExportLayout.h>

#include <chrono>
#include <sstream>
#include <utility>

namespace QuestProgress::Archive {

CharacterArchiveService::~CharacterArchiveService()
{
    Shutdown();
}

void CharacterArchiveService::SetTestHooks(
    std::function<void()> before_persist,
    std::function<void()> after_persist,
    std::function<void()> before_seal_snapshot,
    std::function<void()> before_recover,
    std::function<void()> before_suppressed_flush)
{
    std::lock_guard lock(mutex_);
    test_before_persist_ = std::move(before_persist);
    test_after_persist_ = std::move(after_persist);
    test_before_seal_snapshot_ = std::move(before_seal_snapshot);
    test_before_recover_ = std::move(before_recover);
    test_before_suppressed_flush_ = std::move(before_suppressed_flush);
}

void CharacterArchiveService::Configure(
    const std::filesystem::path& quest_progress_root,
    CharacterArchiveIo io,
    CharacterArchiveServiceOptions options)
{
    Shutdown();
    {
        std::lock_guard lock(mutex_);
        quest_progress_root_ = quest_progress_root;
        archive_root_ = ResolveArchiveRoot(quest_progress_root);
        io_ = std::move(io);
        options_ = options;
        queue_.clear();
        meta_queue_.clear();
        queue_bytes_ = 0;
        stream_cursors_.clear();
        last_state_by_key_.clear();
        next_sequence_ = 1;
        durable_sequence_ = 0;
        unclean_session_ = false;
        write_blocked_ = false;
        in_flight_ = false;
        seal_requested_ = false;
        seal_done_ = false;
        seal_ok_ = false;
        seal_out_ = nullptr;
        export_requested_ = false;
        export_done_ = false;
        export_result_ = {};
        suppressed_by_scope_.clear();
        unpaired_sessions_.clear();
        last_error_ = ArchiveHealthCode::Ok;
        last_error_message_.clear();
        last_known_session_id_.clear();
        capture_session_id_.clear();
        collecting_ = false;
        paused_ = false;
        stop_ = false;
        recovery_pending_ = true;
    }
    if (options_.sync_writer) {
        RunStartupRecoveryOwned();
    }
    else {
        std::lock_guard lock(mutex_);
        writer_started_ = true;
        writer_ = std::thread([this] { WriterLoop(); });
    }
}

namespace {

std::string ExtractJsonStringField(std::string_view line, std::string_view key)
{
    const auto pos = line.find(key);
    if (pos == std::string_view::npos) {
        return {};
    }
    const auto start = pos + key.size();
    const auto stop = line.find('"', start);
    if (stop == std::string_view::npos) {
        return {};
    }
    return std::string(line.substr(start, stop - start));
}

bool ReadTextViaIo(
    const CharacterArchiveIo& io, const std::filesystem::path& path, std::string* out, bool* io_error)
{
    if (!out) {
        return false;
    }
    if (io.read_text_checked) {
        if (!io.read_text_checked(path, out)) {
            if (io_error) {
                *io_error = true;
            }
            return false;
        }
        return true;
    }
    if (io.read_text) {
        *out = io.read_text(path);
        return true;
    }
    if (io_error) {
        *io_error = true;
    }
    return false;
}

} // namespace

std::string CharacterArchiveService::SuppressedScopeKey(
    std::string_view account_uuid, std::string_view character_uuid)
{
    if (character_uuid.empty()) {
        return std::string("account:") + std::string(account_uuid);
    }
    return std::string("character:") + std::string(account_uuid) + "/" + std::string(character_uuid);
}

bool CharacterArchiveService::HasDirtySuppressedLocked() const
{
    for (const auto& [_, state] : suppressed_by_scope_) {
        if (state.dirty) {
            return true;
        }
    }
    return false;
}

uint64_t CharacterArchiveService::TotalSuppressedCountLocked() const
{
    uint64_t total = 0;
    for (const auto& [_, state] : suppressed_by_scope_) {
        total += state.count;
    }
    return total;
}

CharacterArchiveService::StartupDiskState CharacterArchiveService::ReadStartupDiskState(
    const CharacterArchiveIo& io, const std::filesystem::path& archive_root) const
{
    StartupDiskState disk;
    if (io.path_exists && io.path_exists(archive_root)) {
        auto consider_dir = [&](const std::filesystem::path& dir) {
            const auto recovered = RecoverStreamState(dir, io);
            if (recovered.write_blocked) {
                disk.write_blocked = true;
                disk.error = recovered.incompatible_format ? ArchiveHealthCode::CorruptSegment
                                                           : ArchiveHealthCode::WriteFailed;
                disk.error_message = recovered.incompatible_format ? "incompatible archive format"
                                                                   : "archive recovery io error";
                return;
            }
            if (recovered.durable_sequence > disk.max_sequence) {
                disk.max_sequence = recovered.durable_sequence;
            }
            if (recovered.truncated_tail || recovered.corrupt_middle) {
                disk.unclean = true;
            }
        };
        std::vector<std::filesystem::path> accounts;
        if (io.list_entries_checked) {
            if (!io.list_entries_checked(archive_root, &accounts)) {
                disk.write_blocked = true;
                disk.error = ArchiveHealthCode::WriteFailed;
                disk.error_message = "archive root list failed";
            }
        }
        else if (io.list_files_checked) {
            if (!io.list_files_checked(archive_root, &accounts)) {
                disk.write_blocked = true;
                disk.error = ArchiveHealthCode::WriteFailed;
                disk.error_message = "archive root list failed";
            }
        }
        else if (io.list_files) {
            accounts = io.list_files(archive_root);
        }
        if (!disk.write_blocked) {
            for (const auto& account_path : accounts) {
                const auto account_name = account_path.filename().string();
                if (account_name == "_runtime" || !IsSafeArchiveUuid(account_name)) {
                    continue;
                }
                consider_dir(ResolveAccountStreamDir(archive_root, account_name));
                if (disk.write_blocked) {
                    break;
                }
                const auto characters_root = archive_root / account_name / L"characters";
                if (!io.path_exists(characters_root)) {
                    continue;
                }
                std::vector<std::filesystem::path> characters;
                if (io.list_entries_checked) {
                    if (!io.list_entries_checked(characters_root, &characters)) {
                        disk.write_blocked = true;
                        disk.error = ArchiveHealthCode::WriteFailed;
                        disk.error_message = "characters list failed";
                        break;
                    }
                }
                else if (io.list_files) {
                    characters = io.list_files(characters_root);
                }
                for (const auto& character_path : characters) {
                    const auto character_name = character_path.filename().string();
                    if (!IsSafeArchiveUuid(character_name)) {
                        continue;
                    }
                    consider_dir(ResolveCharacterStreamDir(archive_root, account_name, character_name));
                    if (disk.write_blocked) {
                        break;
                    }
                }
                if (disk.write_blocked) {
                    break;
                }
            }
        }
    }

    const auto sessions_path = ResolveRuntimeMetaDir(archive_root) / L"sessions.jsonl";
    if (io.path_exists && io.path_exists(sessions_path)) {
        std::string text;
        bool io_error = false;
        if (!ReadTextViaIo(io, sessions_path, &text, &io_error) || io_error) {
            disk.write_blocked = true;
            disk.error = ArchiveHealthCode::CorruptSegment;
            disk.error_message = "sessions.jsonl unreadable";
        }
        else {
            size_t begin = 0;
            while (begin < text.size()) {
                const auto end = text.find('\n', begin);
                const auto line =
                    end == std::string::npos ? text.substr(begin) : text.substr(begin, end - begin);
                if (end == std::string::npos) {
                    if (!line.empty()) {
                        disk.unclean = true;
                    }
                    break;
                }
                if (!line.empty() && !LooksLikeMetaJsonObject(line)) {
                    disk.unclean = true;
                }
                else if (line.find("\"type\":\"session_start\"") != std::string::npos) {
                    const auto session = ExtractJsonStringField(line, "\"captureSessionId\":\"");
                    if (!session.empty()) {
                        disk.unpaired_sessions.insert(session);
                        disk.last_known_session_id = session;
                    }
                }
                else if (line.find("\"type\":\"session_end\"") != std::string::npos) {
                    const auto session = ExtractJsonStringField(line, "\"captureSessionId\":\"");
                    if (!session.empty()) {
                        disk.unpaired_sessions.erase(session);
                    }
                    if (line.find("\"unclean\":true") != std::string::npos) {
                        disk.unclean = true;
                    }
                }
                else if (line.find("\"unclean\":true") != std::string::npos) {
                    disk.unclean = true;
                }
                begin = end + 1;
            }
            if (!disk.unpaired_sessions.empty()) {
                disk.unclean = true;
            }
        }
    }

    const auto suppressed_path = ResolveRuntimeMetaDir(archive_root) / L"suppressed_gaps.jsonl";
    if (io.path_exists && io.path_exists(suppressed_path)) {
        std::string text;
        bool io_error = false;
        if (!ReadTextViaIo(io, suppressed_path, &text, &io_error) || io_error) {
            disk.write_blocked = true;
            disk.error = ArchiveHealthCode::CorruptSegment;
            disk.error_message = "suppressed_gaps.jsonl unreadable";
        }
        else {
            size_t begin = 0;
            while (begin < text.size()) {
                const auto end = text.find('\n', begin);
                if (end == std::string::npos) {
                    break;
                }
                const auto line = text.substr(begin, end - begin);
                begin = end + 1;
                if (line.empty() || !LooksLikeMetaJsonObject(line)
                    || line.find("\"type\":\"gap_summary\"") == std::string::npos) {
                    continue;
                }
                const auto account = ExtractJsonStringField(line, "\"accountUuid\":\"");
                const auto character = ExtractJsonStringField(line, "\"characterUuid\":\"");
                const auto session = ExtractJsonStringField(line, "\"captureSessionId\":\"");
                const auto first_at = ExtractJsonStringField(line, "\"firstObservedAt\":\"");
                const auto last_at = ExtractJsonStringField(line, "\"lastObservedAt\":\"");
                uint64_t count = 0;
                const auto count_key = line.find("\"count\":");
                if (count_key == std::string::npos) {
                    continue;
                }
                const auto count_text = line.substr(count_key + 8);
                size_t digits = 0;
                while (digits < count_text.size() && count_text[digits] >= '0' && count_text[digits] <= '9') {
                    ++digits;
                }
                if (digits == 0 || !ParseUInt64Decimal(count_text.substr(0, digits), &count)) {
                    continue;
                }
                auto& state = disk.suppressed[SuppressedScopeKey(account, character)];
                if (count > state.count) {
                    state.count = count;
                }
                if (state.first_observed_at.empty()) {
                    state.first_observed_at = first_at;
                }
                if (!last_at.empty()) {
                    state.last_observed_at = last_at;
                }
                if (!account.empty()) {
                    state.account_uuid = account;
                }
                state.character_uuid = character;
                if (!session.empty()) {
                    state.session_id = session;
                }
                state.dirty = false;
            }
        }
    }
    return disk;
}

size_t CharacterArchiveService::EstimateFinalRecordEnvelopeBytes(
    const ArchiveRecord& record, bool user_supplied_record_id)
{
    ArchiveRecord probe = record;
    if (probe.sequence.empty()) {
        probe.sequence = "18446744073709551615";
    }
    if (!user_supplied_record_id) {
        probe.record_id = MakeRecordId(
            probe.stream_id, probe.capture_session_id, probe.sequence, probe.family, probe.record_type);
    }
    auto line = EncodeRecordLine(probe);
    line.push_back('\n');
    return line.size();
}

void CharacterArchiveService::AssignPendingSequencesLocked()
{
    for (auto& item : queue_) {
        if (!item.record.sequence.empty()) {
            continue;
        }
        const auto reserved_bytes = item.bytes;
        item.record.sequence = UInt64ToDecimalString(next_sequence_);
        if (!item.user_supplied_record_id) {
            item.record.record_id = MakeRecordId(
                item.record.stream_id, item.record.capture_session_id, item.record.sequence,
                item.record.family, item.record.record_type);
        }
        ++next_sequence_;
        auto line = EncodeRecordLine(item.record);
        line.push_back('\n');
        item.bytes = line.size();
        if (item.bytes > reserved_bytes) {
            queue_bytes_ += item.bytes - reserved_bytes;
        }
        else if (item.bytes < reserved_bytes) {
            queue_bytes_ -= reserved_bytes - item.bytes;
        }
    }
}

void CharacterArchiveService::PublishStartupDiskStateLocked(StartupDiskState disk)
{
    if (disk.write_blocked) {
        write_blocked_ = true;
        last_error_ = disk.error;
        last_error_message_ = disk.error_message;
    }
    if (disk.max_sequence > durable_sequence_) {
        durable_sequence_ = disk.max_sequence;
    }
    if (disk.max_sequence + 1 > next_sequence_) {
        next_sequence_ = disk.max_sequence + 1;
    }
    if (disk.unclean) {
        unclean_session_ = true;
    }
    for (const auto& session : disk.unpaired_sessions) {
        unpaired_sessions_.insert(session);
    }
    if (last_known_session_id_.empty() && !disk.last_known_session_id.empty()) {
        last_known_session_id_ = disk.last_known_session_id;
    }
    if (!unpaired_sessions_.empty()) {
        unclean_session_ = true;
        if (last_error_ == ArchiveHealthCode::Ok) {
            last_error_ = ArchiveHealthCode::UncleanSession;
            last_error_message_ = "unpaired session_start without session_end count="
                + std::to_string(unpaired_sessions_.size());
        }
        if (!last_known_session_id_.empty() && !unpaired_sessions_.contains(last_known_session_id_)) {
            last_known_session_id_ = *unpaired_sessions_.begin();
        }
        else if (last_known_session_id_.empty() && !unpaired_sessions_.empty()) {
            last_known_session_id_ = *unpaired_sessions_.begin();
        }
    }

    auto runtime = std::move(suppressed_by_scope_);
    suppressed_by_scope_.clear();
    for (auto& [key, disk_state] : disk.suppressed) {
        auto& out = suppressed_by_scope_[key];
        out = std::move(disk_state);
        out.dirty = false;
        if (auto it = runtime.find(key); it != runtime.end()) {
            out.count += it->second.count;
            if (it->second.count > 0) {
                out.dirty = true;
                if (!it->second.last_observed_at.empty()) {
                    out.last_observed_at = it->second.last_observed_at;
                }
                if (out.first_observed_at.empty()) {
                    out.first_observed_at = it->second.first_observed_at;
                }
                if (out.session_id.empty()) {
                    out.session_id = it->second.session_id;
                }
                if (out.account_uuid.empty()) {
                    out.account_uuid = it->second.account_uuid;
                }
                if (out.character_uuid.empty()) {
                    out.character_uuid = it->second.character_uuid;
                }
            }
            runtime.erase(it);
        }
    }
    for (auto& [key, rt] : runtime) {
        suppressed_by_scope_[key] = std::move(rt);
    }

    AssignPendingSequencesLocked();
    recovery_pending_ = false;
}

void CharacterArchiveService::RunStartupRecoveryOwned()
{
    std::function<void()> before_recover;
    CharacterArchiveIo io_copy;
    std::filesystem::path archive_root;
    {
        std::lock_guard lock(mutex_);
        if (!recovery_pending_) {
            return;
        }
        before_recover = test_before_recover_;
        io_copy = io_;
        archive_root = archive_root_;
        in_flight_ = true;
    }
    if (before_recover) {
        before_recover();
    }
    auto disk = ReadStartupDiskState(io_copy, archive_root);
    {
        std::lock_guard lock(mutex_);
        PublishStartupDiskStateLocked(std::move(disk));
        in_flight_ = false;
    }
    cv_.notify_all();
}

void CharacterArchiveService::Shutdown()
{
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (writer_.joinable()) {
        writer_.join();
    }
    writer_started_ = false;
    if (options_.sync_writer) {
        std::lock_guard lock(mutex_);
        queue_.clear();
        meta_queue_.clear();
        queue_bytes_ = 0;
        in_flight_ = false;
    }
}

void CharacterArchiveService::SetCollecting(bool collecting)
{
    std::lock_guard lock(mutex_);
    collecting_ = collecting;
    paused_ = !collecting;
    if (paused_) {
        last_error_ = ArchiveHealthCode::Paused;
        last_error_message_ = "collection paused";
    }
    else if (last_error_ == ArchiveHealthCode::Paused) {
        last_error_ = ArchiveHealthCode::Ok;
        last_error_message_.clear();
    }
}

size_t CharacterArchiveService::EstimateMetaBytes(const MetaWork& work)
{
    return 128 + work.gap_kind.size() + work.detail.size() + work.account_uuid.size()
        + work.character_uuid.size() + work.observed_at.size() + work.session_id.size();
}

void CharacterArchiveService::NoteSuppressedGapLocked(const MetaWork& work)
{
    const auto key = SuppressedScopeKey(work.account_uuid, work.character_uuid);
    auto& state = suppressed_by_scope_[key];
    if (state.count == 0) {
        state.first_observed_at = work.observed_at;
        state.account_uuid = work.account_uuid;
        state.character_uuid = work.character_uuid;
        state.session_id = work.session_id;
    }
    ++state.count;
    if (!work.observed_at.empty()) {
        state.last_observed_at = work.observed_at;
    }
    if (state.account_uuid.empty() && !work.account_uuid.empty()) {
        state.account_uuid = work.account_uuid;
    }
    if (state.character_uuid.empty() && !work.character_uuid.empty()) {
        state.character_uuid = work.character_uuid;
    }
    if (state.session_id.empty() && !work.session_id.empty()) {
        state.session_id = work.session_id;
    }
    state.dirty = true;
    last_error_ = ArchiveHealthCode::QueueOverflow;
    last_error_message_ =
        "meta queue overflow; suppressed=" + std::to_string(TotalSuppressedCountLocked());
}

bool CharacterArchiveService::EnqueueMetaLocked(MetaWork work)
{
    work.bytes = EstimateMetaBytes(work);
    if (queue_bytes_ + work.bytes > options_.max_queue_bytes) {
        NoteSuppressedGapLocked(work);
        return false;
    }
    queue_bytes_ += work.bytes;
    meta_queue_.push_back(std::move(work));
    if (!options_.sync_writer) {
        cv_.notify_one();
    }
    return true;
}

void CharacterArchiveService::StartCaptureSession(std::string_view session_id)
{
    MetaWork work;
    work.kind = MetaWork::Kind::SessionStart;
    {
        std::lock_guard lock(mutex_);
        capture_session_id_.assign(session_id);
        last_known_session_id_ = capture_session_id_;
        work.session_id = capture_session_id_;
        (void)EnqueueMetaLocked(work);
    }
    if (options_.sync_writer) {
        RunWriterPass(false);
    }
}

void CharacterArchiveService::EndCaptureSession(bool unclean)
{
    MetaWork work;
    work.kind = MetaWork::Kind::SessionEnd;
    {
        std::lock_guard lock(mutex_);
        if (capture_session_id_.empty()) {
            return;
        }
        if (unclean) {
            unclean_session_ = true;
            last_error_ = ArchiveHealthCode::UncleanSession;
            last_error_message_ = "capture session ended uncleanly";
        }
        work.session_id = capture_session_id_;
        work.unclean = unclean;
        capture_session_id_.clear();
        (void)EnqueueMetaLocked(work);
    }
    if (options_.sync_writer) {
        RunWriterPass(false);
    }
}

std::string CharacterArchiveService::StreamIdFor(
    ArchiveScope scope, std::string_view account, std::string_view character) const
{
    if (scope == ArchiveScope::Account) {
        return std::string("account:") + std::string(account);
    }
    return std::string("character:") + std::string(account) + "/" + std::string(character);
}

std::filesystem::path CharacterArchiveService::StreamDirFor(
    ArchiveScope scope, std::string_view account, std::string_view character) const
{
    return scope == ArchiveScope::Account ? ResolveAccountStreamDir(archive_root_, account)
                                          : ResolveCharacterStreamDir(archive_root_, account, character);
}

std::filesystem::path CharacterArchiveService::MetaDirFor(
    ArchiveScope scope, std::string_view account, std::string_view character) const
{
    return scope == ArchiveScope::Account ? ResolveAccountMetaDir(archive_root_, account)
                                          : ResolveCharacterMetaDir(archive_root_, account, character);
}

void CharacterArchiveService::ApplyRecoveryLocked(
    const std::string& stream_key, const StreamRecoveryState& recovered)
{
    auto& cursor = stream_cursors_[stream_key];
    if (recovered.write_blocked) {
        write_blocked_ = true;
        last_error_ = recovered.incompatible_format ? ArchiveHealthCode::CorruptSegment
                                                    : ArchiveHealthCode::WriteFailed;
        last_error_message_ = recovered.incompatible_format ? "incompatible archive format"
                                                            : "stream recovery failed";
        cursor.recovered = true;
        return;
    }
    cursor.segment_index = recovered.segment_index;
    cursor.records_in_segment = recovered.records_in_segment;
    cursor.recovered = true;
    if (recovered.durable_sequence > durable_sequence_) {
        durable_sequence_ = recovered.durable_sequence;
    }
    if (recovered.next_sequence > next_sequence_) {
        next_sequence_ = recovered.next_sequence;
    }
    if (recovered.truncated_tail || recovered.corrupt_middle) {
        unclean_session_ = true;
    }
}

bool CharacterArchiveService::RecordGap(
    std::string_view gap_kind,
    std::string_view detail,
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::string_view observed_at)
{
    MetaWork work;
    work.kind = MetaWork::Kind::Gap;
    work.gap_kind.assign(gap_kind);
    work.detail.assign(detail);
    work.account_uuid.assign(account_uuid);
    work.character_uuid.assign(character_uuid);
    work.observed_at.assign(observed_at);
    bool queued = false;
    {
        std::lock_guard lock(mutex_);
        if (write_blocked_) {
            return false;
        }
        work.session_id = capture_session_id_.empty() ? last_known_session_id_ : capture_session_id_;
        last_error_ = ArchiveHealthCode::GapRecorded;
        last_error_message_ = std::string(gap_kind) + ": " + std::string(detail);
        queued = EnqueueMetaLocked(std::move(work));
    }
    if (!queued) {
        return false;
    }
    if (options_.sync_writer) {
        RunWriterPass(false);
        std::lock_guard lock(mutex_);
        return last_error_ != ArchiveHealthCode::WriteFailed;
    }
    return true;
}

ArchiveEnqueueResult CharacterArchiveService::EnqueueOwnedRecord(ArchiveRecord record)
{
    ArchiveEnqueueResult result;
    std::unique_lock lock(mutex_);
    if (write_blocked_) {
        result.message = "archive write blocked";
        return result;
    }
    if (paused_ || !collecting_) {
        result.message = "archive paused";
        return result;
    }
    if (!IsSafeArchiveUuid(record.account_uuid)) {
        result.message = "invalid account uuid";
        return result;
    }
    const bool account_scope = record.character_uuid.empty();
    if (!account_scope && !IsSafeArchiveUuid(record.character_uuid)) {
        result.message = "invalid character uuid";
        return result;
    }
    if (capture_session_id_.empty()) {
        result.message = "no capture session";
        return result;
    }
    record.capture_session_id = capture_session_id_;
    record.format_version = kArchiveFormatVersion;
    const auto scope = account_scope ? ArchiveScope::Account : ArchiveScope::Character;
    record.stream_id = StreamIdFor(scope, record.account_uuid, record.character_uuid);
    if (write_blocked_) {
        result.message = last_error_message_;
        return result;
    }
    const bool defer_sequence = recovery_pending_;
    const bool user_supplied_record_id = !record.record_id.empty();
    if (!defer_sequence) {
        record.sequence = UInt64ToDecimalString(next_sequence_);
        if (!user_supplied_record_id) {
            record.record_id = MakeRecordId(
                record.stream_id, record.capture_session_id, record.sequence, record.family,
                record.record_type);
        }
    }
    else {
        record.sequence.clear();
    }
    const size_t booked_bytes = defer_sequence
        ? EstimateFinalRecordEnvelopeBytes(record, user_supplied_record_id)
        : EncodeRecordLine(record).size() + 1;
    if (booked_bytes > options_.max_record_bytes) {
        result.oversize = true;
        last_error_ = ArchiveHealthCode::OversizeRecord;
        last_error_message_ = "record oversize";
        result.message = last_error_message_;
        MetaWork gap;
        gap.kind = MetaWork::Kind::Gap;
        gap.gap_kind = "oversize";
        gap.detail = last_error_message_;
        gap.account_uuid = record.account_uuid;
        gap.character_uuid = record.character_uuid;
        gap.observed_at = record.observed_at;
        gap.session_id = capture_session_id_.empty() ? last_known_session_id_ : capture_session_id_;
        const auto suppressed_before = TotalSuppressedCountLocked();
        result.gap_recorded =
            EnqueueMetaLocked(std::move(gap)) || TotalSuppressedCountLocked() > suppressed_before;
        const bool sync = options_.sync_writer;
        lock.unlock();
        if (sync) {
            RunWriterPass(false);
        }
        return result;
    }
    if (queue_bytes_ + booked_bytes > options_.max_queue_bytes) {
        result.overflow = true;
        last_error_ = ArchiveHealthCode::QueueOverflow;
        last_error_message_ = "archive queue overflow";
        result.message = last_error_message_;
        MetaWork gap;
        gap.kind = MetaWork::Kind::Gap;
        gap.gap_kind = "queue_overflow";
        gap.detail = last_error_message_;
        gap.account_uuid = record.account_uuid;
        gap.character_uuid = record.character_uuid;
        gap.observed_at = record.observed_at;
        gap.session_id = capture_session_id_.empty() ? last_known_session_id_ : capture_session_id_;
        const auto suppressed_before = TotalSuppressedCountLocked();
        result.gap_recorded =
            EnqueueMetaLocked(std::move(gap)) || TotalSuppressedCountLocked() > suppressed_before;
        const bool sync = options_.sync_writer;
        lock.unlock();
        if (sync) {
            RunWriterPass(false);
        }
        return result;
    }
    QueuedRecord item;
    item.record = std::move(record);
    item.bytes = booked_bytes;
    item.scope = scope;
    item.stream_key = item.record.stream_id;
    item.user_supplied_record_id = user_supplied_record_id;
    if (!defer_sequence) {
        result.sequence = next_sequence_;
        result.record_id = item.record.record_id;
        ++next_sequence_;
    }
    else {
        result.sequence = 0;
        result.record_id = item.record.record_id;
    }
    queue_bytes_ += item.bytes;
    queue_.push_back(std::move(item));
    result.accepted = true;
    result.message = defer_sequence ? "queued_pending_recovery" : "queued";
    if (options_.sync_writer) {
        lock.unlock();
        RunWriterPass(false);
    }
    else {
        cv_.notify_one();
    }
    return result;
}

ArchiveEnqueueResult CharacterArchiveService::EnqueueStateSnapshot(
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
    std::string_view state_context)
{
    ArchiveEnqueueResult result;
    const std::string dedup_key = std::string(family) + "|" + std::string(account_uuid) + "|"
        + std::string(character_uuid) + "|" + std::string(state_context);
    const auto semantic = SemanticPayloadForDedup(payload_json);
    const std::string continent_value = continent.empty() ? "unknown" : std::string(continent);
    {
        std::lock_guard lock(mutex_);
        const auto it = last_state_by_key_.find(dedup_key);
        if (!force_baseline && it != last_state_by_key_.end() && it->second.availability == availability
            && it->second.semantic_payload == semantic && it->second.map_id == map_id
            && it->second.continent == continent_value) {
            result.duplicate_suppressed = true;
            result.message = "unchanged_state";
            return result;
        }
    }
    ArchiveRecord record;
    record.family.assign(family);
    record.record_type = force_baseline ? "baseline_snapshot" : "observed_snapshot";
    record.account_uuid.assign(account_uuid);
    record.character_uuid.assign(character_uuid);
    record.observed_at.assign(observed_at);
    record.source.assign(source);
    record.confidence.assign(confidence);
    record.availability.assign(availability);
    record.payload_json.assign(payload_json);
    record.map_id = map_id;
    record.continent = continent_value;
    result = EnqueueOwnedRecord(std::move(record));
    if (result.accepted) {
        std::lock_guard lock(mutex_);
        last_state_by_key_[dedup_key] =
            LastStateCache{std::string(availability), semantic, map_id, continent_value};
    }
    return result;
}

ArchiveEnqueueResult CharacterArchiveService::EnqueueDistinctEvent(
    std::string_view family,
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::string_view observed_at,
    std::string_view source,
    std::string_view confidence,
    std::string_view payload_json,
    std::optional<uint32_t> map_id,
    std::string_view continent,
    std::string_view event_key)
{
    ArchiveRecord record;
    record.family.assign(family);
    record.record_type = "event";
    record.account_uuid.assign(account_uuid);
    record.character_uuid.assign(character_uuid);
    record.observed_at.assign(observed_at);
    record.source.assign(source);
    record.confidence.assign(confidence);
    record.payload_json.assign(payload_json);
    record.map_id = map_id;
    record.continent.assign(continent.empty() ? "unknown" : continent);
    if (!event_key.empty()) {
        record.record_id = std::string(event_key);
    }
    return EnqueueOwnedRecord(std::move(record));
}

bool CharacterArchiveService::FlushSuppressedGapOwned()
{
    std::string scope_key;
    SuppressedGapState snapshot;
    CharacterArchiveIo io_copy;
    std::filesystem::path archive_root;
    std::function<void()> before_flush;
    {
        std::lock_guard lock(mutex_);
        for (const auto& [key, state] : suppressed_by_scope_) {
            if (state.dirty && state.count > 0) {
                scope_key = key;
                snapshot = state;
                break;
            }
        }
        if (scope_key.empty()) {
            return true;
        }
        io_copy = io_;
        archive_root = archive_root_;
        before_flush = test_before_suppressed_flush_;
        in_flight_ = true;
    }
    if (before_flush) {
        before_flush();
    }
    std::ostringstream line;
    line << "{\"type\":\"gap_summary\",\"gapKind\":\"queue_overflow_suppressed\","
         << "\"count\":" << snapshot.count << ','
         << "\"firstObservedAt\":\"" << EscapeJsonString(snapshot.first_observed_at) << "\","
         << "\"lastObservedAt\":\"" << EscapeJsonString(snapshot.last_observed_at) << "\","
         << "\"captureSessionId\":\"" << EscapeJsonString(snapshot.session_id) << "\","
         << "\"accountUuid\":\"" << EscapeJsonString(snapshot.account_uuid) << "\","
         << "\"characterUuid\":\"" << EscapeJsonString(snapshot.character_uuid) << "\"}";
    const auto appended =
        AppendMetaLine(ResolveRuntimeMetaDir(archive_root), "suppressed_gaps.jsonl", line.str(), io_copy);
    std::lock_guard lock(mutex_);
    in_flight_ = false;
    if (!appended.ok) {
        last_error_ = ArchiveHealthCode::WriteFailed;
        last_error_message_ = appended.message.empty() ? "suppressed gap flush failed" : appended.message;
        if (appended.rollback_failed) {
            write_blocked_ = true;
        }
        return false;
    }
    auto& current = suppressed_by_scope_[scope_key];
    if (current.count == snapshot.count) {
        current.dirty = false;
    }
    else {
        current.dirty = true;
    }
    if (last_error_ == ArchiveHealthCode::WriteFailed) {
        last_error_ = ArchiveHealthCode::Ok;
        last_error_message_.clear();
    }
    return true;
}

bool CharacterArchiveService::PersistMetaOwned(const MetaWork& work)
{
    CharacterArchiveIo io_copy;
    std::filesystem::path archive_root;
    {
        std::lock_guard lock(mutex_);
        io_copy = io_;
        archive_root = archive_root_;
        in_flight_ = true;
    }
    MetaAppendResult appended;
    if (work.kind == MetaWork::Kind::SessionStart || work.kind == MetaWork::Kind::SessionEnd) {
        std::ostringstream line;
        if (work.kind == MetaWork::Kind::SessionStart) {
            line << "{\"type\":\"session_start\",\"captureSessionId\":\""
                 << EscapeJsonString(work.session_id) << "\"}";
        }
        else {
            line << "{\"type\":\"session_end\",\"captureSessionId\":\""
                 << EscapeJsonString(work.session_id) << "\",\"unclean\":"
                 << (work.unclean ? "true" : "false") << "}";
        }
        appended = AppendMetaLine(ResolveRuntimeMetaDir(archive_root), "sessions.jsonl", line.str(), io_copy);
    }
    else {
        const bool account_scope = work.character_uuid.empty();
        if (!IsSafeArchiveUuid(work.account_uuid)
            || (!account_scope && !IsSafeArchiveUuid(work.character_uuid))) {
            std::lock_guard lock(mutex_);
            in_flight_ = false;
            return true;
        }
        std::ostringstream line;
        line << "{\"type\":\"gap\",\"gapKind\":\"" << EscapeJsonString(work.gap_kind) << "\","
             << "\"detail\":\"" << EscapeJsonString(work.detail) << "\","
             << "\"observedAt\":\"" << EscapeJsonString(work.observed_at) << "\","
             << "\"captureSessionId\":\"" << EscapeJsonString(work.session_id) << "\","
             << "\"accountUuid\":\"" << EscapeJsonString(work.account_uuid) << "\","
             << "\"characterUuid\":\"" << EscapeJsonString(work.character_uuid) << "\"}";
        const auto meta_dir = account_scope
            ? ResolveAccountMetaDir(archive_root, work.account_uuid)
            : ResolveCharacterMetaDir(archive_root, work.account_uuid, work.character_uuid);
        appended = AppendMetaLine(meta_dir, "gaps.jsonl", line.str(), io_copy);
    }
    std::lock_guard lock(mutex_);
    in_flight_ = false;
    if (!appended.ok) {
        last_error_ = ArchiveHealthCode::WriteFailed;
        last_error_message_ = appended.message.empty() ? "meta append failed" : appended.message;
        if (appended.rollback_failed) {
            write_blocked_ = true;
        }
        return false;
    }
    if (work.kind == MetaWork::Kind::SessionStart && !work.session_id.empty()) {
        unpaired_sessions_.insert(work.session_id);
        last_known_session_id_ = work.session_id;
    }
    else if (work.kind == MetaWork::Kind::SessionEnd && !work.session_id.empty()) {
        unpaired_sessions_.erase(work.session_id);
        if (work.unclean) {
            unclean_session_ = true;
        }
    }
    if (last_error_ == ArchiveHealthCode::WriteFailed) {
        last_error_ = ArchiveHealthCode::Ok;
        last_error_message_.clear();
    }
    return true;
}

bool CharacterArchiveService::PersistRecordOwned(QueuedRecord& item)
{
    CharacterArchiveIo io_copy;
    StreamCursor cursor;
    CharacterArchiveServiceOptions opts;
    std::function<void()> before;
    std::function<void()> after;
    std::function<void()> before_recover;
    std::filesystem::path archive_root;
    bool needs_recovery = false;
    {
        std::lock_guard lock(mutex_);
        if (write_blocked_ || recovery_pending_) {
            return false;
        }
        if (item.record.sequence.empty()) {
            item.record.sequence = UInt64ToDecimalString(next_sequence_);
            if (!item.user_supplied_record_id) {
                item.record.record_id = MakeRecordId(
                    item.record.stream_id, item.record.capture_session_id, item.record.sequence,
                    item.record.family, item.record.record_type);
            }
            ++next_sequence_;
        }
        auto& existing = stream_cursors_[item.stream_key];
        needs_recovery = !existing.recovered;
        cursor = existing;
        io_copy = io_;
        opts = options_;
        archive_root = archive_root_;
        before = test_before_persist_;
        after = test_after_persist_;
        before_recover = test_before_recover_;
        in_flight_ = true;
    }
    const auto stream_dir =
        item.scope == ArchiveScope::Account
        ? ResolveAccountStreamDir(archive_root, item.record.account_uuid)
        : ResolveCharacterStreamDir(archive_root, item.record.account_uuid, item.record.character_uuid);
    if (needs_recovery) {
        if (before_recover) {
            before_recover();
        }
        const auto recovered = RecoverStreamState(stream_dir, io_copy);
        std::lock_guard lock(mutex_);
        ApplyRecoveryLocked(item.stream_key, recovered);
        if (write_blocked_) {
            in_flight_ = false;
            return false;
        }
        cursor = stream_cursors_[item.stream_key];
    }
    if (before) {
        before();
    }
    if (cursor.records_in_segment >= opts.rotate_after_records) {
        ++cursor.segment_index;
        cursor.records_in_segment = 0;
    }
    const auto appended = AppendRecordToStream(stream_dir, item.record, cursor.segment_index, io_copy);
    if (after) {
        after();
    }
    std::lock_guard lock(mutex_);
    in_flight_ = false;
    if (!appended.ok) {
        last_error_ = ArchiveHealthCode::WriteFailed;
        last_error_message_ = appended.message;
        if (appended.rollback_failed) {
            write_blocked_ = true;
            last_error_message_ = "append rollback failed; writes blocked";
        }
        return false;
    }
    stream_cursors_[item.stream_key] = cursor;
    ++stream_cursors_[item.stream_key].records_in_segment;
    uint64_t seq = 0;
    if (ParseUInt64Decimal(item.record.sequence, &seq) && seq > durable_sequence_) {
        durable_sequence_ = seq;
    }
    if (last_error_ == ArchiveHealthCode::WriteFailed) {
        last_error_ = ArchiveHealthCode::Ok;
        last_error_message_.clear();
    }
    return true;
}

void CharacterArchiveService::RotateOpenSegmentsLocked()
{
    for (auto& [_, cursor] : stream_cursors_) {
        if (cursor.records_in_segment > 0) {
            ++cursor.segment_index;
            cursor.records_in_segment = 0;
        }
    }
}

bool CharacterArchiveService::CaptureDirOwned(
    const CharacterArchiveIo& io,
    const std::filesystem::path& dir,
    std::string_view prefix,
    bool treat_as_observation_segments,
    SealSnapshot* seal,
    std::string* error_message)
{
    if (!io.path_exists || !io.path_exists(dir)) {
        return true;
    }
    std::vector<std::filesystem::path> files;
    if (io.list_files_checked) {
        if (!io.list_files_checked(dir, &files)) {
            if (error_message) {
                *error_message = "list failed during seal";
            }
            return false;
        }
    }
    else if (io.list_files) {
        files = io.list_files(dir);
    }
    else {
        return false;
    }
    for (const auto& path : files) {
        std::string text;
        if (io.read_text_checked) {
            if (!io.read_text_checked(path, &text)) {
                if (error_message) {
                    *error_message = "read failed during seal";
                }
                return false;
            }
        }
        else if (io.read_text) {
            text = io.read_text(path);
        }
        else {
            return false;
        }
        const auto name = path.filename().string();
        if (treat_as_observation_segments && path.extension() == ".jsonl") {
            const auto decoded = DecodeSegmentText(text);
            if (decoded.incompatible_format) {
                if (error_message) {
                    *error_message = "incompatible format in segment";
                }
                return false;
            }
            if (decoded.corrupt_middle) {
                if (error_message) {
                    *error_message = "corrupt observation segment";
                }
                return false;
            }
            for (const auto& record : decoded.records) {
                if (record.format_version != kArchiveFormatVersion) {
                    if (error_message) {
                        *error_message = "incompatible format in segment";
                    }
                    return false;
                }
            }
        }
        else if (IsMetaJsonlFileName(name)) {
            size_t begin = 0;
            while (begin < text.size()) {
                const auto end = text.find('\n', begin);
                if (end == std::string::npos) {
                    if (begin < text.size()) {
                        if (error_message) {
                            *error_message = "truncated meta line";
                        }
                        return false;
                    }
                    break;
                }
                const auto line = text.substr(begin, end - begin);
                if (!line.empty() && !LooksLikeMetaJsonObject(line)) {
                    if (error_message) {
                        *error_message = "invalid meta line";
                    }
                    return false;
                }
                begin = end + 1;
            }
        }
        if (!io.sha256_hex) {
            return false;
        }
        const auto hash = io.sha256_hex(text);
        if (hash.empty() && !text.empty()) {
            if (error_message) {
                *error_message = "hash failed during seal";
            }
            return false;
        }
        SealedFileSnapshot snap;
        snap.absolute_path = path;
        snap.relative_path = std::string(prefix) + name;
        snap.size_bytes = text.size();
        snap.sha256_hex = hash;
        seal->files.push_back(std::move(snap));
    }
    return true;
}

bool CharacterArchiveService::PerformSealOwned(SealSnapshot* out_seal)
{
    std::function<void()> before_seal;
    CharacterArchiveIo io_copy;
    std::filesystem::path archive_root;
    std::string account;
    std::string character;
    uint64_t durable = 0;
    {
        std::lock_guard lock(mutex_);
        before_seal = test_before_seal_snapshot_;
        io_copy = io_;
        archive_root = archive_root_;
        account = seal_account_uuid_;
        character = seal_character_uuid_;
        RotateOpenSegmentsLocked();
        durable = durable_sequence_;
        in_flight_ = true;
    }
    if (before_seal) {
        before_seal();
    }
    SealSnapshot local;
    local.durable_sequence = durable;
    std::string error;
    const bool ok =
        CaptureDirOwned(io_copy, ResolveCharacterStreamDir(archive_root, account, character),
            "streams/character/", true, &local, &error)
        && CaptureDirOwned(io_copy, ResolveAccountStreamDir(archive_root, account), "streams/account/", true,
            &local, &error)
        && CaptureDirOwned(io_copy, ResolveCharacterMetaDir(archive_root, account, character),
            "meta/character/", false, &local, &error)
        && CaptureDirOwned(
            io_copy, ResolveAccountMetaDir(archive_root, account), "meta/account/", false, &local, &error)
        && CaptureDirOwned(
            io_copy, ResolveRuntimeMetaDir(archive_root), "meta/runtime/", false, &local, &error)
        && error.empty();
    {
        std::lock_guard lock(mutex_);
        in_flight_ = false;
        if (!ok) {
            last_error_ = ArchiveHealthCode::ExportFailed;
            last_error_message_ = error.empty() ? "seal capture failed" : error;
        }
        if (out_seal) {
            *out_seal = std::move(local);
        }
    }
    return ok;
}

void CharacterArchiveService::FailSealLocked(std::string_view message)
{
    seal_ok_ = false;
    seal_done_ = true;
    seal_requested_ = false;
    seal_out_ = nullptr;
    seal_account_uuid_.clear();
    seal_character_uuid_.clear();
    last_error_ = ArchiveHealthCode::WriteFailed;
    last_error_message_.assign(message);
}

void CharacterArchiveService::CompleteExportLocked(ArchiveExportResult result)
{
    export_result_ = std::move(result);
    export_done_ = true;
    export_requested_ = false;
}

void CharacterArchiveService::RunWriterPass(bool allow_retry_delay)
{
    while (true) {
        QueuedRecord record_item;
        MetaWork meta_item;
        bool have_record = false;
        bool have_meta = false;
        bool do_seal = false;
        bool do_export = false;
        bool fail_export = false;
        SealSnapshot* seal_ptr = nullptr;
        ExportRequest export_req;
        int retry_ms = kDefaultWriteRetryDelayMs;
        {
            std::unique_lock lock(mutex_);
            if (recovery_pending_) {
                lock.unlock();
                RunStartupRecoveryOwned();
                continue;
            }
            if (!meta_queue_.empty()) {
                meta_item = std::move(meta_queue_.front());
                meta_queue_.pop_front();
                queue_bytes_ -= meta_item.bytes;
                have_meta = true;
            }
            else if (!queue_.empty()) {
                record_item = std::move(queue_.front());
                queue_.pop_front();
                queue_bytes_ -= record_item.bytes;
                have_record = true;
                retry_ms = options_.write_retry_delay_ms;
            }
            else if (HasDirtySuppressedLocked() && !in_flight_ && !recovery_pending_) {
                lock.unlock();
                const bool flushed = FlushSuppressedGapOwned();
                if (!flushed) {
                    std::unique_lock fail_lock(mutex_);
                    if (stop_) {
                        unclean_session_ = true;
                    }
                    if (export_requested_) {
                        ArchiveExportResult failed;
                        failed.status = ArchiveExportStatus::FailedSeal;
                        failed.message = last_error_message_.empty()
                            ? "suppressed gap flush failed during export"
                            : last_error_message_;
                        CompleteExportLocked(std::move(failed));
                        cv_.notify_all();
                    }
                    if (seal_requested_) {
                        FailSealLocked("seal aborted: suppressed gap flush failed");
                        cv_.notify_all();
                    }
                    if (allow_retry_delay && !stop_) {
                        fail_lock.unlock();
                        {
                            std::unique_lock wait_lock(mutex_);
                            cv_.wait_for(wait_lock, std::chrono::milliseconds(retry_ms), [this] {
                                return stop_;
                            });
                        }
                    }
                    break;
                }
                continue;
            }
            else if (export_requested_ && !in_flight_ && !recovery_pending_) {
                if (last_error_ == ArchiveHealthCode::WriteFailed || write_blocked_) {
                    fail_export = true;
                }
                else {
                    do_export = true;
                    export_req = export_request_;
                }
            }
            else if (seal_requested_ && !in_flight_ && !recovery_pending_) {
                if (last_error_ == ArchiveHealthCode::WriteFailed || write_blocked_) {
                    FailSealLocked("seal aborted: durable write failed");
                    cv_.notify_all();
                    break;
                }
                do_seal = true;
                seal_ptr = seal_out_;
            }
            else {
                break;
            }
        }
        if (have_meta) {
            const bool ok = PersistMetaOwned(meta_item);
            if (!ok) {
                std::unique_lock lock(mutex_);
                if (stop_) {
                    unclean_session_ = true;
                    continue;
                }
                queue_bytes_ += meta_item.bytes;
                meta_queue_.push_front(std::move(meta_item));
                if (seal_requested_) {
                    FailSealLocked("seal aborted: meta write failed");
                    cv_.notify_all();
                }
                if (export_requested_) {
                    ArchiveExportResult failed;
                    failed.status = ArchiveExportStatus::FailedSeal;
                    failed.message = "meta write failed during export";
                    CompleteExportLocked(std::move(failed));
                    cv_.notify_all();
                }
                if (allow_retry_delay) {
                    cv_.wait_for(lock, std::chrono::milliseconds(retry_ms), [this] {
                        return stop_;
                    });
                }
                break;
            }
            continue;
        }
        if (have_record) {
            const bool ok = PersistRecordOwned(record_item);
            std::unique_lock lock(mutex_);
            if (!ok) {
                if (stop_) {
                    unclean_session_ = true;
                    last_error_ = ArchiveHealthCode::WriteFailed;
                    last_error_message_ = "discarded undrained record on shutdown";
                    continue;
                }
                queue_.push_front(std::move(record_item));
                queue_bytes_ += queue_.front().bytes;
                if (seal_requested_) {
                    FailSealLocked("seal aborted: durable write failed");
                    cv_.notify_all();
                }
                if (export_requested_) {
                    ArchiveExportResult failed;
                    failed.status = ArchiveExportStatus::FailedSeal;
                    failed.message = last_error_message_.empty() ? "write failed during export"
                                                                : last_error_message_;
                    CompleteExportLocked(std::move(failed));
                    cv_.notify_all();
                }
                if (allow_retry_delay && !seal_requested_ && !export_requested_) {
                    cv_.wait_for(lock, std::chrono::milliseconds(retry_ms), [this] {
                        return stop_;
                    });
                }
                break;
            }
            continue;
        }
        if (fail_export) {
            std::lock_guard lock(mutex_);
            ArchiveExportResult failed;
            failed.status = ArchiveExportStatus::FailedSeal;
            failed.message = last_error_message_.empty() ? "export aborted: write failed"
                                                         : last_error_message_;
            CompleteExportLocked(std::move(failed));
            cv_.notify_all();
            break;
        }
        if (do_export) {
            const auto result = PerformExportOwned(export_req);
            {
                std::lock_guard lock(mutex_);
                CompleteExportLocked(result);
            }
            cv_.notify_all();
            break;
        }
        if (do_seal) {
            const bool ok = PerformSealOwned(seal_ptr);
            {
                std::lock_guard lock(mutex_);
                seal_ok_ = ok;
                seal_done_ = true;
                seal_requested_ = false;
                seal_out_ = nullptr;
                seal_account_uuid_.clear();
                seal_character_uuid_.clear();
            }
            cv_.notify_all();
            break;
        }
    }
}

void CharacterArchiveService::WriterLoop()
{
    RunStartupRecoveryOwned();
    while (true) {
        {
            std::unique_lock lock(mutex_);
            cv_.wait_for(lock, std::chrono::milliseconds(options_.flush_interval_ms), [this] {
                return stop_ || !queue_.empty() || !meta_queue_.empty() || seal_requested_
                    || export_requested_ || HasDirtySuppressedLocked() || recovery_pending_;
            });
            if (stop_ && queue_.empty() && meta_queue_.empty() && !HasDirtySuppressedLocked()
                && !in_flight_ && !seal_requested_ && !export_requested_ && !recovery_pending_) {
                break;
            }
        }
        RunWriterPass(true);
        {
            std::lock_guard lock(mutex_);
            if (stop_ && queue_.empty() && meta_queue_.empty() && !HasDirtySuppressedLocked()
                && !in_flight_ && !seal_requested_ && !export_requested_ && !recovery_pending_) {
                break;
            }
            if (stop_ && last_error_ == ArchiveHealthCode::WriteFailed) {
                queue_.clear();
                queue_bytes_ = 0;
                meta_queue_.clear();
                unclean_session_ = true;
                if (export_requested_) {
                    ArchiveExportResult failed;
                    failed.status = ArchiveExportStatus::FailedSeal;
                    failed.message = "export aborted on shutdown write failure";
                    CompleteExportLocked(std::move(failed));
                }
                if (seal_requested_) {
                    FailSealLocked("seal aborted on shutdown write failure");
                }
                cv_.notify_all();
                break;
            }
        }
    }
}

void CharacterArchiveService::DrainForTests()
{
    if (options_.sync_writer) {
        if (recovery_pending_) {
            RunStartupRecoveryOwned();
        }
        for (;;) {
            {
                std::lock_guard lock(mutex_);
                if (queue_.empty() && meta_queue_.empty() && !HasDirtySuppressedLocked() && !in_flight_) {
                    return;
                }
                if (last_error_ == ArchiveHealthCode::WriteFailed) {
                    return;
                }
            }
            RunWriterPass(false);
        }
    }
    for (;;) {
        {
            std::lock_guard lock(mutex_);
            if (queue_.empty() && meta_queue_.empty() && !HasDirtySuppressedLocked() && !in_flight_
                && !recovery_pending_) {
                break;
            }
            if (last_error_ == ArchiveHealthCode::WriteFailed && !queue_.empty()) {
                break;
            }
        }
        cv_.notify_one();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

bool CharacterArchiveService::SealDurablePrefix(
    std::string_view account_uuid,
    std::string_view character_uuid,
    SealSnapshot* out_seal)
{
    if (options_.sync_writer) {
        DrainForTests();
        {
            std::unique_lock lock(mutex_);
            if (!queue_.empty() || in_flight_ || last_error_ == ArchiveHealthCode::WriteFailed
                || write_blocked_) {
                return false;
            }
            seal_account_uuid_.assign(account_uuid);
            seal_character_uuid_.assign(character_uuid);
            seal_out_ = out_seal;
            seal_requested_ = true;
            seal_done_ = false;
            seal_ok_ = false;
        }
        RunWriterPass(false);
        std::lock_guard lock(mutex_);
        const bool ok = seal_done_ && seal_ok_;
        seal_done_ = false;
        return ok;
    }
    std::unique_lock lock(mutex_);
    if (write_blocked_ || last_error_ == ArchiveHealthCode::WriteFailed) {
        return false;
    }
    seal_account_uuid_.assign(account_uuid);
    seal_character_uuid_.assign(character_uuid);
    seal_out_ = out_seal;
    seal_requested_ = true;
    seal_done_ = false;
    seal_ok_ = false;
    cv_.notify_one();
    cv_.wait(lock, [this] { return seal_done_ || stop_; });
    const bool ok = seal_done_ && seal_ok_;
    seal_done_ = false;
    return ok;
}

bool CharacterArchiveService::RequestExportCharacterArchiveBundle(
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::string_view created_at_utc,
    std::string_view export_uuid,
    std::string_view utc_compact)
{
    if (!IsSafeArchiveUuid(account_uuid) || !IsSafeArchiveUuid(character_uuid)) {
        return false;
    }
    std::lock_guard lock(mutex_);
    if (export_requested_) {
        return false;
    }
    export_request_.account_uuid.assign(account_uuid);
    export_request_.character_uuid.assign(character_uuid);
    export_request_.created_at_utc.assign(created_at_utc);
    export_request_.export_uuid.assign(export_uuid);
    export_request_.utc_compact.assign(utc_compact);
    export_requested_ = true;
    export_done_ = false;
    export_result_ = {};
    if (!options_.sync_writer) {
        cv_.notify_one();
    }
    return true;
}

std::optional<ArchiveExportResult> CharacterArchiveService::PollExportResult()
{
    std::lock_guard lock(mutex_);
    if (!export_done_) {
        return std::nullopt;
    }
    export_done_ = false;
    return export_result_;
}

bool CharacterArchiveService::ExportPending() const
{
    std::lock_guard lock(mutex_);
    return export_requested_ || export_done_;
}

ArchiveExportResult CharacterArchiveService::PerformExportOwned(const ExportRequest& request)
{
    ArchiveExportResult result;
    if (!FlushSuppressedGapOwned()) {
        result.status = ArchiveExportStatus::FailedSeal;
        result.message = "could not flush suppressed gap summary";
        return result;
    }
    CharacterArchiveIo io_copy;
    std::filesystem::path archive_root;
    std::string character_key;
    std::string account_key;
    bool need_character = false;
    bool need_account = false;
    {
        std::lock_guard lock(mutex_);
        if (write_blocked_) {
            result.status = ArchiveExportStatus::FailedSeal;
            result.message = last_error_message_;
            return result;
        }
        character_key = StreamIdFor(ArchiveScope::Character, request.account_uuid, request.character_uuid);
        account_key = StreamIdFor(ArchiveScope::Account, request.account_uuid, "");
        need_character = !stream_cursors_[character_key].recovered;
        need_account = !stream_cursors_[account_key].recovered;
        io_copy = io_;
        archive_root = archive_root_;
        seal_account_uuid_ = request.account_uuid;
        seal_character_uuid_ = request.character_uuid;
    }
    if (need_character) {
        const auto recovered = RecoverStreamState(
            ResolveCharacterStreamDir(archive_root, request.account_uuid, request.character_uuid), io_copy);
        std::lock_guard lock(mutex_);
        ApplyRecoveryLocked(character_key, recovered);
        if (write_blocked_) {
            result.status = ArchiveExportStatus::FailedCorrupt;
            result.message = last_error_message_;
            return result;
        }
    }
    if (need_account) {
        const auto recovered =
            RecoverStreamState(ResolveAccountStreamDir(archive_root, request.account_uuid), io_copy);
        std::lock_guard lock(mutex_);
        ApplyRecoveryLocked(account_key, recovered);
        if (write_blocked_) {
            result.status = ArchiveExportStatus::FailedCorrupt;
            result.message = last_error_message_;
            return result;
        }
    }

    SealSnapshot seal;
    if (!PerformSealOwned(&seal)) {
        std::lock_guard lock(mutex_);
        if (last_error_message_.find("corrupt") != std::string::npos
            || last_error_message_.find("incompatible") != std::string::npos) {
            result.status = ArchiveExportStatus::FailedCorrupt;
        }
        else {
            result.status = ArchiveExportStatus::FailedSeal;
        }
        result.message = last_error_message_.empty() ? "could not seal durable prefix" : last_error_message_;
        return result;
    }

    std::filesystem::path quest_root;
    std::string session_note;
    bool unclean = false;
    {
        std::lock_guard lock(mutex_);
        io_copy = io_;
        quest_root = quest_progress_root_;
        session_note = last_known_session_id_;
        unclean = unclean_session_ || !unpaired_sessions_.empty();
    }

    std::vector<std::pair<std::string, std::string>> files;
    ArchiveExportManifest manifest;
    manifest.created_at_utc = request.created_at_utc;
    manifest.export_uuid = request.export_uuid;
    manifest.account_uuid = request.account_uuid;
    manifest.character_uuid = request.character_uuid;
    manifest.coverage_notes =
        "S1 owned observations + S2-A inventory + S2-B account storage; DATA_CAPTURE_READY=NOT_READY; missing combat (not_audited); later slices: skillbar, position, NPC/social; foggrid uint32 sample only";
    manifest.sequence_to = seal.durable_sequence;
    manifest.sequence_from = seal.durable_sequence == 0 ? 0 : 1;
    manifest.durable_watermark = UInt64ToDecimalString(seal.durable_sequence);
    if (!session_note.empty()) {
        manifest.coverage_notes += " lastSession=" + session_note;
    }
    if (unclean) {
        manifest.coverage_notes += " uncleanSession=true";
    }
    {
        std::lock_guard lock(mutex_);
        const auto total = TotalSuppressedCountLocked();
        if (total > 0) {
            manifest.coverage_notes += " suppressedGaps=" + std::to_string(total);
            manifest.coverage_notes +=
                " suppressedScopes=" + std::to_string(suppressed_by_scope_.size());
        }
    }

    for (const auto& sealed : seal.files) {
        std::string text;
        if (io_copy.read_text_checked) {
            if (!io_copy.read_text_checked(sealed.absolute_path, &text)) {
                result.status = ArchiveExportStatus::FailedRead;
                result.message = "sealed file read failed";
                return result;
            }
        }
        else if (io_copy.read_text) {
            text = io_copy.read_text(sealed.absolute_path);
        }
        else {
            result.status = ArchiveExportStatus::FailedRead;
            return result;
        }
        if (text.size() != sealed.size_bytes) {
            result.status = ArchiveExportStatus::FailedCorrupt;
            result.message = "sealed file size changed";
            return result;
        }
        const auto hash = io_copy.sha256_hex ? io_copy.sha256_hex(text) : std::string{};
        if (hash != sealed.sha256_hex) {
            result.status = ArchiveExportStatus::FailedCorrupt;
            result.message = "sealed file hash mismatch";
            return result;
        }
        ArchiveExportFileEntry entry;
        entry.relative_path = sealed.relative_path;
        entry.size_bytes = sealed.size_bytes;
        entry.sha256_hex = sealed.sha256_hex;
        files.emplace_back(sealed.relative_path, text);
        manifest.files.push_back(std::move(entry));
    }

    const auto coverage = EncodeCoverageJson(manifest.coverage_notes, "NOT_READY");
    files.emplace_back("coverage.json", coverage);
    ArchiveExportFileEntry coverage_entry;
    coverage_entry.relative_path = "coverage.json";
    coverage_entry.size_bytes = coverage.size();
    coverage_entry.sha256_hex = io_copy.sha256_hex ? io_copy.sha256_hex(coverage) : std::string{};
    if (coverage_entry.sha256_hex.empty()) {
        result.status = ArchiveExportStatus::FailedHash;
        return result;
    }
    manifest.files.push_back(coverage_entry);
    files.emplace_back("manifest.json", EncodeManifestJson(manifest));

    const auto parent = quest_root / L"exports" / request.account_uuid / request.character_uuid / L"archive";
    const auto published =
        PublishExportBundle(parent, request.utc_compact, request.export_uuid, files, io_copy);
    if (!published.ok) {
        result.status = ArchiveExportStatus::FailedPublish;
        result.message = published.message;
        return result;
    }
    result.status = ArchiveExportStatus::Ok;
    result.bundle_path = published.final_path;
    result.message = "ok";
    return result;
}

ArchiveExportResult CharacterArchiveService::ExportCharacterArchiveBundle(
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::string_view created_at_utc,
    std::string_view export_uuid,
    std::string_view utc_compact)
{
    if (options_.sync_writer) {
        ExportRequest request;
        request.account_uuid.assign(account_uuid);
        request.character_uuid.assign(character_uuid);
        request.created_at_utc.assign(created_at_utc);
        request.export_uuid.assign(export_uuid);
        request.utc_compact.assign(utc_compact);
        DrainForTests();
        {
            std::lock_guard lock(mutex_);
            if (write_blocked_ || last_error_ == ArchiveHealthCode::WriteFailed
                || !queue_.empty() || !meta_queue_.empty() || in_flight_) {
                ArchiveExportResult failed;
                failed.status = ArchiveExportStatus::FailedSeal;
                failed.message = last_error_message_.empty() ? "could not drain before export"
                                                             : last_error_message_;
                return failed;
            }
        }
        return PerformExportOwned(request);
    }
    if (!RequestExportCharacterArchiveBundle(
            account_uuid, character_uuid, created_at_utc, export_uuid, utc_compact)) {
        ArchiveExportResult result;
        result.status = ArchiveExportStatus::FailedSeal;
        result.message = "export already pending";
        return result;
    }
    std::unique_lock lock(mutex_);
    cv_.wait(lock, [this] { return export_done_ || stop_; });
    export_done_ = false;
    return export_result_;
}

ArchiveHealthSnapshot CharacterArchiveService::Health() const
{
    std::lock_guard lock(mutex_);
    ArchiveHealthSnapshot snap;
    snap.collecting = collecting_;
    snap.writer_running = writer_started_ && !options_.sync_writer;
    snap.paused = paused_;
    snap.pending_records = queue_.size() + meta_queue_.size();
    snap.pending_bytes = queue_bytes_;
    snap.durable_sequence = durable_sequence_;
    snap.last_enqueued_sequence = next_sequence_ == 0 ? 0 : next_sequence_ - 1;
    size_t historical_unpaired = unpaired_sessions_.size();
    if (!capture_session_id_.empty() && unpaired_sessions_.contains(capture_session_id_)
        && historical_unpaired > 0) {
        --historical_unpaired;
    }
    const bool unclean = unclean_session_ || historical_unpaired > 0;
    if (write_blocked_) {
        snap.last_error = ArchiveHealthCode::CorruptSegment;
    }
    else if (last_error_ == ArchiveHealthCode::WriteFailed) {
        snap.last_error = ArchiveHealthCode::WriteFailed;
    }
    else if (unclean) {
        snap.last_error = ArchiveHealthCode::UncleanSession;
    }
    else {
        snap.last_error = last_error_;
    }
    snap.last_error_message = last_error_message_;
    snap.active_session_id = capture_session_id_;
    snap.coverage_summary = "S1 owned + S2-A inventory + S2-B account storage; DATA_CAPTURE_READY=NOT_READY; missing combat (not_audited); later slices: skillbar, position, NPC/social; foggrid uint32 sample only";
    if (recovery_pending_) {
        snap.coverage_summary += "; recovery_pending=true";
    }
    const auto total_suppressed = TotalSuppressedCountLocked();
    if (total_suppressed > 0) {
        snap.coverage_summary += "; suppressed_gaps=" + std::to_string(total_suppressed);
        snap.coverage_summary +=
            "; suppressed_scopes=" + std::to_string(suppressed_by_scope_.size());
        for (const auto& [key, state] : suppressed_by_scope_) {
            snap.coverage_summary += "; scope[" + key + "]=" + std::to_string(state.count);
        }
    }
    if (unclean) {
        snap.coverage_summary += "; uncleanSession=true";
    }
    if (historical_unpaired > 0) {
        snap.coverage_summary += "; unpaired_sessions=" + std::to_string(historical_unpaired);
    }
    return snap;
}

StreamReadResult CharacterArchiveService::ReadCharacterStreamForTests(
    std::string_view account_uuid,
    std::string_view character_uuid) const
{
    return ReadStreamPrefix(ResolveCharacterStreamDir(archive_root_, account_uuid, character_uuid), io_);
}

StreamReadResult CharacterArchiveService::ReadAccountStreamForTests(std::string_view account_uuid) const
{
    return ReadStreamPrefix(ResolveAccountStreamDir(archive_root_, account_uuid), io_);
}

}
