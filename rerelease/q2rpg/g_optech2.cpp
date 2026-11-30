// q2rpg: OpenTech2 extras (g_optech2.h). OpenTech2 calls OPtech2_GetExtension right
// after loading the game library; the Steam engine never does, so nothing here runs there.
#include "g_optech2.h"

#include <cmath>

#if defined(_WIN32)
#define OT2_EXPORT extern "C" __declspec(dllexport)
#else
#define OT2_EXPORT extern "C" __attribute__((visibility("default")))
#endif

static const ot2_server_import_t *ot2_import;
static cvar_t *g_physics;

static void OT2_SetImport(const ot2_server_import_t *import)
{
	ot2_import = (import && import->version == OT2_SERVER_EXT_VERSION) ? import : nullptr;
}

static const ot2_server_ext_t ot2_server_extension = {OT2_SERVER_EXT_VERSION, OT2_SetImport};

// q2rpg: OpenTech2's live editing extension ("optech2_edit"); the layout must match its optech2_edit_ext_t
struct ot2_edit_ext_t
{
	int32_t version; // 1
	int32_t (*SpawnedEntity)(int32_t map_index);
	int32_t (*SpawnEntity)(const char *entity_text, int32_t replace, int32_t map_index);
	void (*RemoveEntity)(int32_t edict);
};

static const ot2_edit_ext_t ot2_edit_extension = {1, OT2_LiveSpawnedEntity, OT2_LiveSpawnEntity, OT2_LiveRemoveEntity};

// q2rpg: OpenTech2's names for its extensions ("optech2_server", "optech2_edit")
OT2_EXPORT void *OPtech2_GetExtension(const char *name)
{
	if (name && !strcmp(name, "optech2_server"))
		return (void *)&ot2_server_extension;

	if (name && !strcmp(name, "optech2_edit"))
		return (void *)&ot2_edit_extension;

	return nullptr;
}

void OT2_InitCvars()
{
	g_physics = gi.cvar("g_physics", "1", CVAR_ARCHIVE);
}

bool OT2_HasPhysics()
{
	return ot2_import && ot2_import->PhysAddBox && g_physics && g_physics->integer;
}

bool OT2_MakeRigid(edict_t *ent, float half_size, float mass, float bounce)
{
	return OT2_MakeRigidBox(ent, {half_size, half_size, half_size}, mass, bounce);
}

// q2rpg: v turned by an alias model's angles as drawn (yaw about z, pitch about y nose down, roll the
// other way round), the same as OpenTech2's physics uses
static vec3_t OT2_Rotate(const vec3_t &angles, const vec3_t &in)
{
	const float yaw = angles[YAW] * (PIf / 180.f), pitch = angles[PITCH] * (PIf / 180.f),
	            roll = -angles[ROLL] * (PIf / 180.f);
	const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch), cr = cosf(roll), sr = sinf(roll);
	const vec3_t a{in[0], cr * in[1] - sr * in[2], sr * in[1] + cr * in[2]};
	const vec3_t b{cp * a[0] + sp * a[2], a[1], -sp * a[0] + cp * a[2]};
	return {cy * b[0] - sy * b[1], sy * b[0] + cy * b[1], b[2]};
}

static bool OT2_AddBody(edict_t *ent, const vec3_t &half, const vec3_t &offset, float mass, float bounce)
{
	if (!ent || !OT2_HasPhysics())
		return false;

	vec3_t middle = ent->s.origin + OT2_Rotate(ent->s.angles, offset);

	// q2rpg: a model mostly below its origin (a grenade) dropped near the floor would start with its
	// middle inside the floor and fall through: start at the surface instead
	if (gi.pointcontents(middle) & MASK_SOLID)
	{
		const trace_t tr = gi.trace(ent->s.origin, vec3_origin, vec3_origin, middle, ent, MASK_SOLID);
		middle = tr.endpos + (ent->s.origin - middle).normalized() * 1.f;
	}
	int32_t body = ot2_import->PhysAddBox(&middle[0], &ent->s.angles[0], &half[0], mass, &ent->velocity[0],
	                                      &ent->avelocity[0], bounce, 0.8f);

	if (!body)
		return false;

	OT2_RemoveBody(ent);
	ent->loot_phys_body = body;
	ent->loot_phys_offset = offset;
	ent->loot_phys_half = half;
	ent->movetype = MOVETYPE_PHYSICS;
	return true;
}

vec3_t OT2_Middle(const edict_t *ent)
{
	if (!ent || ent->movetype != MOVETYPE_PHYSICS || !ent->loot_phys_body)
		return ent ? ent->s.origin : vec3_t{};

	return ent->s.origin + OT2_Rotate(ent->s.angles, ent->loot_phys_offset);
}

bool OT2_MakeRigidBox(edict_t *ent, const vec3_t &half, float mass, float bounce)
{
	return OT2_AddBody(ent, half, {}, mass, bounce);
}

bool OT2_MakeRigidModel(edict_t *ent, const char *model, const vec3_t &fallback_half, float mass, float bounce)
{
	vec3_t mins, maxs;

	if (!ent || !OT2_HasPhysics())
		return false;

	if (!model || !ot2_import->ModelBounds || !ot2_import->ModelBounds(model, &mins[0], &maxs[0]))
		return OT2_AddBody(ent, fallback_half, {}, mass, bounce);

	const float scale = ent->s.scale > 0 ? ent->s.scale : 1.f;
	vec3_t half = (maxs - mins) * (0.5f * scale);

	// q2rpg: thin things (a data disc) still need some thickness to rest on
	for (int32_t i = 0; i < 3; i++)
		half[i] = std::max(half[i], 1.5f);

	return OT2_AddBody(ent, half, (mins + maxs) * (0.5f * scale), mass, bounce);
}

void OT2_RemoveBody(edict_t *ent)
{
	if (!ent || !ent->loot_phys_body)
		return;

	if (ot2_import && ot2_import->PhysRemove)
		ot2_import->PhysRemove(ent->loot_phys_body);

	ent->loot_phys_body = 0;
}

bool OT2_RunRigid(edict_t *ent)
{
	int32_t asleep = 0;
	vec3_t middle;

	if (!ot2_import || !ot2_import->PhysGetState ||
	    !ot2_import->PhysGetState(ent->loot_phys_body, &middle[0], &ent->s.angles[0], &ent->velocity[0], &asleep))
	{
		// q2rpg: its body is gone (a save was loaded, physics turned off): a new one where it
		// lies, else the stock toss
		ent->loot_phys_body = 0;
		ent->loot_phys_offset = {};
		ent->velocity = {};
		ent->avelocity = {};

		if (!OT2_MakeRigid(ent, 4.f, 20.f, 0.2f))
			ent->movetype = MOVETYPE_TOSS;

		return true;
	}

	// q2rpg: the origin, from the body's middle
	const vec3_t offset = OT2_Rotate(ent->s.angles, ent->loot_phys_offset);
	ent->s.origin = middle - offset;

	// q2rpg: a pickup's touch box covers the whole item as it lies (a long gun flat on the floor sticks
	// out of the stock 30 unit box) plus a step's margin, centred on the model as drawn, and reaches
	// as high as a hovering item's did, so walking onto any part of it shows its card
	if (ent->solid == SOLID_TRIGGER && !asleep)
	{
		constexpr float margin = 12.f;
		vec3_t reach{};

		for (int32_t axis = 0; axis < 3; axis++)
		{
			vec3_t side{};
			side[axis] = ent->loot_phys_half[axis];
			const vec3_t turned = OT2_Rotate(ent->s.angles, side);
			for (int32_t i = 0; i < 3; i++)
				reach[i] += fabsf(turned[i]);
		}

		for (int32_t i = 0; i < 2; i++)
		{
			ent->mins[i] = offset[i] - std::max(reach[i] + margin, 15.f);
			ent->maxs[i] = offset[i] + std::max(reach[i] + margin, 15.f);
		}

		ent->mins[2] = offset[2] - reach[2] - 4.f;
		ent->maxs[2] = offset[2] + std::max(reach[2] + margin, 24.f);
	}

	// q2rpg: out of the map (slipped through a gap): gone
	if (fabsf(ent->s.origin[0]) > 4096 || fabsf(ent->s.origin[1]) > 4096 || fabsf(ent->s.origin[2]) > 4096)
	{
		G_FreeEdict(ent);
		return false;
	}

	if (!asleep)
		gi.linkentity(ent);

	return true;
}

void OT2_Push(edict_t *ent, const vec3_t &point, const vec3_t &dir, float speed)
{
	if (!ent || !ent->loot_phys_body || !ot2_import || !ot2_import->PhysImpulse)
		return;

	// q2rpg: mass times the speed change, for a body of mass 20 (a gib)
	vec3_t impulse = dir.normalized() * (std::min(speed, 400.f) * 20.f);
	ot2_import->PhysImpulse(ent->loot_phys_body, &point[0], &impulse[0]);
}

void OT2_RadialPush(const vec3_t &center, float radius, float strength)
{
	if (!ot2_import || !ot2_import->PhysRadialPush || !ot2_import->PhysBodyCount || !ot2_import->PhysBodyCount())
		return;

	ot2_import->PhysRadialPush(&center[0], radius, strength);
}

// q2rpg: on OpenTech2 every loot drop is a rigid body: it tumbles out, bounces and lies where it
// lands, like Borderlands loot, instead of hovering and spinning. The body is the size of the item's
// model, so it rests on its widest face: guns on their side, a data disc flat. On the Steam engine
// (no physics) the drop stays stock.
void OT2_MakeRigidDrop(edict_t *drop, bool gun, bool still)
{
	if (!drop || !OT2_HasPhysics())
		return;

	if (still)
		drop->velocity = drop->avelocity = {}; // placed loot: it settles where the mapper put it
	else
	{
		drop->avelocity = {crandom() * 300.f, crandom() * 400.f, crandom() * 300.f};
		drop->s.angles[YAW] = frandom(360.f);
	}

	const char *model = drop->item ? drop->item->world_model : nullptr;

	if (OT2_MakeRigidModel(drop, model, gun ? vec3_t{14.f, 4.f, 9.f} : vec3_t{9.f, 9.f, 4.f}, 30.f, 0.25f))
		drop->s.effects &= ~(EF_ROTATE | EF_BOB);
	else
		drop->avelocity = {};
}

// spawning from entity text (g_spawn.cpp)
const char *ED_ParseEdict(const char *data, edict_t *ent);
bool G_InhibitEntity(edict_t *ent);

// q2rpg: OpenTech2's live editing (handed to the engine above): the in-game editor's
// changes reach the running level through them. Map entities are numbered by their place in the
// entity text the level spawned from, 0 for the world.

int32_t OT2_LiveSpawnedEntity(int32_t map_index)
{
	if (map_index < 0)
		return -1;
	if (map_index == 0)
		return 0;

	for (uint32_t i = game.maxclients + 1; i < globals.num_edicts; i++)
		if (g_edicts[i].inuse && g_edicts[i].map_index == map_index + 1)
			return (int32_t)i;

	return -1;
}

// q2rpg: a door or train linked to others by "team": left alone (freeing or respawning one would
// break the team's chain) until the level reloads
static bool OT2_LiveTeamed(const edict_t *ent)
{
	// q2rpg: a lone door is its own team master: that's not a team
	return ent->team || (ent->teammaster && ent->teammaster != ent) || ent->teamchain;
}

// q2rpg: the edict live editing may remove or replace (never the world, a player or a teamed mover)
static edict_t *OT2_LiveEditable(int32_t number)
{
	if (number <= (int32_t)game.maxclients || number >= (int32_t)globals.num_edicts)
		return nullptr;

	edict_t *ent = &g_edicts[number];
	return (ent->inuse && !OT2_LiveTeamed(ent)) ? ent : nullptr;
}

static void OT2_LiveFree(edict_t *ent)
{
	// q2rpg: a living monster the level counted (as monster_start does) leaves the count
	if ((ent->svflags & SVF_MONSTER) && !(ent->svflags & SVF_DEADMONSTER) && ent->health > 0 &&
	    !(ent->monsterinfo.aiflags & AI_DO_NOT_COUNT) && !ent->spawnflags.has(SPAWNFLAG_MONSTER_DEAD) &&
	    level.total_monsters > 0)
		level.total_monsters--;

	// q2rpg: helpers it spawned go with it: a door's or a lift's touch trigger, its projectiles in flight
	for (uint32_t i = game.maxclients + 1; i < globals.num_edicts; i++)
	{
		edict_t *other = &g_edicts[i];

		if (other == ent || !other->inuse || other->client || other->map_index)
			continue;

		if (other->owner == ent || (other->enemy == ent && other->solid == SOLID_TRIGGER && !(other->svflags & SVF_MONSTER)))
		{
			G_FreeEdict(other);
			other->freetime = {}; // q2rpg: reusable at once (the editor keeps the game paused)
		}
	}

	G_FreeEdict(ent);
}

void OT2_LiveRemoveEntity(int32_t number)
{
	if (edict_t *ent = OT2_LiveEditable(number))
		OT2_LiveFree(ent);
}

int32_t OT2_LiveSpawnEntity(const char *entity_text, int32_t replace, int32_t map_index)
{
	if (!entity_text)
		return -1;

	// q2rpg: a teamed mover stays as it is until the level reloads
	if (replace > (int32_t)game.maxclients && replace < (int32_t)globals.num_edicts && g_edicts[replace].inuse &&
	    OT2_LiveTeamed(&g_edicts[replace]))
		return replace;

	const char *data = entity_text;
	const char *token = COM_Parse(&data);

	if (!data || token[0] != '{')
		return -1;

	// q2rpg: the replaced entity's slot is used again, so dragging or typing doesn't use up edicts
	// (G_Spawn only reuses slots freed a while ago, and the editor keeps the game paused)
	edict_t *ent;

	if (edict_t *old = OT2_LiveEditable(replace))
	{
		OT2_LiveFree(old);
		ent = old;
		G_InitEdict(ent);
	}
	else
		ent = G_Spawn();

	ED_ParseEdict(data, ent);
	ent->map_index = map_index >= 0 ? map_index + 1 : 0;

	if (G_InhibitEntity(ent))
	{
		G_FreeEdict(ent);
		ent->freetime = {}; // q2rpg: reusable at once, so dragging it doesn't use up slots
		st = {};
		return -1;
	}

	ent->spawnflags &= ~SPAWNFLAG_EDITOR_MASK;
	ent->gravityVector[0] = 0.0;
	ent->gravityVector[1] = 0.0;
	ent->gravityVector[2] = -1.0;
	// q2rpg: no NG+ monster swap (what the editor places is what spawns); a new entity with a "team"
	// key isn't joined to its team until the level reloads
	ED_CallSpawn(ent);
	st = {};

	if (!ent->inuse)
	{
		ent->freetime = {}; // q2rpg: it removed itself (a light with no name): its slot is reusable at once
		return -1;
	}

	ent->s.renderfx |= RF_IR_VISIBLE;
	return (int32_t)(ent - g_edicts);
}
