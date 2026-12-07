#pragma once

#include "core/zone_models.h"
#include "core/zone_types.h"
#include "runtime/runtime_callbacks.h"

#include <source2mod/ISource2ModCookies.h>
#include <source2mod/ISource2ModMenus.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/ISource2ModTypes.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
#include <customhudmanager/ICustomhudManager.h>
#endif

class CCSPlayerController;

namespace s2m_zones
{

class HudBridge
{
public:
    void Initialize(const PluginConfig* config);
    void Load();
    void Unload();

    void OnAllPluginsLoaded();
    void OnPluginLoad(PluginId id, const char* name);
    void OnPluginUnload(PluginId id);
    void OnClientDisconnected(int slot);
    void OnTick(); // Safely retires closed menus outside option callbacks

    bool HasCustomhud() const;
    bool IsHudEnabledForPlayer(int slot) const;
    bool ToggleHudOptOut(CCSPlayerController* player);

    RuntimeNotifier MakeNotifier();

    std::string Translate(int slot, const char* key) const;
    std::string Format(int slot, const char* key, const std::vector<std::string>& args) const;

    void SendChat(int slot, const std::string& msg) const;
    void BroadcastChat(const std::string& msg) const;
    void ShowToast(int slot, NotifyStyle style, const std::string& title, const std::string& text, float sec = 4.0f) const;
    void BroadcastToast(NotifyStyle style, const std::string& title, const std::string& text, float sec = 4.0f) const;

    void ShowZoneCard(int slot, const std::string& tag, const std::string& title, const std::string& sub, ColorRGBA col) const;
    void HideZoneCard(int slot) const;
    void ShowProgress(int slot, const std::string& label, const std::string& value, float progress, ColorRGBA col) const;
    void HideProgress(int slot) const;
    void ShowTimer(int slot, const std::string& tag, const std::string& timeStr, const std::string& sub) const;
    void HideTimer(int slot) const;
    void ShowCountdown(int slot, const std::string& text, float sec) const;
    void ShowPrompt(int slot, const std::string& key, const std::string& text, float progress = -1.0f) const;
    void HidePrompt(int slot) const;
    void HideAllHud(int slot) const;

    void SendScreenFade(int slot, ColorRGBA col, uint32_t durationMs, uint32_t holdMs) const;

    // Hybrid menu ownership & opening (HudMenu when CustomhudManager is loaded, CenterHtmlMenu fallback)
    struct MenuBuilder
    {
        IBaseMenu* root = nullptr;
        std::vector<std::unique_ptr<IBaseMenu>> owned;

        IBaseMenu* AddPage(int slot, const HudBridge& bridge, const std::string& title, bool freezeWhileOpen);
    };

    MenuBuilder BeginMenu(int slot, const std::string& title, bool freezeWhileOpen);
    void OpenMenu(CCSPlayerController* player, MenuBuilder&& builder);
    void ClosePlayerMenu(CCSPlayerController* player);

private:
    struct ActiveSlotMenu
    {
        uint64_t generation = 0;
        std::vector<std::unique_ptr<IBaseMenu>> owned;
    };

    void AcquireCustomhud();
    void LoadTranslations();
    std::unique_ptr<IBaseMenu> CreateMenuInstance(int slot, const std::string& title, bool freezeWhileOpen) const;

    const PluginConfig* m_config = nullptr;
    PluginId m_customhudPluginId = 0;
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    ICustomhudManager* m_customhud = nullptr;
#else
    void* m_customhud = nullptr;
#endif

    Source2ModCookieId m_hudOptOutCookie = 0;
    mutable std::unordered_map<int, bool> m_hudOptOutCache;

    uint64_t m_nextMenuGen = 1;
    std::unordered_map<int, ActiveSlotMenu> m_activeMenus;
    std::vector<std::vector<std::unique_ptr<IBaseMenu>>> m_retiredMenus;
    std::vector<std::vector<std::unique_ptr<IBaseMenu>>> m_retiredPrev;
    mutable std::unordered_map<int, double> m_lastTimerPrintAt;
};

} // namespace s2m_zones
