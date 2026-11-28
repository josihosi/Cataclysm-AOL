#pragma once

#include <future>
#include <optional>
#include <string>
#include <string_view>

#include "radio_contacts.h"

class npc;

namespace radio_dialogue
{
struct offer_repair {
    radio_contacts::overmap_sketch sketch;
    std::string caller_message;
    std::string spoken_reply;
    std::string original_command;
};

struct reply {
    radio_contacts::checked_reply checked;
    std::optional<offer_repair> repair;
};

std::future<reply> request_reply( npc &speaker,
        radio_contacts::human_role role, int channel, const std::string &utterance,
        const std::string &heard_history );
std::future<reply> request_offer_repair( npc &speaker, offer_repair repair );
std::string offer_repair_prompt( const offer_repair &repair );
radio_contacts::checked_reply check_offer_repair( const offer_repair &repair, std::string_view text );
} // namespace radio_dialogue
