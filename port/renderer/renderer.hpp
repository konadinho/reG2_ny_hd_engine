// Modified for Y2K Madness (2026-12-16).
// Backend interface between the gbh_* layer (render DLL) and the OpenGL core (video DLL).
// Both sides are built by the same compiler, so a plain virtual interface is safe across the DLLs.
#pragma once

#include "gta2_api.hpp"

struct RVertex
{
    f32 x, y;  // logical screen pixels
    f32 rhw;   // 1/w, used for perspective correct interpolation
    u32 rgba;  // bytes in memory: r, g, b, a
    f32 u, v;  // normalised texture coordinates
    // Per pixel lighting only (lit != 0): world position (also for ao), colour before lighting, shade 0..1.
    f32 wx, wy, wz;
    u32 unlit;
    f32 shade;
    f32 lit;
    // Ambient occlusion (SetOcclusion) at the world position, wx, wy, wz: the share of the colour it darkens,
    // 0 for none. With per pixel lighting, any value above 0 lets the shader split the light itself. Above 0 also
    // marks a draw with world positions for SUN SHADOWS (1 with ambient occlusion off).
    f32 ao;
    // Per pixel lighting: the lights that can reach the primitive, at most 8, each its index + 1 in a byte, 0 ending
    // the list; lights[0] ~0u for more (the shader's light grid then).
    u32 lights[2];
    f32 layer; // set by the backend: the texture's layer in its array
    f32 face;  // set by the backend: the triangle's axis for ambient occlusion (GLRenderer::DrawTriangles)
};

// Optional enhancements; all off is the faithful renderer.
struct RenderOptions
{
    bool mTrueColour = false;       // 8-bit palette colours and an RGBA8 target
    f32 mBloom = 0.0f;              // 0..1, glow from additive draws
    bool mPerPixelLighting = false; // gbh_AddLight lights evaluated per fragment
    s32 mTextureFilter = 0;         // 0 bilinear, 1 trilinear, 2 anisotropic, 3 nearest (pixelated), 4 sharp bilinear
    s32 mMsaa = 0;                  // samples per pixel of the render target, 0 or 1 for none
    bool mSoftShadows = false;      // sprite shadows with soft edges, overlaps darkened once
    bool mEmissive = false;         // emissive masks on texture unit 7 lit by night factor (P5)
    bool mSpriteSpecular = false;   // per-sprite gloss masks on unit 8 + specular & sky sheen (P6)
    bool mDayReflections = false;   // daytime equirectangular car reflections via _n.png + env/day.png (P14)
    bool mFullReflections = false;  // with it, cars mirror the hour's sky and the walls and lights around them (P22)
    bool mSunGlint = false;         // the sun on cars' paint and glass, by their _gloss.png and _n.png (P19)
    bool mWetBlood = false;         // wet blood pools: sprite_NNNN_wet.png and _wet_n.png stand in for _gloss.png and _n.png (P18)
    f32 mWetLook = 1.0f;            // WET LOOK: how strong wet blood's sheen is, 1 at the setting's 25 (P18b)
    u32 mGeneration = 0;            // bumped on every change
    // The draws that need sprites' normal maps.
    bool Normals() const { return mDayReflections || mSunGlint; }
    bool Mipmaps() const { return mTextureFilter == 1 || mTextureFilter == 2; }
};

// A light as the original's LightVertex uses it (already filtered to active lights).
struct RLight
{
    f32 x, y, z;
    f32 radius;
    f32 ceiling; // the height its light fades out above
    f32 r, g, b; // colour times brightness
    f32 dx, dy;              // a beam's direction on the ground
    f32 width, beam;         // a beam's gaussian sigma at the lamp, and 1 for a beam, 0 for a point light
};

enum RenderStateBits
{
    RS_BLEND_ALPHA = 1 << 1,  // src_alpha, 1 - src_alpha
    RS_BLEND_ADD = 1 << 2,    // additive
    RS_FILTER_LINEAR = 1 << 3,
    RS_NO_TEXTURE = 1 << 4,
    RS_PIXEL_EXACT = 1 << 5,  // no D3D pixel centre offset: integer quads copy texels 1:1 (DirectDraw blits)
    // Soft shadow (mSoftShadows): texture alpha blurred by the vertex red channel (texels * 32), times the vertex
    // alpha, into a shadow mask that FinishFrame applies; what is drawn later over it lightens the mask.
    RS_SHADOW = 1 << 6,
    RS_TEXELS = 1 << 7, // magnified as blocks of texels, without the menus' smooth edges
};

// Mip levels to build for a texture: none, or averaged with or without regard to transparent texels.
enum RMipmaps
{
    RMIP_NONE,
    RMIP_OPAQUE, // drawn without blending: every texel counts
    RMIP_ALPHA,  // blended: transparent texels lend no colour
};

// HEAT HAZE over the flames drawn with AddHeat: the ground's texel grid in logical pixels (a texel's size and the
// world texel at the screen's top left), seconds, the offset's amplitude and the ripples' size in ground texels,
// how often they change (Hz), and how far the heat rises above the flames (blocks).
struct RHazeParams
{
    f32 texel, worldX, worldY;
    f32 time, amplitude, ripple, speed, rise;
};

struct RTexture;

class IRenderer
{
  public:
    virtual ~IRenderer() {}

    // Texture contents are given as RGBA8, top row first. The backend may defer GL work.
    virtual RTexture* CreateTexture() = 0;
    virtual void UploadTexture(RTexture* pTex, s32 width, s32 height, const u32* pRgba, RMipmaps mipmaps) = 0;
    virtual void UploadSidecar(RTexture* pTex, s32 slot, s32 width, s32 height, const u32* pRgba, RMipmaps mipmaps) = 0;
    // GROUND PHOTOS (P20): layer of count square photos, each size texels wide (NULL pixels with count 0 drop them), and
    // the map's materials (_g sidecars are UploadSidecar slot 3).
    virtual void UploadGroundLayer(s32 layer, s32 count, s32 size, const u32* pRgba) { (void)layer, (void)count, (void)size, (void)pRgba; }
    virtual void UploadGroundMap(s32 width, s32 height, const u32* pRgba) { (void)width, (void)height, (void)pRgba; }
    virtual void UploadEnvMap(s32 width, s32 height, const u32* pRgba) { (void)width; (void)height; (void)pRgba; }
    virtual void FreeTexture(RTexture* pTex) = 0;

    virtual void BeginScene() = 0;
    virtual void EndScene() = 0;

    // Triangles (count multiple of 3).
    virtual void DrawTriangles(const RVertex* pVerts, s32 count, RTexture* pTex, u32 state) = 0;

    // Later draws only inside that rectangle (screen pixels, right and bottom excluded); none for one covering the frame.
    virtual void SetClipRect(f32 left, f32 top, f32 right, f32 bottom) = 0;

    virtual const RenderOptions& Options() const = 0;
    // Lights for per pixel lighting; ambient red, green and blue in 0..255 units as gbh_SetAmbient stores it,
    // and how far it takes on the unlit colour (gbh_api.cpp's Ambient).
    virtual void SetLights(const RLight* pLights, s32 count, const f32* pAmbient, f32 unlitAmbient) = 0;
    // Ambient occlusion: the map's blocks, width x height x depth bytes (x fastest, 255 solid) of one world
    // unit each, and how much of the ambient light the most occluded surfaces lose (0 off; NULL cells keep the last).
    virtual void SetOcclusion(const u8* pCells, s32 width, s32 height, s32 depth, f32 strength) = 0;
    // SUN SHADOWS (P15): the map's blocks as SetOcclusion takes them, NULL to drop them; and the sun: the unit vector
    // toward it (map space, x east, y south, z up), its share of the day's light (0 off) and what the ambient light is
    // multiplied by in full shade. Draws with world positions (RVertex::ao above 0) take the shade.
    virtual void SetSunVolume(const u8* pCells, s32 width, s32 height, s32 depth) { (void)pCells, (void)width, (void)height, (void)depth; }
    virtual void SetSun(const f32* pDir, f32 share, const f32* pShade, f32 glint) { (void)pDir, (void)share, (void)pShade, (void)glint; }
    // REFLECTIONS set to FULL (P22): its skies, layers panoramas of one size from pRgba (NULL drops them); the two shown
    // (blend from one to the other) and where the sun stands, in turns from +x toward +y; and the walls around each column
    // (port/src/reflections.cpp), layers of size x size, linear.
    virtual void UploadSkies(s32 width, s32 height, s32 layers, const u32* pRgba) { (void)width, (void)height, (void)layers, (void)pRgba; }
    virtual void SetSky(s32 from, s32 to, f32 blend, f32 sunTurn) { (void)from, (void)to, (void)blend, (void)sunTurn; }
    virtual void SetWalls(const u8* pRgba, s32 size, s32 layers) { (void)pRgba, (void)size, (void)layers; }
    // WET BLOOD (P18): the draws that follow are wet blood, their sheen times wetness 0..1 and their colour
    // dried by dryness 0..1 (below 0: no blood, only matte); wetness below 0 for none (the default: every other draw is as before).
    virtual void SetWet(f32 wetness, f32 dryness) { (void)wetness, (void)dryness; }
    // SHATTERED GLASS (P23): a car's broken glass, W x 2H texels (the glass over its sprite, then in red how much of
    // its gloss is left), and the slot the following draws take it from, below 0 for none.
    virtual void UploadGlass(s32 slot, s32 width, s32 height, const u32* pRgba) { (void)slot, (void)width, (void)height, (void)pRgba; }
    virtual void SetGlass(s32 slot) { (void)slot; }

    // Stats exposed through gbh_GetGlobals.
    virtual u32 GetDrawCallCount() const = 0;

    // The HUD draws that follow belong to that group (PortHudScreen::Group, port/src/hud_screen.hpp). True if the
    // renderer shows the group on a HUD screen of its own: its draws then come in 640x480 layout pixels.
    virtual bool SetHudGroup(s32) { return false; }
    // Whether the HUD screen may be redrawn in this frame: only then are its groups' draws wanted.
    virtual bool HudScreenDue() { return true; }
    // The HUD screen group's draws that follow depend only on key: true if the renderer draws again those it kept for it,
    // and the caller leaves its own out; else it keeps them.
    virtual bool KeepHudGroup(u32) { return false; }
    // How much of that screen's width the brief may take, in layout pixels; 0 without one.
    virtual s32 HudScreenWidth() const { return 0; }
    // Where that screen shows a group of the port's own (kMinimap, kMap), in its pixels; false for none.
    virtual bool HudScreenPlace(s32, f32*) { return false; }
    // That screen's pointer in its pixels while it is down.
    virtual bool HudScreenPointer(f32*, f32*) { return false; }

    // Heat haze over what is drawn so far (RHazeParams); a backend without it draws nothing.
    virtual void DrawHaze(const RHazeParams&) {}
    // Triangles just drawn that are hot (flames), level 0..1: their texture's bright, opaque texels go into the heat
    // mask DrawHaze distorts over.
    virtual void AddHeat(const RVertex*, s32, RTexture*, f32) {}
};

// Lets the render DLL find the backend from the SVideo pointer the game hands to gbh_InitDLL.
static const u32 kGLVideoMagic = 0x4C47324Cu; // "L2GL"

struct GLVideoHeader
{
    SVideo mVideo; // must stay first: the game only sees an SVideo*
    u32 mMagic;
    IRenderer* mRenderer;
    const u32* mFlipCounter; // number of Vid_FlipBuffers calls so far
};
