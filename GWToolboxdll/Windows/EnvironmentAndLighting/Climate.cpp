#include "stdafx.h"

#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/MapMgr.h>

#include <Windows/EnvironmentAndLighting/Climate.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr uint16_t kAscalonMeadow[] = {
        146, 147, 148, 160, 161, 163, 164, 165, 166, 779, 859, 875,
    };
    constexpr uint16_t kAscalonForest[] = {
        162, 858,
    };
    constexpr uint16_t kRuinedAscalonAsh[] = {
        13, 28, 29, 30, 32, 33, 36, 39, 40, 81, 101, 102, 103, 104, 105, 106, 107, 131, 135, 727, 728, 729,
    };
    constexpr uint16_t kAscalonSteppe[] = {
        647, 648, 649, 650, 651, 665, 669,
    };
    constexpr uint16_t kKrytaCoast[] = {
        14, 15, 16, 19, 53, 55, 62, 63, 137, 385, 415, 418, 839, 840, 841, 842, 844, 849, 853,
    };
    constexpr uint16_t kKrytaForest[] = {
        17, 18, 56, 60, 61, 64, 138, 788, 837, 848, 852,
    };
    constexpr uint16_t kKrytaMeadow[] = {
        54, 57, 58, 59, 73, 136, 713, 843, 846, 850,
    };
    constexpr uint16_t kShiverpeaksSnow[] = {
        20, 21, 22, 23, 24, 25, 26, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 133, 134, 155, 156, 157, 158, 159, 191, 206, 482, 499,
        513, 546, 548, 553, 643, 644, 645, 654, 675, 678, 707, 708, 783, 854,
    };
    constexpr uint16_t kCrystalDesertDesert[] = {
        38, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 152, 153, 154,
    };
    constexpr uint16_t kMaguumaJungle[] = {
        10, 11, 12, 41, 42, 43, 44, 45, 46, 47, 48, 49, 139, 140, 141, 142, 471, 485, 501, 558, 569, 572, 638, 640, 664, 711, 847, 851,
    };
    constexpr uint16_t kMaguumaCoast[] = {
        624, 641,
    };
    constexpr uint16_t kMaguumaForest[] = {
        566, 639,
    };
    constexpr uint16_t kRingOfFireVolcanic[] = {
        35, 121, 122, 123, 124,
    };
    constexpr uint16_t kCanthaForest[] = {
        77, 128, 129, 130, 195, 201, 205, 209, 210, 211, 218, 222, 230, 244, 262, 267, 272, 283, 286, 287, 348, 349, 388, 390, 870,
    };
    constexpr uint16_t kCanthaUrban[] = {
        31, 51, 194, 215, 216, 217, 220, 225, 233, 239, 240, 256, 260, 261, 264, 265, 269, 270, 284, 290, 291, 292, 301, 302, 303, 304, 305, 400, 417,
        789, 861, 862, 863, 866, 867, 872, 873,
    };
    constexpr uint16_t kCanthaMeadow[] = {
        212, 213, 214, 236, 238, 242, 245, 246, 249, 251, 252, 257, 258, 285, 313, 416, 505, 509, 511, 512, 864, 871,
    };
    constexpr uint16_t kCanthaCoast[] = {
        144, 193, 196, 198, 199, 200, 202, 203, 204, 219, 224, 227, 234, 235, 237, 247, 250, 263, 268, 273, 277, 278, 279, 280, 288, 289, 297, 298,
        350, 389, 391, 506, 507, 508, 510, 784, 865,
    };
    constexpr uint16_t kElonaCoast[] = {
        370, 371, 375, 382, 405, 422, 426, 429, 432, 447, 449, 456, 457, 460, 477, 483, 486, 487, 488, 489, 490, 493, 514, 517, 543, 544, 554, 556,
    };
    constexpr uint16_t kElonaSteppe[] = {
        369, 372, 373, 376, 378, 379, 380, 381, 384, 386, 392, 394, 395, 396, 397, 398, 399, 401, 402, 403, 404, 406, 407, 414, 419, 421, 424, 425,
        427, 428, 430, 431, 433, 435, 458, 459, 476, 479, 481, 491, 500, 502, 515, 518, 519, 521, 790,
    };
    constexpr uint16_t kElonaJungle[] = {
        484, 492, 516,
    };
    constexpr uint16_t kElonaDesert[] = {
        437, 438, 439, 440, 441, 442, 443, 444, 446, 448, 478, 480, 524, 525, 545,
    };
    constexpr uint16_t kJadeSea[] = {193, 198, 199, 200, 202, 203, 204, 219, 224, 227, 234, 247, 263, 268, 273, 277, 278, 279, 288, 289, 297, 298, 350, 389, 391};
    constexpr uint16_t kFarNorth[] = {482, 499, 513, 546, 548, 553, 643, 644, 645, 650, 654, 675, 678, 707, 708, 854};
    constexpr uint16_t kNorthernShiverpeaks[] = {21, 25, 88, 89, 99, 100, 133, 134};

    constexpr size_t kMapCount = 1024;

    constexpr auto kMapProfiles = [] {
        std::array<MapProfile, kMapCount> profiles{};
        const auto assign = [&profiles](const Region region, const Biome biome, const auto& ids) {
            for (const auto id : ids) profiles[id] = {region, biome};
        };
        assign(Region::Ascalon, Biome::Meadow, kAscalonMeadow);
        assign(Region::Ascalon, Biome::Forest, kAscalonForest);
        assign(Region::RuinedAscalon, Biome::Ash, kRuinedAscalonAsh);
        assign(Region::Ascalon, Biome::Steppe, kAscalonSteppe);
        assign(Region::Kryta, Biome::Coast, kKrytaCoast);
        assign(Region::Kryta, Biome::Forest, kKrytaForest);
        assign(Region::Kryta, Biome::Meadow, kKrytaMeadow);
        assign(Region::Shiverpeaks, Biome::Snow, kShiverpeaksSnow);
        assign(Region::CrystalDesert, Biome::Desert, kCrystalDesertDesert);
        assign(Region::Maguuma, Biome::Jungle, kMaguumaJungle);
        assign(Region::Maguuma, Biome::Coast, kMaguumaCoast);
        assign(Region::Maguuma, Biome::Forest, kMaguumaForest);
        assign(Region::RingOfFire, Biome::Volcanic, kRingOfFireVolcanic);
        assign(Region::Cantha, Biome::Forest, kCanthaForest);
        assign(Region::Cantha, Biome::Urban, kCanthaUrban);
        assign(Region::Cantha, Biome::Meadow, kCanthaMeadow);
        assign(Region::Cantha, Biome::Coast, kCanthaCoast);
        assign(Region::Elona, Biome::Coast, kElonaCoast);
        assign(Region::Elona, Biome::Steppe, kElonaSteppe);
        assign(Region::Elona, Biome::Jungle, kElonaJungle);
        assign(Region::Elona, Biome::Desert, kElonaDesert);
        return profiles;
    }();

    template <size_t N>
    bool Contains(const uint16_t (&ids)[N], const GW::Constants::MapID map_id)
    {
        return std::ranges::binary_search(ids, static_cast<uint32_t>(map_id));
    }

    constexpr const char* kRegionNames[] = {
        "Automatic", "Ascalon (pre-Searing)", "Kryta", "Shiverpeaks", "Crystal Desert", "Cantha", "Ascalon (post-Searing)", "Elona", "Maguuma", "Ring of Fire", "Indoors"
    };
    static_assert(std::size(kRegionNames) == static_cast<size_t>(Region::Count));

    constexpr Climate kClimates[] = {
        {Region::Automatic, Region::Indoors, 1.f, 1.f, 1.f, 0.f, 0.f},
        {Region::Ascalon, Region::Ascalon, 1.f, 1.f, .91f, .65f, 1.f},
        {Region::Kryta, Region::Kryta, 1.02f, .90f, 1.25f, 1.f, 1.08f},
        {Region::Shiverpeaks, Region::Shiverpeaks, 1.13f, 1.17f, 1.14f, .73f, .92f},
        {Region::CrystalDesert, Region::CrystalDesert, .65f, .80f, 1.08f, .11f, .74f},
        {Region::Maguuma, Region::Cantha, 1.03f, 1.11f, .62f, 1.20f, 1.36f},
        {Region::Maguuma, Region::Maguuma, 1.14f, 1.24f, .75f, 1.32f, 1.21f},
        {Region::RuinedAscalon, Region::RuinedAscalon, .86f, 1.07f, 1.15f, .22f, .82f},
        {Region::RingOfFire, Region::RingOfFire, 1.16f, 1.31f, 1.06f, .23f, .89f},
        {Region::Elona, Region::Elona, .80f, .92f, 1.2f, .25f, .89f},
        {Region::Cantha, Region::Kryta, .97f, .92f, .75f, .91f, 1.07f},
        {Region::Indoors, Region::Indoors, 1.f, 1.f, 1.f, 0.f, 0.f},
    };
    static_assert(std::size(kClimates) == static_cast<size_t>(Biome::Count));

    constexpr Climate kEchovaldClimate = {Region::Maguuma, Region::Cantha, 1.10f, 1.23f, .58f, 1.34f, 1.48f};
    constexpr Climate kJadeSeaClimate = {Region::Kryta, Region::Kryta, .81f, .81f, 1.12f, .72f, 1.02f};
    constexpr Climate kShingJeaClimate = {Region::Cantha, Region::Ascalon, .89f, .98f, .79f, .91f, 1.12f};
    constexpr Climate kIstanClimate = {Region::Elona, Region::Kryta, .76f, .89f, 1.19f, .78f, 1.f};
    constexpr Climate kDesolationClimate = {Region::RingOfFire, Region::CrystalDesert, .72f, .91f, 1.25f, .19f, .63f};

    constexpr AirPalette kAir[] = {
        {{.73f, .84f, .97f}, {.078f, .215f, .410f}, .84f, 1.00f},
        {{.84f, .88f, .83f}, {.100f, .215f, .390f}, .77f, 1.03f},
        {{.66f, .88f, .92f}, {.058f, .251f, .395f}, 1.06f, 1.14f},
        {{.78f, .88f, 1.f}, {.125f, .262f, .464f}, .82f, .91f},
        {{1.f, .82f, .62f}, {.185f, .171f, .355f}, .39f, .66f},
        {{.68f, .84f, .85f}, {.057f, .235f, .352f}, 1.03f, 1.11f},
        {{.94f, .74f, .60f}, {.154f, .145f, .264f}, .51f, .74f},
        {{1.f, .86f, .69f}, {.156f, .196f, .377f}, .57f, .78f},
        {{.56f, .825f, .738f}, {.037f, .225f, .305f}, 1.29f, 1.28f},
        {{.90f, .63f, .50f}, {.223f, .139f, .242f}, .48f, .61f},
        {{0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, 0.f, 0.f},
    };
    static_assert(std::size(kAir) == static_cast<size_t>(Region::Count));

    constexpr MapProfile kGameRegions[] = {
        {Region::Kryta, Biome::Meadow},           {Region::Maguuma, Biome::Jungle},       {Region::RuinedAscalon, Biome::Ash},   {Region::Shiverpeaks, Biome::Snow},
        {Region::CrystalDesert, Biome::Desert},   {Region::CrystalDesert, Biome::Desert}, {Region::RingOfFire, Biome::Volcanic}, {Region::Ascalon, Biome::Meadow},
        {Region::Cantha, Biome::Urban},           {Region::Cantha, Biome::Forest},        {Region::Cantha, Biome::Coast},        {Region::Cantha, Biome::Meadow},
        {Region::Elona, Biome::Steppe},           {Region::Elona, Biome::Steppe},         {Region::Elona, Biome::Desert},        {Region::Elona, Biome::Coast},
        {Region::RingOfFire, Biome::Volcanic},    {Region::Maguuma, Biome::Jungle},       {Region::Indoors, Biome::Indoor},      {Region::Shiverpeaks, Biome::Snow},
        {Region::RuinedAscalon, Biome::Ash},      {Region::Kryta, Biome::Coast},          {Region::Elona, Biome::Desert},        {Region::Shiverpeaks, Biome::Snow},
        {Region::Kryta, Biome::Meadow},           {Region::Kryta, Biome::Meadow},         {Region::Kryta, Biome::Meadow},        {Region::Kryta, Biome::Meadow},
    };
    static_assert(std::size(kGameRegions) == GW::Region_DevRegion + 1);
} // namespace

namespace EnvironmentAndLighting {
    MapProfile GetMapProfile(GW::Constants::MapID map_id)
    {
        using enum GW::Constants::MapID;
        constexpr std::pair<GW::Constants::MapID, GW::Constants::MapID> kSeasonal[] = {
            {Lions_Arch_Halloween_outpost, Lions_Arch_outpost},
            {Lions_Arch_Wintersday_outpost, Lions_Arch_outpost},
            {Lions_Arch_Canthan_New_Year_outpost, Lions_Arch_outpost},
            {Ascalon_City_Wintersday_outpost, Ascalon_City_outpost},
            {Droknars_Forge_Halloween_outpost, Droknars_Forge_outpost},
            {Droknars_Forge_Wintersday_outpost, Droknars_Forge_outpost},
            {Tomb_of_the_Primeval_Kings_Halloween_outpost, Tomb_of_the_Primeval_Kings},
            {Shing_Jea_Monastery_Dragon_Festival_outpost, Shing_Jea_Monastery_outpost},
            {Shing_Jea_Monastery_Canthan_New_Year_outpost, Shing_Jea_Monastery_outpost},
            {Kaineng_Center_Canthan_New_Year_outpost, Kaineng_Center_outpost},
            {Kamadan_Jewel_of_Istan_Halloween_outpost, Kamadan_Jewel_of_Istan_outpost},
            {Kamadan_Jewel_of_Istan_Wintersday_outpost, Kamadan_Jewel_of_Istan_outpost},
            {Kamadan_Jewel_of_Istan_Canthan_New_Year_outpost, Kamadan_Jewel_of_Istan_outpost},
            {Eye_of_the_North_outpost_Wintersday_outpost, Eye_of_the_North_outpost},
        };
        for (const auto& [seasonal, everyday] : kSeasonal) {
            if (map_id == seasonal) map_id = everyday;
        }
        const auto index = static_cast<size_t>(map_id);
        if (index < kMapProfiles.size() && kMapProfiles[index].biome != Biome::Native) return kMapProfiles[index];
        const auto info = GW::Map::GetMapInfo(map_id);
        return info && info->region < std::size(kGameRegions) ? kGameRegions[info->region] : kGameRegions[GW::Region_Kryta];
    }

    Biome GetDefaultBiome(const Region region)
    {
        constexpr Biome biomes[] = {
            Biome::Native, Biome::Meadow, Biome::Coast, Biome::Snow, Biome::Desert, Biome::Urban, Biome::Ash, Biome::Steppe, Biome::Jungle, Biome::Volcanic, Biome::Indoor
        };
        static_assert(std::size(biomes) == static_cast<size_t>(Region::Count));
        return biomes[static_cast<size_t>(region)];
    }

    const char* GetRegionName(const Region region) { return kRegionNames[static_cast<size_t>(region)]; }

    const Climate& GetClimate(const MapProfile& profile, const GW::Constants::MapID map_id)
    {
        if (profile.region == Region::Cantha) {
            if (profile.biome == Biome::Forest) return kEchovaldClimate;
            if (profile.biome == Biome::Coast && Contains(kJadeSea, map_id)) return kJadeSeaClimate;
            if (profile.biome == Biome::Meadow || profile.biome == Biome::Coast) return kShingJeaClimate;
        }
        if (profile.region == Region::Elona) {
            if (profile.biome == Biome::Coast) return kIstanClimate;
            if (profile.biome == Biome::Desert) return kDesolationClimate;
        }
        return kClimates[static_cast<size_t>(profile.biome)];
    }

    const AirPalette& GetAirPalette(const Region region) { return kAir[static_cast<size_t>(region)]; }

    uint32_t GetAuroraChance(const GW::Constants::MapID map_id)
    {
        if (Contains(kFarNorth, map_id)) return 32;
        if (Contains(kNorthernShiverpeaks, map_id)) return 12;
        return 0;
    }
} // namespace EnvironmentAndLighting
