#include <array>
#include <cmath>
#include <iostream>
#include <sstream>

#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "dispersion.h"
#include "event.h"
#include "event_bus.h"
#include "game.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "npc_combat_helpers.h"
#include "options_helpers.h"
#include "rng.h"
#include "sounds.h"

namespace
{
struct shot_counter : event_subscriber {
    character_id shooter;
    int hits = 0;
    void notify( const cata::event &e ) override {
        if( e.type() == event_type::character_ranged_attacks_character &&
            e.get<character_id>( "attacker" ) == shooter &&
            e.get<character_id>( "victim" ) == get_avatar().getID() ) {
            ++hits;
        }
    }
};

struct shot_result {
    std::string dispersion;
    int range;
    int spent;
    int hits;
    int injury;
    double recoil;
    bool broken;
};
} // namespace

// Actual fire_gun, projectile traversal, hit event and target HP. This isolates physics.
// A separate advancing-turn case asks whether a mobile shooter actually takes cover.
TEST_CASE( "directional-exposure-paired-v1", "[.][npc_directional_exposure]" )
{
    override_option offline( "LLM_INTENT_ENABLE", "false" );
    restore_on_out_of_scope<cata_default_random_engine> restore( rng_get_engine() );
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &target = get_avatar();
    const tripoint_bub_ms west( 55, 60, 0 );
    const tripoint_bub_ms east = west + point( 10, 0 );
    const tripoint_bub_ms edge = west + point::east;
    const auto floor = here.ter( edge );
    const furn_str_id sandbags( "f_sandbag_half" );
    const ter_str_id pane( "t_window" );
    standard_npc donor( "Quartermaster", west );
    arm_shooter( donor, itype_id( "usp_9mm" ) );
    const item loaded = *donor.get_wielded_item();
    REQUIRE( loaded.ammo_remaining() > 0 );
    shot_counter events;
    get_event_bus().subscribe( &events );
    enum class obstacle { open, partial, glass, wall };
    const auto fire = [&]( unsigned seed, bool incoming, obstacle protection ) {
        const auto from = incoming ? east : west;
        const auto to = incoming ? west : east;
        clear_character( target, true );
        target.setpos( here, to );
        target.set_all_parts_hp_to_max();
        REQUIRE_FALSE( target.is_dead_state() );
        here.ter_set( edge, floor );
        here.furn_set( edge, furn_str_id::NULL_ID() );
        here.i_clear( edge );
        here.clear_fields( edge );
        if( protection == obstacle::partial ) {
            here.furn_set( edge, sandbags );
        } else if( protection == obstacle::glass ) {
            here.ter_set( edge, pane );
        } else if( protection == obstacle::wall ) {
            here.ter_set( edge, ter_str_id( "t_wall" ) );
        }
        lab_refresh();
        if( protection == obstacle::partial ) {
            REQUIRE( here.obstacle_coverage( east, west ) == 60 );
            REQUIRE( here.obstacle_coverage( west, east ) == 0 );
            REQUIRE( here.is_transparent( edge ) );
        }
        standard_npc shooter( "Marksman", from, {}, 4 );
        shooter.set_attitude( NPCATT_KILL );
        shooter.set_wielded_item( loaded );
        shooter.recoil = 240;
        events.shooter = shooter.getID();
        events.hits = 0;
        item &gun = *shooter.get_wielded_item();
        const int before = gun.ammo_remaining();
        const int range = gun.gun_range( &shooter );
        REQUIRE( range >= rl_dist( from, to ) );
        std::ostringstream dispersion;
        dispersion << shooter.total_gun_dispersion( gun, shooter.recoil_total(), 0 );
        const int hp = target.get_hp();
        rng_set_engine_seed( seed );
        const int fired = shooter.fire_gun( here, to, 1, gun );
        const int spent = before - gun.ammo_remaining();
        REQUIRE( spent == fired );
        REQUIRE( events.hits <= fired );
        sounds::reset_sounds();
        return shot_result{ dispersion.str(), range, spent, events.hits, hp - target.get_hp(),
                            shooter.recoil, protection == obstacle::glass && here.ter( edge ) != pane };
    };

    constexpr int n = 128;
    int outgoing_differences = 0;
    int shattered = 0;
    int penetrations = 0;
    int saved = 0;
    double squares = 0;
    std::array<int, 6> hits = {}, injury = {}, rounds = {};
    for( int i = 0; i < n; ++i ) {
        const unsigned seed = Catch::rngSeed() + i;
        CAPTURE( seed );
        const std::array<shot_result, 6> trial = {{
                fire( seed, false, obstacle::open ), fire( seed, false, obstacle::partial ),
                fire( seed, true, obstacle::open ), fire( seed, true, obstacle::partial ),
                fire( seed, false, obstacle::glass ), fire( seed, false, obstacle::wall )
            }
        };
        for( size_t arm = 0; arm < trial.size(); ++arm ) {
            const auto &shot = trial[arm];
            REQUIRE( shot.spent == trial[0].spent );
            hits[arm] += shot.hits;
            injury[arm] += shot.injury;
            rounds[arm] += shot.spent;
        }
        const auto &a = trial[0];
        const auto &b = trial[1];
        outgoing_differences += a.range != b.range || a.dispersion != b.dispersion ||
                                a.recoil != b.recoil || a.hits != b.hits || a.injury != b.injury;
        if( a.injury != b.injury || a.hits != b.hits ) {
            std::cout << "\nNPC_PAIR seed=" << seed << " injury=" << a.injury << "/" << b.injury
                      << " hits=" << a.hits << "/" << b.hits << '\n';
        }
        const int delta = trial[2].injury - trial[3].injury;
        saved += delta;
        squares += delta * delta;
        shattered += trial[4].broken;
        penetrations += trial[4].broken && trial[4].hits > 0;
    }
    const double mean = static_cast<double>( saved ) / n;
    const double se = std::sqrt( ( squares / n - mean * mean ) / ( n - 1 ) );
    std::cout << "\nNPC_EXPOSURE seed=" << Catch::rngSeed() << " trials=" << n
              << " gun=" << loaded.typeId().str() << " ammo=" << loaded.ammo_current().str()
              << " outgoing_differences=" << outgoing_differences << " shattered=" << shattered
              << " penetrations=" << penetrations << " paired_hp_saved=" << mean << " se=" << se;
    for( size_t i = 0; i < hits.size(); ++i ) {
        std::cout << " arm" << i << "=" << rounds[i] << "/" << hits[i] << "/" << injury[i];
    }
    std::cout << std::endl;
    REQUIRE( rounds[0] > n / 2 );
    REQUIRE( hits[0] > 0 );
    REQUIRE( hits[2] > 0 );
    REQUIRE( hits[0] < rounds[0] );
    REQUIRE( hits[2] < rounds[2] );
    CHECK( outgoing_differences == 0 );
    CHECK( shattered > 0 );
    CHECK( penetrations > 0 );
    CHECK( hits[5] == 0 );
    CHECK( injury[5] == 0 );
    // Lower bound of the paired 95% normal interval. No fixed hit-rate reduction.
    CHECK( mean - 1.96 * se > 0 );
}
