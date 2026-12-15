#pragma once

#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "radio_contacts.h"
#include "radio_memory.h"

class npc;
namespace camp_radio
{
class call;
} // namespace camp_radio

namespace radio_meeting
{
struct offer;
}

namespace radio_dialogue
{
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
    std::optional<radio_memory::update> recap;
    bool read_camp_status = false;
};

struct shared_context {
    std::optional<radio_memory::turn> latest;
    std::string reply_to;
};

std::future<reply> request_reply( npc &speaker,
        const radio_contacts::human_contact &contact, int channel, const std::string &utterance,
        const std::string &last_spoke, const std::optional<shared_context> &shared = std::nullopt,
        const radio_meeting::offer *pending_offer = nullptr );
std::future<reply> request_check_in( npc &speaker, const std::string &key,
                                     const std::string &line, bool has_report,
                                     const camp_radio::call *station = nullptr );
std::future<reply> request_meeting( npc &speaker, meeting_request meeting,
                                   const std::string &previous_offer );
void resolve_meeting_reply( reply &result );
} // namespace radio_dialogue
