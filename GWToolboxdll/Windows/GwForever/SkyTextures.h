#pragma once

#include <Windows/GwForever/Environment.h>

namespace GwForever::SkyTextures {
    enum class Id : uint8_t { Clouds, CloudVariants, Stars, Aurora, Count };

    void RequestBake();
    [[nodiscard]] bool IsBaking();
    [[nodiscard]] IDirect3DTexture9* Get(IDirect3DDevice9* device, Id id);
    [[nodiscard]] bool UploadReady(IDirect3DDevice9* device);
    bool SampleCloudMass(const std::array<float, kCloudFamilyCount>& families, float u, float v, float* out);
    void ReleaseTextures();
} // namespace GwForever::SkyTextures
