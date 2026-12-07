#pragma once

#include "mini_json.h"
#include "zone_models.h"

#include <string_view>

namespace s2m_zones
{

class JsonCodec
{
public:
    static JsonValue SerializeConfig(const PluginConfig& cfg);
    static PluginConfig DeserializeConfig(const JsonValue& obj, const PluginConfig& defaults = {});

    static JsonValue SerializeZone(const ZoneDefinition& z);
    static ZoneDefinition DeserializeZone(const JsonValue& obj, const ZoneDefinition& defaults = {});

    static JsonValue SerializePreset(const ZonePreset& p);
    static ZonePreset DeserializePreset(const JsonValue& obj);
    static void ApplyPresetJsonToZone(const JsonValue& templateObj, ZoneDefinition& zone);

    static JsonValue SerializeDocument(const ZoneMapDocument& doc);
    static ZoneMapDocument DeserializeDocument(const JsonValue& obj);
};

} // namespace s2m_zones
