#include "CharacterItemCorrelationBridge.h"

#include <Modules/CharacterArchiveService.h>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>

namespace QuestProgress::Archive {
namespace {

std::string_view SkipWs(std::string_view text)
{
    size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n')) {
        ++i;
    }
    return text.substr(i);
}

std::optional<size_t> FindKeyValueStart(std::string_view json, std::string_view key)
{
    const auto needle = std::string("\"") + std::string(key) + "\"";
    size_t pos = 0;
    while (pos < json.size()) {
        const auto found = json.find(needle, pos);
        if (found == std::string_view::npos) {
            return std::nullopt;
        }
        auto after = SkipWs(json.substr(found + needle.size()));
        if (!after.empty() && after.front() == ':') {
            after = SkipWs(after.substr(1));
            return json.size() - after.size();
        }
        pos = found + 1;
    }
    return std::nullopt;
}

std::optional<uint32_t> ParseU32Token(std::string_view text)
{
    text = SkipWs(text);
    if (text.empty() || !std::isdigit(static_cast<unsigned char>(text.front()))) {
        return std::nullopt;
    }
    uint64_t value = 0;
    size_t i = 0;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
        value = value * 10 + static_cast<uint64_t>(text[i] - '0');
        if (value > 0xffffffffu) {
            return std::nullopt;
        }
        ++i;
    }
    return static_cast<uint32_t>(value);
}

std::string JoinSortedIds(std::vector<uint32_t> ids)
{
    std::sort(ids.begin(), ids.end());
    std::ostringstream out;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i != 0) {
            out << ',';
        }
        out << ids[i];
    }
    return out.str();
}

void FillScopeFromObservation(ItemCorrelationEvidenceInput& in, const OwnedItemObservationEvent& ev)
{
    in.record_id = ev.event_id;
    in.observed_at = ev.observed_at;
    in.account_uuid = ev.account_uuid;
    in.character_uuid = ev.character_uuid;
    in.capture_session_id = ev.capture_session_id;
    in.session_generation = ev.session_generation;
    in.map_epoch = ev.map_epoch;
    in.map_id = ev.map_id;
}

} // namespace

std::optional<uint32_t> ExtractJsonU32Field(std::string_view json, std::string_view key)
{
    const auto start = FindKeyValueStart(json, key);
    if (!start) {
        return std::nullopt;
    }
    return ParseU32Token(json.substr(*start));
}

std::optional<bool> ExtractJsonBoolField(std::string_view json, std::string_view key)
{
    const auto start = FindKeyValueStart(json, key);
    if (!start) {
        return std::nullopt;
    }
    auto text = SkipWs(json.substr(*start));
    if (text.starts_with("true")) {
        return true;
    }
    if (text.starts_with("false")) {
        return false;
    }
    return std::nullopt;
}

std::string ExtractSortedItemIdFingerprint(std::string_view detail_json, std::string_view array_object_key)
{
    const auto obj_start = FindKeyValueStart(detail_json, array_object_key);
    if (!obj_start) {
        return {};
    }
    auto text = SkipWs(detail_json.substr(*obj_start));
    if (text.empty() || text.front() != '{') {
        return {};
    }
    const auto ids_start = FindKeyValueStart(text, "itemIds");
    if (!ids_start) {
        return {};
    }
    auto arr = SkipWs(text.substr(*ids_start));
    if (arr.empty() || arr.front() != '[') {
        return {};
    }
    arr.remove_prefix(1);
    std::vector<uint32_t> ids;
    while (true) {
        arr = SkipWs(arr);
        if (arr.empty() || arr.front() == ']') {
            break;
        }
        const auto value = ParseU32Token(arr);
        if (!value) {
            break;
        }
        ids.push_back(*value);
        while (!arr.empty() && std::isdigit(static_cast<unsigned char>(arr.front()))) {
            arr.remove_prefix(1);
        }
        arr = SkipWs(arr);
        if (!arr.empty() && arr.front() == ',') {
            arr.remove_prefix(1);
        }
    }
    return JoinSortedIds(std::move(ids));
}

std::optional<ItemCorrelationEvidenceInput> AdaptItemObservationEvidence(
    const OwnedItemObservationEvent& ev,
    std::chrono::steady_clock::time_point observed_steady)
{
    if (ev.event_id.empty() || ev.observed_at.empty()) {
        return std::nullopt;
    }
    const auto cls = ClassifyInventoryObservationKind(ev.observation_kind);
    if (cls == ItemCorrelationEvidenceClass::Unknown) {
        return std::nullopt;
    }

    ItemCorrelationEvidenceInput in;
    FillScopeFromObservation(in, ev);
    in.observed_steady = ev.observed_steady.time_since_epoch().count() != 0 ? ev.observed_steady : observed_steady;
    in.evidence_class = cls;

    const auto incomplete = ExtractJsonBoolField(ev.detail_json, "incomplete").value_or(false);
    const auto detail_item = ExtractJsonU32Field(ev.detail_json, "itemId");
    const auto detail_kit = ExtractJsonU32Field(ev.detail_json, "kitId");
    const auto detail_type = ExtractJsonU32Field(ev.detail_json, "type");
    const auto detail_tx = ExtractJsonU32Field(ev.detail_json, "transactionType");
    const auto detail_session = ExtractJsonU32Field(ev.detail_json, "salvageSessionId");

    switch (cls) {
        case ItemCorrelationEvidenceClass::SalvageIntent:
        case ItemCorrelationEvidenceClass::SalvageStart:
        case ItemCorrelationEvidenceClass::SalvageSuccess:
        case ItemCorrelationEvidenceClass::SalvageCancel:
        case ItemCorrelationEvidenceClass::SalvageDone: {
            if (ev.item_id != 0) {
                in.item_id = ev.item_id;
            }
            else if (detail_item && *detail_item != 0) {
                in.item_id = *detail_item;
            }
            if (detail_session && *detail_session != 0) {
                in.salvage_session_id = *detail_session;
            }
            if (detail_kit) {
                in.kit_id = *detail_kit;
            }
            break;
        }
        case ItemCorrelationEvidenceClass::MerchantQuoteRequest: {
            if (ev.item_id != 0) {
                in.item_id = ev.item_id;
            }
            else if (detail_item) {
                in.item_id = *detail_item;
            }
            if (incomplete) {
                in.quote_type = 0;
            }
            else if (detail_type) {
                in.quote_type = *detail_type;
            }
            else {
                in.quote_type = 0;
            }
            break;
        }
        case ItemCorrelationEvidenceClass::MerchantQuoteResponse: {
            if (ev.item_id != 0) {
                in.item_id = ev.item_id;
            }
            else if (detail_item) {
                in.item_id = *detail_item;
            }
            break;
        }
        case ItemCorrelationEvidenceClass::MerchantTransactIntent: {
            if (incomplete || !detail_type.has_value()) {
                return std::nullopt;
            }
            in.transaction_type = *detail_type;
            in.give_item_fingerprint = ExtractSortedItemIdFingerprint(ev.detail_json, "giveItemIds");
            in.recv_item_fingerprint = ExtractSortedItemIdFingerprint(ev.detail_json, "recvItemIds");
            const auto gold = ExtractJsonU32Field(ev.detail_json, "goldRecv");
            in.gold_delta = gold ? static_cast<int64_t>(*gold) : 0;
            break;
        }
        case ItemCorrelationEvidenceClass::MerchantTransactComplete: {
            if (incomplete || !detail_tx.has_value()) {
                return std::nullopt;
            }
            in.transaction_type = *detail_tx;
            break;
        }
        case ItemCorrelationEvidenceClass::MoveIntent: {
            if (ev.item_id == 0) {
                return std::nullopt;
            }
            in.item_id = ev.item_id;
            in.bag_index = ev.bag_index;
            in.slot_id = ev.slot_id;
            in.quantity = ev.quantity;
            break;
        }
        case ItemCorrelationEvidenceClass::UseIntent: {
            if (ev.item_id == 0) {
                return std::nullopt;
            }
            in.item_id = ev.item_id;
            break;
        }
        case ItemCorrelationEvidenceClass::IdentifyIntent: {
            if (ev.item_id == 0 && !(detail_item && *detail_item != 0)) {
                return std::nullopt;
            }
            in.item_id = ev.item_id != 0 ? ev.item_id : *detail_item;
            in.kit_id = detail_kit.value_or(0);
            break;
        }
        case ItemCorrelationEvidenceClass::IdentifyOutcome: {
            if (ev.item_id == 0 && !(detail_item && *detail_item != 0)) {
                return std::nullopt;
            }
            in.item_id = ev.item_id != 0 ? ev.item_id : *detail_item;
            break;
        }
        case ItemCorrelationEvidenceClass::GroundItemRemove:
            break;
        case ItemCorrelationEvidenceClass::MoveOutcome:
        case ItemCorrelationEvidenceClass::UseOutcome:
        case ItemCorrelationEvidenceClass::Unknown:
            return std::nullopt;
    }
    return in;
}

std::optional<ItemCorrelationEvidenceInput> AdaptInventoryChangeEvidence(
    const OwnedInventoryChangeEvent& ev,
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::chrono::steady_clock::time_point observed_steady)
{
    if (ev.event_id.empty() || ev.observed_at.empty() || account_uuid.empty() || character_uuid.empty()) {
        return std::nullopt;
    }
    if (!IsCharacterInventoryBagKey(ev.bag_key)) {
        return std::nullopt;
    }

    ItemCorrelationEvidenceInput in;
    in.record_id = ev.event_id;
    in.observed_at = ev.observed_at;
    in.observed_steady = observed_steady;
    in.account_uuid.assign(account_uuid);
    in.character_uuid.assign(character_uuid);
    in.capture_session_id = ev.capture_session_id;
    in.session_generation = ev.session_generation;
    in.map_epoch = ev.map_epoch;
    in.map_id = ev.map_id;
    in.bag_key = ev.bag_key;
    in.slot_index = ev.slot_index;
    in.change_kind = ev.change_kind;

    if (ev.change_kind == "slot_lost") {
        if (!ev.before_item || ev.before_item->item_id == 0) {
            return std::nullopt;
        }
        in.evidence_class = ItemCorrelationEvidenceClass::UseOutcome;
        in.item_id = ev.before_item->item_id;
        in.quantity = ev.before_item->quantity;
        return in;
    }

    if (ev.change_kind == "quantity_changed") {
        if (!ev.before_item || !ev.after_item || ev.before_item->item_id == 0 || ev.after_item->item_id == 0) {
            return std::nullopt;
        }
        if (ev.before_item->item_id != ev.after_item->item_id) {
            return std::nullopt;
        }
        if (ev.after_item->quantity <= ev.before_item->quantity) {
            return std::nullopt;
        }
        in.evidence_class = ItemCorrelationEvidenceClass::MoveOutcome;
        in.item_id = ev.after_item->item_id;
        in.quantity = ev.after_item->quantity - ev.before_item->quantity;
        return in;
    }

    if (ev.change_kind != "slot_gained" && ev.change_kind != "slot_changed") {
        return std::nullopt;
    }
    if (!ev.after_item || ev.after_item->item_id == 0) {
        return std::nullopt;
    }
    in.evidence_class = ItemCorrelationEvidenceClass::MoveOutcome;
    in.item_id = ev.after_item->item_id;
    in.quantity = ev.after_item->quantity;
    return in;
}

void ItemCorrelationBridge::SetArchive(CharacterArchiveService* archive)
{
    archive_ = archive;
}

void ItemCorrelationBridge::Enable()
{
    enabled_ = true;
}

void ItemCorrelationBridge::DrainDeferredTerminal()
{
    while (!deferred_primaries_.empty()) {
        auto deferred = std::move(deferred_primaries_.front());
        deferred_primaries_.pop_front();
        if (TryEnqueuePrimary(deferred.action)) {
            (void)correlator_.NotifyPrimaryEnqueueResult(deferred.action.event.record_id, true);
        }
        else {
            (void)correlator_.NotifyPrimaryEnqueueResult(deferred.action.event.record_id, false);
            ExhaustPrimary(deferred.action);
        }
    }
}

void ItemCorrelationBridge::Disable()
{
    if (enabled_ || correlator_.PendingCount() > 0 || correlator_.OpenResolutionCount() > 0
        || !deferred_primaries_.empty()) {
        FlushBoundary(ItemCorrelationFlushReason::CharacterSwitch);
        DrainDeferredTerminal();
    }
    enabled_ = false;
    ResetMemory();
}

void ItemCorrelationBridge::ResetMemory(bool preserve_resolver_seq)
{
    const auto seq = correlator_.resolver_seq();
    deferred_primaries_.clear();
    correlator_ = ItemCorrelationCorrelator{};
    if (preserve_resolver_seq) {
        correlator_.SetResolverSeq(seq);
    }
}

void ItemCorrelationBridge::OnIdentityOrSessionBoundary(ItemCorrelationFlushReason reason)
{
    FlushBoundary(reason);
    DrainDeferredTerminal();
    ResetMemory(false);
}

void ItemCorrelationBridge::OnLoadingBoundary()
{
    FlushBoundary(ItemCorrelationFlushReason::MapEpoch);
    DrainDeferredTerminal();
    ResetMemory(true);
}

void ItemCorrelationBridge::RecordCorrelationGap(
    std::string_view gap_kind,
    std::string_view detail,
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::string_view observed_at)
{
    if (!archive_) {
        return;
    }
    (void)archive_->RecordGap(gap_kind, detail, account_uuid, character_uuid, observed_at);
}

bool ItemCorrelationBridge::TryEnqueuePrimary(ItemCorrelationEnqueueAction& action)
{
    if (!archive_) {
        return false;
    }
    const auto ingest = IngestItemCorrelationEvent(
        *archive_, action.account_uuid, action.character_uuid, action.event, "probable");
    return ingest.accepted > 0 || ingest.suppressed > 0;
}

void ItemCorrelationBridge::ExhaustPrimary(ItemCorrelationEnqueueAction& action)
{
    RecordCorrelationGap(
        kGapItemCorrelationEnqueueFailed,
        action.event.record_id,
        action.account_uuid,
        action.character_uuid,
        action.event.observed_at);
    auto cleanup = correlator_.NotifyPrimaryEnqueueExhausted(action.event.record_id);
    if (!cleanup) {
        return;
    }
    if (TryEnqueuePrimary(*cleanup)) {
        correlator_.NotifyCleanupEnqueueResult(cleanup->event.record_id, true);
        return;
    }
    correlator_.NotifyCleanupEnqueueResult(cleanup->event.record_id, false);
    RecordCorrelationGap(
        kGapItemCorrelationUnpairedFlushFailed,
        cleanup->event.record_id,
        cleanup->account_uuid,
        cleanup->character_uuid,
        cleanup->event.observed_at);
}

void ItemCorrelationBridge::ProcessActions(std::vector<ItemCorrelationEnqueueAction> actions)
{
    for (auto& action : actions) {
        if (action.event.status == kItemCorrelationStatusOverflowFlushed) {
            RecordCorrelationGap(
                kGapItemCorrelationOverflow,
                action.event.record_id,
                action.account_uuid,
                action.character_uuid,
                action.event.observed_at);
        }
        if (action.kind == ItemCorrelationActionKind::UnpairedCleanup) {
            if (TryEnqueuePrimary(action)) {
                correlator_.NotifyCleanupEnqueueResult(action.event.record_id, true);
            }
            else {
                correlator_.NotifyCleanupEnqueueResult(action.event.record_id, false);
                RecordCorrelationGap(
                    kGapItemCorrelationUnpairedFlushFailed,
                    action.event.record_id,
                    action.account_uuid,
                    action.character_uuid,
                    action.event.observed_at);
            }
            continue;
        }
        if (TryEnqueuePrimary(action)) {
            (void)correlator_.NotifyPrimaryEnqueueResult(action.event.record_id, true);
            continue;
        }
        (void)correlator_.NotifyPrimaryEnqueueResult(action.event.record_id, false);
        DeferredPrimary deferred;
        deferred.action = std::move(action);
        deferred.fail_count = 1;
        deferred_primaries_.push_back(std::move(deferred));
    }
}

void ItemCorrelationBridge::ObserveAdmittedItemObservation(
    const OwnedItemObservationEvent& ev,
    std::chrono::steady_clock::time_point now)
{
    if (!enabled_ || !archive_) {
        return;
    }
    auto adapted = AdaptItemObservationEvidence(ev, now);
    if (!adapted) {
        return;
    }
    ProcessActions(correlator_.OnEvidence(*adapted, now));
}

void ItemCorrelationBridge::ObserveAdmittedInventoryChange(
    const OwnedInventoryChangeEvent& ev,
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::chrono::steady_clock::time_point now)
{
    if (!enabled_ || !archive_) {
        return;
    }
    auto adapted = AdaptInventoryChangeEvidence(ev, account_uuid, character_uuid, now);
    if (!adapted) {
        return;
    }
    ProcessActions(correlator_.OnEvidence(*adapted, now));
}

void ItemCorrelationBridge::Update(std::chrono::steady_clock::time_point now)
{
    if (!enabled_) {
        return;
    }
    ProcessActions(correlator_.SweepTimeouts(now));

    std::deque<DeferredPrimary> remaining;
    while (!deferred_primaries_.empty()) {
        auto deferred = std::move(deferred_primaries_.front());
        deferred_primaries_.pop_front();
        if (TryEnqueuePrimary(deferred.action)) {
            (void)correlator_.NotifyPrimaryEnqueueResult(deferred.action.event.record_id, true);
            continue;
        }
        (void)correlator_.NotifyPrimaryEnqueueResult(deferred.action.event.record_id, false);
        ++deferred.fail_count;
        if (deferred.fail_count >= 2) {
            ExhaustPrimary(deferred.action);
        }
        else {
            remaining.push_back(std::move(deferred));
        }
    }
    deferred_primaries_ = std::move(remaining);
}

void ItemCorrelationBridge::FlushBoundary(ItemCorrelationFlushReason reason)
{
    if (!enabled_ && correlator_.PendingCount() == 0 && correlator_.OpenResolutionCount() == 0) {
        return;
    }
    ProcessActions(correlator_.FlushBoundary(reason));
    Update(std::chrono::steady_clock::now());
}

} // namespace QuestProgress::Archive
