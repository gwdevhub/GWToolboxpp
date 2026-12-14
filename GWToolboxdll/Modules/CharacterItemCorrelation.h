#pragma once

#include <Modules/CharacterItemCorrelationOwned.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace QuestProgress::Archive {

inline constexpr size_t kItemCorrelationPendingCap = 64;
inline constexpr size_t kItemCorrelationSeenEvidenceCap = 4096;
inline constexpr auto kItemCorrelationDefaultTimeout = std::chrono::milliseconds(3000);

enum class ItemCorrelationEvidenceClass : uint8_t {
    Unknown = 0,
    SalvageIntent,
    SalvageStart,
    SalvageSuccess,
    SalvageCancel,
    SalvageDone,
    MerchantQuoteRequest,
    MerchantQuoteResponse,
    MerchantTransactIntent,
    MerchantTransactComplete,
    MoveIntent,
    MoveOutcome,
    UseIntent,
    UseOutcome,
    IdentifyIntent,
    IdentifyOutcome,
    GroundItemRemove
};

enum class ItemCorrelationFlushReason : uint8_t {
    MapEpoch = 0,
    CharacterSwitch,
    CaptureSession,
    AccountSwitch
};

struct ItemCorrelationEvidenceInput {
    std::string record_id;
    uint64_t durable_sequence = 0;
    std::string observed_at;
    std::chrono::steady_clock::time_point observed_steady{};
    ItemCorrelationEvidenceClass evidence_class = ItemCorrelationEvidenceClass::Unknown;
    std::string account_uuid;
    std::string character_uuid;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    std::optional<uint32_t> item_id;
    std::optional<uint32_t> salvage_session_id;
    std::optional<uint32_t> quote_type;
    std::optional<uint32_t> transaction_type;
    std::string give_item_fingerprint;
    std::string recv_item_fingerprint;
    int64_t gold_delta = 0;
    std::optional<uint32_t> bag_index;
    std::optional<uint32_t> slot_id;
    std::optional<uint32_t> quantity;
    std::string bag_key;
    std::optional<uint32_t> slot_index;
    std::optional<uint32_t> kit_id;
    std::string change_kind;
};

enum class ItemCorrelationActionKind : uint8_t {
    Primary = 0,
    UnpairedCleanup = 1
};

struct ItemCorrelationEnqueueAction {
    ItemCorrelationActionKind kind = ItemCorrelationActionKind::Primary;
    OwnedItemCorrelationEvent event;
    std::vector<std::string> reserved_evidence_ids;
    std::string account_uuid;
    std::string character_uuid;
};

enum class ItemCorrelationResolutionPhase : uint8_t {
    None = 0,
    Reserved,
    Retrying,
    ClosedSuccess,
    ClosedFailedTerminal
};

[[nodiscard]] std::optional<std::string> BagKeyForCtoSBagIndex(uint32_t ctos_bag_index);
[[nodiscard]] std::optional<std::string> BagKeyForBagIndex(uint32_t bag_index);
[[nodiscard]] bool IsCharacterInventoryBagKey(std::string_view bag_key);

class ItemCorrelationCorrelator {
public:
    void SetTimeout(std::chrono::milliseconds timeout);
    void SetPendingCap(size_t cap);

    [[nodiscard]] std::vector<ItemCorrelationEnqueueAction> OnEvidence(
        const ItemCorrelationEvidenceInput& evidence,
        std::chrono::steady_clock::time_point now);

    [[nodiscard]] std::vector<ItemCorrelationEnqueueAction> SweepTimeouts(
        std::chrono::steady_clock::time_point now);

    [[nodiscard]] std::vector<ItemCorrelationEnqueueAction> FlushBoundary(ItemCorrelationFlushReason reason);

    [[nodiscard]] bool NotifyPrimaryEnqueueResult(std::string_view record_id, bool accepted_or_duplicate);
    [[nodiscard]] std::optional<ItemCorrelationEnqueueAction> NotifyPrimaryEnqueueExhausted(
        std::string_view record_id);
    void NotifyCleanupEnqueueResult(std::string_view record_id, bool accepted_or_duplicate);

    [[nodiscard]] bool IsEvidenceReserved(std::string_view record_id) const;
    [[nodiscard]] bool IsEvidenceSeen(std::string_view record_id) const;
    [[nodiscard]] ItemCorrelationResolutionPhase ResolutionPhase(std::string_view record_id) const;
    [[nodiscard]] size_t PendingCount() const;
    [[nodiscard]] size_t OpenResolutionCount() const;
    [[nodiscard]] const OwnedItemCorrelationEvent* OpenEvent(std::string_view record_id) const;
    [[nodiscard]] uint64_t resolver_seq() const { return resolver_seq_; }
    void SetResolverSeq(uint64_t seq) { resolver_seq_ = seq; }

private:
    enum class PendingKind : uint8_t {
        SalvageIntent = 0,
        SalvageStart,
        SalvageBound,
        QuoteIntent,
        QuoteOutcome,
        TransactIntent,
        TransactOutcome,
        MoveIntent,
        MoveOutcome,
        UseIntent,
        UseOutcome,
        IdentifyIntent,
        IdentifyOutcome
    };

    struct PendingSlot {
        PendingKind kind = PendingKind::SalvageIntent;
        std::string pending_key;
        std::string match_key_json;
        std::string account_uuid;
        std::string character_uuid;
        std::string capture_session_id;
        uint64_t session_generation = 0;
        uint64_t map_epoch = 0;
        std::optional<uint32_t> map_id;
        std::optional<uint32_t> item_id;
        std::optional<uint32_t> salvage_session_id;
        std::optional<uint32_t> quote_type;
        bool quote_type_known = false;
        std::optional<uint32_t> transaction_type;
        std::string give_item_fingerprint;
        std::string recv_item_fingerprint;
        int64_t gold_delta = 0;
        std::string dest_bag_key;
        std::optional<uint32_t> dest_slot_index;
        std::optional<uint32_t> quantity;
        std::optional<uint32_t> kit_id;
        std::string intent_record_id;
        std::string outcome_record_id;
        std::vector<std::string> supporting_record_ids;
        bool supporting_done_seen = false;
        std::chrono::steady_clock::time_point created_at{};
        std::string first_observed_at;
    };

    struct OpenResolution {
        OwnedItemCorrelationEvent event;
        std::vector<std::string> reserved_evidence_ids;
        std::string account_uuid;
        std::string character_uuid;
        ItemCorrelationResolutionPhase phase = ItemCorrelationResolutionPhase::Reserved;
        bool cleanup_emitted = false;
        std::string frozen_payload_json;
    };

    std::chrono::milliseconds timeout_ = kItemCorrelationDefaultTimeout;
    size_t pending_cap_ = kItemCorrelationPendingCap;
    uint64_t resolver_seq_ = 0;
    std::vector<PendingSlot> pending_;
    std::unordered_map<std::string, OpenResolution> open_;
    std::unordered_set<std::string> reserved_evidence_;
    std::unordered_set<std::string> seen_evidence_;
    std::deque<std::string> seen_evidence_order_;

    [[nodiscard]] std::string NextRecordId(
        std::string_view capture_session_id,
        std::string_view operation,
        std::string_view match_token,
        std::string_view correlation_kind);
    void ReserveEvidence(const std::vector<std::string>& ids);
    void ReleaseEvidence(const std::vector<std::string>& ids);
    void NoteSeenEvidence(std::string_view record_id);
    void RegisterOpen(ItemCorrelationEnqueueAction action, std::string frozen_payload);
    [[nodiscard]] ItemCorrelationEnqueueAction MakeAction(
        ItemCorrelationActionKind kind,
        OwnedItemCorrelationEvent event,
        std::vector<std::string> reserved,
        std::string_view account_uuid,
        std::string_view character_uuid);
    [[nodiscard]] OwnedItemCorrelationEvent MakeEvent(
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
        std::string_view observed_at);
    [[nodiscard]] std::vector<ItemCorrelationEnqueueAction> EnsureCap(
        std::chrono::steady_clock::time_point now);
    [[nodiscard]] ItemCorrelationEnqueueAction CloseIndices(
        const std::vector<size_t>& indices,
        std::string_view correlation_kind,
        std::string_view status,
        std::string_view reason,
        std::string_view observed_at,
        std::vector<std::string> extra_intent_ids,
        std::vector<std::string> extra_outcome_ids,
        std::vector<std::string> extra_supporting_ids);
    [[nodiscard]] bool SameScope(const PendingSlot& slot, const ItemCorrelationEvidenceInput& evidence) const;
    [[nodiscard]] bool IsExpired(const PendingSlot& slot, std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::chrono::steady_clock::time_point EvidenceSteady(
        const ItemCorrelationEvidenceInput& evidence,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] bool WithinPairWindow(
        std::chrono::steady_clock::time_point a,
        std::chrono::steady_clock::time_point b) const;
    [[nodiscard]] bool PendingMatchable(
        const PendingSlot& slot,
        const ItemCorrelationEvidenceInput& evidence,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] bool SalvageIdentifiersCompatible(
        const PendingSlot& slot,
        const ItemCorrelationEvidenceInput& evidence) const;
    [[nodiscard]] const char* UnpairedKindForPending(const PendingSlot& slot) const;
    [[nodiscard]] std::vector<size_t> FindSalvageIntents(
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t item_id,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindSalvageStarts(
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t item_id,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindSalvageBoundsByItem(
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t item_id,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::optional<size_t> FindSalvageBoundBySession(
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t session_id,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindAllSalvageBoundsInScope(
        const ItemCorrelationEvidenceInput& evidence,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::optional<size_t> FindUniqueSalvageBoundWithoutOpenSibling(
        const ItemCorrelationEvidenceInput& evidence,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindQuoteIntentsForItem(
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t item_id,
        std::optional<uint32_t> quote_type,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindQuoteOutcomesForItem(
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t item_id,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindTransactIntents(
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t transaction_type,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindTransactOutcomes(
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t transaction_type,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindMoveByKey(
        PendingKind kind,
        const ItemCorrelationEvidenceInput& evidence,
        std::string_view dest_bag_key,
        uint32_t dest_slot,
        uint32_t item_id,
        uint32_t quantity,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindUseByItem(
        PendingKind kind,
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t item_id,
        std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::vector<size_t> FindIdentifyByItem(
        PendingKind kind,
        const ItemCorrelationEvidenceInput& evidence,
        uint32_t item_id,
        std::optional<uint32_t> kit_id,
        bool require_kit,
        std::chrono::steady_clock::time_point now) const;
};

[[nodiscard]] ItemCorrelationEvidenceClass ClassifyInventoryObservationKind(std::string_view kind);

} // namespace QuestProgress::Archive
