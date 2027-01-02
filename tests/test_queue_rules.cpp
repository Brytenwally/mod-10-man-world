// Checks src/TenManWorldQueueRules.h without a server:
//   g++ -std=c++20 -Wall -Wextra tests/test_queue_rules.cpp -o /tmp/test_queue_rules && /tmp/test_queue_rules
#include "../src/TenManWorldQueueRules.h"

#include <cstdio>

using namespace TenManWorldQueueRules;

static int failed = 0;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

using Members = std::vector<uint8_t>;

static Roles Seats(Members const& members, Plan const& plan = {})
{
    auto const assigned = Assign(members, plan);
    return assigned ? BotSeats(Count(*assigned), plan) : Roles{ 99, 99, 99 };
}

int main()
{
    Plan const plan;

    // Alone: bots make two ordinary parties with the player.
    CHECK((Seats({ DAMAGE }) == Roles{ 2, 2, 5 }));
    CHECK((Seats({ TANK }) == Roles{ 1, 2, 6 }));
    CHECK((Seats({ HEALER }) == Roles{ 2, 1, 6 }));
    CHECK((Seats({ TANK, HEALER, DAMAGE, DAMAGE, DAMAGE }) == Roles{ 1, 1, 3 }));

    // The free seats take any role, the required ones stay.
    CHECK((Seats(Members(8, DAMAGE)) == Roles{ 1, 1, 0 }));
    CHECK(!Assign(Members(9, DAMAGE), plan));
    CHECK((Seats({ TANK, TANK, TANK, TANK, TANK, TANK }) == Roles{ 0, 1, 3 }));
    CHECK(!Assign(Members(7, TANK), plan));
    CHECK((Seats({ HEALER, HEALER, HEALER, HEALER }) == Roles{ 2, 0, 4 }));
    CHECK(Assign({ TANK, HEALER, DAMAGE, DAMAGE, DAMAGE, HEALER, HEALER, HEALER, TANK, TANK }, plan));
    CHECK(!Assign(Members(11, ANY), plan));

    // Who can play several roles takes the one that is needed.
    auto const mixed = Assign({ DAMAGE, DAMAGE, DAMAGE, DAMAGE, DAMAGE, DAMAGE, DAMAGE, DAMAGE, HEALER | DAMAGE, ANY }, plan);
    CHECK(mixed && (*mixed)[8] == HEALER && (*mixed)[9] == TANK);
    CHECK(Assign({ 0 }, plan).has_value());

    // Every group that can be completed is full with the bots' seats, and has what it needs.
    for (uint32_t code = 0; code < 3 * 3 * 3 * 3 * 3 * 3; ++code)
        for (uint32_t size = 1; size <= 6; ++size)
        {
            Members members;
            for (uint32_t i = 0, rest = code; i < size; ++i, rest /= 3)
                members.push_back(rest % 3 == 0 ? TANK : rest % 3 == 1 ? HEALER : DAMAGE);
            auto const assigned = Assign(members, plan);
            CHECK(assigned && *assigned == members);
            Roles const there = Count(*assigned), seats = BotSeats(there, plan);
            CHECK(there.Total() + seats.Total() == plan.size);
            Roles const full{ there.tanks + seats.tanks, there.healers + seats.healers, there.damage + seats.damage };
            CHECK(Required(full, plan).Total() == 0);
        }

    // Other sizes.
    CHECK((Seats({ DAMAGE }, Plan{ 5, { 1, 1, 3 }, { 1, 1, 3 } }) == Roles{ 1, 1, 2 }));
    CHECK((Seats({ DAMAGE }, Plan{ 15, { 1, 1, 3 }, { 1, 1, 3 } }) == Roles{ 2, 2, 10 }));
    CHECK(Assign(Members(40, ANY), Plan{ 40, { 2, 5, 10 }, { 0, 3, 0 } }).has_value());

    std::puts(failed ? "FAILED" : "ok");
    return failed != 0;
}
