#pragma once

#include <Windows/EnvironmentAndLighting/EventLog.h>

namespace EnvironmentAndLighting {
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
            if (!EventLog.Check(device->CreateTexture(w, h, 1, usage, format, D3DPOOL_DEFAULT, &texture, nullptr), "%ux%u buffer, format %u", w, h, static_cast<unsigned>(format)) || FAILED(texture->GetSurfaceLevel(0, &surface))) {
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

    // Keeps each state the first time it changes, and puts them all back when it ends; changing the render target resets the viewport and scissor, so those are kept with it.
    struct DeviceState {
        explicit DeviceState(IDirect3DDevice9* device)
            : device(device) {}

        ~DeviceState()
        {
            for (auto i = kept_value_count; i-- > 0;) {
                const auto& [kind, stage, state, value] = kept_values[i];
                if (kind == Kind::Render) device->SetRenderState(static_cast<D3DRENDERSTATETYPE>(state), value);
                else if (kind == Kind::Stage) device->SetTextureStageState(stage, static_cast<D3DTEXTURESTAGESTATETYPE>(state), value);
                else device->SetSamplerState(stage, static_cast<D3DSAMPLERSTATETYPE>(state), value);
            }
            for (auto i = kept_texture_count; i-- > 0;) {
                device->SetTexture(kept_textures[i].first, kept_textures[i].second);
                ReleaseObject(kept_textures[i].second);
            }
            if (kept & kPixelShader) device->SetPixelShader(kept_pixel_shader);
            if (kept & kVertexShader) device->SetVertexShader(kept_vertex_shader);
            if (kept & kDeclaration) device->SetVertexDeclaration(kept_declaration);
            if (kept & kStream) device->SetStreamSource(0, kept_stream, kept_stream_offset, kept_stream_stride);
            if (kept & kIndices) device->SetIndices(kept_indices);
            if (kept & kPixelConstants) device->SetPixelShaderConstantF(kept_pixel_constants.start, kept_pixel_constants.values.data(), kept_pixel_constants.count);
            if (kept & kVertexConstants) device->SetVertexShaderConstantF(kept_vertex_constants.start, kept_vertex_constants.values.data(), kept_vertex_constants.count);
            if (kept & kTarget) device->SetRenderTarget(0, kept_target);
            if (kept & kDepth) device->SetDepthStencilSurface(kept_depth);
            if (kept & kViewport) {
                device->SetViewport(&kept_viewport);
                device->SetScissorRect(&kept_scissor);
            }
            ReleaseObject(kept_pixel_shader);
            ReleaseObject(kept_vertex_shader);
            ReleaseObject(kept_declaration);
            ReleaseObject(kept_stream);
            ReleaseObject(kept_indices);
            ReleaseObject(kept_target);
            ReleaseObject(kept_depth);
        }

        DeviceState(const DeviceState&) = delete;
        DeviceState& operator=(const DeviceState&) = delete;

        DWORD KeepRenderState(const D3DRENDERSTATETYPE state) { return Keep(Kind::Render, 0, state, [&](DWORD* value) { device->GetRenderState(state, value); }); }

        void RenderState(const D3DRENDERSTATETYPE state, const DWORD value)
        {
            KeepRenderState(state);
            device->SetRenderState(state, value);
        }

        void RenderStates(const std::span<const std::pair<D3DRENDERSTATETYPE, DWORD>> states)
        {
            for (const auto& [state, value] : states) RenderState(state, value);
        }

        void StageState(const DWORD stage, const D3DTEXTURESTAGESTATETYPE state, const DWORD value)
        {
            Keep(Kind::Stage, stage, state, [&](DWORD* old) { device->GetTextureStageState(stage, state, old); });
            device->SetTextureStageState(stage, state, value);
        }

        void SamplerState(const DWORD stage, const D3DSAMPLERSTATETYPE state, const DWORD value)
        {
            Keep(Kind::Sampler, stage, state, [&](DWORD* old) { device->GetSamplerState(stage, state, old); });
            device->SetSamplerState(stage, state, value);
        }

        void KeepTexture(const DWORD stage)
        {
            if (std::ranges::any_of(std::span(kept_textures.data(), kept_texture_count), [stage](const auto& kept_texture) { return kept_texture.first == stage; })) return;
            if (kept_texture_count == kept_textures.size()) return Overflow();
            kept_textures[kept_texture_count] = {stage, nullptr};
            device->GetTexture(stage, &kept_textures[kept_texture_count++].second);
        }

        void Texture(const DWORD stage, IDirect3DBaseTexture9* texture)
        {
            KeepTexture(stage);
            device->SetTexture(stage, texture);
        }

        void PixelShader(IDirect3DPixelShader9* shader)
        {
            if (First(kPixelShader)) device->GetPixelShader(&kept_pixel_shader);
            device->SetPixelShader(shader);
        }

        void VertexShader(IDirect3DVertexShader9* shader)
        {
            if (First(kVertexShader)) device->GetVertexShader(&kept_vertex_shader);
            device->SetVertexShader(shader);
        }

        void VertexDeclaration(IDirect3DVertexDeclaration9* layout)
        {
            if (First(kDeclaration)) device->GetVertexDeclaration(&kept_declaration);
            device->SetVertexDeclaration(layout);
        }

        void KeepStreamAndIndices()
        {
            if (First(kStream)) device->GetStreamSource(0, &kept_stream, &kept_stream_offset, &kept_stream_stride);
            if (First(kIndices)) device->GetIndices(&kept_indices);
        }

        void KeepPixelConstants(const UINT start, const UINT count)
        {
            if (First(kPixelConstants)) kept_pixel_constants.Keep(start, count, [&](float* old, const UINT kept_count) { device->GetPixelShaderConstantF(start, old, kept_count); });
        }

        void PixelConstants(const UINT start, const float* data, const UINT count)
        {
            KeepPixelConstants(start, count);
            device->SetPixelShaderConstantF(start, data, count);
        }

        void VertexConstants(const UINT start, const float* data, const UINT count)
        {
            if (First(kVertexConstants)) kept_vertex_constants.Keep(start, count, [&](float* old, const UINT kept_count) { device->GetVertexShaderConstantF(start, old, kept_count); });
            device->SetVertexShaderConstantF(start, data, count);
        }

        void RenderTarget(IDirect3DSurface9* surface)
        {
            KeepViewport();
            if (First(kTarget)) device->GetRenderTarget(0, &kept_target);
            device->SetRenderTarget(0, surface);
        }

        void DepthStencil(IDirect3DSurface9* surface)
        {
            if (First(kDepth)) device->GetDepthStencilSurface(&kept_depth);
            device->SetDepthStencilSurface(surface);
        }

        void Viewport(const D3DVIEWPORT9& area)
        {
            KeepViewport();
            device->SetViewport(&area);
        }

        enum class Kind : uint8_t { Render, Stage, Sampler };
        struct Value {
            Kind kind;
            DWORD stage, state, value;
        };
        struct Constants {
            UINT start = 0, count = 0;
            std::array<float, 64> values;

            template <typename Read>
            void Keep(const UINT first, const UINT registers, Read&& read)
            {
                start = first;
                count = std::min<UINT>(registers, static_cast<UINT>(values.size() / 4));
                if (count < registers) Overflow();
                read(values.data(), count);
            }
        };
        static constexpr uint32_t kPixelShader = 1, kVertexShader = 2, kDeclaration = 4, kStream = 8, kIndices = 16, kPixelConstants = 32, kVertexConstants = 64, kTarget = 128, kDepth = 256, kViewport = 512;

        static void Overflow() { assert(!"DeviceState holds too few states"); }

        bool First(const uint32_t part)
        {
            if (kept & part) return false;
            kept |= part;
            return true;
        }

        void KeepViewport()
        {
            if (!First(kViewport)) return;
            device->GetViewport(&kept_viewport);
            device->GetScissorRect(&kept_scissor);
        }

        template <typename Read>
        DWORD Keep(const Kind kind, const DWORD stage, const DWORD state, Read&& read)
        {
            for (size_t i = 0; i < kept_value_count; ++i)
                if (kept_values[i].kind == kind && kept_values[i].stage == stage && kept_values[i].state == state) return kept_values[i].value;
            DWORD value = 0;
            read(&value);
            if (kept_value_count == kept_values.size()) Overflow();
            else kept_values[kept_value_count++] = {kind, stage, state, value};
            return value;
        }

        IDirect3DDevice9* device;
        uint32_t kept = 0;
        std::array<Value, 32> kept_values;
        size_t kept_value_count = 0;
        std::array<std::pair<DWORD, IDirect3DBaseTexture9*>, 8> kept_textures;
        size_t kept_texture_count = 0;
        IDirect3DPixelShader9* kept_pixel_shader = nullptr;
        IDirect3DVertexShader9* kept_vertex_shader = nullptr;
        IDirect3DVertexDeclaration9* kept_declaration = nullptr;
        IDirect3DVertexBuffer9* kept_stream = nullptr;
        UINT kept_stream_offset = 0, kept_stream_stride = 0;
        IDirect3DIndexBuffer9* kept_indices = nullptr;
        Constants kept_pixel_constants, kept_vertex_constants;
        IDirect3DSurface9 *kept_target = nullptr, *kept_depth = nullptr;
        D3DVIEWPORT9 kept_viewport{};
        RECT kept_scissor{};
    };

    inline bool EnsurePixelShader(IDirect3DDevice9* device, const BYTE* code, IDirect3DPixelShader9** shader)
    {
        return *shader || EventLog.Check(device->CreatePixelShader(reinterpret_cast<const DWORD*>(code), shader), "a pixel shader");
    }

    inline bool EnsureVertexShader(IDirect3DDevice9* device, const BYTE* code, IDirect3DVertexShader9** shader)
    {
        return *shader || EventLog.Check(device->CreateVertexShader(reinterpret_cast<const DWORD*>(code), shader), "a vertex shader");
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
} // namespace EnvironmentAndLighting
