#pragma once

#include <Modules/CharacterInventoryOwned.h>
#include <Modules/CharacterItemCorrelation.h>
#include <Modules/CharacterItemCorrelationArchive.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace QuestProgress::Archive {

class CharacterArchiveService;

[[nodiscard]] std::optional<uint32_t> ExtractJsonU32Field(std::string_view json, std::string_view key);
[[nodiscard]] std::optional<bool> ExtractJsonBoolField(std::string_view json, std::string_view key);
[[nodiscard]] std::string ExtractSortedItemIdFingerprint(std::string_view detail_json, std::string_view array_object_key);

[[nodiscard]] std::optional<ItemCorrelationEvidenceInput> AdaptItemObservationEvidence(
    const OwnedItemObservationEvent& ev,
    std::chrono::steady_clock::time_point observed_steady);

[[nodiscard]] std::optional<ItemCorrelationEvidenceInput> AdaptInventoryChangeEvidence(
    const OwnedInventoryChangeEvent& ev,
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::chrono::steady_clock::time_point observed_steady);

class ItemCorrelationBridge {
public:
    void SetArchive(CharacterArchiveService* archive);
    [[nodiscard]] CharacterArchiveService* archive() const { return archive_; }

    void Enable();
    void Disable();
    void ResetMemory(bool preserve_resolver_seq = false);
    void OnIdentityOrSessionBoundary(ItemCorrelationFlushReason reason);
    void OnLoadingBoundary();

    void ObserveAdmittedItemObservation(
        const OwnedItemObservationEvent& ev,
        std::chrono::steady_clock::time_point now);
    void ObserveAdmittedInventoryChange(
        const OwnedInventoryChangeEvent& ev,
        std::string_view account_uuid,
        std::string_view character_uuid,
        std::chrono::steady_clock::time_point now);

    void Update(std::chrono::steady_clock::time_point now);
    void FlushBoundary(ItemCorrelationFlushReason reason);

    [[nodiscard]] ItemCorrelationCorrelator& correlator_for_tests() { return correlator_; }
    [[nodiscard]] const ItemCorrelationCorrelator& correlator_for_tests() const { return correlator_; }
    [[nodiscard]] size_t deferred_primary_count_for_tests() const { return deferred_primaries_.size(); }
    [[nodiscard]] bool enabled() const { return enabled_; }

private:
    struct DeferredPrimary {
        ItemCorrelationEnqueueAction action;
        int fail_count = 0;
    };

    CharacterArchiveService* archive_ = nullptr;
    ItemCorrelationCorrelator correlator_;
    bool enabled_ = false;
    std::deque<DeferredPrimary> deferred_primaries_;

    void ProcessActions(std::vector<ItemCorrelationEnqueueAction> actions);
    [[nodiscard]] bool TryEnqueuePrimary(ItemCorrelationEnqueueAction& action);
    void ExhaustPrimary(ItemCorrelationEnqueueAction& action);
    void DrainDeferredTerminal();
    void RecordCorrelationGap(
        std::string_view gap_kind,
        std::string_view detail,
        std::string_view account_uuid,
        std::string_view character_uuid,
        std::string_view observed_at);
};

} // namespace QuestProgress::Archive
