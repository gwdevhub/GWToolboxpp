#include "stdafx.h"

#include <Windows/EnvironmentAndLighting/GameSky.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr GUID kSilhouetteKey = {0x6a3e90c2, 0x1d47, 0x4b8f, {0x93, 0x5c, 0x0e, 0x72, 0xa8, 0x14, 0xd6, 0x2b}};
    constexpr UINT kSampleWidth = 64;
    // Clouds are near white; a canopy or a ridge laid across the sky is far darker (0.10 in Arborstone).
    constexpr float kSilhouetteLuma = .35f;

    struct CachedSilhouette {
        bool measured = false;
        bool silhouette = false;
    };

    GW::Constants::MapID map_id = static_cast<GW::Constants::MapID>(0);
    bool canopy_seen = false;

    template <typename Visit>
    bool ReadTexels(IDirect3DTexture9* texture, Visit&& visit)
    {
        UINT level = 0;
        D3DSURFACE_DESC desc{};
        while (SUCCEEDED(texture->GetLevelDesc(level, &desc)) && desc.Width > kSampleWidth) ++level;
        if (FAILED(texture->GetLevelDesc(level, &desc)) || desc.Pool == D3DPOOL_DEFAULT || desc.Width < 4 || desc.Height < 8) return false;
        const auto is_block = desc.Format == D3DFMT_DXT1 || desc.Format == D3DFMT_DXT3 || desc.Format == D3DFMT_DXT5;
        const auto is_argb = desc.Format == D3DFMT_A8R8G8B8 || desc.Format == D3DFMT_X8R8G8B8;
        if (!is_block && !is_argb) return false;
        D3DLOCKED_RECT lock{};
        if (FAILED(texture->LockRect(level, &lock, nullptr, D3DLOCK_READONLY | D3DLOCK_NOSYSLOCK))) return false;
        const auto columns = is_block ? desc.Width / 4 : desc.Width;
        const auto rows = is_block ? desc.Height / 4 : desc.Height;
        const auto bytes = static_cast<const uint8_t*>(lock.pBits);
        for (UINT row = 0; row < rows; ++row) {
            for (UINT column = 0; column < columns; ++column) {
                Rgb texel;
                auto alpha = 1.f;
                if (is_block) {
                    const auto block = bytes + row * lock.Pitch + column * (desc.Format == D3DFMT_DXT1 ? 8 : 16);
                    uint16_t ends[2];
                    memcpy(ends, block + (desc.Format == D3DFMT_DXT1 ? 0 : 8), sizeof(ends));
                    for (const auto e : ends) texel = {texel.r + ((e >> 11) & 31) / 62.f, texel.g + ((e >> 5) & 63) / 126.f, texel.b + (e & 31) / 62.f};
                    if (desc.Format == D3DFMT_DXT5) alpha = (block[0] + block[1]) / 510.f;
                    if (desc.Format == D3DFMT_DXT3) {
                        auto nibbles = 0;
                        for (auto i = 0; i < 8; ++i) nibbles += (block[i] & 15) + (block[i] >> 4);
                        alpha = nibbles / 240.f;
                    }
                }
                else {
                    const auto pixel = bytes + row * lock.Pitch + column * 4;
                    texel = {pixel[2] / 255.f, pixel[1] / 255.f, pixel[0] / 255.f};
                    if (desc.Format == D3DFMT_A8R8G8B8) alpha = pixel[3] / 255.f;
                }
                visit(texel, alpha);
            }
        }
        texture->UnlockRect(level);
        return true;
    }

    bool MeasureSilhouette(IDirect3DTexture9* texture, bool* out)
    {
        auto luma = 0.f, coverage = 0.f;
        const auto read = ReadTexels(texture, [&](const Rgb& texel, const float alpha) {
            luma += alpha * (.3f * texel.r + .59f * texel.g + .11f * texel.b);
            coverage += alpha;
        });
        if (!read || coverage <= 0.f) return false;
        *out = luma / coverage < kSilhouetteLuma;
        return true;
    }

    template <typename Cached, typename Measure>
    bool MeasureBound(IDirect3DDevice9* device, const GUID& key, Measure&& measure, Cached* out)
    {
        IDirect3DBaseTexture9* bound = nullptr;
        device->GetTexture(0, &bound);
        if (!bound) return false;
        Cached cached;
        if (bound->GetType() == D3DRTYPE_TEXTURE) {
            DWORD size = sizeof(cached);
            if (FAILED(bound->GetPrivateData(key, &cached, &size)) || size != sizeof(cached)) {
                cached.measured = measure(static_cast<IDirect3DTexture9*>(bound), &cached);
                bound->SetPrivateData(key, &cached, sizeof(cached), 0);
            }
        }
        bound->Release();
        if (cached.measured) *out = cached;
        return cached.measured;
    }
} // namespace

namespace EnvironmentAndLighting::GameSky {
    void BeginFrame(const GW::Constants::MapID next_map)
    {
        if (next_map == map_id) return;
        map_id = next_map;
        canopy_seen = false;
    }

    bool ObserveSkyLayer(IDirect3DDevice9* device)
    {
        CachedSilhouette cached;
        const auto canopy = MeasureBound(device, kSilhouetteKey, [](IDirect3DTexture9* texture, CachedSilhouette* c) { return MeasureSilhouette(texture, &c->silhouette); }, &cached) && cached.silhouette;
        canopy_seen = canopy_seen || canopy;
        return canopy;
    }

    bool MapHasCanopy() { return canopy_seen; }
} // namespace EnvironmentAndLighting::GameSky
