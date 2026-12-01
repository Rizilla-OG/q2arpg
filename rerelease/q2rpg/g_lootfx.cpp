// q2rpg: loot visual effects. Rarity beams over floor loot, colored tracers and
// projectile glows for elemental guns, and a colored light at the gun when an
// element procs. Beams use palette colors: the engine picks one of the four
// skinnum bytes at random each frame, so mixed bytes shimmer.

#include "../g_local.h"
#include "g_optech2.h"

//==========================================================================
// Colors
//==========================================================================

// four palette indices per beam; the palette has no purple or cyan, so Epic
// mixes lavender/red/blue and Mythic mixes white/pale cyan/blue/green
static const uint32_t rarity_beam_colors[LOOT_RARITY_COUNT] = {
    0,          // Common: no beam
    0xd0d1d2d3, // Uncommon: green
    0xf1f3f1f3, // Rare: blue
    0xb0f2b1f1, // Epic: purple-ish
    0xdcdddedf, // Legendary: gold
    0xd76ff1d1, // Mythic: shimmer
};

static const uint32_t element_tracer_colors[LOOT_ELEM_COUNT] = {
    0,          // none
    0xe0e1e2e3, // fire: orange
    0xf1f3b0f1, // shock: blue
    0xd0d1d2d3, // corrosive: green
    0x0f0e6ff1, // cryo: white / pale blue
    0xdcdde0e1, // explosive: gold / orange
};

static const rgba_t element_light_colors[LOOT_ELEM_COUNT] = {
    {0, 0, 0, 0},
    {255, 120, 20, 255},  // fire
    {80, 140, 255, 255},  // shock
    {90, 255, 40, 255},   // corrosive
    {170, 225, 255, 255}, // cryo
    {255, 200, 60, 255},  // explosive
};

static const renderfx_t element_shells[LOOT_ELEM_COUNT] = {
    RF_NONE,
    RF_SHELL_RED,                   // fire
    RF_SHELL_BLUE,                  // shock
    RF_SHELL_GREEN,                 // corrosive
    RF_SHELL_BLUE | RF_SHELL_GREEN, // cryo: cyan
    RF_SHELL_RED | RF_SHELL_GREEN,  // explosive: yellow
};

static edict_t *LootFx_SpawnBeam(uint32_t color, int32_t width)
{
	edict_t *beam = G_Spawn();
	beam->movetype = MOVETYPE_NONE;
	beam->solid = SOLID_NOT;
	beam->s.renderfx = RF_BEAM;
	beam->s.modelindex = MODELINDEX_WORLD; // beams need a non-zero model
	beam->s.frame = width;
	beam->s.skinnum = (int32_t)color;
	return beam;
}

//==========================================================================
// Rarity beams
//==========================================================================

static void LootFx_PlaceRarityBeam(edict_t *beam, const edict_t *item)
{
	// q2rpg: thin beams that rise out of the item, rarer = much taller (Borderlands style)
	static constexpr float beam_heights[LOOT_RARITY_COUNT] = {0.f, 48.f, 80.f, 128.f, 224.f, 288.f};
	const float height = beam_heights[std::min<int32_t>(beam->count, LOOT_RARITY_COUNT - 1)];
	// q2rpg: from the middle of the item as drawn (a rigid body lying on its side on OpenTech2)
	const vec3_t base = OT2_Middle(item);
	beam->s.origin = base;
	beam->s.old_origin = base + vec3_t{0, 0, height};
	beam->s.instance_bits = item->s.instance_bits; // coop per-player drops
	// q2rpg: hidden while its item is (trigger-spawned map weapons)
	if (item->svflags & SVF_NOCLIENT)
		beam->svflags |= SVF_NOCLIENT;
	else
		beam->svflags &= ~SVF_NOCLIENT;
	gi.linkentity(beam);
}

// q2rpg: bursts of sparks in the rarity's colour at the item, now and then, like the glitter around
// loot in Borderlands: rarer = more sparks, more often, in two bursts (at the item and up the beam).
// A stock temp entity, so it shows on every engine. Not for per-player coop drops (others would see
// sparks of loot they can't see). Each spark blends from palette entry c to c + 7: the entries below
// are the starts whose whole blend is bright (the Quake II palette has no bright purple, so Epic
// alternates blue and red bursts, and Mythic cycles green, gold and blue).
static void LootFx_RaritySparkle(edict_t *beam, const edict_t *item)
{
	static constexpr int32_t spark_counts[LOOT_RARITY_COUNT] = {0, 10, 16, 24, 40, 56};
	static constexpr uint8_t spark_colors[LOOT_RARITY_COUNT][3] = {
	    {0, 0, 0},          // Common: none
	    {0xd1, 0xd1, 0xd1}, // Uncommon: green to white
	    {0xb0, 0xb0, 0xb0}, // Rare: blue
	    {0xb0, 0xf0, 0xb0}, // Epic: blue and red, read as purple
	    {0xd9, 0xd8, 0xd9}, // Legendary: white-gold to gold
	    {0xd1, 0xd9, 0xb0}, // Mythic: green, gold, blue
	};
	const int32_t rarity = std::min<int32_t>(beam->count, LOOT_RARITY_COUNT - 1);

	if (!spark_counts[rarity] || level.time < beam->timestamp || (item->svflags & (SVF_NOCLIENT | SVF_INSTANCED)))
		return;

	// Legendary and up every 0.3-0.5 s, the rest every 0.5-0.9 s
	beam->timestamp = level.time + (rarity >= LOOT_RARITY_LEGENDARY ? random_time(300_ms, 500_ms)
	                                                                : random_time(500_ms, 900_ms));

	for (int32_t burst = 0; burst < 2; burst++)
	{
		const vec3_t at = beam->s.origin + vec3_t{crandom() * 5.f, crandom() * 5.f, burst ? 14.f + frandom(16.f) : 2.f};
		const uint8_t color = spark_colors[rarity][irandom(0, 3)];

		gi.WriteByte(svc_temp_entity);
		gi.WriteByte(TE_WELDING_SPARKS);
		gi.WriteByte(burst ? spark_counts[rarity] / 2 : spark_counts[rarity]);
		gi.WritePosition(at);
		gi.WriteDir({0, 0, 1});
		gi.WriteByte(color);
		gi.multicast(at, MULTICAST_PVS, false);
	}
}

THINK(lootfx_rarity_beam_think)(edict_t *self)->void
{
	edict_t *item = self->owner;

	// item picked up, freed, or its slot reused by another entity
	if (!item || !item->inuse || item->spawn_count != self->style || !Loot_IsLootItem(item))
	{
		G_FreeEdict(self);
		return;
	}

	LootFx_PlaceRarityBeam(self, item); // follow tossed drops while they fall
	LootFx_RaritySparkle(self, item);
	self->nextthink = level.time + FRAME_TIME_MS;
}

void LootFx_RarityBeam(edict_t *item, loot_rarity_t rarity)
{
	// one beam per item; Loot_ApplyVisuals can run more than once
	for (edict_t *e = nullptr; (e = G_FindByString<&edict_t::classname>(e, "loot_beam")) != nullptr;)
		if (e->owner == item)
			G_FreeEdict(e);

	if (rarity >= LOOT_RARITY_COUNT || !rarity_beam_colors[rarity])
		return;

	edict_t *beam = LootFx_SpawnBeam(rarity_beam_colors[rarity], 2); // q2rpg: thin, Borderlands style
	beam->classname = "loot_beam";
	beam->owner = item;
	beam->style = item->spawn_count;
	beam->count = rarity;
	beam->think = lootfx_rarity_beam_think;
	beam->nextthink = level.time + FRAME_TIME_MS;
	LootFx_PlaceRarityBeam(beam, item);
}

//==========================================================================
// Element shots
//==========================================================================

static loot_element_t LootFx_ShotElement(edict_t *shooter)
{
	if (!shooter || !shooter->client)
		return LOOT_ELEM_NONE;
	const loot_weapon_t *gun = Loot_Active(shooter);
	return gun ? gun->element : LOOT_ELEM_NONE;
}

THINK(lootfx_free_think)(edict_t *self)->void
{
	G_FreeEdict(self);
}

// q2rpg: how long a tracer streak takes to reach what it hit
constexpr gtime_t LOOTFX_TRACER_TIME = 100_ms;

// q2rpg: a tracer flies: its back end races from the muzzle to the hit point
// (move_origin to old_origin), so the streak shrinks into the target. A beam
// that stayed put in the world would slide off the gun when the view turns.
THINK(lootfx_tracer_think)(edict_t *self)->void
{
	const float frac = (level.time - self->timestamp).seconds() / LOOTFX_TRACER_TIME.seconds();

	if (frac >= 1.0f)
	{
		G_FreeEdict(self);
		return;
	}

	self->s.origin = self->move_origin + (self->s.old_origin - self->move_origin) * frac;
	self->nextthink = level.time + FRAME_TIME_MS;
	gi.linkentity(self);
}

void LootFx_Tracer(edict_t *shooter, const vec3_t &start, const vec3_t &end)
{
	const loot_element_t element = LootFx_ShotElement(shooter);
	if (!element)
		return;

	// q2rpg: a shot starts beside the eye (the machine gun's is 0 forward), but the gun is drawn further out:
	// start the tracer along the shot, about where the barrel's tip shows, or it seems to come from under the
	// screen. Half way on very close shots.
	vec3_t dir = end - start;
	const float length = dir.normalize();
	const vec3_t muzzle = start + dir * std::min(40.f, length * 0.5f);

	edict_t *tracer = LootFx_SpawnBeam(element_tracer_colors[element], 2);
	tracer->classname = "loot_tracer";
	tracer->s.origin = muzzle;
	tracer->s.old_origin = end;
	tracer->move_origin = muzzle;
	tracer->timestamp = level.time;
	tracer->think = lootfx_tracer_think;
	tracer->nextthink = level.time + FRAME_TIME_MS;
	gi.linkentity(tracer);
}

void LootFx_TintProjectile(edict_t *shooter, edict_t *projectile)
{
	const loot_element_t element = LootFx_ShotElement(shooter);
	if (!element || !projectile->inuse)
		return;

	projectile->s.effects |= EF_COLOR_SHELL;
	projectile->s.renderfx |= element_shells[element];
}

//==========================================================================
// Proc light
//==========================================================================

static constexpr gtime_t proc_light_time = 300_ms;
static constexpr int32_t proc_light_radius = 160;

static vec3_t LootFx_GunPoint(const edict_t *player)
{
	vec3_t forward, right;
	AngleVectors(player->client->v_angle, forward, right, nullptr);
	return player->s.origin + vec3_t{0, 0, (float)player->viewheight - 8.f} + forward * 24.f + right * 6.f;
}

THINK(lootfx_proc_light_think)(edict_t *self)->void
{
	edict_t *player = self->owner;
	if (!player || !player->inuse || !player->client || level.time >= self->timestamp)
	{
		G_FreeEdict(self);
		return;
	}

	// follow the gun and fade the radius out
	const float left = (self->timestamp - level.time).seconds() / proc_light_time.seconds();
	self->s.origin = LootFx_GunPoint(player);
	self->s.frame = (int32_t)(proc_light_radius * left);
	gi.linkentity(self);
	self->nextthink = level.time + FRAME_TIME_MS;
}

void LootFx_ProcLight(edict_t *attacker, loot_element_t element)
{
	if (!attacker || !attacker->client || !element || element >= LOOT_ELEM_COUNT)
		return;

	// reuse this player's light so pellet procs don't stack
	edict_t *light = nullptr;
	for (edict_t *e = nullptr; (e = G_FindByString<&edict_t::classname>(e, "loot_proc_light")) != nullptr;)
		if (e->owner == attacker)
		{
			light = e;
			break;
		}

	if (!light)
	{
		light = G_Spawn();
		light->classname = "loot_proc_light";
		light->owner = attacker;
		light->movetype = MOVETYPE_NONE;
		light->solid = SOLID_NOT;
		light->s.modelindex = 1; // must be non-zero to be sent
		light->s.renderfx = RF_CUSTOM_LIGHT;
		light->think = lootfx_proc_light_think;
	}

	// RF_CUSTOM_LIGHT: s.frame is radius, s.skinnum is 0xRRGGBB00
	const rgba_t &c = element_light_colors[element];
	light->s.skinnum = (int32_t)(((uint32_t)c.r << 24) | ((uint32_t)c.g << 16) | ((uint32_t)c.b << 8));
	light->s.frame = proc_light_radius;
	light->s.origin = LootFx_GunPoint(attacker);
	light->timestamp = level.time + proc_light_time;
	light->nextthink = level.time + FRAME_TIME_MS;
	gi.linkentity(light);

	// the dlight alone is faint in open areas; also shell the player, which
	// the engine draws on the view weapon too (like quad damage)
	attacker->client->loot_proc_glow_end = level.time + proc_light_time;
	attacker->client->loot_proc_glow_element = element;
}

void LootFx_ClientEffects(edict_t *player)
{
	gclient_t *cl = player->client;
	if (cl->loot_proc_glow_end <= level.time || !cl->loot_proc_glow_element || cl->loot_proc_glow_element >= LOOT_ELEM_COUNT)
		return;

	player->s.effects |= EF_COLOR_SHELL;
	player->s.renderfx |= element_shells[cl->loot_proc_glow_element];
}
