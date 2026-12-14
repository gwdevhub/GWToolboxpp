#pragma once

#include <ToolboxModule.h>
#include <Modules/CharacterArchiveService.h>
#include <Modules/CharacterAccountStorageObservation.h>
#include <Modules/CharacterInventoryObservation.h>
#include <Modules/HallOfMonumentsModule.h>
#include <Modules/QuestObservationService.h>
#include <Modules/QuestProgressExportPolicy.h>
#include <Modules/QuestProgressService.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

class QuestProgressExportModule : public ToolboxModule {
    QuestProgressExportModule() = default;
    ~QuestProgressExportModule() override = default;

public:
    static QuestProgressExportModule& Instance()
    {
        static QuestProgressExportModule instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Quest Progress Export"; }
    [[nodiscard]] const char* Description() const override
    {
        return "Independent Contract v1 progress collection and export (not tied to Quest Tracker visibility)";
    }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_SAVE; }

    void Initialize() override;
    void Update(float delta) override;
    void SignalTerminate() override;
    [[nodiscard]] bool CanTerminate() override;
    void Terminate() override;
    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void SaveSettings(SettingsDoc& doc) override;
    void DrawSettingsInternal() override;

    std::shared_ptr<const QuestProgress::QuestProgressExportUiState> AcquireUiState() const;
    std::shared_ptr<const LiveQuestView> AcquireSnapshot() const;

    QuestProgress::QuestProgressService& progress();
    const QuestProgress::QuestProgressService& progress() const;
    QuestObservationService& observation();

    void RequestCollectionEnabled(bool enabled);
    void RequestExportContractV1(const QuestProgress::QuestProgressExportUiState& ui_at_click);
    void RequestExportCharacterArchive(const QuestProgress::QuestProgressExportUiState& ui_at_click);
    void RequestFullRefresh();

    struct Settings {
        bool collection_enabled = true;
    };

private:
    void SyncCollectionLifecycle();
    void StartCollectionSession();
    void StopCollectionSession();
    void MaybeRefreshHallOfMonuments();
    void MarkFreshObservationSatisfied();
    void ExportContractV1(const QuestProgress::ContractExportRequest& request);
    void ExportCharacterArchive(const QuestProgress::ContractExportRequest& request);
    void PollPendingArchiveExport();
    void ConfigureArchiveEngine();
    [[nodiscard]] bool collecting() const;

    Settings settings_{};
    std::atomic<bool> desired_collection_enabled_{true};
    QuestProgress::QuestProgressExportSession session_;
    QuestObservationService observation_{};
    QuestProgress::QuestProgressService progress_{};
    QuestProgress::Archive::CharacterArchiveService archive_{};
    QuestProgress::Archive::CharacterInventoryObservation inventory_observation_{};
    QuestProgress::Archive::CharacterAccountStorageObservation account_storage_observation_{};
    HallOfMonumentsAchievements hom_achievements_{};
    std::wstring hom_requested_character_{};
    std::string hom_ingested_fingerprint_{};
    bool initialized_ = false;
    bool terminating_ = false;
    bool observation_active_ = false;
    bool awaiting_fresh_observation_ = false;
    bool resume_session_gap_pending_ = false;
    bool archive_force_baseline_ = true;
    bool archive_export_pending_ = false;
    uint64_t inventory_map_epoch_ = 0;
    std::optional<uint32_t> inventory_last_map_id_{};
    bool inventory_loading_boundary_active_ = false;
};
