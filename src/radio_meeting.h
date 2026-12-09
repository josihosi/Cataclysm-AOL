#pragma once
#ifndef CATA_SRC_RADIO_MEETING_H
#define CATA_SRC_RADIO_MEETING_H

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "coordinates.h"
#include "type_id.h"

class JsonObject;
class JsonOut;
class avatar;
class npc;
namespace radio_contacts
{
struct checked_reply;
struct human_contact;
}
class character_id;

namespace radio_meeting
{
struct term {
    itype_id item;
    int amount = 0;
    int water_ml = 0;
    int food_kcal = 0;
    std::string wording;
    // Approved count-based substitutes. Empty preserves ordinary and legacy terms.
    std::vector<itype_id> accepted_items;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &json );
};

struct transcript_line {
    std::string text;
    bool from_player = false;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &json );
};

struct offer {
    tripoint_abs_omt landmark = tripoint_abs_omt::invalid;
    tripoint_abs_omt waiting_tile = tripoint_abs_omt::invalid;
    std::string transmission;
    std::string caller_reference;
    std::vector<term> goods;
    std::vector<transcript_line> transcript;
    // Per-term credit in the same units as the requested line.
    std::optional<std::vector<int>> delivered;

    std::string describe_goods() const;
    std::string describe_exchange() const;
    std::string describe_transcript() const;
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &json );
};

// An empty string means a meeting without goods. Nonempty input starts with a semicolon.
std::optional<std::vector<term>> parse_goods( std::string_view fields );
std::string update_offer( radio_contacts::checked_reply reply, std::optional<offer> &pending,
                          const npc &speaker, const radio_contacts::human_contact &contact, std::size_t &refusals );
enum class acceptance { agreed, too_far, unavailable, queued };
acceptance accept( avatar &player, const radio_contacts::human_contact &contact,
                   const character_id &speaker_id, int channel, offer proposal );
} // namespace radio_meeting

#endif // CATA_SRC_RADIO_MEETING_H
