#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace QuestProgress {

inline bool ShouldRunCollection(bool module_ready, bool collection_enabled, bool terminating)
{
    return module_ready && collection_enabled && !terminating;
}

enum class CollectionLifecycleAction {
    None = 0,
    Start,
    Stop,
};

inline CollectionLifecycleAction NextCollectionLifecycleAction(
    bool module_ready,
    bool terminating,
    bool desired_enabled,
    bool observation_active)
{
    if (!module_ready || terminating) {
        return observation_active ? CollectionLifecycleAction::Stop : CollectionLifecycleAction::None;
    }
    if (desired_enabled && !observation_active) {
        return CollectionLifecycleAction::Start;
    }
    if (!desired_enabled && observation_active) {
        return CollectionLifecycleAction::Stop;
    }
    return CollectionLifecycleAction::None;
}

enum class ContractExportBlockReason {
    None = 0,
    ModuleNotReady,
    CollectionDisabled,
    Terminating,
    UnboundIdentity,
    AwaitingFreshObservation,
    Loading,
};

enum class ExportRequestOutcome {
    None = 0,
    Executed,
    Superseded,
    CollectionDisabled,
    Terminating,
    ModuleNotReady,
    UnboundIdentity,
    AwaitingFreshObservation,
    Loading,
    Logout,
    AccountMismatch,
    CharacterMismatch,
    SessionMismatch,
    NotReady,
};

enum class ExportRequestKind {
    ContractV1 = 0,
    CharacterArchive,
};

inline ContractExportBlockReason EvaluateContractExportBlockReason(
    bool module_ready,
    bool collection_enabled,
    bool terminating,
    bool observation_active,
    bool identity_persistent,
    bool awaiting_fresh_observation,
    bool loading)
{
    if (!module_ready) {
        return ContractExportBlockReason::ModuleNotReady;
    }
    if (terminating) {
        return ContractExportBlockReason::Terminating;
    }
    if (!collection_enabled || !observation_active) {
        return ContractExportBlockReason::CollectionDisabled;
    }
    if (!identity_persistent) {
        return ContractExportBlockReason::UnboundIdentity;
    }
    if (awaiting_fresh_observation) {
        return ContractExportBlockReason::AwaitingFreshObservation;
    }
    if (loading) {
        return ContractExportBlockReason::Loading;
    }
    return ContractExportBlockReason::None;
}

struct QuestProgressExportUiState {
    bool module_ready = false;
    bool collection_desired = false;
    bool observation_active = false;
    bool collecting = false;
    bool awaiting_fresh_observation = false;
    bool terminating = false;
    bool loading = false;
    bool world_ready = false;
    bool identity_persistent = false;
    bool export_allowed = false;
    ContractExportBlockReason export_block = ContractExportBlockReason::ModuleNotReady;
    std::string account_key;
    std::string character_key;
    uint64_t session_generation = 0;
    uint64_t ui_epoch = 0;
};

struct ContractExportRequest {
    ExportRequestKind kind = ExportRequestKind::ContractV1;
    std::string account_key;
    std::string character_key;
    uint64_t session_generation = 0;
    uint64_t ui_epoch = 0;
    bool click_export_allowed = true;
    ContractExportBlockReason click_block = ContractExportBlockReason::None;
};

inline bool TrackerShouldTreatSnapshotAsInteractive(const QuestProgressExportUiState& ui)
{
    return ui.collection_desired && ui.collecting && !ui.terminating && ui.world_ready && !ui.loading
        && ui.export_block != ContractExportBlockReason::CollectionDisabled;
}

inline bool TrackerShouldTreatSnapshotAsInteractive(
    bool collection_enabled,
    bool observation_active,
    bool terminating,
    bool snapshot_world_ready)
{
    QuestProgressExportUiState ui;
    ui.collection_desired = collection_enabled;
    ui.observation_active = observation_active;
    ui.collecting = collection_enabled && observation_active && !terminating;
    ui.terminating = terminating;
    ui.world_ready = snapshot_world_ready;
    ui.loading = !snapshot_world_ready;
    return TrackerShouldTreatSnapshotAsInteractive(ui);
}

struct ExportFrameSignals {
    bool module_ready = false;
    bool terminating = false;
    bool observation_active = false;
    bool logout = false;
    bool map_load_latched = false;
    bool snapshot_present = false;
    bool snapshot_world_ready = false;
    bool snapshot_loading = false;
    bool sampled_persistent = false;
    std::string sampled_account;
    std::string sampled_character;
};

struct ExportFrameResult {
    CollectionLifecycleAction lifecycle = CollectionLifecycleAction::None;
    bool unbind_identity = false;
    bool bind_fresh_identity = false;
    bool execute_export = false;
    ExportRequestOutcome outcome = ExportRequestOutcome::None;
    ContractExportRequest request{};
    QuestProgressExportUiState ui{};
};

class QuestProgressExportSession {
public:
    using ExportSink = std::function<void(const ContractExportRequest&)>;

    void SetDesiredEnabled(bool enabled)
    {
        std::scoped_lock lock(mutex_);
        desired_enabled_ = enabled;
        ++ui_epoch_;
        if (!enabled) {
            if (pending_) {
                last_outcome_ = ExportRequestOutcome::CollectionDisabled;
                pending_.reset();
            }
            account_key_.clear();
            character_key_.clear();
            identity_persistent_ = false;
            awaiting_fresh_ = true;
            loading_ = true;
            ++session_generation_;
            published_ = std::make_shared<QuestProgressExportUiState>(BuildUiLocked(false));
            return;
        }
        auto next = published_ ? *published_ : QuestProgressExportUiState{};
        next.collection_desired = true;
        next.collecting = false;
        next.export_allowed = false;
        next.export_block = ContractExportBlockReason::AwaitingFreshObservation;
        next.ui_epoch = ui_epoch_;
        published_ = std::make_shared<QuestProgressExportUiState>(std::move(next));
    }

    [[nodiscard]] std::shared_ptr<const QuestProgressExportUiState> AcquireUiState() const
    {
        std::scoped_lock lock(mutex_);
        if (published_) {
            return published_;
        }
        return std::make_shared<QuestProgressExportUiState>();
    }

    void EnqueueExportRequest(ContractExportRequest request)
    {
        std::scoped_lock lock(mutex_);
        if (pending_ && !SameContext(*pending_, request)) {
            last_outcome_ = ExportRequestOutcome::Superseded;
        }
        pending_ = std::move(request);
    }

    void EnqueueFromUiSnapshot(
        const QuestProgressExportUiState& ui,
        ExportRequestKind kind = ExportRequestKind::ContractV1)
    {
        ContractExportRequest request;
        request.kind = kind;
        request.account_key = ui.account_key;
        request.character_key = ui.character_key;
        request.session_generation = ui.session_generation;
        request.ui_epoch = ui.ui_epoch;
        request.click_export_allowed = ui.export_allowed && !ui.loading;
        request.click_block = ui.export_block;
        if (!request.click_export_allowed && request.click_block == ContractExportBlockReason::None) {
            request.click_block = ContractExportBlockReason::Loading;
        }
        EnqueueExportRequest(std::move(request));
    }

    void PublishUi(QuestProgressExportUiState ui)
    {
        std::scoped_lock lock(mutex_);
        PublishUiLocked(std::move(ui));
    }

    ExportFrameResult ProcessExportFrame(
        const ExportFrameSignals& signals,
        const ExportSink& sink,
        const std::function<void()>& before_commit = {},
        const std::function<void()>& after_commit = {})
    {
        ExportFrameResult result;
        std::optional<ContractExportRequest> candidate_request;
        std::optional<ContractExportRequest> committed_request;
        uint64_t built_epoch = 0;
        {
            std::scoped_lock lock(mutex_);
            const bool desired = desired_enabled_;
            result.lifecycle = NextCollectionLifecycleAction(
                signals.module_ready, signals.terminating, desired, signals.observation_active);

            const bool drop_session = result.lifecycle == CollectionLifecycleAction::Stop
                || signals.terminating
                || !signals.module_ready
                || !desired;
            if (drop_session && (identity_persistent_ || !account_key_.empty() || signals.observation_active)) {
                result.unbind_identity = identity_persistent_ || !account_key_.empty();
                account_key_.clear();
                character_key_.clear();
                identity_persistent_ = false;
                awaiting_fresh_ = true;
                loading_ = true;
                ++session_generation_;
            }

            const bool collecting = ShouldRunCollection(signals.module_ready, desired, signals.terminating)
                && signals.observation_active
                && result.lifecycle != CollectionLifecycleAction::Stop;

            if (signals.logout) {
                result.unbind_identity = true;
                account_key_.clear();
                character_key_.clear();
                identity_persistent_ = false;
                awaiting_fresh_ = true;
                loading_ = true;
                ++session_generation_;
            }

            const bool block_ready = signals.map_load_latched || signals.snapshot_loading
                || !signals.snapshot_world_ready || !signals.snapshot_present;
            loading_ = signals.logout || block_ready;

            if (collecting && !signals.logout && !loading_
                && signals.sampled_persistent
                && !signals.sampled_account.empty()
                && !signals.sampled_character.empty()) {
                const bool new_session = !identity_persistent_
                    || account_key_ != signals.sampled_account
                    || character_key_ != signals.sampled_character;
                if (new_session) {
                    ++session_generation_;
                    account_key_ = signals.sampled_account;
                    character_key_ = signals.sampled_character;
                    identity_persistent_ = true;
                    awaiting_fresh_ = true;
                    result.bind_fresh_identity = true;
                }
                awaiting_fresh_ = false;
            }

            std::optional<ContractExportRequest> request = std::move(pending_);
            pending_.reset();
            if (request) {
                result.request = *request;
                result.outcome = Decide(*request, signals, desired, collecting);
                if (result.outcome == ExportRequestOutcome::Executed) {
                    candidate_request = *request;
                }
                else {
                    last_outcome_ = result.outcome;
                }
            }

            result.ui = BuildUi(signals, desired, collecting && result.lifecycle != CollectionLifecycleAction::Stop);
            result.ui.ui_epoch = ui_epoch_;
            built_epoch = ui_epoch_;
        }

        if (before_commit) {
            before_commit();
        }

        {
            std::scoped_lock lock(mutex_);
            if (candidate_request) {
                if (desired_enabled_ && ui_epoch_ == built_epoch) {
                    committed_request = std::move(candidate_request);
                    result.execute_export = true;
                }
                else {
                    result.outcome = ExportRequestOutcome::CollectionDisabled;
                }
                last_outcome_ = result.outcome;
            }
            PublishUiLocked(std::move(result.ui));
            result.ui = published_ ? *published_ : QuestProgressExportUiState{};
        }

        if (committed_request && after_commit) {
            after_commit();
        }
        if (committed_request && sink) {
            sink(*committed_request);
        }
        return result;
    }

    [[nodiscard]] ExportRequestOutcome last_outcome() const
    {
        std::scoped_lock lock(mutex_);
        return last_outcome_;
    }

    [[nodiscard]] bool has_pending_request() const
    {
        std::scoped_lock lock(mutex_);
        return pending_.has_value();
    }

    [[nodiscard]] uint64_t session_generation() const
    {
        std::scoped_lock lock(mutex_);
        return session_generation_;
    }

private:
    static bool SameContext(const ContractExportRequest& a, const ContractExportRequest& b)
    {
        return a.kind == b.kind
            && a.account_key == b.account_key
            && a.character_key == b.character_key
            && a.session_generation == b.session_generation;
    }

    [[nodiscard]] ExportRequestOutcome Decide(
        const ContractExportRequest& request,
        const ExportFrameSignals& signals,
        bool desired,
        bool collecting) const
    {
        if (!signals.module_ready) {
            return ExportRequestOutcome::ModuleNotReady;
        }
        if (signals.terminating) {
            return ExportRequestOutcome::Terminating;
        }
        if (!desired || !collecting) {
            return ExportRequestOutcome::CollectionDisabled;
        }
        if (signals.logout) {
            return ExportRequestOutcome::Logout;
        }
        if (loading_ || signals.map_load_latched || signals.snapshot_loading || !signals.snapshot_world_ready
            || !signals.snapshot_present) {
            return ExportRequestOutcome::Loading;
        }
        if (!request.click_export_allowed) {
            return OutcomeForBlockedClick(request.click_block);
        }
        if (!identity_persistent_ || account_key_.empty() || character_key_.empty()) {
            return ExportRequestOutcome::UnboundIdentity;
        }
        if (!signals.sampled_persistent || signals.sampled_account.empty() || signals.sampled_character.empty()) {
            return ExportRequestOutcome::NotReady;
        }
        if (request.session_generation != session_generation_
            || request.account_key != account_key_
            || request.character_key != character_key_
            || signals.sampled_account != account_key_
            || signals.sampled_character != character_key_) {
            if (request.account_key != account_key_ || request.account_key != signals.sampled_account) {
                return ExportRequestOutcome::AccountMismatch;
            }
            if (request.character_key != character_key_ || request.character_key != signals.sampled_character) {
                return ExportRequestOutcome::CharacterMismatch;
            }
            return ExportRequestOutcome::SessionMismatch;
        }
        if (awaiting_fresh_) {
            return ExportRequestOutcome::AwaitingFreshObservation;
        }
        return ExportRequestOutcome::Executed;
    }

    [[nodiscard]] QuestProgressExportUiState BuildUi(
        const ExportFrameSignals& signals, bool desired, bool collecting) const
    {
        QuestProgressExportUiState ui;
        ui.module_ready = signals.module_ready;
        ui.collection_desired = desired;
        ui.observation_active = signals.observation_active && desired;
        ui.collecting = collecting && desired;
        ui.terminating = signals.terminating;
        ui.loading = loading_ || signals.map_load_latched;
        ui.world_ready = !ui.loading && signals.snapshot_world_ready && !signals.snapshot_loading;
        ui.awaiting_fresh_observation = awaiting_fresh_;
        ui.identity_persistent = identity_persistent_;
        ui.account_key = account_key_;
        ui.character_key = character_key_;
        ui.session_generation = session_generation_;
        ui.export_block = EvaluateContractExportBlockReason(
            ui.module_ready,
            desired && collecting,
            ui.terminating,
            ui.observation_active,
            ui.identity_persistent,
            ui.awaiting_fresh_observation,
            ui.loading || !ui.world_ready);
        ui.export_allowed = ui.export_block == ContractExportBlockReason::None;
        return ui;
    }

    static ExportRequestOutcome OutcomeForBlockedClick(ContractExportBlockReason block)
    {
        switch (block) {
        case ContractExportBlockReason::None:
            return ExportRequestOutcome::Loading;
        case ContractExportBlockReason::ModuleNotReady:
            return ExportRequestOutcome::ModuleNotReady;
        case ContractExportBlockReason::CollectionDisabled:
            return ExportRequestOutcome::CollectionDisabled;
        case ContractExportBlockReason::Terminating:
            return ExportRequestOutcome::Terminating;
        case ContractExportBlockReason::UnboundIdentity:
            return ExportRequestOutcome::UnboundIdentity;
        case ContractExportBlockReason::AwaitingFreshObservation:
            return ExportRequestOutcome::AwaitingFreshObservation;
        case ContractExportBlockReason::Loading:
            return ExportRequestOutcome::Loading;
        }
        return ExportRequestOutcome::NotReady;
    }

    void PublishUiLocked(QuestProgressExportUiState ui)
    {
        if (ui.ui_epoch != ui_epoch_) {
            return;
        }
        if (!desired_enabled_) {
            ui = BuildUiLocked(false);
        }
        published_ = std::make_shared<QuestProgressExportUiState>(std::move(ui));
    }

    [[nodiscard]] QuestProgressExportUiState BuildUiLocked(bool /*desired*/) const
    {
        QuestProgressExportUiState ui;
        ui.collection_desired = false;
        ui.collecting = false;
        ui.export_allowed = false;
        ui.export_block = ContractExportBlockReason::CollectionDisabled;
        ui.loading = true;
        ui.world_ready = false;
        ui.awaiting_fresh_observation = true;
        ui.identity_persistent = false;
        ui.session_generation = session_generation_;
        ui.ui_epoch = ui_epoch_;
        return ui;
    }

    mutable std::mutex mutex_;
    bool desired_enabled_ = true;
    bool identity_persistent_ = false;
    bool awaiting_fresh_ = true;
    bool loading_ = true;
    uint64_t session_generation_ = 0;
    uint64_t ui_epoch_ = 0;
    std::string account_key_;
    std::string character_key_;
    std::optional<ContractExportRequest> pending_;
    ExportRequestOutcome last_outcome_ = ExportRequestOutcome::None;
    std::shared_ptr<QuestProgressExportUiState> published_;
};

}
