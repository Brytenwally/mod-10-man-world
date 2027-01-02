/*
 * 10 Man World - released under the MIT License, see LICENSE.
 */

/*
 * 10 Man World - Dungeon Finder
 *
 * Everybody who joins the Dungeon Finder for a random or specific dungeon, alone, with a party or with a raid, waits in
 * a queue of their own for a group of ten: the seats of an ordinary party and free ones for any role. Players who want
 * the same dungeon are put together, and bots may take the other seats (TenManWorldQueue.h). A full group becomes a
 * Dungeon Finder raid and is teleported into the dungeon, with the usual random dungeon rewards, cooldown and buff.
 *
 * With Instant = 1 only raids are handled: without a role check and a queue they are sent in as they are.
 */

#include "Chat.h"
#include "Config.h"
#include "Containers.h"
#include "GameTime.h"
#include "Group.h"
#include "GroupMgr.h"
#include "LFGMgr.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "PlayerScript.h"
#include "RBAC.h"
#include "ScriptMgr.h"
#include "SharedDefines.h"
#include "TenManWorldCompat.h"
#include "TenManWorldQueue.h"
#include "TenManWorldQueueRules.h"
#include "World.h"
#include "WorldScript.h"
#include "WorldSession.h"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

using namespace lfg;

namespace Rules = TenManWorldQueueRules;

namespace
{
    constexpr char ENABLE_CONFIG_KEY[] = "TenManWorld.DungeonFinder.Enable";
    constexpr char MAX_MEMBERS_CONFIG_KEY[] = "TenManWorld.DungeonFinder.MaxMembers";
    constexpr uint32 DEFAULT_MAX_MEMBERS = 10;
    constexpr uint32 UPDATE_INTERVAL = IN_MILLISECONDS;
    constexpr time_t STATUS_SECONDS = 10;

    std::atomic<bool> g_enabled = true;
    std::atomic<bool> g_instant = false;
    std::atomic<bool> g_fillWithBots = true;
    std::atomic<uint32> g_maxMembers = DEFAULT_MAX_MEMBERS;

    bool IsDungeonSelection(LfgDungeonSet const& dungeons)
    {
        if (dungeons.empty())
            return false;

        for (uint32 dungeonId : dungeons)
        {
            switch (sLFGMgr->GetDungeonType(dungeonId))
            {
                case LFG_TYPE_RANDOM:
                case LFG_TYPE_DUNGEON:
                case LFG_TYPE_HEROIC:
                    break;
                default:
                    return false;
            }
        }

        return true;
    }

    uint8 AssignedRole(uint8 chosenRoles)
    {
        uint8 const roles = chosenRoles & (PLAYER_ROLE_TANK | PLAYER_ROLE_HEALER | PLAYER_ROLE_DAMAGE);
        return roles ? roles : PLAYER_ROLE_DAMAGE;
    }

    // The role a member other than the leader gets.
    uint8 MemberRole(Player const* member)
    {
        uint8 const roles = sLFGMgr->GetRoles(member->GetGUID());
#if TEN_MAN_WORLD_FTA
        // A playerbot of a CoA class that can heal or deal damage plays the role of its Dungeon Finder seat. If it
        // never chose one, it must not get "damage" here: without a role it follows its talents.
        if (!(roles & (PLAYER_ROLE_TANK | PLAYER_ROLE_HEALER | PLAYER_ROLE_DAMAGE))
            && IsAscensionClass(member->getClass()))
            return 0;
#endif
        return AssignedRole(roles);
    }

#if TEN_MAN_WORLD_FTA
    // The NPCbots of a member that are in the group, with their roles. False: they may not use the Dungeon Finder.
    bool AddNpcBots(Player* member, Group const* group, LfgGuidSet& guids, LfgRolesMap& roles)
    {
        if (!member->HaveBot())
            return true;

        for (auto const& [guid, bot] : *member->GetBotMgr()->GetBotMap())
        {
            if (!bot || !group->IsMember(guid))
                continue;

            if (!BotCfg::IsNpcBotDungeonFinderEnabled())
                return false;

            uint8 role = PLAYER_ROLE_DAMAGE;
            if (bot->GetBotRoles() & BOT_ROLE_TANK)
                role = PLAYER_ROLE_TANK;
            else if (bot->GetBotRoles() & BOT_ROLE_HEAL)
                role = PLAYER_ROLE_HEALER;

            guids.insert(guid);
            roles[guid] = role;
        }

        return true;
    }
#endif

    LfgJoinResult CheckMember(Player* member, bool isLeader, bool random)
    {
        if (!member->GetSession()->HasPermission(rbac::RBAC_PERM_JOIN_DUNGEON_FINDER))
            return isLeader ? LFG_JOIN_NOT_MEET_REQS : LFG_JOIN_PARTY_NOT_MEET_REQS;

        bool const queuedForBattleground = member->InBattlegroundQueue()
            && !sWorld->getBoolConfig(CONFIG_ALLOW_JOIN_BG_AND_LFG);
        if (member->InBattleground() || queuedForBattleground)
            return LFG_JOIN_USING_BG_SYSTEM;

        if (member->HasAura(LFG_SPELL_DUNGEON_DESERTER))
            return isLeader ? LFG_JOIN_DESERTER : LFG_JOIN_PARTY_DESERTER;

        if (random && member->HasAura(LFG_SPELL_DUNGEON_COOLDOWN))
            return isLeader ? LFG_JOIN_RANDOM_COOLDOWN : LFG_JOIN_PARTY_RANDOM_COOLDOWN;

        return LFG_JOIN_OK;
    }

    void SendGroupFound(Player* member, LfgDungeonSet const& selected, std::string const& comment)
    {
        WorldSession* session = member->GetSession();
        session->SendLfgUpdateParty(LfgUpdateData(LFG_UPDATETYPE_JOIN_QUEUE, selected, comment));
        session->SendLfgUpdateParty(LfgUpdateData(LFG_UPDATETYPE_GROUP_FOUND));
        session->SendLfgUpdatePlayer(LfgUpdateData(LFG_UPDATETYPE_REMOVED_FROM_QUEUE));
        session->SendLfgUpdateParty(LfgUpdateData(LFG_UPDATETYPE_REMOVED_FROM_QUEUE));
    }

    // The random dungeon in the selection, 0 for specific dungeons. False: a random one among others.
    bool FindRandomDungeon(Player* player, LfgDungeonSet const& dungeons, uint32& randomDungeonId)
    {
        for (uint32 dungeonId : dungeons)
        {
            if (sLFGMgr->GetDungeonType(dungeonId) != LFG_TYPE_RANDOM)
                continue;

            if (dungeons.size() > 1)
                return false;

            randomDungeonId = dungeonId;
            sScriptMgr->OnPlayerQueueRandomDungeon(player, randomDungeonId);
        }

        return true;
    }

    LfgJoinResultData LaunchInstantDungeon(Player* leader, Group* group, uint8 leaderRoles,
        LfgDungeonSet const& dungeons, std::string const& comment)
    {
        LfgJoinResultData joinData;
        ObjectGuid const gguid = group->GetGUID();

        if (group->isLFGGroup() && sLFGMgr->GetState(gguid) != LFG_STATE_FINISHED_DUNGEON)
        {
            joinData.result = LFG_JOIN_PARTY_NOT_MEET_REQS;
            return joinData;
        }

        if (group->GetMembersCount() > g_maxMembers)
        {
            joinData.result = LFG_JOIN_TOO_MUCH_MEMBERS;
            return joinData;
        }

        uint32 randomDungeonId = 0;
        if (!FindRandomDungeon(leader, dungeons, randomDungeonId))
        {
            joinData.result = LFG_JOIN_DUNGEON_INVALID;
            return joinData;
        }

        std::vector<Player*> members;
        LfgGuidSet memberGuids;
        LfgRolesMap roles;
        for (GroupReference* itr = group->GetFirstMember(); itr != nullptr; itr = itr->next())
        {
            Player* member = itr->GetSource();
            if (!member)
                continue;

            bool const isLeader = member == leader;
            joinData.result = CheckMember(member, isLeader, randomDungeonId != 0);
            if (joinData.result != LFG_JOIN_OK)
                return joinData;

            members.push_back(member);
            memberGuids.insert(member->GetGUID());
            roles[member->GetGUID()] = isLeader ? AssignedRole(leaderRoles) : MemberRole(member);

#if TEN_MAN_WORLD_FTA
            if (!AddNpcBots(member, group, memberGuids, roles))
            {
                ChatHandler(leader->GetSession()).SendSysMessage(
                    "Using npcbots in Dungeon Finder is restricted. Contact your administration.");
                joinData.result = LFG_JOIN_PARTY_NOT_MEET_REQS;
                return joinData;
            }
#endif
        }

        if (memberGuids.size() != group->GetMembersCount())
        {
            joinData.result = LFG_JOIN_DISCONNECTED;
            return joinData;
        }

        LfgDungeonSet candidates = randomDungeonId ? sLFGMgr->GetDungeonsByRandom(randomDungeonId) : dungeons;
        for (Player* member : members)
            sLFGMgr->InitializeLockedDungeons(member, group);

        sLFGMgr->GetCompatibleDungeons(candidates, memberGuids, joinData.lockmap, randomDungeonId);
        if (candidates.empty())
        {
            joinData.result = LFG_JOIN_PARTY_NOT_MEET_REQS;
            return joinData;
        }

        LfgDungeonSet const playable = sLFGMgr->FilterCooldownDungeons(candidates, roles);
        uint32 const dungeonId = Acore::Containers::SelectRandomContainerElement(playable);

        LfgDungeonSet selected;
        if (randomDungeonId)
            selected.insert(randomDungeonId);
        else
            selected = dungeons;

        LfgProposal proposal(dungeonId);
        proposal.leader = leader->GetGUID();
        proposal.state = LFG_PROPOSAL_SUCCESS;

        sLFGMgr->SetComment(leader->GetGUID(), comment);
        sLFGMgr->SetLeader(gguid, leader->GetGUID());
        leader->GetSession()->SendLfgJoinResult(joinData);

        for (ObjectGuid const& guid : memberGuids)
        {
            uint8 const role = roles[guid] | (guid == proposal.leader ? PLAYER_ROLE_LEADER : 0);

            LfgProposalPlayer& proposalPlayer = proposal.players[guid];
            proposalPlayer.role = role;
            proposalPlayer.group = gguid;
            proposalPlayer.accept = LFG_ANSWER_AGREE;

            sLFGMgr->SetGroup(guid, gguid);
            sLFGMgr->AddPlayerToGroup(gguid, guid);
            sLFGMgr->SetSelectedDungeons(guid, selected);
            sLFGMgr->SetRoles(guid, role);
            sLFGMgr->SetState(guid, LFG_STATE_DUNGEON);
        }

        for (Player* member : members)
            SendGroupFound(member, selected, comment);

        LOG_DEBUG("module", "10 Man World: raid {} led by {} ({} members) sent to dungeon {} (random {}).",
            gguid.ToString(), leader->GetName(), memberGuids.size(), dungeonId, randomDungeonId);

        sLFGMgr->MakeNewGroup(proposal);
        return joinData;
    }

    // ---- The queue for groups of ten ----

    struct Waiting
    {
        ObjectGuid guid;
        uint8 roles = 0;    // those a player can play; the one seat of a bot
    };

    // A player, party or raid in the queue, with the bots called for it.
    struct Entry
    {
        uint32 id = 0;
        ObjectGuid leader;
        ObjectGuid group;               // empty: a player alone
        TeamId team = TEAM_ALLIANCE;
        std::vector<Waiting> members;   // players and their NPCbots
        std::vector<Waiting> bots;
        LfgDungeonSet selected;         // as chosen in the Dungeon Finder
        LfgDungeonSet dungeons;         // the ones it may be sent to
        uint32 randomDungeonId = 0;
        std::string comment;
        uint8 minLevel = 0;
        uint8 maxLevel = 0;
        time_t joined = 0;
        time_t nextStatus = 0;
        time_t nextMessage = 0;
        std::size_t messageCount = 0;   // the group's size in the last message

        ObjectGuid Key() const { return group ? group : leader; }
    };

    // Entries that go together.
    struct Party
    {
        std::vector<Entry*> entries;
        LfgGuidSet guids;
        std::vector<Waiting> members;   // the bots last
        std::vector<uint8> assigned;    // one role for each member
        LfgDungeonSet dungeons;
        Rules::Roles roles;
    };

    std::recursive_mutex g_queueLock;
    std::vector<std::unique_ptr<Entry>> g_entries;  // the longest waiting first
    std::atomic<bool> g_anyWaiting = false;
    Rules::Plan g_plan;
    uint32 g_lastEntryId = 0;
    uint32 g_updateTimer = 0;

    template <typename SessionType>
    bool IsBotSession(SessionType const* session)
    {
        if constexpr (requires { session->IsBot(); })
            return session->IsBot();
        else
            return false;
    }

    bool IsRealPlayer(Player const* player) { return !IsBotSession(player->GetSession()); }

    bool HasRealPlayer(Player* player, Group const* group)
    {
        if (!group)
            return IsRealPlayer(player);

        for (GroupReference const* itr = group->GetFirstMember(); itr != nullptr; itr = itr->next())
            if (Player const* member = itr->GetSource())
                if (IsRealPlayer(member))
                    return true;

        return false;
    }

    // The roles a member can take. Whoever never chose one gets those of the specialization, or any.
    uint8 PlayableRoles(Player* member, uint8 chosen)
    {
        uint8 roles = chosen & Rules::ANY;
        bool const bot = !IsRealPlayer(member);
#if TEN_MAN_WORLD_FTA
        if (IsAscensionClass(member->getClass()))
        {
            // What a bot played last may be from another specialization or another seat.
            if (!roles || bot)
                roles = Rules::ANY;
            sScriptMgr->OnPlayerSelectLfgRoles(member, roles);
            return (roles & Rules::ANY) ? (roles & Rules::ANY) : uint8(PLAYER_ROLE_DAMAGE);
        }
#endif
        if (roles)
            return roles;
        return bot ? uint8(PLAYER_ROLE_DAMAGE) : Rules::ANY;
    }

    std::string Seat(uint32 count, char const* name) { return Acore::StringFormat("{} {}", count, name); }

    std::string OpenSeatsText(Party const& party)
    {
        Rules::Roles const required = Rules::Required(party.roles, g_plan);
        uint32 const open = g_plan.size - uint32(party.members.size());
        std::vector<std::string> parts;
        if (required.tanks)
            parts.push_back(Seat(required.tanks, required.tanks == 1 ? "tank" : "tanks"));
        if (required.healers)
            parts.push_back(Seat(required.healers, required.healers == 1 ? "healer" : "healers"));
        if (required.damage)
            parts.push_back(Seat(required.damage, "damage"));
        if (open > required.Total())
            parts.push_back(Seat(open - required.Total(), "of any role"));

        std::string text;
        for (std::string const& part : parts)
            text += (text.empty() ? "" : ", ") + part;
        return text;
    }

    void Tell(Entry const& entry, std::string const& text)
    {
        for (Waiting const& member : entry.members)
            if (Player* player = ObjectAccessor::FindConnectedPlayer(member.guid))
                if (IsRealPlayer(player))
                    ChatHandler(player->GetSession()).SendSysMessage(text);
    }

    // Takes a bot out of the queue.
    void Release(ObjectGuid bot)
    {
        if (sLFGMgr->GetState(bot) == LFG_STATE_QUEUED)
            sLFGMgr->LeaveLfg(bot);
    }

    void Drop(uint32 id)
    {
        auto const itr = std::find_if(g_entries.begin(), g_entries.end(),
            [id](std::unique_ptr<Entry> const& entry) { return entry->id == id; });
        if (itr == g_entries.end())
            return;

        // Out of the list first: leaving the Dungeon Finder can call back into this module.
        std::unique_ptr<Entry> const entry = std::move(*itr);
        g_entries.erase(itr);
        g_anyWaiting = !g_entries.empty();

        for (Waiting const& bot : entry->bots)
            Release(bot.guid);
        for (Waiting const& member : entry->members)
            if (member.guid.IsCreature() && sLFGMgr->GetState(member.guid) == LFG_STATE_QUEUED)
                sLFGMgr->SetState(member.guid, LFG_STATE_NONE);
        if (sLFGMgr->GetState(entry->Key()) == LFG_STATE_QUEUED)
            sLFGMgr->LeaveLfg(entry->Key());
    }

    Entry* FindEntry(ObjectGuid guid)
    {
        auto const isIn = [guid](std::vector<Waiting> const& list)
        {
            return std::any_of(list.begin(), list.end(), [guid](Waiting const& one) { return one.guid == guid; });
        };
        for (std::unique_ptr<Entry> const& entry : g_entries)
            if (entry->Key() == guid || isIn(entry->members) || isIn(entry->bots))
                return entry.get();
        return nullptr;
    }

    // Still in the queue with everybody it joined with. The Dungeon Finder's own code takes players out of their state
    // when they leave, log out or change their group.
    bool IsValid(Entry& entry)
    {
        if (sLFGMgr->GetState(entry.Key()) != LFG_STATE_QUEUED)
            return false;

        Group const* group = nullptr;
        if (entry.group)
        {
            group = sGroupMgr->GetGroupByGUID(entry.group.GetCounter());
            if (!group || group->GetMembersCount() != entry.members.size())
                return false;
            entry.leader = group->GetLeaderGUID();
        }

        for (Waiting const& member : entry.members)
        {
            if (group && !group->IsMember(member.guid))
                return false;
            if (member.guid.IsCreature())
                continue;
            Player const* player = ObjectAccessor::FindConnectedPlayer(member.guid);
            if (!player || player->GetGroup() != group || sLFGMgr->GetState(member.guid) != LFG_STATE_QUEUED)
                return false;
        }

        return true;
    }

    bool IsValidBot(ObjectGuid guid)
    {
        Player const* bot = ObjectAccessor::FindConnectedPlayer(guid);
        return bot && !bot->GetGroup() && sLFGMgr->GetState(guid) == LFG_STATE_QUEUED;
    }

    bool AnyIgnores(Party const& party, Entry const& entry)
    {
        for (Entry const* other : party.entries)
            for (Waiting const& one : other->members)
                for (Waiting const& two : entry.members)
                    if (!one.guid.IsCreature() && !two.guid.IsCreature() && LFGMgr::HasIgnore(one.guid, two.guid))
                        return true;
        return false;
    }

    // Adds players or a bot to a group. False: they do not fit, nothing changes.
    bool Join(Party& party, std::vector<Waiting> const& members, LfgDungeonSet const& dungeons, uint32 randomDungeonId)
    {
        std::vector<Waiting> all = party.members;
        all.insert(all.end(), members.begin(), members.end());
        std::vector<uint8> playable;
        LfgGuidSet guids;
        for (Waiting const& member : all)
        {
            playable.push_back(member.roles);
            guids.insert(member.guid);
        }

        auto assigned = Rules::Assign(playable, g_plan);
        if (!assigned || guids.size() != all.size())
            return false;

        LfgDungeonSet common = dungeons;
        if (!party.members.empty())
        {
            common.clear();
            std::set_intersection(party.dungeons.begin(), party.dungeons.end(), dungeons.begin(), dungeons.end(),
                std::inserter(common, common.end()));
        }
        LfgLockPartyMap locks;
        sLFGMgr->GetCompatibleDungeons(common, guids, locks, randomDungeonId);
        if (common.empty())
            return false;

        party.members = std::move(all);
        party.guids = std::move(guids);
        party.assigned = std::move(*assigned);
        party.dungeons = std::move(common);
        party.roles = Rules::Count(party.assigned);
        return true;
    }

    bool JoinBot(Party& party, Waiting const& bot)
    {
        Rules::Roles const seats = Rules::BotSeats(party.roles, g_plan);
        uint32 const open = bot.roles == PLAYER_ROLE_TANK ? seats.tanks
            : bot.roles == PLAYER_ROLE_HEALER ? seats.healers : seats.damage;
        return open && Join(party, { bot }, party.dungeons, party.entries.front()->randomDungeonId);
    }

    // Who goes with whom: the longest waiting first, each with everybody after them who fits; then their bots. Bots
    // without a seat any more, as a player took it, are returned.
    std::vector<Party> MakeParties(std::vector<ObjectGuid>* surplus = nullptr)
    {
        std::vector<Party> parties;
        bool const bothFactions = sWorld->getBoolConfig(CONFIG_ALLOW_TWO_SIDE_INTERACTION_GROUP);
        for (std::unique_ptr<Entry> const& entry : g_entries)
        {
            auto const itr = std::find_if(parties.begin(), parties.end(), [&](Party& party)
            {
                return (bothFactions || party.entries.front()->team == entry->team) && !AnyIgnores(party, *entry)
                    && Join(party, entry->members, entry->dungeons, entry->randomDungeonId);
            });
            if (itr != parties.end())
            {
                itr->entries.push_back(entry.get());
                continue;
            }

            Party party;
            if (!Join(party, entry->members, entry->dungeons, entry->randomDungeonId))
                continue;   // the settings or their locks changed: they wait until it fits again
            party.entries.push_back(entry.get());
            parties.push_back(std::move(party));
        }

        for (Party& party : parties)
            for (Entry* entry : party.entries)
                for (Waiting const& bot : entry->bots)
                    if (!JoinBot(party, bot) && surplus)
                        surplus->push_back(bot.guid);

        return parties;
    }

    void SendStatus(Party const& party, time_t now)
    {
        Rules::Roles const required = Rules::Required(party.roles, g_plan);
        for (Entry* entry : party.entries)
        {
            if (now >= entry->nextStatus)
            {
                entry->nextStatus = now + STATUS_SECONDS;
                // The client's window has the seats of an ordinary party.
                LfgQueueStatusData const status(*entry->selected.begin(), -1, -1, -1, -1, -1,
                    uint32(now - entry->joined), uint8(std::min<uint32>(required.tanks, LFG_TANKS_NEEDED)),
                    uint8(std::min<uint32>(required.healers, LFG_HEALERS_NEEDED)),
                    uint8(std::min<uint32>(required.damage, LFG_DPS_NEEDED)));
                for (Waiting const& member : entry->members)
                    LFGMgr::SendLfgQueueStatus(member.guid, status);
            }

            if (now >= entry->nextMessage && entry->messageCount != party.members.size())
            {
                entry->nextMessage = now + STATUS_SECONDS;
                entry->messageCount = party.members.size();
                Tell(*entry, Acore::StringFormat("Dungeon Finder: {} of {} found. Open: {}.", party.members.size(),
                    g_plan.size, OpenSeatsText(party)));
            }
        }
    }

    // Whether everybody can go now. Who may not enter any more leaves the queue.
    bool IsReady(Party const& party)
    {
        bool ready = true;
        std::vector<uint32> leaving;
        for (Entry* entry : party.entries)
        {
            auto const blocked = [&](Waiting const& one)
            {
                if (one.guid.IsCreature())
                    return false;
                Player* player = ObjectAccessor::FindConnectedPlayer(one.guid);
                if (!player)
                    return true;
                ready &= player->IsInWorld() && !player->IsBeingTeleported();
                return CheckMember(player, true, entry->randomDungeonId != 0) != LFG_JOIN_OK;
            };

            if (std::any_of(entry->members.begin(), entry->members.end(), blocked))
            {
                Tell(*entry, "Dungeon Finder: somebody in your group may not join a dungeon now. You left the queue.");
                leaving.push_back(entry->id);
            }
            std::erase_if(entry->bots, [&](Waiting const& bot)
            {
                if (!blocked(bot))
                    return false;
                Release(bot.guid);
                ready = false;
                return true;
            });
        }

        for (uint32 id : leaving)
            Drop(id);
        return ready && leaving.empty();
    }

    void Start(Party const& party)
    {
        Entry const first = *party.entries.front();
        Player* leader = ObjectAccessor::FindConnectedPlayer(first.leader);
        if (!leader)
            return;

        LfgRolesMap roles;
        for (std::size_t i = 0; i < party.members.size(); ++i)
            roles[party.members[i].guid] = party.assigned[i];

        // Everything about the members that is needed after they left the queue.
        struct Traveller
        {
            ObjectGuid guid;
            ObjectGuid group;
            LfgDungeonSet selected;
            std::string comment;
        };
        std::vector<Traveller> travellers;
        for (Entry const* entry : party.entries)
        {
            for (Waiting const& member : entry->members)
                travellers.push_back({ member.guid, entry->group, entry->selected, entry->comment });
            for (Waiting const& bot : entry->bots)
                if (party.guids.contains(bot.guid))
                    travellers.push_back({ bot.guid, ObjectGuid::Empty, entry->selected, "" });
            Tell(*entry, "Dungeon Finder: the group is complete.");
        }

        // Out of this queue. In the state of a proposal nobody leaves the Dungeon Finder when the groups change.
        std::set<uint32> ids;
        for (Entry const* entry : party.entries)
            ids.insert(entry->id);
        std::erase_if(g_entries, [&ids](std::unique_ptr<Entry> const& entry) { return ids.contains(entry->id); });
        g_anyWaiting = !g_entries.empty();
        for (Traveller const& traveller : travellers)
        {
            sLFGMgr->SetState(traveller.guid, LFG_STATE_PROPOSAL);
            if (traveller.group)
                sLFGMgr->SetState(traveller.group, LFG_STATE_PROPOSAL);
        }

        LfgDungeonSet const playable = sLFGMgr->FilterCooldownDungeons(party.dungeons, roles);
        uint32 const dungeonId = Acore::Containers::SelectRandomContainerElement(playable);

        bool const strangers = party.entries.size() > 1;
        // The first ones' group takes the others in. Strangers get the restrictions of a Dungeon Finder group.
        Group* group = leader->GetGroup();
        if (!group)
        {
            group = new Group();
            if (!group->Create(leader))
            {
                delete group;
                for (Traveller const& traveller : travellers)
                    sLFGMgr->SetState(traveller.guid, LFG_STATE_NONE);
                return;
            }
            sGroupMgr->AddGroup(group);
        }
        if (!group->isRaidGroup())
            group->ConvertToRaid();
        group->ConvertToLFG(strangers);

        ObjectGuid const gguid = group->GetGUID();
        sLFGMgr->SetState(gguid, LFG_STATE_PROPOSAL);
        sLFGMgr->SetLeader(gguid, leader->GetGUID());

        LfgProposal proposal(dungeonId);
        proposal.leader = leader->GetGUID();
        proposal.group = gguid;
        proposal.state = LFG_PROPOSAL_SUCCESS;
        for (Traveller const& traveller : travellers)
        {
            uint8 const role = roles[traveller.guid] | (traveller.guid == proposal.leader ? PLAYER_ROLE_LEADER : 0);
            LfgProposalPlayer& proposalPlayer = proposal.players[traveller.guid];
            proposalPlayer.role = role;
            proposalPlayer.group = traveller.group;
            proposalPlayer.accept = LFG_ANSWER_AGREE;

            sLFGMgr->SetSelectedDungeons(traveller.guid, traveller.selected);
            sLFGMgr->SetRoles(traveller.guid, role);
            sLFGMgr->SetState(traveller.guid, LFG_STATE_DUNGEON);
            if (Player* player = ObjectAccessor::FindConnectedPlayer(traveller.guid))
                SendGroupFound(player, traveller.selected, traveller.comment);
        }

        LOG_INFO("module", "10 Man World: {} members ({} tanks, {} healers, {} damage) led by {} sent to dungeon {} "
            "after {} s.", party.members.size(), party.roles.tanks, party.roles.healers, party.roles.damage,
            leader->GetName(), dungeonId, GameTime::GetGameTime().count() - first.joined);

        sLFGMgr->MakeNewGroup(proposal);
    }

    void UpdateQueue(uint32 diff)
    {
        g_updateTimer += diff;
        if (g_updateTimer < UPDATE_INTERVAL)
            return;
        g_updateTimer = 0;

        std::lock_guard<std::recursive_mutex> lock(g_queueLock);
        std::vector<uint32> leaving;
        for (std::unique_ptr<Entry> const& entry : g_entries)
        {
            std::erase_if(entry->bots, [](Waiting const& bot) { return !IsValidBot(bot.guid); });
            if (!g_enabled || g_instant || !IsValid(*entry))
                leaving.push_back(entry->id);
        }
        for (uint32 id : leaving)
            Drop(id);
        if (g_entries.empty())
            return;

        std::vector<ObjectGuid> surplus;
        std::vector<Party> const parties = MakeParties(&surplus);
        for (ObjectGuid const& bot : surplus)
        {
            if (Entry* entry = FindEntry(bot))
                std::erase_if(entry->bots, [&bot](Waiting const& one) { return one.guid == bot; });
            Release(bot);
        }

        time_t const now = GameTime::GetGameTime().count();
        for (Party const& party : parties)
        {
            if (party.members.size() < g_plan.size)
            {
                SendStatus(party, now);
                continue;
            }

            // Once entries are gone the other parties have to be made anew: they have their turn in a second.
            std::size_t const waiting = g_entries.size();
            if (IsReady(party))
                Start(party);
            if (g_entries.size() != waiting)
                return;
        }
    }

    LfgJoinResultData JoinQueue(Player* leader, Group* group, uint8 leaderRoles, LfgDungeonSet const& dungeons,
        std::string const& comment)
    {
        LfgJoinResultData joinData;
        ObjectGuid const key = group ? group->GetGUID() : leader->GetGUID();

        // Joining again starts over.
        if (Entry const* entry = FindEntry(key))
            Drop(entry->id);
        switch (sLFGMgr->GetState(key))
        {
            case LFG_STATE_ROLECHECK:
                sLFGMgr->LeaveLfg(key);
                break;
            case LFG_STATE_QUEUED:
                sLFGMgr->LeaveAllLfgQueues(leader->GetGUID(), true, group ? key : ObjectGuid::Empty);
                break;
            case LFG_STATE_PROPOSAL:
                joinData.result = LFG_JOIN_INTERNAL_ERROR;
                return joinData;
            default:
                break;
        }

        if (group && group->GetMembersCount() > g_plan.size)
        {
            joinData.result = LFG_JOIN_TOO_MUCH_MEMBERS;
            return joinData;
        }

        auto entry = std::make_unique<Entry>();
        if (!FindRandomDungeon(leader, dungeons, entry->randomDungeonId))
        {
            joinData.result = LFG_JOIN_DUNGEON_INVALID;
            return joinData;
        }

        std::vector<Player*> players;
        if (!group)
            players.push_back(leader);
        else
            for (GroupReference* itr = group->GetFirstMember(); itr != nullptr; itr = itr->next())
                if (Player* member = itr->GetSource())
                    players.push_back(member);

        LfgGuidSet guids;
        entry->minLevel = entry->maxLevel = leader->GetLevel();
        for (Player* member : players)
        {
            bool const isLeader = member == leader;
            joinData.result = CheckMember(member, isLeader, entry->randomDungeonId != 0);
            if (joinData.result != LFG_JOIN_OK)
                return joinData;

            guids.insert(member->GetGUID());
            entry->members.push_back({ member->GetGUID(),
                PlayableRoles(member, isLeader ? leaderRoles : sLFGMgr->GetRoles(member->GetGUID())) });
            if (IsRealPlayer(member))
            {
                entry->minLevel = std::min(entry->minLevel, member->GetLevel());
                entry->maxLevel = std::max(entry->maxLevel, member->GetLevel());
            }

#if TEN_MAN_WORLD_FTA
            LfgGuidSet npcBots;
            LfgRolesMap npcBotRoles;
            if (group && !AddNpcBots(member, group, npcBots, npcBotRoles))
            {
                ChatHandler(leader->GetSession()).SendSysMessage(
                    "Using npcbots in Dungeon Finder is restricted. Contact your administration.");
                joinData.result = LFG_JOIN_PARTY_NOT_MEET_REQS;
                return joinData;
            }
            for (ObjectGuid const& guid : npcBots)
            {
                guids.insert(guid);
                entry->members.push_back({ guid, npcBotRoles[guid] });
            }
#endif
        }

        if (group && guids.size() != group->GetMembersCount())
        {
            joinData.result = LFG_JOIN_DISCONNECTED;
            return joinData;
        }

        entry->dungeons = entry->randomDungeonId ? sLFGMgr->GetDungeonsByRandom(entry->randomDungeonId) : dungeons;
        for (Player* member : players)
            sLFGMgr->InitializeLockedDungeons(member, group);
        sLFGMgr->GetCompatibleDungeons(entry->dungeons, guids, joinData.lockmap, entry->randomDungeonId);
        if (entry->dungeons.empty())
        {
            joinData.result = group ? LFG_JOIN_PARTY_NOT_MEET_REQS : LFG_JOIN_NOT_MEET_REQS;
            return joinData;
        }

        std::vector<uint8> playable;
        for (Waiting const& member : entry->members)
            playable.push_back(member.roles);
        if (!Rules::Assign(playable, g_plan))
        {
            ChatHandler(leader->GetSession()).SendSysMessage(Acore::StringFormat(
                "Dungeon Finder: a group of {} needs at least {} tank, {} healer and {} damage. Your group has too many "
                "of one role.", g_plan.size, g_plan.needed.tanks, g_plan.needed.healers, g_plan.needed.damage));
            return LfgJoinResultData(LFG_JOIN_FAILED, LFG_ROLECHECK_WRONG_ROLES);
        }

        entry->id = ++g_lastEntryId;
        entry->leader = leader->GetGUID();
        entry->group = group ? key : ObjectGuid::Empty;
        entry->team = leader->GetTeamId();
        entry->comment = comment;
        entry->joined = GameTime::GetGameTime().count();
        if (entry->randomDungeonId)
            entry->selected.insert(entry->randomDungeonId);
        else
            entry->selected = dungeons;

        sLFGMgr->SetComment(leader->GetGUID(), comment);
        leader->GetSession()->SendLfgJoinResult(joinData);
        for (Waiting const& member : entry->members)
        {
            sLFGMgr->SetSelectedDungeons(member.guid, entry->selected);
            sLFGMgr->SetRoles(member.guid, member.roles);
            sLFGMgr->SetState(member.guid, LFG_STATE_QUEUED);
        }
        sLFGMgr->SetState(key, LFG_STATE_QUEUED);
        for (Player* member : players)
        {
            LfgUpdateData const joined(LFG_UPDATETYPE_JOIN_QUEUE, entry->selected, comment);
            if (!group)
                member->GetSession()->SendLfgUpdatePlayer(joined);
            else
            {
                member->GetSession()->SendLfgUpdateParty(joined);
                member->GetSession()->SendLfgUpdateParty(
                    LfgUpdateData(LFG_UPDATETYPE_ADDED_TO_QUEUE, entry->selected, comment));
            }
        }

        LOG_DEBUG("module", "10 Man World: {} joins the queue for groups of {} with {} members.", leader->GetName(),
            g_plan.size, entry->members.size());

        g_entries.push_back(std::move(entry));
        g_anyWaiting = true;
        return joinData;
    }

    bool IsSeasonal(LfgDungeonSet const& dungeons)
    {
        return std::any_of(dungeons.begin(), dungeons.end(), [](uint32 dungeonId)
        {
            LFGDungeonData const* dungeon = sLFGMgr->GetLFGDungeon(dungeonId);
            return dungeon && dungeon->seasonal;
        });
    }
}

std::vector<TenManWorldQueue::Seats> TenManWorldQueue::OpenSeats()
{
    std::vector<Seats> open;
    if (!g_anyWaiting || !g_fillWithBots)
        return open;

    std::lock_guard<std::recursive_mutex> lock(g_queueLock);
    time_t const now = GameTime::GetGameTime().count();
    for (Party const& party : MakeParties())
    {
        Seats seats;
        seats.group = party.entries.front()->id;
        seats.team = party.entries.front()->team;
        seats.dungeons = party.dungeons;
        seats.minLevel = party.entries.front()->minLevel;
        seats.maxLevel = party.entries.front()->maxLevel;
        seats.waiting = now - party.entries.front()->joined;
        for (Entry const* entry : party.entries)
        {
            seats.minLevel = std::min(seats.minLevel, entry->minLevel);
            seats.maxLevel = std::max(seats.maxLevel, entry->maxLevel);
        }

        Rules::Roles const roles = Rules::BotSeats(party.roles, g_plan);
        for (auto const& [role, count] : std::initializer_list<std::pair<uint8, uint32>>{
            { PLAYER_ROLE_TANK, roles.tanks }, { PLAYER_ROLE_HEALER, roles.healers },
            { PLAYER_ROLE_DAMAGE, roles.damage } })
        {
            if (!count)
                continue;
            seats.role = role;
            seats.count = count;
            open.push_back(seats);
        }
    }

    return open;
}

bool TenManWorldQueue::AddBot(uint32 group, Player* bot, uint8 role)
{
    if (!bot || bot->GetGroup() || !g_fillWithBots)
        return false;

    std::lock_guard<std::recursive_mutex> lock(g_queueLock);
    if (sLFGMgr->GetState(bot->GetGUID()) != LFG_STATE_NONE)
        return false;

    for (Party& party : MakeParties())
    {
        Entry* entry = party.entries.front();
        if (entry->id != group)
            continue;

        if (CheckMember(bot, true, entry->randomDungeonId != 0) != LFG_JOIN_OK)
            return false;
        sLFGMgr->InitializeLockedDungeons(bot, nullptr);
        Waiting const seat{ bot->GetGUID(), role };
        if (!JoinBot(party, seat))
            return false;

        entry->bots.push_back(seat);
        sLFGMgr->SetSelectedDungeons(seat.guid, entry->selected);
        sLFGMgr->SetRoles(seat.guid, role);
        sLFGMgr->SetState(seat.guid, LFG_STATE_QUEUED);
        return true;
    }

    return false;
}

bool TenManWorldQueue::IsWaiting(ObjectGuid guid)
{
    if (!g_anyWaiting)
        return false;

    std::lock_guard<std::recursive_mutex> lock(g_queueLock);
    return FindEntry(guid) != nullptr;
}

class TenManWorldDungeonFinderPlayerScript : public PlayerScript
{
public:
    TenManWorldDungeonFinderPlayerScript()
        : PlayerScript("TenManWorldDungeonFinderPlayerScript",
            { PLAYERHOOK_CAN_JOIN_LFG, PLAYERHOOK_ON_INSTANCE_PLAYER_LIMIT }) { }

    bool OnPlayerCanJoinLfg(Player* player, uint8 roles, std::set<uint32>& dungeons,
        std::string const& comment) override
    {
        if (!g_enabled)
            return true;

        Group* group = player->GetGroup();
        bool const raid = group && group->isRaidGroup();
        if (group && (group->isBGGroup() || group->isBFGroup()))
            return true;

        if (!IsDungeonSelection(dungeons) || sLFGMgr->GetState(player->GetGUID()) == LFG_STATE_RAIDBROWSER)
            return true;

        // Parties and single players have the normal Dungeon Finder for the holiday bosses, which are not made harder,
        // and to replace somebody in the dungeon they are in. Bots on their own always have it.
        if (g_instant ? !raid : ((!raid && IsSeasonal(dungeons)) || !HasRealPlayer(player, group)))
            return true;

        std::lock_guard<std::recursive_mutex> lock(g_queueLock);
        LfgState const state = group ? sLFGMgr->GetState(group->GetGUID()) : LFG_STATE_NONE;
        bool const running = group && group->isLFGGroup() && state != LFG_STATE_NONE
            && state != LFG_STATE_FINISHED_DUNGEON && !FindEntry(group->GetGUID());
        if (!raid && running)
            return true;

        if (group && group->GetLeaderGUID() != player->GetGUID())
            return false;

        LfgJoinResultData joinData;
        if (g_instant)
            joinData = LaunchInstantDungeon(player, group, roles, dungeons, comment);
        else if (running)
            joinData.result = LFG_JOIN_PARTY_NOT_MEET_REQS;
        else
            joinData = JoinQueue(player, group, roles, dungeons, comment);
        if (joinData.result != LFG_JOIN_OK)
            player->GetSession()->SendLfgJoinResult(joinData);

        return false;
    }

    void OnPlayerInstancePlayerLimit(Player* player, InstanceMap const* map, uint32& maxPlayers) override
    {
        if (!map->IsNonRaidDungeon())
            return;

        Group* group = player->GetGroup();
        if (group && group->isLFGGroup() && group->isRaidGroup())
            maxPlayers = std::max(maxPlayers, g_maxMembers.load());
    }
};

class TenManWorldDungeonFinderWorldScript : public WorldScript
{
public:
    TenManWorldDungeonFinderWorldScript()
        : WorldScript("TenManWorldDungeonFinderWorldScript", { WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_UPDATE }) { }

    void OnUpdate(uint32 diff) override
    {
        if (g_anyWaiting)
            UpdateQueue(diff);
    }

    void OnAfterConfigLoad(bool /*reload*/) override
    {
        g_enabled = sConfigMgr->GetOption<bool>(ENABLE_CONFIG_KEY, TenManWorld::ENABLED_WITHOUT_CONFIG);
        uint32 const maxMembers = sConfigMgr->GetOption<uint32>(MAX_MEMBERS_CONFIG_KEY, DEFAULT_MAX_MEMBERS);
        g_maxMembers = std::clamp<uint32>(maxMembers, MAXGROUPSIZE, MAXRAIDSIZE);
        g_instant = sConfigMgr->GetOption<bool>("TenManWorld.DungeonFinder.Instant", false);
        g_fillWithBots = sConfigMgr->GetOption<bool>("TenManWorld.DungeonFinder.FillWithBots", true);

        Rules::Plan plan;
        plan.size = g_maxMembers;
        plan.needed.tanks = sConfigMgr->GetOption<uint32>("TenManWorld.DungeonFinder.Tanks", 1);
        plan.needed.healers = sConfigMgr->GetOption<uint32>("TenManWorld.DungeonFinder.Healers", 1);
        plan.needed.damage = sConfigMgr->GetOption<uint32>("TenManWorld.DungeonFinder.Damage", 3);
        if (std::max({ plan.needed.tanks, plan.needed.healers, plan.needed.damage }) > plan.size
            || plan.needed.Total() > plan.size)
        {
            LOG_ERROR("module", "10 Man World: TenManWorld.DungeonFinder.Tanks, Healers and Damage are more than "
                "MaxMembers ({}): 1, 1 and 3 are used.", plan.size);
            plan.needed = { 1, 1, 3 };
        }
        uint32 const free = plan.size - plan.needed.Total();
        plan.bots.tanks = std::min(free, sConfigMgr->GetOption<uint32>("TenManWorld.DungeonFinder.BotTanks", 1));
        plan.bots.healers = std::min(free - plan.bots.tanks,
            sConfigMgr->GetOption<uint32>("TenManWorld.DungeonFinder.BotHealers", 1));
        plan.bots.damage = free - plan.bots.tanks - plan.bots.healers;

        std::lock_guard<std::recursive_mutex> lock(g_queueLock);
        g_plan = plan;
    }
};

void AddSC_ten_man_world_dungeon_finder()
{
    new TenManWorldDungeonFinderPlayerScript();
    new TenManWorldDungeonFinderWorldScript();
}
