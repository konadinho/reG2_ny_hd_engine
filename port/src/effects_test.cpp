#include "effects_test.hpp"

#include "Car.hpp"
#include "CarPhysics.hpp"
#include "Char_Pool.hpp"
#include "Game.hpp"
#include "Object_5C.hpp"
#include "Ped.hpp"
#include "PedRefTable.hpp"
#include "Player.hpp"
#include "char.hpp"
#include "enums.hpp"
#include "explosion_type.hpp"
#include "map_0x370.hpp"
#include "sprite.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

namespace PortEffectsTest
{
namespace
{
struct Command
{
    u32 mTick;
    std::string mName;
    std::vector<f32> mArgs;
};

std::vector<Command> Load()
{
    std::vector<Command> commands;
    const char* spec = getenv("GTA2_FX_TEST");
    std::string s(spec ? spec : "");
    for (size_t pos = 0; pos < s.size();)
    {
        const size_t end = s.find(',', pos) == std::string::npos ? s.size() : s.find(',', pos);
        std::vector<std::string> parts;
        for (size_t p = pos; p <= end;)
        {
            const size_t c = s.find(':', p) < end ? s.find(':', p) : end;
            parts.push_back(s.substr(p, c - p));
            p = c + 1;
        }
        pos = end + 1;
        if (parts.size() < 2)
        {
            continue;
        }
        Command c = {static_cast<u32>(atoi(parts[0].c_str())), parts[1], {}};
        for (size_t i = 2; i < parts.size(); i++)
        {
            c.mArgs.push_back(static_cast<f32>(atof(parts[i].c_str())));
        }
        c.mArgs.resize(5, 0.0f);
        commands.push_back(c);
    }
    return commands;
}

// The height of a flat road at a block, with nothing over it; -1 for anything else.
s32 RoadAt(s32 x, s32 y)
{
    for (s32 z = 7; z >= 0; z--)
    {
        const gmp_block_info* p = gMap_0x370->GetBlockOrNull(static_cast<u8>(x), static_cast<u8>(y), static_cast<u8>(z));
        if (p && !IS_AIR_TYPE(p->mSlopeType))
        {
            return !IS_GRADIENT_SLOPE(p->mSlopeType) && (p->mSlopeType & 3) == 1 ? z : -1;
        }
    }
    return -1;
}

void Find(s32 w, s32 h)
{
    s32 found = 0;
    for (s32 y = 1; y + h < 255 && found < 40; y++)
    {
        for (s32 x = 1; x + w < 255 && found < 40; x++)
        {
            const s32 z = RoadAt(x, y);
            bool flat = z >= 0;
            for (s32 i = 0; i < w * h && flat; i++)
            {
                flat = RoadAt(x + i % w, y + i / w) == z;
            }
            if (flat)
            {
                fprintf(stderr, "FX_TEST: road %dx%d at (%d, %d) height %d\n", w, h, x, y, z);
                found++;
                x += w;
            }
        }
    }
}
} // namespace

void Tick()
{
    static const std::vector<Command> sCommands = Load();
    static u32 sTick;
    if (sCommands.empty() || !gGame_0x40 || !gGame_0x40->mLocalPlayer || !gGame_0x40->mLocalPlayer->mPlayerPed)
    {
        return;
    }
    sTick++;
    Ped* pPlayer = gGame_0x40->mLocalPlayer->mPlayerPed;
    for (size_t i = 0; i < sCommands.size(); i++)
    {
        const Command& c = sCommands[i];
        if (c.mTick != sTick)
        {
            continue;
        }
        const Fix16 x(c.mArgs[0]), y(c.mArgs[1]);
        Car* pCar = pPlayer->get_car();
        if (c.mName == "tp")
        {
            pPlayer->TeleportToCoord(x, y);
            Camera& cam = gGame_0x40->mLocalPlayer->mGameCamera;
            cam.mCurPos.mX = cam.mTargetPos.mX = x;
            cam.mCurPos.mY = cam.mTargetPos.mY = y;
        }
        else if (c.mName == "car")
        {
            const s32 model = c.mArgs[3] > 0.0f ? static_cast<s32>(c.mArgs[3]) : static_cast<s32>(car_model_enum::MIURA);
            Car* pCar = gCarManager_6C->SpawnCarAtCorrectZ_Scaled(x, y, Ang16(static_cast<s16>(c.mArgs[2] * 4)), model, Fix16(1));
            if (pCar && c.mArgs[4] > 0.0f)
            {
                pCar->SetCarRemap(static_cast<u8>(c.mArgs[4] - 1.0f));
            }
        }
        else if (c.mName == "kill")
        {
            Ped* pPed = gPedManager->SpawnPedAt(x, y, gMap_0x370->FindGroundZForCoord(x, y), 0, Ang16(0));
            if (pPed)
            {
                pPed->SetPedType(ped_type::dummy_3);
                pPed->set_occupation(ped_ocupation_enum::dummy);
                pPed->Kill();
            }
        }
        else if (c.mName == "ped")
        {
            Ped* pPed = gPedManager->SpawnPedAt(x, y, pPlayer->get_cam_z(), 0, Ang16(0));
            if (pPed)
            {
                pPed->SetPedType(ped_type::dummy_3);
                pPed->set_occupation(ped_ocupation_enum::dummy);
                if (c.mArgs[2] > 0.0f)
                {
                    pPed->set_health(static_cast<s16>(c.mArgs[2]));
                }
            }
        }
        else if (c.mName == "shoot")
        {
            // spawn_bullet needs a weapon's owner
            Object* pBullet = gObject_5C->NewPhysicsObj(static_cast<s32>(c.mArgs[3]), x, y, pPlayer->get_cam_z(),
                                                        Ang16(static_cast<s16>(c.mArgs[2] * 4)));
            if (pBullet)
            {
                // As a ped that takes a weapon in its hands (Char): without it the bullet counts as every unarmed ped's own.
                if (!pPlayer->mPedRefIdx)
                {
                    pPlayer->mPedRefIdx = gPedRefTable_7F8->AllocForPed(pPlayer->mId);
                }
                pBullet->SetDamageOwner(pPlayer->get_ped_ref_idx());
                pBullet->SetMovementVector(Fix16_Point(Fix16(0), Fix16(0)));
            }
        }
        else if (c.mName == "blast")
        {
            gObject_5C->CreateExplosion(x, y, pPlayer->get_cam_z(), Ang16(0), explosion_type::small_18, 0);
        }
        else if (c.mName == "health")
        {
            pPlayer->set_health(static_cast<s16>(c.mArgs[0]));
        }
        else if (c.mName == "push" && pCar && pCar->mPhysics)
        {
            Fix16_Point v(Fix16(0), Fix16(c.mArgs[0]));
            v.RotateByAngle(pCar->mCarSprite->mRotation);
            pCar->mPhysics->set_linvel(v);
        }
        else if (c.mName == "find")
        {
            Find(static_cast<s32>(c.mArgs[0]), static_cast<s32>(c.mArgs[1]));
        }
        else if (c.mName == "where")
        {
            const Sprite* pSprite = pCar ? pCar->mCarSprite : pPlayer->mGameObject ? pPlayer->mGameObject->mSpritePtr : NULL;
            if (pSprite)
            {
                fprintf(stderr, "FX_TEST: tick %u at (%.2f, %.2f, %.2f) angle %.0f %s", sTick, pSprite->mXy.x.ToFloat(), pSprite->mXy.y.ToFloat(),
                        pSprite->mZpos.ToFloat(), pSprite->mRotation.rValue / 4.0f, pCar ? "in a car" : "on foot");
                for (s32 w = 0; w < 4 && pCar && pCar->mPhysics; w++)
                {
                    fprintf(stderr, " %c", pCar->mPhysics->mLastSkidPos[w].IsNull() ? '-' : 'S');
                }
                fprintf(stderr, "\n");
            }
        }
    }
}
} // namespace PortEffectsTest
