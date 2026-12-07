#include "spatial_index.h"
#include "zone_geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace s2m_zones
{

SpatialZoneIndex::SpatialZoneIndex(float cellSize)
    : m_cellSize(std::max(64.0f, cellSize))
{
}

int32_t SpatialZoneIndex::CellCoord(float v) const
{
    return static_cast<int32_t>(std::floor(v / m_cellSize));
}

void SpatialZoneIndex::AddToCell(CellKey key, const ZoneDefinition* zone)
{
    m_cells[key].push_back(zone);
}

void SpatialZoneIndex::Rebuild(const std::vector<const ZoneDefinition*>& zones)
{
    m_cells.clear();
    m_zoneCount = zones.size();

    for (const ZoneDefinition* zone : zones)
    {
        if (!zone) continue;
        ZoneDefinition tmp = *zone;
        ZoneGeometry::SyncEnvelope(tmp);
        const auto [mins, maxs] = ZoneGeometry::GetBoundingBox(tmp);
        const int32_t minX = CellCoord(mins.x - ZoneGeometry::PlayerHalfWidth);
        const int32_t maxX = CellCoord(maxs.x + ZoneGeometry::PlayerHalfWidth);
        const int32_t minY = CellCoord(mins.y - ZoneGeometry::PlayerHalfWidth);
        const int32_t maxY = CellCoord(maxs.y + ZoneGeometry::PlayerHalfWidth);

        if ((maxX - minX) > 48 || (maxY - minY) > 48)
        {
            constexpr int32_t kMin = std::numeric_limits<int32_t>::min();
            AddToCell({kMin, kMin}, zone);
            continue;
        }

        for (int32_t x = minX; x <= maxX; ++x)
        {
            for (int32_t y = minY; y <= maxY; ++y)
                AddToCell({x, y}, zone);
        }
    }
}

void SpatialZoneIndex::Query(Vec3 position, std::vector<const ZoneDefinition*>& results) const
{
    results.clear();
    if (m_zoneCount == 0) return;

    m_seenScratch.clear();
    const CellKey localKey{CellCoord(position.x), CellCoord(position.y)};
    if (auto it = m_cells.find(localKey); it != m_cells.end())
    {
        for (const ZoneDefinition* z : it->second)
        {
            if (m_seenScratch.insert(z->id).second)
                results.push_back(z);
        }
    }

    constexpr int32_t kMin = std::numeric_limits<int32_t>::min();
    if (auto it = m_cells.find({kMin, kMin}); it != m_cells.end())
    {
        for (const ZoneDefinition* z : it->second)
        {
            if (m_seenScratch.insert(z->id).second)
                results.push_back(z);
        }
    }
}

} // namespace s2m_zones
