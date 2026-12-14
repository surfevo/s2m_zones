#include "combat_hooks.h"
#include "core/zone_geometry.h"
#include "loadout_service.h"
#include "mode_services.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/ISource2ModScheduler.h>
#include <source2mod/sdk/game/shared/takedamageinfo.h>
#include <source2mod/sdk/game/shared/takedamageresult.h>
#include <source2mod/sdk/schema/classes/CBaseEntity.h>
#include <source2mod/sdk/schema/classes/CBasePlayerWeapon.h>
#include <source2mod/sdk/schema/classes/CBasePlayerWeaponVData.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_ItemServices.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_WeaponServices.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_WeaponServices.h>
#include <source2mod/sdk/schema/classes/CCSWeaponBaseVData.h>
#include <source2mod/sdk/schema/classes/CEconItemView.h>

#include <algorithm>
#include <cctype>
#include <cstring>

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

bool IsIntentionalSuicideOrSlay(CCSPlayerController* victim, CCSPlayerController* attacker, CTakeDamageInfo* info)
{
    if (!victim || !attacker || attacker->GetSlot() != victim->GetSlot() || !info)
        return false;
    if ((info->m_bitsDamageType() & DMG_FALL) != 0)
        return false;

    CBaseEntity* inflictor = info->m_hInflictor().Get();
    if (!inflictor) return false;
    const char* rawName = inflictor->GetClassname();
    if (!rawName) return false;
    const std::string_view infName(rawName);
    if (ContainsICaseStr(infName, "projectile") || ContainsICaseStr(infName, "inferno") ||
        ContainsICaseStr(infName, "hegrenade") || ContainsICaseStr(infName, "molotov") ||
        ContainsICaseStr(infName, "incgrenade") || ContainsICaseStr(infName, "planted_c4") ||
        ContainsICaseStr(infName, "trigger_hurt") || ContainsICaseStr(infName, "point_hurt") ||
        ContainsICaseStr(infName, "worldspawn"))
    {
        return false;
    }

    // DMG_GENERIC is 0 in Source 2, so `(bits & DMG_GENERIC) != 0` was always false!
    // Intentional suicide/slay (CommitSuicide / kill / admin slay) has self-attacker,
    // player/pawn inflictor (non-grenade/non-world), non-fall, and either DMG_GENERIC (0)
    // or non-combat high damage (>= 400).
    const int32_t bits = info->m_bitsDamageType();
    const bool isPlayerInflictor = EqualsICaseStr(infName, "cs_player_pawn") || EqualsICaseStr(infName, "player");
    const bool isNonCombatSuicideBits = (bits == DMG_GENERIC) ||
                                        ((bits & (DMG_BULLET | DMG_SLASH | DMG_BURN | DMG_BLAST | DMG_FALL)) == 0);
    return isPlayerInflictor && isNonCombatSuicideBits && info->m_flDamage() >= 400.0f;
}

CCSPlayerController* ResolvePlayerFromEntity(CBaseEntity* ent)
{
    if (!ent) return nullptr;
    if (CCSPlayerController* ctrl = ent->IsPlayerController()) return ctrl;
    if (CCSPlayerPawn* pawn = ent->IsPlayerPawn()) return pawn->GetController();
    return nullptr;
}

float SafeCurTime()
{
    CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
    return gv ? gv->curtime : 0.0f;
}

} // namespace

const char* CombatHooks::WeaponClassnameFromDefIndex(uint16_t defIndex)
{
    switch (defIndex)
    {
        case 1: return "weapon_deagle";
        case 2: return "weapon_elite";
        case 3: return "weapon_fiveseven";
        case 4: return "weapon_glock";
        case 7: return "weapon_ak47";
        case 8: return "weapon_aug";
        case 9: return "weapon_awp";
        case 10: return "weapon_famas";
        case 11: return "weapon_g3sg1";
        case 13: return "weapon_galilar";
        case 14: return "weapon_m249";
        case 16: return "weapon_m4a1";
        case 17: return "weapon_mac10";
        case 19: return "weapon_p90";
        case 23: return "weapon_mp5sd";
        case 24: return "weapon_ump45";
        case 25: return "weapon_xm1014";
        case 26: return "weapon_bizon";
        case 27: return "weapon_mag7";
        case 28: return "weapon_negev";
        case 29: return "weapon_sawedoff";
        case 30: return "weapon_tec9";
        case 31: return "weapon_taser";
        case 32: return "weapon_hkp2000";
        case 33: return "weapon_mp7";
        case 34: return "weapon_mp9";
        case 35: return "weapon_nova";
        case 36: return "weapon_p250";
        case 38: return "weapon_scar20";
        case 39: return "weapon_sg556";
        case 40: return "weapon_ssg08";
        case 41: return "weapon_knifegg";
        case 42: return "weapon_knife";
        case 43: return "weapon_flashbang";
        case 44: return "weapon_hegrenade";
        case 45: return "weapon_smokegrenade";
        case 46: return "weapon_molotov";
        case 47: return "weapon_decoy";
        case 48: return "weapon_incgrenade";
        case 49: return "weapon_c4";
        case 57: return "weapon_healthshot";
        case 59: return "weapon_knife_t";
        case 60: return "weapon_m4a1_silencer";
        case 61: return "weapon_usp_silencer";
        case 63: return "weapon_cz75a";
        case 64: return "weapon_revolver";
        default:
            if (defIndex >= 500 && defIndex < 5000) return "weapon_knife";
            return "";
    }
}

bool CombatHooks::IsGrenadeClassname(const char* name)
{
    if (!name) return false;
    return EqualsICaseStr(name, "weapon_hegrenade") ||
           EqualsICaseStr(name, "weapon_flashbang") ||
           EqualsICaseStr(name, "weapon_smokegrenade") ||
           EqualsICaseStr(name, "weapon_molotov") ||
           EqualsICaseStr(name, "weapon_incgrenade") ||
           EqualsICaseStr(name, "weapon_decoy");
}

void CombatHooks::Load(Dependencies deps)
{
    m_deps = std::move(deps);

    if (g_pSource2ModHooks)
    {
        m_hTakeDamage = g_pSource2ModHooks->Hook(
            HookPoint::TakeDamage, HookTarget::All(),
            [this](TakeDamageContext& ctx, bool post) { return OnTakeDamagePre(ctx, post); }, false);
        m_hTakeDamagePost = g_pSource2ModHooks->Hook(
            HookPoint::TakeDamage, HookTarget::All(),
            [this](TakeDamageContext& ctx, bool post) { return OnTakeDamagePost(ctx, post); }, true);
        m_hCanAcquire = g_pSource2ModHooks->Hook(
            HookPoint::CanAcquire, HookTarget::All(),
            [this](CanAcquireContext& ctx, bool post) { return OnCanAcquirePre(ctx, post); }, false);
        m_hCanUse = g_pSource2ModHooks->Hook(
            HookPoint::CanUse, HookTarget::All(),
            [this](CanUseContext& ctx, bool post) { return OnCanUsePre(ctx, post); }, false);
        m_hDropWeapon = g_pSource2ModHooks->Hook(
            HookPoint::DropWeapon, HookTarget::All(),
            [this](DropWeaponContext& ctx, bool post) { return OnDropWeaponPre(ctx, post); }, false);
    }

    if (g_pSource2ModEvents)
    {
        m_evWeaponFire = g_pSource2ModEvents->HookGameEvent(
            "weapon_fire",
            [this](IGameEvent* e, bool p, bool& db) { return OnWeaponFire(e, p, db); }, true);
        m_evPlayerBlind = g_pSource2ModEvents->HookGameEvent(
            "player_blind",
            [this](IGameEvent* e, bool p, bool& db) { return OnPlayerBlind(e, p, db); }, true);
        m_evPlayerDeath = g_pSource2ModEvents->HookGameEvent(
            "player_death",
            [this](IGameEvent* e, bool p, bool& db) { return OnPlayerDeath(e, p, db); }, true);
        m_evPlayerSpawn = g_pSource2ModEvents->HookGameEvent(
            "player_spawn",
            [this](IGameEvent* e, bool p, bool& db) { return OnPlayerSpawn(e, p, db); }, true);
        m_evRoundStart = g_pSource2ModEvents->HookGameEvent(
            "round_start",
            [this](IGameEvent* e, bool p, bool& db) { return OnRoundStart(e, p, db); }, true);
        m_evBombPlanted = g_pSource2ModEvents->HookGameEvent(
            "bomb_planted",
            [this](IGameEvent* e, bool p, bool& db) { return OnBombPlanted(e, p, db); }, true);
        m_evBombDefused = g_pSource2ModEvents->HookGameEvent(
            "bomb_defused",
            [this](IGameEvent* e, bool p, bool& db) { return OnBombCleared(e, p, db); }, true);
        m_evBombExploded = g_pSource2ModEvents->HookGameEvent(
            "bomb_exploded",
            [this](IGameEvent* e, bool p, bool& db) { return OnBombCleared(e, p, db); }, true);
    }

    if (g_pSource2ModEntities && !m_entityListenerAdded)
    {
        g_pSource2ModEntities->AddEntityListener(this);
        m_entityListenerAdded = true;
    }
}

void CombatHooks::Unload()
{
    ++m_roundGeneration;
    m_trackedProjectiles.clear();

    if (g_pSource2ModHooks)
    {
        if (m_hTakeDamage) { g_pSource2ModHooks->Unhook(m_hTakeDamage); m_hTakeDamage = 0; }
        if (m_hTakeDamagePost) { g_pSource2ModHooks->Unhook(m_hTakeDamagePost); m_hTakeDamagePost = 0; }
        if (m_hCanAcquire) { g_pSource2ModHooks->Unhook(m_hCanAcquire); m_hCanAcquire = 0; }
        if (m_hCanUse) { g_pSource2ModHooks->Unhook(m_hCanUse); m_hCanUse = 0; }
        if (m_hDropWeapon) { g_pSource2ModHooks->Unhook(m_hDropWeapon); m_hDropWeapon = 0; }
    }

    if (g_pSource2ModEvents)
    {
        auto dropEv = [](Source2ModEventHookId& id) {
            if (id) { g_pSource2ModEvents->UnhookGameEvent(id); id = 0; }
        };
        dropEv(m_evWeaponFire);
        dropEv(m_evPlayerBlind);
        dropEv(m_evPlayerDeath);
        dropEv(m_evPlayerSpawn);
        dropEv(m_evRoundStart);
        dropEv(m_evBombPlanted);
        dropEv(m_evBombDefused);
        dropEv(m_evBombExploded);
    }

    if (g_pSource2ModEntities && m_entityListenerAdded)
    {
        g_pSource2ModEntities->RemoveEntityListener(this);
        m_entityListenerAdded = false;
    }
}

HookReturn<int64_t> CombatHooks::OnTakeDamagePre(TakeDamageContext& ctx, bool post)
{
    if (post || !m_deps.store || !ctx.entity || !ctx.info)
        return Action::Ignore;

    if (!m_deps.store->HasAnyLiveZones())
        return Action::Ignore;

    CCSPlayerController* victim = ResolvePlayerFromEntity(ctx.entity);
    if (!victim) return Action::Ignore;

    CTakeDamageInfo* info = ctx.info;
    CCSPlayerController* attacker = ResolvePlayerFromEntity(info->m_hAttacker().Get());
    if (IsIntentionalSuicideOrSlay(victim, attacker, info))
        return Action::Ignore;

    const bool isFall = (info->m_bitsDamageType() & DMG_FALL) != 0;
    const bool isHeadshot = (info->m_bitsDamageType() & DMG_HEADSHOT) != 0 ||
                            info->GetHitGroup() == HITGROUP_HEAD;
    const bool isKnife = (info->m_bitsDamageType() & DMG_SLASH) != 0;

    const EffectiveZoneRules* vPtr = m_deps.getEffectiveRules ? m_deps.getEffectiveRules(victim->GetSlot()) : nullptr;
    const EffectiveZoneRules* aPtr = (attacker && m_deps.getEffectiveRules) ? m_deps.getEffectiveRules(attacker->GetSlot()) : nullptr;
    const EffectiveZoneRules victimEff = vPtr ? *vPtr : EffectiveZoneRules{};
    const EffectiveZoneRules attackerEff = aPtr ? *aPtr : EffectiveZoneRules{};

    // Check weapon exception list on victim's primary zone (safe ID lookup, no dangling pointer)
    const ZoneDefinition* victimPrimary = (!victimEff.primaryZoneId.empty() && m_deps.store)
        ? m_deps.store->FindZone(victimEff.primaryZoneId, false)
        : nullptr;
    if (victimPrimary && !victimPrimary->weaponDamageExceptions.empty())
    {
        if (CBaseEntity* ability = info->m_hAbility().Get())
        {
            const char* abName = ability->GetClassname();
            if (abName)
            {
                for (const auto& ex : victimPrimary->weaponDamageExceptions)
                {
                    if (EqualsICaseStr(abName, ex))
                        return Action::Ignore;
                }
            }
        }
    }

    if (isFall && (victimEff.noFallDamage || victimEff.godMode))
        return {Action::Supersede, 0};

    if (victimEff.godMode && !(isKnife && victimEff.knifeBypassProtection))
        return {Action::Supersede, 0};

    if (attacker && attackerEff.noDamageDealt && !(isKnife && attackerEff.knifeBypassProtection))
        return {Action::Supersede, 0};

    if (attacker && !isFall && (victimEff.headshotOnly || attackerEff.headshotOnly) && !isHeadshot)
        return {Action::Supersede, 0};

    if (attacker && attacker->GetSlot() != victim->GetSlot())
    {
        if (attackerEff.noDamageOut && !(isKnife && attackerEff.knifeBypassProtection) && m_deps.isSlotInZone)
        {
            for (const auto& zId : attackerEff.noDamageOutZoneIds)
            {
                if (!m_deps.isSlotInZone(victim->GetSlot(), zId))
                    return {Action::Supersede, 0};
            }
        }
        if (victimEff.noDamageIn && !(isKnife && victimEff.knifeBypassProtection) && m_deps.isSlotInZone)
        {
            for (const auto& zId : victimEff.noDamageInZoneIds)
            {
                if (!m_deps.isSlotInZone(attacker->GetSlot(), zId))
                    return {Action::Supersede, 0};
            }
        }
    }

    float mult = 1.0f;
    if (std::fabs(victimEff.damageMultiplier - 1.0f) > 0.01f) mult *= victimEff.damageMultiplier;
    if (attacker && std::fabs(attackerEff.damageMultiplier - 1.0f) > 0.01f) mult *= attackerEff.damageMultiplier;
    if (std::fabs(mult - 1.0f) > 0.01f)
    {
        const float scaled = std::max(0.0f, info->m_flDamage() * mult);
        info->m_flDamage() = scaled;
        info->m_flOriginalDamage() = scaled;
        info->m_flTotalledDamage() = scaled;
    }

    return Action::Ignore;
}

HookReturn<int64_t> CombatHooks::OnTakeDamagePost(TakeDamageContext& ctx, bool post)
{
    if (!post || !m_deps.store || !ctx.entity || !ctx.info || !ctx.damageResult)
        return Action::Ignore;

    if (!m_deps.store->HasAnyLiveZones() || ctx.damageResult->m_bWasDamageSuppressed())
        return Action::Ignore;

    const int healthLost = ctx.damageResult->m_nHealthLost();
    if (healthLost <= 0)
        return Action::Ignore;

    CCSPlayerController* victim = ResolvePlayerFromEntity(ctx.entity);
    CCSPlayerController* attacker = ResolvePlayerFromEntity(ctx.info->m_hAttacker().Get());
    if (!victim || !attacker || attacker->GetSlot() == victim->GetSlot())
        return Action::Ignore;

    const EffectiveZoneRules* aPtr = m_deps.getEffectiveRules ? m_deps.getEffectiveRules(attacker->GetSlot()) : nullptr;
    if (aPtr && aPtr->lifeStealPercent > 0.0f)
    {
        const int healBack = static_cast<int>(std::lround(static_cast<float>(healthLost) * (aPtr->lifeStealPercent / 100.0f)));
        if (healBack > 0 && attacker->GetHealth() > 0)
        {
            const int cap = std::max(attacker->GetMaxHealth(), 100);
            const int nextHp = std::min(cap, attacker->GetHealth() + healBack);
            attacker->SetHealth(nextHp);
        }
    }

    // ReflectDamage: reflect a percentage of taken damage back to attacker (with recursion guard)
    const EffectiveZoneRules* vPtr = m_deps.getEffectiveRules ? m_deps.getEffectiveRules(victim->GetSlot()) : nullptr;
    if (!m_inReflectDamage && vPtr && vPtr->reflectDamagePercent > 0.0f)
    {
        const int refl = static_cast<int>(std::lround(static_cast<float>(healthLost) * (vPtr->reflectDamagePercent / 100.0f)));
        if (refl > 0)
        {
            if (CCSPlayerPawn* attPawn = attacker->GetPlayerPawn(); attPawn && attPawn->IsAlive())
            {
                m_inReflectDamage = true;
                const int nextHp = attPawn->m_iHealth() - refl;
                if (nextHp <= 0) attPawn->CommitSuicide(false, true);
                else attacker->SetHealth(nextHp);
                m_inReflectDamage = false;
            }
        }
    }

    return Action::Ignore;
}

HookReturn<AcquireResult> CombatHooks::OnCanAcquirePre(CanAcquireContext& ctx, bool post)
{
    if (post || !ctx.services || !ctx.item || !m_deps.getEffectiveRules)
        return Action::Ignore;

    CBasePlayerPawn* basePawn = ctx.services->GetPlayerPawn();
    CCSPlayerController* player = basePawn ? basePawn->GetController() : nullptr;
    if (!player) return Action::Ignore;

    const EffectiveZoneRules* eff = m_deps.getEffectiveRules(player->GetSlot());
    if (!eff) return Action::Ignore;

    const ZoneDefinition* primaryZone = (!eff->primaryZoneId.empty() && m_deps.store)
        ? m_deps.store->FindZone(eff->primaryZoneId, false)
        : nullptr;

    if (!eff->noBuy && !eff->noGrenades &&
        (!primaryZone || (primaryZone->weaponWhitelist.empty() && primaryZone->weaponBlacklist.empty())))
    {
        return Action::Ignore;
    }

    const uint16_t defIdx = ctx.item->m_iItemDefinitionIndex();
    const char* weaponName = WeaponClassnameFromDefIndex(defIdx);
    if (!weaponName || !*weaponName) return Action::Ignore;

    if (eff->noBuy && (ctx.method == AcquireMethod::Buy || ctx.method == AcquireMethod::BuyWithCtrl))
        return {Action::Supersede, AcquireResult::NotAllowedByProhibition};

    if (eff->noGrenades && IsGrenadeClassname(weaponName))
        return {Action::Supersede, AcquireResult::NotAllowedByProhibition};

    if (primaryZone)
    {
        for (const auto& bl : primaryZone->weaponBlacklist)
        {
            if (EqualsICaseStr(bl, weaponName))
                return {Action::Supersede, AcquireResult::NotAllowedByProhibition};
        }
        if (!primaryZone->weaponWhitelist.empty() && !ContainsICaseStr(weaponName, "knife"))
        {
            bool allowed = false;
            for (const auto& wl : primaryZone->weaponWhitelist)
            {
                if (EqualsICaseStr(wl, weaponName)) { allowed = true; break; }
            }
            if (!allowed)
                return {Action::Supersede, AcquireResult::NotAllowedByProhibition};
        }
    }

    return Action::Ignore;
}

HookReturn<bool> CombatHooks::OnCanUsePre(CanUseContext& ctx, bool post)
{
    if (post || !ctx.services || !ctx.weapon || !m_deps.getEffectiveRules)
        return Action::Ignore;

    CBasePlayerPawn* basePawn = ctx.services->GetPlayerPawn();
    CCSPlayerController* player = basePawn ? basePawn->GetController() : nullptr;
    if (!player) return Action::Ignore;

    const EffectiveZoneRules* eff = m_deps.getEffectiveRules(player->GetSlot());
    if (!eff || (!eff->noShoot && !eff->knifeOnly && !eff->noPlant)) return Action::Ignore;

    const char* wName = ctx.weapon->GetWeaponClassname();
    if (!wName) wName = ctx.weapon->GetClassname();
    if (!wName) return Action::Ignore;

    if (eff->noPlant && EqualsICaseStr(wName, "weapon_c4"))
        return {Action::Supersede, false};

    if ((eff->noShoot || eff->knifeOnly) &&
        !ContainsICaseStr(wName, "knife") && !ContainsICaseStr(wName, "bayonet"))
    {
        return {Action::Supersede, false};
    }

    return Action::Ignore;
}

HookReturn<void> CombatHooks::OnDropWeaponPre(DropWeaponContext& ctx, bool post)
{
    if (post || !ctx.services || !m_deps.getEffectiveRules)
        return Action::Ignore;

    CBasePlayerPawn* basePawn = ctx.services->GetPlayerPawn();
    CCSPlayerController* player = basePawn ? basePawn->GetController() : nullptr;
    if (!player) return Action::Ignore;

    const EffectiveZoneRules* eff = m_deps.getEffectiveRules(player->GetSlot());
    if (eff && eff->noDrop)
        return Action::Supersede;

    return Action::Ignore;
}

Action CombatHooks::OnWeaponFire(IGameEvent* event, bool post, bool&)
{
    if (!post || !event || !m_deps.getEffectiveRules) return Action::Ignore;
    auto* player = reinterpret_cast<CCSPlayerController*>(event->GetPlayerController("userid"));
    if (!player) return Action::Ignore;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive()) return Action::Ignore;

    const EffectiveZoneRules* eff = m_deps.getEffectiveRules(player->GetSlot());
    if (!eff || !eff->infiniteAmmo) return Action::Ignore;

    auto* ws = reinterpret_cast<CCSPlayer_WeaponServices*>(pawn->m_pWeaponServices());
    if (!ws) return Action::Ignore;
    CBasePlayerWeapon* active = ws->m_hActiveWeapon().Get();
    if (!active) return Action::Ignore;

    auto* vdata = reinterpret_cast<CCSWeaponBaseVData*>(active->GetWeaponVData());
    const int maxClip = vdata ? std::max(vdata->m_iMaxClip1(), active->m_iClip1()) : active->m_iClip1();
    if (maxClip > 0 && active->m_iClip1() <= maxClip)
        active->m_iClip1 = active->m_iClip1() + 1;

    return Action::Ignore;
}

Action CombatHooks::OnPlayerBlind(IGameEvent* event, bool post, bool&)
{
    if (!post || !event || !m_deps.getEffectiveRules) return Action::Ignore;
    auto* victim = reinterpret_cast<CCSPlayerController*>(event->GetPlayerController("userid"));
    if (!victim) return Action::Ignore;

    const EffectiveZoneRules* eff = m_deps.getEffectiveRules(victim->GetSlot());
    if (!eff || !eff->antiFlash) return Action::Ignore;

    if (CCSPlayerPawn* pawn = victim->GetPlayerPawn(); pawn && pawn->IsAlive())
    {
        pawn->m_flFlashDuration = 0.0f;
        pawn->m_flFlashMaxAlpha = 0.0f;
    }
    return Action::Ignore;
}

Action CombatHooks::OnPlayerDeath(IGameEvent* event, bool post, bool&)
{
    if (!post || !event) return Action::Ignore;
    auto* victim = reinterpret_cast<CCSPlayerController*>(event->GetPlayerController("userid"));
    if (!victim) return Action::Ignore;

    const int slot = victim->GetSlot();
    if (m_deps.loadout) m_deps.loadout->ClearSnapshot(slot);
    if (m_deps.modes) m_deps.modes->OnPlayerDeath(slot);

    if (m_deps.getSlotZones && m_deps.incrementKillsInside)
    {
        if (const auto* zSet = m_deps.getSlotZones(slot))
        {
            for (const auto& zId : *zSet)
                m_deps.incrementKillsInside(zId);
        }
    }

    if (m_deps.getEffectiveRules && m_deps.store && g_pSource2ModScheduler)
    {
        const EffectiveZoneRules* eff = m_deps.getEffectiveRules(slot);
        const ZoneDefinition* primaryZone = (eff && !eff->primaryZoneId.empty())
            ? m_deps.store->FindZone(eff->primaryZoneId, false)
            : nullptr;
        if (primaryZone && primaryZone->autoRespawnOnDeath)
        {
            const std::string targetZoneId = primaryZone->respawnTargetZoneId;
            const float delay = std::clamp(primaryZone->autoRespawnDelaySeconds, 0.2f, 10.0f);
            const uint64_t expectedRound = m_roundGeneration;
            CHandle<CCSPlayerController> hCtrl = victim->GetHandle();
            ZoneStore* store = m_deps.store;
            auto markExempt = m_deps.markExemptTeleport;

            g_pSource2ModScheduler->AddTimer(delay, [this, expectedRound, hCtrl, targetZoneId, store, markExempt]() {
                if (m_roundGeneration != expectedRound) return;
                CCSPlayerController* p = hCtrl.Get();
                if (!p || !p->IsConnected()) return;
                const int team = static_cast<int>(p->m_iTeamNum());
                if (team != 2 && team != 3) return;
                p->Respawn();
                if (!targetZoneId.empty() && store)
                {
                    g_pSource2ModScheduler->NextFrame([this, expectedRound, hCtrl, targetZoneId, store, markExempt]() {
                        if (m_roundGeneration != expectedRound) return;
                        CCSPlayerController* rp = hCtrl.Get();
                        if (!rp || !rp->IsConnected()) return;
                        CCSPlayerPawn* pawn = rp->GetPlayerPawn();
                        if (!pawn || !pawn->IsAlive()) return;
                        const ZoneDefinition* dest = store->FindZone(targetZoneId, false);
                        if (!dest) return;
                        const Vec3 c = ZoneGeometry::GetCenter(*dest);
                        const auto [mins, maxs] = ZoneGeometry::GetBoundingBox(*dest);
                        const Vector tp(c.x, c.y, mins.z + 12.0f);
                        const Vector zero(0, 0, 0);
                        if (markExempt) markExempt(rp->GetSlot());
                        pawn->Teleport(&tp, nullptr, &zero);
                    });
                }
            }, TIMER_FLAG_NO_MAPCHANGE);
        }
    }

    return Action::Ignore;
}

Action CombatHooks::OnPlayerSpawn(IGameEvent* event, bool post, bool&)
{
    if (!post || !event || !m_deps.modes || !g_pSource2ModScheduler) return Action::Ignore;
    auto* player = reinterpret_cast<CCSPlayerController*>(event->GetPlayerController("userid"));
    if (!player) return Action::Ignore;

    CHandle<CCSPlayerController> hCtrl = player->GetHandle();
    ModeServices* modes = m_deps.modes;
    auto markExempt = m_deps.markExemptTeleport;
    g_pSource2ModScheduler->NextFrame([hCtrl, modes, markExempt]() {
        CCSPlayerController* p = hCtrl.Get();
        if (!p) return;
        if (markExempt) markExempt(p->GetSlot());
        modes->OnPlayerSpawnedNextFrame(p);
    });
    return Action::Ignore;
}

Action CombatHooks::OnRoundStart(IGameEvent*, bool post, bool&)
{
    if (!post) return Action::Ignore;
    ++m_roundGeneration;
    m_trackedProjectiles.clear();
    if (m_deps.onRoundStateUpdate)
        m_deps.onRoundStateUpdate(SafeCurTime(), false);
    if (m_deps.onRoundStart)
        m_deps.onRoundStart();
    return Action::Ignore;
}

Action CombatHooks::OnBombPlanted(IGameEvent*, bool post, bool&)
{
    if (!post) return Action::Ignore;
    if (m_deps.onRoundStateUpdate)
        m_deps.onRoundStateUpdate(-1.0f, true);
    return Action::Ignore;
}

Action CombatHooks::OnBombCleared(IGameEvent*, bool post, bool&)
{
    if (!post) return Action::Ignore;
    if (m_deps.onRoundStateUpdate)
        m_deps.onRoundStateUpdate(-1.0f, false);
    return Action::Ignore;
}

void CombatHooks::OnEntitySpawned(CEntityInstance* pEntity)
{
    if (!pEntity || !m_deps.store || !m_deps.store->HasAnyLiveZones()) return;
    const char* dn = pEntity->GetClassname();
    if (!dn || !ContainsICaseStr(dn, "projectile"))
        return;

    CBaseEntity* base = reinterpret_cast<CBaseEntity*>(pEntity);
    if (m_trackedProjectiles.size() < 128)
        m_trackedProjectiles.push_back(base->GetHandle());
}

void CombatHooks::SweepTrackedProjectiles(const std::function<bool(CBaseEntity*)>& shouldRemoveFn)
{
    if (m_trackedProjectiles.empty() || !shouldRemoveFn) return;
    for (auto it = m_trackedProjectiles.begin(); it != m_trackedProjectiles.end();)
    {
        CBaseEntity* proj = it->Get();
        if (!proj)
        {
            it = m_trackedProjectiles.erase(it);
            continue;
        }
        if (shouldRemoveFn(proj))
        {
            proj->Remove();
            it = m_trackedProjectiles.erase(it);
            continue;
        }
        ++it;
    }
}

} // namespace s2m_zones
