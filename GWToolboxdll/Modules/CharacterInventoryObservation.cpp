#include "stdafx.h"

#include <Modules/CharacterInventoryArchive.h>
#include <Modules/CharacterInventoryObservation.h>
#include <Modules/QuestProgressService.h>
#include <Modules/Resources.h>

#include <GWCA/Constants/Constants.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/StoCMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Packets/StoC.h>

#include <chrono>
#include <sstream>

namespace QuestProgress::Archive {
namespace {

inline constexpr bool kMerchantIntentProbeEnabled = false;
inline constexpr bool kSalvageSessionProbeEnabled = false;

void ProbeMerchantUiMessage(
    GW::UI::UIMessage message_id,
    std::string_view observation_kind,
    std::string_view meaning,
    bool intent,
    bool outcome,
    std::string_view detail_json,
    std::string_view capture_session_id,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id)
{
    if (!kMerchantIntentProbeEnabled) {
        return;
    }
    (void)MerchantIntentProbeEnqueue(BuildMerchantIntentProbeLineJson(
        static_cast<uint32_t>(message_id), observation_kind, meaning, intent, outcome, detail_json,
        capture_session_id, map_epoch, map_id));
}

SalvageProbeItemLookupFields LookupSalvageProbeItem(bool id_known, uint32_t item_id)
{
    SalvageProbeItemLookupFields fields;
    fields.id_known = id_known;
    if (!id_known) {
        return fields;
    }
    fields.item_id = item_id;
    if (item_id == 0) {
        return fields;
    }
    const auto* item = GW::Items::GetItemById(item_id);
    if (!item) {
        return fields;
    }
    fields.found = true;
    fields.model_known = true;
    fields.model_id = item->model_id;
    fields.quantity_known = true;
    fields.quantity = item->quantity;
    fields.type_known = true;
    fields.type = static_cast<uint32_t>(item->type);
    fields.slot_known = true;
    fields.slot = static_cast<uint32_t>(item->slot);
    if (item->bag) {
        fields.bag_known = true;
        fields.bag_index = item->bag->index;
    }
    return fields;
}

std::string FormatSalvageUiFullJson()
{
    const auto* info = GW::Items::GetSalvageSessionInfo();
    if (!info) {
        return "null";
    }
    std::ostringstream out;
    out << "{\"present\":true,\"frameId\":" << info->frame_id << ",\"itemId\":" << info->item_id
        << ",\"kitId\":" << info->kit_id << ",\"salvagable1\":" << info->salvagable_1
        << ",\"salvagable2\":" << info->salvagable_2 << ",\"salvagable3\":" << info->salvagable_3
        << ",\"chosenSalvagable\":" << info->chosen_salvagable << '}';
    return out.str();
}

void ProbeSalvageSessionEvent(
    std::string_view event_kind,
    std::string_view detail_json,
    std::string_view capture_session_id,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id,
    std::string_view observed_at)
{
    if (!kSalvageSessionProbeEnabled) {
        return;
    }
    (void)MerchantIntentProbeEnqueue(BuildSalvageSessionProbeLineJson(
        event_kind, detail_json, capture_session_id, map_epoch, map_id, observed_at));
}

const char* CharacterBagKey(GW::Constants::Bag bag_id)
{
    using GW::Constants::Bag;
    switch (bag_id) {
    case Bag::Backpack:
        return "backpack";
    case Bag::Belt_Pouch:
        return "belt_pouch";
    case Bag::Bag_1:
        return "bag1";
    case Bag::Bag_2:
        return "bag2";
    case Bag::Equipment_Pack:
        return "equipment_pack";
    case Bag::Unclaimed_Items:
        return "unclaimed_items";
    case Bag::Equipped_Items:
        return "equipped_items";
    default:
        return nullptr;
    }
}

void RecordTruncationGap(
    CharacterArchiveService* archive,
    std::string_view account,
    std::string_view character,
    std::string_view observed_at,
    const OwnedItemDescriptor& item)
{
    if (!archive) {
        return;
    }
    if (!ItemDescriptorHasTruncation(item)) {
        return;
    }
    (void)archive->RecordGap(
        "inventory_copy_truncated", "encoded text or modifiers exceeded owned copy limit", account,
        character, observed_at);
}

} // namespace

void CharacterInventoryObservation::SetArchive(CharacterArchiveService* archive)
{
    runtime_.SetArchive(archive);
    correlation_.SetArchive(archive);
    runtime_.SetCorrelationBridge(&correlation_);
}

void CharacterInventoryObservation::SetIdentity(
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::string_view capture_session_id,
    uint64_t session_generation,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id)
{
    runtime_.SetIdentity(
        account_uuid, character_uuid, capture_session_id, session_generation, map_epoch, map_id);
}

void CharacterInventoryObservation::Enable()
{
    RegisterHooks();
    runtime_.Enable();
}

void CharacterInventoryObservation::Disable()
{
    UnregisterHooks();
    runtime_.Disable();
}

bool CharacterInventoryObservation::ProbeUnloadAllowed() const
{
    return MerchantIntentProbeUnloadAllowed();
}

void CharacterInventoryObservation::InvalidateForIdentityChange()
{
    last_salvage_request_item_id_ = 0;
    last_salvage_request_kit_id_ = 0;
    last_salvage_probe_request_observed_at_.clear();
    salvage_ui_before_packet_ = {};
    runtime_.InvalidateForIdentityChange();
}

void CharacterInventoryObservation::ClearBoundIdentity()
{
    last_salvage_request_item_id_ = 0;
    last_salvage_request_kit_id_ = 0;
    last_salvage_probe_request_observed_at_.clear();
    salvage_ui_before_packet_ = {};
    runtime_.ClearBoundIdentity();
}

void CharacterInventoryObservation::OnLoadingBoundary(uint64_t new_map_epoch)
{
    runtime_.OnLoadingBoundary(new_map_epoch);
}

std::string CharacterInventoryObservation::CaptureNowUtc() const
{
    return ::QuestProgress::FormatCanonicalUtc(std::chrono::system_clock::now());
}

void CharacterInventoryObservation::RegisterHooks()
{
    if (hooks_registered_) {
        return;
    }
    if (kMerchantIntentProbeEnabled) {
        MerchantIntentProbeConfigurePath(
            Resources::GetPath(L"QuestProgress") / L"archive-v1" / L"_runtime"
            / L"merchant_intent_probe.jsonl");
    }
    else if (kSalvageSessionProbeEnabled) {
        MerchantIntentProbeConfigurePath(
            Resources::GetPath(L"QuestProgress") / L"archive-v1" / L"_runtime"
            / L"salvage_session_probe.jsonl");
    }
    const GW::UI::UIMessage ui_messages[] = {
        GW::UI::UIMessage::kItemUpdated,
        GW::UI::UIMessage::kInventorySlotUpdated,
        GW::UI::UIMessage::kInventorySlotCleared,
        GW::UI::UIMessage::kEquipmentSlotUpdated,
        GW::UI::UIMessage::kEquipmentSlotCleared,
        GW::UI::UIMessage::kUpdateGoldCharacter,
        GW::UI::UIMessage::kSendMoveItem,
        GW::UI::UIMessage::kSendUseItem,
        GW::UI::UIMessage::kSendMerchantRequestQuote,
        GW::UI::UIMessage::kSendMerchantTransactItem,
        GW::UI::UIMessage::kVendorQuote,
        GW::UI::UIMessage::kVendorTransComplete,
        GW::UI::UIMessage::kIdentifyItem,
        GW::UI::UIMessage::kSalvageItem,
    };
    for (const auto message_id : ui_messages) {
        GW::UI::RegisterUIMessageCallback(
            &ui_hook_entry_, message_id,
            [this](GW::HookStatus*, GW::UI::UIMessage message_id, void* wparam, void*) {
                if (runtime_.account_uuid().empty() || runtime_.character_uuid().empty()) {
                    return;
                }
                OwnedItemObservationEvent ev;
                ev.observed_at = CaptureNowUtc();
                ev.capture_session_id = runtime_.capture_session_id();
                ev.session_generation = runtime_.session_generation();
                ev.map_epoch = runtime_.map_epoch();
                ev.map_id = runtime_.map_id();
                ev.source_name = "ui_message";
                ev.callback_phase = "ui_callback";
                ev.event_id = runtime_.MakeEventId(
                    std::string("ui|") + std::to_string(static_cast<uint32_t>(message_id)));
                switch (message_id) {
                case GW::UI::UIMessage::kItemUpdated: {
                    const auto* p = static_cast<GW::UI::UIPacket::kItemUpdated*>(wparam);
                    if (!p) {
                        return;
                    }
                    ev.observation_kind = "item_updated";
                    ev.meaning = "raw_evidence";
                    ev.item_id = p->item_id;
                    ev.quantity = p->quantity;
                    OwnedItemDescriptor item;
                    item.item_id = p->item_id;
                    item.model_file_id = p->model_file_id;
                    item.type = p->type;
                    item.interaction = p->interaction;
                    item.value = p->price;
                    item.model_id = p->model_id;
                    item.quantity = p->quantity;
                    item.item_incarnation = runtime_.MakeIncarnation(p->item_id);
                    item.name_enc = CopyEncodedTextBounded(p->enc_name, kInventoryMaxEncodedUnits);
                    AppendModifiersBounded(
                        item, p->mod_struct, p->mod_struct_size, kInventoryMaxModifiers);
                    RecordTruncationGap(
                        runtime_.archive(), runtime_.account_uuid(), runtime_.character_uuid(),
                        ev.observed_at, item);
                    ev.item = std::move(item);
                    runtime_.MarkAllCharacterBagsDirty();
                    runtime_.MarkEquipmentDirty();
                    break;
                }
                case GW::UI::UIMessage::kInventorySlotUpdated:
                case GW::UI::UIMessage::kEquipmentSlotUpdated: {
                    const auto* p = static_cast<GW::UI::UIPacket::kInventorySlotUpdated*>(wparam);
                    if (!p) {
                        return;
                    }
                    ev.observation_kind = message_id == GW::UI::UIMessage::kEquipmentSlotUpdated
                        ? "equipment_slot_updated"
                        : "inventory_slot_updated";
                    ev.item_id = p->item_id;
                    ev.bag_index = p->bag_index;
                    ev.slot_id = p->slot_id;
                    runtime_.MarkAllCharacterBagsDirty();
                    if (message_id == GW::UI::UIMessage::kEquipmentSlotUpdated) {
                        runtime_.MarkEquipmentDirty();
                    }
                    break;
                }
                case GW::UI::UIMessage::kInventorySlotCleared:
                case GW::UI::UIMessage::kEquipmentSlotCleared: {
                    const auto* p = static_cast<GW::UI::UIPacket::kInventorySlotUpdated*>(wparam);
                    if (!p) {
                        return;
                    }
                    ev.observation_kind = message_id == GW::UI::UIMessage::kEquipmentSlotCleared
                        ? "equipment_slot_cleared"
                        : "inventory_slot_cleared";
                    ev.item_id = p->item_id;
                    ev.bag_index = p->bag_index;
                    ev.slot_id = p->slot_id;
                    runtime_.MarkAllCharacterBagsDirty();
                    if (message_id == GW::UI::UIMessage::kEquipmentSlotCleared) {
                        runtime_.MarkEquipmentDirty();
                    }
                    break;
                }
                case GW::UI::UIMessage::kUpdateGoldCharacter: {
                    const auto* values = static_cast<uint32_t*>(wparam);
                    ev.observation_kind = "gold_character_update";
                    ev.meaning = "absolute_observed";
                    if (values) {
                        ev.gold_absolute_known = true;
                        ev.gold_absolute = values[1];
                    }
                    runtime_.MarkGoldDirty();
                    break;
                }
                case GW::UI::UIMessage::kSendMoveItem: {
                    const auto* p = static_cast<GW::UI::UIPacket::kSendMoveItem*>(wparam);
                    if (!p) {
                        return;
                    }
                    ev.observation_kind = "send_move_item";
                    ev.intent = true;
                    ev.meaning = "action_intent";
                    ev.item_id = p->item_id;
                    ev.quantity = p->quantity;
                    ev.bag_index = p->bag_index;
                    ev.slot_id = p->slot;
                    std::ostringstream detail;
                    detail << "{\"itemId\":" << p->item_id << ",\"quantity\":" << p->quantity
                           << ",\"bagIndex\":" << p->bag_index << ",\"slot\":" << p->slot << "}";
                    ev.detail_json = detail.str();
                    break;
                }
                case GW::UI::UIMessage::kSendUseItem:
                    ev.observation_kind = "send_use_item";
                    ev.intent = true;
                    ev.meaning = "action_intent";
                    ev.item_id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(wparam));
                    break;
                case GW::UI::UIMessage::kSendMerchantRequestQuote: {
                    const auto* p = static_cast<GW::UI::UIPacket::kSendMerchantRequestQuote*>(wparam);
                    ev.observation_kind = "send_merchant_request_quote";
                    ev.intent = true;
                    ev.outcome = false;
                    ev.meaning = "quote_request_intent";
                    if (!p) {
                        ev.detail_json = BuildMerchantQuoteRequestDetailJson(0, 0, true);
                    }
                    else {
                        ev.item_id = p->item_id;
                        ev.detail_json = BuildMerchantQuoteRequestDetailJson(
                            static_cast<uint32_t>(p->type), p->item_id, false);
                    }
                    ProbeMerchantUiMessage(
                        message_id, ev.observation_kind, ev.meaning, ev.intent, ev.outcome, ev.detail_json,
                        ev.capture_session_id, ev.map_epoch, ev.map_id);
                    break;
                }
                case GW::UI::UIMessage::kSendMerchantTransactItem: {
                    const auto* p = static_cast<GW::UI::UIPacket::kSendMerchantTransactItem*>(wparam);
                    ev.observation_kind = "send_merchant_transact";
                    ev.intent = true;
                    ev.outcome = false;
                    ev.meaning = "transact_request_intent";
                    if (!p) {
                        ev.detail_json = BuildMerchantTransactDetailJson(0, 0, 0, nullptr, 0, nullptr, true);
                    }
                    else {
                        ev.detail_json = BuildMerchantTransactDetailJson(
                            static_cast<uint32_t>(p->type), p->gold_recv, p->give.item_count, p->give.item_ids,
                            p->recv.item_count, p->recv.item_ids, false);
                    }
                    ProbeMerchantUiMessage(
                        message_id, ev.observation_kind, ev.meaning, ev.intent, ev.outcome, ev.detail_json,
                        ev.capture_session_id, ev.map_epoch, ev.map_id);
                    break;
                }
                case GW::UI::UIMessage::kVendorQuote: {
                    const auto* p = static_cast<GW::UI::UIPacket::kVendorQuote*>(wparam);
                    ev.observation_kind = "vendor_quote";
                    ev.intent = false;
                    ev.outcome = false;
                    ev.meaning = "vendor_quote_evidence";
                    if (!p) {
                        ev.detail_json = BuildVendorQuoteDetailJson(0, 0, true);
                    }
                    else {
                        ev.item_id = p->item_id;
                        ev.detail_json = BuildVendorQuoteDetailJson(p->item_id, p->price, false);
                    }
                    ProbeMerchantUiMessage(
                        message_id, ev.observation_kind, ev.meaning, ev.intent, ev.outcome, ev.detail_json,
                        ev.capture_session_id, ev.map_epoch, ev.map_id);
                    break;
                }
                case GW::UI::UIMessage::kVendorTransComplete: {
                    const auto* type_ptr = static_cast<const uint32_t*>(wparam);
                    ev.observation_kind = "vendor_trans_complete";
                    ev.intent = false;
                    ev.outcome = true;
                    ev.meaning = "vendor_transaction_evidence";
                    if (!type_ptr) {
                        ev.detail_json = BuildVendorTransCompleteDetailJson(0, true);
                    }
                    else {
                        ev.detail_json = BuildVendorTransCompleteDetailJson(*type_ptr, false);
                    }
                    ProbeMerchantUiMessage(
                        message_id, ev.observation_kind, ev.meaning, ev.intent, ev.outcome, ev.detail_json,
                        ev.capture_session_id, ev.map_epoch, ev.map_id);
                    break;
                }
                case GW::UI::UIMessage::kIdentifyItem: {
                    const auto* values = static_cast<uint32_t*>(wparam);
                    if (!values) {
                        return;
                    }
                    ev.observation_kind = "identify_item_request";
                    ev.intent = true;
                    ev.meaning = "action_intent";
                    ev.item_id = values[0];
                    std::ostringstream detail;
                    detail << "{\"itemId\":" << values[0] << ",\"kitId\":" << values[1] << "}";
                    ev.detail_json = detail.str();
                    break;
                }
                case GW::UI::UIMessage::kSalvageItem: {
                    const auto* p = static_cast<GW::UI::UIPacket::kUseKitOnItem*>(wparam);
                    if (!p) {
                        return;
                    }
                    ev.observation_kind = "salvage_item_request";
                    ev.intent = true;
                    ev.meaning = "action_intent";
                    ev.item_id = p->item_id;
                    last_salvage_request_item_id_ = p->item_id;
                    last_salvage_request_kit_id_ = p->kit_id;
                    std::ostringstream detail;
                    detail << "{\"itemId\":" << p->item_id << ",\"kitId\":" << p->kit_id << "}";
                    ev.detail_json = detail.str();
                    if (kSalvageSessionProbeEnabled) {
                        const auto observed_at = CaptureNowUtc();
                        last_salvage_probe_request_observed_at_ = observed_at;
                        std::ostringstream probe;
                        probe << "{\"eventRequest\":{\"itemId\":" << p->item_id << ",\"kitId\":" << p->kit_id
                              << ",\"item\":" << FormatSalvageProbeItemLookupJson(LookupSalvageProbeItem(true, p->item_id))
                              << ",\"kit\":" << FormatSalvageProbeItemLookupJson(LookupSalvageProbeItem(true, p->kit_id))
                              << "},\"lastObservedRequest\":null,\"stoc\":null,\"ui\":{\"before\":null,\"after\":null,\"atRequest\":"
                              << FormatSalvageUiFullJson()
                              << ",\"reflectsIncoming\":null,\"fullAfter\":null}"
                              << ",\"terminal\":null,\"resolvedObservationItemId\":null"
                              << ",\"inventorySupplementaryOnly\":true}";
                        ProbeSalvageSessionEvent(
                            "salvage_item_request", probe.str(), runtime_.capture_session_id(),
                            runtime_.map_epoch(), runtime_.map_id(), observed_at);
                    }
                    break;
                }
                default:
                    return;
                }
                runtime_.EnqueueCapturedEvent(std::move(ev));
            },
            0x4000);
    }

    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::AgentAdd>(
        &stoc_agent_add_entry_,
        [this](GW::HookStatus*, GW::Packet::StoC::AgentAdd* packet) {
            if (!packet || runtime_.account_uuid().empty()) {
                return;
            }
            if (!IsGroundItemAgentPacket(packet->type, packet->unk3)) {
                return;
            }
            runtime_.TrackGroundItemAgent(packet->agent_id, packet->agent_type);
            OwnedItemObservationEvent ev;
            ev.event_id = runtime_.MakeEventId("stoc|agent_add");
            ev.observed_at = CaptureNowUtc();
            ev.observation_kind = "ground_item_agent_add";
            ev.callback_phase = "stoc_callback";
            ev.source_name = "stoc_agent_add";
            ev.meaning = "ground_item_observation";
            ev.agent_id = packet->agent_id;
            ev.item_id = packet->agent_type;
            ev.capture_session_id = runtime_.capture_session_id();
            ev.session_generation = runtime_.session_generation();
            ev.map_epoch = runtime_.map_epoch();
            ev.map_id = runtime_.map_id();
            if (auto* item = GW::Items::GetItemById(packet->agent_type)) {
                ev.item = CopyItemOwned(item);
                RecordTruncationGap(
                    runtime_.archive(), runtime_.account_uuid(), runtime_.character_uuid(), ev.observed_at,
                    *ev.item);
            }
            runtime_.EnqueueCapturedEvent(std::move(ev));
        });
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::AgentRemove>(
        &stoc_agent_remove_entry_,
        [this](GW::HookStatus*, GW::Packet::StoC::AgentRemove* packet) {
            if (!packet || runtime_.account_uuid().empty()) {
                return;
            }
            if (!runtime_.ForgetGroundItemAgent(packet->agent_id)) {
                return;
            }
            OwnedItemObservationEvent ev;
            ev.event_id = runtime_.MakeEventId("stoc|agent_remove");
            ev.observed_at = CaptureNowUtc();
            ev.observation_kind = "ground_item_agent_remove";
            ev.callback_phase = "stoc_callback";
            ev.source_name = "stoc_agent_remove";
            ev.meaning = "ground_item_removed_not_confirmed_pickup";
            ev.agent_id = packet->agent_id;
            ev.capture_session_id = runtime_.capture_session_id();
            ev.session_generation = runtime_.session_generation();
            ev.map_epoch = runtime_.map_epoch();
            ev.map_id = runtime_.map_id();
            runtime_.EnqueueCapturedEvent(std::move(ev));
        });
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::ItemGeneral_ReuseID>(
        &stoc_item_reuse_entry_,
        [this](GW::HookStatus*, GW::Packet::StoC::ItemGeneral_ReuseID* packet) {
            if (!packet || runtime_.account_uuid().empty()) {
                return;
            }
            runtime_.NoteItemIdReuse(packet->item_id);
            OwnedItemObservationEvent ev;
            ev.event_id = runtime_.MakeEventId("stoc|item_reuse");
            ev.observed_at = CaptureNowUtc();
            ev.observation_kind = "item_id_reuse";
            ev.callback_phase = "stoc_callback";
            ev.source_name = "stoc_item_reuse_id";
            ev.meaning = "runtime_id_incarnation";
            ev.item_id = packet->item_id;
            ev.capture_session_id = runtime_.capture_session_id();
            ev.session_generation = runtime_.session_generation();
            ev.map_epoch = runtime_.map_epoch();
            ev.map_id = runtime_.map_id();
            std::ostringstream detail;
            detail << "{\"itemIncarnation\":\"" << runtime_.MakeIncarnation(packet->item_id) << "\"}";
            ev.detail_json = detail.str();
            runtime_.EnqueueCapturedEvent(std::move(ev));
        });
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::ItemUpdateOwner>(
        &stoc_item_owner_entry_,
        [this](GW::HookStatus*, GW::Packet::StoC::ItemUpdateOwner* packet) {
            if (!packet || runtime_.account_uuid().empty()) {
                return;
            }
            OwnedItemObservationEvent ev;
            ev.event_id = runtime_.MakeEventId("stoc|item_owner");
            ev.observed_at = CaptureNowUtc();
            ev.observation_kind = "item_owner_update";
            ev.callback_phase = "stoc_callback";
            ev.source_name = "stoc_item_update_owner";
            ev.meaning = "owner_reservation_observation";
            ev.item_id = packet->item_id;
            ev.agent_id = packet->owner_agent_id;
            ev.capture_session_id = runtime_.capture_session_id();
            ev.session_generation = runtime_.session_generation();
            ev.map_epoch = runtime_.map_epoch();
            ev.map_id = runtime_.map_id();
            ev.detail_json = BuildOwnerUpdateDetailJson(packet->seconds_reserved);
            runtime_.EnqueueCapturedEvent(std::move(ev));
        });
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::CharacterAddGold>(
        &stoc_gold_add_entry_,
        [this](GW::HookStatus*, GW::Packet::StoC::CharacterAddGold* packet) {
            if (!packet || runtime_.account_uuid().empty()) {
                return;
            }
            OwnedItemObservationEvent ev;
            ev.event_id = runtime_.MakeEventId("stoc|gold_add");
            ev.observed_at = CaptureNowUtc();
            ev.observation_kind = "character_add_gold";
            ev.callback_phase = "stoc_callback";
            ev.source_name = "stoc_character_add_gold";
            ev.meaning = "gold_delta_observed";
            ev.gold_delta_known = true;
            ev.gold_delta = static_cast<int64_t>(packet->gold);
            ev.capture_session_id = runtime_.capture_session_id();
            ev.session_generation = runtime_.session_generation();
            ev.map_epoch = runtime_.map_epoch();
            ev.map_id = runtime_.map_id();
            runtime_.MarkSafetyResampleDue();
            runtime_.EnqueueCapturedEvent(std::move(ev));
        });
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::CharacterRemoveGold>(
        &stoc_gold_remove_entry_,
        [this](GW::HookStatus*, GW::Packet::StoC::CharacterRemoveGold* packet) {
            if (!packet || runtime_.account_uuid().empty()) {
                return;
            }
            OwnedItemObservationEvent ev;
            ev.event_id = runtime_.MakeEventId("stoc|gold_remove");
            ev.observed_at = CaptureNowUtc();
            ev.observation_kind = "character_remove_gold";
            ev.callback_phase = "stoc_callback";
            ev.source_name = "stoc_character_remove_gold";
            ev.meaning = "gold_delta_observed";
            ev.gold_delta_known = true;
            ev.gold_delta = -static_cast<int64_t>(packet->gold);
            ev.capture_session_id = runtime_.capture_session_id();
            ev.session_generation = runtime_.session_generation();
            ev.map_epoch = runtime_.map_epoch();
            ev.map_id = runtime_.map_id();
            runtime_.MarkSafetyResampleDue();
            runtime_.EnqueueCapturedEvent(std::move(ev));
        });

    auto enqueue_salvage = [this](
                               const char* kind,
                               const char* meaning,
                               bool outcome,
                               uint32_t observation_item_id,
                               uint32_t packet_item_id,
                               uint32_t session_id,
                               uint32_t salvagable_count,
                               const uint32_t* salvagable_item_ids) {
        if (runtime_.account_uuid().empty()) {
            return;
        }
        OwnedItemObservationEvent ev;
        ev.event_id = runtime_.MakeEventId(std::string("stoc|") + kind);
        ev.observed_at = CaptureNowUtc();
        ev.observation_kind = kind;
        ev.callback_phase = "stoc_callback";
        ev.source_name = kind;
        ev.meaning = meaning;
        ev.outcome = outcome;
        ev.intent = false;
        ev.item_id = observation_item_id;
        ev.capture_session_id = runtime_.capture_session_id();
        ev.session_generation = runtime_.session_generation();
        ev.map_epoch = runtime_.map_epoch();
        ev.map_id = runtime_.map_id();
        ev.detail_json = BuildSalvageSessionDetailJson(
            session_id, packet_item_id, salvagable_count, salvagable_item_ids);
        runtime_.EnqueueCapturedEvent(std::move(ev));
    };
    auto capture_salvage_ui = []() -> SalvageUiSnapshot {
        SalvageUiSnapshot snap;
        if (const auto* info = GW::Items::GetSalvageSessionInfo()) {
            snap.present = true;
            snap.item_id = info->item_id;
            snap.frame_id = info->frame_id;
        }
        return snap;
    };
    constexpr int kStoCBeforePacket = -0x8000;
    constexpr int kStoCAfterPacket = 0x8000;
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::SalvageSession>(
        &stoc_salvage_session_pre_entry_,
        [this, capture_salvage_ui](GW::HookStatus*, GW::Packet::StoC::SalvageSession*) {
            salvage_ui_before_packet_ = capture_salvage_ui();
        },
        kStoCBeforePacket);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::SalvageSession>(
        &stoc_salvage_session_entry_,
        [this, enqueue_salvage, capture_salvage_ui](GW::HookStatus*, GW::Packet::StoC::SalvageSession* packet) {
            if (!packet) {
                salvage_ui_before_packet_ = {};
                return;
            }
            const auto packet_item_id = packet->salvage_item_id;
            const auto ui_before = salvage_ui_before_packet_;
            const auto ui_after = capture_salvage_ui();
            const auto ui_reflects = SalvageUiReflectsIncomingStart(ui_before, ui_after);
            const auto observation_item_id =
                ResolveSalvageStartObservationItemId(packet_item_id, ui_before, ui_after);
            if (kSalvageSessionProbeEnabled) {
                const auto observed_at = CaptureNowUtc();
                const auto request_known = last_salvage_request_item_id_ != 0;
                const auto kit_known = last_salvage_request_kit_id_ != 0;
                std::ostringstream probe;
                probe << "{\"eventRequest\":null,\"lastObservedRequest\":"
                      << FormatSalvageProbeLastObservedRequestJson(
                             request_known, last_salvage_request_item_id_, kit_known, last_salvage_request_kit_id_,
                             LookupSalvageProbeItem(request_known, last_salvage_request_item_id_),
                             LookupSalvageProbeItem(kit_known, last_salvage_request_kit_id_),
                             last_salvage_probe_request_observed_at_)
                      << ",\"stoc\":{\"sessionId\":" << packet->salvage_session_id
                      << ",\"itemId\":" << packet_item_id
                      << ",\"salvagableCount\":" << packet->salvagable_count << ",\"words\":["
                      << packet->salvage_session_id << ',' << packet->salvage_item_id << ','
                      << packet->salvagable_count << ',' << packet->salvagable_item_ids[0] << ','
                      << packet->salvagable_item_ids[1] << ',' << packet->salvagable_item_ids[2]
                      << "],\"packetItem\":"
                      << FormatSalvageProbeItemLookupJson(LookupSalvageProbeItem(true, packet_item_id))
                      << "},\"ui\":{\"before\":"
                      << FormatSalvageProbeUiSnapshotJson(ui_before.present, ui_before.item_id, ui_before.frame_id)
                      << ",\"after\":"
                      << FormatSalvageProbeUiSnapshotJson(ui_after.present, ui_after.item_id, ui_after.frame_id)
                      << ",\"atRequest\":null,\"reflectsIncoming\":" << (ui_reflects ? "true" : "false")
                      << ",\"fullAfter\":" << FormatSalvageUiFullJson()
                      << "},\"terminal\":null,\"resolvedObservationItemId\":" << observation_item_id
                      << ",\"inventorySupplementaryOnly\":true}";
                ProbeSalvageSessionEvent(
                    "salvage_session_start", probe.str(), runtime_.capture_session_id(), runtime_.map_epoch(),
                    runtime_.map_id(), observed_at);
            }
            salvage_ui_before_packet_ = {};
            enqueue_salvage(
                "salvage_session_start", "salvage_session_evidence", false, observation_item_id, packet_item_id,
                packet->salvage_session_id, packet->salvagable_count, packet->salvagable_item_ids);
        },
        kStoCAfterPacket);
    auto build_terminal_probe = [this](uint32_t terminal_item_id, const char* kind) {
        if (!kSalvageSessionProbeEnabled) {
            return;
        }
        const auto observed_at = CaptureNowUtc();
        const auto request_known = last_salvage_request_item_id_ != 0;
        const auto kit_known = last_salvage_request_kit_id_ != 0;
        const auto request_lookup = LookupSalvageProbeItem(request_known, last_salvage_request_item_id_);
        std::optional<bool> still_found;
        if (request_known) {
            still_found = request_lookup.found;
        }
        std::ostringstream probe;
        probe << "{\"eventRequest\":null,\"lastObservedRequest\":"
              << FormatSalvageProbeLastObservedRequestJson(
                     request_known, last_salvage_request_item_id_, kit_known, last_salvage_request_kit_id_,
                     request_lookup, LookupSalvageProbeItem(kit_known, last_salvage_request_kit_id_),
                     last_salvage_probe_request_observed_at_, still_found)
              << ",\"stoc\":{\"kind\":\"" << kind << "\",\"itemId\":null,\"sessionId\":null}"
              << ",\"ui\":{\"before\":null,\"after\":null,\"atRequest\":null,\"reflectsIncoming\":null,\"fullAfter\":null"
              << ",\"atTerminal\":" << FormatSalvageUiFullJson() << "},\"terminal\":{\"observationItemId\":"
              << terminal_item_id << "},\"resolvedObservationItemId\":" << terminal_item_id
              << ",\"inventorySupplementaryOnly\":true}";
        ProbeSalvageSessionEvent(
            kind, probe.str(), runtime_.capture_session_id(), runtime_.map_epoch(), runtime_.map_id(), observed_at);
    };
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::SalvageSessionCancel>(
        &stoc_salvage_cancel_entry_,
        [this, enqueue_salvage, build_terminal_probe](GW::HookStatus*, GW::Packet::StoC::SalvageSessionCancel*) {
            const auto item_id = ResolveSalvageTerminalObservationItemId(0);
            build_terminal_probe(item_id, "salvage_session_cancel");
            enqueue_salvage("salvage_session_cancel", "salvage_session_evidence", false, item_id, 0, 0, 0, nullptr);
        },
        kStoCAfterPacket);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::SalvageSessionDone>(
        &stoc_salvage_done_entry_,
        [this, enqueue_salvage, build_terminal_probe](GW::HookStatus*, GW::Packet::StoC::SalvageSessionDone*) {
            const auto item_id = ResolveSalvageTerminalObservationItemId(0);
            build_terminal_probe(item_id, "salvage_session_done");
            enqueue_salvage("salvage_session_done", "salvage_session_evidence", false, item_id, 0, 0, 0, nullptr);
        },
        kStoCAfterPacket);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::SalvageSessionItemKept>(
        &stoc_salvage_kept_entry_,
        [enqueue_salvage](GW::HookStatus*, GW::Packet::StoC::SalvageSessionItemKept*) {
            const auto item_id = ResolveSalvageTerminalObservationItemId(0);
            enqueue_salvage(
                "salvage_session_item_kept", "salvage_session_evidence", false, item_id, 0, 0, 0, nullptr);
        },
        kStoCAfterPacket);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::SalvageSessionSuccess>(
        &stoc_salvage_success_entry_,
        [this, enqueue_salvage, build_terminal_probe](GW::HookStatus*, GW::Packet::StoC::SalvageSessionSuccess*) {
            const auto item_id = ResolveSalvageTerminalObservationItemId(0);
            build_terminal_probe(item_id, "salvage_session_success");
            enqueue_salvage("salvage_session_success", "salvage_session_evidence", true, item_id, 0, 0, 0, nullptr);
        },
        kStoCAfterPacket);

    hooks_registered_ = true;
}

void CharacterInventoryObservation::UnregisterHooks()
{
    if (hooks_registered_) {
        GW::UI::RemoveUIMessageCallback(&ui_hook_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::AgentAdd>(&stoc_agent_add_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::AgentRemove>(&stoc_agent_remove_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::ItemGeneral_ReuseID>(&stoc_item_reuse_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::ItemUpdateOwner>(&stoc_item_owner_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::CharacterAddGold>(&stoc_gold_add_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::CharacterRemoveGold>(&stoc_gold_remove_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::SalvageSession>(&stoc_salvage_session_pre_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::SalvageSession>(&stoc_salvage_session_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::SalvageSessionCancel>(&stoc_salvage_cancel_entry_);
        salvage_ui_before_packet_ = {};
        GW::StoC::RemoveCallback<GW::Packet::StoC::SalvageSessionDone>(&stoc_salvage_done_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::SalvageSessionItemKept>(&stoc_salvage_kept_entry_);
        GW::StoC::RemoveCallback<GW::Packet::StoC::SalvageSessionSuccess>(&stoc_salvage_success_entry_);
        hooks_registered_ = false;
    }
    if (!MerchantIntentProbeShutdown()) {
        return;
    }
}

OwnedItemDescriptor CharacterInventoryObservation::CopyItemOwned(const GW::Item* item) const
{
    OwnedItemDescriptor out;
    if (!item) {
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
    out.item_incarnation = runtime_.MakeIncarnation(item->item_id);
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

OwnedInventoryBagSnapshot CharacterInventoryObservation::SampleBag(
    std::string_view bag_key,
    GW::Bag* bag,
    bool inventory_loaded,
    std::string_view observed_at) const
{
    OwnedInventoryBagSnapshot snap;
    snap.bag_key.assign(bag_key);
    snap.observed_at.assign(observed_at);
    snap.capture_session_id = runtime_.capture_session_id();
    snap.session_generation = runtime_.session_generation();
    snap.map_epoch = runtime_.map_epoch();
    snap.map_id = runtime_.map_id();
    if (!inventory_loaded) {
        snap.availability = OwnedBagAvailability::NotLoaded;
        snap.complete = false;
        return snap;
    }
    if (!bag) {
        snap.availability = OwnedBagAvailability::Absent;
        snap.complete = true;
        return snap;
    }
    snap.availability = OwnedBagAvailability::Available;
    snap.bag_index = bag->index;
    snap.bag_type = static_cast<uint32_t>(bag->bag_type);
    snap.container_item_id = bag->container_item;
    snap.items_count = bag->items_count;
    snap.capacity = static_cast<uint32_t>(bag->items.size());
    if (snap.capacity > kInventoryMaxSlotsPerBag) {
        snap.capacity = static_cast<uint32_t>(kInventoryMaxSlotsPerBag);
        snap.complete = false;
    }
    else {
        snap.complete = true;
    }
    snap.slots.reserve(snap.capacity);
    for (uint32_t i = 0; i < snap.capacity; ++i) {
        OwnedBagSlot slot;
        slot.slot_index = i;
        auto* slot_ptr = bag->items.get(i);
        if (!slot_ptr) {
            slot.presence = OwnedSlotPresence::Unknown;
            snap.complete = false;
        }
        else if (!*slot_ptr) {
            slot.presence = OwnedSlotPresence::Empty;
        }
        else {
            slot.presence = OwnedSlotPresence::Present;
            slot.item = CopyItemOwned(*slot_ptr);
            RecordTruncationGap(
                runtime_.archive(), runtime_.account_uuid(), runtime_.character_uuid(), observed_at,
                *slot.item);
        }
        snap.slots.push_back(std::move(slot));
    }
    return snap;
}

void CharacterInventoryObservation::SampleDirtyBags(std::string_view observed_at, bool force_baseline)
{
    auto* archive = runtime_.archive();
    if (!archive) {
        return;
    }
    static constexpr GW::Constants::Bag kBags[] = {
        GW::Constants::Bag::Backpack,
        GW::Constants::Bag::Belt_Pouch,
        GW::Constants::Bag::Bag_1,
        GW::Constants::Bag::Bag_2,
        GW::Constants::Bag::Equipment_Pack,
        GW::Constants::Bag::Unclaimed_Items,
    };
    const bool inventory_loaded = GW::Items::GetInventory() != nullptr;
    for (const auto bag_id : kBags) {
        const auto* key = CharacterBagKey(bag_id);
        if (!key || !runtime_.BagNeedsSample(key, force_baseline)) {
            continue;
        }
        auto snap = SampleBag(key, GW::Items::GetBag(bag_id), inventory_loaded, observed_at);
        const auto* prior = runtime_.LastBag(key);
        const auto result = IngestInventoryBagSnapshot(
            *archive, runtime_.account_uuid(), runtime_.character_uuid(), snap, "game_snapshot",
            "confirmed", force_baseline);
        if ((result.accepted || result.suppressed) && prior && !force_baseline) {
            const auto changes = runtime_.DiffBagsForCommit(*prior, snap);
            for (const auto& change : changes) {
                const auto change_result = IngestInventoryChangeEvent(
                    *archive, runtime_.account_uuid(), runtime_.character_uuid(), change, "probable");
                if ((change_result.accepted || change_result.suppressed) && runtime_.correlation_bridge()) {
                    runtime_.correlation_bridge()->ObserveAdmittedInventoryChange(
                        change, runtime_.account_uuid(), runtime_.character_uuid(),
                        std::chrono::steady_clock::now());
                }
            }
        }
        runtime_.CommitBagIngest(key, snap, result);
    }
}

void CharacterInventoryObservation::SampleEquipment(std::string_view observed_at, bool force_baseline)
{
    auto* archive = runtime_.archive();
    if (!archive || !runtime_.EquipmentNeedsSample(force_baseline)) {
        return;
    }
    OwnedEquipmentStateSnapshot snap;
    snap.observed_at.assign(observed_at);
    snap.capture_session_id = runtime_.capture_session_id();
    snap.session_generation = runtime_.session_generation();
    snap.map_epoch = runtime_.map_epoch();
    snap.map_id = runtime_.map_id();
    auto* inv = GW::Items::GetInventory();
    if (!inv) {
        snap.availability = OwnedBagAvailability::NotLoaded;
        snap.complete = false;
        const auto result = IngestEquipmentStateSnapshot(
            *archive, runtime_.account_uuid(), runtime_.character_uuid(), snap, "game_snapshot",
            "uncertain", force_baseline);
        runtime_.CommitEquipmentIngest(snap, result);
        return;
    }
    snap.availability = OwnedBagAvailability::Available;
    snap.active_weapon_set = inv->active_weapon_set;
    if (inv->bundle) {
        snap.bundle = CopyItemOwned(inv->bundle);
        RecordTruncationGap(
            archive, runtime_.account_uuid(), runtime_.character_uuid(), observed_at, *snap.bundle);
    }
    auto equipped = SampleBag("equipped_items", inv->equipped_items, true, observed_at);
    snap.equipped_slots = std::move(equipped.slots);
    snap.complete = equipped.complete;
    for (size_t i = 0; i < 4; ++i) {
        if (inv->weapon_sets[i].weapon) {
            snap.weapon_sets[i].weapon = CopyItemOwned(inv->weapon_sets[i].weapon);
            RecordTruncationGap(
                archive, runtime_.account_uuid(), runtime_.character_uuid(), observed_at,
                *snap.weapon_sets[i].weapon);
        }
        if (inv->weapon_sets[i].offhand) {
            snap.weapon_sets[i].offhand = CopyItemOwned(inv->weapon_sets[i].offhand);
            RecordTruncationGap(
                archive, runtime_.account_uuid(), runtime_.character_uuid(), observed_at,
                *snap.weapon_sets[i].offhand);
        }
    }
    const auto result = IngestEquipmentStateSnapshot(
        *archive, runtime_.account_uuid(), runtime_.character_uuid(), snap, "game_snapshot", "confirmed",
        force_baseline);
    runtime_.CommitEquipmentIngest(snap, result);
}

void CharacterInventoryObservation::SampleGold(std::string_view observed_at, bool force_baseline)
{
    auto* archive = runtime_.archive();
    if (!archive || !runtime_.GoldNeedsSample(force_baseline)) {
        return;
    }
    OwnedCharacterGoldSnapshot snap;
    snap.observed_at.assign(observed_at);
    snap.capture_session_id = runtime_.capture_session_id();
    snap.session_generation = runtime_.session_generation();
    snap.map_epoch = runtime_.map_epoch();
    snap.map_id = runtime_.map_id();
    snap.value_available = true;
    snap.gold_character = GW::Items::GetGoldAmountOnCharacter();
    snap.meaning = "absolute_observed";
    const auto result = IngestCharacterGoldSnapshot(
        *archive, runtime_.account_uuid(), runtime_.character_uuid(), snap, "game_snapshot", "confirmed",
        force_baseline);
    runtime_.CommitGoldIngest(snap, result);
}

void CharacterInventoryObservation::Update(
    std::string_view observed_at,
    bool world_ready,
    bool loading,
    bool force_baseline)
{
    if (!runtime_.archive() || !runtime_.identity_bound()) {
        return;
    }
    if (loading || !world_ready) {
        return;
    }

    runtime_.DrainPendingEvents();

    const auto now = std::chrono::steady_clock::now();
    const bool safety_due = runtime_.IsSafetyDue(now);
    if (safety_due) {
        runtime_.MarkSafetyResampleDue();
    }
    const bool do_force = force_baseline || runtime_.force_baseline_pending();
    SampleDirtyBags(observed_at, do_force);
    SampleEquipment(observed_at, do_force);
    SampleGold(observed_at, do_force);
    runtime_.TickCorrelation(now);
    if (safety_due) {
        runtime_.CompleteSafetyCycle(now);
    }
    if (do_force) {
        runtime_.ClearForceBaselinePending();
    }
}

}
