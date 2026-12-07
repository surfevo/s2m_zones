#include "hud_bridge.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModClients.h>
#include <source2mod/ISource2ModNetworkMessages.h>
#include <source2mod/ISource2ModPaths.h>
#include <source2mod/ISource2ModScheduler.h>
#include <source2mod/ISource2ModTranslations.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/enums/EBaseUserMessages.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <stack>
#include <unordered_map>

namespace fs = std::filesystem;

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
HudColor ToHudColor(ColorRGBA c)
{
    if (c.r > 200 && c.g < 90 && c.b < 90) return HudColor::Red;
    if (c.g > 200 && c.r < 110 && c.b < 110) return HudColor::Green;
    if (c.b > 200 && c.r < 110 && c.g < 150) return HudColor::Blue;
    if (c.r > 200 && c.g > 180 && c.b < 90) return HudColor::Yellow;
    if (c.r > 200 && c.g >= 90 && c.g <= 180 && c.b < 90) return HudColor::Orange;
    if (c.r > 150 && c.b > 180 && c.g < 120) return HudColor::Purple;
    if (c.g > 180 && c.b > 200 && c.r < 120) return HudColor::Cyan;
    return HudColor::White;
}

HudToastStyle ToHudToastStyle(NotifyStyle s)
{
    switch (s)
    {
    case NotifyStyle::Success: return HudToastStyle::Success;
    case NotifyStyle::Warning: return HudToastStyle::Warning;
    case NotifyStyle::Danger:  return HudToastStyle::Danger;
    default:                   return HudToastStyle::Info;
    }
}
#endif

bool ReadWholeFile(const fs::path& p, std::string& out)
{
    std::error_code ec;
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec))
        return false;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    out = ss.str();
    return !out.empty();
}

std::string SanitizeCenterHtml(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s)
    {
        if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '&') out += "&amp;";
        else if (c == '\n') out += " - ";
        else if (c != '\r') out.push_back(c);
    }
    return out;
}

float SafeCurTime()
{
    CGlobalVars* gv = GetGlobalVars();
    return gv ? gv->curtime : 0.0f;
}

// Tracks live menu instances by slot + monotonic serial to safely unwind
// callbacks or evaluators that close/replace the active menu re-entrantly.
std::unordered_map<int, uint64_t> s_liveCenterSerialBySlot;
uint64_t s_nextCenterSerial = 1;

bool IsCenterInstanceOpen(int slot, uint64_t serial)
{
    auto it = s_liveCenterSerialBySlot.find(slot);
    return it != s_liveCenterSerialBySlot.end() && it->second == serial;
}

class ZonesCenterHtmlMenuInstance final : public IMenuInstance
{
public:
    ZonesCenterHtmlMenuInstance(CCSPlayerController* pPlayer, IBaseMenu* pMenu)
        : IMenuInstance(pPlayer, pMenu)
        , rootMenu_(pMenu)
        , slot_(pPlayer ? pPlayer->GetSlot() : -1)
        , serial_(s_nextCenterSerial++)
        , openedAt_(SafeCurTime())
    {
        if (slot_ >= 0)
            s_liveCenterSerialBySlot[slot_] = serial_;
        keyToOption_.assign(7, -1);
    }

    ~ZonesCenterHtmlMenuInstance() override
    {
        auto it = s_liveCenterSerialBySlot.find(slot_);
        if (it != s_liveCenterSerialBySlot.end() && it->second == serial_)
            s_liveCenterSerialBySlot.erase(it);
    }

    void Display() override
    {
        if (!player_ || !menu_ || slot_ < 0)
            return;

        const int slot = slot_;
        const uint64_t serial = serial_;

        IBaseMenu* baseMenu = dynamic_cast<IBaseMenu*>(menu_);
        std::string rawTitle = baseMenu ? baseMenu->DisplayTitle(player_) : menu_->Title();
        if (!IsCenterInstanceOpen(slot, serial))
            return;

        std::vector<bool> visible;
        if (!BuildVisibility(menu_, slot, serial, visible))
            return;

        const auto& opts = menu_->Options();
        const int maxSelectable = std::clamp(baseMenu ? baseMenu->GetItemsPerPage() : 5, 1, kMaxPerPage);

        std::vector<int> pageIndices;
        int nextOffset = static_cast<int>(opts.size());
        bool hasNext = false;
        PageItemsFrom(opts, visible, currentOffset_, maxSelectable, pageIndices, nextOffset, hasNext);

        const bool hasBack = (page_ > 0 && !prevPageOffsets_.empty()) || !submenuStack_.empty();
        const bool hasExit = menu_->GetExitButton();
        const int totalPages = ComputeTotalPages(opts, visible, maxSelectable);

        auto* centerStyle = dynamic_cast<CenterHtmlMenu*>(menu_);
        const std::string titleColor = centerStyle ? centerStyle->TitleColor : "yellow";
        const std::string enabledColor = centerStyle ? centerStyle->EnabledColor : "green";
        const std::string disabledColor = centerStyle ? centerStyle->DisabledColor : "grey";
        const std::string prevColor = centerStyle ? centerStyle->PrevPageColor : "yellow";
        const std::string nextColor = centerStyle ? centerStyle->NextPageColor : "yellow";
        const std::string closeColor = centerStyle ? centerStyle->CloseColor : "red";

        std::string html;
        html.reserve(512);
        html += "<font color='";
        html += titleColor;
        html += "'><b>";
        html += SanitizeCenterHtml(rawTitle);
        if (totalPages > 1)
        {
            html += " [";
            html += std::to_string(page_ + 1);
            html += "/";
            html += std::to_string(totalPages);
            html += "]";
        }
        html += "</b></font><br>";

        std::vector<int> nextKeyToOption(7, -1);
        uint32_t nextMask = 0;
        int keyNum = 1;

        for (int idx : pageIndices)
        {
            const auto& opt = opts[idx];
            auto textEval = opt.TextEvaluator;
            std::string rawText = textEval ? textEval(player_) : opt.Text;
            if (!IsCenterInstanceOpen(slot, serial))
                return;

            if (opt.IsText)
            {
                html += "<font color='#dddddd'>";
                html += SanitizeCenterHtml(rawText);
                html += "</font><br>";
                continue;
            }

            if (keyNum > kMaxPerPage)
                continue;

            bool disabled = opt.Disabled;
            if (!disabled && opt.DisabledEvaluator)
            {
                auto disEval = opt.DisabledEvaluator;
                disabled = disEval(player_);
                if (!IsCenterInstanceOpen(slot, serial))
                    return;
            }

            html += "<font color='";
            html += (disabled ? disabledColor : enabledColor);
            html += "'>!";
            html += std::to_string(keyNum);
            html += ". ";
            html += SanitizeCenterHtml(rawText);
            html += "</font><br>";

            if (!disabled)
            {
                nextMask |= (1u << keyNum);
                nextKeyToOption[keyNum] = idx;
            }
            ++keyNum;
        }

        if (hasBack || hasNext || hasExit)
        {
            bool needSep = false;
            if (hasBack)
            {
                html += "<font color='";
                html += prevColor;
                html += "'>!7 &lt;- Back</font>";
                nextMask |= (1u << 7);
                needSep = true;
            }
            if (hasNext)
            {
                if (needSep)
                    html += "  ";
                html += "<font color='";
                html += nextColor;
                html += "'>!8 Next -&gt;</font>";
                nextMask |= (1u << 8);
                needSep = true;
            }
            if (hasExit)
            {
                if (needSep)
                    html += "  ";
                html += "<font color='";
                html += closeColor;
                html += "'>!9 Close</font>";
                nextMask |= (1u << 9);
            }
        }

        keyToOption_ = std::move(nextKeyToOption);
        keyMask_ = nextMask;

        const float now = SafeCurTime();
        if (g_pSource2ModClients &&
            (html != sentHtml_ || now < sentAt_ || (now - sentAt_) >= kRefreshIntervalSec))
        {
            sentHtml_ = html;
            sentAt_ = now;
            cleared_ = false;
            g_pSource2ModClients->PrintToCenterHtml(CPlayerSlot(slot_), sentHtml_.c_str(), kPanelDurationMs, true);
        }
    }

    void OnKeyPress(CCSPlayerController* pPlayer, int iKey) override
    {
        if (!player_ || !menu_ || (pPlayer && pPlayer != player_))
            return;

        const int slot = slot_;
        const uint64_t serial = serial_;

        if (iKey == 9)
        {
            if (menu_->GetExitButton())
                End(MenuEndReason::Exit);
            return;
        }

        if (iKey == 7)
        {
            if (page_ > 0 && !prevPageOffsets_.empty())
            {
                PrevPage();
                return;
            }
            if (!submenuStack_.empty())
            {
                SubmenuState prev = std::move(submenuStack_.top());
                submenuStack_.pop();
                menu_ = prev.menu;
                page_ = prev.page;
                currentOffset_ = prev.currentOffset;
                prevPageOffsets_ = std::move(prev.prevPageOffsets);
                sentHtml_.clear();
                Display();
                return;
            }
            return;
        }

        if (iKey == 8)
        {
            std::vector<bool> visible;
            if (!BuildVisibility(menu_, slot, serial, visible))
                return;

            IBaseMenu* baseMenu = dynamic_cast<IBaseMenu*>(menu_);
            const auto& opts = menu_->Options();
            const int maxSelectable = std::clamp(baseMenu ? baseMenu->GetItemsPerPage() : 5, 1, kMaxPerPage);

            std::vector<int> pageIndices;
            int nextOffset = static_cast<int>(opts.size());
            bool hasNext = false;
            PageItemsFrom(opts, visible, currentOffset_, maxSelectable, pageIndices, nextOffset, hasNext);
            if (!hasNext)
                return;

            prevPageOffsets_.push(currentOffset_);
            currentOffset_ = nextOffset;
            ++page_;
            sentHtml_.clear();
            Display();
            return;
        }

        if (iKey < 1 || iKey > kMaxPerPage || iKey >= static_cast<int>(keyToOption_.size()))
            return;

        const int optIdx = keyToOption_[iKey];
        auto& opts = menu_->Options();
        if (optIdx < 0 || optIdx >= static_cast<int>(opts.size()))
            return;

        auto& optRef = opts[optIdx];
        if (optRef.IsText || optRef.Hidden)
            return;

        bool disabled = optRef.Disabled;
        if (!disabled && optRef.DisabledEvaluator)
        {
            auto disEval = optRef.DisabledEvaluator;
            disabled = disEval(player_);
            if (!IsCenterInstanceOpen(slot, serial))
                return;
        }
        if (disabled)
            return;

        ChatMenuOption selectedCopy = optRef;
        if (selectedCopy.Submenu)
        {
            SubmenuState state;
            state.menu = menu_;
            state.page = page_;
            state.currentOffset = currentOffset_;
            state.prevPageOffsets = prevPageOffsets_;
            submenuStack_.push(std::move(state));

            menu_ = selectedCopy.Submenu;
            page_ = 0;
            currentOffset_ = 0;
            while (!prevPageOffsets_.empty())
                prevPageOffsets_.pop();
            sentHtml_.clear();
            Display();
            return;
        }

        if (IBaseMenu* baseMenu = dynamic_cast<IBaseMenu*>(menu_))
        {
            baseMenu->OnOptionSelected(player_, selectedCopy, optIdx);
        }
        else if (selectedCopy.OnSelect)
        {
            selectedCopy.OnSelect(player_, selectedCopy);
        }

        if (!IsCenterInstanceOpen(slot, serial))
            return;

        if (selectedCopy.CloseOnSelect)
        {
            End(MenuEndReason::Selected);
            return;
        }

        if (!selectedCopy.StayOnPage)
        {
            switch (menu_->GetPostSelectAction())
            {
            case PostSelectAction::Close:
                End(MenuEndReason::Selected);
                return;
            case PostSelectAction::Reset:
                Reset();
                break;
            case PostSelectAction::Nothing:
                break;
            }
        }

        sentHtml_.clear();
        Display();
    }

    void Reset() override
    {
        IMenuInstance::Reset();
        sentHtml_.clear();
    }

    void Close() override
    {
        ClearDisplayIfNeeded();
    }

    void OnFrame() override
    {
        if (!player_ || !menu_)
            return;

        const int timeoutSec = rootMenu_ ? rootMenu_->GetTimeout() : 0;
        if (timeoutSec > 0)
        {
            const float now = SafeCurTime();
            if (now < openedAt_)
                openedAt_ = now;
            else if ((now - openedAt_) >= static_cast<float>(timeoutSec))
            {
                End(MenuEndReason::Timeout);
                return;
            }
        }

        Display();
    }

    bool AcceptsKeys() const override { return true; }

    uint32_t KeyMask() const override { return keyMask_; }

    void OnEnd(MenuEndReason eReason) override
    {
        const MenuEndReason effectiveReason = pendingEndReason_.value_or(eReason);
        pendingEndReason_.reset();

        if (effectiveReason != MenuEndReason::Replaced && effectiveReason != MenuEndReason::Disconnected)
            ClearDisplayIfNeeded();

        if (rootMenu_)
            rootMenu_->OnMenuEnd(player_, effectiveReason);
    }

private:
    static constexpr int kMaxPerPage = 6;
    static constexpr int kMaxLinesPerPage = 6;
    static constexpr int kPanelDurationMs = 5000;
    static constexpr float kRefreshIntervalSec = 0.5f;

    struct SubmenuState
    {
        IMenu* menu{nullptr};
        int page{0};
        int currentOffset{0};
        std::stack<int> prevPageOffsets;
    };

    void End(MenuEndReason reason)
    {
        pendingEndReason_ = reason;
        if (g_pSource2ModMenus && player_)
        {
            g_pSource2ModMenus->CloseActiveMenu(player_);
            return;
        }
        OnEnd(reason);
    }

    void ClearDisplayIfNeeded()
    {
        if (cleared_ || slot_ < 0 || !g_pSource2ModClients)
            return;
        cleared_ = true;
        g_pSource2ModClients->PrintToCenterHtml(CPlayerSlot(slot_), " ", 1, true);
    }

    bool BuildVisibility(IMenu* menu, int slot, uint64_t serial, std::vector<bool>& outVisible) const
    {
        const auto& opts = menu->Options();
        outVisible.assign(opts.size(), false);
        for (size_t i = 0; i < opts.size(); ++i)
        {
            if (opts[i].Hidden)
                continue;
            if (!opts[i].VisibleEvaluator)
            {
                outVisible[i] = true;
                continue;
            }
            auto visEval = opts[i].VisibleEvaluator;
            const bool vis = visEval(player_);
            if (!IsCenterInstanceOpen(slot, serial))
                return false;
            outVisible[i] = vis;
        }
        return true;
    }

    static void PageItemsFrom(
        const std::vector<ChatMenuOption>& opts,
        const std::vector<bool>& visible,
        int startOffset,
        int maxSelectable,
        std::vector<int>& outIndices,
        int& outNextOffset,
        bool& outHasNext)
    {
        outIndices.clear();
        const int n = static_cast<int>(opts.size());
        outNextOffset = n;
        outHasNext = false;

        int selectableCount = 0;
        int lines = 0;
        int i = std::max(0, startOffset);

        while (i < n)
        {
            if (!visible[i])
            {
                ++i;
                continue;
            }

            const bool isText = opts[i].IsText;
            if (!isText && selectableCount >= maxSelectable)
            {
                outNextOffset = i;
                outHasNext = true;
                break;
            }
            if (!outIndices.empty() && lines >= kMaxLinesPerPage)
            {
                outNextOffset = i;
                outHasNext = true;
                break;
            }

            outIndices.push_back(i);
            ++lines;
            if (!isText)
                ++selectableCount;
            ++i;
        }

        if (!outHasNext)
        {
            for (int j = i; j < n; ++j)
            {
                if (visible[j])
                {
                    outNextOffset = j;
                    outHasNext = true;
                    break;
                }
            }
        }
    }

    static int ComputeTotalPages(
        const std::vector<ChatMenuOption>& opts,
        const std::vector<bool>& visible,
        int maxSelectable)
    {
        const int n = static_cast<int>(opts.size());
        int off = 0;
        int total = 0;
        std::vector<int> tmp;
        while (off < n)
        {
            int nextOff = n;
            bool hasNext = false;
            PageItemsFrom(opts, visible, off, maxSelectable, tmp, nextOff, hasNext);
            if (tmp.empty())
                break;
            ++total;
            if (!hasNext || nextOff <= off)
                break;
            off = nextOff;
        }
        return std::max(1, total);
    }

    IBaseMenu* rootMenu_{nullptr};
    int slot_{-1};
    uint64_t serial_{0};
    float openedAt_{0.0f};
    float sentAt_{-100.0f};
    std::string sentHtml_;
    uint32_t keyMask_{0};
    std::vector<int> keyToOption_;
    std::stack<SubmenuState> submenuStack_;
    std::optional<MenuEndReason> pendingEndReason_;
    bool cleared_{false};
};

} // namespace

void HudBridge::Initialize(const PluginConfig* config)
{
    m_config = config;
}

void HudBridge::Load()
{
    if (g_pSource2ModCookies && m_hudOptOutCookie == 0)
    {
        m_hudOptOutCookie = g_pSource2ModCookies->RegisterCookie(
            "s2m_zones_hud_optout",
            "Disable s2m_zones Panorama HUD overlays (1 = disabled)",
            SOURCE2MOD_COOKIE_PUBLIC);
    }
    LoadTranslations();
    AcquireCustomhud();
}

void HudBridge::Unload()
{
    if (g_pSource2ModMenus)
    {
        for (const auto& [slot, active] : m_activeMenus)
        {
            if (auto* p = CCSPlayerController::FromSlot(slot))
            {
                g_pSource2ModMenus->CloseActiveMenu(p);
            }
        }
    }
    m_activeMenus.clear();
    m_retiredMenus.clear();
    m_retiredPrev.clear();
    m_hudOptOutCache.clear();
    m_customhud = nullptr;
    m_customhudPluginId = 0;
}

void HudBridge::OnAllPluginsLoaded()
{
    AcquireCustomhud();
}

void HudBridge::OnPluginLoad(PluginId id, const char* /*name*/)
{
    if (!m_customhud)
    {
        AcquireCustomhud();
    }
    (void)id;
}

void HudBridge::OnPluginUnload(PluginId id)
{
    if (m_customhud && id != 0 && id == m_customhudPluginId)
    {
        m_customhud = nullptr;
        m_customhudPluginId = 0;
    }
}

void HudBridge::OnClientDisconnected(int slot)
{
    if (auto it = m_activeMenus.find(slot); it != m_activeMenus.end())
    {
        m_retiredMenus.push_back(std::move(it->second.owned));
        m_activeMenus.erase(it);
    }
    m_hudOptOutCache.erase(slot);
    m_lastTimerPrintAt.erase(slot);
}

void HudBridge::OnTick()
{
    m_retiredPrev.clear();
    if (!m_retiredMenus.empty())
    {
        m_retiredPrev = std::move(m_retiredMenus);
        m_retiredMenus.clear();
    }
}

void HudBridge::AcquireCustomhud()
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (!g_pSource2ModAPI) return;
    int ret = SOURCE2MOD_IFACE_FAILED;
    PluginId ownerId = 0;
    ICustomhudManager* iface = nullptr;
    GET_SOURCE2MOD_IFACE(iface, ICustomhudManager, CUSTOMHUD_MANAGER_INTERFACE_VERSION, ret, &ownerId);
    if (ret == SOURCE2MOD_IFACE_OK && iface)
    {
        m_customhud = iface;
        m_customhudPluginId = ownerId;
    }
#endif
}

void HudBridge::LoadTranslations()
{
    if (!g_pSource2ModTranslations || !g_pSource2ModPaths)
        return;

    std::vector<fs::path> candidates;
    if (const char* rootDir = SOURCE2MOD_ROOT_DIR())
    {
        candidates.push_back(fs::path(rootDir) / "translations" / "s2m_zones.phrases.json");
    }
    if (const char* cfgDir = PLUGIN_CONFIG_DIR())
    {
        candidates.push_back(fs::path(cfgDir) / "translations" / "s2m_zones.phrases.json");
    }
    if (const char* plDir = SOURCE2MOD_PLUGINS_DIR())
    {
        candidates.push_back(fs::path(plDir) / "translations" / "s2m_zones.phrases.json");
    }

    for (const auto& p : candidates)
    {
        std::string json;
        if (ReadWholeFile(p, json))
        {
            char err[256]{};
            if (g_pSource2ModTranslations->LoadPhrasesJson(json.c_str(), err, sizeof(err)))
            {
                return;
            }
            SOURCE2MOD_LOG("[s2m_zones] Phrase JSON load warning (%s): %s\n", p.string().c_str(), err);
        }
    }
}

bool HudBridge::HasCustomhud() const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_config && !m_config->useCustomHud)
        return false;
    return m_customhud != nullptr && m_customhud->IsAvailable();
#else
    return false;
#endif
}

bool HudBridge::IsHudEnabledForPlayer(int slot) const
{
    if (m_config && !m_config->useCustomHud)
        return false;
    if (!HasCustomhud())
        return false;

    if (auto it = m_hudOptOutCache.find(slot); it != m_hudOptOutCache.end())
        return !it->second;

    if (g_pSource2ModCookies && m_hudOptOutCookie != 0 &&
        g_pSource2ModCookies->AreCookiesCached(CPlayerSlot(slot)))
    {
        char val[16]{};
        bool optOut = false;
        if (g_pSource2ModCookies->GetCookie(CPlayerSlot(slot), m_hudOptOutCookie, val, sizeof(val)))
        {
            optOut = (val[0] == '1');
        }
        m_hudOptOutCache[slot] = optOut;
        return !optOut;
    }
    return true;
}

bool HudBridge::ToggleHudOptOut(CCSPlayerController* player)
{
    if (!player) return false;
    const int slot = player->GetSlot();
    bool currentlyOptOut = false;
    if (auto it = m_hudOptOutCache.find(slot); it != m_hudOptOutCache.end())
    {
        currentlyOptOut = it->second;
    }
    else if (g_pSource2ModCookies && m_hudOptOutCookie != 0 &&
             g_pSource2ModCookies->AreCookiesCached(CPlayerSlot(slot)))
    {
        char val[16]{};
        if (g_pSource2ModCookies->GetCookie(CPlayerSlot(slot), m_hudOptOutCookie, val, sizeof(val)))
        {
            currentlyOptOut = (val[0] == '1');
        }
    }

    const bool nextOptOut = !currentlyOptOut;
    m_hudOptOutCache[slot] = nextOptOut;
    if (g_pSource2ModCookies && m_hudOptOutCookie != 0)
    {
        g_pSource2ModCookies->SetCookie(CPlayerSlot(slot), m_hudOptOutCookie, nextOptOut ? "1" : "0");
    }
    if (nextOptOut)
    {
        HideAllHud(slot);
    }
    SendChat(slot, Translate(slot, nextOptOut ? "zones.hud_disabled" : "zones.hud_enabled"));
    return !nextOptOut;
}

std::string HudBridge::Translate(int slot, const char* key) const
{
    if (!key) return {};
    if (g_pSource2ModTranslations)
    {
        char buf[512]{};
        g_pSource2ModTranslations->Translate(key, CPlayerSlot(slot), buf, sizeof(buf));
        if (buf[0] != '\0')
            return std::string(buf);
    }
    return std::string(key);
}

std::string HudBridge::Format(int slot, const char* key, const std::vector<std::string>& args) const
{
    if (!key) return {};
    if (g_pSource2ModTranslations)
    {
        std::vector<const char*> ptrs;
        ptrs.reserve(args.size());
        for (const auto& a : args) ptrs.push_back(a.c_str());

        char buf[1024]{};
        g_pSource2ModTranslations->FormatPhrase(
            key,
            CPlayerSlot(slot),
            ptrs.empty() ? nullptr : ptrs.data(),
            static_cast<int>(ptrs.size()),
            buf,
            sizeof(buf));
        if (buf[0] != '\0')
            return std::string(buf);
    }
    std::string out(key);
    for (const auto& a : args)
    {
        out += " | ";
        out += a;
    }
    return out;
}

void HudBridge::SendChat(int slot, const std::string& msg) const
{
    if (!g_pSource2ModClients || msg.empty()) return;
    CCSPlayerController* p = CCSPlayerController::FromSlot(slot);
    if (!p || p->IsBot() || !p->IsConnected()) return;
    const std::string prefix = (m_config && !m_config->chatPrefix.empty()) ? m_config->chatPrefix : "[Zones]";
    const std::string line = "\x04" + prefix + "\x01 " + msg;
    g_pSource2ModClients->PrintToChat(CPlayerSlot(slot), line.c_str());
}

void HudBridge::BroadcastChat(const std::string& msg) const
{
    if (!g_pSource2ModClients || msg.empty()) return;
    CGlobalVars* gv = GetGlobalVars();
    const int maxClients = gv ? gv->maxClients : 64;
    for (int slot = 0; slot < maxClients; ++slot)
    {
        SendChat(slot, msg);
    }
}

void HudBridge::ShowToast(int slot, NotifyStyle style, const std::string& title, const std::string& text, float sec) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (IsHudEnabledForPlayer(slot) && m_customhud)
    {
        m_customhud->ShowToast(CPlayerSlot(slot), ToHudToastStyle(style), title.c_str(), text.c_str(), sec);
        return;
    }
#endif
    const std::string full = text.empty() ? title : (title + ": " + text);
    SendChat(slot, full);
    (void)style;
    (void)sec;
}

void HudBridge::BroadcastToast(NotifyStyle style, const std::string& title, const std::string& text, float sec) const
{
    CGlobalVars* gv = GetGlobalVars();
    const int maxClients = gv ? gv->maxClients : 64;
    for (int slot = 0; slot < maxClients; ++slot)
    {
        if (auto* p = CCSPlayerController::FromSlot(slot); p && !p->IsBot() && p->IsConnected())
        {
            ShowToast(slot, style, title, text, sec);
        }
    }
}

void HudBridge::ShowZoneCard(int slot, const std::string& tag, const std::string& title, const std::string& sub, ColorRGBA col) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (IsHudEnabledForPlayer(slot) && m_customhud)
    {
        m_customhud->ShowCard(CPlayerSlot(slot), tag.c_str(), title.c_str(), sub.c_str(), ToHudColor(col));
        return;
    }
#endif
    (void)col;
    (void)tag;
    if (!m_config || m_config->chatEnterExitMessages)
    {
        const std::string line = sub.empty() ? title : (title + " — " + sub);
        SendChat(slot, line);
    }
}

void HudBridge::HideZoneCard(int slot) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_customhud)
        m_customhud->HideCard(CPlayerSlot(slot));
#else
    (void)slot;
#endif
}

void HudBridge::ShowProgress(int slot, const std::string& label, const std::string& value, float progress, ColorRGBA col) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (IsHudEnabledForPlayer(slot) && m_customhud)
    {
        m_customhud->ShowProgress(CPlayerSlot(slot), label.c_str(), value.c_str(), std::clamp(progress, 0.0f, 1.0f), ToHudColor(col));
        return;
    }
#endif
    (void)slot;
    (void)label;
    (void)value;
    (void)progress;
    (void)col;
}

void HudBridge::HideProgress(int slot) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_customhud)
        m_customhud->HideProgress(CPlayerSlot(slot));
#else
    (void)slot;
#endif
}

void HudBridge::ShowTimer(int slot, const std::string& tag, const std::string& timeStr, const std::string& sub) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (IsHudEnabledForPlayer(slot) && m_customhud)
    {
        m_customhud->ShowTimer(CPlayerSlot(slot), tag.c_str(), timeStr.c_str(), sub.c_str(), HudColor::Cyan);
        return;
    }
#endif
    if (g_pSource2ModClients)
    {
        CGlobalVars* gv = GetGlobalVars();
        const double now = gv ? static_cast<double>(gv->curtime) : 0.0;
        auto& lastAt = m_lastTimerPrintAt[slot];
        if (now <= 0.0 || (now - lastAt) >= 0.2 || now < lastAt)
        {
            lastAt = now;
            const std::string msg = tag + " " + timeStr + (sub.empty() ? "" : ("\n" + sub));
            g_pSource2ModClients->PrintToCenter(CPlayerSlot(slot), msg.c_str());
        }
    }
}

void HudBridge::HideTimer(int slot) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_customhud)
        m_customhud->HideTimer(CPlayerSlot(slot));
#else
    (void)slot;
#endif
}

void HudBridge::ShowCountdown(int slot, const std::string& text, float sec) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (IsHudEnabledForPlayer(slot) && m_customhud)
    {
        m_customhud->ShowCountdown(CPlayerSlot(slot), text.c_str(), sec, HudColor::Yellow);
        return;
    }
#endif
    if (g_pSource2ModClients)
        g_pSource2ModClients->PrintToCenterAlert(CPlayerSlot(slot), text.c_str());
    (void)sec;
}

void HudBridge::ShowPrompt(int slot, const std::string& key, const std::string& text, float progress) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (IsHudEnabledForPlayer(slot) && m_customhud)
    {
        m_customhud->ShowPrompt(CPlayerSlot(slot), key.c_str(), text.c_str(), progress);
        return;
    }
#endif
    if (g_pSource2ModClients)
    {
        if (m_activeMenus.find(slot) != m_activeMenus.end())
            return;
        if (CCSPlayerController* p = CCSPlayerController::FromSlot(slot);
            p && g_pSource2ModMenus && g_pSource2ModMenus->GetActiveMenu(p) != nullptr)
        {
            return;
        }
        const std::string safePrompt = SanitizeCenterHtml("[" + key + "] " + text);
        g_pSource2ModClients->PrintToCenterHtml(CPlayerSlot(slot), safePrompt.c_str(), 2500, false);
    }
    (void)progress;
}

void HudBridge::HidePrompt(int slot) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_customhud)
        m_customhud->HidePrompt(CPlayerSlot(slot));
#else
    (void)slot;
#endif
}

void HudBridge::HideAllHud(int slot) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_customhud)
        m_customhud->HideAll(CPlayerSlot(slot));
#else
    (void)slot;
#endif
}

void HudBridge::SendScreenFade(int slot, ColorRGBA col, uint32_t durationMs, uint32_t holdMs) const
{
    if (!g_pSource2ModNetworkMessages) return;
    CCSPlayerController* p = CCSPlayerController::FromSlot(slot);
    if (!p || p->IsBot() || !p->IsConnected()) return;

    void* msg = g_pSource2ModNetworkMessages->AllocateNetMessageByID(static_cast<int>(EBaseUserMessages::UM_Fade));
    if (!msg) return;

    const auto toFixed = [](uint32_t ms) -> uint32_t {
        return static_cast<uint32_t>((std::min<uint64_t>(ms, 60000ULL) * 512ULL) / 1000ULL);
    };
    const uint32_t packedColor =
        static_cast<uint32_t>(col.r) |
        (static_cast<uint32_t>(col.g) << 8) |
        (static_cast<uint32_t>(col.b) << 16) |
        (static_cast<uint32_t>(col.a) << 24);

    g_pSource2ModNetworkMessages->SetUInt32(msg, "duration", toFixed(durationMs));
    g_pSource2ModNetworkMessages->SetUInt32(msg, "hold_time", toFixed(holdMs));
    g_pSource2ModNetworkMessages->SetUInt32(msg, "flags", 0x0001u); // FFADE_IN
    g_pSource2ModNetworkMessages->SetUInt32(msg, "color", packedColor);

    g_pSource2ModNetworkMessages->SendMessage(msg, static_cast<int>(EBaseUserMessages::UM_Fade), CPlayerSlot(slot));
    g_pSource2ModNetworkMessages->DeallocateNetMessage(msg);
}

std::unique_ptr<IBaseMenu> HudBridge::CreateMenuInstance(int slot, const std::string& title, bool freezeWhileOpen) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (IsHudEnabledForPlayer(slot) && m_customhud)
    {
        auto menu = std::make_unique<HudMenu>(title);
        menu->CaptureInput = freezeWhileOpen;
        menu->DimBackground = false;
        menu->PrevText = Translate(slot, "zones.menu_prev");
        menu->NextText = Translate(slot, "zones.menu_next");
        menu->CloseText = Translate(slot, "zones.menu_close");
        menu->SetItemsPerPage(6);
        menu->SetPostSelectAction(PostSelectAction::Nothing);
        menu->SetExitButton(true);
        menu->SetTimeout(0);
        return menu;
    }
#endif
    (void)slot;
    (void)freezeWhileOpen;
    auto menu = std::make_unique<CenterHtmlMenu>(title);
    menu->TitleColor = "yellow";
    menu->EnabledColor = "green";
    menu->DisabledColor = "grey";
    menu->CloseColor = "red";
    menu->SetItemsPerPage(4);
    menu->SetPostSelectAction(PostSelectAction::Nothing);
    menu->SetExitButton(true);
    menu->SetTimeout(0);
    return menu;
}

IBaseMenu* HudBridge::MenuBuilder::AddPage(int slot, const HudBridge& bridge, const std::string& title, bool freezeWhileOpen)
{
    auto m = bridge.CreateMenuInstance(slot, title, freezeWhileOpen);
    IBaseMenu* raw = m.get();
    owned.push_back(std::move(m));
    if (!root)
        root = raw;
    return raw;
}

HudBridge::MenuBuilder HudBridge::BeginMenu(int slot, const std::string& title, bool freezeWhileOpen)
{
    MenuBuilder b;
    b.AddPage(slot, *this, title, freezeWhileOpen);
    return b;
}

void HudBridge::OpenMenu(CCSPlayerController* player, MenuBuilder&& builder)
{
    if (!player || !builder.root) return;
    const int slot = player->GetSlot();

    if (auto it = m_activeMenus.find(slot); it != m_activeMenus.end())
    {
        m_retiredMenus.push_back(std::move(it->second.owned));
        m_activeMenus.erase(it);
    }

    const uint64_t gen = m_nextMenuGen++;
    IBaseMenu* root = builder.root;

    auto convertToCenterMenu = [](IBaseMenu* src) -> std::unique_ptr<CenterHtmlMenu> {
        auto cm = std::make_unique<CenterHtmlMenu>(src->Title());
        cm->TitleColor = "yellow";
        cm->EnabledColor = "green";
        cm->DisabledColor = "grey";
        cm->CloseColor = "red";
        cm->SetItemsPerPage(4);
        cm->SetPostSelectAction(src->GetPostSelectAction());
        cm->SetExitButton(src->GetExitButton());
        cm->SetTimeout(src->GetTimeout());
        for (const auto& opt : src->Options())
        {
            cm->Options().push_back(opt);
        }
        return cm;
    };

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    const bool canOpenHudMenu =
        (dynamic_cast<HudMenu*>(root) != nullptr) &&
        IsHudEnabledForPlayer(slot) &&
        m_customhud && m_customhud->IsAvailable() && g_pPluginAPI;
    if (dynamic_cast<HudMenu*>(root) != nullptr && !canOpenHudMenu)
    {
        // CustomHUD unavailable or disabled for this player; convert cleanly to CenterHtmlMenu.
        std::unordered_map<IBaseMenu*, CenterHtmlMenu*> remapped;
        std::vector<std::unique_ptr<IBaseMenu>> converted;
        converted.reserve(builder.owned.size());
        for (const auto& orig : builder.owned)
        {
            auto cm = convertToCenterMenu(orig.get());
            remapped[orig.get()] = cm.get();
            converted.push_back(std::move(cm));
        }
        for (auto& ownedMenu : converted)
        {
            for (auto& opt : ownedMenu->Options())
            {
                if (opt.Submenu)
                {
                    if (auto mit = remapped.find(opt.Submenu); mit != remapped.end())
                        opt.Submenu = mit->second;
                }
            }
        }
        if (auto mit = remapped.find(root); mit != remapped.end())
            root = mit->second;
        builder.owned = std::move(converted);
        builder.root = root;
    }
#endif

    root->SetEndHandler([this, slot, gen](CCSPlayerController*, MenuEndReason reason) {
        if (reason == MenuEndReason::Replaced)
            return;
        auto it = m_activeMenus.find(slot);
        if (it != m_activeMenus.end() && it->second.generation == gen)
        {
            m_retiredMenus.push_back(std::move(it->second.owned));
            m_activeMenus.erase(it);
        }
    });

    ActiveSlotMenu active;
    active.generation = gen;
    active.owned = std::move(builder.owned);
    m_activeMenus[slot] = std::move(active);

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (auto* hudMenu = dynamic_cast<HudMenu*>(root))
    {
        if (IsHudEnabledForPlayer(slot) && m_customhud && m_customhud->IsAvailable() && g_pPluginAPI)
        {
            m_customhud->OpenMenu(g_pPluginAPI, CPlayerSlot(slot), hudMenu);
            return;
        }
    }
#endif
    if (auto* centerMenu = dynamic_cast<CenterHtmlMenu*>(root))
    {
        if (g_pSource2ModMenus)
        {
            g_pSource2ModMenus->OpenMenu(player, new ZonesCenterHtmlMenuInstance(player, centerMenu));
        }
    }
}

void HudBridge::ClosePlayerMenu(CCSPlayerController* player)
{
    if (!player) return;
    const int slot = player->GetSlot();
    if (auto it = m_activeMenus.find(slot); it != m_activeMenus.end())
    {
        m_retiredMenus.push_back(std::move(it->second.owned));
        m_activeMenus.erase(it);
    }

    if (g_pSource2ModMenus)
    {
        g_pSource2ModMenus->CloseActiveMenu(player);
    }
}

RuntimeNotifier HudBridge::MakeNotifier()
{
    RuntimeNotifier n;
    n.sendChat = [this](int slot, const std::string& msg) { SendChat(slot, msg); };
    n.showToast = [this](int slot, NotifyStyle st, const std::string& title, const std::string& text, float sec) {
        ShowToast(slot, st, title, text, sec);
    };
    n.broadcastToast = [this](NotifyStyle st, const std::string& title, const std::string& text, float sec) {
        BroadcastToast(st, title, text, sec);
    };
    n.showZoneCard = [this](int slot, const std::string& tag, const std::string& title, const std::string& sub, ColorRGBA col) {
        ShowZoneCard(slot, tag, title, sub, col);
    };
    n.hideZoneCard = [this](int slot) { HideZoneCard(slot); };
    n.showProgress = [this](int slot, const std::string& label, const std::string& val, float prog, ColorRGBA col) {
        ShowProgress(slot, label, val, prog, col);
    };
    n.hideProgress = [this](int slot) { HideProgress(slot); };
    n.showTimer = [this](int slot, const std::string& tag, const std::string& timeStr, const std::string& sub) {
        ShowTimer(slot, tag, timeStr, sub);
    };
    n.hideTimer = [this](int slot) { HideTimer(slot); };
    n.showCountdown = [this](int slot, const std::string& text, float sec) { ShowCountdown(slot, text, sec); };
    n.showStudioPrompt = [this](int slot, const std::string& key, const std::string& text) { ShowPrompt(slot, key, text, -1.0f); };
    n.hideStudioPrompt = [this](int slot) { HidePrompt(slot); };
    n.sendScreenFade = [this](int slot, ColorRGBA col, uint32_t dur, uint32_t hold) {
        SendScreenFade(slot, col, dur, hold);
    };
    n.tr = [this](int slot, const char* key) { return Translate(slot, key); };
    n.trFmt = [this](int slot, const char* key, const std::vector<std::string>& args) {
        return Format(slot, key, args);
    };
    return n;
}

} // namespace s2m_zones
