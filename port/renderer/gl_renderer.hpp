// Modified for Y2K Madness (2026-12-16).
// Portable OpenGL 3.3 core renderer: logical size offscreen target, batched triangles,
// a CPU 16-bit surface overlay for direct pixel writes, gamma, present and frame capture.
// The offscreen target is stored top row first (y down) so edge ties follow D3D's top-left fill rule.
// Optional enhancements (RenderOptions): true colour target, bloom, per pixel lighting, mipmaps, MSAA, soft shadows.
#pragma once

#include "gl_funcs.hpp"
#include "renderer.hpp"
#include <vector>
#if defined(__ANDROID__)
    #include <unordered_set>
    // Android can lose the OpenGL context in the background: the textures are kept to upload again (RestoreTextures).
    #define GTA2GL_KEEP_TEXTURES 1
#endif

// Textures live in 2D array textures: square power of two cache slots share one per size (a layer each), so that
// draws of different tiles go out in one batch; any other size has an array of its own.
struct RTexture
{
    GLuint mId;   // the array texture holding it, 0 before the first upload
    s32 mLayer;
    s32 mPool;    // index in mPools, -1 for an array of its own
    s32 mChunk;
    s32 mWidth;
    s32 mHeight;
    s32 mLevels; // mip levels uploaded, 1 for the base level only
    GLuint mStage; // the last upload in an array of its own until FinishFrame copies it into the layer, 0 for none
    GLuint DrawId() const { return mStage ? mStage : mId; }
    s32 DrawLayer() const { return mStage ? 0 : mLayer; }
    // Sidecar masks (UploadSidecar: emissive P5, gloss P6, normal P14): plain 2D textures of their own, not pooled.
    GLuint mEmissiveId;
    s32 mEmissiveW;
    s32 mEmissiveH;
    s32 mEmissiveLevels;
    GLuint mGlossId;
    s32 mGlossW;
    s32 mGlossH;
    s32 mGlossLevels;
    GLuint mNormalId;
    s32 mNormalW;
    s32 mNormalH;
    s32 mNormalLevels;
    GLuint mGroundId; // GROUND PHOTOS (P20): the tile's materials
    s32 mGroundW;
    s32 mGroundH;
    s32 mGroundLevels;
    s32 mGroundConst = -1;  // >= 0 when every mask texel has this value
    u8 mGroundMaskBits = 0; // material classes present in the mask (0..3, 4/6/7, 5/8, 9..12, 13)
    bool mOpaque = false;   // true when every base-level texel has alpha == 255
#if defined(GTA2GL_KEEP_TEXTURES)
    std::vector<u32> mCopy; // the last upload
    RMipmaps mMipmaps;
#endif
};

class GLRenderer : public IRenderer
{
  public:
    GLRenderer();
    ~GLRenderer();

    // Loader comes from the platform context, which must be current.
    bool Init(GLFuncs::Loader loader, const char** ppError);
    void Shutdown();
    // After Init on a new context: the live textures uploaded again (Android only, a no-op elsewhere).
    void RestoreTextures();

    void SetLogicalSize(s32 width, s32 height);
    // Menus: magnified textures with transparency get smooth edges (SmoothSample in the shaders).
    void SetSmoothMagnify(bool smooth) { mSmoothMagnify = smooth; }
    s32 LogicalWidth() const { return mLogicalW; }
    s32 LogicalHeight() const { return mLogicalH; }
    // The render target: the logical frame at the size it is shown (sharp scaling), or the logical
    // size itself with GTA2GL_NATIVE=0.
    s32 TargetWidth() const { return mTargetW; }
    s32 TargetHeight() const { return mTargetH; }

    // Rectangle in logical pixels, right/bottom exclusive. Empty rect means everything.
    void Clear(u8 r, u8 g, u8 b, s32 left, s32 top, s32 right, s32 bottom);

    // 16-bit RGB565 pixels written by the game; key marks pixels that were not written.
    void CompositeSurface(const u16* pPixels, s32 pitchBytes, s32 width, s32 height, u16 key);

    // Post effects of the finished frame (bloom); call once before capture and Present.
    void FinishFrame();
    // Draws the finished frame into the default framebuffer, letterboxed.
    void Present(s32 drawableW, s32 drawableH);
    // Draws RGBA rows, top first, into the default framebuffer instead of the frame: as large as fits
    // with their shape, the rest black. ReadPresented reads it back, top row first.
    void PresentImage(const u8* pRgba, s32 width, s32 height, s32 drawableW, s32 drawableH);
    void ReadPresented(std::vector<u8>& out, s32 drawableW, s32 drawableH);
    // Call after the swap: waits for the previous frame, so at most one frame is queued ahead of the display.
    void ThrottleFrames();
    void SetGamma(f32 r, f32 g, f32 b);

    // RGBA8 rows of the finished frame, top row first.
    void ReadLogical(std::vector<u8>& out);

    // Pixel offset added to every vertex. D3D puts pixel centres on integers, GL on halves. The extra
    // 1/2048 resolves exact ties like the reference without catching the original's "w - 0.001" quad edges.
    void SetVertexOffset(f32 x, f32 y) { mOffsetX = x; mOffsetY = y; }

    // Texture sampling moved by this many pixels towards the top left of the pixel centre.
    void SetSampleShift(f32 pixels) { mSampleShift = pixels; }

    void SetOptions(const RenderOptions& options);
    // The most samples per pixel the render target can have (MSAA).
    s32 MaxSamples() const { return mMaxSamples; }
    // The lights the enhanced scene program takes (256 at most); 0 if it could not be built, the original's
    // rendering then, and why.
    s32 MaxLights() const { return mMaxLights; }
    const char* LightsError() const { return mLightsError; }
    // MSAA resolved in the GPU's tile memory (EXT_multisampled_render_to_texture), not by a blit.
    bool MsaaInTileMemory() const { return mFramebufferTexture2DMultisample != NULL; }

    // IRenderer
    RTexture* CreateTexture();
    void UploadTexture(RTexture* pTex, s32 width, s32 height, const u32* pRgba, RMipmaps mipmaps);
    void UploadGroundLayer(s32 layer, s32 count, s32 size, const u32* pRgba);
    void UploadGroundMap(s32 width, s32 height, const u32* pRgba);
    void UploadSidecar(RTexture* pTex, s32 slot, s32 width, s32 height, const u32* pRgba, RMipmaps mipmaps);
    void UploadSkies(s32 width, s32 height, s32 layers, const u32* pRgba);
    void SetSky(s32 from, s32 to, f32 blend, f32 sunTurn);
    void SetWalls(const u8* pRgba, s32 size, s32 layers);
    void UploadEnvMap(s32 width, s32 height, const u32* pRgba);
    void FreeTexture(RTexture* pTex);
    void BeginScene();
    void EndScene();
    void DrawTriangles(const RVertex* pVerts, s32 count, RTexture* pTex, u32 state);
    void SetClipRect(f32 left, f32 top, f32 right, f32 bottom);
    // The clip SetClipRect asked for, set again after Clear's own.
    void ApplyClip();
    void ApplyClipRect(bool clipping, const f32* pRect);
    u32 GetDrawCallCount() const { return mDrawCalls; }
    u32 GetWetDrawCount() const { return mWetDraws; }
    u32 GetUploadCount() const { return mUploads; }
    u32 GetVertexCount() const { return mVertices; }
    const RenderOptions& Options() const { return mOptions; }
    void SetLights(const RLight* pLights, s32 count, const f32* pAmbient, f32 unlitAmbient);
    void SetOcclusion(const u8* pCells, s32 width, s32 height, s32 depth, f32 strength);
    void SetSunVolume(const u8* pCells, s32 width, s32 height, s32 depth);
    void SetSun(const f32* pDir, f32 share, const f32* pShade, f32 glint);
    void SetWet(f32 wetness, f32 dryness);
    void UploadGlass(s32 slot, s32 width, s32 height, const u32* pRgba);
    void SetGlass(s32 slot);
    void DrawHaze(const RHazeParams& params);
    void AddHeat(const RVertex* pVerts, s32 count, RTexture* pTex, f32 level);

  private:
    void FreeHaze();
    bool HazeProgram();
    void UploadTexture2D(GLuint* pId, s32* pW, s32* pH, s32* pLevels, s32 width, s32 height, const u32* pRgba, RMipmaps mipmaps);
    void Flush();
    void BindTarget();
    void ApplyState(u32 state, int smooth);
    void CreateTargets();
    void CreateMultisampleTarget(GLenum colourFormat);
    void ResolveMultisample();
    void BlitColour(GLuint src, bool srcRenderbuffer, GLuint dstTex, s32 x0, s32 y0, s32 x1, s32 y1);
    void SetDrawBuffers();
    // One of the bound target's draw buffers cleared to 0, whatever the clip.
    void ClearDrawBuffer(GLint buffer);
    void ApplyTextureFilter();
    void DrawFullscreen();
    GLuint CompileProgram(const char* vs, const char* fs, const char** ppError);

    GLFuncs gl;
    bool mReady;
    bool mClipping;
    f32 mClip[4];
    s32 mLogicalW;
    s32 mLogicalH;
    s32 mTargetW;
    s32 mTargetH;
    s32 mDrawableW;
    s32 mDrawableH;
    void UpdateTargetSize();

    GLuint mFbo;
    GLuint mFboTex;      // scene colour (attachment 0)
    GLuint mBloomSrcTex; // additive contributions (attachment 1, bloom only)
    GLuint mShadowTex;   // shadow mask (attachment 2, soft shadows only)
    GLuint mPostFbo;     // scene + bloom
    GLuint mPostTex;
    GLuint mBlurFbo[2];
    GLuint mBlurTex[2];
    s32 mBlurW;
    s32 mBlurH;
    bool mTargetsTrueColour;
    bool mTargetsBloom;
    bool mTargetsShadows;
    bool mPostValid;
    GLsync mFrameFence;
    // MSAA: the scene is drawn into these and resolved into mFbo by FinishFrame.
    GLuint mMsFbo;
    GLuint mMsColour[3];
    GLuint mBlitFbo[2]; // read and draw, for BlitColour
    s32 mTargetsSamples; // 0 without MSAA
    // The scene textures themselves attached multisampled (EXT_multisampled_render_to_texture), resolved by the GPU
    // as they are read: mMsColour unused.
    bool mImplicitResolve = false;
    typedef void (APIENTRY* PFNFRAMEBUFFERTEXTURE2DMULTISAMPLE)(GLenum, GLenum, GLenum, GLuint, GLint, GLsizei);
    PFNFRAMEBUFFERTEXTURE2DMULTISAMPLE mFramebufferTexture2DMultisample = NULL;
    typedef void (APIENTRY* PFNINVALIDATEFRAMEBUFFER)(GLenum, GLsizei, const GLenum*);
    PFNINVALIDATEFRAMEBUFFER mInvalidateFramebuffer = NULL;
    typedef void (APIENTRY* PFNCOPYIMAGESUBDATA)(GLuint, GLenum, GLint, GLint, GLint, GLint, GLuint, GLenum, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei);
    PFNCOPYIMAGESUBDATA mCopyImageSubData = NULL; // NULL without: uploads go straight to their layer
    // Set by Present: the next BindTarget starts a frame.
    bool mNewFrame = false;
    s32 mMaxSamples;

    // Scene programs: the faithful one, then the enhanced one (bloom output, per pixel lighting) and its variants for
    // soft shadows (RS_SHADOW), primitives without per pixel lighting, those no beam reaches, and pure ground-photo tiles
    // split into three tiers (const material, warp-free masked, full ragged-line) with no car/sprite FX.
    enum SceneIndex
    {
        kSceneFaithful,
        kSceneEnhanced,
        kSceneShadow,
        kSceneUnlit,
        kSceneNoBeam,
        kSceneEnhancedGroundConst,
        kSceneUnlitGroundConst,
        kSceneNoBeamGroundConst,
        kSceneEnhancedGroundPlain,
        kSceneUnlitGroundPlain,
        kSceneNoBeamGroundPlain,
        kSceneEnhancedGroundFull,
        kSceneUnlitGroundFull,
        kSceneNoBeamGroundFull,
        kSceneCount
    };
    struct SceneProgram
    {
        GLuint mId;
        GLint mScale, mOffset, mUseTex, mSampleShift, mSmooth, mAdditive, mPerPixel, mNumLights, mAmbient, mUnlitAmbient;
        GLint mLightGrid, mAoGrid, mAo, mAoDebug;
        // Y2K Madness: emissive (P5), gloss (P6), day reflections (P14) and SUN SHADOWS (P15).
        GLint mHasEmissive, mHasGloss, mHasNormal, mHasDayEnv, mHasGround, mGroundConst, mGroundOpaque, mNight, mDayReflections, mSpriteSpecular;
        GLint mSun, mSunDir, mSunShade, mSunGrid, mSunDebug;
        GLint mSkies, mSkyBlend, mHasWalls; // REFLECTIONS (P22)
        GLint mSunGlint, mEnvTurn; // SUN ON CARS (P19)
        GLint mWet, mBloodDry, mWetLook; // WET BLOOD (P18)
        GLint mGlass;                    // SHATTERED GLASS (P23)
        int mGlassSet;                   // BatchDraw::mGlass as last set
        // The uniforms as last set, valid while mEpoch is the renderer's: a program keeps them while others draw.
        u32 mEpoch;
        u32 mState;
        f32 mScaleSet[2];
        int mSmoothSet;
        int mSidecarsSet; // the mHas* bits (BatchDraw sidecars) as last set
        int mWetSet; // BatchDraw::mWet as last set
        int mGroundConstSet; // BatchDraw::mGroundConst as last set
        int mGroundOpaqueSet; // BatchDraw::mGroundOpaque as last set
    };
    SceneProgram mScene[kSceneCount] = {};
    // Moves on whenever mStateValid is lost: each program then gets all its uniforms again.
    u32 mEpoch = 1;
    // The enhanced program's variant for a draw's state.
    static int EnhancedVariant(u32 state);
    int mActiveScene;
    // The one in use (mScene's index), while mStateValid.
    int mBoundScene = -1;
    GLuint mProgram; // enhanced scene program, 0 if none could be built
    // Per light given to SetLights: a beam (RLight::beam).
    bool mBeamLight[256] = {};
    // Whether a light list (RVertex::lights) may hold a beam: true for the light grid's ~0u.
    bool ListsBeam(const u32* pLights) const;
    GLuint CompileSceneProgram();
    // The lights binned in a grid over their extent, for the per pixel lighting (kSceneFS's LightSum).
    void CreateLightGrid();
    void BinLights(const RLight* pLights, s32 count);
    GLuint mLightCellTex = 0;
    GLuint mLightIndexTex = 0;
    GLuint mGroundTex = 0; // GROUND PHOTOS (P20): the photos as a 2D array, and the map's materials
    s32 mGroundCount = 0;
    s32 mGroundSize = 0;
    GLuint mGroundMapId = 0;
    s32 mGroundMapW = 0;
    s32 mGroundMapH = 0;
    GLuint mGroundSampler = 0;
    bool mGroundS3tc = false;
    bool mGroundPhotoBound = false;
    bool mGroundMapBound = false;
    struct GroundBlock
    {
        u8 mFlags; // OR of MarkPlainGround flags across the block (+ bit 0 if B varies, bit 6 if G varies)
        u8 mBConst;
        u8 mGConst;
        u8 mRConst;
    };
    std::vector<GroundBlock> mGroundBlocks;
    bool mGroundHasBlocks = false;
    GLuint mDayEnvId = 0;
    s32 mDayEnvW = 0;
    s32 mDayEnvH = 0;
    s32 mDayEnvLevels = 1;
    // REFLECTIONS set to FULL: the skies' and the walls' arrays, bound on their own units for good.
    enum
    {
        kMaxSkies = 4
    };
    GLuint mSkyTex = 0, mWallTex = 0;
    f32 mSkySunU[kMaxSkies] = {};
    s32 mSkyFrom = 1, mSkyTo = 1;
    f32 mSkyBlend = 0.0f, mSkySunTurn = 0.0f;
    f32 mDayEnvSunU = 0.0f; // where along its width the sky is brightest
    GLuint mDayEnvSampler = 0;
    f32 mNight = 0.0f;
    f32 mLightGrid[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    std::vector<u32> mLightCells;
    std::vector<u8> mLightIndices;
    s32 mMaxLights = 0;
    const char* mLightsError = "";
    GLuint mPresentProgram;
    GLint mUniGamma;
    GLint mUniFlipY;
    GLuint mDownProgram;
    GLint mUniDownTexel;
    GLuint mBlurProgram;
    GLint mUniBlurStep;
    GLuint mComposeProgram;
    GLint mUniBloomIntensity;
    GLint mUniComposeShadows = -1;
    GLint mUniComposeGamma = -1;
    GLint mUniComposeFlipY = -1;
    void Compose(bool flipY, const f32* pGamma, GLuint sampler);
    // What the final pass applies to the frame FinishFrame finished; the shadow mask is cleared when the next
    // frame binds the target.
    bool mComposeShadows = false;
    bool mComposeBloom = false;
    bool mShadowClearPending = false;
    bool mPostTexSized = false; // mPostTex, for ReadLogical only
    GLuint mVao;
    GLuint mVbo;
    GLuint mLightUbo;
    GLuint mSamplerNearest;
    GLuint mSamplerLinear;
    GLuint mSamplerMip;
    f32 mMaxAnisotropy; // 1 without EXT_texture_filter_anisotropic
    std::vector<u32> mMipBuffer;
#if defined(GTA2GL_KEEP_TEXTURES)
    std::unordered_set<RTexture*> mTextures;
#endif
    struct TexChunk
    {
        GLuint mId;
        std::vector<s32> mFree;
    };
    struct TexPool
    {
        s32 mSize, mLevels, mLayers;
        std::vector<TexChunk> mChunks;
    };
    std::vector<TexPool> mPools;
    GLint mMaxLayers = 256;
    void NewPoolArray(TexPool& pool);
    // True when it made new storage, which no draw has used yet.
    bool AllocTexture(RTexture* pTex, s32 width, s32 height, s32 levels, bool pooled);
    void ReleaseTexture(RTexture* pTex);
    // The frame's stages, deleted by FinishFrame; mTex NULL once the texture no longer uses it.
    struct Stage
    {
        RTexture* mTex;
        GLuint mId;
    };
    std::vector<Stage> mStages;
    void DropStage(RTexture* pTex);
    void CopyStagedTextures();
    GLuint mWhiteTex;
    GLuint mSurfaceTex;
    s32 mSurfaceW;
    s32 mSurfaceH;
    std::vector<u32> mSurfaceRgba;

    // The draws since the last Flush, in order: their vertices one after another in mBatch, uploaded at once.
    struct BatchDraw
    {
        s32 mFirst, mCount;
        GLuint mTex; // 0 for none
        s32 mLevels;
        u32 mState;
        s32 mClip; // in mClips
        // Y2K Madness: the texture's sidecar masks the options use (emissive, gloss, normal), 0 for none; a change of
        // them starts a new draw, as textures that share an array may have different ones.
        GLuint mSidecar[4];
        s32 mSidecarLevels[4];
        // WET BLOOD (SetWet): the draw's wetness in 32nds (steps of 4) and 64 times (its dryness in 8ths + 1), -1 for none; a change starts a new draw.
        s32 mWet;
        s32 mGlass; // SetGlass
        s32 mGroundConst; // >= 0 for SCENE_GROUND_CONST resolved material, else -1
        s32 mGroundOpaque; // 1 when SCENE_GROUND_CONST tile has all alpha == 255
    };
    // The sidecars of pTex that the options use, into a draw's mSidecar and mSidecarLevels.
    void Sidecars(const RTexture* pTex, GLuint* pIds, s32* pLevels) const;
    std::vector<BatchDraw> mDraws;
    s32 mWet = -1; // SetWet
    // SHATTERED GLASS: the cars' textures (UploadGlass), and whether there has been any: the enhanced program from then.
    static const s32 kGlassSlots = 48;
    GLuint mGlassTex[kGlassSlots] = {};
    s32 mGlassW[kGlassSlots] = {}, mGlassH[kGlassSlots] = {}, mGlassLevels[kGlassSlots] = {};
    s32 mGlass = -1;
    bool mHasGlass = false;
    // The clips of the draws since the last Flush, applied as they are drawn: a clip change needs no Flush.
    struct BatchClip
    {
        bool mClipping;
        f32 mRect[4];
    };
    std::vector<BatchClip> mClips;
    s32 mBatchClip = -1; // the current clip's entry in mClips, -1 before its first draw
    std::vector<RVertex> mBatch;
    void ResetBatch();
    GLuint mBatchTex; // array texture of the last draw, 0 for none
    u32 mBatchState;
    u32 mAppliedState;
    bool mStateValid;

    f32 mOffsetX;
    f32 mOffsetY;
    f32 mSampleShift;
    bool mSmoothMagnify = false;
    RenderOptions mOptions;
    s32 mNumLights;
    f32 mAmbient[3];
    f32 mUnlitAmbient;
    // Ambient occlusion (SetOcclusion): the map's blocks as a 3D texture, the occlusion baked from them for the four
    // sides and for up (kAoBakeFS), the grid of the baked volumes, and the strength, 0 when off.
    GLuint mOccTex;
    GLuint mAoTex[2];
    GLuint mAoFbo;
    s32 mAoGrid[3];
    f32 mAoStrength;
    GLuint mAoBakeProgram;
    GLint mUniBakeOccScale;
    GLint mUniBakeZ;
    // SUN SHADOWS (SetSunVolume, SetSun): each column's highest run of blocks as a 2D texture on kSunUnit, the map's
    // size and the top of its highest block, and the sun; its share 0 when off.
    GLuint mSunTex = 0;
    std::vector<u8> mSunSpans;
    bool mSunVolume = false;
    s32 mSunGrid[3] = {1, 1, 1};
    s32 mSunTop = 0;
    f32 mSunShare = 0.0f;
    f32 mSunGlint = 0.0f; // SUN ON CARS: the daylight while on
    f32 mSunDir[3] = {0.0f, 0.0f, 1.0f};
    f32 mSunShade[3] = {1.0f, 1.0f, 1.0f};
    f32 mGamma[3];
    u32 mDrawCalls;
    u32 mWetDraws = 0; // WET BLOOD: draws of wet blood sprites and marks, for GTA2GL_STATS
    u32 mUploads;
    u32 mVertices;

    // Heat haze (haze.cpp): the copy of the scene colour it displaces.
    GLenum mColourFormat = GL_RGB565;
    GLuint mHazeProgram = 0;
    bool mHazeFailed = false;
    GLuint mHazeTex = 0;
    GLuint mHazeMaskTex = 0; // the soft shadow mask's copy, distorted with the scene by the heat mask
    GLuint mHazeNoise = 0;
    GLuint mHazeNoiseSampler = 0;
    s32 mHazeW = 0;
    s32 mHazeH = 0;
    GLenum mHazeFormat = 0;
    GLint mUniHazeGrid = -1, mUniHazeWave = -1, mUniHazeFlow = -1, mUniHazeClip = -1, mUniHazeRise = -1, mUniHazeDebug = -1;
    // The heat mask: hot triangles of the frame (AddHeat), drawn at a quarter of the target's size.
    struct HeatDraw
    {
        GLuint mTex;
        s32 mFirst, mCount;
    };
    struct HeatVertex
    {
        f32 x, y, u, v;
        u32 level; // in the top byte
        f32 layer;
    };
    std::vector<HeatVertex> mHeatVerts;
    std::vector<HeatVertex> mHeatSorted;
    std::vector<HeatDraw> mHeatDraws;
    GLuint mHeatProgram = 0;
    GLuint mHeatVao = 0;
    GLuint mHeatVbo = 0;
    GLuint mHeatFbo[2] = {0, 0}; // the flames, then the heat field gathered from them
    GLuint mHeatTex[2] = {0, 0};
    GLuint mGatherProgram = 0;
    GLint mUniGather = -1;
    s32 mHeatW = 0;
    s32 mHeatH = 0;
    GLint mUniHeatScale = -1;
};
