#include "zone_renderer.h"
#include "core/zone_geometry.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModEntities.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/ISource2ModTransmit.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>

#include <algorithm>
#include <cmath>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{
bool NeedsTransformUpdate(const BeamSnapshot& prev, Vec3 start, Vec3 end)
{
    return Vec3::DistanceSq(prev.start, start) > 0.0025f ||
           Vec3::DistanceSq(prev.end, end) > 0.0025f;
}

bool NeedsStyleUpdate(const BeamSnapshot& prev, ColorRGBA color, float width)
{
    return prev.color != color || std::fabs(prev.width - width) > 0.01f;
}
} // namespace

int ZoneRenderer::TotalManagedBeams() const
{
    int count = static_cast<int>(m_beaconPool.beams.size() + m_ghostTrailPool.beams.size());
    for (const auto& [id, pool] : m_zonePools)
        count += static_cast<int>(pool.beams.size());
    for (const auto& [slot, pool] : m_previews)
        count += static_cast<int>(pool.beams.size());
    return count;
}

void ZoneRenderer::SetGhostTrail(const std::vector<Vec3>& points)
{
    m_ghostTrailPoints = points;
}

void ZoneRenderer::ClearGhostTrail()
{
    m_ghostTrailPoints.clear();
    if (!m_ghostTrailPool.beams.empty())
        DestroyPool(m_ghostTrailPool);
}

void ZoneRenderer::SetPathBeacon(int keyId, Vec3 target, float durationSeconds, float now, std::string colorHex)
{
    m_activeBeacons[keyId] = BeaconState{target, now + std::max(2.0f, durationSeconds), std::move(colorHex)};
}

void ZoneRenderer::ClearPathBeacon(int keyId)
{
    m_activeBeacons.erase(keyId);
}

void ZoneRenderer::Sync(
    const std::vector<const ZoneDefinition*>& zones,
    const ZoneLinkRuntime& linkRuntime,
    const std::unordered_set<int>& adminViewers,
    const std::unordered_set<std::string>& highlightedZones,
    const std::vector<CCSPlayerController*>& humanPlayers,
    const std::function<bool(const ZoneDefinition&)>& isBlockedFunc,
    float now)
{
    if (now < m_readyTime)
        return;

    std::unordered_set<std::string> wanted;
    wanted.reserve(zones.size());

    for (const ZoneDefinition* zone : zones)
    {
        if (!zone) continue;
        const bool effEnabled = linkRuntime.GetEffectiveEnabled(*zone);
        const bool visiblePublicly = effEnabled && zone->showBorder;
        const bool draw = visiblePublicly || !adminViewers.empty();
        if (!draw) continue;

        wanted.insert(zone->id);
        BeamPool& pool = m_zonePools[zone->id];
        const bool isHighlighted = highlightedZones.count(zone->id) > 0;
        const bool isBlockedNow = isBlockedFunc ? isBlockedFunc(*zone) : false;
        const ColorRGBA col = ResolveZoneColor(*zone, linkRuntime, isHighlighted, isBlockedNow, now);
        const float width = isHighlighted ? m_beamWidth * 2.0f : m_beamWidth;

        ZoneGeometry::BuildRenderSegments(*zone, zone->borderStyle, m_segScratch);
        // Admin-only hidden zones start non-transmitted so regular players never see a 1-frame flash
        SyncPool(pool, m_segScratch, col, width, visiblePublicly, true);
    }

    for (auto it = m_zonePools.begin(); it != m_zonePools.end();)
    {
        if (wanted.count(it->first) == 0)
        {
            DestroyPool(it->second);
            it = m_zonePools.erase(it);
        }
        else
        {
            ++it;
        }
    }

    SyncGhostTrail();
    SyncBeacons(humanPlayers, now);
    ApplyTransmit(zones, linkRuntime, adminViewers, humanPlayers);
}

void ZoneRenderer::DrawPreview(int slot, const std::vector<BeamSegment>& segments, ColorRGBA color, float widthScale)
{
    if (segments.empty())
    {
        ClearPreview(slot);
        return;
    }

    BeamPool& pool = m_previews[slot];
    SyncPool(pool, segments, color, m_beamWidth * widthScale, false, false);
    if (!g_pSource2ModTransmit) return;

    for (auto& h : pool.beams)
    {
        CBeam* b = h.Get();
        if (!b) continue;
        g_pSource2ModTransmit->SetVisibleToAll(b, false, 0);
        g_pSource2ModTransmit->SetVisible(b, CPlayerSlot(slot), true, 0);
    }
}

void ZoneRenderer::ClearPreview(int slot)
{
    auto it = m_previews.find(slot);
    if (it != m_previews.end())
    {
        DestroyPool(it->second);
        m_previews.erase(it);
    }
}

void ZoneRenderer::OnPlayerDisconnected(int slot)
{
    ClearPreview(slot);
    m_activeBeacons.erase(slot);
}

void ZoneRenderer::Forget(float now, float delaySeconds)
{
    if (g_pSource2ModTransmit)
    {
        auto unhookPool = [](BeamPool& pool) {
            for (auto& h : pool.beams)
            {
                if (CBeam* b = h.Get())
                    g_pSource2ModTransmit->UnhookEntity(b);
            }
        };
        for (auto& [id, pool] : m_zonePools) unhookPool(pool);
        for (auto& [slot, pool] : m_previews) unhookPool(pool);
        unhookPool(m_beaconPool);
        unhookPool(m_ghostTrailPool);
    }
    m_zonePools.clear();
    m_previews.clear();
    m_beaconPool.beams.clear();
    m_beaconPool.snapshots.clear();
    m_beaconPool.visibleSlotMask = 0;
    m_beaconPool.visibilityDirty = true;
    m_ghostTrailPool.beams.clear();
    m_ghostTrailPool.snapshots.clear();
    m_ghostTrailPool.visibleSlotMask = 0;
    m_ghostTrailPool.visibilityDirty = true;
    m_readyTime = now + delaySeconds;
}

void ZoneRenderer::DestroyAll()
{
    for (auto& [id, pool] : m_zonePools) DestroyPool(pool);
    m_zonePools.clear();
    for (auto& [slot, pool] : m_previews) DestroyPool(pool);
    m_previews.clear();
    DestroyPool(m_beaconPool);
    DestroyPool(m_ghostTrailPool);
    m_activeBeacons.clear();
    m_ghostTrailPoints.clear();
}

void ZoneRenderer::SyncGhostTrail()
{
    if (m_ghostTrailPoints.size() < 2)
    {
        if (!m_ghostTrailPool.beams.empty())
            DestroyPool(m_ghostTrailPool);
        return;
    }

    m_segScratch.clear();
    const size_t maxSegs = std::min<size_t>(m_ghostTrailPoints.size() - 1, 64);
    for (size_t i = 0; i < maxSegs; ++i)
        m_segScratch.push_back({m_ghostTrailPoints[i], m_ghostTrailPoints[i + 1]});
    SyncPool(m_ghostTrailPool, m_segScratch, ColorRGBA{56, 189, 248, 175}, 1.6f);
}

void ZoneRenderer::SyncBeacons(const std::vector<CCSPlayerController*>& humanPlayers, float now)
{
    if (m_activeBeacons.empty())
    {
        if (!m_beaconPool.beams.empty())
            DestroyPool(m_beaconPool);
        return;
    }

    m_segScratch.clear();
    ColorRGBA beamCol{0, 255, 255, 220};
    bool colSet = false;

    for (auto it = m_activeBeacons.begin(); it != m_activeBeacons.end();)
    {
        if (now >= it->second.expiresAt)
        {
            it = m_activeBeacons.erase(it);
            continue;
        }
        if (!colSet)
        {
            beamCol = ParseColorHex(it->second.colorHex, 230);
            colSet = true;
        }
        const Vec3 t = it->second.target;
        m_segScratch.push_back({t, {t.x, t.y, t.z + 220.0f}});

        for (CCSPlayerController* p : humanPlayers)
        {
            if (!p) continue;
            CCSPlayerPawn* pawn = p->GetPlayerPawn();
            if (!pawn || !pawn->IsAlive()) continue;
            if (it->first < 0 || p->GetSlot() == it->first)
            {
                const Vector pPos = pawn->GetAbsOrigin();
                m_segScratch.push_back({{pPos.x, pPos.y, pPos.z + 8.0f}, {t.x, t.y, t.z + 12.0f}});
                break;
            }
        }
        ++it;
    }

    SyncPool(m_beaconPool, m_segScratch, beamCol, 2.5f, true, true);
    if (g_pSource2ModTransmit && !m_beaconPool.beams.empty())
    {
        // If all active beacons target specific slots (keyId >= 0), restrict visibility to those slots
        bool anyGlobal = false;
        for (const auto& [keyId, _] : m_activeBeacons)
        {
            if (keyId < 0) { anyGlobal = true; break; }
        }
        if (!anyGlobal)
        {
            for (auto& h : m_beaconPool.beams)
            {
                CBeam* b = h.Get();
                if (!b) continue;
                g_pSource2ModTransmit->SetVisibleToAll(b, false, 0);
                for (const auto& [keyId, _] : m_activeBeacons)
                {
                    if (keyId >= 0 && keyId < 64)
                        g_pSource2ModTransmit->SetVisible(b, CPlayerSlot(keyId), true, 0);
                }
            }
        }
    }
}

void ZoneRenderer::ApplyTransmit(
    const std::vector<const ZoneDefinition*>& zones,
    const ZoneLinkRuntime& linkRuntime,
    const std::unordered_set<int>& adminViewers,
    const std::vector<CCSPlayerController*>& humanPlayers)
{
    if (!g_pSource2ModTransmit) return;

    for (const ZoneDefinition* zone : zones)
    {
        if (!zone) continue;
        auto pit = m_zonePools.find(zone->id);
        if (pit == m_zonePools.end() || pit->second.beams.empty()) continue;

        BeamPool& pool = pit->second;
        const bool effEnabled = linkRuntime.GetEffectiveEnabled(*zone);
        const Vec3 zc = ZoneGeometry::GetCenter(*zone);
        uint64_t nextMask = 0;

        for (CCSPlayerController* player : humanPlayers)
        {
            if (!player) continue;
            const int slot = player->GetSlot();
            if (slot < 0 || slot >= 64) continue;

            bool visible = adminViewers.count(slot) > 0;
            if (!visible && effEnabled && zone->showBorder)
            {
                CCSPlayerPawn* pawn = player->GetPlayerPawn();
                const bool hasPos = pawn && pawn->IsAlive();
                if (!hasPos)
                {
                    visible = (zone->proximityVisibleDistance <= 1.0f);
                }
                else
                {
                    const Vector pPos = pawn->GetAbsOrigin();
                    const float dx = pPos.x - zc.x, dy = pPos.y - zc.y, dz = pPos.z - zc.z;
                    const float dSq = dx * dx + dy * dy + dz * dz;
                    if (zone->proximityVisibleDistance > 1.0f)
                        visible = dSq <= (zone->proximityVisibleDistance * zone->proximityVisibleDistance);
                    else if (m_beamLodDistSq > 0.0f)
                        visible = dSq <= m_beamLodDistSq;
                    else
                        visible = true;
                }
            }

            if (visible)
                nextMask |= (1ULL << static_cast<uint32_t>(slot));
        }

        const uint64_t changed = pool.visibilityDirty ? ~0ULL : (nextMask ^ pool.visibleSlotMask);
        if (changed == 0)
            continue;

        for (CCSPlayerController* player : humanPlayers)
        {
            if (!player) continue;
            const int slot = player->GetSlot();
            if (slot < 0 || slot >= 64) continue;
            const uint64_t bit = (1ULL << static_cast<uint32_t>(slot));
            if ((changed & bit) == 0) continue;

            const bool visible = (nextMask & bit) != 0;
            const CPlayerSlot cSlot(slot);
            for (const auto& h : pool.beams)
            {
                if (CBeam* b = h.Get())
                    g_pSource2ModTransmit->SetVisible(b, cSlot, visible, 0);
            }
        }

        pool.visibleSlotMask = nextMask;
        pool.visibilityDirty = false;
    }
}

void ZoneRenderer::SyncPool(BeamPool& pool, const std::vector<BeamSegment>& segments, ColorRGBA color, float width, bool defaultVisible, bool enforceBudget)
{
    while (pool.beams.size() > segments.size())
    {
        if (CBeam* b = pool.beams.back().Get())
        {
            if (g_pSource2ModTransmit) g_pSource2ModTransmit->UnhookEntity(b);
            b->Remove();
        }
        pool.beams.pop_back();
        if (!pool.snapshots.empty()) pool.snapshots.pop_back();
    }

    int currentTotal = enforceBudget ? TotalManagedBeams() : 0;

    for (size_t i = 0; i < segments.size(); ++i)
    {
        const Vec3 start = segments[i].a;
        const Vec3 end = segments[i].b;
        if (i < pool.beams.size())
        {
            CBeam* b = pool.beams[i].Get();
            if (b)
            {
                const bool hasSnap = i < pool.snapshots.size();
                const BeamSnapshot prev = hasSnap ? pool.snapshots[i] : BeamSnapshot{};
                const bool updTransform = !hasSnap || NeedsTransformUpdate(prev, start, end);
                const bool updStyle = !hasSnap || NeedsStyleUpdate(prev, color, width);
                if (updTransform || updStyle)
                {
                    if (updTransform)
                    {
                        const Vector sPos(start.x, start.y, start.z);
                        b->Teleport(&sPos, nullptr, nullptr);
                        b->m_vecEndPos = Vector(end.x, end.y, end.z);
                    }
                    if (updStyle)
                        ApplyBeamStyle(b, color, width);

                    const BeamSnapshot nextSnap{start, end, color, width};
                    if (hasSnap) pool.snapshots[i] = nextSnap;
                    else pool.snapshots.push_back(nextSnap);
                }
                continue;
            }

            if (enforceBudget && m_maxBeamBudget > 0 && currentTotal >= m_maxBeamBudget)
                break;

            if (CBeam* rep = CreateBeam(start, end, color, width, defaultVisible))
            {
                pool.beams[i] = rep->GetHandle();
                pool.visibilityDirty = true;
                const BeamSnapshot snap{start, end, color, width};
                if (i < pool.snapshots.size()) pool.snapshots[i] = snap;
                else pool.snapshots.push_back(snap);
            }
        }
        else
        {
            if (enforceBudget && m_maxBeamBudget > 0 && currentTotal >= m_maxBeamBudget)
                break;

            if (CBeam* created = CreateBeam(start, end, color, width, defaultVisible))
            {
                pool.beams.push_back(created->GetHandle());
                pool.snapshots.push_back({start, end, color, width});
                pool.visibilityDirty = true;
                ++currentTotal;
            }
        }
    }
}

CBeam* ZoneRenderer::CreateBeam(Vec3 start, Vec3 end, ColorRGBA color, float width, bool defaultVisible)
{
    if (!g_pSource2ModEntities) return nullptr;
    CBeam* beam = CBeam::New("beam");
    if (!beam) return nullptr;
    beam->DispatchSpawn();
    beam->m_bTurnedOff = false;
    const Vector sPos(start.x, start.y, start.z);
    beam->Teleport(&sPos, nullptr, nullptr);
    beam->m_vecEndPos = Vector(end.x, end.y, end.z);
    ApplyBeamStyle(beam, color, width);
    if (g_pSource2ModTransmit)
        g_pSource2ModTransmit->HookEntity(beam, defaultVisible);
    return beam;
}

void ZoneRenderer::ApplyBeamStyle(CBeam* beam, ColorRGBA color, float width)
{
    beam->m_fWidth = width;
    beam->m_fEndWidth = width;
    beam->m_clrRender = Color(color.r, color.g, color.b, color.a);
}

void ZoneRenderer::DestroyPool(BeamPool& pool)
{
    for (auto& h : pool.beams)
    {
        if (CBeam* b = h.Get())
        {
            if (g_pSource2ModTransmit) g_pSource2ModTransmit->UnhookEntity(b);
            b->Remove();
        }
    }
    pool.beams.clear();
    pool.snapshots.clear();
}

ColorRGBA ZoneRenderer::ResolveZoneColor(
    const ZoneDefinition& zone,
    const ZoneLinkRuntime& linkRuntime,
    bool highlighted,
    bool isBlockedNow,
    float now)
{
    if (highlighted) return {255, 255, 255, 255};
    if (!linkRuntime.GetEffectiveEnabled(zone)) return {110, 110, 110, 150};

    if (zone.borderStyle == ZoneBorderStyle::Rainbow)
        return HsvToColor(std::fmod(now * 0.5f, 1.0f), 1.0f, 1.0f, 225);

    const ColorRGBA baseCol = isBlockedNow
        ? ColorRGBA{255, 60, 60, 230}
        : ParseColorHex(linkRuntime.GetEffectiveColor(zone), 220);

    if (zone.borderStyle == ZoneBorderStyle::Pulse)
    {
        const float pulse = 0.45f + 0.55f * (0.5f + 0.5f * std::sin(now * 5.0f));
        const uint8_t a = static_cast<uint8_t>(std::clamp(static_cast<int>(245.0f * pulse), 60, 255));
        return {baseCol.r, baseCol.g, baseCol.b, a};
    }
    return baseCol;
}

} // namespace s2m_zones
