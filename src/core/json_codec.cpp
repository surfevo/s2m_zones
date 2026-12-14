#include "json_codec.h"
#include "zone_geometry.h"

#include <algorithm>
#include <cctype>

namespace s2m_zones
{

namespace
{

bool EqualsICase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

JsonValue Vec3ToJson(Vec3 v)
{
    JsonValue arr = JsonValue::MakeArray();
    arr.Push(v.x);
    arr.Push(v.y);
    arr.Push(v.z);
    return arr;
}

Vec3 JsonToVec3(const JsonValue* v, Vec3 def = {})
{
    if (!v || !v->IsArray() || v->AsArray().size() < 3) return def;
    const auto& a = v->AsArray();
    return {a[0].AsFloat(def.x), a[1].AsFloat(def.y), a[2].AsFloat(def.z)};
}

JsonValue AnglesToJson(Angles3 a)
{
    JsonValue arr = JsonValue::MakeArray();
    arr.Push(a.pitch);
    arr.Push(a.yaw);
    arr.Push(a.roll);
    return arr;
}

Angles3 JsonToAngles(const JsonValue* v, Angles3 def = {})
{
    if (!v || !v->IsArray() || v->AsArray().size() < 3) return def;
    const auto& a = v->AsArray();
    return {a[0].AsFloat(def.pitch), a[1].AsFloat(def.yaw), a[2].AsFloat(def.roll)};
}

JsonValue StringVecToJson(const std::vector<std::string>& vec)
{
    JsonValue arr = JsonValue::MakeArray();
    for (const auto& s : vec) arr.Push(s);
    return arr;
}

void JsonToStringVec(const JsonValue* v, std::vector<std::string>& out)
{
    if (!v || !v->IsArray()) return;
    out.clear();
    for (const auto& elem : v->AsArray())
    {
        if (elem.IsString())
            out.push_back(elem.AsString());
    }
}

const char* ShapeToString(ZoneShape s)
{
    switch (s)
    {
        case ZoneShape::Cylinder: return "Cylinder";
        case ZoneShape::Sphere: return "Sphere";
        case ZoneShape::Polygon: return "Polygon";
        default: return "Box";
    }
}

ZoneShape ParseShape(std::string_view s, ZoneShape def = ZoneShape::Box)
{
    if (EqualsICase(s, "Cylinder")) return ZoneShape::Cylinder;
    if (EqualsICase(s, "Sphere")) return ZoneShape::Sphere;
    if (EqualsICase(s, "Polygon")) return ZoneShape::Polygon;
    if (EqualsICase(s, "Box")) return ZoneShape::Box;
    return def;
}

const char* TeamToString(ZoneTeam t)
{
    switch (t)
    {
        case ZoneTeam::T: return "T";
        case ZoneTeam::CT: return "CT";
        default: return "All";
    }
}

ZoneTeam ParseTeam(std::string_view s, ZoneTeam def = ZoneTeam::All)
{
    if (EqualsICase(s, "T")) return ZoneTeam::T;
    if (EqualsICase(s, "CT")) return ZoneTeam::CT;
    if (EqualsICase(s, "All") || EqualsICase(s, "Herkes")) return ZoneTeam::All;
    return def;
}

const char* BorderStyleToString(ZoneBorderStyle b)
{
    switch (b)
    {
        case ZoneBorderStyle::FloorOnly: return "FloorOnly";
        case ZoneBorderStyle::CornerPosts: return "CornerPosts";
        case ZoneBorderStyle::Pulse: return "Pulse";
        case ZoneBorderStyle::Rainbow: return "Rainbow";
        default: return "Wireframe";
    }
}

ZoneBorderStyle ParseBorderStyle(std::string_view s, ZoneBorderStyle def = ZoneBorderStyle::Wireframe)
{
    if (EqualsICase(s, "FloorOnly")) return ZoneBorderStyle::FloorOnly;
    if (EqualsICase(s, "CornerPosts")) return ZoneBorderStyle::CornerPosts;
    if (EqualsICase(s, "Pulse")) return ZoneBorderStyle::Pulse;
    if (EqualsICase(s, "Rainbow")) return ZoneBorderStyle::Rainbow;
    if (EqualsICase(s, "Wireframe")) return ZoneBorderStyle::Wireframe;
    return def;
}

const char* ForceFieldToString(ZoneForceFieldKind f)
{
    switch (f)
    {
        case ZoneForceFieldKind::Wind: return "Wind";
        case ZoneForceFieldKind::Conveyor: return "Conveyor";
        case ZoneForceFieldKind::Vortex: return "Vortex";
        case ZoneForceFieldKind::Repulsor: return "Repulsor";
        default: return "None";
    }
}

ZoneForceFieldKind ParseForceField(std::string_view s, ZoneForceFieldKind def = ZoneForceFieldKind::None)
{
    if (EqualsICase(s, "Wind")) return ZoneForceFieldKind::Wind;
    if (EqualsICase(s, "Conveyor")) return ZoneForceFieldKind::Conveyor;
    if (EqualsICase(s, "Vortex")) return ZoneForceFieldKind::Vortex;
    if (EqualsICase(s, "Repulsor")) return ZoneForceFieldKind::Repulsor;
    if (EqualsICase(s, "None")) return ZoneForceFieldKind::None;
    return def;
}

const char* RaceRoleToString(ZoneRaceRole r)
{
    switch (r)
    {
        case ZoneRaceRole::Start: return "Start";
        case ZoneRaceRole::Checkpoint: return "Checkpoint";
        case ZoneRaceRole::Finish: return "Finish";
        default: return "None";
    }
}

ZoneRaceRole ParseRaceRole(std::string_view s, ZoneRaceRole def = ZoneRaceRole::None)
{
    if (EqualsICase(s, "Start")) return ZoneRaceRole::Start;
    if (EqualsICase(s, "Checkpoint")) return ZoneRaceRole::Checkpoint;
    if (EqualsICase(s, "Finish")) return ZoneRaceRole::Finish;
    if (EqualsICase(s, "None")) return ZoneRaceRole::None;
    return def;
}

const char* AntiCampToString(AntiCampAction a)
{
    switch (a)
    {
        case AntiCampAction::Damage: return "Damage";
        case AntiCampAction::Slay: return "Slay";
        case AntiCampAction::Push: return "Push";
        default: return "Warn";
    }
}

AntiCampAction ParseAntiCamp(std::string_view s, AntiCampAction def = AntiCampAction::Warn)
{
    if (EqualsICase(s, "Damage")) return AntiCampAction::Damage;
    if (EqualsICase(s, "Slay")) return AntiCampAction::Slay;
    if (EqualsICase(s, "Push")) return AntiCampAction::Push;
    if (EqualsICase(s, "Warn")) return AntiCampAction::Warn;
    return def;
}

const char* VoiceModeToString(ZoneVoiceMode v)
{
    switch (v)
    {
        case ZoneVoiceMode::MuteAll: return "MuteAll";
        case ZoneVoiceMode::ZoneOnly: return "ZoneOnly";
        default: return "None";
    }
}

ZoneVoiceMode ParseVoiceMode(std::string_view s, ZoneVoiceMode def = ZoneVoiceMode::None)
{
    if (EqualsICase(s, "MuteAll")) return ZoneVoiceMode::MuteAll;
    if (EqualsICase(s, "ZoneOnly")) return ZoneVoiceMode::ZoneOnly;
    if (EqualsICase(s, "None")) return ZoneVoiceMode::None;
    return def;
}

const char* OneWayToString(OneWayMode m)
{
    switch (m)
    {
        case OneWayMode::AllowExitOnly: return "AllowExitOnly";
        case OneWayMode::AllowEnterOnly: return "AllowEnterOnly";
        default: return "None";
    }
}

OneWayMode ParseOneWay(std::string_view s, OneWayMode def = OneWayMode::None)
{
    if (EqualsICase(s, "AllowExitOnly")) return OneWayMode::AllowExitOnly;
    if (EqualsICase(s, "AllowEnterOnly")) return OneWayMode::AllowEnterOnly;
    if (EqualsICase(s, "None")) return OneWayMode::None;
    return def;
}

const char* LinkTriggerToString(ZoneLinkTrigger t)
{
    switch (t)
    {
        case ZoneLinkTrigger::OnExit: return "OnExit";
        case ZoneLinkTrigger::OnCaptureT: return "OnCaptureT";
        case ZoneLinkTrigger::OnCaptureCT: return "OnCaptureCT";
        default: return "OnEnter";
    }
}

ZoneLinkTrigger ParseLinkTrigger(std::string_view s)
{
    if (EqualsICase(s, "OnExit")) return ZoneLinkTrigger::OnExit;
    if (EqualsICase(s, "OnCaptureT")) return ZoneLinkTrigger::OnCaptureT;
    if (EqualsICase(s, "OnCaptureCT")) return ZoneLinkTrigger::OnCaptureCT;
    return ZoneLinkTrigger::OnEnter;
}

const char* LinkActionToString(ZoneLinkAction a)
{
    switch (a)
    {
        case ZoneLinkAction::Enable: return "Enable";
        case ZoneLinkAction::Disable: return "Disable";
        case ZoneLinkAction::TimedEnable: return "TimedEnable";
        case ZoneLinkAction::TimedDisable: return "TimedDisable";
        case ZoneLinkAction::SetColor: return "SetColor";
        case ZoneLinkAction::ToggleBlockEntry: return "ToggleBlockEntry";
        default: return "Toggle";
    }
}

ZoneLinkAction ParseLinkAction(std::string_view s)
{
    if (EqualsICase(s, "Enable")) return ZoneLinkAction::Enable;
    if (EqualsICase(s, "Disable")) return ZoneLinkAction::Disable;
    if (EqualsICase(s, "TimedEnable")) return ZoneLinkAction::TimedEnable;
    if (EqualsICase(s, "TimedDisable")) return ZoneLinkAction::TimedDisable;
    if (EqualsICase(s, "SetColor")) return ZoneLinkAction::SetColor;
    if (EqualsICase(s, "ToggleBlockEntry")) return ZoneLinkAction::ToggleBlockEntry;
    return ZoneLinkAction::Toggle;
}

JsonValue SerializeConditionGroup(const ConditionGroup& g)
{
    JsonValue obj = JsonValue::MakeObject();
    obj.Set("match_mode", g.matchMode == ConditionMatchMode::All ? "All" : "Any");
    JsonValue rules = JsonValue::MakeArray();
    for (const auto& r : g.rules)
    {
        JsonValue ro = JsonValue::MakeObject();
        if (r.anyTeamAliveAtMost) ro.Set("any_team_alive_at_most", *r.anyTeamAliveAtMost);
        if (r.totalAliveAtMost) ro.Set("total_alive_at_most", *r.totalAliveAtMost);
        if (r.roundElapsedAtLeastSeconds) ro.Set("round_elapsed_at_least_seconds", *r.roundElapsedAtLeastSeconds);
        if (r.roundElapsedBelowSeconds) ro.Set("round_elapsed_below_seconds", *r.roundElapsedBelowSeconds);
        if (r.serverPlayersAtLeast) ro.Set("server_players_at_least", *r.serverPlayersAtLeast);
        if (r.serverPlayersBelow) ro.Set("server_players_below", *r.serverPlayersBelow);
        if (r.bombPlanted) ro.Set("bomb_planted", *r.bombPlanted);
        if (r.warmupOnly) ro.Set("warmup_only", *r.warmupOnly);
        if (r.scoreDiffAtLeast) ro.Set("score_diff_at_least", *r.scoreDiffAtLeast);
        if (!r.requirePhase.empty()) ro.Set("require_phase", r.requirePhase);
        rules.Push(std::move(ro));
    }
    obj.Set("rules", std::move(rules));
    return obj;
}

std::optional<ConditionGroup> DeserializeConditionGroup(const JsonValue* v)
{
    if (!v || !v->IsObject()) return std::nullopt;
    ConditionGroup g;
    const std::string mode = v->GetString("match_mode", "Any");
    g.matchMode = EqualsICase(mode, "All") ? ConditionMatchMode::All : ConditionMatchMode::Any;
    if (const JsonValue* rArr = v->Find("rules"); rArr && rArr->IsArray())
    {
        for (const auto& ro : rArr->AsArray())
        {
            if (!ro.IsObject()) continue;
            ConditionRule r;
            if (auto* x = ro.Find("any_team_alive_at_most"); x && x->IsNumber()) r.anyTeamAliveAtMost = x->AsInt();
            if (auto* x = ro.Find("total_alive_at_most"); x && x->IsNumber()) r.totalAliveAtMost = x->AsInt();
            if (auto* x = ro.Find("round_elapsed_at_least_seconds"); x && x->IsNumber()) r.roundElapsedAtLeastSeconds = x->AsFloat();
            if (auto* x = ro.Find("round_elapsed_below_seconds"); x && x->IsNumber()) r.roundElapsedBelowSeconds = x->AsFloat();
            if (auto* x = ro.Find("server_players_at_least"); x && x->IsNumber()) r.serverPlayersAtLeast = x->AsInt();
            if (auto* x = ro.Find("server_players_below"); x && x->IsNumber()) r.serverPlayersBelow = x->AsInt();
            if (auto* x = ro.Find("bomb_planted"); x && x->IsBool()) r.bombPlanted = x->AsBool();
            if (auto* x = ro.Find("warmup_only"); x && x->IsBool()) r.warmupOnly = x->AsBool();
            if (auto* x = ro.Find("score_diff_at_least"); x && x->IsNumber()) r.scoreDiffAtLeast = x->AsInt();
            r.requirePhase = ro.GetString("require_phase", "");
            g.rules.push_back(std::move(r));
        }
    }
    return g;
}

void ApplyZoneFieldsFromJson(const JsonValue& obj, ZoneDefinition& z, bool isTemplateOverlay)
{
    if (!isTemplateOverlay)
    {
        z.id = obj.GetString("id", z.id);
        z.name = obj.GetString("name", z.name);
        if (auto* v = obj.Find("shape"); v && v->IsString()) z.shape = ParseShape(v->AsString(), z.shape);
        z.mins = JsonToVec3(obj.Find("mins"), z.mins);
        z.maxs = JsonToVec3(obj.Find("maxs"), z.maxs);
        z.center = JsonToVec3(obj.Find("center"), z.center);
        z.radius = obj.GetFloat("radius", z.radius);
        z.height = obj.GetFloat("height", z.height);
        if (const JsonValue* poly = obj.Find("polygon_points"); poly && poly->IsArray())
        {
            z.polygonPoints.clear();
            for (const auto& pt : poly->AsArray())
                z.polygonPoints.push_back(JsonToVec3(&pt));
        }
        z.priority = obj.GetInt("priority", z.priority);
        z.isExclusion = obj.GetBool("is_exclusion", z.isExclusion);
        z.enabled = obj.GetBool("enabled", z.enabled);
        z.locked = obj.GetBool("locked", z.locked);
        z.calloutName = obj.GetString("callout_name", z.calloutName);
    }

    if (obj.Find("tags")) JsonToStringVec(obj.Find("tags"), z.tags);
    z.colorHex = obj.GetString("color_hex", z.colorHex);
    z.showBorder = obj.GetBool("show_border", z.showBorder);
    if (auto* v = obj.Find("border_style"); v && v->IsString()) z.borderStyle = ParseBorderStyle(v->AsString(), z.borderStyle);
    z.proximityVisibleDistance = obj.GetFloat("proximity_visible_distance", z.proximityVisibleDistance);
    z.messages = obj.GetBool("messages", z.messages);
    z.screenFadeColorHex = obj.GetString("screen_fade_color_hex", z.screenFadeColorHex);
    z.screenFadeAlpha = static_cast<uint8_t>(std::clamp(obj.GetInt("screen_fade_alpha", z.screenFadeAlpha), 0, 255));
    z.screenShakeAmplitude = obj.GetFloat("screen_shake_amplitude", z.screenShakeAmplitude);
    z.ambientSoundEvent = obj.GetString("ambient_sound_event", z.ambientSoundEvent);

    if (auto* v = obj.Find("team"); v && v->IsString()) z.team = ParseTeam(v->AsString(), z.team);
    JsonToStringVec(obj.Find("allowed_permissions"), z.allowedPermissions);
    JsonToStringVec(obj.Find("bypass_permissions"), z.bypassPermissions);
    if (auto cg = DeserializeConditionGroup(obj.Find("active_when_condition"))) z.activeWhenCondition = std::move(cg);
    if (auto cg = DeserializeConditionGroup(obj.Find("disable_when_condition"))) z.disableWhenCondition = std::move(cg);
    if (auto cg = DeserializeConditionGroup(obj.Find("disable_block_when_condition"))) z.disableBlockWhenCondition = std::move(cg);

    z.godMode = obj.GetBool("god_mode", z.godMode);
    z.noDamageOut = obj.GetBool("no_damage_out", z.noDamageOut);
    z.noDamageIn = obj.GetBool("no_damage_in", z.noDamageIn);
    z.noDamageDealt = obj.GetBool("no_damage_dealt", z.noDamageDealt);
    z.noFallDamage = obj.GetBool("no_fall_damage", z.noFallDamage);
    z.damageMultiplier = obj.GetFloat("damage_multiplier", z.damageMultiplier);
    z.headshotOnly = obj.GetBool("headshot_only", z.headshotOnly);
    z.knifeBypassProtection = obj.GetBool("knife_bypass_protection", z.knifeBypassProtection);
    JsonToStringVec(obj.Find("weapon_damage_exceptions"), z.weaponDamageExceptions);
    z.lifeStealPercent = obj.GetFloat("life_steal_percent", z.lifeStealPercent);
    z.reflectDamagePercent = obj.GetFloat("reflect_damage_percent", z.reflectDamagePercent);

    z.heal = obj.GetBool("heal", z.heal);
    z.healPerSecond = obj.GetFloat("heal_per_second", z.healPerSecond);
    z.healMax = obj.GetInt("heal_max", z.healMax);
    z.armor = obj.GetBool("armor", z.armor);
    z.armorPerSecond = obj.GetFloat("armor_per_second", z.armorPerSecond);
    z.armorMax = obj.GetInt("armor_max", z.armorMax);
    z.hazardDamagePerSecond = obj.GetFloat("hazard_damage_per_second", z.hazardDamagePerSecond);
    z.hazardSlayAfterSeconds = obj.GetFloat("hazard_slay_after_seconds", z.hazardSlayAfterSeconds);

    z.gravity = obj.GetBool("gravity", z.gravity);
    z.gravityScale = obj.GetFloat("gravity_scale", z.gravityScale);
    z.speedScale = obj.GetFloat("speed_scale", z.speedScale);
    z.noBlock = obj.GetBool("no_block", z.noBlock);
    z.jumpPad = obj.GetBool("jump_pad", z.jumpPad);
    z.jumpPadVelocity = JsonToVec3(obj.Find("jump_pad_velocity"), z.jumpPadVelocity);
    if (auto* v = obj.Find("force_field_kind"); v && v->IsString()) z.forceFieldKind = ParseForceField(v->AsString(), z.forceFieldKind);
    z.forceFieldDirection = JsonToVec3(obj.Find("force_field_direction"), z.forceFieldDirection);
    z.forceFieldStrength = obj.GetFloat("force_field_strength", z.forceFieldStrength);

    z.teleportEnabled = obj.GetBool("teleport_enabled", z.teleportEnabled);
    z.teleportTarget = JsonToVec3(obj.Find("teleport_target"), z.teleportTarget);
    z.teleportAngles = JsonToAngles(obj.Find("teleport_angles"), z.teleportAngles);
    z.preserveVelocity = obj.GetBool("preserve_velocity", z.preserveVelocity);
    z.autoRespawnOnDeath = obj.GetBool("auto_respawn_on_death", z.autoRespawnOnDeath);
    z.autoRespawnDelaySeconds = obj.GetFloat("auto_respawn_delay_seconds", z.autoRespawnDelaySeconds);
    z.respawnTargetZoneId = obj.GetString("respawn_target_zone_id", z.respawnTargetZoneId);

    z.noBuy = obj.GetBool("no_buy", z.noBuy);
    z.noGrenades = obj.GetBool("no_grenades", z.noGrenades);
    z.noShoot = obj.GetBool("no_shoot", z.noShoot);
    z.noDrop = obj.GetBool("no_drop", z.noDrop);
    z.knifeOnly = obj.GetBool("knife_only", z.knifeOnly);
    z.noPlant = obj.GetBool("no_plant", z.noPlant);
    z.stripWeaponsOnEnter = obj.GetBool("strip_weapons_on_enter", z.stripWeaponsOnEnter);
    JsonToStringVec(obj.Find("weapon_whitelist"), z.weaponWhitelist);
    JsonToStringVec(obj.Find("weapon_blacklist"), z.weaponBlacklist);
    z.infiniteAmmo = obj.GetBool("infinite_ammo", z.infiniteAmmo);
    z.projectileBlocker = obj.GetBool("projectile_blocker", z.projectileBlocker);
    z.antiFlash = obj.GetBool("anti_flash", z.antiFlash);
    z.entityCleaner = obj.GetBool("entity_cleaner", z.entityCleaner);

    z.blockEntry = obj.GetBool("block_entry", z.blockEntry);
    z.blockBelowPlayers = obj.GetInt("block_below_players", z.blockBelowPlayers);
    z.antiRushSeconds = obj.GetFloat("anti_rush_seconds", z.antiRushSeconds);
    if (auto* v = obj.Find("one_way_mode"); v && v->IsString()) z.oneWayMode = ParseOneWay(v->AsString(), z.oneWayMode);
    z.maxPlayers = obj.GetInt("max_players", z.maxPlayers);
    z.queueEnabled = obj.GetBool("queue_enabled", z.queueEnabled);
    z.queueDestinationZoneId = obj.GetString("queue_destination_zone_id", z.queueDestinationZoneId);
    z.antiCampSeconds = obj.GetFloat("anti_camp_seconds", z.antiCampSeconds);
    if (auto* v = obj.Find("anti_camp_action"); v && v->IsString()) z.antiCampAction = ParseAntiCamp(v->AsString(), z.antiCampAction);
    z.triggerCooldownSeconds = obj.GetFloat("trigger_cooldown_seconds", z.triggerCooldownSeconds);
    z.maxTriggersPerRound = obj.GetInt("max_triggers_per_round", z.maxTriggersPerRound);
    z.requireWeaponClass = obj.GetString("require_weapon_class", z.requireWeaponClass);
    z.requireHealthBelow = obj.GetInt("require_health_below", z.requireHealthBelow);
    z.fallReset = obj.GetBool("fall_reset", z.fallReset);

    z.captureEnabled = obj.GetBool("capture_enabled", z.captureEnabled);
    z.captureSeconds = obj.GetFloat("capture_seconds", z.captureSeconds);
    z.captureRewardIntervalSeconds = obj.GetFloat("capture_reward_interval_seconds", z.captureRewardIntervalSeconds);
    z.captureMoneyPerTick = obj.GetInt("capture_money_per_tick", z.captureMoneyPerTick);
    z.captureBonusHeal = obj.GetInt("capture_bonus_heal", z.captureBonusHeal);
    z.yieldEnabled = obj.GetBool("yield_enabled", z.yieldEnabled);
    z.yieldIntervalSeconds = obj.GetFloat("yield_interval_seconds", z.yieldIntervalSeconds);
    z.yieldMoney = obj.GetInt("yield_money", z.yieldMoney);

    z.stealthEnabled = obj.GetBool("stealth_enabled", z.stealthEnabled);
    z.stealthAlpha = static_cast<uint8_t>(std::clamp(obj.GetInt("stealth_alpha", z.stealthAlpha), 0, 255));
    z.trueStealth = obj.GetBool("true_stealth", z.trueStealth);
    z.glowEnabled = obj.GetBool("glow_enabled", z.glowEnabled);
    z.glowColorHex = obj.GetString("glow_color_hex", z.glowColorHex);
    z.playerScale = obj.GetFloat("player_scale", z.playerScale);
    if (auto* v = obj.Find("voice_mode"); v && v->IsString()) z.voiceMode = ParseVoiceMode(v->AsString(), z.voiceMode);

    z.raceCourseId = obj.GetString("race_course_id", z.raceCourseId);
    if (auto* v = obj.Find("race_role"); v && v->IsString()) z.raceRole = ParseRaceRole(v->AsString(), z.raceRole);
    z.checkpointOrder = obj.GetInt("checkpoint_order", z.checkpointOrder);

    z.shrinkEnabled = obj.GetBool("shrink_enabled", z.shrinkEnabled);
    z.shrinkTargetCenter = JsonToVec3(obj.Find("shrink_target_center"), z.shrinkTargetCenter);
    z.shrinkMinRadius = obj.GetFloat("shrink_min_radius", z.shrinkMinRadius);
    z.shrinkSpeedPerSecond = obj.GetFloat("shrink_speed_per_second", z.shrinkSpeedPerSecond);
    z.moveTargetOffset = JsonToVec3(obj.Find("move_target_offset"), z.moveTargetOffset);
    z.moveSpeed = obj.GetFloat("move_speed", z.moveSpeed);
    z.scheduleIntervalSeconds = obj.GetFloat("schedule_interval_seconds", z.scheduleIntervalSeconds);
    z.scheduleActiveDurationSeconds = obj.GetFloat("schedule_active_duration_seconds", z.scheduleActiveDurationSeconds);

    JsonToStringVec(obj.Find("on_enter_commands"), z.onEnterCommands);
    JsonToStringVec(obj.Find("on_exit_commands"), z.onExitCommands);
    JsonToStringVec(obj.Find("on_stay_commands"), z.onStayCommands);
    z.onEnterSound = obj.GetString("on_enter_sound", z.onEnterSound);
    z.onExitSound = obj.GetString("on_exit_sound", z.onExitSound);
    z.emitterParticle = obj.GetString("emitter_particle", z.emitterParticle);
    z.iceFloor = obj.GetBool("ice_floor", z.iceFloor);
    z.autoBhop = obj.GetBool("auto_bhop", z.autoBhop);
    z.preSpeedCap = obj.GetFloat("pre_speed_cap", z.preSpeedCap);
    z.ctfEnabled = obj.GetBool("ctf_enabled", z.ctfEnabled);
    if (auto* v = obj.Find("ctf_flag_team"); v && v->IsString()) z.ctfFlagTeam = ParseTeam(v->AsString(), z.ctfFlagTeam);
    z.radarHidden = obj.GetBool("radar_hidden", z.radarHidden);
    z.mapLayer = obj.GetString("map_layer", z.mapLayer);
    z.activeFromUtc = obj.GetString("active_from_utc", z.activeFromUtc);
    z.activeUntilUtc = obj.GetString("active_until_utc", z.activeUntilUtc);

    z.loadoutEnabled = obj.GetBool("loadout_enabled", z.loadoutEnabled);
    JsonToStringVec(obj.Find("loadout_weapons"), z.loadoutWeapons);
    z.loadoutHealth = obj.GetInt("loadout_health", z.loadoutHealth);
    z.loadoutArmor = obj.GetInt("loadout_armor", z.loadoutArmor);
    z.loadoutHelmet = obj.GetBool("loadout_helmet", z.loadoutHelmet);
    z.restoreLoadoutOnExit = obj.GetBool("restore_loadout_on_exit", z.restoreLoadoutOnExit);

    if (const JsonValue* links = obj.Find("links"); links && links->IsArray())
    {
        z.links.clear();
        for (const auto& lo : links->AsArray())
        {
            if (!lo.IsObject()) continue;
            ZoneLink lk;
            lk.trigger = ParseLinkTrigger(lo.GetString("trigger", "OnEnter"));
            lk.action = ParseLinkAction(lo.GetString("action", "Toggle"));
            lk.targetZoneId = lo.GetString("target_zone_id", "");
            lk.durationSeconds = lo.GetFloat("duration_seconds", 5.0f);
            lk.colorHex = lo.GetString("color_hex", "");
            z.links.push_back(std::move(lk));
        }
    }
}

} // namespace

JsonValue JsonCodec::SerializeConfig(const PluginConfig& cfg)
{
    JsonValue obj = JsonValue::MakeObject();
    obj.Set("chat_prefix", cfg.chatPrefix);
    obj.Set("default_grid_size", cfg.defaultGridSize);
    obj.Set("default_height", cfg.defaultHeight);
    obj.Set("beam_width", cfg.beamWidth);
    obj.Set("beam_lod_distance", cfg.beamLodDistance);
    obj.Set("max_beam_budget", cfg.maxBeamBudget);
    obj.Set("chat_enter_exit_messages", cfg.chatEnterExitMessages);
    obj.Set("use_custom_hud", cfg.useCustomHud);
    obj.Set("floor_snap_default", cfg.floorSnapDefault);
    obj.Set("require_permission", cfg.requirePermission);
    obj.Set("permissions", StringVecToJson(cfg.permissions));
    obj.Set("bypass_permission", cfg.bypassPermission);
    return obj;
}

PluginConfig JsonCodec::DeserializeConfig(const JsonValue& obj, const PluginConfig& defaults)
{
    PluginConfig cfg = defaults;
    if (!obj.IsObject()) return cfg;
    cfg.chatPrefix = obj.GetString("chat_prefix", cfg.chatPrefix);
    cfg.defaultGridSize = obj.GetFloat("default_grid_size", cfg.defaultGridSize);
    cfg.defaultHeight = obj.GetFloat("default_height", cfg.defaultHeight);
    cfg.beamWidth = obj.GetFloat("beam_width", cfg.beamWidth);
    cfg.beamLodDistance = obj.GetFloat("beam_lod_distance", cfg.beamLodDistance);
    cfg.maxBeamBudget = obj.GetInt("max_beam_budget", cfg.maxBeamBudget);
    cfg.chatEnterExitMessages = obj.GetBool("chat_enter_exit_messages", cfg.chatEnterExitMessages);
    cfg.useCustomHud = obj.GetBool("use_custom_hud", cfg.useCustomHud);
    cfg.floorSnapDefault = obj.GetBool("floor_snap_default", cfg.floorSnapDefault);
    cfg.requirePermission = obj.GetBool("require_permission", cfg.requirePermission);
    JsonToStringVec(obj.Find("permissions"), cfg.permissions);
    cfg.bypassPermission = obj.GetString("bypass_permission", cfg.bypassPermission);
    return cfg;
}

JsonValue JsonCodec::SerializeZone(const ZoneDefinition& z)
{
    JsonValue obj = JsonValue::MakeObject();
    obj.Set("id", z.id);
    obj.Set("name", z.name);
    obj.Set("shape", ShapeToString(z.shape));
    obj.Set("mins", Vec3ToJson(z.mins));
    obj.Set("maxs", Vec3ToJson(z.maxs));
    obj.Set("center", Vec3ToJson(z.center));
    obj.Set("radius", z.radius);
    obj.Set("height", z.height);

    JsonValue poly = JsonValue::MakeArray();
    for (const auto& pt : z.polygonPoints) poly.Push(Vec3ToJson(pt));
    obj.Set("polygon_points", std::move(poly));

    obj.Set("priority", z.priority);
    obj.Set("is_exclusion", z.isExclusion);
    obj.Set("enabled", z.enabled);
    obj.Set("locked", z.locked);
    obj.Set("tags", StringVecToJson(z.tags));
    obj.Set("callout_name", z.calloutName);

    obj.Set("color_hex", z.colorHex);
    obj.Set("show_border", z.showBorder);
    obj.Set("border_style", BorderStyleToString(z.borderStyle));
    obj.Set("proximity_visible_distance", z.proximityVisibleDistance);
    obj.Set("messages", z.messages);
    obj.Set("screen_fade_color_hex", z.screenFadeColorHex);
    obj.Set("screen_fade_alpha", static_cast<int>(z.screenFadeAlpha));
    obj.Set("screen_shake_amplitude", z.screenShakeAmplitude);
    obj.Set("ambient_sound_event", z.ambientSoundEvent);

    obj.Set("team", TeamToString(z.team));
    obj.Set("allowed_permissions", StringVecToJson(z.allowedPermissions));
    obj.Set("bypass_permissions", StringVecToJson(z.bypassPermissions));
    if (z.activeWhenCondition) obj.Set("active_when_condition", SerializeConditionGroup(*z.activeWhenCondition));
    if (z.disableWhenCondition) obj.Set("disable_when_condition", SerializeConditionGroup(*z.disableWhenCondition));
    if (z.disableBlockWhenCondition) obj.Set("disable_block_when_condition", SerializeConditionGroup(*z.disableBlockWhenCondition));

    obj.Set("god_mode", z.godMode);
    obj.Set("no_damage_out", z.noDamageOut);
    obj.Set("no_damage_in", z.noDamageIn);
    obj.Set("no_damage_dealt", z.noDamageDealt);
    obj.Set("no_fall_damage", z.noFallDamage);
    obj.Set("damage_multiplier", z.damageMultiplier);
    obj.Set("headshot_only", z.headshotOnly);
    obj.Set("knife_bypass_protection", z.knifeBypassProtection);
    obj.Set("weapon_damage_exceptions", StringVecToJson(z.weaponDamageExceptions));
    obj.Set("life_steal_percent", z.lifeStealPercent);
    obj.Set("reflect_damage_percent", z.reflectDamagePercent);

    obj.Set("heal", z.heal);
    obj.Set("heal_per_second", z.healPerSecond);
    obj.Set("heal_max", z.healMax);
    obj.Set("armor", z.armor);
    obj.Set("armor_per_second", z.armorPerSecond);
    obj.Set("armor_max", z.armorMax);
    obj.Set("hazard_damage_per_second", z.hazardDamagePerSecond);
    obj.Set("hazard_slay_after_seconds", z.hazardSlayAfterSeconds);

    obj.Set("gravity", z.gravity);
    obj.Set("gravity_scale", z.gravityScale);
    obj.Set("speed_scale", z.speedScale);
    obj.Set("no_block", z.noBlock);
    obj.Set("jump_pad", z.jumpPad);
    obj.Set("jump_pad_velocity", Vec3ToJson(z.jumpPadVelocity));
    obj.Set("force_field_kind", ForceFieldToString(z.forceFieldKind));
    obj.Set("force_field_direction", Vec3ToJson(z.forceFieldDirection));
    obj.Set("force_field_strength", z.forceFieldStrength);

    obj.Set("teleport_enabled", z.teleportEnabled);
    obj.Set("teleport_target", Vec3ToJson(z.teleportTarget));
    obj.Set("teleport_angles", AnglesToJson(z.teleportAngles));
    obj.Set("preserve_velocity", z.preserveVelocity);
    obj.Set("auto_respawn_on_death", z.autoRespawnOnDeath);
    obj.Set("auto_respawn_delay_seconds", z.autoRespawnDelaySeconds);
    obj.Set("respawn_target_zone_id", z.respawnTargetZoneId);

    obj.Set("no_buy", z.noBuy);
    obj.Set("no_grenades", z.noGrenades);
    obj.Set("no_shoot", z.noShoot);
    obj.Set("no_drop", z.noDrop);
    obj.Set("knife_only", z.knifeOnly);
    obj.Set("no_plant", z.noPlant);
    obj.Set("strip_weapons_on_enter", z.stripWeaponsOnEnter);
    obj.Set("weapon_whitelist", StringVecToJson(z.weaponWhitelist));
    obj.Set("weapon_blacklist", StringVecToJson(z.weaponBlacklist));
    obj.Set("infinite_ammo", z.infiniteAmmo);
    obj.Set("projectile_blocker", z.projectileBlocker);
    obj.Set("anti_flash", z.antiFlash);
    obj.Set("entity_cleaner", z.entityCleaner);

    obj.Set("block_entry", z.blockEntry);
    obj.Set("block_below_players", z.blockBelowPlayers);
    obj.Set("anti_rush_seconds", z.antiRushSeconds);
    obj.Set("one_way_mode", OneWayToString(z.oneWayMode));
    obj.Set("max_players", z.maxPlayers);
    obj.Set("queue_enabled", z.queueEnabled);
    obj.Set("queue_destination_zone_id", z.queueDestinationZoneId);
    obj.Set("anti_camp_seconds", z.antiCampSeconds);
    obj.Set("anti_camp_action", AntiCampToString(z.antiCampAction));
    obj.Set("trigger_cooldown_seconds", z.triggerCooldownSeconds);
    obj.Set("max_triggers_per_round", z.maxTriggersPerRound);
    obj.Set("require_weapon_class", z.requireWeaponClass);
    obj.Set("require_health_below", z.requireHealthBelow);
    obj.Set("fall_reset", z.fallReset);

    obj.Set("capture_enabled", z.captureEnabled);
    obj.Set("capture_seconds", z.captureSeconds);
    obj.Set("capture_reward_interval_seconds", z.captureRewardIntervalSeconds);
    obj.Set("capture_money_per_tick", z.captureMoneyPerTick);
    obj.Set("capture_bonus_heal", z.captureBonusHeal);
    obj.Set("yield_enabled", z.yieldEnabled);
    obj.Set("yield_interval_seconds", z.yieldIntervalSeconds);
    obj.Set("yield_money", z.yieldMoney);

    obj.Set("stealth_enabled", z.stealthEnabled);
    obj.Set("stealth_alpha", static_cast<int>(z.stealthAlpha));
    obj.Set("true_stealth", z.trueStealth);
    obj.Set("glow_enabled", z.glowEnabled);
    obj.Set("glow_color_hex", z.glowColorHex);
    obj.Set("player_scale", z.playerScale);
    obj.Set("voice_mode", VoiceModeToString(z.voiceMode));

    obj.Set("race_course_id", z.raceCourseId);
    obj.Set("race_role", RaceRoleToString(z.raceRole));
    obj.Set("checkpoint_order", z.checkpointOrder);

    obj.Set("shrink_enabled", z.shrinkEnabled);
    obj.Set("shrink_target_center", Vec3ToJson(z.shrinkTargetCenter));
    obj.Set("shrink_min_radius", z.shrinkMinRadius);
    obj.Set("shrink_speed_per_second", z.shrinkSpeedPerSecond);
    obj.Set("move_target_offset", Vec3ToJson(z.moveTargetOffset));
    obj.Set("move_speed", z.moveSpeed);
    obj.Set("schedule_interval_seconds", z.scheduleIntervalSeconds);
    obj.Set("schedule_active_duration_seconds", z.scheduleActiveDurationSeconds);

    obj.Set("on_enter_commands", StringVecToJson(z.onEnterCommands));
    obj.Set("on_exit_commands", StringVecToJson(z.onExitCommands));
    obj.Set("on_stay_commands", StringVecToJson(z.onStayCommands));
    obj.Set("on_enter_sound", z.onEnterSound);
    obj.Set("on_exit_sound", z.onExitSound);
    obj.Set("emitter_particle", z.emitterParticle);
    obj.Set("ice_floor", z.iceFloor);
    obj.Set("auto_bhop", z.autoBhop);
    obj.Set("pre_speed_cap", z.preSpeedCap);
    obj.Set("ctf_enabled", z.ctfEnabled);
    obj.Set("ctf_flag_team", TeamToString(z.ctfFlagTeam));
    obj.Set("radar_hidden", z.radarHidden);
    obj.Set("map_layer", z.mapLayer);
    obj.Set("active_from_utc", z.activeFromUtc);
    obj.Set("active_until_utc", z.activeUntilUtc);

    obj.Set("loadout_enabled", z.loadoutEnabled);
    obj.Set("loadout_weapons", StringVecToJson(z.loadoutWeapons));
    obj.Set("loadout_health", z.loadoutHealth);
    obj.Set("loadout_armor", z.loadoutArmor);
    obj.Set("loadout_helmet", z.loadoutHelmet);
    obj.Set("restore_loadout_on_exit", z.restoreLoadoutOnExit);

    JsonValue linksArr = JsonValue::MakeArray();
    for (const auto& lk : z.links)
    {
        JsonValue lo = JsonValue::MakeObject();
        lo.Set("trigger", LinkTriggerToString(lk.trigger));
        lo.Set("action", LinkActionToString(lk.action));
        lo.Set("target_zone_id", lk.targetZoneId);
        lo.Set("duration_seconds", lk.durationSeconds);
        lo.Set("color_hex", lk.colorHex);
        linksArr.Push(std::move(lo));
    }
    obj.Set("links", std::move(linksArr));
    return obj;
}

ZoneDefinition JsonCodec::DeserializeZone(const JsonValue& obj, const ZoneDefinition& defaults)
{
    ZoneDefinition z = defaults;
    if (!obj.IsObject()) return z;
    ApplyZoneFieldsFromJson(obj, z, false);
    ZoneGeometry::SyncEnvelope(z);
    return z;
}

JsonValue JsonCodec::SerializePreset(const ZonePreset& p)
{
    JsonValue obj = JsonValue::MakeObject();
    obj.Set("id", p.id);
    obj.Set("display_name", p.displayName);
    obj.Set("description", p.description);
    obj.Set("template", SerializeZone(p.templateZone));
    return obj;
}

ZonePreset JsonCodec::DeserializePreset(const JsonValue& obj)
{
    ZonePreset p;
    if (!obj.IsObject()) return p;
    p.id = obj.GetString("id", "");
    p.displayName = obj.GetString("display_name", p.id);
    p.description = obj.GetString("description", "");
    if (const JsonValue* tpl = obj.Find("template"); tpl && tpl->IsObject())
    {
        p.templateZone = DeserializeZone(*tpl);
    }
    return p;
}

void JsonCodec::ApplyPresetJsonToZone(const JsonValue& templateObj, ZoneDefinition& zone)
{
    if (!templateObj.IsObject()) return;
    ApplyZoneFieldsFromJson(templateObj, zone, true);
}

JsonValue JsonCodec::SerializeDocument(const ZoneMapDocument& doc)
{
    JsonValue obj = JsonValue::MakeObject();
    obj.Set("format_version", doc.formatVersion);
    obj.Set("map_name", doc.mapName);
    obj.Set("profile", doc.profile);
    obj.Set("active_phase_id", doc.activePhaseId);
    obj.Set("active_layers", StringVecToJson(doc.activeLayers));

    JsonValue zonesArr = JsonValue::MakeArray();
    for (const auto& z : doc.zones)
    {
        if (!z.isTransient)
            zonesArr.Push(SerializeZone(z));
    }
    obj.Set("zones", std::move(zonesArr));

    JsonValue spawnsArr = JsonValue::MakeArray();
    for (const auto& s : doc.spawns)
    {
        JsonValue so = JsonValue::MakeObject();
        so.Set("id", s.id);
        so.Set("name", s.name);
        so.Set("position", Vec3ToJson(s.position));
        so.Set("angles", AnglesToJson(s.angles));
        so.Set("team", TeamToString(s.team));
        so.Set("priority", s.priority);
        so.Set("enabled", s.enabled);
        so.Set("tag", s.tag);
        spawnsArr.Push(std::move(so));
    }
    obj.Set("spawns", std::move(spawnsArr));

    JsonValue recArr = JsonValue::MakeArray();
    for (const auto& r : doc.raceRecords)
    {
        JsonValue ro = JsonValue::MakeObject();
        ro.Set("course_id", r.courseId);
        ro.Set("steam_id", std::to_string(r.steamId));
        ro.Set("player_name", r.playerName);
        ro.Set("best_seconds", r.bestSeconds);
        ro.Set("peak_speed", r.peakSpeed);
        ro.Set("recorded_at_utc", r.recordedAtUtc);
        recArr.Push(std::move(ro));
    }
    obj.Set("race_records", std::move(recArr));

    JsonValue analyticsObj = JsonValue::MakeObject();
    for (const auto& [k, a] : doc.analytics)
    {
        JsonValue ao = JsonValue::MakeObject();
        ao.Set("zone_id", a.zoneId);
        ao.Set("zone_name", a.zoneName);
        ao.Set("total_entries", a.totalEntries);
        ao.Set("total_blocks", a.totalBlocks);
        ao.Set("kills_inside", a.killsInside);
        ao.Set("total_stay_seconds", a.totalStaySeconds);
        analyticsObj.Set(k, std::move(ao));
    }
    obj.Set("analytics", std::move(analyticsObj));
    return obj;
}

ZoneMapDocument JsonCodec::DeserializeDocument(const JsonValue& obj)
{
    ZoneMapDocument doc;
    if (!obj.IsObject()) return doc;
    doc.formatVersion = obj.GetInt("format_version", 1);
    doc.mapName = obj.GetString("map_name", "");
    doc.profile = obj.GetString("profile", "default");
    doc.activePhaseId = obj.GetString("active_phase_id", "");
    JsonToStringVec(obj.Find("active_layers"), doc.activeLayers);

    if (const JsonValue* zonesArr = obj.Find("zones"); zonesArr && zonesArr->IsArray())
    {
        for (const auto& zo : zonesArr->AsArray())
        {
            if (zo.IsObject())
                doc.zones.push_back(DeserializeZone(zo));
        }
    }

    if (const JsonValue* spawnsArr = obj.Find("spawns"); spawnsArr && spawnsArr->IsArray())
    {
        for (const auto& so : spawnsArr->AsArray())
        {
            if (!so.IsObject()) continue;
            CustomSpawnDefinition s;
            s.id = so.GetString("id", "");
            s.name = so.GetString("name", "Spawn");
            s.position = JsonToVec3(so.Find("position"));
            s.angles = JsonToAngles(so.Find("angles"));
            s.team = ParseTeam(so.GetString("team", "All"));
            s.priority = so.GetInt("priority", 0);
            s.enabled = so.GetBool("enabled", true);
            s.tag = so.GetString("tag", "");
            doc.spawns.push_back(std::move(s));
        }
    }

    if (const JsonValue* recArr = obj.Find("race_records"); recArr && recArr->IsArray())
    {
        for (const auto& ro : recArr->AsArray())
        {
            if (!ro.IsObject()) continue;
            RaceRecordEntry r;
            r.courseId = ro.GetString("course_id", "");
            r.steamId = ro.GetUInt64("steam_id", 0);
            r.playerName = ro.GetString("player_name", "");
            r.bestSeconds = ro.GetDouble("best_seconds", 0.0);
            r.peakSpeed = ro.GetFloat("peak_speed", 0.0f);
            r.recordedAtUtc = ro.GetString("recorded_at_utc", "");
            doc.raceRecords.push_back(std::move(r));
        }
    }

    if (const JsonValue* aObj = obj.Find("analytics"); aObj && aObj->IsObject())
    {
        for (const auto& [k, ao] : aObj->AsObject())
        {
            if (!ao.IsObject()) continue;
            ZoneAnalyticsRecord rec;
            rec.zoneId = ao.GetString("zone_id", k);
            rec.zoneName = ao.GetString("zone_name", "");
            rec.totalEntries = ao.GetInt64("total_entries", 0);
            rec.totalBlocks = ao.GetInt64("total_blocks", 0);
            rec.killsInside = ao.GetInt64("kills_inside", 0);
            rec.totalStaySeconds = ao.GetDouble("total_stay_seconds", 0.0);
            doc.analytics[k] = std::move(rec);
        }
    }

    return doc;
}

} // namespace s2m_zones
