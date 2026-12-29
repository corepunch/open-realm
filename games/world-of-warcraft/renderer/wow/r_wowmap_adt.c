#include "r_wowmap.h"
#include "common/stb_dbc.h"
#include "renderer/m2/r_dbc.h"
#include "r_wowmap_liquid.h"

/* Transient mesh accumulator for a single ADT during the terrain window rebuild. */
typedef struct {
    uint32_t tile_x, tile_y;
    vertex_t *vertices;
    uint32_t count, capacity;
    box3_t bounds;
    bool failed, missing_terrain;
} wowLiquidLoad_t;

/* Join a decoded layer to its MCNK origin before combining the tile draw. */
static void Wow_LoadLiquidLayer(void *opaque, uint32_t index, wowLiquid_t const *liquid) {
    wowLiquidLoad_t *load = opaque;
    uint32_t chunk_x = index % 16, chunk_y = index / 16;
    uint32_t atlas_x = (load->tile_x - wow_world.alpha_origin_x) * 16 + chunk_x;
    uint32_t atlas_y = (load->tile_y - wow_world.alpha_origin_y) * 16 + chunk_y;
    wowAdtChunk_t *terrain;
    vec3_t points[8 * 8 * 6];
    wowLiquidBuild_t build;
    color32_t color = liquid->kind == WOW_LIQUID_OCEAN
        ? (color32_t){ .r = 30, .g = 55, .b = 100, .a = 150 }
        : (color32_t){ .r = 24, .g = 48, .b = 82, .a = 135 };

    if (load->failed) return;
    if (atlas_x >= WOW_HEIGHT_ATLAS_CHUNKS || atlas_y >= WOW_HEIGHT_ATLAS_CHUNKS) { load->missing_terrain = true; return; }
    terrain = wow_world.height_chunks[atlas_y][atlas_x];
    if (!liquid->mask) return;
    if (!terrain) { load->missing_terrain = true; return; }
    build = (wowLiquidBuild_t){ terrain->position.x, terrain->position.y, WOW_ADT_UNIT_SIZE, points, 0 };
    Wow_BuildLiquidPoints(liquid, &build);
    if (!build.count) return;
    if (load->count + build.count > load->capacity) {
        uint32_t capacity = load->capacity ? load->capacity * 2 : 384;
        vertex_t *vertices;
        while (capacity < load->count + build.count) capacity *= 2;
        vertices = ri.MemAlloc((size_t)capacity * sizeof(*vertices));
        if (!vertices) { fprintf(stderr, "WoW ADT liquid: vertex allocation failed\n"); load->failed = true; return; }
        if (load->vertices) { memcpy(vertices, load->vertices, (size_t)load->count * sizeof(*vertices)); ri.MemFree(load->vertices); }
        load->vertices = vertices; load->capacity = capacity;
    }
    for (uint32_t i = 0; i < build.count; i++) {
        vertex_t *v = &load->vertices[load->count++];
        *v = Wow_Vertex(points[i].x, points[i].y, points[i].z, 0.0f, 0.0f, color);
        Wow_AddBoundsPoint(&load->bounds, &v->position);
    }
}

void Wow_LoadAdt(uint8_t const *data, uint32_t size, uint32_t tile_x, uint32_t tile_y) {
    uint32_t offset = 0;
    char **textures = NULL;
    uint32_t num_textures = 0;
    vertex_t *object_vertices = NULL;
    uint32_t object_vertex_count = 0;
#if !WOW_DEBUG_DOODAD_ERROR_MESHES
    uint8_t const *doodad_names = NULL;
    uint32_t doodad_names_size = 0;
    uint32_t const *doodad_offsets = NULL;
    uint32_t doodad_offset_count = 0;
#endif
    uint8_t const *wmo_names = NULL;
    uint32_t wmo_names_size = 0;
    uint32_t const *wmo_offsets = NULL;
    uint32_t wmo_offset_count = 0;

    while (offset + 8 <= size) {
        uint8_t const *tag = data + offset;
        uint32_t chunk_size = Wow_Read32(data + offset + 4);
        uint8_t const *chunk = data + offset + 8;

        offset += 8;
        if (offset + chunk_size > size) {
            break;
        }

        if (*(uint32_t const *)tag == ID_XETM) {
            Wow_FreeStringList(textures, num_textures);
            textures = Wow_ParseStringBlock(chunk, chunk_size, &num_textures);
        } else if (*(uint32_t const *)tag == ID_XDMM) {
#if !WOW_DEBUG_DOODAD_ERROR_MESHES
            doodad_names = chunk;
            doodad_names_size = chunk_size;
#endif
        } else if (*(uint32_t const *)tag == ID_DIMM) {
#if !WOW_DEBUG_DOODAD_ERROR_MESHES
            doodad_offsets = (uint32_t const *)chunk;
            doodad_offset_count = chunk_size / sizeof(uint32_t);
#endif
        } else if (*(uint32_t const *)tag == ID_OMWM) {
            wmo_names = chunk;
            wmo_names_size = chunk_size;
        } else if (*(uint32_t const *)tag == ID_DIWM) {
            wmo_offsets = (uint32_t const *)chunk;
            wmo_offset_count = chunk_size / sizeof(uint32_t);
        } else if (*(uint32_t const *)tag == ID_FDDM) {
            uint32_t count = chunk_size / sizeof(wowDoodadDef_t);
            wow_world.num_doodads += count;
#if WOW_DEBUG_DOODAD_ERROR_MESHES
            object_vertices = Wow_AppendDoodadErrorMarkers(object_vertices, &object_vertex_count, chunk, chunk_size);
#else
            FOR_LOOP(i, count) {
                wowDoodadDef_t const *def = (wowDoodadDef_t const *)(chunk + i * sizeof(*def));
                cstring_t model_path = Wow_StringRefFromOffsets(doodad_names, doodad_names_size, doodad_offsets, doodad_offset_count, def->name_id);
                Wow_AddDoodadInstance(model_path, def);
            }
#endif
        } else if (*(uint32_t const *)tag == ID_FDOM) {
#if WOW_DEBUG_OBJECT_MARKERS
            object_vertices = Wow_AppendMarkers(object_vertices, &object_vertex_count, chunk, chunk_size, wmo_names, wmo_names_size, wmo_offsets, wmo_offset_count, true);
#else
            uint32_t count = chunk_size / sizeof(wowMapObjDef_t);
            FOR_LOOP(i, count) {
                wowMapObjDef_t const *def = (wowMapObjDef_t const *)(chunk + i * sizeof(*def));
                cstring_t wmo_path = Wow_StringRefFromOffsets(wmo_names, wmo_names_size, wmo_offsets, wmo_offset_count, def->name_id);
                Wow_AddWmoInstance(wmo_path, def);
            }
#endif
        } else if (*(uint32_t const *)tag == ID_KNCM && chunk_size >= 0x80) {
            uint32_t sub = 0x80;
            wowVec3_t pos;
            uint32_t index_x;
            uint32_t index_y;
            uint32_t chunk_flags;
            uint16_t holes;
            uint16_t pred_tex[8];
            uint64_t no_effect_mask;
            uint8_t alpha[4][WOW_ALPHA_TEXELS];
            wowLayer_t layers[4];
            uint32_t layer_count = 0;
            uint8_t const *mcal = NULL;
            uint32_t mcal_size = 0;
            color32_t const *mccv = NULL;
            uint8_t const *mcsh = NULL;
            float heights[WOW_MCVT_COUNT];
            uint8_t normals[WOW_MCVT_COUNT * 3];
            bool has_heights = false;
            bool has_normals = false;
            memset(heights, 0, sizeof(heights));
            memset(normals, 0, sizeof(normals));
            memset(pred_tex, 0, sizeof(pred_tex));
            memset(layers, 0, sizeof(layers));
            memset(alpha, 0, sizeof(alpha));
            no_effect_mask = 0;
            chunk_flags = Wow_Read32(chunk + 0x00);
            index_x = Wow_Read32(chunk + 0x04);
            index_y = Wow_Read32(chunk + 0x08);
            memcpy(&pos, chunk + 0x68, sizeof(pos));
            memcpy(&holes, chunk + 0x3c, sizeof(holes));
            memcpy(pred_tex, chunk + 0x40, sizeof(pred_tex));
            /* No-effect-doodad mask: 64-bit field at MCNK header offset 0x50.
               One bit per 8x8 cell (row-major); 1 = suppress grass. */
            if (chunk_size >= 0x58)
                memcpy(&no_effect_mask, chunk + 0x50, sizeof(no_effect_mask));

            while (sub + 8 <= chunk_size) {
                uint8_t const *subtag = chunk + sub;
                uint32_t sub_size = Wow_Read32(chunk + sub + 4);
                uint8_t const *subchunk = chunk + sub + 8;
                bool is_mcnr = *(uint32_t const *)subtag == ID_RNCM;
                sub += 8;
                if (sub + sub_size > chunk_size) {
                    break;
                }
                if (*(uint32_t const *)subtag == ID_TVCM && sub_size >= sizeof(heights)) {
                    memcpy(heights, subchunk, sizeof(heights));
                    has_heights = true;
                } else if (is_mcnr && sub_size >= sizeof(normals)) {
                    memcpy(normals, subchunk, sizeof(normals));
                    has_normals = true;
                } else if (*(uint32_t const *)subtag == ID_YLCM && sub_size >= sizeof(wowLayer_t)) {
                    layer_count = MIN(sub_size / sizeof(wowLayer_t), 4);
                    memcpy(layers, subchunk, sizeof(*layers) * layer_count);
                } else if (*(uint32_t const *)subtag == ID_LACM) {
                    mcal = subchunk;
                    mcal_size = sub_size;
                } else if (*(uint32_t const *)subtag == ID_VCCM && sub_size >= WOW_MCVT_COUNT * sizeof(color32_t)) {
                    mccv = (color32_t const *)subchunk;
                } else if (*(uint32_t const *)subtag == ID_HSCM && sub_size >= 512) {
                    mcsh = subchunk;
                } else if (*(uint32_t const *)subtag == ID_FRCM) {
                    /* MCRF: uint32[] indices into the tile's MDDF/MODF arrays for doodads/WMOs
                       that overlap this cell. Not needed while we instantiate from root-level
                       MDDF/MODF directly; required later for per-chunk visibility culling. */
                } else if (*(uint32_t const *)subtag == ID_ESCM) {
                    /* MCSE: ambient sound emitter placement records. Audio system only. */
                } else if (!is_mcnr && *(uint32_t const *)subtag != ID_QLCM) {
                    fprintf(stderr, "WoW: unknown MCNK subchunk '%.4s' (%u bytes)\n", (char const *)subtag, sub_size);
                }
                sub += sub_size;
                if (is_mcnr && sub_size == sizeof(normals) && sub + 13 <= chunk_size) {
                    sub += 13;
                }
            }

            if (has_heights) {
                uint32_t atlas_index_x = (tile_x - wow_world.alpha_origin_x) * 16 + index_x;
                uint32_t atlas_index_y = (tile_y - wow_world.alpha_origin_y) * 16 + index_y;
                (void)pred_tex;  /* TODO Phase 1: decode 2-bit per-cell layer map */
                Wow_DecodeAlphaMaps(mcal, mcal_size, layers, layer_count, chunk_flags, alpha);
                /* MCSH: 64×64 baked sun-shadow bitfield, LSB-first, 1 bit per alpha texel.
                   Darken each shadowed texel in all four layers by ≈70% (0xB2/256). */
                if (mcsh) {
                    FOR_LOOP(ti, WOW_ALPHA_TEXELS)
                        if ((mcsh[ti >> 3] >> (ti & 7)) & 1)
                            FOR_LOOP(li, 4) alpha[li][ti] = (uint8_t)((0xB2 * alpha[li][ti]) >> 8);
                }
                Wow_UploadAlphaAtlasChunk(atlas_index_x, atlas_index_y, alpha);
                Wow_AddAdtChunk(pos, atlas_index_x, atlas_index_y, holes, no_effect_mask, alpha, layers, layer_count, textures, num_textures, heights, has_normals ? normals : NULL, mccv, mcsh);
            }
        } else if (*(uint32_t const *)tag == ID_REVM) {
            /* MVER: file format version (always 18 for pre-Cata ADTs). Tag-driven
               scanning makes this redundant; no action needed. */
        } else if (*(uint32_t const *)tag == ID_RDMM) {
            /* MHDR: byte offsets to every other named chunk in the file. Sequential
               tag scanning makes this redundant; no action needed. */
        } else if (*(uint32_t const *)tag == ID_NICM) {
            /* MCIN: 256-entry {offset, size} index into the 16×16 MCNK grid. Sequential
               scanning finds MCNK tags directly; no action needed. */
        } else if (*(uint32_t const *)tag == ID_O2HM) {
            /* Wow_VisitAdtLiquids resolves both liquid formats after all MCNKs are resident. */
        } else if (*(uint32_t const *)tag == ID_OBMF) {
            /* MFBO: two 3×3 height planes defining the min/max flyable altitude per tile
               quadrant. Flight-path clipping only; not relevant to terrain rendering. */
        } else if (*(uint32_t const *)tag == ID_FXTM) {
            /* MTXF: uint32 flags array, one entry per MTEX texture. Flag 0x1 = environment
               cube-map reflection; flag 0x2 = no mip-map. Needed for correct specular /
               cubemap handling; wire up when implementing reflective surfaces. */
        } else {
            /* Log each unknown tag at most once across all tile loads. */
            static uint32_t seen[16]; static uint32_t seen_n = 0;
            uint32_t t = *(uint32_t const *)tag; bool logged = false;
            for (uint32_t i = 0; i < seen_n; i++) if (seen[i] == t) { logged = true; break; }
            if (!logged) {
                fprintf(stderr, "WoW: unknown ADT chunk '%.4s' (%u bytes)\n", (char const *)tag, chunk_size);
                if (seen_n < 16) seen[seen_n++] = t;
            }
        }

        offset += chunk_size;
    }

    if (object_vertex_count) {
        wowAdtChunk_t *marker_chunk = ri.MemAlloc(sizeof(*marker_chunk));
        memset(marker_chunk, 0, sizeof(*marker_chunk));
        marker_chunk->buffer = R_MakeVertexArrayObject(object_vertices, object_vertex_count);
        marker_chunk->textures[0] = tr.texture[TEX_WHITE];
        marker_chunk->textures[1] = tr.texture[TEX_WHITE];
        marker_chunk->textures[2] = tr.texture[TEX_WHITE];
        marker_chunk->textures[3] = tr.texture[TEX_WHITE];
        marker_chunk->num_vertices = object_vertex_count;
        marker_chunk->next = wow_world.chunks;
        wow_world.chunks = marker_chunk;
        wow_world.num_object_vertices += object_vertex_count;
        SAFE_DELETE(object_vertices, ri.MemFree);
    }
    SAFE_DELETE(object_vertices, ri.MemFree);

    Wow_FreeStringList(textures, num_textures);
    wowLiquidLoad_t liquid_load = { .tile_x = tile_x, .tile_y = tile_y, .bounds = Wow_EmptyBounds() };
    wowLiquidSource_t liquid_source = { .data = data, .size = size, .types = &wow_world.liquid_types, .io = &m2_dbc_io };
    if (!Wow_VisitAdtLiquids(&liquid_source, Wow_LoadLiquidLayer, &liquid_load))
        fprintf(stderr, "WoW ADT liquid: failed to decode tile %u,%u\n", (unsigned)tile_x, (unsigned)tile_y);
    if (liquid_load.missing_terrain)
        fprintf(stderr, "WoW ADT liquid: missing terrain height chunks for tile %u,%u\n", (unsigned)tile_x, (unsigned)tile_y);
    if (liquid_load.count && !liquid_load.failed) {
        wowLiquidChunk_t *chunk = ri.MemAlloc(sizeof(*chunk));
        if (chunk) {
            chunk->buffer = R_MakeVertexArrayObject(liquid_load.vertices, liquid_load.count);
            if (chunk->buffer) {
                chunk->num_vertices = liquid_load.count; chunk->bounds = liquid_load.bounds;
                chunk->next = wow_world.liquids; wow_world.liquids = chunk;
            } else { fprintf(stderr, "WoW ADT liquid: vertex buffer creation failed\n"); ri.MemFree(chunk); }
        } else fprintf(stderr, "WoW ADT liquid: chunk allocation failed\n");
    }
    SAFE_DELETE(liquid_load.vertices, ri.MemFree);
    wow_world.num_adts++;
}

void Wow_LoadAdtFile(uint32_t tile_x, uint32_t tile_y) {
    PATHSTR path;
    char name[32];
    uint8_t *data;
    uint32_t size = 0;

    snprintf(name, sizeof(name), "_%u_%u.adt", (unsigned)tile_x, (unsigned)tile_y);
    strlcpy(path, wow_world.map_dir, sizeof(path));
    strlcat(path, "/", sizeof(path));
    strlcat(path, wow_world.map_name, sizeof(path));
    strlcat(path, name, sizeof(path));

    /* Prefer mmap for loose ADT files — avoids a full fread copy of 200-800 KB
     * per tile and lets the OS evict pages under memory pressure. Falls back to
     * a heap read automatically when the file comes from an MPQ archive. */
    data = ri.FS_MmapFile ? ri.FS_MmapFile(path, &size) : NULL;
    if (!data || !size) {
        if (data) { if (ri.FS_MunmapFile) ri.FS_MunmapFile(data); }
        int isize = ri.FS_ReadFile(path, (void **)&data);
        if (isize <= 0 || !data) return;
        Wow_LoadAdt(data, (uint32_t)isize, tile_x, tile_y);
        ri.FS_FreeFile(data);
        return;
    }
    Wow_LoadAdt(data, size, tile_x, tile_y);
    if (ri.FS_MunmapFile) ri.FS_MunmapFile(data);
}

uint8_t const *Wow_FindMainChunk(uint8_t const *data, uint32_t size, uint32_t *main_size) {
    uint32_t offset = 0;

    while (offset + 8 <= size) {
        uint8_t const *tag = data + offset;
        uint32_t chunk_size = Wow_Read32(data + offset + 4);
        offset += 8;
        if (offset + chunk_size > size) {
            break;
        }
        if (*(uint32_t const *)tag == ID_NIAM) {
            *main_size = chunk_size;
            return data + offset;
        }
        offset += chunk_size;
    }
    return NULL;
}

void Wow_LoadWdtFlags(uint8_t const *data, uint32_t size) {
    uint32_t offset = 0;

    wow_world.wdt_flags = 0;
    while (offset + 8 <= size) {
        uint8_t const *tag = data + offset;
        uint32_t chunk_size = Wow_Read32(data + offset + 4);
        uint8_t const *chunk = data + offset + 8;
        offset += 8;
        if (offset + chunk_size > size) {
            break;
        }
        if (*(uint32_t const *)tag == ID_DHPM && chunk_size >= sizeof(uint32_t)) {
            wow_world.wdt_flags = Wow_Read32(chunk);
            return;
        }
        offset += chunk_size;
    }
}

bool Wow_LoadWdtTiles(uint8_t const *data, uint32_t size) {
    uint32_t main_size = 0;
    uint8_t const *main_chunk = Wow_FindMainChunk(data, size, &main_size);
    uint32_t max_entries;
    /* WDT-level WMO placement (global-WMO maps: dungeons, instances) */
    cstring_t wmo_name_blob = NULL;
    uint32_t  wmo_name_blob_size = 0;
    uint32_t const *wmo_offsets = NULL;
    uint32_t  wmo_offset_count = 0;
    uint8_t const *modf_chunk = NULL;
    uint32_t  modf_size = 0;
    uint32_t  offset2 = 0;

    if (!main_chunk || main_size < sizeof(wowWdtMainEntry_t)) {
        return false;
    }

    Wow_LoadWdtFlags(data, size);
    max_entries = main_size / sizeof(wowWdtMainEntry_t);
    FOR_LOOP(tile_y, WOW_WDT_TILES) {
        FOR_LOOP(tile_x, WOW_WDT_TILES) {
            uint32_t i = tile_y * WOW_WDT_TILES + tile_x;
            wowWdtMainEntry_t const *entry;
            if (i >= max_entries) {
                continue;
            }
            entry = (wowWdtMainEntry_t const *)(main_chunk + i * sizeof(*entry));
            wow_world.tiles[tile_x][tile_y].present = (entry->flags & 1) != 0;
        }
    }

    /* Phase 5: for global-WMO maps (MPHD bit 0x01), parse WDT-level MWMO/MWID/MODF */
    if (!(wow_world.wdt_flags & 0x01)) return true;

    while (offset2 + 8 <= size) {
        uint8_t const *tag = data + offset2;
        uint32_t chunk_size = Wow_Read32(data + offset2 + 4);
        uint8_t const *chunk = data + offset2 + 8;
        offset2 += 8;
        if (offset2 + chunk_size > size) break;
        if (*(uint32_t const *)tag == ID_OMWM && chunk_size > 0) {
            wmo_name_blob = (cstring_t)chunk;
            wmo_name_blob_size = chunk_size;
        } else if (*(uint32_t const *)tag == ID_DIWM && chunk_size >= sizeof(uint32_t)) {
            wmo_offsets = (uint32_t const *)chunk;
            wmo_offset_count = chunk_size / sizeof(uint32_t);
        } else if (*(uint32_t const *)tag == ID_FDOM && chunk_size >= sizeof(wowMapObjDef_t)) {
            modf_chunk = chunk;
            modf_size  = chunk_size;
        }
        offset2 += chunk_size;
    }

    if (modf_chunk && modf_size >= sizeof(wowMapObjDef_t)) {
        uint32_t count = modf_size / sizeof(wowMapObjDef_t);
        FOR_LOOP(i, count) {
            wowMapObjDef_t const *def = (wowMapObjDef_t const *)(modf_chunk + i * sizeof(*def));
            cstring_t wmo_path = Wow_StringRefFromOffsets((uint8_t const *)wmo_name_blob,
                                                        wmo_name_blob_size,
                                                        wmo_offsets, wmo_offset_count,
                                                        def->name_id);
            if (wmo_path && *wmo_path) {
                Wow_AddWmoInstance(wmo_path, def);
                fprintf(stderr, "WDT global WMO: %s\n", wmo_path);
            }
        }
    }
    return true;
}

void Wow_LoadMapDbcFlags(void) {
    stbDbc_t h;
    uint8_t *data = NULL;
    int size = ri.FS_ReadFile("DBFilesClient\\Map.dbc", (void **)&data);
    uint8_t const *records_base;
    uint8_t const *strings_base;

    wow_world.use_weighted_blend = false;
    if (!Stb_DbcValid(data, (uint32_t)size, &h)) {
        SAFE_DELETE(data, ri.FS_FreeFile);
        return;
    }

    records_base = Stb_DbcRecords(data);
    strings_base = Stb_DbcStrings(data, &h);

    FOR_LOOP(record_index, h.records) {
        uint8_t const *record = records_base + record_index * h.record_size;
        bool directory_matches = false;
        uint32_t flags0 = Wow_Read32(record + (h.fields - 1) * sizeof(uint32_t));

        FOR_LOOP(field_index, h.fields) {
            uint32_t string_offset = Wow_Read32(record + field_index * sizeof(uint32_t));
            cstring_t value = Stb_DbcString(strings_base, h.string_size, string_offset);
            if (value && *value && !strcasecmp(value, wow_world.map_name)) {
                directory_matches = true;
                break;
            }
        }

        if (directory_matches) {
            wow_world.use_weighted_blend = (flags0 & 0x4) != 0;
            ri.FS_FreeFile(data);
            return;
        }
    }
    ri.FS_FreeFile(data);
}

void Wow_LoadNearbyAdts(int center_x, int center_y) {
    if (wow_world.has_adt_window) {
        if (center_x >= wow_world.adt_center_x - WOW_ADT_RADIUS &&
            center_x <= wow_world.adt_center_x + WOW_ADT_RADIUS &&
            center_y >= wow_world.adt_center_y - WOW_ADT_RADIUS &&
            center_y <= wow_world.adt_center_y + WOW_ADT_RADIUS) {
            return;
        }
        Wow_ClearLoadedAdts();
    }

    /* New working set: bump the generation so textures the reload does not touch
       become reclaimable, then sweep after all tiles load. */
    R_AdvanceTextureGeneration();

    wow_world.alpha_origin_x = center_x - WOW_ADT_RADIUS;
    wow_world.alpha_origin_y = center_y - WOW_ADT_RADIUS;
    wow_world.adt_center_x = center_x;
    wow_world.adt_center_y = center_y;
    wow_world.has_adt_window = true;

    for (int y = center_y - WOW_ADT_RADIUS; y <= center_y + WOW_ADT_RADIUS; y++) {
        for (int x = center_x - WOW_ADT_RADIUS; x <= center_x + WOW_ADT_RADIUS; x++) {
            if (x < 0 || x >= WOW_WDT_TILES || y < 0 || y >= WOW_WDT_TILES) {
                continue;
            }
            if (wow_world.tiles[x][y].present) {
                Wow_LoadAdtFile((uint32_t)x, (uint32_t)y);
            }
        }
    }
    R_ReclaimStreamedTextures(WOW_TEXTURE_KEEP_GENERATIONS);
    fprintf(stderr, "R_DrawWorld: WoW ADT window centered on camera tile %d,%d radius=%d chunks=%u doodads=%u rendered_doodads=%u wmos=%u wmo_batches=%u\n", center_x, center_y, WOW_ADT_RADIUS, (unsigned)wow_world.num_chunks, (unsigned)wow_world.num_doodads, (unsigned)wow_world.num_doodad_instances, (unsigned)wow_world.num_wmos, (unsigned)wow_world.num_wmo_batches);
}

void Wow_LoadCameraAdts(void) {
    int center_x = Wow_TileIndex(tr.viewDef.camerastate[0].origin.y);
    int center_y = Wow_TileIndex(tr.viewDef.camerastate[0].origin.x);

    if (center_x < 0 || center_x >= WOW_WDT_TILES || center_y < 0 || center_y >= WOW_WDT_TILES) {
        static bool logged_outside = false;
        if (!logged_outside) {
            fprintf(stderr, "R_DrawWorld: camera native position %.3f %.3f is outside WoW ADT range -> tile %d,%d\n", tr.viewDef.camerastate[0].origin.x, tr.viewDef.camerastate[0].origin.y, center_x, center_y);
            logged_outside = true;
        }
        return;
    }

    Wow_LoadNearbyAdts(center_x, center_y);
}
