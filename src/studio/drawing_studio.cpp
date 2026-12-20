#include "drawing_studio.h"
#include "aim_tracer.h"
#include "core/zone_geometry.h"
#include "runtime/zone_engine.h"
#include "runtime/zone_renderer.h"

#include <game/shared/in_buttons.h>
#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModMenus.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>
#include <source2mod/sdk/schema/classes/CPlayer_MovementServices.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{
constexpr float kDebounce = 0.16f;

float SafeCurTime()
{
    CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
    return gv ? gv->curtime : 0.0f;
}

void AddAimMarker(std::vector<BeamSegment>& segs, Vec3 pos, float postHeight, float crossRadius = 16.0f)
{
    segs.push_back({{pos.x - crossRadius, pos.y, pos.z + 1.0f}, {pos.x + crossRadius, pos.y, pos.z + 1.0f}});
    segs.push_back({{pos.x, pos.y - crossRadius, pos.z + 1.0f}, {pos.x, pos.y + crossRadius, pos.z + 1.0f}});
    if (postHeight > 0.0f)
        segs.push_back({pos, {pos.x, pos.y, pos.z + postHeight}});
}
} // namespace

void DrawingStudio::Initialize(ZoneStore* store, ZoneRenderer* renderer, RuntimeNotifier notifier)
{
    m_store = store;
    m_renderer = renderer;
    m_notifier = std::move(notifier);
}

void DrawingStudio::Load()
{
    if (g_pSource2ModCommands && m_hLookAtWeapon == 0)
    {
        m_hLookAtWeapon = g_pSource2ModCommands->HookConCommand(
            "+lookatweapon",
            [this](const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post) {
                return OnLookAtWeapon(ctx, args, post);
            },
            false);
    }
}

void DrawingStudio::Unload()
{
    if (g_pSource2ModCommands && m_hLookAtWeapon != 0)
    {
        g_pSource2ModCommands->UnhookConCommand(m_hLookAtWeapon);
        m_hLookAtWeapon = 0;
    }
    CancelAll();
    m_floorSnapOverrides.clear();
    m_adminTestMode.clear();
}

std::unordered_set<int> DrawingStudio::ActiveSlots() const
{
    std::unordered_set<int> out;
    for (const auto& [slot, s] : m_sessions) out.insert(slot);
    return out;
}

int DrawingStudio::GetGrabEditorSlot(const std::string& zoneId) const
{
    for (const auto& [slot, s] : m_sessions)
    {
        if (s.mode == StudioMode::LiveFaceGrab && s.grabZoneId == zoneId)
            return slot;
    }
    return -1;
}

bool DrawingStudio::IsFloorSnapEnabled(int slot) const
{
    if (auto it = m_floorSnapOverrides.find(slot); it != m_floorSnapOverrides.end())
        return it->second;
    return m_store ? m_store->Config().floorSnapDefault : true;
}

bool DrawingStudio::ToggleFloorSnap(CCSPlayerController* player)
{
    if (!player) return false;
    const int slot = player->GetSlot();
    const bool next = !IsFloorSnapEnabled(slot);
    m_floorSnapOverrides[slot] = next;
    if (m_notifier.sendChat)
        m_notifier.sendChat(slot, std::string("Floor Snap: ") + (next ? "ON" : "OFF"));
    return next;
}

bool DrawingStudio::ToggleAdminTestMode(CCSPlayerController* player)
{
    if (!player) return false;
    const int slot = player->GetSlot();
    const bool next = m_adminTestMode.count(slot) == 0;
    if (next) m_adminTestMode.insert(slot);
    else m_adminTestMode.erase(slot);

    if (m_notifier.sendChat)
    {
        const char* key = next ? "chat.testmode_on" : "chat.testmode_off";
        m_notifier.sendChat(slot, m_notifier.tr ? m_notifier.tr(slot, key) : (next ? "Admin Test Mode: ON" : "Admin Test Mode: OFF"));
    }
    return next;
}

void DrawingStudio::StartZoneDraw(
    CCSPlayerController* player,
    std::string name,
    ZoneShape shape,
    std::function<void(const ZoneDefinition&)> onCompleted,
    std::function<void()> onCancelled,
    std::optional<ZoneDefinition> existing)
{
    if (!player) return;
    const int slot = player->GetSlot();
    Cancel(slot, false);

    const float now = SafeCurTime();
    DrawSession s;
    switch (shape)
    {
        case ZoneShape::Cylinder: s.mode = StudioMode::CylinderZone; break;
        case ZoneShape::Sphere: s.mode = StudioMode::SphereZone; break;
        case ZoneShape::Polygon: s.mode = StudioMode::PolygonZone; break;
        default: s.mode = StudioMode::BoxZone; break;
    }
    s.name = std::move(name);
    s.existingZone = std::move(existing);
    s.gridSize = m_store ? m_store->Config().defaultGridSize : 8.0f;
    s.height = s.existingZone ? std::max(64.0f, s.existingZone->height)
                              : (m_store ? m_store->Config().defaultHeight : 128.0f);
    s.onDrawCompleted = std::move(onCompleted);
    s.onCancelled = std::move(onCancelled);
    s.lastActionTime = now;
    s.lastKeyTime = now;

    if (CCSPlayerPawn* pawn = player->GetPlayerPawn(); pawn && pawn->m_pMovementServices())
    {
        if (const uint64_t* btns = pawn->m_pMovementServices()->m_nButtons().m_pButtonStates())
            s.lastButtons = btns[0];
    }

    m_sessions[slot] = std::move(s);
    if (m_notifier.sendChat)
        m_notifier.sendChat(slot, m_notifier.tr ? m_notifier.tr(slot, "studio.draw_started") : "Drawing started: [M1/E] Point, [R] Grid, [F] Height, [M2] Cancel.");
}

bool DrawingStudio::StartLiveFaceGrab(
    CCSPlayerController* player,
    const std::string& zoneId,
    std::function<void(const std::string&)> onCompleted,
    std::function<void()> onCancelled)
{
    if (!player || !m_store) return false;
    const ZoneDefinition* z = m_store->FindZone(zoneId, true);
    if (!z) return false;
    const int slot = player->GetSlot();
    if (z->locked)
    {
        if (m_notifier.sendChat)
            m_notifier.sendChat(slot, m_notifier.tr ? m_notifier.tr(slot, "zones.locked") : "Zone is locked. Unlock it before editing.");
        return false;
    }

    const int otherEditor = GetGrabEditorSlot(z->id);
    if (otherEditor >= 0 && otherEditor != slot)
    {
        if (m_notifier.sendChat)
        {
            CCSPlayerController* ed = CBasePlayerController::FromSlot(otherEditor);
            const std::string edName = (ed && ed->GetPlayerName()) ? ed->GetPlayerName() : ("Slot #" + std::to_string(otherEditor));
            const std::string msg = m_notifier.trFmt
                ? m_notifier.trFmt(slot, "zones.edit_locked_by", {edName})
                : ("Zone is currently being edited by " + edName + ".");
            m_notifier.sendChat(slot, msg);
        }
        return false;
    }

    Cancel(slot, false);

    const float now = SafeCurTime();
    DrawSession s;
    s.mode = StudioMode::LiveFaceGrab;
    s.name = z->name;
    s.grabZoneId = z->id;
    s.grabOriginal = *z;
    s.grabWorking = *z;
    s.gridSize = m_store->Config().defaultGridSize;
    s.onGrabCompleted = std::move(onCompleted);
    s.onCancelled = std::move(onCancelled);
    s.lastActionTime = now;
    s.lastKeyTime = now;

    if (CCSPlayerPawn* pawn = player->GetPlayerPawn(); pawn && pawn->m_pMovementServices())
    {
        if (const uint64_t* btns = pawn->m_pMovementServices()->m_nButtons().m_pButtonStates())
            s.lastButtons = btns[0];
    }

    // Lock onto currently looked-at face if aiming at the zone
    const ZoneDefinition* hitZ = nullptr;
    RayZoneHit hit;
    std::vector<const ZoneDefinition*> single{z};
    if (AimTracer::FindLookedZone(player, single, hitZ, hit, 4096.0f))
    {
        s.grabLocked = true;
        s.grabFaceNormal = hit.faceNormal;
        s.grabAnchorPoint = hit.hitPoint;
    }

    m_sessions[slot] = std::move(s);
    if (m_notifier.sendChat)
        m_notifier.sendChat(slot, m_notifier.tr ? m_notifier.tr(slot, "studio.grab_started") : "Live Face-Grab started.");
    return true;
}

const ZoneDefinition* DrawingStudio::InspectLookedZone(CCSPlayerController* player, const ZoneEngine& engine) const
{
    if (!player || !m_store) return nullptr;
    const auto& docZones = m_store->EditableDocument().zones;
    std::vector<const ZoneDefinition*> ptrs;
    ptrs.reserve(docZones.size());
    for (const auto& z : docZones) ptrs.push_back(&z);

    const ZoneDefinition* looked = nullptr;
    RayZoneHit hit;
    if (AimTracer::FindLookedZone(player, ptrs, looked, hit, 4096.0f))
        return looked;

    return engine.GetPrimaryZone(player->GetSlot());
}

bool DrawingStudio::MirrorZone(
    CCSPlayerController* player,
    const std::string& zoneId,
    bool mirrorX,
    bool pivotAtPlayer,
    std::string* outNewId)
{
    if (!player || !m_store) return false;
    const ZoneDefinition* src = m_store->FindZone(zoneId, true);
    if (!src) return false;

    Vec3 pivot{0.0f, 0.0f, 0.0f};
    if (pivotAtPlayer)
    {
        if (CCSPlayerPawn* pawn = player->GetPlayerPawn(); pawn && pawn->IsAlive())
        {
            const Vector org = pawn->GetAbsOrigin();
            pivot = {org.x, org.y, org.z};
        }
    }

    const std::string actor = player->GetPlayerName() ? player->GetPlayerName() : "Admin";
    m_store->PushUndo(actor, player->GetSteamID(), "MirrorZone", src->name);

    const std::string newId = m_store->GenerateUniqueId();
    const std::string newName = m_store->NextFreeZoneName(src->name + "_M");
    ZoneDefinition mirrored = ZoneGeometry::MirrorZone(*src, mirrorX, pivot, newId, newName);
    m_store->EditableDocumentMut().zones.push_back(mirrored);
    if (m_store->IsDraftMode())
        m_store->SaveDraftAutoSave();
    else
        m_store->Save(true);
    m_store->NotifyDocumentChanged();

    if (outNewId) *outNewId = newId;
    return true;
}

void DrawingStudio::Cancel(int slot, bool invokeCallback)
{
    auto it = m_sessions.find(slot);
    if (it == m_sessions.end()) return;
    auto cb = std::move(it->second.onCancelled);
    m_sessions.erase(it);
    if (m_renderer) m_renderer->ClearPreview(slot);
    if (m_notifier.hideStudioPrompt) m_notifier.hideStudioPrompt(slot);
    if (invokeCallback && cb) cb();
}

void DrawingStudio::CancelAll()
{
    std::vector<int> slots;
    for (const auto& [slot, s] : m_sessions) slots.push_back(slot);
    for (int slot : slots)
    {
        m_sessions.erase(slot);
        if (m_renderer) m_renderer->ClearPreview(slot);
        if (m_notifier.hideStudioPrompt) m_notifier.hideStudioPrompt(slot);
    }
}

void DrawingStudio::OnPlayerDisconnected(int slot)
{
    m_floorSnapOverrides.erase(slot);
    m_adminTestMode.erase(slot);
    m_sessions.erase(slot);
    if (m_renderer) m_renderer->ClearPreview(slot);
    if (m_notifier.hideStudioPrompt) m_notifier.hideStudioPrompt(slot);
}

void DrawingStudio::OnTick(float now)
{
    if (m_sessions.empty()) return;

    std::vector<int> slots;
    slots.reserve(m_sessions.size());
    for (const auto& [slot, _] : m_sessions) slots.push_back(slot);

    for (int slot : slots)
    {
        auto it = m_sessions.find(slot);
        if (it == m_sessions.end()) continue;
        DrawSession& s = it->second;

        CCSPlayerController* player = CBasePlayerController::FromSlot(slot);
        CCSPlayerPawn* pawn = player ? player->GetPlayerPawn() : nullptr;
        if (!player || !player->IsConnected() || !pawn || !pawn->IsAlive())
        {
            Cancel(slot);
            continue;
        }

        Vec3 rawAim{}, normal{};
        if (AimTracer::TryGetAimHit(player, rawAim, normal))
        {
            if (s.mode != StudioMode::LiveFaceGrab && IsFloorSnapEnabled(slot) &&
                (!s.point1.has_value() || s.mode == StudioMode::PolygonZone))
            {
                Vec3 snapped{};
                if (AimTracer::TryFloorSnap(rawAim, 128.0f, snapped, pawn, normal))
                    rawAim = snapped;
            }
            s.currentAim = AimTracer::SnapVec(rawAim, s.gridSize);
            s.currentNormal = normal;
        }

        if (s.mode == StudioMode::LiveFaceGrab)
            UpdateLiveFaceGrab(player, s);

        RenderPreview(slot, s);

        const bool menuOpen = g_pSource2ModMenus && g_pSource2ModMenus->GetActiveMenu(player) != nullptr;
        if (m_notifier.showStudioPrompt && !menuOpen && (now - s.lastHintTime) >= 0.25f)
        {
            s.lastHintTime = now;
            if (s.mode == StudioMode::LiveFaceGrab)
            {
                const Vec3 sz = ZoneGeometry::GetSize(s.grabWorking);
                char buf[96];
                std::snprintf(buf, sizeof(buf), "Face-Grab | %.0fx%.0fx%.0f | Grid: %.0f", sz.x, sz.y, sz.z, s.gridSize);
                m_notifier.showStudioPrompt(slot, "M1/E", buf);
            }
            else
            {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "H: %.0f | Grid: %.0f | FloorSnap: %s",
                              s.height, s.gridSize, IsFloorSnapEnabled(slot) ? "ON" : "OFF");
                m_notifier.showStudioPrompt(slot, "M1/E", buf);
            }
        }

        uint64_t buttons = 0;
        if (pawn->m_pMovementServices())
        {
            if (const uint64_t* btns = pawn->m_pMovementServices()->m_nButtons().m_pButtonStates())
                buttons = btns[0];
        }
        const uint64_t rising = buttons & ~s.lastButtons;
        s.lastButtons = buttons;

        if ((rising & IN_ATTACK2) != 0)
        {
            Cancel(slot);
            continue;
        }

        if (((rising & IN_ATTACK) != 0 || (rising & IN_USE) != 0) && (now - s.lastActionTime) >= kDebounce)
        {
            s.lastActionTime = now;
            s.lastKeyTime = now;
            HandlePrimaryAction(player, s, now);
            continue;
        }

        if ((rising & IN_RELOAD) != 0 && (now - s.lastKeyTime) >= kDebounce)
        {
            s.lastKeyTime = now;
            HandleCycleGrid(player, s);
        }
    }
}

Action DrawingStudio::OnLookAtWeapon(const Source2ModCommandContext& ctx, const Source2ModCommandArgs&, bool post)
{
    if (post) return Action::Ignore;
    const int slot = ctx.GetPlayerSlot().Get();
    auto it = m_sessions.find(slot);
    if (it == m_sessions.end()) return Action::Ignore;

    CCSPlayerController* player = CBasePlayerController::FromSlot(slot);
    if (!player) return Action::Ignore;

    const float now = SafeCurTime();
    if ((now - it->second.lastKeyTime) < kDebounce) return Action::Supersede;
    it->second.lastKeyTime = now;
    HandleCycleHeight(player, it->second);
    return Action::Supersede;
}

void DrawingStudio::HandleCycleGrid(CCSPlayerController* player, DrawSession& s)
{
    if (s.mode == StudioMode::PolygonZone && s.polyPoints.size() >= 3)
    {
        CompletePolygonZone(player, s);
        return;
    }

    if (s.gridSize <= 0.0f) s.gridSize = 8.0f;
    else if (s.gridSize <= 8.0f) s.gridSize = 16.0f;
    else if (s.gridSize <= 16.0f) s.gridSize = 32.0f;
    else if (s.gridSize <= 32.0f) s.gridSize = 64.0f;
    else s.gridSize = 0.0f;

    if (m_notifier.sendChat)
    {
        char buf[64];
        if (s.gridSize <= 0.0f) std::snprintf(buf, sizeof(buf), "Grid: OFF");
        else std::snprintf(buf, sizeof(buf), "Grid: %.0f u", s.gridSize);
        m_notifier.sendChat(player->GetSlot(), buf);
    }
}

void DrawingStudio::HandleCycleHeight(CCSPlayerController* player, DrawSession& s)
{
    if (s.mode == StudioMode::LiveFaceGrab)
    {
        ToggleFloorSnap(player);
        return;
    }

    if (s.height <= 64.0f) s.height = 96.0f;
    else if (s.height <= 96.0f) s.height = 128.0f;
    else if (s.height <= 128.0f) s.height = 192.0f;
    else if (s.height <= 192.0f) s.height = 256.0f;
    else if (s.height <= 256.0f) s.height = 384.0f;
    else if (s.height <= 384.0f) s.height = 512.0f;
    else s.height = 64.0f;

    if (m_notifier.sendChat)
    {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Height: %.0f u", s.height);
        m_notifier.sendChat(player->GetSlot(), buf);
    }
}

void DrawingStudio::HandlePrimaryAction(CCSPlayerController* player, DrawSession& s, float)
{
    const int slot = player->GetSlot();

    if (s.mode == StudioMode::LiveFaceGrab)
    {
        if (!s.grabLocked)
        {
            std::vector<const ZoneDefinition*> single{&s.grabOriginal};
            const ZoneDefinition* hitZ = nullptr;
            RayZoneHit hit;
            if (AimTracer::FindLookedZone(player, single, hitZ, hit, 4096.0f))
            {
                s.grabLocked = true;
                s.grabFaceNormal = hit.faceNormal;
                s.grabAnchorPoint = hit.hitPoint;
            }
            return;
        }

        // Confirm Live Face-Grab
        if (m_store)
        {
            if (ZoneDefinition* target = m_store->FindZone(s.grabZoneId, true))
            {
                const std::string actor = player->GetPlayerName() ? player->GetPlayerName() : "Admin";
                m_store->PushUndo(actor, player->GetSteamID(), "LiveFaceGrab", target->name);
                target->mins = s.grabWorking.mins;
                target->maxs = s.grabWorking.maxs;
                target->center = s.grabWorking.center;
                target->radius = s.grabWorking.radius;
                target->height = s.grabWorking.height;
                ZoneGeometry::SyncEnvelope(*target);
                if (m_store->IsDraftMode())
                    m_store->SaveDraftAutoSave();
                else
                    m_store->Save(true);
                m_store->NotifyDocumentChanged();
            }
        }
        auto cb = std::move(s.onGrabCompleted);
        const std::string zId = s.grabZoneId;
        m_sessions.erase(slot);
        if (m_renderer) m_renderer->ClearPreview(slot);
        if (m_notifier.hideStudioPrompt) m_notifier.hideStudioPrompt(slot);
        if (cb) cb(zId);
        return;
    }

    if (s.mode == StudioMode::PolygonZone)
    {
        s.polyPoints.push_back(s.currentAim);
        if (m_notifier.sendChat)
        {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "Vertex #%zu added. %s", s.polyPoints.size(),
                          s.polyPoints.size() >= 3 ? "Press [R] to finish." : "Need >= 3 vertices.");
            m_notifier.sendChat(slot, buf);
        }
        return;
    }

    if (!s.point1.has_value())
    {
        s.point1 = s.currentAim;
        if (m_notifier.sendChat)
            m_notifier.sendChat(slot, "Point 1 set! Select Point 2.");
        return;
    }

    const Vec3 p1 = *s.point1;
    const Vec3 p2 = s.currentAim;
    ZoneDefinition zone = s.existingZone.value_or(ZoneDefinition{});
    if (!s.existingZone.has_value())
    {
        zone.id = m_store ? m_store->GenerateUniqueId() : "z1";
        zone.name = s.name;
        zone.enabled = true;
        zone.showBorder = true;
    }

    if (s.mode == StudioMode::BoxZone)
    {
        zone.shape = ZoneShape::Box;
        const auto [mins, maxs] = ZoneGeometry::BoxFromCorners(p1, p2, s.height);
        ZoneGeometry::ApplyBox(zone, mins, maxs);
    }
    else
    {
        const float dx = p2.x - p1.x;
        const float dy = p2.y - p1.y;
        const float rad = std::max(ZoneGeometry::MinSize, std::sqrt(dx * dx + dy * dy));
        zone.shape = (s.mode == StudioMode::CylinderZone) ? ZoneShape::Cylinder : ZoneShape::Sphere;
        zone.center = p1;
        zone.radius = rad;
        zone.height = s.height;
        ZoneGeometry::SyncEnvelope(zone);
    }

    auto cb = std::move(s.onDrawCompleted);
    m_sessions.erase(slot);
    if (m_renderer) m_renderer->ClearPreview(slot);
    if (m_notifier.hideStudioPrompt) m_notifier.hideStudioPrompt(slot);
    if (cb) cb(zone);
}

void DrawingStudio::CompletePolygonZone(CCSPlayerController* player, DrawSession& s)
{
    const int slot = player->GetSlot();
    ZoneDefinition zone = s.existingZone.value_or(ZoneDefinition{});
    if (!s.existingZone.has_value())
    {
        zone.id = m_store ? m_store->GenerateUniqueId() : "zp";
        zone.name = s.name;
        zone.enabled = true;
        zone.showBorder = true;
    }
    zone.shape = ZoneShape::Polygon;
    zone.height = s.height;
    zone.polygonPoints = s.polyPoints;
    ZoneGeometry::SyncEnvelope(zone);

    auto cb = std::move(s.onDrawCompleted);
    m_sessions.erase(slot);
    if (m_renderer) m_renderer->ClearPreview(slot);
    if (m_notifier.hideStudioPrompt) m_notifier.hideStudioPrompt(slot);
    if (cb) cb(zone);
}

void DrawingStudio::UpdateLiveFaceGrab(CCSPlayerController* player, DrawSession& s)
{
    if (!s.grabLocked) return;
    Vec3 eyeOrigin, eyeDir;
    if (!AimTracer::GetEyeRay(player, eyeOrigin, eyeDir)) return;

    // Project closest point between eye ray and the line through grabAnchorPoint along grabFaceNormal
    const Vec3 n = s.grabFaceNormal.Normalized();
    const Vec3 w0 = eyeOrigin - s.grabAnchorPoint;
    const float a = eyeDir.Dot(eyeDir);
    const float b = eyeDir.Dot(n);
    const float c = n.Dot(n);
    const float d = eyeDir.Dot(w0);
    const float e = n.Dot(w0);
    const float denom = a * c - b * b;

    float tNormal = 0.0f;
    if (std::fabs(denom) > 1e-4f)
    {
        const float u = (b * e - c * d) / denom;
        if (u < 0.0f) return;
        tNormal = (a * e - b * d) / denom;
    }
    tNormal = std::clamp(AimTracer::Snap(tNormal, s.gridSize), -2048.0f, 2048.0f);

    s.grabWorking = s.grabOriginal;
    ZoneGeometry::NudgeFace(s.grabWorking, n, tNormal);
}

void DrawingStudio::RenderPreview(int slot, const DrawSession& s)
{
    if (!m_renderer) return;
    m_previewSegs.clear();

    if (s.mode == StudioMode::LiveFaceGrab)
    {
        ZoneGeometry::BuildRenderSegments(s.grabWorking, ZoneBorderStyle::Wireframe, m_previewSegs);
        if (s.grabLocked)
            AddAimMarker(m_previewSegs, s.grabAnchorPoint, 0.0f, 12.0f);
        const ColorRGBA col = s.grabLocked ? ColorRGBA{255, 210, 40, 255} : ColorRGBA{80, 220, 255, 220};
        m_renderer->DrawPreview(slot, m_previewSegs, col, 1.8f);
        return;
    }

    if (s.mode == StudioMode::PolygonZone)
    {
        if (s.polyPoints.empty())
        {
            AddAimMarker(m_previewSegs, s.currentAim, s.height);
            m_renderer->DrawPreview(slot, m_previewSegs, ColorRGBA{0, 220, 255, 240});
            return;
        }

        const float h = std::max(ZoneGeometry::MinSize, s.height);
        for (size_t i = 0; i < s.polyPoints.size(); ++i)
        {
            const Vec3 p = s.polyPoints[i];
            m_previewSegs.push_back({p, {p.x, p.y, p.z + h}});
            if (i + 1 < s.polyPoints.size())
            {
                const Vec3 nxt = s.polyPoints[i + 1];
                m_previewSegs.push_back({p, nxt});
                m_previewSegs.push_back({{p.x, p.y, p.z + h}, {nxt.x, nxt.y, nxt.z + h}});
            }
        }
        const Vec3 last = s.polyPoints.back();
        const Vec3 cur = s.currentAim;
        m_previewSegs.push_back({last, cur});
        m_previewSegs.push_back({{last.x, last.y, last.z + h}, {cur.x, cur.y, cur.z + h}});
        m_previewSegs.push_back({cur, {cur.x, cur.y, cur.z + h}});
        if (s.polyPoints.size() >= 2)
        {
            const Vec3 first = s.polyPoints.front();
            m_previewSegs.push_back({cur, first});
            m_previewSegs.push_back({{cur.x, cur.y, cur.z + h}, {first.x, first.y, first.z + h}});
        }
        AddAimMarker(m_previewSegs, cur, 0.0f, 12.0f);
        m_renderer->DrawPreview(slot, m_previewSegs, ColorRGBA{0, 255, 130, 240});
        return;
    }

    if (!s.point1.has_value())
    {
        AddAimMarker(m_previewSegs, s.currentAim, s.height);
        m_renderer->DrawPreview(slot, m_previewSegs, ColorRGBA{0, 220, 255, 240});
        return;
    }

    const ColorRGBA col{0, 255, 130, 240};
    if (s.mode == StudioMode::BoxZone)
    {
        const auto [mins, maxs] = ZoneGeometry::BoxFromCorners(*s.point1, s.currentAim, s.height);
        ZoneDefinition tmp;
        tmp.shape = ZoneShape::Box;
        ZoneGeometry::ApplyBox(tmp, mins, maxs);
        ZoneGeometry::BuildRenderSegments(tmp, ZoneBorderStyle::Wireframe, m_previewSegs);
        AddAimMarker(m_previewSegs, s.currentAim, 0.0f, 12.0f);
        m_renderer->DrawPreview(slot, m_previewSegs, col);
        return;
    }

    if (s.mode == StudioMode::CylinderZone || s.mode == StudioMode::SphereZone)
    {
        const Vec3 p1 = *s.point1;
        const float dx = s.currentAim.x - p1.x;
        const float dy = s.currentAim.y - p1.y;
        const float rad = std::max(ZoneGeometry::MinSize, std::sqrt(dx * dx + dy * dy));
        ZoneDefinition tmp;
        tmp.shape = (s.mode == StudioMode::CylinderZone) ? ZoneShape::Cylinder : ZoneShape::Sphere;
        tmp.center = p1;
        tmp.radius = rad;
        tmp.height = s.height;
        ZoneGeometry::SyncEnvelope(tmp);
        ZoneGeometry::BuildRenderSegments(tmp, ZoneBorderStyle::Wireframe, m_previewSegs);
        AddAimMarker(m_previewSegs, s.currentAim, 0.0f, 12.0f);
        m_renderer->DrawPreview(slot, m_previewSegs, col);
    }
}

} // namespace s2m_zones
