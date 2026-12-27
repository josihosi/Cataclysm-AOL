#pragma once
#ifndef CATA_SRC_CREATURE_COVER_H
#define CATA_SRC_CREATURE_COVER_H

class Creature;
enum class move_mode_type : int;

inline constexpr int minimum_sight_coverage = 30;

// Height in terrain coverage units. Preview a posture without changing the body.
int cover_profile_for( const Creature &body, move_mode_type posture );

#endif // CATA_SRC_CREATURE_COVER_H
