#pragma once

#include <Modules/CharacterAccountStorageArchive.h>

#include <GWCA/GameEntities/Item.h>
#include <GWCA/Utilities/Hook.h>

#include <optional>
#include <string>
#include <string_view>

namespace QuestProgress::Archive {

class CharacterAccountStorageObservation {
public:
    void SetArchive(CharacterArchiveService* archive);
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
    void OnLoadingBoundary(uint64_t new_map_epoch);
    void Update(std::string_view observed_at, bool world_ready, bool loading, bool force_baseline);

    [[nodiscard]] bool hooks_registered() const { return hooks_registered_; }
    [[nodiscard]] AccountStorageObservationRuntime& runtime_for_tests() { return runtime_; }

private:
    void RegisterHooks();
    void UnregisterHooks();
    void SampleDirtyPanes(std::string_view observed_at, bool force_baseline);
    void SampleGold(std::string_view observed_at, bool force_baseline);
    void SampleStatus(std::string_view observed_at, bool force_baseline);

    [[nodiscard]] OwnedItemDescriptor CopyItemOwned(const GW::Item* item) const;
    [[nodiscard]] OwnedAccountStorageBagSnapshot SamplePane(
        std::string_view bag_key,
        GW::Constants::Bag bag_id,
        uint32_t pane_bit,
        uint32_t unlocked_mask,
        bool inventory_present,
        std::string_view observed_at) const;
    [[nodiscard]] std::string CaptureNowUtc() const;

    AccountStorageObservationRuntime runtime_;
    bool hooks_registered_ = false;
    GW::HookEntry ui_hook_entry_{};
};

}
