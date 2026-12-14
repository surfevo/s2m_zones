#pragma once

#include "core/zone_models.h"
#include "core/zone_types.h"
#include "runtime/runtime_callbacks.h"

#include <source2mod/ISource2ModMenus.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/ISource2ModTypes.h>

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
#include <customhudmanager/ICustomhudManager.h>
#endif

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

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
    void OnLevelShutdown();

    void OnClientDisconnected(int slot);
    void OnTick(); // Safely retires closed menus outside option callbacks

    bool HasCustomhud() const;
    bool IsAnyMenuOpen(int slot) const;

    RuntimeNotifier MakeNotifier();

    std::string Translate(int slot, const char* key) const;
    std::string TranslateOrDefault(int slot, const char* key, const char* fallback) const;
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
    void SendScreenShake(int slot, float amplitude, float frequency, float duration) const;

    // Hybrid Panorama HudMenu + CenterHtmlMenu fallback ownership & opening
    struct MenuBuilder
    {
        IBaseMenu* root = nullptr;
        std::vector<std::unique_ptr<IBaseMenu>> owned;
        std::function<void(CCSPlayerController*, MenuEndReason)> onEnd;

        IBaseMenu* AddPage(int slot, const HudBridge& bridge, const std::string& title);
    };

    MenuBuilder BeginMenu(int slot, const std::string& title);
    void OpenMenu(CCSPlayerController* player, MenuBuilder&& builder);
    void ClosePlayerMenu(CCSPlayerController* player);

    // Rebuilds a page of the currently active menu on NextFrame WITHOUT closing or resetting page!
    void RefreshActiveMenuInPlace(
        int slot,
        IBaseMenu* targetPage,
        std::function<void(IBaseMenu*)> rebuilder);

    uint64_t GetActiveMenuGeneration(int slot) const;

    static std::string SanitizeHtml(const std::string& s);

private:
    struct ActiveSlotMenu
    {
        uint64_t generation = 0;
        std::vector<std::unique_ptr<IBaseMenu>> owned;
        bool isCenterHtml = false;
    };

    void AcquireCustomhud();
    void LoadTranslations();
    void RetireMenuIfGeneration(int slot, uint64_t gen);
    void PrepareCenterHtmlMenu(CenterHtmlMenu* menu) const;
    std::unique_ptr<IBaseMenu> CreateMenuInstance(int slot, const std::string& title) const;

    const PluginConfig* m_config = nullptr;

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    ICustomhudManager* m_customhud = nullptr;
    PluginId m_customhudPluginId = -1;
#endif

    uint64_t m_nextMenuGen = 1;
    std::unordered_map<int, ActiveSlotMenu> m_activeMenus;
    std::vector<std::vector<std::unique_ptr<IBaseMenu>>> m_retiredMenus;
    std::vector<std::vector<std::unique_ptr<IBaseMenu>>> m_retiredPrev;
    mutable std::unordered_map<int, double> m_lastTimerPrintAt;
};

} // namespace s2m_zones
