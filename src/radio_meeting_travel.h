#pragma once
#ifndef CATA_SRC_RADIO_MEETING_TRAVEL_H
#define CATA_SRC_RADIO_MEETING_TRAVEL_H

#include <vector>

#include "coordinates.h"
#include "memory_fast.h"

class avatar;
class Character;
class character_id;
class mission;
class npc;
class vehicle;

namespace bandit_live_world
{
struct site_record;
}

namespace radio_meeting
{
bool has_traveler_order( const npc &who );
bool handle_traveler_arrival( npc &who );
void service_traveler( npc &who );
bool has_camp_order( const npc &who );
bool detour_outbound_camp_step( npc &who );
bool handle_camp_arrival( npc &who );
bool bandit_regrouping( const npc &speaker, int mission_uid );
bool bandit_hail_claimed( const npc &speaker, int mission_uid );
bool bandit_crossed_with_player( const avatar &player, const npc &speaker );
bool uses_camp_reveal( const bandit_live_world::site_record &site );
void reveal_camp_speaker( npc &speaker, mission &quest );
bool bring_bandit_to_speaker( npc &who, const npc &speaker );
// Claims the rendezvous hail, optionally limited to the NPC being approached.
npc *take_camp_hail( avatar &player );
npc *take_camp_hail( avatar &player, const npc *participant );
void prompt_camp_reveal( avatar &player, npc &speaker );
void service_camp_hail( avatar &player );
void remember_arrival_vehicle( avatar &player );
vehicle *bandit_robbery_vehicle( const avatar &player, const npc &speaker );
bool settle_camp_reveal( avatar &player, npc &speaker, bool pay );
bool camp_combat_active( int mission_uid );
bool camp_member_fighting( const Character &player, const npc &who );
bool camp_member_leaving( const Character &player, const npc &who );
bool camp_members_share_cover( const npc &first, const npc &second );
bool note_camp_member_attacked( npc &who, const Character &attacker );
void service_camp_combat( avatar &player );
void service_camp_outings();
// Validate the whole crew before issuing the existing radio travel orders.
bool route_squad( const std::vector<npc *> &crew, const tripoint_abs_omt &destination,
                  const tripoint_abs_omt &home, bool depart );
void maintain_squad_route( npc &who, const tripoint_abs_omt &target, bool returning );
void append_travel_candidates( const avatar &player, std::vector<shared_ptr_fast<npc>> &candidates );
bool confirmed_camp_member_death( const character_id &id );
bool move_between_floors( npc &who, int funded_moves = 0 );
bool approach_floor_connection( npc &who );
} // namespace radio_meeting

#endif // CATA_SRC_RADIO_MEETING_TRAVEL_H
