#pragma once

#include "zone_types.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace s2m_zones
{

enum class ZoneShape : uint8_t
{
    Box = 0,
    Cylinder = 1,
    Sphere = 2,
    Polygon = 3
};

enum class ZoneTeam : uint8_t
{
    All = 0,
    T = 1,
    CT = 2
};

enum class ZoneBorderStyle : uint8_t
{
    Wireframe = 0,
    FloorOnly = 1,
    CornerPosts = 2,
    Pulse = 3,
    Rainbow = 4
};

enum class ZoneForceFieldKind : uint8_t
{
    None = 0,
    Wind = 1,
    Conveyor = 2,
    Vortex = 3,
    Repulsor = 4
};

enum class ZoneRaceRole : uint8_t
{
    None = 0,
    Start = 1,
    Checkpoint = 2,
    Finish = 3
};

enum class AntiCampAction : uint8_t
{
    Warn = 0,
    Damage = 1,
    Slay = 2,
    Push = 3
};

enum class ZoneVoiceMode : uint8_t
{
    None = 0,
    MuteAll = 1,
    ZoneOnly = 2
};

enum class OneWayMode : uint8_t
{
    None = 0,
    AllowExitOnly = 1,
    AllowEnterOnly = 2
};

enum class ZoneLinkTrigger : uint8_t
{
    OnEnter = 0,
    OnExit = 1,
    OnCaptureT = 2,
    OnCaptureCT = 3
};

enum class ZoneLinkAction : uint8_t
{
    Enable = 0,
    Disable = 1,
    Toggle = 2,
    TimedEnable = 3,
    TimedDisable = 4,
    SetColor = 5,
    ToggleBlockEntry = 6
};

enum class ConditionMatchMode : uint8_t
{
    All = 0,
    Any = 1
};

enum class ZoneFlag : uint32_t
{
    None = 0,
    GodMode = 1u << 0,
    NoDamageOut = 1u << 1,
    NoDamageIn = 1u << 2,
    NoDamageDealt = 1u << 3,
    NoFallDamage = 1u << 4,
    HeadshotOnly = 1u << 5,
    NoBlock = 1u << 6,
    NoBuy = 1u << 7,
    NoGrenades = 1u << 8,
    NoShoot = 1u << 9,
    NoDrop = 1u << 10,
    InfiniteAmmo = 1u << 11,
    AntiFlash = 1u << 12,
    Stealth = 1u << 13,
    Hazard = 1u << 14,
    Exclusion = 1u << 15,
    ProjectileBlocker = 1u << 16,
    BlockEntry = 1u << 17,
    ForceField = 1u << 18,
    RaceCheckpoint = 1u << 19,
    CapturePoint = 1u << 20,
    Loadout = 1u << 21,
    OneWay = 1u << 22,
    KnifeOnly = 1u << 23,
    NoPlant = 1u << 24,
    ReflectDamage = 1u << 25,
    FallReset = 1u << 26,
    AntiRush = 1u << 27
};

struct ConditionRule
{
    std::optional<int> anyTeamAliveAtMost;
    std::optional<int> totalAliveAtMost;
    std::optional<float> roundElapsedAtLeastSeconds;
    std::optional<float> roundElapsedBelowSeconds;
    std::optional<int> serverPlayersAtLeast;
    std::optional<int> serverPlayersBelow;
    std::optional<bool> bombPlanted;
    std::optional<bool> warmupOnly;
    std::optional<int> scoreDiffAtLeast;
    std::string requirePhase;
};

struct ConditionGroup
{
    ConditionMatchMode matchMode = ConditionMatchMode::Any;
    std::vector<ConditionRule> rules;
};

struct ZoneLink
{
    ZoneLinkTrigger trigger = ZoneLinkTrigger::OnEnter;
    ZoneLinkAction action = ZoneLinkAction::Toggle;
    std::string targetZoneId;
    float durationSeconds = 5.0f;
    std::string colorHex;
};

struct ZoneDefinition
{
    std::string id;
    std::string name = "Zone";
    ZoneShape shape = ZoneShape::Box;

    Vec3 mins{};
    Vec3 maxs{};
    Vec3 center{};
    float radius = 128.0f;
    float height = 128.0f;
    std::vector<Vec3> polygonPoints;

    int priority = 0;
    bool isExclusion = false;
    bool enabled = true;
    bool locked = false;
    std::vector<std::string> tags;
    std::string calloutName;

    // Appearance & Feedback
    std::string colorHex = "#00C8FF";
    bool showBorder = false;
    ZoneBorderStyle borderStyle = ZoneBorderStyle::Wireframe;
    float proximityVisibleDistance = 0.0f;
    bool messages = true;
    std::string screenFadeColorHex;
    uint8_t screenFadeAlpha = 45;
    float screenShakeAmplitude = 0.0f;
    std::string ambientSoundEvent;

    // Team, Permissions & Conditions
    ZoneTeam team = ZoneTeam::All;
    std::vector<std::string> allowedPermissions;
    std::vector<std::string> bypassPermissions;
    std::optional<ConditionGroup> activeWhenCondition;
    std::optional<ConditionGroup> disableWhenCondition;
    std::optional<ConditionGroup> disableBlockWhenCondition;

    // Combat & Damage
    bool godMode = false;
    bool noDamageOut = false;
    bool noDamageIn = false;
    bool noDamageDealt = false;
    bool noFallDamage = false;
    float damageMultiplier = 1.0f;
    bool headshotOnly = false;
    bool knifeBypassProtection = false;
    std::vector<std::string> weaponDamageExceptions;
    float lifeStealPercent = 0.0f;
    float reflectDamagePercent = 0.0f;

    // Healing, Armor & Hazard
    bool heal = false;
    float healPerSecond = 10.0f;
    int healMax = 100;
    bool armor = false;
    float armorPerSecond = 10.0f;
    int armorMax = 100;
    float hazardDamagePerSecond = 0.0f;
    float hazardSlayAfterSeconds = 0.0f;

    // Physics & Movement
    bool gravity = false;
    float gravityScale = 0.5f;
    float speedScale = 1.0f;
    bool noBlock = false;
    bool jumpPad = false;
    Vec3 jumpPadVelocity{0.0f, 0.0f, 550.0f};
    ZoneForceFieldKind forceFieldKind = ZoneForceFieldKind::None;
    Vec3 forceFieldDirection{1.0f, 0.0f, 0.0f};
    float forceFieldStrength = 280.0f;

    // Teleport & Respawn
    bool teleportEnabled = false;
    Vec3 teleportTarget{};
    Angles3 teleportAngles{};
    bool preserveVelocity = false;
    bool autoRespawnOnDeath = false;
    float autoRespawnDelaySeconds = 1.5f;
    std::string respawnTargetZoneId;

    // Weapon, Projectile & Entity Rules
    bool noBuy = false;
    bool noGrenades = false;
    bool noShoot = false;
    bool noDrop = false;
    bool knifeOnly = false;
    bool noPlant = false;
    bool stripWeaponsOnEnter = false;
    std::vector<std::string> weaponWhitelist;
    std::vector<std::string> weaponBlacklist;
    bool infiniteAmmo = false;
    bool projectileBlocker = false;
    bool antiFlash = false;
    bool entityCleaner = false;

    // Entry Block / One-Way / Capacity / Queue / Anti-Camp
    bool blockEntry = false;
    int blockBelowPlayers = 0;
    float antiRushSeconds = 0.0f;
    OneWayMode oneWayMode = OneWayMode::None;
    int maxPlayers = 0;
    bool queueEnabled = false;
    std::string queueDestinationZoneId;
    float antiCampSeconds = 0.0f;
    AntiCampAction antiCampAction = AntiCampAction::Warn;

    // Per-Player Filters & Trigger Cooldown / Limit
    float triggerCooldownSeconds = 0.0f;
    int maxTriggersPerRound = 0;
    std::string requireWeaponClass;
    int requireHealthBelow = 0;
    bool fallReset = false;

    // Capture (KOTH) & Economy Yield
    bool captureEnabled = false;
    float captureSeconds = 5.0f;
    float captureRewardIntervalSeconds = 5.0f;
    int captureMoneyPerTick = 150;
    int captureBonusHeal = 5;
    bool yieldEnabled = false;
    float yieldIntervalSeconds = 5.0f;
    int yieldMoney = 100;

    // Player Appearance & Voice
    bool stealthEnabled = false;
    uint8_t stealthAlpha = 60;
    bool trueStealth = false;
    bool glowEnabled = false;
    std::string glowColorHex = "#00FFAA";
    float playerScale = 1.0f;
    ZoneVoiceMode voiceMode = ZoneVoiceMode::None;

    // Race / Parkour
    std::string raceCourseId;
    ZoneRaceRole raceRole = ZoneRaceRole::None;
    int checkpointOrder = 0;

    // Shrinking / Moving & Schedule
    bool shrinkEnabled = false;
    Vec3 shrinkTargetCenter{};
    float shrinkMinRadius = 96.0f;
    float shrinkSpeedPerSecond = 12.0f;
    Vec3 moveTargetOffset{};
    float moveSpeed = 0.0f;
    float scheduleIntervalSeconds = 0.0f;
    float scheduleActiveDurationSeconds = 30.0f;

    // Triggers & Extended Gameplay
    std::vector<std::string> onEnterCommands;
    std::vector<std::string> onExitCommands;
    std::vector<std::string> onStayCommands;
    std::string onEnterSound;
    std::string onExitSound;
    std::string emitterParticle;
    bool iceFloor = false;
    bool autoBhop = false;
    float preSpeedCap = 0.0f;
    bool ctfEnabled = false;
    ZoneTeam ctfFlagTeam = ZoneTeam::All;
    bool radarHidden = false;
    std::string mapLayer;
    std::string activeFromUtc;
    std::string activeUntilUtc;

    // New: Zone Loadout & Mini Zone Links
    bool loadoutEnabled = false;
    std::vector<std::string> loadoutWeapons;
    int loadoutHealth = 0;
    int loadoutArmor = 0;
    bool loadoutHelmet = false;
    bool restoreLoadoutOnExit = true;
    std::vector<ZoneLink> links;

    // Runtime-only (not serialized)
    bool isTransient = false;
    float transientExpiresAt = 0.0f;
};

struct CustomSpawnDefinition
{
    std::string id;
    std::string name = "Spawn";
    Vec3 position{};
    Angles3 angles{};
    ZoneTeam team = ZoneTeam::All;
    int priority = 0;
    bool enabled = true;
    std::string tag;
};

struct RaceRecordEntry
{
    std::string courseId;
    uint64_t steamId = 0;
    std::string playerName;
    double bestSeconds = 0.0;
    float peakSpeed = 0.0f;
    std::string recordedAtUtc;
};

struct ZoneAnalyticsRecord
{
    std::string zoneId;
    std::string zoneName;
    int64_t totalEntries = 0;
    int64_t totalBlocks = 0;
    int64_t killsInside = 0;
    double totalStaySeconds = 0.0;
};

struct ZonePreset
{
    std::string id;
    std::string displayName;
    std::string description;
    ZoneDefinition templateZone;
};

struct ZoneMapDocument
{
    int formatVersion = 1;
    std::string mapName;
    std::string profile = "default";
    std::string activePhaseId;
    std::vector<std::string> activeLayers;
    std::vector<ZoneDefinition> zones;
    std::vector<CustomSpawnDefinition> spawns;
    std::vector<RaceRecordEntry> raceRecords;
    std::unordered_map<std::string, ZoneAnalyticsRecord> analytics;
};

struct PluginConfig
{
    std::string chatPrefix = "[Zones]";
    float defaultGridSize = 8.0f;
    float defaultHeight = 128.0f;
    float beamWidth = 1.5f;
    float beamLodDistance = 2600.0f;
    int maxBeamBudget = 512;
    bool chatEnterExitMessages = true;
    bool useCustomHud = true;
    bool floorSnapDefault = true;
    bool requirePermission = true;
    std::vector<std::string> permissions{"zones.admin", "zones.builder"};
    std::string bypassPermission = "zones.bypass";
};

} // namespace s2m_zones
