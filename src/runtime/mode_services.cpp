#include "mode_services.h"
#include "core/zone_geometry.h"
#include "push_service.h"
#include "zone_renderer.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController_InGameMoneyServices.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{
bool EqualsICaseStr(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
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

std::string CurrentUtcIso()
{
    const std::time_t t = std::time(nullptr);
    std::tm tmUtc{};
#ifdef _WIN32
    gmtime_s(&tmUtc, &t);
#else
    gmtime_r(&t, &tmUtc);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  tmUtc.tm_year + 1900, tmUtc.tm_mon + 1, tmUtc.tm_mday,
                  tmUtc.tm_hour, tmUtc.tm_min, tmUtc.tm_sec);
    return std::string(buf);
}
} // namespace

void ModeServices::Initialize(
    ZoneStore* store,
    PushService* push,
    ZoneRenderer* renderer,
    ZoneLinkRuntime* linkRuntime,
    RuntimeNotifier* notifier,
    ZoneApiCallbacks* apiCallbacks)
{
    m_store = store;
    m_push = push;
    m_renderer = renderer;
    m_linkRuntime = linkRuntime;
    m_notifier = notifier;
    m_apiCallbacks = apiCallbacks;
}

void ModeServices::ResetAll()
{
    m_captureStates.clear();
    m_lastYieldTime.clear();
    m_playerPeakSpeed.clear();
    m_ghostRecording.clear();
    m_lastUnstuckTime.clear();
    m_duelQueue.clear();
    m_ctfFlagCarrierSlot = -1;
    m_raceEngine.ResetAll();
}

void ModeServices::OnRoundStart()
{
    m_captureStates.clear();
    m_lastYieldTime.clear();
    m_playerPeakSpeed.clear();
    m_ghostRecording.clear();
    m_lastUnstuckTime.clear();
    m_duelQueue.clear();
    m_ctfFlagCarrierSlot = -1;
    m_raceEngine.ResetAll();
}

void ModeServices::OnPlayerDisconnected(int slot)
{
    m_lastYieldTime.erase(slot);
    m_playerPeakSpeed.erase(slot);
    m_ghostRecording.erase(slot);
    m_lastUnstuckTime.erase(slot);
    m_raceEngine.ResetPlayer(slot);
    if (m_ctfFlagCarrierSlot == slot) m_ctfFlagCarrierSlot = -1;
    m_duelQueue.erase(std::remove(m_duelQueue.begin(), m_duelQueue.end(), slot), m_duelQueue.end());
}

void ModeServices::OnPlayerDeath(int slot)
{
    m_ghostRecording.erase(slot);
    m_raceEngine.ResetPlayer(slot);
    if (m_ctfFlagCarrierSlot == slot) m_ctfFlagCarrierSlot = -1;
}

void ModeServices::OnPlayerSpawnedNextFrame(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive()) return;

    const auto& spawns = m_store->LiveDocument().spawns;
    if (spawns.empty()) return;

    const int teamNum = static_cast<int>(player->m_iTeamNum());
    std::vector<const CustomSpawnDefinition*> matching;
    int maxPrio = std::numeric_limits<int>::min();

    for (const auto& sp : spawns)
    {
        if (!IsGeneralMapSpawn(sp)) continue;
        const bool teamOk = (sp.team == ZoneTeam::All) ||
                            (sp.team == ZoneTeam::T && teamNum == 2) ||
                            (sp.team == ZoneTeam::CT && teamNum == 3);
        if (!teamOk) continue;
        if (sp.priority > maxPrio)
        {
            maxPrio = sp.priority;
            matching.clear();
            matching.push_back(&sp);
        }
        else if (sp.priority == maxPrio)
        {
            matching.push_back(&sp);
        }
    }

    if (matching.empty()) return;
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<size_t> dist(0, matching.size() - 1);
    const CustomSpawnDefinition* chosen = matching[dist(rng)];

    const Vector pos(chosen->position.x, chosen->position.y, chosen->position.z);
    const QAngle ang(chosen->angles.pitch, chosen->angles.yaw, chosen->angles.roll);
    const Vector zero(0, 0, 0);
    pawn->Teleport(&pos, &ang, &zero);
}

void ModeServices::ProcessPlayerExtendedTick(
    CCSPlayerController* player,
    Vec3 pos,
    const std::vector<const ZoneDefinition*>& activeMatches,
    float now)
{
    if (!player) return;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive()) return;

    const int slot = player->GetSlot();
    const Vector vel = pawn->GetAbsVelocity();
    const float horizSpd = std::sqrt(vel.x * vel.x + vel.y * vel.y);
    auto& peak = m_playerPeakSpeed[slot];
    if (horizSpd > peak) peak = horizSpd;

    if (auto git = m_ghostRecording.find(slot); git != m_ghostRecording.end() && (now - git->second.lastSampleTime) >= 0.20f)
    {
        if (git->second.points.size() < 160)
            git->second.points.push_back(pos);
        git->second.lastSampleTime = now;
    }

    const ZoneDefinition* ctfZone = nullptr;
    for (const ZoneDefinition* z : activeMatches)
    {
        if (!z || z->isExclusion) continue;
        if (z->ctfEnabled) ctfZone = z;
    }

    if (ctfZone)
    {
        const int teamNum = static_cast<int>(player->m_iTeamNum());
        const bool ownBase = (ctfZone->ctfFlagTeam == ZoneTeam::T && teamNum == 2) ||
                             (ctfZone->ctfFlagTeam == ZoneTeam::CT && teamNum == 3);
        const char* pName = player->GetPlayerName();
        const std::string nameStr = (pName && *pName) ? pName : "Player";

        if (m_ctfFlagCarrierSlot < 0 && !ownBase && ctfZone->ctfFlagTeam != ZoneTeam::All)
        {
            m_ctfFlagCarrierSlot = slot;
            if (m_notifier && m_notifier->broadcastToast)
            {
                const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(slot, "chat.ctf_pickup", {nameStr}) : (nameStr + " picked up the flag!");
                m_notifier->broadcastToast(NotifyStyle::Warning, "CTF", msg, 3.5f);
            }
        }
        else if (m_ctfFlagCarrierSlot == slot && ownBase)
        {
            m_ctfFlagCarrierSlot = -1;
            GiveMoney(player, 1500);
            if (m_notifier && m_notifier->broadcastToast)
            {
                const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(slot, "chat.ctf_capture", {nameStr}) : (nameStr + " captured the flag (+$1500)!");
                m_notifier->broadcastToast(NotifyStyle::Success, "CTF", msg, 4.0f);
            }
        }
    }
}

void ModeServices::ProcessCaptureZones(
    const std::vector<CCSPlayerController*>& alivePlayers,
    const std::unordered_map<int, std::unordered_set<std::string>>& playerZones,
    float now,
    float dt)
{
    if (!m_store) return;

    for (auto& z : m_store->LiveDocumentMut().zones)
    {
        const bool effEnabled = m_linkRuntime ? m_linkRuntime->GetEffectiveEnabled(z) : z.enabled;
        if (!effEnabled || !z.captureEnabled) continue;

        auto [it, inserted] = m_captureStates.try_emplace(z.id);
        CaptureState& st = it->second;
        if (inserted) st.lastRewardTime = now;

        int countT = 0, countCT = 0;
        for (CCSPlayerController* p : alivePlayers)
        {
            if (!p) continue;
            auto zit = playerZones.find(p->GetSlot());
            if (zit == playerZones.end() || zit->second.count(z.id) == 0) continue;
            const int teamNum = static_cast<int>(p->m_iTeamNum());
            if (teamNum == 2) ++countT;
            else if (teamNum == 3) ++countCT;
        }

        if (countT > 0 && countCT == 0 && st.ownerTeam != ZoneTeam::T)
        {
            if (st.capturingTeam != ZoneTeam::T) { st.capturingTeam = ZoneTeam::T; st.progressSeconds = 0.0f; }
            st.progressSeconds += dt;
            if (st.progressSeconds >= std::max(1.0f, z.captureSeconds))
            {
                st.ownerTeam = ZoneTeam::T;
                if (m_linkRuntime)
                    m_linkRuntime->SetColorOverride(z.id, "#FF8000");
                if (m_notifier && m_notifier->broadcastToast)
                {
                    const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(-1, "chat.koth_captured_t", {z.name}) : ("T captured " + z.name);
                    m_notifier->broadcastToast(NotifyStyle::Warning, z.name, msg, 3.5f);
                }
                if (m_linkRuntime)
                    m_linkRuntime->Dispatch(ZoneLinkTrigger::OnCaptureT, z.id, m_store->LiveDocument().zones, now);
                if (m_apiCallbacks && m_apiCallbacks->onCaptured)
                    m_apiCallbacks->onCaptured(z.id, z.name, 2);
            }
        }
        else if (countCT > 0 && countT == 0 && st.ownerTeam != ZoneTeam::CT)
        {
            if (st.capturingTeam != ZoneTeam::CT) { st.capturingTeam = ZoneTeam::CT; st.progressSeconds = 0.0f; }
            st.progressSeconds += dt;
            if (st.progressSeconds >= std::max(1.0f, z.captureSeconds))
            {
                st.ownerTeam = ZoneTeam::CT;
                if (m_linkRuntime)
                    m_linkRuntime->SetColorOverride(z.id, "#00C8FF");
                if (m_notifier && m_notifier->broadcastToast)
                {
                    const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(-1, "chat.koth_captured_ct", {z.name}) : ("CT captured " + z.name);
                    m_notifier->broadcastToast(NotifyStyle::Info, z.name, msg, 3.5f);
                }
                if (m_linkRuntime)
                    m_linkRuntime->Dispatch(ZoneLinkTrigger::OnCaptureCT, z.id, m_store->LiveDocument().zones, now);
                if (m_apiCallbacks && m_apiCallbacks->onCaptured)
                    m_apiCallbacks->onCaptured(z.id, z.name, 3);
            }
        }

        if (st.ownerTeam != ZoneTeam::All && (now - st.lastRewardTime) >= std::max(1.0f, z.captureRewardIntervalSeconds))
        {
            st.lastRewardTime = now;
            for (CCSPlayerController* p : alivePlayers)
            {
                if (!p) continue;
                CCSPlayerPawn* pPawn = p->GetPlayerPawn();
                if (!pPawn || !pPawn->IsAlive()) continue;
                const int teamNum = static_cast<int>(p->m_iTeamNum());
                if ((st.ownerTeam == ZoneTeam::T && teamNum == 2) || (st.ownerTeam == ZoneTeam::CT && teamNum == 3))
                {
                    if (z.captureMoneyPerTick > 0) GiveMoney(p, z.captureMoneyPerTick);
                    if (z.captureBonusHeal > 0 && p->GetHealth() > 0)
                    {
                        const int cap = std::max(p->GetMaxHealth(), 100);
                        p->SetHealth(std::min(cap, p->GetHealth() + z.captureBonusHeal));
                    }
                }
            }
        }
    }
}

void ModeServices::ProcessYieldZones(
    const std::vector<CCSPlayerController*>& alivePlayers,
    const std::unordered_map<int, std::unordered_set<std::string>>& playerZones,
    float now)
{
    if (!m_store) return;

    for (CCSPlayerController* p : alivePlayers)
    {
        if (!p) continue;
        const int slot = p->GetSlot();
        auto zit = playerZones.find(slot);
        if (zit == playerZones.end()) continue;

        for (const auto& zId : zit->second)
        {
            const ZoneDefinition* z = m_store->FindZone(zId, false);
            if (!z || !z->yieldEnabled || z->yieldMoney <= 0 || z->yieldIntervalSeconds < 0.5f)
                continue;

            auto& slotMap = m_lastYieldTime[slot];
            auto yit = slotMap.find(z->id);
            if (yit == slotMap.end())
            {
                slotMap[z->id] = now;
            }
            else if ((now - yit->second) >= z->yieldIntervalSeconds)
            {
                yit->second = now;
                GiveMoney(p, z->yieldMoney);
            }
        }
    }
}

void ModeServices::HandleRaceTrigger(CCSPlayerController* player, const ZoneDefinition& z, float now)
{
    if (!player || !m_store || z.raceCourseId.empty() || z.raceRole == ZoneRaceRole::None)
        return;

    const int slot = player->GetSlot();
    CCSPlayerPawn* pawn = player->GetPlayerPawn();

    switch (z.raceRole)
    {
        case ZoneRaceRole::Start:
        {
            m_raceEngine.StartRun(slot, z.raceCourseId, now);
            m_playerPeakSpeed[slot] = 0.0f;
            Vec3 startPt = ZoneGeometry::GetCenter(z);
            if (pawn)
            {
                const Vector org = pawn->GetAbsOrigin();
                startPt = {org.x, org.y, org.z};
            }
            m_ghostRecording[slot] = GhostRec{z.raceCourseId, {startPt}, now};
            if (auto git = m_bestGhostPaths.find(z.raceCourseId); git != m_bestGhostPaths.end() && m_renderer)
                m_renderer->SetGhostTrail(git->second.second);
            if (m_notifier && m_notifier->showToast)
            {
                const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(slot, "chat.race_start", {z.raceCourseId}) : z.raceCourseId;
                m_notifier->showToast(slot, NotifyStyle::Success, "Race", msg, 2.0f);
            }
            break;
        }
        case ZoneRaceRole::Checkpoint:
        {
            int cp = 0;
            if (m_raceEngine.TryReachCheckpoint(slot, z.raceCourseId, z.checkpointOrder, cp))
            {
                if (m_notifier && m_notifier->showToast)
                {
                    const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(slot, "chat.race_checkpoint", {std::to_string(cp)}) : ("CP #" + std::to_string(cp));
                    m_notifier->showToast(slot, NotifyStyle::Info, "Checkpoint", msg, 1.8f);
                }
            }
            break;
        }
        case ZoneRaceRole::Finish:
        {
            int maxCp = 0;
            for (const auto& other : m_store->LiveDocument().zones)
            {
                if (EqualsICaseStr(other.raceCourseId, z.raceCourseId) && other.raceRole == ZoneRaceRole::Checkpoint)
                    maxCp = std::max(maxCp, other.checkpointOrder);
            }
            const char* rawName = player->GetPlayerName();
            const std::string pName = (rawName && *rawName) ? rawName : "Player";
            const float peakSpd = GetPlayerPeakSpeed(slot);

            const auto res = m_raceEngine.CompleteRun(
                slot, player->GetSteamID(), pName, z.raceCourseId, maxCp, now, peakSpd,
                CurrentUtcIso(), m_store->LiveDocumentMut().raceRecords);

            if (res.completed)
            {
                if (auto git = m_ghostRecording.find(slot); git != m_ghostRecording.end())
                {
                    if (EqualsICaseStr(git->second.courseId, z.raceCourseId))
                    {
                        auto bestIt = m_bestGhostPaths.find(z.raceCourseId);
                        if (bestIt == m_bestGhostPaths.end() || res.elapsedSeconds < bestIt->second.first)
                        {
                            m_bestGhostPaths[z.raceCourseId] = {res.elapsedSeconds, git->second.points};
                            if (m_renderer) m_renderer->SetGhostTrail(git->second.points);
                        }
                    }
                    m_ghostRecording.erase(git);
                }

                char tBuf[32], sBuf[32];
                std::snprintf(tBuf, sizeof(tBuf), "%.3f", res.elapsedSeconds);
                std::snprintf(sBuf, sizeof(sBuf), "%.0f", peakSpd);
                if (m_notifier && m_notifier->sendChat)
                {
                    const std::string tag = res.isNewMapRecord ? "[WR]" : (res.isNewPersonalBest ? "[PB]" : "[Finish]");
                    const std::string msg = m_notifier->trFmt
                        ? m_notifier->trFmt(slot, "chat.race_finish", {z.raceCourseId, tBuf, sBuf})
                        : (z.raceCourseId + ": " + tBuf + "s");
                    m_notifier->sendChat(slot, tag + " " + msg);
                }
                m_store->Save(false);
                if (m_apiCallbacks && m_apiCallbacks->onRaceFinished)
                    m_apiCallbacks->onRaceFinished(slot, player->GetSteamID(), z.raceCourseId, res.elapsedSeconds, res.isNewPersonalBest, res.isNewMapRecord);
            }
            else if (res.errorMessage.rfind("missing_checkpoint:", 0) == 0 && m_notifier && m_notifier->sendChat)
            {
                const std::string rem = res.errorMessage.substr(std::strlen("missing_checkpoint:"));
                const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(slot, "chat.race_missing_cp", {rem}) : ("Missing CP: " + rem);
                m_notifier->sendChat(slot, msg);
            }
            break;
        }
        default:
            break;
    }
}

bool ModeServices::JoinDuelQueue(CCSPlayerController* player, float now)
{
    if (!player) return false;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    const int slot = player->GetSlot();
    if (!pawn || !pawn->IsAlive())
        return false;

    auto existingIt = std::find(m_duelQueue.begin(), m_duelQueue.end(), slot);
    if (existingIt != m_duelQueue.end())
    {
        m_duelQueue.erase(existingIt);
        if (m_notifier && m_notifier->sendChat)
            m_notifier->sendChat(slot, m_notifier->tr ? m_notifier->tr(slot, "chat.duel_left") : "Left the 1v1 Duel queue.");
        return false;
    }

    m_duelQueue.push_back(slot);
    if (m_notifier && m_notifier->sendChat)
    {
        const std::string msg = m_notifier->trFmt
            ? m_notifier->trFmt(slot, "chat.duel_joined", {std::to_string(m_duelQueue.size())})
            : ("Duel queue: " + std::to_string(m_duelQueue.size()));
        m_notifier->sendChat(slot, msg);
    }
    ProcessDuelQueue(now);
    return true;
}

void ModeServices::ProcessDuelQueue(float)
{
    if (m_duelQueue.size() < 2 || !m_store) return;

    auto popAlive = [this](int skipSlot) -> CCSPlayerController* {
        while (!m_duelQueue.empty())
        {
            const int s = m_duelQueue.front();
            m_duelQueue.pop_front();
            if (s == skipSlot) continue;
            CCSPlayerController* p = CBasePlayerController::FromSlot(s);
            if (p && p->GetPlayerPawn() && p->GetPlayerPawn()->IsAlive())
                return p;
        }
        return nullptr;
    };

    CCSPlayerController* p1 = popAlive(-1);
    if (!p1) return;
    CCSPlayerController* p2 = popAlive(p1->GetSlot());
    if (!p2)
    {
        m_duelQueue.push_front(p1->GetSlot());
        return;
    }

    std::vector<Vec3> duelSpawns;
    for (const auto& sp : m_store->LiveDocument().spawns)
    {
        if (!sp.enabled) continue;
        if (ContainsICaseStr(sp.tag, "duel") || ContainsICaseStr(sp.name, "duel"))
            duelSpawns.push_back(sp.position);
    }

    Vec3 pos1{}, pos2{};
    if (duelSpawns.size() >= 2)
    {
        pos1 = duelSpawns[0];
        pos2 = duelSpawns[1];
    }
    else
    {
        const ZoneDefinition* duelZone = nullptr;
        for (const auto& z : m_store->LiveDocument().zones)
        {
            if (!z.enabled) continue;
            if (ContainsICaseStr(z.name, "duel") ||
                std::any_of(z.tags.begin(), z.tags.end(), [](const std::string& t) { return ContainsICaseStr(t, "duel"); }))
            {
                duelZone = &z;
                break;
            }
        }
        if (!duelZone)
        {
            // Restore popped players and notify instead of silently dropping them
            m_duelQueue.push_front(p2->GetSlot());
            m_duelQueue.push_front(p1->GetSlot());
            if (m_notifier && m_notifier->sendChat)
            {
                const std::string msg = "No duel arena or duel spawns configured on this map.";
                m_notifier->sendChat(p1->GetSlot(), msg);
                m_notifier->sendChat(p2->GetSlot(), msg);
            }
            m_duelQueue.clear();
            return;
        }
        const Vec3 c = ZoneGeometry::GetCenter(*duelZone);
        const auto [mins, maxs] = ZoneGeometry::GetBoundingBox(*duelZone);
        const float dx = std::max(48.0f, (maxs.x - mins.x) * 0.3f);
        pos1 = {c.x - dx, c.y, mins.z + 12.0f};
        pos2 = {c.x + dx, c.y, mins.z + 12.0f};
    }

    const Vector v1(pos1.x, pos1.y, pos1.z);
    const Vector v2(pos2.x, pos2.y, pos2.z);
    const Vector zero(0, 0, 0);
    if (m_markExemptTeleport)
    {
        m_markExemptTeleport(p1->GetSlot());
        m_markExemptTeleport(p2->GetSlot());
    }
    p1->GetPlayerPawn()->Teleport(&v1, nullptr, &zero);
    p2->GetPlayerPawn()->Teleport(&v2, nullptr, &zero);
    p1->SetHealth(100);
    p2->SetHealth(100);

    if (m_notifier && m_notifier->broadcastToast)
    {
        const std::string n1 = p1->GetPlayerName() ? p1->GetPlayerName() : "P1";
        const std::string n2 = p2->GetPlayerName() ? p2->GetPlayerName() : "P2";
        const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(-1, "chat.duel_started", {n1, n2}) : (n1 + " vs " + n2);
        m_notifier->broadcastToast(NotifyStyle::Warning, "1v1 Duel", msg, 4.0f);
    }
}

bool ModeServices::TryUnstuckPlayer(CCSPlayerController* player, float now)
{
    if (!player || !m_push) return false;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive()) return false;

    const int slot = player->GetSlot();
    if (auto it = m_lastUnstuckTime.find(slot); it != m_lastUnstuckTime.end() && (now - it->second) < 5.0f)
    {
        const float rem = std::max(0.1f, 5.0f - (now - it->second));
        if (m_notifier && m_notifier->sendChat)
        {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%.1f", rem);
            const std::string msg = m_notifier->trFmt ? m_notifier->trFmt(slot, "chat.stuck_cooldown", {buf}) : (std::string("Wait ") + buf + "s");
            m_notifier->sendChat(slot, msg);
        }
        return false;
    }
    m_lastUnstuckTime[slot] = now;

    const Vector org = pawn->GetAbsOrigin();
    const Vec3 pos{org.x, org.y, org.z};
    ZoneDefinition tmpBox;
    tmpBox.shape = ZoneShape::Box;
    ZoneGeometry::ApplyBox(tmpBox, {pos.x - 16.0f, pos.y - 16.0f, pos.z}, {pos.x + 16.0f, pos.y + 16.0f, pos.z + 72.0f});

    const Vec3 safe = m_push->ResolveSafeExitPoint(player, tmpBox, pos);
    const Vector target = (safe.x != pos.x || safe.y != pos.y || safe.z != pos.z)
                              ? Vector(safe.x, safe.y, safe.z)
                              : Vector(pos.x, pos.y, pos.z + 38.0f);
    const Vector hopVel(0.0f, 0.0f, 35.0f);
    pawn->Teleport(&target, nullptr, &hopVel);

    if (m_notifier && m_notifier->sendChat)
    {
        const std::string msg = m_notifier->tr ? m_notifier->tr(slot, "chat.stuck_success") : "Moved to a safe spot.";
        m_notifier->sendChat(slot, msg);
    }
    return true;
}

float ModeServices::GetPlayerPeakSpeed(int slot) const
{
    auto it = m_playerPeakSpeed.find(slot);
    return it != m_playerPeakSpeed.end() ? it->second : 0.0f;
}

std::optional<std::pair<std::string, float>> ModeServices::GetCaptureProgressForZone(const std::string& zoneId) const
{
    auto it = m_captureStates.find(zoneId);
    if (it == m_captureStates.end()) return std::nullopt;
    const std::string team = it->second.capturingTeam == ZoneTeam::T ? "T" : (it->second.capturingTeam == ZoneTeam::CT ? "CT" : "-");
    return std::make_pair(team, it->second.progressSeconds);
}

void ModeServices::GiveMoney(CCSPlayerController* player, int amount)
{
    if (!player) return;
    auto* ms = player->m_pInGameMoneyServices();
    if (!ms) return;
    ms->m_iAccount = ms->m_iAccount() + amount;
}

bool ModeServices::IsGeneralMapSpawn(const CustomSpawnDefinition& s)
{
    return s.enabled &&
           s.tag.rfind("lr_", 0) != 0 &&
           !ContainsICaseStr(s.tag, "duel");
}

} // namespace s2m_zones
