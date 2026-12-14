#pragma once

#include "combat_hooks.h"
#include "core/condition_engine.h"
#include "core/rule_resolver.h"
#include "core/spatial_index.h"
#include "core/zone_links.h"
#include "core/zone_models.h"
#include "loadout_service.h"
#include "mode_services.h"
#include "push_service.h"
#include "runtime_callbacks.h"
#include "storage/zone_store.h"
#include "zone_renderer.h"

#include <ehandle.h>
#include <entityhandle.h>
#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModTypes.h>
#include <source2mod/sdk/schema/classes/CParticleSystem.h>

#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class CCSPlayerController;
class CCSPlayerPawn;

namespace s2m_zones
{

class ZoneEngine
{
public:
    void Initialize(
        ZoneStore* store,
        RuntimeNotifier notifier,
        ZoneApiCallbacks apiCallbacks);

    void Load();
    void Unload();

    void OnMapLoaded(const std::string& mapName);
    void OnMapPreUnload();
    void OnRoundStart();
    void OnPlayerDisconnected(int slot);

    void RebuildSpatialIndex();

    // External studio / UI / API queries
    void SetAdminViewerProvider(std::function<std::unordered_set<int>()> fn) { m_getAdminViewers = std::move(fn); }
    void SetHighlightedZonesProvider(std::function<std::unordered_set<std::string>()> fn) { m_getHighlightedZones = std::move(fn); }
    void SetAdminTestModeProvider(std::function<bool(int slot)> fn) { m_isAdminTestMode = std::move(fn); }
    void SetStudioTickCallback(std::function<void(float now)> fn) { m_studioTick = std::move(fn); }

    bool IsPlayerInZone(int slot, const std::string& idOrName) const;
    std::vector<const ZoneDefinition*> GetPlayerZones(int slot) const;
    const ZoneDefinition* GetPrimaryZone(int slot) const;
    std::vector<int> GetPlayersInZone(const std::string& idOrName) const;
    bool HasZoneFlag(int slot, ZoneFlag flag) const;
    std::string GetPlayerCallout(int slot) const;

    bool SetZoneRuntimeEnabled(const std::string& idOrName, bool enabled);
    int CleanGroundWeapons();
    void MarkExemptTeleport(int slot) { m_exemptTeleportSlots.insert(slot); }

    PushService& Push() { return m_push; }
    LoadoutService& Loadout() { return m_loadout; }
    ZoneRenderer& Renderer() { return m_renderer; }
    ModeServices& Modes() { return m_modes; }
    ZoneLinkRuntime& Links() { return m_linkRuntime; }
    const ZoneEvalContext& EvalContext() const { return m_evalCtx; }

private:
    struct PairKey
    {
        int slot;
        std::string zoneId;
        bool operator==(const PairKey& o) const { return slot == o.slot && zoneId == o.zoneId; }
    };

    struct PairKeyHash
    {
        size_t operator()(const PairKey& k) const noexcept
        {
            return std::hash<int>{}(k.slot) ^ (std::hash<std::string>{}(k.zoneId) << 1);
        }
    };

    HookReturn<void> OnGameFramePost(GameFrameContext& ctx, bool post);
    void ProcessTick(float now);

    void ProcessZoneTransitionsAndInstantActions(
        CCSPlayerController* player,
        CCSPlayerPawn* pawn,
        Vec3 pos,
        const std::unordered_set<std::string>& prevZones,
        const std::unordered_set<std::string>& curZones,
        const std::vector<const ZoneDefinition*>& activeMatches,
        float now);

    void OnPlayerEnteredZone(CCSPlayerController* player, CCSPlayerPawn* pawn, const ZoneDefinition& z, float now);
    void OnPlayerLeftZone(CCSPlayerController* player, const std::string& zoneId, float now);

    void ApplyContinuousEffectiveRules(
        CCSPlayerController* player,
        CCSPlayerPawn* pawn,
        int slot,
        const EffectiveZoneRules& eff,
        float now,
        float delta);

    void ApplyExtendedMovementRules(
        CCSPlayerController* player,
        CCSPlayerPawn* pawn,
        const std::vector<const ZoneDefinition*>& activeMatches);

    void HandleBlockedEntry(CCSPlayerController* player, const ZoneDefinition& zone, Vec3 pos, float now, const std::string& reason);
    void EnqueuePlayer(const std::string& zoneId, int slot);
    void TryPromoteFromQueue(const ZoneDefinition& zone);
    void ApplyForceField(int slot, const ZoneDefinition& z, Vec3 pos);
    void EvaluateAntiCamp(CCSPlayerController* player, CCSPlayerPawn* pawn, const ZoneDefinition& z, Vec3 pos, float now);

    void UpdateShrinkingAndMovingZones(float now);
    void RestoreDynamicZoneOriginals();
    void UpdateTeamScores();
    void ProcessAntiRushCountdowns(const std::vector<const ZoneDefinition*>& liveZones, const std::vector<CCSPlayerController*>& humanPlayers);
    void ProcessEntityCleaner(const std::vector<const ZoneDefinition*>& liveZones);
    void SyncZoneEmitters(const std::vector<const ZoneDefinition*>& liveZones);
    void SyncZoneVoiceOverrides(const std::vector<CCSPlayerController*>& players);
    void ClearAllVoiceOverrides();
    void ClearPlayerZoneOnlyVoice(int slot);
    void SyncTrueStealthTransmits(const std::vector<CCSPlayerController*>& players);
    void ClearPlayerStealthTransmit(int slot, CCSPlayerController* ctrl = nullptr);
    void ClearAllStealthTransmits();

    void ResetTransientPlayerModifiers(CCSPlayerController* player, CCSPlayerPawn* pawn, int slot);
    void ClearAllRuntimeState();

    void ExecuteCommands(CCSPlayerController* player, const std::vector<std::string>& commands);
    void PlayZoneSound(CCSPlayerController* player, const std::string& soundEvent);
    bool HasAnyPermission(CCSPlayerController* player, const std::vector<std::string>& perms) const;
    bool PlayerHasBypass(CCSPlayerController* player, const ZoneDefinition& zone) const;
    static bool MatchesTeam(CCSPlayerController* player, const ZoneDefinition& zone);
    static bool MatchesPlayerFilter(CCSPlayerController* player, CCSPlayerPawn* pawn, const ZoneDefinition& zone);
    bool TryConsumeTriggerAllowance(int slot, const ZoneDefinition& zone, float now);

    ZoneStore* m_store = nullptr;
    RuntimeNotifier m_notifier;
    ZoneApiCallbacks m_apiCallbacks;

    SpatialZoneIndex m_spatialIndex;
    ZoneLinkRuntime m_linkRuntime;
    PushService m_push;
    LoadoutService m_loadout;
    ZoneRenderer m_renderer;
    ModeServices m_modes;
    CombatHooks m_combatHooks;

    std::function<std::unordered_set<int>()> m_getAdminViewers;
    std::function<std::unordered_set<std::string>()> m_getHighlightedZones;
    std::function<bool(int)> m_isAdminTestMode;
    std::function<void(float)> m_studioTick;

    Source2ModHookId m_hGameFrame = 0;

    ZoneEvalContext m_evalCtx;
    float m_roundStartTime = 0.0f;
    float m_lastTickTime = 0.0f;
    float m_lastSlowCleanTime = 0.0f;
    float m_lastDynamicMoveTime = 0.0f;
    int m_renderTickCounter = 0;

    std::unordered_map<int, std::unordered_set<std::string>> m_playerZones;
    std::unordered_map<int, EffectiveZoneRules> m_playerEffective;
    std::unordered_set<int> m_exemptTeleportSlots;

    std::unordered_map<int, float> m_healCarry;
    std::unordered_map<int, float> m_armorCarry;
    std::unordered_map<int, float> m_hazardCarry;
    std::unordered_map<int, float> m_lastRegenTime;
    std::unordered_map<int, float> m_lastBlockMsgTime;
    std::unordered_map<int, float> m_lastTeleportTime;
    std::unordered_map<int, float> m_lastJumpPadTime;
    std::unordered_map<int, float> m_lastStayCmdTime;
    std::unordered_map<int, float> m_lastScreenFadeTime;

    std::unordered_map<PairKey, float, PairKeyHash> m_zoneEnterTime;
    std::unordered_map<PairKey, float, PairKeyHash> m_lastTriggerTime;
    std::unordered_map<PairKey, int, PairKeyHash> m_roundTriggerCount;
    std::unordered_map<std::string, int> m_lastAntiRushSecond;
    std::unordered_set<std::string> m_antiRushUnlockedAnnounced;
    std::unordered_map<PairKey, float, PairKeyHash> m_lastAntiCampWarn;
    std::unordered_map<PairKey, Vec3, PairKeyHash> m_antiCampAnchor;
    std::unordered_map<PairKey, float, PairKeyHash> m_antiCampStillSince;

    struct DynamicZoneOriginal
    {
        Vec3 mins{};
        Vec3 maxs{};
        Vec3 center{};
        float radius = 0.0f;
        float height = 0.0f;
        std::vector<Vec3> polygonPoints;
    };

    std::unordered_map<std::string, std::deque<int>> m_zoneQueues;
    std::unordered_map<std::string, Vec3> m_moveBaseCenters;
    std::unordered_map<std::string, DynamicZoneOriginal> m_dynamicOriginals;
    std::unordered_map<std::string, CHandle<CParticleSystem>> m_zoneEmitters;

    std::unordered_set<int> m_gravityModified;
    std::unordered_set<int> m_speedModified;
    std::unordered_set<int> m_noBlockModified;
    std::unordered_set<int> m_stealthModified;
    std::unordered_set<int> m_glowModified;
    std::unordered_set<int> m_scaleModified;
    std::unordered_set<int> m_voiceModified;
    std::unordered_set<int> m_zoneOnlyVoiceListeners;
    std::unordered_set<int> m_stealthHookedControllers;
    std::unordered_map<int, CHandle<CBaseEntity>> m_stealthHookedWeapons;

    std::vector<const ZoneDefinition*> m_queryScratch;
    std::vector<const ZoneDefinition*> m_activeMatchesScratch;
    std::unordered_map<std::string, int> m_occupancyScratch;
};

} // namespace s2m_zones
