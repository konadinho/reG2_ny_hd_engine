// GIBS, see gibs.hpp. A limb is one of the particles of the game's own blood spray (ParticleManager::EmitBloodBurst),
// given a limb's sprite and a state of the port's: it flies, lies where it lands as long as the blood pool, and ends
// only inside the particle update, which takes it out of the sprite grid first. A particle ended any other way leaves a
// grid node pointing at a freed sprite, and the node pool runs dry (the Remix mod's crash).
#include "gibs.hpp"

#include "Char_Pool.hpp"
#include "Game.hpp"
#include "Object_5C.hpp"
#include "ObjectDefinitions.hpp"
#include "ParticleManager.hpp"
#include "Particle_4C.hpp"
#include "Ped.hpp"
#include "Player.hpp"
#include "SpriteGrid.hpp"
#include "char.hpp"
#include "collide.hpp"
#include "debug.hpp"
#include "enums.hpp"
#include "explosion_type.hpp"
#include "gore.hpp"
#include "map_0x370.hpp"
#include "ped_death_cause.hpp"
#include "rand/state.hpp"
#include "settings.hpp"
#include "sprite.hpp"
#include "winmain.hpp"

#include <deque>
#include <math.h>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

// The log's path is the host's own: port_fopen looks for a new file on a drive under data (port/compat/src/crt.cpp).
#undef fopen

EXTERN_GLOBAL(GridCell_Pool*, gGridCell_Pool);
EXTERN_GLOBAL(GridSpriteLink_Pool*, gGridSpriteLink_Pool);

#if defined(GTA2_PORT_SDL)
unsigned port_FrameCount();
#endif

namespace PortGibs
{
namespace
{
// The limbs' first sprite among the particles' (def 112): code_obj 394 in all three style files.
const s32 kLimbSprite = 89;
const s32 kLimbs = 6;
// Drawn with the code objects' red remap: the sprites' own palette is charred grey, which reads as car debris.
const s16 kLimbRemap = 1;
const s32 kMaxResting = 36;
const s32 kMaxHidden = 32;
// The blood pool's life (ParticleManager::SpawnBlood), counted from the death.
const s32 kPoolTicks = 800;
// Free entries of the shared pools a gibbing leaves to the fires, explosions and sprays.
const s32 kParticleReserve = 100;
const s32 kSpriteReserve = 200;

// Particle_4C::mSubState of a limb.
const u8 kFlying = 0;
const u8 kResting = 1;
const u8 kEnding = 2; // out of the grid and freed at its next update

struct Limb
{
    Particle_4C* mpParticle;
    u32 mPedId;
    f32 mGroundZ; // the body's, where the flight starts
    s16 mSpin;    // of its turn per tick, in the game's angle units (1440 a turn)
};

struct Body
{
    Ped* mpPed;
    u32 mPedId;
    const Sprite* mpSprite;
    s16 mInstanceId;
};

// The cars' last hits: a ped thrown by one dies only as it lands.
struct CarKill
{
    u32 mPedId;
    f32 mSpeed;
};
CarKill sCarHits[32];
u32 sNextCarHit;
// Blocks a tick. Slower, the body stays whole; cars top out at 0.16 to 0.42, most near 0.24 to 0.30.
const f32 kTearingSpeed = 0.24f;

std::vector<Limb> sFlying;
std::deque<Limb> sResting; // oldest first
std::deque<Body> sBodies;  // the gibbed ones, not drawn, oldest first
u32 sRandom = 0x2545F491;
u32 sTick;
u32 sDeaths;       // peds gibbed this level
u32 sLimbsThrown;  // particles turned into limbs
u32 sLimbsEnded;   // limbs freed by the update
u32 sSkippedRoom;  // deaths left whole, a pool short of room
std::set<u32> sBlasted; // peds killed by explosions, gibbed or not (the stress test's count)

u32 Random(u32 below)
{
    sRandom = sRandom * 1664525u + 1013904223u;
    return (sRandom >> 8) % below;
}

FILE* LogFile()
{
    static FILE* sFile;
    static bool sOpened;
    if (!sOpened)
    {
        sOpened = true;
        if (const char* pPath = getenv("GTA2_GIBS_LOG"))
        {
            sFile = fopen(pPath, "w");
        }
    }
    return sFile;
}

unsigned Frame()
{
#if defined(GTA2_PORT_SDL)
    return port_FrameCount();
#else
    return 0;
#endif
}

bool Dead(const Ped* pPed)
{
    // Thrown by the blast, a ped dies while immobilized: the death waits in the stored state until it lands.
    return pPed->mPedState1 == ped_state_1::dead_9 || pPed->mStoredPedState1 == ped_state_1::dead_9;
}

void Land(Particle_4C* pParticle, const Limb& limb, s32 flight)
{
    Sprite* pSprite = pParticle->mpOwnSprite;
    const Fix16 x = pSprite->mXy.x, y = pSprite->mXy.y;
    const Fix16 ground = gMap_0x370->GetGroundZBelowCoord(x, y, Fix16(limb.mGroundZ + 0.25f));
    // Off a pier into the water: gone.
    if (ground.ToInt() > 0 && gMap_0x370->IsWaterBlockAt(x.ToInt(), y.ToInt(), ground.ToInt() - 1))
    {
        pParticle->mSubState = kEnding;
        pParticle->mCounter = 1;
        gSpriteGrid_3->AddToSingleBucket(pSprite);
        return;
    }
    pSprite->set_xyz_lazy(x, y, ground);
    pSprite->SetDrawLayer(3); // over the pool (2), under cars and peds
    gSpriteGrid_3->AddToSingleBucket(pSprite);
    PortGore::Limb(pSprite, -pParticle->mAdditionalSpeed.x.ToFloat(), -pParticle->mAdditionalSpeed.y.ToFloat());
    pParticle->mSubState = kResting;
    pParticle->mCounter = static_cast<u16>(kPoolTicks - flight);
    sResting.push_back(limb);
    if (static_cast<s32>(sResting.size()) > kMaxResting)
    {
        sResting.front().mpParticle->mSubState = kEnding;
        sResting.pop_front();
    }
}

// Forgets a limb about to be freed.
void Forget(const Particle_4C* pParticle)
{
    for (size_t i = 0; i < sFlying.size(); i++)
    {
        if (sFlying[i].mpParticle == pParticle)
        {
            sFlying.erase(sFlying.begin() + i);
            return;
        }
    }
    for (size_t i = 0; i < sResting.size(); i++)
    {
        if (sResting[i].mpParticle == pParticle)
        {
            sResting.erase(sResting.begin() + i);
            return;
        }
    }
}

// A ped revived: its limbs go.
void EndLimbsOf(u32 pedId)
{
    PortGore::EndPieces(pedId);
    for (size_t i = 0; i < sFlying.size(); i++)
    {
        if (sFlying[i].mPedId == pedId)
        {
            sFlying[i].mpParticle->mSubState = kEnding;
        }
    }
    for (size_t i = 0; i < sResting.size(); i++)
    {
        if (sResting[i].mPedId == pedId)
        {
            sResting[i].mpParticle->mSubState = kEnding;
        }
    }
}

void Throw(Ped* pPed, Fix16 x, Fix16 y, Fix16 z)
{
    T_Particle_4C_Pool* pPool = gParticle_4C_Pool;
    // GORE LEVEL throws larger ones of its own, else one spray becomes the limbs.
    s32 limb = PortGore::Pieces(pPed);
    sLimbsEnded += limb; // no particles to wait for
    Particle_4C* const pBefore = pPool->mpPrev;
    if (!limb)
    {
        gParticle_8->EmitBloodBurst(x, y, z, Ang16(0));
    }
    for (Particle_4C* p = pPool->mpPrev; p && p != pBefore && limb < kLimbs; p = p->mpNext)
    {
        // Each on a way of its own, a slow one, stopping as it lands.
        const s16 angle = static_cast<s16>((limb * 1440 + static_cast<s32>(Random(1440))) / kLimbs);
        const s32 life = 16 + static_cast<s32>(Random(13));
        Fix16_Point speed(Fix16(0), Fix16(0.05f + static_cast<f32>(Random(1000)) * 0.00007f));
        speed.RotateByAngle(Ang16(angle));
        p->mState = kParticleState;
        p->mSubState = kFlying;
        p->mCounter = static_cast<u16>(life);
        p->mInitialCounter = static_cast<u16>(life);
        p->mSpeed8.x = speed.x;
        p->mSpeed8.y = speed.y;
        p->mAdditionalSpeed.x = Fix16(-speed.x.ToFloat() / life);
        p->mAdditionalSpeed.y = Fix16(-speed.y.ToFloat() / life);

        p->mpOwnSprite->set_id_lazy(static_cast<s16>(gObjectDefinitions->mDef112BaseSpriteIdx + kLimbSprite + limb));
        p->mpOwnSprite->SetRemap(kLimbRemap);
        p->mpOwnSprite->set_ang_lazy(Ang16(static_cast<s16>(Random(1440))));

        const Limb entry = {p, pPed->mId, z.ToFloat(), static_cast<s16>(static_cast<s32>(Random(121)) - 60)};
        sFlying.push_back(entry);
        limb++;
    }
    sLimbsThrown += limb;

    // And the blood, two sprays facing away from each other.
    const s16 way = static_cast<s16>(Random(720));
    gParticle_8->EmitBloodBurst(x, y, z, Ang16(way));
    gParticle_8->EmitBloodBurst(x, y, z, Ang16(static_cast<s16>(way + 720)));
}

void LogPools()
{
    FILE* pFile = LogFile();
    if (!pFile || !gParticle_4C_Pool || !gSpritePool || !gGridCell_Pool || !gGridSpriteLink_Pool)
    {
        return;
    }
    s32 particles = 0;
    for (const Particle_4C* p = gParticle_4C_Pool->mpPrev; p; p = p->mpNext)
    {
        particles++;
    }
    fprintf(pFile,
            "tick %u frame %u: gibbed %u (skipped %u), limbs thrown %u ended %u, flying %u resting %u, bodies hidden %u | "
            "particles %d/500, sprites %d/5031, grid links %d/4096, grid cells %d/6000\n",
            sTick, Frame(), sDeaths, sSkippedRoom, sLimbsThrown, sLimbsEnded, static_cast<unsigned>(sFlying.size()),
            static_cast<unsigned>(sResting.size()), static_cast<unsigned>(sBodies.size()), particles,
            5031 - gSpritePool->mPool.PortFree(), 4096 - gGridSpriteLink_Pool->PortFree(), 6000 - gGridCell_Pool->PortFree());
    fflush(pFile);
}

// The GTA2_GIBS_STRESS test: groups of four peds north of the player, blown up a third of a second later, until that
// many peds have died of explosions (with GIBS off too, so that both settings get the same test). Their bodies are removed after 20 seconds, as walking away would, for the ped pool's sake.
void Stress()
{
    static const s32 sKills = getenv("GTA2_GIBS_STRESS") ? atoi(getenv("GTA2_GIBS_STRESS")) : 0;
    if (sKills <= 0 || !gGame_0x40 || !gGame_0x40->mLocalPlayer || !gPedManager || !gObject_5C)
    {
        return;
    }
    Ped* pPlayer = gGame_0x40->mLocalPlayer->mPlayerPed;
    if (!pPlayer || !pPlayer->mGameObject || !pPlayer->mGameObject->mSpritePtr)
    {
        return;
    }
    const u32 kStart = 150, kEvery = 45, kFuse = 10, kBodyTicks = 600;
    static std::vector<std::pair<u32, u32>> sSpawned; // ped id, tick
    static Fix16 sX, sY, sZ;
    static u32 sDoneAt;

    for (size_t i = 0; i < sSpawned.size();)
    {
        if (sTick - sSpawned[i].second < kBodyTicks)
        {
            i++;
            continue;
        }
        if (Ped* pPed = gPedManager->PedById(sSpawned[i].first))
        {
            pPed->Deallocate();
        }
        sSpawned.erase(sSpawned.begin() + i);
    }

    if (static_cast<s32>(sBlasted.size()) >= sKills)
    {
        if (!sDoneAt)
        {
            sDoneAt = sTick;
            if (FILE* pFile = LogFile())
            {
                fprintf(pFile, "tick %u frame %u: stress: %u peds killed by explosions, %u gibbed, no more explosions\n", sTick, Frame(),
                        static_cast<unsigned>(sBlasted.size()), sDeaths);
            }
            LogPools();
        }
        return;
    }
    if (sTick < kStart)
    {
        return;
    }
    const u32 phase = (sTick - kStart) % kEvery;
    if (phase == 0)
    {
        const Sprite* pSprite = pPlayer->mGameObject->mSpritePtr;
        // Three spots in a row, just over two blocks north: in the view, past the blast's reach of the player.
        sX = pSprite->mXy.x + Fix16(static_cast<s32>((sTick / kEvery) % 3) - 1);
        sY = pSprite->mXy.y - Fix16(2.2f);
        sZ = pSprite->mZpos;
        for (s32 i = 0; i < 4; i++)
        {
            const Fix16 px = sX + Fix16((i & 1) ? 0.2f : -0.2f);
            const Fix16 py = sY + Fix16((i & 2) ? 0.2f : -0.2f);
            Ped* pPed = gPedManager->SpawnPedAt(px, py, sZ, static_cast<u8>(Random(8)), Ang16(static_cast<s16>(Random(1440))));
            if (pPed)
            {
                pPed->SetPedType(ped_type::dummy_3);
                pPed->set_occupation(ped_ocupation_enum::dummy);
                sSpawned.push_back(std::make_pair(pPed->mId, sTick));
            }
        }
    }
    else if (phase == kFuse)
    {
        gObject_5C->CreateExplosion(sX, sY, sZ, Ang16(0), explosion_type::small_18, 0);
    }
}
} // namespace

void Reset()
{
    sFlying.clear();
    sResting.clear();
    sBodies.clear();
    memset(sCarHits, 0, sizeof(sCarHits));
}

void CarHit(const Char* pChar, const Fix16_Point& velocity)
{
    if (!pChar || !pChar->mpPed)
    {
        return;
    }
    const f32 x = velocity.x.ToFloat(), y = velocity.y.ToFloat();
    const CarKill hit = {pChar->mpPed->mId, sqrtf(x * x + y * y)};
    sCarHits[sNextCarHit++ % GTA2_COUNTOF_S(sCarHits)] = hit;
}

// How fast the car was that hit it last, 0 if none is known.
static f32 HitSpeed(u32 pedId)
{
    for (u32 i = 1; i <= GTA2_COUNTOF_S(sCarHits); i++)
    {
        const CarKill& hit = sCarHits[(sNextCarHit - i) % GTA2_COUNTOF_S(sCarHits)];
        if (hit.mPedId == pedId && pedId)
        {
            return hit.mSpeed;
        }
    }
    return 0.0f;
}

void Death(Ped* pPed)
{
    const s32 cause = pPed->mDeathCause;
    const bool blast = cause == ped_death_cause::explosion_4 || cause == ped_death_cause::rocket_18;
    const bool car = cause == ped_death_cause::run_over_1 || cause == ped_death_cause::run_over_by_stolen_car_3;
    if (LogFile())
    {
        fprintf(LogFile(), "tick %u frame %u: ped %u dies, hit by a car at %.3f, cause %d\n", sTick, Frame(), pPed->mId, car ? HitSpeed(pPed->mId) : 0.0f, cause);
        fflush(LogFile());
    }
    if (blast)
    {
        sBlasted.insert(pPed->mId);
    }
    if (!(blast || car) || !PortSettings::Gibs() || (car && (!PortSettings::GibsByCars() || HitSpeed(pPed->mId) < kTearingSpeed)) || !bDo_blood || bSkip_particles ||
        bStartNetworkGame || pPed->mCar || !pPed->mGameObject || !pPed->mGameObject->mSpritePtr || !gObjectDefinitions)
    {
        return;
    }
    for (size_t i = 0; i < sBodies.size(); i++)
    {
        if (sBodies[i].mPedId == pPed->mId)
        {
            return; // already in pieces
        }
    }
    if (gParticle_4C_Pool->PortFree(kParticleReserve) < kParticleReserve || gSpritePool->mPool.PortFree(kSpriteReserve) < kSpriteReserve)
    {
        sSkippedRoom++;
        return;
    }
    const Sprite* pSprite = pPed->mGameObject->mSpritePtr;
    // The particles' own random stream, as in a network game: the game's draws stay as they are without gibs.
    PortRand::SetParticleSeparate(true);
    const u32 thrown = sLimbsThrown;
    Throw(pPed, pSprite->mXy.x, pSprite->mXy.y, pSprite->mZpos);
    PortRand::SetParticleSeparate(false);
    if (sLimbsThrown == thrown)
    {
        return;
    }
    sDeaths++;
    const Body body = {pPed, pPed->mId, pSprite, pSprite->mInstanceId};
    sBodies.push_back(body);
    if (static_cast<s32>(sBodies.size()) > kMaxHidden)
    {
        sBodies.pop_front();
    }
    if (FILE* pFile = LogFile())
    {
        fprintf(pFile, "tick %u frame %u: gib ped %u at (%.2f, %.2f, %.2f)\n", sTick, Frame(), pPed->mId,
                pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(), pSprite->mZpos.ToFloat());
        fflush(pFile);
    }
}

bool Update(Particle_4C* pParticle)
{
    Sprite* pSprite = pParticle->mpOwnSprite;
    if (pParticle->mCounter > 0)
    {
        --pParticle->mCounter;
    }
    if (pParticle->mSubState == kEnding || (pParticle->mSubState == kResting && !pParticle->mCounter))
    {
        gSpriteGrid_3->Remove(pSprite);
        Forget(pParticle);
        sLimbsEnded++;
        return true;
    }
    if (pParticle->mSubState == kResting)
    {
        return false;
    }

    size_t i = 0;
    while (i < sFlying.size() && sFlying[i].mpParticle != pParticle)
    {
        i++;
    }
    gSpriteGrid_3->Remove(pSprite);
    if (i == sFlying.size())
    {
        sLimbsEnded++;
        return true;
    }
    const Limb limb = sFlying[i];
    if (!pParticle->mCounter)
    {
        sFlying.erase(sFlying.begin() + i);
        Land(pParticle, limb, pParticle->mInitialCounter);
        return false;
    }
    pParticle->mSpeed8.x += pParticle->mAdditionalSpeed.x;
    pParticle->mSpeed8.y += pParticle->mAdditionalSpeed.y;
    Fix16 x = pSprite->mXy.x + pParticle->mSpeed8.x;
    Fix16 y = pSprite->mXy.y + pParticle->mSpeed8.y;
    const Fix16 z = pSprite->mZpos + Fix16(pParticle->mCounter > pParticle->mInitialCounter / 2 ? 0.05f : -0.05f);
    // Stopped by a wall: a solid block at the body's height, where the body's own has none.
    const s32 level = static_cast<s32>(limb.mGroundZ);
    if (gMap_0x370->IsBlockNonAirType(x.ToInt(), y.ToInt(), level) &&
        !gMap_0x370->IsBlockNonAirType(pSprite->mXy.x.ToInt(), pSprite->mXy.y.ToInt(), level))
    {
        x = pSprite->mXy.x;
        y = pSprite->mXy.y;
        pParticle->mSpeed8.x = 0;
        pParticle->mSpeed8.y = 0;
        pParticle->mAdditionalSpeed.x = 0;
        pParticle->mAdditionalSpeed.y = 0;
    }
    pSprite->set_xyz_lazy(x, y, z);
    pSprite->set_ang_lazy(pSprite->mRotation + Ang16(limb.mSpin < 0 ? static_cast<s16>(1440 + limb.mSpin) : limb.mSpin));
    gSpriteGrid_3->AddToSingleBucket(pSprite);
    return false;
}

bool Hidden(const Sprite* pSprite)
{
    for (size_t i = 0; i < sBodies.size(); i++)
    {
        if (sBodies[i].mpSprite == pSprite && sBodies[i].mInstanceId == pSprite->mInstanceId)
        {
            return true;
        }
    }
    return false;
}

void Tick()
{
    sTick++;
    for (size_t i = 0; i < sBodies.size();)
    {
        const Body& body = sBodies[i];
        const Ped* pPed = body.mpPed;
        const bool same = pPed->mId == body.mPedId && pPed->mGameObject && pPed->mGameObject->mSpritePtr == body.mpSprite &&
            body.mpSprite->mInstanceId == body.mInstanceId;
        // The same ped on its feet again is one a paramedic revived (or a player restarted).
        const bool revived = same && pPed->get_health() > 0 && !Dead(pPed);
        if (revived)
        {
            EndLimbsOf(body.mPedId);
        }
        if (same && !revived)
        {
            i++;
        }
        else
        {
            sBodies.erase(sBodies.begin() + i);
        }
    }
    Stress();
    if (sTick % 300 == 0)
    {
        LogPools();
    }
}
} // namespace PortGibs
