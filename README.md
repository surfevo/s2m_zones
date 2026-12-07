# S2M Zones (`s2m_zones`)

[![Source2Mod](https://img.shields.io/badge/Source2Mod-Stable%20ABI-blue.svg)](https://github.com/Source2Mod/source2mod-sdk)
[![Language](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](https://en.cppreference.com/w/cpp/20)
[![Game](https://img.shields.io/badge/CS2-Dedicated%20Server-orange.svg)](https://www.counter-strike.net/)
[![GitHub](https://img.shields.io/badge/GitHub-surfevo%2Fs2m__zones-181717.svg?logo=github)](https://github.com/surfevo/s2m_zones)

Standalone, zero-GC **C++20** zone management, in-game drawing studio, gameplay rule engine, game mode framework, and dual public API plugin for **Counter-Strike 2 (Source2Mod)**.

Built purely against the **Source2Mod stable tier ABI** (no raw `KHOOK_*` detours).

> **AI-Assisted Development Note:** This plugin was designed and built with AI assistance (LLMs used for architecture, C++20 implementation, unit test scaffolding, and documentation), then tested and refined in-game.

---

## Screenshots & Media

> Replace the placeholder image paths below by placing your screenshots inside `docs/images/` (or paste GitHub issue/PR image URLs directly).

| Studio & Live Face-Grab | Panorama HUD & Zone Cards |
| :---: | :---: |
| ![Zones Studio & Live Face-Grab](docs/images/zones-studio.png) | ![Panorama HUD & Zone Menus](docs/images/zones-hud.png) |
| *4-shape aim studio with grid/floor snap & face-grab* | *Hybrid `CustomhudManager_s2m` UI with `CenterHtmlMenu` fallback* |

| Race / Parkour & Modes | Zone Inspector & Validator |
| :---: | :---: |
| ![Race & KOTH Zones](docs/images/zones-modes.png) | ![Zone Inspector & Validator](docs/images/zones-validator.png) |
| *KOTH, Race/Parkour (PB/WR), CTF & 1v1 Duel Queue* | *Aim-based `!zone inspect` & conflict/geometry validator* |

---

## Features

### Shapes & Spatial Indexing
- **4 Zone Shapes:** `Box`, `Cylinder`, `Sphere`, `Polygon` (2D extruded polygon).
- **Spatial Hash Grid:** 512-unit 2D grid (`SpatialZoneIndex`) with priority ordering and **Exclusion** holes.
- **Conditions & Schedules:** Alive counts, round elapsed time, server player count, bomb planted state, warmup-only, score diff, active phase, map layers, and UTC ISO time windows (`activeFromUtc` / `activeUntilUtc`).

### Gameplay Rules & Combat
- **Combat:** `GodMode`, `NoDamageOut`, `NoDamageIn`, `NoDamageDealt`, `NoFallDamage`, `HeadshotOnly`, `KnifeBypassProtection`, `WeaponDamageExceptions`, `DamageMultiplier`, `LifeStealPercent`.
- **Health & Hazard:** Heal/Armor over time with caps, Hazard DoT & Slay-after-seconds.
- **Physics & Movement:** Gravity scale, Speed scale, `NoBlock`, `JumpPad`, Force Fields (`Wind`, `Conveyor`, `Vortex`, `Repulsor`), `IceFloor`, `AutoBhop`, `PreSpeedCap`.
- **Teleport & Respawn:** Zone teleport with optional `PreserveVelocity`, `AutoRespawn` to target zone.
- **Weapons & Projectiles:** `NoBuy`, `NoGrenades`, `NoShoot`, `NoDrop`, `StripWeaponsOnEnter`, `WeaponWhitelist` / `WeaponBlacklist`, `InfiniteAmmo`, `ProjectileBlocker`, `AntiFlash`, `EntityCleaner`.
- **Access & Capacity:** Team filter (`All`/`T`/`CT`), `BlockEntry`, `BlockBelowPlayers`, **One-Way Barrier** (`None` / `AllowExitOnly` / `AllowEnterOnly`), `MaxPlayers` + overflow `Queue`, `AntiCamp` (`Warn` / `Damage` / `Slay` / `Push`).
- **Appearance & Audio:** `Stealth`, `TrueStealth`, `Glow`, `PlayerScale`, `ScreenFade` (`UM_Fade`), `AmbientSound`, `VoiceMode` (`MuteAll` / `ZoneOnly`), `EmitterParticle`, `RadarHidden`.
- **Game Modes:** KOTH Capture, Economy Yield, Race/Parkour (Start/Checkpoint/Finish, Ghost Trail, PB/WR leaderboard), CTF flag zones, 1v1 Duel Queue (`!duel`), `CustomSpawns`, `!stuck` / `!unstuck`.
- **Zone Loadout:** Give weapons/HP/armor/helmet on enter and optionally restore previous loadout on exit.
- **Mini Zone Links:** Chain triggers (`OnEnter`, `OnExit`, `OnCaptureT`, `OnCaptureCT`) to actions (`Enable`, `Disable`, `Toggle`, `TimedEnable`, `TimedDisable`, `SetColor`, `ToggleBlockEntry`).

### In-Game Studio & QoL
- **4-Shape Aim Studio** with grid snap, **Floor Snap**, and **Live Face-Grab** (stretch individual faces in real time).
- **Zone Inspector:** `!zone inspect` / `!zone look` opens the aimed zone directly.
- **Admin Test Mode:** Toggle rule bypass while testing zones live.
- **Mirror Zone:** Mirror zones across X/Y axes (swaps `T <-> CT`).
- **Zone Validator:** Detects rule conflicts, broken link/target IDs, degenerate geometry, and beam budget overruns.
- **Workflow Safety:** Presets (`configs/presets/*.json`), **Draft Mode** + auto-save, **Undo/Redo** (up to 50 steps), **Trash Bin** restore, **Backups** rollback, and **Map Profiles**.
- **Hybrid UI:** Uses `CustomhudManager_s2m` (`HudMenu`, cards, toasts, progress bars, timers, countdowns, prompts) when installed and falls back automatically to `CenterHtmlMenu` + Chat. Players can toggle HUD overlays via `!zonehud` (saved with `ISource2ModCookies`).

---

## Installation

1. Download the latest release archive for Linux or Windows from [GitHub Releases](https://github.com/surfevo/s2m_zones/releases) (or build from source below).
2. Extract the `addons/` folder into your CS2 server's `game/csgo/` directory.
3. *(Optional)* Install `CustomhudManager_s2m` if you want Panorama HUD menus and zone cards; otherwise `CenterHtmlMenu` + Chat is used automatically.
4. Configure `zones.admin`, `zones.builder`, and `zones.bypass` in your Source2Mod `permissions.json`.
5. Restart the server or load the plugin, then open the studio in-game with `!zones`.

---

## Commands & Permissions

### Admin / Builder Commands
Aliases: `!zones`, `!zone`, `!zn`, `!bolge`, console `s2m_zones` / `sm_zones` / `zones`

| Command | Description |
| --- | --- |
| `!zones` | Open the Zones Studio main menu |
| `!zones draw <box\|cyl\|sphere\|poly> [name]` | Start aim-based zone drawing |
| `!zones quickbox [name]` | Create a quick 192x192 box around you |
| `!zones grab <idOrName>` | Start Live Face-Grab on a zone |
| `!zones inspect` / `look` | Inspect and open the zone you are aiming at |
| `!zones mirror <idOrName> [x\|y] [origin]` | Mirror a zone across X or Y axis |
| `!zones list` | List zones on the current map |
| `!zones tp <idOrName>` | Teleport to a zone |
| `!zones toggle <idOrName>` | Enable or disable a zone |
| `!zones del <idOrName>` | Delete a zone (moves to Undo & Trash) |
| `!zones validate` | Run Zone Validator on the current map |
| `!zones draft [on\|publish\|discard\|restore]` | Manage staged Draft mode |
| `!zones undo` / `redo` | Undo or redo the last edit |
| `!zones trash` / `restore <trashId>` | List or restore deleted zones |
| `!zones profile [name]` | Show or switch active map profile |
| `!zones preset <zone> <presetId>` | Apply a preset to an existing zone |
| `!zones testmode` | Toggle Admin Test Mode (bypass rules) |
| `!zones floorsnap` | Toggle Floor Snap |
| `!zones borders` | Toggle persistent zone borders |
| `!zones guest <player> [off]` | Grant/revoke temporary Guest Builder access |
| `!zones clean` | Clean ground items inside `EntityCleaner` zones |
| `!zones reload` | Reload config, presets, and current map |
| `!zones diag` | Print live diagnostics (map, profile, zones, beams) |

### Player Commands
| Command | Description |
| --- | --- |
| `!stuck` / `!unstuck` | Escape if stuck inside a zone or geometry |
| `!duel` / `!duello` | Join or leave the 1v1 Duel Queue |
| `!zonehud` | Toggle `s2m_zones` Panorama HUD overlays |
| `!ztop [course]` / `!pb [course]` | View Race/Parkour top records |

### Permissions
- `zones.admin` — Full zone, reload, and guest builder management.
- `zones.builder` — Zone studio & editing access.
- `zones.bypass` — Bypass entry blocks and zone restrictions.

---

## Directory Structure

```text
s2m_zones/
├── CMakeLists.txt
├── configs/
│   ├── config.json
│   └── presets/
│       ├── aim_barrier.json
│       ├── arena_loadout.json
│       ├── hazard_zone.json
│       ├── safezone.json
│       └── surf_zone.json
├── public/
│   ├── s2m_zones_api.h            # C++ interface ("S2MZonesAPI001")
│   └── scripting/
│       └── s2m_zones.inc          # SourcePawn natives & forwards
├── src/
│   ├── api/                       # C++ IZonesAPI & SourcePawn natives
│   ├── core/                      # Pure C++20 geometry, spatial index, rules, JSON, validator
│   ├── runtime/                   # Engine, combat hooks, push, loadout, renderer, modes
│   ├── storage/                   # Map JSON persistence, draft, undo/redo, trash, backups
│   ├── studio/                    # Aim tracer & interactive drawing studio
│   ├── ui/                        # HudBridge, ZoneMenus, CommandHandler
│   └── plugin.{h,cpp}             # Source2Mod plugin entrypoint
├── tests/
│   └── test_zones_core.cpp        # Standalone pure C++20 unit tests
└── translations/
    └── s2m_zones.phrases.json     # TR & EN translations
```

---

## Building

### Prerequisites
- CMake 3.18+
- C++20 compiler (MSVC 2022 / Clang / GCC)
- [Source2Mod SDK](https://github.com/Source2Mod/source2mod-sdk) (resolved via `SOURCE2MOD_SDK` env var, `vendor/source2mod-sdk`, or CMake `FetchContent`)
- Optional: `CustomhudManager_s2m` (`ICustomhudManager.h`) for Panorama HUD menus & cards

### Build Plugin & Unit Tests
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target s2m_zones s2m_zones_tests
```

Run the standalone core tests (no CS2 server required):
```bash
./build/s2m_zones_tests
```

---

## Public API

### C++ (`public/s2m_zones_api.h`)
Query `S2MZonesAPI001` (`IZonesAPI*`) via `GET_SOURCE2MOD_IFACE` in `OnAllSource2ModPluginsLoaded()`:
- `IsPlayerInZone`, `GetPlayerPrimaryZone`, `GetPlayerZonesCount`, `GetPlayerZoneAt`, `GetPlayersInZone`
- `HasZoneFlag`, `GetPlayerCallout`
- `SetZoneEnabled`, `CreateTransientBoxZone`, `RemoveTransientZone`
- `RegisterListener` / `UnregisterListener` (`IZonesListener`: enter, exit, block, capture, map load)

### SourcePawn (`public/scripting/s2m_zones.inc`)
Includes `Zones_IsPlayerInZone`, `Zones_GetPlayerPrimaryZone`, `Zones_HasFlag`, `Zones_GetPlayerCallout`, `Zones_GetPlayersInZone`, `Zones_SetZoneEnabled`, `Zones_CreateTransientBox`, `Zones_RemoveTransient`, and forwards `Zones_OnPlayerEntered`, `Zones_OnPlayerExited`, `Zones_OnPlayerBlocked`, `Zones_OnZoneCaptured`, `Zones_OnMapLoaded`.
