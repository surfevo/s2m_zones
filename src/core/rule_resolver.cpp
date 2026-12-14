#include "rule_resolver.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace s2m_zones
{

OneWayDecision OneWayEvaluator::EvaluateOneWayTransition(
    OneWayMode mode,
    bool wasInside,
    bool isInsideNow,
    bool bypassed,
    bool exemptTransition)
{
    if (mode == OneWayMode::None || bypassed || exemptTransition)
        return OneWayDecision::Allow;

    if (mode == OneWayMode::AllowExitOnly)
    {
        if (!wasInside && isInsideNow)
            return OneWayDecision::BlockEntry;
        return OneWayDecision::Allow;
    }

    if (mode == OneWayMode::AllowEnterOnly)
    {
        if (wasInside && !isInsideNow)
            return OneWayDecision::PullBackInside;
        return OneWayDecision::Allow;
    }

    return OneWayDecision::Allow;
}

EffectiveZoneRules ZoneRuleResolver::Evaluate(const std::vector<const ZoneDefinition*>& activeZones)
{
    EffectiveZoneRules result;
    if (activeZones.empty())
        return result;

    int maxExclusionPriority = std::numeric_limits<int>::min();
    for (const ZoneDefinition* z : activeZones)
    {
        if (z && z->isExclusion && z->priority > maxExclusionPriority)
            maxExclusionPriority = z->priority;
    }

    std::vector<const ZoneDefinition*> valid;
    valid.reserve(activeZones.size());
    for (const ZoneDefinition* z : activeZones)
    {
        if (!z || z->isExclusion) continue;
        if (maxExclusionPriority != std::numeric_limits<int>::min() && z->priority <= maxExclusionPriority)
            continue;
        valid.push_back(z);
    }

    if (valid.empty())
    {
        result.isExcluded = (maxExclusionPriority != std::numeric_limits<int>::min());
        return result;
    }

    std::stable_sort(valid.begin(), valid.end(), [](const ZoneDefinition* a, const ZoneDefinition* b) {
        return a->priority > b->priority;
    });

    result.hasActiveZone = true;
    result.primaryZoneId = valid[0]->id;

    bool gravitySet = false;
    bool speedSet = false;
    bool scaleSet = false;
    bool dmgMultSet = false;
    bool voiceSet = false;

    for (const ZoneDefinition* z : valid)
    {
        if (z->godMode) result.godMode = true;
        if (z->noDamageOut)
        {
            result.noDamageOut = true;
            result.noDamageOutZoneIds.push_back(z->id);
        }
        if (z->noDamageIn)
        {
            result.noDamageIn = true;
            result.noDamageInZoneIds.push_back(z->id);
        }
        if (z->noDamageDealt) result.noDamageDealt = true;
        if (z->noFallDamage) result.noFallDamage = true;
        if (z->headshotOnly) result.headshotOnly = true;
        if (z->knifeBypassProtection) result.knifeBypassProtection = true;
        if (z->lifeStealPercent > result.lifeStealPercent)
            result.lifeStealPercent = z->lifeStealPercent;
        if (z->reflectDamagePercent > result.reflectDamagePercent)
            result.reflectDamagePercent = z->reflectDamagePercent;

        if (!dmgMultSet && std::fabs(z->damageMultiplier - 1.0f) > 0.01f)
        {
            result.damageMultiplier = z->damageMultiplier;
            dmgMultSet = true;
        }

        if (z->heal)
        {
            result.heal = true;
            result.healPerSecond = std::max(result.healPerSecond, z->healPerSecond);
            result.healMax = std::max(result.healMax, z->healMax);
        }

        if (z->armor)
        {
            result.armor = true;
            result.armorPerSecond = std::max(result.armorPerSecond, z->armorPerSecond);
            result.armorMax = std::max(result.armorMax, z->armorMax);
        }

        if (z->hazardDamagePerSecond > result.hazardDamagePerSecond)
            result.hazardDamagePerSecond = z->hazardDamagePerSecond;
        if (z->hazardSlayAfterSeconds > 0.0f &&
            (result.hazardSlayAfterSeconds <= 0.0f || z->hazardSlayAfterSeconds < result.hazardSlayAfterSeconds))
        {
            result.hazardSlayAfterSeconds = z->hazardSlayAfterSeconds;
            result.hazardSlayZoneId = z->id;
        }

        if (z->gravity && !gravitySet)
        {
            result.hasGravity = true;
            result.gravityScale = z->gravityScale;
            gravitySet = true;
        }

        if (!speedSet && std::fabs(z->speedScale - 1.0f) > 0.01f)
        {
            result.speedScale = z->speedScale;
            speedSet = true;
        }

        if (z->noBlock) result.noBlock = true;
        if (z->noBuy) result.noBuy = true;
        if (z->noGrenades) result.noGrenades = true;
        if (z->noShoot) result.noShoot = true;
        if (z->noDrop) result.noDrop = true;
        if (z->knifeOnly) result.knifeOnly = true;
        if (z->noPlant) result.noPlant = true;
        if (z->infiniteAmmo) result.infiniteAmmo = true;
        if (z->antiFlash) result.antiFlash = true;
        if (z->fallReset) result.fallReset = true;

        if (z->stealthEnabled)
        {
            result.stealthEnabled = true;
            result.stealthAlpha = std::min(result.stealthAlpha, z->stealthAlpha);
        }
        if (z->trueStealth) result.trueStealth = true;

        if (z->glowEnabled && !result.glowEnabled)
        {
            result.glowEnabled = true;
            result.glowColorHex = z->glowColorHex;
        }

        if (!scaleSet && std::fabs(z->playerScale - 1.0f) > 0.01f)
        {
            result.playerScale = z->playerScale;
            scaleSet = true;
        }

        if (!voiceSet && z->voiceMode != ZoneVoiceMode::None)
        {
            result.voiceMode = z->voiceMode;
            voiceSet = true;
        }

        if (z->iceFloor) result.iceFloor = true;
        if (z->autoBhop) result.autoBhop = true;
        if (z->preSpeedCap > 50.0f && (result.preSpeedCap <= 0.0f || z->preSpeedCap < result.preSpeedCap))
            result.preSpeedCap = z->preSpeedCap;
        if (z->radarHidden) result.radarHidden = true;

        if (z->loadoutEnabled && result.loadoutZoneId.empty())
            result.loadoutZoneId = z->id;
    }

    return result;
}

} // namespace s2m_zones
