#pragma once

#include "core/zone_models.h"

#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModTypes.h>

#include <optional>
#include <string>
#include <unordered_map>

class CCSPlayerController;

namespace s2m_zones
{

class PushService
{
public:
    void Load();
    void Unload();

    void OnRoundStart();
    void OnPlayerDisconnected(int slot);

    void RecordSafePosition(int slot, Vec3 pos);
    std::optional<Vec3> GetLastSafePosition(int slot) const
    {
        auto it = m_lastSafePos.find(slot);
        return it != m_lastSafePos.end() ? std::optional<Vec3>(it->second) : std::nullopt;
    }
    void RecordSafeInteriorPosition(int slot, const std::string& zoneId, Vec3 pos);
    std::optional<Vec3> GetSafeInteriorPosition(int slot, const std::string& zoneId) const;
    void ClearSafeInteriorPosition(int slot, const std::string& zoneId);

    Vec3 ResolveSafeExitPoint(CCSPlayerController* player, const ZoneDefinition& blockedZone, Vec3 currentPos) const;

    void RequestPushOut(int slot, Vec3 pos, Vec3 velocity);
    void RequestVelocity(int slot, Vec3 velocity, bool additive = false);
    void RequestTeleport(int slot, Vec3 pos, Vec3 velocity);

private:
    struct PendingAction
    {
        std::optional<Vec3> teleportPos;
        Vec3 velocity{};
        bool additiveVel = false;
    };

    HookReturn<void> OnPostThinkPost(PostThinkContext& ctx, bool post);

    Source2ModHookId m_hPostThink = 0;
    std::unordered_map<int, PendingAction> m_pending;
    std::unordered_map<int, Vec3> m_lastSafePos;
    std::unordered_map<int, std::unordered_map<std::string, Vec3>> m_lastSafeInterior;
};

} // namespace s2m_zones
