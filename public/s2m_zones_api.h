#pragma once

#include <cstddef>
#include <cstdint>

#define S2M_ZONES_API_INTERFACE "S2MZonesAPI001"

namespace s2m_zones
{

class IZonesListener
{
public:
    virtual ~IZonesListener() = default;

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
};

} // namespace s2m_zones
