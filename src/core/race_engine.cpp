#include "race_engine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace s2m_zones
{

namespace
{
bool EqualsICase(const std::string& a, const std::string& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}
} // namespace

void RaceTimerEngine::StartRun(int slot, const std::string& courseId, float now)
{
    if (courseId.empty()) return;
    m_activeRuns[slot] = ActiveRaceRun{courseId, now, 0};
}

bool RaceTimerEngine::TryReachCheckpoint(int slot, const std::string& courseId, int checkpointOrder, int& outReached)
{
    outReached = 0;
    auto it = m_activeRuns.find(slot);
    if (it == m_activeRuns.end()) return false;
    if (!EqualsICase(it->second.courseId, courseId)) return false;

    // Require strict sequential checkpoint progression (no skipping CP #1 -> CP #3)
    if (checkpointOrder == it->second.lastCheckpoint + 1)
    {
        it->second.lastCheckpoint = checkpointOrder;
        outReached = checkpointOrder;
        return true;
    }
    return false;
}

RaceCompleteResult RaceTimerEngine::CompleteRun(
    int slot,
    uint64_t steamId,
    const std::string& playerName,
    const std::string& courseId,
    int requiredCheckpoints,
    float now,
    float peakSpeed,
    const std::string& nowUtcIso,
    std::vector<RaceRecordEntry>& records)
{
    RaceCompleteResult res;
    auto it = m_activeRuns.find(slot);
    if (it == m_activeRuns.end() || !EqualsICase(it->second.courseId, courseId))
    {
        res.errorMessage = "not_started";
        return res;
    }

    if (requiredCheckpoints > 0 && it->second.lastCheckpoint < requiredCheckpoints)
    {
        res.errorMessage = "missing_checkpoint:" + std::to_string(it->second.lastCheckpoint) + "/" +
                           std::to_string(requiredCheckpoints);
        return res;
    }

    const double elapsed = std::max(0.001, static_cast<double>(now - it->second.startTime));
    m_activeRuns.erase(it);

    double currentMapBest = std::numeric_limits<double>::max();
    RaceRecordEntry* existingPb = nullptr;
    for (auto& r : records)
    {
        if (!EqualsICase(r.courseId, courseId)) continue;
        if (r.bestSeconds < currentMapBest) currentMapBest = r.bestSeconds;
        if (r.steamId == steamId) existingPb = &r;
    }

    const bool isNewMapRecord = elapsed < currentMapBest;
    bool isNewPb = false;

    if (!existingPb)
    {
        records.push_back(RaceRecordEntry{courseId, steamId, playerName, elapsed, peakSpeed, nowUtcIso});
        isNewPb = true;
    }
    else if (elapsed < existingPb->bestSeconds)
    {
        existingPb->bestSeconds = elapsed;
        existingPb->peakSpeed = std::max(existingPb->peakSpeed, peakSpeed);
        existingPb->playerName = playerName;
        existingPb->recordedAtUtc = nowUtcIso;
        isNewPb = true;
    }

    res.completed = true;
    res.elapsedSeconds = elapsed;
    res.isNewPersonalBest = isNewPb;
    res.isNewMapRecord = isNewMapRecord;
    return res;
}

std::optional<double> RaceTimerEngine::GetActiveElapsed(int slot, float now) const
{
    auto it = m_activeRuns.find(slot);
    if (it == m_activeRuns.end()) return std::nullopt;
    return std::max(0.0, static_cast<double>(now - it->second.startTime));
}

std::optional<ActiveRaceRun> RaceTimerEngine::GetActiveRun(int slot) const
{
    auto it = m_activeRuns.find(slot);
    if (it == m_activeRuns.end()) return std::nullopt;
    return it->second;
}

std::vector<RaceRecordEntry> RaceTimerEngine::GetTopRecords(
    const std::vector<RaceRecordEntry>& all,
    const std::string& courseId,
    int count)
{
    std::vector<RaceRecordEntry> filtered;
    for (const auto& r : all)
    {
        if (EqualsICase(r.courseId, courseId))
            filtered.push_back(r);
    }
    std::sort(filtered.begin(), filtered.end(), [](const RaceRecordEntry& a, const RaceRecordEntry& b) {
        return a.bestSeconds < b.bestSeconds;
    });
    if (count > 0 && filtered.size() > static_cast<size_t>(count))
        filtered.resize(static_cast<size_t>(count));
    return filtered;
}

void RaceTimerEngine::ResetPlayer(int slot)
{
    m_activeRuns.erase(slot);
}

void RaceTimerEngine::ResetAll()
{
    m_activeRuns.clear();
}

} // namespace s2m_zones
