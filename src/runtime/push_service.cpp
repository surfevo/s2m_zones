#include "push_service.h"
#include "core/zone_geometry.h"
#include "studio/aim_tracer.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModHookContexts.h>
#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

void PushService::Load()
{
    if (!g_pSource2ModHooks || m_hPostThink != 0) return;
    m_hPostThink = g_pSource2ModHooks->Hook(
        HookPoint::PostThink,
        HookTarget::All(),
        [this](PostThinkContext& ctx, bool post) { return OnPostThinkPost(ctx, post); },
        true);
}

void PushService::Unload()
{
    if (g_pSource2ModHooks && m_hPostThink != 0)
    {
        g_pSource2ModHooks->Unhook(m_hPostThink);
        m_hPostThink = 0;
    }
    m_pending.clear();
    m_lastSafePos.clear();
    m_lastSafeInterior.clear();
}

void PushService::OnRoundStart()
{
    m_pending.clear();
    m_lastSafePos.clear();
    m_lastSafeInterior.clear();
}

void PushService::OnPlayerDisconnected(int slot)
{
    m_pending.erase(slot);
    m_lastSafePos.erase(slot);
    m_lastSafeInterior.erase(slot);
}

void PushService::RecordSafePosition(int slot, Vec3 pos)
{
    m_lastSafePos[slot] = pos;
}

void PushService::RecordSafeInteriorPosition(int slot, const std::string& zoneId, Vec3 pos)
{
    m_lastSafeInterior[slot][zoneId] = pos;
}

std::optional<Vec3> PushService::GetSafeInteriorPosition(int slot, const std::string& zoneId) const
{
    auto it = m_lastSafeInterior.find(slot);
    if (it == m_lastSafeInterior.end()) return std::nullopt;
    auto zit = it->second.find(zoneId);
    if (zit == it->second.end()) return std::nullopt;
    return zit->second;
}

void PushService::ClearSafeInteriorPosition(int slot, const std::string& zoneId)
{
    auto it = m_lastSafeInterior.find(slot);
    if (it != m_lastSafeInterior.end())
        it->second.erase(zoneId);
}

Vec3 PushService::ResolveSafeExitPoint(
    CCSPlayerController* player,
    const ZoneDefinition& blockedZone,
    Vec3 currentPos) const
{
    CBaseEntity* pawn = player ? static_cast<CBaseEntity*>(player->GetPlayerPawn()) : nullptr;
    const Vec3 primaryTarget = ZoneGeometry::GetPushOutTarget(blockedZone, currentPos, 24.0f);
    if (AimTracer::HasPlayerClearance(primaryTarget, pawn))
        return primaryTarget;

    const Vec3 stepUp{primaryTarget.x, primaryTarget.y, primaryTarget.z + 18.0f};
    if (AimTracer::HasPlayerClearance(stepUp, pawn))
        return stepUp;

    if (player)
    {
        if (auto it = m_lastSafePos.find(player->GetSlot()); it != m_lastSafePos.end())
        {
            if (!ZoneGeometry::ContainsPlayer(blockedZone, it->second) &&
                AimTracer::HasPlayerClearance(it->second, pawn))
            {
                return it->second;
            }
        }
    }

    return {primaryTarget.x, primaryTarget.y, primaryTarget.z + 4.0f};
}

void PushService::RequestPushOut(int slot, Vec3 pos, Vec3 velocity)
{
    m_pending[slot] = PendingAction{pos, velocity, false};
}

void PushService::RequestVelocity(int slot, Vec3 velocity, bool additive)
{
    m_pending[slot] = PendingAction{std::nullopt, velocity, additive};
}

void PushService::RequestTeleport(int slot, Vec3 pos, Vec3 velocity)
{
    m_pending[slot] = PendingAction{pos, velocity, false};
}

HookReturn<void> PushService::OnPostThinkPost(PostThinkContext& ctx, bool post)
{
    if (!post || m_pending.empty() || !ctx.pawn)
        return Action::Ignore;

    CCSPlayerPawn* pawn = reinterpret_cast<CCSPlayerPawn*>(ctx.pawn);
    if (!pawn->IsAlive())
        return Action::Ignore;

    CCSPlayerController* ctrl = pawn->GetController();
    if (!ctrl)
        return Action::Ignore;

    const int slot = ctrl->GetSlot();
    auto it = m_pending.find(slot);
    if (it == m_pending.end())
        return Action::Ignore;

    const PendingAction req = it->second;
    m_pending.erase(it);

    if (req.teleportPos.has_value())
    {
        const Vector pos(req.teleportPos->x, req.teleportPos->y, req.teleportPos->z);
        const Vector vel(req.velocity.x, req.velocity.y, req.velocity.z);
        pawn->Teleport(&pos, nullptr, &vel);
        return Action::Ignore;
    }

    if (req.additiveVel)
    {
        const Vector cur = pawn->GetAbsVelocity();
        const Vector combined(cur.x + req.velocity.x, cur.y + req.velocity.y, cur.z + req.velocity.z);
        pawn->Teleport(nullptr, nullptr, &combined);
    }
    else
    {
        const Vector vel(req.velocity.x, req.velocity.y, req.velocity.z);
        pawn->Teleport(nullptr, nullptr, &vel);
    }

    return Action::Ignore;
}

} // namespace s2m_zones
