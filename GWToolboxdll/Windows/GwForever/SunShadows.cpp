#include "stdafx.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/CameraMgr.h>

#include <Windows/GwForever/CasterCache.h>
#include <Windows/GwForever/D3DResources.h>
#include <Windows/GwForever/MapModels.h>
#include <Windows/GwForever/SunShadows.h>

#include "Shaders/sun_shadow_ps.h"

namespace {
    using namespace GwForever;

    constexpr auto kNullColor = static_cast<D3DFORMAT>(MAKEFOURCC('N', 'U', 'L', 'L'));
    constexpr float kSceneCameraReach = 3000.f;
    constexpr UINT kCharacterSize = 2048;
    constexpr float kLightDepth = 4000.f;
    constexpr float kFarHalf = 10000.f;
    // Ten units a texel is finer than a screen pixel where the far map takes over, and every map's memory stalls Wine as it is created.
    constexpr UINT kFarSize = 2048;
    constexpr float kFarDepth = 14000.f;
    // Our terrain mesh is coarser than the game's and pokes above it in places; this keeps gentle ground from shadowing itself.
    constexpr float kTerrainLift = 16.f;
    constexpr float kSwayReach = 1024.f;
    constexpr size_t kLightSlots = 4;
    constexpr float kLightNear = 10.f, kLightActorReach = 160.f, kLightOwnReach = 48.f, kLightMatch = 24.f;
    // Each cloth piece switches render targets in the middle of the game's frame, so only the first few near the camera cast.
    constexpr uint32_t kMaxClothPerFrame = 16;
    // A fire's reach follows its smoothed flame size, which drifts a little every frame.
    constexpr float kLightRadiusMatch = .15f;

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

    struct ShadowMap : RenderTexture {
        IDirect3DSurface9* color = nullptr;
    };

    struct CubeFace {
        Vector3 forward, right, up;
    };

    constexpr CubeFace kCubeFaces[] = {
        {{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}},  {{-1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}, {0.f, 0.f, 1.f}}, {{0.f, 1.f, 0.f}, {-1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}},
        {{0.f, -1.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}}, {{0.f, 0.f, 1.f}, {1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}},  {{0.f, 0.f, -1.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}},
    };

    struct LightSlot {
        Vector3 position;
        float radius = 0.f;
        bool used = false, valid = false, drawn = false;
        std::array<Matrix, std::size(kCubeFaces)> faces;
        uint64_t source = 0;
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
    uint32_t map_generation = 0, light_map_generation = 0, far_generation = 0;
    bool far_valid = false, far_pending = false;
    bool world_valid = false, world_pending = false, character_fitted = false, character_valid = false, sway_valid = false;
    uint32_t cloth_drawn = 0;
    bool sway_cleared = false;

    std::vector<PointLight> shadow_lights;
    std::array<LightSlot, kLightSlots> light_slots;
    ShadowMap light_map, light_actor_map;
    UINT light_face = 0;
    int light_building = -1;
    bool light_active = false, light_failed = false, light_actors_drawn = false;

    void ReleaseMap(ShadowMap& map)
    {
        ReleaseObject(map.color);
        map.Release();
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
        const auto previous_width = map->width, previous_height = map->height;
        if (!map->Create(device, width, height, D3DUSAGE_DEPTHSTENCIL, kReadableDepthFormat)) return false;
        if (map->width != previous_width || map->height != previous_height) ReleaseObject(map->color);
        if (map->color) return true;
        map->color = CreateColorTarget(device, width, height);
        return map->color != nullptr;
    }

    UINT CharacterSize() { return character_map.width ? character_map.width : kCharacterSize; }

    bool EnsureResources(IDirect3DDevice9* device)
    {
        if (failed) return false;
        const auto wanted = settings.high_resolution ? 4096u : 2048u;
        if (apply_shader && requested_size == wanted) return true;
        if (requested_size != wanted) {
            ReleaseMap(world_map);
            ReleaseMap(character_map);
            ReleaseMap(sway_map);
            ReleaseMap(far_map);
            ReleaseObject(apply_shader);
            world_valid = far_valid = false;
            world_pending = true;
            requested_size = wanted;
        }
        for (auto size = world_map.width ? world_map.width : wanted; !world_map.color && size >= 2048u; size /= 2) {
            if (CreateMap(device, size, size, &world_map)) break;
            ReleaseMap(world_map);
        }
        auto created = world_map.color && CreateMap(device, kCharacterSize, kCharacterSize, &character_map) && CreateMap(device, kCharacterSize, kCharacterSize, &sway_map);
        if (created && !CreateMap(device, kFarSize, kFarSize, &far_map)) {
            ReleaseMap(far_map);
        }
        created = created && EnsurePixelShader(device, sun_shadow_ps, &apply_shader);
        if (created) return true;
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
            device->SetDepthStencilSurface(map.surface);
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

    D3DVIEWPORT9 WholeMap(const ShadowMap& map) { return {0, 0, map.width, map.height, 0.f, 1.f}; }

    // The first slot holds the light that matters most, at twice the resolution of the others.
    DWORD SlotFace(const size_t slot) { return slot ? light_face : 2 * light_face; }

    std::array<DWORD, 2> SlotOrigin(const size_t slot)
    {
        if (!slot) return {0, 0};
        return {static_cast<DWORD>((slot - 1) % 2) * 3 * light_face, static_cast<DWORD>(4 + (slot - 1) / 2 * 2) * light_face};
    }

    D3DVIEWPORT9 LightFace(const size_t slot, const size_t face)
    {
        const auto size = SlotFace(slot);
        const auto [x, y] = SlotOrigin(slot);
        return {x + static_cast<DWORD>(face % 3) * size, y + static_cast<DWORD>(face / 3) * size, size, size, 0.f, 1.f};
    }

    D3DVIEWPORT9 LightSlotArea(const size_t slot)
    {
        const auto [x, y] = SlotOrigin(slot);
        return {x, y, 3 * SlotFace(slot), 2 * SlotFace(slot), 0.f, 1.f};
    }

    void BuildLightFaces(LightSlot& slot)
    {
        const auto scale = slot.radius / (slot.radius - kLightNear);
        const auto offset = -kLightNear * scale;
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

    void ResetLightSlots()
    {
        for (auto& slot : light_slots) {
            slot.used = slot.valid = slot.drawn = false;
        }
        light_building = -1;
    }

    bool EnsureLightResources(IDirect3DDevice9* device)
    {
        if (light_failed) return false;
        const auto face = settings.high_resolution ? 512u : 256u;
        if (light_face == face) return true;
        light_face = 0;
        for (auto& slot : light_slots) {
            slot.valid = slot.drawn = false;
        }
        if (CreateMap(device, 6 * face, 8 * face, &light_map) && CreateMap(device, 6 * face, 8 * face, &light_actor_map)) {
            light_face = face;
            return true;
        }
        ReleaseMap(light_map);
        ReleaseMap(light_actor_map);
        light_face = 0;
        light_failed = true;
        return false;
    }

    void AssignLightSlots()
    {
        std::array<bool, kLightSlots> kept{};
        std::vector<const PointLight*> unplaced;
        const auto holds = [](const LightSlot& slot, const PointLight& light) {
            const auto d = slot.position - light.position;
            return slot.used && std::abs(slot.radius - light.radius) < slot.radius * kLightRadiusMatch && Dot(d, d) < kLightMatch * kLightMatch;
        };
        std::vector<const PointLight*> wanted;
        for (const auto& light : shadow_lights | std::views::filter(&PointLight::fixed) | std::views::take(kLightSlots)) wanted.push_back(&light);
        // The sharp first slot moves to the light that matters most, unless the one there is still a close second.
        const auto first_rank = static_cast<size_t>(std::ranges::find_if(wanted, [&](const PointLight* light) { return holds(light_slots[0], *light); }) - wanted.begin());
        if (!wanted.empty() && first_rank >= std::min<size_t>(2, wanted.size())) {
            for (auto& slot : light_slots) {
                if (&slot == &light_slots[0] || holds(slot, *wanted[0])) slot.used = false;
            }
        }
        for (const auto* wanted_light : wanted) {
            const auto& light = *wanted_light;
            const auto found = std::ranges::find_if(light_slots, [&](const LightSlot& slot) { return holds(slot, light); });
            if (found == light_slots.end()) unplaced.push_back(&light);
            else kept[static_cast<size_t>(found - light_slots.begin())] = true;
        }
        for (size_t i = 0; i < kLightSlots; ++i) {
            if (!kept[i]) light_slots[i].used = false;
        }
        for (const auto light : unplaced) {
            const auto free = std::ranges::find_if(light_slots, [](const LightSlot& slot) { return !slot.used; });
            if (free == light_slots.end()) break;
            free->position = light->position;
            free->radius = light->radius;
            free->source = light->source;
            free->used = true;
            free->valid = free->drawn = false;
            BuildLightFaces(*free);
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
        if (!sway_map.width) return false;
        const auto offset = ZUp(center) - sway_view.center;
        const auto reach = sway_view.half - radius;
        return std::abs(Dot(offset, sway_view.right)) <= reach && std::abs(Dot(offset, sway_view.up)) <= reach;
    }

    void DrawSwayMap(IDirect3DDevice9* device)
    {
        sway_valid = false;
        if (!sway_map.width) return;
        const MapDraw draw(device, sway_map, .00008f);
        if (!sway_cleared) draw.Clear(WholeMap(sway_map));
        draw.Use(WholeMap(sway_map));
        sway_cleared = false;
        CasterCache::DrawAnimated(device, sway_view.game.m, InsideSway);
        sway_valid = true;
    }

    void RebuildSunMap(IDirect3DDevice9* device)
    {
        world_view = MakeLightView(focus, settings.distance, world_map.width);
        const MapDraw draw(device, world_map, .00008f);
        draw.Clear(WholeMap(world_map));
        sway_view = MakeLightView(focus, kSwayReach, sway_map.width);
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
        far_view = MakeLightView(focus, kFarHalf, far_map.width, kFarDepth);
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

    void BuildLightSlot(IDirect3DDevice9* device)
    {
        if (light_building < 0 || light_slots[light_building].drawn) return;
        const auto s = static_cast<size_t>(light_building);
        auto& slot = light_slots[s];
        const MapDraw draw(device, light_map, .0002f);
        draw.Clear(LightSlotArea(s));
        for (size_t f = 0; f < std::size(kCubeFaces); ++f) {
            draw.Use(LightFace(s, f));
            CasterCache::Draw(device, slot.faces[f].m, [&](const Vector3& center, const float radius) {
                const auto offset = center - slot.position;
                const auto distance = std::sqrt(Dot(offset, offset));
                return distance > kLightOwnReach && distance - radius < slot.radius && TouchesFace(offset, radius, kCubeFaces[f]);
            }, 0.f, {}, slot.source);
        }
        slot.drawn = true;
    }

    void DrawPosedLightActors(IDirect3DDevice9* device)
    {
        if (!MapModels::HasAgentPoses()) return;
        for (size_t s = 0; s < kLightSlots; ++s) {
            const auto& slot = light_slots[s];
            if (!slot.used || !(slot.valid || static_cast<int>(s) == light_building)) continue;
            // A shadow falls away from its light, and past 80% of the radius the light is under 1% of its peak.
            const auto reach = slot.radius * .8f + kLightActorReach;
            const auto near_light = [&](const Vector3& position) {
                const auto offset = position - slot.position;
                return Dot(offset, offset) <= reach * reach;
            };
            if (!MapModels::AnyPosedAgent(near_light)) continue;
            const MapDraw draw(device, light_actor_map, .0002f);
            if (!light_actors_drawn) draw.Clear(WholeMap(light_actor_map));
            light_actors_drawn = true;
            for (size_t f = 0; f < std::size(kCubeFaces); ++f) {
                draw.Use(LightFace(s, f));
                CasterCache::DrawAgents(device, slot.faces[f].m, [&](const Vector3& position) {
                    return near_light(position) && TouchesFace(position - slot.position, kLightActorReach, kCubeFaces[f]);
                });
            }
        }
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
                shadow_lights.clear();
            ResetLightSlots();
        }
        CasterCache::BeginFrame(environment.map_id);
        MapModels::BeginFrame(environment.map_id);
        sun = {environment.light_direction.r, environment.light_direction.g, environment.light_direction.b};
        character_valid = character_fitted = light_actors_drawn = false;
        cloth_drawn = 0;
        sway_cleared = false;
        active = settings.enabled && environment.active && camera && ShadowStrength() > .01f && sun.z > .03f;
        light_active = settings.light_shadows && environment.active && camera && !shadow_lights.empty();
        // The sky and the finish take the drawn camera even while no shadow is cast.
        drawn_camera_valid = false;
        if (camera) frame_camera = *camera;
        if (!active && !light_active) return;
        const auto game_camera = GW::CameraMgr::GetCamera();
        focus = game_camera ? ZUp({game_camera->look_at_target.x, game_camera->look_at_target.y, game_camera->look_at_target.z}) : ZUp(camera->eye);
        agents.clear();
        const auto agent_array = GW::Agents::GetAgentArray();
        if (agent_array) {
            for (const auto agent : *agent_array) {
                const auto living = agent ? agent->GetAsAgentLiving() : nullptr;
                if (!living) continue;
                const Vector3 position = {living->pos.x, living->pos.y, living->z};
                if (Dot(ZUp(position) - focus, ZUp(position) - focus) < settings.character_distance * settings.character_distance) agents.push_back(position);
            }
        }
        if (active) {
            world_pending = WorldNeedsBuild() || MapModels::GetGeneration() != map_generation;
            map_generation = MapModels::GetGeneration();
            far_pending = far_pending || FarNeedsBuild() || MapModels::GetGeneration() != far_generation;
            far_generation = MapModels::GetGeneration();
            FitCharacterView();
        }
        if (light_active) {
            if (light_map_generation != MapModels::GetGeneration()) {
                light_map_generation = MapModels::GetGeneration();
                for (auto& slot : light_slots) slot.valid = slot.drawn = false;
            }
            if (light_building >= 0 && light_slots[light_building].drawn) light_slots[light_building].valid = true;
            AssignLightSlots();
            const auto pending = std::ranges::find_if(light_slots, [](const LightSlot& slot) { return slot.used && !slot.valid; });
            light_building = pending == light_slots.end() ? -1 : static_cast<int>(pending - light_slots.begin());
        }
    }

    void Observe(IDirect3DDevice9* device, const bool scene_depth)
    {
        if (!scene_depth) return;
        // The camera struct runs a frame ahead of the draw while turning, so it only rules out the sky cameras far away
        // and the water reflection, which looks up where the scene looks down.
        if (Matrix drawn_clip; !drawn_camera_valid && MapModels::CurrentCameraClip(&drawn_clip.m) && CameraFromClip(drawn_clip, &drawn_camera)) {
            const auto offset = drawn_camera.eye - frame_camera.eye;
            if (Dot(offset, offset) < kSceneCameraReach * kSceneCameraReach && (drawn_camera.ahead.z > 0.f) == (frame_camera.ahead.z > 0.f)) {
                drawn_camera_valid = true;
            }
        }
        if (!active && !light_active) return;
        // The far map waits a frame when the near one is rebuilt, so the two full caster draws never land together.
        if (active && world_pending && EnsureResources(device)) RebuildSunMap(device);
        else if (active && far_pending && EnsureResources(device) && far_map.width) RebuildFarMap(device);
        if (light_active && EnsureLightResources(device)) BuildLightSlot(device);
    }

    void DrawCloth(IDirect3DDevice9* device, const DrawBatch& batch, const Vector3& center, const bool worn)
    {
        if (!active || cloth_drawn >= kMaxClothPerFrame) return;
        if (worn) {
            if (!settings.characters || !character_fitted || !character_map.color || !InCharacterView(center)) return;
            ++cloth_drawn;
            const MapDraw draw(device, character_map, .00008f);
            if (!character_valid) draw.Clear(WholeMap(character_map));
            draw.Use(WholeMap(character_map));
            CasterCache::DrawCurrentCloth(device, character_view.game.m, batch);
            character_valid = true;
            return;
        }
        // Banners belong with the swaying props, at their resolution rather than the sharper character map's.
        if (!world_valid || !sway_map.color || !InsideSway(center, 0.f)) return;
        ++cloth_drawn;
        const MapDraw draw(device, sway_map, .00008f);
        if (!sway_cleared) draw.Clear(WholeMap(sway_map));
        draw.Use(WholeMap(sway_map));
        sway_cleared = true;
        CasterCache::DrawCurrentCloth(device, sway_view.game.m, batch);
    }

    bool HidesNativeShadow(const DrawSetup& state)
    {
        if (!active || !settings.replace_native || !settings.characters) return false;
        if (!state.blends || state.writes_depth || state.operation != D3DBLENDOP_ADD) return false;
        if (state.source == D3DBLEND_ZERO) return state.destination == D3DBLEND_SRCCOLOR || state.destination == D3DBLEND_INVSRCCOLOR;
        return state.source == D3DBLEND_DESTCOLOR && state.destination == D3DBLEND_ZERO;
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
        const auto world_texel = 1.f / static_cast<float>(world_map.width);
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
            sun.x, sun.y, sun.z, .3f,
            ShadowStrength(), character_valid ? 1.f : 0.f, .5f / kLightDepth, .01f * settings.contact_hardening,
        };
        std::ranges::copy(tail, c.begin() + 44);
        CasterCache::TerrainField field;
        const auto has_field = CasterCache::GetTerrainField(device, &field);
        std::ranges::copy(field.constants, c.begin() + 56);
        const std::array<float, 4> eye_row = {eye.x, eye.y, eye.z, has_field ? 1.f : 0.f};
        std::ranges::copy(eye_row, c.begin() + 64);
        std::ranges::copy(sway_view.eye_rows, c.begin() + 72);
        const auto sway_texel = 1.f / static_cast<float>(std::max(sway_map.width, 1u));
        const std::array<float, 4> sway_row = {sway_texel, 2.f * sway_view.half * sway_texel, sway_valid ? 1.f : 0.f, 0.f};
        std::ranges::copy(sway_row, c.begin() + 84);
        if (far_valid) FillEyeRows(far_view, eye);
        std::ranges::copy(far_view.eye_rows, c.begin() + 92);
        const auto far_texel = 1.f / static_cast<float>(std::max(far_map.width, 1u));
        const std::array<float, 4> far_row = {far_texel, 2.f * kFarHalf * far_texel, far_valid ? 1.f : 0.f, .5f / kFarDepth};
        std::ranges::copy(far_row, c.begin() + 104);
        BindTexture(device, 7, far_valid ? far_map.texture : world_map.texture, D3DTEXF_POINT);
        BindTexture(device, 5, sway_valid ? sway_map.texture : world_map.texture, D3DTEXF_POINT);
        BindTexture(device, 3, has_field ? field.texture : nullptr, D3DTEXF_POINT);
        c[18] = water_depth ? 1.f : 0.f;
        BindTexture(device, 4, water_depth, D3DTEXF_POINT);
        BindTexture(device, 0, depth, D3DTEXF_POINT);
        BindTexture(device, 1, world_map.texture, D3DTEXF_POINT);
        BindTexture(device, 2, character_valid ? character_map.texture : world_map.texture, D3DTEXF_POINT);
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
            DWORD color_writes = 0xf;
            device->GetRenderState(D3DRS_COLORWRITEENABLE, &color_writes);
            device->SetRenderTarget(0, coarse_surface);
            device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
            draw(2);
            device->SetRenderState(D3DRS_COLORWRITEENABLE, color_writes);
            device->SetRenderTarget(0, target);
            target->Release();
            D3DSURFACE_DESC desc{};
            coarse_surface->GetDesc(&desc);
            BindTexture(device, 6, coarse, D3DTEXF_POINT);
            const std::array<float, 3> coarse_row = {1.f / static_cast<float>(desc.Width), 1.f / static_cast<float>(desc.Height), 1.f};
            std::ranges::copy(coarse_row, c.begin() + 88);
        }
        draw(1);
        for (auto stage = 1u; stage < 8; ++stage) device->SetTexture(stage, nullptr);
        return true;
    }

    void PrepareLightShadows(IDirect3DDevice9* device, const PointLight* lights, const size_t count)
    {
        shadow_lights.assign(lights, lights + count);
        if (!light_active || !light_face) return;
        DrawPosedLightActors(device);
        BindTexture(device, 1, light_map.texture, D3DTEXF_POINT);
        BindTexture(device, 2, light_actors_drawn ? light_actor_map.texture : light_map.texture, D3DTEXF_POINT);
    }

    bool LightShadowFor(const CameraBasis& camera, const Vector3& position, std::array<float, 12>* constants)
    {
        if (!light_active || !light_face) return false;
        for (size_t s = 0; s < kLightSlots; ++s) {
            const auto& slot = light_slots[s];
            const auto d = slot.position - position;
            if (!slot.valid || Dot(d, d) >= kLightMatch * kLightMatch) continue;
            const auto face = static_cast<float>(SlotFace(s));
            const auto [x, y] = SlotOrigin(s);
            const auto base = static_cast<float>(light_face);
            const auto scale = slot.radius / (slot.radius - kLightNear);
            const auto center = ZUp(slot.position - camera.eye);
            *constants = {
                1.f, static_cast<float>(y), face, light_actors_drawn ? 1.f : 0.f,
                scale, -kLightNear * scale, 1.f / (6.f * base), 1.f / (8.f * base),
                center.x, center.y, center.z, static_cast<float>(x),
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
        ReleaseMap(light_map);
        ReleaseMap(light_actor_map);
        light_face = 0;
        ResetLightSlots();
        CasterCache::ReleaseDeviceResources();
        MapModels::ReleaseDeviceResources();
        ReleaseObject(apply_shader);
        requested_size = 0;
        world_valid = character_valid = far_valid = false;
    }

    bool Prepare(IDirect3DDevice9* device) { return (!active || EnsureResources(device)) && (!light_active || EnsureLightResources(device)); }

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
        failed = light_failed = false;
        active = light_active = false;
        shadow_lights.clear();
        map_id = static_cast<GW::Constants::MapID>(0);
    }

    bool IsActive() { return active && !failed; }

    Vector3 ShadeColor()
    {
        const auto low_sun = std::max(environment.dawn, environment.dusk);
        const auto night = std::clamp(environment.night, 0.f, 1.f);
        const auto tint_at = [&](const float day, const float low, const float moon) { return 1.f - settings.shade_tint * (1.f - std::lerp(std::lerp(day, low, low_sun), moon, night)); };
        return Vector3{tint_at(.86f, .76f, .92f), tint_at(.93f, .86f, .95f), 1.f} * (1.f - ShadowStrength());
    }
    bool GetDrawnCamera(CameraBasis* camera)
    {
        if (!drawn_camera_valid) return false;
        *camera = drawn_camera;
        return true;
    }

    size_t GetLightShadowCount() { return static_cast<size_t>(std::ranges::count_if(light_slots, &LightSlot::valid)); }
} // namespace GwForever::SunShadows
