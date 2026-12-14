#include "zone_store.h"
#include "core/json_codec.h"
#include "core/zone_geometry.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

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

bool ZoneStore::ReadTextFile(const std::string& path, std::string& out)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    out = ss.str();
    return true;
}

bool ZoneStore::WriteTextFile(const std::string& path, const std::string& content)
{
    std::error_code ec;
    const fs::path dst(path);
    fs::create_directories(dst.parent_path(), ec);

    // Atomic write: write to temporary file first, flush, then replace target
    const fs::path tmpPath = dst.string() + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) return false;
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs.good())
        {
            ofs.close();
            fs::remove(tmpPath, ec);
            return false;
        }
    }

    fs::rename(tmpPath, dst, ec);
    if (ec)
    {
        // Windows rename fails if destination already exists on older FS implementations; fallback copy + remove
        ec.clear();
        fs::copy_file(tmpPath, dst, fs::copy_options::overwrite_existing, ec);
        std::error_code rmEc;
        fs::remove(tmpPath, rmEc);
        return !ec;
    }
    return true;
}

std::string ZoneStore::SanitizeFilename(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw)
    {
        if (std::isalnum(c) || c == '_' || c == '-')
            out.push_back(static_cast<char>(std::tolower(c)));
        else if (c == ' ')
            out.push_back('_');
    }
    return out.empty() ? "unnamed" : out;
}

std::string ZoneStore::GenerateUniqueId() const
{
    static std::atomic<uint64_t> counter{1};
    const uint64_t ticks = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const uint64_t seq = counter.fetch_add(1, std::memory_order_relaxed);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%08x", static_cast<unsigned>((ticks ^ (seq * 2654435761ULL)) & 0xFFFFFFFFULL));
    return std::string(buf);
}

bool ZoneStore::Initialize(const std::string& configRootDir)
{
    m_rootDir = configRootDir;
    std::error_code ec;
    fs::create_directories(m_rootDir, ec);
    fs::create_directories(fs::path(m_rootDir) / "maps", ec);
    fs::create_directories(fs::path(m_rootDir) / "presets", ec);
    fs::create_directories(fs::path(m_rootDir) / "backups", ec);
    fs::create_directories(fs::path(m_rootDir) / "drafts", ec);

    LoadConfig();
    LoadPresets();
    return !ec;
}

bool ZoneStore::LoadConfig()
{
    const std::string path = (fs::path(m_rootDir) / "config.json").string();
    std::string raw;
    if (!ReadTextFile(path, raw))
        return false;

    JsonValue val;
    if (!MiniJson::Parse(raw, val))
        return false;

    m_config = JsonCodec::DeserializeConfig(val, m_config);
    return true;
}

bool ZoneStore::SaveConfig()
{
    const std::string path = (fs::path(m_rootDir) / "config.json").string();
    return WriteTextFile(path, MiniJson::Serialize(JsonCodec::SerializeConfig(m_config), true));
}

std::string ZoneStore::MapFilePath(const std::string& mapName, const std::string& profile) const
{
    const std::string cleanMap = SanitizeFilename(mapName);
    const std::string cleanProf = SanitizeFilename(profile);
    const std::string fname = (cleanProf.empty() || cleanProf == "default")
        ? (cleanMap + ".json")
        : (cleanMap + "__" + cleanProf + ".json");
    return (fs::path(m_rootDir) / "maps" / fname).string();
}

std::string ZoneStore::DraftAutoSavePath() const
{
    return (fs::path(m_rootDir) / "drafts" / (SanitizeFilename(m_currentMap) + "_draft.json")).string();
}

bool ZoneStore::LoadMap(const std::string& mapName, const std::string& profile)
{
    m_currentMap = mapName;
    m_activeProfile = profile.empty() ? "default" : profile;
    m_isDraftMode = false;
    m_lastLoadCorrupted = false;
    m_undoStack.clear();
    m_redoStack.clear();
    m_transientZones.clear();

    m_liveDoc = ZoneMapDocument{};
    m_liveDoc.mapName = m_currentMap;
    m_liveDoc.profile = m_activeProfile;

    if (m_currentMap.empty())
    {
        NotifyDocumentChanged();
        return false;
    }

    const std::string path = MapFilePath(m_currentMap, m_activeProfile);
    std::string raw;
    if (ReadTextFile(path, raw))
    {
        JsonValue val;
        if (MiniJson::Parse(raw, val))
        {
            m_liveDoc = JsonCodec::DeserializeDocument(val);
            m_liveDoc.mapName = m_currentMap;
            m_liveDoc.profile = m_activeProfile;
            for (auto& z : m_liveDoc.zones)
            {
                if (z.id.empty()) z.id = GenerateUniqueId();
                ZoneGeometry::SyncEnvelope(z);
            }
        }
        else
        {
            // Preserve corrupted map JSON instead of silently wiping it on next Save()
            m_lastLoadCorrupted = true;
            const auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            const std::string corruptBackup =
                (fs::path(m_rootDir) / "backups" / (SanitizeFilename(m_currentMap) + "_corrupt_" + std::to_string(nowSec) + ".json")).string();
            WriteTextFile(corruptBackup, raw);
        }
    }

    NotifyDocumentChanged();
    return !m_lastLoadCorrupted;
}

void ZoneStore::PruneOldBackups() const
{
    const auto files = ListBackups(); // sorted newest first
    if (files.size() <= MaxBackupsPerMap) return;
    const fs::path bDir = fs::path(m_rootDir) / "backups";
    std::error_code ec;
    for (size_t i = MaxBackupsPerMap; i < files.size(); ++i)
    {
        fs::remove(bDir / files[i], ec);
    }
}

bool ZoneStore::Save(bool createBackup)
{
    if (m_currentMap.empty())
        return false;

    if (m_isDraftMode)
        return SaveDraftAutoSave();

    const std::string path = MapFilePath(m_currentMap, m_activeProfile);
    if (createBackup && fs::exists(path))
    {
        std::string existing;
        if (ReadTextFile(path, existing))
        {
            const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            const std::string bName = SanitizeFilename(m_currentMap) + "_" + std::to_string(nowMs) + ".json";
            WriteTextFile((fs::path(m_rootDir) / "backups" / bName).string(), existing);
            PruneOldBackups();
        }
    }

    const bool ok = WriteTextFile(path, MiniJson::Serialize(JsonCodec::SerializeDocument(m_liveDoc), true));
    if (ok) m_lastLoadCorrupted = false;
    NotifyDocumentChanged();
    return ok;
}

std::vector<const ZoneDefinition*> ZoneStore::GetAllLiveZones() const
{
    std::vector<const ZoneDefinition*> out;
    out.reserve(m_liveDoc.zones.size() + m_transientZones.size());
    for (const auto& z : m_liveDoc.zones)
        out.push_back(&z);
    for (const auto& z : m_transientZones)
        out.push_back(&z);
    return out;
}

void ZoneStore::BeginDraft()
{
    if (m_isDraftMode) return;
    m_draftDoc = m_liveDoc;
    m_isDraftMode = true;
}

bool ZoneStore::PublishDraft(const std::string& actor, uint64_t steamId)
{
    if (!m_isDraftMode) return false;
    PushUndo(actor, steamId, "PublishDraft", m_currentMap);
    m_liveDoc = m_draftDoc;
    m_isDraftMode = false;
    std::error_code ec;
    fs::remove(DraftAutoSavePath(), ec);
    return Save(true);
}

bool ZoneStore::DiscardDraft()
{
    if (!m_isDraftMode) return false;
    m_isDraftMode = false;
    m_draftDoc = ZoneMapDocument{};
    std::error_code ec;
    fs::remove(DraftAutoSavePath(), ec);
    return true;
}

bool ZoneStore::SaveDraftAutoSave()
{
    if (!m_isDraftMode) return false;
    return WriteTextFile(DraftAutoSavePath(), MiniJson::Serialize(JsonCodec::SerializeDocument(m_draftDoc), true));
}

bool ZoneStore::RestoreDraftAutoSave(const std::string& actor, uint64_t steamId)
{
    std::string raw;
    if (!ReadTextFile(DraftAutoSavePath(), raw)) return false;
    JsonValue val;
    if (!MiniJson::Parse(raw, val)) return false;
    PushUndo(actor, steamId, "RestoreDraft", m_currentMap);
    m_draftDoc = JsonCodec::DeserializeDocument(val);
    m_isDraftMode = true;
    return true;
}

bool ZoneStore::HasDraftAutoSave() const
{
    std::error_code ec;
    return fs::exists(DraftAutoSavePath(), ec);
}

void ZoneStore::PushUndo(const std::string& actor, uint64_t steamId, const std::string& action, const std::string& target)
{
    if (m_undoStack.size() >= MaxUndoEntries)
        m_undoStack.erase(m_undoStack.begin());

    m_undoStack.push_back(UndoEntry{actor, steamId, action, target, EditableDocument()});
    m_redoStack.clear();
}

bool ZoneStore::Undo()
{
    if (m_undoStack.empty()) return false;
    UndoEntry prev = std::move(m_undoStack.back());
    m_undoStack.pop_back();

    m_redoStack.push_back(UndoEntry{prev.actor, prev.steamId, prev.action, prev.target, EditableDocument()});
    EditableDocumentMut() = std::move(prev.snapshot);
    Save(false);
    return true;
}

bool ZoneStore::Redo()
{
    if (m_redoStack.empty()) return false;
    UndoEntry next = std::move(m_redoStack.back());
    m_redoStack.pop_back();

    m_undoStack.push_back(UndoEntry{next.actor, next.steamId, next.action, next.target, EditableDocument()});
    EditableDocumentMut() = std::move(next.snapshot);
    Save(false);
    return true;
}

TrashZoneEntry ZoneStore::PushTrashZone(const ZoneDefinition& zone, const std::string& actor)
{
    TrashZoneEntry entry;
    entry.trashId = m_nextTrashId++;
    entry.deletedBy = actor;
    entry.summary = zone.name + " (" + zone.id + ")";
    entry.zone = zone;
    m_trash.insert(m_trash.begin(), entry);
    if (m_trash.size() > 30)
        m_trash.resize(30);
    return entry;
}

bool ZoneStore::RestoreFromTrash(int trashId, const std::string& actor, uint64_t steamId, TrashZoneEntry* outRestored)
{
    if (m_trash.empty()) return false;
    auto it = m_trash.begin();
    if (trashId > 0)
    {
        it = std::find_if(m_trash.begin(), m_trash.end(), [trashId](const TrashZoneEntry& e) {
            return e.trashId == trashId;
        });
        if (it == m_trash.end()) return false;
    }

    TrashZoneEntry chosen = *it;
    m_trash.erase(it);

    PushUndo(actor, steamId, "RestoreTrash", chosen.zone.name);
    EditableDocumentMut().zones.push_back(chosen.zone);
    Save(false);
    if (outRestored) *outRestored = std::move(chosen);
    return true;
}

int ZoneStore::ClearTrash()
{
    const int n = static_cast<int>(m_trash.size());
    m_trash.clear();
    return n;
}

std::vector<std::string> ZoneStore::ListBackups() const
{
    std::vector<std::string> files;
    const fs::path bDir = fs::path(m_rootDir) / "backups";
    const std::string prefix = SanitizeFilename(m_currentMap) + "_";
    std::error_code ec;
    if (!fs::exists(bDir, ec)) return files;

    for (const auto& entry : fs::directory_iterator(bDir, ec))
    {
        if (!entry.is_regular_file()) continue;
        const std::string name = entry.path().filename().string();
        if (name.rfind(prefix, 0) == 0 && entry.path().extension() == ".json")
            files.push_back(name);
    }
    std::sort(files.rbegin(), files.rend());
    return files;
}

bool ZoneStore::RollbackToBackup(const std::string& filename)
{
    const fs::path full = fs::path(m_rootDir) / "backups" / fs::path(filename).filename();
    std::string raw;
    if (!ReadTextFile(full.string(), raw)) return false;
    JsonValue val;
    if (!MiniJson::Parse(raw, val)) return false;

    PushUndo("System", 0, "Rollback", filename);
    m_liveDoc = JsonCodec::DeserializeDocument(val);
    m_liveDoc.mapName = m_currentMap;
    m_liveDoc.profile = m_activeProfile;
    m_isDraftMode = false;
    return Save(false);
}

std::vector<std::string> ZoneStore::ListProfilesForCurrentMap() const
{
    std::vector<std::string> profs{"default"};
    const fs::path mDir = fs::path(m_rootDir) / "maps";
    const std::string prefix = SanitizeFilename(m_currentMap) + "__";
    std::error_code ec;
    if (!fs::exists(mDir, ec)) return profs;

    for (const auto& entry : fs::directory_iterator(mDir, ec))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
        const std::string stem = entry.path().stem().string();
        if (stem.rfind(prefix, 0) == 0 && stem.size() > prefix.size())
            profs.push_back(stem.substr(prefix.size()));
    }
    std::sort(profs.begin() + 1, profs.end());
    return profs;
}

void ZoneStore::LoadPresets()
{
    m_presets.clear();
    m_presetTemplates.clear();
    const fs::path pDir = fs::path(m_rootDir) / "presets";
    std::error_code ec;
    if (!fs::exists(pDir, ec)) return;

    for (const auto& entry : fs::directory_iterator(pDir, ec))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
        std::string raw;
        if (!ReadTextFile(entry.path().string(), raw)) continue;
        JsonValue val;
        if (!MiniJson::Parse(raw, val) || !val.IsObject()) continue;

        ZonePreset preset = JsonCodec::DeserializePreset(val);
        if (preset.id.empty()) preset.id = entry.path().stem().string();
        if (preset.displayName.empty()) preset.displayName = preset.id;

        if (const JsonValue* tpl = val.Find("template"); tpl && tpl->IsObject())
            m_presetTemplates[preset.id] = *tpl;
        m_presets.push_back(std::move(preset));
    }

    std::sort(m_presets.begin(), m_presets.end(), [](const ZonePreset& a, const ZonePreset& b) {
        return a.displayName < b.displayName;
    });
}

bool ZoneStore::SaveZoneAsPreset(const ZoneDefinition& zone, const std::string& displayName)
{
    const std::string id = SanitizeFilename(displayName);
    ZonePreset p;
    p.id = id;
    p.displayName = displayName;
    p.description = "Custom saved zone preset";
    p.templateZone = zone;

    const std::string path = (fs::path(m_rootDir) / "presets" / (id + ".json")).string();
    const bool ok = WriteTextFile(path, MiniJson::Serialize(JsonCodec::SerializePreset(p), true));
    if (ok) LoadPresets();
    return ok;
}

bool ZoneStore::ApplyPresetToZone(const std::string& presetId, ZoneDefinition& zone) const
{
    auto it = m_presetTemplates.find(presetId);
    if (it == m_presetTemplates.end()) return false;
    JsonCodec::ApplyPresetJsonToZone(it->second, zone);
    return true;
}

ZoneDefinition* ZoneStore::FindZone(const std::string& idOrName, bool includeDraft)
{
    return const_cast<ZoneDefinition*>(static_cast<const ZoneStore*>(this)->FindZone(idOrName, includeDraft));
}

const ZoneDefinition* ZoneStore::FindZone(const std::string& idOrName, bool includeDraft) const
{
    const auto& doc = (includeDraft && m_isDraftMode) ? m_draftDoc : m_liveDoc;
    for (const auto& z : doc.zones)
    {
        if (z.id == idOrName) return &z;
    }
    for (const auto& z : doc.zones)
    {
        if (EqualsICaseStr(z.name, idOrName)) return &z;
    }
    for (const auto& z : m_transientZones)
    {
        if (z.id == idOrName || EqualsICaseStr(z.name, idOrName)) return &z;
    }
    return nullptr;
}

std::string ZoneStore::NextFreeZoneName(const std::string& prefix) const
{
    const auto& doc = EditableDocument();
    for (int i = 1; i < 10000; ++i)
    {
        const std::string cand = prefix + "_" + std::to_string(i);
        bool used = false;
        for (const auto& z : doc.zones)
        {
            if (EqualsICaseStr(z.name, cand)) { used = true; break; }
        }
        if (!used) return cand;
    }
    return prefix + "_" + GenerateUniqueId();
}

std::string ZoneStore::AddTransientZone(ZoneDefinition zone, float expiresAt)
{
    if (zone.id.empty()) zone.id = "tmp_" + GenerateUniqueId();
    zone.isTransient = true;
    zone.transientExpiresAt = expiresAt;
    ZoneGeometry::SyncEnvelope(zone);
    std::string id = zone.id;
    m_transientZones.push_back(std::move(zone));
    NotifyDocumentChanged();
    return id;
}

bool ZoneStore::RemoveTransientZone(const std::string& zoneId)
{
    auto it = std::remove_if(m_transientZones.begin(), m_transientZones.end(), [&](const ZoneDefinition& z) {
        return z.id == zoneId;
    });
    if (it == m_transientZones.end()) return false;
    m_transientZones.erase(it, m_transientZones.end());
    NotifyDocumentChanged();
    return true;
}

bool ZoneStore::PruneExpiredTransientZones(float now)
{
    const size_t before = m_transientZones.size();
    m_transientZones.erase(
        std::remove_if(m_transientZones.begin(), m_transientZones.end(), [now](const ZoneDefinition& z) {
            return z.transientExpiresAt > 0.0f && now >= z.transientExpiresAt;
        }),
        m_transientZones.end());
    if (m_transientZones.size() != before)
    {
        NotifyDocumentChanged();
        return true;
    }
    return false;
}

} // namespace s2m_zones
