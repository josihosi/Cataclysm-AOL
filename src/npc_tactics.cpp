#include "npc_tactics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>

#include "avatar.h"
#include "bandit_live_world_probe.h"
#include "calendar.h"
#include "character_id.h"
#include "creature_cover.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "game.h"
#include "game_constants.h"
#include "item.h"
#include "line.h"
#include "map.h"
#include "mapdata.h"
#include "monster.h"
#include "move_mode.h"
#include "npc.h"
#include "npc_combat.h"
#include "npc_combat_probe.h"
#include "npc_fire_control.h"
#include "omdata.h"
#include "overmapbuffer.h"
#include "projectile_obstacle.h"
#include "trap.h"
#include "type_id.h"
#include "vpart_position.h"

namespace npc_tactics
{
namespace probe = bandit_live_world_probe;

static const activity_id ACT_PULP( "ACT_PULP" );
static const efftype_id effect_all_fours( "all_fours" );
static const efftype_id effect_npc_run_away( "npc_run_away" );
static const move_mode_id move_mode_crouch( "crouch" );
static const move_mode_id move_mode_prone( "prone" );
static const move_mode_id move_mode_walk( "walk" );
static const json_character_flag json_flag_CANNOT_ATTACK( "CANNOT_ATTACK" );
static const json_character_flag json_flag_GRAB( "GRAB" );
static const trait_id trait_NPC_STASIS( "NPC_STASIS" );

constexpr int join_range = 10;
constexpr int leave_range = 14;
constexpr int max_members = 4;
constexpr int max_neighbors = 24;
constexpr int horizon = 6;
constexpr int rally_radius = 4;

enum class role { cover, advance, screen, recover };

struct slot {
    character_id id;
    role task = role::advance;
    time_point separated = calendar::before_time_starts;
    tripoint_abs_ms destination = tripoint_abs_ms::invalid;
    tripoint_abs_ms reserved = tripoint_abs_ms::invalid;
    time_point expires = calendar::before_time_starts;
    int start_range = 0;
    time_point engaged = calendar::before_time_starts;
    tripoint_abs_ms origin = tripoint_abs_ms::invalid;
    int rounds = 0;
    bool closing = false;
};

// All long-lived references are IDs and absolute friendly coordinates. A warning
// says a member is engaged, never where to find (or fire at) its opponent.
struct plan {
    std::vector<slot> team;
    int generation = 0;
    time_point reviewed = calendar::before_time_starts;
    time_point suspended = calendar::before_time_starts;
    time_point alert = calendar::before_time_starts;
    time_point withdrawal = calendar::before_time_starts;
    tripoint_abs_ms rally = tripoint_abs_ms::invalid;

    slot *find( character_id id ) {
        for( slot &s : team ) {
            if( s.id == id ) {
                return &s;
            }
        }
        return nullptr;
    }
};

struct danger {
    tripoint_bub_ms at;
    int speed;
    bool shooter;
};

bool note_shooter( const tripoint_bub_ms &from, const Character &foe,
                   std::optional<tripoint_bub_ms> &nearest )
{
    const auto weapon = foe.get_wielded_item();
    if( !weapon || !weapon->is_gun() ) {
        return false;
    }
    const auto p = foe.pos_bub();
    const int d = rl_dist( from, p );
    if( from.z() == p.z() && d <= shooter_range && ( !nearest || d < rl_dist( from, *nearest ) ) ) {
        nearest = p;
    }
    return true;
}

// Built only from this opportunity's personal sightings. A retreat order carries
// its destination across a wall, but this list never crosses the member boundary.
struct view {
    explicit view( const npc &who, const std::vector<weak_ptr_fast<Creature>> &contacts ) {
        int remaining = max_contacts;
        for( const auto &weak : contacts ) {
            if( remaining-- == 0 ) {
                break;
            }
            const auto body = weak.lock();
            if( !body || body->is_dead_state() || body->posz() != who.posz() ) {
                continue;
            }
            const auto p = body->pos_bub();
            const int d = rl_dist( who.pos_bub(), p );
            const auto human = body->as_character();
            if( human && !who.sees( get_map(), *human ) ) {
                continue;
            }
            const bool gun = human && note_shooter( who.pos_bub(), *human, shooter );
            if( d > ( gun ? shooter_range : 14 ) ) {
                continue;
            }
            threats.push_back( { p, std::clamp( body->get_speed(), 40, 200 ), gun } );
            if( !gun ) {
                nearest = std::min( nearest, d );
                crowd += d <= 12;
            }
        }
    }
    std::vector<danger> threats;
    std::optional<tripoint_bub_ms> shooter;
    int nearest = 99;
    int crowd = 0;
};

// The sentry check below needs to know when its own square or
// the assigned post is unsafe. Do not lose a close pursuer solely
// because it appeared late in the guard's personal contact list.
static view post_view( const npc &who, const std::vector<weak_ptr_fast<Creature>> &contacts,
                       const tripoint_bub_ms &post )
{
    const auto near = [&]( const weak_ptr_fast<Creature> &weak ) {
        const auto body = weak.lock();
        return body && body->posz() == who.posz() &&
               ( rl_dist( who.pos_bub(), body->pos_bub() ) <= 2 ||
                 rl_dist( post, body->pos_bub() ) <= 2 );
    };
    if( contacts.size() <= max_contacts ) {
        return view( who, contacts );
    }
    const auto limit = contacts.begin() + max_contacts;
    auto threat = std::find_if( limit, contacts.end(), near );
    if( threat == contacts.end() ) {
        return view( who, contacts );
    }
    // Preserve known characters and their firing lines. Spend at
    // most the normal number of slots and leave the cache untouched.
    std::vector<weak_ptr_fast<Creature>> local( contacts.begin(), limit );
    for( auto i = local.rbegin(); i != local.rend() && threat != contacts.end(); ++i ) {
        const auto body = i->lock();
        if( !body || ( !body->as_character() && !near( *i ) ) ) {
            *i = *threat;
            threat = std::find_if( threat + 1, contacts.end(), near );
        }
    }
    return view( who, local );
}

// One opportunity, never a cached firing authorization. Only the matching
// native attack may spend this actor's position allowance after lane checks.
struct pending_cover {
    character_id actor;
    int decision;
    tripoint_bub_ms target;
    view contacts;
    std::optional<move_mode_id> posture;
};

struct pending_close {
    character_id actor;
    tripoint_abs_ms door;
    tripoint_abs_ms exit;
};

struct roster {
    std::vector<pending_close> closing;
    std::optional<pending_cover> pending;
    std::map<character_id, npc *> bodies;
    std::unordered_map<tripoint_abs_ms, npc *> occupied;
    std::map<character_id, std::shared_ptr<plan>> groups;
    std::unordered_map<tripoint_abs_sm, std::vector<npc *>> cells;
    int examined = 0;
    int truncated = 0;
    int evaluations = 0;
    int reused = 0;
    int denied = 0;
    int reservations = 0;
    int conflicts = 0;
    int corridors = 0;
    int endpoints = 0;

    void vacate( const npc &who, const tripoint_abs_ms &p ) {
        const auto it = occupied.find( p );
        if( it != occupied.end() && it->second == &who ) {
            occupied.erase( it );
        }
    }

    npc *get( character_id id ) const {
        const auto it = bodies.find( id );
        return it == bodies.end() ? nullptr : it->second;
    }
};

static thread_local roster *active = nullptr;

static npc_local_combat &local( npc &who )
{
    if( !who.local_combat ) {
        who.local_combat = std::make_unique<npc_local_combat>();
    }
    return *who.local_combat;
}

static bool unassigned( const npc &who )
{
    const auto attitude = who.get_attitude();
    return who.mission == NPC_MISSION_NULL &&
           ( attitude == NPCATT_NULL || attitude == NPCATT_KILL || attitude == NPCATT_FLEE_TEMP ) &&
           !who.is_dead() && !who.in_sleep_state() && !get_avatar().follower_ids.count( who.getID() ) &&
           !who.has_flag( json_flag_CANNOT_ATTACK ) && !who.has_trait( trait_NPC_STASIS ) &&
           !who.in_vehicle && !who.is_mounted() && !who.is_hallucination() && !who.is_fake() &&
           !who.is_stationary( true ) && !who.get_guard_post() && !who.assigned_camp &&
           !who.has_companion_mission() && !who.has_omt_destination() && !who.goto_to_this_pos &&
           !who.has_destination() && !who.has_destination_activity() &&
           ( !who.activity || who.activity.id() == ACT_PULP ) &&
           !who.rules.has_flag( ally_rule::hold_the_line ) &&
           !who.rules.has_flag( ally_rule::forbid_engage ) &&
           who.rules.engagement != combat_engagement::NO_MOVE &&
           who.rules.engagement != combat_engagement::NONE &&
           !who.has_active_llm_action_status() && !who.get_bandit_live_world_projection_lease().present &&
           !who.has_active_operation_duty();
}

static bool available( const npc &who )
{
    return !who.duty_incapacitated() && unassigned( who );
}

static bool compatible( const npc &a, const npc &b )
{
    return a.posz() == b.posz() && a.is_ally( b ) && b.is_ally( a ) &&
           a.is_player_ally() == b.is_player_ally() &&
           a.attitude_to( b ) == Creature::Attitude::FRIENDLY &&
           b.attitude_to( a ) == Creature::Attitude::FRIENDLY;
}

static bool armed( const npc &who )
{
    const auto gun = who.get_wielded_item();
    return gun && gun->is_gun() && gun->ammo_sufficient( &who ) &&
           who.rules.has_flag( ally_rule::use_guns );
}

static void record( const plan &group, const char *event,
                    const char *reason = "loaded friendly cooperation" )
{
    if( !probe::transition_events_enabled() ) {
        return;
    }
    probe::transition_event row;
    row.domain = "npc_tactics";
    row.transition = event;
    row.outcome = "committed";
    row.reason = reason;
    row.generation = group.generation;
    row.turn = to_turn<int>( calendar::turn );
    for( const slot &s : group.team ) {
        row.actor_ids.push_back( s.id.get_value() );
    }
    if( group.rally != tripoint_abs_ms::invalid ) {
        row.absolute_position = group.rally.to_string();
    }
    probe::record_transition_event( std::move( row ) );
}

static void assign_roles( plan &group )
{
    ++active->evaluations;
    ++group.generation;
    group.reviewed = calendar::turn;
    // Keep an able gunner in place while the others can still close or flank.
    bool covered = false;
    for( slot &s : group.team ) {
        s.destination = tripoint_abs_ms::invalid;
        const npc &who = *active->get( s.id );
        const bool tired = who.get_stamina() < who.get_stamina_max() / 3 || who.hp_percentage() < 45;
        if( tired || s.separated != calendar::before_time_starts ) {
            s.task = role::recover;
        } else if( !covered && armed( who ) ) {
            s.task = role::cover;
            covered = true;
        } else {
            s.task = role::advance;
        }
    }
}

static void form_groups()
{
    struct applicant {
        npc *actor;
        int remaining = max_neighbors;
    };
    std::vector<applicant> free;
    std::vector<size_t> incumbent;
    for( const auto &entry : active->bodies ) {
        npc &who = *entry.second;
        // A brief knockdown releases every role and reservation. Keep just
        // the association dormant, so the others don't elect a new leader
        // on every stun tick. Orders, death and departure bypass this grace.
        if( who.local_combat && who.local_combat->squad ) {
            plan &group = *who.local_combat->squad;
            npc *lead = active->get( group.team.front().id );
            if( lead && lead->local_combat && lead->local_combat->squad.get() == &group &&
                lead->duty_incapacitated() && unassigned( *lead ) &&
                who.mem_combat.panic < 30 && unassigned( who ) &&
                ( lead == &who || compatible( who, *lead ) ) ) {
                if( group.suspended == calendar::before_time_starts ) {
                    group.suspended = calendar::turn;
                    for( slot &s : group.team ) {
                        s.reserved = tripoint_abs_ms::invalid;
                    }
                }
                if( calendar::turn < group.suspended + 3_turns ) {
                    continue;
                }
            }
        }
        if( !available( who ) || who.mem_combat.panic >= 30 ) {
            if( who.local_combat ) {
                const auto &prior = who.local_combat->squad;
                if( prior && prior->team.front().id == who.getID() && probe::transition_events_enabled() ) {
                    // Report the reason at roster preparation. At the end of the
                    // turn the former leader may already have recovered or died.
                    record( *prior, "squad_leader_released", who.duty_incapacitated() ?
                            "incapacitated" : who.mem_combat.panic >= 30 ? "panic" : "duty" );
                }
                who.local_combat->squad.reset();
            }
            continue;
        }
        active->cells[project_to<coords::sm>( who.pos_abs() )].push_back( &who );
        if( who.local_combat && who.local_combat->squad &&
            who.local_combat->squad->team.front().id == entry.first ) {
            incumbent.push_back( free.size() );
        }
        free.push_back( { &who } );
    }
    // Existing groups have first claim. An arriving lower ID cannot displace
    // an eligible leader. Never alter the scheduler's own iteration order.
    const auto retain = [&]( const std::shared_ptr<plan> &group, applicant &candidate_lead ) {
        npc &lead = *candidate_lead.actor;
        group->suspended = calendar::before_time_starts;
        std::vector<slot> kept;
        bool changed = false;
        const auto accepts = [&]( const npc & candidate ) {
            return std::all_of( kept.begin(), kept.end(), [&]( const slot & s ) {
                return compatible( *active->get( s.id ), candidate );
            } );
        };
        for( slot s : group->team ) {
            npc *peer = active->get( s.id );
            if( !peer || !peer->local_combat || peer->local_combat->squad != group ||
                active->groups.count( s.id ) || !accepts( *peer ) ) {
                continue;
            }
            const int d = rl_dist( lead.pos_abs(), peer->pos_abs() );
            if( d > leave_range ) {
                if( s.separated == calendar::before_time_starts ) {
                    s.separated = calendar::turn;
                    changed = true;
                }
                if( d > 2 * leave_range || calendar::turn >= s.separated + 3_turns ) {
                    continue;
                }
            } else if( s.separated != calendar::before_time_starts ) {
                s.separated = calendar::before_time_starts;
                changed = true;
            }
            kept.push_back( s );
        }
        if( kept.empty() ) {
            kept.push_back( { lead.getID() } );
        }
        changed |= kept.size() != group->team.size();
        const auto center = project_to<coords::sm>( lead.pos_abs() );
        // An incumbent who fails to recruit still pays for that scan.
        int &budget = candidate_lead.remaining;
        // A submap is wider than the join radius. Only the nine neighboring
        // cells on the same level can contribute, even on a crowded map.
        for( const point &dir : {
                 point::zero, point::north, point::east, point::south, point::west,
                 point::north_east, point::south_east, point::south_west, point::north_west
             } ) {
            if( kept.size() == max_members || budget == 0 || group->rally != tripoint_abs_ms::invalid ) {
                break;
            }
            const auto cell = active->cells.find( center + dir );
            if( cell == active->cells.end() ) {
                continue;
            }
            const auto &peers = cell->second;
            // In a packed cell, always starting at the lowest ID starves
            // everyone behind the first 24, even after those actors group up.
            // Bodies were inserted in stable ID order.
            auto next = peers.begin();
            if( peers.size() > max_neighbors ) {
                next = std::upper_bound( peers.begin(), peers.end(), lead.getID(),
                []( character_id id, const npc * candidate ) {
                    return id < candidate->getID();
                } );
            }
            for( size_t i = 0; i < peers.size(); ++i ) {
                if( kept.size() == max_members || budget == 0 ) {
                    break;
                }
                if( next == peers.end() ) {
                    next = peers.begin();
                }
                npc *peer = *next++;
                --budget;
                ++active->examined;
                if( peer == &lead || active->groups.count( peer->getID() ) ||
                    ( peer->local_combat && peer->local_combat->squad ) ||
                    rl_dist( lead.pos_abs(), peer->pos_abs() ) > join_range || !accepts( *peer ) ) {
                    continue;
                }
                kept.push_back( { peer->getID() } );
                changed = true;
            }
        }
        active->truncated += budget == 0;
        if( kept.size() < 2 ) {
            return;
        }
        group->team = std::move( kept );
        for( const slot &s : group->team ) {
            active->groups[s.id] = group;
            local( *active->get( s.id ) ).squad = group;
        }
        if( changed ) {
            if( group->rally == tripoint_abs_ms::invalid ) {
                assign_roles( *group );
            }
            record( *group, "squad_formed" );
        }
    };
    for( const size_t index : incumbent ) {
        applicant &lead = free[index];
        const auto group = lead.actor->local_combat->squad;
        retain( group, lead );
    }
    for( const applicant &entry : free ) {
        npc *who = entry.actor;
        if( !active->groups.count( who->getID() ) && who->local_combat ) {
            who->local_combat->squad.reset();
        }
    }
    for( applicant &entry : free ) {
        if( entry.remaining && !active->groups.count( entry.actor->getID() ) ) {
            retain( std::make_shared<plan>(), entry );
        }
    }
}

pass::pass() : members( std::make_unique<roster>() ), previous( active )
{
    active = members.get();
    for( npc &who : g->all_npcs() ) {
        admitted( who );
    }
    if( active->bodies.size() > 1 ) {
        form_groups();
        // Only the exact occupancy index is live during execution. Join
        // decisions are frozen until the next roster preparation.
        active->cells.clear();
    } else if( !active->bodies.empty() && active->bodies.begin()->second->local_combat ) {
        active->bodies.begin()->second->local_combat->squad.reset();
    }
}

static void check_rally( plan &group );
static plan *group_for( const npc &who );

pass::~pass()
{
    // Test arrival after all funded actions, including extra actions by
    // faster members. Nobody gets a second role during this interval.
    for( const auto &entry : members->groups ) {
        plan &group = *entry.second;
        if( entry.first != group.team.front().id ) {
            continue;
        }
        if( group.rally != tripoint_abs_ms::invalid ) {
            if( group_for( *members->get( entry.first ) ) ) {
                check_rally( group );
            }
        } else if( probe::transition_events_enabled() ) {
            bool held = false;
            bool advanced = false;
            for( const slot &s : group.team ) {
                const npc *actor = members->get( s.id );
                if( !actor || !available( *actor ) ) {
                    held = false;
                    break;
                }
                if( s.engaged != calendar::turn ) {
                    continue;
                }
                held |= s.task == role::cover && s.origin == actor->pos_abs() &&
                        ( actor->current_target() || ( actor->get_wielded_item() &&
                                                       actor->get_wielded_item()->ammo_remaining() < s.rounds ) );
                advanced |= s.task == role::advance && s.closing && s.origin != actor->pos_abs() &&
                            actor->pos_abs() == s.reserved;
            }
            if( held && advanced ) {
                record( group, "squad_hold_advance" );
            }
        }
    }
    if( probe::transition_events_enabled() && !members->groups.empty() ) {
        int engaged = 0;
        int idle = 0;
        int oldest = 0;
        for( const auto &entry : members->groups ) {
            const plan &group = *entry.second;
            if( entry.first == group.team.front().id ) {
                if( group.alert >= calendar::turn || group.rally != tripoint_abs_ms::invalid ) {
                    ++engaged;
                } else {
                    ++idle;
                }
            }
            const npc *actor = members->get( entry.first );
            if( actor && actor->local_combat ) {
                const auto &ticket = actor->local_combat->position;
                if( ticket.last_request == calendar::turn &&
                    ticket.waiting_since != calendar::before_time_starts ) {
                    oldest = std::max( oldest, 1 + to_turns<int>( calendar::turn - ticket.waiting_since ) );
                }
            }
        }
        probe::transition_event row;
        row.domain = "npc_tactics";
        row.transition = "tactics_work";
        row.turn = to_turn<int>( calendar::turn );
        row.work_reads = members->examined;
        row.work_callbacks = members->evaluations;
        row.reason = "reuse=" + std::to_string( members->reused ) +
                     " reservations=" + std::to_string( members->reservations ) +
                     " conflicts=" + std::to_string( members->conflicts ) +
                     " corridors=" + std::to_string( members->corridors ) +
                     " endpoints=" + std::to_string( members->endpoints ) +
                     " engaged=" + std::to_string( engaged ) +
                     " idle=" + std::to_string( idle ) +
                     " oldest_wait=" + std::to_string( oldest ) +
                     " denied=" + std::to_string( members->denied ) +
                     " truncated=" + std::to_string( members->truncated );
        probe::record_transition_event( std::move( row ) );
    }
    active = previous;
}

void admitted( npc &who )
{
    if( active && !who.is_dead() ) {
        active->bodies.emplace( who.getID(), &who );
        active->occupied[who.pos_abs()] = &who;
    }
}

void departed( npc &who )
{
    if( active && active->get( who.getID() ) == &who ) {
        active->vacate( who, who.pos_abs() );
        active->bodies.erase( who.getID() );
        active->groups.erase( who.getID() );
    }
    if( who.local_combat ) {
        const auto &prior = who.local_combat->squad;
        if( prior && prior->team.front().id == who.getID() && who.is_dead() ) {
            // Death can precede roster preparation in the same interval.
            // A plain unload must never count as a death or a handoff.
            record( *prior, "squad_leader_released", "death" );
        }
        who.local_combat->squad.reset();
    }
}

void moved( npc &who, const tripoint_abs_ms &from )
{
    if( active && active->get( who.getID() ) == &who ) {
        active->vacate( who, from );
        active->occupied[who.pos_abs()] = &who;
        if( who.local_combat || who.get_attitude() == NPCATT_FOLLOW ) {
            npc_local_combat &memory = local( who );
            memory.previous_step = from;
            memory.stepped = calendar::turn;
        }
    }
}

// Only a live, ordinary Follow route speaks for a party member. Neither a
// nearby bystander nor an old path after reassignment can hold an opening.
static bool in_file( const npc &who )
{
    return !who.path.empty() && following_leader( who, false ) &&
           !who.duty_incapacitated() && !who.in_sleep_state() && !who.is_dead_state() &&
           get_avatar().follower_ids.count( who.getID() ) &&
           ( who.get_committed_goal() == "follow_player" ||
             ( who.get_committed_goal().empty() && who.path.back() == get_avatar().pos_bub() ) );
}

bool crossing_ahead( const npc &who, const tripoint_bub_ms &door )
{
    if( !active ) {
        return false;
    }
    map &here = get_map();
    const auto it = active->occupied.find( here.get_abs( door ) );
    if( it == active->occupied.end() || it->second == &who || !here.ter( door ).obj().close ||
        here.veh_at( door ) || who.path_avoids( door, true ) ) {
        return false;
    }
    const npc &front = *it->second;
    if( !in_file( front ) || !who.sees( here, front ) || front.current_target() ) {
        return false;
    }
    // A recovering actor may not have replanned since the player moved.
    // Only its own view can establish that a short route still needs to move.
    const int radius = front.desired_follow_radius();
    if( static_cast<int>( front.path.size() ) <= radius &&
        ( rl_dist( door, get_avatar().pos_bub() ) <= radius || !front.sees( here, get_avatar() ) ) ) {
        return false;
    }
    const auto &next = front.path.front();
    return next.z() == door.z() && rl_dist( door, next ) == 1 &&
           here.passable( next ) && !front.path_avoids( next, true ) &&
           rl_dist( next, front.path.back() ) < rl_dist( door, front.path.back() ) &&
           rl_dist( who.pos_bub(), next ) > rl_dist( who.pos_bub(), door );
}

static bool leave_for_route( const npc &who, const tripoint_bub_ms &door, const npc *later )
{
    map &here = get_map();
    const avatar &leader = get_avatar();
    if( !leader.follower_ids.count( who.getID() ) || !here.ter( door ).obj().close ) {
        return false;
    }
    // Project on the normal of a framed opening, including diagonal exits.
    point out = ( who.pos_bub() - door ).xy().raw();
    if( here.impassable( door + point::north ) && here.impassable( door + point::south ) ) {
        out.y = 0;
    } else if( here.impassable( door + point::west ) && here.impassable( door + point::east ) ) {
        out.x = 0;
    }
    const auto side = [&]( const tripoint_bub_ms &p ) {
        return out.x * ( p.x() - door.x() ) + out.y * ( p.y() - door.y() );
    };
    // A follower sent to a different square is meant to leave the player
    // behind. The leader's position cannot reverse that explicit route.
    if( !later && who.has_player_activity() && !who.goto_to_this_pos &&
        side( leader.pos_bub() ) < 0 && who.sees( here, leader ) ) {
        return true;
    }
    if( !active ) {
        return false;
    }
    // Only inspect the committed prefix, never solve a path for somebody else.
    const auto through = [&]( const npc *peer ) {
        if( !peer || peer == &who || !in_file( *peer ) || side( peer->pos_bub() ) >= 0 ||
            side( peer->path.back() ) <= 0 ) {
            return false;
        }
        tripoint_bub_ms from = peer->pos_bub();
        for( const tripoint_bub_ms &p : peer->path ) {
            if( p.z() != door.z() || rl_dist( from, p ) != 1 || !here.inbounds( p ) ||
                !here.passable( p ) || peer->path_avoids( p, true ) ) {
                break;
            }
            if( from == door && side( p ) > 0 ) {
                return true;
            }
            from = p;
        }
        return false;
    };
    if( later ) {
        return through( later );
    }
    return std::any_of( leader.follower_ids.begin(), leader.follower_ids.end(),
    [&]( character_id id ) {
        return through( active->get( id ) );
    } );
}

bool leave_open( const npc &who, const tripoint_bub_ms &door )
{
    return leave_for_route( who, door, nullptr );
}

// Only an automatic close just started during this pass can be superseded.
// A later actor can acquire its route after an earlier one has moved, e.g.
// on load or when a post is released. Do not predict anyone else's plan.
void closing_behind( const npc &who )
{
    if( active && active->get( who.getID() ) == &who && !who.activity.coords.empty() ) {
        active->closing.push_back( { who.getID(), who.activity.coords.front(), who.pos_abs() } );
    }
}

void following_route( const npc &who )
{
    if( !active || active->closing.empty() || active->get( who.getID() ) != &who ) {
        return;
    }
    static const activity_id close( "ACT_CLOSE_TILE" );
    map &here = get_map();
    for( const pending_close &job : active->closing ) {
        npc *peer = active->get( job.actor );
        if( !peer || peer->pos_abs() != job.exit || peer->activity.id() != close ||
            peer->activity.coords.empty() || peer->activity.coords.front() != job.door ||
            peer->activity.moves_left != peer->activity.moves_total || !peer->backlog.empty() ||
            peer->get_attitude() != NPCATT_ACTIVITY || peer->mission != NPC_MISSION_ACTIVITY ||
            peer->has_destination() || peer->has_destination_activity() ) {
            continue;
        }
        const tripoint_bub_ms door = here.get_bub( job.door );
        if( here.inbounds( door ) && rl_dist( peer->pos_bub(), door ) == 1 &&
            leave_for_route( *peer, door, &who ) ) {
            peer->activity.canceled( *peer );
            peer->revert_after_activity();
        }
    }
}

static plan *group_for( const npc &who )
{
    if( !active ) {
        return nullptr;
    }
    const auto it = active->groups.find( who.getID() );
    if( it == active->groups.end() ) {
        return nullptr;
    }
    plan &group = *it->second;
    for( const slot &s : group.team ) {
        const npc *peer = active->get( s.id );
        if( !peer || !peer->local_combat || peer->local_combat->squad.get() != &group ||
            !available( *peer ) || peer->mem_combat.panic >= 30 ||
            ( peer != &who && !compatible( *peer, who ) ) ) {
            return nullptr;
        }
    }
    return &group;
}

bool can_screen( const npc &who )
{
    if( !who.mem_combat.repositioning || who.mem_combat.panic != 0 || !armed( who ) ) {
        return false;
    }
    plan *group = group_for( who );
    return group && group->find( who.getID() )->task != role::recover;
}

std::optional<assignment> current_assignment( const npc &who )
{
    if( !who.local_combat || !who.local_combat->squad ) {
        return std::nullopt;
    }
    plan &group = *who.local_combat->squad;
    const slot *member = group.find( who.getID() );
    if( !member || group.suspended != calendar::before_time_starts ||
        ( active && !group_for( who ) ) ) {
        return std::nullopt;
    }
    const char *task = member->task == role::advance ? "advance" :
                       member->task == role::cover ? "cover" :
                       member->task == role::screen ? "screen" : "recover";
    return assignment{ group.team.front().id, group.generation, task, group.rally,
                       member->destination, member->expires >= calendar::turn ? member->reserved :
                       tripoint_abs_ms::invalid };
}

bool defer_routine_work( const npc &who )
{
    const plan *group = group_for( who );
    return group && ( group->alert >= calendar::turn || group->rally != tripoint_abs_ms::invalid );
}

bool claimed_corpse( const npc &who, const tripoint_abs_ms &where )
{
    const plan *group = group_for( who );
    if( !group ) {
        return false;
    }
    for( const slot &s : group->team ) {
        const npc *other = active->get( s.id );
        if( other != &who && other->pulp_location == where &&
            ( other->activity.id() == ACT_PULP || ( !other->path.empty() &&
                    get_map().get_abs( other->path.back() ) == where ) ) ) {
            return true;
        }
    }
    return false;
}

// Rank the visible approaches cheaply. A sight break can help a retreat, but
// a firing step needs a physical edge and a separate, usable outgoing lane.
static int shelter( const npc &who, const tripoint_bub_ms &source, const tripoint_bub_ms &p )
{
    if( source == p ) {
        return 0;
    }
    map &here = get_map();
    int result = 0;
    int inspected = 0;
    const clear_path_offsets offsets( ( source - p ).xy().raw() );
    bresenham( p, source, offsets.reverse_first(), 0,
    [&]( const tripoint_bub_ms & q ) {
        if( q == source || !who.sees( here, q ) ) {
            return false;
        }
        if( !here.is_transparent( q ) ) {
            result = 100;
            return false;
        }
        if( here.has_flag( ter_furn_flag::TFLAG_WINDOW, q ) ) {
            // Moving behind a transparent window on this bearing leaves the
            // approach exposed. Curtains and opaque walls break sight instead.
            result = -45;
            return false;
        }
        if( inspected == 0 ) {
            // Same level. The existing walk gives us the local approach
            // suffix. Never infer the enemy's ammunition from its inventory.
            const auto edge = projectile_exposure_at( here, source, who, { q, p }, 1, nullptr, true );
            result = std::lround( 100 * ( 1 - edge.exposed_fraction() ) );
        }
        return ++inspected < 5;
    } );
    return result;
}

static bool usable( const npc &who, const tripoint_bub_ms &p, const plan *group )
{
    map &here = get_map();
    if( !here.inbounds( p ) || !who.sees( here, p ) || !here.passable( p ) ||
        !here.has_floor_or_water( p ) || here.veh_at( p ) || who.path_avoids( p, true ) ) {
        return false;
    }
    const auto at = here.get_abs( p );
    const trap &risk = here.tr_at( p );
    if( ( !risk.is_benign() && risk.can_see( p, who ) ) || who.is_no_go_position( at ) ) {
        return false;
    }
    if( group ) {
        for( const slot &s : group->team ) {
            if( s.id != who.getID() && ( ( s.expires >= calendar::turn && s.reserved == at ) ||
                                         s.destination == at || active->get( s.id )->pos_abs() == at ) ) {
                ++active->conflicts;
                return false;
            }
        }
    }
    const auto human = active->occupied.find( at );
    if( human != active->occupied.end() && who.sees( here, *human->second ) ) {
        return false;
    }
    const auto monster = get_creature_tracker().find( at );
    return ( !monster || !who.sees( here, *monster ) ) &&
           ( get_avatar().pos_abs() != at || !who.sees( here, get_avatar() ) );
}

// On an exterior approach, avoid walking directly across a visible aperture
// facing the remaining route. A dark room or a closed curtain provides no
// observation of an occupant. Nothing here queries the far side of the pane.
static bool alongside_window( const npc &who, const tripoint_bub_ms &p,
                              const tripoint_bub_ms &bearing )
{
    map &here = get_map();
    for( const point &dir : {
             point::north, point::east, point::south, point::west
         } ) {
        if( ( bearing.x() - p.x() ) * dir.x + ( bearing.y() - p.y() ) * dir.y < 0 ) {
            continue;
        }
        const auto pane = p + dir;
        if( here.inbounds( pane ) && who.sees( here, pane ) &&
            here.has_flag( ter_furn_flag::TFLAG_WINDOW, pane ) && here.is_transparent( pane ) ) {
            return true;
        }
    }
    return false;
}

void skirt_window( npc &who, const tripoint_bub_ms &bearing )
{
    if( !active || who.path.size() < 2 || who.in_vehicle || who.is_mounted() ) {
        return;
    }
    map &here = get_map();
    const auto origin = who.pos_bub();
    const auto first = who.path.front();
    const auto next = who.path[1];
    if( first.z() != origin.z() || next.z() != origin.z() || bearing.z() != origin.z() ||
        square_dist( origin, next ) != 2 || !who.sees( here, first ) || !who.sees( here, next ) ||
        !here.is_outside( first ) || !here.passable( first ) || !here.passable( next ) ||
        !alongside_window( who, first, bearing ) ||
        !npc_combat_budget::request( who, npc_combat_budget::work::position ) ) {
        return;
    }
    // Rejoin the same route one step later. Don't change an entrance,
    // transition OMTs earlier, cross a vehicle or add a new path search.
    int best = here.combined_movecost( origin, first ) + here.combined_movecost( first, next ) + 100;
    const plan *group = group_for( who );
    for( const auto &p : here.points_in_radius( origin, 1 ) ) {
        if( p == first || square_dist( p, next ) != 1 ||
            project_to<coords::omt>( here.get_abs( p ) ) != project_to<coords::omt>( here.get_abs( first ) ) ||
            !usable( who, p, group ) || !who.can_move_to( p, true ) ||
            !here.is_outside( p ) || alongside_window( who, p, bearing ) ) {
            continue;
        }
        const int cost = here.combined_movecost( origin, p ) + here.combined_movecost( p, next );
        if( cost < best ) {
            best = cost;
            who.path.front() = p;
        }
    }
}

// Penalize the entire visible approach, including a distant mass closing on
// an apparently empty exit. Price exposure in time, not just endpoint distance.
static int pressure( const view &seen, const tripoint_bub_ms &p, int moves )
{
    int risk = 0;
    for( const danger &threat : seen.threats ) {
        const int range = rl_dist( p, threat.at );
        if( threat.shooter ) {
            // Moving away is a weak preference compared with breaking sight.
            risk += std::max( 0, 24 - range );
            continue;
        }
        const int margin = range * 100 - moves * threat.speed / 100;
        risk += std::max( 0, 1400 - margin ) / 40 + std::max( 0, 300 - margin ) / 6;
    }
    return risk;
}

static int exits( const npc &who, const tripoint_bub_ms &p, const point &dir )
{
    int count = 0;
    for( const auto &q : get_map().points_in_radius( p, 1 ) ) {
        if( ( q.x() - p.x() ) * dir.x + ( q.y() - p.y() ) * dir.y > 0 &&
            usable( who, q, nullptr ) ) {
            ++count;
        }
    }
    return count;
}

struct route {
    tripoint_bub_ms first;
    tripoint_bub_ms end;
    int score;
    int order;
    bool onward = false;
};

// Examine short visible corridors, stopping at unknown terrain. Revalidate
// the first step on every opportunity. This never writes a hidden second path.
static std::optional<route> escape( npc &who, const view &seen, const plan *group,
                                    std::optional<tripoint_bub_ms> post = std::nullopt )
{
    const tripoint_bub_ms origin = who.pos_bub();
    map &here = get_map();
    std::optional<route> best;
    const int range = who.get_stamina() < who.get_stamina_max() / 3 ? 4 : horizon;
    std::array<int, horizon> staying;
    for( int i = 0; i < range; ++i ) {
        staying[i] = pressure( seen, origin, 100 * ( i + 1 ) );
    }
    // A nearby armed leader can cover the retreat. Use only a current
    // sighting and leave the guard's actual destination untouched.
    std::optional<tripoint_bub_ms> support;
    if( post && who.is_player_ally() ) {
        const avatar &leader = get_avatar();
        if( leader.posz() == who.posz() && rl_dist( leader.pos_bub(), *post ) <= 2 * horizon &&
            who.sees( here, leader ) && !leader.in_sleep_state() && leader.is_armed() ) {
            support = leader.pos_bub();
        }
    }
    std::array<route, 8> corridors;
    int count = 0;
    for( const auto &dir : {
             point::north, point::east, point::south, point::west,
             point::north_east, point::south_east, point::south_west, point::north_west
         } ) {
        const auto first = origin + dir;
        if( !usable( who, first, group ) || !who.can_move_to( first, true ) ) {
            continue;
        }
        auto end = origin;
        int cost = 0;
        int gain = 0;
        int first_risk = 0;
        for( int i = 1; i <= range; ++i ) {
            const auto p = origin + dir * i;
            if( i > 1 && !usable( who, p, group ) ) {
                break;
            }
            const int travel = here.combined_movecost( end, p );
            cost += travel;
            const int risk = pressure( seen, p, cost );
            if( i == 1 ) {
                first_risk = risk;
            }
            gain += staying[i - 1] - risk - travel / 8;
            end = p;
        }
        if( who.local_combat && who.local_combat->stepped >= calendar::turn - 2_turns ) {
            const auto prior = who.local_combat->previous_step;
            if( prior == here.get_abs( first ) ) {
                gain -= 100;
            } else if( prior == who.pos_abs() - dir ) {
                gain += 35;
            }
        }
        if( group ) {
            for( const slot &s : group->team ) {
                gain -= 6 * rl_dist( end, active->get( s.id )->pos_bub() );
            }
        }
        // Reward a safe bend back towards the post over continuing
        // straight away. Keep the original value of every escape route,
        // including the only way out of a narrow passage.
        if( post && end != first && first_risk <= staying[0] ) {
            const auto adjacent = [&]( const danger &threat ) {
                return rl_dist( first, threat.at ) <= 1;
            };
            if( std::none_of( seen.threats.begin(), seen.threats.end(), adjacent ) ) {
                const int length = rl_dist( origin, end );
                const int away = rl_dist( origin, *post );
                const int saved = length + away - rl_dist( end, *post );
                int supported = 0;
                if( support ) {
                    supported = length + rl_dist( origin, *support ) - rl_dist( end, *support );
                }
                // Weight the step we will actually take twice as heavily
                // as a projected tile farther down this corridor.
                constexpr int tile_value = 24;
                gain += tile_value * ( 2 * ( 1 + away - rl_dist( first, *post ) ) + saved + supported );
            }
        }
        corridors[count] = { first, end, gain, count };
        ++count;
    }
    // At most three adjacent exits face forward. Even perfect shelter and
    // a favorable map hint can't rescue a corridor far behind the safest one.
    // Compare the remaining candidates in their original order on a tie.
    active->corridors += count;
    constexpr int exit_bonus = 12;
    constexpr int map_hint = 6;
    constexpr int max_shelter = 100;
    constexpr int max_bonus = 3 * exit_bonus + map_hint + max_shelter;
    std::sort( corridors.begin(), corridors.begin() + count, []( const route & a, const route & b ) {
        return a.score > b.score;
    } );
    for( int i = 0; i < count; ++i ) {
        route &candidate = corridors[i];
        int &gain = candidate.score;
        if( best && gain + max_bonus < best->score ) {
            break;
        }
        ++active->endpoints;
        const auto end = candidate.end;
        const int onward = exits( who, end, ( candidate.first - origin ).xy().raw() );
        candidate.onward = onward > 0;
        gain += onward ? exit_bonus * onward : -140;
        if( !seen.threats.empty() ) {
            const auto source = seen.shooter.value_or( seen.threats.front().at );
            const int cover = std::min( max_shelter, shelter( who, source, end ) );
            gain += cover;
            // A coarse OMT hint can break a tie between real sight breaks
            // with onward exits. Never award safety for a terrain label alone.
            if( cover > 0 && onward > 0 ) {
                const auto &omt = overmap_buffer.ter_existing( project_to<coords::omt>( here.get_abs( end ) ) );
                if( omt->is_wooded() || omt->get_travel_cost_type() == oter_travel_cost_type::structure ) {
                    gain += map_hint;
                }
            }
        }
        if( !best || gain > best->score || ( gain == best->score && candidate.order < best->order ) ) {
            best = candidate;
        }
    }
    return best;
}

static bool rally_at( plan &group, npc &who, const route &retreat )
{
    map &here = get_map();
    // A personal exit can be too far from the other flank to serve as a
    // rendezvous. Shorten it along the same checked corridor, leaving room
    // for the slowest member to struggle or fire during the twelve turns.
    const auto dir = retreat.first - who.pos_bub();
    auto meeting = retreat.end;
    const auto reachable = [&]( const tripoint_bub_ms & p ) {
        for( const slot &s : group.team ) {
            const npc &peer = *active->get( s.id );
            const bool slowed = peer.get_stamina() < peer.get_stamina_max() / 3 ||
                                peer.hp_percentage() < 45;
            const int to_region = rl_dist( peer.pos_bub(), p ) - rally_radius;
            if( to_region > ( slowed ? 7 : 10 ) ) {
                return false;
            }
        }
        return true;
    };
    while( square_dist( who.pos_bub(), meeting ) >= 4 &&
           ( ( meeting == retreat.end && !retreat.onward ) || !reachable( meeting ) ) ) {
        meeting -= dir;
    }
    if( square_dist( who.pos_bub(), meeting ) < 4 ) {
        return false;
    }
    const auto anchor = here.get_abs( meeting );
    std::vector<tripoint_abs_ms> positions;
    for( const auto &p : here.points_in_radius( meeting, 1 ) ) {
        if( usable( who, p, nullptr ) ) {
            positions.push_back( here.get_abs( p ) );
        }
    }
    if( positions.size() < group.team.size() ) {
        return false;
    }
    group.rally = anchor;
    group.withdrawal = calendar::turn;
    group.reviewed = calendar::turn;
    ++active->evaluations;
    ++group.generation;
    for( slot &s : group.team ) {
        const npc &peer = *active->get( s.id );
        s.start_range = rl_dist( peer.pos_abs(), anchor );
        s.task = armed( peer ) && peer.hp_percentage() > 50 ? role::screen : role::recover;
        const auto best = std::min_element( positions.begin(), positions.end(),
        [&]( const auto & a, const auto & b ) {
            return rl_dist( peer.pos_abs(), a ) < rl_dist( peer.pos_abs(), b );
        } );
        s.destination = *best;
        positions.erase( best );
        s.reserved = tripoint_abs_ms::invalid;
    }
    record( group, "squad_withdraw" );
    return true;
}

static void check_rally( plan &group )
{
    int closed = 0;
    bool together = true;
    for( const slot &s : group.team ) {
        const int dist = rl_dist( active->get( s.id )->pos_abs(), group.rally );
        together &= dist <= rally_radius;
        closed += dist < s.start_range;
    }
    if( together && closed >= 2 && calendar::turn > group.withdrawal ) {
        record( group, "squad_rejoined" );
    } else if( calendar::turn <= group.withdrawal + 12_turns ) {
        return;
    } else {
        record( group, "squad_rally_expired" );
    }
    group.rally = tripoint_abs_ms::invalid;
    for( slot &s : group.team ) {
        s.destination = tripoint_abs_ms::invalid;
    }
    assign_roles( group );
}

static std::optional<tripoint_bub_ms> approach( npc &who, const view &seen, const plan &group,
        const tripoint_bub_ms &goal, bool retreating )
{
    const auto origin = who.pos_bub();
    const int before = rl_dist( origin, goal );
    int best_score = 0;
    std::optional<tripoint_bub_ms> best;
    map &here = get_map();
    // Close more directly under covering pressure, only while a gunner
    // actually holds a position and hostile contact is still several steps away.
    const bool covered = !retreating && seen.nearest >= 4 &&
    std::any_of( group.team.begin(), group.team.end(), []( const slot & s ) {
        const npc &peer = *active->get( s.id );
        return s.task == role::cover && s.engaged >= calendar::turn - 1_turns &&
               s.origin == peer.pos_abs() && armed( peer );
    } );
    for( const auto &p : here.points_in_radius( origin, 1 ) ) {
        if( p == origin || !usable( who, p, &group ) || !who.can_move_to( p, true ) ) {
            continue;
        }
        const int progress = before - rl_dist( p, goal );
        const int travel = here.combined_movecost( origin, p );
        const int risk = pressure( seen, p, travel ) - pressure( seen, origin, travel );
        int score = 55 * progress - travel / 10 - risk;
        const int alignment = manhattan_dist( origin.xy().raw(), goal.xy().raw() ) -
                              manhattan_dist( p.xy().raw(), goal.xy().raw() );
        score += ( covered ? 40 : retreating ? 6 : 16 ) * alignment;
        if( seen.shooter ) {
            score += shelter( who, *seen.shooter, p );
        }
        if( who.local_combat && who.local_combat->previous_step == here.get_abs( p ) &&
            who.local_combat->stepped >= calendar::turn - 2_turns ) {
            score -= 90;
        }
        if( ( progress >= 0 || retreating ) && score > best_score ) {
            best_score = score;
            best = p;
        }
    }
    return best;
}

// Check the actual incoming bearing of the finalist and of staying put. A
// failed single-slope trial or unseen geometry cannot justify moving.
static std::optional<double> incoming_fraction( const npc &who, const tripoint_bub_ms &source,
        const tripoint_bub_ms &p )
{
    const map &here = get_map();
    if( npc_combat_probe::active ) {
        ++npc_combat_probe::active->rays;
    }
    const auto path = here.find_clear_path( source, p, true, 1 );
    if( path.empty() || path.back() != p ) {
        return std::nullopt;
    }
    for( const auto &cell : path ) {
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->cells;
        }
        if( !who.sees( here, cell ) ) {
            return std::nullopt;
        }
    }
    const auto edge = projectile_exposure_at( here, source, who, path, path.size() - 1, nullptr, true );
    if( edge.kind == projectile_exposure::obstacle::unknown ) {
        return std::nullopt;
    }
    return edge.exposed_fraction();
}

static bool cover_candidate( const npc &who, const view &seen )
{
    const Creature *foe = who.current_target();
    return seen.shooter && seen.nearest > 2 && foe && foe->posz() == who.posz() &&
           rl_dist( who.pos_bub(), *seen.shooter ) >= 3 &&
           ( !who.local_combat || who.local_combat->shifted + 3_turns <= calendar::turn ) &&
           armed( who ) && who.get_wielded_item()->gun_range( &who ) <= 32 &&
           who.sees( get_map(), *foe );
}

static std::optional<tripoint_bub_ms> firing_position( npc &who, const view &seen,
        const plan *group )
{
    const auto origin = who.pos_bub();
    const Creature *foe = who.current_target();
    const auto target = foe->pos_bub();
    const item &gun = *who.get_wielded_item();
    int best = shelter( who, *seen.shooter, origin ) + 25;
    std::optional<tripoint_bub_ms> step;
    for( const auto &p : get_map().points_in_radius( origin, 1 ) ) {
        if( p == origin ) {
            continue;
        }
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->positions;
        }
        if( !usable( who, p, group ) || !who.can_move_to( p, true ) ) {
            continue;
        }
        const int gain = shelter( who, *seen.shooter, p ) -
                         get_map().combined_movecost( origin, p ) / 12;
        if( gain > best && pressure( seen, p, 100 ) <= pressure( seen, origin, 100 ) + 5 ) {
            step = p;
            best = gain;
        }
    }
    if( !step ) {
        return std::nullopt;
    }
    // At most three optional lines on the existing position ticket. Price
    // staying as a fully exposed target for our shot (the best possible
    // return fire), so no fourth lane check can be needed to justify a move.
    const auto stay = incoming_fraction( who, *seen.shooter, origin );
    if( !stay ) {
        return std::nullopt;
    }
    const auto move = incoming_fraction( who, *seen.shooter, *step );
    if( !move || *stay <= *move ) {
        return std::nullopt;
    }
    const auto shot = npc_fire::inspect( who, gun, *step, target, firearm_projectile_speed, foe );
    const int cost = get_map().combined_movecost( origin, *step ) / 12;
    if( shot.result == npc_fire::lane::clear && shot.exposed > 0 &&
        100 * ( *stay - *move - ( 1 - shot.exposed ) ) > 25 + cost ) {
        local( who ).shifted = calendar::turn;
        return step;
    }
    return std::nullopt;
}

static tripoint_bub_ms reserve_step( slot *member, const tripoint_bub_ms &p )
{
    if( member ) {
        member->reserved = get_map().get_abs( p );
        member->expires = calendar::turn + 1_turns;
        ++active->reservations;
    }
    return p;
}

// Use the observer's adjacent sight edge, which can differ from the
// projectile path at an oblique angle. Never consult the enemy's AI or
// assume it still sees us after we have lowered our profile.
static std::optional<move_mode_id> firing_posture( const npc &who, const view &seen )
{
    if( !seen.shooter || seen.nearest <= 2 || rl_dist( who.pos_bub(), *seen.shooter ) <= 2 ||
        who.get_attitude() == NPCATT_FLEE_TEMP || who.has_effect( effect_npc_run_away ) ) {
        return std::nullopt;
    }
    const int coverage = get_map().obstacle_coverage( *seen.shooter, who.pos_bub() );
    if( coverage >= minimum_sight_coverage ) {
        for( const move_mode_id &mode : {
                 move_mode_crouch, move_mode_prone
             } ) {
            if( coverage >= cover_profile_for( who, mode->type() ) && who.can_switch_to( mode ) ) {
                return mode;
            }
        }
    }
    return std::nullopt;
}

static bool change_posture( npc &who, const move_mode_id &mode )
{
    const int cost = who.move_mode_switch_cost( who.current_movement_mode(), mode );
    if( cost <= 0 || !who.can_switch_to( mode ) ) {
        return false;
    }
    who.set_movement_mode( mode );
    // Like a player changing posture, the gunner must steady the gun again.
    who.recoil = MAX_RECOIL;
    who.mod_moves( -cost );
    if( mode != move_mode_walk ) {
        who.set_value( "npc_cover_mode", mode.str() );
    }
    return true;
}

static bool owns_posture( const npc &who )
{
    // Character values persist with move_mode across a world reload. Do not
    // save an enemy, firing authorization, or a claim on an unrelated posture.
    const auto *owned = who.maybe_get_value( "npc_cover_mode" );
    return owned && owned->str() == who.current_movement_mode().str();
}

static bool prepare_concealment( npc &who, view &seen )
{
    const Creature *target = who.current_target();
    if( !seen.shooter || !target || target->pos_bub() != *seen.shooter ||
        !( who.is_walking() || ( who.is_crouching() && owns_posture( who ) ) ) ||
        !who.enough_working_legs() || who.has_effect( effect_all_fours ) ) {
        return false;
    }
    const auto mode = firing_posture( who, seen );
    if( !mode || *mode == who.current_movement_mode() ) {
        return false;
    }
    active->pending = pending_cover{ who.getID(), who.decisions_made(),
                                     *seen.shooter, std::move( seen ), mode };
    return true;
}

bool recover_from_cover( npc &who, const std::vector<weak_ptr_fast<Creature>> &contacts )
{
    if( !owns_posture( who ) || who.duty_incapacitated() || !who.enough_working_legs() ||
        who.has_effect( effect_all_fours ) || who.in_sleep_state() || who.is_mounted() || who.in_vehicle ) {
        return false;
    }
    // A reload can leave us without an attack target. Use current personal
    // sightings, not the ammo count or a remembered enemy, to keep shelter.
    const auto gun = who.get_wielded_item();
    if( gun && gun->is_gun() && who.rules.has_flag( ally_rule::use_guns ) &&
        contacts.size() <= max_contacts && ( available( who ) ||
                ( who.is_player_ally() && npc_local_combat::can_position( who ) ) ) ) {
        const view seen( who, contacts );
        if( firing_posture( who, seen ) ) {
            return false;
        }
    }
    return change_posture( who, move_mode_walk );
}

bool before_clear_shot( npc &who, const tripoint_bub_ms &target )
{
    if( !active || !active->pending || active->pending->actor != who.getID() ||
        active->pending->decision != who.decisions_made() || active->pending->target != target ||
        !who.current_target() || who.current_target()->pos_bub() != target ) {
        return false;
    }
    pending_cover choice = std::move( *active->pending );
    active->pending.reset();
    if( choice.posture ) {
        return change_posture( who, *choice.posture );
    }
    if( !npc_combat_budget::request( who, npc_combat_budget::work::position ) ) {
        ++active->denied;
        return false;
    }
    plan *group = group_for( who );
    if( const auto step = firing_position( who, choice.contacts, group ) ) {
        reserve_step( group ? group->find( who.getID() ) : nullptr, *step );
        who.path.clear();
        who.move_to( *step, true );
        return true;
    }
    return false;
}

std::optional<tripoint_bub_ms> next_step( npc &who,
        const std::vector<weak_ptr_fast<Creature>> &contacts, bool fleeing )
{
    if( !active || ( contacts.empty() && active->groups.empty() ) ) {
        return std::nullopt;
    }
    // A sentry ordered not to engage cannot join the group or attack.
    // Give them the same short escape corridors when a visible pursuer
    // can reach them. Leave the post and all orders with the guard motor.
    if( who.mission == NPC_MISSION_GUARD_ALLY && who.get_guard_post() &&
        who.rules.engagement == combat_engagement::NO_MOVE &&
        who.rules.has_flag( ally_rule::hold_the_line ) && who.rules.has_flag( ally_rule::forbid_engage ) &&
        !who.duty_incapacitated() && !who.in_vehicle && !who.is_mounted() &&
        !who.has_active_operation_duty() && !who.has_active_llm_action_status() ) {
        const auto origin = who.pos_bub();
        const auto post = get_map().get_bub( *who.get_guard_post() );
        const view seen = post_view( who, contacts, post );
        bool unsafe_return = false;
        bool close_pursuit = false;
        bool urgent = false;
        for( const danger &threat : seen.threats ) {
            if( threat.shooter ) {
                continue;
            }
            unsafe_return |= rl_dist( post, threat.at ) <= 2;
            // A lone distant contact is insufficient to displace an ordered
            // sentry. Make room a step earlier if about to be surrounded.
            const int reach = seen.crowd >= 5 || who.mem_combat.panic > 0 ? 2 : 1;
            const int distance = rl_dist( origin, threat.at );
            if( distance <= 2 && get_map().clear_path( origin, threat.at, 2, 1, 100 ) ) {
                close_pursuit = true;
                urgent |= distance <= reach;
            }
        }
        // A straight return can step right back into the attacker. Use
        // the same exit scan for a short detour while contact is close.
        // Leave panic, injury, gunfire and mass flight with ordinary escape.
        const bool detour = origin != post && close_pursuit && !seen.shooter &&
                            seen.crowd < 5 && who.mem_combat.panic == 0 && who.hp_percentage() > 50 &&
                            ( !fleeing || who.mem_combat.repositioning );
        if( ( urgent || detour ) && npc_combat_budget::request( who, npc_combat_budget::work::position ) ) {
            const auto retreat = escape( who, seen, nullptr, detour ? std::optional( post ) : std::nullopt );
            if( retreat ) {
                const auto next = retreat->first;
                const int risk = pressure( seen, next, get_map().combined_movecost( origin, next ) );
                const int stay = pressure( seen, origin, 100 );
                const bool toward_post = rl_dist( next, post ) <= rl_dist( origin, post ) &&
                                         ( next != post || !unsafe_return );
                if( urgent ? risk < stay : risk <= stay && toward_post ) {
                    return next;
                }
            }
        }
        // Never order a return into the occupied post. With no safe
        // detour, keep immediate escape and genuine flight available.
        return !urgent && !fleeing && origin != post && ( unsafe_return || detour ) ?
               std::optional<tripoint_bub_ms>( origin ) : std::nullopt;
    }
    if( !available( who ) ) {
        // Followers keep their formation and normal orders. Only those
        // already authorized to position for a shot may duck in place.
        if( !fleeing && contacts.size() <= max_contacts && who.current_target() &&
            who.current_target()->as_character() && who.is_player_ally() && armed( who ) &&
            npc_local_combat::can_position( who ) ) {
            view seen( who, contacts );
            prepare_concealment( who, seen );
        }
        return std::nullopt;
    }
    plan *group = group_for( who );
    if( !group && !fleeing && contacts.size() < 5 && ( !armed( who ) || !who.current_target() ) ) {
        return std::nullopt;
    }
    view seen( who, contacts );
    const auto origin = who.pos_bub();
    if( seen.threats.empty() && !group ) {
        return std::nullopt;
    }
    slot *member = nullptr;
    if( group ) {
        member = group->find( who.getID() );
        if( who.current_target() && member->engaged != calendar::turn ) {
            member->engaged = calendar::turn;
            member->origin = who.pos_abs();
            member->rounds = armed( who ) ? who.get_wielded_item()->ammo_remaining() : 0;
            member->closing = false;
        }
        if( !seen.threats.empty() ) {
            if( group->alert < calendar::turn && group->rally == tripoint_abs_ms::invalid ) {
                group->withdrawal = calendar::before_time_starts;
            }
            group->alert = calendar::turn + 2_turns;
        }
        if( group->rally == tripoint_abs_ms::invalid && group->reviewed + 5_turns <= calendar::turn ) {
            assign_roles( *group );
        } else {
            ++active->reused;
        }
    }
    const bool withdrawing = group && group->rally != tripoint_abs_ms::invalid;
    const bool separated = member && member->separated != calendar::before_time_starts;
    if( group && !withdrawing && !separated && seen.threats.empty() && group->alert >= calendar::turn &&
        !fleeing && !who.current_target() && !who.has_ai_sound_alerts() ) {
        // Stay available briefly instead of starting an unrelated journey
        // after a friend calls for support. The warning supplies no target.
        return origin;
    }
    const bool crowded = seen.crowd >= 5 && seen.nearest <= 9;
    // A movement attempt while grabbed spends the opportunity struggling.
    // Leave an adjacent, identified attacker to the native defense motor.
    if( seen.nearest == 1 && who.has_flag( json_flag_GRAB ) && who.current_target() &&
        rl_dist( origin, who.current_target()->pos_bub() ) == 1 ) {
        return std::nullopt;
    }
    const bool maneuver = group && who.mem_combat.repositioning && who.mem_combat.panic == 0 &&
                          who.hp_percentage() > 50;
    // Fire between bounds while there is room. At arm's length another
    // stationary shot can let the pursuer pin or knock down the gunner.
    const bool kite = group && armed( who ) && seen.nearest <= 2 &&
                      ( seen.nearest == 1 || who.local_combat->stepped < calendar::turn - 1_turns );
    // Let a second gunner hold at its usable aimed range. The attack
    // evaluator still owns firing and finding a lane. Don't press past a
    // short withdrawal bound even with a very inaccurate gun.
    const bool advance = member && member->task == role::advance && !crowded &&
                         ( !fleeing || maneuver ) && who.current_target() && seen.nearest > 2 &&
                         !( who.is_player_ally() && who.rules.engagement == combat_engagement::FREE_FIRE ) &&
                         ( !armed( who ) || rl_dist( origin, who.current_target()->pos_bub() ) >
                           std::max( horizon, who.confident_shoot_range( *who.get_wielded_item(), 0 ) ) );
    // A discretionary move away from a distant contact can run the
    // flank out of supporting range long before the group loses it.
    // Close on a visible leader while the nearest pursuer is still beyond
    // one retreat corridor. Never redirect actual panic or a rally.
    const npc *lead = member && fleeing && maneuver && !withdrawing && !crowded &&
                      !seen.shooter && seen.nearest > horizon ?
                      active->get( group->team.front().id ) : nullptr;
    const bool drifting = lead && rl_dist( origin, lead->pos_bub() ) > horizon &&
                          who.sees( get_map(), *lead );
    const bool catch_up = drifting ||
                          ( separated && !withdrawing && !fleeing && !crowded && seen.nearest > 2 );
    const bool cover_only = !withdrawing && !crowded && !kite && !advance && !catch_up &&
                            ( !fleeing || maneuver );
    if( cover_only ) {
        // Getting low on the square just reached needs no new route or ray.
        // Leave the lateral movement cooldown and all live shot vetoes intact.
        if( !fleeing && contacts.size() <= max_contacts && armed( who ) &&
            prepare_concealment( who, seen ) ) {
            return std::nullopt;
        }
        if( !cover_candidate( who, seen ) ) {
            return std::nullopt;
        }
        // Blocked-shot recovery and proactive cover share one ticket. Where
        // recovery is available, let the mandatory live check choose its owner.
        if( npc_local_combat::can_position( who ) ) {
            active->pending = pending_cover{ who.getID(), who.decisions_made(),
                                             who.current_target()->pos_bub(), std::move( seen ), std::nullopt };
            return std::nullopt;
        }
    }
    if( member && ( member->task == role::screen || member->task == role::cover ) &&
        ( !fleeing || maneuver ) && who.current_target() && armed( who ) && seen.nearest > 2 &&
        ( withdrawing || ( crowded && group->withdrawal != calendar::before_time_starts ) ) &&
        who.local_combat->stepped == calendar::turn - 1_turns ) {
        // Between bounds the screen can spend a real opportunity attacking.
        // The normal attack owner still has to find a viable shot.
        return std::nullopt;
    }
    if( !npc_combat_budget::request( who, npc_combat_budget::work::position ) ) {
        ++active->denied;
        if( !fleeing && ( crowded || withdrawing ) && seen.nearest > 1 ) {
            return origin;
        }
        return std::nullopt;
    }
    // A lone gunner can use an already aimed shot before giving up ground.
    // Recoil, a closing pursuer or genuine flight puts escape back first.
    // The usual attack evaluator and live lane checks still decide the shot.
    if( !group && crowded && !fleeing && who.mem_combat.panic == 0 &&
        seen.nearest > 2 && who.hp_percentage() > 50 && armed( who ) &&
        who.current_target() && who.current_target()->is_monster() &&
        rl_dist( origin, who.current_target()->pos_bub() ) <=
        who.confident_shoot_range( *who.get_wielded_item(), who.recoil ) ) {
        return std::nullopt;
    }
    if( catch_up ) {
        const auto leader = active->get( group->team.front().id )->pos_bub();
        if( const auto step = approach( who, seen, *group, leader, true ) ) {
            return reserve_step( member, *step );
        }
        return std::nullopt;
    }
    if( withdrawing ) {
        const auto goal = get_map().get_bub( member->destination );
        if( origin != goal ) {
            if( const auto step = approach( who, seen, *group, goal, true ) ) {
                return reserve_step( member, *step );
            }
        }
        if( !fleeing && seen.nearest > 2 ) {
            return who.current_target() && armed( who ) ? std::nullopt :
                   std::optional<tripoint_bub_ms>( origin );
        }
    }
    if( ( ( fleeing && !maneuver ) || kite || crowded ) && !seen.threats.empty() ) {
        const auto retreat = escape( who, seen, group );
        if( retreat ) {
            if( group && !withdrawing && crowded && group->withdrawal == calendar::before_time_starts ) {
                rally_at( *group, who, *retreat );
            }
            return reserve_step( member, retreat->first );
        }
    }
    if( cover_only || cover_candidate( who, seen ) ) {
        if( const auto cover = firing_position( who, seen, group ) ) {
            return reserve_step( member, *cover );
        }
    }
    if( advance ) {
        const auto goal = who.current_target()->pos_bub();
        if( goal.z() == origin.z() && who.sees( get_map(), *who.current_target() ) &&
            rl_dist( origin, goal ) > 2 ) {
            if( const auto step = approach( who, seen, *group, goal, false ) ) {
                member->closing = rl_dist( *step, goal ) < rl_dist( origin, goal );
                return reserve_step( member, *step );
            }
        }
    }
    return std::nullopt;
}
} // namespace npc_tactics
