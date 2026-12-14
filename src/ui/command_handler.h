#pragma once

#include "storage/zone_store.h"

#include <source2mod/ISource2ModCommands.h>
#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModTypes.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

class CCSPlayerController;

namespace s2m_zones
{

class DrawingStudio;
class HudBridge;
class ZoneEngine;
class ZoneMenus;

class CommandHandler
{
public:
    using TelemetryProvider = std::function<std::string()>;

    void Initialize(
        ZoneStore* store,
        ZoneEngine* engine,
        DrawingStudio* studio,
        HudBridge* hud,
        ZoneMenus* menus,
        TelemetryProvider telemetryFn = nullptr);

    void Load();
    void Unload();
    void OnLevelShutdown();
    void OnPlayerDisconnected(int slot);

    void BeginTextPrompt(
        int slot,
        const std::string& promptTitle,
        std::function<void(CCSPlayerController*, const std::string& input)> callback);

    bool HasBuilderAccess(CCSPlayerController* player) const;
    bool HasAdminAccess(CCSPlayerController* player) const;

private:
    void OnZonesCommand(const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post);
    void OnStuckCommand(const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post);
    void OnDuelCommand(const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post);
    void OnRaceTopCommand(const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post);

    HookReturn<void> OnPlayerChat(PlayerChatContext& ctx, bool post);

    void Reply(const Source2ModCommandContext& ctx, const std::string& msg) const;
    void PrintHelp(const Source2ModCommandContext& ctx) const;

    ZoneStore* m_store = nullptr;
    ZoneEngine* m_engine = nullptr;
    DrawingStudio* m_studio = nullptr;
    HudBridge* m_hud = nullptr;
    ZoneMenus* m_menus = nullptr;
    TelemetryProvider m_telemetryFn;

    std::vector<Source2ModCommandId> m_cmdIds;
    Source2ModHookId m_hPlayerChat = 0;

    std::unordered_map<uint64_t, bool> m_guestBuilders;
    std::unordered_map<int, std::function<void(CCSPlayerController*, const std::string&)>> m_pendingPrompts;
};

} // namespace s2m_zones
