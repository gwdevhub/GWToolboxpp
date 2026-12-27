#pragma once

#include <ToolboxModule.h>
#include <GWCA/GameEntities/Item.h>
#include <Utils/GuildWarsFileServer.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

class GwDatModule : public ToolboxModule {
    GwDatModule() = default;
    ~GwDatModule() override = default;

public:
    static GwDatModule& Instance()
    {
        static GwDatModule instance;
        return instance;
    }

    const char* Name() const override { return "GW Dat Module"; };
    bool HasSettings() override { return false; }
    void Initialize() override;
    void Update(float) override;
    void SignalTerminate() override;
    bool CanTerminate() override;
    void Terminate() override;

    enum class DownloadState { NotRequested, Pending, Ready, Failed };

    struct DownloadedFile {
        uint32_t file_id = 0;
        std::vector<uint8_t> data;
    };

    using DownloadStatus = GuildWarsFileServer::Status;
    using DownloadedFilePtr = std::shared_ptr<const DownloadedFile>;
    using DownloadCallback = std::function<void(DownloadedFilePtr file, DownloadStatus status)>;

    static bool FetchFile(uint32_t base_file_id, DownloadCallback callback = nullptr);
    static DownloadState GetDownloadedFile(uint32_t base_file_id, DownloadedFilePtr& file);

    // True once the client's Gw.dat has been located and its index parsed (no load attempt of its own).
    static bool IsLoaded();

    // --- Texture decoding ---
    static IDirect3DTexture9** LoadGreyscaleTextureFromFileId(uint32_t file_id);
    static bool ReadDatFile(const wchar_t* fileHash, std::vector<uint8_t>* bytes_out, uint32_t stream_id = 0);

    // stream_id picks a stream within the file; item/armor UI icons live at stream 1 of the model file.
    static IDirect3DTexture9** LoadTextureFromFileId(uint32_t file_id, uint32_t stream_id = 0);

    // Crops one square cell out of a horizontal sprite sheet; cells run left to right, each cell_size pixels wide.
    static IDirect3DTexture9** LoadTextureCellFromFileId(uint32_t file_id, uint32_t cell_index, uint32_t cell_size);

    static IDirect3DTexture9** LoadItemImage(uint32_t model_file_id, const GW::DyeInfo& dye = {}, bool* failed_out = nullptr);

    // Decodes the texture for file_id to A8R8G8B8 rows, top to bottom; blocks on the dat read, so call it off the render thread.
    static bool DecodeTexture(uint32_t file_id, std::vector<uint32_t>* argb, uint32_t* width, uint32_t* height);

    // Decodes the texture for file_id from the dat and writes it to disk (format chosen by extension).
    static void SaveTextureFromFileIdToFile(uint32_t file_id, const std::filesystem::path& file_path);



    // --- Archive reading ---
    static bool ReadFile(uint32_t file_id, std::vector<uint8_t>& out, uint32_t stream_id = 0);

    static bool MissingDatData();

private:
    // Maps the client's open dat handle on first use (idempotent, thread-safe).
    bool EnsureLoaded();

#pragma pack(push, 1)
    struct MainHeader {
        uint8_t id[4];
        int32_t header_size;
        int32_t sector_size;
        int32_t crc1;
        int64_t mft_offset;
        int32_t mft_size;
        int32_t flags;
    };
    struct MftHeader {
        uint8_t id[4];
        int32_t unk1, unk2, entry_count, unk4, unk5;
    };
    struct MftExpansion {
        int32_t file_number;
        int32_t file_offset;
    };
    // The whole struct maps directly onto the 24-byte on-disk MFT entry.
    struct MftEntry {
        int64_t offset;
        int32_t size; // compressed size on disk
        uint16_t a;   // non-zero => the payload is GWDat-compressed
        uint8_t b;    // zero marks an empty/base slot with no payload
        uint8_t c;    // this entry's stream number within its file
        int32_t id;   // slot index of the next stream in the file's chain (0 = end)
        int32_t crc;
    };
#pragma pack(pop)
    static_assert(sizeof(MftEntry) == 24, "on-disk MFT entry must be 24 bytes");

    bool ParseIndex();                                  // first load: map + parse into members
    bool AcquireMappingInto(void*& mapping, long long& size);
    bool ParseFrom(void* mapping, long long size, std::vector<MftEntry>& slots,
                   std::unordered_map<uint32_t, int>& fileid_to_slot); // header + MFT + hash list -> temporaries
    bool ReadRaw(uint32_t file_id, uint32_t stream_id, std::vector<uint8_t>& input, bool& compressed, bool& file_known, bool& payload_missing);

    std::mutex m_load_mutex;                        // serialises the one-time ParseIndex
    std::atomic<bool> m_loaded{false};
    std::atomic<bool> m_handle_enum_failed{false}; // set when the handle scan itself failed (AV/anti-cheat)
    std::atomic<bool> m_missing_data{false};       // set when the dat is mapped but lacks a requested file

    // Written once by ParseIndex() under m_load_mutex, then immutable and read lock-free.
    void* m_mapping = nullptr; // file-mapping HANDLE for the dat
    std::vector<MftEntry> m_slots;                       // indexed by physical MFT slot
    std::unordered_map<uint32_t, int> m_fileid_to_slot;  // GW file id -> base MFT slot
};
