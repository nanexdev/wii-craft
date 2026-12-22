#pragma once
#include "common.h"

/* Monster spawners (MobSpawnerBaseLogic) and villager trading (EntityVillager, MerchantRecipe) of 1.7.10. */
#define OFFER_MAX 8
#define TRADER_MAX 48

typedef struct {
	ItemStack buy, extra, sell; /* extra may be empty */
	u8 uses, limit, spare[2];
} Offer;

/* As saved. A villager is known by the number in its colour and marking. */
typedef struct {
	u16 id;
	u8 count, profession;
	Offer offers[OFFER_MAX];
} Trader;

void trade_reset(void);
/* The trader of that number, made with its first offer when new. NULL when the table is full. */
Trader *trader_open(int id, int profession);
void trader_forget(int id); /* the villager died */
void trader_used(Trader *t, int offer); /* one trade made */
int trade_pack(Trader *out);
void trade_unpack(const Trader *in, int count);

void spawner_register(int x, int y, int z);
void spawner_rescan(void);
void spawner_update(f32 ticks);
void spawner_draw(void); /* the mob turning inside each cage */
int spawner_use(int x, int y, int z); /* a spawn egg sets what it makes */
