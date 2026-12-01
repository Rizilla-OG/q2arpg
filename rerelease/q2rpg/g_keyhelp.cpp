// q2rpg: the mod's keys screen. Opens by itself at the start of every new campaign (before
// the first fight; not on save loads or NG+), and any time with the "keys" console command.
// Key badges show the player's own bound key (cg_gui.cpp resolves the default letter).
// Pauses single player. Rebinding is console only on Kex (the engine doesn't pass raw keys to
// the mod); OpenTech2 has a key binding tab for the mod (menus/keys_game.menu). Closes on E, "keys", or any other mod key (which then does its own job).

#include "../g_local.h"
#include "g_gui.h"
#include "g_optech2.h"

namespace
{
struct key_row_t
{
	const char *key; // default letter; the HUD draws the player's bound key instead
	const char *name;
	const char *desc;
	const char *command; // for "bind <key> <command>" in the console
};

// keep in step with default_binds in cg_binds.cpp, the Controls table in README.md and
// mod/q2rpg/menus/keys_game.menu (OpenTech2's key binding tab: same rows, order and names)
constexpr key_row_t key_rows[] = {
    {"E", "Take", "pick up / swap loot", "loot_take"},
    {"G", "Drop", "drop your gun", "loot_drop"},
    {"R", "Reload", "reload your gun", "reload"},
    {"Q", "Grenade", "throw a grenade", "grenade"},
    {"Z", "Melee", "hit up close", "loot_melee"},
    {"F", "Action skill", "your class power", "action"},
    {"I", "Loadout", "guns and gear", "loot_inv"},
    {"K", "Skills", "spend skill points", "skills"},
    {"V", "Vendor", "shop and missions", "vendor"},
    {"B", "Stash", "store loot underfoot", "loot_stash"},
    {"X", "Sell", "sell your gun", "loot_sell"},
    {"L", "Loot filter", "hide weak drops", "loot_filter"},
    {"J", "Challenges", "goals and looks", "challenges"},
    {"M", "Map", "minimap on / off", "loot_map"},
    {"H", "Give", "gun to a teammate", "loot_give"},
};

void Keys_SendScreen(edict_t *ent)
{
	gui_page_t page;
	page.width = GUI_W_WIDE; // room for the command column
	for (const key_row_t &row : key_rows)
		page.skill(row.key, GUI_SKILL_OPEN, row.name, row.command, row.desc);
	page.text(OT2_RebindHint() ? OT2_RebindHint() : "^wRebind: in the console type: bind <key> <command>"); // no ~ glyph in the font
	Loot_SendLayout(ent, page.finish("Q2ARPG KEYS", "type keys to see again", -1, "", "E|got it"));
}
} // namespace

// true if the keys screen owns the layout this frame
bool Keys_Layout(edict_t *ent)
{
	gclient_t *cl = ent->client;

	// new campaign: open for everyone in the game, once (game.loot_keys_shown is saved)
	if (!game.loot_keys_shown && level.time >= 1_sec)
	{
		for (auto player : active_players())
			if (player->health > 0)
			{
				player->client->loot_showkeys = true;
				player->client->loot_keys_time = 0_ms;
			}
		game.loot_keys_shown = true;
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
