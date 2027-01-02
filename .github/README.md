# 10 Man World

A comprehensive AzerothCore module for a full 10-player World of Warcraft experience: a group of ten levels,
quests, runs dungeons and plays battlegrounds together, as one raid.

- **Dungeon Finder:** everybody who queues, alone, with a party or with a raid, gets a group of ten. Bots can take the
  seats nobody else does.
- **Random Battleground:** a raid of up to 10 players queues together.
- **Creature modifiers:** open-world and dungeon creatures get more health and damage, so a group of ten finds mobs
  proportionally as difficult as a solo player or a five-player group did before.
- **Questing as a raid:** with one `worldserver.conf` setting (see [Questing in a raid](#questing-in-a-raid)),
  ordinary quests count for the whole raid.

## Dungeon Finder

Whoever queues for a random dungeon (or one or more specific ones), **alone, with a party or with a raid**, gets a
group of ten:

1. Every member is checked the way the Dungeon Finder normally checks a party: online, not in a battleground,
   no Deserter debuff, no Dungeon Finder cooldown for random dungeons, and the level/gear/attunement locks of the
   chosen dungeons.
2. The group needs **1 tank, 1 healer and 3 damage**. The **other five seats take any role**. The leader has the roles
   they ticked; the others those they last used in the Dungeon Finder, or else what their specialization can play. A
   group that leaves no room for a required role is refused.
3. Players of the same faction waiting for the same dungeon are put together, the longest waiting first.
4. Bots take the seats that are left (`FillWithBots`, needs [mod-playerbots](#bots)): the required roles first, then
   one more tank and healer, and damage dealers. Alone you end up with 2 tanks, 2 healers and 6 damage.
5. A full group becomes a Dungeon Finder raid and is teleported in at once. There is no window to accept: the client's
   has five seats only. A chat message tells how many were found and which seats are open.

From there it behaves like any Dungeon Finder group: random dungeon rewards on the final boss, the Dungeon Finder
cooldown, the "Luck of the Draw" buff, the teleport in/out button and vote kicks. You can leave the queue as usual.

The normal Dungeon Finder for groups of five stays for the holiday bosses (which are not made harder), for bots that
queue on their own, and for a party of five that replaces somebody in a dungeon. A raid can't replace members who left
a running dungeon. Raid Browser selections are not touched.

With `Instant = 1` there is no queue: a raid is sent in as it is the moment its leader clicks **Join as Party**, and
players alone and parties have the normal Dungeon Finder.

Five-player dungeons normally hold five players. The module raises that limit to `MaxMembers` only for players in
a Dungeon Finder raid; every other group still meets the dungeon's own cap.

### Bots

The seats are filled by the bot pool of
[mod-playerbots-COAFTA](https://github.com/Brytenwally/mod-playerbots-COAFTA): bots that are online and free, then
offline ones, which log in for it. It needs `AiPlayerbot.BotPool.Size` above 0, `AiPlayerbot.BotPool.OnDemand = 1` and
`AiPlayerbot.RandomBotJoinLfg = 1`. Bots are at least level 15 and within 2 levels of the players, after two minutes
within 5 (`AiPlayerbot.CoaWorld.LfgBotLevelWindow`). Without the pool a group waits for players: use `Instant = 1`
there. Other bot modules can use `src/TenManWorldQueue.h`.

## Random Battleground

A raid group of up to `TenManWorld.Battleground.MaxMembers` players (10 by default) can queue together for the
Random Battleground, which otherwise refuses groups bigger than five. Only the size limit changes; the normal
group checks still apply (online, same level bracket and faction, no Deserter, not queued for anything else, not a
Dungeon Finder group), and the raid enters the regular queue. The limit never goes above the Random Battleground
team size (`battleground_template`, 10 players), so a full raid makes up one whole side.

The 3.3.5 client may not offer **Join as Group** to a raid. With `LeaderQueuesRaid` on (the default), the raid
leader's plain **Join Battle** click for Random Battleground queues the whole raid. Specific battlegrounds are
unchanged.

## Creature modifiers

Creature health and damage are multiplied by where the creature lives and by its rank:

| Creatures | Health | Damage |
| --- | --- | --- |
| Open world normal | 4x | 3x |
| Open world rares, elites and bosses | 2.5x | 2x |
| Dungeon non-elites | 2.5x | 2x |
| Dungeon elites and bosses | 2x | 1.5x |

"Dungeon" means five-player dungeons, normal and heroic. Raids, battlegrounds, arenas and the fork's scripted private
instances are not changed. Player pets, totems, triggers, critters and training dummies are never changed; creatures
summoned by other creatures (boss adds) are.

The defaults are chosen so that mobs are now proportionally as difficult as before: ten players face roughly the
challenge one player (open world) or five players (dungeons) faced without the module.

- **Health** is set when a creature spawns, respawns or changes entry, keeping its current health percentage.
- **Damage** is multiplied for everything a hostile creature deals to players and their pets: melee, spells and
  damage over time. Heals are never multiplied, and damage between creatures (for example a mob hitting an escort
  NPC) is unchanged.
- The multipliers stack with this fork's other scalers (`CoA.CreatureScaling`, `CoA.DungeonTuning`, Mythic+).

## Questing in a raid

By default WotLK does not let ordinary (non-raid) quests progress while you are in a raid group: kills, loot and
objectives only count in a party. To let the whole 10-player raid quest together, enable this setting in the core's
`worldserver.conf` (not in the module's config):

```
Quests.IgnoreRaid = 1
```

`Quests.IgnoreRaid` is in the quest section of `worldserver.conf.dist` ("Allow non-raid quests to be completed
while in a raid group"); its default is `0`. Restart the worldserver or run `.reload config` after changing it.

## Configuration

Copy `conf/mod-10-man-world.conf.dist` to `mod-10-man-world.conf` in the server's module config directory.

| Option | Default | Description |
| --- | --- | --- |
| `TenManWorld.DungeonFinder.Enable` | `1` | `0` turns groups of ten off; raids then get the usual "too many members" error. Reloadable. |
| `TenManWorld.DungeonFinder.MaxMembers` | `10` | Size of the group, and the dungeon player cap for Dungeon Finder raids (5-40). Reloadable. |
| `TenManWorld.DungeonFinder.Tanks` / `.Healers` / `.Damage` | `1` / `1` / `3` | Roles a group needs to start; the other seats take any role. Reloadable. |
| `TenManWorld.DungeonFinder.FillWithBots` | `1` | Bots take the seats no player has taken. Reloadable. |
| `TenManWorld.DungeonFinder.BotTanks` / `.BotHealers` | `1` / `1` | Tanks and healers among the free seats when bots fill them; the rest are damage dealers. Reloadable. |
| `TenManWorld.DungeonFinder.Instant` | `0` | `1`: raids are sent in at once as they are, without a queue. Reloadable. |
| `TenManWorld.Battleground.Enable` | `1` | `0` keeps the normal group size limit for Random Battleground. Reloadable. |
| `TenManWorld.Battleground.MaxMembers` | `10` | Largest raid allowed to queue for Random Battleground (5-40, never above its team size). Reloadable. |
| `TenManWorld.Battleground.LeaderQueuesRaid` | `1` | The raid leader's plain "Join Battle" for Random Battleground queues the whole raid. Reloadable. |
| `TenManWorld.CreatureModifiers.Enable` | `1` | `0` leaves creature health and damage unchanged. Reloadable. |
| `TenManWorld.CreatureModifiers.<Area>.<Rank>.Health` / `.Damage` | see table above | `World.Normal`, `World.Elite`, `Dungeon.Normal`, `Dungeon.Elite`; `1.0` = unchanged. Reloadable (health applies to creatures spawned afterwards). |

## From The Ashes (FTA)

The module also runs on [Brytenwally/AzerothCore_FTA](https://github.com/Brytenwally/AzerothCore_FTA). Its core
already has the hooks: **do not apply the patch there**, only put the module in `modules/mod-10-man-world`.

- **Nothing happens without the config file.** On FTA all three parts stay off until `mod-10-man-world.conf` (or its
  `.conf.dist`) is in the server's module config directory.
- **The creature multipliers stack with FTA's own rates** (`Rate.Creature.Map.*` in `worldserver.conf`). With FTA's
  1.15 for normal creatures in the Eastern Kingdoms, 4x health makes 4.6x. Set those to `1.0`, or lower the values
  here, for the plain 4x.
- **Not multiplied**, because their own code tunes them: the Dark Portal siege and its vanguard, the Well of Eternity,
  the holiday bosses (Coren Direbrew, the Headless Horseman, Ahune) and active Timewalking instances.
- **NPCbots** in the raid count as members: they join the Dungeon Finder with the raid if `NpcBot` settings allow
  them there, and take the multiplied damage like players. NPCbots and their pets are never multiplied themselves.
- **Playerbots** in the group come along too, in the role of their talents.

## DBCs

The module needs no changed DBC, on the server or in the client:

- `MapDifficulty` and `Map` player caps: the module raises the cap itself. Editing them instead breaks the "deaths in
  5-player dungeons" statistic.
- `BattlemasterList` `MaxGroupSize` (5 for Random Battleground): the server's limit is raised by the module. The client
  checks its own copy when a raid clicks **Join as Group** and answers "Group is too large"; the leader's plain **Join
  Battle** queues the whole raid instead (`LeaderQueuesRaid`). Only to make **Join as Group** work as well, a client
  patch with `MaxGroupSize` 10 is needed; it has to outrank every other patch that holds this DBC.
- Dungeon Finder: the client lets a raid leader click **Join as Party**.

## Installing

This section is for the CoA core; for From The Ashes see [above](#from-the-ashes-fta).

The module needs a few small core changes, shipped as `patches/mod-10-man-world-core.patch`. Apply the patch to the
core **before** configuring and compiling; without it the module does not compile.

The folder must be called exactly `mod-10-man-world` (the default clone name): AzerothCore looks for a loader named
after the module folder, and this module's loader is `Addmod_10_man_worldScripts()`.

```sh
cd <azerothcore>/modules
git clone https://github.com/Brytenwally/mod-10-man-world.git
./mod-10-man-world/patches/apply.sh            # or: ./mod-10-man-world/patches/apply.sh /path/to/azerothcore
# then re-run CMake and build as usual
```

On Windows, run `apply.sh` from Git Bash, or apply the patch from the core folder with
`git apply modules/mod-10-man-world/patches/mod-10-man-world-core.patch`. `apply.sh` does nothing if the patch is
already applied.

The patch is made against [Brytenwally/azerothcore-wotlk-coa](https://github.com/Brytenwally/azerothcore-wotlk-coa);
other AzerothCore forks may need it adjusted.

The patch (the creature modifiers need no core change; they use existing hooks):

- makes `GetDungeonsByRandom`, `GetDungeonType`, `GetCompatibleDungeons`, `SetSelectedDungeons`, `SetState` and
  `MakeNewGroup` public in `lfg::LFGMgr`, so the module can drive the normal Dungeon Finder group creation;
- adds `PlayerScript::OnPlayerInstancePlayerLimit`, called from `InstanceMap::CannotEnter`, so a script can change
  an instance's player cap for the player entering it;
- adds `GroupScript::OnBattlegroundMaxGroupSize`, called from `Group::CanJoinBattlegroundQueue`, so a script can
  raise the largest group allowed to queue for a battleground;
- adds `PlayerScript::OnPlayerBattlegroundJoinAsGroup`, called from `WorldSession::HandleBattlemasterJoinOpcode`,
  so a script can decide whether the player's group joins the queue with them.

## License

The module is released under the MIT License (see `LICENSE`). `patches/mod-10-man-world-core.patch` modifies
AzerothCore itself and stays under the core's license, the GNU GPL v2 (or later).

## Known limitations

- Quests only count for a raid when `Quests.IgnoreRaid = 1` is set in `worldserver.conf` (see
  [Questing in a raid](#questing-in-a-raid)).
- A 10-player raid fills one whole Random Battleground side, so it only gets into a new battleground, never into
  one already running with a few free slots; its queue can be longer than a party's.
- With `LeaderQueuesRaid` on, the leader of a raid of up to 10 cannot queue alone for Random Battleground while in
  the raid; leaders of bigger raids queue alone as usual.
