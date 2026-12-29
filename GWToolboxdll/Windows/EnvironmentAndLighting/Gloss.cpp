#include "stdafx.h"

#include <Windows/EnvironmentAndLighting/D3DResources.h>
#include <Windows/EnvironmentAndLighting/Gloss.h>

namespace EnvironmentAndLighting::Gloss {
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
        failed = true;
        return false;
    }

    bool Wants(IDirect3DDevice9* device, IDirect3DPixelShader9* shader)
    {
        if (!active || failed) return false;
        if (shader) return false;
        // The game lays a reflection over shiny parts in a later stage, scaled by the base texture's alpha; it leaves the stage out of some draws of the same part.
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
        DeviceState state(device);
        state.RenderTarget(mask.surface);
        if (!captured) {
            const auto scissor = state.KeepRenderState(D3DRS_SCISSORTESTENABLE);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
            device->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.f, 0);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissor);
            captured = true;
        }
        constexpr std::pair<D3DRENDERSTATETYPE, DWORD> kStates[] = {{D3DRS_ALPHABLENDENABLE, FALSE}, {D3DRS_ALPHATESTENABLE, FALSE}, {D3DRS_ZWRITEENABLE, FALSE}, {D3DRS_ZFUNC, D3DCMP_EQUAL}, {D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED}, {D3DRS_FOGENABLE, FALSE}};
        state.RenderStates(kStates);
        state.StageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        state.StageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE | D3DTA_ALPHAREPLICATE);
        state.StageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        state.StageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        state.StageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        state.StageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        draw();
    }

    IDirect3DTexture9* GetMask() { return captured ? mask.texture : nullptr; }

    void ReleaseDeviceResources()
    {
        mask.Release();
        captured = false;
        failed = false;
    }
} // namespace EnvironmentAndLighting::Gloss
