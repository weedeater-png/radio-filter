# RadioFilter

A [ViceHook](https://github.com/0x000NULL/vicehook) ASI plugin for **Grand Theft Auto VI (1.0.2.1)** that filters out in-game radio commercials, DJ banter, news, weather, and station IDs directly inside the engine's radio scheduler — without breaking talk-only stations.

---

## Features

- **Granular Category Toggles:** Independently filter **Commercials**, **DJ Banter**, **News**, **Weather**, and **Station IDs / Jingles** (Commercials, DJ Banter, and News are blocked by default).
- **Pure Music Mode:** Optional toggle that blocks all non-music segments on stations that have music tracks.
- **Talk Radio Safe:** Automatically checks whether a station has music or other allowed categories before blocking, so talk-only stations are never silenced or soft-locked.
- **Auto-Skip Blocked Tracks:** If you tune into a station that is already mid-commercial or mid-segment (or toggle a filter on mid-track), automatically skips forward (`SKIP_RADIO_FORWARD`) with built-in rate limiting and retry guards.
- **Diagnostics & Manual Skip:** Includes ViceMenu actions to skip the current track on demand, inspect the active station/category and block counters, or dump all discovered radio track categories to `ViceHook.log`.
- **Hot-Reload Safe & Persistent:** Automatically saves preferences to `RadioFilter.ini` and cleanly removes its scheduler hooks on unload.

---

## Requirements

- **Game Build:** GTA VI Xbox Series `1.0.2.1`
- **Mod Loader:** [ViceHook](https://github.com/0x000NULL/vicehook) `0.31.0+` (uses `getGameBase`, `hookInstall`, `hookRemove`, `unloadHandlerRegister`, `radioStationNow`, `AUDIO` natives, and ViceMenu)

---

## Installation

1. Copy `RadioFilter.asi` into your ViceHook `mods\` directory.
2. Launch the game (or **Hot Reload** plugins in ViceMenu).
3. Open ViceMenu (`F4` or `RB + D-pad Right`) → **Plugins** → **Radio Filter**.

---

## Configuration

Settings are created and saved automatically next to the plugin in `RadioFilter.ini`:

```ini
[RadioFilter]
enabled = 1
block_commercials = 1
block_dj_banter = 1
block_news = 1
block_weather = 0
block_station_ids = 0
pure_music_mode = 0
auto_skip_current = 1
```

### ViceMenu Options

| Option | Default | Description |
| :--- | :--- | :--- |
| **Enabled** | `On` | Master toggle for all radio filtering and auto-skipping. |
| **Block Commercials** | `On` | Blocks adverts, commercial breaks, and advert intro/outro transitions. |
| **Block DJ Banter** | `On` | Blocks DJ chatter, solos, music beds, callers, and time-of-day announcements on stations that have music. |
| **Block News** | `On` | Blocks news bulletins, mission/breaking news, news intros/outros, traffic, and the engine's runtime news category. |
| **Block Weather** | `Off` | Blocks weather reports and weather transitions. |
| **Block Station IDs / Jingles** | `Off` | Blocks station idents, jingles, promos, stings, and bumpers. |
| **Pure Music Mode (Music Only)** | `Off` | Blocks every non-music category on stations that carry `radio_track_category_music`. |
| **Auto-Skip Current Blocked Track** | `On` | Automatically skips forward if the currently tuned station is playing a blocked category. |
| **Skip Current Track Now** | Action | Immediately skips the active vehicle radio track forward. |
| **Inspect Current Station & Track** | Action | Displays a HUD notification and logs the current station, track category, and live block/redirect/skip counters. |
| **Dump All Radio Categories to Log** | Action | Enumerates global, per-station, and runtime-observed radio category hashes into `ViceHook.log`. |
| **Reset Defaults** | Action | Restores all toggles to their defaults and saves `RadioFilter.ini`. |

---

## How It Works

`RadioFilter` hooks two core radio scheduler functions in `game_scarlett_master.exe` (`1.0.2.1`) using verified 20-byte prologues:

1. **Candidate Filtering (`CanStationPlayCategory`):** Intercepts category eligibility checks as the scheduler evaluates what to queue next. If the candidate `RadioTrackCategory` hash matches an active filter (and the station has music or another allowed category), returns `0` so the scheduler skips it natively.
2. **Forced-Category & Bypass Protection (`ChooseNextCategory`):** Clears the station's `forceAdvert` flag (`+0x651`) when commercials are blocked, clears `forcedNextCategory` (`+0x368`) if it points to a blocked category, and redirects any blocked return value back to the cached `radio_track_category_music` object on music stations.
3. **Runtime News Detection:** Resolves the engine's live news category via its internal getter in addition to static `radio_track_category_*` JOAAT hashes.
4. **Script-Thread Auto-Skip:** Polls the player's current radio slot every `250 ms` when inside a vehicle with a radio (and not retuning). If the active slot's category is blocked, triggers `AUDIO::SKIP_RADIO_FORWARD()` with a `1.5 s` cooldown and a 5-attempt consecutive guard.

---

## Building from Source

### Prerequisites

- Windows x64
- Visual Studio 2022 (MSVC x64 C++17 toolset)
- CMake `3.21+`
- ViceHook `0.31.0+` SDK (`inc/` and `ViceHook.lib`)

### Build Commands

```powershell
cmake -S . -B build -A x64 `
  -DVICEHOOK_INC="C:/path/to/ViceHook/SDK/inc" `
  -DVICEHOOK_LIB="C:/path/to/ViceHook/SDK/lib/ViceHook.lib"

cmake --build build --config Release
```

The compiled plugin will be output to `build\Release\RadioFilter.asi`.

---

## License

Licensed under the GNU General Public License v3.0 — see [LICENSE.txt](LICENSE.txt) for details.
