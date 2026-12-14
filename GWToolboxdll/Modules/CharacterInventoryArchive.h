#pragma once

#include <Modules/CharacterArchiveService.h>
#include <Modules/CharacterInventoryOwned.h>

#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace QuestProgress::Archive {

class ItemCorrelationBridge;

inline constexpr size_t kInventoryMaxEncodedUnits = 4096;
inline constexpr size_t kInventoryMaxModifiers = 64;
inline constexpr size_t kInventoryMaxPendingEventBytes = 2u * 1024u * 1024u;
inline constexpr size_t kInventoryMaxSingleEventBytes = 1u * 1024u * 1024u;
inline constexpr size_t kInventoryMaxSlotsPerBag = 256;
inline constexpr size_t kInventoryMaxDedupEventIds = 4096;
inline constexpr size_t kInventoryMaxQuoteItemIds = 32;

[[nodiscard]] std::string BuildInventoryBagPayloadJson(const OwnedInventoryBagSnapshot& snap);
[[nodiscard]] std::string BuildEquipmentStatePayloadJson(const OwnedEquipmentStateSnapshot& snap);
[[nodiscard]] std::string BuildCharacterGoldPayloadJson(const OwnedCharacterGoldSnapshot& snap);
[[nodiscard]] std::string BuildItemObservationPayloadJson(const OwnedItemObservationEvent& ev);
[[nodiscard]] std::string BuildInventoryChangePayloadJson(const OwnedInventoryChangeEvent& ev);

[[nodiscard]] bool InventoryBagsComparableForDiff(
    const OwnedInventoryBagSnapshot& before,
    const OwnedInventoryBagSnapshot& after);

[[nodiscard]] std::vector<OwnedInventoryChangeEvent> DiffInventoryBags(
    const OwnedInventoryBagSnapshot& before,
    const OwnedInventoryBagSnapshot& after,
    uint64_t transition_token);

[[nodiscard]] bool IsPlausibleGamePointer(const void* p, size_t alignment);

template <typename T>
[[nodiscard]] inline bool IsPlausibleGamePointer(const T* p)
{
    return IsPlausibleGamePointer(static_cast<const void*>(p), alignof(T));
}

[[nodiscard]] OwnedEncodedText CopyEncodedTextBounded(const char16_t* text, size_t max_units);
[[nodiscard]] OwnedEncodedText CopyEncodedTextBounded(const wchar_t* text, size_t max_units);
void AppendModifiersBounded(
    OwnedItemDescriptor& out,
    const uint32_t* mods,
    uint32_t mod_count,
    size_t max_modifiers);

[[nodiscard]] bool IsGroundItemAgentPacket(uint32_t type, uint32_t unk3);
[[nodiscard]] bool ItemDescriptorHasTruncation(const OwnedItemDescriptor& item);
[[nodiscard]] size_t EstimateOwnedItemBytes(const OwnedItemDescriptor& item);
[[nodiscard]] size_t EstimateOwnedEventBytes(const OwnedItemObservationEvent& ev);
[[nodiscard]] std::string MakeStableDiffEventId(
    std::string_view capture_session_id,
    std::string_view bag_key,
    uint32_t slot_index,
    uint32_t before_id,
    uint32_t after_id,
    uint32_t before_qty,
    uint32_t after_qty,
    uint64_t transition_token);

void AppendBoundedItemIdsJson(
    std::ostringstream& out,
    std::string_view key,
    uint32_t item_count,
    const uint32_t* item_ids,
    size_t max_ids);

[[nodiscard]] std::string BuildMerchantTransactDetailJson(
    uint32_t type,
    uint32_t gold_recv,
    uint32_t give_count,
    const uint32_t* give_ids,
    uint32_t recv_count,
    const uint32_t* recv_ids,
    bool payload_incomplete = false);

[[nodiscard]] std::string BuildMerchantQuoteRequestDetailJson(
    uint32_t type,
    uint32_t item_id,
    bool payload_incomplete = false);

[[nodiscard]] std::string BuildVendorQuoteDetailJson(
    uint32_t item_id,
    uint32_t price,
    bool payload_incomplete = false);

[[nodiscard]] std::string BuildVendorTransCompleteDetailJson(
    uint32_t transaction_type,
    bool payload_incomplete = false);

[[nodiscard]] std::string BuildMerchantIntentProbeLineJson(
    uint32_t ui_message,
    std::string_view observation_kind,
    std::string_view meaning,
    bool intent,
    bool outcome,
    std::string_view detail_json,
    std::string_view capture_session_id,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id);

[[nodiscard]] std::string BuildSalvageSessionProbeLineJson(
    std::string_view event_kind,
    std::string_view detail_json,
    std::string_view capture_session_id,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id,
    std::string_view observed_at = {});

struct SalvageProbeItemLookupFields {
    bool id_known = false;
    uint32_t item_id = 0;
    bool found = false;
    bool model_known = false;
    uint32_t model_id = 0;
    bool quantity_known = false;
    uint32_t quantity = 0;
    bool type_known = false;
    uint32_t type = 0;
    bool slot_known = false;
    uint32_t slot = 0;
    bool bag_known = false;
    uint32_t bag_index = 0;
};

void AppendJsonOptionalUInt32(std::ostringstream& out, bool known, uint32_t value);
[[nodiscard]] std::string FormatSalvageProbeUiSnapshotJson(
    bool present, uint32_t item_id, uint32_t frame_id, std::optional<uint32_t> kit_id = std::nullopt);
[[nodiscard]] std::string FormatSalvageProbeItemLookupJson(const SalvageProbeItemLookupFields& fields);
[[nodiscard]] std::string FormatSalvageProbeLastObservedRequestJson(
    bool item_known,
    uint32_t item_id,
    bool kit_known,
    uint32_t kit_id,
    const SalvageProbeItemLookupFields& item_lookup,
    const SalvageProbeItemLookupFields& kit_lookup,
    std::string_view request_probe_observed_at,
    std::optional<bool> item_still_found = std::nullopt);

inline constexpr size_t kMerchantIntentProbeMaxLineBytes = 8u * 1024u;
inline constexpr size_t kMerchantIntentProbeMaxPendingBytes = 256u * 1024u;
inline constexpr size_t kMerchantIntentProbeMaxPendingLines = 64;
inline constexpr uint32_t kMerchantIntentProbeShutdownJoinMs = 200;

struct MerchantIntentProbeStats {
    size_t pending_lines = 0;
    size_t pending_bytes = 0;
    size_t written_lines = 0;
    size_t dropped_saturated = 0;
    size_t dropped_oversized = 0;
    size_t write_failures = 0;
    size_t discarded_on_shutdown = 0;
    size_t shutdown_join_timeouts = 0;
};

void MerchantIntentProbeConfigurePath(const std::filesystem::path& jsonl_path);
[[nodiscard]] bool MerchantIntentProbeEnqueue(std::string line);
[[nodiscard]] bool MerchantIntentProbeShutdown();
[[nodiscard]] bool MerchantIntentProbeTryJoin(uint32_t timeout_ms);
[[nodiscard]] bool MerchantIntentProbeUnloadAllowed();
[[nodiscard]] bool MerchantIntentProbeCancelRequested();
[[nodiscard]] MerchantIntentProbeStats MerchantIntentProbeStatsSnapshot();
void MerchantIntentProbeResetForTests();
void MerchantIntentProbeInstallSinkForTests(std::function<bool(std::string_view line)> sink);
void MerchantIntentProbeWaitIdleForTests();

[[nodiscard]] std::string BuildOwnerUpdateDetailJson(float seconds_reserved);

[[nodiscard]] std::string BuildSalvageSessionDetailJson(
    uint32_t salvage_session_id,
    uint32_t item_id,
    uint32_t salvagable_count,
    const uint32_t* salvagable_item_ids);

struct SalvageUiSnapshot {
    bool present = false;
    uint32_t item_id = 0;
    uint32_t frame_id = 0;
};

[[nodiscard]] bool SalvageUiReflectsIncomingStart(
    const SalvageUiSnapshot& ui_before_packet,
    const SalvageUiSnapshot& ui_after_packet);

[[nodiscard]] uint32_t ResolveSalvageStartObservationItemId(
    uint32_t packet_item_id,
    const SalvageUiSnapshot& ui_before_packet,
    const SalvageUiSnapshot& ui_after_packet);

[[nodiscard]] uint32_t ResolveSalvageTerminalObservationItemId(uint32_t packet_item_id);

struct InventoryArchiveIngestResult {
    size_t accepted = 0;
    size_t suppressed = 0;
    size_t rejected = 0;
    size_t gaps = 0;
};

[[nodiscard]] InventoryArchiveIngestResult IngestInventoryBagSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedInventoryBagSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline);

[[nodiscard]] InventoryArchiveIngestResult IngestEquipmentStateSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedEquipmentStateSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline);

[[nodiscard]] InventoryArchiveIngestResult IngestCharacterGoldSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedCharacterGoldSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline);

[[nodiscard]] InventoryArchiveIngestResult IngestItemObservationEvent(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedItemObservationEvent& ev,
    std::string_view confidence);

[[nodiscard]] InventoryArchiveIngestResult IngestInventoryChangeEvent(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedInventoryChangeEvent& ev,
    std::string_view confidence);

class InventoryObservationRuntime {
public:
    void SetArchive(CharacterArchiveService* archive);
    [[nodiscard]] CharacterArchiveService* archive() const { return archive_; }
    void SetCorrelationBridge(ItemCorrelationBridge* bridge);
    [[nodiscard]] ItemCorrelationBridge* correlation_bridge() const { return correlation_; }
    void SetIdentity(
        std::string_view account_uuid,
        std::string_view character_uuid,
        std::string_view capture_session_id,
        uint64_t session_generation,
        uint64_t map_epoch,
        std::optional<uint32_t> map_id);

    void Enable();
    void Disable();
    void InvalidateForIdentityChange();
    void ClearBoundIdentity();
    void OnLoadingBoundary(uint64_t new_map_epoch);
    void TickCorrelation(std::chrono::steady_clock::time_point now);

    void EnqueueCapturedEvent(OwnedItemObservationEvent ev);
    size_t DrainPendingEvents();
    size_t DiscardPendingWithGap(std::string_view reason, std::string_view observed_at);

    [[nodiscard]] std::string MakeEventId(std::string_view kind_prefix);
    [[nodiscard]] std::string MakeIncarnation(uint32_t item_id) const;
    void NoteItemIdReuse(uint32_t item_id);

    bool TrackGroundItemAgent(uint32_t agent_id, uint32_t item_id);
    bool ForgetGroundItemAgent(uint32_t agent_id);

    void MarkAllCharacterBagsDirty();
    void MarkEquipmentDirty();
    void MarkGoldDirty();
    void MarkSafetyResampleDue();
    [[nodiscard]] bool BagNeedsSample(std::string_view bag_key, bool force_baseline) const;
    [[nodiscard]] bool EquipmentNeedsSample(bool force_baseline) const;
    [[nodiscard]] bool GoldNeedsSample(bool force_baseline) const;
    [[nodiscard]] bool HasDirtyWork() const;
    [[nodiscard]] bool IsSafetyDue(std::chrono::steady_clock::time_point now) const;
    void CompleteSafetyCycle(std::chrono::steady_clock::time_point now);

    void CommitBagIngest(
        std::string_view bag_key,
        const OwnedInventoryBagSnapshot& snap,
        const InventoryArchiveIngestResult& result);
    void CommitEquipmentIngest(
        const OwnedEquipmentStateSnapshot& snap,
        const InventoryArchiveIngestResult& result);
    void CommitGoldIngest(
        const OwnedCharacterGoldSnapshot& snap,
        const InventoryArchiveIngestResult& result);

    [[nodiscard]] uint64_t BorrowDiffTransitionToken(
        std::string_view bag_key,
        uint32_t slot_index,
        uint32_t before_id,
        uint32_t after_id,
        uint32_t before_qty,
        uint32_t after_qty);
    [[nodiscard]] std::vector<OwnedInventoryChangeEvent> DiffBagsForCommit(
        const OwnedInventoryBagSnapshot& before,
        const OwnedInventoryBagSnapshot& after);

    [[nodiscard]] const OwnedInventoryBagSnapshot* LastBag(std::string_view bag_key) const;
    [[nodiscard]] bool hooks_enabled() const { return hooks_enabled_; }
    [[nodiscard]] bool identity_bound() const { return !account_uuid_.empty() && !character_uuid_.empty(); }
    [[nodiscard]] size_t pending_event_count() const;
    [[nodiscard]] size_t pending_event_bytes() const;
    [[nodiscard]] size_t drained_event_count() const { return drained_event_ids_.size(); }
    [[nodiscard]] const std::string& account_uuid() const { return account_uuid_; }
    [[nodiscard]] const std::string& character_uuid() const { return character_uuid_; }
    [[nodiscard]] const std::string& capture_session_id() const { return capture_session_id_; }
    [[nodiscard]] uint64_t session_generation() const { return session_generation_; }
    [[nodiscard]] uint64_t map_epoch() const { return map_epoch_; }
    [[nodiscard]] std::optional<uint32_t> map_id() const { return map_id_; }
    [[nodiscard]] bool force_baseline_pending() const { return force_baseline_pending_; }
    void ClearForceBaselinePending() { force_baseline_pending_ = false; }
    [[nodiscard]] std::chrono::steady_clock::time_point last_safety_sample() const
    {
        return last_safety_sample_;
    }

private:
    void RememberAcceptedEventId(std::string event_id);
    void DiscardRemainingPending(std::string_view reason);
    void ClearDiffTokensForBag(std::string_view bag_key);
    void ClearAllDiffTokens();

    struct OpenDiffToken {
        std::string fingerprint;
        uint64_t token = 0;
    };

    CharacterArchiveService* archive_ = nullptr;
    ItemCorrelationBridge* correlation_ = nullptr;
    std::string account_uuid_;
    std::string character_uuid_;
    std::string capture_session_id_;
    uint64_t session_generation_ = 0;
    uint64_t map_epoch_ = 0;
    std::optional<uint32_t> map_id_;
    bool hooks_enabled_ = false;
    bool force_baseline_pending_ = true;
    bool gold_dirty_ = true;
    bool equipment_dirty_ = true;
    std::unordered_set<std::string> dirty_bags_;
    std::unordered_map<std::string, OwnedInventoryBagSnapshot> last_bags_;
    std::optional<OwnedCharacterGoldSnapshot> last_gold_;
    std::optional<OwnedEquipmentStateSnapshot> last_equipment_;
    mutable std::mutex pending_mu_;
    std::deque<OwnedItemObservationEvent> pending_events_;
    size_t pending_event_bytes_ = 0;
    uint64_t event_seq_ = 0;
    uint64_t diff_token_seq_ = 0;
    std::unordered_map<uint32_t, uint64_t> item_incarnation_seq_;
    std::unordered_set<uint32_t> ground_item_agents_;
    std::unordered_set<std::string> drained_event_ids_;
    std::deque<std::string> drained_event_order_;
    std::unordered_map<std::string, OpenDiffToken> open_diff_tokens_;
    std::chrono::steady_clock::time_point last_safety_sample_{};
};

}
