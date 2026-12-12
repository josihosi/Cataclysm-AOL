#include "avatar_action.h"

#include <exception>
#include <list>

TEST_CASE( "distant scout partners cross the bubble and carry their report home",
           "[.][bubble_long]" )
{
    using namespace bandit_live_world;
    const char *case_text = std::getenv( "CAOL_BUBBLE_CASE" );
    case_text = case_text ? case_text : "0";
    char *end = nullptr;
    const long parsed = std::strtol( case_text, &end, 10 );
    CAPTURE( case_text );
    REQUIRE( end != case_text );
    REQUIRE( *end == '\0' );
    REQUIRE( parsed >= 0 );
    REQUIRE( parsed <= 7 );
    const int number = static_cast<int>( parsed );
    const bool walking = ( number & 1 ) != 0;
    const bool saving = ( number & 2 ) != 0;
    const bool cannibal = ( number & 4 ) != 0;

    // Bootstrap the normal turn driver in the disposable Catch world before
    // placing the fixture. The optional round trips below contain the scouts.
    REQUIRE( world_generator->active_world );
    const std::string world_name = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    r067_handover_reload( world_name );
    rng_set_engine_seed( 67021 );
    override_option autosave( "AUTOSAVE", "false" );
    override_option food( "NO_NPC_FOOD", "true" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    scoped_weather_override weather( weather_type_id( "clear" ) );

    // Same field and concealed-lookout setup as the fresh scout journey, with
    // room for more than 20 OMT of travel to the actual lookout. The known
    // shelter is scenario input. The planner still selects the party and route.
    const tripoint_abs_omt target( 131, 143, 0 );
    const tripoint_abs_omt cover = target + point( 0, -3 );
    const tripoint_abs_omt home = target + point( -24, 0 );
    const tripoint_abs_omt player_omt = target + point( -1, -2 );
    const auto player_start = project_to<coords::ms>( player_omt ) + point( 6, 6 );
    const std::string camp_kind = cannibal ? "cannibal_camp" : "bandit_camp";
    const std::string faction_name = cannibal ? "cannibal_camp" : "hells_raiders";
    const std::string role = cannibal ? "cannibal_hunter" : "bandit";
    std::cout << "\nBUBBLE_STEP case=" << number << " stage=setup camp=" << camp_kind
              << " home=" << home << " target=" << target << " player_start=" << player_start
              << std::endl;

    clear_avatar();
    clear_npcs();
    get_avatar().set_mutation( trait_id( "DEBUG_CLOAK" ) );
    g->set_safe_mode( SAFE_MODE_OFF );
    set_time( calendar::start_of_cataclysm );
    set_time_to_day();
    reset_live_light_sample_cache();
    auto &world = overmap_buffer.global_state.bandit_live_world;
    world.clear();
    for( int y = target.y() - 5; y <= target.y() + 5; ++y ) {
        for( int x = home.x() - 3; x <= target.x() + 6; ++x ) {
            const tripoint_abs_omt cell( x, y, 0 );
            overmap_buffer.ter_set( cell, oter_id( cell == cover ? "forest" : "field" ) );
        }
    }
    for( const auto center : { home, target + point( 3, 0 ), player_omt } ) {
        REQUIRE( g->place_player_overmap( center, false ) );
        clear_map_with_vision( -1, 4, false );
        get_map().save();
    }
    // The scenario is a known shelter lead on previously cleared terrain.
    // Avoid generating an unplaced map special without its palette parameters.
    overmap_buffer.ter_set( target, oter_id( "shelter_north" ) );
    get_avatar().setpos( player_start, false );
    get_map().invalidate_map_cache( 0 );
    get_map().build_map_cache( 0 );
    clear_creatures();
    sounds::reset_sounds();

    // Provide a physical emitter for the watch. The game samples it without
    // test intervention. An empty watch timing out is not an observation.
    const auto light = get_map().get_bub( project_to<coords::ms>( target ) + point( 0, 1 ) );
    REQUIRE( get_map().inbounds( light ) );
    get_map().add_field( light, field_type_id( "fd_fire" ), 3, -12_hours );
    const auto special_at = [&]( const tripoint_abs_omt &cell ) -> std::optional<std::string> {
        return cell == home ? std::optional<std::string>( camp_kind ) : std::nullopt;
    };
    REQUIRE( register_abstract_site( world, anchor_source_kind::overmap_special, camp_kind,
                                    home, special_at, 4 ) );
    const std::string site_id = world.sites.front().site_id;
    for( int i = 0; i < 4; ++i ) {
        auto resident = make_shared_fast<npc>();
        resident->normalize();
        resident->load_npc_template( npc_template_id( role ) );
        resident->set_fac( faction_id( faction_name ) );
        resident->spawn_at_precise( project_to<coords::ms>( home ) + point( 10, 10 + i ) );
        overmap_buffer.insert_npc( resident );
        REQUIRE( claim_tracked_spawn( world, role, resident->getID(), resident->pos_abs(),
                                     camp_kind, std::nullopt, special_at ) );
    }
    site_record &camp = world.sites.front();
    const int dispatch_minute = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    const auto bounty = classify_structural_bounty_terrain( "shelter" );
    REQUIRE( upsert_structural_bounty_lead( camp, target, bounty, dispatch_minute ) );
    const auto lead_id = make_structural_bounty_lead_id( site_id, target, bounty.terrain_class );
    const auto *lead = camp.intelligence_map.find_lead( lead_id );
    REQUIRE( lead );
    auto plan = plan_structural_bounty_outing( camp, *lead, dispatch_minute );
    CAPTURE( plan.notes );
    REQUIRE( plan.valid );
    int watch_path_budget = 8;
    const auto route = live_bandit_structural_route_read_for_test( camp, plan, watch_path_budget );
    INFO( route.summary );
    REQUIRE( refine_structural_outing_route( camp, dispatch_minute, route, plan ) );
    REQUIRE( apply_structural_bounty_outing_plan( camp, plan, dispatch_minute ) );
    const auto ids = camp.active_outing.member_ids;
    REQUIRE( ids.size() == 2 );
    REQUIRE( ids.front() != ids.back() );
    const std::string activity = camp.active_outing.activity_id;
    const int generation = camp.active_outing.generation;
    const auto watch = camp.active_outing.selected_watch_omt;
    const std::string job = camp.active_outing.job_type;
    CAPTURE( site_id, activity, generation, watch, job );
    REQUIRE( watch == cover );
    REQUIRE( rl_dist( home, watch ) >= 20 );
    REQUIRE( job == "scout" );
    for( const auto id : ids ) {
        const auto scout = overmap_buffer.find_npc( id );
        REQUIRE( scout );
        scout->i_add( item( itype_id( "binoculars" ) ) );
        if( ( scout->has_flag( json_character_flag( "MYOPIC" ) ) ||
              scout->has_flag( json_character_flag( "MYOPIC_IN_LIGHT" ) ) ) &&
            !scout->worn_with_flag( flag_id( "FIX_NEARSIGHT" ) ) ) {
            const item glasses( itype_id( "glasses_eye" ) );
            while( !scout->can_wear( glasses ).success() ) {
                const auto worn = scout->worn.first_item_covering_bp( *scout,
                                  bodypart_id( "eyes" ) );
                REQUIRE( worn );
                std::list<item> removed;
                REQUIRE( scout->takeoff( worn, &removed ) );
                REQUIRE_FALSE( removed.empty() );
                for( const item &gear : removed ) {
                    scout->i_add( gear );
                }
            }
            REQUIRE( scout->wear_item( glasses, false ) );
        }
    }
    prepare_live_bandit_abstract_scout_travel_for_test();

    struct body_read {
        tripoint_abs_ms ms;
        tripoint_abs_omt goal;
        int route_left = 0;
        int stored = 0;
        int loaded = 0;
        bool lease = false;
        bool authenticated = false;
        bool inbounds = false;
        bool dead = false;
        bool incapacitated = false;
        bool fleeing = false;
        bool fighting = false;
        member_state roster = member_state::missing;
    };
    struct journey_read {
        int turn = 0;
        tripoint_abs_ms player;
        tripoint_abs_sm origin;
        simulation_owner owner = simulation_owner::abstract;
        scout_phase phase = scout_phase::assembling;
        int epoch = -1;
        int waypoint = -1;
        int native_waypoint = -1;
        int observed = -1;
        int progress = -1;
        std::size_t facts = 0;
        bool interrupted = false;
        bool active = false;
        bool same_outing = false;
        bool reconciled = false;
        tripoint_abs_omt lookout;
        std::array<body_read, 2> bodies;
    };
    const auto find_camp = [&]() {
        return overmap_buffer.global_state.bandit_live_world.find_site( site_id );
    };
    const auto read = [&]() {
        journey_read result;
        result.turn = to_turn<int>( calendar::turn );
        result.player = get_avatar().pos_abs();
        result.origin = get_map().get_abs_sub();
        const auto *site = find_camp();
        const auto *outing = site ? &site->active_outing : nullptr;
        if( outing ) {
            result.owner = outing->owner;
            result.phase = outing->phase;
            result.epoch = outing->handoff_epoch;
            result.waypoint = outing->waypoint_index;
            result.native_waypoint = outing->actor_route_waypoint;
            result.observed = outing->assessment.observation_started_minutes;
            result.progress = outing->assessment.last_progress_minutes;
            result.facts = outing->observations.size();
            result.interrupted = outing->assessment.interruption &&
                                 outing->assessment.interruption->pending();
            result.active = outing->is_active();
            result.same_outing = outing->member_ids == ids && outing->generation == generation &&
                                 outing->activity_id == activity && outing->job_type == job &&
                                 outing->target_omt == target;
            result.reconciled = !outing->local_projection_reconciliation_rejected;
            result.lookout = outing->selected_watch_omt;
        }
        const auto persistent = overmap_buffer.get_overmap_npcs();
        auto local = g->all_npcs();
        for( std::size_t i = 0; i < ids.size(); ++i ) {
            const auto id = ids[i];
            auto &body = result.bodies[i];
            const npc *stored = nullptr;
            const npc *loaded = nullptr;
            for( const auto &actor : persistent ) {
                if( actor && actor->getID() == id ) {
                    stored = actor.get();
                    ++body.stored;
                }
            }
            for( const npc &actor : local ) {
                if( actor.getID() == id ) {
                    loaded = &actor;
                    ++body.loaded;
                }
            }
            const auto *member = site ? site->find_member( id ) : nullptr;
            if( member ) {
                body.roster = member->state;
            }
            if( const npc *actor = loaded ? loaded : stored ) {
                const auto &lease = actor->get_bandit_live_world_projection_lease();
                body.ms = actor->pos_abs();
                body.goal = actor->goal;
                body.route_left = static_cast<int>( actor->omt_path.size() );
                body.inbounds = get_map().inbounds( body.ms );
                body.lease = lease.present;
                body.dead = actor->is_dead();
                body.incapacitated = actor->duty_incapacitated();
                body.fleeing = actor->get_attitude() == NPCATT_FLEE ||
                               actor->get_attitude() == NPCATT_FLEE_TEMP;
                body.fighting = loaded && actor->current_target() && actor->get_ai_danger() > 0;
                const auto *owner = overmap_buffer.get_existing( project_to<coords::om>(
                                        actor->pos_abs_omt().xy() ) );
                body.authenticated = stored && owner && owner->find_npc( id ).get() == stored &&
                                     ( !loaded || ( stored == loaded && loaded->is_active() ) );
                if( result.active && result.owner == simulation_owner::local &&
                    body.roster != member_state::at_home ) {
                    body.authenticated &= lease.present && lease.owner == "local" &&
                                          lease.site_id == site_id &&
                                          lease.activity_id == activity &&
                                          lease.generation == generation &&
                                          lease.handoff_epoch == result.epoch;
                } else if( lease.present ) {
                    body.authenticated &= site && lease.owner == "admission" &&
                                          lease.site_id == site_id &&
                                          structural_admission_lease_matches(
                                              *site, id, lease.activity_id, lease.generation,
                                              lease.handoff_epoch, lease.last_advanced_minutes );
                }
            }
        }
        return result;
    };

    auto current = read();
    auto previous = current;
    const auto trace = [&]( const char *stage, const std::string &detail = std::string() ) {
        for( std::size_t i = 0; i < ids.size(); ++i ) {
            const auto &old = previous.bodies[i];
            const auto &body = current.bodies[i];
            std::cout << "\nBUBBLE_STEP case=" << number << " stage=" << stage
                      << " turn=" << previous.turn << "->" << current.turn
                      << " player=" << previous.player << "->" << current.player
                      << " origin=" << previous.origin << "->" << current.origin
                      << " id=" << ids[i].get_value() << " ms=" << old.ms << "->" << body.ms
                      << " owner=" << to_string( previous.owner ) << "->"
                      << to_string( current.owner ) << " loaded=" << old.loaded << "->"
                      << body.loaded << " stored=" << body.stored
                      << " lease=" << body.lease << " inbounds=" << body.inbounds
                      << " roster=" << to_string( body.roster ) << " dead=" << body.dead
                      << " incapacitated=" << body.incapacitated << " flee=" << body.fleeing
                      << " combat=" << body.fighting
                      << " job=" << job << " phase=" << to_string( previous.phase ) << "->"
                      << to_string( current.phase ) << " epoch=" << previous.epoch << "->"
                      << current.epoch
                      << " waypoint=" << current.waypoint << '/' << current.native_waypoint
                      << " route=" << old.route_left << "->" << body.route_left
                      << " observed=" << current.observed << " progress=" << current.progress
                      << " facts=" << current.facts << " interrupted=" << current.interrupted
                      << " goal=" << old.goal << "->" << body.goal
                      << " watch=" << current.lookout << " target=" << target;
            if( !detail.empty() ) {
                std::cout << " detail=\"" << detail << '"';
            }
            std::cout << std::endl;
        }
    };
    const auto require = [&]( bool condition, const char *stage ) {
        if( !condition ) {
            trace( stage );
            INFO( stage );
            REQUIRE( condition );
        }
    };
    const auto all_bodies = [&]( const auto &predicate ) {
        return std::all_of( current.bodies.begin(), current.bodies.end(), predicate );
    };
    const auto both_local = [&]() {
        return current.active && current.owner == simulation_owner::local &&
               all_bodies( []( const body_read &b ) { return b.loaded == 1 && b.inbounds; } );
    };
    const auto both_outside = [&]() {
        return current.active && current.owner == simulation_owner::abstract &&
               all_bodies( []( const body_read &b ) {
            return b.loaded == 0 && !b.inbounds && !b.lease;
        } );
    };
    const auto verify = [&]() {
        require( find_camp() != nullptr, "camp-missing" );
        require( all_bodies( []( const body_read &b ) {
            return !b.dead && b.roster != member_state::dead;
        } ), "scout-death" );
        require( all_bodies( []( const body_read &b ) {
            return b.roster != member_state::missing;
        } ), "camp-marked-member-missing" );
        require( all_bodies( []( const body_read &b ) {
            return b.stored == 1 && b.loaded <= 1;
        } ), "lost-or-duplicated-body" );
        require( !current.active || ( current.same_outing && current.reconciled ),
                 "outing-changed" );
        require( current.phase != scout_phase::lost, "outing-declared-lost" );
        require( all_bodies( []( const body_read &b ) { return !b.fighting; } ), "scout-combat" );
        require( all_bodies( []( const body_read &b ) { return !b.fleeing; } ), "scout-retreat" );
        require( all_bodies( []( const body_read &b ) {
            return b.authenticated && ( b.loaded == 0 || b.inbounds );
        } ), "registry-or-lease-mismatch" );
    };
    const auto tick = [&]( const tripoint_rel_ms &step = tripoint_rel_ms::zero ) {
        previous = current;
        auto &player = get_avatar();
        const auto expected = previous.player + step;
        if( step != tripoint_rel_ms::zero ) {
            REQUIRE( player.get_moves() > 0 );
            bool melee = false;
            const bool acted = avatar_action::move( player, get_map(), step, &melee );
            if( !acted || melee || player.pos_abs() != expected ) {
                current = read();
                require( false, "walk-blocked-or-combat" );
            }
        }
        if( player.get_moves() > 0 ) {
            player.set_moves( 0 );
        }
        const int expected_turn = previous.turn + ( g->new_game ? 0 : 1 );
        bool ended = false;
        {
            on_out_of_scope failure_trace( [&]() {
                if( std::uncaught_exceptions() ) {
                    current = read();
                    trace( "native-turn-exception" );
                }
            } );
            ended = g->do_turn();
        }
        current = read();
        require( !ended && current.turn == expected_turn, "unexpected-native-turn-clock" );
        require( current.player == expected, "unexpected-avatar-displacement" );
        verify();
        if( current.epoch != previous.epoch || current.phase != previous.phase ||
            current.owner != previous.owner || current.lookout != previous.lookout ||
            current.interrupted != previous.interrupted ||
            current.bodies[0].loaded != previous.bodies[0].loaded ||
            current.bodies[1].loaded != previous.bodies[1].loaded ||
            current.bodies[0].roster != previous.bodies[0].roster ||
            current.bodies[1].roster != previous.bodies[1].roster ) {
            trace( "transition" );
        }
    };
    const auto until = [&]( const time_duration &limit, const auto &reached, const char *stage ) {
        const auto deadline = calendar::turn + limit;
        INFO( "deadline_turn=" << to_turn<int>( deadline ) );
        while( !reached() && calendar::turn < deadline ) {
            require( current.active, "outing-ended-before-milestone" );
            tick();
        }
        require( reached(), stage );
        trace( stage );
    };

    trace( "dispatched" );
    verify();
    const bool dispatched_from_home = all_bodies( [&]( const body_read &b ) {
        return project_to<coords::omt>( b.ms ) == home;
    } );
    require( both_outside() && current.phase == scout_phase::outbound && dispatched_from_home,
             "expected-offscreen-pair-at-home" );
    const auto departure = current;
    until( 90_minutes, [&]() {
        return both_outside() && current.phase == scout_phase::outbound &&
               all_bodies( [&]( const body_read &b ) {
            return rl_dist( project_to<coords::omt>( b.ms ), home ) >= 4 &&
                   rl_dist( project_to<coords::omt>( b.ms ), watch ) < rl_dist( home, watch ) &&
                   b.route_left > 0 && rl_dist( b.goal, watch ) < rl_dist( home, watch );
        } );
    }, "stationary-outbound-progress" );
    require( current.origin == departure.origin, "map-shifted-during-stationary-outbound" );
    const auto distant = current;

    const auto reload = [&]( const char *stage ) {
        trace( stage );
        previous = current;
        const auto &outing = find_camp()->active_outing;
        const auto assessment = r067_return_record_bytes( outing.assessment );
        const auto shared_route = outing.shared_route;
        std::array<std::vector<tripoint_abs_omt>, 2> paths;
        for( std::size_t i = 0; i < ids.size(); ++i ) {
            paths[i] = overmap_buffer.find_npc( ids[i] )->omt_path;
        }
        const bool saved = g->save();
        INFO( g->last_save_result() );
        require( saved, "save-failed" );
        r067_handover_reload( world_name );
        current = read();
        trace( "reloaded-by-id" );
        verify();
        require( current.turn == previous.turn && current.player == previous.player &&
                 current.owner == previous.owner && current.epoch == previous.epoch &&
                 current.phase == previous.phase && current.waypoint == previous.waypoint &&
                 current.native_waypoint == previous.native_waypoint && current.same_outing,
                 "reload-rewound-journey" );
        require( find_camp()->active_outing.shared_route == shared_route &&
                 r067_return_record_bytes( find_camp()->active_outing.assessment ) == assessment,
                 "reload-changed-route-or-assessment" );
        for( std::size_t i = 0; i < ids.size(); ++i ) {
            const auto &old = previous.bodies[i];
            const auto &body = current.bodies[i];
            require( body.ms == old.ms && body.loaded == old.loaded && body.lease == old.lease &&
                     body.goal == old.goal && overmap_buffer.find_npc( ids[i] )->omt_path == paths[i],
                     "reload-changed-body-position-owner-or-destination" );
        }
    };

    if( saving ) {
        reload( "save-before-entry" );
    }
    const auto watching = [&]() {
        return both_local() && current.phase == scout_phase::observing && current.observed >= 0 &&
               all_bodies( [&]( const body_read &b ) {
            return project_to<coords::omt>( b.ms ) == current.lookout;
        } );
    };
    until( 150_minutes, watching, "physical-local-watch" );
    require( current.lookout == watch && current.epoch > distant.epoch &&
             current.origin == departure.origin, "stationary-local-admission" );
    {
        scout_observation::site_reader optics;
        for( const auto id : ids ) {
            const auto actor = overmap_buffer.find_npc( id );
            std::string reason;
            const bool eligible = actor && optics.watching_member( *find_camp(), *actor, &reason );
            INFO( reason );
            require( eligible, "actual-scout-cannot-observe-from-lookout" );
        }
    }

    if( saving ) {
        reload( "save-local-watch" );
    }
    if( walking ) {
        const auto at_watch = current;
        const tripoint_rel_ms south( 0, 1, 0 );
        trace( "walk-away" );
        for( int i = 0; i < MAPSIZE_X && !all_bodies( []( const body_read &b ) {
        return b.loaded == 0 && !b.inbounds;
        } ); ++i ) {
            if( get_avatar().get_moves() <= 0 ) {
                tick();
                --i;
                continue;
            }
            tick( south );
        }
        require( current.origin != at_watch.origin && current.player != player_start,
                 "walk-did-not-shift-boundary" );
        until( 10_minutes, both_outside, "walked-outside-and-released" );
        if( saving ) {
            reload( "save-walked-outside" );
        }
        const int release_epoch = current.epoch;
        require( release_epoch > at_watch.epoch && current.phase == scout_phase::observing,
                 "walk-unload-lost-watch" );
        for( int i = 0; i < MAPSIZE_X && current.player != player_start; ++i ) {
            if( get_avatar().get_moves() <= 0 ) {
                tick();
                --i;
                continue;
            }
            tick( -south );
        }
        require( current.player == player_start, "walk-back-did-not-return-to-start" );
        until( 10_minutes, watching, "walked-back-and-rejoined" );
        if( saving ) {
            reload( "save-rejoined" );
        }
        require( current.epoch > release_epoch, "watch-not-readmitted-after-walking" );
    }

    until( 300_minutes, [&]() {
        return scout_phase_requires_homeward_only( current.phase );
    }, "watch-ended-homeward" );
    const bool quiet_return = current.phase == scout_phase::returning_report ||
                              current.phase == scout_phase::returning_home;
    require( both_local() && quiet_return &&
             !current.interrupted && current.observed >= 0 && current.progress > current.observed &&
             current.facts > 0,
             "watch-did-not-produce-a-quiet-report" );
    const std::string exit = find_camp()->active_outing.assessment.exit_reason;
    INFO( exit );
    require( exit == "normal watch assessment complete" ||
             exit == "signal-founded site watch complete",
             "watch-ended-without-completed-or-inconclusive-assessment" );
    require( !find_camp()->active_outing.local_handoff.cohesion_abort_return,
             "watch-ended-on-cohesion-abort" );
    trace( "assessment-settled", exit );
    if( saving ) {
        reload( "save-local-homeward" );
    }
    const auto returning = current;
    until( 45_minutes, both_outside, "homeward-transfer" );
    require( scout_phase_requires_homeward_only( current.phase ) && current.epoch > returning.epoch &&
             find_camp()->active_outing.local_handoff.is_abstract_resume() &&
             current.origin == returning.origin,
             "missing-native-to-overmap-return-handoff" );
    for( std::size_t i = 0; i < ids.size(); ++i ) {
        const auto &body = current.bodies[i];
        const auto &snapshots = find_camp()->active_outing.local_handoff.members;
        const auto handoff = std::find_if( snapshots.begin(), snapshots.end(), [&]( const auto &entry ) {
            return entry.npc_id == ids[i];
        } );
        require( handoff != snapshots.end() && !handoff->dead &&
                 !get_map().inbounds( handoff->exit_position ) &&
                 rl_dist( handoff->exit_position, previous.bodies[i].ms ) <= 2 * SEEX &&
                 rl_dist( handoff->exit_position, body.ms ) <= 2 * SEEX &&
                 rl_dist( body.ms, project_to<coords::ms>( home ) ) <
                 rl_dist( returning.bodies[i].ms, project_to<coords::ms>( home ) ),
                 "scout-did-not-physically-exit-homeward" );
    }
    if( saving ) {
        reload( "save-overmap-homeward" );
    }
    const auto released = current;

    const auto home_ms = project_to<coords::ms>( home );
    until( 45_minutes, [&]() {
        if( !both_outside() || !scout_phase_requires_homeward_only( current.phase ) ) {
            return false;
        }
        for( std::size_t i = 0; i < ids.size(); ++i ) {
            const auto &body = current.bodies[i];
            if( rl_dist( body.ms, home_ms ) + 2 * SEEX > rl_dist( released.bodies[i].ms, home_ms ) ||
                body.route_left == 0 || rl_dist( body.goal, home ) >=
                rl_dist( project_to<coords::omt>( released.bodies[i].ms ), home ) ) {
                return false;
            }
        }
        return true;
    }, "overmap-homeward-progress" );
    until( 180_minutes, [&]() {
        return all_bodies( [&]( const body_read &b ) {
            return b.roster == member_state::at_home && project_to<coords::omt>( b.ms ) == home;
        } );
    }, "physical-home-arrival" );
    until( 90_minutes, [&]() { return !current.active; }, "report-delivery" );
    const auto &report = find_camp()->current_scout_report;
    // Physical delivery can promote a provisional site signal to optical evidence.
    trace( "report-read", report.assessment.exit_reason );
    CAPTURE( find_camp()->applied_return_generation, report.source_generation,
             report.source_activity_id, report.source_job_type, report.target_omt,
             report.carrier_ids.size(), report.casualty_ids.size(), report.observations.size() );
    const bool optical = report.assessment.exit_reason ==
                         "current watch optical evidence returned by physical carrier" &&
                         report.assessment.readiness_latched &&
                         report.assessment.site_signal_observed_minutes >= 0;
    require( find_camp()->applied_return_generation == generation &&
             report.source_generation == generation && report.source_activity_id == activity &&
             report.source_job_type == job && report.target_omt == target && report.casualty_ids.empty() &&
             report.carrier_ids.size() == ids.size() && !report.observations.empty() &&
             ( report.assessment.exit_reason == exit || optical ),
             "original-quiet-scout-report-not-delivered" );
    for( std::size_t i = 0; i < ids.size(); ++i ) {
        const auto &body = current.bodies[i];
        require( body.roster == member_state::at_home && body.loaded == 0 && !body.lease &&
                 project_to<coords::omt>( body.ms ) == home && body.ms != released.bodies[i].ms &&
                 std::count( report.carrier_ids.begin(), report.carrier_ids.end(), ids[i] ) == 1,
                 "scout-never-returned-to-camp" );
    }
    require( current.player == player_start, "avatar-displaced-at-home-arrival" );
    trace( "both-home-report-delivered" );
    std::cout << "\nBUBBLE_OK " << number << std::endl;
}
