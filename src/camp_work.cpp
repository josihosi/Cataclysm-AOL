#include "camp_work.h"

#include <utility>

#include "character.h"
#include "clzones.h"
#include "npc.h"
#include "string_formatter.h"
#include "translations.h"

namespace camp_work
{
void record( Character &who, const activity_id &duty, outcome result,
             std::optional<tripoint_abs_ms> location, std::string missing )
{
    npc *worker = who.as_npc();
    if( !worker || !worker->assigned_camp || worker->has_companion_mission() ||
        worker->job.get_priority_of_job( duty ) <= 0 ) {
        return;
    }
    worker->job.last_attempt.insert_or_assign( duty, observation{ worker->getID(),
            *worker->assigned_camp, calendar::turn, zone_manager::get_manager().revision(),
            result, location, std::move( missing ) } );
}

void supplies_changed( npc &who )
{
    // A newly accepted item can resolve the worker's old supply problem.
    // Leave the actual retry to the next normal job scan.
    for( auto it = who.job.last_attempt.begin(); it != who.job.last_attempt.end(); ) {
        const outcome last = it->second.result;
        if( last == outcome::needs_supplies || last == outcome::supply_failed ||
            last == outcome::no_supply_route || last == outcome::no_capacity ||
            last == outcome::retry_suppressed ) {
            it = who.job.last_attempt.erase( it );
        } else {
            ++it;
        }
    }
}

static std::string description( outcome result )
{
    switch( result ) {
        case outcome::no_work:
            return _( "No suitable work found." );
        case outcome::refused:
            return _( "Refused this work." );
        case outcome::no_skill:
            return _( "Required skill missing." );
        case outcome::occupied:
            return _( "Work spot occupied." );
        case outcome::reserved:
            return _( "Site or provider reserved for crafting." );
        case outcome::blocked:
            return _( "Work spot blocked." );
        case outcome::too_dark:
            return _( "Too dark to continue." );
        case outcome::needs_supplies:
            return _( "Could not find usable supplies." );
        case outcome::fetching:
            return _( "Fetching supplies." );
        case outcome::supplied:
            return _( "Fetch requirements met." );
        case outcome::supply_failed:
            return _( "Could not bring the required supplies." );
        case outcome::no_drop_space:
            return _( "No place to put fetched supplies." );
        case outcome::retry_suppressed:
            return _( "Fetch already tried that turn." );
        case outcome::no_supply_route:
            return _( "Could not reach supplies." );
        case outcome::no_work_route:
            return _( "Could not reach the work spot." );
        case outcome::no_capacity:
            return _( "Could not carry an item." );
        case outcome::no_destination:
            return _( "No usable sorting destination." );
        case outcome::working:
            return _( "Started work." );
        case outcome::travelling:
            return _( "On the way to work." );
        case outcome::unknown:
            break;
    }
    return _( "Cause unknown." );
}

static const observation *latest( const npc &who, const activity_id &duty )
{
    const auto entry = who.job.last_attempt.find( duty );
    if( entry == who.job.last_attempt.end() || entry->second.worker != who.getID() ||
        who.assigned_camp != entry->second.camp || entry->second.when > calendar::turn ||
        who.has_companion_mission() || who.is_travelling() ) {
        return nullptr;
    }
    return &entry->second;
}

std::string last_problem( const npc &who, const activity_id &duty )
{
    const observation *last = latest( who, duty );
    if( !last || last->zone_revision != zone_manager::get_manager().revision() ) {
        return {};
    }
    switch( last->result ) {
        case outcome::no_work:
        case outcome::unknown:
        case outcome::fetching:
        case outcome::supplied:
        case outcome::travelling:
        case outcome::working:
            return {};
        case outcome::needs_supplies: {
            // list_missing() puts a localized heading on its own line.
            // Keep the full set of alternatives in the worker's details.
            const size_t heading = last->missing.find( '\n' );
            if( heading != std::string::npos && heading + 1 < last->missing.size() ) {
                const size_t line = heading + 1;
                return string_format( _( "Missing %s" ), last->missing.substr(
                                          line, last->missing.find( '\n', line ) - line ) );
            }
            return description( last->result );
        }
        default:
            return description( last->result );
    }
}

std::string report( const npc &who, const activity_id &duty )
{
    const observation *current = latest( who, duty );
    if( !current ) {
        return _( "No recent attempt observed." );
    }
    const observation &last = *current;
    std::string label = last.zone_revision == zone_manager::get_manager().revision() ?
                        _( "Last attempt" ) : _( "Before zone changes" );
    label += " " + to_string( last.when );
    if( last.location ) {
        label += " " + last.location->to_string();
    }
    label += "  " + description( last.result );
    if( !last.missing.empty() ) {
        label += "\n" + last.missing;
    }
    return label;
}
} // namespace camp_work
