// Monster movement code; essentially, the AI
#include "monster.h" // IWYU pragma: associated
#include "migo_tower_native.h"
#include "do_turn.h"

#include <algorithm>
#include <chrono>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "behavior.h"
#include "bandit_live_world_probe.h"
#include "bionics.h"
#include "calendar.h"
#include "cata_assert.h"
#include "cata_utility.h"
#include "character.h"
#include "creature_tracker.h"
#include "damage.h"
#include "debug.h"
#include "effect.h"
#include "enums.h"
#include "field.h"
#include "field_type.h"
#include "flesh_raptor_ai.h"
#include "game.h"
#include "gates.h"
#include "item.h"
#include "line.h"
#include "map.h"
#include "map_iterator.h"
#include "map_scale_constants.h"
#include "mapdata.h"
#include "mattack_common.h"
#include "messages.h"
#include "monfaction.h"
#include "mongroup.h"
#include "monster_oracle.h"
#include "mtype.h"
#include "npc.h"
#include "options.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "pimpl.h"
#include "point.h"
#include "rng.h"
#include "scent_map.h"
#include "scout_observation.h"
#include "sounds.h"
#include "string_formatter.h"
#include "tileray.h"
#include "translations.h"
#include "trap.h"
#include "type_id.h"
#include "units.h"
#include "vehicle.h"
#include "viewer.h"
#include "vpart_position.h"
#include "writhing_stalker_ai.h"
#include "zombie_rider_overmap_ai.h"
#include "weather.h"

static const damage_type_id damage_bash( "bash" );
static const damage_type_id damage_cut( "cut" );

static const itype_id zombie_rider_tainted_bone_arrow( "zombie_rider_tainted_bone_arrow" );

static const efftype_id effect_absorbed_acidic( "absorbed_acidic" );
static const efftype_id effect_bleed( "bleed" );
static const efftype_id effect_absorbed_electric( "absorbed_electric" );
static const efftype_id effect_bouldering( "bouldering" );
static const efftype_id effect_countdown( "countdown" );
static const efftype_id effect_cramped_space( "cramped_space" );
static const efftype_id effect_docile( "docile" );
static const efftype_id effect_downed( "downed" );
static const efftype_id effect_dragging( "dragging" );
static const efftype_id effect_grabbed( "grabbed" );
static const efftype_id effect_harnessed( "harnessed" );
static const efftype_id effect_immobilization( "immobilization" );
static const efftype_id effect_led_by_leash( "led_by_leash" );
static const efftype_id effect_monster_locked_on( "monster_locked_on" );
static const efftype_id effect_no_sight( "no_sight" );
static const efftype_id effect_operating( "operating" );
static const efftype_id effect_pacified( "pacified" );
static const efftype_id effect_psi_stunned( "psi_stunned" );
static const efftype_id effect_pushed( "pushed" );
static const efftype_id effect_run( "run" );
static const efftype_id effect_stumbled_into_invisible( "stumbled_into_invisible" );
static const efftype_id effect_stunned( "stunned" );

static const field_type_str_id field_fd_last_known( "fd_last_known" );

static const flag_id json_flag_AQUATIC( "AQUATIC" );
static const flag_id json_flag_CANNOT_ATTACK( "CANNOT_ATTACK" );
static const flag_id json_flag_CANNOT_MOVE( "CANNOT_MOVE" );
static const flag_id json_flag_FLIES( "FLIES" );
static const flag_id json_flag_GRAB( "GRAB" );
static const flag_id json_flag_GRAB_FILTER( "GRAB_FILTER" );

static const itype_id itype_gasoline( "gasoline" );
static const itype_id itype_napalm( "napalm" );
static const itype_id itype_pressurized_tank( "pressurized_tank" );

static const json_character_flag json_flag_SNOWWALKING( "SNOWWALKING" );

static const material_id material_iflesh( "iflesh" );

static const mtype_id mon_fungal_raptor( "mon_fungal_raptor" );
static const mtype_id mon_spawn_raptor( "mon_spawn_raptor" );
static const mtype_id mon_spawn_raptor_dusted( "mon_spawn_raptor_dusted" );
static const mtype_id mon_spawn_raptor_electric( "mon_spawn_raptor_electric" );
static const mtype_id mon_spawn_raptor_fungalize( "mon_spawn_raptor_fungalize" );
static const mtype_id mon_spawn_raptor_shady( "mon_spawn_raptor_shady" );
static const mtype_id mon_spawn_raptor_unstable( "mon_spawn_raptor_unstable" );
static const mtype_id mon_writhing_stalker( "mon_writhing_stalker" );
static const mtype_id mon_zombie_rider( "mon_zombie_rider" );

static const mfaction_str_id monfaction_player( "player" );

static const species_id species_FUNGUS( "FUNGUS" );
static const species_id species_ZOMBIE( "ZOMBIE" );

static const std::string zombie_rider_bone_bow_shot( "zombie_rider_bone_bow_shot" );

static const ter_str_id ter_t_lava( "t_lava" );
static const ter_str_id ter_t_pit( "t_pit" );
static const ter_str_id ter_t_pit_glass( "t_pit_glass" );
static const ter_str_id ter_t_pit_spiked( "t_pit_spiked" );

static bool hostile_ecology_diagnostic_logging_enabled()
{
    return debug_log_enabled( D_INFO, D_GAME );
}

// Keep stream arguments lazy: DebugLog itself cannot prevent their evaluation.
#define hostile_ecology_debug_log() \
    for( bool hostile_ecology_log_once = hostile_ecology_diagnostic_logging_enabled(); \
         hostile_ecology_log_once; hostile_ecology_log_once = false ) DebugLog( D_INFO, D_GAME )

bool monster::is_immune_field( const field_type_id &fid ) const
{
    if( fid == fd_fungal_haze ) {
        return has_flag( mon_flag_NO_BREATHE ) || type->in_species( species_FUNGUS );
    }
    if( fid == fd_fungicidal_gas ) {
        return !type->in_species( species_FUNGUS );
    }
    if( fid == fd_insecticidal_gas ) {
        return !made_of( material_iflesh ) || has_flag( mon_flag_INSECTICIDEPROOF );
    }
    if( fid == fd_web ) {
        return has_flag( mon_flag_WEBWALK );
    }
    if( fid == fd_sludge || fid == fd_sap ) {
        return flies();
    }
    const field_type &ft = fid.obj();
    if( ft.has_fume ) {
        return has_flag( mon_flag_NO_BREATHE );
    }
    if( ft.has_acid ) {
        return has_flag( mon_flag_ACIDPROOF ) || flies() ||
               has_effect( effect_absorbed_acidic );
    }
    if( ft.has_fire ) {
        return has_flag( mon_flag_FIREPROOF );
    }
    if( ft.has_elec ) {
        return has_flag( mon_flag_ELECTRIC ) || has_effect( effect_absorbed_electric );
    }
    if( ft.immune_mtypes.count( type->id ) > 0 ) {
        return true;
    }
    if( check_immunity_data( ft.immunity_data ) ) {
        return true;
    }
    // No specific immunity was found, so fall upwards
    return Creature::is_immune_field( fid );
}

static bool z_is_valid( int z )
{
    return z >= -OVERMAP_DEPTH && z <= OVERMAP_HEIGHT;
}

bool monster::will_move_to( map *here, const tripoint_bub_ms &p ) const
{
    const std::vector<field_type_id> impassable_field_ids =
        here->get_impassable_field_type_ids_at( p );

    for( const std::pair<const int_id<field_type>, field_entry> &pair :
         here->field_at( p ) ) {
        const field_type_id &fid = pair.first;
        const field_type &ft = fid.obj();
        if( ft.block_mtypes.count( type->id ) > 0 ) {
            return false;
        }
    }

    if( here->has_flag( ter_furn_flag::TFLAG_MON_AVOID_STRICT, p ) ) {
        return false;
    }

    if( !here->passable_skip_fields( p ) ||
        here->has_flag( ter_furn_flag::TFLAG_CLIMBABLE, p ) ||
        ( !impassable_field_ids.empty() &&
          !is_immune_fields( impassable_field_ids ) ) ) {
        if( digging() ) {
            if( !here->has_flag( ter_furn_flag::TFLAG_BURROWABLE, p ) ) {
                return false;
            }
        } else if( !( can_climb() &&
                      here->has_flag( ter_furn_flag::TFLAG_CLIMBABLE, p ) ) ) {
            return false;
        }
    }

    if( !here->has_vehicle_floor( p ) ) {
        if( !can_submerge() && !flies() &&
            here->has_flag( ter_furn_flag::TFLAG_DEEP_WATER, p ) ) {
            return false;
        }
    }

    // digging monster can ONLY move underground?
    if( digs() && !here->has_flag( ter_furn_flag::TFLAG_DIGGABLE, p ) &&
        !here->has_flag( ter_furn_flag::TFLAG_BURROWABLE, p ) ) {
        return false;
    }
    // one dimensional creatures can ONLY move in their home dimension
    if( has_flag( mon_flag_ONE_DIMENSIONAL_X ) &&
        ( !here->has_flag( ter_furn_flag::TFLAG_ONE_DIMENSIONAL_X, p ) ||
          // In the off chance a multidimensional vehicle enters a one dimensional
          // tile
          ( here->veh_at( p ) && !here->veh_at( pos_bub() ) ) ) ) {
        return false;
    }

    if( has_flag( mon_flag_ONE_DIMENSIONAL_Y ) &&
        ( !here->has_flag( ter_furn_flag::TFLAG_ONE_DIMENSIONAL_Y, p ) ||
          // In the off chance a multidimensional vehicle enters a one dimensional
          // tile
          ( here->veh_at( p ) && !here->veh_at( pos_bub() ) ) ) ) {
        return false;
    }
    if( has_flag( mon_flag_ONE_DIMENSIONAL_Z ) &&
        ( !here->has_flag( ter_furn_flag::TFLAG_ONE_DIMENSIONAL_Z, p ) ||
          // In the off chance a multidimensional vehicle enters a one dimensional
          // tile
          ( here->veh_at( p ) && !here->veh_at( pos_bub() ) ) ) ) {
        return false;
    }

    if( has_flag( mon_flag_AQUATIC ) &&
        ( !( here->has_flag( ter_furn_flag::TFLAG_SWIMMABLE, p ) ||
             here->has_flag( ter_furn_flag::TFLAG_SWIM_UNDER, p ) ) ||
          // AQUATIC (confined to water) monster avoid vehicles, unless they are
          // already underneath one
          ( here->veh_at( p ) && !here->veh_at( pos_bub() ) ) ) ) {
        return false;
    }

    if( has_flag( mon_flag_SUNDEATH ) && g->is_in_sunlight( here, p ) ) {
        return false;
    }

    if( get_size() > creature_size::medium &&
        here->has_flag_ter( ter_furn_flag::TFLAG_SMALL_PASSAGE, p ) ) {
        return false; // if a large critter, can't move through tight passages
    }

    return true;
}
bool monster::will_move_to( const tripoint_bub_ms &p ) const
{
    map &here = get_map();
    return monster::will_move_to( &here, p );
}
bool monster::know_danger_at( map *here, const tripoint_bub_ms &p ) const
{
    // Various avoiding behaviors.

    bool avoid_simple = has_flag( mon_flag_PATH_AVOID_DANGER );

    bool avoid_fire = avoid_simple || has_flag( mon_flag_PATH_AVOID_FIRE );
    bool avoid_fall = avoid_simple || has_flag( mon_flag_PATH_AVOID_FALL );
    bool avoid_sharp = avoid_simple || get_pathfinding_settings().avoid_sharp;

    bool avoid_dangerous_fields =
        get_pathfinding_settings().avoid_dangerous_fields;
    bool avoid_traps = get_pathfinding_settings().avoid_traps;

    // technically this will shortcut in evaluation from fire or fall
    // before hitting simple or complex but this is more explicit
    if( avoid_fire || avoid_fall || avoid_simple || avoid_traps ||
        avoid_dangerous_fields || avoid_sharp ) {
        const ter_id &target = here->ter( p );
        if( !here->has_vehicle_floor( p ) ) {
            // Don't enter lava if we have any concept of heat being bad
            if( avoid_fire && target == ter_t_lava ) {
                return false;
            }

            if( avoid_fall ) {
                // Don't throw ourselves off cliffs if we have a concept of falling
                if( !here->has_floor_or_water( p ) && !flies() ) {
                    return false;
                }

                // Don't enter open pits ever unless tiny, can fly or climb well
                if( !( type->size == creature_size::tiny || can_climb() ) &&
                    ( target == ter_t_pit || target == ter_t_pit_spiked ||
                      target == ter_t_pit_glass ) ) {
                    return false;
                }
            }

            // Some things are only avoided if we're not attacking
            if( get_player_character().pos_abs() != get_dest() ||
                attitude( &get_player_character() ) != MATT_ATTACK ) {
                // Sharp terrain is ignored while attacking
                if( avoid_sharp && here->has_flag( ter_furn_flag::TFLAG_SHARP, p ) &&
                    !( type->size == creature_size::tiny || flies() ||
                       get_armor_type( damage_cut, bodypart_id( "torso" ) ) >= 10 ) ) {
                    return false;
                }
            }

            // Don't step on any traps (if we can see)
            const trap &target_trap = here->tr_at( p );
            if( avoid_traps && has_flag( mon_flag_SEES ) && !target_trap.is_benign() &&
                here->has_floor_or_water( p ) ) {
                return false;
            }
        }

        const field &target_field = here->field_at( p );
        // Higher awareness is needed for identifying these as threats.
        if( avoid_dangerous_fields && is_dangerous_fields( target_field ) ) {
            return false;
        }

        // Without avoid_complex, only fire and electricity are checked for field
        // avoidance.
        if( avoid_fire && target_field.find_field( fd_fire ) &&
            !is_immune_field( fd_fire ) ) {
            return false;
        }
        if( avoid_simple && target_field.find_field( fd_electricity ) &&
            !is_immune_field( fd_electricity ) ) {
            return false;
        }
    }

    return true;
}

bool monster::know_danger_at( const tripoint_bub_ms &p ) const
{
    return monster::know_danger_at( &get_map(), p );
}

bool monster::can_reach_to( const tripoint_bub_ms &p ) const
{
    map &here = get_map();
    const tripoint_bub_ms &current_p = pos_bub();
    if( p.z() > posz() && z_is_valid( posz() ) ) {
        if( here.has_flag( ter_furn_flag::TFLAG_RAMP_UP,
                           p + tripoint_rel_ms::below ) ) {
            return true;
        }
        if( ( !here.has_flag( ter_furn_flag::TFLAG_GOES_UP, current_p ) &&
              here.has_floor( p ) ) ||
            ( here.has_flag( ter_furn_flag::TFLAG_DIFFICULT_Z, current_p ) &&
              !can_climb() ) ) {
            // can't go through the roof
            return false;
        }
    } else if( p.z() < posz() && z_is_valid( posz() ) ) {
        const tripoint_bub_ms above = p + tripoint::above;
        if( here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, above ) ) {
            return true;
        }
        if( ( !here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, current_p ) &&
              ( here.has_floor( above ) ||
                ( !flies() && !here.has_floor_or_water( above ) ) ) ) ||
            ( here.has_flag( ter_furn_flag::TFLAG_DIFFICULT_Z, current_p ) &&
              !can_climb() ) ) {
            // can't go through the floor
            // Check floors for flying monsters movement
            return false;
        }
    }
    return true;
}

bool monster::can_move_to( const tripoint_bub_ms &p ) const
{
    return can_reach_to( p ) && will_move_to( p );
}

float monster::rate_target( Creature &c, float best, bool smart ) const
{
    const map &here = get_map();

    const FastDistanceApproximation d =
        rl_dist_fast( pos_bub( here ), c.pos_bub( here ) );
    if( d <= 0 ) {
        return FLT_MAX;
    }

    // Check a very common and cheap case first
    if( !smart && d >= best ) {
        return FLT_MAX;
    }

    if( !sees( here, c ) ) {
        return FLT_MAX;
    }

    if( !smart ) {
        return static_cast<int>( d );
    }

    float power = c.power_rating();
    monster *mon = dynamic_cast<monster *>( &c );
    // Their attitude to us and not ours to them, so that bobcats won't get gunned
    // down
    if( mon != nullptr && mon->attitude_to( *this ) == Attitude::HOSTILE ) {
        power += 2;
    }

    if( power > 0 ) {
        return static_cast<int>( d ) / power;
    }

    return FLT_MAX;
}

struct monster_plan {
    explicit monster_plan( const monster &mon );

    // Bots are more intelligent than most living stuff
    bool smart_planning;

    bool fleeing;
    bool docile;

    const bool angers_hostile_weak;
    const bool fears_hostile_weak;
    const bool placate_hostile_weak;
    const int angers_hostile_near;
    const int angers_hostile_seen;

    bool group_morale;
    bool swarms;

    // 8.6f is rating for tank drone 60 tiles away, moose 16 or boomer 33
    float dist;

    int max_sight_range;

    const int angers_mating_season;
    const int angers_cub_threatened;
    const int fears_hostile_near;
    const int fears_hostile_seen;

    Creature *target = nullptr;
};

monster_plan::monster_plan( const monster &mon )
    : angers_hostile_weak(
          mon.type->has_anger_trigger( mon_trigger::HOSTILE_WEAK ) ),
      fears_hostile_weak( mon.type->has_fear_trigger( mon_trigger::HOSTILE_WEAK ) ),
      placate_hostile_weak(
          mon.type->has_placate_trigger( mon_trigger::HOSTILE_WEAK ) ),
      angers_hostile_near(
          mon.type->has_anger_trigger( mon_trigger::HOSTILE_CLOSE ) ? 5 : 0 ),
      angers_hostile_seen( mon.type->has_anger_trigger( mon_trigger::HOSTILE_SEEN )
                           ? rng( 0, 2 )
                           : 0 ),
      angers_mating_season(
          mon.type->has_anger_trigger( mon_trigger::MATING_SEASON ) ? 3 : 0 ),
      angers_cub_threatened(
          mon.type->has_anger_trigger( mon_trigger::PLAYER_NEAR_BABY ) ? 8 : 0 ),
      fears_hostile_near(
          mon.type->has_fear_trigger( mon_trigger::HOSTILE_CLOSE ) ? 5 : 0 ),
      fears_hostile_seen( mon.type->has_fear_trigger( mon_trigger::HOSTILE_SEEN )
                          ? rng( 0, 2 )
                          : 0 )
{
    smart_planning = mon.has_flag( mon_flag_PRIORITIZE_TARGETS );
    max_sight_range = std::max( mon.type->vision_day, mon.type->vision_night );
    dist = !smart_planning ? max_sight_range : 8.6f;
    fleeing = false;
    docile = mon.friendly != 0 && mon.has_effect( effect_docile );
    swarms = mon.has_flag( mon_flag_SWARMS );
    group_morale =
        mon.has_flag( mon_flag_GROUP_MORALE ) && mon.morale < mon.type->morale;
}

void monster::anger_hostile_seen( const monster_plan &mon_plan )
{
    if( mon_plan.fleeing ) {
        // runng away, too busy to be angry
        return;
    }

    // Decide that the player is too annoying, less likely than the other triggers
    if( mon_plan.angers_hostile_seen && x_in_y( anger, 200 ) ) {
        if( mon_plan.target->is_avatar() ) {
            add_msg_debug( debugmode::DF_MONSTER,
                           "%s's character aggro triggered by seeing you", name() );
        } else {
            add_msg_debug( debugmode::DF_MONSTER,
                           "%s's character aggro triggered by seeing %s", name(),
                           mon_plan.target->as_npc()->name );
        }
        aggro_character = true;
    }
}

void monster::anger_mating_season( const monster_plan &mon_plan )
{
    if( mon_plan.angers_mating_season > 0 && anger <= 30 ) {
        if( mating_angry() ) {
            anger += mon_plan.angers_mating_season;
            if( x_in_y( anger, 100 ) ) {
                add_msg_debug( debugmode::DF_MONSTER,
                               "%s's character aggro triggered by season", name() );
                aggro_character = true;
            }
        }
    }
}

void monster::anger_cub_threatened( monster_plan &mon_plan )
{
    if( mon_plan.angers_cub_threatened < 0 ) {
        // return early, not angered by cubs being threatened
        return;
    }

    for( monster &tmp : g->all_monsters() ) {
        bool is_baby = false;
        if( !type->baby_type.baby_monster.is_null() ) {
            is_baby = type->baby_type.baby_monster == tmp.type->id;
        }
        if( !type->baby_type.baby_monster_group.is_null() ) {
            is_baby = MonsterGroupManager::IsMonsterInGroup(
                          type->baby_type.baby_monster_group, tmp.type->id );
        }
        if( is_baby ) {
            // baby nearby; is the player too close?
            mon_plan.dist = tmp.rate_target( *mon_plan.target, mon_plan.dist,
                                             mon_plan.smart_planning );
            if( mon_plan.dist <= 3 ) {
                // proximity to baby; monster gets furious and less likely to flee
                anger += mon_plan.angers_cub_threatened;
                morale += mon_plan.angers_cub_threatened / 2;
                add_msg_debug( debugmode::DF_MONSTER,
                               "%s's character aggro triggered by threatening %s",
                               name(), tmp.name() );
                aggro_character = true;
            }
        }
    }
}

bool monster::mating_angry() const
{
    bool mating_angry = false;
    season_type season = season_of_year( calendar::turn );
    for( const std::string &elem : type->baby_flags ) {
        if( ( season == SUMMER && elem == "SUMMER" ) ||
            ( season == WINTER && elem == "WINTER" ) ||
            ( season == SPRING && elem == "SPRING" ) ||
            ( season == AUTUMN && elem == "AUTUMN" ) ) {
            mating_angry = true;
            break;
        }
    }
    return mating_angry;
}

static bool is_flesh_raptor( const monster &raptor )
{
    return raptor.type->id == mon_spawn_raptor || raptor.type->id == mon_spawn_raptor_shady ||
           raptor.type->id == mon_spawn_raptor_unstable ||
           raptor.type->id == mon_spawn_raptor_electric ||
           raptor.type->id == mon_spawn_raptor_dusted ||
           raptor.type->id == mon_spawn_raptor_fungalize ||
           raptor.type->id == mon_fungal_raptor;
}

static int flesh_raptor_orbit_crowding( const monster &raptor, const Creature &target,
                                        const tripoint_bub_ms &candidate )
{
    const tripoint_bub_ms target_pos = target.pos_bub();
    const int candidate_x = candidate.x() - target_pos.x();
    const int candidate_y = candidate.y() - target_pos.y();
    int crowding = 0;

    for( const monster &other : g->all_monsters() ) {
        if( &other == &raptor ) {
            continue;
        }
        const int other_distance = rl_dist( other.pos_bub(), target_pos );
        if( other_distance > 7 ) {
            continue;
        }
        const int other_x = other.pos_bub().x() - target_pos.x();
        const int other_y = other.pos_bub().y() - target_pos.y();
        if( candidate_x * other_x + candidate_y * other_y > 0 ) {
            ++crowding;
        }
        if( rl_dist( other.pos_bub(), candidate ) <= 2 ) {
            crowding += 2;
        }
    }

    return crowding;
}

static bool apply_flesh_raptor_plan( monster &raptor, map &here, Creature &target )
{
    if( !is_flesh_raptor( raptor ) || target.posz() != raptor.posz() || !raptor.sees( here, target ) ) {
        return false;
    }

    const int distance_to_target = rl_dist( raptor.pos_bub(), target.pos_bub() );
    if( distance_to_target <= 1 && !raptor.has_effect( effect_run ) ) {
        return false;
    }

    std::vector<flesh_raptor::orbit_candidate> candidates;
    const tripoint_bub_ms target_pos = target.pos_bub();
    const tripoint_bub_ms raptor_pos = raptor.pos_bub();
    const tripoint_abs_ms target_abs = target.pos_abs();
    if( !raptor.has_effect( effect_run ) && raptor.get_dest() == target_abs &&
        distance_to_target > 1 && distance_to_target <= 6 ) {
        hostile_ecology_debug_log() << "flesh_raptor live_plan: decision=swoop"
                                    << " reason=committed_swoop_path"
                                    << " distance=" << distance_to_target
                                    << " candidates=0 score=0 run=no held=no eval_us=0" << '\n';
        return true;
    }
    const bool has_held_destination = raptor.wandf > 0;
    const tripoint_bub_ms held_destination = has_held_destination ? here.get_bub( raptor.wander_pos ) :
            raptor_pos;
    creature_tracker &creatures = get_creature_tracker();

    for( const tripoint_bub_ms &candidate : here.points_in_radius( target_pos, 6 ) ) {
        if( candidate.z() != raptor.posz() || !here.inbounds( candidate ) ) {
            continue;
        }
        const int candidate_distance = rl_dist( candidate, target_pos );
        if( candidate_distance < 4 || candidate_distance > 6 ) {
            continue;
        }
        if( !raptor.can_move_to( candidate ) ) {
            continue;
        }
        const Creature *occupant = creatures.creature_at( candidate, true );
        if( occupant != nullptr && occupant != &raptor ) {
            continue;
        }
        candidates.push_back( flesh_raptor::orbit_candidate{ candidate.x() - target_pos.x(),
                              candidate.y() - target_pos.y(), candidate_distance,
                              rl_dist( raptor_pos, candidate ),
                              flesh_raptor_orbit_crowding( raptor, target, candidate ),
                              has_held_destination &&held_destination == candidate,
                              "" } );
    }

    const int current_turn = to_turns<int>( calendar::turn - calendar::turn_zero );
    const int cadence_phase = std::abs( current_turn + raptor.pos_abs().x() + raptor.pos_abs().y() ) %
                              6;
    const flesh_raptor::orbit_context ctx{ raptor_pos.x() - target_pos.x(),
                                           raptor_pos.y() - target_pos.y(),
                                           distance_to_target,
                                           raptor.has_effect( effect_run ) || distance_to_target < 4,
                                           cadence_phase };
    const auto perf_started = std::chrono::steady_clock::now();
    const flesh_raptor::orbit_response response = flesh_raptor::choose_orbit_destination( ctx,
            candidates );
    const auto perf_done = std::chrono::steady_clock::now();
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>( perf_done -
                            perf_started ).count();

    hostile_ecology_debug_log() << "flesh_raptor live_plan: decision="
                                << ( response.next == flesh_raptor::decision::orbit ? "orbit" :
                                     response.next == flesh_raptor::decision::swoop ? "swoop" : "fallback" )
                                << " reason=" << response.reason
                                << " distance=" << distance_to_target
                                << " candidates=" << candidates.size()
                                << " score=" << response.score
                                << " chosen_rel="
                                << ( response.has_candidate ? response.chosen.rel_x : 0 ) << ','
                                << ( response.has_candidate ? response.chosen.rel_y : 0 )
                                << " chosen_distance="
                                << ( response.has_candidate ? response.chosen.distance_to_target : 0 )
                                << " chosen_crowding="
                                << ( response.has_candidate ? response.chosen.crowding : 0 )
                                << " run=" << ( raptor.has_effect( effect_run ) ? "yes" : "no" )
                                << " held=" << ( has_held_destination ? "yes" : "no" )
                                << " eval_us=" << elapsed_us << '\n';

    if( response.next == flesh_raptor::decision::fallback ) {
        return false;
    }
    if( response.next == flesh_raptor::decision::swoop ) {
        raptor.set_dest( target_abs );
        raptor.wandf = 0;
        return true;
    }

    const tripoint_bub_ms orbit_destination = target_pos + point( response.chosen.rel_x,
            response.chosen.rel_y );
    const tripoint_abs_ms orbit_destination_abs = here.get_abs( orbit_destination );
    raptor.set_dest( orbit_destination_abs );
    raptor.wander_pos = orbit_destination_abs;
    raptor.wandf = std::max( raptor.wandf, 3 );
    return true;
}

static bool writhing_stalker_bright_exposure( const map &here, const tripoint_bub_ms &pos )
{
    static const int dim_light = round( .75 * default_daylight_level() );
    return round( here.ambient_light_at( pos ) ) >= dim_light;
}

static bool writhing_stalker_has_cover_or_clutter( map &here, const tripoint_bub_ms &pos )
{
    for( const tripoint_bub_ms &nearby : here.points_in_radius( pos, 1 ) ) {
        if( nearby == pos || !here.inbounds( nearby ) ) {
            continue;
        }
        if( here.impassable_ter_furn( nearby ) || here.move_cost( nearby ) > 2 ||
            !here.is_transparent_wo_fields( nearby ) ) {
            return true;
        }
    }
    return false;
}

struct writhing_stalker_pressure_sample {
    writhing_stalker::actor_identity actor = 0;
    writhing_stalker::actor_identity target = 0;
    tripoint_abs_ms position;
    int turn = 0;
};

struct writhing_stalker_pressure_position {
    writhing_stalker::actor_identity actor = 0;
    tripoint_abs_ms position;
};

struct writhing_stalker_pressure_memory {
    writhing_stalker::actor_identity target = 0;
    int turn = -1;
    bool had_pressure = false;
    std::vector<writhing_stalker_pressure_position> qualified;
    std::vector<writhing_stalker_pressure_sample> samples;
};

static std::unordered_map<writhing_stalker::actor_identity, writhing_stalker_pressure_memory>
writhing_stalker_pressure_memories;

static void writhing_stalker_prune_pressure_memories( const int now_turn )
{
    std::unordered_set<writhing_stalker::actor_identity> live_monsters;
    for( const monster &mon : g->all_monsters() ) {
        if( !mon.is_dead() ) {
            live_monsters.insert( mon.get_identity() );
        }
    }
    for( auto memory_it = writhing_stalker_pressure_memories.begin();
         memory_it != writhing_stalker_pressure_memories.end(); ) {
        if( live_monsters.count( memory_it->first ) == 0 ) {
            memory_it = writhing_stalker_pressure_memories.erase( memory_it );
            continue;
        }
        std::vector<writhing_stalker_pressure_sample> &samples = memory_it->second.samples;
        samples.erase( std::remove_if( samples.begin(), samples.end(),
        [&live_monsters, now_turn]( const writhing_stalker_pressure_sample & sample ) {
            return live_monsters.count( sample.actor ) == 0 || sample.turn > now_turn ||
                   now_turn - sample.turn > 3;
        } ), samples.end() );
        ++memory_it;
    }
}

static bool writhing_stalker_watches( const monster &stalker, const Creature &target,
                                     scout_observation::site_reader &reader );

static const writhing_stalker_pressure_memory &writhing_stalker_observe_pressure(
    const monster &stalker, map &here, const Creature &target,
    scout_observation::site_reader *reader = nullptr )
{
    const int now = to_turn<int>( calendar::turn );
    writhing_stalker_prune_pressure_memories( now );
    if( writhing_stalker_pressure_memories.size() >= 512 &&
        writhing_stalker_pressure_memories.find( stalker.get_identity() ) ==
        writhing_stalker_pressure_memories.end() ) {
        writhing_stalker_pressure_memories.erase( writhing_stalker_pressure_memories.begin() );
    }
    const auto memory_it = writhing_stalker_pressure_memories.emplace(
                               stalker.get_identity(), writhing_stalker_pressure_memory{} ).first;
    writhing_stalker_pressure_memory &memory = memory_it->second;
    if( memory.target == target.get_identity() && memory.turn == now ) {
        return memory;
    }
    memory.had_pressure = memory.target == target.get_identity() && !memory.qualified.empty();
    memory.target = target.get_identity();
    memory.turn = now;
    memory.qualified.clear();
    memory.samples.erase( std::remove_if( memory.samples.begin(), memory.samples.end(),
    [&target]( const writhing_stalker_pressure_sample & sample ) {
        return sample.target != target.get_identity();
    } ), memory.samples.end() );
    for( const monster &other : g->all_monsters() ) {
        if( &other == &stalker || other.type->id == mon_writhing_stalker ||
            !other.type->in_species( species_ZOMBIE ) || other.is_dead() ||
            other.is_hallucination() || other.attitude_to( target ) != Creature::Attitude::HOSTILE ) {
            continue;
        }
        // Both views are required for the pressure sample.  Check the native
        // local view first so an occluded target does not require an isolated
        // lighting projection for the stalker's view of this creature.
        const bool visible = other.sees( here, target ) &&
                             ( reader ? writhing_stalker_watches( stalker, other, *reader ) :
                               writhing_stalker::can_observe_actor( stalker, other ) );
        const bool recent_attack = writhing_stalker::has_recent_observed_attack( &stalker, &other,
                                   &target, now, 3 );
        const bool same_target = recent_attack ||
                                 ( const_cast<monster &>( other ).attack_target() == &target &&
                                   other.get_dest() == target.pos_abs() );
        const int distance = rl_dist( other.pos_bub(), target.pos_bub() );
        const auto previous = std::find_if( memory.samples.begin(), memory.samples.end(),
        [&other, &target]( const writhing_stalker_pressure_sample & sample ) {
            return sample.actor == other.get_identity() && sample.target == target.get_identity();
        } );
        const bool distinct_recent_position = previous != memory.samples.end() &&
                                              now > previous->turn && now - previous->turn <= 3 &&
                                              distance < rl_dist( previous->position, target.pos_abs() ) &&
                                              distance > 1 && distance <= 8 &&
                                              here.clear_path( other.pos_bub(), target.pos_bub(),
                                                      std::max( 1, distance ), 1, 100 );
        const bool qualified = writhing_stalker::is_meaningful_pressure(
                                   writhing_stalker::pressure_observation{ true, visible, same_target,
                                           recent_attack, distinct_recent_position } );
        if( !visible ) {
            continue;
        }
        if( previous == memory.samples.end() ) {
            memory.samples.push_back( writhing_stalker_pressure_sample{ other.get_identity(), target.get_identity(),
                                      other.pos_abs(), now } );
        } else {
            previous->position = other.pos_abs();
            previous->turn = now;
        }
        if( qualified ) {
            memory.qualified.push_back( writhing_stalker_pressure_position{ other.get_identity(),
                                        other.pos_abs() } );
        }
    }
    return memory;
}

int writhing_stalker::observed_zombie_pressure( const monster &stalker, map &here,
        const Creature &target )
{
    return static_cast<int>( writhing_stalker_observe_pressure( stalker, here, target ).qualified.size() );
}

void writhing_stalker::reset_transient_pressure_history()
{
    writhing_stalker_pressure_memories.clear();
}

std::size_t writhing_stalker::transient_pressure_sample_count()
{
    std::size_t total = 0;
    for( const auto &entry : writhing_stalker_pressure_memories ) {
        total += entry.second.samples.size();
    }
    return total;
}

static int writhing_stalker_allied_support_nearby( const monster &stalker, map &here,
        const Creature &target, scout_observation::site_reader &reader )
{
    const Character *target_character = target.as_character();
    if( target_character == nullptr ) {
        return 0;
    }

    int support = 0;
    const auto consider = [&]( const Character & guy ) {
        if( &guy == target_character || guy.is_dead_state() ) {
            return;
        }
        if( guy.attitude_to( target ) == Creature::Attitude::FRIENDLY &&
            rl_dist( guy.pos_abs(), target.pos_abs() ) <= 6 && guy.sees( here, target ) &&
            writhing_stalker_watches( stalker, guy, reader ) ) {
            ++support;
        }
    };
    consider( get_player_character() );
    for( const npc &guy : g->all_npcs() ) {
        consider( guy );
    }
    return support;
}

static const std::string
writhing_stalker_loiter_since( "caol_writhing_stalker_loiter_since" );
static const std::string
writhing_stalker_counterpressure_count_key( "caol_writhing_stalker_counterpressure_count" );
static const std::string
writhing_stalker_counterpressure_turn_key( "caol_writhing_stalker_counterpressure_turn" );
static const std::string
writhing_stalker_counterpressure_resolution_key( "caol_writhing_stalker_counterpressure_resolution" );

static int writhing_stalker_int_value( const monster &stalker, const std::string &key )
{
    const diag_value *value = stalker.maybe_get_value( key );
    return value == nullptr ? 0 : std::max( 0, static_cast<int>( value->dbl() ) );
}

static int writhing_stalker_burst_count( const monster &stalker )
{
    return stalker.writhing_stalker_state().attempts_spent;
}

static const char *writhing_stalker_intent_name( const writhing_stalker::handoff_intent intent )
{
    switch( intent ) {
        case writhing_stalker::handoff_intent::none:
            return "none";
        case writhing_stalker::handoff_intent::overmatched_stalk:
            return "overmatched_stalk";
        case writhing_stalker::handoff_intent::shadowing:
            return "shadowing";
        case writhing_stalker::handoff_intent::opportunity_probe:
            return "opportunity_probe";
        case writhing_stalker::handoff_intent::committed_ambush:
            return "committed_ambush";
        case writhing_stalker::handoff_intent::spent_disengage:
            return "spent_disengage";
    }
    return "none";
}

static bool writhing_stalker_counterpressure_recent( const monster &stalker )
{
    const int last_turn = writhing_stalker_int_value( stalker,
                          writhing_stalker_counterpressure_turn_key );
    return writhing_stalker_int_value( stalker, writhing_stalker_counterpressure_count_key ) > 0 &&
           to_turn<int>( calendar::turn ) - last_turn <= 3;
}

// A strike plan owns the rush only until the first actual attack (hit or miss).
static bool writhing_stalker_rushing( const writhing_stalker::persistent_state &state )
{
    return state.phase == writhing_stalker::lifecycle_phase::attacking &&
           state.attempts_spent == 0;
}

static void writhing_stalker_break_contact( monster &stalker, const int now_turn )
{
    stalker.remove_value( writhing_stalker_loiter_since );
    auto &state = stalker.writhing_stalker_state();
    if( writhing_stalker_rushing( state ) ) {
        state.phase = writhing_stalker::lifecycle_phase::shadowing;
        state.phase_entered_turn = now_turn;
        state.has_committed_waypoint = false;
        stalker.unset_dest();
    }
}

void writhing_stalker::record_attack_attempt( monster &stalker )
{
    if( stalker.type->id == mon_writhing_stalker ) {
        writhing_stalker::persistent_state &state = stalker.writhing_stalker_state();
        // Retire only the previous retreat's executable carriers; a genuine
        // sound remains independently owned even at the same coordinate.
        if( state.has_retreat_waypoint ) {
            if( stalker.has_dest() && stalker.get_dest() == state.retreat_waypoint ) {
                stalker.unset_dest();
            }
            if( !stalker.provocative_sound && stalker.wander_pos == state.retreat_waypoint ) {
                stalker.wander_to( stalker.pos_abs(), 0 );
            }
        }
        writhing_stalker::advance_active_work( stalker, to_turn<int>( calendar::turn ) );
        state.record_attack( to_turn<int>( calendar::turn ) );
    }
}

void writhing_stalker::record_counterpressure_attempt( monster &stalker,
        const Creature &attacker, const resolution_id resolution )
{
    // A direct human attack is pressure even when this predator is fleeing:
    // Character::attitude_to maps a fleeing monster to NEUTRAL. Keep the
    // relation check for non-human attackers and never treat a friendly pet
    // as a hostile stalker.
    const bool human_attack = attacker.as_character() != nullptr && stalker.friendly == 0;
    if( stalker.type->id != mon_writhing_stalker ||
        ( !human_attack && attacker.attitude_to( stalker ) != Creature::Attitude::HOSTILE ) ||
        !stalker.sees( get_map(), attacker ) ) {
        return;
    }
    const diag_value *last_resolution = stalker.maybe_get_value(
                                            writhing_stalker_counterpressure_resolution_key );
    if( last_resolution != nullptr && last_resolution->dbl() == static_cast<double>( resolution ) ) {
        return;
    }
    const int count = writhing_stalker_int_value( stalker,
                      writhing_stalker_counterpressure_count_key );
    stalker.set_value( writhing_stalker_counterpressure_count_key, count + 1 );
    stalker.set_value( writhing_stalker_counterpressure_turn_key, to_turn<int>( calendar::turn ) );
    stalker.set_value( writhing_stalker_counterpressure_resolution_key,
                       static_cast<double>( resolution ) );
    if( human_attack && bandit_live_world_probe::transition_events_enabled() ) {
        bandit_live_world_probe::transition_event event;
        event.domain = "stalker_counterattack";
        event.transition = "observed_human_attack";
        event.reason = "resolution=" + std::to_string( resolution ) +
                       " moves=" + std::to_string( stalker.get_moves() ) +
                       " attacker_relation=" + std::to_string( static_cast<int>(
                               attacker.attitude_to( stalker ) ) ) +
                       " morale=" + std::to_string( stalker.morale ) +
                       " anger=" + std::to_string( stalker.anger ) +
                       " stalker=" + stalker.pos_abs().to_string_writable() +
                       " attacker=" + attacker.pos_abs().to_string_writable();
        event.turn = to_turn<int>( calendar::turn );
        event.game_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
        event.actor_ids = { static_cast<std::int64_t>( stalker.get_identity() ),
                            static_cast<std::int64_t>( attacker.get_identity() ) };
        bandit_live_world_probe::record_live_transition_event( std::move( event ) );
    }
}

static writhing_stalker::live_context writhing_stalker_live_context( monster &stalker,
        map &here, Creature &target, const bool sees_target, const int zombie_pressure,
        scout_observation::site_reader &reader )
{
    writhing_stalker::live_context ctx;
    const writhing_stalker::persistent_state &state = stalker.writhing_stalker_state();
    const int now_turn = to_turn<int>( calendar::turn );
    const tripoint_bub_ms stalker_pos = stalker.pos_bub();
    const bool has_recognized_observation = state.has_last_observed_position &&
                                            state.evidence_target == target.get_identity();
    // An unseen plan target is not a current observation. Keep live routing
    // anchored to the last recognized position rather than its hidden
    // current coordinate.
    const tripoint_bub_ms target_pos = sees_target ? target.pos_bub() :
                                       has_recognized_observation ? here.get_bub( state.last_observed_position ) :
                                       stalker_pos;
    const int distance = rl_dist( stalker_pos, target_pos );
    const bool heard_recent_target = stalker.provocative_sound && stalker.wandf > 0 &&
                                     rl_dist( stalker.wander_pos, target.pos_abs() ) <= 8;

    ctx.has_believable_local_evidence = sees_target || heard_recent_target ||
                                        ( has_recognized_observation &&
                                          now_turn - state.evidence_turn <= 200 );
    ctx.overmap_intent = state.phase == writhing_stalker::lifecycle_phase::retreating ||
                         state.phase == writhing_stalker::lifecycle_phase::cooldown ?
                         writhing_stalker::handoff_intent::spent_disengage :
                         state.phase == writhing_stalker::lifecycle_phase::approaching ||
                         state.phase == writhing_stalker::lifecycle_phase::attacking ?
                         writhing_stalker::handoff_intent::committed_ambush :
                         state.phase == writhing_stalker::lifecycle_phase::shadowing ||
                         state.phase == writhing_stalker::lifecycle_phase::searching ?
                         writhing_stalker::handoff_intent::shadowing :
                         writhing_stalker::handoff_intent::none;
    ctx.has_overmap_interest_footing = state.has_last_observed_position &&
                                       state.evidence_target == target.get_identity();
    ctx.overmap_stalk_distance_omt = state.has_committed_waypoint ?
                                     rl_dist( stalker.pos_abs(), state.committed_waypoint ) / 24 : 0;
    const int turns_per_minute = std::max( 1, to_turn<int>( calendar::turn_zero + 1_minutes ) );
    ctx.overmap_cooldown_minutes = state.cooldown_active( now_turn ) ?
                                   ( state.cooldown_until_turn - now_turn + turns_per_minute - 1 ) /
                                   turns_per_minute : 0;
    ctx.overmap_threat_memory = state.phase == writhing_stalker::lifecycle_phase::retreating ? 1 : 0;
    ctx.evidence_age_minutes = state.evidence_turn < 0 ? 0 :
                               std::max( 0, ( now_turn - state.evidence_turn ) / turns_per_minute );
    ctx.distance_to_target = distance;
    ctx.target_in_bright_exposure = writhing_stalker_bright_exposure( here, target_pos );
    ctx.stalker_in_bright_exposure = writhing_stalker_bright_exposure( here, stalker_pos );
    // Watching the encounter with clairvoyance should not give the Stalker away.
    const Character *observer = target.as_character();
    ctx.target_has_focus = sees_target && ( observer && observer->clairvoyance() > 0 ?
                                            target.sees_without_clairvoyance( here, stalker ) :
                                            target.sees( here, stalker ) );
    ctx.direct_open_route_available = here.clear_path( stalker_pos, target_pos, std::max( 1, distance ),
                                      1, 100 );
    ctx.cover_route_available = writhing_stalker_has_cover_or_clutter( here, stalker_pos ) ||
                                writhing_stalker_has_cover_or_clutter( here, target_pos );
    ctx.edge_route_available = here.is_outside( stalker_pos ) != here.is_outside( target_pos );
    ctx.forced_no_cover = ctx.direct_open_route_available && !ctx.cover_route_available &&
                          !ctx.edge_route_available;
    ctx.open_exposure = ctx.forced_no_cover;
    ctx.zombie_pressure = zombie_pressure;
    ctx.allied_support_nearby = writhing_stalker_allied_support_nearby( stalker, here, target, reader );
    ctx.quiet_side_cutoff_available = ctx.zombie_pressure > 0 &&
                                      ( ctx.cover_route_available || ctx.edge_route_available );
    ctx.near_cover_or_clutter = writhing_stalker_has_cover_or_clutter( here, target_pos );
    ctx.stalker_hurt = stalker.hp_percentage() <= 55;
    ctx.counterpressure_recent = writhing_stalker_counterpressure_recent( stalker );
    ctx.on_cooldown = stalker.has_effect( effect_run ) || state.cooldown_active( now_turn );
    ctx.burst_strikes = writhing_stalker_burst_count( stalker );
    ctx.night_outside_reachable_target = !ctx.target_in_bright_exposure &&
                                         here.is_outside( target_pos ) &&
                                         ctx.direct_open_route_available;

    if( Character *target_character = target.as_character() ) {
        ctx.player_bleeding = target_character->has_effect( effect_bleed );
        ctx.player_hurt = target_character->hp_percentage() <= 70;
        ctx.player_low_stamina = target_character->get_stamina() < target_character->get_stamina_max() / 3;
        ctx.player_distracted = !target_character->activity.is_null();
        ctx.player_noisy = heard_recent_target;
    }

    return ctx;
}

static bool writhing_stalker_reachable_dark_tile( const monster &stalker, map &here,
        const tripoint_bub_ms &tile, int &route_budget )
{
    if( tile.z() != stalker.posz() || !here.inbounds( tile ) ||
        !stalker.can_move_to( tile ) || !stalker.know_danger_at( &here, tile ) ||
        writhing_stalker_bright_exposure( here, tile ) ) {
        return false;
    }
    const Creature *occupant = get_creature_tracker().creature_at( tile, true );
    if( occupant && occupant != &stalker ) {
        return false;
    }
    if( here.get_abs( tile ) == stalker.pos_abs() ) {
        return true;
    }
    if( route_budget == 0 ) {
        return false;
    }
    --route_budget;
    const auto route = here.route( stalker, pathfinding_target::point( tile ) );
    return !route.empty() && route.back() == tile;
}

static tripoint_abs_ms writhing_stalker_shadow_destination( monster &stalker, map &here,
        Creature &target, bool &found )
{
    found = false;
    const tripoint_bub_ms target_pos = target.pos_bub();
    std::vector<writhing_stalker::relative_point> zombies;
    for( const writhing_stalker_pressure_position &other : writhing_stalker_observe_pressure( stalker,
            here, target ).qualified ) {
        const tripoint_bub_ms local_position = here.get_bub( other.position );
        if( here.inbounds( local_position ) ) {
            zombies.push_back( writhing_stalker::relative_point{ local_position.x() - target_pos.x(),
                               local_position.y() - target_pos.y(), 1 } );
        }
    }

    const auto pressure = writhing_stalker::evaluate_quiet_side( zombies );
    int route_budget = 6;
    for( bool quiet_only : { true, false } ) {
        if( quiet_only && !pressure.has_dominant_pressure ) {
            continue;
        }
        for( const tripoint_bub_ms &candidate : here.points_in_radius( target_pos, 4 ) ) {
            const int distance = rl_dist( candidate, target_pos );
            const auto offset = candidate - target_pos;
            const bool quiet = sgn( offset.x() ) * pressure.quiet_x +
                               sgn( offset.y() ) * pressure.quiet_y > 0;
            if( distance < 2 || distance > 4 ||
                ( pressure.has_dominant_pressure && quiet != quiet_only ) ) {
                continue;
            }
            if( writhing_stalker_reachable_dark_tile( stalker, here, candidate, route_budget ) ) {
                found = true;
                return here.get_abs( candidate );
            }
        }
    }

    std::vector<writhing_stalker::quiet_candidate> candidates;
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &candidate : here.points_in_radius( target_pos, 4 ) ) {
        if( candidate.z() != stalker.posz() || !here.inbounds( candidate ) ) {
            continue;
        }
        const int target_distance = rl_dist( candidate, target_pos );
        if( target_distance < 2 || target_distance > 4 ) {
            continue;
        }
        const Creature *occupant = creatures.creature_at( candidate, true );
        if( occupant || !stalker.can_move_to( candidate ) ) {
            continue;
        }
        candidates.push_back( writhing_stalker::quiet_candidate{ candidate.x() - target_pos.x(),
                              candidate.y() - target_pos.y(), rl_dist( stalker.pos_bub(), candidate ),
                              true, false,
                              writhing_stalker_has_cover_or_clutter( here, candidate ),
                              !target.sees( here, candidate ), writhing_stalker_bright_exposure( here, candidate ),
                              0 } );
    }

    const writhing_stalker::quiet_candidate_report cutoff =
        writhing_stalker::choose_quiet_side_cutoff( zombies, candidates );
    hostile_ecology_debug_log() << "writhing_stalker quiet_cutoff:"
                                << " pressure_x=" << cutoff.pressure.pressure_x
                                << " pressure_y=" << cutoff.pressure.pressure_y
                                << " pressure_count=" << cutoff.pressure.pressure_count
                                << " dominant=" << ( cutoff.pressure.has_dominant_pressure ? "yes" : "no" )
                                << " ambiguous=" << ( cutoff.pressure.ambiguous_pressure ? "yes" : "no" )
                                << " quiet_x=" << cutoff.pressure.quiet_x
                                << " quiet_y=" << cutoff.pressure.quiet_y
                                << " has_candidate=" << ( cutoff.has_candidate ? "yes" : "no" )
                                << " chosen_rel_x=" << ( cutoff.has_candidate ? cutoff.chosen.rel_x : 0 )
                                << " chosen_rel_y=" << ( cutoff.has_candidate ? cutoff.chosen.rel_y : 0 )
                                << " score=" << cutoff.score
                                << " quiet_alignment=" << cutoff.quiet_alignment
                                << " crowding_penalty=" << cutoff.crowding_penalty
                                << " reason=" << cutoff.reason << '\n';
    if( cutoff.has_candidate ) {
        found = true;
        return here.get_abs( target_pos + point( cutoff.chosen.rel_x, cutoff.chosen.rel_y ) );
    }

    return here.get_abs( stalker.pos_bub() );
}

static tripoint_abs_ms writhing_stalker_retreat_destination( const monster &stalker, map &here,
        const Creature &target, const int desired_distance )
{
    const tripoint_bub_ms stalker_pos = stalker.pos_bub();
    const tripoint_bub_ms target_pos = target.pos_bub();
    const int current_distance = rl_dist( stalker_pos, target_pos );
    const int away_x = sgn( stalker_pos.x() - target_pos.x() );
    const int away_y = sgn( stalker_pos.y() - target_pos.y() );
    int route_budget = 6;
    if( current_distance >= desired_distance ) {
        if( writhing_stalker_bright_exposure( here, stalker_pos ) ) {
            for( const tripoint_bub_ms &candidate : here.points_in_radius( stalker_pos, 3 ) ) {
                if( rl_dist( candidate, target_pos ) >= current_distance &&
                    writhing_stalker_reachable_dark_tile( stalker, here, candidate, route_budget ) ) {
                    return here.get_abs( candidate );
                }
            }
        }
        return stalker.pos_abs();
    }
    for( const tripoint_bub_ms &candidate : here.points_in_radius( target_pos, desired_distance ) ) {
        const auto offset = candidate - target_pos;
        if( rl_dist( candidate, target_pos ) == desired_distance &&
            sgn( offset.x() ) * away_x + sgn( offset.y() ) * away_y > 0 &&
            writhing_stalker_reachable_dark_tile( stalker, here, candidate, route_budget ) ) {
            return here.get_abs( candidate );
        }
    }
    // Watching can recognize prey beyond the short retreat radius. A cautious
    // observer falls back to separation when no nearby darkness is reachable.
    const int minimum_distance = std::max( 4, desired_distance - 4 );
    const int maximum_distance = std::max( desired_distance, minimum_distance );
    creature_tracker &creatures = get_creature_tracker();

    tripoint_bub_ms best = stalker_pos;
    int best_score = INT_MIN;
    for( const tripoint_bub_ms &candidate : here.points_in_radius( target_pos, maximum_distance ) ) {
        if( candidate.z() != stalker.posz() || !here.inbounds( candidate ) ) {
            continue;
        }
        const int target_distance = rl_dist( candidate, target_pos );
        if( target_distance < minimum_distance || target_distance > maximum_distance ) {
            continue;
        }
        if( !stalker.can_move_to( candidate ) ) {
            continue;
        }
        const Creature *occupant = creatures.creature_at( candidate, true );
        if( occupant != nullptr && occupant != &stalker ) {
            continue;
        }

        const int rel_x = sgn( candidate.x() - target_pos.x() );
        const int rel_y = sgn( candidate.y() - target_pos.y() );
        const int alignment = rel_x * away_x + rel_y * away_y;
        const int distance_score = target_distance <= desired_distance ? target_distance * 12 :
                                   desired_distance * 12 - ( target_distance - desired_distance ) * 8;
        const int score = distance_score + alignment * 30 - rl_dist( stalker_pos, candidate );
        if( score > best_score ) {
            best_score = score;
            best = candidate;
        }
    }

    if( best_score == INT_MIN ) {
        tripoint_abs_ms away = stalker.pos_abs() - target.pos_abs() + stalker.pos_abs();
        away.z() = stalker.posz();
        return away;
    }
    return here.get_abs( best );
}

static const char *writhing_stalker_decision_name( writhing_stalker::decision decision )
{
    switch( decision ) {
        case writhing_stalker::decision::ignore:
            return "ignore";
        case writhing_stalker::decision::interested:
            return "interested";
        case writhing_stalker::decision::shadow:
            return "shadow";
        case writhing_stalker::decision::hold:
            return "hold";
        case writhing_stalker::decision::strike:
            return "strike";
        case writhing_stalker::decision::withdraw:
            return "withdraw";
        case writhing_stalker::decision::cooling_off:
            return "cooling_off";
    }
    return "unknown";
}

static const char *writhing_stalker_approach_name( writhing_stalker::approach_class approach )
{
    switch( approach ) {
        case writhing_stalker::approach_class::none:
            return "none";
        case writhing_stalker::approach_class::cover_shadow:
            return "cover_shadow";
        case writhing_stalker::approach_class::edge_shadow:
            return "edge_shadow";
        case writhing_stalker::approach_class::direct_forced:
            return "direct_forced";
        case writhing_stalker::approach_class::hold_exposed:
            return "hold_exposed";
    }
    return "unknown";
}


static void writhing_stalker_record_live_evidence( monster &stalker, const Creature &target )
{
    writhing_stalker::persistent_state &state = stalker.writhing_stalker_state();
    const Character *character = target.as_character();
    if( !character || state.observed_character_id != character->getID().get_value() ) {
        writhing_stalker_break_contact( stalker, to_turn<int>( calendar::turn ) );
    }
    const bool changed = !state.has_pursuit_memory || state.last_observed_position != target.pos_abs() ||
                         state.evidence_target != target.get_identity();
    const auto previous_heading = state.heading;
    if( state.observe_target( target.get_identity(), character ? character->getID().get_value() : -1,
                             target.pos_abs(), to_turn<int>( calendar::turn ) ) &&
        ( changed || previous_heading != state.heading ) ) {
        hostile_ecology_debug_log() << "writhing_stalker observation: actor="
                                    << stalker.predator_state().actor_id
                                    << " epoch=" << stalker.predator_state().handoff_epoch
                                    << " observer=" << stalker.pos_abs().to_string_writable()
                                    << " character=" << state.observed_character_id
                                    << " seen=" << state.last_observed_position.to_string_writable()
                                    << " world=" << state.evidence_turn << " active=" << state.active_turns
                                    << " heading=" << state.heading.to_string_writable()
                                    << " interval=" << state.heading_interval << '\n';
    }
}

static bool writhing_stalker_watches( const monster &stalker, const Creature &target,
                                    scout_observation::site_reader &reader )
{
    if( stalker.friendly != 0 || !stalker.can_see() || stalker.is_dead() ) {
        return false;
    }
    // This physical optical path cannot see an invisible Character, including
    // at adjacent range. A monster stalker cannot itself be that Character.
    // Reject only this known negative before preparing geometry and light;
    // the shared reader still owns availability and every other sight rule.
    const Character *character = target.as_character();
    if( character && character->is_invisible() ) {
        return false;
    }
    return reader.read_actor( stalker, target, { 72, 72.0f /
                             std::max( 1, std::max( stalker.type->vision_day,
                                       stalker.type->vision_night ) ) }, true ).visible;
}

bool writhing_stalker::can_observe_actor( const monster &stalker, const Creature &actor )
{
    scout_observation::site_reader reader;
    return can_observe_actor( stalker, actor, reader );
}

bool writhing_stalker::can_observe_actor( const monster &stalker, const Creature &actor,
                                        scout_observation::site_reader &reader )
{
    return writhing_stalker_watches( stalker, actor, reader );
}

bool writhing_stalker::retire_arrived_sound( monster &stalker,
        const tripoint_abs_ms &destination, const tripoint_abs_ms &position )
{
    if( destination != position || !stalker.provocative_sound || stalker.wandf <= 0 ||
        stalker.wander_pos != destination ) {
        return false;
    }
    stalker.wander_to( position, 0 );
    stalker.provocative_sound = false;
    return true;
}

static bool writhing_stalker_can_reach_attacker( monster &stalker, map &here,
        const Character &attacker )
{
    const tripoint_bub_ms from = stalker.pos_bub();
    const tripoint_bub_ms target = attacker.pos_bub();
    if( from.z() != target.z() || rl_dist( from, target ) > 3 ) {
        return false;
    }
    if( rl_dist( from, target ) <= 1 && here.clear_path( from, target, 1, 1, 100 ) ) {
        return true;
    }
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &step : here.points_in_radius( target, 1 ) ) {
        if( step == target || step.z() != from.z() || !here.inbounds( step ) ||
            !stalker.can_move_to( step ) || creatures.creature_at( step, true ) != nullptr ) {
            continue;
        }
        const auto route = here.route( stalker, pathfinding_target::point( step ) );
        if( !route.empty() && route.back() == step ) {
            return true;
        }
    }
    return false;
}

struct stalker_target_observation {
    Creature *target = nullptr;
    std::optional<bool> attacker_reachable;
};

static stalker_target_observation observe_stalker_target( monster &stalker,
        bool retain_tracked_target = false )
{
    raid_perf_scope diagnostic_scope( raid_perf_stage::stalker_target_acquisition );
    // Settle the owning interval before assigning an acquisition's active time.
    // An abstract caller has already supplied its effective interval at this
    // same world turn, so the once-only guard prevents a second advance here.
    writhing_stalker::advance_active_work( stalker, to_turn<int>( calendar::turn ) );
    scout_observation::site_reader reader;
    Character *seen = nullptr;
    std::optional<bool> selected_reachability;
    writhing_stalker::resolution_id selected_attack = 0;
    map &here = get_map();
    const int now = to_turn<int>( calendar::turn );
    const auto consider = [&]( Character & candidate, bool nearby_or_attacking ) {
        const int distance = rl_dist( stalker.pos_abs(), candidate.pos_abs() );
        if( candidate.is_dead_state() || distance > 72 ) {
            return;
        }
        writhing_stalker::resolution_id attack = stalker.friendly == 0 ?
                writhing_stalker::recent_observed_attack_resolution( &stalker, &candidate, &stalker, now, 2 ) : 0;
        if( nearby_or_attacking && distance > 3 && attack == 0 ) {
            return;
        }
        if( attack == 0 && stalker.attitude_to( candidate ) != Creature::Attitude::HOSTILE ) {
            return;
        }
        // An unreachable attacker can only lose priority, so even its best
        // possible rank must beat the target already observed.
        if( seen && ( attack < selected_attack ||
                      ( attack == selected_attack &&
                        distance >= rl_dist( stalker.pos_abs(), seen->pos_abs() ) ) ) ) {
            return;
        }
        const bool visible = [&]() {
            raid_perf_scope diagnostic_scope( raid_perf_stage::stalker_invisible_avatar_read,
                                             raid_perf_query_active() && candidate.is_avatar() &&
                                             candidate.is_invisible() );
            return writhing_stalker_watches( stalker, candidate, reader );
        }();
        if( !visible ) {
            return;
        }
        std::optional<bool> reachable;
        if( attack != 0 ) {
            reachable = writhing_stalker_can_reach_attacker( stalker, here, candidate );
        }
        if( reachable && !*reachable ) {
            attack = 0;
            if( stalker.attitude_to( candidate ) != Creature::Attitude::HOSTILE ) {
                return;
            }
        }
        if( attack > selected_attack || ( attack == selected_attack &&
            ( !seen || distance <
            rl_dist( stalker.pos_abs(), seen->pos_abs() ) ) ) ) {
            seen = &candidate;
            selected_attack = attack;
            selected_reachability = reachable;
        }
    };
    // Keep rechecking the tracked actor on every plan. Losing sight, or
    // witnessing a nearby threat or attack, must not wait for a refresh.
    constexpr unsigned int target_refresh_interval = 5;
    Character *tracked = nullptr;
    if( retain_tracked_target && ( static_cast<unsigned int>( now ) + stalker.get_identity() ) %
        target_refresh_interval != 0 ) {
        const int tracked_id = stalker.writhing_stalker_state().observed_character_id;
        if( tracked_id >= 0 ) {
            Character &avatar = get_player_character();
            if( avatar.getID().get_value() == tracked_id ) {
                tracked = &avatar;
            } else {
                for( npc &candidate : g->all_npcs() ) {
                    if( candidate.getID().get_value() == tracked_id ) {
                        tracked = &candidate;
                        break;
                    }
                }
            }
        }
        if( tracked ) {
            consider( *tracked, false );
        }
    }
    const bool tracking_visible_target = seen != nullptr;
    Character &avatar = get_player_character();
    if( &avatar != tracked ) {
        consider( avatar, tracking_visible_target );
    }
    for( npc &candidate : g->all_npcs() ) {
        if( &candidate != tracked ) {
            consider( candidate, tracking_visible_target );
        }
    }
    if( seen ) {
        writhing_stalker_record_live_evidence( stalker, *seen );
    }
    return { seen, selected_reachability };
}

Creature *writhing_stalker::observe_current_target( monster &stalker )
{
    return observe_stalker_target( stalker ).target;
}

bool writhing_stalker::target_observation_due( monster &stalker, const bool abstract_owner )
{
    static const std::string local_key( "caol_stalker_next_local_look" );
    static const std::string abstract_key( "caol_stalker_next_abstract_look" );
    const std::string &key = abstract_owner ? abstract_key : local_key;
    const int now = to_turn<int>( calendar::turn );
    const int next = writhing_stalker_int_value( stalker, key );
    constexpr int maximum_interval = 7;
    if( next <= now || next - now > maximum_interval ) {
        stalker.set_value( key, now + 5 + static_cast<int>( stalker.get_identity() % 3 ) );
        return true;
    }
    const auto &state = stalker.writhing_stalker_state();
    const auto phase = state.phase;
    if( phase == lifecycle_phase::attacking || phase == lifecycle_phase::approaching ) {
        return true;
    }
    const auto immediate = [&]( const Character &actor ) {
        // Keep checking the tracked survivor across the recovery standoff.
        // Otherwise a walking survivor can move an entire look interval away.
        const bool trailing = !abstract_owner && phase == lifecycle_phase::cooldown &&
                              state.observed_character_id == actor.getID().get_value();
        return !actor.is_dead_state() &&
               ( rl_dist( stalker.pos_abs(), actor.pos_abs() ) <= ( trailing ? 11 : 6 ) ||
                 has_recent_observed_attack( &stalker, &actor, &stalker, now, 2 ) );
    };
    if( immediate( get_player_character() ) ) {
        return true;
    }
    for( const npc &actor : g->all_npcs() ) {
        if( immediate( actor ) ) {
            return true;
        }
    }
    return false;
}

// The existing projection fallback stops this far short on each horizontal
// axis. Its completed native segments outside that footprint are not arrival.
static constexpr int writhing_stalker_pursuit_standoff = 8;

static bool writhing_stalker_waypoint_is_reachable( monster &stalker, map &here,
        const tripoint_abs_ms &waypoint )
{
    const tripoint_bub_ms local = here.get_bub( waypoint );
    return here.inbounds( local ) && stalker.can_move_to( local ) &&
           ( waypoint == stalker.pos_abs() ||
             !here.route( stalker, pathfinding_target::point( local ) ).empty() );
}

static std::optional<tripoint_abs_ms> writhing_stalker_local_step( monster &stalker,
        map &here, const tripoint_abs_ms &desired, const bool require_progress,
        const bool avoid_exposure )
{
    tripoint_abs_ms aim = desired;
    // Keep native short-path capabilities. A distant remembered OMT is a
    // sequence of reachable steps, not permission to raise melee/path range.
    const auto delta = aim - stalker.pos_abs();
    const int length = std::max( std::abs( delta.x() ), std::abs( delta.y() ) );
    const int native_limit = stalker.get_pathfinding_settings().max_dist;
    const int step = native_limit > 2 ? native_limit - 2 : 1;
    if( native_limit > 0 && length > step ) {
        aim = stalker.pos_abs() + tripoint_rel_ms( delta.x() * step / length,
                delta.y() * step / length, 0 );
    }
    if( !here.inbounds( aim ) ) {
        // Clip only this bounded navigation segment to the loaded physical
        // corridor. Distant memory is not a perception ray. The
        // ordinary owner transfer, not this planner, crosses its boundary.
        const auto segment = aim;
        aim = stalker.pos_abs();
        for( const auto &cell : scout_observation::site_sightline( stalker.pos_abs(), segment ) ) {
            if( !here.inbounds( cell ) ) {
                break;
            }
            aim = cell;
        }
    }
    static const std::array<point, 9> choices = {{ point::zero, point( -4, 0 ), point( 4, 0 ),
            point( 0, -4 ), point( 0, 4 ), point( -4, -4 ), point( -4, 4 ), point( 4, -4 ), point( 4, 4 )
        }};
    for( const auto &offset : choices ) {
        const auto candidate = aim + offset;
        const auto local = here.get_bub( candidate );
        if( !here.inbounds( local ) || !stalker.can_move_to( local ) ||
            ( require_progress && candidate != stalker.pos_abs() &&
              rl_dist( candidate, desired ) >= rl_dist( stalker.pos_abs(), desired ) ) ||
            ( avoid_exposure && writhing_stalker_bright_exposure( here, local ) &&
              !writhing_stalker_bright_exposure( here, stalker.pos_bub() ) ) ) {
            continue;
        }
        if( candidate == stalker.pos_abs() ||
            !here.route( stalker, pathfinding_target::point( local ) ).empty() ) {
            return candidate;
        }
    }
    return std::nullopt;
}

// Stay on this side of visible prey. A failed short route falls back to the
// existing cover search rather than sending the Stalker through the target.
static std::optional<tripoint_abs_ms> writhing_stalker_trailing_step( monster &stalker, map &here,
        const Creature &target, const int gap )
{
    const auto offset = stalker.pos_abs() - target.pos_abs();
    const int distance = rl_dist( stalker.pos_abs(), target.pos_abs() );
    if( offset.z() != 0 || distance == 0 ) {
        return std::nullopt;
    }
    const auto project = [gap, distance]( int axis ) {
        return static_cast<int>( std::round( static_cast<double>( axis ) * gap / distance ) );
    };
    const auto aim = target.pos_abs() + tripoint_rel_ms( project( offset.x() ), project( offset.y() ), 0 );
    if( aim == stalker.pos_abs() ) {
        return aim;
    }
    if( distance > gap + stalker.get_pathfinding_settings().max_dist ) {
        return writhing_stalker_local_step( stalker, here, aim, true, true );
    }
    int budget = 1;
    if( writhing_stalker_reachable_dark_tile( stalker, here, here.get_bub( aim ), budget ) ) {
        return aim;
    }
    return std::nullopt;
}

std::optional<tripoint_abs_ms> writhing_stalker::pursuit_destination( monster &stalker,
        const bool abstract_owner )
{
    auto &state = stalker.writhing_stalker_state();
    map &here = get_map();
    const auto before_phase = state.phase;
    const int before_cursor = state.search_cursor;
    const bool had_waypoint = state.has_committed_waypoint;
    const auto before_waypoint = state.committed_waypoint;
    const auto result = state.pursuit_waypoint( stalker.pos_abs(), [&]( const tripoint_abs_ms & desired,
    const bool search ) -> std::optional<tripoint_abs_ms> {
        tripoint_abs_ms aim = desired;
        if( !search ) {
            // A hypothesis is investigated from standoff, not occupied as if
            // it were still the prey's known coordinate.
            const auto delta = stalker.pos_abs() - desired;
            const int length = std::max( std::abs( delta.x() ), std::abs( delta.y() ) );
            if( length > 0 ) {
                aim += tripoint_rel_ms( delta.x() * writhing_stalker_pursuit_standoff / length,
                                       delta.y() * writhing_stalker_pursuit_standoff / length, 0 );
            } else {
                aim += point::north * writhing_stalker_pursuit_standoff;
            }
        }
        if( abstract_owner ) {
            // The existing horde transport has no vertical edge executor.
            // Loaded routefinding below may use real stairs/ramps normally.
            if( aim.z() != stalker.pos_abs().z() ) {
                return std::nullopt;
            }
            const auto delta = aim - stalker.pos_abs();
            const int length = std::max( std::abs( delta.x() ), std::abs( delta.y() ) );
            if( length > 72 ) {
                aim = stalker.pos_abs() + tripoint_rel_ms( delta.x() * 72 / length,
                        delta.y() * 72 / length, 0 );
            }
            const auto route = scout_observation::site_sightline( stalker.pos_abs(), aim );
            if( route.empty() && aim != stalker.pos_abs() ) {
                return std::nullopt;
            }
            for( const auto &cell : route ) {
                if( !overmap_buffer.passable( cell ) ) {
                    return std::nullopt;
                }
            }
            return overmap_buffer.passable( aim ) ? std::optional<tripoint_abs_ms>( aim ) :
                   std::nullopt;
        }
        return writhing_stalker_local_step( stalker, here, aim, search, true );
    } );
    if( state.phase != before_phase || state.search_cursor != before_cursor ||
        state.has_committed_waypoint != had_waypoint ||
        ( result && *result != before_waypoint ) ) {
        hostile_ecology_debug_log() << "writhing_stalker pursuit: actor="
                                    << stalker.predator_state().actor_id
                                    << " epoch=" << stalker.predator_state().handoff_epoch
                                    << " phase=" << static_cast<int>( state.phase )
                                    << " active=" << state.active_turns
                                    << " observed_world=" << state.evidence_turn
                                    << " search_started=" << state.search_started_active
                                    << " cursor=" << state.search_cursor
                                    << " reached=" << state.searched_positions
                                    << " revisit=" << state.revisiting_slot
                                    << " waypoint=" << ( result ? result->to_string_writable() : "none" ) << '\n';
    }
    return result;
}

static void writhing_stalker_enter_search( writhing_stalker::persistent_state &state,
        const int now_turn )
{
    if( state.has_pursuit_memory && state.sighting_active_turn >= 0 ) {
        state.begin_search();
        return;
    }
    if( state.phase == writhing_stalker::lifecycle_phase::searching ) {
        return;
    }
    state.phase = writhing_stalker::lifecycle_phase::searching;
    state.phase_entered_turn = now_turn;
    state.search_until_turn = now_turn + 20;
}

static bool apply_writhing_stalker_no_target_plan( monster &stalker, map &here )
{
    writhing_stalker::persistent_state &state = stalker.writhing_stalker_state();
    const int now_turn = to_turn<int>( calendar::turn );
    writhing_stalker::advance_active_work( stalker, now_turn );
    writhing_stalker_break_contact( stalker, now_turn );
    const bool sound_owns_navigation = stalker.provocative_sound && stalker.wandf > 0 &&
                                       stalker.wander_pos != stalker.pos_abs() &&
                                       state.phase != writhing_stalker::lifecycle_phase::retreating &&
                                       state.phase != writhing_stalker::lifecycle_phase::cooldown;
    if( state.has_pursuit_memory && ( state.sighting_active_turn >= 0 ||
                                    state.phase == writhing_stalker::lifecycle_phase::idle ||
                                    state.revisiting_slot >= 0 ) &&
        state.phase != writhing_stalker::lifecycle_phase::retreating &&
        state.phase != writhing_stalker::lifecycle_phase::cooldown &&
        !( sound_owns_navigation && state.phase == writhing_stalker::lifecycle_phase::idle ) ) {
        const auto waypoint = writhing_stalker::pursuit_destination( stalker, false );
        if( sound_owns_navigation ) {
            stalker.unset_dest();
            return false;
        }
        if( waypoint ) {
            stalker.set_dest( *waypoint );
            return true;
        }
        stalker.unset_dest();
        return state.phase != writhing_stalker::lifecycle_phase::idle;
    }
    if( sound_owns_navigation ) {
        // Let ordinary native sound movement execute without replacing it by
        // a light hypothesis or consuming a merely due familiar visit.
        stalker.unset_dest();
        return false;
    }
    if( state.phase == writhing_stalker::lifecycle_phase::idle ) {
        return false;
    }

    // The observation is the goal; committed_waypoint owns only the next
    // executable step. Reaching a short step is not arriving at the light.
    const auto &life = stalker.predator_state();
    const bool retained_light_location = overmap_buffer.predator_light_work_alive( stalker ) &&
                                         !state.light_sample_id.empty() && life.light_work_sample == state.light_sample_id &&
                                         state.light_observed_turn >= 0 && state.light_observed_turn <= now_turn;
    const bool light_route = state.sighting_active_turn < 0 && state.search_started_active < 0 &&
                             ( state.light_interest_active( now_turn ) || retained_light_location ) &&
                             ( state.phase == writhing_stalker::lifecycle_phase::shadowing ||
                               state.phase == writhing_stalker::lifecycle_phase::approaching );
    tripoint_abs_ms waypoint;
    bool has_waypoint = false;
    if( state.phase == writhing_stalker::lifecycle_phase::retreating ||
        state.phase == writhing_stalker::lifecycle_phase::cooldown ) {
        waypoint = state.retreat_waypoint;
        has_waypoint = state.has_retreat_waypoint;
    } else if( light_route ) {
        waypoint = state.light_observed_position;
        has_waypoint = true;
    } else {
        waypoint = state.committed_waypoint;
        has_waypoint = state.has_committed_waypoint;
        if( !has_waypoint && state.light_interest_active( now_turn ) ) {
            waypoint = state.light_observed_position;
            has_waypoint = true;
        }
        if( !has_waypoint && state.has_last_observed_position ) {
            waypoint = state.last_observed_position;
            has_waypoint = true;
        }
    }

    const auto native_step = light_route ?
                             writhing_stalker_local_step( stalker, here, waypoint, true, false ) :
                             std::nullopt;
    if( !has_waypoint || ( light_route ? !native_step :
                          !writhing_stalker_waypoint_is_reachable( stalker, here, waypoint ) ) ) {
        writhing_stalker_enter_search( state, now_turn );
        state.has_committed_waypoint = false;
        if( state.has_last_observed_position &&
            writhing_stalker_waypoint_is_reachable( stalker, here, state.last_observed_position ) ) {
            waypoint = state.last_observed_position;
            has_waypoint = true;
        } else {
            has_waypoint = false;
        }
    }

    if( !has_waypoint ) {
        return true;
    }

    const int distance = rl_dist( stalker.pos_abs(), waypoint );
    if( distance == 0 ) {
        if( !state.arrive_at( stalker.pos_abs() ) ) {
            writhing_stalker_enter_search( state, now_turn );
            state.has_committed_waypoint = false;
        }
        stalker.unset_dest();
        return true;
    }
    if( state.remaining_route_progress < 0 || distance < state.remaining_route_progress ) {
        state.remaining_route_progress = distance;
        state.last_progress_turn = now_turn;
    } else if( state.last_progress_turn >= 0 && now_turn - state.last_progress_turn > 50 ) {
        writhing_stalker_enter_search( state, now_turn );
        state.has_committed_waypoint = false;
        if( state.has_last_observed_position && state.last_observed_position != waypoint &&
            writhing_stalker_waypoint_is_reachable( stalker, here, state.last_observed_position ) ) {
            waypoint = state.last_observed_position;
            const int replanned_distance = rl_dist( stalker.pos_abs(), waypoint );
            if( replanned_distance > 0 ) {
                state.remaining_route_progress = replanned_distance;
                state.last_progress_turn = now_turn;
                stalker.set_dest( waypoint );
                return true;
            }
        }
        stalker.unset_dest();
        return true;
    }
    if( native_step && state.phase != writhing_stalker::lifecycle_phase::searching ) {
        state.committed_waypoint = *native_step;
        state.has_committed_waypoint = true;
        stalker.set_dest( *native_step );
    } else {
        stalker.set_dest( waypoint );
    }
    return true;
}

static bool writhing_stalker_owns_retreat( const monster &stalker )
{
    const auto &state = stalker.writhing_stalker_state();
    return state.has_retreat_waypoint &&
           ( state.phase == writhing_stalker::lifecycle_phase::retreating ||
             state.phase == writhing_stalker::lifecycle_phase::cooldown );
}

static bool apply_writhing_stalker_plan_impl( monster &stalker, map &here, Creature &target,
        std::optional<bool> attacker_reachable, const bool just_observed = false )
{
    if( stalker.type->id != mon_writhing_stalker ) {
        return false;
    }

    writhing_stalker::persistent_state &state = stalker.writhing_stalker_state();
    const int now_turn = to_turn<int>( calendar::turn );
    writhing_stalker::advance_active_work( stalker, now_turn );
    // A stale target pointer from mon_plan is not proof of current sight.
    // Reuse physical inputs only through this synchronous observation phase.
    // Evidence bookkeeping does not invalidate geometry/light; each native
    // predicate still reads the current observer/target. No reader survives
    // into action, destination/effect writes, movement or another plan.
    std::optional<scout_observation::site_reader> reader( std::in_place );
    const Character *character = target.as_character();
    const bool visible = just_observed || [&]() {
        raid_perf_scope diagnostic_scope( raid_perf_stage::stalker_target_recheck );
        return character ? writhing_stalker_watches( stalker, *character, *reader ) :
               stalker.sees( here, target );
    }();
    if( visible && !just_observed ) {
        writhing_stalker_record_live_evidence( stalker, target );
    } else if( !visible ) {
        reader.reset();
        return apply_writhing_stalker_no_target_plan( stalker, here );
    }
    // A fresh, perceived close attack must break an unchanged exposed hold.
    // Resolve identities only against the current live actor, and retain a
    // physical waypoint, never an attacker pointer or hidden coordinates.
    const int distance = rl_dist( stalker.pos_abs(), target.pos_abs() );
    auto attack = character && stalker.friendly == 0 && distance <= 3 ?
                  writhing_stalker::recent_observed_attack_resolution(
                      &stalker, &target, &stalker, now_turn, 2 ) : 0;
    if( attack != 0 && !( attacker_reachable ? *attacker_reachable :
                         writhing_stalker_can_reach_attacker( stalker, here, *character ) ) ) {
        attack = 0;
    }
    const bool new_attack = writhing_stalker::claim_observed_attack_response(
                                &stalker, &target, &stalker, attack );
    if( new_attack ) {
        const tripoint_bub_ms origin = stalker.pos_bub();
        tripoint_bub_ms best = origin;
        int best_score = INT_MIN;
        creature_tracker &creatures = get_creature_tracker();
        for( const tripoint_bub_ms &candidate : here.points_in_radius( origin, 1 ) ) {
            if( candidate == origin || candidate.z() != origin.z() ||
                !here.inbounds( candidate ) || !stalker.can_move_to( candidate ) ||
                creatures.creature_at( candidate, true ) != nullptr ) {
                continue;
            }
            const int separation = rl_dist( candidate, target.pos_bub() );
            if( separation < distance ) {
                continue;
            }
            const int score = separation * 10 +
                              ( writhing_stalker_has_cover_or_clutter( here, candidate ) ? 3 : 0 );
            if( score > best_score ) {
                best_score = score;
                best = candidate;
            }
        }
        if( bandit_live_world_probe::transition_events_enabled() ) {
            bandit_live_world_probe::transition_event event;
            event.domain = "stalker_counterattack";
            event.transition = "selected_response";
            event.reason = std::string( best != origin ? "perceived_attack_withdraw" :
                                        "no_legal_nonapproaching_step" ) +
                           " resolution=" + std::to_string( attack ) +
                           " moves=" + std::to_string( stalker.get_moves() ) +
                           " stalker=" + stalker.pos_abs().to_string_writable() +
                           " attacker=" + target.pos_abs().to_string_writable() +
                           " destination=" + here.get_abs( best ).to_string_writable();
            event.turn = now_turn;
            event.game_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
            event.actor_ids = { static_cast<std::int64_t>( stalker.get_identity() ),
                                static_cast<std::int64_t>( target.get_identity() ) };
            bandit_live_world_probe::record_live_transition_event( std::move( event ) );
        }
        if( best != origin ) {
            stalker.remove_value( writhing_stalker_loiter_since );
            state.phase = writhing_stalker::lifecycle_phase::retreating;
            state.phase_entered_turn = now_turn;
            state.has_committed_waypoint = false;
            state.retreat_waypoint = here.get_abs( best );
            state.has_retreat_waypoint = true;
            stalker.set_dest( state.retreat_waypoint );
            hostile_ecology_debug_log() << "writhing_stalker counterattack_response: resolution="
                                        << attack << " reason=perceived_attack_withdraw"
                                        << " target=" << target.get_identity()
                                        << " destination=" << state.retreat_waypoint.to_string_writable() << '\n';
            return true;
        }
        hostile_ecology_debug_log() << "writhing_stalker counterattack_response: resolution="
                                    << attack << " reason=no_legal_nonapproaching_step"
                                    << " target=" << target.get_identity() << '\n';
    } else if( attack != 0 && state.phase == writhing_stalker::lifecycle_phase::retreating &&
               state.has_retreat_waypoint && state.retreat_waypoint != stalker.pos_abs() &&
               writhing_stalker_waypoint_is_reachable( stalker, here, state.retreat_waypoint ) ) {
        stalker.set_dest( state.retreat_waypoint );
        return true;
    }
    const auto perf_started = std::chrono::steady_clock::now();
    const auto &pressure = writhing_stalker_observe_pressure( stalker, here, target, &*reader );
    writhing_stalker::live_context ctx = writhing_stalker_live_context( stalker, here, target,
                                        visible, static_cast<int>( pressure.qualified.size() ), *reader );
    // Zombies can still be aiming at the prey's previous square after a step.
    // Only treat lost pressure on stationary prey as the distraction ending.
    const bool lost_distraction = pressure.had_pressure && ctx.zombie_pressure == 0 &&
                                  state.heading == tripoint_rel_ms::zero;
    const bool can_loiter = character && ctx.night_outside_reachable_target &&
                            !ctx.stalker_in_bright_exposure && ctx.allied_support_nearby == 0 &&
                            !ctx.stalker_hurt && !ctx.on_cooldown && ctx.burst_strikes == 0 &&
                            state.heading == tripoint_rel_ms::zero;
    const diag_value *since = stalker.maybe_get_value( writhing_stalker_loiter_since );
    if( can_loiter && since ) {
        ctx.bad_position_loiter_turns = std::max( 0, now_turn - static_cast<int>( since->dbl() ) );
    }
    writhing_stalker::live_response response = writhing_stalker::evaluate_live_response( ctx );
    bool attacking_target = false;
    for( const monster &other : g->all_monsters() ) {
        if( &other != &stalker && other.type->in_species( species_ZOMBIE ) &&
            writhing_stalker::has_recent_observed_attack( &stalker, &other, &target, now_turn, 2 ) &&
            writhing_stalker_watches( stalker, other, *reader ) ) {
            attacking_target = true;
            break;
        }
    }
    reader.reset();
    const bool dark_solitude = !ctx.target_in_bright_exposure && !ctx.stalker_in_bright_exposure &&
                               ctx.allied_support_nearby == 0;
    const bool opening = dark_solitude || attacking_target;
    const bool night_trail = character && dark_solitude && ctx.zombie_pressure == 0 &&
                             !attacking_target && !ctx.stalker_hurt && !ctx.counterpressure_recent &&
                             is_night( calendar::turn );
    // Being spotted on an open night approach calls for more space. Keep
    // real combat withdrawals and the first committed rush authoritative.
    if( night_trail && !ctx.on_cooldown && ctx.burst_strikes == 0 && ctx.target_has_focus &&
        response.next == writhing_stalker::decision::withdraw ) {
        response.next = writhing_stalker::decision::shadow;
        response.writeback_intent = writhing_stalker::handoff_intent::shadowing;
        response.reason = "live_night_keep_distance";
    }
    if( !opening && ( response.next == writhing_stalker::decision::strike ||
                     response.writeback_intent == writhing_stalker::handoff_intent::committed_ambush ) ) {
        response.next = writhing_stalker::decision::shadow;
        response.writeback_intent = writhing_stalker::handoff_intent::shadowing;
        response.reason = "live_watch_no_current_opening";
    }
    // Spotting the Stalker as it closes is expected. Keep the original start
    // turn even if the visible prey moves or the planner runs twice in one turn.
    if( character && writhing_stalker_rushing( state ) && !ctx.on_cooldown ) {
        constexpr int rush_turns = 10;
        const bool expired = now_turn - state.phase_entered_turn >= rush_turns;
        if( expired || ctx.stalker_hurt || ( !ctx.direct_open_route_available &&
                !writhing_stalker_can_reach_attacker( stalker, here, *character ) ) ) {
            response.next = writhing_stalker::decision::withdraw;
            response.writeback_intent = writhing_stalker::handoff_intent::spent_disengage;
            response.reason = expired ? "live_rush_expired" : "live_rush_interrupted";
            state.has_committed_waypoint = false;
        } else if( dark_solitude && !lost_distraction ) {
            response.next = writhing_stalker::decision::strike;
            response.writeback_intent = writhing_stalker::handoff_intent::committed_ambush;
            response.reason = "live_finish_first_rush";
        }
    }
    const auto perf_done = std::chrono::steady_clock::now();
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>( perf_done -
                            perf_started ).count();
    hostile_ecology_debug_log() << "writhing_stalker live_plan: decision="
                                << writhing_stalker_decision_name( response.next )
                                << " route=" << writhing_stalker_approach_name( response.route )
                                << " reason=" << response.reason
                                << " opportunity=" << response.opportunity
                                << " confidence=" << response.confidence
                                << " evidence=" << ( ctx.has_believable_local_evidence ? "yes" : "no" )
                                << " overmap_interest=" << ( ctx.has_overmap_interest_footing ? "yes" : "no" )
                                << " handoff_intent=" << writhing_stalker_intent_name( ctx.overmap_intent )
                                << " writeback_intent=" << writhing_stalker_intent_name( response.writeback_intent )
                                << " persistent=" << ( response.persistent_state_required ? "yes" : "no" )
                                << " stalk_omt=" << response.overmap_stalk_distance_omt
                                << " bad_loiter=" << ctx.bad_position_loiter_turns
                                << " anti_gnome=" << ( response.anti_gnome_triggered ? "yes" : "no" )
                                << " distance=" << ctx.distance_to_target
                                << " zombie_pressure=" << ctx.zombie_pressure
                                << " allied_support=" << ctx.allied_support_nearby
                                << " burst=" << ctx.burst_strikes << '/' << response.burst_limit
                                << " retreat_distance=" << response.retreat_distance
                                << " target_bright=" << ( ctx.target_in_bright_exposure ? "yes" : "no" )
                                << " stalker_bright=" << ( ctx.stalker_in_bright_exposure ? "yes" : "no" )
                                << " target_focus=" << ( ctx.target_has_focus ? "yes" : "no" )
                                << " cooldown=" << ( ctx.on_cooldown ? "yes" : "no" )
                                << " eval_us=" << elapsed_us << '\n';

    // The Stalker may circle stationary prey without ever selecting "hold".
    // Replanning in the same world turn must not advance the loiter timer.
    if( can_loiter && ( response.next == writhing_stalker::decision::hold ||
                        ( response.next == writhing_stalker::decision::shadow &&
                          ctx.distance_to_target <= 3 && is_night( calendar::turn ) ) ) ) {
        if( !since ) {
            stalker.set_value( writhing_stalker_loiter_since, now_turn );
        }
    } else if( since ) {
        stalker.remove_value( writhing_stalker_loiter_since );
    }

    switch( response.next ) {
        case writhing_stalker::decision::strike: {
            // A plan is not an attack. The budget is spent by attack_at or the
            // melee special actor after range/LOS preconditions pass.
            stalker.set_dest( target.pos_abs() );
            const bool phase_changed = state.phase != writhing_stalker::lifecycle_phase::attacking;
            state.phase = writhing_stalker::lifecycle_phase::attacking;
            if( phase_changed ) {
                state.phase_entered_turn = now_turn;
            }
            state.committed_waypoint = target.pos_abs();
            state.has_committed_waypoint = true;
            stalker.anger = std::max( stalker.anger, 80 );
            return true;
        }
        case writhing_stalker::decision::shadow: {
            // Every shadow exit takes movement ownership from the attack
            // planner, including direct evaluator exits. Reachability alone
            // does not make its old target-square goal a safe standoff.
            if( state.phase == writhing_stalker::lifecycle_phase::attacking ||
                state.phase == writhing_stalker::lifecycle_phase::approaching ||
                ( state.has_committed_waypoint && state.committed_waypoint == target.pos_abs() ) ) {
                state.has_committed_waypoint = false;
                stalker.unset_dest();
            }
            const bool phase_changed = state.phase != writhing_stalker::lifecycle_phase::shadowing;
            state.phase = writhing_stalker::lifecycle_phase::shadowing;
            if( phase_changed ) {
                state.phase_entered_turn = now_turn;
            }
            bool found_shadow = false;
            tripoint_abs_ms shadow_dest = state.committed_waypoint;
            const auto target_offset = shadow_dest - target.pos_abs();
            const bool trailing = night_trail && !ctx.on_cooldown && ctx.burst_strikes == 0;
            const bool moving = state.heading != tripoint_rel_ms::zero;
            const bool close_in = trailing && !moving && !ctx.target_has_focus;
            const bool completed_intermediate = state.has_committed_waypoint &&
                                                shadow_dest == stalker.pos_abs() &&
                                                ( ( close_in && distance > 3 ) ||
                                                  std::max( std::abs( target_offset.x() ), std::abs( target_offset.y() ) ) >
                                                  writhing_stalker_pursuit_standoff );
            // A reached quiet-side/fallback standoff may hold. A completed
            // approach segment must request the next native segment instead.
            if( !state.has_committed_waypoint || completed_intermediate ||
                !writhing_stalker_waypoint_is_reachable( stalker, here, shadow_dest ) ) {
                if( trailing ) {
                    const int gap = close_in ? 2 : 6;
                    if( const auto step = writhing_stalker_trailing_step( stalker, here, target, gap ) ) {
                        shadow_dest = *step;
                        found_shadow = true;
                    }
                }
                if( !found_shadow ) {
                    shadow_dest = writhing_stalker_shadow_destination( stalker, here, target, found_shadow );
                    found_shadow = found_shadow && writhing_stalker_waypoint_is_reachable( stalker, here,
                                   shadow_dest );
                }
                if( !found_shadow ) {
                    if( const auto step = writhing_stalker::pursuit_destination( stalker, false ) ) {
                        shadow_dest = *step;
                        found_shadow = true;
                    }
                }
                if( found_shadow ) {
                    state.committed_waypoint = shadow_dest;
                    state.has_committed_waypoint = true;
                }
            } else {
                found_shadow = true;
            }
            if( found_shadow ) {
                stalker.set_dest( shadow_dest );
            } else {
                writhing_stalker_enter_search( state, now_turn );
                stalker.unset_dest();
            }
            return true;
        }
        case writhing_stalker::decision::withdraw: {
            const bool phase_changed = state.phase != writhing_stalker::lifecycle_phase::retreating;
            state.phase = writhing_stalker::lifecycle_phase::retreating;
            if( phase_changed ) {
                state.phase_entered_turn = now_turn;
            }
            if( phase_changed || !state.has_retreat_waypoint ||
                !writhing_stalker_waypoint_is_reachable( stalker, here, state.retreat_waypoint ) ) {
                state.retreat_waypoint = writhing_stalker_retreat_destination( stalker, here, target,
                                         response.retreat_distance );
                state.has_retreat_waypoint = true;
            }
            if( phase_changed ) {
                const int turns_per_minute = std::max( 1, to_turn<int>( calendar::turn_zero + 1_minutes ) );
                state.cooldown_until_turn = now_turn + std::max( 1, response.writeback_cooldown_minutes ) *
                                            turns_per_minute;
            }
            stalker.set_dest( state.retreat_waypoint );
            stalker.add_effect( effect_run, 5_turns );
            return true;
        }
        case writhing_stalker::decision::cooling_off: {
            const bool phase_changed = state.phase != writhing_stalker::lifecycle_phase::cooldown;
            state.phase = writhing_stalker::lifecycle_phase::cooldown;
            if( phase_changed ) {
                state.phase_entered_turn = now_turn;
                if( !state.cooldown_active( now_turn ) ) {
                    const int minutes = std::max( 1, response.writeback_cooldown_minutes );
                    state.cooldown_until_turn = now_turn + minutes * to_turns<int>( 1_minutes );
                }
            }
            const auto previous_refuge = state.retreat_waypoint;
            // A reached refuge stops being safe when the player walks up to it.
            // Keep the recovery deadline while adjusting to visible movement.
            if( character && state.has_retreat_waypoint ) {
                const int separation = rl_dist( state.retreat_waypoint, target.pos_abs() );
                const bool crowded = separation < 6 && distance < 6;
                if( crowded || ( night_trail && distance >= 8 && separation > 10 ) ) {
                    if( const auto step = writhing_stalker_trailing_step( stalker, here, target, 8 ) ) {
                        state.retreat_waypoint = *step;
                    } else if( crowded ) {
                        state.has_retreat_waypoint = false;
                    }
                }
            }
            if( !state.has_retreat_waypoint ) {
                state.retreat_waypoint = writhing_stalker_retreat_destination( stalker, here, target,
                                         response.retreat_distance );
                state.has_retreat_waypoint = true;
            }
            if( previous_refuge != state.retreat_waypoint ) {
                state.remaining_route_progress = -1;
                state.last_progress_turn = now_turn;
            }
            stalker.set_dest( state.retreat_waypoint );
            // Do not refresh effect_run here: a cooldown turn should breathe out and expire.
            // Refreshing it every cooling-off plan made the live monster permanently cool down,
            // which contradicted the repeated-strike rhythm proved by the evaluator helper.
            return true;
        }
        case writhing_stalker::decision::hold:
        case writhing_stalker::decision::interested:
        case writhing_stalker::decision::ignore:
            stalker.unset_dest();
            return true;
    }

    return false;
}

static bool apply_writhing_stalker_plan( monster &stalker, map &here, Creature &target )
{
    return apply_writhing_stalker_plan_impl( stalker, here, target, std::nullopt );
}

static bool zombie_rider_line_of_fire( map &here, const tripoint_bub_ms &from,
                                       const Creature &target )
{
    return here.clear_path( from, target.pos_bub(), 18, 1, 100 );
}

static int zombie_rider_ammo_remaining( const monster &rider )
{
    const auto ammo_it = rider.ammo.find( zombie_rider_tainted_bone_arrow );
    return ammo_it == rider.ammo.end() ? 0 : ammo_it->second;
}

static void zombie_rider_set_waypoint( monster &rider, const tripoint_abs_ms &waypoint )
{
    rider.zombie_rider_pursuit_state().movement_waypoint = waypoint;
    rider.zombie_rider_pursuit_state().has_movement_waypoint = true;
}

static bool zombie_rider_search_near_observation( monster &rider, map &here )
{
    const auto &state = rider.zombie_rider_pursuit_state();
    if( !state.has_last_observed_position ) {
        return false;
    }
    const tripoint_bub_ms observed = here.get_bub( state.last_observed_position );
    if( !here.inbounds( observed ) ) {
        return false;
    }
    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &candidate : here.points_in_radius( observed, 4 ) ) {
        if( candidate == observed || candidate.z() != rider.posz() || !here.inbounds( candidate ) ||
            !rider.can_move_to( candidate ) || !rider.know_danger_at( candidate ) ) {
            continue;
        }
        const Creature *occupant = creatures.creature_at( candidate, true );
        if( occupant != nullptr && occupant != &rider ) {
            continue;
        }
        const std::vector<tripoint_bub_ms> route = here.route(
                    rider, pathfinding_target::point( candidate ) );
        if( !route.empty() && route.back() == candidate ) {
            zombie_rider_set_waypoint( rider, here.get_abs( candidate ) );
            return true;
        }
    }
    return false;
}

static bool apply_zombie_rider_remembered_plan( monster &rider, map &here )
{
    zombie_rider_overmap_ai::rider_pursuit_state &state = rider.zombie_rider_pursuit_state();
    const int now_turn = to_turn<int>( calendar::turn );
    state.advance_to( now_turn );
    // A paused, already-earned location search is not current sight. Native
    // materialization/capture clears dest, so restore it through this owner
    // only while the original finite active allowance is still available.
    const bool retained_location = state.retained_observation_work &&
                                   state.has_last_observed_position && state.target_identity != 0 &&
                                   state.last_observed_turn >= 0 && now_turn >= state.last_observed_turn &&
                                   state.phase == zombie_rider_overmap_ai::pursuit_phase::searching &&
                                   state.search_until_turn > now_turn;
    if( !state.evidence_valid( now_turn ) && !retained_location ) {
        return false;
    }

    if( state.phase == zombie_rider_overmap_ai::pursuit_phase::pursuing ) {
        if( state.has_movement_waypoint ) {
            const int waypoint_distance = rl_dist( rider.pos_abs(), state.movement_waypoint );
            // A remembered tile may be occupied or blocked now.  Reaching
            // within two tiles is sufficient physical evidence to begin a
            // bounded local search without assuming the prey's coordinates.
            if( waypoint_distance > 2 ) {
                rider.set_dest( state.movement_waypoint );
                return true;
            }
        }
        state.begin_search( now_turn );
    }

    if( state.phase == zombie_rider_overmap_ai::pursuit_phase::searching ) {
        if( zombie_rider_search_near_observation( rider, here ) ) {
            rider.set_dest( state.movement_waypoint );
        } else {
            rider.unset_dest();
        }
        return true;
    }
    return false;
}

static bool zombie_rider_camp_target_relevant(
    const zombie_rider_overmap_ai::rider_camp_pressure_intent &intent,
    const Creature &target )
{
    const tripoint_abs_ms target_pos = target.pos_abs();
    return target_pos.z() == intent.source.z() &&
           std::max( std::abs( target_pos.x() - intent.source.x() ),
                     std::abs( target_pos.y() - intent.source.y() ) ) <= 30;
}

static std::optional<tripoint_abs_ms> zombie_rider_camp_reachable_destination_near(
    monster &rider, map &here, const tripoint_bub_ms &waypoint, int &route_attempts,
    int attempt_limit )
{
    if( !here.inbounds( waypoint ) ) {
        return std::nullopt;
    }

    creature_tracker &creatures = get_creature_tracker();
    std::vector<std::pair<int, tripoint_bub_ms>> candidates;
    for( const tripoint_bub_ms &candidate : here.points_in_radius( waypoint, 4 ) ) {
        if( candidate.z() != rider.posz() || !here.inbounds( candidate ) ||
            !rider.can_move_to( candidate ) || !rider.know_danger_at( candidate ) ) {
            continue;
        }
        const Creature *occupant = creatures.creature_at( candidate, true );
        if( occupant != nullptr && occupant != &rider ) {
            continue;
        }

        const int score = 100 * rl_dist( candidate, waypoint ) +
                          rl_dist( rider.pos_bub(), candidate );
        candidates.emplace_back( score, candidate );
    }
    std::sort( candidates.begin(), candidates.end(), []( const auto & lhs, const auto & rhs ) {
        if( lhs.first != rhs.first ) {
            return lhs.first < rhs.first;
        }
        if( lhs.second.z() != rhs.second.z() ) {
            return lhs.second.z() < rhs.second.z();
        }
        if( lhs.second.y() != rhs.second.y() ) {
            return lhs.second.y() < rhs.second.y();
        }
        return lhs.second.x() < rhs.second.x();
    } );

    for( const auto &candidate : candidates ) {
        if( candidate.second == rider.pos_bub() ) {
            continue;
        }
        if( route_attempts >= attempt_limit ) {
            break;
        }
        route_attempts++;
        const std::vector<tripoint_bub_ms> route = here.route(
                    rider, pathfinding_target::point( candidate.second ) );
        if( !route.empty() && route.back() == candidate.second &&
        std::all_of( route.begin(), route.end(), [&rider]( const tripoint_bub_ms & step ) {
        return rider.know_danger_at( step );
        } ) ) {
            return here.get_abs( candidate.second );
        }
    }
    return std::nullopt;
}

static std::optional<tripoint_abs_ms> zombie_rider_camp_open_destination( monster &rider,
        map &here, const tripoint_abs_ms &desired )
{
    const tripoint_bub_ms rider_pos = rider.pos_bub();
    const tripoint_bub_ms desired_bub = here.get_bub( desired );
    const int delta_x = desired_bub.x() - rider_pos.x();
    const int delta_y = desired_bub.y() - rider_pos.y();
    const int span = std::max( std::abs( delta_x ), std::abs( delta_y ) );
    const int route_limit = rider.get_pathfinding_settings().max_dist;
    if( desired_bub.z() != rider.posz() || span == 0 || route_limit <= 0 ) {
        return std::nullopt;
    }

    // Start inside the pathfinder's distance bound, then backtrack toward the rider until a
    // known, reachable waypoint is found.  This lets distant camp pressure advance around
    // unseen walls instead of resolving to the rider's current tile.
    constexpr int route_detour_margin = 10;
    constexpr int fallback_step = 4;
    constexpr int max_route_attempts = 12;
    const int bounded_route_limit = route_limit > route_detour_margin ?
                                    route_limit - route_detour_margin : route_limit;
    int route_attempts = 0;
    if( span <= bounded_route_limit ) {
        return zombie_rider_camp_reachable_destination_near( rider, here, desired_bub,
                route_attempts, max_route_attempts );
    }

    const int first_hop = std::min( span, bounded_route_limit );
    for( int hop = first_hop; hop > 0; hop -= std::min( hop, fallback_step ) ) {
        const tripoint_bub_ms waypoint( rider_pos.x() + delta_x * hop / span,
                                        rider_pos.y() + delta_y * hop / span,
                                        rider.posz() );
        const int attempt_limit = std::min( max_route_attempts, route_attempts + 1 );
        const std::optional<tripoint_abs_ms> reachable =
            zombie_rider_camp_reachable_destination_near( rider, here, waypoint, route_attempts,
                    attempt_limit );
        if( reachable ) {
            return reachable;
        }
        if( route_attempts >= max_route_attempts ) {
            break;
        }
    }
    return std::nullopt;
}

static tripoint_abs_ms zombie_rider_camp_circle_destination( monster &rider, map &here,
        const zombie_rider_overmap_ai::rider_camp_pressure_intent &intent )
{
    int relative_x = rider.pos_abs().x() - intent.source.x();
    int relative_y = rider.pos_abs().y() - intent.source.y();
    int span = std::max( std::abs( relative_x ), std::abs( relative_y ) );
    if( span == 0 ) {
        switch( intent.formation_slot % 4 ) {
            case 0:
                relative_x = 1;
                break;
            case 1:
                relative_y = 1;
                break;
            case 2:
                relative_x = -1;
                break;
            default:
                relative_y = -1;
                break;
        }
        span = 1;
    }

    const int radius = std::clamp( span + intent.formation_slot % 2, 8, 18 );
    int radial_x = relative_x * radius / span;
    int radial_y = relative_y * radius / span;
    if( radial_x == 0 && radial_y == 0 ) {
        radial_x = radius;
    }
    const tripoint_abs_ms preferred( intent.source.x() - radial_y,
                                     intent.source.y() + radial_x, intent.source.z() );
    const std::optional<tripoint_abs_ms> open_preferred =
        zombie_rider_camp_open_destination( rider, here, preferred );
    if( open_preferred ) {
        return *open_preferred;
    }

    const tripoint_abs_ms opposite( intent.source.x() + radial_y,
                                    intent.source.y() - radial_x, intent.source.z() );
    const std::optional<tripoint_abs_ms> open_opposite =
        zombie_rider_camp_open_destination( rider, here, opposite );
    return open_opposite ? *open_opposite : rider.pos_abs();
}

static tripoint_abs_ms zombie_rider_camp_approach_destination( monster &rider, map &here,
        const zombie_rider_overmap_ai::rider_camp_pressure_intent &intent )
{
    const int relative_x = rider.pos_abs().x() - intent.source.x();
    const int relative_y = rider.pos_abs().y() - intent.source.y();
    const int span = std::max( std::abs( relative_x ), std::abs( relative_y ) );
    constexpr int stand_off = 8;
    if( span <= stand_off ) {
        return zombie_rider_camp_circle_destination( rider, here, intent );
    }

    const tripoint_abs_ms desired( intent.source.x() + relative_x * stand_off / span,
                                   intent.source.y() + relative_y * stand_off / span,
                                   intent.source.z() );
    const std::optional<tripoint_abs_ms> open = zombie_rider_camp_open_destination( rider, here,
            desired );
    return open ? *open : rider.pos_abs();
}

static tripoint_abs_ms zombie_rider_camp_withdraw_destination( const monster &rider,
        const tripoint_abs_ms &away_from, int formation_slot )
{
    int away_x = rider.pos_abs().x() - away_from.x();
    int away_y = rider.pos_abs().y() - away_from.y();
    int span = std::max( std::abs( away_x ), std::abs( away_y ) );
    if( span == 0 ) {
        away_x = formation_slot % 2 == 0 ? 1 : -1;
        away_y = formation_slot % 4 < 2 ? 1 : -1;
        span = 1;
    }

    const int step = std::clamp( span, 8, 18 );
    return tripoint_abs_ms( rider.pos_abs().x() + away_x * step / span,
                            rider.pos_abs().y() + away_y * step / span, rider.posz() );
}

static bool apply_zombie_rider_camp_intent_without_target( monster &rider, map &here,
        const zombie_rider_overmap_ai::rider_camp_pressure_intent &intent,
        const char *reason )
{
    zombie_rider_overmap_ai::rider_camp_pressure_posture posture = intent.posture;
    if( rider.hp_percentage() <= 50 ) {
        posture = zombie_rider_overmap_ai::rider_camp_pressure_posture::withdraw;
    }

    tripoint_abs_ms destination = zombie_rider_camp_approach_destination( rider, here, intent );
    if( posture == zombie_rider_overmap_ai::rider_camp_pressure_posture::circle_harass ) {
        destination = zombie_rider_camp_circle_destination( rider, here, intent );
    } else if( posture == zombie_rider_overmap_ai::rider_camp_pressure_posture::withdraw ) {
        destination = zombie_rider_camp_withdraw_destination( rider, intent.source,
                      intent.formation_slot );
    }

    rider.set_dest( destination );
    hostile_ecology_debug_log() << "zombie_rider live_plan: decision="
                                << zombie_rider_overmap_ai::to_string( posture )
                                << " reason=" << reason
                                << " camp_posture=" << zombie_rider_overmap_ai::to_string( intent.posture )
                                << " camp_source=" << intent.source.to_string_writable()
                                << " destination=" << destination.to_string_writable()
                                << " slot=" << intent.formation_slot
                                << " intent_turns=" << intent.turns_remaining
                                << " hp=" << rider.hp_percentage() << '\n';
    return true;
}

static bool apply_active_zombie_rider_camp_intent_without_target( monster &rider, map &here,
        const char *reason )
{
    const std::optional<zombie_rider_overmap_ai::rider_camp_pressure_intent> intent =
        zombie_rider_overmap_ai::get_camp_pressure_intent( rider );
    return intent && apply_zombie_rider_camp_intent_without_target( rider, here, *intent, reason );
}

static bool zombie_rider_pressure_destination( monster &rider, map &here, Creature &target,
        tripoint_abs_ms &destination, bool &chosen_line_of_fire )
{
    const tripoint_bub_ms target_pos = target.pos_bub();
    const tripoint_bub_ms rider_pos = rider.pos_bub();
    const int current_distance = rl_dist( rider_pos, target_pos );
    const point rider_rel( rider_pos.x() - target_pos.x(), rider_pos.y() - target_pos.y() );
    const int turn_salt = static_cast<int>( to_turns<int>( calendar::turn - calendar::turn_zero ) %
                                            17 );
    creature_tracker &creatures = get_creature_tracker();

    int best_score = INT_MIN;
    tripoint_bub_ms best = rider_pos;
    chosen_line_of_fire = false;

    for( const tripoint_bub_ms &candidate : here.points_in_radius( target_pos, 6 ) ) {
        if( candidate.z() != rider.posz() || !here.inbounds( candidate ) ||
            candidate == target_pos || candidate == rider_pos ) {
            continue;
        }
        const int target_distance = rl_dist( candidate, target_pos );
        if( target_distance < 3 || target_distance > 6 ) {
            continue;
        }
        const int hop_distance = rl_dist( rider_pos, candidate );
        if( hop_distance > 6 || !rider.can_move_to( candidate ) ) {
            continue;
        }
        const Creature *occupant = creatures.creature_at( candidate, true );
        if( occupant != nullptr && occupant != &rider ) {
            continue;
        }

        const point candidate_rel( candidate.x() - target_pos.x(), candidate.y() - target_pos.y() );
        const bool candidate_line_of_fire = zombie_rider_line_of_fire( here, candidate, target );
        const int desired_distance = current_distance <= 3 ? 5 : 4;
        const int distance_score = 20 - 4 * std::abs( target_distance - desired_distance );
        const int hop_score = 16 - 2 * hop_distance;
        const int lateral = std::abs( rider_rel.x * candidate_rel.y - rider_rel.y * candidate_rel.x );
        const int away_alignment = rider_rel.x * candidate_rel.x + rider_rel.y * candidate_rel.y;
        const int irregular = ( std::abs( candidate.x() * 31 + candidate.y() * 17 + rider_pos.x() * 13 +
                                          rider_pos.y() * 7 + turn_salt ) % 11 );
        const int outward_score = current_distance <= 3 ? away_alignment * 2 : away_alignment / 4;
        const int close_distance_bonus = current_distance <= 3 ? 6 * ( target_distance - current_distance )
                                         : 0;
        const int score = ( candidate_line_of_fire ? 120 : 0 ) + distance_score + hop_score +
                          std::min( lateral, 18 ) + outward_score + close_distance_bonus + irregular;

        if( score > best_score ) {
            best_score = score;
            best = candidate;
            chosen_line_of_fire = candidate_line_of_fire;
        }
    }

    if( best_score == INT_MIN ) {
        return false;
    }

    destination = here.get_abs( best );
    return true;
}

static bool apply_zombie_rider_plan( monster &rider, map &here, Creature &target )
{
    if( rider.type->id != mon_zombie_rider ) {
        return false;
    }

    const auto perf_started = std::chrono::steady_clock::now();
    const std::optional<zombie_rider_overmap_ai::rider_camp_pressure_intent> camp_intent =
        zombie_rider_overmap_ai::get_camp_pressure_intent( rider );
    const bool camp_target_relevant = camp_intent &&
                                      zombie_rider_camp_target_relevant( *camp_intent, target );
    const std::string camp_posture = camp_intent ?
                                     zombie_rider_overmap_ai::to_string( camp_intent->posture ) : "none";
    if( target.posz() != rider.posz() || !rider.sees( here, target ) ) {
        if( camp_intent ) {
            return apply_zombie_rider_camp_intent_without_target( rider, here, *camp_intent,
                    "camp_pressure_no_visible_target" );
        }
        const auto perf_done = std::chrono::steady_clock::now();
        const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>( perf_done -
                                perf_started ).count();
        hostile_ecology_debug_log() <<
                                    "zombie_rider live_plan: decision=ignore reason=no_visible_target distance=-1 line_of_fire=no hp="
                                    << rider.hp_percentage()
                                    << " run=" << ( rider.has_effect( effect_run ) ? "yes" : "no" )
                                    << " special_ready=" << ( rider.special_available( zombie_rider_bone_bow_shot ) ? "yes" : "no" )
                                    << " ammo=" << zombie_rider_ammo_remaining( rider )
                                    << " aggro=" << ( rider.aggro_character ? "yes" : "no" )
                                    << " camp_posture=" << camp_posture
                                    << " eval_us=" << elapsed_us << '\n';
        return false;
    }

    const int distance_to_target = rl_dist( rider.pos_bub(), target.pos_bub() );
    rider.zombie_rider_pursuit_state().observe( target.get_identity(), target.pos_abs(),
            to_turn<int>( calendar::turn ) );
    rider.zombie_rider_pursuit_state().evidence_source_actor_id =
        rider.predator_state().actor_id;
    rider.zombie_rider_pursuit_state().evidence_provenance = "direct_rider_sight";
    const bool line_of_fire = distance_to_target <= 18 && zombie_rider_line_of_fire( here,
                              rider.pos_bub(), target );
    const bool special_ready = rider.special_available( zombie_rider_bone_bow_shot );
    const int ammo_remaining = zombie_rider_ammo_remaining( rider );
    const bool bow_action_ready = special_ready && ammo_remaining > 0;
    const bool aggro_before = rider.aggro_character;
    const auto perf_done = std::chrono::steady_clock::now();
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>( perf_done -
                            perf_started ).count();

    if( camp_target_relevant &&
        camp_intent->posture == zombie_rider_overmap_ai::rider_camp_pressure_posture::withdraw ) {
        const tripoint_abs_ms destination = zombie_rider_camp_withdraw_destination( rider,
                                            target.pos_abs(), camp_intent->formation_slot );
        rider.set_dest( destination );
        hostile_ecology_debug_log() << "zombie_rider live_plan: decision=withdraw"
                                    << " reason=camp_pressure_withdraw"
                                    << " camp_posture=" << camp_posture
                                    << " destination=" << destination.to_string_writable()
                                    << " intent_turns=" << camp_intent->turns_remaining
                                    << " distance=" << distance_to_target
                                    << " hp=" << rider.hp_percentage() << '\n';
        return true;
    }

    if( line_of_fire && distance_to_target >= 4 && bow_action_ready ) {
        rider.aggro_character = true;
        rider.anger = std::max( rider.anger, 80 );
        hostile_ecology_debug_log() <<
                                    "zombie_rider live_plan: decision=bow_pressure reason=line_of_fire distance="
                                    << distance_to_target
                                    << " line_of_fire=yes hp=" << rider.hp_percentage()
                                    << " run=" << ( rider.has_effect( effect_run ) ? "yes" : "no" )
                                    << " special_ready=yes ammo=" << ammo_remaining
                                    << " aggro_before=" << ( aggro_before ? "yes" : "no" )
                                    << " aggro_after=" << ( rider.aggro_character ? "yes" : "no" )
                                    << " camp_posture=" << camp_posture
                                    << " camp_relevant=" << ( camp_target_relevant ? "yes" : "no" )
                                    << " eval_us=" << elapsed_us << '\n';
        rider.set_dest( target.pos_abs() );
        zombie_rider_set_waypoint( rider, target.pos_abs() );
        return true;
    }

    if( camp_target_relevant &&
        camp_intent->posture == zombie_rider_overmap_ai::rider_camp_pressure_posture::direct_attack ) {
        rider.aggro_character = true;
        rider.anger = std::max( rider.anger, 80 );
        rider.set_dest( target.pos_abs() );
        zombie_rider_set_waypoint( rider, target.pos_abs() );
        hostile_ecology_debug_log() << "zombie_rider live_plan: decision=direct_attack"
                                    << " reason=camp_pressure_opening"
                                    << " camp_posture=" << camp_posture
                                    << " intent_turns=" << camp_intent->turns_remaining
                                    << " distance=" << distance_to_target
                                    << " line_of_fire=" << ( line_of_fire ? "yes" : "no" )
                                    << " hp=" << rider.hp_percentage() << '\n';
        return true;
    }

    if( camp_target_relevant &&
        camp_intent->posture == zombie_rider_overmap_ai::rider_camp_pressure_posture::investigate ) {
        return apply_zombie_rider_camp_intent_without_target( rider, here, *camp_intent,
                "camp_pressure_no_opening" );
    }

    if( camp_target_relevant &&
        camp_intent->posture == zombie_rider_overmap_ai::rider_camp_pressure_posture::circle_harass ) {
        const tripoint_abs_ms destination = zombie_rider_camp_circle_destination( rider, here,
                                            *camp_intent );
        rider.set_dest( destination );
        hostile_ecology_debug_log() << "zombie_rider live_plan: decision=circle_harass"
                                    << " reason=camp_pressure_no_breach"
                                    << " camp_posture=" << camp_posture
                                    << " destination=" << destination.to_string_writable()
                                    << " slot=" << camp_intent->formation_slot
                                    << " intent_turns=" << camp_intent->turns_remaining
                                    << " distance=" << distance_to_target
                                    << " line_of_fire=" << ( line_of_fire ? "yes" : "no" )
                                    << " hp=" << rider.hp_percentage() << '\n';
        return true;
    }

    if( ammo_remaining <= 0 ) {
        rider.aggro_character = true;
        rider.anger = std::max( rider.anger, 80 );
        hostile_ecology_debug_log() <<
                                    "zombie_rider live_plan: decision=melee_pressure reason=bow_empty_charge distance="
                                    << distance_to_target
                                    << " line_of_fire=" << ( line_of_fire ? "yes" : "no" )
                                    << " hp=" << rider.hp_percentage()
                                    << " run=" << ( rider.has_effect( effect_run ) ? "yes" : "no" )
                                    << " special_ready=" << ( special_ready ? "yes" : "no" )
                                    << " ammo=0"
                                    << " aggro_before=" << ( aggro_before ? "yes" : "no" )
                                    << " aggro_after=" << ( rider.aggro_character ? "yes" : "no" )
                                    << " camp_posture=" << camp_posture
                                    << " camp_relevant=" << ( camp_target_relevant ? "yes" : "no" )
                                    << " eval_us=" << elapsed_us << '\n';
        rider.set_dest( target.pos_abs() );
        zombie_rider_set_waypoint( rider, target.pos_abs() );
        return true;
    }

    // Commit to the prey at contact distance so lateral bow positioning cannot
    // prevent the ordinary bite special from becoming a run-down attack.
    if( distance_to_target <= 3 ) {
        rider.aggro_character = true;
        rider.anger = std::max( rider.anger, 80 );
        rider.set_dest( target.pos_abs() );
        zombie_rider_set_waypoint( rider, target.pos_abs() );
        hostile_ecology_debug_log() << "zombie_rider live_plan: decision=charge"
                                    << " reason=contact_pressure distance=" << distance_to_target
                                    << " hp=" << rider.hp_percentage()
                                    << " special_ready=" << ( special_ready ? "yes" : "no" )
                                    << " ammo=" << ammo_remaining << '\n';
        return true;
    }

    tripoint_abs_ms pressure_dest;
    bool pressure_line_of_fire = false;
    if( zombie_rider_pressure_destination( rider, here, target, pressure_dest,
                                           pressure_line_of_fire ) ) {
        const char *reason = distance_to_target < 4 ? "too_close_bunny_hop" :
                             ( line_of_fire ? ( ammo_remaining <= 0 ? "bow_no_ammo_reposition" :
                                                "bow_cooldown_reposition" ) : "no_line_of_fire_reposition" );
        hostile_ecology_debug_log() << "zombie_rider live_plan: decision=reposition reason=" << reason
                                    << " distance=" << distance_to_target
                                    << " line_of_fire=" << ( line_of_fire ? "yes" : "no" )
                                    << " pressure_line_of_fire=" << ( pressure_line_of_fire ? "yes" : "no" )
                                    << " hp=" << rider.hp_percentage()
                                    << " run=" << ( rider.has_effect( effect_run ) ? "yes" : "no" )
                                    << " special_ready=" << ( special_ready ? "yes" : "no" )
                                    << " ammo=" << ammo_remaining
                                    << " aggro=" << ( rider.aggro_character ? "yes" : "no" )
                                    << " camp_posture=" << camp_posture
                                    << " camp_relevant=" << ( camp_target_relevant ? "yes" : "no" )
                                    << " eval_us=" << elapsed_us << '\n';
        rider.set_dest( pressure_dest );
        zombie_rider_set_waypoint( rider, pressure_dest );
        return true;
    }

    // A missing stand-off square is a pathing failure, not a reason to abandon
    // a visible target. Normal movement will route around obstacles while
    // retaining the rider's size and occupancy checks.
    hostile_ecology_debug_log() << "zombie_rider live_plan: decision=charge reason=no_pressure_tile"
                                << " distance=" << distance_to_target
                                << " line_of_fire=" << ( line_of_fire ? "yes" : "no" )
                                << " hp=" << rider.hp_percentage()
                                << " run=" << ( rider.has_effect( effect_run ) ? "yes" : "no" )
                                << " special_ready=" << ( special_ready ? "yes" : "no" )
                                << " ammo=" << ammo_remaining
                                << " aggro=" << ( rider.aggro_character ? "yes" : "no" )
                                << " camp_posture=" << camp_posture
                                << " camp_relevant=" << ( camp_target_relevant ? "yes" : "no" )
                                << " eval_us=" << elapsed_us << '\n';
    rider.set_dest( target.pos_abs() );
    zombie_rider_set_waypoint( rider, target.pos_abs() );
    return true;
}

struct targeted_live_plan_adapter {
    const char *name;
    bool ( *matches )( const monster & );
    bool ( *apply )( monster &, map &, Creature & );
};

static bool is_writhing_stalker( const monster &mon )
{
    return mon.type->id == mon_writhing_stalker;
}

static bool is_zombie_rider( const monster &mon )
{
    return mon.type->id == mon_zombie_rider;
}

static const targeted_live_plan_adapter *targeted_live_plan_adapter_for( const monster &mon )
{
    // Use a single named dispatch seam for monsters whose target-response behavior
    // must run after monster::plan() has acquired a live target, but before the
    // generic hostile/flee destination fallback. Product-specific judgment stays
    // inside each adapter; the shared seam only owns routing.
    static const targeted_live_plan_adapter adapters[] = {
        { "writhing_stalker_live_plan", is_writhing_stalker, apply_writhing_stalker_plan },
        { "zombie_rider_live_plan", is_zombie_rider, apply_zombie_rider_plan },
        { "flesh_raptor_live_plan", is_flesh_raptor, apply_flesh_raptor_plan },
    };

    for( const targeted_live_plan_adapter &adapter : adapters ) {
        if( adapter.matches( mon ) ) {
            return &adapter;
        }
    }

    return nullptr;
}

static bool apply_targeted_live_plan_adapter( monster &mon, map &here, Creature &target )
{
    const targeted_live_plan_adapter *adapter = targeted_live_plan_adapter_for( mon );
    return adapter != nullptr && adapter->apply( mon, here, target );
}


void monster::plan()
{
    if( is_caol_predator() && !overmap_buffer.predator_activity_for( *this,
            predator_activation::representation::local, pos_abs() ) ) {
        return;
    }
    // Include native targeting/action work before the species hook. The
    // authenticated prepare_step route remains its separately timed child.
    std::optional<raid_perf_scope> diagnostic;
    std::optional<raid_perf_scope> native_targeting;
    if( migo_intent() ) {
        diagnostic.emplace( raid_perf_stage::migo_local_plan );
        native_targeting.emplace( raid_perf_stage::migo_plan_native_targeting );
    }
    monster_plan mon_plan( *this );

    map &here = get_map();
    std::bitset<OVERMAP_LAYERS> seen_levels =
        here.get_inter_level_visibility( posz() );
    monster_attitude mood = attitude();
    Character &player_character = get_player_character();
    // If this monster locks on via LoS, refresh the locked-on tracking effect
    if( has_flag( mon_flag_LOCKS_ON ) &&
        sees( here, player_character.pos_bub( here ), true ) ) {
        add_effect( effect_monster_locked_on, 2_minutes );
    }
    // If we can see the player, move toward them or flee.
    if( friendly == 0 &&
        seen_levels.test( player_character.posz() + OVERMAP_DEPTH ) &&
        sees( here, player_character ) ) {
        mon_plan.dist =
            rate_target( player_character, mon_plan.dist, mon_plan.smart_planning );
        mon_plan.fleeing = mon_plan.fleeing || is_fleeing( player_character );
        mon_plan.target = &player_character;
        if( !mon_plan.fleeing && anger <= 20 ) {
            anger += mon_plan.angers_hostile_seen;
        }

        anger_hostile_seen( mon_plan );

        if( mon_plan.dist <= 5 ) {
            if( anger <= 30 ) {
                anger += mon_plan.angers_hostile_near;
            }
            if( mon_plan.angers_hostile_near && x_in_y( anger, 100 ) ) {
                add_msg_debug( debugmode::DF_MONSTER,
                               "%s's character aggro triggered by proximity", name() );
                aggro_character = true;
            }
            morale -= mon_plan.fears_hostile_near;
            anger_mating_season( mon_plan );
        }
        anger_cub_threatened( mon_plan );
    } else if( friendly != 0 && !mon_plan.docile ) {
        for( monster &tmp : g->all_monsters() ) {
            if( tmp.friendly == 0 && tmp.attitude_to( *this ) == Attitude::HOSTILE &&
                seen_levels.test( tmp.posz() + OVERMAP_DEPTH ) ) {
                float rating = rate_target( tmp, mon_plan.dist, mon_plan.smart_planning );
                if( rating < mon_plan.dist ) {
                    mon_plan.target = &tmp;
                    mon_plan.dist = rating;
                }
            }
        }
    }

    if( mon_plan.docile ) {
        if( friendly != 0 && mon_plan.target != nullptr ) {
            set_dest( mon_plan.target->pos_abs() );
        }

        return;
    }

    int valid_targets = ( mon_plan.target == nullptr ) ? 0 : 1;
    for( npc &who : g->all_npcs() ) {
        mf_attitude faction_att = faction.obj().attitude( who.get_monster_faction() );
        if( faction_att == MFA_NEUTRAL || faction_att == MFA_FRIENDLY ) {
            continue;
        }
        if( !seen_levels.test( who.posz() + OVERMAP_DEPTH ) ) {
            continue;
        }

        float rating = rate_target( who, mon_plan.dist, mon_plan.smart_planning );
        bool fleeing_from = is_fleeing( who );
        if( rating == mon_plan.dist &&
            ( mon_plan.fleeing || attitude( &who ) == MATT_ATTACK ||
              attitude( &who ) == MATT_FOLLOW ) ) {
            ++valid_targets;
            if( one_in( valid_targets ) ) {
                mon_plan.target = &who;
            }
        }
        // Switch targets if closer and hostile or scarier than current target
        if( ( rating < mon_plan.dist && mon_plan.fleeing ) ||
            ( faction_att == MFA_HATE ) ||
            ( rating < mon_plan.dist && attitude( &who ) == MATT_ATTACK ) ||
            ( !mon_plan.fleeing && fleeing_from ) ) {
            mon_plan.target = &who;
            mon_plan.dist = rating;
            valid_targets = 1;
        }
        mon_plan.fleeing = mon_plan.fleeing || fleeing_from;
        if( rating <= 5 ) {
            if( anger <= 30 ) {
                anger += mon_plan.angers_hostile_near;
            }
            if( mon_plan.angers_hostile_near && x_in_y( anger, 100 ) ) {
                add_msg_debug( debugmode::DF_MONSTER,
                               "%s's character aggro triggered by proximity to %s",
                               name(), who.name );
                aggro_character = true;
            }
            morale -= mon_plan.fears_hostile_near;
            anger_mating_season( mon_plan );
        }
        if( !mon_plan.fleeing && anger <= 20 && valid_targets != 0 ) {
            anger += mon_plan.angers_hostile_seen;
        }
        if( !mon_plan.fleeing && valid_targets != 0 ) {
            morale -= mon_plan.fears_hostile_seen;
            anger_hostile_seen( mon_plan );
        }
    }

    mon_plan.fleeing = mon_plan.fleeing || ( mood == MATT_FLEE );
    // Throttle monster thinking, if there are no apparent threats, stop paying
    // attention.
    constexpr int max_turns_for_rate_limiting = 1800;
    constexpr double max_turns_to_skip = 600.0;
    // Outputs a range from 0.0 - 1.0.
    float rate_limiting_factor =
        1.0 -
        logarithmic_range( 0, max_turns_for_rate_limiting, turns_since_target );
    int turns_to_skip = max_turns_to_skip * rate_limiting_factor;
    creature_tracker &tracker = get_creature_tracker();
    if( friendly == 0 &&
        ( turns_to_skip == 0 || turns_since_target % turns_to_skip == 0 ) ) {
        tracker.for_each_reachable(
            *this,
        [this]( const mfaction_id & other ) {
            const mf_attitude faction_att = faction->attitude( other );
            return !( faction_att == MFA_NEUTRAL || faction_att == MFA_FRIENDLY );
        },
        [this, &seen_levels, &mon_plan, &valid_targets]( Creature * other ) {
            if( !seen_levels.test( other->posz() + OVERMAP_DEPTH ) ) {
                return;
            }
            monster *mon_ptr = dynamic_cast<monster *>( other );
            if( mon_ptr == nullptr ) {
                return;
            }
            monster &mon = *mon_ptr;
            float rating =
                rate_target( mon, mon_plan.dist, mon_plan.smart_planning );
            if( rating == mon_plan.dist ) {
                ++valid_targets;
                if( one_in( valid_targets ) ) {
                    mon_plan.target = &mon;
                }
            }
            if( rating < mon_plan.dist ) {
                mon_plan.target = &mon;
                mon_plan.dist = rating;
                valid_targets = 1;
            }
            if( rating <= 5 ) {
                if( anger <= 30 ) {
                    anger += mon_plan.angers_hostile_near;
                }
                morale -= mon_plan.fears_hostile_near;
            }
            if( !mon_plan.fleeing && anger <= 20 && valid_targets != 0 ) {
                anger += mon_plan.angers_hostile_seen;
            }
            if( !mon_plan.fleeing && valid_targets != 0 ) {
                morale -= mon_plan.fears_hostile_seen;
            }
        } );
    }

    if( !mon_plan.target ) {
        // No other valid targets found, maybe there's a vehicle!
        std::set<tripoint_bub_ms> target_vehicles =
            here.get_moving_vehicle_targets( *this, MAX_VIEW_DISTANCE );
        const bool will_throw_self_at_vehicle =
            !get_pathfinding_settings().avoid_dangerous_fields;
        if( !target_vehicles.empty() && will_throw_self_at_vehicle ) {
            tripoint_bub_ms target_pt = random_entry( target_vehicles );
            Character *driver = here.veh_at( target_pt )->vehicle().get_driver( here );
            // NOTE: no hostility check here, we already filtered for that when
            // deciding vehicle targets.
            if( driver ) {
                mon_plan.target = driver;
                mon_plan.dist =
                    rate_target( *driver, mon_plan.dist, mon_plan.smart_planning );
            }
        }
    }

    if( mon_plan.target == nullptr ) {
        // Just avoiding overflow.
        turns_since_target =
            std::min( turns_since_target + 1, max_turns_for_rate_limiting );
    } else {
        turns_since_target = 0;
    }

    native_targeting.reset();
    if( migo_intent() ) {
        raid_perf_scope species_hook( raid_perf_stage::migo_plan_species_hook );
        Character *opponent = mon_plan.target ? mon_plan.target->as_character() : nullptr;
        const bool native_flight = mon_plan.fleeing || attitude() == MATT_FLEE ||
                                   ( opponent && is_fleeing( *opponent ) );
        if( migo_tower::plan_local( *this, native_flight, mon_plan.target ) ) {
            return;
        }
    }

    if( type->id == mon_writhing_stalker ) {
        // A completed heard source cannot regain ownership after another
        // plan moves away. This changes no pending source or combat order.
        writhing_stalker::retire_arrived_sound( *this, wander_pos, pos_abs() );
        const Creature *target = mon_plan.target;
        const monster *target_mon = dynamic_cast<const monster *>( target );
        hostile_ecology_debug_log() << "writhing_stalker target_probe: stalker_pos="
                                    << pos_abs().to_string_writable()
                                    << " target=" << ( target != nullptr ? "yes" : "no" )
                                    << " target_type=" << ( target_mon != nullptr ? target_mon->type->id.str() :
                                            ( target != nullptr ? "non_monster" : "none" ) )
                                    << " target_name=" << ( target != nullptr ? target->disp_name() : "none" )
                                    << " target_pos=" << ( target != nullptr ? target->pos_abs().to_string_writable() : "none" )
                                    << " mon_plan_dist=" << mon_plan.dist
                                    << " sees_player=" << ( sees( here, player_character ) ? "yes" : "no" )
                                    << " player_pos=" << player_character.pos_abs().to_string_writable()
                                    << " friendly=" << friendly
                                    << " mood=" << static_cast<int>( mood )
                                    << " fleeing=" << ( mon_plan.fleeing ? "yes" : "no" )
                                    << " anger=" << anger
                                    << " morale=" << morale
                                    << " turns_since_target=" << turns_since_target << '\n';
    }

    if( type->id == mon_writhing_stalker &&
        ( mon_plan.target == nullptr || mon_plan.target->as_character() ) ) {
        const auto &state = writhing_stalker_state();
        // Retire this route's executable carriers before observation advances
        // or expires its state. The owning planner will renew a current route;
        // unrelated escape destinations and genuinely heard sound stay native.
        if( has_dest() && state.owns_waypoint( get_dest() ) ) {
            unset_dest();
        }
        if( wandf > 0 && !provocative_sound && state.owns_waypoint( wander_pos ) ) {
            wander_to( pos_abs(), 0 );
        }
        const auto waypoint_offset = state.committed_waypoint - state.last_observed_position;
        const bool completed_intermediate = state.phase == writhing_stalker::lifecycle_phase::shadowing &&
                                            state.has_committed_waypoint && state.has_last_observed_position &&
                                            state.committed_waypoint == pos_abs() &&
                                            std::max( std::abs( waypoint_offset.x() ), std::abs( waypoint_offset.y() ) ) >
                                            writhing_stalker_pursuit_standoff;
        const bool defer_look = !completed_intermediate &&
                                ( !mon_plan.fleeing || writhing_stalker_owns_retreat( *this ) ) &&
                                !writhing_stalker::target_observation_due( *this, false );
        if( defer_look ) {
            // The native target candidate does not carry a fresh physical sighting.
            // Keep moving to an earned destination without letting the generic
            // target adapter turn a skipped look into another observation.
            mon_plan.target = nullptr;
            writhing_stalker::advance_active_work( *this, to_turn<int>( calendar::turn ) );
            if( state.phase == writhing_stalker::lifecycle_phase::shadowing &&
                state.has_committed_waypoint &&
                writhing_stalker_waypoint_is_reachable( *this, here, state.committed_waypoint ) ) {
                set_dest( state.committed_waypoint );
                return;
            }
        }
        const stalker_target_observation observation = defer_look ? stalker_target_observation{} :
                observe_stalker_target( *this, true );
        if( Creature *watched = observation.target ) {
            // This observation and the response run synchronously before any
            // movement or map mutation. Reuse only this candidate's reach check.
            std::optional<bool> reachable = observation.attacker_reachable;
            const auto responding_to_attack = [&]() {
                if( !watched->as_character() ||
                    !writhing_stalker::has_recent_observed_attack( this, watched, this,
                            to_turn<int>( calendar::turn ), 2 ) ) {
                    return false;
                }
                if( !reachable ) {
                    reachable = writhing_stalker_can_reach_attacker( *this, here, *watched->as_character() );
                }
                return *reachable;
            };
            if( ( !mon_plan.fleeing || writhing_stalker_owns_retreat( *this ) || responding_to_attack() ) &&
                apply_writhing_stalker_plan_impl( *this, here, *watched, reachable, true ) ) {
                return;
            }
        }
    }
    if( mon_plan.target == nullptr && type->id == mon_writhing_stalker &&
        ( !mon_plan.fleeing || writhing_stalker_owns_retreat( *this ) ) ) {
        if( apply_writhing_stalker_no_target_plan( *this, here ) ) {
            return;
        }
    }

    // Friendly monsters here
    // Avoid for hordes of same-faction stuff or it could get expensive
    const mfaction_id actual_faction =
        friendly == 0 ? faction : monfaction_player;
    mon_plan.swarms =
        mon_plan.swarms &&
        mon_plan.target == nullptr; // Only swarm if we have no target
    if( mon_plan.group_morale || mon_plan.swarms ) {
        tracker.for_each_reachable(
            *this,
        [actual_faction]( const mfaction_id & other ) {
            return actual_faction == other;
        },
        [this, &seen_levels, &mon_plan]( Creature * other ) {
            if( !seen_levels.test( other->posz() + OVERMAP_DEPTH ) ) {
                return;
            }
            monster *mon_ptr = dynamic_cast<monster *>( other );
            if( mon_ptr == nullptr ) {
                return;
            }
            monster &mon = *mon_ptr;
            float rating =
                rate_target( mon, mon_plan.dist, mon_plan.smart_planning );
            if( mon_plan.group_morale && rating <= 10 ) {
                morale += 10 - rating;
            }
            if( mon_plan.swarms ) {
                if( rating < 5 ) { // Too crowded here
                    wander_pos = pos_abs();
                    while( wander_pos == pos_abs() ) {
                        wander_pos += point( rng( -3, 3 ), rng( -3, 3 ) );
                    }
                    wandf = 2;
                    mon_plan.target = nullptr;
                    // Swarm to the furthest ally you can see
                } else if( rating < FLT_MAX && rating > mon_plan.dist &&
                           wandf <= 0 ) {
                    mon_plan.target = &mon;
                    mon_plan.dist = rating;
                }
            }
        } );
    }

    // Operating monster keep you safe while they operate, how nice....
    if( type->has_special_attack( "OPERATE" ) ) {
        if( has_effect( effect_operating ) ) {
            friendly = 100;
            for( Creature *critter : here.get_creatures_in_radius( pos_bub(), 6 ) ) {
                monster *mon = dynamic_cast<monster *>( critter );
                if( mon != nullptr && mon->type->in_species( species_ZOMBIE ) ) {
                    anger = 100;
                } else {
                    anger = 0;
                }
            }
        }
    }

    if( mon_plan.target == nullptr && type->id == mon_zombie_rider ) {
        if( apply_zombie_rider_remembered_plan( *this, here ) ) {
            return;
        }
        if( apply_active_zombie_rider_camp_intent_without_target( *this, here,
                "camp_pressure_no_acquired_target" ) ) {
            return;
        }
        const auto perf_started = std::chrono::steady_clock::now();
        const bool player_same_level = player_character.posz() == posz() &&
                                       seen_levels.test( player_character.posz() + OVERMAP_DEPTH );
        const bool sees_player = player_same_level && sees( here, player_character );
        const int distance_to_player = rl_dist( pos_bub(), player_character.pos_bub() );
        const bool line_of_fire = player_same_level && distance_to_player <= 18 &&
                                  zombie_rider_line_of_fire( here, pos_bub(), player_character );
        const auto perf_done = std::chrono::steady_clock::now();
        const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>( perf_done -
                                perf_started ).count();
        hostile_ecology_debug_log() << "zombie_rider target_probe: target=no sees_player="
                                    << ( sees_player ? "yes" : "no" )
                                    << " distance=" << distance_to_player
                                    << " line_of_fire=" << ( line_of_fire ? "yes" : "no" )
                                    << " hp=" << hp_percentage()
                                    << " run=" << ( has_effect( effect_run ) ? "yes" : "no" )
                                    << " eval_us=" << elapsed_us << '\n';
    }

    if( has_effect( effect_dragging ) ) {

        if( type->has_special_attack( "OPERATE" ) ) {

            bool found_path_to_couch = false;
            tripoint_bub_ms tmp( pos_bub() + point( 12, 12 ) );
            tripoint_bub_ms couch_loc;
            for( const tripoint_bub_ms &couch_pos :
                 here.find_furnitures_with_flag_in_radius(
                     pos_bub(), 10, ter_furn_flag::TFLAG_AUTODOC_COUCH ) ) {
                if( here.clear_path( pos_bub(), couch_pos, 10, 0, 100 ) ) {
                    if( rl_dist( pos_bub(), couch_pos ) < rl_dist( pos_bub(), tmp ) ) {
                        tmp = couch_pos;
                        found_path_to_couch = true;
                        couch_loc = couch_pos;
                    }
                }
            }

            if( !found_path_to_couch ) {
                anger = 0;
                remove_effect( effect_dragging );
            } else {
                set_dest( here.get_abs( couch_loc ) );
            }
        }

    } else if( mon_plan.target != nullptr ) {

        if( ( type->id != mon_writhing_stalker || !mon_plan.fleeing ||
              writhing_stalker_owns_retreat( *this ) ) &&
            apply_targeted_live_plan_adapter( *this, here, *mon_plan.target ) ) {
            return;
        }

        const tripoint_abs_ms dest = mon_plan.target->pos_abs();
        Creature::Attitude att_to_target = attitude_to( *mon_plan.target );
        if( att_to_target == Attitude::HOSTILE && !mon_plan.fleeing ) {
            set_dest( dest );
        } else if( mon_plan.fleeing ) {
            tripoint_abs_ms away = pos_abs() - dest + pos_abs();
            // Aloft fliers descend, grounded fliers take off; non-fliers stay
            // at current z. Mirror in monster::hear_sound.
            int chosen_z = posz();
            if( flies() ) {
                map &here = get_map();
                const tripoint_bub_ms here_bub = pos_bub();
                const bool grounded = here.has_floor_or_water( here_bub );
                if( !grounded && here.valid_move( here_bub, here_bub + tripoint::below,
                                                  false, true ) ) {
                    chosen_z = posz() - 1;
                } else if( grounded &&
                           here.valid_move( here_bub, here_bub + tripoint::above, false,
                                            true ) ) {
                    chosen_z = posz() + 1;
                }
            }
            away.z() = chosen_z;
            set_dest( away );
        }
        if( ( mon_plan.angers_hostile_weak || mon_plan.fears_hostile_weak ||
              mon_plan.placate_hostile_weak ) &&
            att_to_target != Attitude::FRIENDLY ) {
            int hp_per = mon_plan.target->hp_percentage();
            if( hp_per <= 70 ) {
                if( mon_plan.angers_hostile_weak && anger <= 40 ) {
                    anger += 10 - static_cast<int>( hp_per / 10 );
                    if( x_in_y( anger, 100 ) ) {
                        add_msg_debug( debugmode::DF_MONSTER,
                                       "%s's character aggro triggered by %s's weakness",
                                       name(), mon_plan.target->disp_name() );
                        aggro_character = true;
                    }
                } else if( mon_plan.fears_hostile_weak ) {
                    morale -= 10 - static_cast<int>( hp_per / 10 );
                } else if( mon_plan.placate_hostile_weak ) {
                    anger -= 10 - static_cast<int>( hp_per / 10 );
                }
            }
        }
    } else if( !patrol_route.empty() ) {
        // If we have a patrol route and no target, find the current step on the
        // route
        tripoint_abs_ms next_stop = patrol_route.at( next_patrol_point );

        // if there is more than one patrol point, advance to the next one if we're
        // almost there this handles impassable obstacles but patrollers can still
        // get stuck
        if( ( patrol_route.size() > 1 ) && rl_dist( next_stop, pos_abs() ) < 2 ) {
            next_patrol_point = ( next_patrol_point + 1 ) % patrol_route.size();
            next_stop = patrol_route.at( next_patrol_point );
        }
        set_dest( next_stop );
    } else if( friendly != 0 && has_effect( effect_led_by_leash ) &&
               pos_abs().z() == get_dest().z() ) {
        // visibility doesn't matter, we're getting pulled by a leash
        // To use stairs smoothly, if the destination is on a different Z-level,
        // move there first.
        set_dest( player_character.pos_abs() );
        if( friendly > 0 && one_in( 3 ) ) {
            // Grow restless with no targets
            friendly--;
        }
    } else if( friendly > 0 && one_in( 3 ) ) {
        // Grow restless with no targets
        friendly--;
    } else if( is_pet_follow() && sees( here, player_character ) &&
               ( pos_abs().z() == player_character.pos_abs().z() ||
                 pos_abs().z() == get_dest().z() ) ) {
        // Simpleminded animals are too dumb to follow the player.
        // To use stairs smoothly, if the destination is on a different Z-level,
        // move there first.
        set_dest( player_character.pos_abs() );
    }
}

/**
 * Method to make monster movement speed consistent in the face of staggering
 * behavior and differing distance metrics. It works by scaling the cost to take
 * a step by how much that step reduces the distance to your goal. Since it
 * incorporates the current distance metric, it also scales for diagonal vs
 * orthogonal movement.
 **/
static float get_stagger_adjust( const tripoint_bub_ms &source,
                                 const tripoint_bub_ms &destination,
                                 const tripoint_bub_ms &next_step )
{
    // TODO: push this down into rl_dist
    const float initial_dist =
        trigdist ? trig_dist( source, destination ) : rl_dist( source, destination );
    const float new_dist = trigdist ? trig_dist( next_step, destination )
                           : rl_dist( next_step, destination );
    // If we return 0, it wil cancel the action.
    return std::max( 0.01f, initial_dist - new_dist );
}

/**
 * Returns true if the given square presents a possibility of drowning for the
 * monster: it's deep water, it's liquid, the monster can drown, and there is no
 * boardable vehicle part present.
 */
bool monster::is_aquatic_danger( const tripoint_bub_ms &at_pos ) const
{
    map &here = get_map();
    return here.has_flag_ter( ter_furn_flag::TFLAG_DEEP_WATER, at_pos ) &&
           here.has_flag( ter_furn_flag::TFLAG_LIQUID, at_pos ) && can_drown() &&
           !here.veh_at( at_pos ).part_with_feature( "BOARDABLE", false );
}

bool monster::die_if_drowning( const tripoint_bub_ms &at_pos, const int chance )
{
    map &here = get_map();

    if( is_aquatic_danger( at_pos ) && one_in( chance ) ) {
        add_msg_if_player_sees( at_pos, _( "The %s drowns!" ), name() );
        die( &here, nullptr );
        return true;
    }
    return false;
}

// General movement.
// Currently, priority goes:
// 1) Special Attack
// 2) Sight-based tracking
// 3) Scent-based tracking
// 4) Sound-based tracking
void monster::move()
{
    if( is_caol_predator() && !overmap_buffer.predator_activity_for( *this,
            predator_activation::representation::local, pos_abs() ) ) {
        return;
    }
    // Include native targeting/action work before the species hook. The
    // authenticated prepare_step route remains its separately timed child.
    std::optional<raid_perf_scope> diagnostic;
    if( migo_intent() ) {
        diagnostic.emplace( raid_perf_stage::migo_local_move );
    }
    map &here = get_map();

    add_msg_debug( debugmode::DF_MONMOVE,
                   "Monster %s starting monmove::move, remaining moves %d", name(),
                   moves );
    // We decrement wandf no matter what.  We'll save our wander_to plans until
    // after we finish out set_dest plans, UNLESS they time out first.
    if( wandf > 0 ) {
        wandf--;
    }

    // Hallucinations have a chance of disappearing each turn
    if( is_hallucination() && one_in( 25 ) ) {
        die( &here, nullptr );
        return;
    }
    Character &player_character = get_player_character();
    behavior::monster_oracle_t oracle( this );
    behavior::tree goals;
    goals.add( type->get_goals() );
    std::string action = goals.tick( &oracle );
    if( type->id == mon_zombie_rider ) {
        hostile_ecology_debug_log() << "zombie_rider impact_dispatch action=" << action
                                    << " ready=" << ( zombie_rider_pursuit_state().impact_ready ? "yes" : "no" )
                                    << " turn=" << to_turn<int>( calendar::turn ) << '\n';
    }
    //The monster can consume objects it stands on. Check if there are any.
    //If there are. Consume them.
    // TODO: Stick this in a map and dispatch to it via the action string.
    // TODO: Create a special attacks whitelist unordered map instead of an if chain.
    std::map<std::string, mtype_special_attack>::const_iterator attack =
        type->special_attacks.find( action );
    if( attack != type->special_attacks.end() && attack->second->call( *this ) ) {
        if( special_attacks.count( action ) != 0 ) {
            reset_special( action );
        }
        // A behavior-tree-selected impact has already resolved the rider's
        // one prepared contact action.  Do not enter the generic special
        // loop below, where a bite (or another special) could immediately
        // follow it in this same move invocation.
        if( type->id == mon_zombie_rider && action == "zombie_rider_impact" ) {
            return;
        }
    }
    // record position before moving to put the player there if we're dragging
    tripoint_abs_ms drag_to = pos_abs();

    const bool pacified = has_effect( effect_pacified );

    if( type->id == mon_zombie_rider && !pacified && !is_hallucination() ) {
        zombie_rider_overmap_ai::rider_pursuit_state &state = zombie_rider_pursuit_state();
        const int now_turn = to_turn<int>( calendar::turn );
        if( state.impact_recovery_until_turn >= now_turn ) {
            // A successful named impact gives the target one real action
            // opportunity.  Do not turn it into a general retreat: only this
            // rider's current invocation is held, and its destination stays
            // intact for the next turn.
            moves = 0;
            return;
        }

        // An armed rider impact is a one-step physical closing action, rather
        // than an ordinary special selected by lexical map order.  In particular,
        // "bite" otherwise precedes "zombie_rider_impact" in the generic loop,
        // allowing a ready bite to consume the contact turn that the rider just
        // earned by closing.  Resolve the named action before that loop and stop
        // this invocation after it, exactly as the behavior-tree path does.
        if( state.impact_ready ) {
            if( special_available( "zombie_rider_impact" ) ) {
                const auto impact = type->special_attacks.find( "zombie_rider_impact" );
                if( impact != type->special_attacks.end() && impact->second->call( *this ) ) {
                    reset_special( "zombie_rider_impact" );
                    return;
                }
            }
            // A fresh closing step reserves this contact for impact.  While
            // that named attack cools down, do not allow a ready bite to
            // preempt it; pursuit continues whenever the target separates.
            Creature *const target = attack_target();
            if( target != nullptr && is_adjacent( target, false ) ) {
                moves = 0;
                return;
            }
        }
    }

    // First, use the special attack, if we can!
    // The attack may change `monster::special_attacks` (e.g. by transforming
    // this into another monster type). Therefore we can not iterate over it
    // directly and instead iterate over the map from the monster type
    // (properties of monster types should never change).
    if( !has_flag( json_flag_CANNOT_ATTACK ) ) {
        for( const auto &sp_type : type->special_attacks ) {
            const std::string &special_name = sp_type.first;
            const auto local_iter = special_attacks.find( special_name );
            if( local_iter == special_attacks.end() ) {
                continue;
            }
            mon_special_attack &local_attack_data = local_iter->second;
            if( !local_attack_data.enabled ) {
                continue;
            }

            add_msg_debug( debugmode::DF_MATTACK,
                           "%s attempting a special attack %s, cooldown %d", name(),
                           sp_type.first, local_attack_data.cooldown );

            // Cooldowns are decremented in monster::process_turn

            if( local_attack_data.cooldown == 0 && !pacified && !is_hallucination() ) {
                const bool special_succeeded = sp_type.second->call( *this );
                if( !special_succeeded ) {
                    add_msg_debug( debugmode::DF_MATTACK, "Attack failed" );
                    continue;
                }

                // `special_attacks` might have changed at this point. Sadly
                // `reset_special` doesn't check the attack name, so we need to do it
                // here.
                if( special_attacks.count( special_name ) == 0 ) {
                    continue;
                }
                reset_special( special_name );
                if( type->id == mon_zombie_rider && special_name == "zombie_rider_impact" ) {
                    return;
                }
            }
        }
    }

    // Check if they're dragging a foe and find their hapless victim
    Character *dragged_foe = find_dragged_foe();

    // Give nursebots a chance to do surgery.
    nursebot_operate( dragged_foe );

    // The monster can sometimes hang in air due to last fall being blocked
    gravity_check();
    if( is_dead() ) {
        return;
    }

    // if the monster is in a deep water tile, it has a chance to drown
    if( die_if_drowning( pos_bub(), 10 ) ) {
        return;
    }

    if( moves < 0 ) {
        return;
    }

    // TODO: Move this to attack_at/move_to/etc. functions
    bool attacking = false;
    if( !move_effects( attacking ) ) {
        moves = 0;
        return;
    }
    if( has_flag( mon_flag_IMMOBILE ) || has_flag( mon_flag_RIDEABLE_MECH ) ||
        has_flag( json_flag_CANNOT_MOVE ) ) {
        moves = 0;
        return;
    }
    if( has_effect( effect_immobilization ) ) {
        moves = 0;
        return;
    }
    if( has_effect( effect_stunned ) || has_effect( effect_psi_stunned ) ) {
        stumble_involuntary();
        moves = 0;
        return;
    }
    if( friendly > 0 ) {
        --friendly;
    }
    const optional_vpart_position ovp = here.veh_at( pos_bub() );
    if( has_effect( effect_harnessed ) ) {
        if( !ovp.part_with_feature( "ANIMAL_CTRL", true ) ) {
            remove_effect( effect_harnessed ); // the harness part probably broke
        } else {
            moves = 0;
            return; // don't move if harnessed
        }
    }
    const std::optional<vpart_reference> vp_boardable =
        ovp.part_with_feature( "BOARDABLE", true );
    if( vp_boardable && friendly != 0 ) {
        const vehicle &veh = vp_boardable->vehicle();
        if( veh.is_moving() && veh.get_monster( here, vp_boardable->part_index() ) ) {
            moves = 0;
            return; // don't move if friendly and passenger in a moving vehicle
        }
    }
    if( migo_tower::move_local( *this ) ) {
        return;
    }
    // An arrived refuge has no outstanding route. Hold it between sightings
    // instead of wandering off with scent, sound or a failed-move stumble.
    if( type->id == mon_writhing_stalker && get_dest() == pos_abs() ) {
        const auto &state = writhing_stalker_state();
        const bool resting = state.phase == writhing_stalker::lifecycle_phase::cooldown &&
                             state.has_retreat_waypoint && state.retreat_waypoint == pos_abs() &&
                             state.cooldown_active( to_turn<int>( calendar::turn ) );
        const bool watching = state.phase == writhing_stalker::lifecycle_phase::shadowing &&
                              state.sighting_active_turn >= 0 && state.has_committed_waypoint &&
                              state.committed_waypoint == pos_abs() && has_dest();
        if( resting || watching ) {
            moves = 0;
            path.clear();
            return;
        }
    }
    // Set attitude to attitude to our current target
    monster_attitude current_attitude = attitude( nullptr );
    if( !is_wandering() ) {
        if( get_dest() == player_character.pos_abs() ) {
            current_attitude = attitude( &player_character );
        } else {
            for( const npc &guy : g->all_npcs() ) {
                if( get_dest() == guy.pos_abs() ) {
                    current_attitude = attitude( &guy );
                }
            }
        }
    }

    // Flesh raptors normally keep distance, but a committed swoop must finish the attack run.
    const bool flesh_raptor_committed_swoop = is_flesh_raptor( *this ) &&
            get_dest() == player_character.pos_abs() &&
            pos_abs().z() == player_character.pos_abs().z() &&
            rl_dist( pos_bub(), player_character.pos_bub() ) > 1 &&
            rl_dist( pos_bub(), player_character.pos_bub() ) <= 6 && wandf == 0;
    if( flesh_raptor_committed_swoop ) {
        current_attitude = MATT_ATTACK;
    }
    if( is_pet_follow() || ( friendly != 0 && has_effect( effect_led_by_leash ) ) ) {
        const int dist = rl_dist( pos_abs(), get_dest() );
        if( ( dist <= 1 || ( dist <= 2 && !has_effect( effect_led_by_leash ) &&
                             sees( here, player_character ) ) ) &&
            ( get_dest() == player_character.pos_abs() &&
              pos_abs().z() == player_character.pos_abs().z() ) ) {
            moves = 0;
            stumble_voluntary();
            return;
        }
    } else if( ( current_attitude == MATT_IGNORE && patrol_route.empty() ) ||
               ( ( current_attitude == MATT_FOLLOW ||
                   ( has_flag( mon_flag_KEEP_DISTANCE ) && !( current_attitude == MATT_FLEE ) &&
                     !flesh_raptor_committed_swoop ) )
                 && rl_dist( pos_abs(), get_dest() ) <= type->tracking_distance ) ) {
        moves = 0;
        stumble_voluntary();
        return;
    }

    bool moved = false;
    tripoint_bub_ms destination;

    bool try_to_move = false;
    creature_tracker &creatures = get_creature_tracker();

    // Check z-level neighbors too so creatures on stairs aren't falsely stuck
    for( const tripoint_bub_ms &dest : here.points_in_radius( pos_bub(), 1, 1 ) ) {
        if( dest != pos_bub() ) {
            if( can_move_to( dest ) && creatures.creature_at( dest, true ) == nullptr ) {
                try_to_move = true;
                break;
            }
        }
    }

    // If true, don't try to greedily avoid locally bad paths
    bool pathed = false;
    tripoint_bub_ms local_dest = here.get_bub( get_dest() );
    if( type->id == mon_zombie_rider ) {
        const zombie_rider_overmap_ai::rider_pursuit_state &state = zombie_rider_pursuit_state();
        // A current planner destination (camp circle/investigate/attack/
        // withdraw, or any live pressure response) owns movement.  The
        // remembered waypoint is authoritative only while the current
        // logical destination is still that waypoint.
        if( state.has_movement_waypoint && get_dest() == state.movement_waypoint ) {
            const tripoint_bub_ms waypoint = here.get_bub( state.movement_waypoint );
            if( here.inbounds( waypoint ) ) {
                local_dest = waypoint;
            }
        }
    }
    if( try_to_move ) {
        // Move using vision by follow smells and sounds
        bool move_without_target = false;
        if( is_wandering() && has_intelligence() && can_see() ) {
            if( has_flag( mon_flag_SMELLS ) ) {
                unset_dest();
                tripoint_bub_ms tmp = tripoint_bub_ms( scent_move() );
                if( tmp.x() != -1 ) {
                    local_dest = tmp;
                    move_without_target = true;
                    add_msg_debug( debugmode::DF_MONMOVE, "%s follows smell using vision",
                                   name() );
                }
            }
            if( !move_without_target && wandf > 0 && friendly == 0 ) {
                unset_dest();
                if( wander_pos != pos_abs() ) {
                    local_dest = here.get_bub( wander_pos );
                    move_without_target = true;
                    add_msg_debug( debugmode::DF_MONMOVE, "%s follows sound using vision",
                                   name() );
                }
            }
        }

        if( !is_wandering() || move_without_target ) {
            while( !path.empty() && path.front() == pos_bub() ) {
                path.erase( path.begin() );
            }

            const pathfinding_settings &pf_settings = get_pathfinding_settings();
            if( pf_settings.max_dist >= rl_dist( pos_bub(), local_dest ) &&
                ( path.empty() || rl_dist( pos_bub(), path.front() ) >= 2 || path.back() != local_dest ) ) {
                // We need a new path
                if( can_pathfind() ) {
                    path = here.route( *this, pathfinding_target::point( local_dest ) );
                    if( path.empty() ) {
                        increment_pathfinding_cd();
                    }
                } else {
                    path = here.straight_route( pos_bub(), local_dest );
                    if( !path.empty() ) {
                        if( std::any_of( path.begin(), path.end(), get_path_avoid() ) ) {
                            path.clear();
                        }
                    }
                }
                if( !path.empty() ) {
                    reset_pathfinding_cd();
                }
            }

            // Try to respect old paths, even if we can't pathfind at the moment
            if( !path.empty() && path.back() == local_dest ) {
                destination = path.front();
                moved = true;
                pathed = true;
            } else {
                // Straight line forward, probably because we can't pathfind (well
                // enough)
                destination = local_dest;
                moved = true;
            }
        }
    }
    if( !moved && has_flag( mon_flag_SMELLS ) ) {
        // No sight... or our plans are invalid (e.g. moving through a transparent,
        // but
        //  solid, square of terrain).  Fall back to smell if we have it.
        unset_dest();
        tripoint_bub_ms tmp = tripoint_bub_ms( scent_move() );
        if( tmp.x() != -1 ) {
            destination = tmp;
            moved = true;
            add_msg_debug( debugmode::DF_MONMOVE, "%s follows smell to not use vision",
                           name() );
        }
    }
    if( wandf > 0 && !moved &&
        friendly == 0 ) { // No LOS, no scent, so as a fall-back follow sound
        unset_dest();
        if( wander_pos != pos_abs() ) {
            destination = here.get_bub( wander_pos );
            moved = true;
            add_msg_debug( debugmode::DF_MONMOVE, "%s follows sound to not use vision",
                           name() );
        }
    }

    point_rel_ms new_d( destination.xy() - pos_bub().xy() );

    // toggle facing direction for sdl flip
    if( !g->is_tileset_isometric() ) {
        if( new_d.x() < 0 ) {
            facing = FacingDirection::LEFT;
        } else if( new_d.x() > 0 ) {
            facing = FacingDirection::RIGHT;
        }
    } else {
        if( new_d.y() <= 0 && new_d.x() <= 0 ) {
            facing = FacingDirection::LEFT;
        }
        if( new_d.x() >= 0 && new_d.y() >= 0 ) {
            facing = FacingDirection::RIGHT;
        }
    }

    tripoint_abs_ms next_step;
    const bool can_open_doors =
        has_flag( mon_flag_CAN_OPEN_DOORS ) && !is_hallucination();
    const bool staggers = has_flag( mon_flag_STUMBLES );
    if( moved ) {
        // Implement both avoiding obstacles and staggering.
        moved = false;
        float switch_chance = 0.0f;
        const bool can_bash = !bash_skill().empty();
        // This is a float and using trig_dist() because that Does the Right
        // Thing(tm) in both circular and roguelike distance modes.
        const float distance_to_target = trig_dist( pos_bub(), destination );
        tripoint_bub_ms loc = pos_bub();
        std::vector<tripoint_bub_ms> options = squares_closer_to( loc, destination );
        if( destination.z() < loc.z() ) {
            // HACK: Consider moving straight downward (because we might be flying!)
            tripoint_bub_ms directly_below( loc.x(), loc.y(), loc.z() - 1 );
            // EXTRA SUPER DUPER HACK: Put it at the front so it's checked first.
            options.insert( options.begin(), directly_below );
        }
        for( tripoint_bub_ms &candidate : options ) {
            // rare scenario when monster is on the border of the map and it's goal is
            // outside of the map
            if( !here.inbounds( candidate ) ) {
                continue;
            }

            bool via_ramp = false;
            int rampPos = 0;
            if( here.has_flag( ter_furn_flag::TFLAG_RAMP_UP, candidate ) ) {
                via_ramp = true;
                rampPos -= 1;
                candidate += tripoint_rel_ms::above;
            } else if( here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, candidate ) ) {
                via_ramp = true;
                rampPos += 1;
                candidate += tripoint_rel_ms::below;
            }
            const tripoint_abs_ms candidate_abs = here.get_abs( candidate );

            const bool is_z_move = candidate.z() != pos_abs().z();
            if( is_z_move ) {
                bool can_z_move = true;
                if( !here.valid_move( pos_bub(), candidate, false, true, via_ramp ) ) {
                    // Can't phase through floor
                    can_z_move = false;
                }

                // If we're trying to go up but can't fly, check if we can climb. If we
                // can't, then don't This prevents non-climb/fly enemies running up
                // walls. Regular stairs (GOES_UP without DIFFICULT_Z) are traversable
                // by any creature, consistent with can_reach_to(). Ladders, ropes, and
                // scaffolding (DIFFICULT_Z) still require climbing ability.
                if( candidate.z() > pos_abs().z() && !( via_ramp || flies() ) &&
                    !( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, pos_bub() ) &&
                       !here.has_flag( ter_furn_flag::TFLAG_DIFFICULT_Z, pos_bub() ) ) ) {
                    if( !can_climb() || !here.has_floor_or_support( candidate ) ) {
                        if( !here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, pos_bub() ) ||
                            !here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, candidate ) ) {
                            // Can't "jump" up a whole z-level
                            can_z_move = false;
                        }
                    }
                }

                // Last chance - we can still do the z-level stair teleport bullshit
                // that isn't removed yet
                // TODO: Remove z-level stair bullshit teleport after aligning all
                // stairs
                if( !can_z_move &&
                    pos_bub().x() / ( SEEX * 2 ) == candidate.x() / ( SEEX * 2 ) &&
                    pos_bub().y() / ( SEEY * 2 ) == candidate.y() / ( SEEY * 2 ) ) {
                    const tripoint_bub_ms upper =
                        candidate.z() > pos_abs().z() ? candidate : pos_bub();
                    const tripoint_bub_ms lower =
                        candidate.z() > pos_abs().z() ? pos_bub() : candidate;
                    if( here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, upper ) &&
                        here.has_flag( ter_furn_flag::TFLAG_GOES_UP, lower ) ) {
                        can_z_move = true;
                    }
                }

                if( !can_z_move ) {
                    continue;
                }
            }

            // A flag to allow non-stumbling critters to stumble when the most direct
            // choice is bad.
            bool bad_choice = false;

            const Creature *target =
                creatures.creature_at( candidate, is_hallucination() );
            if( target != nullptr ) {
                if( is_hallucination() != target->is_hallucination() &&
                    !target->is_avatar() ) {
                    // Hallucinations should only be capable of targeting the player or
                    // other hallucinations.
                    continue;
                }
                const Attitude att = attitude_to( *target );
                if( att == Attitude::HOSTILE &&
                    ( !is_z_move || here.on_matching_stairs( pos_bub(), candidate ) ) ) {
                    // When attacking an adjacent enemy, we're direct.
                    moved = true;
                    next_step = candidate_abs;
                    break;
                }
                if( att == Attitude::FRIENDLY &&
                    ( target->is_avatar() || target->is_npc() ||
                      target->has_flag( mon_flag_QUEEN ) ) ) {
                    // Friendly firing the player or an NPC is illegal for gameplay
                    // reasons. Monsters should instinctively avoid attacking queens that
                    // regenerate their own population.
                    continue;
                }
                if( !has_flag( mon_flag_ATTACKMON ) && !has_flag( mon_flag_PUSH_MON ) ) {
                    // Bail out if there's a non-hostile monster in the way and we're not
                    // pushy.
                    continue;
                }
                // Friendly fire and pushing are always bad choices - they take a lot of
                // time
                bad_choice = true;
            }

            // is there an openable door?
            if( can_open_doors &&
                here.open_door( *this, candidate, !here.is_outside( pos_bub() ), true ) ) {
                moved = true;
                next_step = candidate_abs;
                continue;
            } else if( can_open_doors &&
                       doors::can_unlock_door( here, *this, candidate ) ) {
                doors::unlock_door( here, *this, candidate );
                moved = true;
                next_step = candidate_abs;
                continue;
            }

            // Try to shove vehicle out of the way
            shove_vehicle( destination, tripoint_bub_ms( candidate ) );
            // Bail out if we can't move there and we can't bash.
            if( !pathed && !can_move_to( candidate ) ) {
                if( !can_bash || has_flag( json_flag_CANNOT_ATTACK ) ) {
                    continue;
                }
                // Don't bash if we're just tracking a noise.
                if( !provocative_sound && is_wandering() &&
                    destination == here.get_bub( wander_pos ) ) {
                    continue;
                }
                const int estimate = here.bash_rating( bash_estimate(), candidate );
                if( estimate <= 0 ) {
                    continue;
                }

                if( estimate < 5 ) {
                    bad_choice = true;
                }
            }

            const float progress =
                distance_to_target -
                trig_dist( tripoint_bub_ms( candidate.xy(), candidate.z() + rampPos ),
                           destination );
            // The x2 makes the first (and most direct) path twice as likely,
            // since the chance of switching is 1/1, 1/4, 1/6, 1/8
            switch_chance += progress * 2;
            // Randomly pick one of the viable squares to move to weighted by
            // distance.
            if( progress > 0 && ( !moved || x_in_y( progress, switch_chance ) ) ) {
                moved = true;
                next_step = candidate_abs;
                // If we stumble, pick a random square, otherwise take the first one,
                // which is the most direct path.
                // Except if the direct path is bad, then check others
                // Or if the path is given by pathfinder
                if( !staggers && ( !bad_choice || pathed ) ) {
                    break;
                }
            }
        }
    }
    // Finished logic section.  By this point, we should have chosen a square to
    //  move to (moved = true).
    if( moved ) { // Actual effects of moving to the square we've chosen
        const tripoint_bub_ms local_next_step = here.get_bub( next_step );
        const bool did_something =
            ( !pacified && attack_at( local_next_step ) ) ||
            ( !pacified && can_open_doors &&
              here.open_door( *this, local_next_step, !here.is_outside( pos_bub() ) ) ) ||
            ( !pacified && bash_at( local_next_step ) ) ||
            ( !pacified && push_to( local_next_step, 0, 0 ) ) ||
            move_to( local_next_step, false, false,
                     get_stagger_adjust( pos_bub(), destination, local_next_step ) );

        if( !did_something ) {
            mod_moves( -get_speed() ); // If we don't do this, we'll get infinite loops.
        }
        if( has_effect( effect_dragging ) && dragged_foe != nullptr ) {

            if( !dragged_foe->has_effect( effect_grabbed ) ) {
                dragged_foe = nullptr;
                remove_effect( effect_dragging );
            } else if( drag_to != pos_abs() &&
                       creatures.creature_at( drag_to ) == nullptr ) {
                dragged_foe->move_to( drag_to );
            }
        }
    } else {
        moves = 0;
        stumble_voluntary();
        path.clear();
    }
    if( has_effect( effect_led_by_leash ) ) {
        if( rl_dist( pos_abs(), player_character.pos_abs() ) > 2 ) {
            // Either failed to keep up with the player or moved away
            remove_effect( effect_led_by_leash );
            add_msg( m_info, _( "You lose hold of a leash." ) );
        }
    }
}

Character *monster::find_dragged_foe()
{
    // Make sure they're actually dragging someone.
    if( !dragged_foe_id.is_valid() || !has_effect( effect_dragging ) ) {
        dragged_foe_id = character_id();
        return nullptr;
    }

    // Dragged critters may die or otherwise become invalid, which is why we look
    // them up each time. Luckily, monsters dragging critters is relatively rare,
    // so this check should happen infrequently.
    Character *dragged_foe = g->critter_by_id<Character>( dragged_foe_id );

    if( dragged_foe == nullptr ) {
        // Target no longer valid.
        dragged_foe_id = character_id();
        remove_effect( effect_dragging );
    }

    return dragged_foe;
}

// Nursebot surgery code
void monster::nursebot_operate( Character *dragged_foe )
{
    // No dragged foe, nothing to do.
    if( dragged_foe == nullptr || !has_dest() ) {
        return;
    }

    // Nothing to do if they can't operate, or they don't think they're dragging.
    if( !( type->has_special_attack( "OPERATE" ) && has_effect( effect_dragging ) ) ) {
        return;
    }

    creature_tracker &creatures = get_creature_tracker();
    map &here = get_map();
    if( rl_dist( pos_abs(), get_dest() ) == 1 &&
        !here.has_flag_furn( ter_furn_flag::TFLAG_AUTODOC_COUCH,
                             here.get_bub( get_dest() ) ) &&
        !has_effect( effect_operating ) ) {
        if( dragged_foe->has_effect( effect_grabbed ) &&
            !has_effect( effect_countdown ) &&
            ( creatures.creature_at( get_dest() ) == nullptr ||
              creatures.creature_at( get_dest() ) == dragged_foe ) ) {
            add_msg( m_bad,
                     _( "The %1$s slowly but firmly puts %2$s down onto the Autodoc "
                        "couch." ),
                     name(), dragged_foe->disp_name() );

            dragged_foe->move_to( get_dest() );

            // There's still time to get away
            add_effect( effect_countdown, 2_turns );
            add_msg( m_bad,
                     _( "The %s produces a syringe full of some translucent liquid." ),
                     name() );
        } else if( creatures.creature_at( get_dest() ) != nullptr &&
                   has_effect( effect_dragging ) ) {
            sounds::sound( pos_bub(), 8, sounds::sound_t::electronic_speech,
                           string_format( _(
                                              "a soft robotic voice say, \"Please step away from the "
                                              "Autodoc, this patient needs immediate care.\"" ) ) );
            // TODO: Make it able to push NPC/player
            push_to( here.get_bub( get_dest() ), 4, 0 );
        }
    }
    if( get_effect_dur( effect_countdown ) == 1_turns &&
        !has_effect( effect_operating ) ) {
        if( dragged_foe->has_effect( effect_grabbed ) ) {

            const bionic_collection &collec = *dragged_foe->my_bionics;
            cata_assert( !collec.empty() );
            const int index = rng( 0, collec.size() - 1 );
            const bionic *const target_cbm = &collec[index];
            const bionic &real_target =
                target_cbm->is_included()
                ? **dragged_foe->find_bionic_by_uid( target_cbm->get_parent_uid() )
                : *target_cbm;

            // 8 intelligence*4 + 8 first aid*4 + 3 computer *3 + 4 electronic*1 = 77
            const float adjusted_skill =
                static_cast<float>( 77 ) -
                std::min( static_cast<float>( 40 ),
                          static_cast<float>( 77 ) -
                          static_cast<float>( 77 ) / static_cast<float>( 10.0 ) );

            dragged_foe->cancel_activity();
            get_player_character().uninstall_bionic( real_target, *this, *dragged_foe,
                    adjusted_skill );

            // Remove target grab
            for( const effect &eff :
                 dragged_foe->get_effects_with_flag( json_flag_GRAB ) ) {
                dragged_foe->remove_effect( eff.get_id() );
            }
            // And our own grab filters
            for( const effect &eff : get_effects_with_flag( json_flag_GRAB_FILTER ) ) {
                remove_effect( eff.get_id() );
            }
            dragged_foe_id = character_id();
        }
    }
}

// footsteps will determine how loud a monster's normal movement is
// and create a sound in the monsters location when they move
void monster::footsteps( const tripoint_bub_ms &p )
{
    if( is_hallucination() ) {
        return;
    }

    if( made_footstep ) {
        return;
    }
    made_footstep = true;
    int volume = 6; // same as player's footsteps
    if( flies() || has_flag( mon_flag_SILENTMOVES ) ) {
        volume = 0; // Flying monsters don't have footsteps!
    }
    if( digging() ) {
        volume = 10;
    }
    switch( type->size ) {
        case creature_size::tiny:
            volume = 0; // No sound for the tinies
            break;
        case creature_size::small:
            volume /= 3;
            break;
        case creature_size::medium:
            break;
        case creature_size::large:
            volume *= 1.5;
            break;
        case creature_size::huge:
            volume *= 2;
            break;
        default:
            break;
    }
    if( has_flag( mon_flag_LOUDMOVES ) ) {
        volume += 6;
    } else if( has_flag( mon_flag_QUIETMOVES ) ) {
        volume -= 3;
    }
    if( volume == 0 ) {
        return;
    }
    int dist = rl_dist( p, get_player_character().pos_bub() );
    sounds::add_footstep( p, volume, dist, this, type->get_footsteps() );
}

tripoint_bub_ms monster::scent_move()
{
    map &here = get_map();
    // TODO: Remove when scentmap is 3D
    if( std::abs( posz() - here.get_abs_sub().z() ) > SCENT_MAP_Z_REACH ) {
        return {-1, -1, INT_MIN};
    }
    scent_map &scents = get_scent();
    bool in_range = scents.inbounds( pos_bub() );
    if( !in_range ) {
        return {-1, -1, INT_MIN};
    }

    const std::set<scenttype_id> &tracked_scents = type->scents_tracked;
    const std::set<scenttype_id> &ignored_scents = type->scents_ignored;

    std::vector<tripoint_bub_ms> sdirection;
    std::vector<tripoint_bub_ms> smoves;

    int bestsmell = 10;        // Squares with smell 0 are not eligible targets.
    int smell_threshold = 200; // Squares at or above this level are ineligible.
    if( has_flag( mon_flag_KEENNOSE ) ) {
        bestsmell = 1;
        smell_threshold = 400;
    }

    Character &player_character = get_player_character();
    const bool fleeing = is_fleeing( player_character );
    int scent_here = scents.get_unsafe( pos_bub() );
    if( fleeing ) {
        bestsmell = scent_here;
    }

    tripoint_bub_ms next( -1, -1, posz() );
    // Scent is too weak, can't follow it.
    if( scent_here == 0 ) {
        return next;
    }
    // Check for the scent type being compatible.
    const scenttype_id &type_scent = scents.get_type();
    bool right_scent = false;
    // is the monster tracking this scent
    if( !tracked_scents.empty() ) {
        right_scent = tracked_scents.find( type_scent ) != tracked_scents.end();
    }
    // is this scent recognised by the monster species
    if( !type_scent.is_empty() ) {
        const std::set<species_id> &receptive_species =
            type_scent->receptive_species;
        const std::set<species_id> &monster_species = type->species;
        std::vector<species_id> v_intersection;
        std::set_intersection( receptive_species.begin(), receptive_species.end(),
                               monster_species.begin(), monster_species.end(),
                               std::back_inserter( v_intersection ) );
        if( !v_intersection.empty() ) {
            right_scent = true;
        }
    }
    // is the monster actually ignoring this scent
    if( !ignored_scents.empty() &&
        ( ignored_scents.find( type_scent ) != ignored_scents.end() ) ) {
        right_scent = false;
    }
    if( !right_scent ) {
        return {-1, -1, INT_MIN};
    }

    const bool can_bash = !bash_skill().empty();
    if( !fleeing && scent_here > smell_threshold ) {
        // Smell too strong to track, wander around
        sdirection.push_back( pos_bub() );
    } else {
        // Get direction of scent
        for( const tripoint_bub_ms &dest :
             here.points_in_radius( pos_bub(), 1, SCENT_MAP_Z_REACH ) ) {
            int smell = scents.get( dest );

            if( ( !fleeing && smell < bestsmell ) || ( fleeing && smell > bestsmell ) ) {
                continue;
            }
            if( ( !fleeing && smell > bestsmell ) || ( fleeing && smell < bestsmell ) ) {
                sdirection.clear();
                sdirection.push_back( dest );
                bestsmell = smell;
            } else if( ( !fleeing && smell == bestsmell ) ||
                       ( fleeing && smell == bestsmell ) ) {
                sdirection.push_back( dest );
            }
        }
    }

    for( const tripoint_bub_ms &direction : sdirection ) {
        // Add some randomness to make creatures zigzag towards the source
        for( const tripoint_bub_ms &dest : here.points_in_radius( direction, 1 ) ) {
            if( here.valid_move( pos_bub(), dest, can_bash, true ) &&
                ( can_move_to( dest ) || ( dest == player_character.pos_bub() ) ||
                  ( can_bash && here.bash_rating( bash_estimate(), dest ) > 0 ) ) ) {
                smoves.push_back( dest );
            }
        }
    }

    return random_entry( smoves, next );
}

int monster::calc_movecost( const map &here, const tripoint_bub_ms &from,
                            const tripoint_bub_ms &to, const bool force ) const
{

    // I'm sure you can optimize this
    auto get_filtered_fieldcost = [&]( const field & field ) {
        int cost = 0;
        // filter fields whether they are ignored
        for( const std::pair<const int_id<field_type>, field_entry> &pair : field ) {
            if( !is_immune_field( pair.first ) ) {
                const int mc = pair.second.get_intensity_level().move_cost;
                if( mc >= 0 ) {
                    cost += mc;
                } else {
                    debugmsg( "%s cannot pass through field %s. monster::calc_movecost "
                              "expects to be called with valid destination.",
                              get_name(), pair.first->get_name() );
                    return -1;
                }
            }
        }
        return cost;
    };

    add_msg_debug(
        debugmode::DF_MONMOVE, "moveskills: swim: %i, dig: %i, climb: %i",
        type->move_skills.swim.value_or( -1 ), type->move_skills.dig.value_or( -1 ),
        type->move_skills.climb.value_or( -1 ) );
    const vehicle *ignored_vehicle = nullptr;

    std::map<tripoint_bub_ms, int> tilecosts = {{from, 0}, {to, 0}};

    // modifiers that get applied to both locations
    for( auto &[where, cost] : tilecosts ) {

        add_msg_debug( debugmode::DF_MONMOVE, "%s calculating: (%i, %i, %i)", name(),
                       where.x(), where.y(), where.z() );

        // flying creatures ignore all terrain/furniture. Birds that swim prefer to
        // swim if possible.
        if( flies() && !( swims() && here.has_flag_ter_or_furn(
                              ter_furn_flag::TFLAG_SWIMMABLE, where ) ) ) {
            cost += 2;
            continue;
        }

        // my implementation of map::movecost
        // TODO: maybe move to map to make same submap optimizations as
        // map::movecost?
        const furn_t &furniture = here.furn( where ).obj();
        const ter_t &terrain = here.ter( where ).obj();
        const field &field = here.field_at( where );
        const optional_vpart_position vp = here.veh_at( where );
        vehicle *const veh =
            ( !vp || &vp->vehicle() == ignored_vehicle ) ? nullptr : &vp->vehicle();
        const int part = veh ? vp->part_index() : -1;
        const int swimmod = get_swim_mod();

        // vehicle. Aquatic monsters swim under boats, ignoring its movecost.
        if( veh != nullptr && !has_flag( json_flag_AQUATIC ) ) {
            // TODO: maybe make monsters with climbing be faster in vehicles?
            const vpart_position vp( const_cast<vehicle &>( *veh ), part );
            int veh_movecost = vp.get_movecost();
            int fieldcost = get_filtered_fieldcost( field );
            if( ( veh_movecost <= 0 || fieldcost < 0 ) && where == from ) {
                debugmsg( "%s cannot move to %s. monster::calc_movecost expects to be "
                          "called with valid destination.",
                          get_name(),
                          veh_movecost ? veh->disp_name()
                          : field.displayed_field_type().id().str() );
                return 0;
            } else {
                cost += veh_movecost + fieldcost;
                // vehicle movement ignores the rest
                continue;
            }
        }

        // terrain
        if( terrain.movecost < 0 && where == to ) {
            debugmsg( "%s cannot enter unwalkable terrain %s. monster::calc_movecost "
                      "expects to be called with valid destination.",
                      get_name(), terrain.name() );
            return 0;
        } else if( is_aquatic_danger( where ) && where == to ) {
            debugmsg( "%s cannot swim or move in %s. monster::calc_movecost expects "
                      "to be called with valid destination.",
                      get_name(), veh ? veh->disp_name() : terrain.name() );
            return 0;

        } else if( terrain.has_flag( ter_furn_flag::TFLAG_SWIMMABLE ) ||
                   terrain.has_flag( ter_furn_flag::TFLAG_SWIM_UNDER ) ) {
            if( swims() ) {
                // swimmers dont care about terraincost/other effects.
                // fish move as quickly as possible with a swimmod of 0.
                cost += swimmod;
                continue;

                // walk on the bottom of the water. Monsters that cannot walk here
                // should have been filtered out by is_aquatic_danger()
            } else {
                cost += terrain.movecost;
            }
        } else if( has_flag( mon_flag_AQUATIC ) && !force && where == to ) {
            debugmsg(
                "Aquatic %s cannot enter non-swimmable %s. monster::calc_movecost "
                "expects to be called with valid destination.",
                get_name(), veh ? veh->disp_name() : terrain.name() );
            return 0;

            // furniture can also have DIGGABLE (most prominently plants),
            // but I dont think you should be able to dig through it if the terrain
            // isn't.
        } else if( digging() && terrain.has_flag( ter_furn_flag::TFLAG_DIGGABLE ) ) {
            cost += get_dig_mod();

            // digging monsters ignore furniture/fieldeffects/vehicles
            continue;

        } else if( terrain.has_flag( ter_furn_flag::TFLAG_CLIMBABLE ) ||
                   ( from.z() != to.z() &&
                     terrain.has_flag( ter_furn_flag::TFLAG_DIFFICULT_Z ) ) ) {
            if( climbs() ) {
                cost += terrain.movecost * get_climb_mod();
            } else if( force || where == from ) {
                cost += terrain.movecost;
                continue;
            } else {
                debugmsg( "%s cannot climb over %s. monster::calc_movecost expects to "
                          "be called with valid destination.",
                          get_name(), terrain.name() );
                return 0;
            }
        } else {
            cost += terrain.movecost;
        }

        // furniture
        if( furniture.id ) {
            if( furniture.movecost <= 0 ) {
                add_msg_debug(
                    debugmode::DF_MONMOVE,
                    "%s cannot move over furn at: (%i, %i, %i): %s, movemod:%i", name(),
                    where.x(), where.y(), where.z(), furniture.name(),
                    furniture.movecost );
            } else if( furniture.has_flag( ter_furn_flag::TFLAG_CLIMBABLE ) ||
                       ( from.z() != to.z() &&
                         terrain.has_flag( ter_furn_flag::TFLAG_DIFFICULT_Z ) ) ) {
                if( climbs() || force ) {
                    cost += furniture.movecost * get_climb_mod();
                } else {
                    // A nonclimber may already occupy this furniture (for example,
                    // after a leap).  Charge its ordinary cost at either endpoint;
                    // move_to validates the destination before calculating cost.
                    cost += furniture.movecost;
                }

            } else if( furniture.has_flag( "BRIDGE" ) ) {
                // if its a bridge, we dont care about the terrain-cost, so override
                cost = furniture.movecost + 2;
            } else {
                cost += furniture.movecost;
            }
        }

        // fields
        int fieldcost = get_filtered_fieldcost( field );
        if( fieldcost < 0 && !force ) {
            return 0;
        }
        cost += fieldcost;

        // snow
        int snowcost = 0;
        if( where == to && here.is_outside( pos_bub() ) &&
            !here.is_roofed( pos_bub() ) &&
            !terrain.has_flag( ter_furn_flag::TFLAG_SWIMMABLE ) &&
            !terrain.has_flag( ter_furn_flag::TFLAG_SWIM_UNDER ) ) {
            const double snow_mm = get_weather().get_snow_depth_mm( pos_abs_omt() );
            if( snow_mm >= 100 && !has_flag( json_flag_FLIES ) &&
                !has_flag( json_flag_SNOWWALKING ) ) {
                snowcost = snow_mm >= 500 ? 4 : ( snow_mm >= 250 ? 2 : 1 );
            }
        }

        cost += snowcost;
    }

    int movecost = std::max( tilecosts[from] + tilecosts[to], 1 ) * 25;

    add_msg_debug( debugmode::DF_MONMOVE, "%s t1:%i  t2:%i movecost: %i", name(),
                   tilecosts[from], tilecosts[to], movecost );
    return movecost;
}

/*
 * Return points of an area extending 1 tile to either side and
 * (maxdepth) tiles behind basher.
 */
static std::vector<tripoint_bub_ms>
get_bashing_zone( const tripoint_bub_ms &bashee, const tripoint_bub_ms &basher,
                  int maxdepth )
{
    std::vector<tripoint_bub_ms> direction;
    direction.reserve( 2 );
    direction.push_back( bashee );
    direction.push_back( basher );
    // Draw a line from the target through the attacker.
    std::vector<tripoint_bub_ms> path = continue_line( direction, maxdepth );
    // Remove the target.
    path.insert( path.begin(), basher );
    std::vector<tripoint_bub_ms> zone;
    // Go ahead and reserve enough room for all the points since
    // we know how many it will be.
    zone.reserve( 3 * maxdepth );
    tripoint_bub_ms previous = bashee;
    for( const tripoint_bub_ms &p : path ) {
        std::vector<point_bub_ms> swath =
            squares_in_direction( previous.xy(), p.xy() );
        for( const point_bub_ms &q : swath ) {
            zone.emplace_back( q, bashee.z() );
        }

        previous = p;
    }
    return zone;
}

bool monster::bash_at( const tripoint_bub_ms &p )
{
    map &here = get_map();

    if( p.z() != posz() ) {
        // TODO: Remove this
        return false;
    }

    // Hallucinations can't bash stuff.
    if( is_hallucination() ) {
        return false;
    }

    // Don't bash if a friendly monster is standing there
    monster *target = get_creature_tracker().creature_at<monster>( p );
    if( target != nullptr && attitude_to( *target ) == Attitude::FRIENDLY ) {
        return false;
    }

    // Note: Cramped space preventing movement is currently 'turned off', so the
    // chance for them bashing is purposefully low This variable remains for
    // maintenance purposes and the 1-in-1000 chance to prevent clang from
    // complaining.
    const bool cramped = will_be_cramped_in_vehicle_tile( here, here.get_abs( p ) );
    bool try_bash = !can_move_to( p ) || one_in( 3 ) || ( cramped && one_in( 1000 ) );
    if( !try_bash ) {
        return false;
    }

    if( bash_skill().empty() ) {
        return false;
    }

    if( !( here.is_bashable_furn( p ) || here.veh_at( p ).obstacle_at_part() ) ) {
        // if the only thing here is road or flat, rarely bash it
        bool flat_ground = here.has_flag( ter_furn_flag::TFLAG_ROAD, p ) ||
                           here.has_flag( ter_furn_flag::TFLAG_FLAT, p );
        if( !here.is_bashable_ter( p ) || ( flat_ground && !one_in( 50 ) ) ) {
            return false;
        }
    }

    std::map<damage_type_id, int> bashskill = group_bash_skill( p );
    here.bash( p, bashskill );
    mod_moves( -get_speed() );
    return true;
}

std::map<damage_type_id, int> monster::bash_estimate() const
{
    std::map<damage_type_id, int> estimate = bash_skill();
    if( has_flag( mon_flag_GROUP_BASH ) ) {
        // Right now just give them a boost so they try to bash a lot of stuff.
        // TODO: base it on number of nearby friendlies.
        for( std::pair<const damage_type_id, int> &pr : estimate ) {
            pr.second *= 2;
        }
    }
    return estimate;
}

std::map<damage_type_id, int> monster::bash_skill() const
{
    return type->bash_skill;
}

static void add_map( std::map<damage_type_id, int> &to,
                     const std::map<damage_type_id, int> &from, double divisor )
{
    for( const std::pair<const damage_type_id, int> &dam : from ) {
        auto ret = to.emplace( dam.first, static_cast<int>( dam.second / divisor ) );
        // add to existing, emplace had no effect
        if( !ret.second ) {
            ret.first->second += dam.second / divisor;
        }
    }
}

std::map<damage_type_id, int>
monster::group_bash_skill( const tripoint_bub_ms &target )
{
    if( !has_flag( mon_flag_GROUP_BASH ) ) {
        return bash_skill();
    }
    std::map<damage_type_id, int> ret;

    // pileup = more bash skill, but only help bashing mob directly in front of
    // target
    const int max_helper_depth = 5;
    const std::vector<tripoint_bub_ms> bzone =
        get_bashing_zone( target, pos_bub(), max_helper_depth );

    creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &candidate : bzone ) {
        // Drawing this line backwards excludes the target and includes the
        // candidate.
        std::vector<tripoint_bub_ms> path_to_target =
            line_to( target, candidate, 0, 0 );
        bool connected = true;
        monster *mon = nullptr;
        for( const tripoint_bub_ms &in_path : path_to_target ) {
            // If any point in the line from zombie to target is not a cooperating
            // zombie, it can't contribute.
            mon = creatures.creature_at<monster>( in_path );
            if( !mon ) {
                connected = false;
                break;
            }
            monster &helpermon = *mon;
            if( !helpermon.has_flag( mon_flag_GROUP_BASH ) ||
                helpermon.is_hallucination() ) {
                connected = false;
                break;
            }
        }
        if( !connected || !mon ) {
            continue;
        }
        // If we made it here, the last monster checked was the candidate.
        monster &helpermon = *mon;
        // Contribution falls off rapidly with distance from target.
        add_map( ret, helpermon.bash_skill(), rl_dist( candidate, target ) );
    }

    return ret;
}

bool monster::attack_at( const tripoint_bub_ms &p )
{
    const map &here = get_map();

    // Aquatic monsters that are underwater should not be able to attack
    // through the surface above them, except they may attack other monsters
    // that are also underwater (fish fighting under the ice).
    if( is_underwater() &&
        here.has_flag( ter_furn_flag::TFLAG_SWIM_UNDER, pos_bub() ) ) {
        creature_tracker &creatures = get_creature_tracker();
        monster *target_mon = creatures.creature_at<monster>( p );
        if( !( target_mon != nullptr && target_mon->is_underwater() ) ) {
            return false;
        }
    }

    if( has_flag( mon_flag_PACIFIST ) || has_flag( json_flag_CANNOT_ATTACK ) ) {
        return false;
    }

    Character &player_character = get_player_character();
    const bool sees_player = sees( here, player_character );
    // Targeting player location
    if( p == player_character.pos_bub() &&
        ( p.z() == pos_bub().z() || here.on_matching_stairs( pos_bub(), p ) ) ) {
        if( sees_player ) {
            if( type->id == mon_writhing_stalker && is_adjacent( &player_character, true ) ) {
                writhing_stalker::record_attack_attempt( *this );
            }
            return melee_attack( player_character );
        } else {
            // Creature stumbles into a player it cannot see, briefly becoming aware
            // of their location
            return stumble_invis( player_character );
        }
    }

    creature_tracker &creatures = get_creature_tracker();
    if( monster *mon_ = creatures.creature_at<monster>( p, is_hallucination() ) ) {
        monster &mon = *mon_;

        // Don't attack yourself.
        if( &mon == this ) {
            return false;
        }

        // With no melee dice, we can't attack, but we had to process until here
        // because hallucinations require no melee dice to destroy.
        if( type->melee_dice <= 0 ) {
            return false;
        }

        Creature::Attitude attitude = attitude_to( mon );
        // mon_flag_ATTACKMON == hulk behavior, whack everything in your way
        if( attitude == Attitude::HOSTILE || has_flag( mon_flag_ATTACKMON ) ) {
            // Occupancy can select an unseen creature as the next movement step.
            // Keep that collision on the ordinary movement fallback; it is not
            // sight, damage, or the avatar's last-known-position memory.
            if( !mon.is_hallucination() && !sees( here, mon ) ) {
                return false;
            }
            if( type->id == mon_writhing_stalker && is_adjacent( &mon, true ) &&
                sees( here, mon ) ) {
                writhing_stalker::record_attack_attempt( *this );
            }
            const bool attacked = melee_attack( mon );
            if( attacked && get_player_view().sees( here, p ) ) {
                g->draw_hit_mon( p, mon, mon.is_dead() );
            }
            return attacked;
        }

        return false;
    }

    npc *const guy = creatures.creature_at<npc>( p, is_hallucination() );
    if( guy && type->melee_dice > 0 ) {
        // For now we're always attacking NPCs that are getting into our
        // way. This is consistent with how it worked previously, but
        // later on not hitting allied NPCs would be cool.
        guy->on_attacked( *this ); // allow NPC hallucination to be one shot by monsters
        if( type->id == mon_writhing_stalker && is_adjacent( guy, true ) && sees( here, *guy ) ) {
            writhing_stalker::record_attack_attempt( *this );
        }
        return melee_attack( *guy );
    }

    // Attack last known position despite empty
    if( has_effect( effect_stumbled_into_invisible ) &&
        here.has_field_at( p, field_fd_last_known ) && !sees_player &&
        attitude_to( player_character ) == Attitude::HOSTILE ) {
        return attack_air( tripoint_bub_ms( p ) );
    }

    // Nothing to attack.
    return false;
}

static tripoint_bub_ms find_closest_stair( const tripoint_bub_ms &near_this,
        const ter_furn_flag stair_type )
{
    const map &here = get_map();
    std::optional<tripoint_bub_ms> candidate = find_point_closest_first(
    near_this, 0, 10, [&here, stair_type]( const tripoint_bub_ms & candidate ) {
        return here.has_flag( stair_type, candidate );
    } );

    if( candidate != std::nullopt ) {
        return *candidate;
    }
    // we didn't find it
    return near_this;
}

bool monster::move_to( const tripoint_bub_ms &p, bool force,
                       bool step_on_critter, const float stagger_adjustment )
{
    if( is_caol_predator() && !overmap_buffer.predator_activity_for( *this,
            predator_activation::representation::local, pos_abs() ) ) {
        return false;
    }
    map &here = get_map();
    const tripoint_bub_ms pos = pos_bub( here );

    const bool on_ground = !digging() && !flies();

    const bool z_move = p.z() != pos.z();
    const bool going_up = p.z() > pos.z();

    tripoint_bub_ms destination( p );

    // This is stair teleportation hackery.
    // TODO: Remove this in favor of stair alignment
    if( going_up ) {
        if( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, pos ) ) {
            destination = find_closest_stair( tripoint_bub_ms( p ),
                                              ter_furn_flag::TFLAG_GOES_DOWN );
        }
    } else if( z_move ) {
        if( here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, pos ) ) {
            destination =
                find_closest_stair( tripoint_bub_ms( p ), ter_furn_flag::TFLAG_GOES_UP );
        }
    }

    // Allows climbing monsters to move on terrain with movecost <= 0
    Creature *critter =
        get_creature_tracker().creature_at( destination, is_hallucination() );
    const std::vector<field_type_id> impassable_field_ids =
        here.get_impassable_field_type_ids_at( destination );

    // Check for permanent blockers. Includes terrain, impassable fieldeffects,
    // traps and other.
    if( !force && !can_move_to( destination ) ) {
        return false;
    }

    // A forced stumble checks its requested tile before calling move_to, but
    // stair redirection can select a different, occupied landing tile.
    if( critter != nullptr && !step_on_critter &&
        ( !force || ( z_move && destination != p ) ) ) {
        return false;
    }

    // This adjustment is to make it so that monster movement speed relative to
    // the player is consistent even if the monster stumbles, and the same
    // regardless of the distance measurement mode. Note: Keep this as float here
    // or else it will cancel valid moves
    const float raw_cost =
        static_cast<float>( calc_movecost( here, pos, destination, force ) );
    float cost = raw_cost * stagger_adjustment;
    // Stagger discounting should only scale the 100-move base step, not terrain/obstacle
    // penalties, while diagonal scaling (> 1.0f) still applies to the full cost.
    if( stagger_adjustment < 1.0f && raw_cost > 100.0f ) {
        cost = stagger_adjustment * 100.0f + ( raw_cost - 100.0f );
    }
    if( cost > 0.0f ) {
        mod_moves( -static_cast<int>( std::ceil( cost ) ) );
    } else {
        return false;
    }

    // Check for moving into/out of water
    //  Use map-based check for current location because `underwater` member
    //  always out-of-sync for monsters; was_water only affects messaging, not
    //  logic. This will remove tons of unnecessary msg.
    bool was_water = is_likely_underwater( here );
    bool will_be_water =
        on_ground &&
        (
            // AQUATIC monsters always "swim under" the vehicles, while other
            // swimming monsters are forced to surface
            has_flag( mon_flag_AQUATIC ) ||
            ( can_submerge() && !here.veh_at( destination ) ) ||
            // If the destination terrain has SWIM_UNDER, swimmers should remain
            // submerged there.
            ( swims() &&
              here.has_flag( ter_furn_flag::TFLAG_SWIM_UNDER, destination ) ) ) &&
        ( here.is_divable( destination ) ||
          here.has_flag( ter_furn_flag::TFLAG_SWIM_UNDER, destination ) ||
          // AQUATIC creatures stay submerged in any swimmable terrain (including
          // shallow water)
          ( has_flag( mon_flag_AQUATIC ) &&
            here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, destination ) ) );

    if( get_option<bool>( "LOG_MONSTER_MOVEMENT" ) ) {
        // Birds and other flying creatures flying over the deep water terrain
        if( was_water && flies() ) {
            if( one_in( 4 ) ) {
                add_msg_if_player_sees( *this, m_warning,
                                        _( "A %1$s flies over the %2$s!" ), name(),
                                        here.tername( pos ) );
            }
        } else if( was_water && !will_be_water ) {
            // Use more dramatic messages for swimming monsters
            add_msg_if_player_sees(
                *this, m_warning,
                //~ Message when a monster emerges from water
                //~ %1$s: monster name, %2$s: leaps/emerges, %3$s: terrain name
                pgettext( "monster movement", "A %1$s %2$s from the %3$s!" ), name(),
                swims() || has_flag( mon_flag_AQUATIC ) ? _( "leaps" ) : _( "emerges" ),
                here.tername( pos ) );
            is_swimming = false;
        } else if( !was_water && will_be_water ) {
            add_msg_if_player_sees(
                *this, m_warning,
                pgettext( "monster movement",
                          //~ Message when a monster enters water
                          //~ %1$s: monster name, %2$s: dives/sinks, %3$s: terrain name
                          "A %1$s %2$s into the %3$s!" ),
                name(),
                swims() || has_flag( mon_flag_AQUATIC ) ? _( "dives" ) : _( "sinks" ),
                here.tername( destination ) );
            is_swimming = true;
        }
    }

    optional_vpart_position vp_orig = here.veh_at( pos_abs() );
    if( vp_orig ) {
        vp_orig->vehicle().invalidate_mass();
    }

    physical_move_to_step = !force;
    setpos( here, destination );
    physical_move_to_step = false;
    footsteps( destination );
    underwater = will_be_water;
    optional_vpart_position vp_dest = here.veh_at( destination );
    if( vp_dest ) {
        vp_dest->vehicle().invalidate_mass();
        if( will_be_cramped_in_vehicle_tile( here, here.get_abs( p ) ) ) {
            add_effect( effect_cramped_space, 2_turns, true );
        }
    }
    if( is_hallucination() ) {
        // Hallucinations don't do any of the stuff after this point
        return true;
    }

    if( here.has_flag( ter_furn_flag::TFLAG_UNSTABLE, destination ) && on_ground &&
        !here.has_vehicle_floor( destination ) ) {
        add_effect( effect_bouldering, 1_turns, true );
    } else if( has_effect( effect_bouldering ) ) {
        remove_effect( effect_bouldering );
    }

    if( here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_NO_SIGHT, destination ) &&
        on_ground ) {
        add_effect( effect_no_sight, 1_turns, true );
    } else if( has_effect( effect_no_sight ) ) {
        remove_effect( effect_no_sight );
    }

    if( !here.has_vehicle_floor( destination ) ) {
        if( type->size != creature_size::tiny && on_ground ) {
            const int sharp_damage = rng( 1, 10 );
            const int rough_damage = rng( 1, 2 );
            if( here.has_flag( ter_furn_flag::TFLAG_SHARP, pos ) && !one_in( 4 ) &&
                get_armor_type( damage_cut, bodypart_id( "torso" ) ) < sharp_damage &&
                get_hp() > sharp_damage ) {
                here.bash( pos, sharp_damage ); // Moving through a sharp terrain also
                // smashes the terrain, weakly.
                apply_damage( nullptr, bodypart_id( "torso" ), sharp_damage );
            }
            if( here.has_flag( ter_furn_flag::TFLAG_ROUGH, pos ) && one_in( 6 ) &&
                get_armor_type( damage_cut, bodypart_id( "torso" ) ) < rough_damage &&
                get_hp() > rough_damage ) {
                apply_damage( nullptr, bodypart_id( "torso" ), rough_damage );
            }
        }
        here.creature_on_trap( *this );
        if( is_dead() ) {
            return true;
        }
    }
    if( !will_be_water && ( digs() || can_dig() ) ) {
        underwater = here.has_flag( ter_furn_flag::TFLAG_DIGGABLE, pos );
    }

    // Digging creatures leave a trail of churned earth
    // They always leave some on their tile, and larger creatures emit some around
    // themselves as well
    if( digging() && here.has_flag( ter_furn_flag::TFLAG_DIGGABLE, pos ) ) {
        int factor = 0;
        switch( type->size ) {
            case creature_size::medium:
                factor = 4;
                break;
            case creature_size::large:
                factor = 3;
                break;
            case creature_size::huge:
                factor = 2;
                break;
            case creature_size::num_sizes:
                debugmsg( "ERROR: Invalid Creature size class." );
                break;
            default:
                factor = 4;
                break;
        }
        here.add_field( pos, fd_churned_earth, 2 );
        for( const tripoint_bub_ms &dest : here.points_in_radius( pos, 1, 0 ) ) {
            if( here.has_flag( ter_furn_flag::TFLAG_DIGGABLE, dest ) &&
                one_in( factor ) ) {
                here.add_field( dest, fd_churned_earth, 2 );
            }
        }
    }

    // Acid trail monsters leave... a trail of acid
    if( has_flag( mon_flag_ACIDTRAIL ) ) {
        here.add_field( pos, fd_acid, 3 );
    }

    // Not all acid trail monsters leave as much acid. Every time this monster
    // takes a step, there is a 1/5 chance it will drop a puddle.
    if( has_flag( mon_flag_SHORTACIDTRAIL ) ) {
        if( one_in( 5 ) ) {
            here.add_field( pos, fd_acid, 3 );
        }
    }

    if( has_flag( mon_flag_SLUDGETRAIL ) ) {
        for( const tripoint_bub_ms &sludge_p : here.points_in_radius( pos, 1 ) ) {
            const int fstr = 3 - ( std::abs( sludge_p.x() - pos.x() ) +
                                   std::abs( sludge_p.y() - pos.y() ) );
            if( fstr >= 2 ) {
                here.add_field( sludge_p, fd_sludge, fstr );
            }
        }
    }

    if( has_flag( mon_flag_SMALLSLUDGETRAIL ) ) {
        if( one_in( 2 ) ) {
            here.add_field( pos, fd_sludge, 1 );
        }
    }

    // Don't leave any kind of liquids on water tiles
    if( !here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, destination ) ) {
        if( has_flag( mon_flag_DRIPS_NAPALM ) ) {
            if( one_in( 10 ) ) {
                // if it has more napalm, drop some and reduce ammo in tank
                if( ammo[itype_pressurized_tank] > 0 ) {
                    here.add_item_or_charges( pos, item( itype_napalm, calendar::turn, 50 ) );
                    ammo[itype_pressurized_tank] -= 50;
                } else {
                    // TODO: remove mon_flag_DRIPS_NAPALM flag since no more napalm in
                    // tank Not possible for now since flag check is done on type, not
                    // individual monster
                }
            }
        }
        if( has_flag( mon_flag_DRIPS_GASOLINE ) ) {
            if( one_in( 5 ) ) {
                // TODO: use same idea that limits napalm dripping
                here.add_item_or_charges( pos, item( itype_gasoline ) );
            }
        }
    }
    return true;
}

bool monster::push_to( const tripoint_bub_ms &p, const int boost,
                       const size_t depth )
{
    map &here = get_map();

    if( is_hallucination() ) {
        // Don't let hallucinations push, not even other hallucinations
        return false;
    }

    if( !has_flag( mon_flag_PUSH_MON ) || depth > 2 || has_effect( effect_pushed ) ||
        has_flag( json_flag_CANNOT_ATTACK ) ) {
        return false;
    }

    creature_tracker &creatures = get_creature_tracker();
    // TODO: Generalize this to Creature
    monster *const critter = creatures.creature_at<monster>( p );
    if( critter == nullptr || critter == this || p == pos_bub() ||
        critter->movement_impaired() ) {
        return false;
    }

    if( !can_move_to( p ) ) {
        return false;
    }

    if( critter->is_hallucination() ) {
        // Kill the hallu, but return false so that the regular move_to is uses
        // instead
        critter->die( &here, nullptr );
        return false;
    }

    // Stability roll of the pushed critter
    const int defend = critter->stability_roll();
    // Stability roll of the pushing zed
    const int attack = stability_roll() + boost;
    if( defend > attack ) {
        return false;
    }

    const int movecost_from = 50 * here.move_cost( p );
    const int movecost_attacker =
        std::max( movecost_from, 200 - 10 * ( attack - defend ) );
    const tripoint_rel_ms dir = p - pos_bub();

    // Mark self as pushed to simplify recursive pushing
    add_effect( effect_pushed, 1_turns );

    for( size_t i = 0; i < 6; i++ ) {
        const point_rel_ms d( rng( -1, 1 ), rng( -1, 1 ) );
        if( d.x() == 0 && d.y() == 0 ) {
            continue;
        }

        // Pushing forward is easier than pushing aside
        const int direction_penalty =
            std::abs( d.x() - dir.x() ) + std::abs( d.y() - dir.y() );
        if( direction_penalty > 2 ) {
            continue;
        }

        tripoint_bub_ms dest( p + d );
        const int dest_movecost_from = 50 * here.move_cost( dest );

        // Pushing into cars/windows etc. is harder
        const int movecost_penalty = here.move_cost( dest ) - 2;
        if( movecost_penalty <= -2 ) {
            // Can't push into unpassable terrain
            continue;
        }

        int roll = attack - ( defend + direction_penalty + movecost_penalty );
        if( roll < 0 ) {
            continue;
        }

        Creature *critter_recur = creatures.creature_at( dest );
        if( !( critter_recur == nullptr || critter_recur->is_hallucination() ) ) {
            // Try to push recursively
            monster *mon_recur = dynamic_cast<monster *>( critter_recur );
            if( mon_recur == nullptr ) {
                continue;
            }

            if( critter->push_to( dest, roll, depth + 1 ) ) {
                // The tile isn't necessarily free, need to check
                if( !creatures.creature_at( p ) ) {
                    move_to( p );
                }

                mod_moves( -movecost_attacker );

                // Don't knock down a creature that successfully
                // pushed another creature, just reduce moves
                critter->mod_moves( -dest_movecost_from );
                return true;
            } else {
                return false;
            }
        }

        critter_recur = creatures.creature_at( dest );
        if( critter_recur != nullptr ) {
            if( critter_recur->is_hallucination() ) {
                critter_recur->die( &here, nullptr );
            }
        } else if( !critter->has_flag( mon_flag_IMMOBILE ) ) {
            critter->setpos( here, dest );
            move_to( p );
            mod_moves( -movecost_attacker );
            critter->add_effect( effect_downed,
                                 time_duration::from_turns( movecost_from / 100 + 1 ) );
        }
        return true;
    }

    // Try to trample over a much weaker zed (or one with worse rolls)
    // Don't allow trampling with boost
    if( boost > 0 || attack < 2 * defend ) {
        return false;
    }

    if( !g->swap_critters( *critter, *this ) ) {
        return false;
    }
    critter->add_effect( effect_stunned, rng( 0_turns, 2_turns ) );
    Character &player_character = get_player_character();
    // Only print the message when near player or it can get spammy
    if( rl_dist( player_character.pos_bub(), pos_bub() ) < 4 ) {
        add_msg_if_player_sees( *critter, m_warning, _( "The %1$s tramples %2$s." ),
                                name(), critter->disp_name() );
    }

    mod_moves( -movecost_attacker );
    if( movecost_from > 100 ) {
        critter->add_effect( effect_downed,
                             time_duration::from_turns( movecost_from / 100 + 1 ) );
    } else {
        critter->mod_moves( -movecost_from );
    }

    return true;
}

/**
 * Wander in a random direction, without stepping into water (if not a swimmer)
 * or into dangerious tiles (if has AVOID_DANGER flag)
 */
void monster::stumble_voluntary()
{
    add_msg_debug( debugmode::DF_MONMOVE, "%s starting monmove::stumble", name() );
    stumble_base( true );
}

/**
 * Forced stumble in a random direction
 */
void monster::stumble_involuntary()
{
    add_msg_debug( debugmode::DF_MONMOVE,
                   "%s starting monmove::stumble_involuntary", name() );
    stumble_base( false );
}

/**
 * Stumble in a random direction
 */
void monster::stumble_base( const bool is_voluntary )
{
    // Only move every 10 turns.
    if( !one_in( 10 ) ) {
        return;
    }

    map &here = get_map();
    std::vector<tripoint_bub_ms> valid_stumbles;
    valid_stumbles.reserve( 11 );
    const bool avoid_water =
        has_flag( mon_flag_NO_BREATHE ) && !swims() && !has_flag( mon_flag_AQUATIC );
    for( const tripoint_bub_ms &dest : here.points_in_radius( pos_bub(), 1 ) ) {
        if( dest != pos_bub() ) {
            if( here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, dest ) ) {
                valid_stumbles.emplace_back( dest + tripoint::below );
            } else if( here.has_flag( ter_furn_flag::TFLAG_RAMP_UP, dest ) ) {
                valid_stumbles.emplace_back( dest + tripoint::above );
            } else {
                valid_stumbles.push_back( dest );
            }
        }
    }

    // The same-z radius scan above cannot produce straight-up or straight-down
    // candidates; add them here, gated by stair / climb / swim / fly rules.
    if( is_voluntary ) {
        // Supported fliers can take off, aloft fliers prefer to settle and
        // don't get a stumble path upward.
        const bool flier_supported = flies() && here.has_floor_or_water( pos_bub() );
        const bool flier_aloft = flies() && !here.has_floor_or_water( pos_bub() );
        const tripoint_bub_ms below( pos_bub() + tripoint::below );
        if( here.valid_move( pos_bub(), below, false, true ) ) {
            valid_stumbles.push_back( below );
            if( flier_aloft ) {
                valid_stumbles.push_back( below );
            }
        }
        const tripoint_bub_ms above( pos_bub() + tripoint::above );
        const bool stair_up =
            here.has_flag( ter_furn_flag::TFLAG_GOES_UP, pos_bub() ) &&
            !here.has_flag( ter_furn_flag::TFLAG_DIFFICULT_Z, pos_bub() );
        const bool ladder_up =
            here.has_flag( ter_furn_flag::TFLAG_DIFFICULT_Z, pos_bub() ) &&
            can_climb() && here.has_floor_or_support( above );
        const bool swim_up =
            swims() && here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, pos_bub() ) &&
            here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, above );
        if( ( flier_supported || stair_up || ladder_up || swim_up ) &&
            here.valid_move( pos_bub(), above, false, flies() ) ) {
            valid_stumbles.push_back( above );
        }
    }

    creature_tracker &creatures = get_creature_tracker();
    while( !valid_stumbles.empty() && !is_dead() ) {
        const tripoint_bub_ms dest = random_entry_removed( valid_stumbles );

        // Stop zombies and other non-breathing monsters wandering INTO water
        // (Unless they can swim/are aquatic)
        // But let them wander OUT of water if they are there.
        const bool avoiding_stepping_into_water =
            avoid_water && here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, dest ) &&
            !here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, pos_bub() );

        // If the stumble is voluntary (just moving around), don't step into water
        // or known danger tiles If monster is made to stumble, they might walk into
        // them even if they wouldn't normally
        const bool safe_for_voluntary_step =
            !is_voluntary ||
            ( !avoiding_stepping_into_water && know_danger_at( &here, dest ) );

        if( can_move_to( dest ) && safe_for_voluntary_step &&
            ( creatures.creature_at( dest, is_hallucination() ) == nullptr ) ) {
            if( move_to( dest, true, false ) ) {
                break;
            }
        }
    }
}

void monster::knock_back_to( const tripoint_bub_ms &to )
{
    map &here = get_map();

    if( to == pos_bub( here ) ) {
        return; // No effect
    }

    if( hallucination_die( &here, nullptr ) ) {
        return;
    }

    bool u_see = get_player_view().sees( here, to );

    creature_tracker &creatures = get_creature_tracker();
    // First, see if we hit another monster
    if( monster *const z = creatures.creature_at<monster>( to ) ) {
        apply_damage( z, bodypart_id( "torso" ), static_cast<float>( z->type->size ) );
        add_effect( effect_stunned, 1_turns );
        if( type->size > 1 + z->type->size ) {
            z->knock_back_from( pos_bub() ); // Chain reaction!
            z->apply_damage( this, bodypart_id( "torso" ),
                             static_cast<float>( type->size ) );
            z->add_effect( effect_stunned, 1_turns );
        } else if( type->size > z->type->size ) {
            z->apply_damage( this, bodypart_id( "torso" ),
                             static_cast<float>( type->size ) );
            z->add_effect( effect_stunned, 1_turns );
        }
        z->check_dead_state( &here );

        if( u_see ) {
            add_msg( _( "The %1$s bounces off a %2$s!" ), name(), z->name() );
        }

        return;
    }

    if( npc *const p = creatures.creature_at<npc>( to ) ) {
        apply_damage( p, bodypart_id( "torso" ), 3 );
        add_effect( effect_stunned, 1_turns );
        p->deal_damage(
            this, bodypart_id( "torso" ),
            damage_instance( damage_bash, static_cast<float>( type->size ) ) );
        if( u_see ) {
            add_msg( _( "The %1$s bounces off %2$s!" ), name(), p->get_name() );
        }

        p->check_dead_state( &here );
        return;
    }

    // If we're still in the function at this point, we're actually moving a tile!
    // die_if_drowning will kill the monster if necessary, but if the deep water
    // tile is on a vehicle, we should check for swimmers out of water
    if( !die_if_drowning( to ) && has_flag( mon_flag_AQUATIC ) ) {
        die( &here, nullptr );
        if( u_see ) {
            add_msg( _( "The %s flops around and dies!" ), name() );
        }
    }

    // It's some kind of wall.
    if( here.impassable( to ) ) {
        const int dam = static_cast<int>( type->size );
        apply_damage( nullptr, bodypart_id( "torso" ), dam );
        add_effect( effect_stunned, 2_turns );
        if( u_see ) {
            add_msg( _( "The %1$s bounces off a %2$s and takes %3$d damage." ), name(),
                     here.obstacle_name( to ), dam );
        }

    } else { // It's no wall
        setpos( here, to );
    }
    check_dead_state( &here );
}

/* will_reach() is used for determining whether we'll get to stairs (and
 * potentially other locations of interest).  It is generally permissive.
 * TODO: Pathfinding;
         Make sure that non-smashing monsters won't "teleport" through windows
         Injure monsters if they're gonna be walking through pits or whatever
 */
bool monster::will_reach( const point_bub_ms &p )
{
    const map &here = get_map();
    const tripoint_bub_ms t = {p, posz()};

    monster_attitude att = attitude( &get_player_character() );
    if( att != MATT_FOLLOW && att != MATT_ATTACK && att != MATT_FRIEND ) {
        return false;
    }

    if( digs() || has_flag( mon_flag_AQUATIC ) ) {
        return false;
    }

    if( ( has_flag( mon_flag_IMMOBILE ) || has_flag( mon_flag_RIDEABLE_MECH ) ||
          has_flag( json_flag_CANNOT_MOVE ) ) &&
        ( pos_bub().xy() != p ) ) {
        return false;
    }

    const std::vector<tripoint_bub_ms> path =
        here.route( *this, pathfinding_target::point( t ) );
    if( path.empty() ) {
        return false;
    }

    if( has_flag( mon_flag_SMELLS ) && get_scent().get( pos_bub() ) > 0 &&
        get_scent().get( {p, posz()} ) > get_scent().get( pos_bub() ) ) {
        return true;
    }

    if( can_hear() && wandf > 0 &&
        rl_dist( here.get_bub( wander_pos ).xy(), p ) <= 2 &&
        rl_dist( pos_abs().xy(), wander_pos.xy() ) <= wandf ) {
        return true;
    }

    if( can_see() && sees( here, tripoint_bub_ms( p, posz() ) ) ) {
        return true;
    }

    return false;
}

int monster::turns_to_reach( const point_bub_ms &p )
{
    map &here = get_map();
    const tripoint_bub_ms t = {p, posz()};
    // HACK: This function is a(n old) temporary hack that should soon be removed
    const std::vector<tripoint_bub_ms> path =
        here.route( *this, pathfinding_target::point( t ) );
    if( path.empty() ) {
        return 999;
    }

    double turns = 0.;
    for( size_t i = 0; i < path.size(); i++ ) {
        const tripoint_bub_ms &next = path[i];
        if( here.impassable( next ) ) {
            // No bashing through, it looks stupid when you go back and find
            // the doors intact.
            return 999;
        } else if( i == 0 ) {
            turns += static_cast<double>( calc_movecost( here, pos_bub(), next ) ) /
                     get_speed();
        } else {
            turns += static_cast<double>( calc_movecost( here, path[i - 1], next ) ) /
                     get_speed();
        }
    }

    return static_cast<int>( turns + .9 ); // Halve (to get turns) and round up
}

void monster::shove_vehicle( const tripoint_bub_ms &remote_destination,
                             const tripoint_bub_ms &nearby_destination )
{
    map &here = get_map();
    if( this->has_flag( mon_flag_PUSH_VEH ) && !is_hallucination() ) {
        optional_vpart_position vp = here.veh_at( nearby_destination );
        if( vp ) {
            vehicle &veh = vp->vehicle();
            const units::mass veh_mass = veh.total_mass( here );
            int shove_moves_minimal = 0;
            int shove_veh_mass_moves_factor = 0;
            int shove_velocity = 0;
            float shove_damage_min = 0.00F;
            float shove_damage_max = 0.00F;
            switch( this->get_size() ) {
                case creature_size::tiny:
                case creature_size::small:
                    break;
                case creature_size::medium:
                    if( veh_mass < 500_kilogram ) {
                        shove_moves_minimal = 150;
                        shove_veh_mass_moves_factor = 20;
                        shove_velocity = 500;
                        shove_damage_min = 0.00F;
                        shove_damage_max = 0.01F;
                    }
                    break;
                case creature_size::large:
                    if( veh_mass < 1000_kilogram ) {
                        shove_moves_minimal = 100;
                        shove_veh_mass_moves_factor = 8;
                        shove_velocity = 1000;
                        shove_damage_min = 0.00F;
                        shove_damage_max = 0.03F;
                    }
                    break;
                case creature_size::huge:
                    if( veh_mass < 2000_kilogram ) {
                        shove_moves_minimal = 50;
                        shove_veh_mass_moves_factor = 4;
                        shove_velocity = 1500;
                        shove_damage_min = 0.00F;
                        shove_damage_max = 0.05F;
                    }
                    break;
                default:
                    break;
            }
            if( shove_velocity > 0 ) {
                add_msg_if_player_sees( this->pos_bub(), m_bad,
                                        //~ %1$s - monster name, %2$s - vehicle name
                                        _( "%1$s shoves %2$s out of their way!" ),
                                        this->disp_name(), veh.disp_name() );
                int shove_moves = shove_veh_mass_moves_factor * veh_mass / 10_kilogram;
                shove_moves = std::max( shove_moves, shove_moves_minimal );
                this->mod_moves( -shove_moves );
                const tripoint_rel_ms destination_delta( remote_destination -
                        nearby_destination );
                const tripoint_rel_ms shove_destination(
                    clamp( destination_delta.x(), -1, 1 ),
                    clamp( destination_delta.y(), -1, 1 ),
                    clamp( destination_delta.z(), -1, 1 ) );
                veh.skidding = true;
                veh.velocity = shove_velocity;
                if( shove_destination != tripoint_rel_ms::zero ) {
                    if( shove_destination.z() != 0 ) {
                        veh.vertical_velocity =
                            shove_destination.z() < 0 ? -shove_velocity : +shove_velocity;
                    }
                    here.move_vehicle( veh, shove_destination, veh.face );
                }
                veh.move = tileray( destination_delta.xy() );
                veh.smash( here, shove_damage_min, shove_damage_max, 0.10F );
            }
        }
    }
}

#undef hostile_ecology_debug_log
