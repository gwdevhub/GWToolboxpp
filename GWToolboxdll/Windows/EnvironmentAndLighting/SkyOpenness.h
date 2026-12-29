#pragma once

namespace EnvironmentAndLighting::SkyOpenness {
    void BeginFrame(GW::Constants::MapID map_id, bool wanted, float outdoor_level, bool adapt);
    void Measure(IDirect3DDevice9* device, const Vector3& light);
    [[nodiscard]] float GetOpenness();
    [[nodiscard]] float GetSkyShare();
    [[nodiscard]] float GetLightShare();
    [[nodiscard]] bool IsRoofed();
    [[nodiscard]] float GetExposure();
    void ReleaseDeviceResources();
} // namespace EnvironmentAndLighting::SkyOpenness
