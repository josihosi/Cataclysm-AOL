#pragma once
#ifndef CATA_SRC_CAMP_BOARD_H
#define CATA_SRC_CAMP_BOARD_H

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "calendar.h"
#include "character_id.h"
#include "coordinates.h"
#include "mission_companion.h"
#include "type_id.h"

class basecamp;
class item;
class map;
class npc;
class vpart_reference;
class zone_data;
struct crafting_source_exclusions;

namespace camp_board
{
// A known post is a registry key. Only a physical board may also identify
// its camp by a unique expansion tile.
basecamp *at_center( const tripoint_abs_omt &pos );
basecamp *at_site( const tripoint_abs_omt &pos );
// A deployed contact speaks for their mission's camp even without a permanent post.
basecamp *contact_camp( const npc &person );
// An ambiguous footprint is occupied even when at_site cannot name one owner.
bool claimed_by_other( const tripoint_abs_omt &center, const tripoint_abs_omt &pos );
comp_list workers_at( const tripoint_abs_omt &pos );
comp_list follower_roster();
comp_list posted_at( const tripoint_abs_omt &pos );
std::string worker_name( const npc &person, const comp_list &candidates );
bool travelling( const npc &person );
bool can_dispatch( const basecamp &camp, const npc &worker, bool preselected = false );
// Camp zones are faction-wide. Keep the existing range between camps,
// but exclude any square inside another registered camp's footprint.
// Cache only for one scan so moves, expansions and abandonment take effect.
class supply_scope
{
    public:
        explicit supply_scope( const basecamp &camp );
        bool includes( const tripoint_abs_ms &pt );
    private:
        tripoint_abs_omt center;
        std::map<tripoint_abs_omt, bool> checked;
};

std::vector<const zone_data *> supply_zones( basecamp &camp, map &here,
        const zone_type_id &type, const tripoint_abs_ms &origin );
struct storage_layout {
    tripoint_abs_ms drop;
    std::vector<tripoint_abs_ms> liquids;
};

// Scoped to this visit. A radio or dialogue contact has no examined square.
std::optional<tripoint_abs_ms> examined_board( const tripoint_abs_omt &site );
tripoint_abs_ms origin( const basecamp &camp, const map &here );
bool local_map_available( const basecamp &camp );
storage_layout refresh_sources( basecamp &camp, map &here, const tripoint_abs_ms &center );
// Ownership only. Each caller also checks access to its map, zone and item.
bool stock_owner_allows( const item &it, const faction_id &owner );
bool available_package( const item &root, const faction_id &owner );
bool accessible_cargo( const vpart_reference &cargo, const faction_id &owner );
crafting_source_exclusions excluded_sources( basecamp &camp, map &here );
std::optional<tripoint_bub_ms> liquid_storage( basecamp &camp );
std::string craft_return_problem( basecamp &camp, const npc &worker );
bool local_only( mission_kind kind );
std::optional<time_point> collection_time( const npc &worker );
bool ready( const npc &worker );
bool recallable( const npc &worker );

enum class tab : int {
    overview, people, duties, missions, construction, stores, administration, count
};

tab home( mission_kind kind );
std::string title( tab page );
std::string provider( const point_rel_omt &dir );
std::string upgrade_label( const mission_id &miss_id );

struct access {
    tripoint_abs_omt center;
    faction_id owner;
    character_id player;
    character_id contact;
    bool radio = false;
    bool assigned_contact = false;
    std::optional<tripoint_abs_ms> board;

    basecamp *resolve() const;
};

// Recheck the current board after a child picker, before its first effect.
// Native actions reached without a board retain their own access rules.
bool may_commit( const basecamp *expected = nullptr );
bool may_select_leader( const npc &candidate );

// Zone Manager needs the terrain even when reached from a nested order.
void edit_zones( const zone_type_id &focus = zone_type_id() );
bool open( basecamp &camp, npc *contact, bool radio,
           std::optional<tripoint_abs_ms> board = std::nullopt );

} // namespace camp_board

#endif // CATA_SRC_CAMP_BOARD_H
