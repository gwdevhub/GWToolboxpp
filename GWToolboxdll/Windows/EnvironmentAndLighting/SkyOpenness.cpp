#include "stdafx.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>

#include <Utils/TerrainDrape.h>
#include <Windows/EnvironmentAndLighting/CasterCache.h>
#include <Windows/EnvironmentAndLighting/D3DResources.h>
#include <Windows/EnvironmentAndLighting/SkyOpenness.h>
#include <Windows/Pathfinding/Pathing.h>

namespace {
    using namespace EnvironmentAndLighting;

    constexpr UINT kSize = 32;
    constexpr float kHeadHeight = 150.f;
    constexpr float kNear = 40.f;
    constexpr float kReach = 4000.f, kSurveyReach = 30000.f;
    constexpr float kHalfAngle = 45.f * std::numbers::pi_v<float> / 180.f;
    constexpr float kLightHalfAngle = 25.f * std::numbers::pi_v<float> / 180.f;
    constexpr uint64_t kIntervalMs = 250;
    constexpr size_t kSurveyPoints = 48;
    constexpr float kRoofedOpenness = .25f;
    constexpr float kShelteredLevel = .3f;
    constexpr float kShareSeconds = .7f, kDarkeningSeconds = 2.5f, kBrighteningSeconds = .6f;
    constexpr float kMinExposure = .3f, kMaxExposure = 2.5f;

    GW::Constants::MapID map_id = static_cast<GW::Constants::MapID>(0);
    bool active = false;
    RenderTexture target;
    IDirect3DSurface9* depth = nullptr;
    IDirect3DSurface9* readback = nullptr;
    IDirect3DQuery9* finished = nullptr;
    bool pending = false, copied = false, failed = false;
    enum class Probe { Sky, Light, Survey } probe = Probe::Sky;
    std::vector<Vector3> survey;
    size_t surveyed = 0;
    float survey_openness = 0.f;
    bool survey_built = false, roofed = false;
    uint64_t last_measure = 0;
    float openness = 1.f, light_openness = 1.f;
    bool measured = false, light_measured = false;
    uint64_t last_tick = 0;
    float share = 1.f, adapted_share = 1.f, exposure = 1.f, light_share = 1.f;

    float ShareOf(const float open) { return Saturate((open - .1f) / .5f); }

    bool EnsureResources(IDirect3DDevice9* device)
    {
        if (failed) return false;
        if (readback) return true;
        if (target.Create(device, kSize, kSize, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8) && SUCCEEDED(device->CreateDepthStencilSurface(kSize, kSize, D3DFMT_D16, D3DMULTISAMPLE_NONE, 0, TRUE, &depth, nullptr)) &&
            SUCCEEDED(device->CreateOffscreenPlainSurface(kSize, kSize, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &readback, nullptr)) && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_EVENT, &finished))) {
            return true;
        }
        SkyOpenness::ReleaseDeviceResources();
        failed = true;
        return false;
    }

    bool ReadBack()
    {
        if (finished->GetData(nullptr, 0, 0) != S_OK) return false;
        pending = false;
        D3DLOCKED_RECT lock{};
        if (!copied || FAILED(readback->LockRect(&lock, nullptr, D3DLOCK_READONLY))) return true;
        auto open = 0, inside = 0;
        for (UINT y = 0; y < kSize; ++y) {
            const auto row = static_cast<const uint32_t*>(static_cast<const void*>(static_cast<const uint8_t*>(lock.pBits) + y * lock.Pitch));
            for (UINT x = 0; x < kSize; ++x) {
                const auto u = (x + .5f) / kSize * 2.f - 1.f, v = (y + .5f) / kSize * 2.f - 1.f;
                if (u * u + v * v > 1.f) continue;
                ++inside;
                if (row[x] & 0x00ff0000) ++open;
            }
        }
        readback->UnlockRect();
        const auto seen = inside ? static_cast<float>(open) / static_cast<float>(inside) : 1.f;
        if (probe == Probe::Survey) {
            survey_openness += seen;
            if (++surveyed == survey.size()) roofed = survey_openness <= kRoofedOpenness * static_cast<float>(survey.size());
            return true;
        }
        if (probe == Probe::Light) {
            light_openness = seen;
            if (!light_measured) light_share = ShareOf(seen);
            light_measured = true;
            return true;
        }
        openness = seen;
        if (!measured) share = adapted_share = ShareOf(openness);
        measured = true;
        return true;
    }

    void Draw(IDirect3DDevice9* device, const Vector3& eye, const Vector3& forward, const float half_angle, const float reach = kReach)
    {
        constexpr std::pair<D3DRENDERSTATETYPE, DWORD> kStates[] = {{D3DRS_ZENABLE, D3DZB_FALSE}, {D3DRS_ZWRITEENABLE, FALSE}, {D3DRS_ZFUNC, D3DCMP_ALWAYS}, {D3DRS_COLORWRITEENABLE, 0xf}, {D3DRS_CULLMODE, D3DCULL_NONE}, {D3DRS_SCISSORTESTENABLE, FALSE},
                                                                    {D3DRS_STENCILENABLE, FALSE}, {D3DRS_CLIPPLANEENABLE, 0}, {D3DRS_ALPHABLENDENABLE, FALSE}, {D3DRS_SLOPESCALEDEPTHBIAS, 0}, {D3DRS_DEPTHBIAS, 0}};
        {
            DeviceState state(device);
            state.RenderTarget(target.surface);
            state.DepthStencil(depth);
            state.RenderStates(kStates);
            state.Viewport({0, 0, kSize, kSize, 0.f, 1.f});
            device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xffffffff, 1.f, 0);
            const Vector3 hint = std::abs(forward.z) > .99f ? Vector3{1.f, 0.f, 0.f} : Vector3{0.f, 0.f, 1.f};
            const auto right = Normalize(Cross(forward, hint));
            const auto clip = PerspectiveClip(eye, right, Cross(right, forward), forward, 1.f / std::tan(half_angle), kNear, reach);
            // Leaves are cut out of their cards; a canopy lets the night through, so only solid parts count as a roof.
            CasterCache::Draw(device, clip, [&](const Vector3& center, const float radius) {
                const auto offset = center - eye;
                return Dot(offset, forward) > -radius && Dot(offset, offset) < (reach + radius) * (reach + radius);
            }, 0.f, {}, 0, true);
        }
        // Copied now, behind the probe, so the read frames later waits for nothing; copying then would wait for the whole frame queued so far.
        copied = SUCCEEDED(device->GetRenderTargetData(target.surface, readback));
        finished->Issue(D3DISSUE_END);
        pending = true;
    }

    void BuildSurvey(const std::vector<GW::GamePos>& centers)
    {
        survey_built = true;
        const auto step = std::max<size_t>(1, centers.size() / kSurveyPoints);
        for (size_t i = 0; i < centers.size() && survey.size() < kSurveyPoints; i += step) {
            const auto& at = centers[i];
            if (const auto ground = TerrainDrape::QueryAltAt(at.x, at.y, at.zplane); ground != 0.f) survey.push_back({at.x, at.y, ground - kHeadHeight});
        }
    }
} // namespace

namespace EnvironmentAndLighting::SkyOpenness {
    void BeginFrame(const GW::Constants::MapID next_map, const bool wanted, const float outdoor_level, const bool adapt)
    {
        active = wanted;
        if (next_map != map_id) {
            map_id = next_map;
            openness = share = adapted_share = exposure = light_openness = light_share = 1.f;
            measured = light_measured = pending = false;
            survey.clear();
            surveyed = 0;
            survey_openness = 0.f;
            survey_built = roofed = false;
        }
        const auto now = GetTickCount64();
        const auto seconds = std::clamp(static_cast<float>(now - last_tick) / 1000.f, 0.f, .25f);
        last_tick = now;
        if (!active) return;
        if (light_measured) light_share += (ShareOf(light_openness) - light_share) * (1.f - std::exp(-seconds / kShareSeconds));
        if (!measured) return;
        share += (ShareOf(openness) - share) * (1.f - std::exp(-seconds / kShareSeconds));
        const auto level = [outdoor_level](const float open) { return std::lerp(kShelteredLevel, std::max(outdoor_level, .01f), open); };
        const auto darkening = level(share) < level(adapted_share);
        adapted_share += (share - adapted_share) * (1.f - std::exp(-seconds / (darkening ? kDarkeningSeconds : kBrighteningSeconds)));
        exposure = adapt ? std::clamp(level(share) / level(adapted_share), kMinExposure, kMaxExposure) : 1.f;
    }

    void Measure(IDirect3DDevice9* device, const Vector3& light)
    {
        if (!active || !EnsureResources(device)) return;
        if (pending && !ReadBack()) return;
        if (!survey_built && GW::Map::GetIsMapLoaded() && Pathing::IsReachabilityKnown()) {
            std::vector<GW::GamePos> centers;
            for (const auto& [trapezoid, plane, reachable] : Pathing::GetTrapezoidsWithReachability()) {
                if (!reachable) continue;
                const auto centre = Pathing::TrapezoidCentre(trapezoid);
                centers.emplace_back(centre.x, centre.y, plane);
            }
            BuildSurvey(centers);
        }
        // The map is surveyed a point a frame, from the ground of its walkable areas.
        if (surveyed < survey.size()) {
            probe = Probe::Survey;
            Draw(device, survey[surveyed], {0.f, 0.f, -1.f}, kHalfAngle, kSurveyReach);
            return;
        }
        const auto now = GetTickCount64();
        if (now - last_measure < kIntervalMs) return;
        const auto player = GW::Agents::GetControlledCharacter();
        if (!player) return;
        last_measure = now;
        const Vector3 eye = {player->pos.x, player->pos.y, player->z - kHeadHeight};
        // Alternate: the sky overhead sets the ambience, the way to the sun or moon decides the shadows.
        probe = probe != Probe::Light && light.z > .03f ? Probe::Light : Probe::Sky;
        if (probe == Probe::Light) Draw(device, eye, Normalize(Vector3{light.x, light.y, -light.z}), kLightHalfAngle);
        else Draw(device, eye, {0.f, 0.f, -1.f}, kHalfAngle);
    }

    float GetOpenness() { return openness; }

    float GetSkyShare() { return active ? share : 1.f; }

    float GetLightShare() { return active ? light_share : 1.f; }

    float GetExposure() { return active ? exposure : 1.f; }

    bool IsRoofed() { return active && roofed; }

    void ReleaseDeviceResources()
    {
        target.Release();
        ReleaseObject(depth);
        ReleaseObject(readback);
        ReleaseObject(finished);
        pending = false;
    }
} // namespace EnvironmentAndLighting::SkyOpenness
