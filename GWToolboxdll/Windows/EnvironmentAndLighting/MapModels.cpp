#include "stdafx.h"

#include <GWCA/Context/MapContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Model.h>
#include <GWCA/GameEntities/Pathing.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hooker.h>

#include <Modules/GwDatModule.h>
#include <Utils/ArenaNetFileParser.h>
#include <Windows/EnvironmentAndLighting/D3DResources.h>
#include <Windows/EnvironmentAndLighting/MapModels.h>
#include <Windows/EnvironmentAndLighting/LightingMaps.h>

#include "Shaders/map_sway_vs.h"

namespace {
    using namespace EnvironmentAndLighting;

    constexpr float kDepthScale = 1024.f / 1023.f;
    constexpr float kDepthBias = 1.f / 1024.f;
    // Cloth vertices are a position, a normal and one UV in 32 bytes; smoke, dust and spell particles carry a colour instead and are 24.
    constexpr UINT kClothStride = 32;
    constexpr uint32_t kMaxRecords = 4096;
    constexpr uint32_t kLods = 3;
    constexpr uint32_t kMaxStages = 256;
    constexpr uint32_t kMaxGeosetId = 1u << 20;
    constexpr uint32_t kMaxGridSlots = 1u << 20;
    constexpr uint32_t kCheckFrames = 60;
    constexpr uint32_t kAgentCheckFrames = 10;
    constexpr uint32_t kPendingRefreshFrames = 600;
    constexpr size_t kGroupOffset = 12;
    constexpr uint32_t kMaxBones = 40;
    constexpr uint32_t kMaxSkinBones = 80;
    constexpr size_t kMaxMergedPages = 4;
    constexpr UINT kBoneRegister = 4;
    constexpr float kSameInstance = 50.f;
    constexpr float kAgentReach = 400.f;
    constexpr float kFlameLift = 60.f;
    constexpr float kSkyCameraDistance = 5000.f;
    constexpr uint32_t kForgetPoseFrames = 600;
    constexpr uint32_t kCutoutOps[] = {GW::ModelStageOp::AlphaTest, GW::ModelStageOp::Blended, GW::ModelStageOp::BlendedLayer};
    constexpr UINT kPageVertices = 1u << 18;
    constexpr UINT kPageIndices = 1u << 20;
    constexpr size_t kMaxPages = 8;
    constexpr UINT kMaxMeshVertices = 0xffff;
    constexpr uint32_t kMaxCutoutSize = 256;
    constexpr float kCutoutReference = .5f;
    // Characters' blended materials are alpha tested at ref 1, so only fully clear texels drop out.
    constexpr float kCharacterCutoutReference = 1.f / 255.f;
    constexpr float kMinGlowStrength = .04f;
    constexpr uint32_t kGlowSeenFrames = 2;
    constexpr uint32_t kTextureRetryFrames = 30;
    constexpr float kMinBillboardSize = 8.f;

    struct CasterVertex {
        float x, y, z, u, v, group;
    };

    struct Page {
        IDirect3DVertexBuffer9* vertices = nullptr;
        IDirect3DIndexBuffer9* indices = nullptr;
        UINT used_vertices = 0, used_indices = 0;
    };

    struct Submesh {
        size_t page = 0;
        UINT base_vertex = 0, vertex_count = 0, start_index = 0, primitives = 0;
        GwTexture cutout;
        float cutout_reference = kCutoutReference;
        uint32_t groups = 0, anchor_group = 0;
        Vector3 anchor;
        bool glows = false;
        bool merged = false;
        bool lamps_bound = false;
        bool texture_file_known = false;
        bool lamps_known = false;
        bool has_lamps = false;
        uint32_t texture_file = 0;
    };

    struct GlowPart {
        Vector3 local;
        float size = 0.f;
        uint32_t group = 0;
        uint32_t submesh = 0;
        uint32_t texture_file = 0;
        bool colored = false;
        Rgb color;
        float strength = 0.f;
        bool billboard = false;
        bool uses_alpha = false;
    };

    struct GlowColor {
        Rgb color;
        float strength = 0.f;
        float core_share = 1.f;
    };

    struct PlacedGlow {
        Vector3 position;
        float size = 0.f;
        uint32_t texture_file = 0;
        bool uses_alpha = false;
        uint32_t model = 0;
        bool billboard = false;
        bool color_known = false;
        GlowColor color;
    };

    // A bulb on a mesh: a point inside one triangle, posed with the triangle's corners.
    struct LampAnchor {
        uint32_t submesh = 0, submodel = 0;
        std::array<Vector3, 3> corners;
        std::array<uint32_t, 3> groups{};
        std::array<float, 3> weights{};
        bool posed = false;
        Rgb color;
        float strength = 0.f;
    };

    struct Geometry {
        uint64_t identity = 0;
        const GW::ModelGeometry* source = nullptr;
        std::vector<Submesh> submeshes;
        std::vector<GlowPart> glows;
        std::vector<LampAnchor> lamps;
        Vector3 center;
        float radius = 0.f;
    };

    struct Instance {
        size_t geometry = 0;
        std::array<float, 16> placement{};
        Vector3 center;
        float radius = 0.f;
        std::vector<uint64_t> pose_models;
        std::vector<bool> hidden_submeshes;
        uint32_t render_model = 0;
    };

    struct PartMesh {
        uint32_t serial = 0;
        std::vector<CasterVertex> vertices;
        std::vector<uint16_t> indices;
    };

    struct SkinnedPart {
        Submesh submesh;
        std::vector<uint32_t> bones;
        std::shared_ptr<const PartMesh> mesh;
    };

    struct SkinnedMesh {
        const GW::GrGeosetData* source = nullptr;
        std::vector<SkinnedPart> parts;
        uint32_t bones = 0;
        bool glows = false, texture_pending = false, cutout_released = false;
        float cutout_reference = 0.f;
        GlowPart glow;
        GwTexture cutout;
    };

    struct AgentGlow {
        uint32_t agent_id = 0, frame = 0, model_id = 0, submodel = 0, geoset_id = 0;
    };

    struct AgentPose {
        uint32_t agent_id = 0, frame = 0, model_id = 0, submodel = 0, geoset_id = 0, bone_count = 0;
        Vector3 position;
    };

    struct LiveBones {
        const GW::GrBone* first = nullptr;
        uint32_t count = 0;
        bool fresh = false;
    };

    struct Owner {
        size_t geometry = 0, submesh = 0;
    };

    GW::Constants::MapID map_id = GW::Constants::MapID::None;
    uint32_t frames_since_check = kCheckFrames;
    uint32_t frames_since_agents = kAgentCheckFrames;
    std::unordered_map<uint32_t, uint32_t> agent_render_models, next_agent_render_models;
    std::unordered_map<uint32_t, SkinnedMesh> agent_meshes;
    std::unordered_map<const GW::GrGeosetData*, SkinnedMesh> skinned_by_data;
    std::unordered_map<uint64_t, AgentPose> agent_poses;
    std::unordered_map<uint64_t, AgentGlow> agent_glows;
    std::vector<PlacedGlow> map_glows;
    std::vector<size_t> lamp_geometries;
    std::unordered_map<const GW::GrTextureData*, IDirect3DTexture9*> blit_copies;
    // Submeshes point into a copy's node, so a copy whose texture died is set aside until the casters are cleared.
    std::unordered_map<uint32_t, MapModels::FlameSource> flame_shapes;
    std::unordered_map<uint32_t, uint32_t> agent_posed_frame;
    struct PosedDraw {
        Submesh submesh;
        std::vector<float> palette;
    };
    struct PosedAgent {
        Vector3 position;
        std::vector<PosedDraw> draws;
    };
    struct PosedPiece {
        uint32_t agent_id;
        const SkinnedPart* part;
        const GW::GrBone* bones;
        Vector3 position, moved;
    };
    std::vector<PosedPiece> posed_pieces;
    std::vector<Page> merged_pages;
    std::map<std::vector<uint32_t>, Submesh> merged_meshes;
    bool merged_full = false;
    uint32_t next_part_serial = 0;
    std::vector<PosedAgent> posed_agents;
    uint32_t posed_agents_frame = 0;
    uint32_t frame = 0;
    uint32_t frames_since_refresh = 0;
    uint64_t signature = 0;
    uint32_t models_without_geosets = 0;
    struct BuiltSubmesh {
        Submesh submesh;
        Vector3 low, high;
        bool built = false;
    };
    std::unordered_map<const GW::GrGeosetData*, BuiltSubmesh> submesh_by_data;
    uint32_t generation = 0;
    bool check_due = true;
    bool drawing_map_part = false;
    bool drawn_part_known = false;
    Owner drawn_part;
    bool full = false;
    const GW::GrIdManager* geoset_registry = nullptr;
    const GW::Dx9DrawContext* draw_context = nullptr;
    IDirect3DDevice9* draw_device = nullptr;
    std::vector<bool> geoset_ids, next_ids, swaying_geosets;
    std::unordered_set<uint32_t> map_render_models, next_map_render_models;
    std::unordered_map<const GW::ModelGeometry*, size_t> visited;
    std::vector<float> sway_palette;

    std::vector<Page> pages;
    std::vector<Geometry> geometries;
    std::unordered_map<const GW::ModelGeometry*, size_t> geometry_index;
    std::vector<Instance> instances, next_instances;
    std::vector<GwTexture> pending_cutouts;
    std::unordered_map<uint32_t, Owner> owners, next_owners;
    std::vector<std::vector<size_t>> instances_of_geometry;
    std::vector<size_t> animated_instances;
    std::unordered_set<uint64_t> known_pose_models;
    IDirect3DVertexShader9* sway_shader = nullptr;
    IDirect3DVertexDeclaration9* sway_declaration = nullptr;
    bool sway_failed = false;

    uint64_t HashMix(const uint64_t hash, const uint64_t value) { return (hash ^ value) * 1099511628211ull; }


    template <typename T>
    const T* LiveObject(const GW::GrIdManager* manager, const uint32_t id, const GW::GrObjectType type)
    {
        if (!manager || !id) return nullptr;
        // The game reads id slots under the manager's lock and asserts a live id's slot is never null.
        auto& lock = const_cast<CRITICAL_SECTION&>(manager->lock);
        EnterCriticalSection(&lock);
        const auto object = id < manager->count ? static_cast<const T*>(manager->objects[id]) : nullptr;
        LeaveCriticalSection(&lock);
        return object && object->id == id && object->type == type ? object : nullptr;
    }

    std::array<const GW::GrIdManager*, static_cast<size_t>(GW::GrObjectType::Model) + 1> id_managers{};

    const GW::GrIdManager* IdManager(const GW::GrObjectType type) { return static_cast<size_t>(type) < id_managers.size() ? id_managers[static_cast<size_t>(type)] : nullptr; }

    // The game reuses a released id at once, so nothing it named may be read through that id again.
    void __cdecl OnGrObjectReleased(const GW::GrObjectType type, const uint32_t id)
    {
        if (type != GW::GrObjectType::Geoset) return;
        agent_meshes.erase(id);
        if (id < geoset_ids.size()) geoset_ids[id] = false;
        const auto owner = owners.find(id);
        if (owner == owners.end()) return;
        if (owner->second.geometry < geometries.size()) geometries[owner->second.geometry].source = nullptr;
        owners.erase(owner);
        check_due = true;
    }

    using Destruct_pt = decltype(GW::GrObjectVTable::Destruct);
    Destruct_pt ModelDestruct_Func = nullptr, ModelDestruct_Ret = nullptr;
    Destruct_pt GeosetDestruct_Func = nullptr, GeosetDestruct_Ret = nullptr;
    Destruct_pt TextureDestruct_Func = nullptr, TextureDestruct_Ret = nullptr;
    bool destructors_hooked = false;
    std::mutex released_lock;
    std::vector<uint32_t> released_models;
    std::vector<const GW::GrGeosetData*> released_meshes;
    std::vector<const GW::GrTextureData*> released_textures;
    std::vector<uint32_t> overlay_models;
    uint32_t sky_sun_model = 0;
    std::atomic<bool> objects_released = false;

    // Models and geosets die by the thousand on a map change, so they wait here and leave the caches in one pass at the next draw.
    void QueueRelease(const GW::GrObject* object)
    {
        {
            std::lock_guard lock(released_lock);
            if (object->type == GW::GrObjectType::Model) released_models.push_back(object->id);
            else if (const auto geoset = object->GetAsGrGeoset(); geoset && geoset->data) released_meshes.push_back(geoset->data);
            else if (const auto texture = object->GetAsGrTextureData()) released_textures.push_back(texture);
        }
        objects_released = true;
    }

    GW::GrObject* __fastcall OnModelDestruct(GW::GrObject* object, const uint32_t edx, const uint32_t flags)
    {
        GW::Hook::EnterHook();
        QueueRelease(object);
        const auto result = ModelDestruct_Ret(object, edx, flags);
        GW::Hook::LeaveHook();
        return result;
    }

    GW::GrObject* __fastcall OnGeosetDestruct(GW::GrObject* object, const uint32_t edx, const uint32_t flags)
    {
        GW::Hook::EnterHook();
        QueueRelease(object);
        const auto result = GeosetDestruct_Ret(object, edx, flags);
        GW::Hook::LeaveHook();
        return result;
    }

    GW::GrObject* __fastcall OnTextureDestruct(GW::GrObject* object, const uint32_t edx, const uint32_t flags)
    {
        GW::Hook::EnterHook();
        QueueRelease(object);
        const auto result = TextureDestruct_Ret(object, edx, flags);
        GW::Hook::LeaveHook();
        return result;
    }

    // Texture data has no id manager to search, so its destructor is found from the first texture copied.
    void HookTextureDestruct(const GW::GrTextureData& data)
    {
        if (TextureDestruct_Func || !data.vtable || !data.vtable->Destruct || data.vtable->Destruct == ModelDestruct_Func || data.vtable->Destruct == GeosetDestruct_Func) return;
        TextureDestruct_Func = data.vtable->Destruct;
        GW::Hook::CreateHook((void**)&TextureDestruct_Func, OnTextureDestruct, (void**)&TextureDestruct_Ret);
        GW::Hook::EnableHooks(TextureDestruct_Func);
    }

    Destruct_pt FindDestruct(const GW::GrObjectType type)
    {
        const auto manager = IdManager(type);
        if (!manager) return nullptr;
        Destruct_pt destruct = nullptr;
        auto& lock = const_cast<CRITICAL_SECTION&>(manager->lock);
        EnterCriticalSection(&lock);
        for (uint32_t id = 1; id < manager->count && !destruct; ++id) {
            const auto object = static_cast<const GW::GrObject*>(manager->objects[id]);
            if (object && object->type == type && object->vtable) destruct = object->vtable->Destruct;
        }
        LeaveCriticalSection(&lock);
        return destruct;
    }

    bool HookDestructors()
    {
        if (!ModelDestruct_Func && (ModelDestruct_Func = FindDestruct(GW::GrObjectType::Model))) {
            GW::Hook::CreateHook((void**)&ModelDestruct_Func, OnModelDestruct, (void**)&ModelDestruct_Ret);
            GW::Hook::EnableHooks(ModelDestruct_Func);
        }
        const auto geoset_destruct = FindDestruct(GW::GrObjectType::Geoset);
        if (!ModelDestruct_Func || !geoset_destruct) return false;
        // Gr objects may share one destructor, and one hook on it serves both.
        if (geoset_destruct != ModelDestruct_Func && !GeosetDestruct_Func) {
            GeosetDestruct_Func = geoset_destruct;
            GW::Hook::CreateHook((void**)&GeosetDestruct_Func, OnGeosetDestruct, (void**)&GeosetDestruct_Ret);
            GW::Hook::EnableHooks(GeosetDestruct_Func);
        }
        return true;
    }

    void ClearMergedMeshes()
    {
        for (auto& page : merged_pages) {
            ReleaseObject(page.vertices);
            ReleaseObject(page.indices);
        }
        merged_pages.clear();
        merged_meshes.clear();
        merged_full = false;
    }

    void ClearCasters()
    {
        for (auto& page : pages) {
            ReleaseObject(page.vertices);
            ReleaseObject(page.indices);
        }
        pages.clear();
        ClearMergedMeshes();
        geometries.clear();
        geometry_index.clear();
        instances.clear();
        instances_of_geometry.clear();
        animated_instances.clear();
        swaying_geosets.clear();
        known_pose_models.clear();
        owners.clear();
        agent_meshes.clear();
        skinned_by_data.clear();
        submesh_by_data.clear();
        agent_poses.clear();
        agent_glows.clear();
        map_glows.clear();
        lamp_geometries.clear();
        for (auto& [key, copy] : blit_copies) ReleaseObject(copy);
        blit_copies.clear();
        agent_posed_frame.clear();
        posed_agents.clear();
        posed_agents_frame = 0;
        flame_shapes.clear();
        pending_cutouts.clear();
        full = false;
        ++generation;
    }

    Page* PageWithRoom(IDirect3DDevice9* device, std::vector<Page>& pool, const size_t max_pages, const UINT vertex_count, const UINT index_count)
    {
        if (!pool.empty()) {
            auto& last = pool.back();
            if (last.used_vertices + vertex_count <= kPageVertices && last.used_indices + index_count <= kPageIndices) return &last;
        }
        if (pool.size() >= max_pages) return nullptr;
        Page page;
        constexpr DWORD usage = D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC;
        if (!EventLog.Check(device->CreateVertexBuffer(kPageVertices * sizeof(CasterVertex), usage, 0, D3DPOOL_DEFAULT, &page.vertices, nullptr), "a model shadow vertex page") ||
            !EventLog.Check(device->CreateIndexBuffer(kPageIndices * sizeof(uint16_t), usage, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &page.indices, nullptr), "a model shadow index page")) {
            ReleaseObject(page.vertices);
            ReleaseObject(page.indices);
            return nullptr;
        }
        return &pool.emplace_back(page);
    }

    uint64_t Identity(const GW::ModelGeometry& geometry)
    {
        auto hash = HashMix(14695981039346656037ull, geometry.record_count);
        if (!geometry.render_records) return 0;
        for (uint32_t i = 0; i < geometry.record_count; ++i) {
            const auto record = geometry.render_records[i];
            if (!record) return 0;
            for (const auto value : {record->material, record->index_counts[0], record->vertex_count, record->fvf}) hash = HashMix(hash, value);
        }
        return hash;
    }

    Vector3 Transform(const float* rows, const Vector3& p)
    {
        return {rows[0] * p.x + rows[1] * p.y + rows[2] * p.z + rows[3], rows[4] * p.x + rows[5] * p.y + rows[6] * p.z + rows[7], rows[8] * p.x + rows[9] * p.y + rows[10] * p.z + rows[11]};
    }

    bool FirstStage(const GW::ModelGeometry& geometry, const uint32_t material, uint32_t* first)
    {
        const auto stages = geometry.stage_count;
        if (stages > kMaxStages || !geometry.stage_fields) return false;
        const auto starts = geometry.stage_fields[GW::ModelStageField::MaterialStage];
        if (!starts || !geometry.stage_fields[GW::ModelStageField::Op] || !geometry.stage_fields[GW::ModelStageField::Texture]) return false;
        uint32_t seen = 0;
        for (uint32_t stage = 0; stage < stages; ++stage) {
            if (starts[stage] != 0 || seen++ != material) continue;
            *first = stage;
            return true;
        }
        return false;
    }

    GwTexture TextureFile(const GW::ModelGeometry& geometry, const uint32_t texture)
    {
        if (texture >= geometry.texture_count || !geometry.texture_files) return nullptr;
        const auto file = geometry.texture_files[texture];
        const auto file_id = file ? ArenaNetFileParser::FileHashToFileId(file) : 0;
        return file_id ? GwDatModule::LoadAlphaTextureFromFileId(file_id, kMaxCutoutSize) : nullptr;
    }

    GwTexture StageTexture(const GW::ModelGeometry& geometry, const uint32_t stage) { return TextureFile(geometry, geometry.stage_fields[GW::ModelStageField::Texture][stage]); }

    uint32_t StageTextureFile(const GW::ModelGeometry& geometry, const uint32_t stage)
    {
        const auto texture = geometry.stage_fields[GW::ModelStageField::Texture][stage];
        if (texture >= geometry.texture_count || !geometry.texture_files || !geometry.texture_files[texture]) return 0;
        return ArenaNetFileParser::FileHashToFileId(geometry.texture_files[texture]);
    }

    GwTexture ShaderMaterialTexture(const GW::ModelGeometry& geometry, const uint32_t material)
    {
        const auto materials = geometry.shader_materials;
        if (!materials || material >= geometry.shader_material_count || geometry.shader_stage_count > kMaxStages) return nullptr;
        uint32_t first = 0;
        for (uint32_t i = 0; i < material; ++i) first += materials[i].stage_count;
        if (!materials[material].stage_count || first >= geometry.shader_stage_count) return nullptr;
        const auto stages = reinterpret_cast<const GW::ModelShaderStage*>(materials + geometry.shader_material_count);
        return TextureFile(geometry, stages[first].texture);
    }

    GwTexture FindCutout(const GW::ModelGeometry& geometry, const uint32_t material)
    {
        if (!geometry.stage_count) return ShaderMaterialTexture(geometry, material);
        uint32_t stage = 0;
        if (!FirstStage(geometry, material, &stage) || std::ranges::find(kCutoutOps, geometry.stage_fields[GW::ModelStageField::Op][stage]) == std::end(kCutoutOps)) return nullptr;
        return StageTexture(geometry, stage);
    }

    bool ReadMesh(const GW::GrGeosetData& mesh, std::vector<CasterVertex>* vertices, std::vector<uint32_t>* groups)
    {
        const auto fvf = mesh.fvf;
        const auto index_count = mesh.index_count;
        const auto vertex_count = mesh.vertex_count;
        const auto stride = mesh.stride;
        const auto uv_sets = static_cast<uint32_t>(std::popcount((fvf >> 8) & 0xf));
        const auto attributes = stride - 8 * static_cast<uint32_t>(std::popcount((fvf >> 8) & 0xff));
        if (!(fvf & GW::ModelFvf::Position) || index_count < 3 || vertex_count < 3 || vertex_count > kMaxMeshVertices || stride < 12 || attributes > stride) return false;
        if (!mesh.indices || !mesh.vertices) return false;
        if (std::ranges::any_of(std::span(mesh.indices, index_count), [&](const uint16_t index) { return index >= vertex_count; })) return false;
        vertices->assign(vertex_count, {});
        groups->assign(vertex_count, 0);
        for (uint32_t v = 0; v < vertex_count; ++v) {
            const auto source = mesh.vertices + static_cast<size_t>(v) * stride;
            auto& target = (*vertices)[v];
            memcpy(&target.x, source, 3 * sizeof(float));
            if (uv_sets) memcpy(&target.u, source + attributes, 2 * sizeof(float));
            if (fvf & GW::ModelFvf::Group) (*groups)[v] = *reinterpret_cast<const uint32_t*>(source + kGroupOffset);
        }
        return true;
    }

    bool Upload(IDirect3DDevice9* device, const std::span<const CasterVertex> vertices, const std::span<const uint16_t> indices, Submesh* out, const bool merged = false)
    {
        auto& pool = merged ? merged_pages : pages;
        const auto vertex_count = static_cast<UINT>(vertices.size()), index_count = static_cast<UINT>(indices.size());
        const auto page = PageWithRoom(device, pool, merged ? kMaxMergedPages : kMaxPages, vertex_count, index_count);
        if (!page) {
            (merged ? merged_full : full) = true;
            return false;
        }
        void* mapped = nullptr;
        // Pages only ever grow, so a new mesh never touches bytes an earlier draw may still be reading.
        if (FAILED(page->vertices->Lock(page->used_vertices * sizeof(CasterVertex), vertex_count * sizeof(CasterVertex), &mapped, D3DLOCK_NOOVERWRITE))) return false;
        memcpy(mapped, vertices.data(), vertex_count * sizeof(CasterVertex));
        page->vertices->Unlock();
        if (FAILED(page->indices->Lock(page->used_indices * sizeof(uint16_t), index_count * sizeof(uint16_t), &mapped, D3DLOCK_NOOVERWRITE))) return false;
        memcpy(mapped, indices.data(), index_count * sizeof(uint16_t));
        page->indices->Unlock();
        out->page = static_cast<size_t>(page - pool.data());
        out->merged = merged;
        out->base_vertex = page->used_vertices;
        out->vertex_count = vertex_count;
        out->start_index = page->used_indices;
        out->primitives = index_count / 3;
        page->used_vertices += vertex_count;
        page->used_indices += index_count;
        return true;
    }

    bool BuildSubmesh(IDirect3DDevice9* device, const GW::GrGeosetData& mesh, Submesh* out, Vector3* low, Vector3* high)
    {
        std::vector<CasterVertex> vertices;
        std::vector<uint32_t> groups;
        if (!ReadMesh(mesh, &vertices, &groups)) return false;
        uint32_t anchor_vertices = 0;
        for (size_t v = 0; v < vertices.size(); ++v) {
            auto& vertex = vertices[v];
            const auto group = groups[v];
            if (group >= kMaxBones) return false;
            vertex.group = static_cast<float>(group);
            if (mesh.fvf & GW::ModelFvf::Group) {
                out->groups = std::max(out->groups, group + 1);
                if (v == 0) out->anchor_group = group;
                if (group == out->anchor_group) {
                    out->anchor = out->anchor + Vector3{vertex.x, vertex.y, vertex.z};
                    ++anchor_vertices;
                }
            }
            *low = {std::min(low->x, vertex.x), std::min(low->y, vertex.y), std::min(low->z, vertex.z)};
            *high = {std::max(high->x, vertex.x), std::max(high->y, vertex.y), std::max(high->z, vertex.z)};
        }
        if (anchor_vertices) out->anchor = out->anchor * (1.f / static_cast<float>(anchor_vertices));
        return Upload(device, vertices, std::span(mesh.indices, mesh.index_count), out);
    }

    const GW::GrTextureData* BlitTexture(const GW::Model& model, const uint32_t slot)
    {
        const auto handle = slot < std::size(model.blit_textures) ? model.blit_textures[slot] : nullptr;
        // ModelGetTexture reads a model's built textures through handles keyed 'grtx'.
        const auto texture = handle && handle->object && handle->key == GW::ObjectHandleKey::GrTexture ? static_cast<const GW::GrTexture*>(handle->object) : nullptr;
        const auto data = texture ? texture->data : nullptr;
        if (!data || !data->level_bits || !data->level_bits[0] || !data->width || !data->height || !data->levels) return nullptr;
        return data->format == GW::GrTextureFormat::Dxt1 || data->format == GW::GrTextureFormat::Dxt3 || data->format == GW::GrTextureFormat::Dxt5 ? data : nullptr;
    }

    std::array<float, 3> Color565(const uint16_t value) { return {((value >> 11) & 31) / 31.f, ((value >> 5) & 63) / 63.f, (value & 31) / 31.f}; }

    std::array<float, 4> Texel(const GW::GrTextureData& data, const float u, const float v)
    {
        const auto x = std::min(static_cast<uint32_t>((u - std::floor(u)) * static_cast<float>(data.width)), data.width - 1);
        const auto y = std::min(static_cast<uint32_t>((v - std::floor(v)) * static_cast<float>(data.height)), data.height - 1);
        const auto block_bytes = data.format == GW::GrTextureFormat::Dxt1 ? 8u : 16u;
        const auto blocks_x = std::max(1u, (data.width + 3) / 4);
        const auto block = data.level_bits[0] + (static_cast<size_t>(y / 4) * blocks_x + x / 4) * block_bytes;
        const auto pixel = (y % 4) * 4 + x % 4;
        const auto colors = block + block_bytes - 8;
        uint16_t c0, c1;
        uint32_t indices;
        memcpy(&c0, colors, 2);
        memcpy(&c1, colors + 2, 2);
        memcpy(&indices, colors + 4, 4);
        const auto a = Color565(c0), b = Color565(c1);
        const auto index = (indices >> (pixel * 2)) & 3;
        const auto four = data.format != GW::GrTextureFormat::Dxt1 || c0 > c1;
        std::array<float, 4> out{0.f, 0.f, 0.f, 1.f};
        for (int k = 0; k < 3; ++k) {
            switch (index) {
                case 0: out[k] = a[k]; break;
                case 1: out[k] = b[k]; break;
                case 2: out[k] = four ? (2.f * a[k] + b[k]) / 3.f : (a[k] + b[k]) * .5f; break;
                default: out[k] = four ? (a[k] + 2.f * b[k]) / 3.f : 0.f; break;
            }
        }
        if (data.format == GW::GrTextureFormat::Dxt1) {
            if (!four && index == 3) out[3] = 0.f;
        }
        else if (data.format == GW::GrTextureFormat::Dxt3) {
            out[3] = static_cast<float>((block[pixel / 2] >> ((pixel % 2) * 4)) & 0xf) / 15.f;
        }
        else {
            const auto a0 = static_cast<float>(block[0]), a1 = static_cast<float>(block[1]);
            uint64_t bits = 0;
            memcpy(&bits, block + 2, 6);
            const auto code = static_cast<uint32_t>((bits >> (pixel * 3)) & 7);
            if (code == 0) out[3] = a0 / 255.f;
            else if (code == 1) out[3] = a1 / 255.f;
            else if (a0 > a1) out[3] = ((8 - code) * a0 + (code - 1) * a1) / 7.f / 255.f;
            else if (code == 6) out[3] = 0.f;
            else if (code == 7) out[3] = 1.f;
            else out[3] = ((6 - code) * a0 + (code - 1) * a1) / 5.f / 255.f;
        }
        return out;
    }

    IDirect3DTexture9** CopyBlitTexture(IDirect3DDevice9* device, const GW::GrTextureData& data)
    {
        HookTextureDestruct(data);
        if (const auto copied = blit_copies.find(&data); copied != blit_copies.end()) return copied->second ? &copied->second : nullptr;
        auto& copy = blit_copies[&data];
        uint32_t levels = 0;
        while (levels < data.levels && data.level_bits[levels]) ++levels;
        const auto format = data.format == GW::GrTextureFormat::Dxt1 ? D3DFMT_DXT1 : data.format == GW::GrTextureFormat::Dxt3 ? D3DFMT_DXT3 : D3DFMT_DXT5;
        if (FAILED(device->CreateTexture(data.width, data.height, levels, 0, format, D3DPOOL_MANAGED, &copy, nullptr))) {
            copy = nullptr;
            return nullptr;
        }
        const auto block_bytes = data.format == GW::GrTextureFormat::Dxt1 ? 8u : 16u;
        for (uint32_t level = 0; level < levels; ++level) {
            const auto blocks_x = std::max(1u, ((data.width >> level) + 3) / 4), blocks_y = std::max(1u, ((data.height >> level) + 3) / 4);
            const auto row = blocks_x * block_bytes;
            D3DLOCKED_RECT locked{};
            if (FAILED(copy->LockRect(level, &locked, nullptr, 0))) continue;
            for (uint32_t block_row = 0; block_row < blocks_y; ++block_row) memcpy(static_cast<uint8_t*>(locked.pBits) + static_cast<size_t>(block_row) * locked.Pitch, data.level_bits[level] + static_cast<size_t>(block_row) * row, row);
            copy->UnlockRect(level);
        }
        return &copy;
    }

    void PlaceGlow(const GlowPart& glow, const Instance& instance)
    {
        if (glow.submesh < instance.hidden_submeshes.size() && instance.hidden_submeshes[glow.submesh]) return;
        const auto& p = instance.placement;
        const auto scale = std::sqrt(p[0] * p[0] + p[4] * p[4] + p[8] * p[8]);
        map_glows.push_back({Transform(p.data(), glow.local), glow.size * scale, glow.texture_file, glow.uses_alpha, instance.render_model, glow.billboard});
    }

    bool MeasureGlow(const GW::GrGeosetData& mesh, GlowPart* glow, const GW::GrTextureData* texels)
    {
        std::vector<CasterVertex> vertices;
        std::vector<uint32_t> groups;
        if (!ReadMesh(mesh, &vertices, &groups)) return false;
        std::unordered_map<uint32_t, uint32_t> counts;
        for (const auto group : groups) ++counts[group];
        glow->group = std::ranges::max_element(counts, {}, [](const auto& entry) { return entry.second; })->first;
        Vector3 low = {FLT_MAX, FLT_MAX, FLT_MAX}, high = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (size_t v = 0; v < vertices.size(); ++v) {
            if (groups[v] != glow->group) continue;
            const auto& vertex = vertices[v];
            low = {std::min(low.x, vertex.x), std::min(low.y, vertex.y), std::min(low.z, vertex.z)};
            high = {std::max(high.x, vertex.x), std::max(high.y, vertex.y), std::max(high.z, vertex.z)};
        }
        glow->local = (low + high) * .5f;
        const auto extent = high - low;
        glow->size = std::sqrt(Dot(extent, extent)) * .5f;
        if (!texels) return true;
        // The part is drawn additively, so what it gives off is its texture colour over its surface area, alpha unused.
        constexpr std::array<std::array<float, 3>, 4> kSamplePoints = {{{1.f / 3, 1.f / 3, 1.f / 3}, {2.f / 3, 1.f / 6, 1.f / 6}, {1.f / 6, 2.f / 3, 1.f / 6}, {1.f / 6, 1.f / 6, 2.f / 3}}};
        Rgb emitted;
        auto total_area = 0.f, lit_area = 0.f, lit_brightness = 0.f;
        for (uint32_t i = 0; i + 2 < mesh.index_count; i += 3) {
            const auto& a = vertices[mesh.indices[i]];
            const auto& b = vertices[mesh.indices[i + 1]];
            const auto& c = vertices[mesh.indices[i + 2]];
            const auto normal = Cross(Vector3{b.x - a.x, b.y - a.y, b.z - a.z}, Vector3{c.x - a.x, c.y - a.y, c.z - a.z});
            const auto area = std::sqrt(Dot(normal, normal)) * .5f;
            if (!(area > 0.f)) continue;
            for (const auto& weight : kSamplePoints) {
                const auto texel = Texel(*texels, a.u * weight[0] + b.u * weight[1] + c.u * weight[2], a.v * weight[0] + b.v * weight[1] + c.v * weight[2]);
                const auto share = area / kSamplePoints.size();
                const auto brightness = std::max({texel[0], texel[1], texel[2]});
                emitted = {emitted.r + texel[0] * share, emitted.g + texel[1] * share, emitted.b + texel[2] * share};
                lit_area += brightness * share;
                lit_brightness += brightness * brightness * share;
            }
            total_area += area;
        }
        if (!(total_area > 0.f) || !(lit_area > 0.f)) return false;
        const auto peak = Peak(emitted);
        // Dark gaps between the glowing shapes set the hue's mix but should not dim the light, so brightness is weighted by itself.
        glow->strength = lit_brightness / lit_area;
        if (glow->strength < kMinGlowStrength || !(peak > 0.f)) return false;
        glow->color = {emitted.r / peak, emitted.g / peak, emitted.b / peak};
        glow->colored = true;
        return true;
    }

    // False until the file is analysed; a texture too dim to give light comes back with no strength.
    bool FileGlow(const uint32_t file, const bool uses_alpha, GlowColor* out)
    {
        std::shared_ptr<const LightingMap> map;
        if (!LightingMaps::Find(file, &map)) return false;
        const auto& sample = uses_alpha ? map->alpha_weighted : map->opaque;
        const auto peak = Peak(sample.mean);
        *out = {};
        if (map->measured && sample.lit_strength >= kMinGlowStrength && peak > 0.f) *out = {Scale(sample.mean, 1.f / peak), sample.lit_strength, sample.core_share};
        return true;
    }

    bool BuildSkinnedMesh(IDirect3DDevice9* device, const GW::GrGeosetData& mesh, SkinnedMesh* out)
    {
        std::vector<CasterVertex> vertices;
        std::vector<uint32_t> groups;
        if (!ReadMesh(mesh, &vertices, &groups)) return false;
        out->bones = *std::ranges::max_element(groups) + 1;
        const std::span indices(mesh.indices, mesh.index_count);
        std::unordered_map<uint32_t, float> part_group;
        std::unordered_map<uint16_t, uint16_t> part_vertex;
        std::vector<CasterVertex> part_vertices;
        std::vector<uint16_t> part_indices;
        SkinnedPart part;
        const auto flush = [&] {
            if (part_indices.empty()) return true;
            if (!Upload(device, part_vertices, part_indices, &part.submesh)) return false;
            part.submesh.groups = static_cast<uint32_t>(part.bones.size());
            part.mesh = std::make_shared<const PartMesh>(PartMesh{++next_part_serial, part_vertices, part_indices});
            out->parts.push_back(std::move(part));
            part = {};
            part_group.clear();
            part_vertex.clear();
            part_vertices.clear();
            part_indices.clear();
            return true;
        };
        // The sway shader holds kMaxSkinBones bones, so a mesh with more is split into parts that each need no more.
        for (size_t t = 0; t + 2 < indices.size(); t += 3) {
            std::array triangle_groups = {groups[indices[t]], groups[indices[t + 1]], groups[indices[t + 2]]};
            std::ranges::sort(triangle_groups);
            const auto distinct = std::ranges::unique(triangle_groups).begin() - triangle_groups.begin();
            const auto added = std::count_if(triangle_groups.begin(), triangle_groups.begin() + distinct, [&](const uint32_t group) { return !part_group.contains(group); });
            if (part.bones.size() + added > kMaxSkinBones && !flush()) return false;
            for (size_t k = 0; k < 3; ++k) {
                const auto vertex = indices[t + k];
                const auto [slot, added_vertex] = part_vertex.try_emplace(vertex, static_cast<uint16_t>(part_vertices.size()));
                if (added_vertex) {
                    const auto [group, added_group] = part_group.try_emplace(groups[vertex], static_cast<float>(part.bones.size()));
                    if (added_group) part.bones.push_back(groups[vertex]);
                    part_vertices.push_back(vertices[vertex]);
                    part_vertices.back().group = group->second;
                }
                part_indices.push_back(slot->second);
            }
        }
        return flush() && !out->parts.empty();
    }

    bool ModelBones(const uint32_t model_id, const uint32_t submodel, LiveBones* bones)
    {
        const auto model = LiveObject<GW::GrModel>(IdManager(GW::GrObjectType::Model), model_id, GW::GrObjectType::Model);
        if (!model || submodel + 1 >= model->submodel_bound_count || !model->submodel_first_bone || !model->bones) return false;
        const auto first = model->submodel_first_bone[submodel], end = model->submodel_first_bone[submodel + 1];
        if (first >= end || end > model->bone_count || end > model->bone_total) return false;
        *bones = {model->bones + first, end - first, !model->bones_dirty};
        return true;
    }

    bool FreshBones(const GW::GrDrawCommand* command, LiveBones* bones) { return ModelBones(command->model_id, command->submodel, bones) && bones->fresh; }

    const GW::GrGeoset* GeosetAt(const GW::ModelGeometry& source, const uint32_t lod, const uint32_t i)
    {
        const auto handle = source.geosets[lod * source.record_count + i];
        const auto geoset = handle ? static_cast<const GW::GrGeoset*>(handle->object) : nullptr;
        return geoset && geoset->type == GW::GrObjectType::Geoset && geoset->id < kMaxGeosetId ? geoset : nullptr;
    }

    size_t GeometryFor(IDirect3DDevice9* device, const GW::ModelGeometry* source)
    {
        const auto identity = Identity(*source);
        if (!identity) return SIZE_MAX;
        if (const auto found = geometry_index.find(source); found != geometry_index.end() && geometries[found->second].source == source && geometries[found->second].identity == identity) return found->second;
        if (full) return SIZE_MAX;
        if (!source->geosets) {
            ++models_without_geosets;
            return SIZE_MAX;
        }
        Geometry geometry;
        geometry.identity = identity;
        geometry.source = source;
        Vector3 low = {FLT_MAX, FLT_MAX, FLT_MAX}, high = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        geometry.submeshes.resize(source->record_count);
        for (uint32_t i = 0; i < source->record_count; ++i) {
            const auto geoset = GeosetAt(*source, 0, i);
            const auto mesh = geoset ? geoset->data : nullptr;
            auto& submesh = geometry.submeshes[i];
            uint32_t stage = 0;
            if (mesh && FirstStage(*source, source->render_records[i]->material, &stage) && source->stage_fields[GW::ModelStageField::Op][stage] == GW::ModelStageOp::Additive) {
                GlowPart glow;
                glow.submesh = i;
                glow.texture_file = StageTextureFile(*source, stage);
                if (glow.texture_file && MeasureGlow(*mesh, &glow, nullptr)) geometry.glows.push_back(glow);
                submesh = {};
                continue;
            }
            if (!mesh) {
                submesh = {};
                continue;
            }
            auto [shared, first_build] = submesh_by_data.try_emplace(mesh);
            if (first_build) {
                auto& built = shared->second;
                built.low = {FLT_MAX, FLT_MAX, FLT_MAX};
                built.high = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
                built.built = BuildSubmesh(device, *mesh, &built.submesh, &built.low, &built.high);
            }
            if (!shared->second.built) {
                submesh = {};
                continue;
            }
            submesh = shared->second.submesh;
            low = {std::min(low.x, shared->second.low.x), std::min(low.y, shared->second.low.y), std::min(low.z, shared->second.low.z)};
            high = {std::max(high.x, shared->second.high.x), std::max(high.y, shared->second.high.y), std::max(high.z, shared->second.high.z)};
            submesh.cutout = (mesh->fvf >> 8) & 0xf ? FindCutout(*source, source->render_records[i]->material) : nullptr;
            if (submesh.cutout && !*submesh.cutout) pending_cutouts.push_back(submesh.cutout);
        }
        if (low.x > high.x) return SIZE_MAX;
        geometry.center = (low + high) * .5f;
        const auto extent = high - low;
        geometry.radius = std::sqrt(Dot(extent, extent)) * .5f;
        geometry_index[source] = geometries.size();
        geometries.push_back(std::move(geometry));
        return geometries.size() - 1;
    }

    std::array<float, 16> Placement(const GW::Model& model)
    {
        std::array<float, 9> turn = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
        if (model.flags & GW::ModelFlags::Rotated) {
            const auto& a = model.axis_a;
            const auto& b = model.axis_b;
            const auto c = Cross({a.x, a.y, a.z}, {b.x, b.y, b.z});
            turn = {-c.x, c.y, -c.z, -a.x, a.y, -a.z, -b.x, b.y, -b.z};
        }
        if (model.scale != 0.f && model.scale != 1.f) {
            for (auto& value : turn) value *= model.scale;
        }
        const auto& t = model.position;
        return {turn[0], turn[1], turn[2], t.x, turn[3], turn[4], turn[5], t.y, turn[6], turn[7], turn[8], t.z, 0.f, 0.f, 0.f, 1.f};
    }

    const GW::Model* ModelFromHandle(const void* handle_record)
    {
        const auto handle = static_cast<const GW::ObjectHandle*>(handle_record);
        if (!handle || (static_cast<uint32_t>(handle->key) && handle->key != GW::ObjectHandleKey::Model)) return nullptr;
        return static_cast<const GW::Model*>(handle->object);
    }

    void AddModel(IDirect3DDevice9* device, const GW::Model* model)
    {
        if (!model) return;
        const GW::GrModel* render_model = nullptr;
        if (const auto handle = model->gr_model; handle && handle->key == GW::ObjectHandleKey::GrModel) {
            render_model = static_cast<const GW::GrModel*>(handle->object);
            if (render_model && render_model->type != GW::GrObjectType::Model) render_model = nullptr;
            if (render_model) next_map_render_models.insert(render_model->id);
        }
        const auto source = model->geometry;
        if (!source || source->record_count > kMaxRecords) return;
        const auto [seen, first_sight] = visited.try_emplace(source, SIZE_MAX);
        if (first_sight) seen->second = GeometryFor(device, source);
        const auto index = seen->second;
        if (index == SIZE_MAX) return;
        const auto& geometry = geometries[index];
        Instance instance;
        instance.geometry = index;
        instance.placement = Placement(*model);
        instance.render_model = render_model ? render_model->id : 0;
        const auto& m = instance.placement;
        const auto& c = geometry.center;
        instance.center = {m[0] * c.x + m[1] * c.y + m[2] * c.z + m[3], m[4] * c.x + m[5] * c.y + m[6] * c.z + m[7], m[8] * c.x + m[9] * c.y + m[10] * c.z + m[11]};
        auto stretch = 0.f;
        for (const auto row : {0, 4, 8}) stretch = std::max(stretch, std::sqrt(m[row] * m[row] + m[row + 1] * m[row + 1] + m[row + 2] * m[row + 2]));
        instance.radius = geometry.radius * stretch;
        if (render_model && render_model->submodels) {
            for (uint32_t k = 0; k < render_model->submodel_count; ++k) {
                const auto& submodel = render_model->submodels[k];
                if (submodel.visible) continue;
                for (uint32_t i = 0; i < source->record_count; ++i) {
                    const auto geoset = GeosetAt(*source, 0, i);
                    if (!geoset || geoset->id != submodel.geoset_id) continue;
                    instance.hidden_submeshes.resize(source->record_count);
                    instance.hidden_submeshes[i] = true;
                }
            }
        }
        next_instances.push_back(instance);

        if (!first_sight) return;
        for (uint32_t lod = 0; lod < kLods; ++lod) {
            for (uint32_t i = 0; i < source->record_count; ++i) {
                const auto geoset = geometry.submeshes[i].primitives ? GeosetAt(*source, lod, i) : nullptr;
                if (!geoset) continue;
                next_owners[geoset->id] = {index, i};
                if (geoset->id >= next_ids.size()) next_ids.resize(geoset->id + 1);
                next_ids[geoset->id] = true;
            }
        }
    }

    void AddZoneModels(IDirect3DDevice9* device, const GW::MapZonesContext& zones)
    {
        for (const auto& level : zones.levels) {
            if (level.count > kMaxGridSlots || !level.slots) continue;
            for (uint32_t i = 0; i < level.count; ++i) {
                uint32_t count = 0;
                const auto zone_instances = zones.GetSlotInstances(level.slots[i], &count);
                if (!zone_instances) continue;
                for (uint32_t j = 0; j < count; ++j) {
                    // Level 0 zones keep a model-info value in this field instead of a model handle.
                    if (zone_instances[j].level) AddModel(device, ModelFromHandle(zone_instances[j].model));
                }
            }
        }
    }

    void FindDrawContext(IDirect3DDevice9* device)
    {
        draw_device = device;
        const auto context = GW::Render::GetDx9DrawContext();
        draw_context = context && context->device == device ? context : nullptr;
        if (destructors_hooked) return;
        for (const auto type : {GW::GrObjectType::Cloud, GW::GrObjectType::Camera, GW::GrObjectType::Geoset, GW::GrObjectType::Model}) id_managers[static_cast<size_t>(type)] = GW::Render::GetGrIdManager(type);
        geoset_registry = IdManager(GW::GrObjectType::Geoset);
        GW::Render::SetGrObjectReleasedCallback(OnGrObjectReleased);
        destructors_hooked = HookDestructors();
    }

    uint64_t MapSignature()
    {
        auto hash = 14695981039346656037ull;
        const auto map = GW::GetMapContext();
        hash = HashMix(hash, reinterpret_cast<uintptr_t>(map));
        if (!map) return hash;
        const auto props = map->props;
        hash = HashMix(hash, reinterpret_cast<uintptr_t>(props));
        if (props) hash = HashMix(HashMix(hash, reinterpret_cast<uintptr_t>(props->propArray.begin())), props->propArray.size());
        const auto zones = map->zones;
        hash = HashMix(hash, reinterpret_cast<uintptr_t>(zones));
        if (!zones) return hash;
        for (const auto& pool : zones->pools) hash = HashMix(HashMix(hash, reinterpret_cast<uintptr_t>(pool.instances)), pool.count);
        for (const auto& level : zones->levels) hash = HashMix(HashMix(hash, reinterpret_cast<uintptr_t>(level.slots)), level.count);
        return hash;
    }

    void Refresh(IDirect3DDevice9* device)
    {
        visited.clear();
        models_without_geosets = 0;
        next_ids.assign(geoset_ids.size(), false);
        next_instances.clear();
        next_owners.clear();
        next_map_render_models.clear();
        FindDrawContext(device);
        const auto map = GW::GetMapContext();
        if (map && GW::Map::GetIsMapLoaded()) {
            if (const auto props = map->props) {
                for (const auto prop : props->propArray)
                    if (prop) AddModel(device, ModelFromHandle(prop->interactive_model));
            }
            if (const auto zones = map->zones) AddZoneModels(device, *zones);
        }
        geoset_ids.swap(next_ids);
        instances.swap(next_instances);
        owners.swap(next_owners);
        map_render_models.swap(next_map_render_models);
        instances_of_geometry.assign(geometries.size(), {});
        swaying_geosets.assign(geoset_ids.size(), false);
        for (const auto& [id, owner] : owners) {
            if (!geometries[owner.geometry].submeshes[owner.submesh].groups) continue;
            if (id >= swaying_geosets.size()) swaying_geosets.resize(id + 1);
            swaying_geosets[id] = true;
        }
        animated_instances.clear();
        for (size_t i = 0; i < instances.size(); ++i) {
            instances_of_geometry[instances[i].geometry].push_back(i);
            if (std::ranges::any_of(geometries[instances[i].geometry].submeshes, [](const Submesh& submesh) { return submesh.groups && submesh.primitives; })) animated_instances.push_back(i);
        }
        map_glows.clear();
        for (const auto& instance : instances) {
            for (const auto& glow : geometries[instance.geometry].glows) PlaceGlow(glow, instance);
        }
        known_pose_models.clear();
        ++generation;
    }
    template <typename Visit>
    void ForEachAgentGeometry(const GW::Agent& agent, const Visit& visit)
    {
        const auto add = [&](const uintptr_t handle_record) {
            const auto model = ModelFromHandle(reinterpret_cast<const void*>(handle_record));
            const auto geometry = model ? model->geometry : nullptr;
            if (geometry && geometry->geosets && geometry->record_count <= kMaxRecords) visit(*model, *geometry);
        };
        add(agent.model_handle);
        const auto living = agent.GetAsAgentLiving();
        const auto equipment = living && living->equip ? *living->equip : nullptr;
        if (!equipment) return;
        for (const auto link : equipment->link_model_handles) add(reinterpret_cast<uintptr_t>(link));
    }

    void RefreshAgents()
    {
        next_agent_render_models.clear();
        const auto add_render_model = [](const uintptr_t handle_record, const uint32_t agent_id) {
            const auto model = ModelFromHandle(reinterpret_cast<const void*>(handle_record));
            const auto handle = model ? model->gr_model : nullptr;
            if (!handle || handle->key != GW::ObjectHandleKey::GrModel) return;
            const auto render_model = static_cast<const GW::GrModel*>(handle->object);
            if (render_model && render_model->type == GW::GrObjectType::Model) next_agent_render_models[render_model->id] = agent_id;
        };
        if (const auto agents = GW::Agents::GetAgentArray()) {
            for (const auto agent : *agents) {
                if (!agent) continue;
                add_render_model(agent->model_handle, agent->agent_id);
                if (const auto living = agent->GetAsAgentLiving(); living && living->equip && *living->equip) {
                    for (const auto link : (*living->equip)->link_model_handles) add_render_model(reinterpret_cast<uintptr_t>(link), agent->agent_id);
                }
            }
        }
        agent_render_models.swap(next_agent_render_models);
        std::erase_if(agent_poses, [](const auto& pose) { return frame - pose.second.frame > kForgetPoseFrames; });
        std::erase_if(agent_glows, [](const auto& glow) { return frame - glow.second.frame > kForgetPoseFrames; });
    }

    const GW::GrDrawCommand* CurrentCommand(const GW::GrDrawCommandType type)
    {
        if (!draw_context || draw_context->drawing != 1) return nullptr;
        const auto command = draw_context->current_command;
        return command && command->type == type ? command : nullptr;
    }

    bool SameInstance(const Instance& instance, const Submesh& submesh, const GW::GrBone* bones)
    {
        const auto d = Transform(instance.placement.data(), submesh.anchor) - Transform(bones[submesh.anchor_group].rows, submesh.anchor);
        return Dot(d, d) < kSameInstance * kSameInstance;
    }

    void CapturePose(const GW::GrDrawCommand* command)
    {
        if (command->geoset_id >= swaying_geosets.size() || !swaying_geosets[command->geoset_id]) return;
        const auto model = static_cast<uint64_t>(command->model_id) << 32 | command->submodel;
        if (known_pose_models.contains(model)) return;
        const auto owner = owners.find(command->geoset_id);
        if (owner == owners.end()) return;
        const auto& submesh = geometries[owner->second.geometry].submeshes[owner->second.submesh];
        if (!submesh.groups) return;
        LiveBones bones;
        if (!FreshBones(command, &bones) || bones.count < submesh.groups) return;
        known_pose_models.insert(model);
        const auto drawn = Transform(bones.first[submesh.anchor_group].rows, submesh.anchor);
        auto best = kSameInstance;
        Instance* found = nullptr;
        for (const auto index : instances_of_geometry[owner->second.geometry]) {
            auto& instance = instances[index];
            const auto d = Transform(instance.placement.data(), submesh.anchor) - drawn;
            const auto distance = std::sqrt(Dot(d, d));
            if (distance >= best) continue;
            best = distance;
            found = &instance;
        }
        if (!found) return;
        found->pose_models.resize(geometries[owner->second.geometry].submeshes.size());
        found->pose_models[owner->second.submesh] = model;
    }

    bool EnsureSwayProgram(IDirect3DDevice9* device)
    {
        if (sway_failed) return false;
        if (sway_declaration) return true;
        constexpr D3DVERTEXELEMENT9 elements[] = {
            {0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
            {0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
            {0, 20, D3DDECLTYPE_FLOAT1, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1},
            D3DDECL_END(),
        };
        if (EnsureVertexShader(device, map_sway_vs, &sway_shader) && SUCCEEDED(device->CreateVertexDeclaration(elements, &sway_declaration))) return true;
        ReleaseObject(sway_shader);
        ReleaseObject(sway_declaration);
        sway_failed = true;
        return false;
    }

    void DrawSubmesh(IDirect3DDevice9* device, const Submesh& submesh, size_t* bound_page)
    {
        const auto texture = submesh.cutout ? *submesh.cutout : nullptr;
        if (submesh.glows || (submesh.cutout && !texture)) return;
        if (const auto wanted_page = submesh.page + (submesh.merged ? kMaxPages : 0); wanted_page != *bound_page) {
            *bound_page = wanted_page;
            const auto& page = (submesh.merged ? merged_pages : pages)[submesh.page];
            device->SetStreamSource(0, page.vertices, 0, sizeof(CasterVertex));
            device->SetIndices(page.indices);
        }
        const std::array cutout = {submesh.cutout_reference, texture ? 1.f : 0.f, 0.f, 0.f};
        device->SetTexture(0, texture);
        device->SetPixelShaderConstantF(0, cutout.data(), 1);
        device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, static_cast<INT>(submesh.base_vertex), 0, submesh.vertex_count, submesh.start_index, submesh.primitives);
    }
    class SwayProgram {
    public:
        SwayProgram(IDirect3DDevice9* device, const std::array<float, 16>& clip)
            : device(device)
        {
            device->GetVertexShader(&shader);
            device->GetVertexDeclaration(&declaration);
            device->SetVertexShader(sway_shader);
            device->SetVertexDeclaration(sway_declaration);
            device->SetVertexShaderConstantF(0, clip.data(), 4);
        }

        ~SwayProgram()
        {
            device->SetVertexShader(shader);
            device->SetVertexDeclaration(declaration);
            ReleaseObject(shader);
            ReleaseObject(declaration);
        }

        SwayProgram(const SwayProgram&) = delete;
        SwayProgram& operator=(const SwayProgram&) = delete;

    private:
        IDirect3DVertexDeclaration9* declaration = nullptr;
        IDirect3DVertexShader9* shader = nullptr;
        IDirect3DDevice9* device;
    };

    void ResolveAgentTextures(IDirect3DDevice9* device, const GW::Agent& agent, const uint32_t id, SkinnedMesh* mesh)
    {
        auto found = false, named = false;
        GwTexture file_texture;
        uint32_t texture_file = 0;
        const GW::GrTextureData* blit = nullptr;
        ForEachAgentGeometry(agent, [&](const GW::Model& model, const GW::ModelGeometry& geometry) {
            for (uint32_t lod = 0; lod < kLods; ++lod) {
                for (uint32_t i = 0; i < geometry.record_count; ++i) {
                    const auto geoset = GeosetAt(geometry, lod, i);
                    const auto record = geoset && geoset->id == id && geometry.render_records ? geometry.render_records[i] : nullptr;
                    uint32_t stage = 0;
                    if (!record || !FirstStage(geometry, record->material, &stage)) continue;
                    found = true;
                    const auto op = geometry.stage_fields[GW::ModelStageField::Op][stage];
                    mesh->glows = op == GW::ModelStageOp::Additive;
                    mesh->cutout_reference = op == GW::ModelStageOp::AlphaTest ? kCutoutReference : op == GW::ModelStageOp::Blended || op == GW::ModelStageOp::BlendedLayer ? kCharacterCutoutReference : 0.f;
                    const auto blit_id = geometry.stage_fields[GW::ModelStageField::Blit] ? geometry.stage_fields[GW::ModelStageField::Blit][stage] : GW::ModelStageField::NoBlit;
                    named = blit_id >= std::size(model.blit_textures);
                    texture_file = named ? StageTextureFile(geometry, stage) : 0;
                    file_texture = named && !mesh->glows && mesh->cutout_reference > 0.f ? StageTexture(geometry, stage) : nullptr;
                    blit = named ? nullptr : BlitTexture(model, blit_id);
                }
            }
        });
        mesh->texture_pending = found && !named && !blit && (mesh->glows || mesh->cutout_reference > 0.f);
        if (mesh->glows) {
            mesh->glow.texture_file = texture_file;
            mesh->glows = MeasureGlow(*mesh->source, &mesh->glow, blit) && (mesh->glow.colored || texture_file);
            return;
        }
        mesh->cutout = mesh->cutout_reference > 0.f && (mesh->source->fvf >> 8) & 0xf ? (blit ? UnownedTexture(CopyBlitTexture(device, *blit)) : file_texture) : nullptr;
        for (auto& part : mesh->parts) {
            part.submesh.cutout = mesh->cutout;
            part.submesh.cutout_reference = mesh->cutout_reference;
        }
    }

    const SkinnedMesh* AgentMesh(IDirect3DDevice9* device, const GW::Agent& agent, const uint32_t id)
    {
        const auto geoset = LiveObject<GW::GrGeoset>(geoset_registry, id, GW::GrObjectType::Geoset);
        const auto source = geoset ? geoset->data : nullptr;
        if (const auto built = agent_meshes.find(id); built != agent_meshes.end() && built->second.source == source) {
            const auto retry = built->second.texture_pending && frame % kTextureRetryFrames == 0;
            if (std::exchange(built->second.cutout_released, false) || retry) ResolveAgentTextures(device, agent, id, &built->second);
            return &built->second;
        }
        if (full || !source) return nullptr;
        const auto shared = skinned_by_data.find(source);
        auto& mesh = agent_meshes[id];
        mesh = {};
        mesh.source = source;
        ResolveAgentTextures(device, agent, id, &mesh);
        if (mesh.glows) {
            mesh.parts.clear();
        }
        else if (shared != skinned_by_data.end()) {
            mesh.parts = shared->second.parts;
            mesh.bones = shared->second.bones;
        }
        else {
            auto& built = skinned_by_data[source];
            if (!BuildSkinnedMesh(device, *source, &built)) built.parts.clear();
            mesh.parts = built.parts;
            mesh.bones = built.bones;
        }
        for (auto& part : mesh.parts) {
            part.submesh.cutout = mesh.cutout;
            part.submesh.cutout_reference = mesh.cutout_reference;
        }
        return &mesh;
    }

    const GW::GrGeosetData* CurrentGeosetMesh()
    {
        const auto command = CurrentCommand(GW::GrDrawCommandType::Geoset);
        const auto geoset = command ? LiveObject<GW::GrGeoset>(geoset_registry, command->geoset_id, GW::GrObjectType::Geoset) : nullptr;
        const auto data = geoset ? geoset->data : nullptr;
        return data && data->indices && data->vertices ? data : nullptr;
    }


    bool IsParticleDraw() { return CurrentCommand(GW::GrDrawCommandType::Particles) != nullptr; }

    void LoadModels(IDirect3DDevice9* device)
    {
        check_due = false;
        const auto current = MapSignature();
        if (current == signature && device == draw_device && !(models_without_geosets && frames_since_refresh >= kPendingRefreshFrames)) return;
        signature = current;
        frames_since_refresh = 0;
        Refresh(device);
    }

    Submesh* DrawnSubmesh()
    {
        if (!drawn_part_known || drawn_part.geometry >= geometries.size()) return nullptr;
        auto& geometry = geometries[drawn_part.geometry];
        return drawn_part.submesh < geometry.submeshes.size() ? &geometry.submeshes[drawn_part.submesh] : nullptr;
    }

    bool CaptureAgentPose(IDirect3DDevice9* device, const DrawSetup& state)
    {
        const auto command = CurrentCommand(GW::GrDrawCommandType::Geoset);
        const auto owner = command ? agent_render_models.find(command->model_id) : agent_render_models.end();
        if (owner == agent_render_models.end()) return false;
        const auto id = command->geoset_id;
        const auto agent_id = owner->second;
        const auto drawn_part = static_cast<uint64_t>(command->model_id) << 32 | command->submodel;
        const auto agent = GW::Agents::GetAgentByID(agent_id);
        const auto mesh = agent ? AgentMesh(device, *agent, id) : nullptr;
        if (mesh && mesh->glows) {
            agent_glows[drawn_part] = {agent_id, frame, command->model_id, command->submodel, id};
            return true;
        }
        // Newer models keep no blend op per material, so a glowing or see-through card is known by how the game draws it.
        if (state.Additive() || (state.blends && !state.writes_depth)) return true;
        LiveBones bones;
        if (!mesh || mesh->parts.empty() || !FreshBones(command, &bones) || bones.count < mesh->bones) return true;
        agent_poses[drawn_part] = {agent_id, frame, command->model_id, command->submodel, id, bones.count, {agent->pos.x, agent->pos.y, agent->z}};
        agent_posed_frame[agent_id] = frame;
        return true;
    }

    bool GeosetBounds(const GW::GrDrawCommand* command, Vector3* low, Vector3* high)
    {
        const auto mesh = CurrentGeosetMesh();
        LiveBones bones;
        if (!mesh || !(mesh->fvf & GW::ModelFvf::Position) || mesh->stride < 12 || mesh->vertex_count < 3 || !FreshBones(command, &bones)) return false;
        const auto grouped = (mesh->fvf & GW::ModelFvf::Group) != 0;
        *low = {FLT_MAX, FLT_MAX, FLT_MAX};
        *high = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (uint32_t v = 0; v < mesh->vertex_count; ++v) {
            const auto source = mesh->vertices + static_cast<size_t>(v) * mesh->stride;
            const auto group = grouped ? *reinterpret_cast<const uint32_t*>(source + kGroupOffset) : 0u;
            if (group >= bones.count) return false;
            Vector3 local;
            memcpy(&local, source, sizeof(local));
            const auto world = Transform(bones.first[group].rows, local);
            *low = {std::min(low->x, world.x), std::min(low->y, world.y), std::min(low->z, world.z)};
            *high = {std::max(high->x, world.x), std::max(high->y, world.y), std::max(high->z, world.z)};
        }
        return true;
    }
    // A bulb lights about as far as a candle flame: its glow, not the whole string, sets the reach.
    constexpr float kBulbSize = 8.f;
    // How far past the view a bulb's light can still fall on what is in it.
    constexpr float kBulbReach = 60.f;

    uint32_t SubmeshTextureFile(Geometry& geometry, const size_t record)
    {
        auto& submesh = geometry.submeshes[record];
        if (submesh.texture_file_known || !geometry.source) return submesh.texture_file;
        submesh.texture_file_known = true;
        const auto& source = *geometry.source;
        uint32_t stage = 0;
        if (!source.render_records || record >= source.record_count || !FirstStage(source, source.render_records[record]->material, &stage)) return 0;
        if (source.stage_fields[GW::ModelStageField::Blit][stage] != GW::ModelStageField::NoBlit) return 0;
        const auto texture = source.stage_fields[GW::ModelStageField::Texture][stage];
        if (texture >= source.texture_count || !source.texture_files || !source.texture_files[texture]) return 0;
        submesh.texture_file = ArenaNetFileParser::FileHashToFileId(source.texture_files[texture]);
        return submesh.texture_file;
    }

    // A strip of lamps repeats its texture along the mesh, so each bulb in the texture is found on every triangle that covers it.
    void BindLamps(const GW::GrDrawCommand* command, const size_t geometry_index, const size_t record, const LightingMap& map)
    {
        auto& geometry = geometries[geometry_index];
        const auto geoset = LiveObject<GW::GrGeoset>(geoset_registry, command->geoset_id, GW::GrObjectType::Geoset);
        std::vector<CasterVertex> vertices;
        std::vector<uint32_t> groups;
        if (!geoset || !geoset->data || !ReadMesh(*geoset->data, &vertices, &groups)) return;
        const auto& mesh = *geoset->data;
        const auto posed = geometry.submeshes[record].groups > 0;
        const auto had_lamps = !geometry.lamps.empty();
        for (uint32_t i = 0; i + 2 < mesh.index_count; i += 3) {
            const std::array corner_index = {mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]};
            const auto& a = vertices[corner_index[0]];
            const auto& b = vertices[corner_index[1]];
            const auto& c = vertices[corner_index[2]];
            const auto denominator = (b.v - c.v) * (a.u - c.u) + (c.u - b.u) * (a.v - c.v);
            if (std::abs(denominator) < 1e-12f) continue;
            const auto low_u = std::floor(std::min({a.u, b.u, c.u})), high_u = std::max({a.u, b.u, c.u});
            const auto low_v = std::floor(std::min({a.v, b.v, c.v})), high_v = std::max({a.v, b.v, c.v});
            for (const auto& spot : map.spots) {
                for (auto tile_u = low_u; tile_u <= high_u; tile_u += 1.f) {
                    for (auto tile_v = low_v; tile_v <= high_v; tile_v += 1.f) {
                        const auto u = spot.u + tile_u, v = spot.v + tile_v;
                        const auto wa = ((b.v - c.v) * (u - c.u) + (c.u - b.u) * (v - c.v)) / denominator;
                        const auto wb = ((c.v - a.v) * (u - c.u) + (a.u - c.u) * (v - c.v)) / denominator;
                        const auto wc = 1.f - wa - wb;
                        if (wa < 0.f || wb < 0.f || wc < 0.f) continue;
                        LampAnchor anchor;
                        anchor.submesh = static_cast<uint32_t>(record);
                        anchor.submodel = command->submodel;
                        anchor.posed = posed;
                        anchor.color = spot.color;
                        anchor.strength = spot.strength;
                        anchor.weights = {wa, wb, wc};
                        for (auto k = 0; k < 3; ++k) {
                            const auto& vertex = vertices[corner_index[k]];
                            anchor.corners[k] = {vertex.x, vertex.y, vertex.z};
                            anchor.groups[k] = groups.empty() ? 0 : groups[corner_index[k]];
                        }
                        geometry.lamps.push_back(anchor);
                    }
                }
            }
        }
        if (!had_lamps && !geometry.lamps.empty()) lamp_geometries.push_back(geometry_index);
    }
} // namespace

namespace EnvironmentAndLighting::MapModels {
    void Load(IDirect3DDevice9* device) { LoadModels(device); }

    void BeginFrame(const GW::Constants::MapID next_map)
    {
        overlay_models.clear();
        sky_sun_model = 0;
        if (const auto map = GW::GetMapContext(); map && GW::Map::GetIsMapLoaded()) {
            const auto sun = map->environment ? map->environment->sky.sun_sprite_draw : nullptr;
            if (sun && sun->key == GW::ObjectHandleKey::GrModel && sun->object) sky_sun_model = static_cast<const GW::GrModel*>(sun->object)->id;
            for (auto overlay = map->overlays.Get()->Next(); overlay; overlay = overlay->link.Next()) {
                const auto handle = overlay->model;
                if (overlay->flags & GW::MapOverlay::Hidden || !handle || handle->key != GW::ObjectHandleKey::GrModel || !handle->object) continue;
                overlay_models.push_back(static_cast<const GW::GrModel*>(handle->object)->id);
            }
        }
        if (next_map != map_id) {
            map_id = next_map;
            geoset_ids.clear();
            agent_render_models.clear();
            ClearCasters();
            signature = 0;
            frames_since_check = kCheckFrames;
            frames_since_agents = kAgentCheckFrames;
        }
        ++frame;
        if (++frames_since_agents >= kAgentCheckFrames) {
            frames_since_agents = 0;
            RefreshAgents();
        }
        if (std::erase_if(pending_cutouts, [](const GwTexture& texture) { return *texture != nullptr; })) ++generation;
        ++frames_since_refresh;
        if (++frames_since_check < kCheckFrames) return;
        frames_since_check = 0;
        check_due = true;
    }

    bool CurrentCameraClip(std::array<float, 16>* clip)
    {
        auto command = CurrentCommand(GW::GrDrawCommandType::Geoset);
        if (!command) command = CurrentCommand(GW::GrDrawCommandType::Particles);
        if (!command || !geoset_registry) return false;
        const auto camera = LiveObject<GW::GrCamera>(IdManager(GW::GrObjectType::Camera), command->camera_id, GW::GrObjectType::Camera);
        if (!camera || camera->flags & GW::GrCameraFlags::Orthographic) return false;
        const auto& p = camera->projection;
        std::array<float, 16> projection = {p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7],
            p[8] * kDepthScale, p[9] * kDepthScale, p[10] * kDepthScale, (p[11] - kDepthBias) * kDepthScale, p[8], p[9], p[10], p[11]};
        if (p[10] == 0.f) return false;
        for (auto& value : projection) value /= p[10];
        const auto& v = camera->view;
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                (*clip)[r * 4 + c] = projection[r * 4] * v[c] + projection[r * 4 + 1] * v[4 + c] + projection[r * 4 + 2] * v[8 + c] + (c == 3 ? projection[r * 4 + 3] : 0.f);
            }
        }
        return true;
    }

    // Only map objects burn: a skill's warm particles at a standing character would otherwise settle into a fire.
    bool CurrentFlame(FlameSource* out)
    {
        if (const auto command = CurrentCommand(GW::GrDrawCommandType::Geoset)) {
            // A worn costume piece, such as a burning pumpkin head, is drawn as a model of its own, neither the map's nor the character's.
            const auto worn = !map_render_models.contains(command->model_id);
            if (worn && agent_render_models.contains(command->model_id)) return false;
            Vector3 low, high;
            if (!GeosetBounds(command, &low, &high)) return false;
            const auto extent = high - low;
            const auto key = worn ? static_cast<uint64_t>(command->model_id) << 32 | command->submodel : command->model_id;
            *out = {{(low.x + high.x) * .5f, (low.y + high.y) * .5f, low.z + (high.z - low.z) * .25f}, std::sqrt(Dot(extent, extent)) * .5f, key, worn};
            out->to_middle = (high.z - low.z) * .25f;
            if (!worn) flame_shapes[command->model_id] = *out;
            return true;
        }
        const auto command = CurrentCommand(GW::GrDrawCommandType::Particles);
        if (!command) return false;
        const auto carried = agent_render_models.contains(command->model_id);
        if (!carried && !map_render_models.contains(command->model_id)) return false;
        const auto model = LiveObject<GW::GrModel>(IdManager(GW::GrObjectType::Model), command->model_id, GW::GrObjectType::Model);
        if (model && model->submodels && command->submodel < model->submodel_count) {
            const auto& submodel = model->submodels[command->submodel];
            if (submodel.visible && (submodel.center.x != 0.f || submodel.center.y != 0.f)) {
                *out = {{submodel.center.x, submodel.center.y, submodel.center.z}, submodel.radius, carried ? static_cast<uint64_t>(command->model_id) << 32 | command->submodel : command->model_id, carried, true};
                return true;
            }
        }
        if (carried) return false;
        if (const auto known = flame_shapes.find(command->model_id); known != flame_shapes.end()) {
            *out = known->second;
            out->particle = true;
            return true;
        }
        LiveBones bones;
        if (!ModelBones(command->model_id, 0, &bones) || !bones.fresh) return false;
        const auto& root = bones.first->rows;
        *out = {{root[3], root[7], root[11] - kFlameLift}, kFlameLift, command->model_id, false, true};
        return true;
    }

    int CurrentDrawSortGroup()
    {
        if (!draw_context || draw_context->drawing != 1 || !draw_context->current_command) return -1;
        const auto command = draw_context->current_command;
        const auto model = LiveObject<GW::GrModel>(IdManager(GW::GrObjectType::Model), command->model_id, GW::GrObjectType::Model);
        return model && model->submodels && command->submodel < model->submodel_count ? static_cast<int>(model->submodels[command->submodel].h0010[0]) : -1;
    }

    bool CurrentDrawIsMarker()
    {
        if (!draw_context || draw_context->drawing != 1 || !draw_context->current_command) return false;
        const auto model = LiveObject<GW::GrModel>(IdManager(GW::GrObjectType::Model), draw_context->current_command->model_id, GW::GrObjectType::Model);
        return model && (model->layer == GW::GrModelLayer::AgentMarker || std::ranges::find(overlay_models, model->id) != overlay_models.end());
    }

    void ForgetReleasedObjects()
    {
        if (!objects_released.exchange(false)) return;
        std::vector<uint32_t> ids;
        decltype(released_meshes) meshes;
        decltype(released_textures) textures;
        {
            std::lock_guard lock(released_lock);
            ids.swap(released_models);
            meshes.swap(released_meshes);
            textures.swap(released_textures);
        }
        for (const auto texture : textures) {
            const auto copy = blit_copies.find(texture);
            if (copy == blit_copies.end()) continue;
            for (auto& mesh : agent_meshes | std::views::values) {
                if (mesh.cutout.get() != &copy->second) continue;
                mesh.cutout.reset();
                mesh.cutout_released = true;
                for (auto& part : mesh.parts) part.submesh.cutout.reset();
            }
            ReleaseObject(copy->second);
            blit_copies.erase(copy);
        }
        for (const auto mesh : meshes) {
            submesh_by_data.erase(mesh);
            skinned_by_data.erase(mesh);
        }
        std::ranges::sort(ids);
        const auto released = [&ids](const uint64_t key) { return std::ranges::binary_search(ids, static_cast<uint32_t>(key >> 32)); };
        for (const auto id : ids) {
            flame_shapes.erase(id);
            agent_render_models.erase(id);
        }
        std::erase_if(known_pose_models, released);
        std::erase_if(agent_poses, [&released](const auto& pose) { return released(pose.first); });
        std::erase_if(agent_glows, [&released](const auto& glow) { return released(glow.first); });
    }

    void BeginDraw(IDirect3DDevice9* device)
    {
        drawing_map_part = drawn_part_known = false;
        ForgetReleasedObjects();
        if (check_due || device != draw_device) LoadModels(device);
        const auto command = CurrentCommand(GW::GrDrawCommandType::Geoset);
        if (!command) return;
        const auto id = command->geoset_id;
        if (id >= geoset_ids.size() || !geoset_ids[id]) return;
        CapturePose(command);
        drawing_map_part = true;
        const auto owner = owners.find(id);
        if (owner == owners.end()) return;
        drawn_part = owner->second;
        drawn_part_known = true;
    }

    bool CurrentDrawIsMapPart()
    {
        return drawing_map_part;
    }

    bool CurrentDrawHasLamps(IDirect3DDevice9* device, IDirect3DPixelShader9* shader)
    {
        const auto submesh = DrawnSubmesh();
        if (!submesh) return false;
        if (submesh->lamps_known) return submesh->has_lamps;
        DWORD operation = D3DTOP_DISABLE, argument = 0;
        device->GetTextureStageState(0, D3DTSS_COLOROP, &operation);
        device->GetTextureStageState(0, D3DTSS_COLORARG1, &argument);
        // The game draws lamps unlit, its texture's colour alone, which is also how it draws snow and frost.
        if (shader || operation != D3DTOP_SELECTARG1 || (argument & D3DTA_SELECTMASK) != D3DTA_TEXTURE) {
            submesh->lamps_known = true;
            return false;
        }
        auto& geometry = geometries[drawn_part.geometry];
        if (!geometry.source || Identity(*geometry.source) != geometry.identity) return false;
        std::shared_ptr<const LightingMap> map;
        if (!LightingMaps::Find(SubmeshTextureFile(geometry, drawn_part.submesh), &map)) return false;
        submesh->lamps_known = true;
        submesh->has_lamps = map->lamps;
        if (!map->lamps) return false;
        if (!submesh->lamps_bound) {
            submesh->lamps_bound = true;
            BindLamps(CurrentCommand(GW::GrDrawCommandType::Geoset), drawn_part.geometry, drawn_part.submesh, *map);
        }
        return true;
    }

    bool CurrentDrawIsSkySun()
    {
        const auto command = sky_sun_model ? CurrentCommand(GW::GrDrawCommandType::Geoset) : nullptr;
        return command && command->model_id == sky_sun_model;
    }

    bool CurrentDrawIsSky(const Vector3& scene_eye)
    {
        const auto command = CurrentCommand(GW::GrDrawCommandType::Geoset);
        if (!command || map_render_models.contains(command->model_id) || agent_render_models.contains(command->model_id)) return false;
        const auto camera = LiveObject<GW::GrCamera>(IdManager(GW::GrObjectType::Camera), command->camera_id, GW::GrObjectType::Camera);
        if (!camera) return false;
        const auto& v = camera->view;
        const Vector3 eye = {-(v[0] * v[3] + v[4] * v[7] + v[8] * v[11]), -(v[1] * v[3] + v[5] * v[7] + v[9] * v[11]), -(v[2] * v[3] + v[6] * v[7] + v[10] * v[11])};
        const auto offset = eye - scene_eye;
        return Dot(offset, offset) > kSkyCameraDistance * kSkyCameraDistance;
    }

    bool CurrentEffectPart(EffectPart* part)
    {
        const auto command = CurrentCommand(GW::GrDrawCommandType::Geoset);
        if (!command || drawing_map_part) return false;
        *part = {command->model_id, command->submodel, command->geoset_id};
        return true;
    }

    bool ReadEffectPart(const EffectPart& part, uint32_t* color, Vector3* center, float* radius)
    {
        const auto model = LiveObject<GW::GrModel>(IdManager(GW::GrObjectType::Model), part.model, GW::GrObjectType::Model);
        if (!model || !model->submodels || part.submodel >= model->submodel_count) return false;
        const auto& submodel = model->submodels[part.submodel];
        if (submodel.geoset_id != part.geoset || !submodel.visible) return false;
        *color = submodel.color;
        const auto& middle = submodel.center;
        *center = {middle.x, middle.y, middle.z};
        *radius = submodel.radius;
        return true;
    }

    bool CurrentCloth(IDirect3DDevice9* device, const DrawSetup& state, const DrawBatch& batch, Vector3* center, bool* worn)
    {
        if (!batch.indexed || batch.user_vertices || batch.type != D3DPT_TRIANGLELIST || state.Additive() || !state.alpha_test) return false;
        const auto command = CurrentCommand(GW::GrDrawCommandType::Particles);
        if (!command) return false;
        const auto on_agent = agent_render_models.contains(command->model_id);
        if (!on_agent && !map_render_models.contains(command->model_id)) return false;
        IDirect3DVertexBuffer9* stream = nullptr;
        UINT offset = 0, stride = 0;
        if (FAILED(device->GetStreamSource(0, &stream, &offset, &stride)) || !stream) return false;
        stream->Release();
        if (stride != kClothStride) return false;
        const auto model = LiveObject<GW::GrModel>(IdManager(GW::GrObjectType::Model), command->model_id, GW::GrObjectType::Model);
        if (!model || !model->submodels || command->submodel >= model->submodel_count || !model->submodels[command->submodel].visible) return false;
        const auto& middle = model->submodels[command->submodel].center;
        *center = {middle.x, middle.y, middle.z};
        *worn = on_agent;
        return true;
    }

    bool ObserveDraw(IDirect3DDevice9* device, const DrawSetup& state)
    {
        if (!drawing_map_part) return !IsParticleDraw() && CaptureAgentPose(device, state);
        // Some map parts, such as the star over resurrection shrines, have a blended material but are drawn additively.
        if (!state.Additive() || !DrawnSubmesh()) return false;
        const auto command = CurrentCommand(GW::GrDrawCommandType::Geoset);
        if (!command) return false;
        auto& geometry = geometries[drawn_part.geometry];
        auto& submesh = geometry.submeshes[drawn_part.submesh];
        if (submesh.glows || !geometry.source) return false;
        const auto& source = *geometry.source;
        if (!source.geosets || Identity(source) != geometry.identity) return false;
        submesh.glows = true;
        ++generation;
        const auto record = drawn_part.submesh;
        const auto geoset = LiveObject<GW::GrGeoset>(geoset_registry, command->geoset_id, GW::GrObjectType::Geoset);
        uint32_t stage = 0;
        GlowPart glow;
        glow.submesh = record;
        if (!geoset || !geoset->data || !source.render_records || !FirstStage(source, source.render_records[record]->material, &stage)) return false;
        glow.texture_file = StageTextureFile(source, stage);
        if (!glow.texture_file || !MeasureGlow(*geoset->data, &glow, nullptr)) return false;
        // A billboard's corners share one point until the game's vertex shader spreads them, so its drawn bound gives the size.
        uint32_t color = 0;
        Vector3 center;
        float drawn_radius = 0.f;
        if (glow.size < kMinBillboardSize && ReadEffectPart({command->model_id, command->submodel, command->geoset_id}, &color, &center, &drawn_radius)) {
            glow.size = std::max(glow.size, drawn_radius);
            glow.billboard = true;
        }
        glow.uses_alpha = state.UsesTextureAlpha();
        geometry.glows.push_back(glow);
        for (const auto i : instances_of_geometry[drawn_part.geometry]) PlaceGlow(glow, instances[i]);
        return false;
    }

    void CollectGlows(const Vector3& eye, const float reach, std::vector<Glow>* out)
    {
        const auto add = [&](const Vector3& position, const float size, const GlowColor& color, const bool fixed, const uint64_t source, const bool billboard) {
            const auto offset = position - eye;
            if (Dot(offset, offset) > reach * reach || color.strength < kMinGlowStrength) return;
            // A billboard's light reaches as far as a disc with the area of its sprite's bright core, not its whole quad.
            const auto lit_size = billboard ? size * 2.f * std::sqrt(color.core_share / std::numbers::pi_v<float>) : size;
            out->push_back({position, lit_size, color.color, color.strength, fixed, source});
        };
        for (auto& glow : map_glows) {
            if (!glow.color_known) glow.color_known = FileGlow(glow.texture_file, glow.uses_alpha, &glow.color);
            if (glow.color_known) add(glow.position, glow.size, glow.color, true, glow.model, glow.billboard);
        }
        for (const auto& seen : agent_glows | std::views::values) {
            if (frame - seen.frame > kGlowSeenFrames) continue;
            const auto mesh = agent_meshes.find(seen.geoset_id);
            LiveBones bones;
            if (mesh == agent_meshes.end() || !mesh->second.glows || !ModelBones(seen.model_id, seen.submodel, &bones)) continue;
            auto& glow = mesh->second.glow;
            if (GlowColor color; !glow.colored && FileGlow(glow.texture_file, false, &color)) {
                glow.colored = true;
                glow.color = color.color;
                glow.strength = color.strength;
            }
            if (glow.colored && glow.group < bones.count) add(Transform(bones.first[glow.group].rows, glow.local), glow.size, {glow.color, glow.strength}, false, static_cast<uint64_t>(seen.model_id) << 32 | seen.submodel, false);
        }
    }

    void CollectLamps(const CameraBasis& camera, const float reach, const float z_near, std::vector<Glow>* out)
    {
        const auto& eye = camera.eye;
        for (const auto geometry_index : lamp_geometries) {
            const auto& lamps = geometries[geometry_index].lamps;
            for (const auto i : instances_of_geometry[geometry_index]) {
                const auto& instance = instances[i];
                const auto to_instance = instance.center - eye;
                if (std::sqrt(Dot(to_instance, to_instance)) > reach + instance.radius || !SphereInView(camera, ZUp(to_instance), instance.radius, z_near)) continue;
                const auto& p = instance.placement;
                const auto scale = std::sqrt(p[0] * p[0] + p[4] * p[4] + p[8] * p[8]);
                const auto model = LiveObject<GW::GrModel>(IdManager(GW::GrObjectType::Model), instance.render_model, GW::GrObjectType::Model);
                if (!model || !model->submodels) continue;
                LiveBones bones;
                auto bones_submodel = UINT32_MAX;
                for (size_t k = 0; k < lamps.size(); ++k) {
                    const auto& lamp = lamps[k];
                    if (lamp.submesh < instance.hidden_submeshes.size() && instance.hidden_submeshes[lamp.submesh]) continue;
                    // A string blinks by showing one set of its bulbs, a submodel of their own, at a time.
                    if (lamp.submodel >= model->submodel_count || !model->submodels[lamp.submodel].visible) continue;
                    std::array<Vector3, 3> world;
                    auto world_scale = scale;
                    if (lamp.posed) {
                        if (bones_submodel != lamp.submodel && !ModelBones(instance.render_model, lamp.submodel, &bones)) bones = {};
                        bones_submodel = lamp.submodel;
                        if (std::ranges::any_of(lamp.groups, [&bones](const uint32_t group) { return group >= bones.count; })) continue;
                        for (auto c = 0; c < 3; ++c) world[c] = Transform(bones.first[lamp.groups[c]].rows, lamp.corners[c]);
                        const auto& rows = bones.first[lamp.groups[0]].rows;
                        world_scale = std::sqrt(rows[0] * rows[0] + rows[4] * rows[4] + rows[8] * rows[8]);
                    }
                    else {
                        for (auto c = 0; c < 3; ++c) world[c] = Transform(p.data(), lamp.corners[c]);
                    }
                    const auto position = world[0] * lamp.weights[0] + world[1] * lamp.weights[1] + world[2] * lamp.weights[2];
                    const auto offset = position - eye;
                    if (Dot(offset, offset) > reach * reach || !SphereInView(camera, ZUp(offset), kBulbReach * world_scale, z_near)) continue;
                    out->push_back({position, kBulbSize * world_scale, lamp.color, lamp.strength, false, static_cast<uint64_t>(k + 1) << 32 | instance.render_model});
                }
            }
        }
    }

    uint32_t GetGeneration() { return generation; }

    bool HasCasters() { return !instances.empty(); }

    bool HasAnimatedCasters() { return !animated_instances.empty(); }

    size_t GetInstanceCount() { return instances.size(); }

    void Draw(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted, const CasterFilter& animated_elsewhere, const uint64_t light_source, const bool solid_only)
    {
        auto bound_page = SIZE_MAX;
        for (const auto& instance : instances) {
            if ((light_source && instance.render_model == light_source) || !wanted(instance.center, instance.radius)) continue;
            const auto skip_animated = animated_elsewhere && animated_elsewhere(instance.center, instance.radius);
            std::array<float, 16> transform{};
            for (auto row = 0; row < 4; ++row) {
                for (auto column = 0; column < 4; ++column) {
                    for (auto k = 0; k < 4; ++k) transform[row * 4 + column] += clip[row * 4 + k] * instance.placement[k * 4 + column];
                }
            }
            device->SetVertexShaderConstantF(0, transform.data(), 4);
            const auto& submeshes = geometries[instance.geometry].submeshes;
            for (size_t i = 0; i < submeshes.size(); ++i) {
                const auto& submesh = submeshes[i];
                const auto hidden = i < instance.hidden_submeshes.size() && instance.hidden_submeshes[i];
                if (submesh.primitives && !hidden && !(skip_animated && submesh.groups) && !(solid_only && submesh.cutout)) DrawSubmesh(device, submesh, &bound_page);
            }
        }
    }

    void DrawAnimated(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted)
    {
        if (animated_instances.empty() || !EnsureSwayProgram(device)) return;
        const SwayProgram program(device, clip);
        auto bound_page = SIZE_MAX;
        for (const auto index : animated_instances) {
            auto& instance = instances[index];
            const auto& submeshes = geometries[instance.geometry].submeshes;
            if (!wanted(instance.center, instance.radius)) continue;
            for (size_t i = 0; i < submeshes.size(); ++i) {
                const auto& submesh = submeshes[i];
                if (!submesh.groups || !submesh.primitives || (i < instance.hidden_submeshes.size() && instance.hidden_submeshes[i])) continue;
                const auto model = i < instance.pose_models.size() ? instance.pose_models[i] : 0;
                LiveBones bones;
                auto posed = model && ModelBones(static_cast<uint32_t>(model >> 32), static_cast<uint32_t>(model), &bones) && bones.fresh && bones.count >= submesh.groups;
                if (posed && !SameInstance(instance, submesh, bones.first)) {
                    known_pose_models.erase(model);
                    instance.pose_models[i] = 0;
                    posed = false;
                }
                sway_palette.resize(submesh.groups * 12);
                for (uint32_t g = 0; g < submesh.groups; ++g) std::copy_n(posed ? bones.first[g].rows : instance.placement.data(), 12, sway_palette.begin() + g * 12);
                device->SetVertexShaderConstantF(kBoneRegister, sway_palette.data(), submesh.groups * 3);
                DrawSubmesh(device, submesh, &bound_page);
            }
        }
    }

    const Submesh* MergedMesh(IDirect3DDevice9* device, const std::span<const PosedPiece> pieces)
    {
        static std::vector<uint32_t> key;
        key.clear();
        for (const auto& piece : pieces) key.push_back(piece.part->mesh->serial);
        if (const auto found = merged_meshes.find(key); found != merged_meshes.end()) return &found->second;
        std::vector<CasterVertex> vertices;
        std::vector<uint16_t> indices;
        uint32_t bone_base = 0;
        for (const auto& piece : pieces) {
            const auto vertex_base = vertices.size();
            for (auto vertex : piece.part->mesh->vertices) {
                vertex.group += static_cast<float>(bone_base);
                vertices.push_back(vertex);
            }
            for (const auto index : piece.part->mesh->indices) indices.push_back(static_cast<uint16_t>(vertex_base + index));
            bone_base += static_cast<uint32_t>(piece.part->bones.size());
        }
        Submesh merged;
        if (!Upload(device, vertices, indices, &merged, true)) return nullptr;
        merged.groups = bone_base;
        return &merged_meshes.emplace(key, merged).first->second;
    }

    void AddPosedDraw(PosedAgent& agent, size_t& used, const Submesh& submesh, const std::span<const PosedPiece> pieces)
    {
        if (used == agent.draws.size()) agent.draws.emplace_back();
        auto& draw = agent.draws[used++];
        draw.submesh = submesh;
        size_t bones = 0;
        for (const auto& piece : pieces) bones += piece.part->bones.size();
        draw.palette.resize(bones * 12);
        auto bone = draw.palette.data();
        for (const auto& piece : pieces) {
            for (const auto index : piece.part->bones) {
                memcpy(bone, piece.bones[index].rows, sizeof(GW::GrBone::rows));
                bone[3] += piece.moved.x;
                bone[7] += piece.moved.y;
                bone[11] += piece.moved.z;
                bone += 12;
            }
        }
    }

    // A character's solid parts share one draw while their bones fit the shader; a see-through part needs its own texture.
    void BuildAgentDraws(IDirect3DDevice9* device)
    {
        if (merged_full) ClearMergedMeshes();
        std::ranges::sort(posed_pieces, {}, [](const PosedPiece& piece) { return std::tuple(piece.agent_id, static_cast<bool>(piece.part->submesh.cutout), piece.part->mesh->serial); });
        size_t agents = 0;
        for (size_t first = 0; first < posed_pieces.size();) {
            if (agents == posed_agents.size()) posed_agents.emplace_back();
            auto& agent = posed_agents[agents++];
            agent.position = posed_pieces[first].position;
            const auto agent_id = posed_pieces[first].agent_id;
            size_t used = 0;
            while (first < posed_pieces.size() && posed_pieces[first].agent_id == agent_id) {
                const auto& head = *posed_pieces[first].part;
                auto last = first + 1;
                auto bones = head.bones.size();
                auto vertices = head.mesh->vertices.size();
                while (!head.submesh.cutout && last < posed_pieces.size() && posed_pieces[last].agent_id == agent_id) {
                    const auto& next = *posed_pieces[last].part;
                    if (next.submesh.cutout || bones + next.bones.size() > kMaxSkinBones || vertices + next.mesh->vertices.size() > UINT16_MAX) break;
                    bones += next.bones.size();
                    vertices += next.mesh->vertices.size();
                    ++last;
                }
                const std::span group(posed_pieces.data() + first, last - first);
                const auto merged = group.size() > 1 ? MergedMesh(device, group) : nullptr;
                if (merged) {
                    AddPosedDraw(agent, used, *merged, group);
                }
                else {
                    for (size_t i = 0; i < group.size(); ++i) AddPosedDraw(agent, used, group[i].part->submesh, group.subspan(i, 1));
                }
                first = last;
            }
            agent.draws.resize(used);
        }
        posed_agents.resize(agents);
    }

    void PoseAgents(IDirect3DDevice9* device)
    {
        posed_pieces.clear();
        for (auto& pose : agent_poses | std::views::values) {
            const auto last = agent_posed_frame.find(pose.agent_id);
            if (last == agent_posed_frame.end() || pose.frame != last->second) continue;
            const auto mesh = agent_meshes.find(pose.geoset_id);
            const auto agent = GW::Agents::GetAgentByID(pose.agent_id);
            if (mesh == agent_meshes.end() || mesh->second.parts.empty() || !agent) continue;
            const Vector3 position = {agent->pos.x, agent->pos.y, agent->z};
            LiveBones live;
            if (!ModelBones(pose.model_id, pose.submodel, &live) || live.count != pose.bone_count) continue;
            // Bones the game has not refreshed still hold the pose from where the agent last stood, so they follow it.
            const auto& root = live.first->rows;
            const auto offset = Vector3{root[3], root[7], root[11]} - (live.fresh ? position : pose.position);
            if (Dot(offset, offset) >= kAgentReach * kAgentReach) continue;
            if (live.fresh) pose.position = position;
            const auto moved = position - pose.position;
            for (const auto& part : mesh->second.parts) posed_pieces.push_back({pose.agent_id, &part, live.first, position, moved});
        }
        BuildAgentDraws(device);
    }

    bool HasAgentPoses() { return !agent_poses.empty(); }

    bool AnyPosedAgent(IDirect3DDevice9* device, const AgentFilter& wanted)
    {
        if (agent_poses.empty()) return false;
        if (posed_agents_frame != frame) {
            posed_agents_frame = frame;
            PoseAgents(device);
        }
        return std::ranges::any_of(posed_agents, [&](const PosedAgent& agent) { return wanted(agent.position); });
    }

    void DrawAgents(IDirect3DDevice9* device, const std::array<float, 16>& clip, const AgentFilter& wanted)
    {
        if (agent_poses.empty() || !EnsureSwayProgram(device)) return;
        if (posed_agents_frame != frame) {
            posed_agents_frame = frame;
            PoseAgents(device);
        }
        const SwayProgram program(device, clip);
        auto bound_page = SIZE_MAX;
        for (const auto& agent : posed_agents) {
            if (!wanted(agent.position)) continue;
            for (const auto& draw : agent.draws) {
                device->SetVertexShaderConstantF(kBoneRegister, draw.palette.data(), static_cast<UINT>(draw.palette.size() / 4));
                DrawSubmesh(device, draw.submesh, &bound_page);
            }
        }
    }

    void ReleaseDeviceResources()
    {
        ClearCasters();
        ReleaseObject(sway_shader);
        ReleaseObject(sway_declaration);
        sway_failed = false;
        geoset_ids.clear();
        signature = 0;
        check_due = true;
    }

    void Release()
    {
        ReleaseDeviceResources();
        geoset_ids = {};
        next_ids = {};
        map_render_models = {};
        next_map_render_models = {};
        next_instances = {};
        visited = {};
        agent_render_models = {};
        next_agent_render_models = {};
        map_id = GW::Constants::MapID::None;
        draw_context = nullptr;
        draw_device = nullptr;
        if (GW::Render::GetGrObjectReleasedCallback() == OnGrObjectReleased) GW::Render::SetGrObjectReleasedCallback(nullptr);
        for (auto destruct : {&ModelDestruct_Func, &GeosetDestruct_Func, &TextureDestruct_Func}) {
            if (*destruct) GW::Hook::RemoveHook(*destruct);
            *destruct = nullptr;
        }
        ModelDestruct_Ret = GeosetDestruct_Ret = TextureDestruct_Ret = nullptr;
        destructors_hooked = false;
        objects_released = false;
        released_models = {};
        released_meshes = {};
        released_textures = {};
    }
} // namespace EnvironmentAndLighting::MapModels
