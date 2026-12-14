#include <Modules/CharacterAccountStorageArchive.h>
#include <Modules/CharacterAccountStorageOwned.h>
#include <Modules/CharacterArchiveService.h>
#include <Modules/CharacterInventoryOwned.h>

#include "test_assert.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace QuestProgress::Archive;

namespace {

std::filesystem::path AsTemp(const char* name)
{
    const auto root = std::filesystem::temp_directory_path() / "gwtb_acct_s2b" / name;
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    return root;
}

CharacterArchiveServiceOptions SyncOpts()
{
    CharacterArchiveServiceOptions o;
    o.sync_writer = true;
    o.write_retry_delay_ms = 1;
    return o;
}

std::string FakeSha(std::string_view bytes)
{
    return "h" + std::to_string(bytes.size());
}

const char* kAcct = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
const char* kAcctB = "bbbbbbbb-cccc-dddd-eeee-ffffffffffff";
const char* kChar = "11111111-2222-3333-4444-555555555555";
const char* kCharB = "22222222-3333-4444-5555-666666666666";

OwnedAccountStorageBagSnapshot MakePane(
    std::string_view key,
    std::string_view at,
    AccountStorageLoadState state,
    bool with_item)
{
    OwnedAccountStorageBagSnapshot snap;
    snap.load_state = state;
    snap.bag.bag_key.assign(key);
    snap.bag.observed_at.assign(at);
    snap.bag.capture_session_id = "sess-a";
    snap.bag.session_generation = 1;
    snap.bag.map_epoch = 10;
    snap.bag.map_id = 42;
    if (state == AccountStorageLoadState::NotLoaded || state == AccountStorageLoadState::Locked) {
        snap.bag.availability = state == AccountStorageLoadState::Locked
            ? OwnedBagAvailability::Unavailable
            : OwnedBagAvailability::NotLoaded;
        snap.bag.complete = state == AccountStorageLoadState::Locked;
        return snap;
    }
    snap.bag.availability = OwnedBagAvailability::Available;
    snap.bag.complete = true;
    snap.bag.capacity = 2;
    snap.bag.items_count = with_item ? 1 : 0;
    OwnedBagSlot s0;
    s0.slot_index = 0;
    if (with_item) {
        s0.presence = OwnedSlotPresence::Present;
        OwnedItemDescriptor item;
        item.item_id = 77;
        item.quantity = 2;
        item.model_id = 9;
        item.item_incarnation = "sess-a|acct_storage|item=77";
        s0.item = item;
    }
    else {
        s0.presence = OwnedSlotPresence::Empty;
    }
    OwnedBagSlot s1;
    s1.slot_index = 1;
    s1.presence = OwnedSlotPresence::Empty;
    snap.bag.slots = {s0, s1};
    return snap;
}

OwnedAccountStorageGoldSnapshot MakeGold(
    std::string_view at, AccountStorageLoadState state, uint32_t gold)
{
    OwnedAccountStorageGoldSnapshot snap;
    snap.observed_at.assign(at);
    snap.capture_session_id = "sess-a";
    snap.session_generation = 1;
    snap.map_epoch = 10;
    snap.map_id = 42;
    snap.load_state = state;
    snap.value_available = state == AccountStorageLoadState::Loaded;
    snap.gold_storage = gold;
    snap.meaning = "absolute_observed";
    return snap;
}

OwnedAccountStorageStatusSnapshot MakeStatus(
    std::string_view at, AccountStorageLoadState overall, bool retained)
{
    OwnedAccountStorageStatusSnapshot snap;
    snap.observed_at.assign(at);
    snap.capture_session_id = "sess-a";
    snap.session_generation = 1;
    snap.map_epoch = 10;
    snap.map_id = 42;
    snap.overall = overall;
    snap.previously_seen_retained = retained;
    snap.storage_panes_unlocked_mask = 0x3fff;
    snap.panes_loaded = overall == AccountStorageLoadState::Loaded ? 1 : 0;
    snap.panes_not_loaded = overall == AccountStorageLoadState::NotLoaded ? 14 : 0;
    snap.materials_loaded = overall == AccountStorageLoadState::Loaded;
    snap.gold_loaded = overall == AccountStorageLoadState::Loaded;
    return snap;
}

size_t CountFamily(const StreamReadResult& read, std::string_view family)
{
    size_t n = 0;
    for (const auto& rec : read.records) {
        if (rec.family == family) {
            ++n;
        }
    }
    return n;
}

void TestAS01PersistSemantics()
{
    Expect(ShouldPersistAccountStorageBagContent(AccountStorageLoadState::Loaded), "as01_loaded");
    Expect(ShouldPersistAccountStorageBagContent(AccountStorageLoadState::KnownEmpty), "as01_empty");
    Expect(ShouldPersistAccountStorageBagContent(AccountStorageLoadState::Partial), "as01_partial");
    Expect(!ShouldPersistAccountStorageBagContent(AccountStorageLoadState::NotLoaded), "as01_not");
    Expect(!ShouldPersistAccountStorageBagContent(AccountStorageLoadState::Locked), "as01_locked");
    Expect(ShouldEmitAccountStorageBagRecord(AccountStorageLoadState::Loaded), "as01_emit_loaded");
    Expect(ShouldEmitAccountStorageBagRecord(AccountStorageLoadState::Locked), "as01_emit_locked");
    Expect(ShouldEmitAccountStorageBagRecord(AccountStorageLoadState::NotLoaded), "as01_emit_not");
    Expect(ShouldEmitAccountStorageBagRecord(AccountStorageLoadState::Partial), "as01_emit_partial");
}

void TestAS02NotLoadedDoesNotWipe()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("as02"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);

    auto loaded = MakePane("storage1", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true);
    Expect(
        IngestAccountStorageBagSnapshot(svc, kAcct, loaded, "game_snapshot", "confirmed", true).accepted == 1,
        "as02_accept");
    auto closed = MakePane("storage1", "2026-10-21T00:00:01.000Z", AccountStorageLoadState::NotLoaded, false);
    Expect(
        IngestAccountStorageBagSnapshot(svc, kAcct, closed, "game_snapshot", "uncertain", false).accepted == 1,
        "as02_emit_not_loaded");
    auto status = MakeStatus("2026-10-21T00:00:01.000Z", AccountStorageLoadState::NotLoaded, true);
    Expect(
        IngestAccountStorageStatusSnapshot(svc, kAcct, status, "game_snapshot", "uncertain", false).accepted == 1,
        "as02_status");
    svc.DrainForTests();
    const auto read = svc.ReadAccountStreamForTests(kAcct);
    Expect(CountFamily(read, kFamilyAccountStorageBag) == 2, "as02_bag_loaded_plus_marker");
    Expect(read.records[0].payload_json.find("\"itemId\":77") != std::string::npos, "as02_item_kept");
    Expect(read.records[0].payload_json.find("\"loadState\":\"loaded\"") != std::string::npos, "as02_first_loaded");
    Expect(
        read.records[1].payload_json.find("\"loadState\":\"not_loaded\"") != std::string::npos,
        "as02_second_not_loaded");
    Expect(CountFamily(read, kFamilyAccountStorageStatus) == 1, "as02_status_rec");
    Expect(
        read.records.back().payload_json.find("\"previouslySeenRetained\":true") != std::string::npos,
        "as02_retained");
    svc.Shutdown();
}

void TestAS03SameAccountCharSwitchNoDup()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("as03"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    AccountStorageObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);
    rt.NoteCharacterContext(kChar);
    rt.Enable();

    auto pane = MakePane("storage1", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true);
    const auto first = IngestAccountStorageBagSnapshot(svc, kAcct, pane, "game_snapshot", "confirmed", true);
    Expect(first.accepted == 1, "as03_first");
    rt.CommitPaneIngest("storage1", pane, first);

    rt.NoteCharacterContext(kCharB);
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);
    Expect(rt.LastPane("storage1") != nullptr, "as03_cache_kept");
    pane.bag.observed_at = "2026-10-21T00:00:01.000Z";
    const auto second = IngestAccountStorageBagSnapshot(svc, kAcct, pane, "game_snapshot", "confirmed", false);
    Expect(second.suppressed == 1, "as03_dedup");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcct), kFamilyAccountStorageBag) == 1, "as03_one");
    svc.Shutdown();
}

void TestAS04AccountSwitchIsolation()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("as04"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    AccountStorageObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);
    rt.Enable();
    auto pane_a = MakePane("storage1", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true);
    const auto r1 = IngestAccountStorageBagSnapshot(svc, kAcct, pane_a, "game_snapshot", "confirmed", true);
    rt.CommitPaneIngest("storage1", pane_a, r1);
    Expect(rt.has_durable_pane_content(), "as04_durable");

    rt.SetAccountIdentity(kAcctB, "s2", 2, 11, 43);
    Expect(!rt.has_durable_pane_content(), "as04_cleared");
    Expect(rt.LastPane("storage1") == nullptr, "as04_no_bleed");

    auto pane_b = MakePane("storage1", "2026-10-21T00:00:02.000Z", AccountStorageLoadState::Loaded, false);
    pane_b.bag.capture_session_id = "s2";
    pane_b.load_state = AccountStorageLoadState::KnownEmpty;
    const auto r2 = IngestAccountStorageBagSnapshot(svc, kAcctB, pane_b, "game_snapshot", "confirmed", true);
    Expect(r2.accepted == 1, "as04_b_accept");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcct), kFamilyAccountStorageBag) == 1, "as04_a");
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcctB), kFamilyAccountStorageBag) == 1, "as04_b");
    Expect(
        svc.ReadAccountStreamForTests(kAcct).records[0].payload_json.find("\"itemId\":77") != std::string::npos,
        "as04_a_item");
    Expect(
        svc.ReadAccountStreamForTests(kAcctB).records[0].payload_json.find("known_empty") != std::string::npos,
        "as04_b_empty");
    svc.Shutdown();
}

void TestAS05RestartRetainsDurable()
{
    const auto root = AsTemp("as05");
    {
        CharacterArchiveService svc;
        svc.Configure(root, MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
        svc.StartCaptureSession("s1");
        svc.SetCollecting(true);
        auto pane = MakePane("material_storage", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true);
        (void)IngestAccountStorageBagSnapshot(svc, kAcct, pane, "game_snapshot", "confirmed", true);
        auto gold = MakeGold("2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, 12345);
        (void)IngestAccountStorageGoldSnapshot(svc, kAcct, gold, "game_snapshot", "confirmed", true);
        svc.DrainForTests();
        svc.Shutdown();
    }
    CharacterArchiveService svc2;
    svc2.Configure(root, MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc2.StartCaptureSession("s2");
    svc2.SetCollecting(true);
    const auto read = svc2.ReadAccountStreamForTests(kAcct);
    Expect(CountFamily(read, kFamilyAccountStorageBag) == 1, "as05_bag");
    Expect(CountFamily(read, kFamilyAccountStorageGold) == 1, "as05_gold");
    Expect(read.records[0].payload_json.find("material_storage") != std::string::npos, "as05_mat");
    Expect(read.records.back().payload_json.find("12345") != std::string::npos
            || read.records[1].payload_json.find("12345") != std::string::npos,
        "as05_gold_val");
    svc2.Shutdown();
}

void TestAS06DedupAndKnownEmpty()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("as06"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    auto empty = MakePane("storage2", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::KnownEmpty, false);
    Expect(
        IngestAccountStorageBagSnapshot(svc, kAcct, empty, "game_snapshot", "confirmed", true).accepted == 1,
        "as06_empty_accept");
    empty.bag.observed_at = "2026-10-21T00:00:01.000Z";
    Expect(
        IngestAccountStorageBagSnapshot(svc, kAcct, empty, "game_snapshot", "confirmed", false).suppressed == 1,
        "as06_dedup");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcct), kFamilyAccountStorageBag) == 1, "as06_one");
    svc.Shutdown();
}

void TestAS07CollectorWriterExport()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("as07"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    (void)IngestAccountStorageBagSnapshot(
        svc, kAcct, MakePane("storage1", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true),
        "game_snapshot", "confirmed", true);
    (void)IngestAccountStorageBagSnapshot(
        svc, kAcct,
        MakePane("material_storage", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::KnownEmpty, false),
        "game_snapshot", "confirmed", true);
    (void)IngestAccountStorageGoldSnapshot(
        svc, kAcct, MakeGold("2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, 50), "game_snapshot",
        "confirmed", true);
    (void)IngestAccountStorageStatusSnapshot(
        svc, kAcct, MakeStatus("2026-10-21T00:00:00.000Z", AccountStorageLoadState::Partial, false),
        "game_snapshot", "uncertain", true);
    Expect(
        svc.EnqueueStateSnapshot(
               "quest_log", kAcct, kChar, "2026-10-21T00:00:00.000Z", "game_snapshot", "confirmed", "available",
               "{\"n\":1}", std::nullopt, "unknown", true)
            .accepted,
        "as07_char_family");
    svc.DrainForTests();
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-21T00:00:02.000Z", "acctexport0123456789abcdef012345", "20261021T000002000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "as07_ok");
    Expect(std::filesystem::exists(exported.bundle_path / "manifest.json"), "as07_manifest");
    Expect(std::filesystem::exists(exported.bundle_path / "streams" / "account"), "as07_acct_stream");
    const auto acct = svc.ReadAccountStreamForTests(kAcct);
    Expect(CountFamily(acct, kFamilyAccountStorageBag) == 2, "as07_bags");
    Expect(CountFamily(acct, kFamilyAccountStorageGold) == 1, "as07_gold");
    Expect(CountFamily(acct, kFamilyAccountStorageStatus) == 1, "as07_status");
    svc.Shutdown();
}

void TestAS08OverflowSignaled()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("as08"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    AccountStorageObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);
    rt.Enable();
    rt.SignalOverflow();
    Expect(rt.overflow_signaled(), "as08_flag");
    svc.DrainForTests();
    Expect(
        svc.Health().last_error == ArchiveHealthCode::GapRecorded
            || svc.Health().last_error_message.find("overflow") != std::string::npos,
        "as08_gap_path");
    auto status = MakeStatus("2026-10-21T00:00:00.000Z", AccountStorageLoadState::Partial, true);
    status.overflow_signaled = true;
    Expect(
        IngestAccountStorageStatusSnapshot(svc, kAcct, status, "game_snapshot", "uncertain", true).accepted == 1,
        "as08_status");
    svc.DrainForTests();
    const auto read = svc.ReadAccountStreamForTests(kAcct);
    bool found = false;
    for (const auto& rec : read.records) {
        if (rec.family == kFamilyAccountStorageStatus
            && rec.payload_json.find("\"overflowSignaled\":true") != std::string::npos) {
            found = true;
        }
    }
    Expect(found, "as08_overflow_payload");
    svc.Shutdown();
}

void TestAS09LegacyCoexistAndPayload()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("as09"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(
        svc.EnqueueStateSnapshot(
               "quest_log", kAcct, "", "2026-10-21T00:00:00.000Z", "game_snapshot", "confirmed", "available",
               "{\"legacy\":1}", std::nullopt, "unknown", true)
            .accepted,
        "as09_legacy");
    auto gold = MakeGold("2026-10-21T00:00:01.000Z", AccountStorageLoadState::Loaded, 9);
    (void)IngestAccountStorageGoldSnapshot(svc, kAcct, gold, "game_snapshot", "confirmed", true);
    svc.DrainForTests();
    const auto read = svc.ReadAccountStreamForTests(kAcct);
    Expect(CountFamily(read, "quest_log") == 1, "as09_old");
    Expect(CountFamily(read, kFamilyAccountStorageGold) == 1, "as09_new");
    const auto payload = BuildAccountStorageGoldPayloadJson(gold);
    Expect(payload.find("\"meaning\":\"absolute_observed\"") != std::string::npos, "as09_meaning");
    Expect(payload.find("\"loadState\":\"loaded\"") != std::string::npos, "as09_state");
    const auto bag_payload = BuildAccountStorageBagPayloadJson(
        MakePane("storage3", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true));
    Expect(bag_payload.find("\"loadState\":\"loaded\"") != std::string::npos, "as09_bag_state");
    Expect(bag_payload.find("\"bagKey\":\"storage3\"") != std::string::npos, "as09_bag_key");
    svc.Shutdown();
}

void TestAS10GoldNotLoadedSkipped()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("as10"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    auto loaded = MakeGold("2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, 100);
    Expect(
        IngestAccountStorageGoldSnapshot(svc, kAcct, loaded, "game_snapshot", "confirmed", true).accepted == 1,
        "as10_accept");
    auto closed = MakeGold("2026-10-21T00:00:01.000Z", AccountStorageLoadState::NotLoaded, 0);
    Expect(
        IngestAccountStorageGoldSnapshot(svc, kAcct, closed, "game_snapshot", "uncertain", false).suppressed == 1,
        "as10_skip");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcct), kFamilyAccountStorageGold) == 1, "as10_one");
    Expect(
        svc.ReadAccountStreamForTests(kAcct).records[0].payload_json.find("100") != std::string::npos, "as10_val");
    svc.Shutdown();
}

void TestAS11RuntimeAccountKeyed()
{
    AccountStorageObservationRuntime rt;
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);
    rt.Enable();
    Expect(rt.force_baseline_pending(), "as11_baseline");
    Expect(rt.PaneNeedsSample("storage1", false), "as11_dirty");
    OwnedAccountStorageBagSnapshot snap =
        MakePane("storage1", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true);
    InventoryArchiveIngestResult ok{};
    ok.accepted = 1;
    rt.CommitPaneIngest("storage1", snap, ok);
    rt.ClearForceBaselinePending();
    Expect(!rt.PaneNeedsSample("storage1", false), "as11_clean");
    rt.MarkPaneDirty("storage1");
    Expect(rt.PaneNeedsSample("storage1", false), "as11_redirty");
    rt.OnAccountSwitch();
    Expect(rt.LastPane("storage1") == nullptr, "as11_switch");
    Expect(rt.force_baseline_pending(), "as11_rebaseline");
}

void TestASR01LogoutReturnKeepsEnabledAndCache()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("asr01"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    AccountStorageObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.Enable();
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);
    rt.NoteCharacterContext(kChar);
    auto pane = MakePane("storage1", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true);
    const auto accepted =
        IngestAccountStorageBagSnapshot(svc, kAcct, pane, "game_snapshot", "confirmed", true);
    rt.CommitPaneIngest("storage1", pane, accepted);
    Expect(rt.enabled(), "asr01_enabled_before");
    Expect(rt.has_durable_pane_content(), "asr01_durable_before");

    rt.ClearBoundIdentity();
    Expect(rt.enabled(), "asr01_enabled_after_logout");
    Expect(!rt.identity_bound(), "asr01_unbound");
    Expect(rt.has_durable_pane_content(), "asr01_cache_survives_logout");
    Expect(rt.LastPane("storage1") != nullptr, "asr01_last_pane_kept");
    Expect(rt.cache_account_uuid() == kAcct, "asr01_cache_account");

    rt.SetAccountIdentity(kAcct, "s2", 2, 11, 42);
    rt.NoteCharacterContext(kCharB);
    Expect(rt.enabled(), "asr01_enabled_on_return");
    Expect(rt.identity_bound(), "asr01_rebound");
    Expect(rt.LastPane("storage1") != nullptr, "asr01_cache_after_char_b");
    Expect(rt.force_baseline_pending(), "asr01_resample_pending");
    svc.Shutdown();
}

void TestASR02ZeroCapacityAndContradiction()
{
    AccountStorageBagSampleFacts facts;
    facts.inventory_present = true;
    facts.pane_unlocked = true;
    facts.bag_pointer_present = true;
    facts.capacity = 0;
    facts.items_count = 0;
    Expect(
        ClassifyAccountStorageBagSample(facts) == AccountStorageLoadState::NotLoaded, "asr02_zero_empty");
    facts.items_count = 4;
    Expect(
        ClassifyAccountStorageBagSample(facts) == AccountStorageLoadState::Partial, "asr02_zero_contradiction");
    facts.capacity = 5;
    facts.items_count = 2;
    facts.slots_present = 1;
    facts.slots_unknown = 0;
    Expect(
        ClassifyAccountStorageBagSample(facts) == AccountStorageLoadState::Partial, "asr02_count_mismatch");
    facts.slots_present = 2;
    Expect(ClassifyAccountStorageBagSample(facts) == AccountStorageLoadState::Loaded, "asr02_loaded");
    facts.slots_present = 0;
    facts.items_count = 0;
    Expect(
        ClassifyAccountStorageBagSample(facts) == AccountStorageLoadState::KnownEmpty, "asr02_known_empty");
    facts.items_count = 0;
    facts.slots_present = 1;
    Expect(
        ClassifyAccountStorageBagSample(facts) == AccountStorageLoadState::Partial,
        "asr02_zero_items_present_mismatch");
    facts.pane_unlocked = false;
    facts.slots_present = 0;
    Expect(ClassifyAccountStorageBagSample(facts) == AccountStorageLoadState::Locked, "asr02_locked");
}

void TestASR03StatusTracksObservedTransitionsAndLocked()
{
    AccountStorageObservationRuntime rt;
    rt.Enable();
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);
    InventoryArchiveIngestResult ok{};
    ok.accepted = 1;

    auto loaded = MakePane("storage1", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true);
    rt.CommitPaneIngest("storage1", loaded, ok);
    Expect(rt.ObservedPane("storage1")->load_state == AccountStorageLoadState::Loaded, "asr03_obs_loaded");

    auto closed = MakePane("storage1", "2026-10-21T00:00:01.000Z", AccountStorageLoadState::NotLoaded, false);
    rt.CommitPaneIngest("storage1", closed, ok);
    Expect(rt.ObservedPane("storage1")->load_state == AccountStorageLoadState::NotLoaded, "asr03_obs_closed");
    Expect(rt.LastPane("storage1")->load_state == AccountStorageLoadState::Loaded, "asr03_durable_kept");

    AccountStorageLoadState states[14];
    for (auto& state : states) {
        state = AccountStorageLoadState::NotLoaded;
    }
    states[0] = AccountStorageLoadState::NotLoaded;
    for (uint32_t i = 1; i < 14; ++i) {
        states[i] = AccountStorageLoadState::Locked;
    }
    const uint32_t mask = 0x1;
    auto status = BuildAccountStorageStatusFromPaneStates(
        "2026-10-21T00:00:01.000Z", "s1", 1, 10, 42, true, mask, states, 14,
        AccountStorageLoadState::NotLoaded, false, false, true, false);
    Expect(status.overall == AccountStorageLoadState::NotLoaded, "asr03_overall_not_loaded");
    Expect(status.panes_locked == 13, "asr03_locked_count");
    Expect(status.panes_not_loaded == 1, "asr03_not_loaded_count");
    Expect(status.previously_seen_retained, "asr03_retained_flag");

    states[0] = AccountStorageLoadState::Partial;
    status = BuildAccountStorageStatusFromPaneStates(
        "2026-10-21T00:00:02.000Z", "s1", 1, 10, 42, true, mask, states, 14,
        AccountStorageLoadState::NotLoaded, false, false, true, false);
    Expect(status.overall == AccountStorageLoadState::Partial, "asr03_overall_partial");
    Expect(status.panes_partial == 1, "asr03_partial_count");
}

void TestASR04GoldUnknownVersusConfirmedZero()
{
    OwnedAccountStorageGoldSnapshot snap;
    AccountStorageGoldSampleFacts facts;
    facts.inventory_present = true;
    facts.storage_gold_evidence = false;
    facts.gold_storage = 0;
    ApplyAccountStorageGoldSampleFacts(snap, facts);
    Expect(snap.load_state == AccountStorageLoadState::NotLoaded, "asr04_unknown_state");
    Expect(!snap.value_available, "asr04_unknown_unavailable");
    Expect(snap.meaning == std::string("unavailable"), "asr04_unknown_meaning");

    CharacterArchiveService svc;
    svc.Configure(AsTemp("asr04"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(
        IngestAccountStorageGoldSnapshot(svc, kAcct, snap, "game_snapshot", "uncertain", true).suppressed == 1,
        "asr04_unknown_skipped");

    facts.storage_gold_evidence = true;
    facts.gold_storage = 0;
    ApplyAccountStorageGoldSampleFacts(snap, facts);
    Expect(snap.load_state == AccountStorageLoadState::Loaded, "asr04_zero_loaded");
    Expect(snap.value_available, "asr04_zero_available");
    Expect(snap.gold_storage == 0, "asr04_zero_value");
    Expect(
        IngestAccountStorageGoldSnapshot(svc, kAcct, snap, "game_snapshot", "confirmed", true).accepted == 1,
        "asr04_zero_persisted");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcct), kFamilyAccountStorageGold) == 1, "asr04_one");
    svc.Shutdown();
}

void TestASR05PartialContentPreserved()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("asr05"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);

    auto full = MakePane("storage1", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Loaded, true);
    Expect(
        IngestAccountStorageBagSnapshot(svc, kAcct, full, "game_snapshot", "confirmed", true).accepted == 1,
        "asr05_full");

    auto partial = MakePane("storage1", "2026-10-21T00:00:01.000Z", AccountStorageLoadState::Partial, true);
    partial.bag.complete = false;
    partial.bag.slots[1].presence = OwnedSlotPresence::Unknown;
    Expect(
        IngestAccountStorageBagSnapshot(svc, kAcct, partial, "game_snapshot", "uncertain", false).accepted == 1,
        "asr05_partial_accept");
    svc.DrainForTests();
    const auto read = svc.ReadAccountStreamForTests(kAcct);
    Expect(CountFamily(read, kFamilyAccountStorageBag) == 2, "asr05_both_records");
    bool saw_partial = false;
    for (const auto& rec : read.records) {
        if (rec.family == kFamilyAccountStorageBag
            && rec.payload_json.find("\"loadState\":\"partial\"") != std::string::npos
            && rec.payload_json.find("\"itemId\":77") != std::string::npos) {
            saw_partial = true;
        }
    }
    Expect(saw_partial, "asr05_partial_payload");

    AccountStorageObservationRuntime rt;
    InventoryArchiveIngestResult ok{};
    ok.accepted = 1;
    rt.CommitPaneIngest("storage1", full, ok);
    rt.CommitPaneIngest("storage1", partial, ok);
    Expect(rt.LastPane("storage1")->load_state == AccountStorageLoadState::Partial, "asr05_runtime_partial");
    Expect(rt.ObservedPane("storage1")->load_state == AccountStorageLoadState::Partial, "asr05_obs_partial");
    svc.Shutdown();
}

void TestASR05CollectorCyclePartialIngest()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("asr05b"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    AccountStorageObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.Enable();
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);

    auto partial = MakePane("storage2", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Partial, true);
    partial.bag.complete = false;
    const auto result =
        IngestAccountStorageBagSnapshot(svc, kAcct, partial, "game_snapshot", "uncertain", true);
    Expect(result.accepted == 1, "asr05b_ingest");
    rt.CommitPaneIngest("storage2", partial, result);
    Expect(!rt.storage_gold_evidence(), "asr05b_partial_not_gold_evidence");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcct), kFamilyAccountStorageBag) == 1, "asr05b_one");
    svc.Shutdown();
}

void TestASR04bPartialZeroSlotsNoGoldEvidencePipeline()
{
    AccountStorageBagSampleFacts bag_facts;
    bag_facts.inventory_present = true;
    bag_facts.pane_unlocked = true;
    bag_facts.bag_pointer_present = true;
    bag_facts.capacity = 4;
    bag_facts.items_count = 0;
    bag_facts.slots_present = 0;
    bag_facts.slots_unknown = 4;
    Expect(
        ClassifyAccountStorageBagSample(bag_facts) == AccountStorageLoadState::Partial,
        "asr04b_classify_partial_zero_readable");

    CharacterArchiveService svc;
    svc.Configure(AsTemp("asr04b"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    AccountStorageObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.Enable();
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);

    auto partial = MakePane("storage3", "2026-10-21T00:00:00.000Z", AccountStorageLoadState::Partial, false);
    partial.load_state = AccountStorageLoadState::Partial;
    partial.bag.complete = false;
    partial.bag.capacity = 4;
    partial.bag.items_count = 0;
    partial.bag.slots.clear();
    for (uint32_t i = 0; i < 4; ++i) {
        OwnedBagSlot slot;
        slot.slot_index = i;
        slot.presence = OwnedSlotPresence::Unknown;
        partial.bag.slots.push_back(slot);
    }
    const auto bag_result =
        IngestAccountStorageBagSnapshot(svc, kAcct, partial, "game_snapshot", "uncertain", true);
    Expect(bag_result.accepted == 1, "asr04b_partial_archived");
    rt.CommitPaneIngest("storage3", partial, bag_result);
    Expect(!rt.storage_gold_evidence(), "asr04b_no_evidence_after_partial");

    OwnedAccountStorageGoldSnapshot gold;
    gold.observed_at = "2026-10-21T00:00:00.000Z";
    gold.capture_session_id = "s1";
    gold.session_generation = 1;
    gold.map_epoch = 10;
    gold.map_id = 42;
    AccountStorageGoldSampleFacts gold_facts;
    gold_facts.inventory_present = true;
    gold_facts.storage_gold_evidence = rt.storage_gold_evidence();
    gold_facts.gold_storage = 0;
    ApplyAccountStorageGoldSampleFacts(gold, gold_facts);
    Expect(gold.load_state == AccountStorageLoadState::NotLoaded, "asr04b_gold_unknown");
    Expect(!gold.value_available, "asr04b_gold_unavailable");
    Expect(
        IngestAccountStorageGoldSnapshot(svc, kAcct, gold, "game_snapshot", "uncertain", true).suppressed == 1,
        "asr04b_gold_not_persisted");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcct), kFamilyAccountStorageBag) == 1, "asr04b_bag_kept");
    Expect(CountFamily(svc.ReadAccountStreamForTests(kAcct), kFamilyAccountStorageGold) == 0, "asr04b_no_gold");
    svc.Shutdown();
}

void TestASL2Mask5LockedMarkersDoNotWipe()
{
    constexpr uint32_t kLiveMask = 5u;
    CharacterArchiveService svc;
    svc.Configure(AsTemp("asl2"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    AccountStorageObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.Enable();
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);

    static constexpr const char* kKeys[14] = {
        "storage1",  "storage2",  "storage3",  "storage4",  "storage5",  "storage6",  "storage7",
        "storage8",  "storage9",  "storage10", "storage11", "storage12", "storage13", "storage14",
    };
    AccountStorageLoadState states[14];
    size_t emit_ok = 0;
    size_t durable_unlocked = 0;
    size_t locked_obs = 0;
    for (uint32_t i = 0; i < 14; ++i) {
        const bool unlocked = (kLiveMask & (1u << i)) != 0;
        states[i] = unlocked ? AccountStorageLoadState::Loaded : AccountStorageLoadState::Locked;
        auto snap = MakePane(kKeys[i], "2026-11-04T01:09:22.000Z", states[i], unlocked);
        const auto result =
            IngestAccountStorageBagSnapshot(svc, kAcct, snap, "game_snapshot", "confirmed", true);
        if (result.accepted == 1) {
            ++emit_ok;
        }
        rt.CommitPaneIngest(kKeys[i], snap, result);
        if (unlocked && rt.LastPane(kKeys[i])) {
            ++durable_unlocked;
        }
        if (!unlocked && rt.LastPane(kKeys[i]) == nullptr
            && rt.ObservedPane(kKeys[i])
            && rt.ObservedPane(kKeys[i])->load_state == AccountStorageLoadState::Locked) {
            ++locked_obs;
        }
    }
    Expect(emit_ok == 14, "asl2_all_emitted");
    Expect(durable_unlocked == 2, "asl2_durable_unlocked_only");
    Expect(locked_obs == 12, "asl2_locked_observed_no_durable");

    auto status = BuildAccountStorageStatusFromPaneStates(
        "2026-11-04T01:09:22.000Z", "s1", 1, 10, 42, true, kLiveMask, states, 14,
        AccountStorageLoadState::Loaded, true, true, false, false);
    Expect(status.storage_panes_unlocked_mask == kLiveMask, "asl2_mask");
    Expect(status.panes_loaded == 2, "asl2_loaded_count");
    Expect(status.panes_locked == 12, "asl2_locked_count");
    Expect(status.panes_not_loaded == 0, "asl2_not_loaded_zero");
    Expect(status.overall == AccountStorageLoadState::Loaded, "asl2_overall_loaded");
    Expect(
        IngestAccountStorageStatusSnapshot(svc, kAcct, status, "game_snapshot", "confirmed", true).accepted == 1,
        "asl2_status");

    svc.DrainForTests();
    const auto read = svc.ReadAccountStreamForTests(kAcct);
    size_t locked_bags = 0;
    size_t loaded_bags = 0;
    bool saw_storage2_locked = false;
    bool saw_storage4_locked = false;
    for (const auto& rec : read.records) {
        if (rec.family != kFamilyAccountStorageBag) {
            continue;
        }
        if (rec.payload_json.find("\"loadState\":\"locked\"") != std::string::npos) {
            ++locked_bags;
            if (rec.payload_json.find("\"bagKey\":\"storage2\"") != std::string::npos) {
                saw_storage2_locked = true;
            }
            if (rec.payload_json.find("\"bagKey\":\"storage4\"") != std::string::npos) {
                saw_storage4_locked = true;
            }
        }
        if (rec.payload_json.find("\"loadState\":\"loaded\"") != std::string::npos) {
            ++loaded_bags;
        }
    }
    Expect(locked_bags == 12, "asl2_twelve_locked_records");
    Expect(loaded_bags == 2, "asl2_two_loaded_records");
    Expect(saw_storage2_locked, "asl2_storage2_locked_marker");
    Expect(saw_storage4_locked, "asl2_storage4_locked_marker");
    Expect(rt.has_durable_pane_content(), "asl2_durable_retained");
    svc.Shutdown();
}

void TestASL3ReadableCloseKeepsLoadedNoFabricatedWipe()
{
    CharacterArchiveService svc;
    svc.Configure(AsTemp("asl3"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    AccountStorageObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.Enable();
    rt.SetAccountIdentity(kAcct, "s1", 1, 10, 42);

    auto open_loaded = MakePane("storage1", "2026-11-04T01:20:00.000Z", AccountStorageLoadState::Loaded, true);
    auto open_result =
        IngestAccountStorageBagSnapshot(svc, kAcct, open_loaded, "game_snapshot", "confirmed", true);
    Expect(open_result.accepted == 1, "asl3_open_accept");
    rt.CommitPaneIngest("storage1", open_loaded, open_result);

    auto still_readable =
        MakePane("storage1", "2026-11-04T01:21:00.000Z", AccountStorageLoadState::Loaded, true);
    auto close_ui_still_readable =
        IngestAccountStorageBagSnapshot(svc, kAcct, still_readable, "game_snapshot", "confirmed", false);
    Expect(
        close_ui_still_readable.accepted == 1 || close_ui_still_readable.suppressed == 1,
        "asl3_still_readable_emitted_or_deduped");
    rt.CommitPaneIngest("storage1", still_readable, close_ui_still_readable);
    Expect(rt.ObservedPane("storage1")->load_state == AccountStorageLoadState::Loaded, "asl3_obs_still_loaded");
    Expect(rt.LastPane("storage1")->load_state == AccountStorageLoadState::Loaded, "asl3_durable_still_loaded");

    AccountStorageLoadState states[14];
    for (auto& state : states) {
        state = AccountStorageLoadState::Locked;
    }
    states[0] = AccountStorageLoadState::Loaded;
    states[2] = AccountStorageLoadState::Loaded;
    auto status = BuildAccountStorageStatusFromPaneStates(
        "2026-11-04T01:21:00.000Z", "s1", 1, 10, 42, true, 5u, states, 14,
        AccountStorageLoadState::Loaded, true, true, false, false);
    Expect(status.overall == AccountStorageLoadState::Loaded, "asl3_overall_still_loaded");
    Expect(status.panes_not_loaded == 0, "asl3_no_fabricated_not_loaded");
    Expect(!status.previously_seen_retained, "asl3_no_retained_while_loaded");

    svc.DrainForTests();
    const auto read = svc.ReadAccountStreamForTests(kAcct);
    bool saw_not_loaded = false;
    for (const auto& rec : read.records) {
        if (rec.family == kFamilyAccountStorageBag
            && rec.payload_json.find("\"loadState\":\"not_loaded\"") != std::string::npos) {
            saw_not_loaded = true;
        }
    }
    Expect(!saw_not_loaded, "asl3_stream_has_no_not_loaded");
    Expect(rt.LastPane("storage1")->bag.slots[0].item.has_value(), "asl3_item_kept");
    svc.Shutdown();
}

} // namespace

void RunCharacterAccountStorageArchiveTests()
{
    TestAS01PersistSemantics();
    TestAS02NotLoadedDoesNotWipe();
    TestAS03SameAccountCharSwitchNoDup();
    TestAS04AccountSwitchIsolation();
    TestAS05RestartRetainsDurable();
    TestAS06DedupAndKnownEmpty();
    TestAS07CollectorWriterExport();
    TestAS08OverflowSignaled();
    TestAS09LegacyCoexistAndPayload();
    TestAS10GoldNotLoadedSkipped();
    TestAS11RuntimeAccountKeyed();
    TestASR01LogoutReturnKeepsEnabledAndCache();
    TestASR02ZeroCapacityAndContradiction();
    TestASR03StatusTracksObservedTransitionsAndLocked();
    TestASR04GoldUnknownVersusConfirmedZero();
    TestASR04bPartialZeroSlotsNoGoldEvidencePipeline();
    TestASR05PartialContentPreserved();
    TestASR05CollectorCyclePartialIngest();
    TestASL2Mask5LockedMarkersDoNotWipe();
    TestASL3ReadableCloseKeepsLoadedNoFabricatedWipe();
}
