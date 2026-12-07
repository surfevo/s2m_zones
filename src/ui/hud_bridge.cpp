#include "hud_bridge.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModClients.h>
#include <source2mod/ISource2ModNetworkMessages.h>
#include <source2mod/ISource2ModPaths.h>
#include <source2mod/ISource2ModTranslations.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/enums/EBaseUserMessages.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{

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

std::string NormalizeMenuLine(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
    {
        if (c == '\n') out += " - ";
        else if (c != '\r') out.push_back(c);
    }
    return out;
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

} // namespace

void HudBridge::Initialize(const PluginConfig* config)
{
    m_config = config;
}

void HudBridge::Load()
{
    LoadTranslations();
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
}

void HudBridge::OnClientDisconnected(int slot)
{
    if (auto it = m_activeMenus.find(slot); it != m_activeMenus.end())
    {
        m_retiredMenus.push_back(std::move(it->second.owned));
        m_activeMenus.erase(it);
    }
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
    (void)slot;
}

void HudBridge::ShowProgress(int slot, const std::string& label, const std::string& value, float progress, ColorRGBA col) const
{
    (void)slot;
    (void)label;
    (void)value;
    (void)progress;
    (void)col;
}

void HudBridge::HideProgress(int slot) const
{
    (void)slot;
}

void HudBridge::ShowTimer(int slot, const std::string& tag, const std::string& timeStr, const std::string& sub) const
{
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
    (void)slot;
}

void HudBridge::ShowCountdown(int slot, const std::string& text, float sec) const
{
    if (g_pSource2ModClients)
        g_pSource2ModClients->PrintToCenterAlert(CPlayerSlot(slot), text.c_str());
    (void)sec;
}

void HudBridge::ShowPrompt(int slot, const std::string& key, const std::string& text, float progress) const
{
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
        g_pSource2ModClients->PrintToCenterHtml(CPlayerSlot(slot), safePrompt.c_str(), 2, false);
    }
    (void)progress;
}

void HudBridge::HidePrompt(int slot) const
{
    (void)slot;
}

void HudBridge::HideAllHud(int slot) const
{
    (void)slot;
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

std::unique_ptr<CenterHtmlMenu> HudBridge::CreateMenuInstance(int slot, const std::string& title) const
{
    (void)slot;
    auto menu = std::make_unique<CenterHtmlMenu>(NormalizeMenuLine(title));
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

IBaseMenu* HudBridge::MenuBuilder::AddPage(int slot, const HudBridge& bridge, const std::string& title)
{
    auto m = bridge.CreateMenuInstance(slot, title);
    IBaseMenu* raw = m.get();
    owned.push_back(std::move(m));
    if (!root)
        root = raw;
    return raw;
}

HudBridge::MenuBuilder HudBridge::BeginMenu(int slot, const std::string& title)
{
    MenuBuilder b;
    b.AddPage(slot, *this, title);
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

    for (auto& ownedMenu : builder.owned)
    {
        if (auto* centerMenu = dynamic_cast<CenterHtmlMenu*>(ownedMenu.get()))
        {
            centerMenu->SetTitle(NormalizeMenuLine(centerMenu->Title()));
            for (auto& opt : centerMenu->Options())
            {
                opt.Text = NormalizeMenuLine(opt.Text);
            }
        }
    }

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

    if (auto* centerMenu = dynamic_cast<CenterHtmlMenu*>(root))
    {
        if (g_pSource2ModMenus)
        {
            g_pSource2ModMenus->OpenCenterHtmlMenu(player, centerMenu);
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
