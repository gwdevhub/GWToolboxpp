#include "stdafx.h"

#include <unordered_map>

#include <GWCA/Context/MapContext.h>
#include <GWCA/GameContainers/GamePos.h>
#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include <Defines.h>
#include <Timer.h>
#include <Utils/GameWorldCompositor.h>
#include <Utils/TerrainDrape.h>
#include <Widgets/Minimap/GameWorldRenderer.h>
#include <Widgets/Minimap/Minimap.h>
#include <Windows/Pathfinding/NavMesh.h>
#include <Windows/Pathfinding/PathfindingWindow.h>
#include <ImGuiAddons.h>

#include "GWCA/GameEntities/Agent.h"
#include "GWCA/Managers/AgentMgr.h"

namespace {
    unsigned lerp_steps_per_line = 10;
    float render_max_distance = 5000.f;
    float fog_factor = 0.5f;
    bool need_sync_markers = true;
    bool render_under_ui = true;

    bool occlude_behind_terrain = false;

    float z_lift = 2.f;

    GameWorldRenderer::RenderableVectors renderables;
    std::mutex renderables_mutex{};

    std::unordered_multimap<uint64_t, size_t> renderable_index;

    uint64_t PolyMatchKey(const GameWorldRenderer::GenericPolyRenderable& p)
    {
        uint64_t h = 1469598103934665603ull;
        const auto mix = [&h](uint32_t v) { h = (h ^ v) * 1099511628211ull; };
        mix(static_cast<uint32_t>(p.map_id));
        mix(p.col);
        mix(p.filled ? 1u : 0u);
        mix(static_cast<uint32_t>(p.points.size()));
        for (const auto& pt : p.points) {
            mix(*reinterpret_cast<const uint32_t*>(&pt.x));
            mix(*reinterpret_cast<const uint32_t*>(&pt.y));
            mix(pt.zplane);
        }
        return h;
    }

    int compositor_token = 0;

    constexpr GW::Vec2f lerp(const GW::Vec2f& a, const GW::Vec2f& b, const float t)
    {
        return a * t + b * (1.f - t);
    }

    constexpr auto ALTITUDE_UNKNOWN = TerrainDrape::kNoAltitude;

    // ===== Batched navmesh-overlay line buffer =====
    struct NavmeshBatch {
        GW::Constants::MapID map_id = GW::Constants::MapID::None;
        GW::Constants::MapID pending_map = GW::Constants::MapID::None;
        std::vector<GameWorldRenderer::BatchedLine> lines;
        std::vector<D3DVertex> verts;
        std::vector<D3DVertex> staging;
        size_t build_cursor = 0;
        bool building = false;
        IDirect3DVertexBuffer9* vb = nullptr;
        size_t vb_cap = 0;
        bool vb_dirty = false;
    };
    NavmeshBatch navmesh_batch;
    float navmesh_sample_spacing = 5.f;
    ShapeGeometry::LineWidth navmesh_world_map_line_width;
    constexpr size_t kMaxNavmeshBatchVerts = 4'000'000;
    bool navmesh_batch_capped_warned = false;

    std::vector<GameWorldRenderer::BatchedLine> navmesh_worldmap_lines;
    GW::Constants::MapID navmesh_worldmap_map = GW::Constants::MapID::None;
    bool navmesh_clear_requested = false;

    void ApplyPendingNavmeshClear()
    {
        if (navmesh_clear_requested) GameWorldRenderer::ClearNavmeshLines();
    }

    void StepNavmeshBatchBuild()
    {
        auto& b = navmesh_batch;
        if (!b.building) return;
        const GW::PathingMapArray* pm = GW::Map::GetPathingMap();
        const uint32_t num_planes = pm ? static_cast<uint32_t>(pm->size()) : 0;
        if (!num_planes) return;
        const auto budget_timer = TIMER_INIT();
        const auto spacing = std::max(1.f, navmesh_sample_spacing);
        for (; b.build_cursor < b.lines.size(); ++b.build_cursor) {
            if (TIMER_DIFF(budget_timer) >= 2) break;
            if (b.staging.size() >= kMaxNavmeshBatchVerts) break;
            const auto& ln = b.lines[b.build_cursor];
            const float dx = ln.b.x - ln.a.x, dy = ln.b.y - ln.a.y;
            const auto length = std::hypot(dx, dy);
            if (!std::isfinite(length)) continue;
            const auto steps = static_cast<int>(std::clamp(length / spacing, 1.f, 1'000'000.f));
            const auto samples = std::min(steps, static_cast<int>((kMaxNavmeshBatchVerts - b.staging.size()) / 2));
            const auto needed = b.staging.size() + 2 * static_cast<size_t>(samples);
            if (needed > b.staging.capacity()) {
                b.staging.reserve(std::min(kMaxNavmeshBatchVerts, std::max(needed, b.staging.capacity() + b.staging.capacity() / 2)));
            }
            const auto plane = ln.a.zplane;
            auto surfaceZ = [&](float x, float y, float fallback) -> float {
                const float a = TerrainDrape::QueryAltAt(x, y, plane);
                if (a != 0.f) return a;
                const float c = TerrainDrape::ClosestZ(x, y, num_planes, fallback);
                return c == ALTITUDE_UNKNOWN ? fallback : c;
            };
            float prev = surfaceZ(ln.a.x, ln.a.y, 0.f);
            float px = ln.a.x, py = ln.a.y, pz = prev;
            for (int s = 1; s <= samples; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(steps);
                const float x = ln.a.x + dx * t, y = ln.a.y + dy * t;
                const float z = surfaceZ(x, y, prev);
                b.staging.push_back({px, py, pz, ln.color});
                b.staging.push_back({x, y, z, ln.color});
                px = x; py = y; pz = z; prev = z;
            }
        }
        if (b.staging.size() >= kMaxNavmeshBatchVerts) {
            if (!navmesh_batch_capped_warned) {
                navmesh_batch_capped_warned = true;
                Log::Error("GameWorldRenderer: navmesh overlay hit the %zu-vertex cap; raise the sample spacing to see the rest of the mesh.", kMaxNavmeshBatchVerts);
            }
            b.build_cursor = b.lines.size();
        }
        if (b.build_cursor >= b.lines.size()) {
            b.verts.swap(b.staging);
            b.staging.clear();
            b.map_id = b.pending_map;
            b.building = false;
            b.vb_dirty = true;
        }
    }

    bool EnsureNavmeshBatchVb(IDirect3DDevice9* device)
    {
        auto& b = navmesh_batch;
        const size_t need = b.verts.size();
        if (need < 2) return false;
        if (!b.vb || b.vb_cap < need) {
            if (b.vb) { b.vb->Release(); b.vb = nullptr; }
            const auto cap = std::min(kMaxNavmeshBatchVerts, need + need / 2);
            if (device->CreateVertexBuffer(static_cast<UINT>(cap * sizeof(D3DVertex)), D3DUSAGE_WRITEONLY, D3DFVF_CUSTOMVERTEX, D3DPOOL_MANAGED, &b.vb, nullptr) != D3D_OK) {
                b.vb_cap = 0;
                return false;
            }
            b.vb_cap = cap;
            b.vb_dirty = true;
        }
        if (b.vb_dirty) {
            void* mem = nullptr;
            if (b.vb->Lock(0, static_cast<UINT>(need * sizeof(D3DVertex)), &mem, 0) != D3D_OK || !mem) return false;
            memcpy(mem, b.verts.data(), need * sizeof(D3DVertex));
            b.vb->Unlock();
            b.vb_dirty = false;
        }
        return true;
    }

    void DrawNavmeshBatch(IDirect3DDevice9* device, GW::Constants::MapID map_id)
    {
        auto& b = navmesh_batch;
        if (b.map_id != map_id || b.verts.size() < 2) return;
        if (!EnsureNavmeshBatchVb(device)) return;
        constexpr float dotted_off[4] = {};
        device->SetPixelShaderConstantF(5, dotted_off, 1);
        if (device->SetStreamSource(0, b.vb, 0, sizeof(D3DVertex)) != D3D_OK) return;
        device->DrawPrimitive(D3DPT_LINELIST, 0, static_cast<UINT>(b.verts.size() / 2));
    }

    std::vector<GW::GamePos> circular_points_from_marker(const GW::GamePos& marker, const float size)
    {
        std::vector<GW::GamePos> points{};
        constexpr float pi = DirectX::XM_PI;
        constexpr size_t num_points_per_circle = 48;
        constexpr auto slice = 2.0f * pi / static_cast<float>(num_points_per_circle);
        for (auto i = 0u; i < num_points_per_circle; i++) {
            const auto angle = slice * static_cast<float>(i);
            points.emplace_back(marker.x + size * std::cos(angle), marker.y + size * std::sin(angle), marker.zplane);
        }
        points.push_back(points.at(0));
        return points;
    }

    GameWorldRenderer::GenericPolyRenderable* find_matching_poly(const GameWorldRenderer::GenericPolyRenderable& poly_to_find)
    {
        const auto range = renderable_index.equal_range(PolyMatchKey(poly_to_find));
        for (auto it = range.first; it != range.second; ++it) {
            auto& check = renderables[it->second];
            if (!(check.map_id == poly_to_find.map_id
                  && check.col == poly_to_find.col
                  && check.filled == poly_to_find.filled
                  && check.points.size() == poly_to_find.points.size()))
                continue;
            bool same = true;
            for (size_t i = 0; i < check.points.size(); i++) {
                if (check.points[i] != poly_to_find.points[i]) { same = false; break; }
            }
            if (same) {
                renderable_index.erase(it);
                return &check;
            }
        }
        return nullptr;
    }

    bool AddPolyToDevice(GameWorldRenderer::GenericPolyRenderable& poly, IDirect3DDevice9* device)
    {
        auto& vertices = poly.vertices;
        if (poly.vertices_processed == vertices.size())
            return true;
        const GW::PathingMapArray* pathing_map = GW::Map::GetPathingMap();
        if (!pathing_map || pathing_map->size() == 0)
            return false;
        const uint32_t num_planes = static_cast<uint32_t>(pathing_map->size());

        if (poly.filled) {
            std::vector<uint32_t> candidate_planes;
            for (const auto& pt : poly.points) {
                if (std::ranges::find(candidate_planes, pt.zplane) == candidate_planes.end())
                    candidate_planes.push_back(pt.zplane);
            }
            for (size_t i = poly.vertices_processed; i < vertices.size(); i++, poly.vertices_processed++)
                vertices[i].z = TerrainDrape::HighestZOnPlanes(vertices[i].x, vertices[i].y, candidate_planes);
        }
        else {
            auto* nav = PathfindingWindow::GetResidentNavMesh();
            GW::GamePos seed_pos = poly.points.empty() ? GW::GamePos{} : poly.points.front();
            float prev = TerrainDrape::QueryAltAt(seed_pos.x, seed_pos.y, seed_pos.zplane);
            if (prev == 0.f) prev = TerrainDrape::ClosestZ(seed_pos.x, seed_pos.y, num_planes, -1.0e9f);
            const float seed = prev;
            for (size_t i = poly.vertices_processed; i < vertices.size(); i++, poly.vertices_processed++) {
                if (i == poly.centre_count) prev = seed;
                float z;
                if (nav) {
                    z = nav->DrapeHeightAt(vertices[i].x, vertices[i].y, prev);
                    if (z == ALTITUDE_UNKNOWN) z = prev;
                }
                else {
                    z = TerrainDrape::ClosestZ(vertices[i].x, vertices[i].y, num_planes, prev);
                }
                if (z != ALTITUDE_UNKNOWN) prev = z;
                vertices[i].z = z;
            }
        }

        float fill = ALTITUDE_UNKNOWN;
        for (const auto& v : vertices)
            if (v.z != ALTITUDE_UNKNOWN) { fill = v.z; break; }
        if (fill != ALTITUDE_UNKNOWN) {
            float last = fill;
            for (auto& v : vertices) {
                if (v.z == ALTITUDE_UNKNOWN) v.z = last;
                else last = v.z;
            }
            for (auto& v : vertices) v.z -= z_lift;
        }

        if (vertices.empty())
            return true;
        if (poly.vb) {
            D3DVERTEXBUFFER_DESC desc{};
            poly.vb->GetDesc(&desc);
            if (static_cast<size_t>(desc.Size) < vertices.size() * sizeof(D3DVertex)) {
                poly.vb->Release();
                poly.vb = nullptr;
            }
        }
        if (!poly.vb) {
            const auto create_res = device->CreateVertexBuffer(vertices.size() * sizeof(D3DVertex), D3DUSAGE_WRITEONLY, D3DFVF_CUSTOMVERTEX, D3DPOOL_MANAGED, &poly.vb, nullptr);
            if (create_res != S_OK) {
                poly.vb = nullptr;
                return false;
            }
        }

        void* mem_loc = nullptr;
        const auto res = poly.vb->Lock(0, vertices.size() * sizeof(D3DVertex), &mem_loc, 0);
        if (res != S_OK || !mem_loc) {
            poly.vb->Release();
            poly.vb = nullptr;
            return false;
        }

        memcpy(mem_loc, vertices.data(), vertices.size() * sizeof(D3DVertex));
        poly.vb->Unlock();
        return true;
    }
}

GameWorldRenderer::GenericPolyRenderable::GenericPolyRenderable(
    const GW::Constants::MapID map_id,
    const std::vector<GW::GamePos>& points,
    const unsigned int col,
    const bool filled) noexcept
    : map_id(map_id),
      col(col),
      points(points),
      filled(filled) {}

GameWorldRenderer::GenericPolyRenderable::~GenericPolyRenderable() noexcept
{
    if (vb != nullptr) {
        vb->Release();
        vb = nullptr;
    }
}

bool GameWorldRenderer::GenericPolyRenderable::Prepare(IDirect3DDevice9* device)
{
    if (thickness > 0 && from_player_pos && points.size() >= 2) {
        const auto player = GW::Agents::GetControlledCharacter();
        if (player && (!anchored || player->pos.x != anchor_x || player->pos.y != anchor_y)) {
            anchor_x = player->pos.x;
            anchor_y = player->pos.y;
            anchored = true;
            points.front().x = anchor_x;
            points.front().y = anchor_y;
            vertices.clear();
            vertices_processed = 0;
        }
    }
    const bool thick_outline = vertices.empty() && thickness > 0 && !filled;
    if (vertices.empty()) {
        if (filled && points.size() >= 3) {
            std::vector<GW::GamePos> lerp_points{};
            for (size_t i = 0; i < points.size(); i++) {
                if (!lerp_points.empty() && lerp_steps_per_line > 0) {
                    for (auto j = 1u; j < lerp_steps_per_line; j++) {
                        const float div = static_cast<float>(j) / static_cast<float>(lerp_steps_per_line);
                        auto split = lerp(points[i], points[i - 1], div);
                        lerp_points.emplace_back(split.x, split.y, points[i].zplane);
                    }
                }
                lerp_points.push_back(points[i]);
            }
            const std::vector<unsigned> indices = mapbox::earcut<unsigned>(std::vector{{lerp_points}});
            for (size_t i = 0; i < indices.size(); i++) {
                const auto& pt = lerp_points[indices[i]];
                vertices.emplace_back(pt.x, pt.y, ALTITUDE_UNKNOWN, col);
            }
        }
        else {
            constexpr float sample_spacing = 50.f;
            for (size_t i = 0; i < points.size(); i++) {
                const auto& pt = points[i];
                if (!vertices.empty()) {
                    const float dx = points[i].x - points[i - 1].x, dy = points[i].y - points[i - 1].y;
                    const auto steps = std::max(lerp_steps_per_line, static_cast<unsigned>(std::sqrt(dx * dx + dy * dy) / sample_spacing));
                    for (auto j = 1u; j < steps; j++) {
                        const auto div = static_cast<float>(j) / static_cast<float>(steps);
                        const auto split = lerp(points[i], points[i - 1], div);
                        vertices.emplace_back(split.x, split.y, ALTITUDE_UNKNOWN, col);
                    }
                }
                vertices.emplace_back(pt.x, pt.y, ALTITUDE_UNKNOWN, col);
            }
        }
    }

    if (thick_outline) {
        const auto strip = D3DThickPolyline(vertices, static_cast<float>(thickness));
        centre_count = vertices.size();
        vertices.insert(vertices.end(), strip.begin(), strip.end());
    }

    if (!AddPolyToDevice(*this, device))
        return false;
    return true;
}

void GameWorldRenderer::GenericPolyRenderable::Draw(IDirect3DDevice9* device)
{
    if (!Prepare(device))
        return;

    if (from_player_pos && thickness == 0 && vertices.size() > 1) {
        // Re-anchor on any movement: a distance threshold leaves the start trailing the player, which reads as jitter.
        const auto player = GW::Agents::GetControlledCharacter();
        if (player && (!anchored || player->pos.x != anchor_x || player->pos.y != anchor_y)) {
            anchor_x = player->pos.x;
            anchor_y = player->pos.y;
            anchored = true;
            const float ex = vertices.back().x, ey = vertices.back().y;
            const GW::PathingMapArray* pathing_map = GW::Map::GetPathingMap();
            const uint32_t num_planes = pathing_map ? static_cast<uint32_t>(pathing_map->size()) : 0;
            const size_t last = vertices.size() - 1;
            auto* nav = PathfindingWindow::GetResidentNavMesh();
            float prev = player->z;
            for (size_t j = 0; j <= last; ++j) {
                const float t = static_cast<float>(j) / static_cast<float>(last);
                const float sx = player->pos.x + (ex - player->pos.x) * t;
                const float sy = player->pos.y + (ey - player->pos.y) * t;
                float z;
                if (nav) {
                    z = nav->DrapeHeightAt(sx, sy, prev);
                    if (z == ALTITUDE_UNKNOWN) z = prev;
                }
                else {
                    z = num_planes ? TerrainDrape::ClosestZ(sx, sy, num_planes, prev) : ALTITUDE_UNKNOWN;
                }
                if (z != ALTITUDE_UNKNOWN) prev = z; else z = prev;
                vertices[j].x = sx;
                vertices[j].y = sy;
                vertices[j].z = z - z_lift;
            }

            void* mem_loc = nullptr;
            // Not D3DLOCK_DISCARD: it needs D3DUSAGE_DYNAMIC, and this buffer is MANAGED.
            auto res = vb->Lock(0, vertices.size() * sizeof(D3DVertex), &mem_loc, 0);
            if (res == S_OK) {
                memcpy(mem_loc, vertices.data(), vertices.size() * sizeof(D3DVertex));
                vb->Unlock();
            }
        }
    }

    if (device->SetStreamSource(0, vb, 0, sizeof(D3DVertex)) != D3D_OK) {
        return;
    }

    const float dotted_constant[4] = {use_dotted_effect ? 1.f : 0.f, 0.f, 0.f, 0.f};
    if (device->SetPixelShaderConstantF(5, dotted_constant, 1) != D3D_OK) {
        Log::Error("GameWorldRenderer: unable to SetPixelShaderConstantF#3, aborting render.");
        return;
    }

    if (filled) {
        if (vertices.size() >= 3) device->DrawPrimitive(D3DPT_TRIANGLELIST, 0, vertices.size() / 3);
    }
    else if (thickness > 0) {
        const auto strip_count = vertices.size() - std::min(centre_count, vertices.size());
        if (strip_count >= 3) device->DrawPrimitive(D3DPT_TRIANGLELIST, centre_count, strip_count / 3);
        D3DVIEWPORT9 viewport{};
        if (centre_count >= 2 && device->GetViewport(&viewport) == D3D_OK) {
            const auto pixels_per_gwinch_at_unit_distance = static_cast<float>(viewport.Height) / (2.f * std::tan(GW::Render::GetFieldOfView() * .5f));
            const float min_line[4] = {1.f, static_cast<float>(thickness), pixels_per_gwinch_at_unit_distance, 0.f};
            device->SetPixelShaderConstantF(4, min_line, 1);
            device->DrawPrimitive(D3DPT_LINESTRIP, 0, centre_count - 1);
            constexpr float off[4] = {};
            device->SetPixelShaderConstantF(4, off, 1);
        }
    }
    else if (vertices.size() >= 2) {
        device->DrawPrimitive(D3DPT_LINESTRIP, 0, vertices.size() - 1);
    }
}

bool GameWorldRenderer::PrepareRenderables(IDirect3DDevice9* device, std::vector<GenericPolyRenderable>& renderables)
{
    const auto drape_timer = TIMER_INIT();
    for (auto& renderable : renderables) {
        if (renderable.vb == nullptr && TIMER_DIFF(drape_timer) < 2) renderable.Prepare(device);
    }
    return std::ranges::all_of(renderables, [](const auto& renderable) { return renderable.vb != nullptr; });
}

void GameWorldRenderer::DrawRenderablesInWorld(IDirect3DDevice9* device, std::vector<GenericPolyRenderable>& renderables)
{
    if (renderables.empty()) return;
    if (!GameWorldCompositor::SetupPipeline(device, occlude_behind_terrain, render_max_distance, fog_factor)) return;

    const auto drape_timer = TIMER_INIT();
    bool drape_budget_spent = false;
    for (auto& renderable : renderables) {
        if (renderable.vb == nullptr) {
            if (drape_budget_spent) continue;
            renderable.Draw(device);
            if (TIMER_DIFF(drape_timer) >= 2) drape_budget_spent = true;
        }
        else {
            renderable.Draw(device);
        }
    }
}

void GameWorldRenderer::UpdateCompositorRegistration()
{
    if (render_under_ui && !compositor_token) {
        compositor_token = GameWorldCompositor::RegisterDraw(&GameWorldRenderer::DrawInWorld);
    }
    else if (!render_under_ui && compositor_token) {
        GameWorldCompositor::UnregisterDraw(compositor_token);
        compositor_token = 0;
    }
}

void GameWorldRenderer::DrawInWorld(IDirect3DDevice9* device)
{
    ApplyPendingNavmeshClear();
    if (GW::UI::GetIsWorldMapShowing()) {
        return;
    }
    if (need_sync_markers) {
        SyncAllMarkers();
    }
    StepNavmeshBatchBuild();
    if (renderables.empty() && navmesh_batch.verts.empty()) {
        return;
    }

    if (GameWorldCompositor::SetupPipeline(device, occlude_behind_terrain, render_max_distance, fog_factor)) {
        const auto map_id = GW::Map::GetMapID();
        renderables_mutex.lock();

        // QueryAltitude cannot run off the game thread, so first-time draping is spread across frames.
        const auto drape_timer = TIMER_INIT();
        bool drape_budget_spent = false;

        auto draw_renderables = [&] {
            for (auto& renderable : renderables) {
                if (renderable.map_id != map_id) continue;
                if (renderable.vb == nullptr) {
                    if (drape_budget_spent) continue;
                    renderable.Draw(device);
                    if (TIMER_DIFF(drape_timer) >= 2) drape_budget_spent = true;
                }
                else {
                    renderable.Draw(device);
                }
            }
            DrawNavmeshBatch(device, map_id);
        };

        draw_renderables();
        renderables_mutex.unlock();
    }
}

void GameWorldRenderer::Render(IDirect3DDevice9* device)
{
    if (render_under_ui && GameWorldCompositor::IsActive()) {
        return;
    }
    const D3DStateGuard state_guard(device);
    DrawInWorld(device);
}

void GameWorldRenderer::RegisterSettings(ToolboxModule* module)
{
    SettingsRegistry::RegisterField(module, "render_max_distance", &render_max_distance);
    SettingsRegistry::RegisterField(module, "lerp_steps_per_line", &lerp_steps_per_line);
    SettingsRegistry::RegisterField(module, "fog_factor", &fog_factor);
    SettingsRegistry::RegisterField(module, "occlude_behind_terrain", &occlude_behind_terrain);
    SettingsRegistry::RegisterField(module, "render_under_ui", &render_under_ui);
    SettingsRegistry::RegisterField(module, "z_lift", &z_lift);
}

void GameWorldRenderer::OnSettingsLoaded()
{
    render_max_distance = std::max(render_max_distance, 10.0f);
    fog_factor = std::clamp(fog_factor, 0.0f, 1.0f);
    z_lift = std::clamp(z_lift, 0.0f, 200.0f);
    need_sync_markers = true;
    UpdateCompositorRegistration();
}

void GameWorldRenderer::DrawSettings()
{
    const auto red = ImGui::ColorConvertU32ToFloat4(Colors::Red());
    ImGui::TextColored(red, "Warning: This is a beta feature.");
    ImGui::Text("Note: custom markers are only rendered in-game if the option is enabled for a particular marker (check settings).");
    ImGui::DragFloat("Maximum render distance", &render_max_distance, 5.f, 0.f, 10000.f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::ShowHelp("Maximum distance to render custom markers on the in-game terrain.");
    need_sync_markers |= ImGui::DragInt("Interpolation granularity", reinterpret_cast<int*>(&lerp_steps_per_line), 1.0f, 0, 100, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::ShowHelp("Number of points to interpolate. Affects smoothness of rendering.");
    ImGui::DragFloat("Fog factor", &fog_factor, 0.1f, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::ShowHelp("Scales from 0.0 (disabled) to 1.0");
    if (ImGui::DragFloat("Height lift", &z_lift, 0.5f, 0.f, 200.f, "%.1f", ImGuiSliderFlags_AlwaysClamp)) {
        renderables_mutex.lock();
        renderables.clear();
        renderables_mutex.unlock();
        need_sync_markers = true;
    }
    ImGui::ShowHelp("Raise quest paths and other in-world overlays above the surface they're draped on, so they draw on top of the terrain instead of z-fighting it.");

    if (ImGui::Checkbox("Render under game UI", &render_under_ui)) {
        UpdateCompositorRegistration();
    }
    ImGui::ShowHelp("Draw overlays beneath the in-game UI (menus, party window, etc.) instead of on top.\n"
                    "Experimental: hooks GW's UI render pass. Turn off to restore the original on-top drawing.");
    if (render_under_ui) {
        GameWorldCompositor::DrawStatus();
    }

    ImGui::Checkbox("Occlude behind terrain", &occlude_behind_terrain);
    ImGui::ShowHelp("Hide overlays behind walls, buildings and terrain using the game's depth buffer.");
}

void GameWorldRenderer::TriggerSyncAllMarkers()
{
    need_sync_markers = true;
}

void GameWorldRenderer::SetNavmeshWorldMapLineWidth(const ShapeGeometry::LineWidth& width)
{
    navmesh_world_map_line_width = width;
}

const ShapeGeometry::LineWidth& GameWorldRenderer::GetNavmeshWorldMapLineWidth()
{
    return navmesh_world_map_line_width;
}

void GameWorldRenderer::SetNavmeshLines(GW::Constants::MapID map_id, std::vector<BatchedLine> lines)
{
    ApplyPendingNavmeshClear();
    auto& b = navmesh_batch;
    b.pending_map = map_id;
    b.lines = std::move(lines);
    b.staging.clear();
    b.build_cursor = 0;
    b.building = true;
    navmesh_batch_capped_warned = false;
}

void GameWorldRenderer::SetNavmeshSampleSpacing(float gw)
{
    navmesh_sample_spacing = std::max(1.f, gw);
}

void GameWorldRenderer::RedrapeNavmesh()
{
    ApplyPendingNavmeshClear();
    auto& b = navmesh_batch;
    if (b.lines.empty()) return;
    b.pending_map = b.map_id;
    b.staging.clear();
    b.build_cursor = 0;
    b.building = true;
    navmesh_batch_capped_warned = false;
}

void GameWorldRenderer::SetNavmeshWorldMapLines(GW::Constants::MapID map_id, std::vector<BatchedLine> lines)
{
    ApplyPendingNavmeshClear();
    navmesh_worldmap_lines = std::move(lines);
    navmesh_worldmap_map = map_id;
}

void GameWorldRenderer::ClearNavmeshLines()
{
    navmesh_clear_requested = false;
    if (navmesh_batch.vb) navmesh_batch.vb->Release();
    navmesh_batch = {};
    decltype(navmesh_worldmap_lines){}.swap(navmesh_worldmap_lines);
    navmesh_worldmap_map = GW::Constants::MapID::None;
}

void GameWorldRenderer::RequestClearNavmeshLines()
{
    navmesh_clear_requested = true;
}

const std::vector<GameWorldRenderer::BatchedLine>& GameWorldRenderer::GetNavmeshWorldMapLines() { return navmesh_worldmap_lines; }
GW::Constants::MapID GameWorldRenderer::GetNavmeshWorldMapMapId() { return navmesh_worldmap_map; }
float GameWorldRenderer::GetRenderMaxDistance() { return render_max_distance; }
bool GameWorldRenderer::GetOccludeBehindTerrain() { return occlude_behind_terrain; }

void GameWorldRenderer::Terminate()
{
    if (compositor_token) {
        GameWorldCompositor::UnregisterDraw(compositor_token);
        compositor_token = 0;
    }
    renderables.clear();
    ClearNavmeshLines();
    ToolboxModule::Terminate();
}

void GameWorldRenderer::SyncAllMarkers()
{
    renderables_mutex.lock();
    renderable_index.clear();
    renderable_index.reserve(renderables.size());
    for (size_t i = 0; i < renderables.size(); i++)
        renderable_index.emplace(PolyMatchKey(renderables[i]), i);

    auto lines = SyncLines();
    auto polys = SyncPolys();
    auto markers = SyncMarkers();
    renderable_index.clear();

    renderables.clear();
    renderables.reserve(lines.size() + polys.size() + markers.size());

    for (auto& line : lines) {
        renderables.push_back(std::move(line));
    }
    for (auto& poly : polys) {
        renderables.push_back(std::move(poly));
    }
    for (auto& marker : markers) {
        renderables.push_back(std::move(marker));
    }
    renderables_mutex.unlock();
    need_sync_markers = false;
}

GameWorldRenderer::RenderableVectors GameWorldRenderer::SyncLines()
{
    const auto& lines = Minimap::Instance().custom_renderer.GetLines();

    const auto map_id = GW::Map::GetMapID();

    RenderableVectors out;
    out.reserve(lines.size());
    for (const auto line : lines) {
        if (!(line->draw_on_terrain && line->visible)) {
            continue;
        }
        if (!(line->map == map_id || line->map == GW::Constants::MapID::None))
            continue;
        if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost && map_id == GW::Constants::MapID::Domain_of_Anguish && !line->draw_everywhere) {
            continue;
        }
        std::vector points = {line->p1, line->p2};

        auto poly_to_add = GenericPolyRenderable(line->map, points, line->color, false);

        poly_to_add.from_player_pos = line->from_player_pos;
        poly_to_add.use_dotted_effect = line->created_by_toolbox && line->dotted;

        if (const auto found = find_matching_poly(poly_to_add)) {
            found->from_player_pos = poly_to_add.from_player_pos;
            found->use_dotted_effect = poly_to_add.use_dotted_effect;
            out.emplace_back(std::move(*found));
        }
        else {
            out.emplace_back(std::move(poly_to_add));
        }
    }
    return out;
}

GameWorldRenderer::RenderableVectors GameWorldRenderer::SyncPolys()
{
    const auto& polys = Minimap::Instance().custom_renderer.GetPolys();
    RenderableVectors out;

    const auto map_id = GW::Map::GetMapID();

    out.reserve(polys.size());
    for (const auto& poly : polys) {
        if (!(poly.draw_on_terrain && poly.visible && poly.points.size())) {
            continue;
        }
        if (!(poly.map == map_id || poly.map == GW::Constants::MapID::None))
            continue;
        if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost && map_id == GW::Constants::MapID::Domain_of_Anguish) {
            continue;
        }
        const std::vector<GW::GamePos> pts(poly.points.begin(), poly.points.end());

        auto poly_to_add = GenericPolyRenderable(poly.map, pts, poly.color, poly.filled);

        if (const auto found = find_matching_poly(poly_to_add)) {
            out.emplace_back(std::move(*found));
        }
        else {
            out.emplace_back(std::move(poly_to_add));
        }
    }
    return out;
}

GameWorldRenderer::RenderableVectors GameWorldRenderer::SyncMarkers()
{
    const auto& markers = Minimap::Instance().custom_renderer.GetMarkers();

    const auto map_id = GW::Map::GetMapID();

    RenderableVectors out;
    out.reserve(markers.size());
    for (const auto& marker : markers) {
        if (!(marker.draw_on_terrain && marker.visible)) {
            continue;
        }
        if (!(marker.map == map_id || marker.map == GW::Constants::MapID::None)) {
            continue;
        }
        if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost && map_id == GW::Constants::MapID::Domain_of_Anguish) {
            continue;
        }

        auto points = circular_points_from_marker(marker.pos, marker.size);

        const auto color = (marker.color & IM_COL32_A_MASK) == 0 ? CustomRenderer::color : marker.color;

        auto poly_to_add = GenericPolyRenderable(marker.map, points, color, marker.IsFilled());

        auto found = find_matching_poly(poly_to_add);

        if (found) {
            out.emplace_back(std::move(*found));
        }
        else {
            out.emplace_back(std::move(poly_to_add));
        }
    }
    return out;
}

// ===========================================================================
// ToolboxModule lifecycle (own settings section / JSON file, separate from Minimap)
// ===========================================================================

void GameWorldRenderer::Initialize()
{
    ToolboxModule::Initialize();
    RegisterSettings(this);
    UpdateCompositorRegistration();
}

void GameWorldRenderer::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxModule::LoadSettings(doc, legacy);
    OnSettingsLoaded();
}

void GameWorldRenderer::DrawSettingsInternal()
{
    DrawSettings();
}

void GameWorldRenderer::SignalTerminate()
{
    if (compositor_token) {
        GameWorldCompositor::UnregisterDraw(compositor_token);
        compositor_token = 0;
    }
}
