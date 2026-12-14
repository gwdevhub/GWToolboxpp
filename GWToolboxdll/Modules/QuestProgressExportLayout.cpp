#include <Modules/QuestProgressExportLayout.h>
#include <Utils/AtomicJsonFile.h>

#include <fstream>
#include <system_error>

namespace QuestProgress {
namespace {

std::string TrimAscii(std::string_view value)
{
    size_t begin = 0;
    while (begin < value.size()
        && (value[begin] == ' ' || value[begin] == '\t' || value[begin] == '\r' || value[begin] == '\n')) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin
        && (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r' || value[end - 1] == '\n')) {
        --end;
    }
    return std::string(value.substr(begin, end - begin));
}

std::string ReadTextFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool EnsureDirectory(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return !ec && std::filesystem::is_directory(path, ec);
}

bool PathExists(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::exists(path, ec) && !ec;
}

bool HasTraversalOrSeparator(std::string_view value)
{
    return value.find('/') != std::string_view::npos
        || value.find('\\') != std::string_view::npos
        || value.find("..") != std::string_view::npos
        || value == "."
        || value == "..";
}

bool WriteAllBytes(HANDLE handle, std::string_view utf8, const CharacterExportFileHooks& hooks, unsigned long* win_error)
{
    const auto* data = reinterpret_cast<const BYTE*>(utf8.data());
    auto remaining = static_cast<DWORD>(utf8.size());
    auto offset = 0u;
    while (remaining > 0) {
        DWORD written = 0;
        if (!hooks.write_file(handle, data + offset, remaining, &written, nullptr)) {
            if (win_error) {
                *win_error = hooks.get_last_error();
            }
            return false;
        }
        if (written == 0) {
            if (win_error) {
                *win_error = ERROR_WRITE_FAULT;
            }
            return false;
        }
        offset += written;
        remaining -= written;
    }
    return true;
}

bool DeletePathBestEffort(const std::wstring& native, const CharacterExportFileHooks& hooks)
{
    if (hooks.delete_file(native.c_str())) {
        return true;
    }
    const auto err = hooks.get_last_error();
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

} // namespace

bool IsSafeUuidPathComponent(std::string_view value)
{
    if (HasTraversalOrSeparator(value)) {
        return false;
    }
    return IsValidNormalizedAccountKey(value) && value != "00000000-0000-0000-0000-000000000000";
}

std::optional<CharacterExportLayout> ResolveCharacterExportLayout(
    const std::filesystem::path& quest_progress_root,
    std::string_view character_key)
{
    if (!IsValidPersistentCharacterKey(character_key)) {
        return std::nullopt;
    }
    const auto slash = character_key.find('/');
    const auto account = character_key.substr(0, slash);
    const auto character = character_key.substr(slash + 1);
    if (!IsSafeUuidPathComponent(account) || !IsSafeUuidPathComponent(character)) {
        return std::nullopt;
    }

    CharacterExportLayout layout;
    layout.account_uuid.assign(account);
    layout.character_uuid.assign(character);
    layout.character_root = quest_progress_root / L"exports" / layout.account_uuid / layout.character_uuid;
    layout.latest_path = layout.character_root / L"quest_progress_contract_v1.json";
    layout.history_dir = layout.character_root / L"history";
    layout.last_content_path = layout.character_root / L"last_content.sha256";
    layout.last_file_path = layout.character_root / L"last_file.sha256";
    return layout;
}

std::string CompactUtcForFilename(std::string_view exported_at_utc)
{
    std::string out;
    out.reserve(20);
    for (const auto ch : exported_at_utc) {
        if ((ch >= '0' && ch <= '9') || ch == 'T' || ch == 'Z') {
            out.push_back(ch);
        }
    }
    return out.empty() ? "unknown" : out;
}

std::filesystem::path MakeHistoryFileName(
    std::string_view utc_compact,
    std::string_view unique_suffix,
    unsigned collision_index)
{
    std::string name = "quest_progress_contract_v1_";
    name.append(utc_compact);
    name.push_back('_');
    name.append(unique_suffix);
    if (collision_index > 0) {
        name.push_back('_');
        name.append(std::to_string(collision_index));
    }
    name.append(".json");
    return std::filesystem::path(name);
}

bool ShouldSkipUnchangedCharacterExport(
    const CharacterExportLayout& layout,
    std::string_view content_fingerprint,
    const CharacterExportIo& io)
{
    if (!io.read_text || !io.path_exists || !io.sha256_hex || content_fingerprint.empty()) {
        return false;
    }
    if (!io.path_exists(layout.latest_path)) {
        return false;
    }
    const auto latest = io.read_text(layout.latest_path);
    if (latest.empty()) {
        return false;
    }
    const auto previous_content = TrimAscii(io.read_text(layout.last_content_path));
    const auto previous_file = TrimAscii(io.read_text(layout.last_file_path));
    if (previous_content.empty() || previous_file.empty()) {
        return false;
    }
    if (previous_content != content_fingerprint) {
        return false;
    }
    const auto latest_hash = io.sha256_hex(latest);
    return !latest_hash.empty() && latest_hash == previous_file;
}

ExclusiveWriteResult WriteHistoryBytesExclusive(
    const std::filesystem::path& final_path,
    std::string_view utf8,
    const CharacterExportFileHooks& hooks)
{
    ExclusiveWriteResult result;
    const auto final_w = final_path.wstring();
    const auto tmp_w = final_w + L".partial";

    const HANDLE handle = hooks.create_file(
        tmp_w.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        result.status = ExclusiveWriteStatus::Failed;
        result.win_error = hooks.get_last_error();
        result.message = "history temp create failed";
        return result;
    }

    unsigned long write_error = 0;
    if (!WriteAllBytes(handle, utf8, hooks, &write_error)) {
        hooks.close_handle(handle);
        DeletePathBestEffort(tmp_w, hooks);
        result.status = ExclusiveWriteStatus::Failed;
        result.win_error = write_error;
        result.message = "history write failed";
        return result;
    }

    if (!hooks.flush_file_buffers(handle)) {
        result.win_error = hooks.get_last_error();
        hooks.close_handle(handle);
        DeletePathBestEffort(tmp_w, hooks);
        result.status = ExclusiveWriteStatus::Failed;
        result.message = "history flush failed";
        return result;
    }

    if (!hooks.close_handle(handle)) {
        result.win_error = hooks.get_last_error();
        DeletePathBestEffort(tmp_w, hooks);
        result.status = ExclusiveWriteStatus::Failed;
        result.message = "history close failed";
        return result;
    }

    if (!hooks.move_file_ex(tmp_w.c_str(), final_w.c_str(), MOVEFILE_WRITE_THROUGH)) {
        result.win_error = hooks.get_last_error();
        const auto cleaned = DeletePathBestEffort(tmp_w, hooks);
        const auto name_taken =
            result.win_error == ERROR_ALREADY_EXISTS || result.win_error == ERROR_FILE_EXISTS;
        if (name_taken && cleaned) {
            result.status = ExclusiveWriteStatus::AlreadyExists;
            result.message = "history name already exists";
            return result;
        }
        result.status = ExclusiveWriteStatus::Failed;
        if (name_taken) {
            result.message = "history name already exists; temp cleanup failed";
        }
        else {
            result.message = cleaned ? "history publish failed" : "history publish failed; temp cleanup failed";
        }
        return result;
    }

    result.status = ExclusiveWriteStatus::Ok;
    result.message = "written";
    return result;
}

bool WriteSidecarBytes(
    const std::filesystem::path& path,
    std::string_view utf8,
    const CharacterExportFileHooks& hooks)
{
    const auto native = path.wstring();
    const HANDLE handle = hooks.create_file(
        native.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }

    unsigned long write_error = 0;
    if (!WriteAllBytes(handle, utf8, hooks, &write_error)) {
        hooks.close_handle(handle);
        return false;
    }
    if (!hooks.flush_file_buffers(handle)) {
        hooks.close_handle(handle);
        return false;
    }
    if (!hooks.close_handle(handle)) {
        return false;
    }
    return true;
}

CharacterExportIo MakeRealCharacterExportIo(
    std::function<std::string(std::string_view)> sha256_hex,
    CharacterExportFileHooks hooks)
{
    CharacterExportIo io;
    io.ensure_directory = EnsureDirectory;
    io.read_text = ReadTextFile;
    io.path_exists = PathExists;
    io.write_text_exclusive = [hooks](const std::filesystem::path& path, std::string_view contents) {
        return WriteHistoryBytesExclusive(path, contents, hooks);
    };
    io.write_atomic_utf8 = [](const std::filesystem::path& primary, std::string_view utf8,
                               const std::filesystem::path& backup) {
        return AtomicJson::WriteAtomicUtf8(primary, backup, utf8).ok;
    };
    io.write_text = [hooks](const std::filesystem::path& path, std::string_view contents) {
        return WriteSidecarBytes(path, contents, hooks);
    };
    io.sha256_hex = std::move(sha256_hex);
    return io;
}

CharacterExportWriteResult WriteCharacterContractExport(
    const CharacterExportLayout& layout,
    std::string_view utf8_json,
    std::string_view content_fingerprint,
    std::string_view utc_compact,
    std::string_view unique_suffix,
    const CharacterExportIo& io)
{
    CharacterExportWriteResult result;
    result.latest_path = layout.latest_path;
    if (layout.account_uuid.empty() || layout.character_uuid.empty()
        || !IsSafeUuidPathComponent(layout.account_uuid)
        || !IsSafeUuidPathComponent(layout.character_uuid)) {
        result.status = CharacterExportWriteStatus::RejectedIdentity;
        result.message = "invalid export identity";
        return result;
    }
    if (!io.ensure_directory || !io.write_text_exclusive || !io.write_atomic_utf8 || !io.write_text
        || !io.sha256_hex || !io.path_exists || !io.read_text) {
        result.status = CharacterExportWriteStatus::FailedCreateDirs;
        result.message = "export io incomplete";
        return result;
    }
    if (utf8_json.empty() || content_fingerprint.empty()) {
        result.status = CharacterExportWriteStatus::FailedWriteHistory;
        result.message = "empty export payload";
        return result;
    }

    if (ShouldSkipUnchangedCharacterExport(layout, content_fingerprint, io)) {
        result.status = CharacterExportWriteStatus::SkippedUnchanged;
        result.message = "unchanged";
        return result;
    }

    if (!io.ensure_directory(layout.character_root) || !io.ensure_directory(layout.history_dir)) {
        result.status = CharacterExportWriteStatus::FailedCreateDirs;
        result.message = "could not create character export folders";
        return result;
    }

    std::filesystem::path history_path;
    bool history_ok = false;
    ExclusiveWriteResult last_history;
    for (unsigned collision = 0; collision < 64; ++collision) {
        history_path = layout.history_dir / MakeHistoryFileName(utc_compact, unique_suffix, collision);
        last_history = io.write_text_exclusive(history_path, utf8_json);
        if (last_history.status == ExclusiveWriteStatus::Ok) {
            history_ok = true;
            break;
        }
        if (last_history.status == ExclusiveWriteStatus::AlreadyExists) {
            continue;
        }
        result.status = CharacterExportWriteStatus::FailedWriteHistory;
        result.message = last_history.message.empty() ? "could not write history export" : last_history.message;
        return result;
    }
    if (!history_ok) {
        result.status = CharacterExportWriteStatus::FailedWriteHistory;
        result.message = last_history.message.empty() ? "could not write history export" : last_history.message;
        return result;
    }
    result.history_path = history_path;

    const auto backup = layout.character_root / L"quest_progress_contract_v1.json.bak";
    if (!io.write_atomic_utf8(layout.latest_path, utf8_json, backup)) {
        result.status = CharacterExportWriteStatus::FailedPublishLatest;
        result.message = "could not publish latest export";
        return result;
    }

    const auto file_fingerprint = io.sha256_hex(utf8_json);
    if (file_fingerprint.empty()
        || !io.write_text(layout.last_content_path, content_fingerprint)
        || !io.write_text(layout.last_file_path, file_fingerprint)) {
        result.status = CharacterExportWriteStatus::FailedWriteMetadata;
        result.message = "could not write export fingerprint sidecars";
        return result;
    }

    result.status = CharacterExportWriteStatus::Written;
    result.message = "written";
    return result;
}

}
