#include "stdafx.h"

#include <Modules/QuestProgressExportModule.h>
#include <Defines.h>
#include <Modules/CharacterArchiveIngest.h>
#include <Modules/QuestProgressContractExporter.h>
#include <Modules/QuestProgressExportLayout.h>
#include <Modules/QuestProgressLive.h>
#include <Modules/Resources.h>

#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include <ImGuiAddons.h>
#include <Utils/TextUtils.h>

#include <bcrypt.h>

#include <chrono>
#include <iomanip>
#include <sstream>

#pragma comment(lib, "bcrypt.lib")

namespace {
    constexpr char kContractContentFingerprintExportedAt[] = "1970-01-01T00:00:00.000Z";

    std::string Sha256Hex(std::string_view bytes)
    {
        constexpr DWORD kSha256Size = 32;
        BYTE hash[kSha256Size] = {};
        if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
                static_cast<ULONG>(bytes.size()), hash, kSha256Size) != 0) {
            return {};
        }
        std::ostringstream hex;
        hex << std::hex << std::setfill('0');
        for (const auto b : hash) {
            hex << std::setw(2) << static_cast<unsigned>(b);
        }
        return hex.str();
    }

    std::string MakeDurableCaptureSessionId(uint64_t session_generation)
    {
        const auto stamp = QuestProgress::FormatCanonicalUtc(std::chrono::system_clock::now());
        auto hash = Sha256Hex(
            stamp + "|pid=" + std::to_string(GetCurrentProcessId()) + "|gen="
            + std::to_string(session_generation));
        if (hash.size() < 32) {
            hash.append(32 - hash.size(), '0');
        }
        return hash.substr(0, 8) + "-" + hash.substr(8, 4) + "-" + hash.substr(12, 4) + "-"
            + hash.substr(16, 4) + "-" + hash.substr(20, 12);
    }

}

bool QuestProgressExportModule::collecting() const
{
    return QuestProgress::ShouldRunCollection(
               initialized_,
               desired_collection_enabled_.load(std::memory_order_acquire),
               terminating_)
        && observation_active_;
}

std::shared_ptr<const QuestProgress::QuestProgressExportUiState> QuestProgressExportModule::AcquireUiState() const
{
    return session_.AcquireUiState();
}

void QuestProgressExportModule::ConfigureArchiveEngine()
{
    QuestProgress::Archive::CharacterArchiveServiceOptions options;
    options.sync_writer = false;
    archive_.Configure(
        Resources::GetPath(L"QuestProgress"),
        QuestProgress::Archive::MakeRealCharacterArchiveIo(Sha256Hex),
        options);
    archive_.SetCollecting(false);
}

void QuestProgressExportModule::Initialize()
{
    terminating_ = false;
    ToolboxModule::Initialize();
    progress_.Initialize();
    progress_.SetStoreDirectory(Resources::GetPath(L"QuestProgress"));
    ConfigureArchiveEngine();
    initialized_ = true;
    desired_collection_enabled_.store(settings_.collection_enabled, std::memory_order_release);
    session_.SetDesiredEnabled(settings_.collection_enabled);
    SyncCollectionLifecycle();
}

void QuestProgressExportModule::RequestCollectionEnabled(bool enabled)
{
    settings_.collection_enabled = enabled;
    desired_collection_enabled_.store(enabled, std::memory_order_release);
    session_.SetDesiredEnabled(enabled);
}

void QuestProgressExportModule::RequestExportContractV1(const QuestProgress::QuestProgressExportUiState& ui_at_click)
{
    session_.EnqueueFromUiSnapshot(ui_at_click);
}

void QuestProgressExportModule::StartCollectionSession()
{
    observation_.ResumeCollection();
    observation_active_ = observation_.HasCallbacksRegistered();
    awaiting_fresh_observation_ = true;
    resume_session_gap_pending_ = true;
    archive_force_baseline_ = true;
    inventory_map_epoch_ = 1;
    inventory_last_map_id_.reset();
    archive_.StartCaptureSession(MakeDurableCaptureSessionId(session_.session_generation()));
    archive_.SetCollecting(true);
    inventory_observation_.SetArchive(&archive_);
    inventory_observation_.Enable();
    account_storage_observation_.SetArchive(&archive_);
    account_storage_observation_.Enable();
    if (observation_active_) {
        observation_.RequestFullRefresh();
    }
}

void QuestProgressExportModule::StopCollectionSession()
{
    observation_.PauseCollection();
    observation_active_ = false;
    awaiting_fresh_observation_ = true;
    resume_session_gap_pending_ = true;
    inventory_observation_.Disable();
    account_storage_observation_.Disable();
    archive_.SetCollecting(false);
    archive_.EndCaptureSession(false);
    inventory_observation_.ClearBoundIdentity();
    account_storage_observation_.ClearBoundIdentity();
    inventory_loading_boundary_active_ = false;
    inventory_last_map_id_.reset();
    hom_requested_character_.clear();
    hom_ingested_fingerprint_.clear();
    progress_.UnbindIdentity();
}

void QuestProgressExportModule::SyncCollectionLifecycle()
{
    const auto action = QuestProgress::NextCollectionLifecycleAction(
        initialized_,
        terminating_,
        desired_collection_enabled_.load(std::memory_order_acquire),
        observation_active_);
    switch (action) {
        case QuestProgress::CollectionLifecycleAction::Start:
            StartCollectionSession();
            break;
        case QuestProgress::CollectionLifecycleAction::Stop:
            StopCollectionSession();
            break;
        case QuestProgress::CollectionLifecycleAction::None:
            break;
    }
}

void QuestProgressExportModule::MarkFreshObservationSatisfied()
{
    if (!awaiting_fresh_observation_) {
        return;
    }
    if (progress_.identity().kind != QuestProgress::IdentityKind::Persistent) {
        return;
    }
    if (progress_.awaiting_post_bind_snapshot()) {
        return;
    }
    awaiting_fresh_observation_ = false;
}

void QuestProgressExportModule::PollPendingArchiveExport()
{
    if (!archive_export_pending_) {
        return;
    }
    const auto result = archive_.PollExportResult();
    if (!result) {
        return;
    }
    archive_export_pending_ = false;
    if (result->status != QuestProgress::Archive::ArchiveExportStatus::Ok) {
        std::wstring msg = L"Quest Progress Export: character archive export failed";
        if (!result->message.empty()) {
            msg += L" (";
            msg += TextUtils::StringToWString(result->message);
            msg += L")";
        }
        WriteChat(GW::Chat::CHANNEL_GLOBAL, msg.c_str());
        return;
    }
    WriteChat(GW::Chat::CHANNEL_GLOBAL,
        L"Quest Progress Export: character archive bundle written under exports/<account>/<character>/archive/");
}

void QuestProgressExportModule::Update(float delta)
{
    SyncCollectionLifecycle();
    PollPendingArchiveExport();

    const auto steady_now = std::chrono::steady_clock::now();
    const auto wall_now = std::chrono::system_clock::now();

    QuestProgress::ExportFrameSignals signals;
    signals.module_ready = initialized_;
    signals.terminating = terminating_;
    signals.observation_active = observation_active_;
    signals.map_load_latched = observation_.MapLoadLatched();

    if (collecting()) {
        observation_.Update(delta);
        signals.map_load_latched = observation_.MapLoadLatched();
        signals.observation_active = observation_active_;

        const auto snap = observation_.AcquireSnapshot();
        signals.snapshot_present = static_cast<bool>(snap);
        signals.snapshot_loading = !snap || snap->loading || !snap->world_ready;
        signals.snapshot_world_ready = snap && snap->world_ready && !snap->loading;
        const bool logout = observation_.ConsumeLogoutSignal();
        signals.logout = logout;
        const bool world_ready = signals.snapshot_world_ready && !signals.map_load_latched && !logout;

        auto archive_evidence_now = [&](std::string_view account_key, std::string_view character_key,
                                         const std::vector<QuestEvidenceStamp>& evidence) {
            if (evidence.empty() || account_key.empty()) {
                return;
            }
            const auto slash = character_key.find('/');
            const auto character_uuid = slash == std::string::npos
                ? std::string{}
                : std::string(character_key.substr(slash + 1));
            if (character_uuid.empty()) {
                return;
            }
            const auto observed_at = QuestProgress::FormatCanonicalUtc(wall_now);
            std::vector<QuestProgress::Archive::ArchiveEvidenceObservation> archive_evidence;
            archive_evidence.reserve(evidence.size());
            for (const auto& e : evidence) {
                QuestProgress::Archive::ArchiveEvidenceObservation row;
                row.game_quest_id = e.game_quest_id;
                row.observed_at = observed_at;
                switch (e.kind) {
                case QuestProgress::EvidenceKind::Abandon:
                    row.evidence_kind = "abandon";
                    break;
                case QuestProgress::EvidenceKind::Reward:
                    row.evidence_kind = "reward";
                    break;
                case QuestProgress::EvidenceKind::EnquireReward:
                    row.evidence_kind = "enquire_reward";
                    break;
                case QuestProgress::EvidenceKind::Accepted:
                    row.evidence_kind = "accepted";
                    break;
                case QuestProgress::EvidenceKind::ChatReward:
                    row.evidence_kind = "chat_reward";
                    break;
                case QuestProgress::EvidenceKind::ChatUpdated:
                    row.evidence_kind = "chat_updated";
                    break;
                case QuestProgress::EvidenceKind::None:
                    row.evidence_kind = "none";
                    break;
                }
                archive_evidence.push_back(std::move(row));
            }
            QuestProgress::Archive::IngestOwnedObservations(
                archive_,
                account_key,
                character_uuid,
                observed_at,
                nullptr,
                nullptr,
                nullptr,
                nullptr,
                &archive_evidence,
                nullptr,
                false);
        };

        auto drain_scoped_evidence = [&]() {
            std::vector<QuestEvidenceStamp> evidence;
            observation_.DrainPendingEvidence(evidence);
            if (evidence.empty()) {
                return;
            }
            const auto account_key = progress_.identity().account_key;
            const auto character_key = progress_.identity().character_key;
            const auto account_generation = progress_.account_generation();
            const auto character_generation = progress_.character_generation();
            std::vector<QuestProgress::EvidenceStamp> owned;
            owned.reserve(evidence.size());
            for (const auto& e : evidence) {
                QuestProgress::EvidenceStamp s;
                s.game_quest_id = e.game_quest_id;
                s.kind = e.kind;
                s.steady_at = e.steady_at;
                s.account_generation = account_generation;
                s.character_generation = character_generation;
                s.account_key = account_key;
                s.character_key = character_key;
                owned.push_back(std::move(s));
            }
            progress_.IngestEvidence(std::move(owned));
            if (progress_.identity().kind == QuestProgress::IdentityKind::Persistent) {
                archive_evidence_now(account_key, character_key, evidence);
            }
        };

        drain_scoped_evidence();

        const bool inventory_loading =
            logout || signals.map_load_latched || !snap || snap->loading || !snap->world_ready;
        if (inventory_loading && !inventory_loading_boundary_active_) {
            ++inventory_map_epoch_;
            if (inventory_map_epoch_ == 0) {
                inventory_map_epoch_ = 1;
            }
            inventory_observation_.OnLoadingBoundary(inventory_map_epoch_);
            account_storage_observation_.OnLoadingBoundary(inventory_map_epoch_);
            inventory_loading_boundary_active_ = true;
        }
        if (!inventory_loading) {
            inventory_loading_boundary_active_ = false;
        }

        if (logout) {
            progress_.UnbindIdentity();
            inventory_observation_.ClearBoundIdentity();
            account_storage_observation_.ClearBoundIdentity();
            inventory_last_map_id_.reset();
            awaiting_fresh_observation_ = true;
            resume_session_gap_pending_ = true;
        }
        else if (world_ready) {
            const auto next = QuestProgress::SampleLiveSessionIdentity(true);
            signals.sampled_persistent = next.kind == QuestProgress::IdentityKind::Persistent;
            signals.sampled_account = next.account_key;
            signals.sampled_character = next.character_key;
            const bool character_changed =
                progress_.identity().kind != next.kind
                || progress_.identity().account_key != next.account_key
                || progress_.identity().character_key != next.character_key;
            const bool force_gap = resume_session_gap_pending_ || character_changed;
            if (character_changed) {
                drain_scoped_evidence();
            }
            const uint64_t barrier_rev = snap ? snap->revision : 0;
            progress_.BindIdentity(
                next,
                force_gap,
                force_gap ? barrier_rev : progress_.snapshot_barrier_revision(),
                force_gap);
            if (force_gap) {
                observation_.RequestFullRefresh();
                inventory_observation_.InvalidateForIdentityChange();
                hom_requested_character_.clear();
                hom_ingested_fingerprint_.clear();
                awaiting_fresh_observation_ = true;
                archive_.EndCaptureSession(false);
                archive_.StartCaptureSession(MakeDurableCaptureSessionId(session_.session_generation()));
                archive_force_baseline_ = true;
                ++inventory_map_epoch_;
                inventory_last_map_id_.reset();
            }
            resume_session_gap_pending_ = false;
            drain_scoped_evidence();
        }

        if (snap && progress_.identity().kind != QuestProgress::IdentityKind::Unbound) {
            const auto quest_snap = QuestProgress::ToQuestSnapshot(*snap);
            progress_.IngestSnapshot(quest_snap, wall_now, steady_now);
            MarkFreshObservationSatisfied();
        }

        if (progress_.identity().kind == QuestProgress::IdentityKind::Persistent) {
            const auto slash = progress_.identity().character_key.find('/');
            const auto account_uuid = progress_.identity().account_key;
            const auto character_uuid = slash == std::string::npos
                ? std::string{}
                : progress_.identity().character_key.substr(slash + 1);
            const auto observed_at = QuestProgress::FormatCanonicalUtc(wall_now);

            if (snap && world_ready && !progress_.awaiting_post_bind_snapshot() && !character_uuid.empty()) {
                const auto quest_snap = QuestProgress::ToQuestSnapshot(*snap);
                auto missions = QuestProgress::SampleLiveMissionCompletion(wall_now);
                progress_.IngestMissionCompletion(missions);

                const auto* stored = [&]() -> const QuestProgress::StoredCharacter* {
                    for (const auto& [key, ch] : progress_.account_store().characters) {
                        if (key == progress_.identity().character_key) {
                            return &ch;
                        }
                    }
                    return nullptr;
                }();
                auto journey = QuestProgress::SampleLiveJourneySnapshot(
                    wall_now,
                    stored ? stored->titles : std::map<uint32_t, QuestProgress::TitleStateRecord>{},
                    stored ? stored->last_known_level : std::nullopt,
                    stored ? stored->last_map_id : std::nullopt,
                    stored ? stored->journey_events : std::vector<QuestProgress::JourneyEventRecord>{});
                journey.identity_captured = true;
                journey.account_key = progress_.identity().account_key;
                journey.character_key = progress_.identity().character_key;
                auto journey_for_archive = journey;
                const auto journey_events_before = stored
                    ? stored->journey_events
                    : std::vector<QuestProgress::JourneyEventRecord>{};
                progress_.IngestJourneySnapshot(std::move(journey));
                for (const auto& [key, ch] : progress_.account_store().characters) {
                    if (key == progress_.identity().character_key) {
                        QuestProgress::AppendJourneyEventsAddedSince(
                            journey_for_archive.new_events,
                            journey_events_before,
                            ch.journey_events);
                        break;
                    }
                }

                std::vector<JourneyMilestoneHint> hints;
                observation_.DrainPendingJourneyHints(hints);
                std::vector<QuestProgress::Archive::ArchiveMilestoneHint> archive_hints;
                archive_hints.reserve(hints.size());
                if (!hints.empty()) {
                    const auto* after = [&]() -> const QuestProgress::StoredCharacter* {
                        for (const auto& [key, ch] : progress_.account_store().characters) {
                            if (key == progress_.identity().character_key) {
                                return &ch;
                            }
                        }
                        return nullptr;
                    }();
                    const auto& prior = after ? after->journey_events
                                             : std::vector<QuestProgress::JourneyEventRecord>{};
                    std::vector<QuestProgress::JourneyEventRecord> timed;
                    for (const auto& hint : hints) {
                        const auto hint_at = QuestProgress::FormatCanonicalUtc(hint.wall_at);
                        if (!QuestProgress::IsCanonicalUtcTimestamp(hint_at)) {
                            continue;
                        }
                        QuestProgress::Archive::ArchiveMilestoneHint archive_hint;
                        archive_hint.kind = hint.kind;
                        archive_hint.map_id = hint.map_id;
                        archive_hint.observed_at = hint_at;
                        archive_hints.push_back(archive_hint);
                        QuestProgress::AppendUniqueJourneyEvents(
                            timed,
                            QuestProgress::BuildTimedMapClearEvents(
                                hint.kind, hint.map_id, prior, hint_at));
                    }
                    progress_.IngestJourneyEvents(std::move(timed));
                }

                MaybeRefreshHallOfMonuments();

                const QuestProgress::HomSnapshotRecord* hom_ptr = nullptr;
                QuestProgress::HomSnapshotRecord hom_copy;
                if (stored && stored->hall_of_monuments) {
                    hom_copy = *stored->hall_of_monuments;
                    hom_ptr = &hom_copy;
                }
                QuestProgress::Archive::IngestOwnedObservations(
                    archive_,
                    account_uuid,
                    character_uuid,
                    observed_at,
                    &quest_snap,
                    &missions,
                    &journey_for_archive,
                    hom_ptr,
                    nullptr,
                    &archive_hints,
                    archive_force_baseline_);
                const auto map_id_value = static_cast<uint32_t>(GW::Map::GetMapID());
                const std::optional<uint32_t> map_opt =
                    world_ready && map_id_value != 0 ? std::optional<uint32_t>(map_id_value) : std::nullopt;
                if (map_opt) {
                    inventory_last_map_id_ = map_opt;
                }
                if (inventory_map_epoch_ == 0) {
                    inventory_map_epoch_ = 1;
                }
                inventory_observation_.SetIdentity(
                    account_uuid,
                    character_uuid,
                    archive_.Health().active_session_id,
                    session_.session_generation(),
                    inventory_map_epoch_,
                    map_opt);
                inventory_observation_.Update(
                    observed_at, world_ready, snap->loading || inventory_loading_boundary_active_,
                    archive_force_baseline_);
                account_storage_observation_.SetAccountIdentity(
                    account_uuid,
                    archive_.Health().active_session_id,
                    session_.session_generation(),
                    inventory_map_epoch_,
                    map_opt);
                account_storage_observation_.NoteCharacterContext(character_uuid);
                account_storage_observation_.Update(
                    observed_at, world_ready, snap->loading || inventory_loading_boundary_active_,
                    archive_force_baseline_);
                archive_force_baseline_ = false;
            }
        }
    }

    const auto frame = session_.ProcessExportFrame(signals, [&](const QuestProgress::ContractExportRequest& request) {
        if (request.kind == QuestProgress::ExportRequestKind::CharacterArchive) {
            ExportCharacterArchive(request);
        }
        else {
            ExportContractV1(request);
        }
    });
    if (frame.unbind_identity && !signals.logout) {
        progress_.UnbindIdentity();
        inventory_observation_.ClearBoundIdentity();
        account_storage_observation_.ClearBoundIdentity();
        inventory_loading_boundary_active_ = false;
        inventory_last_map_id_.reset();
        awaiting_fresh_observation_ = true;
        resume_session_gap_pending_ = true;
    }

    progress_.Tick(steady_now, wall_now);
}

void QuestProgressExportModule::MaybeRefreshHallOfMonuments()
{
    if (!collecting()) {
        return;
    }
    if (progress_.identity().kind != QuestProgress::IdentityKind::Persistent) {
        return;
    }
    const auto display = progress_.identity().display_name;
    if (display.empty()) {
        return;
    }
    const auto wide_name = TextUtils::StringToWString(display);

    if (hom_achievements_.isReady() && hom_requested_character_ == wide_name) {
        const auto fingerprint = std::format(
            "{}:{}:{}:{}:{}:{}:{}:{}:{}:{}",
            hom_achievements_.hom_code,
            hom_achievements_.resilience_points_total,
            hom_achievements_.fellowship_points_total,
            hom_achievements_.honor_points_total,
            hom_achievements_.valor_points_total,
            hom_achievements_.devotion_points_total,
            hom_achievements_.resilience_tally,
            hom_achievements_.fellowship_tally,
            hom_achievements_.honor_tally,
            hom_achievements_.valor_tally);
        if (fingerprint != hom_ingested_fingerprint_) {
            QuestProgress::HomSnapshotRecord snap;
            snap.hom_code = hom_achievements_.hom_code;
            snap.observed_at = QuestProgress::FormatCanonicalUtc(std::chrono::system_clock::now());
            snap.resilience_points = hom_achievements_.resilience_points_total;
            snap.fellowship_points = hom_achievements_.fellowship_points_total;
            snap.honor_points = hom_achievements_.honor_points_total;
            snap.valor_points = hom_achievements_.valor_points_total;
            snap.devotion_points = hom_achievements_.devotion_points_total;
            snap.resilience_dedicated.clear();
            snap.fellowship_dedicated.clear();
            snap.honor_dedicated.clear();
            snap.valor_dedicated.clear();
            snap.devotion_counts.clear();
            for (size_t i = 0; i < static_cast<size_t>(ResilienceDetail::Count); ++i) {
                snap.resilience_dedicated.push_back(hom_achievements_.resilience_detail[i] ? 1u : 0u);
            }
            for (size_t i = 0; i < static_cast<size_t>(FellowshipDetail::Count); ++i) {
                snap.fellowship_dedicated.push_back(hom_achievements_.fellowship_detail[i] ? 1u : 0u);
            }
            for (size_t i = 0; i < static_cast<size_t>(HonorDetail::Count); ++i) {
                snap.honor_dedicated.push_back(hom_achievements_.honor_detail[i] ? 1u : 0u);
            }
            for (size_t i = 0; i < static_cast<size_t>(ValorDetail::Count); ++i) {
                snap.valor_dedicated.push_back(hom_achievements_.valor_detail[i] ? 1u : 0u);
            }
            for (size_t i = 0; i < static_cast<size_t>(DevotionDetail::Count); ++i) {
                snap.devotion_counts.push_back(hom_achievements_.devotion_detail[i]);
            }
            progress_.IngestHomSnapshot(std::move(snap));
            hom_ingested_fingerprint_ = fingerprint;
        }
        return;
    }

    if (hom_achievements_.isLoading()) {
        return;
    }
    if (hom_requested_character_ == wide_name
        && hom_achievements_.state == HallOfMonumentsAchievements::State::Error) {
        return;
    }

    hom_requested_character_ = wide_name;
    hom_ingested_fingerprint_.clear();
    hom_achievements_ = HallOfMonumentsAchievements{};
    HallOfMonumentsModule::AsyncGetAccountAchievements(wide_name, &hom_achievements_);
}

void QuestProgressExportModule::SignalTerminate()
{
    terminating_ = true;
    desired_collection_enabled_.store(false, std::memory_order_release);
    session_.SetDesiredEnabled(false);
    SyncCollectionLifecycle();
    if (!QuestProgress::Archive::MerchantIntentProbeShutdown()) {
        // Worker still running DLL code; CanTerminate stays false until TryJoin succeeds.
    }
    progress_.SignalTerminate();
    ToolboxModule::SignalTerminate();
}

bool QuestProgressExportModule::CanTerminate()
{
    if (!inventory_observation_.ProbeUnloadAllowed()) {
        (void)QuestProgress::Archive::MerchantIntentProbeTryJoin(0);
    }
    return inventory_observation_.ProbeUnloadAllowed();
}

void QuestProgressExportModule::Terminate()
{
    terminating_ = true;
    desired_collection_enabled_.store(false, std::memory_order_release);
    session_.SetDesiredEnabled(false);
    for (int i = 0; i < 500 && hom_achievements_.isLoading(); ++i) {
        Sleep(10);
    }
    if (hom_achievements_.isLoading()) {
        hom_achievements_.state = HallOfMonumentsAchievements::State::Error;
    }
    inventory_observation_.Disable();
    account_storage_observation_.Disable();
    if (!QuestProgress::Archive::MerchantIntentProbeUnloadAllowed()) {
        (void)QuestProgress::Archive::MerchantIntentProbeTryJoin(5000);
    }
    archive_.SetCollecting(false);
    archive_.EndCaptureSession(true);
    archive_.Shutdown();
    progress_.Terminate();
    observation_.Terminate();
    observation_active_ = false;
    awaiting_fresh_observation_ = false;
    resume_session_gap_pending_ = false;
    initialized_ = false;
    ToolboxModule::Terminate();
}

void QuestProgressExportModule::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxModule::LoadSettings(doc, legacy);
    doc.GetStruct(Name(), settings_);
    if (!doc.Has(Name(), "collection_enabled") && legacy) {
        settings_.collection_enabled =
            legacy->GetBoolValue(Name(), "collection_enabled", settings_.collection_enabled);
    }
    RequestCollectionEnabled(settings_.collection_enabled);
}

void QuestProgressExportModule::SaveSettings(SettingsDoc& doc)
{
    ToolboxModule::SaveSettings(doc);
    settings_.collection_enabled = desired_collection_enabled_.load(std::memory_order_acquire);
    doc.SetStruct(Name(), settings_);
}

void QuestProgressExportModule::DrawSettingsInternal()
{
    ToolboxModule::DrawSettingsInternal();
    const auto ui = AcquireUiState();
    bool enabled = ui->collection_desired;
    if (ImGui::Checkbox("Collect quest progress for Contract export", &enabled)) {
        RequestCollectionEnabled(enabled);
    }
    ImGui::ShowHelp("Runs independently of Quest Tracker, Completion, and other display windows. "
        "When disabled, hooks are unregistered on the game thread; stored history is kept.");
    if (!ui->collecting) {
        ImGui::TextDisabled("Collection is currently inactive.");
    }
    else if (ui->awaiting_fresh_observation) {
        ImGui::TextDisabled("Waiting for a fresh in-world observation before export.");
    }
    else if (ui->loading) {
        ImGui::TextDisabled("World is loading — export waits until observation is ready.");
    }
    ImGui::TextDisabled(
        "Contract exports: QuestProgress/exports/<account_uuid>/<character_uuid>/");
    const auto archive_health = archive_.Health();
    ImGui::TextDisabled(
        "Archive: %s | pending %llu rec / %llu B | durable seq %llu | %s",
        archive_health.collecting ? "collecting" : (archive_health.paused ? "paused" : "idle"),
        static_cast<unsigned long long>(archive_health.pending_records),
        static_cast<unsigned long long>(archive_health.pending_bytes),
        static_cast<unsigned long long>(archive_health.durable_sequence),
        archive_health.coverage_summary.c_str());
    if (!archive_health.last_error_message.empty()) {
        ImGui::TextDisabled("Archive last error: %s", archive_health.last_error_message.c_str());
    }
    ImGui::TextDisabled("DATA_CAPTURE_READY = NOT_READY (S1 owned + S2-A inventory + S2-B account storage; missing combat (not_audited); later slices: skillbar, position, NPC/social; foggrid uint32 sample only).");
    if (ImGui::Button("Export Contract v1")) {
        RequestExportContractV1(*ui);
    }
    ImGui::ShowHelp("Queues Contract export on the game thread. "
        "Writes that character's latest JSON and a history copy under exports/<account>/<character>/. "
        "Skipped when that character's progress is unchanged since its last export.");
    if (ImGui::Button("Export character archive")) {
        RequestExportCharacterArchive(*ui);
    }
    ImGui::ShowHelp("Exports a sealed archive-v1 bundle under "
        "exports/<account>/<character>/archive/<UTC>_<uuid>/ (manifest, coverage, stream segments). "
        "Does not stop collection. Contract v1 export is unchanged.");
}

void QuestProgressExportModule::RequestExportCharacterArchive(
    const QuestProgress::QuestProgressExportUiState& ui_at_click)
{
    session_.EnqueueFromUiSnapshot(ui_at_click, QuestProgress::ExportRequestKind::CharacterArchive);
}

std::shared_ptr<const LiveQuestView> QuestProgressExportModule::AcquireSnapshot() const
{
    return observation_.AcquireSnapshot();
}

QuestProgress::QuestProgressService& QuestProgressExportModule::progress()
{
    return progress_;
}

const QuestProgress::QuestProgressService& QuestProgressExportModule::progress() const
{
    return progress_;
}

QuestObservationService& QuestProgressExportModule::observation()
{
    return observation_;
}

void QuestProgressExportModule::RequestFullRefresh()
{
    if (observation_active_) {
        observation_.RequestFullRefresh();
    }
}

void QuestProgressExportModule::ExportCharacterArchive(const QuestProgress::ContractExportRequest& request)
{
    const auto slash = request.character_key.find('/');
    if (slash == std::string::npos) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL,
            L"Quest Progress Export: archive export failed (invalid character identity)");
        return;
    }
    if (archive_export_pending_) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL,
            L"Quest Progress Export: character archive export already in progress");
        return;
    }
    const auto account_uuid = request.character_key.substr(0, slash);
    const auto character_uuid = request.character_key.substr(slash + 1);
    const auto exported_at = QuestProgress::FormatCanonicalUtc(std::chrono::system_clock::now());
    const auto export_uuid = [&]() {
        auto hash = Sha256Hex(exported_at + request.character_key + "|archive");
        if (hash.size() > 32) {
            hash.resize(32);
        }
        return hash.empty() ? std::string("export") : hash;
    }();
    if (!archive_.RequestExportCharacterArchiveBundle(
            account_uuid,
            character_uuid,
            exported_at,
            export_uuid,
            QuestProgress::CompactUtcForFilename(exported_at))) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL,
            L"Quest Progress Export: character archive export could not be queued");
        return;
    }
    archive_export_pending_ = true;
}

void QuestProgressExportModule::ExportContractV1(const QuestProgress::ContractExportRequest& request)
{
    const auto snap = observation_.AcquireSnapshot();
    const bool loading = observation_.MapLoadLatched() || !snap || snap->loading || !snap->world_ready;
    const bool same_session = request.session_generation == session_.session_generation()
        && request.account_key == progress_.identity().account_key
        && request.character_key == progress_.identity().character_key;
    if (!same_session) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL,
            L"Quest Progress Export: export request no longer matches the current character session");
        return;
    }
    const auto block = QuestProgress::EvaluateContractExportBlockReason(
        initialized_,
        desired_collection_enabled_.load(std::memory_order_acquire),
        terminating_,
        observation_active_,
        progress_.identity().kind == QuestProgress::IdentityKind::Persistent
            && !progress_.identity().character_key.empty(),
        awaiting_fresh_observation_ || progress_.awaiting_post_bind_snapshot(),
        loading);
    switch (block) {
        case QuestProgress::ContractExportBlockReason::ModuleNotReady:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: module is not ready");
            return;
        case QuestProgress::ContractExportBlockReason::Terminating:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: Toolbox is shutting down");
            return;
        case QuestProgress::ContractExportBlockReason::CollectionDisabled:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: collection is disabled — enable it before exporting");
            return;
        case QuestProgress::ContractExportBlockReason::UnboundIdentity:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: Contract export requires a logged-in character with a persistent identity");
            return;
        case QuestProgress::ContractExportBlockReason::AwaitingFreshObservation:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: waiting for a fresh in-world observation after collection resume or character change");
            return;
        case QuestProgress::ContractExportBlockReason::Loading:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: world is loading — try again when observation is ready");
            return;
        case QuestProgress::ContractExportBlockReason::None:
            break;
    }

    progress_.Flush(false);

    const auto character = progress_.BuildExportCharacterSnapshot();
    if (!character) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL, L"Quest Progress Export: Contract export failed (invalid character identity)");
        return;
    }

    QuestProgress::AccountProgressStore export_store;
    export_store.account_key = progress_.account_store().account_key;
    export_store.store_format = QuestProgress::kStoreFormatId;
    export_store.store_version = {QuestProgress::kStoreFormatMajor, QuestProgress::kStoreFormatMinor};
    export_store.characters.emplace(character->character_key, *character);

    QuestProgress::ContractExportOptions fingerprint_options;
    fingerprint_options.exported_at_utc = kContractContentFingerprintExportedAt;
    fingerprint_options.bound_character_key = character->character_key;
    const auto fingerprint_export =
        QuestProgress::ExportAccountStoreToContractV1(export_store, fingerprint_options);
    if (fingerprint_export.status != QuestProgress::ContractExportStatus::Ok) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL, L"Quest Progress Export: Contract export failed");
        return;
    }
    const auto content_fingerprint = Sha256Hex(fingerprint_export.utf8_json);
    if (content_fingerprint.empty()) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL, L"Quest Progress Export: Contract export fingerprint failed");
        return;
    }

    const auto folder = Resources::GetPath(L"QuestProgress");
    if (!Resources::EnsureFolderExists(folder)) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL,
            L"Quest Progress Export: could not create QuestProgress folder");
        return;
    }
    const auto layout = QuestProgress::ResolveCharacterExportLayout(folder, character->character_key);
    if (!layout) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL,
            L"Quest Progress Export: Contract export failed (invalid character identity path)");
        return;
    }

    auto io = QuestProgress::MakeRealCharacterExportIo(Sha256Hex);
    if (QuestProgress::ShouldSkipUnchangedCharacterExport(*layout, content_fingerprint, io)) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL,
            L"Quest Progress Export: Contract unchanged since last export — skipped (no new file)");
        return;
    }

    const auto exported_at = QuestProgress::FormatCanonicalUtc(std::chrono::system_clock::now());
    QuestProgress::ContractExportOptions options;
    options.exported_at_utc = exported_at;
    options.producer_version = GWTOOLBOXDLL_VERSION;
    options.bound_character_key = character->character_key;
    const auto exported = QuestProgress::ExportAccountStoreToContractV1(export_store, options);
    if (exported.status != QuestProgress::ContractExportStatus::Ok) {
        WriteChat(GW::Chat::CHANNEL_GLOBAL, L"Quest Progress Export: Contract export failed");
        return;
    }

    const auto file_fingerprint = Sha256Hex(exported.utf8_json);
    const auto unique_suffix = file_fingerprint.size() >= 8 ? file_fingerprint.substr(0, 8) : file_fingerprint;
    const auto write = QuestProgress::WriteCharacterContractExport(
        *layout,
        exported.utf8_json,
        content_fingerprint,
        QuestProgress::CompactUtcForFilename(exported_at),
        unique_suffix,
        io);
    switch (write.status) {
        case QuestProgress::CharacterExportWriteStatus::SkippedUnchanged:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: Contract unchanged since last export — skipped (no new file)");
            return;
        case QuestProgress::CharacterExportWriteStatus::Written:
            break;
        case QuestProgress::CharacterExportWriteStatus::RejectedIdentity:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: Contract export failed (invalid character identity path)");
            return;
        case QuestProgress::CharacterExportWriteStatus::FailedCreateDirs:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: could not create character export folders");
            return;
        case QuestProgress::CharacterExportWriteStatus::FailedWriteHistory:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: could not write Contract history export file");
            return;
        case QuestProgress::CharacterExportWriteStatus::FailedPublishLatest:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: could not publish Contract latest export file");
            return;
        case QuestProgress::CharacterExportWriteStatus::FailedWriteMetadata:
            WriteChat(GW::Chat::CHANNEL_GLOBAL,
                L"Quest Progress Export: wrote export files but could not update fingerprint sidecars — retry export");
            return;
    }

    wchar_t file_location_wc[512];
    size_t msg_len = 0;
    const auto message = write.latest_path.wstring();
    constexpr size_t max_len = _countof(file_location_wc) - 1;
    for (size_t i = 0; i < message.length(); i++) {
        if (!message[i]) {
            break;
        }
        if (message[i] == L'\\') {
            file_location_wc[msg_len++] = message[i];
        }
        if (msg_len >= max_len) {
            break;
        }
        file_location_wc[msg_len++] = message[i];
    }
    file_location_wc[msg_len] = 0;
    wchar_t chat_message[1024];
    swprintf(
        chat_message,
        _countof(chat_message),
        L"Quest progress Contract v1 exported to <a=1>\x200C%s</a> (%zu quests)",
        file_location_wc,
        exported.diagnostics.quests_exported);
    WriteChat(GW::Chat::CHANNEL_GLOBAL, chat_message);
}
