#include "stdafx.h"

#include <GWCA/Context/MapContext.h>

#include <Windows/GwForever/CasterCache.h>
#include <Windows/GwForever/D3DResources.h>
#include <Windows/GwForever/MapModels.h>

#include "Shaders/caster_cache_ps.h"
#include "Shaders/caster_cache_vs.h"

namespace {
    using namespace GwForever;

    constexpr UINT kChunkCells = 32;
    constexpr UINT kChunkSide = kChunkCells + 1;
    constexpr UINT kMaxTerrainChunks = 400;
    struct CachedVertex {
        float x, y, z, u, v;
    };

    struct TerrainChunk {
        INT base_vertex = 0;
        Vector3 center;
        float radius = 0.f;
    };

    GW::Constants::MapID map_id{};
    std::vector<TerrainChunk> terrain_chunks;
    IDirect3DVertexBuffer9* terrain_vertices = nullptr;
    IDirect3DIndexBuffer9* terrain_indices = nullptr;
    bool terrain_tried = false;
    CasterCache::TerrainField terrain_field;
    IDirect3DVertexShader9* vertex_shader = nullptr;
    IDirect3DPixelShader9* pixel_shader = nullptr;
    IDirect3DVertexDeclaration9* declaration = nullptr;
    IDirect3DVertexDeclaration9* cloth_declaration = nullptr;
    bool failed = false;

    void ClearTerrain()
    {
        ReleaseObject(terrain_vertices);
        ReleaseObject(terrain_indices);
        ReleaseObject(terrain_field.texture);
        terrain_chunks.clear();
        terrain_tried = false;
    }

    void Bound(const std::span<const CachedVertex> vertices, Vector3* center, float* radius)
    {
        Vector3 low = {FLT_MAX, FLT_MAX, FLT_MAX}, high = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (const auto& v : vertices) {
            low = {std::min(low.x, v.x), std::min(low.y, v.y), std::min(low.z, v.z)};
            high = {std::max(high.x, v.x), std::max(high.y, v.y), std::max(high.z, v.z)};
        }
        *center = (low + high) * .5f;
        const auto extent = high - low;
        *radius = std::sqrt(Dot(extent, extent)) * .5f;
    }

    bool EnsurePrograms(IDirect3DDevice9* device)
    {
        if (failed) return false;
        if (declaration) return true;
        constexpr D3DVERTEXELEMENT9 elements[] = {
            {0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
            {0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
            D3DDECL_END(),
        };
        if (EnsureVertexShader(device, caster_cache_vs, &vertex_shader) && EnsurePixelShader(device, caster_cache_ps, &pixel_shader) && SUCCEEDED(device->CreateVertexDeclaration(elements, &declaration))) {
            return true;
        }
        ReleaseObject(vertex_shader);
        ReleaseObject(pixel_shader);
        ReleaseObject(declaration);
        failed = true;
        return false;
    }

    void BuildTerrainField(IDirect3DDevice9* device, const GW::TerrainTexContext& t, const auto& height)
    {
        D3DCAPS9 caps{};
        device->GetDeviceCaps(&caps);
        UINT step = 1;
        while ((t.dim_x / step > caps.MaxTextureWidth || t.dim_y / step > caps.MaxTextureHeight) && step < 64) step *= 2;
        const auto width = t.dim_x / step, rows = t.dim_y / step;
        if (!width || !rows) return;
        const auto spacing_x = (t.max_pos.x - t.min_pos.x) / static_cast<float>(t.dim_x) * static_cast<float>(step);
        const auto spacing_y = (t.max_pos.y - t.min_pos.y) / static_cast<float>(t.dim_y) * static_cast<float>(step);
        std::vector<float> up(static_cast<size_t>(width) * rows, NAN);
        for (UINT j = 0; j < rows; ++j) {
            for (UINT i = 0; i < width; ++i) {
                float z;
                if (height(i * step, j * step, &z)) up[static_cast<size_t>(j) * width + i] = -z;
            }
        }
        const auto at = [&](const UINT i, const UINT j) { return up[static_cast<size_t>(std::min(j, rows - 1)) * width + std::min(i, width - 1)]; };

        IDirect3DTexture9* staging = nullptr;
        D3DLOCKED_RECT locked{};
        if (FAILED(device->CreateTexture(width, rows, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &staging, nullptr))) return;
        if (FAILED(staging->LockRect(0, &locked, nullptr, 0))) {
            staging->Release();
            return;
        }
        for (UINT j = 0; j < rows; ++j) {
            auto texel = reinterpret_cast<float*>(static_cast<uint8_t*>(locked.pBits) + static_cast<size_t>(j) * locked.Pitch);
            for (UINT i = 0; i < width; ++i, texel += 4) {
                const auto east = at(i + 1, j) - at(i ? i - 1 : 0, j);
                const auto north = at(i, j ? j - 1 : 0) - at(i, j + 1);
                const Vector3 slope = {-east / (2.f * spacing_x), -north / (2.f * spacing_y), 1.f};
                const auto normal = std::isfinite(slope.x + slope.y) ? slope * (1.f / std::sqrt(Dot(slope, slope))) : Vector3{};
                const auto here = at(i, j);
                texel[0] = normal.x;
                texel[1] = normal.y;
                texel[2] = std::isfinite(here) ? normal.z : 0.f;
                texel[3] = std::isfinite(here) ? here : 0.f;
            }
        }
        staging->UnlockRect(0);
        if (SUCCEEDED(device->CreateTexture(width, rows, 1, 0, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &terrain_field.texture, nullptr)) &&
            FAILED(device->UpdateTexture(staging, terrain_field.texture))) {
            ReleaseObject(terrain_field.texture);
        }
        staging->Release();
        terrain_field.constants = {
            t.min_pos.x, t.max_pos.y, 1.f / spacing_x, 1.f / spacing_y,
            static_cast<float>(width), static_cast<float>(rows), 1.f / static_cast<float>(width), 1.f / static_cast<float>(rows),
        };
    }

    void BuildTerrain(IDirect3DDevice9* device)
    {
        terrain_tried = true;
        const auto map = GW::GetMapContext();
        const auto terrain = map ? map->terrain : nullptr;
        if (!terrain || !terrain->dim_x || !terrain->dim_y || !terrain->height_chunks_per_row || !terrain->height_chunks.size()) return;
        const auto& t = *terrain;
        UINT step = 1;
        while (step < 64 && (t.dim_x / (kChunkCells * step)) * (t.dim_y / (kChunkCells * step)) > kMaxTerrainChunks) step *= 2;
        const auto span = kChunkCells * step;
        const auto chunks_x = (t.dim_x + span - 1) / span, chunks_y = (t.dim_y + span - 1) / span;
        const auto spacing_x = (t.max_pos.x - t.min_pos.x) / static_cast<float>(t.dim_x);
        const auto spacing_y = (t.max_pos.y - t.min_pos.y) / static_cast<float>(t.dim_y);
        const auto height = [&](UINT x, UINT y, float* out) {
            x = std::min(x, t.dim_x);
            y = std::min(y, t.dim_y);
            const auto index = static_cast<size_t>(y / 32) * t.height_chunks_per_row + x / 32;
            if (index >= t.height_chunks.size() || !t.height_chunks[index]) return false;
            *out = t.height_chunks[index][(y % 32) * 32 + x % 32];
            return std::isfinite(*out);
        };

        std::vector<CachedVertex> vertices;
        std::vector<CachedVertex> chunk(kChunkSide * kChunkSide);
        for (UINT cy = 0; cy < chunks_y; ++cy) {
            for (UINT cx = 0; cx < chunks_x; ++cx) {
                auto complete = true;
                for (UINT j = 0; j < kChunkSide && complete; ++j) {
                    for (UINT i = 0; i < kChunkSide && complete; ++i) {
                        const auto tx = std::min((cx * kChunkCells + i) * step, t.dim_x), ty = std::min((cy * kChunkCells + j) * step, t.dim_y);
                        float z;
                        complete = height(tx, ty, &z);
                        chunk[j * kChunkSide + i] = {t.min_pos.x + static_cast<float>(tx) * spacing_x, t.max_pos.y - static_cast<float>(ty) * spacing_y, z, 0.f, 0.f};
                    }
                }
                if (!complete) continue;
                TerrainChunk entry;
                entry.base_vertex = static_cast<INT>(vertices.size());
                Bound(chunk, &entry.center, &entry.radius);
                terrain_chunks.push_back(entry);
                vertices.insert(vertices.end(), chunk.begin(), chunk.end());
            }
        }
        BuildTerrainField(device, t, height);
        if (vertices.empty()) return;

        std::vector<uint16_t> indices;
        indices.reserve(kChunkCells * kChunkCells * 6);
        for (UINT j = 0; j < kChunkCells; ++j) {
            for (UINT i = 0; i < kChunkCells; ++i) {
                const auto a = static_cast<uint16_t>(j * kChunkSide + i);
                const auto b = static_cast<uint16_t>(a + 1), c = static_cast<uint16_t>(a + kChunkSide), d = static_cast<uint16_t>(c + 1);
                indices.insert(indices.end(), {a, b, c, b, d, c});
            }
        }
        const auto vertex_bytes = static_cast<UINT>(vertices.size() * sizeof(CachedVertex));
        const auto index_bytes = static_cast<UINT>(indices.size() * sizeof(uint16_t));
        void* mapped = nullptr;
        if (FAILED(device->CreateVertexBuffer(vertex_bytes, D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &terrain_vertices, nullptr)) ||
            FAILED(device->CreateIndexBuffer(index_bytes, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &terrain_indices, nullptr)) || FAILED(terrain_vertices->Lock(0, 0, &mapped, 0))) {
            ReleaseObject(terrain_vertices);
            ReleaseObject(terrain_indices);
            terrain_chunks.clear();
            return;
        }
        memcpy(mapped, vertices.data(), vertex_bytes);
        terrain_vertices->Unlock();
        if (FAILED(terrain_indices->Lock(0, 0, &mapped, 0))) {
            ReleaseObject(terrain_vertices);
            ReleaseObject(terrain_indices);
            terrain_chunks.clear();
            return;
        }
        memcpy(mapped, indices.data(), index_bytes);
        terrain_indices->Unlock();
    }

    class CasterState {
    public:
        CasterState(IDirect3DDevice9* device, const std::array<float, 16>& clip)
            : device(device)
        {
            device->GetVertexShader(&vertex);
            device->GetPixelShader(&pixel);
            device->GetVertexDeclaration(&layout);
            device->GetStreamSource(0, &stream, &offset, &stride);
            device->GetIndices(&indices);
            device->GetTexture(0, &texture);
            device->GetPixelShaderConstantF(0, cutout.data(), 1);
            device->GetRenderState(D3DRS_ALPHATESTENABLE, &alpha_test);
            device->GetSamplerState(0, D3DSAMP_ADDRESSU, &address_u);
            device->GetSamplerState(0, D3DSAMP_ADDRESSV, &address_v);
            device->SetVertexDeclaration(declaration);
            device->SetVertexShader(vertex_shader);
            device->SetPixelShader(pixel_shader);
            device->SetVertexShaderConstantF(0, clip.data(), 4);
            device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
            device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
        }

        ~CasterState()
        {
            device->SetVertexDeclaration(layout);
            device->SetVertexShader(vertex);
            device->SetPixelShader(pixel);
            device->SetStreamSource(0, stream, offset, stride);
            device->SetIndices(indices);
            device->SetTexture(0, texture);
            device->SetPixelShaderConstantF(0, cutout.data(), 1);
            device->SetRenderState(D3DRS_ALPHATESTENABLE, alpha_test);
            device->SetSamplerState(0, D3DSAMP_ADDRESSU, address_u);
            device->SetSamplerState(0, D3DSAMP_ADDRESSV, address_v);
            ReleaseObject(vertex);
            ReleaseObject(pixel);
            ReleaseObject(layout);
            ReleaseObject(stream);
            ReleaseObject(indices);
            ReleaseObject(texture);
        }

        CasterState(const CasterState&) = delete;
        CasterState& operator=(const CasterState&) = delete;

    private:
        IDirect3DDevice9* device;
        IDirect3DVertexShader9* vertex = nullptr;
        IDirect3DPixelShader9* pixel = nullptr;
        IDirect3DVertexDeclaration9* layout = nullptr;
        IDirect3DVertexBuffer9* stream = nullptr;
        IDirect3DIndexBuffer9* indices = nullptr;
        IDirect3DBaseTexture9* texture = nullptr;
        UINT offset = 0, stride = 0;
        std::array<float, 4> cutout{};
        DWORD alpha_test = FALSE, address_u = 0, address_v = 0;
    };
} // namespace

namespace GwForever::CasterCache {
    void BeginFrame(const GW::Constants::MapID next_map)
    {
        if (next_map == map_id) return;
        map_id = next_map;
        ClearTerrain();
    }

    bool GetTerrainField(IDirect3DDevice9* device, TerrainField* field)
    {
        if (!terrain_tried) BuildTerrain(device);
        if (!terrain_field.texture) return false;
        *field = terrain_field;
        return true;
    }

    void Draw(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted, const float terrain_bias, const CasterFilter& animated_elsewhere, const uint64_t light_source, const bool solid_only)
    {
        if (!terrain_tried) BuildTerrain(device);
        if ((!terrain_vertices && !MapModels::HasCasters()) || !EnsurePrograms(device)) return;
        const CasterState state(device, clip);
        constexpr std::array<float, 4> kSolid{};
        // Models go before the terrain: under Wine, mesh draws after the terrain chunks wrote no depth.
        MapModels::Draw(device, clip, wanted, animated_elsewhere, light_source, solid_only);
        device->SetVertexShaderConstantF(0, clip.data(), 4);
        if (terrain_vertices) {
            device->SetStreamSource(0, terrain_vertices, 0, sizeof(CachedVertex));
            device->SetIndices(terrain_indices);
            device->SetTexture(0, nullptr);
            device->SetPixelShaderConstantF(0, kSolid.data(), 1);
            DWORD mesh_bias = 0;
            device->GetRenderState(D3DRS_DEPTHBIAS, &mesh_bias);
            device->SetRenderState(D3DRS_DEPTHBIAS, std::bit_cast<DWORD>(std::bit_cast<float>(mesh_bias) + terrain_bias));
            for (const auto& chunk : terrain_chunks) {
                if (wanted(chunk.center, chunk.radius)) device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, chunk.base_vertex, 0, kChunkSide * kChunkSide, 0, kChunkCells * kChunkCells * 2);
            }
            device->SetRenderState(D3DRS_DEPTHBIAS, mesh_bias);
        }
    }

    void DrawAnimated(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted)
    {
        if (!MapModels::HasAnimatedCasters() || !EnsurePrograms(device)) return;
        const CasterState state(device, clip);
        MapModels::DrawAnimated(device, clip, wanted);
    }

    void DrawAgents(IDirect3DDevice9* device, const std::array<float, 16>& clip, const MapModels::AgentFilter& wanted)
    {
        if (!EnsurePrograms(device)) return;
        const CasterState state(device, clip);
        MapModels::DrawAgents(device, clip, wanted);
    }

    void DrawCurrentCloth(IDirect3DDevice9* device, const std::array<float, 16>& clip, const DrawBatch& batch)
    {
        if (!EnsurePrograms(device)) return;
        if (!cloth_declaration) {
            constexpr D3DVERTEXELEMENT9 elements[] = {
                {0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
                {0, 24, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
                D3DDECL_END(),
            };
            if (FAILED(device->CreateVertexDeclaration(elements, &cloth_declaration))) return;
        }
        const CasterState state(device, clip);
        constexpr std::array<float, 4> kCutout = {.5f, 1.f, 0.f, 0.f};
        device->SetVertexDeclaration(cloth_declaration);
        device->SetPixelShaderConstantF(0, kCutout.data(), 1);
        device->DrawIndexedPrimitive(batch.type, batch.base, batch.first, batch.vertices, batch.start_index, batch.primitives);
    }

    void ReleaseDeviceResources()
    {
        ClearTerrain();
        ReleaseObject(vertex_shader);
        ReleaseObject(pixel_shader);
        ReleaseObject(declaration);
        ReleaseObject(cloth_declaration);
    }

    void Release()
    {
        ReleaseDeviceResources();
        failed = false;
    }
} // namespace GwForever::CasterCache
