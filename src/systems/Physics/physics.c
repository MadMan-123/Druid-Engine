
#include "../../../include/druid.h"
#include <math.h>
#include <string.h>

// Physics world: gravity, fixed timestep and the solver. It simulates every live
// body in the body store (bodies.c) and reads / writes positions through the
// transform store. There is nothing to register: a body exists, so it is simulated.

//=====================================================================================================================
// Constants

#define MAX_PHYS_PAIRS       65536
#define MAX_PHYS_MANIFOLDS   32768
#define MAX_PHYS_BODIES      BODY_MAX_CAPACITY

//=====================================================================================================================
// CollisionPair — two entries of this step's body list (indices into the g_bp* arrays)

typedef struct
{
    u32 bpIdxA, bpIdxB;
} CollisionPair;

// This step's body list: one entry per live body with a valid transform, built at
// the start of each substep. These are scratch copies for the broadphase and the
// narrowphase (world-space collider centre, bounds); the body store stays the one
// definition of a body.
static u32 g_bpSlot[MAX_PHYS_BODIES];      // body store slot
static f32 g_bpPosX[MAX_PHYS_BODIES];      // collider centre: transform position + offset
static f32 g_bpPosY[MAX_PHYS_BODIES];
static f32 g_bpPosZ[MAX_PHYS_BODIES];
static f32 g_bpRadius[MAX_PHYS_BODIES];    // bounding sphere radius (expanded for CCD bodies)
static f32 g_bpHalfX[MAX_PHYS_BODIES];     // box half-extents (0 if sphere)
static f32 g_bpHalfY[MAX_PHYS_BODIES];
static f32 g_bpHalfZ[MAX_PHYS_BODIES];
static u32 g_bpShape[MAX_PHYS_BODIES];     // PSHAPE_SPHERE or PSHAPE_BOX
static u32 g_bpBodyType[MAX_PHYS_BODIES];
static f32 g_bpVelX[MAX_PHYS_BODIES];      // start-of-step velocity (CCD bodies only)
static f32 g_bpVelY[MAX_PHYS_BODIES];
static f32 g_bpVelZ[MAX_PHYS_BODIES];
static b8  g_bpCCD[MAX_PHYS_BODIES];       // true if this body sweeps
static u32 g_bodyCount;

// Bodies skipped last step because their transform was destroyed under them, so the
// WARN fires when the number changes instead of every step.
static u32 g_lastStaleTransformCount;

//=====================================================================================================================
// Contact-state tracking — enter/exit pair event detection
//
// Pair key: u64 = (smaller BodyID << 32) | larger BodyID. Full ids, not slots, so a
// slot freed and reused within a step reads as a new pair, not a continuing one.
//
// Open-addressing hash set, two generations (prev/curr) swapped each substep.

#define CS_TABLE_SIZE 131072u   // must be power of 2; >= 2*MAX_PHYS_MANIFOLDS
#define CS_SENTINEL   0xFFFFFFFFFFFFFFFFULL

static u64 g_csPrev[CS_TABLE_SIZE];
static u64 g_csCurr[CS_TABLE_SIZE];
static u32 g_csCurrCount;
static b8  g_csInitialised;

static inline u64 csPairKey(BodyID a, BodyID b)
{
    if (a.value < b.value) return ((u64)a.value << 32) | b.value;
    return ((u64)b.value << 32) | a.value;
}

static inline b8 csInsert(u64 *table, u64 key)
{
    u32 slot = (u32)(key ^ (key >> 17)) & (CS_TABLE_SIZE - 1u);
    for (u32 p = 0; p < 32; p++)
    {
        u32 s = (slot + p) & (CS_TABLE_SIZE - 1u);
        if (table[s] == CS_SENTINEL) { table[s] = key; return true; }
        if (table[s] == key)          return true;
    }
    return false;
}

static inline b8 csContains(const u64 *table, u64 key)
{
    u32 slot = (u32)(key ^ (key >> 17)) & (CS_TABLE_SIZE - 1u);
    for (u32 p = 0; p < 32; p++)
    {
        u32 s = (slot + p) & (CS_TABLE_SIZE - 1u);
        if (table[s] == key)         return true;
        if (table[s] == CS_SENTINEL) return false;
    }
    return false;
}

static void csSwapAndClear(void)
{
    memcpy(g_csPrev, g_csCurr, sizeof(g_csCurr));
    memset(g_csCurr, 0xFF, sizeof(g_csCurr));
    g_csCurrCount = 0;
}

//=====================================================================================================================
// Spatial hash grid — single-cell insertion + 27-neighbor query

#define SH_TABLE_SIZE 262144u  // power of 2, sized for up to 1M bodies
#define SH_SENTINEL   0xFFFFFFFFu

static u32 g_shTable[SH_TABLE_SIZE];
static u32 g_shNext[MAX_PHYS_BODIES];
static f32 g_shCellSize;
static f32 g_shInvCell;

// Dirty bucket tracking — only clear buckets that were actually used
static u32 g_shDirtyBuckets[SH_TABLE_SIZE];
static u32 g_shDirtyCount;

static inline i32 sh_floor(f32 v)
{
    return (i32)floorf(v * g_shInvCell);
}

static inline u32 sh_hash(i32 ix, i32 iy, i32 iz)
{
    u32 h = (u32)((ix * 92837111) ^ (iy * 689287499) ^ (iz * 283923481));
    return h & (SH_TABLE_SIZE - 1u);
}

// Auxiliary chain for multi-cell insertions.  When a large body spans more
// than one cell we need extra "ghost" entries that map back to the same body
// index but live in different hash buckets.  g_shNext[] only has MAX_PHYS_BODIES
// slots (one per real body), so ghosts go into a separate pool.
#define SH_MAX_GHOSTS (MAX_PHYS_BODIES * 4)
static u32 g_shGhostBody[SH_MAX_GHOSTS];
static u32 g_shGhostNext[SH_MAX_GHOSTS];
static u32 g_shGhostCount = 0;

// Bodies that span more cells than SH_MAX_CELLS_PER_BODY are too large for the
// ghost pool.  They are registered here and paired with every dynamic body in a
// brute-force pass after the hash query — guarantees large statics (floors, walls)
// are never silently dropped from collision detection.
#define SH_MAX_CELLS_PER_BODY 64
#define SH_MAX_OVERSIZED      256
static u32 g_shOversized[SH_MAX_OVERSIZED];
static u32 g_shOversizedCount = 0;

static void sh_clear(void)
{
    // Only clear buckets that were actually touched — avoids memset of 65K entries
    for (u32 i = 0; i < g_shDirtyCount; i++) g_shTable[g_shDirtyBuckets[i]] = SH_SENTINEL;
    for (u32 i = 0; i < g_bodyCount;    i++) g_shNext[i] = SH_SENTINEL;
    for (u32 i = 0; i < g_shGhostCount; i++) g_shGhostNext[i] = SH_SENTINEL;
    g_shDirtyCount    = 0;
    g_shOversizedCount = 0;
}

static void sh_insertSingle(u32 idx, i32 cx, i32 cy, i32 cz, b8 isGhost)
{
    u32 h = sh_hash(cx, cy, cz);
    if (g_shTable[h] == SH_SENTINEL && g_shDirtyCount < SH_TABLE_SIZE)
        g_shDirtyBuckets[g_shDirtyCount++] = h;
    if (!isGhost)
    {
        g_shNext[idx] = g_shTable[h];
        g_shTable[h]  = idx;
    }
    else if (g_shGhostCount < SH_MAX_GHOSTS)
    {
        u32 gi = g_shGhostCount++;
        g_shGhostBody[gi] = idx;
        g_shGhostNext[gi] = g_shTable[h];
        // Ghost indices are offset by MAX_PHYS_BODIES so the lookup can
        // distinguish them from real body indices.
        g_shTable[h] = MAX_PHYS_BODIES + gi;
    }
}

static void sh_insert(u32 idx)
{
    // Use actual box extents for AABB when available, bounding sphere otherwise
    f32 extX, extY, extZ;
    if (g_bpShape[idx] == PSHAPE_BOX && (g_bpHalfX[idx] > 0.0f || g_bpHalfY[idx] > 0.0f || g_bpHalfZ[idx] > 0.0f))
    {
        extX = g_bpHalfX[idx];
        extY = g_bpHalfY[idx];
        extZ = g_bpHalfZ[idx];
    }
    else
    {
        extX = extY = extZ = g_bpRadius[idx];
    }

    f32 maxExt = extX > extY ? extX : extY;
    if (extZ > maxExt) maxExt = extZ;
    if (maxExt <= g_shCellSize)
    {
        sh_insertSingle(idx, sh_floor(g_bpPosX[idx]), sh_floor(g_bpPosY[idx]),
                         sh_floor(g_bpPosZ[idx]), false);
        return;
    }
    i32 minX = sh_floor(g_bpPosX[idx] - extX), maxX = sh_floor(g_bpPosX[idx] + extX);
    i32 minY = sh_floor(g_bpPosY[idx] - extY), maxY = sh_floor(g_bpPosY[idx] + extY);
    i32 minZ = sh_floor(g_bpPosZ[idx] - extZ), maxZ = sh_floor(g_bpPosZ[idx] + extZ);
    // Bodies spanning too many cells go into the oversized sidelist.  They are
    // paired with every dynamic body in a brute-force pass — never silently dropped.
    i32 span = (maxX - minX + 1) * (maxY - minY + 1) * (maxZ - minZ + 1);
    if (span > SH_MAX_CELLS_PER_BODY)
    {
        if (g_shOversizedCount < SH_MAX_OVERSIZED)
            g_shOversized[g_shOversizedCount++] = idx;
        return;
    }
    b8 first = true;
    for (i32 ix = minX; ix <= maxX; ix++)
    for (i32 iy = minY; iy <= maxY; iy++)
    for (i32 iz = minZ; iz <= maxZ; iz++)
    {
        sh_insertSingle(idx, ix, iy, iz, !first);
        first = false;
    }
}

//=====================================================================================================================
// PhysicsWorld struct

struct PhysicsWorld
{
    Vec3 gravity;
    f32  fixedTimestep;
    u32  solverIterations;
    u32  substeps;
    f32  accumulator;

    CollisionPair    pairs[MAX_PHYS_PAIRS];
    u32              pairCount;

    ContactManifold  manifolds[MAX_PHYS_MANIFOLDS];
    u32              manifoldCount;

    u32         physFrameCounter; // steps taken, for the first-step log line
};

static f32 clampf_local(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Transform slot of a body, or false when its transform was destroyed under it.
static b8 bodyTransformSlot(u32 slot, u32 *outT)
{
    TransformID t = bodies->transform[slot];
    if (!transformIsValid(t)) return false;
    *outT = transformIndex(t);
    return true;
}

static void moveBody(u32 t, Vec3 delta)
{
    transforms->posX[t] += delta.x;
    transforms->posY[t] += delta.y;
    transforms->posZ[t] += delta.z;
}

// A body's owner archetype decides whether it is a trigger and which callbacks fire.
// Bodies with no owner (static scene colliders) are never triggers.
static b8 bodyIsTrigger(u32 slot)
{
    Archetype *arch = bodies->owner[slot].arch;
    return arch && arch->isTrigger;
}

//=====================================================================================================================
// Flat body list build — every live body, each substep

static void buildBodyList(f32 subDt)
{
    g_bodyCount = 0;
    u32 staleTransforms = 0;

    for (u32 slot = 0; slot < bodies->highWater && g_bodyCount < MAX_PHYS_BODIES; slot++)
    {
        if (!bodies->alive[slot]) continue;
        u32 t = 0;
        if (!bodyTransformSlot(slot, &t))
        {
            staleTransforms++;
            continue;
        }

        u32  idx    = g_bodyCount++;
        Vec3 offset = bodies->offset[slot];
        g_bpSlot[idx]     = slot;
        g_bpPosX[idx]     = transforms->posX[t] + offset.x;
        g_bpPosY[idx]     = transforms->posY[t] + offset.y;
        g_bpPosZ[idx]     = transforms->posZ[t] + offset.z;
        g_bpBodyType[idx] = bodies->type[slot];
        g_bpShape[idx]    = bodies->shape[slot];

        if (g_bpShape[idx] == PSHAPE_BOX)
        {
            Vec3 h = bodies->halfExtents[slot];
            g_bpHalfX[idx]  = h.x;
            g_bpHalfY[idx]  = h.y;
            g_bpHalfZ[idx]  = h.z;
            g_bpRadius[idx] = sqrtf(h.x*h.x + h.y*h.y + h.z*h.z);
        }
        else
        {
            g_bpRadius[idx] = bodies->radius[slot];
            g_bpHalfX[idx] = g_bpHalfY[idx] = g_bpHalfZ[idx] = 0.0f;
        }

        // CCD: store velocity and expand bounding sphere to cover full sweep
        g_bpCCD[idx] = bodies->ccd[slot];
        if (g_bpCCD[idx])
        {
            Vec3 v = bodies->velocity[slot];
            g_bpVelX[idx] = v.x;
            g_bpVelY[idx] = v.y;
            g_bpVelZ[idx] = v.z;
            g_bpRadius[idx] += sqrtf(v.x*v.x + v.y*v.y + v.z*v.z) * subDt;
        }
        else
        {
            g_bpVelX[idx] = g_bpVelY[idx] = g_bpVelZ[idx] = 0.0f;
        }
    }

    if (staleTransforms != g_lastStaleTransformCount && staleTransforms > 0)
        WARN("physWorldStep: %u bodies are not simulated because their transform was destroyed "
             "(free the body before its transform)", staleTransforms);
    g_lastStaleTransformCount = staleTransforms;
}

//=====================================================================================================================
// Spatial hash broadphase — O(N) build, O(N·27·k) query

static u32 broadphaseGetPairs(CollisionPair *pairs, u32 maxPairs)
{
    if (g_bodyCount == 0) return 0;

    // Cell size = 2 * max bounding radius of DYNAMIC bodies only.
    // Using max across ALL bodies (including large static bodies like a sun) causes
    // a few large bodies to inflate the cell size, collapsing the whole scene into
    // 3-7 cells per axis → chain lengths of 100s → near-O(n²) broadphase.
    // Static bodies are handled correctly regardless — they just get inserted at their
    // cell and will be found by any dynamic body querying the 27 neighbors.
    f32 maxR = 0.0f;
    for (u32 i = 0; i < g_bodyCount; i++)
        if (g_bpBodyType[i] != PHYS_BODY_STATIC && g_bpRadius[i] > maxR)
            maxR = g_bpRadius[i];
    // Fall back to overall max if no dynamic bodies have a meaningful radius
    if (maxR < 0.01f)
        for (u32 i = 0; i < g_bodyCount; i++)
            if (g_bpRadius[i] > maxR) maxR = g_bpRadius[i];
    g_shCellSize = maxR * 2.0f;
    if (g_shCellSize < 0.01f) g_shCellSize = 1.0f;
    g_shInvCell  = 1.0f / g_shCellSize;

    g_shGhostCount     = 0;
    g_shOversizedCount = 0;
    sh_clear();
    for (u32 i = 0; i < g_bodyCount; i++) sh_insert(i);

    // Dedup hash set — sized large enough to handle heavy ghost/oversized loads.
    #define SEEN_SIZE 16384u
    #define SEEN_MASK (SEEN_SIZE - 1u)
    static u64 seenPairs[SEEN_SIZE];
    static u32 seenSlots[SEEN_SIZE];
    u32 seenCount = 0;
    memset(seenPairs, 0xFF, sizeof(seenPairs));

    u32 pairCount = 0;

    // Dedup-check and emit one candidate pair (I, J).
    #define TRY_EMIT_PAIR(I, J)                                                          \
    do {                                                                                 \
        u32 _i = (I), _j = (J);                                                         \
        if (_i == _j) break;                                                             \
        if (g_bpBodyType[_i] == PHYS_BODY_STATIC &&                                     \
            g_bpBodyType[_j] == PHYS_BODY_STATIC) break;                                \
        u32 _lo = _i < _j ? _i : _j;                                                    \
        u32 _hi = _i < _j ? _j : _i;                                                    \
        u64 _key = ((u64)_lo << 32) | _hi;                                              \
        u32 _sh  = (u32)(_key ^ (_key >> 17)) & SEEN_MASK;                              \
        b8  _dup = false;                                                                \
        for (u32 _p = 0; _p < 16; _p++) {                                               \
            u32 _slot = (_sh + _p) & SEEN_MASK;                                         \
            if (seenPairs[_slot] == _key) { _dup = true; break; }                       \
            if (seenPairs[_slot] == 0xFFFFFFFFFFFFFFFFULL) {                             \
                seenPairs[_slot] = _key;                                                 \
                if (seenCount < SEEN_SIZE) seenSlots[seenCount++] = _slot;              \
                break;                                                                   \
            }                                                                            \
        }                                                                                \
        if (!_dup) {                                                                     \
            f32 _dx = g_bpPosX[_i] - g_bpPosX[_j];                                     \
            f32 _dy = g_bpPosY[_i] - g_bpPosY[_j];                                     \
            f32 _dz = g_bpPosZ[_i] - g_bpPosZ[_j];                                     \
            f32 _sr = g_bpRadius[_i] + g_bpRadius[_j];                                  \
            if (_dx*_dx + _dy*_dy + _dz*_dz < _sr * _sr && pairCount < maxPairs) {     \
                CollisionPair *_cp = &pairs[pairCount++];                                \
                _cp->bpIdxA = _i;             _cp->bpIdxB = _j;                         \
            }                                                                            \
        }                                                                                \
    } while (0)

    // ── Hash query pass ──────────────────────────────────────────────────────────
    // Query the AABB of each body (not just its center ±1) so medium-large bodies
    // correctly find their neighbors without relying solely on ghost insertion.
    for (u32 i = 0; i < g_bodyCount; i++)
    {
        f32 ex = g_bpHalfX[i] > 0.0f ? g_bpHalfX[i] : g_bpRadius[i];
        f32 ey = g_bpHalfY[i] > 0.0f ? g_bpHalfY[i] : g_bpRadius[i];
        f32 ez = g_bpHalfZ[i] > 0.0f ? g_bpHalfZ[i] : g_bpRadius[i];

        i32 qMinX = sh_floor(g_bpPosX[i] - ex) - 1;
        i32 qMaxX = sh_floor(g_bpPosX[i] + ex) + 1;
        i32 qMinY = sh_floor(g_bpPosY[i] - ey) - 1;
        i32 qMaxY = sh_floor(g_bpPosY[i] + ey) + 1;
        i32 qMinZ = sh_floor(g_bpPosZ[i] - ez) - 1;
        i32 qMaxZ = sh_floor(g_bpPosZ[i] + ez) + 1;

        // Clamp oversized query to centre ±1 — those bodies are caught by the
        // oversized pass below.
        i32 qspan = (qMaxX - qMinX + 1) * (qMaxY - qMinY + 1) * (qMaxZ - qMinZ + 1);
        if (qspan > SH_MAX_CELLS_PER_BODY)
        {
            i32 cx = sh_floor(g_bpPosX[i]);
            i32 cy = sh_floor(g_bpPosY[i]);
            i32 cz = sh_floor(g_bpPosZ[i]);
            qMinX = cx - 1; qMaxX = cx + 1;
            qMinY = cy - 1; qMaxY = cy + 1;
            qMinZ = cz - 1; qMaxZ = cz + 1;
        }

        for (i32 nx = qMinX; nx <= qMaxX; nx++)
        for (i32 ny = qMinY; ny <= qMaxY; ny++)
        for (i32 nz = qMinZ; nz <= qMaxZ; nz++)
        {
            u32 h   = sh_hash(nx, ny, nz);
            u32 raw = g_shTable[h];
            while (raw != SH_SENTINEL)
            {
                u32 j, nextRaw;
                if (raw >= MAX_PHYS_BODIES)
                {
                    u32 gi = raw - MAX_PHYS_BODIES;
                    j       = g_shGhostBody[gi];
                    nextRaw = g_shGhostNext[gi];
                }
                else
                {
                    j       = raw;
                    nextRaw = g_shNext[j];
                }
                TRY_EMIT_PAIR(i, j);
                raw = nextRaw;
            }
        }
    }

    // ── Oversized pass ───────────────────────────────────────────────────────────
    // Bodies too large for the ghost pool (floors, walls, large triggers) were not
    // inserted into the hash at all.  Pair each against every dynamic body.
    for (u32 k = 0; k < g_shOversizedCount; k++)
    {
        u32 j = g_shOversized[k];
        for (u32 i = 0; i < g_bodyCount; i++)
        {
            if (g_bpBodyType[i] == PHYS_BODY_STATIC) continue;
            TRY_EMIT_PAIR(i, j);
        }
    }

    #undef TRY_EMIT_PAIR

    // Clean up seen-pair set for next call
    for (u32 s = 0; s < seenCount; s++) seenPairs[seenSlots[s]] = 0xFFFFFFFFFFFFFFFFULL;

    return pairCount;
    #undef SEEN_SIZE
    #undef SEEN_MASK
}

//=====================================================================================================================
// CCD swept tests — used when a body has CCDEnabled

// Sweep sphere of radius r from p0 by displacement v against an AABB.
// Returns true + outT in [0,1] (fraction of v at first contact) + outward face normal.
static b8 sweptSphereVsBox(Vec3 p0, Vec3 v, f32 r,
                            Vec3 bc, Vec3 bh,
                            f32 *outT, Vec3 *outN)
{
    // Minkowski sum: expand box by sphere radius
    Vec3 eh = { bh.x + r, bh.y + r, bh.z + r };
    f32 tMin = 0.0f, tMax = 1.0f;
    Vec3 n = {0, 1, 0};
    f32 d, t1, t2, tmp, nAxis;

#define CCDSL(POS,VEL,C,H,NX,NY,NZ)                                        \
    d = (VEL);                                                               \
    if (fabsf(d) < 1e-9f) {                                                  \
        if ((POS) < (C)-(H) || (POS) > (C)+(H)) return false;               \
    } else {                                                                 \
        t1 = ((C)-(H)-(POS))/(d); t2 = ((C)+(H)-(POS))/(d);               \
        nAxis = -1.0f;                                                       \
        if (t1 > t2) { tmp=t1; t1=t2; t2=tmp; nAxis=1.0f; }               \
        if (t1 > tMin) { tMin=t1; n=(Vec3){(NX)*nAxis,(NY)*nAxis,(NZ)*nAxis}; } \
        if (t2 < tMax)   tMax=t2;                                           \
        if (tMin > tMax) return false;                                      \
    }

    CCDSL(p0.x, v.x, bc.x, eh.x, 1,0,0)
    CCDSL(p0.y, v.y, bc.y, eh.y, 0,1,0)
    CCDSL(p0.z, v.z, bc.z, eh.z, 0,0,1)
#undef CCDSL

    if (tMin < 0.0f || tMin > 1.0f) return false;
    *outT = tMin;
    *outN = n;  // outward face normal of target box (points away from box toward incoming sphere)
    return true;
}

// Sweep sphere of radius rA from p0 by displacement v against a stationary sphere of radius rB at center.
static b8 sweptSphereVsSphere(Vec3 p0, Vec3 v, f32 rA,
                               Vec3 center, f32 rB,
                               f32 *outT, Vec3 *outN)
{
    f32 sumR = rA + rB;
    Vec3 oc = v3Sub(p0, center);
    f32 a = v3Dot(v, v);
    if (a < 1e-12f) return false;
    f32 b = 2.0f * v3Dot(oc, v);
    f32 c = v3Dot(oc, oc) - sumR * sumR;
    f32 disc = b*b - 4.0f*a*c;
    if (disc < 0.0f) return false;
    f32 t = (-b - sqrtf(disc)) / (2.0f * a);
    if (t < 0.0f || t > 1.0f) return false;
    *outT = t;
    Vec3 hitPos = { p0.x + v.x*t, p0.y + v.y*t, p0.z + v.z*t };
    *outN = v3Norm(v3Sub(hitPos, center));  // outward from target sphere toward incoming sphere
    return true;
}

//=====================================================================================================================
// Narrowphase contact generation — sphere-sphere, sphere-box, box-box

static b8 contactSphereSphere(Vec3 pa, f32 ra, Vec3 pb, f32 rb, ContactManifold *m)
{
    f32 dx = pb.x - pa.x, dy = pb.y - pa.y, dz = pb.z - pa.z;
    f32 d2 = dx*dx + dy*dy + dz*dz;
    f32 sumR = ra + rb;
    if (d2 >= sumR * sumR) return false;

    // Exactly-coincident centres: bailing out here (the old behaviour) meant two
    // spheres spawned at the same point had NO contact generated and could never
    // push apart — they stayed fused forever, and float noise crossing the
    // epsilon made the contact flicker in and out. Emit an arbitrary but stable
    // separating normal instead so the solver can resolve it.
    if (d2 < 1e-12f)
    {
        m->pointCount = 1;
        m->points[0].normal = (Vec3){0.0f, 1.0f, 0.0f};
        m->points[0].depth  = sumR;
        m->points[0].point  = pa;
        return true;
    }

    f32 dist = sqrtf(d2), inv = 1.0f / dist;
    m->pointCount = 1;
    m->points[0].normal = (Vec3){dx*inv, dy*inv, dz*inv};
    m->points[0].depth  = sumR - dist;
    m->points[0].point  = (Vec3){pa.x + m->points[0].normal.x * ra,
                                  pa.y + m->points[0].normal.y * ra,
                                  pa.z + m->points[0].normal.z * ra};
    return true;
}

// All contact normals point from A to B. The impulse solver, position
// correction and separating-velocity check all depend on this convention.

static b8 contactSphereBox(Vec3 sp, f32 sr, Vec3 bp, Vec3 bh, ContactManifold *m)
{
    f32 cpx = clampf_local(sp.x, bp.x - bh.x, bp.x + bh.x);
    f32 cpy = clampf_local(sp.y, bp.y - bh.y, bp.y + bh.y);
    f32 cpz = clampf_local(sp.z, bp.z - bh.z, bp.z + bh.z);

    f32 dx = cpx - sp.x, dy = cpy - sp.y, dz = cpz - sp.z;
    f32 d2 = dx*dx + dy*dy + dz*dz;
    if (d2 >= sr * sr && d2 > 1e-12f) return false;

    m->pointCount = 1;
    ContactPoint *cp = &m->points[0];
    cp->point = (Vec3){cpx, cpy, cpz};

    if (d2 > 1e-12f)
    {
        f32 dist = sqrtf(d2);
        cp->normal = (Vec3){dx / dist, dy / dist, dz / dist};
        cp->depth  = sr - dist;
    }
    else
    {
        f32 ox = bh.x - fabsf(sp.x - bp.x);
        f32 oy = bh.y - fabsf(sp.y - bp.y);
        f32 oz = bh.z - fabsf(sp.z - bp.z);
        if (ox <= oy && ox <= oz)
        {
            cp->normal = (Vec3){sp.x > bp.x ? -1.0f : 1.0f, 0.0f, 0.0f};
            cp->depth  = ox + sr;
        }
        else if (oy <= oz)
        {
            cp->normal = (Vec3){0.0f, sp.y > bp.y ? -1.0f : 1.0f, 0.0f};
            cp->depth  = oy + sr;
        }
        else
        {
            cp->normal = (Vec3){0.0f, 0.0f, sp.z > bp.z ? -1.0f : 1.0f};
            cp->depth  = oz + sr;
        }
    }
    return true;
}

static b8 contactBoxBox(Vec3 pa, Vec3 ha, Vec3 pb, Vec3 hb, ContactManifold *m)
{
    f32 ox = ha.x + hb.x - fabsf(pa.x - pb.x);
    f32 oy = ha.y + hb.y - fabsf(pa.y - pb.y);
    f32 oz = ha.z + hb.z - fabsf(pa.z - pb.z);
    if (ox <= 0.0f || oy <= 0.0f || oz <= 0.0f) return false;

    m->pointCount = 1;
    ContactPoint *cp = &m->points[0];
    cp->point = (Vec3){(pa.x + pb.x) * 0.5f,
                        (pa.y + pb.y) * 0.5f,
                        (pa.z + pb.z) * 0.5f};

    if (ox <= oy && ox <= oz)
    {
        cp->normal = (Vec3){pa.x > pb.x ? -1.0f : 1.0f, 0.0f, 0.0f};
        cp->depth  = ox;
    }
    else if (oy <= oz)
    {
        cp->normal = (Vec3){0.0f, pa.y > pb.y ? -1.0f : 1.0f, 0.0f};
        cp->depth  = oy;
    }
    else
    {
        cp->normal = (Vec3){0.0f, 0.0f, pa.z > pb.z ? -1.0f : 1.0f};
        cp->depth  = oz;
    }
    return true;
}

//=====================================================================================================================
// World lifecycle

PhysicsWorld *physWorldCreate(Vec3 gravity, f32 timestep)
{
    PhysicsWorld *world = (PhysicsWorld *)dalloc(sizeof(PhysicsWorld), MEM_TAG_PHYSICS);
    if (!world)
    {
        ERROR("physWorldCreate: out of memory");
        return NULL;
    }
    memset(world, 0, sizeof(PhysicsWorld));
    world->gravity       = gravity;
    world->fixedTimestep = timestep;
    world->solverIterations = 8;
    world->substeps      = 1;

    // Initialize spatial hash table — dirty tracking only clears used buckets
    for (u32 i = 0; i < SH_TABLE_SIZE; i++) g_shTable[i] = SH_SENTINEL;
    g_shDirtyCount     = 0;
    g_shGhostCount     = 0;
    g_shOversizedCount = 0;

    if (!g_csInitialised)
    {
        memset(g_csPrev, 0xFF, sizeof(g_csPrev));
        memset(g_csCurr, 0xFF, sizeof(g_csCurr));
        g_csCurrCount  = 0;
        g_csInitialised = true;
    }

    return world;
}

void physWorldDestroy(PhysicsWorld *world)
{
    if (!world) return;

    // Reset static broadphase state so re-init starts clean
    g_bodyCount        = 0;
    g_lastStaleTransformCount = 0;
    g_shCellSize       = 0.0f;
    g_shInvCell        = 0.0f;
    g_shDirtyCount     = 0;
    g_shGhostCount     = 0;
    g_shOversizedCount = 0;
    memset(g_csPrev, 0xFF, sizeof(g_csPrev));
    memset(g_csCurr, 0xFF, sizeof(g_csCurr));
    g_csCurrCount  = 0;
    g_csInitialised = false;

    dfree(world, sizeof(PhysicsWorld), MEM_TAG_PHYSICS);
}

//=====================================================================================================================
// Step stages

// 1. Gravity + forces into velocity, then damping. Dynamic bodies only: static and
//    kinematic bodies are never moved by physics.
static void integrateVelocities(PhysicsWorld *world, f32 subDt)
{
    for (u32 slot = 0; slot < bodies->highWater; slot++)
    {
        if (!bodies->alive[slot]) continue;
        if (bodies->type[slot] != PHYS_BODY_DYNAMIC) continue;
        f32 invMass = bodies->invMass[slot];
        if (invMass == 0.0f) continue;

        Vec3 force = v3Add(bodies->force[slot], v3Scale(world->gravity, bodies->mass[slot]));
        Vec3 vel   = v3Add(bodies->velocity[slot], v3Scale(force, invMass * subDt));

        f32 dampFactor = 1.0f - bodies->damping[slot] * subDt;
        if (dampFactor < 0.0f) dampFactor = 0.0f;
        bodies->velocity[slot] = v3Scale(vel, dampFactor);
    }
}

// CCD path for one pair: sweep the fast body from its start-of-step position. On a
// hit it is snapped to the contact point with zero velocity and one manifold is
// added. Returns true when the pair was handled here (moving CCD body).
static b8 sweepCcdPair(PhysicsWorld *world, u32 p, f32 subDt)
{
    CollisionPair *pair = &world->pairs[p];
    b8  ccdIsA = g_bpCCD[pair->bpIdxA];
    u32 ccdBp  = ccdIsA ? pair->bpIdxA : pair->bpIdxB;
    u32 tgtBp  = ccdIsA ? pair->bpIdxB : pair->bpIdxA;
    u32 ccdSlot = g_bpSlot[ccdBp];

    Vec3 p0  = {g_bpPosX[ccdBp], g_bpPosY[ccdBp], g_bpPosZ[ccdBp]};
    Vec3 vel = {g_bpVelX[ccdBp], g_bpVelY[ccdBp], g_bpVelZ[ccdBp]};
    Vec3 sw  = {vel.x * subDt, vel.y * subDt, vel.z * subDt};
    f32  ccdR = bodies->radius[ccdSlot];
    if (bodies->shape[ccdSlot] == PSHAPE_BOX)
    {
        // The sweep is a sphere test; a box sweeps as its bounding sphere.
        Vec3 h = bodies->halfExtents[ccdSlot];
        ccdR = sqrtf(v3Dot(h, h));
    }

    // Only sweep if the body is actually moving
    if (sw.x*sw.x + sw.y*sw.y + sw.z*sw.z <= 1e-6f) return false;

    f32 t = 1.0f;
    Vec3 n = {0, 1, 0};
    b8 sweptHit = false;
    if (g_bpShape[tgtBp] == PSHAPE_BOX)
    {
        Vec3 bc = {g_bpPosX[tgtBp], g_bpPosY[tgtBp], g_bpPosZ[tgtBp]};
        Vec3 bh = {g_bpHalfX[tgtBp], g_bpHalfY[tgtBp], g_bpHalfZ[tgtBp]};
        sweptHit = sweptSphereVsBox(p0, sw, ccdR, bc, bh, &t, &n);
    }
    else
    {
        Vec3 tc = {g_bpPosX[tgtBp], g_bpPosY[tgtBp], g_bpPosZ[tgtBp]};
        sweptHit = sweptSphereVsSphere(p0, sw, ccdR, tc, g_bpRadius[tgtBp], &t, &n);
    }
    if (!sweptHit) return true;

    Vec3 hitPos = {p0.x + sw.x*t, p0.y + sw.y*t, p0.z + sw.z*t};

    // Snap the CCD body to the contact point and zero its velocity. hitPos is the
    // collider centre, so take the offset back off for the transform.
    u32 tslot = 0;
    if (bodyTransformSlot(ccdSlot, &tslot))
    {
        Vec3 pos = v3Sub(hitPos, bodies->offset[ccdSlot]);
        transforms->posX[tslot] = pos.x;
        transforms->posY[tslot] = pos.y;
        transforms->posZ[tslot] = pos.z;
    }
    bodies->velocity[ccdSlot] = v3Zero;

    ContactManifold *m = &world->manifolds[world->manifoldCount++];
    m->bodyA = p; m->bodyB = p;
    m->pointCount = 1;
    // Normal from A toward B per engine convention;
    // n is outward from target (B side) so negate when CCD is A
    m->points[0].normal = ccdIsA ? (Vec3){-n.x,-n.y,-n.z} : n;
    m->points[0].depth  = 0.0f;
    m->points[0].point  = hitPos;
    return true;
}

// 3. Narrowphase: one manifold per touching pair.
static void generateContacts(PhysicsWorld *world, f32 subDt)
{
    world->manifoldCount = 0;
    for (u32 p = 0; p < world->pairCount; p++)
    {
        if (world->manifoldCount >= MAX_PHYS_MANIFOLDS) break;

        CollisionPair *pair = &world->pairs[p];
        u32 a = pair->bpIdxA, b = pair->bpIdxB;

        if (g_bpCCD[a] || g_bpCCD[b])
        {
            if (sweepCcdPair(world, p, subDt)) continue;
        }

        u32  slotA  = g_bpSlot[a],  slotB  = g_bpSlot[b];
        u32  shapeA = g_bpShape[a], shapeB = g_bpShape[b];
        Vec3 posA   = {g_bpPosX[a], g_bpPosY[a], g_bpPosZ[a]};
        Vec3 posB   = {g_bpPosX[b], g_bpPosY[b], g_bpPosZ[b]};

        ContactManifold *m = &world->manifolds[world->manifoldCount];
        m->bodyA = p; m->bodyB = p;

        b8 hit = false;
        if (shapeA == PSHAPE_SPHERE && shapeB == PSHAPE_SPHERE)
        {
            hit = contactSphereSphere(posA, bodies->radius[slotA], posB, bodies->radius[slotB], m);
        }
        else if (shapeA == PSHAPE_SPHERE && shapeB == PSHAPE_BOX)
        {
            hit = contactSphereBox(posA, bodies->radius[slotA], posB, bodies->halfExtents[slotB], m);
        }
        else if (shapeA == PSHAPE_BOX && shapeB == PSHAPE_SPHERE)
        {
            hit = contactSphereBox(posB, bodies->radius[slotB], posA, bodies->halfExtents[slotA], m);
            // Flip normal so it points from A toward B
            if (hit && m->pointCount > 0)
            {
                m->points[0].normal.x = -m->points[0].normal.x;
                m->points[0].normal.y = -m->points[0].normal.y;
                m->points[0].normal.z = -m->points[0].normal.z;
            }
        }
        else // box vs box
        {
            hit = contactBoxBox(posA, bodies->halfExtents[slotA], posB, bodies->halfExtents[slotB], m);
        }

        if (hit) world->manifoldCount++;
    }
}

// SLOP: allowed resting penetration. Must be small relative to the
// smallest collider in the scene — at the old 5mm a 19mm pool ball
// was allowed to sink 26% of its radius, which reads as visible
// vertical wobble.
#define SLOP            0.0005f
// Fraction of remaining penetration removed per step. Full (1.0)
// correction teleports the body exactly to the slop boundary every
// frame, which combined with the post-correction position integrate
// launches it back out — the classic resting-jitter limit cycle.
#define BAUMGARTE       0.2f
// Below this approach speed restitution is forced to zero. A resting
// body gains |g|*dt (~0.16 m/s at 60Hz) every step purely from
// gravity; without this threshold that speed is reflected back as a
// bounce forever and the body never settles.
#define REST_VEL_THRESH 0.5f
// Coulomb friction coefficient. There is no angular velocity in the
// body store yet, so this is linear-only: it bleeds tangential
// velocity so struck balls decelerate and resting balls stop
// creeping. Not a substitute for real rolling friction.
#define FRICTION_MU     0.2f

// The two body store slots of a manifold, or false when the pair has a trigger or
// neither body can be pushed (both inverse masses 0).
static b8 solvablePair(PhysicsWorld *world, const ContactManifold *manifold, u32 *outA, u32 *outB)
{
    CollisionPair *pair = &world->pairs[manifold->bodyA];
    u32 slotA = g_bpSlot[pair->bpIdxA];
    u32 slotB = g_bpSlot[pair->bpIdxB];
    if (bodyIsTrigger(slotA) || bodyIsTrigger(slotB)) return false;
    if (bodies->invMass[slotA] + bodies->invMass[slotB] == 0.0f) return false;
    *outA = slotA;
    *outB = slotB;
    return true;
}

// 4. Sequential impulse solver (velocity). Trigger pairs skip it entirely.
static void solveVelocities(PhysicsWorld *world)
{
    // Reset accumulated impulses for this step's freshly built manifolds.
    for (u32 mi = 0; mi < world->manifoldCount; mi++)
        for (u32 ci = 0; ci < world->manifolds[mi].pointCount; ci++)
        {
            world->manifolds[mi].points[ci].normalImpulse  = 0.0f;
            world->manifolds[mi].points[ci].tangentImpulse = 0.0f;
        }

    for (u32 iter = 0; iter < world->solverIterations; iter++)
    {
        for (u32 mi = 0; mi < world->manifoldCount; mi++)
        {
            ContactManifold *manifold = &world->manifolds[mi];
            u32 sA = 0, sB = 0;
            if (!solvablePair(world, manifold, &sA, &sB)) continue;

            // invMass is already 0 for static, kinematic and mass-0 bodies.
            f32 imA = bodies->invMass[sA];
            f32 imB = bodies->invMass[sB];
            f32 totalInvMass = imA + imB;
            f32 eA = bodies->restitution[sA];
            f32 eB = bodies->restitution[sB];
            f32 e  = eA < eB ? eA : eB;
            Vec3 *vA = &bodies->velocity[sA];
            Vec3 *vB = &bodies->velocity[sB];

            for (u32 ci = 0; ci < manifold->pointCount; ci++)
            {
                ContactPoint *c = &manifold->points[ci];
                Vec3 n = c->normal;

                Vec3 rv  = v3Sub(*vB, *vA);
                f32  rvn = v3Dot(rv, n);

                // Drop restitution for slow approaches (resting contact),
                // otherwise gravity's per-step velocity is bounced back
                // every frame and the body never comes to rest.
                f32 eEff = (-rvn < REST_VEL_THRESH) ? 0.0f : e;

                // Accumulate + clamp so the total impulse at this contact
                // can never go negative (contacts push, never pull). This
                // is what lets the iterations actually converge; solving
                // for j directly each pass cannot undo another contact's
                // overshoot.
                f32 jn    = -(1.0f + eEff) * rvn / totalInvMass;
                f32 oldJn = c->normalImpulse;
                c->normalImpulse = fmaxf(oldJn + jn, 0.0f);
                jn = c->normalImpulse - oldJn;

                *vA = v3Sub(*vA, v3Scale(n, jn * imA));
                *vB = v3Add(*vB, v3Scale(n, jn * imB));

                // ── Coulomb friction along the tangent ──────────────
                // Recompute relative velocity after the normal impulse.
                rv = v3Sub(*vB, *vA);
                f32  rvnPost = v3Dot(rv, n);
                Vec3 tangent = v3Sub(rv, v3Scale(n, rvnPost));
                f32  tLen = sqrtf(v3Dot(tangent, tangent));
                if (tLen < 1e-6f) continue;
                tangent = v3Scale(tangent, 1.0f / tLen);

                f32 jt    = -v3Dot(rv, tangent) / totalInvMass;
                f32 maxJt = FRICTION_MU * c->normalImpulse;
                f32 oldJt = c->tangentImpulse;
                f32 newJt = oldJt + jt;
                if (newJt >  maxJt) newJt =  maxJt;
                if (newJt < -maxJt) newJt = -maxJt;
                c->tangentImpulse = newJt;
                jt = newJt - oldJt;

                *vA = v3Sub(*vA, v3Scale(tangent, jt * imA));
                *vB = v3Add(*vB, v3Scale(tangent, jt * imB));
            }
        }
    }
}

// 4b. Position correction (single pass, after velocity solve)
static void correctPositions(PhysicsWorld *world)
{
    for (u32 mi = 0; mi < world->manifoldCount; mi++)
    {
        ContactManifold *manifold = &world->manifolds[mi];
        u32 sA = 0, sB = 0;
        if (!solvablePair(world, manifold, &sA, &sB)) continue;
        u32 tA = 0, tB = 0;
        if (!bodyTransformSlot(sA, &tA) || !bodyTransformSlot(sB, &tB)) continue;

        f32 imA = bodies->invMass[sA];
        f32 imB = bodies->invMass[sB];
        f32 totalInvMass = imA + imB;

        for (u32 ci = 0; ci < manifold->pointCount; ci++)
        {
            ContactPoint *c = &manifold->points[ci];
            f32 corr = c->depth - SLOP;
            if (corr <= 0.0f) continue;

            // Scale by BAUMGARTE so penetration is removed
            // asymptotically over several frames instead of the body
            // being snapped exactly onto the slop boundary each step
            // (which then gets launched by the position integrate
            // that runs right after this pass).
            f32 corrMag = corr * BAUMGARTE / totalInvMass;
            moveBody(tA, v3Scale(c->normal, -corrMag * imA));
            moveBody(tB, v3Scale(c->normal,  corrMag * imB));
        }
    }
}

// 5. Velocity into position for dynamic bodies (static and kinematic ones must not
//    drift from leftover velocity), then clear every body's force.
static void integratePositions(f32 subDt)
{
    for (u32 slot = 0; slot < bodies->highWater; slot++)
    {
        if (!bodies->alive[slot]) continue;
        bodies->force[slot] = v3Zero;
        if (bodies->type[slot] != PHYS_BODY_DYNAMIC) continue;
        u32 t = 0;
        if (!bodyTransformSlot(slot, &t)) continue;
        moveBody(t, v3Scale(bodies->velocity[slot], subDt));
    }
}

// Fire one side of a contact event on its owner archetype, if it has the callback.
static void fireContact(u32 selfSlot, u32 otherSlot, b8 isTrigger, b8 isEnter,
                        Vec3 normal, Vec3 point, f32 depth)
{
    Archetype *arch = bodies->owner[selfSlot].arch;
    if (!arch) return;

    ContactCallback cb = NULL;
    if (isTrigger) cb = isEnter ? arch->cbs.onTriggerEnter : arch->cbs.onTriggerExit;
    else           cb = isEnter ? arch->cbs.onCollideEnter : arch->cbs.onCollideExit;
    if (!cb) return;

    ContactInfo info;
    info.self      = bodies->owner[selfSlot];
    info.other     = bodies->owner[otherSlot];
    info.selfBody  = bodyIDFromSlot(selfSlot);
    info.otherBody = bodyIDFromSlot(otherSlot);
    info.normal    = normal;
    info.point     = point;
    info.depth     = depth;
    cb(&info);
}

// 6. Collision / trigger callbacks on the owners' archetypes (enter / exit).
static void fireContactEvents(PhysicsWorld *world)
{
    // Build current frame contact key set from all manifolds.
    for (u32 mi = 0; mi < world->manifoldCount; mi++)
    {
        CollisionPair *pair = &world->pairs[world->manifolds[mi].bodyA];
        u32 slotA = g_bpSlot[pair->bpIdxA];
        u32 slotB = g_bpSlot[pair->bpIdxB];
        u64 pairKey = csPairKey(bodyIDFromSlot(slotA), bodyIDFromSlot(slotB));
        if (csInsert(g_csCurr, pairKey)) g_csCurrCount++;
    }

    // Fire Enter for new pairs.
    for (u32 mi = 0; mi < world->manifoldCount; mi++)
    {
        ContactManifold *manifold = &world->manifolds[mi];
        CollisionPair   *pair     = &world->pairs[manifold->bodyA];
        u32 slotA = g_bpSlot[pair->bpIdxA];
        u32 slotB = g_bpSlot[pair->bpIdxB];
        // A callback earlier in this loop may have despawned either one.
        if (!bodies->alive[slotA] || !bodies->alive[slotB]) continue;

        u64 pairKey = csPairKey(bodyIDFromSlot(slotA), bodyIDFromSlot(slotB));
        if (csContains(g_csPrev, pairKey)) continue;    // Stay — no per-frame event

        b8   isTrig = bodyIsTrigger(slotA) || bodyIsTrigger(slotB);
        Vec3 normal = {0, 1, 0};
        Vec3 point  = {0, 0, 0};
        f32  depth  = 0.0f;
        if (manifold->pointCount > 0)
        {
            normal = manifold->points[0].normal;
            point  = manifold->points[0].point;
            depth  = manifold->points[0].depth;
        }

        // B gets self/other swapped and the normal flipped.
        fireContact(slotA, slotB, isTrig, true, normal, point, depth);
        if (!bodies->alive[slotA] || !bodies->alive[slotB]) continue;
        fireContact(slotB, slotA, isTrig, true, v3Scale(normal, -1.0f), point, depth);
    }

    // Fire Exit for pairs that were active last step but not this step.
    for (u32 slot = 0; slot < CS_TABLE_SIZE; slot++)
    {
        u64 pairKey = g_csPrev[slot];
        if (pairKey == CS_SENTINEL) continue;
        if (csContains(g_csCurr, pairKey)) continue;  // still active

        BodyID idA;
        BodyID idB;
        idA.value = (u32)(pairKey >> 32);
        idB.value = (u32)(pairKey & 0xFFFFFFFFu);
        // A destroyed body (despawned entity) gets no exit event.
        if (!bodyIsValid(idA) || !bodyIsValid(idB)) continue;

        u32 slotA = bodyIndex(idA);
        u32 slotB = bodyIndex(idB);
        b8 isTrig = bodyIsTrigger(slotA) || bodyIsTrigger(slotB);
        fireContact(slotA, slotB, isTrig, false, (Vec3){0, 1, 0}, v3Zero, 0.0f);
        if (!bodyIsValid(idA) || !bodyIsValid(idB)) continue;
        fireContact(slotB, slotA, isTrig, false, (Vec3){0, 1, 0}, v3Zero, 0.0f);
    }
}

//=====================================================================================================================
// physWorldStep — fixed-timestep simulation tick

void physWorldStep(PhysicsWorld *world, f32 dt)
{
    if (!world) return;
    if (!bodies)
    {
        ERROR("physWorldStep: no body store (bodyStoreCreate was not called); nothing simulated");
        return;
    }
    world->accumulator += dt;

    // Spiral-of-death prevention: if accumulator falls too far behind (e.g. a
    // very slow frame), cap catchup to 5 substeps worth.  Without this, a single
    // slow frame causes 100+ substeps which makes the next frame even slower → hang.
    const f32 maxAccum = world->fixedTimestep * 5.0f;
    if (world->accumulator > maxAccum) world->accumulator = maxAccum;

    while (world->accumulator >= world->fixedTimestep)
    {
        for (u32 sub = 0; sub < world->substeps; sub++)
        {
            f32 subDt = world->fixedTimestep / (f32)world->substeps;

            integrateVelocities(world, subDt);

            buildBodyList(subDt);
            world->pairCount = broadphaseGetPairs(world->pairs, MAX_PHYS_PAIRS);
            if (world->physFrameCounter == 0 && sub == 0)
                INFO("physWorldStep: first step, %u bodies, %u pairs, cell size %.2f",
                     g_bodyCount, world->pairCount, g_shCellSize);

            generateContacts(world, subDt);
            solveVelocities(world);
            correctPositions(world);
            integratePositions(subDt);
            fireContactEvents(world);

            csSwapAndClear();

            // entityDespawn calls made by the callbacks above take effect here: every
            // callback of this substep has run, and the next substep builds its body list
            // and pairs from what is left.
            entityApplyDespawns();
        }
        world->accumulator -= world->fixedTimestep;
        world->physFrameCounter++;
    }

    // A frame shorter than one fixed step runs no substep. Despawns queued by game code
    // since the last call still happen once per frame.
    entityApplyDespawns();
}

//=====================================================================================================================
// World settings

void physWorldSetGravity(PhysicsWorld *world, Vec3 gravity)     { if (world) world->gravity = gravity; }
void physWorldSetIterations(PhysicsWorld *world, u32 i)         { if (world) world->solverIterations = i; }
void physWorldSetSubsteps(PhysicsWorld *world, u32 s)           { if (world && s > 0) world->substeps = s; }

//=====================================================================================================================
// Physics DLL loading

b8 loadPhysicsDLL(const c8 *dllPath, PhysicsDLL *out)
{
    if (!dllPath || !out) return false;
    memset(out, 0, sizeof(PhysicsDLL));
    if (!dllLoad(dllPath, &out->dll)) return false;

    GetPhysicsPluginFn getPlugin =
        (GetPhysicsPluginFn)dllSymbol(&out->dll, "druidGetPhysicsSystem");
    if (!getPlugin) { dllUnload(&out->dll); return false; }

    getPlugin(&out->plugin);
    if (!out->plugin.init || !out->plugin.step || !out->plugin.shutdown)
    {
        dllUnload(&out->dll); return false;
    }
    out->loaded = true;
    return true;
}

void unloadPhysicsDLL(PhysicsDLL *dll)
{
    if (!dll || !dll->loaded) return;
    dllUnload(&dll->dll);
    dll->loaded = false;
}

//=====================================================================================================================
// Global physics singleton

PhysicsWorld *physicsWorld = NULL;

PhysicsWorld *physInit(Vec3 gravity, f32 timestep)
{
    if (physicsWorld) physWorldDestroy(physicsWorld);
    physicsWorld = physWorldCreate(gravity, timestep);
    return physicsWorld;
}

void physShutdown(void)
{
    if (physicsWorld) { physWorldDestroy(physicsWorld); physicsWorld = NULL; }
    memArenaReset(MEM_ARENA_PHYSICS);
}

void physTick(f32 dt)
{
    if (physicsWorld) physWorldStep(physicsWorld, dt);
}
