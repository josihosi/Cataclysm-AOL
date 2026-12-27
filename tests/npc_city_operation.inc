// City operations use the existing camp, map, monster, corpse and return owners.
// The fixture supplies intelligence and resources. It never writes an outing.
namespace
{
namespace live = bandit_live_world;
namespace probe = bandit_live_world_probe;

struct city_stock {
    int local = 0;
    int retained = 0;
    int light = 0;
    int pending = 0;
    int group_bodies = 0;
    int population_budget = 0;
    int revivable = 0;
    int pulped = 0;
    int sector_count = 0;
    int other_corpses = 0;
    std::set<std::string> identities;
    std::map<int64_t, std::pair<int, bool>> corpses;

    int threats() const {
        return local + retained + light + group_bodies + pending;
    }

    void note_body( const monster &body, bool loaded ) {
        const auto token = body.get_value( "fixture_identity" ).str();
        if( !token.empty() ) {
            REQUIRE( identities.insert( token ).second );
        }
        const auto &specialist = body.population_identity();
        if( !specialist.empty() ) {
            const auto *owner = overmap_buffer.global_state.migo_populations.find( specialist.site_id );
            REQUIRE( owner );
            REQUIRE( owner->owns( specialist, loaded ? migo_population::representation::local :
                                  migo_population::representation::abstract ) );
        }
    }

    void print( const char *boundary ) const {
        std::cout << "\nNPC_STOCK " << boundary << " local=" << local << " retained=" << retained
                  << " light=" << light << " pending=" << pending << " group=" << group_bodies
                  << " population_budget=" << population_budget << " corpses=" << corpses.size()
                  << " other_corpses=" << other_corpses << " revivable=" << revivable << " pulped=" << pulped <<
           " sectors=" << sector_count
                  << std::endl;
    }
};

city_stock survey( const tripoint_abs_omt &target )
{
    city_stock stock;
    for( const monster &body : g->all_monsters() ) {
        if( body.pos_abs_omt() == target && !body.is_dead() && !body.is_hallucination() ) {
            ++stock.local;
            stock.note_body( body, true );
        }
    }
    const auto region = overmap_buffer.get_existing_om_global( target );
    REQUIRE( region.om );
    for( const auto *bucket : region.om->hordes.entity_group_at( region.local ) ) {
        for( const auto &entry : *bucket ) {
            if( project_to<coords::omt>( entry.first ) != target ) {
                continue;
            }
            if( entry.second.monster_data ) {
                ++stock.retained;
                stock.note_body( *entry.second.monster_data, false );
            } else {
                ++stock.light;
            }
        }
    }
    for( const auto *group : overmap_buffer.monsters_at( target ) ) {
        stock.group_bodies += group->monsters.size();
        // One population unit can generate a pack. Never add it to body counts.
        stock.population_budget += group->population;
        for( const auto &body : group->monsters ) {
            stock.note_body( body, false );
        }
    }
    for( const auto &offset : {
             point::zero, point::south, point::east, point::south_east
         } ) {
        const auto sm = project_to<coords::sm>( target ) + offset;
        const submap *part = MAPBUFFER.lookup_submap_existing( sm );
        REQUIRE( part );
        ++stock.sector_count;
        for( const auto &spawn : part->spawns ) {
            stock.pending += spawn.count;
        }
        for( int x = 0; x < SEEX; ++x ) {
            for( int y = 0; y < SEEY; ++y ) {
                for( const item &it : part->get_items( point_sm_ms( x, y ) ) ) {
                    if( !it.is_corpse() ) {
                        continue;
                    }
                    if( !it.get_mtype() || !it.get_mtype()->in_species( species_id( "ZOMBIE" ) ) ) {
                        ++stock.other_corpses;
                        continue;
                    }
                    const bool pulped = it.has_flag( flag_PULPED );
                    stock.revivable += it.can_revive();
                    stock.pulped += pulped;
                    REQUIRE( stock.corpses.emplace( it.uid().get_value(),
                                                    std::make_pair( it.damage(), pulped ) ).second );
                }
            }
        }
    }
    return stock;
}

struct city_block {
    tripoint_abs_omt target;
    tripoint_abs_omt home;
    tripoint_bub_ms center;
    std::string name;
    int64_t corpse_uid;
    character_id gunner;

    explicit city_block( int count, bool specialist, bool empty_street = false ) {
        map &here = get_map();
        // A city label alone does not populate the production city footprint.
        // Select an existing tile, then construct the controlled block there.
        const auto origin = project_to<coords::omt>( here.get_abs( junction ) );
        const auto region = overmap_buffer.get_existing_om_global( origin );
        REQUIRE( region.om );
        const auto town = std::find_if( region.om->cities.begin(), region.om->cities.end(),
        [&]( const city & c ) {
            return region.om->is_in_city( tripoint_om_omt( c.pos, 0 ) );
        } );
        REQUIRE( town != region.om->cities.end() );
        name = town->name;
        target = project_combine( region.om->pos(), tripoint_om_omt( town->pos, 0 ) );
        home = target + point( -2, 0 );
        REQUIRE( g->place_player_overmap( target + point::west, false ) );
        clear_map_without_vision();
        get_avatar().setpos( here, junction + point( 0, 4 ) );
        overmap_buffer.ter_set( target, oter_id( "road_nesw" ) );
        overmap_buffer.ter_set( target + point::west, oter_id( "road_ew" ) );
        overmap_buffer.ter_set( home, oter_id( "field" ) );
        REQUIRE( overmap_buffer.is_in_city( target ) );
        center = here.get_bub( project_to<coords::ms>( target ) + point( 12, 12 ) );
        REQUIRE( here.inbounds( center + point( 11, 11 ) ) );
        if( empty_street ) {
            return;
        }
        // West facade with two entrances, opaque and windowed sections and
        // a covered firing position on each approach. The center pane blocks shots.
        for( int y = -8; y <= 8; ++y ) {
            if( std::abs( y ) != 3 ) {
                here.ter_set( center + point( 1, y ), y == 0 ? ter_str_id( "t_reinforced_glass" ) :
                              std::abs( y ) == 6 ? ter_str_id( "t_window" ) : wall );
            }
        }
        for( int x = 1; x <= 9; ++x ) {
            here.ter_set( center + point( x, -8 ), wall );
            here.ter_set( center + point( x, 8 ), wall );
        }
        for( int y = -7; y <= 7; ++y ) {
            if( y != 0 ) {
                here.ter_set( center + point( 9, y ), wall );
            }
        }
        for( const int y : {
                 -3, 3
             } ) {
            here.furn_set( center + point( -5, y ), bags );
        }
        for( int i = 0; i < count; ++i ) {
            const auto p = center + point( -2 + i / 6 * 5, ( i % 6 ) * 2 - 5 );
            monster &body = spawn_test_monster( i ? "mon_zombie" : "mon_zombie_brute", p );
            body.set_value( "fixture_identity", std::string( "city-" ) + std::to_string( i ) );
        }
        if( specialist ) {
            monster &body = spawn_test_monster( "mon_mi_go", center + point( 6, 0 ) );
            migo_population::site_record site;
            site.id = "city-alien";
            site.anchor = target;
            migo_population::member_record member;
            member.token = { site.id, "resident", 1, target };
            member.type = body.type->id;
            member.home = body.pos_abs();
            member.hp = body.get_hp();
            member.owner = migo_population::representation::local;
            REQUIRE( site.commit_seed( { member }, std::nullopt, "", 0, true, false ) );
            overmap_buffer.global_state.migo_populations.sites.push_back( site );
            body.population_identity() = member.token;
        }
        const auto pile = center + point( -8, 0 );
        corpse_uid = here.add_item_or_charges( pile, item::make_corpse( zombie ) ).uid().get_value();
        here.process_items();
        REQUIRE( corpse_at( pile, corpse_uid ).can_revive() );
        // A follower on a real Guard order opposes the attacking raiders.
        npc &defender = resident( center + point( 4, -3 ), faction_id( "your_followers" ), true );
        talk_function::follow( defender );
        talk_function::assign_guard( defender );
        REQUIRE( defender.is_guarding() );
        gunner = defender.getID();
        lab_refresh();
    }
};

// The distant observer's generated map can contain traffic. Shelter the
// stationary witness away from the camp and objective before the first tick.
void park_observer( const tripoint_abs_omt &target )
{
    REQUIRE( g->place_player_overmap( target + point( 0, 9 ) ) );
    map &here = get_map();
    avatar &observer = get_avatar();
    REQUIRE( here.inbounds( observer.pos_abs() ) );
    if( observer.in_vehicle ) {
        here.unboard_vehicle( observer.pos_bub() );
    }
    for( const auto &center : closest_points_first( junction, 8 ) ) {
        const auto cells = here.points_in_radius( center, 1 );
        if( std::any_of( cells.begin(), cells.end(), [&]( const tripoint_bub_ms & p ) {
        return get_creature_tracker().creature_at( p ) || here.veh_at( p );
        } ) ) {
            continue;
        }
        for( const auto &p : cells ) {
            here.furn_set( p, furn_str_id::NULL_ID() );
            here.ter_set( p, p == center ? ter_str_id( "t_floor" ) : wall );
            here.clear_fields( p );
            here.remove_trap( p );
        }
        observer.setpos( here, center );
        lab_refresh();
        return;
    }
    FAIL( "No unoccupied observation point" );
}

// Track three real moving payloads, including their first position outside
// the far boundary. Disappearance from this OMT alone never proves departure.
struct passing_horde {
    tripoint_abs_omt target;
    std::set<std::string> arrived;
    std::set<std::string> departed;

    explicit passing_horde( const tripoint_abs_omt &where ) : target( where ) {
        const auto start = project_to<coords::ms>( target ) + point( -3, 1 );
        for( int i = 0; i < 3; ++i ) {
            const auto from = start + point( 0, i );
            // The straight northern street clears the building and both doors.
            for( int x = 1; x <= 30; ++x ) {
                REQUIRE( overmap_buffer.passable( from + point( x, 0 ) ) );
            }
            auto &owner = overmap_buffer.get( project_to<coords::om>( from ).xy() ).hordes;
            monster body( zombie );
            body.set_value( "fixture_identity", std::string( "wave-" ) + std::to_string( i ) );
            const auto entry = owner.spawn_entity( from, body );
            REQUIRE( entry );
            horde_entity &mover = ( *entry )->second;
            mover.destination = from + point( 30, 0 );
            mover.tracking_intensity = 300;
            mover.last_processed = calendar::turn;
            owner.refresh_entity_bucket( from, &mover );
        }
    }

    void observe() {
        std::set<std::string> present;
        for( const auto &where : {
                 target + point::west, target, target + point::east
             } ) {
            const auto region = overmap_buffer.get_existing_om_global( where );
            REQUIRE( region.om );
            for( const auto *bucket : region.om->hordes.entity_group_at( region.local ) ) {
                for( const auto &entry : *bucket ) {
                    if( !entry.second.monster_data ) {
                        continue;
                    }
                    const auto id = entry.second.monster_data->get_value( "fixture_identity" ).str();
                    if( id.rfind( "wave-", 0 ) != 0 ) {
                        continue;
                    }
                    REQUIRE( present.insert( id ).second );
                    REQUIRE( project_to<coords::omt>( entry.first ) == where );
                    if( where == target ) {
                        arrived.insert( id );
                    } else if( where == target + point::east ) {
                        REQUIRE( arrived.count( id ) );
                        departed.insert( id );
                    }
                }
            }
        }
        REQUIRE( present.size() == 3 );
    }
};

// Directed admission control from migo_population_native_test. Exercise a
// refusal before the timed interval, then retry after a genuine opening.
struct failed_admission {
    tripoint_abs_ms at;
    explicit failed_admission( const city_block &block ) {
        map &here = get_map();
        const auto tile = block.center + point( -2, -5 );
        at = here.get_abs( tile );
        const auto occupant = get_creature_tracker().find( at );
        REQUIRE( occupant );
        for( const auto &p : here.points_in_radius( tile, 1 ) ) {
            if( p != tile ) {
                REQUIRE( g->is_empty( p ) );
                here.ter_set( p, wall );
            }
        }
        monster body( mtype_id( "mon_zombie_fat" ) );
        body.set_hp( 67 );
        body.on_unload(); // same-turn transfer, no historical catch-up healing
        body.set_value( "fixture_identity", "refused" );
        auto &owner = overmap_buffer.get( project_to<coords::om>( at ).xy() );
        REQUIRE( owner.hordes.spawn_entity( at, body, true ) );
        overmap_buffer.spawn_monster( project_to<coords::sm>( at ), false );
        REQUIRE( get_creature_tracker().find( at ) == occupant );
        const auto bucket = owner.entities_at( project_remain<coords::om>( at ).remainder_tripoint );
        REQUIRE( bucket.size() == 1 );
        REQUIRE( bucket.front()->monster_data );
        REQUIRE( bucket.front()->monster_data->get_hp() == 67 );
        REQUIRE( bucket.front()->monster_data->get_value( "fixture_identity" ).str() == "refused" );
    }

    void retry() const {
        auto &here = get_map();
        const auto free = at + point::east;
        here.ter_set( here.get_bub( free ), ter_str_id( "t_floor" ) );
        overmap_buffer.spawn_monster( project_to<coords::sm>( at ), false );
        auto &owner = overmap_buffer.get( project_to<coords::om>( at ).xy() );
        REQUIRE( owner.hordes.entities_at( project_remain<coords::om>( at ).remainder_tripoint ).empty() );
        const auto admitted = get_creature_tracker().find( free );
        REQUIRE( admitted );
        REQUIRE( admitted->get_hp() == 67 );
        REQUIRE( admitted->get_value( "fixture_identity" ).str() == "refused" );
        lab_refresh();
    }
};

TEST_CASE( "Native city threat custody before a sweep", "[.][npc_city_stock]" )
{
    const std::string arm = city_arm( "horde" );
    REQUIRE( ( arm == "horde" || arm == "refused" ) );
    city_scene scene;
    city_block block( 4, false );
    if( arm == "refused" ) {
        failed_admission blocked( block );
        const auto waiting = survey( block.target );
        REQUIRE( waiting.retained == 1 );
        REQUIRE( waiting.local == 4 );
        blocked.retry();
        const auto admitted = survey( block.target );
        REQUIRE( admitted.local == 5 );
        REQUIRE( admitted.retained == 0 );
        REQUIRE( waiting.identities == admitted.identities );
        REQUIRE( waiting.corpses == admitted.corpses );
        scene.advance();
        std::cout << "\nNPC_CUSTODY arm=refused turns=" << scene.turns
                  << " hp=67 retained=1->0 local=4->5" << std::endl;
        return;
    }
    get_map().save();
    park_observer( block.target );
    const auto initial = survey( block.target );
    REQUIRE( initial.retained == 4 );
    REQUIRE( initial.local == 0 );
    passing_horde wave( block.target );
    int peak = 0;
    while( scene.turns < 180 && wave.departed.size() < 3 ) {
        scene.advance();
        wave.observe();
        const auto current = survey( block.target );
        peak = std::max( peak, current.threats() );
        REQUIRE( current.threats() == initial.threats() + static_cast<int>( wave.arrived.size() ) -
                 static_cast<int>( wave.departed.size() ) );
        REQUIRE( current.corpses == initial.corpses );
    }
    std::cout << "\nNPC_CUSTODY arm=horde turns=" << scene.turns << " peak=" << peak
              << " entered=" << wave.arrived.size() << " left=" << wave.departed.size() << std::endl;
    CHECK( wave.arrived.size() == 3 );
    CHECK( wave.departed.size() == 3 );
    CHECK( peak > initial.threats() );
    CHECK( survey( block.target ).identities == initial.identities );
}

// Observe motion and ammunition independently of squad declarations. The probe
// has no squad publisher on the baseline. Missing declarations stay unmet.
struct tactics_watch {
    struct sample {
        tripoint_abs_ms at;
        int ammo;
        int decisions;
        int distance;
        std::optional<tripoint_abs_ms> threat;
        bool protected_lane;
    };
    std::map<character_id, sample> previous;
    std::map<character_id, character_id> leaders;
    std::set<character_id> leaders_seen;
    std::map<character_id, std::string> released;
    std::map<character_id, character_id> successors;
    int recovered = 0;
    int handoffs = 0;
    int unstable = 0;
    int expired = 0;
    int interrupted = 0;
    std::set<character_id> coordinated;
    struct withdrawal {
        tripoint_abs_ms goal;
        std::map<character_id, int> distances;
    };
    std::map<character_id, withdrawal> retreating;
    int fired = 0;
    int protected_fire = 0;
    int incoming = 0;
    int aimed_at_party = 0;
    int kited = 0;
    int regrouped = 0;
    int moving = 0;
    int guard_ammo = 0;
    bool saw_brute = false;

    void start( const std::set<character_id> &party, character_id gunner ) {
        previous.clear();
        const npc *enemy = g->find_npc( gunner );
        guard_ammo = enemy ? rounds( *enemy ) : 0;
        map &here = get_map();
        for( const auto id : party ) {
            const npc *actor = g->find_npc( id );
            if( !actor || !actor->is_active() || actor->is_dead() ) {
                continue;
            }
            const auto at = actor->pos_bub();
            const bool covered = enemy && enemy->is_active() && actor->sees( here, *enemy ) &&
                                 protected_from( *actor, enemy->pos_bub(), at );
            sample prior{ actor->pos_abs(), rounds( *actor ), actor->decisions_made(), 100,
                          std::nullopt, covered };
            for( const monster &body : g->all_monsters() ) {
                if( body.is_dead() || !actor->sees( here, body ) ||
                    actor->attitude_to( body ) != Creature::Attitude::HOSTILE ) {
                    continue;
                }
                const int d = rl_dist( at, body.pos_bub() );
                if( d < prior.distance ) {
                    prior.distance = d;
                    prior.threat = body.pos_abs();
                }
            }
            previous.emplace( id, prior );
        }
    }

    void finish( character_id gunner, const std::vector<probe::transition_event> &receipts,
                 const live::active_outing_state *job = nullptr, const std::string &key = "",
                 int epoch = -1 ) {
        const npc *enemy = g->find_npc( gunner );
        if( enemy && enemy->is_active() && enemy->get_wielded_item() &&
            enemy->get_wielded_item()->typeId() == pistol ) {
            const int spent = std::max( 0, guard_ammo - rounds( *enemy ) );
            incoming += spent;
            const auto *target = enemy->current_target();
            if( target && target->is_npc() && previous.count( target->as_npc()->getID() ) ) {
                aimed_at_party += spent;
            }
        }
        std::set<character_id> advanced, held;
        for( const auto &entry : previous ) {
            const auto id = entry.first;
            const auto &old = entry.second;
            const npc *actor = g->find_npc( id );
            if( !actor || !actor->is_active() || actor->is_dead() ) {
                continue;
            }
            const auto now = actor->pos_abs();
            const auto gun = actor->get_wielded_item();
            const int spent = gun && gun->typeId() == pistol ? std::max( 0, old.ammo - rounds( *actor ) ) : 0;
            fired += spent;
            if( now == old.at && old.protected_lane && actor->current_target() == enemy && enemy ) {
                protected_fire += spent;
            }
            const Creature *target = actor->current_target();
            saw_brute |= target && target->is_monster() &&
                         target->as_monster()->type->id == mtype_id( "mon_zombie_brute" );
            if( now != old.at ) {
                ++moving;
                if( old.threat ) {
                    const int distance = rl_dist( now, *old.threat );
                    kited += old.distance <= 3 && distance > old.distance && actor->current_target() != nullptr;
                    if( distance < old.distance ) {
                        advanced.insert( id );
                    }
                }
            } else if( spent || ( target && actor->decisions_made() > old.decisions ) ) {
                held.insert( id );
            }
        }
        std::set<character_id> acted;
        for( const auto &e : receipts ) {
            if( e.outcome != "committed" || e.transition.rfind( "squad_", 0 ) != 0 ) {
                continue;
            }
            if( job && ( e.operation_id != job->activity_id || e.generation != job->generation ||
                         e.site_id != key || e.handoff_epoch != epoch ) ) {
                continue;
            }
            if( std::none_of( e.actor_ids.begin(), e.actor_ids.end(), [&]( int64_t n ) {
            return previous.count( character_id( n ) );
            } ) ) {
                continue;
            }
            REQUIRE( e.actor_ids.size() >= 2 );
            const character_id leader( e.actor_ids.front() );
            if( e.transition != "squad_hold_advance" && !job ) {
                std::cout << "\nNPC_TEAM turn=" << e.turn << " action=" << e.transition
                          << " leader=" << leader.get_value() << " size=" << e.actor_ids.size()
                          << " generation=" << e.generation << " goal=" << e.absolute_position
                          << " reason=" << e.reason << std::endl;
            }
            if( e.transition == "squad_leader_released" ) {
                REQUIRE( leaders_seen.count( leader ) );
                released[leader] = e.reason;
                interrupted += retreating.erase( leader );
                continue;
            }
            if( e.transition == "squad_formed" && e.absolute_position.empty() ) {
                released.erase( leader );
                successors.erase( leader );
                // A disbanded squad can form again with the same leader.
                // A new plan without a rally cannot inherit its old arrival.
                interrupted += retreating.erase( leader );
            }
            if( e.transition == "squad_rally_expired" ) {
                REQUIRE( retreating.count( leader ) );
                CHECK( retreating.at( leader ).goal.to_string() == e.absolute_position );
                retreating.erase( leader );
                ++expired;
                continue;
            }
            const npc *lead = g->find_npc( leader );
            REQUIRE( lead );
            std::set<character_id> members;
            std::set<character_id> replaced;
            for( const auto n : e.actor_ids ) {
                const character_id id( n );
                REQUIRE( members.insert( id ).second );
                REQUIRE( previous.count( id ) );
                const npc *member = g->find_npc( id );
                REQUIRE( member );
                REQUIRE( member->is_active() );
                REQUIRE_FALSE( member->is_guarding() );
                REQUIRE_FALSE( member->duty_incapacitated() );
                REQUIRE( lead->is_ally( *member ) );
                REQUIRE( member->is_ally( *lead ) );
                REQUIRE( lead->attitude_to( *member ) != Creature::Attitude::HOSTILE );
                REQUIRE( member->attitude_to( *lead ) != Creature::Attitude::HOSTILE );
                if( e.transition == "squad_formed" ) {
                    const auto old = leaders.find( id );
                    if( old != leaders.end() && old->second != leader ) {
                        // Only the released leader himself can return under
                        // the successor we already witnessed. A different
                        // successor or another lost member needs a new cause.
                        if( id == old->second && successors.count( id ) &&
                            successors.at( id ) == leader && !released.count( leader ) ) {
                            REQUIRE( leaders.at( leader ) == leader );
                            ++recovered;
                            std::cout << "\nNPC_RECOVERED turn=" << e.turn << " member=" << n
                                      << " leader=" << leader.get_value() << std::endl;
                        } else {
                            replaced.insert( old->second );
                        }
                    }
                    leaders[id] = leader;
                    leaders_seen.insert( leader );
                } else if( e.transition == "squad_hold_advance" || e.transition == "squad_withdraw" ||
                           e.transition == "squad_rejoined" ) {
                    REQUIRE( leaders.count( id ) );
                    REQUIRE( leaders.at( id ) == leader );
                    CHECK( acted.insert( id ).second );
                }
            }
            for( const character_id prior : replaced ) {
                const auto release = released.find( prior );
                const std::string reason = release == released.end() ? "unexplained" : release->second;
                const bool valid = reason == "incapacitated" || reason == "panic" || reason == "death";
                if( valid ) {
                    successors[prior] = leader;
                }
                std::cout << "\nNPC_HANDOFF turn=" << e.turn << " from=" << prior.get_value()
                          << " to=" << leader.get_value() << " reason=" << reason << std::endl;
                handoffs += valid;
                unstable += !valid;
                CHECK( valid );
                released.erase( prior );
            }
            if( e.transition == "squad_hold_advance" ) {
                bool holding = false;
                bool advancing = false;
                for( const auto id : members ) {
                    holding |= held.count( id );
                    advancing |= advanced.count( id );
                }
                if( holding && advancing ) {
                    coordinated.insert( leader );
                }
            } else if( e.transition == "squad_withdraw" ) {
                REQUIRE_FALSE( e.absolute_position.empty() );
                const auto goal = tripoint_abs_ms::from_string( e.absolute_position );
                REQUIRE( goal.to_string() == e.absolute_position );
                REQUIRE( get_map().inbounds( goal ) );
                REQUIRE( get_map().passable( get_map().get_bub( goal ) ) );
                withdrawal plan{ goal, {} };
                for( const auto id : members ) {
                    plan.distances[id] = rl_dist( previous.at( id ).at, goal );
                }
                REQUIRE( retreating.emplace( leader, plan ).second );
            } else if( e.transition == "squad_rejoined" ) {
                REQUIRE( retreating.count( leader ) );
                const auto &plan = retreating.at( leader );
                int closed = 0;
                for( const auto id : members ) {
                    REQUIRE( plan.distances.count( id ) );
                    const int d = rl_dist( plan.goal, g->find_npc( id )->pos_abs() );
                    CHECK( d <= 4 );
                    closed += d < plan.distances.at( id );
                }
                CHECK( closed >= 2 );
                retreating.erase( leader );
                ++regrouped;
            }
        }
    }
};

// This control runs even on revisions without a city job. An unassigned group
// has no authority to count as a dispatched expedition.
TEST_CASE( "npc-squad-circle-rally-v1", "[.][npc_city_local]" )
{
    const std::string arm = city_arm( "free" );
    const bool extended = arm == "hold-long";
    REQUIRE( ( arm == "free" || arm == "hold" || extended || arm == "blocked" ||
               arm == "solo" || arm == "post" ) );
    city_scene scene;
    city_block block( 4, false );
    const auto at = block.center;
    const bool ordered = arm == "hold" || extended || arm == "post";
    const auto group = ordered ? faction_id( "your_followers" ) : bandits;
    city_events events;
    get_event_bus().subscribe( &events );
    const auto add = [&]( point offset, bool gun ) {
        REQUIRE( g->is_empty( at + offset ) );
        npc &actor = resident( at + offset, group, gun );
        if( group == bandits ) {
            actor.set_attitude( NPCATT_KILL );
        }
        REQUIRE_FALSE( actor.is_guarding() );
        REQUIRE_FALSE( actor.has_companion_mission() );
        REQUIRE_FALSE( live::active_operation_duty_site_for(
                           overmap_buffer.global_state.bandit_live_world, actor.getID() ) );
        for( const auto id : events.participants ) {
            const npc *peer = g->find_npc( id );
            REQUIRE( peer );
            REQUIRE( peer->is_ally( actor ) );
            REQUIRE( actor.is_ally( *peer ) );
        }
        REQUIRE( events.participants.insert( actor.getID() ).second );
        lab_refresh();
    };
    add( point( -8, -3 ), true );
    if( arm != "solo" ) {
        add( point( -8, 3 ), false );
    }
    const auto intended = events.participants;
    npc *guard = g->find_npc( block.gunner );
    REQUIRE( guard );
    const auto post = guard->pos_abs();
    if( !ordered ) {
        guard->rules.clear_flag( ally_rule::use_silent );
        guard->rules.engagement = combat_engagement::ALL;
        REQUIRE( guard->attitude_to( *g->find_npc( *intended.begin() ) ) == Creature::Attitude::HOSTILE );
    }
    if( ordered ) {
        REQUIRE( guard->is_ally( *g->find_npc( *intended.begin() ) ) );
        guard->rules.engagement = combat_engagement::NO_MOVE;
        guard->rules.set_flag( ally_rule::hold_the_line );
        guard->rules.set_flag( ally_rule::forbid_engage );
    }
    const auto before = survey( block.target );
    tactics_watch watch;
    int broken_order = 0;
    int off_post = 0;
    int changed_order = 0;
    int guard_observed = 0;
    int guard_death = 0;
    int departures = 0;
    int returns = 0;
    int unsupported_departures = 0;
    int introduced = 0;
    int pair_formed = 0;
    int surviving = 0;
    int peak_danger = 0;
    const int limit = arm == "post" ? 11 : extended ? 90 : 45;
    for( int i = 1; i <= limit; ++i ) {
        if( i == 5 && arm != "solo" ) {
            pair_formed = watch.leaders.size();
            add( point( -10, -1 ), true );
        }
        if( i == 8 && arm == "blocked" ) {
            const auto entrance = at + point( 1, -3 );
            REQUIRE( g->is_empty( entrance ) );
            get_map().ter_set( entrance, wall );
            REQUIRE( get_map().impassable( entrance ) );
            lab_refresh();
        }
        if( i == 12 && arm != "solo" ) {
            // Escalate actual pressure. The fixture never assigns roles or a retreat.
            for( int y = -4; y <= 4; ++y ) {
                const auto p = at + point( 0, y );
                if( g->is_empty( p ) ) {
                    spawn_test_monster( "mon_zombie_brute", p );
                    ++introduced;
                }
            }
            REQUIRE( introduced >= 5 );
            lab_refresh();
        }
        watch.start( events.participants, block.gunner );
        if( watch.previous.empty() ) {
            break;
        }
        const bool at_post = ordered && guard && guard->pos_abs() == post;
        bool pressed = false;
        if( at_post ) {
            for( const monster &body : g->all_monsters() ) {
                pressed |= !body.is_dead() && rl_dist( body.pos_abs(), post ) <= 3 &&
                           guard->sees( get_map(), body ) &&
                           body.attitude_to( *guard ) == Creature::Attitude::HOSTILE;
            }
        }
        probe::session trace( probe::collection_mode::transition_events );
        scene.advance();
        REQUIRE( trace.result().dropped_transition_events == 0 );
        for( const auto &row : trace.result().transition_events ) {
            if( row.transition == "squad_leader_released" && row.reason == "death" ) {
                REQUIRE_FALSE( row.actor_ids.empty() );
                REQUIRE( events.deaths.count( character_id( row.actor_ids.front() ) ) );
            }
        }
        watch.finish( block.gunner, trace.result().transition_events );
        // A leader can die between planning passes. The old destination
        // then has no owner, even if nobody is near enough to form again.
        for( const auto id : events.deaths ) {
            if( watch.retreating.erase( id ) ) {
                ++watch.interrupted;
                std::cout << "\nNPC_RALLY_LOST turn=" << i << " leader=" << id.get_value()
                          << " cause=death" << std::endl;
            }
        }
        guard = g->find_npc( block.gunner );
        if( ordered && !guard_death && events.deaths.count( block.gunner ) ) {
            guard_death = i;
        }
        if( ordered && guard && !guard->is_dead() ) {
            // Count displacement independently of the player's durable order.
            const bool away = guard->pos_abs() != post;
            if( at_post && away ) {
                ++departures;
                unsupported_departures += !pressed && guard->mem_combat.panic == 0 &&
                                          !guard->has_effect( efftype_id( "npc_run_away" ) );
            }
            returns += !at_post && !away;
            ++guard_observed;
            off_post += away;
            // Keep the 45-turn control intact. Only observe positions here.
            // Another sight or attitude query can change the ensuing fight.
            if( extended && ( at_post == away || i == 45 || i == limit ) ) {
                int nearest = 999;
                int at_home = 999;
                for( const monster &body : g->all_monsters() ) {
                    if( !body.is_dead() ) {
                        nearest = std::min( nearest, rl_dist( body.pos_abs(), guard->pos_abs() ) );
                        at_home = std::min( at_home, rl_dist( body.pos_abs(), post ) );
                    }
                }
                std::cout << "\nNPC_GUARD_TRACE turn=" << i << " delta=" << guard->pos_abs() - post
                          << " monster=" << nearest << " near_post=" << at_home
                          << " off_post=" << off_post << " decisions=" << scene.decisions
                          << " moves=" << watch.moving << " attacks=" << events.attacks
                          << " handoffs=" << watch.handoffs << " regrouped=" << watch.regrouped
                          << " returns=" << returns << std::endl;
            }
            changed_order += guard->mission != NPC_MISSION_GUARD_ALLY ||
                             guard->get_guard_post() != post ||
                             guard->rules.engagement != combat_engagement::NO_MOVE ||
                             !guard->rules.has_flag( ally_rule::hold_the_line ) ||
                             !guard->rules.has_flag( ally_rule::forbid_engage );
            broken_order += !guard->is_guarding() || guard->pos_abs() != post ||
                            !guard->rules.has_flag( ally_rule::forbid_engage );
        }
        if( extended && i == 45 ) {
            CHECK( watch.regrouped > 0 );
            CHECK( watch.unstable == 0 );
        }
        peak_danger = std::max( peak_danger, static_cast<int>( survey( block.target ).threats() ) );
    }
    for( const auto id : events.participants ) {
        const auto who = overmap_buffer.find_npc( id );
        surviving += who && !who->is_dead();
    }
    const auto after = survey( block.target );
    std::cout << "\nNPC_SQUAD arm=" << arm << " turns=" << scene.turns << " decisions=" <<
              scene.decisions
              << " people=" << events.participants.size() << " alive=" << surviving << " peak=" << peak_danger
              << " attacks=" << events.attacks << " kills=" << events.kills << " moves=" << watch.moving
              << " fired=" << watch.fired << " protected=" << watch.protected_fire << " guard_rounds=" <<
              watch.incoming << " aimed_at_party=" << watch.aimed_at_party
              << " broken_order=" << broken_order << " guard_observed=" << guard_observed
              << " off_post=" << off_post << " changed_order=" << changed_order
              << " guard_death=" << guard_death << " departures=" << departures << " returns=" << returns
              << " unsupported=" << unsupported_departures << " handoffs=" << watch.handoffs
              << " recovered=" << watch.recovered << " unstable=" << watch.unstable
              << " coordinated=" << watch.coordinated.size()
              << " expired=" << watch.expired << " interrupted=" << watch.interrupted
              << " outstanding=" << watch.retreating.size()
              << " initial=" << before.threats()
              << " added=" << introduced << " remaining=" << after.threats()
              << " revivable=" << after.revivable << " members=" << watch.leaders.size()
              << " leaders=" << watch.leaders_seen.size() << " regrouped=" << watch.regrouped << std::endl;
    REQUIRE( scene.decisions > 0 );
    REQUIRE( events.attacks > 0 );
    CHECK( events.friendly_hits == 0 );
    if( ordered ) {
        CHECK( guard_observed == ( guard_death ? guard_death - 1 : scene.turns ) );
        CHECK( unsupported_departures == 0 );
        CHECK( changed_order == 0 );
        CHECK( watch.incoming == 0 );
        CHECK_FALSE( watch.leaders.count( block.gunner ) );
    }
    if( arm == "post" ) {
        REQUIRE( guard );
        CHECK( broken_order == 0 );
        CHECK( guard->decisions_made() > 0 );
        CHECK( watch.incoming == 0 );
        CHECK( watch.moving > 0 );
        return;
    }
    if( arm == "solo" ) {
        CHECK( watch.leaders.empty() );
        CHECK( watch.fired > 0 );
        return;
    }
    if( watch.leaders.empty() ) {
        std::cout << "\nNPC_UNMET squad_formation" << std::endl;
        FAIL( "unmet: no native squad formation observed" );
    }
    CHECK( pair_formed == 2 );
    CHECK( watch.leaders.size() == 3 );
    CHECK( watch.leaders_seen.size() == 1u + watch.handoffs );
    CHECK( watch.unstable == 0 );
    if( !ordered ) {
        CHECK_FALSE( watch.coordinated.empty() );
    }
    CHECK( watch.regrouped > 0 );
    CHECK( surviving > 0 );
}

struct city_camp {
    std::string key;
    std::string lead;
    std::set<character_id> roster;
    int supply = 0;
    int deployable;
    int reserve;

    live::site_record &site() const {
        auto *owner = overmap_buffer.global_state.bandit_live_world.find_site( key );
        REQUIRE( owner );
        return *owner;
    }

    city_camp( const city_block &block, int size, const std::string &arm ) :
        deployable( size ), reserve( arm == "reserve" ? 0 : ( size + 1 ) / 2 ) {
        using namespace bandit_live_world;
        auto &world = overmap_buffer.global_state.bandit_live_world;
        world.clear();
        const auto special = [&]( const tripoint_abs_omt & p ) -> std::optional<std::string> {
            return p == block.home ? std::optional<std::string>( "bandit_camp" ) : std::nullopt;
        };
        const auto base = project_to<coords::ms>( block.home ) + point( 4, 4 );
        for( int i = 0; i < deployable + reserve; ++i ) {
            const auto p = get_map().get_bub( base + point( 2 * ( i % 7 ), 2 * ( i / 7 ) ) );
            REQUIRE( get_map().inbounds( p ) );
            npc &who = resident( p, bandits, i % 3 != 2 );
            // Personal contact hostility does not allocate a mission or a party.
            who.set_attitude( NPCATT_KILL );
            REQUIRE( roster.insert( who.getID() ).second );
            REQUIRE( claim_tracked_spawn( world, "bandit", who.getID(), who.pos_abs(),
                                          "bandit_camp", std::nullopt, special ) );
            if( arm == "unready" ) {
                who.fall_asleep( 2_hours );
                who.add_effect( efftype_id( "narcosis" ), 2_hours );
                REQUIRE( who.duty_incapacitated() );
            }
        }
        REQUIRE( world.sites.size() == 1 );
        key = world.sites.front().site_id;
        auto &camp = site();
        REQUIRE( camp.roster().valid );
        const int required = hostile_response_home_reserve( camp.living_total );
        REQUIRE( ( arm == "reserve" ? reserve < required : reserve >= required ) );
        REQUIRE( camp.count_live_members() == deployable + reserve );
        REQUIRE( camp.roster().unmaterialized_home_total == 0 );
        REQUIRE_FALSE( camp.active_external_outing() );
        supply = ( deployable + reserve ) * 100;
        camp.supply_units = supply;
        const int minute = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
        camp.supply_last_update_minutes = minute;
        camp.supply_accounted_living_total = camp.living_total;
        camp_map_lead report;
        lead = key + "#city-threat";
        report.lead_id = lead;
        report.target_id = block.name;
        report.kind = camp_lead_kind::threat_memory;
        report.origin = camp_lead_origin::observer;
        report.status = camp_lead_status::scout_confirmed;
        report.omt = block.target;
        report.source_key = "observed-zombies";
        report.source_summary = "Armed opposition and revivable undead on the west approach";
        report.first_seen_minutes = report.last_seen_minutes = minute;
        report.threat_confirmed = true;
        report.threat = 20;
        report.bounty = 100;
        report.confidence = 100;
        REQUIRE( upsert_camp_map_lead( camp, report ) );
        REQUIRE( camp.intelligence_map.find_lead( lead ) );
        REQUIRE_FALSE( camp.active_external_outing() );
        lab_refresh();
    }
};

// The stored NPC and the tracker reference must be the same object. Missing
// members and casualties are classified only by the durable roster owner.
struct city_roll {
    std::set<character_id> living, local, home, missing, dead;
    std::map<character_id, std::tuple<tripoint_abs_ms, int, int, int, int>> bodies;
    std::map<character_id, std::tuple<std::string, std::string, int, int, int>> leases;
    std::map<character_id, int> decisions;
    std::set<character_id> ready;
    int injured = 0;
    int ammo = 0;

    explicit city_roll( const city_camp &camp ) {
        const auto &site = camp.site();
        REQUIRE( site.roster().valid );
        std::map<character_id, int> stored, loaded;
        overmap_buffer.foreach_npc( [&]( const npc & who ) {
            if( camp.roster.count( who.getID() ) ) {
                ++stored[who.getID()];
            }
        } );
        for( const npc &who : g->all_npcs() ) {
            if( camp.roster.count( who.getID() ) ) {
                ++loaded[who.getID()];
                REQUIRE( overmap_buffer.find_npc( who.getID() ).get() == &who );
                REQUIRE( get_creature_tracker().creature_at<npc>( who.pos_bub() ) == &who );
            }
        }
        REQUIRE( site.members.size() == camp.roster.size() );
        for( const auto id : camp.roster ) {
            const auto *member = site.find_member( id );
            REQUIRE( member );
            const auto body = overmap_buffer.find_npc( id );
            REQUIRE( stored[id] <= 1 );
            if( member->state == live::member_state::dead || member->state == live::member_state::missing ) {
                REQUIRE( loaded[id] == 0 );
                REQUIRE( ( !body || body->is_dead() ) );
                ( member->state == live::member_state::dead ? dead : missing ).insert( id );
                continue;
            }
            REQUIRE( stored[id] == 1 );
            REQUIRE( body );
            REQUIRE_FALSE( body->is_dead() );
            REQUIRE( body->get_fac_id() == bandits );
            REQUIRE( loaded[id] == static_cast<int>( body->is_active() ) );
            living.insert( id );
            if( body->is_active() ) {
                local.insert( id );
            }
            if( member->state == live::member_state::at_home && body->pos_abs_omt() == site.anchor ) {
                home.insert( id );
            }
            const auto &lease = body->get_bandit_live_world_projection_lease();
            if( lease.present ) {
                REQUIRE( lease.site_id == camp.key );
                leases[id] = std::make_tuple( lease.activity_id, lease.owner, lease.generation,
                                              lease.handoff_epoch, lease.last_advanced_minutes );
            }
            decisions[id] = body->decisions_made();
            const live::routine_member_readiness_snapshot health{ true, false, body->hp_percentage(),
                    body->in_sleep_state(), body->duty_incapacitated() };
            if( !member->wounded_or_unready && !live::routine_member_is_unready( health ) ) {
                ready.insert( id );
            }
            injured += body->hp_percentage() < 100;
            ammo += rounds( *body );
            bodies[id] = std::make_tuple( body->pos_abs(), body->get_moves(), body->get_stamina(),
                                          body->get_hp(), rounds( *body ) );
        }
        REQUIRE( living.size() + dead.size() + missing.size() == camp.roster.size() );
    }
};

void save_sweep( const city_camp &camp, const city_block &block )
{
    const auto now = calendar::turn;
    const auto before = city_roll( camp );
    const auto ground = survey( block.target );
    const auto *job = camp.site().active_external_outing();
    REQUIRE( job );
    const auto assignment = *job;
    const auto supply = camp.site().supply_units;
    city_scene::load_world();
    for( int check = 0; check < 2; ++check ) {
        if( check == 1 ) {
            city_scene::setup_turn();
        }
        REQUIRE( calendar::turn == now );
        const auto *loaded = camp.site().active_external_outing();
        REQUIRE( loaded );
        REQUIRE( loaded->activity_id == assignment.activity_id );
        REQUIRE( loaded->generation == assignment.generation );
        REQUIRE( loaded->member_ids == assignment.member_ids );
        REQUIRE( loaded->leader_id == assignment.leader_id );
        REQUIRE( loaded->target_omt == assignment.target_omt );
        REQUIRE( loaded->phase == assignment.phase );
        REQUIRE( loaded->handoff_epoch == assignment.handoff_epoch );
        REQUIRE( loaded->activation.active_turns == assignment.activation.active_turns );
        REQUIRE( camp.site().supply_units == supply );
        const auto after = city_roll( camp );
        REQUIRE( after.bodies == before.bodies );
        REQUIRE( after.local == before.local );
        REQUIRE( after.leases == before.leases );
        REQUIRE( after.home == before.home );
        REQUIRE( after.ready == before.ready );
        REQUIRE( loaded->coarse_member_work.size() == assignment.coarse_member_work.size() );
        for( const auto &entry : assignment.coarse_member_work ) {
            REQUIRE( loaded->coarse_member_work.count( entry.first ) );
            const auto &work = loaded->coarse_member_work.at( entry.first );
            REQUIRE( work.serviced_active_turns == entry.second.serviced_active_turns );
            REQUIRE( work.work_millis == entry.second.work_millis );
            REQUIRE( work.edge_cost_millis == entry.second.edge_cost_millis );
            REQUIRE( work.from == entry.second.from );
            REQUIRE( work.to == entry.second.to );
        }
        REQUIRE( after.dead == before.dead );
        REQUIRE( after.missing == before.missing );
        const auto restored = survey( block.target );
        REQUIRE( restored.threats() == ground.threats() );
        REQUIRE( restored.identities == ground.identities );
        REQUIRE( restored.corpses == ground.corpses );
        REQUIRE( restored.population_budget == ground.population_budget );
    }
}

void run_sweep( city_scene &scene, const city_block &block, const city_camp &camp,
                const std::string &arm, const live::active_outing_state assignment,
                const city_stock &before, const city_roll &issued )
{
    city_events events;
    events.participants.insert( assignment.member_ids.begin(), assignment.member_ids.end() );
    get_event_bus().subscribe( &events );
    const bool remote = arm == "unloaded" || arm == "horde";
    const bool adverse = arm == "abort" || arm == "exhausted" || arm == "changed" || arm == "trapped";
    const bool wants_save = arm.rfind( "save-", 0 ) == 0;
    bool saved = false;
    bool split = false;
    bool rejoined = false;
    bool changed = false;
    int at_objective = 0;
    int epoch = assignment.handoff_epoch;
    int pulses = 0;
    int entered = 0;
    int left = 0;
    int generated = 0;
    int revived = 0;
    int remote_kills = 0;
    int remote_undead = 0;
    int remote_cleaned = 0;
    int aborted = 0;
    int extracted = 0;
    int rally = 0;
    events.objective = block.target;
    tactics_watch watch;
    std::optional<passing_horde> wave;
    if( arm == "horde" ) {
        wave.emplace( block.target );
    }
    const auto service_start = calendar::turn;
    const auto supply_start = camp.site().supply_units;
    std::set<tripoint_abs_sm> swept;
    std::set<character_id> crossed;
    bool interrupted = false;
    bool resumed = false;
    bool released = false;
    int interruption_damage = -1;
    const auto pile = project_to<coords::ms>( block.target ) + point( 4, 12 );
    const bool small_block = camp.deployable == 6;
    std::map<character_id, int64_t> serviced;
    std::set<character_id> arrived;
    auto prior = issued;
    auto ground = before;
    if( arm == "save-staging" ) {
        REQUIRE( assignment.phase == live::scout_phase::assembling );
        save_sweep( camp, block );
        saved = true;
    }
    const auto deadline = calendar::turn + 3_hours;
    while( calendar::turn < deadline ) {
        const auto *active = camp.site().active_external_outing();
        if( !active ) {
            break;
        }
        REQUIRE( active->activity_id == assignment.activity_id );
        REQUIRE( active->generation == assignment.generation );
        REQUIRE( active->member_ids == assignment.member_ids );
        REQUIRE( active->handoff_epoch >= epoch );
        REQUIRE_FALSE( active->local_projection_reconciliation_rejected );
        epoch = active->handoff_epoch;
        REQUIRE( active->activation.active_turns - assignment.activation.active_turns <=
                 to_turns<int>( calendar::turn - service_start ) );
        for( const auto &entry : active->coarse_member_work ) {
            REQUIRE( events.participants.count( entry.first ) );
            const auto paid = entry.second.serviced_active_turns;
            REQUIRE( paid <= active->activation.active_turns );
            if( serviced.count( entry.first ) ) {
                REQUIRE( paid >= serviced.at( entry.first ) );
            }
            serviced[entry.first] = paid;
        }
        if( !saved && ( ( arm == "save-extraction" && extracted ) ||
                        ( arm == "save-assault" && events.attacks > 0 ) ||
                        ( arm == "save-cleanup" && pulses > 0 ) ) ) {
            save_sweep( camp, block );
            saved = true;
        }
        if( arm == "split" && split && !saved ) {
            // Save a real mixed-ownership interval, then move only the observer.
            save_sweep( camp, block );
            saved = true;
            const auto now = calendar::turn;
            REQUIRE( g->place_player_overmap( block.target + point::west ) );
            REQUIRE( get_map().inbounds( get_avatar().pos_abs() ) );
            REQUIRE( calendar::turn == now );
            const auto joined = city_roll( camp );
            REQUIRE( joined.bodies == prior.bodies );
            prior = joined;
        }
        if( !changed && at_objective && !remote && ( arm != "split" || saved ) ) {
            map &here = get_map();
            const auto center = here.get_bub( project_to<coords::ms>( block.target ) + point( 12, 12 ) );
            REQUIRE( here.inbounds( center ) );
            const auto entrance = center + ( arm == "blocked" ? point( 9, 0 ) : point( 1, -3 ) );
            if( arm == "changed" ) {
                overmap_buffer.ter_set( block.target, oter_id( "river_center" ) );
            } else if( arm == "exhausted" ) {
                camp.site().supply_units = 0;
            } else if( arm == "abort" ) {
                for( int i = -4; i <= 4; ++i ) {
                    const auto p = center + point( 6, i );
                    if( !g->is_empty( p ) ) {
                        continue;
                    }
                    spawn_test_monster( "mon_zombie_hulk", p );
                    ++generated;
                }
                REQUIRE( generated >= 5 );
            } else if( arm == "trapped" ) {
                const auto trapped = std::find_if( arrived.begin(), arrived.end(), [&]( character_id id ) {
                    const auto actor = overmap_buffer.find_npc( id );
                    return actor && actor->is_active() && actor->pos_abs_omt() == block.target;
                } );
                REQUIRE( trapped != arrived.end() );
                const auto actor = overmap_buffer.find_npc( *trapped );
                for( const auto &p : here.points_in_radius( actor->pos_bub(), 1 ) ) {
                    if( p != actor->pos_bub() && g->is_empty( p ) ) {
                        here.ter_set( p, wall );
                    }
                    REQUIRE( ( p == actor->pos_bub() || here.impassable( p ) || !g->is_empty( p ) ) );
                }
            } else if( arm == "occupied" ) {
                REQUIRE( g->is_empty( entrance ) );
                spawn_test_monster( "mon_zombie_brute", entrance );
                ++generated;
            } else {
                REQUIRE( g->is_empty( entrance ) );
                here.ter_set( entrance, wall );
                REQUIRE( here.impassable( entrance ) );
            }
            lab_refresh();
            changed = true;
        }
        // Reopen contact only after native work has damaged our original corpse.
        if( small_block && !adverse && !interrupted && pulses &&
            ground.corpses.count( block.corpse_uid ) ) {
            const auto state = ground.corpses.at( block.corpse_uid );
            if( state.first > 0 && !state.second ) {
                for( const auto id : events.participants ) {
                    const npc *actor = g->find_npc( id );
                    if( !actor || actor->activity.id() != pulp || rl_dist( actor->pos_abs(), pile ) > 1 ) {
                        continue;
                    }
                    for( const auto &p : get_map().points_in_radius( actor->pos_bub(), 1 ) ) {
                        if( g->is_empty( p ) ) {
                            auto &danger = spawn_test_monster( "mon_zombie", p );
                            danger.set_value( "fixture_identity", "interrupt" );
                            lab_refresh();
                            REQUIRE( actor->sees( get_map(), danger ) );
                            interrupted = true;
                            interruption_damage = state.first;
                            ++generated;
                            break;
                        }
                    }
                    break;
                }
            }
        }
        watch.start( events.participants, block.gunner );
        probe::session trace( probe::collection_mode::transition_events );
        scene.advance();
        const auto &sample = trace.result();
        REQUIRE( sample.dropped_transition_events == 0 );
        const auto next = city_roll( camp );
        watch.finish( block.gunner, sample.transition_events, &assignment, camp.key, epoch );
        if( wave && wave->departed.size() < 3 ) {
            wave->observe();
        }
        for( const auto id : issued.home ) {
            REQUIRE( next.home.count( id ) );
        }
        int loaded = 0;
        int outside = 0;
        at_objective = 0;
        for( const auto id : events.participants ) {
            if( !next.living.count( id ) ) {
                continue;
            }
            const auto actor = overmap_buffer.find_npc( id );
            REQUIRE( actor );
            loaded += actor->is_active();
            outside += !actor->is_active();
            if( actor->pos_abs_omt() == block.target ) {
                arrived.insert( id );
                ++at_objective;
            }
            const auto &lease = actor->get_bandit_live_world_projection_lease();
            if( lease.present ) {
                REQUIRE( lease.activity_id == assignment.activity_id );
                REQUIRE( lease.generation == assignment.generation );
            }
            if( actor->is_active() && actor->activity.id() == pulp ) {
                CHECK( events.kills > 0 );
                ++pulses;
            }
            if( prior.local.count( id ) != next.local.count( id ) && prior.bodies.count( id ) ) {
                crossed.insert( id );
                // Admission is after the local motor in game::do_turn. A new
                // local owner cannot also have taken a local action this turn.
                if( next.local.count( id ) ) {
                    CHECK( next.decisions.at( id ) == prior.decisions.at( id ) );
                }

            }
        }
        if( loaded && outside ) {
            split = true;
        } else if( split && loaded && !outside && at_objective ) {
            rejoined = true;
        }
        if( remote ) {
            REQUIRE( loaded == 0 );
        }
        // Only native receipts for this operation count. A future adapter can
        // change labels here without changing the controls or the game.
        for( const auto &e : sample.transition_events ) {
            if( e.operation_id != assignment.activity_id || e.generation != assignment.generation ||
                e.site_id != camp.key || e.outcome != "committed" ) {
                continue;
            }
            const auto *after_turn = camp.site().active_external_outing();
            REQUIRE( ( e.handoff_epoch == epoch ||
                       ( after_turn && e.handoff_epoch == after_turn->handoff_epoch ) ) );
            if( e.transition == "city_sector_searched" ) {
                REQUIRE( e.at_minutes >= assignment.started_minutes );
                REQUIRE_FALSE( e.actor_ids.empty() );
                const character_id searcher( e.actor_ids.front() );
                REQUIRE( events.participants.count( searcher ) );
                const auto actor = overmap_buffer.find_npc( searcher );
                REQUIRE( actor );
                REQUIRE( actor->pos_abs_omt() == block.target );
                const auto sector = project_to<coords::sm>( actor->pos_abs() );
                REQUIRE( sector.to_string() == e.absolute_position );
                swept.insert( sector );
            } else if( e.transition == "city_threat_entered" ) {
                ++entered;
            } else if( e.transition == "city_threat_left" ) {
                ++left;
            } else if( e.transition == "city_threat_generated" ) {
                ++generated;
            } else if( e.transition == "city_revived" ) {
                ++revived;
            } else if( e.transition == "city_remote_kill" ) {
                REQUIRE( ( remote || outside > 0 ) );
                REQUIRE_FALSE( e.actor_ids.empty() );
                REQUIRE( events.participants.count( character_id( e.actor_ids.front() ) ) );
                REQUIRE( e.dead );
                const mtype_id killed( e.monster_type );
                REQUIRE( killed.is_valid() );
                remote_undead += killed->in_species( species_id( "ZOMBIE" ) );
                ++remote_kills;
            } else if( e.transition == "city_remote_pulp" ) {
                REQUIRE( ( remote || outside > 0 ) );
                REQUIRE_FALSE( e.actor_ids.empty() );
                REQUIRE( events.participants.count( character_id( e.actor_ids.front() ) ) );
                ++remote_cleaned;
            } else if( e.transition == "city_abort" ) {
                REQUIRE_FALSE( e.reason.empty() );
                aborted = scene.turns;
            } else if( e.transition == "city_rally" ) {
                rally = scene.turns;
            } else if( e.transition == "city_extract" ) {
                extracted = scene.turns;
            }
        }
        if( calendar::once_every( 5_minutes ) || loaded || pulses || wave ) {
            const auto sample_stock = survey( block.target );
            if( interrupted && !resumed ) {
                REQUIRE( sample_stock.corpses.count( block.corpse_uid ) );
                const int amount = sample_stock.corpses.at( block.corpse_uid ).first;
                if( events.casualties.count( "interrupt" ) ) {
                    released = true;
                    resumed = amount > interruption_damage;
                } else {
                    CHECK( amount == interruption_damage );
                }
            }
            if( sample_stock.pulped > ground.pulped ) {
                CHECK( sample_stock.revivable < ground.revivable );
                CHECK( ( pulses > 0 || remote_cleaned > 0 ) );
            }
            ground = sample_stock;
        }
        prior = next;
    }
    REQUIRE_FALSE( camp.site().active_external_outing() );
    const auto after = survey( block.target );
    after.print( "return" );
    const auto final = city_roll( camp );
    const auto &report = camp.site().current_scout_report;
    REQUIRE( report.source_activity_id == assignment.activity_id );
    REQUIRE( report.source_generation == assignment.generation );
    REQUIRE( report.target_omt == block.target );
    REQUIRE( report.source_job_type == assignment.job_type );
    REQUIRE( report.target_lead_id == assignment.target_lead_id );
    REQUIRE( report.delivered_minutes >= assignment.started_minutes );
    REQUIRE( report.delivered_minutes <= to_minutes<int>( calendar::turn -
            calendar::start_of_cataclysm ) );
    REQUIRE_FALSE( report.provisional );
    REQUIRE_FALSE( report.carrier_ids.empty() );
    for( const auto id : report.carrier_ids ) {
        CHECK( events.participants.count( id ) );
        CHECK( final.home.count( id ) );
    }
    auto losses = final.dead;
    for( const auto id : issued.dead ) {
        losses.erase( id );
    }
    CHECK( report.casualty_ids.size() == losses.size() );
    CHECK( std::set<character_id>( report.casualty_ids.begin(), report.casualty_ids.end() ) == losses );
    CHECK( final.living == final.home );
    CHECK( final.home.size() > issued.home.size() );
    CHECK( final.leases.empty() );
    CHECK( final.home.size() + final.dead.size() + final.missing.size() == camp.roster.size() );
    CHECK( events.friendly_hits == 0 );
    CHECK( extracted > 0 );
    CHECK( rally > 0 );
    CHECK( rally <= extracted );
    CHECK( ( !wants_save || saved ) );
    CHECK( ( arm != "split" || ( split && rejoined && saved && !crossed.empty() ) ) );
    CHECK( ( remote || changed ) );
    CHECK_FALSE( arrived.empty() );
    if( !adverse ) {
        for( const auto id : events.participants ) {
            if( final.home.count( id ) ) {
                CHECK( arrived.count( id ) );
            }
        }
    }
    if( wave ) {
        CHECK( wave->arrived.size() == 3 );
        CHECK( wave->departed == wave->arrived );
        CHECK( entered >= 3 );
        CHECK( left >= 3 );
    }
    const int deaths = events.kills + remote_kills + events.other_kills;
    std::cout << "\nNPC_RETURN turns=" << scene.turns << " returned=" << final.home.size() -
              issued.home.size()
              << " dead=" << final.dead.size() << " missing=" << final.missing.size()
              << " injured=" << final.injured << " ammo_delta=" << issued.ammo - final.ammo
              << " supply_delta=" << supply_start - camp.site().supply_units << " kills=" << deaths
              << " other_kills=" << events.other_kills << " ready=" << final.ready.size()
              << " searched=" << swept.size() << " covered_fire=" << watch.protected_fire
              << " arrivals=" << entered << " departures=" << left << " generated=" << generated
              << " revived=" << revived << " remote_pulp=" << remote_cleaned << std::endl;
    CHECK( after.threats() == before.threats() + entered - left + generated + revived - deaths );
    CHECK( after.population_budget == before.population_budget );
    if( adverse ) {
        CHECK( changed );
        CHECK( aborted > 0 );
        CHECK( aborted <= extracted );
    } else {
        CHECK( final.missing.empty() );
        CHECK( aborted == 0 );
        CHECK( events.kills + remote_kills > 0 );
        CHECK( after.threats() < before.threats() );
        CHECK( after.revivable < before.revivable );
        CHECK( after.pulped > before.pulped );
        REQUIRE( after.corpses.count( block.corpse_uid ) );
        CHECK( after.corpses.at( block.corpse_uid ).second );
        CHECK( after.corpses.size() + revived == before.corpses.size() +
               static_cast<size_t>( events.undead_deaths + remote_undead ) );
        CHECK( after.pulped - before.pulped >= remote_cleaned );
        CHECK( camp.site().supply_units < supply_start );
        CHECK( swept.size() >= 4 );
        if( remote ) {
            CHECK( remote_kills > 0 );
            CHECK( remote_cleaned > 0 );
        } else {
            CHECK( watch.leaders_seen.size() >= 2 );
            CHECK_FALSE( watch.coordinated.empty() );
            CHECK( watch.regrouped > 0 );
            CHECK( watch.incoming > 0 );
            CHECK( watch.aimed_at_party + events.incoming_hits > 0 );
            CHECK( watch.protected_fire > 0 );
            CHECK( watch.saw_brute );
            CHECK( watch.kited > 0 );
            if( small_block ) {
                CHECK( interrupted );
                CHECK( released );
                CHECK( resumed );
            }
            CHECK( events.attacks > 0 );
            CHECK( final.ammo < issued.ammo );
        }
    }
}

// No healing, new recruits, restored ammunition, forced rest or clock jump.
// A second opportunity is offered only after actual recovery at home.
void recover_and_reseed( city_scene &scene, city_camp &camp, city_block &block,
                         const live::active_outing_state &prior, const city_roll &issued )
{
    const city_roll returned( camp );
    const auto waiting = calendar::turn;
    const int supplies = camp.site().supply_units;
    std::set<character_id> resting, wounded, spent;
    for( const auto id : prior.member_ids ) {
        if( !returned.home.count( id ) ) {
            continue;
        }
        const auto who = overmap_buffer.find_npc( id );
        REQUIRE( who );
        if( who->hp_percentage() < 100 ) {
            wounded.insert( id );
        }
        if( rounds( *who ) < std::get<4>( issued.bodies.at( id ) ) ) {
            spent.insert( id );
        }
    }
    REQUIRE_FALSE( spent.empty() );
    bool recovered = false;
    while( calendar::turn < waiting + 12_hours ) {
        scene.advance();
        REQUIRE_FALSE( camp.site().active_external_outing() );
        if( !calendar::once_every( 1_minutes ) ) {
            continue;
        }
        const city_roll now( camp );
        REQUIRE( now.home == returned.home );
        bool equipped = true;
        bool treated = true;
        for( const auto id : prior.member_ids ) {
            if( !returned.home.count( id ) ) {
                continue;
            }
            const auto body = overmap_buffer.find_npc( id );
            REQUIRE( body );
            if( body->in_sleep_state() || body->get_stamina() > std::get<2>( returned.bodies.at( id ) ) ) {
                resting.insert( id );
            }
            if( wounded.count( id ) ) {
                treated &= body->get_hp() > std::get<3>( returned.bodies.at( id ) );
            }
            if( spent.count( id ) ) {
                equipped &= rounds( *body ) > std::get<4>( returned.bodies.at( id ) );
            }
        }
        if( !resting.empty() && equipped && treated && now.ready == now.home &&
            camp.site().supply_units < supplies ) {
            recovered = true;
            break;
        }
    }
    REQUIRE( recovered );
    std::cout << "\nNPC_RECOVERY elapsed=" << to_turns<int>( calendar::turn - waiting )
              << " rested=" << resting.size() << " treated=" << wounded.size()
              << " rearmed=" << spent.size() << " resources=" << supplies - camp.site().supply_units
              << std::endl;
    const auto ground = survey( block.target );
    map &here = get_map();
    const auto center = here.get_bub( project_to<coords::ms>( block.target ) + point( 12, 12 ) );
    REQUIRE( here.inbounds( center ) );
    for( int i = 0; i < 4; ++i ) {
        const auto p = center + point( -2, i * 2 - 5 );
        REQUIRE( g->is_empty( p ) );
        monster &body = spawn_test_monster( i ? "mon_zombie" : "mon_zombie_brute", p );
        body.set_value( "fixture_identity", std::string( "intruder-" ) + std::to_string( i ) );
    }
    block.corpse_uid = here.add_item_or_charges( center + point( -8, 0 ),
        item::make_corpse( zombie ) ).uid().get_value();
    here.process_items();
    lab_refresh();
    const auto intrusion = survey( block.target );
    REQUIRE( intrusion.threats() == ground.threats() + 4 );
    REQUIRE( intrusion.revivable == ground.revivable + 1 );
    // A real new report, with no activity, destination or dispatch edits.
    const auto *old = camp.site().intelligence_map.find_lead( camp.lead );
    REQUIRE( old );
    auto updated = *old;
    updated.last_seen_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    updated.status = live::camp_lead_status::scout_confirmed;
    updated.source_summary = "New undead intrusion on west approach";
    updated.threat_confirmed = true;
    REQUIRE( live::upsert_camp_map_lead( camp.site(), updated ) );
}

void expedition( bool full )
{
    const std::string arm = city_arm( "loaded" );
    static const std::set<std::string> arms = { "loaded", "unloaded", "split", "small", "large",
                                                "save-staging", "save-assault", "save-cleanup", "save-extraction", "horde", "blocked",
                                                "occupied", "trapped", "changed", "alien", "refused", "unready", "reserve", "abort",
                                                "exhausted", "repeat"
                                              };
    REQUIRE( ( full ? arms.count( arm ) != 0 : arm == "loaded" || arm == "abort" ) );
    const int size = !full ? 6 : arm == "small" ? 12 : arm == "large" ? 42 : 30;
    CAPTURE( arm, size );
    city_scene scene;
    set_time( calendar::turn + 1_hours - 1_turns );
    city_block block( full ? 12 : 4, arm == "alien" );
    if( arm == "refused" ) {
        failed_admission blocked( block );
        const auto retained = survey( block.target );
        REQUIRE( retained.retained == 1 );
        blocked.retry();
        REQUIRE( survey( block.target ).identities == retained.identities );
    }
    npc *guard = g->find_npc( block.gunner );
    REQUIRE( guard );
    guard->rules.clear_flag( ally_rule::use_silent );
    guard->rules.engagement = combat_engagement::ALL;
    city_camp camp( block, size, arm );
    const city_roll initial( camp );
    REQUIRE( initial.home == camp.roster );
    REQUIRE( initial.ammo > 0 );
    REQUIRE( ( arm == "unready" ? initial.ready.empty() : initial.ready == initial.home ) );
    const auto before = survey( block.target );
    REQUIRE( before.identities.size() == ( arm == "refused" ? 13 : full ? 12 : 4 ) );
    REQUIRE( before.revivable == 1 );
    before.print( "setup" );
    std::cout << "\nNPC_CITY scenario=" << ( full ? "faction-city-clear-30-v1" :
            "faction-city-block-v1" )
              << " arm=" << arm << " seed=" << Catch::rngSeed() << " turn=" << to_turn<int>( calendar::turn )
              << " city=" << block.target << " camp=" << block.home << " roster=" << camp.roster.size()
              << " requested=" << size << " reserve=" << camp.reserve << " supply=" << camp.supply
              << " ready=" << initial.ready.size() << " rounds=" << initial.ammo << std::endl;
    const bool remote = arm == "unloaded" || arm == "horde";
    if( remote || arm == "split" ) {
        get_map().save();
        if( remote ) {
            park_observer( block.target );
        } else {
            REQUIRE( g->place_player_overmap( block.target + point( -3, 0 ) ) );
            REQUIRE( get_map().inbounds( get_avatar().pos_abs() ) );
        }
        REQUIRE_FALSE( get_map().inbounds( project_to<coords::ms>( block.target ) + point( 12, 12 ) ) );
        const auto moved = survey( block.target );
        moved.print( "outside" );
        REQUIRE( moved.identities == before.identities );
        REQUIRE( moved.corpses == before.corpses );
        REQUIRE( moved.local == 0 );
        REQUIRE( moved.threats() == before.threats() );
        if( remote ) {
            REQUIRE( city_roll( camp ).local.empty() );
        }
    }
    const int cycles = arm == "repeat" ? 2 : 1;
    std::string previous_job;
    int previous_generation = 0;
    for( int cycle = 0; cycle < cycles; ++cycle ) {
        // Start just before the hourly service. A short wait after that first
        // decision cannot stand in for proof that an unavailable job was refused.
        const auto &dispatch_site = camp.site();
        REQUIRE_FALSE( dispatch_site.active_external_outing() );
        const auto previous = dispatch_site.routine_activated_minutes;
        int dispatches = 0;
        int dropped = 0;
        std::vector<probe::transition_event> receipts;
        const int opportunity = cycle ? to_turns<int>( 1_hours ) + 6 : 6;
        for( int i = 0; i < opportunity; ++i ) {
            probe::session trace( probe::collection_mode::transition_events );
            scene.advance();
            const auto &sample = trace.result();
            dropped += sample.dropped_transition_events;
            dispatches += sample.counters[static_cast<size_t>
                                          ( probe::counter::structural_dispatch_sites_considered )];
            for( const auto &event : sample.transition_events ) {
                if( event.site_id == camp.key ) {
                    if( receipts.size() == probe::max_transition_events ) {
                        ++dropped;
                    } else {
                        receipts.push_back( event );
                    }
                }
            }
            if( camp.site().active_external_outing() ) {
                break;
            }
        }
        const auto *job = camp.site().active_external_outing();
        const auto &site = camp.site();
        std::cout << ( cycle ? "\nNPC_REDISPATCH turns=" : "\nNPC_DISPATCH turns=" ) << scene.turns <<
                               " considered=" << dispatches
                  << " activated=" << previous << "->" << site.routine_activated_minutes
                  << " events=" << receipts.size() << " dropped=" << dropped
                  << " job=" << ( job ? job->job_type : "none" )
                  << " participants=" << ( job ? job->member_ids.size() : 0 )
                  << " generation=" << ( job ? job->generation : 0 )
                  << " epoch=" << ( job ? job->handoff_epoch : -1 )
                  << " selected_lead=" << ( job && job->target_lead_id == camp.lead )
                  << " selected_city=" << ( job && job->target_omt == block.target ) << std::endl;
        REQUIRE( dropped == 0 );
        REQUIRE( dispatches > 0 );
        REQUIRE( site.routine_activated_minutes > previous );
        const city_roll current( camp );
        if( job ) {
            std::cout << "\nNPC_PARTY leader=" << job->leader_id.get_value() << " ids=";
            for( const auto id : job->member_ids ) {
                std::cout << id.get_value() << ",";
            }
            std::cout << " target=" << job->target_omt << " home=" << current.home.size()
                      << " living=" << current.living.size() << std::endl;
        }
        if( arm == "unready" || arm == "reserve" ) {
            if( job && arm == "reserve" && job->job_type != "city_clear" ) {
                // A smaller unrelated assignment is not evidence that the city
                // request was evaluated. Preserve the refusal gate.
                REQUIRE( job->member_ids.size() + current.home.size() == camp.roster.size() );
                std::cout << "\nNPC_UNMET city_refusal" << std::endl;
                FAIL( "unmet: a different job does not demonstrate reserve refusal" );
            }
            REQUIRE_FALSE( job );
            CHECK( current.home == camp.roster );
            CHECK( ( arm == "unready" ? current.ready.empty() : current.ready == current.home ) );
            const auto refusal = std::find_if( receipts.begin(), receipts.end(), [&]( const auto & e ) {
                return e.transition == "active_sortie_dispatch" && e.target_lead_id == camp.lead &&
                       e.outcome == "refused" && e.reason.find( arm ) != std::string::npos;
            } );
            if( refusal == receipts.end() ) {
                std::cout << "\nNPC_UNMET city_refusal" << std::endl;
                FAIL( "unmet: need an explicit refusal for this lead" );
            }
            std::cout << "\nNPC_REFUSAL arm=" << arm << " ready=" << site.roster().ready_total << std::endl;
            return;
        }
        if( !job || job->job_type != "city_clear" ) {
            std::cout << "\nNPC_UNMET city_assignment" << std::endl;
            FAIL( "unmet: no autonomous city assignment observed" );
        }
        REQUIRE( job->target_omt == block.target );
        REQUIRE( job->target_lead_id == camp.lead );
        REQUIRE( job->generation > previous_generation );
        REQUIRE( job->activity_id != previous_job );
        REQUIRE( site.intelligence_map.find_lead( camp.lead ) );
        REQUIRE( job->target_lead_revision == site.intelligence_map.find_lead( camp.lead )->revision );
        REQUIRE_FALSE( job->activity_id.empty() );
        REQUIRE( job->member_ids.size() == static_cast<size_t>( size ) );
        const std::set<character_id> party( job->member_ids.begin(), job->member_ids.end() );
        REQUIRE( party.size() == job->member_ids.size() );
        REQUIRE( party.count( job->leader_id ) == 1 );
        std::vector<int64_t> ids;
        for( const auto id : job->member_ids ) {
            REQUIRE( camp.roster.count( id ) == 1 );
            REQUIRE( current.living.count( id ) == 1 );
            REQUIRE( current.ready.count( id ) );
            REQUIRE( live::active_operation_duty_site_for( overmap_buffer.global_state.bandit_live_world,
                    id ) == &site );
            const auto *member = site.find_member( id );
            REQUIRE( member );
            REQUIRE( ( member->state == live::member_state::outbound ||
                       member->state == live::member_state::local_contact ) );
            REQUIRE_FALSE( current.home.count( id ) );
            ids.push_back( id.get_value() );
        }
        REQUIRE( current.home.size() >= static_cast<size_t>(
                     live::hostile_response_home_reserve( current.living.size() ) ) );
        REQUIRE( current.home.size() + party.size() == current.living.size() );
        REQUIRE( std::count_if( receipts.begin(), receipts.end(), [&]( const auto & e ) {
            return e.transition == "active_sortie_dispatch" && e.outcome == "committed" &&
                   e.operation_id == job->activity_id && e.generation == job->generation &&
                   e.handoff_epoch == job->handoff_epoch && e.actor_ids == ids &&
                   e.target_lead_id == camp.lead;
        } ) == 1 );
        // Follow this exact generation through native actions and final settlement.
        const auto assignment = *job;
        const auto stock = survey( block.target );
        stock.print( "dispatch" );
        REQUIRE( stock.threats() > 0 );
        REQUIRE( stock.revivable > 0 );
        REQUIRE( stock.corpses.count( block.corpse_uid ) );
        run_sweep( scene, block, camp, arm, assignment, stock, current );
        if( cycle + 1 < cycles ) {
            previous_job = assignment.activity_id;
            previous_generation = assignment.generation;
            recover_and_reseed( scene, camp, block, assignment, current );
        }
    }
}
} // namespace

TEST_CASE( "faction-city-block-v1", "[.][npc_city_block]" )
{
    expedition( false );
}

TEST_CASE( "faction-city-clear-30-v1", "[.][npc_city_clear_30]" )
{
    expedition( true );
}
