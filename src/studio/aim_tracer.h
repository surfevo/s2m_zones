#pragma once

#include "core/zone_models.h"
#include "core/zone_types.h"

#include <vector>

class CBaseEntity;
class CCSPlayerController;

namespace s2m_zones
{

class AimTracer
{
public:
    static float Snap(float v, float grid);
    static Vec3 SnapVec(Vec3 v, float grid);

    static Vec3 AnglesToForward(const Angles3& ang);
    static bool GetEyeRay(CCSPlayerController* player, Vec3& outOrigin, Vec3& outDir);

    static bool TryGetAimHit(
        CCSPlayerController* player,
        Vec3& outPos,
        Vec3& outNormal,
        CBaseEntity* ignoreExtra = nullptr,
        float maxDist = 4096.0f);

    static bool TryFloorSnap(
        Vec3 point,
        float maxDrop,
        Vec3& outSnapped,
        CBaseEntity* ignore = nullptr,
        Vec3 surfaceNormal = {0.0f, 0.0f, 1.0f});

    static bool HasPlayerClearance(Vec3 feetPos, CBaseEntity* ignore = nullptr);

    static bool FindLookedZone(
        CCSPlayerController* player,
        const std::vector<const ZoneDefinition*>& zones,
        const ZoneDefinition*& outZone,
        RayZoneHit& outHit,
        float maxDist = 4096.0f);
};

} // namespace s2m_zones
