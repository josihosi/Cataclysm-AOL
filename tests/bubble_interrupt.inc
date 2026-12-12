// Included at the end of bandit_live_world_test.cpp.
TEST_CASE( "Interrupted homeward scouts retain custody through the south edge",
           "[.][bubble_interrupt]" )
{
    using namespace bandit_live_world;
    const char *input = std::getenv( "CAOL_BUBBLE_CASE" );
    const std::string option = input ? input : "0";
    CAPTURE( option );
    REQUIRE( option.size() == 1 );
    REQUIRE( option.front() >= '0' );
    REQUIRE( option.front() <= '7' );
    const int number = option.front() - '0';
    const bool walking = number & 1;
    const bool persistence = number & 2;
    const bool injury = number & 4;
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    override_option generated_monsters( "SPAWN_DENSITY", "0" );
    override_option food( "NO_NPC_FOOD", "true" );
    scoped_weather_override weather( weather_type_id( "clear" ) );

    // Same retained, already returning pair as the ordinary cohesion motor
    // test. Keep their real positions, routes, equipment and operation.
    REQUIRE( g->save() );
    const auto test_world = world_generator->active_world->world_name;
    r067_handover_reload( test_world );
    r055_scene scene;
    scene.load( false, true, false, "tests/data/r067_pair_cohesion_5556981.json" );
    const auto site_id = scene.site().site_id;
    const auto home = scene.site().anchor;
    const auto ids = scene.site().active_outing.member_ids;
    const auto activity = scene.site().active_outing.activity_id;
    const auto job = scene.site().active_outing.job_type;
    const int generation = scene.site().active_outing.generation;
    REQUIRE( ids.size() == 2 );
    REQUIRE( ids.front() != ids.back() );
    const auto victim = ids.back();
    const auto victim_name = scene.actor( victim.get_value() ).get_name();
    std::vector<character_id> living = ids;
    std::vector<character_id> dead;
    std::optional<tripoint_abs_ms> corpse;
    std::optional<time_point> death_turn;
    std::set<tripoint_abs_ms> blocked;

    // An enclosed two-square observation perch. One south step will roll
    // the map by a submap. Both variants start on precisely the same tile.
    const tripoint_abs_sm origin( get_map().get_abs_sub().xy(), 1 );
    get_map().load( origin, false );
    const tripoint_bub_ms perch( HALF_MAPSIZE_X + 1, HALF_MAPSIZE_Y + SEEY - 1, 1 );
    for( const auto &p : get_map().points_in_radius( perch, 2 ) ) {
        const bool floor = p == perch || p == perch + point::south;
        get_map().furn_set( p, furn_id( "f_null" ) );
        get_map().remove_trap( p );
        get_map().ter_set( p, ter_id( floor ? "t_floor" : "t_wall" ) );
    }
    get_avatar().setpos( get_map(), perch, false );
    get_avatar().set_moves( get_avatar().get_speed() );
    const auto start = get_avatar().pos_abs();
    g->reload_npcs();
    clear_creatures();
    for( int z : { 0, 1 } ) {
        get_map().invalidate_map_cache( z );
        get_map().build_map_cache( z, true );
    }
    if( injury ) {
        item token( itype_id( "rock" ) );
        token.set_var( "r067_handover_cargo", std::to_string( victim.get_value() ) );
        scene.actor( victim.get_value() ).i_add( token );
    }

    bool walked = false;
    int exits = 0;
    int reloads = 0;
    std::map<character_id, std::string> motor;
    struct sample {
        std::string line;
        std::string state;
        std::optional<tripoint_abs_ms> ms;
        bool active = false;
    };
    using samples = std::map<character_id, sample>;
    const auto read = [&]() {
        samples result;
        const auto *camp = overmap_buffer.global_state.bandit_live_world.find_site( site_id );
        for( const auto id : ids ) {
            auto &s = result[id];
            std::ostringstream line;
            line << "turn=" << to_turn<int>( calendar::turn ) << " player=" << get_avatar().pos_abs();
            const auto body = overmap_buffer.find_npc( id );
            if( body ) {
                s.ms = body->pos_abs();
                s.active = body->is_active();
                const auto &lease = body->get_bandit_live_world_projection_lease();
                const bool retreat = body->get_attitude() == NPCATT_FLEE ||
                                     body->get_attitude() == NPCATT_FLEE_TEMP ||
                                     body->has_effect( efftype_id( "npc_run_away" ) ) ||
                                     body->has_effect( efftype_id( "npc_flee_player" ) );
                const bool waiting = motor[id].find( "move_pause/" ) == 0;
                const char *status = body->is_dead() ? "dead" : retreat ? "retreat" :
                                     body->in_sleep_state() || body->duty_incapacitated() ? "incapacitated" :
                                     body->current_target() ? "combat" :
                                     body->get_ai_danger() > 0 || body->faction_alarm_requires_response() ? "danger" :
                                     !s.active ? "stored" : waiting ? "waiting" : "active";
                s.state = std::string( status ) + "/" + ( lease.present ? lease.owner : "-" );
                line << " ms=" << *s.ms << " body=" << s.state
                     << " mission=" << static_cast<int>( body->mission ) << " goal=" << body->goal
                     << " path=" << body->omt_path.size();
                if( !body->omt_path.empty() ) {
                    line << " next=" << body->omt_path.back();
                }
            } else if( corpse && id == victim ) {
                s.state = "casualty";
                line << " corpse_ms=" << *corpse;
            } else {
                s.state = "absent";
                line << " ms=absent";
            }
            if( camp ) {
                const auto &out = camp->active_outing;
                const auto *record = camp->find_member( id );
                const auto phase = out.is_active() ? to_string( out.phase ) : "closed";
                const auto owner = out.is_active() ? to_string( out.owner ) : "camp";
                const auto roster = record ? to_string( record->state ) : "absent";
                s.state.append( "/" ).append( owner ).append( "/" ).append( phase ).append( "/" ).append( roster );
                line << " owner=" << owner << "/" << out.handoff_epoch << " phase=" << phase
                     << " roster=" << roster << " progress=" << out.waypoint_index << "/"
                     << out.actor_route_waypoint << " advanced=" << out.last_advanced_minutes;
            } else {
                line << " owner=site_missing";
            }
            if( s.active && !motor[id].empty() ) {
                line << " motor=" << motor[id];
            }
            s.line = line.str();
        }
        return result;
    };
    samples now = read();
    samples before = now;
    const auto log = [&]( const std::string &reason ) {
        for( const auto id : ids ) {
            std::cout << "\nBUBBLE_STEP " << number << " " << reason << " id=" << id.get_value()
                      << " job=" << job << "/" << generation << " target=" << home
                      << " " << before.at( id ).line << " -> " << now.at( id ).line << std::endl;
        }
    };
    const auto check = [&]( bool passed, const char *reason ) {
        if( !passed ) {
            log( reason );
            INFO( reason );
            REQUIRE( passed );
        }
    };
    const auto deaths = [&]() {
        int count = 0;
        for( const auto &entry : get_stats().get_events( event_type::character_dies ).counts() ) {
            const auto found = entry.first.find( "character" );
            if( found != entry.first.end() && found->second.get<character_id>() == victim &&
                death_turn && entry.second.last == *death_turn ) {
                count += entry.second.count;
            }
        }
        return count;
    };

    // Audit both registries independently. A staged admission is an actual
    // loaded body with its own lease while the party is still abstract.
    const auto observe = [&]( const char *event ) {
        before = now;
        now = read();
        if( event || std::any_of( ids.begin(), ids.end(), [&]( character_id id ) {
            return before.at( id ).state != now.at( id ).state;
        } ) ) {
            log( event ? event : "transition" );
        }
        check( get_avatar().pos_abs() == ( walked ? start + point::south : start ), "player drift" );
        check( get_map().get_abs_sub() == ( walked ? origin + point_rel_sm( 0, 1 ) : origin ),
               "unexpected bubble shift" );
        const auto *camp = overmap_buffer.global_state.bandit_live_world.find_site( site_id );
        check( camp && camp->anchor == home && camp->roster().valid, "camp lost or roster invalid" );
        const auto &out = camp->active_outing;
        if( out.is_active() ) {
            check( out.activity_id == activity && out.generation == generation && out.job_type == job &&
                   out.member_ids == ids && out.casualty_ids == dead, "outing changed" );
            check( scout_phase_requires_homeward_only( out.phase ) &&
                   !out.local_projection_reconciliation_rejected && current_external_simulation_cursor( *camp ),
                   "lost homeward owner" );
        }
        const auto &stored = overmap_buffer.get_overmap_npcs();
        std::set<tripoint_abs_ms> occupied;
        for( const auto id : ids ) {
            CAPTURE( id.get_value() );
            const auto body = overmap_buffer.find_npc( id );
            const auto *member = camp->find_member( id );
            check( member != nullptr, "missing member" );
            const int copies = std::count_if( stored.begin(), stored.end(), [&]( const auto &entry ) {
                return entry && entry->getID() == id;
            } );
            int loaded = 0;
            for( const npc &actor : g->all_npcs() ) {
                if( actor.getID() == id ) {
                    ++loaded;
                    check( body && actor.is_active() && actor.pos_abs() == body->pos_abs() &&
                           get_map().inbounds( actor.pos_abs() ) &&
                           ( &actor == body.get() ||
                             r067_handover_actor_key( actor ) == r067_handover_actor_key( *body ) ),
                           "active and stored bodies disagree" );
                }
            }
            if( corpse && id == victim ) {
                check( !body && copies == 0 && loaded == 0 && member->state == member_state::dead &&
                       deaths() == 1, "casualty lost or resurrected" );
                const bool returned = std::any_of( out.member_return_receipts.begin(),
                out.member_return_receipts.end(), [&]( const auto &receipt ) {
                    return receipt.member_id == id;
                } );
                check( !returned && ( !out.is_active() || out.member_is_resolved( id ) ), "dead carrier" );
                continue;
            }
            check( body && body->getID() == id && copies == 1 && !body->is_dead(), "lost or duplicate scout" );
            check( occupied.insert( body->pos_abs() ).second && !blocked.count( body->pos_abs() ),
                   "overlap or impassable square" );
            const bool returned = !out.is_active() || out.member_is_resolved( id );
            const bool local = !returned && out.owner == simulation_owner::local;
            const bool staged = !returned && std::any_of( out.structural_admission.staged.begin(),
                                out.structural_admission.staged.end(), [&]( const auto &entry ) {
                return entry.npc_id == id;
            } );
            const auto &lease = body->get_bandit_live_world_projection_lease();
            check( loaded == ( local || staged ? 1 : 0 ) && body->is_active() == ( loaded == 1 ),
                   "wrong active owner" );
            check( lease.present == ( local || staged ), "wrong lease presence" );
            if( lease.present ) {
                check( lease.site_id == site_id && lease.activity_id == activity &&
                       lease.generation == generation && lease.handoff_epoch == out.handoff_epoch,
                       "foreign lease" );
                check( local ? lease.owner == "local" && lease.last_advanced_minutes == out.last_advanced_minutes :
                       lease.owner == "admission" && structural_admission_lease_matches( *camp, id,
                               activity, generation, lease.handoff_epoch, lease.last_advanced_minutes ),
                       "stale lease" );
            }
            if( returned ) {
                check( member->state == member_state::at_home && body->pos_abs_omt() == home,
                       "settled away from home" );
            } else {
                check( body->has_active_operation_duty() && ( member->state == member_state::outbound ||
                        member->state == member_state::local_contact ), "lost duty" );
                if( body->is_travelling() && body->has_omt_destination() ) {
                    check( body->goal == home, "diverted homeward order" );
                }
            }
        }
    };
    observe( "setup" );
    const auto initial = now;
    const int initial_epoch = scene.site().active_outing.handoff_epoch;
    check( scene.site().active_outing.owner == simulation_owner::local &&
           scene.site().active_outing.is_active(), "expected local pair" );
    const auto straight = live_bandit_homeward_boundary_steps_for_test();
    for( const auto id : ids ) {
        check( straight.count( id ) == 1 && now.at( id ).active, "no original exit" );
        const auto &slot = straight.at( id ).first;
        check( get_map().get_bub( slot ).y() == get_map().getmapsize() * SEEY - 1 &&
               g->is_empty( get_map().get_bub( slot ) ), "expected open south departure" );
        if( !injury ) {
            blocked.insert( slot );
            get_map().ter_set( get_map().get_bub( slot ), ter_id( "t_rock" ) );
        }
    }
    if( !injury ) {
        get_map().invalidate_map_cache( 0 );
        get_map().build_map_cache( 0, true );
        const auto alternate = live_bandit_homeward_boundary_steps_for_test();
        for( const auto id : ids ) {
            check( alternate.count( id ) && !blocked.count( alternate.at( id ).first ),
                   "no detour around blocked slots" );
            motor[id] = "blocked@" + straight.at( id ).first.to_string() + "/alternate@" +
                        alternate.at( id ).first.to_string();
        }
        observe( "blocked" );
    }

    // From here on only ordinary native turns, damage and cleanup, one
    // optional avatar action and the registered save pipeline change play.
    std::map<character_id, int> receipts;
    std::map<character_id, tripoint_abs_ms> last_exit;
    std::set<character_id> readmitted;
    int native_turns = 0;
    int coarse_ticks = 0;
    const auto service = [&]() {
        bandit_live_world_probe::session trace(
            bandit_live_world_probe::collection_mode::transition_events );
        ++native_turns;
        if( get_avatar().get_moves() > 0 ) {
            get_avatar().set_moves( 0 );
        }
        REQUIRE_FALSE( g->do_turn() );
        if( calendar::once_every( time_between_npc_OM_moves ) ) {
            ++coarse_ticks;
        }
        const auto &events = trace.result().transition_events;
        const bandit_live_world_probe::scout_homeward_observation *crossing = nullptr;
        bool new_receipt = false;
        for( const auto &e : events ) {
            if( e.site_id != site_id || e.generation != generation ) {
                continue;
            }
            if( e.transition == "structural_member_physical_return" && e.outcome == "committed" ) {
                for( const auto id : e.actor_ids ) {
                    ++receipts[character_id( static_cast<int>( id ) )];
                }
                new_receipt = true;
            }
            if( !e.scout_homeward ) {
                continue;
            }
            const auto &info = *e.scout_homeward;
            if( info.entrypoint == "selected_boundary" && e.outcome == "committed" ) {
                crossing = &info;
            }
            if( e.transition == "scout_homeward_motor" && !info.members.empty() ) {
                const character_id id( static_cast<int>( info.members.front().npc_id ) );
                motor[id] = info.action;
                if( info.action == "move_pause" || info.action == "none" ||
                    e.reason == "native_survival branch selected" ) {
                    motor[id] += "/" + e.reason;
                }
            }
        }
        observe( crossing ? "crossing" : new_receipt ? "physical_return" : nullptr );
        const auto &out = scene.site().active_outing;
        if( out.is_active() && !crossing && out.owner == simulation_owner::local ) {
            check( out.handoff_epoch == initial_epoch + 2 * exits, "unexpected reentry epoch" );
        }
        for( const auto id : ids ) {
            check( receipts[id] <= 1, "duplicate physical return" );
            if( receipts[id] ) {
                check( now.at( id ).ms && project_to<coords::omt>( *now.at( id ).ms ) == home,
                       "receipt without body at home" );
            }
        }
        if( crossing ) {
            check( crossing->handoff_epoch_before == initial_epoch + 2 * exits &&
                   out.owner == simulation_owner::abstract && out.is_active() &&
                   out.handoff_epoch == crossing->handoff_epoch_before + 1,
                   "exit did not transfer custody" );
            for( const auto id : living ) {
                const auto &prior = before.at( id );
                const auto &after = now.at( id );
                const auto it = std::find_if( crossing->members.begin(), crossing->members.end(),
                [&]( const auto &m ) { return m.npc_id == id.get_value(); } );
                check( it != crossing->members.end() && it->active && it->in_bounds &&
                       it->travelling && it->goal_omt == home.to_string() && it->omt_path_size > 0 &&
                       it->boundary_selected == true && it->position_ms == it->boundary_departure_ms,
                       "departure lacked actual routed body" );
                check( prior.active && prior.ms && prior.ms->to_string() == it->position_ms &&
                       !after.active && after.ms && after.ms->to_string() == it->transfer_position_ms &&
                       !get_map().inbounds( *after.ms ) && after.ms->y() == prior.ms->y() + 1 &&
                       std::abs( after.ms->x() - prior.ms->x() ) <= 1,
                       "exit was not an adjacent south crossing" );
                const auto body = overmap_buffer.find_npc( id );
                check( body->is_travelling() && body->goal == home && !body->omt_path.empty(),
                       "exit discarded travel order" );
                check( !blocked.count( *prior.ms ), "crossed blocked departure" );
                if( exits == 0 ) {
                    check( !walked && rl_dist( *initial.at( id ).ms, *prior.ms ) >= SEEX,
                           "insufficient stationary approach" );
                } else {
                    check( readmitted.count( id ) && *prior.ms != last_exit.at( id ),
                           "no movement after readmission" );
                }
                last_exit[id] = *after.ms;
            }
            ++exits;
        }
        for( const auto id : living ) {
            const auto &s = now.at( id );
            if( walked && exits == 1 && s.active && !before.at( id ).active ) {
                check( s.ms == last_exit.at( id ), "relocated on admission" );
            }
            if( walked && exits == 1 && s.active && out.owner == simulation_owner::local ) {
                readmitted.insert( id );
            }
            if( before.at( id ).active && !s.active ) {
                check( crossing != nullptr, "vanished without committed exit" );
            }
        }
    };
    int held_turns = 0;
    const auto advance = [&]() {
        CAPTURE( native_turns, coarse_ticks, exits );
        check( native_turns < 28800 && coarse_ticks < 96, "homeward deadline" );
        service();
        // Keep the first stationary interval independently reproducible.
        const bool held = std::all_of( living.begin(), living.end(), [&]( character_id id ) {
            return now.at( id ).ms == before.at( id ).ms && now.at( id ).active &&
                   motor[id] == "move_pause/at selected boundary departure";
        } );
        held_turns = held ? held_turns + 1 : 0;
        if( held_turns == 1 || held_turns == 300 || held_turns == 600 ) {
            log( "holding_boundary" );
        }
    };

    const auto check_corpse = [&]() {
        if( corpse ) {
            check( r067_boundary_corpse_custody( *corpse, victim_name, victim ) ==
                   std::make_pair( 1, 1 ), "missing or duplicated marked corpse" );
        }
    };
    if( injury ) {
        const auto near_edge = [&]() {
            const auto &s = now.at( victim );
            return s.active && s.ms && get_map().get_bub( *s.ms ).y() >=
                   get_map().getmapsize() * SEEY - 8;
        };
        while( exits == 0 && !near_edge() ) {
            advance();
        }
        check( exits == 0 && near_edge(), "missed interruption window" );
        for( const auto id : ids ) {
            check( now.at( id ).active && rl_dist( *initial.at( id ).ms, *now.at( id ).ms ) >= SEEX,
                   "injury before earned approach" );
        }
        log( "injury" );
        {
            npc &actor = scene.actor( victim.get_value() );
            corpse = actor.pos_abs();
            death_turn = calendar::turn;
            check( deaths() == 0, "preexisting death" );
            actor.apply_damage( nullptr, bodypart_id( "torso" ), actor.get_hp_max() * 2 );
            check( actor.is_dead(), "injury did not kill scout" );
        }
        g->cleanup_dead();
        living.pop_back();
        dead.push_back( victim );
        observe( "cleanup" );
        check_corpse();
    }

    const auto reload = [&]( bool crossed ) {
        const auto world = world_generator->active_world->world_name;
        const auto turn = calendar::turn;
        std::map<character_id, decltype( r067_handover_actor_key( std::declval<npc>() ) )> saved;
        for( const auto id : living ) {
            saved.emplace( id, r067_handover_actor_key( *overmap_buffer.find_npc( id ) ) );
        }
        log( crossed ? "saving_exit" : "saving_approach" );
        check( g->save(), "save failed" );
        const auto published = r067_return_record_bytes( scene.site().active_outing );
        r067_handover_reload( world );
        ++reloads;
        observe( crossed ? "reloaded_exit" : "reloaded_approach" );
        check( turn == calendar::turn &&
               published == r067_return_record_bytes( scene.site().active_outing ),
               "outing or clock changed on load" );
        for( const auto id : living ) {
            const auto body = overmap_buffer.find_npc( id );
            check( body && saved.at( id ) == r067_handover_actor_key( *body ) &&
                   ( !crossed || body->pos_abs() == last_exit.at( id ) ), "loaded actor changed" );
        }
        check_corpse();
    };
    if( persistence ) {
        reload( false );
    }
    while( exits == 0 && scene.site().active_outing.is_active() ) {
        advance();
    }
    check( exits == 1 && last_exit.size() == living.size(), "incomplete first transfer" );
    for( const auto &p : blocked ) {
        check( !get_map().passable( get_map().get_bub( p ) ), "obstruction disappeared" );
    }
    if( persistence ) {
        reload( true );
    }
    if( walking ) {
        const auto next = start + point::south;
        check( g->walk_move( get_map().get_bub( next ) ), "observer walk failed" );
        walked = true;
        observe( "walk_south" );
        for( const auto id : living ) {
            check( get_map().inbounds( last_exit.at( id ) ) && now.at( id ).ms == last_exit.at( id ),
                   "walk did not cover unchanged exit" );
        }
    }
    while( scene.site().active_outing.is_active() ) {
        advance();
    }
    log( "settled" );
    check( reloads == ( persistence ? 2 : 0 ) && walked == walking, "missed variant" );
    check( exits == ( walking ? 2 : 1 ) && ( !walking || readmitted.size() == living.size() ),
           "wrong number of actual crossings" );
    const auto &camp = scene.site();
    const auto &report = camp.current_scout_report;
    check( report.is_present() && !report.provisional && report.source_activity_id == activity &&
           report.source_generation == generation && camp.applied_report_generation == generation &&
           report.carrier_ids == living && report.casualty_ids == dead, "incorrect delivery" );
    for( const auto id : living ) {
        const auto body = overmap_buffer.find_npc( id );
        check( receipts[id] == 1 && body->pos_abs() != last_exit.at( id ) &&
               body->pos_abs_omt() == home && !body->has_active_operation_duty(),
               "scout failed to finish at home" );
    }
    if( injury ) {
        check( receipts[victim] == 0, "invalid casualty settlement" );
        check_corpse();
    }
    std::cout << "\nBUBBLE_OK " << number << std::endl;
}
