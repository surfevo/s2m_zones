#pragma once

#include "core/zone_types.h"

#include <functional>
#include <string>

namespace s2m_zones
{

enum class NotifyStyle : uint8_t
{
    Info = 0,
    Success = 1,
    Warning = 2,
    Danger = 3
};

struct RuntimeNotifier
{
    std::function<void(int slot, const std::string& msg)> sendChat;
    std::function<void(int slot, NotifyStyle style, const std::string& title, const std::string& text, float sec)> showToast;
    std::function<void(NotifyStyle style, const std::string& title, const std::string& text, float sec)> broadcastToast;
    std::function<void(int slot, const std::string& tag, const std::string& title, const std::string& sub, ColorRGBA col)> showZoneCard;
    std::function<void(int slot)> hideZoneCard;
    std::function<void(int slot, const std::string& label, const std::string& value, float progress, ColorRGBA col)> showProgress;
    std::function<void(int slot)> hideProgress;
    std::function<void(int slot, const std::string& tag, const std::string& timeStr, const std::string& sub)> showTimer;
    std::function<void(int slot)> hideTimer;
    std::function<void(int slot, const std::string& text, float sec)> showCountdown;
    std::function<void(int slot, const std::string& key, const std::string& text)> showStudioPrompt;
    std::function<void(int slot)> hideStudioPrompt;
    std::function<void(int slot, ColorRGBA col, uint32_t durationMs, uint32_t holdMs)> sendScreenFade;
    std::function<void(int slot, float amplitude, float frequency, float duration)> sendScreenShake;
    std::function<std::string(int slot, const char* phraseKey)> tr;
    std::function<std::string(int slot, const char* phraseKey, const std::vector<std::string>& args)> trFmt;
};

struct ZoneApiCallbacks
{
    std::function<bool(int slot, uint64_t steamId, const std::string& zoneId, const std::string& zoneName)> onEnterPre;
    std::function<void(int slot, uint64_t steamId, const std::string& zoneId, const std::string& zoneName)> onEntered;
    std::function<void(int slot, uint64_t steamId, const std::string& zoneId, const std::string& zoneName)> onExited;
    std::function<void(int slot, uint64_t steamId, const std::string& zoneId, const std::string& zoneName, const std::string& reason)> onBlocked;
    std::function<void(const std::string& zoneId, const std::string& zoneName, int teamNum)> onCaptured;
    std::function<void(const std::string& mapName)> onMapLoaded;
    std::function<void(int slot, uint64_t steamId, const std::string& courseId, double elapsedSec, bool isNewPb, bool isNewWr)> onRaceFinished;
};

} // namespace s2m_zones
