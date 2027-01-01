#pragma once

#include <GWCA/Runtime.h>

#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/GamePos.h>
#include <GWCA/Utilities/Macros.h>

struct IDirect3DDevice9;

namespace GW {
    // The access key of a handle record says what kind of object it holds.
    enum class ObjectHandleKey : uint32_t {
        Model = 0x6d646c20,       // 'mdl ': a Model
        GrTexture = 0x67727478,   // 'grtx': a GrTexture
        GrModel = 0x67726d64,     // 'grmd': a GrModel
        GrMaterial = 0x67726d74,  // 'grmt': a GrMaterial
        GrLight = 0x67726c74,     // 'grlt': a GrLight, made only for the map's lights
        GrObject = 0x6772676d,    // 'mgrg': a Gr object kept by GrIdManager, such as a GrCloud or a GrGeoset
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
        Cloud = 2, // GrCloud.cpp's particle systems
        Camera = 3,
        Geoset = 4,
        Model = 5,
        TextureData = 10, // GrTex2d.cpp's texture pixels (FUN_0066c920)
    };

    // The managers sit 0x38 apart in .data, ordered by GrObjectType (Render::GetGrIdManager).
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

    struct GrGeoset;
    struct GrCloud;
    struct GrCamera;
    struct GrModel;
    struct GrTextureData;
    struct GrObject;

    // Every Gr object's vtable starts with its scalar deleting destructor: flags bit 0 also frees the object.
    struct GrObjectVTable {
        GrObject*(__fastcall* Destruct)(GrObject* this_ptr, uint32_t edx, uint32_t flags);
    };

    // The base of every Gr object (grint.h). Its destructor (GrObject_Destruct) releases the id, which the next object of the type may reuse at once.
    struct GrObject {
        /* +h0000 */ GrObjectVTable* vtable;
        /* +h0004 */ uint32_t ref_count; // handles held on the object; 0 once it is destroyed
        /* +h0008 */ uint32_t id; // index into the type's GrIdManager
        /* +h000C */ GrObjectType type;

        inline GrGeoset* GetAsGrGeoset();
        inline GrCloud* GetAsGrCloud();
        inline GrCamera* GetAsGrCamera();
        inline GrModel* GetAsGrModel();
        inline GrTextureData* GetAsGrTextureData();

        inline const GrGeoset* GetAsGrGeoset() const;
        inline const GrCloud* GetAsGrCloud() const;
        inline const GrCamera* GetAsGrCamera() const;
        inline const GrModel* GetAsGrModel() const;
        inline const GrTextureData* GetAsGrTextureData() const;
    };
    static_assert(sizeof(GrObject) == 0x10, "struct GrObject has incorrect size");

    struct GrCloudVTable : GrObjectVTable {
        void* h0004; // returns 0
        void* vertex_format; // 0x109
        void* fill; // writes the vertices and indices
        void* index_count;
        void* vertex_count;
    };

    struct GrGeoset : GrObject {
        /* +h0010 */ GrGeosetData* data;
    };
    static_assert(sizeof(GrGeoset) == 0x14, "struct GrGeoset has incorrect size");

    namespace GrCloudFlags {
        constexpr uint32_t QuadGeometry = 0x1; // GR_CLOUD_QUAD_GEOMETRY: 4 vertices and 6 indices a particle, else 3 vertices and no indices
    }

    struct GrCloudEmitter { // total: 0x9C
        /* +h0000 */ uint32_t shape; // 2: spawns on a mesh's triangles
        /* +h0004 */ float spawn_timer; // seconds gathered towards the next particle
        /* +h0008 */ float spawn_interval; // seconds between particles; the emitter spawns nothing while spawn_timer + dt stays below it
        /* +h000C */ uint32_t h000C[0x24];
    };
    static_assert(sizeof(GrCloudEmitter) == 0x9C, "struct GrCloudEmitter has incorrect size");

    // A particle system (GrCloud.cpp), behind GrObjectType::Cloud handles; a model's clouds are listed at Model::particle_clouds.
    // Emission and movement are not virtual: UpdateParticleCloud (FUN_00911900) moves the particles, then runs each emitter whose flag the model passes is set.
    // Its vtable is a GrCloudVTable: the renderer pulls the particles' geometry through it.
    struct GrCloud : GrObject {
        /* +h0010 */ uint32_t h0010[0x17];
        /* +h006C */ float particle_life[2]; // their sum is the longest a particle lives, in seconds
        /* +h0074 */ uint32_t h0074[2];
        /* +h007C */ uint32_t flags; // GrCloudFlags
        /* +h0080 */ uint32_t h0080;
        /* +h0084 */ GrCloudEmitter* emitters; // the destructor tears them down by emitter_count; an emitter runs only below that count
        /* +h0088 */ uint32_t emitter_capacity;
        /* +h008C */ uint32_t emitter_count;
        /* +h0090 */ uint32_t h0090;
        /* +h0094 */ void* particles; // 0x34 bytes each
        /* +h0098 */ uint32_t particle_capacity;
        /* +h009C */ uint32_t particle_count;
        /* +h00A0 */ uint32_t h00A0[0xC];
    };
    static_assert(GWCA_OFFSETOF(GrCloud, particle_life) == 0x6C, "struct GrCloud has incorrect layout");
    static_assert(GWCA_OFFSETOF(GrCloud, flags) == 0x7C, "struct GrCloud has incorrect layout");
    static_assert(GWCA_OFFSETOF(GrCloud, particle_count) == 0x9C, "struct GrCloud has incorrect layout");
    static_assert(sizeof(GrCloud) == 0xD0, "struct GrCloud has incorrect size");

    namespace GrCameraFlags {
        constexpr uint32_t Orthographic = 0x10;
    }

    struct GrCamera : GrObject {
        /* +h0010 */ uint32_t h0010;
        /* +h0014 */ float view[12]; // 3x4 rows
        /* +h0044 */ uint32_t h0044;
        /* +h0048 */ float projection[12]; // rows x, y and w; z is 1024/1023 * (w - 1/1024)
        /* +h0078 */ uint32_t flags; // GrCameraFlags
    };
    static_assert(GWCA_OFFSETOF(GrCamera, projection) == 0x48, "struct GrCamera has incorrect layout");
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
        /* +h0078 */ uint32_t visible; // toggled while the model plays: a string of festive lights blinks by alternating two bulb submodels
    };
    static_assert(offsetof(GrSubmodel, center) == 0x38, "struct GrSubmodel has incorrect layout");
    static_assert(sizeof(GrSubmodel) == 0x7C, "struct GrSubmodel has incorrect size");

    // The layer a model is drawn in, set through MdlApi (0x00778ed0) on both of a model's Gr objects.
    enum class GrModelLayer : uint32_t {
        AgentMarker = 2, // AvSelect's target cursor and AvChar's ghosts; footprint decals are drawn here too
        Props = 3,       // PrProp.cpp's map props
        Sky = 4,         // EnvSky.cpp's dome, its overlay and sun sprite, and the tiled cloud layer
        Interface = 6,   // the UI's 3D models, such as item images
        ZoneScenery = 8, // ZnZonePop.cpp's zone models and the ground clutter clusters
    };

    struct GrModel : GrObject {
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
        /* +h00A8 */ uint32_t h00A8[4]; // an array the destructor frees, then one more word
    };
    static_assert(GWCA_OFFSETOF(GrModel, bones) == 0x44, "struct GrModel has incorrect layout");
    static_assert(GWCA_OFFSETOF(GrModel, layer) == 0x84, "struct GrModel has incorrect layout");
    static_assert(GWCA_OFFSETOF(GrModel, submodels) == 0x9C, "struct GrModel has incorrect layout");
    static_assert(sizeof(GrModel) == 0xB8, "struct GrModel has incorrect size");

    inline GrGeoset* GrObject::GetAsGrGeoset() { return type == GrObjectType::Geoset ? static_cast<GrGeoset*>(this) : nullptr; }
    inline const GrGeoset* GrObject::GetAsGrGeoset() const { return type == GrObjectType::Geoset ? static_cast<const GrGeoset*>(this) : nullptr; }
    inline GrCloud* GrObject::GetAsGrCloud() { return type == GrObjectType::Cloud ? static_cast<GrCloud*>(this) : nullptr; }
    inline const GrCloud* GrObject::GetAsGrCloud() const { return type == GrObjectType::Cloud ? static_cast<const GrCloud*>(this) : nullptr; }
    inline GrCamera* GrObject::GetAsGrCamera() { return type == GrObjectType::Camera ? static_cast<GrCamera*>(this) : nullptr; }
    inline const GrCamera* GrObject::GetAsGrCamera() const { return type == GrObjectType::Camera ? static_cast<const GrCamera*>(this) : nullptr; }
    inline GrModel* GrObject::GetAsGrModel() { return type == GrObjectType::Model ? static_cast<GrModel*>(this) : nullptr; }
    inline const GrModel* GrObject::GetAsGrModel() const { return type == GrObjectType::Model ? static_cast<const GrModel*>(this) : nullptr; }

    enum class GrTextureFormat : uint32_t {
        Dxt1 = 0xF,
        Dxt3 = 0x11,
        Dxt5 = 0x13,
    };

    struct GrTexture;

    // A texture's pixels, kept on the CPU (GrTexture2dData, vtable 0x00a60e28). Its destructor, FUN_0066d280, frees 0x68 bytes.
    struct GrTextureData : GrObject {
        /* +h0010 */ uint8_t** level_bits;
        /* +h0014 */ uint32_t width;
        /* +h0018 */ uint32_t height;
        /* +h001C */ uint32_t h001C[4];
        /* +h002C */ void* file; // the texture file's record, deleted with the data
        /* +h0030 */ uint32_t flags;
        /* +h0034 */ GrTextureFormat format;
        /* +h0038 */ uint32_t levels;
        /* +h003C */ uint32_t h003C;
        /* +h0040 */ GrTexture* texture; // the wrapper the 'grtx' handles share, made on first use (tb_CreateTexture)
        /* +h0044 */ uint32_t h0044[9];
    };
    static_assert(GWCA_OFFSETOF(GrTextureData, level_bits) == 0x10, "struct GrTextureData has incorrect layout");
    static_assert(GWCA_OFFSETOF(GrTextureData, format) == 0x34, "struct GrTextureData has incorrect layout");
    static_assert(GWCA_OFFSETOF(GrTextureData, texture) == 0x40, "struct GrTextureData has incorrect layout");
    static_assert(sizeof(GrTextureData) == 0x68, "struct GrTextureData has incorrect size");

    // GrTex.cpp: what a 'grtx' handle holds (vtable 0x00a624fc); its destructor, FUN_0067f180, detaches it from the data.
    struct GrTexture {
        /* +h0000 */ void* vtable;
        /* +h0004 */ uint32_t ref_count;
        /* +h0008 */ GrTextureData* data;
        /* +h000C */ void* release_callback; // called with the texture and release_context as it is destroyed
        /* +h0010 */ void* release_context;
    };
    static_assert(sizeof(GrTexture) == 0x14, "struct GrTexture has incorrect size");

    inline GrTextureData* GrObject::GetAsGrTextureData() { return type == GrObjectType::TextureData ? static_cast<GrTextureData*>(this) : nullptr; }
    inline const GrTextureData* GrObject::GetAsGrTextureData() const { return type == GrObjectType::TextureData ? static_cast<const GrTextureData*>(this) : nullptr; }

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

    // A material of the second set (MdlLoad.cpp 0x00795600), used by newer models drawn with pixel shaders.
    struct ModelShaderMaterial {
        /* +h0000 */ uint32_t blend_flags;
        /* +h0004 */ uint32_t flags;
        /* +h0008 */ uint32_t pixel_shader; // the file's id, unconverted; it does not say whether the material is cut out
        /* +h000C */ uint32_t stage_count; // its stages follow those of the materials before it
        /* +h0010 */ uint32_t h0010[2];
        /* +h0018 */ uint32_t first_constant;
        /* +h001C */ uint32_t end_constant;
        /* +h0020 */ uint32_t h0020;
    };
    static_assert(sizeof(ModelShaderMaterial) == 0x24, "struct ModelShaderMaterial has incorrect size");

    // No per-stage op: a cut-out stage is one whose texture has a cut-out alpha.
    struct ModelShaderStage {
        /* +h0000 */ uint32_t flags;
        /* +h0004 */ uint32_t texture; // index into ModelGeometry::texture_files
        /* +h0008 */ uint32_t blit; // ModelStageField::Blit's meaning, NoBlit for none
    };
    static_assert(sizeof(ModelShaderStage) == 0xC, "struct ModelShaderStage has incorrect size");

    // Shared by every model built from the same file. A file fills one of two material sets, loaded by
    // MdlLoad.cpp 0x00795b70: the stage table (material_count..stage_fields) or the shader materials.
    struct ModelParticleCloudDef { // total: 0x58
        /* +h0000 */ uint32_t h0000[0x14];
        /* +h0050 */ uint32_t emitter_count;
        /* +h0054 */ uint32_t h0054;
    };
    static_assert(sizeof(ModelParticleCloudDef) == 0x58, "struct ModelParticleCloudDef has incorrect size");

    struct ModelParticleEmitterDef { // total: 0x50
        /* +h0000 */ uint32_t h0000[4];
        /* +h0010 */ uint32_t submodel; // which Model::submodel_states entry switches the emitter on
        /* +h0014 */ uint32_t h0014[0xF];
    };
    static_assert(sizeof(ModelParticleEmitterDef) == 0x50, "struct ModelParticleEmitterDef has incorrect size");

    struct ModelGeometry {
        /* +h0000 */ uint32_t h0000[0x18];
        /* +h0060 */ uint32_t particle_emitter_count; // over all clouds
        /* +h0064 */ uint32_t h0064;
        /* +h0068 */ ModelParticleCloudDef* particle_clouds; // one per Model::particle_clouds entry, until their emitters add up to particle_emitter_count
        /* +h006C */ ModelParticleEmitterDef* particle_emitters;
        /* +h0070 */ uint32_t h0070[0xC];
        /* +h00A0 */ ModelRenderRecord** render_records; // empty on composed character models: use the geosets' data
        /* +h00A4 */ uint32_t record_count;
        /* +h00A8 */ ObjectHandle** geosets; // 3 * record_count GrGeoset handles, at lod * record_count + record
        /* +h00AC */ uint32_t h00AC[5];
        /* +h00C0 */ uint32_t texture_count;
        /* +h00C4 */ wchar_t** texture_files; // file references, empty for textures built at runtime; models from different files can share one
        // A file reference is two wchars and a terminator: file id = (ref[0] - 0xff00ff) + ref[1] * 0xff00.
        /* +h00C8 */ uint32_t h00C8[15];
        /* +h0104 */ uint32_t material_count;
        /* +h0108 */ uint32_t stage_count;
        /* +h010C */ uint32_t h010C[2];
        /* +h0114 */ uint32_t** stage_fields; // ModelStageField::Count arrays
        /* +h0118 */ uint32_t shader_material_count;
        /* +h011C */ uint32_t shader_stage_count;
        /* +h0120 */ uint32_t shader_constant_count;
        /* +h0124 */ uint32_t h0124;
        /* +h0128 */ uint32_t h0128;
        // shader_material_count ModelShaderMaterial, then shader_stage_count ModelShaderStage, in one block.
        /* +h012C */ ModelShaderMaterial* shader_materials;
    };
    static_assert(offsetof(ModelGeometry, particle_clouds) == 0x68, "struct ModelGeometry has incorrect layout");
    static_assert(offsetof(ModelGeometry, geosets) == 0xA8, "struct ModelGeometry has incorrect layout");
    static_assert(offsetof(ModelGeometry, stage_fields) == 0x114, "struct ModelGeometry has incorrect layout");
    static_assert(offsetof(ModelGeometry, shader_materials) == 0x12C, "struct ModelGeometry has incorrect layout");

    // A bone's keys: each list is uint32_t times[count] in 1/100000 s, then count values; positions, rotations, then scales.
    struct ModelBoneTrack {
        /* +h0000 */ uint16_t position_key_count; // Vec3f values, added to ModelBone::position
        /* +h0002 */ uint16_t rotation_key_count; // quaternion values
        /* +h0004 */ uint16_t scale_key_count; // Vec3f values
    };
    static_assert(sizeof(ModelBoneTrack) == 0x6, "struct ModelBoneTrack has incorrect size");

    namespace ModelBoneFlags {
        constexpr uint32_t DepthMask = 0xff; // the matrix stack depth the bone builds on
        constexpr uint32_t AttachmentMask = 0x1f00; // models and emitters placed at the bone
        constexpr uint32_t NoMatrix = 0x10000000; // the bone writes nothing to the GrModel
        constexpr uint32_t BillboardMask = 0xc0000000;
    }

    struct ModelBone {
        /* +h0000 */ Vec3f position;
        /* +h000C */ uint32_t flags; // ModelBoneFlags
        /* +h0010 */ ModelBoneTrack* track;
    };
    static_assert(sizeof(ModelBone) == 0x14, "struct ModelBone has incorrect size");

    struct ModelSkeleton {
        /* +h0000 */ uint32_t h0000[0x1D];
        /* +h0074 */ uint32_t bone_count;
        /* +h0078 */ uint32_t h0078;
        /* +h007C */ ModelBone* bones;
    };
    static_assert(offsetof(ModelSkeleton, bones) == 0x7C, "struct ModelSkeleton has incorrect layout");

    struct ModelAnimData;

    struct ModelAnimDataVTable {
        ModelAnimData*(__fastcall* Destruct)(ModelAnimData* this_ptr, uint32_t edx, uint32_t flags);
    };

    // A model file's animation (MdlBuild.cpp, vtable 0x00a7d690), shared by its Models; Destruct frees the bones and tracks.
    // At ref_count 0 it waits on an unused list for a second before Destruct, so hook Destruct to hold pointers into it.
    struct ModelAnimData {
        /* +h0000 */ ModelAnimDataVTable* vtable;
        /* +h0004 */ uint32_t h0004[2];
        /* +h000C */ uint32_t ref_count;
        /* +h0010 */ uint32_t h0010[2];
        /* +h0018 */ uint32_t unused_expiry; // game clock, milliseconds
        /* +h001C */ uint32_t h001C[7];
        /* +h0038 */ ModelSkeleton skeleton;
        /* +h00B8 */ uint32_t h00B8[0x15];
        /* +h010C */ uint32_t alternate_count;
        /* +h0110 */ uint32_t h0110;
        /* +h0114 */ ModelAnimData** alternates; // ModelSequence::alternate picks one, counting from 1
        /* +h0118 */ ModelAnimData* h0118; // arrays equal to this one's are not freed with this data
    };
    static_assert(offsetof(ModelAnimData, skeleton) == 0x38, "struct ModelAnimData has incorrect layout");
    static_assert(offsetof(ModelAnimData, alternates) == 0x114, "struct ModelAnimData has incorrect layout");
    static_assert(sizeof(ModelAnimData) == 0x11C, "struct ModelAnimData has incorrect size");

    struct ModelSequence {
        /* +h0000 */ uint32_t h0000;
        /* +h0004 */ uint32_t alternate; // 0 for the Model's own ModelAnimData
        /* +h0008 */ int32_t start; // 1/100000 s, as are end and loop_offset
        /* +h000C */ int32_t end;
        /* +h0010 */ uint32_t h0010;
        /* +h0014 */ int32_t loop_offset; // a loop returns to start + loop_offset
    };

    namespace ModelAnimStateFlags {
        constexpr uint32_t ClampAtEnd = 0x4;
        constexpr uint32_t Paused = 0x8;
    }

    struct ModelAnimState {
        /* +h0000 */ uint32_t flags; // ModelAnimStateFlags
        /* +h0004 */ int32_t time; // 1/100000 s, advanced by the frame's delta as the Model is updated
        /* +h0008 */ ModelSequence* sequence;
    };
    static_assert(sizeof(ModelAnimState) == 0xC, "struct ModelAnimState has incorrect size");

    namespace ModelFlags {
        constexpr uint32_t DebugTint = 0x1000; // set while display_mode is 2
        constexpr uint32_t Rotated = 0x20000; // axis_a and axis_b hold a rotation
    }

    struct ModelParticleCloud {
        /* +h0000 */ uint32_t emitters_enabled; // 1 when built; the cloud's emitters run only while it is non-zero
        /* +h0004 */ ObjectHandle* cloud; // a GrCloud; UpdateModelParticles (FUN_007805e0) steps each one
    };
    static_assert(sizeof(ModelParticleCloud) == 0x8, "struct ModelParticleCloud has incorrect size");

    // The game's placed model (MdlApi), behind 'mdl ' handles: props, zone models, agents and their equipment.
    struct Model {
        /* +h0000 */ uint32_t h0000[2];
        /* +h0008 */ ModelGeometry* geometry;
        /* +h000C */ ModelAnimData* anim_data;
        /* +h0010 */ Vec3f position;
        /* +h001C */ Vec3f axis_a;
        /* +h0028 */ Vec3f axis_b;
        /* +h0034 */ float scale;
        /* +h0038 */ ObjectHandle* gr_model; // 'grmd'
        /* +h003C */ uint32_t h003C[3];
        /* +h0048 */ int32_t blend_elapsed; // 1/100000 s
        /* +h004C */ float blend_weight_scale;
        /* +h0050 */ int32_t blend_duration; // 0 when no blend was asked for
        /* +h0054 */ uint32_t h0054[4];
        /* +h0064 */ ModelAnimState animation;
        /* +h0070 */ ModelAnimState blend_from; // the sequence being blended away from
        /* +h007C */ ModelParticleCloud* particle_clouds; // built once with the model (MdlBuild FUN_0077ad40) and freed with it; a map prop's model lives until the map unloads
        /* +h0080 */ uint32_t h0080[5];
        /* +h0094 */ uint32_t particle_elapsed; // time gathered since the particle clouds were last stepped
        /* +h0098 */ uint32_t h0098[2];
        /* +h00A0 */ uint8_t* submodel_states; // 0x24 bytes per submodel; a submodel's particle emitters run only while its +0x18 is non-zero
        /* +h00A4 */ uint32_t h00A4[4];
        /* +h00B4 */ ObjectHandle* blit_textures[6]; // 'grtx', built at runtime
        /* +h00CC */ uint32_t h00CC;
        /* +h00D0 */ uint32_t display_mode; // FUN_0078c790: 0 normal, 1 and 2 debug views; 2 tints the model by its part counts and sets ModelFlags::DebugTint
        /* +h00D4 */ uint32_t h00D4[4];
        /* +h00E4 */ uint32_t flags; // ModelFlags
    };
    static_assert(offsetof(Model, gr_model) == 0x38, "struct Model has incorrect layout");
    static_assert(offsetof(Model, particle_clouds) == 0x7C, "struct Model has incorrect layout");
    static_assert(offsetof(Model, submodel_states) == 0xA0, "struct Model has incorrect layout");
    static_assert(offsetof(Model, display_mode) == 0xD0, "struct Model has incorrect layout");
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

    // The Dx9 backend's per-device state, handed to each render command (Render::GetDx9DrawContext). Only the fields below are confirmed, so no size assert.
    struct Dx9DrawContext {
        /* +h0000 */ uint32_t h0000[0x5C];
        /* +h0170 */ wchar_t gpu_name[32];
        /* +h01B0 */ uint32_t h01B0[2];
        /* +h01B8 */ IDirect3DDevice9* device;
        /* +h01BC */ uint32_t h01BC;
        /* +h01C0 */ uint32_t drawing; // 1 while a recorded command is replayed
        /* +h01C4 */ uint32_t h01C4;
        /* +h01C8 */ uint32_t frame_count;
        /* +h01CC */ uint32_t h01CC[7];
        /* +h01E8 */ uint32_t fog_value; // read by the fog calculation
        /* +h01EC */ uint32_t h01EC[0x2D6];
        /* +h0D44 */ uint32_t viewport_width;
        /* +h0D48 */ uint32_t viewport_height;
        /* +h0D4C */ uint32_t h0D4C[0x25];
        /* +h0DE0 */ uint32_t window_width;
        /* +h0DE4 */ uint32_t window_height;
        /* +h0DE8 */ uint32_t h0DE8[0x15];
        /* +h0E3C */ GrDrawCommand* current_command; // valid while drawing
        /* +h0E40 */ uint32_t h0E40[0x21];
        /* +h0EC4 */ uint32_t render_state_flags; // fog and other render state flags
    };
    static_assert(offsetof(Dx9DrawContext, gpu_name) == 0x170, "struct Dx9DrawContext has incorrect layout");
    static_assert(offsetof(Dx9DrawContext, device) == 0x1B8, "struct Dx9DrawContext has incorrect layout");
    static_assert(offsetof(Dx9DrawContext, frame_count) == 0x1C8, "struct Dx9DrawContext has incorrect layout");
    static_assert(offsetof(Dx9DrawContext, fog_value) == 0x1E8, "struct Dx9DrawContext has incorrect layout");
    static_assert(offsetof(Dx9DrawContext, viewport_width) == 0xD44, "struct Dx9DrawContext has incorrect layout");
    static_assert(offsetof(Dx9DrawContext, window_width) == 0xDE0, "struct Dx9DrawContext has incorrect layout");
    static_assert(offsetof(Dx9DrawContext, current_command) == 0xE3C, "struct Dx9DrawContext has incorrect layout");
    static_assert(offsetof(Dx9DrawContext, render_state_flags) == 0xEC4, "struct Dx9DrawContext has incorrect layout");

    typedef BaseArray<Dx9DrawContext*> Dx9DrawContextArray;
}
