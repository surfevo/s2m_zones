#include "condition_engine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace s2m_zones
{

namespace
{
bool EqualsIgnoreCase(std::string_view a, std::string_view b)
{
    auto trim = [](std::string_view s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
        return s;
    };
    a = trim(a);
    b = trim(b);
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

int64_t DaysFromCivil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}
} // namespace

bool ConditionEngine::Evaluate(const ConditionGroup& group, const ZoneEvalContext& ctx)
{
    if (group.rules.empty())
        return false;

    if (group.matchMode == ConditionMatchMode::All)
    {
        for (const auto& r : group.rules)
        {
            if (!EvaluateRule(r, ctx))
                return false;
        }
        return true;
    }

    for (const auto& r : group.rules)
    {
        if (EvaluateRule(r, ctx))
            return true;
    }
    return false;
}

bool ConditionEngine::EvaluateRule(const ConditionRule& rule, const ZoneEvalContext& ctx)
{
    bool hasAny = false;

    if (rule.anyTeamAliveAtMost.has_value())
    {
        hasAny = true;
        if (ctx.aliveT > *rule.anyTeamAliveAtMost && ctx.aliveCT > *rule.anyTeamAliveAtMost)
            return false;
    }

    if (rule.totalAliveAtMost.has_value())
    {
        hasAny = true;
        if ((ctx.aliveT + ctx.aliveCT) > *rule.totalAliveAtMost)
            return false;
    }

    if (rule.roundElapsedAtLeastSeconds.has_value())
    {
        hasAny = true;
        if (ctx.roundElapsedSeconds < *rule.roundElapsedAtLeastSeconds)
            return false;
    }

    if (rule.roundElapsedBelowSeconds.has_value())
    {
        hasAny = true;
        if (ctx.roundElapsedSeconds >= *rule.roundElapsedBelowSeconds)
            return false;
    }

    if (rule.serverPlayersAtLeast.has_value())
    {
        hasAny = true;
        if (ctx.totalServerPlayers < *rule.serverPlayersAtLeast)
            return false;
    }

    if (rule.serverPlayersBelow.has_value())
    {
        hasAny = true;
        if (ctx.totalServerPlayers >= *rule.serverPlayersBelow)
            return false;
    }

    if (rule.bombPlanted.has_value())
    {
        hasAny = true;
        if (ctx.isBombPlanted != *rule.bombPlanted)
            return false;
    }

    if (rule.warmupOnly.has_value())
    {
        hasAny = true;
        if (ctx.isWarmup != *rule.warmupOnly)
            return false;
    }

    if (rule.scoreDiffAtLeast.has_value())
    {
        hasAny = true;
        if (std::abs(ctx.scoreDiff) < *rule.scoreDiffAtLeast)
            return false;
    }

    if (!rule.requirePhase.empty())
    {
        hasAny = true;
        if (!EqualsIgnoreCase(ctx.activePhaseId, rule.requirePhase))
            return false;
    }

    return hasAny;
}

bool ConditionEngine::TryParseUtcIso(std::string_view iso, int64_t& outEpochSec)
{
    while (!iso.empty() && std::isspace(static_cast<unsigned char>(iso.front()))) iso.remove_prefix(1);
    while (!iso.empty() && std::isspace(static_cast<unsigned char>(iso.back()))) iso.remove_suffix(1);
    if (iso.size() < 10) return false;

    auto parseDigits = [](std::string_view sv, size_t pos, size_t len, int& out) -> bool {
        if (pos + len > sv.size()) return false;
        int val = 0;
        for (size_t i = 0; i < len; ++i)
        {
            const unsigned char c = static_cast<unsigned char>(sv[pos + i]);
            if (!std::isdigit(c)) return false;
            val = val * 10 + (c - '0');
        }
        out = val;
        return true;
    };

    int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    if (iso[4] != '-' || iso[7] != '-') return false;
    if (!parseDigits(iso, 0, 4, y) || !parseDigits(iso, 5, 2, m) || !parseDigits(iso, 8, 2, d))
        return false;

    if (iso.size() >= 19 && (iso[10] == 'T' || iso[10] == 't' || iso[10] == ' ') &&
        iso[13] == ':' && iso[16] == ':')
    {
        if (!parseDigits(iso, 11, 2, hh) || !parseDigits(iso, 14, 2, mm) || !parseDigits(iso, 17, 2, ss))
            return false;
    }

    if (m < 1 || m > 12 || d < 1 || d > 31) return false;

    const int64_t days = DaysFromCivil(y, static_cast<unsigned>(m), static_cast<unsigned>(d));
    outEpochSec = days * 86400LL + static_cast<int64_t>(hh) * 3600LL +
                  static_cast<int64_t>(mm) * 60LL + static_cast<int64_t>(ss);
    return true;
}

bool ConditionEngine::IsWithinScheduleWindow(std::string_view fromUtc, std::string_view untilUtc, int64_t utcEpochSec)
{
    int64_t startSec = 0;
    if (TryParseUtcIso(fromUtc, startSec) && utcEpochSec < startSec)
        return false;

    int64_t endSec = 0;
    if (TryParseUtcIso(untilUtc, endSec) && utcEpochSec > endSec)
        return false;

    return true;
}

bool ConditionEngine::IsLayerEnabled(std::string_view layerName, const std::vector<std::string>& activeLayers)
{
    std::string_view trimmed = layerName;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) trimmed.remove_prefix(1);
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.remove_suffix(1);
    if (trimmed.empty())
        return true;

    for (const auto& l : activeLayers)
    {
        if (EqualsIgnoreCase(l, trimmed))
            return true;
    }
    return false;
}

bool ConditionEngine::IsZoneActive(
    const ZoneDefinition& zone,
    const ZoneEvalContext& ctx,
    const std::vector<std::string>& activeLayers,
    int64_t utcEpochSec,
    bool effectiveEnabled)
{
    if (!effectiveEnabled) return false;
    if (!IsLayerEnabled(zone.mapLayer, activeLayers)) return false;
    if (!IsWithinScheduleWindow(zone.activeFromUtc, zone.activeUntilUtc, utcEpochSec)) return false;
    if (zone.scheduleIntervalSeconds > 0.5f && zone.scheduleActiveDurationSeconds > 0.0f &&
        zone.scheduleActiveDurationSeconds < zone.scheduleIntervalSeconds)
    {
        const float cyclePos = std::fmod(std::max(0.0f, ctx.roundElapsedSeconds), zone.scheduleIntervalSeconds);
        if (cyclePos >= zone.scheduleActiveDurationSeconds)
            return false;
    }
    if (zone.activeWhenCondition.has_value() && !zone.activeWhenCondition->rules.empty() &&
        !Evaluate(*zone.activeWhenCondition, ctx))
        return false;
    if (zone.disableWhenCondition.has_value() && !zone.disableWhenCondition->rules.empty() &&
        Evaluate(*zone.disableWhenCondition, ctx))
        return false;
    return true;
}

bool ConditionEngine::IsZoneBlockEntryActive(
    const ZoneDefinition& zone,
    const ZoneEvalContext& ctx,
    bool effectiveBlockEntry)
{
    const bool antiRushBlocking = (zone.antiRushSeconds > 0.0f && !ctx.isWarmup &&
                                   ctx.roundElapsedSeconds < zone.antiRushSeconds);
    if (!effectiveBlockEntry && !antiRushBlocking) return false;
    if (!antiRushBlocking && zone.blockBelowPlayers > 0 && ctx.totalServerPlayers >= zone.blockBelowPlayers)
        return false;
    if (zone.disableBlockWhenCondition.has_value() && !zone.disableBlockWhenCondition->rules.empty() &&
        Evaluate(*zone.disableBlockWhenCondition, ctx))
        return false;
    return true;
}

} // namespace s2m_zones
