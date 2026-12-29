#pragma once

namespace EnvironmentAndLighting::Gloss {
    void BeginFrame(bool active);
    [[nodiscard]] bool Prepare(IDirect3DDevice9* device, UINT width, UINT height);
    [[nodiscard]] bool Wants(IDirect3DDevice9* device, IDirect3DPixelShader9* shader);
    void Capture(IDirect3DDevice9* device, UINT width, UINT height, const std::function<void()>& draw);
    [[nodiscard]] IDirect3DTexture9* GetMask();
    void ReleaseDeviceResources();
} // namespace EnvironmentAndLighting::Gloss
