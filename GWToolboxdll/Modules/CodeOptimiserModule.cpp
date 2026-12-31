#include "stdafx.h"

#include "CodeOptimiserModule.h"
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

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

        // initialize tbl0, the first 256 elements of pTbl,
        // using naive CRC to compute pTbl[i] = CRC(i)
        for (; i < 256; ++i)
        {
            uint32_t R = i;
            for (int j = 0; j < 8; ++j)
            {
                R = R & 1 ? (R >> 1) ^ P : R >> 1;
            }
            pTbl[i] = R;
        }

        // initialize remaining tables by taking the previous
        // table's entry for i and churning through 8 more zero bits
        for (; i < kNumTables * 256; ++i)
        {
            const uint32_t R = pTbl[i - 256];
            pTbl[i] = (R >> 8) ^ pTbl[uint8_t(R)];
        }
    }

    static void ensure_crc32_tables() {
        std::call_once(g_tbl_once, [] { compute_tabular_method_tables(g_tbl, 16); });
    }

    // Pure CRC32 table walk — no hook machinery, no init/final XOR.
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

void CodeOptimiserModule::Initialize() {
    ensure_crc32_tables();
    ComputeCRC32_func = (ComputeCRC32_pt)GW::Scanner::Find("\xf7\xd6\x85", "xxx", -0xF);
    if (ComputeCRC32_func) {
        GW::Hook::CreateHook((void**)&ComputeCRC32_func, ComputeCRC32, nullptr);
        GW::Hook::EnableHooks(ComputeCRC32_func);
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
        GW::Hook::EnableHooks(SortTriangles_Func);
    }

    BoundSpheres_Func = (BoundSpheres_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindAssertion("GrBound.cpp", "count", 0, 0), 0x40);
    if (BoundSpheres_Func) {
        GW::Hook::CreateHook((void**)&BoundSpheres_Func, OnBoundSpheres, (void**)&BoundSpheres_Ret);
        GW::Hook::EnableHooks(BoundSpheres_Func);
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
        GW::Hook::EnableHooks(RelaxCloth_Func);
    }
#ifdef _DEBUG
    ASSERT(reciprocal_table);
    ASSERT(BoundSpheres_Func);
    ASSERT(ComputeCRC32_func);
    ASSERT(SortTriangles_Func);
    ASSERT(vertex_depths);
#endif
}

void CodeOptimiserModule::SignalTerminate() {
    GW::Hook::RemoveHook(ComputeCRC32_func);
    GW::Hook::RemoveHook(SortTriangles_Func);
    GW::Hook::RemoveHook(BoundSpheres_Func);
    GW::Hook::RemoveHook(RelaxCloth_Func);
}
