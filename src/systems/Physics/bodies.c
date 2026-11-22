#include "../../../include/druid.h"
#include <math.h>
#include <string.h>

// Body store: one engine-owned SoA of physics bodies.
//
// Why it exists: physics used to run on archetype fields it found by name
// (PositionX, LinearVelocityX, Mass, ColliderHalfX, ...), and two other files kept
// their own copies of that field table. Now an entity stores a BodyID, the body
// holds everything physics needs in one place, and the position lives in the
// entity's transform slot, which physics writes and the renderer reads.
//
// Same id scheme as the transform store (transformstore.c): slot index in the low
// 24 bits, generation in the high 8. Freeing a slot bumps its generation, so an id
// kept past bodyDestroy is detected as stale.
//
// Lifetime: created and destroyed beside the transform and renderable stores
// (application.c), not with the physics world. Archetype rows own body ids and can
// outlive a world (the editor stops physics before it destroys its archetypes), so
// the store must too. Memory is tagged ECS, not PHYSICS: physShutdown resets the
// physics arena, which would wipe the store under live ids.

BodyStore *bodies = NULL;

// One store; callers hold pointers into its arrays, so it must never move.
static BodyStore s_store;

#define BODY_GENERATION_SHIFT TRANSFORM_INDEX_BITS

// Defaults for what a scene entity or a caller does not set. Same numbers the old
// field-based physics used for its Restitution / LinearDamping fields.
#define BODY_DEFAULT_MASS        1.0f
#define BODY_DEFAULT_RESTITUTION 0.3f
#define BODY_DEFAULT_DAMPING     0.01f

static BodyID makeBodyID(u32 slot, u8 generation)
{
    BodyID id;
    id.value = ((u32)generation << BODY_GENERATION_SHIFT) | slot;
    return id;
}

static u8 bodyGeneration(BodyID id)
{
    return (u8)(id.value >> BODY_GENERATION_SHIFT);
}

//=====================================================================================================================
// Store lifetime

// Every array in the store with its element size, so create and destroy cannot
// disagree about a size (dfree needs the same size dalloc got).
typedef struct
{
    void **column;
    u32    elemSize;
} BodyColumn;

#define BODY_COLUMN_COUNT 17

static void listBodyColumns(BodyColumn out[BODY_COLUMN_COUNT])
{
    const BodyColumn list[BODY_COLUMN_COUNT] = {
        {(void **)&s_store.transform,   sizeof(TransformID)},
        {(void **)&s_store.velocity,    sizeof(Vec3)},
        {(void **)&s_store.force,       sizeof(Vec3)},
        {(void **)&s_store.type,        sizeof(u8)},
        {(void **)&s_store.mass,        sizeof(f32)},
        {(void **)&s_store.invMass,     sizeof(f32)},
        {(void **)&s_store.restitution, sizeof(f32)},
        {(void **)&s_store.damping,     sizeof(f32)},
        {(void **)&s_store.shape,       sizeof(u8)},
        {(void **)&s_store.radius,      sizeof(f32)},
        {(void **)&s_store.halfExtents, sizeof(Vec3)},
        {(void **)&s_store.offset,      sizeof(Vec3)},
        {(void **)&s_store.ccd,         sizeof(b8)},
        {(void **)&s_store.owner,       sizeof(EntityRef)},
        {(void **)&s_store.generation,  sizeof(u8)},
        {(void **)&s_store.alive,       sizeof(b8)},
        {(void **)&s_store.freeSlots,   sizeof(u32)},
    };
    for (u32 i = 0; i < BODY_COLUMN_COUNT; i++) out[i] = list[i];
}

b8 bodyStoreCreate(u32 capacity)
{
    if (bodies)
    {
        WARN("bodyStoreCreate: store already exists");
        return true;
    }
    if (capacity == 0 || capacity > BODY_MAX_CAPACITY)
    {
        ERROR("bodyStoreCreate: capacity %u is not in 1..%u", capacity, BODY_MAX_CAPACITY);
        return false;
    }

    memset(&s_store, 0, sizeof(s_store));
    s_store.capacity = capacity;

    BodyColumn columns[BODY_COLUMN_COUNT];
    listBodyColumns(columns);
    b8 allocated = true;
    for (u32 i = 0; i < BODY_COLUMN_COUNT; i++)
    {
        u32 bytes = columns[i].elemSize * capacity;
        void *block = dalloc(bytes, MEM_TAG_ECS);
        if (block) memset(block, 0, bytes);
        else       allocated = false;
        *columns[i].column = block;
    }
    if (!allocated)
    {
        ERROR("bodyStoreCreate: out of memory for %u bodies", capacity);
        bodies = &s_store;      // so Destroy frees whatever was allocated
        bodyStoreDestroy();
        return false;
    }

    bodies = &s_store;
    return true;
}

void bodyStoreDestroy(void)
{
    if (!bodies) return;

    BodyColumn columns[BODY_COLUMN_COUNT];
    listBodyColumns(columns);
    for (u32 i = 0; i < BODY_COLUMN_COUNT; i++)
    {
        if (!*columns[i].column) continue;
        dfree(*columns[i].column, columns[i].elemSize * s_store.capacity, MEM_TAG_ECS);
        *columns[i].column = NULL;
    }

    memset(&s_store, 0, sizeof(s_store));
    bodies = NULL;
}

//=====================================================================================================================
// Bodies

BodyDesc bodyDescDefault(void)
{
    BodyDesc desc;
    memset(&desc, 0, sizeof(desc));
    desc.type          = PHYS_BODY_DYNAMIC;
    desc.mass          = BODY_DEFAULT_MASS;
    desc.shape         = PSHAPE_BOX;
    desc.restitution   = BODY_DEFAULT_RESTITUTION;
    desc.linearDamping = BODY_DEFAULT_DAMPING;
    return desc;     // radius, halfExtents and offset 0: sized from the transform's scale
}

static f32 largestAxis(Vec3 v)
{
    f32 m = fabsf(v.x);
    if (fabsf(v.y) > m) m = fabsf(v.y);
    if (fabsf(v.z) > m) m = fabsf(v.z);
    return m;
}

BodyID bodyCreate(TransformID transform, const BodyDesc *desc)
{
    if (!bodies)
    {
        ERROR("bodyCreate: no body store (bodyStoreCreate was not called)");
        return BODY_INVALID;
    }
    if (!desc)
    {
        ERROR("bodyCreate: NULL description");
        return BODY_INVALID;
    }
    if (!transformIsValid(transform))
    {
        ERROR("bodyCreate: transform 0x%08X is stale or invalid", transform.value);
        return BODY_INVALID;
    }
    if (desc->shape != PSHAPE_SPHERE && desc->shape != PSHAPE_BOX)
    {
        ERROR("bodyCreate: shape %u is not PSHAPE_SPHERE (%u) or PSHAPE_BOX (%u)",
              desc->shape, PSHAPE_SPHERE, PSHAPE_BOX);
        return BODY_INVALID;
    }
    if ((u32)desc->type > (u32)PHYS_BODY_KINEMATIC)
    {
        ERROR("bodyCreate: body type %u is not static, dynamic or kinematic", (u32)desc->type);
        return BODY_INVALID;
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
        // Raise BODY_DEFAULT_CAPACITY if a game really needs more.
        ERROR("bodyCreate: store is full (%u bodies)", s_store.capacity);
        return BODY_INVALID;
    }

    // A size of 0 means "from the transform's scale", read once here. The built-in
    // Box, Sphere and Plane meshes span -1..1, so the collider half size is the scale
    // itself; that way the collider matches what is drawn.
    Vec3 scale  = transforms->scale[transformIndex(transform)];
    f32  radius = desc->radius;
    Vec3 half   = desc->halfExtents;
    if (desc->shape == PSHAPE_SPHERE && radius <= 0.0f)
        radius = largestAxis(scale);
    if (desc->shape == PSHAPE_BOX && half.x <= 0.0f && half.y <= 0.0f && half.z <= 0.0f)
        half = (Vec3){fabsf(scale.x), fabsf(scale.y), fabsf(scale.z)};

    // A dynamic body needs a mass. Mass 0 used to make it immovable: no gravity,
    // no falling, which looked like broken physics. Give it 1 kg and say so.
    const f32 DEFAULT_DYNAMIC_MASS = 1.0f;
    b8  isDynamic = desc->type == PHYS_BODY_DYNAMIC;
    f32 mass      = desc->mass;
    if (isDynamic && mass <= 0.0f)
    {
        WARN("bodyCreate: dynamic body has mass %.3f, using %.1f kg instead", mass, DEFAULT_DYNAMIC_MASS);
        mass = DEFAULT_DYNAMIC_MASS;
    }

    s_store.transform[slot]   = transform;
    s_store.velocity[slot]    = v3Zero;
    s_store.force[slot]       = v3Zero;
    s_store.type[slot]        = (u8)desc->type;
    s_store.mass[slot]        = mass;
    s_store.invMass[slot]     = isDynamic ? 1.0f / mass : 0.0f;
    s_store.restitution[slot] = desc->restitution;
    s_store.damping[slot]     = desc->linearDamping;
    s_store.shape[slot]       = (u8)desc->shape;
    s_store.radius[slot]      = radius;
    s_store.halfExtents[slot] = half;
    s_store.offset[slot]      = desc->offset;
    s_store.ccd[slot]         = desc->ccd;
    s_store.owner[slot]       = (EntityRef){NULL, 0};
    s_store.alive[slot]       = true;
    s_store.liveCount++;

    return makeBodyID(slot, s_store.generation[slot]);
}

b8 bodyIsValid(BodyID id)
{
    if (!bodies || bodyIDIsInvalid(id)) return false;

    u32 slot = bodyIndex(id);
    if (slot >= s_store.highWater) return false;
    if (!s_store.alive[slot]) return false;
    return s_store.generation[slot] == bodyGeneration(id);
}

void bodyDestroy(BodyID id)
{
    if (bodyIDIsInvalid(id)) return;         // "no body" is a normal value to pass
    if (!bodyIsValid(id))
    {
        ERROR("bodyDestroy: stale or invalid id 0x%08X", id.value);
        return;
    }

    u32 slot = bodyIndex(id);
    s_store.alive[slot] = false;
    s_store.generation[slot]++;             // every id still pointing here is now stale
    s_store.freeSlots[s_store.freeCount++] = slot;
    s_store.liveCount--;
}

void bodySetVelocity(BodyID id, Vec3 velocity)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodySetVelocity: stale or invalid id 0x%08X", id.value);
        return;
    }
    s_store.velocity[bodyIndex(id)] = velocity;
}

Vec3 bodyGetVelocity(BodyID id)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodyGetVelocity: stale or invalid id 0x%08X", id.value);
        return v3Zero;
    }
    return s_store.velocity[bodyIndex(id)];
}

void bodyApplyImpulse(BodyID id, Vec3 impulse)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodyApplyImpulse: stale or invalid id 0x%08X", id.value);
        return;
    }
    u32 slot = bodyIndex(id);
    s_store.velocity[slot] = v3Add(s_store.velocity[slot], v3Scale(impulse, s_store.invMass[slot]));
}

void bodyApplyForce(BodyID id, Vec3 force)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodyApplyForce: stale or invalid id 0x%08X", id.value);
        return;
    }
    u32 slot = bodyIndex(id);
    s_store.force[slot] = v3Add(s_store.force[slot], force);
}

f32 bodyGetMass(BodyID id)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodyGetMass: stale or invalid id 0x%08X", id.value);
        return 0.0f;
    }
    return s_store.mass[bodyIndex(id)];
}

void bodySetMass(BodyID id, f32 mass)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodySetMass: stale or invalid id 0x%08X", id.value);
        return;
    }

    // Same rule as bodyCreate: only a dynamic body has an inverse mass, and a dynamic
    // body with no usable mass gets 1 kg. "!(mass > 0)" also catches NaN.
    u32 slot      = bodyIndex(id);
    b8  isDynamic = s_store.type[slot] == PHYS_BODY_DYNAMIC;
    if (isDynamic && !(mass > 0.0f))
    {
        WARN("bodySetMass: dynamic body has mass %.3f, using %.1f kg instead", mass, BODY_DEFAULT_MASS);
        mass = BODY_DEFAULT_MASS;
    }
    s_store.mass[slot]    = mass;
    s_store.invMass[slot] = isDynamic ? 1.0f / mass : 0.0f;
}

TransformID bodyGetTransform(BodyID id)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodyGetTransform: stale or invalid id 0x%08X", id.value);
        return TRANSFORM_INVALID;
    }
    return s_store.transform[bodyIndex(id)];
}

Vec3 bodyGetHalfExtents(BodyID id)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodyGetHalfExtents: stale or invalid id 0x%08X", id.value);
        return v3Zero;
    }
    return s_store.halfExtents[bodyIndex(id)];
}

void bodySetHalfExtents(BodyID id, Vec3 halfExtents)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodySetHalfExtents: stale or invalid id 0x%08X", id.value);
        return;
    }
    // "!(x >= 0)" is true for negative and for NaN.
    if (!(halfExtents.x >= 0.0f) || !(halfExtents.y >= 0.0f) || !(halfExtents.z >= 0.0f))
    {
        ERROR("bodySetHalfExtents: half extents (%.3f, %.3f, %.3f) must not be negative or NaN",
              halfExtents.x, halfExtents.y, halfExtents.z);
        return;
    }
    s_store.halfExtents[bodyIndex(id)] = halfExtents;
}

f32 bodyGetRadius(BodyID id)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodyGetRadius: stale or invalid id 0x%08X", id.value);
        return 0.0f;
    }
    return s_store.radius[bodyIndex(id)];
}

void bodySetRadius(BodyID id, f32 radius)
{
    if (!bodyIsValid(id))
    {
        ERROR("bodySetRadius: stale or invalid id 0x%08X", id.value);
        return;
    }
    if (!(radius >= 0.0f))
    {
        ERROR("bodySetRadius: radius %.3f must not be negative or NaN", radius);
        return;
    }
    s_store.radius[bodyIndex(id)] = radius;
}

//=====================================================================================================================
// Bulk access

Vec3 *bodiesGatherVelocities(const BodyID *ids, u32 count)
{
    if (count == 0) return NULL;
    if (!ids)
    {
        ERROR("bodiesGatherVelocities: NULL ids with count %u", count);
        return NULL;
    }

    Vec3 *out = (Vec3 *)frameAlloc(sizeof(Vec3) * (u64)count);
    if (!out) return NULL;      // frameAlloc logged the ERROR

    u32 invalid = 0;
    for (u32 i = 0; i < count; i++)
    {
        if (!bodyIsValid(ids[i]))
        {
            out[i] = v3Zero;
            invalid++;
            continue;
        }
        out[i] = s_store.velocity[bodyIndex(ids[i])];
    }
    if (invalid > 0)
        ERROR("bodiesGatherVelocities: %u of %u ids were stale or invalid (read as zero)", invalid, count);
    return out;
}

void bodiesScatterVelocities(const BodyID *ids, const Vec3 *velocities, u32 count)
{
    if (count == 0) return;
    if (!ids || !velocities)
    {
        ERROR("bodiesScatterVelocities: NULL ids or velocities with count %u", count);
        return;
    }

    u32 invalid = 0;
    for (u32 i = 0; i < count; i++)
    {
        if (!bodyIsValid(ids[i]))
        {
            invalid++;
            continue;
        }
        s_store.velocity[bodyIndex(ids[i])] = velocities[i];
    }
    if (invalid > 0)
        ERROR("bodiesScatterVelocities: %u of %u ids were stale or invalid (skipped)", invalid, count);
}

void bodyDebugDraw(PhysDebugBodyFn fn, void *userdata)
{
    if (!bodies || !fn) return;
    for (u32 slot = 0; slot < s_store.highWater; slot++)
    {
        if (!s_store.alive[slot]) continue;
        TransformID t = s_store.transform[slot];
        if (!transformIsValid(t)) continue;

        Vec3 center = v3Add(transformGetPosition(t), s_store.offset[slot]);
        if (s_store.shape[slot] == PSHAPE_BOX)
        {
            Vec3 half = s_store.halfExtents[slot];
            fn(center, half, sqrtf(v3Dot(half, half)), PSHAPE_BOX, userdata);
        }
        else
        {
            fn(center, v3Zero, s_store.radius[slot], PSHAPE_SPHERE, userdata);
        }
    }
}

//=====================================================================================================================
// Bodies from scene entities

// Column of the scene entity archetype with this exact name and size, or NULL.
// Scene files from older versions may lack some fields; NULL then means "not set".
static void *sceneColumn(Archetype *scn, const c8 *name, u32 size)
{
    StructLayout *layout = scn->layout;
    for (u32 f = 0; f < layout->count; f++)
    {
        if (strcmp(layout->fields[f].name, name) != 0) continue;
        if (layout->fields[f].size != size) return NULL;
        return scn->arena[0].fields[f];
    }
    return NULL;
}

static f32 sceneF32(Archetype *scn, const c8 *name, u32 entity)
{
    f32 *column = (f32 *)sceneColumn(scn, name, sizeof(f32));
    return column ? column[entity] : 0.0f;
}

static u32 sceneU32(Archetype *scn, const c8 *name, u32 entity)
{
    u32 *column = (u32 *)sceneColumn(scn, name, sizeof(u32));
    return column ? column[entity] : 0u;
}

BodyDesc sceneEntityBodyDesc(Archetype *sceneEntities, u32 entity, b8 *outHasCollider)
{
    BodyDesc desc = bodyDescDefault();
    if (outHasCollider) *outHasCollider = false;
    if (!sceneEntities || !sceneEntities->layout || !sceneEntities->arena)
    {
        ERROR("sceneEntityBodyDesc: NULL or uncreated scene archetype");
        return desc;
    }

    u32  shape  = sceneU32(sceneEntities, "colliderShape", entity);
    f32  radius = sceneF32(sceneEntities, "sphereRadius", entity);
    Vec3 half   = {sceneF32(sceneEntities, "colliderHalfX", entity),
                   sceneF32(sceneEntities, "colliderHalfY", entity),
                   sceneF32(sceneEntities, "colliderHalfZ", entity)};
    b8 hasHalf   = half.x > 0.0f || half.y > 0.0f || half.z > 0.0f;
    b8 hasRadius = radius > 0.0f;

    // An explicit shape wins; otherwise sizes decide (same rule the old scene
    // physics archetype used, so old scenes keep their colliders).
    if (shape != PSHAPE_SPHERE && shape != PSHAPE_BOX)
    {
        if      (hasHalf)   shape = PSHAPE_BOX;
        else if (hasRadius) shape = PSHAPE_SPHERE;
        else                shape = 0;
    }
    if (outHasCollider) *outHasCollider = (shape != 0);

    u32 type = sceneU32(sceneEntities, "physicsBodyType", entity);
    desc.type        = (type <= (u32)PHYS_BODY_KINEMATIC) ? (PhysBodyType)type : PHYS_BODY_STATIC;
    desc.mass        = sceneF32(sceneEntities, "mass", entity);
    desc.shape       = (shape != 0) ? shape : desc.shape;
    desc.radius      = radius;
    desc.halfExtents = half;
    desc.offset      = (Vec3){sceneF32(sceneEntities, "ColliderOffsetX", entity),
                              sceneF32(sceneEntities, "ColliderOffsetY", entity),
                              sceneF32(sceneEntities, "ColliderOffsetZ", entity)};
    return desc;
}

// The static bodies made for unclaimed scene colliders, and their transforms.
static BodyID      *s_sceneBodies     = NULL;
static TransformID *s_sceneTransforms = NULL;
static u32          s_sceneBodyCount  = 0;
static u32          s_sceneBodyCap    = 0;

void sceneBodiesDestroy(void)
{
    // Body first: it points at the transform.
    for (u32 i = 0; i < s_sceneBodyCount; i++)
    {
        bodyDestroy(s_sceneBodies[i]);
        transformDestroy(s_sceneTransforms[i]);
    }
    if (s_sceneBodies)     dfree(s_sceneBodies, sizeof(BodyID) * s_sceneBodyCap, MEM_TAG_ECS);
    if (s_sceneTransforms) dfree(s_sceneTransforms, sizeof(TransformID) * s_sceneBodyCap, MEM_TAG_ECS);
    s_sceneBodies     = NULL;
    s_sceneTransforms = NULL;
    s_sceneBodyCount  = 0;
    s_sceneBodyCap    = 0;
}

static const c8 *sceneEntityName(Archetype *scn, u32 entity)
{
    c8 (*names)[MAX_NAME_SIZE] = (c8 (*)[MAX_NAME_SIZE])sceneColumn(scn, "name", MAX_NAME_SIZE);
    return names ? names[entity] : "?";
}

static b8 sceneEntityWantsBody(Archetype *scn, const b8 *isActive, const b8 *claimed, u32 entity)
{
    if (isActive && !isActive[entity]) return false;
    if (claimed && claimed[entity]) return false;
    b8 hasCollider = false;
    sceneEntityBodyDesc(scn, entity, &hasCollider);
    return hasCollider;
}

u32 sceneBodiesCreate(Archetype *sceneEntities, const b8 *claimed)
{
    sceneBodiesDestroy();
    if (!sceneEntities || !sceneEntities->layout || !sceneEntities->arena)
    {
        ERROR("sceneBodiesCreate: NULL or uncreated scene archetype");
        return 0;
    }

    u32   entityCount = sceneEntities->arena[0].count;
    Vec3 *positions   = (Vec3 *)sceneColumn(sceneEntities, "position", sizeof(Vec3));
    Vec4 *rotations   = (Vec4 *)sceneColumn(sceneEntities, "rotation", sizeof(Vec4));
    Vec3 *scales      = (Vec3 *)sceneColumn(sceneEntities, "scale",    sizeof(Vec3));
    b8   *isActive    = (b8   *)sceneColumn(sceneEntities, "isActive", sizeof(b8));
    if (entityCount > 0 && !positions)
    {
        ERROR("sceneBodiesCreate: scene has no Vec3 'position' field; no scene colliders were made");
        return 0;
    }

    u32 wanted = 0;
    for (u32 e = 0; e < entityCount; e++)
    {
        if (sceneEntityWantsBody(sceneEntities, isActive, claimed, e)) wanted++;
    }
    if (wanted == 0)
    {
        INFO("sceneBodiesCreate: no unclaimed scene entity has a collider");
        return 0;
    }

    s_sceneBodies     = (BodyID *)dalloc(sizeof(BodyID) * wanted, MEM_TAG_ECS);
    s_sceneTransforms = (TransformID *)dalloc(sizeof(TransformID) * wanted, MEM_TAG_ECS);
    s_sceneBodyCap    = wanted;
    if (!s_sceneBodies || !s_sceneTransforms)
    {
        ERROR("sceneBodiesCreate: out of memory for %u scene bodies", wanted);
        sceneBodiesDestroy();
        return 0;
    }

    u32 failed = 0;
    for (u32 e = 0; e < entityCount; e++)
    {
        if (!sceneEntityWantsBody(sceneEntities, isActive, claimed, e)) continue;

        BodyDesc desc = sceneEntityBodyDesc(sceneEntities, e, NULL);
        if (desc.type != PHYS_BODY_STATIC)
        {
            // Its scene position is what gets drawn and nothing copies a body back to
            // it, so a moving body here would collide somewhere it is not drawn.
            WARN("sceneBodiesCreate: '%s' (entity %u) is not static but belongs to no running "
                 "archetype, so it is made static. Assign it to an archetype with a Body field "
                 "to simulate it.", sceneEntityName(sceneEntities, e), e);
            desc.type = PHYS_BODY_STATIC;
        }

        Vec4 rot = rotations ? rotations[e] : quatIdentity();
        Vec3 scl = scales    ? scales[e]    : v3One;
        TransformID t = transformCreate(positions[e], rot, scl);
        BodyID b = bodyCreate(t, &desc);
        if (bodyIDIsInvalid(b))
        {
            transformDestroy(t);        // bodyCreate / transformCreate logged why
            failed++;
            continue;
        }
        s_sceneTransforms[s_sceneBodyCount] = t;
        s_sceneBodies[s_sceneBodyCount]     = b;
        s_sceneBodyCount++;
    }

    if (failed > 0)
        ERROR("sceneBodiesCreate: %u of %u scene colliders could not be made (see above)", failed, wanted);
    INFO("sceneBodiesCreate: %u static scene bodies", s_sceneBodyCount);
    return s_sceneBodyCount;
}
