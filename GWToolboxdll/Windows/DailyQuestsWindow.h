#pragma once
#include <ToolboxWindow.h>
#include <Utils/GuiUtils.h> // GuiUtils::EncString
namespace GW::Constants {
    enum class QuestID : uint32_t;
}
class DailyQuests : public ToolboxWindow {
    ~DailyQuests() override = default;

public:
    static DailyQuests& Instance()
    {
        static DailyQuests instance;
        return instance;
    }
    DailyQuests() { show_menubutton = can_show_in_main_window; }
    [[nodiscard]] const char* Name() const override { return "Daily Quests"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CALENDAR_ALT; }
    void Initialize() override;
    void Terminate() override;
    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void SaveSettings(SettingsDoc& doc) override;
    void DrawSettingsInternal() override;

    struct Settings {
        bool show_zaishen_bounty_in_window = true;
        bool show_zaishen_combat_in_window = true;
        bool show_zaishen_missions_in_window = true;
        bool show_zaishen_vanquishes_in_window = true;
        bool show_wanted_quests_in_window = true;
        bool show_nicholas_in_window = true;
        bool show_weekly_bonus_pve_in_window = true;
        bool show_weekly_bonus_pvp_in_window = true;
        bool show_other_searing_dailies = false;
        bool notify_zaishen_mission_outpost = true;
        int nicholas_withdraw_gott_count = 5;
        int daily_quest_window_count = 90;
    };
    void DrawHelp() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9* pDevice) override;

public:
    // Both Nicholases can be traded with 5 times per rotation for a full set of gifts.
    // Item counts are shown as the total needed for all 5 trades, not the amount for a single trade.
    static constexpr uint32_t NICHOLAS_TRADES_PER_ROTATION = 5;
    // Nicholas Sandford (pre-searing) always collects 5 of the daily item per trade.
    static constexpr uint32_t NICHOLAS_SANDFORD_ITEMS_PER_TRADE = 5;

    class QuestData {
    protected:
        std::unique_ptr<GuiUtils::EncString> name_english;
        std::unique_ptr<GuiUtils::EncString> name_translated;

    public:
        const GW::Constants::MapID map_id;
        std::wstring enc_name;
        const wchar_t* quest_location_enc = nullptr; // Expected location field in the quest log for this quest type
        QuestData(GW::Constants::MapID map_id = (GW::Constants::MapID)0, const wchar_t* enc_name = nullptr);
        QuestData(QuestData&&) noexcept = default;
        QuestData& operator=(QuestData&&) noexcept = default;
        // Assert that encoded strings are nulled. Because QuestData structs are static, this destructor is not guaranteed to run!!
        ~QuestData();
        const char* GetMapName();
        const std::string& GetRegionName();
        const char* GetQuestName();
        const wchar_t* GetQuestNameEnc();
        const std::wstring& GetWikiName();
        virtual const GW::Constants::MapID GetQuestGiverOutpost();
        void Travel();
        // Initialise encoded strings at runtime, allows us to code the daily quests arrays at compile time
        virtual void Decode(bool force = false);
        // Clear out any encoded strings to ensure any decoding errors are thrown within the lifecycle of the application
        void Terminate();
    };
    class NicholasCycleData : public QuestData {
    public:
        const uint32_t quantity;
        NicholasCycleData(const wchar_t* enc_name, uint32_t quantity, GW::Constants::MapID map_id);
        size_t GetCollectedQuantity();
        void Decode(bool force = false) override;
    };

    // Returned by all quest getters. Contains the quest data and the timestamp
    // at which this quest will be replaced by the next one in the rotation.
    struct DailyQuestResult {
        QuestData* quest;
        time_t next_rollover;
    };

    static DailyQuestResult GetZaishenBounty(time_t unix = 0);
    static DailyQuestResult GetZaishenVanquish(time_t unix = 0);
    static DailyQuestResult GetZaishenMission(time_t unix = 0);
    static DailyQuestResult GetZaishenCombat(time_t unix = 0);
    static DailyQuestResult GetNicholasTheTraveller(time_t unix = 0);
    // Returns the next time Nicholas the Traveler collects this item, or `now` if he's collecting it already
    static time_t GetTimestampFromNicholasTheTraveller(DailyQuests::NicholasCycleData* data, time_t now = 0);
    static DailyQuestResult GetNicholasSandford(time_t unix = 0);
    // Returns the next time Nicholas Sandford collects this item, or `now` if he's collecting it already.
    // Items appear several times in the pre-searing cycle; the soonest occurrence is returned.
    static time_t GetTimestampFromNicholasSandford(DailyQuests::QuestData* data, time_t now = 0);
    static DailyQuestResult GetVanguardQuest(time_t unix = 0);
    static DailyQuestResult GetWantedByShiningBlade(time_t unix = 0);
    static DailyQuestResult GetWeeklyPvEBonus(time_t unix = 0);
    static DailyQuestResult GetWeeklyPvPBonus(time_t unix = 0);
    // Returns info about the nicholas item if the given item name matches
    static NicholasCycleData* GetNicholasItemInfo(const wchar_t* item_name_encoded);
    // Returns info about the Nicholas Sandford (pre-searing) item if the given item name matches
    static QuestData* GetNicholasSandfordItemInfo(const wchar_t* item_name_encoded);
    static bool IsNicholasItem(const GW::Item* item);
    struct NicholasIngredientInfo {
        const wchar_t* ingredient;
        const wchar_t* nicholas_item;
        uint32_t ingredient_quantity;
    };
    // Returns info about the Nicholas item crafted from the given ingredient enc name, if a match is found
    static const NicholasIngredientInfo* GetNicholasIngredientInfo(const wchar_t* ingredient_enc);

    struct ZaishenCoinReward {
        uint32_t nm;
        uint32_t hm;
    };
    // Returns the copper zaishen coin reward for a given quest, or nullptr if not found.
    // Generated from the Guild Wars wiki via tools/generate_zaishen_coins.py.
    static const ZaishenCoinReward* GetZaishenCoinReward(GW::Constants::QuestID quest_id);
};
