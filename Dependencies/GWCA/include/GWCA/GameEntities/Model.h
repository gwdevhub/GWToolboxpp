#pragma once

#include <GWCA/Runtime.h>

#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/GamePos.h>

struct IDirect3DDevice9;

namespace GW {
    // The access key of a handle record says what kind of object it holds.
    enum class ObjectHandleKey : uint32_t {
        Model = 0x6d646c20,       // 'mdl ': a Model
        GrTexture = 0x67727478,   // 'grtx': a GrTexture
        GrModel = 0x67726d64,     // 'grmd': a GrModel
        GrLight = 0x67726c74,     // 'grlt': a GrLight, made only for the map's lights
    };

    // A row of the game's handle table; the agent, prop and zone model handles point at one.
    struct ObjectHandle {
        /* +h0000 */ void* object;
        /* +h0004 */ const char* name;
        /* +h0008 */ ObjectHandleKey key;
        /* +h000C */ uint32_t h000C[2];
    };
    static_assert(sizeof(ObjectHandle) == 0x14, "struct ObjectHandle has incorrect size");

    // Gr objects of every type are kept by id in one manager per type; ids overlap across types.
    enum class GrObjectType : uint32_t {
        Camera = 3,
        Geoset = 4,
        Model = 5,
    };

    // The managers sit 0x38 apart in .data, ordered by GrObjectType.
    struct GrIdManager {
        /* +h0000 */ void** objects; // by id; read under the lock, a slot is live when its object's id and type (+0x8, +0xC) match
        /* +h0004 */ uint32_t capacity;
        /* +h0008 */ uint32_t count;
        /* +h000C */ uint32_t h000C[5];
        /* +h0020 */ CRITICAL_SECTION lock;
    };
    static_assert(offsetof(GrIdManager, lock) == 0x20, "struct GrIdManager has incorrect layout");
#if !GWCA_WASM
    static_assert(sizeof(GrIdManager) == 0x38, "struct GrIdManager has incorrect size");
#endif

    // Model vertex format bits, in vertex order: position 12 bytes, group 4, normal 12, bits 0x10 and 0x20 12 each, 8 per texture coordinate bit.
    namespace ModelFvf {
        constexpr uint32_t Position = 0x1;
        constexpr uint32_t Group = 0x2; // a u32 bone group right after the position
        constexpr uint32_t Normal = 0x4;
        constexpr uint32_t TexCoordMask = 0xff00;
    }

    // A geoset's mesh, kept on the CPU after the model is decoded.
    struct GrGeosetData {
        /* +h0000 */ void* vtable;
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint16_t* indices;
        /* +h000C */ uint32_t index_count;
        /* +h0010 */ uint32_t h0010[3];
        /* +h001C */ uint8_t* vertices;
        /* +h0020 */ uint32_t vertex_bytes;
        /* +h0024 */ uint32_t h0024[10];
        /* +h004C */ uint32_t fvf; // ModelFvf bits
        /* +h0050 */ uint32_t vertex_count;
        /* +h0054 */ uint32_t stride;
    };
    static_assert(sizeof(GrGeosetData) == 0x58, "struct GrGeosetData has incorrect size");

    struct GrGeoset {
        /* +h0000 */ void* vtable;
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint32_t id;
        /* +h000C */ GrObjectType type;
        /* +h0010 */ GrGeosetData* data;
    };
    static_assert(sizeof(GrGeoset) == 0x14, "struct GrGeoset has incorrect size");

    namespace GrCameraFlags {
        constexpr uint32_t Orthographic = 0x10;
    }

    struct GrCamera {
        /* +h0000 */ void* vtable;
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint32_t id;
        /* +h000C */ GrObjectType type;
        /* +h0010 */ uint32_t h0010;
        /* +h0014 */ float view[12]; // 3x4 rows
        /* +h0044 */ uint32_t h0044;
        /* +h0048 */ float projection[12]; // rows x, y and w; z is 1024/1023 * (w - 1/1024)
        /* +h0078 */ uint32_t flags; // GrCameraFlags
    };
    static_assert(offsetof(GrCamera, projection) == 0x48, "struct GrCamera has incorrect layout");
    static_assert(sizeof(GrCamera) == 0x7C, "struct GrCamera has incorrect size");

    // A posed bone: 3x4 world rows, the same values the game uploads as the vertex shader's palette.
    struct GrBone {
        /* +h0000 */ float rows[12];
        /* +h0030 */ uint32_t flags;
    };
    static_assert(sizeof(GrBone) == 0x34, "struct GrBone has incorrect size");

    struct GrSubmodel {
        /* +h0000 */ uint32_t h0000[3];
        /* +h000C */ uint32_t geoset_id;
        /* +h0010 */ uint32_t h0010[7];
        /* +h002C */ uint32_t color; // ARGB, keyframed; the draw's texture factor
        /* +h0030 */ uint32_t h0030[2];
        /* +h0038 */ Vec3f center; // world space
        /* +h0044 */ float radius;
        /* +h0048 */ uint32_t h0048[12];
        /* +h0078 */ uint32_t visible;
    };
    static_assert(offsetof(GrSubmodel, center) == 0x38, "struct GrSubmodel has incorrect layout");
    static_assert(sizeof(GrSubmodel) == 0x7C, "struct GrSubmodel has incorrect size");

    // The layer a model is drawn in, set through MdlApi (0x00778ed0) on both of a model's Gr objects.
    enum class GrModelLayer : uint32_t {
        AgentMarker = 2, // AvSelect's target cursor and AvChar's ghosts; footprint decals are drawn here too
        Props = 3,       // PrProp.cpp's map props
        Interface = 6,   // the UI's 3D models, such as item images
        ZoneScenery = 8, // ZnZonePop.cpp's zone models and the ground clutter clusters
    };

    struct GrModel {
        /* +h0000 */ void* vtable;
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint32_t id;
        /* +h000C */ GrObjectType type;
        /* +h0010 */ uint32_t h0010[8];
        /* +h0030 */ uint32_t bone_total;
        /* +h0034 */ uint32_t bones_dirty; // set while the bones below are from an earlier pose
        /* +h0038 */ uint32_t* submodel_first_bone; // submodel_bound_count entries: one per submodel, then the end
        /* +h003C */ uint32_t h003C;
        /* +h0040 */ uint32_t submodel_bound_count;
        /* +h0044 */ GrBone* bones;
        /* +h0048 */ uint32_t h0048;
        /* +h004C */ uint32_t bone_count;
        /* +h0050 */ uint32_t h0050[0xD];
        /* +h0084 */ GrModelLayer layer;
        /* +h0088 */ uint32_t h0088[5];
        /* +h009C */ GrSubmodel* submodels;
        /* +h00A0 */ uint32_t h00A0;
        /* +h00A4 */ uint32_t submodel_count;
    };
    static_assert(offsetof(GrModel, bones) == 0x44, "struct GrModel has incorrect layout");
    static_assert(offsetof(GrModel, layer) == 0x84, "struct GrModel has incorrect layout");
    static_assert(offsetof(GrModel, submodels) == 0x9C, "struct GrModel has incorrect layout");
    static_assert(sizeof(GrModel) == 0xA8, "struct GrModel has incorrect size");

    enum class GrTextureFormat : uint32_t {
        Dxt1 = 0xF,
        Dxt3 = 0x11,
        Dxt5 = 0x13,
    };

    // A texture's pixels, kept on the CPU.
    struct GrTextureData {
        /* +h0000 */ void* vtable;
        /* +h0004 */ uint32_t h0004[3];
        /* +h0010 */ uint8_t** level_bits;
        /* +h0014 */ uint32_t width;
        /* +h0018 */ uint32_t height;
        /* +h001C */ uint32_t h001C[5];
        /* +h0030 */ uint32_t flags;
        /* +h0034 */ GrTextureFormat format;
        /* +h0038 */ uint32_t levels;
    };
    static_assert(sizeof(GrTextureData) == 0x3C, "struct GrTextureData has incorrect size");

    struct GrTexture {
        /* +h0000 */ uint32_t h0000[2];
        /* +h0008 */ GrTextureData* data;
    };

    struct ModelRenderRecord {
        /* +h0000 */ uint32_t material;
        /* +h0004 */ uint32_t index_counts[3]; // by level of detail
        /* +h0010 */ uint32_t vertex_count;
        /* +h0014 */ uint32_t fvf; // ModelFvf bits
        /* +h0018 */ uint32_t h0018[3];
    };
    static_assert(sizeof(ModelRenderRecord) == 0x24, "struct ModelRenderRecord has incorrect size");

    // Indices into ModelGeometry::stage_fields; each field is an array with one entry per stage.
    namespace ModelStageField {
        constexpr uint32_t Blit = 0;          // the Model::blit_textures slot drawn instead of the stage's texture, or NoBlit
        constexpr uint32_t Flags = 1;
        constexpr uint32_t MaterialStage = 2; // the stage's index within its material; 0 starts the next material
        constexpr uint32_t Op = 5;            // ModelStageOp
        constexpr uint32_t Texture = 6;       // index into ModelGeometry::texture_files
        constexpr uint32_t Count = 7;
        constexpr uint32_t NoBlit = 6;
    }

    // How a material's first stage is drawn.
    namespace ModelStageOp {
        constexpr uint32_t Opaque = 0;
        constexpr uint32_t AlphaTest = 1;     // tested at 128
        constexpr uint32_t Additive = 3;
        constexpr uint32_t Blended = 4;       // blended and tested at 1
        constexpr uint32_t Opaque2 = 5;
        constexpr uint32_t BlendedLayer = 7;  // blended and tested at 1
    }

    // Shared by every model built from the same file.
    struct ModelGeometry {
        /* +h0000 */ uint32_t h0000[0x28];
        /* +h00A0 */ ModelRenderRecord** render_records; // empty on composed character models: use the geosets' data
        /* +h00A4 */ uint32_t record_count;
        /* +h00A8 */ ObjectHandle** geosets; // 3 * record_count GrGeoset handles, at lod * record_count + record
        /* +h00AC */ uint32_t h00AC[5];
        /* +h00C0 */ uint32_t texture_count;
        /* +h00C4 */ wchar_t** texture_files; // 3-wchar file references, empty for textures built at runtime
        /* +h00C8 */ uint32_t h00C8[15];
        /* +h0104 */ uint32_t material_count;
        /* +h0108 */ uint32_t stage_count;
        /* +h010C */ uint32_t h010C[2];
        /* +h0114 */ uint32_t** stage_fields; // ModelStageField::Count arrays
    };
    static_assert(offsetof(ModelGeometry, geosets) == 0xA8, "struct ModelGeometry has incorrect layout");
    static_assert(offsetof(ModelGeometry, stage_fields) == 0x114, "struct ModelGeometry has incorrect layout");

    namespace ModelFlags {
        constexpr uint32_t Rotated = 0x20000; // axis_a and axis_b hold a rotation
    }

    // The game's placed model (MdlApi), behind 'mdl ' handles: props, zone models, agents and their equipment.
    struct Model {
        /* +h0000 */ uint32_t h0000[2];
        /* +h0008 */ ModelGeometry* geometry;
        /* +h000C */ uint32_t h000C;
        /* +h0010 */ Vec3f position;
        /* +h001C */ Vec3f axis_a;
        /* +h0028 */ Vec3f axis_b;
        /* +h0034 */ float scale;
        /* +h0038 */ ObjectHandle* gr_model; // 'grmd'
        /* +h003C */ uint32_t h003C[0x1E];
        /* +h00B4 */ ObjectHandle* blit_textures[6]; // 'grtx', built at runtime
        /* +h00CC */ uint32_t h00CC[6];
        /* +h00E4 */ uint32_t flags; // ModelFlags
    };
    static_assert(offsetof(Model, gr_model) == 0x38, "struct Model has incorrect layout");
    static_assert(offsetof(Model, blit_textures) == 0xB4, "struct Model has incorrect layout");
    static_assert(sizeof(Model) == 0xE8, "struct Model has incorrect size");

    enum class GrDrawCommandType : uint32_t {
        Particles = 0x18,
        Geoset = 0x19,
    };

    // A recorded Gr render command, replayed by the Dx9 backend.
    struct GrDrawCommand {
        /* +h0000 */ uint32_t h0000;
        /* +h0004 */ GrDrawCommandType type;
        /* +h0008 */ uint32_t model_id; // GrModel
        /* +h000C */ uint32_t submodel;
        /* +h0010 */ uint32_t geoset_id; // GrGeoset; geoset draws only
        /* +h0014 */ uint32_t camera_id; // GrCamera
        /* +h0018 */ uint32_t h0018;
        /* +h001C */ uint32_t color; // the submodel's colour, set as the texture factor
        /* +h0020 */ uint32_t h0020[4];
    };
    static_assert(sizeof(GrDrawCommand) == 0x30, "struct GrDrawCommand has incorrect size");

    // The Dx9 backend's per-device state. Only the fields below are confirmed, so no size assert.
    struct Dx9DrawContext {
        /* +h0000 */ uint32_t h0000[0x6E];
        /* +h01B8 */ IDirect3DDevice9* device;
        /* +h01BC */ uint32_t h01BC;
        /* +h01C0 */ uint32_t drawing; // 1 while a recorded command is replayed
        /* +h01C4 */ uint32_t h01C4[0x31E];
        /* +h0E3C */ GrDrawCommand* current_command; // valid while drawing
    };
    static_assert(offsetof(Dx9DrawContext, device) == 0x1B8, "struct Dx9DrawContext has incorrect layout");
    static_assert(offsetof(Dx9DrawContext, current_command) == 0xE3C, "struct Dx9DrawContext has incorrect layout");

    typedef BaseArray<Dx9DrawContext*> Dx9DrawContextArray;
}
