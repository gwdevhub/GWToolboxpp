#include "stdafx.h"

#include <Windows/EnvironmentAndLighting/TextureEmission.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr GUID kSampleKey = {0x5a13745e, 0x544f, 0x4b4e, {0xb7, 0x42, 0xb0, 0x3d, 0xdd, 0x70, 0xcc, 0x2d}};
    constexpr UINT kTexturesPerFrame = 4;

    struct CachedSample {
        bool measured = false;
        TextureSample alpha_weighted;
        TextureSample opaque;
    };

    struct SampleSums {
        float sum[3] = {}, total[3] = {}, weight = 0.f, lit = 0.f, lit_squared = 0.f;
        std::array<float, 64> brightness{};
        size_t count = 0;

        void Add(const float* rgb, const float alpha)
        {
            for (auto c = 0; c < 3; ++c) total[c] += rgb[c] * alpha;
            const auto w = alpha * std::max({rgb[0], rgb[1], rgb[2]});
            if (count < brightness.size()) brightness[count++] = w;
            lit += w;
            lit_squared += w * w;
            if (w <= .03f) return;
            for (auto c = 0; c < 3; ++c) sum[c] += rgb[c] * w;
            weight += w;
        }

        void Finish(TextureSample* out) const
        {
            constexpr auto kSamples = 64.f;
            out->mean = {total[0] / kSamples, total[1] / kSamples, total[2] / kSamples};
            out->bright_weight = weight;
            out->bright = weight > 0.f ? Rgb{sum[0] / weight, sum[1] / weight, sum[2] / weight} : Rgb{};
            // Clear texels between the glowing shapes set the hue but should not dim the light.
            out->lit_strength = lit > 0.f ? lit_squared / lit : 0.f;
            const std::span samples(brightness.data(), count);
            const auto peak = samples.empty() ? 0.f : std::ranges::max(samples);
            const auto core = std::ranges::count_if(samples, [peak](const float w) { return w >= .5f * peak; });
            out->core_share = peak > 0.f ? static_cast<float>(core) / static_cast<float>(count) : 0.f;
        }
    };

    UINT textures_read = 0;

    template <typename Read>
    void SampleGrid(const UINT columns, const UINT rows, Read&& read, TextureSample* alpha_weighted, TextureSample* opaque)
    {
        SampleSums weighted, plain;
        for (UINT y = 0; y < 8; ++y) {
            for (UINT x = 0; x < 8; ++x) {
                float rgb[3], alpha = 1.f;
                read((2 * x + 1) * columns / 16, (2 * y + 1) * rows / 16, rgb, &alpha);
                weighted.Add(rgb, alpha);
                plain.Add(rgb, 1.f);
            }
        }
        weighted.Finish(alpha_weighted);
        plain.Finish(opaque);
    }

    bool SampleTexture(IDirect3DTexture9* texture, CachedSample* out)
    {
        D3DSURFACE_DESC desc{};
        if (FAILED(texture->GetLevelDesc(0, &desc)) || desc.Pool == D3DPOOL_DEFAULT || desc.Width < 4 || desc.Height < 4 || desc.Width > 1024 || desc.Height > 1024) return false;
        const auto is_dxt1 = desc.Format == D3DFMT_DXT1;
        const auto is_block = is_dxt1 || desc.Format == D3DFMT_DXT3 || desc.Format == D3DFMT_DXT5;
        const auto is_argb = desc.Format == D3DFMT_A8R8G8B8 || desc.Format == D3DFMT_X8R8G8B8;
        if (!is_block && !is_argb) return false;
        D3DLOCKED_RECT lock{};
        if (FAILED(texture->LockRect(0, &lock, nullptr, D3DLOCK_READONLY | D3DLOCK_NOSYSLOCK))) return false;
        const auto columns = is_block ? desc.Width / 4 : desc.Width;
        const auto rows = is_block ? desc.Height / 4 : desc.Height;
        const auto bytes = static_cast<const uint8_t*>(lock.pBits);
        SampleGrid(columns, rows, [&](const UINT column, const UINT row, float* rgb, float* alpha) {
            if (is_block) {
                const auto block = bytes + row * lock.Pitch + column * (is_dxt1 ? 8 : 16);
                const auto colors = block + (is_dxt1 ? 0 : 8);
                uint16_t ends[2];
                memcpy(ends, colors, sizeof(ends));
                for (auto c = 0; c < 3; ++c) rgb[c] = 0.f;
                for (const auto e : ends) {
                    rgb[0] += ((e >> 11) & 31) / 62.f;
                    rgb[1] += ((e >> 5) & 63) / 126.f;
                    rgb[2] += (e & 31) / 62.f;
                }
                if (desc.Format == D3DFMT_DXT5) *alpha = (block[0] + block[1]) / 510.f;
                if (desc.Format == D3DFMT_DXT3) {
                    auto total = 0;
                    for (auto i = 0; i < 8; ++i) total += (block[i] & 15) + (block[i] >> 4);
                    *alpha = total / 240.f;
                }
            }
            else {
                const auto texel = bytes + row * lock.Pitch + column * 4;
                rgb[0] = texel[2] / 255.f;
                rgb[1] = texel[1] / 255.f;
                rgb[2] = texel[0] / 255.f;
                if (desc.Format == D3DFMT_A8R8G8B8) *alpha = texel[3] / 255.f;
            }
        }, &out->alpha_weighted, &out->opaque);
        texture->UnlockRect(0);
        return true;
    }
} // namespace

namespace EnvironmentAndLighting::TextureEmission {
    void BeginFrame() { textures_read = 0; }

    bool Measure(IDirect3DBaseTexture9* texture, const bool uses_alpha, TextureSample* out)
    {
        if (!texture || texture->GetType() != D3DRTYPE_TEXTURE) return false;
        CachedSample cached;
        DWORD size = sizeof(cached);
        if (FAILED(texture->GetPrivateData(kSampleKey, &cached, &size))) {
            if (textures_read >= kTexturesPerFrame) return false;
            ++textures_read;
            cached.measured = SampleTexture(static_cast<IDirect3DTexture9*>(texture), &cached);
            texture->SetPrivateData(kSampleKey, &cached, sizeof(cached), 0);
        }
        *out = uses_alpha ? cached.alpha_weighted : cached.opaque;
        return cached.measured;
    }

    void MeasureArgb(const std::vector<uint32_t>& argb, const uint32_t width, const uint32_t height, TextureSample* alpha_weighted, TextureSample* opaque)
    {
        SampleGrid(width, height, [&](const UINT column, const UINT row, float* rgb, float* alpha) {
            const auto texel = argb[row * width + column];
            rgb[0] = ((texel >> 16) & 255) / 255.f;
            rgb[1] = ((texel >> 8) & 255) / 255.f;
            rgb[2] = (texel & 255) / 255.f;
            *alpha = (texel >> 24) / 255.f;
        }, alpha_weighted, opaque);
    }

    bool MeasureBound(IDirect3DDevice9* device, const bool uses_alpha, TextureSample* out)
    {
        IDirect3DBaseTexture9* texture = nullptr;
        device->GetTexture(0, &texture);
        const auto measured = Measure(texture, uses_alpha, out);
        if (texture) texture->Release();
        return measured;
    }
} // namespace EnvironmentAndLighting::TextureEmission
