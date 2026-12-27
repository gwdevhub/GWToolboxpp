#pragma once

#include <Windows/GwForever/Maths.h>

namespace GwForever::GameSky {
    void BeginFrame(GW::Constants::MapID map_id);
    // A blended layer of the game's sky is a canopy when its texture is dark where it covers; otherwise it is clouds.
    [[nodiscard]] bool ObserveSkyLayer(IDirect3DDevice9* device);
    [[nodiscard]] bool MapHasCanopy();
} // namespace GwForever::GameSky
