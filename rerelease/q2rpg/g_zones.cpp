// q2rpg: box volume zones, placed in OpenTech2's in-game editor with no compile
// (or in TrenchBroom): their box is the "mins" and "maxs" keys around the origin.
//   misc_spawn_zone  spawns monsters on the floor inside its box
//   loot_zone        kills inside its box roll better loot
#include "../g_local.h"
#include "g_loot.h"

namespace
{
constexpr spawnflags_t SPAWNFLAG_SPAWN_ZONE_START_OFF = 1_spawnflag;

bool ZoneHasBox(const edict_t *self)
{
	return self->maxs[0] > self->mins[0] && self->maxs[1] > self->mins[1] && self->maxs[2] > self->mins[2];
}

void ZoneDefaultBox(edict_t *self)
{
	if (ZoneHasBox(self))
		return;
	gi.Com_PrintFmt("{} at {} has no box (mins/maxs keys): 64 units\n", self->classname, self->s.origin);
	self->mins = {-32, -32, -32};
	self->maxs = {32, 32, 32};
}

// its monsters alive now
int32_t SpawnZoneAlive(const edict_t *self)
{
	int32_t alive = 0;
	for (uint32_t i = game.maxclients + 1; i < globals.num_edicts; i++)
	{
		const edict_t *other = &g_edicts[i];
		if (other->inuse && other->spawn_zone == self && other->health > 0 && !other->deadflag)
			alive++;
	}
	return alive;
}

// one of its classnames, at random (comma, semicolon or space between them)
std::string SpawnZonePick(const edict_t *self)
{
	const char *list = (self->zone_monsters && self->zone_monsters[0]) ? self->zone_monsters : "monster_soldier";
	std::vector<std::string> names;
	std::string name;
	for (const char *at = list;; at++)
	{
		if (!*at || *at == ',' || *at == ';' || *at == ' ' || *at == '\t')
		{
			if (!name.empty())
				names.push_back(name);
			name.clear();
			if (!*at)
				break;
		}
		else
			name += *at;
	}
	return names.empty() ? std::string("monster_soldier") : names[irandom((int32_t)names.size())];
}

// a monster of the zone on the floor somewhere in its box where it fits; false if no spot turned up
bool SpawnZoneSpawn(edict_t *self)
{
	const std::string classname = SpawnZonePick(self);
	edict_t *monster = CreateMonster(self->s.origin, {0, frandom(360.f), 0}, G_CopyString(classname.c_str(), TAG_LEVEL));

	if (!monster || !monster->inuse || !(monster->svflags & SVF_MONSTER))
	{
		gi.Com_PrintFmt("misc_spawn_zone at {}: {} isn't a monster\n", self->s.origin, classname);
		if (monster && monster->inuse)
			G_FreeEdict(monster);
		return false;
	}

	for (int32_t attempt = 0; attempt < 12; attempt++)
	{
		vec3_t top = self->s.origin;
		top[0] += self->mins[0] + frandom() * (self->maxs[0] - self->mins[0]);
		top[1] += self->mins[1] + frandom() * (self->maxs[1] - self->mins[1]);
		top[2] += self->maxs[2] - monster->maxs[2];
		vec3_t bottom = top;
		bottom[2] = std::min(top[2], self->s.origin[2] + self->mins[2] - monster->mins[2]);

		const trace_t tr = gi.trace(top, monster->mins, monster->maxs, bottom, monster, MASK_MONSTERSOLID);
		// in a wall, or on a player's or monster's head
		if (tr.startsolid || tr.allsolid || (tr.fraction < 1.f && tr.ent && tr.ent != world))
			continue;

		monster->s.origin = monster->s.old_origin = tr.endpos;
		monster->spawn_zone = self;
		monster->s.event = EV_PLAYER_TELEPORT; // the teleport flash
		gi.linkentity(monster);
		return true;
	}

	Loot_DiscardSpawnedMonster(monster);
	return false;
}
} // namespace

THINK(spawn_zone_think)(edict_t *self)->void
{
	const int32_t alive = SpawnZoneAlive(self);

	if (self->zone_total > 0 && self->zone_spawned >= self->zone_total)
	{
		if (alive == 0)
		{
			G_UseTargets(self, self->activator ? self->activator : self);
			return; // cleared: it stops
		}
		self->nextthink = level.time + 500_ms;
		return;
	}

	if (alive < self->count && SpawnZoneSpawn(self))
	{
		self->zone_spawned++;
		self->nextthink = level.time + gtime_t::from_sec(self->wait);
		return;
	}

	self->nextthink = level.time + 500_ms; // full, or no room this time
}

USE(spawn_zone_use)(edict_t *self, edict_t *other, edict_t *activator)->void
{
	self->activator = activator;
	if (self->nextthink)
		self->nextthink = 0_ms; // on: off
	else
		self->nextthink = level.time + FRAME_TIME_S;
}

/*QUAKED misc_spawn_zone (1 .5 0) (-32 -32 -32) (32 32 32) START_OFF
A box volume that spawns monsters on the floor inside it. Its box is its "mins" and "maxs" keys around its origin.
"monsters" classnames to pick from, separated by ; (or commas or spaces) (default monster_soldier)
"count" how many of its monsters can be alive at once (default 3)
"total" how many it spawns in all; 0 (default): no end
"wait" seconds between spawns (default 5)
"target" fired once its total has spawned and every one of them is dead
"targetname" using it turns it on and off
START_OFF: it waits to be used before it spawns anything.
*/
void SP_misc_spawn_zone(edict_t *self)
{
	if (deathmatch->integer)
	{
		G_FreeEdict(self);
		return;
	}

	ZoneDefaultBox(self);
	self->solid = SOLID_NOT;
	self->movetype = MOVETYPE_NONE;
	self->svflags |= SVF_NOCLIENT;
	if (self->count <= 0)
		self->count = 3;
	if (self->wait <= 0)
		self->wait = 5;
	self->think = spawn_zone_think;
	self->use = spawn_zone_use;
	self->nextthink = self->spawnflags.has(SPAWNFLAG_SPAWN_ZONE_START_OFF) ? 0_ms : level.time + 1_sec;
	gi.linkentity(self);
}

/*QUAKED loot_zone (1 .8 0) (-32 -32 -32) (32 32 32)
A box volume where kills drop better loot. Its box is its "mins" and "maxs" keys around its origin.
"luck" added to the rarity roll of monsters that die inside it (default 1; an Alpha adds 1.5)
"droprate" multiplies their drop chance (default 1.5; 0 = no drops)
*/
void SP_loot_zone(edict_t *self)
{
	ZoneDefaultBox(self);
	self->solid = SOLID_NOT;
	self->movetype = MOVETYPE_NONE;
	self->svflags |= SVF_NOCLIENT;
	if (!st.was_key_specified("luck"))
		self->zone_luck = 1.f;
	if (!st.was_key_specified("droprate"))
		self->zone_droprate = 1.5f;
	gi.linkentity(self);
}

// every loot_zone whose box holds the monster's origin adds its luck and multiplies its drop chance
void Loot_ZoneBoost(const edict_t *monster, float &luck, float &droprate)
{
	for (edict_t *zone = nullptr; (zone = G_FindByString<&edict_t::classname>(zone, "loot_zone"));)
	{
		bool inside = true;
		for (int32_t n = 0; n < 3; n++)
			inside = inside && monster->s.origin[n] >= zone->s.origin[n] + zone->mins[n] &&
			         monster->s.origin[n] <= zone->s.origin[n] + zone->maxs[n];
		if (!inside)
			continue;
		luck += zone->zone_luck;
		droprate *= std::max(0.f, zone->zone_droprate);
	}
}
