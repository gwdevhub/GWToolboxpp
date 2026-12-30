#include "stdafx.h"

#include <DirectXTex.h>
#include <Logger.h>
#include <Modules/Resources.h>
#include <Windows/EnvironmentAndLighting/D3DResources.h>
#include <Windows/EnvironmentAndLighting/SkyTextures.h>

namespace {
    using namespace EnvironmentAndLighting;
    using SkyTextures::Id;

    constexpr float kTau = 6.28318531f;
    constexpr int kCloudSize = 1024;
    constexpr int kCloudMassSize = 256;
    constexpr int kStarSize = 2048;
    constexpr int kAuroraWidth = 2048;
    constexpr int kAuroraHeight = 512;
    constexpr size_t kTextureCount = static_cast<size_t>(Id::Count);

    struct Image {
        int width = 0, height = 0;
        std::vector<uint8_t> bgra;
        std::vector<uint8_t> blocks;
    };

    enum class BakeState : uint8_t { Idle, Baking, Ready, Failed };

    std::array<Image, kTextureCount> images;
    std::array<std::atomic<BakeState>, kTextureCount> bake_states;
    std::array<IDirect3DTexture9*, kTextureCount> textures = {};

    std::array<std::vector<uint8_t>, 2> cloud_mass;
    std::atomic<bool> cloud_mass_ready = false;

    struct FamilyChannel {
        int sheet, channel;
    };
    constexpr FamilyChannel kFamilyChannels[] = {{0, 2}, {0, 0}, {1, 2}, {1, 1}, {1, 0}, {1, 3}, {0, 1}};
    static_assert(std::size(kFamilyChannels) == kCloudFamilyCount);

    uint8_t Pack(const float value) { return static_cast<uint8_t>(255.f * std::clamp(value, 0.f, 1.f) + .5f); }
    float Square(const float value) { return value * value; }
    int Wrap(const int value, const int count) { return (value % count + count) % count; }

    uint32_t Scramble(uint32_t value)
    {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        return value ^ (value >> 16);
    }

    float ToUnit(const uint32_t value) { return static_cast<float>(value >> 8) / 16777216.f; }

    namespace Clouds {
        float Random(const int x, const int y, const int period, const uint32_t seed)
        {
            return ToUnit(Scramble(static_cast<uint32_t>(Wrap(x, period)) * 0x9e3779b9u + static_cast<uint32_t>(Wrap(y, period)) * 0x85ebca6bu + seed * 0x27d4eb2du));
        }

        float Fade(const float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }

        struct Cell {
            int i, j;
            float x, y;
        };

        Cell Locate(const float u, const float v, const int period)
        {
            const auto x = u * period;
            const auto y = v * period;
            return {static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), x, y};
        }

        template <typename Corner>
        float Interpolate(const Cell& cell, Corner&& corner)
        {
            const auto s = Fade(cell.x - cell.i);
            const auto t = Fade(cell.y - cell.j);
            return std::lerp(std::lerp(corner(0, 0), corner(1, 0), s), std::lerp(corner(0, 1), corner(1, 1), s), t);
        }

        float ValueNoise(const float u, const float v, const int period, const uint32_t seed)
        {
            const auto cell = Locate(u, v, period);
            return Interpolate(cell, [&](const int a, const int b) { return Random(cell.i + a, cell.j + b, period, seed); });
        }

        float GradientNoise(const float u, const float v, const int period, const uint32_t seed)
        {
            constexpr float dx[] = {1.f, .7071f, 0.f, -.7071f, -1.f, -.7071f, 0.f, .7071f};
            constexpr float dy[] = {0.f, .7071f, 1.f, .7071f, 0.f, -.7071f, -1.f, -.7071f};
            const auto cell = Locate(u, v, period);
            return Interpolate(cell, [&](const int a, const int b) {
                const auto k = static_cast<int>(8.f * Random(cell.i + a, cell.j + b, period, seed));
                return dx[k] * (cell.x - cell.i - a) + dy[k] * (cell.y - cell.j - b);
            });
        }

        float Fbm(const float u, const float v, int period, const int octaves, const uint32_t seed, const float decay)
        {
            float sum = 0.f, weight = 1.f, total = 0.f;
            for (auto octave = 0; octave < octaves; ++octave, period *= 2, weight *= decay) {
                sum += weight * ValueNoise(u, v, period, seed + octave);
                total += weight;
            }
            return sum / total;
        }

        float Turbulence(const float u, const float v, int period, const int octaves, const uint32_t seed, const float decay = .585f)
        {
            float sum = 0.f, weight = 1.f;
            for (auto octave = 0; octave < octaves; ++octave, period *= 2, weight *= decay) {
                sum += weight * GradientNoise(u + .318f * octave, v + .073f * octave, period, seed + octave);
            }
            return sum;
        }

        float Bank(const float u, const float v, const int period, const uint32_t seed)
        {
            const auto cell = Locate(u, v, period);
            float best = -1.f;
            for (auto a = cell.i - 1; a <= cell.i + 1; ++a) {
                for (auto b = cell.j - 1; b <= cell.j + 1; ++b) {
                    const auto dx = cell.x - a - .15f - .70f * Random(a, b, period, seed);
                    const auto dy = cell.y - b - .15f - .70f * Random(a, b, period, seed + 7);
                    const auto rx = .51f + .49f * Random(a, b, period, seed + 2);
                    const auto ry = .38f + .45f * Random(a, b, period, seed + 3);
                    const auto dome = 1.f - (Square(dx / rx) + Square(dy / ry));
                    const auto bulb = std::sqrt(std::max(0.f, dome)) * (.62f + .38f * Random(a, b, period, seed + 1));
                    const auto join = std::max(0.f, .19f - std::abs(best - bulb));
                    best = std::max(best, bulb) + join * join / .76f;
                }
            }
            return best;
        }

        float Billow(const float u, const float v, const int period, const uint32_t seed)
        {
            const auto cell = Locate(u, v, period);
            float best = 1.2f;
            for (auto a = cell.i - 1; a <= cell.i + 1; ++a) {
                for (auto b = cell.j - 1; b <= cell.j + 1; ++b) {
                    const auto dx = cell.x - a - .06f - .88f * Random(a, b, period, seed);
                    const auto dy = cell.y - b - .06f - .88f * Random(a, b, period, seed + 7);
                    const auto distance = dx * dx + dy * dy + .077f * Random(a, b, period, seed + 11);
                    const auto join = std::max(0.f, .11f - std::abs(best - distance));
                    best = std::min(best, distance) - join * join * (.25f / .11f);
                }
            }
            return .505f - std::sqrt(std::max(best, 0.f));
        }

        float MountainLens(const float lx, const float ly)
        {
            const auto i = static_cast<int>(std::floor(lx));
            const auto j = static_cast<int>(std::floor(ly));
            float lens = 0.f;
            for (auto m = i - 1; m <= i + 1; ++m) {
                for (auto n = j - 1; n <= j + 1; ++n) {
                    const auto key = static_cast<uint32_t>(Wrap(m, 4) + 4 * Wrap(n, 7));
                    const auto dx = (lx - m - .21f - .57f * Random(0, 0, 1, 277 + key)) / (.53f + .39f * Random(0, 0, 1, 411 + key));
                    const auto dy = ly - n - .16f - .54f * Random(0, 0, 1, 545 + key) + .143f * dx * dx;
                    const auto body = .89f - .64f * (dx * dx + dy * dy * 8.6f);
                    const auto top = .77f - .57f * (dx * dx * 1.52f + Square(dy + .247f) * 25.f);
                    const auto rim = .65f - .46f * (dx * dx * 1.14f + Square(dy - .238f) * 49.f);
                    lens = std::max({lens, body, top, rim});
                }
            }
            return lens;
        }

        void BakeTexel(const float u, const float v, const bool variants, uint8_t* out)
        {
            const auto wx = Fbm(u, v, 4, 6, 7, .55f) - .5f;
            const auto wy = Fbm(u, v, 4, 6, 19, .55f) - .5f;
            const auto x = u + .155f * wx + .045f * wy;
            const auto y = v + .138f * wy - .042f * wx;
            const auto macro = Fbm(x, y, 5, 4, 61, .49f) - .5f;
            const auto mid = Fbm(x, y, 10, 5, 85, .51f) - .5f;
            const auto air = Fbm(u, v, 3, 4, 146, .49f) - .5f;
            const auto flow_x = Turbulence(u, v, 8, 6, 913);
            const auto flow_y = Turbulence(u, v, 8, 6, 712);
            const auto w = x + .037f * flow_x;
            const auto h = y + .037f * flow_y;
            const auto rag = Turbulence(w, h, 31, 5, 71, .65f);
            const auto rim = Turbulence(w, h, 73, 4, 43, .62f);
            const auto billow_mid = Billow(w, h, 40, 204);
            const auto roil = .203f * Billow(w, h, 18, 532) + .149f * billow_mid + .096f * Billow(w + .004f * rag, h + .005f * rim, 96, 855) + .091f * rag + .059f * rim;
            const auto locality = Turbulence(w, h, 7, 5, 24);
            const auto hook = v + .115f * wy + .051f * wx + .026f * std::sin(kTau * (u * 2.f + wy * .61f)) + .011f * flow_y;
            const auto fibre = Turbulence(u + .032f * flow_x, hook * 13.f, 16, 3, 436, .54f);
            const auto shear = Turbulence(u + .08f * wx, hook * 3.f, 5, 5, 665, .56f);

            if (!variants) {
                const auto density = .49f + .79f * macro + .30f * (Bank(x, y, 6, 31) - .59f) + .21f * air + .30f * mid + .16f * locality;
                const auto cumulus = density + roil + .128f * (Bank(x, y, 13, 16) - .565f);
                const auto stroke = Turbulence(u + .038f * flow_x, hook * 10.f, 7, 4, 415, .56f);
                const auto cirrus = .422f + .68f * air + .52f * macro + .256f * shear + .168f * locality + .173f * stroke + .127f * fibre + .085f * rag;
                const auto sheet = Turbulence(u + .09f * wx, 2.f * v + .12f * wy, 4, 6, 938, .53f);
                const auto altostratus = .570f + .32f * air + .227f * sheet + .190f * mid + .085f * shear + .059f * rag + .026f * rim;
                out[0] = Pack(cirrus);
                out[1] = Pack(altostratus);
                out[2] = Pack(cumulus);
                out[3] = Pack(air + .5f);
                return;
            }
            const auto ragged = Turbulence(w + .05f * wy, 2.f * h + .071f * wx, 6, 6, 173, .61f);
            const auto stratus = .618f + .59f * air + .30f * ragged + .23f * mid + .117f * locality + .071f * rag + .036f * rim + .055f * billow_mid;
            const auto wave = v + .052f * wy + .019f * flow_y + .014f * std::sin(kTau * (u * 3.f + .4f * wx));
            const auto row = .5f * std::cos(kTau * (wave * 18.f + .40f * wx));
            const auto flock = Billow(u + .071f * wx + .015f * flow_x, wave, 29, 137);
            const auto altocumulus = .46f + .47f * flock + .57f * macro + .41f * air + .105f * row + .16f * mid + .63f * roil + .129f * locality;
            const auto lens = MountainLens((u + .051f * wx + .008f * flow_x) * 4.f, (v + .048f * wy + .006f * flow_y) * 7.f);
            const auto lenticular = .231f + .553f * lens + .41f * air + .100f * shear + .053f * rag + .024f * fibre + .025f * rim + .106f * locality;
            const auto tower = Bank(x - .057f * wy, y + .043f * wx, 4, 311) - .59f;
            const auto cap = Bank(x + wx * .042f, y + wy * .021f, 11, 371) - .586f;
            const auto cumulonimbus = .602f + .86f * macro + .56f * tower + .32f * cap + .39f * mid + .142f * locality + .93f * roil;
            out[0] = Pack(lenticular);
            out[1] = Pack(altocumulus);
            out[2] = Pack(stratus);
            out[3] = Pack(cumulonimbus);
        }

        void Bake(Image& image, const bool variants)
        {
            for (auto j = 0; j < kCloudSize; ++j) {
                for (auto i = 0; i < kCloudSize; ++i) {
                    BakeTexel((i + .5f) / kCloudSize, (j + .5f) / kCloudSize, variants, &image.bgra[4 * (static_cast<size_t>(j) * kCloudSize + i)]);
                }
            }
        }
    } // namespace Clouds

    namespace Stars {
        constexpr uint32_t kRowStride = 11317;

        float Random(const uint32_t value) { return ToUnit(Scramble(value)); }

        float Noise(const float x, const float y)
        {
            const auto i = std::floor(x);
            const auto j = std::floor(y);
            auto a = x - i;
            auto b = y - j;
            a = a * a * (3.f - 2.f * a);
            b = b * b * (3.f - 2.f * b);
            const auto id = static_cast<uint32_t>(static_cast<int>(i)) + static_cast<uint32_t>(static_cast<int>(j)) * kRowStride;
            return std::lerp(std::lerp(Random(id), Random(id + 1), a), std::lerp(Random(id + kRowStride), Random(id + kRowStride + 1), a), b) - .5f;
        }

        float Dust(float x, float y, const int octaves)
        {
            float sum = 0.f, gain = 1.f;
            for (auto octave = 0; octave < octaves; ++octave, gain *= .665f) {
                sum += gain * Noise(x, y);
                const auto previous = x;
                x = x * 1.711f + y * 1.235f + 12.1f;
                y = y * 1.711f - previous * 1.235f + 8.7f;
            }
            return sum;
        }

        void BakeGalaxyTexel(const float x, const float y, const float z, const float grain, uint8_t* out)
        {
            const auto across = (z - .391f * x - .239f * y) * .912f;
            if (std::abs(across) > .68f) return;
            const auto along = std::atan2(.30f * x + .954f * y, .954f * x - .30f * y);
            const auto core = std::exp(-Square(along * 1.53f));
            const auto width = .072f + .057f * core;
            const auto broad = Dust(along * 3.2f + 1.f, across * 4.4f + 83.f, 5);
            const auto middle = Dust(along * 13.4f + 9.f, across * 21.f + 22.f, 6);
            const auto fine = Dust(along * 47.f + 11.f, across * 74.f + 5.f, 4);
            const auto warped = across + .041f * broad + .016f * middle + .003f * fine;
            const auto plume = std::exp(-Square(warped / (width * 1.42f)));
            const auto band = std::exp(-Square(warped / width));
            const auto center = std::exp(-Square(along * 3.2f) - Square((across - .014f) * 9.4f));
            const auto dust = Dust(along * 6.7f + middle * .5f + 6.f, across * 25.f + broad * 2.7f + 65.f, 7);
            const auto lane = std::exp(-Square((warped + .007f + .041f * dust + .009f * fine) / (.013f + .022f * core)));
            const auto spur = std::exp(-Square((warped - .052f + .021f * middle - .039f * broad + .012f * fine) / .012f));
            const auto holes = std::clamp(.17f + .47f * dust + .29f * broad + .23f * fine, 0.f, 1.f);
            const auto veil = (1.f - .92f * lane) * (1.f - .55f * spur) * (1.f - .94f * holes);
            const auto knots = std::max(.03f, 1.f + .74f * broad + .93f * middle + .69f * fine + .53f * grain);
            const auto field = (.132f + .18f * core) * band * knots * veil;
            const auto hot = center * .28f * veil * (1.f + .48f * middle + .55f * fine + .33f * grain);
            const auto halo = .114f * plume * (1.f + .41f * broad + .73f * middle + .38f * fine) * (.44f + .56f * veil);
            const auto tint = std::clamp(.29f + core * .39f + middle * .31f + .46f * broad, 0.f, 1.f);
            const auto haze = std::exp(-Square((across + .018f * broad) / .24f)) * (.018f + .013f * core) * std::clamp(.78f + .45f * broad, 0.f, 1.f);
            out[0] = Pack(field * (1.3f - .39f * tint) + hot * .51f + halo * 1.28f + haze * 1.45f);
            out[1] = Pack(field * (.86f + .04f * tint) + hot * .81f + halo * .70f + haze * .7f);
            out[2] = Pack(field * (.54f + .54f * tint) + hot * 1.08f + halo * (.48f + .27f * tint) + haze * .38f);
        }

        void Bake(Image& image)
        {
            constexpr auto size = kStarSize;
            const auto texel = [&](const int i, const int j) { return &image.bgra[4 * (static_cast<size_t>(j) * size + i)]; };
            for (auto j = 0; j < size; ++j) {
                for (auto i = 0; i < size; ++i) {
                    const auto u = 2.f * (i + .5f) / size - 1.f;
                    const auto v = 2.f * (j + .5f) / size - 1.f;
                    const auto radius = u * u + v * v;
                    if (radius > 1.003f) continue;
                    const auto z = 1.f - radius;
                    const auto scale = std::sqrt(1.f + z);
                    BakeGalaxyTexel(u * scale, v * scale, z, Random(static_cast<uint32_t>(j * size + i)) - .5f, texel(i, j));
                }
            }
        }
    } // namespace Stars

    namespace Aurora {
        float Noise(const float u, const int period, const uint32_t seed)
        {
            const auto random = [&](const int i) { return ToUnit(Scramble(static_cast<uint32_t>(Wrap(i, period)) * 0x9e3779b9u + seed * 0x85ebca6bu)); };
            const auto s = u * period;
            const auto i = static_cast<int>(std::floor(s));
            auto t = s - i;
            t = t * t * (3.f - 2.f * t);
            return std::lerp(random(i), random(i + 1), t);
        }

        void BakeCurtain(Image& image, const int layer)
        {
            constexpr auto width = kAuroraWidth;
            constexpr auto height = kAuroraHeight;
            constexpr auto strand_count = 4 * width;
            std::vector<float> lower(static_cast<size_t>(width) * height), upper(static_cast<size_t>(width) * height);
            const auto seed = layer ? 614u : 29u;
            for (auto i = 0; i < strand_count; ++i) {
                const auto u = (i + .5f) / strand_count;
                const auto angle = u * kTau;
                const auto fold = angle * 8.f + 3.9f * Noise(u, 9, seed + 7) + 1.2f * std::sin(angle * 3.f + 2.f);
                const auto x = u + .015f * std::sin(fold) + .0058f * std::sin(fold * 2.f + 2.f) + .0017f * std::sin(51.f * angle);
                const auto base = (layer ? .394f : .218f) + .092f * std::sin(angle * 3.f + .4f + 3.f * layer) + .061f * std::cos(angle * 5.f + layer) + .047f * std::cos(fold) + .017f * std::sin(fold * 2.f + 3.f) + .014f * (Noise(u, 76, seed + 1) - .5f);
                const auto extent = .12f + .169f * Noise(u, 11, seed + 2) + .052f * Noise(u, 53, seed + 3);
                const auto light = (.15f + .98f * Noise(u, 7, seed + 14)) * (.52f + .59f * Noise(u, 24, seed + 8));
                const auto rays = .18f + .49f * Noise(u, 427, seed + 4) + .48f * Noise(u, 982, seed + 11) + .34f * Noise(u, 191, seed + 9);
                const auto lean = .040f * std::sin(angle * 2.f + layer * 2.f) + .009f * std::cos(fold);
                const auto first = std::max(0, static_cast<int>((base - .095f) * height));
                const auto last = std::min(height, static_cast<int>((base + extent * 1.7f) * height) + 1);
                for (auto j = first; j < last; ++j) {
                    const auto h = (j + .5f) / height;
                    const auto t = (h - base) / extent;
                    const auto hot = std::exp(-Square((t - .155f) * 2.87f)) * std::clamp(1.f + 6.6f * t, 0.f, 1.f);
                    const auto trail = std::exp(-Square((t - .578f) * 2.35f)) * std::clamp((t + .03f) * 4.2f, 0.f, 1.f);
                    const auto position = (x + lean * (h - base)) * width - .5f;
                    const auto blur = .86f + std::clamp(t, 0.f, 1.f) * 1.6f;
                    const auto center = static_cast<int>(std::floor(position));
                    for (auto k = center - 5; k <= center + 5; ++k) {
                        const auto weight = std::exp(-.5f * Square((k - position) / blur)) * (.1f / blur) * light * rays;
                        const auto index = static_cast<size_t>(j) * width + (k & (width - 1));
                        lower[index] += weight * (hot + .17f * trail);
                        upper[index] += weight * trail;
                    }
                }
            }
            const auto expose = [](const float value) { return Pack(1.f - std::exp(-value)); };
            for (auto y = 0; y < height; ++y) {
                for (auto x = 0; x < width; ++x) {
                    float halo = 0.f;
                    for (auto n = -5; n <= 5; ++n) {
                        const auto row = static_cast<size_t>(std::clamp(y + n * 4, 0, height - 1)) * width;
                        for (auto m = -3; m <= 3; ++m) halo += lower[row + ((x + 4 * m) & (width - 1))];
                    }
                    halo /= 77.f;
                    const auto index = static_cast<size_t>(y) * width + x;
                    image.bgra[4 * index + (layer ? 0 : 2)] = expose(1.38f * lower[index] + .55f * halo);
                    image.bgra[4 * index + (layer ? 3 : 1)] = expose(1.25f * upper[index] + .12f * halo);
                }
            }
        }

        void Bake(Image& image)
        {
            BakeCurtain(image, 0);
            BakeCurtain(image, 1);
        }
    } // namespace Aurora

    struct Recipe {
        const wchar_t* file_name;
        int width, height;
        void (*bake)(Image&);
        D3DFORMAT format;
        const wchar_t* replaced_files[4] = {};
    };
    // The sky shader draws the stars; the dome only holds the Milky Way's smooth glow, which DXT1 keeps at an eighth of the memory.
    constexpr Recipe kRecipes[] = {
        {L"clouds_1.bgra", kCloudSize, kCloudSize, [](Image& image) { Clouds::Bake(image, false); }, D3DFMT_A8R8G8B8},
        {L"cloud_variants_1.bgra", kCloudSize, kCloudSize, [](Image& image) { Clouds::Bake(image, true); }, D3DFMT_A8R8G8B8},
        {L"stars_5.dxt1", kStarSize, kStarSize, Stars::Bake, D3DFMT_DXT1, {L"stars_1.bgra", L"stars_2.dxt5", L"stars_3.dxt1", L"stars_4.dxt1"}},
        {L"aurora_1.bgra", kAuroraWidth, kAuroraHeight, Aurora::Bake, D3DFMT_A8R8G8B8},
    };
    static_assert(std::size(kRecipes) == kTextureCount);

    size_t BlockBytes(const D3DFORMAT format) { return format == D3DFMT_DXT1 ? 8 : format == D3DFMT_DXT5 ? 16 : 0; }

    bool ReadFile(const std::filesystem::path& path, std::vector<uint8_t>& bytes)
    {
        std::error_code ec;
        if (std::filesystem::file_size(path, ec) != bytes.size() || ec) return false;
        std::ifstream file(path, std::ios::binary);
        return static_cast<bool>(file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
    }

    void WriteFile(const std::filesystem::path& path, const std::vector<uint8_t>& bytes)
    {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        auto partial = path;
        partial += L".part";
        {
            std::ofstream file(partial, std::ios::binary);
            file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!file) return;
        }
        std::filesystem::rename(partial, path, ec);
    }

    void ShrinkCloudMass(const Image& image, std::vector<uint8_t>& out)
    {
        constexpr auto ratio = kCloudSize / kCloudMassSize;
        out.resize(4ull * kCloudMassSize * kCloudMassSize);
        for (auto y = 0; y < kCloudMassSize; ++y) {
            for (auto x = 0; x < kCloudMassSize; ++x) {
                for (auto channel = 0; channel < 4; ++channel) {
                    uint32_t sum = 0;
                    for (auto n = 0; n < ratio; ++n) {
                        for (auto m = 0; m < ratio; ++m) sum += image.bgra[4 * (static_cast<size_t>(y * ratio + n) * kCloudSize + x * ratio + m) + channel];
                    }
                    out[4 * (static_cast<size_t>(y) * kCloudMassSize + x) + channel] = static_cast<uint8_t>(sum / (ratio * ratio));
                }
            }
        }
    }

    void Prepare(const size_t index)
    {
        const auto& recipe = kRecipes[index];
        auto& image = images[index];
        image.width = recipe.width;
        image.height = recipe.height;
        const auto path = Resources::GetPath(L"environment_and_lighting", recipe.file_name);
        if (const auto block_bytes = BlockBytes(recipe.format)) {
            image.blocks.assign(static_cast<size_t>(recipe.width) * recipe.height * block_bytes / 16, 0);
            if (!ReadFile(path, image.blocks)) {
                image.bgra.assign(4ull * recipe.width * recipe.height, 0);
                recipe.bake(image);
                // DXT1 turns texels with low alpha into transparent black, and the glow's bake leaves alpha at zero.
                if (recipe.format == D3DFMT_DXT1) {
                    for (size_t alpha = 3; alpha < image.bgra.size(); alpha += 4) image.bgra[alpha] = 255;
                }
                const DirectX::Image source = {static_cast<size_t>(image.width), static_cast<size_t>(image.height), DXGI_FORMAT_B8G8R8A8_UNORM, 4u * static_cast<size_t>(image.width), image.bgra.size(), image.bgra.data()};
                DirectX::ScratchImage compressed;
                if (FAILED(DirectX::Compress(source, recipe.format == D3DFMT_DXT1 ? DXGI_FORMAT_BC1_UNORM : DXGI_FORMAT_BC3_UNORM, DirectX::TEX_COMPRESS_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, compressed)) || compressed.GetPixelsSize() != image.blocks.size()) {
                    EventLog.Add("Could not compress a sky texture.");
                    bake_states[index] = BakeState::Failed;
                    return;
                }
                std::copy_n(compressed.GetPixels(), image.blocks.size(), image.blocks.begin());
                image.bgra = {};
                WriteFile(path, image.blocks);
                for (const auto* replaced : recipe.replaced_files) {
                    std::error_code ec;
                    if (replaced) std::filesystem::remove(Resources::GetPath(L"environment_and_lighting", replaced), ec);
                }
            }
        }
        else {
            image.bgra.assign(4ull * recipe.width * recipe.height, 0);
            if (!ReadFile(path, image.bgra)) {
                std::ranges::fill(image.bgra, static_cast<uint8_t>(0));
                recipe.bake(image);
                WriteFile(path, image.bgra);
            }
        }
        if (index < cloud_mass.size() && cloud_mass[index].empty()) ShrinkCloudMass(image, cloud_mass[index]);
        bake_states[index] = BakeState::Ready;
        if (bake_states[0] == BakeState::Ready && bake_states[1] == BakeState::Ready) cloud_mass_ready = true;
    }

    bool Upload(IDirect3DDevice9* device, Image& image, const D3DFORMAT format, IDirect3DTexture9** out)
    {
        IDirect3DTexture9* texture = nullptr;
        if (!EventLog.Check(device->CreateTexture(image.width, image.height, 1, 0, format, D3DPOOL_MANAGED, &texture, nullptr), "a %dx%d sky texture", image.width, image.height)) return false;
        D3DLOCKED_RECT locked{};
        if (FAILED(texture->LockRect(0, &locked, nullptr, 0))) {
            texture->Release();
            return false;
        }
        const auto block_bytes = BlockBytes(format);
        const auto& bytes = block_bytes ? image.blocks : image.bgra;
        const auto row_size = block_bytes ? static_cast<size_t>(image.width) / 4 * block_bytes : static_cast<size_t>(image.width) * 4;
        const auto rows = block_bytes ? image.height / 4 : image.height;
        for (auto y = 0; y < rows; ++y) {
            memcpy(static_cast<uint8_t*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch, &bytes[y * row_size], row_size);
        }
        texture->UnlockRect(0);
        *out = texture;
        return true;
    }
} // namespace

namespace EnvironmentAndLighting::SkyTextures {
    void RequestBake()
    {
        for (size_t i = 0; i < kTextureCount; ++i) {
            auto expected = BakeState::Idle;
            if (textures[i] || !bake_states[i].compare_exchange_strong(expected, BakeState::Baking)) continue;
            Resources::EnqueueWorkerTask([i] { Prepare(i); });
        }
    }

    bool IsBaking()
    {
        return std::ranges::any_of(bake_states, [](const auto& state) { return state == BakeState::Baking; });
    }

    IDirect3DTexture9* Get(IDirect3DDevice9* device, const Id id)
    {
        const auto index = static_cast<size_t>(id);
        if (textures[index] || bake_states[index] != BakeState::Ready) return textures[index];
        auto& image = images[index];
        if (!Upload(device, image, kRecipes[index].format, &textures[index])) {
            bake_states[index] = BakeState::Failed;
            Log::Error("Environment and Lighting: could not create a sky texture");
        }
        image = {};
        return textures[index];
    }

    bool UploadReady(IDirect3DDevice9* device, const bool aurora)
    {
        for (size_t i = 0; i < kTextureCount; ++i) {
            if (static_cast<Id>(i) == Id::Aurora && !aurora) continue;
            if (bake_states[i] == BakeState::Baking) return false;
            if (!textures[i] && bake_states[i] == BakeState::Ready && !Get(device, static_cast<Id>(i))) return false;
        }
        return true;
    }

    bool SampleCloudMass(const std::array<float, kCloudFamilyCount>& families, const float u, const float v, float* out)
    {
        if (!cloud_mass_ready) return false;
        const auto x = u * kCloudMassSize - .5f;
        const auto y = v * kCloudMassSize - .5f;
        const auto i = static_cast<int>(std::floor(x));
        const auto j = static_cast<int>(std::floor(y));
        float mass = 0.f;
        for (size_t family = 0; family < families.size(); ++family) {
            if (families[family] <= 0.f) continue;
            const auto [sheet, channel] = kFamilyChannels[family];
            const auto read = [&](const int a, const int b) {
                return cloud_mass[sheet][4 * (static_cast<size_t>(Wrap(b, kCloudMassSize)) * kCloudMassSize + Wrap(a, kCloudMassSize)) + channel] / 255.f;
            };
            mass += families[family] * std::lerp(std::lerp(read(i, j), read(i + 1, j), x - i), std::lerp(read(i, j + 1), read(i + 1, j + 1), x - i), y - j);
        }
        *out = mass;
        return true;
    }

    void ReleaseTextures()
    {
        for (size_t i = 0; i < kTextureCount; ++i) {
            if (!textures[i]) continue;
            textures[i]->Release();
            textures[i] = nullptr;
            bake_states[i] = BakeState::Idle;
        }
    }
} // namespace EnvironmentAndLighting::SkyTextures
