#pragma once

#include <memory>

using GwTexture = std::shared_ptr<IDirect3DTexture9*>;

inline GwTexture UnownedTexture(IDirect3DTexture9** slot) { return {GwTexture(), slot}; }
