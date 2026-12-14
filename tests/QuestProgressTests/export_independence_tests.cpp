#include <Modules/QuestProgressExportPolicy.h>
#include <Modules/QuestProgressService.h>
#include <Modules/QuestProgressContractExporter.h>
#include <Modules/QuestSessionIdentity.h>

#include "test_assert.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>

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

std::filesystem::path MakeTempDir(const char* tag)
{
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    const auto base = std::filesystem::path(tmp) / L"gwtb_export_independence_repair";
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    static std::atomic<uint32_t> seq{0};
    const auto dir = base / std::to_string(GetCurrentProcessId())
        / (std::string(tag) + "_" + std::to_string(GetTickCount64()) + "_"
            + std::to_string(seq.fetch_add(1)));
    std::filesystem::create_directories(dir, ec);
    return dir;
}

SessionIdentity PersistentId(const char* account, const char* character, const char* name)
{
    return MakeSessionIdentity(account, character, name, "W", false);
}

QuestSnapshotQuest Q(uint32_t id)
{
    QuestSnapshotQuest q;
    q.game_quest_id = id;
    return q;
}

QuestSnapshot MakeSnap(uint64_t rev, std::initializer_list<QuestSnapshotQuest> quests)
{
    QuestSnapshot s;
    s.revision = rev;
    s.loading = false;
    s.world_ready = true;
    s.quests = quests;
    return s;
}

QuestSnapshot StampFor(QuestSnapshot snap, const SessionIdentity& id)
{
    snap.identity_captured = true;
    snap.account_key = id.account_key;
    snap.character_key = id.character_key;
    return snap;
}

std::chrono::system_clock::time_point Wall(int offset_sec)
{
    return std::chrono::system_clock::time_point(std::chrono::seconds(1'700'000'000 + offset_sec));
}

void TestCollectionGateIndependentOfDisplayWindows()
{
    Expect(ShouldRunCollection(true, true, false), "export_gate_ready_enabled");
    Expect(!ShouldRunCollection(false, true, false), "export_gate_module_not_ready");
    Expect(!ShouldRunCollection(true, false, false), "export_gate_collection_disabled");
    Expect(!ShouldRunCollection(true, true, true), "export_gate_terminating");
    Expect(!ShouldRunCollection(false, false, true), "export_gate_all_off");
}

void TestLifecycleSingleRegisterUnregister()
{
    bool observation_active = false;
    auto apply = [&](bool ready, bool terminating, bool desired) {
        const auto action =
            NextCollectionLifecycleAction(ready, terminating, desired, observation_active);
        if (action == CollectionLifecycleAction::Start) {
            Expect(!observation_active, "lifecycle_start_only_when_inactive");
            observation_active = true;
        }
        else if (action == CollectionLifecycleAction::Stop) {
            Expect(observation_active, "lifecycle_stop_only_when_active");
            observation_active = false;
        }
        return action;
    };

    Expect(apply(true, false, true) == CollectionLifecycleAction::Start, "lifecycle_first_enable");
    Expect(apply(true, false, true) == CollectionLifecycleAction::None, "lifecycle_no_double_start");
    Expect(observation_active, "lifecycle_active_after_enable");
    Expect(apply(true, false, false) == CollectionLifecycleAction::Stop, "lifecycle_disable");
    Expect(apply(true, false, false) == CollectionLifecycleAction::None, "lifecycle_no_double_stop");
    Expect(!observation_active, "lifecycle_inactive_after_disable");
    Expect(apply(true, false, true) == CollectionLifecycleAction::Start, "lifecycle_reenable");
    Expect(observation_active, "lifecycle_active_after_reenable");
}

void TestLifecycleRapidToggleAndTerminate()
{
    bool observation_active = false;
    auto sync = [&](bool ready, bool terminating, bool desired) {
        const auto action =
            NextCollectionLifecycleAction(ready, terminating, desired, observation_active);
        if (action == CollectionLifecycleAction::Start) {
            observation_active = true;
        }
        else if (action == CollectionLifecycleAction::Stop) {
            observation_active = false;
        }
        return action;
    };

    Expect(sync(true, false, true) == CollectionLifecycleAction::Start, "rapid_start");
    Expect(sync(true, false, false) == CollectionLifecycleAction::Stop, "rapid_stop");
    Expect(sync(true, false, true) == CollectionLifecycleAction::Start, "rapid_restart");
    Expect(sync(true, false, false) == CollectionLifecycleAction::Stop, "rapid_final_stop");
    Expect(!observation_active, "rapid_inactive");

    observation_active = true;
    Expect(sync(true, true, true) == CollectionLifecycleAction::Stop, "terminate_stops_even_if_desired");
    Expect(!observation_active, "terminate_left_inactive");
    Expect(sync(true, true, true) == CollectionLifecycleAction::None, "terminate_no_late_restart");
    Expect(sync(false, false, true) == CollectionLifecycleAction::None, "not_ready_no_restart");
}

void TestTrackerInteractiveGateIgnoresStaleSnapshot()
{
    Expect(
        !TrackerShouldTreatSnapshotAsInteractive(false, true, false, true),
        "tracker_disabled_not_interactive");
    Expect(
        !TrackerShouldTreatSnapshotAsInteractive(true, false, false, true),
        "tracker_inactive_obs_not_interactive");
    Expect(
        !TrackerShouldTreatSnapshotAsInteractive(true, true, true, true),
        "tracker_terminating_not_interactive");
    Expect(
        !TrackerShouldTreatSnapshotAsInteractive(true, true, false, false),
        "tracker_not_ready_snap_not_interactive");
    Expect(
        TrackerShouldTreatSnapshotAsInteractive(true, true, false, true),
        "tracker_ready_interactive");
}

void TestExportBlockReasons()
{
    Expect(
        EvaluateContractExportBlockReason(false, true, false, true, true, false, false)
            == ContractExportBlockReason::ModuleNotReady,
        "export_block_module");
    Expect(
        EvaluateContractExportBlockReason(true, false, false, false, true, false, false)
            == ContractExportBlockReason::CollectionDisabled,
        "export_block_disabled");
    Expect(
        EvaluateContractExportBlockReason(true, true, false, false, true, false, false)
            == ContractExportBlockReason::CollectionDisabled,
        "export_block_obs_inactive");
    Expect(
        EvaluateContractExportBlockReason(true, true, true, true, true, false, false)
            == ContractExportBlockReason::Terminating,
        "export_block_terminating");
    Expect(
        EvaluateContractExportBlockReason(true, true, false, true, false, false, false)
            == ContractExportBlockReason::UnboundIdentity,
        "export_block_unbound");
    Expect(
        EvaluateContractExportBlockReason(true, true, false, true, true, true, false)
            == ContractExportBlockReason::AwaitingFreshObservation,
        "export_block_awaiting");
    Expect(
        EvaluateContractExportBlockReason(true, true, false, true, true, false, true)
            == ContractExportBlockReason::Loading,
        "export_block_loading");
    Expect(
        EvaluateContractExportBlockReason(true, true, false, true, true, false, false)
            == ContractExportBlockReason::None,
        "export_block_ready");
}

void TestUiStateInteractiveAndExportAllowedConsistency()
{
    QuestProgressExportUiState ui;
    ui.collection_desired = true;
    ui.observation_active = true;
    ui.collecting = true;
    ui.terminating = false;
    ui.world_ready = true;
    ui.loading = false;
    ui.identity_persistent = true;
    ui.awaiting_fresh_observation = false;
    ui.export_block = EvaluateContractExportBlockReason(
        true, true, false, true, true, false, false);
    ui.export_allowed = ui.export_block == ContractExportBlockReason::None;
    Expect(TrackerShouldTreatSnapshotAsInteractive(ui), "ui_ready_interactive");
    Expect(ui.export_allowed, "ui_ready_export_allowed");

    ui.loading = true;
    ui.world_ready = false;
    ui.export_block = EvaluateContractExportBlockReason(
        true, true, false, true, true, false, true);
    ui.export_allowed = ui.export_block == ContractExportBlockReason::None;
    Expect(!TrackerShouldTreatSnapshotAsInteractive(ui), "ui_loading_not_interactive");
    Expect(!ui.export_allowed, "ui_loading_export_blocked");
    Expect(ui.export_block == ContractExportBlockReason::Loading, "ui_loading_reason");
}

void TestDisableUnbindPreservesHistoryAndBlocksStaleExportIdentity()
{
    const auto dir = MakeTempDir("pause_history");
    constexpr const char* kAcct = "11111111-1111-1111-1111-111111111111";
    constexpr const char* kCharA = "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa";
    constexpr const char* kCharB = "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb";
    const auto id_a = PersistentId(kAcct, kCharA, "HeroA");
    const auto id_b = PersistentId(kAcct, kCharB, "HeroB");
    auto t0 = std::chrono::steady_clock::now();

    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id_a, false, 0, true);
    svc.IngestSnapshot(StampFor(MakeSnap(1, {Q(101)}), id_a), Wall(10), t0);
    Expect(svc.character_progress().quests.count(101) == 1, "pause_hist_a_live");
    Expect(svc.Flush(true), "pause_hist_flush_a");

    svc.UnbindIdentity();
    Expect(svc.identity().kind == IdentityKind::Unbound, "pause_hist_unbound");
    Expect(!svc.BuildExportCharacterSnapshot().has_value(), "pause_hist_export_blocked_unbound");

    QuestProgressService reload;
    reload.Initialize();
    reload.SetStoreDirectory(dir);
    reload.BindIdentity(id_a, true, 0, true);
    reload.IngestSnapshot(StampFor(MakeSnap(2, {Q(101)}), id_a), Wall(20), t0 + 1s);
    Expect(reload.character_progress().quests.count(101) == 1, "pause_hist_reloaded");

    reload.BindIdentity(id_b, true, 5, true);
    Expect(reload.identity().character_key == id_b.character_key, "pause_switch_to_b");
    Expect(reload.awaiting_post_bind_snapshot(), "pause_b_awaits_fresh");
    Expect(reload.character_progress().quests.count(101) == 0, "pause_b_no_a_quests");

    reload.IngestSnapshot(StampFor(MakeSnap(3, {Q(101)}), id_a), Wall(21), t0 + 2s);
    Expect(reload.awaiting_post_bind_snapshot(), "pause_stale_a_still_waiting");
    Expect(reload.character_progress().quests.count(101) == 0, "pause_stale_a_not_ingested");

    reload.IngestSnapshot(StampFor(MakeSnap(6, {Q(202)}), id_b), Wall(22), t0 + 3s);
    Expect(!reload.awaiting_post_bind_snapshot(), "pause_b_fresh_accepted");
    Expect(reload.character_progress().quests.count(202) == 1, "pause_b_own_quest");
    Expect(reload.character_progress().quests.count(101) == 0, "pause_b_still_no_a");
}

void TestSameCharacterResumeForcesSessionGap()
{
    const auto dir = MakeTempDir("same_char_gap");
    constexpr const char* kAcct = "22222222-2222-2222-2222-222222222222";
    constexpr const char* kChar = "cccccccc-cccc-cccc-cccc-cccccccccccc";
    const auto id = PersistentId(kAcct, kChar, "Hero");
    auto t0 = std::chrono::steady_clock::now();

    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(dir);
    svc.BindIdentity(id, false, 0, true);
    svc.IngestSnapshot(StampFor(MakeSnap(1, {Q(10)}), id), Wall(30), t0);
    Expect(svc.character_progress().quests.count(10) == 1, "gap_has_quest");
    Expect(svc.Flush(true), "gap_flush");

    svc.UnbindIdentity();
    svc.BindIdentity(id, true, 1, true);
    Expect(svc.awaiting_post_bind_snapshot(), "gap_await_fresh_after_resume");

    svc.IngestSnapshot(StampFor(MakeSnap(1, {Q(10)}), id), Wall(31), t0 + 1s);
    Expect(svc.awaiting_post_bind_snapshot(), "gap_stale_rev_still_waiting");

    svc.IngestSnapshot(StampFor(MakeSnap(2, {}), id), Wall(32), t0 + 2s);
    Expect(!svc.awaiting_post_bind_snapshot(), "gap_fresh_empty_log_accepted");
    Expect(svc.character_progress().quests.at(10).state == ProgressState::Unknown, "gap_disappearance_uncertain");
}

void TestExportFingerprintIdempotent()
{
    AccountProgressStore store;
    store.account_key = "33333333-3333-3333-3333-333333333333";
    store.store_format = kStoreFormatId;
    store.store_version = {kStoreFormatMajor, kStoreFormatMinor};

    StoredCharacter ch;
    ch.character_key = store.account_key + "/dddddddd-dddd-dddd-dddd-dddddddddddd";
    ch.display_name = "Hero";
    store.characters.emplace(ch.character_key, ch);

    ContractExportOptions options;
    options.exported_at_utc = "1970-01-01T00:00:00.000Z";
    options.bound_character_key = ch.character_key;
    const auto first = ExportAccountStoreToContractV1(store, options);
    const auto second = ExportAccountStoreToContractV1(store, options);
    Expect(first.status == ContractExportStatus::Ok, "fp_first_ok");
    Expect(second.status == ContractExportStatus::Ok, "fp_second_ok");
    Expect(first.utf8_json == second.utf8_json, "fp_byte_identical_content");
}

}

void RunExportIndependenceTests()
{
    TestCollectionGateIndependentOfDisplayWindows();
    TestLifecycleSingleRegisterUnregister();
    TestLifecycleRapidToggleAndTerminate();
    TestTrackerInteractiveGateIgnoresStaleSnapshot();
    TestExportBlockReasons();
    TestUiStateInteractiveAndExportAllowedConsistency();
    TestDisableUnbindPreservesHistoryAndBlocksStaleExportIdentity();
    TestSameCharacterResumeForcesSessionGap();
    TestExportFingerprintIdempotent();
}
