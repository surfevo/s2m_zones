#pragma once

#include "api/public_api.h"
#include "runtime/zone_engine.h"
#include "storage/zone_store.h"
#include "studio/drawing_studio.h"
#include "ui/command_handler.h"
#include "ui/hud_bridge.h"
#include "ui/zone_menus.h"

#include <source2mod/ISource2ModHookContexts.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/ISource2ModTypes.h>

class S2MZonesPlugin final : public ISource2ModPlugin, public ISource2ModListener
{
public:
    bool Load(ISource2ModAPI* api, char* error, size_t maxlen, bool late) override;
    bool Unload(char* error, size_t maxlen) override;

    const char* GetAuthor() override { return "Devrim"; }
    const char* GetName() override { return "S2M Zones"; }
    const char* GetDescription() override { return "Standalone C++20 Zone Studio, Rules, Modes & Dual Public API"; }
    const char* GetVersion() override { return "1.0.0"; }

    void OnAllSource2ModPluginsLoaded() override;
    void OnPluginLoad(PluginId id, const char* pszName) override;
    void OnPluginUnload(PluginId id, const char* pszName) override;
    void OnLevelInit(
        const char* pszMapName,
        const char* pszMapEntities,
        const char* pszOldLevel,
        const char* pszLandmarkName,
        bool bLoadGame,
        bool bBackground) override;
    void OnLevelShutdown() override;
    void* OnSource2ModQuery(const char* pszIface, int* pRet) override;

private:
    HookReturn<void> OnClientDisconnect(ClientDisconnectContext& ctx, bool post);

    s2m_zones::ZoneStore m_store;
    s2m_zones::HudBridge m_hud;
    s2m_zones::ZonesPublicApi m_publicApi;
    s2m_zones::ZoneEngine m_engine;
    s2m_zones::DrawingStudio m_studio;
    s2m_zones::ZoneMenus m_menus;
    s2m_zones::CommandHandler m_commands;

    Source2ModHookId m_hDisconnect = 0;
};
