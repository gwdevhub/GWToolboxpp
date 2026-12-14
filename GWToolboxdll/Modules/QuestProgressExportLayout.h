#pragma once

#include <Modules/QuestProgressJsonCodec.h>
#include <Modules/QuestSessionIdentity.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

namespace QuestProgress {

struct CharacterExportLayout {
    std::string account_uuid;
    std::string character_uuid;
    std::filesystem::path character_root;
    std::filesystem::path latest_path;
    std::filesystem::path history_dir;
    std::filesystem::path last_content_path;
    std::filesystem::path last_file_path;
};

enum class CharacterExportWriteStatus {
    SkippedUnchanged = 0,
    Written,
    RejectedIdentity,
    FailedCreateDirs,
    FailedWriteHistory,
    FailedPublishLatest,
    FailedWriteMetadata,
};

struct CharacterExportWriteResult {
    CharacterExportWriteStatus status = CharacterExportWriteStatus::RejectedIdentity;
    std::filesystem::path history_path;
    std::filesystem::path latest_path;
    std::string message;
};

enum class ExclusiveWriteStatus {
    Ok = 0,
    AlreadyExists,
    Failed,
};

struct ExclusiveWriteResult {
    ExclusiveWriteStatus status = ExclusiveWriteStatus::Failed;
    unsigned long win_error = 0;
    std::string message;
};

struct CharacterExportFileHooks {
    std::function<HANDLE(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE)> create_file =
        ::CreateFileW;
    std::function<BOOL(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED)> write_file = ::WriteFile;
    std::function<BOOL(HANDLE)> flush_file_buffers = ::FlushFileBuffers;
    std::function<BOOL(HANDLE)> close_handle = ::CloseHandle;
    std::function<BOOL(LPCWSTR, LPCWSTR, DWORD)> move_file_ex = ::MoveFileExW;
    std::function<BOOL(LPCWSTR)> delete_file = ::DeleteFileW;
    std::function<DWORD()> get_last_error = ::GetLastError;
};

struct CharacterExportIo {
    std::function<bool(const std::filesystem::path&)> ensure_directory;
    std::function<std::string(const std::filesystem::path&)> read_text;
    std::function<bool(const std::filesystem::path&)> path_exists;
    std::function<ExclusiveWriteResult(const std::filesystem::path&, std::string_view)> write_text_exclusive;
    std::function<bool(const std::filesystem::path&, std::string_view, const std::filesystem::path&)>
        write_atomic_utf8;
    std::function<bool(const std::filesystem::path&, std::string_view)> write_text;
    std::function<std::string(std::string_view)> sha256_hex;
};

[[nodiscard]] bool IsSafeUuidPathComponent(std::string_view value);

[[nodiscard]] std::optional<CharacterExportLayout> ResolveCharacterExportLayout(
    const std::filesystem::path& quest_progress_root,
    std::string_view character_key);

[[nodiscard]] std::string CompactUtcForFilename(std::string_view exported_at_utc);

[[nodiscard]] std::filesystem::path MakeHistoryFileName(
    std::string_view utc_compact,
    std::string_view unique_suffix,
    unsigned collision_index);

[[nodiscard]] bool ShouldSkipUnchangedCharacterExport(
    const CharacterExportLayout& layout,
    std::string_view content_fingerprint,
    const CharacterExportIo& io);

[[nodiscard]] ExclusiveWriteResult WriteHistoryBytesExclusive(
    const std::filesystem::path& final_path,
    std::string_view utf8,
    const CharacterExportFileHooks& hooks = {});

[[nodiscard]] bool WriteSidecarBytes(
    const std::filesystem::path& path,
    std::string_view utf8,
    const CharacterExportFileHooks& hooks = {});

[[nodiscard]] CharacterExportIo MakeRealCharacterExportIo(
    std::function<std::string(std::string_view)> sha256_hex,
    CharacterExportFileHooks hooks = {});

[[nodiscard]] CharacterExportWriteResult WriteCharacterContractExport(
    const CharacterExportLayout& layout,
    std::string_view utf8_json,
    std::string_view content_fingerprint,
    std::string_view utc_compact,
    std::string_view unique_suffix,
    const CharacterExportIo& io);

}
