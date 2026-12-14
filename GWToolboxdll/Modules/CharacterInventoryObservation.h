#pragma once

#include <Modules/CharacterInventoryArchive.h>
#include <Modules/CharacterItemCorrelationBridge.h>

#include <GWCA/GameEntities/Item.h>
#include <GWCA/Utilities/Hook.h>

#include <optional>
#include <string>
#include <string_view>

namespace QuestProgress::Archive {

class CharacterInventoryObservation {
public:
    void SetArchive(CharacterArchiveService* archive);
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
    void Update(std::string_view observed_at, bool world_ready, bool loading, bool force_baseline);

    [[nodiscard]] bool hooks_registered() const { return hooks_registered_; }
    [[nodiscard]] bool ProbeUnloadAllowed() const;
    [[nodiscard]] size_t pending_event_bytes() const { return runtime_.pending_event_bytes(); }
    [[nodiscard]] InventoryObservationRuntime& runtime_for_tests() { return runtime_; }
    [[nodiscard]] ItemCorrelationBridge& correlation_bridge_for_tests() { return correlation_; }

private:
    void RegisterHooks();
    void UnregisterHooks();
    void SampleDirtyBags(std::string_view observed_at, bool force_baseline);
    void SampleEquipment(std::string_view observed_at, bool force_baseline);
    void SampleGold(std::string_view observed_at, bool force_baseline);

    [[nodiscard]] OwnedItemDescriptor CopyItemOwned(const GW::Item* item) const;
    [[nodiscard]] OwnedInventoryBagSnapshot SampleBag(
        std::string_view bag_key,
        GW::Bag* bag,
        bool inventory_loaded,
        std::string_view observed_at) const;
    [[nodiscard]] std::string CaptureNowUtc() const;

    InventoryObservationRuntime runtime_;
    ItemCorrelationBridge correlation_;
    bool hooks_registered_ = false;

    GW::HookEntry ui_hook_entry_{};
    GW::HookEntry stoc_agent_add_entry_{};
    GW::HookEntry stoc_agent_remove_entry_{};
    GW::HookEntry stoc_item_reuse_entry_{};
    GW::HookEntry stoc_item_owner_entry_{};
    GW::HookEntry stoc_gold_add_entry_{};
    GW::HookEntry stoc_gold_remove_entry_{};
    GW::HookEntry stoc_salvage_session_pre_entry_{};
    GW::HookEntry stoc_salvage_session_entry_{};
    GW::HookEntry stoc_salvage_cancel_entry_{};
    GW::HookEntry stoc_salvage_done_entry_{};
    GW::HookEntry stoc_salvage_kept_entry_{};
    GW::HookEntry stoc_salvage_success_entry_{};
    SalvageUiSnapshot salvage_ui_before_packet_{};
    uint32_t last_salvage_request_item_id_ = 0;
    uint32_t last_salvage_request_kit_id_ = 0;
    std::string last_salvage_probe_request_observed_at_{};
};

}
