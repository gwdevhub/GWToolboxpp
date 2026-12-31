#include "stdafx.h"

#include <atomic>
#include <bit>

#include <Modules/Resources.h>
#include <Widgets/CartographerInternal.h>

namespace {
    using namespace Carto;

    constexpr ImU32 kFogColor = IM_COL32(0x50, 0xFF, 0x78, 255);
    constexpr float kFogMaxAlpha = 135.f;
    constexpr size_t kMaxPatchedCells = 64;

    struct DeadTile {
        int continent, cx, cy;
    };

    // The undercity stopped counting, but its ground still dilates into these.
    constexpr DeadTile kNeverCredits[] = {
        {2, 104, 42},
        {2, 105, 42},
    };

    enum class CellState : uint8_t { Clear, Fog, PastMapBoundary, NoGroundInRange, GlitchOnly, Unreachable, NeverCredits };

    struct FogLayer {
        FogKey key;
        ContinentMask mask;
        std::vector<uint32_t> bits;
        std::vector<CellState> cells;
        std::vector<uint16_t> texels;
        int coverable = 0;
        FogRect dirty;
        bool upload_queued = false;

        CartoGrid Grid() const { return {bits.data(), key.grid_width, key.grid_height, static_cast<uint32_t>(bits.size())}; }
        int Width() const { return key.region.x1 - key.region.x0; }
        int Height() const { return key.region.y1 - key.region.y0; }
        size_t Index(const int cx, const int cy) const { return static_cast<size_t>(cy - key.region.y0) * Width() + (cx - key.region.x0); }
    };

    struct FogJob {
        std::shared_ptr<FogLayer> layer = std::make_shared<FogLayer>();
        std::atomic<bool> done = false;
    };

    std::shared_ptr<FogLayer> current;
    std::shared_ptr<FogJob> pending;
    IDirect3DTexture9* texture = nullptr;
    std::shared_ptr<FogLayer> texture_layer;

    bool TileNeverCredits(const ContinentMask& mask, const int cx, const int cy)
    {
        return std::ranges::any_of(kNeverCredits, [&](const DeadTile& t) {
            return t.continent == mask.continent && t.cx == cx && t.cy == cy;
        });
    }

    CellState Classify(const ContinentMask& mask, const int radius, const int cx, const int cy)
    {
        if (TileNeverCredits(mask, cx, cy)) return CellState::NeverCredits;
        if (mask.Empty() || mask.Get(cx, cy)) return CellState::Fog;
        if (mask.NeedsGlitch(cx, cy)) return CellState::GlitchOnly;
        // Standable ground in range means the per-map clip dropped it, not that the terrain is out of reach.
        if (AnyInRing(cx, cy, radius, [&](const int nx, const int ny, int, int) { return mask.RawGet(nx, ny); })) return CellState::PastMapBoundary;
        if (AnyInRing(cx, cy, radius, [&](const int nx, const int ny, int, int) { return mask.AnyGroundAt(nx, ny); })) return CellState::Unreachable;
        return CellState::NoGroundInRange;
    }

    float ExploredAtCorner(const CartoGrid& grid, const int cx, const int cy)
    {
        return (static_cast<float>(grid.IsExplored(cx - 1, cy - 1)) + static_cast<float>(grid.IsExplored(cx, cy - 1)) +
                static_cast<float>(grid.IsExplored(cx - 1, cy)) + static_cast<float>(grid.IsExplored(cx, cy))) * 0.25f;
    }

    void BakeCell(FogLayer& layer, const int cx, const int cy)
    {
        const auto grid = layer.Grid();
        const auto state = !grid.InGrid(cx, cy) || grid.IsExplored(cx, cy) ? CellState::Clear : Classify(layer.mask, layer.key.radius, cx, cy);
        layer.cells[layer.Index(cx, cy)] = state;

        const float tl = ExploredAtCorner(grid, cx, cy);
        const float tr = ExploredAtCorner(grid, cx + 1, cy);
        const float bl = ExploredAtCorner(grid, cx, cy + 1);
        const float br = ExploredAtCorner(grid, cx + 1, cy + 1);
        const size_t stride = static_cast<size_t>(layer.Width()) * kFogSubdivisions;
        auto* row = layer.texels.data() + static_cast<size_t>(cy - layer.key.region.y0) * kFogSubdivisions * stride +
                    static_cast<size_t>(cx - layer.key.region.x0) * kFogSubdivisions;
        for (int j = 0; j < kFogSubdivisions; j++, row += stride) {
            const float v = (j + 0.5f) / kFogSubdivisions;
            for (int i = 0; i < kFogSubdivisions; i++) {
                const float u = (i + 0.5f) / kFogSubdivisions;
                const float explored = (tl + (tr - tl) * u) * (1.f - v) + (bl + (br - bl) * u) * v;
                const float quantised = roundf((1.f - explored) * 15.f) / 15.f;
                const auto alpha = state == CellState::Fog ? static_cast<uint8_t>(kFogMaxAlpha * quantised) : 0;
                row[i] = static_cast<uint16_t>(alpha << 8 | 0xFF);
            }
        }
    }

    void BakeLayer(FogLayer& layer)
    {
        const auto& region = layer.key.region;
        const size_t cell_count = static_cast<size_t>(layer.Width()) * layer.Height();
        layer.cells.assign(cell_count, CellState::Clear);
        layer.texels.assign(cell_count * kFogSubdivisions * kFogSubdivisions, 0);
        for (int cy = region.y0; cy < region.y1; cy++) {
            for (int cx = region.x0; cx < region.x1; cx++) BakeCell(layer, cx, cy);
        }
        layer.dirty = region;
        if (layer.mask.Empty()) return;
        const int pad = std::max(0, layer.key.radius - kMaskRadius);
        for (int cy = layer.mask.y0 - pad; cy < layer.mask.y0 + layer.mask.h + pad; cy++) {
            for (int cx = layer.mask.x0 - pad; cx < layer.mask.x0 + layer.mask.w + pad; cx++) {
                if (StandableWithin(layer.mask, cx, cy, layer.key.radius)) layer.coverable++;
            }
        }
    }

    void StartFogBake(const FogKey& key, const CartoGrid& grid)
    {
        if (pending && pending->layer->key == key) return;
        pending = std::make_shared<FogJob>();
        pending->layer->key = key;
        pending->layer->mask = continent_mask;
        pending->layer->bits.assign(grid.bits, grid.bits + grid.dword_count);
        Resources::EnqueueWorkerTask([job = pending] {
            BakeLayer(*job->layer);
            job->done = true;
        });
    }

    bool PatchLayer(const CartoGrid& grid)
    {
        const uint32_t row_words = RowWords(grid.width);
        std::vector<std::pair<int, int>> changed;
        for (uint32_t i = 0; i < grid.dword_count; i++) {
            for (uint32_t diff = current->bits[i] ^ grid.bits[i]; diff; diff &= diff - 1) {
                if (changed.size() == kMaxPatchedCells) {
                    StartFogBake(current->key, grid);
                    return false;
                }
                changed.push_back({static_cast<int>(i % row_words) * 32 + std::countr_zero(diff), static_cast<int>(i / row_words)});
            }
        }
        if (changed.empty()) return false;
        current->bits.assign(grid.bits, grid.bits + grid.dword_count);
        const auto& region = current->key.region;
        for (const auto& [x, y] : changed) {
            ForEachInRing(x, y, 1, [&](const int cx, const int cy, int, int) {
                if (!region.Contains(cx, cy)) return;
                BakeCell(*current, cx, cy);
                current->dirty.Add(cx, cy);
            });
        }
        return true;
    }

    void Upload(IDirect3DDevice9* device, const std::shared_ptr<FogLayer>& layer)
    {
        layer->upload_queued = false;
        if (layer != current) return;
        const UINT width = layer->Width() * kFogSubdivisions;
        const UINT height = layer->Height() * kFogSubdivisions;
        if (texture_layer != layer) {
            if (texture) texture->Release();
            texture = nullptr;
            texture_layer = nullptr;
            if (device->CreateTexture(width, height, 1, 0, D3DFMT_A8L8, D3DPOOL_MANAGED, &texture, nullptr) != D3D_OK) return;
            texture_layer = layer;
            layer->dirty = layer->key.region;
        }
        const auto& region = layer->key.region;
        const RECT rect{
            (layer->dirty.x0 - region.x0) * kFogSubdivisions, (layer->dirty.y0 - region.y0) * kFogSubdivisions,
            (layer->dirty.x1 - region.x0) * kFogSubdivisions, (layer->dirty.y1 - region.y0) * kFogSubdivisions};
        D3DLOCKED_RECT locked;
        if (texture->LockRect(0, &locked, &rect, 0) != D3D_OK) return;
        for (LONG y = rect.top; y < rect.bottom; y++) {
            memcpy(static_cast<uint8_t*>(locked.pBits) + static_cast<size_t>(y - rect.top) * locked.Pitch,
                   layer->texels.data() + static_cast<size_t>(y) * width + rect.left,
                   static_cast<size_t>(rect.right - rect.left) * sizeof(uint16_t));
        }
        texture->UnlockRect(0);
        layer->dirty = {};
    }
}

namespace Carto {
    bool FogCellCoverable(const int cx, const int cy)
    {
        if (TileNeverCredits(continent_mask, cx, cy)) return false;
        return continent_mask.Empty() || continent_mask.Get(cx, cy);
    }

    bool StandableWithin(const ContinentMask& mask, const int cx, const int cy, const int radius, const bool permissive)
    {
        const auto* credit = permissive ? mask.any_credit : mask.credit;
        const auto* ground = permissive ? mask.any_raw : mask.raw;
        if (ContinentMask::Sample(credit, cx, cy)) return true;
        return AnyInRing(cx, cy, radius, [&](const int nx, const int ny, const int dx, const int dy) {
            return std::max(abs(dx), abs(dy)) > kMaskRadius && ContinentMask::Sample(ground, nx, ny);
        });
    }

    bool FogBakeFinished()
    {
        return pending && pending->done;
    }

    bool SyncFog(const FogKey& key, const CartoGrid& grid)
    {
        bool replaced = false;
        if (FogBakeFinished()) {
            if (pending->layer->key == key) {
                current = pending->layer;
                replaced = true;
            }
            pending = nullptr;
        }
        if (!grid.bits || !grid.dword_count || key.region.Empty()) return replaced;
        if (!current || current->key != key || current->bits.size() != grid.dword_count) {
            StartFogBake(key, grid);
            return replaced;
        }
        return PatchLayer(grid) || replaced;
    }

    bool FogReady(const int continent)
    {
        return current && current->key.continent == continent;
    }

    int FogCoverableTotal()
    {
        return current ? current->coverable : 0;
    }

    bool FogAt(const int cx, const int cy)
    {
        return current && current->key.region.Contains(cx, cy) && current->cells[current->Index(cx, cy)] == CellState::Fog;
    }

    void SummariseFog(const FogRect& map, const bool whole_continent, int& fog_on_map, int& uncoverable_on_map,
                      std::vector<UncoverableCell>& uncoverable, const size_t uncoverable_max)
    {
        fog_on_map = 0;
        uncoverable_on_map = 0;
        uncoverable.clear();
        if (!current) return;
        const auto add = [&](const int cx, const int cy, const CellState state) {
            if (state == CellState::Clear || state == CellState::Fog || state == CellState::NoGroundInRange) return;
            if (uncoverable.size() >= uncoverable_max) return;
            const auto why = state == CellState::PastMapBoundary ? FogSkip::PastMapBoundary
                : state == CellState::GlitchOnly ? FogSkip::GlitchOnly
                : state == CellState::Unreachable ? FogSkip::Unreachable
                : FogSkip::NeverCredits;
            uncoverable.push_back({cx, cy, why});
        };
        const auto& region = current->key.region;
        for (int cy = map.y0; cy < map.y1; cy++) {
            for (int cx = map.x0; cx < map.x1; cx++) {
                if (!region.Contains(cx, cy)) continue;
                const auto state = current->cells[current->Index(cx, cy)];
                if (state == CellState::Fog) fog_on_map++;
                else if (state != CellState::Clear) uncoverable_on_map++;
                add(cx, cy, state);
            }
        }
        if (!whole_continent) return;
        for (int cy = region.y0; cy < region.y1; cy++) {
            for (int cx = region.x0; cx < region.x1; cx++) {
                if (!map.Contains(cx, cy)) add(cx, cy, current->cells[current->Index(cx, cy)]);
            }
        }
    }

    void DrawFogLayer(ImDrawList* dl, const MapOverlay::Project project, const FogRect& visible)
    {
        if (!current) return;
        if (!current->upload_queued && (texture_layer != current || !current->dirty.Empty())) {
            current->upload_queued = true;
            Resources::EnqueueDxTask([layer = current](IDirect3DDevice9* device) { Upload(device, layer); });
        }
        if (texture_layer != current) return;
        const auto& region = current->key.region;
        const FogRect drawn{std::max(region.x0, visible.x0), std::max(region.y0, visible.y0),
                            std::min(region.x1, visible.x1), std::min(region.y1, visible.y1)};
        if (drawn.Empty()) return;
        ImVec2 screen_min, screen_max;
        if (!project({drawn.x0 * kWorldMapUnitsPerCell, drawn.y0 * kWorldMapUnitsPerCell}, screen_min)) return;
        if (!project({drawn.x1 * kWorldMapUnitsPerCell, drawn.y1 * kWorldMapUnitsPerCell}, screen_max)) return;
        const float width = static_cast<float>(current->Width()), height = static_cast<float>(current->Height());
        dl->AddImage(texture, screen_min, screen_max,
                     {(drawn.x0 - region.x0) / width, (drawn.y0 - region.y0) / height},
                     {(drawn.x1 - region.x0) / width, (drawn.y1 - region.y0) / height}, kFogColor);
    }

    void ReleaseFog()
    {
        if (texture) texture->Release();
        texture = nullptr;
        texture_layer = nullptr;
        current = nullptr;
        pending = nullptr;
    }
}
