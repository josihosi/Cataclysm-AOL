#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <vector>

#include "avatar.h"
#include "ballistics.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "creature.h"
#include "creature_tracker.h"
#include "dispersion.h"
#include "game.h"
#include "game_constants.h"
#include "item.h"
#include "item_location.h"
#include "itype.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "mapdata.h"
#include "monster.h"
#include "npc.h"
#include "npc_combat_helpers.h"
#include "options_helpers.h"
#include "player_helpers.h"
#include "projectile.h"
#include "projectile_obstacle.h"
#include "ranged.h"
#include "rng.h"
#include "sounds.h"
#include "type_id.h"
#include "vehicle.h"

namespace
{
const furn_str_id bags( "f_sandbag_half" );
const furn_str_id box( "f_cardboard_box" );
const itype_id pistol( "usp_9mm" );
const ter_str_id wall( "t_wall" );
const ter_str_id pane( "t_window" );
const ter_str_id fence( "t_fence_metal" );
const tripoint_bub_ms start( 60, 60, 0 );
using obstacle = projectile_exposure::obstacle;

struct cover_scene {
    override_option offline{ "LLM_INTENT_ENABLE", "false" };
    restore_on_out_of_scope<cata_default_random_engine> restore{ rng_get_engine() };
    restore_on_out_of_scope<time_point> clock{ calendar::turn };
    map &here = get_map();
    avatar &player = get_avatar();
    npc &other;
    projectile round;

    npc &place( const tripoint_bub_ms &where ) {
        clear_map_without_vision( 0, 1 );
        clear_avatar();
        set_time_to_day();
        player.setpos( here, start );
        npc &actor = spawn_npc( where.xy(), "test_talker" );
        lab_prepare( actor, faction_id( "hells_raiders" ), pistol );
        actor.setpos( here, where );
        actor.set_attitude( NPCATT_KILL );
        lab_refresh();
        return actor;
    }

    explicit cover_scene( const point &offset = point( 10, 0 ) ) : other( place( start + offset ) ) {
        arm_shooter( other, pistol );
        const item &gun = *other.get_wielded_item();
        round.speed = firearm_projectile_speed;
        round.impact = gun.gun_damage();
        round.range = gun.gun_range( &other );
        round.proj_effects = gun.ammo_effects();
        round.critical_multiplier = gun.ammo_data()->ammo->critical_multiplier;
        // Initialize the shared null drop before comparing seeded damage.
        REQUIRE( round.get_drop().is_null() );
        REQUIRE( round.range >= rl_dist( player.pos_bub(), other.pos_bub() ) );
        REQUIRE( get_creature_tracker().creature_at( other.pos_bub() ) == &other );
    }

    ~cover_scene() {
        clear_npcs();
        clear_vehicles();
        sounds::reset_sounds();
    }

    projectile_exposure read( const Character &from, const Creature &to ) const {
        const auto path = here.find_clear_path( from.pos_bub(), to.pos_bub() );
        REQUIRE_FALSE( path.empty() );
        REQUIRE( path.back() == to.pos_bub() );
        return projectile_exposure_at( here, from.pos_bub(), to, path, path.size() - 1, &from, true );
    }

    ranged_aim_preview preview( const Character &from, const Creature &to ) const {
        const auto path = here.find_clear_path( from.pos_bub(), to.pos_bub() );
        return ranged_aim_preview( from, to.pos_bub(), &to, path, &*other.get_wielded_item() );
    }

    void reset( Character &target ) const {
        target.set_all_parts_hp_to_max();
        target.set_pain( 0 );
        target.clear_effects();
        REQUIRE_FALSE( target.is_dead_state() );
        sounds::reset_sounds();
    }

    void fire( dealt_projectile_attack &hit, Character &from, const tripoint_bub_ms &to,
               unsigned seed, const dispersion_sources &dispersion = dispersion_sources() ) const {
        // The default weakpoint attack constructs a null item, which can consume RNG.
        const weakpoint_attack context;
        rng_set_engine_seed( seed );
        projectile_attack( hit, round, from.pos_bub(), to, dispersion, &from, nullptr, context );
    }
};
} // namespace

TEST_CASE( "Aiming confidence follows the actual incoming edge without changing aim speed",
           "[projectile_cover]" )
{
    const int side = GENERATE( -1, 1 );
    cover_scene scene( point( 10 * side, 0 ) );
    avatar &player = scene.player;
    npc &other = scene.other;
    const auto edge = start + point( side, 0 );
    const item &gun = *other.get_wielded_item();
    const dispersion_sources dispersion = other.total_gun_dispersion( gun, 240, 0 );
    const auto aim = [&]() {
        other.recoil = MAX_RECOIL;
        other.set_moves( 10 );
        other.aim( Target_attributes( other.pos_bub(), start ) );
        return std::make_pair( other.recoil, other.get_moves() );
    };
    const auto open_aim = aim();
    REQUIRE( open_aim.first < MAX_RECOIL );
    const auto incoming = scene.preview( other, player );
    const auto outgoing = scene.preview( player, other );
    REQUIRE( incoming.exposed == 1 );
    scene.here.furn_set( edge, bags );
    lab_refresh();
    REQUIRE( other.sees( scene.here, player ) );
    REQUIRE( player.sees( scene.here, other ) );
    CHECK( aim() == open_aim );
    const auto engine = rng_get_engine();
    const auto in = scene.preview( other, player );
    const auto out = scene.preview( player, other );
    CHECK( in.target.size == incoming.target.size );
    CHECK( in.target.size_in_moa == incoming.target.size_in_moa );
    CHECK( in.exposed == 0.5 );
    CHECK( out.exposed == 1.0 );
    CHECK( in.chance( dispersion, accuracy_grazing ) < incoming.chance( dispersion,
            accuracy_grazing ) );
    CHECK( out.chance( dispersion, accuracy_grazing ) == outgoing.chance( dispersion,
            accuracy_grazing ) );
    CHECK( in.chance( dispersion_sources(), accuracy_critical ) == 0.5 );
    CHECK( rng_get_engine() == engine );
    CHECK( scene.here.get_map_damage( edge ) == 0 );
    CHECK( scene.here.furn( edge ) == bags );
    const auto path = scene.here.find_clear_path( other.pos_bub(), start );
    CHECK( ranged_aim_preview( other, start, nullptr, path, &gun ).exposed == 1.0 );
    CHECK( projectile_exposure_at( scene.here, other.pos_bub(), player, path, path.size(), &other,
                                   true ).kind == obstacle::unknown );
    std::cout << "\nCOVER_PREVIEW side=" << side << " dispersion=" << dispersion
              << " incoming=" << incoming.chance( dispersion, accuracy_grazing ) << "/"
              << in.chance( dispersion, accuracy_grazing ) << " outgoing="
              << outgoing.chance( dispersion, accuracy_grazing ) << "/"
              << out.chance( dispersion, accuracy_grazing ) << " aim=" << open_aim.first << '\n';
    scene.here.furn_set( edge, furn_str_id::NULL_ID() );
    scene.here.ter_set( edge, wall );
    lab_refresh();
    CHECK( scene.preview( other, player ).chance( dispersion, accuracy_grazing ) == 0 );
}

TEST_CASE( "Mirrored projectile hits, actual barrier damage and concealment controls",
           "[projectile_cover]" )
{
    const int side = GENERATE( -1, 1 );
    cover_scene scene( point( 8 * side, 6 ) );
    const bool player_fires = GENERATE( false, true );
    Character &from = player_fires ? static_cast<Character &>( scene.player ) : scene.other;
    Character &to = player_fires ? static_cast<Character &>( scene.other ) : scene.player;
    map &here = scene.here;
    const auto path = here.find_clear_path( from.pos_bub(), to.pos_bub() );
    REQUIRE( path.size() > 3 );
    const auto edge = path[path.size() - 2];
    const auto near = path.front();
    dispersion_sources dispersion;
    dispersion.add_range( 360 );
    constexpr int n = 128;
    int hits = 0;
    int saved = 0;
    int damaged = 0;
    int lost = 0;
    double rolled = 0;
    for( int i = 0; i < n; ++i ) {
        const unsigned seed = 17 + i;
        CAPTURE( seed, player_fires, side, edge );
        rng_set_engine_seed( seed );
        const auto aim = projectile_attack_roll( dispersion, rl_dist( from.pos_bub(), to.pos_bub() ),
            to.ranged_target_size() );
        rolled += aim.dispersion;
        const auto shot = [&]( const tripoint_bub_ms & where, const furn_str_id & tile ) {
            scene.reset( to );
            here.furn_set( where, tile );
            here.set_map_damage( where, 0 );
            const int hp = to.get_hp();
            dealt_projectile_attack attack;
            scene.fire( attack, from, to.pos_bub(), seed, dispersion );
            CHECK( attack.missed_by == Approx( aim.missed_by ) );
            const int damage = here.get_map_damage( where );
            const bool hit = attack.last_hit_critter == &to;
            if( damage > 0 ) {
                CHECK_FALSE( hit );
                CHECK( attack.proj.impact.empty() );
                CHECK( where == edge );
                ++damaged;
            }
            here.furn_set( where, furn_str_id::NULL_ID() );
            return std::make_pair( hit, hp - to.get_hp() );
        };
        const auto open = shot( edge, furn_str_id::NULL_ID() );
        CHECK( shot( near, bags ) == open );
        CHECK( shot( edge, box ) == open );
        const auto covered = shot( edge, bags );
        hits += open.first;
        saved += open.first - covered.first;
        lost += open.second - covered.second;
        REQUIRE_FALSE( ( !open.first && covered.first ) );
    }
    const double mean = static_cast<double>( saved ) / n;
    const double se = std::sqrt( mean * ( 1 - mean ) / ( n - 1 ) );
    std::cout << "\nCOVER_OBLIQUE side=" << side << " avatar_fires=" << player_fires
              << " n=" << n << " mean_dispersion=" << rolled / n << " hits=" << hits << "/"
              << hits - saved << " damaged=" << damaged << " hp_saved=" << lost
              << " paired_hit_delta=" << mean << " se=" << se << '\n';
    REQUIRE( hits < n );
    CHECK( hits > saved );
    CHECK( mean - 1.96 * se > 0 );
    CHECK( lost > 0 );
    CHECK( damaged == saved );
}

TEST_CASE( "Body height, stance, elevation and footing bound projectile protection",
           "[projectile_cover]" )
{
    cover_scene scene;
    const auto edge = start + point::east;
    map &here = scene.here;
    avatar &body = scene.player;
    npc &from = scene.other;
    const auto path = here.find_clear_path( from.pos_bub(), start );
    const auto read = [&]( const Creature & subject ) {
        return projectile_exposure_at( here, from.pos_bub(), subject, path, path.size() - 1, &from, true );
    };
    here.furn_set( edge, bags );
    REQUIRE( read( body ).kind == obstacle::barrier );
    CHECK( read( body ).profile == 120 );
    CHECK( read( body ).covered == here.obstacle_coverage( from.pos_bub(), start ) );
    CHECK( read( monster( mtype_id( "test_mon_turkey" ) ) ).exposed_fraction() < 0.5 );
    CHECK( read( monster( mtype_id( "test_mon_moose" ) ) ).exposed_fraction() > 0.5 );
    here.furn_set( start, furn_str_id( "f_table" ) );
    CHECK( read( body ).exposed_fraction() == 1 );
    here.furn_set( start, furn_str_id::NULL_ID() );
    for( const auto &mode : {
             move_mode_id( "crouch" ), move_mode_id( "prone" )
         } ) {
        body.set_movement_mode( mode );
        CHECK( read( body ).profile == ( body.is_prone() ? 33 : 60 ) );
        CHECK( read( body ).exposed_fraction() == 0 );
        dealt_projectile_attack hit;
        scene.fire( hit, from, start, 17 );
        CHECK_FALSE( hit.last_hit_critter );
        CHECK( here.get_map_damage( edge ) > 0 );
        CHECK( hit.proj.impact.empty() );
    }
    // Damage persists and eventually removes protection. Read the same path again.
    int attempts = 2;
    while( here.furn( edge ) == bags && attempts < 16 ) {
        dealt_projectile_attack hit;
        scene.fire( hit, from, start, 17 );
        REQUIRE_FALSE( hit.last_hit_critter );
        ++attempts;
    }
    REQUIRE( here.furn( edge ) != bags );
    CHECK( read( body ).exposed_fraction() == 1.0 );
    dealt_projectile_attack after;
    scene.fire( after, from, start, 17 );
    CHECK( after.last_hit_critter == &body );
    std::cout << "\nCOVER_BREAK interceptions=" << attempts << " through_after=1\n";
    body.set_movement_mode( move_mode_id( "walk" ) );
}

TEST_CASE( "Only a projectile with remaining impact can bounce",
           "[projectile_cover][projectile_stop]" )
{
    cover_scene scene;
    const auto edge = start + point::east;
    scene.round.proj_effects.insert( ammo_effect_str_id( "BOUNCE" ) );
    dealt_projectile_attack hit;
    SECTION( "A live bounce from the open square reaches the nearby body" ) {
        scene.fire( hit, scene.other, edge + point::east, 17 );
        CHECK( hit.last_hit_critter == &scene.player );
        REQUIRE( hit.targets_hit.count( &scene.player ) == 1 );
        CHECK( hit.targets_hit.at( &scene.player ).first == 1 );
    }
    SECTION( "A surviving barrier leaves no secondary attack or target credit" ) {
        scene.player.set_movement_mode( move_mode_id( "crouch" ) );
        scene.here.furn_set( edge, bags );
        lab_refresh();
        const int hp = scene.player.get_hp();
        scene.round.count = GENERATE( 1, 3 );
        scene.round.shot_impact = scene.round.impact;
        scene.fire( hit, scene.other, start, 17 );
        REQUIRE( scene.here.furn( edge ) == bags );
        REQUIRE( scene.here.get_map_damage( edge ) > 0 );
        CHECK( ( hit.proj.multishot ? hit.proj.shot_impact : hit.proj.impact ).empty() );
        CHECK( hit.end_point == edge + point::east );
        CHECK_FALSE( hit.last_hit_critter );
        CHECK( hit.targets_hit.empty() );
        CHECK( scene.player.get_hp() == hp );
        scene.player.set_movement_mode( move_mode_id( "walk" ) );
    }
}

TEST_CASE( "Terrain does not process an empty projectile impact",
           "[projectile_cover][projectile_stop]" )
{
    cover_scene scene;
    const auto edge = start + point::east;
    scene.here.ter_set( edge, pane );
    scene.round.multishot = GENERATE( false, true );
    if( !scene.round.multishot ) {
        scene.round.impact.clear();
    }
    const auto engine = rng_get_engine();
    bool resolved = false;
    CHECK( scene.here.shoot( edge, scene.round, false, resolved ) == 0 );
    CHECK( resolved );
    CHECK( rng_get_engine() == engine );
    CHECK( scene.here.ter( edge ) == pane );
}

TEST_CASE( "An actual fence edge differs from a flank, foliage and a physical stop",
           "[projectile_cover]" )
{
    cover_scene scene;
    map &here = scene.here;
    const auto edge = start + point::east;
    const auto flank = start + point::south_east;
    const auto floor = here.ter( edge );
    npc &from = scene.other;
    avatar &body = scene.player;
    here.furn_set( edge, box );
    REQUIRE( here.obstacle_coverage( from.pos_bub(), start ) > 0 );
    CHECK( scene.read( from, body ).kind == obstacle::clear );
    CHECK( scene.preview( from, body ).exposed == 1 );
    here.furn_set( edge, furn_str_id::NULL_ID() );
    here.ter_set( flank, fence );
    CHECK( scene.read( from, body ).kind == obstacle::clear );
    here.ter_set( edge, ter_str_id( "t_grass_tall" ) );
    REQUIRE( here.obstacle_coverage( from.pos_bub(), start ) > 0 );
    CHECK( scene.read( from, body ).kind == obstacle::clear );
    here.ter_set( edge, fence );
    lab_refresh();
    const auto protection = scene.read( from, body );
    CHECK( protection.kind == obstacle::barrier );
    CHECK( protection.approach == edge );
    CHECK( protection.exposed_fraction() == 0.5 );
    CHECK( scene.read( body, from ).exposed_fraction() == 1.0 );
    dealt_projectile_attack outbound;
    scene.fire( outbound, body, from.pos_bub(), 17 );
    CHECK( outbound.last_hit_critter == &from );
    CHECK( here.get_map_damage( edge ) == 0 );
    body.set_movement_mode( move_mode_id( "crouch" ) );
    dealt_projectile_attack blocked;
    scene.fire( blocked, from, start, 17 );
    CHECK_FALSE( blocked.last_hit_critter );
    CHECK( ( here.ter( edge ) != fence || here.get_map_damage( edge ) > 0 ) );
    here.ter_set( edge, ter_str_id( "t_chainfence" ) );
    const auto path = here.find_clear_path( from.pos_bub(), start );
    CHECK( scene.read( from, body ).kind == obstacle::clear );
    CHECK( projectile_exposure_at( here, from.pos_bub(), body, path, path.size() - 1, &from,
                                   false ).kind == obstacle::solid );
    scene.round.speed = 10;
    dealt_projectile_attack slow;
    scene.fire( slow, from, start, 17 );
    CHECK_FALSE( slow.last_hit_critter );
    CHECK( slow.end_point != start );
    here.ter_set( flank, floor );
    body.set_movement_mode( move_mode_id( "walk" ) );
}

TEST_CASE( "Native material is resolved once, even when it breaks before reaching a crouched body",
           "[projectile_cover]" )
{
    cover_scene scene;
    avatar &body = scene.player;
    npc &from = scene.other;
    map &here = scene.here;
    body.set_movement_mode( move_mode_id( "crouch" ) );
    const auto edge = start + point::east;
    const auto middle = start + point( 5, 0 );
    const auto floor = here.ter( edge );
    const auto through_glass = [&]( const tripoint_bub_ms & where ) {
        here.ter_set( where, pane );
        here.i_clear( where );
        here.clear_fields( where );
        scene.reset( body );
        dealt_projectile_attack attack;
        scene.fire( attack, from, start, 17 );
        CHECK( here.ter( where ) != pane );
        CHECK( attack.last_hit_critter == &body );
        CHECK( attack.proj.impact.total_damage() < scene.round.impact.total_damage() );
        here.ter_set( where, floor );
        return attack.proj.impact.total_damage();
    };
    here.ter_set( edge, pane );
    const auto glass = scene.read( from, body );
    REQUIRE( glass.kind == obstacle::shoot );
    REQUIRE( glass.material == projectile_obstacle( here, edge ) );
    CHECK( glass.material->shoot->chance_to_hit == 100 );
    CHECK( scene.preview( from, body ).exposed == 1 );
    const float residual = through_glass( edge );
    CHECK( through_glass( middle ) == Approx( residual ) );
    here.ter_set( middle, wall );
    here.furn_set( edge, bags );
    lab_refresh();
    dealt_projectile_attack stopped;
    scene.fire( stopped, from, start, 17 );
    CHECK_FALSE( stopped.last_hit_critter );
    CHECK( here.get_map_damage( edge ) == 0 );
    CHECK( stopped.end_point.x() > middle.x() );
    body.set_movement_mode( move_mode_id( "walk" ) );
}

TEST_CASE( "A slow projectile can shatter the target-side pane and still hit",
           "[projectile_cover][projectile_breakable]" )
{
    cover_scene scene;
    map &here = scene.here;
    const auto edge = start + point::east;
    here.ter_set( edge, pane );
    lab_refresh();
    const auto path = here.find_clear_path( scene.other.pos_bub(), start );
    REQUIRE( here.impassable( edge ) );
    scene.round.speed = 10;
    REQUIRE_FALSE( projectile_can_penetrate( scene.round.speed, scene.round.proj_effects ) );
    const auto engine = rng_get_engine();
    const auto glass = projectile_exposure_at( here, scene.other.pos_bub(), scene.player, path,
        path.size() - 1, &scene.other, false );
    REQUIRE( glass.kind == obstacle::shoot );
    REQUIRE( glass.requires_break );
    CHECK( glass.estimated_hit_fraction( scene.round.impact, false ) == 1 );
    CHECK( glass.estimated_hit_fraction( scene.round.impact, true ) == 0 );
    // At power three, two of four reductions leave momentum. The independent
    // window destruction roll succeeds two times in three.
    const damage_instance weak( damage_type_id( "bash" ), 3 );
    CHECK( glass.estimated_hit_fraction( weak, false ) == Approx( 1.0 / 3 ) );
    CHECK( rng_get_engine() == engine );
    CHECK( here.ter( edge ) == pane );
    dealt_projectile_attack hit;
    scene.fire( hit, scene.other, start, 17 );
    CHECK( here.ter( edge ) == ter_str_id( "t_window_frame" ) );
    CHECK( here.passable( edge ) );
    CHECK( hit.proj.impact.total_damage() > 0 );
    CHECK( hit.proj.impact.total_damage() < scene.round.impact.total_damage() );
    CHECK( hit.last_hit_critter == &scene.player );
}

TEST_CASE( "Throwing preview follows the selected item's passage through the target edge",
           "[projectile_cover][projectile_breakable]" )
{
    cover_scene scene( point( 3, 0 ) );
    avatar &player = scene.player;
    player.set_skill_level( skill_id( "throw" ), 10 );
    const auto target = scene.other.pos_bub();
    const auto edge = target + point::west;
    const item rock( itype_id( "rock" ) );
    const auto check_throw = [&]( const ter_str_id & tile, bool through ) {
        CAPTURE( tile, through );
        scene.here.ter_set( edge, tile );
        lab_refresh();
        REQUIRE( player.sees( scene.here, scene.other ) );
        const auto path = scene.here.find_clear_path( start, target );
        const auto engine = rng_get_engine();
        const int moves = player.get_moves();
        const int stamina = player.get_stamina();
        const ranged_aim_preview preview( player, target, &scene.other, path, nullptr, &rock );
        CHECK( ( preview.chance( dispersion_sources(), accuracy_grazing ) > 0 ) == through );
        CHECK( rng_get_engine() == engine );
        CHECK( player.get_moves() == moves );
        CHECK( player.get_stamina() == stamina );
        CHECK( scene.here.ter( edge ) == tile );
        rng_set_engine_seed( 17 );
        const auto hit = player.throw_item( target, rock );
        CHECK( ( hit.last_hit_critter == &scene.other ) == through );
        CHECK( ( scene.here.ter( edge ) != tile ) == through );
        CHECK( scene.here.passable( edge ) == through );
    };
    SECTION( "A rock opens an ordinary pane" ) {
        check_throw( pane, true );
    }
    SECTION( "A rock cannot open reinforced glass" ) {
        check_throw( ter_str_id( "t_reinforced_glass" ), false );
    }
    SECTION( "A chain fence stays intact" ) {
        check_throw( ter_str_id( "t_chainfence" ), false );
    }
    SECTION( "The throw action separates one pebble after aiming" ) {
        player.set_skill_level( skill_id( "throw" ), 4 );
        scene.here.ter_set( edge, pane );
        lab_refresh();
        const auto path = scene.here.find_clear_path( start, target );
        item pebbles( itype_id( "pebble" ), calendar::turn, 1 );
        REQUIRE( pebbles.count_by_charges() );
        const ranged_aim_preview one( player, target, &scene.other, path, nullptr, &pebbles );
        CHECK( one.exposed > 0 );
        CHECK( one.exposed < 1 );
        pebbles.charges = 10;
        const ranged_aim_preview stack( player, target, &scene.other, path, nullptr, &pebbles );
        CHECK( stack.exposed == one.exposed );
        CHECK( pebbles.charges == 10 );
    }
}

TEST_CASE( "A nonpenetrating firing mode needs a passable result after breaking the edge",
           "[projectile_cover][projectile_breakable]" )
{
    cover_scene scene;
    const auto edge = start + point::east;
    item sling( itype_id( "staff_sling" ) );
    sling.ammo_set( itype_id( "rock" ), 1 );
    REQUIRE_FALSE( projectile_can_penetrate( firearm_projectile_speed, sling.ammo_effects() ) );
    const auto preview = [&]( const ter_str_id & tile ) {
        scene.here.ter_set( edge, tile );
        const auto path = scene.here.find_clear_path( scene.other.pos_bub(), start );
        return ranged_aim_preview( scene.other, start, &scene.player, path, &sling ).exposed;
    };
    CHECK( preview( pane ) == 1 );
    CHECK( preview( ter_str_id( "t_chainfence" ) ) == 0 );
    CHECK( preview( ter_str_id( "t_reinforced_glass" ) ) == 0 );
    // Even a guaranteed break only removes one layer of a boarded window.
    const ter_str_id layered( "t_window_reinforced" );
    scene.here.ter_set( edge, layered );
    const auto path = scene.here.find_clear_path( scene.other.pos_bub(), start );
    const auto layer = projectile_exposure_at( scene.here, scene.other.pos_bub(), scene.player,
        path, path.size() - 1, &scene.other, false );
    REQUIRE( layer.kind == obstacle::shoot );
    const damage_instance strong( damage_type_id( "bash" ), 100 );
    CHECK( layer.estimated_hit_fraction( strong, false ) == 0 );
    scene.round.impact = strong;
    scene.round.proj_effects = sling.ammo_effects();
    dealt_projectile_attack hit;
    scene.fire( hit, scene.other, start, 17 );
    CHECK( scene.here.ter( edge ) == ter_str_id( "t_window_boarded" ) );
    CHECK( scene.here.impassable( edge ) );
    CHECK_FALSE( hit.last_hit_critter );
}

TEST_CASE( "Reinforced glass preview follows native stops and allows penetration",
           "[projectile_cover]" )
{
    cover_scene scene;
    const auto edge = start + point::east;
    const ter_str_id glass( "t_reinforced_glass" );
    scene.here.ter_set( edge, glass );
    lab_refresh();
    REQUIRE( scene.other.sees( scene.here, scene.player ) );
    const auto engine = rng_get_engine();
    const auto exposure = scene.read( scene.other, scene.player );
    REQUIRE( exposure.kind == obstacle::shoot );
    const auto preview = scene.preview( scene.other, scene.player );
    CHECK( rng_get_engine() == engine );
    CHECK( preview.exposed > 0 );
    CHECK( preview.exposed < 1 );
    CHECK( preview.exposed == exposure.estimated_hit_fraction( scene.round.impact, false ) );
    CHECK( exposure.estimated_hit_fraction( scene.round.impact, true ) == 1 );
    CHECK( scene.here.ter( edge ) == glass );
    int through = 0;
    constexpr int n = 128;
    for( int i = 0; i < n; ++i ) {
        scene.reset( scene.player );
        dealt_projectile_attack hit;
        scene.fire( hit, scene.other, start, 17 + i );
        REQUIRE( scene.here.ter( edge ) == glass );
        if( hit.last_hit_critter == &scene.player ) {
            ++through;
            CHECK( hit.proj.impact.total_damage() < scene.round.impact.total_damage() );
        } else {
            CHECK( hit.proj.impact.empty() );
        }
    }
    CHECK( through > 0 );
    CHECK( through < n );
    std::cout << "\nCOVER_GLASS preview=" << preview.exposed << " through=" << through
              << "/" << n << '\n';
}

TEST_CASE( "Vehicle parts retain native collision and an open door gives no cover",
           "[projectile_cover]" )
{
    cover_scene scene;
    map &here = scene.here;
    const auto edge = start + point::east;
    vehicle *v = here.add_vehicle( vproto_id( "none" ), edge, 0_degrees, 0,
                                   veh_spawn_status::UNDAMAGED );
    REQUIRE( v );
    const int frame = v->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) );
    const int door = v->install_part( here, point_rel_ms::zero, vpart_id( "door_opaque" ) );
    REQUIRE( frame >= 0 );
    REQUIRE( door >= 0 );
    v->close( here, door );
    here.rebuild_vehicle_level_caches();
    lab_refresh();
    const auto hp = [&]() {
        return v->part( door ).hp() + v->part( frame ).hp();
    };
    const int before = hp();
    const auto closed = scene.read( scene.other, scene.player );
    CHECK( closed.kind == obstacle::vehicle );
    CHECK( closed.covered == here.coverage( edge ) );
    CHECK( hp() == before );
    dealt_projectile_attack blocked;
    scene.fire( blocked, scene.other, start, 17 );
    CHECK_FALSE( blocked.last_hit_critter );
    const int damaged = hp();
    CHECK( damaged < before );
    v->open( here, door );
    lab_refresh();
    CHECK( scene.read( scene.other, scene.player ).exposed_fraction() == 1 );
    dealt_projectile_attack cleared;
    scene.fire( cleared, scene.other, start, 17 );
    CHECK( cleared.last_hit_critter == &scene.player );
    CHECK( hp() == damaged );
    std::cout << "\nCOVER_VEHICLE hp=" << before << "/" << damaged << "/" << hp() << '\n';
}

namespace
{
const auto high = start + tripoint( 10, 0, 1 );
const auto lip = start + tripoint( 7, 0, 1 );

void raise_target( cover_scene &scene )
{
    map &here = scene.here;
    for( int x = lip.x(); x <= high.x(); ++x ) {
        here.ter_set( tripoint_bub_ms( x, start.y(), 1 ), ter_str_id( "t_flat_roof" ) );
    }
    scene.other.setpos( here, high );
    here.invalidate_map_cache( 1 );
    here.build_map_cache( 1, true );
    lab_refresh();
    REQUIRE( get_creature_tracker().creature_at( high ) == &scene.other );
}
} // namespace

TEST_CASE( "A ledge stops the shot before it can affect the far side",
           "[projectile_cover][projectile_ledge]" )
{
    cover_scene scene;
    map &here = scene.here;
    raise_target( scene );
    const auto before = start + point::east;
    const auto beyond = high + point::west;
    scene.other.set_movement_mode( move_mode_id( "prone" ) );
    here.ter_set( beyond, pane );
    here.invalidate_map_cache( 1 );
    here.build_map_cache( 1, true );
    lab_refresh();
    const auto path = here.find_clear_path( start, high );
    REQUIRE( path.front() == before );
    REQUIRE( std::find( path.begin(), path.end(), beyond ) != path.end() );
    const auto cover = scene.read( scene.player, scene.other );
    REQUIRE( cover.ledge == lip );
    REQUIRE( cover.ledge_cover == cover.profile );
    dealt_projectile_attack hit;
    SECTION( "Only the pane before the lip breaks" ) {
        here.ter_set( before, pane );
        scene.fire( hit, scene.player, high, 17 );
        CHECK( hit.end_point == lip );
        CHECK( here.ter( before ) != pane );
    }
    SECTION( "An earlier solid collision takes priority" ) {
        here.ter_set( before, wall );
        scene.fire( hit, scene.player, high, 17 );
        CHECK( hit.end_point == start );
    }
    SECTION( "The trail ends at the lip and cannot bounce through it" ) {
        scene.round.proj_effects.insert( ammo_effect_str_id( "LASER" ) );
        scene.round.proj_effects.insert( ammo_effect_str_id( "BOUNCE" ) );
        scene.fire( hit, scene.player, high, 17 );
        CHECK( hit.end_point == lip );
        const field_type_id trail( "fd_laser" );
        // The intermediate open-air squares cannot hold this field.
        CHECK( here.get_field_intensity( before, trail ) > 0 );
        CHECK( here.get_field_intensity( lip + point::east, trail ) == 0 );
    }
    CHECK_FALSE( hit.last_hit_critter );
    CHECK( hit.targets_hit.empty() );
    CHECK( hit.proj.impact.empty() );
    CHECK( here.ter( beyond ) == pane );
}

TEST_CASE( "A downward shot can meet the lip at its source",
           "[projectile_cover][projectile_ledge]" )
{
    cover_scene scene;
    raise_target( scene );
    const auto low = high + tripoint( 1, 0, -1 );
    scene.player.setpos( scene.here, low );
    scene.player.set_movement_mode( move_mode_id( "prone" ) );
    const auto down = scene.read( scene.other, scene.player );
    REQUIRE( down.ledge == high );
    REQUIRE( down.ledge_cover == down.profile );
    dealt_projectile_attack hit;
    scene.fire( hit, scene.other, low, 17 );
    CHECK( hit.end_point == high );
    CHECK( hit.targets_hit.empty() );
    scene.player.set_movement_mode( move_mode_id( "walk" ) );
}

TEST_CASE( "A lower barrier behind a ledge cannot screen a second slice of the body",
           "[projectile_cover][projectile_ledge]" )
{
    cover_scene scene;
    raise_target( scene );
    const auto edge = high + point::west;
    const furn_str_id table( "f_table" );
    scene.here.furn_set( edge, table );
    const auto overlap = scene.read( scene.player, scene.other );
    REQUIRE( overlap.kind == obstacle::barrier );
    REQUIRE( overlap.covered < overlap.ledge_cover );
    int crossed = 0;
    for( int i = 0; i < 32; ++i ) {
        const auto fire = [&]( const furn_str_id & tile ) {
            scene.reset( scene.other );
            scene.here.furn_set( edge, tile );
            dealt_projectile_attack hit;
            scene.fire( hit, scene.player, high, 17 + i );
            return std::make_pair( hit.end_point, hit.last_hit_critter == &scene.other );
        };
        const auto open = fire( furn_str_id::NULL_ID() );
        CHECK( fire( table ) == open );
        crossed += open.second;
    }
    CHECK( crossed > 0 );
    CHECK( crossed < 32 );
}

TEST_CASE( "A cross-level ray uses the actual first ledge and shooter eye height",
           "[projectile_cover][projectile_ledge]" )
{
    cover_scene scene;
    map &here = scene.here;
    raise_target( scene );
    const auto up = scene.read( scene.player, scene.other );
    CHECK( up.ledge == lip );
    CHECK( up.ledge_offset == 3 );
    CHECK( up.ledge_cover == here.ledge_coverage( scene.player, high ) );
    CHECK( up.exposed_fraction() > 0 );
    CHECK( up.exposed_fraction() < 1 );
    here.furn_set( high + point::west, bags );
    const auto overlap = scene.read( scene.player, scene.other );
    REQUIRE( overlap.kind == obstacle::barrier );
    CHECK( overlap.ledge_cover == up.ledge_cover );
    CHECK( overlap.exposed_fraction() == 0.5 );
    here.furn_set( high + point::west, furn_str_id::NULL_ID() );
    scene.player.set_movement_mode( move_mode_id( "crouch" ) );
    CHECK( scene.read( scene.player, scene.other ).ledge_cover > up.ledge_cover );
    scene.player.set_movement_mode( move_mode_id( "walk" ) );
    scene.other.set_movement_mode( move_mode_id( "prone" ) );
    CHECK( scene.read( scene.player, scene.other ).exposed_fraction() == 0 );
    dealt_projectile_attack blocked;
    scene.fire( blocked, scene.player, high, 17 );
    CHECK_FALSE( blocked.last_hit_critter );
    CHECK( blocked.end_point == lip );
    for( int x = lip.x(); x < high.x(); ++x ) {
        here.ter_set( tripoint_bub_ms( x, start.y(), 1 ), ter_str_id( "t_open_air" ) );
    }
    here.invalidate_map_cache( 1 );
    here.build_map_cache( 1, true );
    const auto reduced = scene.read( scene.player, scene.other );
    CHECK( reduced.ledge == high );
    CHECK( reduced.ledge_offset == 0 );
    CHECK( reduced.exposed_fraction() > 0 );
    const auto down = scene.read( scene.other, scene.player );
    CHECK( down.ledge == high );
    CHECK( down.ledge_offset == 10 );
    CHECK( down.ledge_cover == 0 );
    int crossed = 0;
    for( int i = 0; i < 32; ++i ) {
        scene.reset( scene.other );
        dealt_projectile_attack hit;
        scene.fire( hit, scene.player, high, 17 + i );
        crossed += hit.last_hit_critter == &scene.other;
    }
    CHECK( crossed > 0 );
    CHECK( crossed < 32 );
    std::cout << "\nCOVER_LEDGE height=" << up.ledge_cover << "/" << reduced.ledge_cover
              << " exposed_hits=" << crossed << "/32\n";
}

TEST_CASE( "Physical overshoot uses the incidental body's own incoming segment",
           "[projectile_cover]" )
{
    cover_scene scene;
    map &here = scene.here;
    const auto beyond = scene.other.pos_bub();
    const auto edge = beyond + point::west;
    const auto aim = start + point( 3, 0 );
    here.ter_set( aim, ter_str_id( "t_chainfence" ) );
    scene.other.set_movement_mode( move_mode_id( "crouch" ) );
    lab_refresh();
    REQUIRE( here.impassable( aim ) );
    REQUIRE( scene.round.range > rl_dist( start, beyond ) );
    REQUIRE( here.is_transparent( aim ) );
    int reached = 0;
    int hits = 0;
    int intercepted = 0;
    for( int i = 0; i < 128; ++i ) {
        scene.reset( scene.other );
        here.furn_set( edge, furn_str_id::NULL_ID() );
        dealt_projectile_attack open;
        scene.fire( open, scene.player, aim, 17 + i );
        reached += open.end_point.x() >= beyond.x();
        hits += open.last_hit_critter == &scene.other;
        scene.reset( scene.other );
        here.furn_set( edge, bags );
        dealt_projectile_attack covered;
        scene.fire( covered, scene.player, aim, 17 + i );
        CHECK_FALSE( covered.last_hit_critter );
        intercepted += here.get_map_damage( edge ) > 0;
    }
    CHECK( reached == 128 );
    REQUIRE( hits > 0 );
    CHECK( intercepted == hits );
    std::cout << "\nCOVER_OVERSHOOT reached=" << reached << " open_hits=" << hits
              << " intercepted=" << intercepted << '\n';
}

TEST_CASE( "Pellets retain the shared first square and resolve its cover for each hit",
           "[projectile_cover]" )
{
    cover_scene scene( point( 2, 0 ) );
    const auto edge = start + point::east;
    scene.player.set_movement_mode( move_mode_id( "crouch" ) );
    scene.here.furn_set( edge, bags );
    lab_refresh();
    const auto fire = [&]( int count ) {
        scene.round.count = count;
        scene.round.shot_impact = scene.round.impact;
        scene.here.set_map_damage( edge, 0 );
        dealt_projectile_attack hit;
        scene.fire( hit, scene.other, start, 17 );
        CHECK_FALSE( hit.last_hit_critter );
        CHECK( hit.targets_hit.empty() );
        // Drops from an impassable obstacle stay on its near side.
        CHECK( hit.end_point == scene.other.pos_bub() );
        CHECK( scene.here.furn( edge ) == bags );
        return scene.here.get_map_damage( edge );
    };
    const int single = fire( 1 );
    REQUIRE( single > 0 );
    CHECK( fire( 3 ) == 3 * single );
    scene.player.set_movement_mode( move_mode_id( "walk" ) );
}

// Run separately from the diagnostic replay. Measure only reads of an existing
// path, excluding setup, trajectory generation, assertions and printing.
TEST_CASE( "Directional exposure query on a precomputed path", "[.][projectile_cover_cost]" )
{
    cover_scene scene;
    using clock = std::chrono::steady_clock;
    constexpr int batch = 256;
    constexpr size_t samples = 512;
    const auto measure = [&]( const char *label, const tripoint_bub_ms & target ) {
        const auto path = scene.here.find_clear_path( start, target );
        REQUIRE_FALSE( path.empty() );
        REQUIRE( path.back() == target );
        const auto read = [&]() {
            return projectile_exposure_at( scene.here, start, scene.other, path, path.size() - 1,
                                           &scene.player, true );
        };
        const auto begin = clock::now();
        const auto first = read();
        const auto elapsed = clock::now() - begin;
        REQUIRE( first.kind != obstacle::unknown );
        if( target.z() != start.z() ) {
            REQUIRE( first.ledge == target );
        } else {
            REQUIRE( first.covered == scene.here.obstacle_coverage( start, target ) );
        }
        std::array<double, samples> ns;
        int total = 0;
        for( double &cost : ns ) {
            const auto before = clock::now();
            for( int i = 0; i < batch; ++i ) {
                const auto result = read();
                total += result.covered + result.ledge_cover;
            }
            cost = std::chrono::duration<double, std::nano>( clock::now() - before ).count() / batch;
        }
        CHECK( total == ( first.covered + first.ledge_cover ) * batch * static_cast<int>( samples ) );
        std::sort( ns.begin(), ns.end() );
        std::cout << "\nCOVER_COST " << label << " calls=" << batch * samples << " batch=" << batch
                  << " first_ns=" << std::chrono::duration_cast<std::chrono::nanoseconds>( elapsed ).count()
                  << " ns_per_call_p50_p95_p99_max=" << ns[samples / 2] << "/"
                  << ns[samples * 95 / 100] << "/" << ns[samples * 99 / 100] << "/" << ns.back() << '\n';
    };
    const auto near = start + point( 4, 0 );
    const auto far = start + point( 32, 0 );
    measure( "clear4", near );
    scene.here.furn_set( near + point::west, bags );
    measure( "bags4", near );
    scene.here.furn_set( near + point::west, furn_str_id::NULL_ID() );
    scene.here.furn_set( far + point::west, bags );
    measure( "bags32", far );
    scene.here.furn_set( far + point::west, furn_str_id::NULL_ID() );
    const auto high = far + tripoint::above;
    scene.here.ter_set( high, ter_str_id( "t_flat_roof" ) );
    scene.here.invalidate_map_cache( 1 );
    scene.here.build_map_cache( 1, true );
    measure( "ledge32", high );
}
