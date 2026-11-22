#include "../../../include/druid.h"
#include <string.h>

// Transform store: one engine-owned SoA of position / rotation / scale.
//
// Why it exists: archetypes used to carry their own transform fields, and the
// renderer and physics each found them by field name. Now an entity stores a
// TransformID, physics writes the slot, the renderer reads the same slot, and
// nothing is copied or looked up by name.
//
// A TransformID is a slot index (low 24 bits) plus a generation (high 8 bits).
// Freeing a slot bumps its generation, so an id kept past transformDestroy is
// detected as stale instead of quietly reading another entity's transform.

TransformStore *transforms = NULL;

// The store struct itself. Static: there is exactly one, and its arrays are
// what callers hold pointers into, so it must never move.
static TransformStore s_store;

#define TRANSFORM_GENERATION_SHIFT TRANSFORM_INDEX_BITS

static TransformID makeTransformID(u32 slot, u8 generation)
{
    TransformID id;
    id.value = ((u32)generation << TRANSFORM_GENERATION_SHIFT) | slot;
    return id;
}

static u8 transformGeneration(TransformID id)
{
    return (u8)(id.value >> TRANSFORM_GENERATION_SHIFT);
}

b8 transformStoreCreate(u32 capacity)
{
    if (transforms)
    {
        WARN("transformStoreCreate: store already exists");
        return true;
    }
    if (capacity == 0 || capacity > TRANSFORM_MAX_CAPACITY)
    {
        ERROR("transformStoreCreate: capacity %u is not in 1..%u", capacity, TRANSFORM_MAX_CAPACITY);
        return false;
    }

    memset(&s_store, 0, sizeof(s_store));
    s_store.posX       = (f32 *)dalloc(sizeof(f32) * capacity, MEM_TAG_ECS);
    s_store.posY       = (f32 *)dalloc(sizeof(f32) * capacity, MEM_TAG_ECS);
    s_store.posZ       = (f32 *)dalloc(sizeof(f32) * capacity, MEM_TAG_ECS);
    s_store.rotation   = (Vec4 *)dalloc(sizeof(Vec4) * capacity, MEM_TAG_ECS);
    s_store.scale      = (Vec3 *)dalloc(sizeof(Vec3) * capacity, MEM_TAG_ECS);
    s_store.generation = (u8 *)dalloc(sizeof(u8) * capacity, MEM_TAG_ECS);
    s_store.alive      = (b8 *)dalloc(sizeof(b8) * capacity, MEM_TAG_ECS);
    s_store.freeSlots  = (u32 *)dalloc(sizeof(u32) * capacity, MEM_TAG_ECS);
    s_store.capacity   = capacity;

    if (!s_store.posX || !s_store.posY || !s_store.posZ || !s_store.rotation ||
        !s_store.scale || !s_store.generation || !s_store.alive || !s_store.freeSlots)
    {
        ERROR("transformStoreCreate: out of memory for %u transforms", capacity);
        transforms = &s_store;      // so Destroy frees whatever was allocated
        transformStoreDestroy();
        return false;
    }

    memset(s_store.generation, 0, sizeof(u8) * capacity);
    memset(s_store.alive, 0, sizeof(b8) * capacity);

    transforms = &s_store;
    return true;
}

void transformStoreDestroy(void)
{
    if (!transforms) return;

    u32 capacity = s_store.capacity;
    if (s_store.posX)       dfree(s_store.posX, sizeof(f32) * capacity, MEM_TAG_ECS);
    if (s_store.posY)       dfree(s_store.posY, sizeof(f32) * capacity, MEM_TAG_ECS);
    if (s_store.posZ)       dfree(s_store.posZ, sizeof(f32) * capacity, MEM_TAG_ECS);
    if (s_store.rotation)   dfree(s_store.rotation, sizeof(Vec4) * capacity, MEM_TAG_ECS);
    if (s_store.scale)      dfree(s_store.scale, sizeof(Vec3) * capacity, MEM_TAG_ECS);
    if (s_store.generation) dfree(s_store.generation, sizeof(u8) * capacity, MEM_TAG_ECS);
    if (s_store.alive)      dfree(s_store.alive, sizeof(b8) * capacity, MEM_TAG_ECS);
    if (s_store.freeSlots)  dfree(s_store.freeSlots, sizeof(u32) * capacity, MEM_TAG_ECS);

    memset(&s_store, 0, sizeof(s_store));
    transforms = NULL;
}

TransformID transformCreate(Vec3 position, Vec4 rotation, Vec3 scale)
{
    if (!transforms)
    {
        ERROR("transformCreate: no transform store (transformStoreCreate was not called)");
        return TRANSFORM_INVALID;
    }

    // Reuse a freed slot first; otherwise take the next never-used one. A fresh
    // store therefore hands out 0, 1, 2, ... so entities created together sit
    // together in memory.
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
        // Raise TRANSFORM_DEFAULT_CAPACITY if a game really needs more.
        ERROR("transformCreate: store is full (%u transforms)", s_store.capacity);
        return TRANSFORM_INVALID;
    }

    s_store.posX[slot]     = position.x;
    s_store.posY[slot]     = position.y;
    s_store.posZ[slot]     = position.z;
    s_store.rotation[slot] = rotation;
    s_store.scale[slot]    = scale;
    s_store.alive[slot]    = true;
    s_store.liveCount++;

    return makeTransformID(slot, s_store.generation[slot]);
}

b8 transformIsValid(TransformID id)
{
    if (!transforms || transformIDIsInvalid(id)) return false;

    u32 slot = transformIndex(id);
    if (slot >= s_store.highWater) return false;
    if (!s_store.alive[slot]) return false;
    return s_store.generation[slot] == transformGeneration(id);
}

void transformDestroy(TransformID id)
{
    if (transformIDIsInvalid(id)) return;    // "no transform" is a normal value to pass
    if (!transformIsValid(id))
    {
        ERROR("transformDestroy: stale or invalid id 0x%08X", id.value);
        return;
    }

    u32 slot = transformIndex(id);
    s_store.alive[slot] = false;
    s_store.generation[slot]++;             // every id still pointing here is now stale
    s_store.freeSlots[s_store.freeCount++] = slot;
    s_store.liveCount--;
}

Vec3 transformGetPosition(TransformID id)
{
    if (!transformIsValid(id))
    {
        ERROR("transformGetPosition: stale or invalid id 0x%08X", id.value);
        return v3Zero;
    }
    u32 slot = transformIndex(id);
    return (Vec3){s_store.posX[slot], s_store.posY[slot], s_store.posZ[slot]};
}

void transformSetPosition(TransformID id, Vec3 position)
{
    if (!transformIsValid(id))
    {
        ERROR("transformSetPosition: stale or invalid id 0x%08X", id.value);
        return;
    }
    u32 slot = transformIndex(id);
    s_store.posX[slot] = position.x;
    s_store.posY[slot] = position.y;
    s_store.posZ[slot] = position.z;
}

Transform transformGet(TransformID id)
{
    Transform out = {v3Zero, quatIdentity(), v3One};
    if (!transformIsValid(id))
    {
        ERROR("transformGet: stale or invalid id 0x%08X", id.value);
        return out;
    }
    u32 slot = transformIndex(id);
    out.pos   = (Vec3){s_store.posX[slot], s_store.posY[slot], s_store.posZ[slot]};
    out.rot   = s_store.rotation[slot];
    out.scale = s_store.scale[slot];
    return out;
}

Vec4 transformGetRotation(TransformID id)
{
    if (!transformIsValid(id))
    {
        ERROR("transformGetRotation: stale or invalid id 0x%08X", id.value);
        return quatIdentity();
    }
    return s_store.rotation[transformIndex(id)];
}

void transformSetRotation(TransformID id, Vec4 rotation)
{
    if (!transformIsValid(id))
    {
        ERROR("transformSetRotation: stale or invalid id 0x%08X", id.value);
        return;
    }
    s_store.rotation[transformIndex(id)] = rotation;
}

Vec3 transformGetScale(TransformID id)
{
    if (!transformIsValid(id))
    {
        ERROR("transformGetScale: stale or invalid id 0x%08X", id.value);
        return v3One;
    }
    return s_store.scale[transformIndex(id)];
}

void transformSetScale(TransformID id, Vec3 scale)
{
    if (!transformIsValid(id))
    {
        ERROR("transformSetScale: stale or invalid id 0x%08X", id.value);
        return;
    }
    s_store.scale[transformIndex(id)] = scale;
}

void transformSet(TransformID id, Transform transform)
{
    if (!transformIsValid(id))
    {
        ERROR("transformSet: stale or invalid id 0x%08X", id.value);
        return;
    }
    u32 slot = transformIndex(id);
    s_store.posX[slot]     = transform.pos.x;
    s_store.posY[slot]     = transform.pos.y;
    s_store.posZ[slot]     = transform.pos.z;
    s_store.rotation[slot] = transform.rot;
    s_store.scale[slot]    = transform.scale;
}

//=====================================================================================================================
// Bulk access

Vec3 *transformsGatherPositions(const TransformID *ids, u32 count)
{
    if (count == 0) return NULL;
    if (!ids)
    {
        ERROR("transformsGatherPositions: NULL ids with count %u", count);
        return NULL;
    }

    Vec3 *out = (Vec3 *)frameAlloc(sizeof(Vec3) * (u64)count);
    if (!out) return NULL;      // frameAlloc logged the ERROR

    u32 invalid = 0;
    for (u32 i = 0; i < count; i++)
    {
        if (!transformIsValid(ids[i]))
        {
            out[i] = v3Zero;
            invalid++;
            continue;
        }
        u32 slot = transformIndex(ids[i]);
        out[i] = (Vec3){s_store.posX[slot], s_store.posY[slot], s_store.posZ[slot]};
    }
    if (invalid > 0)
        ERROR("transformsGatherPositions: %u of %u ids were stale or invalid (read as zero)", invalid, count);
    return out;
}

void transformsScatterPositions(const TransformID *ids, const Vec3 *positions, u32 count)
{
    if (count == 0) return;
    if (!ids || !positions)
    {
        ERROR("transformsScatterPositions: NULL ids or positions with count %u", count);
        return;
    }

    u32 invalid = 0;
    for (u32 i = 0; i < count; i++)
    {
        if (!transformIsValid(ids[i]))
        {
            invalid++;
            continue;
        }
        u32 slot = transformIndex(ids[i]);
        s_store.posX[slot] = positions[i].x;
        s_store.posY[slot] = positions[i].y;
        s_store.posZ[slot] = positions[i].z;
    }
    if (invalid > 0)
        ERROR("transformsScatterPositions: %u of %u ids were stale or invalid (skipped)", invalid, count);
}
