#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "ballistics.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "clzones.h"
#include "creature_tracker.h"
#include "damage.h"
#include "debug.h"
#include "dispersion.h"
#include "do_turn.h"
#include "event_bus.h"
#include "field_type.h"
#include "flag.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "game_constants.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "melee.h"
#include "monster.h"
#include "mtype.h"
#include "npc_attack.h"
#include "npc_combat.h"
#include "npc_combat_helpers.h"
#include "npc_combat_probe.h"
#include "npc_fire_control.h"
#include "npc_tactics.h"
#include "npc_turn_helpers.h"
#include "omdata.h"
#include "options_helpers.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "projectile.h"
#include "ranged.h"
#include "rng.h"
#include "sounds.h"

static const activity_id ACT_MIGRATION_CANCEL( "ACT_MIGRATION_CANCEL" );
static const activity_id ACT_OPERATION( "ACT_OPERATION" );

static const damage_type_id damage_bash( "bash" );

static const efftype_id effect_npc_flee_player( "npc_flee_player" );
static const efftype_id effect_npc_run_away( "npc_run_away" );
static const efftype_id effect_npc_suspend( "npc_suspend" );

static const faction_id faction_free_merchants( "free_merchants" );
static const faction_id faction_hells_raiders( "hells_raiders" );

static const furn_str_id furn_f_counter( "f_counter" );

static const itype_id itype_M24( "M24" );
static const itype_id itype_bat( "bat" );
static const itype_id itype_duffelbag( "duffelbag" );
static const itype_id itype_jeans( "jeans" );
static const itype_id itype_knife_large( "knife_large" );
static const itype_id itype_rock( "rock" );
static const itype_id itype_scarf_fur( "scarf_fur" );
static const itype_id itype_stick( "stick" );
static const itype_id itype_usp_9mm( "usp_9mm" );

static const mtype_id mon_zombie( "mon_zombie" );
static const mtype_id mon_zombie_acidic( "mon_zombie_acidic" );

static const ter_str_id ter_t_chainfence( "t_chainfence" );
static const ter_str_id ter_t_door_glass_c( "t_door_glass_c" );
static const ter_str_id ter_t_door_locked( "t_door_locked" );
static const ter_str_id ter_t_reinforced_glass( "t_reinforced_glass" );
static const ter_str_id ter_t_wall( "t_wall" );

static const trait_id trait_DEBUG_CLOAK( "DEBUG_CLOAK" );
static const trait_id trait_DEBUG_NODMG( "DEBUG_NODMG" );
static const trait_id trait_DEBUG_STAMINA( "DEBUG_STAMINA" );
static const trait_id trait_IGNORE_SOUND( "IGNORE_SOUND" );

static const weather_type_id weather_sunny( "sunny" );

static const zone_type_id zone_type_NPC_NO_GO( "NPC_NO_GO" );

namespace
{
constexpr tripoint_bub_ms start( 60, 60, 0 );

npc &combat_actor( const tripoint_bub_ms &where = start, bool follower = false )
{
    npc &actor = spawn_npc( where.xy(), "test_talker" );
    lab_prepare( actor, faction_id( follower ? "your_followers" : "hells_raiders" ),
                 itype_knife_large );
    actor.setpos( get_map(), where );
    actor.set_attitude( follower ? NPCATT_FOLLOW : NPCATT_KILL );
    return actor;
}

struct combat_scene {
    override_option offline{ "LLM_INTENT_ENABLE", "false" };
    scoped_weather_override sunny{ weather_sunny };
    restore_on_out_of_scope<time_point> clock{ calendar::turn };
    map &here = get_map();
    avatar &player = get_avatar();

    explicit combat_scene( int distance = 9 ) {
        clear_map();
        clear_avatar();
        set_time_to_day();
        player.setpos( here, start + point( distance, 0 ) );
        lab_refresh();
    }
    ~combat_scene() {
        clear_npcs();
        sounds::reset_sounds();
    }
};
} // namespace

TEST_CASE( "Melee scan and willingness to pursue are independent", "[npc_combat_rework]" )
{
    const int distance = GENERATE( 7, 8, 9 );
    combat_scene scene( distance );
    npc &actor = combat_actor();
    lab_refresh();
    REQUIRE( actor.sees( scene.here, scene.player ) );
    npc_attack_melee attack( *actor.get_wielded_item() );
    const npc_attack_rating rating = attack.evaluate( actor, &scene.player );
    CHECK( rating.value().has_value() == ( distance <= 8 ) );
    if( rating.value() ) {
        CHECK( rating.target() == scene.player.pos_bub() );
        CHECK( *rating.value() > 0 );
    }
}

TEST_CASE( "An optional throw accounts for the weapon it would displace", "[npc_combat_gear]" )
{
    combat_scene scene( 10 );
    npc &actor = combat_actor();
    actor.set_wielded_item( item( itype_bat ) );
    item_location bat = actor.get_wielded_item();
    const int64_t original = bat->uid().get_value();
    REQUIRE( actor.wear_item( item( itype_jeans ) ) );
    item stones( itype_rock, calendar::turn, 2 );
    stones.set_var( "test_kit", "stones" );
    item_location stack = actor.i_add( stones );
    REQUIRE( stack );
    REQUIRE_FALSE( actor.can_stash( *bat ) );
    lab_refresh();
    REQUIRE( actor.sees( scene.here, scene.player ) );
    REQUIRE( actor.evaluate_best_weapon() == bat.get_item() );
    actor.set_moves( 135 );

    SECTION( "a paid approach keeps the same weapon and the entire stack" ) {
        actor.move();
        CHECK( actor.pos_bub().x() > start.x() );
    }
    SECTION( "an exhausted pursuer can still wait for contact" ) {
        const int reserve = actor.get_stamina_max() / 3;
        actor.set_stamina( reserve );
        actor.move();
        CHECK( actor.pos_bub() == start );
        CHECK( actor.get_stamina() == reserve );
    }
    SECTION( "the only suitable pocket fills after selection" ) {
        REQUIRE( actor.wear_item( item( itype_duffelbag ) ) );
        REQUIRE( actor.can_stash( *bat ) );
        actor.evaluate_best_attack( &scene.player );
        const auto attack = actor.get_current_attack();
        REQUIRE( dynamic_cast<npc_attack_throw *>( attack.get() ) );
        REQUIRE( actor.get_current_attack_evaluation().target() == scene.player.pos_bub() );
        // The only pocket long enough for the bat is a single-item holster.
        REQUIRE( actor.i_add( item( itype_bat ) ) );
        REQUIRE_FALSE( actor.can_stash( *bat ) );
        actor.set_moves( 135 );
        CHECK_FALSE( attack->use( actor, scene.player.pos_bub() ) );
    }
    SECTION( "a blocked trajectory cannot start a draw" ) {
        REQUIRE( actor.wear_item( item( itype_duffelbag ) ) );
        REQUIRE( actor.can_stash( *bat ) );
        scene.here.ter_set( start + point( 5, 0 ), ter_t_reinforced_glass );
        lab_refresh();
        REQUIRE( actor.sees( scene.here, scene.player ) );
        actor.set_moves( 135 );
        actor.move();
    }
    SECTION( "a legitimate throw still pays separately for the draw and release" ) {
        SECTION( "broken in hand" ) {
            bat->set_flag( flag_ITEM_BROKEN );
            REQUIRE( bat->is_broken() );
        }
        SECTION( "destroyed by melee wear" ) {
            bat->set_damage( bat->max_damage() );
            REQUIRE( actor.handle_melee_wear( bat, 100000 ) );
            REQUIRE_FALSE( actor.get_wielded_item() );
        }
        SECTION( "urgent disposal" ) {
            stack->set_flag( flag_NPC_THROW_NOW );
        }
        actor.move();
        REQUIRE( actor.get_moves() < 135 );
        item_location held = actor.get_wielded_item();
        REQUIRE( held );
        REQUIRE( held->get_var( "test_kit", "" ) == "stones" );
        REQUIRE( held->count() == 2 );
        calendar::turn += 1_turns;
        actor.mod_moves( 100 );
        const int before = actor.get_moves();
        REQUIRE( before > 0 );
        item single = *held;
        single.charges = 1;
        const int cost = throw_cost( actor, single );
        const int stamina = actor.get_stamina();
        actor.move();
        CHECK( actor.get_moves() == before - cost );
        CHECK( actor.get_stamina() < stamina );
        REQUIRE( held );
        CHECK( held->count() == 1 );
        int landed = 0;
        // A disposal can aim past the opponent and scatter outside its vicinity.
        for( const auto &p : scene.here.points_on_zlevel( start.z() ) ) {
            for( const item &it : scene.here.i_at( p ) ) {
                if( it.get_var( "test_kit", "" ) == "stones" ) {
                    CHECK( p != start );
                    CHECK( it.get_var( "last_act_by_char_id", 0 ) == actor.getID().get_value() );
                    landed += it.count();
                }
            }
        }
        CHECK( landed == 1 );
        return;
    }
    CHECK( actor.get_moves() < 135 );
    REQUIRE( actor.get_wielded_item() );
    CHECK( actor.get_wielded_item()->uid().get_value() == original );
    REQUIRE( stack );
    CHECK( stack->count() == 2 );
    CHECK( scene.here.i_at( start ).empty() );
}

TEST_CASE( "A paid upgrade can replace a weapon without a free pocket", "[npc_combat_gear]" )
{
    combat_scene scene( 1 );
    npc &actor = combat_actor();
    actor.set_wielded_item( item( itype_stick ) );
    actor.get_wielded_item()->set_var( "test_kit", "old" );
    REQUIRE( actor.wear_item( item( itype_duffelbag ) ) );
    item upgrade( itype_bat );
    upgrade.set_var( "test_kit", "upgrade" );
    item_location better = actor.i_add( upgrade );
    REQUIRE( better );
    REQUIRE_FALSE( actor.can_stash( *actor.get_wielded_item() ) );
    REQUIRE( actor.evaluate_best_weapon() == better.get_item() );
    actor.set_moves( 135 );
    REQUIRE( actor.wield_better_weapon() );
    CHECK( actor.get_moves() < 135 );
    REQUIRE( actor.get_wielded_item() );
    CHECK( actor.get_wielded_item()->get_var( "test_kit", "" ) == "upgrade" );
    REQUIRE( scene.here.i_at( start ).size() == 1 );
    CHECK( scene.here.i_at( start ).begin()->get_var( "test_kit", "" ) == "old" );
}

TEST_CASE( "Refused combat actions terminate without a second motor", "[npc_combat_refusal]" )
{
    combat_scene scene;
    npc &actor = combat_actor();
    actor.set_moves( 135 );
    SECTION( "a target vanishes between evaluation and use" ) {
        npc_attack_melee attack( *actor.get_wielded_item() );
        const tripoint_bub_ms square = start + point::east;
        scene.player.setpos( scene.here, square );
        REQUIRE( attack.evaluate( actor, &scene.player ).value() );
        scene.player.setpos( scene.here, start + point( 9, 0 ) );
        const std::string warning = capture_debugmsg_during( [&]() {
            attack.use( actor, square );
        } );
        CAPTURE( warning );
        CHECK( actor.get_moves() == 0 );
        CHECK( actor.pos_bub() == start );
    }
    SECTION( "a stale local route cannot walk a rejected long step" ) {
        actor.move_to( start + point( 3, 0 ) );
        CHECK( actor.pos_bub() == start );
        CHECK( actor.get_moves() == 0 );
    }
    SECTION( "an ordinary paid step preserves its actual surplus or debt" ) {
        const tripoint_bub_ms next = start + point::east;
        const int cost = actor.run_cost( scene.here.combined_movecost( start, next ), false );
        actor.move_to( next );
        CHECK( actor.get_moves() == 135 - cost );
        CHECK( actor.pos_bub() == next );
    }
    SECTION( "an exhausted or suspended actor gets no decisions" ) {
        actor.set_moves( -500 );
        const int before = actor.decisions_made();
        run_npc_turn( actor );
        CHECK( actor.decisions_made() == before );
        CHECK( actor.get_moves() < 0 );
        actor.add_effect( effect_npc_suspend, 1_hours );
        actor.set_moves( 100 );
        run_npc_turn( actor );
        CHECK( actor.decisions_made() == before );
    }
}

TEST_CASE( "Pulp selection agrees with the activity on a mixed pile", "[npc_combat_refusal]" )
{
    combat_scene scene( 2 );
    npc &actor = combat_actor( start, true );
    actor.rules.set_flag( ally_rule::allow_pulp );
    REQUIRE( g->can_pulp_corpse( actor, mon_zombie_acidic.obj() ) );
    REQUIRE_FALSE( g->can_pulp_acid_corpse( actor, mon_zombie_acidic.obj() ) );
    scene.here.add_item_or_charges( start, item::make_corpse( mon_zombie_acidic ) );
    scene.here.process_items();
    lab_refresh();
    actor.regen_ai_cache();
    REQUIRE( scene.here.i_at( start ).begin()->can_revive() );
    for( int i = 0; i < 2; ++i ) {
        CHECK_FALSE( actor.find_corpse_to_pulp() );
    }
    actor.pulp_location = actor.pos_abs();
    CHECK_FALSE( actor.can_do_pulp() );
    scene.here.add_item_or_charges( start, item::make_corpse( mon_zombie ) );
    CHECK( actor.can_do_pulp() );
    scene.here.process_items();
    REQUIRE( actor.find_corpse_to_pulp() );
    actor.assign_activity( pulp_activity_actor( actor.pos_abs() ) );
    actor.set_moves( 100 );
    actor.do_player_activity();
    REQUIRE( actor.get_moves() < 100 );
    int good = 0;
    for( const item &corpse : scene.here.i_at( start ) ) {
        if( corpse.is_corpse() ) {
            if( corpse.get_mtype() == &mon_zombie_acidic.obj() ) {
                CHECK( corpse.damage() == 0 );
            } else {
                CHECK( corpse.damage() > 0 );
                ++good;
            }
        }
    }
    CHECK( good == 1 );
}

namespace
{
// Two deliberately broken children. One repeats inside do_player_activity,
// the other completes successive zero-duration jobs in the outer motor.
// The inner child has its own fuse so the pre-fix test also terminates.
class refusal_actor : public activity_actor
{
    public:
        int *calls;
        bool inner;
        refusal_actor( int &count, bool inner ) : calls( &count ), inner( inner ) {}
        const activity_id &get_type() const override {
            return inner ? ACT_MIGRATION_CANCEL : ACT_OPERATION;
        }
        void start( player_activity &, Character & ) override {}
        void finish( player_activity &act, Character & ) override {
            act.set_to_null();
        }
        void do_turn( player_activity &, Character &who ) override {
            ++*calls;
            if( inner && *calls == 12 ) {
                who.set_moves( 0 );
            } else if( !inner && *calls == 4 ) {
                who.mod_moves( -10 );
            }
        }
        std::unique_ptr<activity_actor> clone() const override {
            return std::make_unique<refusal_actor>( *this );
        }
        void serialize( JsonOut & ) const override {}
};
} // namespace

TEST_CASE( "A refusing child cannot spin inside a single NPC decision", "[npc_combat_refusal]" )
{
    int calls = 0;
    combat_scene scene;
    npc &actor = combat_actor();
    actor.set_moves( 100 );
    actor.assign_activity( refusal_actor( calls, true ) );
    actor.do_player_activity();
    CHECK( calls == 1 );
    CHECK( actor.get_moves() == 0 );
    CHECK( actor.activity );
}

TEST_CASE( "NPC watchdog retains strikes across a paid subaction", "[npc_combat_rework]" )
{
    const bool loaded = GENERATE( false, true );
    int calls = 0;
    combat_scene scene;
    npc &actor = combat_actor();
    actor.set_moves( 200 );
    actor.assign_activity( refusal_actor( calls, false ) );
    actor.activity.moves_left = 0;
    for( int i = 0; i < 12; ++i ) {
        actor.backlog.emplace_back( refusal_actor( calls, false ) );
        actor.backlog.back().moves_left = 0;
    }
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    npc_turn_result result;
    const std::string warning = capture_debugmsg_during( [&]() {
        if( loaded ) {
            process_monsters_and_npcs_turn_for_test();
        } else {
            result = process_npc_turn( scene.here, actor );
        }
    } );
    CAPTURE( loaded, warning, calls, work.unpaid, work.decisions );
    CHECK( warning.find( "entered infinite loop" ) != std::string::npos );
    CHECK( actor.has_effect( effect_npc_suspend ) );
    CHECK( work.unpaid == 10 );
    CHECK( work.decisions == 11 );
    if( !loaded ) {
        CHECK( result.spun_out );
    }
}

TEST_CASE( "An ignored unseen sound cannot become a fresh investigation", "[npc_combat_refusal]" )
{
    combat_scene scene;
    npc &actor = combat_actor( start, true );
    actor.set_attitude( NPCATT_NULL );
    actor.set_guard_pos( actor.pos_abs() );
    actor.set_mission( NPC_MISSION_GUARD );
    actor.set_mutation( trait_IGNORE_SOUND );
    const tripoint_abs_ms sound = actor.pos_abs() + point( 0, 5 );
    scene.here.ter_set( start + point::south, ter_t_wall );
    lab_refresh();
    REQUIRE_FALSE( actor.sees( scene.here, scene.here.get_bub( sound ) ) );
    actor.push_ai_sound_alert( sound, sounds::sound_t::combat, 20 );
    REQUIRE( actor.has_ai_sound_alerts() );
    actor.set_moves( 100 );
    actor.move();
    CHECK_FALSE( actor.has_ai_sound_alerts() );
    CHECK( actor.pos_bub() == start );
    CHECK( actor.get_moves() < 100 );
}

TEST_CASE( "A visible mobile opponent crossing the scan boundary remains a purpose",
           "[npc_combat_pursuit]" )
{
    combat_scene scene;
    npc &actor = combat_actor();
    for( const int distance : {
             7, 8, 9
         } ) {
        CAPTURE( distance );
        const tripoint_bub_ms origin = actor.pos_bub();
        scene.player.setpos( scene.here, origin + point( distance, 0 ) );
        lab_refresh();
        REQUIRE( actor.sees( scene.here, scene.player ) );
        actor.set_moves( 100 );
        actor.move();
        CHECK( actor.current_target() == &scene.player );
        CHECK( actor.pos_bub().x() > origin.x() );
        CHECK( actor.get_moves() < 100 );
        CHECK_FALSE( actor.has_omt_destination() );
        calendar::turn += 1_turns;
    }
}

TEST_CASE( "A seen enemy behind glass is neither a free step nor a permanent route storm",
           "[npc_combat_pursuit]" )
{
    combat_scene scene;
    npc &actor = combat_actor();
    for( const auto &p : scene.here.points_in_radius( start, 1 ) ) {
        if( p != start ) {
            scene.here.ter_set( p, ter_t_reinforced_glass );
        }
    }
    lab_refresh();
    REQUIRE( actor.sees( scene.here, scene.player ) );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    for( int i = 0; i < 32; ++i ) {
        run_npc_turn( actor );
        REQUIRE( actor.pos_bub() == start );
        REQUIRE_FALSE( actor.has_effect( effect_npc_suspend ) );
    }
    CAPTURE( work.routes, work.approach, work.deferred, work.decisions );
    CHECK( work.approach > 0 );
    CHECK( work.routes <= 6 );
    CHECK( work.unpaid == 0 );
    CHECK_FALSE( actor.has_omt_destination() );

    const tripoint_bub_ms east = start + point::east;
    scene.here.ter_set( east, ter_t_door_glass_c );
    lab_refresh();
    REQUIRE( actor.sees( scene.here, scene.player ) );
    actor.set_moves( 135 );
    actor.move();
    CHECK( actor.pos_bub() == start );
    CHECK( scene.here.passable( east ) );
    CHECK( actor.get_moves() == 35 );
    actor.move();
    CHECK( actor.pos_bub() == east );
    CHECK( actor.get_moves() < 0 );
}

TEST_CASE( "Visible pursuit can pass round a short transparent obstruction",
           "[npc_combat_pursuit]" )
{
    combat_scene scene;
    npc &actor = combat_actor();
    for( int y = -2; y <= 2; ++y ) {
        scene.here.ter_set( start + point( 3, y ), ter_t_reinforced_glass );
    }
    lab_refresh();
    REQUIRE( actor.sees( scene.here, scene.player ) );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    run_npc_turns( actor, 16, [&]( const npc & who ) {
        return rl_dist( who.pos_bub(), scene.player.pos_bub() ) == 1;
    } );
    CAPTURE( actor.pos_bub(), work.routes, work.reused, work.unpaid );
    CHECK( rl_dist( actor.pos_bub(), scene.player.pos_bub() ) == 1 );
    CHECK( work.reused > 0 );
    CHECK( work.unpaid == 0 );
}

TEST_CASE( "Two pursuers clear one doorway without repeating a paid lap",
           "[npc_combat_passage]" )
{
    const bool reverse = GENERATE( false, true );
    const bool rebuild = GENERATE( false, true );
    combat_scene scene;
    // Keep the stimulus alive and stationary through the observation period.
    scene.player.toggle_trait( trait_DEBUG_NODMG );
    on_out_of_scope restore_damage( [&]() {
        scene.player.toggle_trait( trait_DEBUG_NODMG );
    } );
    const tripoint_bub_ms door = start + point( 3, 0 );
    for( int y = -12; y <= 12; ++y ) {
        scene.here.ter_set( door + point( 0, y ), y == 0 ? ter_t_door_glass_c :
                            ter_t_reinforced_glass );
    }
    const point side = reverse ? point::south : point::north;
    std::array<npc *, 2> actors = { &combat_actor( start + side ), &combat_actor( start - side ) };
    lab_refresh();
    std::array<std::vector<tripoint_bub_ms>, 2> tracks;
    for( size_t i = 0; i < actors.size(); ++i ) {
        REQUIRE( actors[i]->sees( scene.here, scene.player ) );
        tracks[i].push_back( actors[i]->pos_bub() );
    }
    REQUIRE( actors[0]->is_ally( *actors[1] ) );
    lab_contact contacts;
    contacts.focus = &scene.player;
    get_event_bus().subscribe( &contacts );
    int rebuilt = 0;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    for( int turn = 1; turn <= 32; ++turn ) {
        calendar::turn += 1_turns;
        if( rebuild ) {
            for( npc *actor : actors ) {
                if( !actor->path.empty() ) {
                    actor->path.clear();
                    ++rebuilt;
                }
            }
        }
        process_monsters_and_npcs_turn_for_test();
        for( size_t i = 0; i < actors.size(); ++i ) {
            const tripoint_bub_ms p = actors[i]->pos_bub();
            if( tracks[i].back() != p ) {
                tracks[i].push_back( p );
            }
        }
    }
    CAPTURE( reverse, rebuilt, work.routes, work.unpaid, tracks[0], tracks[1] );
    CHECK( ( rebuilt > 0 ) == rebuild );
    CHECK( work.unpaid == 0 );
    REQUIRE( scene.player.pos_bub() == start + point( 9, 0 ) );
    CHECK( scene.here.passable( door ) );
    for( size_t i = 0; i < actors.size(); ++i ) {
        const auto &track = tracks[i];
        CHECK( std::count( track.begin(), track.end(), door ) == 1 );
        CHECK( rl_dist( track.back(), scene.player.pos_bub() ) == 1 );
        CHECK( contacts.attempts.count( actors[i]->getID() ) == 1 );
        CHECK_FALSE( actors[i]->has_effect( effect_npc_suspend ) );
        for( const auto &p : track ) {
            CHECK( std::count( track.begin(), track.end(), p ) <= 2 );
        }
    }
}

TEST_CASE( "Private pursuit has no authority over posts, noncombatants or follower rules",
           "[npc_combat_pursuit]" )
{
    combat_scene scene;
    npc &actor = combat_actor( start, true );
    SECTION( "a guard retains the same post" ) {
        actor.set_attitude( NPCATT_NULL );
        actor.set_guard_pos( actor.pos_abs() );
        actor.set_mission( NPC_MISSION_GUARD );
    }
    SECTION( "no order to attack" ) {
        actor.set_fac( faction_free_merchants );
        actor.set_attitude( NPCATT_NULL );
        REQUIRE_FALSE( actor.guaranteed_hostile() );
    }
    SECTION( "forbidden engagement" ) {
        actor.rules.set_flag( ally_rule::forbid_engage );
        spawn_test_monster( "mon_zombie", start + point( 0, 7 ) );
    }
    const auto duty = actor.get_guard_post();
    lab_refresh();
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    run_npc_turn( actor );
    CHECK( actor.current_target() != &scene.player );
    CHECK( actor.get_guard_post() == duty );
    CHECK( work.approach == 0 );
    CHECK( work.unpaid == 0 );
}

TEST_CASE( "Local pursuit only uses identified opponents and yields to danger",
           "[npc_combat_pursuit]" )
{
    combat_scene scene( 7 );
    npc &actor = combat_actor();
    SECTION( "a visible tile is insufficient, including with another enemy in view" ) {
        scene.player.set_mutation( trait_DEBUG_CLOAK );
        monster &zombie = spawn_test_monster( "mon_zombie", start + point( 0, 4 ) );
        lab_refresh();
        REQUIRE( actor.sees( scene.here, scene.player.pos_bub() ) );
        REQUIRE_FALSE( actor.sees( scene.here, scene.player ) );
        REQUIRE( actor.sees( scene.here, zombie ) );
        actor.regen_ai_cache();
        CHECK( actor.current_target() == &zombie );
        const npc_attack_melee knife( *actor.get_wielded_item() );
        for( const npc_attack_rating &rating : knife.all_evaluations( actor, &zombie ) ) {
            CHECK_FALSE( ( rating.value() && rating.target() == scene.player.pos_bub() ) );
        }
    }
    SECTION( "a new adjacent attacker preempts an elective approach" ) {
        lab_refresh();
        actor.set_moves( 100 );
        actor.move();
        REQUIRE( actor.current_target() == &scene.player );
        const tripoint_bub_ms current = actor.pos_bub();
        monster &zombie = spawn_test_monster( "mon_zombie", current + point::south );
        calendar::turn += 1_turns;
        actor.set_moves( 100 );
        actor.move();
        CHECK( actor.current_target() == &zombie );
        CHECK( actor.pos_bub() == current );
        CHECK( actor.get_moves() < 100 );
    }
    SECTION( "a guard's existing post has precedence over a distant target" ) {
        actor.set_guard_pos( actor.pos_abs() );
        actor.set_mission( NPC_MISSION_GUARD );
        const auto post = actor.get_guard_post();
        lab_refresh();
        REQUIRE( actor.sees( scene.here, scene.player ) );
        REQUIRE( actor.guaranteed_hostile() );
        run_npc_turns( actor, 3 );
        CHECK( actor.pos_bub() == start );
        CHECK( actor.get_guard_post() == post );
        CHECK_FALSE( actor.has_omt_destination() );
    }
}

TEST_CASE( "A crowded loaded pass rotates first pursuit requests without moving actors out of order",
           "[npc_combat_pursuit][npc_combat_budget]" )
{
    combat_scene scene;
    scene.player.setpos( scene.here, start );
    std::vector<npc *> actors;
    const bool reverse = GENERATE( false, true );
    std::array<point, 4> axes = { point::east, point::west, point::north, point::south };
    if( reverse ) {
        std::reverse( axes.begin(), axes.end() );
    }
    for( const auto &axis : axes ) {
        for( int i = -7; i <= 7; i += 2 ) {
            const tripoint_bub_ms p = start + axis * 10 + point( axis.y, axis.x ) * ( reverse ? -i : i );
            actors.push_back( &combat_actor( p ) );
        }
    }
    lab_refresh();
    const time_point first = calendar::turn;
    for( const npc *actor : actors ) {
        REQUIRE( actor->sees( scene.here, scene.player ) );
    }
    for( int i = 0; i < 4; ++i ) {
        npc_combat_probe::counts work;
        const npc_combat_probe::scope probe( &work );
        process_monsters_and_npcs_turn_for_test();
        CAPTURE( i, work.approach, work.deferred, work.reused, work.decisions );
        CHECK( work.approach <= 8 );
        CHECK( work.unpaid == 0 );
        calendar::turn += 1_turns;
    }
    int served = 0;
    for( const npc *actor : actors ) {
        served += actor->local_combat && actor->local_combat->route.served >= first;
    }
    CHECK( served == 32 );
}

TEST_CASE( "An ordered attack charges setup only as setup", "[npc_combat_orders]" )
{
    combat_scene scene( 2 );
    // Admit the already accepted local order. No request or response loop.
    override_option commands( "LLM_INTENT_ENABLE", "true" );
    npc &actor = combat_actor( start, true );
    scene.player.setpos( scene.here, start + point( -2, 0 ) );
    monster &zombie = spawn_test_monster( "mon_zombie", start + point( 4, 0 ) );
    const tripoint_bub_ms east = start + point::east;
    for( int y = -5; y <= 5; ++y ) {
        scene.here.ter_set( east + point( 0, y ), ter_t_reinforced_glass );
    }
    scene.here.ter_set( east, ter_t_door_glass_c );
    actor.rules.clear_flag( ally_rule::close_doors );
    actor.rules.clear_flag( ally_rule::avoid_doors );
    lab_refresh();
    REQUIRE( actor.sees( scene.here, zombie ) );
    actor.set_llm_intent_legend_map( "combat-door", { { 'a', g->shared_from( zombie ) } } );
    actor.set_llm_intent_actions( {}, "combat-door", "a" );
    const int hp = zombie.get_hp();
    actor.set_moves( 135 );
    actor.move();
    REQUIRE( actor.current_target() == &zombie );
    REQUIRE( scene.here.passable( east ) );
    CHECK( actor.pos_bub() == start );
    CHECK( actor.get_moves() == 35 );
    CHECK( actor.has_active_llm_action_status() );
    CHECK( zombie.get_hp() == hp );

    SECTION( "a paid approach still leaves a live request, a swing completes it" ) {
        for( int i = 0; i < 3; ++i ) {
            calendar::turn += 1_turns;
            actor.set_moves( 100 );
            const tripoint_bub_ms before = actor.pos_bub();
            actor.move();
            REQUIRE( actor.pos_bub() != before );
            REQUIRE( actor.has_active_llm_action_status() );
        }
        REQUIRE( actor.is_adjacent( &zombie, true ) );
        actor.set_moves( 100 );
        actor.move();
        CHECK( actor.get_moves() < 100 );
        CHECK_FALSE( actor.has_active_llm_action_status() );
    }
    SECTION( "a newer order cancels the setup" ) {
        actor.set_llm_intent_actions( { llm_intent_action::wait_here }, "new-order", "" );
        CHECK_FALSE( actor.has_active_llm_action_status() );
        actor.set_moves( 100 );
        actor.move();
        CHECK( zombie.get_hp() == hp );
    }
    actor.clear_llm_intent_actions();
}

TEST_CASE( "An attack cannot transfer to the next occupant of its destination",
           "[npc_combat_orders]" )
{
    const bool throwing = GENERATE( false, true );
    combat_scene scene( 1 );
    npc &actor = combat_actor();
    if( throwing ) {
        actor.set_wielded_item( item( itype_rock, calendar::turn, 2 ) );
    }
    lab_refresh();
    actor.regen_ai_cache();
    REQUIRE( actor.current_target() == &scene.player );
    if( throwing ) {
        scene.player.setpos( scene.here, start + point( 10, 0 ) );
        lab_refresh();
    }
    const int64_t original = actor.get_wielded_item()->uid().get_value();
    actor.set_moves( 135 );
    const npc_action action = actor.method_of_attack();
    REQUIRE( actor.get_current_attack() );
    if( throwing ) {
        REQUIRE( dynamic_cast<npc_attack_throw *>( actor.get_current_attack().get() ) );
    }
    const tripoint_bub_ms target = actor.get_current_attack_evaluation().target();
    REQUIRE( target == scene.player.pos_bub() );
    scene.player.setpos( scene.here, start + point( 6, 0 ) );
    monster &replacement = spawn_test_monster( "mon_zombie", target );
    REQUIRE( actor.sees( scene.here, replacement ) );
    REQUIRE( actor.attitude_to( replacement ) == Creature::Attitude::HOSTILE );
    const int hp = replacement.get_hp();
    actor.execute_action( action );
    CHECK( actor.get_moves() == 0 );
    CHECK( actor.pos_bub() == start );
    CHECK( replacement.get_hp() == hp );
    CHECK_FALSE( actor.get_current_attack() );
    REQUIRE( actor.get_wielded_item() );
    CHECK( actor.get_wielded_item()->uid().get_value() == original );
    if( throwing ) {
        CHECK( actor.get_wielded_item()->count() == 2 );
    }
}

TEST_CASE( "An accepted letter stays bound when a different target is available",
           "[npc_combat_orders]" )
{
    combat_scene scene( 3 );
    override_option commands( "LLM_INTENT_ENABLE", "true" );
    npc &actor = combat_actor( start, true );
    scene.player.setpos( scene.here, start + point( -2, 0 ) );
    monster &ordered = spawn_test_monster( "mon_zombie", start + point( 5, 0 ) );
    monster &closer = spawn_test_monster( "mon_zombie", start + point::south );
    actor.set_llm_intent_legend_map( "combat-letter", { { 'z', g->shared_from( ordered ) } } );
    actor.set_llm_intent_actions( {}, "combat-letter", "z" );
    scene.here.ter_set( start + point( 2, 0 ), ter_t_wall );
    lab_refresh();
    REQUIRE_FALSE( actor.sees( scene.here, ordered ) );
    REQUIRE( actor.sees( scene.here, closer ) );
    actor.set_moves( 135 );
    actor.move();
    CHECK( actor.current_target() == &closer );
    CHECK( actor.get_moves() < 135 );
    CHECK( actor.has_active_llm_action_status() );
    CHECK( actor.attitude_to( scene.player ) == Creature::Attitude::FRIENDLY );
    actor.clear_llm_intent_actions();
}

TEST_CASE( "Immediate danger interrupts both an order and a pending reply", "[npc_combat_orders]" )
{
    const bool pending = GENERATE( true, false );
    combat_scene scene( 3 );
    override_option commands( "LLM_INTENT_ENABLE", "true" );
    npc &actor = combat_actor( start, true );
    scene.player.setpos( scene.here, start + point( -2, 0 ) );
    monster &ordered = spawn_test_monster( "mon_zombie", start + point::east );
    const int hp = ordered.get_hp();
    if( pending ) {
        actor.set_llm_intent_response_pending( true );
    } else {
        actor.set_llm_intent_legend_map( "combat-fire", { { 'a', g->shared_from( ordered ) } } );
        actor.set_llm_intent_actions( {}, "combat-fire", "a" );
    }
    REQUIRE( scene.here.add_field( start, fd_fire, 3 ) );
    lab_refresh();
    REQUIRE( actor.sees_dangerous_field( start ) );
    REQUIRE( actor.sees( scene.here, ordered ) );
    actor.set_moves( 135 );
    actor.move();
    CAPTURE( pending, actor.pos_bub() );
    CHECK( actor.pos_bub() != start );
    CHECK_FALSE( actor.sees_dangerous_field( actor.pos_bub() ) );
    CHECK( actor.get_moves() < 135 );
    CHECK( ordered.get_hp() == hp );
    actor.set_llm_intent_response_pending( false );
    actor.clear_llm_intent_actions();
}

TEST_CASE( "A personal camp return keeps its parent when the route is impossible",
           "[npc_combat_camp]" )
{
    const bool sealed = GENERATE( true, false );
    combat_scene scene( 3 );
    npc &actor = combat_actor( start, true );
    actor.set_attitude( NPCATT_NULL );
    actor.set_mission( NPC_MISSION_CAMP_RESIDENT );
    const tripoint_abs_omt origin = actor.pos_abs_omt();
    const tripoint_abs_omt goal = origin + point( 3, 0 );
    actor.assigned_camp = goal;
    std::map<tripoint_abs_omt, oter_id> old;
    const on_out_of_scope restore( [&]() {
        for( const auto &entry : old ) {
            overmap_buffer.ter_set( entry.first, entry.second );
        }
    } );
    for( int x = -1; x <= 3; ++x ) {
        for( int y = -1; y <= 1; ++y ) {
            const tripoint_abs_omt p = origin + point( x, y );
            old.emplace( p, overmap_buffer.ter( p ) );
            overmap_buffer.ter_set( p, sealed && p != origin && x <= 1 ?
                                    oter_id( "river_center" ) : oter_id( "field" ) );
        }
    }
    REQUIRE( overmap_buffer.get_travel_path( origin, goal,
             overmap_path_params::for_npc() ).points.empty() == sealed );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    for( int i = 0; i < ( sealed ? 32 : 6 ); ++i ) {
        actor.set_moves( 100 );
        actor.move();
        CAPTURE( i, actor.pos_bub(), actor.get_committed_goal(), actor.goal, work.personal_routes );
        CHECK( actor.get_moves() < 100 );
        REQUIRE( actor.assigned_camp == goal );
        REQUIRE( actor.mission == NPC_MISSION_CAMP_RESIDENT );
        CHECK( actor.goal == goal );
        if( sealed ) {
            REQUIRE( actor.pos_bub() == start );
            REQUIRE( actor.omt_path.empty() );
        }
        calendar::turn += 1_turns;
    }
    CAPTURE( work.personal_routes, work.routes, actor.get_committed_goal() );
    CHECK( work.personal_routes >= 1 );
    CHECK( work.personal_routes <= ( sealed ? 6 : 1 ) );
    if( sealed ) {
        overmap_buffer.ter_set( origin + point::east, oter_id( "field" ) );
        actor.set_moves( 100 );
        actor.move();
        CHECK( actor.get_moves() < 100 );
    }
    CHECK( actor.pos_bub().x() > start.x() );
    REQUIRE_FALSE( actor.omt_path.empty() );
    CHECK( actor.omt_path.front() == goal );
}

TEST_CASE( "Failing to reach a zombie confers no knowledge of the avatar",
           "[npc_combat_fallback]" )
{
    const int side = GENERATE( -1, 1, 0 );
    const bool follower = side == 0;
    combat_scene scene( 9 );
    scene.player.setpos( scene.here, start + point( 0, follower ? 9 : 7 * side ) );
    if( !follower ) {
        scene.player.set_mutation( trait_DEBUG_CLOAK );
    }
    npc &actor = combat_actor( start, follower );
    const tripoint_bub_ms location = start + point( 4, 0 );
    monster &zombie = spawn_test_monster( "mon_zombie", location );
    for( const tripoint_bub_ms &p : scene.here.points_in_radius( location, 1 ) ) {
        if( p != location ) {
            scene.here.ter_set( p, ter_t_reinforced_glass );
        }
    }
    lab_refresh();
    REQUIRE( actor.sees( scene.here, scene.player ) == follower );
    REQUIRE( actor.sees( scene.here, zombie ) );
    npc_attack_melee knife( *actor.get_wielded_item() );
    REQUIRE( knife.evaluate( actor, &zombie ).value() );
    actor.set_moves( 135 );
    CHECK_FALSE( knife.use( actor, location ) );
    if( follower ) {
        CHECK( actor.pos_bub().y() > start.y() );
    } else {
        CHECK( actor.pos_bub() == start );
        CHECK( actor.path.empty() );
    }
    CHECK( actor.get_moves() < 135 );
}

TEST_CASE( "Two unseen departures have the same local investigation",
           "[npc_combat_memory]" )
{
    const auto arm = []( int side, bool heard ) {
        combat_scene scene( 9 );
        rng_set_engine_seed( Catch::rngSeed() );
        npc &actor = combat_actor();
        lab_refresh();
        actor.set_moves( 100 );
        actor.move();
        REQUIRE( actor.current_target() == &scene.player );
        REQUIRE( actor.pos_bub().x() > start.x() );
        const tripoint_bub_ms initial = actor.pos_bub();
        for( int y = -10; y <= 10; ++y ) {
            scene.here.ter_set( start + point( 6, y ), ter_t_wall );
        }
        scene.player.setpos( scene.here, start + point( 9, side * 4 ) );
        lab_refresh();
        REQUIRE_FALSE( actor.sees( scene.here, scene.player ) );
        REQUIRE_FALSE( actor.sees( scene.here, start + point( 9, 0 ) ) );
        if( heard ) {
            const tripoint_bub_ms noise = initial + point( 0, 5 );
            scene.here.ter_set( noise + point::north, ter_t_wall );
            lab_refresh();
            REQUIRE_FALSE( actor.sees( scene.here, noise ) );
            actor.push_ai_sound_alert( scene.here.get_abs( noise ), sounds::sound_t::combat, 25 );
        }
        npc_combat_probe::counts work;
        const npc_combat_probe::scope probe( &work );
        std::vector<tripoint_bub_ms> trail;
        for( int i = 0; i < 2; ++i ) {
            calendar::turn += 1_turns;
            actor.set_moves( 100 );
            actor.move();
            CAPTURE( side, heard, i, actor.pos_bub(), work.searches );
            REQUIRE_FALSE( actor.sees( scene.here, scene.player ) );
            CHECK_FALSE( actor.current_target() );
            CHECK( actor.get_moves() < 100 );
            CHECK_FALSE( actor.has_omt_destination() );
            trail.push_back( actor.pos_bub() );
        }
        if( !heard ) {
            CHECK( trail.front().x() > initial.x() );
            CHECK( work.searches == 2 );
            CHECK( work.routes == 0 );
        } else {
            CHECK( trail.front().y() > initial.y() );
            CHECK( work.searches == 0 );
        }
        return trail;
    };
    const std::vector<tripoint_bub_ms> left = arm( -1, false );
    CHECK( arm( 1, false ) == left );
    CHECK( arm( 1, true ) != left );
}

TEST_CASE( "A lost hostile is released, displaced by duty or acquired again by sight",
           "[npc_combat_memory]" )
{
    combat_scene scene( 9 );
    npc &actor = combat_actor();
    lab_refresh();
    actor.set_moves( 100 );
    actor.move();
    REQUIRE( actor.current_target() == &scene.player );
    REQUIRE_FALSE( actor.path.empty() );
    const tripoint_bub_ms initial = actor.pos_bub();
    const tripoint_bub_ms old_target = scene.player.pos_bub();
    scene.player.set_mutation( trait_DEBUG_CLOAK );
    calendar::turn += 1_turns;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    SECTION( "the old area is in plain view" ) {
        lab_refresh();
        REQUIRE( actor.sees( scene.here, old_target ) );
        REQUIRE_FALSE( actor.sees( scene.here, scene.player ) );
        actor.set_moves( 100 );
        actor.move();
        CHECK_FALSE( actor.current_target() );
        CHECK( actor.path.empty() );
        CHECK( actor.pos_bub() == initial );
        CHECK( work.searches == 0 );
        scene.player.unset_mutation( trait_DEBUG_CLOAK );
        lab_refresh();
        calendar::turn += 1_turns;
        actor.set_moves( 100 );
        actor.move();
        CHECK( actor.current_target() == &scene.player );
        CHECK( actor.pos_bub().x() > initial.x() );
    }
    SECTION( "switching to a post ends the chase" ) {
        actor.set_attitude( NPCATT_NULL );
        actor.set_guard_pos( actor.pos_abs() );
        actor.set_mission( NPC_MISSION_GUARD );
        actor.set_moves( 100 );
        actor.move();
        CHECK( actor.pos_bub() == initial );
        CHECK( actor.path.empty() );
        CHECK( work.searches == 0 );
    }
    SECTION( "a long interruption does not start a search" ) {
        scene.here.ter_set( start + point( 6, 0 ), ter_t_wall );
        lab_refresh();
        calendar::turn += 12_turns;
        actor.set_moves( 100 );
        actor.move();
        CHECK_FALSE( actor.current_target() );
        CHECK( work.searches == 0 );
    }
}

TEST_CASE( "A visibly escaping opponent can break pursuit without suppressing defense",
           "[npc_combat_memory]" )
{
    combat_scene scene( 7 );
    npc &actor = combat_actor();
    std::vector<tripoint_bub_ms> trail;
    for( int i = 0; i < 5; ++i ) {
        scene.player.setpos( scene.here, actor.pos_bub() + point( 7 + i, 0 ) );
        lab_refresh();
        actor.set_moves( 100 );
        actor.move();
        REQUIRE( actor.get_moves() < 100 );
        trail.push_back( actor.pos_bub() );
        calendar::turn += 1_turns;
    }
    CAPTURE( trail );
    CHECK( trail[2].x() > trail[1].x() );
    CHECK( trail[4] == trail[3] );
    scene.player.setpos( scene.here, actor.pos_bub() + point::east );
    lab_refresh();
    actor.set_moves( 135 );
    actor.move();
    CHECK( actor.current_target() == &scene.player );
    CHECK( actor.get_moves() < 135 );
    CHECK( actor.pos_bub() == trail.back() );
}

TEST_CASE( "An absent, foreign or expired observation cannot authorize a search",
           "[npc_combat_memory]" )
{
    combat_scene scene( 9 );
    npc &actor = combat_actor();
    lab_refresh();
    const auto encode = [&actor]() {
        std::ostringstream stream;
        JsonOut out( stream );
        actor.serialize( out );
        return stream.str();
    };
    const std::string old_format = encode();
    REQUIRE( old_format.find( "combat_sighting" ) == std::string::npos );
    actor.set_moves( 100 );
    actor.move();
    REQUIRE( actor.local_combat );
    REQUIRE( actor.local_combat->seen );
    std::string saved = encode();
    REQUIRE( saved.find( "combat_sighting" ) != std::string::npos );
    SECTION( "the old format clears any existing transient state" ) {
        saved = old_format;
    }
    SECTION( "self as the recorded subject is invalid" ) {
        actor.local_combat->seen->id = actor.getID();
        saved = encode();
    }
    SECTION( "the original deadline has elapsed" ) {
        calendar::turn += 5_turns;
    }
    restore_on_out_of_scope<int> version( savegame_loading_version );
    savegame_loading_version = savegame_version;
    actor.setID( character_id(), true );
    actor.deserialize( json_loader::from_string( saved ).get_object() );
    CHECK_FALSE( actor.local_combat );
}

namespace
{
npc &combat_shooter( combat_scene &scene )
{
    scene.player.setpos( scene.here, start + point( -3, 0 ) );
    npc &actor = combat_actor( start, true );
    arm_shooter( actor, itype_usp_9mm );
    actor.rules.set_flag( ally_rule::use_guns );
    actor.rules.clear_flag( ally_rule::use_silent );
    actor.rules.clear_flag( ally_rule::avoid_friendly_fire );
    actor.rules.engagement = combat_engagement::ALL;
    actor.recoil = 0;
    actor.set_moves( 135 );
    REQUIRE( actor.get_wielded_item() );
    REQUIRE( actor.get_wielded_item()->ammo_remaining() > 0 );
    return actor;
}
} // namespace

TEST_CASE( "Threat assessment sees past an ally but respects the current obstruction",
           "[npc_combat_assessment]" )
{
    const bool human = GENERATE( true, false );
    combat_scene scene( human ? 4 : 7 );
    npc &observer = combat_actor();
    const tripoint_bub_ms between = start + point( 2, 0 );
    const ter_id ground = scene.here.ter( between );
    const Creature *subject = &scene.player;
    if( !human ) {
        scene.player.set_mutation( trait_DEBUG_CLOAK );
        subject = &spawn_test_monster( "mon_zombie", start + point( 4, 0 ) );
    }
    const auto assess = [&]() {
        lab_refresh();
        REQUIRE( observer.sees( scene.here, *subject ) );
        observer.regen_ai_cache();
        return observer.current_target();
    };
    REQUIRE( assess() == subject );
    npc &ally = combat_actor( between );
    REQUIRE( get_creature_tracker().creature_at<npc>( between ) == &ally );
    CHECK( assess() == subject );
    ally.setpos( scene.here, between + point::south );
    scene.here.ter_set( between, ter_t_door_glass_c );
    REQUIRE( scene.here.impassable( between ) );
    CHECK( assess() == nullptr );
    scene.here.ter_set( between, ground );
    CHECK( assess() == subject );
}

TEST_CASE( "A newly occupied firing lane invalidates even a permissive attack",
           "[npc_combat_fire]" )
{
    const int crossing = GENERATE( 2, 8 );
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point( 6, 0 );
    monster &target = spawn_test_monster( "mon_zombie", location );
    lab_refresh();
    shooter.regen_ai_cache();
    REQUIRE( shooter.sees( scene.here, target ) );
    item &gun = *shooter.get_wielded_item();
    const int ammo = gun.ammo_remaining();
    REQUIRE( gun.gun_range( &shooter ) >= crossing );
    const npc_attack_gun shot( gun, gun.gun_current_mode() );
    REQUIRE( shot.evaluate( shooter, &target ).value() );
    shooter.rules.engagement = combat_engagement::NO_MOVE;
    scene.player.setpos( scene.here, start + point( crossing, 0 ) );
    lab_refresh();
    REQUIRE( shooter.sees( scene.here, scene.player ) );
    CHECK_FALSE( shot.use( shooter, location ) );
    CHECK( gun.ammo_remaining() == ammo );
    CHECK( shooter.get_moves() < 135 );
    CHECK( shooter.pos_bub() == start );
    scene.player.setpos( scene.here, start + point( -3, 0 ) );
    lab_refresh();
    calendar::turn += 1_turns;
    shooter.set_moves( 135 );
    shooter.recoil = 0;
    CHECK( shot.use( shooter, location ) );
    CHECK( gun.ammo_remaining() == ammo - 1 );
    CHECK( shooter.get_moves() < 135 );
    CHECK( shooter.pos_bub() == start );
}

TEST_CASE( "Direct gun use rechecks the creature and current weapon rules",
           "[npc_combat_fire]" )
{
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point( 5, 0 );
    monster &target = spawn_test_monster( "mon_zombie", location );
    lab_refresh();
    shooter.regen_ai_cache();
    item &gun = *shooter.get_wielded_item();
    const int ammo = gun.ammo_remaining();
    const npc_attack_gun shot( gun, gun.gun_current_mode() );
    REQUIRE( shot.evaluate( shooter, &target ).value() );
    SECTION( "the target moves" ) {
        target.setpos( scene.here, location + point::south );
    }
    SECTION( "gun permission withdrawn" ) {
        shooter.rules.clear_flag( ally_rule::use_guns );
    }
    SECTION( "quiet order" ) {
        shooter.rules.set_flag( ally_rule::use_silent );
        REQUIRE_FALSE( gun.is_silent() );
    }
    CHECK_FALSE( shot.use( shooter, location ) );
    CHECK( gun.ammo_remaining() == ammo );
    CHECK( shooter.get_moves() < 135 );
}

TEST_CASE( "Nominal shot inspection agrees with controlled native collisions without firing",
           "[npc_combat_fire][npc_combat_material]" )
{
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point( 4, 0 );
    const tripoint_bub_ms between = start + point( 2, 0 );
    item &gun = *shooter.get_wielded_item();
    const auto fire = [&]( int speed ) {
        projectile round;
        round.speed = speed;
        round.range = 4;
        round.impact = gun.gun_damage();
        round.proj_effects = gun.ammo_effects();
        round.critical_multiplier = gun.ammo_data()->ammo->critical_multiplier;
        dealt_projectile_attack attack;
        projectile_attack( attack, round, start, location, dispersion_sources(), &shooter, nullptr );
        return attack.end_point;
    };
    const auto inspect = [&]( int speed ) {
        std::ostringstream before;
        before << rng_get_engine();
        const int moves = shooter.get_moves();
        const int ammo = gun.ammo_remaining();
        const double recoil = shooter.recoil;
        const ter_id material = scene.here.ter( between );
        const std::string sound = sounds::sound_at( between );
        const npc_fire::assessment lane = npc_fire::inspect( shooter, gun, start, location, speed );
        std::ostringstream after;
        after << rng_get_engine();
        CHECK( before.str() == after.str() );
        CHECK( shooter.get_moves() == moves );
        CHECK( gun.ammo_remaining() == ammo );
        CHECK( shooter.recoil == recoil );
        CHECK( scene.here.ter( between ) == material );
        CHECK( sounds::sound_at( between ) == sound );
        if( lane.result != npc_fire::lane::clear ) {
            CHECK( lane.at == between );
        }
        return lane.result;
    };
    SECTION( "unobstructed" ) {
        lab_refresh();
        REQUIRE( inspect( 1000 ) == npc_fire::lane::clear );
        CHECK( fire( 1000 ) == location );
    }
    SECTION( "opaque hard wall" ) {
        scene.here.ter_set( between, ter_t_wall );
        lab_refresh();
        REQUIRE( inspect( 1000 ) == npc_fire::lane::stopped );
        CHECK( fire( 1000 ) != location );
    }
    SECTION( "a transparent fence is speed dependent" ) {
        const int speed = GENERATE( 10, 1000 );
        scene.here.ter_set( between, ter_t_chainfence );
        lab_refresh();
        REQUIRE( scene.here.impassable( between ) );
        REQUIRE( scene.here.is_transparent( between ) );
        const npc_fire::lane expected = speed < 200 ? npc_fire::lane::stopped : npc_fire::lane::clear;
        REQUIRE( inspect( speed ) == expected );
        CHECK( ( fire( speed ) == location ) == ( speed >= 200 ) );
    }
    SECTION( "reinforced glass has a distribution" ) {
        scene.here.ter_set( between, ter_t_reinforced_glass );
        lab_refresh();
        REQUIRE( inspect( 1000 ) == npc_fire::lane::uncertain );
        int crossed = 0;
        restore_on_out_of_scope<cata_default_random_engine> restore( rng_get_engine() );
        for( const unsigned seed : {
                 17u, 211u, 20261216u
             } ) {
            rng_set_engine_seed( seed );
            int through = 0;
            for( int i = 0; i < 16; ++i ) {
                scene.here.ter_set( between, ter_t_reinforced_glass );
                through += fire( 1000 ) == location;
            }
            std::cout << "NPC_GLASS " << seed << " " << through << "/16\n";
            crossed += through;
        }
        CAPTURE( crossed, gun.gun_damage().total_damage() );
        CHECK( crossed > 0 );
        CHECK( crossed < 48 );
    }
}

TEST_CASE( "An unidentified body cannot become a targeting or safety oracle", "[npc_combat_fire]" )
{
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    item &gun = *shooter.get_wielded_item();
    const tripoint_bub_ms location = start + point( 5, 0 );
    scene.player.setpos( scene.here, start + point( 2, 0 ) );
    scene.player.set_mutation( trait_DEBUG_CLOAK );
    lab_refresh();
    REQUIRE_FALSE( shooter.sees( scene.here, scene.player ) );
    CHECK( npc_fire::inspect( shooter, gun, start, location ).result == npc_fire::lane::clear );
    shooter.set_fac( faction_hells_raiders );
    shooter.set_attitude( NPCATT_KILL );
    REQUIRE( shooter.attitude_to( scene.player ) == Creature::Attitude::HOSTILE );
    const npc_attack_gun shot( gun, gun.gun_current_mode() );
    CHECK_FALSE( shot.evaluate( shooter, &scene.player ).value() );
}

TEST_CASE( "A ready follower fires through the ordinary decision and motor", "[npc_combat_fire]" )
{
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    monster &target = spawn_test_monster( "mon_zombie", start + point( 5, 0 ) );
    lab_refresh();
    REQUIRE( shooter.sees( scene.here, target ) );
    const int ammo = shooter.get_wielded_item()->ammo_remaining();
    shooter.move();
    REQUIRE( shooter.get_wielded_item() );
    CHECK( shooter.get_wielded_item()->ammo_remaining() == ammo - 1 );
    CHECK( shooter.get_moves() < 135 );
    CHECK( shooter.pos_bub() == start );
}

TEST_CASE( "An ally crossing after a paid aim vetoes the next live opportunity",
           "[npc_combat_fire][npc_combat_crossing]" )
{
    const bool crosses = GENERATE( false, true );
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point( 6, 0 );
    monster &target = spawn_test_monster( "mon_zombie", location );
    lab_refresh();
    const int ammo = shooter.get_wielded_item()->ammo_remaining();
    shooter.recoil = MAX_RECOIL;
    shooter.set_moves( 0 );
    run_npc_turn( shooter );
    REQUIRE( shooter.current_target() == &target );
    REQUIRE( shooter.pos_bub() == start );
    REQUIRE( shooter.recoil < MAX_RECOIL );
    REQUIRE( shooter.get_wielded_item()->ammo_remaining() == ammo );
    const tripoint_bub_ms original = scene.player.pos_bub();
    if( crosses ) {
        scene.player.setpos( scene.here, start + point( 2, 0 ) );
    }
    lab_refresh();
    REQUIRE( shooter.sees( scene.here, scene.player ) );
    REQUIRE( shooter.sees( scene.here, target ) );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    const auto fired = [ammo]( const npc & who ) {
        return who.get_wielded_item() && who.get_wielded_item()->ammo_remaining() < ammo;
    };
    run_npc_turns( shooter, 8, fired );
    REQUIRE( work.rays > 0 );
    REQUIRE( shooter.pos_bub() == start );
    if( crosses ) {
        REQUIRE( shooter.get_wielded_item()->ammo_remaining() == ammo );
        scene.player.setpos( scene.here, original );
        lab_refresh();
        run_npc_turns( shooter, 8, fired );
    }
    CHECK( fired( shooter ) );
    CHECK( work.unpaid == 0 );
}

TEST_CASE( "A clear centerline does not overrule the existing dispersion check",
           "[npc_combat_fire]" )
{
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point( 6, 0 );
    spawn_test_monster( "mon_zombie", location );
    scene.player.setpos( scene.here, start + point::south_east );
    shooter.rules.set_flag( ally_rule::avoid_friendly_fire );
    shooter.rules.engagement = combat_engagement::NO_MOVE;
    lab_refresh();
    shooter.regen_ai_cache();
    shooter.recoil = MAX_RECOIL;
    item &gun = *shooter.get_wielded_item();
    const int ammo = gun.ammo_remaining();
    REQUIRE( npc_fire::inspect( shooter, gun, start, location ).result == npc_fire::lane::clear );
    REQUIRE_FALSE( shooter.wont_hit_friend( location, gun, false ) );
    CHECK_FALSE( npc_attack_gun( gun, gun.gun_current_mode() ).use( shooter, location ) );
    CHECK( gun.ammo_remaining() == ammo );
    CHECK( shooter.get_moves() < 135 );
    CHECK( shooter.recoil < MAX_RECOIL );
    // A crossing during that paid aim still vetoes every subsequent shot.
    scene.player.setpos( scene.here, start + point::east );
    lab_refresh();
    shooter.set_moves( 100 );
    REQUIRE( npc_fire::inspect( shooter, gun, start, location ).result == npc_fire::lane::bystander );
    CHECK_FALSE( npc_attack_gun( gun, gun.gun_current_mode() ).use( shooter, location ) );
    CHECK( gun.ammo_remaining() == ammo );
}

TEST_CASE( "A blocked follower pays for an opening and uses it on a later decision",
           "[npc_combat_position]" )
{
    const int side = GENERATE( -1, 1 );
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point( 6, 0 );
    monster &target = spawn_test_monster( "mon_zombie", location );
    scene.player.setpos( scene.here, start + point::east );
    scene.here.furn_set( start + point( 2, side ), furn_f_counter );
    lab_refresh();
    REQUIRE( shooter.sees( scene.here, target ) );
    item &gun = *shooter.get_wielded_item();
    const int ammo = gun.ammo_remaining();
    REQUIRE( npc_fire::inspect( shooter, gun, start, location ).result == npc_fire::lane::bystander );
    const tripoint_bub_ms covered = start + point( 1, side );
    REQUIRE( scene.here.obstacle_coverage( location, covered ) > 0 );
    REQUIRE( npc_fire::inspect( shooter, gun, covered, location ).result == npc_fire::lane::clear );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    shooter.move();
    CAPTURE( side, shooter.pos_bub(), work.positions, work.routes, work.rays, work.cells );
    CHECK( gun.ammo_remaining() == ammo );
    CHECK( shooter.get_moves() < 135 );
    REQUIRE( shooter.pos_bub() != start );
    CHECK( scene.here.obstacle_coverage( location, shooter.pos_bub() ) > 0 );
    CHECK( work.positions <= 8 );
    CHECK( work.rays <= 4 );
    CHECK( work.routes == 0 );
    const tripoint_bub_ms opening = shooter.pos_bub();
    REQUIRE( npc_fire::inspect( shooter, gun, opening, location ).result == npc_fire::lane::clear );
    for( int i = 0; i < 8 && gun.ammo_remaining() == ammo; ++i ) {
        const double before = shooter.recoil;
        run_npc_turn( shooter );
        CHECK( ( gun.ammo_remaining() < ammo || shooter.recoil < before ) );
        CHECK( shooter.pos_bub() == opening );
    }
    CHECK( gun.ammo_remaining() < ammo );
    CHECK( work.unpaid == 0 );
}

TEST_CASE( "Only failed optional firing steps back off while the actual lane is checked again",
           "[npc_combat_position][npc_combat_retry]" )
{
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point( 6, 0 );
    spawn_test_monster( "mon_zombie", location );
    scene.player.setpos( scene.here, start + point( 2, 0 ) );
    scene.here.furn_set( start + point( 2, 1 ), furn_f_counter );
    lab_refresh();
    item &gun = *shooter.get_wielded_item();
    const int ammo = gun.ammo_remaining();
    const npc_attack_gun shot( gun, gun.gun_current_mode() );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    for( int i = 0; i < 32; ++i ) {
        shooter.set_moves( 135 );
        const int checked = work.rays;
        REQUIRE_FALSE( shot.use( shooter, location ) );
        CHECK( work.rays > checked );
        CHECK( shooter.get_moves() < 135 );
        CHECK( gun.ammo_remaining() == ammo );
        CHECK( shooter.pos_bub() == start );
        calendar::turn += 1_turns;
    }
    CAPTURE( work.rays, work.positions );
    CHECK( work.positions > 0 );
    CHECK( work.positions <= 6 * 8 );
    CHECK( work.rays <= 32 + 6 * 3 );
    shooter.set_moves( 135 );
    SECTION( "a clear line permits an immediate ready shot" ) {
        shooter.recoil = 0;
        scene.player.setpos( scene.here, start + point::west );
        lab_refresh();
        CHECK( shot.use( shooter, location ) );
        CHECK( gun.ammo_remaining() == ammo - 1 );
        CHECK( shooter.pos_bub() == start );
    }
    SECTION( "an ally still in the lane moved enough to allow a paid sidestep" ) {
        scene.player.setpos( scene.here, start + point::east );
        lab_refresh();
        REQUIRE( npc_fire::inspect( shooter, gun, start + point::south_east,
                                    location ).result == npc_fire::lane::clear );
        CHECK_FALSE( shot.use( shooter, location ) );
        CHECK( gun.ammo_remaining() == ammo );
        CHECK( shooter.pos_bub() != start );
    }
    CHECK( shooter.get_moves() < 135 );
}

TEST_CASE( "A firing opening is subordinate to duty and to the physical edge",
           "[npc_combat_position]" )
{
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point( 6, 0 );
    monster &target = spawn_test_monster( "mon_zombie", location );
    scene.player.setpos( scene.here, start + point::east );
    scene.here.furn_set( start + point( 2, 1 ), furn_f_counter );
    lab_refresh();
    REQUIRE( npc_fire::inspect( shooter, *shooter.get_wielded_item(), start + point::south_east,
                                location ).result == npc_fire::lane::clear );
    zone_manager &zones = zone_manager::get_manager();
    bool zone = false;
    SECTION( "the nominal trajectory returns to the blocked row from every side" ) {
        scene.player.setpos( scene.here, start + point( 2, 0 ) );
        for( const auto &p : scene.here.points_in_radius( start, 1 ) ) {
            if( p != start ) {
                const auto line = scene.here.find_clear_path( p, location );
                REQUIRE( std::find( line.begin(), line.end(), scene.player.pos_bub() ) != line.end() );
            }
        }
    }
    SECTION( "a guard keeps the post" ) {
        shooter.set_guard_pos( shooter.pos_abs() );
        shooter.set_mission( NPC_MISSION_GUARD_ALLY );
    }
    SECTION( "stationary free fire" ) {
        shooter.rules.engagement = combat_engagement::FREE_FIRE;
    }
    SECTION( "wait for the leader" ) {
        shooter.set_attitude( NPCATT_WAIT );
    }
    SECTION( "no-go edges" ) {
        zones.add( "hold", zone_type_NPC_NO_GO, shooter.get_fac_id(), false, true,
                   shooter.pos_abs() + tripoint::north_west, shooter.pos_abs() + tripoint::south_east );
        zones.cache_data();
        zone = true;
    }
    SECTION( "a short leash with the only opening outside" ) {
        scene.player.setpos( scene.here, start + point( 2, 0 ) );
        const tripoint_bub_ms beyond = start + point::south_west;
        REQUIRE( npc_local_combat::legal_step( shooter, beyond ) );
        shooter.rules.set_flag( ally_rule::follow_close );
        shooter.rules.set_flag( ally_rule::follow_distance_2 );
        REQUIRE_FALSE( npc_local_combat::legal_step( shooter, beyond ) );
        for( const auto &p : scene.here.points_in_radius( start, 1 ) ) {
            if( p.y() != start.y() && p.x() >= start.x() ) {
                scene.here.ter_set( p, ter_t_reinforced_glass );
            }
        }
    }
    SECTION( "closed doors, dangerous edges and slow ground" ) {
        shooter.rules.set_flag( ally_rule::avoid_doors );
        shooter.rules.set_flag( ally_rule::avoid_locks );
        for( const auto &p : scene.here.points_in_radius( start, 1 ) ) {
            if( p.y() == start.y() ) {
                continue;
            }
            if( p.x() < start.x() ) {
                scene.here.ter_set( p, ter_t_door_locked );
            } else if( p.x() == start.x() ) {
                scene.here.add_field( p, fd_fire, 3 );
            } else {
                scene.here.furn_set( p, furn_f_counter );
            }
        }
    }
    lab_refresh();
    item &gun = *shooter.get_wielded_item();
    const int ammo = gun.ammo_remaining();
    const auto path = shooter.path;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    CHECK( shooter.sees( scene.here, target ) );
    const npc_attack_gun shot( gun, gun.gun_current_mode() );
    for( int i = 0; i < 3; ++i ) {
        shooter.set_moves( 135 );
        CHECK_FALSE( shot.use( shooter, location ) );
        CHECK( shooter.get_moves() < 135 );
        CHECK( gun.ammo_remaining() == ammo );
        CHECK( shooter.pos_bub() == start );
        CHECK( shooter.path == path );
        calendar::turn += 1_turns;
    }
    if( shooter.is_guarding() || shooter.get_attitude() == NPCATT_WAIT ||
        shooter.rules.engagement == combat_engagement::FREE_FIRE ) {
        CHECK( work.positions == 0 );
    }
    if( zone ) {
        zones.clear();
        zones.cache_data();
    }
}

TEST_CASE( "An emergency firing step must buy both separation and an opening",
           "[npc_combat_position]" )
{
    combat_scene scene;
    npc &shooter = combat_shooter( scene );
    const tripoint_bub_ms location = start + point::east;
    spawn_test_monster( "mon_zombie", location );
    scene.player.setpos( scene.here, start + point( 4, 0 ) );
    lab_refresh();
    item &gun = *shooter.get_wielded_item();
    const npc_attack_gun shot( gun, gun.gun_current_mode() );
    const int ammo = gun.ammo_remaining();
    REQUIRE( npc_fire::inspect( shooter, gun, start, location ).result == npc_fire::lane::bystander );
    CHECK_FALSE( shot.use( shooter, location ) );
    CHECK( gun.ammo_remaining() == ammo );
    CHECK( shooter.get_moves() < 135 );
    REQUIRE( rl_dist( shooter.pos_bub(), location ) > 1 );
    CHECK( npc_fire::inspect( shooter, gun, shooter.pos_bub(),
                              location ).result == npc_fire::lane::clear );
    calendar::turn += 1_turns;
    shooter.set_moves( 135 );
    shooter.recoil = 0;
    CHECK( shot.use( shooter, location ) );
    CHECK( gun.ammo_remaining() == ammo - 1 );
}

TEST_CASE( "Optional position work rotates while final shot refusals remain mandatory",
           "[npc_combat_position][npc_combat_budget]" )
{
    const bool churn = GENERATE( false, true );
    combat_scene scene;
    std::vector<npc *> actors;
    actors.reserve( 32 );
    const auto add = [&]( int index ) {
        const tripoint_bub_ms p( 14 + ( index % 4 ) * 27, 8 + ( index / 4 ) * 13, 0 );
        npc &actor = combat_actor( p );
        arm_shooter( actor, itype_usp_9mm );
        actor.rules.set_flag( ally_rule::use_guns );
        actor.rules.clear_flag( ally_rule::hold_the_line );
        for( const auto &edge : scene.here.points_in_radius( p, 1 ) ) {
            if( edge != p ) {
                scene.here.ter_set( edge, ter_t_reinforced_glass );
            }
        }
        spawn_test_monster( "mon_zombie", p + point( 6, 0 ) );
        return &actor;
    };
    for( int i = 0; i < 32; ++i ) {
        actors.push_back( add( churn ? 31 - i : i ) );
    }
    lab_refresh();
    const time_point first = calendar::turn;
    for( int turn = 0; turn < ( churn ? 5 : 4 ); ++turn ) {
        if( churn && turn == 1 ) {
            actors.back()->set_mission( NPC_MISSION_GUARD );
            actors.back() = add( 32 );
            lab_refresh();
        }
        npc_combat_budget budget;
        npc_combat_probe::counts work;
        const npc_combat_probe::scope probe( &work );
        for( npc *actor : actors ) {
            item &gun = *actor->get_wielded_item();
            const tripoint_bub_ms origin = actor->pos_bub();
            const tripoint_bub_ms to = origin + point( 6, 0 );
            const int ammo = gun.ammo_remaining();
            actor->set_moves( 135 );
            CHECK_FALSE( npc_attack_gun( gun, gun.gun_current_mode() ).use( *actor, to ) );
            CHECK( actor->pos_bub() == origin );
            CHECK( actor->get_moves() < 135 );
            CHECK( gun.ammo_remaining() == ammo );
        }
        CAPTURE( churn, turn, work.rays, work.positions, work.cells );
        CHECK( work.rays == 32 );
        CHECK( work.positions > 0 );
        CHECK( work.positions <= 64 );
        CHECK( work.routes == 0 );
        calendar::turn += 1_turns;
    }
    for( npc *actor : actors ) {
        REQUIRE( actor->local_combat );
        CHECK( actor->local_combat->position.served >= first );
    }
}

TEST_CASE( "A complete parry is still an attack without a damaging hit", "[npc_combat_parry]" )
{
    class defending_npc : public standard_npc
    {
        public:
            bool block_hit( Creature *, bodypart_id &, damage_instance &damage ) override {
                damage = damage_instance();
                return true;
            }
    };
    combat_scene scene( 1 );
    defending_npc defender;
    defender.setpos( scene.here, start );
    defender.set_attitude( NPCATT_NULL );
    REQUIRE_FALSE( defender.guaranteed_hostile() );
    REQUIRE_FALSE( defender.hit_by_player );
    const int hp = defender.get_hp();
    dealt_damage_instance dealt;
    defender.deal_melee_hit( &scene.player, 10, false,
                             damage_instance( damage_bash, 10 ), dealt );
    CHECK( dealt.fully_blocked );
    CHECK( dealt.total_damage() == 0 );
    CHECK( defender.get_hp() == hp );
    CHECK( defender.hit_by_player );
    CHECK( defender.attitude_to( scene.player ) == Creature::Attitude::HOSTILE );
}

TEST_CASE( "Temporary flight distinguishes a personal enemy from a frightening stranger",
           "[npc_combat_flight][npc_combat_personal_flight]" )
{
    combat_scene scene( 5 );
    npc &actor = combat_actor();
    actor.set_fac( faction_free_merchants );
    actor.set_attitude( NPCATT_NULL );
    arm_shooter( scene.player, itype_M24 );
    lab_refresh();
    REQUIRE_FALSE( actor.guaranteed_hostile() );
    SECTION( "a previously committed attacker can still tell which way to run" ) {
        actor.set_attitude( NPCATT_KILL );
        REQUIRE( actor.guaranteed_hostile() );
        actor.set_attitude( NPCATT_FLEE_TEMP );
        REQUIRE( actor.has_effect( effect_npc_flee_player ) );
        REQUIRE( actor.sees( scene.here, scene.player ) );
        actor.regen_ai_cache();
        CHECK( actor.current_target() == &scene.player );
        CHECK( actor.danger_assessment() > 0 );
        actor.set_moves( 135 );
        actor.move();
        CHECK( actor.get_moves() < 135 );
        CHECK( actor.get_attitude() == NPCATT_FLEE_TEMP );
        CHECK( actor.pos_bub().x() <= start.x() );
    }
    SECTION( "being scared cannot authorize attacking a neutral player" ) {
        actor.set_attitude( NPCATT_FLEE_TEMP );
        scene.player.setpos( scene.here, start + point::east );
        lab_refresh();
        REQUIRE( actor.sees( scene.here, scene.player ) );
        const int before = melee::get_stats().attack_count;
        actor.set_moves( 135 );
        actor.move();
        CHECK( actor.get_moves() < 135 );
        CHECK_FALSE( actor.guaranteed_hostile() );
        CHECK( actor.current_target() != &scene.player );
        CHECK( melee::get_stats().attack_count == before );
    }
    SECTION( "an unseen opponent cannot provide a fresh escape direction" ) {
        actor.set_attitude( NPCATT_KILL );
        actor.set_attitude( NPCATT_FLEE_TEMP );
        scene.player.set_mutation( trait_DEBUG_CLOAK );
        lab_refresh();
        REQUIRE_FALSE( actor.sees( scene.here, scene.player ) );
        actor.regen_ai_cache();
        CHECK_FALSE( actor.current_target() );
    }
}

TEST_CASE( "Recognizing an enemy cannot cancel active flight", "[npc_combat_flight]" )
{
    combat_scene scene( 4 );
    npc &actor = combat_actor();
    actor.set_attitude( NPCATT_FLEE_TEMP );
    lab_refresh();
    REQUIRE( actor.has_effect( effect_npc_flee_player ) );
    REQUIRE( actor.guaranteed_hostile() );
    REQUIRE( actor.sees( scene.here, scene.player ) );
    SECTION( "a cornered fighter can defend against an adjacent opponent" ) {
        scene.player.setpos( scene.here, start + point::east );
        lab_refresh();
        const int before = melee::get_stats().attack_count;
        actor.set_moves( 135 );
        actor.move();
        CHECK( actor.get_moves() < 135 );
        CHECK( actor.current_target() == &scene.player );
        CHECK( actor.get_attitude() == NPCATT_FLEE_TEMP );
        CHECK( melee::get_stats().attack_count == before + 1 );
        return;
    }
    SECTION( "escape remains in force until the effect expires" ) {
        const int distance = rl_dist( actor.pos_bub(), scene.player.pos_bub() );
        actor.set_moves( 135 );
        actor.move();
        CHECK( actor.get_moves() < 135 );
        CHECK( actor.get_attitude() == NPCATT_FLEE_TEMP );
        CHECK( rl_dist( actor.pos_bub(), scene.player.pos_bub() ) >= distance );
        calendar::turn += 1_turns;
        actor.remove_effect( effect_npc_flee_player );
        actor.set_moves( 135 );
        actor.move();
        CHECK( actor.get_moves() < 135 );
        CHECK( actor.get_attitude() == NPCATT_KILL );
    }
}

namespace
{
struct follower_pair {
    restore_on_out_of_scope<std::set<character_id>> roster{ get_avatar().follower_ids };
    npc *lead;
    npc *partner;
    monster *target;

    explicit follower_pair( combat_scene &scene, bool reverse ) {
        scene.player.setpos( scene.here, start + point( -1, 2 ) );
        const auto join = []( const point & offset ) {
            npc &who = combat_actor( start + offset, true );
            who.rules.engagement = combat_engagement::ALL;
            who.rules.clear_flag( ally_rule::hold_the_line );
            g->add_npc_follower( who.getID() );
            who.set_moves( 100 );
            return &who;
        };
        if( reverse ) {
            partner = join( point::east );
            lead = join( point::south );
        } else {
            lead = join( point::south );
            partner = join( point::east );
        }
        target = &spawn_test_monster( "mon_zombie_brute", start + point( 5, 3 ) );
        lab_refresh();
        REQUIRE( lead->sees( scene.here, *target ) );
        REQUIRE( partner->sees( scene.here, *target ) );
        REQUIRE( lead->sees( scene.here, *partner ) );
        REQUIRE( partner->sees( scene.here, *lead ) );
    }
};
} // namespace

TEST_CASE( "A close melee follower keeps a grabbed player's retreat open when a flank is free",
           "[npc_combat_squad][npc_follow_egress]" )
{
    const int dx = GENERATE( -1, 1 );
    const std::string arm = GENERATE( "straight", "diagonal", "free", "occupied" );
    const bool occupied = arm == "occupied";
    const bool grabbed = arm != "free";
    CAPTURE( dx, arm );
    combat_scene scene;
    restore_on_out_of_scope<std::set<character_id>> roster( scene.player.follower_ids );
    npc &who = combat_actor( start, true );
    g->add_npc_follower( who.getID() );
    who.rules.engagement = combat_engagement::ALL;
    who.rules.clear_flag( ally_rule::hold_the_line );
    who.rules.set_flag( ally_rule::follow_close );
    who.rules.set_flag( ally_rule::follow_distance_2 );
    who.set_moves( 100 );
    const auto behind = start + point( dx, 1 );
    const auto beside = start + point( dx, 0 );
    scene.player.setpos( scene.here, arm == "diagonal" ? beside : behind );
    lab_refresh();
    REQUIRE( who.sees( scene.here, scene.player ) );
    who.regen_ai_cache();
    calendar::turn += 1_turns;
    scene.player.setpos( scene.here, start + point( dx * 2, 1 ) );
    if( grabbed ) {
        scene.player.add_effect( efftype_id( "grabbed" ), 10_turns, bodypart_id( "torso" ) );
    }
    REQUIRE( scene.player.has_flag( json_character_flag( "GRAB" ) ) == grabbed );
    if( occupied ) {
        combat_actor( beside, true );
    }
    monster &threat = spawn_test_monster( "mon_zombie", start + point( dx * 3, 2 ) );
    lab_refresh();
    REQUIRE( npc_local_combat::legal_step( who, beside ) == !occupied );
    REQUIRE( who.sees( scene.here, scene.player ) );
    REQUIRE( who.sees( scene.here, threat ) );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    {
        const npc_tactics::pass roster_pass;
        who.move();
    }
    CAPTURE( who.pos_bub(), who.path, work.positions );
    CHECK( who.current_target() == &threat );
    CHECK( who.get_moves() < 100 );
    REQUIRE( who.pos_bub() == ( arm == "straight" ? beside : behind ) );
    CHECK( work.positions <= 8 );
    if( arm == "straight" ) {
        // The player can still be breaking a grab. Do not cut behind
        // them on the next step after keeping the first one clear.
        calendar::turn += 1_turns;
        who.set_moves( 100 );
        const int checked = work.positions;
        const npc_tactics::pass roster_pass;
        who.move();
        CHECK( who.pos_bub() == start + point( dx * 2, 0 ) );
        CHECK( who.get_moves() < 100 );
        CHECK( work.positions <= checked + 8 );
    }
}

TEST_CASE( "Two followers avoid stepping onto an observed committed approach",
           "[npc_combat_squad]" )
{
    const bool reverse = GENERATE( false, true );
    combat_scene scene;
    follower_pair pair( scene, reverse );
    npc &first = *pair.lead;
    npc &second = *pair.partner;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    first.move();
    CAPTURE( first.pos_bub(), first.path, first.get_moves(), first.mem_combat.formation_distance );
    REQUIRE( first.current_target() == pair.target );
    REQUIRE( first.pos_bub() != start + point::south );
    REQUIRE( first.path.size() >= 2 );
    const tripoint_bub_ms promised = first.path.front();
    const tripoint_bub_ms from = second.pos_bub();
    const int distance = rl_dist( from, pair.target->pos_bub() );
    second.move();
    CAPTURE( reverse, second.pos_bub(), second.path, promised, work.claims, work.positions,
             second.mem_combat.formation_distance, second.get_cached_friends().size() );
    REQUIRE( second.current_target() == pair.target );
    CHECK( second.get_moves() < 100 );
    CHECK( rl_dist( second.pos_bub(), pair.target->pos_bub() ) < distance );
    CHECK( second.pos_bub() != promised );
    CHECK( first.path.front() == promised );
    CHECK( work.claims > 0 );
    CHECK( work.positions <= 8 );
    const tripoint_bub_ms paid = second.pos_bub();
    const int remaining = second.get_moves();
    calendar::turn += 1_turns;
    first.set_moves( 100 );
    first.move();
    CHECK( first.pos_bub() == promised );
    CHECK( first.get_moves() < 100 );
    CHECK( second.pos_bub() == paid );
    CHECK( second.get_moves() == remaining );
}

TEST_CASE( "Approach hints require a current witnessed step and a shared order",
           "[npc_combat_squad]" )
{
    combat_scene scene;
    follower_pair pair( scene, false );
    npc &first = *pair.lead;
    npc &second = *pair.partner;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    first.move();
    REQUIRE( first.current_target() == pair.target );
    REQUIRE( first.local_combat );
    REQUIRE( first.local_combat->stride );
    const tripoint_bub_ms projected = first.path.front();
    SECTION( "the leader released the owner" ) {
        g->remove_npc_follower( first.getID() );
    }
    SECTION( "the observer is friendly but no longer on the roster" ) {
        g->remove_npc_follower( second.getID() );
    }
    SECTION( "the original path was withdrawn" ) {
        first.path.clear();
    }
    SECTION( "the movement is stale" ) {
        calendar::turn += 2_turns;
    }
    SECTION( "the owner has a new guard job" ) {
        first.set_guard_pos( first.pos_abs() );
        first.set_mission( NPC_MISSION_GUARD_ALLY );
    }
    SECTION( "the owner has fallen asleep" ) {
        first.fall_asleep( 5_minutes );
        REQUIRE( first.in_sleep_state() );
    }
    SECTION( "the owner can no longer be seen" ) {
        first.set_mutation( trait_DEBUG_CLOAK );
        REQUIRE_FALSE( second.sees( scene.here, first ) );
    }
    SECTION( "the same actor no longer holds the same target" ) {
        first.set_attitude( NPCATT_WAIT );
        REQUIRE_FALSE( bool( first.local_combat && first.local_combat->stride ) );
    }
    SECTION( "the original target has moved" ) {
        pair.target->setpos( scene.here, start + point( 4, 3 ) );
        lab_refresh();
    }
    SECTION( "the owner died" ) {
        first.die( &scene.here, nullptr );
        REQUIRE( first.is_dead() );
    }
    second.move();
    CAPTURE( projected, second.pos_bub(), second.get_moves(), work.claims );
    CHECK( second.current_target() == pair.target );
    CHECK( second.pos_bub() == projected );
    CHECK( second.get_moves() < 100 );
    CHECK( work.claims == 0 );
    CHECK( work.positions == 0 );
}

TEST_CASE( "Separate lanes still let both followers strike a dangerous zombie",
           "[npc_combat_squad]" )
{
    combat_scene scene;
    follower_pair pair( scene, false );
    npc &first = *pair.lead;
    npc &second = *pair.partner;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    SECTION( "parallel lanes cost no position search" ) {
        pair.target->setpos( scene.here, start + point( 4, 0 ) );
        lab_refresh();
        first.move();
        second.move();
        CHECK( first.current_target() == pair.target );
        CHECK( second.current_target() == pair.target );
        REQUIRE_FALSE( first.path.empty() );
        CHECK( second.pos_bub() != first.path.front() );
        CHECK( work.claims == 0 );
        CHECK( work.positions == 0 );
    }
    SECTION( "both followers commit real attacks against the same dangerous foe" ) {
        bool lead_struck = false;
        bool partner_struck = false;
        for( int turn = 0; turn < 8 && !( lead_struck && partner_struck ); ++turn ) {
            for( npc *member : {
                     &first, &second
                 } ) {
                const int before = melee::get_stats().attack_count;
                member->set_moves( 100 );
                member->move();
                REQUIRE( member->get_moves() < 100 );
                REQUIRE( member->current_target() == pair.target );
                if( melee::get_stats().attack_count > before ) {
                    ( member == &first ? lead_struck : partner_struck ) = true;
                }
            }
            calendar::turn += 1_turns;
        }
        CHECK( lead_struck );
        CHECK( partner_struck );
    }
}

TEST_CASE( "An adjacent personal threat can interrupt a joint zombie approach",
           "[npc_combat_squad][npc_combat_mixed]" )
{
    combat_scene scene;
    follower_pair pair( scene, false );
    npc &first = *pair.lead;
    npc &second = *pair.partner;
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    const bool shared = GENERATE( true, false );
    if( !shared ) {
        g->remove_npc_follower( first.getID() );
    }
    CAPTURE( shared );
    first.move();
    REQUIRE( first.current_target() == pair.target );
    const tripoint_bub_ms before = second.pos_bub();
    npc &enemy = combat_actor( before + point::north );
    lab_refresh();
    REQUIRE( second.sees( scene.here, enemy ) );
    REQUIRE( second.attitude_to( enemy ) == Creature::Attitude::HOSTILE );
    npc_attack_melee blade( *second.get_wielded_item() );
    const npc_attack_rating choice = blade.evaluate( second, pair.target );
    REQUIRE( choice.value() );
    CHECK( choice.target() == enemy.pos_bub() );
    const int attacks = melee::get_stats().attack_count;
    second.move();
    // The brute can remain the largest perceived danger. The immediate
    // melee opportunity and the strategic threat are distinct.
    CHECK( second.current_target() == pair.target );
    CHECK( second.pos_bub() == before );
    CHECK( second.get_moves() < 100 );
    CHECK( melee::get_stats().attack_count == attacks + 1 );
    CHECK( work.claims == 0 );
}

TEST_CASE( "Native human movement and melee spend real stamina once", "[npc_combat_exertion]" )
{
    combat_scene scene( 9 );
    npc &actor = combat_actor();
    lab_refresh();
    const int full = actor.get_stamina_max();
    REQUIRE( actor.get_stamina() == full );
    const tripoint_bub_ms to = start + point::east;
    actor.set_moves( 135 );

    SECTION( "a step costs exactly the ordinary character leg cost" ) {
        const int cost = actor.run_cost( scene.here.combined_movecost( start, to ), false );
        actor.burn_move_stamina( cost );
        const int expected = actor.get_stamina();
        actor.set_stamina( full );
        actor.move_to( to );
        REQUIRE( actor.pos_bub() == to );
        CHECK( actor.get_moves() == 135 - cost );
        CHECK( actor.get_stamina() < full );
        CHECK( actor.get_stamina() == expected );
    }
    SECTION( "a recursive displacement is not voluntary walking" ) {
        std::set<tripoint_bub_ms> avoid{ start + point::west };
        actor.move_to( to, true, &avoid );
        REQUIRE( actor.pos_bub() == to );
        CHECK( actor.get_stamina() == full );
    }
    SECTION( "sealed pursuit spends time without exertion" ) {
        for( const auto &p : scene.here.points_in_radius( start, 1 ) ) {
            if( p != start ) {
                scene.here.ter_set( p, ter_t_reinforced_glass );
            }
        }
        lab_refresh();
        npc_combat_probe::counts work;
        const npc_combat_probe::scope probe( &work );
        actor.move();
        REQUIRE( work.approach == 1 );
        CHECK( actor.get_moves() == 0 );
        CHECK( actor.get_stamina() == full );
    }
    SECTION( "one swing consumes the ordinary arm cost even on a miss" ) {
        scene.player.setpos( scene.here, to );
        lab_refresh();
        actor.burn_energy_arms( actor.get_total_melee_stamina_cost() );
        const int expected = actor.get_stamina();
        actor.set_stamina( full );
        const melee_statistic_data before = melee::get_stats();
        actor.move();
        REQUIRE( melee::get_stats().attack_count == before.attack_count + 1 );
        CHECK( actor.get_moves() < 135 );
        CHECK( actor.get_stamina() < full );
        CHECK( actor.get_stamina() == expected );
        std::cout << "NPC_SWING hit=" << melee::get_stats().hit_count - before.hit_count
                  << " stamina=" << full - actor.get_stamina() << '\n';
    }
    SECTION( "dodge pays the normal cost and exhaustion removes the attempt" ) {
        actor.set_dodges_left( 1 );
        actor.mod_free_dodges_left( -actor.get_free_dodges_left() );
        REQUIRE( actor.can_try_dodge().success() );
        actor.on_try_dodge();
        CHECK( actor.get_stamina() < full );
        actor.set_stamina( 0 );
        CHECK_FALSE( actor.can_try_dodge( true ).success() );
    }
    SECTION( "the ordinary debug exemption still works" ) {
        actor.set_mutation( trait_DEBUG_STAMINA );
        actor.move_to( to );
        REQUIRE( actor.pos_bub() == to );
        CHECK( actor.get_stamina() == full );
    }
}

TEST_CASE( "Rest, sleep and catch-up recover the same stored reserve", "[npc_combat_exertion]" )
{
    combat_scene scene;
    npc &actor = combat_actor();
    const int full = actor.get_stamina_max();
    actor.on_unload();
    REQUIRE( actor.get_last_updated() == calendar::turn );
    const int tired = full / 5;
    actor.set_stamina( tired );
    CHECK( actor.get_stamina() == tired );
    SECTION( "a minute boundary does not refill an exhausted fighter" ) {
        calendar::turn += 1_minutes;
        REQUIRE( calendar::once_every( 1_minutes ) );
        actor.process_turn();
        CHECK( actor.get_stamina() < full );
    }
    SECTION( "catch-up applies each offscreen interval once" ) {
        const bool asleep = GENERATE( false, true );
        if( asleep ) {
            actor.fall_asleep( 10_minutes );
            REQUIRE( actor.in_sleep_state() );
        }
        const int attacks = melee::get_stats().attack_count;
        calendar::turn += 10_turns;
        actor.on_load( &scene.here );
        const int rested = actor.get_stamina();
        CAPTURE( asleep, tired, rested );
        CHECK( rested > tired );
        CHECK( rested < full );
        actor.on_load( &scene.here );
        CHECK( actor.get_stamina() == rested );
        CHECK( melee::get_stats().attack_count == attacks );
    }
    SECTION( "breathing encumbrance slows ordinary recovery" ) {
        actor.update_stamina( 10 );
        const int unimpeded = actor.get_stamina();
        actor.set_stamina( tired );
        REQUIRE( actor.wear_item( item( itype_scarf_fur ) ) );
        REQUIRE( actor.encumb( bodypart_id( "mouth" ) ) > 0 );
        actor.update_stamina( 10 );
        CHECK( actor.get_stamina() > tired );
        CHECK( actor.get_stamina() < unimpeded );
    }
    SECTION( "save and restore preserve depletion including zero" ) {
        const int stored = GENERATE( 0, 2345, 12000 );
        actor.set_stamina( stored );
        std::ostringstream stream;
        JsonOut out( stream );
        actor.serialize( out );
        std::string saved = stream.str();
        int expected = std::min( full, stored );
        SECTION( "the current field stores the actual reserve" ) {
        }
        SECTION( "an older save omitted stamina" ) {
            const size_t key = saved.find( "\"stamina\"" );
            REQUIRE( key != std::string::npos );
            const size_t next = saved.find( ',', key );
            REQUIRE( next != std::string::npos );
            saved.erase( key, next - key + 1 );
            expected = full;
        }
        actor.set_stamina( 1337 );
        restore_on_out_of_scope<int> version( savegame_loading_version );
        savegame_loading_version = savegame_version;
        actor.setID( character_id(), true );
        actor.deserialize( json_loader::from_string( saved ).get_object() );
        CHECK( actor.get_stamina() == expected );
    }
}

TEST_CASE( "A tired pursuer saves one defense, recovers, and still answers contact",
           "[npc_combat_reserve]" )
{
    combat_scene scene( 9 );
    npc &actor = combat_actor();
    lab_refresh();
    actor.on_unload();
    REQUIRE( actor.get_last_updated() == calendar::turn );
    const int minimum = actor.get_stamina_max() / 3;
    actor.set_stamina( minimum );
    npc_combat_probe::counts work;
    const npc_combat_probe::scope probe( &work );
    actor.set_moves( 135 );
    actor.move();
    REQUIRE( actor.current_target() == &scene.player );
    CHECK( actor.pos_bub() == start );
    CHECK( actor.get_moves() == 0 );
    CHECK( actor.get_stamina() == minimum );
    CHECK( work.approach == 0 );
    SECTION( "a little recovery cannot alternate one pursuit and one hold" ) {
        calendar::turn += 10_turns;
        actor.npc_update_body();
        REQUIRE( actor.get_stamina() > minimum );
        actor.set_moves( 135 );
        actor.move();
        CHECK( actor.pos_bub() == start );
        CHECK( work.approach == 0 );
        calendar::turn += 20_turns;
        actor.npc_update_body();
        REQUIRE( actor.get_stamina() > minimum + 500 );
        const int recovered = actor.get_stamina();
        actor.set_moves( 135 );
        actor.move();
        CHECK( actor.current_target() == &scene.player );
        CHECK( actor.pos_bub().x() > start.x() );
        CHECK( actor.get_stamina() < recovered );
        CHECK( work.approach == 1 );
    }
    SECTION( "a closing threat cannot disable immediate defense" ) {
        scene.player.setpos( scene.here, start + point::east );
        calendar::turn += 1_turns;
        lab_refresh();
        const int before = melee::get_stats().attack_count;
        actor.set_stamina( 20 );
        actor.set_moves( 135 );
        actor.move();
        CHECK( actor.current_target() == &scene.player );
        CHECK( actor.pos_bub() == start );
        CHECK( actor.get_moves() < 135 );
        CHECK( melee::get_stats().attack_count == before + 1 );
        CHECK( actor.get_stamina() == 0 );
    }
}

TEST_CASE( "Rest restrains optional follower pursuit while an accepted order stays live",
           "[npc_combat_reserve]" )
{
    const bool ordered = GENERATE( false, true );
    combat_scene scene;
    override_option commands( "LLM_INTENT_ENABLE", "true" );
    scene.player.setpos( scene.here, start + point( -2, 0 ) );
    npc &actor = combat_actor( start, true );
    actor.rules.engagement = combat_engagement::ALL;
    actor.rules.clear_flag( ally_rule::hold_the_line );
    const bool brute = !ordered && GENERATE( false, true );
    monster &foe = spawn_test_monster( brute ? "mon_zombie_brute" : "mon_zombie",
                                       start + point( 4, 0 ) );
    lab_refresh();
    actor.set_stamina( 2500 );
    if( ordered ) {
        actor.set_llm_intent_legend_map( "combat-tired", { { 'a', g->shared_from( foe ) } } );
        actor.set_llm_intent_actions( {}, "combat-tired", "a" );
    }
    actor.set_moves( 135 );
    actor.move();
    CAPTURE( ordered, actor.get_ai_danger(), actor.get_attitude(), actor.get_committed_goal(),
             actor.has_effect( effect_npc_run_away ), actor.mem_combat.formation_distance,
             npc_local_combat::can_position( actor ), actor.path );
    REQUIRE( actor.current_target() == &foe );
    CHECK( actor.get_moves() < 135 );
    if( ordered ) {
        CHECK( actor.has_active_llm_action_status() );
        CHECK( actor.pos_bub() != start );
        CHECK( actor.get_stamina() < 2500 );
        actor.clear_llm_intent_actions();
    } else if( brute ) {
        CHECK( actor.has_effect( effect_npc_run_away ) );
        CHECK( rl_dist( actor.pos_bub(), foe.pos_bub() ) > 4 );
        CHECK( actor.get_stamina() < 2500 );
    } else {
        CHECK( actor.pos_bub() == start );
        CHECK( actor.get_stamina() == 2500 );
    }
}
