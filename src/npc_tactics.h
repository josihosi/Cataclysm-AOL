#pragma once
#ifndef CATA_SRC_NPC_TACTICS_H
#define CATA_SRC_NPC_TACTICS_H

#include <memory>
#include <optional>
#include <vector>

#include "character_id.h"
#include "coordinates.h"
#include "memory_fast.h"

class Character;
class Creature;
class npc;

namespace npc_tactics
{
struct plan;
struct roster;

// Scoped to one loaded roster. No scheduler, extra appraisal, or persistent party.
class pass
{
    public:
        pass();
        ~pass();
        pass( const pass & ) = delete;
        pass &operator=( const pass & ) = delete;
    private:
        std::unique_ptr<roster> members;
        roster *previous;
};

void moved( npc &who, const tripoint_abs_ms &from );
void departed( npc &who );
void admitted( npc &who );

inline constexpr int max_contacts = 16;
inline constexpr int shooter_range = 24;
// Call only for identified personal contacts. Reports a visible gun and
// retains the nearest same-level bearing within the local horizon.
bool note_shooter( const tripoint_bub_ms &from, const Character &foe,
                   std::optional<tripoint_bub_ms> &nearest );

// Only the freshly assessed personal contacts of the acting NPC may be supplied.
// The current square means a paid hold. No suggestion leaves the native choice intact.
std::optional<tripoint_bub_ms> next_step( npc &who,
        const std::vector<weak_ptr_fast<Creature>> &contacts, bool fleeing );
// Consume one paid step or posture change only after the native lane checks.
bool before_clear_shot( npc &who, const tripoint_bub_ms &target );
// Stand only from a posture that this tactic chose.
bool recover_from_cover( npc &who, const std::vector<weak_ptr_fast<Creature>> &contacts );
bool defer_routine_work( const npc &who );
bool claimed_corpse( const npc &who, const tripoint_abs_ms &where );
bool following_leader( const npc &who, bool observing );
// A through route may wait on the friendly body using that opening.
// It never grants permission to step into the occupied square.
bool crossing_ahead( const npc &who, const tripoint_bub_ms &door );
void closing_behind( const npc &who );
void following_route( const npc &who );
bool leave_open( const npc &who, const tripoint_bub_ms &door );
bool can_screen( const npc &who );
// May change only the first step of an existing local approach.
void skirt_window( npc &who, const tripoint_bub_ms &bearing );

struct assignment {
    character_id leader;
    int generation;
    const char *role;
    tripoint_abs_ms rally;
    tripoint_abs_ms destination;
    tripoint_abs_ms reservation;
};
std::optional<assignment> current_assignment( const npc &who );
} // namespace npc_tactics

#endif // CATA_SRC_NPC_TACTICS_H
