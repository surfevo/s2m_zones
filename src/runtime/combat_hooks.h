#pragma once

#include "core/rule_resolver.h"
#include "core/zone_models.h"
#include "storage/zone_store.h"

#include <ehandle.h>
#include <entityhandle.h>
#include <source2mod/ISource2ModEntities.h>
#include <source2mod/ISource2ModEvents.h>
#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModTypes.h>

#include <functional>
#include <unordered_set>
#include <vector>

class CBaseEntity;
class CCSPlayerController;
class CEntityInstance;
class IGameEvent;

namespace s2m_zones
{

class LoadoutService;
class ModeServices;

class CombatHooks final : public IEntityListener
{
public:
    struct Dependencies
    {
        ZoneStore* store = nullptr;
        LoadoutService* loadout = nullptr;
        ModeServices* modes = nullptr;
        std::function<const EffectiveZoneRules*(int slot)> getEffectiveRules;
        std::function<bool(int slot, const std::string& zoneId)> isSlotInZone;
        std::function<const std::unordered_set<std::string>*(int slot)> getSlotZones;
        std::function<void(const std::string& zoneId)> incrementKillsInside;
        std::function<void(int slot)> markExemptTeleport;
        std::function<void(float roundStartTime, bool bombPlanted)> onRoundStateUpdate;
        std::function<void()> onRoundStart;
    };

    void Load(Dependencies deps);
    void Unload();

    // IEntityListener
    void OnEntitySpawned(CEntityInstance* pEntity) override;
    void SweepTrackedProjectiles(const std::function<bool(CBaseEntity*)>& shouldRemoveFn);
    void ClearTrackedProjectiles() { m_trackedProjectiles.clear(); }

    static const char* WeaponClassnameFromDefIndex(uint16_t defIndex);
    static bool IsGrenadeClassname(const char* name);

private:
    HookReturn<int64_t> OnTakeDamagePre(TakeDamageContext& ctx, bool post);
    HookReturn<int64_t> OnTakeDamagePost(TakeDamageContext& ctx, bool post);
    HookReturn<AcquireResult> OnCanAcquirePre(CanAcquireContext& ctx, bool post);
    HookReturn<bool> OnCanUsePre(CanUseContext& ctx, bool post);
    HookReturn<void> OnDropWeaponPre(DropWeaponContext& ctx, bool post);

    Action OnWeaponFire(IGameEvent* event, bool post, bool& dontBroadcast);
    Action OnPlayerBlind(IGameEvent* event, bool post, bool& dontBroadcast);
    Action OnPlayerDeath(IGameEvent* event, bool post, bool& dontBroadcast);
    Action OnPlayerSpawn(IGameEvent* event, bool post, bool& dontBroadcast);
    Action OnRoundStart(IGameEvent* event, bool post, bool& dontBroadcast);
    Action OnBombPlanted(IGameEvent* event, bool post, bool& dontBroadcast);
    Action OnBombCleared(IGameEvent* event, bool post, bool& dontBroadcast);

    Dependencies m_deps;
    bool m_entityListenerAdded = false;
    bool m_inReflectDamage = false;
    uint64_t m_roundGeneration = 0;
    std::vector<CHandle<CBaseEntity>> m_trackedProjectiles;
    Source2ModHookId m_hTakeDamage = 0;
    Source2ModHookId m_hTakeDamagePost = 0;
    Source2ModHookId m_hCanAcquire = 0;
    Source2ModHookId m_hCanUse = 0;
    Source2ModHookId m_hDropWeapon = 0;

    Source2ModEventHookId m_evWeaponFire = 0;
    Source2ModEventHookId m_evPlayerBlind = 0;
    Source2ModEventHookId m_evPlayerDeath = 0;
    Source2ModEventHookId m_evPlayerSpawn = 0;
    Source2ModEventHookId m_evRoundStart = 0;
    Source2ModEventHookId m_evBombPlanted = 0;
    Source2ModEventHookId m_evBombDefused = 0;
    Source2ModEventHookId m_evBombExploded = 0;
};

} // namespace s2m_zones
