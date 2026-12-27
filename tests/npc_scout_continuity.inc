// Shares the signal, dispatch, cargo and registered-load checks of the seed campaign.
namespace
{
void scout_turn_continuity( bool staged )
{
    using namespace bandit_live_world;
    override_option food( "NO_NPC_FOOD", "true" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    override_option autosave( "AUTOSAVE", "false" );
    scoped_weather_override weather( weather_type_id( "clear" ) );
    const auto world = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    r067_handover_reload( world );
    g->set_safe_mode( SAFE_MODE_OFF );
    r067_fresh_scout_journey journey;
    journey.start( false, false, true );
    const auto ids = journey.members();
    REQUIRE( ids.size() == 2 );
    const auto job = journey.site().active_outing.activity_id;
    const auto generation = journey.scout_generation();
    const auto body = [&]( character_id id ) {
        const auto who = overmap_buffer.find_npc( id );
        REQUIRE( who );
        REQUIRE_FALSE( who->is_dead() );
        return who;
    };
    const auto check_pair = [&]() {
        const auto &outing = journey.site().active_outing;
        REQUIRE( outing.activity_id == job );
        REQUIRE( outing.generation == generation );
        REQUIRE( outing.member_ids == ids );
        REQUIRE_FALSE( outing.local_projection_reconciliation_rejected );
        for( const auto id : ids ) {
            const auto who = body( id );
            int stored = 0;
            overmap_buffer.foreach_npc( [&]( const npc & resident ) {
                stored += resident.getID() == id;
            } );
            REQUIRE( stored == 1 );
            int local = 0;
            for( const npc &actor : g->all_npcs() ) {
                if( actor.getID() == id ) {
                    REQUIRE( &actor == who.get() );
                    ++local;
                }
            }
            REQUIRE( local == static_cast<int>( who->is_active() ) );
            if( local ) {
                REQUIRE( get_creature_tracker().creature_at<npc>( who->pos_bub() ) == who.get() );
            }
        }
    };
    const auto advance = [&]() {
        const time_point before = calendar::turn;
        if( get_avatar().get_moves() > 0 ) {
            get_avatar().pause();
        }
        REQUIRE_FALSE( g->do_turn() );
        REQUIRE( calendar::turn == before + 1_turns );
    };
    const auto setup = [&]() {
        const time_point before = calendar::turn;
        REQUIRE( g->new_game );
        get_avatar().set_moves( 0 );
        REQUIRE_FALSE( g->do_turn() );
        REQUIRE( calendar::turn == before );
    };
    setup();
    const auto lead = ids.front();
    const auto peer = ids.back();
    const auto route_deadline = calendar::turn + 20_minutes;
    while( body( lead )->omt_path.size() < 5 && calendar::turn < route_deadline ) {
        advance();
    }
    const auto route = body( lead )->omt_path;
    REQUIRE( route.size() >= 5 );
    if( staged ) {
        // Same declared intervention as scout-split-reversal-v1. No further NPC placement.
        body( lead )->spawn_at_precise( project_to<coords::ms>( route[3] ) + point( 12, 12 ) );
    }
    journey.move_player( route.front() );
    const auto station = get_avatar().pos_abs();
    check_pair();
    const auto until = calendar::turn + 45_minutes;
    std::set<character_id> remote_steps;
    std::set<character_id> admitted;
    while( calendar::turn < until ) {
        const auto a = body( lead )->pos_abs();
        const auto b = body( peer )->pos_abs();
        advance();
        REQUIRE( get_avatar().pos_abs() == station );
        for( const auto id : ids ) {
            const auto actor = body( id );
            if( actor->is_active() ) {
                if( admitted.insert( id ).second ) {
                    std::cout << "\nNPC_SCOUT entry id=" << id.get_value() << " turn="
                              << to_turn<int>( calendar::turn ) << " at=" << actor->pos_abs() << '\n';
                    check_pair();
                }
            } else if( !admitted.count( id ) && actor->pos_abs() != ( id == lead ? a : b ) ) {
                remote_steps.insert( id );
            }
        }
        if( staged ? !admitted.empty() : admitted.size() == 2 ) {
            break;
        }
    }
    check_pair();
    if( !staged ) {
        REQUIRE( remote_steps.size() == 2 );
        REQUIRE( admitted.size() == 2 );
        REQUIRE( body( lead )->is_active() );
        REQUIRE( body( peer )->is_active() );
        return;
    }
    REQUIRE( body( lead )->is_active() );
    REQUIRE_FALSE( body( peer )->is_active() );
    REQUIRE( journey.site().active_outing.structural_admission.staged.size() == 1 );
    REQUIRE( body( lead )->get_bandit_live_world_projection_lease().owner == "admission" );
    const auto saved = calendar::turn;
    const auto snapshot = [&]( character_id id ) {
        const auto actor = body( id );
        return std::make_tuple( actor->pos_abs(), actor->get_moves(), actor->get_stamina(),
                                actor->get_hp(), actor->is_active(), actor->get_fac_id() );
    };
    const auto a = snapshot( lead );
    const auto b = snapshot( peer );
    const auto epoch = journey.site().active_outing.handoff_epoch;
    const auto settled = journey.site().active_outing.activation.active_turns;
    journey.reload();
    g->set_safe_mode( SAFE_MODE_OFF );
    REQUIRE( calendar::turn == saved );
    check_pair();
    CHECK( a == snapshot( lead ) );
    CHECK( b == snapshot( peer ) );
    const int decisions = body( lead )->decisions_made();
    setup();
    check_pair();
    CHECK( a == snapshot( lead ) );
    CHECK( b == snapshot( peer ) );
    CHECK( body( lead )->decisions_made() == decisions );
    REQUIRE( journey.site().active_outing.handoff_epoch == epoch );
    REQUIRE( journey.site().active_outing.activation.active_turns == settled );
    REQUIRE( body( lead )->get_bandit_live_world_projection_lease().owner == "admission" );
    journey.move_player( journey.away );
    g->reload_npcs();
    REQUIRE_FALSE( body( lead )->is_active() );
    const auto departure = std::get<0>( a );
    REQUIRE( body( lead )->pos_abs() == departure );
    const auto limit = calendar::turn + 30_minutes;
    while( calendar::turn < limit && body( lead )->get_bandit_live_world_projection_lease().present ) {
        advance();
    }
    REQUIRE_FALSE( body( lead )->get_bandit_live_world_projection_lease().present );
    REQUIRE( body( lead )->pos_abs() == departure );
    const auto &outing = journey.site().active_outing;
    REQUIRE( outing.coarse_member_work.at( lead ).serviced_active_turns ==
             outing.activation.active_turns );
    while( calendar::turn < limit && ( body( lead )->pos_abs() == departure ||
                                       body( peer )->pos_abs() == std::get<0>( b ) ) ) {
        advance();
    }
    check_pair();
    for( const auto id : ids ) {
        const auto actor = body( id );
        CHECK_FALSE( actor->is_active() );
        CHECK( actor->pos_abs() != ( id == lead ? departure : std::get<0>( b ) ) );
        std::cout << "\nNPC_SCOUT resume id=" << id.get_value() << " turn="
                  << to_turn<int>( calendar::turn ) << " at=" << actor->pos_abs() << '\n';
    }
}
} // namespace

TEST_CASE( "Save a split scout pair and resume both after reversing the bubble",
           "[.][npc_scout_split_reload]" )
{
    scout_turn_continuity( true );
}

TEST_CASE( "Stationary bubble admits both scouts without moving either into position",
           "[.][npc_scout_natural]" )
{
    scout_turn_continuity( false );
}
