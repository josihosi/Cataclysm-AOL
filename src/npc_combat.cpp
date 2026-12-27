#include "npc_combat.h"

#include <algorithm>
#include <memory>
#include <tuple>
#include <utility>

#include "avatar.h"
#include "character.h"
#include "creature.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "game.h"
#include "map.h"
#include "mapdata.h"
#include "npc.h"
#include "npc_arbitration.h"
#include "npc_combat_probe.h"
#include "npc_tactics.h"
#include "options.h"
#include "pathfinding.h"
#include "type_id.h"
#include "vpart_position.h"

static const efftype_id effect_npc_flee_player( "npc_flee_player" );
static const efftype_id effect_npc_run_away( "npc_run_away" );

static const json_character_flag json_flag_CANNOT_ATTACK( "CANNOT_ATTACK" );
static const json_character_flag json_flag_CANNOT_MOVE( "CANNOT_MOVE" );
static const json_character_flag json_flag_GRAB( "GRAB" );

npc_combat_probe::scope::scope( counts *sink ) : previous( active )
{
    active = sink;
}

npc_combat_probe::scope::~scope()
{
    active = previous;
}

namespace
{
thread_local npc_combat_budget *loaded_budget = nullptr;

npc_local_combat &combat_for( npc &who )
{
    if( !who.local_combat ) {
        who.local_combat = std::make_unique<npc_local_combat>();
    }
    return *who.local_combat;
}

// A changed *adjacent* exit can wake a refused plan. Distant edits and
// hidden actors cannot. Body interference is retried separately.
unsigned exits( const npc &who )
{
    map &here = get_map();
    unsigned result = 0;
    for( const auto &p : here.points_in_radius( who.pos_bub(), 1 ) ) {
        result <<= 1;
        if( p != who.pos_bub() && who.sees( here, p ) && who.can_move_to( p, true ) &&
            !who.path_avoids( p, true ) && !here.veh_at( p ) ) {
            ++result;
        }
    }
    return result;
}

void defer( npc &who )
{
    if( npc_combat_probe::active ) {
        ++npc_combat_probe::active->deferred;
    }
    who.move_pause();
}
} // namespace

npc_combat_budget::npc_combat_budget() : previous( loaded_budget )
{
    loaded_budget = this;
    using requests = std::vector<std::pair<time_point, character_id>>;
    requests routes_due;
    requests positions_due;
    for( const npc &who : g->all_npcs() ) {
        if( !who.local_combat ) {
            continue;
        }
        const auto queue = [&]( requests & due, const npc_local_combat::ticket & ticket ) {
            if( ticket.last_request == calendar::turn - 1_turns &&
                ticket.waiting_since != calendar::before_time_starts ) {
                due.emplace_back( ticket.waiting_since, who.getID() );
            }
        };
        queue( routes_due, who.local_combat->route );
        queue( positions_due, who.local_combat->position );
    }
    const auto grant = []( requests & due, pool & tickets ) {
        std::sort( due.begin(), due.end() );
        for( const auto &entry : due ) {
            if( tickets.available == 0 ) {
                break;
            }
            tickets.reserved.push_back( entry.second );
            --tickets.available;
        }
    };
    grant( routes_due, routes );
    grant( positions_due, positions );
}

npc_combat_budget::~npc_combat_budget()
{
    loaded_budget = previous;
}

bool npc_combat_budget::request( npc &who, work kind )
{
    npc_local_combat &local = combat_for( who );
    npc_local_combat::ticket &state = kind == work::route ? local.route : local.position;
    if( state.served == calendar::turn ) {
        return false;
    }
    if( loaded_budget ) {
        pool &selected = kind == work::route ? loaded_budget->routes : loaded_budget->positions;
        auto &tickets = selected.reserved;
        const auto granted = std::find( tickets.begin(), tickets.end(), who.getID() );
        if( granted != tickets.end() ) {
            tickets.erase( granted );
        } else if( selected.available > 0 ) {
            --selected.available;
        } else {
            if( state.last_request < calendar::turn - 1_turns ||
                state.waiting_since == calendar::before_time_starts ) {
                state.waiting_since = calendar::turn;
            }
            state.last_request = calendar::turn;
            return false;
        }
    }
    state.waiting_since = calendar::before_time_starts;
    state.served = calendar::turn;
    return true;
}

bool npc_local_combat::unassigned_combatant( const npc &who )
{
    return who.mission == NPC_MISSION_NULL &&
           !who.is_player_ally() && !who.is_stationary() && !who.get_guard_post() &&
           !who.assigned_camp && !who.has_omt_destination() && !who.goto_to_this_pos &&
           !who.activity && !who.has_destination() && !who.has_destination_activity() &&
           !who.in_vehicle && !who.is_mounted() && !who.is_hallucination() &&
           !who.rules.has_flag( ally_rule::forbid_engage ) &&
           who.rules.engagement != combat_engagement::NO_MOVE &&
           who.rules.engagement != combat_engagement::FREE_FIRE &&
           !who.has_flag( json_flag_CANNOT_MOVE ) &&
           !who.has_flag( json_flag_CANNOT_ATTACK ) &&
           !who.has_effect( effect_npc_run_away ) &&
           !who.has_effect( effect_npc_flee_player ) &&
           who.is_active() && !who.has_active_operation_duty();
}

bool npc_local_combat::independent( const npc &who )
{
    return who.get_attitude() == NPCATT_KILL && unassigned_combatant( who ) &&
           !who.duty_incapacitated() && who.hp_percentage() > 30;
}

bool npc_local_combat::can_position( const npc &who )
{
    if( who.has_active_llm_action_status() || who.has_ai_sound_alerts() ||
        who.rules.has_flag( ally_rule::hold_the_line ) ) {
        return false;
    }
    if( !who.is_player_ally() ) {
        return independent( who );
    }
    const Character &leader = get_player_character();
    return who.get_attitude() == NPCATT_FOLLOW && who.can_follow_player_now() &&
           who.sees( get_map(), leader ) &&
           rl_dist( who.pos_bub(), leader.pos_bub() ) <= who.desired_follow_radius() &&
           who.rules.engagement == combat_engagement::ALL &&
           !who.rules.has_flag( ally_rule::forbid_engage ) &&
           who.mission == NPC_MISSION_NULL && !who.is_stationary() && !who.get_guard_post() &&
           !who.assigned_camp && !who.has_omt_destination() && !who.goto_to_this_pos &&
           !who.activity && !who.has_destination() && !who.has_destination_activity() &&
           !who.in_vehicle && !who.is_mounted() && !who.is_hallucination() &&
           !who.has_effect( effect_npc_run_away ) && !who.has_effect( effect_npc_flee_player ) &&
           who.is_active() && !who.duty_incapacitated() && !who.has_active_operation_duty();
}

bool npc_local_combat::legal_step( const npc &who, const tripoint_bub_ms &p )
{
    map &here = get_map();
    if( p == who.pos_bub() || p.z() != who.posz() || !here.inbounds( p ) ||
        !who.sees( here, p ) || !here.passable( p ) || here.move_cost( p ) > 2 ||
        !who.can_move_to( p, true ) || who.path_avoids( p, true ) || here.veh_at( p ) ||
        who.is_no_go_position( here.get_abs( p ) ) ||
        ( who.is_player_ally() &&
          rl_dist( p, get_player_character().pos_bub() ) > who.desired_follow_radius() ) ) {
        return false;
    }
    const Creature *occupant = get_creature_tracker().creature_at( p );
    return !occupant || !who.sees( here, *occupant );
}

namespace
{
// Use the character's existing low-stamina activity threshold. Estimate
// ordinary walking to contact, one defensive step, and one swing. The
// physical owners still decide the actual cost (including encumbrance).
bool ready_to_press( npc &who, const Creature &foe )
{
    const int stamina = who.get_stamina();
    const int capacity = who.get_stamina_max();
    if( stamina >= capacity / 2 ) {
        if( who.local_combat ) {
            who.local_combat->recovering = false;
        }
        return true;
    }
    const int range = rl_dist( who.pos_bub(), foe.pos_bub() );
    if( range <= 1 ) {
        return true;
    }
    npc_local_combat &local = combat_for( who );
    const int move = std::max( 1, who.run_cost( 100, false ) *
                               get_option<int>( "PLAYER_BASE_STAMINA_BURN_RATE" ) / 100 );
    const int swing = -who.get_total_melee_stamina_cost();
    const int reserve = capacity / 3 + swing + move * range;
    // A small recovery band prevents one-step stop/start oscillation.
    local.recovering = stamina < reserve + ( local.recovering ? capacity / 20 : 0 );
    return !local.recovering;
}

bool follows_in_view( const npc &who, const Creature &foe )
{
    return who.is_player_ally() && get_avatar().follower_ids.count( who.getID() ) &&
           !who.is_dead() && !who.in_sleep_state() && !who.has_flag( json_flag_CANNOT_ATTACK ) &&
           npc_local_combat::can_position( who ) && who.sees( get_map(), foe ) &&
           who.attitude_to( foe ) == Creature::Attitude::HOSTILE;
}

bool observed_stride( const npc &other, const npc &who, const Creature &foe )
{
    if( !other.local_combat || !other.local_combat->stride || other.path.empty() ) {
        return false;
    }
    const auto &step = *other.local_combat->stride;
    map &here = get_map();
    return step.when <= calendar::turn && step.when + 2_turns > calendar::turn &&
           step.leader == get_avatar().getID() && step.target.lock().get() == &foe &&
           step.where == foe.pos_abs() && step.from == other.pos_abs() &&
           step.next == here.get_abs( other.path.front() ) && other.current_target() == &foe &&
           std::find( step.witnesses.begin(), step.witnesses.end(), who.getID() ) != step.witnesses.end() &&
           who.sees( here, other.path.front() ) && npc_local_combat::legal_step( other, other.path.front() );
}
} // namespace

void npc_local_combat::melee_step( npc &who, const Creature &foe )
{
    if( who.local_combat ) {
        who.local_combat->stride.reset();
    }
    if( who.current_target() == &foe &&
        ( who.get_stamina() < who.get_stamina_max() / 2 ||
          ( who.local_combat && who.local_combat->recovering ) ) &&
        can_position( who ) && !ready_to_press( who, foe ) ) {
        defer( who );
        return;
    }
    if( who.path.empty() || who.current_target() != &foe || !follows_in_view( who, foe ) ) {
        who.move_to_next();
        return;
    }
    map &here = get_map();
    const tripoint_bub_ms origin = who.pos_bub();
    const tripoint_bub_ms step = who.path.front();
    // The alternate stride already checks the close-follow radius. Keep
    // the ordinary approach inside it too, before a distant distraction
    // pulls the last defender away. Adjacent attacks never need a stride.
    if( who.rules.has_flag( ally_rule::follow_close ) &&
        rl_dist( step, get_player_character().pos_bub() ) > who.desired_follow_radius() ) {
        who.path.clear();
        who.move_pause();
        return;
    }
    const tripoint_bub_ms forward = step + ( step - origin );
    const bool continuing = who.path.size() > 2 && who.path[1] == forward;
    std::array<character_id, 2> peers{};
    std::array<tripoint_bub_ms, 2> claimed{};
    size_t count = 0;
    size_t claims = 0;
    int inspected = 0;
    // Use the ordinary friend cache. Only witnesses to this movement
    // may infer a continuation, and only on a straight, paid stride.
    for( const auto &weak : who.get_cached_friends() ) {
        if( ++inspected > 8 || count == peers.size() ) {
            break;
        }
        const auto contact = weak.lock();
        const npc *other = contact ? contact->as_npc() : nullptr;
        if( !other || other == &who || !who.sees( here, *other ) ||
            !other->sees( here, who ) || !follows_in_view( *other, foe ) ) {
            continue;
        }
        peers[count++] = other->getID();
        if( observed_stride( *other, who, foe ) ) {
            claimed[claims++] = other->path.front();
        }
    }
    const auto taken = [&]( const tripoint_bub_ms & square ) {
        return std::find( claimed.begin(), claimed.begin() + claims, square ) != claimed.begin() + claims;
    };
    // A grabbed player may need repeated movement inputs to break free.
    // Keep the square they came from clear if an equally useful approach
    // exists. A diagonal attacker alone cannot tell us their way back.
    const Character &leader = get_player_character();
    // Leave room to reverse when we first turn across the leader's
    // path without gaining ground. A straight stride along an open
    // flank already keeps the way back clear.
    if( who.rules.has_flag( ally_rule::follow_close ) && who.local_combat &&
        who.local_combat->stepped == calendar::turn - 1_turns &&
        who.local_combat->previous_step != who.pos_abs() - ( step - origin ) &&
        leader.is_adjacent( &who, false ) && leader.is_adjacent( &foe, false ) &&
        leader.pos_bub() - origin == foe.pos_bub() - leader.pos_bub() &&
        rl_dist( step, foe.pos_bub() ) >= rl_dist( origin, foe.pos_bub() ) &&
        rl_dist( step, leader.pos_bub() ) == 1 ) {
        who.move_pause();
        return;
    }
    const bool claimed_step = taken( step );
    const bool clear_lane = !claimed_step && who.rules.has_flag( ally_rule::follow_close ) &&
                            who.local_combat &&
                            who.local_combat->leader_seen == calendar::turn &&
                            who.local_combat->leader_at == leader.pos_abs() &&
                            who.local_combat->leader_step != point::zero &&
                            step == leader.pos_bub() - who.local_combat->leader_step &&
                            rl_dist( leader.pos_bub(), foe.pos_bub() ) == 1 &&
                            leader.has_flag( json_flag_GRAB );
    if( ( claimed_step || clear_lane ) &&
        npc_combat_budget::request( who, npc_combat_budget::work::position ) ) {
        if( claimed_step && npc_combat_probe::active ) {
            ++npc_combat_probe::active->claims;
        }
        using candidate = std::tuple<int, int, tripoint_bub_ms>;
        std::optional<candidate> best;
        const int distance = rl_dist( origin, foe.pos_bub() );
        const int planned_cost = clear_lane ? here.combined_movecost( origin, step ) : 0;
        const int planned_range = rl_dist( step, foe.pos_bub() );
        for( const auto &p : here.points_in_radius( origin, 1 ) ) {
            if( p == origin ) {
                continue;
            }
            if( npc_combat_probe::active ) {
                ++npc_combat_probe::active->positions;
            }
            const int remaining = rl_dist( p, foe.pos_bub() );
            // After passing one corner of the leader, keep going along
            // that side if the planned route would only sidestep as well.
            const bool along = clear_lane && remaining == distance && remaining == planned_range &&
                               who.local_combat && who.local_combat->stepped == calendar::turn - 1_turns &&
                               who.local_combat->previous_step == who.pos_abs() - ( p - origin );
            if( ( remaining >= distance && !along ) || taken( p ) || !legal_step( who, p ) ) {
                continue;
            }
            const int cost = here.combined_movecost( origin, p );
            if( clear_lane && ( p == step || remaining > planned_range || cost > planned_cost ) ) {
                continue;
            }
            const candidate option( remaining, cost, p );
            if( !best || option < *best ) {
                best = option;
            }
        }
        if( best ) {
            const tripoint_bub_ms alternate = std::get<2>( *best );
            who.move_to( alternate, true );
            if( who.pos_bub() == alternate ) {
                who.path.clear();
            }
            return;
        }
    }
    const int moves = who.get_moves();
    who.move_to_next();
    if( continuing && count && who.get_moves() < moves && who.pos_bub() == step &&
        !who.path.empty() && who.path.front() == forward && !taken( forward ) &&
        who.current_target() == &foe && !who.is_dead() && who.is_active() && legal_step( who, forward ) ) {
        combat_for( who ).stride = advance{ get_avatar().getID(), who.get_ai_target(), foe.pos_abs(),
                                            who.pos_abs(), here.get_abs( forward ), calendar::turn, peers };
    }
}

bool npc_local_combat::eligible( const npc &who, const Creature &foe )
{
    return foe.as_character() && !foe.is_dead_state() && foe.posz() == who.posz() &&
           rl_dist( who.pos_bub(), foe.pos_bub() ) <= 12 &&
           who.attitude_to( foe ) == Creature::Attitude::HOSTILE &&
           who.sees( get_map(), foe ) && independent( who );
}

void npc_local_combat::retire_path( npc &who )
{
    if( !who.path.empty() && endpoint == get_map().get_abs( who.path.back() ) ) {
        who.path.clear();
    }
    pursuing = character_id();
    endpoint = tripoint_abs_ms::invalid;
}

void npc_local_combat::reset( npc &who )
{
    if( who.local_combat ) {
        who.local_combat->retire_path( who );
        who.local_combat.reset();
    }
}

void npc_local_combat::watch_barrier( npc &who, const tripoint_bub_ms &where )
{
    npc_local_combat &local = combat_for( who );
    local.barrier = get_map().get_abs( where );
    local.barrier_threat = calendar::turn;
}

bool npc_local_combat::breach_risk( const npc &who ) const
{
    return barrier != tripoint_abs_ms::invalid && barrier_threat <= calendar::turn &&
           barrier_threat + 4_turns >= calendar::turn &&
           rl_dist( who.pos_abs(), barrier ) <= rest_watch_radius;
}

void npc_local_combat::hear_impact( npc &who, const tripoint_bub_ms &where, bool damaged )
{
    const map &here = get_map();
    if( who.get_attitude() != NPCATT_FOLLOW || !who.rules.has_flag( ally_rule::allow_pulp ) ||
        who.posz() != where.z() || rl_dist( who.pos_bub(), where ) > rest_watch_radius ||
        here.passable( where ) || here.veh_at( where ) || who.is_hallucination() ||
        !who.sees( here, where ) ) {
        return;
    }
    // A cracking opening can be visible even with the attacker out of
    // sight. A harmless blow on an old dent does not establish danger.
    if( damaged && here.get_map_damage( where ) > 0 &&
        here.has_flag( ter_furn_flag::TFLAG_TRANSPARENT, where ) ) {
        watch_barrier( who, where );
        return;
    }
    if( who.local_combat && who.local_combat->breach_risk( who ) ) {
        const auto opening = here.get_bub( who.local_combat->barrier );
        if( rl_dist( opening, where ) == 1 && here.impassable( opening ) &&
            here.get_map_damage( opening ) > 0 && who.sees( here, opening ) ) {
            who.local_combat->barrier_threat = calendar::turn;
        }
    }
}

void npc_local_combat::see_leader( npc &who, const Character &leader )
{
    npc_local_combat &local = combat_for( who );
    const auto at = leader.pos_abs();
    if( local.leader_seen == calendar::turn && local.leader_at == at ) {
        return;
    }
    const bool continuous = local.leader_seen == calendar::turn ||
                            local.leader_seen == calendar::turn - 1_turns;
    // A follower can spend the next turn paying for a real step.
    // Two sightings of the same square can still support a stop.
    // A missed assessment that actually lost sight clears leader_seen.
    const bool paid_step = local.leader_seen == calendar::turn - 2_turns &&
                           local.stepped == local.leader_seen;
    if( ( !continuous && !paid_step ) || at != local.leader_at ) {
        local.leader_since = calendar::turn;
    }
    // Keep the observed entry direction while a visible grab pins the
    // leader in place. A gap in sightings always invalidates it.
    if( !continuous || at != local.leader_at || !leader.has_flag( json_flag_GRAB ) ) {
        const bool adjacent = continuous && at.z() == local.leader_at.z() &&
                              rl_dist( at, local.leader_at ) == 1;
        local.leader_step = adjacent ? ( at - local.leader_at ).xy().raw() : point::zero;
        if( !continuous || at != local.leader_at ) {
            // The avatar receives the next speed grant after the NPCs act.
            local.leader_recovery = adjacent && leader.get_moves() <= -leader.get_speed() ?
                                    calendar::turn + 1_turns : calendar::before_time_starts;
        }
    }
    local.leader_at = at;
    local.leader_seen = calendar::turn;
}

void npc_local_combat::observe( npc &who, const Creature *foe )
{
    if( who.local_combat && who.local_combat->stride &&
        ( !foe || who.local_combat->stride->target.lock().get() != foe ) ) {
        who.local_combat->stride.reset();
    }
    if( !foe || !eligible( who, *foe ) ) {
        if( who.local_combat && who.local_combat->seen ) {
            who.local_combat->retire_path( who );
            who.local_combat->seen.reset();
        }
        return;
    }
    npc_local_combat &state = combat_for( who );
    const character_id id = foe->as_character()->getID();
    const int range = rl_dist( who.pos_bub(), foe->pos_bub() );
    if( !state.seen || state.seen->id != id || state.seen->checks > 0 ||
        calendar::turn > state.seen->when + 4_turns ) {
        state.retire_path( who );
        state.seen = observation{ id, foe->pos_abs(), calendar::turn, range };
        return;
    }
    observation &last = *state.seen;
    if( range < last.range ) {
        last.losing_ground = 0;
        last.watch = calendar::before_time_starts;
    } else if( last.paid_step && last.where != foe->pos_abs() && last.when != calendar::turn ) {
        if( ++last.losing_ground >= 3 ) {
            last.watch = calendar::turn + 4_turns;
            last.losing_ground = 0;
            state.retire_path( who );
        }
    }
    last.where = foe->pos_abs();
    last.when = calendar::turn;
    last.range = range;
    last.paid_step = false;
}

bool npc_local_combat::review_loss( npc &who )
{
    if( !who.local_combat || !who.local_combat->seen ) {
        return false;
    }
    npc_local_combat &state = *who.local_combat;
    state.retire_path( who );
    const observation &last = *state.seen;
    if( !independent( who ) || who.has_ai_sound_alerts() || last.where.z() != who.posz() ||
        calendar::turn > last.when + 4_turns || calendar::turn < last.when ||
        !get_map().inbounds( last.where ) ||
        ( who.has_active_faction_alarm() && ( who.faction_alarm->source_id != who.getID() ||
                who.faction_alarm->received_attack.value_or( false ) ) ) ) {
        state.seen.reset();
        return false;
    }
    return true;
}

void npc_local_combat::investigate( npc &who )
{
    if( !review_loss( who ) ) {
        who.move_pause();
        return;
    }
    npc_local_combat &state = *who.local_combat;
    observation &last = *state.seen;
    map &here = get_map();
    const tripoint_bub_ms goal = here.get_bub( last.where );
    if( who.sees( here, goal ) || last.checks >= 2 || last.watch > calendar::turn ) {
        // The last place has been checked or we are disengaging. A clear
        // square is no evidence about the current position of a hidden body.
        state.seen.reset();
        who.move_pause();
        return;
    }
    if( last.checked == calendar::turn ) {
        who.move_pause();
        return;
    }
    const tripoint_bub_ms origin = who.pos_bub();
    const auto rank = [&]( const tripoint_bub_ms & p ) {
        return std::make_tuple( square_dist( p, goal ), manhattan_dist( p.xy().raw(), goal.xy().raw() ),
                                here.move_cost( p ), p );
    };
    tripoint_bub_ms best = origin;
    for( const tripoint_bub_ms &p : here.points_in_radius( origin, 1 ) ) {
        if( p == origin || square_dist( p, goal ) >= square_dist( origin, goal ) ||
            !who.sees( here, p ) || !here.passable( p ) || !who.can_move_to( p, true ) ||
            who.path_avoids( p, true ) || here.veh_at( p ) || who.is_no_go_position( here.get_abs( p ) ) ) {
            continue;
        }
        const Creature *occupant = get_creature_tracker().creature_at( p );
        if( occupant && who.sees( here, *occupant ) ) {
            continue;
        }
        if( rank( p ) < rank( best ) ) {
            best = p;
        }
    }
    if( best == origin ) {
        state.seen.reset();
        who.move_pause();
        return;
    }
    ++last.checks;
    last.checked = calendar::turn;
    if( npc_combat_probe::active ) {
        ++npc_combat_probe::active->searches;
    }
    who.move_to( best, true );
}

void npc_local_combat::approach( npc &who, const Character &foe )
{
    if( !eligible( who, foe ) || who.current_target() != &foe || who.is_adjacent( &foe, true ) ) {
        who.move_pause();
        return;
    }
    npc_local_combat &state = combat_for( who );
    map &here = get_map();
    const tripoint_abs_ms origin = who.pos_abs();
    const tripoint_abs_ms goal = foe.pos_abs();
    const character_id subject = foe.getID();
    if( !ready_to_press( who, foe ) ||
        ( state.seen && state.seen->id == subject && state.seen->watch > calendar::turn ) ) {
        defer( who );
        return;
    }
    const pathfinding_target destination = pathfinding_target::adjacent( foe.pos_bub() );
    auto &refusals = state.refusals;
    const std::array<refusal, 4>::iterator refused = std::find_if( refusals.begin(), refusals.end(),
    [&]( const refusal & r ) {
        return r.subject == subject && r.origin == origin && r.goal == goal;
    } );
    if( refused != refusals.end() && calendar::turn < refused->retry &&
        refused->edges == exits( who ) ) {
        defer( who );
        return;
    }

    const auto avoid = [&]( const tripoint_bub_ms & p ) {
        if( p.z() != origin.z() || who.path_avoids( p, true ) || here.veh_at( p ) ) {
            return true;
        }
        const Creature *occupant = get_creature_tracker().creature_at( p );
        return occupant && occupant != &foe && occupant != &who && who.sees( here, *occupant );
    };
    const auto usable = [&]( const std::vector<tripoint_bub_ms> &path ) {
        return !path.empty() && destination.contains( path.back() ) &&
               path.back() != foe.pos_bub() && !avoid( path.front() ) &&
               who.can_move_to( path.front(), true );
    };
    if( state.pursuing == subject && !who.path.empty() &&
        state.endpoint == here.get_abs( who.path.back() ) && usable( who.path ) ) {
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->reused;
        }
    } else {
        if( !npc_combat_budget::request( who, npc_combat_budget::work::route ) ) {
            defer( who );
            return;
        }
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->approach;
        }
        pathfinding_settings settings = who.get_pathfinding_settings( true );
        settings.allow_climb_stairs = false;
        settings.climb_cost = 0;
        settings.allow_unlock_doors = false;
        settings.allow_open_doors = !who.rules.has_flag( ally_rule::avoid_doors );
        settings.max_dist = std::min( settings.max_dist, 12 );
        settings.max_length = std::min( settings.max_length, 48 );
        // A* exempts every goal tile from avoid(). On the last step this
        // can repeatedly select a visible companion standing between us
        // and the enemy. Route through an ordinary, passable center so all
        // approach squares compete under the same exclusions, then stop
        // short. Keep adjacent goals for enemies on inaccessible terrain.
        const bool final_step = square_dist( who.pos_bub(), foe.pos_bub() ) == 2 &&
                                here.passable( foe.pos_bub() ) && !here.veh_at( foe.pos_bub() );
        const pathfinding_target target = final_step ? pathfinding_target::point( foe.pos_bub() ) :
                                          destination;
        auto route = here.route( who.pos_bub(), target, settings, avoid );
        // The straight-line shortcut can also include the occupied center.
        if( !route.empty() && route.back() == foe.pos_bub() ) {
            route.pop_back();
        }
        if( !usable( route ) ) {
            const unsigned mask = exits( who );
            const std::array<refusal, 4>::iterator slot = refused == refusals.end() ?
                    std::min_element( refusals.begin(), refusals.end(),
            []( const refusal & a, const refusal & b ) {
                return a.retry < b.retry;
            } ) : refused;
            const int failed = refused != refusals.end() && refused->edges == mask ?
                               std::min( 3, refused->failures + 1 ) : 1;
            *slot = { subject, origin, goal, mask, failed, calendar::turn + ( 1 << failed ) * 1_turns };
            who.move_pause();
            return;
        }
        state.pursuing = subject;
        state.endpoint = here.get_abs( route.back() );
        who.path = std::move( route );
    }
    if( refused != refusals.end() ) {
        *refused = {};
    }

    npc_tactics::skirt_window( who, foe.pos_bub() );
    const tripoint_bub_ms step = who.path.front();
    const int before = who.get_moves();
    who.move_to( step, true );
    if( who.pos_bub() == step ) {
        if( !who.path.empty() && who.path.front() == step ) {
            who.path.erase( who.path.begin() );
        }
        if( who.local_combat && who.local_combat->seen && who.get_moves() < before ) {
            who.local_combat->seen->paid_step = true;
        }
    }
    if( who.get_moves() == before && before > 0 && who.is_active() && !who.is_dead() ) {
        who.move_pause();
    }
}
