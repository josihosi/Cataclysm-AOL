#include <algorithm>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include "avatar.h"
#include "bandit_live_world_probe.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "do_turn.h"
#include "game.h"
#include "line.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "monster.h"
#include "npc_combat.h"
#include "npc_combat_helpers.h"
#include "npc_combat_probe.h"
#include "npc_fire_control.h"
#include "npc_tactics.h"
#include "npctalk.h"
#include "options_helpers.h"
#include "rng.h"
#include "sounds.h"
#include "worldfactory.h"

static const efftype_id effect_npc_run_away( "npc_run_away" );

static const move_mode_id move_mode_crouch( "crouch" );
static const move_mode_id move_mode_run( "run" );

namespace
{
namespace probe = bandit_live_world_probe;
constexpr tripoint_bub_ms start( 65, 65, 0 );
const ter_str_id wall( "t_wall" );

struct street {
    override_option offline{ "LLM_INTENT_ENABLE", "false" };
    scoped_weather_override sunny{ weather_type_id( "sunny" ) };
    restore_on_out_of_scope<time_point> clock{ calendar::turn };
    restore_on_out_of_scope<std::set<character_id>> roster{ get_avatar().follower_ids };
    map &here = get_map();

    street() {
        clear_map();
        clear_avatar();
        set_time_to_day();
        get_avatar().setpos( here, start + point( 9, 0 ) );
        lab_refresh();
    }
    ~street() {
        clear_npcs();
        sounds::reset_sounds();
    }
    npc &add( const point &offset, bool gun = false ) {
        const auto p = start + offset;
        npc &who = spawn_npc( p.xy(), "test_talker" );
        lab_prepare( who, faction_id( "hells_raiders" ), itype_id( "knife_large" ) );
        who.setpos( here, p );
        who.set_attitude( NPCATT_KILL );
        who.rules.engagement = combat_engagement::ALL;
        who.rules.clear_flag( ally_rule::hold_the_line );
        if( gun ) {
            arm_shooter( who, itype_id( "usp_9mm" ) );
            who.rules.set_flag( ally_rule::use_guns );
            who.recoil = 0;
        }
        who.set_moves( 100 );
        return who;
    }
};

npc_tactics::assignment duty( const npc &who )
{
    const auto result = npc_tactics::current_assignment( who );
    REQUIRE( result );
    return *result;
}
} // namespace

TEST_CASE( "Local friends share intent across a wall without sharing a hidden target",
           "[npc_tactics][npc_tactics_membership]" )
{
    street scene;
    npc &first = scene.add( point::zero, true );
    npc &second = scene.add( point( -4, 0 ) );
    for( int y = -8; y <= 8; ++y ) {
        scene.here.ter_set( start + point( -2, y ), wall );
    }
    lab_refresh();
    REQUIRE_FALSE( second.sees( scene.here, first ) );
    REQUIRE_FALSE( first.sees( scene.here, second ) );
    REQUIRE_FALSE( second.sees( scene.here, get_avatar() ) );
    REQUIRE( first.sees( scene.here, get_avatar() ) );
    int generation = 0;
    for( int i = 0; i < 2; ++i ) {
        get_avatar().setpos( scene.here, start + point( 9, i * 3 ) );
        lab_refresh();
        const npc_combat_budget budget;
        const npc_tactics::pass roster;
        REQUIRE( duty( first ).leader == first.getID() );
        REQUIRE( duty( second ).leader == first.getID() );
        CHECK( std::string( duty( first ).role ) == "cover" );
        CHECK( std::string( duty( second ).role ) == "advance" );
        if( i == 0 ) {
            generation = duty( first ).generation;
        }
        first.set_moves( 100 );
        first.move();
        REQUIRE( first.current_target() == &get_avatar() );
        REQUIRE( npc_tactics::defer_routine_work( second ) );
        second.set_moves( 100 );
        second.move();
        CHECK( second.get_moves() < 100 );
        CHECK_FALSE( second.current_target() );
        REQUIRE( second.local_combat );
        CHECK_FALSE( second.local_combat->seen );
        CHECK( duty( second ).generation == generation );
        CHECK( duty( second ).reservation == tripoint_abs_ms::invalid );
        calendar::turn += 1_turns;
    }
}

TEST_CASE( "A group warning delays only the start of an unrelated trip",
           "[npc_tactics][npc_tactics_travel]" )
{
    street scene;
    npc &lookout = scene.add( point::zero, true );
    npc &peer = scene.add( point( -4, 0 ) );
    lab_refresh();
    const npc_combat_budget budget;
    const npc_tactics::pass roster;
    lookout.move();
    REQUIRE( lookout.current_target() == &get_avatar() );
    REQUIRE( npc_tactics::defer_routine_work( peer ) );
    peer.long_term_goal_action();
    CHECK_FALSE( peer.has_omt_destination() );
    CHECK( peer.mission == NPC_MISSION_NULL );
    CHECK_FALSE( peer.current_target() );
    SECTION( "the alert expires without further contact" ) {
        calendar::turn += 3_turns;
        REQUIRE_FALSE( npc_tactics::defer_routine_work( peer ) );
        peer.long_term_goal_action();
        CHECK( peer.has_omt_destination() );
    }
    SECTION( "an assigned destination wins immediately" ) {
        const auto goal = peer.pos_abs_omt() + point::east;
        peer.goal = goal;
        peer.long_term_goal_action();
        CHECK( peer.goal == goal );
        CHECK( peer.mission == NPC_MISSION_TRAVELLING );
    }
}

TEST_CASE( "Local membership expires on orders, separation and loss of capacity",
           "[npc_tactics][npc_tactics_membership]" )
{
    street scene;
    npc &first = scene.add( point::zero );
    npc &second = scene.add( point( 0, 9 ) );
    const auto refresh = []() {
        calendar::turn += 1_turns;
        const npc_tactics::pass roster;
    };
    refresh();
    CHECK( duty( second ).leader == first.getID() );
    SECTION( "a temporary separation can be recovered before the grace period expires" ) {
        second.setpos( scene.here, start + point( 0, 15 ) );
        refresh();
        CHECK( std::string( duty( second ).role ) == "recover" );
        second.setpos( scene.here, start + point( 0, 12 ) );
        refresh();
        CHECK( duty( second ).leader == first.getID() );
        second.setpos( scene.here, start + point( 0, 15 ) );
        for( int i = 0; i < 4; ++i ) {
            refresh();
        }
        second.setpos( scene.here, start + point( 0, 12 ) );
    }
    SECTION( "an explicit roster wins even before its next follow action" ) {
        g->add_npc_follower( second.getID() );
    }
    SECTION( "an assigned destination wins" ) {
        second.goto_to_this_pos = second.pos_abs() + point::east;
    }
    SECTION( "a sentry cannot be drafted" ) {
        second.set_guard_pos( second.pos_abs() );
        second.set_mission( NPC_MISSION_GUARD );
    }
    SECTION( "a hold instruction wins" ) {
        second.rules.set_flag( ally_rule::hold_the_line );
    }
    SECTION( "a panicked member can escape independently" ) {
        second.mem_combat.panic = 40;
    }
    SECTION( "former friends cannot keep using each other's intentions" ) {
        second.set_fac( faction_id( "free_merchants" ) );
    }
    SECTION( "incapacity interrupts the association without rapid elections" ) {
        const efftype_id stunned( "stunned" );
        npc &third = scene.add( point( 0, 4 ), true );
        refresh();
        first.add_effect( stunned, 10_turns );
        refresh();
        CHECK_FALSE( npc_tactics::current_assignment( third ) );
        CHECK_FALSE( npc_tactics::current_assignment( second ) );
        first.remove_effect( stunned );
        refresh();
        CHECK( duty( third ).leader == first.getID() );
        first.add_effect( stunned, 10_turns );
        for( int i = 0; i < 4; ++i ) {
            refresh();
        }
        CHECK( duty( third ).leader == second.getID() );
        CHECK_FALSE( npc_tactics::current_assignment( first ) );
        first.remove_effect( stunned );
        // The returning lower ID can join, but cannot depose a capable successor.
        for( int i = 0; i < 6; ++i ) {
            refresh();
            CHECK( duty( first ).leader == second.getID() );
            CHECK( duty( second ).leader == second.getID() );
            CHECK( duty( third ).leader == second.getID() );
        }
        return;
    }
    refresh();
    CHECK_FALSE( npc_tactics::current_assignment( first ) );
    CHECK_FALSE( npc_tactics::current_assignment( second ) );
}

TEST_CASE( "A firing step needs physical protection and a useful lane", "[npc_tactical_cover]" )
{
    street scene;
    avatar &enemy = get_avatar();
    const auto target = start + point( 10, 0 );
    enemy.setpos( scene.here, target );
    arm_shooter( enemy, itype_id( "usp_9mm" ) );
    npc &gunner = scene.add( point::zero, true );
    gunner.rules.engagement = combat_engagement::FREE_FIRE;
    const auto step = start + point::north;
    const auto edge = step + point::east;
    const furn_str_id bag( "f_sandbag_half" );
    bool move = false;
    bool visible = true;
    bool obscured = false;
    scene.here.furn_set( edge, bag );
    SECTION( "a low barrier protects the gunner without obscuring the target" ) {
        move = true;
    }
    SECTION( "an independent gunner also chooses protection after the live lane check" ) {
        gunner.rules.engagement = combat_engagement::ALL;
        move = true;
    }
    SECTION( "tall grass has sight coverage but intercepts no bullet" ) {
        scene.here.furn_set( edge, furn_str_id::NULL_ID() );
        scene.here.ter_set( edge, ter_str_id( "t_grass_tall" ) );
        REQUIRE( scene.here.obstacle_coverage( target, step ) == 50 );
    }
    SECTION( "the protected square itself is impassable" ) {
        scene.here.ter_set( step, wall );
    }
    SECTION( "the new angle would shelter the intended victim too" ) {
        scene.here.furn_set( target + point::west, bag );
        lab_refresh();
        const auto shot = npc_fire::inspect( gunner, *gunner.get_wielded_item(), step, target,
                                             firearm_projectile_speed, &enemy );
        REQUIRE( shot.result == npc_fire::lane::clear );
        REQUIRE( shot.exposed == Approx( 0.5 ) );
        obscured = true;
    }
    SECTION( "a visible ally is in the proposed lane" ) {
        lab_refresh();
        const auto line = scene.here.find_clear_path( step, target, true, 1 );
        REQUIRE( line.size() > 2 );
        npc &ally = scene.add( ( line[1] - start ).xy().raw() );
        ally.set_guard_pos( ally.pos_abs() );
        ally.set_mission( NPC_MISSION_GUARD );
        lab_refresh();
        REQUIRE( npc_fire::inspect( gunner, *gunner.get_wielded_item(), step, target ).result ==
                 npc_fire::lane::bystander );
    }
    SECTION( "the gun is behind a wall" ) {
        for( int y = -5; y <= 5; ++y ) {
            scene.here.ter_set( start + point( 5, y ), wall );
        }
        visible = false;
    }
    lab_refresh();
    REQUIRE( gunner.sees( scene.here, enemy ) == visible );
    const npc_combat_budget budget;
    const npc_tactics::pass roster;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    gunner.move();
    CAPTURE( gunner.pos_bub(), work.positions, work.rays, work.cells );
    CHECK( gunner.get_moves() < 100 );
    CHECK( work.positions <= 8 );
    CHECK( work.unpaid == 0 );
    if( !visible ) {
        CHECK_FALSE( gunner.current_target() );
        CHECK( work.positions == 0 );
    } else if( obscured ) {
        // A blocked current approach can also trigger a noncombat goal.
        // A move for that goal must never earn credit for a firing position.
        CHECK_FALSE( ( gunner.local_combat && gunner.local_combat->shifted == calendar::turn ) );
    } else {
        CHECK( gunner.pos_bub() == ( move ? step : start ) );
        if( move ) {
            const int mandatory = gunner.rules.engagement == combat_engagement::ALL ? 1 : 0;
            CHECK( work.rays == 3 + mandatory );
            CHECK( work.cells <= ( 3 + mandatory ) * 32 );
        }
    }
}

TEST_CASE( "Incoming fire reaches the square the gunner chose", "[.][npc_cover_consequence]" )
{
    restore_on_out_of_scope<cata_default_random_engine> restore( rng_get_engine() );
    constexpr int trials = 64;
    int injuries[2] = {};
    int hits[2] = {};
    int moved[2] = {};
    for( int i = 0; i < trials; ++i ) {
        for( int cover : {
                 0, 1
             } ) {
            rng_set_engine_seed( Catch::rngSeed() + i );
            street scene;
            avatar &enemy = get_avatar();
            enemy.setpos( scene.here, start + point( 10, 0 ) );
            arm_shooter( enemy, itype_id( "usp_9mm" ) );
            enemy.set_skill_level( skill_id( "gun" ), 6 );
            enemy.set_skill_level( skill_id( "pistol" ), 6 );
            enemy.recoil = 120;
            npc &gunner = scene.add( point::zero, true );
            gunner.rules.engagement = combat_engagement::FREE_FIRE;
            if( cover ) {
                scene.here.furn_set( start + point::north_east, furn_str_id( "f_sandbag_half" ) );
            }
            lab_refresh();
            {
                const npc_combat_budget budget;
                const npc_tactics::pass roster;
                gunner.move();
            }
            const auto chosen = gunner.pos_bub();
            moved[cover] += chosen != start;
            REQUIRE( chosen == ( cover ? start + point::north : start ) );
            REQUIRE( npc_fire::inspect( gunner, *gunner.get_wielded_item(), chosen,
                                        enemy.pos_bub() ).result == npc_fire::lane::clear );
            // Replay identical incoming trigger pulls after the paid decision.
            const int hp = gunner.get_hp();
            rng_set_engine_seed( Catch::rngSeed() + i );
            REQUIRE( enemy.fire_gun( scene.here, chosen, 1, *enemy.get_wielded_item() ) == 1 );
            const int injury = hp - gunner.get_hp();
            hits[cover] += injury > 0;
            injuries[cover] += injury;
        }
    }
    std::cout << "\nNPC_CONSEQUENCE seed=" << Catch::rngSeed() << " pairs=" << trials
              << " shifts=" << moved[0] << "/" << moved[1] << " damaging=" << hits[0] << "/" << hits[1]
              << " injury=" << injuries[0] << "/" << injuries[1] << std::endl;
    CHECK( hits[1] < hits[0] );
    CHECK( injuries[1] < injuries[0] );
}

TEST_CASE( "A pass caps local membership and reuses an unchanged plan",
           "[npc_tactics][npc_tactics_work]" )
{
    street scene;
    std::vector<npc *> people;
    const int count = GENERATE( 12, 28 );
    for( int i = 0; i < count; ++i ) {
        people.push_back( &scene.add( point( i % 6, i / 6 ), i % 4 == 0 ) );
    }
    for( int pass = 0; pass < 2; ++pass ) {
        probe::session events( probe::collection_mode::transition_events );
        std::set<character_id> leaders;
        {
            const npc_tactics::pass roster;
            for( const npc *actor : people ) {
                leaders.insert( duty( *actor ).leader );
            }
        }
        CHECK( static_cast<int>( leaders.size() ) == count / 4 );
        bool measured = false;
        for( const auto &e : events.result().transition_events ) {
            if( e.transition == "squad_formed" ) {
                CHECK( e.actor_ids.size() <= 4 );
                CHECK( pass == 0 );
            } else if( e.transition == "tactics_work" ) {
                measured = true;
                CHECK( e.work_reads <= 24 * static_cast<int>( people.size() ) );
                CHECK( e.work_callbacks == ( pass == 0 ? count / 4 : 0 ) );
            }
        }
        REQUIRE( measured );
        calendar::turn += 1_turns;
    }
}

TEST_CASE( "An approaching fighter can pass a visible window without crossing its face",
           "[npc_tactics][npc_tactics_window]" )
{
    const int side = GENERATE( -1, 1 );
    const std::string kind = GENERATE( "pane", "shutter", "blocked", "absent" );
    CAPTURE( side, kind );
    street scene;
    npc &actor = scene.add( point::zero );
    const auto straight = start + point::east;
    const auto pane = straight + point( 0, side );
    const auto detour = straight - point( 0, side );
    if( kind != "absent" ) {
        scene.here.ter_set( pane, ter_str_id( kind == "shutter" ? "t_window_boarded" : "t_window" ) );
    }
    if( kind == "blocked" ) {
        scene.here.ter_set( detour, wall );
    }
    lab_refresh();
    REQUIRE( actor.sees( scene.here, get_avatar() ) );
    REQUIRE( actor.sees( scene.here, pane ) );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope count( &work );
    const npc_combat_budget budget;
    const npc_tactics::pass roster;
    actor.move();
    REQUIRE( actor.current_target() == &get_avatar() );
    CAPTURE( actor.pos_bub(), actor.path, actor.get_moves(), work.routes );
    CHECK( actor.pos_bub() == ( kind == "pane" ? detour : straight ) );
    CHECK( actor.get_moves() < 100 );
    REQUIRE_FALSE( actor.path.empty() );
    CHECK( actor.path.front() == start + point( 2, 0 ) );
    CHECK( work.assessments == 1 );
    CHECK( work.routes == 1 );
}

TEST_CASE( "A gunner holds a live target while a partner closes on its own contact",
           "[npc_tactics][npc_tactics_advance]" )
{
    street scene;
    get_avatar().set_mutation( trait_id( "DEBUG_CLOAK" ) );
    npc &gunner = scene.add( point::zero, true );
    npc &partner = scene.add( point( 0, 3 ) );
    monster &contact = spawn_test_monster( "mon_zombie_brute", start + point( 6, 0 ) );
    lab_refresh();
    const auto at = gunner.pos_abs();
    const auto goal = contact.pos_abs();
    const int distance = rl_dist( partner.pos_abs(), goal );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope count( &work );
    probe::session events( probe::collection_mode::transition_events );
    {
        const npc_combat_budget budget;
        const npc_tactics::pass roster;
        REQUIRE( std::string( duty( gunner ).role ) == "cover" );
        REQUIRE( std::string( duty( partner ).role ) == "advance" );
        gunner.move();
        REQUIRE( gunner.current_target() == &contact );
        partner.move();
        REQUIRE( partner.current_target() == &contact );
        CHECK( gunner.pos_abs() == at );
        CHECK( rl_dist( partner.pos_abs(), goal ) < distance );
        CHECK( duty( partner ).reservation == partner.pos_abs() );
        CHECK( gunner.get_moves() < 100 );
        CHECK( partner.get_moves() < 100 );
        CHECK( work.assessments == 2 );
        CHECK( work.unpaid == 0 );
    }
    int witnessed = 0;
    for( const auto &e : events.result().transition_events ) {
        witnessed += e.transition == "squad_hold_advance";
    }
    CHECK( witnessed == 1 );
}

TEST_CASE( "Real withdrawal steps reserve distinct tiles and rejoin after an advancing wave",
           "[npc_tactics][npc_tactics_rally]" )
{
    street scene;
    get_avatar().set_mutation( trait_id( "DEBUG_CLOAK" ) );
    npc &first = scene.add( point::zero, true );
    npc &second = scene.add( point( 0, 3 ) );
    npc &third = scene.add( point( -1, 1 ), true );
    for( int y = -3; y <= 3; ++y ) {
        spawn_test_monster( "mon_zombie", start + point( 7, y ) );
    }
    lab_refresh();
    const auto anchor = first.pos_abs();
    const auto before = second.pos_abs();
    tripoint_abs_ms rally = tripoint_abs_ms::invalid;
    int withdrawals = 0;
    int arrivals = 0;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope count( &work );
    for( int i = 0; i < 12 && !arrivals; ++i ) {
        calendar::turn += 1_turns;
        probe::session events( probe::collection_mode::transition_events );
        process_monsters_and_npcs_turn_for_test();
        for( const auto &e : events.result().transition_events ) {
            withdrawals += e.transition == "squad_withdraw";
            arrivals += e.transition == "squad_rejoined";
        }
        CAPTURE( i, first.pos_abs(), second.pos_abs(), third.pos_abs() );
        if( i == 0 ) {
            const auto one = duty( first );
            rally = one.rally;
            REQUIRE( rally != tripoint_abs_ms::invalid );
            CHECK( rally.x() < anchor.x() );
            CHECK( first.pos_abs().x() < anchor.x() );
            CHECK( second.pos_abs().x() < before.x() );
            std::set<tripoint_abs_ms> destinations;
            std::set<tripoint_abs_ms> steps;
            for( const npc *actor : {
                     &first, &second, &third
                 } ) {
                const auto task = duty( *actor );
                CHECK( task.rally == rally );
                CHECK( task.leader == first.getID() );
                CHECK( task.generation == one.generation );
                CHECK( task.destination != tripoint_abs_ms::invalid );
                CHECK( destinations.insert( task.destination ).second );
                CHECK( task.reservation == actor->pos_abs() );
                CHECK( steps.insert( task.reservation ).second );
            }
            CHECK( std::string( duty( first ).role ) == "screen" );
            CHECK( std::string( duty( second ).role ) == "recover" );
        }
    }
    CHECK( withdrawals == 1 );
    REQUIRE( arrivals == 1 );
    CHECK( rl_dist( first.pos_abs(), rally ) <= 4 );
    CHECK( rl_dist( second.pos_abs(), rally ) <= 4 );
    CHECK( rl_dist( third.pos_abs(), rally ) <= 4 );
    CHECK( work.decisions > 3 );
    CHECK( work.assessments == work.decisions );
    CHECK( work.unpaid == 0 );
}

TEST_CASE( "A cleanup approach claims only its live route to a reachable corpse",
           "[npc_tactics][npc_tactics_cleanup]" )
{
    street scene;
    get_avatar().set_mutation( trait_id( "DEBUG_CLOAK" ) );
    npc &first = scene.add( point::zero );
    npc &second = scene.add( point( 0, 2 ) );
    const auto pile = start + point( 3, 0 );
    scene.here.add_item_or_charges( pile, item::make_corpse( mtype_id( "mon_zombie" ) ) );
    scene.here.process_items();
    lab_refresh();
    first.regen_ai_cache();
    second.regen_ai_cache();
    const npc_tactics::pass roster;
    REQUIRE( duty( first ).leader == duty( second ).leader );
    REQUIRE( first.find_corpse_to_pulp() );
    REQUIRE_FALSE( first.path.empty() );
    REQUIRE( first.path.back() == pile );
    REQUIRE_FALSE( second.find_corpse_to_pulp() );
    CHECK_FALSE( second.pulp_location );
    SECTION( "a second body provides independent work" ) {
        const auto other = start + point( 3, 2 );
        scene.here.add_item_or_charges( other, item::make_corpse( mtype_id( "mon_zombie" ) ) );
        scene.here.process_items();
        REQUIRE( second.find_corpse_to_pulp() );
        CHECK( second.pulp_location == scene.here.get_abs( other ) );
    }
    SECTION( "an abandoned approach releases its claim immediately" ) {
        first.path.clear();
        REQUIRE( second.find_corpse_to_pulp() );
        CHECK( second.pulp_location == scene.here.get_abs( pile ) );
    }
}

TEST_CASE( "A friend's warning pauses real corpse work and expires without a target",
           "[npc_tactics][npc_tactics_cleanup]" )
{
    street scene;
    npc &lookout = scene.add( point::zero, true );
    npc &worker = scene.add( point( -4, 0 ) );
    for( int y = -8; y <= 8; ++y ) {
        scene.here.ter_set( start + point( -2, y ), wall );
    }
    const auto p = worker.pos_bub();
    const auto id = scene.here.add_item_or_charges( p, item::make_corpse(
            mtype_id( "mon_zombie" ) ) ).uid().get_value();
    scene.here.process_items();
    lab_refresh();
    const auto damage = [&]() {
        for( const item &it : scene.here.i_at( p ) ) {
            if( it.uid().get_value() == id ) {
                return it.damage();
            }
        }
        FAIL( "Missing original corpse" );
        return -1;
    };
    const int initial = damage();
    REQUIRE_FALSE( worker.sees( scene.here, get_avatar() ) );
    for( int i = 0; i < 15 && damage() == initial; ++i ) {
        calendar::turn += 1_turns;
        worker.set_moves( 100 );
        worker.move();
    }
    REQUIRE( damage() > initial );
    REQUIRE( worker.activity.id() == activity_id( "ACT_PULP" ) );
    const int partial = damage();
    for( int i = 0; i < 20 && damage() == partial; ++i ) {
        calendar::turn += 1_turns;
        const npc_combat_budget budget;
        const npc_tactics::pass roster;
        if( i == 0 ) {
            lookout.move();
            REQUIRE( lookout.current_target() == &get_avatar() );
            REQUIRE( npc_tactics::defer_routine_work( worker ) );
        }
        worker.set_moves( 100 );
        worker.move();
        REQUIRE_FALSE( worker.current_target() );
        if( i < 3 ) {
            CHECK( damage() == partial );
            CHECK( worker.get_moves() < 100 );
        }
    }
    CHECK( damage() > partial );
}

TEST_CASE( "A removed leader cannot keep a loaded assignment or a reserved square",
           "[npc_tactics][npc_tactics_membership]" )
{
    street scene;
    npc &first = scene.add( point::zero );
    npc &second = scene.add( point( 0, 2 ) );
    npc &third = scene.add( point( 0, 4 ) );
    const auto old = first.getID();
    {
        const npc_tactics::pass roster;
        REQUIRE( duty( third ).leader == old );
        SECTION( "native departure" ) {
            first.on_unload();
            g->remove_npc( old );
        }
        SECTION( "direct roster removal" ) {
            g->remove_npc( old );
        }
        SECTION( "death" ) {
            first.die( &scene.here, nullptr );
        }
        CHECK_FALSE( npc_tactics::defer_routine_work( second ) );
    }
    calendar::turn += 1_turns;
    const npc_tactics::pass roster;
    CHECK( duty( second ).leader == second.getID() );
    CHECK( duty( third ).leader == second.getID() );
}

TEST_CASE( "Reload retains the real guard order and rebuilds the temporary squad on advancement",
           "[.][npc_tactics_reload]" )
{
    override_option autosave( "AUTOSAVE", "false" );
    const auto reload = []() {
        REQUIRE( world_generator->active_world );
        const auto name = world_generator->active_world->world_name;
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( name ) );
        g->set_safe_mode( SAFE_MODE_OFF );
        REQUIRE( g->new_game );
    };
    reload();
    street scene;
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    npc &first = scene.add( point::zero, true );
    npc &second = scene.add( point( 0, 3 ) );
    // Keep the raiders in contact and the player-ordered guard safely
    // behind a wall. A hostile raider can abandon a former guard duty.
    for( int x = -10; x <= 10; ++x ) {
        scene.here.ter_set( start + point( x, 5 ), wall );
    }
    npc &guard = scene.add( point( -1, 7 ) );
    guard.set_fac( faction_id( "your_followers" ) );
    guard.set_attitude( NPCATT_NULL );
    talk_function::follow( guard );
    talk_function::assign_guard( guard );
    REQUIRE( guard.is_guarding() );
    guard.rules.set_flag( ally_rule::hold_the_line );
    const auto post = guard.get_guard_post();
    REQUIRE( post == guard.pos_abs() );
    const auto sentry = guard.getID();
    const auto leader = first.getID();
    const auto partner = second.getID();
    lab_refresh();
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    REQUIRE( duty( second ).leader == leader );
    REQUIRE( guard.get_guard_post() == post );
    REQUIRE_FALSE( npc_tactics::current_assignment( guard ) );
    const int moves = second.get_moves();
    const auto position = second.pos_abs();
    const auto saved = calendar::turn;
    reload();
    npc *restored = g->find_npc( partner );
    REQUIRE( restored );
    CHECK_FALSE( npc_tactics::current_assignment( *restored ) );
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    REQUIRE( calendar::turn == saved );
    restored = g->find_npc( partner );
    REQUIRE( restored );
    CHECK( restored->get_moves() == moves );
    CHECK( restored->pos_abs() == position );
    CHECK_FALSE( npc_tactics::current_assignment( *restored ) );
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    REQUIRE( calendar::turn == saved + 1_turns );
    REQUIRE( g->find_npc( partner ) );
    CHECK( duty( *g->find_npc( partner ) ).leader == leader );
    REQUIRE( g->find_npc( sentry ) );
    CHECK( g->find_npc( sentry )->get_guard_post() == post );
    CHECK( g->find_npc( sentry )->rules.has_flag( ally_rule::hold_the_line ) );
    CHECK_FALSE( npc_tactics::current_assignment( *g->find_npc( sentry ) ) );
}

TEST_CASE( "An armed target does not starve bystander recovery",
           "[npc_tactics_repair][npc_armed_bystander]" )
{
    street scene;
    avatar &enemy = get_avatar();
    const auto target = start + point( 6, 0 );
    enemy.setpos( scene.here, target );
    arm_shooter( enemy, itype_id( "usp_9mm" ) );
    npc &gunner = scene.add( point::zero, true );
    npc &other = scene.add( point::east );
    other.set_moves( 0 );
    other.set_guard_pos( other.pos_abs() );
    other.set_mission( NPC_MISSION_GUARD );
    lab_refresh();
    const item &gun = *gunner.get_wielded_item();
    const int ammo = gun.ammo_remaining();
    REQUIRE( gunner.sees( scene.here, enemy ) );
    REQUIRE( npc_fire::inspect( gunner, gun, start, target ).result == npc_fire::lane::bystander );
    REQUIRE( npc_fire::inspect( gunner, gun, start + point( 1, -1 ), target ).result ==
             npc_fire::lane::clear );
    const bool scheduler = GENERATE( false, true );
    CAPTURE( scheduler );
    npc_combat_probe::counts work;
    const auto act = [&]() {
        calendar::turn += 1_turns;
        if( scheduler ) {
            process_monsters_and_npcs_turn_for_test();
        } else {
            gunner.set_moves( 100 );
            const npc_combat_budget budget;
            const npc_tactics::pass roster;
            REQUIRE_FALSE( npc_tactics::current_assignment( gunner ) );
            gunner.move();
        }
    };
    {
        const npc_combat_probe::scope probe( &work );
        act();
    }
    CAPTURE( gunner.pos_bub(), work.positions, work.rays, work.cells );
    CHECK( gunner.get_moves() < 100 );
    CHECK( gun.ammo_remaining() == ammo );
    CHECK( work.positions <= 8 );
    CHECK( work.rays <= 4 );
    CHECK( work.unpaid == 0 );
    REQUIRE( gunner.pos_bub() != start );
    REQUIRE( npc_fire::inspect( gunner, gun, gunner.pos_bub(), target ).result ==
             npc_fire::lane::clear );
    for( int i = 0; i < 8 && gun.ammo_remaining() == ammo; ++i ) {
        act();
    }
    CHECK( gun.ammo_remaining() < ammo );
}

TEST_CASE( "Cooling gunners leave the last position ticket available",
           "[npc_tactics_repair][npc_armed_cooldown]" )
{
    street scene;
    // Eight real attacks can kill the common stimulus before the last
    // gunner gets a decision. Isolate cooldown accounting from lethality.
    const trait_id no_damage( "DEBUG_NODMG" );
    avatar &target = get_avatar();
    REQUIRE_FALSE( target.has_trait( no_damage ) );
    target.toggle_trait( no_damage );
    on_out_of_scope restore_damage( [&]() {
        target.toggle_trait( no_damage );
    } );
    arm_shooter( target, itype_id( "usp_9mm" ) );
    std::vector<npc *> actors;
    for( int y = -4; y <= 4; ++y ) {
        npc &actor = scene.add( point( 0, y ), true );
        actor.rules.engagement = combat_engagement::FREE_FIRE;
        actor.set_fac( faction_id( "no_faction" ) );
        actor.local_combat = std::make_unique<npc_local_combat>();
        actor.local_combat->shifted = calendar::turn;
        actors.push_back( &actor );
    }
    lab_refresh();
    const npc_combat_budget budget;
    const npc_tactics::pass roster;
    for( int i = 0; i < 8; ++i ) {
        npc &who = *actors[i];
        CAPTURE( i );
        REQUIRE_FALSE( target.is_dead_state() );
        REQUIRE( who.sees( scene.here, target ) );
        REQUIRE_FALSE( npc_tactics::current_assignment( who ) );
        who.move();
        REQUIRE( who.current_target() == &target );
        CHECK( who.local_combat->position.served != calendar::turn );
    }
    CHECK( npc_combat_budget::request( *actors.back(), npc_combat_budget::work::position ) );
}

TEST_CASE( "Two unaffiliated strangers cannot issue each other orders",
           "[npc_tactics_repair][npc_tactics_strangers]" )
{
    street scene;
    npc &first = spawn_npc( start.xy(), "deserter" );
    // Use a neutral unassigned talker. The lab mutant's trait group
    // is in an extensionless data file, so loading its class emits a debug error.
    npc &second = spawn_npc( ( start + point( -4, 0 ) ).xy(), "test_talker" );
    second.set_fac( faction_id( "no_faction" ) );
    second.set_attitude( NPCATT_NULL );
    second.set_mission( NPC_MISSION_NULL );
    for( int y = -8; y <= 8; ++y ) {
        scene.here.ter_set( start + point( -2, y ), wall );
    }
    first.set_moves( 100 );
    lab_refresh();
    REQUIRE( first.get_fac_id() == faction_id( "no_faction" ) );
    REQUIRE( second.get_fac_id() == first.get_fac_id() );
    REQUIRE( first.attitude_to( second ) == Creature::Attitude::NEUTRAL );
    REQUIRE( second.attitude_to( first ) == Creature::Attitude::NEUTRAL );
    REQUIRE( first.sees( scene.here, get_avatar() ) );
    REQUIRE_FALSE( second.sees( scene.here, get_avatar() ) );
    const npc_combat_budget budget;
    const npc_tactics::pass roster;
    CHECK_FALSE( npc_tactics::current_assignment( first ) );
    CHECK_FALSE( npc_tactics::current_assignment( second ) );
    first.move();
    REQUIRE( first.current_target() == &get_avatar() );
    CHECK_FALSE( npc_tactics::defer_routine_work( second ) );
}

TEST_CASE( "An active pulp job still owns its unfinished body in the same pass",
           "[npc_tactics_repair][npc_active_claim]" )
{
    street scene;
    get_avatar().set_mutation( trait_id( "DEBUG_CLOAK" ) );
    npc &worker = scene.add( point::zero );
    npc &peer = scene.add( point::south );
    const auto pile = scene.here.get_abs( start );
    scene.here.add_item_or_charges( start, item::make_corpse( mtype_id( "mon_zombie" ) ) );
    scene.here.process_items();
    lab_refresh();
    worker.regen_ai_cache();
    peer.regen_ai_cache();
    worker.pulp_location = pile;
    peer.pulp_location = pile;
    REQUIRE( worker.can_do_pulp() );
    REQUIRE( peer.can_do_pulp() );
    const npc_combat_budget budget;
    const npc_tactics::pass roster;
    REQUIRE( duty( worker ).leader == duty( peer ).leader );
    worker.move();
    REQUIRE( worker.activity.id() == activity_id( "ACT_PULP" ) );
    REQUIRE( worker.pulp_location == pile );
    CHECK( npc_tactics::claimed_corpse( peer, pile ) );
    CHECK_FALSE( peer.can_do_pulp() );
    peer.pulp_location.reset();
    CHECK_FALSE( peer.find_corpse_to_pulp() );
    worker.cancel_activity();
    worker.path.clear();
    CHECK_FALSE( npc_tactics::claimed_corpse( peer, pile ) );
    peer.pulp_location = pile;
    CHECK( peer.can_do_pulp() );
}

TEST_CASE( "Reversed first physical sight trial preserves every incoming edge",
           "[npc_tactics_repair][npc_approach_edge]" )
{
    street scene;
    constexpr int radius = npc_tactics::shooter_range;
    for( int x = -radius; x <= radius; ++x ) {
        for( int y = -radius; y <= radius; ++y ) {
            if( !x && !y ) {
                continue;
            }
            const point delta( x, y );
            const auto source = start + delta;
            CAPTURE( delta );
            auto path = scene.here.find_clear_path( source, start, true, 1 );
            REQUIRE_FALSE( path.empty() );
            REQUIRE( path.back() == start );
            path.pop_back();
            std::reverse( path.begin(), path.end() );
            path.push_back( source );
            CHECK( line_to( start, source, clear_path_offsets( delta ).reverse_first(), 0 ) == path );
        }
    }
}

TEST_CASE( "An NPC escape step uses the same gait for moves, stamina and footsteps",
           "[npc_tactics_repair][npc_escape_stride]" )
{
    street scene;
    avatar &listener = get_avatar();
    listener.setpos( scene.here, start + point::south );
    const restore_on_out_of_scope<int> volume( listener.volume );
    REQUIRE_FALSE( listener.is_deaf() );
    REQUIRE( listener.hearing_ability() == 1.0f );
    npc &who = scene.add( point::zero );
    const tripoint_bub_ms to = start + point::east;
    who.mem_combat.panic = 40;
    who.add_effect( effect_npc_run_away, 30_turns );
    bool sprint = false;
    bool shoved = false;
    SECTION( "a rested walker can run" ) {
        sprint = true;
    }
    SECTION( "ordinary movement outside flight" ) {
        who.mem_combat.panic = 0;
        who.remove_effect( effect_npc_run_away );
        SECTION( "walking" ) {
            REQUIRE( who.is_walking() );
        }
        SECTION( "an explicit run stays in effect" ) {
            who.set_movement_mode( move_mode_run );
        }
    }
    SECTION( "a tired actor keeps the walking cost" ) {
        who.set_stamina( who.get_stamina_max() / 3 );
    }
    SECTION( "a deliberate crouch stays in effect" ) {
        who.set_movement_mode( move_mode_crouch );
    }
    SECTION( "repositioning alone does not grant running" ) {
        who.mem_combat.panic = 0;
        who.mem_combat.repositioning = true;
    }
    SECTION( "a recursive shove does not fund a sprint" ) {
        shoved = true;
    }
    SECTION( "a blocked escape makes no footstep" ) {
        scene.here.ter_set( to, wall );
        const int before = who.get_stamina();
        sounds::reset_sounds();
        who.move_to( to, true );
        CHECK( who.pos_bub() == start );
        CHECK( who.get_moves() == 0 );
        CHECK( who.get_stamina() == before );
        CHECK( who.is_walking() );
        CHECK( sounds::get_monster_sounds().first.empty() );
        return;
    }
    const auto mode = who.current_movement_mode();
    const int stamina = who.get_stamina();
    const int moves = who.get_moves();
    const int base = scene.here.combined_movecost( start, to );
    // Measure the expected gait independently of the temporary switch in move_to.
    if( sprint ) {
        REQUIRE( who.is_walking() );
        REQUIRE( who.can_run() );
        who.set_movement_mode( move_mode_run );
    }
    const int cost = who.run_cost( base, false );
    REQUIRE( cost > 0 );
    const int noise = who.footstep_sound();
    if( !shoved ) {
        who.burn_move_stamina( cost );
        REQUIRE( who.get_stamina() < stamina );
    }
    const int burn = stamina - who.get_stamina();
    who.set_stamina( stamina );
    if( sprint ) {
        who.set_movement_mode( mode );
        REQUIRE( cost < who.run_cost( base, false ) );
        REQUIRE( noise > who.footstep_sound() );
    }

    std::set<tripoint_bub_ms> avoid{ start + point::west };
    sounds::reset_sounds();
    listener.volume = 0;
    who.move_to( to, true, shoved ? &avoid : nullptr );
    REQUIRE( who.pos_bub() == to );
    CHECK( who.current_movement_mode() == mode );
    CHECK( moves - who.get_moves() == cost );
    CHECK( stamina - who.get_stamina() == burn );
    REQUIRE( sounds::get_monster_sounds().first == std::vector<tripoint_bub_ms> { start } );
    sounds::process_sound_markers( &listener );
    // One tile of attenuation in clear weather, with normal hearing.
    REQUIRE( listener.volume > 0 );
    CHECK( listener.volume == noise - 1 );
}

TEST_CASE( "A dissolved incumbent shares its neighbor allowance with the free pass",
           "[npc_tactics_repair][npc_neighbor_limit]" )
{
    street scene;
    npc &lead = scene.add( point::zero );
    npc &departing = scene.add( point::north );
    {
        const npc_tactics::pass initial;
        REQUIRE( duty( lead ).leader == lead.getID() );
        REQUIRE( duty( departing ).leader == lead.getID() );
    }
    departing.set_mission( NPC_MISSION_GUARD );
    // 25 mutually incompatible leaders in one cell. A distant control
    // pair visits its two local bodies once, so the aggregate is exact.
    for( int i = 0; i < 24; ++i ) {
        npc &stranger = scene.add( point( 1 + i % 5, i / 5 ) );
        stranger.set_fac( faction_id( "no_faction" ) );
    }
    npc &first = scene.add( point( 32, 0 ) );
    npc &second = scene.add( point( 32, 1 ) );
    calendar::turn += 1_turns;
    probe::session events( probe::collection_mode::transition_events );
    {
        const npc_tactics::pass roster;
        CHECK_FALSE( npc_tactics::current_assignment( lead ) );
        CHECK_FALSE( npc_tactics::current_assignment( departing ) );
        REQUIRE( duty( first ).leader == duty( second ).leader );
    }
    int reads = 0;
    for( const auto &e : events.result().transition_events ) {
        if( e.transition == "tactics_work" ) {
            reads += e.work_reads;
        }
    }
    CHECK( reads == 25 * 24 + 2 );
}
