#pragma once

#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "radio_contacts.h"

class npc;

namespace radio_dialogue
{
struct turn {
    bool from_player;
    std::string text;
};

struct meeting_request {
    radio_contacts::overmap_sketch sketch;
    std::string caller_message;
    std::string spoken_reply;
    std::string history;
    std::string retry_feedback;
    bool retrying_goods = false;
};

struct focused_meeting_reply {
    meeting_request request;
    std::optional<std::string> proposal;
};

struct reply {
    radio_contacts::checked_reply checked;
    std::optional<meeting_request> meeting;
    std::optional<focused_meeting_reply> focused;
};

std::future<reply> request_reply( npc &speaker,
        radio_contacts::human_role role, int channel, const std::string &utterance,
        const std::vector<turn> &heard_history );
std::future<reply> request_meeting( npc &speaker, meeting_request meeting,
                                   const std::string &previous_offer );
void resolve_meeting_reply( reply &result );
} // namespace radio_dialogue
