#pragma once

namespace GwForever {
    constexpr auto kReadableDepthFormat = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));

    // Wine stalls the game for up to a third of a second per large texture, so creations are spread a few frames apart.
    namespace CreationBudget {
        constexpr int kFramesApart = 4;
        inline int left = 1;
        inline int frames_since = kFramesApart;
        inline bool deferred = false;
    } // namespace CreationBudget

    inline void BeginCreationFrame()
    {
        using namespace CreationBudget;
        ++frames_since;
        left = frames_since >= kFramesApart ? 1 : 0;
        deferred = false;
    }

    [[nodiscard]] inline bool TakeCreation()
    {
        if (CreationBudget::left <= 0) {
            CreationBudget::deferred = true;
            return false;
        }
        --CreationBudget::left;
        CreationBudget::frames_since = 0;
        return true;
    }

    [[nodiscard]] inline bool CreationDeferred() { return CreationBudget::deferred; }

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
            if (!TakeCreation()) return false;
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
