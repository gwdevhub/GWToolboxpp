#include "stdafx.h"

#include <Windows/EnvironmentAndLighting/D3DResources.h>
#include <Windows/EnvironmentAndLighting/FlameLights.h>
#include <Windows/EnvironmentAndLighting/Glow.h>

#include "Shaders/glow_ps.h"
#include "Shaders/additive_marker_ps.h"
#include "Shaders/opaque_marker_ps.h"
#include "Shaders/lamp_ps.h"

namespace EnvironmentAndLighting::Glow {
    namespace {
        LightSettings settings;
        bool active = false, blooms = false, captured = false, failed = false;
        RenderTexture radiance, blur_a, blur_b;
        IDirect3DPixelShader9* shader = nullptr;
        IDirect3DPixelShader9* lamp_shader = nullptr;
        IDirect3DPixelShader9* additive_marker_shader = nullptr;
        IDirect3DPixelShader9* opaque_marker_shader = nullptr;

        bool CreateTarget(IDirect3DDevice9* device, const UINT width, const UINT height, RenderTexture* target)
        {
            return target->Create(device, width, height, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8);
        }

        bool EnsureResources(IDirect3DDevice9* device, const UINT width, const UINT height)
        {
            if (failed) return false;
            const auto quarter_width = std::max(width / 4, 1u), quarter_height = std::max(height / 4, 1u);
            const auto ready = CreateTarget(device, width, height, &radiance) &&
                               CreateTarget(device, quarter_width, quarter_height, &blur_a) && CreateTarget(device, quarter_width, quarter_height, &blur_b) &&
                               EnsurePixelShader(device, glow_ps, &shader) && EnsurePixelShader(device, lamp_ps, &lamp_shader) &&
                               EnsurePixelShader(device, additive_marker_ps, &additive_marker_shader) && EnsurePixelShader(device, opaque_marker_ps, &opaque_marker_shader);
            if (!ready) {
                ReleaseDeviceResources();
                failed = true;
            }
            return ready;
        }

        void BlurPass(IDirect3DDevice9* device, const RenderTexture& from, const RenderTexture& to, const float step_x, const float step_y, const float gain, const bool box = false)
        {
            device->SetRenderTarget(0, to.surface);
            device->SetTexture(0, from.texture);
            const std::array constants = {step_x / static_cast<float>(from.width), step_y / static_cast<float>(from.height), gain, box ? 1.f : 0.f};
            device->SetPixelShaderConstantF(0, constants.data(), 1);
            const auto quad = ScreenQuad(to.width, to.height);
            device->SetFVF(kScreenVertexFormat);
            device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad.data(), sizeof(ScreenVertex));
        }
    } // namespace

    void BeginFrame(const LightSettings& next, const bool renderer_active)
    {
        settings = next;
        active = renderer_active;
        blooms = settings.glow > 0.f;
        captured = false;
    }

    bool Prepare(IDirect3DDevice9* device, const UINT width, const UINT height) { return !active || EnsureResources(device, width, height); }

    bool Wants(IDirect3DDevice9* device, const DrawSetup& state, const UINT width, const UINT height, const bool emissive, const bool marker, const bool lamps)
    {
        // A footprint or a blob shadow only darkens the ground, so the game's own pixel under it is the daytime ground.
        const auto darkens = state.blends && (state.source == D3DBLEND_DESTCOLOR || state.source == D3DBLEND_ZERO);
        return active && !failed && (emissive || lamps || (marker && !darkens) || (blooms && FlameLights::IsAdditiveParticle(state))) && CoversScreen(device, width, height);
    }

    void Capture(IDirect3DDevice9* device, const UINT width, const UINT height, const std::function<void()>& draw, const bool marker, const bool lamps)
    {
        if (!EnsureResources(device, width, height)) return;
        DeviceState state(device);
        state.RenderTarget(radiance.surface);
        if (!captured) {
            const auto scissor = state.KeepRenderState(D3DRS_SCISSORTESTENABLE);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
            device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.f, 0);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissor);
            captured = true;
        }
        DWORD source = D3DBLEND_ONE, dest = D3DBLEND_ZERO;
        device->GetRenderState(D3DRS_SRCBLEND, &source);
        device->GetRenderState(D3DRS_DESTBLEND, &dest);
        const auto blends = state.KeepRenderState(D3DRS_ALPHABLENDENABLE);
        // The click-to-move arrow blends one to zero, so it is opaque however its texture's alpha reads.
        const auto opaque = !blends || (source == D3DBLEND_ONE && dest == D3DBLEND_ZERO);
        // An additive marker's alpha is its vertex colour's, flat over the whole quad, so it cannot say where the marker is.
        const auto additive = blends && source == D3DBLEND_ONE && dest == D3DBLEND_ONE;
        const auto brightens = blends && source == D3DBLEND_ONE;
        const auto mask = marker && !(brightens && !additive);
        const auto replaced_shader = lamps ? lamp_shader : !mask ? nullptr : opaque ? opaque_marker_shader : additive ? additive_marker_shader : nullptr;
        if (mask && opaque) {
            const auto alpha_test = state.KeepRenderState(D3DRS_ALPHATESTENABLE);
            const auto reference = alpha_test ? static_cast<float>(state.KeepRenderState(D3DRS_ALPHAREF) & 0xff) / 255.f : -1.f;
            const float constant[4] = {reference, 0, 0, 0};
            state.PixelConstants(0, constant, 1);
            state.RenderState(D3DRS_ALPHATESTENABLE, FALSE);
        }
        if (mask) {
            // A marker drawn in layers, such as the target ring, keeps the most any of its layers covers.
            constexpr std::pair<D3DRENDERSTATETYPE, DWORD> kMostCovered[] = {{D3DRS_ALPHABLENDENABLE, TRUE}, {D3DRS_SEPARATEALPHABLENDENABLE, FALSE}, {D3DRS_BLENDOP, D3DBLENDOP_MAX}};
            state.RenderStates(kMostCovered);
            // A marker already wrote its depth, so its second pass has to pass at equal depth.
            state.RenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        }
        state.RenderState(D3DRS_COLORWRITEENABLE, mask ? D3DCOLORWRITEENABLE_ALPHA : D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
        if (replaced_shader) state.PixelShader(replaced_shader);
        draw();
    }

    IDirect3DTexture9* Blur(IDirect3DDevice9* device)
    {
        if (!captured || !shader || !blooms) return nullptr;
        IDirect3DSurface9* scene = nullptr;
        if (FAILED(device->GetRenderTarget(0, &scene))) return nullptr;
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetPixelShader(shader);
        for (const auto filter : {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER}) device->SetSamplerState(0, filter, D3DTEXF_LINEAR);
        device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        BlurPass(device, radiance, blur_a, 1.f, 1.f, 1.f, true);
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
        for (auto* target : {&radiance, &blur_a, &blur_b}) target->Release();
        ReleaseObject(shader);
        ReleaseObject(lamp_shader);
        ReleaseObject(additive_marker_shader);
        ReleaseObject(opaque_marker_shader);
        captured = false;
        failed = false;
    }
} // namespace EnvironmentAndLighting::Glow
