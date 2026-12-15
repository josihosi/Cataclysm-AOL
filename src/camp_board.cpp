#include "camp_board.h"

#include <algorithm>
#include <set>
#include <utility>

#include "avatar.h"
#include "basecamp.h"
#include "calendar.h"
#include "camp_radio.h"
#include "cata_utility.h"
#include "coordinate_conversions.h"
#include "faction_ui.h"
#include "game.h"
#include "game_constants.h"
#include "iexamine.h"
#include "map.h"
#include "mapdata.h"
#include "npc.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "translations.h"

static const trait_id trait_DEBUG_HS( "DEBUG_HS" );

namespace camp_board
{

basecamp *at_center( const tripoint_abs_omt &pos )
{
    const overmap_with_local_coords om = overmap_buffer.get_existing_om_global( pos );
    if( !om ) {
        return nullptr;
    }
    const auto camp = om.om->find_camp( pos.xy() );
    return camp && ( *camp )->camp_omt_pos() == pos ? *camp : nullptr;
}

template<typename Predicate>
static bool all_camps_at( const tripoint_abs_omt &pos, Predicate matches )
{
    for( const auto &dir : base_camps::all_directions ) {
        basecamp *candidate = at_center( pos - dir.first );
        if( candidate && ( candidate->camp_omt_pos() == pos || candidate->point_within_camp( pos ) ) &&
            !matches( *candidate ) ) {
            return false;
        }
    }
    return true;
}

basecamp *at_site( const tripoint_abs_omt &pos )
{
    basecamp *match = nullptr;
    const bool unique = all_camps_at( pos, [&]( basecamp & candidate ) {
        if( match ) {
            return false;
        }
        match = &candidate;
        return true;
    } );
    return unique ? match : nullptr;
}

basecamp *contact_camp( const npc &person )
{
    if( person.has_companion_mission() ) {
        const npc_companion_mission &job = person.get_companion_mission();
        if( job.role_id != base_camps::id ||
            ( person.assigned_camp && person.assigned_camp != job.position ) ) {
            return nullptr;
        }
        return at_center( job.position );
    }
    return person.assigned_camp ? at_center( *person.assigned_camp ) : at_site( person.pos_abs_omt() );
}

bool claimed_by_other( const tripoint_abs_omt &center, const tripoint_abs_omt &pos )
{
    return !all_camps_at( pos, [&]( const basecamp & candidate ) {
        return candidate.camp_omt_pos() == center;
    } );
}

supply_scope::supply_scope( const basecamp &camp ) : center( camp.camp_omt_pos() )
{
}

bool supply_scope::includes( const tripoint_abs_ms &pt )
{
    const tripoint_abs_omt where = project_to<coords::omt>( pt );
    const auto found = checked.find( where );
    if( found != checked.end() ) {
        return found->second;
    }
    const bool allowed = !claimed_by_other( center, where );
    checked.emplace( where, allowed );
    return allowed;
}

comp_list workers_at( const tripoint_abs_omt &pos )
{
    // Remote workers can be outside the avatar's companion search radius.
    // The owning overmap is loaded by the lookup of the selected camp.
    comp_list result;
    std::set<character_id> seen;
    for( const npc_ptr &worker : overmap_buffer.get_overmap_npcs() ) {
        if( !worker || worker->is_dead() || !worker->has_companion_mission() ) {
            continue;
        }
        const npc_companion_mission &job = worker->get_companion_mission();
        if( job.position == pos && job.role_id == base_camps::id &&
            seen.insert( worker->getID() ).second ) {
            result.push_back( worker );
        }
    }
    return result;
}

comp_list follower_roster()
{
    comp_list result;
    for( const character_id id : g->get_follower_list() ) {
        const npc_ptr person = overmap_buffer.find_npc( id );
        if( person && !person->is_dead() ) {
            result.push_back( person );
        }
    }
    return result;
}

comp_list posted_at( const tripoint_abs_omt &pos )
{
    comp_list people = follower_roster();
    people.erase( std::remove_if( people.begin(), people.end(), [&]( const npc_ptr & worker ) {
        return worker->assigned_camp != pos;
    } ), people.end() );
    return people;
}

// Only add a character number when a name alone would make two choices
// indistinguishable. Actions always use the ID, even when names are unique.
std::string worker_name( const npc &person, const comp_list &candidates )
{
    const std::string name = person.get_name();
    const bool ambiguous = std::any_of( candidates.begin(), candidates.end(),
    [&]( const npc_ptr & other ) {
        return other && other->getID() != person.getID() && other->get_name() == name;
    } );
    // A narrow roster or duty column truncates the end of a long name.
    return ambiguous ? "(" + std::to_string( person.getID().get_value() ) + ") " + name : name;
}

bool travelling( const npc &person )
{
    // A resident can retain the final overmap steps after actually arriving.
    // The path is not a travel order once its destination has been reached.
    return person.is_travelling() || ( !person.omt_path.empty() && person.has_omt_destination() &&
                                       person.goal != person.pos_abs_omt() );
}

bool can_dispatch( const basecamp &camp, const npc &worker, bool preselected )
{
    if( worker.is_dead() || worker.is_hallucination() || worker.has_companion_mission() ||
        travelling( worker ) || camp_radio::on_squad( worker ) ) {
        return false;
    }
    if( !g->get_follower_list().count( worker.getID() ) ) {
        // A direct caller may already have a local ally before registration.
        // Never offer that exception in a picker or across camps or by radio.
        return preselected && !camp.accessed_by_radio() && !worker.assigned_camp &&
               worker.pos_abs_omt() == camp.camp_omt_pos() && worker.is_player_ally();
    }
    if( worker.assigned_camp ) {
        return worker.assigned_camp == camp.camp_omt_pos() &&
               ( camp.point_within_camp( worker.pos_abs_omt() ) ||
                 worker.pos_abs_omt() == camp.camp_omt_pos() );
    }
    const avatar &you = get_avatar();
    return !camp.accessed_by_radio() && worker.is_active() && you.posz() == worker.posz() &&
           rl_dist( you.pos_abs(), worker.pos_abs() ) <= SEEX * 2 &&
           you.sees( get_map(), worker.pos_bub() );
}

static bool bulletin_board_at( const map &here, const tripoint_bub_ms &location )
{
    return here.furn( location )->has_examine( iexamine::bulletin_board ) ||
           here.ter( location )->has_examine( iexamine::bulletin_board );
}

tripoint_abs_ms origin( const basecamp &camp, const map &here )
{
    const tripoint_abs_ms board = camp.get_bb_pos_abs();
    if( board != tripoint_abs_ms::zero ) {
        return board;
    }
    const tripoint_abs_omt site = camp.camp_omt_pos();
    if( const auto examined = examined_board( site ) ) {
        return *examined;
    }

    // An older job can be received by radio before a physical visit.
    // Read only already available map squares. Keep the legacy fallback
    // if the site is incomplete or there is no unique board to identify.
    const tripoint_abs_ms corner = project_to<coords::ms>( site );
    const tripoint_bub_ms first = here.get_bub( corner );
    const tripoint_bub_ms last = first + point( 2 * SEEX - 1, 2 * SEEY - 1 );
    if( !here.inbounds( first ) || !here.inbounds( last ) ) {
        return corner;
    }
    std::optional<tripoint_abs_ms> found;
    for( const tripoint_bub_ms &p : here.points_in_rectangle( first, last ) ) {
        if( !here.is_tile_loaded( p ) ) {
            return corner;
        }
        if( bulletin_board_at( here, p ) ) {
            if( found ) {
                return corner;
            }
            found = here.get_abs( p );
        }
    }
    return found.value_or( corner );
}

bool local_map_available( const basecamp &camp )
{
    // A follower can be standing next to the player while still posted
    // many miles away. Local actions use get_map(), not the speaker's post.
    const map &here = get_map();
    return here.inbounds( camp.camp_omt_pos() ) && here.inbounds( origin( camp, here ) );
}

basecamp *access::resolve() const
{
    avatar &you = get_avatar();
    basecamp *camp = at_center( center );
    if( !camp || you.getID() != player || camp->get_owner() != owner ||
        !camp->allowed_access_by( you ) || ( !radio && !local_map_available( *camp ) ) ) {
        return nullptr;
    }
    if( board ) {
        map &here = get_map();
        const tripoint_bub_ms location = here.get_bub( *board );
        if( radio || !here.inbounds( location ) || you.posz() != board->z() ||
            rl_dist( you.pos_abs(), *board ) > 1 ||
            !bulletin_board_at( here, location ) ||
            at_site( project_to<coords::omt>( *board ) ) != camp ) {
            return nullptr;
        }
    } else {
        const npc_ptr actor = overmap_buffer.find_npc( contact );
        if( !actor || actor->is_dead() || !camp->allowed_access_by( *actor ) ||
            ( assigned_contact && !actor->assigned_camp ) || contact_camp( *actor ) != camp ) {
            return nullptr;
        }
        if( radio ) {
            if( can_radio_contact( you, *actor ) != radio_contact_result::YES ) {
                return nullptr;
            }
        } else if( !can_contact( you, *actor ) ) {
            return nullptr;
        }
    }
    return camp;
}

bool local_only( mission_kind kind )
{
    switch( kind ) {
        case Camp_Distribute_Food:
        case Camp_Determine_Leadership:
        case Camp_Have_Meal:
        case Camp_Requests:
        case Camp_Locker_Policy:
        case Camp_Assign_Jobs:
        case Camp_Assign_Workers:
        case Camp_Abandon:
            return true;
        default:
            return false;
    }
}

bool recallable( const npc &worker )
{
    return worker.has_companion_mission() && worker.companion_mission_time <= calendar::turn - 24_hours;
}

std::optional<time_point> collection_time( const npc &worker )
{
    if( !worker.has_companion_mission() ) {
        return std::nullopt;
    }
    const mission_kind kind = worker.get_companion_mission().miss_id.id;
    const time_point start = worker.companion_mission_time;
    const time_point end = worker.companion_mission_time_ret;
    // Fixed-duration listings are inclusive. For other work the stored
    // deadline is exclusive and the picker can impose a longer minimum.
    time_duration minimum = 0_turns;
    switch( kind ) {
        case Camp_Gather_Materials:
        case Camp_Collect_Firewood:
            return start + 3_hours;
        case Camp_Foraging:
            return start + 4_hours;
        case Camp_Trapping:
        case Camp_Hunting:
            return start + 6_hours;
        case Camp_Cut_Logs:
        case Camp_Clearcut:
            minimum = 6_hours;
            break;
        case Camp_Menial:
        case Camp_Setup_Hide_Site:
        case Camp_Relay_Hide_Site:
        case Camp_Survey_Expansion:
        case Camp_Scouting:
        case Camp_Combat_Patrol:
            minimum = 3_hours;
            break;
        case Camp_OM_Fortifications:
            // A one-point legacy record has no orientation. It can still
            // be recalled, but must never reach the two-endpoint map update.
            if( worker.companion_mission_points.size() < 2 ) {
                return std::nullopt;
            }
            minimum = 3_hours;
            break;
        case Camp_Recruiting:
            minimum = 4_days;
            break;
        case Camp_Survey_Field:
        case Camp_Plow:
        case Camp_Plant:
        case Camp_Harvest:
        case Camp_Upgrade:
        case Camp_Crafting:
            break;
        default:
            return std::nullopt;
    }
    if( kind != Camp_Crafting && get_avatar().has_trait( trait_DEBUG_HS ) ) {
        return calendar::turn;
    }
    if( end == calendar::turn_max ) {
        return std::nullopt;
    }
    if( minimum > 0_turns || kind == Camp_Survey_Field ) {
        return std::max( start + minimum, end + 1_turns );
    }
    return end + 1_turns;
}

bool ready( const npc &worker )
{
    const std::optional<time_point> when = collection_time( worker );
    return when && *when <= calendar::turn;
}

tab home( mission_kind kind )
{
    switch( kind ) {
        case Camp_Assign_Workers:
            return tab::people;
        case Camp_Assign_Jobs:
            return tab::duties;
        case Camp_Upgrade:
        case Camp_Survey_Field:
        case Camp_Survey_Expansion:
        case Camp_OM_Fortifications:
            return tab::construction;
        case Camp_Distribute_Food:
        case Camp_Have_Meal:
        case Camp_Requests:
        case Camp_Locker_Policy:
            return tab::stores;
        case Camp_Determine_Leadership:
        case Camp_Abandon:
        case Camp_Hide_Mission:
        case Camp_Reveal_Mission:
            return tab::administration;
        default:
            return tab::missions;
    }
}

std::string title( tab page )
{
    switch( page ) {
        case tab::overview:
            return _( "Overview" );
        case tab::people:
            return _( "People" );
        case tab::duties:
            return _( "Duties" );
        case tab::missions:
            return _( "Missions" );
        case tab::construction:
            return _( "Construction" );
        case tab::stores:
            return _( "Stores" );
        case tab::administration:
            return _( "Administration" );
        case tab::count:
            break;
    }
    return {};
}

std::string provider( const point_rel_omt &dir )
{
    const auto it = base_camps::all_directions.find( dir );
    if( it == base_camps::all_directions.end() ) {
        return _( "Unknown" );
    }
    return dir == base_camps::base_dir ? _( "Center" ) : trim( it->second.tab_title.translated() );
}

} // namespace camp_board
