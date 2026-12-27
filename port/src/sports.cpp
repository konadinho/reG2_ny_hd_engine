#include "sports.hpp"

#include "CarInfoTable.hpp"
#include "file.hpp"
#include "crt_stubs.hpp"
#include "debug.hpp"
#include "error.hpp"
#include "gtx_0x106C.hpp"
#include "saves.hpp"
#include "settings.hpp"

#include <stdio.h>
#include <string.h>
#include <time.h>

extern bool bStartNetworkGame;

namespace PortSports
{
namespace
{
// src\cars\sports\sports_cars.csv's sound_from column, models 88 to 107.
const u8 kSoundFrom[kModels] = {37, 2, 37, 2, 82, 46, 82, 47, 46, 44, 62, 44, 53, 62, 47, 2, 83, 70, 83, 46};

const u32 kMaxRecords = 256 - kFirstModel;
ModelPhysics* sPhysics;
u32 sRecords;

u8 sPack[kModels]; // this style's cars, shuffled
s32 sPackSize;
bool sUsed[kModels];
u32 sRandom; // its own: the game's generators go as without the mod
u8 sDeck[100];
s32 sDeckLeft;

u32 Random(u32 n)
{
    sRandom ^= sRandom << 13;
    sRandom ^= sRandom >> 17;
    sRandom ^= sRandom << 5;
    return sRandom % n;
}

// A chance of percent in 100, dealt from a shuffled hundred: every hundred places have exactly that many, so a short
// stretch of play gets the setting's share and not a lucky or unlucky run.
bool Chance(u32 percent)
{
    if (!sDeckLeft)
    {
        for (s32 i = 0; i < 100; i++)
        {
            const u32 j = Random(i + 1);
            sDeck[i] = sDeck[j];
            sDeck[j] = static_cast<u8>(i);
        }
        sDeckLeft = 100;
    }
    return sDeck[--sDeckLeft] < percent;
}

// car_info::rating's tens: 2 the good cars, which only a good car's place goes to.
bool GoodOnly(u8 model)
{
    return gGtx_0x106C->get_car_info_5AA3B0(model)->rating / 10 == 2;
}

void Shuffle()
{
    for (s32 i = sPackSize - 1; i > 0; i--)
    {
        const s32 j = static_cast<s32>(Random(i + 1));
        const u8 t = sPack[i];
        sPack[i] = sPack[j];
        sPack[j] = t;
    }
}

// The next car of the shuffled pack that fits the place, so that all of them appear; -1 when none fits.
s32 Next(bool bGood, s32 suppressed)
{
    for (s32 round = 0; round < 2; round++)
    {
        for (s32 i = 0; i < sPackSize; i++)
        {
            if (!sUsed[i] && sPack[i] != suppressed && (bGood || !GoodOnly(sPack[i])))
            {
                return sPack[i];
            }
        }
        // Every car that fits has been out: those come round again, those still waiting keep waiting.
        for (s32 i = 0; i < sPackSize; i++)
        {
            if (bGood || !GoodOnly(sPack[i]))
            {
                sUsed[i] = false;
            }
        }
    }
    return -1;
}
} // namespace

s32 SoundModel(s32 model)
{
    return model >= kFirstModel && model < kFirstModel + kModels ? kSoundFrom[model - kFirstModel] : model;
}

s32 RadioModel(s32 model)
{
    if (model < kFirstModel)
    {
        return model;
    }
    const s32 donor = SoundModel(model);
    switch (donor)
    {
        case 70: // radio
            return 37;
        case 82: // radio
            return 37;
        default:
            return donor;
    }
}

u32 BaseCarCount()
{
    u32 n = 0;
    for (s32 i = 0; i < kFirstModel; i++)
    {
        n += gGtx_0x106C->does_car_exist(static_cast<u8>(i)) ? 1 : 0;
    }
    return n;
}

void FreePhysics()
{
    delete[] sPhysics;
    sPhysics = NULL;
    sRecords = 0;
}

void LoadPhysics(ModelPhysics** pByModel)
{
    FreePhysics();
    if (gGtx_0x106C->get_number_of_cars() == BaseCarCount())
    {
        return;
    }

    static const char* const kFile = "data\\sports.gci";
    size_t file_size;
    void* pContent = File::ReadFileToBuffer(kFile, &file_size); // a missing file stops the game, which names it
    sPhysics = new ModelPhysics[kMaxRecords];
    u32 data_size = 0;
    char* pError = CarInfoTable::parse_gci_file(pContent, file_size, sPhysics, kMaxRecords * sizeof(ModelPhysics), &data_size);
    crt::free(pContent);
    if (pError != NULL || data_size % sizeof(ModelPhysics))
    {
        static char sName[64], sError[256];
        snprintf(sName, sizeof(sName), "%s", kFile);
        snprintf(sError, sizeof(sError), "%s", pError ? pError : "a record is cut short");
        FatalError(Gta2Error::BinmakeError, "port/src/sports.cpp", __LINE__, sName, sError);
    }

    sRecords = data_size / sizeof(ModelPhysics);
    for (u32 i = 0; i < sRecords; i++)
    {
        const u8 model = sPhysics[i].mModel;
        if (model >= kFirstModel && gGtx_0x106C->does_car_exist(model))
        {
            pByModel[model] = &sPhysics[i];
        }
    }
    for (s32 i = kFirstModel; i < 256; i++)
    {
        if (gGtx_0x106C->does_car_exist(static_cast<u8>(i)) && !pByModel[i])
        {
            static char sName[64], sError[64];
            snprintf(sName, sizeof(sName), "%s", kFile);
            snprintf(sError, sizeof(sError), "no record for car model %d", i);
            FatalError(Gta2Error::BinmakeError, "port/src/sports.cpp", __LINE__, sName, sError);
        }
    }
}

void ConvertMass()
{
    for (u32 i = 0; i < sRecords; i++)
    {
        sPhysics[i].ConvertMass();
    }
}

void Reset()
{
    if (!sRandom) // once a run, from the clock: each level deals its own order
    {
        sRandom = static_cast<u32>(time(NULL)) * 2654435761u | 1;
    }
    sPackSize = 0;
    sDeckLeft = 0;
    memset(sUsed, 0, sizeof(sUsed));
    for (s32 i = kFirstModel; i < kFirstModel + kModels; i++)
    {
        if (gGtx_0x106C->does_car_exist(static_cast<u8>(i)))
        {
            sPack[sPackSize++] = static_cast<u8>(i);
        }
    }
    Shuffle();
}

void Spawned(s32 model)
{
    for (s32 i = 0; i < sPackSize; i++)
    {
        if (sPack[i] == model)
        {
            sUsed[i] = true;
        }
    }
}

s32 Traffic(s32 model, bool bGood, s32 suppressed)
{
    static const u32 kPercent[4] = {0, 5, 12, 25};
    // None where the traffic must be the game's own: network games, and replays played or recorded.
    if (!sPackSize || bStartNetworkGame || PortSaves::Replaying() || bDo_release_replay)
    {
        return model;
    }
    const s32 level = PortSettings::SportsCars();
    if (!level || !Chance(kPercent[level]))
    {
        return model;
    }
    const s32 sports = Next(bGood, suppressed);
    return sports < 0 ? model : sports;
}
} // namespace PortSports
