// q2rpg: character looks. Page 3 of the challenges screen (J) picks a stock player skin and
// an aura (a pulsing color shell or a trail). Both are free; better ones unlock with player
// level, challenge tiers, NG+ cycles or a raid clear. Choices are saved with the character.
// Skin 0 / aura 0 = your own userinfo skin, no aura.

#include "../g_local.h"
#include "g_gui.h"

enum looks_unlock_t : uint8_t
{
	LOOKS_FREE,
	LOOKS_LEVEL,  // player level >= value
	LOOKS_TIERS,  // challenge tiers completed (all challenges added up) >= value
	LOOKS_NGPLUS, // NG+ cycles completed >= value
	LOOKS_RAID,   // raid boss beaten at least once
};

struct looks_skin_t
{
	const char *path; // model/skin
	looks_unlock_t unlock;
	int32_t value;
};

// index 0 is "your own skin" and is not in this table
static const looks_skin_t looks_skins[] = {
    {"male/grunt", LOOKS_FREE, 0},
    {"male/major", LOOKS_FREE, 0},
    {"male/scout", LOOKS_FREE, 0},
    {"male/recon", LOOKS_FREE, 0},
    {"male/sniper", LOOKS_FREE, 0},
    {"female/athena", LOOKS_FREE, 0},
    {"female/brianna", LOOKS_FREE, 0},
    {"female/cobalt", LOOKS_FREE, 0},
    {"female/ensign", LOOKS_FREE, 0},
    {"male/pointman", LOOKS_LEVEL, 10},
    {"female/jezebel", LOOKS_LEVEL, 10},
    {"male/cipher", LOOKS_LEVEL, 15},
    {"female/jungle", LOOKS_LEVEL, 15},
    {"male/claymore", LOOKS_LEVEL, 20},
    {"female/lotus", LOOKS_LEVEL, 20},
    {"cyborg/oni911", LOOKS_LEVEL, 20},
    {"male/flak", LOOKS_LEVEL, 25},
    {"female/stiletto", LOOKS_LEVEL, 25},
    {"male/howitzer", LOOKS_LEVEL, 30},
    {"female/venus", LOOKS_LEVEL, 30},
    {"male/nightops", LOOKS_LEVEL, 35},
    {"male/viper", LOOKS_LEVEL, 40},
    {"male/psycho", LOOKS_TIERS, 10},
    {"female/voodoo", LOOKS_TIERS, 15},
    {"male/rampage", LOOKS_TIERS, 20},
    {"cyborg/ps9000", LOOKS_TIERS, 25},
    {"male/razor", LOOKS_TIERS, 30},
    {"male/deaddude", LOOKS_NGPLUS, 1},
    {"cyborg/tyr574", LOOKS_RAID, 0},
};
constexpr int32_t LOOKS_SKIN_COUNT = (int32_t)q_countof(looks_skins) + 1; // + own skin

struct looks_aura_t
{
	const char *name;
	renderfx_t shell; // pulsing color shell (0 = none)
	effects_t trail;  // steady trail effect (0 = none)
	looks_unlock_t unlock;
	int32_t value;
};

// index 0 is "none"
static const looks_aura_t looks_auras[] = {
    {"Ember", RF_SHELL_RED, EF_NONE, LOOKS_TIERS, 5},
    {"Frost", RF_SHELL_BLUE | RF_SHELL_GREEN, EF_NONE, LOOKS_TIERS, 15},
    {"Venom", RF_SHELL_GREEN, EF_NONE, LOOKS_TIERS, 25},
    {"Storm", RF_SHELL_BLUE, EF_NONE, LOOKS_LEVEL, 30},
    {"Gilded", RF_SHELL_RED | RF_SHELL_GREEN, EF_NONE, LOOKS_NGPLUS, 1},
    {"Comet", RF_NONE, EF_TAGTRAIL, LOOKS_LEVEL, 50},
    {"Void", RF_NONE, EF_TRACKERTRAIL, LOOKS_NGPLUS, 2},
    {"Kingslayer", RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE, EF_NONE, LOOKS_RAID, 0},
};
constexpr int32_t LOOKS_AURA_COUNT = (int32_t)q_countof(looks_auras) + 1; // + none

static int32_t Looks_TiersDone(const client_persistant_t &pers)
{
	int32_t total = 0;
	for (int32_t tier : pers.loot_challenge_tier)
		total += tier;
	return total;
}

static bool Looks_Unlocked(const edict_t *ent, looks_unlock_t unlock, int32_t value)
{
	const client_persistant_t &pers = ent->client->pers;
	switch (unlock)
	{
		case LOOKS_LEVEL:
			return pers.loot_level >= value;
		case LOOKS_TIERS:
			return Looks_TiersDone(pers) >= value;
		case LOOKS_NGPLUS:
			return game.loot_ngplus >= value;
		case LOOKS_RAID:
			return game.loot_raid_cleared_cycle > 0;
		default:
			return true;
	}
}

static std::string Looks_UnlockText(looks_unlock_t unlock, int32_t value)
{
	switch (unlock)
	{
		case LOOKS_LEVEL:
			return G_Fmt("reach Lv {}", value).data();
		case LOOKS_TIERS:
			return G_Fmt("{} challenge tiers", value).data();
		case LOOKS_NGPLUS:
			return value > 1 ? G_Fmt("finish NG+ {}", value - 1).data() : "start NG+";
		case LOOKS_RAID:
			return "beat the raid boss";
		default:
			return "";
	}
}

static bool Looks_SkinUnlocked(const edict_t *ent, int32_t index)
{
	return index <= 0 || (index < LOOKS_SKIN_COUNT && Looks_Unlocked(ent, looks_skins[index - 1].unlock, looks_skins[index - 1].value));
}

static bool Looks_AuraUnlocked(const edict_t *ent, int32_t index)
{
	return index <= 0 || (index < LOOKS_AURA_COUNT && Looks_Unlocked(ent, looks_auras[index - 1].unlock, looks_auras[index - 1].value));
}

static void Looks_RefreshSkin(edict_t *ent)
{
	ClientUserinfoChanged(ent, ent->client->pers.userinfo);
}

// ClientUserinfoChanged: swap the userinfo skin for the chosen one (SP / coop only)
void Looks_OverrideSkin(edict_t *ent, char *skin, size_t skin_size)
{
	if (deathmatch->integer || !ent->client)
		return;
	const int32_t index = ent->client->pers.loot_look_skin;
	if (index <= 0 || index >= LOOKS_SKIN_COUNT || !Looks_SkinUnlocked(ent, index))
		return;
	Q_strlcpy(skin, looks_skins[index - 1].path, skin_size);
}

// frees an aura copy whose player no longer points at it (map change, save load, disconnect)
THINK(Looks_AuraGhostThink)(edict_t *self)->void
{
	if (!self->owner || !self->owner->inuse || !self->owner->client || self->owner->client->loot_aura_ghost != self)
	{
		G_FreeEdict(self);
		return;
	}
	self->nextthink = level.time + 1_sec;
}

// G_SetClientEffects: the aura. Shells pulse (0.8 s of every 2 s) and stay off while a
// powerup or cheat shell is already showing.
void Looks_ApplyAura(edict_t *ent)
{
	if (deathmatch->integer || !ent->client)
		return;
	// a map load or save load builds the skin configstring before pers is back; resend once
	if (!ent->client->loot_looks_synced)
	{
		ent->client->loot_looks_synced = true;
		if (ent->client->pers.loot_look_skin > 0)
			Looks_RefreshSkin(ent);
	}
	gclient_t *cl = ent->client;
	edict_t *ghost = cl->loot_aura_ghost;
	if (ghost && (!ghost->inuse || ghost->owner != ent || !ghost->classname || strcmp(ghost->classname, "loot_aura_ghost")))
		ghost = cl->loot_aura_ghost = nullptr;

	const int32_t index = cl->pers.loot_look_aura;
	const bool wants_aura = ent->health > 0 && !level.intermissiontime && ent->s.modelindex == MODELINDEX_PLAYER && index > 0 && index < LOOKS_AURA_COUNT && Looks_AuraUnlocked(ent, index);
	if (!wants_aura)
	{
		if (ghost)
			G_FreeEdict(ghost);
		cl->loot_aura_ghost = nullptr;
		return;
	}

	// the aura is drawn on a copy of the player's body that is hidden from the player:
	// a shell on the player itself would also cover their first-person gun
	if (!ghost)
	{
		// a respawn or save load drops the pointer but not the old copy: free it now, not on its think
		for (uint32_t i = game.maxclients + 1; i < globals.num_edicts; i++)
		{
			edict_t *stale = &g_edicts[i];
			if (stale->inuse && stale->owner == ent && stale->classname && !strcmp(stale->classname, "loot_aura_ghost"))
				G_FreeEdict(stale);
		}
		ghost = G_Spawn();
		ghost->classname = "loot_aura_ghost";
		ghost->owner = ent;
		ghost->solid = SOLID_NOT;
		ghost->movetype = MOVETYPE_NONE;
		ghost->think = Looks_AuraGhostThink;
		ghost->svflags |= SVF_INSTANCED;
		for (uint32_t i = 0; i < game.maxclients; i++)
			ghost->item_picked_up_by[i] = (g_edicts + 1 + i) == ent; // true = hidden from that player
		cl->loot_aura_ghost = ghost;
	}

	const looks_aura_t &aura = looks_auras[index - 1];
	const bool other_shell = (ent->s.effects & EF_COLOR_SHELL) || (ent->s.renderfx & (RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE));
	const bool pulse_on = (level.time.milliseconds() % 2000) < 800;
	const bool shell_on = aura.shell && !other_shell && pulse_on;

	ghost->s.origin = ent->s.origin;
	ghost->s.old_origin = ent->s.old_origin;
	ghost->s.angles = ent->s.angles;
	ghost->s.frame = ent->s.frame;
	ghost->s.skinnum = ent->s.skinnum & 0xFF; // client number picks the skin
	ghost->s.modelindex = (shell_on || aura.trail) ? MODELINDEX_PLAYER : 0;
	ghost->s.effects = aura.trail | (shell_on ? EF_COLOR_SHELL : EF_NONE);
	ghost->s.renderfx = shell_on ? aura.shell : RF_NONE;
	ghost->nextthink = level.time + 1_sec; // the think only cleans up orphans
	gi.linkentity(ghost);
}

// steps a choice to the next unlocked entry (direction +1 / -1); 0 always counts as unlocked
static int32_t Looks_Step(edict_t *ent, int32_t current, int32_t count, int32_t direction, bool (*unlocked)(const edict_t *, int32_t))
{
	int32_t index = current;
	for (int32_t tries = 0; tries < count; tries++)
	{
		index = (index + direction + count) % count;
		if (unlocked(ent, index))
			return index;
	}
	return current;
}

static int32_t Looks_CountUnlocked(const edict_t *ent, int32_t count, bool (*unlocked)(const edict_t *, int32_t))
{
	int32_t total = 0;
	for (int32_t i = 1; i < count; i++)
		total += unlocked(ent, i) ? 1 : 0;
	return total;
}

// key 6: a stand-in of you appears in front of you for 10 s, jogging a small circle, wearing the
// current skin and aura (the rerelease has no third-person camera)
constexpr gtime_t LOOKS_PREVIEW_TIME = 10_sec;

THINK(Looks_PreviewThink)(edict_t *self)->void
{
	edict_t *owner = self->owner;
	if (!owner || !owner->inuse || !owner->client || level.time >= self->timestamp)
	{
		if (owner && owner->client && owner->client->loot_looks_preview == self)
			owner->client->loot_looks_preview = nullptr;
		G_FreeEdict(self);
		return;
	}
	self->s.skinnum = owner->s.skinnum & 0xFF; // client number picks the skin

	// jog a small circle (trail auras only draw behind something that moves)
	constexpr float circle_radius = 24.f;
	const float circle_angle = (level.time - self->teleport_time).seconds() * 3.f; // radians
	self->s.old_origin = self->s.origin;
	self->s.origin = self->pos1 + vec3_t{cosf(circle_angle) * circle_radius, sinf(circle_angle) * circle_radius, 0};
	self->s.angles[YAW] = anglemod(RAD2DEG(circle_angle) + 90.f); // face along the circle
	self->s.frame = 40 + (self->s.frame - 40 + 1 + 6) % 6;        // run1-6
	gi.linkentity(self);

	// the owner's aura bits only
	constexpr renderfx_t shell_bits = RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE;
	const edict_t *aura = owner->client->loot_aura_ghost; // the aura lives on the hidden copy
	const renderfx_t aura_shell = (aura && aura->inuse) ? aura->s.renderfx & shell_bits : RF_NONE;
	self->s.renderfx = (self->s.renderfx & ~shell_bits) | aura_shell;
	self->s.effects = (aura && aura->inuse) ? aura->s.effects & (EF_COLOR_SHELL | EF_TAGTRAIL | EF_TRACKERTRAIL) : EF_NONE;
	self->nextthink = level.time + 100_ms;
}

static void Looks_Preview(edict_t *ent)
{
	gclient_t *cl = ent->client;
	if (cl->loot_looks_preview && cl->loot_looks_preview->inuse)
		G_FreeEdict(cl->loot_looks_preview);
	cl->loot_looks_preview = nullptr;

	vec3_t forward;
	AngleVectors({0, ent->client->v_angle[YAW], 0}, forward, nullptr, nullptr);
	const vec3_t spot = ent->s.origin + forward * 96.f;
	const trace_t room = gi.trace(ent->s.origin, ent->mins, ent->maxs, spot, ent, MASK_PLAYERSOLID);
	if (room.fraction < 1.f)
	{
		gi.Center_Print(ent, "No room for the preview here");
		return;
	}

	edict_t *preview = G_Spawn();
	preview->classname = "loot_looks_preview";
	preview->owner = ent;
	preview->s.origin = spot;
	preview->pos1 = spot;                // circle center
	preview->teleport_time = level.time; // circle start
	preview->s.frame = 40;
	preview->s.old_origin = spot;
	preview->s.angles = {0, anglemod(ent->client->v_angle[YAW] + 180.f), 0};
	preview->s.modelindex = MODELINDEX_PLAYER;
	preview->s.skinnum = ent->s.skinnum & 0xFF;
	preview->movetype = MOVETYPE_NONE;
	preview->solid = SOLID_NOT;
	preview->timestamp = level.time + LOOKS_PREVIEW_TIME;
	preview->think = Looks_PreviewThink;
	preview->nextthink = level.time + FRAME_TIME_MS;
	gi.linkentity(preview);
	cl->loot_looks_preview = preview;
}

// keys on the looks page: 1/2 skin back/next, 3/4 aura back/next, 5 back to your own skin, no aura, 6 preview
void Looks_Select(edict_t *ent, int32_t key)
{
	client_persistant_t &pers = ent->client->pers;
	switch (key)
	{
		case 1:
		case 2:
			pers.loot_look_skin = Looks_Step(ent, pers.loot_look_skin, LOOKS_SKIN_COUNT, key == 1 ? -1 : 1, Looks_SkinUnlocked);
			Looks_RefreshSkin(ent);
			break;
		case 3:
		case 4:
			pers.loot_look_aura = Looks_Step(ent, pers.loot_look_aura, LOOKS_AURA_COUNT, key == 3 ? -1 : 1, Looks_AuraUnlocked);
			break;
		case 5:
			pers.loot_look_skin = 0;
			pers.loot_look_aura = 0;
			Looks_RefreshSkin(ent);
			break;
		case 6:
			Looks_Preview(ent);
			break;
		default:
			return;
	}
	gi.sound(ent, CHAN_AUTO, gi.soundindex("misc/menu2.wav"), 1, ATTN_NONE, 0);
	ent->client->loot_challenges_time = 0_ms;
}

// the next locked skin or aura, so the page can say what to chase
template <typename T>
static const T *Looks_NextLocked(const edict_t *ent, const T *table, int32_t table_size)
{
	for (int32_t i = 0; i < table_size; i++)
		if (!Looks_Unlocked(ent, table[i].unlock, table[i].value))
			return &table[i];
	return nullptr;
}

std::string Looks_PageLayout(edict_t *ent)
{
	const client_persistant_t &pers = ent->client->pers;
	gui_page_t page;
	page.width = GUI_W_WIDE;

	const int32_t skin = std::clamp(pers.loot_look_skin, 0, LOOKS_SKIN_COUNT - 1);
	const int32_t aura = std::clamp(pers.loot_look_aura, 0, LOOKS_AURA_COUNT - 1);
	page.tabs("80");
	page.text(G_Fmt("^aSkin^w|{}", skin ? looks_skins[skin - 1].path : "your own (menu setting)").data());
	page.text(G_Fmt("^aAura^w|{}", aura ? looks_auras[aura - 1].name : "none").data());
	page.text(G_Fmt("^aUnlocked^w|{}/{} skins, {}/{} auras", Looks_CountUnlocked(ent, LOOKS_SKIN_COUNT, Looks_SkinUnlocked), LOOKS_SKIN_COUNT - 1,
	                Looks_CountUnlocked(ent, LOOKS_AURA_COUNT, Looks_AuraUnlocked), LOOKS_AURA_COUNT - 1)
	              .data());
	page.text(G_Fmt("^aTiers done^w|{}", Looks_TiersDone(pers)).data());
	page.gap();

	page.head("Next unlocks", true);
	if (const looks_skin_t *next = Looks_NextLocked(ent, looks_skins, (int32_t)q_countof(looks_skins)))
		page.text(G_Fmt("Skin|{}: {}", next->path, Looks_UnlockText(next->unlock, next->value)).data());
	if (const looks_aura_t *next = Looks_NextLocked(ent, looks_auras, (int32_t)q_countof(looks_auras)))
		page.text(G_Fmt("Aura|{}: {}", next->name, Looks_UnlockText(next->unlock, next->value)).data());
	page.gap();
	page.text("^wOthers see your skin and aura in co-op.");

	return page.finish("LOOKS", "page 3/3", 2, "Challenges|More|Looks", "1/2|skin|3/4|aura|5|reset|6|preview|J|close");
}
