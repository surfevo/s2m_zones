#pragma once

#include "core/race_engine.h"
#include "core/zone_links.h"
#include "core/zone_models.h"
#include "runtime_callbacks.h"
#include "storage/zone_store.h"

#include <deque>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class CCSPlayerController;

namespace s2m_zones
{

class PushService;
class ZoneRenderer;

class ModeServices
{
public:
    void Initialize(
        ZoneStore* store,
        PushService* push,
        ZoneRenderer* renderer,
        ZoneLinkRuntime* linkRuntime,
        RuntimeNotifier* notifier,
        ZoneApiCallbacks* apiCallbacks);

    void ResetAll();
    void OnRoundStart();
    void OnPlayerDisconnected(int slot);
    void OnPlayerDeath(int slot);
    void OnPlayerSpawnedNextFrame(CCSPlayerController* player);

    // Per-tick & slow-tick processing
    void ProcessPlayerExtendedTick(
        CCSPlayerController* player,
        Vec3 pos,
        const std::vector<const ZoneDefinition*>& activeMatches,
        float now);

    void ProcessCaptureZones(
        const std::vector<CCSPlayerController*>& alivePlayers,
        const std::unordered_map<int, std::unordered_set<std::string>>& playerZones,
        float now,
        float dt);

    void ProcessYieldZones(
        const std::vector<CCSPlayerController*>& alivePlayers,
        const std::unordered_map<int, std::unordered_set<std::string>>& playerZones,
        float now);

    void HandleRaceTrigger(CCSPlayerController* player, const ZoneDefinition& zone, float now);

    void SetMarkExemptTeleport(std::function<void(int slot)> fn) { m_markExemptTeleport = std::move(fn); }

    bool JoinDuelQueue(CCSPlayerController* player, float now);
    void ProcessDuelQueue(float now);

    bool TryUnstuckPlayer(CCSPlayerController* player, float now);

    const RaceTimerEngine& RaceEngine() const { return m_raceEngine; }
    float GetPlayerPeakSpeed(int slot) const;
    std::optional<std::pair<std::string, float>> GetCaptureProgressForZone(const std::string& zoneId) const;

    static void GiveMoney(CCSPlayerController* player, int amount);
    static bool IsGeneralMapSpawn(const CustomSpawnDefinition& s);

private:
    struct CaptureState
    {
        ZoneTeam ownerTeam = ZoneTeam::All;
        ZoneTeam capturingTeam = ZoneTeam::All;
        float progressSeconds = 0.0f;
        float lastRewardTime = 0.0f;
    };

    struct GhostRec
    {
        std::string courseId;
        std::vector<Vec3> points;
        float lastSampleTime = 0.0f;
    };

    ZoneStore* m_store = nullptr;
    PushService* m_push = nullptr;
    ZoneRenderer* m_renderer = nullptr;
    ZoneLinkRuntime* m_linkRuntime = nullptr;
    RuntimeNotifier* m_notifier = nullptr;
    ZoneApiCallbacks* m_apiCallbacks = nullptr;
    std::function<void(int slot)> m_markExemptTeleport;

    RaceTimerEngine m_raceEngine;
    std::unordered_map<std::string, CaptureState> m_captureStates;
    std::unordered_map<int, std::unordered_map<std::string, float>> m_lastYieldTime;
    std::unordered_map<int, float> m_playerPeakSpeed;
    std::unordered_map<int, GhostRec> m_ghostRecording;
    std::unordered_map<std::string, std::pair<double, std::vector<Vec3>>> m_bestGhostPaths;
    std::unordered_map<int, float> m_lastUnstuckTime;
    std::deque<int> m_duelQueue;
    int m_ctfFlagCarrierSlot = -1;
};

} // namespace s2m_zones
