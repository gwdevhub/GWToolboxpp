#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace QuestProgress::Archive {

inline constexpr const char* kFamilyItemCorrelation = "item_correlation";

inline constexpr const char* kItemCorrelationKindPaired = "paired";
inline constexpr const char* kItemCorrelationKindUnpairedIntent = "unpaired_intent";
inline constexpr const char* kItemCorrelationKindUnpairedOutcome = "unpaired_outcome";
inline constexpr const char* kItemCorrelationKindAmbiguous = "ambiguous";

inline constexpr const char* kItemCorrelationOpSalvage = "salvage";
inline constexpr const char* kItemCorrelationOpMerchantQuote = "merchant_quote";
inline constexpr const char* kItemCorrelationOpMerchantTransact = "merchant_transact";
inline constexpr const char* kItemCorrelationOpMoveItem = "move_item";
inline constexpr const char* kItemCorrelationOpUseItem = "use_item";
inline constexpr const char* kItemCorrelationOpIdentifyItem = "identify_item";

inline constexpr const char* kItemCorrelationStatusResolved = "resolved";
inline constexpr const char* kItemCorrelationStatusTimedOut = "timed_out";
inline constexpr const char* kItemCorrelationStatusIdentityFlushed = "identity_flushed";
inline constexpr const char* kItemCorrelationStatusOverflowFlushed = "overflow_flushed";
inline constexpr const char* kItemCorrelationStatusEnqueueFailed = "enqueue_failed";

inline constexpr const char* kItemCorrelationReasonUniqueMatch = "unique_match";
inline constexpr const char* kItemCorrelationReasonNoOutcome = "no_outcome";
inline constexpr const char* kItemCorrelationReasonNoIntent = "no_intent";
inline constexpr const char* kItemCorrelationReasonAmbiguousCandidates = "ambiguous_candidates";
inline constexpr const char* kItemCorrelationReasonTimeout = "timeout";
inline constexpr const char* kItemCorrelationReasonIdentityBoundary = "identity_boundary";
inline constexpr const char* kItemCorrelationReasonLoadingBoundary = "loading_boundary";
inline constexpr const char* kItemCorrelationReasonOverflow = "overflow";
inline constexpr const char* kItemCorrelationReasonEnqueueFailed = "enqueue_failed";
inline constexpr const char* kItemCorrelationReasonProvenAbort = "proven_abort";
inline constexpr const char* kItemCorrelationReasonDoneWithoutProvenCancel = "done_without_proven_cancel";
inline constexpr const char* kItemCorrelationReasonWriterExhausted = "writer_exhausted";

inline constexpr const char* kGapItemCorrelationOverflow = "item_correlation_overflow";
inline constexpr const char* kGapItemCorrelationEnqueueFailed = "item_correlation_enqueue_failed";
inline constexpr const char* kGapItemCorrelationUnpairedFlushFailed = "item_correlation_unpaired_flush_failed";

struct OwnedItemCorrelationEvent {
    std::string record_id;
    std::string observed_at;
    std::string correlation_kind;
    std::string operation;
    std::string status;
    std::string reason;
    std::string match_key_json;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    std::vector<std::string> intent_record_ids;
    std::vector<std::string> outcome_record_ids;
    std::vector<std::string> supporting_record_ids;
    std::vector<std::string> consumed_pending_keys;
};

} // namespace QuestProgress::Archive
