#pragma once

#include <Modules/CharacterInventoryOwned.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace QuestProgress::Archive {

inline constexpr const char* kFamilyAccountStorageBag = "account_storage_bag";
inline constexpr const char* kFamilyAccountStorageGold = "account_storage_gold";
inline constexpr const char* kFamilyAccountStorageStatus = "account_storage_status";

inline constexpr size_t kAccountStorageMaxPendingStatus = 32;
inline constexpr size_t kAccountStoragePaneCount = 14;
inline constexpr size_t kAccountStorageMaxSlotsPerBag = 256;

enum class AccountStorageLoadState : uint8_t {
    NotLoaded = 0,
    Locked = 1,
    Partial = 2,
    KnownEmpty = 3,
    Loaded = 4
};

[[nodiscard]] inline const char* AccountStorageLoadStateName(AccountStorageLoadState state)
{
    switch (state) {
        case AccountStorageLoadState::NotLoaded:
            return "not_loaded";
        case AccountStorageLoadState::Locked:
            return "locked";
        case AccountStorageLoadState::Partial:
            return "partial";
        case AccountStorageLoadState::KnownEmpty:
            return "known_empty";
        case AccountStorageLoadState::Loaded:
            return "loaded";
    }
    return "not_loaded";
}

struct OwnedAccountStorageBagSnapshot {
    OwnedInventoryBagSnapshot bag{};
    AccountStorageLoadState load_state = AccountStorageLoadState::NotLoaded;
};

struct OwnedAccountStorageGoldSnapshot {
    std::string observed_at;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    AccountStorageLoadState load_state = AccountStorageLoadState::NotLoaded;
    bool value_available = false;
    uint32_t gold_storage = 0;
    std::string meaning = "absolute_observed";
};

struct OwnedAccountStorageStatusSnapshot {
    std::string observed_at;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    AccountStorageLoadState overall = AccountStorageLoadState::NotLoaded;
    bool previously_seen_retained = false;
    uint32_t storage_panes_unlocked_mask = 0;
    uint32_t panes_loaded = 0;
    uint32_t panes_not_loaded = 0;
    uint32_t panes_locked = 0;
    uint32_t panes_known_empty = 0;
    uint32_t panes_partial = 0;
    bool materials_loaded = false;
    bool gold_loaded = false;
    bool overflow_signaled = false;
};

struct AccountStorageBagSampleFacts {
    bool inventory_present = false;
    bool pane_unlocked = false;
    bool bag_pointer_present = false;
    uint32_t items_count = 0;
    uint32_t capacity = 0;
    bool capacity_truncated = false;
    uint32_t slots_present = 0;
    uint32_t slots_unknown = 0;
};

struct AccountStorageGoldSampleFacts {
    bool inventory_present = false;
    bool storage_gold_evidence = false;
    uint32_t gold_storage = 0;
};

}
