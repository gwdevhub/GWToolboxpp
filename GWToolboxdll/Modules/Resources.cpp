#include "stdafx.h"

#include <DirectXTex.h>
#include <Utils/TryCatch.h>
#include <DDSTextureLoader/DDSTextureLoader9.h>
#include <WICTextureLoader/WICTextureLoader9.h>

#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Item.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/GameEntities/Hero.h>
#include <GWCA/GameEntities/Agent.h>

#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/AgentMgr.h>

#include <EmbeddedResource.h>
#include <GWToolbox.h>
#include <Logger.h>
#include <Path.h>
#include <RestClient.h>
#include <Str.h>

#include <GWCA/Constants/Constants.h>
#include <Modules/Resources.h>
#include <Modules/GameSettings.h>
#include <Modules/GwDatModule.h>
#include <Utils/GuiUtils.h>
#include <Utils/HttpCache.h>

#pragma warning(push) // Save current warning state
#pragma warning(disable : 4189) // local variable is initialized but not referenced
#include <include/nfd.h>
#include <nfd_common.c>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <nfd_win.cpp>
#pragma clang diagnostic pop
#pragma warning(pop)
#include <dxgiformat.h>

#include <Modules/GwDatModule.h>
#include <Constants/EncStrings.h>
#include <Utils/TextUtils.h>
#include <Timer.h>
#include <wincodec.h>

#include <d3d9.h>

#include <Modules/CodeOptimiserModule.h>



namespace {
    constexpr auto npos = std::string_view::npos;

    // marker[\s\S]*?<img[^>]+src=['"]([^"']+)([.](png|jpg)): the image path and extension from the first <img after marker.
    std::optional<std::pair<std::string, std::string>> ImageAfter(const std::string_view html, const std::string_view marker)
    {
        const auto marker_at = html.find(marker);
        if (marker_at == npos) return std::nullopt;
        for (auto img = html.find("<img", marker_at + marker.size()); img != npos; img = html.find("<img", img + 1)) {
            const auto tag_end = std::min(html.find('>', img + 4), html.size());
            for (auto src = html.rfind("src=", tag_end - 1); src != npos && src >= img + 5; src = src ? html.rfind("src=", src - 1) : npos) {
                if (src + 4 >= html.size() || (html[src + 4] != '"' && html[src + 4] != '\'')) continue;
                const auto value = src + 5;
                const auto value_run = html.substr(0, std::min(html.find_first_of("\"'", value), html.size()));
                auto dot = npos;
                for (const auto extension : {".png", ".jpg"}) {
                    if (const auto at = value_run.rfind(extension); at != npos && at > value && (dot == npos || at > dot)) dot = at;
                }
                if (dot != npos) return std::pair{std::string(html.substr(value, dot - value)), std::string(html.substr(dot, 4))};
            }
        }
        return std::nullopt;
    }

    // class="fullMedia"[\s\S]*?href=['"]([^"']+)
    std::optional<std::string> FullMediaUrl(const std::string_view html)
    {
        const auto marker_at = html.find(R"(class="fullMedia")");
        if (marker_at == npos) return std::nullopt;
        for (auto href = html.find("href=", marker_at); href != npos; href = html.find("href=", href + 1)) {
            if (href + 5 >= html.size() || (html[href + 5] != '"' && html[href + 5] != '\'')) continue;
            const auto value = href + 6;
            const auto value_end = std::min(html.find_first_of("\"'", value), html.size());
            if (value_end > value) return std::string(html.substr(value, value_end - value));
        }
        return std::nullopt;
    }
}

namespace {

    using GW::Constants::HeroID;
    using GW::Constants::Profession;

    constexpr std::array hero_professions = {
        std::pair{HeroID::Norgu, Profession::Mesmer},
        std::pair{HeroID::Goren, Profession::Warrior},
        std::pair{HeroID::Tahlkora, Profession::Monk},
        std::pair{HeroID::MasterOfWhispers, Profession::Necromancer},
        std::pair{HeroID::AcolyteJin, Profession::Ranger},
        std::pair{HeroID::Koss, Profession::Warrior},
        std::pair{HeroID::Dunkoro, Profession::Monk},
        std::pair{HeroID::AcolyteSousuke, Profession::Elementalist},
        std::pair{HeroID::Melonni, Profession::Dervish},
        std::pair{HeroID::ZhedShadowhoof, Profession::Elementalist},
        std::pair{HeroID::GeneralMorgahn, Profession::Paragon},
        std::pair{HeroID::MargridTheSly, Profession::Ranger},
        std::pair{HeroID::Zenmai, Profession::Assassin},
        std::pair{HeroID::Olias, Profession::Necromancer},
        std::pair{HeroID::MOX, Profession::Dervish},
        std::pair{HeroID::KeiranThackeray, Profession::Paragon},
        std::pair{HeroID::Jora, Profession::Warrior},
        std::pair{HeroID::PyreFierceshot, Profession::Ranger},
        std::pair{HeroID::Anton, Profession::Assassin},
        std::pair{HeroID::Livia, Profession::Necromancer},
        std::pair{HeroID::Hayda, Profession::Paragon},
        std::pair{HeroID::Kahmu, Profession::Dervish},
        std::pair{HeroID::Gwen, Profession::Mesmer},
        std::pair{HeroID::Xandra, Profession::Ritualist},
        std::pair{HeroID::Vekk, Profession::Elementalist},
        std::pair{HeroID::Ogden, Profession::Monk},
        std::pair{HeroID::Miku, Profession::Assassin},
        std::pair{HeroID::ZeiRi, Profession::Ritualist},
        std::pair{HeroID::Devona, Profession::Warrior},
        std::pair{HeroID::GhostOfAlthea, Profession::Mesmer}
    };

    DXGI_FORMAT ConvertD3D9FormatToDXGI(D3DFORMAT d3d9Format)
    {
        switch (d3d9Format) {
            case D3DFMT_A8R8G8B8:
                return DXGI_FORMAT_B8G8R8A8_UNORM;
            case D3DFMT_X8R8G8B8:
                return DXGI_FORMAT_B8G8R8X8_UNORM;
            case D3DFMT_R5G6B5:
                return DXGI_FORMAT_B5G6R5_UNORM;
            case D3DFMT_A1R5G5B5:
                return DXGI_FORMAT_B5G5R5A1_UNORM;
            case D3DFMT_A4R4G4B4:
                return DXGI_FORMAT_B4G4R4A4_UNORM;
            case D3DFMT_R8G8B8:
                return DXGI_FORMAT_UNKNOWN; // No direct equivalent
            case D3DFMT_A8:
                return DXGI_FORMAT_A8_UNORM;
            case D3DFMT_DXT1:
                return DXGI_FORMAT_BC1_UNORM;
            case D3DFMT_DXT2:
                return DXGI_FORMAT_BC2_UNORM;
            case D3DFMT_DXT3:
                return DXGI_FORMAT_BC2_UNORM;
            case D3DFMT_DXT4:
                return DXGI_FORMAT_BC3_UNORM;
            case D3DFMT_DXT5:
                return DXGI_FORMAT_BC3_UNORM;
            default:
                return DXGI_FORMAT_UNKNOWN;
        }
    }

    bool initialised_curl = false;

    const char* d3dErrorMessage(HRESULT code)
    {
        switch (code) {
            case E_INVALIDARG:
                return "E_INVALIDARG One or more arguments are invalid.";
            case D3DERR_NOTAVAILABLE:
                return "D3DERR_NOTAVAILABLE";
            case D3DERR_OUTOFVIDEOMEMORY:
                return "D3DERR_OUTOFVIDEOMEMORY";
            case D3DERR_INVALIDCALL:
                return "D3DERR_INVALIDCALL";
            case E_OUTOFMEMORY:
                return "E_OUTOFMEMORY";
            case D3D_OK:
                return "D3D_OK";
            default:
                static std::string str;
                str = std::format("Unknown D3D error {:#08x}", code);
                return str.c_str();
        }
    }

    constexpr std::array profession_icon_urls = {
        "",
        "8/87/Warrior-tango-icon-48",
        "e/e8/Ranger-tango-icon-48",
        "5/53/Monk-tango-icon-48",
        "b/b1/Necromancer-tango-icon-48",
        "b/b1/Mesmer-tango-icon-48",
        "4/47/Elementalist-tango-icon-48",
        "2/2b/Assassin-tango-icon-48",
        "5/5b/Ritualist-tango-icon-48",
        "5/5e/Paragon-tango-icon-48",
        "3/38/Dervish-tango-icon-48"
    };
    constexpr uint32_t reforged_profession_icons_file_id = 387039;
    constexpr std::array reforged_profession_icon_cells = {10u, 9u, 7u, 4u, 5u, 3u, 2u, 0u, 8u, 6u, 1u};
    constexpr uint32_t reforged_profession_icon_size = 64;
    std::map<std::tuple<GameSettings::ProfessionIconSource, uint32_t>, IDirect3DTexture9**> profession_icons;
    std::unordered_map<GW::Constants::SkillID, IDirect3DTexture9**> skill_images;
    std::unordered_map<std::wstring, IDirect3DTexture9**> item_images;
    std::unordered_map<std::string, IDirect3DTexture9**> guild_wars_wiki_images;
    const std::unordered_map<std::string, const char*> damagetype_icon_urls = {
        {"Blunt damage", "1/19/Blunt_damage.png/60px-Blunt_damage.png"},
        {"Piercing damage", "1/1a/Piercing_damage.png/60px-Piercing_damage.png"},
        {"Slashing damage", "3/3c/Slashing_damage.png/60px-Slashing_damage.png"},
        {"Cold damage", "4/48/Cold_damage.png/60px-Cold_damage.png"},
        {"Earth damage", "b/bb/Earth_damage.png/60px-Earth_damage.png"},
        {"Fire damage", "6/6a/Fire_damage.png/60px-Fire_damage.png"},
        {"Lightning damage", "0/06/Lightning_damage.png/60px-Lightning_damage.png"},
    };

    std::unordered_map<std::string, IDirect3DTexture9**> damagetype_icons;
    std::unordered_map<GW::Constants::MapID, GuiUtils::EncString*> map_names;
    std::unordered_map<GW::Constants::SkillID, GuiUtils::EncString*> skill_names;
    std::unordered_map<GW::Region, std::unique_ptr<GuiUtils::EncString>> region_names;
    std::unordered_map<GW::Constants::HeroID, GuiUtils::EncString*> hero_names;
    std::unordered_map<GW::Constants::Language, std::unordered_map<uint32_t, std::unique_ptr<GuiUtils::EncString>>> encoded_string_ids;
    std::filesystem::path current_settings_folder;
    constexpr size_t MAX_WORKERS = 20;
    const wchar_t* GUILD_WARS_WIKI_FILES_PATH = L"img\\gww_files";
    const wchar_t* SKILL_IMAGES_PATH = L"img\\skills";
    const wchar_t* ITEM_IMAGES_PATH = L"img\\items";
    const wchar_t* PROF_ICONS_PATH = L"img\\professions";
    const wchar_t* DMGTYPE_ICONS_PATH = L"img\\damagetypes";

    std::recursive_mutex worker_mutex;
    std::recursive_mutex main_mutex;
    std::recursive_mutex dx_mutex;

    // tasks to be done async by the worker thread
    std::queue<std::function<void()>> thread_jobs;
    // tasks to be done in the render thread
    std::queue<std::function<void(IDirect3DDevice9*)>> dx_jobs;
    // tasks to be done in main thread
    std::queue<std::function<void()>> main_jobs;

    constexpr clock_t dx_update_budget_ms = 2;

    IDirect3DTexture9* empty_texture_ptr = nullptr;
    bool should_stop = false;

    void trigger_failure_callback(const std::function<void(bool, const std::wstring&)>& callback, const wchar_t* format, ...)
    {
        std::wstring out;
        va_list vl;
        va_start(vl, format);
        const auto written = StrVswprintf(out, format, vl);
        va_end(vl);
        ASSERT(written != -1);
        callback(false, out);
    };

    float cached_ui_scale = .0f;

    GW::HookEntry OnUIMessage_Hook;

    void OnUIMessage(GW::HookStatus*, const GW::UI::UIMessage message_id, void* wparam, void*)
    {
        switch (message_id) {
            case GW::UI::UIMessage::kPreferenceEnumChanged:
                if (wparam && *static_cast<GW::UI::EnumPreference*>(wparam) == GW::UI::EnumPreference::InterfaceSize) {
                    Resources::GetGWScaleMultiplier(true); // Re-fetch ui scale indicator
                }
                break;
        }
    }

    class WorkerThread {
    public:
        bool is_running = false;
        std::jthread thread;

        WorkerThread()
        {
            ASSERT(!is_running);
            is_running = true;
            thread = std::jthread([&] {
                while (!should_stop) {
                    worker_mutex.lock();
                    if (thread_jobs.empty()) {
                        worker_mutex.unlock();
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                    else {
                        std::function<void()> func = thread_jobs.front();
                        thread_jobs.pop();
                        worker_mutex.unlock();
                        func();
                    }
                }
                is_running = false;
            });
        }

        ~WorkerThread()
        {
            ASSERT(!is_running);
        }
    };

    std::vector<WorkerThread*> workers;

    void InitRestClient(RestClient* r)
    {
        char user_agent_str[32];
        ASSERT(snprintf(user_agent_str, sizeof(user_agent_str), "GWToolboxpp/%s", GWTOOLBOXDLL_VERSION) != -1);
        r->SetUserAgent(user_agent_str);
        r->SetFollowLocation(true);
        r->SetVerifyPeer(false); // idc about mitm or out of date certs
        r->SetMethod(HttpMethod::Get);
        r->SetVerifyHost(false);
        r->SetConnectTimeoutSec(5);
        r->SetTimeoutSec(10);
    }

} // namespace

extern "C" __declspec(dllexport) IDirect3DTexture9** __cdecl GetSkillImage(GW::Constants::SkillID skill_id)
{
    return Resources::GetSkillImage(skill_id);
}

Resources::Resources()
{
    InitCurl();
    initialised_curl = true;
    co_initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
}

void Resources::EnqueueWorkerTask(const std::function<void()>& f)
{
    worker_mutex.lock();
    thread_jobs.push(f);
    worker_mutex.unlock();
}

void Resources::EnqueueMainTask(const std::function<void()>& f)
{
    main_mutex.lock();
    main_jobs.push(f);
    main_mutex.unlock();
}

void Resources::EnqueueDxTask(const std::function<void(IDirect3DDevice9*)>& f)
{
    dx_mutex.lock();
    dx_jobs.push(f);
    dx_mutex.unlock();
}

void Resources::OpenFileDialog(std::function<void(const char*)> callback, const char* filterList, const char* defaultPath)
{
    EnqueueWorkerTask([callback = std::move(callback),
                       filter_list = std::string(filterList ? filterList : ""),
                       default_path = std::string(defaultPath ? defaultPath : "")] {
        nfdchar_t* outPath = nullptr;
        const auto result = NFD_OpenDialog(filter_list.c_str(), default_path.c_str(), &outPath);

        switch (result) {
            case NFD_OKAY:
            case NFD_CANCEL:
                break;
            default:
                Log::Log("NFD_OpenDialog Error: %s\n", NFD_GetError());
                break;
        }

        callback(outPath);
        if (outPath) {
            free(outPath);
        }
    });
}

void Resources::OpenFileDialogMultiple(std::function<void(const std::vector<std::string>&)> callback, const char* filterList, const char* defaultPath)
{
    EnqueueWorkerTask([callback = std::move(callback),
                       filter_list = std::string(filterList ? filterList : ""),
                       default_path = std::string(defaultPath ? defaultPath : "")] {
        nfdpathset_t paths;
        std::vector<std::string> chosen;
        const auto result = NFD_OpenDialogMultiple(filter_list.c_str(), default_path.c_str(), &paths);

        switch (result) {
            case NFD_OKAY:
                for (size_t i = 0; i < NFD_PathSet_GetCount(&paths); i++) {
                    chosen.emplace_back(NFD_PathSet_GetPath(&paths, i));
                }
                NFD_PathSet_Free(&paths);
                break;
            case NFD_CANCEL:
                break;
            default:
                Log::Log("NFD_OpenDialogMultiple Error: %s\n", NFD_GetError());
                break;
        }

        callback(chosen);
    });
}

void Resources::SaveFileDialog(std::function<void(const char*)> callback, const char* filterList, const char* defaultPath)
{
    EnqueueWorkerTask([callback = std::move(callback),
                       filter_list = std::string(filterList ? filterList : ""),
                       default_path = std::string(defaultPath ? defaultPath : "")] {
        nfdchar_t* outPath = nullptr;
        const auto result = NFD_SaveDialog(filter_list.c_str(), default_path.c_str(), &outPath);

        switch (result) {
            case NFD_OKAY:
                callback(outPath);
                break;
            case NFD_CANCEL:
                callback(nullptr);
                break;
            default:
                Log::Log("NFD_OpenDialog Error: %s\n", NFD_GetError());
                break;
        }
        if (outPath) {
            free(outPath);
        }
    });
}

float Resources::GetGWScaleMultiplier(const bool force)
{
    if (force || cached_ui_scale == .0f) {
        const auto interfacesize = static_cast<GW::Constants::InterfaceSize>(GetPreference(GW::UI::EnumPreference::InterfaceSize));

        switch (interfacesize) {
            case GW::Constants::InterfaceSize::SMALL:
                cached_ui_scale = .9f;
                break;
            case GW::Constants::InterfaceSize::LARGE:
                cached_ui_scale = 1.166666f;
                break;
            case GW::Constants::InterfaceSize::LARGER:
                cached_ui_scale = 1.3333333f;
                break;
            default:
                cached_ui_scale = 1.f;
                break;
        }
    }
    return cached_ui_scale;
}

HRESULT Resources::ResolveShortcut(const std::filesystem::path& in_shortcut_path, std::filesystem::path& out_actual_path)
{
    if (in_shortcut_path.extension() != ".lnk") {
        out_actual_path = in_shortcut_path;
        return S_OK;
    }
    HRESULT hRes = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!SUCCEEDED(hRes)) {
        return hRes;
    }
    IShellLink* psl = nullptr;

    TCHAR szPath[MAX_PATH];
    TCHAR szDesc[MAX_PATH];
    WIN32_FIND_DATA wfd{};

    hRes = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLink, (void**)&psl);
    if (!SUCCEEDED(hRes)) {
        return hRes;
    }
    IPersistFile* ppf = nullptr;
    psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf));

    hRes = ppf->Load(in_shortcut_path.wstring().c_str(), STGM_READ);
    if (!SUCCEEDED(hRes)) {
        return hRes;
    }
    // Try to find the target of a shortcut,
    // even if it has been moved or renamed
    hRes = psl->Resolve(nullptr, SLR_UPDATE);
    if (!SUCCEEDED(hRes)) {
        return hRes;
    }
    hRes = psl->GetPath(szPath, MAX_PATH, &wfd, SLGP_RAWPATH);
    if (!SUCCEEDED(hRes)) {
        return hRes;
    }

    hRes = psl->GetDescription(szDesc, MAX_PATH);
    if (!SUCCEEDED(hRes)) {
        return hRes;
    }
    out_actual_path = szPath;
    return hRes;
}

void Resources::Initialize()
{
    ToolboxModule::Initialize();
    for (size_t i = 0; i < MAX_WORKERS; i++) {
        workers.push_back(new WorkerThread());
    }
    RegisterUIMessageCallback(&OnUIMessage_Hook, GW::UI::UIMessage::kPreferenceEnumChanged, OnUIMessage, 0x8000);
    for (const auto enc_str_id : GW::EncStrings::Profession) {
        DecodeStringId(enc_str_id, GW::Constants::Language::English)->wstring();
    }
}

void Resources::Cleanup()
{
    should_stop = true;
    for (const auto worker : workers) {
        for (size_t i = 0; i < 5000; i += 10) {
            if (!worker->is_running)
                break;
            Sleep(10);
        }
        delete worker; // Will trigger assertion
    }
    workers.clear();
    for (const auto& tex : skill_images | std::views::values) {
        if(tex && *tex) (*tex)->Release();
        delete tex;
    }
    skill_images.clear();
    for (const auto& tex : item_images | std::views::values) {
        if (tex && *tex) (*tex)->Release();
        delete tex;
    }
    item_images.clear();
    profession_icons.clear();
    damagetype_icons.clear();
    map_names.clear(); // NB: pointers to encoded_string_ids, no need to free memory
    skill_names.clear(); // NB: pointers to encoded_string_ids, no need to free memory
    hero_names.clear();
    region_names.clear(); // owns its EncStrings (built from raw encoded strings, not encoded_string_ids)
    encoded_string_ids.clear();
}

void Resources::Terminate()
{
    ToolboxModule::Terminate();

    GW::UI::RemoveUIMessageCallback(&OnUIMessage_Hook);

    Cleanup();
    if (initialised_curl)
        ShutdownCurl();
    initialised_curl = false;
    if (co_initialized) {
        CoUninitialize();
    }
}

bool Resources::CanTerminate()
{
    for (const auto worker : workers) {
        if (worker->is_running)
            return false;
    }
    return true;
}

void Resources::SignalTerminate()
{
    ToolboxModule::SignalTerminate();
    should_stop = true;
}

void Resources::EndLoading() const
{
    EnqueueWorkerTask([this] {
        should_stop = true;
    });
}

std::filesystem::path Resources::GetComputerFolderPath()
{
    std::filesystem::path computer_name;
    ASSERT(PathGetComputerName(computer_name));

    std::filesystem::path docpath;
    ASSERT(PathGetDocumentsPath(docpath, L"GWToolboxpp"));
    docpath = docpath / computer_name;

    ASSERT(PathCreateDirectorySafe(docpath));

    return docpath;
}

std::filesystem::path Resources::GetSettingsFolderName()
{
    // Bare config name (no configs\ prefix) so it can be passed back to SetSettingsFolder
    return current_settings_folder.empty() ? std::filesystem::path() : current_settings_folder.filename();
}

std::filesystem::path Resources::GetSettingsFolderPath()
{
    const auto computer_path = GetComputerFolderPath();
    return current_settings_folder.empty() ? computer_path / L"configs" / L"default" : computer_path / current_settings_folder;
}

std::filesystem::path Resources::GetLegacySettingsFolderPath()
{
    // Pre-configs/default layout: the default config lived at the computer root
    const auto computer_path = GetComputerFolderPath();
    return current_settings_folder.empty() ? computer_path : computer_path / current_settings_folder;
}

bool Resources::SetSettingsFolder(const std::filesystem::path& foldername)
{
    if (foldername.empty()) {
        current_settings_folder.clear();
    }
    else {
        current_settings_folder = L"configs" / foldername;
    }
    return EnsureFolderExists(GetSettingsFolderPath());
}

std::filesystem::path Resources::GetSettingFile(const std::filesystem::path& file)
{
    return GetSettingsFolderPath() / file;
}

std::filesystem::path Resources::GetLegacySettingFile(const std::filesystem::path& file)
{
    return GetLegacySettingsFolderPath() / file;
}

std::filesystem::path Resources::GetSettingFileOrLegacy(const std::filesystem::path& file)
{
    const auto path = GetSettingFile(file);
    std::error_code ec;
    return std::filesystem::exists(path, ec) ? path : GetLegacySettingFile(file);
}

std::filesystem::path Resources::GetPath(const std::filesystem::path& file)
{
    return GetComputerFolderPath() / file;
}

std::filesystem::path Resources::GetPath(const std::filesystem::path& folder, const std::filesystem::path& file)
{
    return GetComputerFolderPath() / folder / file;
}

bool Resources::EnsureFolderExists(const std::filesystem::path& path)
{
    std::wstring error_description;
    return EnsureFolderExists(path, error_description);
}

bool Resources::EnsureFolderExists(const std::filesystem::path& path, std::wstring& error_description)
{
    error_description.clear();
    if (path.empty()) {
        error_description = L"No folder path was provided";
        return false;
    }
    if (exists(path)) return true;
    std::error_code ec;
    if (create_directories(path, ec)) return true;

    error_description = std::format(L"Failed to create folder:\n{}\n\nReason: {} (code {})\n\n{}",
                                    path.wstring(), FormatWindowsError(ec.value()), ec.value(), PathDiagnoseWritability(path.parent_path()));
    // ERROR_ACCESS_DENIED / ERROR_VIRUS_INFECTED / ERROR_VIRUS_DELETED are what antivirus and Controlled Folder Access return when blocking the write
    if (ec.value() == ERROR_ACCESS_DENIED || ec.value() == ERROR_VIRUS_INFECTED || ec.value() == ERROR_VIRUS_DELETED) {
        error_description += L"\n\nIf this is your Documents folder, Windows Defender Controlled Folder Access "
            L"may be the cause - try allowing Guild Wars, or turning Controlled Folder Access off.";
    }
    return false;
}

bool Resources::Download(const std::filesystem::path& path_to_file, const std::string& url, std::wstring& response)
{
    std::string content;
    if (!Download(url, content)) {
        return StrSwprintf(response, L"%hs", content.c_str()), false;
    }
    if (!content.length()) {
        return StrSwprintf(response, L"Failed to download %hs, no content length", url.c_str()), false;
    }
    return WriteFile(path_to_file, content);
}

void Resources::Download(const std::filesystem::path& path_to_file, const std::string& url, const AsyncLoadCallback& callback) const
{
    EnqueueWorkerTask([this, path_to_file, url, callback] {
        std::wstring error_message;
        bool success = Download(path_to_file, url, error_message);
        if (callback) {
            EnqueueMainTask([callback, success, error_message] {
                callback(success, error_message);
            });
        }
        else if (!success) {
            Log::LogW(L"Failed to download %ls from %hs\n%hs", path_to_file.wstring().c_str(), url.c_str(), error_message.c_str());
        }
    });
}

bool Resources::ReadFile(const std::filesystem::path& path, std::string& response)
{
    if (!std::filesystem::exists(path))
        return false;
    std::ifstream file(path);
    if (!file.is_open())
        return false;
    std::stringstream ss;
    ss << file.rdbuf();
    response = ss.str();
    return !response.empty();
}

bool Resources::ReadFile(const std::filesystem::path& path, std::wstring& response)
{
    if (!std::filesystem::exists(path))
        return false;
    std::ifstream file(path);
    if (!file.is_open())
        return false;
    std::wstringstream ss;
    ss << file.rdbuf();
    response = ss.str();
    return !response.empty();
}
bool Resources::WriteFile(const std::filesystem::path& path_to_file, const std::string& content, const bool append)
{
    if (path_to_file.empty()) return false;
    if (!EnsureFolderExists(path_to_file.parent_path())) return false;
    const auto flags = std::ios::binary | (append ? std::ios::app : std::ios::out);
    std::ofstream f(path_to_file, flags);
    if (!f) return false;
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    f.close();
    return !f.fail();
}

bool Resources::Download(const std::string& url, std::string& response)
{
    int statusCode = 0;
    return Download(url, response, statusCode);
}

bool Resources::Download(const std::string& url, std::string& response, int& statusCode, const std::chrono::seconds cache_duration, const std::function<bool(const std::string&)>& valid)
{
    const bool cached = cache_duration.count() > 0;
    const auto cache_folder = GetPath("cache");
    const auto stored = cached ? HttpCache::Find(cache_folder, url) : std::nullopt;
    if (stored && HttpCache::IsFresh(*stored, cache_duration)) {
        response = stored->body;
        return true;
    }

    RestClient r;
    InitRestClient(&r);
    r.SetUrl(url.c_str());
    if (stored && !stored->etag.empty()) {
        r.SetHeader("If-None-Match", stored->etag.c_str());
    }
    if (stored && !stored->last_modified.empty()) {
        r.SetHeader("If-Modified-Since", stored->last_modified.c_str());
    }
    r.Execute();
    statusCode = r.GetStatusCode();
    if (stored && statusCode == 304) {
        HttpCache::Renew(cache_folder, url, cache_duration);
        response = stored->body;
        return true;
    }

    response = std::move(r.GetContent());
    if (!r.IsSuccessful()) {
        if (response.empty()) {
            response = std::format("Failed to download {}, curl status {} {}", url, r.GetStatusCode(), r.GetStatusStr());
        }
        return false;
    }
    if (cached && (!valid || valid(response))) {
        HttpCache::Store(cache_folder, url, response, r.GetHeader(), cache_duration);
    }
    return true;
}

void Resources::Download(const std::string& url, AsyncLoadMbCallback callback, void* context)
{
    EnqueueWorkerTask([url, callback, context] {
        std::string response;
        int statusCode = 0;
        bool ok = Download(url, response, statusCode);
        EnqueueMainTask([callback, ok, response, context] {
            callback(ok, response, context);
        });
    });
}

void Resources::Download(const std::string& url, AsyncLoadMbCallback callback, void* context, const std::chrono::seconds cache_duration, const std::function<bool(const std::string&)>& valid)
{
    EnqueueWorkerTask([url, callback, context, cache_duration, valid] {
        std::string response;
        int statusCode = 0;
        bool ok = Download(url, response, statusCode, cache_duration, valid);
        EnqueueMainTask([callback, ok, response, context] {
            callback(ok, response, context);
        });
    });
}

bool Resources::Post(const std::string& url, const std::string& payload, std::string& response)
{
    RestClient r;
    InitRestClient(&r);
    r.SetMethod(HttpMethod::Post);
    r.SetPostContent(payload.c_str(), payload.size(), ContentFlag::ByRef);

    // Probe whether the payload is valid JSON so we can set the right Content-Type.
    const std::string content_type = glz::validate_json(payload) ? "application/x-www-form-urlencoded" : "application/json";
    r.SetHeader("Content-Type", content_type.c_str());
    r.SetUrl(url.c_str());
    r.Execute();
    if (!(r.IsSuccessful() || r.GetStatusCode() == 415)) {
        StrSprintf(response, "Failed to POST %s, curl status %d %s", url.c_str(), r.GetStatusCode(), r.GetStatusStr());
        return false;
    }
    response = std::move(r.GetContent());
    return true;
}

void Resources::Post(const std::string& url, const std::string& payload, AsyncLoadMbCallback callback, void* wparam)
{
    EnqueueWorkerTask([url, payload, callback, wparam] {
        std::string response;
        bool ok = Post(url, payload, response);
        EnqueueMainTask([callback, ok, response, wparam] {
            callback(ok, response, wparam);
        });
    });
}

void Resources::EnsureFileExists(const std::filesystem::path& path_to_file, const std::string& url, const AsyncLoadCallback& callback)
{
    if (exists(path_to_file)) {
        // if file exists, run the callback immediately in the same thread
        callback(true, L"");
    }
    else {
        // otherwise try to download it in the worker
        Instance().Download(path_to_file, url, callback);
    }
}

HRESULT Resources::TryCreateTexture(IDirect3DDevice9* device, const std::filesystem::path& path_to_file, IDirect3DTexture9** texture, std::wstring& error)
{
    // NB: Some Graphics cards seem to spit out D3DERR_NOTAVAILABLE when loading textures, haven't figured out why but retry if this error is reported
    HRESULT res = D3DERR_NOTAVAILABLE;
    size_t tries = 0;
    const auto ext = path_to_file.extension();
    while (res == D3DERR_NOTAVAILABLE && tries++ < 5) {
        if (ext == ".dds") {
            res = DirectX::CreateDDSTextureFromFileEx(device, path_to_file.c_str(), 0, D3DPOOL_MANAGED, true, texture);
        }
        else {
            res = CreateWICTextureFromFileEx(device, path_to_file.c_str(), 0, 0, D3DPOOL_MANAGED, DirectX::WIC_LOADER_FLAGS::WIC_LOADER_DEFAULT, texture);
        }
    }
    if (res != D3D_OK) {
        std::filesystem::remove(path_to_file);
        StrSwprintf(error, L"Error loading resource from file %ls - Error is %hs", path_to_file.filename().wstring().c_str(), d3dErrorMessage(res));
        return res;
    }
    if (!*texture) {
        res = D3DERR_NOTFOUND;
        StrSwprintf(error, L"Error loading resource from file %ls - texture loaded is null", path_to_file.filename().wstring().c_str());
    }
    return res;
}

HRESULT Resources::TryCreateTexture(IDirect3DDevice9* pDevice, const HMODULE hSrcModule, const LPCSTR pSrcResource, IDirect3DTexture9** texture, std::wstring& error)
{
    // NB: Some Graphics cards seem to spit out D3DERR_NOTAVAILABLE when loading textures, haven't figured out why but retry if this error is reported
    HRESULT res = D3DERR_NOTAVAILABLE;
    size_t tries = 0;
    while (res == D3DERR_NOTAVAILABLE && tries++ < 3) {
        EmbeddedResource resource(pSrcResource, RT_RCDATA, hSrcModule);
        if (!resource.data()) {
            StrSwprintf(error, L"Error loading resource for id %p, module %p - texture not found", pSrcResource, hSrcModule);
            return D3DERR_NOTFOUND;
        }
        res = CreateWICTextureFromMemoryEx(pDevice, static_cast<const uint8_t*>(resource.data()), resource.size(), 0, 0, D3DPOOL_MANAGED, DirectX::WIC_LOADER_DEFAULT, texture);
        if (res != S_OK) {
            res = DirectX::CreateDDSTextureFromMemoryEx(pDevice, static_cast<const uint8_t*>(resource.data()), resource.size(), 0, D3DPOOL_MANAGED, false, texture);
        }
    }
    if (res != D3D_OK) {
        StrSwprintf(error, L"Error loading resource for id %p, module %p - Error is %ls", pSrcResource, hSrcModule, d3dErrorMessage(res));
    }
    else if (!*texture) {
        res = D3DERR_NOTFOUND;
        StrSwprintf(error, L"Error loading resource for id %p, module %p - texture loaded is null", pSrcResource, hSrcModule);
    }
    return res;
}

void Resources::LoadTexture(IDirect3DTexture9** texture, const std::filesystem::path& path_to_file, AsyncLoadCallback callback)
{
    EnqueueDxTask([path_to_file, texture, callback](IDirect3DDevice9* device) {
        std::wstring error;
        const HRESULT res = TryCreateTexture(device, path_to_file.c_str(), texture, error);
        const bool success = res == D3D_OK;
        if (callback) {
            callback(success, error);
        }
        else if (!success) {
            Log::LogW(L"Failed to load texture from file %ls\n%ls", TextUtils::PrintFilename(path_to_file.wstring()).c_str(), error.c_str());
        }
    });
}

void Resources::LoadTexture(IDirect3DTexture9** texture, WORD id, AsyncLoadCallback callback)
{
    EnqueueDxTask([id, texture, callback](IDirect3DDevice9* device) {
        std::wstring error{};
        const bool success = TryCreateTexture(device, GWToolbox::GetDLLModule(), MAKEINTRESOURCE(id), texture, error) == D3D_OK;
        if (callback) {
            callback(success, error);
        }
        else if (!success) {
            Log::LogW(L"Failed to load texture from id %d\n%ls", id, error.c_str());
        }
    });
}

void Resources::LoadTexture(IDirect3DTexture9** texture, const std::filesystem::path& path_to_file, const std::string& url, AsyncLoadCallback callback)
{
    EnsureFileExists(path_to_file, url, [texture, path_to_file, callback](const bool success, const std::wstring& error) {
        if (success) {
            LoadTexture(texture, path_to_file, callback);
        }
        else {
            if (callback) {
                callback(success, error);
            }
            else {
                Log::LogW(L"Failed to EnsureFileExists %ls\n%hs", TextUtils::PrintFilename(path_to_file.wstring()).c_str(), error.c_str());
            }
        }
    });
}

void Resources::LoadTexture(IDirect3DTexture9** texture, const std::filesystem::path& path_to_file, WORD id, AsyncLoadCallback callback)
{
    LoadTexture(texture, path_to_file, [texture, id, callback](const bool success, const std::wstring& error) {
        if (!success) {
            LoadTexture(texture, id, callback);
        }
        else if (callback) {
            callback(success, error);
        }
    });
}

void Resources::DxUpdate(IDirect3DDevice9* device)
{
    const auto started = TIMER_INIT();
    while (TIMER_DIFF(started) < dx_update_budget_ms) {
        dx_mutex.lock();
        if (dx_jobs.empty()) {
            dx_mutex.unlock();
            return;
        }
        const std::function<void(IDirect3DDevice9*)> func = std::move(dx_jobs.front());
        dx_jobs.pop();
        dx_mutex.unlock();
        func(device);
    }
}

void Resources::Update(float)
{
    main_mutex.lock();
    if (main_jobs.empty()) {
        main_mutex.unlock();
        return;
    }
    const auto func = std::move(main_jobs.front());
    main_jobs.pop();
    main_mutex.unlock();
    func();
}

IDirect3DTexture9** Resources::GetProfessionIcon(GW::Constants::Profession p)
{
    const auto prof_id = std::to_underlying(p);
    const auto source = GameSettings::GetProfessionIconSource();
    const auto key = std::make_tuple(source, prof_id);
    if (profession_icons.contains(key)) {
        return profession_icons.at(key);
    }
    if (source == GameSettings::ProfessionIconSource::GuildWarsReforged && prof_id) {
        const auto texture = GwDatModule::LoadTextureCellFromFileId(reforged_profession_icons_file_id, reforged_profession_icon_cells[prof_id], reforged_profession_icon_size);
        profession_icons[key] = texture;
        return texture;
    }
    const auto texture = new IDirect3DTexture9*;
    *texture = nullptr;
    profession_icons[key] = texture;
    if (profession_icon_urls[prof_id][0]) {
        const auto path = GetPath(PROF_ICONS_PATH);
        EnsureFolderExists(path);
        wchar_t local_image[MAX_PATH];
        swprintf(local_image, _countof(local_image), L"%ls\\%d.png", path.c_str(), p);
        char remote_image[128];
        snprintf(remote_image, _countof(remote_image), "https://wiki.guildwars.com/images/%s.png", profession_icon_urls[prof_id]);
        LoadTexture(texture, local_image, remote_image, [prof_id](const bool success, const std::wstring& error) {
            if (!success) {
                Log::ErrorW(L"Failed to load icon for profession %d\n%ls", prof_id, error.c_str());
            }
        });
    }
    return texture;
}

bool Resources::GetTextureSize(IDirect3DTexture9* texture, ImVec2* out)
{
    if (!(texture && out)) return false;

    D3DSURFACE_DESC desc;
    HRESULT hr = texture->GetLevelDesc(0, &desc);

    if (FAILED(hr)) return false;

    *out = {static_cast<float>(desc.Width), static_cast<float>(desc.Height)};
    return true;
}

IDirect3DTexture9** Resources::GetDamagetypeImage(std::string dmg_type)
{
    if (damagetype_icons.contains(dmg_type)) {
        return damagetype_icons.at(dmg_type);
    }
    const auto texture = new IDirect3DTexture9*;
    *texture = nullptr;
    damagetype_icons[dmg_type] = texture;
    if (damagetype_icon_urls.contains(dmg_type)) {
        const auto path = GetPath(DMGTYPE_ICONS_PATH);
        EnsureFolderExists(path);
        const auto local_path = path / TextUtils::SanitiseFilename(dmg_type + ".png");
        const auto remote_path = std::format("https://wiki.guildwars.com/images/thumb/{}", damagetype_icon_urls.at(dmg_type));
        LoadTexture(texture, local_path, remote_path, [dmg_type](const bool success, const std::wstring& error) {
            if (!success) {
                const auto dmg_type_wstr = TextUtils::StringToWString(dmg_type);
                Log::ErrorW(L"Failed to load icon for %d\n%ls", dmg_type_wstr.c_str(), error.c_str());
            }
        });
    }
    return texture;
}

IDirect3DTexture9** Resources::GetGuildWarsWikiImage(const char* filename, size_t width, const bool urlencode_filename)
{
    ASSERT(filename && filename[0]);
    std::string filename_on_disk;
    if (width > 0) {
        filename_on_disk = std::format("{}px_{}", width, filename);
    }
    else {
        filename_on_disk = filename;
    }
    const auto filename_sanitised = TextUtils::SanitiseFilename(filename_on_disk);
    if (guild_wars_wiki_images.contains(filename_sanitised)) {
        return guild_wars_wiki_images.at(filename_sanitised);
    }
    const auto callback = [filename_sanitised](const bool success, const std::wstring& error) {
        if (!success) {
            Log::LogW(L"Failed to load Guild Wars Wiki file%hs\n%ls", filename_sanitised.c_str(), error.c_str());
        }
        else {
            Log::LogW(L"Loaded Guild Wars Wiki file %hs", filename_sanitised.c_str());
        }
    };
    const auto texture = new IDirect3DTexture9*;
    *texture = nullptr;
    guild_wars_wiki_images[filename_sanitised] = texture;
    static std::filesystem::path path = GetPath(GUILD_WARS_WIKI_FILES_PATH);
    std::wstring folder_error;
    if (!EnsureFolderExists(path, folder_error)) {
        trigger_failure_callback(callback, L"%ls", folder_error.c_str());
        return texture;
    }
    const auto path_to_file = std::format("{}\\{}", path.string(), filename_sanitised);
    if (std::filesystem::exists(path_to_file)) {
        LoadTexture(texture, path_to_file, callback);
        return texture;
    }
    // No local file found; download from wiki via skill link URL
    std::string wiki_url = "https://wiki.guildwars.com/wiki/File:";
    wiki_url.append(urlencode_filename ? TextUtils::UrlEncode(filename, '_') : filename);
    Instance().Download(wiki_url, [texture, filename_sanitised, callback, width](const bool ok, const std::string& response, void*) {
        if (!ok) {
            callback(ok, TextUtils::StringToWString(response));
            return; // Already logged whatever errors
        }

        if (auto full_media_url = FullMediaUrl(response)) {
            auto& image_url = *full_media_url;
            const auto path_to_file2 = std::format("{}\\{}", path.string(), filename_sanitised);

            if (width) {
                // Divert to resized version using MediaWiki's method
                const auto images = image_url.find("/images/");
                const auto name_at = image_url.rfind('/');
                if (images != std::string::npos && name_at >= images + 8 && name_at + 1 < image_url.size()) {
                    const auto name = image_url.substr(name_at + 1);
                    image_url = std::format("/images/thumb/{}/{}/{}px-{}", image_url.substr(images + 8, name_at - images - 8), name, width, name);
                }
                else {
                    trigger_failure_callback(callback, L"Regex failed evaluating GWW thumbnail from %hs", image_url.c_str());
                    return;
                }
            }

            if (!image_url.starts_with("http")) {
                image_url = std::format("https://wiki.guildwars.com{}", image_url);
            }

            LoadTexture(texture, path_to_file2, image_url, callback);
        }
        else {
            trigger_failure_callback(callback, L"Regex failed loading file %hs", filename_sanitised.c_str());
        }
    });
    return texture;
}

std::filesystem::path Resources::GetExePath()
{
    wchar_t buffer[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);

    if (length == 0 || length == MAX_PATH) {
        Log::LogW(L"Failed to get exe path, error %lu", GetLastError());
        return {};
    }

    return std::filesystem::path(buffer);
}

IDirect3DTexture9** Resources::GetSkillImage(GW::Constants::SkillID skill_id)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    return skill && skill->icon_file_id ? GwDatModule::LoadTextureFromFileId(skill->icon_file_id) : &empty_texture_ptr;
}
IDirect3DTexture9** Resources::GetSkillHiResImage(GW::Constants::SkillID skill_id)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    return skill && skill->icon_file_id_hi_res ? GwDatModule::LoadTextureFromFileId(skill->icon_file_id_hi_res) : &empty_texture_ptr;
}

IDirect3DTexture9** Resources::GetSkillImageFromGWW(GW::Constants::SkillID skill_id)
{
    if (skill_images.contains(skill_id)) {
        return skill_images.at(skill_id);
    }
    const auto callback = [skill_id](const bool success, const std::wstring& error) {
        if (!success) {
            Log::ErrorW(L"Failed to load skill image %d\n%ls", skill_id, error.c_str());
        }
        else {
            Log::LogW(L"Loaded skill image %d", skill_id);
        }
    };
    const auto texture = new IDirect3DTexture9*;
    *texture = nullptr;
    skill_images[skill_id] = texture;
    if (skill_id == static_cast<GW::Constants::SkillID>(0)) {
        return texture;
    }
    static std::filesystem::path path = GetPath(SKILL_IMAGES_PATH);
    std::wstring folder_error;
    if (!EnsureFolderExists(path, folder_error)) {
        trigger_failure_callback(callback, L"%ls", folder_error.c_str());
        return texture;
    }
    wchar_t path_to_file[MAX_PATH];
    swprintf(path_to_file, _countof(path_to_file), L"%ls\\%d.jpg", path.wstring().c_str(), skill_id);
    if (std::filesystem::exists(path_to_file)) {
        LoadTexture(texture, path_to_file, callback);
        return texture;
    }
    swprintf(path_to_file, _countof(path_to_file), L"%ls\\%d.png", path.wstring().c_str(), skill_id);
    if (std::filesystem::exists(path_to_file)) {
        LoadTexture(texture, path_to_file, callback);
        return texture;
    }
    // No local file found; download from wiki via skill link URL
    char url[128];
    snprintf(url, _countof(url), "https://wiki.guildwars.com/wiki/Game_link:Skill_%d", skill_id);
    Instance().Download(url, [texture, skill_id, callback](const bool ok, const std::string& response, void*) {
        if (!ok) {
            callback(ok, TextUtils::StringToWString(response));
            return; // Already logged whatever errors
        }

        std::optional<std::pair<std::string, std::string>> image;
        for (const auto marker : {R"(class="skill-image")", "<blockquote", R"(class="blessing-infobox")", R"(class="bounty-infobox")"}) {
            if ((image = ImageAfter(response, marker))) break;
        }
        if (!image) {
            trigger_failure_callback(callback, L"Regex failed loading skill id %d", skill_id);
            return;
        }
        const auto& [image_path, image_extension] = *image;

        wchar_t path_to_file[MAX_PATH];
        ASSERT(swprintf(path_to_file, _countof(path_to_file), L"%ls\\%d%hs", path.c_str(), skill_id, image_extension.c_str()) != -1);

        char url[128];

        if (strncmp(image_path.c_str(), "http", 4) == 0) {
            snprintf(url, _countof(url), "%s%s", image_path.c_str(), image_extension.c_str());
        }
        else {
            snprintf(url, _countof(url), "https://wiki.guildwars.com%s%s", image_path.c_str(), image_extension.c_str());
        }

        LoadTexture(texture, path_to_file, url, callback);
    });
    return texture;
}

GuiUtils::EncString* Resources::GetSkillName(const GW::Constants::SkillID skill_id)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    return DecodeStringId(skill ? skill->name : 0);
}

GuiUtils::EncString* Resources::GetHeroName(const GW::Constants::HeroID hero_id)
{
    const auto found = hero_names.find(hero_id);
    if (found != hero_names.end()) {
        return found->second;
    }
    const auto hero_data = GW::PartyMgr::GetHeroConstData(hero_id);
    hero_names[hero_id] = DecodeStringId(hero_data ? hero_data->name_id : 0x3);
    return hero_names[hero_id];
}

GW::Constants::Profession Resources::GetHeroProfession(const GW::Constants::HeroID hero_id)
{
    for (const auto& [id, profession] : hero_professions) {
        if (id == hero_id) return profession;
    }
    if (hero_id < GW::Constants::HeroID::Merc1 || hero_id > GW::Constants::HeroID::Merc8
        || GW::Map::GetInstanceType() != GW::Constants::InstanceType::Outpost || !GW::Map::GetIsMapLoaded()) {
        return GW::Constants::Profession::None;
    }
    const auto* hero = GW::PartyMgr::GetHeroInfo(hero_id);
    return hero ? hero->primary : GW::Constants::Profession::None;
}

GuiUtils::EncString* Resources::GetMapName(const GW::Constants::MapID map_id)
{
    const auto found = map_names.find(map_id);
    if (found != map_names.end()) {
        return found->second;
    }
    if (map_id == GW::Constants::MapID::None) {
        map_names[map_id] = DecodeStringId(0x3);
        return map_names[map_id];
    }
    const auto area = GW::Map::GetMapInfo(map_id);
    if (!(area && area->name_id)) {
        map_names[map_id] = DecodeStringId(0x3);
        return map_names[map_id];
    }
    map_names[map_id] = DecodeStringId(area->name_id);
    return map_names[map_id];
}

GuiUtils::EncString* Resources::GetRegionName(const GW::Region region)
{
    if (const auto found = region_names.find(region); found != region_names.end())
        return found->second.get();

    const wchar_t* enc;
    switch (region) {
        case GW::Region_BattleIslands:
            enc = GW::EncStrings::MapRegion::BattleIsles;
            break;

        // Prophecies
        case GW::Region::Region_Maguuma:
            enc = GW::EncStrings::MapRegion::MaguumaJungle;
            break;
        case GW::Region::Region_Ascalon:
        case GW::Region::Region_Presearing:
            enc = GW::EncStrings::MapRegion::Ascalon;
            break;
        case GW::Region::Region_Kryta:
            enc = GW::EncStrings::MapRegion::Kryta;
            break;
        case GW::Region::Region_NorthernShiverpeaks:
            enc = GW::EncStrings::MapRegion::NorthernShiverpeaks;
            break;
        case GW::Region_CrystalDesert:
            enc = GW::EncStrings::MapRegion::CrystalDesert;
            break;
        case GW::Region_FissureOfWoe:
            enc = GW::EncStrings::MapRegion::FissureOfWoe;
            break;

        // Factions
        case GW::Region::Region_Kurzick:
            enc = GW::EncStrings::MapRegion::EchovaldForest;
            break;
        case GW::Region::Region_Luxon:
            enc = GW::EncStrings::MapRegion::TheJadeSea;
            break;
        case GW::Region::Region_ShingJea:
            enc = GW::EncStrings::MapRegion::ShingJeaIsland;
            break;
        case GW::Region::Region_Kaineng:
            enc = GW::EncStrings::MapRegion::KainengCity;
            break;

        // Nightfall
        case GW::Region::Region_Kourna:
            enc = GW::EncStrings::MapRegion::Kourna;
            break;
        case GW::Region::Region_Vaabi:
            enc = GW::EncStrings::MapRegion::Vabbi;
            break;
        case GW::Region::Region_Desolation:
            enc = GW::EncStrings::MapRegion::TheDesolation;
            break;
        case GW::Region::Region_Istan:
            enc = GW::EncStrings::MapRegion::Istan;
            break;
        case GW::Region::Region_DomainOfAnguish:
            enc = GW::EncStrings::MapRegion::RealmOfTorment;
            break;

        // Eye of the north
        case GW::Region::Region_CharrHomelands:
            enc = GW::EncStrings::MapRegion::CharrHomelands;
            break;
        case GW::Region::Region_DepthsOfTyria:
            enc = GW::EncStrings::MapRegion::DepthsOfTyria;
            break;
        case GW::Region::Region_FarShiverpeaks:
            enc = GW::EncStrings::MapRegion::FarShiverpeaks;
            break;
        case GW::Region::Region_TarnishedCoast:
            enc = GW::EncStrings::MapRegion::TarnishedCoast;
            break;

        default:
            enc = L"\x108\107No region name yet :(\x1";
            break;
    }
    return region_names.emplace(region, std::make_unique<GuiUtils::EncString>(enc)).first->second.get();
}

GuiUtils::EncString* Resources::GetRegionName(const GW::Constants::MapID map_id)
{
    const auto area_info = GW::Map::GetMapInfo(map_id);
    return GetRegionName(area_info ? area_info->region : GW::Region_DevRegion);
}

GuiUtils::EncString* Resources::GetCampaignName(const GW::Constants::Campaign campaign)
{
    const auto index = static_cast<uint32_t>(campaign);
    return DecodeStringId(index < _countof(GW::EncStrings::Campaign) ? GW::EncStrings::Campaign[index] : 0);
}

GuiUtils::EncString* Resources::DecodeStringId(const uint32_t enc_str_id, GW::Constants::Language language)
{
    if (language == (GW::Constants::Language)0xff)
        language = GW::UI::GetTextLanguage();
    const auto by_language = encoded_string_ids.find(language);
    if (by_language != encoded_string_ids.end()) {
        const auto found = by_language->second.find(enc_str_id);
        if (found != by_language->second.end())
            return found->second.get();
    }
    auto enc_string = std::make_unique<GuiUtils::EncString>(enc_str_id, false);
    const auto raw = enc_string.get();
    encoded_string_ids[language][enc_str_id] = std::move(enc_string);
    return raw;
}

IDirect3DTexture9** Resources::GetItemImage(uint32_t model_file_id, uint32_t interaction, const GW::DyeInfo& dye, bool is_female, bool* failed_out)
{
    if (failed_out)
        *failed_out = false;
    if (!model_file_id)
        return nullptr;

    if (interaction & 4) {
        const auto model_file_info = GW::Items::GetCompositeModelInfo(model_file_id);
        if (model_file_info) {
            const size_t slots_to_try[] = {10u, is_female ? 5u : 0u};
            static IDirect3DTexture9* null_tex = nullptr;
            IDirect3DTexture9** result = &null_tex;
            for (const size_t i : slots_to_try) {
                const uint32_t slot_id = model_file_info->file_ids[i];
                if (!slot_id)
                    continue;
                bool slot_failed = false;
                result = GwDatModule::LoadItemImage(slot_id, dye, &slot_failed);
                if (*result || !slot_failed)
                    return result; // succeeded, or still resolving - stop here either way
            }
            if (failed_out)
                *failed_out = true;
            return result;
        }
    }

    return GwDatModule::LoadItemImage(model_file_id, dye, failed_out);
}

IDirect3DTexture9** Resources::GetItemImage(GW::Item* item)
{
    if (!(item && item->model_file_id))
        return nullptr;
    const auto player = GW::Agents::GetControlledCharacter();
    const bool is_female = player && player->GetIsFemale();
    return GetItemImage(item->model_file_id, item->interaction, item->dye, is_female);
}

IDirect3DTexture9** Resources::GetItemImage(const std::wstring& item_name)
{
    if (item_name.empty()) {
        return nullptr;
    }
    if (item_images.contains(item_name)) {
        return item_images.at(item_name);
    }
    const auto callback = [item_name](const bool success, const std::wstring& error) {
        if (!success) {
            Log::LogW(L"Error: Failed to load item image %ls\n%ls", item_name.c_str(), error.c_str());
        }
        else {
            Log::LogW(L"Loaded item image %ls", item_name.c_str());
        }
    };
    const auto texture = new IDirect3DTexture9*;
    *texture = nullptr;
    item_images[item_name] = texture;
    static std::filesystem::path path = GetPath(ITEM_IMAGES_PATH);
    ASSERT(EnsureFolderExists(path));

    wchar_t path_to_file[MAX_PATH];
    swprintf(path_to_file, _countof(path_to_file), L"%ls\\%ls.png", path.c_str(), item_name.c_str());
    if (std::filesystem::exists(path_to_file)) {
        LoadTexture(texture, path_to_file, callback);
        return texture;
    }

    // No local file found; download from wiki via searching by the item name; the wiki will usually return a 302 redirect if its an exact item match
    const std::string search_str = GuiUtils::WikiUrl(item_name);
    Instance().Download(search_str, [texture, item_name, callback](const bool ok, const std::string& response, void*) {
        if (!ok) {
            callback(ok, TextUtils::StringToWString(response));
            return;
        }
        const std::string item_name_str = TextUtils::WStringToString(item_name);
        std::string sanitized;
        for (const auto c : item_name_str) {
            if ((c && std::strchr("-[]{}()*+?.,^$|#", c)) || std::isspace(static_cast<unsigned char>(c))) sanitized += '\\';
            sanitized += c;
        }
        std::smatch m;
        // Finds the first png <img> whose alt contains the given name. The wiki markup varies: src may come before or after alt
        const auto find_image = [&m, &response](const std::string& name) {
            const std::regex alt_then_src(std::format(R"(<img[^>]+alt=['"][^>]*{}[^>]*['"][^>]+src=['"]([^"']+)([.](png)))", name));
            const std::regex src_then_alt(std::format(R"(<img[^>]+src=['"]([^"']+)([.](png))['"][^>]*alt=['"][^>]*{})", name));
            return std::regex_search(response, m, alt_then_src) || std::regex_search(response, m, src_then_alt);
        };
        if (!find_image(sanitized)) {
            // Failed to find via item name; try via page title
            const std::regex title_finder("<title>(.*) - Guild Wars Wiki.*</title>");
            if (!std::regex_search(response, m, title_finder)) {
                trigger_failure_callback(callback, L"Failed to find title HTML for %ls from wiki", item_name.c_str());
                return;
            }
            const std::string html_item_name = TextUtils::HtmlEncode(m[1].str());
            if (!find_image(html_item_name)) {
                trigger_failure_callback(callback, L"Failed to find image HTML for %ls from wiki", item_name.c_str());
                return;
            }
        }
        const std::string& image_path = m[1].str();
        const std::string& image_extension = m[2].str();
        wchar_t path_to_file[MAX_PATH];
        swprintf(path_to_file, _countof(path_to_file), L"%ls\\%ls%hs", path.c_str(), item_name.c_str(), image_extension.c_str());
        char url[128];
        if (strncmp(image_path.c_str(), "http", 4) == 0) {
            snprintf(url, _countof(url), "%s%s", image_path.c_str(), image_extension.c_str());
        }
        else {
            snprintf(url, _countof(url), "https://wiki.guildwars.com%s%s", image_path.c_str(), image_extension.c_str());
        }
        LoadTexture(texture, path_to_file, url, callback);
    });
    return texture;
}

bool Resources::SaveTextureToFile(IDirect3DTexture9* texture, const std::filesystem::path& file_path)
{
    if (!texture) {
        Log::Warning("SaveTextureToFile: texture is null");
        return false;
    }

    D3DSURFACE_DESC desc;
    HRESULT hr = texture->GetLevelDesc(0, &desc);
    if (FAILED(hr)) {
        Log::Warning("SaveTextureToFile: Failed to get texture description: 0x%X", hr);
        return false;
    }

    auto ext = file_path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

    if (ext == ".dds") {
        D3DLOCKED_RECT lockedRect;
        hr = texture->LockRect(0, &lockedRect, nullptr, D3DLOCK_READONLY);
        if (FAILED(hr)) {
            Log::Warning("SaveTextureToFile: Failed to lock texture: 0x%X", hr);
            return false;
        }

        DirectX::Image img = {};
        img.width = desc.Width;
        img.height = desc.Height;
        img.format = ConvertD3D9FormatToDXGI(desc.Format);
        img.rowPitch = lockedRect.Pitch;
        img.slicePitch = lockedRect.Pitch * desc.Height;
        img.pixels = static_cast<uint8_t*>(lockedRect.pBits);

        hr = DirectX::SaveToDDSFile(img, DirectX::DDS_FLAGS_NONE, file_path.c_str());
        texture->UnlockRect(0);

        if (FAILED(hr)) {
            Log::Warning("SaveTextureToFile: Failed to save DDS: 0x%X", hr);
            return false;
        }
    }
    else if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp") {
        D3DLOCKED_RECT lockedRect;
        hr = texture->LockRect(0, &lockedRect, nullptr, D3DLOCK_READONLY);
        if (FAILED(hr)) {
            Log::Warning("SaveTextureToFile: Failed to lock texture: 0x%X", hr);
            return false;
        }

        DirectX::Image srcImage = {};
        srcImage.width = desc.Width;
        srcImage.height = desc.Height;
        srcImage.format = ConvertD3D9FormatToDXGI(desc.Format);
        srcImage.rowPitch = lockedRect.Pitch;
        srcImage.slicePitch = lockedRect.Pitch * desc.Height;
        srcImage.pixels = static_cast<uint8_t*>(lockedRect.pBits);

        if (srcImage.format == DXGI_FORMAT_UNKNOWN) {
            texture->UnlockRect(0);
            Log::Warning("SaveTextureToFile: Unsupported D3D9 format: 0x%X", desc.Format);
            return false;
        }

        DirectX::ScratchImage scratchImage;

        if (DirectX::IsCompressed(srcImage.format)) {
            hr = DirectX::Decompress(srcImage, DXGI_FORMAT_R8G8B8A8_UNORM, scratchImage);
        }
        else {
            hr = scratchImage.InitializeFromImage(srcImage);
        }

        texture->UnlockRect(0);

        if (FAILED(hr)) {
            Log::Warning("SaveTextureToFile: Failed to prepare texture: 0x%X", hr);
            return false;
        }

        GUID guid;
        if (ext == ".png") {
            guid = GUID_ContainerFormatPng;
        }
        else if (ext == ".jpg" || ext == ".jpeg") {
            guid = GUID_ContainerFormatJpeg;
        }
        else if (ext == ".bmp") {
            guid = GUID_ContainerFormatBmp;
        }

        hr = DirectX::SaveToWICFile(*scratchImage.GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE, guid, file_path.c_str());

        if (FAILED(hr)) {
            Log::Warning("SaveTextureToFile: Failed to save image: 0x%X", hr);
            return false;
        }
    }
    else {
        Log::Warning("SaveTextureToFile: Unsupported file format: %s", ext.c_str());
        return false;
    }

    Log::Info("Successfully saved texture to %s (%dx%d)", file_path.string().c_str(), desc.Width, desc.Height);
    return true;
}

bool Resources::SaveBackbufferRectToFile(IDirect3DDevice9* device, const RECT* region, const std::filesystem::path& file_path)
{
    if (!device) {
        Log::Warning("SaveBackbufferRectToFile: device is null");
        return false;
    }

    // Pick the WIC codec from the extension up front so we fail fast on
    // unsupported output formats before we copy any pixels.
    auto ext = file_path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    GUID codec_guid;
    if (ext == ".png")  codec_guid = GUID_ContainerFormatPng;
    else if (ext == ".jpg" || ext == ".jpeg") codec_guid = GUID_ContainerFormatJpeg;
    else if (ext == ".bmp") codec_guid = GUID_ContainerFormatBmp;
    else {
        Log::Warning("SaveBackbufferRectToFile: unsupported file format: %s", ext.c_str());
        return false;
    }

    IDirect3DSurface9* backbuffer = nullptr;
    HRESULT hr = device->GetRenderTarget(0, &backbuffer);
    if (FAILED(hr) || !backbuffer) {
        Log::Warning("SaveBackbufferRectToFile: GetRenderTarget failed: 0x%X", hr);
        return false;
    }

    D3DSURFACE_DESC desc;
    backbuffer->GetDesc(&desc);

    // A multisampled back buffer can't be read with GetRenderTargetData;
    // resolve it into a plain render target first.
    if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
        IDirect3DSurface9* resolved = nullptr;
        hr = device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &resolved, nullptr);
        if (FAILED(hr) || !resolved) {
            backbuffer->Release();
            Log::Warning("SaveBackbufferRectToFile: CreateRenderTarget (msaa resolve) failed: 0x%X", hr);
            return false;
        }
        hr = device->StretchRect(backbuffer, nullptr, resolved, nullptr, D3DTEXF_NONE);
        backbuffer->Release();
        if (FAILED(hr)) {
            resolved->Release();
            Log::Warning("SaveBackbufferRectToFile: StretchRect (msaa resolve) failed: 0x%X", hr);
            return false;
        }
        backbuffer = resolved;
    }

    IDirect3DSurface9* sysmem = nullptr;
    hr = device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &sysmem, nullptr);
    if (FAILED(hr) || !sysmem) {
        backbuffer->Release();
        Log::Warning("SaveBackbufferRectToFile: CreateOffscreenPlainSurface failed: 0x%X", hr);
        return false;
    }

    hr = device->GetRenderTargetData(backbuffer, sysmem);
    backbuffer->Release();
    if (FAILED(hr)) {
        sysmem->Release();
        Log::Warning("SaveBackbufferRectToFile: GetRenderTargetData failed: 0x%X", hr);
        return false;
    }

    const DXGI_FORMAT dxgi = ConvertD3D9FormatToDXGI(desc.Format);
    if (dxgi == DXGI_FORMAT_UNKNOWN) {
        sysmem->Release();
        Log::Warning("SaveBackbufferRectToFile: unsupported back buffer format: 0x%X", desc.Format);
        return false;
    }

    // Clamp the requested rect to the back buffer; degenerate rects fail out.
    LONG x = 0, y = 0;
    LONG w = static_cast<LONG>(desc.Width);
    LONG h = static_cast<LONG>(desc.Height);
    if (region) {
        x = std::max<LONG>(0, region->left);
        y = std::max<LONG>(0, region->top);
        w = std::min<LONG>(static_cast<LONG>(desc.Width)  - x, region->right  - region->left);
        h = std::min<LONG>(static_cast<LONG>(desc.Height) - y, region->bottom - region->top);
    }
    if (w <= 0 || h <= 0) {
        sysmem->Release();
        Log::Warning("SaveBackbufferRectToFile: degenerate region after clamp (%dx%d)", w, h);
        return false;
    }

    D3DLOCKED_RECT locked;
    hr = sysmem->LockRect(&locked, nullptr, D3DLOCK_READONLY);
    if (FAILED(hr)) {
        sysmem->Release();
        Log::Warning("SaveBackbufferRectToFile: LockRect failed: 0x%X", hr);
        return false;
    }

    const size_t bpp = DirectX::BitsPerPixel(dxgi) / 8;
    uint8_t* base = static_cast<uint8_t*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch + static_cast<size_t>(x) * bpp;

    DirectX::Image img = {};
    img.width  = static_cast<size_t>(w);
    img.height = static_cast<size_t>(h);
    img.format = dxgi;
    img.rowPitch   = static_cast<size_t>(locked.Pitch);
    img.slicePitch = static_cast<size_t>(locked.Pitch) * static_cast<size_t>(h);
    img.pixels = base;

    const HRESULT save_hr = DirectX::SaveToWICFile(img, DirectX::WIC_FLAGS_NONE, codec_guid, file_path.c_str());
    sysmem->UnlockRect();
    sysmem->Release();

    if (FAILED(save_hr)) {
        Log::Warning("SaveBackbufferRectToFile: SaveToWICFile failed: 0x%X", save_hr);
        return false;
    }

    Log::Info("Saved screenshot to %s (%dx%d)", file_path.string().c_str(), (int)w, (int)h);
    return true;
}

uint32_t Resources::GetTexmodHashCube(IDirect3DCubeTexture9* cubeTexture)
{
    if (!cubeTexture) {
        return 0;
    }

    D3DSURFACE_DESC desc;
    if (cubeTexture->GetLevelDesc(0, &desc) != D3D_OK) {
        Log::Warning("GetTexmodHashCube: Failed to get texture description");
        return 0;
    }

    D3DLOCKED_RECT d3dlr;
    IDirect3DSurface9* pResolvedSurface = nullptr;

    // CRITICAL: Only hash the POSITIVE_X face to match gmod behavior!
    // gmod's uMod_IDirect3DCubeTexture9::GetHash() only hashes D3DCUBEMAP_FACE_POSITIVE_X
    if (cubeTexture->LockRect(D3DCUBEMAP_FACE_POSITIVE_X, 0, &d3dlr, nullptr, D3DLOCK_READONLY) != D3D_OK) {
        if (cubeTexture->GetCubeMapSurface(D3DCUBEMAP_FACE_POSITIVE_X, 0, &pResolvedSurface) != D3D_OK) {
            Log::Warning("GetTexmodHashCube: Failed to get cube map surface");
            return 0;
        }
        if (pResolvedSurface->LockRect(&d3dlr, nullptr, D3DLOCK_READONLY) != D3D_OK) {
            pResolvedSurface->Release();
            Log::Warning("GetTexmodHashCube: Failed to lock surface");
            return 0;
        }
    }

    // Calculate size based on actual pixel dimensions, not pitch
    const int bits_per_pixel = GetBitsPerPixel(desc.Format);
    const int total_size = (bits_per_pixel * desc.Width * desc.Height) / 8;
    const int bytes_per_pixel = bits_per_pixel / 8;
    const int row_size = desc.Width * bytes_per_pixel;

    std::vector<uint8_t> compact_data(total_size);
    size_t offset = 0;

    for (UINT y = 0; y < desc.Height; ++y) {
        const uint8_t* row = static_cast<const uint8_t*>(d3dlr.pBits) + y * d3dlr.Pitch;
        memcpy(compact_data.data() + offset, row, row_size);
        offset += row_size;
    }

    uint32_t hash = GetTexmodHash(reinterpret_cast<const char*>(compact_data.data()), compact_data.size());

    if (pResolvedSurface != nullptr) {
        pResolvedSurface->UnlockRect();
        pResolvedSurface->Release();
    }
    else {
        cubeTexture->UnlockRect(D3DCUBEMAP_FACE_POSITIVE_X, 0);
    }

    Log::Info("GetTexmodHashCube: Hash 0x%08X for cube texture (%dx%d, format %d)", hash, desc.Width, desc.Height, desc.Format);

    return hash;
}
// Bytes per 4x4 block for block-compressed formats, or 0 if not block compressed.
static UINT DxtBlockBytes(D3DFORMAT fmt)
{
    switch (fmt) {
        case D3DFMT_DXT1:
            return 8;
        case D3DFMT_DXT2:
        case D3DFMT_DXT3:
        case D3DFMT_DXT4:
        case D3DFMT_DXT5:
            return 16;
        default:
            return 0;
    }
}

static bool SafeCopyRows(uint8_t* dst, const uint8_t* src, size_t rows, size_t row_bytes, size_t pitch)
{
    return TryCatch([&] {
        for (size_t y = 0; y < rows; ++y) {
            memcpy(dst + y * row_bytes, src + y * pitch, row_bytes);
        }
    });
}

uint32_t Resources::GetTexmodHash(IDirect3DTexture9* texture)
{
    if (!texture) return 0;

    D3DSURFACE_DESC desc;
    if (FAILED(texture->GetLevelDesc(0, &desc))) return 0;

    D3DLOCKED_RECT d3dlr;
    if (FAILED(texture->LockRect(0, &d3dlr, nullptr, D3DLOCK_READONLY)) || !d3dlr.pBits || d3dlr.Pitch <= 0) {
        return 0;
    }
    const auto* bits = static_cast<const uint8_t*>(d3dlr.pBits);
    const size_t pitch = static_cast<size_t>(d3dlr.Pitch);

    uint32_t hash = 0;

    if (const UINT block = DxtBlockBytes(desc.Format)) {
        // Block-compressed: hash the blocks contiguously.
        const size_t blocks_wide = (desc.Width + 3) / 4;
        const size_t blocks_high = (desc.Height + 3) / 4;
        const size_t total_size = blocks_wide * blocks_high * block;
        if (total_size && total_size <= pitch * blocks_high) { // reject an implausibly small pitch
            std::vector<uint8_t> compact(total_size);
            if (SafeCopyRows(compact.data(), bits, 1, total_size, total_size)) {
                hash = GetTexmodHash(reinterpret_cast<const char*>(compact.data()), compact.size());
            }
        }
    }
    else {
        // Uncompressed: repack row-by-row, stripping the pitch padding.
        const int bits_per_pixel = GetBitsPerPixel(desc.Format);
        const size_t row_size = bits_per_pixel ? static_cast<size_t>(desc.Width) * (bits_per_pixel / 8) : 0;
        // row_size > pitch means a wrong/unknown format; skip rather than overrun.
        if (row_size && desc.Height && row_size <= pitch) {
            std::vector<uint8_t> compact(static_cast<size_t>(desc.Height) * row_size);
            if (SafeCopyRows(compact.data(), bits, desc.Height, row_size, pitch)) {
                hash = GetTexmodHash(reinterpret_cast<const char*>(compact.data()), compact.size());
            }
        }
    }

    texture->UnlockRect(0);
    return hash;
}

int Resources::GetBitsPerPixel(D3DFORMAT format)
{
    switch (format) {
        case D3DFMT_A8R8G8B8:
        case D3DFMT_X8R8G8B8:
        case D3DFMT_A8B8G8R8:
        case D3DFMT_X8B8G8R8:
        case D3DFMT_G16R16:
        case D3DFMT_A2R10G10B10:
        case D3DFMT_A2B10G10R10:
            return 32;
        case D3DFMT_R8G8B8:
            return 24;
        case D3DFMT_R5G6B5:
        case D3DFMT_X1R5G5B5:
        case D3DFMT_A1R5G5B5:
        case D3DFMT_A4R4G4B4:
        case D3DFMT_X4R4G4B4:
        case D3DFMT_A8R3G3B2:
        case D3DFMT_A8L8:
        case D3DFMT_L16:
        case D3DFMT_D16_LOCKABLE:
        case D3DFMT_D16:
        case D3DFMT_D15S1:
            return 16;
        case D3DFMT_A8:
        case D3DFMT_L8:
        case D3DFMT_P8:
        case D3DFMT_R3G3B2:
        case D3DFMT_A4L4:
            return 8;
        case D3DFMT_DXT1:
            return 4;
        case D3DFMT_DXT2:
        case D3DFMT_DXT3:
        case D3DFMT_DXT4:
        case D3DFMT_DXT5:
            return 8;
        default:
            return 32; // Default assumption
    }
}
uint32_t Resources::GetTexmodHash(const char* data, size_t size)
{
    // uMod format omits the final XOR that standard CRC32 applies, so invert the result.
    return ~CodeOptimiserModule::Crc32(data, size);
}
