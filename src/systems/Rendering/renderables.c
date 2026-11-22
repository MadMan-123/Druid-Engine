#include "../../../include/druid.h"
#include <string.h>

// Renderable store: one engine-owned SoA of "draw this model at this transform".
//
// Why it exists: archetypes used to carry ModelID plus transform fields, and the
// renderer found them by field name in every archetype. Now an entity stores a
// RenderID, and rendererDrawRenderables draws the whole store in one pass.
//
// Same id scheme as the transform store (transformstore.c): slot index in the low
// 24 bits, generation in the high 8. Freeing a slot bumps its generation, so an id
// kept past renderableDestroy is detected as stale.

RenderableStore *renderables = NULL;

// One store; callers hold pointers into its arrays, so it must never move.
static RenderableStore s_store;

#define RENDER_GENERATION_SHIFT TRANSFORM_INDEX_BITS

static RenderID makeRenderID(u32 slot, u8 generation)
{
    RenderID id;
    id.value = ((u32)generation << RENDER_GENERATION_SHIFT) | slot;
    return id;
}

static u8 renderGeneration(RenderID id)
{
    return (u8)(id.value >> RENDER_GENERATION_SHIFT);
}

b8 renderableStoreCreate(u32 capacity)
{
    if (renderables)
    {
        WARN("renderableStoreCreate: store already exists");
        return true;
    }
    if (capacity == 0 || capacity > RENDER_MAX_CAPACITY)
    {
        ERROR("renderableStoreCreate: capacity %u is not in 1..%u", capacity, RENDER_MAX_CAPACITY);
        return false;
    }

    memset(&s_store, 0, sizeof(s_store));
    s_store.transform  = (TransformID *)dalloc(sizeof(TransformID) * capacity, MEM_TAG_RENDERER);
    s_store.modelID    = (u32 *)dalloc(sizeof(u32) * capacity, MEM_TAG_RENDERER);
    s_store.materialID = (u32 *)dalloc(sizeof(u32) * capacity, MEM_TAG_RENDERER);
    s_store.visible    = (b8 *)dalloc(sizeof(b8) * capacity, MEM_TAG_RENDERER);
    s_store.generation = (u8 *)dalloc(sizeof(u8) * capacity, MEM_TAG_RENDERER);
    s_store.alive      = (b8 *)dalloc(sizeof(b8) * capacity, MEM_TAG_RENDERER);
    s_store.freeSlots  = (u32 *)dalloc(sizeof(u32) * capacity, MEM_TAG_RENDERER);
    s_store.capacity   = capacity;

    if (!s_store.transform || !s_store.modelID || !s_store.materialID || !s_store.visible ||
        !s_store.generation || !s_store.alive || !s_store.freeSlots)
    {
        ERROR("renderableStoreCreate: out of memory for %u renderables", capacity);
        renderables = &s_store;     // so Destroy frees whatever was allocated
        renderableStoreDestroy();
        return false;
    }

    memset(s_store.generation, 0, sizeof(u8) * capacity);
    memset(s_store.alive, 0, sizeof(b8) * capacity);

    renderables = &s_store;
    return true;
}

void renderableStoreDestroy(void)
{
    if (!renderables) return;

    u32 capacity = s_store.capacity;
    if (s_store.transform)  dfree(s_store.transform, sizeof(TransformID) * capacity, MEM_TAG_RENDERER);
    if (s_store.modelID)    dfree(s_store.modelID, sizeof(u32) * capacity, MEM_TAG_RENDERER);
    if (s_store.materialID) dfree(s_store.materialID, sizeof(u32) * capacity, MEM_TAG_RENDERER);
    if (s_store.visible)    dfree(s_store.visible, sizeof(b8) * capacity, MEM_TAG_RENDERER);
    if (s_store.generation) dfree(s_store.generation, sizeof(u8) * capacity, MEM_TAG_RENDERER);
    if (s_store.alive)      dfree(s_store.alive, sizeof(b8) * capacity, MEM_TAG_RENDERER);
    if (s_store.freeSlots)  dfree(s_store.freeSlots, sizeof(u32) * capacity, MEM_TAG_RENDERER);

    memset(&s_store, 0, sizeof(s_store));
    renderables = NULL;
}

RenderID renderableCreate(TransformID transform, u32 modelID)
{
    if (!renderables)
    {
        ERROR("renderableCreate: no renderable store (renderableStoreCreate was not called)");
        return RENDER_INVALID;
    }
    if (!transformIsValid(transform))
    {
        ERROR("renderableCreate: transform 0x%08X is stale or invalid", transform.value);
        return RENDER_INVALID;
    }

    // Reuse a freed slot first; otherwise take the next never-used one.
    u32 slot;
    if (s_store.freeCount > 0)
    {
        slot = s_store.freeSlots[--s_store.freeCount];
    }
    else if (s_store.highWater < s_store.capacity)
    {
        slot = s_store.highWater++;
    }
    else
    {
        // ponytail: fixed capacity, so the SoA pointers never move under callers.
        // Raise RENDER_DEFAULT_CAPACITY if a game really needs more.
        ERROR("renderableCreate: store is full (%u renderables)", s_store.capacity);
        return RENDER_INVALID;
    }

    s_store.transform[slot]  = transform;
    s_store.modelID[slot]    = modelID;
    s_store.materialID[slot] = RENDER_MATERIAL_FROM_MODEL;
    s_store.visible[slot]    = true;
    s_store.alive[slot]      = true;
    s_store.liveCount++;

    return makeRenderID(slot, s_store.generation[slot]);
}

b8 renderableIsValid(RenderID id)
{
    if (!renderables || renderableIDIsInvalid(id)) return false;

    u32 slot = renderableIndex(id);
    if (slot >= s_store.highWater) return false;
    if (!s_store.alive[slot]) return false;
    return s_store.generation[slot] == renderGeneration(id);
}

void renderableDestroy(RenderID id)
{
    if (renderableIDIsInvalid(id)) return;       // "no renderable" is a normal value to pass
    if (!renderableIsValid(id))
    {
        ERROR("renderableDestroy: stale or invalid id 0x%08X", id.value);
        return;
    }

    u32 slot = renderableIndex(id);
    s_store.alive[slot] = false;
    s_store.generation[slot]++;             // every id still pointing here is now stale
    s_store.freeSlots[s_store.freeCount++] = slot;
    s_store.liveCount--;
}

void renderableSetModel(RenderID id, u32 modelID)
{
    if (!renderableIsValid(id))
    {
        ERROR("renderableSetModel: stale or invalid id 0x%08X", id.value);
        return;
    }
    s_store.modelID[renderableIndex(id)] = modelID;
}

void renderableSetMaterial(RenderID id, u32 materialID)
{
    if (!renderableIsValid(id))
    {
        ERROR("renderableSetMaterial: stale or invalid id 0x%08X", id.value);
        return;
    }
    s_store.materialID[renderableIndex(id)] = materialID;
}

void renderableSetVisible(RenderID id, b8 visible)
{
    if (!renderableIsValid(id))
    {
        ERROR("renderableSetVisible: stale or invalid id 0x%08X", id.value);
        return;
    }
    s_store.visible[renderableIndex(id)] = visible;
}

u32 renderableGetModel(RenderID id)
{
    if (!renderableIsValid(id))
    {
        ERROR("renderableGetModel: stale or invalid id 0x%08X", id.value);
        return 0;
    }
    return s_store.modelID[renderableIndex(id)];
}

TransformID renderableGetTransform(RenderID id)
{
    if (!renderableIsValid(id))
    {
        ERROR("renderableGetTransform: stale or invalid id 0x%08X", id.value);
        return TRANSFORM_INVALID;
    }
    return s_store.transform[renderableIndex(id)];
}
