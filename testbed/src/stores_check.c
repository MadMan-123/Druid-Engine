// Self-check for the Transform, Renderable and Body stores, the archetype row glue
// (archetype.c: Transform / Render / Body fields) and the physics world running on
// the body store. Needs no window or GL.
//
// Build and run from A:\Dev\Druid with the Bash tool:
//   gcc -std=c11 -Wall -Wextra -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/stores_check.c bin/libdruid.dll.a -o build/stores_check.exe
//   PATH="/a/Dev/Druid/bin:$PATH" ./build/stores_check.exe   (not testbed/bin: its old libdruid.dll would load first)
//
// Some ERROR lines are expected: the test calls the failure paths on purpose and
// prints "(expected ERROR above)" after each one. It prints "ALL PASSED" at the end.

// DEFINE_ARCHETYPE defines the layouts here, as a generated archetype .c does.
#define DRUID_SYSTEM_EXPORT
#include <druid.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); } \
} while (0)

// Equality for any of the three id types, picked by the type of `a` (C has no == for structs).
// A test-only convenience: the engine and games call transformIDEqual / renderableIDEqual / bodyIDEqual.
#define ID_EQ(a, b) _Generic((a), \
    TransformID: transformIDEqual, \
    RenderID:    renderableIDEqual, \
    BodyID:      bodyIDEqual)((a), (b))

#define TEST_STORE_CAPACITY 64u
#define TEST_MODEL_ID       7u

// Buffered (pool) archetype: Alive, Transform, Render, one user field.
#define BUFFERED_FIELDS(FIELD) \
    FIELD(B_ALIVE,     "Alive",     b8,          COLD) \
    FIELD(B_TRANSFORM, "Transform", TransformID, HOT)  \
    FIELD(B_RENDER,    "Render",    RenderID,    HOT)  \
    FIELD(B_HEALTH,    "Health",    f32,         COLD)
DECLARE_ARCHETYPE(Buffered, BUFFERED_FIELDS)
DEFINE_ARCHETYPE(Buffered, BUFFERED_FIELDS)

// Dense (swap-remove) archetype.
#define DENSE_FIELDS(FIELD) \
    FIELD(D_TRANSFORM, "Transform", TransformID, HOT) \
    FIELD(D_RENDER,    "Render",    RenderID,    HOT) \
    FIELD(D_SPEED,     "Speed",     f32,         COLD)
DECLARE_ARCHETYPE(Dense, DENSE_FIELDS)
DEFINE_ARCHETYPE(Dense, DENSE_FIELDS)

// Chunk structs for archetypeFillChunk: one pointer per field, then the count. DenseChunk is
// written the way a generated C header writes it; DRUID_CHUNK_FN gives denseChunk().
typedef struct DenseChunk
{
    TransformID *Transform;
    RenderID    *Render;
    f32         *Speed;
    u32 count;      // entities in this chunk (not a field)
} DenseChunk;
DRUID_CHUNK_FN(Dense, dense)

// A text column is a pointer to a 256-byte array.
#define LABELED_FIELDS(FIELD) \
    FIELD(LB_TRANSFORM, "Transform", TransformID, HOT) \
    FIELD(LB_LABEL,     "Label",     c8[256],     COLD) \
    FIELD(LB_SCORE,     "Score",     u32,         COLD)
DECLARE_ARCHETYPE(Labeled, LABELED_FIELDS)
DEFINE_ARCHETYPE(Labeled, LABELED_FIELDS)
typedef struct LabeledChunk
{
    TransformID *Transform;
    c8         (*Label)[256];
    u32         *Score;
    u32 count;
} LabeledChunk;
DRUID_CHUNK_FN(Labeled, labeled)

// Physics archetypes. Ball: buffered, drawn and simulated.
#define BALL_FIELDS(FIELD) \
    FIELD(BL_ALIVE,     "Alive",     b8,          COLD) \
    FIELD(BL_TRANSFORM, "Transform", TransformID, HOT)  \
    FIELD(BL_RENDER,    "Render",    RenderID,    HOT)  \
    FIELD(BL_BODY,      "Body",      BodyID,      HOT)
DECLARE_ARCHETYPE(Ball, BALL_FIELDS)
DEFINE_ARCHETYPE(Ball, BALL_FIELDS)

// Solid: dense static geometry (the floor) with a body and no renderable.
#define SOLID_FIELDS(FIELD) \
    FIELD(SO_TRANSFORM, "Transform", TransformID, HOT) \
    FIELD(SO_BODY,      "Body",      BodyID,      HOT)
DECLARE_ARCHETYPE(Solid, SOLID_FIELDS)
DEFINE_ARCHETYPE(Solid, SOLID_FIELDS)

// A header generated before the stores: PositionX/Y/Z, no Transform field.
#define LEGACY_FIELDS(FIELD) \
    FIELD(LG_POSITION_X, "PositionX", f32, HOT) \
    FIELD(LG_POSITION_Y, "PositionY", f32, HOT) \
    FIELD(LG_POSITION_Z, "PositionZ", f32, HOT) \
    FIELD(LG_MODEL_ID,   "ModelID",   u32, COLD)
DECLARE_ARCHETYPE(Legacy, LEGACY_FIELDS)
DEFINE_ARCHETYPE(Legacy, LEGACY_FIELDS)

// The scene entity fields sceneEntityBodyDesc / sceneBodiesCreate read (a subset of
// the editor's SceneEntity layout, same names and types).
#define SCENE_FIELDS(FIELD) \
    FIELD(SC_POS,      "position",        Vec3, HOT)  \
    FIELD(SC_ROT,      "rotation",        Vec4, HOT)  \
    FIELD(SC_SCALE,    "scale",           Vec3, HOT)  \
    FIELD(SC_ACTIVE,   "isActive",        b8,   HOT)  \
    FIELD(SC_PHYS,     "physicsBodyType", u32,  COLD) \
    FIELD(SC_MASS,     "mass",            f32,  COLD) \
    FIELD(SC_SHAPE,    "colliderShape",   u32,  COLD) \
    FIELD(SC_RADIUS,   "sphereRadius",    f32,  COLD) \
    FIELD(SC_HALF_X,   "colliderHalfX",   f32,  COLD) \
    FIELD(SC_HALF_Y,   "colliderHalfY",   f32,  COLD) \
    FIELD(SC_HALF_Z,   "colliderHalfZ",   f32,  COLD)
DECLARE_ARCHETYPE(SceneFake, SCENE_FIELDS)
DEFINE_ARCHETYPE(SceneFake, SCENE_FIELDS)

static TransformID rowTransform(Archetype *arch, u32 row)
{
    u32 chunk = row / arch->chunkCapacity;
    u32 local = row % arch->chunkCapacity;
    return ((TransformID *)getArchetypeFields(arch, chunk)[arch->transformField])[local];
}

static RenderID rowRender(Archetype *arch, u32 row)
{
    u32 chunk = row / arch->chunkCapacity;
    u32 local = row % arch->chunkCapacity;
    return ((RenderID *)getArchetypeFields(arch, chunk)[arch->renderField])[local];
}

static void attachBoth(Archetype *arch, u32 row, f32 x)
{
    Vec3 pos = {x, 0.0f, 0.0f};
    CHECK(!transformIDIsInvalid(archetypeAttachTransform(arch, row, pos, quatIdentity(), v3One)));
    CHECK(!renderableIDIsInvalid(archetypeAttachRenderable(arch, row, TEST_MODEL_ID)));
}

static void testBuffered(void)
{
    Archetype arch;
    memset(&arch, 0, sizeof(arch));
    FLAG_SET(arch.flags, ARCH_BUFFERED);
    arch.poolCapacity = 8;
    CHECK(createArchetype(&Buffered_layout, 8, &arch));
    CHECK(arch.transformField == B_TRANSFORM);
    CHECK(arch.renderField == B_RENDER);

    u32 rows[3];
    for (u32 i = 0; i < 3; i++)
    {
        rows[i] = archetypePoolSpawn(&arch);
        CHECK(rows[i] != (u32)-1);
        CHECK(transformIDIsInvalid(rowTransform(&arch, rows[i])));   // spawn starts with no ids
        attachBoth(&arch, rows[i], (f32)i);
    }
    CHECK(transforms->liveCount == 3);
    CHECK(renderables->liveCount == 3);

    TransformID oldT = rowTransform(&arch, rows[1]);
    RenderID    oldR = rowRender(&arch, rows[1]);
    CHECK(transformGetPosition(oldT).x == 1.0f);
    CHECK(ID_EQ(renderables->transform[renderableIndex(oldR)], oldT));
    CHECK(renderables->modelID[renderableIndex(oldR)] == TEST_MODEL_ID);

    // Failure paths: second attach, renderable before transform.
    CHECK(transformIDIsInvalid(archetypeAttachTransform(&arch, rows[1], v3Zero, quatIdentity(), v3One)));
    printf("(expected ERROR above: row already has a transform)\n");

    archetypePoolDespawn(&arch, rows[1]);
    CHECK(transforms->liveCount == 2);
    CHECK(renderables->liveCount == 2);
    CHECK(!transformIsValid(oldT));
    CHECK(!renderableIsValid(oldR));
    CHECK(transformIDIsInvalid(rowTransform(&arch, rows[1])));
    CHECK(renderableIDIsInvalid(rowRender(&arch, rows[1])));

    // Despawn twice must not double free (the row is dead, so it is a no-op).
    archetypePoolDespawn(&arch, rows[1]);
    CHECK(transforms->liveCount == 2);

    // Re-spawn reuses the pool row and the store slots, with a new generation.
    u32 again = archetypePoolSpawn(&arch);
    CHECK(again == rows[1]);
    CHECK(renderableIDIsInvalid(archetypeAttachRenderable(&arch, again, TEST_MODEL_ID)));
    printf("(expected ERROR above: no transform yet)\n");
    attachBoth(&arch, again, 5.0f);
    TransformID newT = rowTransform(&arch, again);
    RenderID    newR = rowRender(&arch, again);
    CHECK(transformIndex(newT) == transformIndex(oldT));
    CHECK(!ID_EQ(newT, oldT));
    CHECK(renderableIndex(newR) == renderableIndex(oldR));
    CHECK(!ID_EQ(newR, oldR));
    CHECK(!transformIsValid(oldT));         // the old id stays stale
    CHECK(transformIsValid(newT));
    CHECK(transformGetPosition(newT).x == 5.0f);

    // Prefabs on store-based archetypes are refused, not stamped.
    CHECK(prefabSpawn(&arch, 0, v3Zero) == (u32)-1);
    printf("(expected ERROR above: prefabs not supported for store-based archetypes)\n");

    CHECK(destroyArchetype(&arch));
    CHECK(transforms->liveCount == 0);
    CHECK(renderables->liveCount == 0);
    printf("buffered: ok\n");
}

static u32 spawnDense(Archetype *arch)
{
    u64 handle = 0;
    CHECK(createEntityInArchetype(arch, &handle));
    u32 chunk = (u32)((handle >> 16) & 0xFFFFu);
    u32 local = (u32)(handle & 0xFFFFu);
    return chunk * arch->chunkCapacity + local;
}

static void testDense(void)
{
    Archetype arch;
    memset(&arch, 0, sizeof(arch));
    archetypeSetChunkSize(&arch, 48);       // 12-byte rows -> 4 per chunk, so the 5th spawn grows
    CHECK(createArchetype(&Dense_layout, 4, &arch));
    CHECK(arch.chunkCapacity == 4);

    u32 rows[5];
    for (u32 i = 0; i < 5; i++)
    {
        rows[i] = spawnDense(&arch);
        CHECK(transformIDIsInvalid(rowTransform(&arch, rows[i])));   // includes the grown chunk
        CHECK(renderableIDIsInvalid(rowRender(&arch, rows[i])));
        attachBoth(&arch, rows[i], 10.0f + (f32)i);
    }
    CHECK(rows[4] == 4);                    // chunk 1, local 0
    CHECK(transforms->liveCount == 5);
    CHECK(renderables->liveCount == 5);

    TransformID t0 = rowTransform(&arch, 0);
    RenderID    r0 = rowRender(&arch, 0);
    TransformID t3 = rowTransform(&arch, 3);

    // Swap-remove row 0: row 3 (last of chunk 0) moves into row 0 with its ids.
    CHECK(removeEntityFromArchetype(&arch, 0, 0));
    CHECK(transforms->liveCount == 4);
    CHECK(renderables->liveCount == 4);
    CHECK(!transformIsValid(t0));
    CHECK(!renderableIsValid(r0));
    CHECK(ID_EQ(rowTransform(&arch, 0), t3));
    CHECK(transformGetPosition(rowTransform(&arch, 0)).x == 13.0f);
    CHECK(transformIDIsInvalid(rowTransform(&arch, 3)));   // old last slot no longer owns it
    CHECK(renderableIDIsInvalid(rowRender(&arch, 3)));
    CHECK(arch.arena[0].count == 3);

    // Remove the last row of chunk 0 (no swap).
    TransformID t2 = rowTransform(&arch, 2);
    CHECK(removeEntityFromArchetype(&arch, 0, 2));
    CHECK(!transformIsValid(t2));
    CHECK(transforms->liveCount == 3);

    // Removing a row that is not in use is refused, so nothing is lost or freed twice.
    CHECK(!removeEntityFromArchetype(&arch, 0, 3));
    printf("(expected ERROR above: index not in use)\n");
    CHECK(transforms->liveCount == 3);

    // A new entity in the freed slot starts with no ids.
    u32 fresh = spawnDense(&arch);
    CHECK(fresh == 2);
    CHECK(transformIDIsInvalid(rowTransform(&arch, fresh)));
    attachBoth(&arch, fresh, 20.0f);
    CHECK(transforms->liveCount == 4);
    CHECK(renderables->liveCount == 4);

    CHECK(destroyArchetype(&arch));
    CHECK(transforms->liveCount == 0);
    CHECK(renderables->liveCount == 0);
    printf("dense: ok\n");
}

static void testRenderableErrors(void)
{
    CHECK(renderableIDIsInvalid(renderableCreate(TRANSFORM_INVALID, TEST_MODEL_ID)));
    printf("(expected ERROR above: invalid transform)\n");

    TransformID t = transformCreate(v3Zero, quatIdentity(), v3One);
    RenderID    r = renderableCreate(t, TEST_MODEL_ID);
    CHECK(renderableIsValid(r));
    renderableSetMaterial(r, 3);
    renderableSetVisible(r, false);
    CHECK(renderables->materialID[renderableIndex(r)] == 3);
    CHECK(!renderables->visible[renderableIndex(r)]);
    renderableDestroy(r);
    renderableDestroy(r);
    printf("(expected ERROR above: stale renderable id)\n");
    CHECK(renderables->liveCount == 0);
    transformDestroy(t);
    printf("renderable errors: ok\n");
}

//=====================================================================================================================
// Physics on the body store

#define PHYS_DT           (1.0f / 60.0f)
#define PHYS_STEPS        300               // 5 simulated seconds: long enough to fall 2 m and settle
#define BALL_RADIUS       0.5f
#define FLOOR_TOP_Y       0.5f              // floor box centred at y 0 with half height 0.5
// Resting height tolerance. The solver lets a resting body sink by about one step of
// gravity (g * dt^2 = 2.7 mm) divided by the 0.2 Baumgarte fraction it corrects per
// step, so about 14 mm at most; 20 mm leaves margin without hiding a real error.
#define REST_TOLERANCE    0.02f

typedef struct
{
    u32       count;
    ContactInfo last;
} ContactLog;

static ContactLog s_ballCollide, s_solidCollide, s_ballTrigger, s_ballTriggerExit, s_zoneTrigger;

static void logContact(ContactLog *log, ContactInfo *info) { log->count++; log->last = *info; }
static void onBallCollide(ContactInfo *info)     { logContact(&s_ballCollide, info); }
static void onSolidCollide(ContactInfo *info)    { logContact(&s_solidCollide, info); }
static void onBallTrigger(ContactInfo *info)     { logContact(&s_ballTrigger, info); }
static void onBallTriggerExit(ContactInfo *info) { logContact(&s_ballTriggerExit, info); }
static void onZoneTrigger(ContactInfo *info)     { logContact(&s_zoneTrigger, info); }

static BodyID rowBody(Archetype *arch, u32 row)
{
    u32 chunk = row / arch->chunkCapacity;
    u32 local = row % arch->chunkCapacity;
    return ((BodyID *)getArchetypeFields(arch, chunk)[arch->bodyField])[local];
}

// A static box in the Solid archetype. Returns its row.
static u32 spawnSolidBox(Archetype *solids, Vec3 center, Vec3 half)
{
    u32 row = spawnDense(solids);
    CHECK(!transformIDIsInvalid(archetypeAttachTransform(solids, row, center, quatIdentity(), v3One)));
    BodyDesc desc = bodyDescDefault();
    desc.type        = PHYS_BODY_STATIC;
    desc.shape       = PSHAPE_BOX;
    desc.halfExtents = half;
    CHECK(!bodyIDIsInvalid(archetypeAttachBody(solids, row, &desc)));
    return row;
}

// A dynamic sphere in the Ball archetype. Returns its row.
static u32 spawnBall(Archetype *balls, Vec3 position)
{
    u32 row = archetypePoolSpawn(balls);
    CHECK(row != (u32)-1);
    CHECK(!transformIDIsInvalid(archetypeAttachTransform(balls, row, position, quatIdentity(), v3One)));
    CHECK(!renderableIDIsInvalid(archetypeAttachRenderable(balls, row, TEST_MODEL_ID)));
    BodyDesc desc = bodyDescDefault();
    desc.shape       = PSHAPE_SPHERE;
    desc.radius      = BALL_RADIUS;
    desc.restitution = 0.0f;    // no bounce, so landing is exactly one collision-enter event
    CHECK(!bodyIDIsInvalid(archetypeAttachBody(balls, row, &desc)));
    return row;
}

static void stepWorld(PhysicsWorld *world, u32 steps)
{
    for (u32 i = 0; i < steps; i++) physWorldStep(world, PHYS_DT);
}

static void testBodyErrors(void)
{
    TransformID t = transformCreate(v3Zero, quatIdentity(), (Vec3){2.0f, 4.0f, 6.0f});
    CHECK(bodyIDIsInvalid(bodyCreate(TRANSFORM_INVALID, NULL)));
    printf("(expected ERROR above: NULL description)\n");
    BodyDesc bad = bodyDescDefault();
    bad.shape = 7;
    CHECK(bodyIDIsInvalid(bodyCreate(t, &bad)));
    printf("(expected ERROR above: bad shape)\n");

    // Size 0 means "from the scale": the scale for a box, the largest axis for a sphere
    // (the built-in meshes span -1..1).
    BodyDesc box = bodyDescDefault();
    BodyID b = bodyCreate(t, &box);
    CHECK(bodyIsValid(b));
    Vec3 half = bodies->halfExtents[bodyIndex(b)];
    CHECK(half.x == 2.0f && half.y == 4.0f && half.z == 6.0f);
    CHECK(bodies->invMass[bodyIndex(b)] == 1.0f);
    CHECK(bodies->owner[bodyIndex(b)].arch == NULL);

    BodyDesc ball = bodyDescDefault();
    ball.shape = PSHAPE_SPHERE;
    ball.type  = PHYS_BODY_STATIC;
    BodyID s = bodyCreate(t, &ball);
    CHECK(bodies->radius[bodyIndex(s)] == 6.0f);
    CHECK(bodies->invMass[bodyIndex(s)] == 0.0f);    // static never moves from impulses

    bodyApplyImpulse(b, (Vec3){0.0f, 2.0f, 0.0f});  // 1 kg: velocity += impulse
    CHECK(bodyGetVelocity(b).y == 2.0f);

    bodyDestroy(b);
    bodyDestroy(s);
    // Every call with a stale id is refused and says so.
    bodyDestroy(b);
    printf("(expected ERROR above: stale body id)\n");
    bodySetVelocity(b, (Vec3){1.0f, 0.0f, 0.0f});
    printf("(expected ERROR above: stale body id)\n");
    CHECK(bodyGetVelocity(b).x == 0.0f);
    printf("(expected ERROR above: stale body id)\n");
    bodyApplyImpulse(b, v3One);
    printf("(expected ERROR above: stale body id)\n");
    bodyApplyForce(b, v3One);
    printf("(expected ERROR above: stale body id)\n");
    CHECK(bodies->liveCount == 0);
    transformDestroy(t);
    printf("body errors: ok\n");
}

static void testPhysicsWorld(void)
{
    PhysicsWorld *world = physWorldCreate((Vec3){0.0f, -9.81f, 0.0f}, PHYS_DT);
    CHECK(world != NULL);

    Archetype solids;
    memset(&solids, 0, sizeof(solids));
    CHECK(createArchetype(&Solid_layout, 8, &solids));
    CHECK(solids.bodyField == SO_BODY);

    Archetype balls;
    memset(&balls, 0, sizeof(balls));
    FLAG_SET(balls.flags, ARCH_BUFFERED);
    balls.poolCapacity = 8;
    CHECK(createArchetype(&Ball_layout, 8, &balls));
    CHECK(balls.bodyField == BL_BODY);

    Archetype zones;
    memset(&zones, 0, sizeof(zones));
    CHECK(createArchetype(&Solid_layout, 4, &zones));
    archetypeSetTrigger(&zones, true);

    archetypeSetCollisionCallbacks(&balls, (CollisionCallbacks){onBallCollide, NULL, onBallTrigger, onBallTriggerExit});
    archetypeSetCollisionCallbacks(&solids, (CollisionCallbacks){onSolidCollide, NULL, NULL, NULL});
    archetypeSetCollisionCallbacks(&zones, (CollisionCallbacks){NULL, NULL, onZoneTrigger, NULL});

    // Floor: 10 x 1 x 10 static box, top at y 0.5. Oversized for the spatial hash on purpose.
    u32 floorRow = spawnSolidBox(&solids, v3Zero, (Vec3){5.0f, 0.5f, 5.0f});
    BodyID floorBody = rowBody(&solids, floorRow);
    // Trigger zone off to the side, y 0..2, with nothing under it.
    u32 zoneRow = spawnSolidBox(&zones, (Vec3){10.0f, 1.0f, 0.0f}, v3One);
    BodyID zoneBody = rowBody(&zones, zoneRow);

    u32 ballRow    = spawnBall(&balls, (Vec3){0.0f, 3.0f, 0.0f});
    u32 diverRow   = spawnBall(&balls, (Vec3){10.0f, 3.5f, 0.0f});   // falls through the zone
    BodyID ballBody  = rowBody(&balls, ballRow);
    BodyID diverBody = rowBody(&balls, diverRow);
    TransformID ballT  = rowTransform(&balls, ballRow);
    TransformID diverT = rowTransform(&balls, diverRow);
    CHECK(bodies->owner[bodyIndex(ballBody)].arch == &balls);
    CHECK(bodies->owner[bodyIndex(ballBody)].poolIdx == ballRow);
    CHECK(bodies->liveCount == 4);

    stepWorld(world, 30);
    CHECK(transformGetPosition(ballT).y < 3.0f);         // it really falls
    stepWorld(world, PHYS_STEPS - 30);

    // The ball rests on the floor: floor top + radius.
    f32 restY = transformGetPosition(ballT).y;
    f32 restV = bodyGetVelocity(ballBody).y;
    printf("ball rest y = %.4f (expected %.4f +- %.3f), vy = %.4f\n",
           restY, FLOOR_TOP_Y + BALL_RADIUS, REST_TOLERANCE, restV);
    CHECK(fabsf(restY - (FLOOR_TOP_Y + BALL_RADIUS)) < REST_TOLERANCE);
    CHECK(fabsf(restV) < 0.05f);

    // Collision enter fired once on each side, with the right owners and ids.
    CHECK(s_ballCollide.count == 1);
    CHECK(s_ballCollide.last.self.arch == &balls && s_ballCollide.last.self.poolIdx == ballRow);
    CHECK(s_ballCollide.last.other.arch == &solids && s_ballCollide.last.other.poolIdx == floorRow);
    CHECK(ID_EQ(s_ballCollide.last.selfBody, ballBody) && ID_EQ(s_ballCollide.last.otherBody, floorBody));
    CHECK(s_solidCollide.count == 1);
    CHECK(s_solidCollide.last.self.arch == &solids && ID_EQ(s_solidCollide.last.selfBody, floorBody));
    CHECK(ID_EQ(s_solidCollide.last.otherBody, ballBody));

    // The diver went through the trigger zone without being stopped, and the trigger
    // callbacks (not the collision ones) fired on both sides, enter then exit.
    f32 diverY = transformGetPosition(diverT).y;
    printf("diver y = %.2f (fell through the trigger)\n", diverY);
    CHECK(diverY < -1.0f);
    CHECK(s_ballTrigger.count == 1 && ID_EQ(s_ballTrigger.last.selfBody, diverBody));
    CHECK(ID_EQ(s_ballTrigger.last.otherBody, zoneBody) && s_ballTrigger.last.other.arch == &zones);
    CHECK(s_zoneTrigger.count == 1 && ID_EQ(s_zoneTrigger.last.selfBody, zoneBody));
    CHECK(s_ballTriggerExit.count == 1 && ID_EQ(s_ballTriggerExit.last.otherBody, zoneBody));
    CHECK(s_ballCollide.count == 1);                     // the zone never counted as a collision

    // Raycasts: beside the ball hits the floor top, straight down hits the ball first.
    PhysRay down = {{0.0f, 10.0f, 2.0f}, {0.0f, -1.0f, 0.0f}, 100.0f};
    PhysRayHit hit = physRaycast(down);
    CHECK(hit.hit && ID_EQ(hit.body, floorBody) && hit.owner.arch == &solids);
    CHECK(fabsf(hit.distance - (10.0f - FLOOR_TOP_Y)) < 1e-3f && hit.normal.y == 1.0f);
    down.origin.z = 0.0f;
    hit = physRaycast(down);
    CHECK(hit.hit && ID_EQ(hit.body, ballBody) && hit.owner.poolIdx == ballRow);
    PhysRayHit hits[4];
    CHECK(physRaycastAll(down, hits, 4) == 2);
    printf("raycast: floor at %.3f, ball at %.3f\n", 10.0f - FLOOR_TOP_Y, hit.distance);

    // Despawning frees body, renderable and transform together.
    u32 liveT = transforms->liveCount, liveR = renderables->liveCount, liveB = bodies->liveCount;
    archetypePoolDespawn(&balls, ballRow);
    CHECK(transforms->liveCount == liveT - 1);
    CHECK(renderables->liveCount == liveR - 1);
    CHECK(bodies->liveCount == liveB - 1);
    CHECK(!bodyIsValid(ballBody));
    bodyApplyImpulse(ballBody, v3One);
    printf("(expected ERROR above: stale body id after despawn)\n");
    stepWorld(world, 10);                                // no exit event for a dead body, no crash

    // Dense swap-remove: the moved row's body must report its new row.
    u32 rowB = spawnSolidBox(&solids, (Vec3){-20.0f, 0.0f, 0.0f}, v3One);
    u32 rowC = spawnSolidBox(&solids, (Vec3){-30.0f, 0.0f, 0.0f}, v3One);
    (void)rowB;
    BodyID movedBody = rowBody(&solids, rowC);
    CHECK(removeEntityFromArchetype(&solids, 0, floorRow));
    CHECK(!bodyIsValid(floorBody));
    CHECK(ID_EQ(rowBody(&solids, floorRow), movedBody));
    CHECK(bodies->owner[bodyIndex(movedBody)].poolIdx == floorRow);

    CHECK(destroyArchetype(&balls));
    CHECK(destroyArchetype(&solids));
    CHECK(destroyArchetype(&zones));
    physWorldDestroy(world);
    CHECK(bodies->liveCount == 0);
    CHECK(renderables->liveCount == 0);
    CHECK(transforms->liveCount == 0);
    printf("physics world: ok\n");
}

static void setSceneEntity(void **f, u32 id, Vec3 pos, u32 bodyType, u32 shape, Vec3 half)
{
    ((Vec3 *)f[SC_POS])[id]    = pos;
    ((Vec4 *)f[SC_ROT])[id]    = quatIdentity();
    ((Vec3 *)f[SC_SCALE])[id]  = (Vec3){2.0f, 2.0f, 2.0f};
    ((b8   *)f[SC_ACTIVE])[id] = true;
    ((u32  *)f[SC_PHYS])[id]   = bodyType;
    ((f32  *)f[SC_MASS])[id]   = 1.0f;
    ((u32  *)f[SC_SHAPE])[id]  = shape;
    ((f32  *)f[SC_HALF_X])[id] = half.x;
    ((f32  *)f[SC_HALF_Y])[id] = half.y;
    ((f32  *)f[SC_HALF_Z])[id] = half.z;
}

static void testSceneBodies(void)
{
    Archetype scn;
    memset(&scn, 0, sizeof(scn));
    CHECK(createArchetype(&SceneFake_layout, 8, &scn));
    void **f = getArchetypeFields(&scn, 0);
    setSceneEntity(f, 0, (Vec3){0.0f, -1.0f, 0.0f}, PHYS_BODY_STATIC, PSHAPE_BOX, (Vec3){6.0f, 0.5f, 6.0f});  // floor
    setSceneEntity(f, 1, v3Zero, PHYS_BODY_STATIC, 0, v3Zero);                         // no collider
    setSceneEntity(f, 2, v3Zero, PHYS_BODY_DYNAMIC, PSHAPE_BOX, v3Zero);               // claimed by an archetype
    setSceneEntity(f, 3, (Vec3){4.0f, 0.0f, 0.0f}, PHYS_BODY_DYNAMIC, PSHAPE_BOX, v3Zero);  // dynamic, no archetype
    scn.arena[0].count = 4;
    scn.activeChunkCount = 1;

    b8 hasCollider = true;
    BodyDesc none = sceneEntityBodyDesc(&scn, 1, &hasCollider);
    CHECK(!hasCollider && none.type == PHYS_BODY_STATIC);
    BodyDesc dyn = sceneEntityBodyDesc(&scn, 2, &hasCollider);
    CHECK(hasCollider && dyn.type == PHYS_BODY_DYNAMIC && dyn.shape == PSHAPE_BOX && dyn.mass == 1.0f);

    b8 claimed[4] = {false, false, true, false};
    CHECK(sceneBodiesCreate(&scn, claimed) == 2);
    printf("(expected WARN above: dynamic scene entity made static)\n");
    CHECK(bodies->liveCount == 2 && transforms->liveCount == 2);
    // The floor keeps its own half extents; entity 3 got its scale and was made static.
    b8 sawFloor = false, sawScaled = false;
    for (u32 slot = 0; slot < bodies->highWater; slot++)
    {
        if (!bodies->alive[slot]) continue;
        CHECK(bodies->type[slot] == PHYS_BODY_STATIC && bodies->owner[slot].arch == NULL);
        Vec3 h = bodies->halfExtents[slot];
        if (h.x == 6.0f && h.y == 0.5f) sawFloor = true;
        if (h.x == 2.0f && h.y == 2.0f) sawScaled = true;
    }
    CHECK(sawFloor && sawScaled);

    // A second call replaces the first; destroy leaves nothing behind.
    CHECK(sceneBodiesCreate(&scn, NULL) == 3);
    printf("(expected WARN above: two dynamic scene entities made static)\n");
    CHECK(bodies->liveCount == 3);
    sceneBodiesDestroy();
    CHECK(bodies->liveCount == 0 && transforms->liveCount == 0);
    CHECK(destroyArchetype(&scn));
    printf("scene bodies: ok\n");
}

// A fast small sphere fired at a thin wall: without CCD it passes through in one
// step; with CCD it is stopped at the wall face.
#define CCD_SPEED       200.0f   // m/s: 3.3 m per 1/60 s step, far more than the wall is thick
#define CCD_RADIUS      0.1f
#define CCD_WALL_HALF_X 0.05f

static f32 fireAtWall(b8 useCcd)
{
    PhysicsWorld *world = physWorldCreate(v3Zero, PHYS_DT);
    CHECK(world != NULL);

    TransformID wallT = transformCreate(v3Zero, quatIdentity(), v3One);
    BodyDesc wall = bodyDescDefault();
    wall.type        = PHYS_BODY_STATIC;
    wall.halfExtents = (Vec3){CCD_WALL_HALF_X, 2.0f, 2.0f};
    BodyID wallB = bodyCreate(wallT, &wall);

    TransformID shotT = transformCreate((Vec3){-2.0f, 0.0f, 0.0f}, quatIdentity(), v3One);
    BodyDesc shot = bodyDescDefault();
    shot.shape  = PSHAPE_SPHERE;
    shot.radius = CCD_RADIUS;
    shot.ccd    = useCcd;
    BodyID shotB = bodyCreate(shotT, &shot);
    bodySetVelocity(shotB, (Vec3){CCD_SPEED, 0.0f, 0.0f});

    stepWorld(world, 1);
    f32 x = transformGetPosition(shotT).x;

    bodyDestroy(shotB);
    bodyDestroy(wallB);
    transformDestroy(shotT);
    transformDestroy(wallT);
    physWorldDestroy(world);
    return x;
}

static void testCcd(void)
{
    f32 without = fireAtWall(false);
    f32 with    = fireAtWall(true);
    printf("ccd: without x = %.3f (tunnelled), with x = %.3f (stopped at %.3f)\n",
           without, with, -(CCD_WALL_HALF_X + CCD_RADIUS));
    CHECK(without > CCD_WALL_HALF_X);
    CHECK(fabsf(with - -(CCD_WALL_HALF_X + CCD_RADIUS)) < 1e-3f);
    CHECK(bodies->liveCount == 0 && transforms->liveCount == 0);
    printf("ccd: ok\n");
}

static void testLegacyLayout(void)
{
    // An old generated header still creates (and destroys) without crashing, and says
    // loudly that it must be regenerated.
    Archetype legacy;
    memset(&legacy, 0, sizeof(legacy));
    CHECK(createArchetype(&Legacy_layout, 4, &legacy));
    printf("(expected ERROR above: legacy layout)\n");
    CHECK(legacy.transformField < 0 && legacy.bodyField < 0);
    CHECK(destroyArchetype(&legacy));
    printf("legacy layout: ok\n");
}

//=====================================================================================================================
// archetypeSpawn, ARCH_COLUMN, the checked store functions, and gather / scatter.

static u32 columnCountOf(Archetype *arch)
{
    return arch->arenaCount;
}

static void testArchetypeSpawn(void)
{
    // Ball: buffered, Alive + Transform + Render + Body.
    Archetype ball;
    memset(&ball, 0, sizeof(ball));
    FLAG_SET(ball.flags, ARCH_BUFFERED);
    ball.poolCapacity = 8;
    CHECK(createArchetype(&Ball_layout, 8, &ball));

    BodyDesc desc = bodyDescDefault();
    u32 row = archetypeSpawn(&ball, (Vec3){1.0f, 2.0f, 3.0f}, TEST_MODEL_ID, &desc);
    CHECK(row != ARCHETYPE_NO_ROW);
    TransformID t = rowTransform(&ball, row);
    RenderID    r = rowRender(&ball, row);
    BodyID      b = ((BodyID *)getArchetypeFields(&ball, 0)[ball.bodyField])[row];
    CHECK(transformIsValid(t) && renderableIsValid(r) && bodyIsValid(b));
    CHECK(transformGetPosition(t).y == 2.0f);
    CHECK(renderableGetModel(r) == TEST_MODEL_ID);
    CHECK(bodies->owner[bodyIndex(b)].arch == &ball && bodies->owner[bodyIndex(b)].poolIdx == row);

    // No body description: no body, the rest is made.
    u32 noBodyRow = archetypeSpawn(&ball, v3Zero, TEST_MODEL_ID, NULL);
    CHECK(noBodyRow != ARCHETYPE_NO_ROW);
    CHECK(bodyIDIsInvalid(((BodyID *)getArchetypeFields(&ball, 0)[ball.bodyField])[noBodyRow]));
    CHECK(transformIsValid(rowTransform(&ball, noBodyRow)));

    // A bad body description fails at the last step: everything made so far is undone.
    u32 transformsBefore  = transforms->liveCount;
    u32 renderablesBefore = renderables->liveCount;
    u32 bodiesBefore      = bodies->liveCount;
    u32 entitiesBefore    = archetypeEntityCount(&ball);
    u32 deadBefore        = ball.deadCount;
    BodyDesc bad = bodyDescDefault();
    bad.shape = 7;
    CHECK(archetypeSpawn(&ball, v3Zero, TEST_MODEL_ID, &bad) == ARCHETYPE_NO_ROW);
    printf("(expected ERROR above: bad body shape, spawn undone)\n");
    CHECK(transforms->liveCount == transformsBefore);
    CHECK(renderables->liveCount == renderablesBefore);
    CHECK(bodies->liveCount == bodiesBefore);
    CHECK(archetypeEntityCount(&ball) == entitiesBefore);
    CHECK(ball.deadCount == deadBefore);            // the pool row went back on the free list

    // ARCH_COLUMN: right type works, wrong size / chunk / field are refused.
    f32 *notAnF32 = ARCH_COLUMN(&ball, 0, BL_ALIVE, f32);
    CHECK(notAnF32 == NULL);
    printf("(expected ERROR above: Alive is 1 byte, f32 is 4)\n");
    b8 *alive = ARCH_COLUMN(&ball, 0, BL_ALIVE, b8);
    CHECK(alive != NULL && alive[row]);
    TransformID *tcol = ARCH_COLUMN(&ball, 0, BL_TRANSFORM, TransformID);
    CHECK(tcol != NULL && ID_EQ(tcol[row], t));
    CHECK(ARCH_COLUMN(&ball, columnCountOf(&ball) + 5, BL_TRANSFORM, TransformID) == NULL);
    printf("(expected ERROR above: no such chunk)\n");
    CHECK(ARCH_COLUMN(&ball, 0, 99, u32) == NULL);
    printf("(expected ERROR above: no such field)\n");
    CHECK(archetypeColumn(NULL, 0, 0, 4) == NULL);
    printf("(expected ERROR above: NULL archetype)\n");

    CHECK(destroyArchetype(&ball));
    CHECK(transforms->liveCount == 0 && renderables->liveCount == 0 && bodies->liveCount == 0);

    // Solid: dense, Transform + Body, no Render field. The model id is ignored.
    Archetype solid;
    memset(&solid, 0, sizeof(solid));
    CHECK(createArchetype(&Solid_layout, 4, &solid));
    desc.type = PHYS_BODY_STATIC;
    u32 solidRow = archetypeSpawn(&solid, v3Zero, 12345u, &desc);
    CHECK(solidRow != ARCHETYPE_NO_ROW);
    CHECK(renderables->liveCount == 0);
    CHECK(bodies->liveCount == 1);
    CHECK(archetypeEntityCount(&solid) == 1);
    CHECK(destroyArchetype(&solid));

    // Dense with a full renderable store: the transform is made, then the renderable
    // fails, and the transform and the row must go away again.
    Archetype dense;
    memset(&dense, 0, sizeof(dense));
    CHECK(createArchetype(&Dense_layout, 4, &dense));
    TransformID filler = transformCreate(v3Zero, quatIdentity(), v3One);
    RenderID fill[TEST_STORE_CAPACITY];
    u32 fillCount = 0;
    while (renderables->liveCount < renderables->capacity)
        fill[fillCount++] = renderableCreate(filler, 0);
    u32 transformsWithFiller = transforms->liveCount;
    CHECK(archetypeSpawn(&dense, v3Zero, TEST_MODEL_ID, NULL) == ARCHETYPE_NO_ROW);
    printf("(expected ERROR above: renderable store is full, spawn undone)\n");
    CHECK(transforms->liveCount == transformsWithFiller);
    CHECK(archetypeEntityCount(&dense) == 0);
    for (u32 i = 0; i < fillCount; i++) renderableDestroy(fill[i]);
    transformDestroy(filler);
    // The same archetype spawns fine once there is room, and the slot is reusable.
    CHECK(archetypeSpawn(&dense, v3Zero, TEST_MODEL_ID, NULL) == 0);
    CHECK(destroyArchetype(&dense));

    // A single archetype refuses a second entity; an archetype without a Transform field fails.
    Archetype single;
    memset(&single, 0, sizeof(single));
    FLAG_SET(single.flags, ARCH_SINGLE);
    CHECK(createArchetype(&Dense_layout, 4, &single));
    CHECK(archetypeSpawn(&single, v3Zero, TEST_MODEL_ID, NULL) != ARCHETYPE_NO_ROW);
    CHECK(archetypeSpawn(&single, v3Zero, TEST_MODEL_ID, NULL) == ARCHETYPE_NO_ROW);
    printf("(expected ERROR above: ARCH_SINGLE already has an entity)\n");
    CHECK(destroyArchetype(&single));

    Archetype legacy;
    memset(&legacy, 0, sizeof(legacy));
    CHECK(createArchetype(&Legacy_layout, 4, &legacy));
    printf("(expected ERROR above: legacy layout)\n");
    CHECK(archetypeSpawn(&legacy, v3Zero, TEST_MODEL_ID, NULL) == ARCHETYPE_NO_ROW);
    printf("(expected ERROR above: no Transform field, spawn undone)\n");
    CHECK(archetypeEntityCount(&legacy) == 0);
    CHECK(destroyArchetype(&legacy));

    CHECK(archetypeSpawn(NULL, v3Zero, 0, NULL) == ARCHETYPE_NO_ROW);
    printf("(expected ERROR above: NULL archetype)\n");
    CHECK(transforms->liveCount == 0 && renderables->liveCount == 0 && bodies->liveCount == 0);
    printf("archetypeSpawn: ok\n");
}

//=====================================================================================================================
// archetypeFillChunk and the generated <name>Chunk() built on it

typedef struct WrongSizeChunk { void *a; void *b; u32 count; } WrongSizeChunk;   // 2 pointers, Dense has 3 fields

static void testFillChunk(void)
{
    Archetype dense;
    memset(&dense, 0, sizeof(dense));
    CHECK(createArchetype(&Dense_layout, 4, &dense));
    CHECK(archetypeSpawn(&dense, (Vec3){1.0f, 2.0f, 3.0f}, TEST_MODEL_ID, NULL) == 0);
    CHECK(archetypeSpawn(&dense, (Vec3){4.0f, 5.0f, 6.0f}, TEST_MODEL_ID, NULL) == 1);

    // Right size: every pointer is the field's column, count is the chunk's entity count.
    DenseChunk chunk;
    memset(&chunk, 0xAB, sizeof(chunk));
    CHECK(archetypeFillChunk(&dense, 0, &chunk, (u32)sizeof(chunk)));
    void **fields = getArchetypeFields(&dense, 0);
    CHECK(chunk.Transform == (TransformID *)fields[D_TRANSFORM]);
    CHECK(chunk.Render    == (RenderID *)fields[D_RENDER]);
    CHECK(chunk.Speed     == (f32 *)fields[D_SPEED]);
    CHECK(chunk.count == 2);
    chunk.Speed[1] = 9.0f;
    CHECK(((f32 *)fields[D_SPEED])[1] == 9.0f);                     // same memory, not a copy

    // The generated one-liner does the same.
    DenseChunk viaFn = denseChunk(&dense, 0);
    CHECK(viaFn.Transform == chunk.Transform && viaFn.count == 2);

    // Size mismatch: ERROR, struct zeroed (never half-filled), false.
    WrongSizeChunk wrong;
    memset(&wrong, 0xAB, sizeof(wrong));
    CHECK(!archetypeFillChunk(&dense, 0, &wrong, (u32)sizeof(wrong)));
    printf("(expected ERROR above: chunk struct has 2 pointers, layout has 3 fields)\n");
    CHECK(wrong.a == NULL && wrong.b == NULL && wrong.count == 0);
    u32 tooBig[16];
    memset(tooBig, 0xAB, sizeof(tooBig));
    CHECK(!archetypeFillChunk(&dense, 0, tooBig, (u32)sizeof(tooBig)));
    printf("(expected ERROR above: struct size does not match)\n");
    CHECK(tooBig[0] == 0 && tooBig[15] == 0);                       // all of chunkSize zeroed

    // Missing chunk is not an error: zeroed, false.
    memset(&chunk, 0xAB, sizeof(chunk));
    CHECK(!archetypeFillChunk(&dense, 40, &chunk, (u32)sizeof(chunk)));
    CHECK(chunk.Transform == NULL && chunk.Render == NULL && chunk.Speed == NULL && chunk.count == 0);
    DenseChunk missing = denseChunk(&dense, dense.arenaCount);
    CHECK(missing.Transform == NULL && missing.count == 0);

    // Bad arguments: loud, and the output is zeroed when there is one.
    memset(&chunk, 0xAB, sizeof(chunk));
    CHECK(!archetypeFillChunk(NULL, 0, &chunk, (u32)sizeof(chunk)));
    printf("(expected ERROR above: NULL archetype)\n");
    CHECK(chunk.Transform == NULL && chunk.count == 0);
    CHECK(!archetypeFillChunk(&dense, 0, NULL, (u32)sizeof(chunk)));
    printf("(expected ERROR above: no output struct)\n");
    CHECK(!archetypeFillChunk(&dense, 0, &chunk, 0));
    printf("(expected ERROR above: no output struct)\n");
    CHECK(destroyArchetype(&dense));

    // A text column: c8 (*Label)[256] points at the 256-byte rows.
    Archetype labeled;
    memset(&labeled, 0, sizeof(labeled));
    CHECK(createArchetype(&Labeled_layout, 4, &labeled));
    CHECK(archetypeSpawn(&labeled, v3Zero, 0, NULL) == 0);
    LabeledChunk text = labeledChunk(&labeled, 0);
    CHECK(text.count == 1 && text.Label != NULL && text.Score != NULL);
    strcpy(text.Label[0], "hello");
    text.Score[0] = 7;
    CHECK(strcmp(((c8 (*)[256])getArchetypeFields(&labeled, 0)[LB_LABEL])[0], "hello") == 0);
    CHECK(sizeof(text.Label[0]) == 256);
    CHECK(destroyArchetype(&labeled));

    // Same function on a pooled archetype keeps the Alive pointer first.
    Archetype pool;
    memset(&pool, 0, sizeof(pool));
    FLAG_SET(pool.flags, ARCH_BUFFERED);
    pool.poolCapacity = 4;
    CHECK(createArchetype(&Buffered_layout, 4, &pool));
    CHECK(archetypeSpawn(&pool, v3Zero, TEST_MODEL_ID, NULL) != ARCHETYPE_NO_ROW);
    struct { b8 *Alive; TransformID *Transform; RenderID *Render; f32 *Health; u32 count; } pooled;
    CHECK(archetypeFillChunk(&pool, 0, &pooled, (u32)sizeof(pooled)));
    CHECK(pooled.Alive == (b8 *)getArchetypeFields(&pool, 0)[B_ALIVE] && pooled.Alive[0]);
    CHECK(destroyArchetype(&pool));

    CHECK(transforms->liveCount == 0 && renderables->liveCount == 0);
    printf("archetypeFillChunk: ok\n");
}

static b8 nearlyEqual(f32 a, f32 b)
{
    return fabsf(a - b) < 1e-6f;
}

static void testTransformAccessors(void)
{
    Vec4 turn = {0.0f, 0.70710678f, 0.0f, 0.70710678f};
    TransformID t = transformCreate((Vec3){1.0f, 2.0f, 3.0f}, quatIdentity(), v3One);

    transformSetRotation(t, turn);
    Vec4 rot = transformGetRotation(t);
    CHECK(nearlyEqual(rot.y, turn.y) && nearlyEqual(rot.w, turn.w));
    transformSetScale(t, (Vec3){2.0f, 3.0f, 4.0f});
    Vec3 scale = transformGetScale(t);
    CHECK(scale.x == 2.0f && scale.y == 3.0f && scale.z == 4.0f);

    Transform whole = {{9.0f, 8.0f, 7.0f}, quatIdentity(), {0.5f, 0.5f, 0.5f}};
    transformSet(t, whole);
    Transform back = transformGet(t);
    CHECK(back.pos.x == 9.0f && back.pos.y == 8.0f && back.pos.z == 7.0f);
    CHECK(back.rot.w == 1.0f && back.scale.y == 0.5f);

    transformDestroy(t);
    Vec4 staleRot = transformGetRotation(t);
    printf("(expected ERROR above: stale transform id)\n");
    CHECK(staleRot.w == 1.0f && staleRot.x == 0.0f);
    Vec3 staleScale = transformGetScale(t);
    printf("(expected ERROR above: stale transform id)\n");
    CHECK(staleScale.x == 1.0f && staleScale.y == 1.0f && staleScale.z == 1.0f);
    transformSetRotation(t, turn);
    printf("(expected ERROR above: stale transform id)\n");
    transformSetScale(t, v3One);
    printf("(expected ERROR above: stale transform id)\n");
    transformSet(t, whole);
    printf("(expected ERROR above: stale transform id)\n");
    CHECK(transforms->liveCount == 0);
    printf("transform accessors: ok\n");
}

static void testBodyAccessors(void)
{
    TransformID t = transformCreate(v3Zero, quatIdentity(), (Vec3){1.0f, 2.0f, 3.0f});
    BodyDesc desc = bodyDescDefault();
    desc.mass = 4.0f;
    BodyID b = bodyCreate(t, &desc);
    CHECK(bodyGetMass(b) == 4.0f);
    CHECK(ID_EQ(bodyGetTransform(b), t));
    Vec3 half = bodyGetHalfExtents(b);
    CHECK(half.x == 1.0f && half.y == 2.0f && half.z == 3.0f);

    // Mass keeps invMass in step, by bodyCreate's rule.
    bodySetMass(b, 2.0f);
    CHECK(bodyGetMass(b) == 2.0f && bodies->invMass[bodyIndex(b)] == 0.5f);
    bodySetMass(b, 0.0f);
    CHECK(bodyGetMass(b) == 1.0f && bodies->invMass[bodyIndex(b)] == 1.0f);    // 1 kg, warned
    bodySetMass(b, -3.0f);
    CHECK(bodyGetMass(b) == 1.0f && bodies->invMass[bodyIndex(b)] == 1.0f);
    printf("(expected WARNING above x2: dynamic body with mass <= 0)\n");

    bodySetHalfExtents(b, (Vec3){0.5f, 0.25f, 0.125f});
    half = bodyGetHalfExtents(b);
    CHECK(half.x == 0.5f && half.y == 0.25f && half.z == 0.125f);
    bodySetHalfExtents(b, (Vec3){1.0f, -1.0f, 1.0f});
    printf("(expected ERROR above: negative half extent)\n");
    CHECK(bodyGetHalfExtents(b).y == 0.25f);                                   // unchanged

    bodySetRadius(b, 1.5f);
    CHECK(bodyGetRadius(b) == 1.5f);
    bodySetRadius(b, -1.0f);
    printf("(expected ERROR above: negative radius)\n");
    CHECK(bodyGetRadius(b) == 1.5f);

    // A static body keeps its mass but never gets an inverse mass.
    BodyDesc stat = bodyDescDefault();
    stat.type = PHYS_BODY_STATIC;
    BodyID s = bodyCreate(t, &stat);
    bodySetMass(s, 5.0f);
    CHECK(bodyGetMass(s) == 5.0f && bodies->invMass[bodyIndex(s)] == 0.0f);

    bodyDestroy(b);
    bodyDestroy(s);
    CHECK(bodyGetMass(b) == 0.0f);
    printf("(expected ERROR above: stale body id)\n");
    bodySetMass(b, 1.0f);
    printf("(expected ERROR above: stale body id)\n");
    CHECK(transformIDIsInvalid(bodyGetTransform(b)));
    printf("(expected ERROR above: stale body id)\n");
    CHECK(bodyGetHalfExtents(b).x == 0.0f);
    printf("(expected ERROR above: stale body id)\n");
    bodySetHalfExtents(b, v3One);
    printf("(expected ERROR above: stale body id)\n");
    CHECK(bodyGetRadius(b) == 0.0f);
    printf("(expected ERROR above: stale body id)\n");
    bodySetRadius(b, 1.0f);
    printf("(expected ERROR above: stale body id)\n");
    transformDestroy(t);
    CHECK(bodies->liveCount == 0 && transforms->liveCount == 0);
    printf("body accessors: ok\n");
}

static void testRenderableAccessors(void)
{
    TransformID t = transformCreate(v3Zero, quatIdentity(), v3One);
    RenderID r = renderableCreate(t, TEST_MODEL_ID);
    CHECK(renderableGetModel(r) == TEST_MODEL_ID);
    CHECK(ID_EQ(renderableGetTransform(r), t));
    renderableDestroy(r);
    CHECK(renderableGetModel(r) == 0);
    printf("(expected ERROR above: stale renderable id)\n");
    CHECK(transformIDIsInvalid(renderableGetTransform(r)));
    printf("(expected ERROR above: stale renderable id)\n");
    transformDestroy(t);
    printf("renderable accessors: ok\n");
}

#define GATHER_COUNT 5u

static void testGatherScatter(void)
{
    TransformID tids[GATHER_COUNT];
    BodyID      bids[GATHER_COUNT];
    BodyDesc    desc = bodyDescDefault();
    for (u32 i = 0; i < GATHER_COUNT; i++)
    {
        tids[i] = transformCreate((Vec3){(f32)i, (f32)i * 2.0f, (f32)i * 3.0f}, quatIdentity(), v3One);
        bids[i] = bodyCreate(tids[i], &desc);
        bodySetVelocity(bids[i], (Vec3){(f32)i, 0.0f, -(f32)i});
    }

    Vec3 *positions = transformsGatherPositions(tids, GATHER_COUNT);
    CHECK(positions != NULL);
    for (u32 i = 0; i < GATHER_COUNT; i++)
        CHECK(positions[i].x == (f32)i && positions[i].y == (f32)i * 2.0f && positions[i].z == (f32)i * 3.0f);

    Vec3 *velocities = bodiesGatherVelocities(bids, GATHER_COUNT);
    CHECK(velocities != NULL);
    for (u32 i = 0; i < GATHER_COUNT; i++)
        CHECK(velocities[i].x == (f32)i && velocities[i].y == 0.0f && velocities[i].z == -(f32)i);

    // Scatter: change the arrays, write them back, read the stores.
    for (u32 i = 0; i < GATHER_COUNT; i++)
    {
        positions[i].y  += 100.0f;
        velocities[i].y  = 7.0f;
    }
    transformsScatterPositions(tids, positions, GATHER_COUNT);
    bodiesScatterVelocities(bids, velocities, GATHER_COUNT);
    for (u32 i = 0; i < GATHER_COUNT; i++)
    {
        CHECK(transformGetPosition(tids[i]).y == (f32)i * 2.0f + 100.0f);
        CHECK(bodyGetVelocity(bids[i]).y == 7.0f);
    }

    // An invalid id gives zero in gather and is skipped in scatter; the others still work.
    TransformID mixed[3] = {tids[1], TRANSFORM_INVALID, tids[2]};
    Vec3 *mixedPositions = transformsGatherPositions(mixed, 3);
    printf("(expected ERROR above: 1 of 3 ids invalid)\n");
    CHECK(mixedPositions != NULL);
    CHECK(mixedPositions[0].x == 1.0f && mixedPositions[2].x == 2.0f);
    CHECK(mixedPositions[1].x == 0.0f && mixedPositions[1].y == 0.0f && mixedPositions[1].z == 0.0f);
    Vec3 writeBack[3] = {{50.0f, 0.0f, 0.0f}, {60.0f, 0.0f, 0.0f}, {70.0f, 0.0f, 0.0f}};
    transformsScatterPositions(mixed, writeBack, 3);
    printf("(expected ERROR above: 1 of 3 ids invalid)\n");
    CHECK(transformGetPosition(tids[1]).x == 50.0f && transformGetPosition(tids[2]).x == 70.0f);

    BodyID staleBody = bids[3];
    bodyDestroy(staleBody);
    BodyID mixedBodies[2] = {bids[0], staleBody};
    Vec3 *mixedVel = bodiesGatherVelocities(mixedBodies, 2);
    printf("(expected ERROR above: 1 of 2 ids invalid)\n");
    CHECK(mixedVel != NULL && mixedVel[0].y == 7.0f && mixedVel[1].y == 0.0f);
    Vec3 newVel[2] = {{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}};
    bodiesScatterVelocities(mixedBodies, newVel, 2);
    printf("(expected ERROR above: 1 of 2 ids invalid)\n");
    CHECK(bodyGetVelocity(bids[0]).x == 1.0f);

    // Edge cases: count 0 is a quiet NULL / no-op, NULL ids is an error.
    CHECK(transformsGatherPositions(tids, 0) == NULL);
    transformsScatterPositions(tids, positions, 0);
    CHECK(bodiesGatherVelocities(bids, 0) == NULL);
    CHECK(transformsGatherPositions(NULL, 3) == NULL);
    printf("(expected ERROR above: NULL ids)\n");
    transformsScatterPositions(NULL, positions, 3);
    printf("(expected ERROR above: NULL ids)\n");
    transformsScatterPositions(tids, NULL, 3);
    printf("(expected ERROR above: NULL positions)\n");
    CHECK(bodiesGatherVelocities(NULL, 3) == NULL);
    printf("(expected ERROR above: NULL ids)\n");
    bodiesScatterVelocities(bids, NULL, 3);
    printf("(expected ERROR above: NULL velocities)\n");

    for (u32 i = 0; i < GATHER_COUNT; i++)
    {
        if (i != 3) bodyDestroy(bids[i]);
        transformDestroy(tids[i]);
    }
    CHECK(bodies->liveCount == 0 && transforms->liveCount == 0);
    printf("gather / scatter: ok\n");
}

// The id types are one-member structs: same size as a u32, INVALID is all ones, and the
// *IDEqual / *IDIsInvalid helpers behave. (Mixing the types is a compile error, which
// id_type_mismatch.c / .cpp check separately.)
static void testIdTypes(void)
{
    CHECK(sizeof(TransformID) == sizeof(u32));
    CHECK(sizeof(RenderID)    == sizeof(u32));
    CHECK(sizeof(BodyID)      == sizeof(u32));

    // The archetype code and the C++ chunk columns treat an unowned id field as all-ones bytes.
    TransformID allOnesT[3];
    RenderID    allOnesR[3];
    BodyID      allOnesB[3];
    memset(allOnesT, 0xFF, sizeof(allOnesT));
    memset(allOnesR, 0xFF, sizeof(allOnesR));
    memset(allOnesB, 0xFF, sizeof(allOnesB));
    for (u32 i = 0; i < 3; i++)
    {
        CHECK(transformIDEqual(allOnesT[i], TRANSFORM_INVALID) && transformIDIsInvalid(allOnesT[i]));
        CHECK(renderableIDEqual(allOnesR[i], RENDER_INVALID)   && renderableIDIsInvalid(allOnesR[i]));
        CHECK(bodyIDEqual(allOnesB[i], BODY_INVALID)           && bodyIDIsInvalid(allOnesB[i]));
    }
    CHECK(TRANSFORM_INVALID.value == 0xFFFFFFFFu);
    CHECK(RENDER_INVALID.value    == 0xFFFFFFFFu);
    CHECK(BODY_INVALID.value      == 0xFFFFFFFFu);

    // The constant works as an initialiser and as an expression.
    TransformID initT = TRANSFORM_INVALID;
    static const BodyID staticB = { STORE_ID_INVALID_VALUE };   // static storage: braces, not the compound literal
    CHECK(transformIDIsInvalid(initT) && bodyIDIsInvalid(staticB));
    CHECK(transformIDIsInvalid(renderableGetTransform(RENDER_INVALID)));   // INVALID is a stale id: ERROR, then INVALID back
    printf("(expected ERROR above: invalid renderable id)\n");

    // Two live ids differ; a reused slot has the same index but a new generation.
    TransformID a = transformCreate(v3Zero, quatIdentity(), v3One);
    TransformID b = transformCreate(v3Zero, quatIdentity(), v3One);
    CHECK(transformIDEqual(a, a) && !transformIDEqual(a, b));
    CHECK(!transformIDIsInvalid(a) && !transformIDIsInvalid(b));
    transformDestroy(a);
    TransformID reused = transformCreate(v3Zero, quatIdentity(), v3One);
    CHECK(transformIndex(reused) == transformIndex(a));
    CHECK(!transformIDEqual(reused, a));
    CHECK(!transformIsValid(a) && transformIsValid(reused));

    // A body and a renderable on b, and their ids are not INVALID.
    RenderID r = renderableCreate(b, TEST_MODEL_ID);
    BodyDesc desc = bodyDescDefault();
    BodyID body = bodyCreate(b, &desc);
    CHECK(!renderableIDIsInvalid(r) && !bodyIDIsInvalid(body));
    CHECK(renderableIDEqual(r, r) && bodyIDEqual(body, body));
    CHECK(transformIDEqual(bodyGetTransform(body), b));

    bodyDestroy(body);
    renderableDestroy(r);
    transformDestroy(reused);
    transformDestroy(b);
    printf("id types: ok\n");
}

// The tests above run without a memory system, where frameAlloc falls back to calloc.
// This one runs gather inside a real frame arena, and checks that it runs out loudly.
static void testGatherInFrame(void)
{
    MemoryConfig config = memDefaultConfig();
    CHECK(memorySystemInit(&config));
    CHECK(transformStoreCreate(TEST_STORE_CAPACITY));

    TransformID ids[GATHER_COUNT];
    for (u32 i = 0; i < GATHER_COUNT; i++)
        ids[i] = transformCreate((Vec3){(f32)i, 0.0f, 0.0f}, quatIdentity(), v3One);

    frameReset();
    u64 usedBefore = memGetArenaUsed(MEM_ARENA_FRAME);
    Vec3 *positions = transformsGatherPositions(ids, GATHER_COUNT);
    CHECK(positions != NULL && positions[GATHER_COUNT - 1].x == (f32)(GATHER_COUNT - 1));
    CHECK(memGetArenaUsed(MEM_ARENA_FRAME) > usedBefore);       // it really came from the frame arena

    // More ids than the frame arena can hold: NULL after an ERROR, not a crash.
    u64 frameBytes = memGetArenaSize(MEM_ARENA_FRAME);
    u32 hugeCount  = (u32)(frameBytes / sizeof(Vec3)) + 1u;
    CHECK(transformsGatherPositions(ids, hugeCount) == NULL);
    printf("(expected ERROR above: out of frame memory)\n");

    frameReset();
    CHECK(memGetArenaUsed(MEM_ARENA_FRAME) == 0);

    for (u32 i = 0; i < GATHER_COUNT; i++) transformDestroy(ids[i]);
    transformStoreDestroy();
    memorySystemShutdown();
    printf("gather in frame arena: ok\n");
}

//=====================================================================================================================
// Entity rows (<name>Entity), the one-callback setters and entityDespawn

// Counts ERROR lines, so a test can say "this call is silent" or "this call logs exactly one ERROR".
static u32 s_errorLines = 0;
static void countErrorLines(LogLevel level, const c8 *message)
{
    (void)message;
    if (level <= LOG_ERROR) s_errorLines++;
}

// The chunk structs a generated header would write, and the one-liners DRUID_CHUNK_FN makes
// from them (playerEntity and friends).
typedef struct BufferedChunk
{
    b8          *Alive;
    TransformID *Transform;
    RenderID    *Render;
    f32         *Health;
    u32 count;
} BufferedChunk;
DRUID_CHUNK_FN(Buffered, buffered)

typedef struct BallChunk
{
    b8          *Alive;
    TransformID *Transform;
    RenderID    *Render;
    BodyID      *Body;
    u32 count;
} BallChunk;
DRUID_CHUNK_FN(Ball, ball)

typedef struct SolidChunk
{
    TransformID *Transform;
    BodyID      *Body;
    u32 count;
} SolidChunk;
DRUID_CHUNK_FN(Solid, solid)

static void testEntityRow(void)
{
    useCustomOutputSrc = true;
    logOutputSrc       = countErrorLines;

    // A dense archetype with a tiny chunk (4 rows each: 60 bytes / 12 per row = 5, aligned down to the
    // SIMD width 4), so row 6 is chunk 1, slot 2.
    Archetype dense;
    memset(&dense, 0, sizeof(dense));
    dense.chunkSizeBytes = 60;
    CHECK(createArchetype(&Dense_layout, 8, &dense));
    CHECK(dense.chunkCapacity == 4);
    for (u32 i = 0; i < 7; i++)
    {
        CHECK(archetypeSpawn(&dense, (Vec3){(f32)i, 0.0f, 0.0f}, TEST_MODEL_ID, NULL) == i);
        DenseChunk chunk = denseChunk(&dense, i / dense.chunkCapacity);
        chunk.Speed[i % dense.chunkCapacity] = 10.0f * (f32)i;
    }

    // The right archetype: every pointer is the row's slot of the column, count is 1.
    u32 errorsBefore = s_errorLines;
    for (u32 row = 0; row < 7; row++)
    {
        u32 chunkIdx = row / dense.chunkCapacity;
        u32 slot     = row % dense.chunkCapacity;
        DenseChunk whole = denseChunk(&dense, chunkIdx);
        DenseChunk one   = denseEntity((EntityRef){&dense, row});
        CHECK(one.count == 1);
        CHECK(one.Transform == whole.Transform + slot);
        CHECK(one.Render    == whole.Render + slot);
        CHECK(one.Speed     == whole.Speed + slot);
        CHECK(*one.Speed == 10.0f * (f32)row);
        CHECK(ID_EQ(one.Transform[0], rowTransform(&dense, row)));
    }
    DenseChunk six = denseEntity((EntityRef){&dense, 6});
    *six.Speed += 1.0f;                                              // a write goes to the real row
    CHECK(denseChunk(&dense, 1).Speed[2] == 61.0f);
    CHECK(s_errorLines == errorsBefore);

    // A pooled archetype: a live row works, a dead row is count 0.
    Archetype pool;
    memset(&pool, 0, sizeof(pool));
    FLAG_SET(pool.flags, ARCH_BUFFERED);
    pool.poolCapacity = 4;
    CHECK(createArchetype(&Buffered_layout, 4, &pool));
    for (u32 i = 0; i < 3; i++) CHECK(archetypeSpawn(&pool, v3Zero, TEST_MODEL_ID, NULL) == i);
    archetypePoolDespawn(&pool, 1);
    BufferedChunk alive = bufferedEntity((EntityRef){&pool, 2});
    CHECK(alive.count == 1 && alive.Alive != NULL && *alive.Alive);
    CHECK(alive.Health == bufferedChunk(&pool, 0).Health + 2);
    BufferedChunk dead = bufferedEntity((EntityRef){&pool, 1});
    CHECK(dead.count == 0 && dead.Alive == NULL && dead.Transform == NULL && dead.Health == NULL);
    CHECK(s_errorLines == errorsBefore);

    // Everything that is "not this entity" is a silent zeroed struct: wrong archetype, NULL
    // archetype (a scene collider), row out of range, row past the high-water mark of a pool.
    Archetype labeled;
    memset(&labeled, 0, sizeof(labeled));
    CHECK(createArchetype(&Labeled_layout, 4, &labeled));
    CHECK(archetypeSpawn(&labeled, v3Zero, 0, NULL) == 0);
    DenseChunk wrong = denseEntity((EntityRef){&labeled, 0});          // a Labeled row, asked as Dense
    CHECK(wrong.count == 0 && wrong.Transform == NULL && wrong.Speed == NULL);
    DenseChunk asPool = denseEntity((EntityRef){&pool, 0});
    CHECK(asPool.count == 0 && asPool.Transform == NULL);
    DenseChunk noArch = denseEntity((EntityRef){NULL, 0});
    CHECK(noArch.count == 0 && noArch.Transform == NULL && noArch.Render == NULL && noArch.Speed == NULL);
    DenseChunk past = denseEntity((EntityRef){&dense, 7});             // first unspawned row
    CHECK(past.count == 0 && past.Speed == NULL);
    DenseChunk far = denseEntity((EntityRef){&dense, 0xFFFFFFFFu});
    CHECK(far.count == 0 && far.Speed == NULL);
    DenseChunk beyondChunks = denseEntity((EntityRef){&dense, 4 * 1000});
    CHECK(beyondChunks.count == 0);
    BufferedChunk poolPast = bufferedEntity((EntityRef){&pool, 3});    // never spawned
    CHECK(poolPast.count == 0 && poolPast.Alive == NULL);
    Archetype blank;
    memset(&blank, 0, sizeof(blank));                                  // never created
    blank.layout = &Dense_layout;                                      // same layout, no storage
    DenseChunk uncreated = denseEntity((EntityRef){&blank, 0});
    CHECK(uncreated.count == 0);
    CHECK(s_errorLines == errorsBefore);

    // A struct that does not match the layout, or no output, is a bug: ERROR each time.
    WrongSizeChunk badStruct;
    memset(&badStruct, 0xAB, sizeof(badStruct));
    CHECK(!archetypeFillRow(&dense, 0, &badStruct, (u32)sizeof(badStruct)));
    CHECK(s_errorLines == errorsBefore + 1);
    CHECK(badStruct.a == NULL && badStruct.b == NULL && badStruct.count == 0);
    CHECK(!archetypeFillRow(&dense, 0, NULL, 24));
    CHECK(s_errorLines == errorsBefore + 2);
    CHECK(!archetypeFillRow(&dense, 0, &badStruct, 0));
    CHECK(s_errorLines == errorsBefore + 3);
    printf("(3 ERROR lines above were counted: bad struct size, NULL output, size 0)\n");

    CHECK(destroyArchetype(&dense));
    CHECK(destroyArchetype(&pool));
    CHECK(destroyArchetype(&labeled));
    CHECK(transforms->liveCount == 0 && renderables->liveCount == 0);
    useCustomOutputSrc = false;
    logOutputSrc       = NULL;
    printf("entity rows: ok\n");
}

static void callbackA(ContactInfo *info) { (void)info; }
static void callbackB(ContactInfo *info) { (void)info; }
static void callbackC(ContactInfo *info) { (void)info; }
static void callbackD(ContactInfo *info) { (void)info; }
static void callbackE(ContactInfo *info) { (void)info; }

static void testCallbackSetters(void)
{
    useCustomOutputSrc = true;
    logOutputSrc       = countErrorLines;

    Archetype arch;
    memset(&arch, 0, sizeof(arch));
    CHECK(createArchetype(&Solid_layout, 4, &arch));
    archetypeSetCollisionCallbacks(&arch, (CollisionCallbacks){callbackA, callbackB, callbackC, callbackD});
    CHECK(!arch.isTrigger);

    // Each setter changes its own callback and nothing else.
    archetypeOnCollideEnter(&arch, callbackE);
    CHECK(arch.cbs.onCollideEnter == callbackE && arch.cbs.onCollideExit == callbackB);
    CHECK(arch.cbs.onTriggerEnter == callbackC && arch.cbs.onTriggerExit == callbackD);
    CHECK(!arch.isTrigger);                                          // a collide setter leaves the flag alone
    archetypeOnCollideExit(&arch, callbackE);
    CHECK(arch.cbs.onCollideExit == callbackE && arch.cbs.onCollideEnter == callbackE);
    CHECK(arch.cbs.onTriggerEnter == callbackC && arch.cbs.onTriggerExit == callbackD);
    CHECK(!arch.isTrigger);

    archetypeOnTriggerEnter(&arch, callbackA);
    CHECK(arch.cbs.onTriggerEnter == callbackA && arch.cbs.onTriggerExit == callbackD);
    CHECK(arch.cbs.onCollideEnter == callbackE && arch.cbs.onCollideExit == callbackE);
    CHECK(arch.isTrigger);                                           // a trigger setter turns it on
    archetypeSetTrigger(&arch, false);
    archetypeOnTriggerExit(&arch, callbackB);
    CHECK(arch.cbs.onTriggerExit == callbackB && arch.cbs.onTriggerEnter == callbackA);
    CHECK(arch.isTrigger);

    // NULL clears one callback; clearing a trigger one does not turn the flag on.
    archetypeSetTrigger(&arch, false);
    archetypeOnTriggerEnter(&arch, NULL);
    CHECK(arch.cbs.onTriggerEnter == NULL && arch.cbs.onTriggerExit == callbackB);
    CHECK(!arch.isTrigger);

    // A NULL archetype is a bug: one ERROR each.
    u32 errorsBefore = s_errorLines;
    archetypeOnTriggerEnter(NULL, callbackA);
    archetypeOnTriggerExit(NULL, callbackA);
    archetypeOnCollideEnter(NULL, callbackA);
    archetypeOnCollideExit(NULL, callbackA);
    CHECK(s_errorLines == errorsBefore + 4);
    printf("(4 ERROR lines above were counted: NULL archetype)\n");

    // Destroying the archetype drops the callbacks (a game DLL may unload under them).
    archetypeOnTriggerEnter(&arch, callbackA);
    CHECK(destroyArchetype(&arch));
    CHECK(arch.cbs.onTriggerEnter == NULL && arch.cbs.onTriggerExit == NULL);
    CHECK(arch.cbs.onCollideEnter == NULL && arch.cbs.onCollideExit == NULL);
    CHECK(!arch.isTrigger);

    useCustomOutputSrc = false;
    logOutputSrc       = NULL;
    printf("callback setters: ok\n");
}

// What the despawn observer was told, in order.
#define OBSERVED_MAX 16
static struct { Archetype *arch; u32 removed; u32 moved; } s_observed[OBSERVED_MAX];
static u32 s_observedCount;
static void recordDespawn(Archetype *arch, u32 removedRow, u32 movedFromRow)
{
    if (s_observedCount < OBSERVED_MAX)
    {
        s_observed[s_observedCount].arch    = arch;
        s_observed[s_observedCount].removed = removedRow;
        s_observed[s_observedCount].moved   = movedFromRow;
    }
    s_observedCount++;
}

// Despawns from normal code, no physics world: the queue is applied by entityApplyDespawns.
static void testDespawnQueue(void)
{
    useCustomOutputSrc = true;
    logOutputSrc       = countErrorLines;
    u32 liveT = transforms->liveCount, liveR = renderables->liveCount;

    // Normal (swap-remove) archetype with 5 rows, speed 0, 10, 20, 30, 40.
    Archetype dense;
    memset(&dense, 0, sizeof(dense));
    CHECK(createArchetype(&Dense_layout, 8, &dense));
    for (u32 i = 0; i < 5; i++)
    {
        CHECK(archetypeSpawn(&dense, (Vec3){(f32)i, 0.0f, 0.0f}, TEST_MODEL_ID, NULL) == i);
        *denseEntity((EntityRef){&dense, i}).Speed = 10.0f * (f32)i;
    }
    CHECK(transforms->liveCount == liveT + 5 && renderables->liveCount == liveR + 5);

    // Rows 1 and 3, 3 twice, queued in the "wrong" order, plus a ref that is out of range.
    // Applied highest first: 3 goes (row 4 moves into 3), then 1 (the row now at 3 moves into 1).
    // Applied in the order queued, removing 1 first would move row 4 into 1, and the ref to
    // row 3 would then remove the wrong entity.
    entitySetDespawnObserver(recordDespawn);
    s_observedCount = 0;
    u32 errorsBefore = s_errorLines;
    entityDespawn((EntityRef){&dense, 1});
    entityDespawn((EntityRef){&dense, 3});
    entityDespawn((EntityRef){&dense, 3});
    entityDespawn((EntityRef){&dense, 40});
    CHECK(archetypeEntityCount(&dense) == 5);                        // queued, not applied yet
    entityApplyDespawns();
    CHECK(s_errorLines == errorsBefore);                             // stale and duplicate are quiet
    CHECK(archetypeEntityCount(&dense) == 3);
    CHECK(*denseEntity((EntityRef){&dense, 0}).Speed == 0.0f);
    CHECK(*denseEntity((EntityRef){&dense, 1}).Speed == 40.0f);
    CHECK(*denseEntity((EntityRef){&dense, 2}).Speed == 20.0f);
    CHECK(denseEntity((EntityRef){&dense, 3}).count == 0);
    CHECK(s_observedCount == 2);
    CHECK(s_observed[0].arch == &dense && s_observed[0].removed == 3 && s_observed[0].moved == 4);
    CHECK(s_observed[1].arch == &dense && s_observed[1].removed == 1 && s_observed[1].moved == 3);
    CHECK(transforms->liveCount == liveT + 3 && renderables->liveCount == liveR + 3);

    // A ref to a row that no longer exists is dropped quietly.
    entityDespawn((EntityRef){&dense, 3});
    entityApplyDespawns();
    CHECK(archetypeEntityCount(&dense) == 3 && s_errorLines == errorsBefore);

    // The last row removed: nothing moves.
    s_observedCount = 0;
    entityDespawn((EntityRef){&dense, 2});
    entityApplyDespawns();
    CHECK(s_observedCount == 1 && s_observed[0].removed == 2 && s_observed[0].moved == ARCHETYPE_NO_ROW);
    CHECK(archetypeEntityCount(&dense) == 2);

    // Pooled archetype: rows stay where they are, a dead row is dropped quietly.
    Archetype pool;
    memset(&pool, 0, sizeof(pool));
    FLAG_SET(pool.flags, ARCH_BUFFERED);
    pool.poolCapacity = 4;
    CHECK(createArchetype(&Buffered_layout, 4, &pool));
    for (u32 i = 0; i < 4; i++) CHECK(archetypeSpawn(&pool, v3Zero, TEST_MODEL_ID, NULL) == i);
    s_observedCount = 0;
    entityDespawn((EntityRef){&pool, 0});
    entityDespawn((EntityRef){&pool, 2});
    entityDespawn((EntityRef){&pool, 2});
    entityApplyDespawns();
    CHECK(archetypeEntityCount(&pool) == 2);
    CHECK(!archetypePoolIsAlive(&pool, 0) && archetypePoolIsAlive(&pool, 1));
    CHECK(!archetypePoolIsAlive(&pool, 2) && archetypePoolIsAlive(&pool, 3));
    CHECK(s_observedCount == 2 && s_observed[0].removed == 2 && s_observed[1].removed == 0);
    CHECK(s_observed[0].moved == ARCHETYPE_NO_ROW && s_observed[1].moved == ARCHETYPE_NO_ROW);
    entityDespawn((EntityRef){&pool, 0});                            // already dead
    entityApplyDespawns();
    CHECK(archetypeEntityCount(&pool) == 2 && s_errorLines == errorsBefore);

    // Refs to an archetype that is destroyed (or never created) before the queue is applied
    // are dropped; no stale memory is touched.
    Archetype blank;
    memset(&blank, 0, sizeof(blank));
    entityDespawn((EntityRef){&blank, 0});
    entityDespawn((EntityRef){&pool, 1});
    entityDespawn((EntityRef){&dense, 0});
    CHECK(destroyArchetype(&pool));
    entityApplyDespawns();
    CHECK(s_errorLines == errorsBefore);
    CHECK(archetypeEntityCount(&dense) == 1);                        // row 0 went, its neighbour moved down
    s_observedCount = 0;

    // NULL arch is an ERROR; a full queue is an ERROR and keeps what it has.
    entityDespawn((EntityRef){NULL, 0});
    CHECK(s_errorLines == errorsBefore + 1);
    for (u32 i = 0; i < ENTITY_DESPAWN_QUEUE_MAX; i++) entityDespawn((EntityRef){&dense, 0});
    CHECK(s_errorLines == errorsBefore + 1);                         // exactly full, still quiet
    entityDespawn((EntityRef){&dense, 0});
    CHECK(s_errorLines == errorsBefore + 2);
    printf("(2 ERROR lines above were counted: NULL ref arch, full queue)\n");
    entityApplyDespawns();
    CHECK(archetypeEntityCount(&dense) == 0);                        // 4096 duplicates removed one row, once
    CHECK(s_observedCount == 1);

    entitySetDespawnObserver(NULL);
    CHECK(destroyArchetype(&dense));
    CHECK(transforms->liveCount == liveT && renderables->liveCount == liveR);
    useCustomOutputSrc = false;
    logOutputSrc       = NULL;
    printf("despawn queue: ok\n");
}

// A pickup: touching it despawns it from inside the trigger callback.
static u32 s_padTouches, s_coinTouches, s_padExits, s_ballsSeen;
static Archetype *s_padsArch;

static void onPadTouched(ContactInfo *info)
{
    s_padTouches++;
    // The row is still readable here: the removal waits until the step is done.
    CHECK(solidEntity(info->self).count == 1);
    BallChunk ball = ballEntity(info->other);
    if (ball.count == 1) s_ballsSeen++;
    entityDespawn(info->self);
    entityDespawn(info->self);       // twice in one frame removes once
}

static void onCoinTouched(ContactInfo *info)
{
    s_coinTouches++;
    CHECK(ballEntity(info->self).count == 1);
    entityDespawn(info->self);
}

static void onPadExit(ContactInfo *info)
{
    s_padExits++;
    CHECK(info->self.arch == s_padsArch);
}

static u32 spawnStaticCoin(Archetype *coins, Vec3 position)
{
    u32 row = archetypePoolSpawn(coins);
    CHECK(row != (u32)-1);
    CHECK(!transformIDIsInvalid(archetypeAttachTransform(coins, row, position, quatIdentity(), v3One)));
    BodyDesc desc = bodyDescDefault();
    desc.type        = PHYS_BODY_STATIC;
    desc.shape       = PSHAPE_BOX;
    desc.halfExtents = (Vec3){0.5f, 0.5f, 0.5f};
    CHECK(!bodyIDIsInvalid(archetypeAttachBody(coins, row, &desc)));
    return row;
}

// entityDespawn from trigger callbacks, for a normal and a pooled archetype, with two
// removals in one physics step on each.
static void testDespawnInCallbacks(void)
{
    useCustomOutputSrc = true;
    logOutputSrc       = countErrorLines;
    u32 errorsBefore = s_errorLines;
    u32 liveT = transforms->liveCount, liveR = renderables->liveCount, liveB = bodies->liveCount;

    PhysicsWorld *world = physWorldCreate((Vec3){0.0f, -9.81f, 0.0f}, PHYS_DT);
    CHECK(world != NULL);

    Archetype pads;        // normal (swap-remove), Solid layout
    memset(&pads, 0, sizeof(pads));
    CHECK(createArchetype(&Solid_layout, 8, &pads));
    Archetype coins;       // pooled
    memset(&coins, 0, sizeof(coins));
    FLAG_SET(coins.flags, ARCH_BUFFERED);
    coins.poolCapacity = 8;
    CHECK(createArchetype(&Ball_layout, 8, &coins));
    Archetype balls;       // the things that touch them: dynamic, pooled
    memset(&balls, 0, sizeof(balls));
    FLAG_SET(balls.flags, ARCH_BUFFERED);
    balls.poolCapacity = 8;
    CHECK(createArchetype(&Ball_layout, 8, &balls));
    s_padsArch = &pads;

    archetypeOnTriggerEnter(&pads, onPadTouched);
    archetypeOnTriggerExit(&pads, onPadExit);
    archetypeOnTriggerEnter(&coins, onCoinTouched);
    CHECK(pads.isTrigger && coins.isTrigger && !balls.isTrigger);

    // Pads at x = 0, 10, 20 (the middle one is never touched). Coins at x = 40, 50.
    // One ball falls onto each of pad 0, pad 2, coin 0 and coin 1, all in the same step.
    u32 padRows[3];
    padRows[0] = spawnSolidBox(&pads, (Vec3){ 0.0f, 1.0f, 0.0f}, v3One);
    padRows[1] = spawnSolidBox(&pads, (Vec3){10.0f, 1.0f, 0.0f}, v3One);
    padRows[2] = spawnSolidBox(&pads, (Vec3){20.0f, 1.0f, 0.0f}, v3One);
    spawnStaticCoin(&coins, (Vec3){40.0f, 1.0f, 0.0f});
    spawnStaticCoin(&coins, (Vec3){50.0f, 1.0f, 0.0f});
    const f32 ballXs[4] = {0.0f, 20.0f, 40.0f, 50.0f};
    for (u32 i = 0; i < 4; i++) spawnBall(&balls, (Vec3){ballXs[i], 3.5f, 0.0f});
    BodyID survivorBody = rowBody(&pads, padRows[1]);
    CHECK(bodies->liveCount == liveB + 9);

    s_padTouches = s_coinTouches = s_padExits = s_ballsSeen = 0;
    stepWorld(world, 120);                                           // 2 s: the balls fall through everything

    // Each pickup fired once and is gone; the untouched pad survived, moved to row 0.
    CHECK(s_padTouches == 2 && s_coinTouches == 2);
    CHECK(s_ballsSeen == 2);
    CHECK(archetypeEntityCount(&pads) == 1);
    CHECK(archetypeEntityCount(&coins) == 0);
    CHECK(!archetypePoolIsAlive(&coins, 0) && !archetypePoolIsAlive(&coins, 1));
    SolidChunk left = solidEntity((EntityRef){&pads, 0});
    CHECK(left.count == 1 && ID_EQ(*left.Body, survivorBody) && bodyIsValid(survivorBody));
    CHECK(fabsf(transformGetPosition(*left.Transform).x - 10.0f) < 1e-4f);
    CHECK(bodies->owner[bodyIndex(survivorBody)].arch == &pads);
    CHECK(bodies->owner[bodyIndex(survivorBody)].poolIdx == 0);      // its owner row followed the swap
    CHECK(bodies->liveCount == liveB + 5);                           // 1 pad + 4 balls
    CHECK(transforms->liveCount == liveT + 5);
    CHECK(renderables->liveCount == liveR + 4);                      // balls only
    CHECK(s_padExits <= 2);                                          // a removed body gets at most a clean exit
    printf("pads touched %u, coins touched %u, balls seen %u, pad exits %u\n",
           s_padTouches, s_coinTouches, s_ballsSeen, s_padExits);

    // From normal code, outside any callback: one more step applies it.
    entityDespawn((EntityRef){&pads, 0});
    CHECK(archetypeEntityCount(&pads) == 1);
    stepWorld(world, 1);
    CHECK(archetypeEntityCount(&pads) == 0);
    CHECK(!bodyIsValid(survivorBody));
    entityDespawn((EntityRef){&pads, 0});                            // stale now: quiet
    stepWorld(world, 5);
    CHECK(s_errorLines == errorsBefore);

    // Less than one fixed step still applies the queue (no substep runs).
    u32 row = spawnStaticCoin(&coins, (Vec3){60.0f, 1.0f, 0.0f});
    entityDespawn((EntityRef){&coins, row});
    physWorldStep(world, PHYS_DT * 0.01f);
    CHECK(!archetypePoolIsAlive(&coins, row));

    CHECK(destroyArchetype(&pads));
    CHECK(destroyArchetype(&coins));
    CHECK(destroyArchetype(&balls));
    physWorldDestroy(world);
    CHECK(bodies->liveCount == liveB && transforms->liveCount == liveT && renderables->liveCount == liveR);
    CHECK(s_errorLines == errorsBefore);
    useCustomOutputSrc = false;
    logOutputSrc       = NULL;
    printf("despawn in callbacks: ok\n");
}

int main(void)
{
    CHECK(transformStoreCreate(TEST_STORE_CAPACITY));
    CHECK(renderableStoreCreate(TEST_STORE_CAPACITY));
    CHECK(bodyStoreCreate(TEST_STORE_CAPACITY));

    testBuffered();
    testDense();
    testRenderableErrors();
    testBodyErrors();
    testPhysicsWorld();
    testSceneBodies();
    testCcd();
    testLegacyLayout();
    testArchetypeSpawn();
    testFillChunk();
    testTransformAccessors();
    testBodyAccessors();
    testRenderableAccessors();
    testGatherScatter();
    testIdTypes();
    testEntityRow();
    testCallbackSetters();
    testDespawnQueue();
    testDespawnInCallbacks();

    bodyStoreDestroy();
    renderableStoreDestroy();
    transformStoreDestroy();
    CHECK(bodies == NULL && renderables == NULL && transforms == NULL);
    testGatherInFrame();
    printf("ALL PASSED\n");
    return 0;
}
