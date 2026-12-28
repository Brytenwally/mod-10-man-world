/*
 * 10 Man World - released under the MIT License, see LICENSE.
 */

/*
 * 10 Man World - what differs between the cores the module runs on
 *
 * - Brytenwally/azerothcore-wotlk-coa (with patches/mod-10-man-world-core.patch applied)
 * - Brytenwally/AzerothCore_FTA, "From The Ashes" (the hooks are part of the core). It has NPCbots, its own
 *   creature rates (MapCreatureRates) and encounters that own their tuning.
 */

#ifndef TEN_MAN_WORLD_COMPAT_H
#define TEN_MAN_WORLD_COMPAT_H

#include "Creature.h"
#include "Map.h"

#if __has_include("botmgr.h")
#define TEN_MAN_WORLD_FTA 1
#include "DataMap.h"
#include "botconfig.h"
#include "botmgr.h"
#include <algorithm>
#include <array>
#else
#define TEN_MAN_WORLD_FTA 0
#endif

namespace TenManWorld
{
    // What a missing config file means. On From The Ashes the module is built into servers whose owners did not ask
    // for it: it does nothing until its config file is installed.
    constexpr bool ENABLED_WITHOUT_CONFIG = !TEN_MAN_WORLD_FTA;

    template <typename MapType>
    bool IsScriptedPrivateInstance(MapType const* map)
    {
        if constexpr (requires { map->IsScriptedPrivateInstance(); })
            return map->IsScriptedPrivateInstance();
        else
            return false;
    }

    // NPCbots and their pets fight for the players.
    inline bool IsNpcBotOrPet([[maybe_unused]] Unit const* unit)
    {
#if TEN_MAN_WORLD_FTA
        return unit->IsNPCBotOrPet();
#else
        return false;
#endif
    }

    // Encounters and instances whose own code sets the creatures' health and damage. From The Ashes' creature
    // rates skip the same ones.
    inline bool OwnsItsTuning([[maybe_unused]] Map const* map, [[maybe_unused]] uint32 entry)
    {
#if TEN_MAN_WORLD_FTA
        // The Dark Portal siege, its vanguard and the Well of Eternity: made for 10 to 25 players
        constexpr std::array<uint32, 3> maps = { 901, 902, 939 };
        if (std::ranges::find(maps, map->GetId()) != maps.end())
            return true;

        // HolidayEncounter::IsManagedEntry: Coren Direbrew, the Headless Horseman, Ahune and their helpers
        constexpr std::array<uint32, 15> holiday = { 23545, 23682, 23694, 23775, 23795, 23872, 25740, 25755, 25756,
            25757, 25865, 26338, 26764, 26776, 26822 };
        if (std::ranges::find(holiday, entry) != holiday.end())
            return true;

        // An active Timewalking instance (mod-timewalking)
        return map->IsDungeon() && map->CustomData.Get<DataMap::Base>("Timewalking.McrExcluded");
#else
        return false;
#endif
    }
}

#endif
