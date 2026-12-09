#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <set>
#include <utility>
#include <vector>

#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "coordinates.h"
#include "creature.h"
#include "debug.h"
#include "creature_tracker.h"
#include "game.h"
#include "horde_entity.h"
#include "item.h"
#include "json.h"
#include "json_loader.h"
#include "line.h"
#include "magic_teleporter_list.h"
#include "map.h"
#include "mapbuffer.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "map_iterator.h"
#include "map_scale_constants.h"
#include "mapdata.h"
#include "messages.h"
#include "mattack_common.h"
#include "memory_fast.h"
#include "monattack.h"
#include "monster.h"
#include "monstergenerator.h"
#include "mtype.h"
#include "options.h"
#include "options_helpers.h"
#include "overmap_map_data_cache.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "point.h"
#include "player_helpers.h"
#include "rng.h"
#include "sounds.h"
#include "submap.h"
#include "test_statistics.h"
#include "trap.h"
#include "type_id.h"
#include "worldfactory.h"

using move_statistics = statistics<int>;

static const furn_str_id furn_f_null( "f_null" );

static const mtype_id mon_dog_zombie_brute( "mon_dog_zombie_brute" );
static const mtype_id mon_test_climb_nobash( "mon_test_climb_nobash" );
static const mtype_id mon_test_zombie( "mon_test_zombie" );
static const mtype_id pseudo_dormant_mon_zombie_fat( "pseudo_dormant_mon_zombie_fat" );

static const oter_str_id oter_field( "field" );

static const ter_str_id ter_t_fence( "t_fence" );
static const ter_str_id ter_t_chainfence( "t_chainfence" );
static const ter_str_id ter_t_floor( "t_floor" );
static const ter_str_id ter_t_grass( "t_grass" );
static const ter_str_id ter_t_palisade( "t_palisade" );
static const ter_str_id
ter_t_pit_shallow( "t_pit_shallow" ); //think of this as a bush for naming purposes
static const ter_str_id ter_t_rock( "t_rock" );
static const ter_str_id ter_t_water_dp( "t_water_dp" );

TEST_CASE( "overmap_teleport_restores_map_when_monster_blocks_landing", "[monster][teleport]" )
{
    clear_map_and_put_player_underground();
    clear_creatures();
    map &here = get_map();
    avatar &player = get_avatar();
    const tripoint_abs_omt original_omt = player.pos_abs_omt();
    g->place_player_overmap( original_omt, false );
    const tripoint_abs_ms original_position = player.pos_abs();
    const tripoint_bub_ms landing_offset = player.pos_bub( here );
    const tripoint_abs_omt destination = original_omt + point( 12, 0 );

    // Place an ordinary static spawn at the exact destination landing.  The
    // destination is loaded while the player is still at the old position,
    // just as it is during place_player_overmap's native transition.
    g->place_player_overmap( destination, false );
    REQUIRE( here.ter_set( landing_offset, ter_t_floor ) );
    tripoint_abs_sm submap_position;
    point_sm_ms offset;
    std::tie( submap_position, offset ) = project_remain<coords::sm>( here.get_abs( landing_offset ) );
    submap *const target = MAPBUFFER.lookup_submap( submap_position );
    REQUIRE( target != nullptr );
    target->spawns.emplace_back( mon_test_zombie, 1, offset, -1, -1, false,
                                 std::string( "landing blocker" ) );
    g->place_player_overmap( original_omt, false );
    REQUIRE( player.pos_abs() == original_position );
    REQUIRE( here.inbounds( player.pos_bub( here ) ) );
    Messages::clear_messages();

    CHECK_FALSE( g->place_player_overmap( destination ) );

    const auto messages = Messages::recent_messages( 0 );
    CHECK( std::any_of( messages.begin(), messages.end(), []( const auto &entry ) {
        return entry.second.find( "cannot move" ) != std::string::npos &&
               entry.second.find( "out of the way" ) != std::string::npos;
    } ) );
    CHECK( player.pos_abs() == original_position );
    CHECK( here.inbounds( player.pos_bub( here ) ) );
    CHECK( here.ter( player.pos_bub( here ) ) != ter_id( "t_null" ) );
    g->place_player_overmap( destination, false );
    const monster *const blocker = get_creature_tracker().creature_at<monster>( landing_offset );
    REQUIRE( blocker != nullptr );
    CHECK( blocker->type->id == mon_test_zombie );
    CHECK( blocker->unique_name == "landing blocker" );
    g->place_player_overmap( original_omt, false );
}

TEST_CASE( "overmap_teleport_reaches_unoccupied_landing", "[monster][teleport]" )
{
    clear_map_and_put_player_underground();
    clear_creatures();
    map &here = get_map();
    avatar &player = get_avatar();
    const tripoint_abs_omt original_omt = player.pos_abs_omt();
    g->place_player_overmap( original_omt, false );
    const tripoint_abs_ms original_position = player.pos_abs();
    const tripoint_bub_ms landing_offset = player.pos_bub( here );
    const tripoint_abs_omt destination = original_omt + point( 12, 0 );
    g->place_player_overmap( destination, false );
    REQUIRE( player.pos_abs() == original_position );
    REQUIRE( here.ter_set( landing_offset, ter_t_floor ) );
    const tripoint_abs_ms expected = here.get_abs( landing_offset );
    g->place_player_overmap( original_omt, false );
    CHECK( g->place_player_overmap( destination ) );
    CHECK( player.pos_abs() == expected );
    CHECK( here.inbounds( player.pos_bub( here ) ) );
    g->place_player_overmap( original_omt, false );
}

TEST_CASE( "overmap_teleport_keeps_post_landing_trap_movement", "[monster][teleport]" )
{
    clear_map_and_put_player_underground();
    clear_creatures();
    map &here = get_map();
    avatar &player = get_avatar();
    player.set_dex_base( 0 );
    player.set_skill_level( skill_id( "dodge" ), 0 );
    player.reset_stats();
    const tripoint_abs_omt original_omt = player.pos_abs_omt();
    g->place_player_overmap( original_omt, false );
    const tripoint_abs_ms original_position = player.pos_abs();
    const tripoint_bub_ms landing = player.pos_bub( here );
    const tripoint_abs_omt destination = original_omt + point( 12, 0 );
    g->place_player_overmap( destination, false );
    for( const tripoint_bub_ms &p : here.points_in_radius( landing, 15 ) ) {
        here.ter_set( p, ter_t_floor );
        here.furn_clear( p );
    }
    const tripoint_abs_ms landing_position = here.get_abs( landing );
    here.trap_set( landing, trap_str_id( "tr_telepad" ).id() );
    g->place_player_overmap( original_omt, false );

    CHECK( g->place_player_overmap( destination ) );
    CHECK( player.pos_abs() != original_position );
    CHECK( player.pos_abs() != landing_position );
    CHECK( here.inbounds( player.pos_bub( here ) ) );
    g->place_player_overmap( original_omt, false );
}

TEST_CASE( "translocator_respects_intermediate_placement_failure", "[.magiclysm][teleport]" )
{
    clear_map_and_put_player_underground();
    clear_creatures();
    map &here = get_map();
    avatar &player = get_avatar();
    const tripoint_abs_omt original_omt = player.pos_abs_omt();
    player.setpos( project_to<coords::ms>( original_omt ) + point( 1, 1 ) );
    g->place_player_overmap( original_omt, false );
    const tripoint_abs_ms original_position = player.pos_abs();
    const tripoint_bub_ms landing = player.pos_bub( here );
    const tripoint_abs_omt destination = original_omt + point( 12, 0 );
    const furn_str_id gate( "f_magiclysm_translocator_gate" );
    REQUIRE( gate.is_valid() );
    g->place_player_overmap( destination, false );
    const tripoint_bub_ms gate_position = landing + tripoint::east;
    REQUIRE( project_to<coords::omt>( here.get_abs( gate_position ) ) == destination );
    REQUIRE( here.ter_set( landing, ter_t_floor ) );
    REQUIRE( here.ter_set( gate_position, ter_t_floor ) );
    REQUIRE( here.furn_set( gate_position, gate ) );
    const tripoint_abs_ms expected_gate = here.get_abs( gate_position );
    bool blocked = false;
    SECTION( "a monster prevents intermediate placement" ) {
        blocked = true;
        tripoint_abs_sm submap_position;
        point_sm_ms offset;
        std::tie( submap_position, offset ) = project_remain<coords::sm>( here.get_abs( landing ) );
        submap *const target = MAPBUFFER.lookup_submap( submap_position );
        REQUIRE( target != nullptr );
        target->spawns.emplace_back( mon_test_zombie, 1, offset );
    }
    SECTION( "an unoccupied intermediate landing reaches the gate" ) {}
    g->place_player_overmap( original_omt, false );
    teleporter_list teleporters;
    const bool moved = teleporters.place_avatar_overmap( player, destination );
    CHECK( moved == !blocked );
    CHECK( player.pos_abs() == ( blocked ? original_position : expected_gate ) );
    CHECK( here.inbounds( player.pos_bub( here ) ) );
    g->place_player_overmap( original_omt, false );
}

TEST_CASE( "translocator_destination_failure_preserves_intact_gate", "[.magiclysm][teleport]" )
{
    clear_map_and_put_player_underground();
    clear_creatures();
    map &here = get_map();
    avatar &player = get_avatar();
    const tripoint_abs_omt origin = player.pos_abs_omt();
    player.setpos( project_to<coords::ms>( origin ) + point( 1, 1 ) );
    g->place_player_overmap( origin, false );
    const tripoint_abs_ms original_position = player.pos_abs();
    const tripoint_bub_ms landing = player.pos_bub( here );
    const tripoint_abs_omt destination = origin + point( 12, 0 );
    g->place_player_overmap( destination, false );
    const tripoint_bub_ms gate_position = landing + tripoint::east;
    REQUIRE( project_to<coords::omt>( here.get_abs( gate_position ) ) == destination );
    REQUIRE( here.ter_set( landing, ter_t_floor ) );
    REQUIRE( here.ter_set( gate_position, ter_t_floor ) );
    here.furn_clear( gate_position );
    bool missing = false;
    bool blocked = false;
    SECTION( "intact gate with blocked intermediate landing" ) {
        blocked = true;
        REQUIRE( here.furn_set( gate_position, furn_str_id( "f_magiclysm_translocator_gate" ) ) );
        tripoint_abs_sm submap_position;
        point_sm_ms offset;
        std::tie( submap_position, offset ) = project_remain<coords::sm>( here.get_abs( landing ) );
        submap *const target = MAPBUFFER.lookup_submap( submap_position );
        REQUIRE( target != nullptr );
        target->spawns.emplace_back( mon_test_zombie, 1, offset );
    }
    SECTION( "destroyed gate" ) {
        missing = true;
    }
    SECTION( "intact reachable gate" ) {
        REQUIRE( here.furn_set( gate_position, furn_str_id( "f_magiclysm_translocator_gate" ) ) );
    }
    const tripoint_abs_ms expected_gate = here.get_abs( gate_position );
    g->place_player_overmap( origin, false );
    teleporter_list teleporters;
    std::ostringstream json;
    json << "{\"known_teleporters\":[{\"position\":[" << destination.x() << ','
         << destination.y() << ',' << destination.z() << "],\"name\":\"test gate\"}]}";
    teleporters.deserialize( json_loader::from_string( json.str() ).get_object() );
    REQUIRE( teleporters.knows_translocator( destination ) );
    teleporters.translocate( { player.pos_bub( here ) }, destination );
    CHECK( teleporters.knows_translocator( destination ) == !missing );
    CHECK( player.pos_abs() == ( blocked || missing ? original_position : expected_gate ) );
    CHECK( here.inbounds( player.pos_bub( here ) ) );
    g->place_player_overmap( origin, false );
}

TEST_CASE( "necromancer_revives_the_actual_placed_creature", "[monster][resurrection]" )
{
    clear_map_and_put_player_underground();
    map &here = get_map();
    const tripoint_bub_ms corpse_pos{ 65, 65, 0 };
    for( const tripoint_bub_ms &p : here.points_in_radius( corpse_pos, 3 ) ) {
        here.ter_set( p, ter_t_floor );
    }
    monster &necromancer = spawn_test_monster( "mon_zombie_necro", corpse_pos + tripoint::west * 2 );
    necromancer.friendly = 42;
    necromancer.add_effect( efftype_id( "raising" ), 1_hours, false, 10, true );
    necromancer.set_moves( 100 );
    bool blocked = false;
    bool adjacent = false;
    mtype_id corpse_type( "mon_zombie" );
    SECTION( "ordinary placement" ) {}
    SECTION( "adjacent placement" ) {
        corpse_type = mtype_id( "mon_zhark" );
        adjacent = true;
    }
    SECTION( "no suitable tile" ) {
        corpse_type = mtype_id( "mon_zhark" );
        blocked = true;
    }
    item corpse = item::make_corpse( corpse_type );
    corpse.active = true;
    here.add_item_or_charges( corpse_pos, corpse );
    // The aquatic corpse is on dry floor, with water available alongside it.
    for( const tripoint_bub_ms &p : here.points_in_radius( corpse_pos, 1 ) ) {
        if( adjacent && p != corpse_pos ) {
            here.ter_set( p, ter_t_water_dp );
        }
    }
    here.build_map_cache( 0 );
    here.update_submaps_with_active_items();
    REQUIRE( g->is_empty( corpse_pos ) );
    REQUIRE( here.sees( necromancer.pos_bub(), corpse_pos, -1 ) );
    REQUIRE( necromancer.get_effect_int( efftype_id( "raising" ) ) >= 3 );
    REQUIRE( here.i_at( corpse_pos ).begin()->can_revive() );
    REQUIRE( here.i_at( corpse_pos ).begin()->active );
    REQUIRE( here.i_at( corpse_pos ).begin()->get_mtype()->has_flag( mon_flag_id( "REVIVES" ) ) );
    REQUIRE( here.i_at( corpse_pos ).begin()->get_mtype()->in_species( species_id( "ZOMBIE" ) ) );
    REQUIRE_FALSE( here.i_at( corpse_pos ).begin()->get_mtype()->has_flag( mon_flag_id( "NO_NECRO" ) ) );
    REQUIRE( necromancer.get_speed_base() > necromancer.type->speed / 2 );
    restore_on_out_of_scope<bool> restore_new_game( g->new_game );
    g->new_game = false;
    REQUIRE_FALSE( g->swapping_dimensions );
    auto active_corpses = here.get_active_items_in_radius( necromancer.pos_bub(), 10,
                          special_item_type::corpse );
    REQUIRE( active_corpses.size() == 1 );
    REQUIRE( active_corpses.front().pos_bub( here ) == corpse_pos );
    const std::string warning = capture_debugmsg_during( [&] {
        mattack::resurrect( &necromancer );
    } );
    INFO( "raising intensity after call: " << necromancer.get_effect_int( efftype_id( "raising" ) ) );
    CHECK( warning.empty() );
    if( blocked ) {
        CHECK_FALSE( here.i_at( corpse_pos ).empty() );
        for( const tripoint_bub_ms &p : here.points_in_radius( corpse_pos, 1 ) ) {
            CHECK( get_creature_tracker().creature_at<monster>( p ) == nullptr );
        }
        return;
    }
    CHECK( here.i_at( corpse_pos ).empty() );
    monster *revived = nullptr;
    for( const tripoint_bub_ms &p : here.points_in_radius( corpse_pos, 1 ) ) {
        monster *candidate = get_creature_tracker().creature_at<monster>( p );
        if( candidate != nullptr && candidate != &necromancer ) {
            REQUIRE( revived == nullptr );
            revived = candidate;
        }
    }
    REQUIRE( revived != nullptr );
    CHECK( ( revived->pos_bub() != corpse_pos ) == adjacent );
    CHECK( revived->friendly == necromancer.friendly );
    CHECK( revived->faction == necromancer.faction );
    CHECK( necromancer.attitude_to( *revived ) == Creature::Attitude::FRIENDLY );
}

TEST_CASE( "revive_corpse_preserves_boolean_placement_contract", "[monster][resurrection]" )
{
    clear_map_and_put_player_underground();
    map &here = get_map();
    const tripoint_bub_ms pos{ 65, 65, 0 };
    for( const tripoint_bub_ms &p : here.points_in_radius( pos, 3 ) ) {
        here.ter_set( p, ter_t_floor );
    }
    restore_on_out_of_scope<bool> restore_new_game( g->new_game );
    g->new_game = false;
    item corpse = item::make_corpse( mtype_id( "mon_zhark" ) );
    SECTION( "nearby water is valid with the default radius" ) {
        const tripoint_bub_ms water = pos + tripoint::east;
        here.ter_set( water, ter_t_water_dp );
        CHECK( g->revive_corpse( pos, corpse ) );
        monster *placed = get_creature_tracker().creature_at<monster>( water );
        REQUIRE( placed != nullptr );
        CHECK( placed->type->id == mtype_id( "mon_zhark" ) );
        CHECK( corpse.is_corpse() ); // The caller owns corpse removal.
    }
    SECTION( "explicit radius excludes the only water tile" ) {
        here.ter_set( pos + tripoint::east * 2, ter_t_water_dp );
        CHECK_FALSE( g->revive_corpse( pos, corpse, 1 ) );
        CHECK( corpse.is_corpse() );
        CHECK( g->revive_corpse( pos, corpse, 3 ) );
        CHECK( get_creature_tracker().creature_at<monster>( pos + tripoint::east * 2 ) != nullptr );
    }
}


static int moves_to_destination( const std::string &monster_type,
                                 const tripoint_bub_ms &start, const tripoint_bub_ms &end )
{
    clear_creatures();
    REQUIRE( g->num_creatures() == 1 ); // the player
    monster &test_monster = spawn_test_monster( monster_type, start );
    // Get it riled up and give it a goal.
    test_monster.anger = 100;
    test_monster.set_dest( get_map().get_abs( end ) );
    test_monster.set_moves( 0 );
    const int monster_speed = test_monster.get_speed();
    int moves_spent = 0;
    for( int turn = 0; turn < 1000; ++turn ) {
        test_monster.mod_moves( monster_speed );

        while( test_monster.get_moves() >= 0 ) {
            test_monster.anger = 100;
            const int moves_before = test_monster.get_moves();
            test_monster.move();
            moves_spent += moves_before - test_monster.get_moves();
            if( test_monster.pos_bub() == end ) {
                g->remove_zombie( test_monster );
                return moves_spent;

                // return early if it doesn't move at all
            } else if( test_monster.pos_bub() == start ) {
                return 100000;
            }
        }
    }
    g->remove_zombie( test_monster );
    // Return an unreasonably high number.
    return 100000;
}

TEST_CASE( "mi-go crosses deep water using its native movement", "[monster][migo][water]" )
{
    clear_map_and_put_player_underground();
    map &here = get_map();
    const tripoint_bub_ms from = tripoint_bub_ms::zero;
    const tripoint_bub_ms to = { 1, 0, 0 };
    REQUIRE( here.ter_set( to, ter_t_water_dp ) );
    const mtype_id type( "mon_mi_go" );
    REQUIRE( type->has_flag( mon_flag_NO_BREATHE ) );
    REQUIRE_FALSE( type->has_flag( mon_flag_SWIMS ) );
    const int expected = ( here.ter( from )->movecost + here.ter( to )->movecost ) * 25;
    CHECK( moves_to_destination( "mon_mi_go", from, to ) == expected );
}

namespace
{

struct track {
    char participant;
    int moves;
    int distance;
    tripoint location;
};

std::ostream &operator<<( std::ostream &os, track const &value )
{
    os << value.participant <<
       " l:" << value.location <<
       " d:" << value.distance <<
       " m:" << value.moves;
    return os;
}

std::ostream &operator<<( std::ostream &os, const std::vector<track> &vec )
{
    for( const track &track_instance : vec ) {
        os << track_instance << " ";
    }
    return os;
}

} // namespace

/**
 * Simulate a player running from the monster, checking if it can catch up.
 **/
static int can_catch_player( const std::string &monster_type, const tripoint &direction_of_flight )
{
    map &here = get_map();
    clear_map_without_vision();
    REQUIRE( g->num_creatures() == 1 ); // the player
    Character &test_player = get_player_character();
    // Strip off any potentially encumbering clothing.
    test_player.remove_worn_items_with( []( const item & ) {
        return true;
    } );

    const tripoint_bub_ms center{ 65, 65, 0 };
    test_player.setpos( here, center );
    test_player.set_moves( 0 );
    // Give the player a head start.
    const tripoint_bub_ms monster_start = { -10 * direction_of_flight + test_player.pos_bub()
                                          };
    monster &test_monster = spawn_test_monster( monster_type, monster_start );
    // Get it riled up and give it a goal.
    test_monster.anger = 100;
    test_monster.set_dest( test_player.pos_abs() );
    test_monster.set_moves( 0 );
    const int monster_speed = test_monster.get_speed();
    const int target_speed = 100;

    std::vector<track> tracker;
    for( int turn = 0; turn < 1000; ++turn ) {
        test_player.mod_moves( target_speed );
        while( test_player.get_moves() >= 0 ) {
            test_player.setpos( test_player.pos_abs() + direction_of_flight );
            const tripoint_bub_ms pos = test_player.pos_bub( here );

            if( pos.x() < SEEX * static_cast<int>( MAPSIZE / 2 ) ||
                pos.y() < SEEY * static_cast<int>( MAPSIZE / 2 ) ||
                pos.x() >= SEEX * ( 1 + static_cast<int>( MAPSIZE / 2 ) ) ||
                pos.y() >= SEEY * ( 1 + static_cast<int>( MAPSIZE / 2 ) ) ) {
                tripoint_rel_ms offset = center - test_player.pos_bub();
                test_player.setpos( here, center );
                test_monster.setpos( test_monster.pos_abs() + offset );
                // Verify that only the player and one monster are present.
                REQUIRE( g->num_creatures() == 2 );
            }
            const int move_cost = here.combined_movecost(
                                      test_player.pos_bub(), test_player.pos_bub() + direction_of_flight, nullptr, 0 );
            tracker.push_back( {'p', move_cost, rl_dist( test_monster.pos_bub(), test_player.pos_bub() ),
                                test_player.pos_bub().raw()
                               } );
            test_player.mod_moves( -move_cost );
        }
        here.clear_traps();
        test_monster.set_dest( test_player.pos_abs() );
        test_monster.mod_moves( monster_speed );
        while( test_monster.get_moves() >= 0 ) {
            const int moves_before = test_monster.get_moves();
            test_monster.move();
            tracker.push_back( {'m', moves_before - test_monster.get_moves(),
                                rl_dist( test_monster.pos_bub(), test_player.pos_bub() ),
                                test_monster.pos_bub().raw()
                               } );
            if( rl_dist( test_monster.pos_bub(), test_player.pos_bub() ) == 1 ) {
                INFO( tracker );
                clear_map_without_vision();
                return turn;
            } else if( rl_dist( test_monster.pos_bub(), test_player.pos_bub() ) > 20 ) {
                INFO( tracker );
                clear_map_without_vision();
                return -turn;
            }
        }
    }
    WARN( tracker );
    return -1000;
}

// Verify that the named monster has the expected effective speed, not reduced
// due to wasted motion from shambling.
static void check_shamble_speed( const std::string &monster_type,
                                 const tripoint_bub_ms &destination )
{
    // Scale the scaling factor based on the ratio of diagonal to cardinal steps.
    const float slope = get_normalized_angle( point::zero, destination.xy().raw() );
    const float diagonal_multiplier = 1.0 + ( get_option<bool>( "CIRCLEDIST" ) ?
                                      ( slope * 0.41 ) : 0.0 );
    INFO( monster_type << " " << destination );
    // Wandering makes things nondeterministic, so look at the distribution rather than a target number.
    move_statistics move_stats;
    for( int i = 0; i < 10; ++i ) {
        move_stats.add( moves_to_destination( monster_type, tripoint_bub_ms::zero, destination ) );
        if( ( move_stats.avg() / ( 10000.0 * diagonal_multiplier ) ) ==
            Approx( 1.0 ).epsilon( 0.02 ) ) {
            break;
        }
    }
    CAPTURE( slope );
    CAPTURE( move_stats.avg() );
    INFO( diagonal_multiplier );
    CHECK( ( move_stats.avg() / ( 10000.0 * diagonal_multiplier ) ) ==
           Approx( 1.0 ).epsilon( 0.02 ) );
}

static void test_moves_to_squares( const std::string &monster_type, const bool write_data = false )
{
    std::map<int, move_statistics> turns_at_distance;
    std::map<int, move_statistics> turns_at_slope;
    std::map<int, move_statistics> turns_at_angle;
    // For the regression test we want just enough samples, for data we want a lot more.
    const int required_samples = write_data ? 100 : 20;
    const int sampling_resolution = write_data ? 1 : 20;
    bool not_enough_samples = true;
    while( not_enough_samples ) {
        not_enough_samples = false;
        for( int x = 0; x <= 100; x += sampling_resolution ) {
            for( int y = 0; y <= 100; y += sampling_resolution ) {
                const int distance = square_dist( {50, 50, 0}, {x, y, 0} );
                if( distance <= 5 ) {
                    // Very short ranged tests are squirrely.
                    continue;
                }
                const int rise = 50 - y;
                const int run = 50 - x;
                const float angle = atan2( run, rise );
                // Bail out if we already have enough samples for this angle.
                if( turns_at_angle[angle * 100].n() >= required_samples ) {
                    continue;
                }
                // Scale the scaling factor based on the ratio of diagonal to cardinal steps.
                const float slope = get_normalized_angle( {50, 50}, {x, y} );
                const float diagonal_multiplier = 1.0 + ( get_option<bool>( "CIRCLEDIST" ) ?
                                                  ( slope * 0.41 ) : 0.0 );
                turns_at_angle[angle * 100].new_type();
                turns_at_slope[slope].new_type();
                for( int i = 0; i < 5; ++i ) {
                    const int moves = moves_to_destination( monster_type, {50, 50, 0}, {x, y, 0} );
                    const int adjusted_moves = moves / ( diagonal_multiplier * distance );
                    turns_at_distance[distance].add( adjusted_moves );
                    turns_at_angle[angle * 100].add( adjusted_moves );
                    turns_at_slope[slope].add( adjusted_moves );
                }
                if( turns_at_angle[angle * 100].n() < required_samples ) {
                    not_enough_samples = true;
                }
            }
        }
    }
    for( const auto &stat_pair : turns_at_distance ) {
        INFO( "Monster:" << monster_type << " Dist: " << stat_pair.first << " moves: " <<
              stat_pair.second.avg() );
        CHECK( stat_pair.second.avg() == Approx( 100.0 ).epsilon( 0.1 ) );
    }
    for( const auto &stat_pair : turns_at_slope ) {
        INFO( "Monster:" << monster_type << " Slope: " << stat_pair.first <<
              " moves: " << stat_pair.second.avg() << " types: " << stat_pair.second.types() );
        CHECK( stat_pair.second.avg() == Approx( 100.0 ).epsilon( 0.1 ) );
    }
    for( auto &stat_pair : turns_at_angle ) {
        std::stringstream sample_string;
        for( int sample : stat_pair.second.get_samples() ) {
            sample_string << sample << ", ";
        }
        INFO( "Monster:" << monster_type << " Angle: " << stat_pair.first <<
              " moves: " << stat_pair.second.avg() << " types: " << stat_pair.second.types() <<
              " samples: " << sample_string.str() );
        CHECK( stat_pair.second.avg() == Approx( 100.0 ).epsilon( 0.1 ) );
    }

    if( write_data ) {
        std::ofstream data;
        data.open( std::filesystem::u8path( "slope_test_data_" + std::string( (
                                                trigdist ? "trig_" : "square_" ) ) +
                                            monster_type ) );
        for( const auto &stat_pair : turns_at_angle ) {
            data << stat_pair.first << " " << stat_pair.second.avg() << "\n";
        }
        data.close();
    }
}

static void monster_check()
{
    const float diagonal_multiplier = ( get_option<bool>( "CIRCLEDIST" ) ? 1.41 : 1.0 );
    // Have a monster walk some distance in a direction and measure how long it takes.
    float vert_move = moves_to_destination( "mon_pig", tripoint_bub_ms::zero, {100, 0, 0} );
    CHECK( ( vert_move / 10000.0 ) == Approx( 1.0 ) );
    int horiz_move = moves_to_destination( "mon_pig", tripoint_bub_ms::zero, {0, 100, 0} );
    CHECK( ( horiz_move / 10000.0 ) == Approx( 1.0 ) );
    int diag_move = moves_to_destination( "mon_pig", tripoint_bub_ms::zero, {100, 100, 0} );
    CHECK( ( diag_move / ( 10000.0 * diagonal_multiplier ) ) == Approx( 1.0 ).epsilon( 0.05 ) );

    check_shamble_speed( "mon_pig", {100, 0, 0} );
    check_shamble_speed( "mon_pig", {0, 100, 0} );
    check_shamble_speed( "mon_pig", {100, 100, 0} );
    check_shamble_speed( "mon_zombie", {100, 0, 0} );
    check_shamble_speed( "mon_zombie", {0, 100, 0} );
    check_shamble_speed( "mon_zombie", {100, 100, 0} );
    check_shamble_speed( "mon_zombie_dog", {100, 0, 0} );
    check_shamble_speed( "mon_zombie_dog", {0, 100, 0} );
    check_shamble_speed( "mon_zombie_dog", {100, 100, 0} );
    check_shamble_speed( "mon_zombear", {100, 0, 0} );
    check_shamble_speed( "mon_zombear", {0, 100, 0} );
    check_shamble_speed( "mon_zombear", {100, 100, 0} );
    check_shamble_speed( "mon_jabberwock", {100, 0, 0} );
    check_shamble_speed( "mon_jabberwock", {0, 100, 0} );
    check_shamble_speed( "mon_jabberwock", {100, 100, 0} );

    // Check moves to all squares relative to monster start within 50 squares.
    test_moves_to_squares( "mon_zombie_dog" );
    test_moves_to_squares( "mon_pig" );

    // Verify that a walking player can escape from a zombie, but is caught by a zombie dog.
    INFO( "Trigdist is " << ( get_option<bool>( "CIRCLEDIST" ) ? "on" : "off" ) );
    CHECK( can_catch_player( "mon_zombie", tripoint::east ) < 0 );
    CHECK( can_catch_player( "mon_zombie", tripoint::south_east ) < 0 );
    CHECK( can_catch_player( "mon_zombie_dog", tripoint::east ) > 0 );
    CHECK( can_catch_player( "mon_zombie_dog", tripoint::south_east ) > 0 );
}

TEST_CASE( "check_mon_id" )
{
    for( const mtype &mon : MonsterGenerator::generator().get_all_mtypes() ) {
        if( !mon.src.empty() && mon.src.back().second.str() != "dda" ) {
            continue;
        }
        std::string mon_id = mon.id.str();
        std::string suffix_id = mon_id.substr( 0, mon_id.find( '_' ) );
        INFO( "Now checking the id of " << mon.id.str() );
        CHECK( ( suffix_id == "mon"  || suffix_id == "pseudo" ) );
    }
}

// Write out a map of slope at which monster is moving to time required to reach their destination.
TEST_CASE( "write_slope_to_speed_map_trig", "[.]" )
{
    clear_map_and_put_player_underground();
    restore_on_out_of_scope restore_trigdist( trigdist );
    override_option opt( "CIRCLEDIST", "true" );
    trigdist = true;
    test_moves_to_squares( "mon_zombie_dog", true );
    test_moves_to_squares( "mon_pig", true );
}

TEST_CASE( "write_slope_to_speed_map_square", "[.]" )
{
    clear_map_and_put_player_underground();
    restore_on_out_of_scope restore_trigdist( trigdist );
    override_option opt( "CIRCLEDIST", "false" );
    trigdist = false;
    test_moves_to_squares( "mon_zombie_dog", true );
    test_moves_to_squares( "mon_pig", true );
}

// Characterization test for monster movement speed.
// It's not necessarally the one true speed for monsters, we just want notice if it changes.
TEST_CASE( "monster_speed_square", "[speed]" )
{
    clear_map_and_put_player_underground();
    restore_on_out_of_scope restore_trigdist( trigdist );
    override_option opt( "CIRCLEDIST", "false" );
    trigdist = false;
    monster_check();
}

TEST_CASE( "monster_speed_trig", "[speed]" )
{
    clear_map_and_put_player_underground();
    restore_on_out_of_scope restore_trigdist( trigdist );
    override_option opt( "CIRCLEDIST", "true" );
    trigdist = true;
    monster_check();
}

TEST_CASE( "monster_special_move", "[speed]" )
{
    clear_map_and_put_player_underground();

    map &here = get_map();
    const tripoint_bub_ms from = tripoint_bub_ms::zero;
    const tripoint_bub_ms to = {1, 0, 0};


    GIVEN( "CLIMBABLE terrain" ) {
        const int ter_mod = 3;
        REQUIRE( here.ter_set( to, ter_t_fence ) );
        ter_id ter = here.ter( to );
        ter_id ter_from = here.ter( from );
        REQUIRE( ter->id == ter_t_fence );

        REQUIRE( here.has_flag( ter_furn_flag::TFLAG_CLIMBABLE, to ) );

        ;

        AND_GIVEN( "Non-climbing monster" ) {
            const std::string &non_climber = "mon_pig";
            const mtype_id nclimber_id( non_climber );
            REQUIRE( !nclimber_id->move_skills.climb.has_value() );
            REQUIRE( !nclimber_id->has_flag( mon_flag_CLIMBS ) );

            WHEN( "Moving to climbable tile" ) {
                const int moves = moves_to_destination( non_climber, from, to );

                THEN( "The monster cannot go there" ) {
                    CHECK( moves == 100000 );
                }
            }
        }
        ;
        AND_GIVEN( "Climbing monster" ) {
            const std::string &climber = "mon_test_climb_nobash";
            const mtype_id climber_id( climber );
            const int mon_skill = 8;
            REQUIRE( climber_id->move_skills.climb.has_value() );

            AND_GIVEN( "the monster has the known climbskill" ) {
                REQUIRE( climber_id->move_skills.climb.value() == mon_skill );
            }
            AND_GIVEN( "the terrain has a known movemod" ) {
                REQUIRE( ter->movecost == ter_mod );
            }

            AND_WHEN( "Moving to climbable tile" ) {
                const int moves = moves_to_destination( climber, from, to );

                THEN( "It took the correct amount of moves" ) {
                    const int expected_mod = ter_mod * ( 10 - mon_skill );
                    INFO( "if the expected formula changes, change here too expected_mod = ter_mod * ( 10 - mon_skill )" );
                    INFO( "expected_movecost = ( ( expected_mod * 50 ) + 100 ) / 2" );
                    INFO( "from: " << ter_from->name() << " to " << ter->name() );
                    const int expected_movecost = ( expected_mod + 2 ) * 25;
                    INFO( "expected: " << expected_movecost ) ;
                    INFO( "actual: " << moves );
                    CHECK( moves == expected_movecost );
                }
            }
        }
    }

    GIVEN( "SWIMMABLE terrain" ) {
        const int ter_mod = 8;

        REQUIRE( here.ter_set( to, ter_t_water_dp ) );
        ter_id ter = here.ter( to );
        ter_id ter_from = here.ter( from );
        REQUIRE( ter->id == ter_t_water_dp );

        REQUIRE( here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, to ) );

        ;

        AND_GIVEN( "Non-swimming breathing monster" ) {
            const std::string &non_swimmer = "mon_pig";
            const mtype_id non_swimmer_id( non_swimmer );
            REQUIRE( !non_swimmer_id->move_skills.swim.has_value() );
            REQUIRE( !non_swimmer_id->has_flag( mon_flag_SWIMS ) );
            REQUIRE( !non_swimmer_id->has_flag( mon_flag_AQUATIC ) );

            WHEN( "Moving to swimable tile" ) {
                const int moves = moves_to_destination( non_swimmer, from, to );

                THEN( "The monster cannot go there" ) {
                    CHECK( moves == 100000 );
                }
            }
        }
        AND_GIVEN( "NOBREATH monster" ) {
            const std::string &zed = "mon_zombie";
            const mtype_id zed_id( zed );
            REQUIRE_FALSE( zed_id->move_skills.swim.has_value() );
            REQUIRE_FALSE( zed_id->has_flag( mon_flag_SWIMS ) );
            REQUIRE( zed_id->has_flag( mon_flag_NO_BREATHE ) );

            WHEN( "Moving to swimable tile" ) {
                const int moves = moves_to_destination( zed, from, to );

                THEN( "The monster is impacted by terrain-cost" ) {
                    INFO( "from: " << ter_from->name() << " to " << ter->name() );
                    const int expected_movecost = ( ter->movecost + ter_from->movecost ) * 25 ;
                    INFO( "expected: " << expected_movecost ) ;
                    INFO( "actual: " << moves );
                    CHECK( moves == expected_movecost );
                }
            }
        }

        AND_GIVEN( "AQUATIC monster and from ter is swimmable" ) {
            ;
            REQUIRE( here.ter_set( from, ter_t_water_dp ) );
            const std::string &swimmer = "mon_fish_brook_trout";
            const mtype_id swimmer_id( swimmer );
            const int mon_skill = 10;
            REQUIRE( swimmer_id->move_skills.swim.has_value() );
            REQUIRE( swimmer_id->has_flag( mon_flag_AQUATIC ) );
            AND_GIVEN( "the monster has the known swimskill" ) {
                REQUIRE( swimmer_id->move_skills.swim.value() == mon_skill );
            }
            AND_GIVEN( "the terrain has a known movemod" ) {
                REQUIRE( ter->movecost == ter_mod );
            }

            AND_WHEN( "Moving to swimable tile" ) {
                const int moves = moves_to_destination( swimmer, from, to );

                THEN( "It took the correct amount of moves" ) {
                    INFO( "SWIMMERS ignore terraincost, resulting in the formular std::max( ( 10 - mon_skill ) * 50, 25 )" );
                    INFO( "from: " << ter_from->name() << " to " << ter->name() );
                    const int expected_movecost =  std::max( ( 10 - mon_skill ) * 50, 25 ) ;
                    INFO( "expected: " << expected_movecost ) ;
                    INFO( "actual: " << moves );
                    CHECK( moves == expected_movecost );
                }
            }

            AND_WHEN( "trying to move onto land" ) {
                ;
                REQUIRE( here.ter_set( to,  ter_t_grass ) );
                ter = here.ter( to );
                ter_from = here.ter( from );
                REQUIRE_FALSE( here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, to ) );
                const int moves = moves_to_destination( swimmer, from, to );

                THEN( "It cannot move" ) {
                    INFO( "from: " << ter_from->name() << " to " << ter->name() );
                    CHECK( moves == 100000 );
                }
            }
        }
    }

    GIVEN( "DIGGABLE terrain" ) {
        ter_id ter = here.ter( to );
        ter_id ter_from = here.ter( from );

        REQUIRE( here.has_flag( ter_furn_flag::TFLAG_DIGGABLE, to ) );

        ;
        AND_GIVEN( "DIGGING monster and from ter is digmable" ) {
            const std::string &digger = "mon_yugg";
            const mtype_id digger_id( digger );
            const int mon_skill = 9;
            REQUIRE( digger_id->move_skills.dig.has_value() );
            AND_GIVEN( "the monster has the known digskill" ) {
                REQUIRE( digger_id->move_skills.dig.value() == mon_skill );
            }
            AND_WHEN( "Moving to digable tile" ) {
                const int moves = moves_to_destination( digger, from, to );

                THEN( "It took the correct amount of moves" ) {
                    INFO( "Diggers, just like swimmers ignore terraincost.  movecost = std::max( ( 10 - mon_skill ) * 50, 25 )" );
                    INFO( "from: " << ter_from->name() << " to " << ter->name() );
                    const int expected_movecost =  std::max( ( 10 - mon_skill ) * 50, 25 ) ;
                    INFO( "expected: " << expected_movecost ) ;
                    INFO( "actual: " << moves );
                    CHECK( moves == expected_movecost );
                }
            }
            AND_WHEN( "trying to move into non-diggable terrain" ) {
                ;
                REQUIRE( here.ter_set( to,  ter_t_water_dp ) );
                ter = here.ter( to );
                ter_from = here.ter( from );
                REQUIRE_FALSE( here.has_flag( ter_furn_flag::TFLAG_DIGGABLE, to ) );
                const int moves = moves_to_destination( digger, from, to );

                THEN( "It cannot move" ) {
                    INFO( "from: " << ter_from->name() << " to " << ter->name() );
                    CHECK( moves == 100000 );
                }
            }
        }
    }
}

TEST_CASE( "monster_can_leave_climbable_furniture", "[monster][movement]" )
{
    clear_map_and_put_player_underground();
    clear_creatures();
    map &here = get_map();
    const tripoint_bub_ms from( 30, 30, 0 );
    const tripoint_bub_ms to( 31, 30, 0 );
    REQUIRE( here.ter_set( from, ter_t_floor ) );
    REQUIRE( here.ter_set( to, ter_t_floor ) );
    monster &zombie = spawn_test_monster( "mon_zombie_winged", from );
    REQUIRE_FALSE( zombie.climbs() );
    REQUIRE( here.furn_set( from, furn_str_id( "f_dumpster" ) ) );
    REQUIRE( here.has_flag( ter_furn_flag::TFLAG_CLIMBABLE, from ) );
    REQUIRE( zombie.can_move_to( to ) );

    bool moved = false;
    int leaving_cost = 0;
    int entering_cost = 0;
    const std::string warnings = capture_debugmsg_during( [&] {
        leaving_cost = zombie.calc_movecost( here, from, to );
        entering_cost = zombie.calc_movecost( here, to, from );
        moved = zombie.move_to( to );
    } );
    CHECK( warnings.empty() );
    CHECK( leaving_cost > 0 );
    CHECK( leaving_cost == entering_cost );
    CHECK( moved );
    CHECK( zombie.pos_bub() == to );
}

TEST_CASE( "monster_climbable_furniture_movement_controls", "[monster][movement]" )
{
    clear_map_and_put_player_underground();
    clear_creatures();
    map &here = get_map();
    const tripoint_bub_ms from( 30, 30, 0 );
    const tripoint_bub_ms to( 31, 30, 0 );
    REQUIRE( here.ter_set( from, ter_t_floor ) );
    REQUIRE( here.ter_set( to, ter_t_floor ) );

    SECTION( "a nonclimber cannot enter climbable furniture" ) {
        monster &zombie = spawn_test_monster( "mon_zombie_winged", from );
        REQUIRE_FALSE( zombie.climbs() );
        REQUIRE( here.furn_set( to, furn_str_id( "f_dumpster" ) ) );
        REQUIRE_FALSE( zombie.can_move_to( to ) );
        CHECK_FALSE( zombie.move_to( to ) );
        CHECK( zombie.pos_bub() == from );
    }

    SECTION( "an impassable destination remains rejected" ) {
        monster &zombie = spawn_test_monster( "mon_zombie_winged", from );
        REQUIRE( here.ter_set( to, ter_str_id( "t_wall" ) ) );
        REQUIRE_FALSE( zombie.can_move_to( to ) );
        CHECK_FALSE( zombie.move_to( to ) );
        CHECK( zombie.pos_bub() == from );
    }

    SECTION( "a climber can leave the furniture" ) {
        monster &climber = spawn_test_monster( "mon_test_climb_nobash", from );
        REQUIRE( climber.climbs() );
        REQUIRE( here.furn_set( from, furn_str_id( "f_dumpster" ) ) );
        CHECK( climber.move_to( to ) );
        CHECK( climber.pos_bub() == to );
    }

    SECTION( "forced movement can leave the furniture" ) {
        monster &zombie = spawn_test_monster( "mon_zombie_winged", from );
        REQUIRE_FALSE( zombie.climbs() );
        REQUIRE( here.furn_set( from, furn_str_id( "f_dumpster" ) ) );
        CHECK( zombie.move_to( to, true ) );
        CHECK( zombie.pos_bub() == to );
    }
}

TEST_CASE( "monster_extend_flags", "[monster]" )
{
    // mon_dog_zombie_brute is copy-from mon_dog_zombie_rot
    // mon_dog_zombie_rot contains
    // "flags": [ "SEES", "HEARS", "SMELLS", "STUMBLES", "WARM", "BASHES", "POISON", "NO_BREATHE", "REVIVES", "PUSH_MON", "FILTHY" ]
    // mon_dog_zombie_brute contains
    // "extend": { "flags": [ "GROUP_BASH", "PUSH_VEH" ] }

    // This test verifies that "extend" works on monster flags by checking both
    // those take effect
    const mtype &m = *mon_dog_zombie_brute;
    CHECK( m.has_flag( mon_flag_SEES ) );
    CHECK( m.has_flag( mon_flag_PUSH_VEH ) );
}

TEST_CASE( "monster_broken_verify", "[monster]" )
{
    // verify monsters with death_function = BROKEN
    // actually have appropriate broken_name items
    const MonsterGenerator &generator = MonsterGenerator::generator();
    for( const mtype &montype : generator.get_all_mtypes() ) {
        if( montype.mdeath_effect.corpse_type != mdeath_type::BROKEN ) {
            continue;
        }
        if( !montype.broken_itype.is_empty() ) {
            CAPTURE( montype.id.c_str() );
            CHECK( montype.broken_itype.is_valid() );
            continue;
        }
        // this contraption should match mdeath::broken in mondeath.cpp
        // FIXME: Rewrite test so it doesn't use string manipulation or require broken_itype and delete it
        std::string broken_id_str = montype.id.str();
        if( broken_id_str.compare( 0, 4, "mon_" ) == 0 ) {
            broken_id_str.erase( 0, 4 );
        }
        broken_id_str.insert( 0, "broken_" ); // "broken_manhack", or "broken_eyebot", ...
        const itype_id targetitemid( broken_id_str );

        CAPTURE( montype.id.c_str() );
        CHECK( targetitemid.is_valid() );
    }
}

TEST_CASE( "limit_mod_size_bonus", "[monster]" )
{
    clear_creatures();
    g->place_player( { 66, 66, 0 } );
    const std::string monster_type = "mon_zombie";
    monster &test_monster = spawn_test_monster( monster_type, tripoint_bub_ms::zero );

    REQUIRE( test_monster.get_size() == creature_size::medium );

    test_monster.mod_size_bonus( -3 );
    CHECK( test_monster.get_size() == creature_size::tiny );

    clear_creatures();

    const std::string monster_type2 = "mon_feral_human_pipe";
    monster &test_monster2 = spawn_test_monster( monster_type2, tripoint_bub_ms::zero );

    REQUIRE( test_monster2.get_size() == creature_size::medium );

    test_monster2.mod_size_bonus( 3 );
    CHECK( test_monster2.get_size() == creature_size::huge );
}

TEST_CASE( "monsters_spawn_eggs", "[monster][reproduction]" )
{
    clear_map_without_vision();
    map &here = get_map();
    g->place_player( { 66, 66, 0 } );
    tripoint_bub_ms loc = get_avatar().pos_bub() + tripoint::east;
    monster &test_monster = spawn_test_monster( "mon_dummy_reproducer_eggs", loc );
    bool test_monster_spawns_eggs = false;
    int amount_of_iteration = 0;
    while( amount_of_iteration < 100 ) {
        test_monster.set_baby_timer( calendar::turn - 2_days );
        test_monster.try_reproduce();
        if( here.has_items( loc ) ) {
            test_monster_spawns_eggs = true;
            break;
        } else {
            amount_of_iteration++;
        }
    }
    CAPTURE( amount_of_iteration );
    CHECK( test_monster_spawns_eggs );
}

TEST_CASE( "monsters_spawn_egg_itemgroups", "[monster][reproduction]" )
{
    clear_map_without_vision();
    map &here = get_map();
    g->place_player( { 66, 66, 0 } );
    tripoint_bub_ms loc = get_avatar().pos_bub() + tripoint::east;
    monster &test_monster = spawn_test_monster( "mon_dummy_reproducer_egg_group", loc );
    bool test_monster_spawns_egg_group = false;
    int amount_of_iteration = 0;
    while( amount_of_iteration < 100 ) {
        test_monster.set_baby_timer( calendar::turn - 2_days );
        test_monster.try_reproduce();
        if( here.has_items( loc ) ) {
            test_monster_spawns_egg_group = true;
            break;
        } else {
            amount_of_iteration++;
        }
    }
    CAPTURE( amount_of_iteration );
    CHECK( test_monster_spawns_egg_group );
}

TEST_CASE( "monsters_spawn_babies", "[monster][reproduction]" )
{
    clear_map_without_vision();
    creature_tracker &creatures = get_creature_tracker();
    g->place_player( { 66, 66, 0 } );
    tripoint_bub_ms loc = get_avatar().pos_bub() + tripoint::east;
    monster &test_monster = spawn_test_monster( "mon_dummy_reproducer_mon", loc );
    bool test_monster_spawns_babies = false;
    int amount_of_iteration = 0;
    while( amount_of_iteration < 100 ) {
        test_monster.set_baby_timer( calendar::turn - 2_days );
        test_monster.try_reproduce();
        get_map().spawn_monsters( true );
        if( creatures.get_monsters_list().size() > 1 ) {
            test_monster_spawns_babies = true;
            break;
        } else {
            amount_of_iteration++;
        }
    }
    CAPTURE( amount_of_iteration );
    CHECK( test_monster_spawns_babies );
}

TEST_CASE( "monsters_spawn_baby_groups", "[monster][reproduction]" )
{
    clear_map_without_vision();
    creature_tracker &creatures = get_creature_tracker();
    g->place_player( { 66, 66, 0 } );
    tripoint_bub_ms loc = get_avatar().pos_bub() + tripoint::east;
    monster &test_monster = spawn_test_monster( "mon_dummy_reproducer_mon_group", loc );
    bool test_monster_spawns_baby_mongroup = false;
    int amount_of_iteration = 0;
    while( amount_of_iteration < 100 ) {
        test_monster.set_baby_timer( calendar::turn - 2_days );
        test_monster.try_reproduce();
        get_map().spawn_monsters( true );
        if( creatures.get_monsters_list().size() > 1 ) {
            test_monster_spawns_baby_mongroup = true;
            break;
        } else {
            amount_of_iteration++;
        }
    }
    CAPTURE( amount_of_iteration );
    CHECK( test_monster_spawns_baby_mongroup );
}

static void test_move_to_location( monster &test_monster, const tripoint_bub_ms &destination )
{
    tripoint_bub_ms old_location = test_monster.pos_bub();
    CAPTURE( old_location );
    CAPTURE( test_monster.wander_pos );
    int steps = 0;
    while( test_monster.pos_bub() != destination ) {
        test_monster.set_moves( 100 );
        test_monster.anger = 100;
        test_monster.wandf = 100;
        // Monsters can do silly things like trigger a no-op special attack instead of moving.
        // So keep trying until the monster does something meaningful.
        while( test_monster.get_moves() >= 0 && test_monster.pos_bub() == old_location && steps < 1000 ) {
            test_monster.move();
            steps++;
        }
        tripoint_bub_ms new_location = test_monster.pos_bub();
        if( new_location == destination ) {
            SUCCEED();
            return;
        }
        if( new_location == old_location || steps > 1000 ) {
            CAPTURE( steps );
            CAPTURE( destination );
            CAPTURE( old_location );
            CAPTURE( new_location );
            CAPTURE( get_player_character().pos_bub() );
            FAIL();
        }
        old_location = new_location;
    }
}


static void monster_can_move_to_map_center( const tripoint_bub_ms &origin )
{
    // Head for map center?
    const tripoint_bub_ms destination{ 11 * 6, 11 * 6, 0 };
    clear_creatures();
    REQUIRE( g->num_creatures() == 1 ); // the player
    monster &test_monster = spawn_test_monster( "mon_zombie", origin );
    map &m = get_map();
    test_monster.anger = 100;
    // TODO: check wander too
    test_monster.set_dest( m.get_abs( destination ) );
    test_move_to_location( test_monster, destination );
}

// This is a pathological test for an optimization added to mattack::parrot_at_danger because the monster
// does a flood-fill every time it tries to move instead of reusing an existing flood fill.
// Possibly this is because there's context that we normally set up first that this test is missing.
TEST_CASE( "monster_can_navigate_from_anywhere_in_reality_bubble", "[monster]" )
{
    // Remove interacting with the player as a complication.
    clear_map_and_put_player_underground();
    map &m = get_map();
    for( tripoint_bub_ms start_loc : m.points_on_zlevel( 0 ) ) {
        if( start_loc.x() == 0 || start_loc.y() == 0 ||
            start_loc.x() == 131 || start_loc.y() == 131 ) {
            monster_can_move_to_map_center( start_loc );
        }
    }
}

TEST_CASE( "monster_can_navigate_from_overmap_to_reality_bubble", "[monster][hordes]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;
    clear_overmaps();
    map &m = get_map();
    // Remove interacting with the player as a complication.
    clear_map_and_put_player_underground();
    const tripoint_bub_ms destination{ 11 * 6, 11 * 6, 0 };
    const tripoint_abs_ms spawn_location = m.get_abs( { -12, 66, 0 } );
    // Place monster on the local overmap.monster_map just outside the reality bubble.
    overmap_buffer.spawn_monster( spawn_location, mon_test_zombie );
    // Give the monster a goal location inside the bubble.
    overmap_buffer.alert_entity( spawn_location, m.get_abs( destination ), 100 );
    // This reference will be invalidated once the monster spawns in the reality bubble,
    // don't access it again after calling move_hordes().
    horde_entity *test_entity = overmap_buffer.entity_at( spawn_location );
    REQUIRE( test_entity != nullptr );
    REQUIRE( test_entity->is_active() );
    REQUIRE( test_entity->destination == m.get_abs( destination ) );
    REQUIRE( test_entity->tracking_intensity > 0 );
    // Process hordes and verify the monster appears on the reality bubble.
    int num_steps = 0;
    do {
        num_steps++;
        overmap_buffer.move_hordes();
        calendar::turn += 1_turns;
    } while( g->num_creatures() == 1 && num_steps < 100 );
    REQUIRE( g->num_creatures() > 1 );
    monster &local_test_monster = *g->all_monsters().items.front().lock();
    test_move_to_location( local_test_monster, destination );
}

TEST_CASE( "predator occupied exact handoff retains abstract owner", "[monster][hordes][predator]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;

    for( const mtype_id &type : {
             mtype_id( "mon_writhing_stalker" ),
             mtype_id( "mon_zombie_rider" )
         } ) {
        clear_overmaps();
        clear_map_and_put_player_underground();
        map &here = get_map();
        const tripoint_bub_ms local_destination( 0, 66, 0 );
        const tripoint_abs_ms destination = here.get_abs( local_destination );
        const tripoint_abs_ms source = destination + point_rel_ms( -1, 0 );
        REQUIRE( here.inbounds( local_destination ) );

        overmap_buffer.spawn_monster( source, type );
        overmap_buffer.alert_entity( source, destination, 100 );
        horde_entity *retained = overmap_buffer.entity_at( source );
        REQUIRE( retained != nullptr );
        retained->moves = 47;
        retained->tracking_intensity = 9;
        retained->destination = destination;
        retained->ensure_predator_payload( source );
        REQUIRE( retained->monster_data != nullptr );
        CAPTURE( retained->get_type()->id.str() );
        const std::string actor_id = retained->monster_data->predator_state().actor_id;
        const std::uint64_t epoch = retained->monster_data->predator_state().handoff_epoch;

        monster *blocker = g->place_critter_at( mon_test_zombie, local_destination );
        REQUIRE( blocker != nullptr );
        CHECK_FALSE( g->has_loaded_handoff_actor( "" ) );
        CHECK_FALSE( g->has_loaded_handoff_actor( actor_id ) );
        overmap_buffer.move_hordes();

        retained = overmap_buffer.entity_at( source );
        REQUIRE( retained != nullptr );
        REQUIRE( retained->monster_data != nullptr );
        CHECK( retained->tracking_intensity == 9 );
        CHECK( retained->moves == 47 );
        CHECK( retained->monster_data->pos_abs() == source );
        CHECK( retained->monster_data->predator_state().actor_id == actor_id );
        CHECK( retained->monster_data->predator_state().handoff_epoch == epoch );
        CHECK_FALSE( blocker->is_dead() );
        g->remove_zombie( *blocker );

        // A corrupted/replayed delivery can also collide with an already
        // loaded predator.  The live owner is authoritative; this second
        // abstract copy must be retained instead of materializing both.
        calendar::turn += 1_turns;
        monster duplicate( *retained->monster_data );
        monster *live_owner = g->place_critter_at( make_shared_fast<monster>( duplicate ),
                              local_destination + point( 3, 0 ) );
        REQUIRE( live_owner != nullptr );
        REQUIRE( g->is_empty( local_destination ) );
        CHECK( g->has_loaded_handoff_actor( actor_id ) );
        CHECK_FALSE( g->has_loaded_handoff_actor( actor_id + ":other" ) );
        overmap_buffer.move_hordes();

        retained = overmap_buffer.entity_at( source );
        REQUIRE( retained != nullptr );
        REQUIRE( retained->monster_data != nullptr );
        CHECK( retained->tracking_intensity == 9 );
        CHECK( retained->moves == 47 );
        CHECK( retained->monster_data->pos_abs() == source );
        CHECK( retained->monster_data->predator_state().actor_id == actor_id );
        CHECK( retained->monster_data->predator_state().handoff_epoch == epoch );
        CHECK( live_owner->predator_state().actor_id == actor_id );
        g->remove_zombie( *live_owner );
        CHECK_FALSE( g->has_loaded_handoff_actor( actor_id ) );

        calendar::turn += 1_turns;
        overmap_buffer.move_hordes();
        CHECK( overmap_buffer.entity_at( source ) == nullptr );
        monster *placed = get_creature_tracker().creature_at<monster>( local_destination );
        REQUIRE( placed != nullptr );
        CHECK( placed->handoff_actor_id() == actor_id );
        CHECK( placed->predator_state().handoff_epoch == epoch + 1 );
        g->remove_zombie( *placed );
    }
}

TEST_CASE( "distinct colliding monsters survive an overmap relocation",
           "[monster][hordes][handoff_collision]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;
    clear_overmaps();
    clear_map_and_put_player_underground();
    map &here = get_map();
    const tripoint_bub_ms local( 65, 65, here.get_abs_sub().z() );
    const tripoint_abs_ms absolute = here.get_abs( local );
    const tripoint_abs_omt destination = get_player_character().pos_abs_omt() + point( 10, 10 );
    here.ter_set( local, ter_t_floor );

    // The two representations are distinct actors, as in the retained save:
    // an ordinary local zombie occupies an abstract stalker's exact square.
    overmap_buffer.spawn_monster( absolute, mtype_id( "mon_writhing_stalker" ) );
    horde_entity *stalker = overmap_buffer.entity_at( absolute );
    REQUIRE( stalker != nullptr );
    stalker->ensure_predator_payload( absolute );
    REQUIRE( stalker->monster_data != nullptr );
    const std::string actor_id = stalker->monster_data->predator_state().actor_id;
    const int stalker_hp = stalker->monster_data->get_hp();
    REQUIRE_FALSE( actor_id.empty() );
    stalker->tracking_intensity = 100;
    overmap *const initial_overmap = overmap_buffer.get_existing(
                                        project_to<coords::om>( absolute ).xy() );
    REQUIRE( initial_overmap != nullptr );
    initial_overmap->hordes.refresh_entity_bucket( absolute );
    stalker = initial_overmap->entity_at( project_remain<coords::om>(
                   absolute ).remainder_tripoint );
    REQUIRE( stalker != nullptr );
    REQUIRE_FALSE( initial_overmap->hordes.spawn_entity( absolute, *stalker->monster_data, true ) );
    monster *zombie = g->place_critter_at( mtype_id( "mon_zombie" ), local );
    REQUIRE( zombie != nullptr );
    zombie->set_hp( 37 );
    zombie->wander_to( absolute + point( 2, 0 ), 100 );
    std::ostringstream original_local_save;
    {
        JsonOut out( original_local_save );
        get_creature_tracker().serialize( out );
    }

    const std::string warnings = capture_debugmsg_during( [&] {
        g->place_player_overmap( destination );
    } );
    CHECK( warnings.find( "Refusing to delete local monster after failed horde handoff" ) ==
           std::string::npos );
    CHECK_FALSE( here.inbounds( absolute ) );
    CHECK( get_creature_tracker().find( absolute ) == nullptr );
    point_abs_om ignored;
    tripoint_om_ms relative;
    std::tie( ignored, relative ) = project_remain<coords::om>( absolute );
    const auto retained = initial_overmap->entities_at( relative );
    REQUIRE( retained.size() == 2 );
    const horde_entity *retained_zombie = nullptr;
    const horde_entity *retained_stalker = nullptr;
    for( const horde_entity *entity : retained ) {
        if( entity->get_type()->id == mtype_id( "mon_zombie" ) ) {
            retained_zombie = entity;
        } else if( entity->get_type()->id == mtype_id( "mon_writhing_stalker" ) ) {
            retained_stalker = entity;
        }
    }
    REQUIRE( retained_zombie != nullptr );
    REQUIRE( retained_stalker != nullptr );
    REQUIRE( retained_zombie->monster_data != nullptr );
    REQUIRE( retained_stalker->monster_data != nullptr );
    CHECK( retained_zombie->monster_data->get_hp() == 37 );
    CHECK( retained_zombie->tracking_intensity == 100 );
    CHECK( retained_stalker->monster_data->predator_state().actor_id == actor_id );
    CHECK( retained_stalker->monster_data->get_hp() == stalker_hp );

    // Both independently owned payloads must survive the actual serializers.
    std::ostringstream local_save;
    {
        JsonOut out( local_save );
        get_creature_tracker().serialize( out );
    }
    creature_tracker local_reload;
    local_reload.deserialize( json_loader::from_string( local_save.str() ).get_array() );
    CHECK( local_reload.find( absolute ) == nullptr );
    const point_abs_om overmap_position = project_to<coords::om>( absolute ).xy();
    overmap *const source_overmap = overmap_buffer.get_existing( overmap_position );
    REQUIRE( source_overmap != nullptr );
    std::ostringstream abstract_save;
    source_overmap->serialize( abstract_save );
    auto abstract_reload = std::make_unique<overmap>( overmap_position );
    std::istringstream abstract_input( abstract_save.str() );
    abstract_reload->unserialize( abstract_input );
    const auto reloaded = abstract_reload->entities_at( relative );
    REQUIRE( reloaded.size() == 2 );
    for( const horde_entity *entity : reloaded ) {
        REQUIRE( entity->monster_data != nullptr );
        if( entity->get_type()->id == mtype_id( "mon_zombie" ) ) {
            CHECK( entity->monster_data->get_hp() == 37 );
            CHECK( entity->tracking_intensity == 100 );
        } else {
            CHECK( entity->monster_data->predator_state().actor_id == actor_id );
            CHECK( entity->monster_data->get_hp() == stalker_hp );
        }
    }
    // Recreate the retained-save split with one owner in each real store,
    // then use the ordinary nonlocal retry rather than a synthetic transfer.
    const auto zombie_owner = initial_overmap->hordes.find( relative, retained_zombie );
    REQUIRE( zombie_owner != initial_overmap->hordes.end() );
    initial_overmap->hordes.erase( zombie_owner );
    get_creature_tracker().deserialize( json_loader::from_string(
                                           original_local_save.str() ).get_array() );
    REQUIRE( get_creature_tracker().find( absolute ) != nullptr );
    const std::string retry_warnings = capture_debugmsg_during( [&] {
        g->despawn_nonlocal_monsters();
    } );
    CHECK( retry_warnings.find( "Refusing to delete local monster after failed horde handoff" ) ==
           std::string::npos );
    CHECK( get_creature_tracker().find( absolute ) == nullptr );
    const auto retried = initial_overmap->entities_at( relative );
    REQUIRE( retried.size() == 2 );
    bool retry_kept_hp = false;
    for( const horde_entity *entity : retried ) {
        if( entity->get_type()->id == mtype_id( "mon_zombie" ) && entity->monster_data &&
            entity->monster_data->get_hp() == 37 ) {
            retry_kept_hp = true;
        }
    }
    CHECK( retry_kept_hp );
    // The conserved ordinary owner participates in the native active
    // scheduler rather than becoming a permanently parked handoff.
    const tripoint_abs_ms step = absolute + point( 1, 0 );
    for( const tripoint_abs_ms &candidate : squares_closer_to( absolute,
            absolute + point( 2, 0 ) ) ) {
        overmap_buffer.set_passable( candidate, candidate == step );
    }
    overmap_buffer.set_passable( step, true );
    calendar::turn += 1_turns;
    overmap_buffer.move_hordes();
    point_abs_om ignored_step;
    tripoint_om_ms step_local;
    std::tie( ignored_step, step_local ) = project_remain<coords::om>( step );
    overmap *const source_after = overmap_buffer.get_existing( overmap_position );
    REQUIRE( source_after != nullptr );
    bool zombie_moved = false;
    for( const horde_entity *entity : source_after->entities_at( step_local ) ) {
        if( entity->get_type()->id == mtype_id( "mon_zombie" ) && entity->monster_data &&
            entity->monster_data->get_hp() == 37 ) {
            zombie_moved = true;
        }
    }
    CHECK( zombie_moved );
    // The distinct predator remains independently scheduled as well. Give
    // its existing native route one admitted step, retaining its real ID/HP.
    horde_entity *scheduled_stalker = nullptr;
    tripoint_abs_ms stalker_position;
    for( const auto &entry : source_after->horde_entities() ) {
        if( entry.second->monster_data && entry.second->monster_data->is_caol_predator() &&
            entry.second->monster_data->predator_state().actor_id == actor_id ) {
            scheduled_stalker = entry.second;
            stalker_position = entry.first;
            break;
        }
    }
    REQUIRE( scheduled_stalker != nullptr );
    const tripoint_abs_ms stalker_step = stalker_position + point( 0, 1 );
    const tripoint_abs_ms stalker_destination = stalker_position + point( 0, 2 );
    scheduled_stalker->destination = stalker_destination;
    scheduled_stalker->tracking_intensity = 100;
    scheduled_stalker->moves = 47;
    calendar::turn += 1_turns;
    scheduled_stalker->monster_data->predator_state().last_advanced_turn = to_turn<int>( calendar::turn );
    source_after->hordes.refresh_entity_bucket( stalker_position, scheduled_stalker );
    for( const tripoint_abs_ms &candidate : squares_closer_to( stalker_position,
            stalker_destination ) ) {
        overmap_buffer.set_passable( candidate, candidate == stalker_step );
    }
    overmap_buffer.set_passable( stalker_step, true );
    overmap_buffer.move_hordes();
    overmap *const stalker_owner = overmap_buffer.get_existing( overmap_position );
    REQUIRE( stalker_owner != nullptr );
    const auto stalker_step_local = project_remain<coords::om>( stalker_step ).remainder_tripoint;
    bool stalker_moved = false;
    for( const horde_entity *entity : stalker_owner->entities_at( stalker_step_local ) ) {
        if( entity->monster_data && entity->monster_data->is_caol_predator() &&
            entity->monster_data->predator_state().actor_id == actor_id &&
            entity->monster_data->get_hp() == stalker_hp ) {
            stalker_moved = true;
        }
    }
    CHECK( stalker_moved );
    clear_overmaps();
}

TEST_CASE( "map shift conserves a local actor beside a distinct abstract owner",
           "[monster][hordes][handoff_collision]" )
{
    clear_overmaps();
    clear_map_without_vision();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 66, 66, 0 ) );
    const tripoint_bub_ms edge( 0, 66, 0 );
    const tripoint_abs_ms absolute = here.get_abs( edge );
    monster &zombie = spawn_test_monster( "mon_zombie", edge );
    zombie.set_hp( 37 );
    overmap_buffer.spawn_monster( absolute, mtype_id( "mon_writhing_stalker" ) );
    horde_entity *stalker = overmap_buffer.entity_at( absolute );
    REQUIRE( stalker != nullptr );
    stalker->ensure_predator_payload( absolute );
    REQUIRE( stalker->monster_data != nullptr );
    const std::string actor_id = stalker->monster_data->predator_state().actor_id;
    const int stalker_hp = stalker->monster_data->get_hp();
    int steps = 0;
    const std::string warnings = capture_debugmsg_during( [&] {
        while( get_creature_tracker().find( absolute ) && steps++ < 36 ) {
            g->place_player( get_player_character().pos_bub() + point::east );
        }
    } );
    CHECK( warnings.find( "Refusing to delete local monster after failed horde handoff" ) ==
           std::string::npos );
    CHECK( get_creature_tracker().find( absolute ) == nullptr );
    overmap *owner = overmap_buffer.get_existing( project_to<coords::om>( absolute ).xy() );
    REQUIRE( owner != nullptr );
    const auto local = project_remain<coords::om>( absolute ).remainder_tripoint;
    const auto owners = owner->entities_at( local );
    REQUIRE( owners.size() == 2 );
    bool zombie_saved = false;
    bool stalker_saved = false;
    for( const horde_entity *entity : owners ) {
        if( entity->monster_data && entity->get_type()->id == mtype_id( "mon_zombie" ) ) {
            zombie_saved = entity->monster_data->get_hp() == 37;
        } else if( entity->monster_data && entity->monster_data->is_caol_predator() ) {
            stalker_saved = entity->monster_data->predator_state().actor_id == actor_id &&
                            entity->monster_data->get_hp() == stalker_hp;
        }
    }
    CHECK( zombie_saved );
    CHECK( stalker_saved );
    clear_overmaps();
}

TEST_CASE( "ordinary horde migrations do not share a newly occupied destination",
           "[monster][hordes][handoff_collision]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero + 100_turns;
    clear_overmaps();
    clear_map_and_put_player_underground();
    const tripoint_abs_ms destination = get_map().get_abs( tripoint_bub_ms( -24, 66, 0 ) );
    const tripoint_abs_ms first_pos = destination + point( -1, 0 );
    const tripoint_abs_ms second_pos = destination + point( 1, 0 );
    const point_abs_om om_position = project_to<coords::om>( destination ).xy();
    REQUIRE( project_to<coords::om>( first_pos ).xy() == om_position );
    REQUIRE( project_to<coords::om>( second_pos ).xy() == om_position );
    overmap &owner = overmap_buffer.get( om_position );
    monster first( mtype_id( "mon_zombie" ) );
    monster second( mtype_id( "mon_zombie" ) );
    first.set_pos_abs_only( first_pos );
    second.set_pos_abs_only( second_pos );
    first.set_hp( 31 );
    second.set_hp( 47 );
    first.add_item( item( itype_id( "rock" ) ) );
    second.add_item( item( itype_id( "rock" ) ) );
    first.wander_to( destination, 100 );
    second.wander_to( destination, 100 );
    const auto first_inserted = owner.hordes.spawn_entity( first_pos, first );
    REQUIRE( first_inserted );
    REQUIRE( ( *first_inserted )->second.monster_data->inv.size() == 1 );
    const auto first_uid = ( *first_inserted )->second.monster_data->inv.front().uid().get_value();
    const auto second_inserted = owner.hordes.spawn_entity( second_pos, second );
    REQUIRE( second_inserted );
    REQUIRE( ( *second_inserted )->second.monster_data->inv.size() == 1 );
    const auto second_uid = ( *second_inserted )->second.monster_data->inv.front().uid().get_value();
    REQUIRE( first_uid > 0 );
    REQUIRE( second_uid > 0 );
    REQUIRE( first_uid != second_uid );
    for( const tripoint_abs_ms &source : { first_pos, second_pos } ) {
        for( const tripoint_abs_ms &candidate : squares_closer_to( source, destination ) ) {
            overmap_buffer.set_passable( candidate, candidate == destination );
        }
    }
    overmap_buffer.set_passable( destination, true );
    overmap_buffer.move_hordes();
    overmap *const after = overmap_buffer.get_existing( om_position );
    REQUIRE( after != nullptr );
    const auto at_destination = after->entities_at( project_remain<coords::om>(
                                    destination ).remainder_tripoint );
    CHECK( at_destination.size() == 1 );
    std::set<int> health;
    int accounted = 0;
    for( const auto &entry : after->horde_entities() ) {
        if( entry.second->monster_data && entry.second->get_type()->id == mtype_id( "mon_zombie" ) &&
            ( entry.first == first_pos || entry.first == second_pos || entry.first == destination ) ) {
            health.insert( entry.second->monster_data->get_hp() );
            REQUIRE( entry.second->monster_data->inv.size() == 1 );
            CHECK( entry.second->monster_data->inv.front().uid().get_value() ==
                   ( entry.second->monster_data->get_hp() == 31 ? first_uid : second_uid ) );
            ++accounted;
        }
    }
    CHECK( accounted == 2 );
    CHECK( ( health == std::set<int>{ 31, 47 } ) );
    REQUIRE( at_destination.size() == 1 );
    horde_entity *winner = at_destination.front();
    const tripoint_abs_ms next = destination + point( 0, 1 );
    winner->destination = next;
    winner->tracking_intensity = 100;
    after->hordes.refresh_entity_bucket( destination, winner );
    overmap_buffer.set_passable( next, true );
    for( int turn = 0; turn < 2; ++turn ) {
        calendar::turn += 1_turns;
        overmap_buffer.move_hordes();
    }
    overmap *const retried = overmap_buffer.get_existing( om_position );
    REQUIRE( retried != nullptr );
    const auto destination_after = retried->entities_at( project_remain<coords::om>(
                                       destination ).remainder_tripoint );
    const auto next_after = retried->entities_at( project_remain<coords::om>(
                                next ).remainder_tripoint );
    CHECK( destination_after.size() == 1 );
    CHECK( next_after.size() == 1 );
    std::set<int> after_health;
    for( const horde_entity *entity : destination_after ) {
        REQUIRE( entity->monster_data );
        after_health.insert( entity->monster_data->get_hp() );
        REQUIRE( entity->monster_data->inv.size() == 1 );
        CHECK( entity->monster_data->inv.front().uid().get_value() ==
               ( entity->monster_data->get_hp() == 31 ? first_uid : second_uid ) );
    }
    for( const horde_entity *entity : next_after ) {
        REQUIRE( entity->monster_data );
        after_health.insert( entity->monster_data->get_hp() );
        REQUIRE( entity->monster_data->inv.size() == 1 );
        CHECK( entity->monster_data->inv.front().uid().get_value() ==
               ( entity->monster_data->get_hp() == 31 ? first_uid : second_uid ) );
    }
    CHECK( ( after_health == std::set<int>{ 31, 47 } ) );
    clear_overmaps();
}

TEST_CASE( "coincident abstract owners both receive a sound and reload",
           "[monster][hordes][handoff_collision]" )
{
    clear_overmaps();
    clear_map_and_put_player_underground();
    const tripoint_abs_ms position = get_map().get_abs( tripoint_bub_ms( 65, 65, 0 ) );
    const point_abs_om om_position = project_to<coords::om>( position ).xy();
    overmap &owner = overmap_buffer.get( om_position );
    monster first( mtype_id( "mon_zombie" ) );
    monster second( mtype_id( "mon_zombie" ) );
    first.set_pos_abs_only( position );
    second.set_pos_abs_only( position );
    first.set_hp( 31 );
    second.set_hp( 47 );
    REQUIRE( owner.hordes.spawn_entity( position, first, true ) );
    REQUIRE( owner.hordes.spawn_entity( position, second, true ) );
    const auto local = project_remain<coords::om>( position ).remainder_tripoint;
    REQUIRE( owner.entities_at( local ).size() == 2 );
    const horde_entity lightweight( mtype_id( "mon_zombie" ) );
    const horde_entity full_payload( first );
    CHECK_FALSE( owner.hordes.can_accept_entity( position, lightweight ) );
    CHECK_FALSE( owner.hordes.can_accept_entity( position, full_payload ) );
    CHECK( owner.hordes.can_accept_entity( position, lightweight, true ) );
    CHECK( owner.hordes.can_accept_entity( position, full_payload, true ) );

    owner.hordes.signal_entities( position + point( 2, 0 ), 10 );
    int active = 0;
    for( const auto &entry : owner.hordes.get_view( horde_map_flavors::active ) ) {
        if( entry.first == position ) {
            CHECK( entry.second.tracking_intensity > 0 );
            ++active;
        }
    }
    CHECK( active == 2 );
    const tripoint_abs_ms alert_destination = position + point( 3, 0 );
    overmap_buffer.alert_entity( position, alert_destination, 200 );
    for( const horde_entity *entity : owner.entities_at( local ) ) {
        CHECK( entity->destination == alert_destination );
        CHECK( entity->tracking_intensity == 200 );
    }
    std::ostringstream saved;
    owner.serialize( saved );
    auto restored = std::make_unique<overmap>( om_position );
    std::istringstream input( saved.str() );
    restored->unserialize( input );
    const auto entries = restored->entities_at( local );
    REQUIRE( entries.size() == 2 );
    std::set<int> health;
    for( const horde_entity *entity : entries ) {
        REQUIRE( entity->monster_data != nullptr );
        health.insert( entity->monster_data->get_hp() );
        CHECK( entity->tracking_intensity > 0 );
    }
    CHECK( ( health == std::set<int>{ 31, 47 } ) );
    clear_overmaps();
}

TEST_CASE( "predator blocked cross overmap route retains the exact abstract owner",
           "[monster][hordes][predator]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;
    clear_overmaps();
    clear_map_and_put_player_underground();

    // Keep this pair well outside the reality bubble so overmap::move_hordes
    // takes its cross-bucket transfer path rather than local materialization.
    const point_abs_om source_om_pos = project_to<coords::om>(
                                           get_player_character().pos_abs() ).xy();
    const point_abs_om destination_om_pos = source_om_pos + point::east;
    overmap_buffer.get( source_om_pos );
    overmap_buffer.get( destination_om_pos );
    // Loading the adjacent map may rehash the buffer's owner map.  Reacquire
    // both pointers before populating either horde map.
    overmap *source_om = overmap_buffer.get_existing( source_om_pos );
    overmap *destination_om = overmap_buffer.get_existing( destination_om_pos );
    REQUIRE( source_om != nullptr );
    REQUIRE( destination_om != nullptr );
    const tripoint_abs_ms source = project_combine( source_om_pos,
                                   tripoint_om_ms( OMAPX * 2 * SEEX - 1, 12 * SEEX, 0 ) );
    const tripoint_abs_ms destination = source + point_rel_ms( 1, 0 );
    REQUIRE( project_to<coords::om>( destination ).xy() == destination_om_pos );
    point_abs_om transfer_destination_om;
    tripoint_om_sm ignored_transfer_sm;
    std::tie( transfer_destination_om, ignored_transfer_sm ) = project_remain<coords::om>(
                project_to<coords::sm>( destination ) );
    REQUIRE( transfer_destination_om == destination_om_pos );
    REQUIRE( overmap_buffer.get_existing( transfer_destination_om ) == destination_om );
    REQUIRE_FALSE( get_map().inbounds( destination ) );
    for( const tripoint_abs_ms &candidate : squares_closer_to( source, destination ) ) {
        overmap_buffer.set_passable( candidate, candidate == destination );
    }
    overmap_buffer.set_passable( destination, true );

    point_abs_om ignored_om;
    tripoint_om_ms source_local;
    std::tie( ignored_om, source_local ) = project_remain<coords::om>( source );

    for( const mtype_id &type : {
             mtype_id( "mon_writhing_stalker" ),
             mtype_id( "mon_zombie_rider" )
         } ) {
        monster original( type );
        original.set_moves( 47 );
        original.set_dest( destination );
        REQUIRE( source_om->hordes.spawn_entity( source, original ) );
        horde_entity *retained = source_om->entity_at( source_local );
        REQUIRE( retained != nullptr );
        retained->tracking_intensity = 9;
        retained->destination = destination;
        retained->moves = 47;
        retained->ensure_predator_payload( source );
        REQUIRE( retained->monster_data != nullptr );
        REQUIRE( retained->get_type()->id == type );
        REQUIRE( retained->monster_data->is_caol_predator() );
        // This exercises transport only.  Keep the species intent stamp at
        // this scheduler turn so it does not replace our cross-OMap target
        // with an unrelated native waypoint before candidate selection.
        retained->monster_data->predator_state().last_advanced_turn = to_turn<int>( calendar::turn );
        const std::string actor_id = retained->monster_data->predator_state().actor_id;
        const std::uint64_t epoch = retained->monster_data->predator_state().handoff_epoch;

        // The destination rejects the transfer for its occupied key, not for
        // a duplicate predator ID.  Thus there must remain exactly one owner
        // of this identity after rollback.
        REQUIRE( destination_om->hordes.spawn_entity( destination, mon_test_zombie ) );
        point_abs_om ignored_destination_om;
        tripoint_om_ms destination_local;
        std::tie( ignored_destination_om, destination_local ) = project_remain<coords::om>( destination );
        horde_entity *destination_blocker = destination_om->entity_at( destination_local );
        REQUIRE( destination_blocker != nullptr );
        destination_blocker->tracking_intensity = 0;
        destination_blocker->moves = 0;
        // overmap::passable rejects an occupied horde key before the
        // cross-overmap transaction can be created.  This is deliberately a
        // blocked-route control, not a claim that can_accept is reached.
        REQUIRE_FALSE( overmap_buffer.passable( destination ) );
        REQUIRE_FALSE( destination_om->hordes.can_accept_entity( destination, *retained ) );
        overmap_buffer.move_hordes();

        // move_hordes may load adjacent OMaps and rehash the buffer's owner
        // map, so reacquire both OMaps rather than retaining their old refs.
        overmap *const source_after = overmap_buffer.get_existing( source_om_pos );
        overmap *const destination_after = overmap_buffer.get_existing( destination_om_pos );
        REQUIRE( source_after != nullptr );
        REQUIRE( destination_after != nullptr );
        retained = source_after->entity_at( source_local );
        horde_entity *destination_entry = overmap_buffer.entity_at( destination );
        REQUIRE( destination_entry != nullptr );
        REQUIRE( retained != nullptr );
        REQUIRE( retained->monster_data != nullptr );
        CHECK( retained->tracking_intensity == 9 );
        CHECK( retained->destination == destination );
        CHECK( retained->moves == 47 );
        CHECK( retained->monster_data->pos_abs() == source );
        CHECK( retained->monster_data->predator_state().actor_id == actor_id );
        CHECK( retained->monster_data->predator_state().handoff_epoch == epoch );
        int predator_owner_count = 0;
        for( horde_map *const hordes : {
                 &source_after->hordes, &destination_after->hordes
             } ) {
            for( std::pair<const tripoint_abs_ms, horde_entity> &entry : hordes->get_view(
                     horde_map_flavors::active | horde_map_flavors::idle |
                     horde_map_flavors::dormant | horde_map_flavors::immobile ) ) {
                if( entry.second.monster_data && entry.second.monster_data->is_caol_predator() &&
                    entry.second.monster_data->predator_state().actor_id == actor_id ) {
                    ++predator_owner_count;
                }
            }
        }
        CHECK( predator_owner_count == 1 );

        source_after->hordes.clear();
        destination_after->hordes.clear();
        calendar::turn += 1_turns;
    }
}

TEST_CASE( "predator duplicate cross overmap handoff retains source authority",
           "[monster][hordes][predator]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;
    clear_overmaps();
    clear_map_and_put_player_underground();

    const point_abs_om source_om_pos = project_to<coords::om>(
                                           get_player_character().pos_abs() ).xy();
    const point_abs_om destination_om_pos = source_om_pos + point::east;
    overmap_buffer.get( source_om_pos );
    overmap_buffer.get( destination_om_pos );
    overmap *source_om = overmap_buffer.get_existing( source_om_pos );
    overmap *destination_om = overmap_buffer.get_existing( destination_om_pos );
    REQUIRE( source_om != nullptr );
    REQUIRE( destination_om != nullptr );
    const tripoint_abs_ms source = project_combine( source_om_pos,
                                   tripoint_om_ms( OMAPX * 2 * SEEX - 1, 14 * SEEX, 0 ) );
    const auto old_avatar = get_avatar().pos_abs();
    on_out_of_scope restore_avatar( [&]() { get_avatar().setpos( old_avatar, false ); } );
    get_avatar().setpos( project_to<coords::ms>( project_to<coords::omt>( source ) - point( 39, 0 ) ), false );
    const tripoint_abs_ms destination = source + point_rel_ms( 1, 0 );
    const tripoint_abs_ms stale_destination_copy = destination + point_rel_ms( 0, 1 );
    REQUIRE_FALSE( get_map().inbounds( destination ) );
    for( const tripoint_abs_ms &candidate : squares_closer_to( source, destination ) ) {
        overmap_buffer.set_passable( candidate, candidate == destination );
    }
    overmap_buffer.set_passable( destination, true );

    point_abs_om ignored_om;
    tripoint_om_ms source_local;
    std::tie( ignored_om, source_local ) = project_remain<coords::om>( source );
    point_abs_om ignored_destination_om;
    tripoint_om_ms destination_local;
    std::tie( ignored_destination_om, destination_local ) = project_remain<coords::om>( destination );
    for( const mtype_id &type : {
             mtype_id( "mon_writhing_stalker" ),
             mtype_id( "mon_zombie_rider" )
         } ) {
        monster original( type );
        original.set_moves( 47 );
        original.set_dest( destination );
        REQUIRE( source_om->hordes.spawn_entity( source, original ) );
        horde_entity *retained = source_om->entity_at( source_local );
        REQUIRE( retained != nullptr );
        retained->tracking_intensity = 9;
        retained->destination = destination;
        retained->moves = 47;
        retained->ensure_predator_payload( source );
        REQUIRE( retained->monster_data != nullptr );
        retained->monster_data->predator_state().last_advanced_turn = to_turn<int>( calendar::turn );
        retained->monster_data->predator_state().handoff_epoch = 5;
        const std::string actor_id = retained->monster_data->predator_state().actor_id;

        // Authenticate the real source before adding its deliberately stale
        // shadow, then earn one actual eligible scheduler interval. Starting
        // at world0/last_processed0 alone never attempts the first negative.
        source_om->hordes.expire_light_interest( calendar::turn );
        calendar::turn += 1_turns;
        retained->monster_data->predator_state().last_advanced_turn = to_turn<int>( calendar::turn );

        // This is deliberately at a different free key: candidate admission
        // succeeds for destination, while map-local ID ownership rejects the
        // outbound handoff in the post-extraction transfer phase.
        monster stale_copy( *retained->monster_data );
        stale_copy.predator_state().handoff_epoch = 4;
        REQUIRE( destination_om->hordes.spawn_entity( stale_destination_copy, stale_copy ) );
        tripoint_om_ms stale_local;
        std::tie( ignored_destination_om,
                  stale_local ) = project_remain<coords::om>( stale_destination_copy );
        REQUIRE( stale_local != destination_local );
        horde_entity *stale = destination_om->entity_at( stale_local );
        REQUIRE( stale != nullptr );
        REQUIRE( stale->monster_data != nullptr );
        REQUIRE( stale->monster_data->predator_state().actor_id == actor_id );
        REQUIRE( stale->monster_data->predator_state().handoff_epoch == 4 );
        // The target is free.  With the same actor at a distinct destination
        // key, the only can_accept_entity rejection path is the identity
        // scan above its positional-collision fallback.
        REQUIRE( destination_om->entity_at( destination_local ) == nullptr );
        stale->tracking_intensity = 0;
        stale->moves = 0;
        REQUIRE( overmap_buffer.passable( destination ) );
        REQUIRE_FALSE( destination_om->hordes.can_accept_entity( destination, *retained ) );

        overmap_buffer.move_hordes();
        overmap *const source_after = overmap_buffer.get_existing( source_om_pos );
        overmap *const destination_after = overmap_buffer.get_existing( destination_om_pos );
        REQUIRE( source_after != nullptr );
        REQUIRE( destination_after != nullptr );
        retained = source_after->entity_at( source_local );
        REQUIRE( retained != nullptr );
        REQUIRE( retained->monster_data != nullptr );
        horde_entity *const stale_after = destination_after->entity_at( stale_local );
        REQUIRE( stale_after != nullptr );
        REQUIRE( stale_after->monster_data != nullptr );
        CHECK( destination_after->entity_at( destination_local ) == nullptr );
        CHECK( retained->destination == destination );
        CHECK( retained->tracking_intensity == 9 );
        CHECK( retained->moves == 47 );
        CHECK( retained->monster_data->pos_abs() == source );
        CHECK( retained->monster_data->predator_state().actor_id == actor_id );
        CHECK( retained->monster_data->predator_state().handoff_epoch == 5 );
        CHECK( retained->last_processed == calendar::turn );
        CHECK( stale_after->monster_data->pos_abs() == stale_destination_copy );
        CHECK( stale_after->monster_data->predator_state().actor_id == actor_id );
        CHECK( stale_after->monster_data->predator_state().handoff_epoch == 4 );

        int authoritative_owner_count = 0;
        for( horde_map *const hordes : {
                 &source_after->hordes, &destination_after->hordes
             } ) {
            for( std::pair<const tripoint_abs_ms, horde_entity> &entry : hordes->get_view(
                     horde_map_flavors::active | horde_map_flavors::idle |
                     horde_map_flavors::dormant | horde_map_flavors::immobile ) ) {
                if( entry.second.monster_data && entry.second.monster_data->is_caol_predator() &&
                    entry.second.monster_data->predator_state().actor_id == actor_id &&
                    entry.second.monster_data->predator_state().handoff_epoch == 5 ) {
                    ++authoritative_owner_count;
                }
            }
        }
        CHECK( authoritative_owner_count == 1 );

        // The scheduler guard prevents a second debit/delivery on this turn.
        overmap_buffer.move_hordes();
        retained = source_after->entity_at( source_local );
        REQUIRE( retained != nullptr );
        CHECK( retained->tracking_intensity == 9 );
        CHECK( retained->moves == 47 );
        CHECK( retained->monster_data->predator_state().handoff_epoch == 5 );

        source_after->hordes.clear();
        destination_after->hordes.clear();
        calendar::turn += 1_turns;
    }
}

TEST_CASE( "predator missing adjacent overmap retains the exact abstract owner",
           "[monster][hordes][predator]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;
    clear_overmaps();
    clear_map_and_put_player_underground();

    const point_abs_om unloaded_om_pos = project_to<coords::om>(
            get_player_character().pos_abs() ).xy() + point( 20, 20 );
    const tripoint_abs_ms candidate = project_combine( unloaded_om_pos,
                                      tripoint_om_ms( 0, 0, 0 ) );

    // Candidate admission is the gate before a horde node can be extracted
    // for migration.  An unloaded neighbor must stay absent: probing it and
    // even trying to mark it passable cannot generate an unowned destination.
    REQUIRE( overmap_buffer.get_existing( unloaded_om_pos ) == nullptr );
    CHECK_FALSE( overmap_buffer.passable( candidate ) );
    overmap_buffer.set_passable( candidate, true );
    CHECK( overmap_buffer.get_existing( unloaded_om_pos ) == nullptr );
    CHECK_FALSE( overmap_buffer.passable( candidate ) );
}

TEST_CASE( "predator submap-load handoff rejects an existing local owner",
           "[monster][hordes][predator]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;

    for( const mtype_id &type : {
             mtype_id( "mon_writhing_stalker" ),
             mtype_id( "mon_zombie_rider" )
         } ) {
        clear_overmaps();
        clear_map_and_put_player_underground();
        map &here = get_map();
        const tripoint_bub_ms local( 24, 66, 0 );
        const tripoint_abs_ms position = here.get_abs( local );
        overmap_buffer.spawn_monster( position, type );
        horde_entity *retained = overmap_buffer.entity_at( position );
        REQUIRE( retained != nullptr );
        retained->moves = 57;
        retained->tracking_intensity = 9;
        retained->destination = position + point_rel_ms( 4, 0 );
        retained->ensure_predator_payload( position );
        REQUIRE( retained->monster_data != nullptr );
        const std::string actor_id = retained->monster_data->predator_state().actor_id;
        const std::uint64_t epoch = retained->monster_data->predator_state().handoff_epoch;

        monster *live_owner = g->place_critter_at(
                                  make_shared_fast<monster>( *retained->monster_data ), local + point( 3, 0 ) );
        REQUIRE( live_owner != nullptr );
        REQUIRE( live_owner->predator_state().actor_id == actor_id );
        REQUIRE( g->is_empty( local ) );
        CHECK( g->has_loaded_handoff_actor( actor_id ) );

        // This is the independent submap-load abstract->local entrypoint.
        // It extracts the horde node first, so a duplicate local owner must
        // cause a reinsertion with no altered payload, budget, or epoch.
        overmap_buffer.spawn_monster( project_to<coords::sm>( position ), false );

        retained = overmap_buffer.entity_at( position );
        REQUIRE( retained != nullptr );
        REQUIRE( retained->monster_data != nullptr );
        CHECK( retained->moves == 57 );
        CHECK( retained->tracking_intensity == 9 );
        CHECK( retained->destination == position + point_rel_ms( 4, 0 ) );
        CHECK( retained->monster_data->pos_abs() == position );
        CHECK( retained->monster_data->predator_state().actor_id == actor_id );
        CHECK( retained->monster_data->predator_state().handoff_epoch == epoch );
        CHECK( live_owner->predator_state().actor_id == actor_id );
        g->remove_zombie( *live_owner );
        CHECK_FALSE( g->has_loaded_handoff_actor( actor_id ) );

        // Releasing that loaded identity permits the same retained source to
        // take the existing native placement/epoch transaction exactly once.
        overmap_buffer.spawn_monster( project_to<coords::sm>( position ), false );
        CHECK( overmap_buffer.entity_at( position ) == nullptr );
        monster *placed = get_creature_tracker().creature_at<monster>( local );
        REQUIRE( placed != nullptr );
        CHECK( placed->handoff_actor_id() == actor_id );
        CHECK( placed->predator_state().handoff_epoch == epoch + 1 );
        CHECK( g->has_loaded_handoff_actor( actor_id ) );
        g->remove_zombie( *placed );
    }
}

TEST_CASE( "predator local abstract local transfer retains its authoritative payload",
           "[monster][hordes][predator][persistence]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero + 40_turns;

    for( const mtype_id &type : {
             mtype_id( "mon_writhing_stalker" ),
             mtype_id( "mon_zombie_rider" )
         } ) {
        clear_overmaps();
        clear_map_and_put_player_underground();
        map &here = get_map();
        const tripoint_bub_ms local_position( 30, 66, 0 );
        const tripoint_abs_ms position = here.get_abs( local_position );
        const tripoint_abs_ms destination = position + point_rel_ms( 5, 0 );
        const tripoint_abs_ms observed = position + point_rel_ms( 2, 3 );
        const tripoint_abs_sm submap = project_to<coords::sm>( position );

        monster *live = g->place_critter_at( type, local_position );
        REQUIRE( live != nullptr );
        live->set_hp( 83 );
        live->set_moves( 47 );
        live->wander_to( destination, 9 );
        live->add_item( item( itype_id( "rock" ) ) );
        live->ammo[itype_id( "zombie_rider_tainted_bone_arrow" )] = 0;
        predator_lifecycle_state &life = live->predator_state();
        life.handoff_epoch = 7;
        life.last_advanced_turn = to_turn<int>( calendar::turn ) - 1;
        const std::string actor_id = life.actor_id;

        if( type == mtype_id( "mon_writhing_stalker" ) ) {
            writhing_stalker::persistent_state &state = live->writhing_stalker_state();
            state.phase = writhing_stalker::lifecycle_phase::cooldown;
            state.last_observed_position = observed;
            state.has_last_observed_position = true;
            state.committed_waypoint = destination;
            state.has_committed_waypoint = true;
            state.cooldown_until_turn = to_turn<int>( calendar::turn ) + 20;
        } else {
            zombie_rider_overmap_ai::rider_pursuit_state &state =
                live->zombie_rider_pursuit_state();
            state.observe( 42, observed, to_turn<int>( calendar::turn ) - 1 );
            state.movement_waypoint = destination;
            state.has_movement_waypoint = true;
        }

        g->despawn_monster( *live );
        horde_entity *abstract = overmap_buffer.entity_at( position );
        REQUIRE( abstract != nullptr );
        REQUIRE( abstract->monster_data != nullptr );
        CHECK( abstract->monster_data->predator_state().actor_id == actor_id );
        CHECK( abstract->monster_data->predator_state().handoff_epoch == 8 );
        CHECK( abstract->monster_data->pos_abs() == position );
        CHECK( abstract->monster_data->get_hp() == 83 );
        CHECK( abstract->monster_data->get_moves() == 47 );
        CHECK( abstract->destination == destination );
        CHECK( abstract->tracking_intensity == 9 );
        CHECK( abstract->monster_data->ammo[itype_id( "zombie_rider_tainted_bone_arrow" )] == 0 );
        REQUIRE( abstract->monster_data->inv.size() == 1 );
        CHECK( abstract->monster_data->inv.front().typeId() == itype_id( "rock" ) );

        overmap_buffer.spawn_monster( submap, false );
        monster *restored = get_creature_tracker().creature_at<monster>( position );
        REQUIRE( restored != nullptr );
        CHECK( overmap_buffer.entity_at( position ) == nullptr );
        CHECK( restored->predator_state().actor_id == actor_id );
        CHECK( restored->predator_state().handoff_epoch == 9 );
        CHECK( restored->predator_state().last_advanced_turn == to_turn<int>( calendar::turn ) );
        CHECK( restored->pos_abs() == position );
        CHECK( restored->get_hp() == 83 );
        CHECK( restored->get_moves() == 47 );
        CHECK( restored->wander_pos == destination );
        CHECK( restored->wandf == 9 );
        CHECK( restored->ammo[itype_id( "zombie_rider_tainted_bone_arrow" )] == 0 );
        REQUIRE( restored->inv.size() == 1 );
        CHECK( restored->inv.front().typeId() == itype_id( "rock" ) );

        if( type == mtype_id( "mon_writhing_stalker" ) ) {
            const writhing_stalker::persistent_state &state = restored->writhing_stalker_state();
            CHECK( state.phase == writhing_stalker::lifecycle_phase::cooldown );
            CHECK( state.has_last_observed_position );
            CHECK( state.last_observed_position == observed );
            CHECK( state.has_committed_waypoint );
            CHECK( state.committed_waypoint == destination );
            CHECK( state.cooldown_until_turn == to_turn<int>( calendar::turn ) + 20 );
        } else {
            const zombie_rider_overmap_ai::rider_pursuit_state &state =
                restored->zombie_rider_pursuit_state();
            CHECK( state.target_identity == 42 );
            CHECK( state.has_last_observed_position );
            CHECK( state.last_observed_position == observed );
            CHECK( state.has_movement_waypoint );
            CHECK( state.movement_waypoint == destination );
        }

        g->remove_zombie( *restored );
    }
}

TEST_CASE( "stalker pursuit abstract active-interval seam does not refresh frozen evidence",
           "[monster][hordes][predator][stalker_pursuit]" )
{
    clear_overmaps();
    clear_map_and_put_player_underground();
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    restore_on_out_of_scope restore_activity( overmap_buffer.global_state.predator_activity );
    calendar::turn = calendar::turn_zero + 100_turns;
    const auto position = get_map().get_abs( tripoint_bub_ms( 30, 66, 0 ) );
    monster source( mtype_id( "mon_writhing_stalker" ) );
    source.set_pos_abs_only( position );
    source.predator_state().handoff_epoch = 4;
    auto &original = source.writhing_stalker_state();
    original.advance_to( 90 );
    original.observe_target( 42, 1, position + point::east * 20, 90 );
    original.advance_to( 100 );
    original.begin_search();
    overmap &native_owner = overmap_buffer.get( project_to<coords::om>( position ).xy() );
    REQUIRE( native_owner.hordes.spawn_entity( position, source ) );
    horde_entity *const native_entry = overmap_buffer.entity_at( position );
    REQUIRE( native_entry );
    horde_entity &owner = *native_entry;
    REQUIRE( owner.monster_data );
    auto &state = owner.monster_data->writhing_stalker_state();
    const auto actor = owner.monster_data->predator_state().actor_id;
    const auto old_avatar = get_avatar().pos_abs();
    on_out_of_scope cleanup_owner( [&] {
        native_owner.release_monster_payload( position, actor );
        get_avatar().setpos( old_avatar, false );
    } );
    const int active = state.active_turns;
    const int search_start = state.search_started_active;
    const auto destination = owner.destination;
    REQUIRE( overmap_buffer.predator_activity_at( owner, position ) );
    REQUIRE( overmap_buffer.predator_activity_for( *owner.monster_data,
             predator_activation::representation::abstract, position ) );
    // Zero elapsed is not itself frozen eligibility. Put the actual owner
    // outside the native activation boundary for the frozen evidence check.
    get_avatar().setpos( project_to<coords::ms>( project_to<coords::omt>( position ) -
                        point( 41, 0 ) ), false );
    CHECK_FALSE( overmap_buffer.predator_activity_for( *owner.monster_data,
                 predator_activation::representation::abstract, position ) );
    const auto bytes = []( const monster &body ) {
        std::ostringstream out;
        { JsonOut json( out ); body.serialize( json ); }
        return out.str();
    };
    const auto frozen = bytes( *owner.monster_data );
    calendar::turn = calendar::turn_zero + 10000_turns;
    REQUIRE( owner.advance_predator_intent( position, 10000, 0 ) );
    CHECK( bytes( *owner.monster_data ) == frozen );
    CHECK( state.active_turns == active );
    CHECK( state.search_started_active == search_start );
    CHECK( state.evidence_turn == 90 );
    CHECK( state.familiar[0].last_seen_world == 90 );
    CHECK( owner.destination == destination );
    CHECK( owner.monster_data->predator_state().actor_id == actor );
    CHECK( owner.monster_data->predator_state().handoff_epoch == 4 );
    // The explicit executor interval is not authority to invent frozen
    // backlog. Resume at zero credit, then earn the positive interval through
    // the same native clock query.
    get_avatar().setpos( project_to<coords::ms>( project_to<coords::omt>( position ) -
                        point( 40, 0 ) ), false );
    REQUIRE( overmap_buffer.predator_activity_for( *owner.monster_data,
             predator_activation::representation::abstract, position ) );
    // Now eligible, the same zero-credit native opportunity may project the
    // existing search. This is distinct from the actual frozen refusal above.
    const auto moves = owner.monster_data->get_moves();
    REQUIRE( owner.advance_predator_intent( position, 10000, 0 ) );
    CHECK( state.has_committed_waypoint );
    CHECK( owner.destination == state.committed_waypoint );
    CHECK( owner.destination != destination );
    CHECK( state.active_turns == active );
    CHECK( state.search_started_active == search_start );
    CHECK( state.evidence_turn == 90 );
    CHECK( state.searched_positions == 0 );
    CHECK( owner.monster_data->predator_state().activity_active_turns == 0 );
    CHECK( owner.monster_data->get_moves() == moves );
    CHECK( owner.monster_data->pos_abs() == position );
    const auto projected = owner.destination;
    REQUIRE( owner.advance_predator_intent( position, 10000, 0 ) );
    CHECK( owner.destination == projected );
    CHECK( state.active_turns == active );
    CHECK( owner.monster_data->get_moves() == moves );
    calendar::turn += 1_turns;
    REQUIRE( overmap_buffer.predator_activity_for( *owner.monster_data,
             predator_activation::representation::abstract, position ) );
    REQUIRE( owner.advance_predator_intent( position, 10001, 1 ) );
    CHECK( state.active_turns == active + 1 );
    CHECK( state.evidence_turn == 90 );
    CHECK( state.searched_positions == 0 );
    REQUIRE( owner.advance_predator_intent( position, 10001, 100 ) );
    CHECK( state.active_turns == active + 1 );
}

TEST_CASE( "predator repeated production handoffs survive a save reload",
           "[monster][hordes][predator][persistence]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero + 60_turns;

    for( const mtype_id &type : {
             mtype_id( "mon_writhing_stalker" ),
             mtype_id( "mon_zombie_rider" )
         } ) {
        clear_overmaps();
        clear_map_and_put_player_underground();
        map &here = get_map();
        const tripoint_bub_ms local_position( 30, 66, 0 );
        const tripoint_bub_ms ordinary_local_position( 31, 66, 0 );
        const tripoint_abs_ms position = here.get_abs( local_position );
        const tripoint_abs_ms ordinary_position = here.get_abs( ordinary_local_position );
        const tripoint_abs_ms destination = position + point_rel_ms( 5, 0 );
        const tripoint_abs_ms observed = position + point_rel_ms( 2, 3 );
        const tripoint_abs_sm submap = project_to<coords::sm>( position );

        monster *live = g->place_critter_at( type, local_position );
        REQUIRE( live != nullptr );
        live->set_hp( 83 );
        live->set_moves( 47 );
        live->wander_to( destination, 9 );
        live->add_item( item( itype_id( "rock" ) ) );
        live->ammo[itype_id( "zombie_rider_tainted_bone_arrow" )] = 0;
        predator_lifecycle_state &life = live->predator_state();
        life.handoff_epoch = 30;
        life.last_advanced_turn = to_turn<int>( calendar::turn ) - 1;
        const std::string actor_id = life.actor_id;
        std::string pursuit_before;

        if( type == mtype_id( "mon_writhing_stalker" ) ) {
            writhing_stalker::persistent_state &state = live->writhing_stalker_state();
            const int now = to_turn<int>( calendar::turn );
            // Physical sensing is covered separately. Seed two acquisition
            // inputs here to test production ownership/save callers.
            state.advance_to( now - 20 );
            state.observe_target( 42, 1, observed + point::south, now - 20 );
            state.advance_to( now - 10 );
            state.observe_target( 42, 1, observed, now - 10 );
            state.advance_to( now );
            state.finish_search();
            state.phase = writhing_stalker::lifecycle_phase::cooldown;
            state.last_observed_position = observed;
            state.has_last_observed_position = true;
            state.committed_waypoint = destination;
            state.has_committed_waypoint = true;
            state.cooldown_until_turn = to_turn<int>( calendar::turn ) + 20;
            std::ostringstream memory;
            { JsonOut json( memory ); state.serialize( json ); }
            pursuit_before = memory.str();
        } else {
            zombie_rider_overmap_ai::rider_pursuit_state &state =
                live->zombie_rider_pursuit_state();
            state.observe( 42, observed, to_turn<int>( calendar::turn ) - 1 );
            state.movement_waypoint = destination;
            state.has_movement_waypoint = true;
            life.band_reference = "repeated-handoff-band";
            life.band_revision_cache = 12;
        }

        // The production caller commits the first local-to-abstract transfer.
        g->despawn_monster( *live );
        horde_entity *abstract = overmap_buffer.entity_at( position );
        REQUIRE( abstract != nullptr );
        REQUIRE( abstract->monster_data != nullptr );
        CHECK( abstract->monster_data->predator_state().actor_id == actor_id );
        CHECK( abstract->monster_data->predator_state().handoff_epoch == 31 );

        // A failed exact materialization must preserve this same abstract owner
        // for a later real caller, without consuming a handoff epoch.
        monster *blocker = g->place_critter_at( mon_test_zombie, local_position );
        REQUIRE( blocker != nullptr );
        overmap_buffer.spawn_monster( submap, false );
        abstract = overmap_buffer.entity_at( position );
        REQUIRE( abstract != nullptr );
        REQUIRE( abstract->monster_data != nullptr );
        CHECK( abstract->monster_data->predator_state().actor_id == actor_id );
        CHECK( abstract->monster_data->predator_state().handoff_epoch == 31 );
        CHECK( abstract->monster_data->pos_abs() == position );
        g->remove_zombie( *blocker );

        // Persist the abstract owner through the normal game save/load route.
        REQUIRE( world_generator != nullptr );
        REQUIRE( world_generator->active_world != nullptr );
        const std::string world_name = world_generator->active_world->world_name;
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world_name ) );

        // Loading a save whose abstract predator is in the active bubble
        // invokes the normal submap-load materializer.  It is a real
        // abstract-to-local crossing, rather than a retained abstract node.
        monster *restored = get_creature_tracker().creature_at<monster>( position );
        REQUIRE( restored != nullptr );
        CHECK( overmap_buffer.entity_at( position ) == nullptr );
        CHECK( restored->predator_state().actor_id == actor_id );
        CHECK( restored->predator_state().handoff_epoch == 32 );
        CHECK( restored->predator_state().last_advanced_turn == to_turn<int>( calendar::turn ) );
        CHECK( restored->pos_abs() == position );
        CHECK( restored->get_hp() == 83 );
        CHECK( restored->get_moves() == 47 );
        CHECK( restored->wander_pos == destination );
        CHECK( restored->wandf == 9 );
        CHECK( restored->ammo[itype_id( "zombie_rider_tainted_bone_arrow" )] == 0 );
        REQUIRE( restored->inv.size() == 1 );
        CHECK( restored->inv.front().typeId() == itype_id( "rock" ) );

        if( type == mtype_id( "mon_writhing_stalker" ) ) {
            const writhing_stalker::persistent_state &state = restored->writhing_stalker_state();
            CHECK( state.phase == writhing_stalker::lifecycle_phase::cooldown );
            CHECK( state.has_last_observed_position );
            CHECK( state.last_observed_position == observed );
            CHECK( state.has_committed_waypoint );
            CHECK( state.committed_waypoint == destination );
            std::ostringstream memory;
            { JsonOut json( memory ); state.serialize( json ); }
            CHECK( memory.str() == pursuit_before );
        } else {
            const zombie_rider_overmap_ai::rider_pursuit_state &state =
                restored->zombie_rider_pursuit_state();
            CHECK( state.target_identity == 42 );
            CHECK( state.has_last_observed_position );
            CHECK( state.last_observed_position == observed );
            CHECK( state.has_movement_waypoint );
            CHECK( state.movement_waypoint == destination );
            CHECK( restored->predator_state().band_reference == "repeated-handoff-band" );
            CHECK( restored->predator_state().band_revision_cache == 12 );
        }

        // Return the loaded owner to the abstract scheduler, let actual
        // abstract time pass, then materialize it through the buffer caller.
        g->despawn_monster( *restored );
        abstract = overmap_buffer.entity_at( position );
        REQUIRE( abstract != nullptr );
        REQUIRE( abstract->monster_data != nullptr );
        CHECK( abstract->monster_data->predator_state().actor_id == actor_id );
        CHECK( abstract->monster_data->predator_state().handoff_epoch == 33 );
        CHECK( abstract->monster_data->predator_state().last_advanced_turn ==
               to_turn<int>( calendar::turn ) );
        CHECK( abstract->monster_data->get_hp() == 83 );
        CHECK( abstract->monster_data->get_moves() == 47 );
        CHECK( abstract->destination == destination );
        CHECK( abstract->tracking_intensity == 9 );
        CHECK( abstract->monster_data->ammo[itype_id( "zombie_rider_tainted_bone_arrow" )] == 0 );

        calendar::turn += 6_turns;
        overmap_buffer.spawn_monster( submap, false );
        restored = get_creature_tracker().creature_at<monster>( position );
        REQUIRE( restored != nullptr );
        CHECK( overmap_buffer.entity_at( position ) == nullptr );
        CHECK( restored->predator_state().actor_id == actor_id );
        CHECK( restored->predator_state().handoff_epoch == 34 );
        CHECK( restored->predator_state().last_advanced_turn == to_turn<int>( calendar::turn ) );

        // A duplicate caller after success must not manufacture another owner.
        overmap_buffer.spawn_monster( submap, false );
        CHECK( overmap_buffer.entity_at( position ) == nullptr );
        monster *duplicate_check = get_creature_tracker().creature_at<monster>( position );
        REQUIRE( duplicate_check != nullptr );
        CHECK( duplicate_check->predator_state().actor_id == actor_id );

        // Complete a second local-to-abstract-to-local cycle after elapsed
        // abstract time, retaining the same durable identity and payload.
        g->despawn_monster( *restored );
        abstract = overmap_buffer.entity_at( position );
        REQUIRE( abstract != nullptr );
        REQUIRE( abstract->monster_data != nullptr );
        CHECK( abstract->monster_data->predator_state().handoff_epoch == 35 );
        calendar::turn += 4_turns;
        overmap_buffer.spawn_monster( submap, false );
        restored = get_creature_tracker().creature_at<monster>( position );
        REQUIRE( restored != nullptr );
        CHECK( restored->predator_state().actor_id == actor_id );
        CHECK( restored->predator_state().handoff_epoch == 36 );
        CHECK( restored->predator_state().last_advanced_turn == to_turn<int>( calendar::turn ) );
        // Materializing after elapsed abstract time invokes monster::on_load().
        // The exact owner/payload must survive, while ordinary regeneration is
        // still allowed to restore HP during that elapsed interval.
        CHECK( restored->get_hp() >= 83 );
        CHECK( restored->get_hp() <= restored->get_hp_max() );
        CHECK( restored->get_moves() == 47 );
        g->remove_zombie( *restored );

        // An ordinary local zombie retains its normal serialized monster
        // snapshot through this route, without acquiring predator identity or
        // lifecycle accounting.
        // Loading centers the bubble on the saved avatar. The original local
        // coordinate can now name unrelated, uncleared terrain; keep this
        // control bound to the same prepared physical square across reload.
        monster *ordinary = g->place_critter_at( mon_test_zombie,
                            get_map().get_bub( ordinary_position ) );
        REQUIRE( ordinary != nullptr );
        ordinary->set_hp( 71 );
        ordinary->set_moves( 29 );
        REQUIRE( ordinary->pos_abs() == ordinary_position );
        const tripoint_abs_sm ordinary_submap = project_to<coords::sm>( ordinary_position );
        g->despawn_monster( *ordinary );
        horde_entity *ordinary_abstract = overmap_buffer.entity_at( ordinary_position );
        REQUIRE( ordinary_abstract != nullptr );
        REQUIRE( ordinary_abstract->monster_data != nullptr );
        CHECK_FALSE( ordinary_abstract->monster_data->is_caol_predator() );
        CHECK( ordinary_abstract->monster_data->get_hp() == 71 );
        CHECK( ordinary_abstract->monster_data->get_moves() == 29 );
        CHECK( ordinary_abstract->moves == 29 );
        overmap_buffer.spawn_monster( ordinary_submap, false );
        monster *ordinary_restored = get_creature_tracker().creature_at<monster>( ordinary_position );
        REQUIRE( ordinary_restored != nullptr );
        CHECK( ordinary_restored->type->id == mon_test_zombie );
        CHECK( ordinary_restored->get_hp() == 71 );
        CHECK( ordinary_restored->get_moves() == 29 );
        g->remove_zombie( *ordinary_restored );
    }
}


TEST_CASE( "expired_horde_light_interest_is_consumed_by_the_ordinary_scheduler",
           "[monster][hordes][light]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero + 100_turns;
    clear_overmaps();
    clear_map_and_put_player_underground();
    map &m = get_map();
    // Match the established outside-bubble placement used by the ordinary
    // overmap movement tests, so this entry is owned by a loaded nearby OMap.
    const tripoint_abs_ms position = m.get_abs( { -12, 66, 0 } );
    const tripoint_abs_ms source = position + point_rel_ms( 24, 0 );
    const time_point observed = calendar::turn - 6_turns;
    const time_point expires = calendar::turn;
    horde_entity &initial = overmap_buffer.spawn_monster( position, mon_test_zombie );
    initial.destination = source;
    initial.tracking_intensity = 0;
    initial.light_source = source;
    initial.light_sample_id = "expired-light@100";
    initial.light_observed = observed;
    initial.light_expires = expires;
    initial.light_interest_strength = 4;
    const int initial_moves = initial.moves;
    // Use the production re-bucketing path; setting tracking fields alone
    // would leave this entry in the idle spatial map, which the scheduler
    // intentionally does not process.
    overmap_buffer.alert_entity( position, source, 4 );

    // The buffer selects nearby overmaps on its normal cadence.  Drive that
    // existing scheduler just as the neighboring horde-movement tests do;
    // no light-specific movement call is made here.
    horde_entity *expired = nullptr;
    for( int tick = 0; tick < 100; ++tick ) {
        overmap_buffer.move_hordes();
        expired = overmap_buffer.entity_at( position );
        if( expired != nullptr && expired->tracking_intensity == 0 ) {
            break;
        }
        calendar::turn += 1_turns;
    }

    REQUIRE( expired != nullptr );
    CHECK( expired->tracking_intensity == 0 );
    CHECK( expired->destination == source );
    CHECK( expired->light_sample_id == "expired-light@100" );
    CHECK( expired->light_observed == observed );
    CHECK( expired->light_expires == expires );
    CHECK( expired->moves == initial_moves );
    CHECK( expired->last_processed != calendar::turn );
}

TEST_CASE( "monster_can_navigate_from_overmap_to_reality_bubble_following_sound",
           "[monster][hordes][sound]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;
    clear_overmaps();
    // Remove interacting with the player as a complication.
    clear_map_and_put_player_underground();
    // Clear lingering sounds from queue.
    sounds::process_sounds();
    const tripoint_bub_ms destination{ 11 * 6, 11 * 6, 0 };
    // Place monster on the local overmap.monster_map just outside the reality bubble.
    map &m = get_map();
    tripoint_abs_ms entity_spawn_location( m.get_abs( { -12, 66, 0 } ) );
    horde_entity &test_mon_initial = overmap_buffer.spawn_monster( entity_spawn_location,
                                     mon_test_zombie );
    // Assert monster is not wandering
    REQUIRE( test_mon_initial.tracking_intensity == 0 );
    // Give the monster a goal location inside the bubble by making a loud noise.
    std::string test_sound( "test sound" );
    sound( destination, 200, sounds::sound_t::combat, test_sound );
    sounds::process_sounds();
    // Assert monster is wandering
    horde_entity *test_mon = overmap_buffer.entity_at( entity_spawn_location );
    REQUIRE( test_mon != nullptr );
    REQUIRE( test_mon->tracking_intensity > 0 );
    CAPTURE( test_mon->tracking_intensity );
    CAPTURE( test_mon->destination );
    tripoint_bub_ms actual_destination = m.get_bub( test_mon->destination );
    REQUIRE( rl_dist( actual_destination, destination ) <= 12 );
    // This reference will be invalidated once the monster spawns in the reality bubble,
    // don't access it again after calling move_hordes().
    // Process hordes and verify the monster appears on the reality bubble.
    int num_steps = 0;
    do {
        num_steps++;
        overmap_buffer.move_hordes();
        calendar::turn += 1_turns;
    } while( g->num_creatures() == 1 && num_steps < 100 );
    REQUIRE( g->num_creatures() > 1 );
    monster &local_test_monster = *g->all_monsters().items.front().lock();
    test_move_to_location( local_test_monster, actual_destination );
}

TEST_CASE( "monster_moved_to_overmap_after_map_shift", "[monster][hordes]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;
    clear_overmaps();
    clear_map_without_vision();
    map &here = get_map();
    // Place character in the central submap of map.
    tripoint_bub_ms player_start_pos{ 11 * 6, 11 * 6, 0 };
    get_player_character().setpos( here, player_start_pos );

    const tripoint_bub_ms destination{ 11 * 6, 11 * 6, 0 };
    const tripoint_abs_ms abs_destination = here.get_abs( destination );
    // Place monster on the left edge of the reality bubble.
    monster &test_monster = spawn_test_monster( "mon_test_zombie", { 0, 11 * 6, 0 } );
    // Give the monster a goal location targting the player.
    test_monster.set_dest( abs_destination );
    // Move player to right, shifting the map so the monster is no longer present.
    int num_steps = 0;
    while( g->num_creatures() != 1 && num_steps < 36 ) {
        ++num_steps;
        g->place_player( get_player_character().pos_bub() + point::east );
        for( monster &critter : g->all_monsters() ) {
            if( critter.type->id != mon_test_zombie ) {
                g->remove_zombie( critter );
            }
        }
    }
    // In case something goes wrong, just how far did we move?
    CAPTURE( num_steps );
    // Verify that we shifted the monster off the map.
    REQUIRE( g->num_creatures() == 1 );

    num_steps = 0;
    do {
        num_steps++;
        overmap_buffer.move_hordes();
        calendar::turn += 1_turns;
    } while( g->num_creatures() == 1 && num_steps < 100 );
    REQUIRE( g->num_creatures() > 1 );
    monster &local_test_monster = *g->all_monsters().items.front().lock();
    test_move_to_location( local_test_monster, here.get_bub( abs_destination ) );
}


TEST_CASE( "monster_cant_enter_reality_bubble_because_wall", "[monster][hordes]" )
{
    restore_on_out_of_scope restore_calendar_turn( calendar::turn );
    calendar::turn = calendar::turn_zero;
    clear_overmaps();
    // Remove interacting with the player as a complication.
    clear_map_and_put_player_underground();
    sounds::process_sounds();
    const tripoint_bub_ms destination{ 11 * 6, 11 * 6, 0 };
    // Place monster on the local overmap.monster_map just outside the reality bubble.
    map &m = get_map();
    overmap_buffer.spawn_monster( m.get_abs( { -24, 66, 0 } ), mon_test_zombie );
    // Give the monster a goal location inside the bubble by making a loud noise.
    std::string test_sound( "test sound" );
    sound( destination, 200, sounds::sound_t::combat, test_sound );
    sounds::process_sounds();
    // Put a wall between the monster and the overmap so they can't enter.
    const int wall_span = m.getmapsize() * SEEX * 2;
    for( int y = -wall_span; y <= wall_span; ++y ) {
        overmap_buffer.set_passable( m.get_abs( { -12, 66 + y, 0 } ), false );
    }
    // This reference will be invalidated once the monster spawns in the reality bubble,
    // don't access it again after calling move_hordes().
    // Process hordes and verify the monster doesn't make it onto the bubble.
    int step_attempts = 0;
    do {
        step_attempts++;
        overmap_buffer.move_hordes();
        calendar::turn += 1_turns;
    } while( g->num_creatures() == 1 && step_attempts < 100 );
    CAPTURE( step_attempts );
    REQUIRE( g->num_creatures() == 1 );
}

// The idea here is we wipe all the map data and place the player at world origin so that
// when we flatten the overmap area we will be using we don't have pre-existing mapgen outputs.
// EG the failure that led to this was the monster being placed in a lake,
// which prevented it from spawning since the target map space was "deep_water".
static void clear_area( const tripoint_abs_omt &start, const tripoint_abs_omt &end )
{
    // This has the side effect of placing the player at abs 0,0
    clear_overmaps();
    for( const tripoint_abs_omt &to_flatten : tripoint_range<tripoint_abs_omt>( start, end ) ) {
        overmap_buffer.ter_set( to_flatten, oter_field );
    }
}

static void walk_toward_monster_off_the_map( tripoint_abs_omt origin, point offset,
        point walk_direction, mtype_id id = mon_test_zombie )
{
    calendar::turn = calendar::start_of_game;
    tripoint_abs_ms monster_pos = project_to<coords::ms>( origin ) + walk_direction * 144 + offset;
    CAPTURE( monster_pos );

    map &here = get_map();
    Character &test_player = get_player_character();

    // Anywhere in the target omt is fine.
    g->place_player_overmap( origin );

    // Verify we don't try to spawn the monster on a "tainted" area of the map.
    REQUIRE( !here.inbounds( monster_pos ) );
    // Place monster in overmap::monster_map off the edge of the reality bubble.
    REQUIRE( nullptr == overmap_buffer.entity_at( monster_pos ) );
    REQUIRE( overmap_buffer.passable( monster_pos ) );
    overmap_buffer.spawn_monster( monster_pos, id );
    REQUIRE( nullptr != overmap_buffer.entity_at( monster_pos ) );

    // move player toward monster, triggering map shifts
    int num_steps = 0;
    while( !here.inbounds( monster_pos ) ) {
        ++num_steps;
        tripoint_bub_ms prev_loc = test_player.pos_bub();
        // Using game::place_player() instead of game::walk_move() to avoid
        // a bunch of things that can break the test.
        g->place_player( prev_loc + walk_direction );
        tripoint_bub_ms new_loc = test_player.pos_bub();
        CAPTURE( here.ter( prev_loc + walk_direction ) );
        CAPTURE( here.furn( prev_loc + walk_direction ) );
        REQUIRE( prev_loc != new_loc );
        CAPTURE( here.ter( here.get_bub( monster_pos ) ) );
        CAPTURE( here.furn( here.get_bub( monster_pos ) ) );
        if( num_steps % 24 == 0 ) {
            wipe_map_terrain();
        }
        for( monster &critter : g->all_monsters() ) {
            if( critter.type->id != id ) {
                critter.die( &here, nullptr );
            }
        }
        g->cleanup_dead();
    }

    // Retry materialization in case placement failed due to terrain.
    // The horde bucket can sit on a neighboring submap edge after repeated map
    // shifts, so wake the exact submap and its immediate neighbors instead of
    // relying on one edge-sensitive bucket lookup.
    wipe_map_terrain();
    const tripoint_abs_sm retry_submap = project_to<coords::sm>( monster_pos );
    for( int dx = -1; dx <= 1; ++dx ) {
        for( int dy = -1; dy <= 1; ++dy ) {
            overmap_buffer.spawn_monster( retry_submap + point( dx, dy ) );
        }
    }

    // place_critter_around() uses radius=1, so if the exact tile was blocked
    // during the map shift the monster may have materialized up to 1 tile away.
    // Search by type instead of exact position.
    tripoint_bub_ms expected_local = here.get_bub( monster_pos );
    CAPTURE( expected_local );
    CAPTURE( here.ter( expected_local ) );
    CAPTURE( here.furn( expected_local ) );
    CAPTURE( here.move_cost( expected_local ) );
    monster *tgt_monster = nullptr;
    for( monster &critter : g->all_monsters() ) {
        if( critter.type->id == id ) {
            tgt_monster = &critter;
            break;
        }
    }
    REQUIRE( tgt_monster != nullptr );
    tripoint_bub_ms actual_local = here.get_bub( tgt_monster->pos_abs() );
    CAPTURE( actual_local );
    CHECK( square_dist( actual_local, expected_local ) <= 1 );
    CHECK( nullptr == overmap_buffer.entity_at( monster_pos ) );
}

static void dormant_monsters_spawn_correctly( const tripoint_abs_omt &origin )
{
    walk_toward_monster_off_the_map( origin, point(), point::east, pseudo_dormant_mon_zombie_fat );

    uint64_t num_creatures_prev = g->num_creatures();
    // From here we know there is a monster at the expected location that has the right ID.
    // We also know it's the only monster on the map.

    map &here = get_map();
    // Verify it places the special dormant monster trap and corpse
    creature_tracker &creatures = get_creature_tracker();
    tripoint_bub_ms monster_location;
    bool found_target = false;
    for( const shared_ptr_fast<monster> &creature : creatures.get_monsters_list() ) {
        if( creature->type->id != pseudo_dormant_mon_zombie_fat ) {
            continue;
        }
        found_target = true;
        monster_location = here.get_bub( creature->pos_abs() );
        while( !creature->is_dead() ) {
            creature->set_moves( 1 );
            // Need process_turn to drop the special attack cooldown.
            creature->process_turn();
            creature->move();
        }
    }
    REQUIRE( found_target );
    g->cleanup_dead();

    CAPTURE( here.ter( monster_location ) );
    CAPTURE( here.furn( monster_location ) );
    CAPTURE( here.tr_at( monster_location ) );
    CAPTURE( here.move_cost( monster_location ) );

    CHECK( here.tr_at( monster_location ) == trap_id( "tr_dormant_corpse" ) );
    bool found_corpse = false;
    for( item &itm : here.i_at( monster_location ) ) {
        // Can be multiples, but just need one corpse.
        if( itm.is_corpse() ) {
            found_corpse = true;
            break;
        }
    }
    CHECK( found_corpse );
    // The monster count should have dropped by one since it destroyed itself.
    // This handles NPCs being present at random.
    CHECK( g->num_creatures() == num_creatures_prev - 1UL );
}

TEST_CASE( "monsters_appear_on_map_as_expected", "[monster][map][hordes]" )
{
    tripoint_abs_omt origin{ 90, 90, 0 };
    // This clear_area call is very expensive, so just do it once for all the related
    // tests and space them out far enough apart to avoid interfering with each other.
    clear_area( origin + point::north_west * 18, origin + point::south_east * 18 );
    // One horizontal + one vertical direction per quadrant to catch edge cases
    // concerning direction of movement or which quadrant of an OMT the monster is on.
    tripoint_abs_omt origin_nw = origin + point::north_west * 9;
    clear_creatures();
    walk_toward_monster_off_the_map( origin_nw, point( 6, 6 ), point::east );
    clear_creatures();
    walk_toward_monster_off_the_map( origin_nw, point( 6, 6 ), point::south );

    tripoint_abs_omt origin_ne = origin + point::north_east * 9;
    clear_creatures();
    walk_toward_monster_off_the_map( origin_ne, point( 18, 6 ), point::west );
    clear_creatures();
    walk_toward_monster_off_the_map( origin_ne, point( 18, 6 ), point::south );

    tripoint_abs_omt origin_sw = origin + point::south_west * 9;
    clear_creatures();
    walk_toward_monster_off_the_map( origin_sw, point( 6, 18 ), point::east );
    clear_creatures();
    walk_toward_monster_off_the_map( origin_sw, point( 6, 18 ), point::north );

    tripoint_abs_omt origin_se = origin + point::south_east * 9;
    clear_creatures();
    walk_toward_monster_off_the_map( origin_se, point( 18, 18 ), point::west );
    clear_creatures();
    walk_toward_monster_off_the_map( origin_se, point( 18, 18 ), point::north );
}

TEST_CASE( "dormant_monsters_materialize_correctly", "[monster][map][hordes]" )
{
    tripoint_abs_omt origin{ 90, 90, 0 };
    clear_area( origin + point::north_west * 18, origin + point::south_east * 18 );
    dormant_monsters_spawn_correctly( origin );
}

TEST_CASE( "failed_horde_placement_preserves_entity", "[monster][hordes]" )
{
    clear_map_and_put_player_underground();
    map &here = get_map();

    tripoint_bub_ms local_pos{ 60, 60, 0 };
    tripoint_abs_ms abs_pos = here.get_abs( local_pos );
    tripoint_abs_sm submap_pos = project_to<coords::sm>( abs_pos );

    SECTION( "lightweight entity preserved on placement failure" ) {
        // Block center + radius 1 so placement exhausts all candidates.
        for( const tripoint_bub_ms &p : here.points_in_radius( local_pos, 1 ) ) {
            here.ter_set( p, ter_t_palisade );
        }
        overmap_buffer.spawn_monster( abs_pos, mon_test_zombie );
        horde_entity *entity = overmap_buffer.entity_at( abs_pos );
        REQUIRE( entity != nullptr );
        REQUIRE( entity->monster_data == nullptr );

        overmap_buffer.spawn_monster( submap_pos );
        CHECK( overmap_buffer.entity_at( abs_pos ) != nullptr );

        // Unblock and retry.
        for( const tripoint_bub_ms &p : here.points_in_radius( local_pos, 1 ) ) {
            here.ter_set( p, ter_t_grass );
        }
        overmap_buffer.spawn_monster( submap_pos );
        CHECK( overmap_buffer.entity_at( abs_pos ) == nullptr );
        CHECK( get_creature_tracker().creature_at<monster>( abs_pos ) != nullptr );
    }

    SECTION( "heavyweight entity preserved on placement failure" ) {
        // Place and despawn to create a heavyweight horde entity.
        here.ter_set( local_pos, ter_t_grass );
        monster *live = g->place_critter_at( mon_test_zombie, local_pos );
        REQUIRE( live != nullptr );
        g->despawn_monster( *live );
        horde_entity *entity = overmap_buffer.entity_at( abs_pos );
        REQUIRE( entity != nullptr );
        REQUIRE( entity->monster_data != nullptr );

        // Block center with another monster so critter_tracker::add fails.
        monster *blocker = g->place_critter_at( mon_test_zombie, local_pos );
        REQUIRE( blocker != nullptr );

        capture_debugmsg_during( [&submap_pos]() {
            overmap_buffer.spawn_monster( submap_pos );
        } );
        CHECK( overmap_buffer.entity_at( abs_pos ) != nullptr );

        // Remove blocker and retry.
        g->remove_zombie( *blocker );
        overmap_buffer.spawn_monster( submap_pos );
        CHECK( overmap_buffer.entity_at( abs_pos ) == nullptr );
        CHECK( get_creature_tracker().creature_at<monster>( abs_pos ) != nullptr );
    }
}

TEST_CASE( "falling_monster_avoids_impassable_landing_tile", "[monster][falling]" )
{
    clear_map_without_vision();
    map &here = get_map();
    const tripoint_bub_ms start{ 60, 60, 0 };
    const tripoint_bub_ms blocked_landing = start + tripoint::below;

    for( const tripoint_bub_ms &candidate : here.points_in_radius( blocked_landing, 1 ) ) {
        here.ter_set( candidate, ter_t_floor );
    }
    here.ter_set( blocked_landing, ter_t_palisade );
    here.ter_set( start, ter_id( "t_open_air" ) );

    monster *falling = g->place_critter_at( mon_test_zombie, start );

    REQUIRE( falling != nullptr );
    CHECK( falling->pos_bub( here ).z() == blocked_landing.z() );
    CHECK( falling->pos_bub( here ) != blocked_landing );
    CHECK( falling->can_move_to( falling->pos_bub( here ) ) );
}

TEST_CASE( "falling_monster_completes_fall_without_safe_adjacent_tile", "[monster][falling]" )
{
    clear_map_without_vision();
    map &here = get_map();
    const tripoint_bub_ms start{ 60, 60, 0 };
    const tripoint_bub_ms blocked_landing = start + tripoint::below;

    for( const tripoint_bub_ms &candidate : here.points_in_radius( blocked_landing, 1 ) ) {
        here.ter_set( candidate, ter_t_palisade );
    }
    here.ter_set( start, ter_id( "t_open_air" ) );

    monster *falling = g->place_critter_at( mon_test_zombie, start );

    REQUIRE( falling != nullptr );
    CHECK( falling->pos_bub( here ) == blocked_landing );
}

TEST_CASE( "falling_monster_relocation_requires_supported_compatible_terrain",
           "[monster][falling]" )
{
    clear_map_without_vision();
    map &here = get_map();
    const tripoint_bub_ms start{ 60, 60, 0 };
    const tripoint_bub_ms blocked_landing = start + tripoint::below;

    for( const tripoint_bub_ms &candidate : here.points_in_radius( blocked_landing, 1 ) ) {
        here.ter_set( candidate, ter_id( "t_open_air" ) );
    }
    here.ter_set( blocked_landing, ter_t_palisade );
    here.ter_set( start, ter_id( "t_open_air" ) );

    monster *falling = g->place_critter_at( mon_test_zombie, start );

    REQUIRE( falling != nullptr );
    CHECK( falling->pos_bub( here ) == blocked_landing );
}

TEST_CASE( "falling_climber_stays_on_compatible_impassable_terrain", "[monster][falling]" )
{
    clear_map_without_vision();
    map &here = get_map();
    const tripoint_bub_ms start{ 60, 60, 0 };
    const tripoint_bub_ms climbable_landing = start + tripoint::below;

    for( const tripoint_bub_ms &candidate : here.points_in_radius( climbable_landing, 1 ) ) {
        here.ter_set( candidate, ter_t_floor );
    }
    here.ter_set( climbable_landing, ter_t_chainfence );
    here.ter_set( start, ter_id( "t_open_air" ) );

    monster *falling = g->place_critter_at( mon_test_climb_nobash, start );

    REQUIRE( falling != nullptr );
    CHECK( falling->pos_bub( here ) == climbable_landing );
}

TEST_CASE( "obstacles_placed_on_map_are_present_in_overmap", "[map][hordes]" )
{
    clear_map_without_vision();
    map &here = get_map();
    tripoint_bub_ms player_start_pos{ 11 * 6, 11 * 6, 0 };
    Character &test_player = get_player_character();
    // Player spawned at known location.
    test_player.setpos( here, player_start_pos );

    // Place a series of obstacles on the map while recording their coordinates.
    tripoint_bub_ms obstacle_origin{ 30, 30, 0 };
    int obstacle_radius = 10;
    tripoint_abs_ms obstacle_eastern_border = here.get_abs( obstacle_origin + point::east *
            obstacle_radius );
    std::set<tripoint_abs_omt> edited_omts;
    std::set<tripoint_abs_ms> obstacle_locations;
    std::set<tripoint_abs_ms> passable_locations;
    for( const tripoint_bub_ms &candidate :
         here.points_in_radius( obstacle_origin, obstacle_radius ) ) {
        REQUIRE( here.passable( candidate ) );
        tripoint_abs_ms abs_candidate = here.get_abs( candidate );
        CHECK( overmap_buffer.passable( abs_candidate ) );
        if( one_in( 5 ) ) {
            here.ter_set( candidate, ter_t_palisade );
            REQUIRE( !here.passable( candidate ) );
            edited_omts.insert( project_to<coords::omt>( abs_candidate ) );
            obstacle_locations.insert( abs_candidate );
        } else {
            passable_locations.insert( abs_candidate );
        }
    }
    point_sm_ms l;
    submap *const current_submap = map_meddler::unsafe_get_submap_at( obstacle_origin, l );
    REQUIRE( current_submap->player_adjusted_map );
    REQUIRE( !obstacle_locations.empty() );
    // Navigate away from said obstacles.
    int steps = 0;
    while( here.inbounds( obstacle_eastern_border ) || steps < 100 ) {
        steps++;
        tripoint_bub_ms dest = get_player_character().pos_bub() + point::east;
        // Clear path ahead of player.
        here.set( dest, ter_t_grass, furn_f_null );
        REQUIRE( here.passable( dest ) );
        g->place_player( dest );
    }
    REQUIRE( !here.inbounds( obstacle_eastern_border ) );
    // Check that for each OMT we touched, it's marked as non-placeholder.
    for( const tripoint_abs_omt &expected_altered_omt : edited_omts ) {
        CHECK( !overmap_buffer.get_omt_summary( expected_altered_omt )->placeholder );
    }
    // Assert that obstacles are present and non-obstacles are not.
    for( const tripoint_abs_ms &expected_obstacle : obstacle_locations ) {
        CAPTURE( expected_obstacle );
        REQUIRE( !here.inbounds( expected_obstacle ) );
        CHECK( !overmap_buffer.passable( expected_obstacle ) );
    }
    for( const tripoint_abs_ms &expected_passable : passable_locations ) {
        CAPTURE( expected_passable );
        REQUIRE( !here.inbounds( expected_passable ) );
        CHECK( overmap_buffer.passable( expected_passable ) );
    }
}

TEST_CASE( "dormant_zombie_places_corpse_and_trap", "[monster][map]" )
{
    clear_map_without_vision();
    map &here = get_map();
    tripoint_bub_ms player_start_pos{ 11 * 6, 11 * 6, 0 };
    Character &test_player = get_player_character();
    // Player spawned at known location.
    test_player.setpos( here, player_start_pos );

    // Arbitrary point away from the player.
    tripoint_bub_ms spawn_point{ 6, 6, 0 };
    monster dormant_monster( pseudo_dormant_mon_zombie_fat );
    REQUIRE( dormant_monster.can_move_to( spawn_point ) );
    monster *const placed_monster = g->place_critter_at( make_shared_fast<monster>( dormant_monster ),
                                    spawn_point );
    REQUIRE( placed_monster != nullptr );
    REQUIRE( placed_monster->pos_bub() == spawn_point );
    REQUIRE( placed_monster->type->id == dormant_monster.type->id );
    placed_monster->on_load();
    while( !placed_monster->is_dead() ) {
        placed_monster->set_moves( 1 );
        // Need process_turn to drop the special attack cooldown.
        placed_monster->process_turn();
        placed_monster->move();
    }
    REQUIRE( placed_monster->is_dead() );
    REQUIRE( placed_monster->pos_bub() == spawn_point );
    g->cleanup_dead();

    CHECK( here.tr_at( spawn_point ) == trap_id( "tr_dormant_corpse" ) );
    bool found_corpse = false;
    for( item &itm : here.i_at( spawn_point ) ) {
        if( itm.is_corpse() ) {
            found_corpse = true;
            break;
        }
    }
    CHECK( found_corpse );
    // The monster count should have dropped by one since it destroyed itself.
    CHECK( g->num_creatures() == 1 );
}

// A genuinely new fixture body, not a rewritten token or a copied lease.
static monster &new_swap_predator_fixture( const mtype_id &type, const tripoint_bub_ms &position )
{
    shared_ptr_fast<monster> candidate;
    for( int attempt = 0; attempt < 256; ++attempt ) {
        candidate = make_shared_fast<monster>( type );
        const auto &token = candidate->predator_state().actor_id;
        bool owned = overmap_buffer.global_state.predator_activity.find( token ) != nullptr;
        for( const monster &body : g->all_monsters() ) {
            owned = owned || ( body.is_caol_predator() && body.predator_state().actor_id == token );
        }
        if( !owned ) { break; }
        candidate.reset();
    }
    REQUIRE( candidate );
    candidate->ammo = candidate->type->starting_ammo;
    monster *body = g->place_critter_at( candidate, position );
    REQUIRE( body );
    return *body;
}

static std::string native_swap_body_bytes( const monster &body )
{
    std::ostringstream out;
    { JsonOut json( out ); body.serialize( json ); }
    return out.str();
}

TEST_CASE( "predator_native_swap_commits_both_local_poses_without_new_credit",
           "[monster][predator_activation][native][swap]" )
{
    restore_on_out_of_scope restore_time( calendar::turn );
    restore_on_out_of_scope restore_activity( overmap_buffer.global_state.predator_activity );
    on_out_of_scope cleanup( [] { clear_map_without_vision(); } );
    clear_avatar();
    clear_map_without_vision();
    set_time( calendar::turn_zero + 2000_turns );
    map &here = get_map();
    const tripoint_bub_ms a( 65, 65, 0 );
    const tripoint_bub_ms b = a + point::east;
    for( const auto &p : here.points_in_radius( a, 4 ) ) { here.ter_set( p, ter_id( "t_floor" ) ); }
    get_avatar().setpos( here, tripoint_bub_ms( a.xy(), -2 ) );
    monster &first = new_swap_predator_fixture( mtype_id( "mon_zombie_rider" ), a );
    monster &second = new_swap_predator_fixture( mtype_id( "mon_writhing_stalker" ), b );
    const auto first_pos = first.pos_abs();
    const auto second_pos = second.pos_abs();
    REQUIRE( overmap_buffer.predator_activity_for( first, predator_activation::representation::local, first_pos ) );
    REQUIRE( overmap_buffer.predator_activity_for( second, predator_activation::representation::local, second_pos ) );
    const auto first_id = first.predator_state().actor_id;
    const auto second_id = second.predator_state().actor_id;
    const auto first_epoch = first.predator_state().handoff_epoch;
    const auto second_epoch = second.predator_state().handoff_epoch;
    first.set_moves( 211 );
    second.set_moves( 155 );
    const auto first_hp = first.get_hp();
    const auto second_hp = second.get_hp();
    auto &world = overmap_buffer.global_state.predator_activity;
    const auto first_active = world.find( first_id )->activity.active_at( 2000 );
    const auto second_active = world.find( second_id )->activity.active_at( 2000 );
    REQUIRE( g->swap_critters( first, second ) );
    CHECK( first.pos_abs() == second_pos );
    CHECK( second.pos_abs() == first_pos );
    CHECK( world.owns( first_id, first_epoch, predator_activation::representation::local, second_pos ) );
    CHECK( world.owns( second_id, second_epoch, predator_activation::representation::local, first_pos ) );
    CHECK( first.get_moves() == 211 );
    CHECK( second.get_moves() == 155 );
    CHECK( first.get_hp() == first_hp );
    CHECK( second.get_hp() == second_hp );
    CHECK( world.find( first_id )->activity.active_at( 2000 ) == first_active );
    CHECK( world.find( second_id )->activity.active_at( 2000 ) == second_active );
    CHECK( overmap_buffer.predator_activity_for( first, predator_activation::representation::local, second_pos ) );
    CHECK( overmap_buffer.predator_activity_for( second, predator_activation::representation::local, first_pos ) );
    CHECK( first.move_to( b + point::east, false ) );
    CHECK( first.get_moves() < 211 );
    CHECK( world.owns( first_id, first_epoch, predator_activation::representation::local, first.pos_abs() ) );
    calendar::turn += 1_turns;
    second.process_turn();
    CHECK( second.get_moves() > 155 );
    const auto once = native_swap_body_bytes( second );
    second.process_turn();
    CHECK( native_swap_body_bytes( second ) == once );
}

TEST_CASE( "predator_native_swap_refuses_foreign_identity_before_either_body_changes",
           "[monster][predator_activation][native][swap]" )
{
    restore_on_out_of_scope restore_activity( overmap_buffer.global_state.predator_activity );
    on_out_of_scope cleanup( [] { clear_map_without_vision(); } );
    clear_avatar();
    clear_map_without_vision();
    const tripoint_bub_ms a( 65, 65, 0 );
    map &here = get_map();
    get_avatar().setpos( here, a );
    monster &first = new_swap_predator_fixture( mtype_id( "mon_zombie_rider" ), a + point::east );
    monster &second = new_swap_predator_fixture( mtype_id( "mon_writhing_stalker" ), a + point::east * 2 );
    REQUIRE( overmap_buffer.predator_activity_for( first, predator_activation::representation::local, first.pos_abs() ) );
    REQUIRE( overmap_buffer.predator_activity_for( second, predator_activation::representation::local, second.pos_abs() ) );
    // Deliberately foreign negative; NEW positive bodies never rewrite IDs.
    second.predator_state().actor_id = first.predator_state().actor_id;
    const auto before_first = native_swap_body_bytes( first );
    const auto before_second = native_swap_body_bytes( second );
    std::ostringstream ledger;
    { JsonOut json( ledger ); overmap_buffer.global_state.predator_activity.serialize( json ); }
    CHECK_FALSE( g->swap_critters( first, second ) );
    CHECK( native_swap_body_bytes( first ) == before_first );
    CHECK( native_swap_body_bytes( second ) == before_second );
    std::ostringstream after;
    { JsonOut json( after ); overmap_buffer.global_state.predator_activity.serialize( json ); }
    CHECK( after.str() == ledger.str() );
}

TEST_CASE( "native_trample_keeps_authenticated_predator_eligible_and_pays_moves",
           "[monster][predator_activation][native][swap]" )
{
    restore_on_out_of_scope restore_time( calendar::turn );
    restore_on_out_of_scope restore_activity( overmap_buffer.global_state.predator_activity );
    const auto original_rng = rng_get_engine();
    on_out_of_scope restore_rng( [&] { rng_get_engine() = original_rng; } );
    on_out_of_scope cleanup( [] { clear_map_without_vision(); } );
    clear_avatar();
    clear_map_without_vision();
    set_time( calendar::turn_zero + 4000_turns );
    map &here = get_map();
    const tripoint_bub_ms a( 65, 65, 0 );
    const tripoint_bub_ms b = a + point::east;
    for( const auto &p : here.points_in_radius( b, 2 ) ) { here.ter_set( p, ter_id( "t_wall" ) ); }
    here.ter_set( a, ter_id( "t_floor" ) );
    here.ter_set( b, ter_id( "t_floor" ) );
    get_avatar().setpos( here, tripoint_bub_ms( a.xy(), -2 ) );
    monster &pusher = spawn_test_monster( "mon_zombie_hulk", a );
    monster &victim = new_swap_predator_fixture( mtype_id( "mon_writhing_stalker" ), b );
    REQUIRE( pusher.has_flag( mon_flag_PUSH_MON ) );
    REQUIRE( overmap_buffer.predator_activity_for( victim, predator_activation::representation::local, victim.pos_abs() ) );
    const auto pusher_pos = pusher.pos_abs();
    const auto victim_pos = victim.pos_abs();
    const auto actor = victim.predator_state().actor_id;
    const auto epoch = victim.predator_state().handoff_epoch;
    pusher.set_moves( 1000 );
    victim.set_moves( 700 );
    // Select reproducible native rolls that meet the actual trample strength
    // prerequisite and do not enter the separate recursive push branch.
    std::optional<unsigned int> seed;
    for( unsigned int candidate = 1; candidate <= 256 && !seed; ++candidate ) {
        rng_set_engine_seed( candidate );
        const int defend = victim.stability_roll();
        const int attack = pusher.stability_roll();
        bool recursive = false;
        for( int n = 0; n < 6; ++n ) {
            const int x = rng( -1, 1 );
            const int y = rng( -1, 1 );
            recursive = recursive || ( x == -1 && y == 0 );
        }
        if( attack >= 2 * defend && !recursive ) {
            seed = candidate;
        }
    }
    REQUIRE( seed );
    rng_set_engine_seed( *seed );
    REQUIRE( pusher.push_to( b, 0, 0 ) );
    CHECK( pusher.pos_abs() == victim_pos );
    CHECK( victim.pos_abs() == pusher_pos );
    CHECK( pusher.get_moves() < 1000 );
    CHECK( victim.get_moves() < 700 );
    CHECK( overmap_buffer.global_state.predator_activity.owns( actor, epoch,
           predator_activation::representation::local, victim.pos_abs() ) );
    CHECK( overmap_buffer.predator_activity_for( victim, predator_activation::representation::local, victim.pos_abs() ) );
}

namespace
{

int raw_terrain_movecost( const map &here, const tripoint_bub_ms &from,
                          const tripoint_bub_ms &to )
{
    return ( here.move_cost( from ) + here.move_cost( to ) ) * 25;
}

monster &spawn_test_chaser( const std::string &mon_id, int speed,
                            const tripoint_bub_ms &z_start,
                            const tripoint_bub_ms &goal )
{
    map &here = get_map();
    monster &z = spawn_test_monster( mon_id, z_start );
    for( const auto &sp : z.type->special_attacks ) {
        z.disable_special( sp.first );
    }
    z.set_speed_base( speed );
    z.set_moves( 0 );
    z.set_dest( here.get_abs( goal ) );
    REQUIRE( z.get_speed() == speed );
    return z;
}

void block_direct_east_neighbors( map &here, const tripoint_bub_ms &z_start, const monster &z )
{
    const std::array<tripoint_bub_ms, 3> rocks = { {
            z_start + tripoint_rel_ms( 1, -1, 0 ),
            z_start + tripoint_rel_ms( 1, 0, 0 ),
            z_start + tripoint_rel_ms( 1, 1, 0 )
        }
    };
    for( const tripoint_bub_ms &p : rocks ) {
        here.ter_set( p, ter_t_rock );
    }
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0, true );
    for( const tripoint_bub_ms &p : rocks ) {
        REQUIRE( here.bash_rating( z.bash_estimate(), p ) <= 0 );
    }
}

void check_forced_off_axis_shrub_step( bool use_trigdist, bool start_on_shrub )
{
    clear_map_and_put_player_underground();
    restore_on_out_of_scope<bool> restore_trigdist( trigdist );
    override_option opt( "CIRCLEDIST", use_trigdist ? "true" : "false" );
    trigdist = use_trigdist;

    map &here = get_map();
    const tripoint_bub_ms z_start( 15, 15, 0 );
    const tripoint_bub_ms goal( 25, 17, 0 );
    const tripoint_bub_ms forced_step( 15, 16, 0 );

    monster &z = spawn_test_chaser( "mon_zombie", 70, z_start, goal );

    // Block all three east neighbors (16, 14), (16, 15), (16, 16) so the only closer tile
    // is the off-axis south tile (15, 16).
    here.ter_set( forced_step, ter_t_pit_shallow );
    if( start_on_shrub ) {
        here.ter_set( z_start, ter_t_pit_shallow );
    }
    REQUIRE( here.move_cost( forced_step ) >= 4 );
    REQUIRE( here.bash_rating( z.bash_estimate(), forced_step ) <= 0 );
    block_direct_east_neighbors( here, z_start, z );

    const int raw_cost = raw_terrain_movecost( here, z_start, forced_step );
    const int penalty = raw_cost - 100;
    REQUIRE( penalty > 0 );

    constexpr int initial_moves = 1000;
    z.set_moves( initial_moves );
    z.move();
    CAPTURE( z.get_moves() );
    REQUIRE( z.pos_bub( here ) == forced_step );
    const int spent = initial_moves - z.get_moves();

    CAPTURE( use_trigdist, start_on_shrub, raw_cost, penalty, spent );
    // Stagger scaling may discount the 100-move base step, never the terrain penalty itself.
    CHECK( spent >= penalty + 1 );
    CHECK( spent <= raw_cost );
}

void check_mixed_terrain_enter_and_exit( bool use_trigdist )
{
    clear_map_and_put_player_underground();
    restore_on_out_of_scope<bool> restore_trigdist( trigdist );
    override_option opt( "CIRCLEDIST", use_trigdist ? "true" : "false" );
    trigdist = use_trigdist;

    map &here = get_map();
    const tripoint_bub_ms z_start( 15, 15, 0 );  // t_grass
    const tripoint_bub_ms shrub_tile( 15, 16, 0 ); // t_shrub (pit) (400 movecost)
    const tripoint_bub_ms exit_tile( 16, 17, 0 ); // t_grass
    const tripoint_bub_ms goal( 25, 16, 0 );

    monster &z = spawn_test_chaser( "mon_zombie", 70, z_start, goal );

    // Rocks at (16, 14), (16, 15), (16, 16) force an exact 2-step mixed-terrain path:
    //   Step 1: (15, 15) [grass] -> (15, 16) [shrub] (only closer tile)
    //   Step 2: (15, 16) [shrub] -> (16, 17) [grass] (only closer tile, since goal is on y=16)
    here.ter_set( shrub_tile, ter_t_pit_shallow );
    block_direct_east_neighbors( here, z_start, z );

    const int raw_enter = raw_terrain_movecost( here, z_start, shrub_tile ); // 250 (penalty 150)
    const int raw_exit = raw_terrain_movecost( here, shrub_tile, exit_tile ); // 250 (penalty 150)
    const int total_penalty = ( raw_enter - 100 ) + ( raw_exit - 100 );    // 300
    REQUIRE( total_penalty == 300 );

    constexpr int initial_moves = 1000;

    z.set_moves( initial_moves );
    z.move();
    REQUIRE( z.pos_bub( here ) == shrub_tile );
    const int enter_spent = initial_moves - z.get_moves();

    z.set_moves( initial_moves );
    z.move();
    REQUIRE( z.pos_bub( here ) == exit_tile );
    const int exit_spent = initial_moves - z.get_moves();

    const int total_spent = enter_spent + exit_spent;
    const double goal_dist_closed = use_trigdist
                                    ? ( trig_dist( z_start, goal ) - trig_dist( exit_tile, goal ) )
                                    : static_cast<double>( rl_dist( z_start, goal ) - rl_dist( exit_tile, goal ) );
    const int min_expected_total =
        static_cast<int>( std::floor( goal_dist_closed * 100.0 ) ) + total_penalty;

    CAPTURE( use_trigdist, enter_spent, exit_spent, total_spent,
             goal_dist_closed, total_penalty, min_expected_total );
    // Entering and exiting a single 400-move shrub back onto flat grass cannot telescope away
    // the 300-move shrub penalty.
    CHECK( enter_spent >= ( raw_enter - 100 ) + 1 );
    CHECK( exit_spent >= ( raw_exit - 100 ) + 1 );
    CHECK( total_spent >= min_expected_total );
}

struct terrain_chase_result {
    int total_steps = 0;
    int rough_steps = 0;
    int max_steps_in_turn = 0;
    int min_rough_step_cost = INT_MAX;
    int max_penalty_skipped = 0; // max((raw_cost - 100) + 1 - spent); must be <= 0
    int total_step_moves = 0;
    int total_terrain_penalty = 0;
    double goal_dist_closed = 0.0;
};

} // namespace

TEST_CASE( "stagger_adjustment_does_not_discount_terrain_penalties", "[speed][monster]" )
{
    SECTION( "deterministic off-axis shrub step - trigdist enabled" ) {
        check_forced_off_axis_shrub_step( true, false ); // t_grass -> t_shrub (raw 250, penalty 150)
        check_forced_off_axis_shrub_step( true, true ); // t_shrub -> t_shrub (raw 400, penalty 300)
    }

    SECTION( "deterministic off-axis shrub step - trigdist disabled" ) {
        check_forced_off_axis_shrub_step( false, false ); // t_grass -> t_shrub (raw 250, penalty 150)
        check_forced_off_axis_shrub_step( false, true ); // t_shrub -> t_shrub (raw 400, penalty 300)
    }

    SECTION( "mixed terrain enter and exit (t_grass -> t_shrub -> t_grass) - trigdist enabled" ) {
        check_mixed_terrain_enter_and_exit( true );
    }

    SECTION( "mixed terrain enter and exit (t_grass -> t_shrub -> t_grass) - trigdist disabled" ) {
        check_mixed_terrain_enter_and_exit( false );
    }
}
