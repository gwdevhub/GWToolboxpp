#include <Modules/QuestProgressContractExporter.h>
#include <Modules/QuestProgressExportLayout.h>
#include <Modules/QuestSessionIdentity.h>

#include "test_assert.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace QuestProgress;

namespace {

std::filesystem::path TempRoot(const char* name)
{
    const auto root = std::filesystem::temp_directory_path() / "gwtb_export_folders" / name;
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    return root;
}

std::string FakeSha(std::string_view bytes)
{
    return "h" + std::to_string(bytes.size()) + "_" + std::to_string(std::hash<std::string_view>{}(bytes));
}

struct FakeFs {
    std::map<std::filesystem::path, std::string> files;
    std::map<std::filesystem::path, bool> dirs;
    bool fail_ensure = false;
    bool fail_exclusive = false;
    bool fail_atomic = false;
    bool fail_sidecar = false;
    bool fail_sidecar_content = false;
    bool fail_sidecar_file = false;
    int exclusive_calls = 0;
    int atomic_calls = 0;
    int sidecar_calls = 0;

    CharacterExportIo Io()
    {
        CharacterExportIo io;
        io.ensure_directory = [this](const std::filesystem::path& path) {
            if (fail_ensure) {
                return false;
            }
            dirs[path] = true;
            auto cur = path;
            while (!cur.empty() && cur != cur.root_path()) {
                dirs[cur] = true;
                cur = cur.parent_path();
            }
            return true;
        };
        io.read_text = [this](const std::filesystem::path& path) {
            const auto it = files.find(path);
            return it == files.end() ? std::string{} : it->second;
        };
        io.path_exists = [this](const std::filesystem::path& path) {
            return files.contains(path) || dirs.contains(path);
        };
        io.write_text_exclusive = [this](const std::filesystem::path& path, std::string_view contents) {
            ++exclusive_calls;
            ExclusiveWriteResult out;
            if (fail_exclusive) {
                out.status = ExclusiveWriteStatus::Failed;
                out.message = "injected exclusive failure";
                return out;
            }
            if (files.contains(path)) {
                out.status = ExclusiveWriteStatus::AlreadyExists;
                out.message = "exists";
                return out;
            }
            files[path] = std::string(contents);
            out.status = ExclusiveWriteStatus::Ok;
            out.message = "ok";
            return out;
        };
        io.write_atomic_utf8 = [this](const std::filesystem::path& primary, std::string_view utf8,
                                       const std::filesystem::path&) {
            ++atomic_calls;
            if (fail_atomic) {
                return false;
            }
            files[primary] = std::string(utf8);
            return true;
        };
        io.write_text = [this](const std::filesystem::path& path, std::string_view contents) {
            ++sidecar_calls;
            if (fail_sidecar) {
                return false;
            }
            if (fail_sidecar_content && path.filename() == L"last_content.sha256") {
                return false;
            }
            if (fail_sidecar_file && path.filename() == L"last_file.sha256") {
                return false;
            }
            files[path] = std::string(contents);
            return true;
        };
        io.sha256_hex = FakeSha;
        return io;
    }
};

AccountProgressStore OneCharacterStore(std::string_view account, std::string_view character, std::string_view name)
{
    AccountProgressStore store;
    store.account_key = std::string(account);
    StoredCharacter c;
    c.character_key = BuildCharacterKey(account, character);
    c.display_name = std::string(name);
    c.last_known_level = 1;
    store.characters.emplace(c.character_key, c);
    return store;
}

std::string ExportJson(const AccountProgressStore& store, std::string_view character_key, std::string_view exported_at)
{
    ContractExportOptions options;
    options.exported_at_utc = std::string(exported_at);
    options.bound_character_key = std::string(character_key);
    options.producer_version = "test";
    const auto exported = ExportAccountStoreToContractV1(store, options);
    Expect(exported.status == ContractExportStatus::Ok, "export_ok");
    return exported.utf8_json;
}

std::string ContentFp(const AccountProgressStore& store, std::string_view character_key)
{
    ContractExportOptions options;
    options.exported_at_utc = "1970-01-01T00:00:00.000Z";
    options.bound_character_key = std::string(character_key);
    options.producer_version = "test";
    const auto exported = ExportAccountStoreToContractV1(store, options);
    Expect(exported.status == ContractExportStatus::Ok, "content_fp_ok");
    return FakeSha(exported.utf8_json);
}

void TestF01FirstExportCreatesCharacterTree()
{
    const auto root = TempRoot("f01");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = ResolveCharacterExportLayout(root, key);
    Expect(layout.has_value(), "f01_layout");
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto json = ExportJson(store, key, "2026-10-17T12:00:00.000Z");
    const auto write = WriteCharacterContractExport(
        *layout, json, ContentFp(store, key), "20261017T120000000Z", "abcd1234", io);
    Expect(write.status == CharacterExportWriteStatus::Written, "f01_written");
    Expect(fs.files.contains(layout->latest_path), "f01_latest");
    Expect(fs.files.contains(write.history_path), "f01_history");
    Expect(fs.files.contains(layout->last_content_path), "f01_content_meta");
    Expect(fs.files.contains(layout->last_file_path), "f01_file_meta");
    Expect(json.find("Hero X") != std::string::npos, "f01_json_x");
    Expect(layout->character_root.wstring().find(L"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee") != std::wstring::npos,
        "f01_account_dir");
    Expect(layout->character_root.wstring().find(L"11111111-2222-3333-4444-555555555555") != std::wstring::npos,
        "f01_character_dir");
}

void TestF02OtherCharacterSeparate()
{
    const auto root = TempRoot("f02");
    const auto key_x = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto key_y = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "22222222-3333-4444-5555-666666666666");
    FakeFs fs;
    auto io = fs.Io();
    const auto store_x = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto store_y = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "22222222-3333-4444-5555-666666666666", "Hero Y");
    const auto layout_x = *ResolveCharacterExportLayout(root, key_x);
    const auto layout_y = *ResolveCharacterExportLayout(root, key_y);
    const auto json_x = ExportJson(store_x, key_x, "2026-10-17T12:00:00.000Z");
    Expect(WriteCharacterContractExport(
               layout_x, json_x, ContentFp(store_x, key_x), "20261017T120000000Z", "xxxx1111", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f02_x");
    const auto x_latest = fs.files[layout_x.latest_path];
    const auto x_content = fs.files[layout_x.last_content_path];
    const auto json_y = ExportJson(store_y, key_y, "2026-10-17T12:01:00.000Z");
    Expect(WriteCharacterContractExport(
               layout_y, json_y, ContentFp(store_y, key_y), "20261017T120100000Z", "yyyy2222", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f02_y");
    Expect(fs.files[layout_x.latest_path] == x_latest, "f02_x_latest_unchanged");
    Expect(fs.files[layout_x.last_content_path] == x_content, "f02_x_meta_unchanged");
    Expect(fs.files[layout_y.latest_path].find("Hero Y") != std::string::npos, "f02_y_json");
    Expect(layout_x.character_root != layout_y.character_root, "f02_separate_roots");
}

void TestF03DifferentAccountSameCharacterUuid()
{
    const auto root = TempRoot("f03");
    const auto key_a = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto key_b = BuildCharacterKey(
        "bbbbbbbb-cccc-dddd-eeee-ffffffffffff", "11111111-2222-3333-4444-555555555555");
    const auto layout_a = ResolveCharacterExportLayout(root, key_a);
    const auto layout_b = ResolveCharacterExportLayout(root, key_b);
    Expect(layout_a && layout_b, "f03_layouts");
    Expect(layout_a->character_root != layout_b->character_root, "f03_account_sep");
}

void TestF04DisplayNameDoesNotOwnPath()
{
    const auto root = TempRoot("f04");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    auto io = fs.Io();
    auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Old Name");
    auto json = ExportJson(store, key, "2026-10-17T12:00:00.000Z");
    Expect(WriteCharacterContractExport(
               layout, json, ContentFp(store, key), "20261017T120000000Z", "name0001", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f04_old");
    store.characters.begin()->second.display_name = "New Name";
    json = ExportJson(store, key, "2026-10-17T12:05:00.000Z");
    Expect(WriteCharacterContractExport(
               layout, json, ContentFp(store, key), "20261017T120500000Z", "name0002", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f04_new");
    Expect(layout.character_root.wstring().find(L"Old") == std::wstring::npos, "f04_no_old_name");
    Expect(layout.character_root.wstring().find(L"New") == std::wstring::npos, "f04_no_new_name");
    Expect(fs.files[layout.latest_path].find("New Name") != std::string::npos, "f04_latest_renamed");
}

void TestF05RejectBadIdentity()
{
    const auto root = TempRoot("f05");
    Expect(!ResolveCharacterExportLayout(root, ""), "f05_empty");
    Expect(!ResolveCharacterExportLayout(root, "not-a-guid"), "f05_bad");
    Expect(!ResolveCharacterExportLayout(root, "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee/../x"), "f05_travel");
    Expect(!ResolveCharacterExportLayout(root,
               "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee/00000000-0000-0000-0000-000000000000"),
        "f05_zero");
    Expect(!IsSafeUuidPathComponent(".."), "f05_dotdot");
    Expect(!IsSafeUuidPathComponent("aaaa/bbbb"), "f05_slash");
}

void TestF06UnchangedSkips()
{
    const auto root = TempRoot("f06");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto fp = ContentFp(store, key);
    const auto json1 = ExportJson(store, key, "2026-10-17T12:00:00.000Z");
    Expect(WriteCharacterContractExport(layout, json1, fp, "20261017T120000000Z", "same0001", io).status
            == CharacterExportWriteStatus::Written,
        "f06_first");
    const auto latest_before = fs.files[layout.latest_path];
    const auto history_count_before = fs.exclusive_calls;
    const auto json2 = ExportJson(store, key, "2026-10-17T12:10:00.000Z");
    const auto second = WriteCharacterContractExport(layout, json2, fp, "20261017T121000000Z", "same0002", io);
    Expect(second.status == CharacterExportWriteStatus::SkippedUnchanged, "f06_skip");
    Expect(fs.files[layout.latest_path] == latest_before, "f06_latest_same");
    Expect(fs.exclusive_calls == history_count_before, "f06_no_history");
}

void TestF07CrossCharacterDedupIsolation()
{
    const auto root = TempRoot("f07");
    const auto key_x = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto key_y = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "22222222-3333-4444-5555-666666666666");
    FakeFs fs;
    auto io = fs.Io();
    const auto store_x = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto store_y = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "22222222-3333-4444-5555-666666666666", "Hero Y");
    const auto layout_x = *ResolveCharacterExportLayout(root, key_x);
    const auto layout_y = *ResolveCharacterExportLayout(root, key_y);
    const auto fp_x = ContentFp(store_x, key_x);
    Expect(WriteCharacterContractExport(layout_x, ExportJson(store_x, key_x, "2026-10-17T12:00:00.000Z"), fp_x,
               "20261017T120000000Z", "x0000001", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f07_x1");
    Expect(WriteCharacterContractExport(layout_y, ExportJson(store_y, key_y, "2026-10-17T12:01:00.000Z"),
               ContentFp(store_y, key_y), "20261017T120100000Z", "y0000001", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f07_y");
    const auto again = WriteCharacterContractExport(
        layout_x, ExportJson(store_x, key_x, "2026-10-17T12:02:00.000Z"), fp_x, "20261017T120200000Z", "x0000002",
        io);
    Expect(again.status == CharacterExportWriteStatus::SkippedUnchanged, "f07_x_skip");
}

void TestF08OldSharedSidecarDoesNotSkip()
{
    const auto root = TempRoot("f08");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto fp = ContentFp(store, key);
    const auto old_latest = root / "quest_progress_contract_v1.json";
    const auto old_sidecar = root / "exports" / "last_content_deadbeefdeadbeef.sha256";
    fs.files[old_latest] = "old-shared-latest";
    fs.files[old_sidecar] = fp;
    const auto write = WriteCharacterContractExport(
        layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), fp, "20261017T120000000Z", "newplace1", io);
    Expect(write.status == CharacterExportWriteStatus::Written, "f08_writes_new_place");
    Expect(fs.files[old_latest] == "old-shared-latest", "f08_old_latest_intact");
    Expect(fs.files[old_sidecar] == fp, "f08_old_sidecar_intact");
    Expect(fs.files.contains(layout.latest_path), "f08_new_latest");
}

void TestF09RestartReadsOwnDedup()
{
    const auto root = TempRoot("f09");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto fp = ContentFp(store, key);
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), fp,
               "20261017T120000000Z", "rst00001", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f09_first");
    FakeFs restarted = fs;
    auto io2 = restarted.Io();
    Expect(ShouldSkipUnchangedCharacterExport(layout, fp, io2), "f09_skip_ready");
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T13:00:00.000Z"), fp,
               "20261017T130000000Z", "rst00002", io2)
               .status
            == CharacterExportWriteStatus::SkippedUnchanged,
        "f09_skip");
}

void TestF10MissingOrCorruptLatestForcesRewrite()
{
    const auto root = TempRoot("f10");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto fp = ContentFp(store, key);
    const auto json = ExportJson(store, key, "2026-10-17T12:00:00.000Z");
    Expect(WriteCharacterContractExport(layout, json, fp, "20261017T120000000Z", "miss0001", io).status
            == CharacterExportWriteStatus::Written,
        "f10_first");
    fs.files.erase(layout.latest_path);
    Expect(!ShouldSkipUnchangedCharacterExport(layout, fp, io), "f10_missing_latest");
    Expect(WriteCharacterContractExport(layout, json, fp, "20261017T120100000Z", "miss0002", io).status
            == CharacterExportWriteStatus::Written,
        "f10_rewritten");
    fs.files[layout.latest_path] = "tampered";
    Expect(!ShouldSkipUnchangedCharacterExport(layout, fp, io), "f10_tampered");
}

void TestF11MissingSidecarForcesRewrite()
{
    const auto root = TempRoot("f11");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto fp = ContentFp(store, key);
    const auto json = ExportJson(store, key, "2026-10-17T12:00:00.000Z");
    Expect(WriteCharacterContractExport(layout, json, fp, "20261017T120000000Z", "side0001", io).status
            == CharacterExportWriteStatus::Written,
        "f11_first");
    fs.files.erase(layout.last_content_path);
    Expect(!ShouldSkipUnchangedCharacterExport(layout, fp, io), "f11_no_content_meta");
    fs.files[layout.last_content_path] = fp;
    fs.files.erase(layout.last_file_path);
    Expect(!ShouldSkipUnchangedCharacterExport(layout, fp, io), "f11_no_file_meta");
}

void TestF12HistoryCollisionKeepsBoth()
{
    const auto root = TempRoot("f12");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    auto io = fs.Io();
    auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto first = WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"),
        ContentFp(store, key), "20261017T120000000Z", "sameutc1", io);
    Expect(first.status == CharacterExportWriteStatus::Written, "f12_first");
    store.characters.begin()->second.last_known_level = 2;
    const auto second = WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"),
        ContentFp(store, key), "20261017T120000000Z", "sameutc1", io);
    Expect(second.status == CharacterExportWriteStatus::Written, "f12_second");
    Expect(first.history_path != second.history_path, "f12_distinct_paths");
    Expect(fs.files.contains(first.history_path) && fs.files.contains(second.history_path), "f12_both_kept");
}

void TestF13CreateDirFailure()
{
    const auto root = TempRoot("f13");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    fs.fail_ensure = true;
    auto io = fs.Io();
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto write = WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"),
        ContentFp(store, key), "20261017T120000000Z", "fail0001", io);
    Expect(write.status == CharacterExportWriteStatus::FailedCreateDirs, "f13_fail");
    Expect(fs.files.empty(), "f13_no_files");
}

void TestF14LatestPublishFailureKeepsPrior()
{
    const auto root = TempRoot("f14");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    auto io = fs.Io();
    auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"),
               ContentFp(store, key), "20261017T120000000Z", "pri00001", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f14_first");
    const auto prior = fs.files[layout.latest_path];
    store.characters.begin()->second.last_known_level = 3;
    fs.fail_atomic = true;
    const auto failed = WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:01:00.000Z"),
        ContentFp(store, key), "20261017T120100000Z", "pri00002", io);
    Expect(failed.status == CharacterExportWriteStatus::FailedPublishLatest, "f14_fail_latest");
    Expect(fs.files[layout.latest_path] == prior, "f14_prior_kept");
    fs.fail_atomic = false;
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:02:00.000Z"),
               ContentFp(store, key), "20261017T120200000Z", "pri00003", io)
               .status
            == CharacterExportWriteStatus::Written,
        "f14_retry");
}

void TestF15SidecarFailureNoSuccess()
{
    const auto root = TempRoot("f15");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = *ResolveCharacterExportLayout(root, key);
    FakeFs fs;
    fs.fail_sidecar = true;
    auto io = fs.Io();
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto write = WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"),
        ContentFp(store, key), "20261017T120000000Z", "meta0001", io);
    Expect(write.status == CharacterExportWriteStatus::FailedWriteMetadata, "f15_meta_fail");
    Expect(fs.files.contains(layout.latest_path), "f15_latest_may_exist");
    Expect(!fs.files.contains(layout.last_content_path), "f15_no_false_dedup");
}

void TestF16BothButtonsShareLayout()
{
    const auto root = TempRoot("f16");
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto from_settings = ResolveCharacterExportLayout(root, key);
    const auto from_tracker = ResolveCharacterExportLayout(root, key);
    Expect(from_settings && from_tracker, "f16_ok");
    Expect(from_settings->latest_path == from_tracker->latest_path, "f16_same_latest");
    Expect(from_settings->history_dir == from_tracker->history_dir, "f16_same_history");
}

void TestF17StaleIdentityRejected()
{
    const auto root = TempRoot("f17");
    Expect(!ResolveCharacterExportLayout(root, "acct/char"), "f17_reject");
    CharacterExportLayout bogus;
    bogus.account_uuid = "../evil";
    bogus.character_uuid = "11111111-2222-3333-4444-555555555555";
    FakeFs fs;
    auto io = fs.Io();
    const auto write = WriteCharacterContractExport(
        bogus, "{}", "fp", "20261017T120000000Z", "evil0001", io);
    Expect(write.status == CharacterExportWriteStatus::RejectedIdentity, "f17_no_write");
    Expect(fs.files.empty(), "f17_empty_fs");
}

void TestF18SerializerCompatSingleCharacter()
{
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto store = OneCharacterStore(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555", "Hero X");
    const auto json = ExportJson(store, key, "2026-10-17T12:00:00.000Z");
    Expect(json.find("\"contractVersion\": 1") != std::string::npos
            || json.find("\"contractVersion\":1") != std::string::npos,
        "f18_version");
    Expect(json.find(key) != std::string::npos, "f18_character_key");
    Expect(json.find("Hero X") != std::string::npos, "f18_name");
    const auto layout = ResolveCharacterExportLayout(TempRoot("f18"), key);
    Expect(layout.has_value(), "f18_layout");
    Expect(layout->latest_path.filename() == "quest_progress_contract_v1.json", "f18_latest_name");
}

void TestLongPathRootSupported()
{
    const auto root = TempRoot("long") / std::string(120, 'p');
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    const auto key = BuildCharacterKey(
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555");
    const auto layout = ResolveCharacterExportLayout(root, key);
    Expect(layout.has_value(), "long_layout");
    Expect(layout->character_root.wstring().size() > 120, "long_path_formed");
}

CharacterExportLayout LayoutA(const std::filesystem::path& root)
{
    return *ResolveCharacterExportLayout(
        root, BuildCharacterKey("aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "11111111-2222-3333-4444-555555555555"));
}

CharacterExportLayout LayoutB(const std::filesystem::path& root)
{
    return *ResolveCharacterExportLayout(
        root, BuildCharacterKey("aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "22222222-3333-4444-5555-666666666666"));
}

const char* kAcct = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
const char* kCharA = "11111111-2222-3333-4444-555555555555";
const char* kCharB = "22222222-3333-4444-5555-666666666666";

void TestCFT01NameCollisionUsesNewName()
{
    const auto root = TempRoot("cft01");
    const auto layout = LayoutA(root);
    const auto key = BuildCharacterKey(kAcct, kCharA);
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto first = WriteCharacterContractExport(
        layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), ContentFp(store, key),
        "20261017T120000000Z", "coll0001", io);
    Expect(first.status == CharacterExportWriteStatus::Written, "cft01_first");
    const auto occupied = first.history_path;
    const auto occupied_bytes = fs.files[occupied];
    auto store2 = store;
    store2.characters.begin()->second.last_known_level = 2;
    const auto second = WriteCharacterContractExport(
        layout, ExportJson(store2, key, "2026-10-17T12:00:00.000Z"), ContentFp(store2, key),
        "20261017T120000000Z", "coll0001", io);
    Expect(second.status == CharacterExportWriteStatus::Written, "cft01_second");
    Expect(second.history_path != occupied, "cft01_new_name");
    Expect(fs.files[occupied] == occupied_bytes, "cft01_original_intact");
}

void TestCFT02CreateFailureNotTreatedAsCollision()
{
    const auto root = TempRoot("cft02");
    const auto layout = LayoutA(root);
    const auto key = BuildCharacterKey(kAcct, kCharA);
    FakeFs fs;
    fs.fail_exclusive = true;
    auto io = fs.Io();
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto write = WriteCharacterContractExport(
        layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), ContentFp(store, key),
        "20261017T120000000Z", "failcrt1", io);
    Expect(write.status == CharacterExportWriteStatus::FailedWriteHistory, "cft02_status");
    Expect(fs.exclusive_calls == 1, "cft02_no_name_retry");
    Expect(fs.files.empty(), "cft02_no_files");
    Expect(fs.atomic_calls == 0, "cft02_no_latest");
}

void TestCFT03PartialHistoryWriteLeavesNoFinalJson()
{
    const auto root = TempRoot("cft03");
    std::error_code ec;
    const auto layout = LayoutA(root);
    std::filesystem::create_directories(layout.history_dir, ec);
    const auto final_path = layout.history_dir / MakeHistoryFileName("20261017T120000000Z", "part0001", 0);
    const auto partial_path = std::filesystem::path(final_path.wstring() + L".partial");

    const auto write_calls = std::make_shared<int>(0);
    const auto bytes_accepted = std::make_shared<DWORD>(0);
    CharacterExportFileHooks hooks;
    hooks.write_file = [write_calls, bytes_accepted](HANDLE handle, LPCVOID buffer, DWORD to_write,
                           LPDWORD written, LPOVERLAPPED overlapped) -> BOOL {
        ++(*write_calls);
        if (*write_calls == 1) {
            const DWORD first = (std::max)(DWORD{1}, to_write / 2);
            const BOOL ok = ::WriteFile(handle, buffer, first, written, overlapped);
            if (ok && written) {
                *bytes_accepted += *written;
            }
            return ok;
        }
        if (written) {
            *written = 0;
        }
        SetLastError(ERROR_WRITE_FAULT);
        return FALSE;
    };
    const auto payload = std::string(64, 'x');
    const auto wr = WriteHistoryBytesExclusive(final_path, payload, hooks);
    Expect(wr.status == ExclusiveWriteStatus::Failed, "cft03_failed");
    Expect(*write_calls >= 2, "cft03_second_write_attempt");
    Expect(*bytes_accepted > 0, "cft03_partial_bytes");
    Expect(!std::filesystem::exists(final_path, ec), "cft03_no_final");
    Expect(!std::filesystem::exists(partial_path, ec), "cft03_no_partial");

    *write_calls = 0;
    *bytes_accepted = 0;
    auto io = MakeRealCharacterExportIo(FakeSha, hooks);
    const auto key = BuildCharacterKey(kAcct, kCharA);
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto export_write = WriteCharacterContractExport(
        layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), ContentFp(store, key),
        "20261017T120000000Z", "part0001", io);
    Expect(export_write.status == CharacterExportWriteStatus::FailedWriteHistory, "cft03_export_fail");
    Expect(*bytes_accepted > 0, "cft03_export_partial_bytes");
    Expect(!std::filesystem::exists(layout.latest_path, ec), "cft03_no_latest");
    Expect(!std::filesystem::exists(layout.last_content_path, ec), "cft03_no_sidecar");
}

void TestCFT04ShortWriteZeroProgressFails()
{
    CharacterExportFileHooks hooks;
    hooks.write_file = [](HANDLE, LPCVOID, DWORD, LPDWORD written, LPOVERLAPPED) -> BOOL {
        if (written) {
            *written = 0;
        }
        return TRUE;
    };
    const auto root = TempRoot("cft04");
    const auto layout = LayoutA(root);
    std::error_code ec;
    std::filesystem::create_directories(layout.history_dir, ec);
    const auto path = layout.history_dir / MakeHistoryFileName("20261017T120000000Z", "zero0001", 0);
    const auto wr = WriteHistoryBytesExclusive(path, "abcdefgh", hooks);
    Expect(wr.status == ExclusiveWriteStatus::Failed, "cft04_failed");
    Expect(!std::filesystem::exists(path, ec), "cft04_no_final");
    Expect(!std::filesystem::exists(std::filesystem::path(path.wstring() + L".partial"), ec), "cft04_cleaned");
}

void TestCFT05FlushAndCloseFailures()
{
    const auto root = TempRoot("cft05");
    const auto layout = LayoutA(root);
    std::error_code ec;
    std::filesystem::create_directories(layout.history_dir, ec);
    const auto path = layout.history_dir / MakeHistoryFileName("20261017T120000000Z", "flush001", 0);

    CharacterExportFileHooks flush_hooks;
    flush_hooks.flush_file_buffers = [](HANDLE) -> BOOL {
        SetLastError(ERROR_DISK_FULL);
        return FALSE;
    };
    Expect(WriteHistoryBytesExclusive(path, "flush-body", flush_hooks).status == ExclusiveWriteStatus::Failed,
        "cft05_flush");
    Expect(!std::filesystem::exists(path, ec), "cft05_flush_no_final");

    CharacterExportFileHooks close_hooks;
    close_hooks.close_handle = [](HANDLE handle) -> BOOL {
        ::CloseHandle(handle);
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    };
    const auto close_path = layout.history_dir / MakeHistoryFileName("20261017T120000000Z", "close001", 0);
    Expect(WriteHistoryBytesExclusive(close_path, "close-body", close_hooks).status == ExclusiveWriteStatus::Failed,
        "cft05_close");
    Expect(!std::filesystem::exists(close_path, ec), "cft05_close_no_final");

    auto io = MakeRealCharacterExportIo(FakeSha, flush_hooks);
    const auto key = BuildCharacterKey(kAcct, kCharA);
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto write = WriteCharacterContractExport(
        layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), ContentFp(store, key),
        "20261017T120100000Z", "flush002", io);
    Expect(write.status == CharacterExportWriteStatus::FailedWriteHistory, "cft05_export");
    Expect(!std::filesystem::exists(layout.latest_path, ec), "cft05_no_latest");
}

void TestCFT06ContentSidecarFinalizeFailure()
{
    const auto root = TempRoot("cft06");
    const auto layout = LayoutA(root);
    std::error_code ec;
    std::filesystem::create_directories(layout.character_root, ec);
    std::filesystem::create_directories(layout.history_dir, ec);

    FakeFs fs;
    fs.fail_sidecar_content = true;
    auto io = fs.Io();
    const auto key = BuildCharacterKey(kAcct, kCharA);
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto write = WriteCharacterContractExport(
        layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), ContentFp(store, key),
        "20261017T120000000Z", "meta0001", io);
    Expect(write.status == CharacterExportWriteStatus::FailedWriteMetadata, "cft06_status");
    Expect(fs.files.contains(write.history_path), "cft06_history_kept");
    Expect(fs.files.contains(layout.latest_path), "cft06_latest_kept");
    Expect(!fs.files.contains(layout.last_content_path), "cft06_no_content");
    Expect(!ShouldSkipUnchangedCharacterExport(layout, ContentFp(store, key), io), "cft06_no_skip");

    CharacterExportFileHooks flush_hooks;
    flush_hooks.flush_file_buffers = [](HANDLE) -> BOOL {
        SetLastError(ERROR_DISK_FULL);
        return FALSE;
    };
    Expect(!WriteSidecarBytes(layout.last_content_path, "deadbeef", flush_hooks), "cft06_flush_fail");

    CharacterExportFileHooks close_hooks;
    close_hooks.close_handle = [](HANDLE handle) -> BOOL {
        ::CloseHandle(handle);
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    };
    Expect(!WriteSidecarBytes(layout.last_file_path, "cafebabe", close_hooks), "cft06_close_fail");
}

std::string ReadAllBytes(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void TestCFR01CollisionCleanupFailureStopsRetry()
{
    const auto root = TempRoot("cfr01");
    const auto layout = LayoutA(root);
    std::error_code ec;
    std::filesystem::create_directories(layout.history_dir, ec);
    const auto occupied = layout.history_dir / MakeHistoryFileName("20261017T120000000Z", "name0001", 0);
    {
        std::ofstream out(occupied, std::ios::binary | std::ios::trunc);
        out << "prior-history";
    }
    const auto prior_bytes = ReadAllBytes(occupied);

    const auto move_calls = std::make_shared<int>(0);
    const auto delete_calls = std::make_shared<int>(0);
    CharacterExportFileHooks hooks;
    hooks.move_file_ex = [move_calls](LPCWSTR, LPCWSTR, DWORD) -> BOOL {
        ++(*move_calls);
        SetLastError(ERROR_ALREADY_EXISTS);
        return FALSE;
    };
    hooks.delete_file = [delete_calls](LPCWSTR) -> BOOL {
        ++(*delete_calls);
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    };

    const auto direct = WriteHistoryBytesExclusive(occupied, "{\"k\":1}", hooks);
    Expect(direct.status == ExclusiveWriteStatus::Failed, "cfr01_direct_failed");
    Expect(direct.message.find("cleanup failed") != std::string::npos, "cfr01_cleanup_msg");
    Expect(*move_calls == 1, "cfr01_one_move");
    Expect(*delete_calls >= 1, "cfr01_delete_attempted");

    *move_calls = 0;
    *delete_calls = 0;
    auto io = MakeRealCharacterExportIo(FakeSha, hooks);
    const auto key = BuildCharacterKey(kAcct, kCharA);
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto write = WriteCharacterContractExport(
        layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), ContentFp(store, key),
        "20261017T120000000Z", "name0001", io);
    Expect(write.status == CharacterExportWriteStatus::FailedWriteHistory, "cfr01_export_fail");
    Expect(*move_calls == 1, "cfr01_no_name_retry");
    Expect(!std::filesystem::exists(layout.latest_path, ec), "cfr01_no_latest");
    Expect(!std::filesystem::exists(layout.last_content_path, ec), "cfr01_no_sidecar");
    Expect(ReadAllBytes(occupied) == prior_bytes, "cfr01_prior_intact");

    std::filesystem::remove_all(root, ec);
}

void TestCFT07FileSidecarFailsAfterContentOk()
{
    const auto root = TempRoot("cft07");
    const auto layout = LayoutA(root);
    FakeFs fs;
    fs.fail_sidecar_file = true;
    auto io = fs.Io();
    const auto key = BuildCharacterKey(kAcct, kCharA);
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto fp = ContentFp(store, key);
    const auto write = WriteCharacterContractExport(
        layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), fp, "20261017T120000000Z", "meta0002", io);
    Expect(write.status == CharacterExportWriteStatus::FailedWriteMetadata, "cft07_status");
    Expect(fs.files.contains(write.history_path), "cft07_history");
    Expect(fs.files.contains(layout.latest_path), "cft07_latest");
    Expect(fs.files.contains(layout.last_content_path), "cft07_content_ok");
    Expect(!fs.files.contains(layout.last_file_path), "cft07_no_file_meta");
    Expect(!ShouldSkipUnchangedCharacterExport(layout, fp, io), "cft07_no_skip");
}

void TestCFT08RecoveryAfterPartialFailures()
{
    const auto root = TempRoot("cft08");
    const auto layout = LayoutA(root);
    const auto key = BuildCharacterKey(kAcct, kCharA);
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto fp = ContentFp(store, key);

    fs.fail_exclusive = true;
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), fp,
               "20261017T120000000Z", "rec00001", io)
               .status
            == CharacterExportWriteStatus::FailedWriteHistory,
        "cft08_hist_fail");
    fs.fail_exclusive = false;

    fs.fail_sidecar_content = true;
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:01:00.000Z"), fp,
               "20261017T120100000Z", "rec00002", io)
               .status
            == CharacterExportWriteStatus::FailedWriteMetadata,
        "cft08_meta_fail");
    const auto good_history = [&]() {
        for (const auto& [path, bytes] : fs.files) {
            if (path.string().find("history") != std::string::npos
                && path.extension() == ".json") {
                return path;
            }
        }
        return std::filesystem::path{};
    }();
    Expect(!good_history.empty(), "cft08_history_present");
    const auto history_bytes = fs.files[good_history];
    fs.fail_sidecar_content = false;

    fs.fail_sidecar_file = true;
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:02:00.000Z"), fp,
               "20261017T120200000Z", "rec00003", io)
               .status
            == CharacterExportWriteStatus::FailedWriteMetadata,
        "cft08_file_meta_fail");
    fs.fail_sidecar_file = false;

    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:03:00.000Z"), fp,
               "20261017T120300000Z", "rec00004", io)
               .status
            == CharacterExportWriteStatus::Written,
        "cft08_recover");
    Expect(fs.files.contains(layout.latest_path), "cft08_latest");
    Expect(fs.files.contains(layout.last_content_path), "cft08_content");
    Expect(fs.files.contains(layout.last_file_path), "cft08_file");
    Expect(fs.files[good_history] == history_bytes, "cft08_old_history_intact");
}

void TestCFT09SuccessThenSkip()
{
    const auto root = TempRoot("cft09");
    const auto layout = LayoutA(root);
    const auto key = BuildCharacterKey(kAcct, kCharA);
    FakeFs fs;
    auto io = fs.Io();
    const auto store = OneCharacterStore(kAcct, kCharA, "Hero X");
    const auto fp = ContentFp(store, key);
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:00:00.000Z"), fp,
               "20261017T120000000Z", "skip0001", io)
               .status
            == CharacterExportWriteStatus::Written,
        "cft09_written");
    const auto history_calls = fs.exclusive_calls;
    Expect(WriteCharacterContractExport(layout, ExportJson(store, key, "2026-10-17T12:10:00.000Z"), fp,
               "20261017T121000000Z", "skip0002", io)
               .status
            == CharacterExportWriteStatus::SkippedUnchanged,
        "cft09_skip");
    Expect(fs.exclusive_calls == history_calls, "cft09_no_extra_history");
}

void TestCFT10OtherCharacterUntouched()
{
    const auto root = TempRoot("cft10");
    const auto layout_a = LayoutA(root);
    const auto layout_b = LayoutB(root);
    FakeFs fs;
    auto io = fs.Io();
    const auto key_a = BuildCharacterKey(kAcct, kCharA);
    const auto key_b = BuildCharacterKey(kAcct, kCharB);
    const auto store_b = OneCharacterStore(kAcct, kCharB, "Hero Y");
    Expect(WriteCharacterContractExport(layout_b, ExportJson(store_b, key_b, "2026-10-17T12:00:00.000Z"),
               ContentFp(store_b, key_b), "20261017T120000000Z", "bchar001", io)
               .status
            == CharacterExportWriteStatus::Written,
        "cft10_b");
    const auto b_latest = fs.files[layout_b.latest_path];
    const auto b_content = fs.files[layout_b.last_content_path];
    const auto b_file = fs.files[layout_b.last_file_path];
    std::map<std::filesystem::path, std::string> b_history;
    for (const auto& [path, bytes] : fs.files) {
        if (path.string().find(kCharB) != std::string::npos) {
            b_history.emplace(path, bytes);
        }
    }

    const auto store_a = OneCharacterStore(kAcct, kCharA, "Hero X");
    fs.fail_exclusive = true;
    Expect(WriteCharacterContractExport(layout_a, ExportJson(store_a, key_a, "2026-10-17T12:01:00.000Z"),
               ContentFp(store_a, key_a), "20261017T120100000Z", "achar001", io)
               .status
            == CharacterExportWriteStatus::FailedWriteHistory,
        "cft10_a_fail");
    fs.fail_exclusive = false;
    Expect(WriteCharacterContractExport(layout_a, ExportJson(store_a, key_a, "2026-10-17T12:02:00.000Z"),
               ContentFp(store_a, key_a), "20261017T120200000Z", "achar002", io)
               .status
            == CharacterExportWriteStatus::Written,
        "cft10_a_ok");

    Expect(fs.files[layout_b.latest_path] == b_latest, "cft10_b_latest");
    Expect(fs.files[layout_b.last_content_path] == b_content, "cft10_b_content");
    Expect(fs.files[layout_b.last_file_path] == b_file, "cft10_b_file");
    for (const auto& [path, bytes] : b_history) {
        Expect(fs.files[path] == bytes, "cft10_b_bytes");
    }
}

}

void RunExportCharacterFoldersTests()
{
    TestF01FirstExportCreatesCharacterTree();
    TestF02OtherCharacterSeparate();
    TestF03DifferentAccountSameCharacterUuid();
    TestF04DisplayNameDoesNotOwnPath();
    TestF05RejectBadIdentity();
    TestF06UnchangedSkips();
    TestF07CrossCharacterDedupIsolation();
    TestF08OldSharedSidecarDoesNotSkip();
    TestF09RestartReadsOwnDedup();
    TestF10MissingOrCorruptLatestForcesRewrite();
    TestF11MissingSidecarForcesRewrite();
    TestF12HistoryCollisionKeepsBoth();
    TestF13CreateDirFailure();
    TestF14LatestPublishFailureKeepsPrior();
    TestF15SidecarFailureNoSuccess();
    TestF16BothButtonsShareLayout();
    TestF17StaleIdentityRejected();
    TestF18SerializerCompatSingleCharacter();
    TestLongPathRootSupported();
    TestCFT01NameCollisionUsesNewName();
    TestCFT02CreateFailureNotTreatedAsCollision();
    TestCFT03PartialHistoryWriteLeavesNoFinalJson();
    TestCFT04ShortWriteZeroProgressFails();
    TestCFT05FlushAndCloseFailures();
    TestCFT06ContentSidecarFinalizeFailure();
    TestCFT07FileSidecarFailsAfterContentOk();
    TestCFT08RecoveryAfterPartialFailures();
    TestCFT09SuccessThenSkip();
    TestCFT10OtherCharacterUntouched();
    TestCFR01CollisionCleanupFailureStopsRetry();
}
