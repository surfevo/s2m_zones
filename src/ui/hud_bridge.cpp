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

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
HudToastStyle ToHudToastStyle(NotifyStyle st)
{
    switch (st)
    {
        case NotifyStyle::Success: return HudToastStyle::Success;
        case NotifyStyle::Warning: return HudToastStyle::Warning;
        case NotifyStyle::Danger:  return HudToastStyle::Danger;
        default:                   return HudToastStyle::Info;
    }
}

HudColor ToHudColor(ColorRGBA col)
{
    if (col.r > 200 && col.g < 100 && col.b < 100) return HudColor::Red;
    if (col.g > 180 && col.r < 120 && col.b < 140) return HudColor::Green;
    if (col.r > 200 && col.g > 170 && col.b < 100) return HudColor::Gold;
    if (col.b > 180 && col.g > 150 && col.r < 120) return HudColor::Cyan;
    if (col.b > 180 && col.r < 100) return HudColor::Blue;
    if (col.r > 160 && col.b > 160 && col.g < 100) return HudColor::Purple;
    return HudColor::White;
}
#endif

} // namespace

std::string HudBridge::SanitizeHtml(const std::string& s)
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

void HudBridge::Initialize(const PluginConfig* config)
{
    m_config = config;
}

void HudBridge::Load()
{
    LoadTranslations();
    AcquireCustomhud();
}

void HudBridge::Unload()
{
    OnLevelShutdown();
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    m_customhud = nullptr;
    m_customhudPluginId = -1;
#endif
}

void HudBridge::OnAllPluginsLoaded()
{
    AcquireCustomhud();
}

void HudBridge::OnPluginLoad(PluginId, const char*)
{
    AcquireCustomhud();
}

void HudBridge::OnPluginUnload(PluginId id)
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_customhud && id == m_customhudPluginId)
    {
        m_customhud = nullptr;
        m_customhudPluginId = -1;
    }
#else
    (void)id;
#endif
}

void HudBridge::OnLevelShutdown()
{
    if (g_pSource2ModMenus)
    {
        for (const auto& [slot, active] : m_activeMenus)
        {
            (void)active;
            if (auto* p = CBasePlayerController::FromSlot(slot))
                g_pSource2ModMenus->CloseActiveMenu(p);
        }
    }
    m_activeMenus.clear();
    m_retiredMenus.clear();
    m_retiredPrev.clear();
    m_lastTimerPrintAt.clear();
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

void HudBridge::AcquireCustomhud()
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_customhud || !g_pSource2ModAPI)
        return;

    int ret = SOURCE2MOD_IFACE_FAILED;
    PluginId ownerId = -1;
    ICustomhudManager* iface = nullptr;
    GET_SOURCE2MOD_IFACE(iface, ICustomhudManager, CUSTOMHUD_MANAGER_INTERFACE_VERSION, ret, &ownerId);
    if (ret == SOURCE2MOD_IFACE_OK && iface)
    {
        m_customhud = iface;
        m_customhudPluginId = ownerId;
        SOURCE2MOD_LOG("[s2m_zones] CustomhudManager attached (Panorama HudMenu enabled).\n");
    }
#endif
}

bool HudBridge::HasCustomhud() const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (m_config && !m_config->useCustomHud)
        return false;
    return m_customhud != nullptr;
#else
    return false;
#endif
}

bool HudBridge::IsAnyMenuOpen(int slot) const
{
    if (CCSPlayerController* p = CBasePlayerController::FromSlot(slot))
    {
        if (g_pSource2ModMenus &&
            (g_pSource2ModMenus->GetOpenMenu(p) != nullptr ||
             g_pSource2ModMenus->GetActiveMenu(p) != nullptr))
        {
            return true;
        }
    }
    return m_activeMenus.find(slot) != m_activeMenus.end();
}

void HudBridge::LoadTranslations()
{
    if (!g_pSource2ModTranslations || !g_pSource2ModPaths)
        return;

    std::vector<fs::path> candidates;
    if (const char* rootDir = SOURCE2MOD_ROOT_DIR())
        candidates.push_back(fs::path(rootDir) / "translations" / "s2m_zones.phrases.json");
    if (const char* cfgDir = PLUGIN_CONFIG_DIR())
        candidates.push_back(fs::path(cfgDir) / "translations" / "s2m_zones.phrases.json");
    if (const char* plDir = SOURCE2MOD_PLUGINS_DIR())
        candidates.push_back(fs::path(plDir) / "translations" / "s2m_zones.phrases.json");

    for (const auto& p : candidates)
    {
        std::string json;
        if (ReadWholeFile(p, json))
        {
            char err[256]{};
            if (g_pSource2ModTranslations->LoadPhrasesJson(json.c_str(), err, sizeof(err)))
                return;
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
        const CPlayerSlot target = (slot >= 0) ? CPlayerSlot(slot) : SOURCE2MOD_LANG_SERVER;
        g_pSource2ModTranslations->Translate(key, target, buf, sizeof(buf));
        if (buf[0] != '\0')
            return std::string(buf);
    }
    return std::string(key);
}

std::string HudBridge::TranslateOrDefault(int slot, const char* key, const char* fallback) const
{
    if (g_pSource2ModTranslations && key && g_pSource2ModTranslations->PhraseExists(key))
    {
        std::string t = Translate(slot, key);
        if (!t.empty() && t != key)
            return t;
    }
    return fallback ? std::string(fallback) : std::string();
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
        const CPlayerSlot target = (slot >= 0) ? CPlayerSlot(slot) : SOURCE2MOD_LANG_SERVER;
        g_pSource2ModTranslations->FormatPhrase(
            key,
            target,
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
    CCSPlayerController* p = CBasePlayerController::FromSlot(slot);
    if (!p || p->IsBot() || !p->IsConnected()) return;
    const std::string prefix = (m_config && !m_config->chatPrefix.empty()) ? m_config->chatPrefix : "[Zones]";
    const std::string line = "\x04" + prefix + "\x01 " + msg;
    g_pSource2ModClients->PrintToChat(CPlayerSlot(slot), line.c_str());
}

void HudBridge::BroadcastChat(const std::string& msg) const
{
    if (!g_pSource2ModClients || msg.empty()) return;
    CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
    const int maxClients = gv ? gv->maxClients : 64;
    for (int slot = 0; slot < maxClients; ++slot)
        SendChat(slot, msg);
}

void HudBridge::ShowToast(int slot, NotifyStyle style, const std::string& title, const std::string& text, float sec) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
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
    CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
    const int maxClients = gv ? gv->maxClients : 64;
    for (int slot = 0; slot < maxClients; ++slot)
    {
        if (auto* p = CBasePlayerController::FromSlot(slot); p && !p->IsBot() && p->IsConnected())
            ShowToast(slot, style, title, text, sec);
    }
}

void HudBridge::ShowZoneCard(int slot, const std::string& tag, const std::string& title, const std::string& sub, ColorRGBA col) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
    {
        m_customhud->ShowCard(CPlayerSlot(slot), tag.c_str(), title.c_str(), sub.c_str(), ToHudColor(col));
        return;
    }
#endif
    // No duplicate chat here — ZoneEngine::OnPlayerEnteredZone already emits chat.zone_enter
    (void)slot;
    (void)tag;
    (void)title;
    (void)sub;
    (void)col;
}

void HudBridge::HideZoneCard(int slot) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
    {
        m_customhud->HideCard(CPlayerSlot(slot));
        return;
    }
#endif
    (void)slot;
}

void HudBridge::ShowProgress(int slot, const std::string& label, const std::string& value, float progress, ColorRGBA col) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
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
    if (HasCustomhud())
    {
        m_customhud->HideProgress(CPlayerSlot(slot));
        return;
    }
#endif
    (void)slot;
}

void HudBridge::ShowTimer(int slot, const std::string& tag, const std::string& timeStr, const std::string& sub) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
    {
        CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
        const double now = gv ? static_cast<double>(gv->curtime) : 0.0;
        auto& lastAt = m_lastTimerPrintAt[slot];
        if (now <= 0.0 || (now - lastAt) >= 0.1 || now < lastAt)
        {
            lastAt = now;
            m_customhud->ShowTimer(CPlayerSlot(slot), tag.c_str(), timeStr.c_str(), sub.c_str(), HudColor::Cyan);
        }
        return;
    }
#endif
    if (g_pSource2ModClients)
    {
        CGlobalVars* gv = g_pSource2ModAPI ? g_pSource2ModAPI->GetGlobalVars() : nullptr;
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
    if (HasCustomhud())
    {
        m_customhud->HideTimer(CPlayerSlot(slot));
        return;
    }
#endif
    (void)slot;
}

void HudBridge::ShowCountdown(int slot, const std::string& text, float sec) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
    {
        m_customhud->ShowCountdown(CPlayerSlot(slot), text.c_str(), std::max(0.5f, sec), HudColor::Yellow);
        return;
    }
#endif
    if (g_pSource2ModClients)
        g_pSource2ModClients->PrintToCenterAlert(CPlayerSlot(slot), text.c_str());
    (void)sec;
}

void HudBridge::ShowPrompt(int slot, const std::string& key, const std::string& text, float progress) const
{
    if (IsAnyMenuOpen(slot))
        return;

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
    {
        m_customhud->ShowPrompt(CPlayerSlot(slot), key.c_str(), text.c_str(), progress);
        return;
    }
#endif
    if (g_pSource2ModClients)
    {
        const std::string safePrompt = SanitizeHtml("[" + key + "] " + text);
        g_pSource2ModClients->PrintToCenterHtml(CPlayerSlot(slot), safePrompt.c_str(), 2, false);
    }
    (void)progress;
}

void HudBridge::HidePrompt(int slot) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
    {
        m_customhud->HidePrompt(CPlayerSlot(slot));
        return;
    }
#endif
    if (g_pSource2ModClients && !IsAnyMenuOpen(slot))
        g_pSource2ModClients->PrintToCenterHtml(CPlayerSlot(slot), "", 1, false);
}

void HudBridge::HideAllHud(int slot) const
{
    HideZoneCard(slot);
    HideProgress(slot);
    HideTimer(slot);
    HidePrompt(slot);
}

void HudBridge::SendScreenFade(int slot, ColorRGBA col, uint32_t durationMs, uint32_t holdMs) const
{
    if (!g_pSource2ModNetworkMessages) return;
    CCSPlayerController* p = CBasePlayerController::FromSlot(slot);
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

void HudBridge::SendScreenShake(int slot, float amplitude, float frequency, float duration) const
{
    if (!g_pSource2ModNetworkMessages) return;
    CCSPlayerController* p = CBasePlayerController::FromSlot(slot);
    if (!p || p->IsBot() || !p->IsConnected()) return;

    void* msg = g_pSource2ModNetworkMessages->AllocateNetMessageByID(static_cast<int>(EBaseUserMessages::UM_Shake));
    if (!msg) return;

    g_pSource2ModNetworkMessages->SetInt32(msg, "command", 0); // SHAKE_START
    g_pSource2ModNetworkMessages->SetFloat(msg, "amplitude", std::clamp(amplitude, 0.5f, 25.0f));
    g_pSource2ModNetworkMessages->SetFloat(msg, "frequency", std::clamp(frequency, 0.5f, 40.0f));
    g_pSource2ModNetworkMessages->SetFloat(msg, "duration", std::clamp(duration, 0.1f, 10.0f));

    g_pSource2ModNetworkMessages->SendMessage(msg, static_cast<int>(EBaseUserMessages::UM_Shake), CPlayerSlot(slot));
    g_pSource2ModNetworkMessages->DeallocateNetMessage(msg);
}

void HudBridge::PrepareCenterHtmlMenu(CenterHtmlMenu* menu) const
{
    if (!menu) return;
    menu->SetTitle(SanitizeHtml(menu->Title()));
    for (auto& opt : menu->Options())
    {
        opt.Text = SanitizeHtml(opt.Text);
        if (opt.TextEvaluator)
        {
            auto origEval = std::move(opt.TextEvaluator);
            opt.TextEvaluator = [origEval = std::move(origEval)](CCSPlayerController* p) {
                return SanitizeHtml(origEval(p));
            };
        }
    }
}

std::unique_ptr<IBaseMenu> HudBridge::CreateMenuInstance(int slot, const std::string& title) const
{
#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
    if (HasCustomhud())
    {
        auto menu = std::make_unique<HudMenu>(NormalizeMenuLine(title));
        menu->CaptureInput = false;      // Keep movement & 3D aiming free while editing zones
        menu->CaptureWhenDead = true;    // Mouse cursor when dead (binds inactive)
        menu->DimBackground = false;     // Keep 3D zone beams clearly visible
        menu->Grid = false;
        menu->Position = HudMenuPosition::Left;
        menu->PrevText = TranslateOrDefault(slot, "menu.prev", "Back");
        menu->NextText = TranslateOrDefault(slot, "menu.next", "Next");
        menu->CloseText = TranslateOrDefault(slot, "menu.close", "Close");
        menu->SetItemsPerPage(6);
        menu->SetPostSelectAction(PostSelectAction::Nothing);
        menu->SetExitButton(true);
        menu->SetTimeout(0);
        return menu;
    }
#endif
    (void)slot;
    auto menu = std::make_unique<CenterHtmlMenu>(NormalizeMenuLine(title));
    menu->TitleColor = "yellow";
    menu->EnabledColor = "green";
    menu->DisabledColor = "grey";
    menu->PrevPageColor = "yellow";
    menu->NextPageColor = "yellow";
    menu->CloseColor = "red";
    menu->SetItemsPerPage(5);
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

void HudBridge::RetireMenuIfGeneration(int slot, uint64_t gen)
{
    auto it = m_activeMenus.find(slot);
    if (it != m_activeMenus.end() && it->second.generation == gen)
    {
        m_retiredMenus.push_back(std::move(it->second.owned));
        m_activeMenus.erase(it);
    }
}

uint64_t HudBridge::GetActiveMenuGeneration(int slot) const
{
    auto it = m_activeMenus.find(slot);
    return it != m_activeMenus.end() ? it->second.generation : 0;
}

void HudBridge::OpenMenu(CCSPlayerController* player, MenuBuilder&& builder)
{
    if (!player || player->IsBot() || !player->IsConnected() || !builder.root) return;
    const int slot = player->GetSlot();

    if (auto it = m_activeMenus.find(slot); it != m_activeMenus.end())
    {
        m_retiredMenus.push_back(std::move(it->second.owned));
        m_activeMenus.erase(it);
    }

    const uint64_t gen = m_nextMenuGen++;
    IBaseMenu* root = builder.root;
    bool isCenter = false;

    for (auto& ownedMenu : builder.owned)
    {
        if (auto* centerMenu = dynamic_cast<CenterHtmlMenu*>(ownedMenu.get()))
        {
            isCenter = true;
            PrepareCenterHtmlMenu(centerMenu);
        }
        else if (ownedMenu)
        {
            ownedMenu->SetTitle(NormalizeMenuLine(ownedMenu->Title()));
            for (auto& opt : ownedMenu->Options())
                opt.Text = NormalizeMenuLine(opt.Text);
        }
    }

    auto customOnEnd = std::move(builder.onEnd);
    auto endHandler = [this, slot, gen, customOnEnd](CCSPlayerController* p, MenuEndReason reason) {
        auto it = m_activeMenus.find(slot);
        // Only fire end cleanup if THIS generation is still the active s2m_zones menu.
        // If we opened another s2m_zones menu ourselves, generation already changed!
        // If another plugin replaced our menu, Exit was pressed, or player disconnected,
        // generation still matches -> properly retire & clear highlight!
        if (it != m_activeMenus.end() && it->second.generation == gen)
        {
            if (customOnEnd)
                customOnEnd(p, reason);
            RetireMenuIfGeneration(slot, gen);
        }
    };
    root->SetEndHandler(endHandler);

    ActiveSlotMenu active;
    active.generation = gen;
    active.owned = std::move(builder.owned);
    active.isCenterHtml = isCenter;
    m_activeMenus[slot] = std::move(active);

    auto openNow = [this, slot, gen, root, endHandler](CCSPlayerController* p) {
        auto it = m_activeMenus.find(slot);
        if (it == m_activeMenus.end() || it->second.generation != gen)
            return;

        if (!p || p->IsBot() || !p->IsConnected())
        {
            RetireMenuIfGeneration(slot, gen);
            return;
        }

#if defined(S2M_ZONES_HAS_CUSTOMHUD) && S2M_ZONES_HAS_CUSTOMHUD
        if (auto* hudMenu = dynamic_cast<HudMenu*>(root))
        {
            if (HasCustomhud() && g_pPluginAPI)
            {
                m_customhud->OpenMenu(g_pPluginAPI, CPlayerSlot(slot), hudMenu);
                return;
            }

            // CustomhudManager unloaded between build & NextFrame -> seamlessly convert to CenterHtmlMenu!
            if (g_pSource2ModMenus)
            {
                std::unordered_map<IBaseMenu*, CenterHtmlMenu*> remap;
                std::vector<std::unique_ptr<IBaseMenu>> converted;
                converted.reserve(it->second.owned.size());

                for (const auto& srcPtr : it->second.owned)
                {
                    auto dst = std::make_unique<CenterHtmlMenu>(srcPtr->Title());
                    dst->TitleColor = "yellow";
                    dst->EnabledColor = "green";
                    dst->DisabledColor = "grey";
                    dst->PrevPageColor = "yellow";
                    dst->NextPageColor = "yellow";
                    dst->CloseColor = "red";
                    dst->SetItemsPerPage(5);
                    dst->SetPostSelectAction(srcPtr->GetPostSelectAction());
                    dst->SetExitButton(srcPtr->GetExitButton());
                    dst->SetTimeout(srcPtr->GetTimeout());
                    dst->Options() = srcPtr->Options();
                    PrepareCenterHtmlMenu(dst.get());
                    remap[srcPtr.get()] = dst.get();
                    converted.push_back(std::move(dst));
                }

                for (auto& dstPtr : converted)
                {
                    for (auto& opt : dstPtr->Options())
                    {
                        if (opt.Submenu)
                        {
                            auto mapIt = remap.find(opt.Submenu);
                            opt.Submenu = (mapIt != remap.end()) ? mapIt->second : nullptr;
                        }
                    }
                }

                if (auto rootIt = remap.find(root); rootIt != remap.end() && rootIt->second)
                {
                    CenterHtmlMenu* convertedRoot = rootIt->second;
                    convertedRoot->SetEndHandler(endHandler);
                    m_retiredMenus.push_back(std::move(it->second.owned));
                    it->second.owned = std::move(converted);
                    it->second.isCenterHtml = true;
                    g_pSource2ModMenus->OpenCenterHtmlMenu(p, convertedRoot);
                    return;
                }
            }
            RetireMenuIfGeneration(slot, gen);
            return;
        }
#endif
        if (auto* centerMenu = dynamic_cast<CenterHtmlMenu*>(root))
        {
            if (g_pSource2ModMenus)
            {
                g_pSource2ModMenus->OpenCenterHtmlMenu(p, centerMenu);
                return;
            }
        }
        RetireMenuIfGeneration(slot, gen);
    };

    // Defer menu open to NextFrame to avoid re-entrant destruction/key-conflict inside OnOptionSelected
    if (g_pSource2ModScheduler)
    {
        CHandle<CCSPlayerController> hPlayer = player->GetHandle();
        g_pSource2ModScheduler->NextFrame([this, slot, gen, openNow, hPlayer]() {
            CCSPlayerController* p = hPlayer.Get();
            if (!p)
            {
                RetireMenuIfGeneration(slot, gen);
                return;
            }
            openNow(p);
        });
    }
    else
    {
        openNow(player);
    }
}

void HudBridge::RefreshActiveMenuInPlace(
    int slot,
    IBaseMenu* targetPage,
    std::function<void(IBaseMenu*)> rebuilder)
{
    if (!targetPage || !rebuilder) return;
    const uint64_t gen = GetActiveMenuGeneration(slot);
    if (gen == 0) return;

    auto doRebuild = [this, slot, gen, targetPage, rebuilder = std::move(rebuilder)]() {
        auto it = m_activeMenus.find(slot);
        if (it == m_activeMenus.end() || it->second.generation != gen)
            return;

        // Verify targetPage is still owned by this active generation
        bool owned = false;
        for (const auto& up : it->second.owned)
        {
            if (up.get() == targetPage) { owned = true; break; }
        }
        if (!owned) return;

        targetPage->ClearOptions();
        rebuilder(targetPage);

        if (auto* centerMenu = dynamic_cast<CenterHtmlMenu*>(targetPage))
        {
            PrepareCenterHtmlMenu(centerMenu);
        }
        else
        {
            for (auto& opt : targetPage->Options())
                opt.Text = NormalizeMenuLine(opt.Text);
        }

        // Force immediate redraw without resetting page!
        if (CCSPlayerController* p = CBasePlayerController::FromSlot(slot); p && g_pSource2ModMenus)
        {
            if (IMenuInstance* inst = g_pSource2ModMenus->GetActiveMenu(p))
            {
                inst->Display();
            }
        }
    };

    if (g_pSource2ModScheduler)
    {
        g_pSource2ModScheduler->NextFrame(std::move(doRebuild));
    }
    else
    {
        doRebuild();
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
        g_pSource2ModMenus->CloseActiveMenu(player);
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
    n.sendScreenShake = [this](int slot, float amp, float freq, float dur) {
        SendScreenShake(slot, amp, freq, dur);
    };
    n.tr = [this](int slot, const char* key) { return Translate(slot, key); };
    n.trFmt = [this](int slot, const char* key, const std::vector<std::string>& args) {
        return Format(slot, key, args);
    };
    return n;
}

} // namespace s2m_zones
