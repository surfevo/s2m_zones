#pragma once

#include "zone_models.h"

#include <string>
#include <vector>

namespace s2m_zones
{

struct EffectiveZoneRules
{
    std::string primaryZoneId;
    std::string loadoutZoneId;
    std::string hazardSlayZoneId;
    std::vector<std::string> noDamageOutZoneIds;
    std::vector<std::string> noDamageInZoneIds;
    bool hasActiveZone = false;
    bool isExcluded = false;

    bool godMode = false;
    bool noDamageOut = false;
    bool noDamageIn = false;
    bool noDamageDealt = false;
    bool noFallDamage = false;
    float damageMultiplier = 1.0f;
    bool headshotOnly = false;
    bool knifeBypassProtection = false;
    float lifeStealPercent = 0.0f;
    float reflectDamagePercent = 0.0f;

    bool heal = false;
    float healPerSecond = 0.0f;
    int healMax = 0;

    bool armor = false;
    float armorPerSecond = 0.0f;
    int armorMax = 0;

    float hazardDamagePerSecond = 0.0f;
    float hazardSlayAfterSeconds = 0.0f;

    bool hasGravity = false;
    float gravityScale = 1.0f;
    float speedScale = 1.0f;
    bool noBlock = false;

    bool noBuy = false;
    bool noGrenades = false;
    bool noShoot = false;
    bool noDrop = false;
    bool knifeOnly = false;
    bool noPlant = false;
    bool infiniteAmmo = false;
    bool antiFlash = false;
    bool fallReset = false;

    bool stealthEnabled = false;
    uint8_t stealthAlpha = 255;
    bool trueStealth = false;
    bool glowEnabled = false;
    std::string glowColorHex;
    float playerScale = 1.0f;
    ZoneVoiceMode voiceMode = ZoneVoiceMode::None;

    bool iceFloor = false;
    bool autoBhop = false;
    float preSpeedCap = 0.0f;
    bool radarHidden = false;
};

enum class OneWayDecision : uint8_t
{
    Allow = 0,
    BlockEntry = 1,
    PullBackInside = 2
};

class OneWayEvaluator
{
public:
    static OneWayDecision EvaluateOneWayTransition(
        OneWayMode mode,
        bool wasInside,
        bool isInsideNow,
        bool bypassed,
        bool exemptTransition);
};

class ZoneRuleResolver
{
public:
    static EffectiveZoneRules Evaluate(const std::vector<const ZoneDefinition*>& activeZones);
};

} // namespace s2m_zones
