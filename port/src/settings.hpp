// Modified for Y2K Madness (2026-12-17).
// The settings both option menus show (frontend pages and in-game pause menu): their names, the
// text of their values, and changing them (stored in the registry, applied at once where possible).
#pragma once

#include "types.hpp"
#include <stddef.h>

namespace PortSettings
{
enum Id
{
    kSfxVolume,
    kMusicVolume,
    k3dSound,
    kTextSpeed,
    kLanguage,
    kFullScreen,
    kBrightness,
    kLighting,
    kExplodingScores,
    kFrameLimit,
    kTrueColour,
    kBloom,
    kPerPixelLighting,
    kHeadlights,
    kVsync,
    kDisplayMode,
    kZoom,
    kHudScale,
    kSafeArea,
    kLightEffects,
    kTextureFilter,
    kAntiAliasing,
    kShadows,
    kPreset,
    kDayLength,
    kStartTime,
    kClock,
    kControls,
    kAimCamera,
    kStrafeAnimation,
    kVibration,
    kBlood,
    kUpdateCheck,
    kShowFps,
    kAutosave,
    kRetry,
    kKfRespawn,
    kInfiniteLives,
    kAmbientOcclusion,
    kFireEffects,
    kCrosshair,
    kMinimap,
    kMinimapOnly,
    kMinimapSkin,
    kCarCamera,
    kCarZoom,
    kTouchControls,
    kTouchSize,
    kTouchOpacity,
    kAspectRatio,
    kGunEffects,
    kBloodEffects,
    kSunShadows,
    kSpriteSunShadows,
    kGibs,
    kGibsByCars,
    kWetBlood,
    // Y2K MADNESS LOOK and Y2K MADNESS EFFECTS: the mod's own changes. kY2kLook and kY2kDusk set several keys at once.
    kY2kLook,
    kY2kHdTextures,
    kY2kGlowWindows,
    kY2kWindowLight,
    kY2kCarGloss,
    kY2kDayReflections,
    kY2kCarLights,
    kY2kSmoothWalking,
    kY2kDusk,
    kY2kLampFalloff,
    kY2kSunStrength,
    kY2kSeason,
    kY2kMinimap,
    kY2kCarNameBottom,
    kY2kBriefBackdrop,
    kY2kLampMirror, // not built yet: in no page without GTA2_Y2K_LAMP_MIRROR
    kY2kSunOnCars,  // the sun's highlight on cars
    kY2kArt,        // the mod's files in data\y2k_madness (compat/src/crt.cpp)
    kBloodSkids,    // tyres carry blood, and slides through it paint the road (blood_effects.hpp)
    kY2kGroundSet,  // which set of HD ground tiles: the new one or the previous one (data\hires_prev)
    kGoreLevel,     // how much more blood than the game's, 0 to 3 (gore.hpp)
    kWetLook,       // how strong WET BLOOD's sheen is, 0 to 100
    kShatteredGlass, // shot car windows crack, then shatter (glass.hpp)
    kSportsCars,     // how many of the district's sports cars are in the traffic, 0 to 3 (sports.hpp)
    kCount,
    // Group titles in the pages' lists: the settings after one, up to the next, are under it.
    kSavesGroup,
    kDifficultyGroup,
    kTimeOfDayGroup,
    kLightingGroup,
    kImageGroup,
    kScreenGroup,
    kViewGroup,
    kHudGroup,
    kTouchGroup,
    kY2kArtGroup,
    kY2kLightGroup,
    kY2kEffectsGroup,
    kGroupsEnd,
};

// The settings of each options page, in their order, with their group titles.
extern const Id kGameSettings[];
extern const s32 kNumGameSettings;
extern const Id kGraphicsSettings[];
extern const s32 kNumGraphicsSettings;
extern const Id kDisplaySettings[];
extern const s32 kNumDisplaySettings;
extern const Id kSoundSettings[];
extern const s32 kNumSoundSettings;
extern const Id kY2kLookSettings[];
extern const s32 kNumY2kLookSettings;
extern const Id kY2kEffectsSettings[];
extern const s32 kNumY2kEffectsSettings;

// The port's menu texts in the language of the loaded text table, from their English text.
const wchar_t* Translate(const wchar_t* pEnglish);
// The same for a text formatting the number n: its plural form for n where the translation has them.
const wchar_t* TranslatePlural(const wchar_t* pEnglish, s32 n);
// A translated text's length at most (plural forms together); longer ones are cut.
const size_t kMaxText = 200;
// swprintf into pOut, cut to its size.
void Format(wchar_t* pOut, size_t size, const wchar_t* pFormat, ...);

// data\<code>.gxt is there: the 2004 freeware has only English and Spanish.
bool LanguageInstalled(char code);

bool IsGroup(Id id);
// In English, as the key to Translate; a group's title.
const wchar_t* Name(Id id);
// pOut holds kValueLength characters.
const size_t kValueLength = 96;
void Value(Id id, wchar_t* pOut);
// The numeric settings, shown as sliders: false for the others.
bool Range(Id id, s32* pMin, s32* pMax, s32* pValue);
// The setting another one only works with, kCount if none.
Id Requirement(Id id);
// False while the setting's requirement is off: the menu shows it greyed and doesn't change it, and its
// stored value is kept.
bool Enabled(Id id);
// The line saying which file of the mod an Y2K Madness setting lacks, which greys it; NULL if it lacks none.
const wchar_t* Missing(Id id);
// HUD's CAR NAME AT BOTTOM and BRIEF BACKDROP, and the minimap's Y2K Madness art.
bool Y2kCarNameBottom();
bool Y2kBriefBackdrop();
bool Y2kMinimap();
bool Y2kArt();
// Changing the language reloads the text table and lays the frontend's or the HUD's texts out again.
void Change(Id id, s32 delta);

// Car headlight beams, and the other added lights (lights.hpp), with the dusk and pixel lighting.
bool Headlights();
bool LightEffects();
// AMBIENT OCCLUSION (ambient_occlusion.hpp).
bool AmbientOcclusion();
// FIRE EFFECTS: HEAT HAZE (heat_haze.hpp), smoke and embers (fire_smoke.hpp).
bool FireEffects();
// GUN EFFECTS: gun smoke after long bursts and spent casings (gun_fx.hpp).
bool GunEffects();
// BLOOD EFFECTS: blood on cars, bloody tyre tracks and footprints, bullet stains (blood_effects.hpp).
bool BloodEffects();
// BLOOD SKIDS: how much blood a tyre carries sets its track's length, and a slide draws it red; needs BLOOD EFFECTS.
bool BloodSkids();
bool ShatteredGlass();
// SPORTS CARS, 0 to 3: OFF, RARE, NORMAL, MANY.
s32 SportsCars();
// GORE LEVEL, 0 to 3: 0 the game's blood; needs BLOOD.
s32 GoreLevel();
// SUN ON CARS, or REFLECTIONS set to FULL, which has it in it.
bool SunOnCars();
// 0 off, 1 the sky by day (P14), 2 the scene around the car (P22).
s32 Reflections();
// SUN SHADOWS: buildings shade the streets by day, from the clock's sun (day_night.hpp, ambient_occlusion.hpp).
bool SunShadows();
// SHADOWS FOLLOW SUN: by day the soft sprite shadows fall away from the clock's sun (shadows.cpp); needs SHADOWS SOFT.
bool SpriteSunShadows();
// GIBS and GIBS BY CARS: peds come apart in explosions, and run down by cars (gibs.hpp).
bool Gibs();
bool GibsByCars();
// WET BLOOD: fresh pools of blood shine and dry (wet_blood.hpp); needs BLOOD.
bool WetBlood();

// LIGHTING's DAY-NIGHT CYCLE (day_night.hpp), its CYCLE LENGTH in minutes and its START TIME, the hour a
// level starts at (a saved game at its saved hour).
bool DayNightCycle();
s32 DayLength();
s32 StartTime();
// CLOCK: the cycle's hour on the HUD.
bool Clock();

// HUD SCALE: 1 for the original's size.
f32 HudScale();

// MINIMAP: a map of the streets around the player in a corner of the HUD (minimap.hpp).
bool Minimap();
// MINIMAP ONLY: with MINIMAP, the game's arrows round the player hidden, phones and targets on the minimap alone.
bool MinimapOnly();
// MINIMAP STYLE: the minimap's skin, an index of PortMinimap's kSkins (0 the police scanner, 1 the round radar).
s32 MinimapSkin();

// CONTROLS: TWIN STICK moves and aims apart on foot (twin_stick.hpp).
bool TwinStick();
// AIM CAMERA: with TWIN STICK, the view leads along the aim.
bool AimCamera();
// STRAFE ANIMATION: with TWIN STICK, the legs follow the walk rather than the aim.
bool StrafeAnimation();
bool Crosshair();
// VIBRATION: the gamepad shakes as the player is hit, in explosions and in crashes (rumble.hpp).
bool Vibration();

// CHECK FOR UPDATES: the start menu shows a newer release (options_menu.hpp).
bool UpdateCheck();

// SHOW FPS: the frames drawn per second in a corner of the HUD (frame_loop.hpp).
bool ShowFps();

// AUTOSAVE: a save after each job and on quitting, beside the church's (autosave.hpp).
bool Autosave();

// RETRY JOBS: a checkpoint before each job and kill frenzy, to go back to after a failure (retry.hpp).
bool Retry();

// FRENZY RESPAWN: a failed kill frenzy comes back on the map (retry.hpp).
bool KfRespawn();

// INFINITE LIVES: dying costs no life, so no GAME OVER, through the game's do_infinite_lives debug flag.
bool InfiniteLives();
// The flag from the setting or the registry's debug setting, from the latter alone for an attract demo.
void ApplyInfiniteLives(bool demo);

// What the setting does, or its value where that is not plain, on two lines at most under the page; NULL if
// nothing. A setting with help has it for every value.
const wchar_t* Help(Id id);

// TOUCH CONTROLS (touch_controls.hpp): 0 AUTO, shown while the touch screen is the input in use, 1 ON, 2 OFF; their
// SIZE (1 the usual) and OPACITY (0 to 1).
s32 TouchControls();
f32 TouchSize();
f32 TouchOpacity();

// SAFE AREA: the part of the screen's width or height kept clear at each edge, 0 to 0.1.
f32 SafeArea();

// FRAME LIMIT: frames drawn per second, 30 the original's pacing, 0 no limit.
s32 MaxFps();

// The renderer's options from the registry, at start-up.
void ApplyRenderOptions();

// The first start's styles (welcome.hpp), both drawing a frame per screen refresh. CLASSIC: its preset, original
// lighting and controls, church saves only; ENHANCED: its preset, day-night cycle, twin stick, AUTOSAVE, RETRY JOBS,
// FRENZY RESPAWN. INFINITE LIVES off in both.
enum Style
{
    kClassicStyle,
    kEnhancedStyle,
};
void ApplyStyle(Style style);
} // namespace PortSettings
