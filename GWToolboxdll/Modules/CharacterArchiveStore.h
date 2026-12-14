#pragma once

#include <Modules/CharacterArchiveCodec.h>
#include <Modules/CharacterArchiveTypes.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace QuestProgress::Archive {

struct CharacterArchiveIo {
    std::function<bool(const std::filesystem::path&)> ensure_directory;
    std::function<std::string(const std::filesystem::path&)> read_text;
    std::function<bool(const std::filesystem::path&)> path_exists;
    std::function<bool(const std::filesystem::path&, std::string_view)> append_text;
    std::function<bool(const std::filesystem::path&, std::string_view)> write_text;
    std::function<bool(const std::filesystem::path&, const std::filesystem::path&)> copy_file;
    std::function<bool(const std::filesystem::path&, const std::filesystem::path&)> rename_replace;
    std::function<bool(const std::filesystem::path&)> remove_path;
    std::function<bool(const std::filesystem::path&, uint64_t)> truncate_file;
    std::function<std::vector<std::filesystem::path>(const std::filesystem::path&)> list_files;
    std::function<std::string(std::string_view)> sha256_hex;
    std::function<bool(const std::filesystem::path&, std::string*)> read_text_checked;
    std::function<bool(const std::filesystem::path&, std::vector<std::filesystem::path>*)> list_files_checked;
    std::function<bool(const std::filesystem::path&, std::vector<std::filesystem::path>*)> list_entries_checked;
};

[[nodiscard]] CharacterArchiveIo MakeRealCharacterArchiveIo(
    std::function<std::string(std::string_view)> sha256_hex);

[[nodiscard]] bool ListFilesChecked(const std::filesystem::path& dir, std::vector<std::filesystem::path>* out);
[[nodiscard]] bool ListEntriesChecked(const std::filesystem::path& dir, std::vector<std::filesystem::path>* out);

[[nodiscard]] bool IsSafeArchiveUuid(std::string_view value);
[[nodiscard]] std::filesystem::path ResolveArchiveRoot(const std::filesystem::path& quest_progress_root);
[[nodiscard]] std::filesystem::path ResolveCharacterStreamDir(
    const std::filesystem::path& archive_root,
    std::string_view account_uuid,
    std::string_view character_uuid);
[[nodiscard]] std::filesystem::path ResolveAccountStreamDir(
    const std::filesystem::path& archive_root,
    std::string_view account_uuid);
[[nodiscard]] std::filesystem::path ResolveCharacterMetaDir(
    const std::filesystem::path& archive_root,
    std::string_view account_uuid,
    std::string_view character_uuid);
[[nodiscard]] std::filesystem::path ResolveAccountMetaDir(
    const std::filesystem::path& archive_root,
    std::string_view account_uuid);
[[nodiscard]] std::filesystem::path ResolveRuntimeMetaDir(const std::filesystem::path& archive_root);
[[nodiscard]] std::string MakeSegmentFileName(uint64_t segment_index);

struct StreamAppendResult {
    bool ok = false;
    bool already_durable = false;
    bool rollback_failed = false;
    std::filesystem::path segment_path;
    std::string message;
};

[[nodiscard]] StreamAppendResult AppendRecordToStream(
    const std::filesystem::path& stream_dir,
    const ArchiveRecord& record,
    uint64_t segment_index,
    const CharacterArchiveIo& io);

struct StreamReadResult {
    bool ok = false;
    bool truncated_tail = false;
    bool unclean_session = false;
    bool corrupt_middle = false;
    bool io_error = false;
    bool incompatible_format = false;
    size_t corrupt_line_count = 0;
    std::vector<ArchiveRecord> records;
    std::string message;
};

[[nodiscard]] StreamReadResult ReadStreamPrefix(
    const std::filesystem::path& stream_dir,
    const CharacterArchiveIo& io);

struct StreamRecoveryState {
    uint64_t next_sequence = 1;
    uint64_t durable_sequence = 0;
    uint64_t segment_index = 1;
    uint64_t records_in_segment = 0;
    bool truncated_tail = false;
    bool corrupt_middle = false;
    bool io_error = false;
    bool incompatible_format = false;
    bool write_blocked = false;
};

[[nodiscard]] StreamRecoveryState RecoverStreamState(
    const std::filesystem::path& stream_dir,
    const CharacterArchiveIo& io);

struct BundlePublishResult {
    bool ok = false;
    std::filesystem::path final_path;
    std::string message;
};

[[nodiscard]] BundlePublishResult PublishExportBundle(
    const std::filesystem::path& parent_archive_export_dir,
    std::string_view utc_compact,
    std::string_view export_uuid,
    const std::vector<std::pair<std::string, std::string>>& relative_path_to_contents,
    const CharacterArchiveIo& io);

struct MetaAppendResult {
    bool ok = false;
    bool already_durable = false;
    bool rollback_failed = false;
    std::string message;
};

[[nodiscard]] MetaAppendResult AppendMetaLine(
    const std::filesystem::path& meta_dir,
    std::string_view file_name,
    std::string_view line,
    const CharacterArchiveIo& io);

[[nodiscard]] bool IsMetaJsonlFileName(std::string_view name);
[[nodiscard]] bool LooksLikeMetaJsonObject(std::string_view line);

}
