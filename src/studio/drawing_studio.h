#pragma once

#include "core/zone_models.h"
#include "runtime/runtime_callbacks.h"
#include "storage/zone_store.h"

#include <source2mod/ISource2ModCommands.h>
#include <source2mod/ISource2ModTypes.h>

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class CCSPlayerController;

namespace s2m_zones
{

class ZoneEngine;
class ZoneRenderer;

enum class StudioMode : uint8_t
{
    BoxZone = 0,
    CylinderZone = 1,
    SphereZone = 2,
    PolygonZone = 3,
    LiveFaceGrab = 4
};

class DrawingStudio
{
public:
    void Initialize(ZoneStore* store, ZoneRenderer* renderer, RuntimeNotifier notifier);
    void Load();
    void Unload();

    bool IsDrawing(int slot) const { return m_sessions.count(slot) > 0; }
    std::unordered_set<int> ActiveSlots() const;
    int GetGrabEditorSlot(const std::string& zoneId) const;

    bool IsFloorSnapEnabled(int slot) const;
    bool ToggleFloorSnap(CCSPlayerController* player);

    bool IsAdminTestMode(int slot) const { return m_adminTestMode.count(slot) > 0; }
    bool ToggleAdminTestMode(CCSPlayerController* player);

    void StartZoneDraw(
        CCSPlayerController* player,
        std::string name,
        ZoneShape shape,
        std::function<void(const ZoneDefinition&)> onCompleted,
        std::function<void()> onCancelled = nullptr,
        std::optional<ZoneDefinition> existing = std::nullopt);

    bool StartLiveFaceGrab(
        CCSPlayerController* player,
        const std::string& zoneId,
        std::function<void(const std::string& zoneId)> onCompleted = nullptr,
        std::function<void()> onCancelled = nullptr);

    const ZoneDefinition* InspectLookedZone(CCSPlayerController* player, const ZoneEngine& engine) const;

    bool MirrorZone(
        CCSPlayerController* player,
        const std::string& zoneId,
        bool mirrorX,
        bool pivotAtPlayer,
        std::string* outNewId = nullptr);

    void Cancel(int slot, bool invokeCallback = true);
    void CancelAll();
    void OnPlayerDisconnected(int slot);
    void OnTick(float now);

private:
    struct DrawSession
    {
        StudioMode mode = StudioMode::BoxZone;
        std::string name;
        std::optional<ZoneDefinition> existingZone;

        // Live Face-Grab state
        std::string grabZoneId;
        ZoneDefinition grabOriginal;
        ZoneDefinition grabWorking;
        bool grabLocked = false;
        Vec3 grabFaceNormal{};
        Vec3 grabAnchorPoint{};
        float grabStartOffset = 0.0f;

        std::optional<Vec3> point1;
        std::vector<Vec3> polyPoints;
        Vec3 currentAim{};
        Vec3 currentNormal{0.0f, 0.0f, 1.0f};
        float gridSize = 8.0f;
        float height = 128.0f;

        uint64_t lastButtons = 0;
        float lastActionTime = 0.0f;
        float lastKeyTime = 0.0f;
        float lastHintTime = 0.0f;

        std::function<void(const ZoneDefinition&)> onDrawCompleted;
        std::function<void(const std::string&)> onGrabCompleted;
        std::function<void()> onCancelled;
    };

    Action OnLookAtWeapon(const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post);
    void HandlePrimaryAction(CCSPlayerController* player, DrawSession& s, float now);
    void HandleCycleGrid(CCSPlayerController* player, DrawSession& s);
    void HandleCycleHeight(CCSPlayerController* player, DrawSession& s);
    void UpdateLiveFaceGrab(CCSPlayerController* player, DrawSession& s);
    void RenderPreview(int slot, const DrawSession& s);
    void CompletePolygonZone(CCSPlayerController* player, DrawSession& s);

    ZoneStore* m_store = nullptr;
    ZoneRenderer* m_renderer = nullptr;
    RuntimeNotifier m_notifier;

    Source2ModCommandHookId m_hLookAtWeapon = 0;
    std::unordered_map<int, DrawSession> m_sessions;
    std::unordered_map<int, bool> m_floorSnapOverrides;
    std::unordered_set<int> m_adminTestMode;
    std::vector<BeamSegment> m_previewSegs;
};

} // namespace s2m_zones
