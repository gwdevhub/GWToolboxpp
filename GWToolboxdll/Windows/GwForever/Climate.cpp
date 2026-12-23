#include "stdafx.h"

#include <Windows/GwForever/Climate.h>

namespace {
    using namespace GwForever;

    constexpr uint16_t kIndoorsIndoor[] = {
        27, 120, 132, 145, 190, 197, 226, 232, 241, 266, 271, 274, 307, 327, 377, 387, 393, 413, 434, 436, 475, 520, 560, 567, 568, 570, 571, 573,
        574, 575, 576, 577, 578, 579, 580, 581, 582, 583, 584, 585, 604, 605, 606, 607, 608, 609, 612, 613, 614, 615, 616, 617, 618, 619, 620, 621,
        622, 623, 625, 626, 627, 628, 629, 630, 631, 632, 633, 634, 635, 636, 637, 642, 646, 652, 655, 656, 657, 658, 659, 660, 661, 662, 663, 666,
        667, 668, 670, 671, 672, 673, 676, 677, 691, 692, 693, 701, 704, 726, 781, 782, 791, 821, 845, 860, 869, 876,
    };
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
        assign(Region::Indoors, Biome::Indoor, kIndoorsIndoor);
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
        {Region::Automatic, Region::Indoors, 1.f, 1.f, 1.f, 0.f, 0.f, {.21f, .46f, .74f}},
        {Region::Ascalon, Region::Ascalon, 1.f, 1.f, .91f, .65f, 1.f, {.21f, .49f, .78f}},
        {Region::Kryta, Region::Kryta, 1.02f, .90f, 1.25f, 1.f, 1.08f, {.105f, .49f, .78f}},
        {Region::Shiverpeaks, Region::Shiverpeaks, 1.13f, 1.17f, 1.14f, .73f, .92f, {.235f, .455f, .745f}},
        {Region::CrystalDesert, Region::CrystalDesert, .65f, .80f, 1.08f, .11f, .74f, {.155f, .415f, .67f}},
        {Region::Maguuma, Region::Cantha, 1.03f, 1.11f, .62f, 1.20f, 1.36f, {.15f, .405f, .585f}},
        {Region::Maguuma, Region::Maguuma, 1.14f, 1.24f, .75f, 1.32f, 1.21f, {.135f, .425f, .62f}},
        {Region::RuinedAscalon, Region::RuinedAscalon, .86f, 1.07f, 1.15f, .22f, .82f, {.375f, .406f, .515f}},
        {Region::RingOfFire, Region::RingOfFire, 1.16f, 1.31f, 1.06f, .23f, .89f, {.315f, .305f, .426f}},
        {Region::Elona, Region::Elona, .80f, .92f, 1.2f, .25f, .89f, {.20f, .455f, .68f}},
        {Region::Cantha, Region::Kryta, .97f, .92f, .75f, .91f, 1.07f, {.222f, .438f, .645f}},
        {Region::Indoors, Region::Indoors, 1.f, 1.f, 1.f, 0.f, 0.f, {.21f, .46f, .74f}},
    };
    static_assert(std::size(kClimates) == static_cast<size_t>(Biome::Count));

    constexpr Climate kEchovaldClimate = {Region::Maguuma, Region::Cantha, 1.10f, 1.23f, .58f, 1.34f, 1.48f, {.119f, .332f, .438f}};
    constexpr Climate kJadeSeaClimate = {Region::Kryta, Region::Kryta, .81f, .81f, 1.12f, .72f, 1.02f, {.068f, .532f, .628f}};
    constexpr Climate kShingJeaClimate = {Region::Cantha, Region::Ascalon, .89f, .98f, .79f, .91f, 1.12f, {.166f, .519f, .758f}};
    constexpr Climate kIstanClimate = {Region::Elona, Region::Kryta, .76f, .89f, 1.19f, .78f, 1.f, {.084f, .51f, .713f}};
    constexpr Climate kDesolationClimate = {Region::RingOfFire, Region::CrystalDesert, .72f, .91f, 1.25f, .19f, .63f, {.427f, .426f, .348f}};

    constexpr SkyPalette kSkies[] = {
        {0xc3d9eb, 0xffac79, 0x02040c, 0x101f38, 0x748eb6, 0.f, 1.f, 1.f, 1.f, 0.f},
        {0xffebcc, 0xff9274, 0x0b102b, 0x2d4376, 0x8e92c0, .14f, 1.08f, .9f, 1.05f, .09f},
        {0xa2f4f8, 0xff967d, 0x03132b, 0x175581, 0x6698c2, -.44f, .83f, 1.22f, 1.12f, .09f},
        {0xd4eaff, 0xffbb9a, 0x050b28, 0x284278, 0x7087b1, .77f, .79f, 1.8f, 1.24f, .07f},
        {0xffdc9e, 0xff7025, 0x10082d, 0x633750, 0xaa7c83, -.25f, .40f, 2.4f, 1.63f, .19f},
        {0xbfeae0, 0xf2959e, 0x031728, 0x104660, 0x638d9a, .45f, 1.28f, .68f, .84f, .06f},
        {0x9fe0d4, 0xff9276, 0x05171e, 0x125049, 0x527383, -.81f, 1.53f, .65f, .73f, .12f},
        {0xf2bc8e, 0xe85232, 0x1b0c1e, 0x673438, 0x7d5964, .30f, .58f, 1.55f, .71f, .34f},
        {0xff9063, 0xff431d, 0x19061b, 0xa5261b, 0x593849, -.61f, .72f, 1.28f, .42f, .66f},
        {0xf7dfb0, 0xff8741, 0x120e2d, 0x573357, 0x9d8187, .32f, .69f, 1.4f, 1.33f, .15f},
        {0xbed0e5, 0xe08c7a, 0x0c1027, 0x6e4845, 0x777794, -.12f, .66f, 1.72f, .42f, .45f},
        {0xc3d9eb, 0xffac79, 0x02040c, 0x101f38, 0x748eb6, 0.f, 1.f, 1.f, 1.f, 0.f},
    };
    static_assert(std::size(kSkies) == static_cast<size_t>(Biome::Count));

    constexpr SkyPalette kFarNorthSky = {0xc5efff, 0xf7a2a3, 0x030b21, 0x18567c, 0x6985ab, .52f, .78f, 1.65f, 1.42f, .09f};
    constexpr SkyPalette kJadeSeaSky = {0x91f5da, 0xffaba0, 0x011a28, 0x10726e, 0x558d97, -.63f, .60f, 1.41f, 1.14f, .22f};
    constexpr SkyPalette kEchovaldSky = {0xa9d2cd, 0xd78eb7, 0x061124, 0x164653, 0x51637e, 1.23f, 1.19f, .81f, .73f, .12f};
    constexpr SkyPalette kShingJeaSky = {0xddeee2, 0xff9897, 0x0e1233, 0x383e77, 0x8e92be, -.45f, .79f, 1.65f, 1.18f, .15f};
    constexpr SkyPalette kIstanSky = {0xb4f4ed, 0xff9958, 0x031332, 0x255184, 0x7183b1, .38f, .76f, 1.18f, 1.29f, .10f};
    constexpr SkyPalette kDesolationSky = {0xe7d881, 0xe57d29, 0x1b1514, 0x82712c, 0x857051, .08f, .52f, 1.82f, .47f, .31f};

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
} // namespace

namespace GwForever {
    MapProfile GetMapProfile(const GW::Constants::MapID map_id)
    {
        const auto index = static_cast<size_t>(map_id);
        return index < kMapProfiles.size() ? kMapProfiles[index] : MapProfile{};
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

    const SkyPalette& GetSkyPalette(const MapProfile& profile, const GW::Constants::MapID map_id)
    {
        if (profile.biome == Biome::Snow && GetAuroraChance(map_id)) return kFarNorthSky;
        if (profile.region == Region::Cantha) {
            if (profile.biome == Biome::Forest) return kEchovaldSky;
            if (profile.biome == Biome::Coast && Contains(kJadeSea, map_id)) return kJadeSeaSky;
            if (profile.biome == Biome::Meadow || profile.biome == Biome::Coast) return kShingJeaSky;
        }
        if (profile.region == Region::Elona) {
            if (profile.biome == Biome::Coast) return kIstanSky;
            if (profile.biome == Biome::Desert) return kDesolationSky;
        }
        return kSkies[static_cast<size_t>(profile.biome)];
    }

    const AirPalette& GetAirPalette(const Region region) { return kAir[static_cast<size_t>(region)]; }

    uint32_t GetAuroraChance(const GW::Constants::MapID map_id)
    {
        if (Contains(kFarNorth, map_id)) return 32;
        if (Contains(kNorthernShiverpeaks, map_id)) return 12;
        return 0;
    }
} // namespace GwForever
