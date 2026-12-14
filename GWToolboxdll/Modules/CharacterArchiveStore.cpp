#include <Modules/CharacterArchiveStore.h>
#include <Modules/QuestProgressExportLayout.h>
#include <Modules/QuestSessionIdentity.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <system_error>

namespace QuestProgress::Archive {
namespace {

std::filesystem::path WinLongPath(const std::filesystem::path& path)
{
    std::error_code ec;
    const auto abs = std::filesystem::absolute(path, ec);
    auto s = (ec ? path : abs).wstring();
    for (auto& ch : s) {
        if (ch == L'/') {
            ch = L'\\';
        }
    }
    if (s.rfind(L"\\\\?\\", 0) == 0) {
        return std::filesystem::path(std::move(s));
    }
    if (s.rfind(L"\\\\", 0) == 0) {
        return std::filesystem::path(L"\\\\?\\UNC\\" + s.substr(2));
    }
    return std::filesystem::path(L"\\\\?\\" + s);
}

std::string ReadTextFile(const std::filesystem::path& path)
{
    std::ifstream in(WinLongPath(path), std::ios::binary);
    if (!in) {
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool EnsureDirectory(const std::filesystem::path& path)
{
    std::error_code ec;
    const auto long_path = WinLongPath(path);
    std::filesystem::create_directories(long_path, ec);
    return !ec && std::filesystem::is_directory(long_path, ec);
}

bool PathExists(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::exists(WinLongPath(path), ec) && !ec;
}

bool AppendTextFile(const std::filesystem::path& path, std::string_view contents)
{
    std::ofstream out(WinLongPath(path), std::ios::binary | std::ios::app);
    if (!out) {
        return false;
    }
    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    out.flush();
    out.close();
    return !out.fail();
}

bool WriteTextFile(const std::filesystem::path& path, std::string_view contents)
{
    std::ofstream out(WinLongPath(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    out.flush();
    out.close();
    return !out.fail();
}

bool CopyFileBytes(const std::filesystem::path& from, const std::filesystem::path& to)
{
    std::error_code ec;
    std::filesystem::copy_file(
        WinLongPath(from), WinLongPath(to), std::filesystem::copy_options::overwrite_existing, ec);
    return !ec;
}

bool RenameNoReplace(const std::filesystem::path& from, const std::filesystem::path& to)
{
    const auto from_w = WinLongPath(from).wstring();
    const auto to_w = WinLongPath(to).wstring();
    return MoveFileExW(from_w.c_str(), to_w.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
}

bool RemovePath(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::remove_all(WinLongPath(path), ec);
    return !ec;
}

bool TruncateFile(const std::filesystem::path& path, uint64_t size)
{
    const auto long_path = WinLongPath(path);
    std::fstream file(long_path, std::ios::binary | std::ios::in | std::ios::out);
    if (!file) {
        return false;
    }
    file.close();
    std::error_code ec;
    std::filesystem::resize_file(long_path, static_cast<std::uintmax_t>(size), ec);
    return !ec;
}

} // namespace

bool ListFilesChecked(const std::filesystem::path& dir, std::vector<std::filesystem::path>* out)
{
    if (!out) {
        return false;
    }
    out->clear();
    std::error_code ec;
    const auto long_dir = WinLongPath(dir);
    const bool exists = std::filesystem::exists(long_dir, ec);
    if (ec) {
        return false;
    }
    if (!exists) {
        return true;
    }
    std::filesystem::directory_iterator it(long_dir, ec);
    if (ec) {
        return false;
    }
    const std::filesystem::directory_iterator end;
    while (it != end) {
        if (ec) {
            return false;
        }
        std::error_code file_ec;
        if (it->is_regular_file(file_ec)) {
            out->push_back(it->path());
        }
        else if (file_ec) {
            return false;
        }
        it.increment(ec);
    }
    if (ec) {
        return false;
    }
    std::sort(out->begin(), out->end());
    return true;
}

bool ListEntriesChecked(const std::filesystem::path& dir, std::vector<std::filesystem::path>* out)
{
    if (!out) {
        return false;
    }
    out->clear();
    std::error_code ec;
    const auto long_dir = WinLongPath(dir);
    const bool exists = std::filesystem::exists(long_dir, ec);
    if (ec) {
        return false;
    }
    if (!exists) {
        return true;
    }
    std::filesystem::directory_iterator it(long_dir, ec);
    if (ec) {
        return false;
    }
    const std::filesystem::directory_iterator end;
    while (it != end) {
        if (ec) {
            return false;
        }
        std::error_code entry_ec;
        const bool is_file = it->is_regular_file(entry_ec);
        if (entry_ec) {
            return false;
        }
        const bool is_dir = it->is_directory(entry_ec);
        if (entry_ec) {
            return false;
        }
        if (is_file || is_dir) {
            out->push_back(it->path());
        }
        it.increment(ec);
    }
    if (ec) {
        return false;
    }
    std::sort(out->begin(), out->end());
    return true;
}

namespace {

std::vector<std::filesystem::path> ListFiles(const std::filesystem::path& dir)
{
    std::vector<std::filesystem::path> out;
    (void)ListFilesChecked(dir, &out);
    return out;
}

std::vector<std::filesystem::path> ListEntries(const std::filesystem::path& dir)
{
    std::vector<std::filesystem::path> out;
    (void)ListEntriesChecked(dir, &out);
    return out;
}

} // namespace

CharacterArchiveIo MakeRealCharacterArchiveIo(std::function<std::string(std::string_view)> sha256_hex)
{
    CharacterArchiveIo io;
    io.ensure_directory = EnsureDirectory;
    io.read_text = ReadTextFile;
    io.path_exists = PathExists;
    io.append_text = AppendTextFile;
    io.write_text = WriteTextFile;
    io.copy_file = CopyFileBytes;
    io.rename_replace = RenameNoReplace;
    io.remove_path = RemovePath;
    io.truncate_file = TruncateFile;
    io.list_files = ListFiles;
    io.sha256_hex = std::move(sha256_hex);
    io.read_text_checked = [](const std::filesystem::path& path, std::string* out) {
        if (!out) {
            return false;
        }
        std::ifstream in(WinLongPath(path), std::ios::binary);
        if (!in) {
            return false;
        }
        *out = std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return static_cast<bool>(in) || in.eof();
    };
    io.list_files_checked = ListFilesChecked;
    io.list_entries_checked = ListEntriesChecked;
    return io;
}

bool IsSafeArchiveUuid(std::string_view value)
{
    return IsSafeUuidPathComponent(value);
}

std::filesystem::path ResolveArchiveRoot(const std::filesystem::path& quest_progress_root)
{
    return quest_progress_root / L"archive-v1";
}

std::filesystem::path ResolveCharacterStreamDir(
    const std::filesystem::path& archive_root,
    std::string_view account_uuid,
    std::string_view character_uuid)
{
    return archive_root / std::string(account_uuid) / L"characters" / std::string(character_uuid) / L"segments";
}

std::filesystem::path ResolveAccountStreamDir(
    const std::filesystem::path& archive_root,
    std::string_view account_uuid)
{
    return archive_root / std::string(account_uuid) / L"account" / L"segments";
}

std::filesystem::path ResolveCharacterMetaDir(
    const std::filesystem::path& archive_root,
    std::string_view account_uuid,
    std::string_view character_uuid)
{
    return archive_root / std::string(account_uuid) / L"characters" / std::string(character_uuid) / L"meta";
}

std::filesystem::path ResolveAccountMetaDir(
    const std::filesystem::path& archive_root,
    std::string_view account_uuid)
{
    return archive_root / std::string(account_uuid) / L"account" / L"meta";
}

std::filesystem::path ResolveRuntimeMetaDir(const std::filesystem::path& archive_root)
{
    return archive_root / L"_runtime";
}

std::string MakeSegmentFileName(uint64_t segment_index)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "seg_%06llu.jsonl", static_cast<unsigned long long>(segment_index));
    return buf;
}

namespace {

uint64_t ParseSegmentIndexFromName(const std::filesystem::path& path)
{
    const auto stem = path.stem().string();
    if (stem.rfind("seg_", 0) != 0) {
        return 0;
    }
    uint64_t value = 0;
    if (!ParseUInt64Decimal(stem.substr(4), &value)) {
        return 0;
    }
    return value;
}

bool ReadPathText(const CharacterArchiveIo& io, const std::filesystem::path& path, std::string* out, bool* io_error)
{
    if (io.read_text_checked) {
        if (!io.read_text_checked(path, out)) {
            if (io_error) {
                *io_error = true;
            }
            return false;
        }
        return true;
    }
    if (!io.read_text) {
        if (io_error) {
            *io_error = true;
        }
        return false;
    }
    *out = io.read_text(path);
    return true;
}

size_t LastCompleteLineEnd(std::string_view text)
{
    if (text.empty()) {
        return 0;
    }
    if (text.back() == '\n') {
        return text.size();
    }
    const auto pos = text.rfind('\n');
    return pos == std::string_view::npos ? 0 : pos + 1;
}

} // namespace

bool IsMetaJsonlFileName(std::string_view name)
{
    return name == "gaps.jsonl" || name == "sessions.jsonl" || name == "suppressed_gaps.jsonl";
}

bool LooksLikeMetaJsonObject(std::string_view line)
{
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r')) {
        line.remove_prefix(1);
    }
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) {
        line.remove_suffix(1);
    }
    if (line.size() < 2 || line.front() != '{' || line.back() != '}') {
        return false;
    }
    const auto type_key = line.find("\"type\"");
    if (type_key == std::string_view::npos) {
        return false;
    }
    const auto colon = line.find(':', type_key);
    if (colon == std::string_view::npos) {
        return false;
    }
    const auto quote = line.find('"', colon + 1);
    if (quote == std::string_view::npos) {
        return false;
    }
    const auto end_quote = line.find('"', quote + 1);
    if (end_quote == std::string_view::npos) {
        return false;
    }
    const auto type = line.substr(quote + 1, end_quote - quote - 1);
    return type == "gap" || type == "gap_summary" || type == "session_start" || type == "session_end";
}

StreamAppendResult AppendRecordToStream(
    const std::filesystem::path& stream_dir,
    const ArchiveRecord& record,
    uint64_t segment_index,
    const CharacterArchiveIo& io)
{
    StreamAppendResult result;
    if (!io.ensure_directory || !io.append_text || !io.truncate_file) {
        result.message = "archive io incomplete";
        return result;
    }
    if (!io.ensure_directory(stream_dir)) {
        result.message = "could not create stream directory";
        return result;
    }
    result.segment_path = stream_dir / MakeSegmentFileName(segment_index);
    auto line = EncodeRecordLine(record);
    line.push_back('\n');

    std::string existing;
    bool io_error = false;
    if (io.path_exists && io.path_exists(result.segment_path)) {
        if (!ReadPathText(io, result.segment_path, &existing, &io_error) || io_error) {
            result.message = "could not read segment before append";
            return result;
        }
        const auto good_end = LastCompleteLineEnd(existing);
        if (good_end < existing.size()) {
            if (!io.truncate_file(result.segment_path, good_end)) {
                result.message = "could not truncate incomplete tail";
                return result;
            }
            existing.resize(good_end);
        }
        if (existing.size() >= line.size()
            && existing.compare(existing.size() - line.size(), line.size(), line) == 0) {
            const auto decoded = DecodeRecordLine(std::string_view(line).substr(0, line.size() - 1));
            if (decoded && decoded->record_id == record.record_id) {
                result.ok = true;
                result.already_durable = true;
                result.message = "already_durable";
                return result;
            }
        }
    }

    const auto size_before = existing.size();
    auto rollback_to = [&](uint64_t target) -> bool {
        std::string after_fail;
        if (!ReadPathText(io, result.segment_path, &after_fail, &io_error) || io_error) {
            return io.truncate_file(result.segment_path, target);
        }
        if (after_fail.size() == target) {
            return true;
        }
        if (!io.truncate_file(result.segment_path, target)) {
            return false;
        }
        std::string verified;
        if (!ReadPathText(io, result.segment_path, &verified, &io_error) || io_error) {
            return false;
        }
        return verified.size() == target;
    };

    auto try_commit = [&](bool* rollback_failed_out) -> bool {
        if (!io.append_text(result.segment_path, line)) {
            if (!rollback_to(size_before)) {
                if (rollback_failed_out) {
                    *rollback_failed_out = true;
                }
            }
            return false;
        }
        std::string after;
        if (!ReadPathText(io, result.segment_path, &after, &io_error) || io_error) {
            if (!rollback_to(size_before) && rollback_failed_out) {
                *rollback_failed_out = true;
            }
            return false;
        }
        if (after.size() != size_before + line.size()
            || after.compare(size_before, line.size(), line) != 0) {
            if (!rollback_to(size_before) && rollback_failed_out) {
                *rollback_failed_out = true;
            }
            return false;
        }
        return true;
    };

    bool rollback_failed = false;
    if (!try_commit(&rollback_failed)) {
        if (rollback_failed) {
            result.rollback_failed = true;
            result.message = "append rollback failed";
            return result;
        }
        rollback_failed = false;
        if (try_commit(&rollback_failed)) {
            result.ok = true;
            result.message = "ok_after_partial_repair";
            return result;
        }
        if (rollback_failed) {
            result.rollback_failed = true;
            result.message = "append rollback failed";
            return result;
        }
        result.message = "append failed";
        return result;
    }
    result.ok = true;
    result.message = "ok";
    return result;
}

StreamReadResult ReadStreamPrefix(const std::filesystem::path& stream_dir, const CharacterArchiveIo& io)
{
    StreamReadResult result;
    if ((!io.list_files && !io.list_files_checked) || (!io.read_text && !io.read_text_checked)) {
        result.message = "archive io incomplete";
        result.io_error = true;
        return result;
    }
    if (!io.path_exists || !io.path_exists(stream_dir)) {
        result.ok = true;
        result.message = "empty";
        return result;
    }
    std::vector<std::filesystem::path> files;
    if (io.list_files_checked) {
        if (!io.list_files_checked(stream_dir, &files)) {
            result.io_error = true;
            result.message = "list_files failed";
            return result;
        }
    }
    else {
        files = io.list_files(stream_dir);
    }
    for (const auto& file : files) {
        if (file.extension() != ".jsonl") {
            continue;
        }
        std::string text;
        bool io_error = false;
        if (!ReadPathText(io, file, &text, &io_error) || io_error) {
            result.io_error = true;
            result.message = "read_text failed";
            return result;
        }
        auto decoded = DecodeSegmentText(text);
        if (decoded.incompatible_format) {
            result.incompatible_format = true;
        }
        for (auto& record : decoded.records) {
            if (record.format_version != kArchiveFormatVersion) {
                result.incompatible_format = true;
            }
            result.records.push_back(std::move(record));
        }
        if (decoded.truncated_tail) {
            result.truncated_tail = true;
            result.unclean_session = true;
        }
        if (decoded.corrupt_middle) {
            result.corrupt_middle = true;
            result.corrupt_line_count += decoded.corrupt_line_count;
        }
    }
    result.ok = !result.io_error && !result.incompatible_format;
    result.message = result.incompatible_format ? "incompatible_format"
        : (result.corrupt_middle ? "corrupt_middle"
                                 : (result.truncated_tail ? "truncated_tail" : "ok"));
    return result;
}

StreamRecoveryState RecoverStreamState(const std::filesystem::path& stream_dir, const CharacterArchiveIo& io)
{
    StreamRecoveryState state;
    const auto read = ReadStreamPrefix(stream_dir, io);
    state.truncated_tail = read.truncated_tail;
    state.corrupt_middle = read.corrupt_middle;
    state.io_error = read.io_error;
    state.incompatible_format = read.incompatible_format;
    state.write_blocked = read.io_error || read.incompatible_format;
    if (state.write_blocked) {
        return state;
    }
    uint64_t max_seq = 0;
    for (const auto& record : read.records) {
        uint64_t seq = 0;
        if (ParseUInt64Decimal(record.sequence, &seq) && seq > max_seq) {
            max_seq = seq;
        }
    }
    state.durable_sequence = max_seq;
    state.next_sequence = max_seq + 1;
    if (!io.path_exists || !io.path_exists(stream_dir)) {
        return state;
    }
    std::vector<std::filesystem::path> files;
    if (io.list_files_checked) {
        if (!io.list_files_checked(stream_dir, &files)) {
            state.io_error = true;
            state.write_blocked = true;
            return state;
        }
    }
    else if (io.list_files) {
        files = io.list_files(stream_dir);
    }
    uint64_t max_segment = 0;
    uint64_t records_in_max = 0;
    for (const auto& file : files) {
        if (file.extension() != ".jsonl") {
            continue;
        }
        const auto idx = ParseSegmentIndexFromName(file);
        if (idx == 0) {
            continue;
        }
        std::string text;
        bool io_error = false;
        if (!ReadPathText(io, file, &text, &io_error) || io_error) {
            state.io_error = true;
            state.write_blocked = true;
            return state;
        }
        const auto decoded = DecodeSegmentText(text);
        if (idx > max_segment) {
            max_segment = idx;
            records_in_max = decoded.records.size();
        }
        else if (idx == max_segment) {
            records_in_max = decoded.records.size();
        }
    }
    if (max_segment == 0) {
        state.segment_index = 1;
        state.records_in_segment = 0;
        return state;
    }
    if (read.truncated_tail || read.corrupt_middle) {
        state.segment_index = max_segment + 1;
        state.records_in_segment = 0;
    }
    else {
        state.segment_index = max_segment;
        state.records_in_segment = records_in_max;
    }
    return state;
}

MetaAppendResult AppendMetaLine(
    const std::filesystem::path& meta_dir,
    std::string_view file_name,
    std::string_view line,
    const CharacterArchiveIo& io)
{
    MetaAppendResult result;
    if (!io.ensure_directory || !io.append_text || !io.truncate_file) {
        result.message = "archive io incomplete";
        return result;
    }
    if (!LooksLikeMetaJsonObject(line)) {
        result.message = "invalid meta schema";
        return result;
    }
    if (!io.ensure_directory(meta_dir)) {
        result.message = "could not create meta directory";
        return result;
    }
    std::string payload(line);
    if (payload.empty() || payload.back() != '\n') {
        payload.push_back('\n');
    }
    const auto path = meta_dir / std::string(file_name);
    std::string existing;
    bool io_error = false;
    if (io.path_exists && io.path_exists(path)) {
        if (!ReadPathText(io, path, &existing, &io_error) || io_error) {
            result.message = "could not read meta before append";
            return result;
        }
        const auto good_end = LastCompleteLineEnd(existing);
        if (good_end < existing.size()) {
            if (!io.truncate_file(path, good_end)) {
                result.message = "could not truncate incomplete meta tail";
                result.rollback_failed = true;
                return result;
            }
            existing.resize(good_end);
        }
        if (existing.size() >= payload.size()
            && existing.compare(existing.size() - payload.size(), payload.size(), payload) == 0) {
            result.ok = true;
            result.already_durable = true;
            result.message = "already_durable";
            return result;
        }
    }

    const auto size_before = existing.size();
    auto rollback_to = [&](uint64_t target) -> bool {
        if (!io.truncate_file(path, target)) {
            return false;
        }
        std::string verified;
        if (!ReadPathText(io, path, &verified, &io_error) || io_error) {
            return false;
        }
        return verified.size() == target;
    };

    auto try_commit = [&](bool* rollback_failed_out) -> bool {
        if (!io.append_text(path, payload)) {
            if (!rollback_to(size_before) && rollback_failed_out) {
                *rollback_failed_out = true;
            }
            return false;
        }
        std::string after;
        if (!ReadPathText(io, path, &after, &io_error) || io_error) {
            if (!rollback_to(size_before) && rollback_failed_out) {
                *rollback_failed_out = true;
            }
            return false;
        }
        if (after.size() != size_before + payload.size()
            || after.compare(size_before, payload.size(), payload) != 0) {
            if (!rollback_to(size_before) && rollback_failed_out) {
                *rollback_failed_out = true;
            }
            return false;
        }
        return true;
    };

    bool rollback_failed = false;
    if (!try_commit(&rollback_failed)) {
        if (rollback_failed) {
            result.rollback_failed = true;
            result.message = "meta append rollback failed";
            return result;
        }
        rollback_failed = false;
        if (try_commit(&rollback_failed)) {
            result.ok = true;
            result.message = "ok_after_partial_repair";
            return result;
        }
        if (rollback_failed) {
            result.rollback_failed = true;
            result.message = "meta append rollback failed";
            return result;
        }
        result.message = "meta append failed";
        return result;
    }
    result.ok = true;
    result.message = "ok";
    return result;
}

BundlePublishResult PublishExportBundle(
    const std::filesystem::path& parent_archive_export_dir,
    std::string_view utc_compact,
    std::string_view export_uuid,
    const std::vector<std::pair<std::string, std::string>>& relative_path_to_contents,
    const CharacterArchiveIo& io)
{
    BundlePublishResult result;
    if (!io.ensure_directory || !io.write_text || !io.rename_replace || !io.remove_path || !io.path_exists) {
        result.message = "archive io incomplete";
        return result;
    }
    if (!io.ensure_directory(parent_archive_export_dir)) {
        result.message = "could not create archive export parent";
        return result;
    }
    const auto final_name = std::string(utc_compact) + "_" + std::string(export_uuid);
    result.final_path = parent_archive_export_dir / final_name;
    if (io.path_exists(result.final_path)) {
        result.message = "export bundle name already exists";
        return result;
    }
    const auto staging = parent_archive_export_dir / (final_name + ".partial");
    if (io.path_exists(staging) && !io.remove_path(staging)) {
        result.message = "could not clear staging";
        return result;
    }
    if (!io.ensure_directory(staging)) {
        result.message = "could not create staging";
        return result;
    }
    for (const auto& [rel, contents] : relative_path_to_contents) {
        const auto dest = staging / rel;
        if (dest.has_parent_path() && !io.ensure_directory(dest.parent_path())) {
            io.remove_path(staging);
            result.message = "could not create staging nested dir";
            return result;
        }
        if (!io.write_text(dest, contents)) {
            io.remove_path(staging);
            result.message = "staging write failed";
            return result;
        }
    }
    if (!io.rename_replace(staging, result.final_path)) {
        const auto cleaned = io.remove_path(staging);
        result.message = cleaned ? "publish rename failed" : "publish rename failed; staging cleanup failed";
        return result;
    }
    result.ok = true;
    result.message = "ok";
    return result;
}

}
