#pragma once

#include <Modules/CharacterArchiveService.h>
#include <Modules/CharacterAccountStorageOwned.h>
#include <Modules/CharacterInventoryArchive.h>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace QuestProgress::Archive {

[[nodiscard]] std::string BuildAccountStorageBagPayloadJson(const OwnedAccountStorageBagSnapshot& snap);
[[nodiscard]] std::string BuildAccountStorageGoldPayloadJson(const OwnedAccountStorageGoldSnapshot& snap);
[[nodiscard]] std::string BuildAccountStorageStatusPayloadJson(const OwnedAccountStorageStatusSnapshot& snap);

[[nodiscard]] InventoryArchiveIngestResult IngestAccountStorageBagSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    const OwnedAccountStorageBagSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline);

[[nodiscard]] InventoryArchiveIngestResult IngestAccountStorageGoldSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    const OwnedAccountStorageGoldSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline);

[[nodiscard]] InventoryArchiveIngestResult IngestAccountStorageStatusSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    const OwnedAccountStorageStatusSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline);

[[nodiscard]] bool ShouldPersistAccountStorageBagContent(AccountStorageLoadState state);
[[nodiscard]] bool ShouldEmitAccountStorageBagRecord(AccountStorageLoadState state);

[[nodiscard]] AccountStorageLoadState ClassifyAccountStorageBagSample(
    const AccountStorageBagSampleFacts& facts);

void ApplyAccountStorageGoldSampleFacts(
    OwnedAccountStorageGoldSnapshot& snap, const AccountStorageGoldSampleFacts& facts);

[[nodiscard]] OwnedAccountStorageStatusSnapshot BuildAccountStorageStatusFromPaneStates(
    std::string_view observed_at,
    std::string_view capture_session_id,
    uint64_t session_generation,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id,
    bool inventory_present,
    uint32_t storage_panes_unlocked_mask,
    const AccountStorageLoadState* storage_pane_states,
    size_t storage_pane_count,
    AccountStorageLoadState material_state,
    bool material_state_known,
    bool gold_loaded,
    bool previously_seen_retained,
    bool overflow_signaled);

class AccountStorageObservationRuntime {
public:
    void SetArchive(CharacterArchiveService* archive);
    [[nodiscard]] CharacterArchiveService* archive() const { return archive_; }

    void SetAccountIdentity(
        std::string_view account_uuid,
        std::string_view capture_session_id,
        uint64_t session_generation,
        uint64_t map_epoch,
        std::optional<uint32_t> map_id);

    void NoteCharacterContext(std::string_view character_uuid);

    void Enable();
    void Disable();
    void ClearBoundIdentity();
    void OnAccountSwitch();

    void MarkAllPanesDirty();
    void MarkPaneDirty(std::string_view bag_key);
    void MarkGoldDirty();
    void MarkStatusDirty();
    void MarkSafetyResampleDue();
    void NoteStorageGoldEvidence();

    [[nodiscard]] bool PaneNeedsSample(std::string_view bag_key, bool force_baseline) const;
    [[nodiscard]] bool GoldNeedsSample(bool force_baseline) const;
    [[nodiscard]] bool StatusNeedsSample(bool force_baseline) const;
    [[nodiscard]] bool IsSafetyDue(std::chrono::steady_clock::time_point now) const;
    void CompleteSafetyCycle(std::chrono::steady_clock::time_point now);
    void ClearForceBaselinePending();

    void CommitPaneIngest(
        std::string_view bag_key,
        const OwnedAccountStorageBagSnapshot& snap,
        const InventoryArchiveIngestResult& result);
    void CommitGoldIngest(
        const OwnedAccountStorageGoldSnapshot& snap, const InventoryArchiveIngestResult& result);
    void CommitStatusIngest(
        const OwnedAccountStorageStatusSnapshot& snap, const InventoryArchiveIngestResult& result);

    [[nodiscard]] const OwnedAccountStorageBagSnapshot* LastPane(std::string_view bag_key) const;
    [[nodiscard]] const OwnedAccountStorageBagSnapshot* ObservedPane(std::string_view bag_key) const;
    [[nodiscard]] bool has_durable_pane_content() const;
    [[nodiscard]] size_t durable_pane_count() const { return last_panes_.size(); }
    [[nodiscard]] bool overflow_signaled() const { return overflow_signaled_; }
    [[nodiscard]] bool storage_gold_evidence() const { return storage_gold_evidence_; }
    void SignalOverflow();

    [[nodiscard]] const std::string& account_uuid() const { return account_uuid_; }
    [[nodiscard]] const std::string& cache_account_uuid() const { return cache_account_uuid_; }
    [[nodiscard]] const std::string& character_uuid() const { return character_uuid_; }
    [[nodiscard]] const std::string& capture_session_id() const { return capture_session_id_; }
    [[nodiscard]] uint64_t session_generation() const { return session_generation_; }
    [[nodiscard]] uint64_t map_epoch() const { return map_epoch_; }
    [[nodiscard]] std::optional<uint32_t> map_id() const { return map_id_; }
    [[nodiscard]] bool identity_bound() const { return !account_uuid_.empty(); }
    [[nodiscard]] bool force_baseline_pending() const { return force_baseline_pending_; }
    [[nodiscard]] bool enabled() const { return enabled_; }

private:
    CharacterArchiveService* archive_ = nullptr;
    std::string account_uuid_;
    std::string cache_account_uuid_;
    std::string character_uuid_;
    std::string capture_session_id_;
    uint64_t session_generation_ = 0;
    uint64_t map_epoch_ = 0;
    std::optional<uint32_t> map_id_;
    bool enabled_ = false;
    bool force_baseline_pending_ = false;
    bool gold_dirty_ = false;
    bool status_dirty_ = false;
    bool overflow_signaled_ = false;
    bool storage_gold_evidence_ = false;
    std::unordered_set<std::string> dirty_panes_;
    std::unordered_map<std::string, OwnedAccountStorageBagSnapshot> last_panes_;
    std::unordered_map<std::string, OwnedAccountStorageBagSnapshot> observed_panes_;
    std::optional<OwnedAccountStorageGoldSnapshot> last_gold_;
    std::optional<OwnedAccountStorageStatusSnapshot> last_status_;
    std::chrono::steady_clock::time_point last_safety_{};
};

}
