# Purple

A 2D top-down action-adventure game in C using Raylib. **In active development**: this
started as a Pong clone and is being pivoted into an adventure game (tile-based maps,
free player movement, a scrolling camera, room transitions, NPCs with dialogue, items
with a save file), reusing its raylib setup and its heavy test/fuzz/static-analysis
discipline. Currently: explore the town of Lilac Hollow (roads, houses, gardens, an
orchard), chat with its townsfolk and read its signs, step inside its three shops and
seven homes, find a hidden item, fight slimes in the Old Wood for gold, and spend it in
the shops, with progress saved automatically.

## Requirements

- GCC 15.2.0 or Clang (for compilation)
- Raylib library
- Unity test framework (for running tests)
- Linux, macOS or Windows:
  - **Linux**: use `compile.sh`
  - **macOS** (Apple Silicon, Homebrew): use `compile-mac.sh`, which takes the same
    options. Install dependencies with `brew install raylib gcc llvm` (`llvm` provides
    the libFuzzer clang, clang-tidy, and scan-build); `brew install cppcheck` is
    optional. Valgrind isn't available on Apple Silicon, so debug mode skips it
    (AddressSanitizer covers memory errors). Debug mode prints a "Skipping" line for any
    missing tool.
  - **Windows** (early support): use `compile-windows.sh` from the **MSYS2 UCRT64**
    shell, with MinGW-w64 GCC. Install [MSYS2](https://www.msys2.org/), open "MSYS2
    UCRT64", and run `tools/ci/install-deps.sh` to install GCC, CMake, cppcheck and
    raylib. It supports the production build (`build/main.exe`, self-contained),
    `--test` (the unit tests) and `--debug` (strict warnings, GCC's analyzer and
    cppcheck). Leak checks and fuzzers aren't ported yet. Saves go to
    `%APPDATA%\purple`. To cross-compile from Linux or macOS, set
    `CC=x86_64-w64-mingw32-gcc` and `RAYLIB_PREFIX` to a Windows build of raylib (with
    Unity in its `include/unity`); `TEST_RUNNER=wine` runs the cross-built tests.

## Building

The commands below use `compile.sh`; on macOS, run `compile-mac.sh` with the same
options instead.

### Production Build

```bash
./compile.sh
```

Produces an optimized binary at `build/main` with size optimizations and stripped symbols.

The production and test builds use `gcc` unless `CC` names another compiler, and add
any flags in `EXTRA_CFLAGS` (Linux `compile.sh` only), e.g.
`CC=clang EXTRA_CFLAGS=-Werror ./compile.sh --test`, as CI does.

### Debug Build

```bash
./compile.sh --debug
```

Builds multiple variants with sanitizers and runs static analysis.

### Test Build

```bash
./compile.sh --test
```

Compiles and runs the unit test suite using Unity framework.

### Leak Check

```bash
./compile.sh --leaks
```

Runs the unit test suite under the best leak checker the platform has, chosen
by `tools/leakcheck.sh`: `leaks` on macOS (built in), Valgrind on Linux, or
LeakSanitizer when Valgrind isn't installed. Set `LEAKCHECK_TOOL=leaks|valgrind|lsan`
to pick one yourself. The report is saved under `logs/leaks_*.log`.

### MemorySanitizer (Linux)

```bash
./compile.sh --msan
MSAN_FUZZ_SECONDS=30 ./compile.sh --msan  # longer pass per fuzz target (default 10s)
```

Runs the unit tests, then a short pass of every fuzz target over its corpus, under
clang's MemorySanitizer, which reports reads of uninitialised memory (ASan and UBSan
don't). It's run by `tools/msan.sh`, needs clang, and exists only on Linux. The
report is saved under `logs/msan_*.log`.

### Continuous Integration

Every push to `main` and every pull request runs [.github/workflows/ci.yml](.github/workflows/ci.yml):
a lint job (shellcheck, actionlint, the Python map generator), then the production
build, unit tests and leak checks on Linux (Valgrind and LeakSanitizer) and macOS
(`leaks`), and the production build, unit tests and debug (analysis) build on Windows.
Linux also builds and tests with clang (warnings are errors), runs a short fuzz pass,
and runs MemorySanitizer. The fuzz corpus is cached between runs, so each pass picks
up where the last one stopped. `tools/ci/install-deps.sh` installs the pinned raylib
and Unity versions on a fresh machine.

[Dependabot](.github/dependabot.yml) opens one pull request a week when any of the
actions the workflow uses has a new release.

To check workflow changes before pushing them (`brew install actionlint act`, with
Docker running):

```bash
actionlint                                                        # syntax, expressions, shellcheck of run: steps
act push -j linux -P ubuntu-24.04=catthehacker/ubuntu:act-24.04   # run the Linux job locally
```

act runs only the Linux jobs; the macOS and Windows jobs run on GitHub.

### Fuzz Testing

```bash
./compile.sh --fuzz       # Quick run: 60s per target (7 min total)
FUZZ_SECONDS=20 ./compile.sh --fuzz  # Shorter quick run (CI uses this)
./compile.sh --fuzz-long  # Extended run: 12 min per target (84 min total)
```

Runs coverage-guided fuzz testing on all game components using libFuzzer with AddressSanitizer and UndefinedBehaviorSanitizer.

Inputs that cause a crash, leak, timeout or out-of-memory error are saved to
`build/fuzz_artifacts/`, and any of them makes the run fail. At the start of each run,
artifacts from earlier runs are moved to `build/fuzz_artifacts/previous/` (kept for
reproducing old failures, but not counted again).

### Clean Build

```bash
./compile.sh --clean
```

Removes all build artifacts.

## Running

After building, run the game:

```bash
./build/main
```

## Controls

- **Arrow Up/Down/Left/Right**: Move the player (one axis at a time, classic no-diagonal movement)
- **Space**: Interact with an NPC or sign you're facing, and advance/close dialogue
- **1**: Swing your sword at whatever is in front of you
- **2**: Drink a healing potion (only when hurt)
- **Up/Down, Space** (in a shop): Choose a ware, buy it; choose "Leave" (or press Esc) to
  close the shop
- **Esc**: Close a shop or dialogue (a shopkeeper's shop then doesn't open). While
  exploring, asks "Quit the game?": **Y** quits (progress is saved, health isn't), **N** or
  Esc keeps playing. Closing the window also quits

## Gameplay

- A new game starts in the middle of Lilac Hollow (`maps/town.map`, 56×40 tiles): a
  crossroads town square with a well, ringed by forest, with lanes of houses, fenced
  vegetable and flower gardens, beehives, and an orchard
- Solid things (buildings, trees, fences, furniture, people) block movement
- The camera is zoomed 2× (`CAMERA_ZOOM` in `main.c`), showing about 19×9 tiles, and
  scrolls to follow the player, clamped to the map's edges
- Art is Kenney's Tiny Town (outdoors) and Tiny Dungeon (characters and shop interiors)
  pixel-art packs, 16×16 tiles drawn at 2×. Characters bob while walking, face left
  or right, and cast a soft shadow. Slimes squash and stretch as they move
- Text uses Kenney's KenPixel font at exactly 2× its 12-pixel size, so it's as crisp as
  the art. It has only capital letters, so all text shows in capitals
- A hit flashes the slime or player solid white (a small shader in `main.c`; without
  shader support they blink instead), and getting hit shakes the screen. The sword
  sweeps through an arc as you swing
- The world moves around you: townsfolk stroll about near their spot (never more than
  a tile away, and never onto a door or an item), stop and look at you when you come
  close, and shift their weight while standing. Shopkeepers stay behind their counters
  and signposts stay put (`npc.c`)
- Each map has its own ambience, named in an optional `AMBIENT` section at the end of
  its file: butterflies flutter over the town, fireflies drift through the Old Wood
  (which lies in the canopy's shade), and dust motes hang in the air indoors. Walking
  kicks up dust, a defeated slime bursts into droplets, and picked-up gold sparkles
  (`particles.c`)
- The weather changes on its own every few minutes, fading from one to the next: clear
  skies (most often), rain, storms with lightning, or fog. Rain darkens the day,
  slants down and splashes on the ground, and sends the butterflies and fireflies into
  shelter. It shows only outdoors (maps marked `OUTDOORS`), but keeps changing while
  you're inside. It isn't saved: each session starts with its own (`weather.c`)
- Days pass: a whole day takes 16 minutes, starting mid-morning. Dawn is rosy, dusk
  amber, and night a deep blue, with house windows glowing, a soft light around you, and
  fireflies over the town where butterflies flew by day. Like the weather, the time
  shows only outdoors and isn't saved (`daynight.c`)
- People remark on things as you pass: a speech bubble over their head for a few
  seconds, at most two at once, each person quiet for a while afterwards. What they say
  suits the moment, with lines for the rain and the night (indoors too, as they can see
  out of the windows). Signs keep quiet
- The FPS counter shows only in debug builds (production builds define `NDEBUG`),
  along with the weather and the time; there, F1 steps through the weathers and F2 jumps
  the clock two hours
- Every building can be entered: three shops (Tilly's General Store, Brannoc's Smithy
  and the Violet Phial apothecary) and seven homes, each with someone inside to talk
  to. Walking into a door fades to the interior; walking out of its doorway returns you
  to the street
- Doors and garden gates are one tile wide, so walking into one slides you sideways
  into line when you're slightly off-centre (corner assist, `MoveActorWithCornerAssist`
  in `game.c`)
- Over twenty townsfolk and the signposts can be talked to: face one and press Space;
  press Space again to advance each line and close the dialogue box. People turn to face
  you when you talk to them
- Each person has several conversations. The first time you talk to someone in a session
  they say their first one (introductions and hints), and after that a different one at
  random each time, never the same twice in a row. Signs always say the same thing
- Walk onto an item to collect it automatically; a short "Got: ..." message confirms the
  pickup, and the item count shows in the top-left corner
- Progress (current room, spawn point, gold, potions, and collected items) is saved
  automatically after every pickup, purchase, potion and room transition, and resumed
  automatically on next launch

### Combat

- Press 1 to swing your sword. It hits anything just in front of you, and you stand
  still for the swing and a short cooldown after it
- Slimes wander, chase you once you're within 5 tiles, and hurt you on contact. Two sword
  hits defeat one; each hit knocks it back. Slimes block each other, so a pack spreads out
  rather than piling into one
- You have 6 health, shown as pips under the item count. Getting hit costs 1, knocks you
  back, and makes you invulnerable (flashing) for a second
- At 0 health you're defeated: after the message you respawn at the room's entry point
  with full health, and the room's slimes reset
- Slimes also come back whenever you re-enter a room. Health isn't saved: every launch
  starts at full health
- The town and its buildings are peaceful. The road north of town leads to the Old Wood
  (`maps/old_wood.map`), a forest of clearings with eight slimes
- Combat numbers (damage, speeds, timings, chase range) are constants at the top of
  `combat.h`. Speeds are pixels per second, so the game plays at the same pace at any frame
  rate. A frame counts for at most 0.05 s (`MAX_FRAME_TIME`): below 20 FPS the game slows
  down rather than letting anything jump through a wall
- Each map places its enemies in an optional `ENEMIES` section near the end of the file,
  one `tileX,tileY,slime` line per enemy after a count (see `tilemap.h`)

### Gold and shops

- Gold is the currency. Every defeated slime drops 2–5 gold as a coin on the ground;
  walk over it to pick it up. Coins left behind are lost when you leave the room. You
  can carry up to 9,999 gold, and keep it all when defeated
- Your gold and potions show under the health pips
- Talking to a shopkeeper plays their lines, then opens their shop: Up/Down to choose,
  Space to buy, and "Leave" to close it. Each row shows its price (red if you can't
  afford it), OWNED for a one-off ware you already have, FULL when you carry the most
  potions, or NO ROOM when your item list (32 items) is full
  - **The Violet Phial**: Healing Potion (12 gold). Carry up to 5; press 2 to drink one
    and heal 3
  - **Brannoc's Smithy**: Steel Sword (60 gold), sold once. It deals 2 damage, so a slime
    falls in one hit
  - **Tilly's General Store**: Coil of Rope, Jar of Honey, Lamp Oil (5–8 gold), sold
    once each. They join your item collection and do nothing yet
- Shop stock and prices, potion healing and gold drops are in `economy.c`/`economy.h`. A
  map's NPC line names the shop they run in an optional 5th field after the sprite
  (`5,4,dialogue/shopkeeper_smithy.txt,2087,smithy`; see `tilemap.h`)

## Maps

Maps are text files (format documented in `tilemap.h`). Their tile, overlay and NPC
sprite cells are art ids: `1000 + n` is Tiny Town tile `n` and `2000 + n` is Tiny
Dungeon tile `n` (`n = row × 12 + column`; see `DecodeTileArt` in `game.h`), and `0`
means nothing. Each cell draws its ground art (`TILES`) with optional overlay art
(`OVERLAY`: trees, fences, furniture) on top; `COLLISION` says what's solid. A last,
optional `AMBIENT` section names the map's ambience: `butterflies`, `fireflies` or
`dust`, and an optional `OUTDOORS` line after it puts the map under the sky, where the
weather shows.

The shipped maps are generated, not hand-edited. `tools/mapgen/layouts.py` describes the
town as an ASCII grid (roads, fences, trees, gardens) plus lists of buildings, NPCs, items
and the shop and home interiors; `tools/mapgen/mapgen.py` turns that into the `.map` files, choosing
road edges, road corners and fence pieces from their neighbours and working out
collision. After editing a layout, regenerate and commit the maps:

```bash
python3 tools/mapgen/mapgen.py
```

Dialogue scripts live in `resources/dialogue/` (format documented in `dialogue.h`). A
script is one or more `LINES` blocks, each a conversation: a count, then that many lines.
The first block is the one played on a first talk; add more blocks to give someone more
to say. After them, optional `CHATTER`, `CHATTER NIGHT` and `CHATTER RAIN` blocks (a
count, then up to 4 lines of at most 35 characters) hold what they say in passing.

## Project Structure

```text
purple/
├── main.c                   # Game loop and rendering
├── game.c/h                 # Window-independent game rules (spawn placement, camera
│                             # clamping, facing/tile helpers, warp triggering, NPC blocking,
│                             # corner assist, art ids)
├── economy.c/h              # Window-independent gold rules (drops, shops, buying, potions)
├── combat.c/h               # Window-independent combat rules (health, sword, knockback,
│                             # invulnerability, enemy AI)
├── npc.c/h                  # Window-independent NPC behaviour (strolling, noticing the
│                             # player, who the player is talking to)
├── particles.c/h            # Window-independent particles (footstep dust, splats,
│                             # sparkles, rain splashes, ambient butterflies/fireflies/dust motes)
├── weather.c/h              # Window-independent weather (clear, rain, storm, fog; random
│                             # spells with gradual fades, lightning)
├── fileio.c/h               # Shared text-file helpers: line reading, strict int/field
│                             # parsing, data directory, atomic (crash-safe) file writes
├── actor.c/h                # Actor movement and tile collision resolution
├── tilemap.c/h              # Tile map parsing, tile/box collision, warp/NPC/item/enemy data
├── daynight.c/h             # Window-independent time of day (clock, daylight tint)
├── dialogue.c/h             # Dialogue script parsing (conversations and chatter)
├── savegame.c/h             # Save-game persistence (room, spawn tile, collected items)
├── resource.c/h             # Resource file discovery with fallback paths
├── compile.sh               # Linux build script (production/debug/test/leaks/fuzz/msan modes)
├── compile-mac.sh           # macOS (Homebrew) build script, same modes
├── compile-windows.sh       # Windows (MSYS2 UCRT64) build script: production, test, debug
├── .clang-tidy              # clang-tidy checks and the project headers it lints
├── .github/workflows/ci.yml  # CI: lint, then build/test/leak-check on Linux, macOS and Windows
├── .github/dependabot.yml   # Weekly pull requests for new versions of the CI actions
├── tools/ci/install-deps.sh # Installs the toolchain, raylib and Unity on a fresh machine (CI)
├── tools/leakcheck.sh       # Picks and runs the platform's leak checker (for --leaks)
├── tools/msan.sh            # MemorySanitizer run of the tests and fuzzers (for --msan)
├── tools/mapgen/            # Map generator (mapgen.py) and the town's layouts (layouts.py)
├── fuzz/
│   ├── corpus/              # Fuzzing corpus, kept between runs (local only, git-ignored)
│   ├── fuzz_actor_move.c          # Actor movement/collision fuzzer
│   ├── fuzz_actor_animation.c     # Actor walk-cycle animation fuzzer
│   ├── fuzz_combat.c              # Combat, gold, NPC, chatter, particle, weather and clock fuzzer
│   ├── fuzz_tilemap_parse.c       # Tile map file parser fuzzer (all sections)
│   ├── fuzz_dialogue_parse.c      # Dialogue script parser fuzzer
│   ├── fuzz_savegame_load.c       # Save-game file parser fuzzer
│   ├── fuzz_memstream.h           # In-memory input streams for the three parser fuzzers
│   └── fuzz_resource_path.c       # Resource path discovery fuzzer
├── test/
│   └── test.c               # Unit tests (Unity framework)
├── resources/
│   ├── maps/                # Tile maps: the town, its buildings, the Old Wood, and a test fixture
│   ├── dialogue/            # Dialogue scripts (custom text format)
│   ├── kenney/              # Kenney's Tiny Dungeon and Tiny Town sheets, and the KenPixel font (CC0)
│   ├── KENNEY-LICENSE.txt   # Kenney art and font license (CC0)
│   ├── RAY-LICENSE.txt      # Raylib license
│   └── UNITY-LICENSE.txt    # Unity test framework license
├── build/                   # Compiled binaries and artifacts
│   ├── main                 # Production binary
│   ├── test_runner          # Test suite binary
│   ├── fuzz_*               # Fuzzing binaries (7 targets)
│   └── fuzz_artifacts/      # Failing fuzz inputs from the latest run (older
│                             # runs' inputs in previous/)
└── logs/                    # Debug analysis logs (ASAN, UBSan, Valgrind, etc.)
```

## Testing

### Unit Tests

The project includes 325 unit tests covering:

- Actor movement, tile collision resolution, corner assist through doorways, and
  walk-cycle animation
- Combat: sword timing and reach, damage and invulnerability, knockback, enemy chasing and
  wandering, slimes blocking each other, the same pace at any frame rate, and no step long
  enough to skip a wall
- NPCs: who strolls (people) and who doesn't (signposts, shopkeepers), staying within a
  tile of home, never stepping onto doors or items or into anyone, stopping to look at a
  nearby player, and finding who the player faces
- Particles: capacity and bad input, bursts spreading and settling, footstep dust only
  while walking, ambient particles kept stocked in view, and fading in and out
- Day and night: a whole day in its length, dark at night and light by day, a tint that
  never jumps, and the clock's text
- Chatter: people nearby pipe up (signs and people out of range don't), at most two at
  once, lines suiting the rain and the night, never the same twice running, and quiet
  after being talked to
- Weather: every kind turns up (clear most often), changes come only through a gradual
  fade, spells last their length, only storms strike lightning, rain splashes follow the
  rain, and bad input is safe
- Gold and shops: gold drops and pickup, the gold cap, buying (affordability, one-off
  wares, full potions/items), potions, and the steel sword's damage
- Tile map parsing, including art ids, the optional `OVERLAY` grid, the `WARPS` (room
  transition), `NPCS` (with optional sprites and shops), `ITEMS`, and optional `ENEMIES`
  and `AMBIENT` sections and `OUTDOORS` marker (valid and malformed input)
- The shipped maps: only known art, each map's ambience, only the town and wood
  outdoors, slimes only in the Old Wood and away from its
  entrance, every shopkeeper runs a real shop, every NPC's dialogue loads (people have
  at least three conversations, signs one) and they can be reached, every door lands on
  open ground and has a way back, every shop and home can be entered from town, a new
  game's spawn is open ground, item ids are unique and don't clash with shop wares,
  every dialogue line fits the dialogue box, and no shown text uses a character the font
  lacks
- Dialogue script parsing, including scripts with several conversations and chatter
  blocks (valid and malformed input), choosing a conversation (the first on a first
  talk, never the same twice in a row), and every townsperson having chatter for each
  moment
- Save-game persistence, including gold and potions and saves from before gold existed
  (valid and malformed input)
- Shared file helpers (line reading, strict integer/field parsing, atomic writes)
- Resource file discovery
- NaN/Inf handling and sanitization

Run tests with:

```bash
./compile.sh --test
```

### Fuzz Test

Seven libFuzzer targets provide coverage-guided testing:

1. **fuzz_actor_move**: Tests actor movement/collision resolution and corner assist
   against a tile map
2. **fuzz_actor_animation**: Tests the walk-cycle animation state machine
3. **fuzz_combat**: Plays fuzzer-chosen frames (movement, attacks, potions, odd frame
   times) against enemies and strolling NPCs and checks health, timers, knockback, gold
   drops and pickup, that nothing ends up in a wall, that slimes never move into one
   another, that NPCs stay on their leash and never walk into anyone or onto a door, that
   particles stay bounded and finite, that the weather stays in range and never jumps,
   and that the clock and chatter stay in range
4. **fuzz_tilemap_parse**: Tests the tile map file parser (including the `OVERLAY`,
   `WARPS`, `NPCS`, `ITEMS`, `ENEMIES` and `AMBIENT` sections and the `OUTDOORS` marker)
   against malformed input
5. **fuzz_dialogue_parse**: Tests the dialogue script parser (one conversation or
   several, and chatter) against malformed input, and checks conversation and chatter
   choice on what it parses
6. **fuzz_savegame_load**: Tests the save-game file parser against malformed input
7. **fuzz_resource_path**: Tests resource path discovery

All fuzzers use AddressSanitizer and UndefinedBehaviorSanitizer for memory safety validation.
The three parser fuzzers (tile map, dialogue, save game) hand their input to the
parsers as an in-memory stream (`fmemopen`) rather than a temp file, so they never
wait on the disk and leave nothing behind in `/tmp`.

### Debug Analysis

Debug mode runs multiple static and dynamic analysis tools:

- **GCC/Clang compilation** with all warnings enabled
- **cppcheck**: Exhaustive static analysis
- **clang-tidy**: Lint checks and best practices
- **scan-build**: Clang static analyzer
- **AddressSanitizer (ASAN)**: Memory error detection
- **UndefinedBehaviorSanitizer (UBSan)**: Undefined behavior detection
- **Valgrind**: Memory leak detection

All logs are saved to `logs/` directory with timestamps.

## Save Game

Progress (current room, spawn tile, gold, potions, and collected items) is stored at
`$HOME/.purple/save.txt` (`%APPDATA%\purple\save.txt` on Windows) and loaded automatically on launch; see `savegame.c/h`.
Saves are written atomically (to `save.txt.tmp`, then renamed into place), so a crash
mid-save keeps the previous save. A saved spawn that no longer fits the map (out of
bounds or on a solid tile) is replaced with a walkable one on load.

## Credits

- **Graphics Library**: [Raylib](https://www.raylib.com/)
- **Test Framework**: [Unity](https://www.throwtheswitch.org/unity)
- **Font**: KenPixel by [Kenney](https://www.kenney.nl) — [Kenney Fonts](https://opengameart.org/content/kenney-fonts) (CC0)
- **Art**: [Kenney](https://www.kenney.nl) — [Tiny Dungeon](https://opengameart.org/content/tiny-dungeon)
  and [Tiny Town](https://opengameart.org/content/tiny-town) (CC0)

## License

MIT License - see [LICENSE.txt](LICENSE.txt) for details.

Third-party licenses:

- Raylib: [resources/RAY-LICENSE.txt](resources/RAY-LICENSE.txt)
- Unity Test Framework: [resources/UNITY-LICENSE.txt](resources/UNITY-LICENSE.txt)
- Kenney Art and Font (Tiny Dungeon, Tiny Town and KenPixel, CC0): [resources/KENNEY-LICENSE.txt](resources/KENNEY-LICENSE.txt)
