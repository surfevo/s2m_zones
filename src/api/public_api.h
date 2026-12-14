#pragma once

#include "runtime/runtime_callbacks.h"
#include "s2m_zones_api.h"
#include "storage/zone_store.h"

#include <vector>

namespace s2m_zones
{

class ZoneEngine;

class ZonesPublicApi final : public IZonesAPI
{
public:
    void Initialize(ZoneStore* store, ZoneEngine* engine);
    void Load();
    void Unload();

    ZoneApiCallbacks MakeCallbacks();

    int GetApiVersion() const override { return 2; }

    bool IsPlayerInZone(int slot, const char* zoneIdOrName) const override;
    bool GetPlayerPrimaryZone(int slot, char* outId, size_t idLen, char* outName, size_t nameLen) const override;
    int GetPlayerZonesCount(int slot) const override;
    bool GetPlayerZoneAt(int slot, int index, char* outId, size_t idLen, char* outName, size_t nameLen) const override;
    int GetPlayersInZone(const char* zoneIdOrName, int* outSlots, int maxSlots) const override;
    bool HasZoneFlag(int slot, uint32_t flagMask) const override;
    bool GetPlayerCallout(int slot, char* outBuf, size_t maxLen) const override;

    bool SetZoneEnabled(const char* zoneIdOrName, bool enabled) override;
    bool CreateTransientBoxZone(
        const char* name,
        float minX, float minY, float minZ,
        float maxX, float maxY, float maxZ,
        float durationSeconds,
        char* outId,
        size_t idLen) override;
    bool RemoveTransientZone(const char* zoneId) override;

    void RegisterListener(IZonesListener* listener) override;
    void UnregisterListener(IZonesListener* listener) override;

    int GetZoneCount() const override;
    bool GetZoneAt(int index, char* outId, size_t idLen, char* outName, size_t nameLen) const override;
    int GetZonesAtPoint(float x, float y, float z, char* outIdsCsv, size_t maxLen) const override;
    bool ReloadMapZones() override;
    bool ExportTelemetryJson(char* outJson, size_t maxLen) const override;

    std::string BuildTelemetryJson() const;

private:
    ZoneStore* m_store = nullptr;
    ZoneEngine* m_engine = nullptr;
    std::vector<IZonesListener*> m_listeners;
};

} // namespace s2m_zones
