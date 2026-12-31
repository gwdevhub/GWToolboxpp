#include "stdafx.h"

#include <bit>
#include <set>

#include <GWCA/Context/GuildContext.h>

#include <GWCA/Constants/AgentIDs.h>
#include <GWCA/Constants/Constants.h>
#include <GWCA/Constants/Maps.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/GamePos.h>

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/NPC.h>
#include <GWCA/GameEntities/Friendslist.h>

#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/FriendListMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include <Defines.h>
#include <Utils/GuiUtils.h>
#include <Constants/EncStrings.h>

#include <Windows/AgentAppearanceWindow.h>

#include <Utils/ToolboxUtils.h>
#include <Utils/TextUtils.h>
#include <Utils/SettingsDoc.h>
#include <Modules/Resources.h>
#include <GWCA/Managers/GameThreadMgr.h>

namespace AgentAppearanceLegacy {
    struct RuleFields {
        uint32_t mapId = 0;
        float size = 0.f;
        std::optional<bool> override_color;
        std::optional<bool> override_border_thickness;
        std::optional<bool> override_shape;
        std::optional<bool> override_scale;
        std::optional<uint32_t> agent_types;
        std::optional<int> agent_type;
        std::optional<uint32_t> allegiances;
        std::optional<int> allegiance;
        int gadget_state = 0;
    };
}

namespace {

    using CustomAgent = AgentAppearanceWindow::CustomAgent;
    using RuleSettings = AgentAppearanceWindow::RuleSettings;
    using AgentAppearance = AgentAppearanceWindow::AgentAppearance;
    using MarkerAppearance = AgentAppearanceWindow::MarkerAppearance;
    using Shape_e = AgentAppearanceWindow::Shape_e;
    using CircleStyle = AgentAppearanceWindow::CircleStyle;
    using enum AgentAppearanceWindow::Shape_e;
    using AgentType = AgentAppearanceWindow::AgentType;
    using DeadState = AgentAppearanceWindow::DeadState;
    using enum AgentAppearanceWindow::CombatState;
    using enum AgentAppearanceWindow::WeaponState;
    using enum AgentAppearanceWindow::DeadState;
    using enum AgentAppearanceWindow::QuestState;
    using enum AgentAppearanceWindow::AgentType;
    using enum AgentAppearanceWindow::TargetState;
    using enum AgentAppearanceWindow::PlayerRelation;
    constexpr auto LayerCount = AgentAppearanceWindow::LayerCount;

    struct AllegianceChoice {
        const char* label;
        GW::Constants::Allegiance value;
    };
    constexpr AllegianceChoice allegiance_choices[] = {
        {"Ally", GW::Constants::Allegiance::Ally_NonAttackable},
        {"Neutral", GW::Constants::Allegiance::Neutral},
        {"Enemy", GW::Constants::Allegiance::Enemy},
        {"Spirit/Pet", GW::Constants::Allegiance::Spirit_Pet},
        {"Minion", GW::Constants::Allegiance::Minion},
        {"NPC/Minipet", GW::Constants::Allegiance::Npc_Minipet},
    };
    constexpr uint32_t AllegianceBit(const GW::Constants::Allegiance value)
    {
        return 1u << static_cast<uint32_t>(value);
    }
    std::string AllegianceLabel(const uint32_t allegiances)
    {
        std::string names;
        for (const auto& choice : allegiance_choices) {
            if (!(allegiances & AllegianceBit(choice.value))) continue;
            if (!names.empty()) names += ", ";
            names += choice.label;
        }
        return names.empty() ? "Any" : names;
    }
    constexpr Shape_e selectable_shapes[] = {Tear, Circle, Quad, Star};
    constexpr const char* shape_names[] = {"Tear", "Circle", "Square", "Star"};
    constexpr const char* layer_names[] = {"1 (Interactive)", "2", "3", "4", "5 (Back)"};
    constexpr auto AllAgentTypes = AgentAppearanceWindow::AllAgentTypes;
    constexpr auto rule_drag_payload = "AppearanceRule";
    struct AgentTypeChoice {
        const char* label;
        AgentType type;
    };
    constexpr AgentTypeChoice agent_type_choices[] = {{"Item", Item}, {"Gadget", Gadget}, {"NPC", NPC}, {"Player", Player}, {"Other", Any}};
    constexpr const char* player_relation_names[] = {"Any", "Self", "Other player", "Friend", "Guild member", "My party", "In a party"};
    constexpr uint32_t TypeBit(const AgentType type)
    {
        return 1u << type;
    }
    constexpr Color default_profession_colors[] = {0xFF666666, 0xFFEEAA33, 0xFF55AA00, 0xFF4444BB, 0xFF00AA55, 0xFF8800AA,
                                                   0xFFBB3333, 0xFFAA0088, 0xFF00AAAA, 0xFF996600, 0xFF7777CC};

    struct SpiritDefault {
        const wchar_t* enc_name;
        Color color;
    };
    const SpiritDefault spirit_defaults[] = {
        {GW::EncStrings::SpiritOfExtinction, 0x3200FF00},
        {GW::EncStrings::SpiritOfQuickeningZephyr, 0x320000FF},
        {GW::EncStrings::SpiritOfWinnowing, 0x3200FFFF},
        {GW::EncStrings::SpiritOfFrozenSoil, 0x00FEFFFF},
        {GW::EncStrings::SpiritOfSymbiosis, 0x00FF00FF}
    };

    enum AgentFlag : uint32_t {
        FlagDead = 1u,
        FlagQuest = 2u,
        FlagCombat = 4u,
        FlagTargeted = 8u,
        FlagWeapon = 16u,
        FlagBoss = 128u,
        FlagMarked = 256u,
        FlagTargettable = 512u
    };
    constexpr uint32_t TargetFlags = FlagTargeted | FlagMarked;
    enum RelationFlag : uint32_t {
        RelationSelf = 1u,
        RelationFriend = 2u,
        RelationGuild = 4u,
        RelationMyParty = 8u,
        RelationInParty = 16u
    };
    enum RuleCheck : uint32_t {
        CheckIdentifier = 1u,
        CheckProfession = 2u,
        CheckGadget = 4u,
        CheckSelf = 8u,
        CheckFriend = 16u,
        CheckGuild = 32u,
        CheckMyParty = 64u,
        CheckAnyParty = 128u,
        CheckName = 256u,
        CheckEncName = 512u
    };
    enum RuleProperty : uint32_t {
        PropShape = 1u,
        PropColor = 2u,
        PropBorderColor = 4u,
        PropScale = 8u,
        PropBorderThickness = 16u,
        PropBrightness = 32u,
        AllProperties = 63u
    };
    constexpr uint32_t relation_flags[] = {0u, RelationSelf, RelationSelf, RelationFriend, RelationGuild, RelationMyParty, RelationInParty};
    constexpr uint32_t relation_checks[] = {0u, CheckSelf, CheckSelf, CheckFriend, CheckGuild, CheckMyParty, CheckAnyParty};

    struct CompiledRule {
        const AppearanceRule* rule = nullptr;
        uint32_t required_flags = 0;
        uint32_t rejected_flags = 0;
        uint32_t required_relations = 0;
        uint32_t rejected_relations = 0;
        uint32_t identifier = 0;
        const TextUtils::SearchPattern<wchar_t>* name_pattern = nullptr;
    };
    struct RuleBucket {
        std::vector<CompiledRule> rules;
        uint32_t checks = 0;
    };
    struct MatchKey {
        uint32_t identifier = 0;
        uint32_t map_id = 0;
        uint32_t flags = 0;
        int allegiance = -1;
        GW::Constants::Profession profession = GW::Constants::Profession::None;
        AgentType type = Any;
        uint32_t relations = 0;
        bool operator==(const MatchKey&) const = default;
    };
    bool ParseEncName(const std::string& text, std::vector<uint16_t>& out)
    {
        out.clear();
        const char* cursor = text.c_str();
        while (*cursor) {
            if (std::isspace(static_cast<unsigned char>(*cursor))) {
                ++cursor;
                continue;
            }
            char* end = nullptr;
            const auto value = std::strtoul(cursor, &end, 16);
            if (end == cursor || value > 0xFFFF || (*end && !std::isspace(static_cast<unsigned char>(*end)))) return false;
            out.push_back(static_cast<uint16_t>(value));
            cursor = end;
        }
        return true;
    }

    bool EncNameIs(const std::vector<uint16_t>& enc_name, const std::wstring_view encoded)
    {
        return std::ranges::equal(enc_name, encoded, [](const uint16_t a, const wchar_t b) { return a == b; });
    }

    struct DecodedName {
        std::wstring text;
        bool requested = false;
    };

    struct PendingName {
        uint32_t agent_id = 0;
        uint32_t generation = 0;
        GW::Constants::Language language = GW::Constants::Language::Unknown;
    };

    struct MatchCache {
        const GW::Agent* agent = nullptr;
        uint32_t generation = 0;
        uint32_t relations = 0;
        uint32_t relations_generation = 0;
        MatchKey key;
        bool valid = false;
        std::unordered_map<GW::Constants::Language, DecodedName> names;
        std::wstring encoded_name;
        std::array<bool, LayerCount> selectable_layers{true, true, true, true, true};
        std::vector<const CustomAgent*> matches;
    };

    std::vector<CustomAgent*> custom_agents;
    std::unordered_map<const CustomAgent*, TextUtils::SearchPattern<wchar_t>> compiled_name_patterns;
    bool custom_agents_loaded = false;
    float size_default = 100.f;
    Shape_e default_shape = Tear;
    CircleStyle default_circle;
    float agent_border_thickness = 0.f;
    float target_border_thickness = 50.f;
    Color color_agent_modifier = 0x001E1E1E;
    Color color_agent_damaged_modifier = 0x00505050;
    Color color_default = 0xFFFFFFFF;
    std::array<const AppearanceRule*, 11> profession_rules{};
    uint32_t matcher_map_id = UINT32_MAX;
    uint32_t matcher_instance_type = UINT32_MAX;
    bool matcher_context_valid = false;
    std::unordered_map<uint32_t, MatchCache> match_cache;
    std::unordered_map<uint32_t, PendingName> pending_names;
    uint32_t next_name_token = 0;
    uint32_t relations_generation = 1;
    std::array<RuleBucket, 6> rule_buckets;
    unsigned int cur_ui_id = 0;
    bool pending_focus = false;
    GW::HookEntry UIMsg_Entry;
    GW::HookEntry ChatCmd_HookEntry;
    bool hooks_registered = false;

    uint32_t StateMask(const int state)
    {
        return state >= 0 && state < 2 ? 1u << state : 0;
    }

    bool StateCombo(const char* label, uint32_t& states, const char* const* items)
    {
        int index = states == 1u ? 1 : states == 2u ? 2 : 0;
        if (!ImGui::Combo(label, &index, items, 3)) return false;
        states = index == 0 ? 0u : StateMask(index - 1);
        return true;
    }

    bool InputString(const char* label, std::string& value, const char* hint = "")
    {
        constexpr auto resize = [](ImGuiInputTextCallbackData* data) {
            if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
                auto* text = static_cast<std::string*>(data->UserData);
                text->resize(static_cast<size_t>(data->BufTextLen));
                data->Buf = text->data();
            }
            return 0;
        };
        return ImGui::InputTextWithHint(label, hint, value.data(), value.capacity() + 1, ImGuiInputTextFlags_CallbackResize, resize, &value);
    }

    int ShapeOptionIndex(const Shape_e shape)
    {
        const auto found = std::ranges::find(selectable_shapes, shape);
        return found == std::end(selectable_shapes) ? -1 : static_cast<int>(found - std::begin(selectable_shapes));
    }

    void DrawShapeSwatch(ImDrawList* draw_list, const ImVec2 min, const ImVec2 max, const Shape_e shape, const CircleStyle& circle,
        const ImU32 fill, const ImU32 outline, const float outline_thickness)
    {
        const ImVec2 center((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
        const auto radius = (max.x - min.x) * 0.5f;
        constexpr auto segments = 24;
        switch (shape) {
            case Circle: {
                if (circle.filled) {
                    draw_list->AddCircleFilled(center, radius, fill, segments);
                }
                else {
                    const auto ring = std::max(1.f, radius * 0.25f);
                    draw_list->AddCircle(center, radius - ring * 0.5f, fill, segments, ring);
                }
                draw_list->AddCircle(center, radius, outline, segments, outline_thickness);
                break;
            }
            case Quad:
                draw_list->AddRectFilled(min, max, fill);
                draw_list->AddRect(min, max, outline, 0.f, ImDrawFlags_None, outline_thickness);
                break;
            case Tear: {
                std::array<ImVec2, segments> points{};
                points[0] = ImVec2(center.x + radius, center.y);
                for (int i = 1; i < segments; ++i) {
                    const auto angle = 2.f * DirectX::XM_PI * static_cast<float>(i) / static_cast<float>(segments);
                    points[i] = ImVec2(center.x + std::cos(angle) * radius * 0.6f, center.y + std::sin(angle) * radius * 0.6f);
                }
                draw_list->AddConvexPolyFilled(points.data(), segments, fill);
                draw_list->AddPolyline(points.data(), segments, outline, ImDrawFlags_Closed, outline_thickness);
                break;
            }
            case Star: {
                constexpr auto points_count = 32;
                std::array<ImVec2, points_count> points{};
                for (int i = 0; i < points_count; ++i) {
                    const auto angle = 2.f * DirectX::XM_PI * static_cast<float>(i) / static_cast<float>(points_count);
                    const auto point_radius = i % 2 == 0 ? radius : radius * 0.67f;
                    points[i] = ImVec2(center.x + std::cos(angle) * point_radius, center.y + std::sin(angle) * point_radius);
                }
                for (int i = 0; i < points_count; ++i) {
                    draw_list->AddTriangleFilled(center, points[i], points[(i + 1) % points_count], fill);
                }
                draw_list->AddPolyline(points.data(), points_count, outline, ImDrawFlags_Closed, outline_thickness);
                break;
            }
            default:
                break;
        }
    }

    bool DrawCircleStyle(CircleStyle& circle)
    {
        bool changed = ImGui::CheckboxWithHelp("Filled", &circle.filled, "Fill the whole circle. Turn off to draw only a ring.");
        ImGui::BeginDisabled(circle.filled);
        changed |= ImGui::SliderFloat("Line thickness", &circle.line_thickness, 0.f, 100.f, "%.0f");
        ImGui::EndDisabled();
        ImGui::ShowHelp("Width of the ring in game units, drawn inside the circle's size. Only used when Filled is off.");
        return changed;
    }

    GW::Constants::Profession GetAgentProfession(const GW::AgentLiving* agent)
    {
        if (!agent) return GW::Constants::Profession::None;
        if (agent->primary != GW::Constants::ProfessionByte::None) return static_cast<GW::Constants::Profession>(agent->primary);
        const auto* npc = GW::Agents::GetNPCByID(agent->player_number);
        return npc ? static_cast<GW::Constants::Profession>(npc->primary) : GW::Constants::Profession::None;
    }

    uint32_t MarkIdentifier(const GW::Agent* agent)
    {
        switch (agent->type) {
            case 0xdb:
                return agent->GetAsAgentLiving()->player_number;
            case 0x200:
                return agent->GetAsAgentGadget()->extra_type;
            case 0x400:
                return static_cast<uint32_t>(agent->GetAsAgentItem()->x);
            default:
                return 0;
        }
    }

    std::wstring EncodedName(const GW::Agent* agent)
    {
        const auto* name = GW::Agents::GetAgentEncName(agent);
        return name ? name : L"";
    }

    struct MarkedTarget {
        uint32_t type;
        uint32_t identifier;
        std::wstring name;

        explicit MarkedTarget(const GW::Agent* agent)
            : type(agent->type), identifier(MarkIdentifier(agent)), name(EncodedName(agent)) {}

        [[nodiscard]] bool Matches(const GW::Agent* agent) const
        {
            if (!agent || agent->type != type || MarkIdentifier(agent) != identifier) return false;
            const auto* encoded = GW::Agents::GetAgentEncName(agent);
            return wcscmp(name.c_str(), encoded ? encoded : L"") == 0;
        }
    };

    std::map<uint32_t, MarkedTarget> marked_targets;

    void CHAT_CMD_FUNC(CmdMarkTarget)
    {
        if (argc > 1 && wcscmp(argv[1], L"clearall") == 0) {
            marked_targets.clear();
            return;
        }
        const auto agent = GW::Agents::GetTarget();
        if (!agent) return;
        if (argc > 1 && (wcscmp(argv[1], L"clear") == 0 || wcscmp(argv[1], L"remove") == 0)) {
            marked_targets.erase(agent->agent_id);
            return;
        }
        marked_targets.try_emplace(agent->agent_id, agent);
    }

    void CHAT_CMD_FUNC(CmdClearMarkTarget)
    {
        marked_targets.clear();
    }

    void OnAgentAdded(const uint32_t agent_id)
    {
        AgentAppearanceWindow::InvalidateAppearance(agent_id);
        const auto found = marked_targets.find(agent_id);
        if (found != marked_targets.end() && !found->second.Matches(GW::Agents::GetAgentByID(agent_id))) marked_targets.erase(found);
    }

    std::unique_ptr<CustomAgent> rule_draft;
    ImGui::TableRowSelection rule_selection;
    std::optional<RuleSettings> bulk_snapshot;
    std::set<uint64_t> bulk_ids;

    void CloseRuleEditor()
    {
        rule_draft.reset();
        bulk_snapshot.reset();
        bulk_ids.clear();
    }

    void SetSelectedEnabled(const bool enabled)
    {
        for (auto* rule : custom_agents) {
            if (rule_selection.ids.contains(rule->ui_id)) rule->active = enabled;
        }
    }

    std::vector<RuleSettings> SelectedRules()
    {
        std::vector<RuleSettings> entries;
        for (const auto* rule : custom_agents) {
            if (rule_selection.ids.contains(rule->ui_id)) entries.push_back(*rule);
        }
        return entries;
    }

    std::string SerializeRule(const RuleSettings& rule)
    {
        const auto buffer = glz::write<SizeOptimisedJson{}>(rule);
        return buffer ? *buffer : std::string{};
    }

    bool IsDraftDirty()
    {
        if (!rule_draft) return false;
        if (bulk_snapshot) return SerializeRule(*rule_draft) != SerializeRule(*bulk_snapshot);
        return rule_draft->source && SerializeRule(*rule_draft) != SerializeRule(*rule_draft->source);
    }

    enum class BulkField { Active, Group, Layer, StopProcessing, Selectable, Colour, NameTagColour, BorderColour, BorderThickness, Shape, Scale, Brightness };

    constexpr BulkField bulk_fields[] = {BulkField::Active, BulkField::Group, BulkField::Layer, BulkField::StopProcessing, BulkField::Selectable,
        BulkField::Colour, BulkField::NameTagColour, BulkField::BorderColour, BulkField::BorderThickness, BulkField::Shape, BulkField::Scale, BulkField::Brightness};

    void CopyBulkField(const BulkField field, const RuleSettings& from, RuleSettings& to)
    {
        switch (field) {
            case BulkField::Active:
                to.active = from.active;
                break;
            case BulkField::Group:
                to.group = from.group;
                break;
            case BulkField::Layer:
                to.layer = from.layer;
                break;
            case BulkField::StopProcessing:
                to.stop_processing_rules = from.stop_processing_rules;
                break;
            case BulkField::Selectable:
                to.selectable = from.selectable;
                break;
            case BulkField::Colour:
                to.color = from.color;
                to.override_color = from.override_color;
                break;
            case BulkField::NameTagColour:
                to.color_text = from.color_text;
                to.override_text_color = from.override_text_color;
                break;
            case BulkField::BorderColour:
                to.border_color = from.border_color;
                to.override_border_color = from.override_border_color;
                break;
            case BulkField::BorderThickness:
                to.border_thickness = from.border_thickness;
                to.override_border_thickness = from.override_border_thickness;
                break;
            case BulkField::Shape:
                to.shape = from.shape;
                to.circle = from.circle;
                to.override_shape = from.override_shape;
                break;
            case BulkField::Scale:
                to.scale = from.scale;
                to.override_scale = from.override_scale;
                break;
            case BulkField::Brightness:
                to.brightness = from.brightness;
                to.override_brightness = from.override_brightness;
                break;
        }
    }

    std::vector<BulkField> ChangedBulkFields(const RuleSettings& before, const RuleSettings& after)
    {
        std::vector<BulkField> changed;
        const auto before_json = SerializeRule(before);
        for (const auto field : bulk_fields) {
            RuleSettings applied = before;
            CopyBulkField(field, after, applied);
            if (SerializeRule(applied) != before_json) changed.push_back(field);
        }
        return changed;
    }

    void ChangeRuleEditor(const CustomAgent* next)
    {
        if (next && rule_draft && rule_draft->source == next) return;
        CloseRuleEditor();
        if (!next || std::ranges::find(custom_agents, next) == custom_agents.end()) return;
        rule_draft = std::make_unique<CustomAgent>(static_cast<const RuleSettings&>(*next));
        rule_draft->source = next;
        rule_draft->focus_editor = true;
    }

    void StartBulkEdit()
    {
        const auto first = std::ranges::find_if(custom_agents, [](const CustomAgent* rule) { return rule_selection.ids.contains(rule->ui_id); });
        if (first == custom_agents.end()) return;
        CloseRuleEditor();
        rule_draft = std::make_unique<CustomAgent>(static_cast<const RuleSettings&>(**first));
        rule_draft->focus_editor = true;
        bulk_snapshot = static_cast<const RuleSettings&>(*rule_draft);
        bulk_ids = rule_selection.ids;
    }

    void RequestBulkEdit()
    {
        if (!IsDraftDirty()) {
            StartBulkEdit();
            return;
        }
        ImGui::ConfirmDialog("Discard unsaved changes to this appearance rule?", [](const bool confirmed, void*) {
            if (confirmed) StartBulkEdit();
        });
    }
    void EditRule(const CustomAgent* rule)
    {
        if (!IsDraftDirty()) {
            ChangeRuleEditor(rule);
            return;
        }
        ImGui::ConfirmDialog("Discard unsaved changes to this appearance rule?", [](const bool confirmed, void* wparam) {
            if (confirmed) ChangeRuleEditor(static_cast<const CustomAgent*>(wparam));
        }, const_cast<CustomAgent*>(rule));
    }

    void SaveBulkDraft()
    {
        const auto& draft = static_cast<const RuleSettings&>(*rule_draft);
        const auto fields = ChangedBulkFields(*bulk_snapshot, draft);
        for (auto* target : custom_agents) {
            if (!bulk_ids.contains(target->ui_id)) continue;
            for (const auto field : fields) CopyBulkField(field, draft, *target);
        }
        bulk_snapshot = draft;
        AgentAppearanceWindow::RebuildRuleMatchers();
    }

    void SaveRuleDraft()
    {
        if (bulk_snapshot) {
            SaveBulkDraft();
            return;
        }
        auto* target = const_cast<CustomAgent*>(rule_draft->source);
        static_cast<RuleSettings&>(*target) = static_cast<const RuleSettings&>(*rule_draft);
        target->enc_name_text.clear();
        rule_draft->enc_name_text.clear();
        AgentAppearanceWindow::RebuildRuleMatchers();
    }

    void ResetRuleDraft()
    {
        if (bulk_snapshot) static_cast<RuleSettings&>(*rule_draft) = *bulk_snapshot;
        else static_cast<RuleSettings&>(*rule_draft) = static_cast<const RuleSettings&>(*rule_draft->source);
        rule_draft->enc_name_text.clear();
    }

    void DeleteRules()
    {
        CloseRuleEditor();
        for (const auto* rule : custom_agents) delete rule;
        custom_agents.clear();
        match_cache.clear();
        pending_names.clear();
    }

    float BaseMarkerSize()
    {
        return std::isfinite(size_default) && size_default > 0.f ? size_default : 100.f;
    }

    bool IsSpiritName(const std::vector<uint16_t>& enc_name)
    {
        return std::ranges::any_of(spirit_defaults, [&enc_name](const SpiritDefault& spirit) { return EncNameIs(enc_name, spirit.enc_name); });
    }

    void PlaceSpiritRange(RuleSettings& rule)
    {
        rule.layer = 1;
        rule.scale = GW::Constants::Range::SpiritExtended / BaseMarkerSize();
        rule.override_scale = true;
        rule.selectable = false;
    }

    uint32_t EffectiveTypes(const RuleSettings& rule)
    {
        const auto requires_living = rule.allegiances != 0 || rule.dead_states || rule.quest_states || rule.boss_states
            || rule.profession != GW::Constants::Profession::None || rule.combat_state != EitherCombat || rule.weapon_state != EitherWeapon;
        auto types = rule.agent_types;
        if (rule.player_relation != AnyRelation) types &= TypeBit(Player);
        if (requires_living) types &= TypeBit(NPC) | TypeBit(Player);
        if (rule.targettable_states) types &= TypeBit(Gadget);
        return types;
    }

    void EnsureRuleMatchers()
    {
        if (!matcher_context_valid || matcher_map_id != static_cast<uint32_t>(GW::Map::GetMapID())
            || matcher_instance_type != static_cast<uint32_t>(GW::Map::GetInstanceType())) {
            AgentAppearanceWindow::RebuildRuleMatchers();
        }
    }

    void OnNameDecoded(void* context, const wchar_t* decoded)
    {
        const auto token = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(context));
        const auto pending = pending_names.find(token);
        if (pending == pending_names.end()) return;
        const auto [id, generation, language] = pending->second;
        pending_names.erase(pending);
        const auto it = match_cache.find(id);
        if (it == match_cache.end() || it->second.generation != generation || it->second.agent != GW::Agents::GetAgentByID(id)) return;
        auto& name = it->second.names[language];
        name.text = TextUtils::StripTags(TextUtils::Replace(decoded ? decoded : L"", L"<brx>", L"\n"));
        it->second.valid = false;
        if (name.text.size()) GW::Agents::RefreshAgentNameTag(it->second.agent);
    }

    void RefreshMatches(const GW::Agent* agent)
    {
        EnsureRuleMatchers();
        const auto living = agent->GetAsAgentLiving();
        const auto item = agent->GetAsAgentItem();
        const auto gadget = agent->GetAsAgentGadget();
        const auto agent_type = item ? Item : gadget ? Gadget : living ? living->IsPlayer() ? Player : NPC : Any;
        const auto& bucket = rule_buckets[agent_type];
        auto& cached = match_cache[agent->agent_id];
        if (cached.agent != agent) {
            cached = {};
            cached.agent = agent;
            cached.generation = ++next_name_token;
        }
        if (bucket.rules.empty()) {
            cached.matches.clear();
            cached.selectable_layers.fill(true);
            cached.valid = true;
            return;
        }
        const auto checks = bucket.checks;
        const auto item_data = item && (checks & (CheckIdentifier | CheckName | CheckEncName)) ? GW::Items::GetItemById(item->item_id) : nullptr;
        const auto targeted = GW::Agents::GetTargetId() == agent->agent_id || AgentAppearanceWindow::auto_target_id == agent->agent_id;
        MatchKey key;
        key.identifier = item_data ? item_data->model_id : gadget ? gadget->gadget_id : living ? living->player_number : 0;
        key.map_id = matcher_map_id;
        key.allegiance = living ? static_cast<int>(living->allegiance) : -1;
        key.profession = checks & CheckProfession ? GetAgentProfession(living) : GW::Constants::Profession::None;
        key.type = agent_type;
        key.flags = (living && living->GetIsDead() ? FlagDead : 0u) | (living && living->GetHasQuest() ? FlagQuest : 0u)
            | (living && living->GetInCombatStance() ? FlagCombat : 0u) | (targeted ? FlagTargeted : 0u)
            | (marked_targets.contains(agent->agent_id) ? FlagMarked : 0u)
            | ((gadget && (checks & CheckGadget) && GW::Agents::GetAgentMatchesFlags(agent, GW::TargetFilter::Gadgets)) ? FlagTargettable : 0u)
            | (living && living->weapon_type != 0 ? FlagWeapon : 0u)
            | (living && living->GetHasBossGlow() ? FlagBoss : 0u);
        if (agent_type == Player) {
            if ((checks & CheckSelf) && agent->agent_id == GW::Agents::GetControlledCharacterId()) key.relations |= RelationSelf;
            if (cached.relations_generation != relations_generation) {
                cached.relations_generation = relations_generation;
                cached.relations = 0;
                if (checks & (CheckFriend | CheckGuild)) {
                    const auto decoded = living ? GW::PlayerMgr::GetPlayerName(living->login_number) : nullptr;
                    const auto encoded = decoded ? nullptr : GW::Agents::GetAgentEncName(agent->agent_id);
                    const auto player_name = decoded ? std::wstring(decoded) : encoded ? TextUtils::GetPlayerNameFromEncodedString(encoded) : std::wstring{};
                    if ((checks & CheckFriend) && !player_name.empty() && GW::FriendListMgr::GetFriend(nullptr, player_name.c_str(), GW::FriendType::Friend)) cached.relations |= RelationFriend;
                    const auto guild = (checks & CheckGuild) && !player_name.empty() ? GW::GetGuildContext() : nullptr;
                    if (guild) {
                        for (const auto member : guild->player_roster) {
                            if (member && member->current_name[0] && player_name == member->current_name) {
                                cached.relations |= RelationGuild;
                                break;
                            }
                        }
                    }
                }
                if ((checks & CheckMyParty) && ToolboxUtils::IsAgentInMyParty(agent->agent_id)) cached.relations |= RelationMyParty;
                if ((checks & CheckAnyParty) && ToolboxUtils::IsAgentInParty(agent->agent_id)) cached.relations |= RelationInParty;
            }
            key.relations |= cached.relations;
        }
        if (cached.valid && cached.key == key) return;
        cached.key = key;
        cached.valid = true;
        cached.matches.clear();
        if (checks & (CheckName | CheckEncName)) {
            const wchar_t* encoded = item_data ? item_data->single_item_name && *item_data->single_item_name ? item_data->single_item_name : item_data->name_enc : GW::Agents::GetAgentEncName(agent->agent_id);
            if (!encoded) encoded = L"";
            if (wcscmp(cached.encoded_name.c_str(), encoded) != 0) {
                cached.encoded_name = encoded;
                cached.generation = ++next_name_token;
                cached.names.clear();
            }
            if (checks & CheckName) {
                for (const auto& entry : bucket.rules) {
                    if (!entry.name_pattern || !*encoded) continue;
                    auto& name = cached.names[entry.rule->match_language];
                    if (!name.text.empty() || name.requested) continue;
                    name.requested = true;
                    const auto token = ++next_name_token;
                    pending_names.emplace(token, PendingName{agent->agent_id, cached.generation, entry.rule->match_language});
                    GW::UI::AsyncDecodeStr(encoded, OnNameDecoded, reinterpret_cast<void*>(static_cast<uintptr_t>(token)), entry.rule->match_language);
                }
            }
        }
        const auto matches_entry = [&](const CompiledRule& entry, const uint32_t flags) {
            const auto* rule = entry.rule;
            if (entry.identifier && entry.identifier != key.identifier) return false;
            if (rule->allegiances && (key.allegiance < 0 || !(rule->allegiances & (1u << key.allegiance)))) return false;
            if (rule->profession != GW::Constants::Profession::None && rule->profession != key.profession) return false;
            if ((flags & entry.required_flags) != entry.required_flags || (flags & entry.rejected_flags)) return false;
            if ((key.relations & entry.required_relations) != entry.required_relations || (key.relations & entry.rejected_relations)) return false;
            if (!rule->enc_name.empty() && !EncNameIs(rule->enc_name, cached.encoded_name)) return false;
            if (entry.name_pattern && !entry.name_pattern->Matches(cached.names[rule->match_language].text)) return false;
            return true;
        };
        const auto untargeted_flags = key.flags & ~TargetFlags;
        for (size_t layer = 0; layer < LayerCount; ++layer) {
            cached.selectable_layers[layer] = std::ranges::none_of(bucket.rules, [&](const CompiledRule& entry) {
                return static_cast<size_t>(entry.rule->layer) == layer && !entry.rule->selectable && matches_entry(entry, untargeted_flags);
            });
        }
        for (const auto& entry : bucket.rules) {
            const auto layer = static_cast<size_t>(entry.rule->layer);
            const auto flags = cached.selectable_layers[layer] ? key.flags : untargeted_flags;
            if (matches_entry(entry, flags)) cached.matches.push_back(entry.rule);
        }
    }

    Color ApplyBrightness(const Color color, const float brightness)
    {
        if (brightness == 0.f) return color;
        const auto amount = std::clamp(brightness, -1.f, 1.f);
        const auto shift = [amount](const Color channel) {
            const auto value = static_cast<float>(channel);
            return static_cast<Color>(amount < 0.f ? value * (1.f + amount) : value + (255.f - value) * amount);
        };
        const auto red = shift(color >> IM_COL32_R_SHIFT & 0xFFu);
        const auto green = shift(color >> IM_COL32_G_SHIFT & 0xFFu);
        const auto blue = shift(color >> IM_COL32_B_SHIFT & 0xFFu);
        return (color & IM_COL32_A_MASK) | red << IM_COL32_R_SHIFT | green << IM_COL32_G_SHIFT | blue << IM_COL32_B_SHIFT;
    }

    void CopyProperties(MarkerAppearance& marker, const MarkerAppearance& source, const uint32_t properties)
    {
        if (properties & PropShape) {
            marker.shape = source.shape;
            marker.circle = source.circle;
        }
        if (properties & PropColor) marker.color = source.color;
        if (properties & PropBorderColor) marker.border_color = source.border_color;
        if (properties & PropScale) marker.size = source.size;
        if (properties & PropBorderThickness) marker.border_thickness = source.border_thickness;
        if (properties & PropBrightness) marker.brightness = source.brightness;
    }

    size_t ResolveAppearance(const GW::Agent* agent, const std::vector<const AppearanceRule*>* matches, AgentAppearance& appearance)
    {
        appearance = {};
        if (!agent) return 0;
        const auto is_target = (agent->agent_id == GW::Agents::GetTargetId() || agent->agent_id == AgentAppearanceWindow::auto_target_id) && AgentAppearanceWindow::IsSelectable(agent);
        appearance.layers[0] = {default_shape, color_default, color_default, is_target ? target_border_thickness : agent_border_thickness, BaseMarkerSize(), default_circle};
        appearance.active_layers = 1u;
        std::array<uint32_t, LayerCount> resolved{};
        std::array<const AppearanceRule*, LayerCount> color_rules{};
        uint8_t stopped_layers = 0;
        size_t applied_rules = 0;
        if (matches) for (const auto* rule : *matches) {
            auto applied = !appearance.name_tag_color && rule->override_text_color;
            if (applied) appearance.name_tag_color = rule->color_text.value;
            const auto layer = static_cast<size_t>(rule->layer);
            const auto bit = static_cast<uint8_t>(1u << layer);
            if (!(stopped_layers & bit)) {
                const auto set_properties = (rule->override_shape && rule->shape != Shape_None ? PropShape : 0u) | (rule->override_color ? PropColor : 0u)
                    | (rule->override_border_color ? PropBorderColor : 0u) | (rule->override_scale && rule->scale > 0.f ? PropScale : 0u)
                    | (rule->override_border_thickness ? PropBorderThickness : 0u) | (rule->override_brightness ? PropBrightness : 0u);
                const auto properties = set_properties & ~resolved[layer];
                CopyProperties(appearance.layers[layer], {rule->shape, rule->color, rule->border_color, rule->border_thickness, BaseMarkerSize() * rule->scale, rule->circle, rule->brightness}, properties);
                if (properties & PropColor) color_rules[layer] = rule;
                resolved[layer] |= properties;
                if (resolved[layer]) appearance.active_layers |= bit;
                if (rule->stop_processing_rules) stopped_layers |= bit;
                applied |= properties || rule->stop_processing_rules;
            }
            if (applied) ++applied_rules;
        }
        for (size_t layer = 1; layer < LayerCount; ++layer) {
            const auto inherited = AllProperties & ~resolved[layer];
            CopyProperties(appearance.layers[layer], appearance.layers[0], inherited);
            if (inherited & PropColor) color_rules[layer] = color_rules[0];
        }
        const auto* living = agent->GetAsAgentLiving();
        const auto* dead_npc = living && living->GetIsDead() && living->IsNPC() ? GW::Agents::GetNPCByID(living->player_number) : nullptr;
        const auto hidden_dead_spirit = dead_npc && (dead_npc->model_file_id == 0x22A34 || dead_npc->model_file_id == 0x2D0E4 || dead_npc->model_file_id == 0x2D07E);
        const auto damaged_enemy = living && !living->GetIsDead() && living->allegiance == GW::Constants::Allegiance::Enemy && living->hp <= 0.9f;
        for (size_t layer = 0; layer < LayerCount; ++layer) {
            auto& marker = appearance.layers[layer];
            if (damaged_enemy && color_rules[layer] && color_rules[layer]->target_state != Marked) marker.color = Colors::Sub(marker.color, color_agent_damaged_modifier);
            marker.color = ApplyBrightness(marker.color, marker.brightness);
            marker.border_color = ApplyBrightness(marker.border_color, marker.brightness);
            if (hidden_dead_spirit) marker.color = 0;
        }
        return applied_rules;
    }

    constexpr auto kFriendMsg_0x10000087 = static_cast<GW::UI::UIMessage>(0x10000087);
    constexpr auto kFriendMsg_0x10000089 = static_cast<GW::UI::UIMessage>(0x10000089);
    constexpr auto kFriendMsg_0x1000008a = static_cast<GW::UI::UIMessage>(0x1000008a);
    constexpr auto kGuildMsg_0x100000d8 = static_cast<GW::UI::UIMessage>(0x100000d8);
    constexpr auto kGuildMsg_0x100000d9 = static_cast<GW::UI::UIMessage>(0x100000d9);

    void OnUIMessage(GW::HookStatus*, const GW::UI::UIMessage msgid, void* wParam, void*)
    {
        switch (msgid) {
            case GW::UI::UIMessage::kMapLoaded:
                AgentAppearanceWindow::ResetAppearanceCache();
                break;
            case GW::UI::UIMessage::kAgentUpdate:
                OnAgentAdded(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(wParam)));
                break;
            case kFriendMsg_0x10000087:
            case kFriendMsg_0x10000089:
            case kFriendMsg_0x1000008a:
            case GW::UI::UIMessage::kFriendUpdated:
            case GW::UI::UIMessage::kPartyAddPlayer:
            case GW::UI::UIMessage::kPartyRemovePlayer:
            case kGuildMsg_0x100000d8:
            case kGuildMsg_0x100000d9:
            case GW::UI::UIMessage::kGuildMemberUpdated:
                ++relations_generation;
                break;
        }
    }

    CustomAgent* AddDefaultRule(const AgentType agent_type, const std::optional<Color> color = std::nullopt, const float scale = 0.f,
                                const Shape_e shape = Shape_None, const uint32_t allegiances = 0, const DeadState dead = EitherDeadState)
    {
        auto* rule = new CustomAgent();
        rule->color = color.value_or(0);
        rule->override_color = color.has_value();
        rule->agent_types = agent_type == Any ? AllAgentTypes : TypeBit(agent_type);
        rule->allegiances = allegiances;
        rule->dead_states = StateMask(dead);
        rule->scale = scale;
        rule->override_scale = scale > 0.f;
        rule->shape = shape;
        rule->override_shape = shape != Shape_None;
        rule->group = "Defaults";
        custom_agents.push_back(rule);
        return rule;
    }

    void SeedDefaults()
    {
        using GW::Constants::Allegiance;
        constexpr auto enemy = AllegianceBit(Allegiance::Enemy);
        auto* spirit_marker = AddDefaultRule(NPC, std::nullopt, 0.f, Circle, 0, Alive);
        spirit_marker->match_name = "/Spirit/";
        for (const auto& spirit : spirit_defaults) {
            const std::wstring_view enc = spirit.enc_name;
            auto* rule = AddDefaultRule(NPC, spirit.color, 0.f, Circle, 0, Alive);
            rule->active = Colors::IsVisible(spirit.color);
            rule->enc_name.assign(enc.begin(), enc.end());
            rule->stop_processing_rules = true;
            PlaceSpiritRange(*rule);
        }
        struct NpcDefault {
            Allegiance allegiance;
            uint32_t quest_states;
            Color color;
            float scale;
        };
        constexpr NpcDefault npc_defaults[] = {
            {Allegiance::Neutral, 0u, 0xFF0000DC, 1.f},
            {Allegiance::Ally_NonAttackable, 1u << NotQuestGiver, 0xFF00B300, 1.f},
            {Allegiance::Npc_Minipet, 1u << NotQuestGiver, 0xFF99FF99, 1.f},
            {Allegiance::Spirit_Pet, 1u << NotQuestGiver, 0xFF608000, 1.f},
            {Allegiance::Minion, 1u << NotQuestGiver, 0xFF008060, .5f},
        };
        for (const auto& npc : npc_defaults) {
            AddDefaultRule(NPC, npc.color, npc.scale, Shape_None, AllegianceBit(npc.allegiance))->quest_states = npc.quest_states;
        }
        auto* target = AddDefaultRule(Any);
        target->target_state = Targeted;
        target->border_color = 0xFFFFFF00;
        target->override_border_color = true;
        AddDefaultRule(Any, 0xFFFFFC00, 1.f)->target_state = Marked;
        AddDefaultRule(NPC, std::nullopt, 1.25f)->boss_states = 1u;
        for (uint32_t i = 1; i <= std::to_underlying(GW::Constants::Profession::Dervish); ++i) {
            auto* rule = AddDefaultRule(NPC, default_profession_colors[i], 0.f, Shape_None, enemy);
            rule->profession = static_cast<GW::Constants::Profession>(i);
            rule->boss_states = 1u;
        }
        AddDefaultRule(NPC, 0xFFF00000, 1.f, Shape_None, enemy);
        constexpr auto quest_giver_allegiances = AllegianceBit(Allegiance::Ally_NonAttackable) | AllegianceBit(Allegiance::Npc_Minipet)
            | AllegianceBit(Allegiance::Spirit_Pet) | AllegianceBit(Allegiance::Minion);
        AddDefaultRule(NPC, 0xFF99FF99, 1.f, Shape_None, quest_giver_allegiances)->quest_states = 1u << QuestGiver;
        auto* dead = AddDefaultRule(Any, std::nullopt, 0.f, Shape_None, 0, Dead);
        dead->override_brightness = true;
        dead->brightness = -0.5f;
        AddDefaultRule(Item, 0xFF0000F0, .25f, Quad);
        AddDefaultRule(Gadget, 0xFF0000C8, .5f, Quad);
        AddDefaultRule(Player, 0xFFFF8000, 1.f, Shape_None, 0)->player_relation = Self;
        AddDefaultRule(Player, 0xFF00B300, 1.f, Shape_None, 0)->player_relation = Other;
    }
}

void AgentAppearanceWindow::Show()
{
    visible = true;
    pending_focus = true;
}

void AgentAppearanceWindow::Draw(IDirect3DDevice9*)
{
    if (visible) {
        ImGui::SetNextWindowSize(ImVec2(650.f, 650.f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(ImVec2(650.f, 450.f), ImVec2(FLT_MAX, FLT_MAX));
        if (pending_focus) {
            ImGui::SetNextWindowFocus();
            ImGui::SetNextWindowCollapsed(false);
            pending_focus = false;
        }
        if (ImGui::Begin(Name(), GetVisiblePtr(), GetWinFlags())) {
            DrawSettings();
        }
        ImGui::End();
    }
    DrawRuleEditor();
}

bool AgentAppearanceWindow::IsMarked(const uint32_t agent_id)
{
    return marked_targets.contains(agent_id);
}

void AgentAppearanceWindow::ResetAppearanceCache()
{
    matcher_context_valid = false;
    match_cache.clear();
    pending_names.clear();
    marked_targets.clear();
}

void AgentAppearanceWindow::GetAgentAppearance(const GW::Agent* agent, const std::vector<const AppearanceRule*>* rules, AgentAppearance& appearance)
{
    ResolveAppearance(agent, rules, appearance);
}

void AgentAppearanceWindow::RegisterSettings(ToolboxModule* module)
{
    const std::pair<const char*, Color*> colors[] = {
        {"color_agent_modifier", &color_agent_modifier},
        {"color_agent_damaged_modifier", &color_agent_damaged_modifier},
        {"color_default", &color_default},
    };
    for (const auto& [key, color] : colors) {
        // SettingColor is layout-compatible with Color; the cast lets the registry persist it as a hex string
        SettingsRegistry::RegisterField(module, key, reinterpret_cast<Colors::SettingColor*>(color));
    }
    SettingsRegistry::RegisterField(module, "size_default", &size_default);
    SettingsRegistry::RegisterField(module, "agent_border_thickness", &agent_border_thickness);
    SettingsRegistry::RegisterField(module, "target_border_thickness", &target_border_thickness);
    SettingsRegistry::RegisterField(module, "default_shape", reinterpret_cast<int*>(&default_shape));
    SettingsRegistry::RegisterField(module, "default_circle_filled", &default_circle.filled);
    SettingsRegistry::RegisterField(module, "default_circle_line_thickness", &default_circle.line_thickness);
}

void AgentAppearanceWindow::Initialize()
{
    ToolboxWindow::Initialize();
    constexpr GW::UI::UIMessage messages[] = {
        GW::UI::UIMessage::kMapLoaded,
        GW::UI::UIMessage::kAgentUpdate,
        kFriendMsg_0x10000087,
        kFriendMsg_0x10000089,
        kFriendMsg_0x1000008a,
        GW::UI::UIMessage::kFriendUpdated,
        GW::UI::UIMessage::kPartyAddPlayer,
        GW::UI::UIMessage::kPartyRemovePlayer,
        kGuildMsg_0x100000d8,
        kGuildMsg_0x100000d9,
        GW::UI::UIMessage::kGuildMemberUpdated,
    };
    for (const auto msgid : messages) GW::UI::RegisterUIMessageCallback(&UIMsg_Entry, msgid, OnUIMessage);
    GW::Chat::CreateCommand(&ChatCmd_HookEntry, L"marktarget", CmdMarkTarget);
    GW::Chat::CreateCommand(&ChatCmd_HookEntry, L"clearmarktarget", CmdClearMarkTarget);
    hooks_registered = true;
}

void AgentAppearanceWindow::SignalTerminate()
{
    ToolboxModule::SignalTerminate();
    if (!hooks_registered) return;
    hooks_registered = false;
    GW::UI::RemoveUIMessageCallback(&UIMsg_Entry);
    GW::Chat::DeleteCommand(&ChatCmd_HookEntry);
}

void AgentAppearanceWindow::Terminate()
{
    ToolboxUIElement::Terminate();
    SignalTerminate();
}

void AgentAppearanceWindow::RegisterMinimapSettings(ToolboxModule* module)
{
    SettingsRegistry::RegisterField(module, "show_hidden_npcs", &show_hidden_npcs);
#ifdef _DEBUG
    SettingsRegistry::RegisterField(module, "show_props_on_minimap", &show_props_on_minimap);
#endif
}

void AppendRules(std::vector<RuleSettings> saved, const std::vector<AgentAppearanceLegacy::RuleFields>& legacy)
{
    const std::wstring_view locked_chest = GW::EncStrings::LockedChest;
    for (size_t i = 0; i < saved.size() && i < legacy.size(); ++i) {
        if (legacy[i].gadget_state != 1 && legacy[i].gadget_state != 2) continue;
        auto& rule = saved[i];
        if (rule.enc_name.empty()) rule.enc_name.assign(locked_chest.begin(), locked_chest.end());
        rule.targettable_states = legacy[i].gadget_state == 1 ? 1u : 2u;
    }
    for (size_t i = 0; i < saved.size() && i < legacy.size(); ++i) {
        if (!legacy[i].override_border_thickness) saved[i].override_border_thickness = saved[i].border_thickness > 0.f;
        if (!legacy[i].override_shape) saved[i].override_shape = saved[i].shape != Shape_None;
        if (!legacy[i].override_scale) saved[i].override_scale = saved[i].scale > 0.f;
        if (!legacy[i].allegiances) {
            const auto legacy_allegiance = legacy[i].allegiance.value_or(-1);
            saved[i].allegiances = legacy_allegiance > 0 ? 1u << legacy_allegiance : 0u;
        }
        if (!legacy[i].agent_types) {
            const auto legacy_type = legacy[i].agent_type.value_or(NPC);
            saved[i].agent_types = legacy_type == Any ? AllAgentTypes : TypeBit(static_cast<AgentType>(legacy_type));
        }
        if (legacy[i].override_color) continue;
        auto& rule = saved[i];
        rule.override_color = Colors::IsVisible(rule.color.value);
        rule.override_text_color = Colors::IsVisible(rule.color_text.value);
        rule.override_border_color = Colors::IsVisible(rule.border_color.value);
        if (legacy[i].mapId) rule.map_ids = {legacy[i].mapId};
        if (legacy[i].size > 0.f) rule.scale = legacy[i].size / BaseMarkerSize();
    }
    for (auto& settings : saved) {
        if (settings.shape == LegacyBigCircle) settings.shape = Circle;
    }
    for (auto& settings : saved) {
        const auto unscaled_spirit_ring = settings.layer == 0 && settings.scale == 0.f && settings.override_color && settings.shape == Circle && IsSpiritName(settings.enc_name);
        if (unscaled_spirit_ring) PlaceSpiritRange(settings);
    }
    for (const auto& settings : saved) custom_agents.push_back(new CustomAgent(settings));
}

std::filesystem::path RulesFilePath()
{
    return Resources::GetSettingFile("agent_appearance_rules.json");
}

constexpr SizeOptimisedJson rule_file_opts{{.error_on_unknown_keys = false}};

std::vector<RuleSettings> CurrentRules()
{
    std::vector<RuleSettings> entries;
    entries.reserve(custom_agents.size());
    for (const auto* rule : custom_agents) entries.push_back(*rule);
    return entries;
}

bool ReadRuleFile(const std::filesystem::path& path, std::vector<RuleSettings>& saved, std::vector<AgentAppearanceLegacy::RuleFields>& legacy)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    const std::string buffer{std::istreambuf_iterator(file), {}};
    return !glz::read<rule_file_opts>(saved, buffer) && !glz::read<rule_file_opts>(legacy, buffer);
}

bool WriteRuleFile(const std::filesystem::path& path, const std::vector<RuleSettings>& entries)
{
    std::string buffer;
    if (glz::write<SizeOptimisedJson{{.prettify = true}}>(entries, buffer)) return false;
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    return file.good();
}

void ExportRules(const std::filesystem::path& path, const std::vector<RuleSettings>& entries)
{
    if (!WriteRuleFile(path, entries)) Log::Error("Failed to export appearance rules to \"%s\"", path.string().c_str());
}

void ImportRules(const std::filesystem::path& path)
{
    if (!AgentAppearanceWindow::AppearanceRulesLoaded()) return;
    std::vector<RuleSettings> saved;
    std::vector<AgentAppearanceLegacy::RuleFields> legacy;
    if (!ReadRuleFile(path, saved, legacy)) {
        Log::Error("Failed to import appearance rules from \"%s\"", path.string().c_str());
        return;
    }
    AppendRules(std::move(saved), legacy);
    AgentAppearanceWindow::RebuildRuleMatchers();
    AgentAppearanceWindow::SaveCustomAgents();
}

void AgentAppearanceWindow::LoadCustomAgents(const SettingsDoc& doc)
{
    custom_agents_loaded = false;
    matcher_context_valid = false;
    DeleteRules();
    const auto path = RulesFilePath();
    std::error_code ec;
    std::vector<RuleSettings> saved;
    std::vector<AgentAppearanceLegacy::RuleFields> legacy;
    if (std::filesystem::exists(path, ec)) {
        if (!ReadRuleFile(path, saved, legacy)) {
            Log::Error("Failed to parse appearance rules");
            return;
        }
        AppendRules(std::move(saved), legacy);
    }
    else if (doc.Has("Game Settings", "appearance_rules")) {
        if (!doc.Get("Game Settings", "appearance_rules", saved)) {
            Log::Error("Failed to parse appearance rules");
            return;
        }
        doc.Get("Game Settings", "appearance_rules", legacy);
        AppendRules(std::move(saved), legacy);
    }
    else {
        SeedDefaults();
    }
    if (default_shape == LegacyBigCircle) default_shape = Circle;
    custom_agents_loaded = true;
    RebuildRuleMatchers();
}

bool AgentAppearanceWindow::SaveCustomAgents()
{
    return custom_agents_loaded && WriteRuleFile(RulesFilePath(), CurrentRules());
}

void AgentAppearanceWindow::ResetAppearanceSettings()
{
    color_default = 0xFFFFFFFF;
    color_agent_modifier = 0x001E1E1E;
    color_agent_damaged_modifier = 0x00505050;
    size_default = 100.0f;
    agent_border_thickness = 0.f;
    target_border_thickness = 50.0f;
    default_shape = Tear;
    default_circle = {};
}

void AgentAppearanceWindow::DrawSettings()
{
    if (ImGui::DragFloat("Default Size", &size_default, 1.f, 1.f, 0.f, "%.0f")) {
        size_default = std::isfinite(size_default) ? std::max(1.f, size_default) : 100.f;
    }
    ImGui::ShowHelp("Base minimap marker size. Each rule's scale multiplies this value.");
    int default_shape_index = std::max(0, ShapeOptionIndex(default_shape));
    if (ImGui::Combo("Default Shape", &default_shape_index, shape_names, _countof(shape_names))) {
        default_shape = selectable_shapes[default_shape_index];
    }
    ImGui::ShowHelp("The default shape of agents.");
    if (default_shape == Circle) {
        DrawCircleStyle(default_circle);
    }
    Colors::DrawSettingHueWheel("Default Color", &color_default);
    ImGui::ShowHelp("Used for marker and border colours when no matching rule overrides them.");
    ImGui::SliderFloat("Agent Border thickness", &agent_border_thickness, 0.f, 100.f, "%.0f");
    ImGui::ShowHelp("Border width for agents when no matching rule sets a Border thickness.");
    ImGui::SliderFloat("Target Border thickness", &target_border_thickness, 0.f, 100.f, "%.0f");
    ImGui::ShowHelp("Border width for the target when no matching rule sets a Border thickness.");
    Colors::DrawSettingHueWheel("Agent modifier", &color_agent_modifier);
    ImGui::ShowHelp("Controls marker shading: subtracted at the border and added at the centre. Zero gives a solid colour.");
    Colors::DrawSettingHueWheel("Agent damaged modifier", &color_agent_damaged_modifier);
    ImGui::ShowHelp("Subtracted from hostile marker colours at 90% HP or below.");
    ImGui::Separator();
    static char group_filter[64] = "";
    const auto add_width = ImGui::CalcTextSize("Add").x + ImGui::GetStyle().FramePadding.x * 2.f;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - add_width - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##filter", "Filter by label or group...", group_filter, sizeof(group_filter));
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Only affects what's shown here. Rules are evaluated top to bottom, independently for each property in each layer. Name tag colour is shared across layers.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Add", ImVec2(add_width, 0.f))) {
        auto* rule = new CustomAgent();
        rule->active = false;
        custom_agents.insert(custom_agents.begin(), rule);
        EditRule(rule);
        RebuildRuleMatchers();
    }
    const auto filter = TextUtils::ToLower(group_filter);
    const auto matches_filter = [&filter](const CustomAgent* rule) {
        return filter.empty() || TextUtils::ToLower(rule->Label()).contains(filter) || TextUtils::ToLower(rule->group).contains(filter);
    };

    const auto* target = GW::Agents::GetTarget();
    if (!target && auto_target_id) target = GW::Agents::GetAgentByID(auto_target_id);
    AgentAppearance target_appearance;
    std::vector<const AppearanceRule*> target_rules;
    size_t applied_rules = 0;
    if (target) {
        applied_rules = ResolveAppearance(target, GetAppearanceRules(target), target_appearance);
        if (const auto* matches = GetAppearanceRules(target)) target_rules = *matches;
    }
    bool changed = false;
    auto move_from = custom_agents.size();
    auto move_to = move_from;
    auto clone_from = custom_agents.size();
    unsigned int reorder_id = 0;
    auto reorder_to = custom_agents.size();
    std::vector<uint64_t> visible_ids;
    for (const auto* custom : custom_agents) {
        if (matches_filter(custom)) visible_ids.push_back(custom->ui_id);
    }
    std::erase_if(rule_selection.ids, [](const unsigned int id) { return std::ranges::find(custom_agents, id, &CustomAgent::ui_id) == custom_agents.end(); });
    if (rule_selection.ids.empty()) {
        ImGui::TextDisabled("Tick rules to select them for bulk actions.");
    }
    else {
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%zu selected", rule_selection.ids.size());
        ImGui::SameLine();
        if (ImGui::Button("Bulk actions")) ImGui::OpenPopup("##bulk_actions");
        if (ImGui::BeginPopup("##bulk_actions")) {
            if (ImGui::MenuItem("Enable")) {
                SetSelectedEnabled(true);
                changed = true;
            }
            if (ImGui::MenuItem("Disable")) {
                SetSelectedEnabled(false);
                changed = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Bulk edit...")) RequestBulkEdit();
            if (ImGui::MenuItem("Export...")) {
                Resources::SaveFileDialog([entries = SelectedRules()](const char* path) {
                    if (!path) return;
                    GW::GameThread::Enqueue([chosen = std::filesystem::path(path), entries] { ExportRules(chosen, entries); });
                }, "json", Resources::GetPath("agent_appearance_rules.json").string().c_str());
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Clear selection")) rule_selection.ids.clear();
            ImGui::EndPopup();
        }
    }
    const auto footer_height = ImGui::GetTextLineHeightWithSpacing() * (target ? 8.f : 2.f) + ImGui::GetStyle().ItemSpacing.y + 1.f;
    ImGui::BeginChild("##custom_agents_scroll", ImVec2(0.f, -footer_height), true);
    if (ImGui::BeginTable("AppearanceRules", 2, ImGuiTableFlags_SizingStretchProp)) {
        const auto button_size = ImGui::GetFrameHeight();
        const ImVec2 button(button_size, button_size);
        ImGui::TableSetupColumn("Rule", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, button_size * 5.f + ImGui::GetStyle().ItemSpacing.x * 4.f);
        for (size_t i = 0; i < custom_agents.size(); ++i) {
            auto* custom = custom_agents[i];
            if (!matches_filter(custom)) continue;
            ImGui::PushID(static_cast<int>(custom->ui_id));
            ImGui::TableNextRow();
            if (std::ranges::contains(target_rules, custom)) {
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImGuiCol_Header));
            }
            else if (rule_selection.ids.contains(custom->ui_id)) {
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImGuiCol_HeaderActive));
            }
            ImGui::TableNextColumn();
            const auto row_start = ImGui::GetCursorPos();
            if (ImGui::Selectable("##row_drag", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0.f, ImGui::GetFrameHeight()))) {
                ImGui::HandleTableRowClick(rule_selection, custom->ui_id, visible_ids);
            }
            if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
                ImGui::SetDragDropPayload(rule_drag_payload, &custom->ui_id, sizeof(custom->ui_id));
                ImGui::TextUnformatted(custom->Label().c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const auto* payload = ImGui::AcceptDragDropPayload(rule_drag_payload)) {
                    reorder_id = *static_cast<const unsigned int*>(payload->Data);
                    reorder_to = i;
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::SetCursorPos(row_start);
            changed |= custom->DrawHeader();
            ImGui::TableNextColumn();
            if (ImGui::ButtonWithHint(ICON_FA_EDIT, "Edit appearance rule", button)) EditRule(custom);
            ImGui::SameLine();
            if (ImGui::ButtonWithHint(ICON_FA_COPY, "Clone appearance rule", button)) clone_from = i;
            ImGui::SameLine();
            ImGui::BeginDisabled(i == 0);
            if (ImGui::ButtonWithHint(ICON_FA_ARROW_UP, "Move rule up", button)) {
                move_from = i;
                move_to = i - 1;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(i + 1 == custom_agents.size());
            if (ImGui::ButtonWithHint(ICON_FA_ARROW_DOWN, "Move rule down", button)) {
                move_from = i;
                move_to = i + 1;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::ButtonWithHint(ICON_FA_TRASH, "Delete appearance rule", button)) {
                const auto message = std::format("Delete appearance rule '{}'?\nThis cannot be undone.", custom->Label());
                ImGui::ConfirmDialog(message.c_str(), [rule_id = custom->ui_id](const bool confirmed, void*) {
                    if (!confirmed) return;
                    const auto it = std::ranges::find(custom_agents, rule_id, &CustomAgent::ui_id);
                    if (it == custom_agents.end()) return;
                    if (rule_draft && rule_draft->source == *it) rule_draft.reset();
                    delete *it;
                    custom_agents.erase(it);
                    RebuildRuleMatchers();
                });
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    if (move_from < custom_agents.size()) {
        std::swap(custom_agents[move_from], custom_agents[move_to]);
        changed = true;
    }
    const auto reorder_from = std::ranges::find(custom_agents, reorder_id, &CustomAgent::ui_id);
    if (reorder_to < custom_agents.size() && reorder_from != custom_agents.end()) {
        const auto from = static_cast<size_t>(reorder_from - custom_agents.begin());
        if (from < reorder_to) std::rotate(custom_agents.begin() + from, custom_agents.begin() + from + 1, custom_agents.begin() + reorder_to + 1);
        else if (from > reorder_to) std::rotate(custom_agents.begin() + reorder_to, custom_agents.begin() + from, custom_agents.begin() + from + 1);
        changed |= from != reorder_to;
    }
    if (clone_from < custom_agents.size()) {
        auto* copy = new CustomAgent(static_cast<const RuleSettings&>(*custom_agents[clone_from]));
        custom_agents.insert(custom_agents.begin() + static_cast<std::ptrdiff_t>(clone_from) + 1, copy);
        EditRule(copy);
        changed = true;
    }
    if (changed) RebuildRuleMatchers();
    if (ImGui::Button("Export rules...")) {
        Resources::SaveFileDialog([](const char* path) {
            if (!path) return;
            GW::GameThread::Enqueue([chosen = std::filesystem::path(path), entries = CurrentRules()] { ExportRules(chosen, entries); });
        }, "json", Resources::GetPath("agent_appearance_rules.json").string().c_str());
    }
    ImGui::SameLine();
    if (ImGui::Button("Import rules...")) {
        Resources::OpenFileDialog([](const char* path) {
            if (!path) return;
            GW::GameThread::Enqueue([chosen = std::filesystem::path(path)] { ImportRules(chosen); });
        }, "json", Resources::GetPath("agent_appearance_rules.json").string().c_str());
    }
    ImGui::SameLine();
    ImGui::SmallConfirmButton("Restore Defaults", "Replace all appearance rules with defaults?\nColours, sizes and border thickness will also be reset.\nThis cannot be undone.", [](const bool confirmed, void*) {
        if (!confirmed) return;
        DeleteRules();
        ResetAppearanceSettings();
        SeedDefaults();
        RebuildRuleMatchers();
        group_filter[0] = '\0';
    });
    ImGui::Separator();
    if (!target) {
        ImGui::TextDisabled("No current target.");
        return;
    }
    ImGui::Text("Target #%u: %zu matching rules, %zu applied", target->agent_id, target_rules.size(), applied_rules);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Highlighted rows match this target. Applied rules supply the first override for a property or stop their layer.");
    }
    static int preview_layer = 0;
    ImGui::Combo("Preview layer", &preview_layer, layer_names, static_cast<int>(LayerCount));
    const auto& marker = target_appearance.layers[preview_layer];
    if (!(target_appearance.active_layers & (1u << preview_layer))) ImGui::TextDisabled("No marker in this layer.");
    const auto shape_index = ShapeOptionIndex(marker.shape);
    const auto shape_name = shape_index < 0 ? "None" : shape_names[shape_index];
    ImGui::Text("Size: %.1f (%.2fx)    Shape: %s", marker.size, marker.size / BaseMarkerSize(), shape_name);
    const auto draw_color_readout = [](const char* label, const Color color) {
        ImGui::PushID(label);
        const auto rgba = ImGui::ColorConvertU32ToFloat4(color);
        const auto size = ImGui::GetTextLineHeight();
        ImGui::ColorButton("##preview", rgba, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(size, size));
        ImGui::SameLine();
        ImGui::Text("%s: 0x%08X (%.0f%% alpha)", label, color, rgba.w * 100.f);
        ImGui::PopID();
    };
    draw_color_readout("Marker", marker.color);
    if (!Colors::IsVisible(marker.color)) {
        ImGui::TextDisabled("Border: none (transparent marker)");
    }
    else {
        draw_color_readout("Border", marker.border_color);
        ImGui::SameLine();
        ImGui::Text("Width: %.1f", marker.border_thickness);
    }
    if (target_appearance.name_tag_color) draw_color_readout("Name tag", *target_appearance.name_tag_color);
    else ImGui::TextDisabled("Name tag: game colour");
}

void AgentAppearanceWindow::DrawRuleEditor()
{
    if (!rule_draft) return;
    switch (rule_draft->DrawSettings()) {
        case CustomAgent::EditorAction::Save:
            SaveRuleDraft();
            break;
        case CustomAgent::EditorAction::Reset:
            ResetRuleDraft();
            break;
        case CustomAgent::EditorAction::Close:
            EditRule(nullptr);
            break;
        case CustomAgent::EditorAction::None:
            break;
    }
}

void AgentAppearanceWindow::ReleaseAppearanceHooks()
{
    ResetAppearanceCache();
    DeleteRules();
    RebuildRuleMatchers();
    custom_agents_loaded = false;
}

bool AgentAppearanceWindow::AppearanceRulesLoaded() { return custom_agents_loaded; }

Color AgentAppearanceWindow::GetProfessionColor(const GW::Constants::Profession profession)
{
    const auto index = static_cast<size_t>(profession);
    if (!index || index >= profession_rules.size()) return color_default;
    EnsureRuleMatchers();
    return profession_rules[index] ? profession_rules[index]->color.value : color_default;
}

bool AgentAppearanceWindow::IsSelectable(const GW::Agent* agent)
{
    if (!agent) return true;
    RefreshMatches(agent);
    return match_cache.at(agent->agent_id).selectable_layers[0];
}

const std::vector<const AgentAppearanceWindow::AppearanceRule*>* AgentAppearanceWindow::GetAppearanceRules(const GW::Agent* agent)
{
    if (!agent) return nullptr;
    RefreshMatches(agent);
    auto& matches = match_cache.at(agent->agent_id).matches;
    return matches.empty() ? nullptr : &matches;
}

bool AgentAppearanceWindow::ApplyNameTagColor(const GW::Agent* agent, Color& color)
{
    const auto* rules = GetAppearanceRules(agent);
    if (!rules) return false;
    const auto rule = std::ranges::find_if(*rules, &CustomAgent::override_text_color);
    if (rule == rules->end()) return false;
    color = (*rule)->color_text;
    return true;
}

void AgentAppearanceWindow::InvalidateAppearance(const uint32_t agent_id)
{
    const auto found = match_cache.find(agent_id);
    if (found == match_cache.end()) return;
    if (!GW::Agents::GetAgentByID(agent_id)) {
        match_cache.erase(found);
        return;
    }
    found->second.valid = false;
}

float AgentAppearanceWindow::GetBaseSize()
{
    return BaseMarkerSize();
}

AgentAppearanceWindow::Shape_e AgentAppearanceWindow::GetDefaultShape()
{
    return default_shape;
}

AgentAppearanceWindow::CircleStyle AgentAppearanceWindow::GetDefaultCircle()
{
    return default_circle;
}

Color AgentAppearanceWindow::GetDefaultColor()
{
    return color_default;
}

Color AgentAppearanceWindow::GetAgentModifierColor()
{
    return color_agent_modifier;
}

void AgentAppearanceWindow::RebuildRuleMatchers()
{
    ++relations_generation;
    const auto map_id = static_cast<uint32_t>(GW::Map::GetMapID());
    const auto instance_type = static_cast<uint32_t>(GW::Map::GetInstanceType());
    if (matcher_context_valid && (matcher_map_id != map_id || matcher_instance_type != instance_type)) {
        match_cache.clear();
        pending_names.clear();
    }
    else {
        for (auto& [id, cached] : match_cache) {
            cached.valid = false;
            cached.matches.clear();
        }
    }
    matcher_map_id = map_id;
    matcher_instance_type = instance_type;
    matcher_context_valid = true;
    rule_buckets = {};
    profession_rules.fill(nullptr);
    compiled_name_patterns.clear();
    const auto in_outpost = instance_type == static_cast<uint32_t>(GW::Constants::InstanceType::Outpost);
    for (size_t i = 0; i < custom_agents.size(); ++i) {
        auto* rule = custom_agents[i];
        rule->index = i;
        const TextUtils::SearchPattern<wchar_t>* pattern = nullptr;
        if (!rule->match_name.empty()) pattern = &compiled_name_patterns.emplace(rule, TextUtils::StringToWString(rule->match_name)).first->second;
        if (!rule->active || (!rule->map_ids.empty() && !std::ranges::contains(rule->map_ids, map_id))
            || (rule->outpost_only && !in_outpost) || (pattern && !pattern->IsValid())) continue;

        const auto types = EffectiveTypes(*rule);
        const auto identifier_allowed = std::has_single_bit(types) && (types & (TypeBit(Item) | TypeBit(Gadget) | TypeBit(NPC)));
        CompiledRule entry{.rule = rule, .identifier = identifier_allowed ? rule->identifier : 0, .name_pattern = pattern};
        const auto profession = static_cast<size_t>(rule->profession);
        if (profession && profession < profession_rules.size() && rule->layer == 0 && rule->override_color && !profession_rules[profession]) {
            profession_rules[profession] = rule;
        }
        const auto add_states = [&entry](const uint32_t states, const uint32_t flag) {
            if (states == 1u) entry.required_flags |= flag;
            else if (states == 2u) entry.rejected_flags |= flag;
        };
        add_states(rule->dead_states, FlagDead);
        add_states(rule->quest_states, FlagQuest);
        add_states(rule->boss_states, FlagBoss);
        add_states(StateMask(rule->combat_state), FlagCombat);
        add_states(StateMask(rule->weapon_state), FlagWeapon);
        if (rule->target_state == Targeted) entry.required_flags |= FlagTargeted;
        else if (rule->target_state == NotTargeted) entry.rejected_flags |= FlagTargeted;
        else if (rule->target_state == Marked) entry.required_flags |= FlagMarked;
        add_states(rule->targettable_states, FlagTargettable);
        const auto relation = static_cast<size_t>(rule->player_relation) < std::size(relation_flags) ? static_cast<size_t>(rule->player_relation) : 0;
        if (rule->player_relation == Other) entry.rejected_relations = relation_flags[relation];
        else entry.required_relations = relation_flags[relation];

        const auto checks = (entry.identifier ? CheckIdentifier : 0u) | (entry.name_pattern ? CheckName : 0u) | (!rule->enc_name.empty() ? CheckEncName : 0u)
            | (rule->profession != GW::Constants::Profession::None ? CheckProfession : 0u)
            | (rule->targettable_states ? CheckGadget : 0u) | relation_checks[relation];
        for (auto type = static_cast<int>(Any); type <= Player; ++type) {
            if (!(types & TypeBit(static_cast<AgentType>(type)))) continue;
            rule_buckets[type].rules.push_back(entry);
            rule_buckets[type].checks |= checks;
        }
    }
}

AgentAppearanceWindow::CustomAgent::CustomAgent()
    : CustomAgent(RuleSettings{}) {}

AgentAppearanceWindow::CustomAgent::CustomAgent(const RuleSettings& settings)
    : RuleSettings(settings), ui_id(++cur_ui_id)
{
    layer = std::clamp(layer, 0, static_cast<int>(LayerCount) - 1);
    if (!std::isfinite(scale) || scale < 0.f) scale = 0.f;
    if (!std::isfinite(border_thickness) || border_thickness < 0.f) border_thickness = 0.f;
    if (!std::isfinite(circle.line_thickness) || circle.line_thickness < 0.f) circle.line_thickness = 0.f;
    if (!std::isfinite(brightness)) brightness = 0.f;
    brightness = std::clamp(brightness, -1.f, 1.f);
}
std::string AgentAppearanceWindow::CustomAgent::AgentTypeName() const
{
    if (agent_types == AllAgentTypes) return "Any";
    std::string names;
    for (const auto& choice : agent_type_choices) {
        if (!(agent_types & TypeBit(choice.type))) continue;
        if (!names.empty()) names += ", ";
        names += choice.label;
        if (choice.type == Player && player_relation != AnyRelation) names += std::format(" ({})", player_relation_names[static_cast<size_t>(player_relation)]);
    }
    return names.empty() ? "None" : names;
}

std::string AgentAppearanceWindow::CustomAgent::DefaultLabel() const
{
    constexpr size_t max_name_length = 32;
    const auto shorten = [](std::string text) {
        if (text.size() > max_name_length) {
            auto end = max_name_length - 3;
            while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0u) == 0x80u) {
                --end;
            }
            text.resize(end);
            text += "...";
        }
        return text;
    };
    std::vector<std::string> parts;
    if (!map_ids.empty()) {
        auto map_label = Resources::GetMapName(static_cast<GW::Constants::MapID>(map_ids.front()))->string();
        if (map_ids.size() > 1) map_label += std::format(" +{}", map_ids.size() - 1);
        parts.push_back(map_label);
    }
    if (agent_types != AllAgentTypes) {
        parts.emplace_back(AgentTypeName());
        if (identifier) parts.back() += std::format(" #{}", identifier);
    }
    if (allegiances) parts.emplace_back(AllegianceLabel(allegiances));
    if (profession != GW::Constants::Profession::None) parts.emplace_back(ToolboxUtils::GetProfessionName(profession)->string());
    const auto add_states = [&parts](const uint32_t states, const char* first, const char* second) {
        if (states == 1u) parts.emplace_back(first);
        else if (states == 2u) parts.emplace_back(second);
    };
    add_states(boss_states, "Boss", "Not boss");
    add_states(dead_states, "Dead", "Alive");
    add_states(quest_states, "Quest", "No quest");
    add_states(targettable_states, "Targettable", "Not targettable");
    if (outpost_only) parts.emplace_back("Outpost");
    if (override_text_color) parts.emplace_back("Name tag");
    if (!enc_name.empty()) {
        if (!enc_name_label) enc_name_label = std::make_unique<GuiUtils::EncString>();
        const std::wstring encoded(enc_name.begin(), enc_name.end());
        const auto decoded = enc_name_label->reset(encoded.c_str())->string();
        if (!decoded.empty()) parts.push_back(std::format("\"{}\"", shorten(decoded)));
    }
    if (!match_name.empty()) parts.push_back(std::format("\"{}\"", shorten(match_name)));
    if (target_state == Targeted) parts.emplace_back("[Target]");
    else if (target_state == NotTargeted) parts.emplace_back("[Not target]");
    else if (target_state == Marked) parts.emplace_back("[Marked]");
    if (parts.empty()) return "Any";
    std::string label;
    for (const auto& part : parts) {
        if (label.empty()) label = part;
        else if (label.size() + part.size() + 2 <= 64) label += ", " + part;
    }
    return label;
}

std::string AgentAppearanceWindow::CustomAgent::Label() const
{
    return name.empty() ? DefaultLabel() : name;
}

bool DrawEnabledToggle(bool& enabled)
{
    const auto size = ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight());
    const auto icon = enabled ? ICON_FA_EYE : ICON_FA_EYE_SLASH;
    const auto origin = ImGui::GetCursorScreenPos();
    const auto toggled = ImGui::InvisibleButton("##enabled", size);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(enabled ? "Enabled. Click to disable this rule." : "Disabled. Click to enable this rule.");
    const auto color = enabled ? ImGui::GetColorU32(ImGuiCol_Text) : ImGui::ColorConvertFloat4ToU32(ImVec4(0.1f, 0.1f, 0.1f, 1.f));
    const auto text_size = ImGui::CalcTextSize(icon);
    ImGui::GetWindowDrawList()->AddText(ImVec2(origin.x + (size.x - text_size.x) * 0.5f, origin.y + (size.y - text_size.y) * 0.5f), color, icon);
    if (toggled) enabled = !enabled;
    return toggled;
}

bool AgentAppearanceWindow::CustomAgent::DrawHeader()
{
    const auto changed = DrawEnabledToggle(active);
    const auto draw_swatch = [this](const char* id, const Color fill, const Color border, const Shape_e shape, const char* hint) {
        ImGui::SameLine();
        const auto size = ImGui::GetTextLineHeight();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetStyle().FramePadding.y);
        if (ImGui::InvisibleButton(id, ImVec2(size, size))) {
            EditRule(this);
        }
        const auto min = ImGui::GetItemRectMin();
        const auto max = ImGui::GetItemRectMax();
        auto* draw_list = ImGui::GetWindowDrawList();
        const auto thickness = Colors::IsVisible(border) ? std::max(1.f, size * 0.1f) : 1.f;
        const auto outline = Colors::IsVisible(border) ? ImGui::GetColorU32(border) : ImGui::GetColorU32(ImGuiCol_Border);
        if (shape == Shape_None) {
            ImGui::RenderColorRectWithAlphaCheckerboard(draw_list, min, max, ImGui::GetColorU32(fill),
                std::max(2.f, size * 0.25f), ImVec2(0.f, 0.f));
            const auto inset = thickness * 0.5f;
            draw_list->AddRect(ImVec2(min.x + inset, min.y + inset), ImVec2(max.x - inset, max.y - inset), outline, 0.f, ImDrawFlags_None, thickness);
        }
        else {
            DrawShapeSwatch(draw_list, min, max, shape, circle, ImGui::GetColorU32(fill), outline, thickness);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s\nClick to edit appearance rule.", hint);
        }
    };
    const auto marker_shape = override_shape ? shape : Shape_None;
    draw_swatch("##color", override_color ? color.value : 0u, override_border_color ? border_color.value : 0u, marker_shape, "Minimap marker colour and border colour");
    if (override_text_color) {
        draw_swatch("##color_text", color_text, 0, Shape_None, "Name tag colour");
    }
    ImGui::SameLine();
    const auto label = Label();
    if (!name.empty()) {
        ImGui::Text("%s [%s]", label.c_str(), AgentTypeName().c_str());
    }
    else {
        ImGui::TextUnformatted(label.c_str());
    }
    if (!group.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", group.c_str());
    }
    ImGui::SameLine();
    ImGui::TextDisabled("[Layer %d]", layer + 1);
    return changed;
}

AgentAppearanceWindow::CustomAgent::EditorAction AgentAppearanceWindow::CustomAgent::DrawSettings()
{
    EditorAction action = EditorAction::None;
    bool open = true;
    const bool bulk = bulk_snapshot.has_value();
    const auto title = bulk ? std::format("Bulk Edit {} Rules###appearance_rule_editor", bulk_ids.size())
        : std::format("Edit Appearance Rule: {}###appearance_rule_editor", Label());
    ImGui::SetNextWindowSizeConstraints(ImVec2(600.f, 0.f), ImVec2(FLT_MAX, FLT_MAX));
    if (focus_editor) {
        ImGui::SetNextWindowFocus();
        ImGui::SetNextWindowCollapsed(false);
        focus_editor = false;
    }
    if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushID(static_cast<int>(ui_id));
        if (bulk) ImGui::TextWrapped("Only the fields you change are applied to the selected rules. Match fields are not available in bulk edit.");
        DrawEnabledToggle(active);
        ImGui::SameLine();
        const float x = ImGui::GetCursorPosX();
        ImGui::BeginDisabled(bulk);
        InputString("Label", name, DefaultLabel().c_str());
        ImGui::ShowHelp("An optional label for this rule. Leave empty to generate a short label from its type and filters.");
        ImGui::EndDisabled();
        ImGui::SetCursorPosX(x);
        InputString("Group", group);
        ImGui::ShowHelp("An optional tag to filter this list by, e.g. 'Farming' or 'Bosses'. Purely organisational.");
        ImGui::SetCursorPosX(x);
        ImGui::Combo("Layer", &layer, layer_names, static_cast<int>(LayerCount));
        ImGui::ShowHelp("Markers draw from layer 5 to layer 1. Extra layers inherit unset properties from the interactive marker. Name tag colour is shared across all layers.");
        ImGui::SetCursorPosX(x);
        ImGui::CheckboxWithHelp("Stop processing this layer", &stop_processing_rules,
            "When this rule matches, later rules cannot change this marker layer. Other layers and name tag colour continue to resolve.");
        ImGui::SetCursorPosX(x);
        ImGui::CheckboxWithHelp("Selectable", &selectable, "Untick so this rule's layer is not clickable on the minimap and gets no target or marked highlight. Used for spirit range rules.");
        ImGui::SetCursorPosX(x);
        ImGui::BeginDisabled(bulk);
        bool types_changed = false;
        if (ImGui::BeginCombo("Agent types", AgentTypeName().c_str())) {
            for (const auto& choice : agent_type_choices) {
                types_changed |= ImGui::CheckboxFlags(choice.label, &agent_types, TypeBit(choice.type));
            }
            if (agent_types == 0) agent_types = AllAgentTypes;
            ImGui::EndCombo();
        }
        if (types_changed) {
            if (!(agent_types & TypeBit(NPC))) {
                profession = GW::Constants::Profession::None;
                boss_states = 0;
            }
            if (!(agent_types & TypeBit(Gadget))) targettable_states = 0;
            if (!(agent_types & (TypeBit(NPC) | TypeBit(Player)))) {
                allegiances = 0;
                dead_states = 0;
                quest_states = 0;
                combat_state = EitherCombat;
                weapon_state = EitherWeapon;
            }
        }
        if (agent_types & TypeBit(Player)) {
            ImGui::SetCursorPosX(x);
            auto relation_index = static_cast<int>(player_relation);
            if (ImGui::Combo("Player relation", &relation_index, player_relation_names, _countof(player_relation_names))) {
                player_relation = static_cast<PlayerRelation>(relation_index);
            }
        }
        ImGui::SetCursorPosX(x);
        const auto types = EffectiveTypes(*this);
        const auto identifier_enabled = std::has_single_bit(types) && (types & (TypeBit(Item) | TypeBit(Gadget) | TypeBit(NPC)));
        ImGui::BeginDisabled(!identifier_enabled);
        ImGui::InputInt("Identifier", reinterpret_cast<int*>(&identifier));
        ImGui::EndDisabled();
        ImGui::ShowHelp("Item model ID, gadget ID or NPC model ID, according to the chosen type. Leave 0 to match any identifier.");
        ImGui::SetCursorPosX(x);
        static constexpr const char* language_items[] = {"Current", "English", "Korean", "French", "German", "Italian", "Spanish", "Traditional Chinese", "Japanese", "Polish", "Russian"};
        static constexpr GW::Constants::Language language_values[] = {GW::Constants::Language::Unknown, GW::Constants::Language::English, GW::Constants::Language::Korean,
            GW::Constants::Language::French, GW::Constants::Language::German, GW::Constants::Language::Italian, GW::Constants::Language::Spanish,
            GW::Constants::Language::TraditionalChinese, GW::Constants::Language::Japanese, GW::Constants::Language::Polish, GW::Constants::Language::Russian};
        auto language_index = static_cast<int>(std::ranges::find(language_values, match_language) - std::begin(language_values));
        ImGui::SetNextItemWidth(ImGui::CalcTextSize("Traditional Chinese").x + ImGui::GetStyle().FramePadding.x * 2.f + ImGui::GetFrameHeight());
        if (ImGui::Combo("##match_language", &language_index, language_items, _countof(language_items))) {
            match_language = language_values[language_index];
        }
        ImGui::SameLine();
        InputString("Match name", match_name);
        ImGui::ShowHelp("Case-insensitive substring, or /pattern/flags for a regular expression, as in Loot Beacons.");
        if (const auto pattern = compiled_name_patterns.find(this);
            pattern != compiled_name_patterns.end() && !pattern->second.IsValid()) {
            ImGui::TextColored(ImVec4(1.f, 0.2f, 0.2f, 1.f), "Invalid regex");
        }
        ImGui::SetCursorPosX(x);
        if (enc_name_text.empty() && !enc_name.empty()) {
            for (const auto value : enc_name) {
                if (!enc_name_text.empty()) enc_name_text += ' ';
                enc_name_text += std::format("0x{:X}", value);
            }
        }
        if (InputString("Encoded name", enc_name_text)) {
            std::vector<uint16_t> parsed;
            if (ParseEncName(enc_name_text, parsed)) enc_name = std::move(parsed);
        }
        ImGui::ShowHelp("Encoded name as the info window shows it, e.g. 0x815 0xAE2. Matches the agent's encoded name exactly; leave empty to match any name.");
        std::vector<uint16_t> check;
        if (!ParseEncName(enc_name_text, check)) ImGui::TextColored(ImVec4(1.f, 0.2f, 0.2f, 1.f), "Invalid encoded name");
        ImGui::SetCursorPosX(x);
        static constexpr const char* target_states[] = {"Any", "Targeted", "Not targeted", "Marked (/marktarget)"};
        ImGui::Combo("Target state", reinterpret_cast<int*>(&target_state), target_states, _countof(target_states));
        ImGui::SetCursorPosX(x);
        ImGui::BeginDisabled(!(agent_types & TypeBit(NPC)));
        const auto profession_preview = profession == GW::Constants::Profession::None ? std::string("Any") : ToolboxUtils::GetProfessionName(profession)->string();
        if (ImGui::BeginCombo("Profession", profession_preview.c_str())) {
            if (ImGui::Selectable("Any", profession == GW::Constants::Profession::None)) profession = GW::Constants::Profession::None;
            for (uint32_t i = 1; i <= std::to_underlying(GW::Constants::Profession::Dervish); ++i) {
                const auto candidate = static_cast<GW::Constants::Profession>(i);
                const auto name = ToolboxUtils::GetProfessionName(candidate)->string();
                if (ImGui::Selectable(name.c_str(), profession == candidate)) profession = candidate;
            }
            ImGui::EndCombo();
        }
        ImGui::SetCursorPosX(x);
        static constexpr const char* boss_state_items[] = {"Any", "Boss", "Not boss"};
        StateCombo("Boss state", boss_states, boss_state_items);
        ImGui::EndDisabled();
        ImGui::ShowHelp("Only bosses or only non-bosses match. Any matches both.");
        ImGui::SetCursorPosX(x);
        ImGui::Checkbox("Outposts only", &outpost_only);
        ImGui::SetCursorPosX(x);
        if (agent_types & (TypeBit(NPC) | TypeBit(Player))) {
            if (ImGui::BeginCombo("Allegiance", AllegianceLabel(allegiances).c_str())) {
                for (const auto& choice : allegiance_choices) {
                    ImGui::CheckboxFlags(choice.label, &allegiances, AllegianceBit(choice.value));
                }
                ImGui::EndCombo();
            }
        }
        ImGui::ShowHelp("Optional allegiance filter for NPCs and players.");
        if (agent_types & (TypeBit(NPC) | TypeBit(Player) | TypeBit(Any))) {
            ImGui::SetCursorPosX(x);
            static constexpr const char* dead_state_items[] = {"Any", "Dead", "Alive"};
            StateCombo("Dead state", dead_states, dead_state_items);
            ImGui::ShowHelp("Only dead or only alive agents match. Any matches both.");
            ImGui::SetCursorPosX(x);
            static constexpr const char* quest_state_items[] = {"Any", "Quest giver", "Not quest giver"};
            StateCombo("Quest state", quest_states, quest_state_items);
            ImGui::ShowHelp("Only quest givers or only agents that are not quest givers match. Any matches both.");
        }
        if (agent_types & TypeBit(Gadget)) {
            ImGui::SetCursorPosX(x);
            static constexpr const char* targettable_items[] = {"Any", "Targettable", "Not targettable"};
            StateCombo("Targettable", targettable_states, targettable_items);
            ImGui::ShowHelp("Whether the game lets the player target the gadget, for example a closed locked chest. Any matches both.");
        }
        ImGui::SetCursorPosX(x);
        ImGui::MapPicker("Maps", &map_ids, {.any_label = "Any"});
        ImGui::ShowHelp("Apply this rule in any of the selected maps. An empty selection applies it in every map.");
        ImGui::SetCursorPosX(x);
        static constexpr const char* combat_state_items[] = {"Any", "In combat", "Not in combat"};
        int combat_index = combat_state == InCombat ? 1 : combat_state == NotInCombat ? 2 : 0;
        if (ImGui::Combo("Combat", &combat_index, combat_state_items, _countof(combat_state_items))) {
            combat_state = combat_index == 1 ? InCombat : combat_index == 2 ? NotInCombat : EitherCombat;
        }
        ImGui::ShowHelp("Require the agent to be in a particular combat stance");
        ImGui::SetCursorPosX(x);
        static constexpr const char* weapon_state_items[] = {"Any", "Has weapon", "No weapon"};
        int weapon_index = weapon_state == HasWeapon ? 1 : weapon_state == NoWeapon ? 2 : 0;
        if (ImGui::Combo("Weapon", &weapon_index, weapon_state_items, _countof(weapon_state_items))) {
            weapon_state = weapon_index == 1 ? HasWeapon : weapon_index == 2 ? NoWeapon : EitherWeapon;
        }
        ImGui::ShowHelp("Require the agent to have a weapon");
        ImGui::EndDisabled();

        ImGui::Spacing();

        const auto draw_color_override = [&](const char* label, bool& enabled, Color& value, const char* tooltip) {
            ImGui::PushID(label);
            ImGui::Checkbox("##override", &enabled);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", tooltip);
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!enabled);
            Colors::DrawSettingHueWheel(label, &value, ImGuiColorEditFlags_AlphaBar);
            ImGui::EndDisabled();
            ImGui::PopID();
        };
        draw_color_override("Color", override_color, color.value, "Override marker colour for this rule");
        draw_color_override("Border color", override_border_color, border_color.value, "Override border colour for this rule");
        ImGui::PushID("Border thickness");
        ImGui::Checkbox("##override", &override_border_thickness);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Override border thickness for this rule");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!override_border_thickness);
        if (ImGui::SliderFloat("Border thickness", &border_thickness, 0.f, 100.f, "%.0f")) {
            if (!std::isfinite(border_thickness) || border_thickness < 0.f) border_thickness = 0.f;
        }
        ImGui::EndDisabled();
        ImGui::PopID();
        ImGui::ShowHelp("Border width for this rule when overridden. Zero removes the border.");
        ImGui::PushID("Brightness");
        ImGui::Checkbox("##override", &override_brightness);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Override brightness for this rule");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!override_brightness);
        if (ImGui::SliderFloat("Brightness", &brightness, -1.f, 1.f, "%.2f")) {
            if (!std::isfinite(brightness)) brightness = 0.f;
        }
        ImGui::EndDisabled();
        ImGui::PopID();
        ImGui::ShowHelp("Darkens (negative) or lightens (positive) the marker and border colours after the rules choose them. Used for dead agents.");
        draw_color_override("Text color", override_text_color, color_text.value, "Override name tag colour for this rule");

        ImGui::PushID("Scale");
        ImGui::Checkbox("##override", &override_scale);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Override scale and size for this rule");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!override_scale);
        if (ImGui::DragFloat("Scale", &scale, 0.01f, 0.0f, 0.0f, "%.2fx")) {
            if (!std::isfinite(scale) || scale < 0.f) scale = 0.f;
        }
        ImGui::ShowHelp("Multiplier of Default Size: 1.0 is the default, 0.8 is 80%, and 1.1 is 110%. Zero inherits the next matching size in this layer, then the interactive marker size.");
        auto size = scale * BaseMarkerSize();
        if (ImGui::DragFloat("Size", &size, 1.f, 0.f, 0.f, "%.0f")) {
            scale = std::isfinite(size) && size > 0.f ? size / BaseMarkerSize() : 0.f;
        }
        ImGui::ShowHelp("The marker's radius in game units. Editing it sets Scale, and editing Scale updates it. Not saved separately.");
        ImGui::EndDisabled();
        ImGui::PopID();

        ImGui::PushID("Shape");
        ImGui::Checkbox("##override", &override_shape);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Override shape for this rule");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!override_shape);
        static constexpr const char* shape_items[] = {"Inherit", "Tear", "Circle", "Square", "Star"};
        auto shape_selection = ShapeOptionIndex(shape) + 1;
        if (ImGui::Combo("Shape", &shape_selection, shape_items, _countof(shape_items))) {
            shape = shape_selection == 0 ? Shape_None : selectable_shapes[shape_selection - 1];
        }
        ImGui::ShowHelp("Inherit uses the next matching shape in this layer, then the interactive marker shape or minimap default.");
        if (shape == Circle) {
            DrawCircleStyle(circle);
        }
        ImGui::EndDisabled();
        ImGui::PopID();

        ImGui::Separator();
        const auto dirty = IsDraftDirty();
        ImGui::BeginDisabled(!dirty);
        if (ImGui::Button("Save")) action = EditorAction::Save;
        ImGui::SameLine();
        if (ImGui::Button("Reset")) action = EditorAction::Reset;
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::End();
    if (!open) return EditorAction::Close;
    return action;
}
