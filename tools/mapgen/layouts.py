"""Layouts for Purple's maps, built by mapgen.py (see its docstring).

Town terrain legend (one character per tile):
  T forest      # dirt road     : stepping stones   . grass   * flowers
  F fence       H building (filled by a BUILDINGS entry; must match exactly)
  o orange tree g green tree    p pine   q orange pine   y small pine
  b bush        w well          h beehive   W wheelbarrow   l log pile
  x water bucket  r archery target  s crop (walkable)  m mushrooms (walkable)

Interior legend:
  # brick wall  ^ wall with banner  . floor  @ exit
  T table  t stool  D drawers  B bookshelf  O barrel  X crate  C chest
  A anvil  I iron work  1 sword  2 axe  3 hammer  4 shield
  5-8 potions  9 vial  S stove  K cupboard  P cooking pot  R round table

NPC entries are (tileX, tileY, dialogue file, sprite art id[, shop id]); art
ids are 1000 + Tiny Town index or 2000 + Tiny Dungeon index (see game.h), and
shop ids name a shop in economy.c. Enemy entries are (tileX, tileY, kind).
"""

SIGN = 1083            # tiny-town signpost
WIZARD = 2084
VILLAGER = 2085        # brown-haired villager
BALD = 2086
VIKING = 2087
FARMHAND = 2088
KNIGHT = 2096
KNIGHT_VISOR = 2097
YOUNGSTER = 2098
LADY = 2099
ELDER = 2100
MERCHANT = 2111        # hooded, bearded
GARDENER = 2112        # green headband

TOWN_TERRAIN = [
    "TTTTTTTTTTTTTTTTTTTTTTTTTTT##TTTTTTTTTTTTTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTTTTTTTTTT##TTTTTTTTTTTTTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTTTTTTTTTT##TTTTTTTTTTTTTTTTTTTTTTTTTTT",
    "TTTTTT...TTTT..............##.............TTTTT...TTTTTT",
    "TTTTTT...FFFFFb.....g...y..##..g......FFFFFF......TTTTTT",
    "TTTT..HHHFsssF.HHHH........##....HHHH.Fh..hF.HHH....TTTT",
    "TTTT..HHHF...F.HHHH...p....##....HHHH.F**h*F.HHH.p..TTTT",
    "TTTT..HHHFsssF.HHHH........##..b.HHHH.F****F.HHH.....TTT",
    "TTT.g..:.FF.FF...:...b.....##.....:...FF.FFF..:...b..TTT",
    "TTT...############################################...TTT",
    "TTT...############################################...TTT",
    "TTT........................##........................TTT",
    "TTT.FFFFFFFFF..g..p.....y..##..y.....p..g...FFFFFFFF.TTT",
    "TTT.Fo.o.o.oF........g.....##.....g.......b.F******F.TTT",
    "TTT.F.......F..............##...............F*b**b*F.TTT",
    "TTT.Fo.o.o.oF..HHHHH.......##........HHHHH..F******F.TTT",
    "TTT.F.......F..HHHHH...*########*....HHHHH..F*g****F.TTT",
    "TTT.Fo.o.o.oF.WHHHHH.b.##########.b.xHHHHHllF******F.TTT",
    "TTT.FFFF.FFFF....:.....##w####x##......:....FFF.FFFF.TTT",
    "TTT..............:.....##########......:.............TTT",
    "########################################################",
    "########################################################",
    "TTT.FFFFFFFFF........y.##########..FFFFFFFFFFFFFFF...TTT",
    "TTT.F*m**b**F.g........##########..F.ss.ss.ss.ss.F...TTT",
    "TTT.F*****m*F.......p..##########..FsssssssssssssF...TTT",
    "TTT.FFFF.FFFF..........*########*..FFFFFFF.FFFFFFF...TTT",
    "TTT........................##........................TTT",
    "TTT...HHH......HHHHH.....y.##..p...HHHH....HHHH......TTT",
    "TTT.y.HHH......HHHHH...g...##....g.HHHH....HHHH..g...TTT",
    "TTT...HHH...b..HHHHH.......##......HHHH..b.HHHH......TTT",
    "TTTT...:.........:.........##........:......:........TTT",
    "TTTT..############################################..TTTT",
    "TTTT..############################################..TTTT",
    "TTTT.....p.......b....*....##.......*......p........TTTT",
    "TTTT.g.........g.......*.q.##.q...m....g............TTTT",
    "TTTTTTT.....y......m.......##.............r.r.y.TTTTTTTT",
    "TTTTTTT.............TTTTT..##..TTTTTT...........TTTTTTTT",
    "TTTTTTTTTTTTTTTTTTTTTTTTTTT##TTTTTTTTTTTTTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTTTTTTTTTT##TTTTTTTTTTTTTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTTTTTTTTTT##TTTTTTTTTTTTTTTTTTTTTTTTTTT",
]

# Each building is a two-row roof over a wall row, w tiles wide at (x, y).
# door/windows/dormers are column offsets; "enter" makes the door a warp to
# (interior map, spawn x, spawn y). Every building can be entered.
TOWN_BUILDINGS = [
    # North lane
    dict(name="Bramble cottage", x=6, y=5, w=3, roof="red", wall="wood", door=1,
         enter=("maps/house_bramble.map", 5, 6)),
    dict(name="Mill house", x=15, y=5, w=4, roof="grey", wall="wood", door=2,
         windows=[1], dormers=[1],
         enter=("maps/house_mill.map", 5, 6)),
    dict(name="Weaver's house", x=33, y=5, w=4, roof="red", wall="stone", door=1,
         windows=[2],
         enter=("maps/house_weaver.map", 5, 6)),
    dict(name="Lookout cottage", x=45, y=5, w=3, roof="grey", wall="stone", door=1,
         enter=("maps/house_lookout.map", 5, 6)),
    # Main street shops
    dict(name="General store", x=15, y=15, w=5, roof="red", wall="stone", door=2,
         windows=[1, 3], dormers=[1, 3], enter=("maps/shop_general.map", 6, 7)),
    dict(name="Smithy", x=37, y=15, w=5, roof="grey", wall="stone", door=2,
         windows=[1, 3], dormers=[3], enter=("maps/shop_smithy.map", 6, 7)),
    # South lane
    dict(name="Fern cottage", x=6, y=27, w=3, roof="grey", wall="wood", door=1,
         enter=("maps/house_fern.map", 5, 6)),
    dict(name="Apothecary", x=15, y=27, w=5, roof="red", wall="wood", door=2,
         windows=[1, 3], dormers=[1], enter=("maps/shop_apothecary.map", 6, 7)),
    dict(name="Baker's house", x=35, y=27, w=4, roof="red", wall="wood", door=2,
         windows=[1],
         enter=("maps/house_baker.map", 5, 6)),
    dict(name="Hollow end", x=43, y=27, w=4, roof="grey", wall="stone", door=1,
         windows=[2], dormers=[2],
         enter=("maps/house_hollow.map", 5, 6)),
]

TOWN_NPCS = [
    # Signs
    (26, 23, "dialogue/sign_welcome.txt", SIGN),
    (18, 18, "dialogue/sign_general.txt", SIGN),
    (40, 18, "dialogue/sign_smithy.txt", SIGN),
    (18, 30, "dialogue/sign_apothecary.txt", SIGN),
    (26, 4, "dialogue/sign_north.txt", SIGN),
    (4, 19, "dialogue/sign_west.txt", SIGN),
    (51, 19, "dialogue/sign_east.txt", SIGN),
    (9, 19, "dialogue/sign_orchard.txt", SIGN),
    # Townsfolk
    (24, 19, "dialogue/mayor.txt", ELDER),
    (25, 23, "dialogue/child.txt", YOUNGSTER),
    (29, 4, "dialogue/guard_north.txt", KNIGHT),
    (26, 35, "dialogue/guard_south.txt", KNIGHT_VISOR),
    (39, 23, "dialogue/farmer.txt", GARDENER),
    (8, 14, "dialogue/orchard_keeper.txt", FARMHAND),
    (40, 7, "dialogue/beekeeper.txt", VILLAGER),
    (48, 15, "dialogue/lady_violet.txt", LADY),
    (49, 19, "dialogue/traveller.txt", VIKING),
    (7, 24, "dialogue/gardener.txt", BALD),
    (20, 11, "dialogue/miller.txt", VILLAGER),
    (31, 30, "dialogue/baker.txt", YOUNGSTER),
]

TOWN_ITEMS = [
    (10, 16, 1, "Rusty Key"),   # hidden among the orchard trees
]

# The north road leads out to the Old Wood.
TOWN_WARPS = [
    (27, 0, "maps/old_wood.map", 20, 22),
    (28, 0, "maps/old_wood.map", 21, 22),
]

# The Old Wood: forest clearings north of town, home to slimes. Same legend
# as the town terrain; its road runs off the bottom edge back to town.
OLD_WOOD_TERRAIN = [
    "TTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTT",
    "TTTT.......TTTTTTTTTTTTTTT........TTTTTT",
    "TTT..m..p...TTTTTTTTTTTT....m......TTTTT",
    "TTT.........TTTTTTTTTT.....q.....m..TTTT",
    "TTTT..y...m..TTTTTTT.........b......TTTT",
    "TTTTT.........TTTTT....p.........TTTTTTT",
    "TTTTTT..b......TTT...........TTTTTTTTTTT",
    "TTTTTTT...........................TTTTTT",
    "TTTTTTTT....p.......##......m......TTTTT",
    "TTTTTTTTT...........##..............TTTT",
    "TTTTTTTTTT..m....y..##...l....g......TTT",
    "TTTTTTTTTTT.........##..........m....TTT",
    "TTTTTTT.....q.......##......TTT......TTT",
    "TTTTT.....m.........##.....TTTTT....TTTT",
    "TTTT..........b.....##.....TTTTT...TTTTT",
    "TTTT...p............##......TTT...TTTTTT",
    "TTTTT......TTTT.....##..m........TTTTTTT",
    "TTTTTT....TTTTTTT...##.........TTTTTTTTT",
    "TTTTTTTTTTTTTTTTTT..##..TTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTT.##.TTTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTT.##.TTTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTT.##.TTTTTTTTTTTTTTTTT",
    "TTTTTTTTTTTTTTTTTTTT##TTTTTTTTTTTTTTTTTT",
]

OLD_WOOD_WARPS = [
    (20, 23, "maps/town.map", 27, 1),
    (21, 23, "maps/town.map", 28, 1),
]

OLD_WOOD_NPCS = [
    (22, 18, "dialogue/sign_old_wood.txt", SIGN),
]

OLD_WOOD_ENEMIES = [
    (6, 4, "slime"), (9, 7, "slime"), (29, 4, "slime"), (32, 6, "slime"),
    (12, 10, "slime"), (33, 12, "slime"), (8, 15, "slime"), (25, 15, "slime"),
]

# The way back out of each shop lands one tile below its door.
SHOP_GENERAL = [
    "#############",
    "####^###^####",
    "#BDBD..OOXXX#",
    "#..........X#",
    "#TTTT......O#",
    "#...........#",
    "#C.t......XO#",
    "#C..........#",
    "######@######",
]

SHOP_SMITHY = [
    "#############",
    "####^###^####",
    "#1234..ODXXI#",
    "#..........I#",
    "#..A...A....#",
    "#...........#",
    "#O.........C#",
    "#OX.......XC#",
    "######@######",
]

SHOP_APOTHECARY = [
    "#############",
    "####^###^####",
    "#BB5678BB9.B#",
    "#...........#",
    "#.TTTT......#",
    "#.....t.....#",
    "#.........O.#",
    "#D.........C#",
    "######@######",
]


# Homes: 11 x 8, the door in the middle of the bottom wall.
HOUSE_BRAMBLE = [
    "###########",
    "##^#####^##",
    "#SKP...DD.#",
    "#.........#",
    "#..tTt..R.#",
    "#.........#",
    "#O.......C#",
    "#####@#####",
]

HOUSE_MILL = [
    "###########",
    "#^#######^#",
    "#XXOO..DKS#",
    "#X........#",
    "#...tTTt..#",
    "#.........#",
    "#OO......C#",
    "#####@#####",
]

HOUSE_WEAVER = [
    "###########",
    "##^##^##^##",
    "#DBDB...SK#",
    "#.........#",
    "#.R.....t.#",
    "#......tT.#",
    "#C........#",
    "#####@#####",
]

HOUSE_LOOKOUT = [
    "###########",
    "#^#######^#",
    "#14..C..DK#",
    "#.........#",
    "#..tTt....#",
    "#.........#",
    "#XO.....OX#",
    "#####@#####",
]

HOUSE_FERN = [
    "###########",
    "##^#####^##",
    "#KS.....BD#",
    "#.........#",
    "#.R....R..#",
    "#.........#",
    "#O.......O#",
    "#####@#####",
]

HOUSE_BAKER = [
    "###########",
    "##^#####^##",
    "#SSPK..OOX#",
    "#........X#",
    "#.TTT.....#",
    "#.........#",
    "#C...t...O#",
    "#####@#####",
]

HOUSE_HOLLOW = [
    "###########",
    "#^##^#^##^#",
    "#BBBB.BBBB#",
    "#.........#",
    "#..tTTt...#",
    "#.........#",
    "#D..R....C#",
    "#####@#####",
]

# Every map names its ambience (see AmbientKind in tilemap.h): butterflies
# outdoors, fireflies in the woods, dust motes indoors. Interiors default
# to "dust" (see build_interior).
MAPS = {
    "town.map": dict(terrain=TOWN_TERRAIN, buildings=TOWN_BUILDINGS,
                     npcs=TOWN_NPCS, items=TOWN_ITEMS, warps=TOWN_WARPS,
                     ambient="butterflies"),
    "old_wood.map": dict(terrain=OLD_WOOD_TERRAIN, buildings=[], npcs=OLD_WOOD_NPCS,
                         warps=OLD_WOOD_WARPS, enemies=OLD_WOOD_ENEMIES,
                         ambient="fireflies"),
    "shop_general.map": dict(layout=SHOP_GENERAL, floor=2000,
                             exit=("maps/town.map", 17, 18),
                             npcs=[(5, 3, "dialogue/shopkeeper_general.txt", MERCHANT, "general")]),
    "shop_smithy.map": dict(layout=SHOP_SMITHY, floor=2000,
                            exit=("maps/town.map", 39, 18),
                            npcs=[(5, 4, "dialogue/shopkeeper_smithy.txt", VIKING, "smithy")]),
    "shop_apothecary.map": dict(layout=SHOP_APOTHECARY, floor=2048,
                                exit=("maps/town.map", 17, 30),
                                npcs=[(6, 4, "dialogue/shopkeeper_apothecary.txt", WIZARD, "apothecary")]),
    "house_bramble.map": dict(layout=HOUSE_BRAMBLE, floor=2000,
                              exit=("maps/town.map", 7, 8),
                              npcs=[(4, 3, "dialogue/granny_bramble.txt", ELDER)]),
    "house_mill.map": dict(layout=HOUSE_MILL, floor=2048,
                           exit=("maps/town.map", 17, 8),
                           npcs=[(7, 3, "dialogue/miller_wife.txt", FARMHAND)]),
    "house_weaver.map": dict(layout=HOUSE_WEAVER, floor=2000,
                             exit=("maps/town.map", 34, 8),
                             npcs=[(3, 3, "dialogue/weaver.txt", LADY)]),
    "house_lookout.map": dict(layout=HOUSE_LOOKOUT, floor=2048,
                              exit=("maps/town.map", 46, 8),
                              npcs=[(7, 4, "dialogue/old_soldier.txt", KNIGHT_VISOR)]),
    "house_fern.map": dict(layout=HOUSE_FERN, floor=2048,
                           exit=("maps/town.map", 7, 30),
                           npcs=[(5, 4, "dialogue/fern.txt", GARDENER)]),
    "house_baker.map": dict(layout=HOUSE_BAKER, floor=2048,
                            exit=("maps/town.map", 37, 30),
                            npcs=[(6, 3, "dialogue/baker_mum.txt", FARMHAND)]),
    "house_hollow.map": dict(layout=HOUSE_HOLLOW, floor=2000,
                             exit=("maps/town.map", 44, 30),
                             npcs=[(5, 2, "dialogue/scholar.txt", WIZARD)]),
}
