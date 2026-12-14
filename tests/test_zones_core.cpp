#include "core/condition_engine.h"
#include "core/json_codec.h"
#include "core/mini_json.h"
#include "core/race_engine.h"
#include "core/rule_resolver.h"
#include "core/spatial_index.h"
#include "core/zone_geometry.h"
#include "core/zone_links.h"
#include "core/zone_validator.h"
#include "storage/zone_store.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

using namespace s2m_zones;

namespace
{

int g_failed = 0;
int g_passed = 0;

#define CHECK(cond)                                                                      \
    do                                                                                   \
    {                                                                                    \
        if (!(cond))                                                                     \
        {                                                                                \
            std::printf("FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);                \
            ++g_failed;                                                                  \
            return;                                                                      \
        }                                                                                \
    } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

ZoneDefinition MakeBoxZone(std::string id, Vec3 mn, Vec3 mx, int prio = 0)
{
    ZoneDefinition z;
    z.id = std::move(id);
    z.name = z.id;
    z.shape = ZoneShape::Box;
    ZoneGeometry::ApplyBox(z, mn, mx);
    z.priority = prio;
    return z;
}

void TestGeometryBoxCylinderSpherePolygon()
{
    // Box
    auto box = MakeBoxZone("b1", {0, 0, 0}, {100, 100, 128});
    CHECK(ZoneGeometry::ContainsPoint(box, {50, 50, 64}));
    CHECK(!ZoneGeometry::ContainsPoint(box, {150, 50, 64}));
    CHECK(ZoneGeometry::ContainsPlayer(box, {-10, 50, 0})); // within 12u pad

    // Cylinder
    ZoneDefinition cyl;
    cyl.id = "c1";
    cyl.shape = ZoneShape::Cylinder;
    cyl.center = {200, 200, 0};
    cyl.radius = 64;
    cyl.height = 100;
    ZoneGeometry::SyncEnvelope(cyl);
    CHECK(ZoneGeometry::ContainsPoint(cyl, {240, 200, 50}));
    CHECK(!ZoneGeometry::ContainsPoint(cyl, {260, 260, 50}));

    // Sphere
    ZoneDefinition sph;
    sph.id = "s1";
    sph.shape = ZoneShape::Sphere;
    sph.center = {0, 0, 100};
    sph.radius = 50;
    ZoneGeometry::SyncEnvelope(sph);
    CHECK(ZoneGeometry::ContainsPoint(sph, {30, 0, 100}));
    CHECK(!ZoneGeometry::ContainsPoint(sph, {45, 45, 100}));

    // Polygon (triangle)
    ZoneDefinition poly;
    poly.id = "p1";
    poly.shape = ZoneShape::Polygon;
    poly.height = 100;
    poly.polygonPoints = {{0, 0, 0}, {100, 0, 0}, {50, 100, 0}};
    ZoneGeometry::SyncEnvelope(poly);
    CHECK(ZoneGeometry::ContainsPoint(poly, {50, 30, 20}));
    CHECK(!ZoneGeometry::ContainsPoint(poly, {5, 90, 20}));
    CHECK(ZoneGeometry::ContainsPlayer(poly, {50, -8, 0})); // edge pad
}

void TestNudgeShrinkAndSegments()
{
    auto box = MakeBoxZone("b2", {0, 0, 0}, {100, 100, 100});
    ZoneGeometry::NudgeFace(box, {1, 0, 0}, 50.0f);
    CHECK_NEAR(box.maxs.x, 150.0f, 0.01f);

    box.shrinkEnabled = true;
    box.shrinkSpeedPerSecond = 10.0f;
    box.shrinkMinRadius = 20.0f;
    ZoneGeometry::ShrinkTowards(box, 1.0f);
    CHECK(box.maxs.x - box.mins.x < 150.0f);

    std::vector<BeamSegment> segs;
    ZoneGeometry::BuildRenderSegments(box, ZoneBorderStyle::Wireframe, segs);
    CHECK(segs.size() == 12);
    ZoneGeometry::BuildRenderSegments(box, ZoneBorderStyle::FloorOnly, segs);
    CHECK(segs.size() == 4);
}

void TestMirrorZoneAllShapes()
{
    // Box across X=0 pivot, T -> CT, teleport & wind mirrored
    auto box = MakeBoxZone("m_box", {100, 10, 0}, {200, 60, 128});
    box.team = ZoneTeam::T;
    box.teleportEnabled = true;
    box.teleportTarget = {150, 35, 10};
    box.teleportAngles = {0, 30, 0};
    box.forceFieldDirection = {1, 0, 0};

    auto mir = ZoneGeometry::MirrorZone(box, true, {0, 0, 0}, "m_box_2", "Mirrored");
    CHECK(mir.mins.x <= mir.maxs.x);
    CHECK_NEAR(mir.mins.x, -200.0f, 0.01f);
    CHECK_NEAR(mir.maxs.x, -100.0f, 0.01f);
    CHECK(mir.team == ZoneTeam::CT);
    CHECK_NEAR(mir.teleportTarget.x, -150.0f, 0.01f);
    CHECK_NEAR(mir.teleportAngles.yaw, 150.0f, 0.01f);
    CHECK_NEAR(mir.forceFieldDirection.x, -1.0f, 0.01f);
    CHECK(ZoneGeometry::ContainsPoint(mir, {-150, 35, 64}));

    // Polygon across Y=100 pivot
    ZoneDefinition poly;
    poly.id = "m_poly";
    poly.shape = ZoneShape::Polygon;
    poly.height = 100;
    poly.polygonPoints = {{0, 0, 0}, {100, 0, 0}, {50, 50, 0}};
    ZoneGeometry::SyncEnvelope(poly);
    auto mirPoly = ZoneGeometry::MirrorZone(poly, false, {0, 100, 0}, "m_poly_2", "MPoly");
    CHECK(ZoneGeometry::ContainsPoint(mirPoly, {50, 180, 10}));
    CHECK(!ZoneGeometry::ContainsPoint(mirPoly, {50, 20, 10}));
}

void TestRayIntersectAllShapes()
{
    RayZoneHit hit;

    // Box hit -X face
    auto box = MakeBoxZone("r_box", {100, -50, 0}, {200, 50, 100});
    CHECK(ZoneGeometry::RayIntersectZone({0, 0, 50}, {1, 0, 0}, 500.0f, box, hit));
    CHECK_NEAR(hit.distance, 100.0f, 0.1f);
    CHECK_NEAR(hit.faceNormal.x, -1.0f, 0.01f);

    // Cylinder hit side
    ZoneDefinition cyl;
    cyl.id = "r_cyl";
    cyl.shape = ZoneShape::Cylinder;
    cyl.center = {200, 0, 0};
    cyl.radius = 50;
    cyl.height = 100;
    ZoneGeometry::SyncEnvelope(cyl);
    CHECK(ZoneGeometry::RayIntersectZone({0, 0, 50}, {1, 0, 0}, 500.0f, cyl, hit));
    CHECK_NEAR(hit.distance, 150.0f, 0.1f);
    CHECK_NEAR(hit.faceNormal.x, -1.0f, 0.01f);

    // Sphere hit
    ZoneDefinition sph;
    sph.id = "r_sph";
    sph.shape = ZoneShape::Sphere;
    sph.center = {200, 0, 50};
    sph.radius = 40;
    ZoneGeometry::SyncEnvelope(sph);
    CHECK(ZoneGeometry::RayIntersectZone({0, 0, 50}, {1, 0, 0}, 500.0f, sph, hit));
    CHECK_NEAR(hit.distance, 160.0f, 0.1f);

    // Polygon hit
    ZoneDefinition poly;
    poly.id = "r_poly";
    poly.shape = ZoneShape::Polygon;
    poly.height = 100;
    poly.polygonPoints = {{100, -50, 0}, {200, -50, 0}, {200, 50, 0}, {100, 50, 0}};
    ZoneGeometry::SyncEnvelope(poly);
    CHECK(ZoneGeometry::RayIntersectZone({0, 0, 50}, {1, 0, 0}, 500.0f, poly, hit));
    CHECK_NEAR(hit.distance, 100.0f, 0.1f);
}

void TestSpatialZoneIndex()
{
    auto z1 = MakeBoxZone("z1", {0, 0, 0}, {200, 200, 128});
    auto z2 = MakeBoxZone("z2", {2000, 2000, 0}, {2200, 2200, 128});
    auto huge = MakeBoxZone("huge", {-20000, -20000, 0}, {20000, 20000, 128});

    SpatialZoneIndex idx;
    idx.Rebuild({&z1, &z2, &huge});

    std::vector<const ZoneDefinition*> out;
    idx.Query({100, 100, 50}, out);
    CHECK(out.size() == 2); // z1 + huge
    idx.Query({-5000, -5000, 50}, out);
    CHECK(out.size() == 1); // huge only
    CHECK(out[0]->id == "huge");
}

void TestPriorityExclusionAndLoadoutResolution()
{
    auto low = MakeBoxZone("low", {0, 0, 0}, {100, 100, 100}, 10);
    low.godMode = true;
    low.speedScale = 1.5f;

    auto hole = MakeBoxZone("hole", {0, 0, 0}, {100, 100, 100}, 20);
    hole.isExclusion = true;

    auto high = MakeBoxZone("high", {0, 0, 0}, {100, 100, 100}, 30);
    high.noFallDamage = true;
    high.loadoutEnabled = true;

    // Only low + hole -> excluded
    auto eff1 = ZoneRuleResolver::Evaluate({&low, &hole});
    CHECK(eff1.isExcluded);
    CHECK(!eff1.hasActiveZone);
    CHECK(!eff1.godMode);

    // low + hole + high -> low suppressed (10 <= 20), high (30 > 20) survives
    auto eff2 = ZoneRuleResolver::Evaluate({&low, &hole, &high});
    CHECK(!eff2.isExcluded);
    CHECK(eff2.hasActiveZone);
    CHECK(eff2.primaryZoneId == "high");
    CHECK(!eff2.godMode);
    CHECK(eff2.noFallDamage);
    CHECK(eff2.loadoutZoneId == "high");
}

void TestOneWayEvaluatorTransitions()
{
    using OW = OneWayMode;
    using OD = OneWayDecision;

    // AllowExitOnly: inside -> outside allowed, outside -> inside blocked
    CHECK(OneWayEvaluator::EvaluateOneWayTransition(OW::AllowExitOnly, true, false, false, false) == OD::Allow);
    CHECK(OneWayEvaluator::EvaluateOneWayTransition(OW::AllowExitOnly, false, true, false, false) == OD::BlockEntry);
    CHECK(OneWayEvaluator::EvaluateOneWayTransition(OW::AllowExitOnly, false, true, true, false) == OD::Allow);

    // AllowEnterOnly: outside -> inside allowed, inside -> outside pulls back unless exempt
    CHECK(OneWayEvaluator::EvaluateOneWayTransition(OW::AllowEnterOnly, false, true, false, false) == OD::Allow);
    CHECK(OneWayEvaluator::EvaluateOneWayTransition(OW::AllowEnterOnly, true, false, false, false) == OD::PullBackInside);
    CHECK(OneWayEvaluator::EvaluateOneWayTransition(OW::AllowEnterOnly, true, false, false, true) == OD::Allow);
}

void TestConditionEngineAllRules()
{
    ZoneEvalContext ctx;
    ctx.aliveT = 1;
    ctx.aliveCT = 3;
    ctx.totalServerPlayers = 8;
    ctx.roundElapsedSeconds = 125.0f;
    ctx.isBombPlanted = true;
    ctx.isWarmup = false;
    ctx.scoreDiff = 4;
    ctx.activePhaseId = "sudden_death";

    ConditionGroup grp;
    grp.matchMode = ConditionMatchMode::All;
    grp.rules.push_back(ConditionRule{.anyTeamAliveAtMost = 1});
    grp.rules.push_back(ConditionRule{.totalAliveAtMost = 5});
    grp.rules.push_back(ConditionRule{.roundElapsedAtLeastSeconds = 120.0f});
    grp.rules.push_back(ConditionRule{.roundElapsedBelowSeconds = 180.0f});
    grp.rules.push_back(ConditionRule{.serverPlayersAtLeast = 4});
    grp.rules.push_back(ConditionRule{.serverPlayersBelow = 16});
    grp.rules.push_back(ConditionRule{.bombPlanted = true});
    grp.rules.push_back(ConditionRule{.warmupOnly = false});
    grp.rules.push_back(ConditionRule{.scoreDiffAtLeast = 3});
    ConditionRule ph;
    ph.requirePhase = "SUDDEN_DEATH";
    grp.rules.push_back(ph);

    CHECK(ConditionEngine::Evaluate(grp, ctx));

    int64_t midEpoch = 0;
    CHECK(ConditionEngine::TryParseUtcIso("2026-12-07T00:00:00Z", midEpoch));
    CHECK(ConditionEngine::IsWithinScheduleWindow("2026-12-06T00:00:00Z", "2026-12-08T00:00:00Z", midEpoch));
    CHECK(!ConditionEngine::IsWithinScheduleWindow("2026-12-08T00:00:00Z", "", midEpoch));
    CHECK(ConditionEngine::IsLayerEnabled("night", {"winter", "Night"}));
    CHECK(!ConditionEngine::IsLayerEnabled("snow", {"winter"}));
}

void TestZoneLinksCycleAndTimedRevert()
{
    auto a = MakeBoxZone("A", {0, 0, 0}, {100, 100, 100});
    auto b = MakeBoxZone("B", {200, 0, 0}, {300, 100, 100});
    b.enabled = false;

    // Cyclic toggle between A and B + timed enable on B
    a.links.push_back({ZoneLinkTrigger::OnEnter, ZoneLinkAction::Toggle, "B", 0.0f, ""});
    b.links.push_back({ZoneLinkTrigger::OnEnter, ZoneLinkAction::Toggle, "A", 0.0f, ""});

    std::vector<ZoneDefinition> zones = {a, b};
    ZoneLinkRuntime rt;
    rt.Dispatch(ZoneLinkTrigger::OnEnter, "A", zones, 10.0f, 4);
    // Terminates cleanly at maxDepth 4 without infinite loop
    CHECK(rt.GetEffectiveEnabled(zones[1]) == true);

    // TimedDisable revert
    rt.ResetAll();
    zones[0].links.clear();
    zones[1].links.clear();
    zones[1].enabled = true;
    zones[0].links.push_back({ZoneLinkTrigger::OnEnter, ZoneLinkAction::TimedDisable, "B", 5.0f, ""});

    rt.Dispatch(ZoneLinkTrigger::OnEnter, "A", zones, 100.0f);
    CHECK(rt.GetEffectiveEnabled(zones[1]) == false);
    CHECK(zones[1].enabled == true); // persisted config untouched

    rt.TickExpiries(106.0f);
    CHECK(rt.GetEffectiveEnabled(zones[1]) == true);
}

void TestRaceEngineAndValidator()
{
    RaceTimerEngine race;
    std::vector<RaceRecordEntry> records;
    race.StartRun(1, "surf_utopia", 10.0f);
    int reached = 0;
    CHECK(race.TryReachCheckpoint(1, "surf_utopia", 1, reached));
    CHECK(reached == 1);

    auto failRes = race.CompleteRun(1, 76561198000000001ULL, "Player", "surf_utopia", 2, 20.0f, 500.0f, "", records);
    CHECK(!failRes.completed);

    CHECK(race.TryReachCheckpoint(1, "surf_utopia", 2, reached));
    auto okRes = race.CompleteRun(1, 76561198000000001ULL, "Player", "surf_utopia", 2, 25.0f, 820.0f, "", records);
    CHECK(okRes.completed);
    CHECK(okRes.isNewMapRecord);
    CHECK(okRes.isNewPersonalBest);
    CHECK_NEAR(okRes.elapsedSeconds, 15.0, 0.01);

    // Strict sequential CP check: skipping CP #1 -> CP #2 must be rejected
    RaceTimerEngine raceSkip;
    raceSkip.StartRun(2, "surf_utopia", 10.0f);
    CHECK(!raceSkip.TryReachCheckpoint(2, "surf_utopia", 2, reached));
    CHECK(raceSkip.TryReachCheckpoint(2, "surf_utopia", 1, reached));
    CHECK(raceSkip.TryReachCheckpoint(2, "surf_utopia", 2, reached));

    // Polygon NudgeFace X/Y & Z persistence + Box GetPushOutTarget PlayerHalfWidth
    ZoneDefinition polyNudge;
    polyNudge.id = "pn";
    polyNudge.shape = ZoneShape::Polygon;
    polyNudge.height = 100.0f;
    polyNudge.polygonPoints = {{0, 0, 0}, {100, 0, 0}, {50, 100, 0}};
    ZoneGeometry::SyncEnvelope(polyNudge);
    ZoneGeometry::NudgeFace(polyNudge, {1, 0, 0}, 50.0f);
    CHECK_NEAR(polyNudge.maxs.x, 150.0f, 0.05f);
    ZoneGeometry::NudgeFace(polyNudge, {0, 0, 1}, 20.0f);
    CHECK_NEAR(polyNudge.height, 120.0f, 0.05f);

    auto boxPush = MakeBoxZone("bp", {0, 0, 0}, {100, 100, 100});
    const Vec3 pushed = ZoneGeometry::GetPushOutTarget(boxPush, {5, 50, 10}, 24.0f);
    CHECK_NEAR(pushed.x, -(24.0f + ZoneGeometry::PlayerHalfWidth), 0.05f);

    // Duty-cycle schedule evaluation
    ZoneDefinition schedZone = MakeBoxZone("sc", {0, 0, 0}, {100, 100, 100});
    schedZone.scheduleIntervalSeconds = 30.0f;
    schedZone.scheduleActiveDurationSeconds = 10.0f;
    ZoneEvalContext scCtx;
    scCtx.roundElapsedSeconds = 5.0f;
    CHECK(ConditionEngine::IsZoneActive(schedZone, scCtx, {}, 0, true));
    scCtx.roundElapsedSeconds = 15.0f;
    CHECK(!ConditionEngine::IsZoneActive(schedZone, scCtx, {}, 0, true));

    // Validator
    ZoneMapDocument doc;
    auto z = MakeBoxZone("bad", {0, 0, 0}, {100, 100, 100});
    z.godMode = true;
    z.hazardDamagePerSecond = 10.0f;
    z.showBorder = true;
    z.links.push_back({ZoneLinkTrigger::OnEnter, ZoneLinkAction::Enable, "nonexistent", 0.0f, ""});
    doc.zones.push_back(z);

    auto issues = ZoneValidator::ValidateDocument(doc, 4); // beam budget 4 < 12 box beams
    CHECK(issues.size() >= 3);
}

void TestJsonUtf8PartialAndRoundTrip()
{
    // Review Focus #4: Turkish UTF-8 strings, escaped quotes, empty arrays, partial schema
    const std::string partialRaw = R"({
        "id": "tr_1",
        "name": "Şifa & \"Çıkış\" Bölgesi",
        "tags": [],
        "loadout_enabled": true,
        "loadout_weapons": ["weapon_ak47"]
    })";
    JsonValue parsed;
    std::string err;
    CHECK(MiniJson::Parse(partialRaw, parsed, &err));
    ZoneDefinition z = JsonCodec::DeserializeZone(parsed);
    CHECK(z.id == "tr_1");
    CHECK(z.name == "Şifa & \"Çıkış\" Bölgesi");
    CHECK(z.tags.empty());
    CHECK(z.loadoutEnabled);
    CHECK(z.loadoutWeapons.size() == 1 && z.loadoutWeapons[0] == "weapon_ak47");
    CHECK_NEAR(z.speedScale, 1.0f, 0.001f); // safe default for omitted field

    // Full document round-trip
    ZoneMapDocument doc;
    doc.mapName = "de_mirage";
    doc.profile = "jb";
    z.oneWayMode = OneWayMode::AllowExitOnly;
    z.links.push_back({ZoneLinkTrigger::OnEnter, ZoneLinkAction::TimedDisable, "other", 12.5f, "#FF00FF"});
    doc.zones.push_back(z);
    doc.spawns.push_back({"sp1", "T Spawn", {10, 20, 30}, {0, 90, 0}, ZoneTeam::T, 5, true, "lr_arena"});
    doc.raceRecords.push_back({"course1", 76561198012345678ULL, "Ümit", 14.25, 910.0f, "2026-12-07T00:00:00Z"});

    const std::string dumped = MiniJson::Serialize(JsonCodec::SerializeDocument(doc), true);
    JsonValue docVal;
    CHECK(MiniJson::Parse(dumped, docVal, &err));
    ZoneMapDocument back = JsonCodec::DeserializeDocument(docVal);
    CHECK(back.zones.size() == 1);
    CHECK(back.zones[0].oneWayMode == OneWayMode::AllowExitOnly);
    CHECK(back.zones[0].links.size() == 1);
    CHECK(back.spawns.size() == 1 && back.spawns[0].team == ZoneTeam::T);
    CHECK(back.raceRecords.size() == 1 && back.raceRecords[0].steamId == 76561198012345678ULL);
    CHECK(back.raceRecords[0].playerName == "Ümit");
}

void TestZoneStoreLifecycle()
{
    namespace fs = std::filesystem;
    const fs::path tmpDir = fs::temp_directory_path() / "s2m_zones_test_store";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);

    ZoneStore store;
    CHECK(store.Initialize(tmpDir.string()));
    CHECK(store.LoadMap("de_dust2", "default"));

    auto z = MakeBoxZone("z_save", {0, 0, 0}, {100, 100, 100});
    store.PushUndo("Admin", 1, "AddZone", z.name);
    store.EditableDocumentMut().zones.push_back(z);
    CHECK(store.Save(true));

    // Reload from disk
    ZoneStore store2;
    CHECK(store2.Initialize(tmpDir.string()));
    CHECK(store2.LoadMap("de_dust2", "default"));
    CHECK(store2.LiveDocument().zones.size() == 1);

    // Draft / Publish
    store.BeginDraft();
    CHECK(store.IsDraftMode());
    store.EditableDocumentMut().zones.push_back(MakeBoxZone("z_draft", {200, 0, 0}, {300, 100, 100}));
    CHECK(store.LiveDocument().zones.size() == 1);
    CHECK(store.PublishDraft("Admin", 1));
    CHECK(store.LiveDocument().zones.size() == 2);
    CHECK(!store.ListBackups().empty());

    // Trash & Restore
    auto trashEntry = store.PushTrashZone(store.LiveDocument().zones.back(), "Admin");
    store.EditableDocumentMut().zones.pop_back();
    CHECK(store.LiveDocument().zones.size() == 1);
    CHECK(store.RestoreFromTrash(trashEntry.trashId, "Admin", 1));
    CHECK(store.LiveDocument().zones.size() == 2);

    // Undo / Redo
    CHECK(store.Undo());
    CHECK(store.LiveDocument().zones.size() == 1);
    CHECK(store.Redo());
    CHECK(store.LiveDocument().zones.size() == 2);

    // Transient expiry
    const std::string tId = store.AddTransientZone(MakeBoxZone("", {500, 0, 0}, {600, 100, 100}), 50.0f);
    CHECK(store.FindZone(tId) != nullptr);
    CHECK(store.PruneExpiredTransientZones(60.0f));
    CHECK(store.FindZone(tId) == nullptr);

    // Preset save & apply
    CHECK(store.SaveZoneAsPreset(store.LiveDocument().zones[0], "MyPreset"));
    CHECK(!store.Presets().empty());

    fs::remove_all(tmpDir, ec);
}

void TestFaz2FeaturesAndSafety()
{
    // 1. MiniJson recursion depth guard (>64 nested arrays rejected)
    std::string deepJson(80, '[');
    deepJson.append(80, ']');
    JsonValue deepVal;
    std::string err;
    CHECK(!MiniJson::Parse(deepJson, deepVal, &err));

    // 2. Faz 2 fields JSON round-trip
    ZoneDefinition z = MakeBoxZone("fz2", {0, 0, 0}, {128, 128, 128}, 5);
    z.antiRushSeconds = 15.0f;
    z.knifeOnly = true;
    z.noPlant = true;
    z.reflectDamagePercent = 50.0f;
    z.fallReset = true;
    z.screenShakeAmplitude = 4.5f;
    z.triggerCooldownSeconds = 10.0f;
    z.maxTriggersPerRound = 2;
    z.requireWeaponClass = "weapon_awp";
    z.requireHealthBelow = 50;

    const std::string raw = MiniJson::Serialize(JsonCodec::SerializeZone(z), false);
    JsonValue parsed;
    CHECK(MiniJson::Parse(raw, parsed, &err));
    const ZoneDefinition back = JsonCodec::DeserializeZone(parsed);
    CHECK_NEAR(back.antiRushSeconds, 15.0f, 0.01f);
    CHECK(back.knifeOnly);
    CHECK(back.noPlant);
    CHECK_NEAR(back.reflectDamagePercent, 50.0f, 0.01f);
    CHECK(back.fallReset);
    CHECK_NEAR(back.screenShakeAmplitude, 4.5f, 0.01f);
    CHECK_NEAR(back.triggerCooldownSeconds, 10.0f, 0.01f);
    CHECK(back.maxTriggersPerRound == 2);
    CHECK(back.requireWeaponClass == "weapon_awp");
    CHECK(back.requireHealthBelow == 50);

    // 3. RuleResolver resolves all new Faz 2 gameplay flags
    const EffectiveZoneRules eff = ZoneRuleResolver::Evaluate({&back});
    CHECK(eff.knifeOnly);
    CHECK(eff.noPlant);
    CHECK_NEAR(eff.reflectDamagePercent, 50.0f, 0.01f);
    CHECK(eff.fallReset);

    // 4. Anti-rush barrier blocks during countdown and opens after antiRushSeconds (or during warmup)
    ZoneEvalContext ctx;
    ctx.roundElapsedSeconds = 6.0f;
    ctx.isWarmup = false;
    CHECK(ConditionEngine::IsZoneBlockEntryActive(back, ctx, false));
    ctx.roundElapsedSeconds = 16.0f;
    CHECK(!ConditionEngine::IsZoneBlockEntryActive(back, ctx, false));
    ctx.roundElapsedSeconds = 2.0f;
    ctx.isWarmup = true;
    CHECK(!ConditionEngine::IsZoneBlockEntryActive(back, ctx, false));

    // 5. Corrupt JSON preservation & empty map save guard
    namespace fs = std::filesystem;
    const fs::path tmpDir = fs::temp_directory_path() / "s2m_zones_test_corrupt";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);

    ZoneStore store;
    CHECK(store.Initialize(tmpDir.string()));
    CHECK(!store.Save(false)); // empty map name must be rejected

    const fs::path mapFile = tmpDir / "maps" / "de_corrupt.json";
    fs::create_directories(mapFile.parent_path(), ec);
    {
        FILE* fp = std::fopen(mapFile.string().c_str(), "wb");
        CHECK(fp != nullptr);
        const char* broken = "{ \"zones\": [ BROKEN JSON ";
        std::fwrite(broken, 1, std::strlen(broken), fp);
        std::fclose(fp);
    }
    CHECK(!store.LoadMap("de_corrupt", "default"));
    CHECK(store.WasLastLoadCorrupted());
    bool foundCorruptCopy = false;
    for (const auto& entry : fs::directory_iterator(tmpDir / "backups", ec))
    {
        if (entry.path().filename().string().find("_corrupt_") != std::string::npos)
            foundCorruptCopy = true;
    }
    CHECK(foundCorruptCopy);
    fs::remove_all(tmpDir, ec);
}

} // namespace

int main()
{
    auto run = [](const char* name, void (*fn)()) {
        const int prevFail = g_failed;
        fn();
        if (g_failed == prevFail)
        {
            ++g_passed;
            std::printf("[PASS] %s\n", name);
        }
        else
        {
            std::printf("[FAIL] %s\n", name);
        }
    };

    run("GeometryBoxCylinderSpherePolygon", TestGeometryBoxCylinderSpherePolygon);
    run("NudgeShrinkAndSegments", TestNudgeShrinkAndSegments);
    run("MirrorZoneAllShapes", TestMirrorZoneAllShapes);
    run("RayIntersectAllShapes", TestRayIntersectAllShapes);
    run("SpatialZoneIndex", TestSpatialZoneIndex);
    run("PriorityExclusionAndLoadoutResolution", TestPriorityExclusionAndLoadoutResolution);
    run("OneWayEvaluatorTransitions", TestOneWayEvaluatorTransitions);
    run("ConditionEngineAllRules", TestConditionEngineAllRules);
    run("ZoneLinksCycleAndTimedRevert", TestZoneLinksCycleAndTimedRevert);
    run("RaceEngineAndValidator", TestRaceEngineAndValidator);
    run("JsonUtf8PartialAndRoundTrip", TestJsonUtf8PartialAndRoundTrip);
    run("ZoneStoreLifecycle", TestZoneStoreLifecycle);
    run("Faz2FeaturesAndSafety", TestFaz2FeaturesAndSafety);

    std::printf("\nSummary: %d passed, %d failed\n", g_passed, g_failed);
    if (g_failed == 0)
        std::printf("ALL TESTS PASSED\n");
    return g_failed == 0 ? 0 : 1;
}
