#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "bandit_live_world.h"
#include "bandit_live_world_probe.h"
#include "calendar.h"
#include "cata_catch.h"
#include "creature_tracker.h"
#include "do_turn.h"
#include "event.h"
#include "event_bus.h"
#include "flag.h"
#include "game.h"
#include "horde_entity.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "mapbuffer.h"
#include "migo_population_native.h"
#include "monster.h"
#include "mtype.h"
#include "npc_combat_helpers.h"
#include "npc_combat_probe.h"
#include "npc_fire_control.h"
#include "npc_tactics.h"
#include "npc_turn_helpers.h"
#include "npctalk.h"
#include "options_helpers.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "projectile_obstacle.h"
#include "rng.h"
#include "submap.h"
#include "talker.h"
#include "vpart_position.h"
#include "worldfactory.h"

#if defined(TILES)
#include "main_menu.h"
#include "messages.h"
#endif

namespace
{
constexpr tripoint_bub_ms junction( 65, 65, 0 );
const itype_id pistol( "usp_9mm" );
const mtype_id zombie( "mon_zombie" );
const activity_id pulp( "ACT_PULP" );
const furn_str_id bags( "f_sandbag_half" );
const ter_str_id wall( "t_wall" );
const faction_id bandits( "hells_raiders" );

std::string city_arm( const char *fallback )
{
    const char *selected = std::getenv( "CAOL_CITY_VARIANT" );
    return selected ? selected : fallback;
}

// As in npc_combat_turn_test, set up the game mode once. No test-side clock
// increments, NPC moves, activity ticks or strategic callbacks in measurement.
struct city_scene {
    override_option autosave{ "AUTOSAVE", "false" };
    override_option offline{ "LLM_INTENT_ENABLE", "false" };
    scoped_weather_override sunny{ weather_type_id( "sunny" ) };
    int turns = 0;
    int decisions = 0;

    static void load_world() {
        REQUIRE( world_generator->active_world );
        const auto name = world_generator->active_world->world_name;
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( name ) );
        g->set_safe_mode( SAFE_MODE_OFF );
    }

    static void setup_turn() {
        REQUIRE( g->new_game );
        const auto now = calendar::turn;
        npc_combat_probe::counts work;
        const npc_combat_probe::scope probe( &work );
        get_avatar().set_moves( 0 );
        REQUIRE_FALSE( g->do_turn() );
        REQUIRE( calendar::turn == now );
        REQUIRE( work.decisions == 0 );
    }

    explicit city_scene( bool cloak = true ) {
        load_world();
        clear_map_without_vision();
        clear_avatar();
        set_time_to_day();
        get_avatar().setpos( get_map(), junction + point( 0, 4 ) );
        if( cloak ) {
            get_avatar().set_mutation( trait_id( "DEBUG_CLOAK" ) );
        }
        lab_refresh();
        setup_turn();
        rng_set_engine_seed( Catch::rngSeed() );
    }

    void advance() {
        const auto before = calendar::turn;
        const auto player = get_avatar().pos_abs();
        npc_combat_probe::counts work;
        const npc_combat_probe::scope probe( &work );
        if( get_avatar().get_moves() > 0 ) {
            get_avatar().pause();
        }
        REQUIRE_FALSE( g->do_turn() );
        REQUIRE( calendar::turn == before + 1_turns );
        REQUIRE( get_avatar().pos_abs() == player );
        REQUIRE( work.unpaid == 0 );
        ++turns;
        decisions += work.decisions;
    }
};

npc &resident( const tripoint_bub_ms &p, const faction_id &faction, bool armed )
{
    npc &who = spawn_npc( p.xy(), "test_talker" );
    lab_prepare( who, faction, itype_id( "knife_large" ) );
    who.setpos( get_map(), p );
    who.set_attitude( NPCATT_NULL );
    who.rules.engagement = combat_engagement::FREE_FIRE;
    who.rules.set_flag( ally_rule::allow_pulp );
    if( armed ) {
        arm_shooter( who, pistol );
        who.rules.set_flag( ally_rule::use_guns );
        who.rules.clear_flag( ally_rule::hold_the_line );
        who.recoil = 0;
        REQUIRE( who.get_wielded_item()->ammo_remaining() > 0 );
    }
    who.set_moves( 0 );
    REQUIRE( get_creature_tracker().creature_at<npc>( p ) == &who );
    return who;
}

struct city_events : event_subscriber {
    std::set<character_id> participants;
    std::set<character_id> deaths;
    std::optional<tripoint_abs_omt> objective;
    std::function<void()> on_kill;
    std::set<std::string> casualties;
    int other_kills = 0;
    int undead_deaths = 0;
    int kills = 0;
    int attacks = 0;
    int friendly_hits = 0;
    int incoming_hits = 0;
    int outgoing_hits = 0;
    int hits_on_player = 0;

    void notify( const cata::event &e, std::unique_ptr<talker>,
                 std::unique_ptr<talker> victim ) override {
        if( e.type() == event_type::character_kills_monster ) {
            REQUIRE( victim );
            const auto body = victim->get_creature();
            REQUIRE( body );
            if( objective && body->pos_abs_omt() != *objective ) {
                return;
            }
            undead_deaths += e.get<mtype_id>( "victim_type" )->in_species( species_id( "ZOMBIE" ) );
            const auto id = body->get_value( "fixture_identity" ).str();
            if( !id.empty() ) {
                REQUIRE( casualties.insert( id ).second );
            }
            if( participants.count( e.get<character_id>( "killer" ) ) ) {
                ++kills;
                if( on_kill ) {
                    on_kill();
                }
            } else {
                ++other_kills;
            }
            return;
        }
        notify( e );
    }

    void notify( const cata::event &e ) override {
        if( e.type() == event_type::character_dies ) {
            deaths.insert( e.get<character_id>( "character" ) );
        }
        if( ( e.type() == event_type::character_melee_attacks_monster ||
              e.type() == event_type::character_ranged_attacks_monster ) &&
            participants.count( e.get<character_id>( "attacker" ) ) ) {
            ++attacks;
        }
        if( e.type() == event_type::character_ranged_attacks_character ) {
            const bool from = participants.count( e.get<character_id>( "attacker" ) );
            const bool to = participants.count( e.get<character_id>( "victim" ) );
            friendly_hits += from && to;
            incoming_hits += !from && to;
            outgoing_hits += from && !to;
            hits_on_player += from && e.get<character_id>( "victim" ) == get_avatar().getID();
        }
    }
};

int rounds( const Character &actor )
{
    const auto gun = actor.get_wielded_item();
    return gun && gun->is_gun() ? gun->ammo_remaining() : 0;
}

const item &corpse_at( const tripoint_bub_ms &p, int64_t uid )
{
    for( const item &it : get_map().i_at( p ) ) {
        if( it.is_corpse() && it.uid().get_value() == uid ) {
            return it;
        }
    }
    FAIL( "the observed corpse vanished or changed identity" );
    throw std::logic_error( "unreachable" );
}
} // namespace

TEST_CASE( "npc-pulp-threat-resume-v1", "[.][npc_pulp_threat]" )
{
    const std::string arm = city_arm( "active" );
    CAPTURE( arm );
    REQUIRE( ( arm == "active" || arm == "discovery" || arm == "approach" ||
               arm == "reload" || arm == "forbidden" ) );
    city_scene scene;
    map &here = get_map();
    get_avatar().setpos( here, junction + point::south );
    npc &worker = resident( junction, faction_id( "your_followers" ), false );
    talk_function::follow( worker );
    worker.rules.set_flag( ally_rule::allow_pulp );
    worker.rules.engagement = combat_engagement::FREE_FIRE;
    const auto id = worker.getID();
    if( arm == "forbidden" ) {
        worker.rules.clear_flag( ally_rule::allow_pulp );
    }
    const auto pos = arm == "approach" ? junction + point( 4, 0 ) : junction;
    const auto uid = here.add_item_or_charges( pos, item::make_corpse( zombie ) ).uid().get_value();
    here.process_items();
    lab_refresh();
    const auto corpse = [&]() -> const item & { return corpse_at( pos, uid ); };
    REQUIRE( corpse().can_revive() );
    const int initial = corpse().damage();
    if( arm == "active" || arm == "reload" ) {
        while( scene.turns < 30 && corpse().damage() == initial ) {
            scene.advance();
        }
        REQUIRE( worker.activity.id() == pulp );
        REQUIRE( corpse().damage() > initial );
        REQUIRE( corpse().can_revive() );
    }
    if( arm == "approach" ) {
        while( scene.turns < 30 && !worker.pulp_location ) {
            scene.advance();
        }
        REQUIRE( worker.pulp_location == here.get_abs( pos ) );
        REQUIRE( rl_dist( worker.pos_bub(), pos ) > 1 );
        REQUIRE( corpse().damage() == initial );
    }
    const int interrupted = corpse().damage();
    const auto contact = worker.pos_bub() + point::north;
    monster &danger = spawn_test_monster( "mon_zombie", contact );
    lab_refresh();
    REQUIRE( worker.sees( here, danger ) );
    if( arm == "reload" ) {
        const auto saved = calendar::turn;
        const auto moves = worker.get_moves();
        city_scene::load_world();
        REQUIRE( g->find_npc( id ) );
        const int restored = g->find_npc( id )->get_moves();
        city_scene::setup_turn();
        REQUIRE( calendar::turn == saved );
        REQUIRE( g->find_npc( id ) );
        std::cout << "\nNPC_PULP_RELOAD id=" << id.get_value() << " turn=" << to_turn<int>( saved )
                  << " saved=" << moves << " loaded=" << restored << " setup="
                  << g->find_npc( id )->get_moves() << std::endl;
        CHECK( restored == moves );
        CHECK( g->find_npc( id )->get_moves() == restored );
        REQUIRE( corpse().damage() == interrupted );
        REQUIRE( get_creature_tracker().creature_at<monster>( contact ) );
    }
    city_events events;
    events.participants.insert( id );
    get_event_bus().subscribe( &events );
    // A kill and the first resumed stroke may occur during the same turn.
    // The event arrives synchronously before monster removal.
    int at_kill = -1;
    events.on_kill = [&]() {
        at_kill = corpse().damage();
    };
    int first_unsafe = 0;
    int resolved = 0;
    int resumed = 0;
    // Two eligible bodies can each take up to 600 seconds, plus contact.
    for( int i = 1; i <= 2 * 600 + 60; ++i ) {
        const int before = corpse().damage();
        scene.advance();
        const npc *actor = g->find_npc( id );
        REQUIRE( actor );
        REQUIRE_FALSE( actor->is_dead() );
        const int after = corpse().damage();
        if( !events.kills && ( after > before || ( arm != "active" && arm != "reload" &&
                actor->activity.id() == pulp ) ) && !first_unsafe ) {
            first_unsafe = i;
        }
        if( events.kills && !resolved ) {
            resolved = i;
        }
        if( after > before && resolved && !resumed ) {
            resumed = i;
        }
        if( !corpse().can_revive() || ( arm == "forbidden" && resolved && i > resolved + 60 ) ) {
            break;
        }
    }
    std::cout << "\nNPC_PULP arm=" << arm << " turns=" << scene.turns << " interrupted=" << interrupted
              << " at_kill=" << at_kill << " unsafe=" << first_unsafe << " attacks=" << events.attacks <<
       " kills=" << events.kills
              << " resolved=" << resolved << " resumed=" << resumed << " damage=" << corpse().damage()
              << " revivable=" << corpse().can_revive() << std::endl;
    CHECK( first_unsafe == 0 );
    CHECK( at_kill == interrupted );
    CHECK( events.attacks > 0 );
    REQUIRE( events.kills == 1 );
    if( arm == "forbidden" ) {
        CHECK( corpse().damage() == initial );
        CHECK( corpse().can_revive() );
    } else {
        CHECK( resumed > 0 );
        CHECK( resumed >= resolved );
        CHECK( corpse().damage() == corpse().max_damage() );
        CHECK( corpse().has_flag( flag_PULPED ) );
        CHECK_FALSE( corpse().can_revive() );
    }
}

// Same junction and declared flight stimulus as the original exploratory retreat_episode.
// Also check the complete escape, including survival and actual separation.
TEST_CASE( "npc-horde-escape-v1", "[.][npc_horde_escape]" )
{
    city_scene scene;
    const std::string arm = city_arm( "north" );
    REQUIRE( ( arm == "north" || arm == "south" ) );
    const int exit_y = arm == "north" ? -1 : 1;
    map &here = get_map();
    get_avatar().setpos( here, junction + point( 0, -4 * exit_y ) );
    for( int x = -6; x <= 6; ++x ) {
        here.ter_set( junction + point( x, exit_y ), wall );
        here.ter_set( junction + point( x, -exit_y ), ter_str_id( "t_reinforced_glass" ) );
    }
    here.ter_set( junction + point( 0, exit_y ), ter_str_id( "t_door_o" ) );
    npc &who = resident( junction, faction_id( "free_merchants" ), false );
    who.mem_combat.panic = 40;
    who.add_effect( efftype_id( "npc_run_away" ), 30_turns );
    const auto id = who.getID();
    monster &hulk = spawn_test_monster( "mon_zombie_hulk", junction + point( -4, 0 ) );
    for( int x = 10; x <= 12; ++x ) {
        for( int y = -1; y <= 1; ++y ) {
            spawn_test_monster( "mon_zombie", junction + point( x, y ) );
        }
    }
    lab_refresh();
    REQUIRE( who.sees( here, hulk ) );
    REQUIRE( who.can_move_to( junction + point( 0, exit_y ), true ) );
    int visible = 0;
    for( const monster &mon : g->all_monsters() ) {
        visible += mon.type->id == zombie && who.sees( here, mon );
    }
    REQUIRE( visible >= 3 );
    const int hp = who.get_hp();
    int exit_turn = 0;
    int nearest = 0;
    std::string course;
    for( int i = 1; i <= 12; ++i ) {
        scene.advance();
        const npc *actor = g->find_npc( id );
        REQUIRE( actor );
        REQUIRE_FALSE( actor->is_dead() );
        const auto delta = actor->pos_bub() - junction;
        nearest = 100;
        for( const monster &mon : g->all_monsters() ) {
            nearest = std::min( nearest, rl_dist( actor->pos_bub(), mon.pos_bub() ) );
        }
        if( !exit_turn && delta.y() * exit_y >= 2 ) {
            exit_turn = i;
        }
        // Record observed displacements without extra perception queries.
        course += ( i > 1 ? "/" : "" ) + std::to_string( delta.x() ) + "," + std::to_string( delta.y() );
        if( i == 1 || i == 12 ) {
            std::cout << "\nNPC_ESCAPE arm=" << arm << " turn=" << i << " seen_at_start=" << visible
                      << " offset=" << delta << " nearest=" << nearest << " injury=" << hp - actor->get_hp()
                      << " exit=" << exit_turn << " decisions=" << scene.decisions
                      << " course=" << course << std::endl;
        }
        if( i == 1 ) {
            CHECK( delta.y() * exit_y > 0 );
        }
    }
    CHECK( exit_turn > 0 );
    CHECK( nearest > 1 );
}

static bool protected_from( const npc &target, const tripoint_bub_ms &source,
                            const tripoint_bub_ms &at )
{
    const map &here = get_map();
    const auto path = here.find_clear_path( source, at );
    if( path.empty() || path.back() != at ) {
        return false;
    }
    const auto edge = projectile_exposure_at( here, source, target, path, path.size() - 1,
                      nullptr, true );
    return edge.kind != projectile_exposure::obstacle::unknown && edge.exposed_fraction() < 1;
}

TEST_CASE( "npc-cover-position-v1", "[.][npc_cover_position]" )
{
    const std::string arm = city_arm( "protected" );
    const int slope = arm == "oblique-north" ? -1 : arm == "oblique-south" ? 1 : 0;
    REQUIRE( ( arm == "open" || arm == "protected" || slope != 0 ) );
    city_scene scene( false );
    map &here = get_map();
    avatar &opponent = get_avatar();
    const auto source = junction + point( 10, 5 * slope );
    const auto firing_square = slope ? junction : junction + point::north;
    const auto initial = junction + point( 0, -slope );
    opponent.setpos( here, source );
    arm_shooter( opponent, pistol );
    npc &who = resident( initial, bandits, true );
    who.set_attitude( NPCATT_KILL );
    const auto id = who.getID();
    if( arm != "open" ) {
        here.furn_set( firing_square + point( 1, slope ), bags );
    }
    lab_refresh();
    const item &weapon = *who.get_wielded_item();
    REQUIRE( who.sees( here, opponent ) );
    REQUIRE_FALSE( protected_from( who, source, initial ) );
    REQUIRE( protected_from( who, source, firing_square ) == ( arm != "open" ) );
    REQUIRE( here.passable( firing_square ) );
    REQUIRE( npc_fire::inspect( who, weapon, initial, source ).result == npc_fire::lane::clear );
    REQUIRE( npc_fire::inspect( who, weapon, firing_square, source ).result == npc_fire::lane::clear );
    const int hp = who.get_hp();
    int incoming = 0;
    int fired = 0;
    int protected_shots = 0;
    int shifts = 0;
    int first_cover = 0;
    city_events events;
    events.participants.insert( id );
    get_event_bus().subscribe( &events );
    for( int i = 1; i <= 12; ++i ) {
        npc *actor = g->find_npc( id );
        REQUIRE( actor );
        const auto origin = actor->pos_bub();
        const int before = rounds( *actor );
        if( opponent.get_moves() > 0 && rounds( opponent ) > 0 ) {
            incoming += opponent.fire_gun( here, origin, 1, *opponent.get_wielded_item() );
        }
        scene.advance();
        actor = g->find_npc( id );
        REQUIRE( actor );
        REQUIRE_FALSE( actor->is_dead() );
        REQUIRE( actor->get_wielded_item() );
        REQUIRE( actor->get_wielded_item()->typeId() == pistol );
        const auto after = actor->pos_bub();
        shifts += origin != after;
        const int spent = before - rounds( *actor );
        fired += spent;
        if( protected_from( *actor, source, after ) ) {
            if( !first_cover ) {
                first_cover = i;
                CHECK( after == firing_square );
            }
            // Do not infer the order of movement and fire within one turn.
            if( after == origin ) {
                protected_shots += spent;
            }
        }
    }
    std::cout << "\nNPC_COVER arm=" << arm << " turns=" << scene.turns << " shifts=" << shifts
              << " entered=" << first_cover << " fired=" << fired << " protected=" << protected_shots
              << " incoming=" << incoming << " incoming_hits=" << events.incoming_hits
              << " outgoing_hits=" << events.outgoing_hits << " injury=" << hp - g->find_npc( id )->get_hp()
              << std::endl;
    REQUIRE( incoming > 0 );
    CHECK( fired > 0 );
    CHECK( shifts < scene.turns / 2 );
    if( arm != "open" ) {
        CHECK( first_cover > 0 );
        CHECK( protected_shots > 0 );
    } else {
        CHECK( first_cover == 0 );
    }
}

#include "npc_city_operation.inc"

TEST_CASE( "A sentry steps out of reach then returns to the same post", "[.][npc_guard_safety]" )
{
    city_scene scene;
    npc &sentry = resident( junction, faction_id( "your_followers" ), true );
    talk_function::follow( sentry );
    talk_function::assign_guard( sentry );
    sentry.rules.engagement = combat_engagement::NO_MOVE;
    sentry.rules.set_flag( ally_rule::hold_the_line );
    sentry.rules.set_flag( ally_rule::forbid_engage );
    const auto post = sentry.pos_abs();
    const auto id = sentry.getID();
    const int ammo = rounds( sentry );
    const auto observe = [&]() {
        scene.advance();
        const npc *actor = g->find_npc( id );
        REQUIRE( actor );
        REQUIRE( actor->is_guarding() );
        CHECK( actor->get_guard_post() == post );
        CHECK( actor->rules.engagement == combat_engagement::NO_MOVE );
        CHECK( actor->rules.has_flag( ally_rule::hold_the_line ) );
        CHECK( actor->rules.has_flag( ally_rule::forbid_engage ) );
        CHECK( rounds( *actor ) == ammo );
        CHECK_FALSE( npc_tactics::current_assignment( *actor ) );
        return actor->pos_abs();
    };
    lab_refresh();
    CHECK( observe() == post );
    monster &pursuer = spawn_test_monster( "mon_zombie", junction + point::east );
    lab_refresh();
    REQUIRE( sentry.sees( get_map(), pursuer ) );
    const auto away = observe();
    REQUIRE( away != post );
    // End the external danger, without clearing the NPC's fear or moving it.
    g->remove_zombie( pursuer );
    lab_refresh();
    int returned = 0;
    for( int i = 1; i <= 45; ++i ) {
        if( observe() == post ) {
            returned = i;
            break;
        }
    }
    std::cout << "\nNPC_GUARD post=" << post << " escape=" << away << " returned_after=" << returned
              << std::endl;
    REQUIRE( returned > 0 );
    CHECK( observe() == post );
}

TEST_CASE( "A single trapped Hold guard can keep retreating down the only open lane",
           "[.][npc_guard_exit]" )
{
    const auto arm = city_arm( "east" );
    REQUIRE( ( arm == "east" || arm == "west" ) );
    const int direction = arm == "east" ? 1 : -1;
    city_scene scene;
    map &here = get_map();
    for( int x = -16; x <= 16; ++x ) {
        for( const int y : { -1, 1 } ) {
            here.ter_set( junction + point( x, y ), wall );
        }
    }
    npc &sentry = resident( junction, faction_id( "your_followers" ), true );
    talk_function::follow( sentry );
    talk_function::assign_guard( sentry );
    sentry.rules.engagement = combat_engagement::NO_MOVE;
    sentry.rules.set_flag( ally_rule::hold_the_line );
    sentry.rules.set_specific_override_state( ally_rule::forbid_engage, true );
    sentry.rules.set_specific_override_state( ally_rule::use_guns, false );
    const auto post = sentry.pos_abs();
    const auto id = sentry.getID();
    // Let the new sentry take a quiet turn at the post, as in the
    // open-field control. Check for setup debt at the turn boundary.
    lab_refresh();
    scene.advance();
    REQUIRE( sentry.pos_abs() == post );
    REQUIRE( sentry.get_moves() == 0 );
    monster &pursuer = spawn_test_monster( "mon_zombie", here.get_bub( post ) - point( direction, 0 ) );
    lab_refresh();
    REQUIRE( sentry.sees( here, pursuer ) );
    REQUIRE_FALSE( sentry.sees( here, get_avatar() ) );
    int farthest = 0;
    for( int turn = 0; turn < 12; ++turn ) {
        scene.advance();
        const npc *actor = g->find_npc( id );
        REQUIRE( actor );
        REQUIRE_FALSE( actor->is_dead() );
        const auto delta = actor->pos_abs() - post;
        CHECK( delta.y() == 0 );
        CHECK( actor->get_guard_post() == post );
        CHECK( actor->is_guarding() );
        CHECK( actor->rules.engagement == combat_engagement::NO_MOVE );
        CHECK( actor->rules.has_flag( ally_rule::hold_the_line ) );
        CHECK( actor->rules.has_flag( ally_rule::forbid_engage ) );
        CHECK_FALSE( actor->rules.has_flag( ally_rule::use_guns ) );
        CHECK( rounds( *actor ) == 15 );
        if( turn == 0 ) {
            CHECK( delta.x() == direction );
        }
        farthest = std::max( farthest, direction * delta.x() );
    }
    std::cout << "\nNPC_GUARD_EXIT dir=" << direction << " farthest=" << farthest
              << " post=" << post << " final=" << g->find_npc( id )->pos_abs() << std::endl;
    CHECK( farthest > 3 );
}

#if defined(TILES)
static void require_street_profile()
{
    namespace fs = std::filesystem;
    const char *profile = std::getenv( "CAOL_STREET_PROFILE" );
    REQUIRE( profile );
    const fs::path home( profile );
    REQUIRE( fs::equivalent( PATH_INFO::user_dir(), home ) );
    REQUIRE( fs::is_regular_file( home / ".caol-street" ) );
    REQUIRE( fs::equivalent( PATH_INFO::savedir(), home / "save" ) );
}

// The driver creates a private profile for both processes. Save before any
// NPC has acted so a player can try the same situation with different inputs.
TEST_CASE( "Save the city entrance before the first exchange", "[.][npc_street_start]" )
{
    require_street_profile();
    city_scene scene( false );
    city_block block( 4, false );
    avatar &player = get_avatar();
    map &here = get_map();
    player.setpos( here, block.center + point( 2, -3 ) );
    arm_shooter( player, pistol );
    player.clear_worn();
    for( const char *id : {
             "tshirt", "jeans", "sneakers"
         } ) {
        REQUIRE( player.wear_item( item( itype_id( id ) ) ) );
    }
    player.recoil = 240;
    // Keep the northern firing lane open at contact. Undead approach from
    // inside the building through the other entrance.
    const auto from = block.center + point( -5, -3 );
    here.furn_set( from, furn_str_id::NULL_ID() );
    here.furn_set( from + point::north_east, bags );
    here.ter_set( block.center + point( 1, -4 ), ter_str_id( "t_floor" ) );
    const std::array<point, 4> interior = {{ point( 7, 6 ), point( 4, 5 ), point( 5, 5 ), point( 6, 2 ) }};
    for( size_t i = 0; i < interior.size(); ++i ) {
        auto *body = get_creature_tracker().creature_at<monster>(
                         block.center + point( -2, 2 * static_cast<int>( i ) - 5 ) );
        REQUIRE( body );
        body->setpos( here, block.center + interior[i] );
    }
    npc &raider = resident( from, bandits, true );
    raider.set_attitude( NPCATT_KILL );
    raider.set_skill_level( skill_id( "gun" ), 4 );
    raider.set_skill_level( skill_id( "pistol" ), 4 );
    npc &partner = resident( block.center + point( -8, -1 ), bandits, false );
    partner.set_attitude( NPCATT_KILL );
    lab_refresh();
    REQUIRE( raider.sees( here, player ) );
    REQUIRE( player.sees( here, raider ) );
    REQUIRE( !protected_from( raider, player.pos_bub(), from ) );
    REQUIRE( protected_from( raider, player.pos_bub(), from + point::north ) );
    REQUIRE( npc_fire::inspect( raider, *raider.get_wielded_item(), from, player.pos_bub() ).result ==
             npc_fire::lane::clear );
    REQUIRE( npc_fire::inspect( raider, *raider.get_wielded_item(), from + point::north,
                                player.pos_bub() ).result == npc_fire::lane::clear );
    REQUIRE_FALSE( npc_tactics::current_assignment( raider ) );
    REQUIRE( survey( block.target ).threats() == 4 );
    std::cout << "\nNPC_STREET_SAVE city=" << block.target << " turn=" << to_turn<int>( calendar::turn )
              << " player=" << player.pos_abs() << " gunner=" << raider.pos_abs()
              << " partner=" << partner.pos_abs() << " rounds=" << rounds( player )
              << " world=" << world_generator->active_world->world_name << std::endl;
    REQUIRE( g->save() );
    // Keep the initialized game alive through the test listener's teardown.
    // The driver owns this disposable world until the second process exits.
    world_generator->set_active_world( nullptr );
}

static void load_street_save()
{
    require_street_profile();
    REQUIRE_FALSE( world_generator->active_world );
    const auto worlds = world_generator->all_worldnames();
    REQUIRE( worlds.size() == 1 );
    REQUIRE( worlds.front().find( "Test World " ) == 0 );
    // Exercise the same queued world and save selection as --world.
    REQUIRE( world_generator->get_world( worlds.front() )->world_saves.size() == 1 );
    REQUIRE( main_menu::queued_world_to_load.empty() );
    REQUIRE( main_menu::queued_save_id_to_load.empty() );
    main_menu::queued_world_to_load = worlds.front();
    REQUIRE( main_menu().opening_screen() );
    REQUIRE( main_menu::queued_world_to_load.empty() );
    REQUIRE( world_generator->active_world );
    REQUIRE( world_generator->active_world->world_name == worlds.front() );
}

static void open_street_save()
{
    load_street_save();
    g->set_safe_mode( SAFE_MODE_OFF );
    city_scene::setup_turn();
}

#include "npc_followers_tiles.inc"

TEST_CASE( "Play the saved city entrance through the Tiles HUD",
           "[.][npc_street_resume][saved_world_replay]" )
{
    open_street_save();
    avatar &player = get_avatar();
    map &here = get_map();
    const auto at = player.pos_abs();
    const auto from = at + point( -7, 0 );
    const auto target = project_to<coords::omt>( at );
    const auto actor_at = [&]( const point & offset ) {
        npc *actor = get_creature_tracker().creature_at<npc>( here.get_bub( at + offset ) );
        REQUIRE( actor );
        return actor->getID();
    };
    const auto id = actor_at( point( -7, 0 ) );
    const auto partner = actor_at( point( -10, 2 ) );
    const auto guard = actor_at( point( 2, 0 ) );
    REQUIRE( g->find_npc( guard )->is_guarding() );
    REQUIRE( overmap_buffer.is_in_city( target ) );
    REQUIRE( rounds( player ) == 15 );
    REQUIRE( survey( target ).threats() == 4 );
    REQUIRE( player.sees( here, *g->find_npc( id ) ) );
    const auto &gunner = *g->find_npc( id );
    REQUIRE( rounds( gunner ) == 15 );
    REQUIRE( !protected_from( gunner, player.pos_bub(), gunner.pos_bub() ) );
    const auto candidate = gunner.pos_bub() + point::north;
    REQUIRE( protected_from( gunner, player.pos_bub(), candidate ) );
    REQUIRE( gunner.sees( here, player ) );
    REQUIRE( here.passable( candidate ) );
    const auto line = here.find_clear_path( player.pos_bub(), candidate, true, 1 );
    REQUIRE_FALSE( line.empty() );
    const auto edge = projectile_exposure_at( here, player.pos_bub(), gunner, line,
        line.size() - 1, nullptr, true );
    REQUIRE( edge.kind == projectile_exposure::obstacle::barrier );
    const auto shot = npc_fire::inspect( gunner, *gunner.get_wielded_item(), candidate,
                                         player.pos_bub(),
                                         firearm_projectile_speed, &player );
    REQUIRE( shot.result == npc_fire::lane::clear );
    REQUIRE( shot.exposed == Approx( 1.0 ) );
    const auto start = calendar::turn;
    const int hp = player.get_hp();
    city_events events;
    events.participants = { id, partner };
    get_event_bus().subscribe( &events );
    int shots = 0;
    int protected_shots = 0;
    int entry = 0;
    int grouped = 0;
    int first_trip = 0;
    int first_shot = 0;
    int ammo = rounds( *g->find_npc( id ) );
    auto prior = from;
    rng_set_engine_seed( Catch::rngSeed() );
    play_npc_tiles_turns( 8, [&]() {
        const npc *actor = g->find_npc( id );
        const npc *peer = g->find_npc( partner );
        REQUIRE( actor );
        REQUIRE( actor->get_wielded_item() );
        REQUIRE( actor->get_wielded_item()->typeId() == pistol );
        const auto task = npc_tactics::current_assignment( *actor );
        const auto other = peer ? npc_tactics::current_assignment( *peer ) : std::nullopt;
        grouped += task && other && task->leader == other->leader;
        if( !first_trip && actor->mission == NPC_MISSION_TRAVELLING ) {
            first_trip = to_turns<int>( calendar::turn - start );
        }
        const auto incoming = here.find_clear_path( player.pos_bub(), actor->pos_bub() );
        REQUIRE_FALSE( incoming.empty() );
        const auto edge = projectile_exposure_at( here, player.pos_bub(), *actor, incoming,
            incoming.size() - 1, &player, true );
        const int spent = ammo - rounds( *actor );
        if( spent > 0 && !first_shot ) {
            first_shot = to_turns<int>( calendar::turn - start );
        }
        shots += spent;
        if( edge.kind == projectile_exposure::obstacle::barrier ) {
            if( !entry ) {
                entry = to_turns<int>( calendar::turn - start );
            }
            if( actor->pos_abs() == prior ) {
                protected_shots += spent;
            }
        }
        prior = actor->pos_abs();
        ammo = rounds( *actor );
    } );
    std::cout << "\nNPC_STREET_PLAY city=" << target << " start=" << to_turn<int>( start )
              << " turns=" << to_turns<int>( calendar::turn - start ) << " from=" << from
              << " to=" << prior << " grouped=" << grouped << " entered=" << entry << " shots=" << shots
              << " protected=" << protected_shots << " first_shot=" << first_shot
              << " started_travel=" << first_trip
              << " hits_on_player=" << events.hits_on_player
              << " attacks_on_monsters=" << events.attacks
              << " injury=" << hp - player.get_hp() << " remaining=" << survey( target ).threats() << std::endl;
    CHECK( grouped > 0 );
    CHECK( entry == 1 );
    CHECK( first_trip == 0 );
    CHECK( first_shot > entry );
    CHECK( protected_shots > 0 );
    CHECK( events.hits_on_player > 0 );
    CHECK( events.friendly_hits == 0 );
}

// Local contact in the real city fixture, independent of strategic dispatch.
TEST_CASE( "A player can watch a firefight at the city entrance", "[.][npc_city_tiles]" )
{
    city_scene scene( false );
    city_block block( 4, false );
    avatar &player = get_avatar();
    map &here = get_map();
    const auto entrance = block.center + point( 1, -3 );
    player.setpos( here, entrance + point::east );
    const auto from = block.center + point( -6, -3 );
    npc &raider = resident( from, bandits, true );
    raider.set_attitude( NPCATT_KILL );
    const auto id = raider.getID();
    const int ammo = rounds( raider );
    const int raider_hp = raider.get_hp();
    const int hp = player.get_hp();
    city_events events;
    events.participants.insert( id );
    get_event_bus().subscribe( &events );
    lab_refresh();
    REQUIRE( player.sees( here, raider ) );
    REQUIRE( raider.sees( here, player ) );
    REQUIRE( protected_from( raider, player.pos_bub(), from ) );
    const npc *guard = g->find_npc( block.gunner );
    REQUIRE( guard );
    REQUIRE( guard->is_guarding() );
    REQUIRE( survey( block.target ).threats() == 4 );
    const auto start = calendar::turn;
    play_npc_tiles_turns( 8 );
    const npc *actor = g->find_npc( id );
    REQUIRE( actor );
    REQUIRE( actor->get_wielded_item() );
    REQUIRE( actor->get_wielded_item()->typeId() == pistol );
    CHECK( rounds( *actor ) < ammo );
    std::cout << "\nNPC_CITY_TILES city=" << block.target << " start=" << to_turn<int>( start )
              << " turns=" << to_turns<int>( calendar::turn - start )
              << " player=" << player.pos_bub() << " from=" << from << " to=" << actor->pos_bub()
              << " fired=" << ammo - rounds( *actor ) << " attacks_on_monsters=" << events.attacks
              << " raider_injury=" << raider_hp - actor->get_hp() << " player_injury=" << hp - player.get_hp()
              << " remaining=" << survey( block.target ).threats() << std::endl;
}
#endif

TEST_CASE( "Recheck the doorway after paying for a close", "[door_finish]" )
{
    const int entrant = GENERATE( 0, 1, 2, 3 );
    CAPTURE( entrant );
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &player = get_avatar();
    player.setpos( here, junction + point::east );
    here.ter_set( junction, ter_str_id( "t_door_o" ) );
    here.i_clear( junction );
    lab_refresh();
    if( entrant == 3 ) {
        // A follower's automatic close has to respect the walking player.
        player.setpos( here, junction + point::west );
        npc &closer = resident( junction, faction_id( "your_followers" ), false );
        talk_function::follow( closer );
        closer.rules.set_flag( ally_rule::close_doors );
        closer.set_moves( 100 );
        closer.move_to( junction + point::east );
        REQUIRE( closer.get_moves() < 100 );
        REQUIRE( closer.activity.id() == activity_id( "ACT_CLOSE_TILE" ) );
        player.set_moves( 100 );
        REQUIRE( g->walk_move( junction ) );
        REQUIRE( player.pos_bub() == junction );
        run_npc_turns( closer, 4, []( const npc & n ) {
            return n.activity.id() != activity_id( "ACT_CLOSE_TILE" );
        } );
        REQUIRE( closer.activity.id() != activity_id( "ACT_CLOSE_TILE" ) );
        CHECK( closer.is_following() );
        CHECK( player.pos_bub() == junction );
    } else {
        player.assign_activity( close_tile_activity_actor( junction ) );
        REQUIRE( player.activity.moves_left == 90 );
        if( entrant == 1 ) {
            npc &peer = resident( junction + point::west, faction_id( "your_followers" ), false );
            peer.set_moves( 100 );
            peer.move_to( junction );
            REQUIRE( peer.pos_bub() == junction );
        } else if( entrant == 2 ) {
            spawn_test_monster( "mon_zombie", junction );
        }
        player.set_moves( 100 );
        player.activity.do_turn( player );
        CHECK_FALSE( player.activity );
        CHECK( player.get_moves() == 10 );
    }
    CHECK( here.ter( junction ).id() == ter_str_id( entrant ? "t_door_o" : "t_door_c" ) );
    clear_npcs();
}

TEST_CASE( "Reload a follower during a delayed door close", "[.][door_restore]" )
{
    city_scene scene( false );
    map &here = get_map();
    here.ter_set( junction, ter_str_id( "t_door_o" ) );
    here.i_clear( junction );
    npc &closer = resident( junction, faction_id( "your_followers" ), false );
    talk_function::follow( closer );
    closer.rules.set_flag( ally_rule::close_doors );
    closer.rules.set_specific_override_state( ally_rule::forbid_engage, true );
    const auto id = closer.getID();
    closer.set_moves( 100 );
    closer.move_to( junction + point::east );
    const int debt = closer.get_moves();
    REQUIRE( debt < 100 );
    REQUIRE( closer.activity.id() == activity_id( "ACT_CLOSE_TILE" ) );
    city_scene::load_world();
    city_scene::setup_turn();
    npc *actor = g->find_npc( id );
    REQUIRE( actor );
    REQUIRE( actor->get_moves() == debt );
    REQUIRE( actor->activity.id() == activity_id( "ACT_CLOSE_TILE" ) );
    REQUIRE( actor->get_previous_attitude() == NPCATT_FOLLOW );
    spawn_test_monster( "mon_zombie", junction );
    run_npc_turns( *actor, 4, []( const npc & n ) {
        return n.activity.id() != activity_id( "ACT_CLOSE_TILE" );
    } );
    REQUIRE( actor->activity.id() != activity_id( "ACT_CLOSE_TILE" ) );
    CHECK( get_map().ter( junction ).id() == ter_str_id( "t_door_o" ) );
    CHECK( actor->is_following() );
    CHECK( actor->rules.has_flag( ally_rule::forbid_engage ) );
    CHECK( get_avatar().follower_ids.count( id ) );
}
