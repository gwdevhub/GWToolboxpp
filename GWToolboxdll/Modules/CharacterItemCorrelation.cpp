#include "CharacterItemCorrelation.h"

#include "CharacterItemCorrelationArchive.h"

#include <algorithm>
#include <utility>

namespace QuestProgress::Archive {
namespace {

std::string SalvageMatchKey(uint32_t item_id)
{
    return "{\"operation\":\"salvage\",\"itemId\":" + std::to_string(item_id) + '}';
}

std::string SalvagePendingKey(uint32_t item_id)
{
    return "salvage|item=" + std::to_string(item_id);
}

std::string QuoteMatchKey(uint32_t item_id, std::optional<uint32_t> quote_type)
{
    if (!quote_type.has_value()) {
        return "{\"operation\":\"merchant_quote\",\"itemId\":" + std::to_string(item_id) + '}';
    }
    return "{\"operation\":\"merchant_quote\",\"itemId\":" + std::to_string(item_id)
        + ",\"quoteType\":" + std::to_string(*quote_type) + '}';
}

std::string QuotePendingKey(uint32_t item_id, std::optional<uint32_t> quote_type)
{
    if (!quote_type.has_value()) {
        return "merchant_quote|item=" + std::to_string(item_id) + "|type=?";
    }
    return "merchant_quote|item=" + std::to_string(item_id) + "|type=" + std::to_string(*quote_type);
}

std::string TransactMatchKey(
    uint32_t transaction_type,
    std::string_view give_fp,
    std::string_view recv_fp,
    int64_t gold_delta)
{
    return "{\"operation\":\"merchant_transact\",\"transactionType\":" + std::to_string(transaction_type)
        + ",\"give\":\"" + std::string(give_fp) + "\",\"recv\":\"" + std::string(recv_fp)
        + "\",\"goldDelta\":" + std::to_string(gold_delta) + '}';
}

std::string TransactPendingKey(
    uint32_t transaction_type,
    std::string_view give_fp,
    std::string_view recv_fp,
    int64_t gold_delta)
{
    return "merchant_transact|type=" + std::to_string(transaction_type) + "|give=" + std::string(give_fp)
        + "|recv=" + std::string(recv_fp) + "|gold=" + std::to_string(gold_delta);
}

std::string MoveMatchKey(uint32_t item_id, std::string_view dest_bag_key, uint32_t dest_slot, uint32_t quantity)
{
    return "{\"operation\":\"move_item\",\"itemId\":" + std::to_string(item_id) + ",\"destBagKey\":\""
        + std::string(dest_bag_key) + "\",\"destSlotIndex\":" + std::to_string(dest_slot) + ",\"quantity\":"
        + std::to_string(quantity) + '}';
}

std::string MovePendingKey(uint32_t item_id, std::string_view dest_bag_key, uint32_t dest_slot, uint32_t quantity)
{
    return "move_item|item=" + std::to_string(item_id) + "|bag=" + std::string(dest_bag_key)
        + "|slot=" + std::to_string(dest_slot) + "|qty=" + std::to_string(quantity);
}

std::string UseMatchKey(uint32_t item_id)
{
    return "{\"operation\":\"use_item\",\"itemId\":" + std::to_string(item_id) + '}';
}

std::string UsePendingKey(uint32_t item_id)
{
    return "use_item|item=" + std::to_string(item_id);
}

std::string IdentifyMatchKey(uint32_t item_id, uint32_t kit_id)
{
    return "{\"operation\":\"identify_item\",\"itemId\":" + std::to_string(item_id) + ",\"kitId\":"
        + std::to_string(kit_id) + '}';
}

std::string IdentifyPendingKey(uint32_t item_id, uint32_t kit_id)
{
    return "identify_item|item=" + std::to_string(item_id) + "|kit=" + std::to_string(kit_id);
}

std::string MatchTokenFromKey(std::string_view match_key_json)
{
    std::string out;
    out.reserve(match_key_json.size());
    for (const char ch : match_key_json) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
            out.push_back(ch);
        }
        else {
            out.push_back('_');
        }
    }
    return out;
}

bool HasNonZero(std::optional<uint32_t> value)
{
    return value.has_value() && *value != 0;
}

bool IsMoveDestinationChangeKind(std::string_view change_kind)
{
    return change_kind == "slot_gained" || change_kind == "quantity_changed" || change_kind == "slot_changed";
}

} // namespace

std::optional<std::string> BagKeyForCtoSBagIndex(uint32_t ctos_bag_index)
{
    switch (ctos_bag_index) {
        case 0:
            return std::string("backpack");
        case 1:
            return std::string("belt_pouch");
        case 2:
            return std::string("bag1");
        case 3:
            return std::string("bag2");
        case 4:
            return std::string("equipment_pack");
        case 6:
            return std::string("unclaimed_items");
        case 21:
            return std::string("equipped_items");
        default:
            return std::nullopt;
    }
}

std::optional<std::string> BagKeyForBagIndex(uint32_t bag_index)
{
    return BagKeyForCtoSBagIndex(bag_index);
}

bool IsCharacterInventoryBagKey(std::string_view bag_key)
{
    return bag_key == "backpack" || bag_key == "belt_pouch" || bag_key == "bag1" || bag_key == "bag2"
        || bag_key == "equipment_pack" || bag_key == "unclaimed_items" || bag_key == "equipped_items";
}

ItemCorrelationEvidenceClass ClassifyInventoryObservationKind(std::string_view kind)
{
    if (kind == "salvage_item_request") {
        return ItemCorrelationEvidenceClass::SalvageIntent;
    }
    if (kind == "salvage_session_start") {
        return ItemCorrelationEvidenceClass::SalvageStart;
    }
    if (kind == "salvage_session_success") {
        return ItemCorrelationEvidenceClass::SalvageSuccess;
    }
    if (kind == "salvage_session_cancel") {
        return ItemCorrelationEvidenceClass::SalvageCancel;
    }
    if (kind == "salvage_session_done" || kind == "salvage_session_item_kept") {
        return ItemCorrelationEvidenceClass::SalvageDone;
    }
    if (kind == "send_merchant_request_quote") {
        return ItemCorrelationEvidenceClass::MerchantQuoteRequest;
    }
    if (kind == "vendor_quote") {
        return ItemCorrelationEvidenceClass::MerchantQuoteResponse;
    }
    if (kind == "send_merchant_transact") {
        return ItemCorrelationEvidenceClass::MerchantTransactIntent;
    }
    if (kind == "vendor_trans_complete") {
        return ItemCorrelationEvidenceClass::MerchantTransactComplete;
    }
    if (kind == "send_move_item") {
        return ItemCorrelationEvidenceClass::MoveIntent;
    }
    if (kind == "send_use_item") {
        return ItemCorrelationEvidenceClass::UseIntent;
    }
    if (kind == "identify_item_request") {
        return ItemCorrelationEvidenceClass::IdentifyIntent;
    }
    if (kind == "item_updated") {
        return ItemCorrelationEvidenceClass::IdentifyOutcome;
    }
    if (kind == "ground_item_agent_remove" || kind == "ground_item_agent_add") {
        return ItemCorrelationEvidenceClass::GroundItemRemove;
    }
    return ItemCorrelationEvidenceClass::Unknown;
}

void ItemCorrelationCorrelator::SetTimeout(std::chrono::milliseconds timeout)
{
    timeout_ = timeout;
}

void ItemCorrelationCorrelator::SetPendingCap(size_t cap)
{
    pending_cap_ = cap == 0 ? 1 : cap;
}

std::string ItemCorrelationCorrelator::NextRecordId(
    std::string_view capture_session_id,
    std::string_view operation,
    std::string_view match_token,
    std::string_view correlation_kind)
{
    ++resolver_seq_;
    return std::string(capture_session_id) + "|corr|" + std::string(operation) + '|'
        + std::string(match_token) + '|' + std::string(correlation_kind) + '|'
        + std::to_string(resolver_seq_);
}

void ItemCorrelationCorrelator::ReserveEvidence(const std::vector<std::string>& ids)
{
    for (const auto& id : ids) {
        if (!id.empty()) {
            reserved_evidence_.insert(id);
            NoteSeenEvidence(id);
        }
    }
}

void ItemCorrelationCorrelator::ReleaseEvidence(const std::vector<std::string>& ids)
{
    for (const auto& id : ids) {
        reserved_evidence_.erase(id);
    }
}

void ItemCorrelationCorrelator::NoteSeenEvidence(std::string_view record_id)
{
    if (record_id.empty()) {
        return;
    }
    const auto key = std::string(record_id);
    if (seen_evidence_.contains(key)) {
        return;
    }
    while (seen_evidence_.size() >= kItemCorrelationSeenEvidenceCap && !seen_evidence_order_.empty()) {
        seen_evidence_.erase(seen_evidence_order_.front());
        seen_evidence_order_.pop_front();
    }
    seen_evidence_.insert(key);
    seen_evidence_order_.push_back(key);
}

void ItemCorrelationCorrelator::RegisterOpen(ItemCorrelationEnqueueAction action, std::string frozen_payload)
{
    OpenResolution open;
    open.event = action.event;
    open.reserved_evidence_ids = action.reserved_evidence_ids;
    open.account_uuid = action.account_uuid;
    open.character_uuid = action.character_uuid;
    open.phase = ItemCorrelationResolutionPhase::Reserved;
    open.cleanup_emitted = action.kind == ItemCorrelationActionKind::UnpairedCleanup;
    open.frozen_payload_json = std::move(frozen_payload);
    ReserveEvidence(open.reserved_evidence_ids);
    open_[action.event.record_id] = std::move(open);
}

ItemCorrelationEnqueueAction ItemCorrelationCorrelator::MakeAction(
    ItemCorrelationActionKind kind,
    OwnedItemCorrelationEvent event,
    std::vector<std::string> reserved,
    std::string_view account_uuid,
    std::string_view character_uuid)
{
    ItemCorrelationEnqueueAction action;
    action.kind = kind;
    action.event = std::move(event);
    action.reserved_evidence_ids = std::move(reserved);
    action.account_uuid.assign(account_uuid);
    action.character_uuid.assign(character_uuid);
    RegisterOpen(action, BuildItemCorrelationPayloadJson(action.event));
    return action;
}

OwnedItemCorrelationEvent ItemCorrelationCorrelator::MakeEvent(
    std::string_view correlation_kind,
    std::string_view operation,
    std::string_view status,
    std::string_view reason,
    std::string_view match_key_json,
    std::string_view pending_key,
    const PendingSlot& scope,
    std::vector<std::string> intent_ids,
    std::vector<std::string> outcome_ids,
    std::vector<std::string> supporting_ids,
    std::vector<std::string> consumed_keys,
    std::string_view observed_at)
{
    OwnedItemCorrelationEvent ev;
    ev.record_id = NextRecordId(
        scope.capture_session_id, operation, MatchTokenFromKey(match_key_json), correlation_kind);
    ev.observed_at = std::string(observed_at);
    ev.correlation_kind = std::string(correlation_kind);
    ev.operation = std::string(operation);
    ev.status = std::string(status);
    ev.reason = std::string(reason);
    ev.match_key_json = std::string(match_key_json);
    ev.capture_session_id = scope.capture_session_id;
    ev.session_generation = scope.session_generation;
    ev.map_epoch = scope.map_epoch;
    ev.map_id = scope.map_id;
    ev.intent_record_ids = std::move(intent_ids);
    ev.outcome_record_ids = std::move(outcome_ids);
    ev.supporting_record_ids = std::move(supporting_ids);
    ev.consumed_pending_keys = std::move(consumed_keys);
    if (ev.consumed_pending_keys.empty() && !pending_key.empty()) {
        ev.consumed_pending_keys.push_back(std::string(pending_key));
    }
    return ev;
}

bool ItemCorrelationCorrelator::SameScope(
    const PendingSlot& slot,
    const ItemCorrelationEvidenceInput& evidence) const
{
    return slot.account_uuid == evidence.account_uuid && slot.character_uuid == evidence.character_uuid
        && slot.capture_session_id == evidence.capture_session_id && slot.map_epoch == evidence.map_epoch;
}

bool ItemCorrelationCorrelator::IsExpired(
    const PendingSlot& slot,
    std::chrono::steady_clock::time_point now) const
{
    return now - slot.created_at >= timeout_;
}

std::chrono::steady_clock::time_point ItemCorrelationCorrelator::EvidenceSteady(
    const ItemCorrelationEvidenceInput& evidence,
    std::chrono::steady_clock::time_point now) const
{
    return evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
}

bool ItemCorrelationCorrelator::WithinPairWindow(
    std::chrono::steady_clock::time_point a,
    std::chrono::steady_clock::time_point b) const
{
    const auto delta = a > b ? a - b : b - a;
    return delta < timeout_;
}

bool ItemCorrelationCorrelator::PendingMatchable(
    const PendingSlot& slot,
    const ItemCorrelationEvidenceInput& evidence,
    std::chrono::steady_clock::time_point now) const
{
    return SameScope(slot, evidence) && !IsExpired(slot, now)
        && WithinPairWindow(slot.created_at, EvidenceSteady(evidence, now));
}

const char* ItemCorrelationCorrelator::UnpairedKindForPending(const PendingSlot& slot) const
{
    if (slot.kind == PendingKind::SalvageBound) {
        return kItemCorrelationKindUnpairedIntent;
    }
    if (slot.intent_record_id.empty()) {
        return kItemCorrelationKindUnpairedOutcome;
    }
    return kItemCorrelationKindUnpairedIntent;
}

std::vector<size_t> ItemCorrelationCorrelator::FindSalvageIntents(
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t item_id,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == PendingKind::SalvageIntent && PendingMatchable(slot, evidence, now)
            && slot.item_id == item_id) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<size_t> ItemCorrelationCorrelator::FindSalvageStarts(
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t item_id,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == PendingKind::SalvageStart && PendingMatchable(slot, evidence, now)
            && slot.item_id == item_id) {
            out.push_back(i);
        }
    }
    return out;
}

bool ItemCorrelationCorrelator::SalvageIdentifiersCompatible(
    const PendingSlot& slot,
    const ItemCorrelationEvidenceInput& evidence) const
{
    if (HasNonZero(evidence.item_id) && HasNonZero(slot.item_id) && *evidence.item_id != *slot.item_id) {
        return false;
    }
    if (HasNonZero(evidence.salvage_session_id) && HasNonZero(slot.salvage_session_id)
        && *evidence.salvage_session_id != *slot.salvage_session_id) {
        return false;
    }
    return true;
}

std::vector<size_t> ItemCorrelationCorrelator::FindSalvageBoundsByItem(
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t item_id,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == PendingKind::SalvageBound && PendingMatchable(slot, evidence, now)
            && slot.item_id == item_id && SalvageIdentifiersCompatible(slot, evidence)) {
            out.push_back(i);
        }
    }
    return out;
}

std::optional<size_t> ItemCorrelationCorrelator::FindSalvageBoundBySession(
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t session_id,
    std::chrono::steady_clock::time_point now) const
{
    if (session_id == 0) {
        return std::nullopt;
    }
    std::optional<size_t> found;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == PendingKind::SalvageBound && PendingMatchable(slot, evidence, now)
            && slot.salvage_session_id == session_id && SalvageIdentifiersCompatible(slot, evidence)) {
            if (found) {
                return std::nullopt;
            }
            found = i;
        }
    }
    return found;
}

std::vector<size_t> ItemCorrelationCorrelator::FindAllSalvageBoundsInScope(
    const ItemCorrelationEvidenceInput& evidence,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == PendingKind::SalvageBound && PendingMatchable(slot, evidence, now)
            && SalvageIdentifiersCompatible(slot, evidence)) {
            out.push_back(i);
        }
    }
    return out;
}

std::optional<size_t> ItemCorrelationCorrelator::FindUniqueSalvageBoundWithoutOpenSibling(
    const ItemCorrelationEvidenceInput& evidence,
    std::chrono::steady_clock::time_point now) const
{
    const auto bounds = FindAllSalvageBoundsInScope(evidence, now);
    if (bounds.size() != 1) {
        return std::nullopt;
    }
    const auto bound_idx = bounds.front();
    for (size_t i = 0; i < pending_.size(); ++i) {
        if (i == bound_idx) {
            continue;
        }
        const auto& slot = pending_[i];
        if (!PendingMatchable(slot, evidence, now)) {
            continue;
        }
        if (slot.kind == PendingKind::SalvageIntent || slot.kind == PendingKind::SalvageStart
            || slot.kind == PendingKind::SalvageBound) {
            return std::nullopt;
        }
    }
    return bound_idx;
}

std::vector<size_t> ItemCorrelationCorrelator::FindQuoteIntentsForItem(
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t item_id,
    std::optional<uint32_t> quote_type,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind != PendingKind::QuoteIntent || !PendingMatchable(slot, evidence, now)
            || slot.item_id != item_id) {
            continue;
        }
        if (!quote_type.has_value() || !slot.quote_type_known || slot.quote_type == quote_type) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<size_t> ItemCorrelationCorrelator::FindQuoteOutcomesForItem(
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t item_id,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == PendingKind::QuoteOutcome && PendingMatchable(slot, evidence, now)
            && slot.item_id == item_id) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<size_t> ItemCorrelationCorrelator::FindTransactIntents(
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t transaction_type,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == PendingKind::TransactIntent && PendingMatchable(slot, evidence, now)
            && slot.transaction_type == transaction_type) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<size_t> ItemCorrelationCorrelator::FindTransactOutcomes(
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t transaction_type,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == PendingKind::TransactOutcome && PendingMatchable(slot, evidence, now)
            && slot.transaction_type == transaction_type) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<size_t> ItemCorrelationCorrelator::FindMoveByKey(
    PendingKind kind,
    const ItemCorrelationEvidenceInput& evidence,
    std::string_view dest_bag_key,
    uint32_t dest_slot,
    uint32_t item_id,
    uint32_t quantity,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind != kind || !PendingMatchable(slot, evidence, now)) {
            continue;
        }
        if (slot.dest_bag_key == dest_bag_key && slot.dest_slot_index == dest_slot && slot.item_id == item_id
            && slot.quantity == quantity) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<size_t> ItemCorrelationCorrelator::FindUseByItem(
    PendingKind kind,
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t item_id,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind == kind && PendingMatchable(slot, evidence, now) && slot.item_id == item_id) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<size_t> ItemCorrelationCorrelator::FindIdentifyByItem(
    PendingKind kind,
    const ItemCorrelationEvidenceInput& evidence,
    uint32_t item_id,
    std::optional<uint32_t> kit_id,
    bool require_kit,
    std::chrono::steady_clock::time_point now) const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < pending_.size(); ++i) {
        const auto& slot = pending_[i];
        if (slot.kind != kind || !PendingMatchable(slot, evidence, now) || slot.item_id != item_id) {
            continue;
        }
        if (require_kit) {
            if (!kit_id.has_value() || slot.kit_id != kit_id) {
                continue;
            }
        }
        out.push_back(i);
    }
    return out;
}

ItemCorrelationEnqueueAction ItemCorrelationCorrelator::CloseIndices(
    const std::vector<size_t>& indices,
    std::string_view correlation_kind,
    std::string_view status,
    std::string_view reason,
    std::string_view observed_at,
    std::vector<std::string> extra_intent_ids,
    std::vector<std::string> extra_outcome_ids,
    std::vector<std::string> extra_supporting_ids)
{
    std::vector<size_t> sorted = indices;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

    auto operation_for = [](PendingKind kind) -> const char* {
        switch (kind) {
            case PendingKind::SalvageIntent:
            case PendingKind::SalvageStart:
            case PendingKind::SalvageBound:
                return kItemCorrelationOpSalvage;
            case PendingKind::QuoteIntent:
            case PendingKind::QuoteOutcome:
                return kItemCorrelationOpMerchantQuote;
            case PendingKind::TransactIntent:
            case PendingKind::TransactOutcome:
                return kItemCorrelationOpMerchantTransact;
            case PendingKind::MoveIntent:
            case PendingKind::MoveOutcome:
                return kItemCorrelationOpMoveItem;
            case PendingKind::UseIntent:
            case PendingKind::UseOutcome:
                return kItemCorrelationOpUseItem;
            case PendingKind::IdentifyIntent:
            case PendingKind::IdentifyOutcome:
                return kItemCorrelationOpIdentifyItem;
        }
        return kItemCorrelationOpSalvage;
    };

    PendingSlot scope;
    std::vector<std::string> intent_ids = std::move(extra_intent_ids);
    std::vector<std::string> outcome_ids = std::move(extra_outcome_ids);
    std::vector<std::string> supporting = std::move(extra_supporting_ids);
    std::vector<std::string> consumed;
    std::string operation = kItemCorrelationOpSalvage;
    std::string match_key = "{}";
    std::string pending_key;

    if (!sorted.empty()) {
        scope = pending_[sorted.front()];
        operation = operation_for(scope.kind);
        match_key = scope.match_key_json;
        pending_key = scope.pending_key;
    }

    for (const auto index : sorted) {
        const auto& slot = pending_[index];
        if (!slot.intent_record_id.empty()) {
            intent_ids.push_back(slot.intent_record_id);
        }
        if (!slot.outcome_record_id.empty()) {
            outcome_ids.push_back(slot.outcome_record_id);
        }
        supporting.insert(
            supporting.end(), slot.supporting_record_ids.begin(), slot.supporting_record_ids.end());
        consumed.push_back(slot.pending_key);
        if (match_key == "{}" && !slot.match_key_json.empty()) {
            match_key = slot.match_key_json;
            pending_key = slot.pending_key;
            operation = operation_for(slot.kind);
            scope = slot;
        }
    }

    for (auto it = sorted.rbegin(); it != sorted.rend(); ++it) {
        pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(*it));
    }

    std::vector<std::string> reserved = intent_ids;
    reserved.insert(reserved.end(), outcome_ids.begin(), outcome_ids.end());
    reserved.insert(reserved.end(), supporting.begin(), supporting.end());

    auto event = MakeEvent(
        correlation_kind,
        operation,
        status,
        reason,
        match_key,
        pending_key,
        scope,
        std::move(intent_ids),
        std::move(outcome_ids),
        std::move(supporting),
        std::move(consumed),
        observed_at.empty() ? scope.first_observed_at : std::string(observed_at));
    return MakeAction(
        ItemCorrelationActionKind::Primary,
        std::move(event),
        std::move(reserved),
        scope.account_uuid,
        scope.character_uuid);
}

std::vector<ItemCorrelationEnqueueAction> ItemCorrelationCorrelator::EnsureCap(
    std::chrono::steady_clock::time_point now)
{
    std::vector<ItemCorrelationEnqueueAction> out;
    while (pending_.size() >= pending_cap_ && !pending_.empty()) {
        out.push_back(CloseIndices(
            {0},
            UnpairedKindForPending(pending_[0]),
            kItemCorrelationStatusOverflowFlushed,
            kItemCorrelationReasonOverflow,
            pending_[0].first_observed_at,
            {},
            {},
            {}));
        (void)now;
    }
    return out;
}

std::vector<ItemCorrelationEnqueueAction> ItemCorrelationCorrelator::OnEvidence(
    const ItemCorrelationEvidenceInput& evidence,
    std::chrono::steady_clock::time_point now)
{
    std::vector<ItemCorrelationEnqueueAction> out;
    if (evidence.record_id.empty() || IsEvidenceReserved(evidence.record_id)
        || IsEvidenceSeen(evidence.record_id)) {
        return out;
    }

    auto timed = SweepTimeouts(now);
    out.insert(out.end(), timed.begin(), timed.end());

    auto push_cap = [&]() {
        auto capped = EnsureCap(now);
        out.insert(out.end(), capped.begin(), capped.end());
    };

    switch (evidence.evidence_class) {
        case ItemCorrelationEvidenceClass::SalvageIntent: {
            if (!HasNonZero(evidence.item_id)) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            auto starts = FindSalvageStarts(evidence, *evidence.item_id, now);
            if (starts.size() >= 2) {
                out.push_back(CloseIndices(
                    starts,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            if (starts.size() == 1) {
                auto& slot = pending_[starts.front()];
                slot.kind = PendingKind::SalvageBound;
                slot.intent_record_id = evidence.record_id;
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::SalvageIntent;
            slot.pending_key = SalvagePendingKey(*evidence.item_id);
            slot.match_key_json = SalvageMatchKey(*evidence.item_id);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.intent_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::SalvageStart: {
            NoteSeenEvidence(evidence.record_id);
            if (HasNonZero(evidence.item_id)) {
                auto bounds = FindSalvageBoundsByItem(evidence, *evidence.item_id, now);
                if (!bounds.empty()) {
                    out.push_back(CloseIndices(
                        bounds,
                        kItemCorrelationKindAmbiguous,
                        kItemCorrelationStatusResolved,
                        kItemCorrelationReasonAmbiguousCandidates,
                        evidence.observed_at,
                        {},
                        {evidence.record_id},
                        {}));
                    break;
                }
                auto intents = FindSalvageIntents(evidence, *evidence.item_id, now);
                if (intents.size() >= 2) {
                    out.push_back(CloseIndices(
                        intents,
                        kItemCorrelationKindAmbiguous,
                        kItemCorrelationStatusResolved,
                        kItemCorrelationReasonAmbiguousCandidates,
                        evidence.observed_at,
                        {},
                        {evidence.record_id},
                        {}));
                    break;
                }
                if (intents.size() == 1) {
                    auto& slot = pending_[intents.front()];
                    slot.kind = PendingKind::SalvageBound;
                    slot.outcome_record_id = evidence.record_id;
                    if (HasNonZero(evidence.salvage_session_id)) {
                        slot.salvage_session_id = evidence.salvage_session_id;
                    }
                    break;
                }
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::SalvageStart;
            const auto item = HasNonZero(evidence.item_id) ? *evidence.item_id : 0;
            slot.pending_key = SalvagePendingKey(item);
            slot.match_key_json = SalvageMatchKey(item);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            if (HasNonZero(evidence.item_id)) {
                slot.item_id = evidence.item_id;
            }
            if (HasNonZero(evidence.salvage_session_id)) {
                slot.salvage_session_id = evidence.salvage_session_id;
            }
            slot.outcome_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::SalvageSuccess:
        case ItemCorrelationEvidenceClass::SalvageCancel: {
            NoteSeenEvidence(evidence.record_id);
            std::optional<size_t> idx;
            if (HasNonZero(evidence.salvage_session_id)) {
                idx = FindSalvageBoundBySession(evidence, *evidence.salvage_session_id, now);
            }
            if (!idx && HasNonZero(evidence.item_id)) {
                auto by_item = FindSalvageBoundsByItem(evidence, *evidence.item_id, now);
                if (by_item.size() == 1) {
                    idx = by_item.front();
                }
            }
            if (!idx) {
                idx = FindUniqueSalvageBoundWithoutOpenSibling(evidence, now);
            }
            if (!idx) {
                push_cap();
                PendingSlot slot;
                slot.kind = PendingKind::SalvageStart;
                const auto item = HasNonZero(evidence.item_id) ? *evidence.item_id : 0;
                slot.pending_key = SalvagePendingKey(item);
                slot.match_key_json = SalvageMatchKey(item);
                slot.account_uuid = evidence.account_uuid;
                slot.character_uuid = evidence.character_uuid;
                slot.capture_session_id = evidence.capture_session_id;
                slot.session_generation = evidence.session_generation;
                slot.map_epoch = evidence.map_epoch;
                slot.map_id = evidence.map_id;
                if (HasNonZero(evidence.item_id)) {
                    slot.item_id = evidence.item_id;
                }
                if (HasNonZero(evidence.salvage_session_id)) {
                    slot.salvage_session_id = evidence.salvage_session_id;
                }
                slot.outcome_record_id = evidence.record_id;
                slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
                slot.first_observed_at = evidence.observed_at;
                pending_.push_back(std::move(slot));
                break;
            }
            const auto reason = evidence.evidence_class == ItemCorrelationEvidenceClass::SalvageCancel
                ? kItemCorrelationReasonProvenAbort
                : kItemCorrelationReasonUniqueMatch;
            out.push_back(CloseIndices(
                {*idx},
                kItemCorrelationKindPaired,
                kItemCorrelationStatusResolved,
                reason,
                evidence.observed_at,
                {},
                {},
                {evidence.record_id}));
            break;
        }
        case ItemCorrelationEvidenceClass::SalvageDone: {
            NoteSeenEvidence(evidence.record_id);
            std::optional<size_t> idx;
            if (HasNonZero(evidence.salvage_session_id)) {
                idx = FindSalvageBoundBySession(evidence, *evidence.salvage_session_id, now);
            }
            if (!idx && HasNonZero(evidence.item_id)) {
                auto by_item = FindSalvageBoundsByItem(evidence, *evidence.item_id, now);
                if (by_item.size() == 1) {
                    idx = by_item.front();
                }
            }
            if (!idx) {
                idx = FindUniqueSalvageBoundWithoutOpenSibling(evidence, now);
            }
            if (!idx) {
                break;
            }
            auto& slot = pending_[*idx];
            slot.supporting_done_seen = true;
            slot.supporting_record_ids.push_back(evidence.record_id);
            break;
        }
        case ItemCorrelationEvidenceClass::MerchantQuoteRequest: {
            if (!HasNonZero(evidence.item_id)) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            const std::optional<uint32_t> quote_type = evidence.quote_type;
            auto outcomes = FindQuoteOutcomesForItem(evidence, *evidence.item_id, now);
            if (outcomes.size() >= 2) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            if (outcomes.size() == 1) {
                auto& slot = pending_[outcomes.front()];
                if (slot.quote_type_known && quote_type.has_value() && slot.quote_type != quote_type) {
                    out.push_back(CloseIndices(
                        outcomes,
                        kItemCorrelationKindAmbiguous,
                        kItemCorrelationStatusResolved,
                        kItemCorrelationReasonAmbiguousCandidates,
                        evidence.observed_at,
                        {evidence.record_id},
                        {},
                        {}));
                    break;
                }
                if (quote_type.has_value()) {
                    slot.quote_type = quote_type;
                    slot.quote_type_known = true;
                    slot.pending_key = QuotePendingKey(*evidence.item_id, quote_type);
                    slot.match_key_json = QuoteMatchKey(*evidence.item_id, quote_type);
                }
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::QuoteIntent;
            slot.pending_key = QuotePendingKey(*evidence.item_id, quote_type);
            slot.match_key_json = QuoteMatchKey(*evidence.item_id, quote_type);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.quote_type = quote_type;
            slot.quote_type_known = quote_type.has_value();
            slot.intent_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::MerchantQuoteResponse: {
            if (!HasNonZero(evidence.item_id)) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            const std::optional<uint32_t> quote_type = evidence.quote_type;
            auto intents = FindQuoteIntentsForItem(evidence, *evidence.item_id, quote_type, now);
            if (intents.size() >= 2) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            if (intents.size() == 1) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::QuoteOutcome;
            slot.pending_key = QuotePendingKey(*evidence.item_id, quote_type);
            slot.match_key_json = QuoteMatchKey(*evidence.item_id, quote_type);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.quote_type = quote_type;
            slot.quote_type_known = quote_type.has_value();
            slot.outcome_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::MerchantTransactIntent: {
            if (!evidence.transaction_type.has_value()) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            auto outcomes = FindTransactOutcomes(evidence, *evidence.transaction_type, now);
            if (outcomes.size() >= 2) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            if (outcomes.size() == 1) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::TransactIntent;
            slot.pending_key = TransactPendingKey(
                *evidence.transaction_type,
                evidence.give_item_fingerprint,
                evidence.recv_item_fingerprint,
                evidence.gold_delta);
            slot.match_key_json = TransactMatchKey(
                *evidence.transaction_type,
                evidence.give_item_fingerprint,
                evidence.recv_item_fingerprint,
                evidence.gold_delta);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.transaction_type = evidence.transaction_type;
            slot.give_item_fingerprint = evidence.give_item_fingerprint;
            slot.recv_item_fingerprint = evidence.recv_item_fingerprint;
            slot.gold_delta = evidence.gold_delta;
            slot.intent_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::MerchantTransactComplete: {
            if (!evidence.transaction_type.has_value()) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            auto intents = FindTransactIntents(evidence, *evidence.transaction_type, now);
            if (intents.size() >= 2) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            if (intents.size() == 1) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::TransactOutcome;
            slot.pending_key = TransactPendingKey(
                *evidence.transaction_type,
                evidence.give_item_fingerprint,
                evidence.recv_item_fingerprint,
                evidence.gold_delta);
            slot.match_key_json = TransactMatchKey(
                *evidence.transaction_type,
                evidence.give_item_fingerprint,
                evidence.recv_item_fingerprint,
                evidence.gold_delta);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.transaction_type = evidence.transaction_type;
            slot.outcome_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::MoveIntent: {
            if (!HasNonZero(evidence.item_id) || !evidence.bag_index.has_value() || !evidence.slot_id.has_value()
                || !evidence.quantity.has_value()) {
                return out;
            }
            const auto dest_bag = BagKeyForCtoSBagIndex(*evidence.bag_index);
            if (!dest_bag) {
                NoteSeenEvidence(evidence.record_id);
                push_cap();
                PendingSlot slot;
                slot.kind = PendingKind::MoveIntent;
                slot.pending_key = "move_item|unmapped|" + evidence.record_id;
                slot.match_key_json = "{\"operation\":\"move_item\",\"unmappedBagIndex\":"
                    + std::to_string(*evidence.bag_index) + '}';
                slot.account_uuid = evidence.account_uuid;
                slot.character_uuid = evidence.character_uuid;
                slot.capture_session_id = evidence.capture_session_id;
                slot.session_generation = evidence.session_generation;
                slot.map_epoch = evidence.map_epoch;
                slot.map_id = evidence.map_id;
                slot.item_id = evidence.item_id;
                slot.intent_record_id = evidence.record_id;
                slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
                slot.first_observed_at = evidence.observed_at;
                pending_.push_back(std::move(slot));
                out.push_back(CloseIndices(
                    {pending_.size() - 1},
                    kItemCorrelationKindUnpairedIntent,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonNoOutcome,
                    evidence.observed_at,
                    {},
                    {},
                    {}));
                break;
            }
            NoteSeenEvidence(evidence.record_id);
            const auto item_id = *evidence.item_id;
            const auto dest_slot = *evidence.slot_id;
            const auto quantity = *evidence.quantity;
            auto outcomes =
                FindMoveByKey(PendingKind::MoveOutcome, evidence, *dest_bag, dest_slot, item_id, quantity, now);
            if (outcomes.size() >= 2) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            if (outcomes.size() == 1) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::MoveIntent;
            slot.pending_key = MovePendingKey(item_id, *dest_bag, dest_slot, quantity);
            slot.match_key_json = MoveMatchKey(item_id, *dest_bag, dest_slot, quantity);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.dest_bag_key = *dest_bag;
            slot.dest_slot_index = dest_slot;
            slot.quantity = quantity;
            slot.intent_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::MoveOutcome: {
            if (!HasNonZero(evidence.item_id) || evidence.bag_key.empty() || !evidence.slot_index.has_value()
                || !evidence.quantity.has_value() || !IsCharacterInventoryBagKey(evidence.bag_key)) {
                return out;
            }
            if (!IsMoveDestinationChangeKind(evidence.change_kind)) {
                NoteSeenEvidence(evidence.record_id);
                if (evidence.change_kind == "slot_lost") {
                    std::vector<size_t> support;
                    for (size_t i = 0; i < pending_.size(); ++i) {
                        const auto& slot = pending_[i];
                        if (slot.kind == PendingKind::MoveIntent && PendingMatchable(slot, evidence, now)
                            && slot.item_id == evidence.item_id) {
                            support.push_back(i);
                        }
                    }
                    if (support.size() == 1) {
                        pending_[support.front()].supporting_record_ids.push_back(evidence.record_id);
                    }
                }
                break;
            }
            NoteSeenEvidence(evidence.record_id);
            const auto item_id = *evidence.item_id;
            const auto dest_slot = *evidence.slot_index;
            const auto quantity = *evidence.quantity;
            auto intents = FindMoveByKey(
                PendingKind::MoveIntent, evidence, evidence.bag_key, dest_slot, item_id, quantity, now);
            if (intents.size() >= 2) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            if (intents.size() == 1) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::MoveOutcome;
            slot.pending_key = MovePendingKey(item_id, evidence.bag_key, dest_slot, quantity);
            slot.match_key_json = MoveMatchKey(item_id, evidence.bag_key, dest_slot, quantity);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.dest_bag_key = evidence.bag_key;
            slot.dest_slot_index = dest_slot;
            slot.quantity = quantity;
            slot.outcome_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::UseIntent: {
            if (!HasNonZero(evidence.item_id)) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            auto outcomes = FindUseByItem(PendingKind::UseOutcome, evidence, *evidence.item_id, now);
            if (outcomes.size() >= 2) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            if (outcomes.size() == 1) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::UseIntent;
            slot.pending_key = UsePendingKey(*evidence.item_id);
            slot.match_key_json = UseMatchKey(*evidence.item_id);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.intent_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::UseOutcome: {
            if (!HasNonZero(evidence.item_id)) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            auto intents = FindUseByItem(PendingKind::UseIntent, evidence, *evidence.item_id, now);
            if (intents.size() >= 2) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            if (intents.size() == 1) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::UseOutcome;
            slot.pending_key = UsePendingKey(*evidence.item_id);
            slot.match_key_json = UseMatchKey(*evidence.item_id);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.outcome_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::IdentifyIntent: {
            if (!HasNonZero(evidence.item_id)) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            const uint32_t kit_id = evidence.kit_id.value_or(0);
            auto outcomes =
                FindIdentifyByItem(PendingKind::IdentifyOutcome, evidence, *evidence.item_id, std::nullopt, false, now);
            for (const auto index : outcomes) {
                pending_[index].kit_id = kit_id;
                pending_[index].pending_key = IdentifyPendingKey(*evidence.item_id, kit_id);
                pending_[index].match_key_json = IdentifyMatchKey(*evidence.item_id, kit_id);
            }
            if (outcomes.size() >= 2) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            if (outcomes.size() == 1) {
                out.push_back(CloseIndices(
                    outcomes,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {evidence.record_id},
                    {},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::IdentifyIntent;
            slot.pending_key = IdentifyPendingKey(*evidence.item_id, kit_id);
            slot.match_key_json = IdentifyMatchKey(*evidence.item_id, kit_id);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.kit_id = kit_id;
            slot.intent_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::IdentifyOutcome: {
            if (!HasNonZero(evidence.item_id)) {
                return out;
            }
            NoteSeenEvidence(evidence.record_id);
            auto intents =
                FindIdentifyByItem(PendingKind::IdentifyIntent, evidence, *evidence.item_id, std::nullopt, false, now);
            if (intents.size() >= 2) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindAmbiguous,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonAmbiguousCandidates,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            if (intents.size() == 1) {
                out.push_back(CloseIndices(
                    intents,
                    kItemCorrelationKindPaired,
                    kItemCorrelationStatusResolved,
                    kItemCorrelationReasonUniqueMatch,
                    evidence.observed_at,
                    {},
                    {evidence.record_id},
                    {}));
                break;
            }
            push_cap();
            PendingSlot slot;
            slot.kind = PendingKind::IdentifyOutcome;
            slot.pending_key = IdentifyPendingKey(*evidence.item_id, 0);
            slot.match_key_json = IdentifyMatchKey(*evidence.item_id, 0);
            slot.account_uuid = evidence.account_uuid;
            slot.character_uuid = evidence.character_uuid;
            slot.capture_session_id = evidence.capture_session_id;
            slot.session_generation = evidence.session_generation;
            slot.map_epoch = evidence.map_epoch;
            slot.map_id = evidence.map_id;
            slot.item_id = evidence.item_id;
            slot.kit_id = 0;
            slot.outcome_record_id = evidence.record_id;
            slot.created_at = evidence.observed_steady.time_since_epoch().count() != 0 ? evidence.observed_steady : now;
            slot.first_observed_at = evidence.observed_at;
            pending_.push_back(std::move(slot));
            break;
        }
        case ItemCorrelationEvidenceClass::GroundItemRemove:
            NoteSeenEvidence(evidence.record_id);
            break;
        case ItemCorrelationEvidenceClass::Unknown:
            break;
    }
    return out;
}

std::vector<ItemCorrelationEnqueueAction> ItemCorrelationCorrelator::SweepTimeouts(
    std::chrono::steady_clock::time_point now)
{
    std::vector<ItemCorrelationEnqueueAction> out;
    for (size_t i = 0; i < pending_.size();) {
        const auto& slot = pending_[i];
        if (!IsExpired(slot, now)) {
            ++i;
            continue;
        }
        const char* kind = UnpairedKindForPending(slot);
        const char* reason = kItemCorrelationReasonTimeout;
        if (slot.kind == PendingKind::SalvageBound && slot.supporting_done_seen) {
            reason = kItemCorrelationReasonDoneWithoutProvenCancel;
        }
        else if (slot.intent_record_id.empty()) {
            reason = kItemCorrelationReasonNoIntent;
        }
        else if (slot.kind != PendingKind::SalvageBound && slot.outcome_record_id.empty()) {
            reason = kItemCorrelationReasonNoOutcome;
        }
        else if (slot.kind == PendingKind::SalvageBound) {
            reason = kItemCorrelationReasonNoOutcome;
        }
        out.push_back(CloseIndices(
            {i}, kind, kItemCorrelationStatusTimedOut, reason, slot.first_observed_at, {}, {}, {}));
    }
    return out;
}

std::vector<ItemCorrelationEnqueueAction> ItemCorrelationCorrelator::FlushBoundary(
    ItemCorrelationFlushReason reason)
{
    std::vector<ItemCorrelationEnqueueAction> out;
    const char* reason_code = kItemCorrelationReasonIdentityBoundary;
    if (reason == ItemCorrelationFlushReason::MapEpoch) {
        reason_code = kItemCorrelationReasonLoadingBoundary;
    }
    while (!pending_.empty()) {
        out.push_back(CloseIndices(
            {0},
            UnpairedKindForPending(pending_[0]),
            kItemCorrelationStatusIdentityFlushed,
            reason_code,
            pending_[0].first_observed_at,
            {},
            {},
            {}));
    }
    return out;
}

bool ItemCorrelationCorrelator::NotifyPrimaryEnqueueResult(
    std::string_view record_id,
    bool accepted_or_duplicate)
{
    const auto key = std::string(record_id);
    const auto it = open_.find(key);
    if (it == open_.end()) {
        return false;
    }
    if (accepted_or_duplicate) {
        ReleaseEvidence(it->second.reserved_evidence_ids);
        it->second.phase = ItemCorrelationResolutionPhase::ClosedSuccess;
        open_.erase(it);
        return true;
    }
    it->second.phase = ItemCorrelationResolutionPhase::Retrying;
    return true;
}

std::optional<ItemCorrelationEnqueueAction> ItemCorrelationCorrelator::NotifyPrimaryEnqueueExhausted(
    std::string_view record_id)
{
    const auto key = std::string(record_id);
    const auto it = open_.find(key);
    if (it == open_.end()) {
        return std::nullopt;
    }
    if (it->second.cleanup_emitted) {
        ReleaseEvidence(it->second.reserved_evidence_ids);
        it->second.phase = ItemCorrelationResolutionPhase::ClosedFailedTerminal;
        open_.erase(it);
        return std::nullopt;
    }

    auto reserved = it->second.reserved_evidence_ids;
    const auto account = it->second.account_uuid;
    const auto character = it->second.character_uuid;
    OwnedItemCorrelationEvent cleanup = it->second.event;
    cleanup.correlation_kind = cleanup.intent_record_ids.empty() ? kItemCorrelationKindUnpairedOutcome
                                                                 : kItemCorrelationKindUnpairedIntent;
    cleanup.status = kItemCorrelationStatusEnqueueFailed;
    cleanup.reason = kItemCorrelationReasonWriterExhausted;
    cleanup.record_id = NextRecordId(
        cleanup.capture_session_id,
        cleanup.operation + "|cleanup",
        MatchTokenFromKey(cleanup.match_key_json),
        cleanup.correlation_kind);
    open_.erase(it);

    ItemCorrelationEnqueueAction action;
    action.kind = ItemCorrelationActionKind::UnpairedCleanup;
    action.event = std::move(cleanup);
    action.reserved_evidence_ids = std::move(reserved);
    action.account_uuid = account;
    action.character_uuid = character;
    RegisterOpen(action, BuildItemCorrelationPayloadJson(action.event));
    return action;
}

void ItemCorrelationCorrelator::NotifyCleanupEnqueueResult(
    std::string_view record_id,
    bool accepted_or_duplicate)
{
    const auto key = std::string(record_id);
    const auto it = open_.find(key);
    if (it == open_.end()) {
        return;
    }
    ReleaseEvidence(it->second.reserved_evidence_ids);
    it->second.phase = accepted_or_duplicate ? ItemCorrelationResolutionPhase::ClosedSuccess
                                             : ItemCorrelationResolutionPhase::ClosedFailedTerminal;
    open_.erase(it);
}

bool ItemCorrelationCorrelator::IsEvidenceReserved(std::string_view record_id) const
{
    return reserved_evidence_.contains(std::string(record_id));
}

bool ItemCorrelationCorrelator::IsEvidenceSeen(std::string_view record_id) const
{
    return seen_evidence_.contains(std::string(record_id));
}

ItemCorrelationResolutionPhase ItemCorrelationCorrelator::ResolutionPhase(std::string_view record_id) const
{
    const auto it = open_.find(std::string(record_id));
    if (it == open_.end()) {
        return ItemCorrelationResolutionPhase::None;
    }
    return it->second.phase;
}

size_t ItemCorrelationCorrelator::PendingCount() const
{
    return pending_.size();
}

size_t ItemCorrelationCorrelator::OpenResolutionCount() const
{
    return open_.size();
}

const OwnedItemCorrelationEvent* ItemCorrelationCorrelator::OpenEvent(std::string_view record_id) const
{
    const auto it = open_.find(std::string(record_id));
    if (it == open_.end()) {
        return nullptr;
    }
    return &it->second.event;
}

} // namespace QuestProgress::Archive
