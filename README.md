# reG2 — Y2K Madness engine

A fork of [reG2](https://github.com/reG2-project/reG2), the native port of GTA2 built from the
[gta2_re](https://github.com/CriminalRETeam/gta2_re) decompilation. It carries the engine changes made for
**GTA2: Y2K Madness**, a high-resolution restyle of GTA2 across Downtown, Residential and Industrial.

This repository is **only the engine**. It contains no GTA2 files and none of the mod's art. The repository has a
single branch, `y2k-madness` (based on upstream reG2 `v0.10.1`).

> [!NOTE]
> The fork has no releases. Build it yourself (see below), or take the stock game from
> [reG2's releases](https://github.com/reG2-project/reG2/releases). For what reG2 itself is and does (platforms,
> options, multiplayer, saves), read the [upstream README](https://github.com/reG2-project/reG2#readme).

## Screenshots

Downtown with every Y2K Madness setting on. Captured from the game, at 1080p.

| | |
|---|---|
| ![Downtown at noon](docs/images/y2k_madness/noon.jpg) | ![Downtown at dusk](docs/images/y2k_madness/dusk.jpg) |
| Noon | Dusk, the lamps and windows come on |
| ![Downtown at night](docs/images/y2k_madness/night.jpg) | ![Downtown at dawn](docs/images/y2k_madness/dawn.jpg) |
| Night: headlights and lit windows | Dawn |

**One street through the day**, from midnight to 22:00:

![The same street from midnight to 22:00](docs/images/y2k_madness/daynight.gif)

**Weapons** (a [MP4 with the whole screen](docs/images/y2k_madness/weapons.mp4)):

![A shoot-out on the pavement](docs/images/y2k_madness/weapons.gif)

## What this fork adds

Everything is a setting in the game's registry file (`gta2_registry.ini`), and every one has an entry on two extra
options pages, **Y2K MADNESS LOOK** and **Y2K MADNESS EFFECTS**, in the title and pause menus. They switch live, during a level
(Y2K MADNESS ART from the next level). With all of them off the game runs as upstream reG2 does.

**On a first start most of them are on**, with the mod's dusk and night tint; an older profile gets the same the first
time this build opens it. A setting the profile already holds is never changed, and one you switch off stays off. The
newest ones wait for you: BLOOD SKIDS, SHATTERED GLASS, SUN ON CARS and SPORTS CARS start off, GORE LEVEL at 0 and REFLECTIONS on
CLASSIC. **Y2K MADNESS LOOK**, the entry at the top of the first page, set to ON gives the mod's whole look (skids and glass
on, GORE LEVEL 1, REFLECTIONS FULL, SPORTS CARS NORMAL). It reads CUSTOM until then.

| Patch | Menu entry | Key |
|---|---|---|
| Mod content: maps, styles, text and title art read from `data\y2k_madness` over the game's own files | Y2K MADNESS ART | `mod_y2k_madness_art` |
| Car headlight colours, police light bars, sirens and HD lit car lamp overlays glowing by night from `car_lights.ini` | CAR LIGHTS | `port_car_lights_ini` |
| Overcast dusk window and night tint | Y2K DUSK | `day_dusk_start`, `day_dusk_end`, `day_night_tint` |
| Street lamps light the ground below them | LAMP FALLOFF | `gl_lamp_hemisphere` |
| High-resolution sprite, tile and 3× HD frontend background/menu font (`data\hires\frontend`, `data\hires\<style>`) overrides, with paint recolouring, HD pedestrians, smoke and skid colours | HD TEXTURES | `gl_hires_textures` |
| Lit windows and signs (emissive masks) | GLOWING WINDOWS | `gl_emissive` |
| Light thrown by the glowing windows | WINDOW LIGHT | `gl_emissive_lights` |
| Paint and glass specular on cars | CAR GLOSS | `gl_sprite_specular` |
| Car reflections: CLASSIC mirrors the sky by day, FULL the hour's sky, the sun, the walls around the car and the lights at night | REFLECTIONS (OFF, CLASSIC, FULL) | `gl_reflections_mode`, `gl_day_reflections` |
| The sun's highlight on paint, glass and chrome, not in a building's shade; FULL reflections include it | SUN ON CARS | `gl_sun_glint` |
| Skinnable minimap bezel | Y2K MADNESS MINIMAP | `port_minimap_custom` |
| Car name at the bottom of the screen, backdrop behind the mission brief | CAR NAME AT BOTTOM, BRIEF BACKDROP | `hud_carname_bottom`, `hud_brief_backdrop` |
| In-between frames for walking pedestrians and the player, a slow standing series with an occasional fidget, punching animations, weapon-specific standing poses and a draw animation | SMOOTH WALKING | `gl_ped_inbetweens` |
| Sun shadows cast by the block grid, with the season | SUN SHADOWS, SUN STRENGTH, SEASON | `gl_sun_shadows`, `gl_sun_strength`, `gl_sun_day_of_year` |
| Sprite shadows that follow the sun | SHADOWS FOLLOW SUN | `gl_sprite_sun_shadows` |
| Gibs, also for kills by fast cars (a slower one leaves the body whole); from GORE LEVEL 1 chunks of meat that fly, bounce and bleed, at 3 a shotgun tears a piece out | GIBS, GIBS BY CARS | `gibs`, `gibs_car` |
| More blood. 1: splatter flies the way the hit went, bursts and soaks in. 2: also spreading pools and trails behind the wounded. 3: also blood that runs down walls and spills at their foot, and blood on peds | GORE LEVEL (0 to 3) | `gl_gore_level` |
| Tyres that ran through blood, or over someone, paint red tracks until they run dry | BLOOD SKIDS | `gl_blood_skids` |
| Fresh blood with a dull sheen that dries dark | WET BLOOD | `gl_wet_blood` |
| How strong that sheen is | WET LOOK (0 to 100) | `gl_wet_blood_strength` |
| Shot car windows get ragged holes and cracks, then shatter after 3 to 5 bullets, with falling glass and a sound | SHATTERED GLASS | `gl_shattered_glass` |
| Switch between the NEW and PREVIOUS sets of Downtown HD ground tiles (needs HD TEXTURES) | HD GROUND | `gl_hires_ground_set` |
| Twenty extra period sports cars (models 88–107, ten per district) in traffic; off during replay recording; saves missing a car degrade cleanly when Y2K MADNESS ART is off | SPORTS CARS (OFF, RARE, NORMAL, MANY) | `mod_sports_cars` |

It also loads 3× HD (1920×1440) PNG frontend background overrides from `data\hires\frontend\` (with expanded logo cover
and clipped credits), 3× HD palette-remapped `fstyle` font atlases from `data\hires\<style>\`, and large ground photos
with container shops — optimised with the `GroundAt()` plain-ground fast path (`MarkPlainGround()`), split
pure/const/plain/full ground shaders, R8 and 1×1 uniform ground masks, isotropic `textureLod` sampling, and desktop GL
BC1 (S3TC) compression for the ground photo array with RGBA8 fallback.

The changes are in `port/` (renderer, lighting, day and night, settings and menus) with small hooks in `Source/`
(`sprite.cpp`, `Hud.cpp`, `Ped.cpp`, `char.cpp` and a few more). The commit history has one commit per step.

## Install

> [!NOTE]
> The mod lives in [konadinho/g2re_ny_hd_mod](https://github.com/konadinho/g2re_ny_hd_mod) (branch `main`). That
> repository is private for now and will be public soon; until then you need access to it.

The mod's repository has the art, the scripts and the full install guide (Windows 10 or later, 64-bit). In short:

1. **Get the game and the mod.** Follow *Install GTA2 (freeware) and reG2* in the
   [mod's README](https://github.com/konadinho/g2re_ny_hd_mod/blob/main/README.md): download the free GTA2
   release (with its checksum), clone the mod (`git clone https://github.com/konadinho/g2re_ny_hd_mod.git`,
   Git LFS needed) and fill the game folder with `scripts\sync.py --target full`.
2. **Get this engine.** Build it (see [Build](#build) below, or the mod's *Build the patched engine*) and unzip the
   result over the stock reG2 folder, or into `tools\reg2-fork\reG2-windows-x64`.
3. **Start it** with `GTA2_DIR` set to the game folder, e.g. `$env:GTA2_DIR = "C:\gta2_y2k_madness\game\reg2-data"`
   and then `reg2.exe`.
4. Open **Y2K MADNESS LOOK** in OPTIONS and set its first entry to ON for the whole look. Switch single parts on and off
   there and on **Y2K MADNESS EFFECTS**.

**Tips**

- The first start may take longer than the next ones.
- Saves and settings stay in the game folder (`gta2_registry.ini`, `player\`).
- If it runs slowly, turn off, in this order: SUN SHADOWS, SHADOWS FOLLOW SUN, WINDOW LIGHT, REFLECTIONS.
  The **Y2K MADNESS LOOK** entry at the top of the first page sets everything at once.
- A greyed entry needs another one: BLOOD SKIDS needs BLOOD EFFECTS and GORE LEVEL needs BLOOD (both on the GAME page),
  WET LOOK needs WET BLOOD, HD GROUND and SHATTERED GLASS need HD TEXTURES, REFLECTIONS and SUN ON CARS need CAR GLOSS,
  SPORTS CARS needs Y2K MADNESS ART.
- Nothing shows the mod's art? Check Y2K MADNESS ART is on, and that `data\y2k_madness` exists in the game folder.
- A pad, mouse and keyboard all work, as in reG2.
- macOS and Linux: build the engine from source. The mod's data folder is the same.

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
or point `GTA2_DIR` at it. The mod's art goes in `data\y2k_madness`; without it, the options above that need art do
nothing.

## Multiplayer

The netcode is unchanged from upstream. Everyone in a game needs the same build and the same game data, so a game
with this fork's build does not match stock reG2. GIBS, GIBS BY CARS, Y2K DUSK, SEASON, SUN SHADOWS, SUN STRENGTH,
SHADOWS FOLLOW SUN and SPORTS CARS are greyed out in a network game.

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
