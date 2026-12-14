#pragma once

#include "zone_models.h"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace s2m_zones
{

class SpatialZoneIndex
{
public:
    static constexpr float DefaultCellSize = 512.0f;

    explicit SpatialZoneIndex(float cellSize = DefaultCellSize);

    size_t IndexedZoneCount() const { return m_zoneCount; }
    size_t CellCount() const { return m_cells.size(); }

    void Rebuild(const std::vector<const ZoneDefinition*>& zones);
    void Query(Vec3 position, std::vector<const ZoneDefinition*>& results) const;

private:
    struct CellKey
    {
        int32_t x;
        int32_t y;
        bool operator==(const CellKey& o) const { return x == o.x && y == o.y; }
    };

    struct CellKeyHash
    {
        size_t operator()(const CellKey& k) const noexcept
        {
            return (static_cast<uint64_t>(static_cast<uint32_t>(k.x)) << 32) ^
                   static_cast<uint64_t>(static_cast<uint32_t>(k.y));
        }
    };

    int32_t CellCoord(float v) const;
    void AddToCell(CellKey key, const ZoneDefinition* zone);

    float m_cellSize = DefaultCellSize;
    std::unordered_map<CellKey, std::vector<const ZoneDefinition*>, CellKeyHash> m_cells;
    mutable std::unordered_set<const ZoneDefinition*> m_seenScratch;
    size_t m_zoneCount = 0;
};

} // namespace s2m_zones
