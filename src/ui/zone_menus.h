#pragma once

#include "core/zone_models.h"
#include "storage/zone_store.h"
#include "ui/hud_bridge.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>

class CCSPlayerController;

namespace s2m_zones
{

class DrawingStudio;
class ZoneEngine;

class ZoneMenus
{
public:
    using PromptCallback = std::function<void(
        int slot,
        const std::string& promptTitle,
        std::function<void(CCSPlayerController*, const std::string& input)> onValue)>;
    using AdminCheckCallback = std::function<bool(CCSPlayerController*)>;

    void Initialize(
        ZoneStore* store,
        ZoneEngine* engine,
        DrawingStudio* studio,
        HudBridge* hud,
        PromptCallback promptFn,
        AdminCheckCallback adminCheckFn = nullptr);

    void OnLevelShutdown();
    void OnPlayerDisconnected(int slot);

    void OpenMainMenu(CCSPlayerController* player);
    void OpenZoneListMenu(CCSPlayerController* player);
    void OpenZoneDetailMenu(CCSPlayerController* player, const std::string& zoneId);
    void OpenPresetsMenu(CCSPlayerController* player, const std::string& applyTargetZoneId = "");
    void OpenSpawnsMenu(CCSPlayerController* player);
    void OpenValidatorMenu(CCSPlayerController* player);
    void OpenStudioToolsMenu(CCSPlayerController* player);
    void OpenTrashMenu(CCSPlayerController* player);
    void OpenBackupsMenu(CCSPlayerController* player);
    void OpenProfilesMenu(CCSPlayerController* player);
    void OpenLayersPhaseMenu(CCSPlayerController* player);

    bool TogglePersistentBorders(CCSPlayerController* player);
    bool IsPersistentBordersEnabled(int slot) const { return m_persistentBorders.count(slot) > 0; }

    void SetHighlightedZone(int slot, const std::string& zoneId);
    void ClearHighlightedZone(int slot);

    std::unordered_set<int> GetAdminViewerSlots() const;
    std::unordered_set<std::string> GetHighlightedZones() const;

    bool QuickCreateBoxAtPlayer(
        CCSPlayerController* player,
        const std::string& namePrefix = "Zone",
        const std::string& presetId = "",
        bool openDetailAfter = false);

private:
    enum class DetailSub : uint8_t
    {
        Main = 0,
        Geometry = 1,
        Appearance = 2,
        Access = 3,
        Combat = 4,
        Physics = 5,
        Weapons = 6,
        Loadout = 7,
        Modes = 8,
        Links = 9,
        Conditions = 10
    };

    void OpenDetailSubmenu(CCSPlayerController* player, const std::string& zoneId, DetailSub sub);
    void PopulateDetailSubmenuPage(IBaseMenu* page, int slot, const std::string& zoneId, DetailSub sub, HudBridge::MenuBuilder* builder = nullptr);
    void PopulateFacesPage(IBaseMenu* page, int slot, const std::string& zoneId);
    void PopulateMovePage(IBaseMenu* page, int slot, const std::string& zoneId);
    void PopulateSpawnsPage(IBaseMenu* page, int slot);
    void PopulateTrashPage(IBaseMenu* page, int slot);
    void PopulateLinksPage(IBaseMenu* page, int slot, const std::string& zoneId);
    void PopulateLayersPhasePage(IBaseMenu* page, int slot);
    void OpenDrawMenu(CCSPlayerController* player);
    void OpenLinkAddTriggerMenu(CCSPlayerController* player, const std::string& zoneId);
    void OpenLinkAddActionMenu(CCSPlayerController* player, const std::string& zoneId, ZoneLinkTrigger trigger);
    void OpenLinkAddTargetMenu(CCSPlayerController* player, const std::string& zoneId, ZoneLinkTrigger trigger, ZoneLinkAction action);

    bool IsAdmin(CCSPlayerController* player) const;
    std::string Tr(int slot, const char* key, const char* fallback) const;
    float GetNudgeStep(int slot) const;
    void CycleNudgeStep(int slot);
    void AcquireSoftLock(int slot, const std::string& zoneId);
    void ReleaseSoftLocksForSlot(int slot);
    int GetSoftLockOwner(const std::string& zoneId) const;
    void ForceReleaseSoftLock(const std::string& zoneId);

    bool MutateZone(
        CCSPlayerController* actor,
        const std::string& zoneId,
        const std::string& actionName,
        const std::function<void(ZoneDefinition&)>& mutator,
        bool allowWhenLocked = false);

    void CommitDocChange(CCSPlayerController* actor, const std::string& action, const std::string& target);

    static const char* ShapeLabel(ZoneShape s);
    static const char* TeamLabel(ZoneTeam t);
    static const char* OneWayLabel(OneWayMode m);
    static const char* BorderStyleLabel(ZoneBorderStyle s);
    static const char* ForceFieldLabel(ZoneForceFieldKind k);
    static const char* RaceRoleLabel(ZoneRaceRole r);
    static const char* VoiceLabel(ZoneVoiceMode v);
    static const char* LinkTriggerLabel(ZoneLinkTrigger t);
    static const char* LinkActionLabel(ZoneLinkAction a);

    ZoneStore* m_store = nullptr;
    ZoneEngine* m_engine = nullptr;
    DrawingStudio* m_studio = nullptr;
    HudBridge* m_hud = nullptr;
    PromptCallback m_promptFn;
    AdminCheckCallback m_adminCheckFn;

    std::unordered_set<int> m_persistentBorders;
    std::unordered_map<int, std::string> m_highlightedZones;
    std::unordered_map<int, float> m_nudgeStep;
    mutable std::unordered_map<std::string, int> m_zoneSoftLocks;
};

} // namespace s2m_zones
