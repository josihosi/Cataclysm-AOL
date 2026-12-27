#pragma once
#ifndef CATA_SRC_NPC_COMBAT_H
#define CATA_SRC_NPC_COMBAT_H

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "calendar.h"
#include "character_id.h"
#include "coordinates.h"
#include "memory_fast.h"
#include "npc_fire_control.h"
#include "string_id.h"
#include "type_id.h"

class Character;
class Creature;
class npc;

namespace npc_tactics
{
struct plan;
}

// Only local evidence and bookkeeping. The sole movement plan remains npc::path.
struct npc_local_combat {
    struct refusal {
        character_id subject;
        tripoint_abs_ms origin;
        tripoint_abs_ms goal;
        unsigned edges = 0;
        int failures = 0;
        time_point retry = calendar::before_time_starts;
    };
    // An interrupted resident retains the strategic goal in npc::goal.
    // Only the failed search key and retry time belong to local review.
    struct camp_delay {
        tripoint_abs_omt origin;
        tripoint_abs_omt goal;
        unsigned edges;
        int failures;
        time_point retry;
    };
    std::optional<camp_delay> camp;
    std::array<refusal, 4> refusals = {};
    struct ticket {
        time_point served = calendar::before_time_starts;
        time_point waiting_since = calendar::before_time_starts;
        time_point last_request = calendar::before_time_starts;
    };
    ticket route;
    ticket position;
    time_point shifted = calendar::before_time_starts;
    // A failed search for a different firing square. Never a cached
    // verdict about shooting from the current square.
    struct firing_delay {
        tripoint_abs_ms origin;
        tripoint_abs_ms target;
        tripoint_abs_ms blocker;
        npc_fire::lane reason;
        itype_id gun;
        itype_id ammunition;
        int failures;
        time_point retry;
    };
    std::optional<firing_delay> blocked_shot;
    character_id pursuing;
    tripoint_abs_ms endpoint = tripoint_abs_ms::invalid;

    // One firsthand visual observation. No tracker pointer, remote route,
    // inferred direction, or refresh from a sound or relayed alarm.
    struct observation {
        character_id id;
        tripoint_abs_ms where;
        time_point when;
        int range;
        int checks = 0;
        time_point checked = calendar::before_time_starts;
        int losing_ground = 0;
        bool paid_step = false;
        time_point watch = calendar::before_time_starts;
    };
    std::optional<observation> seen;

    // One observed step, never a remote attack order or a second path.
    // The issuing NPC owns it until it moves, changes intent or unloads.
    struct advance {
        character_id leader;
        weak_ptr_fast<Creature> target;
        tripoint_abs_ms where;
        tripoint_abs_ms from;
        tripoint_abs_ms next;
        time_point when;
        std::array<character_id, 2> witnesses;
    };
    std::optional<advance> stride;
    // Loaded bodies share only intent. Never serialized or used to resolve attacks.
    std::shared_ptr<npc_tactics::plan> squad;
    tripoint_abs_ms previous_step = tripoint_abs_ms::invalid;
    time_point stepped = calendar::before_time_starts;
    bool recovering = false;

    // Loss of sight clears time and velocity. An ordered regroup may still
    // use the last observed square on the first missed assessment. Never saved.
    tripoint_abs_ms leader_at = tripoint_abs_ms::invalid;
    time_point leader_seen = calendar::before_time_starts;
    // First sight at the current square, independent of entry direction.
    time_point leader_since = calendar::before_time_starts;
    // An observed step can consume the leader's next turn as well.
    time_point leader_recovery = calendar::before_time_starts;
    point leader_step = point::zero;
    // Keep only this follower's last unobstructed views. Reacquire
    // after a load or loss of sight. Never keep a creature alive.
    struct sighting {
        weak_ptr_fast<Creature> subject;
        tripoint_abs_ms at;
        bool closing;
    };
    struct approach_sample {
        std::vector<sighting> visible;
        tripoint_abs_ms at;
        time_point when;
        int nearest;
        bool closing;
        bool shooter;
    };
    std::optional<approach_sample> approach_seen;
    // A warning can interrupt optional work. It conveys no target,
    // movement permission or knowledge of what is behind the obstacle.
    tripoint_abs_ms barrier = tripoint_abs_ms::invalid;
    time_point barrier_threat = calendar::before_time_starts;
    bool breach_risk( const npc &who ) const;
    static void watch_barrier( npc &who, const tripoint_bub_ms &where );
    static void hear_impact( npc &who, const tripoint_bub_ms &where, bool damaged );

    static void see_leader( npc &who, const Character &leader );
    static void melee_step( npc &who, const Creature &foe );

    void retire_path( npc &who );
    static void reset( npc &who );
    static void observe( npc &who, const Creature *foe );
    static bool review_loss( npc &who );
    static void investigate( npc &who );
    static bool can_position( const npc &who );
    static bool legal_step( const npc &who, const tripoint_bub_ms &p );
    static bool unassigned_combatant( const npc &who );
    static bool independent( const npc &who );
    static bool eligible( const npc &who, const Creature &foe );
    static void approach( npc &who, const Character &foe );
};

// Reserve the next pass's first probes for actors which actually requested
// and missed one. Never reorder actors or run an extra perception pass.
class npc_combat_budget
{
    public:
        npc_combat_budget();
        ~npc_combat_budget();
        npc_combat_budget( const npc_combat_budget & ) = delete;
        npc_combat_budget &operator=( const npc_combat_budget & ) = delete;
        enum class work { route, position };
        static bool request( npc &who, work kind );
    private:
        npc_combat_budget *previous;
        struct pool {
            std::vector<character_id> reserved;
            int available = 8;
        };
        pool routes;
        pool positions;
};

#endif // CATA_SRC_NPC_COMBAT_H
