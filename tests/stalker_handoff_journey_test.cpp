// McWilliams slot 11. Reproduce the northward offload and the immediate reversal
// through actual avatar movement and world turns, without synthesizing a body.
#include <array>
#include <cstdint>
#include <iostream>
#include <optional>
#include <string>

#include "avatar.h"
#include "avatar_action.h"
#include "calendar.h"
#include "cata_catch.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "game.h"
#include "horde_entity.h"
#include "map.h"
#include "monster.h"
#include "mtype.h"
#include "options_helpers.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "point.h"
#include "predator_state.h"
#include "worldfactory.h"
#include "writhing_stalker_ai.h"

namespace
{

using predator_activation::representation;

struct stalker_sample {
    representation owner;
    std::uint64_t epoch;
    tripoint_abs_ms position;
    int hp;
    int evidence;
    tripoint_abs_ms last_seen;
    int advanced;
    int processed;
};

stalker_sample observe_stalker( std::uint64_t zombie_id )
{
    const std::string id = "ymBtMYzcgQiUBegJSxFbWhNvtZHCHARQ";
    const auto *record = overmap_buffer.global_state.predator_activity.find( id );
    REQUIRE( record );
    REQUIRE( record->confirmed );
    REQUIRE( record->activity.active );
    REQUIRE( record->position );
    monster *local = nullptr;
    bool zombie_tracked = false;
    for( monster &m : g->all_monsters() ) {
        if( m.get_identity() == zombie_id ) {
            zombie_tracked = get_creature_tracker().find( m.pos_abs() ).get() == &m;
        }
        if( m.is_caol_predator() && m.predator_state().actor_id == id ) {
            REQUIRE_FALSE( local );
            local = &m;
            REQUIRE( get_creature_tracker().find( m.pos_abs() ).get() == local );
        }
    }
    REQUIRE( zombie_tracked );
    overmap *om = overmap_buffer.get_existing( project_to<coords::om>( *record->position ).xy() );
    REQUIRE( om );
    const horde_entity *abstract = nullptr;
    for( const auto &entry : om->horde_entities() ) {
        const auto &payload = entry.second->monster_data;
        if( payload && payload->is_caol_predator() && payload->predator_state().actor_id == id ) {
            REQUIRE_FALSE( abstract );
            abstract = entry.second;
        }
    }
    REQUIRE( ( local != nullptr ) != ( abstract != nullptr ) );
    REQUIRE( record->owner == ( local ? representation::local : representation::abstract ) );
    const monster &body = local ? *local : *abstract->monster_data;
    REQUIRE( body.type->id.str() == "mon_writhing_stalker" );
    REQUIRE( body.predator_state().handoff_epoch == record->epoch );
    REQUIRE( body.pos_abs() == *record->position );
    const writhing_stalker::persistent_state &memory = body.writhing_stalker_state();
    REQUIRE( memory.has_last_observed_position );
    return { record->owner, record->epoch, body.pos_abs(), body.get_hp(), memory.evidence_turn,
             memory.last_observed_position, memory.last_advanced_turn,
             abstract ? to_turn<int>( abstract->last_processed ) : -1 };
}

void walk( avatar &u, bool returning )
{
    using step = tripoint_rel_ms;
    const std::array<step, 5> choices = {
        returning ? step::south : step::north,
        returning ? step::south_east : step::north_east,
        returning ? step::south_west : step::north_west,
        step::east, step::west
    };
    for( const step &d : choices ) {
        const auto dest = u.pos_bub() + d;
        if( get_map().inbounds( dest ) && get_map().passable( dest ) && g->is_empty( dest ) ) {
            const tripoint_abs_ms before = u.pos_abs();
            avatar_action::move( u, get_map(), d );
            // Crossing an obstacle may spend the turn without completing the step.
            REQUIRE( ( u.pos_abs() != before || u.get_moves() <= 0 ) );
            return;
        }
    }
    FAIL( "No open avatar step along the reversal route" );
}

} // namespace

TEST_CASE( "Stalker retains one owner and its prey evidence across a map shift and reversal",
           "[.][saved_world_replay][stalker_handoff_journey]" )
{
    REQUIRE( world_generator->active_world == nullptr );
    REQUIRE( world_generator->has_world( "McWilliams" ) );
    REQUIRE( g->load( "McWilliams" ) );
    const auto now = []() {
        return to_turn<int>( calendar::turn );
    };
    REQUIRE( now() == 5241615 );
    override_option autosave( "AUTOSAVE", "false" );
    override_option diagnostic( "RAID_PERFORMANCE_DIAGNOSTIC", "off" );
    avatar &u = get_avatar();
    u.set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    REQUIRE( now() == 5241615 );
    std::optional<std::uint64_t> zombie_id;
    for( monster &m : g->all_monsters() ) {
        if( m.type->id.str() == "mon_zombie" && m.pos_abs() == tripoint_abs_ms( 3288, 661, 0 ) ) {
            zombie_id = m.get_identity();
        }
    }
    REQUIRE( zombie_id );
    const tripoint_abs_ms start = u.pos_abs();
    REQUIRE( start == tripoint_abs_ms( 3288, 659, 0 ) );
    stalker_sample previous = observe_stalker( *zombie_id );
    REQUIRE( previous.owner == representation::local );
    REQUIRE( previous.epoch == 0 );
    std::cout << "STALKER_HANDOFF local turn=" << now() << " epoch=" << previous.epoch << std::endl;
    // The original route starts with a single pause. Honor remaining movement
    // points after that, including turns spent finishing a difficult step.
    u.set_moves( 0 );
    REQUIRE_FALSE( g->do_turn() );
    REQUIRE( now() == 5241616 );
    g->set_safe_mode( SAFE_MODE_OFF );
    previous = observe_stalker( *zombie_id );
    int services = 0;
    int abstract_steps = 0;
    int holds = 0;
    bool restored = false;
    // The recorded walk reaches y=599. Keep the route tied to that map shift,
    // allowing movement costs and the first service turn to vary across seeds.
    while( true ) {
        const int before = now();
        const tripoint_abs_sm origin = get_map().get_abs_sub();
        const bool moving = u.get_moves() > 0;
        CAPTURE( before, services, restored, u.pos_abs() );
        if( moving ) {
            if( !restored && previous.owner == representation::local && u.pos_abs().y() <= 599 ) {
                FAIL( "The recorded outbound map shift kept the stalker local" );
            }
            if( !restored && services >= 3 && u.pos_abs().y() >= start.y() ) {
                FAIL( "The avatar returned to the starting row without rematerialization" );
            }
            walk( u, services >= 3 );
            REQUIRE( now() == before );
        } else {
            REQUIRE_FALSE( g->do_turn() );
            REQUIRE( now() == before + 1 );
        }
        const stalker_sample sample = observe_stalker( *zombie_id );
        if( sample.owner == representation::abstract || previous.owner == representation::abstract ||
            restored ) {
            REQUIRE( sample.hp == previous.hp );
            REQUIRE( sample.evidence == previous.evidence );
            REQUIRE( sample.last_seen == previous.last_seen );
        }
        if( sample.owner == previous.owner ) {
            REQUIRE( sample.epoch == previous.epoch );
        } else {
            REQUIRE( moving );
            REQUIRE( get_map().get_abs_sub() != origin );
            REQUIRE( sample.position == previous.position );
            REQUIRE( sample.epoch == previous.epoch + 1 );
            if( sample.owner == representation::abstract ) {
                REQUIRE( sample.epoch == 1 );
                REQUIRE( sample.evidence < now() );
                std::cout << "STALKER_HANDOFF offload turn=" << now() << " epoch=" << sample.epoch
                          << " position=" << sample.position << " evidence=" << sample.evidence << std::endl;
            } else {
                REQUIRE( services >= 3 );
                REQUIRE( sample.epoch == 2 );
                restored = true;
                std::cout << "STALKER_HANDOFF restored turn=" << now() << " epoch=" << sample.epoch
                          << " position=" << sample.position << " evidence=" << sample.evidence << std::endl;
            }
        }
        if( sample.owner == representation::abstract && !moving ) {
            REQUIRE( sample.processed == now() );
            const bool moved = sample.position != previous.position;
            if( moved ) {
                REQUIRE( sample.advanced == now() );
                ++abstract_steps;
            } else if( sample.advanced == previous.advanced ) {
                ++holds;
            }
            if( ++services == 3 ) {
                std::cout << "STALKER_HANDOFF serviced turn=" << now() << " services=" << services
                          << " steps=" << abstract_steps << " holds=" << holds
                          << " position=" << sample.position << std::endl;
            }
        } else if( restored && !moving ) {
            REQUIRE( sample.advanced == now() );
            std::cout << "STALKER_HANDOFF advanced turn=" << now() << " position=" << sample.position
                      << " moved=" << ( sample.position != previous.position )
                      << " evidence=" << sample.evidence << std::endl;
            return;
        }
        previous = sample;
    }
}
