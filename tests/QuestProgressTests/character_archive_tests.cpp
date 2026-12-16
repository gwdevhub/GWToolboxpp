#include <Modules/CharacterArchiveCodec.h>
#include <Modules/CharacterArchiveIngest.h>
#include <Modules/CharacterArchiveService.h>
#include <Modules/CharacterArchiveStore.h>
#include <Modules/QuestCharacterJourney.h>
#include <Modules/QuestProgressExportPolicy.h>
#include <Modules/QuestProgressService.h>
#include <Modules/QuestSessionIdentity.h>

#include "test_assert.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using QuestProgress::JourneySnapshotResult;
using QuestProgress::ObjectiveObservation;
using QuestProgress::QuestSnapshot;
using QuestProgress::QuestSnapshotQuest;
using QuestProgress::RawJourneyFloodObservation;
using namespace QuestProgress::Archive;

namespace {

std::filesystem::path TempRoot(const char* name)
{
    const auto root = std::filesystem::temp_directory_path() / "gwtb_archive_s1r01" / name;
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    return root;
}

std::string FakeSha(std::string_view bytes)
{
    return "h" + std::to_string(bytes.size()) + "_" + std::to_string(std::hash<std::string_view>{}(bytes));
}

struct FakeArchiveFs {
    std::map<std::filesystem::path, std::string> files;
    std::map<std::filesystem::path, bool> dirs;
    bool fail_append = false;
    bool fail_append_after_partial = false;
    bool fail_append_after_full = false;
    bool fail_write = false;
    bool fail_rename = false;
    bool fail_read = false;
    bool fail_list = false;
    bool fail_truncate = false;
    bool fail_meta_append = false;
    bool fail_meta_append_after_partial = false;
    int append_calls = 0;
    std::mutex mu;

    CharacterArchiveIo Io()
    {
        CharacterArchiveIo io;
        io.ensure_directory = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            dirs[path] = true;
            auto cur = path;
            while (!cur.empty() && cur != cur.root_path()) {
                dirs[cur] = true;
                cur = cur.parent_path();
            }
            return true;
        };
        io.read_text = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            const auto it = files.find(path);
            return it == files.end() ? std::string{} : it->second;
        };
        io.read_text_checked = [this](const std::filesystem::path& path, std::string* out) {
            std::lock_guard lock(mu);
            if (fail_read) {
                return false;
            }
            const auto it = files.find(path);
            if (it == files.end()) {
                *out = {};
                return true;
            }
            *out = it->second;
            return true;
        };
        io.path_exists = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            return files.contains(path) || dirs.contains(path);
        };
        io.append_text = [this](const std::filesystem::path& path, std::string_view contents) {
            std::lock_guard lock(mu);
            ++append_calls;
            const auto path_str = path.string();
            const bool segment_path =
                path_str.find("segments") != std::string::npos || path_str.find("seg_") != std::string::npos;
            const bool meta_path = path_str.find("gaps.jsonl") != std::string::npos
                || path_str.find("sessions.jsonl") != std::string::npos
                || path_str.find("suppressed_gaps.jsonl") != std::string::npos;
            if (fail_meta_append_after_partial && meta_path) {
                const auto half = contents.size() / 2;
                files[path] += std::string(contents.substr(0, half == 0 ? 1 : half));
                fail_meta_append_after_partial = false;
                return false;
            }
            if (fail_meta_append && meta_path) {
                return false;
            }
            if (fail_append_after_partial && segment_path) {
                const auto half = contents.size() / 2;
                files[path] += std::string(contents.substr(0, half == 0 ? 1 : half));
                fail_append_after_partial = false;
                return false;
            }
            if (fail_append_after_full && segment_path) {
                files[path] += std::string(contents);
                fail_append_after_full = false;
                return false;
            }
            if (fail_append && segment_path) {
                return false;
            }
            files[path] += std::string(contents);
            return true;
        };
        io.truncate_file = [this](const std::filesystem::path& path, uint64_t size) {
            std::lock_guard lock(mu);
            if (fail_truncate) {
                return false;
            }
            auto& body = files[path];
            if (size > body.size()) {
                return false;
            }
            body.resize(static_cast<size_t>(size));
            return true;
        };
        io.write_text = [this](const std::filesystem::path& path, std::string_view contents) {
            std::lock_guard lock(mu);
            if (fail_write) {
                return false;
            }
            files[path] = std::string(contents);
            dirs[path.parent_path()] = true;
            return true;
        };
        io.copy_file = [this](const std::filesystem::path& from, const std::filesystem::path& to) {
            std::lock_guard lock(mu);
            const auto it = files.find(from);
            if (it == files.end()) {
                return false;
            }
            files[to] = it->second;
            return true;
        };
        io.rename_replace = [this](const std::filesystem::path& from, const std::filesystem::path& to) {
            std::lock_guard lock(mu);
            if (fail_rename) {
                return false;
            }
            if (files.contains(to) || dirs.contains(to)) {
                return false;
            }
            std::vector<std::pair<std::filesystem::path, std::string>> moved;
            for (const auto& [path, body] : files) {
                const auto rel = path.lexically_relative(from);
                if (rel.empty() || *rel.begin() == "..") {
                    continue;
                }
                moved.emplace_back(to / rel, body);
            }
            for (auto it = files.begin(); it != files.end();) {
                const auto rel = it->first.lexically_relative(from);
                if (!rel.empty() && *rel.begin() != "..") {
                    it = files.erase(it);
                }
                else {
                    ++it;
                }
            }
            for (auto& [path, body] : moved) {
                files[path] = std::move(body);
            }
            dirs[to] = true;
            dirs.erase(from);
            return true;
        };
        io.remove_path = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            for (auto it = files.begin(); it != files.end();) {
                const auto rel = it->first.lexically_relative(path);
                if (it->first == path || (!rel.empty() && *rel.begin() != "..")) {
                    it = files.erase(it);
                }
                else {
                    ++it;
                }
            }
            dirs.erase(path);
            return true;
        };
        auto list_files_impl = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            std::vector<std::filesystem::path> out;
            for (const auto& [file, _] : files) {
                if (file.parent_path() == path) {
                    out.push_back(file);
                }
            }
            std::sort(out.begin(), out.end());
            return out;
        };
        auto list_entries_impl = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            std::vector<std::filesystem::path> out;
            for (const auto& [file, _] : files) {
                if (file.parent_path() == path) {
                    out.push_back(file);
                }
            }
            for (const auto& [dir, _] : dirs) {
                if (dir.parent_path() == path) {
                    out.push_back(dir);
                }
            }
            std::sort(out.begin(), out.end());
            return out;
        };
        io.list_files = list_files_impl;
        io.list_files_checked = [this, list_files_impl](
                                    const std::filesystem::path& path, std::vector<std::filesystem::path>* out) {
            if (fail_list) {
                return false;
            }
            *out = list_files_impl(path);
            return true;
        };
        io.list_entries_checked = [this, list_entries_impl](
                                      const std::filesystem::path& path, std::vector<std::filesystem::path>* out) {
            if (fail_list) {
                return false;
            }
            *out = list_entries_impl(path);
            return true;
        };
        io.sha256_hex = FakeSha;
        return io;
    }
};

CharacterArchiveServiceOptions SyncOpts()
{
    CharacterArchiveServiceOptions opts;
    opts.sync_writer = true;
    opts.flush_interval_ms = 10;
    opts.write_retry_delay_ms = 5;
    return opts;
}

const char* kAcct = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
const char* kChar = "11111111-2222-3333-4444-555555555555";

RawJourneyFloodObservation SampleFlood()
{
    RawJourneyFloodObservation flood;
    flood.maps.context_available = true;
    flood.maps.sample_usable = true;
    flood.maps.value = {1, 2};
    flood.character_skills.context_available = true;
    flood.character_skills.sample_usable = true;
    flood.character_skills.value = {10};
    flood.account_skills.context_available = true;
    flood.account_skills.sample_usable = true;
    flood.account_skills.value = {99};
    flood.heroes.context_available = true;
    flood.heroes.sample_usable = true;
    flood.heroes.value = {3};
    flood.professions.context_available = true;
    flood.professions.sample_usable = true;
    flood.professions.value = {1};
    flood.hard_mode.context_available = true;
    flood.hard_mode.sample_usable = true;
    flood.hard_mode.value = true;
    flood.vanquish_areas.context_available = true;
    flood.vanquish_areas.sample_usable = true;
    flood.vanquish_areas.value = {7};
    flood.cartography.context_available = true;
    flood.cartography.sample_usable = true;
    flood.cartography.value = 42;
    flood.skill_points.context_available = true;
    flood.skill_points.sample_usable = true;
    flood.skill_points.value = 5;
    flood.factions.context_available = true;
    flood.factions.sample_usable = true;
    flood.factions.value.kurzick = 1;
    flood.factions.value.luxon = 2;
    flood.factions.value.imperial = 3;
    flood.factions.value.balthazar = 4;
    return flood;
}

void TestA01DefaultCollectWithoutWindows()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a01"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    const auto r = svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z",
        "game_snapshot", "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true);
    Expect(r.accepted, "a01_accepted");
    Expect(svc.Health().collecting, "a01_collecting");
    Expect(svc.Health().durable_sequence >= 1, "a01_durable");
}

void TestA02BaselineThenUnchanged()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a02"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "a02_first");
    const auto second = svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z",
        "game_snapshot", "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", false);
    Expect(second.duplicate_suppressed, "a02_suppressed");
    Expect(svc.Health().durable_sequence == 1, "a02_one_record");
}

void TestA03TwoIdenticalPayloadEvents()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a03"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueDistinctEvent("journey_event", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_event",
               "confirmed", "{\"x\":1}", std::nullopt, "unknown", "e1")
               .accepted,
        "a03_e1");
    Expect(svc.EnqueueDistinctEvent("journey_event", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_event",
               "confirmed", "{\"x\":1}", std::nullopt, "unknown", "e2")
               .accepted,
        "a03_e2");
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 2, "a03_both_kept");
}

void TestA04CrossCharacterIsolation()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a04"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"who\":\"A\"}", std::nullopt, "unknown", true)
               .accepted,
        "a04_a");
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, "22222222-3333-4444-5555-666666666666",
               "2026-10-18T00:00:01.000Z", "game_snapshot", "confirmed", "available", "{\"who\":\"B\"}",
               std::nullopt, "unknown", true)
               .accepted,
        "a04_b");
    Expect(svc.EnqueueStateSnapshot("raw_account_skills", kAcct, "", "2026-10-18T00:00:02.000Z", "game_snapshot",
               "confirmed", "available", "{\"value\":[1]}", std::nullopt, "unknown", true)
               .accepted,
        "a04_acct");
    const auto a = svc.ReadCharacterStreamForTests(kAcct, kChar);
    const auto b = svc.ReadCharacterStreamForTests(kAcct, "22222222-3333-4444-5555-666666666666");
    const auto acct = svc.ReadAccountStreamForTests(kAcct);
    Expect(a.records.size() == 1 && a.records[0].payload_json.find("A") != std::string::npos, "a04_a_only");
    Expect(b.records.size() == 1 && b.records[0].payload_json.find("B") != std::string::npos, "a04_b_only");
    Expect(acct.records.size() == 1 && acct.records[0].character_uuid.empty(), "a04_account_scope");
}

void TestA05LoadingAvailability()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a05"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "a05_ok");
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "loading", "{\"n\":1}", std::nullopt, "unknown", false)
               .accepted,
        "a05_loading");
    svc.EndCaptureSession(false);
    Expect(!svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:02.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
                .accepted,
        "a05_no_session");
}

void TestA06RawFloodRoundTrip()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a06"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    JourneySnapshotResult journey;
    journey.raw_flood = SampleFlood();
    journey.observed_map_id = 12;
    IngestOwnedObservations(svc, kAcct, kChar, "2026-10-18T00:00:00.000Z", nullptr, nullptr, &journey, nullptr,
        nullptr, nullptr, true);
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    const auto acct = svc.ReadAccountStreamForTests(kAcct);
    bool found_flood = false;
    bool found_account = false;
    for (const auto& rec : read.records) {
        if (rec.family == "raw_journey_flood" && rec.payload_json.find("\"value\":42") != std::string::npos) {
            found_flood = true;
        }
    }
    for (const auto& rec : acct.records) {
        if (rec.family == "raw_account_skills") {
            found_account = true;
        }
    }
    Expect(found_flood, "a06_flood");
    Expect(found_account, "a06_account_skills");
}

JourneySnapshotResult FloodTick(
    const QuestProgress::SessionIdentity& id,
    std::vector<uint32_t> skills,
    std::vector<uint32_t> maps,
    std::vector<uint32_t> heroes,
    const char* observed_at)
{
    JourneySnapshotResult journey;
    journey.raw_flood.observed_at = observed_at;
    journey.raw_flood.character_skills =
        QuestProgress::MakeRawIdSetFamilyObservation(true, true, std::move(skills));
    journey.raw_flood.maps = QuestProgress::MakeRawIdSetFamilyObservation(true, true, std::move(maps));
    journey.raw_flood.heroes = QuestProgress::MakeRawIdSetFamilyObservation(true, true, std::move(heroes));
    QuestProgress::NormalizeRawJourneyFloodObservation(journey.raw_flood);
    journey.identity_captured = true;
    journey.account_key = id.account_key;
    journey.character_key = id.character_key;
    return journey;
}

void ArchiveJourneyTick(
    QuestProgress::QuestProgressService& progress,
    CharacterArchiveService& archive,
    const QuestProgress::SessionIdentity& id,
    JourneySnapshotResult journey,
    const char* observed_at)
{
    auto for_archive = journey;
    const auto& before_chars = progress.account_store().characters;
    const auto it = before_chars.find(id.character_key);
    const auto before = it != before_chars.end()
        ? it->second.journey_events
        : std::vector<QuestProgress::JourneyEventRecord>{};
    progress.IngestJourneySnapshot(std::move(journey));
    QuestProgress::AppendJourneyEventsAddedSince(
        for_archive.new_events,
        before,
        progress.account_store().characters.at(id.character_key).journey_events);
    IngestOwnedObservations(archive, kAcct, kChar, observed_at, nullptr, nullptr, &for_archive, nullptr,
        nullptr, nullptr, false);
}

size_t CountArchivedJourneyEvents(const CharacterArchiveService& archive, std::string_view kind)
{
    const auto read = archive.ReadCharacterStreamForTests(kAcct, kChar);
    size_t n = 0;
    const auto needle = "\"kind\":\"" + std::string(kind) + "\"";
    for (const auto& rec : read.records) {
        if (rec.family == "journey_event" && rec.payload_json.find(needle) != std::string::npos) {
            ++n;
        }
    }
    return n;
}

void TestServiceGeneratedFloodEventsReachArchive()
{
    FakeArchiveFs fs;
    CharacterArchiveService archive;
    archive.Configure(TempRoot("a_flood_events"), fs.Io(), SyncOpts());
    archive.StartCaptureSession("s1");
    archive.SetCollecting(true);

    const auto store_dir = TempRoot("a_flood_events_store");
    const auto id = QuestProgress::MakeSessionIdentity(kAcct, kChar, "Hero", "W", false);
    QuestProgress::QuestProgressService progress;
    progress.Initialize();
    progress.SetStoreDirectory(store_dir);
    progress.BindIdentity(id);

    for (int i = 0; i < 3; ++i) {
        ArchiveJourneyTick(progress, archive, id, FloodTick(id, {}, {10, 20}, {}, "2026-10-18T00:00:00.000Z"),
            "2026-10-18T00:00:00.000Z");
    }
    Expect(CountArchivedJourneyEvents(archive, "skill_unlock") == 0, "flood_arch_seal_no_skill_events");

    const auto grow = [&](const char* at) {
        ArchiveJourneyTick(progress, archive, id, FloodTick(id, {252, 288}, {10, 20, 30}, {5}, at), at);
    };
    grow("2026-10-18T00:01:00.000Z");
    Expect(CountArchivedJourneyEvents(archive, "skill_unlock") == 2, "flood_arch_skill_unlock_two");
    Expect(CountArchivedJourneyEvents(archive, "map_unlock") == 1, "flood_arch_map_unlock_one");
    Expect(CountArchivedJourneyEvents(archive, "hero_unlock") == 1, "flood_arch_hero_unlock_one");

    grow("2026-10-18T00:02:00.000Z");
    grow("2026-10-18T00:03:00.000Z");
    Expect(CountArchivedJourneyEvents(archive, "skill_unlock") == 2, "flood_arch_repeat_no_dup_skill");
    Expect(CountArchivedJourneyEvents(archive, "map_unlock") == 1, "flood_arch_repeat_no_dup_map");
    Expect(CountArchivedJourneyEvents(archive, "hero_unlock") == 1, "flood_arch_repeat_no_dup_hero");
}

void TestAppendJourneyEventsAddedSinceDedupes()
{
    QuestProgress::JourneyEventRecord old_ev;
    old_ev.kind = "skill_unlock";
    old_ev.subject_key = "skill:1";
    old_ev.skill_id = 1;
    old_ev.observed_at = "2026-10-18T00:00:00.000Z";
    auto added = old_ev;
    added.subject_key = "skill:2";
    added.skill_id = 2;
    auto already = added;

    std::vector<QuestProgress::JourneyEventRecord> into{already};
    QuestProgress::AppendJourneyEventsAddedSince(into, {old_ev}, {old_ev, added});
    Expect(into.size() == 1, "flood_added_since_no_dup_with_existing");

    std::vector<QuestProgress::JourneyEventRecord> empty_into;
    QuestProgress::AppendJourneyEventsAddedSince(empty_into, {old_ev}, {old_ev, added});
    Expect(empty_into.size() == 1 && empty_into[0].skill_id == 2u, "flood_added_since_only_new");
}

void TestA07MapAndSequenceOrder()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a07"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("journey_fields", kAcct, kChar, "2026-10-18T00:00:02.000Z", "game_snapshot",
               "confirmed", "available", "{\"level\":2}", 2, "unknown", true)
               .accepted,
        "a07_later_clock");
    Expect(svc.EnqueueStateSnapshot("journey_fields", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", "{\"level\":3}", 3, "unknown", false)
               .accepted,
        "a07_earlier_clock");
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 2, "a07_two");
    uint64_t s0 = 0;
    uint64_t s1 = 0;
    Expect(ParseUInt64Decimal(read.records[0].sequence, &s0), "a07_seq0");
    Expect(ParseUInt64Decimal(read.records[1].sequence, &s1), "a07_seq1");
    Expect(s0 < s1, "a07_sequence_order");
    Expect(read.records[0].continent == "unknown", "a07_continent_unknown");
}

void TestA08WriteFailureNoFalseDurable()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a08"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    fs.fail_append = true;
    Expect(!svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
                .accepted
            || svc.Health().durable_sequence == 0,
        "a08_queued_or_failed");
    Expect(svc.Health().durable_sequence == 0, "a08_not_durable");
    Expect(svc.Health().last_error == ArchiveHealthCode::WriteFailed, "a08_error");

    fs.fail_append = false;
    fs.fail_append_after_partial = true;
    CharacterArchiveService svc2;
    svc2.Configure(TempRoot("a08b"), fs.Io(), SyncOpts());
    svc2.StartCaptureSession("s2");
    svc2.SetCollecting(true);
    Expect(svc2.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":9}", std::nullopt, "unknown", true)
               .accepted,
        "a08_partial_enqueue");
    Expect(svc2.Health().durable_sequence == 1, "a08_repaired_partial");
    Expect(svc2.Health().last_error != ArchiveHealthCode::WriteFailed, "a08_cleared");
    const auto read = svc2.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 1, "a08_single_record");
    Expect(read.records[0].payload_json.find("\"n\":9") != std::string::npos, "a08_payload");
}

void TestA09TruncatedTailUnclean()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    const auto root = TempRoot("a09");
    svc.Configure(root, fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "a09_ok");
    const auto dir = ResolveCharacterStreamDir(ResolveArchiveRoot(root), kAcct, kChar);
    const auto seg = dir / MakeSegmentFileName(1);
    {
        std::lock_guard lock(fs.mu);
        fs.files[seg] += "{\"formatVersion\":1,\"family\":\"broken\"";
    }
    const auto read = ReadStreamPrefix(dir, fs.Io());
    Expect(read.ok, "a09_prefix_ok");
    Expect(read.truncated_tail, "a09_truncated");
    Expect(read.records.size() >= 1, "a09_valid_prefix");

    svc.Shutdown();
    CharacterArchiveService restarted;
    restarted.Configure(root, fs.Io(), SyncOpts());
    restarted.StartCaptureSession("s2");
    restarted.SetCollecting(true);
    Expect(restarted.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:02.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
               .accepted,
        "a09_restart_write");
    const auto after = restarted.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(after.records.size() >= 2, "a09_continued");
    Expect(after.records.back().capture_session_id == "s2", "a09_new_session_id");
    Expect(after.records.front().record_id != after.records.back().record_id, "a09_distinct_ids");
}

void TestA10CorruptMiddleListedInExport()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    const auto root = TempRoot("a10");
    svc.Configure(root, fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "a10_rec1");
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", false)
               .accepted,
        "a10_rec2");
    const auto dir = ResolveCharacterStreamDir(ResolveArchiveRoot(root), kAcct, kChar);
    const auto seg = dir / MakeSegmentFileName(1);
    {
        std::lock_guard lock(fs.mu);
        auto& body = fs.files[seg];
        const auto nl = body.find('\n');
        Expect(nl != std::string::npos, "a10_has_line");
        body.insert(nl + 1, "{\"formatVersion\":1,\"family\":\"nope\"}\n");
    }
    const auto decoded = ReadStreamPrefix(dir, fs.Io());
    Expect(decoded.corrupt_middle, "a10_corrupt_flag");
    auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:00.000Z", "exp10", "20261018T000000000Z");
    Expect(exported.status == ArchiveExportStatus::FailedCorrupt, "a10_export_fails");
}

void TestA11QueueOverflow()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.max_queue_bytes = 64;
    opts.sync_writer = false;
    svc.Configure(TempRoot("a11"), fs.Io(), opts);
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    fs.fail_append = true;
    bool overflow = false;
    bool gap = false;
    for (int i = 0; i < 20; ++i) {
        const auto r = svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z",
            "game_snapshot", "confirmed", "available", std::string(40, 'x') + std::to_string(i), std::nullopt,
            "unknown", true);
        if (r.overflow) {
            overflow = true;
            gap = r.gap_recorded;
            break;
        }
    }
    Expect(overflow, "a11_overflow");
    Expect(gap, "a11_gap");
    svc.Shutdown();
}

void TestA12ExportWhileCollecting()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 1;
    svc.Configure(TempRoot("a12"), fs.Io(), opts);
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "a12_before");
    svc.DrainForTests();

    std::mutex latch_mu;
    std::condition_variable latch_cv;
    bool entered_persist = false;
    bool release_persist = false;
    bool seal_started = false;
    svc.SetTestHooks(
        [&] {
            std::unique_lock lock(latch_mu);
            entered_persist = true;
            latch_cv.notify_all();
            latch_cv.wait(lock, [&] { return release_persist; });
        },
        {},
        [&] {
            std::lock_guard lock(latch_mu);
            seal_started = true;
        });

    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", false)
               .accepted,
        "a12_inflight");
    {
        std::unique_lock lock(latch_mu);
        Expect(latch_cv.wait_for(lock, std::chrono::seconds(2), [&] { return entered_persist; }),
            "a12_persist_entered");
    }

    ArchiveExportResult exported;
    std::thread exporter([&] {
        exported = svc.ExportCharacterArchiveBundle(
            kAcct, kChar, "2026-10-18T00:00:00.000Z", "exp12", "20261018T000000000Z");
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    {
        std::lock_guard lock(latch_mu);
        Expect(!seal_started, "a12_seal_waits_inflight");
        release_persist = true;
    }
    latch_cv.notify_all();
    exporter.join();
    Expect(exported.status == ArchiveExportStatus::Ok, "a12_export");
    Expect(svc.Health().durable_sequence >= 2, "a12_grew");
    bool has_manifest = false;
    bool has_sessions = false;
    for (const auto& [path, body] : fs.files) {
        const auto s = path.string();
        if (s.find("manifest.json") != std::string::npos) {
            has_manifest = true;
        }
        if (s.find("sessions.jsonl") != std::string::npos && s.find("archive") != std::string::npos
            && s.find("exports") != std::string::npos) {
            has_sessions = true;
        }
        (void)body;
    }
    Expect(has_manifest, "a12_manifest");
    Expect(has_sessions, "a12_sessions_in_bundle");
}

void TestA13ExportCollision()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a13"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "a13_rec");
    auto first = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:00.000Z", "sameexp", "20261018T000000000Z");
    Expect(first.status == ArchiveExportStatus::Ok, "a13_first");
    auto second = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:00.000Z", "sameexp", "20261018T000000000Z");
    Expect(second.status != ArchiveExportStatus::Ok, "a13_collision");
}

void TestA14UnknownFamilyPreserved()
{
    const auto line = EncodeRecordLine(ArchiveRecord{
        .family = "future_family",
        .record_type = "observed_snapshot",
        .payload_version = 9,
        .record_id = "r1",
        .capture_session_id = "s",
        .stream_id = "character:a/b",
        .sequence = "1",
        .account_uuid = kAcct,
        .character_uuid = kChar,
        .observed_at = "2026-10-18T00:00:00.000Z",
        .source = "game_snapshot",
        .confidence = "confirmed",
        .payload_json = "{\"x\":1}",
    });
    const auto decoded = DecodeRecordLine(line);
    Expect(decoded.has_value(), "a14_decode");
    Expect(decoded->family == "future_family" && decoded->payload_version == 9, "a14_preserved");
}

void TestA15CodecRoundTripDoesNotTouchStore()
{
    Expect(kArchiveFormatVersion == 1, "a15_format");
    Expect(std::string(kArchiveFormatId) == "gwtoolbox-character-archive", "a15_id");
}

void TestA16ServiceWriterReaderExport()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a16"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    JourneySnapshotResult journey;
    journey.raw_flood = SampleFlood();
    journey.level = 5;
    journey.observed_map_id = 7;
    journey.titles[3] = {.title_id = 3, .tier_index = 1, .current_points = 9, .last_observed_at = "t"};
    QuestProgress::JourneyEventRecord ev;
    ev.kind = "level_up";
    ev.subject_key = "level:5";
    ev.level = 5;
    ev.observed_at = "2026-10-18T00:00:00.000Z";
    journey.new_events.push_back(ev);
    QuestSnapshot snap;
    snap.revision = 1;
    snap.world_ready = true;
    QuestSnapshotQuest q;
    q.game_quest_id = 42;
    ObjectiveObservation obj;
    obj.index = 0;
    obj.completed = true;
    obj.content_fingerprint = "fp1";
    obj.encoded_content = u"obj";
    q.objectives.push_back(obj);
    snap.quests.push_back(q);
    QuestProgress::HomSnapshotRecord hom;
    hom.hom_code = "ABC";
    hom.resilience_points = 1;
    hom.resilience_dedicated = {1, 0, 1};
    ArchiveEvidenceObservation evidence{.game_quest_id = 42, .evidence_kind = "reward", .observed_at = "2026-10-18T00:00:00.000Z"};
    ArchiveMilestoneHint hint{.kind = "vanquish", .map_id = 7, .observed_at = "2026-10-18T00:00:00.000Z"};
    std::vector<ArchiveEvidenceObservation> evidence_rows{evidence};
    std::vector<ArchiveMilestoneHint> hints{hint};
    IngestOwnedObservations(svc, kAcct, kChar, "2026-10-18T00:00:00.000Z", &snap, nullptr, &journey, &hom,
        &evidence_rows, &hints, true);
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    bool has_obj = false;
    bool has_obj_hex = false;
    bool has_title = false;
    bool has_hom_bits = false;
    bool has_evidence = false;
    bool has_hint = false;
    bool has_event_fields = false;
    bool has_account_sample = false;
    for (const auto& rec : read.records) {
        if (rec.family == "quest_log" && rec.payload_json.find("contentFingerprint") != std::string::npos) {
            has_obj = true;
            has_obj_hex = rec.payload_json.find("encodedContentHex") != std::string::npos
                && rec.payload_json.find("encodedContentHex\":\"\"") == std::string::npos;
        }
        if (rec.family == "journey_fields" && rec.payload_json.find("\"titleId\":3") != std::string::npos) {
            has_title = true;
        }
        if (rec.family == "hall_of_monuments"
            && rec.payload_json.find("resilienceDedicated") != std::string::npos) {
            has_hom_bits = true;
        }
        if (rec.family == "quest_evidence") {
            has_evidence = true;
        }
        if (rec.family == "journey_milestone_hint") {
            has_hint = true;
        }
        if (rec.family == "journey_event" && rec.payload_json.find("\"level\":5") != std::string::npos) {
            has_event_fields = true;
        }
    }
    const auto account_read = svc.ReadAccountStreamForTests(kAcct);
    for (const auto& rec : account_read.records) {
        if (rec.family == "raw_account_skills"
            && rec.payload_json.find("\"sampleUsable\":true") != std::string::npos) {
            has_account_sample = true;
        }
    }
    Expect(has_obj, "a16_objectives");
    Expect(has_obj_hex, "a16_objective_hex");
    Expect(has_title, "a16_titles");
    Expect(has_hom_bits, "a16_hom");
    Expect(has_evidence, "a16_evidence");
    Expect(has_hint, "a16_hint");
    Expect(has_event_fields, "a16_event_fields");
    Expect(has_account_sample, "a16_account_sample_usable");
    auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:00.000Z", "exp16", "20261018T000000000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "a16_export");
}

void TestA17PauseAndReject()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("a17"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    svc.SetCollecting(false);
    Expect(!svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
                .accepted,
        "a17_off");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "a17_on");

    QuestProgress::QuestProgressExportSession session;
    session.SetDesiredEnabled(true);
    QuestProgress::ExportFrameSignals signals;
    signals.module_ready = true;
    signals.observation_active = true;
    signals.snapshot_present = true;
    signals.snapshot_world_ready = true;
    signals.sampled_persistent = true;
    signals.sampled_account = "acct-a";
    signals.sampled_character = "char-a";
    session.ProcessExportFrame(signals, {});
    session.ProcessExportFrame(signals, {});
    auto ui = *session.AcquireUiState();
    ui.loading = true;
    ui.export_allowed = false;
    ui.export_block = QuestProgress::ContractExportBlockReason::Loading;
    session.EnqueueFromUiSnapshot(ui, QuestProgress::ExportRequestKind::CharacterArchive);
    int exports = 0;
    const auto blocked = session.ProcessExportFrame(signals, [&](const QuestProgress::ContractExportRequest& req) {
        ++exports;
        Expect(req.kind == QuestProgress::ExportRequestKind::CharacterArchive, "a17_kind");
    });
    Expect(blocked.outcome == QuestProgress::ExportRequestOutcome::Loading, "a17_click_time_block");
    Expect(exports == 0, "a17_no_export");
}

void TestA18LoadManyRecords()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.rotate_after_records = 500;
    svc.Configure(TempRoot("a18"), fs.Io(), opts);
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    const int n = 10000;
    for (int i = 0; i < n; ++i) {
        Expect(svc.EnqueueDistinctEvent("journey_event", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_event",
                   "confirmed", "{\"i\":" + std::to_string(i) + "}", std::nullopt, "unknown",
                   "load|" + std::to_string(i))
                   .accepted,
            "a18_enqueue");
    }
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == static_cast<size_t>(n), "a18_count");
    Expect(svc.Health().pending_bytes == 0, "a18_drained");
}

void TestR07SemanticDedupIgnoresObservedAtKeepsAvailability()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("r07"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    const auto p1 = "{\"value\":[1],\"observedAt\":\"2026-10-18T00:00:00.000Z\"}";
    const auto p2 = "{\"value\":[1],\"observedAt\":\"2026-10-18T00:00:05.000Z\"}";
    Expect(svc.EnqueueStateSnapshot("raw_journey_flood", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", p1, std::nullopt, "unknown", true)
               .accepted,
        "r07_first");
    Expect(svc.EnqueueStateSnapshot("raw_journey_flood", kAcct, kChar, "2026-10-18T00:00:05.000Z", "game_snapshot",
               "confirmed", "available", p2, std::nullopt, "unknown", false)
               .duplicate_suppressed,
        "r07_same_semantic");
    Expect(svc.EnqueueStateSnapshot("raw_journey_flood", kAcct, kChar, "2026-10-18T00:00:06.000Z", "game_snapshot",
               "confirmed", "loading", p2, std::nullopt, "unknown", false)
               .accepted,
        "r07_loading");
    Expect(svc.EnqueueStateSnapshot("raw_journey_flood", kAcct, kChar, "2026-10-18T00:00:07.000Z", "game_snapshot",
               "confirmed", "available", p2, std::nullopt, "unknown", false)
               .accepted,
        "r07_return_available");
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 3, "r07_three");
}

void TestR02RestartDoesNotReuseRecordIds()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("r02");
    {
        CharacterArchiveService svc;
        svc.Configure(root, fs.Io(), SyncOpts());
        svc.StartCaptureSession("s1");
        svc.SetCollecting(true);
        Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
                   "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
                   .accepted,
            "r02_first");
        svc.Shutdown();
    }
    CharacterArchiveService svc2;
    svc2.Configure(root, fs.Io(), SyncOpts());
    svc2.StartCaptureSession("s2");
    svc2.SetCollecting(true);
    Expect(svc2.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
               .accepted,
        "r02_second");
    const auto read = svc2.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 2, "r02_two");
    Expect(read.records[0].record_id != read.records[1].record_id, "r02_ids");
    Expect(read.records[0].capture_session_id != read.records[1].capture_session_id, "r02_sessions");
    uint64_t s0 = 0;
    uint64_t s1 = 0;
    Expect(ParseUInt64Decimal(read.records[0].sequence, &s0), "r02_s0");
    Expect(ParseUInt64Decimal(read.records[1].sequence, &s1), "r02_s1");
    Expect(s1 > s0, "r02_seq_continues");
}

void TestR04ExportReadFailure()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("r04"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "r04_rec");
    fs.fail_list = true;
    auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:00.000Z", "exp04", "20261018T000000000Z");
    Expect(exported.status == ArchiveExportStatus::FailedRead
            || exported.status == ArchiveExportStatus::FailedSeal,
        "r04_fail");
}

void TestD04GapDoesNotFailExport()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("d04"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "d04_rec");
    Expect(svc.RecordGap("queue_overflow", "forced", kAcct, kChar, "2026-10-18T00:00:01.000Z"), "d04_gap");
    auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:00.000Z", "expd04", "20261018T000001000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "d04_export_ok");
}

void TestD06IncompatibleFormatBlocksWrites()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("d06");
    CharacterArchiveService svc;
    svc.Configure(root, fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "d06_seed");
    svc.Shutdown();
    const auto seg =
        ResolveCharacterStreamDir(ResolveArchiveRoot(root), kAcct, kChar) / MakeSegmentFileName(1);
    {
        std::lock_guard lock(fs.mu);
        auto& body = fs.files[seg];
        const auto pos = body.find("\"formatVersion\":1");
        Expect(pos != std::string::npos, "d06_has_v1");
        body.replace(pos, std::strlen("\"formatVersion\":1"), "\"formatVersion\":99");
    }
    CharacterArchiveService blocked;
    blocked.Configure(root, fs.Io(), SyncOpts());
    blocked.StartCaptureSession("s2");
    blocked.SetCollecting(true);
    Expect(!blocked.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:02.000Z", "game_snapshot",
                "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
                .accepted,
        "d06_reject");
    Expect(blocked.Health().last_error == ArchiveHealthCode::CorruptSegment
            || !blocked.Health().last_error_message.empty(),
        "d06_blocked");
}

void TestD08MapContextBreaksDedup()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("d08"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    const auto payload = "{\"value\":[1]}";
    Expect(svc.EnqueueStateSnapshot("raw_journey_flood", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", payload, 10u, "tyria", true)
               .accepted,
        "d08_first");
    Expect(svc.EnqueueStateSnapshot("raw_journey_flood", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", payload, 10u, "tyria", false)
               .duplicate_suppressed,
        "d08_same_map");
    Expect(svc.EnqueueStateSnapshot("raw_journey_flood", kAcct, kChar, "2026-10-18T00:00:02.000Z", "game_snapshot",
               "confirmed", "available", payload, 11u, "tyria", false)
               .accepted,
        "d08_new_map");
    Expect(svc.EnqueueStateSnapshot("raw_journey_flood", kAcct, kChar, "2026-10-18T00:00:03.000Z", "game_snapshot",
               "confirmed", "available", payload, 11u, "cantha", false)
               .accepted,
        "d08_new_continent");
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 3, "d08_three");
}

void TestD07ProductionRestartContinuesSequence()
{
    const auto root = TempRoot("d07prod");
    auto sha = [](std::string_view bytes) { return FakeSha(bytes); };
    {
        CharacterArchiveService svc;
        svc.Configure(root, MakeRealCharacterArchiveIo(sha), SyncOpts());
        svc.StartCaptureSession("11111111-2222-3333-4444-555555555501");
        svc.SetCollecting(true);
        Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
                   "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
                   .accepted,
            "d07_first");
        svc.EndCaptureSession(false);
        svc.Shutdown();
    }
    CharacterArchiveService svc2;
    svc2.Configure(root, MakeRealCharacterArchiveIo(sha), SyncOpts());
    Expect(svc2.Health().durable_sequence == 1, "d07_recovered_seq");
    svc2.StartCaptureSession("11111111-2222-3333-4444-555555555502");
    svc2.SetCollecting(true);
    Expect(svc2.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
               .accepted,
        "d07_second");
    const auto read = svc2.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 2, "d07_two");
    Expect(read.records[0].capture_session_id != read.records[1].capture_session_id, "d07_sessions");
    uint64_t s0 = 0;
    uint64_t s1 = 0;
    Expect(ParseUInt64Decimal(read.records[0].sequence, &s0), "d07_s0");
    Expect(ParseUInt64Decimal(read.records[1].sequence, &s1), "d07_s1");
    Expect(s1 > s0, "d07_seq");
    const auto sessions_path = ResolveRuntimeMetaDir(ResolveArchiveRoot(root)) / L"sessions.jsonl";
    std::ifstream in(sessions_path, std::ios::binary);
    Expect(static_cast<bool>(in), "d07_sessions_file");
    std::string sessions((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Expect(sessions.find("session_start") != std::string::npos, "d07_session_start");
    Expect(sessions.find("555555555501") != std::string::npos, "d07_session_id_persisted");
}

void TestE01ExportFailsFiniteOnPersistentWriteError()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 5;
    svc.Configure(TempRoot("e01"), fs.Io(), opts);
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    fs.fail_append = true;
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "e01_queued");
    const auto started = std::chrono::steady_clock::now();
    Expect(svc.RequestExportCharacterArchiveBundle(
               kAcct, kChar, "2026-10-18T00:00:00.000Z", "expe01", "20261018T000000000Z"),
        "e01_request");
    std::optional<ArchiveExportResult> result;
    for (int i = 0; i < 200 && !result; ++i) {
        result = svc.PollExportResult();
        if (!result) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    const auto elapsed = std::chrono::steady_clock::now() - started;
    Expect(result.has_value(), "e01_completed");
    Expect(result->status == ArchiveExportStatus::FailedSeal, "e01_failed_seal");
    Expect(elapsed < std::chrono::seconds(2), "e01_finite");
    svc.Shutdown();
}

void TestE02MetaWriteFailurePreserved()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("e02"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s-meta");
    svc.SetCollecting(true);
    fs.fail_meta_append = true;
    Expect(!svc.RecordGap("forced", "meta-fail", kAcct, kChar, "2026-10-18T00:00:00.000Z"), "e02_gap_fail");
    Expect(svc.Health().last_error == ArchiveHealthCode::WriteFailed
            || svc.Health().pending_bytes > 0,
        "e02_health");
}

void TestE03MetaSharesQueueBudget()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.max_queue_bytes = 200;
    opts.sync_writer = false;
    svc.Configure(TempRoot("e03"), fs.Io(), opts);
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    fs.fail_append = true;
    bool overflow = false;
    for (int i = 0; i < 40; ++i) {
        const auto r = svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z",
            "game_snapshot", "confirmed", "available", std::string(80, 'x') + std::to_string(i),
            std::nullopt, "unknown", true);
        if (r.overflow) {
            overflow = true;
            break;
        }
    }
    Expect(overflow, "e03_overflow");
    Expect(svc.Health().pending_bytes <= opts.max_queue_bytes + 256, "e03_bounded");
    svc.Shutdown();
}

void TestE04UnpairedSessionMarkedUnclean()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("e04");
    {
        CharacterArchiveService svc;
        svc.Configure(root, fs.Io(), SyncOpts());
        svc.StartCaptureSession("open-only");
        svc.SetCollecting(true);
        Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
                   "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
                   .accepted,
            "e04_rec");
        svc.Shutdown();
    }
    CharacterArchiveService restarted;
    restarted.Configure(root, fs.Io(), SyncOpts());
    Expect(restarted.Health().last_error == ArchiveHealthCode::UncleanSession
            || restarted.Health().coverage_summary.find("uncleanSession") != std::string::npos,
        "e04_unclean");
    restarted.StartCaptureSession("next");
    Expect(restarted.Health().last_error == ArchiveHealthCode::UncleanSession
            || restarted.Health().coverage_summary.find("uncleanSession") != std::string::npos,
        "e04_persists_after_start");
}

void TestE07RollbackFailureBlocksAlreadyDurable()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("e07"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    fs.fail_append_after_full = true;
    fs.fail_truncate = true;
    Expect(!svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
                "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
                .accepted
            || svc.Health().durable_sequence == 0,
        "e07_not_accepted_durable");
    Expect(svc.Health().durable_sequence == 0, "e07_not_durable");
    fs.fail_append_after_full = false;
    fs.fail_truncate = false;
    fs.fail_append = false;
    Expect(!svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
                "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
                .accepted,
        "e07_blocked");
}

void TestF01MetaHalfWriteRetryIdempotentAndExportClearsHealth()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("f01");
    CharacterArchiveService svc;
    svc.Configure(root, fs.Io(), SyncOpts());
    svc.StartCaptureSession("s-f01");
    svc.SetCollecting(true);
    fs.fail_meta_append_after_partial = true;
    Expect(svc.RecordGap("forced", "meta-half", kAcct, kChar, "2026-10-18T00:00:00.000Z"), "f01_gap_ok");
    Expect(svc.Health().last_error != ArchiveHealthCode::WriteFailed, "f01_health_cleared");
    const auto gaps_path = ResolveCharacterMetaDir(ResolveArchiveRoot(root), kAcct, kChar) / L"gaps.jsonl";
    std::string gaps;
    {
        std::lock_guard lock(fs.mu);
        gaps = fs.files[gaps_path];
    }
    Expect(!gaps.empty() && gaps.back() == '\n', "f01_complete_line");
    size_t lines = 0;
    size_t begin = 0;
    while (begin < gaps.size()) {
        const auto end = gaps.find('\n', begin);
        if (end == std::string::npos) {
            break;
        }
        const auto line = gaps.substr(begin, end - begin);
        begin = end + 1;
        if (line.empty()) {
            continue;
        }
        Expect(LooksLikeMetaJsonObject(line), "f01_valid_json");
        ++lines;
    }
    Expect(lines == 1, "f01_single_record");
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "f01_record");
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:02.000Z", "expf01", "20261018T000002000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "f01_export_ok");
}

void TestF02SuppressedGapSurvivesExportAndRestart()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("f02");
    {
        CharacterArchiveService svc;
        auto opts = SyncOpts();
        opts.max_queue_bytes = 180;
        svc.Configure(root, fs.Io(), opts);
        svc.StartCaptureSession("s-f02");
        svc.SetCollecting(true);
        bool overflow = false;
        bool gap_recorded = false;
        for (int i = 0; i < 30; ++i) {
            const auto r = svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z",
                "game_snapshot", "confirmed", "available", std::string(120, 'x') + std::to_string(i),
                std::nullopt, "unknown", true);
            if (r.overflow) {
                overflow = true;
                gap_recorded = r.gap_recorded;
                break;
            }
        }
        Expect(overflow, "f02_overflow");
        Expect(gap_recorded, "f02_gap_recorded");
        svc.DrainForTests();
        const auto health = svc.Health();
        Expect(health.coverage_summary.find("suppressed_gaps=") != std::string::npos, "f02_health_suppressed");
        const auto exported = svc.ExportCharacterArchiveBundle(
            kAcct, kChar, "2026-10-18T00:00:02.000Z", "expf02", "20261018T000002000Z");
        Expect(exported.status == ArchiveExportStatus::Ok, "f02_export");
        Expect(exported.message == "ok", "f02_export_msg");
        const auto suppressed_path =
            ResolveRuntimeMetaDir(ResolveArchiveRoot(root)) / L"suppressed_gaps.jsonl";
        std::string suppressed;
        {
            std::lock_guard lock(fs.mu);
            suppressed = fs.files[suppressed_path];
        }
        Expect(suppressed.find("gap_summary") != std::string::npos, "f02_durable_summary");
        Expect(suppressed.find("\"count\":") != std::string::npos, "f02_count_field");
    }
    CharacterArchiveService restarted;
    restarted.Configure(root, fs.Io(), SyncOpts());
    const auto restarted_health = restarted.Health();
    Expect(restarted_health.coverage_summary.find("suppressed_gaps=") != std::string::npos,
        "f02_restart_suppressed");
}

void TestF03UnpairedSessionsSurviveCleanFollowupSession()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("f03");
    {
        CharacterArchiveService svc;
        svc.Configure(root, fs.Io(), SyncOpts());
        svc.StartCaptureSession("session-s1-crash");
        svc.SetCollecting(true);
        Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
                   "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
                   .accepted,
            "f03_s1");
        svc.Shutdown();
    }
    {
        CharacterArchiveService svc;
        svc.Configure(root, fs.Io(), SyncOpts());
        Expect(svc.Health().last_error == ArchiveHealthCode::UncleanSession
                || svc.Health().coverage_summary.find("uncleanSession") != std::string::npos,
            "f03_s2_sees_s1");
        svc.StartCaptureSession("session-s2-clean");
        svc.SetCollecting(true);
        Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
                   "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
                   .accepted,
            "f03_s2");
        svc.EndCaptureSession(false);
        svc.Shutdown();
    }
    CharacterArchiveService third;
    third.Configure(root, fs.Io(), SyncOpts());
    const auto health = third.Health();
    Expect(health.last_error == ArchiveHealthCode::UncleanSession, "f03_s3_unclean");
    Expect(health.coverage_summary.find("uncleanSession") != std::string::npos, "f03_s3_flag");
    Expect(health.coverage_summary.find("unpaired_sessions=") != std::string::npos, "f03_s3_unpaired");
    const auto sessions_path = ResolveRuntimeMetaDir(ResolveArchiveRoot(root)) / L"sessions.jsonl";
    std::string sessions;
    {
        std::lock_guard lock(fs.mu);
        sessions = fs.files[sessions_path];
    }
    Expect(sessions.find("session-s1-crash") != std::string::npos, "f03_s1_persisted");
    Expect(sessions.find("session-s2-clean") != std::string::npos, "f03_s2_persisted");
}

void TestF04RecoveryIoDoesNotBlockSharedMutex()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 5;
    svc.Configure(TempRoot("f04"), fs.Io(), opts);

    std::mutex latch_mu;
    std::condition_variable latch_cv;
    bool recover_entered = false;
    bool release_recover = false;
    svc.SetTestHooks({}, {}, {}, [&] {
        {
            std::lock_guard lock(latch_mu);
            recover_entered = true;
        }
        latch_cv.notify_all();
        std::unique_lock lock(latch_mu);
        latch_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_recover; });
    });

    svc.StartCaptureSession("s-f04");
    svc.SetCollecting(true);
    std::thread enqueue_thread([&] {
        (void)svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
            "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true);
    });

    {
        std::unique_lock lock(latch_mu);
        Expect(latch_cv.wait_for(lock, std::chrono::seconds(2), [&] { return recover_entered; }),
            "f04_recover_entered");
    }

    const auto started = std::chrono::steady_clock::now();
    (void)svc.Health();
    Expect(svc.RequestExportCharacterArchiveBundle(
               kAcct, kChar, "2026-10-18T00:00:01.000Z", "expf04", "20261018T000001000Z"),
        "f04_request");
    (void)svc.PollExportResult();
    Expect(svc.ExportPending(), "f04_pending");
    const auto second = svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:02.000Z",
        "game_snapshot", "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true);
    Expect(second.accepted || second.overflow || !second.message.empty(), "f04_enqueue_returns");
    Expect(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(250), "f04_no_io_wait");

    {
        std::lock_guard lock(latch_mu);
        release_recover = true;
    }
    latch_cv.notify_all();
    enqueue_thread.join();
    svc.Shutdown();
}

void TestF05ListCheckedPropagatesFinalIteratorError()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    svc.Configure(TempRoot("f05"), fs.Io(), SyncOpts());
    svc.StartCaptureSession("s-f05");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "f05_rec");
    fs.fail_list = true;
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:01.000Z", "expf05", "20261018T000001000Z");
    Expect(exported.status != ArchiveExportStatus::Ok, "f05_export_fails");
    Expect(exported.status == ArchiveExportStatus::FailedSeal
            || exported.status == ArchiveExportStatus::FailedCorrupt
            || exported.status == ArchiveExportStatus::FailedRead,
        "f05_failed_status");

    const auto root = TempRoot("f05_real");
    std::filesystem::create_directories(root / "a");
    {
        std::ofstream out((root / "a" / "1.txt").string(), std::ios::binary);
        out << "x";
    }
    {
        std::ofstream out((root / "a" / "2.txt").string(), std::ios::binary);
        out << "y";
    }
    std::vector<std::filesystem::path> listed;
    Expect(ListFilesChecked(root / "a", &listed), "f05_real_ok");
    Expect(listed.size() == 2, "f05_real_count");
    Expect(ListFilesChecked(root / "does-not-exist", &listed), "f05_missing_ok");
    Expect(listed.empty(), "f05_missing_empty");
}

void TestG01SuppressedFlushFailureFiniteExportAndShutdown()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.max_queue_bytes = 40;
    opts.write_retry_delay_ms = 5;
    svc.Configure(TempRoot("g01"), fs.Io(), opts);
    fs.fail_meta_append = true;
    svc.StartCaptureSession("s-g01");
    const auto started = std::chrono::steady_clock::now();
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-18T00:00:00.000Z", "expg01", "20261018T000000000Z");
    Expect(exported.status == ArchiveExportStatus::FailedSeal, "g01_export_failed");
    Expect(std::chrono::steady_clock::now() - started < std::chrono::seconds(2), "g01_export_finite");
    svc.DrainForTests();
    Expect(svc.Health().last_error == ArchiveHealthCode::WriteFailed
            || svc.Health().coverage_summary.find("suppressed") != std::string::npos,
        "g01_health");
    svc.Shutdown();
    Expect(std::chrono::steady_clock::now() - started < std::chrono::seconds(2), "g01_shutdown_finite");
}

void TestG02GapDuringFlushKeepsPendingCount()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("g02");
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.max_queue_bytes = 40;
    opts.write_retry_delay_ms = 5;

    std::mutex latch_mu;
    std::condition_variable latch_cv;
    bool flush_entered = false;
    bool release_flush = false;
    std::atomic<uint64_t> expected_count{0};

    svc.SetTestHooks({}, {}, {}, {}, [&] {
        {
            std::lock_guard lock(latch_mu);
            flush_entered = true;
        }
        latch_cv.notify_all();
        std::unique_lock lock(latch_mu);
        latch_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_flush; });
    });
    svc.Configure(root, fs.Io(), opts);
    svc.StartCaptureSession("s-g02");
    expected_count = 1;

    {
        std::unique_lock lock(latch_mu);
        Expect(latch_cv.wait_for(lock, std::chrono::seconds(2), [&] { return flush_entered; }),
            "g02_flush_entered");
    }

    Expect(!svc.RecordGap("overflow", "during-flush", kAcct, kChar, "2026-10-18T00:00:01.000Z"),
        "g02_gap_suppressed");
    ++expected_count;
    Expect(!svc.RecordGap("overflow", "during-flush-2", kAcct, kChar, "2026-10-18T00:00:02.000Z"),
        "g02_gap_suppressed_2");
    ++expected_count;

    {
        std::lock_guard lock(latch_mu);
        release_flush = true;
    }
    latch_cv.notify_all();
    svc.DrainForTests();
    svc.Shutdown();

    CharacterArchiveService restarted;
    restarted.Configure(root, fs.Io(), SyncOpts());
    const auto health = restarted.Health();
    Expect(health.coverage_summary.find("suppressed_gaps=" + std::to_string(expected_count.load()))
            != std::string::npos,
        "g02_total_count");
    Expect(health.coverage_summary.find(std::string("scope[character:") + kAcct + "/" + kChar + "]")
            != std::string::npos,
        "g02_char_scope");
}

void TestG03SuppressedGapsStayScoped()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("g03");
    const char* kCharB = "22222222-3333-4444-5555-666666666666";
    const char* kAcct2 = "bbbbbbbb-cccc-dddd-eeee-ffffffffffff";
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.max_queue_bytes = 40;
    svc.Configure(root, fs.Io(), opts);
    svc.StartCaptureSession("s-g03");
    Expect(!svc.RecordGap("overflow", "char-a", kAcct, kChar, "2026-10-18T00:00:01.000Z"), "g03_a");
    Expect(!svc.RecordGap("overflow", "char-b", kAcct, kCharB, "2026-10-18T00:00:02.000Z"), "g03_b");
    Expect(!svc.RecordGap("overflow", "acct2", kAcct2, kChar, "2026-10-18T00:00:03.000Z"), "g03_acct2");
    Expect(!svc.RecordGap("overflow", "account-scope", kAcct, "", "2026-10-18T00:00:04.000Z"),
        "g03_account");
    svc.DrainForTests();
    const auto health = svc.Health();
    Expect(health.coverage_summary.find(std::string("scope[character:") + kAcct + "/" + kChar + "]")
            != std::string::npos,
        "g03_scope_a");
    Expect(health.coverage_summary.find(std::string("scope[character:") + kAcct + "/" + kCharB + "]")
            != std::string::npos,
        "g03_scope_b");
    Expect(health.coverage_summary.find(std::string("scope[character:") + kAcct2 + "/" + kChar + "]")
            != std::string::npos,
        "g03_scope_acct2");
    Expect(health.coverage_summary.find(std::string("scope[account:") + kAcct + "]") != std::string::npos,
        "g03_scope_account");
    const auto suppressed_path =
        ResolveRuntimeMetaDir(ResolveArchiveRoot(root)) / L"suppressed_gaps.jsonl";
    std::string body;
    {
        std::lock_guard lock(fs.mu);
        body = fs.files[suppressed_path];
    }
    Expect(body.find(std::string("\"accountUuid\":\"") + kAcct + "\"") != std::string::npos, "g03_file_a");
    Expect(body.find(std::string("\"characterUuid\":\"") + kCharB + "\"") != std::string::npos, "g03_file_b");
    Expect(body.find(std::string("\"accountUuid\":\"") + kAcct2 + "\"") != std::string::npos, "g03_file_acct2");
    Expect(body.find("\"characterUuid\":\"\"") != std::string::npos, "g03_file_account_scope");
    const auto a_line_has_b = body.find(kCharB) != std::string::npos
        && body.find(std::string("\"characterUuid\":\"") + kChar + "\"") != std::string::npos;
    Expect(a_line_has_b, "g03_both_chars_present");
}

void TestG04ConfigureReturnsDuringBlockedStartupRecovery()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 5;

    std::mutex latch_mu;
    std::condition_variable latch_cv;
    bool recover_entered = false;
    bool release_recover = false;
    svc.SetTestHooks({}, {}, {}, [&] {
        {
            std::lock_guard lock(latch_mu);
            recover_entered = true;
        }
        latch_cv.notify_all();
        std::unique_lock lock(latch_mu);
        latch_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_recover; });
    });

    const auto started = std::chrono::steady_clock::now();
    svc.Configure(TempRoot("g04"), fs.Io(), opts);
    Expect(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(250),
        "g04_configure_returns");

    {
        std::unique_lock lock(latch_mu);
        Expect(latch_cv.wait_for(lock, std::chrono::seconds(2), [&] { return recover_entered; }),
            "g04_recover_entered");
    }

    Expect(svc.Health().coverage_summary.find("recovery_pending=true") != std::string::npos,
        "g04_pending");
    svc.StartCaptureSession("s-g04");
    svc.SetCollecting(true);
    const auto enqueued = svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z",
        "game_snapshot", "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true);
    Expect(enqueued.accepted, "g04_buffered");
    Expect(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(500),
        "g04_enqueue_no_wait");

    {
        std::lock_guard lock(latch_mu);
        release_recover = true;
    }
    latch_cv.notify_all();
    svc.DrainForTests();
    Expect(svc.Health().durable_sequence >= 1, "g04_persisted");
    svc.Shutdown();
}

void SeedSuppressedGapSummary(
    FakeArchiveFs& fs,
    const std::filesystem::path& root,
    std::string_view account,
    std::string_view character,
    uint64_t count,
    std::string_view first_at,
    std::string_view last_at)
{
    const auto path = ResolveRuntimeMetaDir(ResolveArchiveRoot(root)) / L"suppressed_gaps.jsonl";
    std::ostringstream line;
    line << "{\"type\":\"gap_summary\",\"gapKind\":\"queue_overflow_suppressed\","
         << "\"count\":" << count << ','
         << "\"firstObservedAt\":\"" << first_at << "\","
         << "\"lastObservedAt\":\"" << last_at << "\","
         << "\"captureSessionId\":\"seed-session\","
         << "\"accountUuid\":\"" << account << "\","
         << "\"characterUuid\":\"" << character << "\"}\n";
    std::lock_guard lock(fs.mu);
    fs.files[path] += line.str();
    fs.dirs[path.parent_path()] = true;
    fs.dirs[ResolveArchiveRoot(root)] = true;
}

void TestH01RecoveryMergePreservesRuntimeGapSameScope()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("h01");
    SeedSuppressedGapSummary(
        fs, root, kAcct, kChar, 5, "2026-10-18T00:00:00.000Z", "2026-10-18T00:00:04.000Z");

    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.max_queue_bytes = 40;
    opts.write_retry_delay_ms = 5;

    std::mutex latch_mu;
    std::condition_variable latch_cv;
    bool recover_entered = false;
    bool release_recover = false;
    svc.SetTestHooks({}, {}, {}, [&] {
        {
            std::lock_guard lock(latch_mu);
            recover_entered = true;
        }
        latch_cv.notify_all();
        std::unique_lock lock(latch_mu);
        latch_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_recover; });
    });
    svc.Configure(root, fs.Io(), opts);

    {
        std::unique_lock lock(latch_mu);
        Expect(latch_cv.wait_for(lock, std::chrono::seconds(2), [&] { return recover_entered; }),
            "h01_recover_entered");
    }

    Expect(!svc.RecordGap("overflow", "during-recovery", kAcct, kChar, "2026-10-18T00:00:05.000Z"),
        "h01_runtime_gap");

    {
        std::lock_guard lock(latch_mu);
        release_recover = true;
    }
    latch_cv.notify_all();
    svc.DrainForTests();

    const auto health = svc.Health();
    Expect(health.coverage_summary.find(
               std::string("scope[character:") + kAcct + "/" + kChar + "]=6")
            != std::string::npos,
        "h01_merged_scope_count");
    Expect(health.coverage_summary.find("suppressed_gaps=6") != std::string::npos, "h01_merged_count");
    svc.Shutdown();

    CharacterArchiveService restarted;
    restarted.Configure(root, fs.Io(), SyncOpts());
    Expect(restarted.Health().coverage_summary.find("suppressed_gaps=6") != std::string::npos,
        "h01_restart");
    Expect(restarted.Health().coverage_summary.find(
               std::string("scope[character:") + kAcct + "/" + kChar + "]=6")
            != std::string::npos,
        "h01_restart_scope");
}

void TestH02DeferredSequenceOrderStable()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 5;

    std::mutex recover_mu;
    std::condition_variable recover_cv;
    bool recover_entered = false;
    bool release_recover = false;

    std::mutex persist_mu;
    std::condition_variable persist_cv;
    bool persist_entered = false;
    bool release_persist = false;
    int persist_calls = 0;

    svc.SetTestHooks(
        [&] {
            ++persist_calls;
            if (persist_calls == 1) {
                {
                    std::lock_guard lock(persist_mu);
                    persist_entered = true;
                }
                persist_cv.notify_all();
                std::unique_lock lock(persist_mu);
                persist_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_persist; });
            }
        },
        {},
        {},
        [&] {
            {
                std::lock_guard lock(recover_mu);
                recover_entered = true;
            }
            recover_cv.notify_all();
            std::unique_lock lock(recover_mu);
            recover_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_recover; });
        });

    const auto root = TempRoot("h02-order");
    svc.Configure(root, fs.Io(), opts);
    {
        std::unique_lock lock(recover_mu);
        Expect(recover_cv.wait_for(lock, std::chrono::seconds(2), [&] { return recover_entered; }),
            "h02_recover_entered");
    }
    svc.StartCaptureSession("s-h02");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "h02_r1");
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
               .accepted,
        "h02_r2");

    {
        std::lock_guard lock(recover_mu);
        release_recover = true;
    }
    recover_cv.notify_all();

    {
        std::unique_lock lock(persist_mu);
        Expect(persist_cv.wait_for(lock, std::chrono::seconds(2), [&] { return persist_entered; }),
            "h02_persist_entered");
    }
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:02.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":3}", std::nullopt, "unknown", true)
               .accepted,
        "h02_r3");
    {
        std::lock_guard lock(persist_mu);
        release_persist = true;
    }
    persist_cv.notify_all();
    svc.DrainForTests();

    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 3, "h02_three");
    uint64_t s0 = 0;
    uint64_t s1 = 0;
    uint64_t s2 = 0;
    Expect(ParseUInt64Decimal(read.records[0].sequence, &s0), "h02_s0");
    Expect(ParseUInt64Decimal(read.records[1].sequence, &s1), "h02_s1");
    Expect(ParseUInt64Decimal(read.records[2].sequence, &s2), "h02_s2");
    Expect(s0 + 1 == s1 && s1 + 1 == s2, "h02_monotonic");
    Expect(read.records[0].payload_json.find("\"n\":1") != std::string::npos, "h02_payload_order_0");
    Expect(read.records[1].payload_json.find("\"n\":2") != std::string::npos, "h02_payload_order_1");
    Expect(read.records[2].payload_json.find("\"n\":3") != std::string::npos, "h02_payload_order_2");
    svc.Shutdown();
}

void TestH02DeferredRetryKeepsIdentity()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 5;

    std::mutex recover_mu;
    std::condition_variable recover_cv;
    bool recover_entered = false;
    bool release_recover = false;
    svc.SetTestHooks({}, {}, {}, [&] {
        {
            std::lock_guard lock(recover_mu);
            recover_entered = true;
        }
        recover_cv.notify_all();
        std::unique_lock lock(recover_mu);
        recover_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_recover; });
    });

    svc.Configure(TempRoot("h02-retry"), fs.Io(), opts);
    {
        std::unique_lock lock(recover_mu);
        Expect(recover_cv.wait_for(lock, std::chrono::seconds(2), [&] { return recover_entered; }),
            "h02r_recover_entered");
    }
    svc.StartCaptureSession("s-h02r");
    svc.SetCollecting(true);
    constexpr const char* kEventId = "event-stable-id-h02";
    Expect(svc.EnqueueDistinctEvent("journey_event", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_event",
               "confirmed", "{\"e\":1}", std::nullopt, "unknown", kEventId)
               .accepted,
        "h02r_queued");
    fs.fail_append_after_partial = true;

    {
        std::lock_guard lock(recover_mu);
        release_recover = true;
    }
    recover_cv.notify_all();
    svc.DrainForTests();

    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 1, "h02r_one");
    Expect(read.records[0].record_id == kEventId, "h02r_event_id");
    uint64_t seq = 0;
    Expect(ParseUInt64Decimal(read.records[0].sequence, &seq), "h02r_seq");
    Expect(seq >= 1, "h02r_seq_positive");
    Expect(svc.Health().durable_sequence == seq, "h02r_durable");
    svc.Shutdown();
}

void TestH01SameScopeGapDuringFlush()
{
    FakeArchiveFs fs;
    const auto root = TempRoot("h01-flush");
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.max_queue_bytes = 40;
    opts.write_retry_delay_ms = 5;

    std::mutex latch_mu;
    std::condition_variable latch_cv;
    bool flush_entered = false;
    bool release_flush = false;
    svc.SetTestHooks({}, {}, {}, {}, [&] {
        {
            std::lock_guard lock(latch_mu);
            flush_entered = true;
        }
        latch_cv.notify_all();
        std::unique_lock lock(latch_mu);
        latch_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_flush; });
    });
    svc.Configure(root, fs.Io(), opts);
    Expect(!svc.RecordGap("overflow", "seed", kAcct, kChar, "2026-10-18T00:00:00.000Z"), "h01f_seed");

    {
        std::unique_lock lock(latch_mu);
        Expect(latch_cv.wait_for(lock, std::chrono::seconds(2), [&] { return flush_entered; }),
            "h01f_flush_entered");
    }
    Expect(!svc.RecordGap("overflow", "same-scope", kAcct, kChar, "2026-10-18T00:00:01.000Z"),
        "h01f_during");
    {
        std::lock_guard lock(latch_mu);
        release_flush = true;
    }
    latch_cv.notify_all();
    svc.DrainForTests();
    svc.Shutdown();

    CharacterArchiveService restarted;
    restarted.Configure(root, fs.Io(), SyncOpts());
    const auto health = restarted.Health();
    Expect(health.coverage_summary.find(std::string("scope[character:") + kAcct + "/" + kChar + "]")
            != std::string::npos,
        "h01f_scope");
    Expect(health.coverage_summary.find("suppressed_gaps=2") != std::string::npos, "h01f_total_2");
}

void TestI01DeferredOversizeUsesFinalEnvelope()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 5;

    ArchiveRecord probe;
    probe.format_version = kArchiveFormatVersion;
    probe.family = "quest_log";
    probe.record_type = "baseline_snapshot";
    probe.payload_version = 1;
    probe.capture_session_id = "s-i01";
    probe.stream_id = std::string("character:") + kAcct + "/" + kChar;
    probe.account_uuid = kAcct;
    probe.character_uuid = kChar;
    probe.observed_at = "2026-10-18T00:00:00.000Z";
    probe.source = "game_snapshot";
    probe.confidence = "confirmed";
    probe.availability = "available";
    probe.continent = "unknown";

    size_t limit = 0;
    std::string chosen_payload;
    for (size_t n = 1; n < 4000; ++n) {
        chosen_payload.assign(n, 'x');
        probe.payload_json = chosen_payload;
        probe.sequence.clear();
        probe.record_id.clear();
        const auto empty_bytes = EncodeRecordLine(probe).size() + 1;
        ArchiveRecord final_probe = probe;
        final_probe.sequence = "18446744073709551615";
        final_probe.record_id = MakeRecordId(final_probe.stream_id, final_probe.capture_session_id,
            final_probe.sequence, final_probe.family, final_probe.record_type);
        const auto final_bytes = EncodeRecordLine(final_probe).size() + 1;
        const auto candidate = final_bytes > 0 ? final_bytes - 1 : 0;
        if (empty_bytes <= candidate && final_bytes > candidate) {
            limit = candidate;
            break;
        }
        chosen_payload.clear();
    }
    Expect(limit > 0 && !chosen_payload.empty(), "i01_limit_found");
    opts.max_record_bytes = limit;

    std::mutex latch_mu;
    std::condition_variable latch_cv;
    bool recover_entered = false;
    bool release_recover = false;
    svc.SetTestHooks({}, {}, {}, [&] {
        {
            std::lock_guard lock(latch_mu);
            recover_entered = true;
        }
        latch_cv.notify_all();
        std::unique_lock lock(latch_mu);
        latch_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_recover; });
    });
    svc.Configure(TempRoot("i01-oversize"), fs.Io(), opts);
    {
        std::unique_lock lock(latch_mu);
        Expect(latch_cv.wait_for(lock, std::chrono::seconds(2), [&] { return recover_entered; }),
            "i01_recover_entered");
    }
    svc.StartCaptureSession("s-i01");
    svc.SetCollecting(true);
    const auto r = svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z",
        "game_snapshot", "confirmed", "available", chosen_payload, std::nullopt, "unknown", true);
    Expect(r.oversize, "i01_oversize");
    Expect(!r.accepted, "i01_rejected");
    {
        std::lock_guard lock(latch_mu);
        release_recover = true;
    }
    latch_cv.notify_all();
    svc.Shutdown();
}

void TestI01DeferredQueueBytesMatchFinalEnvelopes()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 5;
    opts.max_queue_bytes = 4096;

    std::mutex recover_mu;
    std::condition_variable recover_cv;
    bool recover_entered = false;
    bool release_recover = false;

    std::mutex persist_mu;
    std::condition_variable persist_cv;
    bool persist_entered = false;
    bool release_persist = false;

    svc.SetTestHooks(
        [&] {
            {
                std::lock_guard lock(persist_mu);
                persist_entered = true;
            }
            persist_cv.notify_all();
            std::unique_lock lock(persist_mu);
            persist_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_persist; });
        },
        {},
        {},
        [&] {
            {
                std::lock_guard lock(recover_mu);
                recover_entered = true;
            }
            recover_cv.notify_all();
            std::unique_lock lock(recover_mu);
            recover_cv.wait_for(lock, std::chrono::seconds(3), [&] { return release_recover; });
        });

    svc.Configure(TempRoot("i01-bytes"), fs.Io(), opts);
    {
        std::unique_lock lock(recover_mu);
        Expect(recover_cv.wait_for(lock, std::chrono::seconds(2), [&] { return recover_entered; }),
            "i01b_recover_entered");
    }
    svc.StartCaptureSession("s-i01b");
    svc.SetCollecting(true);

    const std::string p1 = std::string(200, 'a');
    const std::string p2 = std::string(200, 'b');
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", p1, std::nullopt, "unknown", true)
               .accepted,
        "i01b_r1");
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
               "confirmed", "available", p2, std::nullopt, "unknown", true)
               .accepted,
        "i01b_r2");

    ArchiveRecord final2;
    final2.format_version = kArchiveFormatVersion;
    final2.family = "quest_log";
    final2.record_type = "baseline_snapshot";
    final2.payload_version = 1;
    final2.capture_session_id = "s-i01b";
    final2.stream_id = std::string("character:") + kAcct + "/" + kChar;
    final2.sequence = "2";
    final2.account_uuid = kAcct;
    final2.character_uuid = kChar;
    final2.observed_at = "2026-10-18T00:00:01.000Z";
    final2.source = "game_snapshot";
    final2.confidence = "confirmed";
    final2.availability = "available";
    final2.continent = "unknown";
    final2.payload_json = p2;
    final2.record_id = MakeRecordId(
        final2.stream_id, final2.capture_session_id, final2.sequence, final2.family, final2.record_type);
    const auto bytes2 = EncodeRecordLine(final2).size() + 1;

    {
        std::lock_guard lock(recover_mu);
        release_recover = true;
    }
    recover_cv.notify_all();

    {
        std::unique_lock lock(persist_mu);
        Expect(persist_cv.wait_for(lock, std::chrono::seconds(2), [&] { return persist_entered; }),
            "i01b_persist_entered");
    }

    const auto health = svc.Health();
    Expect(health.pending_bytes == bytes2, "i01b_pending_matches_remaining");
    Expect(health.pending_records >= 1, "i01b_pending_records");

    {
        std::lock_guard lock(persist_mu);
        release_persist = true;
    }
    persist_cv.notify_all();
    svc.DrainForTests();
    Expect(svc.Health().pending_bytes == 0, "i01b_drained");
    Expect(svc.Health().durable_sequence == 2, "i01b_durable");
    svc.Shutdown();
}

void TestJ01LongExportPathUnderDeepQuestRoot()
{
    const auto real_io = MakeRealCharacterArchiveIo(FakeSha);
    const auto root_base = std::filesystem::temp_directory_path() / "gwtb_archive_s1r01" / "j01_long";
    if (real_io.remove_path) {
        real_io.remove_path(root_base);
    }
    auto deep = root_base;
    while (true) {
        const auto parent_probe = deep / "exports" / kAcct / kChar / "archive";
        const auto dest_probe = parent_probe
            / "20261020T083721123Z_0123456789abcdef0123456789abcdef.partial" / "streams" / "character"
            / "seg_000001.jsonl";
        if (dest_probe.wstring().size() >= 260) {
            break;
        }
        deep /= "pad_segment_for_max_path_depth";
    }
    deep /= "QuestProgress";
    Expect(real_io.ensure_directory && real_io.ensure_directory(deep), "j01_mkdir");

    const auto parent_probe = deep / "exports" / kAcct / kChar / "archive";
    const auto dest_probe = parent_probe
        / "20261020T083721123Z_0123456789abcdef0123456789abcdef.partial" / "streams" / "character"
        / "seg_000001.jsonl";
    Expect(dest_probe.wstring().size() >= 260, "j01_path_deep_enough");

    CharacterArchiveService svc;
    svc.Configure(deep, real_io, SyncOpts());
    svc.StartCaptureSession("s-j01");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "j01_enqueue");
    svc.DrainForTests();
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-20T08:37:21.123Z", "0123456789abcdef0123456789abcdef",
        "20261020T083721123Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "j01_export_ok");
    Expect(exported.message == "ok", "j01_export_msg");
    Expect(real_io.path_exists && real_io.path_exists(exported.bundle_path), "j01_bundle_exists");
    Expect(real_io.path_exists(exported.bundle_path / "manifest.json"), "j01_manifest");
    Expect(real_io.path_exists(exported.bundle_path / "coverage.json"), "j01_coverage");
    svc.Shutdown();
    if (real_io.remove_path) {
        real_io.remove_path(root_base);
    }
}

void TestJ02DeepSourceSegmentCheckedReadRestartExport()
{
    const auto real_io = MakeRealCharacterArchiveIo(FakeSha);
    const auto root_base = std::filesystem::temp_directory_path() / "gwtb_archive_s1r01" / "j02_src";
    if (real_io.remove_path) {
        real_io.remove_path(root_base);
    }
    auto deep = root_base;
    while (true) {
        const auto archive_root = deep / "QuestProgress" / "archive-v1";
        const auto sessions = archive_root / "_runtime" / "sessions.jsonl";
        const auto segment = archive_root / kAcct / "characters" / kChar / "segments" / "seg_000001.jsonl";
        if (sessions.wstring().size() >= 260 && segment.wstring().size() >= 260) {
            break;
        }
        deep /= "pad_segment_for_max_path_depth";
    }
    const auto quest_root = deep / "QuestProgress";
    Expect(real_io.ensure_directory && real_io.ensure_directory(quest_root), "j02_mkdir");

    const auto archive_root = ResolveArchiveRoot(quest_root);
    const auto sessions_path = ResolveRuntimeMetaDir(archive_root) / "sessions.jsonl";
    const auto segment_path =
        ResolveCharacterStreamDir(archive_root, kAcct, kChar) / MakeSegmentFileName(1);
    Expect(sessions_path.wstring().size() >= 260, "j02_sessions_deep");
    Expect(segment_path.wstring().size() >= 260, "j02_segment_deep");

    {
        CharacterArchiveService svc;
        svc.Configure(quest_root, real_io, SyncOpts());
        svc.StartCaptureSession("s-j02a");
        svc.SetCollecting(true);
        Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:00.000Z", "game_snapshot",
                   "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
                   .accepted,
            "j02_enqueue");
        svc.DrainForTests();
        Expect(svc.Health().durable_sequence == 1, "j02_durable_1");
        Expect(real_io.path_exists(segment_path), "j02_segment_written");
        Expect(real_io.path_exists(sessions_path), "j02_sessions_written");

        std::string checked;
        Expect(real_io.read_text_checked && real_io.read_text_checked(segment_path, &checked),
            "j02_checked_segment");
        Expect(!checked.empty(), "j02_checked_segment_body");
        std::string checked_sessions;
        Expect(real_io.read_text_checked(sessions_path, &checked_sessions), "j02_checked_sessions");
        Expect(!checked_sessions.empty(), "j02_checked_sessions_body");

        Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:01.000Z", "game_snapshot",
                   "confirmed", "available", "{\"n\":2}", std::nullopt, "unknown", true)
                   .accepted,
            "j02_enqueue2");
        svc.DrainForTests();
        Expect(svc.Health().durable_sequence == 2, "j02_durable_2");
        svc.EndCaptureSession(false);
        svc.Shutdown();
    }

    {
        CharacterArchiveService svc2;
        svc2.Configure(quest_root, real_io, SyncOpts());
        svc2.StartCaptureSession("s-j02b");
        svc2.SetCollecting(true);
        Expect(svc2.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-18T00:00:02.000Z", "game_snapshot",
                   "confirmed", "available", "{\"n\":3}", std::nullopt, "unknown", true)
                   .accepted,
            "j02_restart_enqueue");
        svc2.DrainForTests();
        Expect(svc2.Health().durable_sequence == 3, "j02_restart_durable");
        const auto exported = svc2.ExportCharacterArchiveBundle(
            kAcct, kChar, "2026-10-20T08:37:21.123Z", "0123456789abcdef0123456789abcdef",
            "20261020T083721123Z");
        Expect(exported.status == ArchiveExportStatus::Ok, "j02_export_ok");
        Expect(exported.message == "ok", "j02_export_msg");
        Expect(real_io.path_exists(exported.bundle_path / "manifest.json"), "j02_manifest");
        svc2.Shutdown();
    }

    if (real_io.remove_path) {
        real_io.remove_path(root_base);
    }
}

}

void TestK01CleanShutdownWritesNoEmptyUncleanEnd()
{
    const auto root = TempRoot("k01");
    auto sha = [](std::string_view bytes) { return FakeSha(bytes); };
    const auto sessions_path = ResolveRuntimeMetaDir(ResolveArchiveRoot(root)) / L"sessions.jsonl";
    auto read_sessions = [&]() {
        std::ifstream in(sessions_path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    auto count = [](const std::string& text, const std::string& needle) {
        size_t n = 0;
        for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) {
            ++n;
        }
        return n;
    };
    {
        CharacterArchiveService svc;
        svc.Configure(root, MakeRealCharacterArchiveIo(sha), SyncOpts());
        svc.StartCaptureSession("k01-session");
        svc.SetCollecting(true);
        svc.EndCaptureSession(false);
        svc.EndCaptureSession(true);
        svc.Shutdown();
    }
    const auto sessions = read_sessions();
    Expect(count(sessions, "\"type\":\"session_start\"") == 1, "k01_one_start");
    Expect(count(sessions, "\"type\":\"session_end\"") == 1, "k01_one_end");
    Expect(sessions.find("\"captureSessionId\":\"\"") == std::string::npos, "k01_no_empty_id");
    Expect(sessions.find("\"unclean\":true") == std::string::npos, "k01_no_unclean_end");

    {
        CharacterArchiveService restarted;
        restarted.Configure(root, MakeRealCharacterArchiveIo(sha), SyncOpts());
        const auto health = restarted.Health();
        Expect(health.coverage_summary.find("uncleanSession") == std::string::npos, "k01_restart_clean");
        Expect(health.coverage_summary.find("unpaired_sessions=") == std::string::npos, "k01_restart_paired");
        restarted.Shutdown();
    }

    {
        CharacterArchiveService svc;
        svc.Configure(root, MakeRealCharacterArchiveIo(sha), SyncOpts());
        svc.StartCaptureSession("k01-crash");
        svc.EndCaptureSession(true);
        svc.Shutdown();
    }
    const auto after_unclean = read_sessions();
    Expect(after_unclean.find("{\"type\":\"session_end\",\"captureSessionId\":\"k01-crash\",\"unclean\":true}")
            != std::string::npos,
        "k01_active_unclean_end_kept");
}

void RunCharacterArchiveTests()
{
    TestA01DefaultCollectWithoutWindows();
    TestA02BaselineThenUnchanged();
    TestA03TwoIdenticalPayloadEvents();
    TestA04CrossCharacterIsolation();
    TestA05LoadingAvailability();
    TestA06RawFloodRoundTrip();
    TestServiceGeneratedFloodEventsReachArchive();
    TestAppendJourneyEventsAddedSinceDedupes();
    TestA07MapAndSequenceOrder();
    TestA08WriteFailureNoFalseDurable();
    TestA09TruncatedTailUnclean();
    TestA10CorruptMiddleListedInExport();
    TestA11QueueOverflow();
    TestA12ExportWhileCollecting();
    TestA13ExportCollision();
    TestA14UnknownFamilyPreserved();
    TestA15CodecRoundTripDoesNotTouchStore();
    TestA16ServiceWriterReaderExport();
    TestA17PauseAndReject();
    TestA18LoadManyRecords();
    TestR07SemanticDedupIgnoresObservedAtKeepsAvailability();
    TestR02RestartDoesNotReuseRecordIds();
    TestR04ExportReadFailure();
    TestD04GapDoesNotFailExport();
    TestD06IncompatibleFormatBlocksWrites();
    TestD08MapContextBreaksDedup();
    TestD07ProductionRestartContinuesSequence();
    TestE01ExportFailsFiniteOnPersistentWriteError();
    TestE02MetaWriteFailurePreserved();
    TestE03MetaSharesQueueBudget();
    TestE04UnpairedSessionMarkedUnclean();
    TestE07RollbackFailureBlocksAlreadyDurable();
    TestF01MetaHalfWriteRetryIdempotentAndExportClearsHealth();
    TestF02SuppressedGapSurvivesExportAndRestart();
    TestF03UnpairedSessionsSurviveCleanFollowupSession();
    TestF04RecoveryIoDoesNotBlockSharedMutex();
    TestF05ListCheckedPropagatesFinalIteratorError();
    TestG01SuppressedFlushFailureFiniteExportAndShutdown();
    TestG02GapDuringFlushKeepsPendingCount();
    TestG03SuppressedGapsStayScoped();
    TestG04ConfigureReturnsDuringBlockedStartupRecovery();
    TestH01RecoveryMergePreservesRuntimeGapSameScope();
    TestH02DeferredSequenceOrderStable();
    TestH02DeferredRetryKeepsIdentity();
    TestH01SameScopeGapDuringFlush();
    TestI01DeferredOversizeUsesFinalEnvelope();
    TestI01DeferredQueueBytesMatchFinalEnvelopes();
    TestJ01LongExportPathUnderDeepQuestRoot();
    TestJ02DeepSourceSegmentCheckedReadRestartExport();
    TestK01CleanShutdownWritesNoEmptyUncleanEnd();
}
