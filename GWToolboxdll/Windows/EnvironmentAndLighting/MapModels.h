#pragma once

#include <GWCA/Constants/Maps.h>

#include <Windows/EnvironmentAndLighting/Climate.h>
#include <Windows/EnvironmentAndLighting/View.h>

namespace EnvironmentAndLighting::MapModels {
    using CasterFilter = std::function<bool(const Vector3& center, float radius)>;

    void BeginFrame(GW::Constants::MapID map_id);
    // Builds every map caster at once, as a map load does; does nothing when the map's models are unchanged.
    void Load(IDirect3DDevice9* device);
    struct FlameSource {
        Vector3 position;
        float size = 0.f;
        uint64_t key = 0;
        // On a character's own body or equipment; spell effects are separate models and never count.
        bool carried = false;
        bool particle = false;
        // How far below the position the middle of the mesh's bounds lies.
        float to_middle = 0.f;
    };
    [[nodiscard]] bool CurrentFlame(FlameSource* out);
    [[nodiscard]] bool CurrentCameraClip(std::array<float, 16>* clip);
    [[nodiscard]] uint32_t GetGeneration();
    using AgentFilter = std::function<bool(const Vector3& position)>;

    struct Glow {
        Vector3 position;
        float size = 0.f;
        Rgb color;
        float strength = 0.f;
        bool fixed = false;
        uint64_t source = 0;
    };

    // Works out once per draw which map part, if any, the game is drawing.
    void BeginDraw(IDirect3DDevice9* device);
    [[nodiscard]] bool CurrentDrawIsMapPart();
    bool ObserveDraw(IDirect3DDevice9* device, const DrawSetup& state);
    struct EffectPart {
        uint32_t model = 0;
        uint32_t submodel = 0;
        uint32_t geoset = 0;
    };
    bool CurrentEffectPart(EffectPart* part);
    // Cloth such as capes and banners is simulated every frame and drawn through the particle command.
    // The game draws its sky dome and cloud layers through cameras thousands of units from the scene's.
    // A world marker is not lit: the click-to-move arrow in the game's target cursor layer, or a ground decal such as the target ring.
    [[nodiscard]] bool CurrentDrawIsMarker();
    [[nodiscard]] int CurrentDrawSortGroup();
    // Settled once per map part, from its texture file, and kept for its later draws.
    [[nodiscard]] bool CurrentDrawHasLamps(IDirect3DDevice9* device, IDirect3DPixelShader9* shader);
    [[nodiscard]] bool CurrentDrawIsSky(const Vector3& scene_eye);
    // The sky's sun sprite, which some maps have among the layers drawn with the sky.
    [[nodiscard]] bool CurrentDrawIsSkySun();
    [[nodiscard]] bool CurrentCloth(IDirect3DDevice9* device, const DrawSetup& state, const DrawBatch& batch, Vector3* center, bool* worn);
    bool ReadEffectPart(const EffectPart& part, uint32_t* color, Vector3* center, float* radius);
    void CollectGlows(const Vector3& eye, float reach, std::vector<Glow>* out);
    // The bulbs on lamp strings in reach, posed as the game draws them now; a bulb hidden for its blink is left out.
    void CollectLamps(const CameraBasis& camera, float reach, float z_near, std::vector<Glow>* out);
    [[nodiscard]] bool HasAgentPoses();
    bool AnyPosedAgent(IDirect3DDevice9* device, const AgentFilter& wanted);
    void DrawAgents(IDirect3DDevice9* device, const std::array<float, 16>& clip, const AgentFilter& wanted);
    [[nodiscard]] bool HasCasters();
    [[nodiscard]] bool HasAnimatedCasters();
    [[nodiscard]] size_t GetInstanceCount();
    void Draw(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted, const CasterFilter& animated_elsewhere, uint64_t light_source = 0, bool solid_only = false);
    void DrawAnimated(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted);
    void ReleaseDeviceResources();
    void Release();
} // namespace EnvironmentAndLighting::MapModels
