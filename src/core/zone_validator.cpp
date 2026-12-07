#include "zone_validator.h"
#include "zone_geometry.h"

#include <cmath>
#include <unordered_set>

namespace s2m_zones
{

namespace
{
bool HasZoneRef(const ZoneMapDocument& doc, const std::string& idOrName)
{
    for (const auto& z : doc.zones)
    {
        if (z.id == idOrName || z.name == idOrName)
            return true;
    }
    return false;
}

float ComputePolygonArea2D(const std::vector<Vec3>& pts)
{
    if (pts.size() < 3) return 0.0f;
    double area = 0.0;
    for (size_t i = 0; i < pts.size(); ++i)
    {
        const Vec3& a = pts[i];
        const Vec3& b = pts[(i + 1) % pts.size()];
        area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    return static_cast<float>(std::fabs(area) * 0.5);
}
} // namespace

std::vector<ValidationIssue> ZoneValidator::ValidateDocument(
    const ZoneMapDocument& doc,
    int maxBeamBudget)
{
    std::vector<ValidationIssue> issues;
    std::unordered_set<std::string> seenIds;
    std::vector<BeamSegment> segScratch;
    int estimatedBeams = 0;

    for (const auto& z : doc.zones)
    {
        if (z.id.empty() || !seenIds.insert(z.id).second)
        {
            issues.push_back({ValidationSeverity::Error, z.id, z.name, "duplicate_or_empty_id",
                              "Zone has empty or duplicate ID."});
        }

        // Degenerate geometry
        if (z.shape == ZoneShape::Polygon)
        {
            if (z.polygonPoints.size() < 3 || ComputePolygonArea2D(z.polygonPoints) < 1.0f)
            {
                issues.push_back({ValidationSeverity::Error, z.id, z.name, "degenerate_polygon",
                                  "Polygon zone needs >= 3 non-collinear vertices."});
            }
        }
        else if (z.shape == ZoneShape::Cylinder || z.shape == ZoneShape::Sphere)
        {
            if (z.radius < ZoneGeometry::MinSize)
            {
                issues.push_back({ValidationSeverity::Warning, z.id, z.name, "tiny_radius",
                                  "Zone radius is smaller than minimum size (16u)."});
            }
        }
        else
        {
            const Vec3 sz = ZoneGeometry::GetSize(z);
            if (sz.x < 1.0f || sz.y < 1.0f || sz.z < 1.0f)
            {
                issues.push_back({ValidationSeverity::Error, z.id, z.name, "degenerate_box",
                                  "Box zone has zero volume along one or more axes."});
            }
        }

        // Rule conflicts within zone
        if (z.godMode && (z.hazardDamagePerSecond > 0.0f || z.hazardSlayAfterSeconds > 0.0f))
        {
            issues.push_back({ValidationSeverity::Warning, z.id, z.name, "conflict_god_hazard",
                              "GodMode is enabled alongside Hazard DoT/Slay; GodMode overrides hazard."});
        }
        if (z.blockEntry && z.teleportEnabled)
        {
            issues.push_back({ValidationSeverity::Warning, z.id, z.name, "conflict_block_teleport",
                              "BlockEntry and Teleport are both active; entry may be pushed out before teleport."});
        }
        if (z.noShoot && z.infiniteAmmo)
        {
            issues.push_back({ValidationSeverity::Warning, z.id, z.name, "conflict_noshoot_infammo",
                              "NoShoot and InfiniteAmmo are both enabled."});
        }
        if (z.oneWayMode != OneWayMode::None && z.blockEntry)
        {
            issues.push_back({ValidationSeverity::Warning, z.id, z.name, "conflict_oneway_block",
                              "BlockEntry overrides OneWayMode for non-bypassed players."});
        }

        // Dangling zone references
        if (z.autoRespawnOnDeath && !z.respawnTargetZoneId.empty() && !HasZoneRef(doc, z.respawnTargetZoneId))
        {
            issues.push_back({ValidationSeverity::Error, z.id, z.name, "missing_respawn_target",
                              "RespawnTargetZoneId references a missing zone: " + z.respawnTargetZoneId});
        }
        if (z.queueEnabled && !z.queueDestinationZoneId.empty() && !HasZoneRef(doc, z.queueDestinationZoneId))
        {
            issues.push_back({ValidationSeverity::Error, z.id, z.name, "missing_queue_target",
                              "QueueDestinationZoneId references a missing zone: " + z.queueDestinationZoneId});
        }
        for (const auto& link : z.links)
        {
            if (link.targetZoneId.empty() || !HasZoneRef(doc, link.targetZoneId))
            {
                issues.push_back({ValidationSeverity::Error, z.id, z.name, "missing_link_target",
                                  "ZoneLink target references missing zone: " + link.targetZoneId});
            }
        }

        if (z.enabled && z.showBorder)
        {
            ZoneGeometry::BuildRenderSegments(z, z.borderStyle, segScratch);
            estimatedBeams += static_cast<int>(segScratch.size());
        }
    }

    if (maxBeamBudget > 0 && estimatedBeams > maxBeamBudget)
    {
        issues.push_back({ValidationSeverity::Warning, "", "Map", "beam_budget_exceeded",
                          "Estimated active border beams (" + std::to_string(estimatedBeams) +
                              ") exceed max_beam_budget (" + std::to_string(maxBeamBudget) + ")."});
    }

    return issues;
}

} // namespace s2m_zones
