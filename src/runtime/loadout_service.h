#pragma once

#include "core/zone_models.h"

#include <string>
#include <unordered_map>
#include <vector>

class CCSPlayerController;

namespace s2m_zones
{

class LoadoutService
{
public:
    void OnZoneLoadoutApplied(CCSPlayerController* player, const ZoneDefinition& loadoutZone);
    void OnLeftAllLoadoutZones(CCSPlayerController* player);
    void ClearSnapshot(int slot);
    void ClearAll();

    bool HasSnapshot(int slot) const { return m_snapshots.count(slot) > 0; }

private:
    struct SavedWeapon
    {
        std::string classname;
        int clip1 = -1;
        int reserve0 = -1;
    };

    struct PlayerLoadoutSnapshot
    {
        std::string sourceZoneId;
        bool restoreOnExit = true;
        int savedHealth = 100;
        int savedArmor = 0;
        bool savedHelmet = false;
        std::vector<SavedWeapon> weapons;
    };

    std::unordered_map<int, PlayerLoadoutSnapshot> m_snapshots;
};

} // namespace s2m_zones
