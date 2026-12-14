#include "stdafx.h"

#include <Modules/CharacterAccountStorageObservation.h>
#include <Modules/CharacterInventoryArchive.h>
#include <Modules/QuestProgressService.h>

#include <GWCA/Constants/Constants.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include <array>
#include <chrono>

namespace QuestProgress::Archive {
namespace {

struct StoragePaneDef {
    const char* key;
    GW::Constants::Bag bag_id;
    uint32_t bit;
};

constexpr std::array<StoragePaneDef, 14> kStoragePanes{{
    {"storage1", GW::Constants::Bag::Storage_1, 0},
    {"storage2", GW::Constants::Bag::Storage_2, 1},
    {"storage3", GW::Constants::Bag::Storage_3, 2},
    {"storage4", GW::Constants::Bag::Storage_4, 3},
    {"storage5", GW::Constants::Bag::Storage_5, 4},
    {"storage6", GW::Constants::Bag::Storage_6, 5},
    {"storage7", GW::Constants::Bag::Storage_7, 6},
    {"storage8", GW::Constants::Bag::Storage_8, 7},
    {"storage9", GW::Constants::Bag::Storage_9, 8},
    {"storage10", GW::Constants::Bag::Storage_10, 9},
    {"storage11", GW::Constants::Bag::Storage_11, 10},
    {"storage12", GW::Constants::Bag::Storage_12, 11},
    {"storage13", GW::Constants::Bag::Storage_13, 12},
    {"storage14", GW::Constants::Bag::Storage_14, 13},
}};

void RecordTruncationGap(
    CharacterArchiveService* archive,
    std::string_view account,
    std::string_view observed_at,
    const OwnedItemDescriptor& item)
{
    if (!archive || !ItemDescriptorHasTruncation(item)) {
        return;
    }
    (void)archive->RecordGap(
        "account_storage_copy_truncated", "encoded text or modifiers exceeded owned copy limit", account, "",
        observed_at);
}

AccountStorageLoadState ResolveObservedOrMaskState(
    const AccountStorageObservationRuntime& runtime,
    std::string_view bag_key,
    uint32_t pane_bit,
    bool inventory_present,
    uint32_t unlocked_mask)
{
    if (const auto* observed = runtime.ObservedPane(bag_key)) {
        return observed->load_state;
    }
    if (!inventory_present) {
        return AccountStorageLoadState::NotLoaded;
    }
    if ((unlocked_mask & (1u << pane_bit)) == 0) {
        return AccountStorageLoadState::Locked;
    }
    return AccountStorageLoadState::NotLoaded;
}

} // namespace

void CharacterAccountStorageObservation::SetArchive(CharacterArchiveService* archive)
{
    runtime_.SetArchive(archive);
}

void CharacterAccountStorageObservation::SetAccountIdentity(
    std::string_view account_uuid,
    std::string_view capture_session_id,
    uint64_t session_generation,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id)
{
    runtime_.SetAccountIdentity(
        account_uuid, capture_session_id, session_generation, map_epoch, map_id);
}

void CharacterAccountStorageObservation::NoteCharacterContext(std::string_view character_uuid)
{
    runtime_.NoteCharacterContext(character_uuid);
}

void CharacterAccountStorageObservation::Enable()
{
    RegisterHooks();
    runtime_.Enable();
}

void CharacterAccountStorageObservation::Disable()
{
    UnregisterHooks();
    runtime_.Disable();
}

void CharacterAccountStorageObservation::ClearBoundIdentity()
{
    runtime_.ClearBoundIdentity();
}

void CharacterAccountStorageObservation::OnLoadingBoundary(uint64_t new_map_epoch)
{
    runtime_.SetAccountIdentity(
        runtime_.account_uuid(), runtime_.capture_session_id(), runtime_.session_generation(), new_map_epoch,
        runtime_.map_id());
    runtime_.MarkSafetyResampleDue();
}

std::string CharacterAccountStorageObservation::CaptureNowUtc() const
{
    return ::QuestProgress::FormatCanonicalUtc(std::chrono::system_clock::now());
}

void CharacterAccountStorageObservation::RegisterHooks()
{
    if (hooks_registered_) {
        return;
    }
    const GW::UI::UIMessage ui_messages[] = {
        GW::UI::UIMessage::kItemUpdated,
        GW::UI::UIMessage::kInventorySlotUpdated,
        GW::UI::UIMessage::kInventorySlotCleared,
        GW::UI::UIMessage::kUpdateGoldStorage,
        GW::UI::UIMessage::kSendMoveItem,
    };
    for (const auto message_id : ui_messages) {
        GW::UI::RegisterUIMessageCallback(
            &ui_hook_entry_, message_id,
            [this](GW::HookStatus*, GW::UI::UIMessage message_id, void*, void*) {
                if (!runtime_.enabled() || runtime_.account_uuid().empty()) {
                    return;
                }
                switch (message_id) {
                case GW::UI::UIMessage::kUpdateGoldStorage:
                    runtime_.NoteStorageGoldEvidence();
                    break;
                case GW::UI::UIMessage::kItemUpdated:
                case GW::UI::UIMessage::kInventorySlotUpdated:
                case GW::UI::UIMessage::kInventorySlotCleared:
                case GW::UI::UIMessage::kSendMoveItem:
                    runtime_.MarkAllPanesDirty();
                    runtime_.MarkGoldDirty();
                    break;
                default:
                    break;
                }
            });
    }
    hooks_registered_ = true;
}

void CharacterAccountStorageObservation::UnregisterHooks()
{
    if (!hooks_registered_) {
        return;
    }
    GW::UI::RemoveUIMessageCallback(&ui_hook_entry_);
    hooks_registered_ = false;
}

OwnedItemDescriptor CharacterAccountStorageObservation::CopyItemOwned(const GW::Item* item) const
{
    OwnedItemDescriptor out;
    if (!item || !IsPlausibleGamePointer(item)) {
        return out;
    }
    out.item_id = item->item_id;
    out.agent_id = item->agent_id;
    out.model_id = item->model_id;
    out.model_file_id = item->model_file_id;
    out.quantity = item->quantity;
    out.quantity_extension_raw = item->h004B;
    out.quantity_extension_resolved = false;
    out.type = static_cast<uint32_t>(item->type);
    out.interaction = item->interaction;
    out.value = item->value;
    out.dye_tint = item->dye.dye_tint;
    out.dye1 = static_cast<uint8_t>(item->dye.dye1);
    out.dye2 = static_cast<uint8_t>(item->dye.dye2);
    out.dye3 = static_cast<uint8_t>(item->dye.dye3);
    out.dye4 = static_cast<uint8_t>(item->dye.dye4);
    out.equipped = item->equipped;
    out.profession = item->profession;
    out.slot = item->slot;
    out.item_incarnation = runtime_.capture_session_id() + "|acct_storage|item=" + std::to_string(item->item_id);
    AppendModifiersBounded(
        out,
        item->mod_struct ? reinterpret_cast<const uint32_t*>(item->mod_struct) : nullptr,
        item->mod_struct_size,
        kInventoryMaxModifiers);
    out.name_enc = CopyEncodedTextBounded(item->name_enc, kInventoryMaxEncodedUnits);
    out.complete_name_enc = CopyEncodedTextBounded(item->complete_name_enc, kInventoryMaxEncodedUnits);
    out.single_item_name = CopyEncodedTextBounded(item->single_item_name, kInventoryMaxEncodedUnits);
    out.info_string = CopyEncodedTextBounded(item->info_string, kInventoryMaxEncodedUnits);
    out.customized = CopyEncodedTextBounded(item->customized, kInventoryMaxEncodedUnits);
    return out;
}

OwnedAccountStorageBagSnapshot CharacterAccountStorageObservation::SamplePane(
    std::string_view bag_key,
    GW::Constants::Bag bag_id,
    uint32_t pane_bit,
    uint32_t unlocked_mask,
    bool inventory_present,
    std::string_view observed_at) const
{
    OwnedAccountStorageBagSnapshot out;
    out.bag.bag_key.assign(bag_key);
    out.bag.observed_at.assign(observed_at);
    out.bag.capture_session_id = runtime_.capture_session_id();
    out.bag.session_generation = runtime_.session_generation();
    out.bag.map_epoch = runtime_.map_epoch();
    out.bag.map_id = runtime_.map_id();

    const bool is_material = bag_id == GW::Constants::Bag::Material_Storage;
    const bool unlocked = is_material || ((unlocked_mask & (1u << pane_bit)) != 0);

    AccountStorageBagSampleFacts facts;
    facts.inventory_present = inventory_present;
    facts.pane_unlocked = unlocked;

    if (!inventory_present || !unlocked) {
        out.load_state = ClassifyAccountStorageBagSample(facts);
        out.bag.availability = out.load_state == AccountStorageLoadState::Locked
            ? OwnedBagAvailability::Unavailable
            : OwnedBagAvailability::NotLoaded;
        out.bag.complete = out.load_state == AccountStorageLoadState::Locked;
        return out;
    }

    auto* bag = GW::Items::GetBag(bag_id);
    facts.bag_pointer_present = bag != nullptr;
    if (!bag) {
        out.load_state = ClassifyAccountStorageBagSample(facts);
        out.bag.availability = OwnedBagAvailability::NotLoaded;
        out.bag.complete = false;
        return out;
    }

    out.bag.bag_index = bag->index;
    out.bag.bag_type = static_cast<uint32_t>(bag->bag_type);
    out.bag.container_item_id = bag->container_item;
    out.bag.items_count = bag->items_count;
    const auto raw_capacity = static_cast<uint32_t>(bag->items.size());
    facts.capacity_truncated = raw_capacity > kAccountStorageMaxSlotsPerBag;
    facts.capacity = facts.capacity_truncated ? static_cast<uint32_t>(kAccountStorageMaxSlotsPerBag) : raw_capacity;
    facts.items_count = bag->items_count;
    out.bag.capacity = facts.capacity;

    out.bag.slots.reserve(out.bag.capacity);
    for (uint32_t i = 0; i < out.bag.capacity; ++i) {
        OwnedBagSlot slot;
        slot.slot_index = i;
        auto* slot_ptr = bag->items.get(i);
        if (!slot_ptr) {
            slot.presence = OwnedSlotPresence::Unknown;
            ++facts.slots_unknown;
        }
        else if (!*slot_ptr) {
            slot.presence = OwnedSlotPresence::Empty;
        }
        else {
            slot.presence = OwnedSlotPresence::Present;
            slot.item = CopyItemOwned(*slot_ptr);
            ++facts.slots_present;
            RecordTruncationGap(
                runtime_.archive(), runtime_.account_uuid(), observed_at, *slot.item);
        }
        out.bag.slots.push_back(std::move(slot));
    }

    out.load_state = ClassifyAccountStorageBagSample(facts);
    out.bag.complete = out.load_state == AccountStorageLoadState::Loaded
        || out.load_state == AccountStorageLoadState::KnownEmpty;
    out.bag.availability = out.load_state == AccountStorageLoadState::NotLoaded
        ? OwnedBagAvailability::NotLoaded
        : OwnedBagAvailability::Available;
    return out;
}

void CharacterAccountStorageObservation::SampleDirtyPanes(
    std::string_view observed_at, bool force_baseline)
{
    auto* archive = runtime_.archive();
    if (!archive) {
        return;
    }
    auto* inv = GW::Items::GetInventory();
    const bool inventory_present = inv != nullptr;
    const uint32_t unlocked = inv ? inv->storage_panes_unlocked : 0;

    for (const auto& pane : kStoragePanes) {
        if (!runtime_.PaneNeedsSample(pane.key, force_baseline)) {
            continue;
        }
        auto snap = SamplePane(
            pane.key, pane.bag_id, pane.bit, unlocked, inventory_present, observed_at);
        const auto confidence =
            snap.load_state == AccountStorageLoadState::Loaded
                    || snap.load_state == AccountStorageLoadState::KnownEmpty
                    || snap.load_state == AccountStorageLoadState::Locked
                ? "confirmed"
                : "uncertain";
        const auto result = IngestAccountStorageBagSnapshot(
            *archive, runtime_.account_uuid(), snap, "game_snapshot", confidence, force_baseline);
        runtime_.CommitPaneIngest(pane.key, snap, result);
    }

    if (runtime_.PaneNeedsSample("material_storage", force_baseline)) {
        auto snap = SamplePane(
            "material_storage", GW::Constants::Bag::Material_Storage, 0, unlocked, inventory_present,
            observed_at);
        const auto confidence =
            snap.load_state == AccountStorageLoadState::Loaded
                    || snap.load_state == AccountStorageLoadState::KnownEmpty
                    || snap.load_state == AccountStorageLoadState::Locked
                ? "confirmed"
                : "uncertain";
        const auto result = IngestAccountStorageBagSnapshot(
            *archive, runtime_.account_uuid(), snap, "game_snapshot", confidence, force_baseline);
        runtime_.CommitPaneIngest("material_storage", snap, result);
    }
}

void CharacterAccountStorageObservation::SampleGold(
    std::string_view observed_at, bool force_baseline)
{
    auto* archive = runtime_.archive();
    if (!archive || !runtime_.GoldNeedsSample(force_baseline)) {
        return;
    }
    OwnedAccountStorageGoldSnapshot snap;
    snap.observed_at.assign(observed_at);
    snap.capture_session_id = runtime_.capture_session_id();
    snap.session_generation = runtime_.session_generation();
    snap.map_epoch = runtime_.map_epoch();
    snap.map_id = runtime_.map_id();

    AccountStorageGoldSampleFacts facts;
    facts.inventory_present = GW::Items::GetInventory() != nullptr;
    facts.storage_gold_evidence = runtime_.storage_gold_evidence();
    facts.gold_storage = facts.inventory_present && facts.storage_gold_evidence
        ? GW::Items::GetGoldAmountInStorage()
        : 0;
    ApplyAccountStorageGoldSampleFacts(snap, facts);

    const auto result = IngestAccountStorageGoldSnapshot(
        *archive, runtime_.account_uuid(), snap, "game_snapshot",
        snap.value_available ? "confirmed" : "uncertain", force_baseline);
    runtime_.CommitGoldIngest(snap, result);
}

void CharacterAccountStorageObservation::SampleStatus(
    std::string_view observed_at, bool force_baseline)
{
    auto* archive = runtime_.archive();
    if (!archive || !runtime_.StatusNeedsSample(force_baseline)) {
        return;
    }

    auto* inv = GW::Items::GetInventory();
    const bool inventory_present = inv != nullptr;
    const uint32_t unlocked = inv ? inv->storage_panes_unlocked : 0;

    AccountStorageLoadState pane_states[kAccountStoragePaneCount]{};
    for (size_t i = 0; i < kStoragePanes.size(); ++i) {
        pane_states[i] = ResolveObservedOrMaskState(
            runtime_, kStoragePanes[i].key, kStoragePanes[i].bit, inventory_present, unlocked);
    }

    AccountStorageLoadState material_state = AccountStorageLoadState::NotLoaded;
    bool material_known = false;
    if (const auto* mat = runtime_.ObservedPane("material_storage")) {
        material_state = mat->load_state;
        material_known = true;
    }

    auto snap = BuildAccountStorageStatusFromPaneStates(
        observed_at, runtime_.capture_session_id(), runtime_.session_generation(), runtime_.map_epoch(),
        runtime_.map_id(), inventory_present, unlocked, pane_states, kAccountStoragePaneCount, material_state,
        material_known, runtime_.storage_gold_evidence(), false, runtime_.overflow_signaled());
    snap.previously_seen_retained = runtime_.has_durable_pane_content()
        && (snap.overall == AccountStorageLoadState::NotLoaded
            || snap.overall == AccountStorageLoadState::Partial
            || snap.overall == AccountStorageLoadState::Locked);

    const auto result = IngestAccountStorageStatusSnapshot(
        *archive, runtime_.account_uuid(), snap, "game_snapshot",
        snap.overall == AccountStorageLoadState::Loaded
                || snap.overall == AccountStorageLoadState::KnownEmpty
            ? "confirmed"
            : "uncertain",
        force_baseline);
    runtime_.CommitStatusIngest(snap, result);
}

void CharacterAccountStorageObservation::Update(
    std::string_view observed_at,
    bool world_ready,
    bool loading,
    bool force_baseline)
{
    if (!runtime_.archive() || !runtime_.identity_bound() || !runtime_.enabled()) {
        return;
    }
    if (loading || !world_ready) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    const bool safety_due = runtime_.IsSafetyDue(now);
    if (safety_due) {
        runtime_.MarkSafetyResampleDue();
    }
    const bool do_force = force_baseline || runtime_.force_baseline_pending();
    SampleDirtyPanes(observed_at, do_force);
    SampleGold(observed_at, do_force);
    SampleStatus(observed_at, do_force);
    if (safety_due) {
        runtime_.CompleteSafetyCycle(now);
    }
    if (do_force) {
        runtime_.ClearForceBaselinePending();
    }
}

}
