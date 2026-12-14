#pragma once

#include "core/zone_links.h"
#include "core/zone_models.h"
#include "core/zone_types.h"

#include <ehandle.h>
#include <entityhandle.h>
#include <source2mod/sdk/schema/classes/CBeam.h>

#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class CCSPlayerController;

namespace s2m_zones
{

struct BeamSnapshot
{
    Vec3 start;
    Vec3 end;
    ColorRGBA color;
    float width = 1.5f;
};

class ZoneRenderer
{
public:
    void SetBeamParams(float width, float lodDistance, int maxBeamBudget = 512)
    {
        m_beamWidth = width;
        m_beamLodDistSq = lodDistance > 0.0f ? (lodDistance * lodDistance) : 0.0f;
        m_maxBeamBudget = maxBeamBudget > 0 ? maxBeamBudget : 512;
    }

    int TotalManagedBeams() const;

    void SetGhostTrail(const std::vector<Vec3>& points);
    void ClearGhostTrail();
    void SetPathBeacon(int keyId, Vec3 target, float durationSeconds, float now, std::string colorHex = "#00FFFF");
    void ClearPathBeacon(int keyId);

    void Sync(
        const std::vector<const ZoneDefinition*>& zones,
        const ZoneLinkRuntime& linkRuntime,
        const std::unordered_set<int>& adminViewers,
        const std::unordered_set<std::string>& highlightedZones,
        const std::vector<CCSPlayerController*>& humanPlayers,
        const std::function<bool(const ZoneDefinition&)>& isBlockedFunc,
        float now);

    void DrawPreview(int slot, const std::vector<BeamSegment>& segments, ColorRGBA color, float widthScale = 1.5f);
    void ClearPreview(int slot);

    void OnPlayerDisconnected(int slot);
    void Forget(float now, float delaySeconds = 0.5f);
    void DestroyAll();

private:
    struct BeamPool
    {
        std::vector<CHandle<CBeam>> beams;
        std::vector<BeamSnapshot> snapshots;
        uint64_t visibleSlotMask = 0;
        bool visibilityDirty = true;
    };

    struct BeaconState
    {
        Vec3 target;
        float expiresAt = 0.0f;
        std::string colorHex;
    };

    void SyncPool(BeamPool& pool, const std::vector<BeamSegment>& segments, ColorRGBA color, float width, bool defaultVisible = true, bool enforceBudget = true);
    void DestroyPool(BeamPool& pool);
    CBeam* CreateBeam(Vec3 start, Vec3 end, ColorRGBA color, float width, bool defaultVisible = true);
    static void ApplyBeamStyle(CBeam* beam, ColorRGBA color, float width);

    void SyncGhostTrail();
    void SyncBeacons(const std::vector<CCSPlayerController*>& humanPlayers, float now);
    void ApplyTransmit(
        const std::vector<const ZoneDefinition*>& zones,
        const ZoneLinkRuntime& linkRuntime,
        const std::unordered_set<int>& adminViewers,
        const std::vector<CCSPlayerController*>& humanPlayers);

    static ColorRGBA ResolveZoneColor(
        const ZoneDefinition& zone,
        const ZoneLinkRuntime& linkRuntime,
        bool highlighted,
        bool isBlockedNow,
        float now);

    std::unordered_map<std::string, BeamPool> m_zonePools;
    std::unordered_map<int, BeamPool> m_previews;
    BeamPool m_beaconPool;
    BeamPool m_ghostTrailPool;

    std::unordered_map<int, BeaconState> m_activeBeacons;
    std::vector<Vec3> m_ghostTrailPoints;
    std::vector<BeamSegment> m_segScratch;

    float m_beamWidth = 1.5f;
    float m_beamLodDistSq = 2600.0f * 2600.0f;
    int m_maxBeamBudget = 512;
    float m_readyTime = 0.0f;
};

} // namespace s2m_zones
