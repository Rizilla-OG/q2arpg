// q2rpg: money and vendors.
// Monsters drop cash. Each map gets one vendor near the player start with
// stock rolled at map spawn (saved in level_locals_t). Walking up to it opens
// the shop; number keys buy, X sells.

#include "../g_local.h"
#include "g_gui.h"
#include "g_optech2.h" // q2rpg: ammo magnet takes a drop out of the physics world while it flies

//==========================================================================
// Prices
//==========================================================================

// q2rpg: loot_data.json "prices" can override these
const vendor_prices_t vendor_prices_default{};
vendor_prices_t vendor_prices = vendor_prices_default;

// Level part of every price. The squared term keeps prices ahead of cash drops,
// which grow with monster level and kill count.
static float Vendor_LevelBase(int32_t item_level)
{
	const float level_f = (float)std::max(1, item_level);
	return vendor_prices.base + vendor_prices.per_level * level_f + vendor_prices.per_level_squared * level_f * level_f;
}

static int32_t Vendor_GunValue(const loot_weapon_t &g)
{
	float v = Vendor_LevelBase(Loot_GunLevel(g)) * vendor_prices.rarity_value[g.rarity < LOOT_RARITY_COUNT ? g.rarity : 0];
	if (g.element)
		v *= vendor_prices.element_mult;
	return std::max(1, (int32_t)v);
}

static int32_t Vendor_ShieldValue(const loot_shield_t &sh)
{
	float v = Vendor_LevelBase(sh.level) * vendor_prices.rarity_value[sh.rarity < LOOT_RARITY_COUNT ? sh.rarity : 0] * 1.2f;
	if (sh.special)
		v *= 1.25f;
	return std::max(1, (int32_t)v);
}

static int32_t Vendor_GrenadeValue(const loot_grenade_t &grenade)
{
	float v = Vendor_LevelBase(grenade.level) * vendor_prices.rarity_value[grenade.rarity < LOOT_RARITY_COUNT ? grenade.rarity : 0] * 1.1f;
	if (grenade.element)
		v *= vendor_prices.element_mult;
	return std::max(1, (int32_t)v);
}

static int32_t Vendor_ClassModValue(const loot_classmod_t &mod)
{
	return std::max(1, (int32_t)(Vendor_LevelBase(mod.level) * vendor_prices.rarity_value[mod.rarity < LOOT_RARITY_COUNT ? mod.rarity : 0] * 1.2f));
}

static int32_t Vendor_RelicValue(const loot_relic_t &relic)
{
	return std::max(1, (int32_t)(Vendor_LevelBase(relic.level) * vendor_prices.rarity_value[relic.rarity < LOOT_RARITY_COUNT ? relic.rarity : 0] * 1.2f));
}

static int32_t Vendor_SellPrice(int32_t value)
{
	return std::max(1, (int32_t)(value * vendor_prices.sell_fraction));
}

static int32_t Vendor_PlayerLevel(edict_t *ent)
{
	return std::max(1, ent->client->pers.loot_level);
}

static int32_t Vendor_AmmoPrice(edict_t *ent)
{
	const int32_t player_level = Vendor_PlayerLevel(ent);
	return 50 + 8 * player_level + player_level * player_level / 2;
}

// New stock: each reroll on a map costs one more step of (30 + 10 x level).
static int32_t Vendor_RerollPrice(edict_t *ent)
{
	return (level.loot_vendor_rerolls + 1) * (30 + 10 * Vendor_PlayerLevel(ent));
}

static int32_t Vendor_RespecPrice(edict_t *ent)
{
	return 50 * Vendor_PlayerLevel(ent);
}

// Opens of the shop on this map so far (resets when the player is on a different map).
static int32_t &Vendor_OpenCount(edict_t *ent)
{
	client_persistant_t &pers = ent->client->pers;
	if (strcmp(pers.loot_shop_map, level.mapname))
	{
		Q_strlcpy(pers.loot_shop_map, level.mapname, sizeof(pers.loot_shop_map));
		pers.loot_shop_opens = 0;
	}
	return pers.loot_shop_opens;
}

// First open per map is free; each later one costs (opens so far) x (10 + 2 x level).
static int32_t Vendor_OpenPrice(edict_t *ent)
{
	return Vendor_OpenCount(ent) * (10 + 2 * Vendor_PlayerLevel(ent));
}

//==========================================================================
// Upgrades: permanent boosts, the late-game cash sink
//==========================================================================

struct vendor_upgrade_t
{
	const char *label;
	int32_t max_rank;
};

static const vendor_upgrade_t vendor_upgrades[LOOT_UPGRADE_COUNT] = {
    {"Ammo capacity +20%", 5},
    {"Max health +10", 10},
    {"Shield capacity +10%", 5},
    {"Gun damage +3%", 5},
    {"Crit damage +5%", 5},
    {"Reload speed +5%", 5},
    {"Grenade damage +5%", 5},
    {"Second Chance +4%", 5},
};

// Shop pages; 9 cycles stock -> upgrades -> workshop -> missions -> recycler -> stock. The stash
// page is only reached with B (free view); its extra rows are bought from the workshop (item 7).
enum vendor_page_t
{
	VENDOR_PAGE_STOCK,
	VENDOR_PAGE_UPGRADES,
	VENDOR_PAGE_WORKSHOP,
	VENDOR_PAGE_STASH,
	VENDOR_PAGE_MISSIONS, // q2rpg: side missions (g_mission.cpp)
	VENDOR_PAGE_RECYCLER, // q2rpg: three guns of one rarity -> one of the next
	VENDOR_PAGE_COUNT
};

static int32_t Vendor_StashBuyPrice(edict_t *ent);
static int32_t Vendor_StashOpenSlots(edict_t *ent);

// Workshop: raise the active gun to the player's level. Costs 1.5x the gain in
// gun value, so it never runs out and scales with rarity: the endless cash sink.
constexpr float RELEVEL_PRICE_MULT = 1.5f;

static int32_t Vendor_RelevelTarget(edict_t *ent)
{
	return std::min(Vendor_PlayerLevel(ent), Loot_LevelCap() + 5);
}

// (rank + 1)^2 x (100 + 20 x level): cheap first rank, steep last ones.
static int32_t Vendor_UpgradePrice(edict_t *ent, int32_t upgrade)
{
	const int32_t next = ent->client->pers.loot_upgrades[upgrade] + 1;
	return next * next * (100 + 20 * Vendor_PlayerLevel(ent));
}

// 0 when the gun is already at (or above) the target level
static int32_t Vendor_RelevelPrice(edict_t *ent, const loot_weapon_t &gun)
{
	const int32_t target = Vendor_RelevelTarget(ent);
	if (Loot_GunLevel(gun) >= target)
		return 0;
	loot_weapon_t releveled = gun;
	Loot_RelevelGun(releveled, target);
	return std::max(1, (int32_t)((Vendor_GunValue(releveled) - Vendor_GunValue(gun)) * RELEVEL_PRICE_MULT));
}

float Loot_ShieldCapMult(edict_t *ent)
{
	return Skill_ShieldCapMult(ent) * (1.0f + 0.1f * ent->client->pers.loot_upgrades[LOOT_UPGRADE_SHIELD]) * Challenge_BadgeShieldMult(ent);
}

static void Vendor_ApplyUpgrade(edict_t *ent, int32_t upgrade)
{
	client_persistant_t &pers = ent->client->pers;
	const int32_t old_rank = pers.loot_upgrades[upgrade]++;

	if (upgrade == LOOT_UPGRADE_AMMO)
	{
		// max_ammo is base x (1 + 0.2 x old rank); add another 20% of base
		for (auto &max : pers.max_ammo)
			max = (int16_t)(max + std::max(1, (int32_t)(max * 0.2f / (1.0f + 0.2f * old_rank))));
	}
	else if (upgrade == LOOT_UPGRADE_HEALTH)
	{
		pers.max_health += 10;
		ent->max_health += 10;
		ent->health += 10;
	}
	// shield: Loot_ShieldCapMult reads the rank
}

//==========================================================================
// Cash drops
//==========================================================================

static void Vendor_TakeCash(edict_t *self, edict_t *other)
{
	const int32_t amount = (int32_t)(self->count * Challenge_BadgeCashMult(other) * Relic_CashMult(other)); // Payday badge, Fortune relic
	other->client->pers.loot_money += amount;
	level.loot_stats.cash_taken += amount;
	Challenge_OnCash(other, amount);
	gi.sound(other, CHAN_ITEM, gi.soundindex("misc/ar2_pkup.wav"), 1, ATTN_NORM, 0);
	G_FreeEdict(self);
}

TOUCH(loot_cash_touch)(edict_t *self, edict_t *other, const trace_t &tr, bool other_touching_self)->void
{
	if (!other->client || other->health <= 0 || Loot_HiddenFrom(self, other))
		return;
	Vendor_TakeCash(self, other);
}

// Cash magnet: piles fly to a player in sight within CASH_MAGNET_RANGE. A pile still
// lying around after CASH_STALE_TIME (pit, lava, behind a ledge) flies to anyone within
// CASH_RECALL_RANGE, through walls.
constexpr float CASH_MAGNET_RANGE = 300.f;
constexpr float CASH_RECALL_RANGE = 1500.f;
constexpr float CASH_FLY_SPEED = 700.f;
constexpr float CASH_GRAB_RANGE = 80.f; // one tick of flight, so it never overshoots
constexpr gtime_t CASH_STALE_TIME = 8_sec;
constexpr gtime_t CASH_LIFETIME = 120_sec;

THINK(loot_cash_think)(edict_t *self)->void
{
	if (level.time >= self->timestamp + CASH_LIFETIME)
	{
		G_FreeEdict(self);
		return;
	}

	const bool stale = level.time >= self->timestamp + CASH_STALE_TIME;
	edict_t *target = nullptr;
	float best_dist = stale ? CASH_RECALL_RANGE : CASH_MAGNET_RANGE;
	for (auto player : active_players())
	{
		if (player->health <= 0 || Loot_HiddenFrom(self, player))
			continue;
		const float dist = (player->s.origin - self->s.origin).length();
		if (dist >= best_dist)
			continue;
		if (!stale && gi.traceline(self->s.origin, player->s.origin, self, MASK_SOLID).fraction < 1.f)
			continue;
		best_dist = dist;
		target = player;
	}

	if (target && best_dist < CASH_GRAB_RANGE)
	{
		Vendor_TakeCash(self, target);
		return;
	}

	if (target)
	{
		self->movetype = MOVETYPE_NOCLIP; // straight line, out of pits and lava
		self->velocity = (target->s.origin - self->s.origin).normalized() * CASH_FLY_SPEED;
	}
	else if (self->movetype == MOVETYPE_NOCLIP)
	{
		// player moved out of range: drop where it is
		self->movetype = MOVETYPE_TOSS;
		self->velocity = {};
	}

	self->nextthink = level.time + 100_ms;
}

void Vendor_DropCash(edict_t *monster, edict_t *attacker)
{
	if (deathmatch->integer || !attacker || !attacker->client)
		return;
	if (frandom() >= 0.7f)
		return;

	const float base_health = Loot_MonsterBaseHealth(monster);
	const int32_t mlevel = std::max(1, monster->loot_mlevel);
	float amount = (5.f + base_health * 0.15f) * (1.0f + 0.1f * (mlevel - 1)) * frandom(0.75f, 1.25f);
	if (monster->monsterinfo.aiflags & AI_SPAWNED_MASK)
		amount *= LOOT_REINFORCEMENT_PAY_MULT; // called-in reinforcements
	if (Raid_IsBoss(monster))                  // q2rpg: the raid boss pays like an Omega
		amount *= 6.f;
	else if (monster->loot_elite)
		amount *= monster->loot_omega ? 6.f : 3.f;
	if (Loot_IsBossTier(monster))
		amount *= 5.f;
	amount *= NGPlus_CashMult(); // Gold Rush

	// coop: one pile per player, each only visible to its owner
	if (Loot_PerPlayerDrops())
	{
		for (auto player : active_players())
			Vendor_SpawnCashPile(monster, amount, player);
	}
	else
		Vendor_SpawnCashPile(monster, amount, nullptr);
}

// a cash pile tossed from source (monster, chest, raid, arena); owner = coop player it's instanced for
void Vendor_SpawnCashPile(edict_t *monster, float amount, edict_t *owner)
{
	edict_t *cash = G_Spawn();
	cash->classname = "loot_cash";
	cash->count = std::max(1, (int32_t)amount);
	level.loot_stats.cash_dropped += cash->count;
	cash->s.origin = (monster->absmin + monster->absmax) * 0.5f;
	gi.setmodel(cash, "models/items/armor/shard/tris.md2");
	cash->s.effects = EF_ROTATE | EF_COLOR_SHELL;
	cash->s.renderfx = RF_GLOW | RF_SHELL_RED | RF_SHELL_GREEN; // gold
	cash->mins = {-8, -8, -8};
	cash->maxs = {8, 8, 8};
	cash->solid = SOLID_TRIGGER;
	cash->movetype = MOVETYPE_TOSS;
	cash->velocity = {crandom() * 100.f, crandom() * 100.f, 200.f + frandom(100.f)};
	cash->touch = loot_cash_touch;
	cash->think = loot_cash_think;
	cash->timestamp = level.time;
	cash->nextthink = level.time + 500_ms; // let the drop fountain play first
	Loot_InstanceFor(cash, owner);
	gi.linkentity(cash);
}

//==========================================================================
// Vendor entity
//==========================================================================

// Rolled once per map at spawn; saved with the level, so a revisited map keeps its stock.
void Vendor_RollStock()
{
	// q2rpg: roll from the map seed + paid reroll count (the global rng is swapped out and put
	// back), so dying and restarting the map can't reroll the shop for free
	const std::mt19937 saved_rng = mt_rand;
	mt_rand.seed(NGPlus_MapSeed() ^ 0x5eed5eedu ^ ((uint32_t)level.loot_vendor_rerolls * 0x85ebca6bu)); // paid rerolls still get new stock

	const int32_t zone = Loot_ZoneLevel();
	const float luck = 1.0f + Loot_ZoneLuck();

	for (auto &g : level.loot_vendor_guns)
	{
		g = Loot_RollRandom(luck);
		Loot_SetLevel(g, zone);
	}

	level.loot_vendor = nullptr; // world vendor entity retired; field kept for old saves
	level.loot_vendor_shield = {};
	if (Loot_ShieldsAvailable())
		level.loot_vendor_shield = Loot_RollShield(Loot_RollRarity(luck), zone, (uint32_t)mt_rand());
	level.loot_vendor_grenade = Grenade_Roll(Loot_RollRarity(luck), zone, (uint32_t)mt_rand());
	// class mod for the first player's tree (rolled last so the older stock stays the same)
	const int32_t player_tree = g_edicts[1].client ? g_edicts[1].client->pers.loot_tree : LOOT_TREE_NONE;
	level.loot_vendor_classmod = ClassMod_Roll(Loot_RollRarity(luck), zone, (uint32_t)mt_rand(), player_tree);

	mt_rand = saved_rng;
}

//==========================================================================
// Shop screen
//==========================================================================

static void Vendor_SendUpgrades(edict_t *ent)
{
	gclient_t *cl = ent->client;
	const int32_t money = cl->pers.loot_money;
	gui_page_t page;
	for (int32_t i = 0; i < LOOT_UPGRADE_COUNT; i++)
	{
		const int32_t rank = cl->pers.loot_upgrades[i];
		const vendor_upgrade_t &up = vendor_upgrades[i];
		const std::string pips = G_Fmt("#{}/{}", rank, up.max_rank).data();
		if (rank >= up.max_rank)
			page.item(G_Fmt("{}", i + 1).data(), GUI_NO_RARITY, GUI_OFF, up.label, "MAX", pips);
		else
		{
			const int32_t price = Vendor_UpgradePrice(ent, i);
			page.item(G_Fmt("{}", i + 1).data(), GUI_NO_RARITY, Gui_Afford(price, money), up.label, Gui_Money(price), pips);
		}
	}
	Loot_SendLayout(ent, page.finish("UPGRADES", Gui_Money(money), 1, VENDOR_TABS, "1-8|buy|9|next tab|V|close"));
}

static void Vendor_SendWorkshop(edict_t *ent)
{
	gclient_t *cl = ent->client;
	const int32_t money = cl->pers.loot_money;
	gui_page_t page;

	// re-level the active gun
	const loot_weapon_t *gun = Loot_Active(ent);
	if (!gun)
		page.item("1", GUI_NO_RARITY, GUI_OFF, "Level up gun", "", "No gun held");
	else
	{
		const int32_t price = Vendor_RelevelPrice(ent, *gun);
		if (!price)
			page.item("1", gun->rarity, GUI_OFF, G_Fmt("Level up: {}", gun->name).data(), "MAX", G_Fmt("L{}, already at your level", Loot_GunLevel(*gun)).data(), Gui_GunIcon(*gun));
		else
			page.item("1", gun->rarity, Gui_Afford(price, money), G_Fmt("Level up: {}", gun->name).data(), Gui_Money(price),
			          G_Fmt("L{} ^g> L{}", Loot_GunLevel(*gun), Vendor_RelevelTarget(ent)).data(), Gui_GunIcon(*gun));
	}

	// grenade mod for sale (rerolls with the stock)
	const loot_grenade_t &grenade = level.loot_vendor_grenade;
	if (grenade.valid)
	{
		const int32_t price = Vendor_GrenadeValue(grenade);
		page.item("2", grenade.rarity, Gui_Afford(price, money), grenade.name, Gui_Money(price), Grenade_BriefCompare(grenade, cl->pers.loot_grenade), GUI_ICON_GRENADE);
	}
	else
		page.item("2", GUI_NO_RARITY, GUI_OFF, "Grenade mod", "SOLD");

	// class mod for sale (rerolls with the stock)
	const loot_classmod_t &classmod = level.loot_vendor_classmod;
	if (classmod.valid)
	{
		const int32_t price = Vendor_ClassModValue(classmod);
		page.item("3", classmod.rarity, Gui_Afford(price, money), G_Fmt("{} ({})", classmod.name, Skill_TreeName(classmod.tree)).data(), Gui_Money(price),
		          ClassMod_BriefLine(classmod), GUI_ICON_CLASSMOD);
	}
	else
		page.item("3", GUI_NO_RARITY, GUI_OFF, "Class mod", "SOLD");

	// endgame trips: the lines carry their own price
	page.gap();
	auto trip = [&](const char *key, const std::string &text, bool usable, bool affordable)
	{
		page.item(key, GUI_NO_RARITY, !usable ? GUI_OFF : affordable ? GUI_AFFORD
		                                                             : GUI_CANT_AFFORD,
		          text, "");
	};
	bool rift_usable = false;
	const std::string rift_text = Rift_VendorLine(ent, rift_usable);
	trip("4", rift_text, rift_usable, Rift_InRift() || Rift_OpenPrice() <= money);

	bool raid_usable = false; // q2rpg: raid (Lv 60 endgame)
	const std::string raid_text = Raid_VendorLine(ent, raid_usable);
	trip("5", raid_text, raid_usable, Raid_InRaid() || Raid_OpenPrice() <= money);

	bool arena_usable = false; // q2rpg: arena waves
	const std::string arena_text = Arena_VendorLine(ent, arena_usable);
	trip("6", arena_text, arena_usable, Arena_InArena() || Arena_OpenPrice(ent) <= money);

	// q2rpg: 4 more stash slots (Lv 60); the stash itself opens with B
	if (const int32_t stash_price = Vendor_StashBuyPrice(ent))
		page.item("7", GUI_NO_RARITY, Gui_Afford(stash_price, money), "Stash: 4 more slots", Gui_Money(stash_price));

	page.text(G_Fmt("^wGrenades: {}  (hand grenades are your ammo)", cl->pers.inventory[IT_AMMO_GRENADES]).data());
	Loot_SendLayout(ent, page.finish("WORKSHOP", Gui_Money(money), 2, VENDOR_TABS, "1-7|buy|9|next tab|V|close"));
}

static int32_t Vendor_CountGuns(gclient_t *cl);
static bool Vendor_Pay(edict_t *ent, int32_t price);

//==========================================================================
// Stash page
//==========================================================================

static bool Vendor_StashSlotUsed(const loot_stash_slot_t &slot)
{
	return slot.gun.valid || slot.shield.valid || slot.grenade.valid || slot.classmod.valid || slot.relic.valid;
}

// one line: name, level and rarity (the row icon shows the kind)
static std::string Vendor_StashLine(const loot_stash_slot_t &slot)
{
	if (slot.gun.valid)
		return G_Fmt("{}  L{} {}", slot.gun.name, Loot_GunLevel(slot.gun), Loot_RarityName(slot.gun.rarity)).data();
	if (slot.shield.valid)
		return G_Fmt("{}  L{} {} shield", slot.shield.name, slot.shield.level, Loot_RarityName(slot.shield.rarity)).data();
	if (slot.grenade.valid)
		return G_Fmt("{}  L{} {}", slot.grenade.name, slot.grenade.level, Loot_RarityName(slot.grenade.rarity)).data();
	if (slot.classmod.valid)
		return G_Fmt("{}  {} {} class mod", slot.classmod.name, Loot_RarityName(slot.classmod.rarity), Skill_TreeName(slot.classmod.tree)).data();
	if (slot.relic.valid)
		return G_Fmt("{}  {} {} relic", slot.relic.name, Loot_RarityName(slot.relic.rarity), Relic_TypeName(slot.relic)).data();
	return "- empty -";
}

// rarity of whatever the slot holds, for the row color
static int32_t Vendor_StashRarity(const loot_stash_slot_t &slot)
{
	if (slot.gun.valid)
		return slot.gun.rarity;
	if (slot.shield.valid)
		return slot.shield.rarity;
	if (slot.grenade.valid)
		return slot.grenade.rarity;
	if (slot.classmod.valid)
		return slot.classmod.rarity;
	if (slot.relic.valid)
		return slot.relic.rarity;
	return GUI_NO_RARITY;
}

// 4 slots at Lv 1, +4 every 10 levels: 28 at Lv 60, plus bought rows
static int32_t Vendor_StashOpenSlots(edict_t *ent)
{
	const int32_t level = std::max(1, ent->client->pers.loot_level);
	const int32_t from_level = std::min(28, 4 + 4 * (level / 10));
	return std::min(LOOT_STASH_SLOTS, from_level + 4 * ent->client->pers.loot_stash_bought);
}

constexpr int32_t STASH_BUY_LEVEL = LOOT_MAX_LEVEL + LOOT_NGPLUS_LEVEL_CAP_BONUS; // 60

// 0 when no more rows can be bought (under Lv 60 or all bought): $25k, 50k, 100k, 200k
static int32_t Vendor_StashBuyPrice(edict_t *ent)
{
	const gclient_t *cl = ent->client;
	if (cl->pers.loot_level < STASH_BUY_LEVEL || cl->pers.loot_stash_bought >= LOOT_STASH_BUYS)
		return 0;
	return 25000 << cl->pers.loot_stash_bought;
}

// the buy row takes the key after the last slot, so it counts as one more entry
static int32_t Vendor_StashEntries(edict_t *ent)
{
	return Vendor_StashOpenSlots(ent) + (Vendor_StashBuyPrice(ent) ? 1 : 0);
}

static int32_t Vendor_StashPages(edict_t *ent)
{
	return (Vendor_StashEntries(ent) + LOOT_STASH_PAGE_SLOTS - 1) / LOOT_STASH_PAGE_SLOTS;
}

static void Vendor_SendStash(edict_t *ent)
{
	gclient_t *cl = ent->client;
	const int32_t open_slots = Vendor_StashOpenSlots(ent);
	const int32_t pages = Vendor_StashPages(ent);
	const int32_t page_index = std::clamp(cl->loot_stash_page, 0, pages - 1);
	gui_page_t page;
	for (int32_t key = 1; key <= LOOT_STASH_PAGE_SLOTS; key++)
	{
		const int32_t index = page_index * LOOT_STASH_PAGE_SLOTS + key - 1;
		if (index == open_slots && Vendor_StashBuyPrice(ent))
		{
			const int32_t price = Vendor_StashBuyPrice(ent);
			page.item(G_Fmt("{}", key).data(), GUI_NO_RARITY, Gui_Afford(price, cl->pers.loot_money), "Buy 4 more slots", Gui_Money(price));
			break;
		}
		if (index >= open_slots)
			break;
		const loot_stash_slot_t &slot = cl->pers.loot_stash[index];
		if (!Vendor_StashSlotUsed(slot))
			page.item(G_Fmt("{}", key).data(), GUI_NO_RARITY, GUI_OFF, "- empty -", "");
		else
			page.item(G_Fmt("{}", key).data(), Vendor_StashRarity(slot), GUI_AFFORD, Vendor_StashLine(slot), "", {}, Gui_StashIcon(slot));
	}
	page.gap();
	page.text("Empty slot: store the floor item, else the held gun");
	page.text("Full slot: take it out");

	const char *next = page_index + 1 < pages ? "next page" : cl->loot_stash_only ? "page 1"
	                                                                              : "missions";
	const std::string title = G_Fmt("STASH  {}/{}", page_index + 1, pages).data();
	const std::string right = G_Fmt("{} slots", open_slots).data();
	const std::string keys = cl->loot_stash_only ? G_Fmt("1-8|store / take|9|{}|B|close", next).data()
	                                             : G_Fmt("1-8|store / take|9|{}|B|shop|V|close", next).data();
	Loot_SendLayout(ent, page.finish(title, right, -1, "", keys));
}

// Moves a floor loot item into a stash slot and removes it from the world.
static void Vendor_StashFromFloor(edict_t *ent, edict_t *floor, loot_stash_slot_t &slot)
{
	gclient_t *cl = ent->client;
	if (floor->target)
		G_UseTargets(floor, ent); // placed loot fires its targets like a pickup
	slot.gun = floor->loot.valid && !floor->loot_shield.valid && !floor->loot_grenade.valid && !floor->loot_classmod.valid && !floor->loot_relic.valid ? floor->loot : loot_weapon_t{};
	slot.shield = floor->loot_shield;
	slot.grenade = floor->loot_grenade;
	slot.classmod = floor->loot_classmod;
	slot.relic = floor->loot_relic;
	G_FreeEdict(floor);
	cl->loot_touch_ent = nullptr;
	cl->loot_card_sent = nullptr;
}

// q2rpg: co-op trading puts a gift here when the receiver's gun slots are full
bool Vendor_StashAddGun(edict_t *ent, const loot_weapon_t &gun)
{
	const int32_t open_slots = Vendor_StashOpenSlots(ent);
	for (int32_t i = 0; i < open_slots; i++)
	{
		loot_stash_slot_t &slot = ent->client->pers.loot_stash[i];
		if (Vendor_StashSlotUsed(slot))
			continue;
		slot = {};
		slot.gun = gun;
		ent->client->loot_shop_time = 0_ms;
		return true;
	}
	return false;
}

// Store into an empty slot: the floor item you stand on, else the held gun.
static void Vendor_StashStore(edict_t *ent, loot_stash_slot_t &slot)
{
	gclient_t *cl = ent->client;
	edict_t *floor = Loot_TouchTarget(ent);
	if (floor)
		Vendor_StashFromFloor(ent, floor, slot);
	else
	{
		if (!Loot_Active(ent))
			return;
		if (Vendor_CountGuns(cl) <= 1)
		{
			gi.Center_Print(ent, "Can't stash your last gun");
			return;
		}
		slot.gun = Loot_RemoveActiveGun(ent, true);
	}
	gi.sound(ent, CHAN_ITEM, gi.soundindex("misc/am_pkup.wav"), 1, ATTN_NORM, 0);
	gi.Center_Print(ent, "Stashed");
}

// Take out of a full slot. A gun goes to an empty gun slot, or swaps with the held gun.
// Gear replaces what you wear; the old piece drops at your feet like a pickup.
static void Vendor_StashTake(edict_t *ent, loot_stash_slot_t &slot)
{
	gclient_t *cl = ent->client;
	const loot_stash_slot_t taken = slot;
	slot = {};

	if (taken.gun.valid)
	{
		bool has_empty_slot = false;
		for (const auto &g : cl->pers.loot_slots)
			has_empty_slot |= !g.valid;
		if (!has_empty_slot && Loot_Active(ent))
			slot.gun = Loot_RemoveActiveGun(ent, false); // swap: held gun goes in
		Loot_GiveGun(ent, taken.gun);
	}
	else if (taken.shield.valid)
		Loot_GiveShield(ent, taken.shield);
	else if (taken.grenade.valid)
		Grenade_Give(ent, taken.grenade);
	else if (taken.classmod.valid)
		ClassMod_Give(ent, taken.classmod);
	else if (taken.relic.valid)
		Relic_Give(ent, taken.relic);
}

// buys the next stash row, if there is one and the player can pay
static void Vendor_BuyStashRow(edict_t *ent)
{
	const int32_t price = Vendor_StashBuyPrice(ent);
	if (!price || !Vendor_Pay(ent, price))
		return;
	ent->client->pers.loot_stash_bought++;
	gi.sound(ent, CHAN_ITEM, gi.soundindex("misc/secret.wav"), 1, ATTN_NORM, 0);
	gi.Center_Print(ent, G_Fmt("Stash: {} slots", Vendor_StashOpenSlots(ent)).data());
}

static void Vendor_StashUse(edict_t *ent, int32_t n)
{
	const int32_t page = std::clamp(ent->client->loot_stash_page, 0, Vendor_StashPages(ent) - 1);
	const int32_t index = page * LOOT_STASH_PAGE_SLOTS + n - 1;
	if (n < 1 || n > LOOT_STASH_PAGE_SLOTS || index > Vendor_StashOpenSlots(ent) || ent->health <= 0)
		return;
	if (index == Vendor_StashOpenSlots(ent) && Vendor_StashBuyPrice(ent))
	{
		Vendor_BuyStashRow(ent);
		return;
	}
	if (index >= Vendor_StashOpenSlots(ent))
		return;
	loot_stash_slot_t &slot = ent->client->pers.loot_stash[index];
	if (Vendor_StashSlotUsed(slot))
		Vendor_StashTake(ent, slot);
	else
		Vendor_StashStore(ent, slot);
	ent->client->loot_shop_time = 0_ms;
}

// B with no loot underfoot: open the stash for free (never a paid shop view), or close it
static void Vendor_StashView(edict_t *ent)
{
	gclient_t *cl = ent->client;
	if (cl->loot_shop_open && cl->loot_stash_only)
	{
		cl->loot_shop_open = false;
		return;
	}
	if (cl->loot_shop_open && cl->loot_shop_page == VENDOR_PAGE_STASH) // q2rpg: B again goes back to the paid shop
	{
		cl->loot_shop_page = VENDOR_PAGE_STOCK;
		cl->loot_shop_time = 0_ms;
		return;
	}
	if (cl->loot_shop_open) // paid shop already up: show the stash inside it
	{
		cl->loot_shop_page = VENDOR_PAGE_STASH;
		cl->loot_stash_page = 0;
		cl->loot_shop_time = 0_ms;
		return;
	}
	if (ent->health <= 0 || level.intermissiontime)
		return;
	cl->loot_showinv = false;
	cl->loot_showskills = false;
	cl->loot_showchallenges = false;
	cl->loot_shop_open = true;
	cl->loot_stash_only = true;
	cl->loot_shop_page = VENDOR_PAGE_STASH;
	cl->loot_stash_page = 0;
	cl->loot_shop_time = 0_ms; // draw now
}

// "loot_stash" (B): send the floor item you stand on to the first free stash slot, anywhere;
// with nothing underfoot, open / close the stash for free
static void Vendor_StashCommand(edict_t *ent)
{
	gclient_t *cl = ent->client;
	edict_t *floor = Loot_TouchTarget(ent);
	if (!floor)
	{
		Vendor_StashView(ent);
		return;
	}
	if (ent->health <= 0)
		return;
	const int32_t open_slots = Vendor_StashOpenSlots(ent);
	for (int32_t i = 0; i < open_slots; i++)
	{
		loot_stash_slot_t &slot = cl->pers.loot_stash[i];
		if (Vendor_StashSlotUsed(slot))
			continue;
		Vendor_StashFromFloor(ent, floor, slot);
		gi.sound(ent, CHAN_ITEM, gi.soundindex("misc/am_pkup.wav"), 1, ATTN_NORM, 0);
		gi.Center_Print(ent, G_Fmt("Stashed (slot {}/{})", i + 1, open_slots).data());
		cl->loot_shop_time = 0_ms;
		return;
	}
	gi.Center_Print(ent, G_Fmt("Stash full ({} slots)", open_slots).data());
}

//==========================================================================
// Recycler page: pick three spare guns of one rarity (stash or loadout, never the held gun),
// pay a fee and get one gun of the next rarity at your level. Its type matches when all
// three match, else it's the type of one of them. Legendary gives Legendary (Mythic in NG+).
//==========================================================================

constexpr int32_t RECYCLE_MIN_LEVEL = 10;
constexpr int32_t RECYCLE_PAGE_ROWS = 6;      // keys 1-6; 7 pages the list, 8 recycles
constexpr float RECYCLE_FEE_FRACTION = 0.25f; // of the output's shop value
constexpr int32_t RECYCLE_STASH = 100;        // loot_recycle_where: RECYCLE_STASH + stash slot

struct recycle_entry_t
{
	int32_t where;
	const loot_weapon_t *gun;
};

// spare guns, lowest rarity first (stable, so loadout before stash within a rarity)
static std::vector<recycle_entry_t> Recycle_Candidates(edict_t *ent)
{
	gclient_t *cl = ent->client;
	std::vector<recycle_entry_t> list;
	for (int32_t i = 0; i < LOOT_NUM_SLOTS; i++)
		if (cl->pers.loot_slots[i].valid && i != cl->pers.loot_active_slot)
			list.push_back({i, &cl->pers.loot_slots[i]});
	const int32_t open = Vendor_StashOpenSlots(ent);
	for (int32_t i = 0; i < open; i++)
		if (cl->pers.loot_stash[i].gun.valid)
			list.push_back({RECYCLE_STASH + i, &cl->pers.loot_stash[i].gun});
	std::stable_sort(list.begin(), list.end(), [](const recycle_entry_t &a, const recycle_entry_t &b)
	                 { return a.gun->rarity < b.gun->rarity; });
	return list;
}

static loot_weapon_t *Recycle_Gun(edict_t *ent, int32_t where)
{
	gclient_t *cl = ent->client;
	if (where >= 0 && where < LOOT_NUM_SLOTS)
		return (where != cl->pers.loot_active_slot && cl->pers.loot_slots[where].valid) ? &cl->pers.loot_slots[where] : nullptr;
	const int32_t stash = where - RECYCLE_STASH;
	if (stash >= 0 && stash < Vendor_StashOpenSlots(ent) && cl->pers.loot_stash[stash].gun.valid)
		return &cl->pers.loot_stash[stash].gun;
	return nullptr;
}

// drops picks whose gun moved, sold or changed since; returns how many are left
static int32_t Recycle_ValidatePicks(edict_t *ent)
{
	gclient_t *cl = ent->client;
	int32_t kept = 0;
	for (int32_t i = 0; i < std::clamp(cl->loot_recycle_count, 0, 3); i++)
	{
		const loot_weapon_t *gun = Recycle_Gun(ent, cl->loot_recycle_where[i]);
		if (!gun || gun->seed != cl->loot_recycle_seed[i])
			continue;
		cl->loot_recycle_where[kept] = cl->loot_recycle_where[i];
		cl->loot_recycle_seed[kept] = cl->loot_recycle_seed[i];
		kept++;
	}
	cl->loot_recycle_count = kept;
	return kept;
}

static int32_t Recycle_PickIndex(gclient_t *cl, int32_t where)
{
	for (int32_t i = 0; i < cl->loot_recycle_count; i++)
		if (cl->loot_recycle_where[i] == where)
			return i;
	return -1;
}

static loot_rarity_t Recycle_OutRarity(loot_rarity_t in)
{
	if (in >= LOOT_RARITY_MYTHIC)
		return LOOT_RARITY_MYTHIC;
	if (in == LOOT_RARITY_LEGENDARY)
		return game.loot_ngplus > 0 ? LOOT_RARITY_MYTHIC : LOOT_RARITY_LEGENDARY;
	return (loot_rarity_t)(in + 1);
}

static int32_t Recycle_Fee(edict_t *ent, loot_rarity_t out)
{
	return std::max(1, (int32_t)(Vendor_LevelBase(Vendor_RelevelTarget(ent)) * vendor_prices.rarity_value[out] * RECYCLE_FEE_FRACTION));
}

static void Vendor_SendRecycler(edict_t *ent)
{
	gclient_t *cl = ent->client;
	const int32_t money = cl->pers.loot_money;
	gui_page_t page;
	const std::string keys = "1-6|pick|7|more|8|recycle|9|next tab|V|close";

	if (Vendor_PlayerLevel(ent) < RECYCLE_MIN_LEVEL)
	{
		page.text(G_Fmt("^wThe Recycler opens at Lv {}.", RECYCLE_MIN_LEVEL).data());
		page.text("^wThree guns of one rarity in, one of the next out.");
		Loot_SendLayout(ent, page.finish("RECYCLER", Gui_Money(money), 4, VENDOR_TABS, "9|next tab|V|close"));
		return;
	}

	const int32_t picks = Recycle_ValidatePicks(ent);
	const loot_weapon_t *first = picks ? Recycle_Gun(ent, cl->loot_recycle_where[0]) : nullptr;
	const std::vector<recycle_entry_t> list = Recycle_Candidates(ent);
	const int32_t pages = std::max(1, ((int32_t)list.size() + RECYCLE_PAGE_ROWS - 1) / RECYCLE_PAGE_ROWS);
	cl->loot_recycle_page = std::clamp(cl->loot_recycle_page, 0, pages - 1);

	if (list.empty())
		page.text("^wNo spare guns. Stash some, or carry more than one.");
	for (int32_t row = 0; row < RECYCLE_PAGE_ROWS; row++)
	{
		const int32_t index = cl->loot_recycle_page * RECYCLE_PAGE_ROWS + row;
		if (index >= (int32_t)list.size())
			break;
		const recycle_entry_t &e = list[index];
		const bool picked = Recycle_PickIndex(cl, e.where) >= 0;
		const bool other_rarity = first && e.gun->rarity != first->rarity;
		const std::string sub = G_Fmt("L{} {}  {}", Loot_GunLevel(*e.gun), Loot_ArchName(e.gun->archetype), e.where < RECYCLE_STASH ? "loadout" : "stash").data();
		page.item(G_Fmt("{}", row + 1).data(), e.gun->rarity, other_rarity ? GUI_OFF : GUI_AFFORD, e.gun->name, picked ? "PICKED" : "", sub, Gui_GunIcon(*e.gun));
	}

	page.gap();
	if (pages > 1)
		page.item("7", GUI_NO_RARITY, GUI_AFFORD, G_Fmt("More guns  ({}/{})", cl->loot_recycle_page + 1, pages).data(), "");
	if (picks == 3 && first)
	{
		const loot_rarity_t out = Recycle_OutRarity(first->rarity);
		const loot_weapon_t *a = Recycle_Gun(ent, cl->loot_recycle_where[1]), *b = Recycle_Gun(ent, cl->loot_recycle_where[2]);
		const bool same_type = a && b && a->archetype == first->archetype && b->archetype == first->archetype;
		const int32_t fee = Recycle_Fee(ent, out);
		page.item("8", out, Gui_Afford(fee, money), G_Fmt("Recycle into a {} {}", Loot_RarityName(out), same_type ? Loot_ArchName(first->archetype) : "gun").data(), Gui_Money(fee),
		          same_type ? "" : "Mixed types: one of the three at random");
	}
	else
		page.item("8", GUI_NO_RARITY, GUI_OFF, G_Fmt("Pick 3 guns of one rarity  ({}/3)", picks).data(), "");
	page.text("^wPicked guns are used up. The held gun can't be picked.");
	Loot_SendLayout(ent, page.finish("RECYCLER", Gui_Money(money), 4, VENDOR_TABS, keys));
}

static void Vendor_RecycleUse(edict_t *ent, int32_t n)
{
	gclient_t *cl = ent->client;
	if (ent->health <= 0 || Vendor_PlayerLevel(ent) < RECYCLE_MIN_LEVEL)
		return;
	cl->loot_shop_time = 0_ms;
	int32_t picks = Recycle_ValidatePicks(ent);

	if (n >= 1 && n <= RECYCLE_PAGE_ROWS)
	{
		const std::vector<recycle_entry_t> list = Recycle_Candidates(ent);
		const int32_t index = cl->loot_recycle_page * RECYCLE_PAGE_ROWS + n - 1;
		if (index >= (int32_t)list.size())
			return;
		const recycle_entry_t &e = list[index];
		const int32_t at = Recycle_PickIndex(cl, e.where);
		if (at >= 0) // unpick
		{
			for (int32_t i = at; i + 1 < picks; i++)
			{
				cl->loot_recycle_where[i] = cl->loot_recycle_where[i + 1];
				cl->loot_recycle_seed[i] = cl->loot_recycle_seed[i + 1];
			}
			cl->loot_recycle_count = picks - 1;
			return;
		}
		const loot_weapon_t *first = picks ? Recycle_Gun(ent, cl->loot_recycle_where[0]) : nullptr;
		if (first && first->rarity != e.gun->rarity)
		{
			gi.Center_Print(ent, G_Fmt("Picking {} guns: unpick them\nto start a {} set", Loot_RarityName(first->rarity), Loot_RarityName(e.gun->rarity)).data());
			return;
		}
		if (picks >= 3)
		{
			gi.Center_Print(ent, "Three picked: press 8 to recycle,\nor unpick one first");
			return;
		}
		cl->loot_recycle_where[picks] = e.where;
		cl->loot_recycle_seed[picks] = e.gun->seed;
		cl->loot_recycle_count = picks + 1;
		return;
	}

	if (n == 7)
	{
		cl->loot_recycle_page++; // clamped (wraps to page 1) when the page is drawn
		const int32_t pages = std::max(1, ((int32_t)Recycle_Candidates(ent).size() + RECYCLE_PAGE_ROWS - 1) / RECYCLE_PAGE_ROWS);
		if (cl->loot_recycle_page >= pages)
			cl->loot_recycle_page = 0;
		return;
	}

	if (n != 8 || picks < 3)
		return;

	loot_weapon_t *guns[3];
	for (int32_t i = 0; i < 3; i++)
		guns[i] = Recycle_Gun(ent, cl->loot_recycle_where[i]);
	const loot_rarity_t out = Recycle_OutRarity(guns[0]->rarity);
	const bool same_type = guns[1]->archetype == guns[0]->archetype && guns[2]->archetype == guns[0]->archetype;
	const loot_archetype_t arch = same_type ? guns[0]->archetype : guns[irandom(3)]->archetype;
	if (!Vendor_Pay(ent, Recycle_Fee(ent, out)))
		return;

	const loot_weapon_t made = Loot_RollRecycled(arch, out, Vendor_RelevelTarget(ent));

	// use up the three; the new gun takes the first freed loadout slot, else the first stash slot
	int32_t loadout_slot = -1, stash_slot = -1;
	for (int32_t i = 0; i < 3; i++)
	{
		const int32_t where = cl->loot_recycle_where[i];
		if (where < RECYCLE_STASH)
		{
			cl->pers.loot_slots[where] = {};
			if (loadout_slot < 0 || where < loadout_slot)
				loadout_slot = where;
		}
		else
		{
			cl->pers.loot_stash[where - RECYCLE_STASH].gun = {};
			if (stash_slot < 0 || where - RECYCLE_STASH < stash_slot)
				stash_slot = where - RECYCLE_STASH;
		}
	}
	cl->loot_recycle_count = 0;

	if (loadout_slot >= 0)
		cl->pers.loot_slots[loadout_slot] = made;
	else
		cl->pers.loot_stash[stash_slot].gun = made;
	Loot_SyncInventory(ent);

	gi.sound(ent, CHAN_ITEM, gi.soundindex("misc/secret.wav"), 1, ATTN_NORM, 0);
	gi.Center_Print(ent, G_Fmt("Recycled into {}\n({} {}, {})", made.name, Loot_RarityName(made.rarity), Loot_ArchName(made.archetype),
	                           loadout_slot >= 0 ? "in your loadout" : "in your stash")
	                         .data());
}

static void Vendor_SendShop(edict_t *ent)
{
	gclient_t *cl = ent->client;
	if (cl->loot_shop_page == VENDOR_PAGE_RECYCLER)
	{
		Vendor_SendRecycler(ent);
		return;
	}
	if (cl->loot_shop_page == VENDOR_PAGE_UPGRADES)
	{
		Vendor_SendUpgrades(ent);
		return;
	}
	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP)
	{
		Vendor_SendWorkshop(ent);
		return;
	}
	if (cl->loot_shop_page == VENDOR_PAGE_STASH)
	{
		Vendor_SendStash(ent);
		return;
	}
	if (cl->loot_shop_page == VENDOR_PAGE_MISSIONS)
	{
		Mission_SendPage(ent);
		return;
	}
	const int32_t money = cl->pers.loot_money;
	gui_page_t page;

	for (int32_t i = 0; i < 4; i++)
	{
		const loot_weapon_t &g = level.loot_vendor_guns[i];
		if (!g.valid)
		{
			page.item(G_Fmt("{}", i + 1).data(), GUI_NO_RARITY, GUI_OFF, "Gun", "SOLD");
			continue;
		}
		const int32_t price = Vendor_GunValue(g);
		page.item(G_Fmt("{}", i + 1).data(), g.rarity, Gui_Afford(price, money), g.name, Gui_Money(price), Loot_GunBriefCompare(g, Loot_Active(ent)), Gui_GunIcon(g));
	}

	const loot_shield_t &sh = level.loot_vendor_shield;
	if (sh.valid)
	{
		const int32_t price = Vendor_ShieldValue(sh);
		page.item("5", sh.rarity, Gui_Afford(price, money), sh.name, Gui_Money(price), Loot_ShieldBriefCompare(sh, cl->pers.loot_shield), GUI_ICON_SHIELD);
	}
	else if (Loot_ShieldsAvailable())
		page.item("5", GUI_NO_RARITY, GUI_OFF, "Shield", "SOLD");

	page.gap();
	page.item("6", GUI_NO_RARITY, Gui_Afford(Vendor_AmmoPrice(ent), money), "Ammo refill (guns, grenades)", Gui_Money(Vendor_AmmoPrice(ent)));
	if (cl->pers.loot_tree)
		page.item("7", GUI_NO_RARITY, Gui_Afford(Vendor_RespecPrice(ent), money), "Respec skills", Gui_Money(Vendor_RespecPrice(ent)));
	page.item("8", GUI_NO_RARITY, Gui_Afford(Vendor_RerollPrice(ent), money), "Reroll stock", Gui_Money(Vendor_RerollPrice(ent)));
	page.text(G_Fmt("^wX sells floor item / held gun.  Reopen: {}", Gui_Money(Vendor_OpenPrice(ent))).data());

	Loot_SendLayout(ent, page.finish("VENDOR", Gui_Money(money), 0, VENDOR_TABS, "1-8|buy|9|next tab|X|sell|V|close"));
}

// Shop stays up until the vendor command closes it (or death / map end).
bool Vendor_Layout(edict_t *ent)
{
	gclient_t *cl = ent->client;
	if (deathmatch->integer || !cl->loot_shop_open)
		return false;

	if (!cl->loot_shop_open || level.time >= cl->loot_shop_time || cl->loot_shop_time > level.time + 1_sec)
	{
		Vendor_SendShop(ent);
		cl->loot_shop_time = level.time + 500_ms;
	}
	return true;
}

//==========================================================================
// Buying and selling
//==========================================================================

static bool Vendor_Pay(edict_t *ent, int32_t price)
{
	int32_t &money = ent->client->pers.loot_money;
	if (money < price)
	{
		gi.Center_Print(ent, G_Fmt("Need ${}", price).data());
		return false;
	}
	money -= price;
	level.loot_stats.money_spent += price;
	ent->client->loot_shop_time = 0_ms;
	return true;
}

static void Vendor_Buy(edict_t *ent, int32_t n)
{
	gclient_t *cl = ent->client;

	// 9 cycles stock -> upgrades -> workshop -> missions -> recycler -> stock (stash pages only in the B view)
	if (n == 9 && cl->loot_shop_page == VENDOR_PAGE_STASH && cl->loot_stash_page + 1 < Vendor_StashPages(ent))
	{
		cl->loot_stash_page++;
		cl->loot_shop_time = 0_ms;
		return;
	}
	if (n == 9 && cl->loot_stash_only) // free stash view never reaches the shop pages
	{
		cl->loot_stash_page = 0;
		cl->loot_shop_time = 0_ms;
		return;
	}
	if (n == 9)
	{
		cl->loot_stash_page = 0;
		cl->loot_shop_page = (cl->loot_shop_page + 1) % VENDOR_PAGE_COUNT;
		if (cl->loot_shop_page == VENDOR_PAGE_STASH) // q2rpg: stash is B only
			cl->loot_shop_page = (cl->loot_shop_page + 1) % VENDOR_PAGE_COUNT;
		cl->loot_shop_time = 0_ms;
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_STASH)
	{
		Vendor_StashUse(ent, n);
		return;
	}
	if (cl->loot_shop_page == VENDOR_PAGE_MISSIONS)
	{
		Mission_Take(ent, n);
		cl->loot_shop_time = 0_ms;
		return;
	}
	if (cl->loot_shop_page == VENDOR_PAGE_RECYCLER)
	{
		Vendor_RecycleUse(ent, n);
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP && n == 1)
	{
		loot_weapon_t *gun = Loot_Active(ent);
		if (!gun)
			return;
		const int32_t price = Vendor_RelevelPrice(ent, *gun);
		if (!price || !Vendor_Pay(ent, price))
			return;
		Loot_RelevelGun(*gun, Vendor_RelevelTarget(ent));
		gi.sound(ent, CHAN_ITEM, gi.soundindex("misc/secret.wav"), 1, ATTN_NORM, 0);
		gi.Center_Print(ent, G_Fmt("{}\nnow level {}", gun->name, gun->level).data());
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP && n == 2)
	{
		loot_grenade_t &grenade = level.loot_vendor_grenade;
		if (!grenade.valid || !Vendor_Pay(ent, Vendor_GrenadeValue(grenade)))
			return;
		const loot_grenade_t bought = grenade;
		grenade = {};
		Grenade_Give(ent, bought);
		cl->loot_shop_time = 0_ms;
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP && n == 3)
	{
		loot_classmod_t &classmod = level.loot_vendor_classmod;
		if (!classmod.valid || !Vendor_Pay(ent, Vendor_ClassModValue(classmod)))
			return;
		const loot_classmod_t bought = classmod;
		classmod = {};
		ClassMod_Give(ent, bought);
		cl->loot_shop_time = 0_ms;
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP && n == 6)
	{
		if (Arena_InArena())
		{
			Arena_Leave(ent);
			return;
		}
		if (!Arena_CanOpen(ent) || !Vendor_Pay(ent, Arena_OpenPrice(ent)))
			return;
		Arena_Open(ent);
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP && n == 5)
	{
		if (Raid_InRaid())
		{
			Raid_Leave(ent);
			return;
		}
		if (!Raid_CanOpen(ent) || !Vendor_Pay(ent, Raid_OpenPrice()))
			return;
		Raid_Open(ent);
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP && n == 4)
	{
		if (Rift_InRift())
		{
			Rift_Leave(ent);
			return;
		}
		if (!Rift_CanOpen(ent) || !Vendor_Pay(ent, Rift_OpenPrice()))
			return;
		Rift_Open(ent);
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP && n == 7 && Vendor_StashBuyPrice(ent))
	{
		Vendor_BuyStashRow(ent);
		return;
	}

	if (cl->loot_shop_page == VENDOR_PAGE_WORKSHOP)
		return;

	if (cl->loot_shop_page == VENDOR_PAGE_UPGRADES)
	{
		const int32_t upgrade = n - 1;
		if (upgrade < 0 || upgrade >= LOOT_UPGRADE_COUNT || cl->pers.loot_upgrades[upgrade] >= vendor_upgrades[upgrade].max_rank)
			return;
		if (!Vendor_Pay(ent, Vendor_UpgradePrice(ent, upgrade)))
			return;
		Vendor_ApplyUpgrade(ent, upgrade);
		gi.sound(ent, CHAN_ITEM, gi.soundindex("misc/secret.wav"), 1, ATTN_NORM, 0);
		gi.Center_Print(ent, G_Fmt("{} rank {}", vendor_upgrades[upgrade].label, cl->pers.loot_upgrades[upgrade]).data());
		cl->loot_shop_time = 0_ms;
		return;
	}

	if (n >= 1 && n <= 4)
	{
		loot_weapon_t &g = level.loot_vendor_guns[n - 1];
		if (!g.valid || !Vendor_Pay(ent, Vendor_GunValue(g)))
			return;
		const loot_weapon_t bought = g;
		g = {};
		Loot_GiveGun(ent, bought);
		return;
	}

	if (n == 5)
	{
		loot_shield_t &sh = level.loot_vendor_shield;
		if (!sh.valid || !Vendor_Pay(ent, Vendor_ShieldValue(sh)))
			return;
		const loot_shield_t bought = sh;
		sh = {};
		Loot_GiveShield(ent, bought);
		return;
	}

	if (n == 6)
	{
		if (!Vendor_Pay(ent, Vendor_AmmoPrice(ent)))
			return;
		for (const auto &g : cl->pers.loot_slots)
		{
			if (!g.valid)
				continue;
			gitem_t *weapon = GetItemByIndex(g.base);
			if (weapon->ammo)
				Add_Ammo(ent, GetItemByIndex(weapon->ammo), 9999);
		}
		Add_Ammo(ent, GetItemByIndex(IT_AMMO_GRENADES), 9999); // grenade mods throw these
		gi.sound(ent, CHAN_ITEM, gi.soundindex("misc/am_pkup.wav"), 1, ATTN_NORM, 0);
		gi.Center_Print(ent, "Ammo refilled");
		return;
	}

	if (n == 8)
	{
		const int32_t price = Vendor_RerollPrice(ent);
		if (!Vendor_Pay(ent, price))
			return;
		level.loot_vendor_rerolls++;
		Vendor_RollStock();
		gi.Center_Print(ent, "New stock");
		return;
	}

	if (n == 7 && cl->pers.loot_tree)
	{
		if (!Vendor_Pay(ent, Vendor_RespecPrice(ent)))
			return;
		Skill_Respec(ent);
		return;
	}
}

static int32_t Vendor_CountGuns(gclient_t *cl)
{
	int32_t n = 0;
	for (const auto &g : cl->pers.loot_slots)
		if (g.valid)
			n++;
	return n;
}

// Sells the gun/shield you stand on, else your equipped gun. Press twice to confirm.
static void Vendor_Sell(edict_t *ent)
{
	gclient_t *cl = ent->client;
	if (ent->health <= 0)
		return;

	edict_t *floor = Loot_TouchTarget(ent);
	int32_t id;
	int32_t price;
	const char *name;

	if (floor)
	{
		id = (int32_t)(floor - g_edicts);
		if (floor->loot_shield.valid)
		{
			price = Vendor_SellPrice(Vendor_ShieldValue(floor->loot_shield));
			name = floor->loot_shield.name;
		}
		else if (floor->loot_grenade.valid)
		{
			price = Vendor_SellPrice(Vendor_GrenadeValue(floor->loot_grenade));
			name = floor->loot_grenade.name;
		}
		else if (floor->loot_classmod.valid)
		{
			price = Vendor_SellPrice(Vendor_ClassModValue(floor->loot_classmod));
			name = floor->loot_classmod.name;
		}
		else if (floor->loot_relic.valid)
		{
			price = Vendor_SellPrice(Vendor_RelicValue(floor->loot_relic));
			name = floor->loot_relic.name;
		}
		else
		{
			price = Vendor_SellPrice(Vendor_GunValue(floor->loot));
			name = floor->loot.name;
		}
	}
	else
	{
		// q2rpg: the floor item asked about moved out of reach: never fall through to the held gun
		if (cl->loot_sell_confirm_id > 0 && level.time <= cl->loot_sell_confirm_time)
		{
			cl->loot_sell_confirm_id = 0;
			cl->loot_sell_confirm_time = 0_ms;
			gi.Center_Print(ent, "Out of reach: nothing sold");
			return;
		}

		const int32_t slot = cl->pers.loot_active_slot;
		if (slot < 0 || slot >= LOOT_NUM_SLOTS || !Loot_Active(ent))
			return;
		if (Vendor_CountGuns(cl) <= 1)
		{
			gi.Center_Print(ent, "Can't sell your last gun");
			return;
		}
		id = -(slot + 1);
		price = Vendor_SellPrice(Vendor_GunValue(cl->pers.loot_slots[slot]));
		name = cl->pers.loot_slots[slot].name;
	}

	// first press asks, second press within 2s sells
	if (cl->loot_sell_confirm_id != id || level.time > cl->loot_sell_confirm_time || cl->loot_sell_confirm_time > level.time + 3_sec)
	{
		cl->loot_sell_confirm_id = id;
		cl->loot_sell_confirm_time = level.time + 2_sec;
		gi.Center_Print(ent, G_Fmt("Sell {} for ${}?\nPress ^kX again", name, price).data());
		return;
	}

	cl->loot_sell_confirm_id = 0;
	cl->loot_sell_confirm_time = 0_ms;
	cl->pers.loot_money += price;
	level.loot_stats.money_sold += price;
	cl->loot_shop_time = 0_ms;

	if (floor)
	{
		if (floor->target)
			G_UseTargets(floor, ent); // q2rpg: placed loot fires its targets (objectives, secrets) like a pickup
		G_FreeEdict(floor);
		cl->loot_touch_ent = nullptr;
		cl->loot_card_sent = nullptr;
	}
	else
		Loot_RemoveActiveGun(ent, true); // the confirm id is the held slot, so this is the gun priced above

	gi.sound(ent, CHAN_ITEM, gi.soundindex("misc/ar2_pkup.wav"), 1, ATTN_NORM, 0);
	gi.Center_Print(ent, G_Fmt("Sold for ${}", price).data());
}

static bool Vendor_Pay(edict_t *ent, int32_t price);

// "vendor": toggle the shop anywhere.
static void Vendor_Toggle(edict_t *ent)
{
	gclient_t *cl = ent->client;
	if (cl->loot_shop_open && cl->loot_stash_only)
		cl->loot_shop_open = false; // V from the free stash view opens the real shop (paid as usual)
	if (cl->loot_shop_open)
	{
		// q2rpg: shop hidden under challenges: bring it back instead of closing
		if (cl->loot_showchallenges)
		{
			cl->loot_showchallenges = false;
			cl->loot_shop_time = 0_ms;
			return;
		}
		cl->loot_shop_open = false;
		return;
	}
	if (ent->health <= 0 || level.intermissiontime)
		return;
	if (level.loot_novendor)
	{
		gi.Center_Print(ent, "No vendor on this map");
		return;
	}

	const int32_t price = Vendor_OpenPrice(ent);
	if (price > 0 && !Vendor_Pay(ent, price))
		return;

	Vendor_OpenCount(ent)++;
	cl->loot_showinv = false;
	cl->loot_showskills = false;
	cl->loot_showchallenges = false;
	cl->loot_shop_open = true;
	cl->loot_stash_only = false;
	cl->loot_shop_page = 0;
	cl->loot_shop_time = 0_ms; // draw now
	if (price > 0)
		gi.Center_Print(ent, G_Fmt("Vendor opened for ${}", price).data());
}

bool Vendor_ClientCommand(edict_t *ent, const char *cmd)
{
	gclient_t *cl = ent->client;

	if (!Q_strcasecmp(cmd, "vendor"))
	{
		Vendor_Toggle(ent);
		return true;
	}

	if (!Q_strcasecmp(cmd, "slot") && cl->loot_shop_open && !cl->loot_showinv && !cl->loot_showskills && !cl->loot_showchallenges)
	{
		Vendor_Buy(ent, atoi(gi.argv(1)));
		return true;
	}
	if (!Q_strcasecmp(cmd, "loot_stash"))
	{
		Vendor_StashCommand(ent);
		return true;
	}
	if (!Q_strcasecmp(cmd, "loot_sell"))
	{
		Vendor_Sell(ent);
		return true;
	}
	if (!Q_strcasecmp(cmd, "loot_money"))
	{
		// dev: loot_money <amount>
		if (Loot_CheatCheck(ent)) // q2rpg: developer 1 plus cheats
			cl->pers.loot_money = std::max(0, cl->pers.loot_money + atoi(gi.argv(1)));
		return true;
	}

	return false;
}

//==========================================================================
// Ammo magnet
//==========================================================================

// q2rpg: ammo the player has room for comes to them, like cash: in sight and within AMMO_MAGNET_RANGE
// (cash's range and speed), dropped or placed in the map, it flies over and is taken (Touch_Item, so a
// mapper's targets on pickup still fire). Unlike cash there's no recall from afar after a while. In
// instanced co-op a map box is shared by everyone: it doesn't fly (it would slide away from the other
// players) and is taken from AMMO_GRAB_RANGE instead.
// The scan runs from each player a few times a second: the cost follows the players, not the items.
constexpr float AMMO_MAGNET_RANGE = 300.f;                  // as cash (CASH_MAGNET_RANGE)
constexpr float AMMO_GRAB_RANGE = 96.f;                     // shared co-op ammo is taken this close
constexpr float AMMO_TAKE_RANGE = 80.f;                     // flying ammo is taken this close (one think of flight, as cash)
constexpr float AMMO_FLY_SPEED = 700.f;                     // as cash (CASH_FLY_SPEED)
constexpr float AMMO_LOSE_RANGE = AMMO_MAGNET_RANGE * 1.5f; // flying ammo drops if the player gets this far
constexpr gtime_t AMMO_SCAN_INTERVAL = 100_ms;
// flying ammo steers this often: a noclip entity doesn't move on a frame it thinks (SV_Physics_Noclip), so
// thinking every frame would hold it in place
constexpr gtime_t AMMO_FLY_THINK = 100_ms;

// room for more of it (the stock pickup refuses ammo you're full of; it would sit at your feet)
static bool Ammo_HasRoom(const edict_t *item, const edict_t *player)
{
	const gitem_t *it = item->item;
	if (!it || !(it->flags & IF_AMMO) || it->tag < AMMO_BULLETS || it->tag >= AMMO_MAX)
		return false;
	const gclient_t *cl = player->client;
	return cl->pers.inventory[it->id] < cl->pers.max_ammo[it->tag];
}

static bool Ammo_Magnetic(const edict_t *item, const edict_t *player)
{
	if (!item->inuse || !item->item || item->solid != SOLID_TRIGGER || (item->svflags & SVF_NOCLIENT))
		return false;
	if (item->touch != Touch_Item) // a monster's drop becomes touchable after a second (drop_make_touchable)
		return false;
	if (item->spawnflags.has(SPAWNFLAG_ITEM_DROPPED_PLAYER)) // a player threw it away
		return false;
	if (Loot_IsLootItem(item) || Loot_HiddenFrom(item, player))
		return false;
	if (coop->integer && P_UseCoopInstancedItems() && item->item_picked_up_by[player->s.number - 1])
		return false; // this player already has their share
	return Ammo_HasRoom(item, player);
}

// everything flies but, in instanced co-op, ammo shared by everyone (it stays put for the others)
static bool Ammo_CanFly(const edict_t *item)
{
	if (coop->integer && P_UseCoopInstancedItems() && !(item->svflags & SVF_INSTANCED))
		return false;
	return true;
}

static bool Ammo_InSight(const edict_t *item, const edict_t *player)
{
	const vec3_t eye = player->s.origin + vec3_t{0, 0, (float)player->viewheight};
	return gi.traceline(OT2_Middle(item), eye, item, MASK_SOLID).fraction >= 1.f;
}

static void Ammo_StopFlying(edict_t *self)
{
	self->enemy = nullptr;
	self->think = nullptr;
	self->nextthink = 0_ms;
	self->velocity = {};
	self->movetype = MOVETYPE_TOSS;
	OT2_MakeRigidDrop(self, false, true); // q2rpg: OpenTech2: a body again, where it is
	gi.linkentity(self);
}

THINK(ammo_fly_think)(edict_t *self)->void
{
	edict_t *player = self->enemy;
	if (!player || !player->inuse || !player->client || player->health <= 0 || !Ammo_Magnetic(self, player))
	{
		Ammo_StopFlying(self);
		return;
	}

	const vec3_t to = (player->s.origin - self->s.origin);
	const float dist = to.length();
	if (dist > AMMO_LOSE_RANGE)
	{
		Ammo_StopFlying(self);
		return;
	}

	if (dist < AMMO_TAKE_RANGE)
	{
		Touch_Item(self, player, null_trace, true); // may free self
		if (self->inuse && self->think == ammo_fly_think)
			Ammo_StopFlying(self); // not taken (instanced co-op keeps it): drop it here
		return;
	}

	self->velocity = to.normalized() * AMMO_FLY_SPEED;
	self->nextthink = level.time + AMMO_FLY_THINK;
}

void Vendor_AmmoMagnet(edict_t *player)
{
	if (deathmatch->integer || !player->client || player->health <= 0 || player->client->resp.spectator)
		return;

	static gtime_t next_scan[MAX_CLIENTS];
	gtime_t &next = next_scan[(player->s.number - 1) % MAX_CLIENTS];
	if (next > level.time + 1_sec) // left over from a previous map
		next = 0_ms;
	if (level.time < next)
		return;
	next = level.time + AMMO_SCAN_INTERVAL;

	for (edict_t *item = nullptr; (item = findradius(item, player->s.origin, AMMO_MAGNET_RANGE)) != nullptr;)
	{
		if (item->think == ammo_fly_think || !Ammo_Magnetic(item, player) || !Ammo_InSight(item, player))
			continue;

		if (Ammo_CanFly(item))
		{
			OT2_RemoveBody(item);             // q2rpg: OpenTech2: out of the physics world while it flies
			item->movetype = MOVETYPE_NOCLIP; // straight line, out of pits and over ledges
			item->avelocity = {};
			item->enemy = player;
			item->think = ammo_fly_think;
			item->nextthink = level.time + FRAME_TIME_MS;
			continue;
		}

		if ((OT2_Middle(item) - player->s.origin).length() <= AMMO_GRAB_RANGE)
			Touch_Item(item, player, null_trace, false); // may free item; findradius only reads the next slot on
	}
}
