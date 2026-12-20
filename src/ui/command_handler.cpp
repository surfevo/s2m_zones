#include "command_handler.h"
#include "core/zone_geometry.h"
#include "core/zone_validator.h"
#include "runtime/zone_engine.h"
#include "runtime/zone_renderer.h"
#include "studio/drawing_studio.h"
#include "ui/hud_bridge.h"
#include "ui/zone_menus.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModHooks.h>
#include <source2mod/ISource2ModPermissions.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{

std::string ToLowerStr(std::string_view sv)
{
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string TrimStr(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
        s = s.substr(1, s.size() - 2);
    return s;
}

float SafeCurTime()
{
    CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
    return gv ? gv->curtime : 0.0f;
}

bool ContainsICase(std::string_view hay, std::string_view needle)
{
    return ToLowerStr(hay).find(ToLowerStr(needle)) != std::string::npos;
}

} // namespace

void CommandHandler::Initialize(
    ZoneStore* store,
    ZoneEngine* engine,
    DrawingStudio* studio,
    HudBridge* hud,
    ZoneMenus* menus,
    TelemetryProvider telemetryFn)
{
    m_store = store;
    m_engine = engine;
    m_studio = studio;
    m_hud = hud;
    m_menus = menus;
    m_telemetryFn = std::move(telemetryFn);
}

void CommandHandler::Load()
{
    if (g_pSource2ModCommands && m_cmdIds.empty())
    {
        auto reg = [&](const char* name, auto fn) {
            const auto id = g_pSource2ModCommands->RegisterConCommand(name, fn, nullptr);
            if (id != 0) m_cmdIds.push_back(id);
        };

        auto zonesFn = [this](const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post) {
            OnZonesCommand(ctx, args, post);
        };
        reg("s2m_zones", zonesFn);
        reg("zones", zonesFn);
        reg("zone", zonesFn);
        reg("zn", zonesFn);
        reg("bolge", zonesFn);

        auto stuckFn = [this](const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post) {
            OnStuckCommand(ctx, args, post);
        };
        reg("stuck", stuckFn);
        reg("unstuck", stuckFn);

        auto duelFn = [this](const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post) {
            OnDuelCommand(ctx, args, post);
        };
        reg("duel", duelFn);
        reg("duello", duelFn);

        auto topFn = [this](const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post) {
            OnRaceTopCommand(ctx, args, post);
        };
        reg("ztop", topFn);
        reg("pb", topFn);
    }

    if (g_pSource2ModHooks && m_hPlayerChat == 0)
    {
        m_hPlayerChat = g_pSource2ModHooks->Hook(
            HookPoint::PlayerChat,
            HookTarget::All(),
            [this](PlayerChatContext& ctx, bool post) { return OnPlayerChat(ctx, post); },
            false);
    }
}

void CommandHandler::Unload()
{
    if (g_pSource2ModCommands)
    {
        for (const auto id : m_cmdIds)
            g_pSource2ModCommands->UnregisterConCommand(id);
    }
    m_cmdIds.clear();

    if (g_pSource2ModHooks && m_hPlayerChat != 0)
    {
        g_pSource2ModHooks->Unhook(m_hPlayerChat);
        m_hPlayerChat = 0;
    }

    m_pendingPrompts.clear();
    m_guestBuilders.clear();
}

void CommandHandler::OnLevelShutdown()
{
    m_pendingPrompts.clear();
}

void CommandHandler::OnPlayerDisconnected(int slot)
{
    m_pendingPrompts.erase(slot);
}

void CommandHandler::BeginTextPrompt(
    int slot,
    const std::string& promptTitle,
    std::function<void(CCSPlayerController*, const std::string& input)> callback)
{
    m_pendingPrompts[slot] = std::move(callback);
    if (m_hud)
    {
        m_hud->SendChat(slot, promptTitle + " (!cancel)");
    }
}

bool CommandHandler::HasAdminAccess(CCSPlayerController* player) const
{
    if (!player) return true; // server console
    if (m_store && !m_store->Config().requirePermission) return true;
    if (!g_pSource2ModPermissions) return false;
    const CPlayerSlot pSlot = player->GetPlayerSlot();
    if (g_pSource2ModPermissions->PlayerHasPermission(pSlot, "zones.admin"))
        return true;
    if (m_store)
    {
        for (const auto& perm : m_store->Config().permissions)
        {
            if (perm != "zones.builder" && !perm.empty() &&
                g_pSource2ModPermissions->PlayerHasPermission(pSlot, perm.c_str()))
                return true;
        }
    }
    return false;
}

bool CommandHandler::HasBuilderAccess(CCSPlayerController* player) const
{
    if (!player) return true;
    if (HasAdminAccess(player)) return true;
    const uint64_t sid = player->GetSteamID();
    if (sid != 0 && m_guestBuilders.count(sid) > 0) return true;
    if (g_pSource2ModPermissions &&
        g_pSource2ModPermissions->PlayerHasPermission(player->GetPlayerSlot(), "zones.builder"))
    {
        return true;
    }
    return false;
}

void CommandHandler::Reply(const Source2ModCommandContext& ctx, const std::string& msg) const
{
    const std::string prefix = (m_store && !m_store->Config().chatPrefix.empty()) ? m_store->Config().chatPrefix : "[Zones]";
    if (ctx.GetPlayerSlot().Get() >= 0 && ctx.IsFromChat() && m_hud)
    {
        m_hud->SendChat(ctx.GetPlayerSlot().Get(), msg);
        return;
    }
    REPLY_TO_COMMAND(ctx, "%s %s", prefix.c_str(), msg.c_str());
}

void CommandHandler::PrintHelp(const Source2ModCommandContext& ctx) const
{
    Reply(ctx, "Usage: !zones [draw <box|cyl|sphere|poly> [name] | quickbox [name] | grab <id> | inspect | clone <id> | mirror <id> [x|y] | list | tp <id> | del <id> | toggle <id> | validate | draft [on|publish|discard|restore] | undo | redo | trash | restore <tid> | profile [name] | layer [name] [on|off] | phase [name|clear] | preset <id> <pid> | testmode | floorsnap | borders | guest <name> [off] | clean | export | reload | diag]");
}

HookReturn<void> CommandHandler::OnPlayerChat(PlayerChatContext& ctx, bool post)
{
    if (post || !ctx.controller) return Action::Ignore;
    const int slot = ctx.controller->GetPlayerSlot().Get();
    auto it = m_pendingPrompts.find(slot);
    if (it == m_pendingPrompts.end()) return Action::Ignore;

    auto cb = std::move(it->second);
    m_pendingPrompts.erase(it);

    const std::string val = TrimStr(ctx.message ? ctx.message : "");
    const std::string low = ToLowerStr(val);
    if (low == "!cancel" || low == "!iptal" || low == "/cancel" || low == "/iptal")
    {
        if (m_hud) m_hud->SendChat(slot, m_hud->Translate(slot, "zones.cancelled"));
        return Action::Supersede;
    }

    if (cb) cb(ctx.controller, val);
    return Action::Supersede;
}

void CommandHandler::OnZonesCommand(const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post)
{
    if (post) return;
    const int slot = ctx.GetPlayerSlot().Get();
    CCSPlayerController* player = (slot >= 0) ? CBasePlayerController::FromSlot(slot) : nullptr;

    if (!HasBuilderAccess(player))
    {
        Reply(ctx, m_hud ? m_hud->Translate(slot, "zones.no_permission") : "No permission.");
        return;
    }

    if (args.ArgC() <= 1)
    {
        if (!player)
        {
            PrintHelp(ctx);
            return;
        }
        if (m_menus) m_menus->OpenMainMenu(player);
        return;
    }

    const std::string sub = ToLowerStr(args.Arg(1));
    const std::string actorName = player && player->GetPlayerName() ? player->GetPlayerName() : "Console";
    const uint64_t actorSid = player ? player->GetSteamID() : 0ULL;

    if (sub == "help" || sub == "?")
    {
        PrintHelp(ctx);
        return;
    }

    if (sub == "list")
    {
        const auto& zones = m_store->EditableDocument().zones;
        Reply(ctx, "Zones (" + std::to_string(zones.size()) + "):");
        for (const auto& z : zones)
        {
            Reply(ctx, " - " + z.name + " [" + z.id + "] P" + std::to_string(z.priority) + (z.enabled ? " ON" : " OFF"));
        }
        return;
    }

    if (sub == "validate")
    {
        const auto issues = ZoneValidator::ValidateDocument(m_store->EditableDocument(), m_store->Config().maxBeamBudget);
        if (issues.empty())
        {
            Reply(ctx, "Validator: 0 issues found.");
        }
        else
        {
            Reply(ctx, "Validator found " + std::to_string(issues.size()) + " issue(s):");
            for (const auto& iss : issues)
            {
                Reply(ctx, std::string(iss.severity == ValidationSeverity::Error ? "[ERR] " : "[WARN] ") +
                               iss.zoneName + ": " + iss.message);
            }
        }
        return;
    }

    if (sub == "reload")
    {
        if (!HasAdminAccess(player)) { Reply(ctx, "Requires zones.admin."); return; }
        m_store->LoadConfig();
        m_store->LoadPresets();
        m_store->LoadMap(m_store->CurrentMap(), m_store->ActiveProfile());
        m_store->NotifyDocumentChanged();
        Reply(ctx, "Reloaded config, presets, and map zones.");
        return;
    }

    if (sub == "clean")
    {
        const int count = m_engine ? m_engine->CleanGroundWeapons() : 0;
        Reply(ctx, "Cleaned " + std::to_string(count) + " ground items inside EntityCleaner zones.");
        return;
    }

    if (sub == "diag")
    {
        const size_t zCount = m_store->EditableDocument().zones.size();
        const size_t beams = m_engine ? static_cast<size_t>(m_engine->Renderer().TotalManagedBeams()) : 0;
        Reply(ctx, "Diag: map=" + m_store->CurrentMap() + " profile=" + m_store->ActiveProfile() +
                       " phase=" + (m_store->EditableDocument().activePhaseId.empty() ? "none" : m_store->EditableDocument().activePhaseId) +
                       " draft=" + (m_store->IsDraftMode() ? "ON" : "OFF") +
                       " zones=" + std::to_string(zCount) + " beams=" + std::to_string(beams));
        return;
    }

    if (sub == "export")
    {
        if (!HasAdminAccess(player)) { Reply(ctx, "Requires zones.admin."); return; }
        const std::string json = m_telemetryFn ? m_telemetryFn() : "{}";
        constexpr size_t kChunk = 768;
        for (size_t off = 0; off < json.size(); off += kChunk)
        {
            const std::string chunk = json.substr(off, kChunk);
            REPLY_TO_COMMAND(ctx, "%s", chunk.c_str());
        }
        if (player && ctx.IsFromChat() && m_hud)
        {
            m_hud->SendChat(slot, "Exported telemetry JSON to console (" + std::to_string(json.size()) + " bytes).");
        }
        return;
    }

    if (sub == "layer")
    {
        if (args.ArgC() < 3)
        {
            const auto& layers = m_store->EditableDocument().activeLayers;
            if (layers.empty())
            {
                Reply(ctx, "Active layers: (none)");
            }
            else
            {
                std::string joined;
                for (size_t i = 0; i < layers.size(); ++i)
                {
                    if (i > 0) joined += ", ";
                    joined += layers[i];
                }
                Reply(ctx, "Active layers: " + joined);
            }
            return;
        }
        if (!HasAdminAccess(player)) { Reply(ctx, "Requires zones.admin."); return; }
        const std::string layerName = TrimStr(args.Arg(2));
        if (layerName.empty()) { Reply(ctx, "Invalid layer name."); return; }
        const std::string mode = args.ArgC() >= 4 ? ToLowerStr(args.Arg(3)) : "toggle";

        m_store->PushUndo(actorName, actorSid, "Layer", layerName);
        auto& layers = m_store->EditableDocumentMut().activeLayers;
        auto it = std::find_if(layers.begin(), layers.end(), [&](const std::string& s) {
            return ToLowerStr(s) == ToLowerStr(layerName);
        });
        bool enabledNow = false;
        if (mode == "on" || mode == "1" || mode == "true")
        {
            if (it == layers.end()) layers.push_back(layerName);
            enabledNow = true;
        }
        else if (mode == "off" || mode == "0" || mode == "false")
        {
            if (it != layers.end()) layers.erase(it);
            enabledNow = false;
        }
        else
        {
            if (it != layers.end()) { layers.erase(it); enabledNow = false; }
            else { layers.push_back(layerName); enabledNow = true; }
        }
        if (m_store->IsDraftMode()) m_store->SaveDraftAutoSave();
        else m_store->Save(true);
        m_store->NotifyDocumentChanged();
        Reply(ctx, "Layer '" + layerName + "' " + (enabledNow ? "ENABLED." : "DISABLED."));
        return;
    }

    if (sub == "phase")
    {
        if (args.ArgC() < 3)
        {
            const auto& ph = m_store->EditableDocument().activePhaseId;
            Reply(ctx, "Active phase: " + (ph.empty() ? std::string("(none)") : ph));
            return;
        }
        if (!HasAdminAccess(player)) { Reply(ctx, "Requires zones.admin."); return; }
        const std::string val = TrimStr(args.Arg(2));
        const std::string lowVal = ToLowerStr(val);
        m_store->PushUndo(actorName, actorSid, "Phase", val);
        if (lowVal == "clear" || lowVal == "none" || lowVal == "off")
            m_store->EditableDocumentMut().activePhaseId.clear();
        else
            m_store->EditableDocumentMut().activePhaseId = val;
        if (m_store->IsDraftMode()) m_store->SaveDraftAutoSave();
        else m_store->Save(true);
        m_store->NotifyDocumentChanged();
        const auto& active = m_store->EditableDocument().activePhaseId;
        Reply(ctx, "Active phase set to: " + (active.empty() ? std::string("(none)") : active));
        return;
    }

    if (sub == "clone" && args.ArgC() >= 3)
    {
        const ZoneDefinition* found = m_store->FindZone(args.Arg(2), true);
        if (!found) { Reply(ctx, "Zone not found."); return; }
        ZoneDefinition copy = *found;
        copy.id = m_store->GenerateUniqueId();
        copy.name = m_store->NextFreeZoneName(found->name + "_Copy");
        copy.locked = false;
        ZoneGeometry::Offset(copy, 32.0f, 0.0f, 0.0f);
        m_store->PushUndo(actorName, actorSid, "CloneZone", copy.name);
        m_store->EditableDocumentMut().zones.push_back(copy);
        if (m_store->IsDraftMode()) m_store->SaveDraftAutoSave();
        else m_store->Save(true);
        m_store->NotifyDocumentChanged();
        if (player && m_menus) m_menus->SetHighlightedZone(slot, copy.id);
        Reply(ctx, "Cloned zone '" + found->name + "' -> '" + copy.name + "' [" + copy.id + "] (+32u X).");
        return;
    }

    if (sub == "undo")
    {
        const bool ok = m_store->Undo();
        if (ok) { m_store->NotifyDocumentChanged(); }
        Reply(ctx, ok ? "Undo applied." : "Nothing to undo.");
        return;
    }

    if (sub == "redo")
    {
        const bool ok = m_store->Redo();
        if (ok) { m_store->NotifyDocumentChanged(); }
        Reply(ctx, ok ? "Redo applied." : "Nothing to redo.");
        return;
    }

    if (sub == "trash")
    {
        const auto& list = m_store->ListTrash();
        Reply(ctx, "Trash (" + std::to_string(list.size()) + "):");
        for (const auto& t : list)
        {
            Reply(ctx, " #" + std::to_string(t.trashId) + " " + t.zone.name + " (by " + t.deletedBy + ")");
        }
        return;
    }

    if (sub == "restore" && args.ArgC() >= 3)
    {
        const int tid = std::atoi(args.Arg(2));
        TrashZoneEntry restored;
        if (m_store->RestoreFromTrash(tid, actorName, actorSid, &restored))
        {
            if (m_store->IsDraftMode()) m_store->SaveDraftAutoSave();
            else m_store->Save(true);
            m_store->NotifyDocumentChanged();
            Reply(ctx, "Restored zone: " + restored.zone.name);
        }
        else
        {
            Reply(ctx, "Trash ID not found.");
        }
        return;
    }

    if (sub == "draft")
    {
        const std::string mode = args.ArgC() >= 3 ? ToLowerStr(args.Arg(2)) : "";
        if (mode == "publish")
        {
            if (!HasAdminAccess(player)) { Reply(ctx, "Requires zones.admin."); return; }
            Reply(ctx, m_store->PublishDraft(actorName, actorSid) ? "Draft published." : "Not in draft mode.");
        }
        else if (mode == "discard")
        {
            const bool ok = m_store->DiscardDraft();
            if (ok) m_store->NotifyDocumentChanged();
            Reply(ctx, ok ? "Draft discarded." : "Not in draft mode.");
        }
        else if (mode == "restore")
        {
            const bool ok = m_store->RestoreDraftAutoSave(actorName, actorSid);
            if (ok) m_store->NotifyDocumentChanged();
            Reply(ctx, ok ? "Draft auto-save restored." : "No draft auto-save found.");
        }
        else
        {
            m_store->BeginDraft();
            Reply(ctx, "Draft mode enabled.");
        }
        return;
    }

    if (sub == "profile")
    {
        if (args.ArgC() >= 3)
        {
            if (!HasAdminAccess(player)) { Reply(ctx, "Requires zones.admin."); return; }
            m_store->LoadMap(m_store->CurrentMap(), args.Arg(2));
            m_store->NotifyDocumentChanged();
            Reply(ctx, "Switched to profile: " + m_store->ActiveProfile());
        }
        else
        {
            Reply(ctx, "Active profile: " + m_store->ActiveProfile());
        }
        return;
    }

    if (sub == "guest" && args.ArgC() >= 3)
    {
        if (!HasAdminAccess(player)) { Reply(ctx, "Requires zones.admin."); return; }
        const std::string target = args.Arg(2);
        const bool revoke = (args.ArgC() >= 4 && ToLowerStr(args.Arg(3)) == "off");
        CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
        const int maxClients = gv ? gv->maxClients : 64;
        int matched = 0;
        for (int s = 0; s < maxClients; ++s)
        {
            CCSPlayerController* tp = CBasePlayerController::FromSlot(s);
            if (!tp || tp->IsBot() || !tp->IsConnected()) continue;
            const std::string name = tp->GetPlayerName() ? tp->GetPlayerName() : "";
            const std::string sidStr = std::to_string(tp->GetSteamID());
            if (ContainsICase(name, target) || sidStr == target)
            {
                if (revoke) m_guestBuilders.erase(tp->GetSteamID());
                else m_guestBuilders[tp->GetSteamID()] = true;
                ++matched;
            }
        }
        Reply(ctx, matched > 0 ? (revoke ? "Revoked Guest Builder." : "Granted Guest Builder.") : "Target player not found.");
        return;
    }

    if (sub == "del" && args.ArgC() >= 3)
    {
        const ZoneDefinition* found = m_store->FindZone(args.Arg(2), true);
        if (!found) { Reply(ctx, "Zone not found."); return; }
        if (found->locked) { Reply(ctx, "Zone is locked. Unlock it before deleting."); return; }
        const ZoneDefinition copy = *found;
        m_store->PushUndo(actorName, actorSid, "DeleteZone", copy.name);
        m_store->PushTrashZone(copy, actorName);
        auto& vec = m_store->EditableDocumentMut().zones;
        vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const ZoneDefinition& z) { return z.id == copy.id; }), vec.end());
        if (m_store->IsDraftMode()) m_store->SaveDraftAutoSave();
        else m_store->Save(true);
        m_store->NotifyDocumentChanged();
        Reply(ctx, "Deleted zone: " + copy.name);
        return;
    }

    if (sub == "toggle" && args.ArgC() >= 3)
    {
        ZoneDefinition* found = m_store->FindZone(args.Arg(2), true);
        if (!found) { Reply(ctx, "Zone not found."); return; }
        if (found->locked) { Reply(ctx, "Zone is locked. Unlock it before modifying."); return; }
        const std::string zname = found->name;
        const std::string zid = found->id;
        m_store->PushUndo(actorName, actorSid, "Toggle", zname);
        found = m_store->FindZone(zid, true);
        if (found) found->enabled = !found->enabled;
        if (m_store->IsDraftMode()) m_store->SaveDraftAutoSave();
        else m_store->Save(true);
        m_store->NotifyDocumentChanged();
        Reply(ctx, zname + (found && found->enabled ? " enabled." : " disabled."));
        return;
    }

    if (sub == "preset" && args.ArgC() >= 4)
    {
        ZoneDefinition* found = m_store->FindZone(args.Arg(2), true);
        if (!found) { Reply(ctx, "Zone not found."); return; }
        if (found->locked) { Reply(ctx, "Zone is locked. Unlock it before applying a preset."); return; }
        const std::string zid = found->id;
        m_store->PushUndo(actorName, actorSid, "Preset", found->name);
        found = m_store->FindZone(zid, true);
        if (found && m_store->ApplyPresetToZone(args.Arg(3), *found))
        {
            if (m_store->IsDraftMode()) m_store->SaveDraftAutoSave();
            else m_store->Save(true);
            m_store->NotifyDocumentChanged();
            Reply(ctx, "Applied preset " + std::string(args.Arg(3)) + " to " + found->name);
        }
        else
        {
            Reply(ctx, "Preset not found.");
        }
        return;
    }

    // Player-only commands below
    if (!player)
    {
        Reply(ctx, "This subcommand must be run by an in-game player.");
        return;
    }

    if (sub == "borders")
    {
        if (m_menus) m_menus->TogglePersistentBorders(player);
        return;
    }

    if (sub == "testmode")
    {
        if (m_studio) m_studio->ToggleAdminTestMode(player);
        return;
    }

    if (sub == "floorsnap")
    {
        if (m_studio) m_studio->ToggleFloorSnap(player);
        return;
    }

    if (sub == "inspect" || sub == "look")
    {
        if (!m_studio || !m_engine) return;
        const ZoneDefinition* looked = m_studio->InspectLookedZone(player, *m_engine);
        if (looked && m_menus)
        {
            m_menus->SetHighlightedZone(slot, looked->id);
            m_menus->OpenZoneDetailMenu(player, looked->id);
        }
        return;
    }

    if (sub == "quickbox")
    {
        const std::string prefix = args.ArgC() >= 3 ? args.Arg(2) : "Zone";
        if (m_menus) m_menus->QuickCreateBoxAtPlayer(player, prefix);
        return;
    }

    if (sub == "draw")
    {
        const std::string sType = args.ArgC() >= 3 ? ToLowerStr(args.Arg(2)) : "box";
        ZoneShape shape = ZoneShape::Box;
        if (sType == "cyl" || sType == "cylinder") shape = ZoneShape::Cylinder;
        else if (sType == "sphere") shape = ZoneShape::Sphere;
        else if (sType == "poly" || sType == "polygon") shape = ZoneShape::Polygon;

        const std::string zname = args.ArgC() >= 4 ? args.Arg(3) : m_store->NextFreeZoneName("Zone");
        CHandle<CCSPlayerController> hPlayer = player->GetHandle();
        m_studio->StartZoneDraw(player, zname, shape, [this, hPlayer, actorName](const ZoneDefinition& created) {
            CCSPlayerController* pl = hPlayer.Get();
            const uint64_t sid = pl ? pl->GetSteamID() : 0ULL;
            m_store->PushUndo(actorName, sid, "DrawZone", created.name);
            m_store->EditableDocumentMut().zones.push_back(created);
            if (m_store->IsDraftMode()) m_store->SaveDraftAutoSave();
            else m_store->Save(true);
            m_store->NotifyDocumentChanged();
            if (pl && m_menus) m_menus->OpenZoneDetailMenu(pl, created.id);
        });
        return;
    }

    if (sub == "grab" && args.ArgC() >= 3)
    {
        const ZoneDefinition* found = m_store->FindZone(args.Arg(2), true);
        if (!found) { Reply(ctx, "Zone not found."); return; }
        CHandle<CCSPlayerController> hPlayer = player->GetHandle();
        m_studio->StartLiveFaceGrab(player, found->id, [this, hPlayer](const std::string& zid) {
            if (CCSPlayerController* pl = hPlayer.Get(); pl && m_menus)
                m_menus->OpenZoneDetailMenu(pl, zid);
        });
        return;
    }

    if (sub == "mirror" && args.ArgC() >= 3)
    {
        const bool mirrorX = !(args.ArgC() >= 4 && ToLowerStr(args.Arg(3)) == "y");
        const bool pivotPlayer = (args.ArgC() >= 5 && ToLowerStr(args.Arg(4)) != "origin");
        m_studio->MirrorZone(player, args.Arg(2), mirrorX, pivotPlayer);
        return;
    }

    if (sub == "tp" && args.ArgC() >= 3)
    {
        const ZoneDefinition* found = m_store->FindZone(args.Arg(2), true);
        if (!found) { Reply(ctx, "Zone not found."); return; }
        const Vec3 c = ZoneGeometry::GetCenter(*found);
        m_engine->MarkExemptTeleport(slot);
        m_engine->Push().RequestTeleport(slot, Vec3{c.x, c.y, found->mins.z + 8.0f}, {});
        Reply(ctx, "Teleported to " + found->name);
        return;
    }

    PrintHelp(ctx);
}

void CommandHandler::OnStuckCommand(const Source2ModCommandContext& ctx, const Source2ModCommandArgs&, bool post)
{
    if (post || !m_engine) return;
    CCSPlayerController* p = CBasePlayerController::FromSlot(ctx.GetPlayerSlot());
    if (!p) return;
    m_engine->Modes().TryUnstuckPlayer(p, SafeCurTime());
}

void CommandHandler::OnDuelCommand(const Source2ModCommandContext& ctx, const Source2ModCommandArgs&, bool post)
{
    if (post || !m_engine) return;
    CCSPlayerController* p = CBasePlayerController::FromSlot(ctx.GetPlayerSlot());
    if (!p) return;
    m_engine->Modes().JoinDuelQueue(p, SafeCurTime());
}

void CommandHandler::OnRaceTopCommand(const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post)
{
    if (post || !m_store) return;
    const std::string courseFilter = args.ArgC() >= 2 ? ToLowerStr(args.Arg(1)) : "";
    std::vector<RaceRecordEntry> sorted = m_store->LiveDocument().raceRecords;
    if (!courseFilter.empty())
    {
        sorted.erase(
            std::remove_if(sorted.begin(), sorted.end(), [&](const RaceRecordEntry& r) {
                return ToLowerStr(r.courseId) != courseFilter;
            }),
            sorted.end());
    }
    std::sort(sorted.begin(), sorted.end(), [](const RaceRecordEntry& a, const RaceRecordEntry& b) {
        return a.bestSeconds < b.bestSeconds;
    });

    if (sorted.empty())
    {
        Reply(ctx, "No race records yet.");
        return;
    }

    Reply(ctx, "Top Race Records:");
    const size_t limit = std::min<size_t>(sorted.size(), 10);
    for (size_t i = 0; i < limit; ++i)
    {
        char buf[192];
        std::snprintf(buf, sizeof(buf), "#%zu [%s] %s - %.3fs (%.0f u/s)",
                      i + 1, sorted[i].courseId.c_str(), sorted[i].playerName.c_str(),
                      sorted[i].bestSeconds, sorted[i].peakSpeed);
        Reply(ctx, buf);
    }
}

} // namespace s2m_zones
