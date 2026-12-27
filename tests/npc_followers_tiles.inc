// Loaded through npc_city_test.cpp. A single save is the boundary between
// staging the shop and playing it. The player can take over at that boundary.
namespace
{
struct shop_orders {
    const std::string arm = city_arm( "follow" );
    const bool hold = arm == "hold" || arm == "hold-wait";
    const bool stand_down = hold || arm == "stand-down";
    const bool no_guns = stand_down || arm == "hold-fire";

    void check( const npc &actor, const tripoint_abs_ms &post, bool gunner ) const {
        CHECK( actor.rules.has_flag( ally_rule::avoid_friendly_fire ) );
        CHECK( actor.rules.has_flag( ally_rule::forbid_engage ) == stand_down );
        CHECK( actor.rules.has_override_enable( ally_rule::forbid_engage ) == stand_down );
        CHECK( actor.rules.has_override_enable( ally_rule::use_guns ) == no_guns );
        if( no_guns || gunner ) {
            CHECK( actor.rules.has_flag( ally_rule::use_guns ) == !no_guns );
        }
        if( hold ) {
            CHECK( actor.is_guarding() );
            REQUIRE( actor.get_guard_post() == post );
            CHECK( actor.rules.has_flag( ally_rule::hold_the_line ) );
            CHECK( actor.rules.engagement == combat_engagement::NO_MOVE );
        } else {
            CHECK_FALSE( actor.get_guard_post() );
            CHECK( actor.rules.engagement == combat_engagement::ALL );
        }
    }
};

struct shop_events : event_subscriber {
    character_id player;
    character_id gunner;
    character_id knife;
    int friendly = 0;
    int strikes = 0;
    int ranged = 0;
    int melee = 0;
    int knife_attacks = 0;
    void notify( const cata::event &e ) override {
        if( e.type() != event_type::character_melee_attacks_monster &&
            e.type() != event_type::character_ranged_attacks_monster &&
            e.type() != event_type::character_ranged_attacks_character ) {
            return;
        }
        const auto who = e.get<character_id>( "attacker" );
        if( e.type() == event_type::character_ranged_attacks_character ) {
            const auto victim = e.get<character_id>( "victim" );
            friendly += ( who == gunner || who == knife ) &&
                        ( victim == player || victim == gunner || victim == knife );
            return;
        }
        strikes += who == player;
        if( who == gunner || who == knife ) {
            ranged += e.type() == event_type::character_ranged_attacks_monster;
            melee += e.type() == event_type::character_melee_attacks_monster;
            knife_attacks += who == knife && e.type() == event_type::character_melee_attacks_monster;
        }
    }
};
} // namespace

TEST_CASE( "Two followers at a closed shop", "[.][npc_followers_start][playable_world]" )
{
    require_street_profile();
    const shop_orders orders;
    REQUIRE( ( orders.arm == "follow" || orders.arm == "follow-reload" || orders.no_guns ) );
    REQUIRE( world_generator->active_world->active_mod_order == std::vector<mod_id>{ mod_id( "dda" ) } );
    city_scene scene( false );
    city_block block( 0, false, true );
    avatar &player = get_avatar();
    map &here = get_map();
    const auto at = block.center;
    player.setpos( here, at );
    player.clear_worn();
    for( const char *id : { "tshirt", "jeans", "sneakers" } ) {
        REQUIRE( player.wear_item( item( itype_id( id ) ) ) );
    }
    player.set_wielded_item( item( itype_id( "machete" ) ) );
    player.set_skill_level( skill_id( "melee" ), 4 );
    // One doorway into a shallow store. The south wall screens the alley.
    for( int x = -10; x <= 11; ++x ) {
        for( int y = -6; y <= 10; ++y ) {
            const auto p = at + point( x, y );
            const bool exterior = x < 2 || x > 9 || std::abs( y ) > 3;
            const bool boundary = !exterior && ( x == 2 || x == 9 || std::abs( y ) == 3 );
            here.ter_set( p, boundary ? wall : ter_str_id( exterior ? "t_pavement" : "t_floor" ) );
        }
    }
    here.ter_set( at + point( 2, 0 ), ter_str_id( "t_door_o" ) );
    for( const point &p : { point( 7, 5 ), point( 9, 6 ), point( 10, 5 ), point( 10, 7 ) } ) {
        spawn_test_monster( "mon_zombie", at + p );
    }
    for( const bool armed : { true, false } ) {
        npc &actor = resident( at + point( -1, armed ? -1 : 1 ), faction_id( "your_followers" ), armed );
        actor.name = armed ? "Alex Reed" : "Sam Moss";
        actor.play_name_suffix.reset();
        actor.clear_worn();
        for( const char *id : { "tshirt", "jeans", "sneakers" } ) {
            REQUIRE( actor.wear_item( item( itype_id( id ) ) ) );
        }
        talk_function::follow( actor );
        actor.rules.engagement = combat_engagement::ALL;
        actor.rules.clear_flag( ally_rule::hold_the_line );
        actor.rules.set_flag( ally_rule::follow_close );
        actor.rules.set_flag( ally_rule::follow_distance_2 );
        actor.rules.set_flag( ally_rule::avoid_friendly_fire );
        actor.rules.clear_flag( ally_rule::use_silent );
        if( armed ) {
            actor.set_skill_level( skill_id( "pistol" ), 4 );
            actor.set_skill_level( skill_id( "gun" ), 4 );
            if( orders.arm == "follow-reload" ) {
                item *mag = actor.get_wielded_item()->magazine_current();
                REQUIRE( mag );
                item spare( mag->typeId() );
                spare.ammo_set( mag->ammo_current(), 15 );
                mag->ammo_set( mag->ammo_current(), 1 );
                REQUIRE( spare.ammo_remaining() == 15 );
                REQUIRE( actor.i_add( spare ) );
            }
        } else {
            actor.set_skill_level( skill_id( "melee" ), 4 );
            actor.set_skill_level( skill_id( "stabbing" ), 4 );
        }
        if( orders.hold ) {
            talk_function::assign_guard( actor );
            actor.rules.engagement = combat_engagement::NO_MOVE;
            actor.rules.set_flag( ally_rule::hold_the_line );
        }
        // These are two different temporary orders in the follower menu.
        if( orders.stand_down ) {
            actor.rules.set_specific_override_state( ally_rule::forbid_engage, true );
        }
        if( orders.no_guns ) {
            actor.rules.set_specific_override_state( ally_rule::use_guns, false );
        }
        // Dressing and equipping are prehistory, not five turns of debt.
        actor.set_moves( 0 );
        REQUIRE( player.follower_ids.count( actor.getID() ) );
    }
    player.set_moves( 0 );
    lab_refresh();
    REQUIRE( player.follower_ids.size() == 2 );
    for( const monster &body : g->all_monsters() ) {
        REQUIRE_FALSE( player.sees( here, body ) );
    }
    std::cout << "\nNPC_STREET_SAVE arm=" << orders.arm << " city=" << block.target
              << " player=" << player.pos_abs() << " turn=" << to_turn<int>( calendar::turn )
              << " followers=" << player.follower_ids.begin()->get_value() << ","
              << player.follower_ids.rbegin()->get_value() << " hp=" << player.get_hp()
              << " world=" << world_generator->active_world->world_name << std::endl;
    // Only the disposable export drops the setup transcript.
    Messages::clear_messages();
    REQUIRE( g->save() );
    world_generator->set_active_world( nullptr );
}

TEST_CASE( "Lead two followers back through the shop entrance", "[.][npc_followers_resume][saved_world_replay]" )
{
    open_street_save();
    const shop_orders orders;
    avatar &player = get_avatar();
    const auto start = player.pos_abs();
    const auto door = start + point( 2, 0 );
    const auto find = [&]( int y ) {
        auto *actor = get_creature_tracker().creature_at<npc>( get_map().get_bub( start + point( -1, y ) ) );
        REQUIRE( actor );
        REQUIRE( player.follower_ids.count( actor->getID() ) );
        REQUIRE( actor->get_moves() >= 0 );
        return actor->getID();
    };
    shop_events events;
    events.player = player.getID();
    events.gunner = find( -1 );
    events.knife = find( 1 );
    get_event_bus().subscribe( &events );
    int ammo = orders.arm == "follow-reload" ? 1 : 15;
    const npc &gunner = *g->find_npc( events.gunner );
    REQUIRE( rounds( gunner ) == ammo );
    REQUIRE( gunner.get_wielded_item()->magazine_current() );
    // Copying item_uid allocates a new identity. Keep its scalar value.
    const auto original_gun = gunner.get_wielded_item()->uid().get_value();
    const auto original_mag = gunner.get_wielded_item()->magazine_current()->uid().get_value();
    const int hp = player.get_hp();
    std::map<character_id, tripoint_abs_ms> previous;
    std::map<character_id, int> peak;
    std::map<character_id, int> last_away;
    int counterflow = 0;
    int opened = 0;
    int stowed = 0;
    int idle = 0;
    int defensive_attacks = 0;
    int first_contact = 0;
    auto last_player = start;
    bool closed = false;
    int waits = 0;
    int blocked = 0;
    bool entered = false;
    bool returned = false;
    int ticks = 0;
    int farthest = 0;
    int fired = 0;
    int reload_turn = 0;
    std::set<character_id> displaced;
    int separated = 0;
    bool contact = false;
    bool dead_end = false;
    bool retreated = false;
    int group_range = 0;
    std::set<character_id> inside;
    std::set<character_id> outside;
    int away = 0;
    int resumed = 0;
    // A bump, an opened door and a struggle are actions too. Repeat the
    // retreat input until we actually reach the west side of the street.
    const std::string enter = "EEEEEEEE..";
    const std::string south = "SSSSSS..";
    int engage = 0;
    const auto adjacent_enemy = [&]() -> char {
        for( const auto &p : get_map().points_in_radius( player.pos_bub(), 1 ) ) {
            const monster *body = get_creature_tracker().creature_at<monster>( p );
            if( body && !body->is_dead() && player.sees( get_map(), *body ) ) {
                const auto d = p - player.pos_bub();
                return "7N9W.E1S3"[4 + d.x() + 3 * d.y()];
            }
        }
        return 0;
    };
    const auto approach = [&]( tripoint_abs_ms to ) -> char {
        if( const char attack = adjacent_enemy() ) {
            return attack;
        }
        int closest = 40;
        for( const monster &body : g->all_monsters() ) {
            const int dist = rl_dist( player.pos_abs(), body.pos_abs() );
            if( !body.is_dead() && dist < closest && player.sees( get_map(), body ) ) {
                closest = dist;
                to = body.pos_abs();
            }
        }
        const auto d = to - player.pos_abs();
        const auto step = point( std::clamp( d.x(), -1, 1 ), std::clamp( d.y(), -1, 1 ) );
        const auto next = player.pos_bub() + step;
        return get_creature_tracker().creature_at<npc>( next ) || get_map().impassable( next ) ?
               '.' : "7N9W.E1S3"[4 + step.x + 3 * step.y];
    };
    int assistance = 0;
    int posted = 0;
    int west = 0;
    int rest = 0;
    size_t index = 0;
    rng_set_engine_seed( Catch::rngSeed() );
    play_npc_tiles_route( [&]() -> char {
        char key = 0;
        if( index < enter.size() ) {
            key = enter[index];
        } else if( index == enter.size() && player.pos_abs().x() > door.x() - 1 ) {
            REQUIRE( ticks < 24 );
            key = 'W';
        } else if( index < enter.size() + south.size() ) {
            if( index == enter.size() ) {
                REQUIRE( player.pos_abs() == start + point::east );
            }
            key = south[index - enter.size()];
        } else if( events.strikes < 2 ) {
            REQUIRE( ++engage <= 12 );
            key = approach( player.pos_abs() + point::east );
        } else if( rest == 0 && player.pos_abs().x() > start.x() - 6 ) {
            REQUIRE( ++west <= 26 );
            key = 'W';
        } else if( rest++ < 8 ) {
            const char defend = adjacent_enemy();
            key = defend ? defend : '.';
        } else if( orders.arm == "hold-wait" && idle < 55 ) {
            ++idle;
            const char defend = adjacent_enemy();
            defensive_attacks += defend != 0;
            key = defend ? defend : '.';
        } else if( orders.arm == "hold" && posted < 3 && assistance < 55 ) {
            // Return to help the guards on foot. Only use nearby visible
            // monsters for bump attacks. No hostile is removed by the test.
            ++assistance;
            key = approach( start + point( -3, 0 ) );
        } else {
            return 0;
        }
        const auto dir = key == 'E' ? point::east : key == 'W' ? point::west :
                         key == 'S' ? point::south : key == 'N' ? point::north : point::zero;
        if( key != '.' && get_creature_tracker().creature_at<npc>( player.pos_bub() + dir ) ) {
            std::cout << "\nNPC_TRAIL blocked=" << player.pos_abs() + dir << " input=" << index
                      << " door=" << door << std::endl;
            ++blocked;
            REQUIRE( ++waits <= 2 );
            return '.';
        }
        waits = 0;
        closed = get_map().ter( get_map().get_bub( door ) ) == ter_str_id( "t_door_c" );
        if( index < enter.size() || ( index < enter.size() + south.size() && key != 'W' ) ) {
            ++index;
        }
        return key;
    }, [&]( char key ) {
        const auto pos = player.pos_abs();
        const auto delta = pos - start;
        if( key == 'W' && dead_end && !returned && pos == last_player ) {
            REQUIRE( closed );
            REQUIRE( get_map().ter( get_map().get_bub( door ) ) == ter_str_id( "t_door_o" ) );
            ++opened;
        }
        if( idle ) {
            CHECK( pos == last_player );
        }
        entered |= pos == door && !dead_end;
        dead_end |= delta.x() == 8 && delta.y() == 0;
        if( pos == door && dead_end ) {
            returned = true;
        }
        retreated |= contact && delta.x() <= -3 && delta.y() >= 5;
        int closest = 99;
        for( const monster &body : g->all_monsters() ) {
            closest = std::min( closest, rl_dist( body.pos_abs(), pos ) );
        }
        if( !contact && closest <= 1 ) {
            first_contact = ticks + 1;
            contact = true;
        }
        const int before_away = away;
        group_range = 0;
        std::cout << "\nNPC_TRAIL t=" << ++ticks << " key=" << key << " P=" << delta;
        for( const auto id : { events.gunner, events.knife } ) {
            npc *actor = g->find_npc( id );
            REQUIRE( actor );
            REQUIRE_FALSE( actor->is_dead() );
            REQUIRE( player.follower_ids.count( id ) );
            CHECK_FALSE( npc_tactics::current_assignment( *actor ) );
            const auto actual = actor->pos_abs();
            if( key == 'W' && !returned && pos.x() < last_player.x() &&
                previous.count( id ) && actual.x() > previous.at( id ).x() ) {
                ++counterflow;
            }
            previous[id] = actual;
            if( actual.x() > door.x() && std::abs( actual.y() - door.y() ) < 3 ) {
                inside.insert( id );
            }
            if( inside.count( id ) && actual.x() < door.x() ) {
                outside.insert( id );
            }
            const auto post = start + point( -1, id == events.gunner ? -1 : 1 );
            orders.check( *actor, post, id == events.gunner );
            if( orders.hold ) {
                const int offset = rl_dist( actual, post );
                std::cout << " guard=" << offset << "/" << actor->mem_combat.panic
                          << "/" << actor->mem_combat.repositioning
                          << "/" << actor->has_effect( efftype_id( "npc_run_away" ) );
                peak[id] = std::max( peak[id], offset );
                if( offset ) {
                    last_away[id] = ticks;
                    ++away;
                    if( displaced.insert( id ).second ) {
                        int pursuing = 99;
                        for( const monster &body : g->all_monsters() ) {
                            if( !body.is_dead() && actor->sees( get_map(), body ) &&
                                body.attitude_to( *actor ) == Creature::Attitude::HOSTILE ) {
                                const int distance = rl_dist( body.pos_abs(), *actor->get_guard_post() );
                                pursuing = std::min( pursuing, distance );
                            }
                        }
                        std::cout << " departure=" << id.get_value() << "/" << pursuing;
                        CHECK( pursuing <= 3 );
                    }
                }
            }
            if( id == events.gunner ) {
                // A holstered pistol has not fired its entire magazine.
                const auto guns = actor->items_with( [&]( const item &it ) {
                    return it.uid().get_value() == original_gun;
                } );
                REQUIRE( guns.size() == 1 );
                const auto wielded = actor->get_wielded_item();
                const bool ready = wielded && wielded->uid().get_value() == original_gun;
                stowed += !ready;
                const int now = guns.front()->ammo_remaining();
                if( now > ammo ) {
                    REQUIRE( ready );
                    REQUIRE( actor->get_wielded_item()->typeId() == pistol );
                    REQUIRE( actor->get_wielded_item()->magazine_current() );
                    const auto replacement = wielded->magazine_current()->uid().get_value();
                    CHECK( replacement != original_mag );
                    std::cout << " gun=" << original_gun << " magazine=" << original_mag
                              << "->" << replacement << " rounds=" << ammo << "->" << now;
                    CHECK( now == 15 );
                    reload_turn = ticks;
                }
                fired += std::max( 0, ammo - now );
                ammo = now;
            }
            group_range = std::max( group_range, rl_dist( actual, pos ) );
            std::cout << ( id == events.gunner ? " A=" : " S=" ) << actual - start
                      << "/" << actor->decisions_made() << "/" << actor->get_moves()
                      << "/" << actor->get_hp()
                      << "/" << ( actor->get_wielded_item() ? actor->get_wielded_item()->typeId().str() : "-" )
                      << "/" << actor->has_flag( json_character_flag( "GRAB" ) )
                      << "/" << ( actor->current_target() ? rl_dist( actual,
                              actor->current_target()->pos_abs() ) : -1 );
        }
        last_player = pos;
        posted = retreated && orders.hold && away == before_away ? posted + 1 : 0;
        farthest = std::max( farthest, group_range );
        separated += group_range > 6;
        if( !orders.hold && retreated && group_range <= 2 && !resumed ) {
            resumed = ticks;
        }
        for( const monster &body : g->all_monsters() ) {
            if( !body.is_dead() && rl_dist( body.pos_abs(), pos ) <= 16 && player.sees( get_map(), body ) ) {
                std::cout << " seen=" << body.pos_abs() - start;
            }
        }
        std::cout << " ammo=" << ammo << " near=" << closest << " melee=" << events.strikes
                  << "/" << events.melee << " shots=" << events.ranged << std::endl;
    } );
    std::cout << "\nNPC_STREET_PLAY arm=" << orders.arm << " turns=" << ticks << " entered=" << entered
              << " end=" << dead_end << " back=" << returned << " blocked=" << blocked
              << " contact=" << contact << " attacks=" << events.strikes << " fired=" << fired
              << " friend=" << events.friendly << " injury=" << hp - player.get_hp()
              << " retreat=" << retreated << " max_range=" << farthest << " separated=" << separated
              << " inside=" << inside.size() << " outside=" << outside.size()
              << " open=" << opened << " counterflow=" << counterflow
              << " knife=" << events.knife_attacks << " stowed=" << stowed
              << " contact_turn=" << first_contact << " idle=" << idle
              << " defend_inputs=" << defensive_attacks
              << " peak=" << peak[events.gunner] << "/" << peak[events.knife]
              << " last_away=" << last_away[events.gunner] << "/" << last_away[events.knife]
              << " reload=" << reload_turn << " displaced=" << displaced.size()
              << " rejoined=" << resumed << " away=" << away << " assist=" << assistance
              << " stable_post=" << posted << " final_range=" << group_range << std::endl;
    CHECK( entered );
    CHECK( dead_end );
    CHECK( returned );
    CHECK( contact );
    CHECK( events.strikes > 0 );
    CHECK( retreated );
    CHECK( events.friendly == 0 );
    CHECK( blocked == 0 );
    CHECK( opened <= 1 );
    CHECK( counterflow == 0 );
    if( orders.arm == "hold-fire" || orders.arm == "follow" ) {
        CHECK( events.knife_attacks > 0 );
    } else if( orders.arm == "stand-down" ) {
        CHECK( events.melee == 0 );
    }
    if( orders.arm == "follow-reload" ) {
        CHECK( reload_turn > 0 );
        CHECK( reload_turn < first_contact );
        CHECK( fired > 1 );
    }
    if( orders.arm == "follow" || orders.arm == "follow-reload" ) {
        CHECK( fired > 0 );
        CHECK( events.ranged > 0 );
    }
    if( !orders.hold ) {
        CHECK( inside.size() == 2 );
        CHECK( outside.size() == 2 );
        CHECK( resumed > 0 );
    } else {
        CHECK( displaced.size() == 2 );
        if( orders.arm == "hold-wait" ) {
            CHECK( idle == 55 );
            CHECK( assistance == 0 );
        }
        CHECK( posted >= 3 );
    }
    if( orders.no_guns ) {
        CHECK( fired == 0 );
        CHECK( events.ranged == 0 );
    }
    for( const auto id : { events.gunner, events.knife } ) {
        const npc *actor = g->find_npc( id );
        REQUIRE( actor );
        if( orders.hold ) {
            CHECK( actor->pos_abs() == actor->get_guard_post() );
        } else {
            CHECK( actor->is_following() );
            CHECK( rl_dist( actor->pos_abs(), player.pos_abs() ) <= actor->desired_follow_radius() );
        }
    }
}

// Optional read-back of a save made by the game executable. Resolve the
// original actors and positions from the export, never from their final tiles.
TEST_CASE( "Check the orders saved by a player in the shop",
           "[.][npc_shop_orders][saved_world_replay]" )
{
    const char *input = std::getenv( "CAOL_SHOP_START" );
    REQUIRE( input );
    std::istringstream export_row( input );
    std::string origin;
    int initial = 0;
    int gunner = 0;
    int knife = 0;
    REQUIRE( static_cast<bool>( export_row >> origin >> initial >> gunner >> knife ) );
    const auto start = tripoint_abs_ms::from_string( origin );
    const shop_orders orders;
    // A real player save can have pending NPC actions. Observe it before
    // running even the first do_turn of the resumed game.
    load_street_save();
    const int elapsed = to_turn<int>( calendar::turn ) - initial;
    REQUIRE( elapsed > 0 );
    const avatar &player = get_avatar();
    REQUIRE( player.follower_ids.size() == 2 );
    std::cout << "\nNPC_SHOP_ORDERS arm=" << orders.arm << " elapsed=" << elapsed
              << " player=" << player.pos_abs() - start << " hp=" << player.get_hp();
    for( const int raw : { gunner, knife } ) {
        const character_id id( raw );
        REQUIRE( player.follower_ids.count( id ) );
        const npc *actor = g->find_npc( id );
        REQUIRE( actor );
        REQUIRE_FALSE( actor->is_dead() );
        const auto post = start + point( -1, raw == gunner ? -1 : 1 );
        orders.check( *actor, post, raw == gunner );
        if( !orders.hold ) {
            CHECK( actor->is_following() );
        }
        std::cout << " id=" << raw << " at=" << actor->pos_abs() - start
                  << " hp=" << actor->get_hp()
                  << " weapon=" << ( actor->get_wielded_item() ? actor->get_wielded_item()->typeId().str() : "-" )
                  << " rounds=" << rounds( *actor )
                  << " guns=" << actor->rules.has_flag( ally_rule::use_guns )
                  << " forbid=" << actor->rules.has_flag( ally_rule::forbid_engage );
        if( orders.hold ) {
            std::cout << " post=" << post - start << " offset=" << rl_dist( actor->pos_abs(), post );
        }
    }
    std::cout << std::endl;
}
