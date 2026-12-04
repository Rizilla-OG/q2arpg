// q2rpg: OpenTech2 extras (g_optech2.h). OpenTech2 calls OPtech2_GetExtension right
// after loading the game library; the Steam engine never does, so nothing here runs there.
#include "g_optech2.h"

extern cgame_import_t cgi; // q2rpg: the client game's (cg_main.cpp), for the monster bars
#include "g_loot.h"        // q2rpg: Loot_IsLiveMonster (net fields)

#include <algorithm>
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

// q2rpg: net fields OpenTech2 sends to clients with each entity: an effect shader the engine draws on its
// model (fx: bits 0-7 the effect, 8-15 the amount; fx_color 0xRRGGBB, 0 = the effect's own) and a monster's
// bars for the client game (loot_bar, see OT2_UpdateNetFields; loot_foe: the entity it's after)
static const ot2_netfield_t ot2_netfields[] = {
    {"fx", OT2_NETFIELD_INT32, (int32_t)offsetof(edict_t, ot2_fx)},
    {"fx_color", OT2_NETFIELD_INT32, (int32_t)offsetof(edict_t, ot2_fx_color)},
    {"loot_bar", OT2_NETFIELD_INT32, (int32_t)offsetof(edict_t, ot2_loot_bar)},
    {"loot_foe", OT2_NETFIELD_INT16, (int32_t)offsetof(edict_t, ot2_loot_foe)},
};

static const ot2_netfields_ext_t ot2_netfields_extension = {OT2_NETFIELDS_EXT_VERSION, (int32_t)(sizeof(ot2_netfields) / sizeof(ot2_netfields[0])), ot2_netfields};

// q2rpg: OpenTech2 asked for the net fields (Kex never does: nothing to send there)
static bool ot2_netfields_on = false;

// q2rpg: the client effects extension (see g_optech2.h): every effect stays the engine's; the import is kept
// for the monster bars
static const ot2_fx_import_t *ot2_fx_import;

static void OT2_FxInit(const ot2_fx_import_t *import)
{
	ot2_fx_import = (import && import->version == OT2_FX_EXT_VERSION) ? import : nullptr;
}

static int32_t OT2_FxNotOurs(int32_t)
{
	return 0;
}
static int32_t OT2_FxNoTrails(void *)
{
	return 0;
}
static int32_t OT2_FxNoEvent(int32_t, int32_t, const float *)
{
	return 0;
}
static void OT2_FxNothing()
{
}

struct ot2_fx_ext_t
{
	int32_t version;
	void (*Init)(const ot2_fx_import_t *import);
	int32_t (*ParseTempEntity)(int32_t type);
	int32_t (*ParseMuzzleFlash)(int32_t kind);
	int32_t (*EntityTrails)(void *ent);
	int32_t (*EntityEvent)(int32_t number, int32_t event, const float *origin);
	void (*RegisterMedia)();
	void (*AddFrameEffects)();
	void (*ClearEffects)();
	void (*ClearModels)();
	void *AddEntityModels; // the engine draws every entity
	void *AddViewWeapon;
	void *AddShadowLight;
};

static const ot2_fx_ext_t ot2_fx_extension = {OT2_FX_EXT_VERSION, OT2_FxInit, OT2_FxNotOurs, OT2_FxNotOurs, OT2_FxNoTrails,
                                              OT2_FxNoEvent, OT2_FxNothing, OT2_FxNothing, OT2_FxNothing, OT2_FxNothing,
                                              nullptr, nullptr, nullptr};

// q2rpg: OpenTech2's names for its extensions ("optech2_server", "optech2_edit", "optech2_netfields")
OT2_EXPORT void *OPtech2_GetExtension(const char *name)
{
	if (name && !strcmp(name, "optech2_netfields"))
	{
		ot2_netfields_on = true;
		return (void *)&ot2_netfields_extension;
	}

	if (name && !strcmp(name, "optech2_fx"))
		return (void *)&ot2_fx_extension;

	if (name && !strcmp(name, "optech2_server"))
		return (void *)&ot2_server_extension;

	if (name && !strcmp(name, "optech2_edit"))
		return (void *)&ot2_edit_extension;

	return nullptr;
}

static cvar_t *g_corpse_dissolve;
static cvar_t *g_physics_items; // q2rpg: map items are rigid bodies, and shots push bodies

void OT2_InitCvars()
{
	g_physics = gi.cvar("g_physics", "1", CVAR_ARCHIVE);
	// q2rpg: corpses dissolve a few seconds after death (OpenTech2's effect shaders), then go away
	g_corpse_dissolve = gi.cvar("g_corpse_dissolve", "1", CVAR_ARCHIVE);
	// q2rpg: items placed in the map and stock drops lie as rigid bodies (explosions and shots knock them
	// about), and bullets push every loose body they pass through; 0 leaves them stock
	g_physics_items = gi.cvar("g_physics_items", "1", CVAR_ARCHIVE);
}

const char *OT2_RebindHint()
{
	return ot2_import ? "^wRebind: Options, key bindings, game tab (or bind <key> <command>)" : nullptr;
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
	ent->loot_phys_solid = false;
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
		ent->velocity = {};
		ent->avelocity = {};

		if (ent->solid == SOLID_BBOX) // q2rpg: a solid prop (a barrel): its box from its bbox
		{
			if (ent->loot_phys_solid)
			{
				ent->mins = ent->loot_phys_offset - ent->loot_phys_half;
				ent->maxs = ent->loot_phys_offset + ent->loot_phys_half;
			}

			if (!OT2_MakeRigidProp(ent, 0.2f))
			{
				ent->movetype = (ent->svflags & SVF_DEADMONSTER) ? MOVETYPE_TOSS : MOVETYPE_STEP;
				ent->s.angles[PITCH] = ent->s.angles[ROLL] = 0;
				gi.linkentity(ent);
			}

			return true;
		}

		ent->loot_phys_offset = {};

		if (ent->item) // q2rpg: an item: its model's box again, where it lies
			OT2_MakeRigidDrop(ent, ent->loot.valid, true);
		else
			OT2_MakeRigid(ent, 4.f, 20.f, 0.2f);

		if (!ent->loot_phys_body)
			ent->movetype = MOVETYPE_TOSS;

		return true;
	}

	// q2rpg: the origin, from the body's middle
	const vec3_t offset = OT2_Rotate(ent->s.angles, ent->loot_phys_offset);
	ent->s.origin = middle - offset;

	// q2rpg: a solid prop (a barrel): its bbox fits the turned box (players, monsters and
	// shots collide with boxes that don't turn)
	if (ent->loot_phys_solid && !asleep)
	{
		for (int32_t i = 0; i < 3; i++)
		{
			float reach = 0.f;

			for (int32_t axis = 0; axis < 3; axis++)
			{
				vec3_t side{};
				side[axis] = ent->loot_phys_half[axis];
				reach += fabsf(OT2_Rotate(ent->s.angles, side)[i]);
			}

			ent->mins[i] = offset[i] - reach;
			ent->maxs[i] = offset[i] + reach;
		}
	}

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

// q2rpg: a solid prop (an exploding barrel): a body the size of its mins/maxs, whose middle may be off
// its origin (a barrel's origin is at its foot). Players and monsters collide with its bbox, which grows to fit
// the box as it turns. Its mass is ent->mass.
bool OT2_MakeRigidProp(edict_t *ent, float bounce)
{
	if (!ent || !OT2_HasPhysics())
		return false;

	const vec3_t half = (ent->maxs - ent->mins) * 0.5f;
	const vec3_t offset = (ent->maxs + ent->mins) * 0.5f;
	if (half[0] < 1.f || half[1] < 1.f || half[2] < 0.5f)
		return false;

	if (!OT2_AddBody(ent, half, offset, ent->mass > 0 ? (float)ent->mass : 100.f, bounce))
		return false;

	ent->loot_phys_solid = true;
	return true;
}

// q2rpg: a player or monster walking into a prop shoves it the way they go, at their speed scaled down by its
// weight (a barrel, 50, goes at a player's pace). True when the prop is a body (the stock push is skipped).
bool OT2_PropTouch(edict_t *self, edict_t *other)
{
	if (!self || self->movetype != MOVETYPE_PHYSICS || !self->loot_phys_body)
		return false;
	if (!other || !(other->client || (other->svflags & SVF_MONSTER)) || !ot2_import->PhysGetState)
		return true;

	// the way from them to it, flat
	vec3_t direction = self->s.origin - other->s.origin;
	direction[2] = 0;
	if (direction.normalize() < 0.001f)
		return true;

	// they must be going towards it. Quake's movement has already stopped a player against it (their speed
	// into it is 0 by now), so a player facing it pushes at walking pace
	float wanted = other->velocity.dot(direction);
	if (other->client)
	{
		vec3_t forward;
		AngleVectors(other->client->v_angle, forward, nullptr, nullptr);
		forward[2] = 0;
		if (forward.normalized().dot(direction) < 0.3f)
			return true;
		wanted = std::max(wanted, 160.f);
	}
	else if (wanted < 20.f)
		return true;

	const float mass = self->mass > 0 ? (float)self->mass : 100.f;
	wanted *= std::min(1.f, (other->mass > 0 ? (float)other->mass : 200.f) / mass);

	// only what it lacks of that speed: touches come every frame
	vec3_t middle, angles, speed_now;
	int32_t asleep = 0;
	if (!ot2_import->PhysGetState(self->loot_phys_body, &middle[0], &angles[0], &speed_now[0], &asleep))
		return true;
	const float along = speed_now.dot(direction);
	if (along >= wanted)
		return true;

	// OT2_Push's speed is for a body of mass 20: scale it up for this one
	OT2_Push(self, OT2_Middle(self), direction, (wanted - along) * mass / 20.f);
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

// q2rpg: map-placed items (single player and co-op: ammo, guns, health, armour, powerups, keys) become rigid
// bodies at rest where droptofloor put them, like placed loot: explosions (OT2_RadialPush) and shots (OT2_ShotPush) knock them about. Left stock:
// deathmatch (items respawn at their spot), items the mapper hangs in the air (no_drop), shows (no_touch),
// hides (trigger_spawn) or links (team, targetname), and items resting on a door, lift or train.
void OT2_MakeMapItemRigid(edict_t *ent)
{
	if (deathmatch->integer || !ent || !ent->inuse || !ent->item || !OT2_HasPhysics() || !g_physics_items->integer)
		return;
	if (ent->item->flags & IF_TECH) // CTF techs keep their own movement (their return rules expect it)
		return;
	if (ent->spawnflags.has(SPAWNFLAG_ITEM_NO_DROP | SPAWNFLAG_ITEM_NO_TOUCH | SPAWNFLAG_ITEM_TRIGGER_SPAWN))
		return;
	if (ent->team || ent->targetname || ent->solid != SOLID_TRIGGER || ent->movetype != MOVETYPE_TOSS ||
	    (ent->svflags & SVF_NOCLIENT))
		return;

	const trace_t below = gi.trace(ent->s.origin, ent->mins, ent->maxs, ent->s.origin - vec3_t{0, 0, 4}, ent, MASK_SOLID);
	if (below.fraction < 1.f && below.ent && below.ent != world)
		return; // on a mover: a body wouldn't ride it

	OT2_MakeRigidDrop(ent, ent->loot.valid, true);
}

// q2rpg: an item thrown out by Drop_Item (a player's drop, a monster's stock drop) tumbles out as a body
// (g_physics_items). Loot has its own drops (Loot_SpawnDrop and the rest).
void OT2_MakeStockDrop(edict_t *drop)
{
	if (!drop || !drop->item || !OT2_HasPhysics() || !g_physics_items->integer || (drop->item->flags & IF_TECH))
		return;

	OT2_MakeRigidDrop(drop, drop->loot.valid, false);
}

// q2rpg: a bullet from start to end shoves every loose rigid body it passes through (loot, ammo, gibs lying
// in trigger space) along its path, at the point it passes nearest the body's middle, so it spins as well.
// Items are triggers: bullets go through them, so they're found with BoxEdicts along the path, a chunk at a
// time to keep each box small.
void OT2_ShotPush(const vec3_t &start, const vec3_t &end, float speed)
{
	if (!OT2_HasPhysics() || !g_physics_items->integer || !ot2_import->PhysImpulse || !ot2_import->PhysBodyCount ||
	    !ot2_import->PhysBodyCount())
		return;

	vec3_t dir = end - start;
	const float length = dir.normalize();
	if (length < 1.f)
		return;

	constexpr float chunk = 512.f;
	constexpr float pad = 32.f; // a body's middle can sit this far outside its trigger box's line
	constexpr size_t max_list = 64;
	constexpr size_t max_pushed = 16;
	edict_t *pushed[max_pushed];
	size_t num_pushed = 0;

	for (float from = 0.f; from < length && num_pushed < max_pushed; from += chunk)
	{
		const vec3_t a = start + dir * from;
		const vec3_t b = start + dir * std::min(length, from + chunk);
		vec3_t mins, maxs;
		for (int32_t i = 0; i < 3; i++)
		{
			mins[i] = std::min(a[i], b[i]) - pad;
			maxs[i] = std::max(a[i], b[i]) + pad;
		}

		edict_t *list[max_list];
		const size_t count = std::min(gi.BoxEdicts(mins, maxs, list, max_list, AREA_TRIGGERS, nullptr, nullptr), max_list);
		for (size_t n = 0; n < count && num_pushed < max_pushed; n++)
		{
			edict_t *e = list[n];
			if (!e->inuse || e->movetype != MOVETYPE_PHYSICS || !e->loot_phys_body)
				continue;
			if (std::find(pushed, pushed + num_pushed, e) != pushed + num_pushed)
				continue; // already pushed from the last chunk

			const vec3_t middle = OT2_Middle(e);
			const float along = std::clamp((middle - start).dot(dir), 0.f, length);
			const vec3_t nearest = start + dir * along;
			if ((middle - nearest).length() > e->loot_phys_half.length())
				continue; // the box was a near miss

			OT2_Push(e, nearest, dir, speed);
			pushed[num_pushed++] = e;
		}
	}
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

//==========================================================================
// Net fields: effect shaders and monster bars
//==========================================================================

// q2rpg: effect shader ids (OpenTech2's model_fx.glsl)
enum ot2_fx_t : int32_t
{
	OT2_FX_FROZEN = 1,
	OT2_FX_BURNING = 2,
	OT2_FX_SHOCK = 3,
	OT2_FX_DISSOLVE = 4,
	OT2_FX_GLOW = 7,
	OT2_FX_SHIELD = 8,
	OT2_FX_SHIELD_BREAK = 9,
	OT2_FX_PAINT = 10
};

constexpr gtime_t OT2_SHIELD_BREAK_TIME = 500_ms; // the break's crackle
constexpr gtime_t OT2_SHIELD_HIT_TIME = 400_ms;   // a hit's flash fades over this

// q2rpg: floor loot glows in its rarity's colour (common doesn't)
static const int32_t ot2_rarity_glow[] = {0, 0x40ff40, 0x3d8bff, 0xb048ff, 0xff9a1f, 0x30ffe8};

constexpr gtime_t OT2_CORPSE_LINGER = 8_sec;  // q2rpg: a corpse stays whole this long
constexpr float OT2_CORPSE_DISSOLVE_S = 1.5f; // q2rpg: then dissolves over this many seconds

static int32_t OT2_Fx(int32_t effect, float amount)
{
	return effect | ((int32_t)(std::clamp(amount, 0.f, 1.f) * 255.f) << 8);
}

// q2rpg: loot_bar, for the client game's bars: bits 0-7 health (0-255 of max), 8-15 shield (0-255 of max),
// 16 has a shield, 17-23 level, 24 Alpha, 25 Omega, 30 a live monster with bars
static int32_t OT2_LootBar(const edict_t *ent)
{
	const float health = std::clamp((float)ent->health / std::max(1, ent->max_health), 0.f, 1.f);
	const bool shielded = ent->loot_mshield_max > 0;
	const float shield = shielded ? std::clamp(ent->loot_mshield / ent->loot_mshield_max, 0.f, 1.f) : 0.f;
	int32_t bar = (1 << 30) | (int32_t)(health * 255.f) | ((int32_t)(shield * 255.f) << 8);

	bar |= shielded ? (1 << 16) : 0;
	bar |= std::clamp(ent->loot_mlevel, 1, 127) << 17;
	bar |= ent->loot_elite ? (1 << 24) : 0;
	bar |= (ent->loot_omega || ent->loot_hud_omega) ? (1 << 25) : 0;
	return bar;
}

bool OT2_UpdateNetFields(edict_t *ent)
{
	ent->ot2_fx = 0;
	ent->ot2_fx_color = 0;
	ent->ot2_loot_bar = 0;
	ent->ot2_loot_foe = 0;

	if (!ot2_netfields_on)
		return false;

	if (!(ent->svflags & SVF_MONSTER))
	{
		// q2rpg: loot chests glow red (rare) or white (common) in place of their shell (g_chest.cpp)
		if (ent->classname && !strcmp(ent->classname, "loot_chest"))
		{
			ent->s.effects &= ~EF_COLOR_SHELL;
			ent->s.renderfx &= ~(RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE);
			ent->ot2_fx = OT2_Fx(OT2_FX_PAINT, 1.f);
			ent->ot2_fx_color = ent->style == 1 ? 0xff1a1a : 0xffffff;
			return false;
		}

		if (Loot_IsLootItem(ent))
		{
			const int32_t rarity = std::clamp((int32_t)Loot_ItemRarity(ent), 0, 5);

			if (ot2_rarity_glow[rarity])
			{
				ent->ot2_fx = OT2_Fx(OT2_FX_GLOW, 1.f);
				ent->ot2_fx_color = ot2_rarity_glow[rarity];
			}
		}

		return false;
	}

	if (Loot_IsLiveMonster(ent))
	{
		const loot_status_t &st = ent->loot_status;

		ent->ot2_dead_since = 0_ms;

		// q2rpg: the strongest element on it shows
		if (st.freeze_end > level.time)
			ent->ot2_fx = OT2_Fx(OT2_FX_FROZEN, 1.f);
		else if (st.burn_end > level.time)
			ent->ot2_fx = OT2_Fx(OT2_FX_BURNING, 0.85f);
		else if (st.shock_end > level.time)
			ent->ot2_fx = OT2_Fx(OT2_FX_SHOCK, 0.9f);
		else if (st.melt_end > level.time)
		{
			ent->ot2_fx = OT2_Fx(OT2_FX_BURNING, 0.75f); // corrosive: acid green flames
			ent->ot2_fx_color = 0x66ff33;
		}
		else if (st.chill_end > level.time)
			ent->ot2_fx = OT2_Fx(OT2_FX_FROZEN, 0.4f); // chilled: a light frost

		// q2rpg: its shield: breaking, then a hit's flash, show over the elements; a faint shimmer while it
		// recharges shows only when nothing else does
		if (ent->loot_mshield_max > 0)
		{
			const bool broke_now = ent->ot2_prev_mshield > 0 && ent->loot_mshield <= 0;
			const bool recharging = ent->loot_mshield > ent->ot2_prev_mshield && ent->loot_mshield < ent->loot_mshield_max;

			if (broke_now)
				ent->ot2_shield_broke = level.time;

			const gtime_t since_break = level.time - ent->ot2_shield_broke;
			const gtime_t since_hit = level.time - ent->loot_mshield_hit;

			if (ent->ot2_shield_broke > 0_ms && since_break < OT2_SHIELD_BREAK_TIME)
			{
				ent->ot2_fx = OT2_Fx(OT2_FX_SHIELD_BREAK, 1.f - since_break.seconds() / OT2_SHIELD_BREAK_TIME.seconds());
				ent->ot2_fx_color = 0;
			}
			else if (ent->loot_mshield > 0 && ent->loot_mshield_hit > 0_ms && since_hit < OT2_SHIELD_HIT_TIME)
			{
				ent->ot2_fx = OT2_Fx(OT2_FX_SHIELD, 1.f - 0.7f * since_hit.seconds() / OT2_SHIELD_HIT_TIME.seconds());
				ent->ot2_fx_color = 0;
			}
			else if (recharging && !ent->ot2_fx)
				ent->ot2_fx = OT2_Fx(OT2_FX_SHIELD, 0.3f);

			ent->ot2_prev_mshield = ent->loot_mshield;
		}

		ent->ot2_loot_bar = OT2_LootBar(ent);
		ent->ot2_loot_foe = (ent->enemy && ent->enemy->inuse) ? (int16_t)ent->enemy->s.number : 0;
		return false;
	}

	// q2rpg: a corpse lies there a while, dissolves, and is gone
	if (ent->deadflag && g_corpse_dissolve && g_corpse_dissolve->integer)
	{
		if (ent->ot2_dead_since == 0_ms)
			ent->ot2_dead_since = level.time;

		const float dissolving = (level.time - ent->ot2_dead_since - OT2_CORPSE_LINGER).seconds() / OT2_CORPSE_DISSOLVE_S;

		if (dissolving >= 1.f)
		{
			G_FreeEdict(ent);
			return true;
		}

		if (dissolving > 0.f)
			ent->ot2_fx = OT2_Fx(OT2_FX_DISSOLVE, dissolving);
	}

	return false;
}

bool OT2_WorldText(const edict_t *to, const vec3_t &pos, const char *text, const char *style)
{
	if (!ot2_import || !ot2_import->WorldText)
		return false;

	ot2_import->WorldText(to ? to->s.number - 1 : -1, &pos[0], text, style);
	return true;
}

bool OT2_Explosion(const vec3_t &pos, int32_t type, int32_t color, float scale)
{
	if (!ot2_import || ot2_import->version < 7 || !ot2_import->Explosion)
		return false;

	ot2_import->Explosion(&pos[0], type, color, scale);
	return true;
}

int32_t OT2_CG_MonsterBars(const vec3_t &eye, ot2_bar_t *out, int32_t max)
{
	if (!ot2_fx_import || !ot2_fx_import->NetFieldIndex || !ot2_fx_import->WorldVisible)
		return -1;

	const int32_t bar_field = ot2_fx_import->NetFieldIndex("loot_bar");
	const int32_t foe_field = ot2_fx_import->NetFieldIndex("loot_foe");

	if (bar_field < 0)
		return -1;

	const int32_t players = std::max(1, atoi(cgi.get_configstring(CS_MAXCLIENTS)));
	const int32_t entities = ot2_fx_import->EntityCount();
	int32_t count = 0;

	for (int32_t e = 1; e < entities && count < max; e++)
	{
		ot2_netvalue_t bar, foe = {};

		if (!ot2_fx_import->EntityNetField(e, bar_field, &bar, nullptr) || !(bar.i & (1 << 30)))
			continue;

		float origin[3], mins[3], maxs[3];
		if (!ot2_fx_import->EntityBox(e, origin, mins, maxs))
			continue;

		const vec3_t middle = {origin[0] + (mins[0] + maxs[0]) * 0.5f, origin[1] + (mins[1] + maxs[1]) * 0.5f, origin[2] + (mins[2] + maxs[2]) * 0.5f};
		const vec3_t top = {middle[0], middle[1], origin[2] + maxs[2] + 6.f};
		const float distance = (middle - eye).length();

		if (distance > 1280.f)
			continue;

		// q2rpg: one after a player keeps its bar behind walls; the rest need to be seen
		if (foe_field >= 0)
			ot2_fx_import->EntityNetField(e, foe_field, &foe, nullptr);

		const bool after_player = foe.i >= 1 && foe.i <= players;

		if (!after_player && !ot2_fx_import->WorldVisible(&eye[0], &middle[0]))
			continue;

		out[count].top = top;
		out[count].bar = bar.i;
		out[count].fade = distance <= 1024.f ? 1.f : 1.f - (distance - 1024.f) / 256.f;
		count++;
	}

	return count;
}

bool OT2_EffectShaders()
{
	return ot2_netfields_on;
}
