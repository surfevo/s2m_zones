#pragma once

#include "zone_models.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace s2m_zones
{

struct RuntimeZoneOverride
{
    std::optional<bool> enabledOverride;
    std::optional<float> enabledExpiresAt;

    std::optional<bool> blockEntryOverride;
    std::optional<std::string> colorOverride;
};

class ZoneLinkRuntime
{
public:
    static constexpr int DefaultMaxDepth = 4;

    void Dispatch(
        ZoneLinkTrigger trigger,
        const std::string& sourceZoneId,
        const std::vector<ZoneDefinition>& zones,
        float now,
        int maxDepth = DefaultMaxDepth);

    void TickExpiries(float now);

    bool GetEffectiveEnabled(const ZoneDefinition& z) const;
    bool GetEffectiveBlockEntry(const ZoneDefinition& z) const;
    std::string GetEffectiveColor(const ZoneDefinition& z) const;

    void SetEnabledOverride(const std::string& zoneId, bool enabled);
    void SetColorOverride(const std::string& zoneId, std::string colorHex);
    void ClearZoneOverride(const std::string& zoneId);
    void ResetAll();

private:
    const ZoneDefinition* FindZoneByIdOrName(const std::vector<ZoneDefinition>& zones, const std::string& idOrName) const;

    std::unordered_map<std::string, RuntimeZoneOverride> m_overrides;
};

} // namespace s2m_zones
