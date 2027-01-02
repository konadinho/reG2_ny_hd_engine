// The registry as a text file in the game folder (gta2_registry.ini), one [key] section per key:
//   name = dword:<hex> | sz:<text> | hex:<bytes>   (read with or without the spaces around '=')
// Keys and value names ignore case, as in the Windows registry.
#include <windows.h>
#include <SDL3/SDL.h>
#include "../../src/languages.hpp"
#include <algorithm>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

#undef fopen

namespace
{
const char kFileName[] = "gta2_registry.ini";

struct Value
{
    DWORD mType;
    std::vector<BYTE> mData;
};

struct Key
{
    std::string mName; // as first written
    std::map<std::string, std::pair<std::string, Value>> mValues; // lower case name -> (name, value)
};

// Function-local: global constructors of the game read the registry.
std::map<std::string, Key>& Keys() // lower case path -> key
{
    static std::map<std::string, Key> sKeys;
    return sKeys;
}
bool sLoaded;
unsigned sGeneration; // port_RegistryGeneration

std::string Lower(const std::string& s)
{
    std::string r(s);
    for (char& c : r)
    {
        c = (char)tolower((unsigned char)c);
    }
    return r;
}

std::string RootName(HKEY root)
{
    if (root == HKEY_LOCAL_MACHINE)
    {
        return "HKLM";
    }
    if (root == HKEY_CURRENT_USER)
    {
        return "HKCU";
    }
    return "";
}

// Opened keys are pointers to Key; the predefined roots are not.
Key* FromHandle(HKEY h)
{
    if (!h || RootName(h) != "")
    {
        return NULL;
    }
    return reinterpret_cast<Key*>(h);
}

// While a menu is open its changes are saved as it closes: a save rewrites the file, tens of
// milliseconds on the 3DS, for each step of a setting.
bool sDeferSaves;
bool sUnsaved;
bool sReadOnly;

void Save()
{
    if (sReadOnly)
    {
        return;
    }
    if (sDeferSaves)
    {
        sUnsaved = true;
        return;
    }
    sUnsaved = false;
    FILE* f = fopen(kFileName, "w");
    if (!f)
    {
        return;
    }
    for (auto& k : Keys())
    {
        fprintf(f, "[%s]\n", k.second.mName.c_str());
        for (auto& v : k.second.mValues)
        {
            const Value& val = v.second.second;
            fprintf(f, "%s = ", v.second.first.c_str());
            if (val.mType == REG_DWORD && val.mData.size() == 4)
            {
                DWORD d;
                memcpy(&d, val.mData.data(), 4);
                fprintf(f, "dword:%08x\n", d);
            }
            else if (val.mType == REG_SZ)
            {
                fprintf(f, "sz:%s\n", reinterpret_cast<const char*>(val.mData.data()));
            }
            else
            {
                fprintf(f, "hex(%u):", val.mType);
                for (size_t i = 0; i < val.mData.size(); i++)
                {
                    fprintf(f, "%s%02x", i ? "," : "", val.mData[i]);
                }
                fprintf(f, "\n");
            }
        }
        fprintf(f, "\n");
    }
    fclose(f);
}

Key& GetKey(const std::string& path)
{
    Key& k = Keys()[Lower(path)];
    if (k.mName.empty())
    {
        k.mName = path;
    }
    return k;
}

void SetValue(Key& k, const std::string& name, DWORD type, const void* data, size_t size)
{
    sGeneration++;
    Value v;
    v.mType = type;
    v.mData.assign(static_cast<const BYTE*>(data), static_cast<const BYTE*>(data) + size);
    k.mValues[Lower(name)] = std::make_pair(name, v);
}

// What GTA2's installer writes and the game does not create itself, also in a file another program made (RecompLauncher's
// settings). True if it changed the settings.
bool SetDefaults()
{
    Key& freeloader = GetKey("HKLM\\Software\\freeloader.com\\GTA2");
    if (freeloader.mValues.count("cityinstalled"))
    {
        return false;
    }
    DWORD cities = 3;
    SetValue(freeloader, "CityInstalled", REG_DWORD, &cities, 4);
    return true;
}

// The intro on, once per profile (port_movie_default), as soon as the game has it; do_play_movie = 0
// set afterwards stays. True if it changed the settings.
bool EnableMovieOnce()
{
    Key& screen = GetKey("HKLM\\SOFTWARE\\DMA Design Ltd\\GTA2\\Screen");
    if (screen.mValues.count("port_movie_default") || GetFileAttributesA("data\\Movie\\intro.bik") == INVALID_FILE_ATTRIBUTES)
    {
        return false;
    }
    DWORD on = 1;
    SetValue(screen, "do_play_movie", REG_DWORD, &on, 4);
    SetValue(screen, "port_movie_default", REG_DWORD, &on, 4);
    return true;
}

// The Y2K Madness settings on, once per profile (port_y2k_madness_default). Only a setting the profile does not hold yet
// is set, so a value chosen before stays, and one switched off afterwards stays off. True if it changed the settings.
bool EnableY2kOnce()
{
    Key& screen = GetKey("HKLM\\SOFTWARE\\DMA Design Ltd\\GTA2\\Screen");
    if (screen.mValues.count("port_y2k_madness_default"))
    {
        return false;
    }
    static const char* const kOn[] = {"mod_y2k_madness_art",        "port_car_lights_ini",   "gl_lamp_hemisphere", "gl_hires_textures",
                                      "gl_emissive",            "gl_emissive_lights",    "gl_sprite_specular", "gl_day_reflections",
                                      "gl_ped_inbetweens",      "port_minimap_custom",   "hud_carname_bottom", "hud_brief_backdrop",
                                      "gl_sun_shadows",         "gl_sprite_sun_shadows", "gibs",               "gibs_car",
                                      "gl_wet_blood"};
    const DWORD on = 1;
    for (const char* pName : kOn)
    {
        if (!screen.mValues.count(Lower(pName)))
        {
            SetValue(screen, pName, REG_DWORD, &on, 4);
        }
    }
    // The dusk window (17:30 to 20:30, in tenths of an hour) and the night tint of the mod's look.
    const DWORD duskStart = 175, duskEnd = 205;
    if (!screen.mValues.count("day_dusk_start") && !screen.mValues.count("day_dusk_end") && !screen.mValues.count("day_night_tint"))
    {
        SetValue(screen, "day_dusk_start", REG_DWORD, &duskStart, 4);
        SetValue(screen, "day_dusk_end", REG_DWORD, &duskEnd, 4);
        static const char kTint[] = "0.92,0.96,1.08";
        SetValue(screen, "day_night_tint", REG_SZ, kTint, sizeof(kTint));
    }
    SetValue(screen, "port_y2k_madness_default", REG_DWORD, &on, 4);
    return true;
}

// Unless the stored language has its data\<code>.gxt (a port language: its translation and e.gxt): the system's
// first one there, else English, else the first there. True if it changed the settings.
bool ChooseLanguage()
{
    Key& option = GetKey("HKLM\\SOFTWARE\\DMA Design Ltd\\GTA2\\Option");
    const auto installed = [](const std::string& code)
    {
        if (code.size() > 1)
        {
            return PortLanguages::HasTranslation(code.c_str()) && GetFileAttributesA("data\\e.gxt") != INVALID_FILE_ATTRIBUTES;
        }
        char path[] = "data\\?.gxt";
        path[5] = code.empty() ? 0 : code[0];
        return path[5] && strchr("efgisjr", path[5]) && GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
    };
    auto it = option.mValues.find("language");
    if (it != option.mValues.end() && !it->second.second.mData.empty())
    {
        const auto& data = it->second.second.mData;
        const std::string stored(data.begin(), std::find(data.begin(), data.end(), 0));
        if (installed(stored))
        {
            return false;
        }
    }
    std::vector<std::string> order;
    if (SDL_Locale** ppLocales = SDL_GetPreferredLocales(NULL))
    {
        for (int i = 0; ppLocales[i]; i++)
        {
            const char* pLanguage = ppLocales[i]->language;
            for (const char* pCode : {"ene", "frf", "deg", "iti", "ess"})
            {
                if (strncmp(pLanguage, pCode, 2) == 0)
                {
                    order.push_back(std::string(1, pCode[2]));
                }
            }
            for (const char* pCode : {"pl", "nl", "ru", "uk", "tr"})
            {
                if (strcmp(pLanguage, pCode) == 0)
                {
                    order.push_back(pCode);
                }
            }
            if (strcmp(pLanguage, "pt") == 0)
            {
                order.push_back(ppLocales[i]->country && strcmp(ppLocales[i]->country, "BR") == 0 ? "pt_BR" : "pt_PT");
            }
        }
        SDL_free(ppLocales);
    }
    for (const char* pCode : {"e", "f", "g", "i", "s"})
    {
        order.push_back(pCode);
    }
    for (const std::string& code : order)
    {
        if (installed(code))
        {
            SetValue(option, "language", REG_SZ, code.c_str(), static_cast<DWORD>(code.size() + 1));
            return true;
        }
    }
    return false;
}

void Load()
{
    if (sLoaded)
    {
        return;
    }
    sLoaded = true;
    FILE* f = fopen(kFileName, "r");
    if (!f)
    {
        SetDefaults();
        EnableMovieOnce();
        EnableY2kOnce();
        ChooseLanguage();
        Save();
        return;
    }
    char line[4096];
    Key* pKey = NULL;
    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '[')
        {
            char* end = strrchr(line, ']');
            if (end)
            {
                *end = 0;
            }
            pKey = &GetKey(line + 1);
            continue;
        }
        char* eq = strchr(line, '=');
        if (!pKey || !eq)
        {
            continue;
        }
        const char* v = eq + 1 + strspn(eq + 1, " ");
        while (eq > line && eq[-1] == ' ')
        {
            eq--;
        }
        *eq = 0;
        const std::string name(line);
        if (strncmp(v, "dword:", 6) == 0)
        {
            DWORD d = strtoul(v + 6, NULL, 16);
            SetValue(*pKey, name, REG_DWORD, &d, 4);
        }
        else if (strncmp(v, "sz:", 3) == 0)
        {
            SetValue(*pKey, name, REG_SZ, v + 3, strlen(v + 3) + 1);
        }
        else if (strncmp(v, "hex(", 4) == 0)
        {
            char* p;
            const DWORD type = strtoul(v + 4, &p, 10);
            std::vector<BYTE> bytes;
            if (*p == ')' && p[1] == ':')
            {
                p += 2;
                while (*p)
                {
                    bytes.push_back((BYTE)strtoul(p, &p, 16));
                    if (*p == ',')
                    {
                        p++;
                    }
                }
            }
            SetValue(*pKey, name, type, bytes.data(), bytes.size());
        }
    }
    fclose(f);
    if (SetDefaults() | EnableMovieOnce() | EnableY2kOnce() | ChooseLanguage())
    {
        Save();
    }
}

LONG Open(HKEY root, LPCSTR subKey, PHKEY pResult, bool create)
{
    Load();
    std::string path;
    if (Key* pParent = FromHandle(root))
    {
        path = pParent->mName;
    }
    else
    {
        path = RootName(root);
    }
    if (subKey && *subKey)
    {
        path += "\\";
        path += subKey;
    }
    auto it = Keys().find(Lower(path));
    if (it == Keys().end())
    {
        if (!create)
        {
            *pResult = NULL;
            return ERROR_FILE_NOT_FOUND;
        }
        *pResult = reinterpret_cast<HKEY>(&GetKey(path));
        Save();
        return ERROR_SUCCESS;
    }
    *pResult = reinterpret_cast<HKEY>(&it->second);
    return ERROR_SUCCESS;
}
void SaveUnsaved()
{
    sDeferSaves = false;
    if (sUnsaved)
    {
        Save();
    }
}
} // namespace

// Y2K MADNESS ART, for crt.cpp's file opening: read here, not through the Win32 calls the game makes.
bool port_ModArtOn()
{
    Load();
    const auto key = Keys().find(Lower("HKLM\\SOFTWARE\\DMA Design Ltd\\GTA2\\Screen"));
    if (key == Keys().end())
    {
        return false;
    }
    const auto value = key->second.mValues.find("mod_y2k_madness_art");
    if (value == key->second.mValues.end())
    {
        return false;
    }
    const Value& v = value->second.second;
    return v.mType == REG_DWORD && !v.mData.empty() && v.mData[0] != 0;
}

unsigned port_RegistryGeneration()
{
    return sGeneration;
}

void port_RegistryReadOnly()
{
    sReadOnly = true;
}

void port_FlushRegistry()
{
    if (sUnsaved)
    {
        const bool defer = sDeferSaves;
        sDeferSaves = false;
        Save();
        sDeferSaves = defer;
    }
}

void port_DeferRegistrySaves(bool defer)
{
    static bool sAtExit;
    if (defer && !sAtExit)
    {
        sAtExit = true;
        atexit(SaveUnsaved);
    }
    sDeferSaves = defer;
    if (!defer)
    {
        SaveUnsaved();
    }
}

extern "C" {

LSTATUS WINAPI RegOpenKeyExA(HKEY root, LPCSTR subKey, DWORD, REGSAM, PHKEY pResult)
{
    return Open(root, subKey, pResult, false);
}

LSTATUS WINAPI RegOpenKeyA(HKEY root, LPCSTR subKey, PHKEY pResult)
{
    return Open(root, subKey, pResult, true);
}

LSTATUS WINAPI RegCreateKeyExA(HKEY root, LPCSTR subKey, DWORD, LPSTR, DWORD, REGSAM, LPSECURITY_ATTRIBUTES, PHKEY pResult, LPDWORD pDisposition)
{
    if (pDisposition)
    {
        *pDisposition = REG_OPENED_EXISTING_KEY;
    }
    return Open(root, subKey, pResult, true);
}

LSTATUS WINAPI RegCloseKey(HKEY)
{
    return ERROR_SUCCESS;
}

LSTATUS WINAPI RegQueryValueExA(HKEY h, LPCSTR name, LPDWORD, LPDWORD pType, LPBYTE pData, LPDWORD pSize)
{
    Key* pKey = FromHandle(h);
    if (!pKey)
    {
        return ERROR_INVALID_HANDLE;
    }
    auto it = pKey->mValues.find(Lower(name ? name : ""));
    if (it == pKey->mValues.end())
    {
        return ERROR_FILE_NOT_FOUND;
    }
    const Value& v = it->second.second;
    if (pType)
    {
        *pType = v.mType;
    }
    if (pData)
    {
        if (!pSize || *pSize < v.mData.size())
        {
            if (pSize)
            {
                *pSize = (DWORD)v.mData.size();
            }
            return ERROR_MORE_DATA;
        }
        memcpy(pData, v.mData.data(), v.mData.size());
    }
    if (pSize)
    {
        *pSize = (DWORD)v.mData.size();
    }
    return ERROR_SUCCESS;
}

LSTATUS WINAPI RegSetValueExA(HKEY h, LPCSTR name, DWORD, DWORD type, const BYTE* pData, DWORD size)
{
    Key* pKey = FromHandle(h);
    if (!pKey)
    {
        return ERROR_INVALID_HANDLE;
    }
    // The game writes some values unchanged at each start, and a save rewrites the file.
    const std::map<std::string, std::pair<std::string, Value>>::const_iterator it = pKey->mValues.find(Lower(name ? name : ""));
    if (it != pKey->mValues.end() && it->second.second.mType == type && it->second.second.mData.size() == size &&
        (!size || memcmp(it->second.second.mData.data(), pData, size) == 0))
    {
        return ERROR_SUCCESS;
    }
    SetValue(*pKey, name ? name : "", type, pData, size);
    Save();
    return ERROR_SUCCESS;
}

LSTATUS WINAPI RegDeleteValueA(HKEY h, LPCSTR name)
{
    Key* pKey = FromHandle(h);
    if (!pKey || !pKey->mValues.erase(Lower(name ? name : "")))
    {
        return ERROR_FILE_NOT_FOUND;
    }
    sGeneration++;
    Save();
    return ERROR_SUCCESS;
}

} // extern "C"
