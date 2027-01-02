/*
 * 10 Man World - released under the MIT License, see LICENSE.
 */

/*
 * 10 Man World - the seats of a Dungeon Finder group (no game types, tested in tests/test_queue_rules.cpp)
 *
 * A group has the seats of an ordinary party (a tank, a healer, three damage dealers) and free seats for any role.
 * Players take the free seats as they like; bots fill what is left of them as a second party.
 */

#ifndef TEN_MAN_WORLD_QUEUE_RULES_H
#define TEN_MAN_WORLD_QUEUE_RULES_H

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace TenManWorldQueueRules
{
    // The values of lfg::LfgRoles.
    constexpr uint8_t TANK = 0x02;
    constexpr uint8_t HEALER = 0x04;
    constexpr uint8_t DAMAGE = 0x08;
    constexpr uint8_t ANY = TANK | HEALER | DAMAGE;

    struct Roles
    {
        uint32_t tanks = 0;
        uint32_t healers = 0;
        uint32_t damage = 0;

        uint32_t Total() const { return tanks + healers + damage; }
        bool operator==(Roles const&) const = default;
    };

    struct Plan
    {
        uint32_t size = 10;
        Roles needed{ 1, 1, 3 };    // the group does not start without them
        Roles bots{ 1, 1, 3 };      // how bots fill the free seats; any left over take damage dealers
    };

    inline uint32_t Lacking(uint32_t wanted, uint32_t there) { return wanted > there ? wanted - there : 0; }

    // The required seats nobody has taken yet.
    inline Roles Required(Roles const& there, Plan const& plan)
    {
        return { Lacking(plan.needed.tanks, there.tanks), Lacking(plan.needed.healers, there.healers),
            Lacking(plan.needed.damage, there.damage) };
    }

    // One role for each member out of those they can play, so that the group can still be completed. Nothing: it can't.
    inline std::optional<std::vector<uint8_t>> Assign(std::vector<uint8_t> const& members, Plan const& plan)
    {
        if (members.size() > plan.size)
            return std::nullopt;

        // steps[i]: every (tanks, healers) the first i members can make, with the role the last of them took.
        using Counts = std::pair<uint32_t, uint32_t>;
        std::vector<std::map<Counts, uint8_t>> steps(1);
        steps[0][{ 0, 0 }] = 0;
        for (uint8_t member : members)
        {
            uint8_t const can = (member & ANY) ? (member & ANY) : ANY;
            std::map<Counts, uint8_t> next;
            for (auto const& [counts, last] : steps.back())
            {
                if (can & DAMAGE)
                    next.try_emplace(counts, DAMAGE);
                if (can & HEALER)
                    next.try_emplace({ counts.first, counts.second + 1 }, HEALER);
                if (can & TANK)
                    next.try_emplace({ counts.first + 1, counts.second }, TANK);
            }
            steps.push_back(std::move(next));
        }

        // The required seats first, then no more of a role than a group filled by bots would have.
        uint32_t const count = uint32_t(members.size());
        std::optional<Counts> best;
        std::pair<uint32_t, uint32_t> bestCost;
        for (auto const& [counts, last] : steps.back())
        {
            Roles const roles{ counts.first, counts.second, count - counts.first - counts.second };
            uint32_t const required = Required(roles, plan).Total();
            if (required > plan.size - count)
                continue;
            uint32_t const excess = Lacking(roles.tanks, plan.needed.tanks + plan.bots.tanks)
                + Lacking(roles.healers, plan.needed.healers + plan.bots.healers)
                + Lacking(roles.damage, plan.needed.damage + plan.bots.damage);
            std::pair<uint32_t, uint32_t> const cost{ required, excess };
            if (!best || cost < bestCost)
            {
                best = counts;
                bestCost = cost;
            }
        }
        if (!best)
            return std::nullopt;

        std::vector<uint8_t> assigned(count);
        Counts counts = *best;
        for (uint32_t i = count; i > 0; --i)
        {
            assigned[i - 1] = steps[i].at(counts);
            if (assigned[i - 1] == TANK)
                --counts.first;
            else if (assigned[i - 1] == HEALER)
                --counts.second;
        }
        return assigned;
    }

    inline Roles Count(std::vector<uint8_t> const& assigned)
    {
        Roles roles;
        for (uint8_t role : assigned)
            ++(role == TANK ? roles.tanks : role == HEALER ? roles.healers : roles.damage);
        return roles;
    }

    // The seats bots take in a group that has these roles.
    inline Roles BotSeats(Roles const& there, Plan const& plan)
    {
        uint32_t left = Lacking(plan.size, there.Total());
        Roles seats;
        auto const take = [&left](uint32_t& seat, uint32_t count)
        {
            count = std::min(count, left);
            seat += count;
            left -= count;
        };

        Roles const required = Required(there, plan);
        take(seats.tanks, required.tanks);
        take(seats.healers, required.healers);
        take(seats.damage, required.damage);
        take(seats.tanks, Lacking(plan.needed.tanks + plan.bots.tanks, there.tanks + seats.tanks));
        take(seats.healers, Lacking(plan.needed.healers + plan.bots.healers, there.healers + seats.healers));
        take(seats.damage, left);
        return seats;
    }
}

#endif
