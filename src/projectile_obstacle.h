#pragma once
#ifndef CATA_SRC_PROJECTILE_OBSTACLE_H
#define CATA_SRC_PROJECTILE_OBSTACLE_H

#include <cstddef>
#include <set>
#include <vector>

#include "coordinates.h"
#include "type_id.h"

class Creature;
class map;
struct damage_instance;
struct map_data_common_t;

inline constexpr int firearm_projectile_speed = 1000;

// Shared read-only inputs. Only the projectile owner rolls interception,
// applies damage or changes the map.
bool projectile_can_penetrate( int speed, const std::set<ammo_effect_str_id> &effects );
const map_data_common_t *projectile_obstacle( const map &here, const tripoint_bub_ms &p );

struct projectile_exposure {
    // A shoot entry or vehicle owns its own intersection and penetration.
    // Neither gets an extra silhouette roll. Invalid input grants no protection.
    enum class obstacle { unknown, clear, barrier, solid, shoot, vehicle };
    obstacle kind = obstacle::unknown;
    tripoint_bub_ms approach;
    const map_data_common_t *material = nullptr;
    int profile = 0;
    int covered = 0;
    tripoint_bub_ms ledge;
    size_t ledge_offset = 0; // Steps back from the target along the supplied path.
    int ledge_cover = 0;
    // A nonpenetrating projectile must leave this tile passable as well.
    bool requires_break = false;

    double exposed_fraction() const;
    // Include a native shoot entry's chance of stopping this impact completely.
    // Assumes the supplied impact reaches the approach square unchanged.
    double estimated_hit_fraction( const damage_instance &impact, bool laser ) const;
};

// Use the caller's incoming path up to path[index], including for proposed positions.
// No perception, occupant lookup, ray cast, RNG or persistent cache. O(1) on one level.
projectile_exposure projectile_exposure_at( const map &here, const tripoint_bub_ms &source,
        const Creature &body, const std::vector<tripoint_bub_ms> &path, size_t index,
        const Creature *shooter, bool can_penetrate );

#endif // CATA_SRC_PROJECTILE_OBSTACLE_H
