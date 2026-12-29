#pragma once

#include <Windows/EnvironmentAndLighting/MapModels.h>
#include <Windows/EnvironmentAndLighting/View.h>

namespace EnvironmentAndLighting::CasterCache {
    struct TerrainField {
        IDirect3DTexture9* texture = nullptr;
        std::array<float, 8> constants{};
    };

    using CasterFilter = std::function<bool(const Vector3& center, float radius)>;

    void BeginFrame(GW::Constants::MapID map_id);
    [[nodiscard]] bool GetTerrainField(IDirect3DDevice9* device, TerrainField* field);
    // A light's own model, such as a fire's logs around its flames, is passed as light_source and casts no shadow from it.
    void Draw(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted, float terrain_bias = 0.f, const CasterFilter& animated_elsewhere = {}, uint64_t light_source = 0, bool solid_only = false);
    void DrawAnimated(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted);
    void DrawAgents(IDirect3DDevice9* device, const std::array<float, 16>& clip, const MapModels::AgentFilter& wanted);
    // Draws the game's own cloth draw that is about to run, cut out by its bound texture; its vertices are in world space.
    void DrawCurrentCloth(IDirect3DDevice9* device, const std::array<float, 16>& clip, const DrawBatch& batch);
    void ReleaseDeviceResources();
    void Release();
} // namespace EnvironmentAndLighting::CasterCache
