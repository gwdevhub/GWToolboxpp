#pragma once

#include <GWCA/Constants/Maps.h>

#include <Windows/GwForever/Climate.h>
#include <Windows/GwForever/ExtendedMapContext.h>
#include <Windows/GwForever/View.h>

namespace GwForever::MapModels {
    using CasterFilter = std::function<bool(const Vector3& center, float radius)>;

    void BeginFrame(GW::Constants::MapID map_id);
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
    };

    bool ObserveDraw(IDirect3DDevice9* device, const DrawSetup& state);
    struct EffectPart {
        uint32_t model = 0;
        uint32_t submodel = 0;
        uint32_t geoset = 0;
    };
    bool CurrentEffectPart(IDirect3DDevice9* device, EffectPart* part);
    // Cloth such as capes and banners is simulated every frame and drawn through the particle command.
    // The sky dome and its cloud layers are models that belong to neither the map nor a character.
    [[nodiscard]] bool CurrentDrawIsUnowned();
    [[nodiscard]] bool CurrentCloth(IDirect3DDevice9* device, const DrawSetup& state, const DrawBatch& batch, Vector3* center, bool* worn);
    bool ReadEffectPart(const EffectPart& part, uint32_t* color, Vector3* center, float* radius);
    void CollectGlows(const Vector3& eye, float reach, std::vector<Glow>* out);
    [[nodiscard]] bool HasAgentPoses();
    bool AnyPosedAgent(const AgentFilter& wanted);
    void DrawAgents(IDirect3DDevice9* device, const std::array<float, 16>& clip, const AgentFilter& wanted);
    [[nodiscard]] bool HasCasters();
    [[nodiscard]] bool HasAnimatedCasters();
    [[nodiscard]] size_t GetInstanceCount();
    void Draw(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted, const CasterFilter& animated_elsewhere);
    void DrawAnimated(IDirect3DDevice9* device, const std::array<float, 16>& clip, const CasterFilter& wanted);
    void ReleaseDeviceResources();
    void Release();
} // namespace GwForever::MapModels
