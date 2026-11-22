
#include "../../../include/druid.h"
#include <math.h>

//=====================================================================================================================
// Raycasting against the body store
//
// Both queries use rayVsBody, so a box is a box (and a sphere a sphere) for the
// nearest-hit query and the all-hits query alike.

// Ray against an axis-aligned box. tMax is the furthest distance still wanted.
static b8 rayVsBox(PhysRay ray, Vec3 center, Vec3 half, f32 tMax, f32 *outT, Vec3 *outNormal)
{
    f32  tmin = 0.0f;
    Vec3 n    = {0, 1, 0};
    f32  origin[3] = {ray.origin.x, ray.origin.y, ray.origin.z};
    f32  dir[3]    = {ray.direction.x, ray.direction.y, ray.direction.z};
    f32  c[3]      = {center.x, center.y, center.z};
    f32  h[3]      = {half.x, half.y, half.z};

    // One slab per axis: the ray is inside the box where it is inside all three.
    for (u32 axis = 0; axis < 3; axis++)
    {
        f32 bmin = c[axis] - h[axis];
        f32 bmax = c[axis] + h[axis];
        if (fabsf(dir[axis]) < 1e-8f)
        {
            if (origin[axis] < bmin || origin[axis] > bmax) return false;
            continue;
        }
        f32 invD  = 1.0f / dir[axis];
        f32 t1    = (bmin - origin[axis]) * invD;
        f32 t2    = (bmax - origin[axis]) * invD;
        f32 nSign = -1.0f;
        if (t1 > t2) { f32 tmp = t1; t1 = t2; t2 = tmp; nSign = 1.0f; }
        if (t1 > tmin)
        {
            tmin = t1;
            n = (Vec3){0, 0, 0};
            if (axis == 0) n.x = nSign;
            if (axis == 1) n.y = nSign;
            if (axis == 2) n.z = nSign;
        }
        if (t2 < tMax) tMax = t2;
        if (tmin > tMax) return false;
    }

    if (tmin <= 0.0f) return false;     // origin inside the box: not a hit in front
    *outT = tmin;
    *outNormal = n;
    return true;
}

// Ray against a sphere (direction is assumed normalised).
static b8 rayVsSphere(PhysRay ray, Vec3 center, f32 radius, f32 tMax, f32 *outT, Vec3 *outNormal)
{
    Vec3 oc = v3Sub(ray.origin, center);
    f32 bd = v3Dot(oc, ray.direction);
    f32 cc = v3Dot(oc, oc) - radius * radius;
    f32 disc = bd * bd - cc;
    if (disc < 0.0f) return false;

    f32 t = -bd - sqrtf(disc);
    if (t <= 0.0f || t > tMax) return false;
    *outT = t;
    *outNormal = v3Norm(v3Sub(v3Add(ray.origin, v3Scale(ray.direction, t)), center));
    return true;
}

// Ray against the live body in `slot`. Fills hit and returns true on a hit nearer than tMax.
static b8 rayVsBody(PhysRay ray, u32 slot, f32 tMax, PhysRayHit *hit)
{
    TransformID t = bodies->transform[slot];
    if (!transformIsValid(t)) return false;
    Vec3 center = v3Add(transformGetPosition(t), bodies->offset[slot]);

    f32  dist = 0.0f;
    Vec3 normal = {0, 1, 0};
    b8 isHit = false;
    if (bodies->shape[slot] == PSHAPE_BOX)
        isHit = rayVsBox(ray, center, bodies->halfExtents[slot], tMax, &dist, &normal);
    else
        isHit = rayVsSphere(ray, center, bodies->radius[slot], tMax, &dist, &normal);
    if (!isHit) return false;

    hit->hit      = true;
    hit->distance = dist;
    hit->point    = v3Add(ray.origin, v3Scale(ray.direction, dist));
    hit->normal   = normal;
    hit->body     = bodyIDFromSlot(slot);
    hit->owner    = bodies->owner[slot];
    return true;
}

PhysRayHit physRaycast(PhysRay ray)
{
    PhysRayHit hit = {0};
    hit.hit      = false;
    hit.distance = ray.maxDistance;
    hit.body     = BODY_INVALID;
    if (!bodies)
    {
        ERROR("physRaycast: no body store (bodyStoreCreate was not called)");
        return hit;
    }

    for (u32 slot = 0; slot < bodies->highWater; slot++)
    {
        if (!bodies->alive[slot]) continue;
        rayVsBody(ray, slot, hit.distance, &hit);   // only a nearer hit overwrites
    }
    return hit;
}

u32 physRaycastAll(PhysRay ray, PhysRayHit *hits, u32 maxHits)
{
    if (!hits || maxHits == 0) return 0;
    if (!bodies)
    {
        ERROR("physRaycastAll: no body store (bodyStoreCreate was not called)");
        return 0;
    }

    u32 hitCount = 0;
    for (u32 slot = 0; slot < bodies->highWater && hitCount < maxHits; slot++)
    {
        if (!bodies->alive[slot]) continue;
        if (rayVsBody(ray, slot, ray.maxDistance, &hits[hitCount])) hitCount++;
    }
    return hitCount;
}
