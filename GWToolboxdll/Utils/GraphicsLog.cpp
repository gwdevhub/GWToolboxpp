#include "stdafx.h"

#include <ImGuiAddons.h>
#include <Logger.h>
#include <Utils/GraphicsLog.h>

namespace {
    constexpr size_t kMaxEntries = 40;
    constexpr auto kReadableDepthFormat = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));

    std::string Format(const char* format, va_list args)
    {
        char buffer[512];
        vsnprintf(buffer, sizeof(buffer), format, args);
        return buffer;
    }

    const char* ErrorName(const HRESULT result)
    {
        switch (result) {
            case D3DERR_OUTOFVIDEOMEMORY: return "out of video memory";
            case E_OUTOFMEMORY: return "out of memory";
            case D3DERR_INVALIDCALL: return "invalid call";
            case D3DERR_NOTAVAILABLE: return "not supported";
            case D3DERR_DEVICELOST: return "device lost";
            case D3DERR_DRIVERINTERNALERROR: return "driver error";
            default: return "unknown error";
        }
    }

    unsigned FreeAddressSpaceMb()
    {
        MEMORYSTATUSEX memory{sizeof(memory)};
        return GlobalMemoryStatusEx(&memory) ? static_cast<unsigned>(memory.ullAvailVirtual >> 20) : 0;
    }
} // namespace

void GraphicsLog::Append(const std::string& key, const std::string& message, const bool once)
{
    const auto lock = std::scoped_lock(entries_mutex);
    if (once ? std::ranges::contains(entries, key, &Entry::key) : !entries.empty() && entries.back().key == key) return;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char time[16];
    snprintf(time, sizeof(time), "%02u:%02u:%02u  ", now.wHour, now.wMinute, now.wSecond);
    entries.push_back({key, time + message});
    if (entries.size() > kMaxEntries) entries.pop_front();
    Log::Log("%s: %s", name, message.c_str());
}

void GraphicsLog::Add(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    const auto message = Format(format, args);
    va_end(args);
    Append(message, message, false);
}

bool GraphicsLog::Check(const HRESULT result, const char* format, ...)
{
    if (SUCCEEDED(result)) return true;
    va_list args;
    va_start(args, format);
    const auto what = Format(format, args);
    va_end(args);
    char code[64];
    snprintf(code, sizeof(code), ": 0x%08lX (%s)", static_cast<unsigned long>(result), ErrorName(result));
    const auto key = "Could not create " + what + code;
    has_errors = true;
    Append(key, key + ", " + std::to_string(FreeAddressSpaceMb()) + " MB address space free", true);
    return false;
}

void GraphicsLog::AddDeviceSummary(IDirect3DDevice9* device, const char* event)
{
    IDirect3D9* d3d = nullptr;
    D3DDEVICE_CREATION_PARAMETERS creation{};
    D3DADAPTER_IDENTIFIER9 adapter{};
    D3DCAPS9 caps{};
    D3DDISPLAYMODE mode{};
    D3DSURFACE_DESC screen{};
    IDirect3DSurface9* back_buffer = nullptr;
    if (SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back_buffer)) && back_buffer) {
        back_buffer->GetDesc(&screen);
        back_buffer->Release();
    }
    device->GetDeviceCaps(&caps);
    auto readable_depth = false;
    if (SUCCEEDED(device->GetDirect3D(&d3d))) {
        if (SUCCEEDED(device->GetCreationParameters(&creation)) && SUCCEEDED(device->GetDisplayMode(0, &mode))) {
            d3d->GetAdapterIdentifier(creation.AdapterOrdinal, 0, &adapter);
            readable_depth = SUCCEEDED(d3d->CheckDeviceFormat(creation.AdapterOrdinal, creation.DeviceType, mode.Format, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE, kReadableDepthFormat));
        }
        d3d->Release();
    }
    Add("%s. Toolbox %s, %s, driver %u.%u.%u.%u", event, GWTOOLBOXDLL_VERSION, adapter.Description,
        HIWORD(adapter.DriverVersion.HighPart), LOWORD(adapter.DriverVersion.HighPart), HIWORD(adapter.DriverVersion.LowPart), LOWORD(adapter.DriverVersion.LowPart));
    Add("Screen %ux%u, anti-aliasing %d, largest texture %lu, shader model %lu.%lu, readable depth %s, %u MB address space free", screen.Width, screen.Height, static_cast<int>(screen.MultiSampleType),
        caps.MaxTextureWidth, D3DSHADER_VERSION_MAJOR(caps.PixelShaderVersion), D3DSHADER_VERSION_MINOR(caps.PixelShaderVersion), readable_depth ? "yes" : "no", FreeAddressSpaceMb());
}

bool GraphicsLog::HasErrors() { return has_errors; }

std::string GraphicsLog::GetText()
{
    const auto lock = std::scoped_lock(entries_mutex);
    std::string text;
    for (const auto& entry : entries) {
        if (!text.empty()) text += '\n';
        text += entry.line;
    }
    return text;
}

void GraphicsLog::Draw(const char* title)
{
    ImGui::PushID(name);
    if (ImGui::CollapsingHeader(title)) {
        auto text = GetText();
        if (ImGui::Button("Copy log")) ImGui::SetClipboardText(text.c_str());
        ImGui::ShowHelp("If something isn't working, send this along when you ask for help.");
        ImGui::InputTextMultiline("##log", text.data(), text.size() + 1, ImVec2(-1.f, ImGui::GetTextLineHeight() * 7.f), ImGuiInputTextFlags_ReadOnly);
    }
    ImGui::PopID();
}
