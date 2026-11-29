// q2rpg: the mod's keys screen. Opens by itself the first time anyone plays the mod (before
// the first fight), and any time after with the "keys" console command. Key badges show the
// player's own bound key (cg_gui.cpp resolves the default letter). Pauses single player.
// Closes on E, "keys", or any other mod key (which then does its own job).

#include "../g_local.h"
#include "g_gui.h"

namespace
{
cvar_t *keys_seen_cvar; // g_loot_keys_seen, archived: 1 once the screen has opened by itself

struct key_row_t
{
	const char *key; // default letter; the HUD draws the player's bound key instead
	const char *name;
	const char *desc;
};

// keep in step with default_binds in cg_binds.cpp and the Controls table in README.md
constexpr key_row_t key_rows[] = {
    {"E", "Take", "pick up / swap loot"},
    {"G", "Drop", "drop your gun"},
    {"R", "Reload", "reload your gun"},
    {"Q", "Grenade", "throw a grenade"},
    {"Z", "Melee", "hit up close"},
    {"F", "Action skill", "your class power"},
    {"I", "Loadout", "guns and gear"},
    {"K", "Skills", "spend skill points"},
    {"V", "Vendor", "shop and missions"},
    {"B", "Stash", "store loot underfoot"},
    {"X", "Sell", "sell your gun"},
    {"L", "Loot filter", "hide weak drops"},
    {"J", "Challenges", "goals and looks"},
    {"M", "Map", "minimap on / off"},
    {"H", "Give", "gun to a teammate"},
};

void Keys_SendScreen(edict_t *ent)
{
	gui_page_t page;
	for (const key_row_t &row : key_rows)
		page.skill(row.key, GUI_SKILL_OPEN, row.name, "", row.desc);
	Loot_SendLayout(ent, page.finish("Q2ARPG KEYS", "type keys to see again", -1, "", "E|got it"));
}
} // namespace

void Keys_Init()
{
	keys_seen_cvar = gi.cvar("g_loot_keys_seen", "0", CVAR_ARCHIVE);
}

// true if the keys screen owns the layout this frame
bool Keys_Layout(edict_t *ent)
{
	gclient_t *cl = ent->client;

	// first time the mod is played: open for everyone in the game, once
	if (keys_seen_cvar && !keys_seen_cvar->integer && level.time >= 1_sec)
	{
		for (auto player : active_players())
			if (player->health > 0)
			{
				player->client->loot_showkeys = true;
				player->client->loot_keys_time = 0_ms;
			}
		gi.cvar_set("g_loot_keys_seen", "1");
	}

	if (!cl->loot_showkeys)
		return false;
	if (level.time >= cl->loot_keys_time || cl->loot_keys_time > level.time + 1_sec)
	{
		Keys_SendScreen(ent);
		cl->loot_keys_time = level.time + 500_ms;
	}
	return true;
}

bool Keys_ClientCommand(edict_t *ent, const char *cmd)
{
	gclient_t *cl = ent->client;
	if (!Q_strcasecmp(cmd, "keys"))
	{
		cl->loot_showkeys = !cl->loot_showkeys;
		cl->loot_keys_time = 0_ms;
		if (cl->loot_showkeys)
		{
			cl->loot_showinv = false;
			cl->loot_showskills = false;
			cl->loot_showchallenges = false;
		}
		return true;
	}
	if (!cl->loot_showkeys)
		return false;

	// any key closes it; E only closes, the rest go on to do their job
	cl->loot_showkeys = false;
	return !Q_strcasecmp(cmd, "loot_take");
}
