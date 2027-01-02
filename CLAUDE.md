# CLAUDE.md

10 Man World is an AzerothCore module for
[Brytenwally/azerothcore-wotlk-coa](https://github.com/Brytenwally/azerothcore-wotlk-coa).
User documentation is in `.github/README.md`.
The owner keeps the session handoff notes (history, decisions, open threads) on their own device, not in this repo.
Ask them to paste the notes when that history is needed, and never commit them here.

## Git workflow

- Commit and push directly to `master`. Do not create feature branches or pull requests for this repository, even
  when a session is told to develop on a designated branch: the owner prefers direct commits and reverts anything
  that breaks.
- Keep each commit focused, with a clear message.

## The owner's other forks

- Push only to the owner's own forks (`Brytenwally/*`). Never open a pull request against an upstream or original
  repository; the owner opens upstream pull requests themselves once a change works.
- Before pushing to a fork branch, check whether it is the head of an open pull request (for example
  `Brytenwally/mod-playerbots` `coa` feeds an upstream PR). If it is, push new work to a separate branch of the fork
  instead, so it does not join that pull request.
- New mod-playerbots work goes on `Brytenwally/mod-playerbots` branch `coa-bot-strategies` (bot strategies for CoA
  content), never on `coa`.
- Bot support for Wildcard heroes goes on `Brytenwally/mod-playerbots` branch `wildcard-freepick` (Freepick and
  Mystic Enchants are out of scope for now). Its `CLAUDE.md` holds the full map of the core's Wildcard system; read
  it instead of re-mapping the core, and refresh it only when the core files it lists change. Playerbots work never
  modifies the core: the bots adapt to the core as it is.
- Bot support for **Freepick Heroes on the Area 52 server** (Legendary Mystic Enchants treated as classes) goes on
  `Brytenwally/mod-playerbots` branch `area52-freepick`. Its `CLAUDE.md` holds the map of Area 52's Free Pick, builds
  and Mystic Enchants; read it instead of re-mapping the core.

## Module layout

- `src/`: module sources. `TenManWorldLoader.cpp` defines `Addmod_10_man_worldScripts()`, which AzerothCore derives
  from the folder name, so the module must be cloned into `<core>/modules/mod-10-man-world`.
- `src/TenManWorldDungeonFinder.cpp` keeps a queue of its own: members have `LFG_STATE_QUEUED`, but the core's `LFGQueue`
  does not know them. An entry ends as soon as the core takes somebody out of that state. `TenManWorldQueueRules.h` (seats
  and roles, no game types) is tested by `tests/test_queue_rules.cpp`; `TenManWorldQueue.h` is for bot modules
  (mod-playerbots-COAFTA's bot pool reads it: a change there has to fit its `CoaTenManQueue.h`).
- `conf/mod-10-man-world.conf.dist`: every setting, under the `TenManWorld.*` prefix.
- `patches/mod-10-man-world-core.patch` and `patches/apply.sh`: core changes the module needs. They are applied to
  the core before building. Make core changes here, never as direct commits to the core repository. Regenerate the
  patch with `git diff` from a core checkout that has the change applied, check that it applies cleanly to the core's
  `main`, and then revert the core checkout.

## Two cores

- The module runs on the CoA core (with the patch) and on `Brytenwally/AzerothCore_FTA` ("From The Ashes"), where the
  same hooks are committed in the core on `main`: a hook change goes into the patch and into that core.
- `src/TenManWorldCompat.h` holds the differences (`TEN_MAN_WORLD_FTA`, found by `botmgr.h`). Check both cores after
  each change.
- On FTA, never write a creature's base health: its `MapCreatureRates_Apply.cpp` takes a changed base for a new
  starting value and multiplies it again. The module uses the percentage modifier (`BASE_PCT`) there.
- `TenManWorld::OwnsItsTuning` mirrors what FTA's `ShouldSkipCreature` skips (maps 901, 902, 939, holiday entries,
  Timewalking's map flag): compare them after an FTA update.

## Building and checking

- Build inside a core checkout with the patch applied and this repo in `modules/mod-10-man-world`. Use the core's
  `python -B tools/verify_all.py` (see the core's `AGENTS.md`). A new `.cpp` needs a CMake reconfigure first.
- Run the core's `apps/codestyle/codestyle-cpp.py --files` on changed sources. Keep lines within 120 columns.
- The module is not tested in game by Claude; say so when reporting.
