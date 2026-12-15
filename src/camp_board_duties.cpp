#include "camp_board_model.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "activity_item_handling.h"
#include "avatar.h"
#include "basecamp.h"
#include "calendar.h"
#include "camp_board.h"
#include "camp_work.h"
#include "character_id.h"
#include "clzones.h"
#include "faction.h"
#include "game.h"
#include "game_constants.h"
#include "lightmap.h"
#include "map.h"
#include "mapdata.h"
#include "npc.h"
#include "output.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "string_formatter.h"
#include "translations.h"
#include "uilist.h"

static const activity_id ACT_CAMP_PATROL( "ACT_CAMP_PATROL" );
static const activity_id ACT_MOVE_LOOT( "ACT_MOVE_LOOT" );
static const activity_id ACT_MULTIPLE_BUTCHER( "ACT_MULTIPLE_BUTCHER" );
static const activity_id ACT_MULTIPLE_CHOP_PLANKS( "ACT_MULTIPLE_CHOP_PLANKS" );
static const activity_id ACT_MULTIPLE_CHOP_TREES( "ACT_MULTIPLE_CHOP_TREES" );
static const activity_id ACT_MULTIPLE_CONSTRUCTION( "ACT_MULTIPLE_CONSTRUCTION" );
static const activity_id ACT_MULTIPLE_DIS( "ACT_MULTIPLE_DIS" );
static const activity_id ACT_MULTIPLE_DISSECT( "ACT_MULTIPLE_DISSECT" );
static const activity_id ACT_MULTIPLE_FARM( "ACT_MULTIPLE_FARM" );
static const activity_id ACT_MULTIPLE_FISH( "ACT_MULTIPLE_FISH" );
static const activity_id ACT_VEHICLE_DECONSTRUCTION( "ACT_VEHICLE_DECONSTRUCTION" );
static const activity_id ACT_VEHICLE_REPAIR( "ACT_VEHICLE_REPAIR" );
static const zone_type_id zone_type_CAMP_PATROL( "CAMP_PATROL" );
static const zone_type_id zone_type_FISHING_SPOT( "FISHING_SPOT" );
static const zone_type_id zone_type_LOOT_IGNORE( "LOOT_IGNORE" );
static const zone_type_id zone_type_LOOT_UNSORTED( "LOOT_UNSORTED" );

namespace camp_board
{

std::string duty_name( const activity_id &duty )
{
    static const std::map<activity_id, translation> names = {
        { ACT_MULTIPLE_BUTCHER, to_translation( "Butchery" ) },
        { ACT_MULTIPLE_DISSECT, to_translation( "Dissection" ) },
        { ACT_MULTIPLE_CONSTRUCTION, to_translation( "Construction" ) },
        { ACT_VEHICLE_REPAIR, to_translation( "Repair vehicles" ) },
        { ACT_VEHICLE_DECONSTRUCTION, to_translation( "Strip vehicles" ) },
        { ACT_MULTIPLE_FARM, to_translation( "Farming" ) },
        { ACT_MULTIPLE_CHOP_TREES, to_translation( "Cut trees" ) },
        { ACT_MULTIPLE_CHOP_PLANKS, to_translation( "Chop planks" ) },
        { ACT_MULTIPLE_FISH, to_translation( "Fishing" ) },
        { ACT_MOVE_LOOT, to_translation( "Sort loot" ) },
        { ACT_MULTIPLE_DIS, to_translation( "Disassembly" ) },
        { ACT_CAMP_PATROL, to_translation( "Patrol" ) }
    };
    const auto it = names.find( duty );
    if( it != names.end() ) {
        return it->second.translated();
    }
    return duty.is_valid() ? player_activity( duty ).get_verb().translated() : _( "Unknown duty" );
}

zone_type_id duty_zone( const activity_id &duty )
{
    if( duty == ACT_CAMP_PATROL ) {
        return zone_type_CAMP_PATROL;
    }
    if( duty == ACT_MOVE_LOOT ) {
        return zone_type_LOOT_UNSORTED;
    }
    return multi_activity_actor::get_zone_for_act( tripoint_bub_ms::zero, zone_manager::get_manager(),
            duty, faction_id() );
}

static bool supports( const npc &person, const activity_id &duty )
{
    const auto jobs = person.job.get_prioritised_vector();
    return std::find( jobs.begin(), jobs.end(), duty ) != jobs.end();
}

namespace
{
enum class coverage { unknown, absent, present, unfinished, bad_water, unsafe, dark, ignored };
} // namespace

static coverage nearby( const basecamp &camp, const activity_id &duty, const zone_type_id &zone,
                        const npc *person )
{
    if( zone.str().empty() || zone.is_null() || camp.accessed_by_radio() ) {
        return coverage::unknown;
    }
    if( zone == zone_type_CAMP_PATROL ) {
        return camp.has_patrol_zone() ? coverage::present : coverage::absent;
    }
    map &here = get_map();
    const tripoint_abs_ms origin = person ? person->pos_abs() : camp_board::origin( camp, here );
    if( !here.inbounds( origin ) || ( person && ( person->has_companion_mission() ||
                                      !person->is_active() || ( person->pos_abs_omt() != camp.camp_omt_pos() &&
                                              !camp.point_within_camp( person->pos_abs_omt() ) ) ) ) ) {
        return coverage::unknown;
    }
    const zone_manager &mgr = zone_manager::get_manager();
    const faction_id fac = person ? person->get_faction_id() : get_avatar().get_faction_id();
    const auto points = mgr.get_near( zone, origin, MAX_VIEW_DISTANCE, nullptr, fac );
    coverage unusable = coverage::absent;
    bool outside = false;
    const auto usable = [&]( const tripoint_bub_ms & pt ) {
        if( zone != zone_type_LOOT_UNSORTED && here.dangerous_field_at( pt ) ) {
            if( unusable != coverage::dark ) {
                unusable = coverage::unsafe;
            }
            return false;
        }
        if( person && !multi_activity_actor::can_do_in_dark( duty ) &&
            person->fine_detail_vision_mod( pt ) > LIGHT_AMBIENT_DIM ) {
            unusable = coverage::dark;
            return false;
        }
        return true;
    };
    for( const tripoint_abs_ms &pt : points ) {
        if( !here.inbounds( pt ) ) {
            outside = true;
            continue;
        }
        const tripoint_bub_ms pos = here.get_bub( pt );
        if( zone == zone_type_FISHING_SPOT &&
            ( !here.ter( pos ).obj().has_flag( ter_furn_flag::TFLAG_DEEP_WATER ) ||
              !here.has_flag( ter_furn_flag::TFLAG_FISHABLE, pos ) ) ) {
            // Do not let the iteration order of dry and wet squares decide
            // whether a valid fishing spot exists.
            if( unusable == coverage::absent ) {
                unusable = coverage::bad_water;
            }
            continue;
        }
        if( zone == zone_type_LOOT_UNSORTED ) {
            if( ( mgr.has_personal_zones() && !mgr.has_nonpersonal( zone, pt, fac ) ) ||
                mgr.has( zone_type_LOOT_IGNORE, pt, fac ) ) {
                unusable = coverage::ignored;
                continue;
            }
        }
        if( usable( pos ) ) {
            return coverage::present;
        }
    }
    // A builder can resume an unfinished site even after the blueprint
    // zone was removed.  Use the actor's range and filters without a job scan.
    if( person && duty == ACT_MULTIPLE_CONSTRUCTION ) {
        for( const tripoint_bub_ms &pt : here.points_in_radius( person->pos_bub(), MAX_VIEW_DISTANCE ) ) {
            if( here.partial_con_at( pt ) && usable( pt ) ) {
                return coverage::unfinished;
            }
        }
    }
    if( outside ) {
        return coverage::unknown;
    }
    return unusable;
}

static std::string availability( const basecamp &camp, const npc &person, const activity_id &duty,
                                 int priority )
{
    if( priority == 0 ) {
        return _( "Disabled for this worker." );
    }
    std::string note = string_format( _( "Priority %d." ), priority );
    if( person.job.is_job_blocked( duty ) ) {
        const auto until = person.job.activity_cooldowns.at( duty.str() );
        note += " " + string_format( _( "Cooling down for %s." ), to_string( until - calendar::turn ) );
    }
    if( person.has_companion_mission() || travelling( person ) ||
        ( person.pos_abs_omt() != camp.camp_omt_pos() &&
          !camp.point_within_camp( person.pos_abs_omt() ) ) ) {
        note += _( "  Away." );
    } else if( !person.is_active() ) {
        note += _( "  Outside the loaded area." );
    } else if( person.in_sleep_state() ) {
        note += _( "  Asleep." );
    } else if( duty == ACT_CAMP_PATROL ) {
        const camp_patrol_shift_cache_view cache = camp.get_cached_current_patrol_shift_plan();
        if( !cache.plan || cache.freshness != camp_patrol_cache_freshness::current ) {
            note += cache.freshness == camp_patrol_cache_freshness::stale ?
                    _( "  Stale shift plan." ) : _( "  Shift plan unavailable." );
        } else {
            const auto &roster = cache.plan->roster;
            const auto &reserve = cache.plan->reserve_guards;
            if( describe_camp_patrol_guard_runtime( *cache.plan, person.getID(), calendar::turn ) ) {
                note += _( "  Assigned this shift." );
                note += person.has_camp_patrol_order() ? _( "  On patrol." ) :
                        _( "  No live patrol order." );
            } else if( std::find( reserve.begin(), reserve.end(), person.getID() ) != reserve.end() ) {
                note += _( "  Reserve this shift." );
            } else if( std::find( roster.begin(), roster.end(), person.getID() ) == roster.end() ) {
                note += _( "  Off roster." );
            } else {
                note += _( "  On roster." );
            }
        }
        if( camp.is_patrol_alarm_active() ) {
            note += _( "  Alarm active." );
        }
    } else if( person.has_camp_patrol_order() ) {
        note += _( "  Patrol takes precedence." );
    } else if( person.has_activity() || !person.activity.is_null() ) {
        note += _( "  Busy." );
    } else if( person.mission != NPC_MISSION_CAMP_RESIDENT ) {
        note += _( "  Off duty." );
    } else if( calendar::turn < person.last_job_scan + 10_minutes ) {
        note += " " + string_format( _( "Last scan %s ago." ),
                                     to_string( calendar::turn - person.last_job_scan ) );
    }
    if( duty != ACT_CAMP_PATROL ) {
        note += "\n" + camp_work::report( person, duty );
    }
    return note;
}

void add_duties( content &view, basecamp &camp, const comp_list &posted )
{
    const auto defaults = job_data().get_prioritised_vector();
    std::set<activity_id> duties( defaults.begin(), defaults.end() );
    for( const npc_ptr &worker : posted ) {
        const auto jobs = worker->job.get_prioritised_vector();
        duties.insert( jobs.begin(), jobs.end() );
    }
    const zone_manager &mgr = zone_manager::get_manager();
    for( const activity_id &duty : duties ) {
        row r;
        r.run = command::duty;
        r.duty = duty;
        r.key = "duty:" + duty.str();
        r.label = duty_name( duty );
        r.zone = duty_zone( duty );
        r.enabled = view.edit_duties && !posted.empty();
        const std::string area = r.zone.str().empty() ? "" : mgr.get_name_from_type( r.zone );
        int assigned = 0;
        // Nearby work is evaluated per worker. Two people can be on
        // different sides of the range limit for the same dry fishing spot.
        std::map<coverage, std::string> problems;
        const auto zone_problem = []( coverage issue ) {
            return issue == coverage::absent ? _( "No enabled zone nearby" ) :
                   _( "No deep, fishable water in the zone" );
        };
        for( const npc_ptr &worker : posted ) {
            if( !supports( *worker, duty ) ) {
                r.values.emplace_back( std::nullopt );
                r.notes.emplace_back( _( "Unsupported by this worker." ) );
                continue;
            }
            const int priority = worker->job.get_priority_of_job( duty );
            r.values.emplace_back( priority );
            std::string note = availability( camp, *worker, duty, priority );
            if( priority > 0 ) {
                ++assigned;
                const coverage result = nearby( camp, duty, r.zone, worker.get() );
                switch( result ) {
                    case coverage::absent:
                    case coverage::bad_water: {
                        std::string &names = problems[result];
                        names += ( names.empty() ? "" : ", " ) + worker_name( *worker, posted );
                        note += "\n" + std::string( zone_problem( result ) ) + ".";
                        break;
                    }
                    case coverage::unknown:
                        note += _( "\nLocal work unverified." );
                        break;
                    case coverage::unsafe:
                        note += _( "\nDangerous fields at the work site." );
                        break;
                    case coverage::dark:
                        note += _( "\nToo dark for this worker at the work site." );
                        break;
                    case coverage::ignored:
                        note += _( "\nOnly ignored or personal sorting squares nearby." );
                        break;
                    case coverage::unfinished:
                        note += _( "\nUnfinished construction nearby." );
                        break;
                    case coverage::present:
                        note += _( "\nMatching zone nearby." );
                        break;
                }
                const std::string problem = camp_work::last_problem( *worker, duty );
                if( view.edit_duties && !problem.empty() &&
                    ( result == coverage::present || result == coverage::unfinished ) ) {
                    row alert;
                    alert.run = command::coverage;
                    alert.person = worker->getID();
                    alert.key = "attempt:" + duty.str() + ":" + std::to_string( alert.person.get_value() );
                    alert.label = r.label + " • " + worker_name( *worker, posted );
                    alert.status = string_format( _( "Last: %s" ), problem );
                    alert.detail = note;
                    alert.duty = duty;
                    r.priority = true;
                    view.page( tab::overview ).push_back( std::move( alert ) );
                }
            }
            r.notes.push_back( std::move( note ) );
        }
        r.detail = string_format(
                       _( "Workers assigned: %d.  Higher priorities run first.  Zero disables." ),
                       assigned );
        if( !area.empty() ) {
            r.detail += "\n" + string_format( _( "Zone type • %s" ), area );
        }
        if( !view.edit_duties ) {
            r.detail += "\n" + std::string( _( "Duty editing is unavailable." ) );
        }
        if( r.zone == zone_type_LOOT_UNSORTED ) {
            r.detail += "\n" + std::string(
                            _( "Sorting also depends on unload options, ignored squares and space at a destination." ) );
        }
        const bool unstaffed = !assigned && nearby( camp, duty, r.zone, nullptr ) == coverage::present;
        if( unstaffed ) {
            problems.emplace( coverage::present, "" );
        }
        for( const auto &[issue, names] : problems ) {
            r.priority = true;
            const std::string status = unstaffed ? _( "Unstaffed" ) :
                                       issue == coverage::absent ? string_format( _( "No zone • %s" ), area ) :
                                       zone_problem( issue );
            if( !r.status.empty() ) {
                r.status += " • ";
            }
            r.status += status;
            if( unstaffed ) {
                r.detail = status + "\n" + r.detail;
            }
            if( view.edit_duties ) {
                row alert;
                alert.run = unstaffed ? command::coverage : command::zone;
                alert.key = "coverage:" + duty.str();
                if( problems.size() > 1 ) {
                    alert.key += issue == coverage::absent ? ":absent" : ":water";
                }
                alert.label = unstaffed ? r.label : r.label + " • " + names;
                alert.status = status;
                alert.detail = unstaffed ? r.detail : std::string( zone_problem( issue ) ) + "\n" + r.detail;
                alert.zone = r.zone;
                alert.duty = duty;
                view.page( tab::overview ).push_back( std::move( alert ) );
            }
        }
        view.page( tab::duties ).push_back( std::move( r ) );
    }
}

static npc_ptr current_worker( const basecamp &camp, character_id id )
{
    const npc_ptr worker = overmap_buffer.find_npc( id );
    return worker && !worker->is_dead() && worker->assigned_camp == camp.camp_omt_pos() &&
           g->get_follower_list().count( id ) ? worker : nullptr;
}

static bool commit( basecamp &camp, const std::vector<priority_change> &changes )
{
    if( changes.empty() || camp.accessed_by_radio() || !camp.allowed_access_by( get_avatar() ) ) {
        return false;
    }
    std::map<character_id, npc_ptr> workers;
    std::set<std::pair<character_id, activity_id>> seen;
    for( const priority_change &change : changes ) {
        npc_ptr &worker = workers[change.worker];
        if( !worker ) {
            worker = current_worker( camp, change.worker );
        }
        if( !worker || change.after < 0 || !seen.emplace( change.worker, change.duty ).second ||
            !supports( *worker, change.duty ) ||
            worker->job.get_priority_of_job( change.duty ) != change.before ) {
            return false;
        }
    }
    // set_task_priority can only reject an absent key. Validate the entire
    // batch before the first write, including any read-only copy sources.
    for( const priority_change &change : changes ) {
        if( change.before != change.after ) {
            workers.at( change.worker )->job.set_task_priority( change.duty, change.after );
        }
    }
    return true;
}

bool apply_priorities( const access &entry, const std::vector<priority_change> &changes )
{
    basecamp *camp = entry.resolve();
    return camp && !entry.radio && commit( *camp, changes );
}

static bool preview( const basecamp &camp, const std::vector<priority_change> &changes )
{
    uilist list;
    list.title = _( "Review priorities" );
    list.addentry( 0, true, 'a', _( "Apply these changes" ) );
    list.addentry( 1, true, 'q', _( "Back" ) );
    const comp_list posted = posted_at( camp.camp_omt_pos() );
    for( const priority_change &change : changes ) {
        npc_ptr worker = current_worker( camp, change.worker );
        if( !worker ) {
            return false;
        }
        if( change.before != change.after ) {
            list.addentry( -1, false, MENU_AUTOASSIGN, _( "%1$s • %2$s   %3$d → %4$d" ),
                           worker_name( *worker, posted ), duty_name( change.duty ), change.before, change.after );
        }
    }
    if( list.entries.size() <= 2 ) {
        popup( _( "No priorities would change." ) );
        return false;
    }
    list.allow_disabled = true;
    list.query();
    return list.ret == 0;
}

void edit_worker( basecamp &camp, character_id id, std::optional<activity_id> focus,
                  std::optional<int> suggested )
{
    const tripoint_abs_omt center = camp.camp_omt_pos();
    const character_id player = get_avatar().getID();
    const faction_id owner = camp.get_owner();
    while( npc_ptr worker = current_worker( camp, id ) ) {
        uilist list;
        list.title = worker_name( *worker, posted_at( center ) );
        list.text = _( "Assign job priority (0 to disable)" );
        const auto jobs = worker->job.get_prioritised_vector();
        list.addentry( 0, true, 'C', _( "Clear all priorities" ) );
        list.addentry( 1, true, 'S', _( "Set all priorities" ) );
        for( size_t i = 0; i < jobs.size(); ++i ) {
            list.addentry( i + 2, true, MENU_AUTOASSIGN, "%s : %d", duty_name( jobs[i] ),
                           worker->job.get_priority_of_job( jobs[i] ) );
            if( jobs[i] == focus ) {
                list.selected = i + 2;
            }
        }
        list.query();
        if( list.ret < 0 || static_cast<size_t>( list.ret ) >= jobs.size() + 2 ) {
            break;
        }
        const bool all = list.ret < 2;
        int value = 0;
        std::vector<priority_change> changes;
        for( const activity_id &job : jobs ) {
            if( all || job == jobs[list.ret - 2] ) {
                changes.push_back( { id, job, worker->job.get_priority_of_job( job ), 0 } );
            }
        }
        // A spoken suggestion can only prefill the first matching picker.
        const bool prefill = !all && jobs[list.ret - 2] == focus;
        focus.reset();
        if( list.ret ) {
            std::string question = _( "Priority for all jobs " );
            if( prefill ) {
                value = suggested.value_or( changes.front().before );
                question = string_format( _( "Priority for %1$s (currently %2$d)" ),
                                          duty_name( changes.front().duty ), changes.front().before );
            } else if( !all ) {
                question = string_format( _( "Priority for %s " ), duty_name( changes.front().duty ) );
            }
            if( !query_int( value, prefill, question ) ) {
                continue;
            }
        }
        for( priority_change &change : changes ) {
            change.after = value;
        }
        if( all && !preview( camp, changes ) ) {
            continue;
        }
        if( at_center( center ) != &camp || get_avatar().getID() != player ||
            camp.get_owner() != owner || !commit( camp, changes ) ) {
            popup( _( "The assignment has changed.  No priorities were written." ) );
            return;
        }
    }
}

static std::set<int> choose_targets( const std::string &title,
                                     const std::map<int, std::string> &names )
{
    std::set<int> selected;
    int pos = 1;
    while( true ) {
        uilist list;
        list.title = title;
        list.addentry( -2, !selected.empty(), 'a', _( "Continue" ) );
        for( const auto &name : names ) {
            list.addentry( name.first, true, MENU_AUTOASSIGN, "%s %s",
                           selected.count( name.first ) ? "[x]" : "[ ]", name.second );
        }
        list.selected = pos;
        list.query();
        if( list.ret == -2 ) {
            return selected;
        }
        if( !names.count( list.ret ) ) {
            return {};
        }
        pos = list.selected;
        if( !selected.erase( list.ret ) ) {
            selected.insert( list.ret );
        }
    }
}

void edit_duty( const access &entry, const content &view, const row &selection,
                character_id worker, bool bulk )
{
    basecamp *camp = entry.resolve();
    if( !camp || entry.radio || !view.edit_duties || selection.run != command::duty ) {
        return;
    }
    int column = -1;
    std::map<int, std::string> names;
    for( size_t i = 0; i < view.staff.size(); ++i ) {
        names[i] = view.staff[i].name;
        if( view.staff[i].id == worker ) {
            column = i;
        }
    }
    if( column < 0 ) {
        return;
    }
    enum scope { cell, person, duty, selected, copy, all, clear };
    int mode = cell;
    if( bulk ) {
        uilist options;
        options.title = _( "Edit recurring duties" );
        options.addentry( person, true, 'w', _( "One worker • %s" ), names.at( column ) );
        options.addentry( duty, true, 'd', _( "One duty • %s" ), selection.label );
        options.addentry( selected, true, 's', _( "Choose workers and duties" ) );
        options.addentry( copy, names.size() > 1, 'c', _( "Copy priorities from %s…" ),
                          names.at( column ) );
        options.addentry( all, true, 'a', _( "Set all priorities" ) );
        options.addentry( clear, true, 'x', _( "Clear all priorities" ) );
        options.query();
        if( options.ret < person || options.ret > clear ) {
            return;
        }
        mode = options.ret;
    }
    if( mode == person ) {
        edit_worker( *camp, worker );
        return;
    }

    std::set<int> columns;
    if( mode == cell ) {
        columns.insert( column );
    } else if( mode == copy || mode == selected ) {
        if( mode == copy ) {
            names.erase( column );
        }
        columns = choose_targets( _( "Choose workers" ), names );
    } else {
        for( const auto &name : names ) {
            columns.insert( name.first );
        }
    }
    if( columns.empty() ) {
        return;
    }
    const rows &duties = view.page( tab::duties );
    std::set<int> chosen;
    if( mode == selected ) {
        std::map<int, std::string> labels;
        for( size_t i = 0; i < duties.size(); ++i ) {
            if( duties[i].run == command::duty ) {
                labels[i] = duties[i].label;
            }
        }
        chosen = choose_targets( _( "Choose duties" ), labels );
        if( chosen.empty() ) {
            return;
        }
    }
    std::vector<priority_change> changes;
    for( size_t i = 0; i < duties.size(); ++i ) {
        const row &r = duties[i];
        if( r.run != command::duty || ( ( mode == cell || mode == duty ) && r.duty != selection.duty ) ||
            ( mode == selected && !chosen.count( i ) ) ) {
            continue;
        }
        if( mode == copy && r.values[column] ) {
            changes.push_back( { worker, r.duty, *r.values[column], *r.values[column] } );
        }
        for( int target : columns ) {
            if( !r.values[target] || ( mode == copy && !r.values[column] ) ) {
                continue;
            }
            changes.push_back( { view.staff[target].id, r.duty, *r.values[target],
                                 mode == copy ? *r.values[column] : 0 } );
        }
    }
    if( changes.empty() ) {
        popup( _( "This duty is unsupported for the selected workers." ) );
        return;
    }
    if( mode != clear && mode != copy ) {
        int value = 0;
        if( !query_int( value, false, mode == cell ? string_format( _( "%1$s • %2$s (0 to disable)" ),
                        names.at( column ), selection.label ) : _( "New priority (0 to disable)" ) ) ) {
            return;
        }
        for( priority_change &change : changes ) {
            change.after = value;
        }
    }
    if( ( mode == cell || preview( *camp, changes ) ) && !apply_priorities( entry, changes ) ) {
        popup( _( "The assignment has changed.  No priorities were written." ) );
    }
}

} // namespace camp_board
