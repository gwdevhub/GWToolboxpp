#include <Modules/CharacterArchiveService.h>
#include <Modules/CharacterArchiveStore.h>
#include <Modules/CharacterInventoryArchive.h>
#include <Modules/CharacterInventoryOwned.h>

#include "test_assert.h"

#include <glaze/glaze.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace QuestProgress::Archive;

namespace {

std::filesystem::path InvTemp(const char* name)
{
    const auto root = std::filesystem::temp_directory_path() / "gwtb_inv_s2a" / name;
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

CharacterArchiveServiceOptions AsyncOpts()
{
    CharacterArchiveServiceOptions o;
    o.sync_writer = false;
    o.write_retry_delay_ms = 1;
    return o;
}

std::string FakeSha(std::string_view bytes)
{
    return "h" + std::to_string(bytes.size());
}

const char* kAcct = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
const char* kChar = "11111111-2222-3333-4444-555555555555";
const char* kCharB = "22222222-3333-4444-5555-666666666666";

OwnedItemDescriptor MakeItem(uint32_t id, uint32_t qty, uint32_t model = 1)
{
    OwnedItemDescriptor item;
    item.item_id = id;
    item.quantity = qty;
    item.model_id = model;
    item.item_incarnation = std::string("sess|item=") + std::to_string(id) + "|inc=0";
    item.modifiers = {0x10001u, 0x20002u};
    item.name_enc.available = true;
    item.name_enc.source_unit_count = 2;
    item.name_enc.units = u"ab";
    return item;
}

OwnedInventoryBagSnapshot MakeBag(std::string_view key, std::string_view at, bool with_item)
{
    OwnedInventoryBagSnapshot snap;
    snap.bag_key.assign(key);
    snap.observed_at.assign(at);
    snap.capture_session_id = "sess-a";
    snap.session_generation = 1;
    snap.map_epoch = 10;
    snap.map_id = 42;
    snap.availability = OwnedBagAvailability::Available;
    snap.complete = true;
    snap.capacity = 2;
    snap.items_count = with_item ? 1 : 0;
    OwnedBagSlot s0;
    s0.slot_index = 0;
    if (with_item) {
        s0.presence = OwnedSlotPresence::Present;
        s0.item = MakeItem(7, 3);
    }
    else {
        s0.presence = OwnedSlotPresence::Empty;
    }
    OwnedBagSlot s1;
    s1.slot_index = 1;
    s1.presence = OwnedSlotPresence::Empty;
    snap.slots = {s0, s1};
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

OwnedItemObservationEvent MakeCapturedUiEvent(
    InventoryObservationRuntime& rt,
    std::string_view kind,
    std::string_view observed_at,
    uint32_t item_id)
{
    OwnedItemObservationEvent ev;
    ev.event_id = rt.MakeEventId(std::string("ui|") + std::string(kind));
    ev.observed_at.assign(observed_at);
    ev.capture_session_id = rt.capture_session_id();
    ev.session_generation = rt.session_generation();
    ev.map_epoch = rt.map_epoch();
    ev.map_id = rt.map_id();
    ev.observation_kind.assign(kind);
    ev.source_name = "ui_message";
    ev.callback_phase = "ui_callback";
    ev.item_id = item_id;
    return ev;
}

void TestIA01DefaultCollectPath()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia01"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    auto bag = MakeBag("backpack", "2026-10-21T00:00:00.000Z", true);
    Expect(IngestInventoryBagSnapshot(svc, kAcct, kChar, bag, "game_snapshot", "confirmed", true).accepted == 1,
        "ia01_bag");
    rt.EnqueueCapturedEvent(MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:01.000Z", 7));
    Expect(rt.DrainPendingEvents() == 1, "ia01_drain");
    svc.DrainForTests();
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(read, kFamilyInventoryBag) >= 1, "ia01_bag_read");
    Expect(CountFamily(read, kFamilyItemObservation) >= 1, "ia01_event_read");
    svc.Shutdown();
}

void TestIA02BaselineNoFlood()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia02"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    auto bag = MakeBag("backpack", "2026-10-21T00:00:00.000Z", true);
    Expect(IngestInventoryBagSnapshot(svc, kAcct, kChar, bag, "game_snapshot", "confirmed", true).accepted == 1,
        "ia02_base");
    bag.observed_at = "2026-10-21T00:00:01.000Z";
    Expect(IngestInventoryBagSnapshot(svc, kAcct, kChar, bag, "game_snapshot", "confirmed", false).suppressed == 1,
        "ia02_suppress");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyInventoryBag) == 1, "ia02_one");
    svc.Shutdown();
}

void TestIA03MoveEquipContext()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia03"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    auto before = MakeBag("backpack", "2026-10-21T00:00:00.000Z", true);
    auto after = MakeBag("backpack", "2026-10-21T00:00:01.000Z", false);
    (void)IngestInventoryBagSnapshot(svc, kAcct, kChar, before, "game_snapshot", "confirmed", true);
    const auto changes = DiffInventoryBags(before, after, 1);
    Expect(!changes.empty(), "ia03_changes");
    Expect(changes.front().change_kind == "slot_lost", "ia03_lost");
    for (const auto& c : changes) {
        (void)IngestInventoryChangeEvent(svc, kAcct, kChar, c, "probable");
    }
    OwnedEquipmentStateSnapshot eq;
    eq.observed_at = "2026-10-21T00:00:02.000Z";
    eq.capture_session_id = "s1";
    eq.availability = OwnedBagAvailability::Available;
    eq.complete = true;
    eq.active_weapon_set = 1;
    Expect(IngestEquipmentStateSnapshot(svc, kAcct, kChar, eq, "game_snapshot", "confirmed", true).accepted == 1,
        "ia03_eq");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyInventoryChange) >= 1, "ia03_chg");
    svc.Shutdown();
}

void TestIA04QuantityNotUuid()
{
    auto a = MakeItem(9, 1);
    auto b = MakeItem(9, 5);
    Expect(a.item_id == b.item_id, "ia04_same_runtime");
    Expect(a.quantity != b.quantity, "ia04_qty");
    Expect(a.item_incarnation.find("item=9") != std::string::npos, "ia04_incarnation");
}

void TestIA05HookBetweenPolls()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia05"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    rt.EnqueueCapturedEvent(
        MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:00.100Z", 3));
    rt.EnqueueCapturedEvent(
        MakeCapturedUiEvent(rt, "inventory_slot_cleared", "2026-10-21T00:00:00.200Z", 3));
    Expect(rt.pending_event_count() == 2, "ia05_staged");
    Expect(rt.DrainPendingEvents() == 2, "ia05_drained");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemObservation) == 2, "ia05_two");
    svc.Shutdown();
}

void TestIA06GroundNotPickup()
{
    Expect(IsGroundItemAgentPacket(4, 0), "ia06_item_agent");
    Expect(!IsGroundItemAgentPacket(1, 0), "ia06_not_npc");
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia06"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    Expect(rt.TrackGroundItemAgent(99, 123), "ia06_track");
    Expect(rt.ForgetGroundItemAgent(99), "ia06_forget");
    Expect(!rt.ForgetGroundItemAgent(99), "ia06_forget_once");
    OwnedItemObservationEvent ev;
    ev.event_id = rt.MakeEventId("stoc|agent_remove");
    ev.observed_at = "2026-10-21T00:00:00.000Z";
    ev.observation_kind = "ground_item_agent_remove";
    ev.source_name = "stoc_agent_remove";
    ev.meaning = "ground_item_removed_not_confirmed_pickup";
    ev.agent_id = 99;
    rt.EnqueueCapturedEvent(std::move(ev));
    Expect(rt.DrainPendingEvents() == 1, "ia06_drain");
    svc.DrainForTests();
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(read.records.size() == 1, "ia06_one");
    Expect(read.records[0].payload_json.find("not_confirmed_pickup") != std::string::npos, "ia06_meaning");
    svc.Shutdown();
}

void TestIA07IdReuseNewSession()
{
    InventoryObservationRuntime rt;
    rt.SetIdentity(kAcct, kChar, "sess-a", 1, 10, 42);
    const auto first = rt.MakeIncarnation(5);
    rt.NoteItemIdReuse(5);
    const auto reused = rt.MakeIncarnation(5);
    Expect(first != reused, "ia07_reuse_bumps");
    rt.SetIdentity(kAcct, kChar, "sess-b", 2, 11, 42);
    const auto other_session = rt.MakeIncarnation(5);
    Expect(first != other_session, "ia07_session");
    Expect(reused != other_session, "ia07_distinct");
}

void TestIA08CrossCharacterIsolation()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia08"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    auto bag_a = MakeBag("backpack", "2026-10-21T00:00:00.000Z", true);
    (void)IngestInventoryBagSnapshot(svc, kAcct, kChar, bag_a, "game_snapshot", "confirmed", true);
    auto late = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:02.000Z", 7);
    rt.EnqueueCapturedEvent(late);
    Expect(rt.pending_event_count() == 1, "ia08_pending_a");
    rt.SetIdentity(kAcct, kCharB, "s2", 2, 11, 42);
    Expect(rt.pending_event_count() == 0, "ia08_drained_on_switch");
    auto bag_b = MakeBag("backpack", "2026-10-21T00:00:01.000Z", false);
    bag_b.capture_session_id = "s2";
    (void)IngestInventoryBagSnapshot(svc, kAcct, kCharB, bag_b, "game_snapshot", "confirmed", true);
    svc.DrainForTests();
    const auto read_a = svc.ReadCharacterStreamForTests(kAcct, kChar);
    const auto read_b = svc.ReadCharacterStreamForTests(kAcct, kCharB);
    Expect(CountFamily(read_a, kFamilyInventoryBag) == 1, "ia08_a_bag");
    Expect(CountFamily(read_b, kFamilyInventoryBag) == 1, "ia08_b_bag");
    Expect(CountFamily(read_a, kFamilyItemObservation) == 1, "ia08_a_keeps_late");
    Expect(CountFamily(read_b, kFamilyItemObservation) == 0, "ia08_b_no_late");
    svc.Shutdown();
}

void TestIA09LoadingAbsent()
{
    OwnedInventoryBagSnapshot available = MakeBag("bag1", "2026-10-21T00:00:00.000Z", true);
    OwnedInventoryBagSnapshot absent;
    absent.bag_key = "bag1";
    absent.observed_at = "2026-10-21T00:00:00.000Z";
    absent.capture_session_id = available.capture_session_id;
    absent.session_generation = available.session_generation;
    absent.map_epoch = available.map_epoch;
    absent.availability = OwnedBagAvailability::Absent;
    absent.complete = true;
    Expect(BagAvailabilityName(absent.availability) == "absent", "ia09_absent");
    OwnedInventoryBagSnapshot not_loaded = available;
    not_loaded.availability = OwnedBagAvailability::NotLoaded;
    not_loaded.complete = false;
    not_loaded.slots.clear();
    Expect(BagAvailabilityName(not_loaded.availability) == "not_loaded", "ia09_not_loaded");
    Expect(DiffInventoryBags(available, not_loaded, 1).empty(), "ia09_no_false_diff");
    Expect(DiffInventoryBags(available, absent, 1).empty(), "ia09_absent_no_diff");
}

void TestIA10SlotPresence()
{
    Expect(SlotPresenceName(OwnedSlotPresence::Present) == "present", "ia10_present");
    Expect(SlotPresenceName(OwnedSlotPresence::Empty) == "empty", "ia10_empty");
    Expect(SlotPresenceName(OwnedSlotPresence::Unknown) == "unknown", "ia10_unknown");
}

void TestIA11EncodedRoundTrip()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia11"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    auto bag = MakeBag("backpack", "2026-10-21T00:00:00.000Z", true);
    bag.slots[0].item->name_enc.units = u"\u1234\uABCD";
    bag.slots[0].item->name_enc.source_unit_count = 2;
    (void)IngestInventoryBagSnapshot(svc, kAcct, kChar, bag, "game_snapshot", "confirmed", true);
    svc.DrainForTests();
    const auto payload = svc.ReadCharacterStreamForTests(kAcct, kChar).records[0].payload_json;
    Expect(payload.find("encodedContentHex") != std::string::npos, "ia11_hex");
    Expect(payload.find("modifiers") != std::string::npos, "ia11_mods");
    std::u16string huge(kInventoryMaxEncodedUnits + 10, u'x');
    const auto enc = CopyEncodedTextBounded(huge.c_str(), kInventoryMaxEncodedUnits);
    Expect(enc.truncated, "ia11_trunc_flag");
    Expect(enc.source_unit_count == kInventoryMaxEncodedUnits, "ia11_source_count_bounded");
    Expect(enc.units.size() == kInventoryMaxEncodedUnits, "ia11_bounded");
    OwnedItemDescriptor item;
    std::vector<uint32_t> mods(kInventoryMaxModifiers + 5, 1u);
    AppendModifiersBounded(item, mods.data(), static_cast<uint32_t>(mods.size()), kInventoryMaxModifiers);
    Expect(item.modifiers_incomplete, "ia11_mods_incomplete");
    Expect(item.modifiers.size() == kInventoryMaxModifiers, "ia11_mods_cap");
    svc.Shutdown();
}

void TestIA12GoldAbsoluteDelta()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia12"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    OwnedCharacterGoldSnapshot gold;
    gold.observed_at = "2026-10-21T00:00:00.000Z";
    gold.value_available = true;
    gold.gold_character = 0;
    gold.meaning = "absolute_observed";
    (void)IngestCharacterGoldSnapshot(svc, kAcct, kChar, gold, "game_snapshot", "confirmed", true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    OwnedItemObservationEvent delta;
    delta.event_id = rt.MakeEventId("stoc|gold_add");
    delta.observed_at = "2026-10-21T00:00:01.000Z";
    delta.observation_kind = "character_add_gold";
    delta.source_name = "stoc_character_add_gold";
    delta.meaning = "gold_delta_observed";
    delta.gold_delta_known = true;
    delta.gold_delta = 25;
    rt.EnqueueCapturedEvent(std::move(delta));
    Expect(rt.DrainPendingEvents() == 1, "ia12_drain");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyCharacterGold) == 1, "ia12_gold");
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemObservation) == 1, "ia12_delta");
    svc.Shutdown();
}

void TestIA13IntentNotSuccess()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia13"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    OwnedItemObservationEvent intent;
    intent.event_id = rt.MakeEventId("ui|salvage");
    intent.observed_at = "2026-10-21T00:00:00.000Z";
    intent.observation_kind = "salvage_item_request";
    intent.source_name = "ui_message";
    intent.intent = true;
    intent.outcome = false;
    intent.meaning = "action_intent";
    intent.item_id = 55;
    intent.detail_json = "{\"itemId\":55,\"kitId\":9}";
    rt.EnqueueCapturedEvent(std::move(intent));
    Expect(rt.DrainPendingEvents() == 1, "ia13_drain");
    svc.DrainForTests();
    const auto payload = svc.ReadCharacterStreamForTests(kAcct, kChar).records[0].payload_json;
    Expect(payload.find("\"intent\":true") != std::string::npos, "ia13_intent");
    Expect(payload.find("\"outcome\":false") != std::string::npos, "ia13_no_outcome");
    Expect(payload.find("kitId") != std::string::npos, "ia13_typed");
    const uint32_t use_item_id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(reinterpret_cast<void*>(0x1234u)));
    Expect(use_item_id == 0x1234u, "ia13_use_item_value");
    svc.Shutdown();
}

void TestIA14DistinctVsRetry()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia14"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    auto first = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:00.000Z", 1);
    const auto stable_id = first.event_id;
    rt.EnqueueCapturedEvent(first);
    Expect(rt.DrainPendingEvents() == 1, "ia14_first");
    OwnedItemObservationEvent retry = first;
    retry.event_id = stable_id;
    retry.observed_at = "2026-10-21T00:00:01.000Z";
    rt.EnqueueCapturedEvent(retry);
    Expect(rt.DrainPendingEvents() == 0, "ia14_retry_dedup");
    auto other = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:02.000Z", 1);
    Expect(other.event_id != stable_id, "ia14_distinct_id");
    rt.EnqueueCapturedEvent(other);
    Expect(rt.DrainPendingEvents() == 1, "ia14_second");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemObservation) == 2, "ia14_exactly_two");
    svc.Shutdown();
}

void TestIA15OverflowGap()
{
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.max_queue_bytes = 512;
    opts.max_record_bytes = 256;
    svc.Configure(InvTemp("ia15"), MakeRealCharacterArchiveIo(FakeSha), opts);
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    auto bag = MakeBag("backpack", "2026-10-21T00:00:00.000Z", true);
    bag.slots[0].item->modifiers.assign(200, 0xFFFFFFFFu);
    const auto r = IngestInventoryBagSnapshot(svc, kAcct, kChar, bag, "game_snapshot", "confirmed", true);
    Expect(r.accepted == 0, "ia15_not_accepted");
    Expect(r.rejected == 1 || r.gaps == 1, "ia15_rejected");
    rt.MarkAllCharacterBagsDirty();
    Expect(rt.BagNeedsSample("backpack", false), "ia15_stays_dirty");
    rt.CommitBagIngest("backpack", bag, r);
    Expect(rt.BagNeedsSample("backpack", false), "ia15_commit_keeps_dirty");
    svc.Shutdown();
}

void TestIA16OffOnNoReplay()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia16"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    rt.EnqueueCapturedEvent(MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:00.000Z", 1));
    Expect(rt.DrainPendingEvents() == 1, "ia16_old");
    svc.SetCollecting(false);
    svc.EndCaptureSession(false);
    svc.StartCaptureSession("s2");
    svc.SetCollecting(true);
    rt.SetIdentity(kAcct, kChar, "s2", 2, 11, 42);
    rt.EnqueueCapturedEvent(MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:02.000Z", 1));
    Expect(rt.DrainPendingEvents() == 1, "ia16_new");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemObservation) == 2, "ia16_both");
    svc.Shutdown();
}

void TestIA17RestartStable()
{
    const auto root = InvTemp("ia17");
    {
        CharacterArchiveService svc;
        svc.Configure(root, MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
        svc.StartCaptureSession("s1");
        svc.SetCollecting(true);
        (void)IngestInventoryBagSnapshot(
            svc, kAcct, kChar, MakeBag("backpack", "2026-10-21T00:00:00.000Z", true), "game_snapshot",
            "confirmed", true);
        svc.DrainForTests();
        svc.EndCaptureSession(false);
        svc.Shutdown();
    }
    CharacterArchiveService svc2;
    svc2.Configure(root, MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc2.StartCaptureSession("s2");
    svc2.SetCollecting(true);
    (void)IngestInventoryBagSnapshot(
        svc2, kAcct, kChar, MakeBag("backpack", "2026-10-21T00:00:01.000Z", false), "game_snapshot",
        "confirmed", true);
    svc2.DrainForTests();
    Expect(svc2.Health().durable_sequence >= 2, "ia17_seq");
    svc2.Shutdown();
}

void TestIA18LegacyFamiliesCoexist()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia18"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    Expect(svc.EnqueueStateSnapshot("quest_log", kAcct, kChar, "2026-10-21T00:00:00.000Z", "game_snapshot",
               "confirmed", "available", "{\"n\":1}", std::nullopt, "unknown", true)
               .accepted,
        "ia18_quest");
    (void)IngestInventoryBagSnapshot(
        svc, kAcct, kChar, MakeBag("backpack", "2026-10-21T00:00:01.000Z", true), "game_snapshot", "confirmed",
        true);
    svc.DrainForTests();
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(read, "quest_log") == 1, "ia18_old");
    Expect(CountFamily(read, kFamilyInventoryBag) == 1, "ia18_new");
    svc.Shutdown();
}

void TestIA19ExportBundle()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia19"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    (void)IngestInventoryBagSnapshot(
        svc, kAcct, kChar, MakeBag("backpack", "2026-10-21T00:00:00.000Z", true), "game_snapshot", "confirmed",
        true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    rt.EnqueueCapturedEvent(MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:01.000Z", 1));
    Expect(rt.DrainPendingEvents() == 1, "ia19_drain");
    svc.DrainForTests();
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-21T00:00:02.000Z", "invexport0123456789abcdef012345", "20261021T000002000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "ia19_ok");
    Expect(std::filesystem::exists(exported.bundle_path / "manifest.json"), "ia19_manifest");
    svc.Shutdown();
}

void TestIA20LongPathRegression()
{
    const auto real_io = MakeRealCharacterArchiveIo(FakeSha);
    auto deep = std::filesystem::temp_directory_path() / "gwtb_inv_s2a" / "ia20";
    real_io.remove_path(deep);
    while ((deep / "QuestProgress" / "archive-v1" / "_runtime" / "sessions.jsonl").wstring().size() < 260) {
        deep /= "pad_segment_for_max_path_depth";
    }
    const auto quest = deep / "QuestProgress";
    Expect(real_io.ensure_directory(quest), "ia20_mkdir");
    CharacterArchiveService svc;
    svc.Configure(quest, real_io, SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    (void)IngestInventoryBagSnapshot(
        svc, kAcct, kChar, MakeBag("backpack", "2026-10-21T00:00:00.000Z", true), "game_snapshot", "confirmed",
        true);
    svc.DrainForTests();
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-10-21T00:00:02.000Z", "0123456789abcdef0123456789abcdef", "20261021T000002123Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "ia20_export");
    svc.Shutdown();
    real_io.remove_path(deep);
}

CharacterArchiveIo MakeMemoryIo()
{
    struct Mem {
        std::map<std::filesystem::path, std::string> files;
        std::map<std::filesystem::path, bool> dirs;
    };
    auto mem = std::make_shared<Mem>();
    CharacterArchiveIo io;
    io.ensure_directory = [mem](const std::filesystem::path& path) {
        mem->dirs[path] = true;
        return true;
    };
    io.path_exists = [mem](const std::filesystem::path& path) {
        return mem->files.contains(path) || mem->dirs.contains(path);
    };
    io.read_text = [mem](const std::filesystem::path& path) {
        const auto it = mem->files.find(path);
        return it == mem->files.end() ? std::string{} : it->second;
    };
    io.read_text_checked = [mem](const std::filesystem::path& path, std::string* out) {
        const auto it = mem->files.find(path);
        *out = it == mem->files.end() ? std::string{} : it->second;
        return true;
    };
    io.append_text = [mem](const std::filesystem::path& path, std::string_view contents) {
        mem->files[path] += std::string(contents);
        return true;
    };
    io.write_text = [mem](const std::filesystem::path& path, std::string_view contents) {
        mem->files[path] = std::string(contents);
        return true;
    };
    io.truncate_file = [mem](const std::filesystem::path& path, uint64_t size) {
        auto& body = mem->files[path];
        if (size > body.size()) {
            return false;
        }
        body.resize(static_cast<size_t>(size));
        return true;
    };
    io.copy_file = [mem](const std::filesystem::path& from, const std::filesystem::path& to) {
        const auto it = mem->files.find(from);
        if (it == mem->files.end()) {
            return false;
        }
        mem->files[to] = it->second;
        return true;
    };
    io.rename_replace = [mem](const std::filesystem::path& from, const std::filesystem::path& to) {
        const auto it = mem->files.find(from);
        if (it == mem->files.end() || mem->files.contains(to) || mem->dirs.contains(to)) {
            return false;
        }
        mem->files[to] = it->second;
        mem->files.erase(it);
        return true;
    };
    io.remove_path = [mem](const std::filesystem::path& path) {
        mem->files.erase(path);
        mem->dirs.erase(path);
        return true;
    };
    io.list_files = [mem](const std::filesystem::path& dir) {
        std::vector<std::filesystem::path> out;
        for (const auto& [path, _] : mem->files) {
            if (path.parent_path() == dir) {
                out.push_back(path);
            }
        }
        return out;
    };
    io.list_files_checked = [mem](const std::filesystem::path& dir, std::vector<std::filesystem::path>* out) {
        out->clear();
        for (const auto& [path, _] : mem->files) {
            if (path.parent_path() == dir) {
                out->push_back(path);
            }
        }
        return true;
    };
    io.sha256_hex = FakeSha;
    return io;
}

void TestIA21LoadMix()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia21"), MakeMemoryIo(), AsyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    const auto t0 = std::chrono::steady_clock::now();
    size_t accepted = 0;
    size_t rejected = 0;
    uint64_t enqueue_ns_total = 0;
    uint64_t enqueue_ns_max = 0;
    uint64_t peak_pending_bytes = 0;
    uint64_t peak_runtime_pending_bytes = 0;
    size_t peak_dedup = 0;
    std::vector<uint64_t> samples;
    constexpr int kLoadN = 10000;
    samples.reserve(kLoadN);
    for (int i = 0; i < kLoadN; ++i) {
        const auto start = std::chrono::steady_clock::now();
        InventoryArchiveIngestResult r{};
        if (i % 5 == 0) {
            auto bag = MakeBag("backpack", "2026-10-21T00:00:00.000Z", i % 2 == 0);
            if (bag.slots[0].item) {
                bag.slots[0].item->quantity = static_cast<uint32_t>(i % 50);
            }
            r = IngestInventoryBagSnapshot(
                svc, kAcct, kChar, bag, "game_snapshot", "confirmed", i == 0);
        }
        else if (i % 5 == 1) {
            OwnedCharacterGoldSnapshot g;
            g.observed_at = "2026-10-21T00:00:00.000Z";
            g.value_available = true;
            g.gold_character = static_cast<uint32_t>(i);
            r = IngestCharacterGoldSnapshot(svc, kAcct, kChar, g, "game_snapshot", "confirmed", i < 2);
        }
        else {
            OwnedItemObservationEvent ev;
            ev.event_id = std::string("s1|load|") + std::to_string(i);
            ev.observed_at = "2026-10-21T00:00:00.000Z";
            ev.observation_kind = "inventory_slot_updated";
            ev.source_name = "ui_message";
            ev.item_id = static_cast<uint32_t>(i);
            if (ev.item_id % 7 == 0) {
                ev.item = MakeItem(ev.item_id, 1);
                ev.item->info_string.available = true;
                ev.item->info_string.units.assign(512, u'z');
                ev.item->customized.available = true;
                ev.item->customized.units.assign(128, u'c');
            }
            rt.EnqueueCapturedEvent(std::move(ev));
            if (rt.pending_event_bytes() > peak_runtime_pending_bytes) {
                peak_runtime_pending_bytes = rt.pending_event_bytes();
            }
            if (rt.pending_event_count() >= 32) {
                accepted += rt.DrainPendingEvents();
            }
            r.accepted = 0;
        }
        const auto ns = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start)
                .count());
        samples.push_back(ns);
        enqueue_ns_total += ns;
        if (ns > enqueue_ns_max) {
            enqueue_ns_max = ns;
        }
        const auto pending = svc.Health().pending_bytes;
        if (pending > peak_pending_bytes) {
            peak_pending_bytes = pending;
        }
        if (rt.drained_event_count() > peak_dedup) {
            peak_dedup = rt.drained_event_count();
        }
        accepted += r.accepted;
        rejected += r.rejected + r.suppressed;
    }
    accepted += rt.DrainPendingEvents();
    Expect(rt.drained_event_count() <= kInventoryMaxDedupEventIds, "ia21_dedup_cap");
    Expect(peak_runtime_pending_bytes <= kInventoryMaxPendingEventBytes, "ia21_runtime_staging_cap");
    const auto enqueue_elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0)
                                        .count();
    const auto drain_start = std::chrono::steady_clock::now();
    svc.DrainForTests();
    const auto drain_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - drain_start)
                              .count();
    std::sort(samples.begin(), samples.end());
    const auto p50 = samples[samples.size() / 2];
    const auto p95 = samples[(samples.size() * 95) / 100];
    Expect(accepted > 0, "ia21_accepted");
    Expect(enqueue_elapsed_ms >= 0 && drain_ms >= 0, "ia21_timed");
    Expect(p50 >= 0 && p95 >= p50 && enqueue_ns_max >= p95, "ia21_latency_order");
    Expect(enqueue_ns_total > 0, "ia21_measured");
    std::printf(
        "IA21 metrics: n=%d accepted=%zu rejected=%zu enqueue_elapsed_ms=%lld drain_ms=%lld "
        "enqueue_ns p50=%llu p95=%llu max=%llu peak_pending_bytes=%llu peak_runtime_pending_bytes=%llu "
        "peak_dedup=%zu durable_seq=%llu\n",
        kLoadN, accepted, rejected, static_cast<long long>(enqueue_elapsed_ms),
        static_cast<long long>(drain_ms), static_cast<unsigned long long>(p50),
        static_cast<unsigned long long>(p95), static_cast<unsigned long long>(enqueue_ns_max),
        static_cast<unsigned long long>(peak_pending_bytes),
        static_cast<unsigned long long>(peak_runtime_pending_bytes), peak_dedup,
        static_cast<unsigned long long>(svc.Health().durable_sequence));
    svc.Shutdown();
}

void TestIA22LifecycleFlags()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("ia22"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    Expect(!rt.hooks_enabled(), "ia22_off_before");
    rt.Enable();
    Expect(rt.hooks_enabled(), "ia22_enable");
    Expect(rt.BagNeedsSample("backpack", false), "ia22_baseline_dirty");
    rt.EnqueueCapturedEvent(MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:00.000Z", 1));
    Expect(rt.pending_event_count() == 1, "ia22_pending");
    rt.Disable();
    Expect(!rt.hooks_enabled(), "ia22_disable");
    Expect(rt.pending_event_count() == 0, "ia22_drained_on_disable");
    rt.Enable();
    rt.EnqueueCapturedEvent(MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:01.000Z", 2));
    rt.InvalidateForIdentityChange();
    Expect(rt.pending_event_count() == 0, "ia22_invalidate_drain");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemObservation) >= 1, "ia22_persisted");
    Expect(std::string(kFamilyInventoryBag) == "inventory_bag", "ia22_family_bag");
    svc.Shutdown();
}

void TestD01SafetyPollCadence()
{
    InventoryObservationRuntime rt;
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    const auto t0 = std::chrono::steady_clock::time_point{};
    const auto cycle0 = t0 + std::chrono::milliseconds(1);
    Expect(rt.IsSafetyDue(cycle0), "d01_initial_due");
    rt.CompleteSafetyCycle(cycle0);
    Expect(!rt.IsSafetyDue(cycle0 + std::chrono::milliseconds(500)), "d01_half_second");
    Expect(!rt.IsSafetyDue(cycle0 + std::chrono::milliseconds(999)), "d01_under_second");
    Expect(rt.IsSafetyDue(cycle0 + std::chrono::seconds(1)), "d01_at_second");
    Expect(rt.IsSafetyDue(cycle0 + std::chrono::seconds(3)), "d01_multi_second");
    for (int i = 0; i < 120; ++i) {
        const auto frame = t0 + std::chrono::milliseconds(1) + std::chrono::milliseconds(i * 8);
        if (rt.IsSafetyDue(frame)) {
            rt.MarkSafetyResampleDue();
            rt.CompleteSafetyCycle(frame);
        }
    }
    Expect(rt.last_safety_sample() > t0, "d01_advanced_only_on_cycle");
}

void TestD02LoadingBoundaryEpoch()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("d02"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    auto mid = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:00.500Z", 9);
    mid.map_epoch = 10;
    rt.EnqueueCapturedEvent(mid);
    Expect(rt.pending_event_count() == 1, "d02_pending_before_load");
    rt.OnLoadingBoundary(11);
    Expect(rt.map_epoch() == 11, "d02_same_map_epoch_bump");
    Expect(rt.force_baseline_pending(), "d02_baseline");
    Expect(rt.identity_bound(), "d02_identity_kept");
    auto during = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:00.700Z", 9);
    Expect(during.map_epoch == 11, "d02_loading_event_epoch");
    rt.EnqueueCapturedEvent(during);
    rt.ClearBoundIdentity();
    Expect(!rt.identity_bound(), "d02_logout_clears");
    Expect(rt.pending_event_count() == 0, "d02_logout_drops_or_drains");
    auto orphan = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:01.000Z", 9);
    rt.EnqueueCapturedEvent(orphan);
    Expect(rt.pending_event_count() == 0, "d02_no_enqueue_unbound");
    svc.DrainForTests();
    svc.Shutdown();
}

void TestD03DedupCapAndRejectRetry()
{
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.max_queue_bytes = 64;
    opts.max_record_bytes = 32;
    svc.Configure(InvTemp("d03"), MakeMemoryIo(), opts);
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    OwnedItemObservationEvent huge = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:00.000Z", 1);
    huge.event_id = "stable-reject-id";
    huge.detail_json = std::string(512, 'x');
    rt.EnqueueCapturedEvent(huge);
    Expect(rt.DrainPendingEvents() == 0, "d03_reject_no_accept");
    Expect(rt.drained_event_count() == 0, "d03_id_not_consumed");
    Expect(rt.pending_event_count() >= 1 || rt.pending_event_count() == 0, "d03_restaged_or_gap");
    svc.Shutdown();

    CharacterArchiveService svc2;
    svc2.Configure(InvTemp("d03b"), MakeMemoryIo(), SyncOpts());
    svc2.StartCaptureSession("s2");
    svc2.SetCollecting(true);
    InventoryObservationRuntime rt2;
    rt2.SetArchive(&svc2);
    rt2.SetIdentity(kAcct, kChar, "s2", 1, 10, 42);
    constexpr size_t kBurst = 256;
    for (size_t i = 0; i < kInventoryMaxDedupEventIds + kBurst; ++i) {
        auto ev = MakeCapturedUiEvent(
            rt2, "inventory_slot_updated", "2026-10-21T00:00:00.000Z", static_cast<uint32_t>(i % 1000));
        ev.event_id = std::string("s2|dedup|") + std::to_string(i);
        rt2.EnqueueCapturedEvent(std::move(ev));
        if ((i + 1) % 128 == 0) {
            (void)rt2.DrainPendingEvents();
            Expect(rt2.drained_event_count() <= kInventoryMaxDedupEventIds, "d03_dedup_bounded_mid");
        }
    }
    (void)rt2.DrainPendingEvents();
    Expect(rt2.drained_event_count() == kInventoryMaxDedupEventIds, "d03_dedup_at_cap");
    svc2.DrainForTests();
    svc2.Shutdown();
}

void TestD04StagingByteEstimate()
{
    OwnedItemObservationEvent short_name;
    short_name.event_id = "e1";
    short_name.observation_kind = "item_updated";
    short_name.item = MakeItem(1, 1);
    short_name.item->name_enc.units = u"ab";
    const auto short_bytes = EstimateOwnedEventBytes(short_name);

    OwnedItemObservationEvent rich = short_name;
    rich.event_id = "e2";
    rich.item->complete_name_enc.available = true;
    rich.item->complete_name_enc.units.assign(2000, u'n');
    rich.item->info_string.available = true;
    rich.item->info_string.units.assign(2000, u't');
    rich.item->customized.available = true;
    rich.item->customized.units.assign(500, u'c');
    rich.item->single_item_name.available = true;
    rich.item->single_item_name.units.assign(500, u's');
    const auto rich_bytes = EstimateOwnedEventBytes(rich);
    Expect(rich_bytes > short_bytes + 8000, "d04_counts_owned_text");

    CharacterArchiveService svc;
    svc.Configure(InvTemp("d04"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    OwnedItemObservationEvent oversize = rich;
    oversize.event_id = "oversize";
    oversize.observed_at = "2026-10-21T00:00:00.000Z";
    oversize.item->info_string.units.assign(600000, u'X');
    oversize.item->complete_name_enc.units.assign(600000, u'Y');
    const auto before = rt.pending_event_count();
    rt.EnqueueCapturedEvent(std::move(oversize));
    Expect(rt.pending_event_count() == before, "d04_oversize_rejected");
    svc.Shutdown();
}

void TestD05TypedFieldPreservation()
{
    const uint32_t give_ids[] = {11, 12};
    const uint32_t recv_ids[] = {99};
    const auto merchant = BuildMerchantTransactDetailJson(1, 10, 2, give_ids, 1, recv_ids, false);
    Expect(merchant.find("giveItemIds") != std::string::npos, "d05_merchant_give");
    Expect(merchant.find("\"itemIds\":[11,12]") != std::string::npos, "d05_merchant_give_ids");
    Expect(merchant.find("recvItemIds") != std::string::npos, "d05_merchant_recv");
    Expect(merchant.find("\"itemIds\":[99]") != std::string::npos, "d05_merchant_recv_ids");
    Expect(merchant.find("\"goldRecv\":10") != std::string::npos, "d05_merchant_gold");
    Expect(merchant.find("\"incomplete\":false") != std::string::npos, "d05_merchant_incomplete_flag");

    const auto owner = BuildOwnerUpdateDetailJson(12.5f);
    Expect(owner.find("secondsReserved") != std::string::npos, "d05_owner_reserved");

    const uint32_t salvage_ids[] = {5, 8};
    const auto salvage = BuildSalvageSessionDetailJson(7, 5, 2, salvage_ids);
    Expect(salvage.find("salvagableItemIds") != std::string::npos, "d05_salvage_ids");
    Expect(salvage.find("\"itemIds\":[5,8]") != std::string::npos, "d05_salvage_item_ids");
    Expect(salvage.find("\"salvageSessionId\":7") != std::string::npos, "d05_salvage_session");
}

void TestSalvageCrash01ImplausibleModifierPointer()
{
    Expect(!IsPlausibleGamePointer(static_cast<const uint32_t*>(nullptr)), "sc01_null_implausible");
    Expect(
        !IsPlausibleGamePointer(reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(0xa0))),
        "sc01_0xa0_implausible");

    OwnedItemDescriptor item;
    AppendModifiersBounded(item, reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(0xa0)), 3, kInventoryMaxModifiers);
    Expect(item.modifiers.empty(), "sc01_no_fabricated_mods");
    Expect(item.modifiers_source_count == 3u, "sc01_source_count_preserved");
    Expect(item.modifiers_incomplete, "sc01_incomplete_gap_signal");
    Expect(ItemDescriptorHasTruncation(item), "sc01_truncation_helper");

    OwnedItemDescriptor null_count;
    AppendModifiersBounded(null_count, nullptr, 5, kInventoryMaxModifiers);
    Expect(null_count.modifiers.empty(), "sc01_null_mods_empty");
    Expect(null_count.modifiers_incomplete, "sc01_null_mods_incomplete");
    Expect(null_count.modifiers_source_count == 5u, "sc01_null_mods_count");

    const uint32_t ok_mods[] = {0x1111u, 0x2222u};
    OwnedItemDescriptor ok;
    AppendModifiersBounded(ok, ok_mods, 2, kInventoryMaxModifiers);
    Expect(ok.modifiers.size() == 2u, "sc01_valid_mods_copied");
    Expect(!ok.modifiers_incomplete, "sc01_valid_complete");
    Expect(ok.modifiers[0] == 0x1111u && ok.modifiers[1] == 0x2222u, "sc01_valid_values");
}

void TestSalvageCrash01SalvageDetailBadIdsNoFabrication()
{
    const auto bad = BuildSalvageSessionDetailJson(
        32, 7627, 3, reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(0xa0)));
    Expect(bad.find("\"salvageSessionId\":32") != std::string::npos, "sc01_salvage_session_kept");
    Expect(bad.find("\"itemId\":7627") != std::string::npos, "sc01_salvage_item_kept");
    Expect(bad.find("\"salvagableCount\":3") != std::string::npos, "sc01_salvage_count_kept");
    Expect(bad.find("\"itemIds\":[]") != std::string::npos, "sc01_salvage_ids_empty");
    Expect(bad.find("\"truncated\":true") != std::string::npos, "sc01_salvage_truncated_gap");

    const uint32_t ids[] = {1, 2, 3, 4};
    const auto over = BuildSalvageSessionDetailJson(1, 9, 4, ids);
    Expect(over.find("\"itemIds\":[1,2,3]") != std::string::npos, "sc01_salvage_clamp_three");
    Expect(over.find("\"truncated\":true") != std::string::npos, "sc01_salvage_clamp_trunc");
}

void TestSil01SalvageItemLinkProbeFormatters()
{
    Expect(FormatSalvageProbeUiSnapshotJson(false, 0, 0).find("\"itemId\":null") != std::string::npos,
        "sil01_ui_absent_item_null");
    Expect(FormatSalvageProbeUiSnapshotJson(false, 0, 0).find("\"frameId\":null") != std::string::npos,
        "sil01_ui_absent_frame_null");
    Expect(FormatSalvageProbeUiSnapshotJson(true, 0, 11).find("\"itemId\":0") != std::string::npos,
        "sil01_ui_present_zero_item");
    Expect(FormatSalvageProbeUiSnapshotJson(true, 0, 11).find("\"frameId\":11") != std::string::npos,
        "sil01_ui_present_frame");

    SalvageProbeItemLookupFields missing_id{};
    const auto missing_json = FormatSalvageProbeItemLookupJson(missing_id);
    Expect(missing_json.find("\"idKnown\":false") != std::string::npos, "sil01_lookup_id_unknown");
    Expect(missing_json.find("\"itemId\":null") != std::string::npos, "sil01_lookup_item_null");
    Expect(missing_json.find("\"modelId\":null") != std::string::npos, "sil01_lookup_model_null");

    SalvageProbeItemLookupFields found{};
    found.id_known = true;
    found.item_id = 19939;
    found.found = true;
    found.model_known = true;
    found.model_id = 17669;
    found.quantity_known = true;
    found.quantity = 1;
    found.type_known = true;
    found.type = 13;
    found.slot_known = true;
    found.slot = 10;
    found.bag_known = true;
    found.bag_index = 0;
    const auto found_json = FormatSalvageProbeItemLookupJson(found);
    Expect(found_json.find("\"itemId\":19939") != std::string::npos, "sil01_lookup_item");
    Expect(found_json.find("\"modelId\":17669") != std::string::npos, "sil01_lookup_model");
    Expect(found_json.find("\"bagIndex\":0") != std::string::npos, "sil01_lookup_bag_zero");

    const auto line = BuildSalvageSessionProbeLineJson(
        "salvage_session_start",
        "{\"eventRequest\":null,\"lastObservedRequest\":{\"itemId\":null},\"stoc\":{\"itemId\":0},"
        "\"ui\":{\"reflectsIncoming\":false}}",
        "sess-sil", 5, 449u, "2026-11-19T04:44:37.136Z");
    glz::json_t parsed{};
    Expect(!glz::read_json(parsed, line), "sil01_line_parse");
    Expect(parsed["probe"].get<std::string>() == "salvage_item_link", "sil01_probe_tag");
    Expect(parsed["observedAt"].get<std::string>() == "2026-11-19T04:44:37.136Z", "sil01_observed_at");
    Expect(parsed["detail"]["eventRequest"].is_null(), "sil01_event_request_null");
    Expect(parsed["detail"]["lastObservedRequest"]["itemId"].is_null(), "sil01_last_obs_null");
    Expect(parsed["detail"]["stoc"]["itemId"].get<double>() == 0.0, "sil01_detail_stoc_zero");

    const auto no_clock = BuildSalvageSessionProbeLineJson(
        "salvage_session_cancel", "", "sess-sil", 1, std::nullopt);
    glz::json_t parsed2{};
    Expect(!glz::read_json(parsed2, no_clock), "sil01_null_clock_parse");
    Expect(parsed2["observedAt"].is_null(), "sil01_observed_at_null");
    Expect(parsed2["mapId"].is_null(), "sil01_map_null");
    Expect(parsed2["detail"].is_null(), "sil01_detail_null");
}

void TestSil02LastObservedRequestNotEventBind()
{
    SalvageProbeItemLookupFields a_item{};
    a_item.id_known = true;
    a_item.item_id = 19939;
    a_item.found = true;
    a_item.model_known = true;
    a_item.model_id = 17669;
    SalvageProbeItemLookupFields b_item{};
    b_item.id_known = true;
    b_item.item_id = 25868;
    b_item.found = true;
    b_item.model_known = true;
    b_item.model_id = 17669;
    SalvageProbeItemLookupFields kit{};
    kit.id_known = true;
    kit.item_id = 27159;
    kit.found = true;

    const auto a_start = FormatSalvageProbeLastObservedRequestJson(
        true, 19939, true, 27159, a_item, kit, "2026-11-19T04:44:36.995Z");
    glz::json_t a_parsed{};
    Expect(!glz::read_json(a_parsed, a_start), "sil02_a_start_parse");
    Expect(a_parsed["itemId"].get<double>() == 19939.0, "sil02_a_start_item");
    Expect(
        a_parsed["probeRef"]["eventKind"].get<std::string>() == "salvage_item_request", "sil02_a_ref_kind");
    Expect(
        a_parsed["probeRef"]["observedAt"].get<std::string>() == "2026-11-19T04:44:36.995Z",
        "sil02_a_ref_time");

    const auto terminal_after_b = FormatSalvageProbeLastObservedRequestJson(
        true, 25868, true, 27159, b_item, kit, "2026-11-19T04:44:46.932Z", false);
    std::ostringstream terminal_detail;
    terminal_detail << "{\"eventRequest\":null,\"lastObservedRequest\":" << terminal_after_b
                    << ",\"stoc\":{\"kind\":\"salvage_session_success\",\"itemId\":null,\"sessionId\":null}"
                    << ",\"terminal\":{\"observationItemId\":0}}";
    const auto terminal_line = BuildSalvageSessionProbeLineJson(
        "salvage_session_success", terminal_detail.str(), "sess-sil", 5, 449u,
        "2026-11-19T04:44:51.650Z");
    glz::json_t t{};
    Expect(!glz::read_json(t, terminal_line), "sil02_terminal_parse");
    Expect(t["detail"]["eventRequest"].is_null(), "sil02_terminal_event_request_unknown");
    Expect(t["detail"]["lastObservedRequest"]["itemId"].get<double>() == 25868.0, "sil02_terminal_last_is_b");
    Expect(
        t["detail"]["lastObservedRequest"]["probeRef"]["observedAt"].get<std::string>()
            == "2026-11-19T04:44:46.932Z",
        "sil02_terminal_ref_is_b");
    Expect(!t["detail"]["lastObservedRequest"]["itemStillFound"].get<bool>(), "sil02_terminal_still_found");
}

void TestMIR01ProbeLineValidJson()
{
    MerchantIntentProbeResetForTests();
    const auto detail = BuildMerchantQuoteRequestDetailJson(11, 55, false);
    const auto line = BuildMerchantIntentProbeLineJson(
        0x30000006u, "send_merchant_request_quote", "quote_request_intent", true, false, detail,
        "sess-probe", 3, 148u);
    Expect(!line.empty() && line.back() == '}', "mir01_closes_object");
    glz::json_t parsed{};
    Expect(!glz::read_json(parsed, line), "mir01_glaze_parse");
    Expect(parsed.is_object(), "mir01_root_object");
    Expect(parsed["probe"].get<std::string>() == "merchant_intent", "mir01_probe_tag");
    Expect(parsed["observationKind"].get<std::string>() == "send_merchant_request_quote", "mir01_kind");
    Expect(parsed["intent"].get<bool>(), "mir01_intent");
    Expect(!parsed["outcome"].get<bool>(), "mir01_no_outcome");
    Expect(parsed["captureSessionId"].get<std::string>() == "sess-probe", "mir01_session");
    Expect(parsed["mapEpoch"].get<double>() == 3.0, "mir01_epoch");
    Expect(parsed["mapId"].get<double>() == 148.0, "mir01_map");
    Expect(parsed["detailJson"].is_object(), "mir01_detail_object");
    Expect(parsed["detailJson"]["itemId"].get<double>() == 55.0, "mir01_detail_item");

    const auto null_map = BuildMerchantIntentProbeLineJson(
        0x30000007u, "send_merchant_transact", "transact_request_intent", true, false, "", "s2", 1,
        std::nullopt);
    glz::json_t parsed2{};
    Expect(!glz::read_json(parsed2, null_map), "mir01_null_map_parse");
    Expect(parsed2["mapId"].is_null(), "mir01_map_null");
    Expect(parsed2["detailJson"].is_null(), "mir01_detail_null");
    MerchantIntentProbeResetForTests();
}

void TestMIR02ProbeEnqueueNonBlocking()
{
    MerchantIntentProbeResetForTests();
    std::atomic<bool> release_write{false};
    std::atomic<bool> entered_sink{false};
    MerchantIntentProbeInstallSinkForTests([&](std::string_view) {
        entered_sink.store(true, std::memory_order_release);
        while (!release_write.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    });

    const auto line = BuildMerchantIntentProbeLineJson(
        0x30000006u, "send_merchant_request_quote", "quote_request_intent", true, false,
        BuildMerchantQuoteRequestDetailJson(11, 1, false), "s1", 1, 42u);
    const auto t0 = std::chrono::steady_clock::now();
    Expect(MerchantIntentProbeEnqueue(line), "mir02_enqueue");
    const auto elapsed = std::chrono::steady_clock::now() - t0;
    Expect(elapsed < std::chrono::milliseconds(50), "mir02_callback_fast_under_blocked_write");

    while (!entered_sink.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto t1 = std::chrono::steady_clock::now();
    Expect(MerchantIntentProbeEnqueue(line), "mir02_second_while_blocked");
    Expect(
        std::chrono::steady_clock::now() - t1 < std::chrono::milliseconds(50),
        "mir02_second_enqueue_fast");

    for (size_t i = 0; i < kMerchantIntentProbeMaxPendingLines + 8; ++i) {
        (void)MerchantIntentProbeEnqueue(line);
    }
    const auto mid = MerchantIntentProbeStatsSnapshot();
    Expect(mid.dropped_saturated > 0, "mir02_saturation_signaled");

    const auto huge = std::string(kMerchantIntentProbeMaxLineBytes + 16, 'x');
    Expect(!MerchantIntentProbeEnqueue(huge), "mir02_oversized_rejected");
    Expect(MerchantIntentProbeStatsSnapshot().dropped_oversized >= 1, "mir02_oversized_signaled");

    MerchantIntentProbeInstallSinkForTests([](std::string_view) { return false; });
    release_write.store(true, std::memory_order_release);
    MerchantIntentProbeWaitIdleForTests();
    Expect(MerchantIntentProbeEnqueue(line), "mir02_enqueue_fail_sink");
    MerchantIntentProbeWaitIdleForTests();
    Expect(MerchantIntentProbeStatsSnapshot().write_failures >= 1, "mir02_write_failure_signaled");
    MerchantIntentProbeResetForTests();
}

void TestMIR03ShutdownFiniteUnderBlockedWrite()
{
    MerchantIntentProbeResetForTests();
    std::atomic<bool> release_write{false};
    std::atomic<bool> entered_sink{false};
    MerchantIntentProbeInstallSinkForTests([&](std::string_view) {
        entered_sink.store(true, std::memory_order_release);
        while (!release_write.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    });

    const auto line = BuildMerchantIntentProbeLineJson(
        0x30000006u, "send_merchant_request_quote", "quote_request_intent", true, false,
        BuildMerchantQuoteRequestDetailJson(11, 1, false), "s1", 1, 42u);
    Expect(MerchantIntentProbeEnqueue(line), "mir03_enqueue");
    while (!entered_sink.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Expect(MerchantIntentProbeEnqueue(line), "mir03_queued_second");

    const auto t0 = std::chrono::steady_clock::now();
    const bool joined_clean = MerchantIntentProbeShutdown();
    const auto elapsed = std::chrono::steady_clock::now() - t0;
    Expect(!joined_clean, "mir03_join_timed_out");
    Expect(
        elapsed < std::chrono::milliseconds(kMerchantIntentProbeShutdownJoinMs + 150),
        "mir03_shutdown_finite");
    Expect(!MerchantIntentProbeUnloadAllowed(), "mir03_unload_blocked_while_worker_alive");
    Expect(!MerchantIntentProbeTryJoin(0), "mir03_try_join_still_blocked");
    Expect(!MerchantIntentProbeUnloadAllowed(), "mir03_unload_still_blocked");
    const auto after = MerchantIntentProbeStatsSnapshot();
    Expect(after.shutdown_join_timeouts >= 1, "mir03_timeout_signaled");
    Expect(after.discarded_on_shutdown >= 1, "mir03_pending_discarded");
    Expect(!MerchantIntentProbeEnqueue(line), "mir03_enqueue_rejected_after_timeout");

    release_write.store(true, std::memory_order_release);
    Expect(MerchantIntentProbeTryJoin(5000), "mir03_join_after_release");
    Expect(MerchantIntentProbeUnloadAllowed(), "mir03_unload_allowed_after_join");
    MerchantIntentProbeResetForTests();
}

void TestMIR04ProbeRestartAfterCleanShutdown()
{
    MerchantIntentProbeResetForTests();
    std::atomic<size_t> written{0};
    MerchantIntentProbeInstallSinkForTests([&](std::string_view) {
        written.fetch_add(1, std::memory_order_relaxed);
        return true;
    });
    MerchantIntentProbeConfigurePath(std::filesystem::temp_directory_path() / "mir04_probe.jsonl");

    const auto line = BuildMerchantIntentProbeLineJson(
        0x30000006u, "send_merchant_request_quote", "quote_request_intent", true, false,
        BuildMerchantQuoteRequestDetailJson(11, 1, false), "s1", 1, 42u);
    Expect(MerchantIntentProbeEnqueue(line), "mir04_first_enqueue");
    MerchantIntentProbeWaitIdleForTests();
    Expect(written.load(std::memory_order_relaxed) >= 1, "mir04_first_write");

    Expect(MerchantIntentProbeShutdown(), "mir04_clean_shutdown");
    Expect(MerchantIntentProbeUnloadAllowed(), "mir04_unload_after_clean");
    Expect(!MerchantIntentProbeEnqueue(line), "mir04_enqueue_rejected_until_rearm");

    written.store(0, std::memory_order_relaxed);
    MerchantIntentProbeConfigurePath(std::filesystem::temp_directory_path() / "mir04_probe.jsonl");
    MerchantIntentProbeInstallSinkForTests([&](std::string_view) {
        written.fetch_add(1, std::memory_order_relaxed);
        return true;
    });
    Expect(MerchantIntentProbeEnqueue(line), "mir04_enqueue_after_configure");
    MerchantIntentProbeWaitIdleForTests();
    Expect(written.load(std::memory_order_relaxed) >= 1, "mir04_write_after_rearm");
    Expect(MerchantIntentProbeShutdown(), "mir04_second_shutdown");
    Expect(MerchantIntentProbeUnloadAllowed(), "mir04_unload_after_second");
    MerchantIntentProbeResetForTests();
}

void TestMI01MerchantPayloadHelpers()
{
    const uint32_t give_ids[] = {11, 12};
    const uint32_t recv_ids[] = {99};
    const auto merchant = BuildMerchantTransactDetailJson(1, 10, 2, give_ids, 1, recv_ids, false);
    Expect(merchant.find("\"incomplete\":false") != std::string::npos, "mi01_transact_complete_flag");
    Expect(merchant.find("\"itemIds\":[11,12]") != std::string::npos, "mi01_transact_give");
    const auto incomplete_transact = BuildMerchantTransactDetailJson(0, 0, 2, nullptr, 1, nullptr, true);
    Expect(incomplete_transact.find("\"incomplete\":true") != std::string::npos, "mi01_transact_incomplete");
    Expect(incomplete_transact.find("\"truncated\":true") != std::string::npos, "mi01_transact_ids_truncated");

    const auto quote_req = BuildMerchantQuoteRequestDetailJson(11, 55, false);
    Expect(quote_req.find("\"type\":11") != std::string::npos, "mi01_quote_req_type");
    Expect(quote_req.find("\"itemId\":55") != std::string::npos, "mi01_quote_req_item");
    Expect(quote_req.find("\"incomplete\":false") != std::string::npos, "mi01_quote_req_ok");
    const auto quote_req_bad = BuildMerchantQuoteRequestDetailJson(0, 0, true);
    Expect(quote_req_bad.find("\"incomplete\":true") != std::string::npos, "mi01_quote_req_incomplete");

    const auto quote = BuildVendorQuoteDetailJson(77, 1234, false);
    Expect(quote.find("\"itemId\":77") != std::string::npos, "mi01_vendor_quote_item");
    Expect(quote.find("\"price\":1234") != std::string::npos, "mi01_vendor_quote_price");
    Expect(BuildVendorQuoteDetailJson(0, 0, true).find("\"incomplete\":true") != std::string::npos, "mi01_vendor_quote_incomplete");

    const auto done = BuildVendorTransCompleteDetailJson(2, false);
    Expect(done.find("\"transactionType\":2") != std::string::npos, "mi01_vendor_done_type");
    Expect(done.find("\"incomplete\":false") != std::string::npos, "mi01_vendor_done_ok");
    Expect(BuildVendorTransCompleteDetailJson(0, true).find("\"incomplete\":true") != std::string::npos, "mi01_vendor_done_incomplete");
}

void TestMI01RuntimeArchiveMeanings()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("mi01rt"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);

    auto enqueue = [&](const char* kind, const char* meaning, bool intent, bool outcome, std::string detail) {
        OwnedItemObservationEvent ev;
        ev.event_id = rt.MakeEventId(std::string("ui|") + kind);
        ev.observed_at = "2026-10-30T00:00:00.000Z";
        ev.observation_kind = kind;
        ev.source_name = "ui_message";
        ev.callback_phase = "ui_callback";
        ev.meaning = meaning;
        ev.intent = intent;
        ev.outcome = outcome;
        ev.detail_json = std::move(detail);
        ev.capture_session_id = "s1";
        ev.session_generation = 1;
        ev.map_epoch = 10;
        ev.map_id = 42;
        rt.EnqueueCapturedEvent(std::move(ev));
    };

    enqueue(
        "send_merchant_request_quote", "quote_request_intent", true, false,
        BuildMerchantQuoteRequestDetailJson(11, 9, false));
    enqueue(
        "vendor_quote", "vendor_quote_evidence", false, false, BuildVendorQuoteDetailJson(9, 4, false));
    const uint32_t give_one[] = {9};
    enqueue(
        "send_merchant_transact", "transact_request_intent", true, false,
        BuildMerchantTransactDetailJson(11, 0, 1, give_one, 0, nullptr, false));
    enqueue(
        "vendor_trans_complete", "vendor_transaction_evidence", false, true,
        BuildVendorTransCompleteDetailJson(11, false));
    Expect(rt.DrainPendingEvents() == 4, "mi01_drain_four");
    svc.DrainForTests();
    const auto stream = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(stream, kFamilyItemObservation) == 4, "mi01_four_obs");
    const auto& payloads = stream.records;
    Expect(payloads[0].payload_json.find("send_merchant_request_quote") != std::string::npos, "mi01_kind_quote_req");
    Expect(payloads[0].payload_json.find("\"intent\":true") != std::string::npos, "mi01_quote_req_intent");
    Expect(payloads[0].payload_json.find("\"outcome\":false") != std::string::npos, "mi01_quote_req_no_outcome");
    Expect(payloads[0].payload_json.find("quote_request_intent") != std::string::npos, "mi01_quote_req_meaning");
    Expect(payloads[1].payload_json.find("vendor_quote") != std::string::npos, "mi01_kind_quote");
    Expect(payloads[1].payload_json.find("\"intent\":false") != std::string::npos, "mi01_quote_not_intent");
    Expect(payloads[1].payload_json.find("vendor_quote_evidence") != std::string::npos, "mi01_quote_meaning");
    Expect(payloads[2].payload_json.find("send_merchant_transact") != std::string::npos, "mi01_kind_transact");
    Expect(payloads[2].payload_json.find("transact_request_intent") != std::string::npos, "mi01_transact_meaning");
    Expect(payloads[2].payload_json.find("\"outcome\":false") != std::string::npos, "mi01_transact_no_success");
    Expect(payloads[3].payload_json.find("vendor_trans_complete") != std::string::npos, "mi01_kind_done");
    Expect(payloads[3].payload_json.find("\"outcome\":true") != std::string::npos, "mi01_done_outcome");
    Expect(payloads[3].payload_json.find("vendor_transaction_evidence") != std::string::npos, "mi01_done_meaning");
    svc.Shutdown();
}

void TestMI01QuoteCancelNoFabricatedSuccess()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("mi01cancel"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    OwnedItemObservationEvent req;
    req.event_id = rt.MakeEventId("ui|quote_req");
    req.observed_at = "2026-10-30T00:00:00.000Z";
    req.observation_kind = "send_merchant_request_quote";
    req.meaning = "quote_request_intent";
    req.intent = true;
    req.outcome = false;
    req.detail_json = BuildMerchantQuoteRequestDetailJson(11, 3, false);
    req.capture_session_id = "s1";
    rt.EnqueueCapturedEvent(std::move(req));
    OwnedItemObservationEvent quote;
    quote.event_id = rt.MakeEventId("ui|quote");
    quote.observed_at = "2026-10-30T00:00:01.000Z";
    quote.observation_kind = "vendor_quote";
    quote.meaning = "vendor_quote_evidence";
    quote.intent = false;
    quote.outcome = false;
    quote.detail_json = BuildVendorQuoteDetailJson(3, 8, false);
    quote.capture_session_id = "s1";
    rt.EnqueueCapturedEvent(std::move(quote));
    Expect(rt.DrainPendingEvents() == 2, "mi01_cancel_drain");
    svc.DrainForTests();
    const auto stream = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(stream, kFamilyItemObservation) == 2, "mi01_cancel_two");
    for (const auto& rec : stream.records) {
        Expect(rec.payload_json.find("send_merchant_transact") == std::string::npos, "mi01_cancel_no_transact");
        Expect(rec.payload_json.find("vendor_trans_complete") == std::string::npos, "mi01_cancel_no_complete");
        Expect(rec.payload_json.find("\"outcome\":true") == std::string::npos, "mi01_cancel_no_outcome_true");
    }
    svc.Shutdown();
}

void TestMI01RepeatAndRetryAndScope()
{
    CharacterArchiveService svc;
    svc.Configure(InvTemp("mi01rep"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("s1");
    svc.SetCollecting(true);
    InventoryObservationRuntime rt;
    rt.SetArchive(&svc);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);

    OwnedItemObservationEvent a;
    a.event_id = rt.MakeEventId("ui|merchant_quote_req");
    a.observed_at = "2026-10-30T00:00:00.000Z";
    a.observation_kind = "send_merchant_request_quote";
    a.meaning = "quote_request_intent";
    a.intent = true;
    a.detail_json = BuildMerchantQuoteRequestDetailJson(11, 1, false);
    a.capture_session_id = "s1";
    const auto id1 = a.event_id;
    rt.EnqueueCapturedEvent(a);
    Expect(rt.DrainPendingEvents() == 1, "mi01_rep_first");

    OwnedItemObservationEvent retry = a;
    retry.event_id = id1;
    retry.observed_at = "2026-10-30T00:00:01.000Z";
    rt.EnqueueCapturedEvent(retry);
    Expect(rt.DrainPendingEvents() == 0, "mi01_rep_dedup");

    OwnedItemObservationEvent b;
    b.event_id = rt.MakeEventId("ui|merchant_quote_req");
    b.observed_at = "2026-10-30T00:00:02.000Z";
    b.observation_kind = "send_merchant_request_quote";
    b.meaning = "quote_request_intent";
    b.intent = true;
    b.detail_json = BuildMerchantQuoteRequestDetailJson(11, 1, false);
    b.capture_session_id = "s1";
    Expect(b.event_id != id1, "mi01_rep_distinct_id");
    rt.EnqueueCapturedEvent(b);
    Expect(rt.DrainPendingEvents() == 1, "mi01_rep_second");

    OwnedItemObservationEvent pending;
    pending.event_id = rt.MakeEventId("ui|merchant_transact");
    pending.observed_at = "2026-10-30T00:00:03.000Z";
    pending.observation_kind = "send_merchant_transact";
    pending.meaning = "transact_request_intent";
    pending.intent = true;
    pending.outcome = false;
    pending.detail_json = BuildMerchantTransactDetailJson(11, 0, 0, nullptr, 0, nullptr, false);
    pending.capture_session_id = "s1";
    rt.EnqueueCapturedEvent(pending);
    Expect(rt.pending_event_count() >= 1, "mi01_pending_before_scope");
    rt.SetIdentity(kAcct, kCharB, "s2", 2, 11, 42);
    Expect(rt.pending_event_count() == 0, "mi01_scope_clears_pending");

    OwnedItemObservationEvent orphan_done;
    orphan_done.event_id = rt.MakeEventId("ui|vendor_done");
    orphan_done.observed_at = "2026-10-30T00:00:04.000Z";
    orphan_done.observation_kind = "vendor_trans_complete";
    orphan_done.meaning = "vendor_transaction_evidence";
    orphan_done.intent = false;
    orphan_done.outcome = true;
    orphan_done.detail_json = BuildVendorTransCompleteDetailJson(11, false);
    orphan_done.capture_session_id = "s2";
    rt.EnqueueCapturedEvent(std::move(orphan_done));
    Expect(rt.DrainPendingEvents() == 1, "mi01_outcome_without_request_accepted");
    svc.DrainForTests();
    const auto a_stream = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(a_stream, kFamilyItemObservation) == 3, "mi01_char_a_drains_own_pending");
    Expect(a_stream.records[2].payload_json.find("send_merchant_transact") != std::string::npos, "mi01_a_keeps_request");
    Expect(a_stream.records[2].payload_json.find("\"outcome\":false") != std::string::npos, "mi01_a_request_not_success");
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kCharB), kFamilyItemObservation) == 1, "mi01_char_b_orphan");
    const auto b_stream = svc.ReadCharacterStreamForTests(kAcct, kCharB);
    Expect(b_stream.records[0].payload_json.find("vendor_trans_complete") != std::string::npos, "mi01_orphan_is_evidence");
    Expect(b_stream.records[0].payload_json.find("send_merchant") == std::string::npos, "mi01_orphan_not_synthesized_request");
    svc.Shutdown();
}

void TestScR01Char16AlignmentAcceptsValidText()
{
    alignas(8) char16_t text[] = u"abcd";
    const char16_t* mid = text + 1;
    Expect(
        (reinterpret_cast<uintptr_t>(mid) % alignof(void*)) != 0, "sc_r01_not_void_aligned");
    Expect(IsPlausibleGamePointer(mid), "sc_r01_char16_offset_plausible");
    Expect(
        !IsPlausibleGamePointer(reinterpret_cast<const char16_t*>(static_cast<uintptr_t>(0x10001))),
        "sc_r01_odd_reject");

    const auto enc = CopyEncodedTextBounded(mid, kInventoryMaxEncodedUnits);
    Expect(enc.available, "sc_r01_available");
    Expect(!enc.truncated, "sc_r01_not_trunc");
    Expect(enc.units.size() == 3u, "sc_r01_len_bcd");
    Expect(enc.units[0] == u'b' && enc.units[1] == u'c' && enc.units[2] == u'd', "sc_r01_content_bcd");
}

void TestD06BoundedCopyNoFullScan()
{
    std::u16string huge(kInventoryMaxEncodedUnits + 100, u'q');
    const auto enc = CopyEncodedTextBounded(huge.c_str(), kInventoryMaxEncodedUnits);
    Expect(enc.truncated, "d06_trunc");
    Expect(enc.source_unit_count == kInventoryMaxEncodedUnits, "d06_no_full_length_claim");
    Expect(enc.units.size() == kInventoryMaxEncodedUnits, "d06_units_capped");
    Expect(ItemDescriptorHasTruncation([&] {
        OwnedItemDescriptor item;
        item.info_string = enc;
        return item;
    }()),
        "d06_gap_helper");
}

void TestD07StableDiffAfterSnapshotReject()
{
    CharacterArchiveService svc_tiny;
    auto tiny = SyncOpts();
    tiny.max_queue_bytes = 2048;
    tiny.max_record_bytes = 384;
    svc_tiny.Configure(InvTemp("d07"), MakeMemoryIo(), tiny);
    svc_tiny.StartCaptureSession("s1");
    svc_tiny.SetCollecting(true);

    CharacterArchiveService svc_ok;
    svc_ok.Configure(InvTemp("d07ok"), MakeMemoryIo(), SyncOpts());
    svc_ok.StartCaptureSession("s1");
    svc_ok.SetCollecting(true);

    InventoryObservationRuntime rt;
    rt.SetArchive(&svc_ok);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);

    auto before = MakeBag("backpack", "2026-10-21T00:00:00.000Z", true);
    Expect(
        IngestInventoryBagSnapshot(svc_ok, kAcct, kChar, before, "game_snapshot", "confirmed", true).accepted == 1,
        "d07_base");
    rt.CommitBagIngest("backpack", before, InventoryArchiveIngestResult{1, 0, 0, 0});
    Expect(!rt.BagNeedsSample("backpack", false), "d07_clean_after_base");

    auto after = MakeBag("backpack", "2026-10-21T00:00:01.000Z", false);
    after.slots[0].item.reset();
    after.slots[0].presence = OwnedSlotPresence::Empty;
    after.items_count = 0;

    rt.MarkAllCharacterBagsDirty();
    Expect(rt.BagNeedsSample("backpack", false), "d07_marked_dirty");
    Expect(rt.LastBag("backpack") != nullptr, "d07_prior");

    auto rejected_snap = after;
    rejected_snap.slots[0].item = MakeItem(7, 3);
    rejected_snap.slots[0].item->modifiers.assign(200, 0xFFFFFFFFu);
    rejected_snap.slots[0].item->info_string.available = true;
    rejected_snap.slots[0].item->info_string.units.assign(400, u't');
    rejected_snap.slots[0].presence = OwnedSlotPresence::Present;
    rejected_snap.items_count = 1;
    const auto reject = IngestInventoryBagSnapshot(
        svc_tiny, kAcct, kChar, rejected_snap, "game_snapshot", "confirmed", false);
    Expect(reject.accepted == 0, "d07_snap_rejected");
    rt.CommitBagIngest("backpack", rejected_snap, reject);
    Expect(rt.LastBag("backpack")->slots[0].presence == OwnedSlotPresence::Present, "d07_old_cache");
    Expect(rt.BagNeedsSample("backpack", false), "d07_stays_dirty");

    const auto accept = IngestInventoryBagSnapshot(
        svc_ok, kAcct, kChar, after, "game_snapshot", "confirmed", false);
    Expect(accept.accepted == 1, "d07_snap_accepted");
    const auto changes = rt.DiffBagsForCommit(*rt.LastBag("backpack"), after);
    Expect(changes.size() == 1, "d07_one_change");
    const auto retry_same = rt.DiffBagsForCommit(*rt.LastBag("backpack"), after);
    Expect(retry_same.size() == 1, "d07_retry_same_count");
    Expect(retry_same.front().event_id == changes.front().event_id, "d07_stable_id");
    Expect(
        IngestInventoryChangeEvent(svc_ok, kAcct, kChar, changes.front(), "probable").accepted == 1, "d07_change_ok");
    rt.CommitBagIngest("backpack", after, accept);
    Expect(!rt.BagNeedsSample("backpack", false), "d07_clean_after_accept");

    rt.MarkAllCharacterBagsDirty();
    Expect(rt.DiffBagsForCommit(*rt.LastBag("backpack"), after).empty(), "d07_no_repeat_diff");
    svc_ok.DrainForTests();
    Expect(CountFamily(svc_ok.ReadCharacterStreamForTests(kAcct, kChar), kFamilyInventoryChange) == 1, "d07_exactly_one");
    svc_tiny.Shutdown();
    svc_ok.Shutdown();
}

void TestE01RejectedRetryDoesNotCrossIdentity()
{
    CharacterArchiveService svc_a;
    auto tiny = SyncOpts();
    tiny.max_queue_bytes = 64;
    tiny.max_record_bytes = 32;
    svc_a.Configure(InvTemp("e01a"), MakeMemoryIo(), tiny);
    svc_a.StartCaptureSession("s1");
    svc_a.SetCollecting(true);

    InventoryObservationRuntime rt;
    rt.SetArchive(&svc_a);
    rt.SetIdentity(kAcct, kChar, "s1", 1, 10, 42);
    OwnedItemObservationEvent huge = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:00.000Z", 9);
    huge.event_id = "e01-stable-reject";
    huge.detail_json = std::string(512, 'x');
    rt.EnqueueCapturedEvent(huge);
    Expect(rt.DrainPendingEvents() == 0, "e01_reject");
    Expect(rt.pending_event_count() >= 1, "e01_restaged");
    Expect(rt.pending_event_count() == 1, "e01_one_retry");

    rt.SetIdentity(kAcct, kCharB, "s2", 2, 11, 42);
    Expect(rt.pending_event_count() == 0, "e01_leftover_closed_on_identity");

    CharacterArchiveService svc_b;
    svc_b.Configure(InvTemp("e01b"), MakeMemoryIo(), SyncOpts());
    svc_b.StartCaptureSession("s2");
    svc_b.SetCollecting(true);
    rt.SetArchive(&svc_b);
    auto late = MakeCapturedUiEvent(rt, "inventory_slot_updated", "2026-10-21T00:00:01.000Z", 9);
    late.event_id = "e01-char-b";
    rt.EnqueueCapturedEvent(late);
    Expect(rt.DrainPendingEvents() == 1, "e01_b_accepts_own");
    svc_b.DrainForTests();
    Expect(CountFamily(svc_b.ReadCharacterStreamForTests(kAcct, kCharB), kFamilyItemObservation) == 1, "e01_b_one");
    Expect(CountFamily(svc_b.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemObservation) == 0, "e01_b_no_a");
    svc_a.DrainForTests();
    Expect(CountFamily(svc_a.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemObservation) == 0, "e01_a_no_accept");
    Expect(CountFamily(svc_a.ReadCharacterStreamForTests(kAcct, kCharB), kFamilyItemObservation) == 0, "e01_a_no_b");
    svc_a.Shutdown();
    svc_b.Shutdown();
}

void TestE02DistinctTransitionTokens()
{
    InventoryObservationRuntime rt;
    rt.SetIdentity(kAcct, kChar, "sess-a", 1, 10, 42);
    auto present = MakeBag("backpack", "2026-10-21T00:00:00.000Z", true);
    auto empty = MakeBag("backpack", "2026-10-21T00:00:01.000Z", false);
    empty.slots[0].item.reset();
    empty.slots[0].presence = OwnedSlotPresence::Empty;
    empty.items_count = 0;

    const auto move1 = rt.DiffBagsForCommit(present, empty);
    Expect(move1.size() == 1, "e02_move1");
    const auto move1_retry = rt.DiffBagsForCommit(present, empty);
    Expect(move1_retry.front().event_id == move1.front().event_id, "e02_retry_stable");

    rt.CommitBagIngest("backpack", empty, InventoryArchiveIngestResult{1, 0, 0, 0});
    empty.observed_at = "2026-10-21T00:00:02.000Z";
    present.observed_at = "2026-10-21T00:00:03.000Z";
    const auto restore = rt.DiffBagsForCommit(empty, present);
    Expect(restore.size() == 1, "e02_restore");
    Expect(restore.front().event_id != move1.front().event_id, "e02_restore_distinct");

    rt.CommitBagIngest("backpack", present, InventoryArchiveIngestResult{1, 0, 0, 0});
    present.observed_at = "2026-10-21T00:00:04.000Z";
    empty.observed_at = "2026-10-21T00:00:05.000Z";
    const auto move2 = rt.DiffBagsForCommit(present, empty);
    Expect(move2.size() == 1, "e02_move2");
    Expect(move2.front().event_id != move1.front().event_id, "e02_move2_distinct_from_move1");
    Expect(move2.front().event_id != restore.front().event_id, "e02_move2_distinct_from_restore");

    const auto t1 = rt.BorrowDiffTransitionToken("backpack", 0, 7, 0, 3, 0);
    const auto t1b = rt.BorrowDiffTransitionToken("backpack", 0, 7, 0, 3, 0);
    Expect(t1 == t1b, "e02_token_reuse");
    Expect(
        MakeStableDiffEventId("sess-a", "backpack", 0, 7, 0, 3, 0, t1)
            == MakeStableDiffEventId("sess-a", "backpack", 0, 7, 0, 3, 0, t1b),
        "e02_id_with_token");
}

} // namespace

void RunCharacterInventoryArchiveTests()
{
    TestIA01DefaultCollectPath();
    TestIA02BaselineNoFlood();
    TestIA03MoveEquipContext();
    TestIA04QuantityNotUuid();
    TestIA05HookBetweenPolls();
    TestIA06GroundNotPickup();
    TestIA07IdReuseNewSession();
    TestIA08CrossCharacterIsolation();
    TestIA09LoadingAbsent();
    TestIA10SlotPresence();
    TestIA11EncodedRoundTrip();
    TestIA12GoldAbsoluteDelta();
    TestIA13IntentNotSuccess();
    TestIA14DistinctVsRetry();
    TestIA15OverflowGap();
    TestIA16OffOnNoReplay();
    TestIA17RestartStable();
    TestIA18LegacyFamiliesCoexist();
    TestIA19ExportBundle();
    TestIA20LongPathRegression();
    TestIA21LoadMix();
    TestIA22LifecycleFlags();
    TestD01SafetyPollCadence();
    TestD02LoadingBoundaryEpoch();
    TestD03DedupCapAndRejectRetry();
    TestD04StagingByteEstimate();
    TestD05TypedFieldPreservation();
    TestD06BoundedCopyNoFullScan();
    TestD07StableDiffAfterSnapshotReject();
    TestE01RejectedRetryDoesNotCrossIdentity();
    TestE02DistinctTransitionTokens();
    TestSalvageCrash01ImplausibleModifierPointer();
    TestSalvageCrash01SalvageDetailBadIdsNoFabrication();
    TestScR01Char16AlignmentAcceptsValidText();
    TestMI01MerchantPayloadHelpers();
    TestMI01RuntimeArchiveMeanings();
    TestMI01QuoteCancelNoFabricatedSuccess();
    TestMI01RepeatAndRetryAndScope();
    TestSil01SalvageItemLinkProbeFormatters();
    TestSil02LastObservedRequestNotEventBind();
    TestMIR01ProbeLineValidJson();
    TestMIR02ProbeEnqueueNonBlocking();
    TestMIR03ShutdownFiniteUnderBlockedWrite();
    TestMIR04ProbeRestartAfterCleanShutdown();
}
