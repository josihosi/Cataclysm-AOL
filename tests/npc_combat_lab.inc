// Included by bandit_live_world_test.cpp to reuse r066_visit_scene and its teardown.
#include "npc_lab_trace.h"
#include "npc_combat_helpers.h"
#include "npc_combat_probe.h"

npc_lab_trace::npc_lab_trace( const std::string &ids ) :
    enabled( raid_decision_trace::environment_binding().valid() )
{
    if( enabled ) {
        REQUIRE_FALSE( std::getenv( selector ) );
        REQUIRE( set_test_env( selector, ids.c_str(), 1 ) == 0 );
    }
}

npc_lab_trace::~npc_lab_trace()
{
    if( enabled ) {
        raid_decision_trace::native_recorder().closeout();
        unset_test_env( selector );
    }
}

namespace
{
// Start with the reserved visitors waiting offscreen at the destination. Moving
// the bubble is setup. Admission, the audible demand and release are game code.
void lab_arrival( r066_visit_scene &scene, const itype_id &kit )
{
    using namespace bandit_live_world;
    const auto reservation = scene.site().active_hostile_operation.reservation;
    const auto origin = project_to<coords::ms>( scene.target ) + point( 5, 12 );
    for( npc *actor : {
             scene.collector, scene.escort
         } ) {
        lab_prepare( *actor, faction_id( "hells_raiders" ), kit );
        g->remove_npc( actor->getID() );
        actor->spawn_at_precise( origin + point( 10, actor == scene.escort ? 1 : 0 ) );
        REQUIRE_FALSE( actor->is_active() );
        REQUIRE_FALSE( get_map().inbounds( actor->pos_abs() ) );
    }
    REQUIRE( reservation.owner == simulation_owner::abstract );
    REQUIRE_FALSE( reservation.shared_route.empty() );
    REQUIRE( reservation.shared_route.back() == scene.target );
    std::cout << "NPC_LAB_STAGE encounter" << std::endl;
    calendar::turn += 1_minutes;
    advance_live_bandit_hostile_approaches_for_test();
    REQUIRE( scene.site().active_hostile_operation.shakedown_waiting_local );
    REQUIRE( scene.site().active_hostile_operation.reservation.owner == simulation_owner::abstract );
    REQUIRE( scene.site().active_hostile_operation.phase == hostile_operation_phase::approaching );
    std::cout << "NPC_LAB_GATE waiting" << std::endl;
    g->place_player_overmap( scene.target, false );
    get_avatar().setpos( origin, false );
    wipe_map_terrain();
    clear_creatures();
    clear_items( 0 );
    clear_fields( 0 );
    get_map().clear_traps();
    g->load_npcs();
    lab_refresh();
    for( npc *actor : {
             scene.collector, scene.escort
         } ) {
        REQUIRE( actor->is_active() );
        REQUIRE( get_creature_tracker().creature_at<npc>( actor->pos_bub() ) == actor );
        REQUIRE( actor->pos_abs() == origin + point( 10, actor == scene.escort ? 1 : 0 ) );
        REQUIRE_FALSE( actor->guaranteed_hostile() );
    }
    std::cout << "NPC_LAB_GATE admitted" << std::endl;
    REQUIRE( scene.communicate() );
    const auto &op = scene.site().active_hostile_operation;
    REQUIRE( op.reservation.owner == simulation_owner::local );
    REQUIRE( op.phase == hostile_operation_phase::committed_contact );
    REQUIRE( op.reservation.member_ids == reservation.member_ids );
    REQUIRE( op.reservation.generation == reservation.generation );
    REQUIRE( op.shakedown_receiver_is_avatar );
    std::cout << "NPC_LAB_GATE parley" << std::endl;
    const auto surface = scene.surface( get_avatar() );
    REQUIRE( surface.valid );
    REQUIRE( consume_explicit_bandit_shakedown_fight_for_test( scene.site(), surface,
             reservation.activity_id, reservation.generation, get_avatar().getID() ) );
    scene.deliver_sound();
    for( npc *actor : {
             scene.collector, scene.escort
         } ) {
        REQUIRE( active_local_assault_site_for( overmap_buffer.global_state.bandit_live_world,
                                                actor->getID() ) == &scene.site() );
        REQUIRE( actor->guaranteed_hostile() );
    }
    std::cout << "NPC_LAB_GATE released\nNPC_LAB_STAGE fixture" << std::endl;
}

void lab_observe( const std::string &scenario, npc &lead, npc *peer, const bool visit )
{
    map &here = get_map();
    avatar &player = get_avatar();
    const bool hold = scenario == "hold";
    const bool blocked = scenario == "blocked";
    const bool loss = scenario == "lost-ally";
    const auto start = lead.pos_bub();
    const auto initial_player = player.pos_bub();
    std::vector<npc *> party{ &lead };
    if( peer ) {
        party.push_back( peer );
        REQUIRE( lead.is_ally( *peer ) );
        REQUIRE( lead.sees( here, *peer ) );
    }
    std::string ids;
    for( npc *actor : party ) {
        REQUIRE( actor->is_active() );
        REQUIRE_FALSE( actor->in_sleep_state() );
        REQUIRE( actor->get_wielded_item() );
        REQUIRE( actor->sees( here, player ) == !( hold || blocked ) );
        REQUIRE( actor->get_speed() > 0 );
        REQUIRE( ( hold || actor->guaranteed_hostile() ) );
        REQUIRE_FALSE( here.route( *actor, pathfinding_target::adjacent( initial_player ) ).empty() );
        ids += ( ids.empty() ? "" : "," ) + std::to_string( actor->getID().get_value() );
    }
    const npc_lab_trace trace( ids );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );

    std::ostringstream stream;
    JsonOut out( stream );
    out.start_object();
    out.member( "scenario", scenario );
    out.member( "seed", Catch::rngSeed() );
    out.member( "faction", lead.get_fac_id().str() );
    out.member( "kit", lead.get_wielded_item()->typeId().str() );
    out.member( "speed", lead.get_speed() );
    out.member( "foe_speed", player.get_speed() );
    out.member( "start_turn", to_turn<int>( calendar::turn ) + 1 );
    out.member( "steps" );
    out.start_array();
    std::set<std::string> failures;
    bool acquired = false;
    bool released = false;
    bool engaged = false;
    std::set<character_id> decided;
    lab_contact contacts;
    get_event_bus().subscribe( &contacts );
    monster *alternative = nullptr;
    std::string phase = hold ? "guard" : blocked ? "occluded" : loss ? "before" : "open";
    for( int turn = 1; turn <= ( hold ? 64 : 16 ); ++turn ) {
        if( blocked && turn == 3 ) {
            REQUIRE_FALSE( lead.sees( here, player ) );
            alternative = &spawn_test_monster( "mon_zombie", start + point( 0, 4 ) );
            REQUIRE( lead.sees( here, *alternative ) );
            REQUIRE_FALSE( here.route( lead, pathfinding_target::adjacent( alternative->pos_bub() ) ).empty() );
            phase = "alternative";
        }
        if( loss && ( turn == 3 || turn == 7 ) ) {
            const bool hidden = turn == 3;
            const auto destination = hidden ? start + point( 8, 0 ) : initial_player;
            REQUIRE_FALSE( get_creature_tracker().creature_at<Creature>( destination ) );
            player.setpos( here, destination );
            lab_refresh();
            REQUIRE( lead.sees( here, player ) == !hidden );
            if( hidden ) {
                REQUIRE( lead.sees( here, *peer ) );
                REQUIRE( rl_dist( lead.pos_bub(), peer->pos_bub() ) <= 4 );
            }
            phase = hidden ? "hidden" : "returned";
        }
        calendar::turn += 1_turns;
        if( visit ) {
            refresh_live_bandit_activation();
            note_live_bandit_aftermath_for_test();
        }
        Creature &focus = alternative ? static_cast<Creature &>( *alternative ) : player;
        contacts.focus = &focus;
        contacts.attempts.clear();
        const int hp = focus.get_hp();
        struct snapshot {
            tripoint_bub_ms position;
            bool visible;
            bool sees_player;
            int decisions;
        };
        std::vector<snapshot> prior;
        for( npc *actor : party ) {
            prior.push_back( { actor->pos_bub(), actor->sees( here, focus ),
                               actor->sees( here, player ), actor->decisions_made() } );
        }
        // Keep the alternative stationary. Otherwise run the loaded scheduler
        // once for the whole party, including native alarm reconciliation.
        if( blocked ) {
            if( process_npc_turn( here, lead ).spun_out ) {
                failures.insert( "decision spinout" );
            }
        } else {
            process_monsters_and_npcs_turn_for_test();
        }
        for( size_t i = 0; i < party.size(); ++i ) {
            npc *actor = party[i];
            const auto &[before, sees, sees_player, previous_decisions] = prior[i];
            const int decisions = actor->decisions_made() - previous_decisions;
            if( decisions > 0 ) {
                decided.insert( actor->getID() );
            }
            const Creature *chosen = actor->current_target();
            const bool attempted = contacts.attempts.count( actor->getID() ) != 0;
            const auto after = actor->pos_bub();
            const int distance = rl_dist( after, focus.pos_bub() );
            const bool flight = actor->get_attitude() == NPCATT_FLEE ||
                                actor->get_attitude() == NPCATT_FLEE_TEMP ||
                                actor->has_effect( efftype_id( "npc_run_away" ) );
            out.start_object();
            out.member( "turn", turn );
            out.member( "id", actor->getID().get_value() );
            out.member( "phase", phase );
            out.member( "before", before.xy() );
            out.member( "after", after.xy() );
            out.member( "range_before", rl_dist( before, focus.pos_bub() ) );
            out.member( "range", distance );
            out.member( "sees_player", sees_player );
            out.member( "visible", sees );
            out.member( "target", chosen == nullptr ? "none" : chosen == &player ? "player" :
                        chosen == alternative ? "alternative" : "other" );
            out.member( "decisions", decisions );
            out.member( "attempted", attempted );
            out.member( "flight", flight );
            // Shared focus HP belongs to the turn, never to an individual in a pair.
            out.member( "focus_hp_loss", hp - focus.get_hp() );
            out.member( "alarm", actor->has_active_faction_alarm() );
            out.member( "ordered", actor->goto_to_this_pos.has_value() );
            out.end_object();
            if( actor->has_effect( efftype_id( "npc_suspend" ) ) ) {
                failures.insert( "decision spinout" );
            }
            if( chosen && chosen->is_npc() && actor->is_ally( *chosen->as_npc() ) ) {
                failures.insert( "targeted ally" );
            }
            if( hold && ( chosen || attempted || rl_dist( after, start ) > 1 ) ) {
                failures.insert( "abandoned quiet post or selected target" );
            }
            if( actor == &lead && decisions > 0 ) {
                acquired |= phase == "before" && chosen == &player;
                released |= phase == "hidden" && !sees && chosen != &player;
            }
            if( ( visit || actor == &lead ) && ( phase == "open" || phase == "returned" ||
                                                 phase == "alternative" ) ) {
                engaged |= attempted;
            }
        }
        if( focus.is_dead_state() || ( engaged && !visit ) ) {
            break;
        }
    }
    out.end_array();
    REQUIRE( work.decisions >= static_cast<int>( decided.size() ) );
    if( decided.size() != party.size() ) {
        failures.insert( "no native decisions" );
    }
    if( loss && !( acquired && released ) ) {
        failures.insert( "missing acquisition or loss" );
    }
    if( !hold && !engaged ) {
        failures.insert( "no engagement" );
    }
    out.member( "opportunities", work.decisions );
    out.member( "unpaid", work.unpaid );
    out.member( "routes", work.routes );
    out.member( "expanded", work.expanded );
    out.member( "approach", work.approach );
    out.member( "reused", work.reused );
    out.member( "deferred", work.deferred );
    out.member( "attacks_evaluated", work.attacks );
    out.member( "failures", failures );
    out.end_object();
    std::cout << "NPC_LAB_RESULT " << stream.str() << std::endl;
    CAPTURE( scenario, failures );
    CHECK( failures.empty() );
}

void run_combat_scene( const std::string &scenario )
{
    restore_on_out_of_scope restore_time( calendar::turn );
    // A martial-arts category test item has no melee damage. Keep the initial
    // repro separate from the capable kit used by NPC_faces_zombies.
    const bool test_item = scenario == "test-item" || scenario == "arrival-test-item";
    const itype_id kit( test_item ? "test_weapon1" : "knife_large" );
    if( scenario == "arrival" || scenario == "arrival-test-item" ) {
        r066_visit_scene scene( true );
        lab_arrival( scene, kit );
        lab_observe( scenario, *scene.collector, scene.escort, true );
        return;
    }
    const bool series = scenario.find( "range-" ) == 0;
    const bool far = scenario == "sighting-bandit" || scenario == "sighting-cannibal";
    const bool resident = far || ( series && scenario.find( "-home-" ) != std::string::npos );
    const bool cannibal = scenario == "melee-cannibal" || scenario == "sighting-cannibal" ||
                          ( series && scenario.find( "-cannibal-" ) != std::string::npos );
    const bool loss = scenario == "lost-ally";
    const bool screened = scenario == "blocked" || scenario == "hold";
    REQUIRE( ( series || far || loss || screened || test_item || scenario == "melee-bandit" ||
               scenario == "melee-cannibal" ) );
    clear_map();
    clear_avatar();
    set_time_to_day();
    on_out_of_scope cleanup( []() {
        clear_npcs();
        sounds::reset_sounds();
    } );
    const tripoint_bub_ms start( 50, 50, 0 );
    map &here = get_map();
    const int range = series ? std::stoi( scenario.substr( scenario.rfind( '-' ) + 1 ) ) :
                      far ? 10 : screened ? 7 : 4;
    get_avatar().setpos( here, start + point( range, 0 ) );
    if( screened || loss ) {
        for( int y = -5; y <= 5; ++y ) {
            here.ter_set( start + point( loss ? 5 : 3, y ), ter_str_id( "t_wall" ) );
        }
    }
    const auto spawn = [&]( const tripoint_bub_ms & pos ) -> npc & {
        npc &actor = spawn_npc( pos.xy(), "test_talker" );
        lab_prepare( actor, faction_id( cannibal ? "cannibal_camp" : "hells_raiders" ), kit );
        actor.setpos( here, pos );
        actor.set_attitude( scenario == "hold" ? NPCATT_NULL : NPCATT_KILL );
        return actor;
    };
    npc &lead = spawn( start );
    npc *peer = loss ? &spawn( start + point( 0, 2 ) ) : nullptr;
    if( scenario == "hold" ) {
        lead.set_guard_pos( lead.pos_abs() );
        lead.set_mission( NPC_MISSION_GUARD );
        REQUIRE( lead.is_guarding() );
    }
    // A faction ID alone does not give an actor a local alarm group.
    auto &world = overmap_buffer.global_state.bandit_live_world;
    restore_on_out_of_scope restore_world( world );
    if( resident ) {
        using namespace bandit_live_world;
        site_record site;
        site.site_id = "combat-lab-home";
        site.site_kind = cannibal ? owned_site_kind::cannibal_camp : owned_site_kind::bandit_camp;
        site.anchor = lead.pos_abs_omt();
        member_record resident;
        resident.npc_id = lead.getID();
        resident.npc_template_id = "test_talker";
        resident.home_spawn_tile = lead.pos_abs();
        resident.state = member_state::at_home;
        site.members.push_back( resident );
        site.living_total = 1;
        world.sites = { site };
        REQUIRE_FALSE( lead.faction_alarm_group().empty() );
    }
    lab_refresh();
    if( series ) {
        REQUIRE( rl_dist( lead.pos_bub(), get_avatar().pos_bub() ) == range );
        REQUIRE( lead.sees( here, get_avatar().pos_bub() ) );
        REQUIRE( lead.attitude_to( get_avatar() ) == Creature::Attitude::HOSTILE );
        REQUIRE_FALSE( lead.rules.has_flag( ally_rule::forbid_engage ) );
        REQUIRE( lead.faction_alarm_group().empty() == !resident );
    }
    lab_observe( scenario, lead, peer, false );
}

} // namespace

TEST_CASE( "seeded NPC combat lab", "[.][npc_combat_lab]" )
{
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    scoped_weather_override sunny( weather_type_id( "sunny" ) );
    const char *setting = std::getenv( "CAOL_COMBAT_CASE" );
    REQUIRE( setting );
    REQUIRE( Catch::rngSeed() != 0 );
    const std::string scenario( setting );
    run_combat_scene( scenario );
}

TEST_CASE( "NPC combat controlled range series", "[.][npc_combat_ranges]" )
{
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    scoped_weather_override sunny( weather_type_id( "sunny" ) );
    REQUIRE( Catch::rngSeed() != 0 );
    const std::string group = GENERATE( "bandit", "cannibal" );
    const std::string membership = GENERATE( "home", "free" );
    const int distance = GENERATE( 4, 6, 7, 8, 9, 10 );
    CAPTURE( group, membership, distance );
    run_combat_scene( "range-" + group + "-" + membership + "-" + std::to_string( distance ) );
}

TEST_CASE( "NPC combat lab local controls", "[.][npc_combat_controls]" )
{
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    scoped_weather_override sunny( weather_type_id( "sunny" ) );
    REQUIRE( Catch::rngSeed() != 0 );
    const std::string scenario = GENERATE( "melee-bandit", "melee-cannibal", "sighting-bandit",
                                           "sighting-cannibal", "blocked", "lost-ally", "hold" );
    run_combat_scene( scenario );
}
