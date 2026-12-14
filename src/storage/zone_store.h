#pragma once

#include "core/mini_json.h"
#include "core/zone_models.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace s2m_zones
{

struct UndoEntry
{
    std::string actor;
    uint64_t steamId = 0;
    std::string action;
    std::string target;
    ZoneMapDocument snapshot;
};

struct TrashZoneEntry
{
    int trashId = 0;
    std::string deletedBy;
    std::string summary;
    ZoneDefinition zone;
};

class ZoneStore
{
public:
    static constexpr size_t MaxUndoEntries = 50;
    static constexpr size_t MaxBackupsPerMap = 25;

    bool Initialize(const std::string& configRootDir);

    bool LoadConfig();
    bool SaveConfig();
    const PluginConfig& Config() const { return m_config; }
    PluginConfig& ConfigMut() { return m_config; }

    bool LoadMap(const std::string& mapName, const std::string& profile = "default");
    bool Save(bool createBackup = true);

    const std::string& CurrentMap() const { return m_currentMap; }
    const std::string& ActiveProfile() const { return m_activeProfile; }

    const ZoneMapDocument& LiveDocument() const { return m_liveDoc; }
    ZoneMapDocument& LiveDocumentMut() { return m_liveDoc; }

    const ZoneMapDocument& EditableDocument() const { return m_isDraftMode ? m_draftDoc : m_liveDoc; }
    ZoneMapDocument& EditableDocumentMut() { return m_isDraftMode ? m_draftDoc : m_liveDoc; }

    std::vector<const ZoneDefinition*> GetAllLiveZones() const;
    bool HasAnyLiveZones() const { return !m_liveDoc.zones.empty() || !m_transientZones.empty(); }
    bool WasLastLoadCorrupted() const { return m_lastLoadCorrupted; }

    // Draft workflow
    bool IsDraftMode() const { return m_isDraftMode; }
    void BeginDraft();
    bool PublishDraft(const std::string& actor, uint64_t steamId);
    bool DiscardDraft();
    bool SaveDraftAutoSave();
    bool RestoreDraftAutoSave(const std::string& actor, uint64_t steamId);
    bool HasDraftAutoSave() const;

    // Undo / Redo
    void PushUndo(const std::string& actor, uint64_t steamId, const std::string& action, const std::string& target);
    bool Undo();
    bool Redo();

    // Trash
    TrashZoneEntry PushTrashZone(const ZoneDefinition& zone, const std::string& actor);
    const std::vector<TrashZoneEntry>& ListTrash() const { return m_trash; }
    bool RestoreFromTrash(int trashId, const std::string& actor, uint64_t steamId, TrashZoneEntry* outRestored = nullptr);
    int ClearTrash();

    // Backups & Profiles
    std::vector<std::string> ListBackups() const;
    bool RollbackToBackup(const std::string& filename);
    std::vector<std::string> ListProfilesForCurrentMap() const;

    // Presets
    void LoadPresets();
    const std::vector<ZonePreset>& Presets() const { return m_presets; }
    bool SaveZoneAsPreset(const ZoneDefinition& zone, const std::string& displayName);
    bool ApplyPresetToZone(const std::string& presetId, ZoneDefinition& zone) const;

    // Lookup & Naming
    ZoneDefinition* FindZone(const std::string& idOrName, bool includeDraft = false);
    const ZoneDefinition* FindZone(const std::string& idOrName, bool includeDraft = false) const;
    std::string NextFreeZoneName(const std::string& prefix = "Zone") const;
    std::string GenerateUniqueId() const;

    // Transient runtime zones
    std::string AddTransientZone(ZoneDefinition zone, float expiresAt);
    bool RemoveTransientZone(const std::string& zoneId);
    bool PruneExpiredTransientZones(float now);

    void SetOnDocumentChanged(std::function<void()> cb) { m_onDocChanged = std::move(cb); }
    void NotifyDocumentChanged() { if (m_onDocChanged) m_onDocChanged(); }

private:
    std::string MapFilePath(const std::string& mapName, const std::string& profile) const;
    std::string DraftAutoSavePath() const;
    static std::string SanitizeFilename(const std::string& raw);
    static bool ReadTextFile(const std::string& path, std::string& out);
    static bool WriteTextFile(const std::string& path, const std::string& content);

    void PruneOldBackups() const;

    std::string m_rootDir;
    PluginConfig m_config;
    std::string m_currentMap;
    std::string m_activeProfile = "default";
    bool m_lastLoadCorrupted = false;

    ZoneMapDocument m_liveDoc;
    ZoneMapDocument m_draftDoc;
    bool m_isDraftMode = false;

    std::vector<UndoEntry> m_undoStack;
    std::vector<UndoEntry> m_redoStack;
    std::vector<TrashZoneEntry> m_trash;
    int m_nextTrashId = 1;

    std::vector<ZonePreset> m_presets;
    std::unordered_map<std::string, JsonValue> m_presetTemplates;
    std::vector<ZoneDefinition> m_transientZones;

    std::function<void()> m_onDocChanged;
};

} // namespace s2m_zones
