#include "stdafx.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <utility>

#include <Logger.h>
#include <Module.h>
#include "GwDatModule.h"

#include "Resources.h"
#include <Utils/ItemDye.h>
#include <GWCA/Context/GameContext.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Utilities/Scanner.h>
#include <Utils/ArenaNetFileParser.h>
#include <Utils/GuildWarsFileServer.h>
#include <Utils/GwDat/AtexReader.h>
#include <Utils/GwDat/xentax.h>

#include <DirectXTex.h>

namespace {

    namespace Downloads {
        using State = GwDatModule::DownloadState;
        using Status = GwDatModule::DownloadStatus;
        using File = GwDatModule::DownloadedFile;
        using FilePtr = GwDatModule::DownloadedFilePtr;
        using Callback = GwDatModule::DownloadCallback;

        struct Request {
            State state = State::Pending;
            FilePtr file;
            Status status = Status::Success;
            std::vector<Callback> callbacks;
            uint64_t last_used = 0;
        };

        struct Completion {
            Callback callback;
            FilePtr file;
            Status status;
        };

        constexpr size_t maximum_cache_bytes = 128 * 1024 * 1024;
        constexpr size_t maximum_requests = 4096;
        std::mutex mutex;
        std::condition_variable_any wake;
        std::unordered_map<uint32_t, Request> requests;
        std::deque<uint32_t> pending;
        std::deque<uint32_t> native_pending;
        std::unordered_set<uint32_t> native_requested;
        std::deque<Completion> completions;
        std::jthread worker;
        std::atomic<bool> finished = true;
        bool accepting = false;
        size_t cache_bytes = 0;
        uint64_t usage_clock = 0;

        using SubmitFiles = uint32_t(__cdecl*)(uint32_t, const uint32_t*, uint32_t);
        SubmitFiles submit_files = nullptr;
        const uint32_t* downloads_disabled = nullptr;

        bool EvictCachedFile(uint32_t keep = 0)
        {
            auto oldest = requests.end();
            for (auto it = requests.begin(); it != requests.end(); ++it) {
                if (it->first != keep && it->second.state != State::Pending &&
                    (oldest == requests.end() || it->second.last_used < oldest->second.last_used))
                    oldest = it;
            }
            if (oldest == requests.end())
                return false;
            if (oldest->second.file)
                cache_bytes -= oldest->second.file->data.size();
            requests.erase(oldest);
            return true;
        }

        void RunWorker(std::stop_token stop)
        {
            WSADATA winsock{};
            const auto network_started = WSAStartup(MAKEWORD(2, 2), &winsock) == 0;
            auto revisions = std::unordered_map<uint32_t, uint32_t>{};
            auto downloaded = std::unordered_map<uint32_t, std::weak_ptr<const File>>{};
            while (!stop.stop_requested()) {
                uint32_t base_id;
                {
                    auto lock = std::unique_lock(mutex);
                    if (!wake.wait(lock, stop, [] { return !pending.empty(); }))
                        break;
                    base_id = pending.front();
                    pending.pop_front();
                }
                FilePtr file;
                auto status = network_started ? Status::Success : Status::NetworkError;
                if (status == Status::Success && revisions.empty()) {
                    std::vector<uint8_t> manifest;
                    // The client's reserved dependency-table alias pins downloads to its own asset revision.
                    status = GwDatModule::ReadFile(0x1001, manifest)
                        ? GuildWarsFileServer::ParseManifest(manifest, revisions) : Status::ManifestUnavailable;
                }
                if (status == Status::Success) {
                    const auto found = revisions.find(base_id);
                    const auto file_id = found == revisions.end() ? base_id : found->second;
                    file = downloaded[file_id].lock();
                    if (!file) {
                        auto result = std::make_shared<File>();
                        result->file_id = file_id;
                        status = GuildWarsFileServer::Download(file_id, result->data, stop);
                        if (status == Status::Success) {
                            file = std::move(result);
                            downloaded[file_id] = file;
                        }
                    }
                }
                {
                    const auto lock = std::scoped_lock(mutex);
                    if (stop.stop_requested())
                        break;
                    auto& request = requests.find(base_id)->second;
                    request.file = file;
                    request.status = status;
                    request.state = file ? State::Ready : State::Failed;
                    request.last_used = ++usage_clock;
                    if (file)
                        cache_bytes += file->data.size();
                    for (auto& callback : request.callbacks)
                        completions.push_back({std::move(callback), file, status});
                    request.callbacks.clear();
                    while (cache_bytes > maximum_cache_bytes && EvictCachedFile(base_id)) {}
                }
                if (status != Status::Success)
                    Log::Log("[file-server] File %u: %s", base_id, GuildWarsFileServer::StatusMessage(status));
            }
            if (network_started)
                WSACleanup();
            finished.store(true, std::memory_order_release);
        }
    }

    struct Vec2i {
        int x = 0;
        int y = 0;
    };

    // Decodes a DDS payload (raw or block-compressed) to tightly-packed A8R8G8B8.
    bool DecodeDdsToArgb(const uint8_t* bytes, size_t size, std::vector<uint32_t>& argb, Vec2i& dims)
    {
        DirectX::ScratchImage loaded;
        if (FAILED(DirectX::LoadFromDDSMemory(bytes, size, DirectX::DDS_FLAGS_NONE, nullptr, loaded)))
            return false;

        DirectX::ScratchImage converted;
        const auto& meta = loaded.GetMetadata();
        const auto hr = DirectX::IsCompressed(meta.format)
            ? DirectX::Decompress(loaded.GetImages(), loaded.GetImageCount(), meta, DXGI_FORMAT_B8G8R8A8_UNORM, converted)
            : DirectX::Convert(loaded.GetImages(), loaded.GetImageCount(), meta, DXGI_FORMAT_B8G8R8A8_UNORM,
                               DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr))
            return false;

        const DirectX::Image* img = converted.GetImage(0, 0, 0);
        if (!img || !img->width || !img->height)
            return false;

        dims.x = static_cast<int>(img->width);
        dims.y = static_cast<int>(img->height);
        argb.resize(img->width * img->height);
        for (size_t y = 0; y < img->height; ++y) {
            // B8G8R8A8 is byte-identical to D3DFMT_A8R8G8B8, so copy each row straight across.
            memcpy(&argb[y * img->width], img->pixels + y * img->rowPitch, img->width * 4);
        }
        return true;
    }

    // Decodes file_id to A8R8G8B8 (ATEX/ATTX, ffna inline DXT chunk, or DDS); stream_id picks a stream.
    bool DecodeTextureToArgb(uint32_t file_id, std::vector<uint32_t>& argb, Vec2i& dims, uint32_t stream_id = 0)
    {
        ArenaNetFileParser::GameAssetFile asset;
        if (!asset.readFromDat(file_id, stream_id))
            return false;

        uint8_t* image_bytes = asset.data.data();
        size_t image_size = asset.data.size();
        if (image_size < 4)
            return false;

        if (memcmp(image_bytes, "ffna", 4) == 0) {
            std::vector<uint8_t> icon;
            if (!GuildWarsFileServer::ReadStream(asset.data, 1, icon))
                return false;
            asset.data = std::move(icon);
            image_bytes = asset.data.data();
            image_size = asset.data.size();
            if (image_size < 4)
                return false;
        }

        if (memcmp(image_bytes, "DDS", 3) == 0)
            return DecodeDdsToArgb(image_bytes, image_size, argb, dims);

        if (memcmp(image_bytes, "ATEX", 4) != 0 && memcmp(image_bytes, "ATTX", 4) != 0)
            return false;

        const DatTexture tex = ProcessImageFile(image_bytes, static_cast<int>(image_size));
        if (tex.width <= 0 || tex.height <= 0 || tex.rgba_data.empty())
            return false;

        dims.x = tex.width;
        dims.y = tex.height;
        // The decoder's RGBA is really B8G8R8A8 in memory, matching D3DFMT_A8R8G8B8, so copy as-is.
        argb.resize(static_cast<size_t>(tex.width) * tex.height);
        for (size_t i = 0; i < argb.size() && i < tex.rgba_data.size(); ++i)
            argb[i] = tex.rgba_data[i].dw;
        return true;
    }

    IDirect3DTexture9* MakeTextureFromArgb(IDirect3DDevice9* device, const std::vector<uint32_t>& argb, const Vec2i& dims, const D3DFORMAT format)
    {
        if (!device || dims.x <= 0 || dims.y <= 0 || argb.size() < static_cast<size_t>(dims.x) * dims.y)
            return nullptr;

        IDirect3DTexture9* tex = nullptr;
        if (device->CreateTexture(dims.x, dims.y, 1, 0, format, D3DPOOL_MANAGED, &tex, 0) != D3D_OK)
            return nullptr;

        D3DLOCKED_RECT rect;
        if (tex->LockRect(0, &rect, 0, D3DLOCK_DISCARD) != D3D_OK) {
            tex->Release();
            return nullptr;
        }
        const uint32_t* srcdata = argb.data();
        for (int y = 0; y < dims.y; y++) {
            const auto row = static_cast<uint8_t*>(rect.pBits) + y * rect.Pitch;
            if (format == D3DFMT_A8)
                std::transform(srcdata, srcdata + dims.x, row, [](const uint32_t pixel) { return static_cast<uint8_t>(pixel >> 24); });
            else
                memcpy(row, srcdata, dims.x * 4);
            srcdata += dims.x;
        }
        tex->UnlockRect(0);
        return tex;
    }

    // Item icon to A8R8G8B8: stream 1 base, stream 0xc dye mask. Masked pixels are recoloured with GW's dye colour transform.
    // A few items store their icon at stream 0 instead of stream 1 (standalone, or an ffna model's inline texture); undyeable, no stream 0xc mask for it.
    bool DecodeItemToArgb(uint32_t file_id, const ItemDye::Transform* transform, std::vector<uint32_t>& base, Vec2i& dims)
    {
        if (!file_id)
            return false;
        const bool has_icon_stream = DecodeTextureToArgb(file_id, base, dims, 1);
        if (!has_icon_stream && !DecodeTextureToArgb(file_id, base, dims, 0))
            return false;
        if (!dims.x || !dims.y)
            return false;
        if (!has_icon_stream)
            return true;

        if (!transform)
            return true;
        const ItemDye::Transform& m = *transform;

        std::vector<uint32_t> mask;
        Vec2i mask_dims;
        if (DecodeTextureToArgb(file_id, mask, mask_dims, 0xc) &&
            mask_dims.x == dims.x && mask_dims.y == dims.y && mask.size() == base.size()) {
            const auto clamp8 = [](float v) -> uint32_t {
                return static_cast<uint32_t>(std::clamp(static_cast<int>(std::nearbyint(v)), 0, 255));
            };
            for (size_t i = 0; i < base.size(); ++i) {
                const float m_strength = (mask[i] & 0xFF) / 255.0f; // DXTA mask is greyscale; any channel is the strength
                const uint32_t c = base[i];
                const float r = ((c >> 16) & 0xFF) / 255.0f;
                const float g = ((c >> 8) & 0xFF) / 255.0f;
                const float b = (c & 0xFF) / 255.0f;
                float out[3];
                for (int k = 0; k < 3; ++k) {
                    out[k] = std::clamp(m[k][0] * r + m[k][1] * g + m[k][2] * b + m[k][3], 0.0f, 1.0f);
                }
                const auto mix = [&](float base_c, float dyed) -> uint32_t {
                    return clamp8(base_c * (1.0f - m_strength) + dyed * m_strength);
                };
                const uint32_t R = mix(r * 255.0f, out[0] * 255.0f);
                const uint32_t G = mix(g * 255.0f, out[1] * 255.0f);
                const uint32_t B = mix(b * 255.0f, out[2] * 255.0f);
                base[i] = (c & 0xFF000000) | (R << 16) | (G << 8) | B;
            }
        }
        return true;
    }

    bool DecodeGreyscaleToArgb(uint32_t file_id, std::vector<uint32_t>& argb, Vec2i& dims)
    {
        if (!file_id || !DecodeTextureToArgb(file_id, argb, dims) || !dims.x || !dims.y)
            return false;
        for (uint32_t& c : argb) {
            const uint8_t r = (c >> 16) & 0xFF;
            const uint8_t g = (c >> 8) & 0xFF;
            const uint8_t b = c & 0xFF;
            const uint8_t a = (c >> 24) & 0xFF;
            const uint8_t grey = static_cast<uint8_t>(r * 0.299f + g * 0.587f + b * 0.114f);
            c = (a << 24) | (grey << 16) | (grey << 8) | grey;
        }
        return true;
    }

    void ShrinkAlpha(std::vector<uint32_t>& argb, Vec2i& dims, const int max_size)
    {
        if (std::ranges::all_of(argb, [](const uint32_t pixel) { return pixel >> 24 == 0xff; })) {
            argb = {0xff000000};
            dims = {1, 1};
            return;
        }
        while (std::max(dims.x, dims.y) > max_size) {
            const Vec2i half = {std::max(dims.x / 2, 1), std::max(dims.y / 2, 1)};
            std::vector<uint32_t> shrunk(static_cast<size_t>(half.x) * half.y);
            for (auto y = 0; y < half.y; ++y) {
                for (auto x = 0; x < half.x; ++x) {
                    const auto alpha = [&](const int a, const int b) { return argb[static_cast<size_t>(std::min(b, dims.y - 1)) * dims.x + std::min(a, dims.x - 1)] >> 24; };
                    const auto sum = alpha(x * 2, y * 2) + alpha(x * 2 + 1, y * 2) + alpha(x * 2, y * 2 + 1) + alpha(x * 2 + 1, y * 2 + 1);
                    shrunk[static_cast<size_t>(y) * half.x + x] = (sum + 2) / 4 << 24;
                }
            }
            argb = std::move(shrunk);
            dims = half;
        }
    }

    struct GwImg {
        D3DFORMAT m_format = D3DFMT_A8R8G8B8;
        clock_t m_last_used = 0;
        Vec2i m_dims;
        IDirect3DTexture9* m_tex = nullptr;
        bool m_pending = false;
        bool m_completed = false;
        ~GwImg()
        {
            if (m_tex)
                m_tex->Release();
        }
    };

    bool WantsDecode(const GwImg* img) { return !img->m_tex && !img->m_pending; }

    bool HasFailed(const GwImg* img) { return img->m_completed && !img->m_tex; }

    using DecodeFn = std::function<bool(std::vector<uint32_t>&, Vec2i&)>;

    struct DeferredDecode {
        std::shared_ptr<GwImg> image;
        DecodeFn decode;
        uint32_t file_id;
        bool awaiting_file;
    };

    thread_local bool awaiting_download = false;
    std::atomic<bool> stopping = false;
    std::mutex deferred_mutex;
    std::vector<DeferredDecode> deferred_decodes;
    std::atomic<size_t> deferred_count{0};
    std::atomic<bool> deferred_retry_in_flight{false};

    void RunDecode(const std::shared_ptr<GwImg>& img, const DecodeFn& decode, uint32_t file_id)
    {
        if (stopping.load(std::memory_order_acquire))
            return;
        std::vector<uint32_t> argb;
        Vec2i dims;
        awaiting_download = false;
        const bool ok = decode(argb, dims) && dims.x > 0 && dims.y > 0;
        if (stopping.load(std::memory_order_acquire))
            return;
        if (awaiting_download || (!ok && !GwDatModule::IsLoaded())) {
            std::scoped_lock lock(deferred_mutex);
            if (stopping.load(std::memory_order_acquire))
                return;
            deferred_decodes.push_back({img, decode, file_id, awaiting_download});
            deferred_count.store(deferred_decodes.size(), std::memory_order_release);
            return;
        }
        Resources::Instance().EnqueueDxTask([img, argb, dims, ok](IDirect3DDevice9* device) {
            if (stopping.load(std::memory_order_acquire))
                return;
            if (ok)
                img->m_tex = MakeTextureFromArgb(device, argb, dims, img->m_format);
            img->m_dims = dims;
            img->m_completed = true;
        });
    }

    void QueueDecode(std::shared_ptr<GwImg> img, DecodeFn decode, uint32_t file_id)
    {
        img->m_pending = true;
        Resources::Instance().EnqueueWorkerTask([img = std::move(img), decode = std::move(decode), file_id] {
            RunDecode(img, decode, file_id);
        });
    }

    // Keyed by (stream_id << 32 | file_id) so different streams of one file cache separately.
    uint64_t TextureKey(uint32_t file_id, uint32_t stream_id) { return (static_cast<uint64_t>(stream_id) << 32) | file_id; }

    constexpr clock_t texture_idle_ms = 30000;
    constexpr clock_t texture_sweep_ms = 5000;
    clock_t last_texture_sweep = 0;
    std::mutex textures_mutex;
    std::map<uint64_t, std::shared_ptr<GwImg>> textures_by_file_id;
    std::map<uint32_t, std::shared_ptr<GwImg>> greyscale_textures_by_file_id;
    std::map<std::tuple<uint32_t, uint32_t>, std::shared_ptr<GwImg>> item_images_by_file_id;
    std::map<std::tuple<uint32_t, uint32_t, uint32_t>, std::shared_ptr<GwImg>> texture_cells_by_file_id;
    std::map<std::tuple<uint32_t, uint32_t>, std::shared_ptr<GwImg>> alpha_textures_by_file_id;

    void ForEachTextureMap(auto&& action)
    {
        action(textures_by_file_id);
        action(greyscale_textures_by_file_id);
        action(item_images_by_file_id);
        action(texture_cells_by_file_id);
        action(alpha_textures_by_file_id);
    }

    void EvictIdleTextures()
    {
        const auto lock = std::scoped_lock(textures_mutex);
        ForEachTextureMap([](auto& map) {
            std::erase_if(map, [](const auto& entry) {
                const auto& img = entry.second;
                if (img.use_count() > 1)
                    img->m_last_used = TIMER_INIT();
                return img.use_count() == 1 && TIMER_DIFF(img->m_last_used) > texture_idle_ms;
            });
        });
    }

    template <typename Map, typename Key>
    const std::shared_ptr<GwImg>& GetOrCreate(Map& map, Key key)
    {
        std::shared_ptr<GwImg>& slot = map[key];
        if (!slot)
            slot = std::make_shared<GwImg>();
        slot->m_last_used = TIMER_INIT();
        return slot;
    }
} // namespace

bool GwDatModule::FetchFile(uint32_t base_file_id, DownloadCallback callback)
{
    using namespace Downloads;
    const auto lock = std::scoped_lock(mutex);
    if (!accepting || base_file_id <= 0x1fff || base_file_id >= 0x80000000)
        return false;
    auto found = requests.find(base_file_id);
    if (found == requests.end()) {
        if (requests.size() >= maximum_requests && !EvictCachedFile())
            return false;
        found = requests.emplace(base_file_id, Request{}).first;
        pending.push_back(base_file_id);
        if (native_requested.insert(base_file_id).second)
            native_pending.push_back(base_file_id);
        wake.notify_one();
    }
    auto& request = found->second;
    request.last_used = ++usage_clock;
    if (callback) {
        if (request.state == State::Pending)
            request.callbacks.push_back(std::move(callback));
        else
            completions.push_back({std::move(callback), request.file, request.status});
    }
    return true;
}

GwDatModule::DownloadState GwDatModule::GetDownloadedFile(uint32_t base_file_id, DownloadedFilePtr& file)
{
    using namespace Downloads;
    const auto lock = std::scoped_lock(mutex);
    file.reset();
    if (!accepting)
        return State::Failed;
    const auto found = requests.find(base_file_id);
    if (found == requests.end())
        return State::NotRequested;
    found->second.last_used = ++usage_clock;
    file = found->second.file;
    return found->second.state;
}

GwTexture GwDatModule::LoadGreyscaleTextureFromFileId(uint32_t file_id)
{
    const auto lock = std::scoped_lock(textures_mutex);
    const auto& img = GetOrCreate(greyscale_textures_by_file_id, file_id);
    if (WantsDecode(img.get()))
        QueueDecode(img, [file_id](std::vector<uint32_t>& argb, Vec2i& dims) {
            return DecodeGreyscaleToArgb(file_id, argb, dims);
        }, file_id);
    return {img, &img->m_tex};
}

bool GwDatModule::DecodeTexture(const uint32_t file_id, std::vector<uint32_t>* argb, uint32_t* width, uint32_t* height)
{
    Vec2i dims;
    if (!file_id || !DecodeTextureToArgb(file_id, *argb, dims) || dims.x <= 0 || dims.y <= 0) return false;
    *width = static_cast<uint32_t>(dims.x);
    *height = static_cast<uint32_t>(dims.y);
    return true;
}

GwTexture GwDatModule::LoadTextureFromFileId(uint32_t file_id, uint32_t stream_id)
{
    const auto lock = std::scoped_lock(textures_mutex);
    const auto& img = GetOrCreate(textures_by_file_id, TextureKey(file_id, stream_id));
    if (WantsDecode(img.get()))
        QueueDecode(img, [file_id, stream_id](std::vector<uint32_t>& argb, Vec2i& dims) {
            return DecodeTextureToArgb(file_id, argb, dims, stream_id);
        }, file_id);
    return {img, &img->m_tex};
}

GwTexture GwDatModule::LoadAlphaTextureFromFileId(uint32_t file_id, uint32_t max_size)
{
    const auto lock = std::scoped_lock(textures_mutex);
    const auto& img = GetOrCreate(alpha_textures_by_file_id, std::make_tuple(file_id, max_size));
    if (WantsDecode(img.get())) {
        img->m_format = D3DFMT_A8;
        QueueDecode(img, [file_id, max_size](std::vector<uint32_t>& argb, Vec2i& dims) {
            if (!DecodeTextureToArgb(file_id, argb, dims))
                return false;
            ShrinkAlpha(argb, dims, static_cast<int>(max_size));
            return true;
        }, file_id);
    }
    return {img, &img->m_tex};
}

GwTexture GwDatModule::LoadTextureCellFromFileId(uint32_t file_id, uint32_t cell_index, uint32_t cell_size)
{
    const auto key = std::make_tuple(file_id, cell_index, cell_size);
    const auto lock = std::scoped_lock(textures_mutex);
    const auto& img = GetOrCreate(texture_cells_by_file_id, key);
    if (WantsDecode(img.get()))
        QueueDecode(img, [file_id, cell_index, cell_size](std::vector<uint32_t>& argb, Vec2i& dims) {
            std::vector<uint32_t> sheet;
            Vec2i sheet_dims;
            const auto x0 = static_cast<int>(cell_index * cell_size);
            const auto size = static_cast<int>(cell_size);
            if (!DecodeTextureToArgb(file_id, sheet, sheet_dims) || x0 + size > sheet_dims.x || size > sheet_dims.y)
                return false;
            argb.resize(static_cast<size_t>(size) * size);
            for (int y = 0; y < size; y++)
                std::copy_n(sheet.begin() + static_cast<size_t>(y) * sheet_dims.x + x0, size, argb.begin() + static_cast<size_t>(y) * size);
            dims = {size, size};
            return true;
        }, file_id);
    return {img, &img->m_tex};
}

GwTexture GwDatModule::LoadItemImage(uint32_t model_file_id, const GW::DyeInfo& dye, bool* failed_out)
{
    static_assert(sizeof(GW::DyeInfo) <= sizeof(uint32_t), "DyeInfo must fit one key word");
    uint32_t dye_bits = 0;
    std::memcpy(&dye_bits, &dye, sizeof(dye));
    const auto key = std::make_tuple(model_file_id, dye_bits);
    const auto lock = std::scoped_lock(textures_mutex);
    const auto& img = GetOrCreate(item_images_by_file_id, key);
    if (WantsDecode(img.get()))
        QueueDecode(img, [model_file_id, dye](std::vector<uint32_t>& argb, Vec2i& dims) {
            ItemDye::Transform transform;
            const bool has_transform = ItemDye::ComputeTransform(dye, transform);
            return DecodeItemToArgb(model_file_id, has_transform ? &transform : nullptr, argb, dims);
        }, model_file_id);
    if (failed_out)
        *failed_out = HasFailed(img.get());
    return {img, &img->m_tex};
}



void GwDatModule::SaveTextureFromFileIdToFile(uint32_t file_id, const std::filesystem::path& file_path)
{
    std::vector<uint32_t> argb;
    Vec2i dims;
    if (!file_id || !DecodeTextureToArgb(file_id, argb, dims) || dims.x <= 0 || dims.y <= 0)
        return;

    // Decoded pixels are A8R8G8B8 (D3D byte order is BGRA).
    DirectX::Image src = {};
    src.width = dims.x;
    src.height = dims.y;
    src.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    src.rowPitch = static_cast<size_t>(dims.x) * 4;
    src.slicePitch = src.rowPitch * dims.y;
    src.pixels = reinterpret_cast<uint8_t*>(argb.data());
    DirectX::ScratchImage scratch;
    if (!SUCCEEDED(scratch.InitializeFromImage(src)))
        return;

    // BC1 encodes color better than BC3, so prefer it unless real alpha must be preserved.
    const auto target = scratch.IsAlphaAllOpaque() ? DXGI_FORMAT_BC1_UNORM : DXGI_FORMAT_BC3_UNORM;
    DirectX::ScratchImage compressed;
    if (SUCCEEDED(DirectX::Compress(src, target, DirectX::TEX_COMPRESS_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, compressed)))
        DirectX::SaveToDDSFile(compressed.GetImages(), compressed.GetImageCount(), compressed.GetMetadata(), DirectX::DDS_FLAGS_NONE, file_path.c_str());
}

bool GwDatModule::ReadDatFile(const wchar_t* file_name, std::vector<uint8_t>* bytes_out, uint32_t stream_id)
{
    if (!(file_name && *file_name && bytes_out))
        return false;
    const uint32_t file_id = ArenaNetFileParser::FileHashToFileId(file_name);
    return file_id && ReadFile(file_id, *bytes_out, stream_id);
}

void GwDatModule::Initialize()
{
    using namespace Downloads;
    ToolboxModule::Initialize();
    stopping.store(false, std::memory_order_release);
    const auto assertion = GW::Scanner::FindAssertion("DnApi.cpp", "count && DownloadIsEnabled()", 0, 0);
    const auto function = assertion ? GW::Scanner::ToFunctionStart(assertion) : 0;
    const auto guard = function ? GW::Scanner::FindInRange("\x83\x3d????\x00", "xx????x", 2, function, function + 0x30) : 0;
    if (guard) {
        uintptr_t address = 0;
        memcpy(&address, reinterpret_cast<const void*>(guard), sizeof(address));
        if (GW::Scanner::IsValidPtr(address)) {
            downloads_disabled = reinterpret_cast<const uint32_t*>(address);
            submit_files = reinterpret_cast<SubmitFiles>(function);
        }
    }
    if (!submit_files)
        Log::Log("[file-server] Client download submission unavailable; standalone downloads remain enabled");
    {
        const auto lock = std::scoped_lock(mutex);
        accepting = true;
        finished.store(false, std::memory_order_release);
        worker = std::jthread(RunWorker);
    }
}

void GwDatModule::SignalTerminate()
{
    stopping.store(true, std::memory_order_release);
    {
        using namespace Downloads;
        const auto lock = std::scoped_lock(mutex);
        accepting = false;
        worker.request_stop();
        wake.notify_all();
        pending.clear();
        native_pending.clear();
        completions.clear();
    }
    {
        std::scoped_lock lock(deferred_mutex);
        deferred_decodes.clear();
        deferred_count.store(0, std::memory_order_release);
    }
}

bool GwDatModule::CanTerminate()
{
    return Downloads::finished.load(std::memory_order_acquire);
}

void GwDatModule::Terminate()
{
    using namespace Downloads;
    if (worker.joinable())
        worker.join();
    {
        const auto lock = std::scoped_lock(mutex);
        requests.clear();
        native_requested.clear();
        cache_bytes = 0;
    }
    submit_files = nullptr;
    downloads_disabled = nullptr;
    {
        const auto lock = std::scoped_lock(textures_mutex);
        ForEachTextureMap([](auto& map) {
            for (const auto& img : map | std::views::values) {
                if (img->m_tex)
                    img->m_tex->Release();
                img->m_tex = nullptr;
            }
            map.clear();
        });
    }
    ToolboxModule::Terminate();
}

// ============================================================================
// Archive reader: map the client's on-disk Gw.dat once, parse its MFT, read + decompress by file id.
// ============================================================================
namespace {
    const uint8_t kDatMagic[4] = {0x33, 0x41, 0x4e, 0x1a}; // "3ANa"
    constexpr size_t kMaxView = 0x800000;                  // cap each mapped window at 8 MB

    DWORD AllocationGranularity()
    {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        return si.dwAllocationGranularity;
    }

    // Read via mapped views, never ReadFile: the client's dat handle is bound to its I/O port.
    bool ReadAt(HANDLE mapping, int64_t offset, void* buffer, size_t count)
    {
        if (!mapping)
            return false;
        static const DWORD gran = AllocationGranularity();
        auto* dst = static_cast<uint8_t*>(buffer);
        while (count > 0) {
            const int64_t base = offset - (offset % gran);
            const size_t delta = static_cast<size_t>(offset - base);
            const size_t chunk = count < kMaxView ? count : kMaxView;
            void* view = MapViewOfFile(mapping, FILE_MAP_READ,
                                       static_cast<DWORD>((static_cast<uint64_t>(base) >> 32) & 0xFFFFFFFF),
                                       static_cast<DWORD>(base & 0xFFFFFFFF), delta + chunk);
            if (!view)
                return false;
            memcpy(dst, static_cast<uint8_t*>(view) + delta, chunk);
            UnmapViewOfFile(view);
            dst += chunk;
            offset += static_cast<int64_t>(chunk);
            count -= chunk;
        }
        return true;
    }

    // Full DOS path of a handle (empty on failure); length-sized so installs past MAX_PATH resolve.
    std::wstring HandlePath(HANDLE file)
    {
        const DWORD needed = GetFinalPathNameByHandleW(file, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!needed)
            return {};
        std::wstring path(needed, L'\0');
        const DWORD n = GetFinalPathNameByHandleW(file, path.data(), needed, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!n || n >= needed)
            return {};
        path.resize(n);
        return path;
    }

    // Whole-file read-only mapping, or nullptr unless the contents start with the 3ANa magic.
    HANDLE MapDat(HANDLE file)
    {
        const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!mapping)
            return nullptr;
        void* head = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(kDatMagic));
        const bool is_dat = head && memcmp(head, kDatMagic, sizeof(kDatMagic)) == 0;
        if (head)
            UnmapViewOfFile(head);
        if (is_dat)
            return mapping;
        CloseHandle(mapping);
        return nullptr;
    }

    // NtQuerySystemInformation(SystemExtendedHandleInformation) enumerates our real open handles.
    constexpr ULONG kSystemExtendedHandleInformation = 64;
    constexpr ULONG kStatusInfoLengthMismatch = 0xC0000004UL;

    struct SystemHandleEntryEx {
        void* Object;
        ULONG_PTR UniqueProcessId;
        ULONG_PTR HandleValue;
        ULONG GrantedAccess;
        USHORT CreatorBackTraceIndex;
        USHORT ObjectTypeIndex;
        ULONG HandleAttributes;
        ULONG Reserved;
    };
    struct SystemHandleInfoEx {
        ULONG_PTR NumberOfHandles;
        ULONG_PTR Reserved;
        SystemHandleEntryEx Handles[1];
    };
    using NtQuerySystemInformation_t = LONG(__stdcall*)(ULONG, void*, ULONG, ULONG*);

    std::vector<uint8_t> QueryProcessHandles()
    {
        const auto NtQuerySystemInformation = GetModuleFunctionW<NtQuerySystemInformation_t>(L"ntdll.dll", "NtQuerySystemInformation");
        if (!NtQuerySystemInformation)
            return {};

        std::vector<uint8_t> buffer(0x10000);
        for (;;) {
            ULONG needed = 0;
            const LONG status = NtQuerySystemInformation(kSystemExtendedHandleInformation, buffer.data(),
                                                         static_cast<ULONG>(buffer.size()), &needed);
            if (static_cast<ULONG>(status) == kStatusInfoLengthMismatch) {
                buffer.resize(needed ? needed + 0x10000 : buffer.size() * 2);
                continue;
            }
            if (status != 0)
                return {};
            return buffer;
        }
    }
} // namespace

bool GwDatModule::EnsureLoaded()
{
    if (m_loaded.load(std::memory_order_acquire))
        return true;
    std::scoped_lock<std::mutex> lock(m_load_mutex);
    if (!m_loaded.load(std::memory_order_relaxed) && ParseIndex())
        m_loaded.store(true, std::memory_order_release);
    return m_loaded.load(std::memory_order_relaxed);
}

bool GwDatModule::IsLoaded()
{
    return Instance().m_loaded.load(std::memory_order_acquire);
}

void GwDatModule::Update(float)
{
    if (TIMER_DIFF(last_texture_sweep) > texture_sweep_ms) {
        last_texture_sweep = TIMER_INIT();
        Resources::Instance().EnqueueDxTask([](IDirect3DDevice9*) { EvictIdleTextures(); });
    }
    {
        using namespace Downloads;
        std::deque<Completion> ready;
        std::vector<uint32_t> client_files;
        {
            const auto lock = std::scoped_lock(mutex);
            if (!accepting)
                return;
            for (size_t i = 0; i < 32 && !completions.empty(); ++i) {
                ready.push_back(std::move(completions.front()));
                completions.pop_front();
            }
            if (submit_files && downloads_disabled && !*downloads_disabled && GW::GetGameContext() && GW::Map::GetIsMapLoaded()) {
                for (size_t i = 0; i < 16 && !native_pending.empty(); ++i) {
                    client_files.push_back(native_pending.front());
                    native_pending.pop_front();
                }
            }
        }
        if (!client_files.empty())
            submit_files(static_cast<uint32_t>(client_files.size()), client_files.data(), 0);
        for (auto& completion : ready)
            completion.callback(std::move(completion.file), completion.status);
    }
    if (stopping.load(std::memory_order_acquire) || !deferred_count.load(std::memory_order_acquire))
        return;
    if (deferred_retry_in_flight.load(std::memory_order_acquire))
        return;
    static ULONGLONG next_retry_ms = 0;
    const ULONGLONG now = GetTickCount64();
    if (now < next_retry_ms)
        return;
    next_retry_ms = now + (IsLoaded() ? 200 : 2000);
    deferred_retry_in_flight.store(true, std::memory_order_release);
    Resources::Instance().EnqueueWorkerTask([this] {
        if (!stopping.load(std::memory_order_acquire) && EnsureLoaded()) {
            std::vector<DeferredDecode> retry;
            {
                std::scoped_lock lock(deferred_mutex);
                retry.swap(deferred_decodes);
                deferred_count.store(0, std::memory_order_release);
            }
            for (auto& entry : retry) {
                DownloadedFilePtr file;
                if (entry.awaiting_file && GetDownloadedFile(entry.file_id, file) == DownloadState::Pending) {
                    const auto lock = std::scoped_lock(deferred_mutex);
                    if (!stopping.load(std::memory_order_acquire)) {
                        deferred_decodes.push_back(std::move(entry));
                        deferred_count.store(deferred_decodes.size(), std::memory_order_release);
                    }
                }
                else {
                    RunDecode(entry.image, entry.decode, entry.file_id);
                }
            }
        }
        deferred_retry_in_flight.store(false, std::memory_order_release);
    });
}

bool GwDatModule::AcquireMappingInto(void*& out_mapping, long long& out_size)
{
    // The client holds Gw.dat exclusively, so we locate its open handle and map that instead.
    const std::vector<uint8_t> snapshot = QueryProcessHandles();
    if (snapshot.empty()) {
        // Scan failed (NtQuerySystemInformation blocked, usually AV/anti-cheat); flag for the diagnostic.
        m_handle_enum_failed.store(true, std::memory_order_release);
        return false;
    }
    m_handle_enum_failed.store(false, std::memory_order_release);
    const auto* info = reinterpret_cast<const SystemHandleInfoEx*>(snapshot.data());
    const ULONG_PTR pid = GetCurrentProcessId();
    for (ULONG_PTR i = 0; i < info->NumberOfHandles; ++i) {
        const SystemHandleEntryEx& entry = info->Handles[i];
        if (entry.UniqueProcessId != pid)
            continue;
        const HANDLE h = reinterpret_cast<HANDLE>(entry.HandleValue);
        if (GetFileType(h) != FILE_TYPE_DISK)
            continue;
        const std::wstring path = HandlePath(h);
        if (path.empty())
            continue;
        if (!path.ends_with(L".dat") && !path.ends_with(L".snapshot"))
            continue;
        const HANDLE mapping = MapDat(h);
        if (!mapping)
            continue;
        LARGE_INTEGER sz;
        if (!GetFileSizeEx(h, &sz))
            continue;
        if (sz.QuadPart < 1024 * 1024 * 100)
            continue; // Gw.dat is always > 100 MB; ignore small .dat files (e.g. the Steam overlay's .dat)
        out_size = sz.QuadPart;
        out_mapping = mapping;
        return true;
    }
    return false;
}

// Reads the header + MFT + hash list from `mapping` into fresh temporaries (untouched on failure).
bool GwDatModule::ParseFrom(void* mapping_v, long long file_size, std::vector<MftEntry>& slots,
                             std::unordered_map<uint32_t, int>& fileid_to_slot)
{
    const HANDLE mapping = reinterpret_cast<HANDLE>(mapping_v);
    MainHeader head = {};
    if (!ReadAt(mapping, 0, &head, sizeof(head)))
        return false;
    if (memcmp(head.id, kDatMagic, sizeof(kDatMagic)) != 0) // "3ANa" archive magic
        return false;

    MftHeader mft_head = {};
    if (!ReadAt(mapping, head.mft_offset, &mft_head, sizeof(mft_head)))
        return false;
    if (mft_head.entry_count <= 16 || file_size <= head.mft_offset)
        return false;

    // Copy the whole 24-byte-per-slot MFT out in one pass rather than mapping a view per 600k+ entry.
    const int64_t table_bytes = static_cast<int64_t>(mft_head.entry_count) * 24;
    const int64_t avail = file_size - head.mft_offset;
    const size_t read_bytes = static_cast<size_t>(table_bytes < avail ? table_bytes : avail);
    if (read_bytes < static_cast<size_t>(17 * 24))
        return false;
    std::vector<uint8_t> table(read_bytes);
    if (!ReadAt(mapping, head.mft_offset, table.data(), read_bytes))
        return false;
    const int slot_count = static_cast<int>(read_bytes / 24);

    // Keep every physical slot: the game addresses a file as base_slot + stream_id.
    slots.resize(static_cast<size_t>(slot_count));
    memcpy(slots.data(), table.data(), static_cast<size_t>(slot_count) * 24);

    // Hash list is MFT[1] = slot 2 (slot 0 is the header, slots 1..15 reserved).
    const MftEntry& hash_list = slots[2];
    std::vector<MftExpansion> mftx;
    const int expansion_count = hash_list.size / static_cast<int>(sizeof(MftExpansion));
    mftx.resize(static_cast<size_t>(expansion_count));
    if (expansion_count > 0 && !ReadAt(mapping, hash_list.offset, mftx.data(),
                                       expansion_count * sizeof(MftExpansion)))
        return false;

    // Map each file id to its base slot; reserve + index rather than range-for to avoid rehashing and debug-iterator overhead on this ~150k+ entry table.
    fileid_to_slot.reserve(static_cast<size_t>(expansion_count));
    for (int i = 0; i < expansion_count; ++i) {
        const MftExpansion& e = mftx[static_cast<size_t>(i)];
        if (e.file_offset >= 16 && e.file_offset < slot_count)
            fileid_to_slot[static_cast<uint32_t>(e.file_number)] = e.file_offset;
    }
    return !fileid_to_slot.empty();
}

bool GwDatModule::ParseIndex()
{
    // First load only (under m_load_mutex, before any reads): map once and parse straight into members. We
    // don't re-map/re-parse afterwards - whatever the dat holds when first touched is what we can read.
    void* mapping = nullptr;
    long long size = 0;
    if (!AcquireMappingInto(mapping, size))
        return false;
    if (!ParseFrom(mapping, size, m_slots, m_fileid_to_slot)) {
        CloseHandle(reinterpret_cast<HANDLE>(mapping));
        m_slots.clear();
        m_fileid_to_slot.clear();
        return false;
    }
    m_mapping = mapping;
    return true;
}

bool GwDatModule::ReadRaw(uint32_t file_id, uint32_t stream_id, std::vector<uint8_t>& input, bool& compressed, bool& file_known, bool& payload_missing)
{
    file_known = false;
    payload_missing = false;
    const auto found = m_fileid_to_slot.find(file_id);
    if (found == m_fileid_to_slot.end())
        return false;
    file_known = true;
    int idx = found->second;
    const MftEntry* e = nullptr;
    for (int guard = 0; guard < 256; ++guard) {
        if (idx < 16 || idx >= static_cast<int>(m_slots.size()))
            return false;
        const MftEntry& candidate = m_slots[static_cast<size_t>(idx)];
        if (candidate.c == stream_id) {
            e = &candidate;
            break;
        }
        idx = candidate.id;
        if (idx <= 0)
            return false;
    }
    if (!e)
        return false;
    if (!e->b || e->size <= 0) {
        payload_missing = true;
        return false;
    }

    input.resize(static_cast<size_t>(e->size));
    compressed = e->a != 0;
    if (ReadAt(reinterpret_cast<HANDLE>(m_mapping), e->offset, input.data(), static_cast<size_t>(e->size)))
        return true;
    payload_missing = true;
    return false;
}

bool GwDatModule::MissingDatData()
{
    return Instance().m_missing_data.load(std::memory_order_relaxed);
}

bool GwDatModule::ReadFile(uint32_t file_id, std::vector<uint8_t>& out, uint32_t stream_id)
{
    auto& self = Instance();
    out.clear();
    if (!self.EnsureLoaded()) {
        // Only warn about the AV/anti-cheat case; a not-yet-open handle is transient and retries silently.
        if (self.m_handle_enum_failed.load(std::memory_order_acquire)) {
            static std::once_flag warned;
            std::call_once(warned, [] {
                Log::Warning("GWToolbox can't read Gw.dat: it was blocked from listing its own file handles, "
                             "usually by anti-virus or anti-cheat. In-game images won't load until it's allowed.");
            });
        }
        return false;
    }
    if (!file_id)
        return false;

    std::vector<uint8_t> input;
    bool compressed = false;
    bool file_known = false;
    bool payload_missing = false;
    if (!self.ReadRaw(file_id, stream_id, input, compressed, file_known, payload_missing)) {
        if (stream_id && file_known && !payload_missing) {
            std::vector<uint8_t> source;
            if (ReadFile(file_id, source, 0))
                return GuildWarsFileServer::ReadStream(source, stream_id, out);
        }
        if (file_id <= 0x1fff || (stream_id != 0 && stream_id != 1 && stream_id != 0xc))
            return false;
        DownloadedFilePtr file;
        auto state = GetDownloadedFile(file_id, file);
        if (state == DownloadState::NotRequested) {
            if (!FetchFile(file_id))
                return false;
            state = GetDownloadedFile(file_id, file);
        }
        if (state == DownloadState::Ready)
            return GuildWarsFileServer::ReadStream(file->data, stream_id, out);
        if (state == DownloadState::Pending) {
            awaiting_download = true;
            return false;
        }
        if (!file_known || !stream_id || payload_missing) {
            self.m_missing_data.store(true, std::memory_order_relaxed);
            static std::once_flag warned;
            std::call_once(warned, [] {
                Log::Warning("GWToolbox couldn't download missing Gw.dat assets. Check your connection, or run Guild Wars with -image and restart. "
                             "https://gwtoolbox.com/docs/troubleshooting/#missing-images-in-toolbox");
            });
        }
        return false;
    }

    if (compressed) {
        unsigned char* output = nullptr;
        int out_size = 0;
        UnpackGWDat(input.data(), static_cast<int>(input.size()), output, out_size);
        if (output) {
            if (out_size > 0)
                out.assign(output, output + out_size);
            delete[] output;
        }
    }
    else {
        out = std::move(input);
    }
    return !out.empty();
}
