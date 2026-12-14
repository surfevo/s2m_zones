#pragma once

#include <cstddef>
#include <cstdint>

#define S2M_ZONES_API_INTERFACE    "S2MZonesAPI001"
#define S2M_ZONES_API_V2_INTERFACE "S2MZonesAPI002"

namespace s2m_zones
{

class IZonesListener
{
public:
    virtual ~IZonesListener() = default;

    // Return false to block the player from entering this zone (pre-enter hook).
    virtual bool OnPlayerEnterZonePre(int slot, uint64_t steamId, const char* zoneId, const char* zoneName)
    {
        (void)slot; (void)steamId; (void)zoneId; (void)zoneName;
        return true;
    }
    virtual void OnPlayerEnteredZone(int slot, uint64_t steamId, const char* zoneId, const char* zoneName)
    {
        (void)slot; (void)steamId; (void)zoneId; (void)zoneName;
    }
    virtual void OnPlayerExitedZone(int slot, uint64_t steamId, const char* zoneId, const char* zoneName)
    {
        (void)slot; (void)steamId; (void)zoneId; (void)zoneName;
    }
    virtual void OnPlayerBlockedByZone(int slot, uint64_t steamId, const char* zoneId, const char* zoneName, const char* reason)
    {
        (void)slot; (void)steamId; (void)zoneId; (void)zoneName; (void)reason;
    }
    virtual void OnZoneCaptured(const char* zoneId, const char* zoneName, int teamNum)
    {
        (void)zoneId; (void)zoneName; (void)teamNum;
    }
    virtual void OnMapZonesLoaded(const char* mapName)
    {
        (void)mapName;
    }
    virtual void OnRaceFinished(int slot, uint64_t steamId, const char* courseId, double elapsedSeconds, bool isNewPb, bool isNewWr)
    {
        (void)slot; (void)steamId; (void)courseId; (void)elapsedSeconds; (void)isNewPb; (void)isNewWr;
    }
};

class IZonesAPI
{
public:
    virtual ~IZonesAPI() = default;

    virtual int GetApiVersion() const = 0;

    virtual bool IsPlayerInZone(int slot, const char* zoneIdOrName) const = 0;
    virtual bool GetPlayerPrimaryZone(int slot, char* outId, size_t idLen, char* outName, size_t nameLen) const = 0;
    virtual int GetPlayerZonesCount(int slot) const = 0;
    virtual bool GetPlayerZoneAt(int slot, int index, char* outId, size_t idLen, char* outName, size_t nameLen) const = 0;
    virtual int GetPlayersInZone(const char* zoneIdOrName, int* outSlots, int maxSlots) const = 0;
    virtual bool HasZoneFlag(int slot, uint32_t flagMask) const = 0;
    virtual bool GetPlayerCallout(int slot, char* outBuf, size_t maxLen) const = 0;

    virtual bool SetZoneEnabled(const char* zoneIdOrName, bool enabled) = 0;
    virtual bool CreateTransientBoxZone(
        const char* name,
        float minX, float minY, float minZ,
        float maxX, float maxY, float maxZ,
        float durationSeconds,
        char* outId,
        size_t idLen) = 0;
    virtual bool RemoveTransientZone(const char* zoneId) = 0;

    virtual void RegisterListener(IZonesListener* listener) = 0;
    virtual void UnregisterListener(IZonesListener* listener) = 0;

    // --- S2MZonesAPI002 additions (Cross-plugin & Calagopus s2m_bridge) ---
    virtual int GetZoneCount() const = 0;
    virtual bool GetZoneAt(int index, char* outId, size_t idLen, char* outName, size_t nameLen) const = 0;
    virtual int GetZonesAtPoint(float x, float y, float z, char* outIdsCsv, size_t maxLen) const = 0;
    virtual bool ReloadMapZones() = 0;
    virtual bool ExportTelemetryJson(char* outJson, size_t maxLen) const = 0;
};

} // namespace s2m_zones
