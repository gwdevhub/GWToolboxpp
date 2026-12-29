#pragma once

#include <Windows/EnvironmentAndLighting/Environment.h>

namespace EnvironmentAndLighting::SkyTextures {
    enum class Id : uint8_t { Clouds, CloudVariants, Stars, Aurora, Count };

    void RequestBake();
    [[nodiscard]] bool IsBaking();
    [[nodiscard]] IDirect3DTexture9* Get(IDirect3DDevice9* device, Id id);
    // The aurora's texture is only uploaded where an aurora can appear.
    [[nodiscard]] bool UploadReady(IDirect3DDevice9* device, bool aurora);
    bool SampleCloudMass(const std::array<float, kCloudFamilyCount>& families, float u, float v, float* out);
    void ReleaseTextures();
} // namespace EnvironmentAndLighting::SkyTextures
