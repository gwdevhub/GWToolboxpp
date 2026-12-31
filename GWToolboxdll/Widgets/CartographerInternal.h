#pragma once

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

#include <GWCA/Constants/Constants.h>
#include <GWCA/GameContainers/GamePos.h>

#include <Logger.h>

#include <Widgets/CartographyData.h>
#include <Widgets/MapOverlay.h>
#include <Widgets/WorldMapWidget.h>
#include <Windows/Pathfinding/Pathing.h>

// Cartographer internals shared with its debug-only tools. Not an API - the widget owns all of this.
#ifdef _DEBUG
#define CARTO_LOG(...) Log::Log(__VA_ARGS__)
#else
#define CARTO_LOG(...) ((void)0)
#endif

namespace Carto {
    // WorldContext::cartographed_areas (+0x5A4), dims in cartographed_width and cartographed_height (+0x5B4): one bit per 32x32 wm-unit cell.
    constexpr float kWorldMapUnitsPerCell = 32.f;
    constexpr float kGwinchesPerWorldMapUnit = 96.f;
    // Chebyshev: a tile credits the ring around it, three rings with a Bird's Eye Compass.
    constexpr int kRevealRadius = 1;
    constexpr int kRevealRadiusBec = 3;
    // One tile regardless of the compass: the bake's standable set is also its navmesh model.
    constexpr int kMaskRadius = 1;
    // Measured on Shenzun Tunnels: credit stops one square past the standing map's rectangle.
    constexpr int kBoundarySlack = 1;
    // Texels per cell in the client's fog texture, so visible fog is finer than the bit grid.
    constexpr int kFogSubdivisions = 4;

    // wm.y arrives through two divides, so it carries a few ulp; 1/64 is a power of two and 1/2048 of a tile.
    constexpr float kCellEps = 1.f / 64.f;

    extern bool using_bec;

    inline int RevealRadius() { return using_bec ? kRevealRadiusBec : kRevealRadius; }

    // The builder strides rows by width >> 5 words; width is always a multiple of 32, so this is exact.
    inline uint32_t RowWords(const uint32_t width) { return width >> 5; }

    // Columns own [32c, 32c+32), rows own (32r, 32r+32] because GamePosToWorldMap flips y; eps leans off the closed ends.
    inline int CreditCellX(const float x) { return static_cast<int>(floorf((x + kCellEps) / kWorldMapUnitsPerCell)); }
    inline int CreditCellY(const float y) { return static_cast<int>(ceilf((y - kCellEps) / kWorldMapUnitsPerCell)) - 1; }

    inline std::pair<int, int> CreditCellAt(const GW::Vec2f& wm) { return {CreditCellX(wm.x), CreditCellY(wm.y)}; }

    inline GW::Vec2f CreditCellCenterWorldMap(const int cx, const int cy)
    {
        return {cx * kWorldMapUnitsPerCell + 16.f, cy * kWorldMapUnitsPerCell + 16.f};
    }

    // CreditCellAt without the epsilon only round-tripped positions need; one index space with it.
    inline std::pair<int, int> FogTileAt(const GW::Vec2f& wm)
    {
        return {
            static_cast<int>(floorf(wm.x / kWorldMapUnitsPerCell)),
            static_cast<int>(ceilf(wm.y / kWorldMapUnitsPerCell)) - 1,
        };
    }

    inline int ContactTileMin(const float coord) { return static_cast<int>(ceilf(coord / kWorldMapUnitsPerCell)) - 1; }
    inline int ContactTileMax(const float coord) { return static_cast<int>(floorf(coord / kWorldMapUnitsPerCell)); }

    inline float Dist2(const GW::Vec2f& a, const GW::Vec2f& b)
    {
        const float dx = a.x - b.x, dy = a.y - b.y;
        return dx * dx + dy * dy;
    }

    // Chebyshev, because the reveal rule is a square block. `fn`/`pred` take (cx, cy, dx, dy).
    template <typename F>
    void ForEachInRing(const int cx, const int cy, const int r, F&& fn)
    {
        for (int dy = -r; dy <= r; dy++) {
            for (int dx = -r; dx <= r; dx++) fn(cx + dx, cy + dy, dx, dy);
        }
    }

    template <typename F>
    bool AnyInRing(const int cx, const int cy, const int r, F&& pred)
    {
        for (int dy = -r; dy <= r; dy++) {
            for (int dx = -r; dx <= r; dx++) {
                if (pred(cx + dx, cy + dy, dx, dy)) return true;
            }
        }
        return false;
    }

    struct CartoGrid {
        const uint32_t* bits = nullptr;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t dword_count = 0;

        bool InGrid(const int cx, const int cy) const
        {
            return cx >= 0 && cy >= 0 && static_cast<uint32_t>(cx) < width && static_cast<uint32_t>(cy) < height;
        }

        // Off-grid and past the synced array read as unexplored, because that is what the game fogs.
        bool IsExplored(const int cx, const int cy) const
        {
            if (!InGrid(cx, cy) || !bits) return false;
            const uint32_t word = static_cast<uint32_t>(cy) * RowWords(width) + (static_cast<uint32_t>(cx) >> 5);
            return word < dword_count && (bits[word] >> (static_cast<uint32_t>(cx) & 31) & 1);
        }
    };

    bool GetCartoGrid(CartoGrid& out);

    struct StandCell {
        bool reachable = false; // gate-dependent: where we may actually send the player
        // Terrain, so it survives a gate change; read over a fog tile's 3x3 block, never at the tile.
        bool navmesh = false;
        GW::GamePos pos{}; // somewhere inside the cell you can actually stand
        int reveals = 0;   // still-foggy cells this spot would credit
    };

    // Standability never changes within a map, so it is swept once and kept for the session.
    struct MapProbe {
        std::map<std::pair<int, int>, StandCell> cells;
        // Slivers a wide-range visit failed to credit; these stop counting beyond one tile away.
        std::set<std::pair<int, int>> strict;
        std::set<std::pair<int, int>> skipped;
        // Reachability depends on gate state, so a mismatch means the cached answers are stale.
        std::vector<uint32_t> blocked_planes;
        bool complete = false;
    };

    // Always valid: off the world map it points at an empty probe.
    extern MapProbe* probe;

    enum class FogSkip { PastMapBoundary, NoGroundInRange, GlitchOnly, Unreachable, NeverCredits };

    struct UncoverableCell {
        int cx = 0, cy = 0;
        FogSkip why = FogSkip::NoGroundInRange;
    };

    extern std::vector<UncoverableCell> uncoverable_cells;
    extern int explored_tiles;
    extern int unexpected_tiles;
    extern int coverable_tiles;

    struct ContinentMask {
        int continent = -1;
        int x0 = 0, y0 = 0, w = 0, h = 0;
        // Clipped per map at bake time, plus the raw ground - the only way to tell this map's claim from next door's.
        const CartographyData::Mask* credit = nullptr;
        const CartographyData::Mask* raw = nullptr;
        // Always the permissive pair, so a square can be told apart from one nothing can credit.
        const CartographyData::Mask* glitch_only = nullptr;
        const CartographyData::Mask* raw_any = nullptr;
        // Every trapezoid the map files hold, walkable from an entrance or not.
        const CartographyData::Mask* any_credit = nullptr;
        const CartographyData::Mask* any_raw = nullptr;

        static bool Sample(const CartographyData::Mask* m, const int cx, const int cy)
        {
            if (!m) return false;
            const int lx = cx - m->x0, ly = cy - m->y0;
            if (lx < 0 || ly < 0 || lx >= m->width || ly >= m->height) return false;
            const size_t bit = static_cast<size_t>(ly) * m->width + lx;
            if (bit / 8 >= static_cast<size_t>(m->byte_count)) return false;
            return m->bits[bit >> 3] >> (bit & 7) & 1;
        }

        bool Get(const int cx, const int cy) const { return Sample(credit, cx, cy); }
        bool RawGet(const int cx, const int cy) const { return Sample(raw, cx, cy); }
        bool AnyGroundAt(const int cx, const int cy) const { return Sample(raw_any, cx, cy); }
        bool Empty() const { return !credit; }
        // Creditable only if you Shadow-step through a gate to get there.
        bool NeedsGlitch(const int cx, const int cy) const { return !Get(cx, cy) && Sample(glitch_only, cx, cy); }
    };

    extern ContinentMask continent_mask;

    struct FogRect {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;

        bool operator==(const FogRect&) const = default;
        bool Empty() const { return x1 <= x0 || y1 <= y0; }
        bool Contains(const int cx, const int cy) const { return cx >= x0 && cy >= y0 && cx < x1 && cy < y1; }

        void Add(const int cx, const int cy)
        {
            if (Empty()) *this = {cx, cy, cx + 1, cy + 1};
            else *this = {std::min(x0, cx), std::min(y0, cy), std::max(x1, cx + 1), std::max(y1, cy + 1)};
        }
    };

    struct FogKey {
        int continent = -1;
        int radius = 0;
        bool glitch = false;
        uint32_t grid_width = 0, grid_height = 0;
        FogRect region;

        bool operator==(const FogKey&) const = default;
    };

    bool StandableWithin(const ContinentMask& mask, int cx, int cy, int radius, bool permissive = false);
    bool SyncFog(const FogKey& key, const CartoGrid& grid);
    bool FogBakeFinished();
    bool FogReady(int continent);
    bool FogAt(int cx, int cy);
    int FogCoverableTotal();
    void SummariseFog(const FogRect& map, bool whole_continent, int& fog_on_map, int& uncoverable_on_map,
                      std::vector<UncoverableCell>& uncoverable, size_t uncoverable_max);
    void DrawFogLayer(ImDrawList* dl, MapOverlay::Project project, const FogRect& visible);
    void ReleaseFog();

    // The live navmesh grid, kept private to the widget; this is all the probe log needs of it.
    struct NavGridInfo {
        int x0, y0, width, height, ground_count, stand_count;
        bool built;
    };

    NavGridInfo GetNavGridInfo();
    bool NavInGrid(int cx, int cy);
    bool NavGroundAt(int cx, int cy);

    extern std::pair<int, int> map_rect_min, map_rect_max;

    bool EnsureMapRect();
    bool InMapBounds(int cx, int cy);
    bool InCreditableBoundsOf(GW::Constants::MapID map_id, int cx, int cy, int slack = kBoundarySlack);
    bool CellCreditableFrom(int dx, int dy, int fx, int fy);
    bool FogCellCoverable(int cx, int cy);
    bool ThisMapCanCredit(int cx, int cy);

    // `gates` block the walk; `honour_no_pathing` respects the 0x04 portal flag.
    std::unordered_set<const GW::PathingTrapezoid*> Flood(const Pathing::PathingMapData& data,
                                                          const std::vector<const GW::PathingTrapezoid*>& seeds,
                                                          const std::vector<Pathing::TravelDoorway>& gates,
                                                          bool honour_no_pathing = true);

    // Where a player can actually be standing, and the same ground walked as if gates did not stop you.
    void PlayableTrapezoids(const Pathing::PathingMapData& data,
                            std::unordered_set<const GW::PathingTrapezoid*>& gated_out,
                            std::unordered_set<const GW::PathingTrapezoid*>& open_out);

    // Converted through the trapezoid's own map anchor, not the loaded map's. `fn` takes (cx, cy).
    template <typename F>
    void ForEachTileOfTrapezoid(const GW::Vec2f& anchor, const GW::PathingTrapezoid& trap, F&& fn)
    {
        const GW::GamePos lo{std::min(trap.XTL, trap.XBL), trap.YB};
        const GW::GamePos hi{std::max(trap.XTR, trap.XBR), trap.YT};
        const auto to_world = [&anchor](const GW::GamePos& p) {
            return GW::Vec2f{p.x / kGwinchesPerWorldMapUnit + anchor.x, -p.y / kGwinchesPerWorldMapUnit + anchor.y};
        };
        const auto to_game = [&anchor](const float x, const float y) {
            return GW::GamePos{(x - anchor.x) * kGwinchesPerWorldMapUnit, (anchor.y - y) * kGwinchesPerWorldMapUnit};
        };
        const GW::Vec2f a = to_world(lo), b = to_world(hi);
        const int x0 = ContactTileMin(std::min(a.x, b.x));
        const int y0 = ContactTileMin(std::min(a.y, b.y));
        const int x1 = ContactTileMax(std::max(a.x, b.x));
        const int y1 = ContactTileMax(std::max(a.y, b.y));
        for (int cy = y0; cy <= y1; cy++) {
            for (int cx = x0; cx <= x1; cx++) {
                const auto ca = to_game(cx * kWorldMapUnitsPerCell, cy * kWorldMapUnitsPerCell);
                const auto cb = to_game((cx + 1) * kWorldMapUnitsPerCell, (cy + 1) * kWorldMapUnitsPerCell);
                GW::Vec2f footing{};
                if (Pathing::TrapezoidOverlapsBox(&trap, {std::min(ca.x, cb.x), std::min(ca.y, cb.y)},
                                                  {std::max(ca.x, cb.x), std::max(ca.y, cb.y)}, footing, true)) {
                    fn(cx, cy);
                }
            }
        }
    }

#ifdef _DEBUG
    void LogProbe(const GW::Vec2f& at);
    void StartBake();
    void StepBake();
    bool BakeRunning();
    void DrawBakeSettings();
#endif
}
