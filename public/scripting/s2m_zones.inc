/**
 * Source2Mod Standalone Zones Plugin API (s2m_zones.smx)
 * Version 2 (Cross-plugin + Calagopus s2m_bridge support)
 */

#if defined _s2m_zones_included
 #endinput
#endif
#define _s2m_zones_included

#include <source2mod/types>

enum ZoneFlags
{
	ZoneFlag_None              = 0,
	ZoneFlag_GodMode           = (1 << 0),
	ZoneFlag_NoDamageOut       = (1 << 1),
	ZoneFlag_NoDamageIn        = (1 << 2),
	ZoneFlag_NoDamageDealt     = (1 << 3),
	ZoneFlag_NoFallDamage      = (1 << 4),
	ZoneFlag_HeadshotOnly      = (1 << 5),
	ZoneFlag_NoBlock           = (1 << 6),
	ZoneFlag_NoBuy             = (1 << 7),
	ZoneFlag_NoGrenades        = (1 << 8),
	ZoneFlag_NoShoot           = (1 << 9),
	ZoneFlag_NoDrop            = (1 << 10),
	ZoneFlag_InfiniteAmmo      = (1 << 11),
	ZoneFlag_AntiFlash         = (1 << 12),
	ZoneFlag_Stealth           = (1 << 13),
	ZoneFlag_Hazard            = (1 << 14),
	ZoneFlag_Exclusion         = (1 << 15),
	ZoneFlag_ProjectileBlocker = (1 << 16),
	ZoneFlag_BlockEntry        = (1 << 17),
	ZoneFlag_ForceField        = (1 << 18),
	ZoneFlag_RaceCheckpoint    = (1 << 19),
	ZoneFlag_CapturePoint      = (1 << 20),
	ZoneFlag_Loadout           = (1 << 21),
	ZoneFlag_OneWay            = (1 << 22),
	ZoneFlag_KnifeOnly         = (1 << 23),
	ZoneFlag_NoPlant           = (1 << 24),
	ZoneFlag_ReflectDamage     = (1 << 25),
	ZoneFlag_FallReset         = (1 << 26),
	ZoneFlag_AntiRush          = (1 << 27)
};

/**
 * Checks whether a player (CPlayerSlot, 0..MaxClients-1) is inside a zone by ID or name.
 */
native bool Zones_IsPlayerInZone(CPlayerSlot slot, const char[] zoneIdOrName);

/**
 * Gets the highest-priority zone containing the player.
 */
native bool Zones_GetPlayerPrimaryZone(CPlayerSlot slot, char[] outId, int idMaxlen, char[] outName, int nameMaxlen);

/**
 * Gets the number of zones the player is currently inside.
 */
native int Zones_GetPlayerZonesCount(CPlayerSlot slot);

/**
 * Gets the zone at index (0..Zones_GetPlayerZonesCount-1) for a player.
 */
native bool Zones_GetPlayerZoneAt(CPlayerSlot slot, int index, char[] outId, int idMaxlen, char[] outName, int nameMaxlen);

/**
 * Checks whether the player has all bits of flagMask active from their current zones.
 */
native bool Zones_HasFlag(CPlayerSlot slot, int flagMask);

/**
 * Gets the active callout name for the player's current primary zone.
 */
native bool Zones_GetPlayerCallout(CPlayerSlot slot, char[] outCallout, int maxlen);

/**
 * Writes player slots inside a zone into outSlots; returns count written.
 */
native int Zones_GetPlayersInZone(const char[] zoneIdOrName, int[] outSlots, int maxSlots);

/**
 * Gets total number of live zones on the current map.
 */
native int Zones_GetZoneCount();

/**
 * Gets live zone ID and name by index (0..Zones_GetZoneCount-1).
 */
native bool Zones_GetZoneAt(int index, char[] outId, int idMaxlen, char[] outName, int nameMaxlen);

/**
 * Finds all active zones containing world point pos[3] and writes comma-separated IDs.
 * Returns count of matching zones.
 */
native int Zones_GetZonesAtPoint(const float pos[3], char[] outIdsCsv, int maxlen);

/**
 * Runtime-toggles a zone enabled state.
 */
native bool Zones_SetZoneEnabled(const char[] zoneIdOrName, bool enabled);

/**
 * Reloads config, presets, and current map zones from disk.
 */
native bool Zones_ReloadMap();

/**
 * Exports compact JSON telemetry snapshot (map, profile, zones, occupancy, analytics, WR)
 * for Calagopus s2m_bridge and external integrations.
 */
native bool Zones_ExportTelemetryJson(char[] outJson, int maxlen);

/**
 * Creates a temporary runtime-only box zone (not saved to disk).
 */
native bool Zones_CreateTransientBox(
	const char[] name,
	float minX, float minY, float minZ,
	float maxX, float maxY, float maxZ,
	float durationSeconds,
	char[] outId,
	int idMaxlen);

/**
 * Removes a transient runtime zone by ID.
 */
native bool Zones_RemoveTransient(const char[] zoneId);

/**
 * Pre-enter forward. Return Action_Supersede to dynamically block entry.
 */
forward Source2ModAction Zones_OnPlayerEnterPre(CPlayerSlot slot, const char[] zoneId, const char[] zoneName);

forward void Zones_OnPlayerEntered(CPlayerSlot slot, const char[] zoneId, const char[] zoneName);
forward void Zones_OnPlayerExited(CPlayerSlot slot, const char[] zoneId, const char[] zoneName);
forward void Zones_OnPlayerBlocked(CPlayerSlot slot, const char[] zoneId, const char[] zoneName, const char[] reason);
forward void Zones_OnZoneCaptured(const char[] zoneId, const char[] zoneName, int teamNum);
forward void Zones_OnMapLoaded(const char[] mapName);
forward void Zones_OnRaceFinished(CPlayerSlot slot, const char[] courseId, float elapsedSeconds, bool isNewPb, bool isNewWr);

public SharedPlugin __pl_s2m_zones =
{
	name = "s2m_zones",
	file = "s2m_zones.smx",
#if defined REQUIRE_PLUGIN
	required = 1,
#else
	required = 0,
#endif
};
