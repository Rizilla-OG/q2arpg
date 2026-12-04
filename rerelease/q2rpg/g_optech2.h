// q2rpg: engine extras when the mod runs on OpenTech2 (an open Quake II engine that
// loads re-release game libraries). OpenTech2 asks the game library for named
// extensions; this one gets its rigid body physics (Jolt): gibs, debris and loot
// drops then tumble, settle and get shoved around. On the Steam engine nothing
// asks, so everything stays stock.
#pragma once

#include "../g_local.h"

// q2rpg: the struct layout must match OpenTech2's optech2_server_import_t
// (common/header/optech2_ext.h), version 4. Functions the mod doesn't use are
// typed loosely; only their place in the table matters. Version 5 adds ModelBounds.
constexpr int32_t OT2_SERVER_EXT_VERSION = 7;

struct ot2_server_import_t
{
	int32_t version;
	int32_t (*GetPathToGoal)(const void *request, void *info);
	int32_t (*GetPathToGoalSized)(const void *request, void *info, float agent_radius, float agent_height);
	void (*LocalSound)(void *player, int32_t soundindex, float volume);

	// version 4: rigid bodies, in Quake units; angles as an alias model's
	int32_t (*PhysAddBox)(const float *origin, const float *angles, const float *half_size, float mass,
	                      const float *velocity, const float *angular_velocity, float bounce, float friction);
	void (*PhysRemove)(int32_t body);
	int32_t (*PhysGetState)(int32_t body, float *origin, float *angles, float *velocity, int32_t *asleep);
	void (*PhysImpulse)(int32_t body, const float *point, const float *impulse);
	void (*PhysRadialPush)(const float *center, float radius, float strength);
	int32_t (*PhysBodyCount)();

	// version 5: an alias model's bounds, for sizing a body to its model
	int32_t (*ModelBounds)(const char *name, float *mins, float *maxs);

	// version 6: text floating at a point (damage numbers), drawn by OpenTech2's clients: player a client
	// number (0-based) or -1 for everyone who can see it; style a name from its world text styles
	void (*WorldText)(int32_t player, const float *origin, const char *text, const char *style);
	void (*Explosion)(const float *origin, int32_t type, int32_t color, float scale); // version 7
};

struct ot2_server_ext_t
{
	int32_t version;
	void (*SetImport)(const ot2_server_import_t *import);
};

// q2rpg: true when OpenTech2 gave us physics and g_physics is on
bool OT2_HasPhysics();

// q2rpg: the keys screen's rebind line on OpenTech2 (its menu has the mod's own key binding
// tab, menus/keys_game.menu); nullptr on Kex, where rebinding is console only
const char *OT2_RebindHint();

// q2rpg: turns a flying entity (a gib, debris, a loot drop) into a rigid body that
// starts where it is, at its velocity and spin; false (it keeps its movetype) without physics
bool OT2_MakeRigid(edict_t *ent, float half_size, float mass, float bounce);

// q2rpg: the same with a box that isn't a cube (half each way, in the entity's own axes): a flat
// box settles on its biggest face, so a gun lies on its side
bool OT2_MakeRigidBox(edict_t *ent, const vec3_t &half, float mass, float bounce);

// q2rpg: a body the size of the entity's model (its bounds, from the engine), with the model's middle
// where the body's is, so the model rests on the floor as drawn; falls back to fallback_half when the
// model can't be read
bool OT2_MakeRigidModel(edict_t *ent, const char *model, const vec3_t &fallback_half, float mass, float bounce);

// q2rpg: where the entity's model is drawn around: its body's middle for a rigid body (a lying gun's
// origin is off to one side of it), else its origin
vec3_t OT2_Middle(const edict_t *ent);

// q2rpg: MOVETYPE_PHYSICS each frame: follows its body; false if it was freed
bool OT2_RunRigid(edict_t *ent);

// q2rpg: its body leaves the physics world (G_FreeEdict)
void OT2_RemoveBody(edict_t *ent);

// q2rpg: a shot knocks a rigid body along dir, at point (speed in units per second for a gib)
void OT2_Push(edict_t *ent, const vec3_t &point, const vec3_t &dir, float speed);

// q2rpg: an explosion pushes every rigid body near center outwards
void OT2_RadialPush(const vec3_t &center, float radius, float strength);

// q2rpg: a bullet's path shoves the loose rigid bodies it passes through (g_physics_items)
void OT2_ShotPush(const vec3_t &start, const vec3_t &end, float speed);

// q2rpg: map-placed items become rigid bodies at rest (single player and co-op, g_physics_items)
void OT2_MakeMapItemRigid(edict_t *ent);

// q2rpg: an item thrown out by Drop_Item tumbles out as a body (g_physics_items)
void OT2_MakeStockDrop(edict_t *drop);

// q2rpg: a solid prop (a barrel) as a body the size of its bbox, mass ent->mass
bool OT2_MakeRigidProp(edict_t *ent, float bounce);

// q2rpg: a player or monster walking into a prop body shoves it; true when it's a body (skip the stock push)
bool OT2_PropTouch(edict_t *self, edict_t *other);

void OT2_InitCvars();

// q2rpg: a loot drop becomes a rigid body that tumbles and lands (stock when there's no physics);
// gun: a gun's shape; still: placed loot, settles where it is
void OT2_MakeRigidDrop(edict_t *drop, bool gun, bool still = false);

// q2rpg: OpenTech2's live editing
int32_t OT2_LiveSpawnedEntity(int32_t map_index);
int32_t OT2_LiveSpawnEntity(const char *entity_text, int32_t replace, int32_t map_index);
void OT2_LiveRemoveEntity(int32_t number);

// q2rpg: net fields (OpenTech2's optech2_netfields extension, common/header/optech2_ext.h): edict members
// the engine sends to clients with each entity. Layouts must match; types as optech2_netfield_type_t.
constexpr int32_t OT2_NETFIELDS_EXT_VERSION = 1;
enum ot2_netfield_type_t : int32_t
{
	OT2_NETFIELD_INT8 = 1,
	OT2_NETFIELD_UINT8,
	OT2_NETFIELD_INT16,
	OT2_NETFIELD_UINT16,
	OT2_NETFIELD_INT32,
	OT2_NETFIELD_UINT32,
	OT2_NETFIELD_FLOAT
};

struct ot2_netfield_t
{
	const char *name;
	int32_t type;
	int32_t offset;
};

struct ot2_netfields_ext_t
{
	int32_t version;
	int32_t num_fields;
	const ot2_netfield_t *fields;
};

// q2rpg: every frame, each entity's net fields: its effect shader (elements, a corpse dissolving) and a
// monster's bars. A corpse that has dissolved is freed.
// Returns true when it freed the entity (skip the rest of its frame).
bool OT2_UpdateNetFields(edict_t *ent);

// q2rpg: true when OpenTech2 draws the elements on monsters (its effect shaders), so the coloured shells stay off
bool OT2_EffectShaders();

// q2rpg: floating text at pos (OpenTech2's world text: exact damage numbers, one per hit, hidden behind walls);
// to: that player only, nullptr for everyone who can see it. False without OpenTech2 (use the stats instead).
bool OT2_WorldText(const edict_t *to, const vec3_t &pos, const char *text, const char *style);

// q2rpg: an explosion of temp entity type in a colour (0xRRGGBB, 0 fire's own) and size, on OpenTech2 (it sends
// the plain temp entity to other clients itself); false when the engine hasn't it (write the temp entity)
bool OT2_Explosion(const vec3_t &pos, int32_t type, int32_t color, float scale);

// q2rpg: OpenTech2's client effects extension (optech2_fx, version 13): the mod hands every effect back to the
// engine, and gets the engine's calls for reading other entities' net fields (the monster bars). The import
// table mirrors optech2_fx_import_t: 30 entries the mod doesn't use, then the ones it does.
constexpr int32_t OT2_FX_EXT_VERSION = 13;

union ot2_netvalue_t
{
	int32_t i;
	uint32_t u;
	float f;
};

struct ot2_fx_import_t
{
	int32_t version;
	void *unused[30]; // Printf ... CvarString
	int32_t (*NetFieldIndex)(const char *name);
	int32_t (*EntityNetField)(int32_t entnum, int32_t field, ot2_netvalue_t *current, ot2_netvalue_t *prev);
	int32_t (*EntityCount)();
	int32_t (*EntityBox)(int32_t entnum, float *origin, float *mins, float *maxs);
	void *ProjectToScreen;
	void *LoadFile;
	void *FreeFile;
	int32_t (*WorldVisible)(const float *from, const float *to); // version 13
};

#include "cg_optech2.h" // q2rpg: the client game's part (monster bars)
