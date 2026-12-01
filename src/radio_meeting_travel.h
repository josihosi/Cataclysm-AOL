#pragma once
#ifndef CATA_SRC_RADIO_MEETING_TRAVEL_H
#define CATA_SRC_RADIO_MEETING_TRAVEL_H

#include <vector>

#include "memory_fast.h"

class avatar;
class character_id;
class npc;

namespace radio_meeting
{
bool has_traveler_order( const npc &who );
bool handle_traveler_arrival( npc &who );
void service_traveler( npc &who );
bool has_camp_order( const npc &who );
bool handle_camp_arrival( npc &who );
bool bandit_regrouping( const npc &speaker, int mission_uid );
bool bandit_hail_claimed( const npc &speaker, int mission_uid );
void claim_bandit_hail( npc &speaker, int mission_uid );
bool bring_bandit_to_speaker( npc &who, const npc &speaker );
// Returns the loaded speaker and claims this rendezvous's one automatic hail.
npc *take_bandit_hail( avatar &player );
void service_camp_outings();
void append_travel_candidates( const avatar &player, std::vector<shared_ptr_fast<npc>> &candidates );
bool confirmed_camp_member_death( const character_id &id );
bool move_between_floors( npc &who, int funded_moves = 0 );
bool approach_floor_connection( npc &who );
} // namespace radio_meeting

#endif // CATA_SRC_RADIO_MEETING_TRAVEL_H
