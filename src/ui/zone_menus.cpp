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
#include <cmath>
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

// UTF-8 codepoint-safe truncation so Turkish multi-byte characters (Ş, Ğ, Ü, Ö, Ç, ı) are never split mid-sequence!
std::string TruncateUtf8(const std::string& s, size_t maxCodepoints = 38)
{
    size_t cpCount = 0;
    size_t bytePos = 0;
    size_t cutByte = 0;
    const size_t keepCps = (maxCodepoints > 3) ? (maxCodepoints - 3) : maxCodepoints;

    while (bytePos < s.size())
    {
        if (cpCount == keepCps)
            cutByte = bytePos;
        const unsigned char c = static_cast<unsigned char>(s[bytePos]);
        size_t step = 1;
        if ((c & 0xE0) == 0xC0) step = 2;
        else if ((c & 0xF0) == 0xE0) step = 3;
        else if ((c & 0xF8) == 0xF0) step = 4;
        if (bytePos + step > s.size())
            break;
        bytePos += step;
        ++cpCount;
        if (cpCount > maxCodepoints)
            return s.substr(0, cutByte) + "...";
    }
    return s;
}

std::string FormatFloat1(float v)
{
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return std::string(buf);
}

std::string DescribeCondition(const std::optional<ConditionGroup>& cond)
{
    if (!cond || cond->rules.empty()) return "None";
    const auto& r = cond->rules.front();
    if (r.warmupOnly && *r.warmupOnly) return "Warmup";
    if (r.bombPlanted && *r.bombPlanted) return "BombPlanted";
    if (r.anyTeamAliveAtMost) return "Clutch<=" + std::to_string(*r.anyTeamAliveAtMost);
    if (r.roundElapsedAtLeastSeconds) return "Time>=" + std::to_string(static_cast<int>(*r.roundElapsedAtLeastSeconds)) + "s";
    if (!r.requirePhase.empty()) return "Phase:" + r.requirePhase;
    return "Custom(" + std::to_string(cond->rules.size()) + ")";
}

void CycleQuickCondition(std::optional<ConditionGroup>& cond, bool includeWarmup)
{
    // Cycle: None -> [Warmup] -> BombPlanted -> Clutch(<=1) -> Round>=60s -> None
    int state = 0;
    if (cond && !cond->rules.empty())
    {
        const auto& r = cond->rules.front();
        if (r.warmupOnly && *r.warmupOnly) state = 1;
        else if (r.bombPlanted && *r.bombPlanted) state = 2;
        else if (r.anyTeamAliveAtMost) state = 3;
        else if (r.roundElapsedAtLeastSeconds) state = 4;
        else state = 4; // custom -> next clears to None
    }

    int next = state + 1;
    if (!includeWarmup && next == 1) next = 2;
    if (next > 4) next = 0;

    if (next == 0)
    {
        cond.reset();
        return;
    }

    ConditionGroup grp;
    grp.matchMode = ConditionMatchMode::Any;
    ConditionRule rule;
    if (next == 1) rule.warmupOnly = true;
    else if (next == 2) rule.bombPlanted = true;
    else if (next == 3) rule.anyTeamAliveAtMost = 1;
    else if (next == 4) rule.roundElapsedAtLeastSeconds = 60.0f;
    grp.rules.push_back(std::move(rule));
    cond = std::move(grp);
}

bool LinksEqual(const ZoneLink& a, const ZoneLink& b)
{
    return a.trigger == b.trigger &&
           a.action == b.action &&
           a.targetZoneId == b.targetZoneId &&
           std::fabs(a.durationSeconds - b.durationSeconds) < 0.01f &&
           a.colorHex == b.colorHex;
}

} // namespace

void ZoneMenus::Initialize(
    ZoneStore* store,
    ZoneEngine* engine,
    DrawingStudio* studio,
    HudBridge* hud,
    PromptCallback promptFn,
    AdminCheckCallback adminCheckFn)
{
    m_store = store;
    m_engine = engine;
    m_studio = studio;
    m_hud = hud;
    m_promptFn = std::move(promptFn);
    m_adminCheckFn = std::move(adminCheckFn);
}

void ZoneMenus::OnLevelShutdown()
{
    m_highlightedZones.clear();
    m_zoneSoftLocks.clear();
}

void ZoneMenus::OnPlayerDisconnected(int slot)
{
    m_persistentBorders.erase(slot);
    m_highlightedZones.erase(slot);
    m_nudgeStep.erase(slot);
    ReleaseSoftLocksForSlot(slot);
}

bool ZoneMenus::IsAdmin(CCSPlayerController* player) const
{
    if (!m_adminCheckFn) return true;
    return m_adminCheckFn(player);
}

std::string ZoneMenus::Tr(int slot, const char* key, const char* fallback) const
{
    return m_hud ? m_hud->TranslateOrDefault(slot, key, fallback) : std::string(fallback);
}

float ZoneMenus::GetNudgeStep(int slot) const
{
    auto it = m_nudgeStep.find(slot);
    return (it != m_nudgeStep.end() && it->second > 0.0f) ? it->second : 16.0f;
}

void ZoneMenus::CycleNudgeStep(int slot)
{
    const float cur = GetNudgeStep(slot);
    float next = 16.0f;
    if (cur < 2.0f) next = 4.0f;
    else if (cur < 8.0f) next = 16.0f;
    else if (cur < 32.0f) next = 64.0f;
    else next = 1.0f;
    m_nudgeStep[slot] = next;
}

int ZoneMenus::GetSoftLockOwner(const std::string& zoneId) const
{
    auto it = m_zoneSoftLocks.find(zoneId);
    if (it == m_zoneSoftLocks.end()) return -1;
    CCSPlayerController* owner = CBasePlayerController::FromSlot(it->second);
    if (!owner || !owner->IsConnected())
    {
        m_zoneSoftLocks.erase(it);
        return -1;
    }
    return it->second;
}

void ZoneMenus::AcquireSoftLock(int slot, const std::string& zoneId)
{
    ReleaseSoftLocksForSlot(slot);
    if (zoneId.empty()) return;
    const int owner = GetSoftLockOwner(zoneId);
    if (owner >= 0 && owner != slot)
    {
        if (m_hud)
        {
            CCSPlayerController* ed = CBasePlayerController::FromSlot(owner);
            const std::string edName = (ed && ed->GetPlayerName()) ? ed->GetPlayerName() : ("Slot #" + std::to_string(owner));
            m_hud->SendChat(slot, m_hud->Format(slot, "zones.edit_locked_by", {edName}));
        }
        return;
    }
    m_zoneSoftLocks[zoneId] = slot;
}

void ZoneMenus::ReleaseSoftLocksForSlot(int slot)
{
    for (auto it = m_zoneSoftLocks.begin(); it != m_zoneSoftLocks.end(); )
    {
        if (it->second == slot) it = m_zoneSoftLocks.erase(it);
        else ++it;
    }
}

void ZoneMenus::ForceReleaseSoftLock(const std::string& zoneId)
{
    m_zoneSoftLocks.erase(zoneId);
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

bool ZoneMenus::QuickCreateBoxAtPlayer(
    CCSPlayerController* player,
    const std::string& namePrefix,
    const std::string& presetId,
    bool openDetailAfter)
{
    if (!player || !m_store) return false;
    CCSPlayerPawn* pawn = player->GetPlayerPawn();
    if (!pawn || !pawn->IsAlive())
    {
        if (m_hud) m_hud->SendChat(player->GetSlot(), m_hud->TranslateOrDefault(player->GetSlot(), "zones.must_be_alive", "You must be alive to create a zone here."));
        return false;
    }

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
        m_store->ApplyPresetToZone(presetId, z);

    m_store->EditableDocumentMut().zones.push_back(z);
    if (m_store->IsDraftMode())
        m_store->SaveDraftAutoSave();
    else
        m_store->Save(true);
    m_store->NotifyDocumentChanged();

    SetHighlightedZone(player->GetSlot(), z.id);
    if (m_hud)
        m_hud->SendChat(player->GetSlot(), m_hud->Format(player->GetSlot(), "zones.created", {z.name, z.id}));
    if (openDetailAfter)
        OpenZoneDetailMenu(player, z.id);
    return true;
}

bool ZoneMenus::MutateZone(
    CCSPlayerController* actor,
    const std::string& zoneId,
    const std::string& actionName,
    const std::function<void(ZoneDefinition&)>& mutator,
    bool allowWhenLocked)
{
    if (!m_store) return false;
    const ZoneDefinition* before = m_store->FindZone(zoneId, true);
    if (!before)
    {
        if (actor && m_hud)
            m_hud->SendChat(actor->GetSlot(), m_hud->Translate(actor->GetSlot(), "zones.not_found"));
        return false;
    }
    if (before->locked && !allowWhenLocked)
    {
        if (actor && m_hud)
            m_hud->SendChat(actor->GetSlot(), m_hud->TranslateOrDefault(actor->GetSlot(), "zones.locked", "Zone is locked. Unlock it first."));
        return false;
    }
    if (actor)
    {
        const int grabSlot = m_studio ? m_studio->GetGrabEditorSlot(before->id) : -1;
        const int softSlot = GetSoftLockOwner(before->id);
        const int conflictSlot = (grabSlot >= 0 && grabSlot != actor->GetSlot()) ? grabSlot
                               : ((softSlot >= 0 && softSlot != actor->GetSlot()) ? softSlot : -1);
        if (conflictSlot >= 0)
        {
            if (m_hud)
            {
                CCSPlayerController* ed = CBasePlayerController::FromSlot(conflictSlot);
                const std::string edName = (ed && ed->GetPlayerName()) ? ed->GetPlayerName() : ("Slot #" + std::to_string(conflictSlot));
                m_hud->SendChat(actor->GetSlot(), m_hud->Format(actor->GetSlot(), "zones.edit_locked_by", {edName}));
            }
            return false;
        }
    }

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

void ZoneMenus::CommitDocChange(CCSPlayerController*, const std::string&, const std::string&)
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
    ReleaseSoftLocksForSlot(slot);
    const std::string titleBase = Tr(slot, "menu.main_title", "Zones Studio");
    auto b = m_hud->BeginMenu(slot, titleBase);
    b.root->SetDynamicTitle([this, titleBase](CCSPlayerController*) {
        const size_t cnt = m_store ? m_store->EditableDocument().zones.size() : 0;
        return (m_store && m_store->IsDraftMode())
            ? (titleBase + " [DRAFT] (" + std::to_string(cnt) + ")")
            : (titleBase + " (" + std::to_string(cnt) + ")");
    });
    b.onEnd = [this, slot](CCSPlayerController*, MenuEndReason) {
        ClearHighlightedZone(slot);
        ReleaseSoftLocksForSlot(slot);
    };

    b.root->AddMenuOption(Tr(slot, "menu.draw_zone", "Draw Zone (Aim)"), [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenDrawMenu(p);
    });
    // Stays open on the current page when creating a quick box!
    b.root->AddMenuOption(Tr(slot, "menu.quick_box", "Quick Box (192u)"), [this](CCSPlayerController* p, ChatMenuOption&) {
        QuickCreateBoxAtPlayer(p, "Zone", "", false);
    }).StayOnPage = true;
    b.root->AddMenuOption(Tr(slot, "menu.inspect_zone", "Inspect Looked Zone"), [this](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_studio || !m_engine) return;
        const ZoneDefinition* looked = m_studio->InspectLookedZone(p, *m_engine);
        if (looked)
        {
            SetHighlightedZone(p->GetSlot(), looked->id);
            OpenZoneDetailMenu(p, looked->id);
        }
        else if (m_hud)
        {
            m_hud->SendChat(p->GetSlot(), m_hud->Translate(p->GetSlot(), "zones.not_found"));
        }
    }).StayOnPage = true;
    b.root->AddDynamicOption(
        [this, slot](CCSPlayerController*) {
            return Tr(slot, "menu.zones_list", "Zones List") + " (" + std::to_string(m_store ? m_store->EditableDocument().zones.size() : 0) + ")";
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            OpenZoneListMenu(p);
        });
    b.root->AddDynamicOption(
        [this, slot](CCSPlayerController*) {
            return Tr(slot, "menu.presets", "Presets") + " (" + std::to_string(m_store ? m_store->Presets().size() : 0) + ")";
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            OpenPresetsMenu(p);
        });
    b.root->AddDynamicOption(
        [this, slot](CCSPlayerController*) {
            return Tr(slot, "menu.spawns", "CustomSpawns") + " (" + std::to_string(m_store ? m_store->EditableDocument().spawns.size() : 0) + ")";
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            OpenSpawnsMenu(p);
        });
    b.root->AddMenuOption(Tr(slot, "menu.validator", "Zone Validator"), [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenValidatorMenu(p);
    });
    b.root->AddMenuOption(Tr(slot, "menu.studio_tools", "Studio Tools"), [this](CCSPlayerController* p, ChatMenuOption&) {
        OpenStudioToolsMenu(p);
    });

    b.root->AddDynamicOption(
        [this, slot](CCSPlayerController* p) {
            return Tr(slot, "menu.borders", "Borders") + " " + BoolTag(p && IsPersistentBordersEnabled(p->GetSlot()));
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            TogglePersistentBorders(p);
        }).StayOnPage = true;
    b.root->AddDynamicOption(
        [this, slot](CCSPlayerController* p) {
            return Tr(slot, "menu.test_mode", "Test Mode") + " " + BoolTag(p && m_studio && m_studio->IsAdminTestMode(p->GetSlot()));
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (m_studio) m_studio->ToggleAdminTestMode(p);
        }).StayOnPage = true;
    b.root->AddDynamicOption(
        [this, slot](CCSPlayerController* p) {
            return Tr(slot, "menu.floor_snap", "Floor Snap") + " " + BoolTag(p && m_studio && m_studio->IsFloorSnapEnabled(p->GetSlot()));
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (m_studio) m_studio->ToggleFloorSnap(p);
        }).StayOnPage = true;

    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenDrawMenu(CCSPlayerController* player)
{
    if (!player || !m_store || !m_studio) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Draw New Zone");

    auto startDraw = [this](CCSPlayerController* p, ZoneShape shape) {
        m_hud->ClosePlayerMenu(p);
        const std::string name = m_store->NextFreeZoneName("Zone");
        CHandle<CCSPlayerController> hPlayer = p->GetHandle();
        m_studio->StartZoneDraw(
            p,
            name,
            shape,
            [this, hPlayer](const ZoneDefinition& created) {
                CCSPlayerController* pl = hPlayer.Get();
                if (!pl) return;
                m_store->PushUndo(PlayerActorName(pl), PlayerActorSteamId(pl), "DrawZone", created.name);
                m_store->EditableDocumentMut().zones.push_back(created);
                CommitDocChange(pl, "DrawZone", created.name);
                SetHighlightedZone(pl->GetSlot(), created.id);
                OpenZoneDetailMenu(pl, created.id);
            },
            [this, hPlayer]() {
                if (CCSPlayerController* pl = hPlayer.Get())
                    OpenDrawMenu(pl);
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
        m_promptFn(p->GetSlot(), "Enter name for new Box zone:", [this](CCSPlayerController* pl, const std::string& val) {
            if (!pl || val.empty()) return;
            CHandle<CCSPlayerController> hPlayer = pl->GetHandle();
            m_studio->StartZoneDraw(
                pl,
                val,
                ZoneShape::Box,
                [this, hPlayer](const ZoneDefinition& created) {
                    CCSPlayerController* owner = hPlayer.Get();
                    if (!owner) return;
                    m_store->PushUndo(PlayerActorName(owner), PlayerActorSteamId(owner), "DrawZone", created.name);
                    m_store->EditableDocumentMut().zones.push_back(created);
                    CommitDocChange(owner, "DrawZone", created.name);
                    SetHighlightedZone(owner->GetSlot(), created.id);
                    OpenZoneDetailMenu(owner, created.id);
                },
                [this, hPlayer]() {
                    if (CCSPlayerController* owner = hPlayer.Get())
                        OpenDrawMenu(owner);
                });
        });
    });
    b.root->AddMenuOption(Tr(slot, "menu.back", "[Back]"), [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });

    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenZoneListMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    ReleaseSoftLocksForSlot(slot);
    const auto& doc = m_store->EditableDocument();
    auto b = m_hud->BeginMenu(slot, Tr(slot, "menu.zones_list", "Zones List") + " (" + std::to_string(doc.zones.size()) + ")");
    b.onEnd = [this, slot](CCSPlayerController*, MenuEndReason) { ClearHighlightedZone(slot); };

    b.root->AddMenuOption(Tr(slot, "menu.back", "[Back]"), [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });
    if (doc.zones.empty())
    {
        b.root->AddText("(No zones defined on this map)");
    }
    for (const auto& z : doc.zones)
    {
        const std::string id = z.id;
        b.root->AddDynamicOption(
            [this, id](CCSPlayerController*) {
                const ZoneDefinition* zd = m_store ? m_store->FindZone(id, true) : nullptr;
                if (!zd) return std::string("[DELETED]");
                char buf[160];
                std::snprintf(buf, sizeof(buf), "%s %s [%s|P%d]",
                              zd->enabled ? "[ON]" : "[OFF]",
                              TruncateUtf8(zd->name, 20).c_str(),
                              ShapeLabel(zd->shape),
                              zd->priority);
                return std::string(buf);
            },
            [this, id](CCSPlayerController* p, ChatMenuOption&) {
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
    auto b = m_hud->BeginMenu(slot, title);
    b.onEnd = [this, slot](CCSPlayerController*, MenuEndReason) { ClearHighlightedZone(slot); };

    b.root->AddMenuOption("[Back]", [this, applyTargetZoneId](CCSPlayerController* p, ChatMenuOption&) {
        if (applyTargetZoneId.empty()) OpenMainMenu(p);
        else OpenZoneDetailMenu(p, applyTargetZoneId);
    });

    for (const auto& preset : m_store->Presets())
    {
        const std::string pid = preset.id;
        const std::string label = TruncateUtf8(preset.displayName, 34);
        b.root->AddMenuOption(label, [this, pid, applyTargetZoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (applyTargetZoneId.empty())
            {
                // Stay right on the current page of Presets while creating box zones!
                QuickCreateBoxAtPlayer(p, pid, pid, false);
            }
            else
            {
                if (MutateZone(p, applyTargetZoneId, "ApplyPreset", [&](ZoneDefinition& z) {
                    m_store->ApplyPresetToZone(pid, z);
                }))
                {
                    if (m_hud)
                        m_hud->SendChat(p->GetSlot(), "Preset applied: " + pid);
                }
            }
        }).StayOnPage = true;
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::PopulateSpawnsPage(IBaseMenu* page, int slot)
{
    if (!page || !m_store) return;
    const auto& spawns = m_store->EditableDocument().spawns;

    page->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });

    auto addSpawn = [this, page](CCSPlayerController* p, ZoneTeam team) {
        CCSPlayerPawn* pawn = p->GetPlayerPawn();
        if (!pawn || !pawn->IsAlive()) return;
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
        if (m_hud)
        {
            m_hud->SendChat(p->GetSlot(), "Added spawn: " + s.name);
            const int plSlot = p->GetSlot();
            m_hud->RefreshActiveMenuInPlace(plSlot, page, [this, plSlot](IBaseMenu* target) {
                PopulateSpawnsPage(target, plSlot);
            });
        }
    };

    page->AddMenuOption("+ Add Spawn Here (All)", [addSpawn](CCSPlayerController* p, ChatMenuOption&) { addSpawn(p, ZoneTeam::All); }).StayOnPage = true;
    page->AddMenuOption("+ Add Spawn Here (T)", [addSpawn](CCSPlayerController* p, ChatMenuOption&) { addSpawn(p, ZoneTeam::T); }).StayOnPage = true;
    page->AddMenuOption("+ Add Spawn Here (CT)", [addSpawn](CCSPlayerController* p, ChatMenuOption&) { addSpawn(p, ZoneTeam::CT); }).StayOnPage = true;

    for (const auto& sp : spawns)
    {
        const std::string sid = sp.id;
        page->AddMenuOption("Del: " + TruncateUtf8(sp.name, 22) + " [" + TeamLabel(sp.team) + "]", [this, page, sid](CCSPlayerController* p, ChatMenuOption&) {
            m_store->PushUndo(PlayerActorName(p), PlayerActorSteamId(p), "DeleteSpawn", sid);
            auto& vec = m_store->EditableDocumentMut().spawns;
            vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const CustomSpawnDefinition& x) { return x.id == sid; }), vec.end());
            CommitDocChange(p, "DeleteSpawn", sid);
            if (m_hud)
            {
                const int plSlot = p->GetSlot();
                m_hud->RefreshActiveMenuInPlace(plSlot, page, [this, plSlot](IBaseMenu* target) {
                    PopulateSpawnsPage(target, plSlot);
                });
            }
        }).StayOnPage = true;
    }
    (void)slot;
}

void ZoneMenus::OpenSpawnsMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "CustomSpawns");
    b.root->SetDynamicTitle([this](CCSPlayerController*) {
        return "CustomSpawns (" + std::to_string(m_store ? m_store->EditableDocument().spawns.size() : 0) + ")";
    });
    PopulateSpawnsPage(b.root, slot);
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenValidatorMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    const auto issues = ZoneValidator::ValidateDocument(m_store->EditableDocument(), m_store->Config().maxBeamBudget);
    auto b = m_hud->BeginMenu(slot, "Validator (" + std::to_string(issues.size()) + " issues)");
    b.onEnd = [this, slot](CCSPlayerController*, MenuEndReason) { ClearHighlightedZone(slot); };

    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });
    if (issues.empty())
    {
        b.root->AddText("No warnings or errors found!");
    }
    for (const auto& iss : issues)
    {
        const std::string zid = iss.zoneId;
        const std::string tag = (iss.severity == ValidationSeverity::Error) ? "[ERR] " : "[WRN] ";
        b.root->AddMenuOption(TruncateUtf8(tag + iss.zoneName + ": " + iss.message, 38), [this, zid](CCSPlayerController* p, ChatMenuOption&) {
            if (!zid.empty())
            {
                SetHighlightedZone(p->GetSlot(), zid);
                OpenZoneDetailMenu(p, zid);
            }
        });
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenStudioToolsMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    const bool isAdmin = IsAdmin(player);
    auto b = m_hud->BeginMenu(slot, "Studio / Workflow Tools");

    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenMainMenu(p); });

    b.root->AddDynamicOption(
        [this](CCSPlayerController*) {
            if (!m_store) return std::string("Draft Mode");
            return m_store->IsDraftMode()
                ? std::string("Publish Draft to Live [ADMIN]")
                : std::string("Enter Draft Mode (Staged)");
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_store) return;
            if (!m_store->IsDraftMode())
            {
                m_store->BeginDraft();
                if (m_hud) m_hud->SendChat(p->GetSlot(), "Entered Draft Mode.");
            }
            else
            {
                if (!IsAdmin(p))
                {
                    if (m_hud) m_hud->SendChat(p->GetSlot(), "Requires zones.admin.");
                    return;
                }
                m_store->PublishDraft(PlayerActorName(p), PlayerActorSteamId(p));
                if (m_hud) m_hud->SendChat(p->GetSlot(), "Draft published to Live.");
            }
        }).StayOnPage = true;

    b.root->AddDynamicOption(
        [this](CCSPlayerController*) {
            if (!m_store) return std::string("Discard / Restore Draft");
            if (m_store->IsDraftMode()) return std::string("Discard Draft");
            return m_store->HasDraftAutoSave()
                ? std::string("Restore Draft Auto-Save")
                : std::string("No Draft Auto-Save");
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_store) return;
            if (m_store->IsDraftMode())
            {
                m_store->DiscardDraft();
                m_store->NotifyDocumentChanged();
                if (m_hud) m_hud->SendChat(p->GetSlot(), "Draft discarded.");
            }
            else if (m_store->HasDraftAutoSave())
            {
                m_store->RestoreDraftAutoSave(PlayerActorName(p), PlayerActorSteamId(p));
                m_store->NotifyDocumentChanged();
                if (m_hud) m_hud->SendChat(p->GetSlot(), "Draft auto-save restored.");
            }
        }).StayOnPage = true;

    b.root->AddMenuOption("Undo Last Change", [this](CCSPlayerController* p, ChatMenuOption&) {
        if (m_store->Undo())
        {
            m_store->NotifyDocumentChanged();
            if (m_hud) m_hud->SendChat(p->GetSlot(), "Undo applied.");
        }
        else if (m_hud)
        {
            m_hud->SendChat(p->GetSlot(), "Nothing to undo.");
        }
    }).StayOnPage = true;

    b.root->AddMenuOption("Redo Change", [this](CCSPlayerController* p, ChatMenuOption&) {
        if (m_store->Redo())
        {
            m_store->NotifyDocumentChanged();
            if (m_hud) m_hud->SendChat(p->GetSlot(), "Redo applied.");
        }
        else if (m_hud)
        {
            m_hud->SendChat(p->GetSlot(), "Nothing to redo.");
        }
    }).StayOnPage = true;

    b.root->AddDynamicOption(
        [this](CCSPlayerController*) {
            return "Trash Bin (" + std::to_string(m_store ? m_store->ListTrash().size() : 0) + ")";
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            OpenTrashMenu(p);
        });

    if (isAdmin)
    {
        b.root->AddMenuOption(Tr(slot, "menu.layers_phase", "Layers / Phase [ADMIN]"), [this](CCSPlayerController* p, ChatMenuOption&) {
            OpenLayersPhaseMenu(p);
        });
        b.root->AddMenuOption(Tr(slot, "menu.backups", "Backups / Rollback [ADMIN]"), [this](CCSPlayerController* p, ChatMenuOption&) {
            OpenBackupsMenu(p);
        });
        b.root->AddDynamicOption(
            [this, slot](CCSPlayerController*) {
                return Tr(slot, "menu.profiles", "Map Profiles") + " (" + (m_store ? m_store->ActiveProfile() : std::string("default")) + ")";
            },
            [this](CCSPlayerController* p, ChatMenuOption&) {
                OpenProfilesMenu(p);
            });
    }

    if (m_engine)
    {
        const std::string uiKind = (m_hud && m_hud->HasCustomhud()) ? "HudMenu" : "CenterHTML";
        b.root->AddText("Beams:" + std::to_string(m_engine->Renderer().TotalManagedBeams()) + " | " + uiKind);
    }

    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::PopulateTrashPage(IBaseMenu* page, int slot)
{
    if (!page || !m_store) return;
    page->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenStudioToolsMenu(p); });
    const auto& trash = m_store->ListTrash();
    if (trash.empty())
    {
        page->AddText("(Trash bin is empty)");
    }
    for (const auto& t : trash)
    {
        const int tid = t.trashId;
        page->AddMenuOption("Restore #" + std::to_string(tid) + ": " + TruncateUtf8(t.zone.name, 22), [this, page, tid](CCSPlayerController* p, ChatMenuOption&) {
            TrashZoneEntry restored;
            if (m_store->RestoreFromTrash(tid, PlayerActorName(p), PlayerActorSteamId(p), &restored))
            {
                m_store->NotifyDocumentChanged();
                if (m_hud)
                {
                    m_hud->SendChat(p->GetSlot(), "Restored: " + restored.zone.name);
                    const int plSlot = p->GetSlot();
                    m_hud->RefreshActiveMenuInPlace(plSlot, page, [this, plSlot](IBaseMenu* target) {
                        PopulateTrashPage(target, plSlot);
                    });
                }
            }
        }).StayOnPage = true;
    }
    (void)slot;
}

void ZoneMenus::OpenTrashMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Trash Bin");
    PopulateTrashPage(b.root, slot);
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenBackupsMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    if (!IsAdmin(player))
    {
        if (m_hud) m_hud->SendChat(player->GetSlot(), "Requires zones.admin.");
        return;
    }
    const int slot = player->GetSlot();
    const auto backups = m_store->ListBackups();
    auto b = m_hud->BeginMenu(slot, "Backups (" + std::to_string(backups.size()) + ")");
    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenStudioToolsMenu(p); });
    if (backups.empty())
        b.root->AddText("(No backups yet)");
    for (const auto& file : backups)
    {
        b.root->AddMenuOption("Rollback: " + TruncateUtf8(file, 26), [this, file](CCSPlayerController* p, ChatMenuOption&) {
            if (!IsAdmin(p)) return;
            if (m_store->RollbackToBackup(file))
            {
                m_store->NotifyDocumentChanged();
                m_hud->SendChat(p->GetSlot(), "Rolled back to: " + file);
            }
        }).StayOnPage = true;
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenProfilesMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    if (!IsAdmin(player))
    {
        if (m_hud) m_hud->SendChat(player->GetSlot(), "Requires zones.admin.");
        return;
    }
    const int slot = player->GetSlot();
    const auto profiles = m_store->ListProfilesForCurrentMap();
    auto b = m_hud->BeginMenu(slot, "Profiles (" + m_store->ActiveProfile() + ")");
    b.root->SetDynamicTitle([this](CCSPlayerController*) {
        return "Profiles (" + (m_store ? m_store->ActiveProfile() : std::string("default")) + ")";
    });
    b.root->AddMenuOption("[Back]", [this](CCSPlayerController* p, ChatMenuOption&) { OpenStudioToolsMenu(p); });
    b.root->AddMenuOption("+ New / Switch Profile...", [this](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_promptFn || !IsAdmin(p)) return;
        m_hud->ClosePlayerMenu(p);
        m_promptFn(p->GetSlot(), "Enter profile name:", [this](CCSPlayerController* pl, const std::string& name) {
            if (!pl || name.empty() || !IsAdmin(pl)) return;
            const std::string curMap = m_store->CurrentMap();
            m_store->LoadMap(curMap, name);
            m_store->NotifyDocumentChanged();
            OpenProfilesMenu(pl);
        });
    });
    for (const auto& prof : profiles)
    {
        b.root->AddDynamicOption(
            [this, prof](CCSPlayerController*) {
                return prof + (m_store && prof == m_store->ActiveProfile() ? " [ACTIVE]" : "");
            },
            [this, prof](CCSPlayerController* p, ChatMenuOption&) {
                if (!IsAdmin(p)) return;
                const std::string curMap = m_store->CurrentMap();
                m_store->LoadMap(curMap, prof);
                m_store->NotifyDocumentChanged();
                if (m_hud) m_hud->SendChat(p->GetSlot(), "Switched profile: " + prof);
            }).StayOnPage = true;
    }
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::PopulateLayersPhasePage(IBaseMenu* page, int slot)
{
    if (!page || !m_store) return;
    page->AddMenuOption(Tr(slot, "menu.back", "[Back]"), [this](CCSPlayerController* p, ChatMenuOption&) { OpenStudioToolsMenu(p); });

    page->AddDynamicOption(
        [this, slot](CCSPlayerController*) {
            const std::string& ph = m_store ? m_store->EditableDocument().activePhaseId : std::string();
            return Tr(slot, "menu.active_phase", "Active Phase") + ": " + (ph.empty() ? "(none)" : TruncateUtf8(ph, 18));
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_promptFn || !IsAdmin(p)) return;
            m_hud->ClosePlayerMenu(p);
            m_promptFn(p->GetSlot(), "Phase ID (or 'clear'):", [this](CCSPlayerController* pl, const std::string& val) {
                if (!pl || !IsAdmin(pl)) return;
                m_store->PushUndo(PlayerActorName(pl), PlayerActorSteamId(pl), "SetPhase", val);
                if (val == "clear" || val == "none" || val == "off")
                    m_store->EditableDocumentMut().activePhaseId.clear();
                else
                    m_store->EditableDocumentMut().activePhaseId = val;
                CommitDocChange(pl, "SetPhase", val);
                OpenLayersPhaseMenu(pl);
            });
        });

    page->AddMenuOption(Tr(slot, "menu.add_layer", "+ Add / Toggle Layer..."), [this](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_promptFn || !IsAdmin(p)) return;
        m_hud->ClosePlayerMenu(p);
        m_promptFn(p->GetSlot(), "Enter layer name:", [this](CCSPlayerController* pl, const std::string& val) {
            if (!pl || val.empty() || !IsAdmin(pl)) return;
            m_store->PushUndo(PlayerActorName(pl), PlayerActorSteamId(pl), "ToggleLayer", val);
            auto& layers = m_store->EditableDocumentMut().activeLayers;
            auto it = std::find(layers.begin(), layers.end(), val);
            if (it != layers.end()) layers.erase(it);
            else layers.push_back(val);
            CommitDocChange(pl, "ToggleLayer", val);
            OpenLayersPhaseMenu(pl);
        });
    });

    // Collect union of activeLayers and zone mapLayer names
    std::vector<std::string> allLayers;
    const auto& doc = m_store->EditableDocument();
    auto pushUnique = [&](const std::string& name) {
        if (name.empty()) return;
        if (std::find(allLayers.begin(), allLayers.end(), name) == allLayers.end())
            allLayers.push_back(name);
    };
    for (const auto& l : doc.activeLayers) pushUnique(l);
    for (const auto& z : doc.zones) pushUnique(z.mapLayer);

    if (allLayers.empty())
    {
        page->AddText("(No map layers configured)");
    }
    for (const auto& lname : allLayers)
    {
        page->AddDynamicOption(
            [this, lname](CCSPlayerController*) {
                const auto& act = m_store->EditableDocument().activeLayers;
                const bool on = std::find(act.begin(), act.end(), lname) != act.end();
                return "Layer: " + TruncateUtf8(lname, 20) + " " + BoolTag(on);
            },
            [this, lname](CCSPlayerController* p, ChatMenuOption&) {
                if (!IsAdmin(p)) return;
                m_store->PushUndo(PlayerActorName(p), PlayerActorSteamId(p), "ToggleLayer", lname);
                auto& act = m_store->EditableDocumentMut().activeLayers;
                auto it = std::find(act.begin(), act.end(), lname);
                if (it != act.end()) act.erase(it);
                else act.push_back(lname);
                CommitDocChange(p, "ToggleLayer", lname);
            }).StayOnPage = true;
    }
}

void ZoneMenus::OpenLayersPhaseMenu(CCSPlayerController* player)
{
    if (!player || !m_store) return;
    if (!IsAdmin(player))
    {
        if (m_hud) m_hud->SendChat(player->GetSlot(), "Requires zones.admin.");
        return;
    }
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, Tr(slot, "menu.layers_phase", "Layers / Phase [ADMIN]"));
    PopulateLayersPhasePage(b.root, slot);
    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenZoneDetailMenu(CCSPlayerController* player, const std::string& zoneId)
{
    OpenDetailSubmenu(player, zoneId, DetailSub::Main);
}

void ZoneMenus::PopulateLinksPage(IBaseMenu* page, int slot, const std::string& zoneId)
{
    if (!page || !m_store) return;
    const ZoneDefinition* z = m_store->FindZone(zoneId, true);
    if (!z)
    {
        page->AddText("(Zone no longer exists)");
        return;
    }

    page->AddMenuOption("+ Add Mini Zone Link", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        OpenLinkAddTriggerMenu(p, zoneId);
    });

    if (z->links.empty())
    {
        page->AddText("(No links configured)");
    }

    for (const auto& lnk : z->links)
    {
        std::string targetName = lnk.targetZoneId;
        if (const auto* tz = m_store->FindZone(lnk.targetZoneId, true)) targetName = tz->name;
        const std::string text = TruncateUtf8(
            std::string(LinkTriggerLabel(lnk.trigger)) + ":" + LinkActionLabel(lnk.action) + " " + targetName + " [X]", 36);
        const ZoneLink linkCopy = lnk;
        page->AddMenuOption(text, [this, page, zoneId, linkCopy](CCSPlayerController* p, ChatMenuOption&) {
            if (MutateZone(p, zoneId, "RemoveLink", [linkCopy](ZoneDefinition& zd) {
                auto it = std::find_if(zd.links.begin(), zd.links.end(), [&](const ZoneLink& item) {
                    return LinksEqual(item, linkCopy);
                });
                if (it != zd.links.end())
                    zd.links.erase(it);
            }))
            {
                if (m_hud)
                {
                    const int plSlot = p->GetSlot();
                    m_hud->RefreshActiveMenuInPlace(plSlot, page, [this, plSlot, zoneId](IBaseMenu* target) {
                        PopulateLinksPage(target, plSlot, zoneId);
                    });
                }
            }
        }).StayOnPage = true;
    }
    (void)slot;
}

void ZoneMenus::PopulateFacesPage(IBaseMenu* page, int slot, const std::string& zoneId)
{
    if (!page || !m_store) return;
    page->AddDynamicOption(
        [this, slot](CCSPlayerController* p) {
            const int s = p ? p->GetSlot() : slot;
            return Tr(slot, "menu.step_size", "Step Size") + ": " + std::to_string(static_cast<int>(GetNudgeStep(s))) + "u";
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (p) CycleNudgeStep(p->GetSlot());
        }).StayOnPage = true;

    auto addFace = [&](const char* label, Vec3 normal, float sign) {
        page->AddDynamicOption(
            [this, slot, label, sign](CCSPlayerController* p) {
                const int step = static_cast<int>(GetNudgeStep(p ? p->GetSlot() : slot));
                return std::string(label) + " (" + (sign > 0.0f ? "+" : "-") + std::to_string(step) + "u)";
            },
            [this, zoneId, normal, sign](CCSPlayerController* p, ChatMenuOption&) {
                const float amt = sign * GetNudgeStep(p ? p->GetSlot() : 0);
                MutateZone(p, zoneId, "FaceNudge", [&](ZoneDefinition& zd) { ZoneGeometry::NudgeFace(zd, normal, amt); });
            }).StayOnPage = true;
    };

    addFace("+X Grow", {1, 0, 0}, 1.0f);
    addFace("+X Shrink", {1, 0, 0}, -1.0f);
    addFace("-X Grow", {-1, 0, 0}, 1.0f);
    addFace("-X Shrink", {-1, 0, 0}, -1.0f);
    addFace("+Y Grow", {0, 1, 0}, 1.0f);
    addFace("+Y Shrink", {0, 1, 0}, -1.0f);
    addFace("-Y Grow", {0, -1, 0}, 1.0f);
    addFace("-Y Shrink", {0, -1, 0}, -1.0f);
    addFace("+Z Top Grow", {0, 0, 1}, 1.0f);
    addFace("+Z Top Shrink", {0, 0, 1}, -1.0f);
    addFace("-Z Floor Grow", {0, 0, -1}, 1.0f);
    addFace("-Z Floor Shrink", {0, 0, -1}, -1.0f);
}

void ZoneMenus::PopulateMovePage(IBaseMenu* page, int slot, const std::string& zoneId)
{
    if (!page || !m_store) return;
    page->AddDynamicOption(
        [this, slot](CCSPlayerController* p) {
            const int s = p ? p->GetSlot() : slot;
            return Tr(slot, "menu.step_size", "Step Size") + ": " + std::to_string(static_cast<int>(GetNudgeStep(s))) + "u";
        },
        [this](CCSPlayerController* p, ChatMenuOption&) {
            if (p) CycleNudgeStep(p->GetSlot());
        }).StayOnPage = true;

    auto addMove = [&](const char* label, float sx, float sy, float sz) {
        page->AddDynamicOption(
            [this, slot, label](CCSPlayerController* p) {
                const int step = static_cast<int>(GetNudgeStep(p ? p->GetSlot() : slot));
                return std::string(label) + " (" + std::to_string(step) + "u)";
            },
            [this, zoneId, sx, sy, sz](CCSPlayerController* p, ChatMenuOption&) {
                const float step = GetNudgeStep(p ? p->GetSlot() : 0);
                MutateZone(p, zoneId, "MoveZone", [&](ZoneDefinition& zd) {
                    ZoneGeometry::Offset(zd, sx * step, sy * step, sz * step);
                });
            }).StayOnPage = true;
    };

    addMove("Move +X", 1.0f, 0.0f, 0.0f);
    addMove("Move -X", -1.0f, 0.0f, 0.0f);
    addMove("Move +Y", 0.0f, 1.0f, 0.0f);
    addMove("Move -Y", 0.0f, -1.0f, 0.0f);
    addMove("Move +Z (Up)", 0.0f, 0.0f, 1.0f);
    addMove("Move -Z (Down)", 0.0f, 0.0f, -1.0f);

    page->AddMenuOption(Tr(slot, "menu.move_to_me", "Move Center To Me"), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        CCSPlayerPawn* pawn = p ? p->GetPlayerPawn() : nullptr;
        if (!pawn || !pawn->IsAlive()) return;
        const Vector pos = pawn->GetAbsOrigin();
        MutateZone(p, zoneId, "MoveToPlayer", [&](ZoneDefinition& zd) {
            const Vec3 cur = ZoneGeometry::GetCenter(zd);
            ZoneGeometry::Offset(zd, pos.x - cur.x, pos.y - cur.y, pos.z - zd.mins.z);
        });
    }).StayOnPage = true;
}

void ZoneMenus::PopulateDetailSubmenuPage(IBaseMenu* page, int slot, const std::string& zoneId, DetailSub sub, HudBridge::MenuBuilder* builder)
{
    if (!page || !m_store) return;
    const ZoneDefinition* z = m_store->FindZone(zoneId, true);
    if (!z) return;

    if (sub == DetailSub::Geometry)
    {
        page->AddDynamicOption(
            [this, slot](CCSPlayerController* p) {
                const int s = p ? p->GetSlot() : slot;
                return Tr(slot, "menu.step_size", "Step Size") + ": " + std::to_string(static_cast<int>(GetNudgeStep(s))) + "u";
            },
            [this](CCSPlayerController* p, ChatMenuOption&) {
                if (p) CycleNudgeStep(p->GetSlot());
            }).StayOnPage = true;

        if (builder && m_hud)
        {
            IBaseMenu* pgFaces = builder->AddPage(slot, *m_hud, TruncateUtf8(z->name, 18) + " - 6-Face Bounds");
            IBaseMenu* pgMove = builder->AddPage(slot, *m_hud, TruncateUtf8(z->name, 18) + " - Move / Offset");
            PopulateFacesPage(pgFaces, slot, zoneId);
            PopulateMovePage(pgMove, slot, zoneId);
            page->AddSubmenu(Tr(slot, "menu.faces_6", "6-Face Bounds (+/-X/Y/Z)"), pgFaces);
            page->AddSubmenu(Tr(slot, "menu.move_offset", "Move / Offset Zone"), pgMove);
        }

        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Priority: ") + std::to_string(zd ? zd->priority : 0) + " (+1)";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Priority+1", [](ZoneDefinition& zd) { zd.priority += 1; });
            }).StayOnPage = true;
        page->AddMenuOption("Priority -1", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            MutateZone(p, zoneId, "Priority-1", [](ZoneDefinition& zd) { zd.priority -= 1; });
        }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Exclusion Hole ") + BoolTag(zd && zd->isExclusion);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ToggleExclusion", [](ZoneDefinition& zd) { zd.isExclusion = !zd.isExclusion; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Locked ") + BoolTag(zd && zd->locked);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ToggleLocked", [](ZoneDefinition& zd) { zd.locked = !zd.locked; }, true);
            }).StayOnPage = true;

        if (z->shape == ZoneShape::Cylinder || z->shape == ZoneShape::Sphere)
        {
            page->AddDynamicOption(
                [this, slot, zoneId](CCSPlayerController* p) {
                    const auto* zd = m_store->FindZone(zoneId, true);
                    const int step = static_cast<int>(GetNudgeStep(p ? p->GetSlot() : slot));
                    return "Radius: " + std::to_string(zd ? static_cast<int>(zd->radius) : 0) + " (+" + std::to_string(step) + "u)";
                },
                [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                    const float step = GetNudgeStep(p ? p->GetSlot() : 0);
                    MutateZone(p, zoneId, "Radius+", [step](ZoneDefinition& zd) { zd.radius += step; });
                }).StayOnPage = true;
            page->AddDynamicOption(
                [this, slot](CCSPlayerController* p) {
                    const int step = static_cast<int>(GetNudgeStep(p ? p->GetSlot() : slot));
                    return "Radius (-" + std::to_string(step) + "u)";
                },
                [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                    const float step = GetNudgeStep(p ? p->GetSlot() : 0);
                    MutateZone(p, zoneId, "Radius-", [step](ZoneDefinition& zd) { zd.radius = std::max(16.0f, zd.radius - step); });
                }).StayOnPage = true;
        }
    }
    else if (sub == DetailSub::Appearance)
    {
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Border: ") + BorderStyleLabel(zd ? zd->borderStyle : ZoneBorderStyle::Wireframe);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "BorderStyle", [](ZoneDefinition& zd) { zd.borderStyle = CycleEnum(zd.borderStyle, 5); });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Color (" + (zd ? zd->colorHex : std::string("#00C8FF")) + ")...";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                if (!m_promptFn) return;
                m_hud->ClosePlayerMenu(p);
                m_promptFn(p->GetSlot(), "Enter hex color (e.g. #00FF88):", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
                    MutateZone(pl, zoneId, "ColorHex", [&](ZoneDefinition& zd) { zd.colorHex = val; });
                    OpenDetailSubmenu(pl, zoneId, DetailSub::Appearance);
                });
            });
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Messages ") + BoolTag(zd && zd->messages);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ToggleMessages", [](ZoneDefinition& zd) { zd.messages = !zd.messages; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Proximity: ") + std::to_string(zd ? static_cast<int>(zd->proximityVisibleDistance) : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Proximity", [](ZoneDefinition& zd) {
                    zd.proximityVisibleDistance = (zd.proximityVisibleDistance < 1.0f) ? 350.0f : (zd.proximityVisibleDistance < 600.0f ? 700.0f : 0.0f);
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("ScreenFade: ") + ((zd && !zd->screenFadeColorHex.empty()) ? zd->screenFadeColorHex : "OFF");
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ScreenFade", [](ZoneDefinition& zd) {
                    zd.screenFadeColorHex = zd.screenFadeColorHex.empty() ? zd.colorHex : "";
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("ScreenShake: ") + FormatFloat1(zd ? zd->screenShakeAmplitude : 0.0f);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ScreenShake", [](ZoneDefinition& zd) {
                    if (zd.screenShakeAmplitude < 0.5f) zd.screenShakeAmplitude = 2.0f;
                    else if (zd.screenShakeAmplitude < 4.5f) zd.screenShakeAmplitude = 5.0f;
                    else if (zd.screenShakeAmplitude < 9.5f) zd.screenShakeAmplitude = 10.0f;
                    else zd.screenShakeAmplitude = 0.0f;
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Callout: " + ((zd && !zd->calloutName.empty()) ? TruncateUtf8(zd->calloutName, 20) : std::string("(none)")) + "...";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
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
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Team: ") + TeamLabel(zd ? zd->team : ZoneTeam::All);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Team", [](ZoneDefinition& zd) { zd.team = CycleEnum(zd.team, 3); });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Block Entry ") + BoolTag(zd && zd->blockEntry);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "BlockEntry", [](ZoneDefinition& zd) { zd.blockEntry = !zd.blockEntry; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("One-Way: ") + OneWayLabel(zd ? zd->oneWayMode : OneWayMode::None);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "OneWay", [](ZoneDefinition& zd) { zd.oneWayMode = CycleEnum(zd.oneWayMode, 3); });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Max Players: ") + std::to_string(zd ? zd->maxPlayers : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "MaxPlayers", [](ZoneDefinition& zd) { zd.maxPlayers = (zd.maxPlayers >= 16) ? 0 : (zd.maxPlayers + 1); });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Queue Full ") + BoolTag(zd && zd->queueEnabled);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Queue", [](ZoneDefinition& zd) { zd.queueEnabled = !zd.queueEnabled; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Min Players: ") + std::to_string(zd ? zd->blockBelowPlayers : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "BlockBelow", [](ZoneDefinition& zd) { zd.blockBelowPlayers = (zd.blockBelowPlayers >= 16) ? 0 : (zd.blockBelowPlayers + 2); });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Anti-Camp: ") + std::to_string(zd ? static_cast<int>(zd->antiCampSeconds) : 0) + "s";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "AntiCamp", [](ZoneDefinition& zd) {
                    zd.antiCampSeconds = (zd.antiCampSeconds < 1.0f) ? 5.0f : (zd.antiCampSeconds < 9.0f ? 10.0f : 0.0f);
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Anti-Rush: ") + std::to_string(zd ? static_cast<int>(zd->antiRushSeconds) : 0) + "s";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "AntiRush", [](ZoneDefinition& zd) {
                    if (zd.antiRushSeconds < 1.0f) zd.antiRushSeconds = 5.0f;
                    else if (zd.antiRushSeconds < 9.0f) zd.antiRushSeconds = 10.0f;
                    else if (zd.antiRushSeconds < 14.0f) zd.antiRushSeconds = 15.0f;
                    else if (zd.antiRushSeconds < 19.0f) zd.antiRushSeconds = 20.0f;
                    else if (zd.antiRushSeconds < 29.0f) zd.antiRushSeconds = 30.0f;
                    else zd.antiRushSeconds = 0.0f;
                });
            }).StayOnPage = true;
    }
    else if (sub == DetailSub::Combat)
    {
        auto addTog = [&](const std::string& lbl, auto getter, auto fn) {
            page->AddDynamicOption(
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
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Damage: ") + FormatFloat1(zd ? zd->damageMultiplier : 1.0f) + "x";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "DamageMult", [](ZoneDefinition& zd) {
                    if (zd.damageMultiplier < 0.9f) zd.damageMultiplier = 1.0f;
                    else if (zd.damageMultiplier < 1.4f) zd.damageMultiplier = 1.5f;
                    else if (zd.damageMultiplier < 1.9f) zd.damageMultiplier = 2.0f;
                    else zd.damageMultiplier = 0.5f;
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Hazard DPS: ") + std::to_string(zd ? static_cast<int>(zd->hazardDamagePerSecond) : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "HazardDPS", [](ZoneDefinition& zd) {
                    zd.hazardDamagePerSecond = (zd.hazardDamagePerSecond < 1.0f) ? 10.0f : (zd.hazardDamagePerSecond < 25.0f ? 25.0f : 0.0f);
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Reflect Dmg: ") + std::to_string(zd ? static_cast<int>(zd->reflectDamagePercent) : 0) + "%";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ReflectDmg", [](ZoneDefinition& zd) {
                    if (zd.reflectDamagePercent < 1.0f) zd.reflectDamagePercent = 25.0f;
                    else if (zd.reflectDamagePercent < 49.0f) zd.reflectDamagePercent = 50.0f;
                    else if (zd.reflectDamagePercent < 99.0f) zd.reflectDamagePercent = 100.0f;
                    else zd.reflectDamagePercent = 0.0f;
                });
            }).StayOnPage = true;
    }
    else if (sub == DetailSub::Physics)
    {
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Gravity ") + BoolTag(zd && zd->gravity) + " (" + FormatFloat1(zd ? zd->gravityScale : 1.0f) + "x)";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "Gravity", [](ZoneDefinition& zd) {
                    if (!zd.gravity) { zd.gravity = true; zd.gravityScale = 0.4f; }
                    else if (zd.gravityScale < 0.7f) zd.gravityScale = 1.5f;
                    else zd.gravity = false;
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("SpeedScale: ") + FormatFloat1(zd ? zd->speedScale : 1.0f) + "x";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "SpeedScale", [](ZoneDefinition& zd) {
                    if (zd.speedScale < 0.9f) zd.speedScale = 1.0f;
                    else if (zd.speedScale < 1.3f) zd.speedScale = 1.4f;
                    else if (zd.speedScale < 1.7f) zd.speedScale = 1.8f;
                    else zd.speedScale = 0.7f;
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("NoBlock ") + BoolTag(zd && zd->noBlock);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "NoBlock", [](ZoneDefinition& zd) { zd.noBlock = !zd.noBlock; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("JumpPad ") + BoolTag(zd && zd->jumpPad);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "JumpPad", [](ZoneDefinition& zd) { zd.jumpPad = !zd.jumpPad; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("ForceField: ") + ForceFieldLabel(zd ? zd->forceFieldKind : ZoneForceFieldKind::None);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ForceField", [](ZoneDefinition& zd) { zd.forceFieldKind = CycleEnum(zd.forceFieldKind, 5); });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("IceFloor ") + BoolTag(zd && zd->iceFloor);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "IceFloor", [](ZoneDefinition& zd) { zd.iceFloor = !zd.iceFloor; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("AutoBhop ") + BoolTag(zd && zd->autoBhop);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "AutoBhop", [](ZoneDefinition& zd) { zd.autoBhop = !zd.autoBhop; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Teleport ") + BoolTag(zd && zd->teleportEnabled);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "TeleportToggle", [](ZoneDefinition& zd) { zd.teleportEnabled = !zd.teleportEnabled; });
            }).StayOnPage = true;
        page->AddMenuOption("Set Teleport Target = Here", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            CCSPlayerPawn* pawn = p->GetPlayerPawn();
            if (pawn && pawn->IsAlive())
            {
                const Vector pos = pawn->GetAbsOrigin();
                const QAngle ang = pawn->GetAbsRotation();
                if (MutateZone(p, zoneId, "SetTeleportHere", [&](ZoneDefinition& zd) {
                    zd.teleportEnabled = true;
                    zd.teleportTarget = {pos.x, pos.y, pos.z + 2.0f};
                    zd.teleportAngles = {ang.x, ang.y, 0.0f};
                }))
                {
                    if (m_hud) m_hud->SendChat(p->GetSlot(), "Teleport target updated.");
                }
            }
        }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Preserve Vel ") + BoolTag(zd && zd->preserveVelocity);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "PreserveVel", [](ZoneDefinition& zd) { zd.preserveVelocity = !zd.preserveVelocity; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("FallReset ") + BoolTag(zd && zd->fallReset);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "FallReset", [](ZoneDefinition& zd) { zd.fallReset = !zd.fallReset; });
            }).StayOnPage = true;
    }
    else if (sub == DetailSub::Weapons)
    {
        auto addTog = [&](const std::string& lbl, auto getter, auto fn) {
            page->AddDynamicOption(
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
        addTog("KnifeOnly", [](const ZoneDefinition& zd) { return zd.knifeOnly; }, [](ZoneDefinition& zd) { zd.knifeOnly = !zd.knifeOnly; });
        addTog("NoPlant", [](const ZoneDefinition& zd) { return zd.noPlant; }, [](ZoneDefinition& zd) { zd.noPlant = !zd.noPlant; });
        addTog("StripWeapons", [](const ZoneDefinition& zd) { return zd.stripWeaponsOnEnter; }, [](ZoneDefinition& zd) { zd.stripWeaponsOnEnter = !zd.stripWeaponsOnEnter; });
        addTog("InfiniteAmmo", [](const ZoneDefinition& zd) { return zd.infiniteAmmo; }, [](ZoneDefinition& zd) { zd.infiniteAmmo = !zd.infiniteAmmo; });
        addTog("ProjBlocker", [](const ZoneDefinition& zd) { return zd.projectileBlocker; }, [](ZoneDefinition& zd) { zd.projectileBlocker = !zd.projectileBlocker; });
        addTog("AntiFlash", [](const ZoneDefinition& zd) { return zd.antiFlash; }, [](ZoneDefinition& zd) { zd.antiFlash = !zd.antiFlash; });
        addTog("EntityCleaner", [](const ZoneDefinition& zd) { return zd.entityCleaner; }, [](ZoneDefinition& zd) { zd.entityCleaner = !zd.entityCleaner; });
    }
    else if (sub == DetailSub::Loadout)
    {
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Loadout ") + BoolTag(zd && zd->loadoutEnabled);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "LoadoutToggle", [](ZoneDefinition& zd) { zd.loadoutEnabled = !zd.loadoutEnabled; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Restore Exit ") + BoolTag(zd && zd->restoreLoadoutOnExit);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "RestoreLoadout", [](ZoneDefinition& zd) { zd.restoreLoadoutOnExit = !zd.restoreLoadoutOnExit; });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Helmet ") + BoolTag(zd && zd->loadoutHelmet);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "LoadoutHelmet", [](ZoneDefinition& zd) { zd.loadoutHelmet = !zd.loadoutHelmet; });
            }).StayOnPage = true;
        page->AddMenuOption("+ Set AWP / Deagle / Knife", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (MutateZone(p, zoneId, "AddAwpPreset", [](ZoneDefinition& zd) {
                zd.loadoutEnabled = true;
                zd.loadoutWeapons = {"weapon_awp", "weapon_deagle", "weapon_knife"};
            }))
            {
                if (m_hud) m_hud->SendChat(p->GetSlot(), "Loadout set: AWP / Deagle / Knife.");
            }
        }).StayOnPage = true;
        page->AddMenuOption("+ Add Weapon By Name...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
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
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Clear Loadout Weapons (" + std::to_string(zd ? zd->loadoutWeapons.size() : 0) + ")";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ClearLoadoutWeapons", [](ZoneDefinition& zd) { zd.loadoutWeapons.clear(); });
            }).StayOnPage = true;
    }
    else if (sub == DetailSub::Modes)
    {
        auto addModeTog = [&](const std::string& lbl, auto getter, auto fn) {
            page->AddDynamicOption(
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
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return std::string("Voice: ") + VoiceLabel(zd ? zd->voiceMode : ZoneVoiceMode::None);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "VoiceMode", [](ZoneDefinition& zd) { zd.voiceMode = CycleEnum(zd.voiceMode, 3); });
            }).StayOnPage = true;
        addModeTog("KOTH Capture", [](const ZoneDefinition& zd) { return zd.captureEnabled; }, [](ZoneDefinition& zd) { zd.captureEnabled = !zd.captureEnabled; });
        addModeTog("Economy Yield", [](const ZoneDefinition& zd) { return zd.yieldEnabled; }, [](ZoneDefinition& zd) { zd.yieldEnabled = !zd.yieldEnabled; });
        page->AddDynamicOption(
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
        PopulateLinksPage(page, slot, zoneId);
    }
    else if (sub == DetailSub::Conditions)
    {
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Cooldown: " + std::to_string(zd ? static_cast<int>(zd->triggerCooldownSeconds) : 0) + "s";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "TriggerCooldown", [](ZoneDefinition& zd) {
                    if (zd.triggerCooldownSeconds < 0.5f) zd.triggerCooldownSeconds = 2.0f;
                    else if (zd.triggerCooldownSeconds < 4.5f) zd.triggerCooldownSeconds = 5.0f;
                    else if (zd.triggerCooldownSeconds < 9.5f) zd.triggerCooldownSeconds = 10.0f;
                    else if (zd.triggerCooldownSeconds < 29.5f) zd.triggerCooldownSeconds = 30.0f;
                    else if (zd.triggerCooldownSeconds < 59.5f) zd.triggerCooldownSeconds = 60.0f;
                    else zd.triggerCooldownSeconds = 0.0f;
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Max/Round: " + std::to_string(zd ? zd->maxTriggersPerRound : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "MaxTriggersRound", [](ZoneDefinition& zd) {
                    if (zd.maxTriggersPerRound == 0) zd.maxTriggersPerRound = 1;
                    else if (zd.maxTriggersPerRound == 1) zd.maxTriggersPerRound = 2;
                    else if (zd.maxTriggersPerRound == 2) zd.maxTriggersPerRound = 3;
                    else if (zd.maxTriggersPerRound < 5) zd.maxTriggersPerRound = 5;
                    else zd.maxTriggersPerRound = 0;
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Req Weapon: " + ((zd && !zd->requireWeaponClass.empty()) ? TruncateUtf8(zd->requireWeaponClass, 18) : std::string("(any)"));
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ReqWeapon", [](ZoneDefinition& zd) {
                    static const char* kPresets[] = {"", "weapon_knife", "weapon_awp", "weapon_ak47", "weapon_deagle", "weapon_c4"};
                    size_t idx = 0;
                    for (size_t i = 0; i < 6; ++i)
                    {
                        if (zd.requireWeaponClass == kPresets[i]) { idx = i + 1; break; }
                    }
                    zd.requireWeaponClass = kPresets[idx % 6];
                });
            }).StayOnPage = true;
        page->AddMenuOption("Set Req Weapon...", [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            if (!m_promptFn) return;
            m_hud->ClosePlayerMenu(p);
            m_promptFn(p->GetSlot(), "Weapon class (e.g. weapon_awp or 'clear'):", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
                MutateZone(pl, zoneId, "ReqWeaponPrompt", [&](ZoneDefinition& zd) {
                    zd.requireWeaponClass = (val == "clear" || val == "none") ? "" : val;
                });
                OpenDetailSubmenu(pl, zoneId, DetailSub::Conditions);
            });
        });
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Req HP <: " + std::to_string(zd ? zd->requireHealthBelow : 0);
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ReqHealthBelow", [](ZoneDefinition& zd) {
                    if (zd.requireHealthBelow == 0) zd.requireHealthBelow = 25;
                    else if (zd.requireHealthBelow < 50) zd.requireHealthBelow = 50;
                    else if (zd.requireHealthBelow < 75) zd.requireHealthBelow = 75;
                    else if (zd.requireHealthBelow < 100) zd.requireHealthBelow = 100;
                    else zd.requireHealthBelow = 0;
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                if (!zd || zd->scheduleIntervalSeconds <= 0.0f) return std::string("Schedule: OFF");
                return "Schedule: " + std::to_string(static_cast<int>(zd->scheduleActiveDurationSeconds)) + "s/" +
                       std::to_string(static_cast<int>(zd->scheduleIntervalSeconds)) + "s";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ScheduleCycle", [](ZoneDefinition& zd) {
                    if (zd.scheduleIntervalSeconds < 1.0f) { zd.scheduleIntervalSeconds = 30.0f; zd.scheduleActiveDurationSeconds = 15.0f; }
                    else if (zd.scheduleIntervalSeconds < 55.0f) { zd.scheduleIntervalSeconds = 60.0f; zd.scheduleActiveDurationSeconds = 20.0f; }
                    else if (zd.scheduleIntervalSeconds < 115.0f) { zd.scheduleIntervalSeconds = 120.0f; zd.scheduleActiveDurationSeconds = 30.0f; }
                    else { zd.scheduleIntervalSeconds = 0.0f; }
                });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Active Cond: " + (zd ? DescribeCondition(zd->activeWhenCondition) : std::string("None"));
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "ActiveCond", [](ZoneDefinition& zd) { CycleQuickCondition(zd.activeWhenCondition, true); });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Unblock Cond: " + (zd ? DescribeCondition(zd->disableBlockWhenCondition) : std::string("None"));
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                MutateZone(p, zoneId, "UnblockCond", [](ZoneDefinition& zd) { CycleQuickCondition(zd.disableBlockWhenCondition, false); });
            }).StayOnPage = true;
        page->AddDynamicOption(
            [this, zoneId](CCSPlayerController*) {
                const auto* zd = m_store->FindZone(zoneId, true);
                return "Map Layer: " + ((zd && !zd->mapLayer.empty()) ? TruncateUtf8(zd->mapLayer, 18) : std::string("(none)")) + "...";
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                if (!m_promptFn) return;
                m_hud->ClosePlayerMenu(p);
                m_promptFn(p->GetSlot(), "Map Layer name (or 'clear'):", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
                    MutateZone(pl, zoneId, "MapLayer", [&](ZoneDefinition& zd) {
                        zd.mapLayer = (val == "clear" || val == "none") ? "" : val;
                    });
                    OpenDetailSubmenu(pl, zoneId, DetailSub::Conditions);
                });
            });
    }
}

void ZoneMenus::OpenDetailSubmenu(CCSPlayerController* player, const std::string& zoneId, DetailSub sub)
{
    if (!player || !m_store || !m_hud) return;
    const ZoneDefinition* z = m_store->FindZone(zoneId, true);
    if (!z)
    {
        m_hud->SendChat(player->GetSlot(), m_hud->Translate(player->GetSlot(), "zones.not_found"));
        OpenZoneListMenu(player);
        return;
    }

    const int slot = player->GetSlot();
    SetHighlightedZone(slot, zoneId);
    AcquireSoftLock(slot, zoneId);

    if (sub != DetailSub::Main)
    {
        // Opened directly after a text prompt (e.g. Color, Callout, Loadout Weapon, Conditions, Add Link)
        auto b = m_hud->BeginMenu(slot, TruncateUtf8(z->name, 26) + " [" + ShapeLabel(z->shape) + "]");
        b.onEnd = [this, slot](CCSPlayerController*, MenuEndReason) {
            ClearHighlightedZone(slot);
            ReleaseSoftLocksForSlot(slot);
        };
        b.root->AddMenuOption(Tr(slot, "menu.back", "[Back]"), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            OpenZoneDetailMenu(p, zoneId);
        });
        PopulateDetailSubmenuPage(b.root, slot, zoneId, sub, &b);
        m_hud->OpenMenu(player, std::move(b));
        return;
    }

    // Native Source2Mod submenu tree: key 7 (Back) naturally returns to the exact parent page!
    auto b = m_hud->BeginMenu(slot, TruncateUtf8(z->name, 26) + " [" + ShapeLabel(z->shape) + "]");
    b.root->SetDynamicTitle([this, zoneId](CCSPlayerController*) {
        const auto* zd = m_store ? m_store->FindZone(zoneId, true) : nullptr;
        if (!zd) return std::string("[DELETED ZONE]");
        return TruncateUtf8(zd->name, 26) + " [" + ShapeLabel(zd->shape) + "]";
    });
    b.onEnd = [this, slot](CCSPlayerController*, MenuEndReason) {
        ClearHighlightedZone(slot);
        ReleaseSoftLocksForSlot(slot);
    };

    IBaseMenu* pgGeo = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Geometry");
    IBaseMenu* pgApp = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Appearance");
    IBaseMenu* pgAcc = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Access");
    IBaseMenu* pgCmb = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Combat");
    IBaseMenu* pgPhy = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Physics");
    IBaseMenu* pgWep = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Weapons");
    IBaseMenu* pgLdt = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Loadout");
    IBaseMenu* pgMod = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Modes");
    IBaseMenu* pgCnd = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Conditions");
    IBaseMenu* pgLnk = b.AddPage(slot, *m_hud, TruncateUtf8(z->name, 20) + " - Links");

    PopulateDetailSubmenuPage(pgGeo, slot, zoneId, DetailSub::Geometry, &b);
    PopulateDetailSubmenuPage(pgApp, slot, zoneId, DetailSub::Appearance, &b);
    PopulateDetailSubmenuPage(pgAcc, slot, zoneId, DetailSub::Access, &b);
    PopulateDetailSubmenuPage(pgCmb, slot, zoneId, DetailSub::Combat, &b);
    PopulateDetailSubmenuPage(pgPhy, slot, zoneId, DetailSub::Physics, &b);
    pgWep->AddSubmenu(Tr(slot, "menu.sub_loadout", "Zone Loadout Rules..."), pgLdt);
    PopulateDetailSubmenuPage(pgWep, slot, zoneId, DetailSub::Weapons, &b);
    PopulateDetailSubmenuPage(pgLdt, slot, zoneId, DetailSub::Loadout, &b);
    PopulateDetailSubmenuPage(pgMod, slot, zoneId, DetailSub::Modes, &b);
    PopulateDetailSubmenuPage(pgCnd, slot, zoneId, DetailSub::Conditions, &b);
    PopulateDetailSubmenuPage(pgLnk, slot, zoneId, DetailSub::Links, &b);

    b.root->AddMenuOption(Tr(slot, "menu.zones_list_back", "[Zones List]"), [this](CCSPlayerController* p, ChatMenuOption&) {
        ClearHighlightedZone(p->GetSlot());
        ReleaseSoftLocksForSlot(p->GetSlot());
        OpenZoneListMenu(p);
    });
    if (IsAdmin(player) && GetSoftLockOwner(zoneId) >= 0 && GetSoftLockOwner(zoneId) != slot)
    {
        b.root->AddDynamicOption(
            [this, slot, zoneId](CCSPlayerController*) {
                const int owner = GetSoftLockOwner(zoneId);
                return (owner >= 0 && owner != slot)
                    ? Tr(slot, "menu.force_unlock", "[Force Unlock Edit Lock]")
                    : Tr(slot, "menu.lock_acquired", "[Edit Lock: Yours]");
            },
            [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
                if (!IsAdmin(p)) return;
                ForceReleaseSoftLock(zoneId);
                AcquireSoftLock(p->GetSlot(), zoneId);
                if (m_hud) m_hud->SendChat(p->GetSlot(), Tr(p->GetSlot(), "zones.lock_taken", "Edit lock acquired."));
            }).StayOnPage = true;
    }
    b.root->AddDynamicOption(
        [this, slot, zoneId](CCSPlayerController*) {
            const auto* zd = m_store->FindZone(zoneId, true);
            return Tr(slot, "menu.enabled", "Enabled") + " " + BoolTag(zd && zd->enabled);
        },
        [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            MutateZone(p, zoneId, "ToggleEnabled", [](ZoneDefinition& zd) { zd.enabled = !zd.enabled; });
        }).StayOnPage = true;
    b.root->AddDynamicOption(
        [this, slot, zoneId](CCSPlayerController*) {
            const auto* zd = m_store->FindZone(zoneId, true);
            return Tr(slot, "menu.show_border", "Show Border") + " " + BoolTag(zd && zd->showBorder);
        },
        [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
            MutateZone(p, zoneId, "ToggleBorder", [](ZoneDefinition& zd) { zd.showBorder = !zd.showBorder; });
        }).StayOnPage = true;
    b.root->AddMenuOption(Tr(slot, "menu.live_grab", "Live Face-Grab (Stretch)"), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_studio) return;
        CHandle<CCSPlayerController> hPlayer = p->GetHandle();
        if (m_studio->StartLiveFaceGrab(
                p,
                zoneId,
                [this, hPlayer](const std::string& zid) {
                    if (CCSPlayerController* pl = hPlayer.Get())
                        OpenZoneDetailMenu(pl, zid);
                },
                [this, hPlayer, zoneId]() {
                    if (CCSPlayerController* pl = hPlayer.Get())
                        OpenZoneDetailMenu(pl, zoneId);
                }))
        {
            m_hud->ClosePlayerMenu(p);
        }
    }).StayOnPage = true;
    b.root->AddMenuOption(Tr(slot, "menu.tp_to_zone", "Teleport To Zone"), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        if (const ZoneDefinition* zd = m_store->FindZone(zoneId, true); zd && m_engine)
        {
            const Vec3 c = ZoneGeometry::GetCenter(*zd);
            m_engine->MarkExemptTeleport(p->GetSlot());
            m_engine->Push().RequestTeleport(p->GetSlot(), Vec3{c.x, c.y, zd->mins.z + 8.0f}, {});
        }
    }).StayOnPage = true;

    b.root->AddSubmenu(Tr(slot, "menu.sub_geometry", "Geometry / Bounds"), pgGeo);
    b.root->AddSubmenu(Tr(slot, "menu.sub_appearance", "Appearance / Audio"), pgApp);
    b.root->AddSubmenu(Tr(slot, "menu.sub_access", "Access / Anti-Rush"), pgAcc);
    b.root->AddSubmenu(Tr(slot, "menu.sub_combat", "Combat / Health"), pgCmb);
    b.root->AddSubmenu(Tr(slot, "menu.sub_physics", "Physics / Teleport"), pgPhy);
    b.root->AddSubmenu(Tr(slot, "menu.sub_weapons", "Weapons / Loadout"), pgWep);
    b.root->AddSubmenu(Tr(slot, "menu.sub_modes", "Player FX / Modes"), pgMod);
    b.root->AddSubmenu(Tr(slot, "menu.sub_conditions", "Conditions / Limits"), pgCnd);
    b.root->AddSubmenu(Tr(slot, "menu.sub_links", "Mini Zone Links"), pgLnk);

    b.root->AddMenuOption(Tr(slot, "menu.apply_preset", "Apply Preset..."), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        OpenPresetsMenu(p, zoneId);
    });
    b.root->AddMenuOption(Tr(slot, "menu.clone_zone", "Clone / Duplicate Zone"), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        const ZoneDefinition* zd = m_store ? m_store->FindZone(zoneId, true) : nullptr;
        if (!zd) return;
        ZoneDefinition copy = *zd;
        copy.id = m_store->GenerateUniqueId();
        copy.name = m_store->NextFreeZoneName(zd->name + "_Copy");
        copy.locked = false;
        ZoneGeometry::Offset(copy, 32.0f, 0.0f, 0.0f);
        m_store->PushUndo(PlayerActorName(p), PlayerActorSteamId(p), "CloneZone", copy.name);
        m_store->EditableDocumentMut().zones.push_back(copy);
        CommitDocChange(p, "CloneZone", copy.name);
        if (m_hud)
            m_hud->SendChat(p->GetSlot(), m_hud->Format(p->GetSlot(), "zones.cloned", {copy.name, copy.id}));
    }).StayOnPage = true;
    b.root->AddMenuOption(Tr(slot, "menu.mirror_zone", "Mirror Across X / Y"), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        if (m_studio)
        {
            std::string newId;
            if (m_studio->MirrorZone(p, zoneId, true, true, &newId) && m_hud)
            {
                m_hud->SendChat(p->GetSlot(), "Mirrored zone created (" + newId + ").");
            }
        }
    }).StayOnPage = true;
    b.root->AddMenuOption(Tr(slot, "menu.rename_zone", "Rename Zone..."), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_promptFn) return;
        const ZoneDefinition* zd = m_store->FindZone(zoneId, true);
        if (zd && zd->locked)
        {
            m_hud->SendChat(p->GetSlot(), m_hud->TranslateOrDefault(p->GetSlot(), "zones.locked", "Zone is locked. Unlock it first."));
            return;
        }
        m_hud->ClosePlayerMenu(p);
        m_promptFn(p->GetSlot(), "New zone name:", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
            if (!val.empty())
                MutateZone(pl, zoneId, "Rename", [&](ZoneDefinition& d) { d.name = val; });
            OpenZoneDetailMenu(pl, zoneId);
        });
    }).StayOnPage = true;
    b.root->AddMenuOption(Tr(slot, "menu.save_preset", "Save As Preset..."), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        if (!m_promptFn) return;
        m_hud->ClosePlayerMenu(p);
        m_promptFn(p->GetSlot(), "Preset display name:", [this, zoneId](CCSPlayerController* pl, const std::string& val) {
            if (!val.empty())
            {
                if (const ZoneDefinition* zd = m_store->FindZone(zoneId, true))
                    m_store->SaveZoneAsPreset(*zd, val);
            }
            OpenZoneDetailMenu(pl, zoneId);
        });
    });
    b.root->AddMenuOption(Tr(slot, "menu.delete_zone", "[Delete Zone]"), [this, zoneId](CCSPlayerController* p, ChatMenuOption&) {
        const ZoneDefinition* zd = m_store->FindZone(zoneId, true);
        if (!zd)
        {
            OpenZoneListMenu(p);
            return;
        }
        if (zd->locked)
        {
            m_hud->SendChat(p->GetSlot(), m_hud->TranslateOrDefault(p->GetSlot(), "zones.locked", "Zone is locked. Unlock it before deleting."));
            return;
        }
        const int owner = GetSoftLockOwner(zoneId);
        if (owner >= 0 && owner != p->GetSlot())
        {
            CCSPlayerController* ed = CBasePlayerController::FromSlot(owner);
            const std::string edName = (ed && ed->GetPlayerName()) ? ed->GetPlayerName() : ("Slot #" + std::to_string(owner));
            m_hud->SendChat(p->GetSlot(), m_hud->Format(p->GetSlot(), "zones.edit_locked_by", {edName}));
            return;
        }
        const ZoneDefinition copy = *zd;
        m_store->PushUndo(PlayerActorName(p), PlayerActorSteamId(p), "DeleteZone", copy.name);
        m_store->PushTrashZone(copy, PlayerActorName(p));
        auto& zones = m_store->EditableDocumentMut().zones;
        zones.erase(std::remove_if(zones.begin(), zones.end(), [&](const ZoneDefinition& item) { return item.id == zoneId; }), zones.end());
        CommitDocChange(p, "DeleteZone", copy.name);
        ClearHighlightedZone(p->GetSlot());
        ReleaseSoftLocksForSlot(p->GetSlot());
        OpenZoneListMenu(p);
    }).StayOnPage = true;

    m_hud->OpenMenu(player, std::move(b));
}

void ZoneMenus::OpenLinkAddTriggerMenu(CCSPlayerController* player, const std::string& zoneId)
{
    if (!player || !m_hud) return;
    const int slot = player->GetSlot();
    auto b = m_hud->BeginMenu(slot, "Link Step 1: Trigger");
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
    auto b = m_hud->BeginMenu(slot, "Link Step 2: Action");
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
    auto b = m_hud->BeginMenu(slot, "Link Step 3: Target Zone");
    b.root->AddMenuOption("[Back]", [this, zoneId, trigger](CCSPlayerController* p, ChatMenuOption&) { OpenLinkAddActionMenu(p, zoneId, trigger); });
    for (const auto& target : m_store->EditableDocument().zones)
    {
        const std::string tid = target.id;
        b.root->AddMenuOption(TruncateUtf8(target.name, 34), [this, zoneId, trigger, action, tid](CCSPlayerController* p, ChatMenuOption&) {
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
