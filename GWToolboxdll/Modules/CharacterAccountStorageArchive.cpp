#include <Modules/CharacterAccountStorageArchive.h>
#include <Modules/CharacterArchiveCodec.h>
#include <Modules/QuestProgressJsonCodec.h>

#include <sstream>
#include <utility>

namespace QuestProgress::Archive {
namespace {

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

std::string OptionalMapJson(const std::optional<uint32_t>& map_id)
{
    if (!map_id) {
        return "null";
    }
    return std::to_string(*map_id);
}

} // namespace

bool ShouldPersistAccountStorageBagContent(AccountStorageLoadState state)
{
    return state == AccountStorageLoadState::Loaded || state == AccountStorageLoadState::KnownEmpty
        || state == AccountStorageLoadState::Partial;
}

bool ShouldEmitAccountStorageBagRecord(AccountStorageLoadState state)
{
    return ShouldPersistAccountStorageBagContent(state) || state == AccountStorageLoadState::Locked
        || state == AccountStorageLoadState::NotLoaded;
}

AccountStorageLoadState ClassifyAccountStorageBagSample(const AccountStorageBagSampleFacts& facts)
{
    if (!facts.inventory_present) {
        return AccountStorageLoadState::NotLoaded;
    }
    if (!facts.pane_unlocked) {
        return AccountStorageLoadState::Locked;
    }
    if (!facts.bag_pointer_present) {
        return AccountStorageLoadState::NotLoaded;
    }
    if (facts.capacity_truncated) {
        return AccountStorageLoadState::Partial;
    }
    if (facts.capacity == 0) {
        return facts.items_count > 0 ? AccountStorageLoadState::Partial : AccountStorageLoadState::NotLoaded;
    }
    if (facts.slots_unknown > 0) {
        return AccountStorageLoadState::Partial;
    }
    if (facts.slots_present != facts.items_count) {
        return AccountStorageLoadState::Partial;
    }
    if (facts.slots_present == 0 && facts.items_count == 0) {
        return AccountStorageLoadState::KnownEmpty;
    }
    if (facts.slots_present > 0) {
        return AccountStorageLoadState::Loaded;
    }
    return AccountStorageLoadState::Partial;
}

void ApplyAccountStorageGoldSampleFacts(
    OwnedAccountStorageGoldSnapshot& snap, const AccountStorageGoldSampleFacts& facts)
{
    snap.meaning = "absolute_observed";
    snap.gold_storage = 0;
    snap.value_available = false;
    if (!facts.inventory_present || !facts.storage_gold_evidence) {
        snap.load_state = AccountStorageLoadState::NotLoaded;
        snap.meaning = "unavailable";
        return;
    }
    snap.load_state = AccountStorageLoadState::Loaded;
    snap.value_available = true;
    snap.gold_storage = facts.gold_storage;
}

OwnedAccountStorageStatusSnapshot BuildAccountStorageStatusFromPaneStates(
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
    bool overflow_signaled)
{
    OwnedAccountStorageStatusSnapshot snap;
    snap.observed_at.assign(observed_at);
    snap.capture_session_id.assign(capture_session_id);
    snap.session_generation = session_generation;
    snap.map_epoch = map_epoch;
    snap.map_id = map_id;
    snap.storage_panes_unlocked_mask = storage_panes_unlocked_mask;
    snap.overflow_signaled = overflow_signaled;
    snap.previously_seen_retained = previously_seen_retained;
    snap.gold_loaded = gold_loaded;

    uint32_t loaded = 0;
    uint32_t not_loaded = 0;
    uint32_t locked = 0;
    uint32_t known_empty = 0;
    uint32_t partial = 0;

    for (size_t i = 0; i < storage_pane_count; ++i) {
        AccountStorageLoadState state = AccountStorageLoadState::NotLoaded;
        if (!inventory_present) {
            state = AccountStorageLoadState::NotLoaded;
        }
        else if (storage_pane_states) {
            state = storage_pane_states[i];
        }
        else if ((storage_panes_unlocked_mask & (1u << static_cast<uint32_t>(i))) == 0) {
            state = AccountStorageLoadState::Locked;
        }
        switch (state) {
        case AccountStorageLoadState::Loaded:
            ++loaded;
            break;
        case AccountStorageLoadState::KnownEmpty:
            ++known_empty;
            break;
        case AccountStorageLoadState::Locked:
            ++locked;
            break;
        case AccountStorageLoadState::Partial:
            ++partial;
            break;
        case AccountStorageLoadState::NotLoaded:
            ++not_loaded;
            break;
        }
    }

    snap.panes_loaded = loaded;
    snap.panes_not_loaded = not_loaded;
    snap.panes_locked = locked;
    snap.panes_known_empty = known_empty;
    snap.panes_partial = partial;
    snap.materials_loaded = material_state_known
        && (material_state == AccountStorageLoadState::Loaded
            || material_state == AccountStorageLoadState::KnownEmpty
            || material_state == AccountStorageLoadState::Partial);

    const uint32_t readable = loaded + known_empty;
    const uint32_t total_panes = static_cast<uint32_t>(storage_pane_count);
    if (!inventory_present) {
        snap.overall = AccountStorageLoadState::NotLoaded;
    }
    else if (partial > 0 || (readable > 0 && readable + locked < total_panes)) {
        snap.overall = AccountStorageLoadState::Partial;
    }
    else if (readable == 0 && locked == total_panes) {
        snap.overall = AccountStorageLoadState::Locked;
    }
    else if (readable == 0) {
        snap.overall = AccountStorageLoadState::NotLoaded;
    }
    else if (known_empty == readable && loaded == 0) {
        snap.overall = AccountStorageLoadState::KnownEmpty;
    }
    else {
        snap.overall = AccountStorageLoadState::Loaded;
    }
    return snap;
}

std::string BuildAccountStorageBagPayloadJson(const OwnedAccountStorageBagSnapshot& snap)
{
    auto bag_json = BuildInventoryBagPayloadJson(snap.bag);
    if (bag_json.size() < 2 || bag_json.front() != '{') {
        return std::string("{\"loadState\":\"") + AccountStorageLoadStateName(snap.load_state) + "\"}";
    }
    std::ostringstream out;
    out << "{\"loadState\":\"" << AccountStorageLoadStateName(snap.load_state) << "\","
        << bag_json.substr(1);
    return out.str();
}

std::string BuildAccountStorageGoldPayloadJson(const OwnedAccountStorageGoldSnapshot& snap)
{
    std::ostringstream out;
    out << "{\"loadState\":\"" << AccountStorageLoadStateName(snap.load_state) << "\""
        << ",\"valueAvailable\":" << (snap.value_available ? "true" : "false")
        << ",\"goldStorage\":" << snap.gold_storage
        << ",\"meaning\":\"" << EscapeJsonString(snap.meaning) << "\""
        << ",\"captureSessionId\":\"" << EscapeJsonString(snap.capture_session_id) << "\""
        << ",\"sessionGeneration\":" << snap.session_generation
        << ",\"mapEpoch\":" << snap.map_epoch
        << ",\"mapId\":" << OptionalMapJson(snap.map_id) << '}';
    return out.str();
}

std::string BuildAccountStorageStatusPayloadJson(const OwnedAccountStorageStatusSnapshot& snap)
{
    std::ostringstream out;
    out << "{\"overall\":\"" << AccountStorageLoadStateName(snap.overall) << "\""
        << ",\"previouslySeenRetained\":" << (snap.previously_seen_retained ? "true" : "false")
        << ",\"storagePanesUnlockedMask\":" << snap.storage_panes_unlocked_mask
        << ",\"panesLoaded\":" << snap.panes_loaded
        << ",\"panesNotLoaded\":" << snap.panes_not_loaded
        << ",\"panesLocked\":" << snap.panes_locked
        << ",\"panesKnownEmpty\":" << snap.panes_known_empty
        << ",\"panesPartial\":" << snap.panes_partial
        << ",\"materialsLoaded\":" << (snap.materials_loaded ? "true" : "false")
        << ",\"goldLoaded\":" << (snap.gold_loaded ? "true" : "false")
        << ",\"overflowSignaled\":" << (snap.overflow_signaled ? "true" : "false")
        << ",\"captureSessionId\":\"" << EscapeJsonString(snap.capture_session_id) << "\""
        << ",\"sessionGeneration\":" << snap.session_generation
        << ",\"mapEpoch\":" << snap.map_epoch
        << ",\"mapId\":" << OptionalMapJson(snap.map_id) << '}';
    return out.str();
}

InventoryArchiveIngestResult IngestAccountStorageBagSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    const OwnedAccountStorageBagSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline)
{
    if (!ShouldEmitAccountStorageBagRecord(snap.load_state)) {
        InventoryArchiveIngestResult skipped{};
        skipped.suppressed = 1;
        return skipped;
    }
    const auto payload = BuildAccountStorageBagPayloadJson(snap);
    return FromEnqueue(archive.EnqueueStateSnapshot(
        kFamilyAccountStorageBag, account_uuid, "", snap.bag.observed_at, source, confidence,
        AccountStorageLoadStateName(snap.load_state), payload, snap.bag.map_id, "unknown", force_baseline,
        snap.bag.bag_key));
}

InventoryArchiveIngestResult IngestAccountStorageGoldSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    const OwnedAccountStorageGoldSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline)
{
    if (snap.load_state == AccountStorageLoadState::NotLoaded
        || snap.load_state == AccountStorageLoadState::Locked
        || !snap.value_available) {
        InventoryArchiveIngestResult skipped{};
        skipped.suppressed = 1;
        return skipped;
    }
    const auto payload = BuildAccountStorageGoldPayloadJson(snap);
    return FromEnqueue(archive.EnqueueStateSnapshot(
        kFamilyAccountStorageGold, account_uuid, "", snap.observed_at, source, confidence,
        AccountStorageLoadStateName(snap.load_state), payload, snap.map_id, "unknown", force_baseline,
        "storage_gold"));
}

InventoryArchiveIngestResult IngestAccountStorageStatusSnapshot(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    const OwnedAccountStorageStatusSnapshot& snap,
    std::string_view source,
    std::string_view confidence,
    bool force_baseline)
{
    const auto payload = BuildAccountStorageStatusPayloadJson(snap);
    return FromEnqueue(archive.EnqueueStateSnapshot(
        kFamilyAccountStorageStatus, account_uuid, "", snap.observed_at, source, confidence,
        AccountStorageLoadStateName(snap.overall), payload, snap.map_id, "unknown", force_baseline,
        "storage_status"));
}

void AccountStorageObservationRuntime::SetArchive(CharacterArchiveService* archive)
{
    archive_ = archive;
}

void AccountStorageObservationRuntime::SetAccountIdentity(
    std::string_view account_uuid,
    std::string_view capture_session_id,
    uint64_t session_generation,
    uint64_t map_epoch,
    std::optional<uint32_t> map_id)
{
    if (!cache_account_uuid_.empty() && !account_uuid.empty() && cache_account_uuid_ != account_uuid) {
        OnAccountSwitch();
    }
    account_uuid_.assign(account_uuid);
    if (!account_uuid.empty()) {
        cache_account_uuid_.assign(account_uuid);
    }
    capture_session_id_.assign(capture_session_id);
    session_generation_ = session_generation;
    map_epoch_ = map_epoch;
    map_id_ = map_id;
}

void AccountStorageObservationRuntime::NoteCharacterContext(std::string_view character_uuid)
{
    character_uuid_.assign(character_uuid);
}

void AccountStorageObservationRuntime::Enable()
{
    enabled_ = true;
    force_baseline_pending_ = true;
    MarkAllPanesDirty();
    gold_dirty_ = true;
    status_dirty_ = true;
}

void AccountStorageObservationRuntime::Disable()
{
    enabled_ = false;
}

void AccountStorageObservationRuntime::ClearBoundIdentity()
{
    account_uuid_.clear();
    character_uuid_.clear();
    capture_session_id_.clear();
    session_generation_ = 0;
    map_epoch_ = 0;
    map_id_.reset();
    storage_gold_evidence_ = false;
    force_baseline_pending_ = true;
    MarkAllPanesDirty();
    gold_dirty_ = true;
    status_dirty_ = true;
}

void AccountStorageObservationRuntime::OnAccountSwitch()
{
    last_panes_.clear();
    observed_panes_.clear();
    last_gold_.reset();
    last_status_.reset();
    dirty_panes_.clear();
    gold_dirty_ = false;
    status_dirty_ = false;
    overflow_signaled_ = false;
    storage_gold_evidence_ = false;
    force_baseline_pending_ = true;
    cache_account_uuid_.clear();
}

void AccountStorageObservationRuntime::MarkAllPanesDirty()
{
    static constexpr const char* kKeys[] = {
        "storage1",  "storage2",  "storage3",  "storage4",  "storage5",  "storage6",  "storage7",
        "storage8",  "storage9",  "storage10", "storage11", "storage12", "storage13", "storage14",
        "material_storage",
    };
    for (const auto* key : kKeys) {
        dirty_panes_.insert(key);
    }
    status_dirty_ = true;
}

void AccountStorageObservationRuntime::MarkPaneDirty(std::string_view bag_key)
{
    dirty_panes_.emplace(bag_key);
    status_dirty_ = true;
}

void AccountStorageObservationRuntime::MarkGoldDirty()
{
    gold_dirty_ = true;
    status_dirty_ = true;
}

void AccountStorageObservationRuntime::MarkStatusDirty()
{
    status_dirty_ = true;
}

void AccountStorageObservationRuntime::MarkSafetyResampleDue()
{
    MarkAllPanesDirty();
    gold_dirty_ = true;
    status_dirty_ = true;
}

void AccountStorageObservationRuntime::NoteStorageGoldEvidence()
{
    storage_gold_evidence_ = true;
    gold_dirty_ = true;
    status_dirty_ = true;
}

bool AccountStorageObservationRuntime::PaneNeedsSample(std::string_view bag_key, bool force_baseline) const
{
    if (force_baseline || force_baseline_pending_) {
        return true;
    }
    return dirty_panes_.contains(std::string(bag_key));
}

bool AccountStorageObservationRuntime::GoldNeedsSample(bool force_baseline) const
{
    return force_baseline || force_baseline_pending_ || gold_dirty_;
}

bool AccountStorageObservationRuntime::StatusNeedsSample(bool force_baseline) const
{
    return force_baseline || force_baseline_pending_ || status_dirty_;
}

bool AccountStorageObservationRuntime::IsSafetyDue(std::chrono::steady_clock::time_point now) const
{
    if (last_safety_.time_since_epoch().count() == 0) {
        return true;
    }
    return now - last_safety_ >= std::chrono::seconds(1);
}

void AccountStorageObservationRuntime::CompleteSafetyCycle(std::chrono::steady_clock::time_point now)
{
    last_safety_ = now;
}

void AccountStorageObservationRuntime::ClearForceBaselinePending()
{
    force_baseline_pending_ = false;
}

void AccountStorageObservationRuntime::CommitPaneIngest(
    std::string_view bag_key,
    const OwnedAccountStorageBagSnapshot& snap,
    const InventoryArchiveIngestResult& result)
{
    dirty_panes_.erase(std::string(bag_key));
    observed_panes_[std::string(bag_key)] = snap;
    if ((result.accepted || result.suppressed) && ShouldPersistAccountStorageBagContent(snap.load_state)) {
        last_panes_[std::string(bag_key)] = snap;
        if (snap.load_state == AccountStorageLoadState::Loaded
            || snap.load_state == AccountStorageLoadState::KnownEmpty) {
            NoteStorageGoldEvidence();
        }
    }
}

void AccountStorageObservationRuntime::CommitGoldIngest(
    const OwnedAccountStorageGoldSnapshot& snap, const InventoryArchiveIngestResult& result)
{
    gold_dirty_ = false;
    if ((result.accepted || result.suppressed) && snap.value_available
        && snap.load_state != AccountStorageLoadState::NotLoaded
        && snap.load_state != AccountStorageLoadState::Locked) {
        last_gold_ = snap;
    }
}

void AccountStorageObservationRuntime::CommitStatusIngest(
    const OwnedAccountStorageStatusSnapshot& snap, const InventoryArchiveIngestResult& result)
{
    status_dirty_ = false;
    if (result.accepted || result.suppressed) {
        last_status_ = snap;
    }
}

const OwnedAccountStorageBagSnapshot* AccountStorageObservationRuntime::LastPane(
    std::string_view bag_key) const
{
    const auto it = last_panes_.find(std::string(bag_key));
    if (it == last_panes_.end()) {
        return nullptr;
    }
    return &it->second;
}

const OwnedAccountStorageBagSnapshot* AccountStorageObservationRuntime::ObservedPane(
    std::string_view bag_key) const
{
    const auto it = observed_panes_.find(std::string(bag_key));
    if (it == observed_panes_.end()) {
        return nullptr;
    }
    return &it->second;
}

bool AccountStorageObservationRuntime::has_durable_pane_content() const
{
    return !last_panes_.empty();
}

void AccountStorageObservationRuntime::SignalOverflow()
{
    overflow_signaled_ = true;
    status_dirty_ = true;
    if (archive_ && !account_uuid_.empty()) {
        (void)archive_->RecordGap(
            "account_storage_overflow", "account storage owned copy or pending bounds exceeded",
            account_uuid_, "", "1970-01-01T00:00:00.000Z");
    }
}

}
