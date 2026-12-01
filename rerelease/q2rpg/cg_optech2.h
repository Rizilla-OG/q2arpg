// q2rpg: the client game's OpenTech2 extras (g_optech2.cpp), without the server game's headers.
#pragma once

#include "../q_vec3.h"

// q2rpg: a monster bar to draw (OT2_CG_MonsterBars)
struct ot2_bar_t
{
	vec3_t top;  // just over its head
	int32_t bar; // its loot_bar net field (g_optech2.cpp)
	float fade;  // 1 within 1024 units, fading out to 1280
};

// q2rpg: the client game's monster bars on OpenTech2: every monster within 1280 units of eye that can be seen
// (or is after a player), up to max; -1 when the engine doesn't send them (Kex: use the one-target stats bar).
int32_t OT2_CG_MonsterBars(const vec3_t &eye, ot2_bar_t *out, int32_t max);
