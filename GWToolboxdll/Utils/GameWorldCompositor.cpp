#include "stdafx.h"

#include <DirectXMath.h>

#include <GWCA/GameEntities/Camera.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include <Color.h>
#include <D3DContainers.h>
#include <ImGuiAddons.h>
#include <GWToolbox.h>
#include <Timer.h>
#include <Utils/GameWorldCompositor.h>

#include "Widgets/Minimap/Shaders/game_world_renderer_vs.h"
#include "Widgets/Minimap/Shaders/game_world_renderer_dotted_ps.h"

namespace {
    enum FrCacheEntryType : uint32_t {
        FRCACHE_GPU_RENDER = 0,
        FRCACHE_FRAME_CALLBACK = 1,
        FRCACHE_CLIENT_VIEWPORT = 2,
        FRCACHE_FRAME_VIEWPORT = 3,
    };
    struct FrCacheBufferEntry {
        FrCacheEntryType type;
        uint32_t index;
        uint32_t param;
    };

    struct FrameRenderContext {
        GW::Array<GW::UI::Frame*> render_frame_list;
        GW::Array<GW::UI::Frame*> frame_array;
        GW::Array<void*> cached_resource_ids;
        GW::Array<FrCacheBufferEntry> render_buffer;
    };
    static_assert(sizeof(FrameRenderContext) == 0x40);

    using FrCacheRenderFn = void(__cdecl*)(uint32_t, uint32_t);
    FrCacheRenderFn FrCacheRenderAll_Func = nullptr;
    FrCacheRenderFn FrCacheRenderAll_Ret = nullptr;
    FrameRenderContext* frame_render_context = nullptr;
    bool compositor_failed = false;
    bool compositor_hooked = false;
    bool drawn_this_frame = false;
    bool has_drawn = false;
    bool resources_failed = false;
    GraphicsLog graphics_log{"World compositor"};
#ifdef _DEBUG
    int dump_calls_remaining = 0;
#endif

    std::vector<std::pair<int, GameWorldCompositor::DrawCallback>> callbacks;
    int next_token = 1;

    IDirect3DVertexShader9* vshader = nullptr;
    IDirect3DPixelShader9* pshader = nullptr;
    IDirect3DVertexDeclaration9* vertex_declaration = nullptr;
    bool need_configure_pipeline = true;

    void RunCallbacks(IDirect3DDevice9* device)
    {
        if (!has_drawn) graphics_log.Add("Drawing in the world.");
        has_drawn = true;
        const bool profiling = GWToolbox::IsProfilingEnabled();
        const D3DStateGuard state_guard(device);
        for (auto& entry : callbacks) {
            if (!entry.second) continue;
            if (profiling) {
                const auto cb_timer = TIMER_INIT();
                entry.second(device);
                const auto cb_ms = TIMER_DIFF(cb_timer);
                if (cb_ms > 60) Log::Log("[hitch] compositor callback token=%d took %ld ms", entry.first, (long)cb_ms);
            }
            else {
                entry.second(device);
            }
        }
    }

    void __cdecl OnFrCacheRenderAll(uint32_t param_1, uint32_t param_2)
    {
        GW::Hook::EnterHook();
        IDirect3DDevice9* device = GW::Render::GetDevice();

#ifdef _DEBUG
        if (dump_calls_remaining > 0 && frame_render_context) {
            dump_calls_remaining--;
            auto& buf = frame_render_context->render_buffer;
            Log::Log("[frcache] call size=%u drawn_this_frame=%d", buf.size(), drawn_this_frame ? 1 : 0);
            for (uint32_t i = 0; i < buf.size(); i++) {
                const auto& e = buf[i];
                auto& frames = frame_render_context->frame_array;
                const GW::UI::Frame* f = (e.type != FRCACHE_GPU_RENDER && e.index < frames.size()) ? frames[e.index] : nullptr;
                Log::Log("[frcache]   i=%u type=%u index=%u param=0x%x frame_id=%d visible=%d",
                         i, (uint32_t)e.type, e.index, e.param, f ? (int)f->frame_id : -1, f && f->IsVisible() ? 1 : 0);
            }
        }
#endif

        if (callbacks.empty() || !frame_render_context || !device) {
            FrCacheRenderAll_Ret(param_1, param_2);
            GW::Hook::LeaveHook();
            return;
        }

        auto& buffer = frame_render_context->render_buffer;

        uint32_t boundary = 0;
        bool stream_restart = false;
        uint32_t stream_expect = 0;
        for (uint32_t i = 0; i < buffer.size(); i++) {
            const auto& e = buffer[i];
            if (e.type != FRCACHE_GPU_RENDER) continue;
            if (boundary == 0) boundary = i + 1;
            else if (e.index != stream_expect) {
                stream_restart = true;
                break;
            }
            stream_expect = e.index + e.param;
        }

        if (boundary == 0 || boundary >= buffer.size() || drawn_this_frame) {
            FrCacheRenderAll_Ret(param_1, param_2);
            GW::Hook::LeaveHook();
            return;
        }

        // Second dispatch present: keep GW's calls untouched (single call, single physics tick) and draw the
        // overlays on top of the HUD for just this frame.
        if (stream_restart) {
            FrCacheRenderAll_Ret(param_1, param_2);
            GW::Render::FlushCommandQueue();
            RunCallbacks(device);
            drawn_this_frame = true;
            GW::Hook::LeaveHook();
            return;
        }

        auto* const orig_buffer = buffer.m_buffer;
        const auto orig_size = buffer.m_size;

        buffer.m_buffer = orig_buffer;
        buffer.m_size = boundary;
        FrCacheRenderAll_Ret(param_1, param_2);

        buffer.m_buffer = orig_buffer;
        buffer.m_size = orig_size;
        GW::Render::FlushCommandQueue();
        RunCallbacks(device);
        drawn_this_frame = true;

        buffer.m_buffer = orig_buffer + boundary;
        buffer.m_size = orig_size - boundary;
        FrCacheRenderAll_Ret(param_1, param_2);

        buffer.m_buffer = orig_buffer;
        buffer.m_size = orig_size;

        GW::Hook::LeaveHook();
    }
    bool scan_attempted = false;
    bool Scan()
    {
        if (scan_attempted)
            return FrCacheRenderAll_Func != 0;
        scan_attempted = true;

        // FrCache_RenderAll asserts "frame" in FrCache.cpp at line 0x9e.
        auto address = GW::Scanner::ToFunctionStart(GW::Scanner::FindUseOfString("FrCache: ignored invalid client viewport rect (%0.6f,%0.6f,%0.6f,%0.6f)"), 0xfff);
        if (address)
            FrCacheRenderAll_Func = (FrCacheRenderFn)address;
        else
            graphics_log.Add("Failed: the game's frame renderer was not found.");
        address = address ? GW::Scanner::FindInRange("\xa1????\x83", "x????x", 1, address, address + 0x10) : 0;
        if (address && GW::Scanner::IsValidPtr(*(uintptr_t*)address)) {
            const FrameRenderContext probe{};
            const auto size_offset = reinterpret_cast<uintptr_t>(&probe.render_buffer.m_size) - reinterpret_cast<uintptr_t>(&probe);
            frame_render_context = reinterpret_cast<FrameRenderContext*>((*(uintptr_t*)address) - size_offset);
        }
        else if (FrCacheRenderAll_Func)
            graphics_log.Add("Failed: the game's render list was not found.");

        SCAN_ASSERT(FrCacheRenderAll_Func);
        SCAN_ASSERT(frame_render_context);
        if (!frame_render_context)
            FrCacheRenderAll_Func = 0;
        return FrCacheRenderAll_Func != 0;
    }

    bool EnsureHook()
    {
        if (compositor_hooked) return true;
        if (compositor_failed) return false;
        if (!Scan()) {
            compositor_failed = true;
            return false;
        }
        if (GW::Hook::CreateHook(reinterpret_cast<void**>(&FrCacheRenderAll_Func), OnFrCacheRenderAll, reinterpret_cast<void**>(&FrCacheRenderAll_Ret)) != 0) {
            graphics_log.Add("Failed: could not hook the game's frame renderer.");
            FrCacheRenderAll_Func = 0;
            compositor_failed = true;
            return false;
        }
        GW::Hook::EnableHooks(FrCacheRenderAll_Func);
        compositor_hooked = true;
        if (const auto device = GW::Render::GetDevice()) graphics_log.AddDeviceSummary(device, "Hook installed");
        return true;
    }

    void RemoveHook()
    {
        if (compositor_hooked && FrCacheRenderAll_Func) {
            GW::Hook::RemoveHook(FrCacheRenderAll_Func);
            compositor_hooked = false;
            has_drawn = false;
        }
    }

    bool ConfigureProgrammablePipeline(IDirect3DDevice9* device)
    {
        constexpr D3DVERTEXELEMENT9 decl[] = {
            {0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
            {0, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0},
            D3DDECL_END()};
        resources_failed = (!vertex_declaration && !graphics_log.Check(device->CreateVertexDeclaration(decl, &vertex_declaration), "the vertex layout")) ||
                           (!vshader && !graphics_log.Check(device->CreateVertexShader(reinterpret_cast<const DWORD*>(&game_world_renderer_vs), &vshader), "the vertex shader")) ||
                           (!pshader && !graphics_log.Check(device->CreatePixelShader(reinterpret_cast<const DWORD*>(&game_world_renderer_dotted_ps), &pshader), "the pixel shader"));
        if (resources_failed) return false;
        need_configure_pipeline = false;
        return true;
    }

    bool SetWorldTransform(IDirect3DDevice9* device)
    {
        constexpr auto vertex_shader_view_matrix_offset = 0u;
        constexpr auto vertex_shader_proj_matrix_offset = 4u;

        const auto cam = GW::CameraMgr::GetCamera();
        if (!cam) {
            return false;
        }

        DirectX::XMFLOAT4X4A mat_view{};
        const DirectX::XMFLOAT3 eye_pos = {cam->position.x, cam->position.y, cam->position.z};
        const DirectX::XMFLOAT3 player_pos = {cam->look_at_target.x, cam->look_at_target.y, cam->look_at_target.z};
        constexpr DirectX::XMFLOAT3 up = {0.0f, 0.0f, -1.0f};
        XMStoreFloat4x4A(
            &mat_view,
            XMMatrixTranspose(
                DirectX::XMMatrixLookAtLH(XMLoadFloat3(&eye_pos), XMLoadFloat3(&player_pos), XMLoadFloat3(&up))
            )
        );
        if (device->SetVertexShaderConstantF(vertex_shader_view_matrix_offset, reinterpret_cast<const float*>(&mat_view), 4) != D3D_OK) {
            return false;
        }

        DirectX::XMFLOAT4X4A mat_proj{};
        const auto fov = GW::Render::GetFieldOfView();
        const auto aspect_ratio = static_cast<float>(GW::Render::GetViewportWidth()) / static_cast<float>(GW::Render::GetViewportHeight());
        XMStoreFloat4x4A(
            &mat_proj,
            XMMatrixTranspose(
                DirectX::XMMatrixPerspectiveFovLH(fov, aspect_ratio, GameWorldCompositor::kZNear, GameWorldCompositor::kZFar)
            )
        );
        if (device->SetVertexShaderConstantF(vertex_shader_proj_matrix_offset, reinterpret_cast<const float*>(&mat_proj), 4) != D3D_OK) {
            return false;
        }
        return true;
    }
} // namespace

int GameWorldCompositor::RegisterDraw(DrawCallback callback)
{
    if (!callback) {
        return 0;
    }
    // Defer the actual hook install to BeginFrame (render time): scanning needs game memory ready.
    const int token = next_token++;
    callbacks.emplace_back(token, std::move(callback));
    return token;
}

void GameWorldCompositor::UnregisterDraw(const int token)
{
    if (token <= 0) {
        return;
    }
    std::erase_if(callbacks, [token](const auto& entry) { return entry.first == token; });
    if (callbacks.empty()) {
        RemoveHook();
    }
}

#ifdef _DEBUG
void GameWorldCompositor::RequestBufferDump()
{
    dump_calls_remaining = 50;
}
#endif

bool GameWorldCompositor::IsActive()
{
    return compositor_hooked && !compositor_failed;
}

bool GameWorldCompositor::HasFailed()
{
    return compositor_failed;
}

GraphicsLog& GameWorldCompositor::GetLog()
{
    return graphics_log;
}

void GameWorldCompositor::DrawStatus()
{
    const auto red = ImGui::ColorConvertU32ToFloat4(Colors::Red());
    if (compositor_failed)
        ImGui::TextColored(red, "In-world compositor failed to install.");
    else if (resources_failed)
        ImGui::TextColored(red, "In-world compositor can't draw: the graphics device refused its shaders.");
    else if (!compositor_hooked)
        ImGui::TextDisabled("In-world compositor: not installed yet.");
    else if (!has_drawn)
        ImGui::TextDisabled("In-world compositor: installed, waiting for the game to draw the world.");
    else if (graphics_log.HasErrors())
        ImGui::TextColored(red, "In-world compositor is running, but something could not be created. See the log.");
    else
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Colors::Green()), "In-world compositor active.");
    graphics_log.Draw("Compositor log");
}

void GameWorldCompositor::BeginFrame()
{
    if (!callbacks.empty()) {
        EnsureHook();
    }
    drawn_this_frame = false;
}

bool GameWorldCompositor::SetWorldViewProj(IDirect3DDevice9* device)
{
    return device && SetWorldTransform(device);
}

void GameWorldCompositor::SetWorldRenderStates(IDirect3DDevice9* device, const bool occlude)
{
    if (!device) {
        return;
    }
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    device->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE,
                           D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
    device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, TRUE); // MULTISAMPLEANTIALIAS doesn't smooth native D3DPT_LINELIST/LINESTRIP draws (navmesh, in-world path lines)
    device->SetRenderState(D3DRS_DEPTHBIAS, 0);
    device->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, 0);

    if (occlude) {
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    }
    else {
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    }
}

void GameWorldCompositor::SetDistanceFog(IDirect3DDevice9* device, const float max_distance, const float fog_factor)
{
    if (!device) {
        return;
    }
    const GW::Camera* cam = GW::CameraMgr::GetCamera();
    const float cur_pos_constant[4] = {cam ? cam->look_at_target.x : 0.f, cam ? cam->look_at_target.y : 0.f, cam ? cam->look_at_target.z : 0.f, 0.0f};
    device->SetPixelShaderConstantF(0, cur_pos_constant, 1);
    const float max_dist_constant[4] = {max_distance, 0.0f, 0.0f, 0.0f};
    device->SetPixelShaderConstantF(1, max_dist_constant, 1);
    const float fog_starts_at_constant[4] = {max_distance - max_distance * fog_factor, 0.0f, 0.0f, 0.0f};
    device->SetPixelShaderConstantF(2, fog_starts_at_constant, 1);
    const float eye_constant[4] = {cam ? cam->position.x : 0.f, cam ? cam->position.y : 0.f, cam ? cam->position.z : 0.f, 0.f};
    device->SetPixelShaderConstantF(3, eye_constant, 1);
    constexpr float min_line_off[4] = {};
    device->SetPixelShaderConstantF(4, min_line_off, 1);
    constexpr float dotted_off[4] = {};
    device->SetPixelShaderConstantF(5, dotted_off, 1);
}

bool GameWorldCompositor::SetupPipeline(IDirect3DDevice9* device, const bool occlude, const float max_distance, const float fog_factor)
{
    if (!device) {
        return false;
    }
    if (need_configure_pipeline && !ConfigureProgrammablePipeline(device)) {
        return false;
    }
    if (device->SetVertexShader(vshader) != D3D_OK
        || device->SetPixelShader(pshader) != D3D_OK
        || device->SetVertexDeclaration(vertex_declaration) != D3D_OK
        || !SetWorldTransform(device)) {
        return false;
    }
    SetWorldRenderStates(device, occlude);
    SetDistanceFog(device, max_distance, fog_factor);
    return true;
}

IDirect3DVertexShader9* GameWorldCompositor::VertexShader() { return vshader; }
IDirect3DPixelShader9* GameWorldCompositor::PixelShader() { return pshader; }
IDirect3DVertexDeclaration9* GameWorldCompositor::VertexDeclaration() { return vertex_declaration; }

void GameWorldCompositor::CreateHooks()
{
    Scan();
}

void GameWorldCompositor::Terminate()
{
    RemoveHook();
    callbacks.clear();
    if (vshader) {
        vshader->Release();
        vshader = nullptr;
    }
    if (pshader) {
        pshader->Release();
        pshader = nullptr;
    }
    if (vertex_declaration) {
        vertex_declaration->Release();
        vertex_declaration = nullptr;
    }
    need_configure_pipeline = true;
}
