#include "aim_tracer.h"
#include "core/zone_geometry.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/ISource2ModTrace.h>
#include <source2mod/sdk/game/shared/tracefilter.h>
#include <source2mod/sdk/schema/classes/CBaseEntity.h>
#include <source2mod/sdk/schema/classes/CBaseModelEntity.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>

#include <cmath>
#include <limits>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{
constexpr float kDeg2Rad = 0.017453292519943295f;

Vector ToSdkVec(Vec3 v) { return Vector(v.x, v.y, v.z); }
Vec3 FromSdkVec(const Vector& v) { return Vec3{v.x, v.y, v.z}; }
} // namespace

float AimTracer::Snap(float v, float grid)
{
    if (grid <= 0.5f) return v;
    return std::round(v / grid) * grid;
}

Vec3 AimTracer::SnapVec(Vec3 v, float grid)
{
    return {Snap(v.x, grid), Snap(v.y, grid), Snap(v.z, grid)};
}

Vec3 AimTracer::AnglesToForward(const Angles3& ang)
{
    const float p = ang.pitch * kDeg2Rad;
    const float y = ang.yaw * kDeg2Rad;
    const float cp = std::cos(p);
    return Vec3{cp * std::cos(y), cp * std::sin(y), -std::sin(p)}.Normalized();
}

bool AimTracer::GetEyeRay(CCSPlayerController* player, Vec3& outOrigin, Vec3& outDir)
{
    if (!player) return false;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive()) return false;

    const Vector absOrigin = pawn->GetAbsOrigin();
    const Vector viewOffset = pawn->m_vecViewOffset().m_vecZ() != 0.0f
                                  ? Vector(pawn->m_vecViewOffset().m_vecX(),
                                           pawn->m_vecViewOffset().m_vecY(),
                                           pawn->m_vecViewOffset().m_vecZ())
                                  : Vector(0.0f, 0.0f, 64.0f);
    outOrigin = {absOrigin.x + viewOffset.x, absOrigin.y + viewOffset.y, absOrigin.z + viewOffset.z};

    const QAngle eyeAng = pawn->GetEyeAngles();
    outDir = AnglesToForward({eyeAng.x, eyeAng.y, eyeAng.z});
    return true;
}

bool AimTracer::TryGetAimHit(
    CCSPlayerController* player,
    Vec3& outPos,
    Vec3& outNormal,
    CBaseEntity* ignoreExtra,
    float maxDist)
{
    if (!g_pSource2ModTrace) return false;
    Vec3 origin, dir;
    if (!GetEyeRay(player, origin, dir)) return false;

    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    CTraceFilterSimple filter(pawn, MASK_SHOT);
    if (ignoreExtra)
        filter.SetPassEntity(1, ignoreExtra);

    Ray_t ray;
    ray.Init(ToSdkVec(origin), ToSdkVec(origin + dir * maxDist));
    const TraceResult tr = g_pSource2ModTrace->TraceShapeEx(
        ToSdkVec(origin), ToSdkVec(origin + dir * maxDist), &filter, &ray);

    if (tr.DidHit())
    {
        outPos = FromSdkVec(tr.HitPoint());
        outNormal = FromSdkVec(tr.Normal());
    }
    else
    {
        outPos = origin + dir * std::min(512.0f, maxDist);
        outNormal = {0.0f, 0.0f, 1.0f};
    }
    return true;
}

bool AimTracer::TryFloorSnap(Vec3 point, float maxDrop, Vec3& outSnapped, CBaseEntity* ignore)
{
    outSnapped = point;
    if (!g_pSource2ModTrace) return false;

    const Vec3 start{point.x, point.y, point.z + 8.0f};
    const Vec3 end{point.x, point.y, point.z - std::max(8.0f, maxDrop)};
    TraceOptions opts;
    opts.InteractsWith = MASK_PLAYERSOLID;
    const TraceResult tr = g_pSource2ModTrace->TraceEndShape(ToSdkVec(start), ToSdkVec(end), ignore, &opts);
    if (tr.DidHit() && !tr.IsAllSolid() && tr.Normal().z > 0.5f)
    {
        outSnapped = {point.x, point.y, tr.HitPoint().z};
        return true;
    }
    return false;
}

bool AimTracer::HasPlayerClearance(Vec3 feetPos, CBaseEntity* ignore)
{
    if (!g_pSource2ModTrace) return true;
    const Vector mins(-16.0f, -16.0f, 2.0f);
    const Vector maxs(16.0f, 16.0f, 70.0f);
    TraceOptions opts;
    opts.InteractsWith = MASK_PLAYERSOLID;
    const Vector p = ToSdkVec(feetPos);
    const TraceResult tr = g_pSource2ModTrace->TraceHullShape(p, p, mins, maxs, ignore, &opts);
    return !tr.DidHit() && !tr.IsAllSolid();
}

bool AimTracer::FindLookedZone(
    CCSPlayerController* player,
    const std::vector<const ZoneDefinition*>& zones,
    const ZoneDefinition*& outZone,
    RayZoneHit& outHit,
    float maxDist)
{
    outZone = nullptr;
    outHit = {};
    Vec3 origin, dir;
    if (!GetEyeRay(player, origin, dir)) return false;

    float bestDist = maxDist + 1.0f;
    for (const ZoneDefinition* z : zones)
    {
        if (!z) continue;
        RayZoneHit h;
        if (ZoneGeometry::RayIntersectZone(origin, dir, maxDist, *z, h) && h.distance < bestDist)
        {
            bestDist = h.distance;
            outHit = h;
            outZone = z;
        }
    }
    return outZone != nullptr;
}

} // namespace s2m_zones
