/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: economy.c
    Description: Window-independent gold rules: gold dropped by defeated
                 enemies, the shops and what they sell, buying, and potions
========================================================================= */

#include "economy.h"
#include "game.h"
#include <stddef.h>
#include <string.h>

static const Shop SHOPS[] = {
    { "general", "Tilly's General Store", 3, {
        { WARE_KEEPSAKE, "Coil of Rope", 5, ITEM_ID_ROPE },
        { WARE_KEEPSAKE, "Jar of Honey", 8, ITEM_ID_HONEY },
        { WARE_KEEPSAKE, "Lamp Oil", 6, ITEM_ID_LAMP_OIL },
    } },
    { "smithy", "Brannoc's Smithy", 1, {
        { WARE_SWORD, "Steel Sword", 60, ITEM_ID_STEEL_SWORD },
    } },
    { "apothecary", "The Violet Phial", 1, {
        { WARE_POTION, "Healing Potion", 12, -1 },
    } },
};
#define SHOP_COUNT ((int)(sizeof(SHOPS) / sizeof(SHOPS[0])))

const Shop *FindShop(const char *id)
{
    if (!id || !id[0]) return NULL;
    for (int i = 0; i < SHOP_COUNT; ++i) {
        if (strcmp(SHOPS[i].id, id) == 0) return &SHOPS[i];
    }
    return NULL;
}

PurchaseResult CheckPurchase(const SaveGame *save, const Ware *ware)
{
    if (!save || !ware) return PURCHASE_INVALID;
    if (ware->kind == WARE_POTION) {
        if (save->potions >= SAVEGAME_MAX_POTIONS) return PURCHASE_FULL;
    } else {
        if (SaveGameHasItem(save, ware->itemId)) return PURCHASE_ALREADY_OWNED;
        if (save->itemCount >= SAVEGAME_MAX_ITEMS) return PURCHASE_FULL;
    }
    if (save->gold < ware->price) return PURCHASE_NOT_ENOUGH_GOLD;
    return PURCHASE_OK;
}

PurchaseResult BuyWare(SaveGame *save, const Ware *ware)
{
    PurchaseResult result = CheckPurchase(save, ware);
    if (result != PURCHASE_OK) return result;
    if (ware->kind == WARE_POTION) {
        save->potions++;
    } else if (!AddSaveGameItem(save, ware->itemId, ware->name)) {
        // CheckPurchase ruled out every reason this could fail except an
        // unstorable name, which the shop table never has.
        return PURCHASE_INVALID;
    }
    save->gold -= ware->price;
    return PURCHASE_OK;
}

int AddGold(SaveGame *save, int amount)
{
    if (!save || amount <= 0) return 0;
    int room = SAVEGAME_MAX_GOLD - save->gold;
    if (room <= 0) return 0;
    int added = (amount < room) ? amount : room;
    save->gold += added;
    return added;
}

int SwordDamageFor(const SaveGame *save)
{
    return SaveGameHasItem(save, ITEM_ID_STEEL_SWORD) ? UPGRADED_SWORD_DAMAGE : SWORD_DAMAGE;
}

int DrinkPotion(SaveGame *save, PlayerCombat *pc)
{
    if (!save || !pc) return 0;
    if (save->potions <= 0 || IsPlayerDefeated(pc) || pc->health >= PLAYER_MAX_HEALTH) return 0;
    save->potions--;
    pc->health += POTION_HEAL;
    if (pc->health > PLAYER_MAX_HEALTH) pc->health = PLAYER_MAX_HEALTH;
    return 1;
}

int SlimeGoldAmount(unsigned int *rng)
{
    if (!rng) return SLIME_GOLD_MIN;
    // xorshift32, as combat.c's enemy wandering uses.
    unsigned int x = *rng;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    *rng = x;
    return SLIME_GOLD_MIN + (int)(x % (unsigned int)(SLIME_GOLD_MAX - SLIME_GOLD_MIN + 1));
}

int DropGoldFromDefeated(Enemy *enemies, int enemyCount, GoldDrop *drops,
                         int *dropCount, int maxDrops)
{
    if (!enemies || !drops || !dropCount) return 0;
    int added = 0;
    for (int i = 0; i < enemyCount && *dropCount < maxDrops; ++i) {
        Enemy *enemy = &enemies[i];
        if (IsEnemyAlive(enemy) || enemy->looted) continue;
        enemy->looted = 1;
        float cx = enemy->actor.position.x + enemy->actor.width / 2.0f;
        float cy = enemy->actor.position.y + enemy->actor.height / 2.0f;
        drops[(*dropCount)++] = (GoldDrop){
            .box = { cx - GOLD_DROP_SIZE / 2.0f, cy - GOLD_DROP_SIZE / 2.0f,
                     GOLD_DROP_SIZE, GOLD_DROP_SIZE },
            .amount = SlimeGoldAmount(&enemy->rng)
        };
        added++;
    }
    return added;
}

int CollectGoldDrops(GoldDrop *drops, int *dropCount, Rectangle playerBox, SaveGame *save)
{
    if (!drops || !dropCount || !save) return 0;
    int collected = 0;
    int kept = 0;
    for (int i = 0; i < *dropCount; ++i) {
        if (BoxesOverlap(drops[i].box, playerBox)) {
            collected += drops[i].amount;
            AddGold(save, drops[i].amount);
        } else {
            drops[kept++] = drops[i];
        }
    }
    *dropCount = kept;
    return collected;
}
