
#include "../../../include/druid.h"

//=====================================================================================================================
// Internal helpers

// total bytes per entity for fields of a given temperature
static u32 getEntitySizeForTemp(StructLayout *layout, FieldTemperature temp)
{
    u32 size = 0;
    for (u32 i = 0; i < layout->count; i++)
    {
        if (layout->fields[i].temperature == temp)
            size += layout->fields[i].size;
    }
    return size;
}

// wire chunk fields[] into the archetype-level flat blocks
static void setupChunkFieldPointers(EntityArena *chunk, StructLayout *layout,
                                    u32 chunkCapacity, u32 totalCapacity,
                                    u32 chunkIndex,
                                    u8 *hotBase, u8 *coldBase)
{
    // no hot base means all fields go to cold
    b8 noSplit = (hotBase == NULL);

    u64 hotFieldOffset  = 0;
    u64 coldFieldOffset = 0;

    for (u32 f = 0; f < layout->count; f++)
    {
        u64 fieldSize = layout->fields[f].size;
        u64 chunkByteOffset = (u64)chunkIndex * chunkCapacity * fieldSize;

        if (!noSplit && layout->fields[f].temperature == FIELD_TEMP_HOT)
        {
            chunk->fields[f] = hotBase + hotFieldOffset + chunkByteOffset;
            hotFieldOffset += fieldSize * totalCapacity;
        }
        else
        {
            chunk->fields[f] = coldBase ? (coldBase + coldFieldOffset + chunkByteOffset) : NULL;
            coldFieldOffset += fieldSize * totalCapacity;
        }
    }
}

static b8 mapPoolIndexToChunkLocal(const Archetype *arch, u32 poolIndex,
                                   u32 *outChunkIdx, u32 *outLocalIdx)
{
    if (!arch || arch->chunkCapacity == 0 || !outChunkIdx || !outLocalIdx)
        return false;

    *outChunkIdx = poolIndex / arch->chunkCapacity;
    *outLocalIdx = poolIndex % arch->chunkCapacity;
    return true;
}

//=====================================================================================================================
// Row-owned store ids (Transform / Render / Body fields)
//
// A row's Transform, Render and Body fields hold ids into the engine stores. Every row
// that does not own an id holds the INVALID value, never 0: a zeroed field would read
// as slot 0, generation 0, which is a live id belonging to someone else.

#define STORE_ID_FIELD_SIZE 4   // TransformID, RenderID and BodyID are each one u32

// Index of the field named exactly `name`, or -1. A field with that name but the
// wrong size is not used, and says so.
static i32 findStoreIdField(StructLayout *layout, const c8 *name)
{
    for (u32 f = 0; f < layout->count; f++)
    {
        if (strcmp(layout->fields[f].name, name) != 0) continue;
        if (layout->fields[f].size == STORE_ID_FIELD_SIZE) return (i32)f;
        WARN("createArchetype: '%s' has a field '%s' of %u bytes; a store id is %u bytes, "
             "so it is treated as an ordinary field", layout->name, name,
             layout->fields[f].size, STORE_ID_FIELD_SIZE);
        return -1;
    }
    return -1;
}

static b8 layoutHasField(const StructLayout *layout, const c8 *name)
{
    for (u32 f = 0; f < layout->count; f++)
    {
        if (strcmp(layout->fields[f].name, name) == 0) return true;
    }
    return false;
}

// One typed accessor per id column, so a column of one kind cannot be read as another.
// The caller checks that the archetype has the field (transformField >= 0 and so on).
static TransformID *transformColumn(Archetype *arch, u32 chunkIdx)
{
    return (TransformID *)arch->arena[chunkIdx].fields[arch->transformField];
}

static RenderID *renderColumn(Archetype *arch, u32 chunkIdx)
{
    return (RenderID *)arch->arena[chunkIdx].fields[arch->renderField];
}

static BodyID *bodyColumn(Archetype *arch, u32 chunkIdx)
{
    return (BodyID *)arch->arena[chunkIdx].fields[arch->bodyField];
}

static void setRowIdsInvalid(Archetype *arch, u32 chunkIdx, u32 localIdx)
{
    if (arch->transformField >= 0)
        transformColumn(arch, chunkIdx)[localIdx] = TRANSFORM_INVALID;
    if (arch->renderField >= 0)
        renderColumn(arch, chunkIdx)[localIdx] = RENDER_INVALID;
    if (arch->bodyField >= 0)
        bodyColumn(arch, chunkIdx)[localIdx] = BODY_INVALID;
}

static b8 archetypeHasStoreIds(const Archetype *arch)
{
    return arch->transformField >= 0 || arch->renderField >= 0 || arch->bodyField >= 0;
}

// Set the id fields of every row in chunks [firstChunk, arenaCount) to INVALID.
// Needed after allocation because new blocks are zeroed.
static void setChunkIdsInvalid(Archetype *arch, u32 firstChunk)
{
    if (!archetypeHasStoreIds(arch)) return;
    for (u32 c = firstChunk; c < arch->arenaCount; c++)
    {
        for (u32 i = 0; i < arch->chunkCapacity; i++)
            setRowIdsInvalid(arch, c, i);
    }
}

// Free the body, renderable and transform this row owns, and mark the row as owning
// none. Transform last: the body and the renderable both point at it.
static void releaseRowIds(Archetype *arch, u32 chunkIdx, u32 localIdx)
{
    if (arch->bodyField >= 0)
    {
        BodyID *column = bodyColumn(arch, chunkIdx);
        bodyDestroy(column[localIdx]);
        column[localIdx] = BODY_INVALID;
    }
    if (arch->renderField >= 0)
    {
        RenderID *column = renderColumn(arch, chunkIdx);
        renderableDestroy(column[localIdx]);
        column[localIdx] = RENDER_INVALID;
    }
    if (arch->transformField >= 0)
    {
        TransformID *column = transformColumn(arch, chunkIdx);
        transformDestroy(column[localIdx]);
        column[localIdx] = TRANSFORM_INVALID;
    }
}

// Turn a pool index into chunk + local index, and check the row is in use.
static b8 resolveLiveRow(Archetype *arch, u32 row, const c8 *caller,
                         u32 *outChunkIdx, u32 *outLocalIdx)
{
    if (!arch || !arch->arena || !arch->layout)
    {
        ERROR("%s: NULL or uncreated archetype", caller);
        return false;
    }
    u32 chunkIdx = 0;
    u32 localIdx = 0;
    if (!mapPoolIndexToChunkLocal(arch, row, &chunkIdx, &localIdx) || chunkIdx >= arch->arenaCount)
    {
        ERROR("%s: row %u is outside archetype '%s'", caller, row, arch->layout->name);
        return false;
    }
    b8 inUse = localIdx < arch->arena[chunkIdx].count;
    if (inUse && FLAG_CHECK(arch->flags, ARCH_BUFFERED))
        inUse = ((b8 *)arch->arena[chunkIdx].fields[0])[localIdx];
    if (!inUse)
    {
        ERROR("%s: row %u of archetype '%s' is not spawned", caller, row, arch->layout->name);
        return false;
    }
    *outChunkIdx = chunkIdx;
    *outLocalIdx = localIdx;
    return true;
}

TransformID archetypeAttachTransform(Archetype *arch, u32 row, Vec3 position,
                                     Vec4 rotation, Vec3 scale)
{
    u32 chunkIdx = 0;
    u32 localIdx = 0;
    if (!resolveLiveRow(arch, row, "archetypeAttachTransform", &chunkIdx, &localIdx))
        return TRANSFORM_INVALID;
    if (arch->transformField < 0)
    {
        ERROR("archetypeAttachTransform: archetype '%s' has no 'Transform' field", arch->layout->name);
        return TRANSFORM_INVALID;
    }

    TransformID *column = transformColumn(arch, chunkIdx);
    if (!transformIDIsInvalid(column[localIdx]))
    {
        ERROR("archetypeAttachTransform: row %u of '%s' already has transform 0x%08X",
              row, arch->layout->name, column[localIdx].value);
        return TRANSFORM_INVALID;
    }

    // TRANSFORM_INVALID when the store is full; transformCreate has logged why.
    TransformID id = transformCreate(position, rotation, scale);
    column[localIdx] = id;
    return id;
}

RenderID archetypeAttachRenderable(Archetype *arch, u32 row, u32 modelID)
{
    u32 chunkIdx = 0;
    u32 localIdx = 0;
    if (!resolveLiveRow(arch, row, "archetypeAttachRenderable", &chunkIdx, &localIdx))
        return RENDER_INVALID;
    if (arch->renderField < 0)
    {
        ERROR("archetypeAttachRenderable: archetype '%s' has no 'Render' field", arch->layout->name);
        return RENDER_INVALID;
    }
    if (arch->transformField < 0)
    {
        ERROR("archetypeAttachRenderable: archetype '%s' has no 'Transform' field to draw at",
              arch->layout->name);
        return RENDER_INVALID;
    }

    TransformID transform = transformColumn(arch, chunkIdx)[localIdx];
    if (!transformIsValid(transform))
    {
        ERROR("archetypeAttachRenderable: row %u of '%s' has no valid transform; "
              "call archetypeAttachTransform first", row, arch->layout->name);
        return RENDER_INVALID;
    }

    RenderID *column = renderColumn(arch, chunkIdx);
    if (!renderableIDIsInvalid(column[localIdx]))
    {
        ERROR("archetypeAttachRenderable: row %u of '%s' already has renderable 0x%08X",
              row, arch->layout->name, column[localIdx].value);
        return RENDER_INVALID;
    }

    RenderID id = renderableCreate(transform, modelID);
    column[localIdx] = id;
    return id;
}

BodyID archetypeAttachBody(Archetype *arch, u32 row, const BodyDesc *desc)
{
    u32 chunkIdx = 0;
    u32 localIdx = 0;
    if (!resolveLiveRow(arch, row, "archetypeAttachBody", &chunkIdx, &localIdx))
        return BODY_INVALID;
    if (arch->bodyField < 0)
    {
        ERROR("archetypeAttachBody: archetype '%s' has no 'Body' field", arch->layout->name);
        return BODY_INVALID;
    }
    if (arch->transformField < 0)
    {
        ERROR("archetypeAttachBody: archetype '%s' has no 'Transform' field for the body to move",
              arch->layout->name);
        return BODY_INVALID;
    }

    TransformID transform = transformColumn(arch, chunkIdx)[localIdx];
    if (!transformIsValid(transform))
    {
        ERROR("archetypeAttachBody: row %u of '%s' has no valid transform; "
              "call archetypeAttachTransform first", row, arch->layout->name);
        return BODY_INVALID;
    }

    BodyID *column = bodyColumn(arch, chunkIdx);
    if (!bodyIDIsInvalid(column[localIdx]))
    {
        ERROR("archetypeAttachBody: row %u of '%s' already has body 0x%08X",
              row, arch->layout->name, column[localIdx].value);
        return BODY_INVALID;
    }

    // BODY_INVALID when the description is bad or the store is full; bodyCreate logged why.
    BodyID id = bodyCreate(transform, desc);
    if (!bodyIDIsInvalid(id))
        bodies->owner[bodyIndex(id)] = (EntityRef){arch, row};
    column[localIdx] = id;
    return id;
}

//=====================================================================================================================
// Spawn helper

// Remove a row made by archetypeSpawn. Removing it frees the ids it already owns.
static void despawnRow(Archetype *arch, u32 row)
{
    if (FLAG_CHECK(arch->flags, ARCH_BUFFERED))
    {
        archetypePoolDespawn(arch, row);
        return;
    }
    // The row was just made, so it is the last in its chunk: removal swaps nothing.
    removeEntityFromArchetype(arch, row / arch->chunkCapacity, row % arch->chunkCapacity);
}

u32 archetypeSpawn(Archetype *arch, Vec3 position, u32 modelID, const BodyDesc *bodyDesc)
{
    if (!arch || !arch->arena || !arch->layout || arch->chunkCapacity == 0)
    {
        ERROR("archetypeSpawn: NULL or uncreated archetype");
        return ARCHETYPE_NO_ROW;
    }

    u32 row = ARCHETYPE_NO_ROW;
    if (FLAG_CHECK(arch->flags, ARCH_BUFFERED))
    {
        row = archetypePoolSpawn(arch);     // logs why when it fails (pool full, ...)
    }
    else
    {
        u64 handle = 0;
        if (createEntityInArchetype(arch, &handle))
        {
            // The handle packs chunk << 16 | index in chunk; the row is chunk * chunkCapacity + index.
            row = (u32)((handle >> 16) & 0xFFFFu) * arch->chunkCapacity + (u32)(handle & 0xFFFFu);
        }
    }
    if (row == ARCHETYPE_NO_ROW)
    {
        ERROR("archetypeSpawn: could not make a row in '%s'", arch->layout->name);
        return ARCHETYPE_NO_ROW;
    }

    // Each step below logs its own reason. On any failure the row is removed again,
    // which frees the transform / renderable that were already attached.
    if (transformIDIsInvalid(archetypeAttachTransform(arch, row, position, quatIdentity(), v3One)))
    {
        ERROR("archetypeSpawn: no transform for a new '%s'; spawn undone", arch->layout->name);
        despawnRow(arch, row);
        return ARCHETYPE_NO_ROW;
    }
    if (arch->renderField >= 0 && renderableIDIsInvalid(archetypeAttachRenderable(arch, row, modelID)))
    {
        ERROR("archetypeSpawn: no renderable for a new '%s'; spawn undone", arch->layout->name);
        despawnRow(arch, row);
        return ARCHETYPE_NO_ROW;
    }
    if (arch->bodyField >= 0 && bodyDesc && bodyIDIsInvalid(archetypeAttachBody(arch, row, bodyDesc)))
    {
        ERROR("archetypeSpawn: no body for a new '%s'; spawn undone", arch->layout->name);
        despawnRow(arch, row);
        return ARCHETYPE_NO_ROW;
    }
    return row;
}

//=====================================================================================================================
// Chunk query helpers

u32 archetypeEntityCount(Archetype *arch)
{
    return arch ? arch->cachedEntityCount : 0;
}

u32 archetypeChunkCount(Archetype *arch)
{
    return arch ? arch->activeChunkCount : 0;
}

void archetypeSetChunkSize(Archetype *arch, u32 sizeBytes)
{
    if (arch) arch->chunkSizeBytes = sizeBytes;
}

//=====================================================================================================================
// Hot/Cold contiguous data accessors

void *archetypeGetHotData(Archetype *arch)
{
    return arch ? arch->hotData : NULL;
}

void *archetypeGetColdData(Archetype *arch)
{
    return arch ? arch->coldData : NULL;
}

u32 archetypeGetHotEntitySize(Archetype *arch)
{
    return arch ? arch->hotEntitySize : 0;
}

u32 archetypeGetColdEntitySize(Archetype *arch)
{
    return arch ? arch->coldEntitySize : 0;
}

void archetypeSetTrigger(Archetype *arch, b8 isTrigger)
{
    if (arch) arch->isTrigger = isTrigger;
}

void archetypeSetCollisionCallbacks(Archetype *arch, CollisionCallbacks cbs)
{
    if (arch) arch->cbs = cbs;
}

// The four one-callback setters. A NULL archetype is a bug in the caller, so unlike the
// two setters above they say so.
static b8 callbackTargetIsValid(Archetype *arch, const c8 *caller)
{
    if (arch) return true;
    ERROR("%s: NULL archetype", caller);
    return false;
}

void archetypeOnTriggerEnter(Archetype *arch, ContactCallback cb)
{
    if (!callbackTargetIsValid(arch, "archetypeOnTriggerEnter")) return;
    arch->cbs.onTriggerEnter = cb;
    if (cb) arch->isTrigger = true;     // trigger callbacks only fire for a trigger archetype
}

void archetypeOnTriggerExit(Archetype *arch, ContactCallback cb)
{
    if (!callbackTargetIsValid(arch, "archetypeOnTriggerExit")) return;
    arch->cbs.onTriggerExit = cb;
    if (cb) arch->isTrigger = true;
}

void archetypeOnCollideEnter(Archetype *arch, ContactCallback cb)
{
    if (!callbackTargetIsValid(arch, "archetypeOnCollideEnter")) return;
    arch->cbs.onCollideEnter = cb;
}

void archetypeOnCollideExit(Archetype *arch, ContactCallback cb)
{
    if (!callbackTargetIsValid(arch, "archetypeOnCollideExit")) return;
    arch->cbs.onCollideExit = cb;
}

//=====================================================================================================================
// createArchetype

b8 createArchetype(StructLayout *layout, u32 capacity, Archetype *outArchetype)
{
    if (outArchetype == NULL || layout == NULL || capacity == 0)
    {
        ERROR("createArchetype: Invalid parameters");
        return false;
    }

    outArchetype->layout = layout;
    outArchetype->capacity = capacity;
    outArchetype->id = 0; // caller sets to unique ID
    outArchetype->transformField = -1;
    outArchetype->renderField = -1;
    outArchetype->bodyField = -1;

    // enforce single-instance archetype
    if (FLAG_CHECK(outArchetype->flags, ARCH_SINGLE) && capacity > 1)
    {
        WARN("createArchetype: ARCH_SINGLE set, clamping capacity to 1");
        capacity = 1;
        outArchetype->capacity = 1;
    }

    // compute chunk capacity from target chunk size
    u32 entitySize = getEntitySize(layout);
    u32 chunkSize = outArchetype->chunkSizeBytes;
    if (chunkSize == 0) chunkSize = CHUNK_DEFAULT_SIZE;
    outArchetype->chunkSizeBytes = chunkSize;

    u32 rawPerChunk = chunkSize / entitySize;
    if (rawPerChunk == 0) rawPerChunk = 1;

    // align down to SIMD width
    u32 perChunk = (rawPerChunk / CHUNK_SIMD_ALIGN) * CHUNK_SIMD_ALIGN;
    if (perChunk == 0) perChunk = rawPerChunk;

    if (FLAG_CHECK(outArchetype->flags, ARCH_SINGLE))
    {
        perChunk = 1;
    }

    outArchetype->chunkCapacity = perChunk;

    // compute hot/cold entity sizes
    u32 hotEntitySize, coldEntitySize;
    if (FLAG_CHECK(outArchetype->flags, ARCH_NO_SPLIT))
    {
        hotEntitySize  = 0;
        coldEntitySize = getEntitySize(layout);
    }
    else
    {
        hotEntitySize  = getEntitySizeForTemp(layout, FIELD_TEMP_HOT);
        coldEntitySize = getEntitySizeForTemp(layout, FIELD_TEMP_COLD);
    }
    outArchetype->hotEntitySize  = hotEntitySize;
    outArchetype->coldEntitySize = coldEntitySize;

    // number of chunks needed
    u32 chunksNeeded = (capacity + perChunk - 1) / perChunk;
    if (chunksNeeded == 0) chunksNeeded = 1;

    u32 totalCapacity = chunksNeeded * perChunk;

    u64 hotTotal  = (u64)hotEntitySize  * totalCapacity;
    u64 coldTotal = (u64)coldEntitySize * totalCapacity;

    outArchetype->hotData  = NULL;
    outArchetype->coldData = NULL;

    if (hotTotal > 0)
    {
        outArchetype->hotData = dalloc((u32)hotTotal, MEM_TAG_ARCHETYPE);
        if (!outArchetype->hotData)
        {
            ERROR("createArchetype: Failed to allocate hot data block (%llu bytes)", hotTotal);
            return false;
        }
        memset(outArchetype->hotData, 0, hotTotal);
    }

    if (coldTotal > 0)
    {
        outArchetype->coldData = dalloc((u32)coldTotal, MEM_TAG_ARCHETYPE);
        if (!outArchetype->coldData)
        {
            ERROR("createArchetype: Failed to allocate cold data block (%llu bytes)", coldTotal);
            if (outArchetype->hotData)
                dfree(outArchetype->hotData, (u32)hotTotal, MEM_TAG_ARCHETYPE);
            return false;
        }
        memset(outArchetype->coldData, 0, coldTotal);
    }

    outArchetype->arena = (EntityArena *)dalloc(
        sizeof(EntityArena) * chunksNeeded, MEM_TAG_ARCHETYPE);

    if (!outArchetype->arena)
    {
        ERROR("createArchetype: Failed to allocate chunk array");
        if (outArchetype->hotData)
            dfree(outArchetype->hotData, (u32)hotTotal, MEM_TAG_ARCHETYPE);
        if (outArchetype->coldData)
            dfree(outArchetype->coldData, (u32)coldTotal, MEM_TAG_ARCHETYPE);
        return false;
    }

    // initialize each chunk as a view into the contiguous blocks
    for (u32 i = 0; i < chunksNeeded; i++)
    {
        EntityArena *chunk = &outArchetype->arena[i];
        memset(chunk, 0, sizeof(EntityArena));
        chunk->entityCount = perChunk;
        chunk->count = 0;
        chunk->layout = layout;
        chunk->entitySize = entitySize;
        chunk->fieldCount = layout->count;
        chunk->ownsData = false;
        chunk->data = NULL;

        chunk->fields = (void **)dalloc(sizeof(void *) * layout->count, MEM_TAG_ARCHETYPE);
        setupChunkFieldPointers(chunk, layout, perChunk, totalCapacity, i,
                                (u8 *)outArchetype->hotData,
                                (u8 *)outArchetype->coldData);
    }

    outArchetype->cachedEntityCount = 0;

    // initialize free-list for buffered archetypes (O(1) pool spawn)
    outArchetype->deadIndices = NULL;
    outArchetype->deadCount = 0;
    if (FLAG_CHECK(outArchetype->flags, ARCH_BUFFERED))
    {
        u32 poolCap = capacity;
        if (outArchetype->poolCapacity > 0)
            poolCap = outArchetype->poolCapacity;

        outArchetype->poolCapacity = poolCap;

        outArchetype->deadIndices = (u32 *)dalloc(
            sizeof(u32) * poolCap, MEM_TAG_ARCHETYPE);

        if (!outArchetype->deadIndices)
        {
            ERROR("createArchetype: Failed to allocate free-list for buffered archetype");
            // clean up
            for (u32 i = 0; i < chunksNeeded; i++)
                dfree(outArchetype->arena[i].fields, sizeof(void *) * layout->count, MEM_TAG_ARCHETYPE);
            dfree(outArchetype->arena, sizeof(EntityArena) * chunksNeeded, MEM_TAG_ARCHETYPE);
            if (outArchetype->hotData) dfree(outArchetype->hotData, (u32)hotTotal, MEM_TAG_ARCHETYPE);
            if (outArchetype->coldData) dfree(outArchetype->coldData, (u32)coldTotal, MEM_TAG_ARCHETYPE);
            return false;
        }

        // reverse fill so spawns return 0,1,2,...
        for (u32 i = 0; i < poolCap; i++)
        {
            outArchetype->deadIndices[poolCap - 1 - i] = i;
        }

        outArchetype->deadCount = poolCap;
    }

    outArchetype->arenaCount = chunksNeeded;
    outArchetype->activeChunkCount = 0;
    outArchetype->capacity = chunksNeeded * perChunk;

    // The one name lookup for store ids; everything else uses these indices.
    outArchetype->transformField = findStoreIdField(layout, "Transform");
    outArchetype->renderField    = findStoreIdField(layout, "Render");
    outArchetype->bodyField      = findStoreIdField(layout, "Body");
    setChunkIdsInvalid(outArchetype, 0);

    // A header generated before the stores carries PositionX/Y/Z instead of a
    // Transform field. Nothing reads those any more, so say so instead of silently
    // drawing and simulating nothing.
    if (outArchetype->transformField < 0 && layoutHasField(layout, "PositionX"))
        ERROR("createArchetype: '%s' has the legacy layout (PositionX/Y/Z fields, no Transform "
              "field), so it is not drawn or simulated. Open it in the editor's Archetypes "
              "panel, click Edit, then Regenerate.", layout->name);

    INFO("createArchetype: '%s' - %u chunks x %u entities, hot=%u bytes/ent, cold=%u bytes/ent",
         layout->name, chunksNeeded, perChunk, hotEntitySize, coldEntitySize);

    return true;
}

//=====================================================================================================================
// destroyArchetype

static void despawnQueueDropArchetype(const Archetype *arch);   // with the despawn queue, below

b8 destroyArchetype(Archetype *arch)
{
    if (arch == NULL)
    {
        ERROR("destroyArchetype: Invalid archetype");
        return false;
    }

    // Removals still queued for this archetype would hit freed (or, in the editor, reused)
    // memory, and function pointers into a game DLL that is about to be unloaded must not
    // survive into the next Play.
    despawnQueueDropArchetype(arch);
    memset(&arch->cbs, 0, sizeof(arch->cbs));
    arch->isTrigger = false;

    // Give back every store id a row still owns. Dead buffered rows and unused
    // rows hold INVALID, which the destroy calls skip.
    if (arch->arena && archetypeHasStoreIds(arch))
    {
        for (u32 c = 0; c < arch->arenaCount; c++)
        {
            for (u32 i = 0; i < arch->arena[c].count; i++)
                releaseRowIds(arch, c, i);
        }
    }

    // save counts before zeroing
    u32 savedArenaCount = arch->arenaCount;
    u32 savedChunkCap   = arch->chunkCapacity;

    if (arch->hotData)
    {
        u64 hotTotal = (u64)arch->hotEntitySize * savedChunkCap * savedArenaCount;
        dfree(arch->hotData, (u32)hotTotal, MEM_TAG_ARCHETYPE);
        arch->hotData = NULL;
    }

    if (arch->coldData)
    {
        u64 coldTotal = (u64)arch->coldEntitySize * savedChunkCap * savedArenaCount;
        dfree(arch->coldData, (u32)coldTotal, MEM_TAG_ARCHETYPE);
        arch->coldData = NULL;
    }

    if (arch->arena)
    {
        for (u32 i = 0; i < savedArenaCount; i++)
        {
            if (arch->arena[i].fields)
            {
                dfree(arch->arena[i].fields,
                      sizeof(void *) * arch->arena[i].fieldCount, MEM_TAG_ARCHETYPE);
                arch->arena[i].fields = NULL;
            }
        }
        dfree(arch->arena, sizeof(EntityArena) * savedArenaCount, MEM_TAG_ARCHETYPE);
        arch->arena = NULL;
        arch->arenaCount = 0;
        arch->activeChunkCount = 0;
    }

    if (arch->deadIndices)
    {
        u32 poolCap = (arch->poolCapacity > 0) ? arch->poolCapacity : arch->capacity;
        dfree(arch->deadIndices, sizeof(u32) * poolCap, MEM_TAG_ARCHETYPE);
        arch->deadIndices = NULL;
        arch->deadCount = 0;
    }

    return true;
}

//=====================================================================================================================
// Entity creation / removal (chunk-aware)

// grow archetype by reallocating contiguous blocks, copies field-by-field
static b8 archetypeGrow(Archetype *arch, u32 newChunkCount)
{
    u32 oldCount = arch->arenaCount;
    StructLayout *layout = arch->layout;
    u32 perChunk = arch->chunkCapacity;

    u32 oldTotalCap = oldCount * perChunk;
    u32 newTotalCap = newChunkCount * perChunk;

    u64 oldHotTotal  = (u64)arch->hotEntitySize  * oldTotalCap;
    u64 oldColdTotal = (u64)arch->coldEntitySize * oldTotalCap;
    u64 newHotTotal  = (u64)arch->hotEntitySize  * newTotalCap;
    u64 newColdTotal = (u64)arch->coldEntitySize * newTotalCap;

    // realloc hot block
    void *newHotData = arch->hotData;
    if (arch->hotEntitySize > 0)
    {
        newHotData = dalloc((u32)newHotTotal, MEM_TAG_ARCHETYPE);
        if (!newHotData) return false;
        memset(newHotData, 0, newHotTotal);
        if (arch->hotData)
        {
            u32 oldOff = 0, newOff = 0;
            for (u32 f = 0; f < layout->count; f++)
            {
                if (layout->fields[f].temperature != FIELD_TEMP_HOT) continue;
                u32 fs = layout->fields[f].size;
                memcpy((u8 *)newHotData + newOff, (u8 *)arch->hotData + oldOff, (u64)fs * oldTotalCap);
                oldOff += fs * oldTotalCap;
                newOff += fs * newTotalCap;
            }
            dfree(arch->hotData, (u32)oldHotTotal, MEM_TAG_ARCHETYPE);
        }
    }

    // realloc cold block
    void *newColdData = arch->coldData;
    if (arch->coldEntitySize > 0)
    {
        newColdData = dalloc((u32)newColdTotal, MEM_TAG_ARCHETYPE);
        if (!newColdData)
        {
            if (arch->hotEntitySize > 0 && newHotData != arch->hotData)
                dfree(newHotData, (u32)newHotTotal, MEM_TAG_ARCHETYPE);
            return false;
        }
        memset(newColdData, 0, newColdTotal);
        if (arch->coldData)
        {
            u32 oldOff = 0, newOff = 0;
            for (u32 f = 0; f < layout->count; f++)
            {
                if (layout->fields[f].temperature != FIELD_TEMP_COLD) continue;
                u32 fs = layout->fields[f].size;
                memcpy((u8 *)newColdData + newOff, (u8 *)arch->coldData + oldOff, (u64)fs * oldTotalCap);
                oldOff += fs * oldTotalCap;
                newOff += fs * newTotalCap;
            }
            dfree(arch->coldData, (u32)oldColdTotal, MEM_TAG_ARCHETYPE);
        }
    }

    arch->hotData  = newHotData;
    arch->coldData = newColdData;

    // grow arena metadata array
    u64 oldArenaSize = sizeof(EntityArena) * oldCount;
    u64 newArenaSize = sizeof(EntityArena) * newChunkCount;
    EntityArena *newArena = (EntityArena *)dalloc((u32)newArenaSize, MEM_TAG_ARCHETYPE);
    if (!newArena) return false;
    memset(newArena, 0, newArenaSize);
    memcpy(newArena, arch->arena, oldArenaSize);
    dfree(arch->arena, (u32)oldArenaSize, MEM_TAG_ARCHETYPE);
    arch->arena = newArena;

    // re-wire existing chunk field pointers
    for (u32 i = 0; i < oldCount; i++)
    {
        setupChunkFieldPointers(&arch->arena[i], layout, perChunk, newTotalCap, i,
                                (u8 *)arch->hotData, (u8 *)arch->coldData);
    }

    u32 entitySize = getEntitySize(layout);
    for (u32 i = oldCount; i < newChunkCount; i++)
    {
        EntityArena *chunk = &arch->arena[i];
        chunk->entityCount = perChunk;
        chunk->count = 0;
        chunk->layout = layout;
        chunk->entitySize = entitySize;
        chunk->fieldCount = layout->count;
        chunk->ownsData = false;
        chunk->data = NULL;

        chunk->fields = (void **)dalloc(sizeof(void *) * layout->count, MEM_TAG_ARCHETYPE);
        setupChunkFieldPointers(chunk, layout, perChunk, newTotalCap, i,
                                (u8 *)arch->hotData, (u8 *)arch->coldData);
    }

    arch->arenaCount = newChunkCount;
    arch->capacity = newTotalCap;
    setChunkIdsInvalid(arch, oldCount);

    return true;
}

u8 createEntityInArchetype(Archetype *arch, u64 *outEntity)
{
    if (arch == NULL || outEntity == NULL)
    {
        ERROR("createEntityInArchetype: Invalid parameters");
        return false;
    }

    if (arch->arenaCount == 0)
    {
        ERROR("createEntityInArchetype: No chunks in archetype");
        return false;
    }

    if (FLAG_CHECK(arch->flags, ARCH_SINGLE) && arch->arena[0].count >= 1)
    {
        ERROR("createEntityInArchetype: ARCH_SINGLE archetype already has an entity");
        return false;
    }

    // find first chunk with space
    u32 chunkIdx = (u32)-1;
    for (u32 i = 0; i < arch->arenaCount; i++)
    {
        if (arch->arena[i].count < arch->arena[i].entityCount)
        {
            chunkIdx = i;
            break;
        }
    }

    // all chunks full, grow by one
    if (chunkIdx == (u32)-1)
    {
        u32 newCount = arch->arenaCount + 1;
        if (!archetypeGrow(arch, newCount))
        {
            ERROR("createEntityInArchetype: Failed to grow archetype");
            return false;
        }
        chunkIdx = newCount - 1;
    }

    u32 localIndex = createEntity(&arch->arena[chunkIdx]);
    if (localIndex == (u32)-1)
    {
        ERROR("createEntityInArchetype: Failed to create entity in chunk");
        return false;
    }

    if (chunkIdx + 1 > arch->activeChunkCount)
        arch->activeChunkCount = chunkIdx + 1;

    arch->cachedEntityCount++;
    setRowIdsInvalid(arch, chunkIdx, localIndex);

    *outEntity = ENTITY_PACK(arch->id, chunkIdx, localIndex);
    return true;
}

b8 removeEntityFromArchetype(Archetype *arch, u32 arenaIndex, u32 index)
{
    if (arch == NULL)
    {
        ERROR("removeEntityFromArchetype: Invalid archetype");
        return false;
    }

    if (arch->arenaCount == 0)
    {
        ERROR("removeEntityFromArchetype: No chunks in archetype");
        return false;
    }

    if (arenaIndex >= arch->arenaCount)
    {
        ERROR("removeEntityFromArchetype: Invalid chunk index");
        return false;
    }

    // The removed row's ids die with it. The swap-remove below then copies the last
    // row (ids included) into this slot, so the old last slot must stop owning them.
    EntityArena *chunk = &arch->arena[arenaIndex];
    if (index >= chunk->count)
    {
        // removeEntityFromArena would still swap the last row into this unused slot,
        // past count, where its ids could never be freed.
        ERROR("removeEntityFromArchetype: index %u is not in use (chunk %u has %u)",
              index, arenaIndex, chunk->count);
        return false;
    }
    releaseRowIds(arch, arenaIndex, index);
    u32 lastIndex = chunk->count - 1;

    b8 result = removeEntityFromArena(chunk, index);

    // update count cache, shrink active chunk count
    if (result)
    {
        // The last row moved into `index` with its body, so the body's owner row moves too
        // (collision callbacks report it). Read before the old slot is cleared below.
        if (arch->bodyField >= 0 && index != lastIndex)
        {
            BodyID moved = bodyColumn(arch, arenaIndex)[index];
            if (bodyIsValid(moved))
                bodies->owner[bodyIndex(moved)].poolIdx = arenaIndex * arch->chunkCapacity + index;
        }
        setRowIdsInvalid(arch, arenaIndex, lastIndex);
        arch->cachedEntityCount--;
        while (arch->activeChunkCount > 0
               && arch->arena[arch->activeChunkCount - 1].count == 0)
        {
            arch->activeChunkCount--;
        }
    }

    return result;
}

//=====================================================================================================================
// Field access

void **getArchetypeFields(Archetype *arch, u32 arenaIndex)
{
    if (arch == NULL || arch->arenaCount == 0)
    {
        ERROR("getArchetypeFields: Invalid archetype or no chunks");
        return NULL;
    }

    if (arenaIndex >= arch->arenaCount)
    {
        ERROR("getArchetypeFields: Invalid chunk index");
        return NULL;
    }

    return arch->arena[arenaIndex].fields;
}

void *archetypeColumn(Archetype *arch, u32 chunkIndex, u32 field, u32 elemSize)
{
    void **fields = getArchetypeFields(arch, chunkIndex);   // logs a bad archetype or chunk
    if (!fields) return NULL;

    if (!arch->layout || field >= arch->layout->count)
    {
        ERROR("archetypeColumn: field %u is outside archetype '%s'", field,
              arch->layout ? arch->layout->name : "?");
        return NULL;
    }
    u32 layoutSize = arch->layout->fields[field].size;
    if (layoutSize != elemSize)
    {
        ERROR("archetypeColumn: '%s.%s' is %u bytes per entity but the type asked for is %u bytes",
              arch->layout->name, arch->layout->fields[field].name, layoutSize, elemSize);
        return NULL;
    }
    return fields[field];
}

// Size of a generated chunk struct: fieldCount column pointers, then a u32, padded to
// pointer alignment the way the compiler pads the struct. This is the same for every
// column type, because a pointer to c8[256] is as big as a pointer to f32.
static u32 chunkStructSize(u32 fieldCount)
{
    u32 unpadded = fieldCount * (u32)sizeof(void *) + (u32)sizeof(u32);
    u32 align    = (u32)_Alignof(void *);
    return (unpadded + align - 1) / align * align;
}

b8 archetypeFillChunk(Archetype *arch, u32 chunkIndex, void *chunkOut, u32 chunkSize)
{
    if (!chunkOut || chunkSize == 0)
    {
        ERROR("archetypeFillChunk: no output struct");
        return false;
    }
    // Zero first: every early return below leaves NULL columns and count 0, never garbage.
    memset(chunkOut, 0, chunkSize);

    if (!arch || !arch->layout)
    {
        ERROR("archetypeFillChunk: NULL archetype or layout");
        return false;
    }

    u32 fieldCount = arch->layout->count;
    u32 expected   = chunkStructSize(fieldCount);
    if (chunkSize != expected)
    {
        ERROR("archetypeFillChunk: '%s' has %u fields, so its chunk struct must be %u bytes, but the "
              "struct passed is %u bytes. Regenerate the archetype so the struct and the layout agree.",
              arch->layout->name, fieldCount, expected, chunkSize);
        return false;
    }

    // Not an error: a single or pooled archetype has no chunk until something spawns.
    if (chunkIndex >= arch->arenaCount) return false;
    EntityArena *chunk = &arch->arena[chunkIndex];
    if (!chunk->fields) return false;

    void **columns = (void **)chunkOut;
    for (u32 i = 0; i < fieldCount; i++) columns[i] = chunk->fields[i];

    // count sits right after the last pointer. memcpy because chunkOut is a plain void *.
    memcpy((u8 *)chunkOut + fieldCount * sizeof(void *), &chunk->count, sizeof(u32));
    return true;
}

b8 archetypeFillRow(Archetype *arch, u32 row, void *chunkOut, u32 chunkSize)
{
    if (!chunkOut || chunkSize == 0)
    {
        ERROR("archetypeFillRow: no output struct");
        return false;
    }
    memset(chunkOut, 0, chunkSize);

    // No archetype, or one that is not created: the caller asked about an entity that is
    // not there (a ref with arch == NULL is a scene collider). Not an error.
    if (!arch || !arch->arena || !arch->layout || arch->chunkCapacity == 0) return false;

    u32 fieldCount = arch->layout->count;
    u32 expected   = chunkStructSize(fieldCount);
    if (chunkSize != expected)
    {
        ERROR("archetypeFillRow: '%s' has %u fields, so its chunk struct must be %u bytes, but the "
              "struct passed is %u bytes. Regenerate the archetype so the struct and the layout agree.",
              arch->layout->name, fieldCount, expected, chunkSize);
        return false;
    }

    u32 chunkIdx = row / arch->chunkCapacity;
    u32 localIdx = row % arch->chunkCapacity;
    if (chunkIdx >= arch->arenaCount) return false;
    EntityArena *chunk = &arch->arena[chunkIdx];
    if (!chunk->fields || localIdx >= chunk->count) return false;
    // A pooled row below the high-water mark may be dead; Alive is its field 0.
    if (FLAG_CHECK(arch->flags, ARCH_BUFFERED) && !((b8 *)chunk->fields[0])[localIdx]) return false;

    void **columns = (void **)chunkOut;
    for (u32 i = 0; i < fieldCount; i++)
        columns[i] = (u8 *)chunk->fields[i] + (u64)arch->layout->fields[i].size * localIdx;

    u32 one = 1;
    memcpy((u8 *)chunkOut + fieldCount * sizeof(void *), &one, sizeof(u32));
    return true;
}

//=====================================================================================================================
// Pool API for buffered archetypes (chunk-aware)

u32 archetypePoolSpawn(Archetype *arch)
{
    if (!arch || !FLAG_CHECK(arch->flags, ARCH_BUFFERED))
    {
        ERROR("archetypePoolSpawn: NULL archetype or not buffered");
        return (u32)-1;
    }

    // ========================================================================
    // HOT PATH (O(1)): Free-list based spawn for reusable dead entities
    if (arch->deadCount > 0)
    {
        u32 index = arch->deadIndices[--arch->deadCount];

        u32 chunkIdx = 0;
        u32 localIdx = 0;
        if (!mapPoolIndexToChunkLocal(arch, index, &chunkIdx, &localIdx))
        {
            ERROR("archetypePoolSpawn: Failed to map index from free-list");
            return (u32)-1;
        }

        // Sanity check (should never fail if free-list is properly maintained)
        if (chunkIdx >= arch->arenaCount)
        {
            ERROR("archetypePoolSpawn: Invalid index from free-list (corruption?)");
            return (u32)-1;
        }

        // Mark entity alive
        b8 *alive = (b8 *)arch->arena[chunkIdx].fields[0];
        alive[localIdx] = true;
        setRowIdsInvalid(arch, chunkIdx, localIdx);

        // Buffered archetypes use a stable pool index. Keep chunk count as
        // a high-water mark so chunk iteration can reach this slot.
        if (localIdx + 1 > arch->arena[chunkIdx].count)
            arch->arena[chunkIdx].count = localIdx + 1;

        // Update active chunk count if needed
        if (chunkIdx + 1 > arch->activeChunkCount)
            arch->activeChunkCount = chunkIdx + 1;

        arch->cachedEntityCount++;

        return index;
    }

    // ========================================================================
    // SLOW PATH: Growth (when pre-allocated pool exhausted)
    if (arch->poolCapacity == 0 || archetypeEntityCount(arch) < arch->poolCapacity)
    {
        u32 newCount = arch->arenaCount + 1;
        if (!archetypeGrow(arch, newCount))
        {
            ERROR("archetypePoolSpawn: Failed to grow archetype");
            return (u32)-1;
        }

        u32 c = newCount - 1;
        arch->arena[c].count = 1;
        arch->activeChunkCount = newCount;

        arch->cachedEntityCount++;

        b8 *alive = (b8 *)arch->arena[c].fields[0];
        alive[0] = true;
        setRowIdsInvalid(arch, c, 0);
        return c * arch->chunkCapacity + 0;
    }

    WARN("archetypePoolSpawn: pool is full (capacity %u)", arch->poolCapacity);
    return (u32)-1;
}

b8 archetypePoolSpawnFields(Archetype *arch, u32 *outPoolIdx, u32 *outLocalIdx, void ***outFields)
{
    u32 poolIdx = archetypePoolSpawn(arch);
    if (poolIdx == (u32)-1) return false;

    u32 chunkIdx = poolIdx / arch->chunkCapacity;
    void **fields = getArchetypeFields(arch, chunkIdx);
    if (!fields)
    {
        archetypePoolDespawn(arch, poolIdx);
        return false;
    }

    if (outPoolIdx)  *outPoolIdx  = poolIdx;
    if (outLocalIdx) *outLocalIdx = poolIdx % arch->chunkCapacity;
    if (outFields)   *outFields   = fields;
    return true;
}

void archetypePoolDespawn(Archetype *arch, u32 poolIndex)
{
    if (!arch || !FLAG_CHECK(arch->flags, ARCH_BUFFERED))
    {
        ERROR("archetypePoolDespawn: NULL archetype or not buffered");
        return;
    }

    u32 chunkIdx = poolIndex / arch->chunkCapacity;
    u32 localIdx = poolIndex % arch->chunkCapacity;

    if (chunkIdx >= arch->arenaCount) return;

    b8 *alive = (b8 *)arch->arena[chunkIdx].fields[0];
    if (localIdx < arch->arena[chunkIdx].count)
    {
        if (!alive[localIdx]) return;

        releaseRowIds(arch, chunkIdx, localIdx);
        alive[localIdx] = false;

        arch->cachedEntityCount--;

        // Push index back onto free-list stack for reuse (O(1))
        if (arch->deadIndices && arch->deadCount < arch->poolCapacity)
        {
            arch->deadIndices[arch->deadCount++] = poolIndex;
        }
    }
}

b8 archetypePoolIsAlive(Archetype *arch, u32 poolIndex)
{
    if (!arch || !FLAG_CHECK(arch->flags, ARCH_BUFFERED)) return false;

    u32 chunkIdx = poolIndex / arch->chunkCapacity;
    u32 localIdx = poolIndex % arch->chunkCapacity;

    if (chunkIdx >= arch->arenaCount) return false;
    if (localIdx >= arch->arena[chunkIdx].count) return false;

    b8 *alive = (b8 *)arch->arena[chunkIdx].fields[0];
    return alive[localIdx];
}

ArchetypeSpawnData archetypeSpawnIn(Archetype *arch)
{
    ArchetypeSpawnData result;
    result.fields = NULL;
    result.chunkIdx = (u32)-1;
    result.localIdx = (u32)-1;
    result.poolIdx = (u32)-1;

    if (!arch || !FLAG_CHECK(arch->flags, ARCH_BUFFERED))
    {
        ERROR("archetypeSpawnIn: NULL archetype or not buffered");
        return result;
    }

    u32 poolIdx = archetypePoolSpawn(arch);
    if (poolIdx == (u32)-1)
        return result;

    u32 chunkIdx = 0;
    u32 localIdx = 0;
    if (!mapPoolIndexToChunkLocal(arch, poolIdx, &chunkIdx, &localIdx))
    {
        ERROR("archetypeSpawnIn: Failed to map pool index");
        return result;
    }

    if (chunkIdx >= arch->arenaCount)
    {
        ERROR("archetypeSpawnIn: Resolved chunk index out of bounds");
        return result;
    }

    if (localIdx >= arch->arena[chunkIdx].count)
    {
        ERROR("archetypeSpawnIn: Resolved local index out of bounds");
        return result;
    }

    result.fields = getArchetypeFields(arch, chunkIdx);
    if (!result.fields)
        return result;

    result.chunkIdx = chunkIdx;
    result.localIdx = localIdx;
    result.poolIdx = poolIdx;
    return result;
}

ArchetypeSpawnData archetypeSpawnInWithCallback(Archetype *arch,
                                                ArchetypeInitCallback callback,
                                                void *userdata)
{
    ArchetypeSpawnData result = archetypeSpawnIn(arch);

    if (result.fields && callback)
    {
        callback(&result, userdata);
    }

    return result;
}

//=====================================================================================================================
// Deferred removal: entityDespawn

// ponytail: fixed queue of ENTITY_DESPAWN_QUEUE_MAX refs per physics step. A step that
// removes more than that logs an ERROR for each extra ref and keeps them alive. Make it
// growable if a game really despawns thousands of entities in one step.
static EntityRef             s_despawnQueue[ENTITY_DESPAWN_QUEUE_MAX];
static u32                   s_despawnCount = 0;
static EntityDespawnObserver s_despawnObserver = NULL;

void entitySetDespawnObserver(EntityDespawnObserver observer)
{
    s_despawnObserver = observer;
}

void entityDespawn(EntityRef ref)
{
    if (ref.arch == NULL)
    {
        ERROR("entityDespawn: ref has no archetype (a scene collider has none)");
        return;
    }
    if (s_despawnCount >= ENTITY_DESPAWN_QUEUE_MAX)
    {
        ERROR("entityDespawn: queue is full (%u refs), so row %u of '%s' was not queued",
              (u32)ENTITY_DESPAWN_QUEUE_MAX, ref.poolIdx,
              ref.arch->layout ? ref.arch->layout->name : "?");
        return;
    }
    s_despawnQueue[s_despawnCount++] = ref;
}

// A queued ref whose archetype was destroyed must never be applied.
static void despawnQueueDropArchetype(const Archetype *arch)
{
    u32 kept = 0;
    for (u32 i = 0; i < s_despawnCount; i++)
    {
        if (s_despawnQueue[i].arch == arch) continue;
        s_despawnQueue[kept++] = s_despawnQueue[i];
    }
    s_despawnCount = kept;
}

// Sort by archetype, then highest row first. A swap-remove moves the LAST row of the
// chunk into the removed slot, so going from the top down means every row still queued
// is below the removed one and keeps its index.
static int despawnRefCompare(const void *a, const void *b)
{
    const EntityRef *ra = (const EntityRef *)a;
    const EntityRef *rb = (const EntityRef *)b;
    if (ra->arch != rb->arch) return ra->arch < rb->arch ? -1 : 1;
    if (ra->poolIdx != rb->poolIdx) return ra->poolIdx > rb->poolIdx ? -1 : 1;
    return 0;
}

// True when ref still names a spawned row of a created archetype.
static b8 despawnRefIsLive(EntityRef ref)
{
    Archetype *arch = ref.arch;
    if (!arch->arena || !arch->layout || arch->chunkCapacity == 0) return false;

    u32 chunkIdx = ref.poolIdx / arch->chunkCapacity;
    u32 localIdx = ref.poolIdx % arch->chunkCapacity;
    if (chunkIdx >= arch->arenaCount) return false;
    if (localIdx >= arch->arena[chunkIdx].count) return false;
    if (FLAG_CHECK(arch->flags, ARCH_BUFFERED))
        return ((b8 *)arch->arena[chunkIdx].fields[0])[localIdx];
    return true;
}

// Removes one row that despawnRefIsLive accepted, then tells the observer.
static void despawnLiveRow(EntityRef ref)
{
    Archetype *arch = ref.arch;
    u32 movedFrom = ARCHETYPE_NO_ROW;

    if (FLAG_CHECK(arch->flags, ARCH_BUFFERED))
    {
        archetypePoolDespawn(arch, ref.poolIdx);
    }
    else
    {
        u32 chunkIdx = ref.poolIdx / arch->chunkCapacity;
        u32 localIdx = ref.poolIdx % arch->chunkCapacity;
        u32 lastIdx  = arch->arena[chunkIdx].count - 1;
        if (!removeEntityFromArchetype(arch, chunkIdx, localIdx))
            return;     // it logged why
        if (localIdx != lastIdx) movedFrom = chunkIdx * arch->chunkCapacity + lastIdx;
    }
    if (s_despawnObserver) s_despawnObserver(arch, ref.poolIdx, movedFrom);
}

void entityApplyDespawns(void)
{
    if (s_despawnCount == 0) return;

    // Work on a copy and empty the queue first: an observer may call entityDespawn, and
    // that must wait for the next step instead of growing the list being walked.
    u32       count = s_despawnCount;
    EntityRef batch[ENTITY_DESPAWN_QUEUE_MAX];
    memcpy(batch, s_despawnQueue, sizeof(EntityRef) * count);
    s_despawnCount = 0;

    qsort(batch, count, sizeof(EntityRef), despawnRefCompare);

    for (u32 i = 0; i < count; i++)
    {
        if (i > 0 && despawnRefCompare(&batch[i], &batch[i - 1]) == 0) continue;   // duplicate
        if (!despawnRefIsLive(batch[i])) continue;                                 // stale: dropped quietly
        despawnLiveRow(batch[i]);
    }
}
