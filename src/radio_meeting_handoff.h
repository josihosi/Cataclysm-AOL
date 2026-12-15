#pragma once
#ifndef CATA_SRC_RADIO_MEETING_HANDOFF_H
#define CATA_SRC_RADIO_MEETING_HANDOFF_H

#include <optional>
#include <string>

class avatar;
class Character;
class npc;

namespace radio_meeting
{
enum class traveler_handoff { none, pending, settled };
std::string status_for( const avatar &player, const npc &speaker, bool local );
traveler_handoff traveler_handoff_for( const avatar &player, const npc &speaker );
bool bandit_under_cover( const Character &player, const npc &who );
bool can_talk_under_cover( const avatar &player, const npc &speaker );
bool recruit_bandit_under_cover( const avatar &player, npc &speaker );
void note_bandit_conversation_closed( const avatar &player, npc &speaker );
enum class supplies_brought { none_promised, none, some, all };
struct handoff_greeting {
    std::string line;
    supplies_brought supplies;
};
std::optional<handoff_greeting> greet_handoff( avatar &player, const npc &speaker );
// Settles the matching agreement once after the player's reply.
std::string settle_handoff( avatar &player, npc &speaker, bool give_goods = true );
} // namespace radio_meeting

#endif // CATA_SRC_RADIO_MEETING_HANDOFF_H
