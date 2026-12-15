#pragma once
#ifndef CATA_SRC_CAMP_BOARD_MODEL_H
#define CATA_SRC_CAMP_BOARD_MODEL_H

#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "camp_board.h"
#include "character_id.h"
#include "mission_companion.h"
#include "type_id.h"

class basecamp;
class item;
class npc;

namespace camp_board
{

constexpr int tab_count = static_cast<int>( tab::count );
enum class command {
    mission, person, duty, zone, coverage, review, inventory, rename, install_radio, map_positions,
    facility, progress
};

struct member {
    character_id id;
    std::string name;
    std::string status;
};

struct row {
    command run = command::mission;
    std::string key;
    std::string label;
    std::string group;
    std::string secondary;
    std::string status;
    std::string detail;
    bool enabled = true;
    bool priority = false;
    bool can_give = false;
    ui_mission_id mission = {};
    character_id person;
    activity_id duty;
    zone_type_id zone;
    int request_id = 0;
    std::vector<std::optional<int>> values;
    std::vector<std::string> notes;
};

using rows = std::vector<row>;

struct content {
    std::array<rows, tab_count> pages;
    std::vector<member> staff;
    std::string name;
    std::string patrol;
    bool alarm = false;
    int on_site = 0;
    int kcal = 0;
    int food_days = 0;
    bool radio = false;
    bool edit_duties = false;
    bool station = false;

    rows &page( tab which ) {
        return pages[static_cast<int>( which )];
    }
    const rows &page( tab which ) const {
        return pages[static_cast<int>( which )];
    }
    const row *find( tab which, const std::string &key ) const;
    bool can_edit_zone( const row &selected ) const;
    rows choices( mission_kind kind, bool returning ) const;
};

// Indices are only for presentation. Rebind the selection by its full key
// after every dialog, and never confirm a replacement at a vanished index.
struct cursor {
    std::string filter;
    std::string key;
    int index = 0;
    int scroll = 0;
    std::vector<int> matches;
    void refresh( const rows &source );
    void move( const rows &source, int offset );
    const row *current( const rows &source ) const;
};

bool describe_crafting_return( basecamp &camp, const mission_id &job, const comp_list &roster,
                               std::string &text );
bool current_return( const basecamp &camp, const row &selection );
content read( basecamp &camp );
std::string task_name( basecamp &camp, const mission_id &job );
std::string item_label( const item &it );
std::string status_of( const basecamp &camp, const npc &person );
std::string duty_name( const activity_id &duty );
zone_type_id duty_zone( const activity_id &duty );
bool can_station( const basecamp &camp, const npc &person );
void edit_worker( basecamp &camp, character_id id, std::optional<activity_id> focus = std::nullopt,
                  std::optional<int> suggested = std::nullopt );
void add_duties( content &view, basecamp &camp, const comp_list &posted );
void add_people_and_duties( content &view, basecamp &camp, const comp_list &posted );
void person_actions( const access &entry, const row &selection, bool station, bool edit,
                     bool give );
void edit_duty( const access &entry, const content &view, const row &selection,
                character_id worker, bool bulk );
struct stock_item {
    itype_id type;
    std::string name;
    std::string where;
    std::string zones;
    int amount;
    bool usable;
    bool charges;
};

std::vector<stock_item> stock( basecamp &camp );
void show_stock( basecamp &camp );

struct priority_change {
    character_id worker;
    activity_id duty;
    int before;
    int after;
};

bool apply_priorities( const access &entry, const std::vector<priority_change> &changes );

} // namespace camp_board

#endif // CATA_SRC_CAMP_BOARD_MODEL_H
