#include "options_helpers.h"
#include <charconv>
#include <string_view>

#include "game_constants.h"
#include "creature_tracker.h"
#include "npc_combat_helpers.h"
#include "npc_lab_trace.h"

namespace
{

struct bubble_radio_actor {
    character_id id;
    tripoint_abs_ms pos = tripoint_abs_ms::invalid;
    tripoint_abs_omt target = tripoint_abs_omt::invalid;
    tripoint_abs_omt goal = tripoint_abs_omt::invalid;
    std::vector<tripoint_abs_omt> route;
    std::optional<tripoint_abs_ms> guard;
    int decisions = 0;
    int stored = 0;
    int local = 0;
    bool canonical = false;
    bool inbounds = false;
    bool travelling = false;
    bool guarding = false;
    bool dead = false;
    bool combat = false;
    bool retreating = false;
    bool sleeping = false;
    bool ordered = false;

    bool has_assigned_post() const {
        return guarding && !travelling && route.empty() && guard &&
               project_to<coords::omt>( *guard ) == target;
    }

    bool arrived() const {
        return has_assigned_post() && guard == pos;
    }
};

struct bubble_radio_frame {
    int turn = 0;
    tripoint_abs_ms player;
    tripoint_abs_sm origin;
    const char *phase = "solo";
    int arrival_deadline = -1;
    int departure = -1;
    bool split = false;
    bool waiting = false;
    bool outing_valid = true;
    std::vector<bubble_radio_actor> actors;
};

void bubble_radio_step( const char *event, const bubble_radio_frame &before,
                        const bubble_radio_frame &after )
{
    const auto owner = []( const bubble_radio_actor & who ) {
        return who.local ? "local" : who.stored ? "overmap" : "missing";
    };
    const auto job = []( const bubble_radio_actor & who ) {
        return who.dead ? "dead" : who.retreating ? "retreat" : who.combat ? "combat" :
               who.sleeping ? "asleep" :
               who.travelling ? "travel" : who.guarding ? "guard" : "idle";
    };
    const auto next = []( const bubble_radio_actor & who ) {
        return who.route.empty() ? "-" : who.route.back().to_string();
    };
    for( std::size_t i = 0; i < after.actors.size(); ++i ) {
        const auto &a = before.actors[i];
        const auto &b = after.actors[i];
        std::cout << "\nBUBBLE_STEP " << event << " turn=" << before.turn << "->" << after.turn
                  << " player=" << before.player.to_string() << "->" << after.player.to_string()
                  << " edge=" << before.origin.to_string() << "->" << after.origin.to_string()
                  << " id=" << b.id.get_value() << " ms=" << a.pos.to_string() << "->" << b.pos.to_string()
                  << " owner=" << owner( a ) << "->" << owner( b )
                  << " copies=" << b.stored << '/' << b.local
                  << " phase=" << before.phase << "->" << after.phase
                  << " job=" << job( a ) << "->" << job( b )
                  << " progress=" << a.route.size() << ':' << next( a )
                  << "->" << b.route.size() << ':' << next( b )
                  << " goal=" << a.goal.to_string() << "->" << b.goal.to_string()
                  << " target=" << b.target.to_string() << std::endl;
    }
}

void bubble_radio_require( bool condition, const char *event, const bubble_radio_frame &before,
                           const bubble_radio_frame &after )
{
    if( !condition ) {
        bubble_radio_step( event, before, after );
        INFO( event );
        REQUIRE( condition );
    }
}

struct bubble_radio_progress {
    bool coarse = false;
    bool entered = false;
    bool walked = false;
    bool exited = false;
    bool rallied = false;
};

} // namespace

namespace
{
// Bootstrap the normal game mode before the roster fixture replaces the overmap.
struct bubble_radio_world {
    bubble_radio_world() {
        const auto world_name = world_generator->active_world->world_name;
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world_name ) );
    }
};
struct bubble_radio_fixture : bubble_radio_world, camp_roster_review_fixture {
    void journey( bool quick, bool pursuit = false );
};
} // namespace

TEST_CASE_METHOD( bubble_radio_fixture, "radio and ordinary travellers finish across the reality bubble",
                  "[.][bubble_radio]" )
{
    journey( false );
}

TEST_CASE_METHOD( bubble_radio_fixture, "scheduled human travel through first local action",
                  "[.][npc_lab_overmap]" )
{
    journey( true );
}

TEST_CASE_METHOD( bubble_radio_fixture, "radio admission does not grant or consume a pursuer's action",
                  "[.][npc_motor_radio]" )
{
    journey( true, true );
}

#include "npc_lab_overmap.inc"

void bubble_radio_fixture::journey( const bool quick, const bool pursuit )
{
    using namespace bandit_live_world;
    const char *env = std::getenv( "CAOL_BUBBLE_CASE" );
    const std::string_view input = env ? env : "0";
    int case_number = -1;
    const auto parsed = std::from_chars( input.data(), input.data() + input.size(), case_number );
    INFO( "CAOL_BUBBLE_CASE = " << input );
    const auto current_turn = []() { return to_turn<int>( calendar::turn ); };
    std::cout << "\nBUBBLE_STEP setup turn=" << current_turn()
              << " player=" << get_avatar().pos_abs().to_string() << " case=" << input << std::endl;
    REQUIRE( parsed.ec == std::errc{} );
    REQUIRE( parsed.ptr == input.data() + input.size() );
    REQUIRE( case_number >= 0 );
    REQUIRE( case_number < 8 );
    const bool walking = ( case_number & 1 ) != 0;
    const bool persistence = ( case_number & 2 ) != 0;
    const bool solo = ( case_number & 4 ) != 0;
    override_option disable_llm( "LLM_INTENT_ENABLE", "false" );
    override_option disable_autosave( "AUTOSAVE", "false" );
    restore_on_out_of_scope restore_time( calendar::turn );
    restore_radio_fixture_memory restore_memory;
    restore_radio_fixture_zones restore_zones;
    REQUIRE( world_generator );
    REQUIRE( world_generator->active_world );
    const std::string world_name = world_generator->active_world->world_name;
    CAPTURE( world_name );
    REQUIRE( world_name.rfind( "Test World 测试世界", 0 ) == 0 );

    const tripoint_abs_omt camp = place( overmap_special_id( "cannibal_camp" ) );
    const auto region = overmap_buffer.get_existing_om_global( camp );
    REQUIRE( region.om );
    const tripoint_abs_omt entry = camp + point( 4, 0 );
    const tripoint_abs_omt meeting = camp + point( solo ? 7 : 6, 0 );
    const tripoint_abs_omt hide = camp + point( 3, -1 );
    for( int x = -4; x <= 14; ++x ) {
        for( int y = -4; y <= 6; ++y ) {
            const auto tile = region.local + point( x, y );
            if( !region.om->overmap_special_at( tile ) ) {
                region.om->ter_set( tile, oter_id( y == 0 ? "road_ew" : "field" ) );
            }
        }
    }
    // The only woodland close to the meeting gives the crew a post west of
    // the edge. The speaker goes east to the agreed meeting instead.
    if( !solo ) {
        REQUIRE_FALSE( region.om->overmap_special_at( region.local + point( 3, -1 ) ) );
        overmap_buffer.ter_set( hide, oter_id( "forest" ) );
    }
    overmap_buffer.clear_mongroups();
    clear_creatures();
    set_time_to_day();
    const int cadence = to_turns<int>( time_between_npc_OM_moves );
    set_time( time_point::from_turn( ( current_turn() / cadence + 1 ) * cadence - 1 ) );
    clear_avatar();
    // Two input actions can reverse a submap shift within one turn on the
    // level lane, without an intervening simulation tick for the NPC.
    get_avatar().set_mutation( trait_id( "QUICK" ) );
    REQUIRE( get_avatar().wear_item( item( itype_id( "sneakers" ) ), false ) );
    const tripoint_abs_sm origin = project_to<coords::sm>( entry ) - point( 0, 2 );
    const auto prepare_ground = [&]( const tripoint_abs_sm &start ) {
        map &here = get_map();
        here.load( start, false );
        here.clear_spawns();
        here.clear_traps();
        for( const tripoint_bub_ms &p : here.points_in_rectangle( tripoint_bub_ms::zero,
                 tripoint_bub_ms( MAPSIZE_X - 1, MAPSIZE_Y - 1, 0 ) ) ) {
            // Screen the observer from the lookout along the walking lane.
            here.ter_set( p, ter_id( p.y() == HALF_MAPSIZE_Y ? "t_wall" : "t_floor" ) );
            here.furn_set( p, furn_str_id::NULL_ID() );
        }
    };
    prepare_ground( origin - point( 2, 0 ) );
    prepare_ground( origin );
    const tripoint_abs_ms station = get_map().get_abs(
                                        tripoint_bub_ms( HALF_MAPSIZE_X, HALF_MAPSIZE_Y + SEEY - 1, 0 ) );
    CAPTURE( camp, entry, meeting, station );
    get_avatar().setpos( get_map(), get_map().get_bub( station ) );
    get_map().invalidate_map_cache( 0 );
    get_map().build_map_cache( 0 );

    int mission_id = -1;
    std::string site_id;
    std::vector<character_id> ids;
    on_out_of_scope cleanup( [&]() {
        // The isolated native runner owns deletion of its disposable test world.
        if( !world_generator->active_world ) {
            world_generator->set_active_world( world_generator->get_world( world_name ) );
        }
        for( const auto id : ids ) {
            g->remove_npc( id );
        }
        get_avatar().reset_all_missions();
        if( mission *quest = mission_id >= 0 ? mission::find( mission_id, true ) : nullptr ) {
            if( quest->in_progress() ) {
                quest->remove_active_world_mission( *quest );
            }
        }
        if( solo && !ids.empty() ) {
            if( auto who = overmap_buffer.remove_npc( ids.front() ) ) {
                if( who->get_faction() ) {
                    who->get_faction()->remove_member( who->getID() );
                }
            }
        }
    } );
    if( solo ) {
        const tripoint_abs_omt start = camp + point::east;
        auto who = make_shared_fast<npc>();
        who->normalize();
        who->load_npc_template( npc_template_test_talker );
        who->spawn_at_precise( project_to<coords::ms>( start ) + point( SEEX, SEEY ) );
        who->goal = meeting;
        who->omt_path = overmap_buffer.get_travel_path( start, meeting,
                        overmap_path_params::for_npc() ).points;
        REQUIRE_FALSE( who->omt_path.empty() );
        who->set_attitude( NPCATT_NULL );
        who->set_mission( NPC_MISSION_TRAVELLING );
        ids.push_back( who->getID() );
        overmap_buffer.insert_npc( who );
    } else {
        REQUIRE( register_abstract_sites_near( state, camp, 0, existing_special_lookup ).created_sites == 1 );
        REQUIRE( state.sites.size() == 1 );
        site_id = state.sites.front().site_id;
        const tripoint_abs_omt caller = get_avatar().pos_abs_omt();
        const auto scan = radio_contacts::scan_nearby( caller );
        const auto channel = std::find_if( scan.humans.begin(), scan.humans.end(),
        [&]( const auto & contacts ) {
            return std::any_of( contacts.begin(), contacts.end(), [&]( const auto & contact ) {
                return contact.site_id == site_id;
            } );
        } );
        REQUIRE( channel != scan.humans.end() );
        const int number = static_cast<int>( std::distance( scan.humans.begin(), channel ) ) + 1;
        const radio_contacts::human_contact contact{ radio_contacts::human_role::cannibal, {}, site_id };
        const npc *speaker = radio_contacts::find_speaker( contact, caller, number );
        REQUIRE( speaker );
        const character_id speaker_id = speaker->getID();
        radio_meeting::offer offer;
        offer.landmark = meeting;
        const auto accepted = radio_meeting::accept( get_avatar(), contact, speaker_id, number, offer );
        const mission *quest = get_avatar().get_active_mission();
        if( quest ) {
            mission_id = quest->get_id();
        }
        REQUIRE( accepted == radio_meeting::acceptance::agreed );
        REQUIRE( quest );
        const auto *site = state.find_site( site_id );
        REQUIRE( site );
        REQUIRE( site->radio_outing );
        ids = site->radio_outing->members;
        REQUIRE( ids.size() == 3 );
        REQUIRE( ids.front() == speaker_id );
        REQUIRE( std::set<character_id>( ids.begin(), ids.end() ).size() == ids.size() );
        CAPTURE( site->radio_outing->hiding_tile, site->radio_outing->split_tile, hide, entry );
        REQUIRE( site->radio_outing->hiding_tile == hide );
        REQUIRE( site->radio_outing->split_tile == entry );
    }

    const auto sample = [&]() {
        bubble_radio_frame frame;
        frame.turn = current_turn();
        frame.player = get_avatar().pos_abs();
        frame.origin = get_map().get_abs_sub();
        const auto *site = solo ? nullptr : state.find_site( site_id );
        const auto *outing = site && site->radio_outing ? &*site->radio_outing : nullptr;
        if( !solo ) {
            const mission *quest = mission::find( mission_id, true );
            frame.split = outing && outing->split;
            frame.arrival_deadline = outing ? outing->arrival_deadline_turn : -1;
            frame.departure = outing ? outing->departure_turn : -1;
            frame.waiting = frame.departure > frame.turn;
            frame.phase = !outing ? "missing" : outing->returning ? "return" :
                          radio_meeting::camp_combat_active( mission_id ) ? "combat" :
                          frame.waiting ? "meeting-wait" : frame.split ? "split" : "rally";
            frame.outing_valid = outing && outing->members == ids && outing->mission_uid == mission_id &&
                                 outing->split_tile == entry && outing->hiding_tile == hide &&
                                 !outing->returning && !radio_meeting::camp_combat_active( mission_id ) &&
                                 quest && quest->in_progress() && quest->get_npc_id() == ids.front() &&
                                 quest->get_assigned_player_id() == get_avatar().getID() &&
                                 quest->get_radio_meeting() &&
                                 quest->get_radio_meeting()->waiting_tile == meeting;
        }
        for( const character_id id : ids ) {
            bubble_radio_actor who;
            who.id = id;
            who.target = solo || ( frame.split && id == ids.front() ) ? meeting :
                         frame.split ? hide : entry;
            const auto body = overmap_buffer.find_npc( id );
            overmap_buffer.foreach_npc( [&]( const npc & stored ) {
                who.stored += stored.getID() == id;
            } );
            const npc *local = nullptr;
            for( const npc &actor : g->all_npcs() ) {
                if( actor.getID() == id ) {
                    ++who.local;
                    local = &actor;
                }
            }
            if( body ) {
                who.pos = body->pos_abs();
                who.decisions = body->decisions_made();
                const auto *owner = overmap_buffer.find_loaded_overmap(
                                        project_to<coords::om>( body->pos_abs_omt() ).xy() );
                who.canonical = owner && owner->find_npc( id ) == body &&
                                ( local == nullptr || local == body.get() ) &&
                                body->is_active() == ( local != nullptr );
                who.inbounds = get_map().inbounds( who.pos );
                who.goal = body->goal;
                who.route = body->omt_path;
                who.guard = body->get_guard_post();
                who.travelling = body->is_travelling();
                who.guarding = body->is_guarding();
                who.dead = body->is_dead();
                who.combat = body->current_target() && body->get_ai_danger() > 0;
                who.retreating = body->get_attitude() == NPCATT_FLEE ||
                                 body->get_attitude() == NPCATT_FLEE_TEMP;
                who.sleeping = body->in_sleep_state();
                const auto *member = site ? site->find_member( id ) : nullptr;
                who.ordered = solo ? !radio_meeting::has_camp_order( *body ) &&
                              !radio_meeting::has_traveler_order( *body ) :
                              radio_meeting::has_camp_order( *body ) &&
                              member && member->state == member_state::outbound;
            }
            frame.actors.push_back( std::move( who ) );
        }
        return frame;
    };

    auto now = sample();
    const auto initial = now;
    std::vector<bubble_radio_progress> progress( ids.size() );
    tripoint_abs_ms expected_player = station;
    const auto verify = [&]( const bubble_radio_frame &before, bool native_turn ) {
        bubble_radio_require( now.player == expected_player, "player-position", before, now );
        bubble_radio_require( now.outing_valid, "radio-ownership-or-mission", before, now );
        const char *event = before.split != now.split || before.waiting != now.waiting ?
                            "radio-phase" : nullptr;
        for( std::size_t i = 0; i < ids.size(); ++i ) {
            const auto &a = before.actors[i];
            const auto &b = now.actors[i];
            auto &seen = progress[i];
            CAPTURE( i, b.id.get_value() );
            bubble_radio_require( b.stored == 1 && b.local <= 1 && b.canonical,
                                  "lost-or-duplicate", before, now );
            bubble_radio_require( ( b.local == 1 ) == b.inbounds, "owner-bounds", before, now );
            bubble_radio_require( !b.dead, "unexpected-death", before, now );
            bubble_radio_require( !b.combat, "unexpected-combat", before, now );
            bubble_radio_require( !b.retreating, "unexpected-retreat", before, now );
            bubble_radio_require( !b.sleeping, "unexpected-sleep", before, now );
            bubble_radio_require( b.ordered, "order-changed", before, now );
            bubble_radio_require( b.has_assigned_post() || ( b.travelling && b.goal == b.target &&
                                  ( b.route.empty() ? project_to<coords::omt>( b.pos ) == b.target :
                                    b.route.front() == b.target ) ),
                                  "stale-or-abandoned-route", before, now );
            const auto old_omt = project_to<coords::omt>( a.pos );
            const auto new_omt = project_to<coords::omt>( b.pos );
            if( a.local != b.local ) {
                event = "ownership";
            } else if( !event && ( old_omt != new_omt || a.arrived() != b.arrived() ) ) {
                event = b.arrived() ? "arrived" : "waypoint";
            }
            if( native_turn && !a.local && old_omt != new_omt ) {
                bubble_radio_require( square_dist( old_omt, new_omt ) == 1, "skipped-overmap-leg",
                                      before, now );
                seen.coarse |= !b.local;
            }
            seen.entered |= !a.local && b.local;
            seen.exited |= native_turn && before.split && a.local && !b.local && a.pos != b.pos;
            seen.walked |= native_turn && now.turn > before.turn && now.turn % cadence != 0 &&
                           a.travelling && a.local && b.local && square_dist( a.pos, b.pos ) == 1;
            seen.rallied |= b.local && new_omt == entry;
        }
        if( event ) {
            bubble_radio_step( event, before, now );
        }
    };
    verify( initial, false );
    bubble_radio_step( "departure", initial, initial );
    for( const auto &who : initial.actors ) {
        bubble_radio_require( !who.local && who.travelling, "departure-already-local", initial, now );
    }

    const auto advance = [&]() {
        const auto before = now;
        if( get_avatar().get_moves() > 0 ) {
            if( quick ) {
                get_avatar().pause();
            } else {
                get_avatar().set_moves( 0 );
            }
        }
        const bool ended = g->do_turn();
        now = sample();
        bubble_radio_require( !ended, "game-ended", before, now );
        if( now.turn == before.turn ) {
            for( std::size_t i = 0; i < ids.size(); ++i ) {
                bubble_radio_require( now.actors[i].pos == before.actors[i].pos &&
                                      now.actors[i].local == before.actors[i].local &&
                                      now.actors[i].route == before.actors[i].route,
                                      "same-turn-travel-after-load", before, now );
            }
        }
        verify( before, true );
    };
    if( quick ) {
        REQUIRE( case_number == 0 );
        // Keep the roster fixture's fixed map seed. Vary only the live journey.
        REQUIRE( Catch::rngSeed() != 0 );
        rng_set_engine_seed( Catch::rngSeed() );
        if( pursuit ) {
            // The first traveler enters on the third due service in this
            // lane. Run the entire journey up to two turns before admission.
            const int due = now.turn + 2 * cadence + 1;
            while( now.turn < due - 3 ) {
                advance();
            }
            const auto start = get_avatar().pos_bub() + point( 9, 0 );
            npc &hunter = spawn_npc( start.xy(), "test_talker" );
            const auto hunter_id = hunter.getID();
            on_out_of_scope remove_hunter( [hunter_id]() {
                g->remove_npc( hunter_id );
                if( const auto body = overmap_buffer.remove_npc( hunter_id ) ) {
                    body->get_faction()->remove_member( hunter_id );
                }
            } );
            lab_prepare( hunter, faction_id( "hells_raiders" ), itype_id( "knife_large" ) );
            hunter.set_attitude( NPCATT_KILL );
            hunter.set_moves( 0 );
            lab_refresh();
            REQUIRE( hunter.sees( get_map(), get_avatar() ) );
            character_id admitted;
            for( int i = -2; i <= 1; ++i ) {
                const auto before = now;
                const int decisions = hunter.decisions_made();
                const int range = rl_dist( hunter.pos_abs(), station );
                advance();
                CAPTURE( i, due, now.turn, range, hunter.pos_abs(), hunter.get_moves() );
                REQUIRE( now.turn == due + i );
                CHECK( hunter.current_target() == &get_avatar() );
                CHECK( hunter.decisions_made() == decisions + 1 );
                CHECK( rl_dist( hunter.pos_abs(), station ) == range - 1 );
                CHECK( hunter.get_moves() <= 0 );
                REQUIRE( get_creature_tracker().creature_at<npc>( hunter.pos_bub() ) == &hunter );
                for( std::size_t n = 0; n < ids.size(); ++n ) {
                    const auto &old = before.actors[n];
                    const auto &actor = now.actors[n];
                    if( !old.local ) {
                        CHECK( actor.decisions == old.decisions );
                    }
                    if( !old.local && actor.local ) {
                        REQUIRE( i == 0 );
                        REQUIRE_FALSE( admitted.is_valid() );
                        admitted = actor.id;
                    } else if( i == 1 && actor.id == admitted ) {
                        CHECK( actor.local == 1 );
                        CHECK( actor.decisions > old.decisions );
                    }
                }
                if( i == 0 ) {
                    REQUIRE( admitted.is_valid() );
                }
            }
            return;
        }
        lab_radio_trip( now, advance, cadence, site_id, mission_id );
        return;
    }
    const auto reload = [&]( const char *event ) {
        const auto before = now;
        bubble_radio_step( event, before, before );
        bubble_radio_require( g->save(), "save-failed", before, before );
        bubble_radio_require( turn_handler::cleanup_at_end(), "cleanup-failed", before, before );
        world_generator->set_active_world( nullptr );
        bubble_radio_require( g->load( world_name ), "load-failed", before, before );
        now = sample();
        verify( before, false );
        bubble_radio_require( before.turn == now.turn && before.origin == now.origin &&
                              before.split == now.split && before.departure == now.departure &&
                              before.arrival_deadline == now.arrival_deadline,
                              "reloaded-clock-map-or-phase", before, now );
        for( std::size_t i = 0; i < ids.size(); ++i ) {
            const auto &a = before.actors[i];
            const auto &b = now.actors[i];
            CAPTURE( i, b.id.get_value() );
            bubble_radio_require( a.pos == b.pos && a.local == b.local && a.goal == b.goal &&
                                  a.route == b.route && a.guard == b.guard && a.travelling == b.travelling,
                                  "reloaded-actor-changed", before, now );
        }
        bubble_radio_step( "reloaded", before, now );
    };
    const auto walk = [&]( const point &direction, bool same_turn = false ) {
        if( !same_turn ) {
            advance();
        }
        const auto before = now;
        CAPTURE( same_turn, get_avatar().get_moves() );
        bubble_radio_require( get_avatar().get_moves() > 0, "walk-budget", before, now );
        expected_player += direction;
        const bool moved = g->walk_move( get_map().get_bub( expected_player ), false, false );
        now = sample();
        bubble_radio_require( moved, "walk-blocked", before, now );
        verify( before, false );
    };

    std::optional<std::size_t> crossing_actor;
    bool reloaded_local = false;
    bool recrossed = false;
    int quiet_arrival_turn = -1;
    std::vector<tripoint_abs_ms> occupied_posts;
    for( int elapsed = 0; elapsed < 12 * cadence; ++elapsed ) {
        advance();
        if( !crossing_actor ) {
            for( std::size_t i = 0; i < ids.size(); ++i ) {
                const auto &who = now.actors[i];
                if( progress[i].coarse && !who.local &&
                    project_to<coords::omt>( who.pos ).x() == entry.x() - 1 &&
                    get_map().inbounds( who.pos + point( 2 * SEEX, 0 ) ) ) {
                    crossing_actor = i;
                    break;
                }
            }
            if( crossing_actor ) {
                bubble_radio_require( now.player == station, "player-moved-before-travel", initial, now );
                if( persistence ) {
                    reload( "save-before-entry" );
                }
                if( walking ) {
                    const std::size_t i = *crossing_actor;
                    // Each walk mutates now through the lambda. Keep all three snapshots by value.
                    const auto approach = now;
                    for( int steps = 0; steps <= SEEX && !now.actors[i].local; ++steps ) {
                        walk( point::west );
                    }
                    bubble_radio_require( now.actors[i].local && approach.origin != now.origin &&
                                          approach.actors[i].pos == now.actors[i].pos,
                                          "walking-entry", approach, now );
                    const auto inside = now;
                    walk( point::east, true );
                    bubble_radio_require( !now.actors[i].local && inside.origin != now.origin &&
                                          inside.actors[i].pos == now.actors[i].pos,
                                          "walking-exit", inside, now );
                    const auto outside = now;
                    walk( point::west );
                    bubble_radio_require( now.actors[i].local && outside.origin != now.origin &&
                                          outside.actors[i].pos == now.actors[i].pos,
                                          "walking-reentry", outside, now );
                    recrossed = true;
                    bubble_radio_step( "recrossed", approach, now );
                    if( persistence ) {
                        reload( "save-after-entry" );
                        reloaded_local = true;
                    }
                    for( int steps = 0; steps <= SEEX && now.player != station; ++steps ) {
                        walk( point::east );
                    }
                    bubble_radio_require( now.player == station && now.origin == origin,
                                          "walking-return-to-station", approach, now );
                }
            }
        }
        if( persistence && crossing_actor && !reloaded_local && now.actors[*crossing_actor].local ) {
            reload( "save-after-entry" );
            reloaded_local = true;
        }
        const bool settled = ( solo || ( now.split && now.waiting ) ) &&
                             std::all_of( now.actors.begin(), now.actors.end(),
        []( const bubble_radio_actor &who ) { return who.arrived(); } );
        if( settled ) {
            if( quiet_arrival_turn < 0 ) {
                quiet_arrival_turn = now.turn;
                for( const auto &who : now.actors ) {
                    occupied_posts.push_back( who.pos );
                }
                bubble_radio_step( "assigned-posts", now, now );
            }
            for( std::size_t i = 0; i < ids.size(); ++i ) {
                CAPTURE( i, ids[i].get_value() );
                bubble_radio_require( now.actors[i].pos == occupied_posts[i],
                                      "left-assigned-post", initial, now );
            }
            if( now.turn >= quiet_arrival_turn + 3 ) {
                break;
            }
        } else {
            quiet_arrival_turn = -1;
            occupied_posts.clear();
        }
    }

    bubble_radio_require( crossing_actor.has_value() && ( !walking || recrossed ) &&
                          ( !persistence || reloaded_local ), "missing-transfer-milestone", initial, now );
    bubble_radio_require( quiet_arrival_turn >= 0 && now.turn >= quiet_arrival_turn + 3,
                          "arrival-timeout", initial, now );
    for( std::size_t i = 0; i < ids.size(); ++i ) {
        const auto &seen = progress[i];
        const auto &who = now.actors[i];
        CAPTURE( i, who.id.get_value() );
        bubble_radio_require( seen.coarse && seen.entered && who.pos != initial.actors[i].pos &&
                              who.arrived(), "incomplete-journey", initial, now );
        if( i == 0 ) {
            bubble_radio_require( who.local && seen.walked, "missing-local-travel", initial, now );
        }
        if( !solo ) {
            bubble_radio_require( seen.rallied && ( i == 0 || ( seen.exited && !who.local ) ),
                                  "incomplete-formation-split", initial, now );
        }
    }
    bubble_radio_step( "settled", initial, now );
    std::cout << "\nBUBBLE_OK " << case_number << std::endl;
}
