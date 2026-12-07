#include "loadout_service.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/sdk/schema/classes/CBasePlayerWeapon.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_ItemServices.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_WeaponServices.h>

#include <algorithm>
#include <cctype>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{
bool ContainsICase(std::string_view hay, std::string_view needle)
{
    if (needle.empty()) return true;
    auto toLower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
    std::string h(hay.size(), '\0'), n(needle.size(), '\0');
    std::transform(hay.begin(), hay.end(), h.begin(), toLower);
    std::transform(needle.begin(), needle.end(), n.begin(), toLower);
    return h.find(n) != std::string::npos;
}

void StripNonKnifeNonC4Weapons(CCSPlayerPawn* pawn)
{
    if (!pawn) return;
    auto* ws = reinterpret_cast<CCSPlayer_WeaponServices*>(pawn->m_pWeaponServices());
    if (!ws) return;

    auto& vec = ws->m_hMyWeapons();
    std::vector<CBasePlayerWeapon*> toDestroy;
    for (int i = 0; i < vec.Count(); ++i)
    {
        CBasePlayerWeapon* w = vec[i].Get();
        if (!w) continue;
        const char* cn = w->GetWeaponClassname();
        if (!cn) cn = w->GetClassname();
        const std::string_view name = cn ? cn : "";
        if (ContainsICase(name, "knife") || ContainsICase(name, "bayonet") || name == "weapon_c4")
            continue;
        toDestroy.push_back(w);
    }

    for (CBasePlayerWeapon* w : toDestroy)
    {
        ws->Destroy(w);
    }
}
} // namespace

void LoadoutService::OnZoneLoadoutApplied(CCSPlayerController* player, const ZoneDefinition& loadoutZone)
{
    if (!player || !loadoutZone.loadoutEnabled) return;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive()) return;

    const int slot = player->GetSlot();
    auto it = m_snapshots.find(slot);
    if (it != m_snapshots.end() && it->second.sourceZoneId == loadoutZone.id)
        return;

    if (it == m_snapshots.end())
    {
        PlayerLoadoutSnapshot snap;
        snap.sourceZoneId = loadoutZone.id;
        snap.restoreOnExit = loadoutZone.restoreLoadoutOnExit;
        snap.savedHealth = pawn->m_iHealth();
        snap.savedArmor = pawn->m_ArmorValue();
        if (auto* items = reinterpret_cast<CCSPlayer_ItemServices*>(pawn->m_pItemServices()))
            snap.savedHelmet = items->m_bHasHelmet();

        if (auto* ws = reinterpret_cast<CCSPlayer_WeaponServices*>(pawn->m_pWeaponServices()))
        {
            auto& vec = ws->m_hMyWeapons();
            for (int i = 0; i < vec.Count(); ++i)
            {
                CBasePlayerWeapon* w = vec[i].Get();
                if (!w) continue;
                const char* cn = w->GetWeaponClassname();
                if (!cn) cn = w->GetClassname();
                if (!cn || !*cn) continue;
                const std::string_view sv(cn);
                if (ContainsICase(sv, "knife") || ContainsICase(sv, "bayonet") || sv == "weapon_c4")
                    continue;
                SavedWeapon sw;
                sw.classname = cn;
                sw.clip1 = w->m_iClip1();
                if (w->m_pReserveAmmo()) sw.reserve0 = w->m_pReserveAmmo()[0];
                snap.weapons.push_back(std::move(sw));
            }
        }
        m_snapshots[slot] = std::move(snap);
    }
    else
    {
        it->second.sourceZoneId = loadoutZone.id;
        it->second.restoreOnExit = loadoutZone.restoreLoadoutOnExit;
    }

    if (!loadoutZone.loadoutWeapons.empty())
    {
        StripNonKnifeNonC4Weapons(pawn);
        if (auto* items = reinterpret_cast<CCSPlayer_ItemServices*>(pawn->m_pItemServices()))
        {
            for (const auto& wName : loadoutZone.loadoutWeapons)
            {
                if (!wName.empty())
                    items->GiveNamedItem(wName.c_str());
            }
        }
    }

    if (loadoutZone.loadoutHealth > 0)
        player->SetHealth(loadoutZone.loadoutHealth);
    if (loadoutZone.loadoutArmor > 0 || loadoutZone.loadoutHelmet)
        player->SetArmor(std::max(0, loadoutZone.loadoutArmor), loadoutZone.loadoutHelmet);
}

void LoadoutService::OnLeftAllLoadoutZones(CCSPlayerController* player)
{
    if (!player) return;
    const int slot = player->GetSlot();
    auto it = m_snapshots.find(slot);
    if (it == m_snapshots.end()) return;

    PlayerLoadoutSnapshot snap = std::move(it->second);
    m_snapshots.erase(it);

    if (!snap.restoreOnExit) return;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive()) return;

    StripNonKnifeNonC4Weapons(pawn);
    if (auto* items = reinterpret_cast<CCSPlayer_ItemServices*>(pawn->m_pItemServices()))
    {
        for (const auto& sw : snap.weapons)
        {
            CBasePlayerWeapon* given = items->GiveNamedItem(sw.classname.c_str());
            if (given)
            {
                if (sw.clip1 >= 0) given->m_iClip1 = sw.clip1;
                if (sw.reserve0 >= 0 && given->m_pReserveAmmo())
                    given->m_pReserveAmmo()[0] = sw.reserve0;
            }
        }
    }

    if (snap.savedHealth > 0)
        player->SetHealth(snap.savedHealth);
    player->SetArmor(std::max(0, snap.savedArmor), snap.savedHelmet);
}

void LoadoutService::ClearSnapshot(int slot)
{
    m_snapshots.erase(slot);
}

void LoadoutService::ClearAll()
{
    m_snapshots.clear();
}

} // namespace s2m_zones
