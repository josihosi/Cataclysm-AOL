#include "npc_attack.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <utility>

#include "cata_utility.h"
#include "character.h"
#include "creature.h"
#include "creature_tracker.h"
#include "damage.h"
#include "debug.h"
#include "dialogue.h"
#include "dialogue_helpers.h"
#include "flag.h"
#include "item.h"
#include "item_location.h"
#include "magic.h"
#include "magic_spell_effect_helpers.h"
#include "map.h"
#include "mapdata.h"
#include "messages.h"
#include "monster.h"
#include "npc.h"
#include "npc_combat.h"
#include "npc_fire_control.h"
#include "npc_tactics.h"
#include "pimpl.h"
#include "point.h"
#include "projectile.h"
#include "ranged.h"
#include "ret_val.h"
#include "rng.h"
#include "talker.h"
#include "temp_crafting_inventory.h"

static const bionic_id bio_hydraulics( "bio_hydraulics" );

static const json_character_flag json_flag_CANNOT_MOVE( "CANNOT_MOVE" );
static const json_character_flag json_flag_GRAB( "GRAB" );
static const json_character_flag json_flag_SUBTLE_SPELL( "SUBTLE_SPELL" );

namespace npc_attack_constants
{
// if you are attacking your target, multiply potential by this number
static const float target_modifier = 1.5f;
// if you kill the creature, multiply the potential by this number
static const float kill_modifier = 1.5f;
// Fixed action overhead. Inventory handling also affects time to the first blow.
static const int base_time_penalty = 3;
// we want this out of our hands, pronto.
// give a large buff to the attack value so it prioritizes this
static const int base_throw_now = 10000;
} // namespace npc_attack_constants

// TODO: make a better, more generic "check if this projectile is blocked" function
// TODO: put this in a namespace for reuse
static bool has_obstruction( const tripoint_bub_ms &from, const tripoint_bub_ms &to,
                             bool check_ally = false )
{
    std::vector<tripoint_bub_ms> line = line_to( from, to );
    // @to is what we want to hit. we don't need to check for obstruction there.
    line.pop_back();
    const map &here = get_map();
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &line_point : line ) {
        if( here.impassable( line_point ) || ( check_ally && creatures.creature_at( line_point ) ) ) {
            return true;
        }
    }
    return false;
}

static bool can_move( const npc &source )
{
    return !source.in_vehicle && source.rules.engagement != combat_engagement::NO_MOVE;
}

static bool can_move_melee( const npc &source )
{
    return can_move( source ) && source.rules.engagement != combat_engagement::FREE_FIRE &&
           source.rules.engagement != combat_engagement::NO_MOVE && !source.has_flag( json_flag_CANNOT_MOVE );
}

bool npc_attack_rating::operator>( const npc_attack_rating &rhs ) const
{
    if( !rhs._value ) {
        return true;
    }
    if( !_value ) {
        return false;
    }
    return *_value > *rhs._value;
}

bool npc_attack_rating::operator>( const int rhs ) const
{
    if( !_value ) {
        return false;
    }
    return *_value > rhs;
}

bool npc_attack_rating::operator<( const int rhs ) const
{
    if( !_value ) {
        return true;
    }
    return *_value < rhs;
}

npc_attack_rating npc_attack_rating::operator-=( const int rhs )
{
    if( _value ) {
        *_value -= rhs;
    }
    return *this;
}

bool npc_attack_spell::use( npc &source, const tripoint_bub_ms &location ) const
{
    spell &sp = source.magic->get_spell( attack_spell_id );
    if( source.has_weapon() && !source.get_wielded_item()->has_flag( flag_MAGIC_FOCUS ) &&
        !sp.has_flag( spell_flag::NO_HANDS ) && !source.has_flag( json_flag_SUBTLE_SPELL ) ) {
        source.unwield();
    }
    add_msg_debug( debugmode::debug_filter::DF_NPC, "%s is casting %s", source.disp_name(), sp.name() );
    return source.cast_spell( sp, false, location );
}

npc_attack_rating npc_attack_spell::evaluate( const npc &source,
        const Creature *target ) const
{
    const spell &attack_spell = source.magic->get_spell( attack_spell_id );
    npc_attack_rating effectiveness;
    if( !can_use( source ) ) {
        return effectiveness;
    }
    const int time_penalty = base_time_penalty( source );
    const std::vector<tripoint_bub_ms> targetable_points = attack_spell.targetable_locations( source );
    for( const tripoint_bub_ms &targetable_point : targetable_points ) {
        npc_attack_rating effectiveness_at_point = evaluate_tripoint( source, target, targetable_point );
        effectiveness_at_point -= time_penalty;
        if( effectiveness_at_point > effectiveness ) {
            effectiveness = effectiveness_at_point;
        }
    }
    return effectiveness;
}

std::vector<npc_attack_rating> npc_attack_spell::all_evaluations( const npc &source,
        const Creature *target ) const
{
    const spell &attack_spell = source.magic->get_spell( attack_spell_id );
    std::vector<npc_attack_rating> effectiveness;
    if( !can_use( source ) ) {
        return effectiveness;
    }
    int time_penalty = this->base_time_penalty( source );
    const std::vector<tripoint_bub_ms> targetable_points = attack_spell.targetable_locations( source );
    for( const tripoint_bub_ms &targetable_point : targetable_points ) {
        npc_attack_rating effectiveness_at_point = evaluate_tripoint( source, target, targetable_point );
        effectiveness_at_point -= time_penalty;
        effectiveness.push_back( effectiveness_at_point );
    }
    return effectiveness;
}

bool npc_attack_spell::can_use( const npc &source ) const
{
    const spell &attack_spell = source.magic->get_spell( attack_spell_id );
    // missing components or energy or something
    return attack_spell.can_cast( source ) &&
           // use the same rules as silent guns
           !( source.rules.has_flag( ally_rule::use_silent ) && attack_spell.sound_volume( source ) >= 5 );
}

int npc_attack_spell::base_time_penalty( const npc &source ) const
{
    const spell &attack_spell = source.magic->get_spell( attack_spell_id );
    int time_penalty = 0;
    if( source.has_weapon() && !source.get_wielded_item()->has_flag( flag_MAGIC_FOCUS ) &&
        !attack_spell.has_flag( spell_flag::NO_HANDS ) && !source.has_flag( json_flag_SUBTLE_SPELL ) ) {
        time_penalty += npc_attack_constants::base_time_penalty;
    }
    // costs a point per second spent.
    time_penalty += std::round( attack_spell.casting_time( source ) * source.speed_rating() ) / 100.0f;
    return time_penalty;
}

npc_attack_rating npc_attack_spell::evaluate_tripoint(
    const npc &source, const Creature *target, const tripoint_bub_ms &location ) const
{
    const map &here = get_map();

    const spell &attack_spell = source.magic->get_spell( attack_spell_id );

    double total_potential = 0;

    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &potential_target : calculate_spell_effect_area( attack_spell, location,
            source ) ) {
        Creature *critter = creatures.creature_at( potential_target );

        if( !critter ) {
            // no critter? no damage! however, we assume fields are worth something
            if( attack_spell_id->field ) {
                const_dialogue d( get_const_talker_for( source ), nullptr );
                total_potential += static_cast<double>( attack_spell.field_intensity( source ) ) /
                                   static_cast<double>( attack_spell_id->field_chance.evaluate( d ) ) / 2.0;
            }
            continue;
        }

        const Creature::Attitude att = source.attitude_to( *critter );
        int damage = 0;
        if( source.sees( here, *critter ) ) {
            damage = attack_spell.dps( source, *critter );
        }
        const int distance_to_me = rl_dist( source.pos_bub(), potential_target );
        const bool friendly_fire = att == Creature::Attitude::FRIENDLY &&
                                   !source.rules.has_flag( ally_rule::avoid_friendly_fire );
        int attitude_mult = 3;
        if( att == Creature::Attitude::FRIENDLY ) {
            attitude_mult = -10;
        } else if( att == Creature::Attitude::NEUTRAL || friendly_fire ) {
            // hitting a neutral creature isn't exactly desired, but it's a lot less than a friendly.
            // if friendly fire is on, we don't care too much, though if an available hit doesn't damage them it would be better.
            attitude_mult = -1;
        }
        int potential = damage * attitude_mult - distance_to_me + 1;
        if( target && critter == target ) {
            potential *= npc_attack_constants::target_modifier;
        }
        if( damage >= critter->get_hp() ) {
            potential *= npc_attack_constants::kill_modifier;
            if( att == Creature::Attitude::NEUTRAL ) {
                // we don't care if we kill a neutral creature in one hit
                potential = std::abs( potential );
            }
            const Creature *source_ptr = &source;
            if( att == Creature::Attitude::FRIENDLY || critter == source_ptr ) {
                // however we under no circumstances want to kill an ally (or ourselves!)
                return npc_attack_rating( std::nullopt, location );
            }
        }
        total_potential += potential;
    }
    return npc_attack_rating( static_cast<int>( std::round( total_potential ) ), location );
}

// A failed path to an enemy conveys no knowledge of the avatar. Only
// a mobile follower with a currently known leader may regroup here.
static void regroup_or_hold( npc &source )
{
    const Character &leader = get_player_character();
    if( source.is_player_ally() && source.can_follow_player_now() &&
        can_move_melee( source ) && !source.is_guarding() &&
        source.sees( get_map(), leader ) &&
        rl_dist( source.pos_bub(), leader.pos_bub() ) > source.desired_follow_radius() ) {
        source.look_for_player( leader );
    } else {
        source.move_pause();
    }
}

// null_item_reference is not the character's weapon object. Empty
// hands need neither a wield action nor a weapon-switch penalty.
static bool melee_ready( const npc &source, const item &weapon )
{
    return weapon.is_null() ? !source.get_wielded_item() : source.is_wielding( weapon );
}

// Account for visible allies when rating a reach attack. At execution
// keep the unconditional protection for anyone actually in the way.
static bool blocked_thrust( const npc &source, const tripoint_bub_ms &to, bool visible_only )
{
    const creature_tracker &creatures = get_creature_tracker();
    for( const auto &p : line_to( source.pos_bub(), to ) ) {
        if( p == to ) {
            break;
        }
        const Creature *body = creatures.creature_at( p );
        if( body && source.attitude_to( *body ) == Creature::Attitude::FRIENDLY &&
            ( !visible_only || source.sees( get_map(), *body ) ) ) {
            return true;
        }
    }
    return false;
}

bool npc_attack_melee::use( npc &source, const tripoint_bub_ms &location ) const
{
    Creature *critter = get_creature_tracker().creature_at( location );
    if( !critter || critter->is_dead_state() || !source.sees( get_map(), *critter ) ||
        source.attitude_to( *critter ) != Creature::Attitude::HOSTILE ) {
        source.move_pause();
        return false;
    }
    if( !melee_ready( source, weapon ) ) {
        const int before = source.get_moves();
        if( !source.wield( weapon ) && source.get_moves() == before ) {
            source.move_pause();
        }
        return false;
    }
    int target_distance = rl_dist( source.pos_bub(), location );
    if( !source.is_adjacent( critter, true ) ) {
        if( target_distance <= weapon.reach_range( source ).first ) {
            add_msg_debug( debugmode::debug_filter::DF_NPC, "%s is attempting a reach attack",
                           source.disp_name() );
            if( !blocked_thrust( source, location, false ) ) {
                const int before = source.get_moves();
                source.reach_attack( location );
                return source.get_moves() < before;
            } else {
                add_msg_debug( debugmode::debug_filter::DF_NPC, "%s aborted a reach attack; ally in the way",
                               source.disp_name() );
                if( can_move_melee( source ) ) {
                    source.avoid_friendly_fire();
                } else {
                    regroup_or_hold( source );
                }
            }
        } else if( !can_move_melee( source ) ) {
            // Out of reach and unable to pursue. Keep the existing route
            // under its own motor instead of installing an unusable chase.
            source.move_pause();
        } else if( source.mem_combat.formation_distance == -1 &&
                   source.current_target() == critter && npc_local_combat::eligible( source, *critter ) ) {
            npc_local_combat::approach( source, *critter->as_character() );
        } else {
            source.update_path( location );
            if( source.path.size() > 1 ) {
                if( source.mem_combat.formation_distance == -1 ) {
                    npc_local_combat::melee_step( source, *critter );
                    add_msg_debug( debugmode::DF_NPC_MOVEAI,
                                   "<color_light_gray>%s has no nearby ranged allies.  Going for attack.</color>", source.name );
                } else if( source.mem_combat.formation_distance > target_distance ) {
                    npc_local_combat::melee_step( source, *critter );
                    add_msg_debug( debugmode::DF_NPC_MOVEAI,
                                   "<color_light_gray>%s is at least %i away from ranged allies, enemy within %i.  Going for attack.</color>",
                                   source.name, source.mem_combat.formation_distance, target_distance );
                } else if( source.mem_combat.formation_distance > source.closest_enemy_to_friendly_distance() ) {
                    npc_local_combat::melee_step( source, *critter );
                    //add_msg_debug( debugmode::DF_NPC_MOVEAI,
                    //               "<color_light_gray>%s is at least %i away from allies, enemy within %i of ally.  Going for attack.</color>",
                    //               source.name, source.mem_combat.formation_distance, source.closest_enemy_to_friendly_distance() );
                } else if( source.mem_combat.formation_distance <= source.mem_combat.engagement_distance ) {
                    add_msg_debug( debugmode::DF_NPC_MOVEAI,
                                   "<color_light_gray>%s can't path to melee target, and is staying close to ranged allies.  Stay in place.</color>",
                                   source.name );
                    source.move_pause();
                } else {
                    add_msg_debug( debugmode::DF_NPC_MOVEAI,
                                   "<color_light_gray>%s cannot reach the target.  Checking formation.</color>",
                                   source.name );
                    regroup_or_hold( source );
                }
            } else if( source.path.size() == 1 ) {
                if( critter != nullptr ) {
                    if( source.can_use_offensive_cbm() ) {
                        source.activate_bionic_by_id( bio_hydraulics );
                    }
                    add_msg_debug( debugmode::debug_filter::DF_NPC, "%s is attempting a melee attack",
                                   source.disp_name() );
                    return source.melee_attack( *critter, true );
                }
            } else {
                regroup_or_hold( source );
            }
        }
    } else if( source.mem_combat.formation_distance != -1 &&
               source.mem_combat.formation_distance <= target_distance &&
               rng( NPC_PERSONALITY_MIN, NPC_PERSONALITY_MAX ) > source.personality.aggression ) {
        add_msg_debug( debugmode::DF_NPC_MOVEAI,
                       "<color_light_gray>%s decided to fall back to formation with allies.</color>", source.name );
        regroup_or_hold( source );
    } else {
        // may wish to add a break here to see if target is out of formation with allies, and consider running back.
        add_msg_debug( debugmode::debug_filter::DF_NPC, "%s is attempting a melee attack",
                       source.disp_name() );
        return source.melee_attack( *critter, true );
    }
    return false;
}

tripoint_range<tripoint_bub_ms> npc_attack_melee::targetable_points( const npc &source ) const
{
    return get_map().points_in_radius( source.pos_bub(), 8 );
}

npc_attack_rating npc_attack_melee::evaluate( const npc &source,
        const Creature *target ) const
{
    npc_attack_rating effectiveness( std::nullopt, source.pos_bub() );
    if( !can_use( source ) ) {
        return effectiveness;
    }
    const int time_penalty = base_time_penalty( source );
    // Free Fire permits a swing but not a pursuit. A close escort
    // should not switch from a retreat to a fight on a passing step.
    const bool escort = target && source.rules.engagement == combat_engagement::FREE_FIRE &&
                        source.rules.has_flag( ally_rule::follow_close ) &&
                        !source.rules.has_flag( ally_rule::forbid_engage ) && source.local_combat &&
                        source.local_combat->leader_seen == calendar::turn &&
                        source.local_combat->leader_at == get_player_character().pos_abs() &&
                        melee_ready( source, weapon ) && npc_tactics::following_leader( source, false );
    const bool beside = escort && source.is_adjacent( &get_player_character(), false );
    const bool stopped = escort && source.local_combat->leader_step == point::zero;
    const bool defend = escort && ( source.is_adjacent( target, true ) ||
                                    ( beside && ( stopped || get_player_character().has_flag( json_flag_GRAB ) ) ) );
    const int reach = escort ? weapon.reach_range( source ).first : 0;
    const bool settled = stopped && !defend && source.path.empty();
    // Moving away need not end the danger from a ranged opponent.
    // If the intended swing cannot be made, a passing escort can
    // defend on this square without pursuing or changing weapons.
    const bool passing = beside && !defend && !stopped && reach == 1 && !weapon.active &&
                         !weapon.is_gun() && source.path.empty() && source.mem_combat.panic == 0 &&
                         !source.mem_combat.repositioning && !source.has_flag( json_flag_GRAB );
    bool pressed = settled && !source.mem_combat.repositioning && source.has_flag( json_flag_GRAB );
    npc_attack_rating adjacent;
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &targetable_point : targetable_points( source ) ) {
        if( Creature *critter = creatures.creature_at( targetable_point ) ) {
            if( defend || settled ) {
                const int distance = rl_dist( source.pos_bub(), targetable_point );
                if( ( defend && distance > reach ) ||
                    ( distance > 1 && distance <= reach &&
                      blocked_thrust( source, targetable_point, true ) ) ) {
                    continue;
                }
            }
            if( source.attitude_to( *critter ) != Creature::Attitude::HOSTILE ) {
                // no point in swinging a sword at a friendly!
                continue;
            }
            npc_attack_rating effectiveness_at_point = evaluate_critter( source, target, critter );
            effectiveness_at_point -= time_penalty;
            if( effectiveness_at_point > effectiveness ) {
                effectiveness = effectiveness_at_point;
            }
            if( ( settled || passing ) && effectiveness_at_point > 0 ) {
                pressed = pressed || ( settled && get_player_character().is_adjacent( critter, false ) );
                if( effectiveness_at_point > adjacent && rl_dist( source.pos_bub(), targetable_point ) == 1 &&
                    source.is_adjacent( critter, true ) && ( !passing || critter->is_ranged_attacker() ) ) {
                    adjacent = effectiveness_at_point;
                }
            }
        }
    }
    if( escort && effectiveness > 0 && rl_dist( source.pos_bub(), effectiveness.target() ) > reach ) {
        // A visible fight at the leader can leave the second escort
        // a real defense even when the primary threat is beyond reach.
        if( ( pressed || passing ) && adjacent > 0 ) {
            return adjacent;
        }
        if( beside ) {
            return npc_attack_rating{};
        }
    }
    return effectiveness;
}

std::vector<npc_attack_rating> npc_attack_melee::all_evaluations( const npc &source,
        const Creature *target ) const
{
    std::vector<npc_attack_rating> effectiveness;
    if( !can_use( source ) ) {
        return effectiveness;
    }
    const int time_penalty = base_time_penalty( source );
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &targetable_point : targetable_points( source ) ) {
        if( Creature *critter = creatures.creature_at( targetable_point ) ) {
            if( source.attitude_to( *critter ) != Creature::Attitude::HOSTILE ) {
                // no point in swinging a sword at a friendly!
                continue;
            }
            npc_attack_rating effectiveness_at_point = evaluate_critter( source, target, critter );
            effectiveness_at_point -= time_penalty;
            effectiveness.push_back( effectiveness_at_point );
        }
    }
    return effectiveness;
}

bool npc_attack_melee::can_use( const npc &source ) const
{
    // can't attack with something you can't wield
    return melee_ready( source, weapon ) || source.can_wield( weapon ).success();
}

int npc_attack_melee::base_time_penalty( const npc &source ) const
{
    return melee_ready( source, weapon ) ? 0 : npc_attack_constants::base_time_penalty;
}

npc_attack_rating npc_attack_melee::evaluate_critter( const npc &source,
        const Creature *target, Creature *critter ) const
{
    if( !critter || critter->is_dead_state() || !source.sees( get_map(), *critter ) ) {
        return npc_attack_rating{};
    }

    // Can't melee creatures that are underwater beneath a solid surface
    if( critter->is_underwater() ) {
        const map &here = get_map();
        if( here.has_flag( ter_furn_flag::TFLAG_SWIM_UNDER, critter->pos_bub() ) ) {
            return npc_attack_rating{};
        }
    }

    // TODO: Give bashing weapons a better
    // rating against armored targets
    double damage{ weapon.base_damage_melee().total_damage() };
    // Empty items have no base damage. Only consider an unarmed finish
    // against the selected adjacent monster, never a chase or a switch.
    if( weapon.is_null() && target == critter && critter->as_monster() &&
        melee_ready( source, weapon ) && source.is_adjacent( critter, true ) &&
        npc_local_combat::unassigned_combatant( source ) ) {
        damage_instance blow;
        source.roll_all_damage( false, blow, true, weapon, attack_vector_id::NULL_ID(),
                                sub_bodypart_str_id::NULL_ID(), critter, bodypart_id( "torso" ) );
        const resistances armor( *critter->as_monster() );
        for( damage_unit &unit : blow.damage_units ) {
            unit.amount -= std::min( unit.amount, armor.get_effective_resist( unit ) );
        }
        if( blow.total_damage() >= critter->get_hp() ) {
            damage = blow.total_damage();
        }
    }
    const int swing = weapon.attack_time( source );
    damage *= 100.0 / swing;
    const int reach_range{ weapon.reach_range( source ).first };
    const int distance_to_me = clamp( rl_dist( source.pos_bub(), critter->pos_bub() ) - reach_range, 0,
                                      10 );
    // Multiplier of 0.5f to 1.5f based on distance
    float distance_multiplier = 1.5f - distance_to_me * 0.1f;
    // An out-of-reach switch cannot deliver the advertised sustained melee
    // rate. Cap it by the first swing including the draw, without stacking
    // distance and draw discounts. Keep immediate defense at full value.
    if( distance_to_me > 0 && !weapon.is_null() && !melee_ready( source, weapon ) ) {
        const int handling = source.item_handling_cost( weapon, true,
                             INVENTORY_HANDLING_PENALTY / ( source.is_worn( weapon ) ? 2 : 1 ) );
        distance_multiplier = std::min( distance_multiplier, 1.5f * swing / ( swing + handling ) );
    }
    double potential = damage * distance_multiplier;

    if( damage >= critter->get_hp() ) {
        potential *= npc_attack_constants::kill_modifier;
    }
    // A held blade can answer immediate contact while the main threat
    // is still out of reach. Give that swing the same focus bonus as a
    // chase. Keep the existing damage comparison and directed orders.
    const bool immediate = target && target != critter && source.is_adjacent( critter, true ) &&
                           rl_dist( source.pos_bub(), target->pos_bub() ) > reach_range &&
                           source.is_wielding( weapon ) && npc_local_combat::can_position( source );
    if( target == critter || immediate ) {
        potential *= npc_attack_constants::target_modifier;
    }

    return npc_attack_rating( static_cast<int>( std::round( potential ) ), critter->pos_bub() );
}

bool npc_attack_gun::use( npc &source, const tripoint_bub_ms &location ) const
{
    const Creature *subject = get_creature_tracker().creature_at( location );
    if( !subject || subject->is_dead_state() || !source.sees( get_map(), *subject ) ||
        source.attitude_to( *subject ) != Creature::Attitude::HOSTILE ||
        !gunmode || !source.rules.has_flag( ally_rule::use_guns ) ||
        ( source.is_player_ally() && source.rules.has_flag( ally_rule::use_silent ) &&
          !gunmode->is_silent() ) ) {
        source.move_pause();
        return false;
    }
    if( !source.is_wielding( gun ) ) {
        if( !source.wield( gun ) ) {
            debugmsg( "ERROR: npc tried to equip a weapon it couldn't wield" );
        }
        return false;
    }

    if( !gun.ammo_sufficient( &source ) ) {
        // todo: make gun an item_location instead of getting wielded item here
        // but since wielding is required before this, it should be fine
        source.do_reload( source.get_wielded_item() );
        add_msg_debug( debugmode::debug_filter::DF_NPC, "%s is reloading %s", source.disp_name(),
                       gun.display_name() );
        return false;
    }

    const npc_fire::assessment lane = npc_fire::inspect( source, gun, source.pos_bub(), location );
    if( lane.result == npc_fire::lane::clear && source.local_combat ) {
        source.local_combat->blocked_shot.reset();
    }
    // Never upgrade a special mode or an unsupported trajectory using a
    // single-ray preview. Retain the native check on those firing paths.
    const bool native_only = lane.result == npc_fire::lane::special || gunmode.qty != 1 ||
                             gunmode.target != &gun || source.posz() != location.z();
    if( lane.result == npc_fire::lane::bystander ||
        ( native_only ? has_obstruction( source.pos_bub(), location, false ) :
          lane.result != npc_fire::lane::clear ) ||
        ( source.rules.has_flag( ally_rule::avoid_friendly_fire ) &&
          !source.wont_hit_friend( location, gun, false ) ) ) {
        if( !native_only && lane.result != npc_fire::lane::unsupported &&
            lane.result != npc_fire::lane::clear && npc_fire::reposition( source, gun, location, lane ) ) {
            return false;
        }
        // Dispersion alone can veto even the first opportunity to aim
        // after moving. Spend the opportunity steadying the gun. Firing
        // still needs a fresh target, lane and friend check on the next use.
        if( !native_only && lane.result == npc_fire::lane::clear && source.is_player_ally() &&
            source.recoil > 0 && rl_dist( source.pos_bub(), location ) > 1 ) {
            const int before = source.get_moves();
            source.aim( Target_attributes( source.pos_bub(), location ) );
            if( source.get_moves() < before ) {
                return false;
            }
        }
        source.move_pause();
        return false;
    }

    if( !native_only && npc_tactics::before_clear_shot( source, location ) ) {
        return false;
    }

    const Target_attributes target( source.pos_bub(), location );
    const aim_mods_cache aim_cache = source.gen_aim_mods_cache( gun );

    // Only aim if we aren't in risk of being hit
    // TODO: Get distance to closest enemy
    if( target.range > 1 &&
        source.aim_per_move( gun, source.recoil, target, aim_cache ) > MIN_RECOIL_IMPROVEMENT &&
        source.confident_gun_mode_range( gunmode, source.recoil ) < target.range ) {
        add_msg_debug( debugmode::debug_filter::DF_NPC, "%s is aiming", source.disp_name() );
        source.aim( Target_attributes( source.pos_bub(), location ) );
    } else {
        if( source.is_hallucination() ) {
            gun_mode mode = source.get_wielded_item()->gun_current_mode();
            source.pretend_fire( &source, mode.qty, *mode );
        } else {
            add_msg_debug( debugmode::debug_filter::DF_NPC, "%s fires %s", source.disp_name(),
                           gun.display_name() );
            return source.fire_gun( location ) > 0;
        }
    }
    return false;
}

bool npc_attack_gun::can_use( const npc &source ) const
{
    // can't attack with something you can't wield or which lacks ammo.
    return ( source.is_wielding( *gunmode ) || source.can_wield( *gunmode ).success() )
           && gun.has_ammo();
}

int npc_attack_gun::base_time_penalty( const npc &source ) const
{
    const item &weapon = *gunmode;
    int time_penalty = 0;
    if( !source.is_wielding( weapon ) ) {
        time_penalty += npc_attack_constants::base_time_penalty;
    }
    // we want the need to reload a gun cumulative with needing to wield the gun
    if( !weapon.ammo_sufficient( &source ) ) {
        time_penalty += npc_attack_constants::base_time_penalty;
    }
    return time_penalty;
}

tripoint_range<tripoint_bub_ms> npc_attack_gun::targetable_points( const npc &source ) const
{
    const item &weapon = *gunmode;
    return get_map().points_in_radius( source.pos_bub(), weapon.gun_range() );
}

npc_attack_rating npc_attack_gun::evaluate(
    const npc &source, const Creature *target ) const
{
    npc_attack_rating effectiveness( std::nullopt, source.pos_bub() );
    if( !can_use( source ) ) {
        return effectiveness;
    }
    const int time_penalty = base_time_penalty( source );
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &targetable_point : targetable_points( source ) ) {
        if( creatures.creature_at( targetable_point ) ) {
            npc_attack_rating effectiveness_at_point = evaluate_tripoint( source, target,
                    targetable_point );
            effectiveness_at_point -= time_penalty;
            if( effectiveness_at_point > effectiveness ) {
                effectiveness = effectiveness_at_point;
            }
        }
    }
    return effectiveness;
}

std::vector<npc_attack_rating> npc_attack_gun::all_evaluations( const npc &source,
        const Creature *target ) const
{
    std::vector<npc_attack_rating> effectiveness;
    if( !can_use( source ) ) {
        return effectiveness;
    }
    const int time_penalty = base_time_penalty( source );
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &targetable_point : targetable_points( source ) ) {
        if( creatures.creature_at( targetable_point ) ) {
            npc_attack_rating effectiveness_at_point = evaluate_tripoint( source, target,
                    targetable_point );
            effectiveness_at_point -= time_penalty;
            effectiveness.push_back( effectiveness_at_point );
        }
    }
    return effectiveness;
}

npc_attack_rating npc_attack_gun::evaluate_tripoint(
    const npc &source, const Creature *target, const tripoint_bub_ms &location ) const
{
    const item &gun = *gunmode.target;
    const int damage = gun.gun_damage().total_damage() * gunmode.qty;
    double potential = damage;

    const Creature *critter = get_creature_tracker().creature_at( location );
    if( !critter || critter->is_dead_state() || !source.sees( get_map(), *critter ) ) {
        // TODO: AOE ammo effects
        return npc_attack_rating( std::nullopt, location );
    }

    const Creature::Attitude att = source.attitude_to( *critter );
    if( att != Creature::Attitude::HOSTILE ) {
        // No point in attacking neutral/friendly targets
        return npc_attack_rating( std::nullopt, location );
    }

    const bool avoids_friendly_fire = source.rules.has_flag( ally_rule::avoid_friendly_fire );
    const int distance_to_me = rl_dist( location, source.pos_bub() );

    // Make attacks that involve moving to find clear LOS slightly less likely
    if( has_obstruction( source.pos_bub(), location, false ) ) {
        potential *= 0.9f;
    } else if( avoids_friendly_fire &&
               !source.wont_hit_friend( location, gun, false ) ) {
        potential *= 0.95f;
    }

    // Prefer targets not directly next to you
    potential *= distance_to_me > 2 ? 1.15f : 0.85f;

    if( damage >= critter->get_hp() ) {
        potential *= npc_attack_constants::kill_modifier;
    }
    if( target && target->pos_bub() == critter->pos_bub() ) {
        potential *= npc_attack_constants::target_modifier;
    }
    return npc_attack_rating( static_cast<int>( std::round( potential ) ), location );
}

bool npc_attack_activate_item::use( npc &source, const tripoint_bub_ms &/*location*/ ) const
{
    if( !source.wield( activatable_item ) ) {
        debugmsg( "%s can't wield %s it tried to activate", source.disp_name(),
                  activatable_item.display_name() );
        return false;
    }
    // npc::wield may invalidate activatable_item's reference
    source.activate_item( *source.get_wielded_item() );
    return false;
}

bool npc_attack_activate_item::can_use( const npc &source ) const
{
    if( !activatable_item.has_flag( flag_NPC_ACTIVATE ) ) {
        //TODO: make this more complete. only does BOMB type items
        return false;
    }
    const bool can_use_grenades = !source.is_hallucination() && ( !source.is_player_ally() ||
                                  source.rules.has_flag( ally_rule::use_grenades ) );
    return can_use_grenades;
}

npc_attack_rating npc_attack_activate_item::evaluate(
    const npc &source, const Creature * /*target*/ ) const
{
    if( !can_use( source ) ) {
        return npc_attack_rating( std::nullopt, source.pos_bub() );
    }
    // until we have better logic for grenades it's better to keep this as a last resort...
    const int emergency = source.emergency() ? 1 : 0;
    return npc_attack_rating( emergency, source.pos_bub() );
}

std::vector<npc_attack_rating> npc_attack_activate_item::all_evaluations( const npc &source,
        const Creature * /*target*/ ) const
{
    std::vector<npc_attack_rating> effectiveness;
    if( !can_use( source ) ) {
        return effectiveness;
    }
    // until we have better logic for grenades it's better to keep this as a last resort...
    const int emergency = source.emergency() ? 1 : 0;
    effectiveness.emplace_back( emergency, source.pos_bub() );
    return effectiveness;
}

bool npc_attack_throw::would_drop_best_weapon( npc &source, const item *best_weapon )
{
    // npc::wield stows the old weapon before removing the projectile from its pocket.
    // Match npc::stow_item's alternatives to dropping it on the ground.
    const item_location held = source.get_wielded_item();
    return held && held.get_item() == best_weapon && !held->is_broken() &&
           !source.is_using_bionic_weapon() && !source.can_stash( *held ) &&
           !( held->is_armor() && source.can_wear( *held ).success() );
}

bool npc_attack_throw::targets_creature() const
{
    return !thrown_item.has_flag( flag_NPC_THROW_NOW );
}

bool npc_attack_throw::use( npc &source, const tripoint_bub_ms &location ) const
{
    if( !source.is_wielding( thrown_item ) ) {
        if( targets_creature() && source.has_wield_conflicts( thrown_item ) &&
            would_drop_best_weapon( source, best_weapon ) ) {
            source.move_pause();
            return false;
        }
        if( !source.wield( thrown_item ) ) {
            debugmsg( "ERROR: npc tried to equip a weapon it couldn't wield" );
        }
        return false;
    }

    if( has_obstruction( source.pos_bub(), location, false ) ||
        ( source.rules.has_flag( ally_rule::avoid_friendly_fire ) &&
          !source.wont_hit_friend( location, thrown_item, true ) ) ) {
        if( can_move( source ) ) {
            source.avoid_friendly_fire();
        } else {
            source.move_pause();
        }
        return false;
    }

    item_location weapon = source.get_wielded_item();
    add_msg_debug( debugmode::debug_filter::DF_NPC, "%s throws the %s", source.disp_name(),
                   weapon->display_name() );
    item thrown( *weapon );
    if( weapon->count_by_charges() && weapon->charges > 1 ) {
        weapon->mod_charges( -1 );
        thrown.charges = 1;
    } else {
        source.remove_weapon();
    }
    source.throw_item( location, thrown );
    return true;
}

bool npc_attack_throw::can_use( const npc &source ) const
{
    // Don't throw anything if we're hallucination
    // TODO: make an analogue of pretend_fire function
    if( source.is_hallucination() ) {
        return false;
    }

    if( !source.is_wielding( thrown_item ) && !source.can_wield( thrown_item ).success() ) {
        return false;
    }

    item single_item( thrown_item );
    if( single_item.count_by_charges() ) {
        single_item.charges = 1;
    }

    // Always allow throwing items that are flagged as throw now to
    // get rid of dangerous items ASAP, even if ranged attacks aren't allowed
    if( thrown_item.has_flag( flag_NPC_THROW_NOW ) ) {
        return true;
    }

    if( source.is_player_ally() && !source.rules.has_flag( ally_rule::use_guns ) ) {
        return false;
    }

    // Items flagged as NPC_THROWN are always allowed
    if( thrown_item.has_flag( flag_NPC_THROWN ) ) {
        return true;
    }

    bool throwable = source.throw_range( single_item ) > 0 && !source.is_worn( thrown_item ) &&
                     !thrown_item.has_flag( flag_NPC_ACTIVATE );
    throwable = throwable && !thrown_item.is_gun() && !thrown_item.is_armor() &&
                !thrown_item.is_comestible() && !thrown_item.is_magazine() && !thrown_item.is_tool();
    // TODO: Better choose what should be thrown
    return throwable;
}

int npc_attack_throw::base_penalty( const npc &source ) const
{
    item single_item( thrown_item );
    if( single_item.count_by_charges() ) {
        single_item.charges = 1;
    }
    const int time_penalty = source.is_wielding( single_item ) ? 0 :
                             npc_attack_constants::base_time_penalty;

    return time_penalty;
}

tripoint_range<tripoint_bub_ms> npc_attack_throw::targetable_points( const npc &source ) const
{
    item single_item( thrown_item );
    if( single_item.count_by_charges() ) {
        single_item.charges = 1;
    }
    const int range = source.throw_range( single_item );
    return get_map().points_in_radius( source.pos_bub(), range );
}

npc_attack_rating npc_attack_throw::evaluate(
    const npc &source, const Creature *target ) const
{
    npc_attack_rating effectiveness( std::nullopt, source.pos_bub() );
    if( !can_use( source ) ) {
        // please don't throw your pants...
        return effectiveness;
    }
    creature_tracker &creatures = get_creature_tracker();
    if( !targets_creature() ) {
        // There is no intended victim. A blocked corner of the range
        // rectangle must not displace a legal release or trigger movement.
        const map &here = get_map();
        const int range = source.throw_range( thrown_item );
        int best = 0;
        for( const tripoint_bub_ms &p : targetable_points( source ) ) {
            const int dist = rl_dist( source.pos_bub(), p );
            if( dist <= best || dist > range || !here.inbounds( p ) || !source.sees( here, p ) ||
                here.impassable( p ) || has_obstruction( source.pos_bub(), p, false ) ||
                !source.wont_hit_friend( p, thrown_item, true ) ) {
                continue;
            }
            const Creature *occupant = creatures.creature_at( p );
            if( occupant && source.sees( here, *occupant ) ) {
                continue;
            }
            effectiveness = npc_attack_rating( npc_attack_constants::base_throw_now + dist, p );
            best = dist;
            if( best == range ) {
                break;
            }
        }
        return effectiveness;
    }
    const temp_crafting_inventory &available_weapons = source.crafting_inventory( tripoint_bub_ms::zero,
            -1 );
    if( &thrown_item == best_weapon &&
        available_weapons.amount_of( thrown_item.typeId() ) <= 1 &&
        available_weapons.charges_of( thrown_item.typeId() ) <= 1 ) {
        // Don't throw if it's the best individual killy-thing we've got
        return effectiveness;
    }
    const int penalty = base_penalty( source );
    for( const tripoint_bub_ms &potential : targetable_points( source ) ) {
        if( Creature *critter = creatures.creature_at( potential ) ) {
            if( source.attitude_to( *critter ) != Creature::Attitude::HOSTILE ) {
                // no point in friendly fire!
                continue;
            }
            npc_attack_rating effectiveness_at_point = evaluate_tripoint( source, target,
                    potential );
            effectiveness_at_point -= penalty;
            if( effectiveness_at_point > effectiveness ) {
                effectiveness = effectiveness_at_point;
            }
        }
    }
    return effectiveness;
}

std::vector<npc_attack_rating> npc_attack_throw::all_evaluations( const npc &source,
        const Creature *target ) const
{
    std::vector<npc_attack_rating> effectiveness;
    if( !can_use( source ) ) {
        // please don't throw your pants...
        return effectiveness;
    }
    const int penalty = base_penalty( source );
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &potential : targetable_points( source ) ) {
        if( Creature *critter = creatures.creature_at( potential ) ) {
            if( source.attitude_to( *critter ) != Creature::Attitude::HOSTILE ) {
                // no point in friendly fire!
                continue;
            }
            npc_attack_rating effectiveness_at_point = evaluate_tripoint( source, target,
                    potential );
            effectiveness_at_point -= penalty;
            effectiveness.push_back( effectiveness_at_point );
        }
    }
    return effectiveness;
}

npc_attack_rating npc_attack_throw::evaluate_tripoint(
    const npc &source, const Creature *target, const tripoint_bub_ms &location ) const
{
    if( has_obstruction( source.pos_bub(), location ) ) {
        return npc_attack_rating( std::nullopt, location );
    }
    item single_item( thrown_item );
    if( single_item.count_by_charges() ) {
        single_item.charges = 1;
    }

    Creature::Attitude att = Creature::Attitude::NEUTRAL;
    const Creature *critter = get_creature_tracker().creature_at( location );
    if( critter ) {
        att = source.attitude_to( *critter );
    }

    if( att != Creature::Attitude::HOSTILE ) {
        // No point in throwing stuff at neutral/friendly targets
        return npc_attack_rating( std::nullopt, location );
    }

    if( source.rules.has_flag( ally_rule::avoid_friendly_fire ) &&
        !source.wont_hit_friend( location, thrown_item, true ) ) {
        // Avoid friendy fire
        return npc_attack_rating( std::nullopt, location );
    }

    const float throw_mult = throw_cost( source, single_item ) * source_speed_rating / 100.0f;
    const int damage = source.thrown_item_total_damage_raw( single_item );
    float dps = damage / throw_mult;
    const int distance_to_me = rl_dist( location, source.pos_bub() );
    float suitable_item_mult = -0.15f;
    if( distance_to_me > 1 ) {
        if( thrown_item.has_flag( flag_NPC_THROWN ) ) {
            suitable_item_mult = 0.08f * std::min( distance_to_me - 1, 5 );
        }
    } else {
        suitable_item_mult = -0.35f;
    }

    double potential = dps * ( 1.0 + suitable_item_mult );
    if( potential > 0.0f && critter && damage >= critter->get_hp() ) {
        potential *= npc_attack_constants::kill_modifier;
    }
    if( potential > 0.0f && target && critter && target->pos_bub() == critter->pos_bub() ) {
        potential *= npc_attack_constants::target_modifier;
    }
    return npc_attack_rating( static_cast<int>( std::round( potential ) ), location );
}
