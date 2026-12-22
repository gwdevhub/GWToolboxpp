#pragma once

#include <GWCA/GameContainers/GamePos.h>

namespace GW {
    struct RecObject;

    struct ZoneDefinition {
        uint32_t level;
        uint32_t h0004;
        float fade_distance;
        float spacing;
        float h0010;
        float density;
        float scale_variance;
        uint32_t pattern;
        uint32_t model_count;
        const float* pick_chances;
        const uint32_t* model_flags;
        const wchar_t* const* model_files;
        void* const* model_info;
        const float* model_h0034;
    };
    static_assert(offsetof(ZoneDefinition, model_files) == 0x2C);

    struct ZoneInstance {
        RecObject* model;
        uint8_t level;
        uint8_t model_index;
        uint16_t h0006;
        Vec3f position;
        Vec3f forward;
        Vec3f up;
        float h002C;
        float fade;
        ZoneDefinition* definition;
        uint32_t seed;
    };
    static_assert(sizeof(ZoneInstance) == 0x3C);

    struct ZoneLevelGrid {
        uint32_t* slots;
        uint32_t capacity;
        uint32_t count;
        uint32_t width;
        uint32_t height;
        uint32_t h0014[12];
    };
    static_assert(sizeof(ZoneLevelGrid) == 0x44);

    struct ZoneInstancePool {
        ZoneInstance* instances;
        uint32_t capacity;
        uint32_t count;
        uint32_t growth;
    };

    struct ZonesContext {
        uint32_t h0000[0x35];
        ZoneLevelGrid levels[5];
        uint32_t h0228[2];
        ZoneInstancePool pools[5];
        uint32_t h0280[0x6E];
    };
    static_assert(offsetof(ZonesContext, levels) == 0xD4);
    static_assert(offsetof(ZonesContext, pools) == 0x230);
    static_assert(sizeof(ZonesContext) == 0x438);

    inline const ZoneInstance* GetZoneSlotInstances(const ZonesContext& zones, const uint32_t slot, uint32_t* count)
    {
        *count = slot >> 29;
        if (!*count || *count > 5) return nullptr;
        const auto& pool = zones.pools[*count - 1];
        const auto first = slot & 0xFFFFFF;
        if (!pool.instances || first + *count > pool.count * *count) return nullptr;
        return pool.instances + first;
    }

    struct ObjectHandle {
        void* object;
        const char* name;
        uint32_t key;
        uint32_t h000C[2];
    };
    static_assert(sizeof(ObjectHandle) == 0x14);

    struct GrGeosetData {
        const void* vtable;
        uint32_t h0004;
        const uint16_t* indices;
        uint32_t index_count;
        uint32_t h0010[3];
        const uint8_t* vertices;
        uint32_t vertex_bytes;
        uint32_t h0024[10];
        uint32_t fvf;
        uint32_t vertex_count;
        uint32_t stride;
    };
    static_assert(offsetof(GrGeosetData, vertices) == 0x1C);
    static_assert(offsetof(GrGeosetData, fvf) == 0x4C);
    static_assert(sizeof(GrGeosetData) == 0x58);

    struct GrGeoset {
        const void* vtable;
        uint32_t h0004;
        uint32_t id;
        uint32_t type;
        const GrGeosetData* data;
    };

    struct GrIdManager {
        const void* const* objects;
        uint32_t capacity;
        uint32_t count;
        uint32_t h000C[5];
        CRITICAL_SECTION lock;
    };
    static_assert(offsetof(GrIdManager, lock) == 0x20 && sizeof(GrIdManager) == 0x38);

    struct GrCamera {
        const void* vtable;
        uint32_t h0004;
        uint32_t id;
        uint32_t type;
        uint32_t h0010;
        float view[12];
        uint32_t h0044;
        float projection[12];
        uint32_t flags;
    };
    static_assert(offsetof(GrCamera, projection) == 0x48);
    static_assert(offsetof(GrCamera, flags) == 0x78);

    struct GrBone {
        float rows[12];
        uint32_t flags;
    };
    static_assert(sizeof(GrBone) == 0x34);

    struct GrSubmodel {
        uint32_t h0000[3];
        uint32_t geoset_id;
        uint32_t h0010[7];
        uint32_t color;
        uint32_t h0030[2];
        Vec3f center;
        float radius;
        uint32_t h0048[12];
        uint32_t visible;
    };
    static_assert(offsetof(GrSubmodel, color) == 0x2C && offsetof(GrSubmodel, center) == 0x38 && sizeof(GrSubmodel) == 0x7C);

    struct GrModel {
        const void* vtable;
        uint32_t h0004;
        uint32_t id;
        uint32_t type;
        uint32_t h0010[8];
        uint32_t bone_total;
        uint32_t bones_dirty;
        const uint32_t* submodel_first_bone;
        uint32_t h003C;
        uint32_t submodel_bound_count;
        const GrBone* bones;
        uint32_t h0048;
        uint32_t bone_count;
        uint32_t h0050[0x13];
        const GrSubmodel* submodels;
        uint32_t h00A0;
        uint32_t submodel_count;
    };
    static_assert(offsetof(GrModel, bones) == 0x44);
    static_assert(offsetof(GrModel, submodels) == 0x9C && offsetof(GrModel, submodel_count) == 0xA4);

    struct ModelRenderRecord {
        uint32_t material;
        uint32_t index_counts[3];
        uint32_t vertex_count;
        uint32_t fvf;
        uint32_t h0018[3];
    };
    static_assert(sizeof(ModelRenderRecord) == 0x24);

    struct ModelGeometry {
        uint32_t h0000[0x28];
        const ModelRenderRecord* const* render_records;
        uint32_t record_count;
        const ObjectHandle* const* geosets;
        uint32_t h00AC[5];
        uint32_t texture_count;
        const wchar_t* const* texture_files;
        uint32_t h00C8[15];
        uint32_t material_count;
        uint32_t stage_count;
        uint32_t h010C[2];
        const uint32_t* const* stage_fields;
    };
    static_assert(offsetof(ModelGeometry, geosets) == 0xA8);
    static_assert(offsetof(ModelGeometry, texture_files) == 0xC4);
    static_assert(offsetof(ModelGeometry, stage_fields) == 0x114);

    struct Model {
        uint32_t h0000[2];
        const ModelGeometry* geometry;
        uint32_t h000C;
        Vec3f position;
        Vec3f axis_a;
        Vec3f axis_b;
        float scale;
        const ObjectHandle* gr_model;
        uint32_t h003C[0x1E];
        const ObjectHandle* blit_textures[6];
        uint32_t h00CC[6];
        uint32_t flags;
    };
    static_assert(offsetof(Model, scale) == 0x34);
    static_assert(offsetof(Model, gr_model) == 0x38 && offsetof(Model, blit_textures) == 0xB4);

    struct GrTextureData {
        const void* vtable;
        uint32_t h0004[3];
        const uint8_t* const* level_bits;
        uint32_t width;
        uint32_t height;
        uint32_t h001C[5];
        uint32_t flags;
        uint32_t format;
        uint32_t levels;
    };
    static_assert(offsetof(GrTextureData, format) == 0x34 && offsetof(GrTextureData, levels) == 0x38);

    struct GrTexture {
        uint32_t h0000[2];
        const GrTextureData* data;
    };
    static_assert(offsetof(Model, flags) == 0xE4);

    struct ExtendedMapContext {
        uint32_t h0000[0x4C];
        ZonesContext* zones;
    };
    static_assert(offsetof(ExtendedMapContext, zones) == 0x130);
}
