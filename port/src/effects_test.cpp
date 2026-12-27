#include "blood_draw.hpp"
#include "blood_effects.hpp"
#include <vector>
#include "effects_test.hpp"

#include "Car.hpp"
#include "CarPhysics.hpp"
#include "Crushers.hpp"
#include "saves.hpp"
#include "Char_Pool.hpp"
#include "Game.hpp"
#include "net_hooks.hpp"
#include "Object_5C.hpp"
#include "Ped.hpp"
#include "PedRefTable.hpp"
#include "Player.hpp"
#include "char.hpp"
#include "enums.hpp"
#include "explosion_type.hpp"
#include "sports.hpp"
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
    static std::vector<Car*> sSpawned; // the cars of "car", for the commands on one of them
    static size_t sUse;               // which one: "use:n", else the last spawned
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
            if (pCar)
            {
                sUse = sSpawned.size();
                sSpawned.push_back(pCar);
                fprintf(stderr, "FX_TEST: car %u model %d sprite %d at %p instance %d\n", static_cast<u32>(sUse), model, pCar->mCarSprite->mTypeSpriteIdx,
                        static_cast<void*>(pCar), pCar->mCarSprite->mInstanceId);
            }
        }
        // roll:n, the traffic's choice of a car n times in the player's zone: how many of each model, and how many of the
        // good and average places went to sports cars, the first twelve in order. roll:n:1 is as if none of them could spawn.
        else if (c.mName == "roll")
        {
            Player* pLocal = gGame_0x40->mLocalPlayer;
            const Sprite* pSprite = pLocal->mPlayerPed->mGameObject->mSpritePtr;
            gmp_zone_info* pZone = gMap_0x370->GetZoneInfoAt(pSprite->mXy.x.ToInt(), pSprite->mXy.y.ToInt());
            static u32 sModels[256];
            u32 suitable = 0, sports = 0, good = 0;
            char first[64] = "";
            for (s32 i = 0; i < static_cast<s32>(c.mArgs[0]) * 4 && pZone && suitable < static_cast<u32>(c.mArgs[0]); i++)
            {
                u16 category = 0;
                pLocal->mTrafficSpawnCounter = 100;
                const u32 model = gCarManager_6C->SelectTrafficCarModel(pLocal, pZone, Fix16(1), &category);
                if (category == 1 || category == 3) // good or average
                {
                    suitable++;
                    good += category == 1 ? 1 : 0;
                    sports += model >= static_cast<u32>(PortSports::kFirstModel) ? 1 : 0;
                    sModels[model & 0xFF]++;
                    if (c.mArgs[1] == 0)
                    {
                        PortSports::Spawned(model);
                    }
                    if (model >= static_cast<u32>(PortSports::kFirstModel) && sports <= 12)
                    {
                        snprintf(first + strlen(first), sizeof(first) - strlen(first), " %u", model);
                    }
                }
            }
            fprintf(stderr, "FX_TEST: roll %u suitable %u sports (%u good places):", suitable, sports, good);
            for (s32 m = PortSports::kFirstModel; m < PortSports::kFirstModel + PortSports::kModels; m++)
            {
                if (sModels[m])
                {
                    fprintf(stderr, " %d=%u", m, sModels[m]);
                }
            }
            fprintf(stderr, " first:%s\n", first);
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
        else if (c.mName == "use" && static_cast<size_t>(c.mArgs[0]) < sSpawned.size())
        {
            sUse = static_cast<size_t>(c.mArgs[0]);
        }
        else if (c.mName == "repair" && sUse < sSpawned.size())
        {
            sSpawned[sUse]->RepairDamage();
        }
        else if (c.mName == "wreck" && sUse < sSpawned.size())
        {
            sSpawned[sUse]->StartWreckCountdown();
        }
        else if (c.mName == "turn" && sUse < sSpawned.size()) // turn:degrees
        {
            sSpawned[sUse]->mCarSprite->set_angle(Ang16(static_cast<s16>(c.mArgs[0] * 4)));
        }
        else if (c.mName == "doors" && sUse < sSpawned.size())
        {
            sSpawned[sUse]->OpenAllDoors();
            fprintf(stderr, "FX_TEST: tick %u doors opening, %d of them\n", sTick, sSpawned[sUse]->GetDoorCount());
        }
        else if (c.mName == "remove" && sUse < sSpawned.size()) // its slot free for the next car
        {
            sSpawned[sUse]->SetDespawn3IfNot5_421490(); // as the game despawns one
        }
        else if (c.mName == "bloody") // bloody:x:y, a ped there hit hard by the car in use
        {
            Ped* pPed = gPedManager->SpawnPedAt(x, y, pPlayer->get_cam_z(), 0, Ang16(0));
            if (pPed && pPed->mGameObject && sUse < sSpawned.size())
            {
                pPed->SetPedType(ped_type::dummy_3);
                PortBloodEffects::Hit(sSpawned[sUse], pPed->mGameObject, Fix16_Point(Fix16(2), Fix16(2)));
                pPed->Kill();
            }
        }
        else if (c.mName == "traffic") // traffic:n, at most n cars of traffic from now on (0 for an empty road)
        {
            gPortTrafficCap = static_cast<s32>(c.mArgs[0]);
        }
        else if (c.mName == "crush" && sUse < sSpawned.size()) // the car in use into the level's first crusher
        {
            gCrusherPool_94->CrushCarWithCrusher(sSpawned[sUse], 0);
        }
        else if (c.mName == "autosave") // as AUTOSAVE writes it, the player where he is
        {
            fprintf(stderr, "FX_TEST: tick %u autosave %d\n", sTick, PortSaves::Autosave() ? 1 : 0);
        }
        else if (c.mName == "armour" && sUse < sSpawned.size())
        {
            sSpawned[sUse]->SetBulletproof();
        }
        // hit:side:along:model, a bullet into the car in use from its front (0), back (1), left (2) or right (3), "along"
        // 8-bit texels off the middle of that side.
        else if (c.mName == "hit" && sUse < sSpawned.size())
        {
            const Sprite* pSprite = sSpawned[sUse]->mCarSprite;
            const sprite_index* pIndex = PortBloodDraw::SpriteIndex(pSprite->mSpriteTypeEnum, pSprite->mTypeSpriteIdx);
            const s32 side = static_cast<s32>(c.mArgs[0]);
            const f32 end = pIndex->mHeight * 0.375f, flank = pIndex->mWidth * 0.21f, along = c.mArgs[1];
            const f32 lx = side < 2 ? along : (side == 2 ? flank : -flank);
            const f32 ly = side < 2 ? (side == 0 ? end : -end) : along;
            const f32 sin = Ang16::sine(pSprite->mRotation).ToFloat(), cos = Ang16::cosine(pSprite->mRotation).ToFloat();
            const f32 bx = pSprite->mXy.x.ToFloat() + (lx * cos + ly * sin) / 64.0f;
            const f32 by = pSprite->mXy.y.ToFloat() + (-lx * sin + ly * cos) / 64.0f;
            static const s32 kWay[4] = {180, 0, 270, 90};
            const s32 degrees = (pSprite->mRotation.rValue / 4 + kWay[side & 3]) % 360;
            Object* pBullet = gObject_5C->NewPhysicsObj(static_cast<s32>(c.mArgs[2]), Fix16(bx), Fix16(by), pPlayer->get_cam_z(),
                                                        Ang16(static_cast<s16>(degrees * 4)));
            if (pBullet)
            {
                if (!pPlayer->mPedRefIdx)
                {
                    pPlayer->mPedRefIdx = gPedRefTable_7F8->AllocForPed(pPlayer->mId);
                }
                pBullet->SetDamageOwner(pPlayer->get_ped_ref_idx());
                pBullet->SetMovementVector(Fix16_Point(Fix16(0), Fix16(0)));
            }
        }
        else if (c.mName == "mask" && sUse < sSpawned.size())
        {
            fprintf(stderr, "FX_TEST: tick %u art mask %08x\n", sTick, sSpawned[sUse]->mDamagedAreas.m_var);
        }
        else if (c.mName == "siren" && sUse < sSpawned.size())
        {
            sSpawned[sUse]->ToggleEmergencyLights();
        }
        else if (c.mName == "blast")
        {
            gObject_5C->CreateExplosion(x, y, pPlayer->get_cam_z(), Ang16(0), explosion_type::small_18, 0);
        }
        else if (c.mName == "weapon" && c.mArgs[0] >= 0.0f && c.mArgs[0] < weapon_type::car_bomb && !pCar) // weapon:type, in hand and loaded
        {
            Player* pLocal = gGame_0x40->mLocalPlayer;
            const s32 kind = static_cast<s32>(c.mArgs[0]);
            pLocal->AddWeaponWithAmmo(kind, 99);
            pLocal->mCurrWeaponIdx = static_cast<s16>(kind);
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
                if (pCar && pCar->mPhysics)
                {
                    fprintf(stderr, " speed %.3f", pCar->GetCarLinearSpeed().ToFloat());
                }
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
