#pragma once

namespace GwForever {
    constexpr auto kReadableDepthFormat = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));

    template <typename T>
    void ReleaseObject(T*& object)
    {
        if (!object) return;
        object->Release();
        object = nullptr;
    }

    struct RenderTexture {
        IDirect3DTexture9* texture = nullptr;
        IDirect3DSurface9* surface = nullptr;
        UINT width = 0, height = 0;

        bool Create(IDirect3DDevice9* device, const UINT w, const UINT h, const DWORD usage, const D3DFORMAT format)
        {
            if (surface && width == w && height == h) return true;
            Release();
            if (FAILED(device->CreateTexture(w, h, 1, usage, format, D3DPOOL_DEFAULT, &texture, nullptr)) || FAILED(texture->GetSurfaceLevel(0, &surface))) {
                Release();
                return false;
            }
            width = w;
            height = h;
            return true;
        }

        void Release()
        {
            ReleaseObject(surface);
            ReleaseObject(texture);
            width = height = 0;
        }
    };

    struct TargetScope {
        TargetScope(IDirect3DDevice9* device, IDirect3DSurface9* color, IDirect3DSurface9* depth_surface, const std::span<const D3DRENDERSTATETYPE> states, const std::span<const DWORD> values)
            : device(device), states(states.first(std::min(states.size(), saved.size())))
        {
            for (size_t i = 0; i < this->states.size(); ++i) device->GetRenderState(this->states[i], &saved[i]);
            device->GetRenderTarget(0, &target);
            device->GetDepthStencilSurface(&depth);
            device->GetViewport(&viewport);
            device->GetScissorRect(&scissor);
            device->GetVertexShaderConstantF(0, clip.data(), 4);
            device->SetRenderTarget(0, color);
            device->SetDepthStencilSurface(depth_surface);
            for (size_t i = 0; i < this->states.size(); ++i) device->SetRenderState(this->states[i], values[i]);
        }

        ~TargetScope()
        {
            device->SetVertexShaderConstantF(0, clip.data(), 4);
            for (size_t i = 0; i < states.size(); ++i) device->SetRenderState(states[i], saved[i]);
            device->SetRenderTarget(0, target);
            device->SetDepthStencilSurface(depth);
            device->SetViewport(&viewport);
            device->SetScissorRect(&scissor);
            ReleaseObject(target);
            ReleaseObject(depth);
        }

        TargetScope(const TargetScope&) = delete;
        TargetScope& operator=(const TargetScope&) = delete;

        IDirect3DDevice9* device;
        std::array<DWORD, 16> saved{};
        std::span<const D3DRENDERSTATETYPE> states;
        IDirect3DSurface9 *target = nullptr, *depth = nullptr;
        D3DVIEWPORT9 viewport{};
        RECT scissor{};
        std::array<float, 16> clip{};
    };

    inline bool EnsurePixelShader(IDirect3DDevice9* device, const BYTE* code, IDirect3DPixelShader9** shader)
    {
        return *shader || SUCCEEDED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(code), shader));
    }

    inline bool EnsureVertexShader(IDirect3DDevice9* device, const BYTE* code, IDirect3DVertexShader9** shader)
    {
        return *shader || SUCCEEDED(device->CreateVertexShader(reinterpret_cast<const DWORD*>(code), shader));
    }

    inline void BindTexture(IDirect3DDevice9* device, const DWORD stage, IDirect3DBaseTexture9* texture, const D3DTEXTUREFILTERTYPE filter, const D3DTEXTUREADDRESS address_u = D3DTADDRESS_CLAMP, const D3DTEXTUREADDRESS address_v = D3DTADDRESS_CLAMP)
    {
        device->SetTexture(stage, texture);
        device->SetSamplerState(stage, D3DSAMP_MINFILTER, filter);
        device->SetSamplerState(stage, D3DSAMP_MAGFILTER, filter);
        device->SetSamplerState(stage, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device->SetSamplerState(stage, D3DSAMP_ADDRESSU, address_u);
        device->SetSamplerState(stage, D3DSAMP_ADDRESSV, address_v);
        device->SetSamplerState(stage, D3DSAMP_SRGBTEXTURE, FALSE);
    }

    struct ScreenVertex {
        float x, y, z, rhw, u, v;
    };
    constexpr DWORD kScreenVertexFormat = D3DFVF_XYZRHW | D3DFVF_TEX1;

    inline std::array<ScreenVertex, 4> ScreenQuad(const UINT width, const UINT height, const float depth = 0.f)
    {
        const auto right = static_cast<float>(width) - .5f, bottom = static_cast<float>(height) - .5f;
        return {{{-.5f, -.5f, depth, 1.f, 0.f, 0.f}, {right, -.5f, depth, 1.f, 1.f, 0.f}, {-.5f, bottom, depth, 1.f, 0.f, 1.f}, {right, bottom, depth, 1.f, 1.f, 1.f}}};
    }

    inline bool CoversScreen(IDirect3DDevice9* device, const UINT width, const UINT height)
    {
        D3DVIEWPORT9 viewport{};
        device->GetViewport(&viewport);
        return !viewport.X && !viewport.Y && viewport.Width == width && viewport.Height == height;
    }
} // namespace GwForever
