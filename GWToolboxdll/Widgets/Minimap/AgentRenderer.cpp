#include "stdafx.h"

#include <GWCA/Context/MapContext.h>
#include <GWCA/Constants/Maps.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Pathing.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <Timer.h>
#include <Widgets/Minimap/AgentRenderer.h>

AgentRenderer::AgentRenderer()
{
    last_check = TIMER_INIT();
    shapes[Tear].AddVertex(1.8f, 0, Dark);
    shapes[Tear].AddVertex(0.7f, 0.7f, Dark);
    shapes[Tear].AddVertex(0.0f, 0.0f, Light);
    shapes[Tear].AddVertex(0.7f, 0.7f, Dark);
    shapes[Tear].AddVertex(0.0f, 1.0f, Dark);
    shapes[Tear].AddVertex(0.0f, 0.0f, Light);
    shapes[Tear].AddVertex(0.0f, 1.0f, Dark);
    shapes[Tear].AddVertex(-0.7f, 0.7f, Dark);
    shapes[Tear].AddVertex(0.0f, 0.0f, Light);
    shapes[Tear].AddVertex(-0.7f, 0.7f, Dark);
    shapes[Tear].AddVertex(-1.0f, 0.0f, Dark);
    shapes[Tear].AddVertex(0.0f, 0.0f, Light);
    shapes[Tear].AddVertex(-1.0f, 0.0f, Dark);
    shapes[Tear].AddVertex(-0.7f, -0.7f, Dark);
    shapes[Tear].AddVertex(0.0f, 0.0f, Light);
    shapes[Tear].AddVertex(-0.7f, -0.7f, Dark);
    shapes[Tear].AddVertex(0.0f, -1.0f, Dark);
    shapes[Tear].AddVertex(0.0f, 0.0f, Light);
    shapes[Tear].AddVertex(0.0f, -1.0f, Dark);
    shapes[Tear].AddVertex(0.7f, -0.7f, Dark);
    shapes[Tear].AddVertex(0.0f, 0.0f, Light);
    shapes[Tear].AddVertex(0.7f, -0.7f, Dark);
    shapes[Tear].AddVertex(1.8f, 0.0f, Dark);
    shapes[Tear].AddVertex(0.0f, 0.0f, Light);

    constexpr auto pi = DirectX::XM_PI;

    shapes[Quad].AddVertex(1.0f, -1.0f, Dark);
    shapes[Quad].AddVertex(1.0f, 1.0f, Dark);
    shapes[Quad].AddVertex(0.0f, 0.0f, Light);
    shapes[Quad].AddVertex(1.0f, 1.0f, Dark);
    shapes[Quad].AddVertex(-1.0f, 1.0f, Dark);
    shapes[Quad].AddVertex(0.0f, 0.0f, Light);
    shapes[Quad].AddVertex(-1.0f, 1.0f, Dark);
    shapes[Quad].AddVertex(-1.0f, -1.0f, Dark);
    shapes[Quad].AddVertex(0.0f, 0.0f, Light);
    shapes[Quad].AddVertex(-1.0f, -1.0f, Dark);
    shapes[Quad].AddVertex(1.0f, -1.0f, Dark);
    shapes[Quad].AddVertex(0.0f, 0.0f, Light);

    constexpr size_t star_ntriangles = 16;
    constexpr auto star_size_small = 1.f;
    constexpr auto star_size_big = 1.5f;
    for (unsigned int i = 0; i < star_ntriangles; ++i) {
        const auto angle1 = 2 * (i + 0) * pi / star_ntriangles;
        const auto angle2 = 2 * (i + 1) * pi / star_ntriangles;
        const auto size1 = (i + 0) % 2 == 0 ? star_size_small : star_size_big;
        const auto size2 = (i + 1) % 2 == 0 ? star_size_small : star_size_big;
        shapes[Star].AddVertex(std::cos(angle1) * size1, std::sin(angle1) * size1, None);
        shapes[Star].AddVertex(std::cos(angle2) * size2, std::sin(angle2) * size2, None);
        shapes[Star].AddVertex(0.0f, 0.0f, CircleCenter);
    }
}

void AgentRenderer::Shape_t::AddVertex(const float x, const float y, const Color_Modifier mod)
{
    vertices.push_back(Shape_Vertex(x, y, mod));
}

void AgentRenderer::Initialize(IDirect3DDevice9* device)
{
    type = D3DPT_TRIANGLELIST;
    D3DVertexBuffer::Initialize(device);
}

void AgentRenderer::Terminate()
{
    D3DVertexBuffer::Terminate();
    AgentAppearanceWindow::ResetAppearanceCache();
}

void AgentRenderer::Render(IDirect3DDevice9* device)
{
    const auto now = TIMER_INIT();
    if (now - last_check > 33) {
        last_check = now;
        clear();

        if (AgentAppearanceWindow::show_props_on_minimap) {
            const auto& props = GW::GetMapContext()->props->propArray;
            for (size_t i = 0; i < props.size(); ++i) {
                Enqueue(AgentAppearanceWindow::GetDefaultShape(), props[i], AgentAppearanceWindow::GetBaseSize(), AgentAppearanceWindow::GetDefaultColor(), AgentAppearanceWindow::GetDefaultCircle());
            }
        }
        auto* agents = GW::Agents::GetAgentArray();
        if (!agents) return;

        const auto* player = GW::Agents::GetControlledCharacter();
        const auto* target = GW::Agents::GetTarget();
        if (target) {
            AgentAppearanceWindow::auto_target_id = 0;
        }
        else if (AgentAppearanceWindow::auto_target_id) {
            const auto* target_agent = GW::Agents::GetAgentByID(AgentAppearanceWindow::auto_target_id);
            target = target_agent ? target_agent->GetAsAgentLiving() : nullptr;
        }
        if (target && !AgentAppearanceWindow::IsSelectable(target)) target = nullptr;
        using RuledAgent = std::pair<const GW::Agent*, const std::vector<const AppearanceRule*>*>;
        static std::vector<RuledAgent> custom_agents_to_draw;
        static std::vector<const GW::AgentLiving*> marked_targets_to_draw;
        static std::vector<const GW::AgentLiving*> players_to_draw;
        static std::vector<const GW::AgentLiving*> dead_agents_to_draw;
        static std::vector<RuledAgent> other_agents_to_draw;
        custom_agents_to_draw.clear();
        marked_targets_to_draw.clear();
        players_to_draw.clear();
        dead_agents_to_draw.clear();
        other_agents_to_draw.clear();

        for (const auto* agent : *agents) {
            if (!agent || agent == player || agent == target) continue;
            if (agent->GetIsGadgetType()) {
                const auto* gadget = agent->GetAsAgentGadget();
                if (GW::Map::GetMapID() == GW::Constants::MapID::Domain_of_Anguish && gadget->extra_type == 7602) continue;
            }
            else if (agent->GetIsLivingType()) {
                const auto* living = agent->GetAsAgentLiving();
                if (!AgentAppearanceWindow::show_hidden_npcs && !GW::Agents::GetAgentMatchesFlags(living)) continue;
                if (AgentAppearanceWindow::IsMarked(living->agent_id) && AgentAppearanceWindow::IsSelectable(living)) {
                    marked_targets_to_draw.push_back(living);
                    continue;
                }
                if (living->IsPlayer() && living != GW::Agents::GetObservingAgent()) {
                    players_to_draw.push_back(living);
                    continue;
                }
                if (living->GetIsDead()) {
                    dead_agents_to_draw.push_back(living);
                    continue;
                }
            }
            const auto* rules = AgentAppearanceWindow::GetAppearanceRules(agent);
            (rules ? custom_agents_to_draw : other_agents_to_draw).emplace_back(agent, rules);
        }
        for (const auto* agent : dead_agents_to_draw) Enqueue(agent);
        for (const auto& [agent, rules] : other_agents_to_draw) Enqueue(agent, rules);
        std::ranges::sort(custom_agents_to_draw, [](const auto& a, const auto& b) { return a.second->front()->index > b.second->front()->index; });
        for (const auto& [agent, rules] : custom_agents_to_draw) Enqueue(agent, rules);
        for (const auto* agent : marked_targets_to_draw) {
            if (agent->GetIsAlive()) Enqueue(agent);
        }
        if (target && (!target->GetAsAgentLiving() || !target->GetAsAgentLiving()->IsPlayer())) Enqueue(target);
        for (const auto* agent : players_to_draw) Enqueue(agent);
        if (target && target != player && target->GetAsAgentLiving() && target->GetAsAgentLiving()->IsPlayer()) Enqueue(target);
        if (player) Enqueue(player);
    }
    D3DVertexBuffer::Render(device);
}

void AgentRenderer::Enqueue(const GW::Agent* agent)
{
    Enqueue(agent, AgentAppearanceWindow::GetAppearanceRules(agent));
}

void AgentRenderer::Enqueue(const GW::Agent* agent, const std::vector<const AgentAppearanceWindow::AppearanceRule*>* rules)
{
    AgentAppearanceWindow::AgentAppearance appearance;
    AgentAppearanceWindow::GetAgentAppearance(agent, rules, appearance);
    for (auto layer = AgentAppearanceWindow::LayerCount; layer-- > 0;) {
        if (!(appearance.active_layers & (1u << layer))) continue;
        Enqueue(agent, appearance.layers[layer]);
    }
}

void AgentRenderer::Enqueue(const GW::Agent* agent, const MarkerAppearance& marker)
{
    const auto alpha = marker.color >> IM_COL32_A_SHIFT & 0xFFu;
    if (!alpha) return;
    const RenderPosition pos = {agent->rotation_cos, agent->rotation_sin, agent->pos};
    if (marker.border_thickness > 0.f) {
        auto border_circle = marker.circle;
        border_circle.line_thickness += marker.border_thickness;
        Enqueue(marker.shape, pos, marker.size + marker.border_thickness, marker.border_color, 0, border_circle);
    }
    Enqueue(marker.shape, pos, marker.size, marker.color, AgentAppearanceWindow::GetAgentModifierColor(), marker.circle);
}

void AgentRenderer::Enqueue(const Shape_e shape, const GW::MapProp* agent, const float size, const Color color, const CircleStyle& circle)
{
    const RenderPosition pos = {agent->rotation_cos, agent->rotation_sin, {agent->position.x, agent->position.y}};
    Enqueue(shape, pos, size, color, 0, circle);
}

void AgentRenderer::Enqueue(const Shape_e shape, const RenderPosition& pos, const float size, const Color color, const Color modifier, const CircleStyle& circle)
{
    if (shape == Shape_None || (color & IM_COL32_A_MASK) == 0) return;
    if (shape == Circle) {
        EnqueueCircle(pos, size, color, modifier, circle);
        return;
    }
    const auto& shape_verts = shapes[shape].vertices;
    vertices.reserve(vertices.size() + shape_verts.size());
    const auto c_dark = Colors::Sub(color, modifier);
    const auto c_light = Colors::Add(color, modifier);
    const auto c_center = Colors::Sub(color, IM_COL32(0, 0, 0, 50));
    for (const auto& vert : shape_verts) {
        GW::Vec2f calc_pos;
        calc_pos.x = ((vert.x * pos.rotation_cos) - (vert.y * pos.rotation_sin)) * size + pos.position.x;
        calc_pos.y = ((vert.x * pos.rotation_sin) + (vert.y * pos.rotation_cos)) * size + pos.position.y;
        auto c = color;
        switch (vert.modifier) {
            case Dark:
                c = c_dark;
                break;
            case Light:
                c = c_light;
                break;
            case CircleCenter:
                c = c_center;
                break;
            default:
                break;
        }
        vertices.push_back({calc_pos.x, calc_pos.y, c});
    }
}

void AgentRenderer::EnqueueCircle(const RenderPosition& pos, const float radius, const Color color, const Color modifier, const CircleStyle& circle)
{
    constexpr auto min_segments = 8;
    constexpr auto max_segments = 64;
    constexpr auto segments_per_game_unit = 0.5f;
    const auto segments = std::clamp(static_cast<int>(radius * segments_per_game_unit), min_segments, max_segments);
    const auto inner_radius = circle.filled ? 0.f : std::max(0.f, radius - circle.line_thickness);
    const auto c_dark = Colors::Sub(color, modifier);
    const auto c_light = Colors::Add(color, modifier);
    static std::array<std::vector<GW::Vec2f>, max_segments + 1> unit_circles;
    auto& unit_circle = unit_circles[segments];
    if (unit_circle.empty()) {
        unit_circle.reserve(segments + 1);
        for (int i = 0; i <= segments; ++i) {
            const auto angle = DirectX::XM_2PI * static_cast<float>(i) / static_cast<float>(segments);
            unit_circle.push_back({std::cos(angle), std::sin(angle)});
        }
    }
    const auto point = [&pos](const GW::Vec2f& unit, const float r) {
        return GW::Vec2f{unit.x * r + pos.position.x, unit.y * r + pos.position.y};
    };
    const auto push = [this](const GW::Vec2f& p, const Color c) {
        vertices.push_back({p.x, p.y, c});
    };
    vertices.reserve(vertices.size() + static_cast<size_t>(segments) * 6);
    for (int i = 0; i < segments; ++i) {
        const auto& unit1 = unit_circle[i];
        const auto& unit2 = unit_circle[i + 1];
        const auto outer1 = point(unit1, radius);
        const auto outer2 = point(unit2, radius);
        if (circle.filled) {
            push(outer1, c_dark);
            push(outer2, c_dark);
            push(pos.position, c_light);
            continue;
        }
        const auto inner1 = point(unit1, inner_radius);
        const auto inner2 = point(unit2, inner_radius);
        push(outer1, c_dark);
        push(outer2, c_dark);
        push(inner2, c_light);
        push(outer1, c_dark);
        push(inner2, c_light);
        push(inner1, c_light);
    }
}
