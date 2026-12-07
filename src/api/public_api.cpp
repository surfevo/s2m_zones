#include "public_api.h"
#include "core/zone_geometry.h"
#include "runtime/zone_engine.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModNatives.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

SOURCE2MOD_GLOBALVARS();

namespace s2m_zones
{

namespace
{

ZonesPublicApi* g_pApiSelf = nullptr;

void CopyStrSafe(char* dst, size_t cap, const std::string& src)
{
    if (!dst || cap == 0) return;
    std::snprintf(dst, cap, "%s", src.c_str());
}

float SafeCurTime()
{
    CGlobalVars* gv = GetGlobalVars();
    return gv ? gv->curtime : 0.0f;
}

cell_t Native_IsPlayerInZone(SourcePawn::IPluginContext* pCtx, const cell_t* pParams)
{
    if (!g_pApiSelf) return 0;
    char* name = nullptr;
    pCtx->LocalToString(pParams[2], &name);
    return g_pApiSelf->IsPlayerInZone(static_cast<int>(pParams[1]), name) ? 1 : 0;
}

cell_t Native_GetPlayerPrimaryZone(SourcePawn::IPluginContext* pCtx, const cell_t* pParams)
{
    if (!g_pApiSelf) return 0;
    char idBuf[128]{};
    char nameBuf[256]{};
    if (!g_pApiSelf->GetPlayerPrimaryZone(static_cast<int>(pParams[1]), idBuf, sizeof(idBuf), nameBuf, sizeof(nameBuf)))
        return 0;

    pCtx->StringToLocalUTF8(pParams[2], static_cast<size_t>(pParams[3]), idBuf, nullptr);
    pCtx->StringToLocalUTF8(pParams[4], static_cast<size_t>(pParams[5]), nameBuf, nullptr);
    return 1;
}

cell_t Native_HasFlag(SourcePawn::IPluginContext*, const cell_t* pParams)
{
    if (!g_pApiSelf) return 0;
    return g_pApiSelf->HasZoneFlag(static_cast<int>(pParams[1]), static_cast<uint32_t>(pParams[2])) ? 1 : 0;
}

cell_t Native_GetPlayerCallout(SourcePawn::IPluginContext* pCtx, const cell_t* pParams)
{
    if (!g_pApiSelf) return 0;
    char buf[256]{};
    if (!g_pApiSelf->GetPlayerCallout(static_cast<int>(pParams[1]), buf, sizeof(buf)))
        return 0;
    pCtx->StringToLocalUTF8(pParams[2], static_cast<size_t>(pParams[3]), buf, nullptr);
    return 1;
}

cell_t Native_GetPlayersInZone(SourcePawn::IPluginContext* pCtx, const cell_t* pParams)
{
    if (!g_pApiSelf) return 0;
    char* name = nullptr;
    pCtx->LocalToString(pParams[1], &name);
    cell_t* addr = nullptr;
    pCtx->LocalToPhysAddr(pParams[2], &addr);
    const int maxSlots = std::clamp(static_cast<int>(pParams[3]), 0, 64);
    if (!addr || maxSlots <= 0) return 0;

    int temp[64]{};
    const int count = g_pApiSelf->GetPlayersInZone(name, temp, maxSlots);
    for (int i = 0; i < count; ++i)
        addr[i] = temp[i];
    return count;
}

cell_t Native_SetZoneEnabled(SourcePawn::IPluginContext* pCtx, const cell_t* pParams)
{
    if (!g_pApiSelf) return 0;
    char* name = nullptr;
    pCtx->LocalToString(pParams[1], &name);
    return g_pApiSelf->SetZoneEnabled(name, pParams[2] != 0) ? 1 : 0;
}

cell_t Native_CreateTransientBox(SourcePawn::IPluginContext* pCtx, const cell_t* pParams)
{
    if (!g_pApiSelf) return 0;
    char* name = nullptr;
    pCtx->LocalToString(pParams[1], &name);
    char idBuf[128]{};
    const bool ok = g_pApiSelf->CreateTransientBoxZone(
        name,
        sp_ctof(pParams[2]), sp_ctof(pParams[3]), sp_ctof(pParams[4]),
        sp_ctof(pParams[5]), sp_ctof(pParams[6]), sp_ctof(pParams[7]),
        sp_ctof(pParams[8]),
        idBuf, sizeof(idBuf));
    if (ok)
    {
        pCtx->StringToLocalUTF8(pParams[9], static_cast<size_t>(pParams[10]), idBuf, nullptr);
    }
    return ok ? 1 : 0;
}

cell_t Native_RemoveTransient(SourcePawn::IPluginContext* pCtx, const cell_t* pParams)
{
    if (!g_pApiSelf) return 0;
    char* id = nullptr;
    pCtx->LocalToString(pParams[1], &id);
    return g_pApiSelf->RemoveTransientZone(id) ? 1 : 0;
}

const sp_nativeinfo_t g_ZonesNatives[] = {
    {"Zones_IsPlayerInZone",       Native_IsPlayerInZone},
    {"Zones_GetPlayerPrimaryZone", Native_GetPlayerPrimaryZone},
    {"Zones_HasFlag",              Native_HasFlag},
    {"Zones_GetPlayerCallout",     Native_GetPlayerCallout},
    {"Zones_GetPlayersInZone",     Native_GetPlayersInZone},
    {"Zones_SetZoneEnabled",       Native_SetZoneEnabled},
    {"Zones_CreateTransientBox",   Native_CreateTransientBox},
    {"Zones_RemoveTransient",      Native_RemoveTransient},
    {nullptr, nullptr}
};

} // namespace

void ZonesPublicApi::Initialize(ZoneStore* store, ZoneEngine* engine)
{
    m_store = store;
    m_engine = engine;
}

void ZonesPublicApi::Load()
{
    g_pApiSelf = this;
    if (g_pSource2ModNatives)
    {
        g_pSource2ModNatives->AddNatives(g_ZonesNatives);
        g_pSource2ModNatives->RegisterLibrary("s2m_zones");
    }
}

void ZonesPublicApi::Unload()
{
    m_listeners.clear();
    if (g_pApiSelf == this) g_pApiSelf = nullptr;
}

ZoneApiCallbacks ZonesPublicApi::MakeCallbacks()
{
    ZoneApiCallbacks cb;
    cb.onEntered = [this](int slot, uint64_t steamId, const std::string& zoneId, const std::string& zoneName) {
        for (auto* l : m_listeners)
            if (l) l->OnPlayerEnteredZone(slot, steamId, zoneId.c_str(), zoneName.c_str());

        if (g_pSource2ModNatives)
        {
            if (auto* fwd = g_pSource2ModNatives->FindScriptForward("Zones_OnPlayerEntered");
                fwd && fwd->GetFunctionCount() > 0)
            {
                fwd->Call<void>(slot, zoneId.c_str(), zoneName.c_str());
            }
        }
    };
    cb.onExited = [this](int slot, uint64_t steamId, const std::string& zoneId, const std::string& zoneName) {
        for (auto* l : m_listeners)
            if (l) l->OnPlayerExitedZone(slot, steamId, zoneId.c_str(), zoneName.c_str());

        if (g_pSource2ModNatives)
        {
            if (auto* fwd = g_pSource2ModNatives->FindScriptForward("Zones_OnPlayerExited");
                fwd && fwd->GetFunctionCount() > 0)
            {
                fwd->Call<void>(slot, zoneId.c_str(), zoneName.c_str());
            }
        }
    };
    cb.onBlocked = [this](int slot, uint64_t steamId, const std::string& zoneId, const std::string& zoneName, const std::string& reason) {
        for (auto* l : m_listeners)
            if (l) l->OnPlayerBlockedByZone(slot, steamId, zoneId.c_str(), zoneName.c_str(), reason.c_str());

        if (g_pSource2ModNatives)
        {
            if (auto* fwd = g_pSource2ModNatives->FindScriptForward("Zones_OnPlayerBlocked");
                fwd && fwd->GetFunctionCount() > 0)
            {
                fwd->Call<void>(slot, zoneId.c_str(), zoneName.c_str(), reason.c_str());
            }
        }
    };
    cb.onCaptured = [this](const std::string& zoneId, const std::string& zoneName, int teamNum) {
        for (auto* l : m_listeners)
            if (l) l->OnZoneCaptured(zoneId.c_str(), zoneName.c_str(), teamNum);

        if (g_pSource2ModNatives)
        {
            if (auto* fwd = g_pSource2ModNatives->FindScriptForward("Zones_OnZoneCaptured");
                fwd && fwd->GetFunctionCount() > 0)
            {
                fwd->Call<void>(zoneId.c_str(), zoneName.c_str(), teamNum);
            }
        }
    };
    cb.onMapLoaded = [this](const std::string& mapName) {
        for (auto* l : m_listeners)
            if (l) l->OnMapZonesLoaded(mapName.c_str());

        if (g_pSource2ModNatives)
        {
            if (auto* fwd = g_pSource2ModNatives->FindScriptForward("Zones_OnMapLoaded");
                fwd && fwd->GetFunctionCount() > 0)
            {
                fwd->Call<void>(mapName.c_str());
            }
        }
    };
    return cb;
}

bool ZonesPublicApi::IsPlayerInZone(int slot, const char* zoneIdOrName) const
{
    if (!m_engine || !zoneIdOrName) return false;
    return m_engine->IsPlayerInZone(slot, zoneIdOrName);
}

bool ZonesPublicApi::GetPlayerPrimaryZone(int slot, char* outId, size_t idLen, char* outName, size_t nameLen) const
{
    if (!m_engine) return false;
    const ZoneDefinition* z = m_engine->GetPrimaryZone(slot);
    if (!z) return false;
    CopyStrSafe(outId, idLen, z->id);
    CopyStrSafe(outName, nameLen, z->name);
    return true;
}

int ZonesPublicApi::GetPlayerZonesCount(int slot) const
{
    if (!m_engine) return 0;
    return static_cast<int>(m_engine->GetPlayerZones(slot).size());
}

bool ZonesPublicApi::GetPlayerZoneAt(int slot, int index, char* outId, size_t idLen, char* outName, size_t nameLen) const
{
    if (!m_engine || index < 0) return false;
    const auto zones = m_engine->GetPlayerZones(slot);
    if (static_cast<size_t>(index) >= zones.size()) return false;
    CopyStrSafe(outId, idLen, zones[static_cast<size_t>(index)]->id);
    CopyStrSafe(outName, nameLen, zones[static_cast<size_t>(index)]->name);
    return true;
}

int ZonesPublicApi::GetPlayersInZone(const char* zoneIdOrName, int* outSlots, int maxSlots) const
{
    if (!m_engine || !zoneIdOrName || !outSlots || maxSlots <= 0) return 0;
    const auto slots = m_engine->GetPlayersInZone(zoneIdOrName);
    const int n = std::min(maxSlots, static_cast<int>(slots.size()));
    for (int i = 0; i < n; ++i)
        outSlots[i] = slots[static_cast<size_t>(i)];
    return n;
}

bool ZonesPublicApi::HasZoneFlag(int slot, uint32_t flagMask) const
{
    if (!m_engine) return false;
    for (int bit = 0; bit < 32; ++bit)
    {
        const uint32_t mask = (1u << bit);
        if ((flagMask & mask) != 0)
        {
            if (!m_engine->HasZoneFlag(slot, static_cast<ZoneFlag>(mask)))
                return false;
        }
    }
    return flagMask != 0;
}

bool ZonesPublicApi::GetPlayerCallout(int slot, char* outBuf, size_t maxLen) const
{
    if (!m_engine) return false;
    const std::string c = m_engine->GetPlayerCallout(slot);
    if (c.empty()) return false;
    CopyStrSafe(outBuf, maxLen, c);
    return true;
}

bool ZonesPublicApi::SetZoneEnabled(const char* zoneIdOrName, bool enabled)
{
    if (!m_engine || !zoneIdOrName) return false;
    return m_engine->SetZoneRuntimeEnabled(zoneIdOrName, enabled);
}

bool ZonesPublicApi::CreateTransientBoxZone(
    const char* name,
    float minX, float minY, float minZ,
    float maxX, float maxY, float maxZ,
    float durationSeconds,
    char* outId,
    size_t idLen)
{
    if (!m_store || !m_engine || !name) return false;
    ZoneDefinition z;
    z.id = m_store->GenerateUniqueId();
    z.name = name;
    z.shape = ZoneShape::Box;
    z.enabled = true;
    ZoneGeometry::ApplyBox(z, Vec3{minX, minY, minZ}, Vec3{maxX, maxY, maxZ});
    const float exp = (durationSeconds > 0.0f) ? (SafeCurTime() + durationSeconds) : 0.0f;
    const std::string id = m_store->AddTransientZone(std::move(z), exp);
    m_engine->RebuildSpatialIndex();
    CopyStrSafe(outId, idLen, id);
    return !id.empty();
}

bool ZonesPublicApi::RemoveTransientZone(const char* zoneId)
{
    if (!m_store || !m_engine || !zoneId) return false;
    const bool ok = m_store->RemoveTransientZone(zoneId);
    if (ok) m_engine->RebuildSpatialIndex();
    return ok;
}

void ZonesPublicApi::RegisterListener(IZonesListener* listener)
{
    if (!listener) return;
    if (std::find(m_listeners.begin(), m_listeners.end(), listener) == m_listeners.end())
        m_listeners.push_back(listener);
}

void ZonesPublicApi::UnregisterListener(IZonesListener* listener)
{
    m_listeners.erase(std::remove(m_listeners.begin(), m_listeners.end(), listener), m_listeners.end());
}

} // namespace s2m_zones
