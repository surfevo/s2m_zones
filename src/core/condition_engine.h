#pragma once

#include "zone_models.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace s2m_zones
{

struct ZoneEvalContext
{
    int aliveT = 0;
    int aliveCT = 0;
    int totalServerPlayers = 0;
    float roundElapsedSeconds = 0.0f;
    bool isBombPlanted = false;
    bool isWarmup = false;
    int scoreDiff = 0;
    std::string activePhaseId;
};

class ConditionEngine
{
public:
    static bool Evaluate(const ConditionGroup& group, const ZoneEvalContext& ctx);
    static bool EvaluateRule(const ConditionRule& rule, const ZoneEvalContext& ctx);

    static bool TryParseUtcIso(std::string_view iso, int64_t& outEpochSec);
    static bool IsWithinScheduleWindow(std::string_view fromUtc, std::string_view untilUtc, int64_t utcEpochSec);
    static bool IsLayerEnabled(std::string_view layerName, const std::vector<std::string>& activeLayers);

    static bool IsZoneActive(
        const ZoneDefinition& zone,
        const ZoneEvalContext& ctx,
        const std::vector<std::string>& activeLayers,
        int64_t utcEpochSec,
        bool effectiveEnabled);

    static bool IsZoneBlockEntryActive(
        const ZoneDefinition& zone,
        const ZoneEvalContext& ctx,
        bool effectiveBlockEntry);
};

} // namespace s2m_zones
