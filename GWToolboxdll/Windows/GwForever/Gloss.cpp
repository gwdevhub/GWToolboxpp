#include "stdafx.h"

#include <Windows/GwForever/D3DResources.h>
#include <Windows/GwForever/Gloss.h>

namespace GwForever::Gloss {
    namespace {
        bool active = false, captured = false, failed = false;
        RenderTexture mask;

        constexpr std::array kRenderStates = {D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_COLORWRITEENABLE, D3DRS_FOGENABLE, D3DRS_SCISSORTESTENABLE};
        constexpr std::array kStageStates = {std::pair{0u, D3DTSS_COLOROP}, std::pair{0u, D3DTSS_COLORARG1}, std::pair{0u, D3DTSS_ALPHAOP}, std::pair{0u, D3DTSS_ALPHAARG1},
                                             std::pair{1u, D3DTSS_COLOROP}, std::pair{1u, D3DTSS_ALPHAOP}};
    } // namespace

    void BeginFrame(const bool renderer_active)
    {
        active = renderer_active;
        captured = false;
    }

    bool Prepare(IDirect3DDevice9* device, const UINT width, const UINT height)
    {
        if (!active || failed) return true;
        if (mask.Create(device, width, height, D3DUSAGE_RENDERTARGET, D3DFMT_R5G6B5)) return true;
        failed = !CreationDeferred();
        return false;
    }

    bool Wants(IDirect3DDevice9* device)
    {
        if (!active || failed) return false;
        IDirect3DPixelShader9* shader = nullptr;
        device->GetPixelShader(&shader);
        if (shader) {
            shader->Release();
            return false;
        }
        // The game lays a reflection over shiny parts in a later stage, scaled by the base texture's alpha.
        for (DWORD stage = 1; stage < 3; ++stage) {
            DWORD operation = D3DTOP_DISABLE, argument = 0;
            device->GetTextureStageState(stage, D3DTSS_COLOROP, &operation);
            if (operation == D3DTOP_DISABLE) return false;
            device->GetTextureStageState(stage, D3DTSS_COLORARG1, &argument);
            if (operation == D3DTOP_MODULATEALPHA_ADDCOLOR && (argument & D3DTA_SELECTMASK) == D3DTA_CURRENT) return true;
        }
        return false;
    }

    void Capture(IDirect3DDevice9* device, const UINT width, const UINT height, const std::function<void()>& draw)
    {
        if (!Prepare(device, width, height) || !mask.surface) return;
        IDirect3DSurface9* game_target = nullptr;
        if (FAILED(device->GetRenderTarget(0, &game_target))) return;
        std::array<DWORD, kRenderStates.size()> render_states{};
        std::array<DWORD, kStageStates.size()> stage_states{};
        for (size_t i = 0; i < kRenderStates.size(); ++i) device->GetRenderState(kRenderStates[i], &render_states[i]);
        for (size_t i = 0; i < kStageStates.size(); ++i) device->GetTextureStageState(kStageStates[i].first, kStageStates[i].second, &stage_states[i]);
        device->SetRenderTarget(0, mask.surface);
        if (!captured) {
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
            device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.f, 0);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, render_states[6]);
            captured = true;
        }
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ZFUNC, D3DCMP_EQUAL);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE | D3DTA_ALPHAREPLICATE);
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        draw();
        for (size_t i = 0; i < kStageStates.size(); ++i) device->SetTextureStageState(kStageStates[i].first, kStageStates[i].second, stage_states[i]);
        for (size_t i = 0; i < kRenderStates.size(); ++i) device->SetRenderState(kRenderStates[i], render_states[i]);
        device->SetRenderTarget(0, game_target);
        game_target->Release();
    }

    IDirect3DTexture9* GetMask() { return captured ? mask.texture : nullptr; }

    void ReleaseDeviceResources()
    {
        mask.Release();
        captured = false;
        failed = false;
    }
} // namespace GwForever::Gloss
