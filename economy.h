/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: economy.h
    Description: Window-independent gold rules: gold dropped by defeated
                 enemies, the shops and what they sell, buying, and potions
========================================================================= */

#ifndef ECONOMY_H
#define ECONOMY_H

#include <raylib/raylib.h>
#include "combat.h"
#include "savegame.h"

#define SLIME_GOLD_MIN 2
#define SLIME_GOLD_MAX 5
#define GOLD_DROP_SIZE 16.0f       // pickup box, centred where the enemy fell
#define MAX_GOLD_DROPS 16          // per room; drops vanish when it's left
#define POTION_HEAL 3
#define UPGRADED_SWORD_DAMAGE 2

// Item ids a shop hands out, recorded in the save like found items. Kept
// clear of the ids maps give their items (small numbers).
#define ITEM_ID_STEEL_SWORD 100
#define ITEM_ID_ROPE 101
#define ITEM_ID_HONEY 102
#define ITEM_ID_LAMP_OIL 103

typedef enum {
    WARE_POTION,    // stackable, up to SAVEGAME_MAX_POTIONS
    WARE_SWORD,     // one-off: raises sword damage to UPGRADED_SWORD_DAMAGE
    WARE_KEEPSAKE   // one-off: just joins the collection
} WareKind;

typedef struct {
    WareKind kind;
    const char *name;  // shown in the shop, and stored as the item's name
    int price;         // gold, > 0
    int itemId;        // for one-off wares; unused (-1) for potions
} Ware;

#define SHOP_MAX_WARES 4

typedef struct {
    const char *id;     // what a map's NPC line names, e.g. "smithy"
    const char *title;  // heading for the shop menu
    int wareCount;
    Ware wares[SHOP_MAX_WARES];
} Shop;

typedef enum {
    PURCHASE_OK,
    PURCHASE_NOT_ENOUGH_GOLD,
    PURCHASE_ALREADY_OWNED,  // a one-off ware already bought
    PURCHASE_FULL,           // potions at the cap, or the save's item list full
    PURCHASE_INVALID         // NULL argument
} PurchaseResult;

// A coin pile on the ground, collected by walking into it.
typedef struct {
    Rectangle box;
    int amount;
} GoldDrop;

// The shop with this id, or NULL (unknown, empty or NULL id).
const Shop *FindShop(const char *id);

// Whether *save could buy *ware right now (checked in the order: invalid,
// already owned, full, not enough gold).
PurchaseResult CheckPurchase(const SaveGame *save, const Ware *ware);

// Buy *ware: on PURCHASE_OK the price is paid and the ware granted (potion
// count, or the item recorded); on anything else *save is unchanged.
PurchaseResult BuyWare(SaveGame *save, const Ware *ware);

// Add amount gold, stopping at SAVEGAME_MAX_GOLD. Returns the gold actually
// added (0 for a NULL save or amount <= 0).
int AddGold(SaveGame *save, int amount);

// Sword damage for what *save owns: UPGRADED_SWORD_DAMAGE with the steel
// sword, else SWORD_DAMAGE (also for a NULL save).
int SwordDamageFor(const SaveGame *save);

// Drink a potion: only with one in the save, while alive and hurt. Heals
// POTION_HEAL, up to PLAYER_MAX_HEALTH. Returns 1 if one was drunk.
int DrinkPotion(SaveGame *save, PlayerCombat *pc);

// Gold a slime leaves, in [SLIME_GOLD_MIN, SLIME_GOLD_MAX], drawn from (and
// advancing) the xorshift state *rng. A NULL rng gives SLIME_GOLD_MIN.
int SlimeGoldAmount(unsigned int *rng);

// For each defeated enemy not yet looted: mark it looted and leave a
// GoldDrop centred on it, while drops has room (*dropCount < maxDrops; an
// enemy that finds no room stays unlooted, to drop later). Returns the
// number of drops added.
int DropGoldFromDefeated(Enemy *enemies, int enemyCount, GoldDrop *drops,
                         int *dropCount, int maxDrops);

// Remove every drop the player's box overlaps and add its gold to *save.
// Returns the gold picked up (before AddGold's cap, so a full purse still
// clears the drops rather than leaving them underfoot forever).
int CollectGoldDrops(GoldDrop *drops, int *dropCount, Rectangle playerBox, SaveGame *save);

#endif // ECONOMY_H
