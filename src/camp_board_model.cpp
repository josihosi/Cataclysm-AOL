#include "camp_board_model.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "basecamp.h"
#include "calendar.h"
#include "camp_board.h"
#include "camp_radio.h"
#include "cata_scope_helpers.h"
#include "cata_utility.h"
#include "clzones.h"
#include "faction.h"
#include "game_constants.h"
#include "item.h"
#include "item_tname.h"
#include "item_uid.h"
#include "json.h"
#include "mission_companion.h"
#include "npc.h"
#include "omdata.h"
#include "output.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "recipe.h"
#include "rng.h"
#include "string_formatter.h"
#include "translations.h"

static const zone_type_id zone_type_CAMP_FOOD( "CAMP_FOOD" );
static const zone_type_id zone_type_CAMP_LOCKER( "CAMP_LOCKER" );
static const zone_type_id zone_type_CAMP_STORAGE( "CAMP_STORAGE" );
static const zone_type_id zone_type_CONSTRUCTION_BLUEPRINT( "CONSTRUCTION_BLUEPRINT" );

namespace camp_board
{

const row *content::find( tab which, const std::string &key ) const
{
    const rows &list = page( which );
    const auto it = std::find_if( list.begin(), list.end(), [&]( const row & r ) {
        return r.key == key;
    } );
    return it == list.end() ? nullptr : &*it;
}

bool content::can_edit_zone( const row &selected ) const
{
    if( radio || selected.zone.str().empty() || selected.zone.is_null() ) {
        return false;
    }
    if( selected.run == command::duty ) {
        return edit_duties;
    }
    return selected.enabled && ( selected.run == command::inventory ||
                                 selected.run == command::mission );
}

rows content::choices( mission_kind kind, bool returning ) const
{
    rows result;
    for( const row &r : page( home( kind ) ) ) {
        if( r.run == command::mission && r.mission.id.id == kind &&
            r.mission.ret == returning && r.enabled ) {
            result.push_back( r );
        }
    }
    return result;
}

static std::string progress_key( const std::string &receipt )
{
    return "progress:" + receipt;
}

void cursor::refresh( const rows &source )
{
    matches.clear();
    for( size_t i = 0; i < source.size(); ++i ) {
        const row &r = source[i];
        if( filter.empty() || lcmatch( r.label, filter ) || lcmatch( r.group, filter ) ||
            lcmatch( r.status, filter ) || lcmatch( remove_color_tags( r.detail ), filter ) ||
        std::any_of( r.notes.begin(), r.notes.end(), [&]( std::string_view note ) {
        return lcmatch( note, filter );
        } ) ) {
            // A storage repair can replace a warning with the exact same
            // worker's receipt. Carry focus across, but keep the actions distinct.
            if( r.key == key || ( r.run == command::mission && r.mission.ret &&
                                  progress_key( r.key ) == key ) ) {
                index = matches.size();
            }
            matches.push_back( i );
        }
    }
    if( matches.empty() ) {
        index = 0;
        scroll = 0;
        return;
    }
    index = std::clamp( index, 0, static_cast<int>( matches.size() ) - 1 );
    if( source[matches[index]].key != key ) {
        key = source[matches[index]].key;
        scroll = 0;
    }
}

void cursor::move( const rows &source, int offset )
{
    if( matches.empty() ) {
        return;
    }
    const int count = matches.size();
    index = ( index + offset % count + count ) % count;
    key = source[matches[index]].key;
    scroll = 0;
}

const row *cursor::current( const rows &source ) const
{
    if( index < 0 || static_cast<size_t>( index ) >= matches.size() ) {
        return nullptr;
    }
    const size_t selected = matches[index];
    return selected < source.size() && source[selected].key == key ? &source[selected] : nullptr;
}

static std::string group_name( mission_kind kind )
{
    switch( kind ) {
        case Camp_Setup_Hide_Site:
        case Camp_Relay_Hide_Site:
        case Camp_Recruiting:
        case Camp_Scouting:
        case Camp_Combat_Patrol:
            return _( "Outings" );
        case Camp_Plow:
        case Camp_Plant:
        case Camp_Harvest:
            return _( "Farm" );
        case Camp_Crafting:
            return _( "Craft" );
        case Camp_Emergency_Recall:
            return _( "Recall" );
        case Camp_Upgrade:
            return _( "Upgrades" );
        case Camp_Survey_Field:
        case Camp_Survey_Expansion:
            return _( "Surveys" );
        case Camp_OM_Fortifications:
            return _( "Fortifications" );
        case Camp_Hide_Mission:
        case Camp_Reveal_Mission:
            return _( "Listings" );
        case Camp_Abandon:
            return _( "Abandonment" );
        case Camp_Determine_Leadership:
            return _( "Leadership" );
        case Camp_Have_Meal:
        case Camp_Distribute_Food:
            return _( "Food & rations" );
        case Camp_Requests:
            return _( "Requests" );
        case Camp_Locker_Policy:
            return _( "Locker" );
        case Camp_Assign_Jobs:
        case Camp_Assign_Workers:
            return _( "Assignment" );
        default:
            return _( "Supplies" );
    }
}

std::string item_label( const item &it )
{
    // An ordinary tname can reveal what is inside a visible garment or a
    // closed container. Only independently accessible contents get rows.
    static constexpr tname::segment_bitset exterior( tname::default_tname_bits &
            ~tname::tname_contents_bits );
    return it.tname( 1, exterior );
}

std::string task_name( basecamp &camp, const mission_id &job )
{
    switch( job.id ) {
        case Camp_Crafting: {
            const recipe_id rec( job.parameters );
            return rec.is_valid() ? rec->result_name() : _( "Craft a batch" );
        }
        case Camp_Upgrade:
            return upgrade_label( job );
        case Camp_Survey_Field:
            return _( "Survey a field" );
        case Camp_Survey_Expansion:
            return _( "Survey an expansion" );
        case Camp_Emergency_Recall:
            return _( "Emergency recall" );
        case Camp_Assign_Workers:
            return _( "Station a follower" );
        case Camp_Assign_Jobs:
            return _( "Edit by worker" );
        default:
            break;
    }
    if( !job.dir || !base_camps::all_directions.count( *job.dir ) ) {
        const std::string label = camp.name_display_of( job );
        return label.empty() ? _( "Unknown assignment" ) : label;
    }
    std::string label = camp.name_display_of( job );
    const std::string prefix = base_camps::all_directions.at( *job.dir ).bracket_abbr.translated();
    if( label.compare( 0, prefix.size(), prefix ) == 0 ) {
        label.erase( 0, prefix.size() );
    }
    return trim( label );
}

static bool matches_order( const camp_llm_request &request, const npc &worker )
{
    const mission_id &job = worker.get_companion_mission().miss_id;
    return job.id == Camp_Crafting && request.status == "in_progress" &&
           is_equal( request.active_mission_id, job ) &&
           basecamp_ai::matches_assigned_camp_request_worker( request, worker.getID(), worker.disp_name() );
}

// Use the same ambiguity check as receipt. A legacy craft without an order
// still has a recipe and a provider, but never acquires someone else's ID.
static std::string order_label( const basecamp &camp, const npc &worker )
{
    if( worker.get_companion_mission().miss_id.id == Camp_Crafting ) {
        for( const camp_llm_request &request : camp.requests() ) {
            if( matches_order( request, worker ) && camp.can_settle_craft( worker, request.request_id ) ) {
                return basecamp_ai::camp_request_subject_for_display( request, false, true );
            }
        }
    }
    return {};
}

static std::string mission_key( const ui_mission_id &id, const comp_list &crew,
                                const basecamp &camp )
{
    std::ostringstream stream;
    JsonOut out( stream );
    out.start_array();
    out.write( id.ret );
    out.write( id.id );
    for( const npc_ptr &worker : crew ) {
        out.write( worker->getID() );
        out.write( worker->companion_mission_time );
        out.write( worker->companion_mission_time_ret );
        const npc_companion_mission &assignment = worker->get_companion_mission();
        const mission_id &job = assignment.miss_id;
        out.write( job );
        if( assignment.destination ) {
            out.write( *assignment.destination );
        }
        if( job.id == Camp_OM_Fortifications ) {
            out.write( worker->companion_mission_role_id );
            out.write( worker->companion_mission_points );
        }
        for( const camp_llm_request &request : camp.requests() ) {
            if( matches_order( request, *worker ) ) {
                out.write( request.request_id );
            }
        }
    }
    out.end_array();
    return stream.str();
}

static std::string remaining( const npc &worker )
{
    const std::optional<time_point> when = collection_time( worker );
    if( !when ) {
        return _( "Return time unknown" );
    }
    return *when <= calendar::turn ? _( "Ready" ) : to_string( *when - calendar::turn );
}

bool current_return( const basecamp &camp, const row &selection )
{
    const ui_mission_id &id = selection.mission;
    const bool recall = id.id.id == Camp_Emergency_Recall;
    comp_list crew = workers_at( camp.camp_omt_pos() );
    if( !recall ) {
        crew.erase( std::remove_if( crew.begin(), crew.end(), [&]( const npc_ptr & worker ) {
            return !is_equal( worker->get_companion_mission().miss_id, id.id );
        } ), crew.end() );
    }
    return mission_key( id, crew, camp ) == selection.key &&
    std::any_of( crew.begin(), crew.end(), [recall]( const npc_ptr & worker ) {
        return recall ? recallable( *worker ) : ready( *worker );
    } );
}

// Group by recipe and facility, but check delivery for each worker.
// One ready batch must not hide a different worker's blocked byproducts.
bool describe_crafting_return( basecamp &camp, const mission_id &job, const comp_list &roster,
                               std::string &text )
{
    bool available = false;
    text.clear();
    for( const npc_ptr &worker : camp.get_mission_workers( job ) ) {
        const bool finished = ready( *worker );
        const std::string problem = finished ? craft_return_problem( camp, *worker ) : std::string();
        available |= finished && problem.empty();
        if( !text.empty() ) {
            text += "\n\n";
        }
        text += string_format( "%s  ·  %s", worker_name( *worker, roster ),
                               problem.empty() ? remaining( *worker ) : _( "Delivery blocked" ) );
        const std::string order = order_label( camp, *worker );
        if( !order.empty() ) {
            text += "\n" + order;
        }
        if( !problem.empty() ) {
            text += "\n" + problem;
        }
    }
    return available;
}

static row listing( basecamp &camp, const mission_entry &native, const comp_list &roster )
{
    const mission_id &id = native.id.id;
    const bool recall = id.id == Camp_Emergency_Recall;
    const comp_list crew = !native.id.ret ? comp_list() : recall ?
                           workers_at( camp.camp_omt_pos() ) : camp.get_mission_workers( id );
    row r;
    r.mission = native.id;
    r.key = mission_key( native.id, crew, camp );
    r.enabled = native.possible;
    r.priority = native.priority;
    r.group = group_name( id.id );
    if( id.id == Camp_Distribute_Food ) {
        r.zone = zone_type_CAMP_FOOD;
    } else if( id.id == Camp_Locker_Policy ) {
        r.zone = zone_type_CAMP_LOCKER;
    }
    r.label = task_name( camp, id );
    r.status = id.dir ? provider( *id.dir ) : _( "Unknown" );
    if( local_only( id.id ) || recall ) {
        r.status.clear();
    }
    if( native.id.ret && !recall ) {
        r.group = _( "Returns" );
        r.label = string_format( _( "Receive • %s" ), r.label );
    }
    if( native.id.ret && !recall && id.id != Camp_Crafting ) {
        for( const npc_ptr &worker : crew ) {
            r.detail += string_format( "%s  ·  %s\n", worker_name( *worker, roster ), remaining( *worker ) );
            const auto &line = worker->companion_mission_points;
            if( id.id == Camp_OM_Fortifications && line.size() >= 2 ) {
                r.detail += string_format( _( "Route: %1$s to %2$s\n" ), line.front().to_string(),
                                           line.back().to_string() );
            }
        }
    }
    if( !r.status.empty() ) {
        r.detail += string_format( _( "Provider: %s\n" ), r.status );
    }
    if( id.id == Camp_Crafting && !native.id.ret && id.dir ) {
        r.detail += string_format(
                        _( "Recipes provided here: %d.  The picker also includes recipes known across the camp.\n" ),
                        camp.recipe_deck( *id.dir ).size() );
    }
    if( !r.enabled ) {
        r.detail += _( "Unavailable" );
        if( !native.id.ret && id.id != Camp_Reveal_Mission && id.id != Camp_Upgrade &&
            id.id != Camp_Plow && id.id != Camp_Plant && id.id != Camp_Harvest &&
            id.id != Camp_Survey_Field && id.id != Camp_Survey_Expansion ) {
            r.detail += _( " • All slots in use" );
        }
        r.detail += "\n";
    }
    r.detail += "\n" + native.text;
    return r;
}

static void add_requests( content &view, basecamp &camp )
{
    if( view.radio ) {
        return;
    }
    const bool management = !view.choices( Camp_Requests, false ).empty();
    for( const camp_llm_request &request : camp.requests() ) {
        if( request.status != "awaiting_approval" && request.status != "blocked" ) {
            continue;
        }
        row alert;
        alert.run = command::review;
        alert.request_id = request.request_id;
        alert.key = "request:" + std::to_string( alert.request_id ) + ":" + request.status;
        alert.label = string_format( _( "Review #%1$d • %2$s" ), request.request_id,
                                     basecamp_ai::camp_request_subject_for_display( request ) );
        alert.status = request.status == "blocked" ? _( "Blocked • review" ) : _( "Awaiting approval" );
        if( !request.blockers.empty() ) {
            alert.status = string_format( _( "Last check: %s" ), request.blockers.front() );
        }
        alert.detail = alert.status;
        for( size_t i = 1; i < request.blockers.size(); ++i ) {
            alert.detail += "\n" + request.blockers[i];
        }
        if( !management ) {
            // Hidden management stays hidden. Pending work still has a route
            // to restore the control, never a shortcut around visibility.
            const rows reveal = view.choices( Camp_Reveal_Mission, false );
            const auto center = std::find_if( reveal.begin(), reveal.end(), []( const row & option ) {
                return option.mission.id.dir == base_camps::base_dir;
            } );
            if( center == reveal.end() ) {
                continue;
            }
            alert.run = command::mission;
            alert.mission = center->mission;
            alert.key += ":reveal";
            alert.label = string_format( _( "Order #%d" ), request.request_id );
            alert.status = _( "Reveal Crafting Requests" );
            alert.detail += "\n" + std::string( _( "Reveal the hidden center listing to review this order." ) );
        }
        view.page( tab::overview ).push_back( std::move( alert ) );
    }
}

static void add_facilities( content &view, basecamp &camp )
{
    if( !view.radio ) {
        row blueprint;
        blueprint.run = command::zone;
        blueprint.key = "blueprint";
        blueprint.label = _( "Construction blueprint" );
        blueprint.group = _( "Local work" );
        blueprint.zone = zone_type_CONSTRUCTION_BLUEPRINT;
        blueprint.detail =
            _( "Open Zone Manager to mark a blueprint on the local map.  Workers with construction duties can build it here." );
        view.page( tab::construction ).push_back( std::move( blueprint ) );
    }
    for( const auto &facility : camp.facilities() ) {
        const point_rel_omt &dir = facility.first;
        row info;
        info.run = command::facility;
        info.group = _( "Facilities" );
        info.key = "facility:" + dir.to_string();
        info.label = camp.camp_name();
        if( dir != base_camps::base_dir ) {
            // Expansion descriptions list future options (a shed, plots,
            // recipes). The actual map name describes the site as built.
            const oter_id terrain = overmap_buffer.ter_existing( facility.second.pos );
            info.label = terrain.is_valid() && string_starts_with( terrain.id().str(), "faction_base_" ) ?
                         uppercase_first_letter( terrain->get_name( om_vision_level::full ) ) :
                         camp.expansion_tab( dir );
        }
        info.status = provider( dir );
        info.detail = string_format( _( "%1$s • %2$s\n" ), info.status, facility.second.pos.to_string() );
        std::set<itype_id> tools( facility.second.available_pseudo_items.begin(),
                                  facility.second.available_pseudo_items.end() );
        for( const auto &entry : facility.second.provides ) {
            const recipe_id rec( entry.first );
            if( entry.second > 0 && rec.is_valid() && !rec->blueprint_name().empty() ) {
                info.detail += rec->blueprint_name().translated() + "\n";
                for( const itype_id &tool : rec->blueprint_resources() ) {
                    tools.insert( tool );
                }
            }
        }
        if( !tools.empty() ) {
            info.detail += "\n" + std::string( _( "Facility tools" ) );
            for( const itype_id &tool : tools ) {
                if( tool.is_valid() ) {
                    info.detail += "\n• " + item::nname( tool );
                }
            }
            info.detail += "\n";
        }
        info.detail += string_format( _( "\nRecipes provided here: %d" ), camp.recipe_deck( dir ).size() );
        bool first = true;
        for( const row &option : view.page( tab::missions ) ) {
            if( !option.mission.ret && option.mission.id.dir == dir ) {
                if( first ) {
                    info.detail += "\n\n" + std::string( _( "Mission listings here" ) );
                    first = false;
                }
                info.detail += "\n• " + option.label;
            }
        }
        view.page( tab::construction ).push_back( std::move( info ) );
    }
}

content read( basecamp &camp )
{
    // Recipe descriptions can construct a temporary farm map. Looking at
    // those descriptions must not reroll the next encounter or yield.
    restore_on_out_of_scope<cata_default_random_engine> restore_rng( rng_get_engine() );
    const bool borrowed = camp.begin_camp_inspection();
    on_out_of_scope close_inspection( [&]() {
        if( borrowed ) {
            camp.unload_camp_map();
        }
    } );
    map &here = camp.get_camp_map();
    const scoped_item_preview preview;
    refresh_sources( camp, here, origin( camp, here ) );
    camp.scan_pseudo_items();
    content view;
    view.name = camp.camp_name();
    view.radio = camp.accessed_by_radio();
    view.kcal = camp.get_owner()->food_supply().kcal();
    view.food_days = camp.camp_food_supply_days( NO_EXERCISE );
    const camp_patrol_shift_cache_view patrol = camp.get_cached_current_patrol_shift_plan();
    view.alarm = camp.is_patrol_alarm_active();
    if( patrol.freshness == camp_patrol_cache_freshness::current && patrol.plan ) {
        view.patrol = string_format( patrol.plan->shift == camp_patrol_shift::day ?
                                     _( "Day • %d" ) : _( "Night • %d" ), patrol.plan->active_guards.size() );
    } else {
        view.patrol = patrol.freshness == camp_patrol_cache_freshness::stale ?
                      _( "Stale" ) : _( "Unknown" );
    }
    if( !view.radio ) {
        row rename;
        rename.run = command::rename;
        rename.key = "rename";
        rename.group = _( "Camp" );
        rename.label = _( "Rename camp" );
        rename.detail = view.name + "\n" + camp.camp_omt_pos().to_string();
        view.page( tab::administration ).push_back( rename );
        row stock;
        stock.run = command::inventory;
        stock.key = "stock";
        stock.zone = zone_type_CAMP_STORAGE;
        stock.group = _( "Inventory" );
        stock.label = _( "Search inventory" );
        stock.detail = string_format(
                           _( "Search physical supplies by item, zone or location.\n\nFaction reserves: %1$d kcal\n%2$d days of rations at rest" ),
                           view.kcal, view.food_days );
        view.page( tab::stores ).push_back( stock );
    }

    camp_radio::add_board_rows( view, camp );

    // Distinguish names across the whole camp. Two people with the same
    // name may be on different crews, or one may be home while one is out.
    const comp_list posted = posted_at( camp.camp_omt_pos() );
    const comp_list away = workers_at( camp.camp_omt_pos() );
    comp_list roster = posted;
    roster.insert( roster.end(), away.begin(), away.end() );
    std::set<character_id> offered;
    mission_data native;
    camp.get_available_missions( native, here );
    for( int i = 1; i <= base_camps::TAB_NW + 1; ++i ) {
        for( const mission_entry &item : native.entries[i] ) {
            const mission_kind kind = item.id.id.id;
            if( view.radio && local_only( kind ) ) {
                continue;
            }
            row r = listing( camp, item, roster );
            if( view.find( home( kind ), r.key ) ) {
                continue;
            }
            if( item.id.ret && item.possible && kind != Camp_Emergency_Recall ) {
                row alert = r;
                alert.label = _( "Receive" );
                alert.status = task_name( camp, item.id.id );
                comp_list crew = camp.get_mission_workers( item.id.id );
                crew.erase( std::remove_if( crew.begin(), crew.end(), [&]( const npc_ptr & worker ) {
                    return !ready( *worker ) || ( kind == Camp_Crafting &&
                                                  !craft_return_problem( camp, *worker ).empty() );
                } ), crew.end() );
                for( const npc_ptr &worker : crew ) {
                    offered.insert( worker->getID() );
                    alert.label += " • " + worker_name( *worker, roster );
                }
                if( crew.size() == 1 ) {
                    const std::string order = order_label( camp, *crew.front() );
                    if( !order.empty() ) {
                        alert.status = order;
                    }
                }
                if( item.id.id.dir && *item.id.id.dir != base_camps::base_dir ) {
                    alert.status += "  " + r.status;
                }
                view.page( tab::overview ).push_back( std::move( alert ) );
            }
            view.page( home( kind ) ).push_back( std::move( r ) );
        }
    }
    add_facilities( view, camp );
    add_requests( view, camp );
    view.edit_duties = !view.choices( Camp_Assign_Jobs, false ).empty();
    view.station = !view.choices( Camp_Assign_Workers, false ).empty();
    add_people_and_duties( view, camp, posted );
    for( const npc_ptr &worker : away ) {
        const mission_id job = worker->get_companion_mission().miss_id;
        if( offered.count( worker->getID() ) ) {
            continue;
        }
        row progress;
        progress.run = command::progress;
        progress.person = worker->getID();
        progress.mission = { job, true };
        progress.key = progress_key( mission_key( progress.mission, { worker }, camp ) );
        progress.label = worker_name( *worker, roster );
        progress.group = order_label( camp, *worker );
        if( progress.group.empty() ) {
            progress.group = task_name( camp, job );
        }
        const std::optional<time_point> when = collection_time( *worker );
        const bool finished = when && *when <= calendar::turn;
        progress.status = finished ? _( "Return unavailable" ) : remaining( *worker );
        if( when && !finished ) {
            progress.secondary = to_string( *when - calendar::turn, true );
        }
        if( job.id == Camp_Crafting ) {
            if( !camp.can_settle_craft( *worker ) ) {
                progress.status = _( "Check order identity" );
                progress.secondary.clear();
            } else if( finished ) {
                const std::string problem = craft_return_problem( camp, *worker );
                if( !problem.empty() ) {
                    progress.detail = progress.group + "\n" + problem;
                    progress.status = _( "Check storage" );
                    if( !view.radio ) {
                        progress.run = command::zone;
                        progress.zone = zone_type_CAMP_STORAGE;
                        progress.label = string_format( _( "Storage • %s" ), progress.label );
                        progress.status = _( "No room for delivery" );
                    }
                    view.page( tab::overview ).push_back( std::move( progress ) );
                    continue;
                }
            }
        }
        if( job.dir && *job.dir != base_camps::base_dir ) {
            progress.group += "  " + provider( *job.dir );
        }
        progress.detail = progress.group + "\n" + progress.status;
        if( job.dir ) {
            progress.detail += "\n" + string_format( _( "Provider: %s" ), provider( *job.dir ) );
        }
        if( when && !finished ) {
            const time_point end = worker->companion_mission_time_ret;
            if( end > worker->companion_mission_time && end < *when - 1_turns ) {
                progress.detail += "\n" + string_format( _( "Trip ends: %s" ), to_string( end ) );
            }
            progress.detail += "\n" + string_format( _( "Collect from: %s" ), to_string( *when ) );
        }
        view.page( tab::overview ).push_back( std::move( progress ) );
    }
    rows &overview = view.page( tab::overview );
    std::stable_partition( overview.begin(), overview.end(), []( const row & r ) {
        return r.run != command::progress;
    } );
    // Put actual people and cells first. The legacy worker pickers remain
    // directly accessible after the roster and via their existing shortcuts.
    for( tab page : {
             tab::people, tab::duties
         } ) {
        rows &list = view.page( page );
        std::stable_partition( list.begin(), list.end(), []( const row & r ) {
            return r.run != command::mission;
        } );
    }
    rows &admin = view.page( tab::administration );
    std::stable_partition( admin.begin(), admin.end(), []( const row & r ) {
        return r.mission.id.id != Camp_Abandon;
    } );
    // Category order is part of navigation and must not change with locale.
    for( tab page : {
             tab::missions, tab::construction
         } ) {
        rows &list = view.page( page );
        const auto rank = []( const row & r ) {
            if( r.mission.id.id == Camp_Emergency_Recall ) {
                return 8;
            }
            if( r.mission.ret ) {
                return r.enabled ? 0 : 7;
            }
            if( r.run == command::zone ) {
                return 1;
            }
            if( r.run == command::facility ) {
                return 6;
            }
            switch( r.mission.id.id ) {
                case Camp_Setup_Hide_Site:
                case Camp_Relay_Hide_Site:
                case Camp_Recruiting:
                case Camp_Scouting:
                case Camp_Combat_Patrol:
                case Camp_Upgrade:
                    return 3;
                case Camp_Crafting:
                case Camp_OM_Fortifications:
                    return 4;
                case Camp_Plow:
                case Camp_Plant:
                case Camp_Harvest:
                    return 5;
                default:
                    return 2;
            }
        };
        std::stable_sort( list.begin(), list.end(), [&]( const row & a, const row & b ) {
            return rank( a ) < rank( b );
        } );
    }
    return view;
}

} // namespace camp_board
