#include "plugin.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModMaps.h>
#include <source2mod/ISource2ModPaths.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>

#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

S2MZonesPlugin g_Plugin;
SOURCE2MOD_EXPOSE(g_Plugin);

namespace
{
std::string ResolveConfigRootDir()
{
    if (g_pSource2ModPaths && PLUGIN_CONFIG_DIR())
        return PLUGIN_CONFIG_DIR();
    if (g_pSource2ModPaths && SOURCE2MOD_CONFIGS_DIR())
        return (fs::path(SOURCE2MOD_CONFIGS_DIR()) / "s2m_zones").string();
    return "addons/source2mod/configs/s2m_zones";
}
} // namespace

bool S2MZonesPlugin::Load(ISource2ModAPI* api, char* error, size_t maxlen, bool late)
{
    SOURCE2MOD_SAVEVARS();
    (void)error;
    (void)maxlen;

    api->AddListener(this);

    m_store.Initialize(ResolveConfigRootDir());
    m_hud.Initialize(&m_store.Config());
    m_hud.Load();

    m_publicApi.Initialize(&m_store, &m_engine);
    m_publicApi.Load();

    auto notifier = m_hud.MakeNotifier();
    m_engine.Initialize(&m_store, notifier, m_publicApi.MakeCallbacks());
    m_studio.Initialize(&m_store, &m_engine.Renderer(), notifier);

    m_menus.Initialize(
        &m_store,
        &m_engine,
        &m_studio,
        &m_hud,
        [this](int slot, const std::string& title, std::function<void(CCSPlayerController*, const std::string&)> cb) {
            m_commands.BeginTextPrompt(slot, title, std::move(cb));
        },
        [this](CCSPlayerController* p) {
            return m_commands.HasAdminAccess(p);
        });

    m_commands.Initialize(
        &m_store,
        &m_engine,
        &m_studio,
        &m_hud,
        &m_menus,
        [this]() { return m_publicApi.BuildTelemetryJson(); });

    m_engine.SetAdminViewerProvider([this]() { return m_menus.GetAdminViewerSlots(); });
    m_engine.SetHighlightedZonesProvider([this]() { return m_menus.GetHighlightedZones(); });
    m_engine.SetAdminTestModeProvider([this](int slot) { return m_studio.IsAdminTestMode(slot); });
    m_engine.SetStudioTickCallback([this](float now) {
        m_studio.OnTick(now);
        m_hud.OnTick();
    });

    m_engine.Load();
    m_studio.Load();
    m_commands.Load();

    if (g_pSource2ModHooks && m_hDisconnect == 0)
    {
        m_hDisconnect = g_pSource2ModHooks->Hook(
            HookPoint::ClientDisconnect,
            HookTarget::All(),
            [this](ClientDisconnectContext& ctx, bool post) { return OnClientDisconnect(ctx, post); },
            false);
    }

    if (late && g_pSource2ModMaps)
    {
        const char* curMap = g_pSource2ModMaps->GetCurrentMap();
        if (curMap && curMap[0] != '\0')
        {
            m_engine.OnMapLoaded(curMap);
        }
    }

    SOURCE2MOD_LOG("S2M Zones v%s loaded (config=%s).\n", GetVersion(), ResolveConfigRootDir().c_str());
    return true;
}

bool S2MZonesPlugin::Unload(char* error, size_t maxlen)
{
    (void)error;
    (void)maxlen;

    if (g_pSource2ModHooks && m_hDisconnect != 0)
    {
        g_pSource2ModHooks->Unhook(m_hDisconnect);
        m_hDisconnect = 0;
    }

    m_commands.Unload();
    m_studio.Unload();
    m_engine.Unload();
    m_publicApi.Unload();
    m_hud.Unload();
    if (!m_store.CurrentMap().empty())
        m_store.Save(false);
    return true;
}

void S2MZonesPlugin::OnAllSource2ModPluginsLoaded()
{
    m_hud.OnAllPluginsLoaded();
}

void S2MZonesPlugin::OnPluginLoad(PluginId id, const char* pszName)
{
    m_hud.OnPluginLoad(id, pszName);
}

void S2MZonesPlugin::OnPluginUnload(PluginId id, const char*)
{
    m_hud.OnPluginUnload(id);
}

void S2MZonesPlugin::OnLevelInit(
    const char* pszMapName,
    const char*,
    const char*,
    const char*,
    bool,
    bool)
{
    if (pszMapName && pszMapName[0] != '\0')
    {
        m_engine.OnMapLoaded(pszMapName);
    }
}

void S2MZonesPlugin::OnLevelShutdown()
{
    m_commands.OnLevelShutdown();
    m_menus.OnLevelShutdown();
    m_studio.CancelAll();
    m_hud.OnLevelShutdown();
    m_engine.OnMapPreUnload();
}

void* S2MZonesPlugin::OnSource2ModQuery(const char* pszIface, int* pRet)
{
    if (pszIface &&
        (std::strcmp(pszIface, S2M_ZONES_API_INTERFACE) == 0 ||
         std::strcmp(pszIface, S2M_ZONES_API_V2_INTERFACE) == 0))
    {
        if (pRet) *pRet = SOURCE2MOD_IFACE_OK;
        return static_cast<s2m_zones::IZonesAPI*>(&m_publicApi);
    }
    if (pRet) *pRet = SOURCE2MOD_IFACE_FAILED;
    return nullptr;
}

HookReturn<void> S2MZonesPlugin::OnClientDisconnect(ClientDisconnectContext& ctx, bool post)
{
    if (post) return Action::Ignore;
    const int slot = ctx.slot.Get();
    m_commands.OnPlayerDisconnected(slot);
    m_menus.OnPlayerDisconnected(slot);
    m_studio.OnPlayerDisconnected(slot);
    m_engine.OnPlayerDisconnected(slot);
    m_hud.OnClientDisconnected(slot);
    return Action::Ignore;
}
