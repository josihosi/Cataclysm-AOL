// Included from bandit_live_world_test.cpp to share its retained scene and teardown.
#include "avatar_action.h"
#include "factory_scout.h"
#include "harness_creature_debug.h"

namespace
{
using bubble_positions = std::array<tripoint_abs_ms, 2>;

bubble_positions bubble_read_pair( r055_scene &scene )
{
    const auto &outing = scene.site().active_outing;
    bubble_positions result;
    std::ostringstream line;
    line << "BUBBLE_STEP turn=" << to_turn<int>( calendar::turn )
         << " player=" << get_avatar().pos_abs() << " origin=" << get_map().get_abs_sub()
         << " owner=" << ( outing.owner == bandit_live_world::simulation_owner::local ?
                           "local" : "abstract" ) << " epoch=" << outing.handoff_epoch
         << " phase=" << static_cast<int>( outing.phase ) << " wp=" << outing.waypoint_index
         << " physical=" << outing.actor_route_waypoint << " watch=" << outing.selected_watch_omt;
    for( int i = 0; i < 2; ++i ) {
        const character_id id( 4 + i );
        npc &actor = scene.actor( 4 + i );
        const auto &stored = overmap_buffer.get( point_abs_om( 0, 0 ) ).get_npcs();
        const int copies = std::count_if( stored.begin(), stored.end(), [&]( const auto & p ) {
            return p->getID() == id;
        } );
        int active = 0;
        for( npc &loaded : g->all_npcs() ) {
            if( loaded.getID() == id ) {
                REQUIRE( &loaded == &actor );
                ++active;
            }
        }
        result[i] = actor.pos_abs();
        line << " id=" << id.get_value() << " ms=" << result[i] << " active=" << active
             << " copies=" << copies << " goal=" << actor.goal << " path=" << actor.omt_path.size()
             << " moves=" << actor.get_moves() << " dead=" << actor.is_dead()
             << " sleep=" << actor.in_sleep_state() << " attitude=" << static_cast<int>( actor.get_attitude() );
        INFO( line.str() );
        REQUIRE( copies == 1 );
        REQUIRE( actor.getID() == id );
        REQUIRE( active == static_cast<int>( actor.is_active() ) );
        REQUIRE_FALSE( actor.is_dead() );
    }
    std::cout << line.str() << std::endl;
    REQUIRE( result.front() != result.back() );
    return result;
}

void bubble_reload_pair( r055_scene &scene )
{
    const auto before = bubble_read_pair( scene );
    const auto outing = scene.site().active_outing;
    const auto avatar_ms = get_avatar().pos_abs();
    const auto origin = get_map().get_abs_sub();
    const auto turn = calendar::turn;
    std::set<std::string> sites;
    for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        sites.insert( site.site_id );
    }
    const auto world = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world ) );
    factory_scout::observe( "reload" );
    std::set<std::string> loaded;
    for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        loaded.insert( site.site_id );
    }
    CAPTURE( sites, loaded );
    REQUIRE( loaded == sites );
    REQUIRE( bubble_read_pair( scene ) == before );
    REQUIRE( get_avatar().pos_abs() == avatar_ms );
    REQUIRE( get_map().get_abs_sub() == origin );
    REQUIRE( calendar::turn == turn );
    const auto &after = scene.site().active_outing;
    REQUIRE( after.member_ids == outing.member_ids );
    REQUIRE( after.owner == outing.owner );
    REQUIRE( after.handoff_epoch == outing.handoff_epoch );
    REQUIRE( after.waypoint_index == outing.waypoint_index );
    REQUIRE( after.actor_route_waypoint == outing.actor_route_waypoint );
    REQUIRE( after.phase == outing.phase );
    REQUIRE( after.selected_watch_omt == outing.selected_watch_omt );
    REQUIRE( after.generation == outing.generation );
}
bool factory_debug_setup()
{
    const char *setting = std::getenv( "CAOL_FACTORY_SCOUT_DEBUG_BYSTANDERS" );
    return setting && std::string( setting ) == "1";
}

void factory_debug_bystander( const int id, const std::string &name )
{
    npc *actor = g->find_npc( character_id( id ) );
    REQUIRE( actor );
    REQUIRE( actor->get_name() == name );
    REQUIRE( actor->is_active() );
    REQUIRE_FALSE( actor->is_dead_state() );
    for( const auto &camp : overmap_buffer.global_state.bandit_live_world.sites ) {
        REQUIRE_FALSE( camp.find_member( character_id( id ) ) );
    }
    const auto position = actor->pos_abs();
    const auto identity = harness_creature_identity( *actor );
    const auto receipt = harness_debug_kill_creature( get_avatar(), identity,
        "fixture-" + std::to_string( id ), "eastern-lookout" );
    if( receipt.empty() ) {
        // The visible-target action can be unavailable at night. Apply the
        // same native NPC debug action to this exact verified fixture ID.
        // Never select Kill NPCs, which would also remove the two scouts.
        actor->set_part_hp_cur( bodypart_id( "head" ), 0 );
        actor->die( &get_map(), nullptr );
        g->cleanup_dead();
    }
    actor = g->find_npc( character_id( id ) );
    REQUIRE( ( !actor || actor->is_dead_state() ) );
    std::cout << "\nFACTORY_SCOUT_DEBUG turn=" << to_turn<int>( calendar::turn )
              << " id=" << id << " name=" << name << " pos=" << position
              << " action=" << ( receipt.empty() ? "native_npc_debug" : "world.debug_kill_creature" )
              << " dead=1 gameplay_credit=0" << std::endl;
}

// Like bubble_edge, use the native NPC turn seam. A paid avatar action is
// the only way the origin can shift after setup. Never relocate the party or
// alter terrain to get an arrival. The observer decides the watch outcome,
// including failure on an affected build after all 600 turns have elapsed.
void factory_watch( r055_scene &scene, const std::string &mode )
{
    // The retained five-OMT trip has been moved to an eight-OMT lookout.
    // Reprice its test-only schedule before saving. Keeping the old prediction
    // causes the native loader to reject the whole camp registry.
    auto &outing = scene.site().active_outing;
    const auto &anchor = scene.site().anchor;
    const auto &watch = outing.selected_watch_omt;
    const int distance = std::max( std::abs( anchor.x() - watch.x() ),
                                   std::abs( anchor.y() - watch.y() ) );
    outing.expected_return_minutes = outing.started_minutes +
                                     std::clamp( distance * 15, 30, 240 ) +
                                     2 * std::clamp( distance * 10, 30, 180 );
    outing.missing_deadline_minutes = outing.expected_return_minutes + 24 * 60;
    outing.activation.settle_timer( bandit_live_world::activation_timer::expected_return,
                                    outing.expected_return_minutes );
    outing.activation.settle_timer( bandit_live_world::activation_timer::missing_deadline,
                                    outing.missing_deadline_minutes );
    const auto start = get_avatar().pos_abs();
    if( factory_debug_setup() ) {
        const auto turn = calendar::turn;
        factory_debug_bystander( 2, "Tilda Wray" );
        factory_debug_bystander( 3, "Casey Bolton" );
        REQUIRE( get_avatar().pos_abs() == start );
        REQUIRE( calendar::turn == turn );
        REQUIRE_FALSE( get_avatar().is_dead_state() );
    }
    const auto origin = get_map().get_abs_sub();
    const auto before = bubble_read_pair( scene );
    factory_scout::observe( "start" );
    REQUIRE( get_avatar().pos_abs() == start );
    REQUIRE( get_map().get_abs_sub() == origin );
    REQUIRE( bubble_read_pair( scene ) == before );
    if( mode == "export" ) {
        REQUIRE( g->save() );
        return;
    }
    if( mode == "reload" ) {
        bubble_reload_pair( scene );
        return;
    }
    const bool closer = mode == "move-after";
    const bool walk = mode == "walk" || closer;
    REQUIRE( ( walk || mode == "stationary" || mode == "reload-arrival" ) );
    const int delay = closer ? 600 : 0;
    std::vector<point> route;
    if( closer ) {
        // Leave the stationary result intact. Approach the lookout using
        // the shelter's open south door, then retrace the same paid steps.
        route.emplace_back( -1, 0 );
        route.insert( route.end(), 7, point( 0, 1 ) );
        route.insert( route.end(), 12, point( 1, 0 ) );
        route.insert( route.end(), 12, point( -1, 0 ) );
        route.insert( route.end(), 7, point( 0, -1 ) );
        route.emplace_back( 1, 0 );
    } else if( walk ) {
        route = { point( -1, 0 ), point( -1, 0 ), point( 1, 0 ), point( 1, 0 ) };
    }
    std::size_t walked = 0;
    int shifts = 0;
    bool arrived = false;
    int look_turns = 0;
    for( int tick = 0; tick < delay + 600; ++tick ) {
        // Spend a minute looking from the shifted map, then return even if
        // the scouts were interrupted. Their arrival is an observation.
        const bool looking = closer && walked == route.size() / 2 && !arrived &&
                             look_turns < to_turns<int>( 1_minutes );
        if( looking ) {
            ++look_turns;
        } else if( tick >= delay && walked < route.size() ) {
            avatar &player = get_avatar();
            // The partial-turn seam does not replenish avatar moves.
            if( player.get_moves() <= 0 ) {
                player.mod_moves( player.get_speed() );
            }
            if( player.get_moves() > 0 ) {
                const auto prior = player.pos_abs();
                const auto old_origin = get_map().get_abs_sub();
                const auto next = prior + route[walked];
                bool melee = false;
                g->set_safe_mode( SAFE_MODE_OFF );
                CAPTURE( tick, walked, prior, next );
                REQUIRE( avatar_action::move( player, get_map(), next - prior, &melee ) );
                REQUIRE_FALSE( melee );
                REQUIRE( player.pos_abs() == next );
                shifts += get_map().get_abs_sub() != old_origin;
                ++walked;
            }
        }
        complete_loaded_live_bandit_route_arrivals_for_test();
        scene.step();
        if( factory_debug_setup() ) {
            REQUIRE_FALSE( get_avatar().is_dead_state() );
        }
        const auto &job = scene.site().active_outing;
        arrived = arrived || ( job.waypoint_index == 2 && job.assessment.observation_started_minutes >= 0 );
        if( arrived && walked == route.size() ) {
            break;
        }
    }
    REQUIRE( get_avatar().pos_abs() == start );
    REQUIRE( get_map().get_abs_sub() == origin );
    REQUIRE( walked == route.size() );
    REQUIRE( shifts == ( closer ? 4 : walk ? 2 : 0 ) );
    if( mode == "reload-arrival" ) {
        REQUIRE( scene.site().active_outing.phase == bandit_live_world::scout_phase::observing );
        factory_scout::observe( "saving" );
        bubble_reload_pair( scene );
    }
}

void run_bubble_edge( const int number, const std::string &mode )
{
    const int steps_to_walk = number & 2048 ? 2 : number & 4096 ? 4 : 6;
    const int side = number & 7;
    const int motion = ( number >> 6 ) & 3;
    const bool reload = number & 256;
    const bool observed = number & 1024;
    CAPTURE( number, side, motion, reload );
    r055_scene scene;
    scene.load( number & 512, true, false, "tests/data/r067_light_watch_boundary_8703.json" );
    // SM boundaries are multiples of 12. On W/N the center of the mirrored half
    // OMT is ON the boundary. On E/S it is the first unloaded map square.
    const std::array<int, 8> dx = {{ 1, -1, 0, 0, 1, 1, -1, -1 }};
    const std::array<int, 8> dy = {{ 0, 0, 1, -1, 1, -1, 1, -1 }};
    const int x = dx[side];
    const int y = dy[side];
    const bool horizontal = x != 0;
    const int sign = horizontal ? x : y;
    const int left = x < 0 ? 3108 : 3096;
    const int top = y > 0 || observed ? 3384 : 3396;
    const int rim = horizontal ? ( x > 0 ? left + 131 : left ) : ( y > 0 ? top + 131 : top );
    const int inward = number & 32 ? 3 : 0;
    const auto ms = [&]( int normal, int along ) {
        return horizontal ? tripoint_abs_ms( normal, along, 0 ) : tripoint_abs_ms( along, normal, 0 );
    };
    int along = observed ? 3421 : y != 0 && horizontal ?
                      ( y > 0 ? top + 119 : top + ( x < 0 ? 16 : 12 ) ) : horizontal ? 3480 : 3192;
    const int direction = horizontal && y > 0 ? -1 : 1;
    const int look = observed ? 3396 : along - direction * ( number & 8 ? 25 :
                     side == 7 ? 5 : 1 );
    const auto watch = project_to<coords::omt>( ms( rim, look ) );
    const auto center = project_to<coords::ms>( watch ) + point( SEEX, SEEY );
    auto &here = get_map();
    avatar &player = get_avatar();
    const int offset = ( motion == 3 ? sign < 0 : sign > 0 ) ? 71 : 60;
    auto start = observed && motion < 2 ? tripoint_abs_ms( 3157, 3449, 0 ) :
                 tripoint_abs_ms( left + ( horizontal ? offset : 65 ),
                                  top + ( horizontal ? 65 : offset ), 0 );
    // The east regression deliberately uses the original slower lane.
    // Moving one square south changes the paid turn cadence and the result.
    const bool flat_lane = number & 8192;
    if( motion && ( !horizontal || flat_lane ) ) {
        // Find an open two-square player lane before spawning the party.
        // Never clear terrain or move the player to rescue a failed handoff.
        const int normal = motion == 1 ? 0 : motion == 2 ? sign : -sign;
        const int parallel = motion == 1 ? 1 : 0;
        const point delta = horizontal ? point( normal, parallel ) : point( parallel, normal );
        const auto open = [&]( const tripoint_abs_ms &p ) {
            return here.inbounds( p ) && here.move_cost( here.get_bub( p ) ) == 2;
        };
        bool ready = false;
        for( int i = 0; i < SEEX - parallel; ++i ) {
            const int lane = 60 + ( 5 + i ) % ( SEEX - parallel );
            const auto candidate = ms( horizontal ? left + offset : top + offset,
                                       ( horizontal ? top : left ) + lane );
            if( open( candidate ) && open( candidate + delta ) ) {
                start = candidate;
                ready = true;
                break;
            }
        }
        REQUIRE( ready );
    }
    // Initial placement only. All subsequent shifts must be paid avatar steps.
    player.setpos( here, here.get_bub( start ), false );
    g->update_map( player );
    REQUIRE( here.get_abs_sub() == tripoint_abs_sm( left / 12, top / 12, 0 ) );
    REQUIRE( player.pos_abs() == start );
    REQUIRE( here.inbounds( ms( rim, look ) ) );
    // A mirrored lane may intersect a tree. Keep the existing terrain and
    // use an adjacent pair of free squares in the same starting OMT.
    if( !observed ) {
        const int row = rim - sign * inward;
        const auto entry = project_to<coords::omt>( ms( row, along ) );
        while( !here.passable( here.get_bub( ms( row, along ) ) ) ||
               !here.passable( here.get_bub( ms( row, along + direction ) ) ) ) {
            along += direction;
            REQUIRE( project_to<coords::omt>( ms( row, along + direction ) ) == entry );
        }
    }
    for( int i = 0; i < 2; ++i ) {
        const auto p = ms( rim - sign * inward, along + direction * i * ( observed ? 2 : 1 ) );
        REQUIRE( here.passable( here.get_bub( p ) ) );
        scene.position( 4 + i, here.get_bub( p ) );
    }
    {
        auto &job = scene.site().active_outing;
        auto &handoff = job.local_handoff;
        const auto first = scene.actor( 4 ).pos_abs_omt();
        const point inward_omt = horizontal ? point( -sign, 0 ) : point( 0, -sign );
        const point along_omt = horizontal ? point( 0, direction ) : point( direction, 0 );
        const auto via = watch + inward_omt + along_omt;
        job.schema_version = 10;
        job.local_contact_minutes = -1;
        job.local_return_eligibility = {};
        job.phase = bandit_live_world::scout_phase::outbound;
        job.waypoint_index = job.actor_route_waypoint = 0;
        job.shared_route[1] = job.shared_route[3] = ( number & 16 ) ? watch + along_omt : via;
        job.shared_route[2] = job.selected_watch_omt = watch;
        if( bandit_live_world::target_footprint_watch_distance( watch, job.target_footprint ) != 3 ) {
            job.target_omt = watch + point( -3 * x, -3 * y );
            job.target_footprint = { job.target_omt };
        }
        REQUIRE( bandit_live_world::structural_watch_shared_route_is_canonical(
                     job.shared_route, scene.site().anchor, watch, job.target_footprint ) );
        const auto offset_ms = project_to<coords::ms>( via ) -
                               project_to<coords::ms>( handoff.route_position );
        for( auto &member : handoff.members ) {
            member.prior_position += offset_ms;
            member.entry_position += offset_ms;
            member.staging_position += offset_ms;
            member.exit_position += offset_ms;
        }
        handoff.schema_version = 6;
        handoff.phase = job.phase;
        handoff.waypoint_index = 0;
        handoff.route_position = handoff.approach_from = via;
        handoff.egress_omt = job.shared_route[1];
        for( int id : { 4, 5 } ) {
            scene.actor( id ).goal = watch;
            scene.actor( id ).omt_path = { watch, via };
        }
        REQUIRE( job.actor_departure_observed );
        REQUIRE( job.owner == bandit_live_world::simulation_owner::local );
        REQUIRE( job.assessment.observation_started_minutes == -1 );
        REQUIRE( first != watch );
        REQUIRE( bandit_live_world::local_pair_ingress_travel_destinations(
                     overmap_buffer.global_state.bandit_live_world ).size() == 2 );
    }
    const auto initial = scene.site().active_outing;
    const auto origin = here.get_abs_sub();
    std::cout << "\nBUBBLE_SETUP case=" << number << " via=" << initial.shared_route[1]
              << " center=" << center << " loaded=" << here.inbounds( center ) << std::endl;
    if( !mode.empty() ) {
        factory_watch( scene, mode );
        return;
    }
    const auto before = bubble_read_pair( scene );
    const auto steps = live_bandit_ingress_boundary_steps_for_test();
    for( const auto &step : steps ) {
        std::cout << "\nBUBBLE_EXIT id=" << step.first.get_value() << " from=" << step.second.first
                  << " exit=" << step.second.second << std::endl;
        CHECK( project_to<coords::omt>( step.second.second ) == watch );
    }
    if( !here.inbounds( center ) ) {
        CHECK( steps.size() == 2 );
    }
    if( reload ) {
        bubble_reload_pair( scene );
    }
    bubble_positions last = before;
    int shifts = 0;
    int walked = 0;
    bool arrived = false;
    for( int tick = 0; tick < 120; ++tick ) {
        if( walked < steps_to_walk && motion && get_avatar().get_moves() <= 0 ) {
            get_avatar().mod_moves( get_avatar().get_speed() );
        }
        if( walked < steps_to_walk && motion && get_avatar().get_moves() > 0 ) {
            const int amount = motion == 1 ? 0 : ( walked % 2 == 0 ? sign : -sign ) * ( motion == 3 ? -1 : 1 );
            const int parallel = motion == 1 ? ( walked % 2 == 0 ? 1 : -1 ) : 0;
            if( reload && walked > 0 ) {
                bubble_reload_pair( scene );
            }
            const auto prior = get_avatar().pos_abs();
            const auto next = prior + ( horizontal ? point( amount, parallel ) : point( parallel, amount ) );
            const auto map_before = get_map().get_abs_sub();
            CAPTURE( prior, next, get_avatar().get_moves(), walked );
            bool melee = false;
            g->set_safe_mode( SAFE_MODE_OFF );
            REQUIRE( avatar_action::move( get_avatar(), get_map(), next - prior, &melee ) );
            REQUIRE_FALSE( melee );
            REQUIRE( get_avatar().pos_abs() == next );
            REQUIRE( bubble_read_pair( scene ) == last );
            if( motion >= 2 ) {
                REQUIRE( get_map().get_abs_sub() != map_before );
            }
            if( reload && get_map().get_abs_sub() != map_before ) {
                bubble_reload_pair( scene );
            }
            ++walked;
            shifts += get_map().get_abs_sub() != map_before;
        }
        complete_loaded_live_bandit_route_arrivals_for_test();
        scene.step();
        const auto current = bubble_read_pair( scene );
        const auto &job = scene.site().active_outing;
        REQUIRE( job.activity_id == initial.activity_id );
        REQUIRE( job.member_ids == initial.member_ids );
        REQUIRE( job.generation == initial.generation );
        REQUIRE( job.target_id == initial.target_id );
        REQUIRE( job.selected_watch_omt == watch );
        REQUIRE( job.shared_route == initial.shared_route );
        REQUIRE( job.casualty_ids.empty() );
        for( int i = 0; i < 2; ++i ) {
            REQUIRE( rl_dist( last[i], current[i] ) <= 2 );
        }
        last = current;
        if( job.waypoint_index == 2 && job.assessment.observation_started_minutes >= 8703 ) {
            if( !arrived && reload ) {
                bubble_reload_pair( scene );
            }
            arrived = true;
            if( motion == 0 || walked == steps_to_walk ) {
                break;
            }
        }
    }
    REQUIRE( get_avatar().pos_abs() == start );
    REQUIRE( get_map().get_abs_sub() == origin );
    REQUIRE( walked == ( motion ? steps_to_walk : 0 ) );
    REQUIRE( shifts == ( motion >= 2 ? steps_to_walk : 0 ) );
    REQUIRE( arrived );
    for( int i = 0; i < 2; ++i ) {
        REQUIRE( last[i] != before[i] );
        REQUIRE( scene.actor( 4 + i ).pos_abs_omt() == watch );
    }
    REQUIRE( scene.site().active_outing.waypoint_index == 2 );
    std::cout << "\nBUBBLE_OK " << number << std::endl;
}
} // namespace

TEST_CASE( "Mid-route scouts retain the assigned watch across moving map seams",
           "[.][bubble_edge]" )
{
    const char *setting = std::getenv( "CAOL_BUBBLE_CASE" );
    run_bubble_edge( setting ? std::stoi( setting ) : 0, {} );
}

TEST_CASE( "Calibrate eastern lookout using retained scouts 4 and 5", "[.][factory_scout]" )
{
    const char *setting = std::getenv( "CAOL_FACTORY_SCOUT_MODE" );
    REQUIRE( setting );
    const std::string mode( setting );
    run_bubble_edge( 1024, mode );
    if( mode == "export" ) {
        // Keep only the explicit export in the caller's fresh test userdir.
        // The scene destructor has already restored in-memory test state.
        world_generator->set_active_world( nullptr );
    }
}

TEST_CASE( "Verify an exported eastern lookout copy",
           "[.][saved_world_replay][factory_scout_verify]" )
{
    const char *setting = std::getenv( "CAOL_FACTORY_SCOUT_MODE" );
    REQUIRE( setting );
    REQUIRE( std::string( setting ) == "verify" );
    REQUIRE( world_generator->get_all_worlds().size() == 1 );
    const auto &name = world_generator->get_all_worlds().begin()->first;
    REQUIRE( name == "Factory Eastern Lookout" );
    const bool loaded = g->load( name );
    if( loaded ) {
        factory_scout::observe( "reload" );
        if( factory_debug_setup() ) {
            CHECK_FALSE( get_avatar().is_dead_state() );
            for( int id = 2; id <= 3; ++id ) {
                const npc *actor = g->find_npc( character_id( id ) );
                CHECK( ( !actor || actor->is_dead_state() ) );
            }
        }
    }
    world_generator->set_active_world( nullptr );
    REQUIRE( loaded );
}
