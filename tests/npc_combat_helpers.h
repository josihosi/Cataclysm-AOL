#pragma once
#ifndef CATA_TESTS_NPC_COMBAT_HELPERS_H
#define CATA_TESTS_NPC_COMBAT_HELPERS_H

#include <functional>
#include <memory>
#include <set>

#include "cata_catch.h"
#include "character_id.h"
#include "current_map.h"
#include "event_subscriber.h"
#include "item.h"
#include "item_location.h"
#include "map.h"
#include "npc.h"
#include "player_helpers.h"
#include "weather.h"

void lab_prepare( npc &actor, const faction_id &faction, const itype_id &kit );
void lab_refresh();
#if defined(TILES)
// For an initialized test world. Each wait is ordinary SDL input to game::do_turn.
void play_npc_tiles_turns( int count, const std::function<void()> &after = {} );
// One arrow or wait per prompt. Unfunded turns still run through the scheduler.
void play_npc_tiles_route( const std::function<char()> &next_input,
                           const std::function<void( char )> &after );
#endif

// Attribute hits and misses separately for each attacker in a loaded pass.
struct lab_contact : event_subscriber {
    const Creature *focus = nullptr;
    std::set<character_id> attempts;

    void notify( const cata::event & ) override {}
    void notify( const cata::event &, std::unique_ptr<talker>,
                 std::unique_ptr<talker> victim ) override;
};

#endif // CATA_TESTS_NPC_COMBAT_HELPERS_H
