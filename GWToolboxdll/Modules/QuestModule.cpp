#include "stdafx.h"

#include "QuestModule.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Quest.h>

#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include <GWCA/Utilities/Hook.h>
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include <Modules/Resources.h>
#include <MinimapPlugin.h>
#include <D3DContainers.h>
#include <Utils/ShapeGeometry.h>
#include <Utils/GameWorldCompositor.h>
#include <Widgets/MapOverlay.h>
#include <Widgets/MissionMapWidget.h>
#include <Widgets/Minimap/GameWorldRenderer.h>
#include <Widgets/Minimap/Minimap.h>
#include <Windows/Pathfinding/PathfindingWindow.h>
#include <Windows/TravelWindow.h>

#include <GWCA/Context/WorldContext.h>
#include <GWCA/Managers/MemoryMgr.h>
#include <GWCA/Utilities/MemoryPatcher.h>

#include <Defines.h>
#include <Utils/GuiUtils.h>
#include <Utils/ToolboxUtils.h>
#include <Widgets/WorldMapWidget.h>
#include "AudioSettings.h"

namespace {
    QuestModule::Settings settings;

    // Quest pathing depends on the (now optional) Pathfinding module; without it there's no route API to call.
    // Lock-free flag (not GWToolbox::IsModuleEnabled) so this stays cheap on the per-frame Update path.
    bool QuestPathingAvailable() { return PathfindingWindow::IsPathingEnabled(); }

    bool fetch_missing_quest_info_queued = false;
    // Quest messages and map loads only flag a refresh; QuestModule::Update() consumes it behind the loading-screen and
    // pathing guards, so we never kick a route calc off against transitional map data mid-load.
    bool refresh_all_quest_paths_queued = false;
    bool was_loading = true;
    bool map_load_in_progress = false;
    uint64_t next_quest_path_calculation_id = 0;
    uint32_t route_revision = 0;

    std::vector<QuestModule::CustomMarkerChangedCallback> custom_marker_callbacks;

    GW::HookEntry pre_ui_message_entry;
    GW::HookEntry post_ui_message_entry;
    bool initialised = false;

    clock_t last_fetched_missing_quest_info = 0;

    GW::Constants::QuestID custom_quest_id = static_cast<GW::Constants::QuestID>(0x0000fdd);
    GW::Quest custom_quest_marker;
    GW::Vec2f custom_quest_marker_world_pos;
    GW::Constants::QuestID player_chosen_quest_id = GW::Constants::QuestID::None;
    bool setting_custom_quest_marker = false;

    clock_t last_quest_clicked = 0;

    GW::UI::UIInteractionCallback QuestLogRow_UICallback_Func = nullptr, QuestLogRow_UICallback_Ret = nullptr;

    void OnQuestLogRow_UICallback(GW::UI::InteractionMessage* message, void* wParam, void* lParam)
    {
        GW::Hook::EnterHook();
        QuestLogRow_UICallback_Ret(message, wParam, lParam);
        if (!(settings.double_click_to_travel_to_quest && message->message_id == GW::UI::UIMessage::kMouseClick2 && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost &&
              GW::UI::BelongsToFrame(GW::UI::GetFrameByLabel(L"Quest"), GW::UI::GetFrameById(message->frame_id))))
            return GW::Hook::LeaveHook();
        const auto packet = (GW::UI::UIPacket::kMouseAction*)wParam;
        if (!(packet->current_state == GW::UI::UIPacket::ActionState::MouseClick && (packet->child_offset_id & 0xffff0000) == 0x80000000)) return GW::Hook::LeaveHook();
        if (last_quest_clicked && TIMER_DIFF(last_quest_clicked) < 250) {
            const auto quest_id = static_cast<GW::Constants::QuestID>(packet->child_offset_id & 0xffff);
            const auto quest = GW::QuestMgr::GetQuest(quest_id);
            if (quest && quest->map_to != GW::Constants::MapID::Count) {
                TravelWindow::Instance().TravelNearest(quest->map_to);
            }
        }
        last_quest_clicked = TIMER_INIT();
        GW::Hook::LeaveHook();
    }

    void ClearCalculatedPath(GW::Constants::QuestID quest_id);
    struct CalculatedQuestPath;
    CalculatedQuestPath* GetCalculatedQuestPath(GW::Constants::QuestID quest_id, bool create_if_not_found);

    bool IsActiveQuestPath(const GW::Constants::QuestID quest_id)
    {
        const auto questlog = GW::QuestMgr::GetQuestLog();
        const auto active_quest = GW::QuestMgr::GetActiveQuest();
        if (!questlog || !active_quest) return false;
        if (quest_id == active_quest->quest_id) return true;
        if (!settings.show_paths_to_all_quests) return false;
        const auto quest = GW::QuestMgr::GetQuest(quest_id);
        if (!quest) return false;
        for (const auto q : *questlog) {
            if (quest->marker == q.marker) {
                return q.quest_id == quest_id;
            }
        }
        return false;
    }

    struct CalculatedQuestPath {
        CalculatedQuestPath(const GW::Constants::QuestID _quest_id) : quest_id(_quest_id) {}

        ~CalculatedQuestPath() { ++route_revision; }

        CalculatedQuestPath(const CalculatedQuestPath&) = delete;
        CalculatedQuestPath& operator=(const CalculatedQuestPath&) = delete;
        CalculatedQuestPath(CalculatedQuestPath&&) = delete;
        CalculatedQuestPath& operator=(CalculatedQuestPath&&) = delete;

        GW::Vec2f calculated_from{};
        GW::Vec2f calculated_to{};
        clock_t calculated_at = 0;
        clock_t route_failed_at = 0; // backs off retries of an unroutable marker
        clock_t last_check = 0;      // per-path Update() throttle (a shared static here starves every other path)
        GW::Constants::QuestID quest_id{};
        clock_t calculating = 0;
        uint64_t calculation_id = 0;
        GW::Vec2f goal_world{};
        bool goal_cross_map = false;
        std::vector<GW::Vec2f> route_world{};
        std::vector<GW::GamePos> route_map{};
        bool IsCalculating() { return calculating && TIMER_DIFF(calculating) < 5000; }

        uint64_t BeginCalculation()
        {
            calculating = TIMER_INIT();
            calculation_id = ++next_quest_path_calculation_id;
            return calculation_id;
        }

        void CancelCalculation()
        {
            calculating = 0;
            calculation_id = ++next_quest_path_calculation_id;
        }

        [[nodiscard]] const GW::Quest* GetQuest() const { return GW::QuestMgr::GetQuest(quest_id); }

        [[nodiscard]] bool IsActive() const
        {
            const auto a = GW::QuestMgr::GetActiveQuestId() == quest_id;
            return a || (GetQuest() && Minimap::ShouldDrawAllQuests());
        }

        void RecalculateWorld(const GW::Vec2f& from_world)
        {
            calculated_to = goal_world;
            const auto request_id = BeginCalculation();
            Resources::EnqueueWorkerTask([qid = quest_id, from_world, gw = calculated_to, request_id] {
                auto pts = new std::vector<GW::Vec2f>();
                const bool ok = PathfindingWindow::CalculateRoute(from_world, gw, pts);
                auto route_map = new std::vector<GW::GamePos>();
                if (ok) {
                    size_t route_map_end_idx;
                    GW::GamePos gp;
                    bool passed_route_break = false;
                    const auto data = pts->data();
                    for (route_map_end_idx = 0; route_map_end_idx < pts->size(); route_map_end_idx++) {
                        if (PathfindingWindow::IsRouteBreak(data[route_map_end_idx])) {
                            // route break (e.g. portal): still plot the next point so the player traverses through.
                            passed_route_break = true;
                            continue;
                        }
                        if (!(PathfindingWindow::IsWorldPosOnMap(data[route_map_end_idx]) && WorldMapWidget::WorldMapToGamePos(data[route_map_end_idx], gp))) break;
                        route_map->push_back(gp);
                        if (passed_route_break) break;
                    }
                    if (route_map_end_idx) pts->erase(pts->begin(), pts->begin() + route_map_end_idx);
                }
                Resources::EnqueueMainTask([qid, route_map, pts, ok, gw, request_id] {
                    const auto cqp = GetCalculatedQuestPath(qid, false);
                    if (!(cqp && cqp->calculation_id == request_id)) {
                        delete pts;
                        delete route_map;
                        return;
                    }
                    if (cqp->goal_world != gw) {
                        // Marker moved mid-calculation — this route is for the old goal. Drop it and force a re-plot for
                        // the current goal (calculated_at=0 makes Update recalc next tick regardless of player movement).
                        cqp->CancelCalculation();
                        cqp->calculated_at = 0;
                    }
                    else if (ok) {
                        cqp->route_world = std::move(*pts);
                        cqp->route_map = std::move(*route_map);
                        if (const auto self = GW::Agents::GetControlledCharacter()) cqp->TrimLeadingWaypoints(self->pos);
                        cqp->calculated_at = TIMER_INIT();
                        cqp->route_failed_at = 0;
                        cqp->calculating = 0;
                        cqp->UpdateUI();
                    }
                    else {
                        cqp->calculating = 0;
                        cqp->calculated_at = TIMER_INIT();
                        cqp->route_failed_at = TIMER_INIT();
                    }
                    delete pts;
                    delete route_map;
                });
            });
        }

        void RecalculateMap(const GW::GamePos& from)
        {
            GW::GamePos target{};
            if (!WorldMapWidget::WorldMapToGamePos(goal_world, target)) {
                calculating = 0;
                calculated_at = 0;
                return;
            }
            const auto request_id = BeginCalculation();
            Resources::EnqueueWorkerTask([qid = quest_id, from, target, gw = goal_world, request_id] {
                auto pts = new std::vector<GW::Vec2f>();
                auto route_map = new std::vector<GW::GamePos>();
                const bool ok = PathfindingWindow::RecalculateSegment(static_cast<GW::Constants::MapID>(0), from, target, pts, route_map);
                Resources::EnqueueMainTask([qid, from, route_map, pts, ok, gw, request_id] {
                    const auto cqp = GetCalculatedQuestPath(qid, false);
                    if (!(cqp && cqp->calculation_id == request_id)) {
                        delete pts;
                        delete route_map;
                        return;
                    }
                    if (cqp->goal_world != gw) {
                        cqp->CancelCalculation();
                        cqp->calculated_at = 0;
                        delete pts;
                        delete route_map;
                        return;
                    }
                    if (ok) {
                        cqp->route_map = std::move(*route_map);
                        cqp->route_world.clear();
                        if (const auto self = GW::Agents::GetControlledCharacter()) cqp->TrimLeadingWaypoints(self->pos);
                        cqp->calculated_at = TIMER_INIT();
                        cqp->route_failed_at = 0;
                        cqp->calculating = 0;
                        cqp->UpdateUI();
                    }
                    else {
                        cqp->goal_cross_map = true;
                        GW::Vec2f from_world{};
                        WorldMapWidget::GamePosToWorldMap(from, from_world);
                        cqp->RecalculateWorld(from_world);
                    }
                    delete pts;
                    delete route_map;
                });
            });
        }

        void Recalculate(const GW::GamePos& from)
        {
            if (IsCalculating()) return;
            if (!QuestPathingAvailable() || !PathfindingWindow::ReadyForPathing()) {
                calculating = 0;
                calculated_at = 0;
                return;
            }
            GW::Vec2f from_world{};
            WorldMapWidget::GamePosToWorldMap(from, from_world);
            const GW::Vec2f from_game{from.x, from.y};

            if (calculated_from == from_game && calculated_to == goal_world) return;

            const bool goal_changed = calculated_to != goal_world;
            if (goal_changed) goal_cross_map = false;
            calculated_from = from_game;
            calculated_to = goal_world;
            const bool same_map = PathfindingWindow::IsWorldPosOnMap(goal_world) && !goal_cross_map;
            if (!same_map) {
                RecalculateWorld(from_world);
            }
            else {
                RecalculateMap(from);
            }
        }

        // Drop points we've walked past; the drawn head starts at the live player pos, so anything behind us draws backwards.
        bool TrimLeadingWaypoints(const GW::GamePos& from)
        {
            bool dropped = false;
            while (route_map.size() > 2) {
                const GW::GamePos a = route_map[0], b = route_map[1];
                const float segx = b.x - a.x, segy = b.y - a.y;
                const float len2 = segx * segx + segy * segy;
                const float t = len2 > 0.f ? ((from.x - a.x) * segx + (from.y - a.y) * segy) / len2 : 1.f;
                // Also drop when standing on b: walking off the line keeps the projection short of 1 and pins the head to a reached waypoint.
                constexpr float waypoint_reached_sqr = 166.f * 166.f; // adjacent range
                const float bx = from.x - b.x, by = from.y - b.y;
                const bool reached = bx * bx + by * by < waypoint_reached_sqr;
                if (t < 1.f && !reached) break;
                route_map.erase(route_map.begin());
                dropped = true;
            }
            return dropped;
        }

        bool Update(const GW::GamePos& from)
        {
            // Per-path throttle (member, not a shared static — a static here would starve every other path's recalc).
            if (TIMER_DIFF(last_check) < 33) return false;
            last_check = TIMER_INIT();

            if (IsCalculating()) return false;
            if (!GetQuest()) {
                ClearCalculatedPath(quest_id);
                return true;
            }

            if (!calculated_at) {
                Recalculate(from);
                return false;
            }
            if (TrimLeadingWaypoints(from)) UpdateUI();
            // Unroutable marker: back off instead of recomputing (and re-logging) every tick; a goal/map change re-plots via RefreshQuestPath.
            constexpr clock_t failed_route_backoff = 10000;
            if (route_failed_at && TIMER_DIFF(route_failed_at) < failed_route_backoff) return false;
            // Recalc once the player has moved the configured "Path recalc distance" from the last anchor.
            const GW::Vec2f from_game{from.x, from.y};
            const float d = PathfindingWindow::GetPathRecalcDistance();
            if (GetSquareDistance(from_game, calculated_from) > d * d) Recalculate(from);
            return false;
        }

        void UpdateUI() { ++route_revision; }
    };

    void BlockQuestSound()
    {
        AudioSettings::BlockSoundForMs(L"\xe14d\x0101", 1000);
        AudioSettings::BlockSoundForMs(L"\xe14c\x0101", 1000);
    }


    // Custom quests have ids greater than the count in-game - there are some assertions that don't like this!
    GW::MemoryPatcher bypass_custom_quest_assertion_patch;

    std::unordered_map<GW::Constants::QuestID, CalculatedQuestPath*> calculated_quest_paths;

    void ClearCalculatedPaths()
    {
        for (const auto cqp : calculated_quest_paths | std::views::values) {
            delete cqp;
        }
        calculated_quest_paths.clear();
    }

    void ClearCalculatedPath(GW::Constants::QuestID quest_id)
    {
        const auto found = calculated_quest_paths.find(quest_id);
        if (found == calculated_quest_paths.end()) return;
        auto cqp = found->second;
        calculated_quest_paths.erase(found);
        delete cqp;
    }

    CalculatedQuestPath* GetCalculatedQuestPath(GW::Constants::QuestID quest_id, bool create_if_not_found = true)
    {
        const auto found = calculated_quest_paths.find(quest_id);
        if (found != calculated_quest_paths.end()) return found->second;
        if (!create_if_not_found) return nullptr;
        const auto cqp = new CalculatedQuestPath(quest_id);
        calculated_quest_paths[quest_id] = cqp;
        return cqp;
    }

    bool is_spoofing_quest_update = false;

    GW::GamePos* GetPlayerPos()
    {
        const auto p = GW::Agents::GetControlledCharacter();
        return p ? &p->pos : nullptr;
    }

    float GetSquareDistance(const GW::GamePos& a, const GW::GamePos& b)
    {
        return GetSquareDistance(static_cast<GW::Vec2f>(a), static_cast<GW::Vec2f>(b));
    }

    void RefreshQuestPath(GW::Constants::QuestID quest_id)
    {
        GW::GameThread::Enqueue([quest_id] {
            if (!QuestPathingAvailable() || !IsActiveQuestPath(quest_id)) {
                ClearCalculatedPath(quest_id);
                return;
            }
            const auto quest = GW::QuestMgr::GetQuest(quest_id);
            const auto pos = quest ? GetPlayerPos() : nullptr;
            if (!pos) return;
            const auto cqp = GetCalculatedQuestPath(quest_id);
            if (!cqp) return;

            // Resolve world-map goal: custom marker owns its world pos; regular quests use the in-map marker, but fall back to the destination map's world marker when cross-map and the in-map marker is invalid or far off (>5000 gwinches).
            GW::Vec2f goal{};
            bool have_goal = false;
            if (quest_id == custom_quest_id) {
                goal = custom_quest_marker_world_pos;
                have_goal = goal.x != 0 || goal.y != 0;
            }
            else {
                const bool marker_valid = quest->marker.x != INFINITY;
                const bool cross_map = quest->map_to != GW::Map::GetMapID() && quest->map_to != GW::Constants::MapID::None;
                const bool marker_far = marker_valid && GetSquareDistance(*pos, quest->marker) > 5000.f * 5000.f;
                if (cross_map && (!marker_valid || marker_far))
                    have_goal = WorldMapWidget::GetMapMarkerWorldPos(quest->map_to, goal);
                else if (marker_valid)
                    have_goal = WorldMapWidget::GamePosToWorldMap(quest->marker, goal);
            }
            if (!have_goal) {
                cqp->CancelCalculation();
                cqp->route_world.clear();
                cqp->route_map.clear();
                cqp->calculated_at = 0;
                cqp->route_failed_at = 0;
                cqp->UpdateUI();
                return;
            }
            if (GetSquareDistance(goal, cqp->goal_world) > 10.f * 10.f) {
                cqp->CancelCalculation();
                cqp->route_failed_at = 0;
            }
            cqp->goal_world = goal;
            cqp->Recalculate(*pos);
        });
    }

    GW::Constants::QuestID quest_id_before_map_load = GW::Constants::QuestID::None;

    void RefreshAllQuestPaths()
    {
        const auto q = GW::QuestMgr::GetQuestLog();
        if (!q) return;
        for (auto& quest : *q) {
            RefreshQuestPath(quest.quest_id);
        }
    }

    void OnPreUIMessage(GW::HookStatus* status, GW::UI::UIMessage message_id, void* wparam, void*)
    {
        switch (message_id) {
            case GW::UI::UIMessage::kQuestAdded: {
                const auto quest = GW::QuestMgr::GetQuest(*(GW::Constants::QuestID*)wparam);
                if (!quest) break;
                if (quest->quest_id == custom_quest_id) {
                    quest->log_state |= 1;
                }
            } break;
            case GW::UI::UIMessage::kStartMapLoad: {
                map_load_in_progress = true;
                was_loading = true;
                const auto q = GW::QuestMgr::GetActiveQuestId();
                if (q != GW::Constants::QuestID::None) quest_id_before_map_load = q;
            } break;
            case GW::UI::UIMessage::kSendSetActiveQuest: {
                const auto quest_id = static_cast<GW::Constants::QuestID>((uint32_t)wparam);
                if (setting_custom_quest_marker) {
                    // This triggers if the player has no quests, or the map has just loaded; we want to "undo" this by spoofing the previous quest selection if there is one
                    status->blocked = true;
                    QuestModule::SetActiveQuestId(GW::QuestMgr::GetActiveQuestId(), false);
                    return;
                }
                player_chosen_quest_id = quest_id;
                if (quest_id == custom_quest_id) {
                    // If the player has chosen the custom quest, spoof the response without asking the server
                    status->blocked = true;
                    QuestModule::SetActiveQuestId(quest_id, false);
                }
            } break;
            case GW::UI::UIMessage::kSendAbandonQuest: {
                const auto quest_id = static_cast<GW::Constants::QuestID>((uint32_t)wparam);
                if (quest_id == custom_quest_id) {
                    status->blocked = true;
                    QuestModule::SetCustomQuestMarker({0, 0});
                }
            } break;
            case GW::UI::UIMessage::kOnScreenMessage: {
                if (setting_custom_quest_marker) {
                    status->blocked = true;
                }
            } break;
        }
    }

    void OnPostUIMessage(GW::HookStatus* status, GW::UI::UIMessage message_id, void* packet, void*)
    {
        if (status->blocked) return;
        switch (message_id) {
            case GW::UI::UIMessage::kQuestDetailsChanged:
            case GW::UI::UIMessage::kQuestAdded:
            case GW::UI::UIMessage::kClientActiveQuestChanged: {
                const auto quest = GW::QuestMgr::GetQuest(*(GW::Constants::QuestID*)packet);
                if (quest && settings.keep_current_quest_when_new_quest_added && quest->quest_id != player_chosen_quest_id && GW::QuestMgr::GetQuest(player_chosen_quest_id)) {
                    QuestModule::SetActiveQuestId(player_chosen_quest_id, true);
                }
                refresh_all_quest_paths_queued = true;
            } break;
            case GW::UI::UIMessage::kServerActiveQuestChanged:
                refresh_all_quest_paths_queued = true;
                break;
            case GW::UI::UIMessage::kMapLoaded:
                BlockQuestSound();
                map_load_in_progress = false;
                was_loading = true;
                break;
        }
    }

    void OnMapLoaded()
    {
        if (GW::UI::IsLoadingScreenShown()) return;
        BlockQuestSound();
        QuestModule::FetchMissingQuestInfo();
        ClearCalculatedPaths();
        if (custom_quest_marker_world_pos.y != 0 || custom_quest_marker_world_pos.x != 0) {
            QuestModule::SetCustomQuestMarker(custom_quest_marker_world_pos, quest_id_before_map_load == custom_quest_id);
        }
        refresh_all_quest_paths_queued = true;
    }

    void RemoveQuest(GW::Constants::QuestID quest_id)
    {
        auto* quest = GW::QuestMgr::GetQuest(quest_id);
        if (!quest) return;
        auto w = GW::GetWorldContext();
        auto& quest_log = w->quest_log;
        // Grab the owned buffers before the shift below overwrites this slot; otherwise
        // we'd free the trailing duplicate's pointers, which the last live quest still uses.
        wchar_t* const owned[] = {quest->objectives, quest->description, quest->npc, quest->name, quest->location};

        const auto idx = quest - quest_log.m_buffer;
        const auto remaining = quest_log.m_size - idx - 1;
        if (remaining > 0) memmove(quest, quest + 1, remaining * sizeof(*quest_log.m_buffer));
        if (w->active_quest_id == quest_id) {
            w->active_quest_id = GW::Constants::QuestID::None;
        }
        quest_log.m_size--;
        // Clear the vacated slot so its stale copy can't alias the live quest's buffers.
        memset(&quest_log.m_buffer[quest_log.m_size], 0, sizeof(*quest_log.m_buffer));

        for (auto* buf : owned) {
            GW::MemoryMgr::MemFree(buf);
        }

        GW::UI::SendUIMessage(GW::UI::UIMessage::kMessage_0x10000152, (void*)&quest_id);
    }

    GW::Quest* AddQuest(
        GW::Constants::QuestID quest_id, GW::Constants::MapID map_from, GW::Constants::MapID map_to, uint32_t log_state, const GW::GamePos& marker, const wchar_t* name = 0, const wchar_t* location = 0, const wchar_t* description = 0,
        const wchar_t* npc = 0, const wchar_t* objectives = 0
    )
    {
        RemoveQuest(quest_id);
        auto& quest_log = GW::GetWorldContext()->quest_log;
        if (quest_log.m_capacity == quest_log.m_size) {
            auto* new_buf = (GW::Quest*)GW::MemoryMgr::MemRealloc(quest_log.m_buffer, (quest_log.m_size + 1) * sizeof(*quest_log.m_buffer));
            ASSERT(new_buf);
            quest_log.m_buffer = new_buf;
            quest_log.m_capacity++;
        }
        auto* quest = &quest_log.m_buffer[quest_log.m_size];
        memset(quest, 0, sizeof(*quest));
        quest->quest_id = quest_id;
        quest->log_state = log_state | 0x1;
        quest->map_from = map_from;
        quest->map_to = map_to;
        quest->marker = marker;
        quest_log.m_size++;

        auto write_wchar_buf = [](wchar_t** dest, const wchar_t* src) {
            if (!(src && *src)) return;
            const auto bytes = (wcslen(src) + 1) * sizeof(*src);
            *dest = (wchar_t*)GW::MemoryMgr::MemAlloc(bytes);
            ASSERT(*dest);
            wcscpy(*dest, src);
        };
        write_wchar_buf(&quest->name, name);
        write_wchar_buf(&quest->location, location);
        write_wchar_buf(&quest->description, description);
        write_wchar_buf(&quest->npc, npc);
        write_wchar_buf(&quest->objectives, objectives);

        GW::UI::UIPacket::kServerActiveQuestChanged packet = {.quest_id = quest->quest_id, .marker = quest->marker, .h0024 = quest->h0024, .map_id = quest->map_to, .log_state = quest->log_state};
        GW::UI::SendUIMessage(GW::UI::UIMessage::kQuestAdded, &packet);
        GW::UI::SendUIMessage(GW::UI::UIMessage::kQuestDetailsChanged, &packet);

        return quest;
    }
    struct QuestSegment {
        GW::GamePos a;
        GW::GamePos b;
        Color color;
        bool from_player;
    };

    struct QuestWorldSegment {
        GW::Vec2f a;
        GW::Vec2f b;
        Color color;
    };

    void CollectGameSegments(std::vector<QuestSegment>& out)
    {
        const auto player = GW::PlayerMgr::GetPlayerPosition();
        for (const auto& cqp : calculated_quest_paths | std::views::values) {
            const auto color = QuestModule::GetQuestLineColor(cqp->quest_id);
            for (size_t i = 0; i + 1 < cqp->route_map.size(); i++) {
                const bool from_player = i == 0 && player;
                out.push_back({from_player ? *player : cqp->route_map[i], cqp->route_map[i + 1], color, from_player});
            }
        }
    }

    void CollectWorldSegments(std::vector<QuestWorldSegment>& out)
    {
        for (const auto& cqp : calculated_quest_paths | std::views::values) {
            const auto color = QuestModule::GetQuestLineColor(cqp->quest_id);
            for (size_t i = 0; i + 1 < cqp->route_world.size(); i++) {
                const auto a = cqp->route_world[i];
                const auto b = cqp->route_world[i + 1];
                if (PathfindingWindow::IsRouteBreak(a) || PathfindingWindow::IsRouteBreak(b)) continue;
                out.push_back({a, b, color});
            }
        }
    }

    class QuestPathMinimapRenderer : public MinimapRenderer {
    public:
        void RenderMinimap(IDirect3DDevice9* device, const MinimapRenderContext& context) override
        {
            if (!settings.draw_quest_path_on_minimap || context.view_override) return;
            const float pixels_per_gwinch = context.PixelsPerGwinch();
            if (pixels_per_gwinch <= 0.f) return;
            const float thickness = std::max(ShapeGeometry::ToGwinches(settings.line_width, pixels_per_gwinch), 1.f / pixels_per_gwinch);

            const CacheKey key{route_revision, GW::Map::GetMapID(), GW::Map::GetInstanceType(), GW::QuestMgr::GetActiveQuestId(), settings.quest_path_color.value, QuestModule::GetQuestLineColor(static_cast<GW::Constants::QuestID>(0xfff)), thickness};
            if (!cache_valid || cache_key != key) {
                cache_key = key;
                cache_valid = BuildRoute(thickness);
            }

            triangles = route_triangles;
            if (const auto player = GW::PlayerMgr::GetPlayerPosition()) {
                for (const auto& cqp : calculated_quest_paths | std::views::values) {
                    if (cqp->route_map.size() < 2) continue;
                    AddSegment(triangles, *player, cqp->route_map[1], QuestModule::GetQuestLineColor(cqp->quest_id), thickness);
                }
            }
            if (triangles.empty()) return;
            const auto identity = DirectX::XMMatrixIdentity();
            device->SetTransform(D3DTS_WORLD, reinterpret_cast<const D3DMATRIX*>(&identity));
            device->SetFVF(D3DFVF_CUSTOMVERTEX);
            device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(triangles.size() / 3), triangles.data(), sizeof(D3DVertex));
        }

    private:
        struct CacheKey {
            uint32_t revision;
            GW::Constants::MapID map_id;
            GW::Constants::InstanceType instance_type;
            GW::Constants::QuestID active_quest_id;
            Color active_color;
            Color other_color;
            float thickness;
            bool operator==(const CacheKey&) const = default;
        };

        static void AddSegment(std::vector<D3DVertex>& out, const GW::GamePos& a, const GW::GamePos& b, const Color color, const float thickness)
        {
            for (const auto& triangle : ShapeGeometry::Stroke({a, b}, thickness)) {
                for (const auto& corner : triangle.corners) {
                    out.emplace_back(corner.x, corner.y, color);
                }
            }
        }

        bool BuildRoute(const float thickness)
        {
            route_triangles.clear();
            std::vector<QuestSegment> game;
            CollectGameSegments(game);
            for (const auto& s : game) {
                if (!s.from_player) AddSegment(route_triangles, s.a, s.b, s.color, thickness);
            }
            std::vector<QuestWorldSegment> world;
            CollectWorldSegments(world);
            bool complete = true;
            for (const auto& s : world) {
                GW::GamePos a, b;
                if (WorldMapWidget::WorldMapToGamePos(s.a, a) && WorldMapWidget::WorldMapToGamePos(s.b, b)) {
                    AddSegment(route_triangles, a, b, s.color, thickness);
                }
                else {
                    complete = false;
                }
            }
            return complete;
        }

        CacheKey cache_key{};
        bool cache_valid = false;
        std::vector<D3DVertex> route_triangles;
        std::vector<D3DVertex> triangles;
    };

    QuestPathMinimapRenderer quest_minimap_renderer;

    void DrawRoutesOnMap(const MapOverlay::Frame& frame)
    {
        const auto* player = GW::PlayerMgr::GetPlayerPosition();
        const float pixels_per_gwinch = player ? MapOverlay::PixelsPerGameUnit(frame, [](const GW::GamePos& point, GW::Vec2f& out) { return WorldMapWidget::GamePosToWorldMap(point, out); }, *player) : 0.f;
        const float thickness = std::max(1.f, ShapeGeometry::ToPixels(settings.line_width, pixels_per_gwinch));
        std::vector<QuestSegment> game;
        CollectGameSegments(game);
        for (const auto& s : game) {
            GW::Vec2f a_world, b_world;
            ImVec2 a_screen, b_screen;
            if (!WorldMapWidget::GamePosToWorldMap(s.a, a_world) || !WorldMapWidget::GamePosToWorldMap(s.b, b_world)) continue;
            if (!frame.project(a_world, a_screen) || !frame.project(b_world, b_screen)) continue;
            frame.draw_list->AddLine(a_screen, b_screen, s.color, thickness);
        }
        std::vector<QuestWorldSegment> world;
        CollectWorldSegments(world);
        for (const auto& s : world) {
            ImVec2 a_screen, b_screen;
            if (!frame.project(s.a, a_screen) || !frame.project(s.b, b_screen)) continue;
            frame.draw_list->AddLine(a_screen, b_screen, s.color, thickness);
        }
    }

    void OnMissionMapQuestOverlay(const MapOverlay::Frame& frame)
    {
        if (settings.draw_quest_path_on_mission_map) DrawRoutesOnMap(frame);
    }

    void OnWorldMapQuestOverlay(const MapOverlay::Frame& frame)
    {
        if (settings.draw_quest_path_on_world_map) DrawRoutesOnMap(frame);
    }

    std::vector<GameWorldRenderer::GenericPolyRenderable> world_route_renderables;
    std::vector<GameWorldRenderer::GenericPolyRenderable> world_route_building;
    bool world_route_swap_pending = false;
    uint32_t world_route_revision = std::numeric_limits<uint32_t>::max();
    GW::Constants::MapID world_route_map{};
    ShapeGeometry::LineWidth world_route_width;
    Color world_route_color = 0;
    int world_route_token = 0;

    void SyncWorldRoutes()
    {
        const auto map_id = GW::Map::GetMapID();
        if (world_route_revision == route_revision && world_route_map == map_id && world_route_width == settings.line_width && world_route_color == settings.quest_path_color.value) return;
        world_route_revision = route_revision;
        world_route_map = map_id;
        world_route_width = settings.line_width;
        world_route_color = settings.quest_path_color.value;
        world_route_building.clear();
        world_route_swap_pending = true;
        std::vector<QuestSegment> game;
        CollectGameSegments(game);
        for (const auto& s : game) {
            auto& renderable = world_route_building.emplace_back(map_id, std::vector{s.a, s.b}, s.color, false);
            renderable.from_player_pos = s.from_player;
            renderable.use_dotted_effect = true;
            renderable.thickness = settings.line_width.in_gwinches ? static_cast<uint32_t>(std::max(1.f, settings.line_width.value)) : 1u;
        }
    }

    void DrawQuestRoutesInWorld(IDirect3DDevice9* device)
    {
        if (!settings.draw_quest_path_on_terrain || GW::UI::GetIsWorldMapShowing()) return;
        SyncWorldRoutes();
        GameWorldRenderer::DrawRenderablesInWorld(device, world_route_renderables);
        if (!world_route_swap_pending) return;
        if (!GameWorldRenderer::PrepareRenderables(device, world_route_building)) return;
        world_route_renderables = std::move(world_route_building);
        world_route_building.clear();
        world_route_swap_pending = false;
    }

    void DrawWorldMapPanel()
    {
        ImGui::Checkbox("Show quest path", &settings.draw_quest_path_on_world_map);
        if (ImGui::Checkbox("Show quest markers for all quests", &settings.show_all_quest_markers)) {
            QuestModule::FetchMissingQuestInfo();
        }
        ImGui::Checkbox("Apply quest marker color overlays", &settings.apply_quest_color_overlays);
        if (settings.apply_quest_color_overlays) {
            ImGui::Indent();
            auto color = &QuestModule::GetQuestColor((GW::Constants::QuestID)0xfff);
            ImGui::ColorButtonPicker("Other Quests", color, ImGuiColorEditFlags_NoLabel);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Color overlay for quests that aren't active.");
            }
            if (GW::QuestMgr::GetActiveQuestId() != GW::Constants::QuestID::None) {
                ImGui::SameLine();
                color = &QuestModule::GetQuestColor(GW::QuestMgr::GetActiveQuestId());
                ImGui::ColorButtonPicker("Active Quest", color, ImGuiColorEditFlags_NoLabel);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Color overlay for the active quest.");
                }
            }
            ImGui::Unindent();
        }
    }
} // namespace

const GW::Quest* QuestModule::GetCustomQuestMarker()
{
    return GW::QuestMgr::GetQuest(custom_quest_id);
}

bool QuestModule::GetCustomQuestMarkerWorldPos(GW::Constants::QuestID quest_id, GW::Vec2f& out)
{
    if (quest_id != custom_quest_id) return false;
    if (custom_quest_marker_world_pos.x == 0 && custom_quest_marker_world_pos.y == 0) return false;
    out = custom_quest_marker_world_pos;
    return true;
}

void QuestModule::SetCustomQuestMarker(const GW::Vec2f& world_pos, bool set_active)
{
    BlockQuestSound();
    Instance().Initialize();
    if (!GW::Agents::GetControlledCharacter()) return;

    custom_quest_marker_world_pos = world_pos;

    RemoveQuest(custom_quest_id);
    ClearCalculatedPath(custom_quest_id);

    if (custom_quest_marker_world_pos.x == 0 && custom_quest_marker_world_pos.y == 0) {
        for (const auto& cb : custom_marker_callbacks)
            cb();
        return;
    }

    setting_custom_quest_marker = true;

    GW::GamePos marker = {INFINITY, INFINITY};
    const auto map_to = WorldMapWidget::GetMapIdForLocation(custom_quest_marker_world_pos);
    if (map_to == GW::Map::GetMapID()) WorldMapWidget::WorldMapToGamePos(custom_quest_marker_world_pos, marker);

    auto* quest = AddQuest(
        custom_quest_id, GW::Constants::MapID::Count, map_to, 0x20, marker,
        L"\x452", // "Map Travel"
        L"\x564", // "Primary Quests"
        L"\x108\x107You've placed a custom marker on the map.\x1"
    );
    ASSERT(quest);
    if (set_active) {
        QuestModule::SetActiveQuestId(quest->quest_id, false);
    }

    if (auto* cqp = GetCalculatedQuestPath(custom_quest_id)) {
        cqp->goal_world = custom_quest_marker_world_pos;
    }

    setting_custom_quest_marker = false;
    RefreshQuestPath(custom_quest_id);
    for (const auto& cb : custom_marker_callbacks)
        cb();
}

void QuestModule::ClearCustomQuestMarker()
{
    SetCustomQuestMarker({0, 0});
}

void QuestModule::AddCustomMarkerChangedCallback(CustomMarkerChangedCallback cb)
{
    custom_marker_callbacks.push_back(cb);
}

void QuestModule::RemoveCustomMarkerChangedCallback(CustomMarkerChangedCallback cb)
{
    std::erase(custom_marker_callbacks, cb);
}

std::vector<QuestObjective> QuestModule::ParseQuestObjectives(GW::Constants::QuestID quest_id)
{
    const auto quest = GW::QuestMgr::GetQuest(quest_id);
    std::vector<QuestObjective> out;
    if (!quest) return out;
    const wchar_t* next_objective_enc = nullptr;
    const wchar_t* current_objective_enc = quest->objectives;
    if (!quest->objectives) {
        if (quest_id == custom_quest_id) return out;
        BlockQuestSound();
        GW::QuestMgr::RequestQuestInfo(quest);
    }

    while (current_objective_enc) {
        next_objective_enc = wcschr(current_objective_enc, 0x2);
        size_t current_objective_len = next_objective_enc ? next_objective_enc - current_objective_enc : wcslen(current_objective_enc);

        auto enc_str = std::wstring(current_objective_enc, current_objective_len);
        auto content_start = enc_str.find(0x10a);
        if (content_start == std::wstring::npos) break;
        content_start++;

        enc_str = enc_str.substr(content_start, enc_str.size() - content_start - 1);

        const auto is_complete = *current_objective_enc == 0x2af5;

        out.push_back({quest_id, enc_str.c_str(), is_complete});

        current_objective_enc = next_objective_enc ? next_objective_enc + 1 : nullptr;
    }
    return out;
}

bool& QuestModule::ApplyQuestColorOverlays()
{
    return settings.apply_quest_color_overlays;
}

bool& QuestModule::ShowAllQuestMarkers()
{
    return settings.show_all_quest_markers;
}

ImU32& QuestModule::GetQuestColor(GW::Constants::QuestID quest_id)
{
    if (GW::QuestMgr::GetActiveQuestId() == quest_id) {
        return Minimap::Instance().symbols_renderer.color_quest;
    }
    return Minimap::Instance().symbols_renderer.color_other_quests;
}

ImU32& QuestModule::GetQuestLineColor(GW::Constants::QuestID quest_id)
{
    if (GW::QuestMgr::GetActiveQuestId() == quest_id) {
        return settings.quest_path_color;
    }
    return Minimap::Instance().symbols_renderer.color_other_quests;
}

void QuestModule::DrawSettingsInternal()
{
    ImGui::CheckboxWithHelp(
        "Keep current quest when accepting a new one", &settings.keep_current_quest_when_new_quest_added,
        "By default, Guild Wars changes your currently selected quest to the one you've just taken from an NPC.\nThis can be annoying if you don't realise your quest marker is now taking you somewhere different!\nTick this to make sure your current quest isn't changed when a new quest is added to your log."
    );
    ImGui::Checkbox("Double click a quest in the quest log window to travel to nearest outpost", &settings.double_click_to_travel_to_quest);
    if (QuestPathingAvailable()) {
        ImGui::Text("Draw path to quest marker on:");
        bool recalc_quest_paths = false;
        ImGui::Indent();
        recalc_quest_paths |= ImGui::Checkbox("Terrain##terrianquestpath", &settings.draw_quest_path_on_terrain);
        ImGui::SameLine();
        recalc_quest_paths |= ImGui::Checkbox("Minimap##minimapquestpath", &settings.draw_quest_path_on_minimap);
        ImGui::SameLine();
        recalc_quest_paths |= ImGui::Checkbox("Mission Map##missionmapquestpath", &settings.draw_quest_path_on_mission_map);
        ImGui::SameLine();
        ImGui::Checkbox("World Map##worldmapquestpath", &settings.draw_quest_path_on_world_map);
        ImGui::Unindent();
        ImGui::TextUnformatted("Line thickness");
        ImGui::SameLine();
        GuiUtils::LineWidthInput("##questpaththickness", settings.line_width);
        Colors::DrawSettingHueWheel("Quest path color##questpathcolor", &settings.quest_path_color.value);
#ifdef _DEBUG
        recalc_quest_paths |= ImGui::Checkbox("Show paths to all quests##drawallquestpaths", &settings.show_paths_to_all_quests);
#endif
        if (recalc_quest_paths) RefreshAllQuestPaths();
    }
    else {
        ImGui::TextDisabled("Enable the Pathfinding module to draw a path to the quest marker.");
    }
}

void QuestModule::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxModule::LoadSettings(doc, legacy);
    doc.GetStruct(Name(), settings);
    custom_quest_marker_world_pos = {settings.custom_quest_marker_world_pos_x, settings.custom_quest_marker_world_pos_y};
    GW::GameThread::Enqueue([] {
        SetCustomQuestMarker(custom_quest_marker_world_pos);
    });
}

void QuestModule::SaveSettings(SettingsDoc& doc)
{
    settings.custom_quest_marker_world_pos_x = custom_quest_marker_world_pos.x;
    settings.custom_quest_marker_world_pos_y = custom_quest_marker_world_pos.y;
    ToolboxModule::SaveSettings(doc);
    doc.SetStruct(Name(), settings);
}

void QuestModule::CreateHooks()
{
    if (QuestLogRow_UICallback_Func) return;
    uintptr_t address = GW::Scanner::FindAssertion("UiCtlWebLink.cpp", "challengeId < CHALLENGES", 0, -0x7);
    if (address) {
        bypass_custom_quest_assertion_patch.SetPatch(address, "\xeb", 1);
    }
    QuestLogRow_UICallback_Func = (GW::UI::UIInteractionCallback)GW::Scanner::ToFunctionStart(GW::Scanner::FindAssertion("CtlFrameList.cpp", "selection", 0, 0), 0xfff);
    if (QuestLogRow_UICallback_Func) {
        GW::Hook::CreateHook((void**)&QuestLogRow_UICallback_Func, OnQuestLogRow_UICallback, (void**)&QuestLogRow_UICallback_Ret);
    }
    SCAN_ASSERT(QuestLogRow_UICallback_Func);
    SCAN_ASSERT(bypass_custom_quest_assertion_patch.GetAddress());
}

void QuestModule::Initialize()
{
    if (initialised) return;
    initialised = true;
    ToolboxModule::Initialize();
    CreateHooks();
    SettingsRegistry::Register(this, settings);
    MinimapRenderer::RegisterRenderer(&quest_minimap_renderer);
    MissionMapWidget::AddOverlayCallback(&OnMissionMapQuestOverlay);
    WorldMapWidget::AddOverlayCallback(&OnWorldMapQuestOverlay);
    WorldMapWidget::AddPanelCallback(&DrawWorldMapPanel);
    if (!world_route_token) world_route_token = GameWorldCompositor::RegisterDraw(&DrawQuestRoutesInWorld);

    memset(&custom_quest_marker, 0, sizeof(custom_quest_marker));

    constexpr GW::UI::UIMessage ui_messages[] = {GW::UI::UIMessage::kQuestDetailsChanged,      GW::UI::UIMessage::kQuestAdded,       GW::UI::UIMessage::kClientActiveQuestChanged,
                                                 GW::UI::UIMessage::kServerActiveQuestChanged, GW::UI::UIMessage::kMapLoaded,        GW::UI::UIMessage::kOnScreenMessage,
                                                 GW::UI::UIMessage::kSendSetActiveQuest,       GW::UI::UIMessage::kSendAbandonQuest, GW::UI::UIMessage::kStartMapLoad};
    for (const auto ui_message : ui_messages) {
        RegisterUIMessageCallback(&pre_ui_message_entry, ui_message, OnPreUIMessage, -0x4000);
        RegisterUIMessageCallback(&post_ui_message_entry, ui_message, OnPostUIMessage, 0x4000);
    }
    RefreshQuestPath(GW::QuestMgr::GetActiveQuestId());
    if (QuestLogRow_UICallback_Func) GW::Hook::EnableHooks(QuestLogRow_UICallback_Func);
    if (bypass_custom_quest_assertion_patch.IsValid()) bypass_custom_quest_assertion_patch.TogglePatch(true);
}

bool QuestModule::SetActiveQuestId(GW::Constants::QuestID quest_id, bool notify_server)
{
    Instance().Initialize();
    const auto quest = GW::QuestMgr::GetQuest(quest_id);
    if (!quest) {
        return false;
    }
    BlockQuestSound();
    if (quest_id == custom_quest_id) notify_server = false;

    if (notify_server) {
        GW::QuestMgr::SetActiveQuestId(quest_id);
    }
    else {
        GW::UI::UIPacket::kServerActiveQuestChanged packet = {.quest_id = quest->quest_id, .marker = quest->marker, .h0024 = quest->h0024, .map_id = quest->map_to, .log_state = quest->log_state};
        GW::GetWorldContext()->active_quest_id = quest->quest_id;
        GW::UI::SendUIMessage(GW::UI::UIMessage::kServerActiveQuestChanged, &packet);
    }
    return true;
}

void QuestModule::SignalTerminate()
{
    ToolboxModule::SignalTerminate();
    GW::GameThread::Enqueue([] {
        SetCustomQuestMarker({0, 0});
    });
    GW::UI::RemoveUIMessageCallback(&pre_ui_message_entry);
    GW::UI::RemoveUIMessageCallback(&post_ui_message_entry);
    ClearCalculatedPaths();
    if (QuestLogRow_UICallback_Func) {
        GW::Hook::RemoveHook(QuestLogRow_UICallback_Func);
        QuestLogRow_UICallback_Func = nullptr;
    }
    if (bypass_custom_quest_assertion_patch.IsValid()) bypass_custom_quest_assertion_patch.Reset();
}

void QuestModule::Update(float)
{
    const auto pos = GetPlayerPos();
    if (!pos) {
        was_loading = true;
        return;
    }
    if (map_load_in_progress) return;
    if (was_loading) {
        if (GW::UI::IsLoadingScreenShown()) return;
        OnMapLoaded();
        was_loading = false;
    }
    if (fetch_missing_quest_info_queued) {
        // NB: We only do this once the loading splash screen is gone
        fetch_missing_quest_info_queued = 0;
        GW::GameThread::Enqueue([] {
            const auto quest_log = GW::QuestMgr::GetQuestLog();
            const auto active_quest = GW::QuestMgr::GetActiveQuestId();
            if (!quest_log) return;
            BlockQuestSound();
            for (auto& quest : *quest_log) {
                if ((quest.log_state & 1)) continue;
                GW::QuestMgr::RequestQuestInfoId(quest.quest_id, true);
            }
            SetActiveQuestId(active_quest);
        });
    }


    // Pathfinding can be toggled off at runtime; drop any routes we'd otherwise keep recomputing/drawing.
    if (!QuestPathingAvailable()) {
        if (!calculated_quest_paths.empty()) ClearCalculatedPaths();
        return;
    }

    // Consume any refresh flagged by quest messages / map loads. We're past the loading-screen and pathing guards here,
    // so this is the one place a route calc kicks off — never against transitional map data mid-load.
    if (refresh_all_quest_paths_queued) {
        refresh_all_quest_paths_queued = false;
        RefreshAllQuestPaths();
    }

    const size_t size = calculated_quest_paths.size();
check_paths:
    for (const auto& [quest_id, calculated_quest_path] : calculated_quest_paths) {
        if (!IsActiveQuestPath(quest_id)) {
            ClearCalculatedPath(quest_id);
            ASSERT(size != calculated_quest_paths.size());
            goto check_paths;
        }
        if (calculated_quest_path->Update(*pos)) {
            ASSERT(size != calculated_quest_paths.size());
            goto check_paths;
        }
    }
}

bool QuestModule::CanTerminate()
{
    return !GetCustomQuestMarker();
}

void QuestModule::FetchMissingQuestInfo()
{
    if (fetch_missing_quest_info_queued) return;
    fetch_missing_quest_info_queued = TIMER_INIT();
}

void QuestModule::Terminate()
{
    MinimapRenderer::UnregisterRenderer(&quest_minimap_renderer);
    MissionMapWidget::RemoveOverlayCallback(&OnMissionMapQuestOverlay);
    WorldMapWidget::RemoveOverlayCallback(&OnWorldMapQuestOverlay);
    WorldMapWidget::RemovePanelCallback(&DrawWorldMapPanel);
    if (world_route_token) {
        GameWorldCompositor::UnregisterDraw(world_route_token);
        world_route_token = 0;
    }
    world_route_renderables.clear();
    world_route_building.clear();
    ToolboxModule::Terminate();
    initialised = false;
}

QuestObjective::QuestObjective(const GW::Constants::QuestID quest_id, const wchar_t* objective_enc, const bool is_completed) : quest_id(quest_id), objective_enc(std::make_unique<GuiUtils::EncString>(objective_enc)), is_completed(is_completed) {}
