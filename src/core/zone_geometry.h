#pragma once

#include "zone_models.h"

#include <utility>
#include <vector>

namespace s2m_zones
{

class ZoneGeometry
{
public:
    static constexpr float MinSize = 16.0f;
    static constexpr float PlayerHalfWidth = 12.0f;
    static constexpr float PlayerHeight = 64.0f;
    static constexpr float PlayerFloorPad = 8.0f;

    static std::pair<Vec3, Vec3> NormalizeBox(Vec3 a, Vec3 b);
    static std::pair<Vec3, Vec3> BoxFromCorners(Vec3 a, Vec3 b, float defaultHeight);
    static void ApplyBox(ZoneDefinition& zone, Vec3 mins, Vec3 maxs);
    static void SyncEnvelope(ZoneDefinition& zone);

    static std::pair<Vec3, Vec3> GetBoundingBox(const ZoneDefinition& zone);
    static Vec3 GetCenter(const ZoneDefinition& zone);
    static Vec3 GetSize(const ZoneDefinition& zone);

    static bool ContainsPoint(const ZoneDefinition& zone, Vec3 point);
    static bool ContainsPlayer(const ZoneDefinition& zone, Vec3 feet, float horizontalPad = PlayerHalfWidth);

    static Vec3 OutwardDirection(const ZoneDefinition& zone, Vec3 pos);
    static Vec3 GetPushOutTarget(const ZoneDefinition& zone, Vec3 pos, float margin = 22.0f);

    static void Offset(ZoneDefinition& zone, float dx, float dy, float dz);
    static void ResizeBox(ZoneDefinition& zone, float widthX, float lengthY, float heightZ);
    static void NudgeFace(ZoneDefinition& zone, Vec3 faceNormal, float amount);
    static void ShrinkTowards(ZoneDefinition& zone, float deltaSeconds);

    static ZoneDefinition MirrorZone(
        const ZoneDefinition& src,
        bool mirrorX,
        Vec3 pivot,
        std::string newId,
        std::string newName);

    static bool RayIntersectZone(
        Vec3 origin,
        Vec3 dir,
        float maxDist,
        const ZoneDefinition& zone,
        RayZoneHit& outHit);

    static void BuildRenderSegments(
        const ZoneDefinition& zone,
        ZoneBorderStyle style,
        std::vector<BeamSegment>& dest);

    static bool IsPointInPolygon2D(float x, float y, const std::vector<Vec3>& poly);
    static float DistancePointToSegmentSq(Vec3 p, Vec3 a, Vec3 b);
};

} // namespace s2m_zones
