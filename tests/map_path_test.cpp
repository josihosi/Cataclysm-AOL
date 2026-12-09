#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "calendar.h"
#include "cata_catch.h"
#include "character.h"
#include "coordinates.h"
#include "debug.h"
#include "field_type.h"
#include "game.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "map_iterator.h"
#include "monster.h"
#include "pathfinding.h"
#include "point.h"
#include "type_id.h"
#include "units.h"

static void clear_map_caches( map &m )
{
    m.set_transparency_cache_dirty( 0 );
    m.set_pathfinding_cache_dirty( 0 );
    m.build_map_cache( 0 );
}

static Character &place_player_at( const tripoint_bub_ms &p )
{
    Character &player = get_player_character();
    g->place_player( p );
    REQUIRE( player.pos_bub() == p );
    return player;
}

static void place_obstacle( map &m, const std::vector<tripoint_bub_ms> &places )
{
    const ter_id t_wall_metal( "t_wall_metal" );
    for( const tripoint_bub_ms &p : places ) {
        m.ter_set( p, t_wall_metal );
    }
    clear_map_caches( m );
    for( const tripoint_bub_ms &p : places ) {
        REQUIRE( !m.is_transparent( p ) );
    }
}

static void place_traps( map &m, const std::vector<tripoint_bub_ms> &places )
{
    const trap_id tr_beartrap( "tr_beartrap" );
    for( const tripoint_bub_ms &p : places ) {
        m.trap_set( p, tr_beartrap );
    }
    clear_map_caches( m );
}

static void place_wreckage( map &m, const std::vector<tripoint_bub_ms> &places )
{
    const furn_id f_wreckage( "f_wreckage" );
    for( const tripoint_bub_ms &p : places ) {
        m.furn_set( p, f_wreckage );
    }
    clear_map_caches( m );
}

static void place_fires( map &m, const std::vector<tripoint_bub_ms> &places )
{
    for( const tripoint_bub_ms &p : places ) {
        m.add_field( p, fd_fire, 1, 10_minutes );
    }
    clear_map_caches( m );
}

static void expect_path( const std::vector<tripoint_bub_ms> &expected,
                         const std::vector<tripoint_bub_ms> &actual )
{
    THEN( "path avoids obstacle" ) {
        CHECK( expected == actual );
    }
}

static map &setup_map_without_obstacles()
{
    const ter_id t_floor( "t_floor" );
    map &here = get_map();
    clear_map_without_vision();
    const tripoint_bub_ms topleft = tripoint_bub_ms::zero;
    const tripoint_bub_ms bottomright { 20, 20, 0 };
    for( const tripoint_bub_ms &p : here.points_in_rectangle( topleft, bottomright ) ) {
        here.ter_set( p, t_floor );
    }
    return here;
}

TEST_CASE( "native pathfinding caches preserve first-use and mutation lifetimes",
           "[map][pathfinding_cache_lifetime]" )
{
    const int z = GENERATE( -OVERMAP_DEPTH, -1, 0, 1, OVERMAP_HEIGHT );
    const std::string before = GENERATE( "fresh", "whole_dirty", "point_dirty" );
    CAPTURE( z, before );
    small_fake_map storage( ter_str_id( "t_floor" ) );
    map &here = *storage.cast_to_map();
    const auto turn = calendar::turn;
    const tripoint_bub_ms from( 4, 4, z );
    const tripoint_bub_ms goal( 8, 4, z );
    const tripoint_bub_ms changed( 6, 4, z );
    const bool initially_blocked = before != "fresh";
    if( initially_blocked ) {
        here.ter_set( changed, ter_str_id( "t_wall" ) );
        if( before == "whole_dirty" ) {
            here.set_pathfinding_cache_dirty( z );
        } else {
            here.set_pathfinding_cache_dirty( changed );
        }
    }
    const pathfinding_cache &first = here.get_pathfinding_cache_ref( z );
    CHECK_FALSE( first.dirty );
    CHECK( first.dirty_points.empty() );
    CHECK( first.special[changed.xy()].is_set( PathfindingFlag::Obstacle ) == initially_blocked );
    CHECK( &here.get_pathfinding_cache_ref( z ) == &first );

    pathfinding_settings settings;
    settings.max_dist = 20;
    settings.max_length = 100;
    const auto route = here.route( from, pathfinding_target::point( goal ), settings );
    REQUIRE_FALSE( route.empty() );
    CHECK( route.back() == goal );
    CHECK( ( std::find( route.begin(), route.end(), changed ) == route.end() ) ==
           initially_blocked );

    // Change actual geometry after first access. The point and whole-layer
    // dirty owners must preserve cache identity and rebuild current flags.
    here.ter_set( changed, ter_str_id( initially_blocked ? "t_floor" : "t_wall" ) );
    here.set_pathfinding_cache_dirty( changed );
    CHECK( ( first.dirty || first.dirty_points.count( changed.xy() ) == 1 ) );
    CHECK( &here.get_pathfinding_cache_ref( z ) == &first );
    CHECK( first.special[changed.xy()].is_set( PathfindingFlag::Obstacle ) != initially_blocked );
    here.set_pathfinding_cache_dirty( z );
    CHECK( first.dirty );
    CHECK( &here.get_pathfinding_cache_ref( z ) == &first );
    CHECK_FALSE( first.dirty );
    CHECK( first.dirty_points.empty() );
    const auto changed_route = here.route( from, pathfinding_target::point( goal ), settings );
    REQUIRE_FALSE( changed_route.empty() );
    CHECK( changed_route.back() == goal );
    CHECK( ( std::find( changed_route.begin(), changed_route.end(), changed ) !=
             changed_route.end() ) == initially_blocked );

    const tripoint_bub_ms fire( 5, 5, z );
    REQUIRE( here.add_field( fire, fd_fire, 1, 0_turns ) );
    CHECK( here.get_pathfinding_cache_ref( z ).special[fire.xy()].is_set(
               PathfindingFlag::DangerousField ) );
    CHECK( here.get_field_intensity( fire, fd_fire ) == 1 );
    here.delete_field( fire, fd_fire );
    CHECK( here.get_field_intensity( fire, fd_fire ) == 0 );
    // Direct deletion only notifies light/transparency. Exercise the existing
    // pathfinding invalidation owner explicitly, without changing that API.
    here.set_pathfinding_cache_dirty( fire );
    CHECK_FALSE( here.get_pathfinding_cache_ref( z ).special[fire.xy()].is_set(
                     PathfindingFlag::DangerousField ) );
    const int other_z = z == 0 ? 1 : 0;
    const pathfinding_cache &other = here.get_pathfinding_cache_ref( other_z );
    CHECK( &other != &first );
    CHECK_FALSE( other.special[changed.xy()].is_set( PathfindingFlag::Obstacle ) );
    CHECK( &here.get_pathfinding_cache_ref( z ) == &first );
    CHECK( calendar::turn == turn );
}

TEST_CASE( "invalid pathfinding cache access retains its diagnostic and fallback",
           "[map][pathfinding_cache_lifetime]" )
{
    // No installed geometry: the diagnostic fallback must not try a rebuild.
    map here;
    const auto turn = calendar::turn;
    const pathfinding_cache *upper = nullptr;
    const std::string upper_error = capture_debugmsg_during( [&]() {
        upper = &here.get_pathfinding_cache_ref( OVERMAP_HEIGHT + 1 );
    } );
    CHECK_THAT( upper_error, Catch::Matchers::Contains(
                    "Tried to get pathfinding cache for out of bounds z-level" ) );
    REQUIRE( upper );
    CHECK( upper->dirty );
    CHECK( upper->dirty_points.empty() );
    CHECK_FALSE( upper->special[0][0].is_any_set() );
    const pathfinding_cache *lower = nullptr;
    const std::string lower_error = capture_debugmsg_during( [&]() {
        lower = &here.get_pathfinding_cache_ref( -OVERMAP_DEPTH - 1 );
    } );
    CHECK_THAT( lower_error, Catch::Matchers::Contains(
                    "Tried to get pathfinding cache for out of bounds z-level" ) );
    CHECK( lower == upper );
    CHECK( calendar::turn == turn );
}

TEST_CASE( "find_clear_path_with_adjacent_obstacles", "[map]" )
{
    const tripoint_bub_ms p_center{ 10, 10, 0 };
    // Adjacent mapsquares
    const tripoint_bub_ms nw = p_center + tripoint_rel_ms::north_west;
    const tripoint_bub_ms n = p_center + tripoint_rel_ms::north;
    const tripoint_bub_ms ne = p_center + tripoint_rel_ms::north_east;
    const tripoint_bub_ms e = p_center + tripoint_rel_ms::east;
    const tripoint_bub_ms se = p_center + tripoint_rel_ms::south_east;
    const tripoint_bub_ms s = p_center + tripoint_rel_ms::south;
    const tripoint_bub_ms sw = p_center + tripoint_rel_ms::south_west;
    const tripoint_bub_ms w = p_center + tripoint_rel_ms::west;
    // Mapsquares further out
    const tripoint_bub_ms n_nw = n + tripoint_rel_ms::north_west;
    const tripoint_bub_ms n_n = n + tripoint_rel_ms::north;
    const tripoint_bub_ms n_ne = n + tripoint_rel_ms::north_east;
    const tripoint_bub_ms e_ne = e + tripoint_rel_ms::north_east;
    const tripoint_bub_ms e_e = e + tripoint_rel_ms::east;
    const tripoint_bub_ms e_se = e + tripoint_rel_ms::south_east;
    const tripoint_bub_ms s_se = s + tripoint_rel_ms::south_east;
    const tripoint_bub_ms s_s = s + tripoint_rel_ms::south;
    const tripoint_bub_ms s_sw = s + tripoint_rel_ms::south_west;
    const tripoint_bub_ms w_sw = w + tripoint_rel_ms::south_west;
    const tripoint_bub_ms w_w = w + tripoint_rel_ms::west;
    const tripoint_bub_ms w_nw = w + tripoint_rel_ms::north_west;

    map &here = setup_map_without_obstacles();
    GIVEN( "Map has adjacent obstacle directly nw, ne, se, sw" ) {
        place_obstacle( here, { nw, ne, se, sw } );
        WHEN( "map::find_clear_path to n_nw" ) {
            expect_path( { n, n_nw }, here.find_clear_path( p_center, n_nw ) );
        }
        WHEN( "map::find_clear_path to n_n" ) {
            expect_path( { n, n_n }, here.find_clear_path( p_center, n_n ) );
        }
        WHEN( "map::find_clear_path to n_ne" ) {
            expect_path( { n, n_ne }, here.find_clear_path( p_center, n_ne ) );
        }
        WHEN( "map::find_clear_path to e_ne" ) {
            expect_path( { e, e_ne }, here.find_clear_path( p_center, e_ne ) );
        }
        WHEN( "map::find_clear_path to e_e" ) {
            expect_path( { e, e_e }, here.find_clear_path( p_center, e_e ) );
        }
        WHEN( "map::find_clear_path to e_se" ) {
            expect_path( { e, e_se }, here.find_clear_path( p_center, e_se ) );
        }
        WHEN( "map::find_clear_path to s_se" ) {
            expect_path( { s, s_se }, here.find_clear_path( p_center, s_se ) );
        }
        WHEN( "map::find_clear_path to s_s" ) {
            expect_path( { s, s_s }, here.find_clear_path( p_center, s_s ) );
        }
        WHEN( "map::find_clear_path to s_sw" ) {
            expect_path( { s, s_sw }, here.find_clear_path( p_center, s_sw ) );
        }
        WHEN( "map::find_clear_path to w_sw" ) {
            expect_path( { w, w_sw }, here.find_clear_path( p_center, w_sw ) );
        }
        WHEN( "map::find_clear_path to w_w" ) {
            expect_path( { w, w_w }, here.find_clear_path( p_center, w_w ) );
        }
        WHEN( "map::find_clear_path to w_nw" ) {
            expect_path( { w, w_nw }, here.find_clear_path( p_center, w_nw ) );
        }
    }
    GIVEN( "Map has adjacent obstacle directly n, e, s, w" ) {
        place_obstacle( here, { n, e, s, w } );
        WHEN( "map::find_clear_path to n_nw" ) {
            expect_path( { nw, n_nw }, here.find_clear_path( p_center, n_nw ) );
        }
        WHEN( "map::find_clear_path to n_ne" ) {
            expect_path( { ne, n_ne }, here.find_clear_path( p_center, n_ne ) );
        }
        WHEN( "map::find_clear_path to e_ne" ) {
            expect_path( { ne, e_ne }, here.find_clear_path( p_center, e_ne ) );
        }
        WHEN( "map::find_clear_path to e_se" ) {
            expect_path( { se, e_se }, here.find_clear_path( p_center, e_se ) );
        }
        WHEN( "map::find_clear_path to s_se" ) {
            expect_path( { se, s_se }, here.find_clear_path( p_center, s_se ) );
        }
        WHEN( "map::find_clear_path to s_sw" ) {
            expect_path( { sw, s_sw }, here.find_clear_path( p_center, s_sw ) );
        }
        WHEN( "map::find_clear_path to w_sw" ) {
            expect_path( { sw, w_sw }, here.find_clear_path( p_center, w_sw ) );
        }
        WHEN( "map::find_clear_path to w_nw" ) {
            expect_path( { nw, w_nw }, here.find_clear_path( p_center, w_nw ) );
        }
    }
    clear_map_without_vision();
}


TEST_CASE( "find_clear_path_5tiles_with_obstacles", "[map]" )
{
    map &here = setup_map_without_obstacles();
    const tripoint_bub_ms source{ 10, 10, 0 };
    const tripoint_bub_ms target{ 5, 8, 0 };
    GIVEN( "Map has obstacle southeast of target" ) {
        /*
         * Map layout:   t=target  s=source  o=obstacle
         * t . . . . . .
         * . o . . . . .
         * . . . . . s .
         */
        const tripoint_bub_ms obstacle{ 6, 9, 0 };
        place_obstacle( here, { obstacle } );
        WHEN( "map::find_clear_path to target" ) {
            const std::vector<tripoint_bub_ms> path = here.find_clear_path( source, target );
            THEN( "path avoids obstacle" ) {
                CHECK( path[0] == tripoint_bub_ms{ 9, 9, 0 } );
                CHECK( path[1] == tripoint_bub_ms{ 8, 9, 0 } );
                CHECK( path[2] == tripoint_bub_ms{ 7, 9, 0 } );
                CHECK( path[3] == tripoint_bub_ms{ 6, 8, 0 } );
                CHECK( path[4] == tripoint_bub_ms{ 5, 8, 0 } );
                const bool path_contains_obstacle = std::find( path.begin(), path.end(), obstacle ) != path.end();
                CHECK_FALSE( path_contains_obstacle );
            }
            CHECK( here.sees( source, target, -1 ) );
            CHECK( here.sees( target, source, -1 ) );
        }
    }
    GIVEN( "Map has obstacle east of target" ) {
        /*
         * Map layout:   t=target  s=source  o=obstacle
         * t o . . . . .
         * . . . . . . .
         * . . . . . s .
         */
        const tripoint_bub_ms obstacle{ 6, 8, 0 };
        place_obstacle( here, { obstacle } );
        WHEN( "map::find_clear_path to target" ) {
            const std::vector<tripoint_bub_ms> path = here.find_clear_path( source, target );
            THEN( "path avoids obstacle" ) {
                CHECK( path[0] == tripoint_bub_ms{ 9, 10, 0 } );
                CHECK( path[1] == tripoint_bub_ms{ 8, 9, 0 } );
                CHECK( path[2] == tripoint_bub_ms{ 7, 9, 0 } );
                CHECK( path[3] == tripoint_bub_ms{ 6, 9, 0 } );
                CHECK( path[4] == tripoint_bub_ms{ 5, 8, 0 } );
                const bool path_contains_obstacle = std::find( path.begin(), path.end(), obstacle ) != path.end();
                CHECK_FALSE( path_contains_obstacle );
            }
            // default line crosses the obstacle, whatever other line find_clear_path found
            CHECK_FALSE( here.sees( source, target, -1 ) );
            CHECK_FALSE( here.sees( target, source, -1 ) );
        }
    }
    GIVEN( "Map has obstacle northwest of source" ) {
        /*
         * Map layout:   t=target  s=source  o=obstacle
         * t . . . . . .
         * . . . . o . .
         * . . . . . s .
         */
        const tripoint_bub_ms obstacle{ 9, 9, 0 };
        place_obstacle( here, { obstacle } );
        WHEN( "map::find_clear_path to target" ) {
            const std::vector<tripoint_bub_ms> path = here.find_clear_path( source, target );
            THEN( "path avoids obstacle" ) {
                CHECK( path[0] == tripoint_bub_ms{ 9, 10, 0 } );
                CHECK( path[1] == tripoint_bub_ms{ 8, 9, 0 } );
                CHECK( path[2] == tripoint_bub_ms{ 7, 9, 0 } );
                CHECK( path[3] == tripoint_bub_ms{ 6, 8, 0 } );
                CHECK( path[4] == tripoint_bub_ms{ 5, 8, 0 } );
                const bool path_contains_obstacle = std::find( path.begin(), path.end(), obstacle ) != path.end();
                CHECK_FALSE( path_contains_obstacle );
            }
            CHECK( here.sees( source, target, -1 ) );
            CHECK( here.sees( target, source, -1 ) );
        }
    }
    GIVEN( "Map has obstacle west of source" ) {
        /*
         * Map layout:   t=target  s=source  o=obstacle
         * t . . . . . .
         * . . . . . . .
         * . . . . o s .
         */
        const tripoint_bub_ms obstacle{ 9, 10, 0 };
        place_obstacle( here, { obstacle } );
        WHEN( "map::find_clear_path to target" ) {
            const std::vector<tripoint_bub_ms> path = here.find_clear_path( source, target );
            THEN( "path avoids obstacle" ) {
                CHECK( path[0] == tripoint_bub_ms{ 9, 9, 0 } );
                CHECK( path[1] == tripoint_bub_ms{ 8, 9, 0 } );
                CHECK( path[2] == tripoint_bub_ms{ 7, 9, 0 } );
                CHECK( path[3] == tripoint_bub_ms{ 6, 8, 0 } );
                CHECK( path[4] == tripoint_bub_ms{ 5, 8, 0 } );
                const bool path_contains_obstacle = std::find( path.begin(), path.end(), obstacle ) != path.end();
                CHECK_FALSE( path_contains_obstacle );
            }
            // default line crosses the obstacle, whatever other line find_clear_path found
            CHECK_FALSE( here.sees( source, target, -1 ) );
            CHECK_FALSE( here.sees( target, source, -1 ) );
        }
    }
    clear_map_without_vision();
}


TEST_CASE( "map_route_player_without_obstacles", "[map][pathfinding]" )
{
    const map &m = setup_map_without_obstacles();
    const tripoint_bub_ms source = { 65, 65, 0 };
    const Character &pc = place_player_at( source );
    GIVEN( "Player on an empty map" ) {
        /*
         * Map layout:
         *   . . . . . .     @=player
         *   . @ 2 . 1 .     .=empty floor
         *   . . . . . .     1,2=targets
         */
        const tripoint_bub_ms t1 = { 68, 65, 0 };
        const tripoint_bub_ms t2 = { 66, 65, 0 };
        WHEN( "map::route does pathfinding to a tile 3 steps away" ) {
            const std::vector<tripoint_bub_ms> path = m.route( pc, pathfinding_target::point( t1 ) );
            THEN( "pathfinder finds a straight path" ) {
                const std::vector<tripoint_bub_ms> expected_path = {
                    { 66, 65, 0 }, { 67, 65, 0 }, { 68, 65, 0 }
                };
                CHECK( path == expected_path );
            }
        }
        WHEN( "map::route does pathfinding to an adjacent tile" ) {
            const std::vector<tripoint_bub_ms> path = m.route( pc, pathfinding_target::point( t2 ) );
            THEN( "pathfinder finds a path with only one step" ) {
                const std::vector<tripoint_bub_ms> expected_path = {
                    { 66, 65, 0 }
                };
                CHECK( path == expected_path );
            }
        }
        WHEN( "map::route does pathfinding to the same tile that player is already on" ) {
            const std::vector<tripoint_bub_ms> path = m.route( pc, pathfinding_target::point( source ) );
            THEN( "pathfinder returns an empty path" ) {
                CHECK( path.empty() );
            }
        }
    }
    clear_map_without_vision();
}

TEST_CASE( "map_route_astar_reaches_the_inclusive_loaded_map_edge", "[map][pathfinding]" )
{
    map &m = get_map();
    clear_map_without_vision();
    const ter_id t_floor( "t_floor" );
    for( const tripoint_bub_ms &point : m.points_on_zlevel( 0 ) ) {
        m.ter_set( point, t_floor );
    }
    clear_map_caches( m );

    const tripoint_bub_ms start( MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 );
    const tripoint_bub_ms avoided_intermediate( start.x(), start.y() + 1, start.z() );
    const tripoint_bub_ms boundary_target( start.x(), MAPSIZE_Y - 1, start.z() );
    const tripoint_bub_ms penultimate_target( start.x(), MAPSIZE_Y - 2, start.z() );
    pathfinding_settings settings;
    settings.max_dist = MAPSIZE_Y;
    settings.max_length = MAPSIZE_Y * 4;
    const auto force_astar = [&avoided_intermediate]( const tripoint_bub_ms & point ) {
        return point == avoided_intermediate;
    };
    const std::vector<tripoint_bub_ms> boundary_route =
        m.route( start, pathfinding_target::point( boundary_target ), settings, force_astar );
    const std::vector<tripoint_bub_ms> penultimate_route =
        m.route( start, pathfinding_target::point( penultimate_target ), settings, force_astar );

    CHECK_FALSE( boundary_route.empty() );
    if( !boundary_route.empty() ) {
        CHECK( boundary_route.back() == boundary_target );
        CHECK( std::find( boundary_route.begin(), boundary_route.end(), avoided_intermediate ) ==
               boundary_route.end() );
    }
    REQUIRE_FALSE( penultimate_route.empty() );
    CHECK( penultimate_route.back() == penultimate_target );
    CHECK( std::find( penultimate_route.begin(), penultimate_route.end(), avoided_intermediate ) ==
           penultimate_route.end() );
    clear_map_without_vision();
}

TEST_CASE( "native route does not repeat exclusion reads for closed cells",
           "[map][pathfinding][route_closed_exclusion]" )
{
    const bool reachable = GENERATE( true, false );
    CAPTURE( reachable );
    small_fake_map storage( ter_str_id( "t_wall" ) );
    map &here = *storage.cast_to_map();
    const tripoint_bub_ms from( 4, 8, 0 );
    const tripoint_bub_ms goal( 16, 8, 0 );
    const tripoint_bub_ms excluded( 7, 8, 0 );
    for( const auto &p : here.points_in_rectangle( {3, 3, 0}, {17, 13, 0} ) ) {
        here.ter_set( p, ter_str_id( "t_floor" ) );
    }
    // Block the first straight-line cell so all callback observations below
    // belong to native graph search, rather than its separate line shortcut.
    here.ter_set( tripoint_bub_ms( 5, 8, 0 ), ter_str_id( "t_wall" ) );
    if( !reachable ) {
        for( int y = 3; y <= 13; ++y ) {
            here.ter_set( tripoint_bub_ms( 12, y, 0 ), ter_str_id( "t_wall" ) );
        }
    }
    pathfinding_settings settings;
    settings.max_dist = 30;
    settings.max_length = 2000;
    const auto unchanged_turn = calendar::turn;
    const auto unchanged_position = get_player_character().pos_abs();
    const int unchanged_moves = get_player_character().get_moves();
    std::map<tripoint_bub_ms, int> visits;
    const auto observed = here.route( from, pathfinding_target::point( goal ), settings,
    [&]( const tripoint_bub_ms &p ) {
        ++visits[p];
        return p == excluded;
    } );
    const auto ordinary = here.route( from, pathfinding_target::point( goal ), settings,
    [&]( const tripoint_bub_ms &p ) {
        return p == excluded;
    } );
    CHECK( observed == ordinary );
    CHECK( observed.empty() != reachable );
    CHECK( std::find( observed.begin(), observed.end(), excluded ) == observed.end() );
    REQUIRE( visits.count( excluded ) == 1 );
    int callbacks = 0;
    int greatest = 0;
    for( const auto &entry : visits ) {
        callbacks += entry.second;
        greatest = std::max( greatest, entry.second );
    }
    CAPTURE( callbacks, visits.size(), greatest, visits.at( excluded ) );
    // Rejected cells are closed immediately. Open frontier cells may still
    // be considered from several parents before the solver finalizes them.
    CHECK( visits.at( excluded ) == 1 );
    CHECK( visits.count( from ) == 0 ); // The expanded origin is already closed.
    // Target acceptance remains the native owner's exception to exclusion.
    CHECK( visits.count( goal ) == 0 );
    if( reachable ) {
        REQUIRE_FALSE( observed.empty() );
        CHECK( observed.back() == goal );
        const auto target_exception = here.route( from, pathfinding_target::point( goal ), settings,
        [&]( const tripoint_bub_ms &p ) {
            return p == excluded || p == goal;
        } );
        CHECK( target_exception == observed );
        auto limited = settings;
        limited.max_dist = 2;
        CHECK( here.route( from, pathfinding_target::point( goal ), limited,
        [&]( const tripoint_bub_ms &p ) { return p == excluded; } ).empty() );
        limited = settings;
        limited.max_length = 1;
        CHECK( here.route( from, pathfinding_target::point( goal ), limited,
        [&]( const tripoint_bub_ms &p ) { return p == excluded; } ).empty() );
    }
    CHECK( here.ter( excluded ) == ter_str_id( "t_floor" ) );
    CHECK( here.ter( tripoint_bub_ms( 5, 8, 0 ) ) == ter_str_id( "t_wall" ) );
    CHECK( here.get_field_intensity( excluded, fd_fire ) == 0 );
    CHECK( calendar::turn == unchanged_turn );
    CHECK( get_player_character().pos_abs() == unchanged_position );
    CHECK( get_player_character().get_moves() == unchanged_moves );
}

TEST_CASE( "native region proves only conservative read-only disconnections",
           "[map][pathfinding][navigation_region]" )
{
    small_fake_map storage( ter_str_id( "t_wall" ) );
    map &here = *storage.cast_to_map();
    const tripoint_bub_ms from( 4, 8, 0 );
    const tripoint_bub_ms goal( 16, 8, 0 );
    for( const auto &p : here.points_in_rectangle( {3, 3, 0}, {17, 13, 0} ) ) {
        here.ter_set( p, ter_str_id( "t_floor" ) );
    }
    here.ter_set( tripoint_bub_ms( 5, 8, 0 ), ter_str_id( "t_wall" ) );
    for( int y = 3; y <= 13; ++y ) {
        here.ter_set( tripoint_bub_ms( 12, y, 0 ), ter_str_id( "t_wall" ) );
    }
    pathfinding_settings settings;
    settings.max_dist = 40;
    settings.max_length = 2000;
    pathfinding_region region;
    int cold_callbacks = 0;
    const auto target = pathfinding_target::point( goal );
    CHECK( here.route( from, target, settings, [&]( const auto & ) {
        ++cold_callbacks;
        return false;
    } ).empty() );
    REQUIRE( cold_callbacks > 0 );
    int certified_callbacks = 0;
    const auto exclude = [&]( const auto & ) { ++certified_callbacks; return false; };
    CHECK( here.route( from, target, settings, exclude, &region ).empty() );
    CHECK( certified_callbacks == 0 );
    CHECK( region.built() );
    CHECK_FALSE( region.inconclusive() );
    const auto capacity = region.storage_bytes();
    CHECK( capacity > 0 );
    CHECK( capacity <= sizeof( int ) * here.getmapsize() * SEEX * here.getmapsize() * SEEY );
    // Same finite map/settings and no edits: another origin reuses the labels.
    CHECK( here.route( from + point::south, target, settings, exclude, &region ).empty() );
    CHECK( certified_callbacks == 0 );
    CHECK( region.storage_bytes() == capacity );
    // A blocked origin can escape natively; it must never be a certificate.
    const tripoint_bub_ms blocked( 5, 8, 0 );
    CHECK( here.route( blocked, target, settings, exclude, &region ) ==
           here.route( blocked, target, settings, exclude ) );

    SECTION( "cold warm and teardown work is bounded without a latency threshold" ) {
        using clock = std::chrono::steady_clock;
        const auto ns = []( auto start ) {
            return std::chrono::duration_cast<std::chrono::nanoseconds>( clock::now() - start ).count();
        };
        const auto cold_start = clock::now();
        std::unique_ptr<pathfinding_region> measured = std::make_unique<pathfinding_region>();
        const auto cold = here.route( from, target, settings, exclude, measured.get() );
        const auto cold_ns = ns( cold_start );
        CHECK( cold.empty() );
        const auto bytes = measured->storage_bytes();
        const auto warm_start = clock::now();
        bool warm_empty = true;
        for( int i = 0; i < 100; ++i ) {
            warm_empty &= here.route( from, target, settings, exclude, measured.get() ).empty();
        }
        const auto warm_ns = ns( warm_start );
        CHECK( warm_empty );
        const auto ordinary_start = clock::now();
        int ordinary_callbacks = 0;
        bool ordinary_empty = true;
        for( int i = 0; i < 100; ++i ) {
            ordinary_empty &= here.route( from, target, settings, [&]( const auto & ) {
                ++ordinary_callbacks;
                return false;
            } ).empty();
        }
        const auto ordinary_ns = ns( ordinary_start );
        CHECK( ordinary_empty );
        const auto destroy_start = clock::now();
        measured.reset();
        const auto destroy_ns = ns( destroy_start );
        INFO( "Mac component only; WALL ns, no Windows attribution: cold=" << cold_ns <<
              " warm100=" << warm_ns << " ordinary100=" << ordinary_ns <<
              " destruction=" << destroy_ns << " retained_label_bytes=" << bytes <<
              " ordinary_callbacks=" << ordinary_callbacks );
        CHECK( ordinary_callbacks > 0 );
        CHECK( bytes == capacity );
    }
    SECTION( "native bounds and straight shortcut precede lazy construction" ) {
        pathfinding_region untouched;
        CHECK_FALSE( here.route( from, pathfinding_target::point( from + point::south ),
                                settings, exclude, &untouched ).empty() );
        CHECK_FALSE( untouched.built() );
        auto short_range = settings;
        short_range.max_dist = 1;
        CHECK( here.route( from, target, short_range, exclude, &untouched ).empty() );
        CHECK_FALSE( untouched.built() );
    }
    SECTION( "same-z endpoints do not hide off-path vertical or climb connections" ) {
        const auto connection = GENERATE( "t_stairs_up", "t_stairs_down", "t_open_air",
                                         "t_chainfence", "t_ramp_up_high", "t_ramp_down_low" );
        const int climb = GENERATE( 0, 100 );
        settings.climb_cost = climb;
        CAPTURE( connection, climb );
        // Outside the endpoint line and the failed route's explored component.
        here.ter_set( tripoint_bub_ms( 17, 13, 0 ), ter_str_id( connection ) );
        pathfinding_region fresh;
        const auto ordinary = here.route( from, target, settings, exclude );
        certified_callbacks = 0;
        CHECK( here.route( from, target, settings, exclude, &fresh ) == ordinary );
        CHECK( fresh.inconclusive() );
        CHECK( fresh.storage_bytes() == 0 );
        CHECK( certified_callbacks > 0 );
    }
    SECTION( "off-path vehicle state makes the entire certificate inconclusive" ) {
        REQUIRE( here.add_vehicle( vproto_id( "bicycle" ), tripoint_bub_ms( 16, 12, 0 ),
                                   0_degrees, 0, veh_spawn_status::UNDAMAGED ) );
        const auto vehicles = here.get_vehicles().size();
        pathfinding_region fresh;
        CHECK( here.route( from, target, settings, exclude, &fresh ) ==
               here.route( from, target, settings, exclude ) );
        CHECK( fresh.inconclusive() );
        CHECK( fresh.storage_bytes() == 0 );
        CHECK( here.get_vehicles().size() == vehicles );
    }
    SECTION( "door bash and directional capabilities are native may-connect" ) {
        const auto door = GENERATE( "t_door_c", "t_door_locked", "t_door_metal_c" );
        const bool opens = GENERATE( false, true );
        const int bash = GENERATE( 0, 100 );
        CAPTURE( door, opens, bash );
        here.ter_set( tripoint_bub_ms( 12, 8, 0 ), ter_str_id( door ) );
        settings.allow_open_doors = opens;
        if( bash ) {
            settings.bash_strength[damage_type_id( "bash" )] = bash;
        }
        // Changed geometry starts a new scope; different settings also rebuild.
        pathfinding_region fresh;
        for( const auto &start : {from, goal} ) {
            const auto end = start == from ? goal : from;
            const auto destination = pathfinding_target::point( end );
            const auto avoid_target = [&]( const auto &p ) { return p == end; };
            CHECK( here.route( start, destination, settings, avoid_target, &fresh ) ==
                   here.route( start, destination, settings, avoid_target ) );
        }
        settings.allow_open_doors = !opens;
        CHECK( here.route( from, target, settings, exclude, &fresh ) ==
               here.route( from, target, settings, exclude ) );
    }
    SECTION( "hazards occupancy costs and target exception remain solver-owned" ) {
        here.ter_set( tripoint_bub_ms( 12, 8, 0 ), ter_str_id( "t_floor" ) );
        here.add_field( tripoint_bub_ms( 10, 8, 0 ), fd_fire, 1, 0_turns );
        pathfinding_region fresh;
        for( const bool avoid_all : {false, true} ) {
            const auto avoid = [&]( const auto &p ) { return avoid_all || p == goal; };
            const auto ordinary = here.route( from, target, settings, avoid );
            CHECK( here.route( from, target, settings, avoid, &fresh ) == ordinary );
            CHECK( ordinary.empty() == avoid_all );
        }
        settings.max_length = 1;
        CHECK( here.route( from, target, settings, exclude, &fresh ) ==
               here.route( from, target, settings, exclude ) );
        CHECK( here.route( from, pathfinding_target::adjacent( goal ), settings, exclude, &fresh ) ==
               here.route( from, pathfinding_target::adjacent( goal ), settings, exclude ) );
        // remove_field marks an entry dead but keeps its clamped intensity
        // until native deletion. This fixture needs the fully removed field.
        here.remove_field( tripoint_bub_ms( 10, 8, 0 ), fd_fire );
        here.delete_field( tripoint_bub_ms( 10, 8, 0 ), fd_fire );
        here.set_pathfinding_cache_dirty( 0 );
        // Real edit/reload/action boundaries discard derived labels.
        here.ter_set( tripoint_bub_ms( 5, 8, 0 ), ter_str_id( "t_floor" ) );
        pathfinding_region after_edit;
        settings.max_length = 2000;
        CHECK_FALSE( here.route( from, target, settings, exclude, &after_edit ).empty() );
        CHECK_FALSE( after_edit.built() ); // Native straight line still wins.
    }
}

TEST_CASE( "map_route_player_around_obstacles", "[map][pathfinding]" )
{
    map &m = setup_map_without_obstacles();
    const Character &pc = place_player_at( tripoint_bub_ms{ 65, 65, 0 } );
    GIVEN( "Map has obstacles between player and target" ) {
        /*
         * Map layout:
         *   . . @ . . .     @=player    .=empty floor
         *   . # # # # .     #=trap or sharp wreckage
         *   . t t t . .     t=tiles adjacent to target center
         *   . t T t . .     T=target center
         */
        const pathfinding_target t = pathfinding_target::adjacent(
                                         tripoint_bub_ms { 65, 68, 0 } );
        const std::vector<tripoint_bub_ms> obstacles = {
            { 64, 66, 0 }, { 65, 66, 0 }, { 66, 66, 0 }, { 67, 66, 0 }
        };
        const std::vector<tripoint_bub_ms> expected_path = {
            { 64, 65, 0 }, { 63, 66, 0 }, { 64, 67, 0 }
        };
        GIVEN( "Obstacles are traps" ) {
            place_traps( m, obstacles );
            WHEN( "map::route does pathfinding" ) {
                const std::vector<tripoint_bub_ms> path = m.route( pc, t );
                THEN( "route avoids the traps" ) {
                    CHECK( path == expected_path );
                }
            }
            m.clear_traps();
        }
        GIVEN( "Obstacles are sharp wreckage" ) {
            place_wreckage( m, obstacles );
            WHEN( "map::route does pathfinding" ) {
                const std::vector<tripoint_bub_ms> path = m.route( pc, t );
                THEN( "route avoids the sharp wreckage" ) {
                    CHECK( path == expected_path );
                }
            }
        }
    }

    GIVEN( "An obstacle course between player and target" ) {
        /*
         * Map layout:
         * # # # # # # . . .
         * . . . . . # . # .    #=obstacle
         * . . . # . # . # .    @=player
         * . . @ # . . . # 1    1=target
         * # # # # # # # # .
         */
        place_obstacle( m, {
            { 63, 62, 0 }, { 63, 66, 0 },
            { 64, 62, 0 }, { 64, 66, 0 },
            { 65, 62, 0 }, { 65, 66, 0 },
            { 66, 62, 0 }, { 66, 64, 0 }, { 66, 65, 0 }, { 66, 66, 0 },
            { 67, 62, 0 }, { 67, 66, 0 },
            { 68, 62, 0 }, { 68, 63, 0 }, { 68, 64, 0 }, { 68, 66, 0 },
            { 69, 66, 0 },
            { 70, 63, 0 }, { 70, 64, 0 }, { 70, 65, 0 }, { 70, 66, 0 },
        } );
        const tripoint_bub_ms target1{ 71, 65, 0 };
        WHEN( "map::route does pathfinding of player to target" ) {
            const std::vector<tripoint_bub_ms> path =
                m.route( pc, pathfinding_target::point( target1 ) );
            THEN( "path avoids the obstacles and ends at target" ) {
                CHECK( path[0] == tripoint_bub_ms{ 65, 64, 0 } );
                CHECK( path[1] == tripoint_bub_ms{ 66, 63, 0 } );
                CHECK( path[2] == tripoint_bub_ms{ 67, 64, 0 } );
                CHECK( path[3] == tripoint_bub_ms{ 68, 65, 0 } );
                CHECK( path[4] == tripoint_bub_ms{ 69, 64, 0 } );
                CHECK( path[5] == tripoint_bub_ms{ 69, 63, 0 } );
                CHECK( path[6] == tripoint_bub_ms{ 70, 62, 0 } );
                CHECK( path[7] == tripoint_bub_ms{ 71, 63, 0 } );
                CHECK( path[8] == tripoint_bub_ms{ 71, 64, 0 } );
                CHECK( path[9] == tripoint_bub_ms{ 71, 65, 0 } );
                CHECK( path.size() == 10 );
            }
        }

        const tripoint_bub_ms target2{ 68, 64, 0 };
        REQUIRE( !m.is_transparent( target2 ) );
        WHEN( "map::route does pathfinding of player to a target tile that is not walkable, with target radius 2" ) {
            const std::vector<tripoint_bub_ms> path =
                m.route( pc, pathfinding_target::radius( target2, 2 ) );
            THEN( "path avoids the obstacles and ends 2 tiles from target" ) {
                const std::vector<tripoint_bub_ms> expected_path = {
                    { 65, 64, 0 }, { 66, 63, 0 }
                };
                CHECK( path == expected_path );
            }
        }
    }
    clear_map_without_vision();
}

TEST_CASE( "map_route_player_into_danger", "[map][pathfinding]" )
{
    map &m = setup_map_without_obstacles();
    const Character &pc = place_player_at( tripoint_bub_ms{ 65, 65, 0 } );
    GIVEN( "Map has obstacles around player, and target is not reachable by flat ground" ) {
        /*
         * Map layout:
         *   . # # # .     #=trap or sharp wreckage
         *   . # @ # .     @=player
         *   . # # # .
         *   . . . . .     .=empty floor
         *   . . t . .     t=target
         */
        const pathfinding_target t = pathfinding_target::point(
                                         tripoint_bub_ms { 65, 68, 0 } );
        const std::vector<tripoint_bub_ms> obstacles = {
            { 64, 64, 0 }, { 65, 64, 0 }, { 66, 64, 0 },
            { 64, 65, 0 },                { 66, 65, 0 },
            { 64, 66, 0 }, { 65, 66, 0 }, { 66, 66, 0 }
        };
        const std::vector<tripoint_bub_ms> expected_path = {
            { 65, 66, 0 }, { 65, 67, 0 }, { 65, 68, 0 }
        };
        GIVEN( "Obstacles are traps" ) {
            place_traps( m, obstacles );
            WHEN( "map::route does pathfinding" ) {
                const std::vector<tripoint_bub_ms> path = m.route( pc, t );
                THEN( "route goes through the traps" ) {
                    CHECK( path == expected_path );
                }
            }
            m.clear_traps();
        }
        GIVEN( "Obstacles are sharp wreckage" ) {
            place_wreckage( m, obstacles );
            WHEN( "map::route does pathfinding" ) {
                const std::vector<tripoint_bub_ms> path = m.route( pc, t );
                THEN( "route goes through the sharp wreckage" ) {
                    CHECK( path == expected_path );
                }
            }
        }
    }
    clear_map_without_vision();
}

TEST_CASE( "map_route_player_up_down_stairs", "[map][pathfinding]" )
{
    map &m = setup_map_without_obstacles();
    const ter_id t_stairs_up( "t_stairs_up" );
    const ter_id t_stairs_down( "t_stairs_down" );
    const ter_id t_floor( "t_floor" );
    const Character &pc = place_player_at( tripoint_bub_ms{ 65, 65, 0 } );
    GIVEN( "Map with stairs going up" ) {
        /*
         * Map layout:
         *   . . . . . . .    .=empty floor
         *   . @ . < . t .    @=player      <=stairs going up
         *   . . . . . . .    t=target (one z-level above)
         */
        m.ter_set( tripoint_bub_ms{ 67, 65, 0 }, t_stairs_up );
        m.ter_set( tripoint_bub_ms{ 67, 65, 1 }, t_stairs_down );
        m.ter_set( tripoint_bub_ms{ 68, 65, 1 }, t_floor );
        m.ter_set( tripoint_bub_ms{ 69, 65, 1 }, t_floor );
        clear_map_caches( m );
        WHEN( "map::route does pathfinding" ) {
            const pathfinding_target t = pathfinding_target::point(
                                             tripoint_bub_ms { 69, 65, 1 } );
            const std::vector<tripoint_bub_ms> path = m.route( pc, t );
            THEN( "route goes up the stairs" ) {
                const std::vector<tripoint_bub_ms> expected_path = {
                    { 66, 65, 0 }, { 67, 65, 0 }, { 67, 65, 1 },
                    { 68, 65, 1 }, { 69, 65, 1 }
                };
                CHECK( path == expected_path );
            }
        }
    }
    GIVEN( "Map with stairs going down" ) {
        /*
         * Map layout:
         *   . . . . . . .    .=empty floor
         *   . @ . > . t .    @=player      >=stairs going down
         *   . . . . . . .    t=target (one z-level below)
         */
        m.ter_set( tripoint_bub_ms{ 67, 65, 0 }, t_stairs_down );
        m.ter_set( tripoint_bub_ms{ 67, 65, -1 }, t_stairs_up );
        m.ter_set( tripoint_bub_ms{ 68, 65, -1 }, t_floor );
        m.ter_set( tripoint_bub_ms{ 69, 65, -1 }, t_floor );
        clear_map_caches( m );
        WHEN( "map::route does pathfinding" ) {
            const pathfinding_target t = pathfinding_target::point(
                                             tripoint_bub_ms { 69, 65, -1 } );
            const std::vector<tripoint_bub_ms> path = m.route( pc, t );
            THEN( "route goes down the stairs" ) {
                const std::vector<tripoint_bub_ms> expected_path = {
                    { 66, 65, 0 }, { 67, 65, 0 }, { 67, 65, -1 },
                    { 68, 65, -1 }, { 69, 65, -1 }
                };
                CHECK( path == expected_path );
            }
        }
    }
    clear_map_without_vision();
}

TEST_CASE( "map_route_player_into_unreachable_tiles", "[map][pathfinding]" )
{
    map &m = setup_map_without_obstacles();
    const Character &pc = place_player_at( tripoint_bub_ms{ 65, 65, 0 } );
    const tripoint_bub_ms not_passable = { 68, 65, 0 };
    GIVEN( "Map has unpassable tiles as target" ) {
        /*
         * Map layout:
         *   . . . . . .    .=empty floor
         *   . @ . . # .    @=player
         *   . . . . . .    #=solid wall, is also the target
         */
        place_obstacle( m, { not_passable } );
        WHEN( "map::route does pathfinding to a target tile that is not passable" ) {
            const std::vector<tripoint_bub_ms> path = m.route( pc, pathfinding_target::point( not_passable ) );
            THEN( "it does not find any route" ) {
                CHECK( path.empty() );
            }
        }
        WHEN( "map::route does pathfinding to any adjacent tile of an unpassable tile" ) {
            const std::vector<tripoint_bub_ms> path = m.route( pc,
                    pathfinding_target::adjacent( not_passable ) );
            THEN( "route ends on one of the adjacent tiles" ) {
                const std::vector<tripoint_bub_ms> expected_path = {
                    { 66, 65, 0 }, { 67, 65, 0 }
                };
                CHECK( path == expected_path );
            }
        }
    }
    GIVEN( "Player is surrounded by walls" ) {
        /*
         * Map layout:
         *   # # # . . .    .=empty floor
         *   # @ # . t .    @=player     t=target
         *   # # # . . .    #=solid wall
         */
        const std::vector<tripoint_bub_ms> obstacles = {
            { 64, 64, 0 }, { 65, 64, 0 }, { 66, 64, 0 },
            { 64, 65, 0 },                { 66, 65, 0 },
            { 64, 66, 0 }, { 65, 66, 0 }, { 66, 66, 0 }
        };
        place_obstacle( m, obstacles );
        WHEN( "map::route does pathfinding" ) {
            const std::vector<tripoint_bub_ms> path = m.route( pc,
                    pathfinding_target::adjacent( not_passable ) );
            THEN( "it does not find any route" ) {
                CHECK( path.empty() );
            }
        }
    }
    clear_map_without_vision();
}

TEST_CASE( "map_route_mon_around_danger", "[map][pathfinding]" )
{
    map &m = setup_map_without_obstacles();
    const monster &mon = spawn_test_monster( "mon_mi_go", tripoint_bub_ms{ 10, 10, 0 } );
    GIVEN( "Map has obstacles between mi-go and target" ) {
        /*
         * Map layout:
         *   . # # # . .     #=trap, sharp wreckage or fire
         *   . # & # . t     &=mi-go
         *   . # . # . .     t=target
         *   . . . . . .
         */
        const pathfinding_target t = pathfinding_target::point(
                                         tripoint_bub_ms { 13, 10, 0 } );
        const std::vector<tripoint_bub_ms> obstacles = {
            { 9, 9,  0 }, { 10, 9,  0 }, { 11, 9,  0 },
            { 9, 10, 0 },                { 11, 10, 0 },
            { 9, 11, 0 },                { 11, 11, 0 }
        };
        const std::vector<tripoint_bub_ms> expected_path = {
            { 10, 11, 0 }, { 11, 12, 0 }, { 12, 11, 0 }, { 13, 10, 0 }
        };
        GIVEN( "Obstacles are traps" ) {
            place_traps( m, obstacles );
            WHEN( "map::route does pathfinding for mi-go" ) {
                const std::vector<tripoint_bub_ms> path = m.route( mon, t );
                THEN( "route avoids the traps" ) {
                    CHECK( path == expected_path );
                }
            }
            m.clear_traps();
        }
        GIVEN( "Obstacles are sharp wreckage" ) {
            place_wreckage( m, obstacles );
            WHEN( "map::route does pathfinding for mi-go" ) {
                const std::vector<tripoint_bub_ms> path = m.route( mon, t );
                THEN( "route avoids the sharp wreckage" ) {
                    CHECK( path == expected_path );
                }
            }
            for( const tripoint_bub_ms &p : obstacles ) {
                m.furn_clear( p );
            }
        }
        GIVEN( "Obstacles are fire" ) {
            place_fires( m, obstacles );
            WHEN( "map::route does pathfinding for mi-go" ) {
                const std::vector<tripoint_bub_ms> path = m.route( mon, t );
                THEN( "route avoids the fire" ) {
                    CHECK( path == expected_path );
                }
            }
            for( const tripoint_bub_ms &p : obstacles ) {
                m.clear_fields( p );
            }
        }
    }
    clear_map_without_vision();
}

TEST_CASE( "retained paths use current native costs and refuse nonlocal edges",
           "[map][pathfinding][navigation_segment]" )
{
    small_fake_map storage( ter_str_id( "t_floor" ) );
    map &here = *storage.cast_to_map();
    const tripoint_bub_ms from( 4, 4, 0 );
    const tripoint_bub_ms goal( 10, 4, 0 );
    const tripoint_bub_ms changed( 7, 4, 0 );
    pathfinding_settings settings;
    settings.max_dist = 20;
    settings.max_length = 2000;
    const auto turn = calendar::turn;
    const auto clear = []( const tripoint_bub_ms & ) { return false; };
    const auto path = here.route( from, pathfinding_target::point( goal ), settings );
    REQUIRE( path.size() == 6 );
    const auto flat = here.validate_route( from, path, settings, clear );
    REQUIRE( flat );
    CHECK( *flat == std::vector<int>( 6, 2 ) );
    CHECK_FALSE( here.validate_route( from, {}, settings, clear ) );
    CHECK_FALSE( here.validate_route( from, {from}, settings, clear ) );
    CHECK_FALSE( here.validate_route( from, {from + point::east * 2}, settings, clear ) );
    CHECK_FALSE( here.validate_route( from, {from + tripoint::above}, settings, clear ) );
    CHECK_FALSE( here.validate_route( from, path, settings,
    [&]( const tripoint_bub_ms &p ) { return p == changed; } ) );
    auto limited = settings;
    limited.max_dist = 2;
    CHECK_FALSE( here.validate_route( from, path, limited, clear ) );
    limited = settings;
    limited.max_length = 3;
    CHECK_FALSE( here.validate_route( from, path, limited, clear ) );
    here.ter_set( changed, ter_str_id( "t_wall" ) );
    CHECK_FALSE( here.validate_route( from, path, settings, clear ) );
    const auto detour = here.route( from, pathfinding_target::point( goal ), settings );
    REQUIRE_FALSE( detour.empty() );
    CHECK( here.validate_route( from, detour, settings, clear ) );
    here.ter_set( changed, ter_str_id( "t_door_c" ) );
    CHECK_FALSE( here.validate_route( from, path, settings, clear ) );
    settings.allow_open_doors = true;
    const auto door = here.validate_route( from, path, settings, clear );
    REQUIRE( door );
    CHECK( ( *door )[2] == 4 );
    here.ter_set( changed, ter_str_id( "t_door_o" ) );
    const auto opened = here.validate_route( from, path, settings, clear );
    REQUIRE( opened );
    CHECK( *opened != *door );
    here.ter_set( changed, ter_str_id( "t_floor" ) );
    here.trap_set( changed, trap_id( "tr_beartrap" ) );
    settings.avoid_traps = true;
    const auto trap = here.validate_route( from, path, settings, clear );
    REQUIRE( trap );
    CHECK( ( *trap )[2] >= 500 );
    here.ter_set( changed, ter_str_id( "t_open_air" ) );
    CHECK_FALSE( here.validate_route( from, path, settings, clear ) );
    CHECK( calendar::turn == turn );
}
