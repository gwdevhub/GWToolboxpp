#pragma once

#include <GWCA/Constants/Maps.h>

#include <ToolboxWindow.h>
#include <Windows/Splits/SplitsProfile.h>

#include <array>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

class GoalClock;
struct GoalList;
struct ComparisonSplits;
struct RecentRun;

inline constexpr int kProfileCount = 3;
// int, not enum: also index arrays + settings.
inline constexpr int kProfileManual = 0;
inline constexpr int kProfileRunning = 1;
inline constexpr int kProfileSC = 2;

class SplitsWindow : public ToolboxWindow {
    SplitsWindow() = default;
    ~SplitsWindow() override = default;

public:
    static SplitsWindow& Instance()
    {
        static SplitsWindow instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Splits"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_STOPWATCH; }
    [[nodiscard]] const char* Description() const override { return "Speedrun timer that splits automatically on in-game goals"; }

    void Initialize() override;
    void Terminate() override;

    void Update(float delta) override;
    void Draw(IDirect3DDevice9* device) override;
    void DrawSettingsInternal() override;
    void DrawHelp() override;

    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void SaveSettings(SettingsDoc& doc) override;

    void StartRun();
    void ResetRun();
    void TriggerManualSplit();
    void SwitchProfile(int idx);
    [[nodiscard]] const char* PausedRunName() const;
    [[nodiscard]] double PausedRunTime() const;
    void ResumePausedRun();
    void DiscardPausedRun();
    [[nodiscard]] const char* StartDisabledReason() const;
    [[nodiscard]] const char* SplitDisabledReason() const;

    // Shared by all profiles on purpose.
    Color& ColorCompleted();
    Color& ColorActive();
    Color& ColorRealTime();
    Color& ColorGameTime();
    Color& ColorPbAhead();
    Color& ColorPbBehind();

    [[nodiscard]] SplitsProfile& ActiveProfile();
    [[nodiscard]] const SplitsProfile& ActiveProfile() const;
    [[nodiscard]] int ActiveProfileIdx() const;
    [[nodiscard]] std::array<SplitsProfile, kProfileCount>& Profiles();

    [[nodiscard]] const GoalClock& Clock() const;
    [[nodiscard]] GoalList* List();
    [[nodiscard]] const GoalList* LastRunList() const;
    [[nodiscard]] const GoalClock& LastRunClock() const;
    [[nodiscard]] const ComparisonSplits& LastRunComparison() const;
    [[nodiscard]] bool LastRunFailed() const;
    [[nodiscard]] double TotalPausedReal() const;

    void NewActiveList(const char* name);
    // clear_preset=false for auto-saves: only user Save turn preset into plain list.
    void SaveActiveList(bool clear_preset = true);
    void LoadActiveList(const std::wstring& path);
    // keep_preset: SC auto-detect only. Set before LoadPB so history read from Defaults\.
    void SetActiveList(GoalList list, bool keep_preset = false);
    [[nodiscard]] const std::vector<std::pair<std::string, std::wstring>>& GetSavedLists() const;
    [[nodiscard]] const std::unordered_map<GW::Constants::MapID, std::vector<std::pair<std::string, std::wstring>>>& GetSavedListsByArea() const;

    [[nodiscard]] const ComparisonSplits& ActiveComparison() const;
    // For an attempt shown in Run History: DoA's PB is laid out in that attempt's own rotation.
    [[nodiscard]] ComparisonSplits ComparisonFor(const GoalList& list, SplitsProfile::ComparisonMode mode) const;
    [[nodiscard]] const ComparisonSplits& Comparison(SplitsProfile::ComparisonMode mode) const;

    [[nodiscard]] const std::vector<RecentRun>& RecentRuns() const;
    [[nodiscard]] int HistoryGeneration() const;
    [[nodiscard]] int PBAttemptNumber(bool game) const;
    [[nodiscard]] double PBTotal(bool game) const;
    [[nodiscard]] const std::vector<int>& BestSegRealAttempt() const;
    [[nodiscard]] const std::vector<int>& BestSegGameAttempt() const;

    [[nodiscard]] std::vector<RecentRun> LoadFullRunHistory() const;
    // Renumbers: reload LoadFullRunHistory() after.
    void DeleteRunsFromHistory(const std::vector<int>& attempt_numbers);
    void ClearRunHistory();

    void DrawNuzlockeSection();
    [[nodiscard]] bool NuzlockePointsEnabled() const;
    [[nodiscard]] int NuzlockeTotalPoints() const;
};
