#pragma once

#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <Windows/EnvironmentAndLighting/Maths.h>

namespace EnvironmentAndLighting {

    struct Vector3 {
        float x = 0.f, y = 0.f, z = 0.f;
    };

    inline Vector3 operator+(const Vector3& a, const Vector3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    inline Vector3 operator-(const Vector3& a, const Vector3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    inline Vector3 operator*(const Vector3& v, const float s) { return {v.x * s, v.y * s, v.z * s}; }
    inline float Dot(const Vector3& a, const Vector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    inline Vector3 Cross(const Vector3& a, const Vector3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
    inline Vector3 Normalize(const Vector3& v)
    {
        const auto length = std::sqrt(Dot(v, v));
        return length > 0.f ? v * (1.f / length) : Vector3{};
    }
    inline Vector3 ZUp(const Vector3& game) { return {game.x, game.y, -game.z}; }
    inline Float4 Pack(const Vector3& v, const float w = 0.f) { return {v.x, v.y, v.z, w}; }

    struct DrawBatch {
        D3DPRIMITIVETYPE type = D3DPT_TRIANGLELIST;
        INT base = 0;
        UINT first = 0;
        UINT vertices = 0;
        UINT primitives = 0;
        const void* user_vertices = nullptr;
        UINT user_stride = 0;
        UINT start_index = 0;
        bool indexed = false;
    };

    struct DrawSetup {
        DWORD blends = FALSE, source = 0, destination = 0, operation = 0, writes_depth = FALSE, alpha_test = FALSE, alpha_reference = 0, depth_bias = 0;

        static DrawSetup Read(IDirect3DDevice9* device)
        {
            DrawSetup state;
            device->GetRenderState(D3DRS_ALPHABLENDENABLE, &state.blends);
            device->GetRenderState(D3DRS_SRCBLEND, &state.source);
            device->GetRenderState(D3DRS_DESTBLEND, &state.destination);
            device->GetRenderState(D3DRS_BLENDOP, &state.operation);
            device->GetRenderState(D3DRS_ZWRITEENABLE, &state.writes_depth);
            device->GetRenderState(D3DRS_ALPHATESTENABLE, &state.alpha_test);
            device->GetRenderState(D3DRS_ALPHAREF, &state.alpha_reference);
            device->GetRenderState(D3DRS_DEPTHBIAS, &state.depth_bias);
            return state;
        }

        [[nodiscard]] bool Additive() const { return blends && destination == D3DBLEND_ONE; }
        [[nodiscard]] bool UsesTextureAlpha() const { return alpha_test || (blends && (source == D3DBLEND_SRCALPHA || source == D3DBLEND_SRCALPHASAT)); }
    };

    // The basis is Z-up; the eye stays in the game's Z-down coordinates.
    struct CameraBasis {
        Vector3 eye, right, up, ahead;
        float scale_x = 1.f, scale_y = 1.f;
    };

    // center is relative to the eye, z up; false only when the sphere is wholly behind the near plane or past a side of the view.
    inline bool SphereInView(const CameraBasis& camera, const Vector3& center, const float radius, const float z_near)
    {
        const auto w = Dot(center, camera.ahead);
        if (w + radius < z_near) return false;
        const auto outside = [&](const float a, const float scale) { return (std::abs(a) * scale - w) / std::sqrt(scale * scale + 1.f) > radius; };
        return !outside(Dot(center, camera.right), camera.scale_x) && !outside(Dot(center, camera.up), camera.scale_y);
    }

    // start is relative to the eye, z up. A sphere swept along sweep, so a caster out of sight keeps a shadow that reaches into it.
    inline bool SweptSphereInView(const CameraBasis& camera, const Vector3& start, const Vector3& sweep, const float radius, const float z_near)
    {
        const auto end = start + sweep;
        const auto start_w = Dot(start, camera.ahead), end_w = Dot(end, camera.ahead);
        if (std::max(start_w, end_w) + radius < z_near) return false;
        const std::pair<Vector3, float> sides[] = {{camera.right, camera.scale_x}, {camera.right * -1.f, camera.scale_x}, {camera.up, camera.scale_y}, {camera.up * -1.f, camera.scale_y}};
        return std::ranges::none_of(sides, [&](const auto& side) {
            const auto limit = radius * std::sqrt(side.second * side.second + 1.f);
            return Dot(start, side.first) * side.second - start_w > limit && Dot(end, side.first) * side.second - end_w > limit;
        });
    }

    inline bool ReadCamera(const UINT width, const UINT height, CameraBasis* out)
    {
        const auto camera = GW::CameraMgr::GetCamera();
        const auto fov = GW::Render::GetFieldOfView();
        if (!camera || fov <= 0.f || !width || !height) return false;
        const Vector3 eye = {camera->position.x, camera->position.y, camera->position.z};
        const Vector3 target = {camera->look_at_target.x, camera->look_at_target.y, camera->look_at_target.z};
        const auto ahead = Normalize(target - eye);
        const auto right = Normalize(Cross({0.f, 0.f, -1.f}, ahead));
        if (Dot(right, right) <= 0.f) return false;
        out->eye = eye;
        out->ahead = ZUp(ahead);
        out->right = ZUp(right);
        out->up = ZUp(Cross(ahead, right));
        out->scale_y = 1.f / std::tan(fov * .5f);
        out->scale_x = out->scale_y * static_cast<float>(height) / static_cast<float>(width);
        return true;
    }

    inline std::array<float, 16> PerspectiveClip(const Vector3& eye, const Vector3& right, const Vector3& up, const Vector3& forward, const float spread, const float near_plane, const float far_plane)
    {
        const auto scale = far_plane / (far_plane - near_plane);
        std::array<float, 16> clip{};
        const auto row = [&](const int index, const Vector3& axis, const float factor, const float add) {
            clip[index * 4 + 0] = axis.x * factor;
            clip[index * 4 + 1] = axis.y * factor;
            clip[index * 4 + 2] = axis.z * factor;
            clip[index * 4 + 3] = -Dot(axis, eye) * factor + add;
        };
        row(0, right, spread, 0.f);
        row(1, up, spread, 0.f);
        row(2, forward, scale, -near_plane * scale);
        row(3, forward, 1.f, 0.f);
        return clip;
    }

    inline Vector3 FromClip(const CameraBasis& camera, const float x, const float y, const float w)
    {
        return camera.eye + ZUp(camera.right * (x / camera.scale_x) + camera.up * (y / camera.scale_y) + camera.ahead * w);
    }
} // namespace EnvironmentAndLighting
