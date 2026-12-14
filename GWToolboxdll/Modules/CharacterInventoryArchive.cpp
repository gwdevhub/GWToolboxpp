#include <Modules/CharacterInventoryArchive.h>
#include <Modules/CharacterArchiveCodec.h>
#include <Modules/CharacterItemCorrelationBridge.h>
#include <Modules/QuestProgressJsonCodec.h>

#include <Windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <share.h>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace QuestProgress::Archive {
namespace {

std::string Escape(std::string_view value)
{
    return EscapeJsonString(value);
}

std::string HexEncoded(const OwnedEncodedText& text)
{
    if (!text.available) {
        return {};
    }
    return EncodeContentToLeHex(text.units);
}

void AppendEncodedField(std::ostringstream& out, std::string_view key, const OwnedEncodedText& text)
{
    out << ",\"" << key << "\":{\"available\":" << (text.available ? "true" : "false")
        << ",\"truncated\":" << (text.truncated ? "true" : "false")
        << ",\"sourceUnitCount\":" << text.source_unit_count
        << ",\"encodedContentUnits\":" << text.units.size()
        << ",\"encodedContentHex\":\"" << Escape(HexEncoded(text)) << "\"}";
}

void AppendItemJson(std::ostringstream& out, const OwnedItemDescriptor& item)
{
    out << "{\"itemId\":" << item.item_id << ",\"agentId\":" << item.agent_id
        << ",\"modelId\":" << item.model_id << ",\"modelFileId\":" << item.model_file_id
        << ",\"quantity\":" << item.quantity
        << ",\"quantityExtensionRaw\":" << item.quantity_extension_raw
        << ",\"quantityExtensionResolved\":" << (item.quantity_extension_resolved ? "true" : "false")
        << ",\"type\":" << item.type << ",\"interaction\":" << item.interaction
        << ",\"value\":" << item.value << ",\"dyeTint\":" << static_cast<unsigned>(item.dye_tint)
        << ",\"dye1\":" << static_cast<unsigned>(item.dye1)
        << ",\"dye2\":" << static_cast<unsigned>(item.dye2)
        << ",\"dye3\":" << static_cast<unsigned>(item.dye3)
        << ",\"dye4\":" << static_cast<unsigned>(item.dye4)
        << ",\"equipped\":" << static_cast<unsigned>(item.equipped)
        << ",\"profession\":" << static_cast<unsigned>(item.profession)
        << ",\"slot\":" << static_cast<unsigned>(item.slot)
        << ",\"itemIncarnation\":\"" << Escape(item.item_incarnation) << "\""
        << ",\"modifiersIncomplete\":" << (item.modifiers_incomplete ? "true" : "false")
        << ",\"modifiersSourceCount\":" << item.modifiers_source_count
        << ",\"modifiers\":[";
    for (size_t i = 0; i < item.modifiers.size(); ++i) {
        if (i) {
            out << ',';
        }
        out << item.modifiers[i];
    }
    out << "]";
    AppendEncodedField(out, "nameEnc", item.name_enc);
    AppendEncodedField(out, "completeNameEnc", item.complete_name_enc);
    AppendEncodedField(out, "singleItemName", item.single_item_name);
    AppendEncodedField(out, "infoString", item.info_string);
    AppendEncodedField(out, "customized", item.customized);
    out << "}";
}

void AppendOptionalItem(std::ostringstream& out, std::string_view key, const std::optional<OwnedItemDescriptor>& item)
{
    out << ",\"" << key << "\":";
    if (!item) {
        out << "null";
        return;
    }
    AppendItemJson(out, *item);
}

void AppendSlotJson(std::ostringstream& out, const OwnedBagSlot& slot)
{
    out << "{\"slotIndex\":" << slot.slot_index
        << ",\"presence\":\"" << Escape(SlotPresenceName(slot.presence)) << "\"";
    AppendOptionalItem(out, "item", slot.item);
    out << "}";
}

std::string OptionalMapJson(const std::optional<uint32_t>& map_id)
{
    if (!map_id) {
        return "null";
    }
    return std::to_string(*map_id);
}

InventoryArchiveIngestResult FromEnqueue(const ArchiveEnqueueResult& r)
{
    InventoryArchiveIngestResult out;
    if (r.accepted) {
        out.accepted = 1;
    }
    else if (r.duplicate_suppressed) {
        out.suppressed = 1;
    }
    else if (r.gap_recorded) {
        out.gaps = 1;
        out.rejected = 1;
    }
    else {
        out.rejected = 1;
    }
    return out;
}

} // namespace

std::string SlotPresenceName(OwnedSlotPresence value)
{
    switch (value) {
    case OwnedSlotPresence::Present:
        return "present";
    case OwnedSlotPresence::Empty:
        return "empty";
    case OwnedSlotPresence::Unknown:
        return "unknown";
    }
    return "unknown";
}

std::string BagAvailabilityName(OwnedBagAvailability value)
{
    switch (value) {
    case OwnedBagAvailability::Available:
        return "available";
    case OwnedBagAvailability::Absent:
        return "absent";
    case OwnedBagAvailability::NotLoaded:
        return "not_loaded";
    case OwnedBagAvailability::Unavailable:
        return "unavailable";
    }
    return "unavailable";
}

std::string BuildInventoryBagPayloadJson(const OwnedInventoryBagSnapshot& snap)
{
    std::ostringstream out;
    out << "{\"bagKey\":\"" << Escape(snap.bag_key) << "\""
        << ",\"bagIndex\":" << snap.bag_index
        << ",\"bagType\":" << snap.bag_type
        << ",\"capacity\":" << snap.capacity
        << ",\"itemsCount\":" << snap.items_count
        << ",\"containerItemId\":" << snap.container_item_id
        << ",\"availability\":\"" << Escape(BagAvailabilityName(snap.availability)) << "\""
        << ",\"complete\":" << (snap.complete ? "true" : "false")
        << ",\"captureSessionId\":\"" << Escape(snap.capture_session_id) << "\""
        << ",\"sessionGeneration\":" << snap.session_generation
        << ",\"mapEpoch\":" << snap.map_epoch
        << ",\"mapId\":" << OptionalMapJson(snap.map_id)
        << ",\"slots\":[";
    for (size_t i = 0; i < snap.slots.size(); ++i) {
        if (i) {
            out << ',';
        }
        AppendSlotJson(out, snap.slots[i]);
    }
    out << "]}";
    return out.str();
}

std::string BuildEquipmentStatePayloadJson(const OwnedEquipmentStateSnapshot& snap)
{
    std::ostringstream out;
    out << "{\"availability\":\"" << Escape(BagAvailabilityName(snap.availability)) << "\""
        << ",\"complete\":" << (snap.complete ? "true" : "false")
        << ",\"activeWeaponSet\":" << snap.active_weapon_set
        << ",\"captureSessionId\":\"" << Escape(snap.capture_session_id) << "\""
        << ",\"sessionGeneration\":" << snap.session_generation
        << ",\"mapEpoch\":" << snap.map_epoch
        << ",\"mapId\":" << OptionalMapJson(snap.map_id);
    AppendOptionalItem(out, "bundle", snap.bundle);
    out << ",\"equippedSlots\":[";
    for (size_t i = 0; i < snap.equipped_slots.size(); ++i) {
        if (i) {
            out << ',';
        }
        AppendSlotJson(out, snap.equipped_slots[i]);
    }
    out << "],\"weaponSets\":[";
    for (size_t i = 0; i < 4; ++i) {
        if (i) {
            out << ',';
        }
        out << "{\"index\":" << i;
        AppendOptionalItem(out, "weapon", snap.weapon_sets[i].weapon);
        AppendOptionalItem(out, "offhand", snap.weapon_sets[i].offhand);
        out << "}";
    }
    out << "]}";
    return out.str();
}

std::string BuildCharacterGoldPayloadJson(const OwnedCharacterGoldSnapshot& snap)
{
    std::ostringstream out;
    out << "{\"valueAvailable\":" << (snap.value_available ? "true" : "false")
        << ",\"goldCharacter\":" << snap.gold_character
        << ",\"meaning\":\"" << Escape(snap.meaning) << "\""
        << ",\"captureSessionId\":\"" << Escape(snap.capture_session_id) << "\""
        << ",\"sessionGeneration\":" << snap.session_generation
        << ",\"mapEpoch\":" << snap.map_epoch
        << ",\"mapId\":" << OptionalMapJson(snap.map_id) << "}";
    return out.str();
}

std::string BuildItemObservationPayloadJson(const OwnedItemObservationEvent& ev)
{
    std::ostringstream out;
    out << "{\"observationKind\":\"" << Escape(ev.observation_kind) << "\""
        << ",\"callbackPhase\":\"" << Escape(ev.callback_phase) << "\""
        << ",\"sourceName\":\"" << Escape(ev.source_name) << "\""
        << ",\"meaning\":\"" << Escape(ev.meaning) << "\""
        << ",\"intent\":" << (ev.intent ? "true" : "false")
        << ",\"outcome\":" << (ev.outcome ? "true" : "false")
        << ",\"itemId\":" << ev.item_id
        << ",\"agentId\":" << ev.agent_id
        << ",\"bagIndex\":" << ev.bag_index
        << ",\"slotId\":" << ev.slot_id
        << ",\"quantity\":" << ev.quantity
        << ",\"goldDeltaKnown\":" << (ev.gold_delta_known ? "true" : "false")
        << ",\"goldDelta\":" << ev.gold_delta
        << ",\"goldAbsoluteKnown\":" << (ev.gold_absolute_known ? "true" : "false")
        << ",\"goldAbsolute\":" << ev.gold_absolute
        << ",\"captureSessionId\":\"" << Escape(ev.capture_session_id) << "\""
        << ",\"sessionGeneration\":" << ev.session_generation
        << ",\"mapEpoch\":" << ev.map_epoch
        << ",\"mapId\":" << OptionalMapJson(ev.map_id)
        << ",\"detailJson\":" << (ev.detail_json.empty() ? "null" : ev.detail_json);
    AppendOptionalItem(out, "item", ev.item);
    out << "}";
    return out.str();
}

std::string BuildInventoryChangePayloadJson(const OwnedInventoryChangeEvent& ev)
{
    std::ostringstream out;
    out << "{\"changeKind\":\"" << Escape(ev.change_kind) << "\""
        << ",\"bagKey\":\"" << Escape(ev.bag_key) << "\""
        << ",\"slotIndex\":" << ev.slot_index
        << ",\"beforeRef\":\"" << Escape(ev.before_ref) << "\""
        << ",\"afterRef\":\"" << Escape(ev.after_ref) << "\""
        << ",\"captureSessionId\":\"" << Escape(ev.capture_session_id) << "\""
        << ",\"sessionGeneration\":" << ev.session_generation
        << ",\"mapEpoch\":" << ev.map_epoch
        << ",\"mapId\":" << OptionalMapJson(ev.map_id);
    AppendOptionalItem(out, "beforeItem", ev.before_item);
    AppendOptionalItem(out, "afterItem", ev.after_item);
    out << "}";
    return out.str();
}

bool InventoryBagsComparableForDiff(
    const OwnedInventoryBagSnapshot& before,
    const OwnedInventoryBagSnapshot& after)
{
    return before.bag_key == after.bag_key && before.capture_session_id == after.capture_session_id
        && before.session_generation == after.session_generation && before.map_epoch == after.map_epoch
        && before.availability == OwnedBagAvailability::Available
        && after.availability == OwnedBagAvailability::Available && before.complete && after.complete;
}

bool IsPlausibleGamePointer(const void* p, size_t alignment)
{
    const auto addr = reinterpret_cast<uintptr_t>(p);
    if (addr < 0x10000u || alignment == 0) {
        return false;
    }
    return (addr % alignment) == 0;
}

namespace {

#if defined(_MSC_VER)
bool CopyU32RangeSehn(const uint32_t* src, uint32_t count, uint32_t* dst)
{
    __try {
        for (uint32_t i = 0; i < count; ++i) {
            dst[i] = src[i];
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CopyChar16RangeSehn(const char16_t* src, size_t max_units, char16_t* dst, size_t* out_len, bool* hit_cap)
{
    __try {
        size_t i = 0;
        while (i < max_units && src[i] != 0) {
            dst[i] = src[i];
            ++i;
        }
        *out_len = i;
        *hit_cap = i == max_units && src[i] != 0;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        *out_len = 0;
        *hit_cap = false;
        return false;
    }
}
#else
bool CopyU32RangeSehn(const uint32_t* src, uint32_t count, uint32_t* dst)
{
    for (uint32_t i = 0; i < count; ++i) {
        dst[i] = src[i];
    }
    return true;
}

bool CopyChar16RangeSehn(const char16_t* src, size_t max_units, char16_t* dst, size_t* out_len, bool* hit_cap)
{
    size_t i = 0;
    while (i < max_units && src[i] != 0) {
        dst[i] = src[i];
        ++i;
    }
    *out_len = i;
    *hit_cap = i == max_units && src[i] != 0;
    return true;
}
#endif

} // namespace

OwnedEncodedText CopyEncodedTextBounded(const char16_t* text, size_t max_units)
{
    OwnedEncodedText out;
    if (!text) {
        return out;
    }
    if (!IsPlausibleGamePointer(text)) {
        out.available = false;
        out.truncated = true;
        out.source_unit_count = 0;
        return out;
    }
    if (max_units == 0) {
        out.available = true;
        out.truncated = true;
        return out;
    }
    std::vector<char16_t> buf(max_units);
    size_t len = 0;
    bool hit_cap = false;
    if (!CopyChar16RangeSehn(text, max_units, buf.data(), &len, &hit_cap)) {
        out.available = false;
        out.truncated = true;
        out.source_unit_count = 0;
        return out;
    }
    out.available = true;
    out.units.assign(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(len));
    out.truncated = hit_cap;
    out.source_unit_count = len;
    return out;
}

OwnedEncodedText CopyEncodedTextBounded(const wchar_t* text, size_t max_units)
{
    return CopyEncodedTextBounded(reinterpret_cast<const char16_t*>(text), max_units);
}

void AppendModifiersBounded(
    OwnedItemDescriptor& out,
    const uint32_t* mods,
    uint32_t mod_count,
    size_t max_modifiers)
{
    out.modifiers.clear();
    out.modifiers_source_count = mod_count;
    if (mod_count == 0) {
        out.modifiers_incomplete = false;
        return;
    }
    if (!IsPlausibleGamePointer(mods)) {
        out.modifiers_incomplete = true;
        return;
    }
    out.modifiers_incomplete = mod_count > max_modifiers;
    const auto n = mod_count < max_modifiers ? mod_count : static_cast<uint32_t>(max_modifiers);
    std::vector<uint32_t> buf(n);
    if (!CopyU32RangeSehn(mods, n, buf.data())) {
        out.modifiers_incomplete = true;
        return;
    }
    out.modifiers = std::move(buf);
}

bool IsGroundItemAgentPacket(uint32_t type, uint32_t unk3)
{
    return type == 4 && unk3 == 0;
}

bool ItemDescriptorHasTruncation(const OwnedItemDescriptor& item)
{
    return item.modifiers_incomplete || item.name_enc.truncated || item.complete_name_enc.truncated
        || item.single_item_name.truncated || item.info_string.truncated || item.customized.truncated;
}

size_t EstimateOwnedItemBytes(const OwnedItemDescriptor& item)
{
    return 128 + item.modifiers.size() * 8 + item.item_incarnation.size()
        + item.name_enc.units.size() * 2 + item.complete_name_enc.units.size() * 2
        + item.single_item_name.units.size() * 2 + item.info_string.units.size() * 2
        + item.customized.units.size() * 2;
}

size_t EstimateOwnedEventBytes(const OwnedItemObservationEvent& ev)
{
    return 256 + ev.event_id.size() + ev.detail_json.size() + ev.observation_kind.size()
        + ev.callback_phase.size() + ev.source_name.size() + ev.meaning.size()
        + (ev.item ? EstimateOwnedItemBytes(*ev.item) : 0);
}

std::string MakeStableDiffEventId(
    std::string_view capture_session_id,
    std::string_view bag_key,
    uint32_t slot_index,
    uint32_t before_id,
    uint32_t after_id,
    uint32_t before_qty,
    uint32_t after_qty,
    uint64_t transition_token)
{
    return std::string(capture_session_id) + "|diff|" + std::string(bag_key) + "|slot="
        + std::to_string(slot_index) + "|b=" + std::to_string(before_id) + "|a="
        + std::to_string(after_id) + "|bq=" + std::to_string(before_qty) + "|aq="
        + std::to_string(after_qty) + "|t=" + std::to_string(transition_token);
}

void AppendBoundedItemIdsJson(
    std::ostringstream& out,
    std::string_view key,
    uint32_t item_count,
    const uint32_t* item_ids,
    size_t max_ids)
{
    out << "\"" << key << "\":{\"itemCount\":" << item_count << ",\"itemIds\":[";
    const auto n = item_count < max_ids ? item_count : static_cast<uint32_t>(max_ids);
    bool truncated = item_count > max_ids;
    bool copied = false;
    if (n == 0) {
        copied = true;
    }
    else if (!IsPlausibleGamePointer(item_ids)) {
        truncated = true;
    }
    else {
        std::vector<uint32_t> buf(n);
        if (CopyU32RangeSehn(item_ids, n, buf.data())) {
            for (uint32_t i = 0; i < n; ++i) {
                if (i) {
                    out << ',';
                }
                out << buf[i];
            }
            copied = true;
        }
        else {
            truncated = true;
        }
    }
    if (!copied && n > 0) {
        truncated = true;
    }
    out << "],\"truncated\":" << (truncated ? "true" : "false") << '}';
}

std::string BuildMerchantTransactDetailJson(
    uint32_t type,
    uint32_t gold_recv,
    uint32_t give_count,
    const uint32_t* give_ids,
    uint32_t recv_count,
    const uint32_t* recv_ids,
    bool payload_incomplete)
{
    std::ostringstream detail;
    detail << "{\"type\":" << type << ",\"goldRecv\":" << gold_recv << ',';
    AppendBoundedItemIdsJson(detail, "giveItemIds", give_count, give_ids, kInventoryMaxQuoteItemIds);
    detail << ',';
    AppendBoundedItemIdsJson(detail, "recvItemIds", recv_count, recv_ids, kInventoryMaxQuoteItemIds);
    detail << ",\"incomplete\":" << (payload_incomplete ? "true" : "false") << '}';
    return detail.str();
}

std::string BuildMerchantQuoteRequestDetailJson(uint32_t type, uint32_t item_id, bool payload_incomplete)
{
    std::ostringstream detail;
    detail << "{\"type\":" << type << ",\"itemId\":" << item_id << ",\"incomplete\":"
           << (payload_incomplete ? "true" : "false") << '}';
    return detail.str();
}

std::string BuildVendorQuoteDetailJson(uint32_t item_id, uint32_t price, bool payload_incomplete)
{
    std::ostringstream detail;
    detail << "{\"itemId\":" << item_id << ",\"price\":" << price << ",\"incomplete\":"
           << (payload_incomplete ? "true" : "false") << '}';
    return detail.str();
}

std::string BuildVendorTransCompleteDetailJson(uint32_t transaction_type, bool payload_incomplete)
{
    std::ostringstream detail;
    detail << "{\"transactionType\":" << transaction_type << ",\"incomplete\":"
           << (payload_incomplete ? "true" : "false") << '}';
    return detail.str();
}

std::string BuildMerchantIntentProbeLineJson(
    uint32_t ui_message,
    std::string_view observation_kind,
    std::string_view meaning,
    bool intent,
    bool outcome,
    std::string_view detail_json,
    std::string_view capture_session_id,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id)
{
    std::ostringstream line;
    line << "{\"probe\":\"merchant_intent\",\"uiMessage\":" << ui_message
         << ",\"observationKind\":\"" << Escape(observation_kind) << "\",\"meaning\":\"" << Escape(meaning)
         << "\",\"intent\":" << (intent ? "true" : "false") << ",\"outcome\":" << (outcome ? "true" : "false")
         << ",\"captureSessionId\":\"" << Escape(capture_session_id) << "\",\"mapEpoch\":" << map_epoch
         << ",\"mapId\":";
    if (map_id) {
        line << *map_id;
    }
    else {
        line << "null";
    }
    line << ",\"detailJson\":";
    if (detail_json.empty()) {
        line << "null";
    }
    else {
        line << detail_json;
    }
    line << '}';
    return line.str();
}

void AppendJsonOptionalUInt32(std::ostringstream& out, bool known, uint32_t value)
{
    if (known) {
        out << value;
    }
    else {
        out << "null";
    }
}

std::string FormatSalvageProbeUiSnapshotJson(
    bool present, uint32_t item_id, uint32_t frame_id, std::optional<uint32_t> kit_id)
{
    std::ostringstream out;
    out << "{\"present\":" << (present ? "true" : "false") << ",\"itemId\":";
    AppendJsonOptionalUInt32(out, present, item_id);
    out << ",\"frameId\":";
    AppendJsonOptionalUInt32(out, present, frame_id);
    if (kit_id.has_value()) {
        out << ",\"kitId\":";
        AppendJsonOptionalUInt32(out, present, *kit_id);
    }
    out << '}';
    return out.str();
}

std::string FormatSalvageProbeItemLookupJson(const SalvageProbeItemLookupFields& fields)
{
    std::ostringstream out;
    out << "{\"idKnown\":" << (fields.id_known ? "true" : "false") << ",\"itemId\":";
    AppendJsonOptionalUInt32(out, fields.id_known, fields.item_id);
    out << ",\"found\":" << (fields.found ? "true" : "false") << ",\"modelId\":";
    AppendJsonOptionalUInt32(out, fields.found && fields.model_known, fields.model_id);
    out << ",\"quantity\":";
    AppendJsonOptionalUInt32(out, fields.found && fields.quantity_known, fields.quantity);
    out << ",\"type\":";
    AppendJsonOptionalUInt32(out, fields.found && fields.type_known, fields.type);
    out << ",\"slot\":";
    AppendJsonOptionalUInt32(out, fields.found && fields.slot_known, fields.slot);
    out << ",\"bagIndex\":";
    AppendJsonOptionalUInt32(out, fields.found && fields.bag_known, fields.bag_index);
    out << '}';
    return out.str();
}

std::string FormatSalvageProbeLastObservedRequestJson(
    bool item_known,
    uint32_t item_id,
    bool kit_known,
    uint32_t kit_id,
    const SalvageProbeItemLookupFields& item_lookup,
    const SalvageProbeItemLookupFields& kit_lookup,
    std::string_view request_probe_observed_at,
    std::optional<bool> item_still_found)
{
    std::ostringstream out;
    out << "{\"itemId\":";
    AppendJsonOptionalUInt32(out, item_known, item_id);
    out << ",\"kitId\":";
    AppendJsonOptionalUInt32(out, kit_known, kit_id);
    out << ",\"item\":" << FormatSalvageProbeItemLookupJson(item_lookup) << ",\"kit\":"
        << FormatSalvageProbeItemLookupJson(kit_lookup);
    if (item_still_found.has_value()) {
        out << ",\"itemStillFound\":" << (*item_still_found ? "true" : "false");
    }
    out << ",\"probeRef\":";
    if (request_probe_observed_at.empty()) {
        out << "null";
    }
    else {
        out << "{\"eventKind\":\"salvage_item_request\",\"observedAt\":\"" << Escape(request_probe_observed_at)
            << "\"}";
    }
    out << '}';
    return out.str();
}

std::string BuildSalvageSessionProbeLineJson(
    std::string_view event_kind,
    std::string_view detail_json,
    std::string_view capture_session_id,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id,
    std::string_view observed_at)
{
    std::ostringstream line;
    line << "{\"probe\":\"salvage_item_link\",\"eventKind\":\"" << Escape(event_kind)
         << "\",\"captureSessionId\":\"" << Escape(capture_session_id) << "\",\"mapEpoch\":" << map_epoch
         << ",\"mapId\":";
    if (map_id) {
        line << *map_id;
    }
    else {
        line << "null";
    }
    line << ",\"observedAt\":";
    if (observed_at.empty()) {
        line << "null";
    }
    else {
        line << '"' << Escape(observed_at) << '"';
    }
    line << ",\"detail\":";
    if (detail_json.empty()) {
        line << "null";
    }
    else {
        line << detail_json;
    }
    line << '}';
    return line.str();
}

namespace {

struct MerchantIntentProbeState {
    mutable std::mutex mu;
    std::condition_variable cv;
    std::deque<std::string> queue;
    size_t queue_bytes = 0;
    size_t in_flight = 0;
    MerchantIntentProbeStats stats{};
    std::filesystem::path path;
    std::function<bool(std::string_view)> test_sink;
    std::thread worker;
    std::atomic<bool> cancel_io{false};
    bool stop = false;
    bool started = false;
    bool join_pending = false;
};

MerchantIntentProbeState& ProbeState()
{
    static MerchantIntentProbeState state;
    return state;
}

bool DefaultProbeWriteLine(const std::filesystem::path& path, std::string_view line)
{
    if (path.empty() || line.empty() || ProbeState().cancel_io.load(std::memory_order_acquire)) {
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ProbeState().cancel_io.load(std::memory_order_acquire)) {
        return false;
    }
    if (FILE* f = _wfsopen(path.c_str(), L"a", _SH_DENYNO)) {
        if (ProbeState().cancel_io.load(std::memory_order_acquire)) {
            fclose(f);
            return false;
        }
        const auto wrote = fwrite(line.data(), 1, line.size(), f);
        const auto nl = fputc('\n', f);
        const auto closed = fclose(f);
        return wrote == line.size() && nl == '\n' && closed == 0;
    }
    return false;
}

void MerchantIntentProbeWorkerLoop()
{
    auto& st = ProbeState();
    for (;;) {
        std::string line;
        std::filesystem::path path;
        std::function<bool(std::string_view)> sink;
        {
            std::unique_lock lock(st.mu);
            st.cv.wait(lock, [&] { return st.stop || !st.queue.empty(); });
            if (st.stop) {
                return;
            }
            line = std::move(st.queue.front());
            st.queue.pop_front();
            st.queue_bytes -= line.size();
            st.stats.pending_lines = st.queue.size();
            st.stats.pending_bytes = st.queue_bytes;
            ++st.in_flight;
            path = st.path;
            sink = st.test_sink;
        }
        bool ok = false;
        if (sink) {
            ok = sink(line);
        }
        else {
            ok = DefaultProbeWriteLine(path, line);
        }
        {
            std::scoped_lock lock(st.mu);
            if (ok) {
                ++st.stats.written_lines;
            }
            else {
                ++st.stats.write_failures;
            }
            --st.in_flight;
            st.cv.notify_all();
        }
    }
}

void MerchantIntentProbeEnsureStartedLocked(MerchantIntentProbeState& st)
{
    if (st.join_pending || st.worker.joinable()) {
        return;
    }
    if (st.started) {
        return;
    }
    st.stop = false;
    st.cancel_io.store(false, std::memory_order_release);
    st.worker = std::thread(MerchantIntentProbeWorkerLoop);
    st.started = true;
}

[[nodiscard]] bool MerchantIntentProbeJoinWorker(MerchantIntentProbeState& st, DWORD timeout_ms)
{
    void* handle = nullptr;
    {
        std::scoped_lock lock(st.mu);
        if (!st.worker.joinable()) {
            st.started = false;
            st.join_pending = false;
            return true;
        }
        handle = st.worker.native_handle();
    }
    const auto wait = WaitForSingleObject(handle, timeout_ms);
    std::scoped_lock lock(st.mu);
    if (!st.worker.joinable()) {
        st.started = false;
        st.join_pending = false;
        return true;
    }
    if (wait == WAIT_OBJECT_0) {
        st.worker.join();
        st.started = false;
        st.join_pending = false;
        return true;
    }
    if (!st.join_pending) {
        ++st.stats.shutdown_join_timeouts;
    }
    st.join_pending = true;
    return false;
}

} // namespace

void MerchantIntentProbeConfigurePath(const std::filesystem::path& jsonl_path)
{
    auto& st = ProbeState();
    bool needs_join = false;
    {
        std::scoped_lock lock(st.mu);
        needs_join = st.join_pending || st.worker.joinable();
    }
    if (needs_join) {
        (void)MerchantIntentProbeJoinWorker(st, 0);
    }
    std::scoped_lock lock(st.mu);
    st.path = jsonl_path;
    if (!st.join_pending && !st.worker.joinable()) {
        st.stop = false;
        st.cancel_io.store(false, std::memory_order_release);
        st.started = false;
    }
}

bool MerchantIntentProbeEnqueue(std::string line)
{
    if (line.empty()) {
        return false;
    }
    auto& st = ProbeState();
    std::scoped_lock lock(st.mu);
    if (st.stop || st.join_pending) {
        ++st.stats.dropped_saturated;
        return false;
    }
    if (line.size() > kMerchantIntentProbeMaxLineBytes) {
        ++st.stats.dropped_oversized;
        return false;
    }
    if (st.queue.size() >= kMerchantIntentProbeMaxPendingLines
        || st.queue_bytes + line.size() > kMerchantIntentProbeMaxPendingBytes) {
        ++st.stats.dropped_saturated;
        return false;
    }
    st.queue_bytes += line.size();
    st.queue.push_back(std::move(line));
    st.stats.pending_lines = st.queue.size();
    st.stats.pending_bytes = st.queue_bytes;
    MerchantIntentProbeEnsureStartedLocked(st);
    if (!st.started) {
        st.queue.clear();
        st.queue_bytes = 0;
        st.stats.pending_lines = 0;
        st.stats.pending_bytes = 0;
        ++st.stats.dropped_saturated;
        return false;
    }
    st.cv.notify_one();
    return true;
}

bool MerchantIntentProbeShutdown()
{
    auto& st = ProbeState();
    {
        std::scoped_lock lock(st.mu);
        st.stop = true;
        st.cancel_io.store(true, std::memory_order_release);
        if (!st.queue.empty()) {
            st.stats.discarded_on_shutdown += st.queue.size();
            st.queue.clear();
            st.queue_bytes = 0;
            st.stats.pending_lines = 0;
            st.stats.pending_bytes = 0;
        }
        if (!st.started && !st.worker.joinable()) {
            st.join_pending = false;
            return true;
        }
    }
    st.cv.notify_all();
    return MerchantIntentProbeJoinWorker(st, kMerchantIntentProbeShutdownJoinMs);
}

bool MerchantIntentProbeTryJoin(uint32_t timeout_ms)
{
    return MerchantIntentProbeJoinWorker(ProbeState(), timeout_ms);
}

bool MerchantIntentProbeUnloadAllowed()
{
    auto& st = ProbeState();
    std::scoped_lock lock(st.mu);
    return !st.join_pending && !st.worker.joinable();
}

bool MerchantIntentProbeCancelRequested()
{
    return ProbeState().cancel_io.load(std::memory_order_acquire);
}

MerchantIntentProbeStats MerchantIntentProbeStatsSnapshot()
{
    auto& st = ProbeState();
    std::scoped_lock lock(st.mu);
    auto snap = st.stats;
    snap.pending_lines = st.queue.size();
    snap.pending_bytes = st.queue_bytes;
    return snap;
}

void MerchantIntentProbeResetForTests()
{
    auto& st = ProbeState();
    {
        std::scoped_lock lock(st.mu);
        st.stop = true;
        st.cancel_io.store(true, std::memory_order_release);
        st.queue.clear();
        st.queue_bytes = 0;
        st.stats.pending_lines = 0;
        st.stats.pending_bytes = 0;
    }
    st.cv.notify_all();
    if (!MerchantIntentProbeJoinWorker(st, 5000)) {
        std::scoped_lock lock(st.mu);
        if (st.worker.joinable()) {
            st.worker.join();
            st.started = false;
            st.join_pending = false;
        }
    }
    std::scoped_lock lock(st.mu);
    st.path.clear();
    st.test_sink = {};
    st.stats = {};
    st.stop = false;
    st.cancel_io.store(false, std::memory_order_release);
    st.in_flight = 0;
}

void MerchantIntentProbeInstallSinkForTests(std::function<bool(std::string_view)> sink)
{
    auto& st = ProbeState();
    std::scoped_lock lock(st.mu);
    st.test_sink = std::move(sink);
}

void MerchantIntentProbeWaitIdleForTests()
{
    auto& st = ProbeState();
    std::unique_lock lock(st.mu);
    st.cv.wait(lock, [&] { return st.queue.empty() && st.in_flight == 0; });
}

std::string BuildOwnerUpdateDetailJson(float seconds_reserved)
{
    std::ostringstream detail;
    detail << "{\"secondsReserved\":" << seconds_reserved << '}';
    return detail.str();
}

std::string BuildSalvageSessionDetailJson(
    uint32_t salvage_session_id,
    uint32_t item_id,
    uint32_t salvagable_count,
    const uint32_t* salvagable_item_ids)
{
    constexpr size_t kStoCSalvagableIdSlots = 3;
    std::ostringstream detail;
    detail << "{\"salvageSessionId\":" << salvage_session_id << ",\"salvagableCount\":" << salvagable_count
           << ",\"itemId\":" << item_id << ',';
    AppendBoundedItemIdsJson(
        detail, "salvagableItemIds", salvagable_count, salvagable_item_ids, kStoCSalvagableIdSlots);
    detail << '}';
    return detail.str();
}

bool SalvageUiReflectsIncomingStart(
    const SalvageUiSnapshot& ui_before_packet,
    const SalvageUiSnapshot& ui_after_packet)
{
    if (!ui_after_packet.present || ui_after_packet.item_id == 0) {
        return false;
    }
    if (!ui_before_packet.present) {
        return true;
    }
    if (ui_before_packet.item_id != ui_after_packet.item_id) {
        return true;
    }
    return false;
}

uint32_t ResolveSalvageStartObservationItemId(
    uint32_t packet_item_id,
    const SalvageUiSnapshot& ui_before_packet,
    const SalvageUiSnapshot& ui_after_packet)
{
    if (SalvageUiReflectsIncomingStart(ui_before_packet, ui_after_packet)) {
        return ui_after_packet.item_id;
    }
    return packet_item_id;
}

uint32_t ResolveSalvageTerminalObservationItemId(uint32_t packet_item_id)
{
    return packet_item_id;
}

std::vector<OwnedInventoryChangeEvent> DiffInventoryBags(
    const OwnedInventoryBagSnapshot& before,
    const OwnedInventoryBagSnapshot& after,
    uint64_t transition_token)
{
    std::vector<OwnedInventoryChangeEvent> out;
    if (!InventoryBagsComparableForDiff(before, after)) {
        return out;
    }
    const auto max_slots = before.slots.size() > after.slots.size() ? before.slots.size() : after.slots.size();
    for (size_t i = 0; i < max_slots; ++i) {
        const OwnedBagSlot empty_before{static_cast<uint32_t>(i), OwnedSlotPresence::Unknown, std::nullopt};
        const OwnedBagSlot empty_after{static_cast<uint32_t>(i), OwnedSlotPresence::Unknown, std::nullopt};
        const auto& b = i < before.slots.size() ? before.slots[i] : empty_before;
        const auto& a = i < after.slots.size() ? after.slots[i] : empty_after;
        const auto before_id = b.item ? b.item->item_id : 0u;
        const auto after_id = a.item ? a.item->item_id : 0u;
        const auto before_qty = b.item ? b.item->quantity : 0u;
        const auto after_qty = a.item ? a.item->quantity : 0u;
        if (b.presence == a.presence && before_id == after_id && before_qty == after_qty) {
            continue;
        }
        OwnedInventoryChangeEvent ev;
        ev.event_id = MakeStableDiffEventId(
            after.capture_session_id, after.bag_key, static_cast<uint32_t>(i), before_id, after_id, before_qty,
            after_qty, transition_token);
        ev.observed_at = after.observed_at;
        ev.capture_session_id = after.capture_session_id;
        ev.session_generation = after.session_generation;
        ev.map_epoch = after.map_epoch;
        ev.map_id = after.map_id;
        ev.bag_key = after.bag_key;
        ev.slot_index = static_cast<uint32_t>(i);
        ev.before_item = b.item;
        ev.after_item = a.item;
        if (b.presence != OwnedSlotPresence::Present && a.presence == OwnedSlotPresence::Present) {
            ev.change_kind = "slot_gained";
        }
        else if (b.presence == OwnedSlotPresence::Present && a.presence != OwnedSlotPresence::Present) {
            ev.change_kind = "slot_lost";
        }
        else if (before_id == after_id && before_qty != after_qty) {
            ev.change_kind = "quantity_changed";
        }
        else {
            ev.change_kind = "slot_changed";
        }
        ev.before_ref = before.bag_key + "#" + std::to_string(i) + "@" + before.observed_at;
        ev.after_ref = after.bag_key + "#" + std::to_string(i) + "@" + after.observed_at;
        out.push_back(std::move(ev));
    }
    return out;
}

InventoryArchiveIngestResult IngestInventoryBagSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedInventoryBagSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline)
{
    const auto availability = BagAvailabilityName(snap.availability);
    const auto payload = BuildInventoryBagPayloadJson(snap);
    return FromEnqueue(archive.EnqueueStateSnapshot(
        kFamilyInventoryBag, account_uuid, character_uuid, snap.observed_at, source, confidence, availability,
        payload, snap.map_id, "unknown", force_baseline, snap.bag_key));
}

InventoryArchiveIngestResult IngestEquipmentStateSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedEquipmentStateSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline)
{
    const auto availability = BagAvailabilityName(snap.availability);
    const auto payload = BuildEquipmentStatePayloadJson(snap);
    return FromEnqueue(archive.EnqueueStateSnapshot(
        kFamilyEquipmentState, account_uuid, character_uuid, snap.observed_at, source, confidence, availability,
        payload, snap.map_id, "unknown", force_baseline, "equipment"));
}

InventoryArchiveIngestResult IngestCharacterGoldSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedCharacterGoldSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline)
{
    const auto availability = snap.value_available ? "available" : "unavailable";
    const auto payload = BuildCharacterGoldPayloadJson(snap);
    return FromEnqueue(archive.EnqueueStateSnapshot(
        kFamilyCharacterGold, account_uuid, character_uuid, snap.observed_at, source, confidence, availability,
        payload, snap.map_id, "unknown", force_baseline, "gold"));
}

InventoryArchiveIngestResult IngestItemObservationEvent(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedItemObservationEvent& ev,
    std::string_view confidence)
{
    const auto payload = BuildItemObservationPayloadJson(ev);
    return FromEnqueue(archive.EnqueueDistinctEvent(
        kFamilyItemObservation, account_uuid, character_uuid, ev.observed_at, ev.source_name, confidence, payload,
        ev.map_id, "unknown", ev.event_id));
}

InventoryArchiveIngestResult IngestInventoryChangeEvent(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedInventoryChangeEvent& ev,
    std::string_view confidence)
{
    const auto payload = BuildInventoryChangePayloadJson(ev);
    return FromEnqueue(archive.EnqueueDistinctEvent(
        kFamilyInventoryChange, account_uuid, character_uuid, ev.observed_at, "inventory_diff", confidence,
        payload, ev.map_id, "unknown", ev.event_id));
}

void InventoryObservationRuntime::SetArchive(CharacterArchiveService* archive)
{
    archive_ = archive;
}

void InventoryObservationRuntime::SetCorrelationBridge(ItemCorrelationBridge* bridge)
{
    correlation_ = bridge;
}

void InventoryObservationRuntime::TickCorrelation(std::chrono::steady_clock::time_point now)
{
    if (correlation_) {
        correlation_->Update(now);
    }
}

void InventoryObservationRuntime::SetIdentity(
    std::string_view account_uuid,
    std::string_view character_uuid,
    std::string_view capture_session_id,
    uint64_t session_generation,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id)
{
    const bool changed = account_uuid_ != account_uuid || character_uuid_ != character_uuid
        || capture_session_id_ != capture_session_id || session_generation_ != session_generation
        || map_epoch_ != map_epoch;
    if (changed) {
        InvalidateForIdentityChange();
    }
    account_uuid_.assign(account_uuid);
    character_uuid_.assign(character_uuid);
    capture_session_id_.assign(capture_session_id);
    session_generation_ = session_generation;
    map_epoch_ = map_epoch;
    map_id_ = map_id;
}

void InventoryObservationRuntime::Enable()
{
    hooks_enabled_ = true;
    force_baseline_pending_ = true;
    MarkAllCharacterBagsDirty();
    gold_dirty_ = true;
    equipment_dirty_ = true;
    if (correlation_) {
        correlation_->SetArchive(archive_);
        correlation_->Enable();
    }
}

void InventoryObservationRuntime::Disable()
{
    hooks_enabled_ = false;
    if (archive_ && !account_uuid_.empty() && !character_uuid_.empty()) {
        DrainPendingEvents();
    }
    if (correlation_) {
        correlation_->Disable();
    }
    DiscardRemainingPending("disable_drop");
}

void InventoryObservationRuntime::DiscardRemainingPending(std::string_view reason)
{
    if (pending_event_count() > 0) {
        DiscardPendingWithGap(reason, "1970-01-01T00:00:00.000Z");
    }
}

void InventoryObservationRuntime::ClearDiffTokensForBag(std::string_view bag_key)
{
    const auto prefix = std::string(bag_key) + "|slot=";
    for (auto it = open_diff_tokens_.begin(); it != open_diff_tokens_.end();) {
        if (it->first.starts_with(prefix)) {
            it = open_diff_tokens_.erase(it);
        }
        else {
            ++it;
        }
    }
}

void InventoryObservationRuntime::ClearAllDiffTokens()
{
    open_diff_tokens_.clear();
}

void InventoryObservationRuntime::InvalidateForIdentityChange()
{
    if (archive_ && !account_uuid_.empty() && !character_uuid_.empty()) {
        DrainPendingEvents();
    }
    if (correlation_) {
        correlation_->OnIdentityOrSessionBoundary(ItemCorrelationFlushReason::CharacterSwitch);
    }
    DiscardRemainingPending("identity_change_drop");
    last_bags_.clear();
    last_gold_.reset();
    last_equipment_.reset();
    dirty_bags_.clear();
    ground_item_agents_.clear();
    item_incarnation_seq_.clear();
    drained_event_ids_.clear();
    drained_event_order_.clear();
    ClearAllDiffTokens();
    force_baseline_pending_ = true;
    gold_dirty_ = true;
    equipment_dirty_ = true;
}

void InventoryObservationRuntime::ClearBoundIdentity()
{
    InvalidateForIdentityChange();
    account_uuid_.clear();
    character_uuid_.clear();
    capture_session_id_.clear();
    session_generation_ = 0;
    map_epoch_ = 0;
    map_id_.reset();
}

void InventoryObservationRuntime::OnLoadingBoundary(uint64_t new_map_epoch)
{
    if (archive_ && identity_bound()) {
        DrainPendingEvents();
    }
    if (correlation_) {
        correlation_->OnLoadingBoundary();
    }
    DiscardRemainingPending("loading_boundary_drop");
    ground_item_agents_.clear();
    last_bags_.clear();
    last_gold_.reset();
    last_equipment_.reset();
    dirty_bags_.clear();
    ClearAllDiffTokens();
    force_baseline_pending_ = true;
    gold_dirty_ = true;
    equipment_dirty_ = true;
    map_epoch_ = new_map_epoch == 0 ? 1 : new_map_epoch;
}

void InventoryObservationRuntime::RememberAcceptedEventId(std::string event_id)
{
    if (event_id.empty() || !drained_event_ids_.insert(event_id).second) {
        return;
    }
    drained_event_order_.push_back(std::move(event_id));
    while (drained_event_order_.size() > kInventoryMaxDedupEventIds) {
        drained_event_ids_.erase(drained_event_order_.front());
        drained_event_order_.pop_front();
    }
}

void InventoryObservationRuntime::EnqueueCapturedEvent(OwnedItemObservationEvent ev)
{
    if (ev.observed_at.empty() || !identity_bound()) {
        return;
    }
    if (ev.account_uuid.empty()) {
        ev.account_uuid = account_uuid_;
    }
    if (ev.character_uuid.empty()) {
        ev.character_uuid = character_uuid_;
    }
    if (ev.capture_session_id.empty()) {
        ev.capture_session_id = capture_session_id_;
    }
    if (ev.session_generation == 0) {
        ev.session_generation = session_generation_;
    }
    if (ev.map_epoch == 0) {
        ev.map_epoch = map_epoch_;
    }
    if (!ev.map_id) {
        ev.map_id = map_id_;
    }
    if (ev.observed_steady.time_since_epoch().count() == 0) {
        ev.observed_steady = std::chrono::steady_clock::now();
    }
    const auto bytes = EstimateOwnedEventBytes(ev);
    if (bytes > kInventoryMaxSingleEventBytes) {
        if (archive_) {
            (void)archive_->RecordGap(
                "inventory_event_oversize", "owned observation exceeded single-event byte bound",
                account_uuid_, character_uuid_, ev.observed_at);
        }
        return;
    }
    std::lock_guard lock(pending_mu_);
    while (!pending_events_.empty() && pending_event_bytes_ + bytes > kInventoryMaxPendingEventBytes) {
        pending_event_bytes_ -= EstimateOwnedEventBytes(pending_events_.front());
        pending_events_.pop_front();
        if (archive_) {
            (void)archive_->RecordGap(
                "inventory_event_overflow", "pending observation staging overflow", account_uuid_,
                character_uuid_, ev.observed_at);
        }
    }
    pending_event_bytes_ += bytes;
    pending_events_.push_back(std::move(ev));
}

size_t InventoryObservationRuntime::DrainPendingEvents()
{
    if (!archive_ || !identity_bound()) {
        return 0;
    }
    std::deque<OwnedItemObservationEvent> local;
    {
        std::lock_guard lock(pending_mu_);
        local.swap(pending_events_);
        pending_event_bytes_ = 0;
    }
    size_t accepted = 0;
    for (auto& ev : local) {
        if (ev.observed_at.empty()) {
            continue;
        }
        if (ev.account_uuid.empty()) {
            ev.account_uuid = account_uuid_;
        }
        if (ev.character_uuid.empty()) {
            ev.character_uuid = character_uuid_;
        }
        const bool scope_ok = ev.account_uuid == account_uuid_ && ev.character_uuid == character_uuid_
            && ev.capture_session_id == capture_session_id_ && ev.session_generation == session_generation_
            && ev.map_epoch == map_epoch_;
        if (!scope_ok) {
            (void)archive_->RecordGap(
                "inventory_event_scope_mismatch",
                "pending observation scope no longer matches bound identity", ev.account_uuid,
                ev.character_uuid, ev.observed_at);
            continue;
        }
        if (drained_event_ids_.contains(ev.event_id)) {
            continue;
        }
        const auto r =
            IngestItemObservationEvent(*archive_, ev.account_uuid, ev.character_uuid, ev, "confirmed");
        if (r.accepted || r.suppressed) {
            RememberAcceptedEventId(ev.event_id);
            if (r.accepted) {
                ++accepted;
            }
            if (correlation_) {
                const auto drain_now = std::chrono::steady_clock::now();
                correlation_->ObserveAdmittedItemObservation(ev, drain_now);
            }
        }
        else if (r.rejected || r.gaps) {
            std::lock_guard lock(pending_mu_);
            const auto bytes = EstimateOwnedEventBytes(ev);
            if (pending_event_bytes_ + bytes <= kInventoryMaxPendingEventBytes) {
                pending_event_bytes_ += bytes;
                pending_events_.push_back(std::move(ev));
            }
            else if (archive_) {
                (void)archive_->RecordGap(
                    "inventory_event_overflow", "rejected observation could not be re-staged", account_uuid_,
                    character_uuid_, ev.observed_at);
            }
        }
    }
    return accepted;
}

size_t InventoryObservationRuntime::DiscardPendingWithGap(
    std::string_view reason,
    std::string_view observed_at)
{
    size_t dropped = 0;
    {
        std::lock_guard lock(pending_mu_);
        dropped = pending_events_.size();
        pending_events_.clear();
        pending_event_bytes_ = 0;
    }
    if (dropped > 0 && archive_) {
        (void)archive_->RecordGap(
            "inventory_pending_discard", reason, account_uuid_, character_uuid_, observed_at);
    }
    return dropped;
}

std::string InventoryObservationRuntime::MakeEventId(std::string_view kind_prefix)
{
    return capture_session_id_ + "|" + std::string(kind_prefix) + "|" + std::to_string(++event_seq_);
}

std::string InventoryObservationRuntime::MakeIncarnation(uint32_t item_id) const
{
    const auto it = item_incarnation_seq_.find(item_id);
    const uint64_t reuse = it == item_incarnation_seq_.end() ? 0 : it->second;
    return capture_session_id_ + "|gen=" + std::to_string(session_generation_) + "|epoch="
        + std::to_string(map_epoch_) + "|item=" + std::to_string(item_id) + "|inc="
        + std::to_string(reuse);
}

void InventoryObservationRuntime::NoteItemIdReuse(uint32_t item_id)
{
    ++item_incarnation_seq_[item_id];
}

bool InventoryObservationRuntime::TrackGroundItemAgent(uint32_t agent_id, uint32_t)
{
    return ground_item_agents_.insert(agent_id).second;
}

bool InventoryObservationRuntime::ForgetGroundItemAgent(uint32_t agent_id)
{
    return ground_item_agents_.erase(agent_id) > 0;
}

void InventoryObservationRuntime::MarkAllCharacterBagsDirty()
{
    dirty_bags_.insert("backpack");
    dirty_bags_.insert("belt_pouch");
    dirty_bags_.insert("bag1");
    dirty_bags_.insert("bag2");
    dirty_bags_.insert("equipment_pack");
    dirty_bags_.insert("unclaimed_items");
}

void InventoryObservationRuntime::MarkEquipmentDirty()
{
    equipment_dirty_ = true;
}

void InventoryObservationRuntime::MarkGoldDirty()
{
    gold_dirty_ = true;
}

void InventoryObservationRuntime::MarkSafetyResampleDue()
{
    MarkAllCharacterBagsDirty();
    MarkEquipmentDirty();
    MarkGoldDirty();
}

bool InventoryObservationRuntime::HasDirtyWork() const
{
    return force_baseline_pending_ || gold_dirty_ || equipment_dirty_ || !dirty_bags_.empty()
        || pending_event_count() > 0;
}

bool InventoryObservationRuntime::IsSafetyDue(std::chrono::steady_clock::time_point now) const
{
    return last_safety_sample_.time_since_epoch().count() == 0
        || now - last_safety_sample_ >= std::chrono::seconds(1);
}

void InventoryObservationRuntime::CompleteSafetyCycle(std::chrono::steady_clock::time_point now)
{
    last_safety_sample_ = now;
}

bool InventoryObservationRuntime::BagNeedsSample(std::string_view bag_key, bool force_baseline) const
{
    return force_baseline || dirty_bags_.contains(std::string(bag_key));
}

bool InventoryObservationRuntime::EquipmentNeedsSample(bool force_baseline) const
{
    return force_baseline || equipment_dirty_;
}

bool InventoryObservationRuntime::GoldNeedsSample(bool force_baseline) const
{
    return force_baseline || gold_dirty_;
}

uint64_t InventoryObservationRuntime::BorrowDiffTransitionToken(
    std::string_view bag_key,
    uint32_t slot_index,
    uint32_t before_id,
    uint32_t after_id,
    uint32_t before_qty,
    uint32_t after_qty)
{
    const auto key = std::string(bag_key) + "|slot=" + std::to_string(slot_index);
    const auto fingerprint = std::to_string(before_id) + "|" + std::to_string(after_id) + "|"
        + std::to_string(before_qty) + "|" + std::to_string(after_qty);
    auto& open = open_diff_tokens_[key];
    if (open.token == 0 || open.fingerprint != fingerprint) {
        open.fingerprint = fingerprint;
        open.token = ++diff_token_seq_;
    }
    return open.token;
}

std::vector<OwnedInventoryChangeEvent> InventoryObservationRuntime::DiffBagsForCommit(
    const OwnedInventoryBagSnapshot& before,
    const OwnedInventoryBagSnapshot& after)
{
    auto changes = DiffInventoryBags(before, after, 0);
    for (auto& change : changes) {
        const auto before_id = change.before_item ? change.before_item->item_id : 0u;
        const auto after_id = change.after_item ? change.after_item->item_id : 0u;
        const auto before_qty = change.before_item ? change.before_item->quantity : 0u;
        const auto after_qty = change.after_item ? change.after_item->quantity : 0u;
        const auto token = BorrowDiffTransitionToken(
            change.bag_key, change.slot_index, before_id, after_id, before_qty, after_qty);
        change.event_id = MakeStableDiffEventId(
            after.capture_session_id, change.bag_key, change.slot_index, before_id, after_id, before_qty,
            after_qty, token);
    }
    return changes;
}

void InventoryObservationRuntime::CommitBagIngest(
    std::string_view bag_key,
    const OwnedInventoryBagSnapshot& snap,
    const InventoryArchiveIngestResult& result)
{
    if (result.accepted || result.suppressed) {
        last_bags_[std::string(bag_key)] = snap;
        dirty_bags_.erase(std::string(bag_key));
        ClearDiffTokensForBag(bag_key);
    }
}

void InventoryObservationRuntime::CommitEquipmentIngest(
    const OwnedEquipmentStateSnapshot& snap,
    const InventoryArchiveIngestResult& result)
{
    if (result.accepted || result.suppressed) {
        last_equipment_ = snap;
        equipment_dirty_ = false;
    }
}

void InventoryObservationRuntime::CommitGoldIngest(
    const OwnedCharacterGoldSnapshot& snap,
    const InventoryArchiveIngestResult& result)
{
    if (result.accepted || result.suppressed) {
        last_gold_ = snap;
        gold_dirty_ = false;
    }
}

const OwnedInventoryBagSnapshot* InventoryObservationRuntime::LastBag(std::string_view bag_key) const
{
    const auto it = last_bags_.find(std::string(bag_key));
    return it == last_bags_.end() ? nullptr : &it->second;
}

size_t InventoryObservationRuntime::pending_event_count() const
{
    std::lock_guard lock(pending_mu_);
    return pending_events_.size();
}

size_t InventoryObservationRuntime::pending_event_bytes() const
{
    std::lock_guard lock(pending_mu_);
    return pending_event_bytes_;
}

}
