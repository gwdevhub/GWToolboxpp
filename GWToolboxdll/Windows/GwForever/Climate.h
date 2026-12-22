#pragma once

#include <GWCA/Constants/Maps.h>

namespace GwForever {
    enum class Region : uint8_t { Automatic, Ascalon, Kryta, Shiverpeaks, CrystalDesert, Cantha, RuinedAscalon, Elona, Maguuma, RingOfFire, Indoors, Count };
    enum class Biome : uint8_t { Native, Meadow, Coast, Snow, Desert, Forest, Jungle, Ash, Volcanic, Steppe, Urban, Indoor, Count };

    struct Rgb {
        float r = 0.f, g = 0.f, b = 0.f;
    };

    constexpr Rgb FromHex(const uint32_t color)
    {
        return {((color >> 16) & 0xff) / 255.f, ((color >> 8) & 0xff) / 255.f, (color & 0xff) / 255.f};
    }

    struct Climate {
        Region air = Region::Automatic;
        Region weather_front = Region::Automatic;
        float cloud_coverage = 1.f, cloud_scale = 1.f, wind = 1.f, mist = 0.f, rays = 0.f;
        Rgb zenith;
    };

    struct SkyPalette {
        uint32_t daylight, sunset, nocturne, night_rim, cloud_base;
        float azimuth, stretch, cirrus, stars, low_glow;
    };

    struct AirPalette {
        Rgb day, night;
        float haze, shafts;
    };

    struct MapProfile {
        Region region = Region::Automatic;
        Biome biome = Biome::Native;
    };

    MapProfile GetMapProfile(GW::Constants::MapID map_id);
    Biome GetDefaultBiome(Region region);
    const char* GetRegionName(Region region);
    const Climate& GetClimate(const MapProfile& profile, GW::Constants::MapID map_id);
    const SkyPalette& GetSkyPalette(const MapProfile& profile, GW::Constants::MapID map_id);
    const AirPalette& GetAirPalette(Region region);
    uint32_t GetAuroraChance(GW::Constants::MapID map_id);
} // namespace GwForever
