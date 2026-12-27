#include "npc_fire_control.h"

#include <algorithm>
#include <set>
#include <tuple>
#include <vector>

#include "ammo_effect.h"
#include "creature.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "damage.h"
#include "field.h"
#include "field_type.h"
#include "item.h"
#include "itype.h"
#include "line.h"
#include "map.h"
#include "mapdata.h"
#include "npc.h"
#include "npc_combat.h"
#include "npc_combat_probe.h"
#include "projectile_obstacle.h"
#include "type_id.h"
#include "vpart_position.h"

static const ammo_effect_str_id ammo_effect_BOUNCE( "BOUNCE" );
static const ammo_effect_str_id ammo_effect_CUSTOM_EXPLOSION( "CUSTOM_EXPLOSION" );
static const ammo_effect_str_id ammo_effect_LASER( "LASER" );
static const ammo_effect_str_id ammo_effect_NO_OVERSHOOT( "NO_OVERSHOOT" );
static const ammo_effect_str_id ammo_effect_SHOT( "SHOT" );
static const ammo_effect_str_id ammo_effect_WIDE( "WIDE" );

static bool ordinary_round( const item &gun, const std::set<ammo_effect_str_id> &effects )
{
    if( !gun.has_ammo_data() || gun.ammo_data()->phase == phase_id::LIQUID ||
        gun.ammo_data()->ammo->count != 1 || effects.count( ammo_effect_SHOT ) ||
        effects.count( ammo_effect_WIDE ) || effects.count( ammo_effect_BOUNCE ) ||
        effects.count( ammo_effect_CUSTOM_EXPLOSION ) ) {
        return false;
    }
    for( const ammo_effect_str_id &effect : effects ) {
        if( effect->aoe_explosion_data.power > 0 || !effect->aoe_field_types.empty() ||
            !effect->aoe_effects.empty() || !effect->spell_data.empty() || !effect->eoc.empty() ||
            !effect->trail_field_types.empty() || effect->do_flashbang || effect->do_emp_blast ) {
            return false;
        }
    }
    return true;
}

npc_fire::assessment npc_fire::inspect( const npc &shooter, const item &gun,
                                        const tripoint_bub_ms &from, const tripoint_bub_ms &to, int speed,
                                        const Creature *identified )
{
    map &here = get_map();
    const int range = gun.gun_range( &shooter );
    const int distance = rl_dist( from, to );
    if( !here.inbounds( from ) || !here.inbounds( to ) || from == to ||
        from.z() != to.z() || distance > range || !gun.is_gun() ) {
        return { lane::unsupported, from };
    }
    const std::set<ammo_effect_str_id> effects = gun.ammo_effects();
    const bool ordinary = ordinary_round( gun, effects );
    const bool penetrates = projectile_can_penetrate( speed, effects );
    const bool laser = effects.count( ammo_effect_LASER );
    assessment answer{ ordinary ? lane::clear : lane::special, to };
    if( npc_combat_probe::active ) {
        ++npc_combat_probe::active->rays;
    }
    // Same nominal offsets and continuation as projectile_attack. A miss
    // and any random material interactions still belong to the real shot.
    const bool optional = from != shooter.pos_bub();
    std::vector<tripoint_bub_ms> line = optional ? here.find_clear_path( from, to, true, 1 ) :
                                        here.find_clear_path( from, to );
    if( line.empty() || line.back() != to ) {
        return { lane::unsupported, from };
    }
    line.insert( line.begin(), from );
    const size_t target_index = line.size() - 1;
    if( range > distance && !effects.count( ammo_effect_NO_OVERSHOOT ) ) {
        const std::vector<tripoint_bub_ms> beyond = continue_line( line, range - distance );
        line.insert( line.end(), beyond.begin(), beyond.end() );
    }
    bool passed = false;
    for( const tripoint_bub_ms &p : line ) {
        if( p == from ) {
            continue;
        }
        if( !here.inbounds( p ) ) {
            break;
        }
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->cells;
        }
        const Creature *body = get_creature_tracker().creature_at( p );
        if( body && body != &shooter && !body->is_dead_state() && shooter.sees( here, *body ) &&
            shooter.attitude_to( *body ) != Creature::Attitude::HOSTILE ) {
            return { lane::bystander, p };
        }
        if( p == to ) {
            passed = true;
        }
        if( passed ) {
            // Continue checking people past the target, without consulting
            // unseen terrain behind them for a tactical advantage.
            continue;
        }
        // A hypothetical origin cannot reveal terrain around a corner.
        if( from != shooter.pos_bub() &&
            ( !here.is_transparent( p ) || !shooter.sees( here, p ) ) ) {
            return { lane::unsupported, p };
        }
        if( here.veh_at( p ) ) {
            answer = { lane::unsupported, p };
            continue;
        }
        if( here.impassable( p ) && !penetrates ) {
            return { lane::stopped, p };
        }
        const map_data_common_t *material = projectile_obstacle( here, p );
        if( material ) {
            const map_shoot_info &shot = *material->shoot;
            const int reduction = laser ? shot.reduce_dmg_max_laser : shot.reduce_dmg_max;
            if( reduction > 0 && shot.chance_to_hit > 0 && answer.result == lane::clear ) {
                answer = { lane::uncertain, p };
            }
        } else if( here.impassable( p ) && !here.is_transparent( p ) ) {
            return { lane::stopped, p };
        }
        for( const std::pair<const field_type_id, field_entry> &entry : here.field_at( p ) ) {
            if( entry.first->bash_info && entry.first->bash_info->str_min > 0 &&
                !entry.first->indestructible && answer.result == lane::clear ) {
                answer = { lane::uncertain, p };
            }
        }
    }
    if( identified && answer.result == lane::clear && identified->pos_bub() == to &&
        shooter.sees( here, *identified ) ) {
        // Use the target edge, before the overshoot checked for bystanders above.
        const auto edge = projectile_exposure_at( here, from, *identified, line, target_index,
            &shooter, penetrates );
        if( edge.kind != projectile_exposure::obstacle::unknown ) {
            answer.exposed = edge.exposed_fraction();
        }
    }
    return answer;
}

bool npc_fire::reposition( npc &shooter, const item &gun, const tripoint_bub_ms &target,
                           const assessment &blocked )
{
    map &here = get_map();
    const tripoint_bub_ms origin = shooter.pos_bub();
    const int range = gun.gun_range( &shooter );
    // Reserve conservatively. Eight actors, three lines apiece, at most
    // 32 nominal cells each. Mandatory checks never draw on this pool.
    if( range > 32 || target.z() != origin.z() || !npc_local_combat::can_position( shooter ) ||
        ( shooter.local_combat && shooter.local_combat->shifted + 3_turns > calendar::turn ) ) {
        return false;
    }
    // A fresh check of the actual shot produced this observation. A changed
    // direct obstruction or a different shot can wake optional work early.
    const tripoint_abs_ms goal = here.get_abs( target );
    const tripoint_abs_ms obstacle = here.get_abs( blocked.at );
    int failures = 1;
    if( shooter.local_combat && shooter.local_combat->blocked_shot ) {
        const auto &prior = *shooter.local_combat->blocked_shot;
        if( prior.origin == shooter.pos_abs() && prior.target == goal &&
            prior.blocker == obstacle && prior.reason == blocked.result &&
            prior.gun == gun.typeId() && prior.ammunition == gun.ammo_current() ) {
            if( calendar::turn < prior.retry ) {
                return false;
            }
            failures = std::min( 3, prior.failures + 1 );
        }
    }
    if( !npc_combat_budget::request( shooter, npc_combat_budget::work::position ) ) {
        return false;
    }
    shooter.local_combat->blocked_shot.reset();

    using candidate = std::tuple<int, int, int, int, tripoint_bub_ms>;
    std::vector<candidate> choices;
    const int before = rl_dist( origin, target );
    for( const tripoint_bub_ms &p : here.points_in_radius( origin, 1 ) ) {
        if( p == origin ) {
            continue;
        }
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->positions;
        }
        const int distance = rl_dist( p, target );
        // At imminent contact, moving must actually buy separation.
        if( distance > range || ( before <= 2 && distance <= before ) ||
            distance <= 1 || !npc_local_combat::legal_step( shooter, p ) ) {
            continue;
        }
        const int offset = std::abs( ( p.x() - origin.x() ) * ( target.y() - origin.y() ) -
                                     ( p.y() - origin.y() ) * ( target.x() - origin.x() ) );
        if( offset == 0 ) {
            continue;
        }
        // Native adjacent coverage is useful concealment, never a promise
        // that the shot will pass or that incoming damage will be stopped.
        // With an adjacent blocker, parallel and rearward offsets can all
        // cross the same body. Try drawing level before spending three rays.
        const bool beside = blocked.result == lane::bystander && before > 3 &&
                            rl_dist( origin, blocked.at ) == 1 && distance < before;
        choices.emplace_back( -here.obstacle_coverage( target, p ), -offset, beside ? 0 : 1,
                              here.combined_movecost( origin, p ), p );
    }
    std::sort( choices.begin(), choices.end() );
    int remaining = 3;
    for( const candidate &choice : choices ) {
        if( remaining-- == 0 ) {
            break;
        }
        const tripoint_bub_ms &p = std::get<4>( choice );
        if( inspect( shooter, gun, p, target ).result != lane::clear ) {
            continue;
        }
        const int moves = shooter.get_moves();
        shooter.move_to( p, true );
        if( shooter.pos_bub() == p && shooter.local_combat ) {
            shooter.local_combat->shifted = calendar::turn;
            shooter.local_combat->retire_path( shooter );
        }
        return shooter.get_moves() < moves;
    }
    shooter.local_combat->blocked_shot = npc_local_combat::firing_delay{
        shooter.pos_abs(), goal, obstacle, blocked.result, gun.typeId(), gun.ammo_current(),
        failures, calendar::turn + ( 1 << failures ) * 1_turns
    };
    return false;
}
