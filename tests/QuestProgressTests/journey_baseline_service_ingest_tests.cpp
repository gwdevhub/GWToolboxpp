#include <Modules/QuestCharacterJourney.h>
#include <Modules/QuestProgressJsonCodec.h>
#include <Modules/QuestProgressService.h>
#include <Modules/QuestProgressStore.h>
#include <Modules/QuestSessionIdentity.h>

#include "test_assert.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

using namespace QuestProgress;
using namespace std::chrono_literals;

namespace {

const char* kAcct = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
const char* kCharA = "11111111-2222-3333-4444-555555555555";
const char* kCharB = "66666666-7777-8888-9999-aaaaaaaaaaaa";
const char* kAcct2 = "bbbbbbbb-cccc-dddd-eeee-ffffffffffff";
constexpr const char* kTs = "2026-09-13T12:00:00.000Z";
constexpr const char* kTs2 = "2026-09-13T12:01:00.000Z";
constexpr const char* kTs3 = "2026-09-13T12:02:00.000Z";
constexpr const char* kTs4 = "2026-09-13T12:03:00.000Z";
constexpr const char* kBadTs = "2026-09-13T12:00:00";

std::filesystem::path MakeTempDir()
{
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    const auto base = std::filesystem::path(tmp) / L"gwtb_quest_baseline_ingest_tests";
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    static std::atomic<uint32_t> seq{0};
    const auto dir = base / std::to_string(GetCurrentProcessId())
        / (std::to_string(GetTickCount64()) + "_" + std::to_string(seq.fetch_add(1)));
    std::filesystem::create_directories(dir, ec);
    return dir;
}

SessionIdentity PersistentId(const char* account, const char* character, const char* name)
{
    return MakeSessionIdentity(account, character, name, "W", false);
}

std::chrono::system_clock::time_point Wall(int offset_sec)
{
    return std::chrono::system_clock::time_point(std::chrono::seconds(1'700'000'000 + offset_sec));
}

struct MutexHold {
    HANDLE ready = nullptr;
    HANDLE release_event = nullptr;
    HANDLE held = nullptr;
    std::thread holder;

    explicit MutexHold(const std::string& mutex_name)
    {
        const std::wstring wide(mutex_name.begin(), mutex_name.end());
        ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        release_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        holder = std::thread([this, wide]() {
            held = CreateMutexW(nullptr, FALSE, wide.c_str());
            if (!held) {
                SetEvent(ready);
                return;
            }
            if (WaitForSingleObject(held, 0) != WAIT_OBJECT_0) {
                SetEvent(ready);
                return;
            }
            SetEvent(ready);
            WaitForSingleObject(release_event, INFINITE);
            ReleaseMutex(held);
            CloseHandle(held);
            held = nullptr;
        });
        WaitForSingleObject(ready, 5000);
    }

    void Release()
    {
        if (release_event) {
            SetEvent(release_event);
        }
        if (holder.joinable()) {
            holder.join();
        }
        if (ready) {
            CloseHandle(ready);
            ready = nullptr;
        }
        if (release_event) {
            CloseHandle(release_event);
            release_event = nullptr;
        }
    }

    ~MutexHold() { Release(); }

    bool ok() const { return held != nullptr; }
};

JourneySnapshotResult Stamp(JourneySnapshotResult snapshot, const SessionIdentity& id)
{
    snapshot.identity_captured = true;
    snapshot.account_key = id.account_key;
    snapshot.character_key = id.character_key;
    return snapshot;
}

JourneySnapshotResult MapsSample(
    const SessionIdentity& id,
    std::vector<uint32_t> ids,
    std::string_view observed_at = kTs)
{
    JourneySnapshotResult snapshot;
    snapshot.raw_flood.observed_at = std::string(observed_at);
    snapshot.raw_flood.maps = MakeRawIdSetFamilyObservation(true, true, std::move(ids));
    NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
    return Stamp(std::move(snapshot), id);
}

void IngestMapsN(
    QuestProgressService& svc,
    const SessionIdentity& id,
    const std::vector<uint32_t>& ids,
    int n,
    std::string_view observed_at = kTs)
{
    for (int i = 0; i < n; ++i) {
        svc.IngestJourneySnapshot(MapsSample(id, ids, observed_at));
    }
}

const StoredCharacter& ActiveCharacter(const QuestProgressService& svc, const SessionIdentity& id)
{
    return svc.account_store().characters.at(id.character_key);
}

void TestVeteranBootstrapZeroEventsPersistReload()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    IngestMapsN(svc, id, {10, 20, 30}, 3);
    const auto& sealed = ActiveCharacter(svc, id);
    Expect(sealed.journey_baselines.maps.state == JourneyBaselineSealState::Sealed, "svc_vet_sealed");
    Expect(sealed.journey_baselines.maps.ids == std::vector<uint32_t>({10, 20, 30}), "svc_vet_ids");
    Expect(sealed.journey_events.empty(), "svc_vet_zero_events");
    Expect(svc.semantic_dirty(), "svc_vet_seal_dirty");
    Expect(svc.Flush(true), "svc_vet_flush");

    QuestProgressService reload;
    reload.Initialize();
    reload.SetStoreDirectory(dir);
    reload.BindIdentity(id);
    const auto& loaded = ActiveCharacter(reload, id);
    Expect(loaded.journey_baselines.maps.state == JourneyBaselineSealState::Sealed, "svc_vet_reload_sealed");
    Expect(loaded.journey_baselines.maps.ids == std::vector<uint32_t>({10, 20, 30}), "svc_vet_reload_ids");
    Expect(loaded.journey_events.empty(), "svc_vet_reload_events");
}

void TestPostSealSingleDeltaAndDedupe()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);
    IngestMapsN(svc, id, {10, 20}, 3);

    svc.IngestJourneySnapshot(MapsSample(id, {10, 20, 30}, kTs2));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 1, "svc_delta_one");
    Expect(ActiveCharacter(svc, id).journey_events[0].kind == "map_unlock", "svc_delta_kind");
    Expect(ActiveCharacter(svc, id).journey_events[0].map_id == 30u, "svc_delta_id");

    svc.IngestJourneySnapshot(MapsSample(id, {10, 20, 30}, kTs3));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 1, "svc_delta_dedupe");
}

void TestPartialLegacyOrphanNoReflood()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");

    AccountProgressStore planted;
    planted.account_key = NormalizeAccountKey(kAcct);
    StoredCharacter character;
    character.character_key = id.character_key;
    character.display_name = "Hero";
    JourneyEventRecord legacy;
    legacy.kind = "map_unlock";
    legacy.subject_key = BuildMapSubjectKey(99);
    legacy.observed_at = "2026-01-01T00:00:00.000Z";
    legacy.map_id = 99;
    character.journey_events.push_back(legacy);
    planted.characters[character.character_key] = character;
    Expect(SaveMergedAccountStore(dir, planted.account_key, planted).status == StoreOpStatus::Ok,
        "svc_legacy_plant");

    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);
    IngestMapsN(svc, id, {10, 20}, 3);
    const auto& sealed = ActiveCharacter(svc, id);
    Expect(sealed.journey_baselines.maps.state == JourneyBaselineSealState::Sealed, "svc_legacy_sealed");
    Expect(sealed.journey_baselines.maps.ids == std::vector<uint32_t>({10, 20}), "svc_legacy_live_inventory");
    Expect(sealed.journey_events.size() == 1, "svc_legacy_no_bootstrap");
    Expect(sealed.journey_events[0].map_id == 99u, "svc_legacy_keeps_orphan");

    svc.IngestJourneySnapshot(MapsSample(id, {10, 20, 30}, kTs2));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 2, "svc_legacy_one_delta");
    Expect(ActiveCharacter(svc, id).journey_events[1].map_id == 30u, "svc_legacy_delta_id");
}

void TestFiveIdFamiliesIndependent()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 3; ++i) {
        JourneySnapshotResult snapshot;
        snapshot.raw_flood.observed_at = kTs;
        snapshot.raw_flood.maps = MakeRawIdSetFamilyObservation(true, true, {1});
        snapshot.raw_flood.heroes = MakeRawIdSetFamilyObservation(true, true, {2});
        NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
        svc.IngestJourneySnapshot(Stamp(std::move(snapshot), id));
    }
    Expect(ActiveCharacter(svc, id).journey_baselines.maps.state == JourneyBaselineSealState::Sealed,
        "svc_indep_maps_sealed");
    Expect(ActiveCharacter(svc, id).journey_baselines.heroes.state == JourneyBaselineSealState::Sealed,
        "svc_indep_heroes_sealed");
    Expect(ActiveCharacter(svc, id).journey_baselines.character_skills.state
            == JourneyBaselineSealState::Unset,
        "svc_indep_skills_unset");
    Expect(ActiveCharacter(svc, id).journey_baselines.professions.state
            == JourneyBaselineSealState::Unset,
        "svc_indep_prof_unset");
    Expect(ActiveCharacter(svc, id).journey_baselines.vanquish_areas.state
            == JourneyBaselineSealState::Unset,
        "svc_indep_vanq_unset");

    for (int i = 0; i < 3; ++i) {
        JourneySnapshotResult snapshot;
        snapshot.raw_flood.observed_at = kTs2;
        snapshot.raw_flood.character_skills = MakeRawIdSetFamilyObservation(true, true, {5});
        snapshot.raw_flood.professions = MakeRawIdSetFamilyObservation(true, true, {3});
        snapshot.raw_flood.vanquish_areas = MakeRawIdSetFamilyObservation(true, true, {7});
        NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
        svc.IngestJourneySnapshot(Stamp(std::move(snapshot), id));
    }
    Expect(ActiveCharacter(svc, id).journey_baselines.character_skills.state
            == JourneyBaselineSealState::Sealed,
        "svc_indep_skills_sealed");
    Expect(ActiveCharacter(svc, id).journey_baselines.professions.state
            == JourneyBaselineSealState::Sealed,
        "svc_indep_prof_sealed");
    Expect(ActiveCharacter(svc, id).journey_baselines.vanquish_areas.state
            == JourneyBaselineSealState::Sealed,
        "svc_indep_vanq_sealed");
    Expect(ActiveCharacter(svc, id).journey_events.empty(), "svc_indep_zero_events");
}

void TestHardModeFalseSealThenTrue()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 3; ++i) {
        JourneySnapshotResult snapshot;
        snapshot.raw_flood.observed_at = kTs;
        snapshot.raw_flood.hard_mode = MakeRawFlagFamilyObservation(true, true, false);
        NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
        svc.IngestJourneySnapshot(Stamp(std::move(snapshot), id));
    }
    Expect(ActiveCharacter(svc, id).journey_baselines.hard_mode.state == JourneyBaselineSealState::Sealed,
        "svc_hm_false_sealed");
    Expect(!ActiveCharacter(svc, id).journey_baselines.hard_mode.unlocked, "svc_hm_false_value");
    Expect(ActiveCharacter(svc, id).journey_events.empty(), "svc_hm_false_no_events");

    JourneySnapshotResult unlocked;
    unlocked.raw_flood.observed_at = kTs2;
    unlocked.raw_flood.hard_mode = MakeRawFlagFamilyObservation(true, true, true);
    NormalizeRawJourneyFloodObservation(unlocked.raw_flood);
    svc.IngestJourneySnapshot(Stamp(std::move(unlocked), id));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 1, "svc_hm_true_one");
    Expect(ActiveCharacter(svc, id).journey_events[0].kind == "hard_mode_unlock", "svc_hm_true_kind");
    Expect(ActiveCharacter(svc, id).journey_baselines.hard_mode.unlocked, "svc_hm_true_unlocked");
}

void TestUnusableEmptyShrinkBadTimestamp()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    IngestMapsN(svc, id, {10, 20}, 2);
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 2, "svc_pre_break_streak");

    JourneySnapshotResult unusable;
    unusable.raw_flood.observed_at = kTs;
    unusable.raw_flood.maps = MakeRawIdSetFamilyObservation(true, false, {10, 20});
    NormalizeRawJourneyFloodObservation(unusable.raw_flood);
    svc.IngestJourneySnapshot(Stamp(std::move(unusable), id));
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_unusable_breaks");
    Expect(ActiveCharacter(svc, id).journey_baselines.maps.state == JourneyBaselineSealState::Unset,
        "svc_unusable_no_seal");

    IngestMapsN(svc, id, {10, 20}, 2);
    JourneySnapshotResult empty;
    empty.raw_flood.observed_at = kTs;
    empty.raw_flood.maps = MakeRawIdSetFamilyObservation(true, true, {});
    NormalizeRawJourneyFloodObservation(empty.raw_flood);
    svc.IngestJourneySnapshot(Stamp(std::move(empty), id));
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_empty_breaks");

    IngestMapsN(svc, id, {10, 20}, 2);
    JourneySnapshotResult shrink;
    shrink.raw_flood.observed_at = kTs;
    shrink.raw_flood.maps = MakeRawIdSetFamilyObservation(true, true, {10});
    NormalizeRawJourneyFloodObservation(shrink.raw_flood);
    svc.IngestJourneySnapshot(Stamp(std::move(shrink), id));
    Expect(ActiveCharacter(svc, id).journey_baselines.maps.state == JourneyBaselineSealState::Unset,
        "svc_shrink_no_seal");

    JourneySnapshotResult bad_ts = MapsSample(id, {10, 20}, kBadTs);
    svc.IngestJourneySnapshot(std::move(bad_ts));
    Expect(ActiveCharacter(svc, id).journey_baselines.maps.state == JourneyBaselineSealState::Unset,
        "svc_bad_ts_no_seal");
}

void TestCharacterAndAccountSwitchFresh()
{
    const auto dir = MakeTempDir();
    auto id_a = PersistentId(kAcct, kCharA, "A");
    auto id_b = PersistentId(kAcct, kCharB, "B");
    auto id_other = PersistentId(kAcct2, kCharA, "Other");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id_a);
    IngestMapsN(svc, id_a, {10, 20}, 2);
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 2, "svc_switch_a_streak");

    svc.BindIdentity(id_b);
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_switch_b_fresh");
    IngestMapsN(svc, id_b, {1}, 1);
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 1, "svc_switch_b_streak");

    svc.BindIdentity(id_a);
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_return_a_no_restore");
    Expect(ActiveCharacter(svc, id_a).journey_baselines.maps.state == JourneyBaselineSealState::Unset,
        "svc_return_a_unset");

    IngestMapsN(svc, id_a, {10, 20}, 2);
    svc.BindIdentity(id_other);
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_acct_fresh");
}

void TestIdentityFenceBlocksMismatchedAndAwaiting()
{
    const auto dir = MakeTempDir();
    auto id_a = PersistentId(kAcct, kCharA, "A");
    auto id_b = PersistentId(kAcct, kCharB, "B");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id_a);

    auto mismatched = MapsSample(id_b, {10, 20});
    svc.IngestJourneySnapshot(std::move(mismatched));
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_fence_mismatch");
    Expect(ActiveCharacter(svc, id_a).journey_baselines.maps.state == JourneyBaselineSealState::Unset,
        "svc_fence_mismatch_unset");

    auto unstamped = MapsSample(id_a, {10, 20});
    unstamped.identity_captured = false;
    unstamped.account_key.clear();
    unstamped.character_key.clear();
    svc.IngestJourneySnapshot(std::move(unstamped));
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_fence_unstamped");

    svc.BindIdentity(id_b);
    svc.BindIdentity(id_a, false, 5, true);
    Expect(svc.awaiting_post_bind_snapshot(), "svc_fence_awaiting");
    svc.IngestJourneySnapshot(MapsSample(id_a, {10, 20}));
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_fence_await_blocks");
}

void TestDetachedFailedFlushPreservesSealedBaseline()
{
    const auto dir = MakeTempDir();
    auto id_a = PersistentId(kAcct, kCharA, "A");
    auto id_b = PersistentId(kAcct, kCharB, "B");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.SetLockTimeoutMs(100);
    svc.BindIdentity(id_a);

    IngestMapsN(svc, id_a, {10, 20, 30}, 3);
    Expect(ActiveCharacter(svc, id_a).journey_baselines.maps.state == JourneyBaselineSealState::Sealed,
        "svc_detach_pre_sealed");
    Expect(svc.semantic_dirty(), "svc_detach_pre_dirty");
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_detach_candidate_cleared");

    JourneyEventRecord keep;
    keep.kind = "level_up";
    keep.subject_key = BuildLevelSubjectKey(12);
    keep.observed_at = kTs4;
    keep.level = 12;
    JourneySnapshotResult nonflood;
    nonflood.new_events.push_back(keep);
    nonflood.identity_captured = true;
    nonflood.account_key = id_a.account_key;
    nonflood.character_key = id_a.character_key;
    svc.IngestJourneySnapshot(std::move(nonflood));
    Expect(ActiveCharacter(svc, id_a).journey_events.size() == 1, "svc_detach_history_pre");

    const auto t0 = std::chrono::steady_clock::now();
    {
        MutexHold hold(BuildAccountMutexName(NormalizeAccountKey(kAcct)));
        Expect(hold.ok(), "svc_detach_mutex");
        svc.BindIdentity(id_b);
    }
    Expect(svc.detached_session_count() == 1, "svc_detach_retained");
    Expect(svc.JourneyBaselineCandidates()->maps.consecutive_matches == 0, "svc_detach_b_candidates");

    const auto* detached = [&]() -> const DetachedDirtySession* {
        for (const auto& [key, session] : svc.detached_sessions()) {
            if (key.character_key == id_a.character_key) {
                return &session;
            }
        }
        return nullptr;
    }();
    Expect(detached != nullptr, "svc_detach_found");
    const auto& detached_char = detached->account_store.characters.at(id_a.character_key);
    Expect(detached_char.journey_baselines.maps.state == JourneyBaselineSealState::Sealed,
        "svc_detach_baseline_kept");
    Expect(detached_char.journey_baselines.maps.ids == std::vector<uint32_t>({10, 20, 30}),
        "svc_detach_baseline_ids");
    Expect(detached_char.journey_events.size() == 1, "svc_detach_history_kept");
    Expect(detached_char.journey_events[0].kind == "level_up", "svc_detach_history_kind");

    svc.Tick(t0 + 2s, Wall(20));
    svc.Tick(t0 + 3s, Wall(21));
    Expect(svc.detached_session_count() == 0, "svc_detach_retry_cleared");

    QuestProgressService verify;
    verify.Initialize();
    verify.SetStoreDirectory(dir);
    verify.BindIdentity(id_a);
    Expect(ActiveCharacter(verify, id_a).journey_baselines.maps.state == JourneyBaselineSealState::Sealed,
        "svc_detach_reload_sealed");
    Expect(ActiveCharacter(verify, id_a).journey_baselines.maps.ids
            == std::vector<uint32_t>({10, 20, 30}),
        "svc_detach_reload_ids");
    Expect(ActiveCharacter(verify, id_a).journey_events.size() == 1, "svc_detach_reload_history");
    Expect(verify.JourneyBaselineCandidates()->maps.consecutive_matches == 0,
        "svc_detach_reload_no_candidate");
}

JourneySnapshotResult SkillPointsSample(
    const SessionIdentity& id,
    uint32_t amount,
    std::string_view observed_at = kTs)
{
    JourneySnapshotResult snapshot;
    snapshot.skill_points_earned = amount;
    snapshot.raw_flood.observed_at = std::string(observed_at);
    snapshot.raw_flood.skill_points = MakeRawAmountFamilyObservation(true, true, amount);
    NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
    return Stamp(std::move(snapshot), id);
}

void IngestSkillPointsN(
    QuestProgressService& svc,
    const SessionIdentity& id,
    uint32_t amount,
    int n,
    std::string_view observed_at = kTs)
{
    for (int i = 0; i < n; ++i) {
        svc.IngestJourneySnapshot(SkillPointsSample(id, amount, observed_at));
    }
}

void TestSkillPointsServiceSealDeltaRegression()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    IngestSkillPointsN(svc, id, 40, 3);
    const auto& sealed = ActiveCharacter(svc, id);
    Expect(sealed.journey_baselines.skill_points.state == JourneyBaselineSealState::Sealed,
        "svc_sp_sealed");
    Expect(sealed.skill_points_earned == 40u, "svc_sp_seal_snapshot");
    Expect(sealed.journey_events.empty(), "svc_sp_seal_zero_events");

    svc.IngestJourneySnapshot(SkillPointsSample(id, 100, kTs2));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 2, "svc_sp_delta_two");
    Expect(ActiveCharacter(svc, id).journey_events[0].amount == 50u, "svc_sp_delta_50");
    Expect(ActiveCharacter(svc, id).journey_events[1].amount == 100u, "svc_sp_delta_100");
    Expect(ActiveCharacter(svc, id).skill_points_earned == 100u, "svc_sp_delta_snapshot");

    svc.IngestJourneySnapshot(SkillPointsSample(id, 100, kTs3));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 2, "svc_sp_dedupe");

    svc.IngestJourneySnapshot(SkillPointsSample(id, 60, kTs4));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 2, "svc_sp_regress_no_event");
    Expect(ActiveCharacter(svc, id).skill_points_earned == 100u, "svc_sp_regress_keeps_max");

    svc.IngestJourneySnapshot(SkillPointsSample(id, 100, kTs4));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 2, "svc_sp_recover_no_dup");
    Expect(ActiveCharacter(svc, id).skill_points_earned == 100u, "svc_sp_recover_snapshot");
    Expect(svc.Flush(true), "svc_sp_flush");

    QuestProgressService reload;
    reload.Initialize();
    reload.SetStoreDirectory(dir);
    reload.BindIdentity(id);
    Expect(ActiveCharacter(reload, id).journey_baselines.skill_points.state
            == JourneyBaselineSealState::Sealed,
        "svc_sp_reload_sealed");
    Expect(ActiveCharacter(reload, id).skill_points_earned == 100u, "svc_sp_reload_snapshot");
    Expect(ActiveCharacter(reload, id).journey_events.size() == 2, "svc_sp_reload_events");
}

void TestSkillPointsIdentityFenceRejectsForeignAndAwaiting()
{
    const auto dir = MakeTempDir();
    auto id_a = PersistentId(kAcct, kCharA, "A");
    auto id_b = PersistentId(kAcct, kCharB, "B");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id_a);

    svc.IngestJourneySnapshot(SkillPointsSample(id_b, 200, kTs));
    Expect(!ActiveCharacter(svc, id_a).skill_points_earned.has_value(), "svc_sp_fence_foreign_no_snapshot");
    Expect(ActiveCharacter(svc, id_a).journey_baselines.skill_points.state
            == JourneyBaselineSealState::Unset,
        "svc_sp_fence_foreign_unset");
    Expect(ActiveCharacter(svc, id_a).journey_events.empty(), "svc_sp_fence_foreign_no_events");
    Expect(svc.JourneyBaselineCandidates()->skill_points.consecutive_matches == 0,
        "svc_sp_fence_foreign_no_streak");

    IngestSkillPointsN(svc, id_a, 40, 3, kTs2);
    Expect(ActiveCharacter(svc, id_a).journey_baselines.skill_points.state
            == JourneyBaselineSealState::Sealed,
        "svc_sp_fence_own_sealed");
    Expect(ActiveCharacter(svc, id_a).skill_points_earned == 40u, "svc_sp_fence_own_snapshot");
    Expect(ActiveCharacter(svc, id_a).journey_events.empty(), "svc_sp_fence_own_zero_catchup");
    Expect(svc.Flush(true), "svc_sp_fence_flush_before_rebind");

    svc.BindIdentity(id_b);
    svc.BindIdentity(id_a, false, 5, true);
    Expect(svc.awaiting_post_bind_snapshot(), "svc_sp_fence_awaiting");
    Expect(ActiveCharacter(svc, id_a).skill_points_earned == 40u, "svc_sp_fence_await_keeps_pre");

    svc.IngestJourneySnapshot(SkillPointsSample(id_a, 500, kTs3));
    Expect(svc.awaiting_post_bind_snapshot(), "svc_sp_fence_await_still");
    Expect(ActiveCharacter(svc, id_a).skill_points_earned == 40u, "svc_sp_fence_await_no_raise");
    Expect(ActiveCharacter(svc, id_a).journey_events.empty(), "svc_sp_fence_await_no_events");
    Expect(ActiveCharacter(svc, id_a).journey_baselines.skill_points.state
            == JourneyBaselineSealState::Sealed,
        "svc_sp_fence_await_stays_sealed");
}

void TestNonFloodEventsUnchangedAlongsideSeal()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 3; ++i) {
        JourneySnapshotResult snapshot = MapsSample(id, {10, 20});
        snapshot.level = 8;
        snapshot.observed_map_id = 73;
        if (i == 0) {
            JourneyEventRecord level_up;
            level_up.kind = "level_up";
            level_up.subject_key = BuildLevelSubjectKey(8);
            level_up.observed_at = kTs;
            level_up.level = 8;
            snapshot.new_events.push_back(level_up);
            JourneyEventRecord map_enter;
            map_enter.kind = "map_enter";
            map_enter.subject_key = BuildMapSubjectKey(73);
            map_enter.observed_at = kTs;
            map_enter.map_id = 73;
            snapshot.new_events.push_back(map_enter);
        }
        svc.IngestJourneySnapshot(std::move(snapshot));
    }

    const auto& character = ActiveCharacter(svc, id);
    Expect(character.journey_baselines.maps.state == JourneyBaselineSealState::Sealed,
        "svc_nonflood_sealed");
    Expect(character.journey_events.size() == 2, "svc_nonflood_only_two");
    Expect(character.journey_events[0].kind == "level_up", "svc_nonflood_level");
    Expect(character.journey_events[1].kind == "map_enter", "svc_nonflood_map");
    Expect(character.last_known_level == 8u, "svc_nonflood_level_field");
    Expect(character.last_map_id == 73u, "svc_nonflood_map_field");
}

JourneySnapshotResult RareFamiliesSample(
    const SessionIdentity& id,
    std::vector<uint32_t> heroes,
    std::vector<uint32_t> vanquish,
    std::vector<uint32_t> professions,
    std::string_view observed_at)
{
    JourneySnapshotResult snapshot;
    snapshot.raw_flood.observed_at = std::string(observed_at);
    snapshot.raw_flood.heroes = MakeRawIdSetFamilyObservation(true, true, std::move(heroes));
    snapshot.raw_flood.vanquish_areas = MakeRawIdSetFamilyObservation(true, true, std::move(vanquish));
    snapshot.raw_flood.professions = MakeRawIdSetFamilyObservation(true, true, std::move(professions));
    NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
    return Stamp(std::move(snapshot), id);
}

size_t CountEvents(const StoredCharacter& character, std::string_view kind)
{
    size_t count = 0;
    for (const auto& event : character.journey_events) {
        if (event.kind == kind) {
            ++count;
        }
    }
    return count;
}

void TestEmptyBaselineSealsThenFirstUnlocksEmit()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 3; ++i) {
        svc.IngestJourneySnapshot(RareFamiliesSample(id, {}, {}, {}, kTs));
    }
    const auto& sealed = ActiveCharacter(svc, id);
    Expect(sealed.journey_baselines.heroes.state == JourneyBaselineSealState::Sealed, "eb_heroes_sealed");
    Expect(sealed.journey_baselines.heroes.ids.empty(), "eb_heroes_empty_ids");
    Expect(sealed.journey_baselines.vanquish_areas.state == JourneyBaselineSealState::Sealed,
        "eb_vanq_sealed");
    Expect(sealed.journey_baselines.vanquish_areas.ids.empty(), "eb_vanq_empty_ids");
    Expect(sealed.journey_baselines.professions.state == JourneyBaselineSealState::Sealed,
        "eb_prof_sealed");
    Expect(sealed.journey_baselines.professions.ids.empty(), "eb_prof_empty_ids");
    Expect(sealed.journey_events.empty(), "eb_seal_no_events");

    svc.IngestJourneySnapshot(RareFamiliesSample(id, {5}, {22}, {3}, kTs2));
    const auto& after = ActiveCharacter(svc, id);
    Expect(CountEvents(after, "hero_unlock") == 1, "eb_first_hero_event");
    Expect(CountEvents(after, "vanquish_area") == 1, "eb_first_vanquish_event");
    Expect(CountEvents(after, "profession_unlock") == 1, "eb_first_profession_event");
    Expect(after.journey_events.size() == 3, "eb_three_events_total");

    svc.IngestJourneySnapshot(RareFamiliesSample(id, {5}, {22}, {3}, kTs3));
    Expect(ActiveCharacter(svc, id).journey_events.size() == 3, "eb_repeat_no_duplicates");
}

void TestEmptyBaselineNeedsThreeStableSamples()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    svc.IngestJourneySnapshot(RareFamiliesSample(id, {}, {}, {}, kTs));
    svc.IngestJourneySnapshot(RareFamiliesSample(id, {}, {}, {}, kTs));
    Expect(ActiveCharacter(svc, id).journey_baselines.heroes.state == JourneyBaselineSealState::Unset,
        "ebs_two_empty_not_sealed");
    svc.IngestJourneySnapshot(RareFamiliesSample(id, {5}, {22}, {3}, kTs2));
    Expect(ActiveCharacter(svc, id).journey_baselines.heroes.state == JourneyBaselineSealState::Unset,
        "ebs_nonempty_restarts_streak");
    Expect(ActiveCharacter(svc, id).journey_events.empty(), "ebs_no_events_before_seal");
    for (int i = 0; i < 2; ++i) {
        svc.IngestJourneySnapshot(RareFamiliesSample(id, {5}, {22}, {3}, kTs2));
    }
    const auto& character = ActiveCharacter(svc, id);
    Expect(character.journey_baselines.heroes.state == JourneyBaselineSealState::Sealed, "ebs_nonempty_sealed");
    Expect(character.journey_baselines.heroes.ids == std::vector<uint32_t>{5}, "ebs_nonempty_ids");
    Expect(character.journey_events.empty(), "ebs_nonempty_zero_events");
}

void TestPreexistingNonEmptySetsSealWithoutEvents()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 4; ++i) {
        svc.IngestJourneySnapshot(RareFamiliesSample(id, {2, 9}, {7, 8}, {1, 4}, kTs));
    }
    const auto& character = ActiveCharacter(svc, id);
    Expect(character.journey_baselines.heroes.state == JourneyBaselineSealState::Sealed, "pre_heroes_sealed");
    Expect(character.journey_baselines.heroes.ids == (std::vector<uint32_t>{2, 9}), "pre_heroes_ids");
    Expect(character.journey_baselines.vanquish_areas.ids == (std::vector<uint32_t>{7, 8}), "pre_vanq_ids");
    Expect(character.journey_baselines.professions.ids == (std::vector<uint32_t>{1, 4}), "pre_prof_ids");
    Expect(character.journey_events.empty(), "pre_no_spurious_events");

    svc.IngestJourneySnapshot(RareFamiliesSample(id, {2, 9, 11}, {7, 8}, {1, 4}, kTs2));
    Expect(CountEvents(ActiveCharacter(svc, id), "hero_unlock") == 1, "pre_new_hero_after_seal");
}

void TestEmptyBaselineNotAppliedToMaps()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 4; ++i) {
        JourneySnapshotResult snapshot;
        snapshot.raw_flood.observed_at = kTs;
        snapshot.raw_flood.maps = MakeRawIdSetFamilyObservation(true, true, {});
        NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
        svc.IngestJourneySnapshot(Stamp(std::move(snapshot), id));
    }
    Expect(ActiveCharacter(svc, id).journey_baselines.maps.state == JourneyBaselineSealState::Unset,
        "ebm_maps_not_sealed_empty");
}

void TestUnusableRareFamiliesNeverSealEmpty()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 4; ++i) {
        JourneySnapshotResult snapshot;
        snapshot.raw_flood.observed_at = kTs;
        snapshot.raw_flood.heroes = MakeRawIdSetFamilyObservation(true, false, {});
        snapshot.raw_flood.vanquish_areas = MakeRawIdSetFamilyObservation(true, false, {});
        snapshot.raw_flood.professions = MakeRawIdSetFamilyObservation(false, false, {});
        NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
        svc.IngestJourneySnapshot(Stamp(std::move(snapshot), id));
    }
    const auto& character = ActiveCharacter(svc, id);
    Expect(character.journey_baselines.heroes.state == JourneyBaselineSealState::Unset, "unusable_heroes_unset");
    Expect(character.journey_baselines.vanquish_areas.state == JourneyBaselineSealState::Unset,
        "unusable_vanq_unset");
    Expect(character.journey_baselines.professions.state == JourneyBaselineSealState::Unset,
        "unusable_prof_unset");
}
JourneySnapshotResult SkillsSample(
    const SessionIdentity& id,
    std::vector<uint32_t> skills,
    bool usable,
    std::string_view observed_at)
{
    JourneySnapshotResult snapshot;
    snapshot.raw_flood.observed_at = std::string(observed_at);
    snapshot.raw_flood.character_skills = MakeRawIdSetFamilyObservation(true, usable, std::move(skills));
    NormalizeRawJourneyFloodObservation(snapshot.raw_flood);
    return Stamp(std::move(snapshot), id);
}

void TestEmptySkillBaselineSealsThenFirstSkillUnlockEmits()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 3; ++i) {
        svc.IngestJourneySnapshot(SkillsSample(id, {}, true, kTs));
    }
    const auto& sealed = ActiveCharacter(svc, id);
    Expect(sealed.journey_baselines.character_skills.state == JourneyBaselineSealState::Sealed,
        "es_skills_sealed");
    Expect(sealed.journey_baselines.character_skills.ids.empty(), "es_skills_empty_ids");
    Expect(sealed.journey_events.empty(), "es_seal_no_events");

    svc.IngestJourneySnapshot(SkillsSample(id, {1, 2}, true, kTs2));
    const auto& after = ActiveCharacter(svc, id);
    Expect(CountEvents(after, "skill_unlock") == 2, "es_first_skill_unlock_events");
    Expect(after.journey_baselines.character_skills.ids == (std::vector<uint32_t>{1, 2}), "es_baseline_grows");

    svc.IngestJourneySnapshot(SkillsSample(id, {1, 2}, true, kTs3));
    Expect(CountEvents(ActiveCharacter(svc, id), "skill_unlock") == 2, "es_repeat_no_duplicates");

    svc.IngestJourneySnapshot(SkillsSample(id, {1, 2, 3}, true, kTs4));
    Expect(CountEvents(ActiveCharacter(svc, id), "skill_unlock") == 3, "es_later_skill_unlock");
}

void TestPreexistingSkillSetSealsWithoutEvents()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 4; ++i) {
        svc.IngestJourneySnapshot(SkillsSample(id, {1, 2, 318}, true, kTs));
    }
    const auto& character = ActiveCharacter(svc, id);
    Expect(character.journey_baselines.character_skills.state == JourneyBaselineSealState::Sealed,
        "ps_skills_sealed");
    Expect(character.journey_baselines.character_skills.ids == (std::vector<uint32_t>{1, 2, 318}),
        "ps_skills_ids");
    Expect(character.journey_events.empty(), "ps_no_spurious_events");

    svc.IngestJourneySnapshot(SkillsSample(id, {1, 2, 318, 320}, true, kTs2));
    Expect(CountEvents(ActiveCharacter(svc, id), "skill_unlock") == 1, "ps_new_skill_after_seal");
}

void TestUnusableEmptySkillSamplesNeverSeal()
{
    const auto dir = MakeTempDir();
    auto id = PersistentId(kAcct, kCharA, "Hero");
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id);

    for (int i = 0; i < 4; ++i) {
        svc.IngestJourneySnapshot(SkillsSample(id, {}, false, kTs));
    }
    Expect(ActiveCharacter(svc, id).journey_baselines.character_skills.state
            == JourneyBaselineSealState::Unset,
        "us_unusable_empty_not_sealed");

    svc.IngestJourneySnapshot(SkillsSample(id, {}, true, kTs2));
    svc.IngestJourneySnapshot(SkillsSample(id, {}, true, kTs2));
    Expect(ActiveCharacter(svc, id).journey_baselines.character_skills.state
            == JourneyBaselineSealState::Unset,
        "us_two_usable_empty_not_sealed");
    svc.IngestJourneySnapshot(SkillsSample(id, {}, true, kTs2));
    Expect(ActiveCharacter(svc, id).journey_baselines.character_skills.state
            == JourneyBaselineSealState::Sealed,
        "us_three_usable_empty_sealed");
    Expect(ActiveCharacter(svc, id).journey_events.empty(), "us_no_events");
}

} // namespace

void RunJourneyBaselineServiceIngestTests()
{
    TestVeteranBootstrapZeroEventsPersistReload();
    TestPostSealSingleDeltaAndDedupe();
    TestPartialLegacyOrphanNoReflood();
    TestFiveIdFamiliesIndependent();
    TestHardModeFalseSealThenTrue();
    TestUnusableEmptyShrinkBadTimestamp();
    TestCharacterAndAccountSwitchFresh();
    TestIdentityFenceBlocksMismatchedAndAwaiting();
    TestDetachedFailedFlushPreservesSealedBaseline();
    TestNonFloodEventsUnchangedAlongsideSeal();
    TestSkillPointsServiceSealDeltaRegression();
    TestSkillPointsIdentityFenceRejectsForeignAndAwaiting();
    TestEmptyBaselineSealsThenFirstUnlocksEmit();
    TestEmptyBaselineNeedsThreeStableSamples();
    TestPreexistingNonEmptySetsSealWithoutEvents();
    TestEmptyBaselineNotAppliedToMaps();
    TestEmptySkillBaselineSealsThenFirstSkillUnlockEmits();
    TestPreexistingSkillSetSealsWithoutEvents();
    TestUnusableEmptySkillSamplesNeverSeal();
    TestUnusableRareFamiliesNeverSealEmpty();
}
