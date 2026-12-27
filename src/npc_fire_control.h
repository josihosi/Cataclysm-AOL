#pragma once
#ifndef CATA_SRC_NPC_FIRE_CONTROL_H
#define CATA_SRC_NPC_FIRE_CONTROL_H

#include "coordinates.h"
#include "projectile_obstacle.h"

class item;
class npc;
class Creature;

namespace npc_fire
{
enum class lane { clear, stopped, uncertain, unsupported, special, bystander };
struct assessment {
    lane result;
    tripoint_bub_ms at;
    // Only populated for a clear line to the supplied, identified target.
    double exposed = 0.0;
};

// Inspect the nominal line. A clear result never guarantees a hit.
assessment inspect( const npc &shooter, const item &gun, const tripoint_bub_ms &from,
                    const tripoint_bub_ms &to, int speed = firearm_projectile_speed,
                    const Creature *identified = nullptr );
// One paid step after the present shot was refused. Never grants a shot.
bool reposition( npc &shooter, const item &gun, const tripoint_bub_ms &target,
                 const assessment &blocked );
} // namespace npc_fire

#endif // CATA_SRC_NPC_FIRE_CONTROL_H
