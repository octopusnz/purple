# Purple

A 2D top-down action-adventure game in C using Raylib. **In active development**: this
started as a Pong clone and is being pivoted into an adventure game (tile-based maps,
free player movement, a scrolling camera, room transitions, NPCs with dialogue, items
with a save file), reusing its raylib setup and its heavy test/fuzz/static-analysis
discipline. Currently: walk around a room, fight slimes with a sword, talk to an NPC,
collect an item, and move between two connected rooms, with progress saved automatically.

## Requirements

- GCC 15.2.0 or Clang (for compilation)
- Raylib library
- Unity test framework (for running tests)
- Linux or macOS:
  - **Linux**: use `compile.sh`
  - **macOS** (Apple Silicon, Homebrew): use `compile-mac.sh`, which takes the same
    options. Install dependencies with `brew install raylib gcc llvm` (`llvm` provides
    the libFuzzer clang, clang-tidy, and scan-build); `brew install cppcheck` is
    optional. Valgrind isn't available on Apple Silicon, so debug mode skips it
    (AddressSanitizer covers memory errors). Debug mode prints a "Skipping" line for any
    missing tool.

## Building

The commands below use `compile.sh`; on macOS, run `compile-mac.sh` with the same
options instead.

### Production Build

```bash
./compile.sh
```

Produces an optimized binary at `build/main` with size optimizations and stripped symbols.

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

### Fuzz Testing

```bash
./compile.sh --fuzz       # Quick run: 60s per target (11 min total)
./compile.sh --fuzz-long  # Extended run: 12 min per target (132 min total)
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
- **Space**: Swing your sword at whatever is in front of you
- **Enter**: Interact with an NPC you're facing, and advance/close dialogue

## Gameplay

- Walk around a room; solid tiles (walls, obstacles) block movement
- The player is an animated sprite (placeholder art) with a directional walk cycle
- The camera scrolls to follow the player, clamped to the room's edges
- Walking onto a door tile fades to black, loads the connected room, and fades back in;
  `room1.map` and `room2.map` are connected by one door each
- Face an NPC and press Enter to talk; press Enter again to advance each line and close
  the dialogue box
- Walk onto an item to collect it automatically; a short "Got: ..." message confirms the
  pickup, and the item count shows in the top-left corner
- Progress (current room, spawn point, and collected items) is saved automatically after
  every pickup and every room transition, and resumed automatically on next launch

### Combat

- Press Space to swing your sword. It hits anything just in front of you, and you stand
  still for the swing and a short cooldown after it
- Slimes wander, chase you once you're within 5 tiles, and hurt you on contact. Two sword
  hits defeat one; each hit knocks it back
- You have 6 health, shown as pips under the item count. Getting hit costs 1, knocks you
  back, and makes you invulnerable (flashing) for a second
- At 0 health you're defeated: after the message you respawn at the room's entry point
  with full health, and the room's slimes reset
- Slimes also come back whenever you re-enter a room. Health isn't saved: every launch
  starts at full health
- Combat numbers (damage, speeds, timings, chase range) are constants at the top of
  `combat.h`
- Each map places its enemies in an optional `ENEMIES` section at the end of the file, one
  `tileX,tileY,slime` line per enemy after a count (see `tilemap.h`)

## Project Structure

```text
purple/
├── main.c                   # Game loop and rendering
├── game.c/h                 # Window-independent game rules (spawn placement, camera
│                             # clamping, facing/tile helpers, warp triggering, NPC blocking)
├── combat.c/h               # Window-independent combat rules (health, sword, knockback,
│                             # invulnerability, enemy AI)
├── fileio.c/h               # Shared text-file helpers: line reading, strict int/field
│                             # parsing, data directory, atomic (crash-safe) file writes
├── actor.c/h                # Actor movement and tile collision resolution
├── tilemap.c/h              # Tile map parsing, tile/box collision, warp/NPC/item/enemy data
├── dialogue.c/h             # Dialogue script parsing
├── savegame.c/h             # Save-game persistence (room, spawn tile, collected items)
├── leaderboard.c/h          # Leaderboard persistence and sorting (dormant: not
│                             # currently used by main.c; kept in case a future win
│                             # condition wants a "fastest completion" leaderboard again)
├── resource.c/h             # Resource file discovery with fallback paths
├── compile.sh               # Linux build script (production/debug/test/fuzz modes)
├── compile-mac.sh           # macOS (Homebrew) build script, same modes
├── .clang-tidy              # clang-tidy checks and the project headers it lints
├── fuzz/
│   ├── corpus/              # Fuzzing corpus, kept between runs (local only, git-ignored)
│   ├── fuzz_actor_move.c          # Actor movement/collision fuzzer
│   ├── fuzz_actor_animation.c     # Actor walk-cycle animation fuzzer
│   ├── fuzz_combat.c              # Combat rules fuzzer (frames of play)
│   ├── fuzz_tilemap_parse.c       # Tile map file parser fuzzer (all sections)
│   ├── fuzz_dialogue_parse.c      # Dialogue script parser fuzzer
│   ├── fuzz_savegame_load.c       # Save-game file parser fuzzer
│   ├── fuzz_leaderboard.c         # Leaderboard sorting fuzzer
│   ├── fuzz_leaderboard_load.c    # Leaderboard file parser fuzzer
│   ├── fuzz_leaderboard_save.c    # Leaderboard file writer fuzzer
│   ├── fuzz_initials_roundtrip.c  # Leaderboard initials round-trip fuzzer
│   └── fuzz_resource_path.c       # Resource path discovery fuzzer
├── test/
│   └── test.c               # Unit tests (Unity framework)
├── resources/
│   ├── maps/                # Tile map files (custom text format)
│   ├── dialogue/            # Dialogue scripts (custom text format)
│   ├── sprites/             # Sprite sheets (currently a generated placeholder)
│   ├── orbitron/            # Orbitron variable font files
│   ├── RAY-LICENSE.txt      # Raylib license
│   ├── UNITY-LICENSE.txt    # Unity test framework license
│   └── OFL-LICENSE.txt      # Orbitron font license
├── build/                   # Compiled binaries and artifacts
│   ├── main                 # Production binary
│   ├── test_runner          # Test suite binary
│   ├── fuzz_*               # Fuzzing binaries (11 targets)
│   └── fuzz_artifacts/      # Failing fuzz inputs from the latest run (older
│                             # runs' inputs in previous/)
└── logs/                    # Debug analysis logs (ASAN, UBSan, Valgrind, etc.)
```

## Testing

### Unit Tests

The project includes 256 unit tests covering:

- Actor movement, tile collision resolution, and walk-cycle animation
- Combat: sword timing and reach, damage and invulnerability, knockback, enemy chasing and
  wandering, and that every enemy in the shipped rooms can spawn
- Tile map parsing, including the `WARPS` (room transition), `NPCS`, `ITEMS`, and optional
  `ENEMIES` sections (valid and malformed input)
- Dialogue script parsing (valid and malformed input)
- Save-game persistence (valid and malformed input)
- Shared file helpers (line reading, strict number/field parsing, atomic writes)
- Leaderboard sorting and persistence (dormant module, still fully tested)
- Resource file discovery
- NaN/Inf handling and sanitization

Run tests with:

```bash
./compile.sh --test
```

### Fuzz Test

Eleven libFuzzer targets provide coverage-guided testing:

1. **fuzz_actor_move**: Tests actor movement/collision resolution against a tile map
2. **fuzz_actor_animation**: Tests the walk-cycle animation state machine
3. **fuzz_combat**: Plays fuzzer-chosen frames (movement, attacks, odd frame times)
   against enemies and checks health, timers, knockback, and that nothing ends up in a wall
4. **fuzz_tilemap_parse**: Tests the tile map file parser (including the `WARPS`, `NPCS`,
   `ITEMS`, and `ENEMIES` sections) against malformed input
5. **fuzz_dialogue_parse**: Tests the dialogue script parser against malformed input
6. **fuzz_savegame_load**: Tests the save-game file parser against malformed input
7. **fuzz_leaderboard**: Tests entry sorting, max capacity, and edge cases
8. **fuzz_leaderboard_load** / **fuzz_leaderboard_save**: Test the leaderboard file format
9. **fuzz_initials_roundtrip**: Tests leaderboard initials round-tripping
10. **fuzz_resource_path**: Tests resource path discovery

All fuzzers use AddressSanitizer and UndefinedBehaviorSanitizer for memory safety validation.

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

Progress (current room, spawn tile, and collected items) is stored at
`$HOME/.purple/save.txt` and loaded automatically on launch; see `savegame.c/h`.
Saves are written atomically (to `save.txt.tmp`, then renamed into place), so a crash
mid-save keeps the previous save. A saved spawn that no longer fits the map (out of
bounds or on a solid tile) is replaced with a walkable one on load.

## Leaderboard (dormant)

`leaderboard.c/h` is not currently called by `main.c` (there's no win condition yet to
record) but is kept, tested, and fuzzed as-is, in case a future win condition wants a
"fastest completion" leaderboard again. When it was wired up (as the Pong version), it
stored data at `$HOME/.purple/leaderboard.txt` and tracked:

- Player initials (3 characters)
- Winner type (P = Player, A = AI)
- Time to win (in seconds)

Only the 10 fastest wins are kept, sorted by completion time. The file is one
`seconds;winner;initials` line per entry, parsed as strictly as the save file:
malformed or overlong lines are skipped, and initials containing `;` or a line break are
refused when added. The `winner` field is a Pong leftover and will need rethinking if
the leaderboard is brought back.

## Credits

- **Graphics Library**: [Raylib](https://www.raylib.com/)
- **Test Framework**: [Unity](https://www.throwtheswitch.org/unity)
- **Font**: [Orbitron](https://fonts.google.com/specimen/Orbitron)

## License

MIT License - see [LICENSE.txt](LICENSE.txt) for details.

Third-party licenses:

- Raylib: [resources/RAY-LICENSE.txt](resources/RAY-LICENSE.txt)
- Unity Test Framework: [resources/UNITY-LICENSE.txt](resources/UNITY-LICENSE.txt)
- Orbitron Font: [resources/orbitron/OFL-LICENSE.txt](resources/orbitron/OFL-LICENSE.txt)
