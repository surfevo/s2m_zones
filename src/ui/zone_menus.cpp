#include "zone_menus.h"
#include "core/zone_geometry.h"
#include "core/zone_validator.h"
#include "runtime/zone_engine.h"
#include "runtime/zone_renderer.h"
#include "studio/drawing_studio.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>

#include <algorithm>
#include <cstdio>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{
std::string BoolTag(bool v) { return v ? "[ON]" : "[OFF]"; }

template <typename EnumT>
EnumT CycleEnum(EnumT v, int count)
{
    int next = (static_cast<int>(v) + 1) % count;
    return static_cast<EnumT>(next);
}

std::string PlayerActorName(CCSPlayerController* p)
{
    if (!p) return "Console";
    const char* n = p->GetPlayerName();
    return (n && n[0]) ? std::string(n) : "Admin";
}

uint64_t PlayerActorSteamId(CCSPlayerController* p)
{
    return p ? p->GetSteamID() : 0ULL;
}

std::string TruncateLabel(const std::string& s, size_t maxLen = 38)
{
    if (s.size() <= maxLen) return s;
    if (maxLen <= 3) return s.substr(0, maxLen);
    return s.substr(0, maxLen - 3) + "...";
}
} // namespace

void ZoneMenus::Initialize(
    ZoneStore* store,
    ZoneEngine* engine,
    DrawingStudio* studio,
    HudBridge* hud,
    PromptCallback promptFn)
{
    m_store = store;
    m_engine = engine;
    m_studio = studio;
    m_hud = hud;
    m_promptFn = std::move(promptFn);
}

void ZoneMenus::OnPlayerDisconnected(int slot)
{
    m_persistentBorders.erase(slot);
    m_highlightedZones.erase(slot);
    m_freezeWhileOpen.erase(slot);
}

bool ZoneMenus::TogglePersistentBorders(CCSPlayerController* player)
{
    if (!player) return false;
    const int slot = player->GetSlot();
    if (m_persistentBorders.count(slot))
    {
        m_persistentBorders.erase(slot);
        m_hud->SendChat(slot, m_hud->Translate(slot, "zones.borders_off"));
        return false;
    }
    m_persistentBorders.insert(slot);
    m_hud->SendChat(slot, m_hud->Translate(slot, "zones.borders_on"));
    return true;
}

bool ZoneMenus::IsFreezeWhileOpen(int slot) const
{
    if (auto it = m_freezeWhileOpen.find(slot); it != m_freezeWhileOpen.end())
        return it->second;
    return m_store ? m_store->Config().freezeWhileMenuOpen : false;
}

bool ZoneMenus::ToggleFreezeWhileOpen(CCSPlayerController* player)
{
    if (!player) return false;
    const int slot = player->GetSlot();
    const bool next = !IsFreezeWhileOpen(slot);
    m_freezeWhileOpen[slot] = next;
    return next;
}

void ZoneMenus::SetHighlightedZone(int slot, const std::string& zoneId)
{
    if (zoneId.empty())
        m_highlightedZones.erase(slot);
    else
        m_highlightedZones[slot] = zoneId;
}

void ZoneMenus::ClearHighlightedZone(int slot)
{
    m_highlightedZones.erase(slot);
}

std::unordered_set<int> ZoneMenus::GetAdminViewerSlots() const
{
    std::unordered_set<int> out = m_persistentBorders;
    if (m_studio)
    {
        for (int s : m_studio->ActiveSlots())
            out.insert(s);
    }
    return out;
}

std::unordered_set<std::string> ZoneMenus::GetHighlightedZones() const
{
    std::unordered_set<std::string> out;
    for (const auto& [slot, id] : m_highlightedZones)
    {
        (void)slot;
        if (!id.empty()) out.insert(id);
    }
    return out;
}

const char* ZoneMenus::ShapeLabel(ZoneShape s)
{
    switch (s)
    {
    case ZoneShape::Box: return "Box";
    case ZoneShape::Cylinder: return "Cylinder";
    case ZoneShape::Sphere: return "Sphere";
    case ZoneShape::Polygon: return "Polygon";
    default: return "?";
    }
}

const char* ZoneMenus::TeamLabel(ZoneTeam t)
{
    switch (t)
    {
    case ZoneTeam::T: return "T";
    case ZoneTeam::CT: return "CT";
    default: return "All";
    }
}

const char* ZoneMenus::OneWayLabel(OneWayMode m)
{
    switch (m)
    {
    case OneWayMode::AllowExitOnly: return "AllowExitOnly";
    case OneWayMode::AllowEnterOnly: return "AllowEnterOnly";
    default: return "None";
    }
}

const char* ZoneMenus::BorderStyleLabel(ZoneBorderStyle s)
{
    switch (s)
    {
    case ZoneBorderStyle::FloorOnly: return "FloorOnly";
    case ZoneBorderStyle::CornerPosts: return "CornerPosts";
    case ZoneBorderStyle::Pulse: return "Pulse";
    case ZoneBorderStyle::Rainbow: return "Rainbow";
    default: return "Wireframe";
    }
}

const char* ZoneMenus::ForceFieldLabel(ZoneForceFieldKind k)
{
    switch (k)
    {
    case ZoneForceFieldKind::Wind: return "Wind";
    case ZoneForceFieldKind::Conveyor: return "Conveyor";
    case ZoneForceFieldKind::Vortex: return "Vortex";
    case ZoneForceFieldKind::Repulsor: return "Repulsor";
    default: return "None";
    }
}

const char* ZoneMenus::RaceRoleLabel(ZoneRaceRole r)
{
    switch (r)
    {
    case ZoneRaceRole::Start: return "Start";
    case ZoneRaceRole::Checkpoint: return "Checkpoint";
    case ZoneRaceRole::Finish: return "Finish";
    default: return "None";
    }
}

const char* ZoneMenus::VoiceLabel(ZoneVoiceMode v)
{
    switch (v)
    {
    case ZoneVoiceMode::MuteAll: return "MuteAll";
    case ZoneVoiceMode::ZoneOnly: return "ZoneOnly";
    default: return "None";
    }
}

const char* ZoneMenus::LinkTriggerLabel(ZoneLinkTrigger t)
{
    switch (t)
    {
    case ZoneLinkTrigger::OnExit: return "OnExit";
    case ZoneLinkTrigger::OnCaptureT: return "OnCaptureT";
    case ZoneLinkTrigger::OnCaptureCT: return "OnCaptureCT";
    default: return "OnEnter";
    }
}

const char* ZoneMenus::LinkActionLabel(ZoneLinkAction a)
{
    switch (a)
    {
    case ZoneLinkAction::Disable: return "Disable";
    case ZoneLinkAction::Toggle: return "Toggle";
    case ZoneLinkAction::TimedEnable: return "TimedEnable";
    case ZoneLinkAction::TimedDisable: return "TimedDisable";
    case ZoneLinkAction::SetColor: return "SetColor";
    case ZoneLinkAction::ToggleBlockEntry: return "ToggleBlockEntry";
    default: return "Enable";
    }
}

bool ZoneMenus::QuickCreateBoxAtPlayer(CCSPlayerController* player, const std::string& namePrefix, const std::string& presetId)
{
    if (!player || !m_store) return false;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive()) return false;

    const Vector pos = pawn->GetAbsOrigin();
    m_store->PushUndo(PlayerActorName(player), PlayerActorSteamId(player), "QuickBox", namePrefix);

    ZoneDefinition z;
    z.id = m_store->GenerateUniqueId();
    z.name = m_store->NextFreeZoneName(namePrefix.empty() ? "Zone" : namePrefix);
    z.shape = ZoneShape::Box;
    z.showBorder = true;
    const float half = 96.0f;
    const float h = m_store->Config().defaultHeight;
    ZoneGeometry::ApplyBox(z, Vec3{pos.x - half, pos.y - half, pos.z}, Vec3{pos.x + half, pos.y + half, pos.z + h});
    if (!presetId.empty())
    {
        m_store->ApplyPresetToZone(presetId, z);
    }

    m_store->EditableDocumentMut().zones.push_back(z);
    if (m_store->IsDraftMode())
        m_store->SaveDraftAutoSave();
    else
        m_store->Save(true);
    m_store->NotifyDocumentChanged();

    m_hud->SendChat(player->GetSlot(), m_hud->Format(player->GetSlot(), "zones.created", {z.name, z.id}));
    OpenZoneDetailMenu(player, z.id);
    return true;
}

bool ZoneMenus::MutateZone(
    CCSPlayerController* actor,
    const std::string& zoneId,
    const std::string& actionName,
    const std::function<void(ZoneDefinition&)>& mutator)
{
    if (!m_store) return false;
    const ZoneDefinition* before = m_store->FindZone(zoneId, true);
    if (!before) return false;
    const std::string targetName = before->name;

    m_store->PushUndo(PlayerActorName(actor), PlayerActorSteamId(actor), actionName, targetName);
    ZoneDefinition* z = m_store->FindZone(zoneId, true);
    if (!z) return false;

    mutator(*z);
    ZoneGeometry::SyncEnvelope(*z);

    if (m_store->IsDraftMode())
        m_store->SaveDraftAutoSave();
    else
        m_store->Save(true);
    m_store->NotifyDocumentChanged();
    return true;
}

void ZoneMenus::CommitDocChange(CCSPlayerController* /*actor*/, const std::string& /*action*/, const std::string& /*target*/)
{
    if (!m_store) return;
    if (m_store->IsDraftMode())
        m_store->SaveDraftAutoSave();
    else
        m_store->Save(true);
    m_store->NotifyDocumentChanged();
}

void ZoneMenus::OpenMainMenu(CCSPlayerController* player)
{
    if (!player || !m_store || !m_hud) return;
    const int slot = player->GetSlot();
    const bool freeze = IsFreezeWhileOpen(slot);
    const std::string title = m_store->IsDraftMode()
        ? ("Zones Studio [DRAFT] (" + std::to_string(m_store->EditableDocument().zones.size()) + ")")
        : ("Zones Studio (" + std::to_string(m_store->EditableDocument().zones.size()) + ")");

    auto b = m_hud->BeginMenu(slot, title, freeze);

    b.root->AddMenuOption("Draw Zone (Aim)", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenDrawMenu(p);
    });
    b.root->AddMenuOption("Quick Box (192u)", [this](CCSPlayerController* p, ChatMenuOption&) {
        QuickCreateBoxAtPlayer(p);
    });
    b.root->AddMenuOption("Inspect Looked Zone", [this](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_studio || !m_engine) return;
        const ZoneDefinition* looked = m_studio->InspectLookedZone(p, *m_engine);
        if (looked)
        {
            SetHighlightedZone(p->GetSlot(), looked->id);
            OpenZoneDetailMenu(p, looked->id);
        }
        else
        {
            OpenMainMenu(p);
        }
    });
    b.root->AddMenuOption("Zones List (" + std::to_string(m_store->EditableDocument().zones.size()) + ")", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenZoneListMenu(p);
    });
    b.root->AddMenuOption("Presets (" + std::to_string(m_store->Presets().size()) + ")", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenPresetsMenu(p);
    });
    b.root->AddMenuOption("CustomSpawns (" + std::to_string(m_store->EditableDocument().spawns.size()) + ")", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenSpawnsMenu(p);
    });
    b.root->AddMenuOption("Zone Validator", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenValidatorMenu(p);
    });
    b.root->AddMenuOption("Studio Tools", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenStudioToolsMenu(p);
    });

    b.root->AddDynamicOption(
        [this](CCSPlayerController* p) {
            return std::string("Borders ") + BoolTag(p && IsPersistentBordersEnabled(p->GetSlot()));
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            TogglePersistentBorders(p);
        }).StayOnPage = true;
    b.root->AddDynamicOption(
        [this](CCSPlayerController* p) {
            return std::string("Test Mode ") + BoolTag(p && m_studio && m_studio->IsAdminTestMode(p->GetSlot()));
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (m_studio) m_studio->ToggleAdminTestMode(p);
        }).StayOnPage = true;
    b.root->AddDynamicOption(
        [this](CCSPlayerController* p) {
            return std::string("Floor Snap ") + BoolTag(p && m_studio && m_studio->IsFloorSnapEnabled(p->GetSlot()));
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (m_studio) m_studio->ToggleFloorSnap(p);
        }).StayOnPage = true;
    b.root->AddDynamicOption(
        [this](CCSPlayerController* p) {
            return std::string("Menu Freeze ") + BoolTag(p && IsFreezeWhileOpen(p->GetSlot()));
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            ToggleFreezeWhileOpen(p);
        }).StayOnPage = true;

    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenDrawMenu(CCSPlayerController* player)
{
    if (!player || !m_store || !m_studio) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Draw New Zone", IsFreezeWhileOpen(slot));

    auto startDraw = [this](CCSPlayerController* p, ZoneShape shape) {
        m_hud->ClosePlayerMenu(p);
        const std::string name = m_store->NextFreeZoneName("Zone");
        CHandle<CCSPlayerController> hPlayer = p->GetHandle();
        m_studio->StartZoneDraw(p, name, shape, [this, hPlayer](const ZoneDefinition& created) {
            CCSPlayerController* pl = hPlayer.Get();
            if (!pl) return;
            m_store->PushUndo(PlayerActorName(pl), PlayerActorSteamId(pl), "DrawZone", created.name);
            m_store->EditableDocumentMut().zones.push_back(created);
            CommitDocChange(pl, "DrawZone", created.name);
            OpenZoneDetailMenu(pl, created.id);
        });
    };

    b.root->AddMenuOption("Box (2 Corners)", [startDraw](CCSPlayerController* p, ChatMenuOption&) {
        startDraw(p, ZoneShape::Box);
    });
    b.root->AddMenuOption("Cylinder (Center+R)", [startDraw](CCSPlayerController* p, ChatMenuOption&) {
        startDraw(p, ZoneShape::Cylinder);
    });
    b.root->AddMenuOption("Sphere (Center+R)", [startDraw](CCSPlayerController* p, ChatMenuOption&) {
        startDraw(p, ZoneShape::Sphere);
    });
    b.root->AddMenuOption("Polygon (Multi-Pt)", [startDraw](CCSPlayerController* p, ChatMenuOption&) {
        startDraw(p, ZoneShape::Polygon);
    });
    b.root->AddMenuOption("Named Box Zone...", [this](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_promptFn) return;
        m_hud->ClosePlayerMenu(p);
        m_promptFn(p->GetSlot(), "Enter name for new Box zone (or !cancel):", [this](CCSPlayerController* pl, const std::string& val) {
            if (!pl || val.empty()) return;
            CHandle<CCSPlayerController> hPlayer = pl->GetHandle();
            m_studio->StartZoneDraw(pl, val, ZoneShape::Box, [this, hPlayer](const ZoneDefinition& created) {
                CCSPlayerController* owner = hPlayer.Get();
                if (!owner) return;
                m_store->PushUndo(PlayerActorName(owner), PlayerActorSteamId(owner), "DrawZone", created.name);
                m_store->EditableDocumentMut().zones.push_back(created);
                CommitDocChange(owner, "DrawZone", created.name);
                OpenZoneDetailMenu(owner, created.id);
            });
        });
    });
    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });

    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenZoneListMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    const auto& doc = m_store->EditableDocument();
    auto b = m_hud->BeginMenu(slot, "Zones List (" + std::to_string(doc.zones.size()) + ")", IsFreezeWhileOpen(slot));

    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });
    if (doc.zones.empty())
    {
        b.root->AddText("(No zones defined on this map)");
    }
    for (const auto& z : doc.zones)
    {
        const std::string id = z.id;
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%s %s [%s|P%d]", z.enabled ? "[ON]" : "[OFF]", TruncateLabel(z.name, 20).c_str(), ShapeLabel(z.shape), z.priority);
        b.root->AddMenuOption(buf, [this, id](CCSPlayerController* p, ChatMenuOption&) {
            SetHighlightedZone(p->GetSlot(), id);
            OpenZoneDetailMenu(p, id);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenPresetsMenu(CCSPlayerController* player, const std::string& applyTargetZoneId)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    const std::string title = applyTargetZoneId.empty() ? "Zone Presets (Create Box)" : "Apply Preset To Zone";
    auto b = m_hud->BeginMenu(slot, title, IsFreezeWhileOpen(slot));

    b.root->AddMenuOption("[Back]", [this, applyTargetZoneId](CCSPlayerController* p, ChatMenuOption&) {
        if (applyTargetZoneId.empty()) OpenMainMenu(p);
        else OpenZoneDetailMenu(p, applyTargetZoneId);
    });

    for (const auto& preset : m_store->Presets())
    {
        const std::string pid = preset.id;
        b.root->AddMenuOption(TruncateLabel(preset.displayName, 36), [this, pid, applyTargetZoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (applyTargetZoneId.empty())
            {
                QuickCreateBoxAtPlayer(p, pid, pid);
            }
            else
            {
                MutateZone(p, applyTargetZoneId, "ApplyPreset", [&](ZoneDefinition& z) {
                    m_store->ApplyPresetToZone(pid, z);
                });
                OpenZoneDetailMenu(p, applyTargetZoneId);
            }
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenSpawnsMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    auto& spawns = m_store->EditableDocument().spawns;
    auto b = m_hud->BeginMenu(slot, "CustomSpawns (" + std::to_string(spawns.size()) + ")", IsFreezeWhileOpen(slot));

    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });

    auto addSpawn = [this](CCSPlayerController* p, ZoneTeam team) {
        CCSPlayerPawn* pawn = p->GetPlayerPawn();
        if (!pawn) return;
        const Vector pos = pawn->GetAbsOrigin();
        const QAngle ang = pawn->GetAbsRotation();
        m_store->PushUndo(PlayerActorName(p), PlayerActorSteamId(p), "AddSpawn", TeamLabel(team));
        CustomSpawnDefinition s;
        s.id = m_store->GenerateUniqueId();
        s.name = std::string(TeamLabel(team)) + "_Spawn_" + std::to_string(m_store->EditableDocument().spawns.size() + 1);
        s.position = {pos.x, pos.y, pos.z + 2.0f};
        s.angles = {ang.x, ang.y, 0.0f};
        s.team = team;
        m_store->EditableDocumentMut().spawns.push_back(s);
        CommitDocChange(p, "AddSpawn", s.name);
        OpenSpawnsMenu(p);
    };

    b.root->AddMenuOption("+ Add Spawn Here (All)", [addSpawn](CCSPlayerController* p, ChatMenuOption&) { addSpawn(p, ZoneTeam::All); });
    b.root->AddMenuOption("+ Add Spawn Here (T)", [addSpawn](CCSPlayerController* p, ChatMenuOption&) { addSpawn(p, ZoneTeam::T); });
    b.root->AddMenuOption("+ Add Spawn Here (CT)", [addSpawn](CCSPlayerController* p, ChatMenuOption&) { addSpawn(p, ZoneTeam::CT); });

    for (const auto& sp : spawns)
    {
        const std::string sid = sp.id;
        b.root->AddMenuOption("Del: " + TruncateLabel(sp.name, 22) + " [" + TeamLabel(sp.team) + "]", [this, sid](CCSPlayerController* p, ChatMenuOption&) {
            m_store->PushUndo(PlayerActorName(p), PlayerActorSteamId(p), "DeleteSpawn", sid);
            auto& vec = m_store->EditableDocumentMut().spawns;
            vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const CustomSpawnDefinition& x) { return x.id == sid; }), vec.end());
            CommitDocChange(p, "DeleteSpawn", sid);
            OpenSpawnsMenu(p);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenValidatorMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    const auto issues = ZoneValidator::ValidateDocument(m_store->EditableDocument(), m_store->Config().maxBeamBudget);
    auto b = m_hud->BeginMenu(slot, "Validator (" + std::to_string(issues.size()) + " issues)", IsFreezeWhileOpen(slot));

    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });
    if (issues.empty())
    {
        b.root->AddText("No warnings or errors found!");
    }
    for (const auto& iss : issues)
    {
        const std::string zid = iss.zoneId;
        const std::string tag = (iss.severity == ValidationSeverity::Error) ? "[ERR] " : "[WRN] ";
        b.root->AddMenuOption(TruncateLabel(tag + iss.zoneName + ": " + iss.message, 38), [this, zid](CCSPlayerController* p, ChatMenuOption&) {
            if (!zid.empty()) OpenZoneDetailMenu(p, zid);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenStudioToolsMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Studio / Workflow Tools", IsFreezeWhileOpen(slot));

    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });

    if (!m_store->IsDraftMode())
    {
        b.root->AddMenuOption("Enter Draft Mode (Staged Editing)", [this](CCSPlayerController* p, ChatMenuOption&) {
            m_store->BeginDraft();
            m_hud->SendChat(p->GetSlot(), "Entered Draft Mode.");
            OpenStudioToolsMenu(p);
        });
        if (m_store->HasDraftAutoSave())
        {
            b.root->AddMenuOption("Restore Draft Auto-Save", [this](CCSPlayerController* p, ChatMenuOption&) {
                m_store->RestoreDraftAutoSave(PlayerActorName(p), PlayerActorSteamId(p));
                m_store->NotifyDocumentChanged();
                OpenStudioToolsMenu(p);
            });
        }
    }
    else
    {
        b.root->AddMenuOption("Publish Draft to Live", [this](CCSPlayerController* p, ChatMenuOption&) {
            m_store->PublishDraft(PlayerActorName(p), PlayerActorSteamId(p));
            m_hud->SendChat(p->GetSlot(), "Draft published to Live.");
            OpenStudioToolsMenu(p);
        });
        b.root->AddMenuOption("Discard Draft", [this](CCSPlayerController* p, ChatMenuOption&) {
            m_store->DiscardDraft();
            m_store->NotifyDocumentChanged();
            OpenStudioToolsMenu(p);
        });
    }

    b.root->AddMenuOption("Undo Last Change", [this](CCSPlayerController* p, ChatMenuOption&) {
        m_store->Undo();
        CommitDocChange(p, "Undo", "");
        OpenStudioToolsMenu(p);
    });
    b.root->AddMenuOption("Redo Change", [this](CCSPlayerController* p, ChatMenuOption&) {
        m_store->Redo();
        CommitDocChange(p, "Redo", "");
        OpenStudioToolsMenu(p);
    });
    b.root->AddMenuOption("Trash Bin (" + std::to_string(m_store->ListTrash().size()) + ")", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenTrashMenu(p);
    });
    b.root->AddMenuOption("Backups / Rollback", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenBackupsMenu(p);
    });
    b.root->AddMenuOption("Map Profiles (" + m_store->ActiveProfile() + ")", [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenProfilesMenu(p);
    });
    if (m_engine)
    {
        b.root->AddText("Beams:" + std::to_string(m_engine->Renderer().TotalManagedBeams()) +
                        " | " + (m_hud->HasCustomhud() ? "CustomHUD" : "CenterHTML"));
    }

    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenTrashMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Trash Bin", IsFreezeWhileOpen(slot));
    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenStudioToolsMenu(p); });
    for (const auto& t : m_store->ListTrash())
    {
        const int tid = t.trashId;
        b.root->AddMenuOption("Restore #" + std::to_string(tid) + ": " + t.zone.name, [this, tid](CCSPlayerController* p, ChatMenuOption&) {
            TrashZoneEntry restored;
            if (m_store->RestoreFromTrash(tid, PlayerActorName(p), PlayerActorSteamId(p), &restored))
            {
                CommitDocChange(p, "RestoreTrash", restored.zone.name);
            }
            OpenTrashMenu(p);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenBackupsMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    const auto backups = m_store->ListBackups();
    auto b = m_hud->BeginMenu(slot, "Backups (" + std::to_string(backups.size()) + ")", IsFreezeWhileOpen(slot));
    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenStudioToolsMenu(p); });
    for (const auto& file : backups)
    {
        b.root->AddMenuOption("Rollback: " + file, [this, file](CCSPlayerController* p, ChatMenuOption&) {
            if (m_store->RollbackToBackup(file))
            {
                CommitDocChange(p, "Rollback", file);
                m_hud->SendChat(p->GetSlot(), "Rolled back to: " + file);
            }
            OpenStudioToolsMenu(p);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenProfilesMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    const auto profiles = m_store->ListProfilesForCurrentMap();
    auto b = m_hud->BeginMenu(slot, "Profiles (" + m_store->ActiveProfile() + ")", IsFreezeWhileOpen(slot));
    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenStudioToolsMenu(p); });
    b.root->AddMenuOption("+ New / Switch Profile...", [this](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_promptFn) return;
        m_hud->ClosePlayerMenu(p);
        m_promptFn(p->GetSlot(), "Enter profile name (or !cancel):", [this](CCSPlayerController* pl, const std::string& name) {
            if (!pl || name.empty()) return;
            const std::string curMap = m_store->CurrentMap();
            m_store->LoadMap(curMap, name);
            m_store->NotifyDocumentChanged();
            OpenProfilesMenu(pl);
        });
    });
    for (const auto& prof : profiles)
    {
        b.root->AddMenuOption(prof + (prof == m_store->ActiveProfile() ? " [ACTIVE]" : ""), [this, prof](CCSPlayerController* p, ChatMenuOption&) {
            const std::string curMap = m_store->CurrentMap();
            m_store->LoadMap(curMap, prof);
            m_store->NotifyDocumentChanged();
            OpenProfilesMenu(p);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenZoneDetailMenu(CCSPlayerController* player, const std::string& zoneId)
{
    OpenDetailSubmenu(player, zoneId, DetailSub::Main);
}

void ZoneMenus::OpenDetailSubmenu(CCSPlayerController* player, const std::string& zoneId, DetailSub sub)
{
    if (!player || !m_store) return;
    const ZoneDefinition* z = m_store->FindZone(zoneId, true);
    if (!z)
    {
        m_hud->SendChat(player->GetSlot(), m_hud->Translate(player->GetSlot(), "zones.not_found"));
        OpenZoneListMenu(player);
        return;
    }

    const int slot = player->GetSlot();
    const bool freeze = IsFreezeWhileOpen(slot);
    auto b = m_hud->BeginMenu(slot, z->name + " [" + ShapeLabel(z->shape) + "]", freeze);

    if (sub == DetailSub::Main)
    {
        b.root->AddMenuOption("[Zones List]", [this](CCSPlayerController* p, ChatMenuOption&) {
            ClearHighlightedZone(p->GetSlot());
            OpenZoneListMenu(p);
        });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Enabled ") + BoolTag(zd && zd->enabled);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ToggleEnabled", [](ZoneDefinition& zd) { zd.enabled = !zd.enabled; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Show Border ") + BoolTag(zd && zd->showBorder);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ToggleBorder", [](ZoneDefinition& zd) { zd.showBorder = !zd.showBorder; });
            }).StayOnPage = true;
        b.root->AddMenuOption("Live Face-Grab (Stretch)", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_studio) return;
            m_hud->ClosePlayerMenu(p);
            CHandle<CCSPlayerController> hPlayer = p->GetHandle();
            m_studio->StartLiveFaceGrab(
                p,
                zoneId,
                [this, hPlayer](const std::string& zid) {
                    if (CCSPlayerController* pl = hPlayer.Get())
                        OpenZoneDetailMenu(pl, zid);
                },
                [this, hPlayer, zoneId]() {
                    if (CCSPlayerController* pl = hPlayer.Get())
                        OpenZoneDetailMenu(pl, zoneId);
                });
        });
        b.root->AddMenuOption("Teleport To Zone", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (const ZoneDefinition* zd = m_store->FindZone(zoneId, true); zd && m_engine)
            {
                const Vec3 c = ZoneGeometry::GetCenter(*zd);
                m_engine->MarkExemptTeleport(p->GetSlot());
                m_engine->Push().RequestTeleport(p->GetSlot(), Vec3{c.x, c.y, zd->mins.z + 8.0f}, {});
            }
            OpenDetailSubmenu(p, zoneId, DetailSub::Main);
        });
        b.root->AddMenuOption("Geometry / Bounds", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Geometry); });
        b.root->AddMenuOption("Appearance / Audio", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Appearance); });
        b.root->AddMenuOption("Access, Entry / One-Way", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Access); });
        b.root->AddMenuOption("Combat / Health", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Combat); });
        b.root->AddMenuOption("Physics / Teleport", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Physics); });
        b.root->AddMenuOption("Weapons / Loadout", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Weapons); });
        b.root->AddMenuOption("Player FX / Modes", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Modes); });
        b.root->AddMenuOption("Mini Zone Links (" + std::to_string(z->links.size()) + ")", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Links); });
        b.root->AddMenuOption("Apply Preset...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenPresetsMenu(p, zoneId); });
        b.root->AddMenuOption("Mirror Across X / Y", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (m_studio)
            {
                std::string newId;
                if (m_studio->MirrorZone(p, zoneId, true, true, &newId))
                {
                    OpenZoneDetailMenu(p, newId);
                    return;
                }
            }
            OpenDetailSubmenu(p, zoneId, DetailSub::Main);
        });
        b.root->AddMenuOption("Rename Zone...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_promptFn) return;
            m_hud->ClosePlayerMenu(p);
            m_promptFn(p->GetSlot(), "New zone name:", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
                MutateZone(pl, zoneId, "Rename", [&](ZoneDefinition& zd) { zd.name = val; });
                OpenZoneDetailMenu(pl, zoneId);
            });
        });
        b.root->AddMenuOption("Save As Preset...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_promptFn) return;
            m_hud->ClosePlayerMenu(p);
            m_promptFn(p->GetSlot(), "Preset display name:", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
                if (const ZoneDefinition* zd = m_store->FindZone(zoneId, true))
                    m_store->SaveZoneAsPreset(*zd, val);
                OpenZoneDetailMenu(pl, zoneId);
            });
        });
        b.root->AddMenuOption("[Delete Zone]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (const ZoneDefinition* zd = m_store->FindZone(zoneId, true))
            {
                const ZoneDefinition copy = *zd;
                m_store->PushUndo(PlayerActorName(p), PlayerActorSteamId(p), "DeleteZone", copy.name);
                m_store->PushTrashZone(copy, PlayerActorName(p));
                auto& zones = m_store->EditableDocumentMut().zones;
                zones.erase(std::remove_if(zones.begin(), zones.end(), [&](const ZoneDefinition& item) { return item.id == zoneId; }), zones.end());
                CommitDocChange(p, "DeleteZone", copy.name);
            }
            ClearHighlightedZone(p->GetSlot());
            OpenZoneListMenu(p);
        });
    }
    else if (sub == DetailSub::Geometry)
    {
        b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Main); });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Priority: ") + std::to_string(zd ? zd->priority : 0) + " (+1)";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Priority+1", [](ZoneDefinition& zd) { zd.priority += 1; });
            }).StayOnPage = true;
        b.root->AddMenuOption("Priority -1", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            MutateZone(p, zoneId, "Priority-1", [](ZoneDefinition& zd) { zd.priority -= 1; });
        }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Exclusion Hole ") + BoolTag(zd && zd->isExclusion);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ToggleExclusion", [](ZoneDefinition& zd) { zd.isExclusion = !zd.isExclusion; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Locked ") + BoolTag(zd && zd->locked);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ToggleLocked", [](ZoneDefinition& zd) { zd.locked = !zd.locked; });
            }).StayOnPage = true;
        auto addNudge = [&](const char* label, Vec3 normal, float amt) {
            b.root->AddMenuOption(label, [this, zoneId, normal, amt](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "FaceNudge", [&](ZoneDefinition& zd) { ZoneGeometry::NudgeFace(zd, normal, amt); });
            }).StayOnPage = true;
        };
        addNudge("Grow +Z (+16u)", {0, 0, 1}, 16.0f);
        addNudge("Shrink +Z (-16u)", {0, 0, 1}, -16.0f);
        addNudge("Grow +X (+16u)", {1, 0, 0}, 16.0f);
        addNudge("Grow +Y (+16u)", {0, 1, 0}, 16.0f);
        if (z->shape == ZoneShape::Cylinder || z->shape == ZoneShape::Sphere)
        {
            b.root->AddMenuOption("Radius: " + std::to_string(static_cast<int>(z->radius)) + " (+16u)", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Radius+16", [](ZoneDefinition& zd) { zd.radius += 16.0f; });
                OpenDetailSubmenu(p, zoneId, DetailSub::Geometry);
            });
            b.root->AddMenuOption("Radius -16u", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Radius-16", [](ZoneDefinition& zd) { zd.radius = std::max(16.0f, zd.radius - 16.0f); });
                OpenDetailSubmenu(p, zoneId, DetailSub::Geometry);
            });
        }
    }
    else if (sub == DetailSub::Appearance)
    {
        b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Main); });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Border: ") + BorderStyleLabel(zd ? zd->borderStyle : ZoneBorderStyle::Wireframe);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "BorderStyle", [](ZoneDefinition& zd) { zd.borderStyle = CycleEnum(zd.borderStyle, 5); });
            }).StayOnPage = true;
        b.root->AddMenuOption("Color (" + z->colorHex + ")...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_promptFn) return;
            m_hud->ClosePlayerMenu(p);
            m_promptFn(p->GetSlot(), "Enter hex color (e.g. #00FF88):", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
                MutateZone(pl, zoneId, "ColorHex", [&](ZoneDefinition& zd) { zd.colorHex = val; });
                OpenDetailSubmenu(pl, zoneId, DetailSub::Appearance);
            });
        });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Messages ") + BoolTag(zd && zd->messages);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ToggleMessages", [](ZoneDefinition& zd) { zd.messages = !zd.messages; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Proximity: ") + std::to_string(zd ? static_cast<int>(zd->proximityVisibleDistance) : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Proximity", [](ZoneDefinition& zd) {
                    zd.proximityVisibleDistance = (zd.proximityVisibleDistance < 1.0f) ? 350.0f : (zd.proximityVisibleDistance < 600.0f ? 700.0f : 0.0f);
                });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("ScreenFade: ") + ((zd && !zd->screenFadeColorHex.empty()) ? zd->screenFadeColorHex : "OFF");
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ScreenFade", [](ZoneDefinition& zd) {
                    zd.screenFadeColorHex = zd.screenFadeColorHex.empty() ? zd.colorHex : "";
                });
            }).StayOnPage = true;
        b.root->AddMenuOption("Callout: " + (z->calloutName.empty() ? "(none)" : z->calloutName) + "...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_promptFn) return;
            m_hud->ClosePlayerMenu(p);
            m_promptFn(p->GetSlot(), "Callout name (or 'clear'):", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
                MutateZone(pl, zoneId, "Callout", [&](ZoneDefinition& zd) { zd.calloutName = (val == "clear") ? "" : val; });
                OpenDetailSubmenu(pl, zoneId, DetailSub::Appearance);
            });
        });
    }
    else if (sub == DetailSub::Access)
    {
        b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Main); });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Team: ") + TeamLabel(zd ? zd->team : ZoneTeam::All);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Team", [](ZoneDefinition& zd) { zd.team = CycleEnum(zd.team, 3); });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Block Entry ") + BoolTag(zd && zd->blockEntry);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "BlockEntry", [](ZoneDefinition& zd) { zd.blockEntry = !zd.blockEntry; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("One-Way: ") + OneWayLabel(zd ? zd->oneWayMode : OneWayMode::None);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "OneWay", [](ZoneDefinition& zd) { zd.oneWayMode = CycleEnum(zd.oneWayMode, 3); });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Max Players: ") + std::to_string(zd ? zd->maxPlayers : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "MaxPlayers", [](ZoneDefinition& zd) { zd.maxPlayers = (zd.maxPlayers >= 16) ? 0 : (zd.maxPlayers + 1); });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Queue Full ") + BoolTag(zd && zd->queueEnabled);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Queue", [](ZoneDefinition& zd) { zd.queueEnabled = !zd.queueEnabled; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Min Players: ") + std::to_string(zd ? zd->blockBelowPlayers : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "BlockBelow", [](ZoneDefinition& zd) { zd.blockBelowPlayers = (zd.blockBelowPlayers >= 16) ? 0 : (zd.blockBelowPlayers + 2); });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Anti-Camp: ") + std::to_string(zd ? static_cast<int>(zd->antiCampSeconds) : 0) + "s";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "AntiCamp", [](ZoneDefinition& zd) {
                    zd.antiCampSeconds = (zd.antiCampSeconds < 1.0f) ? 5.0f : (zd.antiCampSeconds < 9.0f ? 10.0f : 0.0f);
                });
            }).StayOnPage = true;
    }
    else if (sub == DetailSub::Combat)
    {
        b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Main); });
        auto addTog = [&](const std::string& lbl, auto getter, auto fn) {
            b.root->AddDynamicOption(
                [this, zoneId, lbl, getter](CCSPlayerController*) {
                    const auto* zd = m_store->FindZone(zoneId, true);
                    return lbl + " " + BoolTag(zd && getter(*zd));
                },
                [this, zoneId, fn](CCSPlayerController* p, ChatMenuOption&) {
                    MutateZone(p, zoneId, "CombatToggle", fn);
                }).StayOnPage = true;
        };
        addTog("GodMode", [](const ZoneDefinition& zd) { return zd.godMode; }, [](ZoneDefinition& zd) { zd.godMode = !zd.godMode; });
        addTog("NoDamageOut", [](const ZoneDefinition& zd) { return zd.noDamageOut; }, [](ZoneDefinition& zd) { zd.noDamageOut = !zd.noDamageOut; });
        addTog("NoDamageIn", [](const ZoneDefinition& zd) { return zd.noDamageIn; }, [](ZoneDefinition& zd) { zd.noDamageIn = !zd.noDamageIn; });
        addTog("NoDamageDealt", [](const ZoneDefinition& zd) { return zd.noDamageDealt; }, [](ZoneDefinition& zd) { zd.noDamageDealt = !zd.noDamageDealt; });
        addTog("NoFallDamage", [](const ZoneDefinition& zd) { return zd.noFallDamage; }, [](ZoneDefinition& zd) { zd.noFallDamage = !zd.noFallDamage; });
        addTog("HeadshotOnly", [](const ZoneDefinition& zd) { return zd.headshotOnly; }, [](ZoneDefinition& zd) { zd.headshotOnly = !zd.headshotOnly; });
        addTog("KnifeBypass", [](const ZoneDefinition& zd) { return zd.knifeBypassProtection; }, [](ZoneDefinition& zd) { zd.knifeBypassProtection = !zd.knifeBypassProtection; });
        addTog("Heal/s", [](const ZoneDefinition& zd) { return zd.heal; }, [](ZoneDefinition& zd) { zd.heal = !zd.heal; });
        addTog("Armor/s", [](const ZoneDefinition& zd) { return zd.armor; }, [](ZoneDefinition& zd) { zd.armor = !zd.armor; });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Damage: ") + std::to_string(zd ? zd->damageMultiplier : 1.0f).substr(0, 4) + "x";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "DamageMult", [](ZoneDefinition& zd) {
                    if (zd.damageMultiplier < 0.9f) zd.damageMultiplier = 1.0f;
                    else if (zd.damageMultiplier < 1.4f) zd.damageMultiplier = 1.5f;
                    else if (zd.damageMultiplier < 1.9f) zd.damageMultiplier = 2.0f;
                    else zd.damageMultiplier = 0.5f;
                });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Hazard DPS: ") + std::to_string(zd ? static_cast<int>(zd->hazardDamagePerSecond) : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "HazardDPS", [](ZoneDefinition& zd) {
                    zd.hazardDamagePerSecond = (zd.hazardDamagePerSecond < 1.0f) ? 10.0f : (zd.hazardDamagePerSecond < 25.0f ? 25.0f : 0.0f);
                });
            }).StayOnPage = true;
    }
    else if (sub == DetailSub::Physics)
    {
        b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Main); });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Gravity ") + BoolTag(zd && zd->gravity) + " (" + std::to_string(zd ? zd->gravityScale : 1.0f).substr(0, 4) + "x)";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Gravity", [](ZoneDefinition& zd) {
                    if (!zd.gravity) { zd.gravity = true; zd.gravityScale = 0.4f; }
                    else if (zd.gravityScale < 0.7f) zd.gravityScale = 1.5f;
                    else zd.gravity = false;
                });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("SpeedScale: ") + std::to_string(zd ? zd->speedScale : 1.0f).substr(0, 4) + "x";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "SpeedScale", [](ZoneDefinition& zd) {
                    if (zd.speedScale < 0.9f) zd.speedScale = 1.0f;
                    else if (zd.speedScale < 1.3f) zd.speedScale = 1.4f;
                    else if (zd.speedScale < 1.7f) zd.speedScale = 1.8f;
                    else zd.speedScale = 0.7f;
                });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("NoBlock ") + BoolTag(zd && zd->noBlock);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "NoBlock", [](ZoneDefinition& zd) { zd.noBlock = !zd.noBlock; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("JumpPad ") + BoolTag(zd && zd->jumpPad);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "JumpPad", [](ZoneDefinition& zd) { zd.jumpPad = !zd.jumpPad; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("ForceField: ") + ForceFieldLabel(zd ? zd->forceFieldKind : ZoneForceFieldKind::None);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ForceField", [](ZoneDefinition& zd) { zd.forceFieldKind = CycleEnum(zd.forceFieldKind, 5); });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("IceFloor ") + BoolTag(zd && zd->iceFloor);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "IceFloor", [](ZoneDefinition& zd) { zd.iceFloor = !zd.iceFloor; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("AutoBhop ") + BoolTag(zd && zd->autoBhop);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "AutoBhop", [](ZoneDefinition& zd) { zd.autoBhop = !zd.autoBhop; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Teleport ") + BoolTag(zd && zd->teleportEnabled);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "TeleportToggle", [](ZoneDefinition& zd) { zd.teleportEnabled = !zd.teleportEnabled; });
            }).StayOnPage = true;
        b.root->AddMenuOption("Set Teleport Target = Here", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            CCSPlayerPawn* pawn = p->GetPlayerPawn();
            if (pawn)
            {
                const Vector pos = pawn->GetAbsOrigin();
                const QAngle ang = pawn->GetAbsRotation();
                MutateZone(p, zoneId, "SetTeleportHere", [&](ZoneDefinition& zd) {
                    zd.teleportEnabled = true;
                    zd.teleportTarget = {pos.x, pos.y, pos.z + 2.0f};
                    zd.teleportAngles = {ang.x, ang.y, 0.0f};
                });
            }
        }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Preserve Vel ") + BoolTag(zd && zd->preserveVelocity);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "PreserveVel", [](ZoneDefinition& zd) { zd.preserveVelocity = !zd.preserveVelocity; });
            }).StayOnPage = true;
    }
    else if (sub == DetailSub::Weapons)
    {
        b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Main); });
        b.root->AddMenuOption("Zone Loadout Rules...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Loadout); });
        auto addTog = [&](const std::string& lbl, auto getter, auto fn) {
            b.root->AddDynamicOption(
                [this, zoneId, lbl, getter](CCSPlayerController*) {
                    const auto* zd = m_store->FindZone(zoneId, true);
                    return lbl + " " + BoolTag(zd && getter(*zd));
                },
                [this, zoneId, fn](CCSPlayerController* p, ChatMenuOption&) {
                    MutateZone(p, zoneId, "WeaponRule", fn);
                }).StayOnPage = true;
        };
        addTog("NoBuy", [](const ZoneDefinition& zd) { return zd.noBuy; }, [](ZoneDefinition& zd) { zd.noBuy = !zd.noBuy; });
        addTog("NoGrenades", [](const ZoneDefinition& zd) { return zd.noGrenades; }, [](ZoneDefinition& zd) { zd.noGrenades = !zd.noGrenades; });
        addTog("NoShoot", [](const ZoneDefinition& zd) { return zd.noShoot; }, [](ZoneDefinition& zd) { zd.noShoot = !zd.noShoot; });
        addTog("NoDrop", [](const ZoneDefinition& zd) { return zd.noDrop; }, [](ZoneDefinition& zd) { zd.noDrop = !zd.noDrop; });
        addTog("StripWeapons", [](const ZoneDefinition& zd) { return zd.stripWeaponsOnEnter; }, [](ZoneDefinition& zd) { zd.stripWeaponsOnEnter = !zd.stripWeaponsOnEnter; });
        addTog("InfiniteAmmo", [](const ZoneDefinition& zd) { return zd.infiniteAmmo; }, [](ZoneDefinition& zd) { zd.infiniteAmmo = !zd.infiniteAmmo; });
        addTog("ProjBlocker", [](const ZoneDefinition& zd) { return zd.projectileBlocker; }, [](ZoneDefinition& zd) { zd.projectileBlocker = !zd.projectileBlocker; });
        addTog("AntiFlash", [](const ZoneDefinition& zd) { return zd.antiFlash; }, [](ZoneDefinition& zd) { zd.antiFlash = !zd.antiFlash; });
        addTog("EntityCleaner", [](const ZoneDefinition& zd) { return zd.entityCleaner; }, [](ZoneDefinition& zd) { zd.entityCleaner = !zd.entityCleaner; });
    }
    else if (sub == DetailSub::Loadout)
    {
        b.root->AddMenuOption("[Weapons Menu]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Weapons); });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Loadout ") + BoolTag(zd && zd->loadoutEnabled);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "LoadoutToggle", [](ZoneDefinition& zd) { zd.loadoutEnabled = !zd.loadoutEnabled; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Restore Exit ") + BoolTag(zd && zd->restoreLoadoutOnExit);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "RestoreLoadout", [](ZoneDefinition& zd) { zd.restoreLoadoutOnExit = !zd.restoreLoadoutOnExit; });
            }).StayOnPage = true;
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Helmet ") + BoolTag(zd && zd->loadoutHelmet);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "LoadoutHelmet", [](ZoneDefinition& zd) { zd.loadoutHelmet = !zd.loadoutHelmet; });
            }).StayOnPage = true;
        b.root->AddMenuOption("+ Add weapon_awp / deagle / knife", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            MutateZone(p, zoneId, "AddAwpPreset", [](ZoneDefinition& zd) {
                zd.loadoutEnabled = true;
                zd.loadoutWeapons = {"weapon_awp", "weapon_deagle", "weapon_knife"};
            });
            OpenDetailSubmenu(p, zoneId, DetailSub::Loadout);
        });
        b.root->AddMenuOption("+ Add Weapon By Name...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_promptFn) return;
            m_hud->ClosePlayerMenu(p);
            m_promptFn(p->GetSlot(), "Enter weapon classname (e.g. weapon_ak47):", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
                MutateZone(pl, zoneId, "AddLoadoutWeapon", [&](ZoneDefinition& zd) {
                    zd.loadoutEnabled = true;
                    zd.loadoutWeapons.push_back(val);
                });
                OpenDetailSubmenu(pl, zoneId, DetailSub::Loadout);
            });
        });
        b.root->AddMenuOption("Clear Loadout Weapons (" + std::to_string(z->loadoutWeapons.size()) + ")", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            MutateZone(p, zoneId, "ClearLoadoutWeapons", [](ZoneDefinition& zd) { zd.loadoutWeapons.clear(); });
            OpenDetailSubmenu(p, zoneId, DetailSub::Loadout);
        });
    }
    else if (sub == DetailSub::Modes)
    {
        b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Main); });
        auto addModeTog = [&](const std::string& lbl, auto getter, auto fn) {
            b.root->AddDynamicOption(
                [this, zoneId, lbl, getter](CCSPlayerController*) {
                    const auto* zd = m_store->FindZone(zoneId, true);
                    return lbl + " " + BoolTag(zd && getter(*zd));
                },
                [this, zoneId, fn](CCSPlayerController* p, ChatMenuOption&) {
                    MutateZone(p, zoneId, "ModeToggle", fn);
                }).StayOnPage = true;
        };
        addModeTog("Stealth", [](const ZoneDefinition& zd) { return zd.stealthEnabled; }, [](ZoneDefinition& zd) { zd.stealthEnabled = !zd.stealthEnabled; });
        addModeTog("TrueStealth", [](const ZoneDefinition& zd) { return zd.trueStealth; }, [](ZoneDefinition& zd) { zd.trueStealth = !zd.trueStealth; });
        addModeTog("Glow", [](const ZoneDefinition& zd) { return zd.glowEnabled; }, [](ZoneDefinition& zd) { zd.glowEnabled = !zd.glowEnabled; });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Voice: ") + VoiceLabel(zd ? zd->voiceMode : ZoneVoiceMode::Normal);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "VoiceMode", [](ZoneDefinition& zd) { zd.voiceMode = CycleEnum(zd.voiceMode, 3); });
            }).StayOnPage = true;
        addModeTog("KOTH Capture", [](const ZoneDefinition& zd) { return zd.captureEnabled; }, [](ZoneDefinition& zd) { zd.captureEnabled = !zd.captureEnabled; });
        addModeTog("Economy Yield", [](const ZoneDefinition& zd) { return zd.yieldEnabled; }, [](ZoneDefinition& zd) { zd.yieldEnabled = !zd.yieldEnabled; });
        b.root->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Race: ") + RaceRoleLabel(zd ? zd->raceRole : ZoneRaceRole::None);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "RaceRole", [](ZoneDefinition& zd) {
                    zd.raceRole = CycleEnum(zd.raceRole, 4);
                    if (zd.raceCourseId.empty()) zd.raceCourseId = "main";
                });
            }).StayOnPage = true;
        addModeTog("CTF Zone", [](const ZoneDefinition& zd) { return zd.ctfEnabled; }, [](ZoneDefinition& zd) { zd.ctfEnabled = !zd.ctfEnabled; });
        addModeTog("RadarHidden", [](const ZoneDefinition& zd) { return zd.radarHidden; }, [](ZoneDefinition& zd) { zd.radarHidden = !zd.radarHidden; });
    }
    else if (sub == DetailSub::Links)
    {
        b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Main); });
        b.root->AddMenuOption("+ Add Mini Zone Link", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            OpenLinkAddTriggerMenu(p, zoneId);
        });
        for (size_t i = 0; i < z->links.size(); ++i)
        {
            const auto& lnk = z->links[i];
            std::string targetName = lnk.targetZoneId;
            if (const auto* tz = m_store->FindZone(lnk.targetZoneId, true)) targetName = tz->name;
            const std::string text = TruncateLabel(
                std::string(LinkTriggerLabel(lnk.trigger)) + ":" + LinkActionLabel(lnk.action) + " " + targetName + " [X]", 38);
            b.root->AddMenuOption(text, [this, zoneId, i](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "RemoveLink", [i](ZoneDefinition& zd) {
                    if (i < zd.links.size()) zd.links.erase(zd.links.begin() + static_cast<ptrdiff_t>(i));
                });
                OpenDetailSubmenu(p, zoneId, DetailSub::Links);
            });
        }
    }

    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenLinkAddTriggerMenu(CCSPlayerController* player, const std::string& zoneId)
{
    if (!player || !m_hud) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Link Step 1: Trigger", IsFreezeWhileOpen(slot));
    b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenDetailSubmenu(p, zoneId, DetailSub::Links); });
    for (int i = 0; i < 4; ++i)
    {
        const auto trig = static_cast<ZoneLinkTrigger>(i);
        b.root->AddMenuOption(LinkTriggerLabel(trig), [this, zoneId, trig](CCSPlayerController* p, ChatMenuOption&) {
            OpenLinkAddActionMenu(p, zoneId, trig);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenLinkAddActionMenu(CCSPlayerController* player, const std::string& zoneId, ZoneLinkTrigger trigger)
{
    if (!player || !m_hud) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Link Step 2: Action", IsFreezeWhileOpen(slot));
    b.root->AddMenuOption("[Back]", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) { OpenLinkAddTriggerMenu(p, zoneId); });
    for (int i = 0; i < 7; ++i)
    {
        const auto act = static_cast<ZoneLinkAction>(i);
        b.root->AddMenuOption(LinkActionLabel(act), [this, zoneId, trigger, act](CCSPlayerController* p, ChatMenuOption&) {
            OpenLinkAddTargetMenu(p, zoneId, trigger, act);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenLinkAddTargetMenu(CCSPlayerController* player, const std::string& zoneId, ZoneLinkTrigger trigger, ZoneLinkAction action)
{
    if (!player || !m_store || !m_hud) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Link Step 3: Target Zone", IsFreezeWhileOpen(slot));
    b.root->AddMenuOption("[Back]", [this, zoneId, trigger](CCSPlayerController* p, ChatMenuOption&) { OpenLinkAddActionMenu(p, zoneId, trigger); });
    for (const auto& target : m_store->EditableDocument().zones)
    {
        const std::string tid = target.id;
        b.root->AddMenuOption(target.name, [this, zoneId, trigger, action, tid](CCSPlayerController* p, ChatMenuOption&) {
            MutateZone(p, zoneId, "AddLink", [&](ZoneDefinition& zd) {
                ZoneLink l;
                l.trigger = trigger;
                l.action = action;
                l.targetZoneId = tid;
                l.durationSeconds = 5.0f;
                if (action == ZoneLinkAction::SetColor) l.colorHex = "#FF3366";
                zd.links.push_back(l);
            });
            OpenDetailSubmenu(p, zoneId, DetailSub::Links);
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

} // namespace s2m_zones
