// Use the native short-ambush arena and birth helper in writhing_stalker_test.cpp.
#include "do_turn.h"
#include "worldfactory.h"

static const char *lab_phase( writhing_stalker::lifecycle_phase phase )
{
    using writhing_stalker::lifecycle_phase;
    switch( phase ) {
        case lifecycle_phase::idle:
            return "idle";
        case lifecycle_phase::shadowing:
            return "shadowing";
        case lifecycle_phase::approaching:
            return "approaching";
        case lifecycle_phase::attacking:
            return "attacking";
        case lifecycle_phase::retreating:
            return "retreating";
        case lifecycle_phase::searching:
            return "searching";
        case lifecycle_phase::cooldown:
            return "cooldown";
    }
    return "unknown";
}

TEST_CASE( "local stalker on ordinary advancing turns", "[.][npc_lab_stalker]" )
{
    REQUIRE( Catch::rngSeed() != 0 );
    REQUIRE( world_generator->active_world );
    const auto world = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world ) );
    override_option autosave( "AUTOSAVE", "false" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    scoped_weather_override clear( weather_type_id( "clear" ) );
    g->set_safe_mode( SAFE_MODE_OFF );
    clear_map_without_vision();
    clear_npcs();
    set_time( calendar::turn_zero + 1_days + 1_turns );
    map &here = get_map();
    avatar &player = get_avatar();
    const tripoint_bub_ms center( 65, 65, 0 );
    prepare_writhing_stalker_arena( here, center );
    player.setpos( here, center );
    refresh_writhing_stalker_arena( here );
    const auto start = calendar::turn;
    if( g->new_game ) {
        player.pause();
        REQUIRE_FALSE( g->do_turn() );
        REQUIRE( calendar::turn == start );
    }
    rng_set_engine_seed( Catch::rngSeed() );
    monster &stalker = spawn_new_stalker_fixture( center + point::east * 3 );
    stalker.anger = 100;
    stalker.aggro_character = true;
    const auto id = stalker.predator_state().actor_id;
    REQUIRE_FALSE( id.empty() );
    REQUIRE( writhing_stalker::can_observe_actor( stalker, player ) );
    std::ostringstream stream;
    JsonOut out( stream );
    out.start_object();
    out.member( "scenario", "stalker" );
    out.member( "seed", Catch::rngSeed() );
    out.member( "start_turn", to_turn<int>( start ) );
    out.member( "species", stalker.type->id.str() );
    out.member( "id", id );
    out.member( "player_ms", player.pos_abs() );
    out.member( "steps" );
    out.start_array();
    bool observed = false;
    bool progressed = false;
    std::cout << "NPC_LAB_STAGE local" << std::endl;
    for( int i = 1; i <= 16; ++i ) {
        const auto before = stalker.pos_abs();
        const auto attempts = stalker.writhing_stalker_state().attempt_sequence;
        if( player.get_moves() > 0 ) {
            player.pause();
        }
        REQUIRE_FALSE( g->do_turn() );
        REQUIRE( calendar::turn == start + i * 1_turns );
        REQUIRE( player.pos_bub() == center );
        const auto *owner = overmap_buffer.global_state.predator_activity.find( id );
        REQUIRE( owner );
        REQUIRE( owner->confirmed );
        REQUIRE( owner->owner == predator_activation::representation::local );
        REQUIRE( owner->position );
        REQUIRE( get_creature_tracker().find( *owner->position ).get() == &stalker );
        const auto &state = stalker.writhing_stalker_state();
        const bool evidence = state.observed_character_id == player.getID().get_value() &&
                              state.has_last_observed_position &&
                              state.last_observed_position == player.pos_abs() &&
                              state.evidence_turn == to_turn<int>( calendar::turn );
        observed |= evidence;
        progressed |= before != stalker.pos_abs() || state.attempt_sequence > attempts;
        out.start_object();
        out.member( "turn", to_turn<int>( calendar::turn ) );
        out.member( "before_ms", before );
        out.member( "after_ms", stalker.pos_abs() );
        out.member( "player_observed", evidence );
        out.member( "evidence_turn", state.evidence_turn );
        out.member( "phase", lab_phase( state.phase ) );
        out.member( "attempts", state.attempt_sequence - attempts );
        out.end_object();
    }
    out.end_array();
    std::vector<std::string> failures;
    if( !observed ) {
        failures.emplace_back( "no native avatar observation" );
    }
    if( !progressed ) {
        failures.emplace_back( "no displacement or interaction" );
    }
    out.member( "failures", failures );
    out.end_object();
    std::cout << "NPC_LAB_RESULT " << stream.str() << std::endl;
    CAPTURE( failures );
    CHECK( failures.empty() );
}
