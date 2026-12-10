#!/usr/bin/env python3
"""Build Purple's town maps from readable layouts.

Usage: python3 tools/mapgen/mapgen.py [output dir]   (default: resources/maps)

Each map is described in layouts.py as an ASCII terrain grid plus lists of
buildings, NPCs, items, warps and enemies. This script turns that into the strict
.map format LoadTileMap reads (see tilemap.h):

  * TILES   - ground art (grass, road, floor, roofs, walls)
  * OVERLAY - art drawn on top (trees, fences, furniture, door/gable pieces)
  * COLLISION - computed from what's on each cell

Art ids follow DecodeTileArt (game.h): 1000 + n is Tiny Town tile n,
2000 + n is Tiny Dungeon tile n. Roads and fences are autotiled from their
neighbours, so a layout only says *where* they are.

The generated .map files are committed; rerun this after editing a layout.
"""

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import layouts  # noqa: E402  (needs HERE on the path)

TOWN = 1000
DUNGEON = 2000

# ---- Tiny Town art (index = row * 12 + column) ----
GRASS = TOWN + 0
GRASS_TUFTS = TOWN + 1
GRASS_FLOWERS = TOWN + 2
STEPPING_STONES = TOWN + 43

# Dirt road nine-slice: key is which sides border grass.
ROAD = {
    frozenset(): TOWN + 25,
    frozenset("N"): TOWN + 13, frozenset("S"): TOWN + 37,
    frozenset("W"): TOWN + 24, frozenset("E"): TOWN + 26,
    frozenset("NW"): TOWN + 12, frozenset("NE"): TOWN + 14,
    frozenset("SW"): TOWN + 36, frozenset("SE"): TOWN + 38,
}
# Inner corners: road on every side, grass only diagonally.
ROAD_INNER = {"NW": TOWN + 39, "NE": TOWN + 40, "SE": TOWN + 41, "SW": TOWN + 42}

# Fence pieces, keyed by which neighbours are also fence.
FENCE = {
    frozenset("WE"): TOWN + 81, frozenset("E"): TOWN + 80, frozenset("W"): TOWN + 82,
    frozenset("S"): TOWN + 47, frozenset("N"): TOWN + 71, frozenset("NS"): TOWN + 56,
    frozenset("ES"): TOWN + 44, frozenset("WS"): TOWN + 46, frozenset("WES"): TOWN + 45,
    frozenset("NE"): TOWN + 68, frozenset("NW"): TOWN + 70,
    frozenset(): TOWN + 47,
}

# Dense forest: Kenney's interlocking tree-cluster tile repeats seamlessly.
# (The sheet's edge pieces leave stray trunks along ragged edges, so every
# forest cell uses the centre piece and the edge is a clean cut.)
FOREST = TOWN + 19

# Single-tile props drawn over grass: char -> (art id, solid).
TOWN_PROPS = {
    "o": (TOWN + 15, True),   # orange round tree (orchard)
    "g": (TOWN + 16, True),   # green round tree
    "p": (TOWN + 28, True),   # green pine
    "q": (TOWN + 27, True),   # orange pine
    "y": (TOWN + 16, True),   # green round tree (variant spot)
    "b": (TOWN + 5, True),    # bush
    "w": (TOWN + 104, True),  # well
    "h": (TOWN + 94, True),   # beehive
    "W": (TOWN + 57, True),   # wheelbarrow
    "l": (TOWN + 106, True),  # log pile
    "k": (TOWN + 107, True),  # sack
    "x": (TOWN + 131, True),  # bucket of water
    "r": (TOWN + 95, True),   # archery target
    "s": (TOWN + 17, False),  # sprouting crop
    "m": (TOWN + 29, False),  # mushrooms
}

# Roof and wall pieces for stamped buildings.
ROOFS = {
    "red":  {"top": (52, 53, 54), "dormer": 55, "low": (64, 65, 66), "gable": 67},
    "grey": {"top": (48, 49, 50), "dormer": 51, "low": (60, 61, 62), "gable": 63},
}
WALLS = {
    "wood":  {"left": 72, "mid": 73, "right": 75, "window": 84, "door": 85},
    "stone": {"left": 76, "mid": 77, "right": 79, "window": 88, "door": 89},
}

# ---- Tiny Dungeon art for interiors ----
INTERIOR_PROPS = {
    "T": (DUNGEON + 72, True),   # table
    "t": (DUNGEON + 73, False),  # stool
    "D": (DUNGEON + 75, True),   # chest of drawers
    "B": (DUNGEON + 63, True),   # bookshelf
    "O": (DUNGEON + 82, True),   # barrel
    "X": (DUNGEON + 61, True),   # crate
    "C": (DUNGEON + 89, True),   # chest
    "A": (DUNGEON + 64, True),   # anvil
    "I": (DUNGEON + 74, True),   # iron workpiece
    "1": (DUNGEON + 104, True),  # sword on display
    "2": (DUNGEON + 118, True),  # axe on display
    "3": (DUNGEON + 117, True),  # hammer on display
    "4": (DUNGEON + 102, True),  # shield on display
    "5": (DUNGEON + 113, True),  # potions...
    "6": (DUNGEON + 114, True),
    "7": (DUNGEON + 115, True),
    "8": (DUNGEON + 116, True),
    "9": (DUNGEON + 126, True),  # vial
    "S": (DUNGEON + 54, True),   # stove
    "K": (DUNGEON + 55, True),   # cupboard
    "P": (DUNGEON + 56, True),   # cooking pot
    "R": (DUNGEON + 66, True),   # round table
}
WALL_BRICK = DUNGEON + 40
WALL_BANNER = DUNGEON + 29


class MapError(Exception):
    pass


def cell_hash(x, y, salt=0):
    """A fixed per-cell pseudo-random number, so regenerating is stable."""
    h = (x * 73856093) ^ (y * 19349663) ^ (salt * 83492791)
    h ^= h >> 13
    h = (h * 0x5BD1E995) & 0xFFFFFFFF
    return h ^ (h >> 15)


class Grid:
    def __init__(self, rows):
        self.rows = rows
        self.h = len(rows)
        self.w = len(rows[0])
        for i, row in enumerate(rows):
            if len(row) != self.w:
                raise MapError(f"row {i} is {len(row)} wide, expected {self.w}")

    def at(self, x, y, outside):
        if 0 <= x < self.w and 0 <= y < self.h:
            return self.rows[y][x]
        return outside


SIDES = {"N": (0, -1), "S": (0, 1), "W": (-1, 0), "E": (1, 0)}


def neighbours(grid, x, y, match, outside):
    """The set of sides (N/S/W/E) whose neighbour satisfies match()."""
    return frozenset(s for s, (dx, dy) in SIDES.items()
                     if match(grid.at(x + dx, y + dy, outside)))


class Builder:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.ground = [[0] * w for _ in range(h)]
        self.overlay = [[0] * w for _ in range(h)]
        self.solid = [[0] * w for _ in range(h)]
        self.warps = []
        self.npcs = []
        self.items = []
        self.enemies = []
        self.ambient = None  # an AMBIENT kind name, or None for none
        self.outdoors = False  # under the sky: the weather shows here

    def set(self, x, y, ground=None, overlay=None, solid=None):
        if ground is not None:
            self.ground[y][x] = ground
        if overlay is not None:
            self.overlay[y][x] = overlay
        if solid is not None:
            self.solid[y][x] = 1 if solid else 0

    def write(self, path):
        def grid(rows):
            return "\n".join(",".join(str(v) for v in row) for row in rows)
        parts = [f"WIDTH {self.w}", f"HEIGHT {self.h}",
                 "TILES", grid(self.ground),
                 "COLLISION", grid(self.solid),
                 "OVERLAY", grid(self.overlay),
                 "WARPS", str(len(self.warps))]
        parts += [f"{x},{y},{dest},{dx},{dy}" for x, y, dest, dx, dy in self.warps]
        parts += ["NPCS", str(len(self.npcs))]
        parts += [",".join(str(v) for v in npc) for npc in self.npcs]
        parts += ["ITEMS", str(len(self.items))]
        parts += [f"{x},{y},{item_id},{name}" for x, y, item_id, name in self.items]
        if self.enemies:
            parts += ["ENEMIES", str(len(self.enemies))]
            parts += [f"{x},{y},{kind}" for x, y, kind in self.enemies]
        if self.ambient:
            parts += ["AMBIENT", self.ambient]
        if self.outdoors:
            parts += ["OUTDOORS"]
        with open(path, "w", newline="\n") as f:
            f.write("\n".join(parts) + "\n")


# ---------------------------------------------------------------- town

def build_town(spec):
    grid = Grid(spec["terrain"])
    b = Builder(grid.w, grid.h)
    b.outdoors = True  # terrain maps are out under the sky
    is_road = lambda c: c in "#"
    is_fence = lambda c: c == "F"

    for y in range(grid.h):
        for x in range(grid.w):
            c = grid.rows[y][x]
            # Grass under everything outdoors; a few tufts and flowers.
            r = cell_hash(x, y) % 100
            grass = GRASS_FLOWERS if (c == "*" or r < 4) else GRASS_TUFTS if r < 22 else GRASS
            b.set(x, y, ground=grass, solid=False)

            if c in ".*H":
                pass  # H is filled in by a building stamp below
            elif c == "#":
                grassy = neighbours(grid, x, y, lambda n: not is_road(n), "#")
                if grassy:
                    if grassy not in ROAD:
                        raise MapError(f"road at ({x},{y}) is too thin: grass on {sorted(grassy)}")
                    b.set(x, y, ground=ROAD[grassy])
                else:
                    tile = ROAD[frozenset()]
                    for corner, (dx, dy) in (("NW", (-1, -1)), ("NE", (1, -1)),
                                             ("SE", (1, 1)), ("SW", (-1, 1))):
                        if not is_road(grid.at(x + dx, y + dy, "#")):
                            tile = ROAD_INNER[corner]
                    b.set(x, y, ground=tile)
            elif c == ":":
                b.set(x, y, ground=STEPPING_STONES)
            elif c == "F":
                key = neighbours(grid, x, y, is_fence, ".")
                if key not in FENCE:
                    raise MapError(f"fence at ({x},{y}) has no piece for {sorted(key)}")
                b.set(x, y, overlay=FENCE[key], solid=True)
            elif c == "T":
                b.set(x, y, overlay=FOREST, solid=True)
            elif c in TOWN_PROPS:
                art, solid = TOWN_PROPS[c]
                b.set(x, y, overlay=art, solid=solid)
            else:
                raise MapError(f"unknown terrain {c!r} at ({x},{y})")

    stamped = set()
    for bld in spec["buildings"]:
        stamped |= stamp_building(b, grid, bld)
    for y in range(grid.h):
        for x in range(grid.w):
            if (grid.rows[y][x] == "H") != ((x, y) in stamped):
                raise MapError(f"building footprint and 'H' cells disagree at ({x},{y})")

    add_people(b, spec)
    return b


def stamp_building(b, grid, bld):
    """A house: two roof rows over one wall row, `w` tiles wide at (x, y).
    The door sits under the roof's gable; windows go where asked."""
    x0, y0, w = bld["x"], bld["y"], bld["w"]
    roof, wall = ROOFS[bld["roof"]], WALLS[bld["wall"]]
    door = bld["door"]                       # column offset of the door
    windows = set(bld.get("windows", ()))    # column offsets of windows
    dormers = set(bld.get("dormers", ()))
    if not (0 < door < w - 1):
        raise MapError(f"{bld['name']}: the door must not be on an end wall")
    cells = set()
    for i in range(w):
        part = 0 if i == 0 else 2 if i == w - 1 else 1
        top = roof["dormer"] if i in dormers else roof["top"][part]
        b.set(x0 + i, y0, ground=TOWN + top, solid=True)
        b.set(x0 + i, y0 + 1, ground=TOWN + roof["low"][part], solid=True,
              overlay=TOWN + roof["gable"] if i == door else None)
        if i == door:
            piece = wall["door"]
        elif i in windows:
            piece = wall["window"]
        else:
            piece = wall["left"] if i == 0 else wall["right"] if i == w - 1 else wall["mid"]
        b.set(x0 + i, y0 + 2, ground=TOWN + piece, solid=True)
        cells |= {(x0 + i, y0), (x0 + i, y0 + 1), (x0 + i, y0 + 2)}
    if "enter" in bld:
        # Walking up into the door goes inside; the door tile itself is
        # walkable so the player can step onto it.
        dest, dx, dy = bld["enter"]
        b.set(x0 + door, y0 + 2, solid=False)
        b.warps.append((x0 + door, y0 + 2, dest, dx, dy))
    return cells


def add_people(b, spec):
    # NPCs are (x, y, dialogue, sprite) or (x, y, dialogue, sprite, shop).
    for npc in spec.get("npcs", ()):
        x, y, dialogue = npc[:3]
        if b.solid[y][x]:
            raise MapError(f"NPC {dialogue} stands on a solid tile ({x},{y})")
        b.npcs.append(tuple(npc))
    for item in spec.get("items", ()):
        b.items.append(item)
    for warp in spec.get("warps", ()):
        b.warps.append(warp)
    for x, y, kind in spec.get("enemies", ()):
        if b.solid[y][x]:
            raise MapError(f"{kind} at ({x},{y}) spawns on a solid tile")
        b.enemies.append((x, y, kind))
    ambient = spec.get("ambient", b.ambient)
    if ambient not in (None, "butterflies", "fireflies", "dust"):
        raise MapError(f"unknown ambience {ambient!r}")
    b.ambient = ambient


# ------------------------------------------------------------ interiors

def build_interior(spec):
    grid = Grid(spec["layout"])
    b = Builder(grid.w, grid.h)
    b.ambient = "dust"  # unless the spec says otherwise
    floor = spec["floor"]
    for y in range(grid.h):
        for x in range(grid.w):
            c = grid.rows[y][x]
            speckle = DUNGEON + 49 if floor == DUNGEON + 48 and cell_hash(x, y, 7) % 6 == 0 else floor
            if c == "#":
                b.set(x, y, ground=WALL_BRICK, solid=True)
            elif c == "^":
                b.set(x, y, ground=WALL_BANNER, solid=True)
            elif c in ".@":
                b.set(x, y, ground=speckle, solid=False)
            elif c in INTERIOR_PROPS:
                art, solid = INTERIOR_PROPS[c]
                b.set(x, y, ground=speckle, overlay=art, solid=solid)
            else:
                raise MapError(f"unknown interior cell {c!r} at ({x},{y})")
            if c == "@":
                # The way out: back to the street, one tile below the door.
                b.warps.append((x, y, *spec["exit"]))
    add_people(b, spec)
    return b


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..", "resources", "maps")
    os.makedirs(out_dir, exist_ok=True)
    for name, spec in layouts.MAPS.items():
        builder = build_town(spec) if "terrain" in spec else build_interior(spec)
        path = os.path.join(out_dir, name)
        builder.write(path)
        print(f"wrote {path} ({builder.w}x{builder.h}, {len(builder.npcs)} NPCs, "
              f"{len(builder.warps)} warps, {len(builder.enemies)} enemies)")


if __name__ == "__main__":
    try:
        main()
    except MapError as e:
        sys.exit(f"mapgen: {e}")
