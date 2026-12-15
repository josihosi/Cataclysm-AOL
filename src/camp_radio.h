#pragma once
#ifndef CATA_SRC_CAMP_RADIO_H
#define CATA_SRC_CAMP_RADIO_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "calendar.h"
#include "character_id.h"
#include "coordinates.h"
#include "memory_fast.h"

class JsonObject;
class JsonOut;
class basecamp;
class item;
class item_location;
class npc;

namespace ui::omap
{
class point_markers;
} // namespace ui::omap

namespace camp_board
{
struct access;
struct content;
} // namespace camp_board

namespace camp_radio
{
// The board keeps a roster of IDs, never a second set of NPCs or inventories.
struct squad {
    std::vector<character_id> members;
    tripoint_abs_omt destination = tripoint_abs_omt::invalid;
    time_point deadline = calendar::turn_zero;
    bool waiting = false;
    bool returning = false;

    bool contains( character_id id ) const;
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &data );
};

int channel( const item &radio );
bool tune( item_location radio, int frequency );
bool install( const camp_board::access &entry, item_location radio, int frequency );
void offer_installation( const camp_board::access &entry );
void manage_positions( const camp_board::access &entry );
void add_map_pins( ui::omap::point_markers &markers );
void add_board_rows( camp_board::content &view, basecamp &camp );
void record( basecamp &camp, const std::string &text );
bool audible( basecamp &camp );

struct contact {
    tripoint_abs_omt center;
    int frequency;
    character_id speaker;
    std::string name;
    std::int64_t installation;

    npc *resolve() const;
};
std::vector<contact> stations();

// A draft lives only for this call. Only explicit confirmation can issue a route.
class call
{
    public:
        explicit call( const contact &station );
        std::string greeting() const;
        std::string position_context( const npc &speaker ) const;
        std::optional<std::string> respond( const std::string &line );
        tripoint_abs_omt choose_destination() const;
        std::string select( const tripoint_abs_omt &where );
        const std::string &proposal() const;
        std::string confirm( bool accepted );
    private:
        contact station;
        std::optional<tripoint_abs_omt> destination;
        std::string position_label;
        std::optional<int> count;
        std::vector<character_id> volunteers;
        std::string review;
        bool asking = false;
        void reset();
        std::string prepare();
};

bool on_squad( const npc &who );
bool free_resident( const basecamp &camp, const npc &person );
bool arrive( npc &who );
void service_squads( std::vector<shared_ptr_fast<npc>> &candidates );
} // namespace camp_radio

#endif // CATA_SRC_CAMP_RADIO_H
