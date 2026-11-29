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

// q2rpg: OpenTech2's name for the server extension ("optech2_server")
OT2_EXPORT void *OPtech2_GetExtension(const char *name)
{
	if (name && !strcmp(name, "optech2_server"))
		return (void *)&ot2_server_extension;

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

bool OT2_MakeRigidBox(edict_t *ent, const vec3_t &half, float mass, float bounce)
{
	if (!ent || !OT2_HasPhysics())
		return false;

	int32_t body = ot2_import->PhysAddBox(&ent->s.origin[0], &ent->s.angles[0], &half[0], mass,
	                                      &ent->velocity[0], &ent->avelocity[0], bounce, 0.8f);

	if (!body)
		return false;

	OT2_RemoveBody(ent);
	ent->loot_phys_body = body;
	ent->movetype = MOVETYPE_PHYSICS;
	return true;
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

	if (!ot2_import || !ot2_import->PhysGetState ||
	    !ot2_import->PhysGetState(ent->loot_phys_body, &ent->s.origin[0], &ent->s.angles[0], &ent->velocity[0],
	                              &asleep))
	{
		// q2rpg: its body is gone (a save was loaded, physics turned off): a new one where it
		// lies, else the stock toss
		ent->loot_phys_body = 0;
		ent->velocity = {};
		ent->avelocity = {};

		if (!OT2_MakeRigid(ent, 4.f, 20.f, 0.2f))
			ent->movetype = MOVETYPE_TOSS;

		return true;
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
