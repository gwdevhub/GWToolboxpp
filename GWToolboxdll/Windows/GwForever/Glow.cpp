#include "stdafx.h"

#include <Windows/GwForever/Glow.h>

#include "Shaders/glow_ps.h"

namespace GwForever::Glow {
    namespace {
        struct Target {
            IDirect3DTexture9* texture = nullptr;
            IDirect3DSurface9* surface = nullptr;
            UINT width = 0, height = 0;
        };

        LightSettings settings;
        bool active = false, blooms = false, captured = false, failed = false;
        Target radiance, half, blur_a, blur_b;
        IDirect3DPixelShader9* shader = nullptr;

        void ReleaseTarget(Target& target)
        {
            if (target.surface) target.surface->Release();
            if (target.texture) target.texture->Release();
            target = {};
        }

        bool CreateTarget(IDirect3DDevice9* device, const UINT width, const UINT height, Target* target)
        {
            if (target->surface && target->width == width && target->height == height) return true;
            ReleaseTarget(*target);
            if (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &target->texture, nullptr)) ||
                FAILED(target->texture->GetSurfaceLevel(0, &target->surface))) {
                ReleaseTarget(*target);
                return false;
            }
            target->width = width;
            target->height = height;
            return true;
        }

        bool EnsureResources(IDirect3DDevice9* device, const UINT width, const UINT height)
        {
            if (failed) return false;
            const auto quarter_width = std::max(width / 4, 1u), quarter_height = std::max(height / 4, 1u);
            const auto ready = CreateTarget(device, width, height, &radiance) && CreateTarget(device, std::max(width / 2, 1u), std::max(height / 2, 1u), &half) &&
                               CreateTarget(device, quarter_width, quarter_height, &blur_a) && CreateTarget(device, quarter_width, quarter_height, &blur_b) &&
                               (shader || SUCCEEDED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(glow_ps), &shader)));
            if (!ready) {
                ReleaseDeviceResources();
                failed = true;
            }
            return ready;
        }

        void DrawQuad(IDirect3DDevice9* device, const UINT width, const UINT height)
        {
            struct Vertex {
                float x, y, z, rhw, u, v;
            };
            const auto right = static_cast<float>(width) - .5f, bottom = static_cast<float>(height) - .5f;
            const Vertex quad[] = {{-.5f, -.5f, 0.f, 1.f, 0.f, 0.f}, {right, -.5f, 0.f, 1.f, 1.f, 0.f}, {-.5f, bottom, 0.f, 1.f, 0.f, 1.f}, {right, bottom, 0.f, 1.f, 1.f, 1.f}};
            device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
            device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex));
        }

        void BlurPass(IDirect3DDevice9* device, const Target& from, const Target& to, const float step_x, const float step_y, const float gain)
        {
            device->SetRenderTarget(0, to.surface);
            device->SetTexture(0, from.texture);
            const std::array constants = {step_x / static_cast<float>(from.width), step_y / static_cast<float>(from.height), gain, 0.f};
            device->SetPixelShaderConstantF(0, constants.data(), 1);
            DrawQuad(device, to.width, to.height);
        }
    } // namespace

    void BeginFrame(const LightSettings& next, const bool renderer_active)
    {
        settings = next;
        active = renderer_active;
        blooms = settings.glow > 0.f;
        captured = false;
    }

    bool Wants(IDirect3DDevice9* device, const UINT width, const UINT height, const bool emissive)
    {
        if (!active || failed || !(emissive || (blooms && FlameLights::IsAdditiveParticle(device)))) return false;
        D3DVIEWPORT9 viewport{};
        device->GetViewport(&viewport);
        return !viewport.X && !viewport.Y && viewport.Width == width && viewport.Height == height;
    }

    void Capture(IDirect3DDevice9* device, const UINT width, const UINT height, const std::function<void()>& draw)
    {
        if (!EnsureResources(device, width, height)) return;
        IDirect3DSurface9* game_target = nullptr;
        if (FAILED(device->GetRenderTarget(0, &game_target))) return;
        DWORD scissor = FALSE, color_write = 0;
        device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissor);
        device->GetRenderState(D3DRS_COLORWRITEENABLE, &color_write);
        device->SetRenderTarget(0, radiance.surface);
        if (!captured) {
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
            device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.f, 0);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissor);
            captured = true;
        }
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
        draw();
        device->SetRenderState(D3DRS_COLORWRITEENABLE, color_write);
        device->SetRenderTarget(0, game_target);
        game_target->Release();
    }

    IDirect3DTexture9* Blur(IDirect3DDevice9* device)
    {
        if (!captured || !shader || !blooms) return nullptr;
        IDirect3DSurface9* scene = nullptr;
        if (FAILED(device->GetRenderTarget(0, &scene))) return nullptr;
        device->StretchRect(radiance.surface, nullptr, half.surface, nullptr, D3DTEXF_LINEAR);
        device->StretchRect(half.surface, nullptr, blur_a.surface, nullptr, D3DTEXF_LINEAR);
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetPixelShader(shader);
        for (const auto filter : {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER}) device->SetSamplerState(0, filter, D3DTEXF_LINEAR);
        device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        BlurPass(device, blur_a, blur_b, 1.5f, 0.f, 1.f);
        BlurPass(device, blur_b, blur_a, 0.f, 1.5f, 1.f);
        BlurPass(device, blur_a, blur_b, 3.f, 0.f, 1.f);
        BlurPass(device, blur_b, blur_a, 0.f, 3.f, settings.glow * 1.6f);
        device->SetRenderTarget(0, scene);
        scene->Release();
        device->SetTexture(0, nullptr);
        return blur_a.texture;
    }

    IDirect3DTexture9* GetRadiance() { return captured ? radiance.texture : nullptr; }

    void ReleaseDeviceResources()
    {
        for (auto* target : {&radiance, &half, &blur_a, &blur_b}) ReleaseTarget(*target);
        if (shader) shader->Release();
        shader = nullptr;
        captured = false;
        failed = false;
    }
} // namespace GwForever::Glow
