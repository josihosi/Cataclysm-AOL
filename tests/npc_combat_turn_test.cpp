#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "avatar.h"
#include "bandit_live_world_probe.h"
#include "basecamp.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "creature_tracker.h"
#include "do_turn.h"
#include "event.h"
#include "game.h"
#include "game_constants.h"
#include "imgui/imgui.h"
#include "item.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "mapbuffer.h"
#include "monster.h"
#include "mtype.h"
#include "npc_combat.h"
#include "npc_combat_helpers.h"
#include "npc_combat_probe.h"
#include "npctalk.h"
#include "options_helpers.h"
#include "overmap.h"
#include "overmap_party_travel.h"
#include "overmapbuffer.h"
#include "rng.h"
#include "semantic_surface.h"
#include "talker.h"
#include "worldfactory.h"

static const efftype_id effect_npc_suspend( "npc_suspend" );

static const faction_id faction_hells_raiders( "hells_raiders" );

static const itype_id itype_knife_large( "knife_large" );
static const itype_id itype_usp_9mm( "usp_9mm" );

static const ter_str_id ter_t_door_glass_c( "t_door_glass_c" );
static const ter_str_id ter_t_reinforced_glass( "t_reinforced_glass" );
static const ter_str_id ter_t_wall( "t_wall" );

static const weather_type_id weather_sunny( "sunny" );

void lab_contact::notify( const cata::event &event, std::unique_ptr<talker>,
                          std::unique_ptr<talker> victim )
{
    if( ( event.type() == event_type::character_melee_attacks_character ||
          event.type() == event_type::character_melee_attacks_monster ) &&
        victim && victim->get_creature() == focus ) {
        attempts.insert( event.get<character_id>( "attacker" ) );
    }
}

void lab_prepare( npc &actor, const faction_id &faction, const itype_id &kit )
{
    const tripoint_abs_ms position = actor.pos_abs();
    clear_character( actor, true ); // also relocates the character
    actor.setpos( position, false );
    actor.set_fac( faction );
    actor.set_mission( NPC_MISSION_NULL );
    actor.goal = npc::no_goal_point;
    actor.guard_pos.reset();
    actor.clear_ai_guard_pos();
    actor.personality = npc_personality();
    actor.personality.bravery = 8;
    actor.op_of_u.fear = 0;
    actor.set_hunger( 0 );
    actor.set_thirst( 0 );
    actor.set_sleepiness( 0 );
    actor.set_all_parts_temp_conv( BODYTEMP_NORM );
    actor.set_all_parts_temp_cur( BODYTEMP_NORM );
    actor.rules.clear_flag( ally_rule::follow_close );
    actor.rules.clear_flag( ally_rule::forbid_engage );
    actor.set_wielded_item( item( kit ) );
    actor.recalc_sight_limits();
    REQUIRE( actor.get_fac_id() == faction );
    REQUIRE( actor.get_wielded_item() );
    REQUIRE( actor.get_wielded_item()->typeId() == kit );
}

void lab_refresh()
{
    map &here = get_map();
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
}

// Compare the roster in native iteration order between fresh processes.
// Keep observation outside the turn timer. Streaming the engine draws no RNG.
static void audit_turn( int turn, std::clock_t cpu, int humans, int zombies )
{
    std::ostringstream state;
    state << std::hexfloat << rng_get_engine();
    const auto actor_state = [&]( const Creature & actor ) {
        state << ' ' << actor.pos_bub() << '/' << actor.get_moves() << '/' << actor.get_hp();
    };
    actor_state( get_avatar() );
    int active = 0;
    int monsters = 0;
    for( const npc &actor : g->all_npcs() ) {
        ++active;
        state << " N" << actor.getID().get_value();
        actor_state( actor );
        state << '/' << actor.get_stamina() << '/' << static_cast<int>( actor.get_attitude() )
              << '/' << actor.get_ai_danger() << '/' << actor.danger_assessment();
        if( const Creature *target = actor.current_target() ) {
            state << "->" << target->pos_bub();
        }
    }
    for( const monster &mon : g->all_monsters() ) {
        ++monsters;
        state << ' ' << mon.type->id.str();
        actor_state( mon );
    }
    if( turn == 0 ) {
        REQUIRE( active == humans );
        REQUIRE( monsters == zombies );
    }
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::duration<double>( static_cast<double>( cpu ) / CLOCKS_PER_SEC ) );
    std::cout << "NPC_AUDIT " << turn << ' ' << ns.count() << ' ' << active << ' ' << monsters
              << ' ' << state.str() << '\n';
}

// One fresh test world per episode. No handler input or simulation shortcuts
// between waits. The first advancing turn is part of the sample.
static void load_combat_test_world()
{
    REQUIRE( world_generator->active_world );
    const std::string world = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world ) );
}

// Two street approaches to the same building. The six strangers have no
// party or operation. Only the two opposing sentries receive explicit orders.
// Keep this layout usable with the unmodified gameplay baseline as well.
static void prepare_street( const tripoint_bub_ms &center, std::vector<character_id> &ids,
                            std::vector<tripoint_abs_ms> &origins )
{
    map &here = get_map();
    get_avatar().set_mutation( trait_id( "DEBUG_CLOAK" ) );
    for( int y = -13; y <= 13; ++y ) {
        if( std::abs( y ) != 8 ) {
            here.ter_set( center + point( 2, y ), std::abs( y ) == 6 ?
                          ter_str_id( "t_window" ) : ter_t_wall );
        }
    }
    for( const int y : { -8, 8 } ) {
        const auto lane = center + point( 0, y );
        here.furn_set( lane + point( -6, 1 ), furn_str_id( "f_sandbag_half" ) );
        here.add_item_or_charges( lane + point( -8, 1 ), item::make_corpse( mtype_id( "mon_zombie" ) ) );
        for( const point &offset : { point( -9, 0 ), point( -9, -2 ), point( -11, 2 ), point( 5, 0 ) } ) {
            const auto p = lane + offset;
            const bool guard = offset.x > 0;
            npc &who = spawn_npc( p.xy(), "test_talker" );
            lab_prepare( who, guard ? faction_id( "your_followers" ) : faction_hells_raiders,
                         itype_knife_large );
            who.setpos( here, p );
            who.set_attitude( guard ? NPCATT_NULL : NPCATT_KILL );
            if( guard ) {
                talk_function::follow( who );
                talk_function::assign_guard( who );
                REQUIRE( who.is_guarding() );
            }
            if( offset.y != -2 ) {
                arm_shooter( who, itype_usp_9mm );
                who.rules.set_flag( ally_rule::use_guns );
                who.rules.clear_flag( ally_rule::use_silent );
                who.recoil = 0;
                REQUIRE( who.get_wielded_item()->ammo_remaining() > 0 );
            }
            who.rules.engagement = combat_engagement::ALL;
            who.rules.clear_flag( ally_rule::hold_the_line );
            who.set_moves( 0 );
            ids.push_back( who.getID() );
            origins.push_back( who.pos_abs() );
        }
        spawn_test_monster( "mon_zombie_brute", lane + point( -2, -2 ) );
        spawn_test_monster( "mon_zombie", lane + point( -1, 2 ) );
    }
    here.process_items();
}

TEST_CASE( "human combat on advancing game turns", "[.][npc_combat_turns]" )
{
    const char *layout = std::getenv( "CAOL_TURN_LAYOUT" );
    const char *population = std::getenv( "CAOL_TURN_NPCS" );
    REQUIRE( layout );
    REQUIRE( population );
    const int count = std::stoi( population );
    const bool quiet = std::string( layout ) == "post";
    const bool mixed = std::string( layout ) == "mixed";
    const bool block = std::string( layout ) == "block";
    const bool door = std::string( layout ) == "door";
    const bool contained = door || std::string( layout ) == "sealed";
    const bool lane = std::string( layout ) == "lane";
    const bool measure = std::getenv( "CAOL_COUNT_WORK" ) != nullptr;
    const bool audit = std::getenv( "CAOL_TURN_AUDIT" ) != nullptr;
    REQUIRE( ( quiet || mixed || block || contained || lane || std::string( layout ) == "contact" ) );
    REQUIRE( ( count == 1 || count == 8 || count == 32 ) );
    load_combat_test_world();
    override_option autosave( "AUTOSAVE", "false" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    scoped_weather_override sunny( weather_sunny );
    g->set_safe_mode( SAFE_MODE_OFF );
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &player = get_avatar();
    const tripoint_bub_ms center( 65, 65, 0 );
    player.setpos( here, center );
    lab_refresh();
    const time_point start = calendar::turn;
    if( g->new_game ) {
        player.pause();
        REQUIRE_FALSE( g->do_turn() );
        REQUIRE( calendar::turn == start );
    }
    rng_set_engine_seed( Catch::rngSeed() );
    std::vector<character_id> ids;
    std::vector<tripoint_abs_ms> origins;
    std::vector<tripoint_bub_ms> gates;
    std::vector<int> rounds;
    const auto seal = [&]( const tripoint_bub_ms & position ) {
        for( const tripoint_bub_ms &p : here.points_in_radius( position, 1 ) ) {
            if( p != position ) {
                here.ter_set( p, ter_t_reinforced_glass );
            }
        }
    };
    if( lane ) {
        // Every shooter has room to consider a step. No firing square has
        // a certain line through the glass around the identified opponent.
        seal( center );
    }
    if( block ) {
        REQUIRE( count == 8 );
        prepare_street( center, ids, origins );
    }
    // At most eight per side. The clear-contact arm ends before the
    // earliest normal knife strike. The mixed arm includes live attacks.
    for( int i = 0; !block && i < count; ++i ) {
        const int offset = 2 * ( i / 4 ) - 7;
        const point axis = i % 4 == 0 ? point::east : i % 4 == 1 ? point::west :
                           i % 4 == 2 ? point::north : point::south;
        const tripoint_bub_ms p = center + axis * 10 + point( axis.y,
                                  axis.x ) * ( count == 1 ? 0 : offset );
        npc &actor = spawn_npc( p.xy(), "test_talker" );
        lab_prepare( actor, faction_id( quiet ? "your_followers" : "hells_raiders" ),
                     itype_knife_large );
        actor.setpos( here, p );
        actor.set_attitude( quiet ? NPCATT_NULL : NPCATT_KILL );
        if( contained ) {
            seal( p );
            gates.push_back( p - axis );
        }
        if( lane ) {
            arm_shooter( actor, itype_usp_9mm );
            actor.rules.set_flag( ally_rule::use_guns );
            actor.rules.clear_flag( ally_rule::hold_the_line );
            actor.recoil = 0;
            REQUIRE( actor.get_wielded_item() );
            REQUIRE( actor.get_wielded_item()->gun_range( &actor ) >= rl_dist( p, center ) );
            rounds.push_back( actor.get_wielded_item()->ammo_remaining() );
            REQUIRE( rounds.back() > 0 );
        }
        if( quiet ) {
            actor.set_guard_pos( actor.pos_abs() );
            actor.set_mission( NPC_MISSION_GUARD );
        }
        ids.push_back( actor.getID() );
        origins.push_back( actor.pos_abs() );
        if( mixed ) {
            spawn_test_monster( "mon_zombie", p + axis * 3 );
            spawn_test_monster( "mon_zombie", p + axis * 5 );
        }
    }
    lab_refresh();
    for( const character_id &id : ids ) {
        npc *actor = g->find_npc( id );
        REQUIRE( actor );
        if( !block ) {
            REQUIRE( actor->sees( here, player ) );
            REQUIRE( actor->guaranteed_hostile() == !quiet );
        }
    }
    const int turns = block ? 36 : quiet ? 64 : door ? 24 : contained || lane ? 32 : mixed ? 12 : 8;
    if( audit ) {
        audit_turn( 0, 0, count, block ? 4 : mixed ? 2 * count : 0 );
    }
    for( int i = 1; i <= turns; ++i ) {
        if( block && i == 6 ) {
            const auto gate = center + point( 2, -8 );
            REQUIRE( g->is_empty( gate ) );
            here.ter_set( gate, ter_t_wall );
            lab_refresh();
        }
        if( block && i == 10 ) {
            for( const int y : { -8, 8 } ) {
                for( int dy = -3; dy <= 3; ++dy ) {
                    const auto p = center + point( 0, y + dy );
                    if( g->is_empty( p ) ) {
                        spawn_test_monster( "mon_zombie", p );
                    }
                }
            }
            lab_refresh();
        }
        if( door && i == 17 ) {
            for( const tripoint_bub_ms &p : gates ) {
                here.ter_set( p, ter_t_door_glass_c );
            }
        }
        npc_combat_probe::counts work;
        overmap_party_travel::route_search_counts travel;
        std::optional<overmap_party_travel::scoped_route_search_counter> strategic;
        if( measure ) {
            strategic.emplace( travel );
        }
        const npc_combat_probe::scope probe( measure ? &work : nullptr );
        std::optional<bandit_live_world_probe::session> events;
        if( measure && ( block || mixed ) ) {
            events.emplace( bandit_live_world_probe::collection_mode::transition_events );
        }
        const std::clock_t cpu = audit ? std::clock() : 0;
        const std::chrono::steady_clock::time_point before = std::chrono::steady_clock::now();
        if( player.get_moves() > 0 ) {
            player.pause();
        }
        const bool ended = g->do_turn();
        const auto elapsed = std::chrono::steady_clock::now() - before;
        if( audit ) {
            audit_turn( i, std::clock() - cpu, count, mixed ? 2 * count : 0 );
        }
        REQUIRE_FALSE( ended );
        REQUIRE( calendar::turn == start + i * 1_turns );
        REQUIRE( player.pos_bub() == center );
        int active = 0;
        int away = 0;
        int targeted = 0;
        for( size_t n = 0; n < ids.size(); ++n ) {
            if( const npc *actor = g->find_npc( ids[n] ) ) {
                REQUIRE( get_creature_tracker().creature_at<npc>( actor->pos_bub() ) == actor );
                REQUIRE_FALSE( actor->has_effect( effect_npc_suspend ) );
                ++active;
                away += actor->pos_abs() != origins[n];
                targeted += actor->current_target() != nullptr;
                if( lane ) {
                    REQUIRE( actor->get_wielded_item() );
                    CHECK( actor->get_wielded_item()->ammo_remaining() == rounds[n] );
                }
            }
        }
        if( events ) {
            REQUIRE( events->result().dropped_transition_events == 0 );
            for( const auto &e : events->result().transition_events ) {
                if( e.domain == "npc_tactics" ) {
                    std::cout << "NPC_TACTICS " << i << ' ' << e.transition << ' ' << e.work_reads << ' '
                              << e.work_callbacks << ' ' << e.reason << " members";
                    for( const auto id : e.actor_ids ) {
                        std::cout << ' ' << id;
                    }
                    std::cout << ' ' << e.absolute_position << '\n';
                }
            }
        }
        if( !mixed && !block ) {
            REQUIRE( active == count );
        }
        if( quiet ) {
            CHECK( away == 0 );
            CHECK( targeted == 0 );
        }
        if( ( contained && ( !door || i <= 16 ) ) || lane ) {
            CHECK( away == 0 );
        }
        if( door && i == turns ) {
            CHECK( away == count );
        }
        if( measure ) {
            CHECK( work.approach <= 8 );
            CHECK( work.positions <= 64 );
            CHECK( work.unpaid == 0 );
            if( lane && work.decisions ) {
                // Equipping the gun can consume the first turn before any
                // decision. Every funded shooter must still inspect its lane.
                CHECK( work.rays >= work.decisions );
            }
        }
        std::cout << "NPC_TURN " << i << ' '
                  << std::chrono::duration_cast<std::chrono::nanoseconds>( elapsed ).count()
                  << ' ' << active << ' ' << away << ' ' << targeted << ' ' << work.decisions
                  << ' ' << work.unpaid << ' ' << work.assessments << ' ' << work.contenders
                  << ' ' << work.attacks << ' ' << work.routes << ' ' << work.expanded
                  << ' ' << work.approach << ' ' << work.reused << ' ' << work.deferred
                  << ' ' << work.rays << ' ' << work.cells << ' ' << travel.searches
                  << ' ' << work.positions << ' ' << work.claims << ' ' << work.personal_routes
                  << ' ' << work.searches << '\n';
    }
}

TEST_CASE( "local danger competes with a guard post and a pending reply",
           "[npc_motor_observation]" )
{
    const std::string danger = GENERATE( "visible", "hidden", "later", "fire", "hidden_fire", "panic",
                                        "narcosis", "sedated", "suspended" );
    const bool pending = GENERATE( false, true );
    CAPTURE( danger, pending );
    override_option dialogue( "LLM_INTENT_ENABLE", pending ? "true" : "false" );
    scoped_weather_override sunny( weather_sunny );
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    const tripoint_bub_ms start( 60, 60, 0 );
    const auto source = start + point( 0, -2 );
    get_avatar().setpos( here, start + point( 5, 0 ) );
    npc &who = spawn_npc( start.xy(), "test_talker" );
    lab_prepare( who, faction_id( "your_followers" ), itype_knife_large );
    who.set_attitude( NPCATT_NULL );
    who.set_mission( NPC_MISSION_GUARD_ALLY );
    const auto post = who.pos_abs();
    who.set_guard_pos( post );
    who.set_llm_intent_response_pending( pending ); // no provider request
    const bool hidden = danger == "hidden" || danger == "hidden_fire";
    if( hidden ) {
        here.ter_set( start + point::north, ter_t_wall );
    }
    if( danger == "fire" || danger == "hidden_fire" ) {
        here.add_field( source, field_type_id( "fd_fire" ), 3 );
    } else if( danger == "panic" ) {
        who.add_effect( efftype_id( "npc_run_away" ), 5_turns );
    } else {
        item grenade( itype_id( "grenade_act" ) );
        grenade.active = true;
        grenade.countdown_point = calendar::turn + ( danger == "later" ? 1_hours : 3_turns );
        here.add_item_or_charges( source, grenade );
        here.update_submaps_with_active_items();
    }
    lab_refresh();
    REQUIRE( who.sees( here, source ) == !hidden );
    if( danger == "narcosis" ) {
        who.fall_asleep( 1_hours );
    }
    if( danger == "narcosis" || danger == "sedated" ) {
        who.add_effect( efftype_id( "narcosis" ), 1_hours );
    } else if( danger == "suspended" ) {
        who.add_effect( effect_npc_suspend, 1_hours );
    }
    const int initial_moves = danger == "suspended" || ( danger == "sedated" && pending ) ? 50 : -50;
    who.set_moves( initial_moves );
    npc_combat_probe::counts work;
    {
        const npc_combat_probe::scope probe( &work );
        calendar::turn += 1_turns;
        process_monsters_and_npcs_turn_for_test();
        if( danger == "sedated" ) {
            for( int i = 0; i < 3; ++i ) {
                CHECK( who.get_moves() == std::max( 0, initial_moves ) );
                calendar::turn += 1_turns;
                process_monsters_and_npcs_turn_for_test();
            }
            CHECK( who.has_effect( efftype_id( "narcosis" ) ) );
            CHECK( who.get_moves() == std::max( 0, initial_moves ) );
        }
    }
    who.set_llm_intent_response_pending( false );
    CAPTURE( who.pos_bub(), who.get_moves() );
    const bool incapacitated = danger == "narcosis" || danger == "sedated" || danger == "suspended";
    CHECK( work.decisions == ( incapacitated ? 0 : 1 ) );
    CHECK( work.assessments == work.decisions );
    CHECK( work.unpaid == 0 );
    CHECK( who.guard_pos == post );
    if( danger == "visible" || danger == "fire" ) {
        CHECK( who.in_harms_way() );
        CHECK( rl_dist( who.pos_bub(), source ) > rl_dist( start, source ) );
    } else if( danger == "panic" ) {
        CHECK( who.pos_bub() != start );
    } else {
        CHECK( who.pos_bub() == start );
        if( !incapacitated ) {
            CHECK_FALSE( who.in_harms_way() );
        }
    }
    if( danger == "sedated" ) {
        here.i_clear( source );
        who.remove_effect( efftype_id( "narcosis" ) );
        npc_combat_probe::counts resumed;
        const npc_combat_probe::scope probe( &resumed );
        calendar::turn += 1_turns;
        process_monsters_and_npcs_turn_for_test();
        CHECK( resumed.decisions > 0 );
        CHECK( resumed.unpaid == 0 );
        CHECK( who.guard_pos == post );
    }
}

TEST_CASE( "a loaded ordinary traveler outside two submaps still has one movement owner",
           "[.][npc_motor_distance]" )
{
    load_combat_test_world();
    override_option offline( "LLM_INTENT_ENABLE", "false" );
    override_option autosave( "AUTOSAVE", "false" );
    clear_map_without_vision();
    clear_avatar();
    // Finish on the noon boundary used by the other combat fixtures. Catch
    // resets calendar::turn between tests while the generated map survives.
    set_time( calendar::turn - time_past_midnight( calendar::turn ) + 12_hours - 1_turns );
    map &here = get_map();
    get_avatar().setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    g->set_safe_mode( SAFE_MODE_OFF );
    if( g->new_game ) {
        get_avatar().set_moves( 0 );
        REQUIRE_FALSE( g->do_turn() );
    }
    npc &who = spawn_npc( point_bub_ms( 92, 60 ), "test_talker" );
    lab_prepare( who, faction_id( "your_followers" ), itype_knife_large );
    const auto id = who.getID();
    const auto origin = who.pos_abs();
    const auto start = who.pos_abs_omt();
    const auto goal = start + point( 2, 0 );
    who.set_attitude( NPCATT_NULL );
    who.set_mission( NPC_MISSION_TRAVELLING );
    who.goal = goal;
    who.omt_path = { goal, start + point::east, start };
    who.set_moves( -50 );
    lab_refresh();
    REQUIRE( who.is_active() );
    REQUIRE( overmap_buffer.find_npc( id ).get() == &who );
    REQUIRE( rl_dist( origin, get_avatar().pos_abs() ) > SEEX * 2 );
    const int before = who.decisions_made();
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    REQUIRE( calendar::once_every( time_between_npc_OM_moves ) );
    CAPTURE( origin, who.pos_abs(), who.get_moves(), who.goal );
    CHECK( who.decisions_made() == before + 1 );
    CHECK( who.get_moves() <= 0 );
    CHECK( rl_dist( origin, who.pos_abs() ) == 1 );
    CHECK( who.pos_abs_omt() == start );
    CHECK( who.goal == goal );
    CHECK( get_creature_tracker().creature_at<npc>( who.pos_bub() ) == &who );
    const auto paid_position = who.pos_abs();
    const int balance = who.get_moves();
    const time_point due = calendar::turn;
    load_combat_test_world();
    REQUIRE( g->new_game );
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    REQUIRE( calendar::turn == due );
    const npc *restored = g->find_npc( id );
    REQUIRE( restored );
    CHECK( restored->is_active() );
    CHECK( restored->pos_abs() == paid_position );
    CHECK( restored->get_moves() == balance );
    CHECK( restored->goal == goal );
    CHECK( overmap_buffer.find_npc( id ).get() == restored );
}

// Feed the real menu, preview and confirmation. There is no travel order until
// the follower accepts the route calculated by talk_function::goto_location.
static void choose_follower_destination( npc &who, const std::string &label )
{
    const bool own_context = !ImGui::GetCurrentContext();
    if( own_context ) {
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2( 800, 600 );
        io.Fonts->AddFontDefault();
        io.Fonts->Build();
        ImGui::NewFrame();
    }
    on_out_of_scope close( [&]() {
        if( own_context ) {
            ImGui::EndFrame();
            ImGui::DestroyContext();
        }
    } );
    semantic_surface_manager manager( "follower-order" );
    semantic_surface_manager_session session( manager );
    int step = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & d ) {
        const std::string action = step == 0 ? "menu.choose" : step == 1 ? "overmap.close" :
                                   "prompt.choose";
        const std::string target = step == 0 ? label : step == 1 ? "" : "YES";
        CAPTURE( step, d.kind, target );
        REQUIRE( step < 3 );
        const auto choice = std::find_if( d.valid_actions.begin(), d.valid_actions.end(),
        [&]( const auto & a ) {
            return a.id == action && a.enabled && a.label.find( target ) == 0;
        } );
        REQUIRE( choice != d.valid_actions.end() );
        ++step;
        REQUIRE( manager.submit_request( { d.run_id, d.surface_id, d.frame_id, std::to_string( step ),
                                           action, choice->stable_id, {} } ) );
    } );
    talk_function::goto_location( who );
    REQUIRE( step == 3 );
}

TEST_CASE( "a follower can walk out of a stationary player's map and finish the order",
           "[.][npc_motor_departure]" )
{
    const bool camp = GENERATE( false, true );
    CAPTURE( camp );
    load_combat_test_world();
    override_option offline( "LLM_INTENT_ENABLE", "false" );
    override_option autosave( "AUTOSAVE", "false" );
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    const auto due = calendar::turn;
    set_time( due - 120_turns );
    map &here = get_map();
    avatar &player = get_avatar();
    player.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto station = player.pos_abs();
    g->set_safe_mode( SAFE_MODE_OFF );
    player.set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    // The map is an odd number of submaps wide. Use the edge that ends
    // on an OMT boundary, even after another fixture shifted the map.
    const bool east = here.get_abs_sub().x() % 2 != 0;
    const point direction = east ? point::east : point::west;
    const auto start = here.get_abs( tripoint_bub_ms( east ? MAPSIZE_X - 1 : 0, 65, 0 ) );
    const auto first = project_to<coords::omt>( start );
    const tripoint_abs_ms edge( start.x(), project_to<coords::ms>( first ).y() + SEEY, 0 );
    const auto approach = here.get_bub( edge );
    here.ter_set( approach - direction, ter_str_id( "t_floor" ) );
    here.ter_set( approach, ter_str_id( "t_floor" ) );
    const auto landing = edge + direction;
    const auto outside = project_to<coords::omt>( landing );
    // One order ends on the landing. The camp is beyond the usual 40-OMT
    // nearby search, so reaching it also requires continuing remote service.
    const int legs = camp ? 40 : 0;
    const auto goal = outside + direction * legs;
    for( auto p = player.pos_abs_omt(); p != goal + direction; p += direction ) {
        overmap_buffer.ter_set( p, oter_id( "road_ew" ) );
        overmap_buffer.set_seen( p, om_vision_level::full );
    }
    if( camp ) {
        overmap_buffer.add_camp( basecamp( "Outpost", goal ) );
        player.camps.insert( goal );
    } else {
        player.omt_path = overmap_buffer.get_travel_path( player.pos_abs_omt(), goal,
            overmap_path_params::for_player() ).points;
        REQUIRE_FALSE( player.omt_path.empty() );
    }
    npc &who = spawn_npc( player.pos_bub().xy() + direction, "test_talker" );
    lab_prepare( who, faction_id( "your_followers" ), itype_knife_large );
    talk_function::follow( who );
    who.set_moves( 0 );
    const auto id = who.getID();
    lab_refresh();
    choose_follower_destination( who, camp ? "Outpost" : "My destination" );
    REQUIRE( who.is_travelling() );
    REQUIRE( who.goal == goal );
    REQUIRE_FALSE( who.omt_path.empty() );
    REQUIRE( who.omt_path.front() == goal );
    const auto wait = [&]() {
        player.set_moves( 0 );
        REQUIRE_FALSE( g->do_turn() );
        REQUIRE( player.pos_abs() == station );
        REQUIRE( overmap_buffer.find_npc( id ).get() == &who );
    };
    while( who.pos_abs() != edge && calendar::turn < due - 3_turns ) {
        wait();
        REQUIRE( who.is_active() );
    }
    CAPTURE( edge, who.pos_abs(), who.get_moves(), who.omt_path );
    REQUIRE( who.pos_abs() == edge );
    const auto destination_sm = project_to<coords::sm>( landing );
    if( !MAPBUFFER.lookup_submap_existing( destination_sm ) ) {
        wait();
        REQUIRE( who.pos_abs() == edge );
        REQUIRE( MAPBUFFER.lookup_submap_cached( destination_sm ) );
    }
    tinymap beyond;
    beyond.load( outside, false );
    map &terrain = *beyond.cast_to_map();
    const auto gate = terrain.get_bub( landing );
    for( int y = -1; y <= 1; ++y ) {
        terrain.furn_set( gate + point( 0, y ), furn_str_id::NULL_ID() );
        terrain.ter_set( gate + point( 0, y ), ter_t_wall );
    }
    while( calendar::turn < due - 1_turns ) {
        wait();
        REQUIRE( who.is_active() );
        REQUIRE( who.goal == goal );
    }
    REQUIRE( who.pos_abs() == edge );
    terrain.ter_set( gate, ter_str_id( "t_floor" ) );
    const int decisions = who.decisions_made();
    const int funded = who.get_moves() + who.get_speed();
    const int cost = who.run_cost( here.combined_movecost( approach - direction, approach ), false );
    REQUIRE( funded > 0 );
    wait();
    REQUIRE( calendar::once_every( time_between_npc_OM_moves ) );
    REQUIRE( who.pos_abs() == landing );
    CHECK( who.get_moves() == funded - cost );
    CHECK( who.decisions_made() == decisions + 1 );
    CHECK_FALSE( who.is_active() );
    CHECK( who.is_travelling() == camp );
    int stored = 0;
    overmap_buffer.foreach_npc( [&]( const npc & body ) {
        stored += body.getID() == id;
    } );
    CHECK( stored == 1 );
    for( const npc &local : g->all_npcs() ) {
        CHECK( local.getID() != id );
    }
    for( int i = 1; i <= legs; ++i ) {
        CAPTURE( i, goal );
        REQUIRE( who.goal == goal );
        set_time( due + i * time_between_npc_OM_moves - 1_turns );
        wait();
        REQUIRE( who.pos_abs_omt() == outside + direction * i );
        CHECK_FALSE( who.is_active() );
    }
    CHECK( who.is_guarding() );
    CHECK( who.guard_pos == who.pos_abs() );
    CHECK( who.omt_path.empty() );
    // The next generated order uses this landing in the same world.
    g->remove_npc_follower( id );
    overmap_buffer.remove_npc( id );
    if( camp ) {
        player.camps.erase( goal );
        overmap_buffer.remove_camp( goal.xy() );
    }
}

static npc &prepare_pulp_worker( bool save_on_tick = false )
{
    load_combat_test_world();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    if( save_on_tick ) {
        set_time( calendar::turn - 3_turns );
    }
    map &here = get_map();
    const tripoint_bub_ms work( 65, 65, 0 );
    get_avatar().setpos( here, work + point::south );
    get_avatar().set_moves( 0 );
    g->set_safe_mode( SAFE_MODE_OFF );
    REQUIRE( g->new_game );
    REQUIRE_FALSE( g->do_turn() );
    npc &worker = spawn_npc( work.xy(), "test_talker" );
    lab_prepare( worker, faction_id( "your_followers" ), itype_knife_large );
    talk_function::follow( worker );
    worker.rules.set_flag( ally_rule::allow_pulp );
    worker.set_moves( 0 );
    here.add_item_or_charges( work, item::make_corpse( mtype_id( "mon_zombie" ) ) );
    here.process_items();
    lab_refresh();
    return worker;
}

TEST_CASE( "a throttled body interval cannot pay for the same local activity twice",
           "[.][npc_motor_activity_reload]" )
{
    override_option offline( "LLM_INTENT_ENABLE", "false" );
    override_option autosave( "AUTOSAVE", "false" );
    npc &worker = prepare_pulp_worker();
    const auto id = worker.getID();
    const auto start = calendar::turn;
    for( int i = 0; i < 2; ++i ) {
        get_avatar().set_moves( 0 );
        REQUIRE_FALSE( g->do_turn() );
    }
    REQUIRE( calendar::turn == start + 2_turns );
    REQUIRE( worker.get_last_updated() == start );
    REQUIRE( worker.activity.id() == activity_id( "ACT_PULP" ) );
    const int moves = worker.get_moves();
    const int stamina = worker.get_stamina();
    const auto position = worker.pos_abs();
    const efftype_id stunned( "stunned" );
    worker.add_effect( stunned, 10_turns );
    load_combat_test_world();
    npc *restored = g->find_npc( id );
    REQUIRE( restored );
    REQUIRE( restored->is_active() );
    CHECK( restored->get_last_updated() == start );
    CHECK( restored->get_moves() == moves );
    CHECK( restored->get_stamina() == stamina );
    CHECK( restored->get_effect_dur( stunned ) == 10_turns );
    CHECK( restored->activity.id() == activity_id( "ACT_PULP" ) );
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    CHECK( calendar::turn == start + 2_turns );
    CHECK( restored->get_moves() == moves );
    CHECK( restored->pos_abs() == position );

    // A copy admitted late must still receive the three genuinely inactive
    // seconds. An ordinary release settles the local part before departure.
    const bool release = GENERATE( true, false );
    CAPTURE( release );
    if( release ) {
        restored->on_unload();
    }
    g->remove_npc( id );
    calendar::turn += 3_turns;
    g->load_npcs();
    restored = g->find_npc( id );
    REQUIRE( restored );
    CHECK( restored->get_last_updated() == calendar::turn );
    CHECK( restored->get_moves() == moves + to_moves<int>( 3_turns ) );
    CHECK( restored->get_effect_dur( stunned ) == 7_turns );
    CHECK( restored->pos_abs() == position );
    g->reload_npcs();
    REQUIRE( g->find_npc( id ) );
    CHECK( g->find_npc( id )->get_moves() == moves + to_moves<int>( 3_turns ) );
}

// Drive handle_action after the clock advances and before monmove. Quicksave
// returns to input in the same turn. Save and quit needs a confirmation.
static void run_player_turn( const std::string &action = "world.pause",
                             const std::function<void()> &at_input = {} )
{
    const auto set_variable = []( const char *name, const char *value ) {
#if defined(_WIN32)
        return _putenv_s( name, value ? value : "" );
#else
        return value ? setenv( name, value, 1 ) : unsetenv( name );
#endif
    };
    std::map<std::string, std::optional<std::string>> old;
    on_out_of_scope restore( [&]() {
        for( const auto &[key, value] : old ) {
            set_variable( key.c_str(), value ? value->c_str() : nullptr );
        }
    } );
    const auto bind = [&]( const char *key, const char *replacement ) {
        const char *value = std::getenv( key );
        old[key] = value ? std::optional<std::string>( value ) : std::nullopt;
        REQUIRE( set_variable( key, replacement ) == 0 );
    };
    bind( "OPENCLAW_HARNESS_RUN_ID", "npc-save" );
    bind( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", "npc-save" );
    bind( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", nullptr );
    semantic_surface_manager &manager = openclaw_harness_semantic_surface_manager();
    on_out_of_scope clear_observer( [&]() {
        manager.set_descriptor_observer( {} );
    } );
    const bool quit = action == "world.save_quit";
    int inputs = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & d ) {
        ++inputs;
        REQUIRE( inputs <= 2 );
        if( quit && inputs == 2 ) {
            REQUIRE( d.kind == "prompt" );
            const auto yes = std::find_if( d.valid_actions.begin(), d.valid_actions.end(),
            []( const auto & a ) {
                return a.enabled && a.id == "prompt.choose" && a.label == "YES";
            } );
            REQUIRE( yes != d.valid_actions.end() );
            REQUIRE( manager.submit_request( { d.run_id, d.surface_id, d.frame_id, d.frame_id,
                                               yes->id, yes->stable_id, {} } ) );
            return;
        }
        REQUIRE( d.kind == "world" );
        if( inputs == 1 && at_input ) {
            at_input();
        }
        REQUIRE( manager.submit_request( { d.run_id, d.surface_id, d.frame_id, d.frame_id,
                                           inputs == 1 ? action : "world.pause", "", {} } ) );
    } );
    REQUIRE( get_avatar().get_moves() > 0 );
    REQUIRE( g->do_turn() == quit );
    CHECK( inputs == ( quit || action == "world.quicksave" ? 2 : 1 ) );
}

TEST_CASE( "Passing a follower on the first input after save and quit",
           "[.][npc_follow_pass_reload]" )
{
    const int dx = GENERATE( -1, 1 );
    const bool in_lane = GENERATE( false, true );
    CAPTURE( dx, in_lane );
    override_option offline( "LLM_INTENT_ENABLE", "false" );
    override_option autosave( "AUTOSAVE", "false" );
    load_combat_test_world();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    const tripoint_bub_ms start( 65, 65, 0 );
    get_avatar().setpos( get_map(), start );
    get_avatar().set_moves( 0 );
    g->set_safe_mode( SAFE_MODE_OFF );
    REQUIRE( g->new_game );
    REQUIRE_FALSE( g->do_turn() );
    const auto origin = get_avatar().pos_abs();
    // Either already beside the passing lane, or directly in the way
    // of the second step. In the latter case the follower must still yield.
    const point offset = in_lane ? point( dx * 2, 0 ) : point( dx, -dx );
    npc &follower = spawn_npc( start.xy() + offset, "test_talker" );
    lab_prepare( follower, faction_id( "your_followers" ), itype_knife_large );
    talk_function::follow( follower );
    follower.rules.set_flag( ally_rule::follow_close );
    follower.rules.set_flag( ally_rule::follow_distance_2 );
    follower.set_moves( 0 );
    const auto id = follower.getID();
    lab_refresh();
    const std::string world = world_generator->active_world->world_name;
    run_player_turn( "world.save_quit" );
    const auto saved = calendar::turn;
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world ) );
    REQUIRE( g->new_game );
    REQUIRE( calendar::turn == saved );
    g->set_safe_mode( SAFE_MODE_OFF );
    const npc *actor = g->find_npc( id );
    REQUIRE( actor );
    REQUIRE( actor->pos_abs() == origin + offset );
    const int before = actor->decisions_made();
    const std::string step = dx < 0 ? "world.move.west" : "world.move.east";
    run_player_turn( step );
    REQUIRE( calendar::turn == saved );
    REQUIRE( get_avatar().pos_abs() == origin + point( dx, 0 ) );
    CHECK( actor->decisions_made() == before + 1 );
    CHECK( actor->get_moves() <= 0 );
    CHECK( actor->is_following() );
    if( in_lane ) {
        REQUIRE( actor->pos_abs().x() == origin.x() + dx * 2 );
        REQUIRE( std::abs( actor->pos_abs().y() - origin.y() ) == 1 );
    } else {
        CHECK( actor->pos_abs() == origin + offset );
    }
    run_player_turn( step );
    CHECK( get_avatar().pos_abs() == origin + point( 2 * dx, 0 ) );
}

TEST_CASE( "saving during player input resumes exactly the unfinished follower turn",
           "[.][npc_motor_input_reload]" )
{
    const int speed = GENERATE( 100, 75 );
    const bool scheduled = speed == 100 && GENERATE( false, true );
    CAPTURE( speed, scheduled );
    override_option offline( "LLM_INTENT_ENABLE", "false" );
    override_option autosave( "AUTOSAVE", "false" );
    npc &worker = prepare_pulp_worker( scheduled );
    worker.set_speed_base( speed );
    const auto id = worker.getID();
    const auto work = worker.pos_bub();
    const auto uid = get_map().i_at( work ).only_item().uid().get_value();
    const auto start = calendar::turn;
    run_player_turn();
    run_player_turn();
    REQUIRE( worker.activity.id() == activity_id( "ACT_PULP" ) );
    REQUIRE( worker.get_speed() == speed );
    const efftype_id stunned( "stunned" );
    worker.add_effect( stunned, 10_turns );

    // The same save also contains a body awaiting admission. Its one
    // genuinely inactive second still counts toward effects and movement.
    npc &away = spawn_npc( point_bub_ms( 24, 24 ), "test_talker" );
    const auto away_id = away.getID();
    away.set_destination( { away.pos_bub() + point::east } );
    away.set_moves( 0 );
    away.add_effect( stunned, 10_turns );
    away.on_unload();
    g->remove_npc( away_id );
    REQUIRE( away.get_last_updated() == calendar::turn );
    struct state {
        int moves;
        int stamina;
        time_duration stun;
        int damage;
        time_point updated;
    };
    const auto observe = [&]() {
        const npc *actor = g->find_npc( id );
        REQUIRE( actor );
        REQUIRE( actor->is_active() );
        REQUIRE( actor->activity.id() == activity_id( "ACT_PULP" ) );
        CHECK( actor->get_speed() == speed );
        const map_stack pile = get_map().i_at( work );
        const auto corpse = std::find_if( pile.begin(), pile.end(), [&]( const item & it ) {
            return it.is_corpse() && it.uid().get_value() == uid;
        } );
        REQUIRE( corpse != pile.end() );
        return state{ actor->get_moves(), actor->get_stamina(), actor->get_effect_dur( stunned ),
                      corpse->damage(), actor->get_last_updated() };
    };
    const auto compare = [&]( const state & expected ) {
        const auto actual = observe();
        CAPTURE( calendar::turn );
        CHECK( actual.moves == expected.moves );
        CHECK( actual.stamina == expected.stamina );
        CHECK( actual.stun == expected.stun );
        CHECK( actual.damage == expected.damage );
        CHECK( actual.updated == expected.updated );
    };
    // 75 moves cannot pay off this debt in one turn. A flat 100-move
    // grant would instead allow an immediate stroke.
    if( speed == 75 ) {
        worker.set_moves( -80 );
    }
    std::optional<state> saved;
    REQUIRE( g->get_moves_since_last_save() > 0 );
    {
        // The scheduled save precedes input on a body and travel tick.
        override_option automatic( "AUTOSAVE", scheduled ? "true" : "false" );
        override_option interval( "AUTOSAVE_TURNS", "300" );
        override_option minimum( "AUTOSAVE_MINUTES", "0" );
        run_player_turn( scheduled ? "world.pause" : "world.quicksave", [&]() {
            REQUIRE( calendar::turn == start + 3_turns );
            REQUIRE_FALSE( away.is_active() );
            if( scheduled ) {
                REQUIRE( g->last_confirmed_save_turn() == to_turn<int>( calendar::turn ) );
            }
            saved = observe();
        } );
    }
    REQUIRE( saved );
    CHECK( saved->updated == start );
    const auto time = calendar::turn;
    REQUIRE( time == start + 3_turns );
    REQUIRE( g->last_confirmed_save_turn() == to_turn<int>( time ) );
    const auto uninterrupted = observe();
    CHECK( uninterrupted.updated == ( scheduled ? time : start ) );
    run_player_turn();
    const auto next = observe();
    CHECK( uninterrupted.stun == 9_turns );
    CHECK( next.stun == 8_turns );
    if( speed == 75 ) {
        CHECK( uninterrupted.moves == -5 );
        CHECK( uninterrupted.damage == saved->damage );
    } else {
        CHECK( uninterrupted.damage > saved->damage );
        if( !scheduled ) {
            CHECK( uninterrupted.stamina < saved->stamina );
        }
    }
    CHECK( next.damage > uninterrupted.damage );

    const std::string world = world_generator->active_world->world_name;
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world ) );
    REQUIRE( g->new_game );
    REQUIRE( calendar::turn == time );
    compare( *saved );
    const npc *admitted = g->find_npc( away_id );
    REQUIRE( admitted );
    REQUIRE( admitted->is_active() );
    CHECK( admitted->get_moves() == to_moves<int>( 1_turns ) );
    CHECK( admitted->get_effect_dur( stunned ) == 9_turns );
    // Saving again from the restored prompt must retain the pending motor
    // without converting the worker's debt into inactive time.
    if( speed == 75 ) {
        run_player_turn( "world.save_quit" );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world ) );
        REQUIRE( calendar::turn == time );
        compare( *saved );
    }
    run_player_turn();
    REQUIRE( calendar::turn == time );
    compare( uninterrupted );
    admitted = g->find_npc( away_id );
    REQUIRE( admitted );
    CHECK( admitted->get_moves() == to_moves<int>( 1_turns ) );
    CHECK( admitted->get_effect_dur( stunned ) == 9_turns );
    run_player_turn();
    REQUIRE( calendar::turn == time + 1_turns );
    compare( next );
}

TEST_CASE( "Restoring the local roster does not also grant an NPC turn",
           "[.][npc_combat_reload]" )
{
    override_option offline( "LLM_INTENT_ENABLE", "false" );
    override_option autosave( "AUTOSAVE", "false" );
    REQUIRE( world_generator->active_world );
    const std::string world = world_generator->active_world->world_name;
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    get_avatar().setpos( get_map(), tripoint_bub_ms( 64, 60, 0 ) );
    npc &who = spawn_npc( point_bub_ms( 60, 60 ), "test_talker" );
    lab_prepare( who, faction_hells_raiders, itype_knife_large );
    who.set_attitude( NPCATT_KILL );
    who.set_moves( 135 );
    who.set_stamina( 7600 );
    const tripoint_abs_ms origin = who.pos_abs();
    const character_id id = who.getID();
    const time_point saved = calendar::turn;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world ) );
    g->set_safe_mode( SAFE_MODE_OFF );
    REQUIRE( g->new_game );
    npc *actor = g->find_npc( id );
    REQUIRE( actor );
    REQUIRE( actor->is_active() );
    REQUIRE( actor->pos_abs() == origin );
    REQUIRE( actor->get_stamina() == 7600 );
    const int moves = actor->get_moves();
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    CHECK( calendar::turn == saved );
    CHECK( actor->pos_abs() == origin );
    CHECK( actor->get_moves() == moves );
    CHECK( actor->get_stamina() == 7600 );
    CHECK( work.decisions == 0 );
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    CHECK( calendar::turn == saved + 1_turns );
    CHECK( work.assessments == work.decisions );
    CHECK( work.unpaid == 0 );
    CHECK( actor->get_moves() <= 0 );
    CHECK( work.decisions > 1 );
    CHECK( actor->pos_abs() != origin );
    CHECK( actor->get_stamina() < 7600 );
}

TEST_CASE( "Reload during a local search cannot restart the search or reveal the subject",
           "[.][npc_combat_memory_reload]" )
{
    const bool reload = std::getenv( "CAOL_NO_RELOAD" ) == nullptr;
    CAPTURE( reload );
    override_option offline( "LLM_INTENT_ENABLE", "false" );
    override_option autosave( "AUTOSAVE", "false" );
    scoped_weather_override sunny( weather_sunny );
    REQUIRE( world_generator->active_world );
    const std::string world = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world ) );
    g->set_safe_mode( SAFE_MODE_OFF );
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    const tripoint_bub_ms start( 60, 60, 0 );
    get_avatar().setpos( here, start + point( 9, 0 ) );
    lab_refresh();
    if( g->new_game ) {
        get_avatar().set_moves( 0 );
        REQUIRE_FALSE( g->do_turn() );
    }
    npc &who = spawn_npc( start.xy(), "test_talker" );
    lab_prepare( who, faction_hells_raiders, itype_knife_large );
    who.set_attitude( NPCATT_KILL );
    lab_refresh();
    const character_id id = who.getID();
    const tripoint_abs_ms last = get_avatar().pos_abs();
    who.set_moves( 100 );
    who.move();
    REQUIRE( who.current_target() == &get_avatar() );
    for( int y = -10; y <= 10; ++y ) {
        here.ter_set( start + point( 6, y ), ter_t_wall );
    }
    get_avatar().setpos( here, start + point( 9, -4 ) );
    lab_refresh();
    calendar::turn += 1_turns;
    who.set_moves( 100 );
    who.move();
    REQUIRE_FALSE( who.current_target() );
    REQUIRE( who.local_combat );
    REQUIRE( who.local_combat->seen );
    REQUIRE( who.local_combat->seen->checks == 1 );
    REQUIRE( who.local_combat->seen->where == last );
    who.set_moves( 0 );
    const time_point saved = calendar::turn;
    const tripoint_abs_ms position = who.pos_abs();
    if( reload ) {
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world ) );
    }
    g->set_safe_mode( SAFE_MODE_OFF );
    npc *actor = g->find_npc( id );
    REQUIRE( actor );
    REQUIRE( actor->pos_abs() == position );
    REQUIRE( actor->path.empty() );
    REQUIRE_FALSE( actor->current_target() );
    CHECK( bool( actor->local_combat && actor->local_combat->seen ) );
    if( actor->local_combat && actor->local_combat->seen ) {
        CHECK( actor->local_combat->seen->where == last );
        CHECK( actor->local_combat->seen->checks == 1 );
        CHECK( actor->local_combat->seen->when == saved - 1_turns );
    }
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    if( g->new_game ) {
        get_avatar().set_moves( 0 );
        REQUIRE_FALSE( g->do_turn() );
    }
    REQUIRE( calendar::turn == saved );
    REQUIRE( work.decisions == 0 );
    CAPTURE( actor->get_attitude(), actor->mission, actor->has_ai_sound_alerts(),
             actor->get_moves(), actor->sees( get_map(), get_avatar() ),
             npc_local_combat::independent( *actor ), actor->path.size(),
             actor->sees( get_map(), get_map().get_bub( last ) ) );
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    CAPTURE( work.decisions, work.searches, actor->pos_abs(), actor->goal,
             actor->get_attitude(), actor->mission, actor->has_ai_sound_alerts(),
             actor->get_moves(), actor->get_committed_goal(), actor->path.size(),
             npc_local_combat::independent( *actor ), bool( actor->local_combat ),
             bool( actor->local_combat && actor->local_combat->seen ) );
    CHECK( work.searches == 1 );
    CHECK_FALSE( actor->current_target() );
    CHECK( actor->pos_abs().x() > position.x() );
    CHECK_FALSE( actor->has_omt_destination() );
    get_avatar().set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    CHECK( work.searches == 1 );
}
