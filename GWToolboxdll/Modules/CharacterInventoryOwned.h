#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace QuestProgress::Archive {

inline constexpr const char* kFamilyInventoryBag = "inventory_bag";
inline constexpr const char* kFamilyEquipmentState = "equipment_state";
inline constexpr const char* kFamilyCharacterGold = "character_gold";
inline constexpr const char* kFamilyItemObservation = "item_observation";
inline constexpr const char* kFamilyInventoryChange = "inventory_change";

enum class OwnedSlotPresence : uint8_t {
    Present = 0,
    Empty = 1,
    Unknown = 2
};

enum class OwnedBagAvailability : uint8_t {
    Available = 0,
    Absent = 1,
    NotLoaded = 2,
    Unavailable = 3
};

struct OwnedEncodedText {
    bool available = false;
    bool truncated = false;
    size_t source_unit_count = 0;
    std::u16string units;
};

struct OwnedItemDescriptor {
    uint32_t item_id = 0;
    uint32_t agent_id = 0;
    uint32_t model_id = 0;
    uint32_t model_file_id = 0;
    uint32_t quantity = 0;
    uint32_t quantity_extension_raw = 0;
    bool quantity_extension_resolved = false;
    uint32_t type = 0;
    uint32_t interaction = 0;
    uint32_t value = 0;
    uint8_t dye_tint = 0;
    uint8_t dye1 = 0;
    uint8_t dye2 = 0;
    uint8_t dye3 = 0;
    uint8_t dye4 = 0;
    uint8_t equipped = 0;
    uint8_t profession = 0;
    uint8_t slot = 0;
    std::vector<uint32_t> modifiers;
    bool modifiers_incomplete = false;
    uint32_t modifiers_source_count = 0;
    OwnedEncodedText name_enc;
    OwnedEncodedText complete_name_enc;
    OwnedEncodedText single_item_name;
    OwnedEncodedText info_string;
    OwnedEncodedText customized;
    std::string item_incarnation;
};

struct OwnedBagSlot {
    uint32_t slot_index = 0;
    OwnedSlotPresence presence = OwnedSlotPresence::Unknown;
    std::optional<OwnedItemDescriptor> item;
};

struct OwnedInventoryBagSnapshot {
    std::string bag_key;
    uint32_t bag_index = 0;
    uint32_t bag_type = 0;
    uint32_t capacity = 0;
    uint32_t items_count = 0;
    uint32_t container_item_id = 0;
    OwnedBagAvailability availability = OwnedBagAvailability::Unavailable;
    bool complete = false;
    std::string observed_at;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    std::vector<OwnedBagSlot> slots;
};

struct OwnedEquipmentStateSnapshot {
    std::string observed_at;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    OwnedBagAvailability availability = OwnedBagAvailability::Unavailable;
    bool complete = false;
    uint32_t active_weapon_set = 0;
    std::optional<OwnedItemDescriptor> bundle;
    std::vector<OwnedBagSlot> equipped_slots;
    struct WeaponSetOwned {
        std::optional<OwnedItemDescriptor> weapon;
        std::optional<OwnedItemDescriptor> offhand;
    };
    WeaponSetOwned weapon_sets[4]{};
};

struct OwnedCharacterGoldSnapshot {
    std::string observed_at;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    bool value_available = false;
    uint32_t gold_character = 0;
    std::string meaning = "absolute_observed";
};

struct OwnedItemObservationEvent {
    std::string event_id;
    std::string observed_at;
    std::chrono::steady_clock::time_point observed_steady{};
    std::string account_uuid;
    std::string character_uuid;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    std::string observation_kind;
    std::string callback_phase;
    std::string source_name;
    std::string meaning = "raw_evidence";
    bool intent = false;
    bool outcome = false;
    uint32_t item_id = 0;
    uint32_t agent_id = 0;
    uint32_t bag_index = 0;
    uint32_t slot_id = 0;
    uint32_t quantity = 0;
    int64_t gold_delta = 0;
    bool gold_delta_known = false;
    uint32_t gold_absolute = 0;
    bool gold_absolute_known = false;
    std::optional<OwnedItemDescriptor> item;
    std::string detail_json;
};

struct OwnedInventoryChangeEvent {
    std::string event_id;
    std::string observed_at;
    std::string capture_session_id;
    uint64_t session_generation = 0;
    uint64_t map_epoch = 0;
    std::optional<uint32_t> map_id;
    std::string change_kind;
    std::string bag_key;
    uint32_t slot_index = 0;
    std::string before_ref;
    std::string after_ref;
    std::optional<OwnedItemDescriptor> before_item;
    std::optional<OwnedItemDescriptor> after_item;
};

[[nodiscard]] std::string SlotPresenceName(OwnedSlotPresence value);
[[nodiscard]] std::string BagAvailabilityName(OwnedBagAvailability value);

}
