#pragma once
#ifndef CATA_SRC_NPC_CHAT_ACTIONS_H
#define CATA_SRC_NPC_CHAT_ACTIONS_H

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "dialogue.h"

class npc;

namespace npc_chat::actions
{

struct outcome {
    std::optional<talk_topic> next;
    std::string message;
};

std::vector<std::string> available( dialogue &d, const talk_topic &topic,
                                    const std::string &line = {} );
std::string prompt( dialogue &d, const talk_topic &topic, const std::string &line );
std::string resolve( const std::string &family, const std::string &verb );
// These read-only queries can also answer a nearby listener or a camp contact.
std::optional<std::string> inspect( npc &who, const std::string &line );
// Bind a direct question about a specific observable item or a named duty priority.
std::string factual_check( dialogue &d, const talk_topic &topic, const std::string &line );
std::optional<std::string> camp_status( npc &who, const std::string &line );
// Also handles an ambiguous status question without letting the voice guess.
std::optional<std::string> camp_answer( npc &who, const std::string &line );
// A two-way check-in can report on an order but cannot approve or create it.
std::optional<std::string> radio_camp_answer( npc &who, const std::string &line );
// An empty line is an explicit button press, never a tool inferred from speech.
using confirmation = std::function<bool( const std::string & )>;
outcome run( dialogue &d, const talk_topic &topic, const std::string &id,
             const std::string &line = {}, const confirmation &confirm = {} );
// The same physical action as "Use item on" in the adjacent interaction menu.
bool use_item_on( npc &who );
void edit_duties( npc &who, const std::string &line = {} );

} // namespace npc_chat::actions

#endif // CATA_SRC_NPC_CHAT_ACTIONS_H
