#include "camp_board_model.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

#include "avatar.h"
#include "basecamp.h"
#include "clzones.h"
#include "craft_reservation.h"
#include "faction.h"
#include "game_constants.h"
#include "item.h"
#include "item_location.h"
#include "item_pocket.h"
#include "map.h"
#include "map_selector.h"
#include "mapdata.h"
#include "npc.h"
#include "output.h"
#include "recipe.h"
#include "string_formatter.h"
#include "temp_crafting_inventory.h"
#include "translations.h"
#include "uilist.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "visitable.h"
#include "vpart_position.h"

static const zone_type_id zone_type_CAMP_FOOD( "CAMP_FOOD" );
static const zone_type_id zone_type_CAMP_LOCKER( "CAMP_LOCKER" );
static const zone_type_id zone_type_CAMP_STORAGE( "CAMP_STORAGE" );

namespace camp_board
{

std::vector<const zone_data *> supply_zones( basecamp &camp, map &here,
        const zone_type_id &type, const tripoint_abs_ms &origin )
{
    const zone_manager &mgr = zone_manager::get_manager();
    supply_scope scope( camp );
    auto found = mgr.get_near_zones( type, origin, MAX_VIEW_DISTANCE, camp.get_owner(), &here );
    found.erase( std::remove_if( found.begin(), found.end(), [&]( const zone_data * zone ) {
        return !zone->get_enabled() || !here.inbounds( zone->get_center_point() ) ||
               !scope.includes( zone->get_center_point() );
    } ), found.end() );
    return found;
}

// The source tiles are a runtime crafting cache. The board and delivery
// coordinates are save data, written only by the actual delivery owner.
storage_layout refresh_sources( basecamp &camp, map &here, const tripoint_abs_ms &center )
{
    const auto zones = supply_zones( camp, here, zone_type_CAMP_STORAGE, center );
    storage_layout layout{ zones.empty() ? center + point::north : zones.front()->get_center_point(), {} };
    supply_scope scope( camp );
    std::unordered_set<tripoint_abs_ms> sources;
    std::unordered_set<tripoint_abs_ms> liquids;
    for( const zone_data *area : zones ) {
        for( const tripoint_abs_ms &p : tripoint_range<tripoint_abs_ms>(
                 area->get_start_point(), area->get_end_point() ) ) {
            if( !here.inbounds( p ) || !scope.includes( p ) ) {
                continue;
            }
            sources.insert( p );
            if( !area->get_is_vehicle() &&
                here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_LIQUIDCONT, here.get_bub( p ) ) &&
                liquids.insert( p ).second ) {
                layout.liquids.push_back( p );
            }
        }
    }
    camp.set_storage_tiles( sources );
    return layout;
}

bool accessible_cargo( const vpart_reference &cargo, const faction_id &owner )
{
    return !cargo.part().locked && ( cargo.vehicle().get_owner() == owner ||
                                     cargo.vehicle().is_owned_by( get_avatar(), true ) );
}

bool stock_owner_allows( const item &it, const faction_id &owner )
{
    return it.get_owner() == owner || it.is_owned_by( get_avatar(), true );
}

// Taking a whole container also transfers its contents. Do not promise
// it as an ingredient or shipment if even one item must stay in place.
bool available_package( const item &root, const faction_id &owner )
{
    return !craft_reservation::contains_reserved_or_live_craft( root ) &&
    !root.has_item_with( [&]( const item & it ) {
        return !stock_owner_allows( it, owner );
    } );
}

// The native component picker and consumer work with map squares. A zone
// belongs either to the floor or to a cargo part on that square. Preserve
// this distinction through both searches, including nested components.
crafting_source_exclusions excluded_sources( basecamp &camp, map &here )
{
    const auto zones = supply_zones( camp, here, zone_type_CAMP_STORAGE, origin( camp, here ) );
    const faction_id owner = camp.get_owner();
    crafting_source_exclusions excluded;
    const auto exclude = [&]( const item & root ) {
        root.visit_items( [&]( const item * node, const item * ) {
            excluded.items.insert( node );
            return VisitResponse::NEXT;
        } );
    };
    for( const tripoint_abs_ms &pt : camp.get_storage_tiles() ) {
        if( !here.inbounds( pt ) ) {
            continue;
        }
        // Some callers supply explicit storage coordinates without zones.
        bool floor = zones.empty();
        bool vehicle = zones.empty();
        for( const zone_data *area : zones ) {
            if( area->has_inside( pt ) ) {
                ( area->get_is_vehicle() ? vehicle : floor ) = true;
            }
        }
        const tripoint_bub_ms pos = here.get_bub( pt );
        for( const item &it : here.i_at( pos ) ) {
            if( !floor || !available_package( it, owner ) ) {
                excluded.fuel.insert( &it );
                exclude( it );
            } else if( !here.accessible_items( pos ) ) {
                // A sealed facility can still draw its own fuel.
                exclude( it );
            }
        }
        const optional_vpart_position vp = here.veh_at( pos );
        if( !vp ) {
            continue;
        }
        if( vp->vehicle().get_owner() != owner && !vp->vehicle().is_owned_by( get_avatar(), true ) ) {
            excluded.vehicles.insert( &vp->vehicle() );
        }
        if( const auto cargo = vp.cargo() ) {
            const bool accessible = vehicle && accessible_cargo( *cargo, owner );
            for( const item &it : cargo->items() ) {
                if( !accessible || !available_package( it, owner ) ) {
                    exclude( it );
                }
            }
        }
    }
    return excluded;
}

static std::optional<tripoint_bub_ms> empty_tank( map &here, const storage_layout &layout,
        const map::drop_plan &reserved )
{
    for( const tripoint_abs_ms &where : layout.liquids ) {
        const tripoint_bub_ms p = here.get_bub( where );
        if( !reserved.count( p ) && here.i_at( p ).empty() ) {
            return p;
        }
    }
    return std::nullopt;
}

std::optional<tripoint_bub_ms> liquid_storage( basecamp &camp )
{
    map &here = camp.get_camp_map();
    return empty_tank( here, refresh_sources( camp, here, origin( camp, here ) ), {} );
}

std::string craft_return_problem( basecamp &camp, const npc &worker )
{
    if( !camp.can_settle_craft( worker ) ) {
        return _( "Conflicting order or worker identity.  Check Crafting Requests." );
    }
    // A zone can move, fill up or become impassable while a worker is out.
    // Check the whole batch, including byproducts, before finishing the job.
    map &here = camp.get_camp_map();
    const storage_layout layout = refresh_sources( camp, here, origin( camp, here ) );
    supply_scope scope( camp );
    map::drop_plan reserved;
    for( const item &it : worker.companion_mission_inv ) {
        if( it.count_by_charges() && it.charges <= 0 ) {
            continue;
        }
        tripoint_bub_ms spot = here.get_bub( layout.drop );
        if( it.made_of( phase_id::LIQUID ) ) {
            spot = empty_tank( here, layout, reserved ).value_or( spot );
        }
        const tripoint_bub_ms dest = here.plan_item_drop( spot, it, reserved );
        if( dest.is_invalid() || !scope.includes( here.get_abs( dest ) ) ) {
            return string_format( _( "No room for %1$s at %2$s.  Clear space or move the camp storage zone." ),
                                  it.tname(), here.get_abs( spot ).to_string() );
        }
    }
    return {};
}

static void append_stock( std::vector<stock_item> &result, std::set<const item *> &seen,
                          item_location loc, const faction_id &owner, const std::string &place,
                          const std::string &zones, bool available )
{
    if( !loc || !seen.insert( loc.get_item() ).second ||
        !stock_owner_allows( *loc, owner ) ) {
        return;
    }
    const bool usable = available && available_package( *loc, owner );
    const int amount = loc->count_by_charges() ? loc->charges : 1;
    result.push_back( { loc->typeId(), item_label( *loc ), place, zones, amount, usable, loc->count_by_charges() } );
    for( item_pocket *pocket : loc->get_container_pockets() ) {
        if( pocket->sealed() ) {
            continue;
        }
        for( item *child : pocket->all_items_top() ) {
            append_stock( result, seen, item_location( loc, child ), owner,
                          place + " • " + loc->type_name(), zones, usable );
        }
    }
}

std::vector<stock_item> stock( basecamp &camp )
{
    std::vector<stock_item> result;
    if( camp.accessed_by_radio() || !camp.allowed_access_by( get_avatar() ) ) {
        return result;
    }
    zone_manager &mgr = zone_manager::get_manager();
    map &here = camp.get_camp_map();
    const faction_id owner = camp.get_owner();
    supply_scope scope( camp );
    std::map<tripoint_abs_ms, std::vector<const zone_data *>> locations;
    for( const zone_type_id &type : {
             zone_type_CAMP_STORAGE, zone_type_CAMP_FOOD,
             zone_type_CAMP_LOCKER
         } ) {
        for( const zone_data *area : supply_zones( camp, here, type, origin( camp, here ) ) ) {
            for( const tripoint_abs_ms &pt : tripoint_range<tripoint_abs_ms>(
                     area->get_start_point(), area->get_end_point() ) ) {
                if( here.inbounds( pt ) && scope.includes( pt ) ) {
                    locations[pt].push_back( area );
                }
            }
        }
    }
    std::set<const item *> seen;
    for( const auto &pair : locations ) {
        const tripoint_bub_ms pos = here.get_bub( pair.first );
        const std::string where = pair.first.to_string();
        std::string ground;
        std::string vehicle;
        bool stored_ground = false;
        bool stored_cargo = false;
        for( const zone_data *area : pair.second ) {
            if( area->get_type() == zone_type_CAMP_STORAGE ) {
                ( area->get_is_vehicle() ? stored_cargo : stored_ground ) = true;
            }
            std::string &names = area->get_is_vehicle() ? vehicle : ground;
            if( !names.empty() ) {
                names += " / ";
            }
            names += mgr.get_name_from_type( area->get_type() ) + " • " + area->get_name();
        }
        if( !ground.empty() && here.accessible_items( pos ) ) {
            for( item &it : here.i_at( pos ) ) {
                append_stock( result, seen, item_location( map_cursor( &here, pos ), &it ), owner,
                              string_format( _( "Ground %s" ), where ), ground, stored_ground );
            }
        }
        const std::optional<vpart_reference> cargo = here.veh_at( pos ).cargo();
        if( !vehicle.empty() && cargo && accessible_cargo( *cargo, owner ) ) {
            const vehicle_cursor source( cargo->vehicle(), cargo->part_index() );
            for( item &it : cargo->items() ) {
                append_stock( result, seen, item_location( source, &it ), owner,
                              cargo->vehicle().name + " " + where, vehicle, stored_cargo );
            }
        }
    }
    return result;
}

void show_stock( basecamp &camp )
{
    std::vector<stock_item> items = stock( camp );
    if( items.empty() ) {
        popup( _( "No accessible stock in camp storage, food or locker zones." ) );
        return;
    }
    struct amounts {
        int64_t total = 0;
        int64_t available = 0;
        int64_t requested = 0;
    };
    std::map<itype_id, amounts> totals;
    for( const stock_item &it : items ) {
        totals[it.type].total += it.amount;
        if( it.usable ) {
            totals[it.type].available += it.amount;
        }
    }
    for( const camp_llm_request &request : camp.requests() ) {
        if( ( request.status == "awaiting_approval" || request.status == "blocked" ||
              request.status == "in_progress" ) && request.chosen_recipe_id.is_valid() ) {
            totals[request.chosen_recipe_id->result()].requested += request.requested_count;
        }
    }
    // Aggregate only physically equivalent rows. Identical goods in another
    // square, container type or reservation state remain independently visible.
    const auto key = []( const stock_item & it ) {
        return std::tie( it.name, it.type, it.where, it.zones, it.usable, it.charges );
    };
    std::sort( items.begin(), items.end(), [&]( const stock_item & a, const stock_item & b ) {
        return key( a ) < key( b );
    } );
    uilist list;
    list.title = _( "Camp inventory" );
    list.text =
        _( "Filter by item, zone or location.  Counts exclude personal packs, mission cargo and facility tools." );
    list.desc_enabled = true;
    list.filtering = true;
    list.filtering_nocase = true;
    for( size_t i = 0; i < items.size(); ) {
        const stock_item &it = items[i];
        int64_t count = 0;
        do {
            count += items[i++].amount;
        } while( i < items.size() && key( items[i] ) == key( it ) );
        const amounts &amount = totals.at( it.type );
        const std::string units = it.charges ? _( "charges" ) : _( "items" );
        std::string detail = string_format(
                                 _( "%1$s • %2$d %3$s\n%4$s\n%5$s\n\nTotal: %6$d %3$s  •  In crafting stock: %7$d  •  Requested batches: %8$d" ),
                                 it.name, count, units, it.where, it.zones, amount.total,
                                 amount.available, amount.requested );
        if( !it.usable ) {
            detail += "\n" + std::string( _( "Outside storage or unavailable to camp crafting." ) );
        }
        const std::string line = it.charges ? string_format( n_gettext( "%s  (%d charge)",
                                 "%s  (%d charges)", count ), it.name, count ) :
                                 string_format( _( "%d × %s" ), count, it.name );
        list.addentry_desc( list.entries.size(), true, MENU_AUTOASSIGN,
                            line + "  " + it.zones + "  " + it.where, detail );
    }
    list.query();
}
} // namespace camp_board
