#pragma once
#include <GWCA/Runtime.h>

#include <GWCA/GameContainers/GamePos.h>
#include <GWCA/GameContainers/List.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameContainers/ObjectPool.h>
#include <GWCA/GameContainers/PrioQ.h>
#include <GWCA/Utilities/Export.h>

namespace GW {
    struct PathingMap;
    struct MapProp;
    struct PropByType;
    struct PropModelInfo;
    struct MapOverlay;
    namespace Constants {
        enum class MapID : uint32_t;
    }

    typedef Array<PathingMap> PathingMapArray;

    struct PropsContext {
        /* +h0000 */ uint32_t pad1[0x1b];
        /* +h006C */ Array<TList<PropByType>> propsByType;
        /* +h007C */ uint32_t h007C[0xa];
        /* +h00A4 */ Array<PropModelInfo> propModels;
        /* +h00B4 */ uint32_t h00B4[0x38];
        /* +h0194 */ Array<MapProp*> propArray;
    };
    static_assert(sizeof(PropsContext) == 0x1A4, "struct PropsContext has incorrect size");

    struct MapStaticData {
        /* +h0000 */ void* vtable;
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint32_t map_guid[4]; // MapContext::map_guid
        /* +h0018 */ PathingMapArray map;
        /* +h0028 */ uint32_t h0028;
        /* +h002C */ uint32_t h002C;
        /* +h0030 */ uint32_t h0030;
        /* +h0034 */ uint32_t h0034;
        /* +h0038 */ uint32_t h0038;
        /* +h003C */ uint32_t h003C;
        /* +h0040 */ uint32_t h0040;
        /* +h0044 */ uint32_t h0044;
        /* +h0048 */ uint32_t h0048;
        /* +h004C */ uint32_t h004C;
        /* +h0050 */ uint32_t h0050;
        /* +h0054 */ uint32_t h0054;
        /* +h0058 */ uint32_t h0058;
        /* +h005C */ uint32_t h005C;
        /* +h0060 */ uint32_t h0060;
        /* +h0064 */ uint32_t h0064;
        /* +h0068 */ uint32_t h0068;
        /* +h006C */ uint32_t h006C;
        /* +h0070 */ uint32_t h0070;
        /* +h0074 */ uint32_t h0074;
        /* +h0078 */ uint32_t h0078;
        /* +h007C */ uint32_t h007C;
        /* +h0080 */ uint32_t h0080;
        /* +h0084 */ uint32_t nextTrapezoidId; // Starts at 0, increment everytime a trapezoid is created. It's used to assign a unique trapezoid id to every trapezoid. Used for path finding.
        /* +h0088 */ uint32_t h0088;
        /* +h008C */ GW::Constants::MapID map_id;
        /* +h0090 */ uint32_t h0090;
        /* +h0094 */ uint32_t h0094;
        /* +h0098 */ uint32_t h0098;
        /* +h009C */ uint32_t h009C;
    };
    static_assert(sizeof(MapStaticData) == 0xA0, "struct MapStaticData has incorrect size");

    // Planes blocked but unblockable at runtime (e.g. the Foundry gates); sent by the server, not in the dat file.
    typedef BaseArray<uint32_t> BlockedPlaneArray;
    static_assert(sizeof(BlockedPlaneArray) == 0xC, "struct BlockedPlaneArray has incorrect size");

    // The game leak this type name and it's `IPath::PathNode`
    struct PathNode {
        /* +h0000 */ uint32_t closed;
        /* +h0004 */ float costToNode;
        /* +h0008 */ PrioQLink<PathNode*> priority;
        /* +h0018 */ GamePos nodePos; // This position is a guess on the best position to pass through. It's usually on one of the 4 edges of a trapezoid.
        /* +h0024 */ struct PathingTrapezoid *currentTrapezoid;
        /* +h0028 */ PathNode *parentPathMap;
    };
    static_assert(sizeof(PathNode) == 0x2C, "struct PathNode has incorrect size");

    typedef BaseArray<PathNode*> PathNodeArray;
    static_assert(sizeof(PathNodeArray) == 0xC, "struct PathNodeArray has incorrect size");

    struct NodeCache {
        /* +h0000 */ uint32_t* cachedCount;
        /* +h0004 */ uint32_t m_mask;
        /* +h0008 */ BaseArray<uint32_t> buffer;
    };
    static_assert(sizeof(NodeCache) == 0x14, "struct NodeCache has incorrect size");

    struct PathWaypoint {
        /* +h0000 */ float x;
        /* +h0004 */ float y;
        /* +h0008 */ float width;
        /* +h000C */ float height;
        /* +h0010 */ uint32_t plane;
        /* +h0014 */ PathingTrapezoid *nextTrap;
    };
    static_assert(sizeof(PathWaypoint) == 0x18, "struct PathWaypoint has incorrect size");

    struct PathContext {
        /* +h0000 */ MapStaticData* staticData;
        /* +h0004 */ BlockedPlaneArray blockedPlanes;
        /* +h0010 */ PathNodeArray pathNodes; // This array of pathNodes are indexed with the trapezoid id.
        /* +h001C */ NodeCache nodeCache;
        /* +h0030 */ PrioQ<PathNode> openList;
        /* +h0044 */ ObjectPool freeIPathNode;
        /* +h0050 */ Array<PathNode*> allocatedPathNodes; // This is just an array of all allocated path nodes used to cleanup. The order is the allocation order.
        /* +h0060 */ uint32_t h0060;
        /* +h0064 */ Array<PathWaypoint> waypoints;
        /* +h0074 */ Array<struct Node*> nodeStack;
        /* +h0084 */ uint32_t h0084;
        /* +h0088 */ uint32_t h0088;
        /* +h008C */ uint32_t h008C;
        /* +h0090 */ uint32_t h0090;
    };
    static_assert(sizeof(PathContext) == 0x94, "struct PathContext has incorrect size");

    // The game can optionally load "PathEngine.dll" for path finding; unclear if third party or their own dev name.
    struct PathEngineContext {
        /* +h0000 */ void *engine; // the interface object the dll's create function returns
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint32_t h0008; // what the engine's method at vtable +0x20 returns for 6 and a table of constants
        /* +h000C */ void *error_handler; // a 4 byte object (one vtable) handed to the dll's create function
        /* +h0010 */ HMODULE hDll;
        /* +h0014 */ uint32_t pfnCreateInterface;
    };
    static_assert(sizeof(PathEngineContext) == 0x18, "struct PathEngineContext has incorrect size");

    // Point lights baked into the map, parsed from its "LITE" chunk by Engine\Map\MapLight.cpp.
    // Torches, braziers and campfires are these, not props with a glow texture.
    struct MapLightDescriptor {
        /* +h0000 */ Vec3f position;
        /* +h000C */ uint8_t red;
        /* +h000D */ uint8_t green;
        /* +h000E */ uint8_t blue;
        /* +h000F */ uint8_t h000F;
        /* +h0010 */ float intensity; // colour bytes are premultiplied by intensity / 255 when the light is built
        /* +h0014 */ float inner_range;
        /* +h0018 */ float outer_range;
    };
    static_assert(sizeof(MapLightDescriptor) == 0x1C, "struct MapLightDescriptor has incorrect size");

    // Field layout taken from MapLightApplyDescriptor, which hands each field straight to a GrLight setter:
    //   GrLightSetColour(light, &desc->red, desc->intensity), GrLightSetPosition(light, &desc->position, 0),
    //   GrLightSetRange(light, desc->inner_range, desc->outer_range)
    struct MapLightContext {
        /* +h0000 */ Array<MapLightDescriptor> descriptors;
        /* +h0010 */ Array<uint32_t> lights; // HGrLight handles, parallel to descriptors (same count)
    };
    static_assert(sizeof(MapLightContext) == 0x20, "struct MapLightContext has incorrect size");

    // The map's "Water" chunk (IMap::CWater). Only the fields below are confirmed.
    struct MapWaterContext {
        /* +h0000 */ uint32_t h0000[0x2b];
        /* +h00AC */ uint32_t scene_program; // the single handle water contributes to the scene program list
        /* +h00B0 */ uint32_t h00B0[0xc];
        /* +h00E0 */ uint32_t shader_programs[2]; // two of the four per-map shader programs, chosen by quality
        /* +h00E8 */ uint32_t h00E8;
        /* +h00EC */ float plane_z; // world height of the water plane
        /* +h00F0 */ uint32_t h00F0[0x2a];
        /* +h0198 */ uint32_t shader_programs2[2]; // the other two quality variants
    };
    static_assert(sizeof(MapWaterContext) == 0x1A0, "struct MapWaterContext has incorrect size");

    // === terrain textures / baked terrain shadows ===
    //
    // GW bakes the map's static terrain shadows into the terrain textures, and streams them in
    // per tile. The data lives in two layers, both reachable from the terrain texture context:
    //   1. a per-texel bitmask, entropy coded per tile and decoded on demand into a scratch
    //      buffer (soft edges, detail) - TrnTexShadowDecompressTile;
    //   2. a per-block "this whole block is in shadow" bitmask, held in the map's own data and
    //      tested first - a set bit fills the block flat with the shadow colour without ever
    //      consulting layer 1 - TrnTexComposeTileLighting.
    // Clearing only layer 1 leaves the solid interiors of large shadows behind, which is what
    // makes layer 2 worth documenting.

    // 32x32 blocks, one bit each, MSB first, 4 bytes per row; 0x80 bytes in total.
    // Quality 0 walks it as two 16-row halves (the second at +0x40), every other quality walks
    // all 32 rows in one pass - both reach exactly 0x80 bytes, so that is the whole mask.
    typedef uint8_t TerrainBlockShadowMask[0x80];

    // One per terrain tile, indexed by `shadow_grid_width * tile_y + tile_x`.
    struct TerrainShadowRecord {
        /* +h0000 */ void* compressed_stream; // layer 1, entropy coded, decoded per tile
        /* +h0004 */ void* compressed_stream_end;
        /* +h0008 */ TerrainBlockShadowMask* block_mask; // layer 2, the map's own data - not scratch
    };
    static_assert(sizeof(TerrainShadowRecord) == 0xC, "struct TerrainShadowRecord has incorrect size");

    struct TerrainTexTile {
        /* +h0000 */ uint32_t h0000[3];
        /* +h000C */ uint32_t tile_x;
        /* +h0010 */ uint32_t tile_y;
        /* +h0014 */ uint32_t state; // set to 2 once the tile's shadow layer has been decoded
        /* +h0018 */ uint32_t h0018; // zeroed alongside the state above
    };

    // A single streamed terrain texture. Only the two fields below are confirmed, so no size assert.
    struct TerrainTexture {
        /* +h0000 */ uint32_t h0000[0x27];
        /* +h009C */ uint32_t stream_flags; // bit 0x800: decompress + upload still pending
        /* +h00A0 */ uint32_t h00A0[0x37];
        /* +h017C */ TerrainTexTile* tile; // tagged pointer: null, or bit 0 set, means no tile
    };

    // The map's "Terrain" chunk, MapContext::terrain: the height field, then the terrain texture context (`TrnTex`).
    // 0xB3C8 bytes, mapped as far as the baked shadows.
    struct TerrainTexContext {
        /* +h0000 */ uint32_t h0000;
        /* +h0004 */ uint32_t dim_x; // tiles, a multiple of 32, at most 4096
        /* +h0008 */ uint32_t dim_y;
        /* +h000C */ uint32_t chunks_x; // dim_x / 32
        /* +h0010 */ uint32_t chunks_y;
        /* +h0014 */ uint32_t flags; // MapContext::param_flags
        /* +h0018 */ Vec2f min_pos; // the map's bounds grown to whole chunks; the grid starts at (min_pos.x, max_pos.y)
        /* +h0020 */ Vec2f max_pos;
        /* +h0028 */ uint32_t h0028[4];
        /* +h0038 */ uint32_t height_chunks_per_row; // the create fills all but the last column and the last row
        /* +h003C */ uint32_t height_chunk_rows;
        /* +h0040 */ BaseArray<float*> height_chunks; // height_chunks_per_row * height_chunk_rows of them, 32x32 values each
        /* +h004C */ uint32_t h004C[0x17];
        // The bound tested by the game itself before indexing, so a tile outside the grid is
        // simply "no baked shadow" rather than a read off the end.
        /* +h00A8 */ BaseArray<TerrainShadowRecord> shadow_records;
        // Row stride for the index above. The three fields at +0xA8/+0xB0/+0xB4 read equally well
        // as an Array<TerrainShadowRecord> whose m_param happens to be the width; naming it is
        // the more useful of two identical layouts.
        /* +h00B4 */ uint32_t shadow_grid_width;
        /* +h00B8 */ uint32_t h00B8[0x4E];
        /* +h01F0 */ float shadow_sun_height; // radians; the sun the baked terrain shadows were cast by, 40 degrees unless the map gives one
        /* +h01F4 */ Vec3f shadow_sun_direction; // (cos, 0, sin) of the height above
        /* +h0200 */ uint32_t h0200[0xB9];
        // Scratch, shared by every tile this context streams: layer 1 is decoded here and
        // uploaded, then the buffer is reused for the next tile. 0x110 rows of 0x22 bytes =
        // 272x272 bits, one per terrain texel. A SET bit is shadow, a clear bit is lit.
        /* +h04E4 */ uint8_t decoded_shadow_tile[0x110][0x22];
    };
    // Self-check on the padding above; the real object is at least this big, not exactly.
    static_assert(sizeof(TerrainTexContext) == 0x2904, "struct TerrainTexContext has incorrect layout");

    // A row of the map's "Locations" chunk. The client loads them and never reads them back.
    struct MapLocation {
        /* +h0000 */ Vec2f position;
        /* +h0008 */ float h0008;
        /* +h000C */ float h000C;
    };
    static_assert(sizeof(MapLocation) == 0x10, "struct MapLocation has incorrect size");

    struct MapLocationsContext {
        /* +h0000 */ Array<MapLocation> locations[2]; // by the type of the sub chunk they came in
    };
    static_assert(sizeof(MapLocationsContext) == 0x20, "struct MapLocationsContext has incorrect size");

    // A row of the first two lists of the map's "Mission" chunk.
    struct MapSpawnPoint {
        /* +h0000 */ Vec2f position;
        /* +h0008 */ float angle; // radians: a signed byte of the file times pi / 127
        /* +h000C */ uint32_t h000C;
    };
    static_assert(sizeof(MapSpawnPoint) == 0x10, "struct MapSpawnPoint has incorrect size");

    // A row of the "Mission" chunk's third list: two dwords kept as the file holds them.
    struct MapMissionEntry {
        /* +h0000 */ uint32_t h0000;
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ uint32_t h0008[2]; // always 0
    };
    static_assert(sizeof(MapMissionEntry) == 0x10, "struct MapMissionEntry has incorrect size");

    struct MapSightData; // 0x84 bytes, not mapped: the map's guid and bounds, the sight models (0x38 bytes each), a hash of their ids

    // The map's "Sight" chunk: what blocks a line of sight.
    struct MapSightContext {
        /* +h0000 */ MapSightData* data;
        /* +h0004 */ BaseArray<uint32_t> h0004; // one per model
        /* +h0010 */ BaseArray<uint32_t> model_states; // one per model: the gadget client stores a state for the model an id names
        /* +h001C */ uint32_t h001C;
    };
    static_assert(sizeof(MapSightContext) == 0x20, "struct MapSightContext has incorrect size");

    struct MapCollisionPoint {
        /* +h0000 */ Vec2f position;
        /* +h0008 */ float h0008; // a byte of the file
    };
    static_assert(sizeof(MapCollisionPoint) == 0xC, "struct MapCollisionPoint has incorrect size");

    struct MapCollisionObject {
        /* +h0000 */ uint32_t index;
        /* +h0004 */ uint32_t point_count;
        /* +h0008 */ MapCollisionPoint* points; // into MapCollisionContext::points
        /* +h000C */ uint32_t h000C;
    };
    static_assert(sizeof(MapCollisionObject) == 0x10, "struct MapCollisionObject has incorrect size");

    // The map's "Collision" chunk.
    struct MapCollisionContext {
        /* +h0000 */ Array<MapCollisionObject*> objects;
        /* +h0010 */ Array<MapCollisionPoint> points;
    };
    static_assert(sizeof(MapCollisionContext) == 0x20, "struct MapCollisionContext has incorrect size");

    struct MapCubeMapSample {
        /* +h0000 */ Vec3f position;
        /* +h000C */ uint32_t texture; // HGrTexture handle of the cube texture
        /* +h0010 */ uint32_t flags;
    };
    static_assert(sizeof(MapCubeMapSample) == 0x14, "struct MapCubeMapSample has incorrect size");

    // The map's "CubeMap" chunk: cube textures sampled at points of the map.
    struct MapCubeMapContext {
        /* +h0000 */ Array<MapCubeMapSample> samples; // the one nearest to a point gives its texture
        /* +h0010 */ uint32_t default_texture; // HGrTexture handle used when the map has no sample; made on first use
    };
    static_assert(sizeof(MapCubeMapContext) == 0x14, "struct MapCubeMapContext has incorrect size");

    // The map's "Environment" chunk. Only the field below is confirmed.
    struct MapEnvironmentContext {
        /* +h0000 */ uint32_t h0000[0x5D];
        /* +h0174 */ float sun_height; // radians, blended between the map's environment zones; lights the scene, the sun always lies towards -x
        /* +h0178 */ uint32_t h0178[0xC5];
    };
    static_assert(sizeof(MapEnvironmentContext) == 0x48C, "struct MapEnvironmentContext has incorrect size");

    struct MapOccluder {
        /* +h0000 */ uint32_t h0000;
        /* +h0004 */ Array<Vec3f> points;
        /* +h0014 */ Vec3f center; // the mean of the points
        /* +h0020 */ uint32_t h0020; // a handle, closed with the occluder
    };
    static_assert(sizeof(MapOccluder) == 0x24, "struct MapOccluder has incorrect size");

    // The map's "Occluders" chunk.
    struct MapOccludersContext {
        /* +h0000 */ Array<MapOccluder*> occluders;
        /* +h0010 */ uint32_t h0010[6]; // the root of a tree of the occluders
        /* +h0028 */ uint32_t h0028; // set to 1 by each occluder added
        /* +h002C */ uint32_t h002C;
    };
    static_assert(sizeof(MapOccludersContext) == 0x30, "struct MapOccludersContext has incorrect size");

    struct MapShoreChain; // 0x38 bytes, not mapped

    // The map's "Shore" chunk.
    struct MapShoreContext {
        /* +h0000 */ Array<MapShoreChain*> chains;
        /* +h0010 */ uint32_t h0010[0x2a];
    };
    static_assert(sizeof(MapShoreContext) == 0xB8, "struct MapShoreContext has incorrect size");

    struct MapSoundEmitter {
        /* +h0000 */ wchar_t* sound; // heard at full volume inside the inner range, fading out to the outer one
        /* +h0004 */ wchar_t* sound2; // one emitter's alone is heard: full inside the inner range, fading out to the middle one
        /* +h0008 */ Vec2f position;
        /* +h0010 */ float inner_range_sq; // squared distances
        /* +h0014 */ float mid_range_sq;
        /* +h0018 */ float outer_range_sq;
    };
    static_assert(sizeof(MapSoundEmitter) == 0x1C, "struct MapSoundEmitter has incorrect size");

    // The map's "Sound" chunk: the sounds placed on the map.
    struct MapSoundContext {
        /* +h0000 */ MapSoundEmitter ambient; // the map's own two sounds, heard where the emitters leave room; only its two names are read
        /* +h001C */ Array<MapSoundEmitter> emitters;
        /* +h002C */ uint32_t h002C[0xc]; // two 0x18 byte sets, each with an array of handles
    };
    static_assert(sizeof(MapSoundContext) == 0x5C, "struct MapSoundContext has incorrect size");

    // The map's "VisData" chunk: heights on a grid.
    struct MapVisDataContext {
        /* +h0000 */ uint32_t width;
        /* +h0004 */ uint32_t height;
        // First width * height dword offsets into the array itself (0xFFFFFFFF: none); at an offset, a base and a
        // step (two floats), then 0x100 run-length coded heights.
        /* +h0008 */ BaseArray<uint8_t> heights;
    };
    static_assert(sizeof(MapVisDataContext) == 0x14, "struct MapVisDataContext has incorrect size");

    struct ObjectHandle;

    // A kind of scenery the map scatters (Engine\Map\Zones\ZnDef).
    struct MapZoneDefinition {
        /* +h0000 */ uint32_t level;
        /* +h0004 */ uint32_t h0004;
        /* +h0008 */ float fade_distance;
        /* +h000C */ float spacing;
        /* +h0010 */ float h0010;
        /* +h0014 */ float density;
        /* +h0018 */ float scale_variance;
        /* +h001C */ uint32_t pattern;
        /* +h0020 */ uint32_t model_count;
        /* +h0024 */ float* pick_chances; // model_count of each array below
        /* +h0028 */ uint32_t* model_flags;
        /* +h002C */ wchar_t** model_files; // 3-wchar file references
        /* +h0030 */ void** model_info;
        /* +h0034 */ float* h0034;
    };
    static_assert(sizeof(MapZoneDefinition) == 0x38, "struct MapZoneDefinition has incorrect size");

    // One placed piece of zone scenery (ZnZonePop).
    struct MapZoneInstance {
        /* +h0000 */ ObjectHandle* model; // an 'mdl ' handle or null, but only when level is not 0: level 0 keeps a model-info value here
        /* +h0004 */ uint8_t level;
        /* +h0005 */ uint8_t model_index;
        /* +h0006 */ uint16_t h0006;
        /* +h0008 */ Vec3f position;
        /* +h0014 */ Vec3f forward;
        /* +h0020 */ Vec3f up;
        /* +h002C */ float h002C;
        /* +h0030 */ float fade;
        /* +h0034 */ MapZoneDefinition* definition;
        /* +h0038 */ uint32_t seed;
    };
    static_assert(sizeof(MapZoneInstance) == 0x3C, "struct MapZoneInstance has incorrect size");

    // A grid of slots over the map: a slot's top 3 bits are its instance count c, its low 24 bits the first one's index in pools[c - 1].
    struct MapZoneLevelGrid {
        /* +h0000 */ uint32_t* slots;
        /* +h0004 */ uint32_t capacity;
        /* +h0008 */ uint32_t count; // width * height
        /* +h000C */ uint32_t width;
        /* +h0010 */ uint32_t height;
        /* +h0014 */ uint32_t h0014[12];
    };
    static_assert(sizeof(MapZoneLevelGrid) == 0x44, "struct MapZoneLevelGrid has incorrect size");

    // Instances in runs of the same count; stale entries remain, so reach them through the grids.
    struct MapZoneInstancePool {
        /* +h0000 */ MapZoneInstance* instances;
        /* +h0004 */ uint32_t capacity;
        /* +h0008 */ uint32_t count; // runs
        /* +h000C */ uint32_t growth;
    };
    static_assert(sizeof(MapZoneInstancePool) == 0x10, "struct MapZoneInstancePool has incorrect size");

    // Level-0 zone instances get no model of their own; ZnMapCluster.cpp merges them into one world-space mesh per cluster.
    struct MapZoneCluster {
        /* +h0000 */ Vec2f position;
        /* +h0008 */ float h0008;
        /* +h000C */ Vec2f texture_offset; // into the clusters' shared texture atlas
        /* +h0014 */ ObjectHandle* model; // a 'grmd' GrModel handle: one identity bone, one geoset kept on the CPU
        /* +h0018 */ uint8_t drawn;
        /* +h0019 */ uint8_t flags; // 2: multitextured
        /* +h001A */ uint16_t h001A;
    };
    static_assert(sizeof(MapZoneCluster) == 0x1C, "struct MapZoneCluster has incorrect size");

    // The map's "Zones" chunk: the scattered scenery that is not in the props, such as palms and ground clutter.
    struct MapZonesContext {
        /* +h0000 */ uint32_t h0000[0x35];
        /* +h00D4 */ MapZoneLevelGrid levels[5];
        /* +h0228 */ uint32_t h0228[2];
        /* +h0230 */ MapZoneInstancePool pools[5];
        /* +h0280 */ uint32_t h0280[0x13];
        /* +h02CC */ Array<MapZoneInstance*> draw_instances[2]; // the instances ZnMap's draw walk (0x0076c7e0) visits, one list per pass
        /* +h02EC */ Array<MapZoneCluster*> draw_clusters[2]; // the first pass holds the ground clutter
        /* +h030C */ uint32_t h030C[0x4B];

        // The instances of one grid slot, or null when it has none.
        const MapZoneInstance* GetSlotInstances(uint32_t slot, uint32_t* count) const
        {
            *count = slot >> 29;
            if (!*count || *count > 5) return nullptr;
            const auto& pool = pools[*count - 1];
            const auto first = slot & 0xFFFFFF;
            if (!pool.instances || first + *count > pool.count * *count) return nullptr;
            return pool.instances + first;
        }
    };
    static_assert(offsetof(MapZonesContext, levels) == 0xD4, "struct MapZonesContext has incorrect layout");
    static_assert(offsetof(MapZonesContext, pools) == 0x230, "struct MapZonesContext has incorrect layout");
    static_assert(offsetof(MapZonesContext, draw_clusters) == 0x2EC, "struct MapZonesContext has incorrect layout");
    static_assert(sizeof(MapZonesContext) == 0x438, "struct MapZonesContext has incorrect size");

    // The loaded map. The loader runs one stage per chunk of the map file; a stage stores what it builds here.
    struct MapContext {
        /* +h0000 */ uint32_t map_type; // less than 4
        /* +h0004 */ Vec2f start_pos; // "Map Parameters" map chunk, down to map_guid
        /* +h000c */ Vec2f end_pos;
        /* +h0014 */ uint32_t param_flags; // top byte: above 2 turns on the models' 2x lighting
        /* +h0018 */ uint32_t map_guid[4];
        /* +h0028 */ MapLocationsContext* locations; // "Locations" map chunk
        /* +h002C */ Array<MapSpawnPoint> spawns1; // "Mission" map chunk, down to snapshot_camera
        /* +h003C */ Array<MapSpawnPoint> spawns2;
        /* +h004C */ Array<MapMissionEntry> spawns3;
        /* +h005C */ Vec3f snapshot_camera[2]; // the two points the loading screen asks for
        /* +h0074 */ PathContext* path;
        /* +h0078 */ PathEngineContext* path_engine;
        /* +h007C */ PropsContext* props;
        /* +h0080 */ MapSightContext* sight; // "Sight" map chunk
        /* +h0084 */ TerrainTexContext* terrain; // "Terrain" map chunk
        /* +h0088 */ MapCollisionContext* collision; // "Collision" map chunk (Engine\Map\Collision\CollApi.cpp)
        /* +h008C */ GW::Constants::MapID map_id;
        /* +h0090 */ uint32_t h0090;
        /* +h0094 */ uint32_t h0094;
        /* +h0098 */ uint32_t h0098;
        /* +h009C */ uint32_t h009C;
        /* +h00A0 */ uint32_t h00A0;
        /* +h00A4 */ uint32_t h00A4;
        /* +h00A8 */ uint32_t h00A8;
        /* +h00AC */ uint32_t h00AC;
        /* +h00B0 */ uint32_t update_count; // one more at each update of the map; the props' and the zones' animation is given it
        /* +h00B4 */ Vec3f view_eye;    // cached by GmWorldUpdateView
        /* +h00C0 */ Vec3f view_target;
        /* +h00CC */ Vec3f view_up;
        /* +h00D8 */ uint32_t in_cinematic; // 1 from a cinematic's start to its end
        /* +h00DC */ uint32_t view_flags; // bit 0: view has been updated this frame
        /* +h00E0 */ MapCubeMapContext* cube_map; // "CubeMap" map chunk
        /* +h00E4 */ uint32_t display_mode; // 1 while the path overlay is shown on the terrain
        /* +h00E8 */ MapEnvironmentContext* environment; // "Environment" map chunk
        /* +h00EC */ MapLightContext* lights; // "Light" map chunk
        /* +h00F0 */ double overlay_time; // the overlays' clock: each render of the world adds its time, back to 0 when there is none
        /* +h00F8 */ TList<MapOverlay> overlays; // a MapOverlay is 0xA0 bytes, not mapped
        /* +h0104 */ uint32_t overlays_dirty; // set when the view moves: the overlays fetch the terrain under them again
        /* +h0108 */ uint32_t flags; // bit 0: the overlays are drawn; bit 1: the shore and the water are drawn, decided at each update
        /* +h010C */ Array<uint32_t> render_models; // HGrModel handles: scratch list of the map's own renders (the water's reflection, the snapshot)
        /* +h011C */ MapOccludersContext* occluders; // "Occluders" map chunk
        /* +h0120 */ MapShoreContext* shore; // "Shore" map chunk
        /* +h0124 */ MapSoundContext* sound; // "Sound" map chunk
        /* +h0128 */ MapVisDataContext* vis_data; // "VisData" map chunk
        /* +h012C */ MapWaterContext* water; // "Water" map chunk
        /* +h0130 */ MapZonesContext* zones; // "Zones" map chunk
        /* +h0134 */ uint32_t h0134;
    };
    static_assert(sizeof(MapContext) == 0x138, "struct MapContext has incorrect size");
    MapContext* GetMapContext();
}

namespace GW {
    extern "C" GWCA_API MapContext* __cdecl GW_GetMapContext() noexcept;
}

#if !defined(GWCA_BUILD_EXPORTS)
namespace GW {
    inline MapContext* GetMapContext()
    {
        return GWCA_CALL_C(GW_GetMapContext);
    }
}
#endif
