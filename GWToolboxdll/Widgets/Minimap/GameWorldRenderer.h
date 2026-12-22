#pragma once

#include <Utils/ShapeGeometry.h>

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/GamePos.h>
#include <D3DContainers.h>
#include <ToolboxModule.h>

class GameWorldRenderer : public ToolboxModule {
    GameWorldRenderer() = default;
    ~GameWorldRenderer() override = default;

public:
    static GameWorldRenderer& Instance()
    {
        static GameWorldRenderer instance;
        return instance;
    }

    class GenericPolyRenderable {
    public:
        GenericPolyRenderable(GW::Constants::MapID map_id, const std::vector<GW::GamePos>& points, unsigned int col, bool filled) noexcept;
        ~GenericPolyRenderable() noexcept;

        GenericPolyRenderable(const GenericPolyRenderable& other) = delete;

        GenericPolyRenderable(GenericPolyRenderable&& other) noexcept
            : map_id(other.map_id), col(other.col)
            , filled(other.filled)
            , thickness(other.thickness)
            , from_player_pos(other.from_player_pos)
            , use_dotted_effect(other.use_dotted_effect)
            , vertices_processed(other.vertices_processed)
            , centre_count(other.centre_count)
            , anchor_x(other.anchor_x)
            , anchor_y(other.anchor_y)
            , anchored(other.anchored)
            , vb(other.vb)
        {
            other.vb = nullptr;
            points = std::move(other.points);
            other.points.clear();
            vertices = std::move(other.vertices);
            other.vertices.clear();
        }

        GenericPolyRenderable& operator=(const GenericPolyRenderable& other) = delete;

        GenericPolyRenderable& operator=(GenericPolyRenderable&& other) noexcept
        {
            if (vb && vb != other.vb) {
                vb->Release();
            }
            vb = other.vb; // Move the buffer!
            other.vb = nullptr;
            points = std::move(other.points);
            vertices = std::move(other.vertices);

            map_id = other.map_id;
            col = other.col;
            filled = other.filled;
            thickness = other.thickness;
            vertices_processed = other.vertices_processed;
            centre_count = other.centre_count;
            from_player_pos = other.from_player_pos;
            use_dotted_effect = other.use_dotted_effect;
            anchor_x = other.anchor_x;
            anchor_y = other.anchor_y;
            anchored = other.anchored;

            return *this;
        }

        bool Prepare(IDirect3DDevice9* device);
        void Draw(IDirect3DDevice9* device);
        GW::Constants::MapID map_id{};
        unsigned int col = 0u;
        std::vector<GW::GamePos> points{};
        std::vector<D3DVertex> vertices{};
        bool filled = false;
        uint32_t thickness = 0;
        bool from_player_pos = false;
        bool use_dotted_effect = false;
        unsigned int vertices_processed = 0u;
        size_t centre_count = 0;
        // Player position this from_player_pos line was last re-anchored to; skips the re-drape while standing still.
        float anchor_x = 0.f;
        float anchor_y = 0.f;
        bool anchored = false;
        IDirect3DVertexBuffer9* vb = nullptr;
    };

    using RenderableVectors = std::vector<GenericPolyRenderable>;

    // ToolboxModule
    [[nodiscard]] const char* Name() const override { return "In-game rendering"; }
    [[nodiscard]] const char* Description() const override
    {
        return "Draws custom markers, lines and polygons into the 3D game world - occluded by terrain and drawn under the in-game UI.";
    }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CUBES; }
    void Initialize() override;
    void SignalTerminate() override;
    void Terminate() override;
    void LoadSettings(SettingsDoc& doc, ToolboxIni* legacy) override;
    void DrawSettingsInternal() override;

    // Rendering entry points. State is file-static (single instance), so these stay static
    // and are called directly from the render hooks and from the marker data sources.
    static void Render(IDirect3DDevice9* device);
    static void TriggerSyncAllMarkers();
    static void DrawRenderablesInWorld(IDirect3DDevice9* device, std::vector<GenericPolyRenderable>& renderables);
    static bool PrepareRenderables(IDirect3DDevice9* device, std::vector<GenericPolyRenderable>& renderables);

    struct BatchedLine {
        GW::GamePos a, b;
        unsigned int color;
    };
    // Near subset (range-culled): surface-draped and drawn in-world as one batched VB.
    static void SetNavmeshLines(GW::Constants::MapID map_id, std::vector<BatchedLine> lines);
    // gw between surface samples when draping overlay edges (smaller = hugs the floor closer, more verts).
    static void SetNavmeshSampleSpacing(float gw);
    // Re-drape the current edge set with the latest sample spacing (no re-cull). Call after SetNavmeshSampleSpacing.
    static void RedrapeNavmesh();
    // Full mesh for the 2D top-down M-key world map: not draped, redrawn flat by WorldMapWidget (game coords -> map).
    static void SetNavmeshWorldMapLines(GW::Constants::MapID map_id, std::vector<BatchedLine> lines);
    static void ClearNavmeshLines();
    static void RequestClearNavmeshLines();
    static const std::vector<BatchedLine>& GetNavmeshWorldMapLines();
    static GW::Constants::MapID GetNavmeshWorldMapMapId();
    static void SetNavmeshWorldMapLineWidth(const ShapeGeometry::LineWidth& width);
    static const ShapeGeometry::LineWidth& GetNavmeshWorldMapLineWidth();
    // Max in-world render distance (game units) — the shared "Maximum render distance" for terrain overlays.
    static float GetRenderMaxDistance();

    // Shared "Occlude behind terrain" configuration, so other in-world overlays (e.g. Danger Rings) test
    // against the scene depth buffer identically and occlusion is controlled from one place (these settings).
    static bool GetOccludeBehindTerrain();

private:
    static void RegisterSettings(ToolboxModule* module);
    static void OnSettingsLoaded();
    static void DrawSettings();
    static RenderableVectors SyncLines();
    static RenderableVectors SyncPolys();
    static RenderableVectors SyncMarkers();
    static void SyncAllMarkers();
    // Draws the markers into the world (compositor callback / on-top fallback).
    static void DrawInWorld(IDirect3DDevice9* device);
    // Register/unregister our under-UI draw with the shared compositor based on render_under_ui.
    static void UpdateCompositorRegistration();
};
