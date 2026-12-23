#include "stdafx.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/CameraMgr.h>

#include <Windows/GwForever/CasterCache.h>
#include <Windows/GwForever/MapModels.h>
#include <Windows/GwForever/SunShadows.h>

#include "Shaders/sun_shadow_ps.h"

namespace {
    using namespace GwForever;

    constexpr auto kReadableDepth = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));
    constexpr auto kNullColor = static_cast<D3DFORMAT>(MAKEFOURCC('N', 'U', 'L', 'L'));
    constexpr float kSceneCameraReach = 3000.f;
    constexpr UINT kCharacterSize = 2048;
    constexpr float kLightDepth = 4000.f;
    constexpr float kFarHalf = 10000.f;
    constexpr float kFarDepth = 14000.f;
    // Our terrain mesh is coarser than the game's and pokes above it in places; this keeps gentle ground from shadowing itself.
    constexpr float kTerrainLift = 16.f;
    constexpr float kCharacterReach = 900.f;
    constexpr float kSwayReach = 1024.f;
    constexpr size_t kFireSlots = 4;
    constexpr float kFireNear = 10.f, kFireActorReach = 160.f, kFireOwnReach = 48.f, kFireMatch = 24.f;

    struct Matrix {
        std::array<float, 16> m = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
    };

    struct LightView {
        Vector3 center, right, up, forward, sun;
        float half = 0.f;
        float depth = kLightDepth;
        Matrix game;
        std::array<float, 12> eye_rows = {};
    };

    struct ShadowMap {
        IDirect3DTexture9* texture = nullptr;
        IDirect3DSurface9* depth = nullptr;
        IDirect3DSurface9* color = nullptr;
        UINT size = 0;
        UINT height = 0;
    };

    struct CubeFace {
        Vector3 forward, right, up;
    };

    constexpr CubeFace kCubeFaces[] = {
        {{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}},  {{-1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}, {0.f, 0.f, 1.f}}, {{0.f, 1.f, 0.f}, {-1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}},
        {{0.f, -1.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}}, {{0.f, 0.f, 1.f}, {1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}},  {{0.f, 0.f, -1.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}},
    };

    struct FireSlot {
        Vector3 position;
        float radius = 0.f;
        bool used = false, valid = false, drawn = false;
        std::array<Matrix, std::size(kCubeFaces)> faces;
    };

    ShadowSettings settings;
    EnvironmentState environment;
    bool active = false;
    GW::Constants::MapID map_id = static_cast<GW::Constants::MapID>(0);
    Vector3 sun, focus;
    std::vector<Vector3> agents;

    std::unordered_map<IDirect3DPixelShader9*, IDirect3DPixelShader9*> unshadowed_terrain;

    ShadowMap world_map, character_map, sway_map, far_map;
    UINT requested_size = 0;
    IDirect3DPixelShader9* apply_shader = nullptr;
    bool failed = false;

    LightView world_view, character_view, sway_view, far_view;
    CameraBasis drawn_camera, frame_camera;
    bool drawn_camera_valid = false;
    uint32_t map_generation = 0, fire_map_generation = 0, far_generation = 0;
    bool far_valid = false, far_pending = false;
    bool world_valid = false, world_pending = false, character_fitted = false, character_valid = false, sway_valid = false;

    std::vector<PointLight> fire_lights;
    std::array<FireSlot, kFireSlots> fire_slots;
    ShadowMap fire_map, fire_actor_map;
    UINT fire_face = 0;
    int fire_building = -1;
    bool fire_active = false, fire_failed = false, fire_actors_drawn = false;

    template <typename T>
    void ReleaseObject(T*& object)
    {
        if (!object) return;
        object->Release();
        object = nullptr;
    }

    void ReleaseMap(ShadowMap& map)
    {
        ReleaseObject(map.color);
        ReleaseObject(map.depth);
        ReleaseObject(map.texture);
        map.size = map.height = 0;
    }

    int RegisterType(const DWORD token) { return static_cast<int>(((token >> 28) & 7) | ((token >> 8) & 0x18)); }

    bool IsDestination(const DWORD token, const int type, const DWORD number, const DWORD mask)
    {
        return RegisterType(token) == type && (token & 0x7ff) == number && ((token >> 16) & 0xf) == mask;
    }

    bool IsSource(const DWORD token, const int type, const DWORD number, const DWORD swizzle, const DWORD modifier)
    {
        return RegisterType(token) == type && (token & 0x7ff) == number && ((token >> 16) & 0xff) == swizzle && ((token >> 24) & 0xf) == modifier;
    }

    bool RemoveBakedShadow(std::vector<DWORD>* code)
    {
        constexpr DWORD kEnd = 0xffff, kComment = 0xfffe, kAdd = 2, kMad = 4, kDefine = 81;
        constexpr int kTemp = 0, kInput = 1, kConstant = 2, kTexture = 3;
        constexpr DWORD kAll = 0xe4, kW = 0xff, kNegate = 1, kComplement = 6, kSaturate = 1;
        auto& tokens = *code;
        if (tokens.empty() || (tokens[0] & 0xffff0000) != 0xffff0000 || (tokens[0] & 0xffff) >= 0x200) return false;
        auto c0_is_unit_w = false;
        size_t patched = 0, patches = 0;
        std::vector<DWORD> replacement;
        for (size_t i = 1; i < tokens.size();) {
            const auto opcode = tokens[i] & 0xffff;
            if (opcode == kEnd) break;
            if (opcode == kComment) {
                i += 1 + ((tokens[i] >> 16) & 0x7fff);
                continue;
            }
            size_t parameters = 0;
            while (i + 1 + parameters < tokens.size() && tokens[i + 1 + parameters] & 0x80000000) ++parameters;
            const auto* p = &tokens[i + 1];
            const auto saturated = parameters >= 1 && ((p[0] >> 20) & 0xf) == kSaturate;
            if (opcode == kDefine && parameters == 5 && RegisterType(p[0]) == kConstant && (p[0] & 0x7ff) == 0) {
                c0_is_unit_w = std::bit_cast<float>(p[1]) == 0.f && std::bit_cast<float>(p[2]) == 0.f && std::bit_cast<float>(p[3]) == 0.f && std::bit_cast<float>(p[4]) == 1.f;
            }
            if (opcode == kAdd && parameters == 3 && saturated && IsDestination(p[0], kTemp, 1, 0x8) && IsSource(p[1], kTexture, 3, kW, kNegate) &&
                IsSource(p[2], kConstant, 0, kW, 0)) {
                ++patches;
                patched = i;
                replacement = {tokens[i], p[0], p[2], p[2]};
            }
            if (opcode == kMad && parameters == 4 && saturated && IsDestination(p[0], kTemp, 1, 0xf) && IsSource(p[1], kTexture, 3, kW, kComplement) &&
                IsSource(p[2], kInput, 0, kAll, 0) && IsSource(p[3], kInput, 1, kAll, 0)) {
                ++patches;
                patched = i;
                replacement = {(tokens[i] & ~0xffffu) | kAdd, p[0], p[2], p[3]};
            }
            i += 1 + parameters;
        }
        if (patches != 1) return false;
        const auto length = (tokens[patched] & 0xffff) == kMad ? 5u : 4u;
        if (length == 4 && !c0_is_unit_w) return false;
        tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(patched), tokens.begin() + static_cast<std::ptrdiff_t>(patched + length));
        tokens.insert(tokens.begin() + static_cast<std::ptrdiff_t>(patched), replacement.begin(), replacement.end());
        return true;
    }

    bool CameraFromClip(const Matrix& clip, CameraBasis* camera)
    {
        const auto& m = clip.m;
        const auto axis = [&](const int row) { return Vector3{m[row * 4], m[row * 4 + 1], m[row * 4 + 2]}; };
        const auto x = axis(0), y = axis(1), w = axis(3);
        const auto determinant = Dot(x, Cross(y, w));
        const auto scale_x = std::sqrt(Dot(x, x)), scale_y = std::sqrt(Dot(y, y)), ahead_length = std::sqrt(Dot(w, w));
        if (std::abs(determinant) < 1e-9f || scale_x <= 0.f || scale_y <= 0.f || ahead_length <= 0.f) return false;
        const auto eye = (Cross(y, w) * -m[3] + Cross(w, x) * -m[7] + Cross(x, y) * -m[15]) * (1.f / determinant);
        camera->eye = eye;
        camera->right = ZUp(x * (1.f / scale_x));
        camera->up = ZUp(y * (1.f / scale_y));
        camera->ahead = ZUp(w * (1.f / ahead_length));
        camera->scale_x = scale_x / ahead_length;
        camera->scale_y = scale_y / ahead_length;
        return true;
    }

    LightView MakeLightView(const Vector3& center, const float half, const UINT size, const float depth = kLightDepth)
    {
        LightView view;
        view.depth = depth;
        view.sun = sun;
        view.forward = sun * -1.f;
        const Vector3 hint = std::abs(view.forward.z) > .99f ? Vector3{1.f, 0.f, 0.f} : Vector3{0.f, 0.f, 1.f};
        view.right = Normalize(Cross(view.forward, hint));
        view.up = Cross(view.right, view.forward);
        view.half = half;
        const auto texel = 2.f * half / static_cast<float>(size);
        const auto along_right = Dot(center, view.right), along_up = Dot(center, view.up);
        view.center = center + view.right * (std::round(along_right / texel) * texel - along_right) + view.up * (std::round(along_up / texel) * texel - along_up);
        const auto row = [&](const int index, const Vector3& axis, const float scale, const float offset) {
            view.game.m[index * 4 + 0] = axis.x * scale;
            view.game.m[index * 4 + 1] = axis.y * scale;
            view.game.m[index * 4 + 2] = -axis.z * scale;
            view.game.m[index * 4 + 3] = -Dot(axis, view.center) * scale + offset;
        };
        row(0, view.right, 1.f / half, 0.f);
        row(1, view.up, 1.f / half, 0.f);
        row(2, view.forward, .5f / depth, .5f);
        view.game.m[12] = view.game.m[13] = view.game.m[14] = 0.f;
        view.game.m[15] = 1.f;
        return view;
    }

    void FillEyeRows(LightView& view, const Vector3& eye)
    {
        const std::array<std::pair<Vector3, float>, 3> axes = {std::pair{view.right, 1.f / view.half}, std::pair{view.up, 1.f / view.half}, std::pair{view.forward, .5f / view.depth}};
        for (auto i = 0; i < 3; ++i) {
            const auto& [axis, scale] = axes[i];
            view.eye_rows[i * 4 + 0] = axis.x * scale;
            view.eye_rows[i * 4 + 1] = axis.y * scale;
            view.eye_rows[i * 4 + 2] = axis.z * scale;
            view.eye_rows[i * 4 + 3] = Dot(axis, eye - view.center) * scale + (i == 2 ? .5f : 0.f);
        }
    }

    IDirect3DSurface9* CreateColorTarget(IDirect3DDevice9* device, const UINT width, const UINT height)
    {
        IDirect3DSurface9* surface = nullptr;
        IDirect3D9* d3d = nullptr;
        D3DDEVICE_CREATION_PARAMETERS creation{};
        D3DDISPLAYMODE mode{};
        const auto null_supported = SUCCEEDED(device->GetDirect3D(&d3d)) && SUCCEEDED(device->GetCreationParameters(&creation)) && SUCCEEDED(device->GetDisplayMode(0, &mode)) &&
                                    SUCCEEDED(d3d->CheckDeviceFormat(creation.AdapterOrdinal, creation.DeviceType, mode.Format, D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE, kNullColor));
        ReleaseObject(d3d);
        if (null_supported && SUCCEEDED(device->CreateRenderTarget(width, height, kNullColor, D3DMULTISAMPLE_NONE, 0, FALSE, &surface, nullptr))) return surface;
        if (SUCCEEDED(device->CreateRenderTarget(width, height, D3DFMT_R5G6B5, D3DMULTISAMPLE_NONE, 0, FALSE, &surface, nullptr))) return surface;
        return nullptr;
    }

    bool CreateMap(IDirect3DDevice9* device, const UINT width, const UINT height, ShadowMap* map)
    {
        map->size = width;
        map->height = height;
        if (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_DEPTHSTENCIL, kReadableDepth, D3DPOOL_DEFAULT, &map->texture, nullptr)) || FAILED(map->texture->GetSurfaceLevel(0, &map->depth))) return false;
        map->color = CreateColorTarget(device, width, height);
        return map->color != nullptr;
    }

    UINT CharacterSize() { return character_map.size ? character_map.size : kCharacterSize; }

    bool EnsureResources(IDirect3DDevice9* device)
    {
        if (failed) return false;
        const auto wanted = settings.high_resolution ? 4096u : 2048u;
        if (apply_shader && requested_size == wanted) return true;
        ReleaseMap(world_map);
        ReleaseMap(character_map);
        ReleaseMap(sway_map);
        ReleaseMap(far_map);
        world_valid = far_valid = false;
        world_pending = true;
        requested_size = wanted;
        for (auto size = wanted; size >= 2048u; size /= 2) {
            if (CreateMap(device, size, size, &world_map)) break;
            ReleaseMap(world_map);
        }
        const auto created = world_map.size && CreateMap(device, world_map.size, world_map.size, &character_map) && CreateMap(device, kCharacterSize, kCharacterSize, &sway_map) &&
                             (apply_shader || SUCCEEDED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(sun_shadow_ps), &apply_shader)));
        if (created) {
            if (!CreateMap(device, world_map.size, world_map.size, &far_map)) ReleaseMap(far_map);
            return true;
        }
        SunShadows::ReleaseDeviceResources();
        failed = true;
        return false;
    }

    // The game streams geometry through dynamic buffers, so a caster can only be drawn while the game's own draw is current.
    class MapDraw {
    public:
        MapDraw(IDirect3DDevice9* device, const ShadowMap& map, const float bias)
            : device(device)
        {
            for (size_t i = 0; i < saved.size(); ++i) device->GetRenderState(kStates[i], &saved[i]);
            device->GetRenderTarget(0, &target);
            device->GetDepthStencilSurface(&depth);
            device->GetViewport(&viewport);
            device->GetScissorRect(&scissor);
            device->GetVertexShaderConstantF(0, game_clip.data(), 4);
            device->SetRenderTarget(0, map.color);
            device->SetDepthStencilSurface(map.depth);
            const DWORD values[] = {D3DZB_TRUE, TRUE, D3DCMP_LESSEQUAL, 0, D3DCULL_NONE, FALSE, FALSE, 0, std::bit_cast<DWORD>(1.5f), std::bit_cast<DWORD>(bias)};
            for (size_t i = 0; i < saved.size(); ++i) device->SetRenderState(kStates[i], values[i]);
            // Grass blends with a near-zero alpha reference; as a shadow that makes the whole card solid.
            device->GetRenderState(D3DRS_ALPHAREF, &game_alpha_ref);
            device->SetRenderState(D3DRS_ALPHAREF, std::max<DWORD>(game_alpha_ref & 0xff, 128));
        }

        ~MapDraw()
        {
            device->SetVertexShaderConstantF(0, game_clip.data(), 4);
            for (size_t i = 0; i < saved.size(); ++i) device->SetRenderState(kStates[i], saved[i]);
            device->SetRenderState(D3DRS_ALPHAREF, game_alpha_ref);
            device->SetRenderTarget(0, target);
            device->SetDepthStencilSurface(depth);
            device->SetViewport(&viewport);
            device->SetScissorRect(&scissor);
            ReleaseObject(target);
            ReleaseObject(depth);
        }

        MapDraw(const MapDraw&) = delete;
        MapDraw& operator=(const MapDraw&) = delete;

        void Use(const D3DVIEWPORT9& area) const { device->SetViewport(&area); }

        void Clear(const D3DVIEWPORT9& area) const
        {
            device->SetViewport(&area);
            device->Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1.f, 0);
        }

    private:
        static constexpr D3DRENDERSTATETYPE kStates[] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_COLORWRITEENABLE, D3DRS_CULLMODE, D3DRS_SCISSORTESTENABLE,
                                                         D3DRS_STENCILENABLE, D3DRS_CLIPPLANEENABLE, D3DRS_SLOPESCALEDEPTHBIAS, D3DRS_DEPTHBIAS};
        IDirect3DDevice9* device;
        std::array<DWORD, std::size(kStates)> saved{};
        DWORD game_alpha_ref = 0;
        IDirect3DSurface9 *target = nullptr, *depth = nullptr;
        D3DVIEWPORT9 viewport{};
        RECT scissor{};
        std::array<float, 16> game_clip{};
    };

    D3DVIEWPORT9 WholeMap(const ShadowMap& map) { return {0, 0, map.size, map.height, 0.f, 1.f}; }

    D3DVIEWPORT9 FireFace(const size_t slot, const size_t face)
    {
        return {static_cast<DWORD>(face % 3) * fire_face, static_cast<DWORD>(2 * slot + face / 3) * fire_face, fire_face, fire_face, 0.f, 1.f};
    }

    D3DVIEWPORT9 FireSlotArea(const size_t slot) { return {0, static_cast<DWORD>(2 * slot) * fire_face, 3 * fire_face, 2 * fire_face, 0.f, 1.f}; }

    void BuildFireFaces(FireSlot& slot)
    {
        const auto scale = slot.radius / (slot.radius - kFireNear);
        const auto offset = -kFireNear * scale;
        for (size_t f = 0; f < std::size(kCubeFaces); ++f) {
            const auto& [forward, right, up] = kCubeFaces[f];
            auto& m = slot.faces[f].m;
            const auto row = [&](const int index, const Vector3& axis, const float factor, const float add) {
                m[index * 4 + 0] = axis.x * factor;
                m[index * 4 + 1] = axis.y * factor;
                m[index * 4 + 2] = axis.z * factor;
                m[index * 4 + 3] = -Dot(axis, slot.position) * factor + add;
            };
            row(0, right, 1.f, 0.f);
            row(1, up, 1.f, 0.f);
            row(2, forward, scale, offset);
            row(3, forward, 1.f, 0.f);
        }
    }

    bool TouchesFace(const Vector3& offset, const float reach, const CubeFace& face)
    {
        const auto ahead = Dot(offset, face.forward);
        if (ahead < -reach) return false;
        const auto spread = ahead + reach * 1.415f;
        return std::abs(Dot(offset, face.right)) <= spread && std::abs(Dot(offset, face.up)) <= spread;
    }

    void ResetFireSlots()
    {
        for (auto& slot : fire_slots) {
            slot.used = slot.valid = slot.drawn = false;
        }
        fire_building = -1;
    }

    bool EnsureFireResources(IDirect3DDevice9* device)
    {
        if (fire_failed) return false;
        const auto face = settings.high_resolution ? 512u : 256u;
        if (fire_face == face) return true;
        ReleaseMap(fire_map);
        ReleaseMap(fire_actor_map);
        for (auto& slot : fire_slots) {
            slot.valid = slot.drawn = false;
        }
        fire_face = face;
        if (CreateMap(device, 3 * face, 2 * face * kFireSlots, &fire_map) && CreateMap(device, 3 * face, 2 * face * kFireSlots, &fire_actor_map)) return true;
        ReleaseMap(fire_map);
        ReleaseMap(fire_actor_map);
        fire_face = 0;
        fire_failed = true;
        return false;
    }

    void AssignFireSlots()
    {
        std::array<bool, kFireSlots> kept{};
        std::vector<const PointLight*> unplaced;
        for (const auto& light : fire_lights | std::views::take(kFireSlots)) {
            const auto found = std::ranges::find_if(fire_slots, [&](const FireSlot& slot) {
                const auto d = slot.position - light.position;
                return slot.used && slot.radius == light.radius && Dot(d, d) < kFireMatch * kFireMatch;
            });
            if (found == fire_slots.end()) unplaced.push_back(&light);
            else kept[static_cast<size_t>(found - fire_slots.begin())] = true;
        }
        for (size_t i = 0; i < kFireSlots; ++i) {
            if (!kept[i]) fire_slots[i].used = false;
        }
        for (const auto light : unplaced) {
            const auto free = std::ranges::find_if(fire_slots, [](const FireSlot& slot) { return !slot.used; });
            if (free == fire_slots.end()) break;
            free->position = light->position;
            free->radius = light->radius;
            free->used = true;
            free->valid = free->drawn = false;
            BuildFireFaces(*free);
        }
    }

    bool InCharacterView(const Vector3& game)
    {
        const auto offset = ZUp(game) - character_view.center;
        const auto reach = character_view.half + 160.f;
        return std::abs(Dot(offset, character_view.right)) <= reach && std::abs(Dot(offset, character_view.up)) <= reach;
    }

    void DrawPosedAgents(IDirect3DDevice9* device)
    {
        if (!settings.characters || !character_fitted || !MapModels::HasAgentPoses()) return;
        const MapDraw draw(device, character_map, .00008f);
        if (!character_valid) draw.Clear(WholeMap(character_map));
        draw.Use(WholeMap(character_map));
        CasterCache::DrawAgents(device, character_view.game.m, InCharacterView);
        character_valid = true;
    }

    bool InsideSway(const Vector3& center, const float radius)
    {
        if (!sway_map.size) return false;
        const auto offset = ZUp(center) - sway_view.center;
        const auto reach = sway_view.half - radius;
        return std::abs(Dot(offset, sway_view.right)) <= reach && std::abs(Dot(offset, sway_view.up)) <= reach;
    }

    void DrawSwayMap(IDirect3DDevice9* device)
    {
        sway_valid = false;
        if (!sway_map.size) return;
        const MapDraw draw(device, sway_map, .00008f);
        draw.Clear(WholeMap(sway_map));
        CasterCache::DrawAnimated(device, sway_view.game.m, InsideSway);
        sway_valid = true;
    }

    void RebuildSunMap(IDirect3DDevice9* device)
    {
        world_view = MakeLightView(focus, settings.distance, world_map.size);
        const MapDraw draw(device, world_map, .00008f);
        draw.Clear(WholeMap(world_map));
        sway_view = MakeLightView(focus, kSwayReach, sway_map.size);
        const auto& view = world_view;
        CasterCache::Draw(device, view.game.m, [&](const Vector3& center, const float radius) {
            const auto offset = ZUp(center) - view.center;
            const auto reach = view.half + radius;
            return std::abs(Dot(offset, view.right)) <= reach && std::abs(Dot(offset, view.up)) <= reach;
        }, kTerrainLift * .5f / kLightDepth, InsideSway);
        world_pending = false;
        world_valid = true;
    }

    void RebuildFarMap(IDirect3DDevice9* device)
    {
        far_view = MakeLightView(focus, kFarHalf, far_map.size, kFarDepth);
        const MapDraw draw(device, far_map, .00008f);
        draw.Clear(WholeMap(far_map));
        const auto& view = far_view;
        CasterCache::Draw(device, view.game.m, [&](const Vector3& center, const float radius) {
            const auto offset = ZUp(center) - view.center;
            const auto reach = view.half + radius;
            return std::abs(Dot(offset, view.right)) <= reach && std::abs(Dot(offset, view.up)) <= reach;
        }, kTerrainLift * .5f / kFarDepth);
        far_pending = false;
        far_valid = true;
    }

    bool FarNeedsBuild()
    {
        if (!far_valid || Dot(sun, far_view.sun) < .99998f) return true;
        const auto drift = focus - far_view.center;
        return std::hypot(drift.x, drift.y) > kFarHalf * .25f;
    }

    void BuildFireSlot(IDirect3DDevice9* device)
    {
        if (fire_building < 0 || fire_slots[fire_building].drawn) return;
        const auto s = static_cast<size_t>(fire_building);
        auto& slot = fire_slots[s];
        const MapDraw draw(device, fire_map, .0002f);
        draw.Clear(FireSlotArea(s));
        for (size_t f = 0; f < std::size(kCubeFaces); ++f) {
            draw.Use(FireFace(s, f));
            CasterCache::Draw(device, slot.faces[f].m, [&](const Vector3& center, const float radius) {
                const auto offset = center - slot.position;
                const auto distance = std::sqrt(Dot(offset, offset));
                return distance > kFireOwnReach && distance - radius < slot.radius && TouchesFace(offset, radius, kCubeFaces[f]);
            });
        }
        slot.drawn = true;
    }

    void DrawPosedFireActors(IDirect3DDevice9* device)
    {
        if (!MapModels::HasAgentPoses()) return;
        for (size_t s = 0; s < kFireSlots; ++s) {
            const auto& slot = fire_slots[s];
            if (!slot.used || !(slot.valid || static_cast<int>(s) == fire_building)) continue;
            // A fire shadow falls away from the fire, and past 80% of the radius the light is under 1% of its peak.
            const auto reach = slot.radius * .8f + kFireActorReach;
            const auto near_fire = [&](const Vector3& position) {
                const auto offset = position - slot.position;
                return Dot(offset, offset) <= reach * reach;
            };
            if (!MapModels::AnyPosedAgent(near_fire)) continue;
            const MapDraw draw(device, fire_actor_map, .0002f);
            if (!fire_actors_drawn) draw.Clear(WholeMap(fire_actor_map));
            fire_actors_drawn = true;
            for (size_t f = 0; f < std::size(kCubeFaces); ++f) {
                draw.Use(FireFace(s, f));
                CasterCache::DrawAgents(device, slot.faces[f].m, [&](const Vector3& position) {
                    return near_fire(position) && TouchesFace(position - slot.position, kFireActorReach, kCubeFaces[f]);
                });
            }
        }
    }

    void BindPoint(IDirect3DDevice9* device, const DWORD stage, IDirect3DTexture9* texture)
    {
        device->SetTexture(stage, texture);
        device->SetSamplerState(stage, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        device->SetSamplerState(stage, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        device->SetSamplerState(stage, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device->SetSamplerState(stage, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        device->SetSamplerState(stage, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        device->SetSamplerState(stage, D3DSAMP_SRGBTEXTURE, FALSE);
    }

    bool WorldNeedsBuild()
    {
        if (!world_valid || world_view.half != settings.distance) return true;
        if (Dot(sun, world_view.sun) < .99998f) return true;
        const auto drift = focus - world_view.center;
        return std::hypot(drift.x, drift.y) > settings.distance * .25f;
    }

    void FitCharacterView()
    {
        character_fitted = false;
        if (agents.empty()) return;
        const auto probe = MakeLightView(focus, 1.f, CharacterSize());
        auto low_x = FLT_MAX, low_y = FLT_MAX, high_x = -FLT_MAX, high_y = -FLT_MAX;
        for (const auto& agent : agents) {
            const auto offset = ZUp(agent) - focus;
            const auto x = Dot(offset, probe.right), y = Dot(offset, probe.up);
            low_x = std::min(low_x, x);
            high_x = std::max(high_x, x);
            low_y = std::min(low_y, y);
            high_y = std::max(high_y, y);
        }
        const auto half = std::ceil((std::max(high_x - low_x, high_y - low_y) * .5f + 220.f) / 64.f) * 64.f;
        const auto center = focus + probe.right * ((low_x + high_x) * .5f) + probe.up * ((low_y + high_y) * .5f);
        character_view = MakeLightView(center, std::max(half, 320.f), CharacterSize());
        character_fitted = true;
    }

    float ShadowStrength()
    {
        const auto daylight = environment.sun_gain;
        const auto moonlight = .55f * environment.moon_gain;
        const auto height = std::clamp((sun.z - .03f) / .17f, 0.f, 1.f);
        return settings.strength * std::max(daylight, moonlight) * height * height * (3.f - 2.f * height);
    }
} // namespace

namespace GwForever::SunShadows {
    void BeginFrame(const ShadowSettings& next, const EnvironmentState& next_environment, const CameraBasis* camera)
    {
        settings = next;
        environment = next_environment;
        if (map_id != environment.map_id) {
            map_id = environment.map_id;
            world_valid = far_valid = false;
                fire_lights.clear();
            ResetFireSlots();
        }
        CasterCache::BeginFrame(environment.map_id);
        MapModels::BeginFrame(environment.map_id);
        sun = {environment.light_direction.r, environment.light_direction.g, environment.light_direction.b};
        character_valid = character_fitted = fire_actors_drawn = false;
        active = settings.enabled && environment.active && camera && ShadowStrength() > .01f && sun.z > .03f;
        fire_active = settings.fire_shadows && environment.active && camera && !fire_lights.empty();
        if (!active && !fire_active) return;
        frame_camera = *camera;
        drawn_camera_valid = false;
        const auto game_camera = GW::CameraMgr::GetCamera();
        focus = game_camera ? ZUp({game_camera->look_at_target.x, game_camera->look_at_target.y, game_camera->look_at_target.z}) : ZUp(camera->eye);
        agents.clear();
        const auto agent_array = GW::Agents::GetAgentArray();
        if (agent_array) {
            for (const auto agent : *agent_array) {
                const auto living = agent ? agent->GetAsAgentLiving() : nullptr;
                if (!living) continue;
                const Vector3 position = {living->pos.x, living->pos.y, living->z};
                if (Dot(ZUp(position) - focus, ZUp(position) - focus) < kCharacterReach * kCharacterReach) agents.push_back(position);
            }
        }
        if (active) {
            world_pending = WorldNeedsBuild() || MapModels::GetGeneration() != map_generation;
            map_generation = MapModels::GetGeneration();
            far_pending = far_pending || FarNeedsBuild() || MapModels::GetGeneration() != far_generation;
            far_generation = MapModels::GetGeneration();
            FitCharacterView();
        }
        if (fire_active) {
            if (fire_map_generation != MapModels::GetGeneration()) {
                fire_map_generation = MapModels::GetGeneration();
                for (auto& slot : fire_slots) slot.valid = slot.drawn = false;
            }
            if (fire_building >= 0 && fire_slots[fire_building].drawn) fire_slots[fire_building].valid = true;
            AssignFireSlots();
            const auto pending = std::ranges::find_if(fire_slots, [](const FireSlot& slot) { return slot.used && !slot.valid; });
            fire_building = pending == fire_slots.end() ? -1 : static_cast<int>(pending - fire_slots.begin());
        }
    }

    void Observe(IDirect3DDevice9* device, const bool scene_depth)
    {
        if ((!active && !fire_active) || !scene_depth) return;
        // The camera struct runs a frame ahead of the draw while turning, so it only rules out the sky cameras far away
        // and the water reflection, which looks up where the scene looks down.
        if (Matrix drawn_clip; !drawn_camera_valid && MapModels::CurrentCameraClip(&drawn_clip.m) && CameraFromClip(drawn_clip, &drawn_camera)) {
            const auto offset = drawn_camera.eye - frame_camera.eye;
            if (Dot(offset, offset) < kSceneCameraReach * kSceneCameraReach && (drawn_camera.ahead.z > 0.f) == (frame_camera.ahead.z > 0.f)) {
                drawn_camera_valid = true;
            }
        }
        // The far map waits a frame when the near one is rebuilt, so the two full caster draws never land together.
        if (active && world_pending && EnsureResources(device)) RebuildSunMap(device);
        else if (active && far_pending && EnsureResources(device) && far_map.size) RebuildFarMap(device);
        if (fire_active && EnsureFireResources(device)) BuildFireSlot(device);
    }

    bool HidesNativeShadow(IDirect3DDevice9* device)
    {
        if (!active || !settings.replace_native || !settings.characters) return false;
        DWORD blends = FALSE, writes_depth = TRUE, source = 0, destination = 0, operation = 0;
        device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blends);
        device->GetRenderState(D3DRS_ZWRITEENABLE, &writes_depth);
        if (!blends || writes_depth) return false;
        device->GetRenderState(D3DRS_SRCBLEND, &source);
        device->GetRenderState(D3DRS_DESTBLEND, &destination);
        device->GetRenderState(D3DRS_BLENDOP, &operation);
        if (operation != D3DBLENDOP_ADD) return false;
        if (source == D3DBLEND_ZERO) return destination == D3DBLEND_SRCCOLOR || destination == D3DBLEND_INVSRCCOLOR;
        return source == D3DBLEND_DESTCOLOR && destination == D3DBLEND_ZERO;
    }

    IDirect3DPixelShader9* TerrainWithoutBakedShadow(IDirect3DDevice9* device, IDirect3DPixelShader9* shader)
    {
        if (!active || !settings.replace_native || !shader) return nullptr;
        const auto found = unshadowed_terrain.find(shader);
        if (found != unshadowed_terrain.end()) return found->second;
        IDirect3DPixelShader9* replacement = nullptr;
        UINT size = 0;
        if (SUCCEEDED(shader->GetFunction(nullptr, &size)) && size >= 8) {
            std::vector<DWORD> code(size / sizeof(DWORD));
            if (SUCCEEDED(shader->GetFunction(code.data(), &size)) && RemoveBakedShadow(&code)) device->CreatePixelShader(code.data(), &replacement);
        }
        shader->AddRef();
        unshadowed_terrain.emplace(shader, replacement);
        return replacement;
    }

    bool Apply(IDirect3DDevice9* device, const CameraBasis& camera, IDirect3DTexture9* depth, IDirect3DTexture9* water_depth, const UINT width, const UINT height, IDirect3DTexture9* coarse, IDirect3DSurface9* coarse_surface, const float depth_scale, const float depth_offset)
    {
        if (!active || !world_valid || !apply_shader) return false;
        DrawSwayMap(device);
        DrawPosedAgents(device);
        character_valid = character_valid && character_fitted;
        const auto eye = ZUp(camera.eye);
        FillEyeRows(world_view, eye);
        if (character_valid) FillEyeRows(character_view, eye);
        FillEyeRows(sway_view, eye);
        const auto world_texel = 1.f / static_cast<float>(world_map.size);
        const auto character_texel = 1.f / static_cast<float>(CharacterSize());
        std::array<float, 4 * 27> c = {
            1.f / width, 1.f / height, 1.f / camera.scale_x, 1.f / camera.scale_y,
            camera.right.x, camera.right.y, camera.right.z, 0.f,
            camera.up.x, camera.up.y, camera.up.z, 0.f,
            camera.ahead.x, camera.ahead.y, camera.ahead.z, 0.f,
            depth_scale, depth_offset, water_depth ? 1.f : 0.f, 1.f,
        };
        std::ranges::copy(world_view.eye_rows, c.begin() + 20);
        std::ranges::copy(character_view.eye_rows, c.begin() + 32);
        const std::array<float, 12> tail = {
            world_texel, character_texel, 2.f * settings.distance * world_texel, 2.f * character_view.half * character_texel,
            sun.x, sun.y, sun.z, .3f + .4f * settings.softness,
            ShadowStrength(), character_valid ? 1.f : 0.f, .5f / kLightDepth, .02f * settings.contact_hardening * (.5f + .5f * settings.softness),
        };
        std::ranges::copy(tail, c.begin() + 44);
        CasterCache::TerrainField field;
        const auto has_field = CasterCache::GetTerrainField(device, &field);
        std::ranges::copy(field.constants, c.begin() + 56);
        const std::array<float, 4> eye_row = {eye.x, eye.y, eye.z, has_field ? 1.f : 0.f};
        std::ranges::copy(eye_row, c.begin() + 64);
        const auto low_sun = std::max(environment.dawn, environment.dusk);
        const auto night = std::clamp(environment.night, 0.f, 1.f);
        const auto tint_at = [&](const float day, const float low, const float moon) { return 1.f - settings.shade_tint * (1.f - std::lerp(std::lerp(day, low, low_sun), moon, night)); };
        const std::array<float, 4> tint = {tint_at(.86f, .76f, .92f), tint_at(.93f, .86f, .95f), 1.f, 0.f};
        std::ranges::copy(tint, c.begin() + 68);
        std::ranges::copy(sway_view.eye_rows, c.begin() + 72);
        const auto sway_texel = 1.f / static_cast<float>(std::max(sway_map.size, 1u));
        const std::array<float, 4> sway_row = {sway_texel, 2.f * sway_view.half * sway_texel, sway_valid ? 1.f : 0.f, 0.f};
        std::ranges::copy(sway_row, c.begin() + 84);
        if (far_valid) FillEyeRows(far_view, eye);
        std::ranges::copy(far_view.eye_rows, c.begin() + 92);
        const auto far_texel = 1.f / static_cast<float>(std::max(far_map.size, 1u));
        const std::array<float, 4> far_row = {far_texel, 2.f * kFarHalf * far_texel, far_valid ? 1.f : 0.f, .5f / kFarDepth};
        std::ranges::copy(far_row, c.begin() + 104);
        BindPoint(device, 7, far_valid ? far_map.texture : world_map.texture);
        BindPoint(device, 5, sway_valid ? sway_map.texture : world_map.texture);
        BindPoint(device, 3, has_field ? field.texture : nullptr);
        c[18] = water_depth ? 1.f : 0.f;
        BindPoint(device, 4, water_depth);
        BindPoint(device, 0, depth);
        BindPoint(device, 1, world_map.texture);
        BindPoint(device, 2, character_valid ? character_map.texture : world_map.texture);
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetPixelShader(apply_shader);
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        const auto draw = [&](const UINT step) {
            struct Vertex {
                float x, y, z, rhw, u, v;
            };
            c[19] = static_cast<float>(step);
            device->SetPixelShaderConstantF(0, c.data(), static_cast<UINT>(c.size() / 4));
            const auto right = static_cast<float>((width + step - 1) / step) - .5f, bottom = static_cast<float>((height + step - 1) / step) - .5f;
            const Vertex quad[] = {{-.5f, -.5f, 0.f, 1.f, 0.f, 0.f}, {right, -.5f, 0.f, 1.f, 1.f, 0.f}, {-.5f, bottom, 0.f, 1.f, 0.f, 1.f}, {right, bottom, 0.f, 1.f, 1.f, 1.f}};
            device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex));
        };
        IDirect3DSurface9* target = nullptr;
        if (coarse && coarse_surface && SUCCEEDED(device->GetRenderTarget(0, &target))) {
            device->SetRenderTarget(0, coarse_surface);
            draw(2);
            device->SetRenderTarget(0, target);
            target->Release();
            D3DSURFACE_DESC desc{};
            coarse_surface->GetDesc(&desc);
            BindPoint(device, 6, coarse);
            const std::array<float, 3> coarse_row = {1.f / static_cast<float>(desc.Width), 1.f / static_cast<float>(desc.Height), 1.f};
            std::ranges::copy(coarse_row, c.begin() + 88);
        }
        draw(1);
        for (auto stage = 1u; stage < 8; ++stage) device->SetTexture(stage, nullptr);
        return true;
    }

    void PrepareFireShadows(IDirect3DDevice9* device, const PointLight* lights, const size_t count)
    {
        fire_lights.assign(lights, lights + count);
        if (!fire_active || !fire_face) return;
        DrawPosedFireActors(device);
        BindPoint(device, 1, fire_map.texture);
        BindPoint(device, 2, fire_actors_drawn ? fire_actor_map.texture : fire_map.texture);
    }

    bool FireShadowFor(const CameraBasis& camera, const Vector3& position, std::array<float, 12>* constants)
    {
        if (!fire_active || !fire_face) return false;
        for (size_t s = 0; s < kFireSlots; ++s) {
            const auto& slot = fire_slots[s];
            const auto d = slot.position - position;
            if (!slot.valid || Dot(d, d) >= kFireMatch * kFireMatch) continue;
            const auto face = static_cast<float>(fire_face);
            const auto scale = slot.radius / (slot.radius - kFireNear);
            const auto center = ZUp(slot.position - camera.eye);
            *constants = {
                1.f, 2.f * static_cast<float>(s), face, fire_actors_drawn ? 1.f : 0.f,
                scale, -kFireNear * scale, 1.f / (3.f * face), 1.f / (2.f * kFireSlots * face),
                center.x, center.y, center.z, 0.f,
            };
            return true;
        }
        return false;
    }

    void ReleaseDeviceResources()
    {
        ReleaseMap(world_map);
        ReleaseMap(character_map);
        ReleaseMap(sway_map);
        ReleaseMap(far_map);
        ReleaseMap(fire_map);
        ReleaseMap(fire_actor_map);
        fire_face = 0;
        ResetFireSlots();
        CasterCache::ReleaseDeviceResources();
        MapModels::ReleaseDeviceResources();
        ReleaseObject(apply_shader);
        requested_size = 0;
        world_valid = character_valid = far_valid = false;
    }

    void Release()
    {
        ReleaseDeviceResources();
        for (auto& [shader, replacement] : unshadowed_terrain) {
            shader->Release();
            ReleaseObject(replacement);
        }
        unshadowed_terrain.clear();
        CasterCache::Release();
        MapModels::Release();
        failed = fire_failed = false;
        active = fire_active = false;
        fire_lights.clear();
    }

    bool IsActive() { return active && !failed; }
    bool GetDrawnCamera(CameraBasis* camera)
    {
        if (!drawn_camera_valid) return false;
        *camera = drawn_camera;
        return true;
    }

    size_t GetFireShadowCount() { return static_cast<size_t>(std::ranges::count_if(fire_slots, &FireSlot::valid)); }
} // namespace GwForever::SunShadows
