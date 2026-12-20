#include "zone_engine.h"
#include "core/zone_geometry.h"

#include <const.h>
#include <game/shared/in_buttons.h>
#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModEntities.h>
#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModPermissions.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/ISource2ModSounds.h>
#include <source2mod/ISource2ModTransmit.h>
#include <source2mod/ISource2ModVoice.h>
#include <source2mod/sdk/schema/classes/CBaseEntity.h>
#include <source2mod/sdk/schema/classes/CBasePlayerWeapon.h>
#include <source2mod/sdk/schema/classes/CBodyComponent.h>
#include <source2mod/sdk/schema/classes/CCSGameRules.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_WeaponServices.h>
#include <source2mod/sdk/schema/classes/CGameSceneNode.h>
#include <source2mod/sdk/schema/classes/CPlayer_MovementServices.h>
#include <source2mod/sdk/schema/classes/CTeam.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{

constexpr int kMaxClients = 64;
constexpr int kTrueStealthTransmitChannel = 1;

float SafeCurTime()
{
    CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
    return gv ? gv->curtime : 0.0f;
}

bool ContainsICaseStr(std::string_view hay, std::string_view needle)
{
    if (needle.empty()) return true;
    auto toL = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
    std::string h(hay.size(), '\0'), n(needle.size(), '\0');
    std::transform(hay.begin(), hay.end(), h.begin(), toL);
    std::transform(needle.begin(), needle.end(), n.begin(), toL);
    return h.find(n) != std::string::npos;
}

std::string ReplaceAllStr(std::string s, std::string_view from, std::string_view to)
{
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos)
    {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::string SanitizePlayerNameForCommand(std::string_view raw)
{
    std::string out;
    out.reserve(std::min<size_t>(raw.size(), 64));
    for (unsigned char c : raw)
    {
        if (out.size() >= 64) break;
        if (c < 0x20 || c == 0x7F) continue;
        if (c == ';' || c == '"' || c == '\'' || c == '`' || c == '|' || c == '$' || c == '\\' || c == '\n' || c == '\r')
            continue;
        out.push_back(static_cast<char>(c));
    }
    // Trim any incomplete trailing UTF-8 sequence
    while (!out.empty())
    {
        const unsigned char last = static_cast<unsigned char>(out.back());
        if ((last & 0x80) == 0) break;
        if ((last & 0xC0) == 0xC0) { out.pop_back(); break; }
        // Verify start byte of this multi-byte char
        size_t i = out.size() - 1;
        while (i > 0 && (static_cast<unsigned char>(out[i]) & 0xC0) == 0x80) --i;
        const unsigned char lead = static_cast<unsigned char>(out[i]);
        size_t expected = 1;
        if ((lead & 0xE0) == 0xC0) expected = 2;
        else if ((lead & 0xF0) == 0xE0) expected = 3;
        else if ((lead & 0xF8) == 0xF0) expected = 4;
        if (out.size() - i < expected)
            out.resize(i);
        break;
    }
    return out.empty() ? "Player" : out;
}

} // namespace

void ZoneEngine::Initialize(
    ZoneStore* store,
    RuntimeNotifier notifier,
    ZoneApiCallbacks apiCallbacks)
{
    m_store = store;
    m_notifier = std::move(notifier);
    m_apiCallbacks = std::move(apiCallbacks);

    m_renderer.SetBeamParams(m_store->Config().beamWidth, m_store->Config().beamLodDistance, m_store->Config().maxBeamBudget);
    m_modes.Initialize(m_store, &m_push, &m_renderer, &m_linkRuntime, &m_notifier, &m_apiCallbacks);
    m_modes.SetMarkExemptTeleport([this](int slot) { MarkExemptTeleport(slot); });
    m_store->SetOnDocumentChanged([this]() { RebuildSpatialIndex(); });
}

void ZoneEngine::Load()
{
    m_push.Load();

    CombatHooks::Dependencies cdeps;
    cdeps.store = m_store;
    cdeps.loadout = &m_loadout;
    cdeps.modes = &m_modes;
    cdeps.getEffectiveRules = [this](int slot) -> const EffectiveZoneRules* {
        auto it = m_playerEffective.find(slot);
        return it != m_playerEffective.end() ? &it->second : nullptr;
    };
    cdeps.isSlotInZone = [this](int slot, const std::string& zId) {
        auto it = m_playerZones.find(slot);
        return it != m_playerZones.end() && it->second.count(zId) > 0;
    };
    cdeps.getSlotZones = [this](int slot) -> const std::unordered_set<std::string>* {
        auto it = m_playerZones.find(slot);
        return it != m_playerZones.end() ? &it->second : nullptr;
    };
    cdeps.incrementKillsInside = [this](const std::string& zId) {
        if (!m_store) return;
        if (const ZoneDefinition* z = m_store->FindZone(zId, false))
        {
            auto& rec = m_store->LiveDocumentMut().analytics[z->id];
            rec.zoneId = z->id;
            rec.zoneName = z->name;
            rec.killsInside += 1;
        }
    };
    cdeps.markExemptTeleport = [this](int slot) { m_exemptTeleportSlots.insert(slot); };
    cdeps.onRoundStateUpdate = [this](float rs, bool planted) {
        if (rs >= 0.0f) m_roundStartTime = rs;
        m_evalCtx.isBombPlanted = planted;
    };
    cdeps.onRoundStart = [this]() { OnRoundStart(); };
    m_combatHooks.Load(std::move(cdeps));

    if (g_pSource2ModHooks && m_hGameFrame == 0)
    {
        m_hGameFrame = g_pSource2ModHooks->Hook(
            HookPoint::GameFrame, HookTarget::All(),
            [this](GameFrameContext& ctx, bool post) { return OnGameFramePost(ctx, post); }, true);
    }

    RebuildSpatialIndex();
}

void ZoneEngine::Unload()
{
    if (g_pSource2ModHooks && m_hGameFrame != 0)
    {
        g_pSource2ModHooks->Unhook(m_hGameFrame);
        m_hGameFrame = 0;
    }
    m_combatHooks.Unload();
    m_push.Unload();
    m_loadout.ClearAll();
    m_modes.ResetAll();
    RestoreDynamicZoneOriginals();
    ClearAllRuntimeState();
    m_renderer.DestroyAll();
}

void ZoneEngine::OnMapLoaded(const std::string& mapName)
{
    RestoreDynamicZoneOriginals();
    ClearAllRuntimeState();
    m_combatHooks.ClearTrackedProjectiles();
    m_loadout.ClearAll();
    m_modes.ResetAll();
    m_linkRuntime.ResetAll();
    m_roundStartTime = SafeCurTime();
    m_renderer.Forget(m_roundStartTime, 0.6f);
    if (m_store)
    {
        m_store->LoadMap(mapName);
        m_renderer.SetBeamParams(m_store->Config().beamWidth, m_store->Config().beamLodDistance, m_store->Config().maxBeamBudget);
    }
    RebuildSpatialIndex();
    if (m_apiCallbacks.onMapLoaded) m_apiCallbacks.onMapLoaded(mapName);
}

void ZoneEngine::OnMapPreUnload()
{
    RestoreDynamicZoneOriginals();
    ClearAllRuntimeState();
    m_combatHooks.ClearTrackedProjectiles();
    m_loadout.ClearAll();
    m_renderer.DestroyAll();
}

void ZoneEngine::OnRoundStart()
{
    RestoreDynamicZoneOriginals();
    ClearAllRuntimeState();
    m_combatHooks.ClearTrackedProjectiles();
    m_loadout.ClearAll();
    m_modes.OnRoundStart();
    m_push.OnRoundStart();
    m_linkRuntime.ResetAll();
    m_roundStartTime = SafeCurTime();
    m_renderer.Forget(m_roundStartTime, 0.35f);
    RebuildSpatialIndex();
}

void ZoneEngine::OnPlayerDisconnected(int slot)
{
    m_playerZones.erase(slot);
    m_playerEffective.erase(slot);
    m_exemptTeleportSlots.erase(slot);
    m_healCarry.erase(slot);
    m_armorCarry.erase(slot);
    m_hazardCarry.erase(slot);
    m_lastRegenTime.erase(slot);
    m_lastBlockMsgTime.erase(slot);
    m_lastTeleportTime.erase(slot);
    m_lastJumpPadTime.erase(slot);
    m_lastStayCmdTime.erase(slot);
    m_lastScreenFadeTime.erase(slot);
    m_gravityModified.erase(slot);
    m_speedModified.erase(slot);
    m_noBlockModified.erase(slot);
    m_stealthModified.erase(slot);
    m_glowModified.erase(slot);
    m_scaleModified.erase(slot);
    m_voiceModified.erase(slot);
    ClearPlayerZoneOnlyVoice(slot);
    ClearPlayerStealthTransmit(slot, nullptr);

    auto eraseSlotPairs = [slot](auto& map) {
        for (auto it = map.begin(); it != map.end();)
        {
            if (it->first.slot == slot) it = map.erase(it);
            else ++it;
        }
    };
    eraseSlotPairs(m_zoneEnterTime);
    eraseSlotPairs(m_lastTriggerTime);
    eraseSlotPairs(m_roundTriggerCount);
    eraseSlotPairs(m_lastAntiCampWarn);
    eraseSlotPairs(m_antiCampAnchor);
    eraseSlotPairs(m_antiCampStillSince);

    m_push.OnPlayerDisconnected(slot);
    m_loadout.ClearSnapshot(slot);
    m_modes.OnPlayerDisconnected(slot);
    m_renderer.OnPlayerDisconnected(slot);
    if (m_notifier.hideZoneCard) m_notifier.hideZoneCard(slot);
    if (m_notifier.hideTimer) m_notifier.hideTimer(slot);
}

void ZoneEngine::RebuildSpatialIndex()
{
    if (!m_store) return;
    m_spatialIndex.Rebuild(m_store->GetAllLiveZones());
}

HookReturn<void> ZoneEngine::OnGameFramePost(GameFrameContext&, bool post)
{
    if (!post) return Action::Ignore;
    ProcessTick(SafeCurTime());
    return Action::Ignore;
}

void ZoneEngine::ProcessTick(float now)
{
    if (!m_store) return;

    const float delta = m_lastTickTime > 0.0f ? std::clamp(now - m_lastTickTime, 0.001f, 0.25f) : 0.016f;
    m_lastTickTime = now;

    if (m_studioTick) m_studioTick(now);

    if (m_store->PruneExpiredTransientZones(now))
        RebuildSpatialIndex();

    m_linkRuntime.TickExpiries(now);
    UpdateShrinkingAndMovingZones(now);

    // Gather connected players & eval context
    std::vector<CCSPlayerController*> validPlayers;
    std::vector<CCSPlayerController*> humanPlayers;
    validPlayers.reserve(32);
    humanPlayers.reserve(32);

    int aliveT = 0, aliveCT = 0;
    for (int i = 0; i < kMaxClients; ++i)
    {
        CCSPlayerController* p = CBasePlayerController::FromSlot(i);
        if (!p || !p->IsConnected()) continue;
        validPlayers.push_back(p);
        if (!p->IsBot()) humanPlayers.push_back(p);

        CCSPlayerPawn* pawn = p->GetPlayerPawn();
        if (pawn && pawn->IsAlive())
        {
            const int team = static_cast<int>(p->m_iTeamNum());
            if (team == 2) ++aliveT;
            else if (team == 3) ++aliveCT;
        }
    }

    CCSGameRules* rules = g_pSource2ModEntities ? g_pSource2ModEntities->GetGameRules() : nullptr;
    m_evalCtx.aliveT = aliveT;
    m_evalCtx.aliveCT = aliveCT;
    m_evalCtx.totalServerPlayers = static_cast<int>(validPlayers.size());
    m_evalCtx.roundElapsedSeconds = std::max(0.0f, now - m_roundStartTime);
    m_evalCtx.isWarmup = rules ? rules->m_bWarmupPeriod() : false;
    m_evalCtx.activePhaseId = m_store->LiveDocument().activePhaseId;

    const auto liveZones = m_store->GetAllLiveZones();

    // Pre-count occupancy for MaxPlayers capacity checks
    m_occupancyScratch.clear();
    for (const auto& [slot, set] : m_playerZones)
    {
        for (const auto& zId : set)
            m_occupancyScratch[zId] += 1;
    }

    bool anyZoneHasVoice = false;
    for (const ZoneDefinition* z : liveZones)
    {
        if (z && m_linkRuntime.GetEffectiveEnabled(*z) && z->voiceMode != ZoneVoiceMode::None)
        {
            anyZoneHasVoice = true;
            break;
        }
    }

    const int64_t utcNow = static_cast<int64_t>(std::time(nullptr));
    const auto& activeLayers = m_store->LiveDocument().activeLayers;

    for (CCSPlayerController* player : validPlayers)
    {
        const int slot = player->GetSlot();
        CCSPlayerPawn* pawn = player->GetPlayerPawn();

        if (!pawn || !pawn->IsAlive())
        {
            auto it = m_playerZones.find(slot);
            if (it != m_playerZones.end() && !it->second.empty())
            {
                const auto prevCopy = it->second;
                for (const auto& leftId : prevCopy)
                    OnPlayerLeftZone(player, leftId, now);
                it->second.clear();
            }
            m_playerEffective.erase(slot);
            m_loadout.ClearSnapshot(slot);
            ResetTransientPlayerModifiers(player, nullptr, slot);
            if (m_notifier.hideZoneCard) m_notifier.hideZoneCard(slot);
            if (m_notifier.hideTimer) m_notifier.hideTimer(slot);
            continue;
        }

        const Vector rawOrigin = pawn->GetAbsOrigin();
        const Vec3 pos{rawOrigin.x, rawOrigin.y, rawOrigin.z};

        auto& previousZones = m_playerZones[slot];
        std::unordered_set<std::string> currentZones;

        m_spatialIndex.Query(pos, m_queryScratch);
        m_activeMatchesScratch.clear();
        bool insideAnyBlocked = false;
        const bool exemptTeleport = m_exemptTeleportSlots.erase(slot) > 0;

        for (const ZoneDefinition* zone : m_queryScratch)
        {
            if (!zone) continue;
            const bool effEnabled = m_linkRuntime.GetEffectiveEnabled(*zone);
            if (!ConditionEngine::IsZoneActive(*zone, m_evalCtx, activeLayers, utcNow, effEnabled))
                continue;
            if (!MatchesTeam(player, *zone))
                continue;
            if (!MatchesPlayerFilter(player, pawn, *zone))
                continue;

            const bool wasInside = previousZones.count(zone->id) > 0;
            const bool isInsideNow = ZoneGeometry::ContainsPlayer(*zone, pos);
            const bool bypass = PlayerHasBypass(player, *zone);

            // One-Way Barrier check
            if (zone->oneWayMode != OneWayMode::None)
            {
                const auto decision = OneWayEvaluator::EvaluateOneWayTransition(
                    zone->oneWayMode, wasInside, isInsideNow, bypass, exemptTeleport);

                if (decision == OneWayDecision::BlockEntry)
                {
                    HandleBlockedEntry(player, *zone, pos, now, "oneway");
                    insideAnyBlocked = true;
                    continue;
                }
                if (decision == OneWayDecision::PullBackInside)
                {
                    if (auto safeInt = m_push.GetSafeInteriorPosition(slot, zone->id))
                    {
                        m_push.RequestPushOut(slot, *safeInt, Vec3{0.0f, 0.0f, 15.0f});
                        insideAnyBlocked = true;
                        currentZones.insert(zone->id);
                        m_activeMatchesScratch.push_back(zone);
                        continue;
                    }
                }
            }

            if (!isInsideNow)
                continue;

            if (!bypass && !zone->allowedPermissions.empty() && !HasAnyPermission(player, zone->allowedPermissions))
            {
                HandleBlockedEntry(player, *zone, pos, now, "permission");
                insideAnyBlocked = true;
                continue;
            }

            const bool effBlock = m_linkRuntime.GetEffectiveBlockEntry(*zone);
            if (!bypass && ConditionEngine::IsZoneBlockEntryActive(*zone, m_evalCtx, effBlock))
            {
                const bool isAntiRush = (zone->antiRushSeconds > 0.0f && !m_evalCtx.isWarmup &&
                                         m_evalCtx.roundElapsedSeconds < zone->antiRushSeconds);
                HandleBlockedEntry(player, *zone, pos, now, isAntiRush ? "antirush" : "blocked");
                insideAnyBlocked = true;
                continue;
            }

            if (!bypass && !wasInside && m_apiCallbacks.onEnterPre)
            {
                if (!m_apiCallbacks.onEnterPre(slot, player->GetSteamID(), zone->id, zone->name))
                {
                    HandleBlockedEntry(player, *zone, pos, now, "api");
                    insideAnyBlocked = true;
                    continue;
                }
            }

            if (!bypass && zone->maxPlayers > 0 && !wasInside)
            {
                const int curCount = m_occupancyScratch[zone->id];
                if (curCount >= zone->maxPlayers)
                {
                    if (zone->queueEnabled) EnqueuePlayer(zone->id, slot);
                    HandleBlockedEntry(player, *zone, pos, now, "capacity");
                    insideAnyBlocked = true;
                    continue;
                }
                m_occupancyScratch[zone->id] = curCount + 1;
            }

            if (zone->oneWayMode == OneWayMode::AllowEnterOnly)
                m_push.RecordSafeInteriorPosition(slot, zone->id, pos);

            currentZones.insert(zone->id);
            m_activeMatchesScratch.push_back(zone);
        }

        if (!insideAnyBlocked)
            m_push.RecordSafePosition(slot, pos);

        const EffectiveZoneRules effective = ZoneRuleResolver::Evaluate(m_activeMatchesScratch);
        m_playerEffective[slot] = effective;

        // Zone Loadout transitions (safe ID lookup, no raw ZoneDefinition* caching)
        if (!effective.loadoutZoneId.empty())
        {
            if (const ZoneDefinition* lz = m_store->FindZone(effective.loadoutZoneId, false))
                m_loadout.OnZoneLoadoutApplied(player, *lz);
        }
        else if (m_loadout.HasSnapshot(slot))
        {
            m_loadout.OnLeftAllLoadoutZones(player);
        }

        ProcessZoneTransitionsAndInstantActions(player, pawn, pos, previousZones, currentZones, m_activeMatchesScratch, now);
        ApplyContinuousEffectiveRules(player, pawn, slot, effective, now, delta);
        ApplyExtendedMovementRules(player, pawn, m_activeMatchesScratch);
        m_modes.ProcessPlayerExtendedTick(player, pos, m_activeMatchesScratch, now);

        previousZones = std::move(currentZones);

        // HUD Zone Card / Race timer update (non-bot)
        if (!player->IsBot())
        {
            if (auto raceElapsed = m_modes.RaceEngine().GetActiveElapsed(slot, now))
            {
                if (m_notifier.showTimer)
                {
                    char tBuf[32], sBuf[32];
                    std::snprintf(tBuf, sizeof(tBuf), "%.2fs", *raceElapsed);
                    std::snprintf(sBuf, sizeof(sBuf), "%.0f u/s", m_modes.GetPlayerPeakSpeed(slot));
                    m_notifier.showTimer(slot, "RACE", tBuf, sBuf);
                }
            }
            else if (m_notifier.hideTimer)
            {
                m_notifier.hideTimer(slot);
            }
        }
    }

    SyncTrueStealthTransmits(validPlayers);

    // Live mid-flight projectile interception via spatial index + condition engine
    m_combatHooks.SweepTrackedProjectiles([this, &activeLayers, utcNow](CBaseEntity* proj) -> bool {
        const Vector org = proj->GetAbsOrigin();
        const Vec3 pos{org.x, org.y, org.z};
        m_spatialIndex.Query(pos, m_queryScratch);
        for (const ZoneDefinition* z : m_queryScratch)
        {
            if (!z || !z->projectileBlocker) continue;
            const bool effEnabled = m_linkRuntime.GetEffectiveEnabled(*z);
            if (!ConditionEngine::IsZoneActive(*z, m_evalCtx, activeLayers, utcNow, effEnabled))
                continue;
            if (ZoneGeometry::ContainsPoint(*z, pos))
                return true;
        }
        return false;
    });

    if (now < m_lastSlowCleanTime || (now - m_lastSlowCleanTime) >= 0.35f)
    {
        m_lastSlowCleanTime = now;
        UpdateTeamScores();
        ProcessAntiRushCountdowns(liveZones, humanPlayers);
        m_modes.ProcessCaptureZones(validPlayers, m_playerZones, now, 0.35f);
        m_modes.ProcessYieldZones(validPlayers, m_playerZones, now);
        ProcessEntityCleaner(liveZones);
        SyncZoneEmitters(liveZones);
        m_modes.ProcessDuelQueue(now);
        if (anyZoneHasVoice || !m_voiceModified.empty() || !m_zoneOnlyVoiceListeners.empty())
            SyncZoneVoiceOverrides(validPlayers);
    }

    ++m_renderTickCounter;
    if ((m_renderTickCounter % 4) == 0)
    {
        const std::unordered_set<int> admins = m_getAdminViewers ? m_getAdminViewers() : std::unordered_set<int>{};
        const std::unordered_set<std::string> hl = m_getHighlightedZones ? m_getHighlightedZones() : std::unordered_set<std::string>{};
        m_renderer.Sync(
            liveZones,
            m_linkRuntime,
            admins,
            hl,
            humanPlayers,
            [this](const ZoneDefinition& z) {
                return ConditionEngine::IsZoneBlockEntryActive(z, m_evalCtx, m_linkRuntime.GetEffectiveBlockEntry(z));
            },
            now);
    }
}

void ZoneEngine::ProcessZoneTransitionsAndInstantActions(
    CCSPlayerController* player,
    CCSPlayerPawn* pawn,
    Vec3 pos,
    const std::unordered_set<std::string>& prevZones,
    const std::unordered_set<std::string>& curZones,
    const std::vector<const ZoneDefinition*>& activeMatches,
    float now)
{
    const int slot = player->GetSlot();

    for (const auto& leftId : prevZones)
    {
        if (curZones.count(leftId) == 0)
            OnPlayerLeftZone(player, leftId, now);
    }

    for (const ZoneDefinition* z : activeMatches)
    {
        if (!z || z->isExclusion) continue;

        if (prevZones.count(z->id) == 0)
            OnPlayerEnteredZone(player, pawn, *z, now);

        if (z->fallReset &&
            (m_lastTeleportTime.count(slot) == 0 || (now - m_lastTeleportTime[slot]) >= 0.5f))
        {
            m_lastTeleportTime[slot] = now;
            std::optional<Vec3> dest;
            Angles3 destAng{};
            if (z->teleportEnabled)
            {
                dest = z->teleportTarget;
                destAng = z->teleportAngles;
            }
            else if (!z->respawnTargetZoneId.empty() && m_store)
            {
                if (const ZoneDefinition* rz = m_store->FindZone(z->respawnTargetZoneId, false))
                {
                    const Vec3 c = ZoneGeometry::GetCenter(*rz);
                    const auto [mn, mx] = ZoneGeometry::GetBoundingBox(*rz);
                    dest = Vec3{c.x, c.y, mn.z + 12.0f};
                }
            }
            if (!dest.has_value())
                dest = m_push.GetLastSafePosition(slot);

            if (dest.has_value())
            {
                m_exemptTeleportSlots.insert(slot);
                const Vector target(dest->x, dest->y, dest->z);
                const QAngle ang(destAng.pitch, destAng.yaw, destAng.roll);
                const Vector zero(0, 0, 0);
                pawn->Teleport(&target, z->teleportEnabled ? &ang : nullptr, &zero);
                continue;
            }
        }

        if (z->teleportEnabled &&
            (m_lastTeleportTime.count(slot) == 0 || (now - m_lastTeleportTime[slot]) >= 0.6f))
        {
            m_lastTeleportTime[slot] = now;
            m_exemptTeleportSlots.insert(slot);
            const Vector target(z->teleportTarget.x, z->teleportTarget.y, z->teleportTarget.z);
            const QAngle ang(z->teleportAngles.pitch, z->teleportAngles.yaw, z->teleportAngles.roll);
            const Vector vel = z->preserveVelocity ? pawn->GetAbsVelocity() : Vector(0, 0, 0);
            pawn->Teleport(&target, &ang, &vel);
        }

        if (z->jumpPad &&
            (m_lastJumpPadTime.count(slot) == 0 || (now - m_lastJumpPadTime[slot]) >= 0.45f))
        {
            m_lastJumpPadTime[slot] = now;
            m_push.RequestVelocity(slot, z->jumpPadVelocity, false);
        }

        if (z->forceFieldKind != ZoneForceFieldKind::None && z->forceFieldStrength > 1.0f)
            ApplyForceField(slot, *z, pos);

        if (z->antiCampSeconds > 0.0f && !player->IsBot())
            EvaluateAntiCamp(player, pawn, *z, pos, now);

        if (!z->onStayCommands.empty() &&
            (m_lastStayCmdTime.count(slot) == 0 || (now - m_lastStayCmdTime[slot]) >= 1.0f))
        {
            m_lastStayCmdTime[slot] = now;
            ExecuteCommands(player, z->onStayCommands);
        }
    }
}

void ZoneEngine::OnPlayerEnteredZone(CCSPlayerController* player, CCSPlayerPawn* pawn, const ZoneDefinition& z, float now)
{
    const int slot = player->GetSlot();
    m_zoneEnterTime[{slot, z.id}] = now;

    if (m_store)
    {
        auto& rec = m_store->LiveDocumentMut().analytics[z.id];
        rec.zoneId = z.id;
        rec.zoneName = z.name;
        rec.totalEntries += 1;
    }

    if (z.messages && !player->IsBot())
    {
        if (m_notifier.showZoneCard)
        {
            const std::string label = z.calloutName.empty() ? z.name : z.calloutName;
            m_notifier.showZoneCard(slot, "ZONE", label, z.name, ParseColorHex(m_linkRuntime.GetEffectiveColor(z)));
        }
        if (m_store && m_store->Config().chatEnterExitMessages && m_notifier.sendChat)
        {
            const std::string msg = m_notifier.trFmt ? m_notifier.trFmt(slot, "chat.zone_enter", {z.name}) : ("Entered: " + z.name);
            m_notifier.sendChat(slot, msg);
        }
    }

    const bool allowTrigger = TryConsumeTriggerAllowance(slot, z, now);

    if (!z.screenFadeColorHex.empty() && z.screenFadeAlpha > 0 && !player->IsBot() && m_notifier.sendScreenFade)
        m_notifier.sendScreenFade(slot, ParseColorHex(z.screenFadeColorHex, z.screenFadeAlpha), 350, 400);

    if (allowTrigger && z.screenShakeAmplitude > 0.1f && !player->IsBot() && m_notifier.sendScreenShake)
        m_notifier.sendScreenShake(slot, z.screenShakeAmplitude, 12.0f, 1.2f);

    if (z.knifeOnly && !player->IsBot())
        player->ExecuteClientCommand("slot3");

    if (allowTrigger && !z.onEnterSound.empty()) PlayZoneSound(player, z.onEnterSound);
    if (!z.ambientSoundEvent.empty()) PlayZoneSound(player, z.ambientSoundEvent);

    if (allowTrigger && z.stripWeaponsOnEnter && pawn)
    {
        if (auto* ws = reinterpret_cast<CCSPlayer_WeaponServices*>(pawn->m_pWeaponServices()))
        {
            auto& vec = ws->m_hMyWeapons();
            std::vector<CBasePlayerWeapon*> toRemove;
            for (int i = 0; i < vec.Count(); ++i)
            {
                CBasePlayerWeapon* w = vec[i].Get();
                if (!w) continue;
                const char* cn = w->GetWeaponClassname();
                if (!cn) cn = w->GetClassname();
                const std::string_view sv = cn ? cn : "";
                if (ContainsICaseStr(sv, "knife") || ContainsICaseStr(sv, "bayonet") || sv == "weapon_c4")
                    continue;
                toRemove.push_back(w);
            }
            for (CBasePlayerWeapon* w : toRemove) ws->Destroy(w);
        }
    }

    if (!z.raceCourseId.empty() && z.raceRole != ZoneRaceRole::None)
        m_modes.HandleRaceTrigger(player, z, now);

    if (allowTrigger && !z.onEnterCommands.empty())
        ExecuteCommands(player, z.onEnterCommands);

    if (m_store && !z.links.empty())
        m_linkRuntime.Dispatch(ZoneLinkTrigger::OnEnter, z.id, m_store->LiveDocument().zones, now);

    if (m_apiCallbacks.onEntered)
        m_apiCallbacks.onEntered(slot, player->GetSteamID(), z.id, z.name);
}

void ZoneEngine::OnPlayerLeftZone(CCSPlayerController* player, const std::string& zoneId, float now)
{
    const int slot = player->GetSlot();
    const ZoneDefinition* z = m_store ? m_store->FindZone(zoneId, false) : nullptr;

    if (auto it = m_zoneEnterTime.find({slot, zoneId}); it != m_zoneEnterTime.end())
    {
        if (z && m_store)
        {
            auto& rec = m_store->LiveDocumentMut().analytics[z->id];
            rec.zoneId = z->id;
            rec.zoneName = z->name;
            rec.totalStaySeconds += std::max(0.0, static_cast<double>(now - it->second));
        }
        m_zoneEnterTime.erase(it);
    }

    m_antiCampAnchor.erase({slot, zoneId});
    m_antiCampStillSince.erase({slot, zoneId});
    m_lastAntiCampWarn.erase({slot, zoneId});
    m_push.ClearSafeInteriorPosition(slot, zoneId);

    if (!z) return;

    if (z->messages && !player->IsBot())
    {
        if (m_notifier.hideZoneCard) m_notifier.hideZoneCard(slot);
        if (m_store && m_store->Config().chatEnterExitMessages && m_notifier.sendChat)
        {
            const std::string msg = m_notifier.trFmt ? m_notifier.trFmt(slot, "chat.zone_exit", {z->name}) : ("Exited: " + z->name);
            m_notifier.sendChat(slot, msg);
        }
    }

    if (!z->onExitSound.empty()) PlayZoneSound(player, z->onExitSound);
    if (!z->onExitCommands.empty()) ExecuteCommands(player, z->onExitCommands);

    if (m_store && !z->links.empty())
        m_linkRuntime.Dispatch(ZoneLinkTrigger::OnExit, z->id, m_store->LiveDocument().zones, now);

    if (m_apiCallbacks.onExited)
        m_apiCallbacks.onExited(slot, player->GetSteamID(), z->id, z->name);

    if (z->maxPlayers > 0 && z->queueEnabled)
        TryPromoteFromQueue(*z);
}

void ZoneEngine::ApplyContinuousEffectiveRules(
    CCSPlayerController* player,
    CCSPlayerPawn* pawn,
    int slot,
    const EffectiveZoneRules& eff,
    float now,
    float delta)
{
    float dt = delta;
    if (auto it = m_lastRegenTime.find(slot); it != m_lastRegenTime.end())
        dt = std::clamp(now - it->second, 0.0f, 0.5f);
    m_lastRegenTime[slot] = now;

    if (eff.heal && pawn->m_iHealth() < eff.healMax)
    {
        const float total = eff.healPerSecond * dt + m_healCarry[slot];
        const int add = static_cast<int>(std::floor(total));
        m_healCarry[slot] = total - static_cast<float>(add);
        if (add > 0)
            player->SetHealth(std::min(eff.healMax, pawn->m_iHealth() + add));
    }

    if (eff.armor && pawn->m_ArmorValue() < eff.armorMax)
    {
        const float total = eff.armorPerSecond * dt + m_armorCarry[slot];
        const int add = static_cast<int>(std::floor(total));
        m_armorCarry[slot] = total - static_cast<float>(add);
        if (add > 0)
            player->SetArmor(std::min(eff.armorMax, pawn->m_ArmorValue() + add));
    }

    if (eff.hazardDamagePerSecond > 0.0f && !eff.godMode)
    {
        const float total = eff.hazardDamagePerSecond * dt + m_hazardCarry[slot];
        const int dmg = static_cast<int>(std::floor(total));
        m_hazardCarry[slot] = total - static_cast<float>(dmg);
        if (dmg > 0)
        {
            const int next = pawn->m_iHealth() - dmg;
            if (next <= 0) pawn->CommitSuicide(false, true);
            else player->SetHealth(next);
        }
    }

    if (eff.hazardSlayAfterSeconds > 0.0f && !eff.hazardSlayZoneId.empty() && !eff.godMode)
    {
        if (auto it = m_zoneEnterTime.find({slot, eff.hazardSlayZoneId});
            it != m_zoneEnterTime.end() && (now - it->second) >= eff.hazardSlayAfterSeconds)
        {
            pawn->CommitSuicide(false, true);
            return;
        }
    }

    // Gravity
    if (eff.hasGravity)
    {
        m_gravityModified.insert(slot);
        if (std::fabs(pawn->m_flGravityScale() - eff.gravityScale) > 0.01f)
        {
            pawn->m_flGravityScale = eff.gravityScale;
            pawn->m_flActualGravityScale = eff.gravityScale;
        }
    }
    else if (m_gravityModified.erase(slot) > 0 && std::fabs(pawn->m_flGravityScale() - 1.0f) > 0.01f)
    {
        pawn->m_flGravityScale = 1.0f;
        pawn->m_flActualGravityScale = 1.0f;
    }

    // Speed
    if (std::fabs(eff.speedScale - 1.0f) > 0.02f)
    {
        m_speedModified.insert(slot);
        const float clamped = std::clamp(eff.speedScale, 0.2f, 3.0f);
        if (std::fabs(pawn->m_flVelocityModifier() - clamped) > 0.02f)
            pawn->m_flVelocityModifier = clamped;
    }
    else if (m_speedModified.erase(slot) > 0 && std::fabs(pawn->m_flVelocityModifier() - 1.0f) > 0.02f)
    {
        pawn->m_flVelocityModifier = 1.0f;
    }

    // NoBlock
    if (eff.noBlock)
    {
        m_noBlockModified.insert(slot);
        if (pawn->GetCollisionGroup() != COLLISION_GROUP_DEBRIS)
        {
            pawn->SetCollisionGroup(COLLISION_GROUP_DEBRIS);
            pawn->CollisionRulesChanged();
        }
    }
    else if (m_noBlockModified.erase(slot) > 0)
    {
        if (pawn->GetCollisionGroup() != COLLISION_GROUP_PLAYER_MOVEMENT)
        {
            pawn->SetCollisionGroup(COLLISION_GROUP_PLAYER_MOVEMENT);
            pawn->CollisionRulesChanged();
        }
    }

    // Stealth alpha
    if (eff.stealthEnabled)
    {
        m_stealthModified.insert(slot);
        pawn->m_nRenderMode = eff.stealthAlpha < 255 ? kRenderTransAlpha : kRenderNormal;
        pawn->m_clrRender = Color(255, 255, 255, eff.stealthAlpha);
    }
    else if (m_stealthModified.erase(slot) > 0)
    {
        pawn->m_nRenderMode = kRenderNormal;
        pawn->m_clrRender = Color(255, 255, 255, 255);
    }

    // Glow
    if (eff.glowEnabled)
    {
        m_glowModified.insert(slot);
        pawn->m_Glow().m_bGlowing = true;
        pawn->m_Glow().m_iGlowType = 3;
        pawn->m_Glow().m_nGlowRange = 2000;
        const ColorRGBA gc = ParseColorHex(eff.glowColorHex, 255);
        pawn->m_Glow().m_glowColorOverride = Color(gc.r, gc.g, gc.b, 255);
    }
    else if (m_glowModified.erase(slot) > 0)
    {
        pawn->m_Glow().m_bGlowing = false;
    }

    // Scale
    if (std::fabs(eff.playerScale - 1.0f) > 0.02f)
    {
        m_scaleModified.insert(slot);
        if (auto* body = pawn->m_CBodyComponent(); body && body->m_pSceneNode())
        {
            const float clamped = std::clamp(eff.playerScale, 0.4f, 2.2f);
            if (std::fabs(body->m_pSceneNode()->m_flScale() - clamped) > 0.02f)
                body->m_pSceneNode()->m_flScale = clamped;
        }
    }
    else if (m_scaleModified.erase(slot) > 0)
    {
        if (auto* body = pawn->m_CBodyComponent(); body && body->m_pSceneNode())
            body->m_pSceneNode()->m_flScale = 1.0f;
    }

    // AntiFlash continuous safeguard
    if (eff.antiFlash && pawn->m_flFlashDuration() > 0.01f)
    {
        pawn->m_flFlashDuration = 0.0f;
        pawn->m_flFlashMaxAlpha = 0.0f;
    }

    // RadarHidden enforcement
    if (eff.radarHidden)
    {
        auto& spotted = pawn->m_entitySpottedState();
        spotted.m_bSpotted = false;
        if (uint32_t* mask = spotted.m_bSpottedByMask())
        {
            mask[0] = 0;
            mask[1] = 0;
        }
    }

    // NoPlant enforcement (prevent C4 plant prompt inside zone)
    if (eff.noPlant && pawn->m_bInBombZone())
    {
        pawn->m_bInBombZone = false;
    }

    // Continuous ScreenFade refresh (throttled to ~0.75s instead of spamming 16 consecutive ticks)
    const ZoneDefinition* primaryZone = (!eff.primaryZoneId.empty() && m_store)
        ? m_store->FindZone(eff.primaryZoneId, false)
        : nullptr;
    if (primaryZone && primaryZone->screenFadeAlpha > 0 &&
        !primaryZone->screenFadeColorHex.empty() && !player->IsBot() && m_notifier.sendScreenFade)
    {
        auto it = m_lastScreenFadeTime.find(slot);
        if (it == m_lastScreenFadeTime.end() || now < it->second || (now - it->second) >= 0.75f)
        {
            m_lastScreenFadeTime[slot] = now;
            m_notifier.sendScreenFade(slot, ParseColorHex(primaryZone->screenFadeColorHex, primaryZone->screenFadeAlpha), 400, 500);
        }
    }
}

void ZoneEngine::ApplyExtendedMovementRules(
    CCSPlayerController* player,
    CCSPlayerPawn* pawn,
    const std::vector<const ZoneDefinition*>& activeMatches)
{
    bool ice = false;
    bool autoBhop = false;
    float preSpeedCap = 0.0f;

    for (const ZoneDefinition* z : activeMatches)
    {
        if (!z || z->isExclusion) continue;
        if (z->iceFloor) ice = true;
        if (z->autoBhop) autoBhop = true;
        if (z->preSpeedCap > 50.0f && (preSpeedCap <= 0.0f || z->preSpeedCap < preSpeedCap))
            preSpeedCap = z->preSpeedCap;
    }

    if (!ice && !autoBhop && preSpeedCap <= 50.0f)
        return;

    const Vector vel = pawn->GetAbsVelocity();
    const float horizSpd = std::sqrt(vel.x * vel.x + vel.y * vel.y);
    const int slot = player->GetSlot();

    if (ice && horizSpd > 80.0f && horizSpd < 520.0f)
        m_push.RequestVelocity(slot, {vel.x * 1.035f, vel.y * 1.035f, vel.z}, false);

    if (autoBhop && pawn->m_pMovementServices())
    {
        const uint64_t* btns = pawn->m_pMovementServices()->m_nButtons().m_pButtonStates();
        if (btns && (btns[0] & IN_JUMP) != 0 && std::fabs(vel.z) < 12.0f)
            m_push.RequestVelocity(slot, {vel.x, vel.y, 275.0f}, false);
    }

    if (preSpeedCap > 50.0f && horizSpd > preSpeedCap)
    {
        const float s = preSpeedCap / horizSpd;
        m_push.RequestVelocity(slot, {vel.x * s, vel.y * s, vel.z}, false);
    }
}

void ZoneEngine::HandleBlockedEntry(CCSPlayerController* player, const ZoneDefinition& zone, Vec3 pos, float now, const std::string& reason)
{
    const int slot = player->GetSlot();
    const Vec3 dir = ZoneGeometry::OutwardDirection(zone, pos);
    const Vec3 safePos = m_push.ResolveSafeExitPoint(player, zone, pos);
    const Vec3 vel{dir.x * 280.0f, dir.y * 280.0f, 35.0f};
    m_push.RequestPushOut(slot, safePos, vel);

    if (m_store)
    {
        auto& rec = m_store->LiveDocumentMut().analytics[zone.id];
        rec.zoneId = zone.id;
        rec.zoneName = zone.name;
        rec.totalBlocks += 1;
    }

    if (m_apiCallbacks.onBlocked)
        m_apiCallbacks.onBlocked(slot, player->GetSteamID(), zone.id, zone.name, reason);

    if (!player->IsBot() && m_store && m_store->Config().chatEnterExitMessages && m_notifier.sendChat)
    {
        auto it = m_lastBlockMsgTime.find(slot);
        if (it == m_lastBlockMsgTime.end() || (now - it->second) >= 2.0f)
        {
            m_lastBlockMsgTime[slot] = now;
            const char* key = "chat.blocked_generic";
            if (reason == "permission") key = "chat.blocked_permission";
            else if (reason == "oneway") key = "chat.blocked_oneway";
            else if (reason == "capacity") key = zone.queueEnabled ? "chat.blocked_queued" : "chat.blocked_capacity";
            else if (reason == "antirush") key = "chat.blocked_antirush";

            std::string msg;
            if (reason == "antirush")
            {
                const int rem = std::max(1, static_cast<int>(std::ceil(zone.antiRushSeconds - m_evalCtx.roundElapsedSeconds)));
                msg = m_notifier.trFmt ? m_notifier.trFmt(slot, key, {zone.name, std::to_string(rem)})
                                       : (zone.name + " Anti-Rush (" + std::to_string(rem) + "s)");
            }
            else
            {
                msg = m_notifier.trFmt ? m_notifier.trFmt(slot, key, {zone.name}) : (zone.name + " blocked.");
            }
            m_notifier.sendChat(slot, msg);
        }
    }
}

void ZoneEngine::EnqueuePlayer(const std::string& zoneId, int slot)
{
    auto& q = m_zoneQueues[zoneId];
    if (std::find(q.begin(), q.end(), slot) == q.end())
        q.push_back(slot);
}

void ZoneEngine::TryPromoteFromQueue(const ZoneDefinition& zone)
{
    auto it = m_zoneQueues.find(zone.id);
    if (it == m_zoneQueues.end() || it->second.empty()) return;

    auto& q = it->second;
    while (!q.empty())
    {
        const int nextSlot = q.front();
        q.pop_front();
        CCSPlayerController* nextPlayer = CBasePlayerController::FromSlot(nextSlot);
        if (!nextPlayer || !nextPlayer->GetPlayerPawn() || !nextPlayer->GetPlayerPawn()->IsAlive())
            continue;

        const ZoneDefinition* dest = (!zone.queueDestinationZoneId.empty() && m_store)
                                         ? m_store->FindZone(zone.queueDestinationZoneId, false)
                                         : nullptr;
        const ZoneDefinition& tpZone = dest ? *dest : zone;
        const Vec3 c = ZoneGeometry::GetCenter(tpZone);
        const auto [mins, maxs] = ZoneGeometry::GetBoundingBox(tpZone);
        const Vector tpPos(c.x, c.y, mins.z + 12.0f);
        const Vector zero(0, 0, 0);
        m_exemptTeleportSlots.insert(nextSlot);
        nextPlayer->GetPlayerPawn()->Teleport(&tpPos, nullptr, &zero);

        if (m_notifier.sendChat)
        {
            const std::string msg = m_notifier.trFmt ? m_notifier.trFmt(nextSlot, "chat.queue_promoted", {zone.name}) : ("Promoted into " + zone.name);
            m_notifier.sendChat(nextSlot, msg);
        }
        return;
    }
}

void ZoneEngine::ApplyForceField(int slot, const ZoneDefinition& z, Vec3 pos)
{
    const float str = std::max(10.0f, z.forceFieldStrength);
    switch (z.forceFieldKind)
    {
        case ZoneForceFieldKind::Wind:
        case ZoneForceFieldKind::Conveyor:
        {
            Vec3 d = z.forceFieldDirection.Normalized();
            if (d.LengthSq() < 0.01f) d = {1.0f, 0.0f, 0.0f};
            m_push.RequestVelocity(slot, d * str, z.forceFieldKind == ZoneForceFieldKind::Wind);
            break;
        }
        case ZoneForceFieldKind::Vortex:
        case ZoneForceFieldKind::Repulsor:
        {
            const Vec3 c = ZoneGeometry::GetCenter(z);
            const float sign = z.forceFieldKind == ZoneForceFieldKind::Vortex ? 1.0f : -1.0f;
            const Vec3 diff = (c - pos) * sign;
            const float len = diff.Length();
            if (len < 1.0f) return;
            const Vec3 vel{(diff.x / len) * (str * 0.12f), (diff.y / len) * (str * 0.12f), (diff.z / len) * (str * 0.08f)};
            m_push.RequestVelocity(slot, vel, true);
            break;
        }
        default:
            break;
    }
}

void ZoneEngine::EvaluateAntiCamp(CCSPlayerController* player, CCSPlayerPawn* pawn, const ZoneDefinition& z, Vec3 pos, float now)
{
    const PairKey key{player->GetSlot(), z.id};
    auto ait = m_antiCampAnchor.find(key);
    if (ait == m_antiCampAnchor.end())
    {
        m_antiCampAnchor[key] = pos;
        m_antiCampStillSince[key] = now;
        return;
    }

    if (Vec3::DistanceSq(pos, ait->second) > 64.0f * 64.0f)
    {
        ait->second = pos;
        m_antiCampStillSince[key] = now;
        return;
    }

    const float campedFor = now - m_antiCampStillSince[key];
    if (campedFor < z.antiCampSeconds) return;

    auto wit = m_lastAntiCampWarn.find(key);
    if (wit != m_lastAntiCampWarn.end() && (now - wit->second) < 1.5f) return;
    m_lastAntiCampWarn[key] = now;

    const int slot = player->GetSlot();
    switch (z.antiCampAction)
    {
        case AntiCampAction::Warn:
            if (m_notifier.showToast)
            {
                const std::string msg = m_notifier.trFmt ? m_notifier.trFmt(slot, "chat.anticamp_warn", {z.name}) : (z.name + ": Stop camping!");
                m_notifier.showToast(slot, NotifyStyle::Warning, "Anti-Camp", msg, 1.8f);
            }
            break;
        case AntiCampAction::Damage:
        {
            const int next = pawn->m_iHealth() - 10;
            if (next <= 0) pawn->CommitSuicide(false, true);
            else player->SetHealth(next);
            if (m_notifier.sendChat)
                m_notifier.sendChat(slot, m_notifier.tr ? m_notifier.tr(slot, "chat.anticamp_damage") : "Anti-camp penalty (-10 HP)!");
            break;
        }
        case AntiCampAction::Slay:
            pawn->CommitSuicide(false, true);
            if (m_notifier.sendChat)
                m_notifier.sendChat(slot, m_notifier.tr ? m_notifier.tr(slot, "chat.anticamp_slay") : "Slain for camping!");
            break;
        case AntiCampAction::Push:
        {
            const Vec3 dir = ZoneGeometry::OutwardDirection(z, pos);
            const Vec3 safe = m_push.ResolveSafeExitPoint(player, z, pos);
            m_push.RequestPushOut(slot, safe, {dir.x * 320.0f, dir.y * 320.0f, 120.0f});
            break;
        }
    }
}

void ZoneEngine::RestoreDynamicZoneOriginals()
{
    if (!m_store || m_dynamicOriginals.empty())
    {
        m_dynamicOriginals.clear();
        m_moveBaseCenters.clear();
        return;
    }

    for (auto& z : m_store->LiveDocumentMut().zones)
    {
        auto it = m_dynamicOriginals.find(z.id);
        if (it == m_dynamicOriginals.end()) continue;
        z.mins = it->second.mins;
        z.maxs = it->second.maxs;
        z.center = it->second.center;
        z.radius = it->second.radius;
        z.height = it->second.height;
        z.polygonPoints = it->second.polygonPoints;
        ZoneGeometry::SyncEnvelope(z);
    }
    m_dynamicOriginals.clear();
    m_moveBaseCenters.clear();
}

void ZoneEngine::UpdateTeamScores()
{
    if (!g_pSource2ModEntities) return;
    int scoreT = 0, scoreCT = 0;
    CBaseEntity* ent = nullptr;
    while ((ent = g_pSource2ModEntities->FindEntityByClassname(ent, "cs_team_manager")) != nullptr)
    {
        auto* team = reinterpret_cast<CTeam*>(ent);
        const int tNum = static_cast<int>(team->m_iTeamNum());
        if (tNum == 2) scoreT = team->m_iScore();
        else if (tNum == 3) scoreCT = team->m_iScore();
    }
    m_evalCtx.scoreDiff = scoreT - scoreCT;
}

void ZoneEngine::ProcessAntiRushCountdowns(
    const std::vector<const ZoneDefinition*>& liveZones,
    const std::vector<CCSPlayerController*>& humanPlayers)
{
    if (m_evalCtx.isWarmup || humanPlayers.empty()) return;

    for (const ZoneDefinition* z : liveZones)
    {
        if (!z || z->antiRushSeconds <= 0.5f || !m_linkRuntime.GetEffectiveEnabled(*z))
            continue;

        const float rem = z->antiRushSeconds - m_evalCtx.roundElapsedSeconds;
        if (rem > 0.0f && rem <= 5.0f)
        {
            const int sec = static_cast<int>(std::ceil(rem));
            int& lastSec = m_lastAntiRushSecond[z->id];
            if (lastSec != sec)
            {
                lastSec = sec;
                if (m_notifier.showCountdown)
                {
                    const std::string txt = z->name + ": " + std::to_string(sec);
                    for (CCSPlayerController* p : humanPlayers)
                    {
                        if (p) m_notifier.showCountdown(p->GetSlot(), txt, 1.0f);
                    }
                }
            }
        }
        else if (rem <= 0.0f && m_antiRushUnlockedAnnounced.insert(z->id).second)
        {
            if (m_notifier.broadcastToast)
            {
                const std::string msg = m_notifier.trFmt
                    ? m_notifier.trFmt(-1, "chat.antirush_open", {z->name})
                    : ("Anti-Rush open: " + z->name);
                m_notifier.broadcastToast(NotifyStyle::Success, "Anti-Rush", msg, 3.0f);
            }
        }
    }
}

void ZoneEngine::UpdateShrinkingAndMovingZones(float now)
{
    if (!m_store || (now >= m_lastDynamicMoveTime && (now - m_lastDynamicMoveTime) < 0.1f))
        return;
    m_lastDynamicMoveTime = now;

    bool changed = false;
    for (auto& z : m_store->LiveDocumentMut().zones)
    {
        if (!m_linkRuntime.GetEffectiveEnabled(z)) continue;

        const bool willShrink = z.shrinkEnabled && z.shrinkSpeedPerSecond > 0.0f;
        const bool willMove = z.moveSpeed > 0.0f && z.moveTargetOffset.LengthSq() > 1e-4f;
        if (willShrink || willMove)
        {
            m_dynamicOriginals.try_emplace(z.id, DynamicZoneOriginal{
                z.mins, z.maxs, z.center, z.radius, z.height, z.polygonPoints
            });
        }

        if (willShrink)
        {
            ZoneGeometry::ShrinkTowards(z, 0.1f);
            changed = true;
        }

        if (willMove)
        {
            auto [it, inserted] = m_moveBaseCenters.try_emplace(z.id, ZoneGeometry::GetCenter(z));
            const Vec3 basePos = it->second;
            const float t = 0.5f + 0.5f * std::sin(now * (z.moveSpeed * 0.01f));
            const Vec3 desired = basePos + z.moveTargetOffset * t;
            const Vec3 cur = ZoneGeometry::GetCenter(z);
            ZoneGeometry::Offset(z, desired.x - cur.x, desired.y - cur.y, desired.z - cur.z);
            changed = true;
        }
    }

    if (changed) RebuildSpatialIndex();
}

void ZoneEngine::ProcessEntityCleaner(const std::vector<const ZoneDefinition*>& liveZones)
{
    bool any = false;
    for (const ZoneDefinition* z : liveZones)
    {
        if (z && m_linkRuntime.GetEffectiveEnabled(*z) && z->entityCleaner) { any = true; break; }
    }
    if (!any || !g_pSource2ModEntities) return;

    CBaseEntity* ent = nullptr;
    while ((ent = g_pSource2ModEntities->FindEntityByClassname(ent, "weapon_*")) != nullptr)
    {
        auto* weapon = reinterpret_cast<CBasePlayerWeapon*>(ent);
        if (weapon->m_hOwnerEntity().Get() != nullptr) continue;
        const char* cn = weapon->GetClassname();
        if (cn && std::string_view(cn) == "weapon_c4") continue;

        const Vector org = weapon->GetAbsOrigin();
        const Vec3 wPos{org.x, org.y, org.z};
        m_spatialIndex.Query(wPos, m_queryScratch);
        for (const ZoneDefinition* z : m_queryScratch)
        {
            if (z && m_linkRuntime.GetEffectiveEnabled(*z) && z->entityCleaner && ZoneGeometry::ContainsPoint(*z, wPos))
            {
                weapon->Remove();
                break;
            }
        }
    }
}

int ZoneEngine::CleanGroundWeapons()
{
    if (!g_pSource2ModEntities) return 0;
    int removed = 0;
    CBaseEntity* ent = nullptr;
    std::vector<CBaseEntity*> toRemove;
    while ((ent = g_pSource2ModEntities->FindEntityByClassname(ent, "weapon_*")) != nullptr)
    {
        if (ent->m_hOwnerEntity().Get() != nullptr) continue;
        const char* cn = ent->GetClassname();
        if (cn && std::string_view(cn) == "weapon_c4") continue;

        const Vector org = ent->GetAbsOrigin();
        const Vec3 wPos{org.x, org.y, org.z};
        m_spatialIndex.Query(wPos, m_queryScratch);
        for (const ZoneDefinition* z : m_queryScratch)
        {
            if (z && m_linkRuntime.GetEffectiveEnabled(*z) && z->entityCleaner && ZoneGeometry::ContainsPoint(*z, wPos))
            {
                toRemove.push_back(ent);
                break;
            }
        }
    }
    for (CBaseEntity* w : toRemove)
    {
        w->Remove();
        ++removed;
    }
    return removed;
}

void ZoneEngine::SyncZoneEmitters(const std::vector<const ZoneDefinition*>& liveZones)
{
    if (!g_pSource2ModEntities) return;

    std::unordered_set<std::string> wanted;
    for (const ZoneDefinition* z : liveZones)
    {
        if (!z || !m_linkRuntime.GetEffectiveEnabled(*z) || z->emitterParticle.empty())
            continue;
        wanted.insert(z->id);
        if (auto it = m_zoneEmitters.find(z->id); it != m_zoneEmitters.end() && it->second.Get() != nullptr)
            continue;

        const Vec3 center = ZoneGeometry::GetCenter(*z);
        const Vector org(center.x, center.y, center.z);
        const std::string eff = z->emitterParticle;
        CParticleSystem* p = CParticleSystem::New("info_particle_system", true, &org, nullptr, [&eff](CEntityKeyValues* kv) {
            kv->SetString("effect_name", eff.c_str());
            kv->SetBool("start_active", true);
        });
        if (p)
        {
            p->AcceptInput("Start", p, p);
            m_zoneEmitters[z->id] = p->GetHandle();
        }
    }

    for (auto it = m_zoneEmitters.begin(); it != m_zoneEmitters.end();)
    {
        if (wanted.count(it->first) == 0)
        {
            if (CParticleSystem* ent = it->second.Get())
            {
                ent->AcceptInput("Stop", ent, ent);
                ent->Remove();
            }
            it = m_zoneEmitters.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void ZoneEngine::SyncZoneVoiceOverrides(const std::vector<CCSPlayerController*>& players)
{
    if (!g_pSource2ModVoice) return;

    for (CCSPlayerController* listener : players)
    {
        if (!listener || listener->IsBot()) continue;
        const int lSlot = listener->GetSlot();
        const EffectiveZoneRules lEff = m_playerEffective.count(lSlot) ? m_playerEffective[lSlot] : EffectiveZoneRules{};

        if (lEff.voiceMode == ZoneVoiceMode::MuteAll)
        {
            m_voiceModified.insert(lSlot);
            g_pSource2ModVoice->SetVoiceFlags(CPlayerSlot(lSlot), Source2ModVoice_Muted);
        }
        else if (m_voiceModified.erase(lSlot) > 0)
        {
            g_pSource2ModVoice->SetVoiceFlags(CPlayerSlot(lSlot), Source2ModVoice_Normal);
        }

        if (lEff.voiceMode == ZoneVoiceMode::ZoneOnly && !lEff.primaryZoneId.empty())
        {
            m_zoneOnlyVoiceListeners.insert(lSlot);
            const std::string& myZoneId = lEff.primaryZoneId;
            for (CCSPlayerController* speaker : players)
            {
                if (!speaker || speaker->IsBot() || speaker->GetSlot() == lSlot) continue;
                const int sSlot = speaker->GetSlot();
                auto zit = m_playerZones.find(sSlot);
                const bool sameZone = (zit != m_playerZones.end() && zit->second.count(myZoneId) > 0);
                g_pSource2ModVoice->SetListenOverride(
                    CPlayerSlot(lSlot), CPlayerSlot(sSlot),
                    sameZone ? Source2ModListen::Default : Source2ModListen::Mute);
            }
        }
        else if (m_zoneOnlyVoiceListeners.count(lSlot) > 0)
        {
            ClearPlayerZoneOnlyVoice(lSlot);
        }
    }
}

void ZoneEngine::ClearPlayerZoneOnlyVoice(int slot)
{
    if (m_zoneOnlyVoiceListeners.erase(slot) == 0 || !g_pSource2ModVoice)
        return;
    for (int s = 0; s < kMaxClients; ++s)
    {
        if (s == slot) continue;
        if (CCSPlayerController* other = CBasePlayerController::FromSlot(s); other && !other->IsBot() && other->IsConnected())
        {
            g_pSource2ModVoice->SetListenOverride(CPlayerSlot(slot), CPlayerSlot(s), Source2ModListen::Default);
        }
    }
}

void ZoneEngine::ClearAllVoiceOverrides()
{
    if (!g_pSource2ModVoice)
    {
        m_voiceModified.clear();
        m_zoneOnlyVoiceListeners.clear();
        return;
    }
    for (int slot : m_voiceModified)
    {
        if (CCSPlayerController* p = CBasePlayerController::FromSlot(slot); p && !p->IsBot() && p->IsConnected())
            g_pSource2ModVoice->SetVoiceFlags(CPlayerSlot(slot), Source2ModVoice_Normal);
    }
    m_voiceModified.clear();

    std::vector<int> zoneListeners(m_zoneOnlyVoiceListeners.begin(), m_zoneOnlyVoiceListeners.end());
    for (int slot : zoneListeners)
        ClearPlayerZoneOnlyVoice(slot);
    m_zoneOnlyVoiceListeners.clear();
}

void ZoneEngine::ClearPlayerStealthTransmit(int slot, CCSPlayerController* ctrl)
{
    if (auto wit = m_stealthHookedWeapons.find(slot); wit != m_stealthHookedWeapons.end())
    {
        if (g_pSource2ModTransmit)
        {
            if (CBaseEntity* wep = wit->second.Get())
            {
                g_pSource2ModTransmit->SetVisibleToAll(wep, true, kTrueStealthTransmitChannel);
                g_pSource2ModTransmit->UnhookEntity(wep);
            }
        }
        m_stealthHookedWeapons.erase(wit);
    }

    if (m_stealthHookedControllers.erase(slot) > 0 && g_pSource2ModTransmit)
    {
        CCSPlayerController* target = ctrl ? ctrl : CBasePlayerController::FromSlot(slot);
        if (target)
            g_pSource2ModTransmit->SetVisibleToAll(target, true, kTrueStealthTransmitChannel);
    }
}

void ZoneEngine::SyncTrueStealthTransmits(const std::vector<CCSPlayerController*>& players)
{
    if (!g_pSource2ModTransmit) return;

    for (CCSPlayerController* target : players)
    {
        if (!target) continue;
        const int tSlot = target->GetSlot();
        CCSPlayerPawn* pawn = target->GetPlayerPawn();
        const bool alive = pawn && pawn->IsAlive();
        const bool stealth = alive && m_playerEffective.count(tSlot) && m_playerEffective[tSlot].trueStealth;

        if (stealth)
        {
            pawn->m_entitySpottedState().m_bSpotted = false;

            if (m_stealthHookedControllers.insert(tSlot).second)
            {
                if (!g_pSource2ModTransmit->IsEntityHooked(target))
                    g_pSource2ModTransmit->HookEntity(target, true);
            }

            CBaseEntity* activeWep = nullptr;
            if (auto* ws = reinterpret_cast<CCSPlayer_WeaponServices*>(pawn->m_pWeaponServices()))
                activeWep = ws->m_hActiveWeapon().Get();

            if (auto wit = m_stealthHookedWeapons.find(tSlot); wit != m_stealthHookedWeapons.end())
            {
                CBaseEntity* prevWep = wit->second.Get();
                if (prevWep && prevWep != activeWep)
                {
                    g_pSource2ModTransmit->SetVisibleToAll(prevWep, true, kTrueStealthTransmitChannel);
                    g_pSource2ModTransmit->UnhookEntity(prevWep);
                    m_stealthHookedWeapons.erase(wit);
                }
                else if (!prevWep)
                {
                    m_stealthHookedWeapons.erase(wit);
                }
            }

            if (activeWep)
            {
                if (!g_pSource2ModTransmit->IsEntityHooked(activeWep))
                    g_pSource2ModTransmit->HookEntity(activeWep, true);
                g_pSource2ModTransmit->SetOwner(activeWep, target);
                m_stealthHookedWeapons[tSlot] = activeWep->GetHandle();
            }

            const int tTeam = static_cast<int>(target->m_iTeamNum());
            for (CCSPlayerController* obs : players)
            {
                if (!obs || obs->IsBot() || obs->GetSlot() == tSlot) continue;
                const int obsTeam = static_cast<int>(obs->m_iTeamNum());
                const bool isEnemy = (tTeam == 2 && obsTeam == 3) || (tTeam == 3 && obsTeam == 2);
                g_pSource2ModTransmit->SetVisible(target, CPlayerSlot(obs->GetSlot()), !isEnemy, kTrueStealthTransmitChannel);
            }
        }
        else if (m_stealthHookedControllers.count(tSlot) > 0 || m_stealthHookedWeapons.count(tSlot) > 0)
        {
            ClearPlayerStealthTransmit(tSlot, target);
        }
    }
}

void ZoneEngine::ClearAllStealthTransmits()
{
    std::vector<int> slots;
    slots.reserve(m_stealthHookedControllers.size() + m_stealthHookedWeapons.size());
    for (int s : m_stealthHookedControllers) slots.push_back(s);
    for (const auto& [s, _] : m_stealthHookedWeapons) slots.push_back(s);
    for (int slot : slots)
        ClearPlayerStealthTransmit(slot, nullptr);
    m_stealthHookedControllers.clear();
    m_stealthHookedWeapons.clear();
}

void ZoneEngine::ResetTransientPlayerModifiers(CCSPlayerController* player, CCSPlayerPawn* pawn, int slot)
{
    m_gravityModified.erase(slot);
    m_speedModified.erase(slot);
    m_noBlockModified.erase(slot);
    m_stealthModified.erase(slot);
    m_glowModified.erase(slot);
    m_scaleModified.erase(slot);
    if (pawn && pawn->IsAlive())
    {
        pawn->SetCollisionGroup(COLLISION_GROUP_PLAYER_MOVEMENT);
        pawn->CollisionRulesChanged();
        pawn->m_nRenderMode = kRenderNormal;
        pawn->m_clrRender = Color(255, 255, 255, 255);
        pawn->m_Glow().m_bGlowing = false;
        if (auto* body = pawn->m_CBodyComponent(); body && body->m_pSceneNode())
            body->m_pSceneNode()->m_flScale = 1.0f;
    }
    if (m_voiceModified.erase(slot) > 0 && g_pSource2ModVoice && player)
        g_pSource2ModVoice->SetVoiceFlags(CPlayerSlot(slot), Source2ModVoice_Normal);
    ClearPlayerZoneOnlyVoice(slot);
    ClearPlayerStealthTransmit(slot, player);
}

void ZoneEngine::ClearAllRuntimeState()
{
    // Restore live player modifiers before clearing tracking sets (safe on Unload / hot reload)
    for (int slot = 0; slot < kMaxClients; ++slot)
    {
        const bool anyMod =
            m_gravityModified.count(slot) > 0 || m_speedModified.count(slot) > 0 ||
            m_noBlockModified.count(slot) > 0 || m_stealthModified.count(slot) > 0 ||
            m_glowModified.count(slot) > 0 || m_scaleModified.count(slot) > 0;
        if (!anyMod) continue;

        if (CCSPlayerController* p = CBasePlayerController::FromSlot(slot); p && p->IsConnected())
        {
            if (CCSPlayerPawn* pawn = p->GetPlayerPawn(); pawn && pawn->IsAlive())
            {
                if (m_gravityModified.count(slot)) { pawn->m_flGravityScale = 1.0f; pawn->m_flActualGravityScale = 1.0f; }
                if (m_speedModified.count(slot)) { pawn->m_flVelocityModifier = 1.0f; }
                if (m_noBlockModified.count(slot)) { pawn->SetCollisionGroup(COLLISION_GROUP_PLAYER_MOVEMENT); pawn->CollisionRulesChanged(); }
                if (m_stealthModified.count(slot)) { pawn->m_nRenderMode = kRenderNormal; pawn->m_clrRender = Color(255, 255, 255, 255); }
                if (m_glowModified.count(slot)) { pawn->m_Glow().m_bGlowing = false; }
                if (m_scaleModified.count(slot))
                {
                    if (auto* body = pawn->m_CBodyComponent(); body && body->m_pSceneNode())
                        body->m_pSceneNode()->m_flScale = 1.0f;
                }
            }
        }
    }

    ClearAllStealthTransmits();
    ClearAllVoiceOverrides();
    m_playerZones.clear();
    m_playerEffective.clear();
    m_exemptTeleportSlots.clear();
    m_healCarry.clear();
    m_armorCarry.clear();
    m_hazardCarry.clear();
    m_lastRegenTime.clear();
    m_lastBlockMsgTime.clear();
    m_lastTeleportTime.clear();
    m_lastJumpPadTime.clear();
    m_lastStayCmdTime.clear();
    m_lastScreenFadeTime.clear();
    m_zoneEnterTime.clear();
    m_lastTriggerTime.clear();
    m_roundTriggerCount.clear();
    m_lastAntiRushSecond.clear();
    m_antiRushUnlockedAnnounced.clear();
    m_lastAntiCampWarn.clear();
    m_antiCampAnchor.clear();
    m_antiCampStillSince.clear();
    m_zoneQueues.clear();
    m_moveBaseCenters.clear();
    m_gravityModified.clear();
    m_speedModified.clear();
    m_noBlockModified.clear();
    m_stealthModified.clear();
    m_glowModified.clear();
    m_scaleModified.clear();
    m_voiceModified.clear();

    for (auto& [id, h] : m_zoneEmitters)
    {
        if (CParticleSystem* ent = h.Get())
        {
            ent->AcceptInput("Stop", ent, ent);
            ent->Remove();
        }
    }
    m_zoneEmitters.clear();
}

void ZoneEngine::ExecuteCommands(CCSPlayerController* player, const std::vector<std::string>& commands)
{
    if (!player) return;
    const std::string pName = SanitizePlayerNameForCommand(player->GetPlayerName() ? player->GetPlayerName() : "Player");
    const std::string slotStr = std::to_string(player->GetSlot());
    const std::string steamStr = std::to_string(player->GetSteamID());

    for (const auto& raw : commands)
    {
        if (raw.empty()) continue;
        std::string cmd = ReplaceAllStr(raw, "{PLAYER}", pName);
        cmd = ReplaceAllStr(cmd, "{SLOT}", slotStr);
        cmd = ReplaceAllStr(cmd, "{STEAMID}", steamStr);

        if (cmd.rfind("server:", 0) == 0 || cmd.rfind("SERVER:", 0) == 0)
        {
            std::string srvCmd = cmd.substr(7);
            while (!srvCmd.empty() && srvCmd.front() == ' ') srvCmd.erase(srvCmd.begin());
            if (g_pSource2ModAPI && g_pSource2ModAPI->GetEngineServer())
                g_pSource2ModAPI->GetEngineServer()->ServerCommand(srvCmd.c_str());
        }
        else
        {
            player->ExecuteClientCommand(cmd.c_str());
        }
    }
}

void ZoneEngine::PlayZoneSound(CCSPlayerController* player, const std::string& soundEvent)
{
    if (!player || player->IsBot() || soundEvent.empty() || !g_pSource2ModSounds)
        return;

    ISource2ModSound* snd = ISource2ModSound::New(soundEvent.c_str());
    if (!snd) return;
    snd->AddRecipient(player->GetPlayerSlot());
    snd->Emit();
    delete snd;
}

bool ZoneEngine::HasAnyPermission(CCSPlayerController* player, const std::vector<std::string>& perms) const
{
    if (!player || perms.empty() || !g_pSource2ModPermissions) return false;
    const CPlayerSlot slot = player->GetPlayerSlot();
    for (const auto& p : perms)
    {
        if (!p.empty() && g_pSource2ModPermissions->PlayerHasPermission(slot, p.c_str()))
            return true;
    }
    return false;
}

bool ZoneEngine::PlayerHasBypass(CCSPlayerController* player, const ZoneDefinition& zone) const
{
    if (!player) return false;
    if (m_isAdminTestMode && m_isAdminTestMode(player->GetSlot()))
        return false;

    if (m_store && !m_store->Config().bypassPermission.empty() && g_pSource2ModPermissions)
    {
        if (g_pSource2ModPermissions->PlayerHasPermission(player->GetPlayerSlot(), m_store->Config().bypassPermission.c_str()))
            return true;
    }
    return HasAnyPermission(player, zone.bypassPermissions);
}

bool ZoneEngine::MatchesTeam(CCSPlayerController* player, const ZoneDefinition& zone)
{
    if (zone.team == ZoneTeam::All) return true;
    const int teamNum = player ? static_cast<int>(player->m_iTeamNum()) : 0;
    return (zone.team == ZoneTeam::T && teamNum == 2) || (zone.team == ZoneTeam::CT && teamNum == 3);
}

bool ZoneEngine::MatchesPlayerFilter(CCSPlayerController* player, CCSPlayerPawn* pawn, const ZoneDefinition& zone)
{
    if (!player || !pawn) return false;
    if (zone.requireHealthBelow > 0 && pawn->m_iHealth() >= zone.requireHealthBelow)
        return false;

    if (!zone.requireWeaponClass.empty())
    {
        bool hasWeapon = false;
        if (auto* ws = reinterpret_cast<CCSPlayer_WeaponServices*>(pawn->m_pWeaponServices()))
        {
            if (CBasePlayerWeapon* active = ws->m_hActiveWeapon().Get())
            {
                const char* cn = active->GetWeaponClassname();
                if (!cn) cn = active->GetClassname();
                if (cn && ContainsICaseStr(cn, zone.requireWeaponClass))
                    hasWeapon = true;
            }
        }
        if (!hasWeapon) return false;
    }
    return true;
}

bool ZoneEngine::TryConsumeTriggerAllowance(int slot, const ZoneDefinition& zone, float now)
{
    const PairKey key{slot, zone.id};
    if (zone.triggerCooldownSeconds > 0.0f)
    {
        if (auto it = m_lastTriggerTime.find(key);
            it != m_lastTriggerTime.end() && now >= it->second && (now - it->second) < zone.triggerCooldownSeconds)
        {
            return false;
        }
    }
    if (zone.maxTriggersPerRound > 0)
    {
        if (m_roundTriggerCount[key] >= zone.maxTriggersPerRound)
            return false;
    }
    m_lastTriggerTime[key] = now;
    m_roundTriggerCount[key] += 1;
    return true;
}

bool ZoneEngine::IsPlayerInZone(int slot, const std::string& idOrName) const
{
    if (!m_store) return false;
    auto it = m_playerZones.find(slot);
    if (it == m_playerZones.end() || it->second.empty()) return false;
    const ZoneDefinition* z = m_store->FindZone(idOrName, false);
    return z && it->second.count(z->id) > 0;
}

std::vector<const ZoneDefinition*> ZoneEngine::GetPlayerZones(int slot) const
{
    std::vector<const ZoneDefinition*> out;
    if (!m_store) return out;
    auto it = m_playerZones.find(slot);
    if (it == m_playerZones.end()) return out;
    for (const auto& id : it->second)
    {
        if (const ZoneDefinition* z = m_store->FindZone(id, false))
            out.push_back(z);
    }
    return out;
}

const ZoneDefinition* ZoneEngine::GetPrimaryZone(int slot) const
{
    if (!m_store) return nullptr;
    auto it = m_playerEffective.find(slot);
    if (it == m_playerEffective.end() || it->second.primaryZoneId.empty())
        return nullptr;
    return m_store->FindZone(it->second.primaryZoneId, false);
}

std::vector<int> ZoneEngine::GetPlayersInZone(const std::string& idOrName) const
{
    std::vector<int> out;
    if (!m_store) return out;
    const ZoneDefinition* z = m_store->FindZone(idOrName, false);
    if (!z) return out;
    for (const auto& [slot, set] : m_playerZones)
    {
        if (set.count(z->id) > 0)
            out.push_back(slot);
    }
    return out;
}

bool ZoneEngine::HasZoneFlag(int slot, ZoneFlag flag) const
{
    auto it = m_playerEffective.find(slot);
    if (it == m_playerEffective.end()) return false;
    const auto& eff = it->second;
    switch (flag)
    {
        case ZoneFlag::GodMode: return eff.godMode;
        case ZoneFlag::NoDamageOut: return eff.noDamageOut;
        case ZoneFlag::NoDamageIn: return eff.noDamageIn;
        case ZoneFlag::NoDamageDealt: return eff.noDamageDealt;
        case ZoneFlag::NoFallDamage: return eff.noFallDamage;
        case ZoneFlag::HeadshotOnly: return eff.headshotOnly;
        case ZoneFlag::NoBlock: return eff.noBlock;
        case ZoneFlag::NoBuy: return eff.noBuy;
        case ZoneFlag::NoGrenades: return eff.noGrenades;
        case ZoneFlag::NoShoot: return eff.noShoot;
        case ZoneFlag::NoDrop: return eff.noDrop;
        case ZoneFlag::InfiniteAmmo: return eff.infiniteAmmo;
        case ZoneFlag::AntiFlash: return eff.antiFlash;
        case ZoneFlag::Stealth: return eff.stealthEnabled;
        case ZoneFlag::Hazard: return eff.hazardDamagePerSecond > 0.0f || eff.hazardSlayAfterSeconds > 0.0f;
        case ZoneFlag::Exclusion: return eff.isExcluded;
        case ZoneFlag::Loadout: return !eff.loadoutZoneId.empty();
        case ZoneFlag::KnifeOnly: return eff.knifeOnly;
        case ZoneFlag::NoPlant: return eff.noPlant;
        case ZoneFlag::ReflectDamage: return eff.reflectDamagePercent > 0.0f;
        case ZoneFlag::FallReset: return eff.fallReset;
        default:
        {
            const ZoneDefinition* primary = (!eff.primaryZoneId.empty() && m_store)
                ? m_store->FindZone(eff.primaryZoneId, false)
                : nullptr;
            if (!primary) return false;
            switch (flag)
            {
                case ZoneFlag::ProjectileBlocker: return primary->projectileBlocker;
                case ZoneFlag::BlockEntry: return primary->blockEntry;
                case ZoneFlag::ForceField: return primary->forceFieldKind != ZoneForceFieldKind::None;
                case ZoneFlag::RaceCheckpoint: return primary->raceRole != ZoneRaceRole::None;
                case ZoneFlag::CapturePoint: return primary->captureEnabled;
                case ZoneFlag::OneWay: return primary->oneWayMode != OneWayMode::None;
                case ZoneFlag::AntiRush: return primary->antiRushSeconds > 0.0f;
                default: return false;
            }
        }
    }
}

std::string ZoneEngine::GetPlayerCallout(int slot) const
{
    const ZoneDefinition* z = GetPrimaryZone(slot);
    if (!z) return "";
    return z->calloutName.empty() ? z->name : z->calloutName;
}

bool ZoneEngine::SetZoneRuntimeEnabled(const std::string& idOrName, bool enabled)
{
    if (!m_store) return false;
    const ZoneDefinition* z = m_store->FindZone(idOrName, false);
    if (!z) return false;
    m_linkRuntime.SetEnabledOverride(z->id, enabled);
    return true;
}

std::string SanitizePlayerNameForCommand(std::string_view raw)
{
    std::string out;
    out.reserve(std::min<size_t>(raw.size(), 64));
    for (unsigned char c : raw)
    {
        if (out.size() >= 64) break;
        if (c < 0x20 || c == 0x7F) continue;
        if (c == ';' || c == '"' || c == '\'' || c == '`' || c == '|' || c == '$' || c == '\\' || c == '\n' || c == '\r')
            continue;
        out.push_back(static_cast<char>(c));
    }
    // Trim any incomplete trailing UTF-8 sequence
    while (!out.empty())
    {
        const unsigned char last = static_cast<unsigned char>(out.back());
        if ((last & 0x80) == 0) break;
        if ((last & 0xC0) == 0xC0) { out.pop_back(); break; }
        // Verify start byte of this multi-byte char
        size_t i = out.size() - 1;
        while (i > 0 && (static_cast<unsigned char>(out[i]) & 0xC0) == 0x80) --i;
        const unsigned char lead = static_cast<unsigned char>(out[i]);
        size_t expected = 1;
        if ((lead & 0xE0) == 0xC0) expected = 2;
        else if ((lead & 0xF0) == 0xE0) expected = 3;
        else if ((lead & 0xF8) == 0xF0) expected = 4;
        if (out.size() - i < expected)
            out.resize(i);
        break;
    }
    return out.empty() ? "Player" : out;
}

} // namespace s2m_zones
