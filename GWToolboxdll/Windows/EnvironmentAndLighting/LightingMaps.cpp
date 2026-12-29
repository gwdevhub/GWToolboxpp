#include "stdafx.h"

#include <Modules/GwDatModule.h>
#include <Modules/Resources.h>
#include <Windows/EnvironmentAndLighting/LightingMaps.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr float kLampPeak = .6f, kLampSaturation = .5f, kLampShare = .01f, kLampShareMax = .35f;
    // Bulbs sit on dark wire (0.22 on the Wintersday garland); a glowing panel or a wooden prop with orange glints is brighter all over (0.43).
    constexpr float kLampBackground = .3f;
    constexpr size_t kBackgroundBins = 32;
    // A bulb is a solid spot (31 texels on the Wintersday garland); leaves and glints catch the light in specks of one or two.
    constexpr float kMinBulbTexels = 6.f;

    std::mutex lock;
    std::unordered_map<uint32_t, std::shared_ptr<const LightingMap>> maps;
    std::unordered_set<uint32_t> pending;

    struct Texel {
        float r, g, b, a;
    };

    Texel Unpack(const uint32_t argb) { return {((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f, (argb >> 24) / 255.f}; }

    float PeakOf(const Texel& t) { return std::max({t.r, t.g, t.b}); }

    bool IsLamp(const Texel& t)
    {
        const auto peak = PeakOf(t);
        return t.a >= .5f && peak >= kLampPeak && (peak - std::min({t.r, t.g, t.b})) / peak >= kLampSaturation;
    }

    std::shared_ptr<const LightingMap> Analyse(const uint32_t file_id)
    {
        auto map = std::make_shared<LightingMap>();
        std::vector<uint32_t> argb;
        uint32_t width = 0, height = 0;
        if (!GwDatModule::DecodeTexture(file_id, &argb, &width, &height)) return map;
        // The device path skips textures this small or large, so the file path keeps to the same ones.
        map->measured = width >= 4 && height >= 4 && width <= 1024 && height <= 1024;
        if (map->measured) TextureEmission::MeasureArgb(argb, width, height, &map->alpha_weighted, &map->opaque);
        std::vector<uint8_t> lamp(argb.size(), 0);
        auto covered = 0.f, lamps = 0.f;
        std::array<float, kBackgroundBins> background{};
        for (size_t i = 0; i < argb.size(); ++i) {
            const auto t = Unpack(argb[i]);
            if (t.a < .5f) continue;
            covered += 1.f;
            if (IsLamp(t)) {
                lamp[i] = 1;
                lamps += 1.f;
            }
            else ++background[std::min(kBackgroundBins - 1, static_cast<size_t>(PeakOf(t) * kBackgroundBins))];
        }
        const auto share = covered > 0.f ? lamps / covered : 0.f;
        auto below = 0.f;
        size_t median_bin = 0;
        while (median_bin < kBackgroundBins && (below += background[median_bin]) < (covered - lamps) * .5f) ++median_bin;
        map->lamps = share >= kLampShare && share <= kLampShareMax && (median_bin + .5f) / kBackgroundBins <= kLampBackground;
        if (!map->lamps) return map;
        // Each run of touching lamp texels is one bulb.
        std::vector<uint32_t> stack;
        std::vector<float> sizes;
        for (uint32_t start = 0; start < lamp.size(); ++start) {
            if (lamp[start] != 1) continue;
            lamp[start] = 2;
            stack.assign(1, start);
            auto u = 0.f, v = 0.f, count = 0.f, strength = 0.f;
            Rgb color;
            while (!stack.empty()) {
                const auto i = stack.back();
                stack.pop_back();
                const auto x = i % width, y = i / width;
                const auto t = Unpack(argb[i]);
                u += static_cast<float>(x) + .5f;
                v += static_cast<float>(y) + .5f;
                color = {color.r + t.r, color.g + t.g, color.b + t.b};
                strength += PeakOf(t);
                count += 1.f;
                const auto visit = [&](const uint32_t next) {
                    if (lamp[next] != 1) return;
                    lamp[next] = 2;
                    stack.push_back(next);
                };
                if (x > 0) visit(i - 1);
                if (x + 1 < width) visit(i + 1);
                if (y > 0) visit(i - width);
                if (y + 1 < height) visit(i + width);
            }
            sizes.push_back(count);
            if (count < kMinBulbTexels * .5f) continue;
            map->spots.push_back({u / count / static_cast<float>(width), v / count / static_cast<float>(height), Scale(color, 1.f / Peak(color)), strength / count});
        }
        const auto all_spots = static_cast<float>(sizes.size());
        const auto speckles = std::ranges::count_if(sizes, [](const float size) { return size < kMinBulbTexels; });
        if (sizes.empty() || static_cast<float>(speckles) > all_spots * .5f) {
            map->lamps = false;
            map->spots.clear();
        }
        return map;
    }
} // namespace

namespace EnvironmentAndLighting::LightingMaps {
    bool Find(const uint32_t file_id, std::shared_ptr<const LightingMap>* out)
    {
        if (!file_id) return false;
        std::lock_guard guard(lock);
        if (const auto found = maps.find(file_id); found != maps.end()) {
            *out = found->second;
            return true;
        }
        if (pending.insert(file_id).second) {
            Resources::EnqueueWorkerTask([file_id] {
                auto map = Analyse(file_id);
                std::lock_guard done(lock);
                if (pending.erase(file_id)) maps[file_id] = std::move(map);
            });
        }
        return false;
    }

    void Release()
    {
        std::lock_guard guard(lock);
        maps.clear();
        pending.clear();
    }
} // namespace EnvironmentAndLighting::LightingMaps
