# reG2 NYC 1999 engine

A fork of [reG2](https://github.com/reG2-project/reG2), the native port of GTA2 built from the
[gta2_re](https://github.com/CriminalRETeam/gta2_re) decompilation. It carries the engine changes made for
**GTA2 NYC 1999**, a mod that gives the game's Downtown district a high-resolution, New York look.

This repository is **only the engine**. It contains no GTA2 files and none of the mod's art. The default branch is
`nyc1999`; `main` follows upstream reG2.

> [!NOTE]
> The fork has no releases. Build it yourself (see below), or take the stock game from
> [reG2's releases](https://github.com/reG2-project/reG2/releases). For what reG2 itself is and does (platforms,
> options, multiplayer, saves), read the [upstream README](https://github.com/reG2-project/reG2#readme).

## What this fork adds

Everything is a setting in the game's registry file (`gta2_registry.ini`). **A new profile, or an older one the first time this build opens it, gets all of them on**
(HD GROUND stays off), and the dusk window and night tint of the mod's look set. A setting the profile already holds is
never changed, and one you switch off stays off. With all of them off the game runs as upstream reG2 does. Two extra
options pages, **NYC1999 LOOK** and **NYC1999 EFFECTS**, in the title and pause menus, switch them on and off live.

| Patch | Menu entry | Key |
|---|---|---|
| Mod content: maps, styles, text and title art read from `data\nyc1999` over the game's own files | NYC1999 ART | `mod_nyc1999_art` |
| Car headlight colours, police light bars and sirens from `car_lights.ini` | CAR LIGHTS | `port_car_lights_ini` |
| Overcast dusk window and night tint | NYC DUSK | `day_dusk_start`, `day_dusk_end`, `day_night_tint` |
| Street lamps light the ground below them | LAMP FALLOFF | `gl_lamp_hemisphere` |
| High-resolution sprite and tile packs, with paint recolouring, HD pedestrians, smoke and skid colours | HD TEXTURES | `gl_hires_textures` |
| Lit windows and signs (emissive masks) | GLOWING WINDOWS | `gl_emissive` |
| Light thrown by the glowing windows | WINDOW LIGHT | `gl_emissive_lights` |
| Paint and glass specular on cars | CAR GLOSS | `gl_sprite_specular` |
| Daytime car reflections | DAY REFLECTIONS | `gl_day_reflections` |
| Skinnable minimap bezel | NYC1999 MINIMAP | `port_minimap_custom` |
| Car name at the bottom of the screen, backdrop behind the mission brief | CAR NAME AT BOTTOM, BRIEF BACKDROP | `hud_carname_bottom`, `hud_brief_backdrop` |
| In-between frames for walking pedestrians and the player, a slow standing series with an occasional fidget, weapon-specific standing poses and a draw animation | SMOOTH WALKING | `gl_ped_inbetweens` |
| Sun shadows cast by the block grid, with the season | SUN SHADOWS, SUN STRENGTH, SEASON | `gl_sun_shadows`, `gl_sun_strength`, `gl_sun_day_of_year` |
| Sprite shadows that follow the sun | SHADOWS FOLLOW SUN | `gl_sprite_sun_shadows` |
| Gibs, also for kills by cars | GIBS, GIBS BY CARS | `gibs`, `gibs_car` |
| Wet blood pools and tyre tracks with a sun glint | WET BLOOD | `gl_wet_blood` |
| HD GROUND, a switch between two sets of HD ground tiles | HD GROUND | `gl_hires_ground_set` |

The changes are in `port/` (renderer, lighting, day and night, settings and menus) with small hooks in `Source/`
(`sprite.cpp`, `Hud.cpp`, `Ped.cpp`, `char.cpp` and a few more). The commit history has one commit per step.

## Build

The fork builds the way reG2 does. See [`port/README.md`](port/README.md) for every platform, and
`port/packaging/` for the scripts. The Windows x64 build, cross-compiled with llvm-mingw (on Linux or in WSL2):

```sh
W=$HOME/reg2_work
GTA2_COMMIT=$(git rev-parse HEAD) sh port/packaging/ci.sh mingw64 $W
# the result: $W/out/reG2-windows-x64.zip
```

`ci.sh` downloads and checks the dependencies on the first run (about 30 minutes). macOS and Linux builds use the
same scripts: `deps.sh` and `build.sh`, as in the upstream workflows.

## Run

You need your own copy of GTA2 for PC; the free 2004 release works. Put `reg2.exe` next to the game's `data` folder,
or point `GTA2_DIR` at it. The mod's art goes in `data\nyc1999`; without it, the options above that need art do
nothing.

## Multiplayer

The netcode is unchanged from upstream. Everyone in a game needs the same build and the same game data, so a game
with this fork's build does not match stock reG2. GIBS, GIBS BY CARS, NYC DUSK, SEASON, SUN SHADOWS, SUN STRENGTH and
SHADOWS FOLLOW SUN are greyed out in a network game.

## Credits and licence

- [reG2](https://github.com/reG2-project/reG2) by the reG2 contributors, and the game code from
  [gta2_re](https://github.com/CriminalRETeam/gta2_re) by the CriminalRETeam. All credit for the base goes to them.
- Third-party code keeps its own licences: [`port/README.md`](port/README.md), `port/3rdParty/`.

The port's own code (`port/`) and the workflows (`.github/`) are under the
[GNU AGPL 3.0 or later](port/LICENSE), and so are the changes in this fork. If you share or host a modified version,
share its source too, and keep the "Based on reG2" attribution ([`port/NOTICE`](port/NOTICE)). The game code in
`Source/` comes from gta2_re, which has no licence, and is not ours to license.

Grand Theft Auto and GTA2 are trademarks of Take-Two Interactive. Not affiliated with Rockstar Games or Take-Two.
No game data included.
