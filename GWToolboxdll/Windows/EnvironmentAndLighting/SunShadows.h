#pragma once

#include <Windows/EnvironmentAndLighting/Environment.h>
#include <Windows/EnvironmentAndLighting/Lights.h>
#include <Windows/EnvironmentAndLighting/View.h>

namespace EnvironmentAndLighting {
    struct ShadowSettings {
        bool enabled = true;
        float strength = .6f;
        float distance = 2400.f;
        bool characters = true;
        float character_distance = 900.f;
        bool replace_native = true;
        bool high_resolution = true;
        bool light_shadows = true;
        float shade_tint = 1.f;
        float contact_hardening = 1.f;
    };

    namespace SunShadows {
        void BeginFrame(const ShadowSettings& settings, const EnvironmentState& environment, const CameraBasis* camera);
        void Observe(IDirect3DDevice9* device, bool scene_depth);
        [[nodiscard]] bool GetDrawnCamera(CameraBasis* camera);
        [[nodiscard]] bool HidesNativeShadow(const DrawSetup& state);
        void DrawCloth(IDirect3DDevice9* device, const DrawBatch& batch, const Vector3& center, bool worn);
        [[nodiscard]] IDirect3DPixelShader9* TerrainWithoutBakedShadow(IDirect3DDevice9* device, IDirect3DPixelShader9* shader);
        bool Apply(IDirect3DDevice9* device, const CameraBasis& camera, IDirect3DTexture9* depth, IDirect3DTexture9* water_depth, UINT width, UINT height, IDirect3DTexture9* coarse, IDirect3DSurface9* coarse_surface, float depth_scale, float depth_offset);
        void PrepareLightShadows(IDirect3DDevice9* device, const PointLight* lights, size_t count);
        bool LightShadowFor(const CameraBasis& camera, const Vector3& position, std::array<float, 12>* constants);
        void ReleaseDeviceResources();
        [[nodiscard]] bool Prepare(IDirect3DDevice9* device);
        void Release();

        [[nodiscard]] bool IsActive();
        // What a fully shadowed pixel is multiplied by; the light mask holds only how shadowed each pixel is.
        [[nodiscard]] Vector3 ShadeColor();
        [[nodiscard]] size_t GetLightShadowCount();
    } // namespace SunShadows
} // namespace EnvironmentAndLighting
