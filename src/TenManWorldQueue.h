/*
 * 10 Man World - released under the MIT License, see LICENSE.
 */

/*
 * 10 Man World - the Dungeon Finder queue for groups of ten, for modules that send bots to it
 *
 * Players waiting here have the state LFG_STATE_QUEUED like everybody in the Dungeon Finder, but the finder itself
 * does not know them: a bot that queues normally never joins them. All functions may be called from any thread,
 * AddBot only from the world thread.
 */

#ifndef TEN_MAN_WORLD_QUEUE_H
#define TEN_MAN_WORLD_QUEUE_H

#include "Define.h"
#include "ObjectGuid.h"
#include "SharedDefines.h"

#include <ctime>
#include <set>
#include <vector>

class Player;

namespace TenManWorldQueue
{
    // Seats of one waiting group that bots may take.
    struct Seats
    {
        uint32 group = 0;               // for AddBot
        TeamId team = TEAM_ALLIANCE;
        uint8 role = 0;                 // one of lfg::LfgRoles
        uint32 count = 0;
        std::set<uint32> dungeons;      // the group may be sent to one of them
        uint8 minLevel = 0;             // of the players waiting
        uint8 maxLevel = 0;
        time_t waiting = 0;             // seconds
    };

    std::vector<Seats> OpenSeats();

    // Gives the bot a seat; it waits in the queue from then on. False: no such seat any more, or it may not enter.
    bool AddBot(uint32 group, Player* bot, uint8 role);

    // Whether this player, bot or group waits here.
    bool IsWaiting(ObjectGuid guid);
}

#endif
