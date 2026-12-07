#pragma once

#include "zone_models.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace s2m_zones
{

struct ActiveRaceRun
{
    std::string courseId;
    float startTime = 0.0f;
    int lastCheckpoint = 0;
};

struct RaceCompleteResult
{
    bool completed = false;
    double elapsedSeconds = 0.0;
    bool isNewPersonalBest = false;
    bool isNewMapRecord = false;
    std::string errorMessage;
};

class RaceTimerEngine
{
public:
    void StartRun(int slot, const std::string& courseId, float now);
    bool TryReachCheckpoint(int slot, const std::string& courseId, int checkpointOrder, int& outReached);

    RaceCompleteResult CompleteRun(
        int slot,
        uint64_t steamId,
        const std::string& playerName,
        const std::string& courseId,
        int requiredCheckpoints,
        float now,
        float peakSpeed,
        const std::string& nowUtcIso,
        std::vector<RaceRecordEntry>& records);

    std::optional<double> GetActiveElapsed(int slot, float now) const;
    std::optional<ActiveRaceRun> GetActiveRun(int slot) const;

    static std::vector<RaceRecordEntry> GetTopRecords(
        const std::vector<RaceRecordEntry>& all,
        const std::string& courseId,
        int count = 10);

    void ResetPlayer(int slot);
    void ResetAll();

private:
    std::unordered_map<int, ActiveRaceRun> m_activeRuns;
};

} // namespace s2m_zones
