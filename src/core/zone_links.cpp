#include "zone_links.h"

#include <algorithm>
#include <cctype>
#include <queue>

namespace s2m_zones
{

namespace
{
bool EqualsICaseStr(const std::string& a, const std::string& b)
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

const ZoneDefinition* ZoneLinkRuntime::FindZoneByIdOrName(
    const std::vector<ZoneDefinition>& zones,
    const std::string& idOrName) const
{
    for (const auto& z : zones)
    {
        if (z.id == idOrName) return &z;
    }
    for (const auto& z : zones)
    {
        if (EqualsICaseStr(z.name, idOrName)) return &z;
    }
    return nullptr;
}

void ZoneLinkRuntime::Dispatch(
    ZoneLinkTrigger trigger,
    const std::string& sourceZoneId,
    const std::vector<ZoneDefinition>& zones,
    float now,
    int maxDepth)
{
    struct PendingDispatch
    {
        ZoneLinkTrigger trigger;
        std::string sourceId;
        int depth;
    };

    std::queue<PendingDispatch> q;
    q.push({trigger, sourceZoneId, 0});

    while (!q.empty())
    {
        auto cur = std::move(q.front());
        q.pop();
        if (cur.depth >= maxDepth) continue;

        const ZoneDefinition* src = FindZoneByIdOrName(zones, cur.sourceId);
        if (!src) continue;

        for (const auto& link : src->links)
        {
            if (link.trigger != cur.trigger || link.targetZoneId.empty())
                continue;

            const ZoneDefinition* target = FindZoneByIdOrName(zones, link.targetZoneId);
            if (!target) continue;

            RuntimeZoneOverride& ov = m_overrides[target->id];
            const bool wasEnabled = ov.enabledOverride.value_or(target->enabled);

            switch (link.action)
            {
                case ZoneLinkAction::Enable:
                    ov.enabledOverride = true;
                    ov.enabledExpiresAt.reset();
                    break;
                case ZoneLinkAction::Disable:
                    ov.enabledOverride = false;
                    ov.enabledExpiresAt.reset();
                    break;
                case ZoneLinkAction::Toggle:
                    ov.enabledOverride = !wasEnabled;
                    ov.enabledExpiresAt.reset();
                    break;
                case ZoneLinkAction::TimedEnable:
                    ov.enabledOverride = true;
                    ov.enabledExpiresAt = now + std::max(0.1f, link.durationSeconds);
                    break;
                case ZoneLinkAction::TimedDisable:
                    ov.enabledOverride = false;
                    ov.enabledExpiresAt = now + std::max(0.1f, link.durationSeconds);
                    break;
                case ZoneLinkAction::SetColor:
                    if (!link.colorHex.empty())
                        ov.colorOverride = link.colorHex;
                    break;
                case ZoneLinkAction::ToggleBlockEntry:
                    ov.blockEntryOverride = !ov.blockEntryOverride.value_or(target->blockEntry);
                    break;
            }

            const bool isEnabledNow = ov.enabledOverride.value_or(target->enabled);
            if (isEnabledNow != wasEnabled && (cur.depth + 1) < maxDepth)
            {
                q.push({isEnabledNow ? ZoneLinkTrigger::OnEnter : ZoneLinkTrigger::OnExit,
                        target->id,
                        cur.depth + 1});
            }
        }
    }
}

void ZoneLinkRuntime::TickExpiries(float now)
{
    for (auto it = m_overrides.begin(); it != m_overrides.end();)
    {
        auto& ov = it->second;
        if (ov.enabledExpiresAt.has_value() && now >= *ov.enabledExpiresAt)
        {
            ov.enabledOverride.reset();
            ov.enabledExpiresAt.reset();
        }
        if (!ov.enabledOverride.has_value() && !ov.blockEntryOverride.has_value() && !ov.colorOverride.has_value())
            it = m_overrides.erase(it);
        else
            ++it;
    }
}

bool ZoneLinkRuntime::GetEffectiveEnabled(const ZoneDefinition& z) const
{
    auto it = m_overrides.find(z.id);
    if (it != m_overrides.end() && it->second.enabledOverride.has_value())
        return *it->second.enabledOverride;
    return z.enabled;
}

bool ZoneLinkRuntime::GetEffectiveBlockEntry(const ZoneDefinition& z) const
{
    auto it = m_overrides.find(z.id);
    if (it != m_overrides.end() && it->second.blockEntryOverride.has_value())
        return *it->second.blockEntryOverride;
    return z.blockEntry;
}

std::string ZoneLinkRuntime::GetEffectiveColor(const ZoneDefinition& z) const
{
    auto it = m_overrides.find(z.id);
    if (it != m_overrides.end() && it->second.colorOverride.has_value())
        return *it->second.colorOverride;
    return z.colorHex;
}

void ZoneLinkRuntime::SetEnabledOverride(const std::string& zoneId, bool enabled)
{
    auto& ov = m_overrides[zoneId];
    ov.enabledOverride = enabled;
    ov.enabledExpiresAt.reset();
}

void ZoneLinkRuntime::SetColorOverride(const std::string& zoneId, std::string colorHex)
{
    auto& ov = m_overrides[zoneId];
    ov.colorOverride = std::move(colorHex);
}

void ZoneLinkRuntime::ClearZoneOverride(const std::string& zoneId)
{
    m_overrides.erase(zoneId);
}

void ZoneLinkRuntime::ResetAll()
{
    m_overrides.clear();
}

} // namespace s2m_zones
