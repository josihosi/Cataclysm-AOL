#pragma once
#ifndef CATA_SRC_RADIO_CONTACTS_H
#define CATA_SRC_RADIO_CONTACTS_H

#include <array>
#include <bitset>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "character_id.h"
#include "coordinates.h"
#include "type_id.h"

class npc;
class item;

namespace radio_contacts
{
inline constexpr int channel_count = 40;
inline constexpr int radio_range_omt = 40;
bool powered( const item &it );
bool in_range( const tripoint_abs_omt &center, const tripoint_abs_omt &position );

enum class human_role { traveler, bandit, cannibal };

struct human_contact {
    human_role role;
    character_id traveler;
    std::string site_id;
};

bool can_reach_camp( const human_contact &contact, const tripoint_abs_omt &center, int channel );
using human_channels = std::array<std::vector<human_contact>, channel_count>;

struct scan_result {
    std::bitset<channel_count> voices;
    std::array<std::vector<tripoint_abs_omt>, channel_count> migo_receivers;
    human_channels humans;
};

bool is_lone_traveler( const npc &who );
void assign_traveler_channel( npc &who );
void assign_nearby_traveler_channels( const tripoint_abs_omt &center );
scan_result scan_nearby( const tripoint_abs_omt &center );
human_channels nearby_humans( const tripoint_abs_omt &center );
int materialize_camp_members( const std::string &site_id, int count );
npc *find_speaker( const human_contact &contact, const tripoint_abs_omt &center, int channel,
                   character_id current_speaker = {} );
struct landmark_assessment {
    const char *risk;
    const char *reason;
};
landmark_assessment assess_landmark( const oter_id &terrain, bool in_city );
struct sketch_place {
    point_abs_omt position;
    std::string name;
};

struct overmap_sketch {
    std::string text;
    point_abs_omt origin = point_abs_omt::zero;
    // The legend assigns A, B, ... in this order.
    std::vector<sketch_place> landmarks;
    std::string offset_text( const point_abs_omt &position ) const;
};

overmap_sketch familiar_overmap( const tripoint_abs_omt &speaker );
struct checked_reply {
    std::string speech;
    std::optional<point_abs_omt> meeting_tile;
    std::string goods;
    bool attempted_offer = false;
    std::string caller_reference;
};

checked_reply check_meeting_reply( const overmap_sketch &sketch, std::string speech,
                                   std::string_view proposal, const std::string &caller_message );
} // namespace radio_contacts

#endif // CATA_SRC_RADIO_CONTACTS_H
