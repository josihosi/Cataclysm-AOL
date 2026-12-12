#include "cata_catch.h"

#include "bandit_live_world.h"
#include "calendar.h"
#include "character.h"
#include "do_turn.h"
#include "faction.h"
#include "game.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "mapbuffer.h"
#include "npc.h"
#include "overmapbuffer.h"
#include "physical_navigation.h"
#include "player_helpers.h"
#include "cata_scope_helpers.h"
#include "type_id.h"

TEST_CASE( "native hostile boundary step respects blockage and charges movement",
           "[overmap_party_travel][hostile_boundary]" )
{
    clear_npcs();
    clear_map();
    on_out_of_scope cleanup( []() {
        clear_npcs();
    } );
    map &here = get_map();
    npc &traveler = spawn_npc( point_bub_ms( 60, 60 ), "test_talker" );
    const tripoint_abs_ms origin = traveler.pos_abs();
    const tripoint_abs_ms destination = origin + point::east;
    const tripoint_bub_ms tile = here.get_bub( destination );
    here.ter_set( tile, ter_str_id( "t_wall" ) );
    traveler.set_moves( 100 );
    CHECK( physical_navigation::step_npc_boundary( traveler, destination ) ==
           physical_navigation::boundary_action::refused );
    CHECK( traveler.pos_abs() == origin );
    CHECK( traveler.get_moves() == 100 );

    here.ter_set( tile, ter_str_id( "t_grass" ) );
    npc &blocker = spawn_npc( tile.xy(), "test_talker" );
    const character_id blocker_id = blocker.getID();
    CHECK( physical_navigation::step_npc_boundary( traveler, destination ) ==
           physical_navigation::boundary_action::refused );
    CHECK( traveler.pos_abs() == origin );
    CHECK( traveler.get_moves() == 100 );
    g->remove_npc( blocker_id );
    overmap_buffer.remove_npc( blocker_id );

    CHECK( physical_navigation::step_npc_boundary( traveler, destination ) ==
           physical_navigation::boundary_action::moved );
    CHECK( traveler.pos_abs() == destination );
    CHECK( traveler.get_moves() < 100 );
}

TEST_CASE( "hostile boundary retries a changed physical edge without repeated reads",
           "[overmap_party_travel][hostile_boundary]" )
{
    clear_npcs();
    clear_map();
    const auto previous_world = overmap_buffer.global_state.bandit_live_world;
    const auto previous_turn = calendar::turn;
    on_out_of_scope cleanup( [&]() {
        overmap_buffer.global_state.bandit_live_world = previous_world;
        calendar::turn = previous_turn;
        clear_npcs();
    } );
    map &here = get_map();
    npc &traveler = spawn_npc( point_bub_ms( 60, 60 ), "test_talker" );
    const auto original = traveler.pos_abs();
    const tripoint_bub_ms edge( here.getmapsize() * SEEX - 1, 60, traveler.posz() );
    traveler.spawn_at_precise( here.get_abs( edge ) );
    const auto origin = traveler.pos_abs();
    const auto destination = origin + point::east;
    const auto origin_omt = project_to<coords::omt>( origin );
    const auto next_omt = origin_omt + point::east;
    const auto goal = origin_omt + point( 3, 0 );
    traveler.goal = goal;
    traveler.omt_path = { goal, next_omt, origin_omt };
    traveler.set_mission( NPC_MISSION_TRAVELLING );
    traveler.set_moves( 100 );
    bandit_live_world::site_record site;
    site.site_id = "hostile-boundary-test";
    site.anchor = origin_omt + point( -2, 0 );
    bandit_live_world::member_record member;
    member.npc_id = traveler.getID();
    member.state = bandit_live_world::member_state::outbound;
    site.members.push_back( member );
    auto &operation = site.active_hostile_operation;
    operation.operation_kind = bandit_live_world::hostile_operation_kind::raid;
    operation.phase = bandit_live_world::hostile_operation_phase::approaching;
    auto &outing = operation.reservation;
    outing.kind = bandit_live_world::outing_kind::hostile_operation;
    outing.activity_id = "hostile-boundary-test:1";
    outing.camp_id = site.site_id;
    outing.generation = 1;
    outing.member_ids = { traveler.getID() };
    outing.shared_route = { site.anchor, goal };
    outing.phase = bandit_live_world::scout_phase::outbound;
    outing.owner = bandit_live_world::simulation_owner::abstract;
    outing.last_advanced_minutes = 0;
    overmap_buffer.global_state.bandit_live_world.sites = { site };
    REQUIRE( bandit_live_world::active_operation_duty_site_for(
                 overmap_buffer.global_state.bandit_live_world, traveler.getID() ) );

    physical_navigation::step_read request;
    request.position = origin;
    request.missing_geometry = destination;
    if( !MAPBUFFER.lookup_submap_existing( project_to<coords::sm>( destination ) ) ) {
        REQUIRE( physical_navigation::acquire_movement_geometry( origin, request ) );
    }
    const auto tile_omt = project_to<coords::omt>( destination );
    const auto tile_local = project_remain<coords::omt>( destination ).remainder_tripoint;
    tinymap outside;
    outside.load( tile_omt, false );
    const auto old_terrain = outside.ter( tile_local );
    on_out_of_scope restore_tile( [&]() {
        outside.ter_set( tile_local, old_terrain );
        traveler.spawn_at_precise( original );
    } );
    outside.ter_set( tile_local, ter_str_id( "t_wall" ) );
    submap_load_counts counts;
    scoped_submap_load_counter counted( counts );
    CHECK_FALSE( live_bandit_hostile_boundary_step( traveler, here ) );
    REQUIRE( counts.lookup_calls > 0 );
    const auto first_reads = counts.lookup_calls;
    for( int tick = 0; tick < 2; ++tick ) {
        calendar::turn += 1_turns;
        CHECK_FALSE( live_bandit_hostile_boundary_step( traveler, here ) );
    }
    CHECK( counts.lookup_calls == first_reads );
    CHECK( traveler.pos_abs() == origin );
    CHECK( traveler.get_moves() == 100 );
    outside.ter_set( tile_local, ter_str_id( "t_grass" ) );
    calendar::turn += 11_turns;
    CHECK( live_bandit_hostile_boundary_step( traveler, here ) );
    CHECK( counts.lookup_calls > first_reads );
    CHECK( traveler.pos_abs() == destination );
    CHECK( traveler.get_moves() < 100 );
}

TEST_CASE( "incoming native movement stops when ownership changes between tiles",
           "[overmap_party_travel][hostile_boundary][incoming_ownership]" )
{
    const bool invalidate_on_entry = GENERATE( false, true );
    clear_npcs();
    clear_map();
    on_out_of_scope cleanup( []() {
        clear_npcs();
    } );
    map &here = get_map();
    npc &traveler = spawn_npc( point_bub_ms( 60, 60 ), "test_talker" );
    const character_id id = traveler.getID();
    on_out_of_scope remove_body( [&]() {
        if( overmap_buffer.find_npc( id ) ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );
    const auto body = overmap_buffer.find_npc( id );
    REQUIRE( body );
    g->remove_npc( id );
    int boundary_y = 24;
    while( project_to<coords::omt>( here.get_abs( tripoint_bub_ms( 0, boundary_y - 1,
                                    traveler.posz() ) ) ) !=
           project_to<coords::omt>( here.get_abs( tripoint_bub_ms( 0, boundary_y + 1, traveler.posz() ) ) ) ) {
        ++boundary_y;
    }
    const auto edge = here.get_abs( tripoint_bub_ms( 0, boundary_y, traveler.posz() ) );
    const auto outside = edge + point::west * ( invalidate_on_entry ? 1 : 3 );
    physical_navigation::step_read needed;
    needed.position = edge;
    needed.missing_geometry = edge + point::west;
    if( !MAPBUFFER.lookup_submap_existing( project_to<coords::sm>( *needed.missing_geometry ) ) ) {
        REQUIRE( physical_navigation::acquire_movement_geometry( edge, needed ) );
    }
    tinymap remote;
    remote.load( project_to<coords::omt>( outside ), false );
    struct original_tile {
        tripoint_omt_ms position;
        ter_id terrain;
        furn_id furniture;
    };
    std::vector<original_tile> original;
    for( int x = -3; x <= -1; ++x ) {
        for( int y = -1; y <= 1; ++y ) {
            const auto absolute = edge + point( x, y );
            REQUIRE( project_to<coords::omt>( absolute ) == project_to<coords::omt>( outside ) );
            const auto local = project_remain<coords::omt>( absolute ).remainder_tripoint;
            original.push_back( { local, remote.ter( local ), remote.furn( local ) } );
            remote.ter_set( local, ter_str_id( "t_grass" ) );
            remote.furn_set( local, furn_str_id::NULL_ID() );
        }
    }
    on_out_of_scope restore_tiles( [&]() {
        for( const auto &tile : original ) {
            remote.ter_set( tile.position, tile.terrain );
            remote.furn_set( tile.position, tile.furniture );
        }
    } );
    traveler.travel_overmap( outside );
    REQUIRE_FALSE( traveler.is_active() );
    int checks = 0;
    const auto result = physical_navigation::move_npc_into_loaded_area(
                            traveler, here, project_to<coords::omt>( edge ), 10000,
    [&]() {
        ++checks;
        return invalidate_on_entry ? !here.inbounds( traveler.pos_abs() ) : checks <= 2;
    } );
    CHECK( result.interrupted );
    CHECK( result.moved );
    CHECK( result.entered == invalidate_on_entry );
    CHECK( here.inbounds( traveler.pos_abs() ) == invalidate_on_entry );
    CHECK( rl_dist( traveler.pos_abs(), outside ) == 1 );
    CHECK( checks >= 3 );
}

TEST_CASE( "incoming native movement estimates an unvisited ordinary approach",
           "[overmap_party_travel][hostile_boundary]" )
{
    clear_map();
    on_out_of_scope cleanup( []() {
        clear_npcs();
    } );
    map &here = get_map();
    npc &traveler = spawn_npc( point_bub_ms( 60, 60 ), "test_talker" );
    g->remove_npc( traveler.getID() );
    const int last = here.getmapsize() * SEEX - 1;
    const tripoint_bub_ms boundary( last, 48, traveler.posz() );
    const auto entry = here.get_abs( boundary );
    // The loaded edge can be the last square of an OMT. A full OMT
    // preserves the offset and always lands in the adjacent unloaded tile.
    const auto origin = entry + point::east * ( 2 * SEEX );
    const auto origin_omt = project_to<coords::omt>( origin );
    const auto entry_omt = project_to<coords::omt>( entry );
    REQUIRE( origin_omt == entry_omt + point::east );
    const auto terrain = overmap_buffer.ter( origin_omt );
    const auto entry_terrain = overmap_buffer.ter( entry_omt );
    on_out_of_scope restore_terrain( [&]() {
        overmap_buffer.ter_set( origin_omt, terrain );
        overmap_buffer.ter_set( entry_omt, entry_terrain );
    } );
    for( int y = 0; y <= last; ++y ) {
        here.ter_set( tripoint_bub_ms( last, y, traveler.posz() ), ter_str_id( "t_wall" ) );
    }
    traveler.travel_overmap( origin );
    REQUIRE_FALSE( traveler.is_active() );
    REQUIRE_FALSE( MAPBUFFER.lookup_submap_cached( project_to<coords::sm>( origin ) ) );
    detailed_map_entry_counts maps;
    submap_load_counts submaps;
    scoped_detailed_map_entry_counter count_maps( maps );
    scoped_submap_load_counter count_submaps( submaps );
    const auto enter = [&]() {
        return physical_navigation::move_npc_into_loaded_area( traveler, here, entry_omt,
        20000, []() {
            return true;
        } );
    };
    overmap_buffer.ter_set( origin_omt, oter_str_id( "river_center" ) );
    CHECK_FALSE( enter().acted );
    CHECK( traveler.pos_abs() == origin );
    overmap_buffer.ter_set( origin_omt, oter_str_id( "forest" ) );
    overmap_buffer.ter_set( entry_omt, oter_str_id( "field" ) );
    CHECK_FALSE( enter().acted );
    CHECK( traveler.pos_abs() == origin );
    here.ter_set( boundary, ter_str_id( "t_grass" ) );
    const auto entered = enter();
    CHECK( entered.moved );
    CHECK( entered.entered );
    CHECK( traveler.pos_abs() == entry );
    CHECK( overmap_buffer.find_npc( traveler.getID() ).get() == &traveler );
    CHECK_FALSE( MAPBUFFER.lookup_submap_cached( project_to<coords::sm>( origin ) ) );
    CHECK( submaps.lookup_calls == 0 );
    CHECK( submaps.deserialize_calls == 0 );
    CHECK( maps.loads + maps.saves + maps.generations == 0 );
}

TEST_CASE( "unloading an NPC retires the last local combat target",
           "[npc][hostile_boundary][unloaded_combat_target]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    on_out_of_scope cleanup( []() {
        clear_npcs();
    } );

    Character &player = get_player_character();
    npc &traveler = spawn_npc( player.pos_bub().xy() + point::south, "thug" );
    const auto body = overmap_buffer.find_npc( traveler.getID() );
    REQUIRE( body.get() == &traveler );
    traveler.regen_ai_cache();
    REQUIRE( traveler.current_target() == &player );
    REQUIRE( traveler.get_ai_danger() > 0.0f );

    // A long teleport can leave the same player alive while the NPC travels offscreen.
    traveler.on_unload();
    g->remove_npc( traveler.getID() );
    CHECK_FALSE( traveler.is_active() );
    CHECK( traveler.current_target() == nullptr );
    CHECK( traveler.get_ai_danger() == 0.0f );

    // Once loaded, a genuine threat must still be acquired normally.
    g->load_npcs();
    REQUIRE( traveler.is_active() );
    traveler.regen_ai_cache();
    CHECK( traveler.current_target() == &player );
    CHECK( traveler.get_ai_danger() > 0.0f );
}

TEST_CASE( "a split rally can cross the map edge without holding departure",
           "[overmap_party_travel][hostile_boundary][split_rally]" )
{
    using namespace bandit_live_world;
    const auto kind = GENERATE( hostile_operation_kind::shakedown, hostile_operation_kind::raid );
    clear_npcs();
    clear_map();
    auto &world = overmap_buffer.global_state.bandit_live_world;
    const auto previous_world = world;
    const auto previous_turn = calendar::turn;
    on_out_of_scope cleanup( [&]() {
        world = previous_world;
        calendar::turn = previous_turn;
        clear_npcs();
    } );
    calendar::turn = calendar::start_of_cataclysm + 23_hours;
    map &here = get_map();
    const int last = here.getmapsize() * SEEX - 1;
    const auto east_edge = here.get_abs( tripoint_bub_ms( last, 54, 0 ) );
    const bool east = project_to<coords::omt>( east_edge ) ==
                      project_to<coords::omt>( east_edge + point::east );
    const auto inward = east ? point::west : point::east;
    const tripoint_bub_ms edge( east ? last : 0, 54, 0 );
    const auto origin = here.get_abs( edge ) - inward;
    const auto rally = project_to<coords::omt>( origin );
    REQUIRE( rally == project_to<coords::omt>( here.get_abs( edge ) ) );
    tinymap remote;
    remote.load( rally, false );
    const auto tile = project_remain<coords::omt>( origin ).remainder_tripoint;
    const auto terrain = remote.ter( tile );
    const auto furniture = remote.furn( tile );
    on_out_of_scope restore( [&]() {
        remote.ter_set( tile, terrain );
        remote.furn_set( tile, furniture );
    } );
    remote.ter_set( tile, ter_str_id( "t_grass" ) );
    remote.furn_set( tile, furn_str_id::NULL_ID() );
    npc &peer = spawn_npc( edge.xy() + inward * 4, "test_talker" );
    npc &traveler = spawn_npc( point_bub_ms( 60, 60 ), "test_talker" );
    const auto id = traveler.getID();
    g->remove_npc( id );
    on_out_of_scope remove_traveler( [&]() {
        g->remove_npc( id );
        overmap_buffer.remove_npc( id );
    } );
    traveler.travel_overmap( origin );
    traveler.goal = rally;
    traveler.set_mission( NPC_MISSION_TRAVELLING );
    REQUIRE_FALSE( traveler.is_active() );
    REQUIRE( peer.is_active() );
    REQUIRE( peer.pos_abs_omt() == rally );

    site_record site;
    site.site_id = "split-rally";
    site.anchor = rally - inward;
    auto &op = site.active_hostile_operation;
    op.operation_kind = kind;
    op.phase = hostile_operation_phase::outbound;
    op.has_rally = true;
    op.rally_omt = rally;
    auto &party = op.reservation;
    party.kind = outing_kind::hostile_operation;
    party.activity_id = "split-rally:1";
    party.camp_id = site.site_id;
    party.generation = 1;
    party.phase = scout_phase::outbound;
    party.owner = simulation_owner::abstract;
    party.last_advanced_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm -
                                  5_minutes );
    party.activation.last_world_turn = to_turns<int>( calendar::turn - calendar::start_of_cataclysm );
    party.activation.active_turns = to_turns<int>( 5_minutes );
    const int distance = kind == hostile_operation_kind::raid ? 5 : 3;
    for( int i = -1; i <= distance; ++i ) {
        party.shared_route.push_back( rally + inward * i );
    }
    party.member_ids = { peer.getID(), id };
    for( const auto member_id : party.member_ids ) {
        member_record member;
        member.npc_id = member_id;
        member.state = member_state::outbound;
        site.members.push_back( member );
        party.coarse_member_work[member_id].serviced_active_turns = 0;
    }
    REQUIRE( live_bandit_hostile_travelling_to_rally( site ) );
    bool expect_entry = false;
    bool solo = false;
    SECTION( "a free crossing uses the rally interval" ) {
        expect_entry = true;
    }
    SECTION( "a serviced interval cannot pay for another step" ) {
        party.coarse_member_work[id].serviced_active_turns = party.activation.active_turns;
    }
    SECTION( "an unrelated local NPC does not pull a solo traveler in" ) {
        solo = true;
        party.member_ids = { id };
        party.coarse_member_work.erase( peer.getID() );
        site.members.erase( site.members.begin() );
    }
    SECTION( "an incapacitated traveler stays put" ) {
        traveler.add_effect( efftype_id( "stunned" ), 10_minutes );
        REQUIRE( traveler.duty_incapacitated() );
    }
    SECTION( "a blocked edge cannot be skipped" ) {
        for( int y = 0; y <= last; ++y ) {
            here.ter_set( tripoint_bub_ms( edge.x(), y, 0 ), ter_str_id( "t_wall" ) );
        }
    }

    world.sites = { site };
    process_overmap_npc_move_for_test();
    REQUIRE_FALSE( world.sites.empty() );
    const auto &current = world.sites.front().active_hostile_operation;
    REQUIRE( current.phase == hostile_operation_phase::rallying );
    CHECK( traveler.is_active() == expect_entry );
    CHECK( traveler.pos_abs_omt() == rally );
    CHECK( rl_dist( traveler.pos_abs(), origin ) == ( expect_entry ? 1 : 0 ) );
    CHECK( current.reservation.coarse_member_work.at( id ).serviced_active_turns ==
           ( solo ? 0 : current.reservation.activation.active_turns ) );
    calendar::turn += 5_minutes;
    process_overmap_npc_move_for_test();
    CHECK( world.sites.front().active_hostile_operation.phase == hostile_operation_phase::approaching );
    CHECK( traveler.goal == party.shared_route.back() );
    if( !solo ) {
        CHECK( peer.goal == party.shared_route.back() );
    }
}
