#include "stdafx.h"

#include "AudioSettings.h"
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>
#include <GWCA/GameEntities/Pathing.h>

#include <GWCA/Managers/MemoryMgr.h>

#include <ImGuiAddons.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include <Defines.h>
#include <Utils/GuiUtils.h>
#include <Timer.h>

#include <Utils/ArenaNetFileParser.h>

namespace {

    std::vector<std::wstring> blocked_sounds;
    std::vector<std::wstring> logged_sounds;
    std::vector<std::wstring> logged_music;
    std::map<std::wstring, std::string> saved_sounds;
    bool log_sounds = false;

    std::map<GW::HookEntry*, PlaySoundCallback> play_sound_callbacks;
    std::map<GW::HookEntry*, PlaySoundCallback> play_music_callbacks;
    std::unordered_set<GW::RecObject*> active_sound_handles;

    std::map<std::wstring, clock_t> blocked_sounds_until;

    void* preview_handle = nullptr;

struct MusicData {
        uint32_t h0000[10];
        GW::Array<wchar_t*> music_files;
        wchar_t* base_directory;
        // ...
    };
    static_assert(sizeof(MusicData) == 0x3C, "MusicData size mismatch");

    struct SoundScriptContext {
        uint32_t h0000;
        uint32_t h0004;
        MusicData* music_data_ptr;
        uint32_t flags;
        uint32_t h0010[10];
        void* h0038;
        uint32_t h003C[18];
        GW::Array<GW::RecObject*> handle_array;
        uint32_t h0094[4];
        int32_t state;
        // ...
    };
    static_assert(sizeof(SoundScriptContext) == 0xA8, "SoundScriptContext size mismatch");

    static_assert(sizeof(SoundProps) == 0x78);
    using PlaySound_pt = GW::RecObject*(__cdecl*)(const wchar_t* filename, SoundProps* props);
    PlaySound_pt PlaySound_Func = nullptr, PlaySound_Ret = nullptr;

    using StopSound_pt = void(__cdecl*)(GW::RecObject* sound, uint32_t flags);
    StopSound_pt StopSound_Func = nullptr;

    using CloseHandle_pt = void(__cdecl*)(GW::RecObject* handle);
    CloseHandle_pt CloseHandle_Func = nullptr, CloseHandle_Ret = nullptr;

    using PlayMusicFromSoundScript_pt = void(__cdecl*)(SoundScriptContext* sound_script, uint32_t flags1, uint32_t flags2, uint32_t flags3, uint32_t music_idx);
    PlayMusicFromSoundScript_pt PlayMusicFromSoundScript_Func = 0, PlayMusicFromSoundScript_Ret = 0;


    SoundScriptContext* current_sound_script_context = 0;
    void OnPlayMusicFromSoundScript(SoundScriptContext* sound_script, uint32_t flags1, uint32_t flags2, uint32_t flags3, uint32_t music_idx) {
        GW::Hook::EnterHook();
        current_sound_script_context = sound_script;
        if (sound_script && sound_script->music_data_ptr && music_idx < sound_script->music_data_ptr->music_files.size()) {
            const auto filename = sound_script->music_data_ptr->music_files[music_idx];
            if (std::ranges::find(logged_music, filename) == logged_music.end()) {
                logged_music.push_back(filename);
            }
            if (std::ranges::find(blocked_sounds, filename) != blocked_sounds.end()) {
                GW::Hook::LeaveHook();
                return;
            }
        }
        PlayMusicFromSoundScript_Ret(sound_script, flags1, flags2, flags3, music_idx);
        GW::Hook::LeaveHook();
    }

    bool force_play_sound = false;

    template <typename CallbackMap>
    GW::RecObject* PlayAudioInternal(wchar_t* filename, SoundProps* props, CallbackMap& callbacks, PlaySound_pt ret_func)
    {
        GW::Hook::EnterHook();
        GW::RecObject* ret = nullptr;
        GW::HookStatus status;

        for (auto& [_, cb] : callbacks) {
            cb(&status, filename, props);
        }

        const bool listed = !force_play_sound && (std::ranges::find(blocked_sounds, filename) != blocked_sounds.end() || blocked_sounds_until.contains(filename));
        const bool silence = status.blocked || listed;
        if (!silence || StopSound_Func) {
            ret = ret_func(filename, props);
            if (silence && ret) {
                StopSound_Func(ret, 0);
            }
        }

        GW::Hook::LeaveHook();
        return ret;
    }

    GW::RecObject* OnPlaySound(wchar_t* filename, SoundProps* props)
    {
        auto handle = PlayAudioInternal(filename, props, play_sound_callbacks, PlaySound_Ret);
        if (handle && force_play_sound) active_sound_handles.insert(handle);
        if (log_sounds && std::ranges::find(logged_sounds, filename) == logged_sounds.end()) {
            logged_sounds.push_back(filename);
        }
        return handle;
    }

    void OnCloseHandle(GW::RecObject* handle)
    {
        GW::Hook::EnterHook();
        active_sound_handles.erase(handle);
        if (handle && handle->vtable) CloseHandle_Ret(handle);
        GW::Hook::LeaveHook();
    }

    void StopPreview()
    {
        if (preview_handle) AudioSettings::StopSound(preview_handle);
        preview_handle = nullptr;
    }
    void PlayPreview(const std::wstring& filename)
    {
        StopPreview();
        AudioSettings::PlaySound(filename.c_str(), nullptr, SoundFlags_None, &preview_handle);
    }

    GW::HookEntry OnUIMessage_HookEntry;
    void OnPostUIMessage(GW::HookStatus*, GW::UI::UIMessage, void*, void*) {
        log_sounds = false;
        logged_sounds.clear();
        current_sound_script_context = 0;
    }
} // namespace

SoundProps ::~SoundProps()
{
    if (h0030) GW::MemoryMgr::MemFree(h0030);
    if (h0048) GW::MemoryMgr::MemFree(h0048);
    if (h0060) GW::MemoryMgr::MemFree(h0060);
}

bool AudioSettings::PlayMusic(const wchar_t* filename, uint32_t flags)
{
    if (!(PlayMusicFromSoundScript_Func && filename && current_sound_script_context)) return false;
    GW::GameThread::Enqueue([cpy = std::wstring(filename), flags]() {
        const auto old_flags = current_sound_script_context->flags;
        current_sound_script_context->flags = flags;
        const auto old_filename = current_sound_script_context->music_data_ptr->music_files[1];
        current_sound_script_context->music_data_ptr->music_files[1] = (wchar_t*)cpy.data();
        PlayMusicFromSoundScript_Func(current_sound_script_context, 0, 0, 0, 1);
        current_sound_script_context->music_data_ptr->music_files[1] = old_filename;
        current_sound_script_context->flags = old_flags;
    });
    return true;
}
bool AudioSettings::PlaySoundFileId(const uint32_t file_id, const GW::Vec3f* position, uint32_t flags, void** handle_out) {
    wchar_t buf[3] = {0};
    if(file_id)
        ArenaNetFileParser::FileIdToFileHash(file_id, buf);
    return wcslen(buf) == 2 && PlaySound(buf, position, flags, handle_out);
}


bool AudioSettings::PlaySound(const wchar_t* filename, const GW::Vec3f* position, uint32_t flags, void** handle_out)
{
    if (!(PlaySound_Func && filename))
        return false;
    auto props = new SoundProps();
    if (position) {
        props->position = *position;
    }
    props->flags = flags;
    GW::GameThread::Enqueue([cpy = std::wstring(filename), props, handle_out]() {
        if (!PlaySound_Func) return;
        force_play_sound = true;
        const auto handle = PlaySound_Func(cpy.c_str(), props);
        if (handle_out)
            *handle_out = (void*)handle;
        delete props;
        force_play_sound = false;
        });
    return true;
}
bool AudioSettings::StopSound(void* handle)
{
    if (!(StopSound_Func && handle)) return false;
    GW::GameThread::Enqueue([handle] {
        if (!active_sound_handles.contains(static_cast<GW::RecObject*>(handle))) return;
        StopSound_Func((GW::RecObject*)handle, 0);
    });
    return true;
}

void AudioSettings::RegisterPlaySoundCallback(GW::HookEntry* hook_entry, PlaySoundCallback callback) {
    play_sound_callbacks[hook_entry] = callback;
}

void AudioSettings::RemovePlaySoundCallback(GW::HookEntry* hook_entry)
{
    const auto found = play_sound_callbacks.find(hook_entry);
    if (found != play_sound_callbacks.end()) {
        play_sound_callbacks.erase(found);
    }
}
void AudioSettings::BlockSoundForMs(const wchar_t* filename, clock_t ms) {
    blocked_sounds_until[filename] = TIMER_INIT() + ms;
}
void AudioSettings::CreateHooks()
{
    PlaySound_Func = (PlaySound_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindAssertion("SndMain.cpp","filename",0,0));
    SCAN_ASSERT(PlaySound_Func);
    if (PlaySound_Func) {
        GW::Hook::CreateHook((void**)&PlaySound_Func, OnPlaySound, reinterpret_cast<void**>(&PlaySound_Ret));
    }
    PlayMusicFromSoundScript_Func = (PlayMusicFromSoundScript_pt)GW::Scanner::ToFunctionStart(GW::Scanner::Find("\x8d\x77\x0c\x83\xe0\xf3", "xxxxxx", 0));
    SCAN_ASSERT(PlayMusicFromSoundScript_Func);
    if (PlayMusicFromSoundScript_Func) {
        GW::Hook::CreateHook((void**)&PlayMusicFromSoundScript_Func, OnPlayMusicFromSoundScript, reinterpret_cast<void**>(&PlayMusicFromSoundScript_Ret));
    }

    CloseHandle_Func = (CloseHandle_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindAssertion("Handle.cpp", "s_allocCount", 0xa7, 0));
    if (CloseHandle_Func) {
        GW::Hook::CreateHook((void**)&CloseHandle_Func, OnCloseHandle, reinterpret_cast<void**>(&CloseHandle_Ret));
    }
    StopSound_Func = (StopSound_pt)GW::Scanner::ToFunctionStart(GW::Scanner::FindAssertion("SndMain.cpp", "handle", 0x3d8, 0));

    SCAN_ASSERT(CloseHandle_Func);
    SCAN_ASSERT(StopSound_Func);
}

void AudioSettings::Initialize()
{
    ToolboxModule::Initialize();
    RegisterUIMessageCallback(&OnUIMessage_HookEntry, GW::UI::UIMessage::kMapChange, OnPostUIMessage, 0x8000);
    if (PlaySound_Func) GW::Hook::EnableHooks(PlaySound_Func);
    if (PlayMusicFromSoundScript_Func) GW::Hook::EnableHooks(PlayMusicFromSoundScript_Func);
    if (CloseHandle_Func) GW::Hook::EnableHooks(CloseHandle_Func);
}
void AudioSettings::Update(float) {
    for (auto& [sound, timer] : blocked_sounds_until) {
        if (timer < TIMER_INIT()) {
            blocked_sounds_until.erase(sound);
            break;
        }
    }
}
void AudioSettings::SignalTerminate()
{
    ToolboxModule::SignalTerminate();
    if (PlayMusicFromSoundScript_Func) {
        GW::Hook::RemoveHook(PlayMusicFromSoundScript_Func);
        PlayMusicFromSoundScript_Func = 0;
    }
    if (PlaySound_Func) {
        GW::Hook::RemoveHook(PlaySound_Func);
        PlaySound_Func = 0;
    }
    if (CloseHandle_Func) {
        GW::Hook::RemoveHook(CloseHandle_Func);
        PlaySound_Func = 0;
    }
    logged_sounds.clear();
    logged_music.clear();
    active_sound_handles.clear();
    GW::UI::RemoveUIMessageCallback(&OnUIMessage_HookEntry);
}
void AudioSettings::LoadSettings(SettingsDoc& doc, ToolboxIni* legacy)
{
    ToolboxModule::LoadSettings(doc, legacy);
    blocked_sounds.clear();
    std::vector<SettingWString> stored;
    if (doc.Get(Name(), "blocked_sounds", stored)) {
        for (auto& s : stored) {
            if (!s.value.empty())
                blocked_sounds.push_back(std::move(s.value));
        }
    }
    else if (legacy) {
        TNamesDepend keys{};
        if (legacy->GetAllKeys(Name(), keys)) {
            for (const auto& key : keys) {
                if (strncmp(key.pItem, "blocked_sounds", 14) != 0)
                    continue;
                std::wstring out;
                GuiUtils::IniToArray(legacy->GetValue(Name(), key.pItem, ""), out);
                if (!out.empty())
                    blocked_sounds.push_back(std::move(out));
            }
        }
    }
}
void AudioSettings::SaveSettings(SettingsDoc& doc)
{
    ToolboxModule::SaveSettings(doc);
    std::vector<SettingWString> stored;
    for (const auto& filename : blocked_sounds) {
        if (!filename.empty())
            stored.emplace_back(filename);
    }
    doc.Set(Name(), "blocked_sounds", stored);
}
void AudioSettings::DrawSettingsInternal() {

    auto log_sound = [](const std::wstring& filename, void (*play)(const std::wstring&)) {
        std::string buf;
        GuiUtils::ArrayToIni(filename, &buf);
        ImGui::PushID(buf.c_str());
        ImGui::TextUnformatted(buf.c_str());
        ImGui::SameLine(200.f * ImGui::FontScale());
        if (ImGui::Button("Play")) {
            play(filename);
        }
        const auto found = std::ranges::find(blocked_sounds, filename);
        ImGui::SameLine();
        if (found == blocked_sounds.end()) {
            if (ImGui::Button("Block")) {
                blocked_sounds.push_back(filename);
                ImGui::PopID();
                return true;
            }
        }
        else {
            if (ImGui::Button("Unblock")) {
                blocked_sounds.erase(found);
                ImGui::PopID();
                return true;
            }
        }
        ImGui::PopID();
        return false;
        };
    ImGui::Indent();
    if (preview_handle && ImGui::Button("Stop Preview")) {
        StopPreview();
    }
    const auto play_sound = [](const std::wstring& filename) { PlayPreview(filename); };
    const auto play_music = [](const std::wstring& filename) { PlayMusic(filename.c_str(), SoundFlags_MusicDefault); };
    if (ImGui::CollapsingHeader("Blocked In-Game Sounds")) {
        ImGui::PushID("blocked_sounds");
        for (const auto& filename : blocked_sounds) {
            if (log_sound(filename, play_sound))
                break;
        }
        ImGui::PopID();
    }
    log_sounds = ImGui::CollapsingHeader("In-Game Sound Log");
    if (log_sounds) {
        ImGui::PushID("sound_log");
        if(ImGui::Button("Clear Logged Sounds"))
            logged_sounds.clear();
        for (const auto& filename : logged_sounds) {
            log_sound(filename, play_sound);
        }
        ImGui::PopID();
    }
    else {
        logged_sounds.clear();
    }
    if (ImGui::CollapsingHeader("In-Game Music Log")) {
        ImGui::PushID("music_log");
        if (ImGui::Button("Clear Logged Music")) logged_music.clear();
        for (const auto& filename : logged_music) {
            log_sound(filename, play_music);
        }
        ImGui::PopID();
    }

    ImGui::Unindent();
}
