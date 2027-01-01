#include "stdafx.h"

#include "CodeOptimiserModule.h"
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include <Utils/ParallelAnimation.h>
#include <Utils/SettingsRegistry.h>
#include <ImGuiAddons.h>

namespace {
    typedef uint32_t(__cdecl* ComputeCRC32_pt)(uint32_t crc_init, const void* data, uint32_t bytes);
    ComputeCRC32_pt ComputeCRC32_func = nullptr;

    //https://github.com/komrad36/CRC
    static constexpr uint32_t P = 0xEDB88320U;

    static uint32_t g_tbl[256 * 16];
    static std::once_flag g_tbl_once;

    void compute_tabular_method_tables(uint32_t* pTbl, uint32_t kNumTables)
    {
        uint32_t i = 0;

        for (; i < 256; ++i)
        {
            uint32_t R = i;
            for (int j = 0; j < 8; ++j)
            {
                R = R & 1 ? (R >> 1) ^ P : R >> 1;
            }
            pTbl[i] = R;
        }

        for (; i < kNumTables * 256; ++i)
        {
            const uint32_t R = pTbl[i - 256];
            pTbl[i] = (R >> 8) ^ pTbl[uint8_t(R)];
        }
    }

    static void ensure_crc32_tables() {
        std::call_once(g_tbl_once, [] { compute_tabular_method_tables(g_tbl, 16); });
    }

    static uint32_t crc32_process(uint32_t R, const void* data, uint32_t bytes)
    {
        const uint8_t* M8 = (const uint8_t*)data;

        while (((uintptr_t)M8 & 0x3) && bytes) {
            R = (R >> 8) ^ g_tbl[(R ^ *M8++) & 0xFF];
            bytes--;
        }

        const uint32_t* M32 = (const uint32_t*)M8;
        while (bytes >= 16) {
            R ^= *M32++;
            const uint32_t R2 = *M32++;
            const uint32_t R3 = *M32++;
            const uint32_t R4 = *M32++;
            R = g_tbl[0 * 256 + uint8_t(R4 >> 24)] ^
                g_tbl[1 * 256 + uint8_t(R4 >> 16)] ^
                g_tbl[2 * 256 + uint8_t(R4 >> 8)] ^
                g_tbl[3 * 256 + uint8_t(R4 >> 0)] ^
                g_tbl[4 * 256 + uint8_t(R3 >> 24)] ^
                g_tbl[5 * 256 + uint8_t(R3 >> 16)] ^
                g_tbl[6 * 256 + uint8_t(R3 >> 8)] ^
                g_tbl[7 * 256 + uint8_t(R3 >> 0)] ^
                g_tbl[8 * 256 + uint8_t(R2 >> 24)] ^
                g_tbl[9 * 256 + uint8_t(R2 >> 16)] ^
                g_tbl[10 * 256 + uint8_t(R2 >> 8)] ^
                g_tbl[11 * 256 + uint8_t(R2 >> 0)] ^
                g_tbl[12 * 256 + uint8_t(R >> 24)] ^
                g_tbl[13 * 256 + uint8_t(R >> 16)] ^
                g_tbl[14 * 256 + uint8_t(R >> 8)] ^
                g_tbl[15 * 256 + uint8_t(R >> 0)];
            bytes -= 16;
        }

        M8 = (const uint8_t*)M32;
        while (bytes--) {
            R = (R >> 8) ^ g_tbl[(R ^ *M8++) & 0xFF];
        }
        return R;
    }

    constexpr uint32_t kSortByNearestVertex = 0x20000;
    constexpr uint32_t kSortByVertexSum = 0x40000;
    constexpr uint32_t kSortByFarthestVertex = 0x80000;

    typedef void(__cdecl* SortTriangles_pt)(uint32_t geoset, uint32_t arg2, uint32_t arg3, uint32_t arg4, uint32_t flags, uint32_t vertex_count, uint32_t index_count, uint16_t* indices);
    SortTriangles_pt SortTriangles_Func = nullptr, SortTriangles_Ret = nullptr;
    const float* const* vertex_depths = nullptr;

    struct TriangleKey {
        uint64_t depth;
        uint64_t indices;
        bool operator<(const TriangleKey& other) const { return depth != other.depth ? depth < other.depth : indices < other.indices; }
    };

    uint64_t FarthestFirst(const double depth)
    {
        const auto bits = std::bit_cast<uint64_t>(depth + 0.0);
        return bits >> 63 ? bits : ~(bits | 1ull << 63);
    }

    void OnSortTriangles(const uint32_t geoset, const uint32_t arg2, const uint32_t arg3, const uint32_t arg4, const uint32_t flags, const uint32_t vertex_count, const uint32_t index_count, uint16_t* indices)
    {
        GW::Hook::EnterHook();
        if (!(flags & (kSortByNearestVertex | kSortByVertexSum | kSortByFarthestVertex)) || index_count < 6) {
            SortTriangles_Ret(geoset, arg2, arg3, arg4, flags, vertex_count, index_count, indices);
        }
        else {
            // With no indices the game fills in the vertex depths and returns before its own slow sort.
            SortTriangles_Ret(geoset, arg2, arg3, arg4, flags, vertex_count, 0, indices);
            const auto depths = *vertex_depths;
            static std::vector<TriangleKey> keys;
            keys.resize(index_count / 3);
            auto index = indices;
            for (auto& key : keys) {
                const double a = depths[index[0]], b = depths[index[1]], c = depths[index[2]];
                const auto depth = flags & kSortByNearestVertex ? std::min({a, b, c})
                                   : flags & kSortByVertexSum   ? static_cast<float>(a + b + c)
                                                                : std::max({a, b, c});
                key = {FarthestFirst(depth), static_cast<uint64_t>(index[0]) << 32 | static_cast<uint32_t>(index[1]) << 16 | index[2]};
                index += 3;
            }
            std::sort(keys.begin(), keys.end());
            index = indices;
            for (const auto& key : keys) {
                index[0] = static_cast<uint16_t>(key.indices >> 32);
                index[1] = static_cast<uint16_t>(key.indices >> 16);
                index[2] = static_cast<uint16_t>(key.indices);
                index += 3;
            }
        }
        GW::Hook::LeaveHook();
    }

    struct Sphere {
        float x, y, z, radius;
    };

    typedef void(__fastcall* BoundSpheres_pt)(float* bound, void* edx, uint32_t count, const Sphere* spheres);
    BoundSpheres_pt BoundSpheres_Func = nullptr, BoundSpheres_Ret = nullptr;

    void __fastcall OnBoundSpheres(float* bound, void* edx, const uint32_t count, const Sphere* spheres)
    {
        GW::Hook::EnterHook();
        if (count <= 2) {
            BoundSpheres_Ret(bound, edx, count, spheres);
        }
        else {
            auto low = _mm_set1_ps(FLT_MAX);
            auto high = _mm_set1_ps(-FLT_MAX);
            for (auto sphere = spheres; sphere != spheres + count; ++sphere) {
                const auto centre = _mm_loadu_ps(&sphere->x);
                const auto radius = _mm_shuffle_ps(centre, centre, _MM_SHUFFLE(3, 3, 3, 3));
                low = _mm_min_ps(low, _mm_sub_ps(centre, radius));
                high = _mm_max_ps(high, _mm_add_ps(centre, radius));
            }
            Sphere corners[2];
            _mm_storeu_ps(&corners[0].x, low);
            _mm_storeu_ps(&corners[1].x, high);
            corners[0].radius = corners[1].radius = 0.f;
            // The game finishes the job on the two extreme corners, so its centre, radius and empty-box rules stay its own.
            BoundSpheres_Ret(bound, edx, 2, corners);
        }
        GW::Hook::LeaveHook();
    }

    struct ClothVertex {
        float x, y, z;
    };

    struct ClothLink {
        uint32_t first, second;
        float rest_length;
    };

    struct Cloth {
        ClothVertex* vertices;
        uint32_t h0004[2];
        const ClothLink* links;
        uint32_t h0010;
        uint32_t link_count;
    };
    static_assert(offsetof(Cloth, links) == 0xc);
    static_assert(offsetof(Cloth, link_count) == 0x14);

    typedef void(__fastcall* RelaxCloth_pt)(Cloth* cloth);
    RelaxCloth_pt RelaxCloth_Func = nullptr, RelaxCloth_Ret = nullptr;
    const uint32_t* reciprocal_table = nullptr;

    float ReciprocalEstimate(const float value)
    {
        const auto bits = std::bit_cast<uint32_t>(value);
        return std::bit_cast<float>(reciprocal_table[(bits & 0x7fffff) >> 15] - ((bits & 0xff800000) + 0x817fffff));
    }

    void __fastcall OnRelaxCloth(Cloth* cloth)
    {
        GW::Hook::EnterHook();
        const auto vertices = cloth->vertices;
        for (auto link = cloth->links, end = link + cloth->link_count; link != end; ++link) {
            auto& a = vertices[link->first];
            auto& b = vertices[link->second];
            const float x = b.x - a.x, y = b.y - a.y, z = b.z - a.z;
            const double rest = link->rest_length;
            const auto total = static_cast<float>(rest * rest + static_cast<double>(x) * x + static_cast<double>(y) * y + static_cast<double>(z) * z);
            const auto twice = static_cast<float>(rest + rest);
            const auto stretch = static_cast<float>(static_cast<double>(total) * ReciprocalEstimate(twice));
            const auto stiffness = std::min(static_cast<float>(static_cast<double>(ReciprocalEstimate(total)) * twice), 1.f);
            const double push = static_cast<float>((stretch - rest) * stiffness * 0.5);
            a.x = static_cast<float>(a.x + push * x);
            a.y = static_cast<float>(a.y + push * y);
            a.z = static_cast<float>(a.z + push * z);
            b.x = static_cast<float>(b.x - push * x);
            b.y = static_cast<float>(b.y - push * y);
            b.z = static_cast<float>(b.z - push * z);
        }
        GW::Hook::LeaveHook();
    }

    bool skin_in_sse = true;
    bool blend_rotations_in_sse = true;
    bool animate_on_other_cores = true;

    // The game's x87 code rounds to the precision in the control word, which SSE only matches for the one it was compared at.
    constexpr uint16_t kSinglePrecision = 0x007f, kDoublePrecision = 0x027f, kPrecisionBits = 0x0300;

    uint16_t ControlWord()
    {
        uint16_t control;
        asm volatile("fnstcw %0" : "=m"(control));
        return control;
    }

    void SetControlWord(const uint16_t control) { asm volatile("fldcw %0" : : "m"(control)); }

    struct GrBoneMatrix {
        float m[12];
        uint32_t flags;
    };

    struct SkinSource {
        float x, y, z;
        uint8_t bone, pad[3];
        float nx, ny, nz, u, v;
    };

    struct SkinVertex {
        float x, y, z, nx, ny, nz, u, v;
    };

    SkinVertex* SkinVertices(SkinVertex* dest, const SkinSource* source, const uint32_t count, const GrBoneMatrix* bones)
    {
        auto bone = UINT32_MAX;
        __m128 c0{}, c1{}, c2{}, c3{};
        for (const auto end = source + count; source != end; ++source, ++dest) {
            if (source->bone != bone) {
                bone = source->bone;
                const auto m = bones[bone].m;
                c0 = _mm_loadu_ps(m);
                c1 = _mm_loadu_ps(m + 4);
                c2 = _mm_loadu_ps(m + 8);
                c3 = _mm_setzero_ps();
                _MM_TRANSPOSE4_PS(c0, c1, c2, c3);
            }
            const auto position = _mm_loadu_ps(&source->x);
            const auto normal = _mm_loadu_ps(&source->nx);
            auto p = _mm_add_ps(_mm_mul_ps(c0, _mm_shuffle_ps(position, position, 0x00)), _mm_mul_ps(c1, _mm_shuffle_ps(position, position, 0x55)));
            p = _mm_add_ps(_mm_add_ps(p, _mm_mul_ps(c2, _mm_shuffle_ps(position, position, 0xaa))), c3);
            auto n = _mm_add_ps(_mm_mul_ps(c0, _mm_shuffle_ps(normal, normal, 0x00)), _mm_mul_ps(c1, _mm_shuffle_ps(normal, normal, 0x55)));
            n = _mm_add_ps(n, _mm_mul_ps(c2, _mm_shuffle_ps(normal, normal, 0xaa)));
            const auto uv = _mm_castsi128_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(&source->u)));
            _mm_storeu_ps(&dest->x, _mm_shuffle_ps(p, _mm_shuffle_ps(p, n, _MM_SHUFFLE(0, 0, 2, 2)), _MM_SHUFFLE(2, 0, 1, 0)));
            _mm_storeu_ps(&dest->ny, _mm_shuffle_ps(n, uv, _MM_SHUFFLE(1, 0, 2, 1)));
        }
        return dest;
    }

    __m128d LoadTwo(const float* values) { return _mm_cvtps_pd(_mm_castsi128_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(values)))); }
    __m128 Rounded(const __m128d low, const __m128d high) { return _mm_movelh_ps(_mm_cvtpd_ps(low), _mm_cvtpd_ps(high)); }

    void BlendRotation(const float* a, const float* b, const float t, float* out)
    {
        const auto a_low = LoadTwo(a), a_high = LoadTwo(a + 2), b_low = LoadTwo(b), b_high = LoadTwo(b + 2);
        const auto low = _mm_mul_pd(a_low, b_low), high = _mm_mul_pd(a_high, b_high);
        auto dot = _mm_add_sd(low, _mm_unpackhi_pd(low, low));
        dot = _mm_add_sd(_mm_add_sd(dot, high), _mm_unpackhi_pd(high, high));
        const auto sign = static_cast<float>(_mm_cvtsd_f64(dot)) < 0.f ? -1.f : 1.f;
        const auto keep = _mm_set1_pd(static_cast<float>(1.0 - t));
        const auto take = _mm_set1_pd(static_cast<float>(static_cast<double>(sign) * t));
        const auto blended = Rounded(_mm_add_pd(_mm_mul_pd(b_low, take), _mm_mul_pd(a_low, keep)), _mm_add_pd(_mm_mul_pd(b_high, take), _mm_mul_pd(a_high, keep)));
        const auto r_low = _mm_cvtps_pd(blended), r_high = _mm_cvtps_pd(_mm_movehl_ps(blended, blended));
        const auto square_low = _mm_mul_pd(r_low, r_low), square_high = _mm_mul_pd(r_high, r_high);
        auto sum = _mm_add_sd(square_low, _mm_unpackhi_pd(square_low, square_low));
        sum = _mm_add_sd(_mm_add_sd(sum, square_high), _mm_unpackhi_pd(square_high, square_high));
        const auto length = static_cast<float>(_mm_cvtsd_f64(sum));
        float scale;
        if (length > 1.1f || length < 0.9f) {
            scale = static_cast<float>(1.0 / static_cast<float>(__builtin_sqrt(static_cast<double>(length))));
        }
        else {
            const auto error = static_cast<float>(3.0 - length);
            scale = static_cast<float>((12.0 - static_cast<double>(error) * error * length) * (static_cast<double>(error) * 0.0625));
        }
        const auto factor = _mm_set1_pd(scale);
        _mm_storeu_ps(out, Rounded(_mm_mul_pd(r_low, factor), _mm_mul_pd(r_high, factor)));
    }

    typedef void(__stdcall* SkinVertices_pt)(SkinVertex* dest, SkinVertex* dest_end, const SkinSource* source, uint32_t count, const GrBoneMatrix* bones);
    SkinVertices_pt SkinVertices_Func = nullptr, SkinVertices_Ret = nullptr;

    void __stdcall OnSkinVertices(SkinVertex* dest, SkinVertex* dest_end, const SkinSource* source, const uint32_t count, const GrBoneMatrix* bones)
    {
        GW::Hook::EnterHook();
        if (skin_in_sse && (ControlWord() & kPrecisionBits) == (kSinglePrecision & kPrecisionBits)) {
            // With nothing left to skin the game still checks that dest has reached dest_end.
            SkinVertices_Ret(SkinVertices(dest, source, count, bones), dest_end, source, 0, bones);
        }
        else {
            SkinVertices_Ret(dest, dest_end, source, count, bones);
        }
        GW::Hook::LeaveHook();
    }

    typedef void(__cdecl* BlendRotation_pt)(const float* a, const float* b, float t, float* out);
    BlendRotation_pt BlendRotation_Func = nullptr, BlendRotation_Ret = nullptr;

    void __cdecl OnBlendRotation(const float* a, const float* b, const float t, float* out)
    {
        GW::Hook::EnterHook();
        if (blend_rotations_in_sse && (ControlWord() & kPrecisionBits) == (kDoublePrecision & kPrecisionBits)) {
            BlendRotation(a, b, t, out);
        }
        else {
            BlendRotation_Ret(a, b, t, out);
        }
        GW::Hook::LeaveHook();
    }

    bool SkinsLikeTheGame(const SkinVertices_pt original)
    {
        constexpr GrBoneMatrix bones[2] = {{{.36f, .48f, -.8f, 1234.5f, -.8f, .6f, .1f, -87.25f, .48f, .64f, .6f, 3.125f}, 0},
                                           {{1.7f, -.3f, .2f, -5000.75f, .1f, 2.2f, -.9f, 0.3f, -.7f, .4f, 1.3f, 999.9f}, 0}};
        constexpr SkinSource source[3] = {{12.7f, -3.3f, 180.1f, 0, {}, .57f, .57f, -.59f, .25f, .75f}, {-99.9f, 41.3f, .7f, 1, {}, -.2f, .9f, .38f, 1.5f, -2.f}, {.001f, 2048.6f, -7.f, 1, {}, 0.f, -1.f, 0.f, .1f, .2f}};
        SkinVertex expected[3], actual[3];
        const auto control = ControlWord();
        SetControlWord(kSinglePrecision);
        original(expected, expected + 3, source, 3, bones);
        SkinVertices(actual, source, 3, bones);
        SetControlWord(control);
        return memcmp(expected, actual, sizeof(expected)) == 0;
    }

    bool BlendsRotationsLikeTheGame(const BlendRotation_pt original)
    {
        constexpr float from[4] = {.1830127f, .6830127f, .1830127f, .6830127f};
        constexpr float to[][4] = {{.2113249f, .7886751f, .2113249f, .5386751f}, {-.5f, -.5f, -.5f, -.5f}, {1.5f, -2.f, .25f, .75f}};
        const auto control = ControlWord();
        SetControlWord(kDoublePrecision);
        auto same = true;
        for (const auto& other : to) {
            float expected[4], actual[4];
            original(from, other, .3137f, expected);
            BlendRotation(from, other, .3137f, actual);
            same = same && memcmp(expected, actual, sizeof(expected)) == 0;
        }
        SetControlWord(control);
        return same;
    }

    struct Particle {
        float position[3], velocity[3], acceleration[3];
        float h0024, age, lifetime, h0030;
    };
    static_assert(sizeof(Particle) == 0x34);

    struct Cloud {
        uint8_t h0000[0x68];
        float drag;
        uint8_t h006c[0x28];
        Particle* particles;
        uint32_t capacity;
        uint32_t particle_count;
        uint8_t h00a0[0xc];
        uint32_t obstacle_count;
    };
    static_assert(offsetof(Cloud, drag) == 0x68);
    static_assert(offsetof(Cloud, particles) == 0x94);
    static_assert(offsetof(Cloud, particle_count) == 0x9c);
    static_assert(offsetof(Cloud, obstacle_count) == 0xac);

    bool speed_up_particles = true;

    __m128 LoadThree(const float* values) { return _mm_movelh_ps(_mm_castsi128_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(values))), _mm_load_ss(values + 2)); }

    void StoreThree(float* out, const __m128 values)
    {
        _mm_storel_pi(reinterpret_cast<__m64*>(out), values);
        _mm_store_ss(out + 2, _mm_movehl_ps(values, values));
    }

    // The game rounds to single precision after every step here, so plain float vector maths gives the same bits.
    void MoveParticles(Cloud* cloud, const uint32_t first, const float elapsed, float* min, float* max)
    {
        if (!cloud->particle_count) return;
        const auto particles = cloud->particles;
        if (!first) {
            memcpy(max, particles->position, sizeof(particles->position));
            memcpy(min, particles->position, sizeof(particles->position));
        }
        const auto step = _mm_set1_ps(elapsed), drag = _mm_set1_ps(cloud->drag), half = _mm_set1_ps(.5f);
        auto low = LoadThree(min), high = LoadThree(max);
        for (auto i = cloud->particle_count; i-- > first;) {
            auto& particle = particles[i];
            particle.age += elapsed;
            if (particle.age > particle.lifetime) {
                particle = particles[--cloud->particle_count];
                continue;
            }
            const auto velocity = LoadThree(particle.velocity);
            const auto change = _mm_mul_ps(_mm_sub_ps(LoadThree(particle.acceleration), _mm_mul_ps(drag, velocity)), step);
            const auto travel = _mm_mul_ps(_mm_add_ps(_mm_mul_ps(change, half), velocity), step);
            const auto position = _mm_add_ps(travel, LoadThree(particle.position));
            StoreThree(particle.position, position);
            StoreThree(particle.velocity, _mm_add_ps(velocity, change));
            low = _mm_min_ps(position, low);
            high = _mm_max_ps(position, high);
        }
        StoreThree(min, low);
        StoreThree(max, high);
    }

    typedef void(__fastcall* MoveParticles_pt)(Cloud* cloud, void* edx, uint32_t first, float elapsed, const void* frame, float* min, float* max);
    MoveParticles_pt MoveParticles_Func = nullptr, MoveParticles_Ret = nullptr;

    void __fastcall OnMoveParticles(Cloud* cloud, void* edx, const uint32_t first, const float elapsed, const void* frame, float* min, float* max)
    {
        GW::Hook::EnterHook();
        if (speed_up_particles && !cloud->obstacle_count) {
            MoveParticles(cloud, first, elapsed, min, max);
        }
        else {
            MoveParticles_Ret(cloud, edx, first, elapsed, frame, min, max);
        }
        GW::Hook::LeaveHook();
    }

    bool MovesParticlesLikeTheGame(const MoveParticles_pt original)
    {
        constexpr Particle start[4] = {{{1234.5f, -87.25f, 3.125f}, {10.3f, -4.7f, -120.9f}, {.3f, .1f, -9.8f}, 0.f, .2f, 5.f, 0.f},
                                       {{-5000.75f, .3f, 999.9f}, {-33.1f, 0.f, -55.5f}, {0.f, 2.2f, -1.7f}, 0.f, 4.999f, 5.f, 0.f},
                                       {{.001f, 2048.6f, -7.f}, {1.5f, 2.5f, -3.5f}, {-.25f, .75f, -40.f}, 0.f, 1.f, 9.f, 0.f},
                                       {{77.7f, -66.6f, 55.5f}, {-.1f, .2f, -.3f}, {100.1f, -200.2f, 300.3f}, 0.f, 2.f, 3.f, 0.f}};
        Particle expected[4], actual[4];
        float expected_bounds[6]{}, actual_bounds[6]{};
        Cloud cloud{};
        cloud.drag = .37f;
        cloud.particle_count = 4;
        cloud.particles = expected;
        memcpy(expected, start, sizeof(start));
        original(&cloud, nullptr, 0, .0167f, nullptr, expected_bounds, expected_bounds + 3);
        const auto expected_count = cloud.particle_count;
        cloud.particle_count = 4;
        cloud.particles = actual;
        memcpy(actual, start, sizeof(start));
        MoveParticles(&cloud, 0, .0167f, actual_bounds, actual_bounds + 3);
        return cloud.particle_count == expected_count && memcmp(expected, actual, sizeof(expected)) == 0 && memcmp(expected_bounds, actual_bounds, sizeof(expected_bounds)) == 0;
    }

    constexpr uint32_t kSortParticles = kSortByNearestVertex | kSortByVertexSum | kSortByFarthestVertex;

    typedef void(__fastcall* DrawCloud_pt)(Cloud* cloud, void* edx, uint32_t vertex_count, void* vertices, uint32_t fvf, uint32_t index_count, void* indices, const float* view, const float* camera, uint32_t* out, uint32_t flags);
    DrawCloud_pt DrawCloud_Func = nullptr, DrawCloud_Ret = nullptr;

    void SortParticles(const Cloud* cloud, const float* view, const float* camera)
    {
        struct Key {
            float depth;
            uint32_t index;
            bool operator<(const Key& other) const { return depth != other.depth ? depth > other.depth : index < other.index; }
        };
        static std::vector<Key> keys;
        static std::vector<Particle> sorted;
        const float a = camera[8], b = camera[9], c = camera[10];
        const float x = view[0] * a + view[4] * b + view[8] * c;
        const float y = view[1] * a + view[5] * b + view[9] * c;
        const float z = view[2] * a + view[6] * b + view[10] * c;
        const auto particles = cloud->particles;
        keys.resize(cloud->particle_count);
        for (uint32_t i = 0; i < cloud->particle_count; ++i) {
            const auto position = particles[i].position;
            keys[i] = {position[0] * x + position[1] * y + position[2] * z, i};
        }
        if (std::is_sorted(keys.begin(), keys.end())) return;
        std::sort(keys.begin(), keys.end());
        sorted.resize(keys.size());
        for (size_t i = 0; i < keys.size(); ++i) {
            sorted[i] = particles[keys[i].index];
        }
        memcpy(particles, sorted.data(), sorted.size() * sizeof(Particle));
    }

    void __fastcall OnDrawCloud(Cloud* cloud, void* edx, const uint32_t vertex_count, void* vertices, const uint32_t fvf, const uint32_t index_count, void* indices, const float* view, const float* camera, uint32_t* out, uint32_t flags)
    {
        GW::Hook::EnterHook();
        if (speed_up_particles && flags & kSortParticles && cloud->particle_count > 1) {
            SortParticles(cloud, view, camera);
            flags &= ~kSortParticles;
        }
        DrawCloud_Ret(cloud, edx, vertex_count, vertices, fvf, index_count, indices, view, camera, out, flags);
        GW::Hook::LeaveHook();
    }

    uint32_t ComputeCRC32(uint32_t crc_init, const void* data, uint32_t bytes) {
        GW::Hook::EnterHook();
        const uint32_t result = crc32_process(~crc_init, data, bytes);
        GW::Hook::LeaveHook();
        return ~result;
    }

}

uint32_t CodeOptimiserModule::Crc32(const void* data, size_t bytes, uint32_t seed)
{
    ensure_crc32_tables();
    return ~crc32_process(~seed, data, static_cast<uint32_t>(bytes));
}

void CodeOptimiserModule::CreateHooks()
{
    ensure_crc32_tables();
    ComputeCRC32_func = (ComputeCRC32_pt)GW::Scanner::Find("\xf7\xd6\x85", "xxx", -0xF);
    if (ComputeCRC32_func) {
        GW::Hook::CreateHook((void**)&ComputeCRC32_func, ComputeCRC32, nullptr);
    }

    const auto sort_assertion = GW::Scanner::FindAssertion("Dx9Buffer.cpp", "func", 0, 0);
    if (sort_assertion) {
        SortTriangles_Func = (SortTriangles_pt)GW::Scanner::ToFunctionStart(sort_assertion, 0x400);
        const auto push_depths = GW::Scanner::FindInRange("\xff\x35", "xx", 2, sort_assertion, sort_assertion + 0x100);
        if (push_depths && GW::Scanner::IsValidPtr(*(uintptr_t*)push_depths, GW::ScannerSection::Section_DATA)) {
            vertex_depths = *(const float* const**)push_depths;
        }
    }
    if (SortTriangles_Func && vertex_depths) {
        GW::Hook::CreateHook((void**)&SortTriangles_Func, OnSortTriangles, (void**)&SortTriangles_Ret);
    }

    BoundSpheres_Func = (BoundSpheres_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindAssertion("GrBound.cpp", "count", 0, 0), 0x40);
    if (BoundSpheres_Func) {
        GW::Hook::CreateHook((void**)&BoundSpheres_Func, OnBoundSpheres, (void**)&BoundSpheres_Ret);
    }

    const auto cloth_assertion = GW::Scanner::FindAssertion("GrCloth.cpp", "m_vertGroups.Count() >= m_numLockedVerts", 0, 0);
    if (cloth_assertion) {
        const auto relax_call = GW::Scanner::FindInRange("\x8d\x0c\x8f\xe8", "xxxx", 3, cloth_assertion, cloth_assertion + 0x300);
        RelaxCloth_Func = (RelaxCloth_pt)GW::Scanner::FunctionFromNearCall(relax_call);
    }
    if (RelaxCloth_Func) {
        const auto relax = (uintptr_t)RelaxCloth_Func;
        for (auto call = GW::Scanner::FindInRange("\xe8", "x", 0, relax, relax + 0x100); call && !reciprocal_table; call = GW::Scanner::FindInRange("\xe8", "x", 0, call + 1, relax + 0x100)) {
            const auto estimate = GW::Scanner::FunctionFromNearCall(call);
            const auto load_table = estimate ? GW::Scanner::FindInRange("\x8b\x14\x95", "xxx", 3, estimate, estimate + 0x20) : 0;
            if (load_table) {
                reciprocal_table = *(const uint32_t**)load_table;
            }
        }
    }
    if (reciprocal_table) {
        GW::Hook::CreateHook((void**)&RelaxCloth_Func, OnRelaxCloth, (void**)&RelaxCloth_Ret);
    }
    // Every GrFvf skinning variant asserts the same line; only this one steps its output by 0x20 and its input by 0x24.
    const auto skin_loop_step = GW::Scanner::Find("\x83\xc2\x20\x83\xc7\x24", "xxxxxx");
    if (skin_loop_step) {
        const auto start = (SkinVertices_pt)GW::Scanner::ToFunctionStart(skin_loop_step, 0x120);
        if (start && SkinsLikeTheGame(start)) SkinVertices_Func = start;
    }
    if (SkinVertices_Func) {
        GW::Hook::CreateHook((void**)&SkinVertices_Func, OnSkinVertices, (void**)&SkinVertices_Ret);
    }

    // The rotation blend has no assertion; these four bytes are part of its dot product and occur nowhere else.
    const auto rotation_dot = GW::Scanner::Find("\xd8\xcb\x57\xde", "xxxx");
    if (rotation_dot) {
        const auto start = (BlendRotation_pt)GW::Scanner::ToFunctionStart(rotation_dot, 0x40);
        if (start && BlendsRotationsLikeTheGame(start)) BlendRotation_Func = start;
    }
    if (BlendRotation_Func) {
        GW::Hook::CreateHook((void**)&BlendRotation_Func, OnBlendRotation, (void**)&BlendRotation_Ret);
    }

    DrawCloud_Func = (DrawCloud_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindAssertion("GrCloud.cpp", "vertexFvf == CloudVertex::Fvf", 0, 0), 0x100);
    if (DrawCloud_Func) {
        GW::Hook::CreateHook((void**)&DrawCloud_Func, OnDrawCloud, (void**)&DrawCloud_Ret);
    }

    // The movement loop has no assertion of its own; these bytes add the elapsed time to a particle's age.
    const auto particle_age = GW::Scanner::Find("\xd9\x41\x14\xd8\xc2", "xxxxx");
    if (particle_age) {
        const auto start = (MoveParticles_pt)GW::Scanner::ToFunctionStart(particle_age, 0x100);
        if (start && MovesParticlesLikeTheGame(start)) MoveParticles_Func = start;
    }
    if (MoveParticles_Func) {
        GW::Hook::CreateHook((void**)&MoveParticles_Func, OnMoveParticles, (void**)&MoveParticles_Ret);
    }

    ParallelAnimation::CreateHooks();
    SCAN_ASSERT(DrawCloud_Func);
    SCAN_ASSERT(MoveParticles_Func);
    SCAN_ASSERT(SkinVertices_Func);
    SCAN_ASSERT(BlendRotation_Func);
    SCAN_ASSERT(reciprocal_table);
    SCAN_ASSERT(BoundSpheres_Func);
    SCAN_ASSERT(ComputeCRC32_func);
    SCAN_ASSERT(SortTriangles_Func);
    SCAN_ASSERT(vertex_depths);
}

void CodeOptimiserModule::Initialize() {

    SettingsRegistry::RegisterField(this, "parallel_animation", &animate_on_other_cores);
    SettingsRegistry::RegisterField(this, "sse_skinning", &skin_in_sse);
    SettingsRegistry::RegisterField(this, "sse_rotation_blend", &blend_rotations_in_sse);
    SettingsRegistry::RegisterField(this, "fast_particles", &speed_up_particles);
    if (DrawCloud_Func) GW::Hook::EnableHooks(DrawCloud_Func);
    if (MoveParticles_Func) GW::Hook::EnableHooks(MoveParticles_Func);
    if (ComputeCRC32_func) GW::Hook::EnableHooks(ComputeCRC32_func);
    if (SortTriangles_Func) GW::Hook::EnableHooks(SortTriangles_Func);
    if (BoundSpheres_Func) GW::Hook::EnableHooks(BoundSpheres_Func);
    if (RelaxCloth_Func) GW::Hook::EnableHooks(RelaxCloth_Func);
    if (SkinVertices_Func) GW::Hook::EnableHooks(SkinVertices_Func);
    if (BlendRotation_Func) GW::Hook::EnableHooks(BlendRotation_Func);
    ParallelAnimation::Initialize();
}

void CodeOptimiserModule::SignalTerminate() {
    GW::Hook::RemoveHook(ComputeCRC32_func);
    GW::Hook::RemoveHook(DrawCloud_Func);
    GW::Hook::RemoveHook(MoveParticles_Func);
    GW::Hook::RemoveHook(SortTriangles_Func);
    GW::Hook::RemoveHook(BoundSpheres_Func);
    GW::Hook::RemoveHook(RelaxCloth_Func);
    GW::Hook::RemoveHook(SkinVertices_Func);
    ParallelAnimation::Terminate();
    GW::Hook::RemoveHook(BlendRotation_Func);
}

void CodeOptimiserModule::Update(float)
{
    ParallelAnimation::NewFrame(animate_on_other_cores);
}

void CodeOptimiserModule::DrawSettingsInternal()
{
    ImGui::CheckboxWithHelp("Animate models on other processor cores", &animate_on_other_cores, "Reads the next frame's animation keys on up to three spare cores, with the same result as the game. Needs a processor with four or more threads.");
    ImGui::CheckboxWithHelp("Faster character skinning", &skin_in_sse, "Poses the vertices of detailed characters with the processor's vector instructions, with the same result as the game.");
    ImGui::CheckboxWithHelp("Faster animation blending", &blend_rotations_in_sse, "Blends bone rotations between animation frames with vector instructions, with the same result as the game.");
    ImGui::CheckboxWithHelp("Faster snow and other particle effects", &speed_up_particles, "Moves and depth-sorts particles with less processor work. Looks the same.");
}
