#include "overmapbuffer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <type_traits>

#include "active_time.h"
#include "basecamp.h"
#include "bandit_live_world_probe.h"
#include "calendar.h"
#include "cata_assert.h"
#include "cata_utility.h"
#include "character.h"
#include "character_id.h"
#include "city.h"
#include "color.h"
#include "coordinates.h"
#include "cuboid_rectangle.h"
#include "creature_tracker.h"
#include "debug.h"
#include "filesystem.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "horde_entity.h"
#include "horde_map.h"
#include "migo_population_native.h"
#include "migo_tower_native.h"
#include "imgui/imgui.h"
#include "json.h"
#include "json_loader.h"
#include "line.h"
#include "map.h"
#include "mapgendata.h"
#include "memory_fast.h"
#include "messages.h"
#include "mod_manager.h"
#include "mongroup.h"
#include "monster.h"
#include "mtype.h"
#include "npc.h"
#include "omdata.h"
#include "overmap.h"
#include "overmap_connection.h"
#include "overmap_types.h"
#include "overmap_worldgen.h"
#include "path_info.h"
#include "perf.h"
#include "point.h"
#include "physical_light.h"
#include "regional_settings.h"
#include "rng.h"
#include "simple_pathfinding.h"
#include "string_formatter.h"
#include "text.h"
#include "translations.h"
#include "vehicle.h"
#include "worldfactory.h"
#include "zzip.h"

static const oter_type_str_id oter_type_bridgehead_ground( "bridgehead_ground" );
static const oter_type_str_id oter_type_bridgehead_ramp( "bridgehead_ramp" );
static const oter_type_str_id oter_type_sub_ramp_above( "sub_ramp_above" );
static const oter_type_str_id oter_type_sub_ramp_below( "sub_ramp_below" );

static const int default_search_range = OMAPX * 5;

// Moved from obsolete coordinate_conversions.h to its only remaining user.
static int omt_to_sm_copy( int a )
{
    return 2 * a;
}

overmapbuffer overmap_buffer;

namespace predator_activation
{
void activity_interval::evaluate( int now, bool eligible )
{
    if( last_world < 0 ) {
        adopted_world = last_world = now;
        active = eligible;
        active_delta = 0;
    } else if( now >= last_world ) {
        if( now > last_world ) {
            const int elapsed = now - last_world;
            active_delta = active && eligible ?
                           active_time::clipped_turns( now, last_world, elapsed ) : 0;
            suspended_turns += elapsed - active_delta;
            last_world = now;
        } else if( !eligible ) {
            active_delta = 0;
        }
        active = eligible;
    }
}

std::int64_t activity_interval::suspension_at( int now ) const
{
    return suspended_turns + ( !active && last_world >= 0 ?
                              std::max( 0, now - last_world ) : 0 );
}

std::int64_t activity_interval::active_at( int now ) const
{
    return adopted_world < 0 ? 0 : std::max<std::int64_t>( 0,
           static_cast<std::int64_t>( now ) - adopted_world - suspension_at( now ) );
}

void activity_interval::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "adopted_world", adopted_world );
    json.member( "last_world", last_world );
    json.member( "active", active );
    json.member( "suspended_turns", suspended_turns );
    json.end_object();
}

void activity_interval::deserialize( const JsonObject &json )
{
    *this = activity_interval();
    json.read( "adopted_world", adopted_world );
    json.read( "last_world", last_world );
    json.read( "active", active );
    json.read( "suspended_turns", suspended_turns );
    suspended_turns = std::max<std::int64_t>( 0, suspended_turns );
}

void actor_record::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "actor_id", actor_id );
    json.member( "type", type );
    json.member( "epoch", epoch );
    json.member( "owner", static_cast<int>( owner ) );
    json.member( "position", position );
    json.member( "activity", activity );
    if( owner == representation::captured ) {
        json.member( "capture_item_uid", capture_item_uid );
    }
    json.end_object();
}

void actor_record::deserialize( const JsonObject &json )
{
    *this = actor_record();
    json.read( "actor_id", actor_id );
    json.read( "type", type );
    json.read( "epoch", epoch );
    const int saved_owner = json.get_int( "owner", static_cast<int>( representation::dead ) );
    if( saved_owner >= static_cast<int>( representation::local ) &&
        saved_owner <= static_cast<int>( representation::captured ) ) {
        owner = static_cast<representation>( saved_owner );
    }
    json.read( "position", position );
    json.read( "activity", activity );
    json.read( "capture_item_uid", capture_item_uid );
    if( owner == representation::captured ) {
        position.reset();
        activity.active = false;
        confirmed = capture_item_uid > 0;
    }
}

const actor_record *world_state::find( const std::string &id ) const
{
    const auto entry = actors.find( id );
    return entry == actors.end() ? nullptr : &entry->second;
}

actor_record *world_state::find( const std::string &id )
{
    const auto entry = actors.find( id );
    return entry == actors.end() ? nullptr : &entry->second;
}

void world_state::index_position( const actor_record &actor, bool add )
{
    if( !actor.confirmed || actor.owner == representation::dead ||
        actor.owner == representation::captured || !actor.position ) {
        return;
    }
    const auto p = project_to<coords::omt>( *actor.position ).xy();
    if( add ) {
        positions[p.x()][p.y()].insert( actor.actor_id );
    } else {
        auto x = positions.find( p.x() );
        if( x == positions.end() ) {
            return;
        }
        auto y = x->second.find( p.y() );
        if( y != x->second.end() ) {
            y->second.erase( actor.actor_id );
            if( y->second.empty() ) {
                x->second.erase( y );
            }
        }
        if( x->second.empty() ) {
            positions.erase( x );
        }
    }
}

bool world_state::confirm( const std::string &id, const std::string &type,
                          std::uint64_t epoch, representation owner,
                          const tripoint_abs_ms &position, int now )
{
    if( id.empty() || owner == representation::dead || owner == representation::captured || now < 0 ) {
        return false;
    }
    auto found = actors.find( id );
    if( found != actors.end() &&
        ( found->second.owner == representation::dead ||
          found->second.owner == representation::captured || epoch < found->second.epoch ||
          ( found->second.confirmed && ( epoch != found->second.epoch ||
                                        owner != found->second.owner ||
                                        found->second.position != position ) ) ) ) {
        return false;
    }
    auto &actor = actors[id];
    if( actor.confirmed && actor.position == position && actor.type == type ) {
        return true;
    }
    index_position( actor, false );
    if( actor.position && actor.position != position ) {
        forget_legacy_entry( id );
    }
    actor.actor_id = id;
    actor.type = type;
    actor.epoch = epoch;
    actor.owner = owner;
    actor.position = position;
    actor.confirmed = true;
    if( actor.activity.last_world < 0 ) {
        actor.activity.evaluate( now, false );
    }
    index_position( actor, true );
    invalidate_activation();
    return true;
}

bool world_state::owns( const std::string &id, std::uint64_t epoch,
                       representation owner, const tripoint_abs_ms &position ) const
{
    const auto *actor = find( id );
    return actor && actor->confirmed && actor->epoch == epoch && actor->owner == owner &&
           owner != representation::dead && actor->position == position;
}

bool world_state::move( const std::string &id, std::uint64_t epoch, representation owner,
                        const tripoint_abs_ms &from, const tripoint_abs_ms &to )
{
    if( !owns( id, epoch, owner, from ) ) {
        return false;
    }
    auto &actor = *find( id );
    index_position( actor, false );
    if( from != to ) {
        forget_legacy_entry( id );
    }
    actor.position = to;
    index_position( actor, true );
    invalidate_activation();
    return true;
}

bool world_state::transfer( const std::string &id, std::uint64_t old_epoch,
                           representation from, representation to,
                           const tripoint_abs_ms &position, int now )
{
    auto *actor = find( id );
    if( now < 0 || !actor || !actor->confirmed || actor->epoch != old_epoch || actor->owner != from ||
        from == representation::dead || to == representation::dead ||
        from == representation::captured || to == representation::captured ) {
        return false;
    }
    index_position( *actor, false );
    forget_legacy_entry( id );
    actor->epoch = old_epoch + 1;
    actor->owner = to;
    actor->position = position;
    index_position( *actor, true );
    invalidate_activation();
    return true;
}

bool world_state::capture( const std::string &id, std::uint64_t epoch,
                           const tripoint_abs_ms &position, std::int64_t item_uid, int now )
{
    if( item_uid <= 0 || now < 0 || epoch > std::numeric_limits<std::uint64_t>::max() - 2 ||
        !owns( id, epoch, representation::local, position ) ||
        find( id )->activity.last_world > now ) {
        return false;
    }
    auto &actor = *find( id );
    index_position( actor, false );
    forget_legacy_entry( id );
    actor.activity.evaluate( now, false );
    actor.owner = representation::captured;
    actor.epoch = epoch + 1;
    actor.position.reset();
    actor.capture_item_uid = item_uid;
    active_ids.erase( id );
    invalidate_activation();
    return true;
}

bool world_state::release_capture( const std::string &id, std::uint64_t captured_epoch,
                                   std::int64_t item_uid, const tripoint_abs_ms &position, int now )
{
    auto *actor = find( id );
    if( !actor || !actor->confirmed || actor->owner != representation::captured ||
        actor->epoch != captured_epoch || actor->capture_item_uid != item_uid ||
        item_uid <= 0 || now < actor->activity.last_world ||
        captured_epoch == std::numeric_limits<std::uint64_t>::max() ) {
        return false;
    }
    actor->activity.evaluate( now, false );
    actor->owner = representation::local;
    actor->epoch = captured_epoch + 1;
    actor->position = position;
    actor->capture_item_uid = 0;
    index_position( *actor, true );
    invalidate_activation();
    return true;
}

void world_state::record_death( const std::string &id, std::uint64_t epoch, int now )
{
    if( id.empty() ) {
        return;
    }
    auto &actor = actors[id];
    if( actor.epoch > epoch ) {
        return;
    }
    index_position( actor, false );
    forget_legacy_entry( id );
    actor.actor_id = id;
    actor.epoch = epoch;
    actor.owner = representation::dead;
    actor.position.reset();
    actor.confirmed = true;
    actor.activity.evaluate( now, false );
    active_ids.erase( id );
    invalidate_activation();
}

std::string world_state::legacy_identity( const std::string &entry,
        const std::string &proposed )
{
    const auto found = legacy_entries.find( entry );
    if( found != legacy_entries.end() ) {
        return found->second;
    }
    if( entry.empty() || proposed.empty() ) {
        return proposed;
    }
    legacy_actor_entries[proposed] = entry;
    return legacy_entries.emplace( entry, proposed ).first->second;
}

void world_state::forget_legacy_entry( const std::string &id )
{
    const auto old = legacy_actor_entries.find( id );
    if( old != legacy_actor_entries.end() ) {
        legacy_entries.erase( old->second );
        legacy_actor_entries.erase( old );
    }
}

void world_state::refresh( const point_abs_omt &center, int now,
                           const zombie_rider_overmap_ai::rider_band_registry &bands )
{
    if( evaluated_world == now && evaluated_center == center ) {
        return;
    }
    std::set<std::string> eligible;
    const auto available = []( const actor_record *actor ) {
        if( !actor || !actor->confirmed || actor->owner == representation::dead ||
            actor->owner == representation::captured || !actor->position ) {
            return false;
        }
        if( actor->owner == representation::local ) {
            // A removed local body is missing, not a surviving range witness.
            // This is a bounded tracker lookup, never a loaded-actor scan or
            // a far-map read, and grants no death/loss knowledge.
            if( !g ) {
                return false;
            }
            const auto body = get_creature_tracker().find( *actor->position );
            return body && body->is_caol_predator() && body->pos_abs() == *actor->position &&
                   body->predator_state().actor_id == actor->actor_id &&
                   body->predator_state().handoff_epoch == actor->epoch;
        }
        return true;
    };
    for( auto x = positions.lower_bound( center.x() - 40 );
         x != positions.end() && x->first <= center.x() + 40; ++x ) {
        for( auto y = x->second.lower_bound( center.y() - 40 );
             y != x->second.end() && y->first <= center.y() + 40; ++y ) {
            for( const auto &id : y->second ) {
                const auto *actor = find( id );
                if( !available( actor ) ) {
                    continue;
                }
                eligible.insert( id );
                if( actor->type == "mon_zombie_rider" ) {
                    for( const auto &peer_id : bands.living_actor_ids( id ) ) {
                        const auto *peer = find( peer_id );
                        if( available( peer ) ) {
                            eligible.insert( peer_id );
                        }
                    }
                }
            }
        }
    }
    // Only previously active or currently eligible entities need settlement.
    // Frozen history computes suspended elapsed lazily from its last boundary.
    auto changed = active_ids;
    changed.insert( eligible.begin(), eligible.end() );
    for( const auto &id : changed ) {
        if( auto *actor = find( id ) ) {
            actor->activity.evaluate( now, eligible.count( id ) > 0 );
        }
    }
    active_ids = std::move( eligible );
    evaluated_center = center;
    evaluated_world = now;
}

void world_state::invalidate_activation()
{
    evaluated_world = -1;
}

const std::set<std::string> &world_state::active_actors() const
{
    return active_ids;
}

void world_state::clear()
{
    actors.clear();
    legacy_entries.clear();
    legacy_actor_entries.clear();
    positions.clear();
    active_ids.clear();
    evaluated_center.reset();
    evaluated_world = -1;
    bootstrapped = bootstrapping = false;
}

void world_state::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "actors" );
    json.start_array();
    for( const auto &entry : actors ) {
        json.write( entry.second );
    }
    json.end_array();
    json.member( "legacy_entries", legacy_entries );
    json.end_object();
}

void world_state::deserialize( const JsonObject &json )
{
    clear();
    for( JsonObject entry : json.get_array( "actors" ) ) {
        actor_record actor;
        actor.deserialize( entry );
        if( !actor.actor_id.empty() ) {
            if( actor.activity.active ) {
                active_ids.insert( actor.actor_id );
            }
            actors.emplace( actor.actor_id, std::move( actor ) );
        }
    }
    json.read( "legacy_entries", legacy_entries );
    for( const auto &entry : legacy_entries ) {
        legacy_actor_entries.emplace( entry.second, entry.first );
    }
}
} // namespace predator_activation

overmapbuffer::overmapbuffer()
    : last_requested_overmap( nullptr )
{
}

const city_reference city_reference::invalid{ nullptr, tripoint_abs_sm(), -1 };

int city_reference::get_distance_from_bounds() const
{
    cata_assert( city != nullptr );
    return distance - omt_to_sm_copy( city->size );
}

int camp_reference::get_distance_from_bounds() const
{
    cata_assert( camp != nullptr );
    return distance - omt_to_sm_copy( 4 );
}

std::string overmapbuffer::terrain_filename( const point_abs_om &p )
{
    return string_format( "o.%d.%d", p.x(), p.y() );
}

cata_path overmapbuffer::player_filename( const point_abs_om &p )
{
    return PATH_INFO::current_dimension_player_save_path() + string_format( ".seen.%d.%d", p.x(),
            p.y() );
}

overmap &overmapbuffer::get( const point_abs_om &p )
{
    // Recursive lookups of the same map must not flood the first request receipt.
    const bool trace_request = bandit_live_world_probe::begin_overmap_request( p.x(), p.y() );
    const auto record_branch = [&]( const char *branch, const overmap *existing = nullptr ) {
        if( !trace_request ||
            !bandit_live_world_probe::transition_events_enabled() ) {
            return;
        }
        bandit_live_world_probe::transition_event event;
        event.domain = "worldgen";
        event.transition = "overmap_request";
        event.site_id = "overmap@" + p.to_string();
        event.operation_id = event.site_id;
        event.outcome = branch;
        if( existing ) {
            const auto dimension = g->get_dimension_prefix();
            event.reason = string_format( "dimension=%s layout=%s region=%s cities=%zu",
                                          dimension.str(), dimension->get_region_layout().str(),
                                          existing->get_settings().id.str(), existing->cities.size() );
        } else {
            event.reason = "overmapbuffer::get";
        }
        event.turn = to_turn<int>( calendar::turn );
        bandit_live_world_probe::record_transition_event( std::move( event ) );
    };
    if( last_requested_overmap != nullptr && last_requested_overmap->pos() == p ) {
        record_branch( "cached_last", last_requested_overmap );
        return *last_requested_overmap;
    }

    const auto it = overmaps.find( p );
    if( it != overmaps.end() ) {
        record_branch( "cached_map", it->second.get() );
        return *( last_requested_overmap = it->second.get() );
    }

    // That constructor loads an existing overmap or creates a new one.
    record_branch( "create" );
    overmap &new_om = *( overmaps[ p ] = std::make_unique<overmap>( p ) );
    global_state.overmap_count++;
    new_om.populate();
    confirm_predator_owners( new_om );
    // Note: fix_mongroups might load other overmaps, so overmaps.back() is not
    // necessarily the overmap at (x,y)
    fix_mongroups( new_om );
    fix_npcs( new_om );

    last_requested_overmap = &new_om;
    record_branch( "request_complete" );
    return new_om;
}

void overmapbuffer::create_custom_overmap( const point_abs_om &p, overmap_special_batch &specials )
{
    if( last_requested_overmap != nullptr ) {
        auto om_iter = overmaps.find( p );
        if( om_iter != overmaps.end() && om_iter->second.get() == last_requested_overmap ) {
            last_requested_overmap = nullptr;
        }
    }
    overmap &new_om = *( overmaps[ p ] = std::make_unique<overmap>( p ) );
    global_state.overmap_count++;
    new_om.populate( specials );
    confirm_predator_owners( new_om );
}

void overmapbuffer::fix_mongroups( overmap &new_overmap )
{
    for( auto it = new_overmap.zg.begin(); it != new_overmap.zg.end(); ) {
        mongroup &mg = it->second;
        // spawn related code simply sets population to 0 when they have been
        // transformed into spawn points on a submap, the group can then be removed
        if( mg.empty() ) {
            new_overmap.zg.erase( it++ );
            continue;
        }
        // Inside the bounds of the overmap?
        point_abs_om omp;
        point_om_sm sm_rem;
        std::tie( omp, sm_rem ) = project_remain<coords::om>( mg.abs_pos.xy() );
        if( omp == new_overmap.pos() ) {
            ++it;
            continue;
        }
        if( !has( omp ) ) {
            // Don't generate new overmaps, as this can be called from the
            // overmap-generating code.
            ++it;
            continue;
        }
        overmap &om = get( omp );
        om.spawn_mon_group( mg, 1 );
        new_overmap.zg.erase( it++ );
    }
}

void overmapbuffer::fix_nemesis( overmap &new_overmap, bool fullbody )
{
    for( std::multimap<tripoint_om_sm, mongroup>::iterator it = new_overmap.zg.begin();
         it != new_overmap.zg.end(); ) {
        mongroup &mg = it->second;

        //if it's not the nemesis, continue
        if( mg.behaviour != mongroup::horde_behaviour::nemesis ||
            ( !mg.monsters.empty() ) != fullbody ) {
            ++it;
            continue;
        }

        point_abs_om omp;
        point_om_sm sm_rem;
        std::tie( omp, sm_rem ) = project_remain<coords::om>( mg.abs_pos.xy() );
        //if the nemesis's abs coordinates put it in this overmap, it belongs here
        if( omp == new_overmap.pos() ) {
            ++it;
            continue;
        }

        //otherwise, place it in the overmap that corresponds to its abs_sm coords
        overmap &om = get( omp );
        if( fullbody ) {
            // move_nemesis has only prepared abs_pos. Its original native
            // key still owns the source until this destination accepts it.
            const auto source = project_combine( new_overmap.pos(), it->first );
            const auto source_ms = project_to<coords::ms>( source );
            const auto destination_ms = project_to<coords::ms>( mg.abs_pos );
            auto &activity = global_state.predator_activity;
            bool accepted = om.safe_at_worldgen.count( project_to<coords::omt>( mg.rel_pos() ) ) == 0;
            std::set<std::string> identities;
            for( const monster &body : mg.monsters ) {
                if( body.is_caol_predator() ) {
                    const auto &life = body.predator_state();
                    accepted = accepted && !body.is_dead() &&
                               identities.insert( life.actor_id ).second &&
                               activity.owns( life.actor_id, life.handoff_epoch,
                                       predator_activation::representation::group, source_ms );
                }
            }
            if( !accepted ) {
                mg.abs_pos = source; // Uncommitted candidate only; no reverse movement/debit.
                ++it;
                continue;
            }
            const auto destination_key = mg.rel_pos();
            auto node = new_overmap.zg.extract( it++ );
            node.key() = destination_key;
            const auto placed = om.zg.insert( std::move( node ) );
            // Native multimap insertion cannot reject a key. No callback or
            // body work intervenes between the complete lease check and these
            // same-representation position commits; epochs do not change.
            for( const monster &body : placed->second.monsters ) {
                if( body.is_caol_predator() ) {
                    const auto &life = body.predator_state();
                    const bool committed = activity.move( life.actor_id, life.handoff_epoch,
                                           predator_activation::representation::group, source_ms,
                                           destination_ms );
                    cata_assert( committed );
                }
            }
            continue;
        }
        om.spawn_mon_group( mg, 1 );
        new_overmap.zg.erase( it++ );
        //there should only be one nemesis, so we can break after finding it
        break;
    }
}

void overmapbuffer::fix_npcs( overmap &new_overmap )
{
    // First step: move all npcs that are located outside of the given overmap
    // into a separate container. After that loop, new_overmap.npcs is no
    // accessed anymore!
    decltype( overmap::npcs ) to_relocate;
    for( auto it = new_overmap.npcs.begin(); it != new_overmap.npcs.end(); ) {
        npc &np = **it;
        const tripoint_abs_omt npc_omt_pos = np.pos_abs_omt();
        const point_abs_om npc_om_pos = project_to<coords::om>( npc_omt_pos.xy() );
        if( npc_om_pos == new_overmap.pos() ) {
            // NPC is still in the same overmap (common case), nothing to do
            ++it;
            continue;
        }
        to_relocate.push_back( *it );
        it = new_overmap.npcs.erase( it );
    }
    // Second step: put them back where they belong. This step involves loading
    // new overmaps (via `get`), which does in turn call this function for the
    // newly loaded overmaps. This in turn may move NPCs from the second overmap
    // back into the first overmap. This messes up the iteration of it. The
    // iteration is therefore done in a separate step above (which does *not*
    // involve loading new overmaps).
    for( auto &ptr : to_relocate ) {
        npc &np = *ptr;
        const tripoint_abs_omt npc_omt_pos = np.pos_abs_omt();
        const point_abs_om npc_om_pos = project_to<coords::om>( npc_omt_pos.xy() );
        const point_abs_om loc = new_overmap.pos();
        if( !has( npc_om_pos ) ) {
            // This can't really happen without save editing
            // Just move the NPC back into the bounds of new_overmap, as close
            // as possible to where they were supposed to be.
            debugmsg( "NPC %s is out of bounds at %s, on non-generated overmap %s",
                      np.get_name(), npc_omt_pos.to_string(), loc.to_string() );
            // bounding box for new_overmap in omt coords
            const half_open_rectangle<point_abs_omt> om_bounds( project_to<coords::omt>( loc ),
                    project_to<coords::omt>( loc + point( 1, 1 ) ) ); // NOLINT(cata-use-named-point-constants)
            const tripoint_abs_omt adjusted_omt_pos( clamp( npc_omt_pos.xy(), om_bounds ),  npc_omt_pos.z() );
            np.spawn_at_omt( adjusted_omt_pos );
            new_overmap.npcs.push_back( ptr );
            continue;
        }

        // Simplest case: just move the pointer
        get( npc_om_pos ).insert_npc( ptr );
    }
}

void overmapbuffer::save()
{
    for( auto &omp : overmaps ) {
        // Note: this may throw io errors from std::ofstream
        omp.second->save();
    }
}

void overmapbuffer::reset()
{
    overmaps.clear();
    global_state.highway_intersections.clear();
    last_requested_overmap = nullptr;
}

void overmapbuffer::clear()
{
    overmaps.clear();
    known_non_existing.clear();
    global_state.clear();
    last_requested_overmap = nullptr;
}

void overmap_global_state::clear()
{
    placed_unique_specials.clear();
    unique_special_count.clear();
    unique_special_decks.clear();
    highway_intersections.clear();
    bandit_live_world.clear();
    migo_populations.clear();
    migo_towers.clear();
    zombie_rider_light_memory.clear();
    zombie_rider_light_memory_last_turn = calendar::turn_zero;
    zombie_rider_bands.clear();
    predator_activity.clear();
    placed_regions.clear();
    overmap_count = 0;
    major_river_count = 0;
}

void overmapbuffer::reconcile_rider_band_encounters()
{
    struct rider_snapshot {
        std::string actor_id;
        monster *rider = nullptr;
        tripoint_abs_ms position = tripoint_abs_ms::zero;
    };
    std::vector<rider_snapshot> riders;
    std::set<std::string> seen_actor_ids;
    const auto add_rider = [&riders, &seen_actor_ids, this]( monster & rider ) {
        if( rider.type->id.str() != "mon_zombie_rider" || rider.is_dead() ) {
            return;
        }
        // Older saves and fixture-created local riders can legitimately lack
        // the lifecycle payload that constructors give new predators.  This
        // is the ownership boundary, so restore the durable identity before
        // considering an encounter; never use a process-local creature ID.
        rider.ensure_predator_state();
        if( !predator_activity_for( rider, predator_activation::representation::local,
                                   rider.pos_abs() ) ) {
            return;
        }
        const std::string actor_id = rider.predator_state().actor_id;
        if( actor_id.empty() || !seen_actor_ids.insert( actor_id ).second ) {
            return;
        }
        global_state.zombie_rider_bands.reconcile_cache( actor_id, rider.predator_state() );
        riders.push_back( { actor_id, &rider, rider.pos_abs() } );
    };

    // Only local bodies can supply the reciprocal sight and native route
    // required below. Abstract endpoint proximity establishes no encounter;
    // do not prepare distant payloads or their projected band caches here.
    // The registry retains membership; this local pass refreshes projections.
    for( monster &rider : g->all_monsters() ) {
        add_rider( rider );
    }

    const int now = to_turns<int>( calendar::turn - calendar::turn_zero );
    map &here = get_map();
    const auto copy_direct_evidence = [this, now]( const rider_snapshot & snapshot ) {
        const zombie_rider_overmap_ai::rider_pursuit_state &state =
            snapshot.rider->zombie_rider_pursuit_state();
        if( !state.evidence_valid( now ) ) {
            return;
        }
        zombie_rider_overmap_ai::rider_band_observation observation;
        observation.target_identity = state.target_identity;
        observation.position = state.last_observed_position;
        observation.observed_turn = state.last_observed_turn;
        observation.expires_at_turn = state.last_observed_turn + 200;
        observation.source_actor_id = snapshot.actor_id;
        observation.provenance = "direct_rider_sight";
        observation.uncertainty = 0;
        global_state.zombie_rider_bands.observe( snapshot.actor_id, observation );
    };
    for( auto first = riders.begin(); first != riders.end(); ++first ) {
        for( auto second = std::next( first ); second != riders.end(); ++second ) {
            const bool same_z = first->position.z() == second->position.z();
            bool reciprocal = false;
            bool reachable = false;
            if( same_z ) {
                reciprocal = first->rider->sees( here, *second->rider ) &&
                             second->rider->sees( here, *first->rider );
                reachable = reciprocal && !here.route( *first->rider,
                                                       pathfinding_target::point( second->rider->pos_bub() ) ).empty();
            }
            if( !global_state.zombie_rider_bands.register_encounter( {
            first->actor_id, second->actor_id, now, reciprocal, reachable } ) ) {
                continue;
            }
            global_state.predator_activity.invalidate_activation();
            // The registry is the sole membership owner.  These are only
            // immediately refreshed projections for the two live payloads.
            global_state.zombie_rider_bands.reconcile_cache( first->actor_id,
                    first->rider->predator_state() );
            global_state.zombie_rider_bands.reconcile_cache( second->actor_id,
                    second->rider->predator_state() );
            copy_direct_evidence( *first );
            copy_direct_evidence( *second );
            if( global_state.zombie_rider_bands.share_observation( first->actor_id,
                    second->actor_id, now ) ) {
                const auto relayed = global_state.zombie_rider_bands.observation_for(
                                         second->actor_id, now );
                if( relayed ) {
                    second->rider->zombie_rider_pursuit_state().relay( *relayed );
                }
            }
            if( global_state.zombie_rider_bands.share_observation( second->actor_id,
                    first->actor_id, now ) ) {
                const auto relayed = global_state.zombie_rider_bands.observation_for(
                                         first->actor_id, now );
                if( relayed ) {
                    first->rider->zombie_rider_pursuit_state().relay( *relayed );
                }
            }
        }
    }
}

const region_settings &overmapbuffer::get_settings( const tripoint_abs_omt &p )
{
    return *get_overmap_region( project_to<coords::om>( p ) );
}

void overmapbuffer::add_note( const tripoint_abs_omt &p, const std::string &message )
{
    overmap_with_local_coords om_loc = get_om_global( p );
    om_loc.om->add_note( om_loc.local, message );
}

void overmapbuffer::delete_note( const tripoint_abs_omt &p )
{
    if( has_note( p ) ) {
        overmap_with_local_coords om_loc = get_om_global( p );
        om_loc.om->delete_note( om_loc.local );
    }
}

void overmapbuffer::mark_note_dangerous( const tripoint_abs_omt &p, int radius, bool is_dangerous )
{
    if( has_note( p ) ) {
        overmap_with_local_coords om_loc = get_om_global( p );
        om_loc.om->mark_note_dangerous( om_loc.local, radius, is_dangerous );
    }
}

void overmapbuffer::add_extra( const tripoint_abs_omt &p, const map_extra_id &id )
{
    overmap_with_local_coords om_loc = get_om_global( p );
    om_loc.om->add_extra( om_loc.local, id );
}

void overmapbuffer::add_extra_note( const tripoint_abs_omt &p, const bool force_add )
{
    overmap_with_local_coords om_loc = get_om_global( p );
    om_loc.om->add_extra_note( om_loc.local, force_add );
}

void overmapbuffer::delete_extra( const tripoint_abs_omt &p )
{
    if( has_extra( p ) ) {
        overmap_with_local_coords om_loc = get_om_global( p );
        om_loc.om->delete_extra( om_loc.local );
    }
}

overmap *overmapbuffer::find_loaded_overmap( const point_abs_om &p )
{
    const auto found = overmaps.find( p );
    return found == overmaps.end() ? nullptr : found->second.get();
}

bool overmapbuffer::confirm_predator_position( const monster &body,
        predator_activation::representation owner, const tripoint_abs_ms &position )
{
    if( !body.is_caol_predator() || body.is_dead() || body.predator_state().actor_id.empty() ) {
        return false;
    }
    const auto &life = body.predator_state();
    auto &world = global_state.predator_activity;
    const auto *prior = world.find( life.actor_id );
    if( prior && prior->confirmed && prior->owner == predator_activation::representation::group &&
        owner == predator_activation::representation::abstract && prior->epoch + 1 == life.handoff_epoch ) {
        // A complete native load can migrate a previously cold-indexed group.
        // The accepted container/payload epoch, not a speculative decode pose,
        // establishes this representation transition.
        return world.transfer( life.actor_id, prior->epoch, prior->owner, owner, position,
                               to_turn<int>( calendar::turn ) );
    }
    return world.confirm( life.actor_id, body.type->id.str(),
            life.handoff_epoch, owner, position, to_turn<int>( calendar::turn ) );
}

bool overmapbuffer::transfer_predator_owner( monster &destination,
        predator_activation::representation from, const tripoint_abs_ms &source_position,
        predator_activation::representation to, const tripoint_abs_ms &destination_position )
{
    if( !destination.is_caol_predator() ) {
        return true;
    }
    const auto &life = destination.predator_state();
    auto &world = global_state.predator_activity;
    if( life.handoff_epoch == 0 || !world.owns( life.actor_id, life.handoff_epoch - 1,
            from, source_position ) ) {
        return false;
    }
    return world.transfer( life.actor_id, life.handoff_epoch - 1, from, to,
                           destination_position, to_turn<int>( calendar::turn ) );
}

void overmapbuffer::adopt_legacy_predator_identity( monster &body, const std::string &entry )
{
    if( !body.is_caol_predator() ) {
        return;
    }
    body.ensure_predator_state();
    auto &life = body.predator_state();
    life.actor_id = global_state.predator_activity.legacy_identity( entry, life.actor_id );
}

void overmapbuffer::confirm_predator_owners( overmap &om )
{
    auto &world = global_state.predator_activity;
    const int now = to_turn<int>( calendar::turn );
    for( const auto &entry : om.horde_entities() ) {
        horde_entity &entity = *entry.second;
        if( entity.monster_data && entity.monster_data->is_caol_predator() ) {
            entity.monster_data->ensure_predator_state();
            confirm_predator_position( *entity.monster_data,
                                      predator_activation::representation::abstract, entry.first );
        } else if( !entity.monster_data &&
                   ( entity.get_type()->id.str() == "mon_zombie_rider" ||
                     entity.get_type()->id.str() == "mon_writhing_stalker" ) ) {
            // This is one existing type-only entity, not an anonymous
            // population recipe. Its compact identity needs no temporary
            // biological constructor, ammo roll, evolution or on_load.
            const std::string locator = "horde:" + entry.first.to_string() + ":" +
                                        entity.get_type()->id.str();
            std::string id = world.legacy_identity( locator, {} );
            if( id.empty() ) {
                id = world.legacy_identity( locator, random_string( 32 ) );
            }
            world.confirm( id, entity.get_type()->id.str(), 0,
                           predator_activation::representation::abstract, entry.first, now );
        }
    }
    for( auto &entry : om.zg ) {
        for( monster &body : entry.second.monsters ) {
            if( body.is_caol_predator() && !body.is_dead() ) {
                body.ensure_predator_state();
                confirm_predator_position( body, predator_activation::representation::group,
                                          project_to<coords::ms>( entry.second.abs_pos ) );
            }
        }
    }

}

void overmapbuffer::bootstrap_predator_positions()
{
    auto &world = global_state.predator_activity;
    if( world.bootstrapped || world.bootstrapping || !g ) {
        return;
    }
    world.bootstrapping = true;
    struct bootstrap_guard {
        predator_activation::world_state &world;
        ~bootstrap_guard() {
            world.bootstrapping = false;
        }
    } guard{ world };
    for( monster &body : g->all_monsters() ) {
        if( body.is_caol_predator() && !body.is_dead() ) {
            body.ensure_predator_state();
            confirm_predator_position( body, predator_activation::representation::local, body.pos_abs() );
        }
    }
    for( auto &entry : overmaps ) {
        confirm_predator_owners( *entry.second );
    }
    if( world_generator && world_generator->active_world ) {
        const bool compressed = world_generator->active_world->has_compression_enabled();
        const cata_path root = compressed ? PATH_INFO::current_dimension_save_path() /
                               zzip_overmap_directory : PATH_INFO::current_dimension_save_path();
        for( const auto &path : get_files_from_path( "o.", root, false, false ) ) {
            const std::string name = from_u8string( path.get_unrelative_path().filename().u8string() );
            int x = 0;
            int y = 0;
            char prefix = 0;
            char dot_x = 0;
            char dot_y = 0;
            std::string suffix;
            std::istringstream filename( name );
            if( !( filename >> prefix >> dot_x >> x >> dot_y >> y ) || prefix != 'o' ||
                dot_x != '.' || dot_y != '.' ) {
                continue;
            }
            std::getline( filename, suffix );
            if( suffix != ( compressed ? zzip_suffix : "" ) ) {
                continue;
            }
            const point_abs_om location( x, y );
            if( find_loaded_overmap( location ) ) {
                continue;
            }
            // This scratch owner intentionally has no terrain/view data and
            // is never inserted into the resident overmap map.
            auto candidate = std::make_unique<overmap>( location );
            bool loaded = false;
            const auto decode = [&candidate]( std::istream & input ) {
                candidate->unserialize( input, overmap::monster_owner_decode_mode::existing_actors_only );
            };
            if( compressed ) {
                auto archive = zzip::load( path.get_unrelative_path(),
                                           ( PATH_INFO::world_base_save_path() / "overmaps.dict" ).get_unrelative_path() );
                loaded = archive && read_from_zzip_optional( *archive,
                         std::filesystem::u8path( terrain_filename( location ) ),
                [&decode]( std::string_view bytes ) {
                    std::istringstream input{ std::string( bytes ) };
                    decode( input );
                } );
            } else {
                loaded = read_from_file_optional( path, decode );
            }
            if( loaded ) {
                confirm_predator_owners( *candidate );
            }
        }
    }
    world.bootstrapped = true;
}

bool overmapbuffer::predator_activity_at( horde_entity &entity,
        const tripoint_abs_ms &position, int *active_turns )
{
    if( active_turns ) {
        *active_turns = 0;
    }
    const std::string &type = entity.get_type()->id.str();
    if( type != "mon_zombie_rider" && type != "mon_writhing_stalker" ) {
        return true;
    }
    bootstrap_predator_positions();
    auto &world = global_state.predator_activity;
    const int now = to_turn<int>( calendar::turn );
    std::string id;
    std::uint64_t epoch = 0;
    if( entity.monster_data ) {
        entity.monster_data->ensure_predator_state();
        const auto &life = entity.monster_data->predator_state();
        id = life.actor_id;
        epoch = life.handoff_epoch;
        if( !confirm_predator_position( *entity.monster_data,
                predator_activation::representation::abstract, position ) ) {
            return false;
        }
    } else {
        const std::string locator = "horde:" + position.to_string() + ":" + type;
        id = world.legacy_identity( locator, {} );
        if( id.empty() ) {
            id = world.legacy_identity( locator, random_string( 32 ) );
        }
        if( !world.confirm( id, type, 0, predator_activation::representation::abstract, position, now ) ) {
            return false;
        }
    }
    if( !world.owns( id, epoch, predator_activation::representation::abstract, position ) ) {
        return false;
    }
    world.refresh( get_player_character().pos_abs_omt().xy(), now, global_state.zombie_rider_bands );
    const auto &clock = world.find( id )->activity;
    if( active_turns ) {
        *active_turns = clock.active_delta;
    }
    return clock.active;
}

std::int64_t overmapbuffer::predator_active_time( const monster &body ) const
{
    if( !body.is_caol_predator() ) {
        return 0;
    }
    const auto *actor = global_state.predator_activity.find( body.predator_state().actor_id );
    return actor && actor->confirmed ? actor->activity.active_at( to_turn<int>( calendar::turn ) ) : 0;
}

std::int64_t overmapbuffer::predator_pending_pause( const monster &body ) const
{
    if( !body.is_caol_predator() ) {
        return 0;
    }
    const auto &life = body.predator_state();
    const auto *actor = global_state.predator_activity.find( life.actor_id );
    return actor && actor->confirmed && life.activity_bound &&
           life.activity_adopted_world == actor->activity.adopted_world ?
           std::max<std::int64_t>( 0, actor->activity.suspension_at( to_turn<int>( calendar::turn ) ) -
                                  life.activity_suspension ) : 0;
}

bool overmapbuffer::predator_light_work_alive( const monster &body ) const
{
    return body.is_caol_predator() && !body.predator_state().light_work_sample.empty() &&
           body.predator_state().light_work_until_active > predator_active_time( body );
}

void overmapbuffer::retain_predator_light_work( monster &body, const std::string &sample,
        int observed_world, int duration_turns )
{
    const int now = to_turn<int>( calendar::turn );
    if( !body.is_caol_predator() || sample.empty() || observed_world < 0 || observed_world > now ||
        duration_turns <= 0 ) {
        return;
    }
    auto &life = body.predator_state();
    const auto *actor = global_state.predator_activity.find( life.actor_id );
    const auto active = predator_active_time( body );
    const bool bound = actor && life.activity_bound &&
                       life.activity_adopted_world == actor->activity.adopted_world;
    std::int64_t reference_world = now;
    if( actor && actor->confirmed && !bound && actor->activity.adopted_world >= 0 ) {
        // A carried legacy directive predates its first body binding. Only
        // tracked active elapsed since cold adoption spends that allowance;
        // the known frozen interval cannot erase it. Already expired at
        // adoption still yields no work and never becomes fresh evidence.
        reference_world = std::min<std::int64_t>( now, actor->activity.adopted_world + active );
    }
    const auto remaining = static_cast<std::int64_t>( observed_world ) + duration_turns - reference_world;
    if( remaining > 0 && life.light_work_sample != sample ) {
        life.light_work_sample = sample;
        // First binding below rebases this old payload anchor exactly once.
        life.light_work_until_active = ( bound ? active : life.activity_active_turns ) + remaining;
    }
}

// Both eligibility and accepted capture settle the same payload pause boundary.
// This does not consume the intent owner's earned active-work stamp.
static void settle_predator_body_pause( monster &body,
                                       const predator_activation::activity_interval &clock, int now )
{
    auto &life = body.predator_state();
    const bool binding_matches = life.activity_bound &&
                                 life.activity_adopted_world == clock.adopted_world;
    const auto suspension = clock.suspension_at( now );
    const auto active = clock.active_at( now );
    if( !binding_matches ) {
        // Native body anchors ignore untracked legacy absence. Already-current
        // actor work must not inherit that earlier physiological interval.
        body.adopt_offscreen_time( calendar::turn_zero +
                                   time_duration::from_turns( clock.adopted_world ) );
    }
    const auto tracked_pause = binding_matches ?
                               std::max<std::int64_t>( 0, suspension - life.activity_suspension ) : suspension;
    body.suspend_offscreen_time( time_duration::from_turns( tracked_pause ) );
    const int work_pause = static_cast<int>( std::min<std::int64_t>(
                               std::numeric_limits<int>::max(), tracked_pause ) );
    if( !binding_matches && !life.light_work_sample.empty() ) {
        life.light_work_until_active = active + std::max<std::int64_t>( 0,
                                       life.light_work_until_active - life.activity_active_turns );
    }
    if( body.type->id.str() == "mon_writhing_stalker" ) {
        auto &state = body.writhing_stalker_state();
        state.suspend_work( work_pause );
        if( !binding_matches ) {
            // Native intent owners consume tracked active time, after taking
            // their carrier snapshots. Binding only adopts the new interval;
            // the legacy light anchor above is rebased before resetting it.
            life.activity_active_turns = 0;
        }
    } else {
        zombie_rider_overmap_ai::suspend_camp_pressure_work( body, work_pause );
        body.zombie_rider_pursuit_state().suspend_work( work_pause );
        life.activity_active_turns = active;
    }
    life.activity_bound = true;
    life.activity_adopted_world = clock.adopted_world;
    life.activity_suspension = suspension;
}

bool overmapbuffer::predator_activity_for( monster &body,
        predator_activation::representation owner, const tripoint_abs_ms &position,
        int *active_turns )
{
    if( active_turns ) {
        *active_turns = 0;
    }
    if( !body.is_caol_predator() || body.is_dead() ) {
        return false;
    }
    body.ensure_predator_state();
    const int now = to_turn<int>( calendar::turn );
    if( body.predator_state().last_energy_world > now ) {
        return false;
    }
    if( owner == predator_activation::representation::local &&
        get_creature_tracker().find( position ).get() == &body ) {
        confirm_predator_position( body, owner, position );
    }
    bootstrap_predator_positions();
    auto &world = global_state.predator_activity;
    auto &life = body.predator_state();
    if( !world.owns( life.actor_id, life.handoff_epoch, owner, position ) ) {
        return false;
    }
    world.refresh( get_player_character().pos_abs_omt().xy(), now, global_state.zombie_rider_bands );
    auto &clock = world.find( life.actor_id )->activity;
    const bool binding_matches = life.activity_bound &&
                                 life.activity_adopted_world == clock.adopted_world;
    if( !clock.active && binding_matches ) {
        return false; // A bound frozen payload stays byte-for-byte unchanged.
    }
    settle_predator_body_pause( body, clock, now );
    if( active_turns ) {
        *active_turns = clock.active_delta;
    }
    return clock.active;
}

bool overmapbuffer::prepare_predator_capture( monster &body )
{
    if( !body.is_caol_predator() || body.is_dead() ||
        get_creature_tracker().find( body.pos_abs() ).get() != &body ) {
        return false;
    }
    const int now = to_turn<int>( calendar::turn );
    const auto &life = body.predator_state();
    const auto *prior = global_state.predator_activity.find( life.actor_id );
    if( life.activity_adopted_world > now || life.last_advanced_turn > now ||
        life.last_native_process_world > now || life.last_energy_world > now ||
        life.handoff_epoch > std::numeric_limits<std::uint64_t>::max() - 2 ||
        ( prior && prior->activity.last_world > now ) ) {
        return false;
    }
    bootstrap_predator_positions();
    if( !confirm_predator_position( body, predator_activation::representation::local, body.pos_abs() ) ) {
        return false;
    }
    auto &world = global_state.predator_activity;
    auto *actor = world.find( body.predator_state().actor_id );
    if( !actor || actor->activity.last_world > now ||
        body.predator_state().handoff_epoch > std::numeric_limits<std::uint64_t>::max() - 2 ) {
        return false;
    }
    world.refresh( get_player_character().pos_abs_omt().xy(), now, global_state.zombie_rider_bands );
    // Even a frozen body must encode its already suspended interval in the
    // item snapshot, before the same clock enters the contained interval.
    settle_predator_body_pause( body, actor->activity, now );
    return true;
}

bool overmapbuffer::can_release_captured_predator( const monster &body, std::int64_t item_uid )
{
    if( !body.is_caol_predator() || body.is_dead() || item_uid <= 0 ) {
        return false;
    }
    const auto &life = body.predator_state();
    const int now = to_turn<int>( calendar::turn );
    if( life.actor_id.empty() || life.handoff_epoch > std::numeric_limits<std::uint64_t>::max() - 2 ||
        life.activity_adopted_world > now || life.last_advanced_turn > now ||
        life.last_native_process_world > now || life.last_energy_world > now ) {
        return false;
    }
    // New local bodies can precede their first activation query, even after
    // cold authentication. Exclude an actual native body, not just a record.
    for( const monster &other : g->all_monsters() ) {
        if( other.is_caol_predator() && !other.is_dead() &&
            other.predator_state().actor_id == life.actor_id ) {
            return false;
        }
    }
    // The one native cold authentication must exclude genuine competing
    // owners before an old item without a ledger record can adopt at now.
    bootstrap_predator_positions();
    const auto &world = global_state.predator_activity;
    const auto *actor = world.find( life.actor_id );
    if( !actor ) {
        return world.bootstrapped;
    }
    return actor->confirmed && actor->owner == predator_activation::representation::captured &&
           actor->type == body.type->id.str() && actor->epoch == life.handoff_epoch + 1 &&
           actor->capture_item_uid == item_uid && !actor->position &&
           actor->activity.last_world <= now && actor->activity.adopted_world <= now;
}

void overmapbuffer::release_captured_predator( monster &body, std::int64_t item_uid,
        std::uint64_t snapshot_epoch )
{
    auto &world = global_state.predator_activity;
    auto &life = body.predator_state();
    const int now = to_turn<int>( calendar::turn );
    if( !world.find( life.actor_id ) ) {
        // Prevalidated legacy item: current zero-credit adoption, never a
        // rebind of a confirmed but missing LOCAL body.
        const bool confirmed = world.confirm( life.actor_id, body.type->id.str(), snapshot_epoch,
                               predator_activation::representation::local, body.pos_abs(), now );
        cata_assert( confirmed );
        const bool captured = world.capture( life.actor_id, snapshot_epoch, body.pos_abs(), item_uid, now );
        cata_assert( captured );
    }
    const bool accepted = world.release_capture( life.actor_id, snapshot_epoch + 1,
                          item_uid, body.pos_abs(), now );
    cata_assert( accepted ); // synchronous acceptance follows a complete preflight
    life.handoff_epoch = snapshot_epoch + 2;
    predator_activity_for( body, predator_activation::representation::local, body.pos_abs() );
}

void overmapbuffer::bootstrap_migo_positions()
{
    auto &population = global_state.migo_populations;
    if( population.positions_bootstrapped ) {
        return;
    }
    population.positions_bootstrapped = true;
    std::set<point_abs_om> hints;
    const auto needed = [&]( const migo_population::site_record & home,
    const migo_population::member_record & member ) {
        const auto *site = global_state.migo_towers.find( home.id );
        return member.owner == migo_population::representation::abstract && member.hp > 0 &&
               ( member.assignment != migo_population::duty::available ||
                 ( site && site->operation && !site->operation->resolved &&
                   site->operation->contains( member.token.member_id ) ) );
    };
    for( auto &site : population.sites ) {
        for( auto &member : site.members ) {
            if( needed( site, member ) ) {
                if( member.current_position ) {
                    hints.insert( project_to<coords::om>( *member.current_position ).xy() );
                }
                // A coherent saved projection locates its owner, but cold
                // native authentication also makes that owner resident. It
                // must not strand a valid saved party behind a resident-only
                // steady lookup. This happens once per world load.
                member.current_position.reset();
            }
        }
    }
    population.invalidate_positions();
    const auto missing = [&]() {
        bool result = false;
        for( const auto &site : population.sites ) {
            for( const auto &member : site.members ) {
                if( needed( site, member ) && !member.current_position ) {
                    hints.insert( project_to<coords::om>( member.home ).xy() );
                    result = true;
                }
            }
        }
        return result;
    };
    if( !missing() ) {
        return;
    }
    for( const auto &site : global_state.migo_towers.sites ) {
        if( site.operation && !site.operation->resolved ) {
            for( const auto &member : site.operation->members ) {
                if( member.last_position ) {
                    hints.insert( project_to<coords::om>( *member.last_position ).xy() );
                }
            }
        }
    }
    const auto authenticate = [&]( overmap & om ) {
        bool matched = false;
        for( const auto &entry : om.horde_entities() ) {
            if( entry.second->monster_data ) {
                const monster &body = *entry.second->monster_data;
                const auto &token = body.population_identity();
                const auto *home = population.find( token.site_id );
                const auto *member = home ? home->find( token.member_id ) : nullptr;
                if( !member || !needed( *home, *member ) ) {
                    continue;
                }
                // The horde container key, not a serialized body pose or hint,
                // is the actual abstract owner position. Unrelated residents
                // cannot retain a whole cold archive just by being present.
                matched |= migo_population::commit_position( body,
                    migo_population::representation::abstract, entry.first );
            }
        }
        return matched;
    };
    // Already resident bodies need no archive read.
    for( auto &entry : overmaps ) {
        authenticate( *entry.second );
    }
    if( !missing() ) {
        return;
    }
    const bool compressed = world_generator->active_world->has_compression_enabled();
    const cata_path root = compressed ? PATH_INFO::current_dimension_save_path() /
                           zzip_overmap_directory : PATH_INFO::current_dimension_save_path();
    const auto load = [&]( const point_abs_om & p ) {
        if( find_loaded_overmap( p ) ) {
            return;
        }
        const std::string name = terrain_filename( p );
        const cata_path path = root / std::filesystem::u8path( name ) +
                               ( compressed ? zzip_suffix : "" );
        if( !file_exist( path ) ) {
            return;
        }
        auto candidate = std::make_unique<overmap>( p );
        bool loaded = false;
        if( compressed ) {
            auto archive = zzip::load( path.get_unrelative_path(),
                                       ( PATH_INFO::world_base_save_path() / "overmaps.dict" ).get_unrelative_path() );
            loaded = archive && read_from_zzip_optional( *archive, std::filesystem::u8path( name ),
            [&]( std::string_view bytes ) {
                std::istringstream input{ std::string( bytes ) };
                candidate->unserialize( input );
            } );
        } else {
            loaded = read_from_file_optional( path, [&]( std::istream & input ) {
                candidate->unserialize( path, input );
            } );
        }
        if( loaded ) {
            // Preserve ordinary per-player view loading on this native owner.
            const cata_path view = player_filename( p );
            read_from_file_optional( view, [&]( std::istream & input ) {
                candidate->unserialize_view( view, input );
            } );
            if( authenticate( *candidate ) ) {
                const auto inserted = overmaps.emplace( p, std::move( candidate ) );
                confirm_predator_owners( *inserted.first->second );
            }
        }
    };
    for( const auto &p : hints ) {
        load( p );
    }
    if( !missing() ) {
        return;
    }
    // A stale locator is never authority. At most one finite existing-file
    // rebuild per loaded legacy world can find a committed migrated carrier.
    // This is not used by steady activation queries, and reads no submaps.
    for( const auto &path : get_files_from_path( "o.", root, false, false ) ) {
        const std::string name = from_u8string( path.get_unrelative_path().filename().u8string() );
        int x = 0;
        int y = 0;
        char prefix = 0;
        char dot_x = 0;
        char dot_y = 0;
        std::string suffix;
        std::istringstream filename( name );
        if( !( filename >> prefix >> dot_x >> x >> dot_y >> y ) || prefix != 'o' ||
            dot_x != '.' || dot_y != '.' ) {
            continue;
        }
        std::getline( filename, suffix );
        if( suffix != ( compressed ? zzip_suffix : "" ) ) {
            continue;
        }
        load( point_abs_om( x, y ) );
        if( !missing() ) {
            break;
        }
    }
}

overmap *overmapbuffer::get_existing( const point_abs_om &p )
{
    if( last_requested_overmap && last_requested_overmap->pos() == p ) {
        return last_requested_overmap;
    }
    const auto it = overmaps.find( p );
    if( it != overmaps.end() ) {
        return last_requested_overmap = it->second.get();
    }
    if( known_non_existing.count( p ) > 0 ) {
        // This overmap does not exist on disk (this has already been
        // checked in a previous call of this function).
        return nullptr;
    }

    cata_path path;

    const std::string terfilename = overmapbuffer::terrain_filename( p );
    const std::filesystem::path terfilename_path = std::filesystem::u8path( terfilename );

    if( world_generator->active_world->has_compression_enabled() ) {
        assure_dir_exist( PATH_INFO::current_dimension_save_path() / zzip_overmap_directory );
        path = PATH_INFO::current_dimension_save_path() / zzip_overmap_directory / terfilename_path
               +
               zzip_suffix;
    } else {
        assure_dir_exist( PATH_INFO::current_dimension_save_path() );
        path = PATH_INFO::current_dimension_save_path() / terfilename_path;
    }

    if( file_exist( path ) ) {
        // File exists, load it normally (the get function
        // indirectly call overmap::open to do so).
        return &get( p );
    }
    // File does not exist (or not readable which is essentially
    // the same for our usage). A second call of this function with
    // the same coordinates will not check the file system, and
    // return early.
    // If the overmap had been created in the mean time, the previous
    // loop would have found and returned it.
    known_non_existing.insert( p );
    return nullptr;
}

bool overmapbuffer::has( const point_abs_om &p )
{
    return get_existing( p ) != nullptr;
}

overmap_with_local_coords
overmapbuffer::get_om_global( const point_abs_omt &p )
{
    return get_om_global( tripoint_abs_omt( p, 0 ) );
}

overmap_with_local_coords
overmapbuffer::get_om_global( const tripoint_abs_omt &p )
{
    point_abs_om om_pos;
    point_om_omt local;
    std::tie( om_pos, local ) = project_remain<coords::om>( p.xy() );
    overmap *om = &get( om_pos );
    return { om, tripoint_om_omt( local, p.z() ) };
}

overmap_with_local_coords
overmapbuffer::get_existing_om_global( const point_abs_omt &p )
{
    return get_existing_om_global( tripoint_abs_omt( p, 0 ) );
}

overmap_with_local_coords
overmapbuffer::get_existing_om_global( const tripoint_abs_omt &p )
{
    point_abs_om om_pos;
    point_om_omt local;
    std::tie( om_pos, local ) = project_remain<coords::om>( p.xy() );
    overmap *om = get_existing( om_pos );
    if( om == nullptr ) {
        return overmap_with_local_coords{ nullptr, tripoint_om_omt() };
    }

    return overmap_with_local_coords{ om, tripoint_om_omt( local, p.z() ) };
}

bool overmapbuffer::is_omt_generated( const tripoint_abs_omt &loc )
{
    if( overmap_with_local_coords om_loc = get_existing_om_global( loc ) ) {
        return om_loc.om->is_omt_generated( om_loc.local );
    }

    // If the overmap doesn't exist, then for sure the local mapgen
    // hasn't happened.
    return false;
}

bool overmapbuffer::has_note( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->has_note( om_loc.local );
    }
    return false;
}

bool overmapbuffer::is_marked_dangerous( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->is_marked_dangerous( om_loc.local );
    }
    return false;
}

const std::string &overmapbuffer::note( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->note( om_loc.local );
    }
    static const std::string empty_string;
    return empty_string;
}

int overmapbuffer::note_danger_radius( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->note_danger_radius( om_loc.local );
    }
    return -1;
}

bool overmapbuffer::has_extra( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->has_extra( om_loc.local );
    }
    return false;
}

const map_extra_id &overmapbuffer::extra( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->extra( om_loc.local );
    }
    static const map_extra_id id;
    return id;
}

bool overmapbuffer::is_explored( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->is_explored( om_loc.local );
    }
    return false;
}

void overmapbuffer::toggle_explored( const tripoint_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    om_loc.om->explored( om_loc.local ) = !om_loc.om->explored( om_loc.local );
}

bool overmapbuffer::distance_limit( const int distance, const tripoint_abs_omt &origin_pos,
                                    const tripoint_abs_omt &picked_pos )
{
    return rl_dist( origin_pos, picked_pos ) <= distance;
}

bool overmapbuffer::distance_limit_line( const int distance, const tripoint_abs_omt &origin_pos,
        const tripoint_abs_omt &picked_pos )
{
    return rl_dist( origin_pos, picked_pos ) == distance;
}

bool overmapbuffer::has_horde( const tripoint_abs_omt &p )
{
    for( mongroup * const &m : overmap_buffer.monsters_at( p ) ) {
        if( m->horde ) {
            return true;
        }
    }

    return false;
}

int overmapbuffer::get_horde_size( const tripoint_abs_omt &p, int filter )
{
    int horde_size = 0;
    std::vector<std::unordered_multimap<tripoint_abs_ms, horde_entity>*> hordes = overmap_buffer.hordes_at(
                p, filter );
    for( std::unordered_multimap<tripoint_abs_ms, horde_entity> *horde_group : hordes ) {
        horde_size += horde_group->size();
    }

    return horde_size;
}

bool overmapbuffer::has_camp( const tripoint_abs_omt &p )
{
    if( p.z() ) {
        return false;
    }

    const auto camp = find_camp( p.xy() );
    return !!camp;
}

bool overmapbuffer::has_vehicle( const tripoint_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_existing_om_global( p );
    if( !om_loc ) {
        return false;
    }

    for( const auto &v : om_loc.om->vehicles ) {
        if( v.second.p.xy() == om_loc.local.xy() ) {
            return true;
        }
    }

    return false;
}

std::vector<om_vehicle> overmapbuffer::get_vehicle( const tripoint_abs_omt &p )
{
    std::vector<om_vehicle> result;
    const overmap_with_local_coords om_loc = get_existing_om_global( p );
    if( !om_loc ) {
        return result;
    }
    for( const auto &ov : om_loc.om->vehicles ) {
        if( ov.second.p.xy() == om_loc.local.xy() ) {
            result.push_back( ov.second );
        }
    }
    return result;
}

std::string overmapbuffer::get_vehicle_ter_sym( const tripoint_abs_omt &omt )
{
    std::string ter_sym;
    std::vector<om_vehicle> vehicles = overmap_buffer.get_vehicle( omt );
    int distance = std::max( OVERMAP_DEPTH, OVERMAP_HEIGHT ) + 1;
    for( om_vehicle vehicle : vehicles ) {
        int temp_distance = std::abs( vehicle.p.z() - omt.z() );
        if( temp_distance < distance ) {
            distance = temp_distance;
            if( vehicle.p.z() == omt.z() ) {
                return "c"; // Break to always show vehicles on current level first
            } else if( vehicle.p.z() > omt.z() ) {
                ter_sym = "^";
            } else {
                ter_sym = "v";
            }
        }
    }

    return ter_sym;
}

std::string overmapbuffer::get_vehicle_tile_id( const tripoint_abs_omt &omt )
{
    std::string tile_id;
    std::vector<om_vehicle> vehicles = overmap_buffer.get_vehicle( omt );
    int distance = std::max( OVERMAP_DEPTH, OVERMAP_HEIGHT ) + 1;
    for( om_vehicle vehicle : vehicles ) {
        int temp_distance = std::abs( vehicle.p.z() - omt.z() );
        if( temp_distance < distance ) {
            distance = temp_distance;
            if( vehicle.p.z() == omt.z() ) {
                return "overmap_remembered_vehicle"; // Break to always show vehicles on current level first
            } else if( vehicle.p.z() > omt.z() ) {
                tile_id = "overmap_remembered_vehicle_above";
            } else {
                tile_id = "overmap_remembered_vehicle_below";
            }
        }
    }

    return tile_id;
}

bool overmapbuffer::passable( const tripoint_abs_ms &p )
{
    point_abs_om loc;
    tripoint_om_ms offset;
    std::tie( loc, offset ) = project_remain<coords::om>( p );
    overmap *om = get_existing( loc );
    if( om == nullptr ) {
        return false;
    }
    return om->passable( offset );
}

std::shared_ptr<map_data_summary> overmapbuffer::get_omt_summary( const tripoint_abs_omt &p )
{
    point_abs_om loc;
    tripoint_om_omt offset;
    std::tie( loc, offset ) = project_remain<coords::om>( p );
    overmap *om = get_existing( loc );
    if( om == nullptr ) {
        return {};
    }
    return om->get_omt_summary( offset );
}

void overmapbuffer::set_passable( const tripoint_abs_ms &p, bool new_passable )
{
    point_abs_om loc;
    tripoint_om_ms offset;
    std::tie( loc, offset ) = project_remain<coords::om>( p );
    overmap *om = get_existing( loc );
    if( om == nullptr ) {
        return;
    }
    om->set_passable( offset, new_passable );
}

void overmapbuffer::set_passable( const tripoint_abs_omt &p,
                                  const std::bitset<24 * 24> &new_passable )
{
    const tripoint_abs_om loc = project_to<coords::om>( p );
    overmap *om = get_existing( loc.xy() );
    if( om == nullptr ) {
        return;
    }
    om->set_passable( p, new_passable );
}

void overmapbuffer::signal_hordes( const tripoint_abs_sm &center, const int sig_power )
{
    for( overmap *&om : get_overmaps_near( center, sig_power ) ) {
        om->signal_hordes( project_to<coords::ms>( center ), sig_power );
    }
}

int overmapbuffer::attract_hordes_to_light( const tripoint_abs_ms &source, const int intensity,
        const int observer_radius_sm, const int brightness_range_omt, const bool source_exposed,
        const std::string &sample_id, const time_point &observed, int *candidate_count,
        const int brightness_range_ms, const bool stagger )
{
    int attracted = 0;
    int candidates = 0;
    const tripoint_abs_omt source_omt = project_to<coords::omt>( source );
    const auto visible = [this, &source, &source_omt, brightness_range_omt, brightness_range_ms, source_exposed](
    const tripoint_abs_ms & observer ) {
        if( brightness_range_ms >= 0 &&
            rl_dist( source.xy(), observer.xy() ) > brightness_range_ms ) {
            return false;
        }
        const tripoint_abs_omt observer_omt = project_to<coords::omt>( observer );
        physical_light::route route;
        route.distance_omt = rl_dist( source_omt, observer_omt );
        route.vertical_offset = observer_omt.z() - source_omt.z();
        route.source_exposed = source_exposed;
        route.vertical_sightline = route.vertical_offset == 0 || source_exposed;
        route.brightness_range_omt = brightness_range_omt;
        route.brightness_range_ms = brightness_range_ms;
        route.distance_ms = rl_dist( source.xy(), observer.xy() );
        for( const tripoint_abs_omt &omt : line_to( source_omt, observer_omt ) ) {
            const oter_id &terrain = ter_existing( omt );
            if( !terrain.is_valid() ) {
                return false;
            }
            route.terrain_see_costs.push_back( static_cast<int>( terrain->get_see_cost() ) );
        }
        return physical_light::detect( route ).visible;
    };
    // The envelope is centred on the source, not on the avatar or a
    // destination scan.  It remains in memory-only spatial buckets.
    for( overmap *om : get_loaded_overmaps_near( project_to<coords::sm>( source ).xy(),
            observer_radius_sm ) ) {
        int om_candidates = 0;
        attracted += om->attract_hordes_to_light( source, intensity, observer_radius_sm, sample_id,
                     observed, visible, &om_candidates, stagger );
        candidates += om_candidates;
    }
    if( candidate_count != nullptr ) {
        *candidate_count = candidates;
    }
    return attracted;
}

void overmapbuffer:: alert_entity( const tripoint_abs_ms &location,
                                   const tripoint_abs_ms &destination, int intensity )
{
    point_abs_om loc;
    tripoint_om_ms offset;
    std::tie( loc, offset ) = project_remain<coords::om>( location );
    overmap *om = get_existing( loc );
    if( om == nullptr ) {
        return;
    }
    om->alert_entity( offset, destination, intensity );
}

void overmapbuffer::signal_nemesis( const tripoint_abs_sm &p )
{

    for( std::pair<const point_abs_om, std::unique_ptr<overmap>> &omp : overmaps ) {
        omp.second->signal_nemesis( p );
    }

}

void overmapbuffer::add_nemesis( const tripoint_abs_omt &p )
{
    //takes location from kill_nemesis mission and adds a nemesis monstergroup into the overmap

    const tripoint_abs_om loc = project_to<coords::om>( p );
    overmap *om = get_existing( loc.xy() );
    om->place_nemesis( p );

}

void overmapbuffer::clear_mongroups()
{
    for( std::pair<const point_abs_om, std::unique_ptr<overmap>> &omp : overmaps ) {
        omp.second->clear_mon_groups();
        omp.second->hordes.clear();
    }
}

void overmapbuffer::process_mongroups()
{
    // arbitrary radius to include nearby overmaps (aside from the current one)
    const int radius = MAPSIZE * 2;
    const tripoint_abs_sm center = get_player_character().pos_abs_sm();
    for( overmap *&om : get_overmaps_near( center, radius ) ) {
        om->process_mongroups();
    }
}

void overmapbuffer::move_hordes()
{
    cata_timer horde_timer( "move hordes" );
    // arbitrary radius to include nearby overmaps (aside from the current one)
    const int radius = MAPSIZE * 2;
    const tripoint_abs_sm center = get_player_character().pos_abs_sm();
    std::set<overmap *> processed;
    for( overmap *&om : get_overmaps_near( center, radius ) ) {
        processed.insert( om );
        cata_timer horde_timer_om( string_format( "move hordes at %d/%d", om->global_base_point().x(),
                                   om->global_base_point().y() ) );
        om->move_hordes();
    }
    // A Mi-go-only pass does not service predators or ordinary hordes. Keep
    // its once-only accounting separate from the complete nearby passes.
    std::set<overmap *> migo_processed = processed;
    // Follow only already leased operation/recall bodies beyond the ordinary
    // player-near pass. This neither discovers sites nor admits unrelated
    // far hordes, and supplies no catch-up or 40-OMT activation policy.
    // Snapshot the already bounded range query: native commits can refresh
    // activation while this batch runs. No steady all-history range scan.
    const auto active_sites = global_state.migo_populations.active_sites;
    for( const auto &id : active_sites ) {
        // Native movement may generate another Mi-go home and grow the
        // population vector. Carry only bounded IDs/generation across that
        // call, never a site, member, lease or vector iterator.
        std::vector<std::string> operation_members;
        std::uint64_t operation_generation = 0;
        if( const auto *site = global_state.migo_towers.find( id );
            site && site->operation && !site->operation->resolved && site->operation->activity.active ) {
            operation_generation = site->operation->generation;
            for( const auto &member : site->operation->members ) {
                operation_members.push_back( member.member_id );
            }
        }
        for( const auto &member_id : operation_members ) {
            const auto *site = global_state.migo_towers.find( id );
            const auto *population = global_state.migo_populations.find( id );
            if( !site || !population || !site->operation || site->operation->resolved ||
                !site->operation->activity.active || site->operation->generation != operation_generation ) {
                continue;
            }
            const auto &members = site->operation->members;
            const auto member = std::find_if( members.begin(), members.end(), [&]( const auto &current ) {
                return current.member_id == member_id;
            } );
            const auto *lease = population->find( member_id );
            if( member == members.end() || member->settled || member->returned ||
                !lease || !lease->current_position ||
                lease->assignment == migo_population::duty::available ||
                lease->owner != migo_population::representation::abstract ) {
                continue;
            }
            overmap *owner = find_loaded_overmap( project_to<coords::om>( *lease->current_position ).xy() );
            if( owner && migo_processed.insert( owner ).second ) {
                owner->move_hordes( true );
            }
        }
        // Reacquire even for the operation-to-recall sibling transition, then
        // apply the same rule between each recalled member's native owner.
        std::vector<std::string> rally_members;
        std::uint64_t rally_generation = 0;
        if( const auto *site = global_state.migo_towers.find( id ); site && site->response_home_rally ) {
            rally_generation = site->response_home_rally->generation;
            for( const auto &member : site->response_home_rally->members ) {
                rally_members.push_back( member.member_id );
            }
        }
        for( const auto &member_id : rally_members ) {
            const auto *site = global_state.migo_towers.find( id );
            const auto *population = global_state.migo_populations.find( id );
            if( !site || !population || !site->response_home_rally ||
                site->response_home_rally->generation != rally_generation ) {
                continue;
            }
            const auto *member = site->response_home_rally->find( member_id );
            const auto *lease = population->find( member_id );
            if( !member || !member->working() || !member->active ||
                member->last_world != to_turn<int>( calendar::turn ) ||
                !lease || !lease->current_position || lease->hp <= 0 ||
                lease->owner != migo_population::representation::abstract ||
                lease->assignment != migo_population::duty::returning ) {
                continue;
            }
            // A current independent recall may be beyond the ordinary
            // nearby envelope without belonging to an assault operation.
            // Admit only its resident, authenticated native container.
            overmap *owner = find_loaded_overmap( project_to<coords::om>( *lease->current_position ).xy() );
            const monster *body = nullptr;
            if( owner ) {
                for( const horde_entity *entry : owner->entities_at( project_remain<coords::om>(
                         *lease->current_position ).remainder_tripoint ) ) {
                    if( entry->monster_data &&
                        entry->monster_data->population_identity().member_id == member_id ) {
                        body = entry->monster_data.get();
                        break;
                    }
                }
            }
            const auto *intent = body ? body->migo_intent() : nullptr;
            if( body && intent && body->pos_abs() == *lease->current_position &&
                body->population_identity().member_id == member_id &&
                intent->generation == rally_generation &&
                ( !site->operation || site->operation->resolved ||
                  site->operation->generation != rally_generation ) &&
                migo_tower::owns_intent( *body, migo_population::representation::abstract ) &&
                migo_processed.insert( owner ).second ) {
                owner->move_hordes( true );
            }
        }
    }
    bootstrap_predator_positions();
    auto &predators = global_state.predator_activity;
    predators.refresh( get_player_character().pos_abs_omt().xy(), to_turn<int>( calendar::turn ),
                       global_state.zombie_rider_bands );
    const auto active_predators = predators.active_actors();
    for( const auto &id : active_predators ) {
        const auto *actor = predators.find( id );
        if( !actor || !actor->confirmed || actor->owner != predator_activation::representation::abstract ||
            !actor->position ) {
            continue;
        }
        // Eligibility was decided from authenticated metadata. Only now may
        // the ordinary native owner be loaded for actual work; never generate.
        overmap *owner = get_existing( project_to<coords::om>( *actor->position ).xy() );
        if( owner && processed.insert( owner ).second ) {
            owner->move_hordes( false, true );
        }
    }

}

void overmapbuffer::move_nemesis()
{
    bootstrap_predator_positions();
    auto &predators = global_state.predator_activity;
    predators.refresh( get_player_character().pos_abs_omt().xy(), to_turn<int>( calendar::turn ),
                       global_state.zombie_rider_bands );
    const auto active_predators = predators.active_actors();
    for( const auto &id : active_predators ) {
        const auto *actor = predators.find( id );
        if( actor && actor->confirmed && actor->owner == predator_activation::representation::group &&
            actor->position ) {
            // Range has already been authenticated without loading maps.
            // Admit only this existing native owner before the callback's
            // snapshot; a destination loaded later gets no second turn.
            get_existing( project_to<coords::om>( *actor->position ).xy() );
        }
    }
    // Native fullbody entries present at callback start receive one movement
    // opportunity. Relocate them only after every original owner has run, so
    // neither a later owner nor a newly loaded destination can advance them twice.
    std::vector<overmap *> initial_owners;
    initial_owners.reserve( overmaps.size() );
    for( const auto &entry : overmaps ) {
        initial_owners.push_back( entry.second.get() );
    }
    for( overmap *owner : initial_owners ) {
        owner->move_nemesis();
        fix_nemesis( *owner, false ); // Original anonymous recipe branch/cadence.
    }
    for( overmap *owner : initial_owners ) {
        fix_nemesis( *owner, true );
    }
}

void overmapbuffer::remove_nemesis()
{
    for( std::pair<const point_abs_om, std::unique_ptr<overmap>> &omp : overmaps ) {
        bool nemesis_removed = omp.second->remove_nemesis();
        if( nemesis_removed ) {
            break;
        }
    }
}

std::vector<mongroup *> overmapbuffer::monsters_at( const tripoint_abs_omt &p )
{
    // (x,y) are overmap terrain coordinates, they spawn 2x2 submaps,
    // but monster groups are defined with submap coordinates.
    tripoint_abs_sm p_sm = project_to<coords::sm>( p );
    std::vector<mongroup *> result;
    for( const point &offset : std::array<point, 4> { { { point::zero }, { point::south }, { point::east }, { point::south_east } } } ) {
        std::vector<mongroup *> tmp = groups_at( p_sm + offset );
        result.insert( result.end(), tmp.begin(), tmp.end() );
    }
    return result;
}

std::vector<mongroup *> overmapbuffer::monsters_at( const tripoint_abs_omt &p,
        const std::size_t max_groups )
{
    tripoint_abs_sm p_sm = project_to<coords::sm>( p );
    std::vector<mongroup *> result;
    result.reserve( max_groups );
    for( const point &offset : std::array<point, 4> { { { point::zero }, { point::south }, { point::east }, { point::south_east } } } ) {
        if( result.size() >= max_groups ) {
            break;
        }
        std::vector<mongroup *> tmp = groups_at( p_sm + offset, max_groups - result.size() );
        result.insert( result.end(), tmp.begin(), tmp.end() );
    }
    return result;
}

std::vector<mongroup *> overmapbuffer::groups_at( const tripoint_abs_sm &p )
{
    std::vector<mongroup *> result;
    point_om_sm sm_within_om;
    point_abs_om omp;
    std::tie( omp, sm_within_om ) = project_remain<coords::om>( p.xy() );
    if( !has( omp ) ) {
        return result;
    }
    overmap &om = get( omp );
    auto groups_range = om.zg.equal_range( tripoint_om_sm( sm_within_om, p.z() ) );
    for( auto it = groups_range.first; it != groups_range.second; ++it ) {
        mongroup &mg = it->second;
        if( mg.empty() ) {
            continue;
        }
        result.push_back( &mg );
    }
    return result;
}

std::vector<mongroup *> overmapbuffer::groups_at( const tripoint_abs_sm &p,
        const std::size_t max_groups )
{
    std::vector<mongroup *> result;
    if( max_groups == 0 ) {
        return result;
    }
    point_om_sm sm_within_om;
    point_abs_om omp;
    std::tie( omp, sm_within_om ) = project_remain<coords::om>( p.xy() );
    if( !has( omp ) ) {
        return result;
    }
    overmap &om = get( omp );
    const auto groups_range = om.zg.equal_range( tripoint_om_sm( sm_within_om, p.z() ) );
    for( auto it = groups_range.first;
         it != groups_range.second && result.size() < max_groups; ++it ) {
        mongroup &mg = it->second;
        if( !mg.empty() ) {
            result.push_back( &mg );
        }
    }
    return result;
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-noreturn"
std::array<std::array<scent_trace, 3>, 3> overmapbuffer::scents_near( const tripoint_abs_omt
        &origin )
{
    std::array<std::array<scent_trace, 3>, 3> found_traces;

    for( int x = -1; x <= 1 ; ++x ) {
        for( int y = -1; y <= 1; ++y ) {
            tripoint_abs_omt iter = origin + point( x, y );
            found_traces[x + 1][y + 1] = scent_at( iter );
        }
    }

    return found_traces;
}
#pragma GCC diagnostic pop

scent_trace overmapbuffer::scent_at( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->scent_at( p );
    }
    return scent_trace();
}

void overmapbuffer::set_scent( const tripoint_abs_omt &loc, int strength )
{
    const overmap_with_local_coords om_loc = get_om_global( loc );
    scent_trace new_scent( calendar::turn, strength );
    om_loc.om->set_scent( loc, new_scent );
}

void overmapbuffer::move_vehicle( vehicle *veh, const point_abs_ms &old_msp )
{
    const point_abs_ms new_msp = veh->pos_abs().xy();
    const point_abs_omt old_omt = project_to<coords::omt>( old_msp );
    const point_abs_omt new_omt = project_to<coords::omt>( new_msp );
    const overmap_with_local_coords old_om_loc = get_om_global( old_omt );
    const overmap_with_local_coords new_om_loc = get_om_global( new_omt );
    if( old_om_loc.om == new_om_loc.om ) {
        new_om_loc.om->vehicles[veh->om_id].p = new_om_loc.local;
    } else {
        old_om_loc.om->vehicles.erase( veh->om_id );
        add_vehicle( veh );
    }
}

void overmapbuffer::remove_camp( const point_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_existing_om_global( p );
    if( !!om_loc.om ) {
        om_loc.om->remove_camp( p );
    }
}

void overmapbuffer::remove_vehicle( const vehicle *veh )
{
    const tripoint_abs_omt omt = veh->pos_abs_omt();
    const overmap_with_local_coords om_loc = get_existing_om_global( omt );
    if( !om_loc.om ) {
        debugmsg( "Can't find overmap for vehicle at %s", omt.to_string_writable() );
        return;
    }
    om_loc.om->vehicles.erase( veh->om_id );
}

void overmapbuffer::add_vehicle( vehicle *veh )
{
    const tripoint_abs_omt omt = veh->pos_abs_omt();
    const overmap_with_local_coords om_loc = get_existing_om_global( omt );
    if( !om_loc.om ) {
        debugmsg( "Can't find overmap for vehicle at %s", omt.to_string_writable() );
        return;
    }
    int id = om_loc.om->vehicles.size() + 1;
    // this *should* be unique but just in case
    while( om_loc.om->vehicles.count( id ) > 0 ) {
        id++;
    }
    om_vehicle &tracked_veh = om_loc.om->vehicles[id];
    tracked_veh.p = om_loc.local;
    tracked_veh.name = veh->name;
    veh->om_id = id;
}

void overmapbuffer::add_camp( const basecamp &camp )
{
    const point_abs_omt omt = camp.camp_omt_pos().xy();
    const overmap_with_local_coords om_loc = get_om_global( omt );
    om_loc.om->add_camp( omt, camp );
}

om_vision_level overmapbuffer::seen( const tripoint_abs_omt &p )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->seen( om_loc.local );
    }
    return om_vision_level::unseen;
}

void overmapbuffer::set_seen( const tripoint_abs_omt &p, om_vision_level seen )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    om_loc.om->set_seen( om_loc.local, seen );
}

bool overmapbuffer::seen_more_than( const tripoint_abs_omt &p, om_vision_level test )
{
    if( const overmap_with_local_coords om_loc = get_existing_om_global( p ) ) {
        return om_loc.om->seen( om_loc.local ) > test;
    }
    return false;
}

const oter_id &overmapbuffer::ter( const tripoint_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    return om_loc.om->ter( om_loc.local );
}

struct overmapbuffer::existing_terrain_reader::context {
    // A MAPSIZE-wide physical view intersects at most four overmap owners.
    // Cache only their saved layer documents, not actor sections/native grids.
    std::map<point_abs_om, std::optional<JsonValue>> layers;
};

overmapbuffer::existing_terrain_reader::existing_terrain_reader( overmapbuffer &source ) :
    source( source ), state( std::make_unique<context>() ) {}
overmapbuffer::existing_terrain_reader::~existing_terrain_reader() = default;

std::optional<oter_id> overmapbuffer::existing_terrain_reader::read( const tripoint_abs_omt &position )
{
    if( position.z() < -OVERMAP_DEPTH || position.z() > OVERMAP_HEIGHT ) {
        return std::nullopt;
    }
    point_abs_om owner;
    point_om_omt local;
    std::tie( owner, local ) = project_remain<coords::om>( position.xy() );
    if( const overmap *resident = source.find_loaded_overmap( owner ) ) {
        const auto &terrain = resident->ter( tripoint_om_omt( local, position.z() ) );
        return terrain == oter_str_id::NULL_ID().id() ? std::nullopt : std::optional<oter_id>( terrain );
    }
    auto found = state->layers.find( owner );
    if( found == state->layers.end() ) {
        if( state->layers.size() == 4 ) {
            state->layers.erase( state->layers.begin() );
        }
        const auto read_layers = [&]() -> std::optional<JsonValue> {
            const bool compressed = world_generator->active_world->has_compression_enabled();
            const std::string name = overmapbuffer::terrain_filename( owner );
            const auto path = ( compressed ? PATH_INFO::current_dimension_save_path() /
                                zzip_overmap_directory / name + zzip_suffix :
                                PATH_INFO::current_dimension_save_path() / name ).get_unrelative_path();
            std::error_code error;
            const auto status = std::filesystem::symlink_status( path, error );
            if( error == std::errc::no_such_file_or_directory ||
                ( !error && !std::filesystem::exists( status ) ) ) {
                return std::nullopt;
            }
            if( error || !std::filesystem::is_regular_file( status ) ) {
                throw std::runtime_error( "unreadable existing terrain owner" );
            }
            std::unique_ptr<std::istream> input;
            if( compressed ) {
                auto archive = zzip::checked_reader::open( path );
                auto bytes = archive ? archive->get_file( std::filesystem::u8path( name ),
                             ( PATH_INFO::world_base_save_path() / "overmaps.dict" ).get_unrelative_path() ) :
                             std::nullopt;
                if( !bytes ) {
                    throw std::runtime_error( "unreadable existing terrain archive entry" );
                }
                input = std::make_unique<std::istringstream>( std::string(
                            reinterpret_cast<const char *>( bytes->data() ), bytes->size() ) );
            } else {
                input = std::make_unique<std::ifstream>( path, std::ios::binary );
                if( !*input ) {
                    throw std::runtime_error( "unreadable existing terrain file" );
                }
            }
            // Recognize the native optional header without changing the global
            // loading-version owner. No native actor/overmap deserializer runs.
            if( input->peek() == '#' ) {
                std::string header;
                std::getline( *input, header );
                std::istringstream version( header );
                std::string marker;
                std::string label;
                int number = -1;
                if( !( version >> marker >> label >> number ) || marker != "#" ||
                    label != "version" || number < 0 || number > savegame_version ) {
                    throw std::runtime_error( "invalid terrain version header" );
                }
                version >> std::ws;
                if( !version.eof() ) {
                    throw std::runtime_error( "invalid terrain version header suffix" );
                }
            }
            TextJsonIn json( *input, path.string() );
            std::optional<JsonValue> result;
            json.start_object();
            while( !json.end_object() ) {
                const auto member = json.get_member_name();
                if( member == "layers" ) {
                    if( result || !json.test_array() ) {
                        throw std::runtime_error( "invalid or duplicate terrain layers" );
                    }
                    auto layers = json.get_array();
                    result = json_loader::from_string( layers.str() );
                    layers.finish();
                } else {
                    json.skip_value(); // lexical validation only, no actor payload decoding
                }
            }
            *input >> std::ws;
            if( input->bad() || input->peek() != std::char_traits<char>::eof() || !result ||
                !result->test_array() || result->get_array().size() != OVERMAP_LAYERS ) {
                throw std::runtime_error( "incomplete terrain metadata" );
            }
            return result;
        };
        std::optional<JsonValue> layers;
        try {
            layers = read_layers();
        } catch( const std::exception &error ) {
            debugmsg( "Failed to read existing terrain metadata %s: %s", position.to_string(), error.what() );
        }
        found = state->layers.emplace( owner, std::move( layers ) ).first;
    }
    if( !found->second ) {
        return std::nullopt;
    }
    try {
        const auto layers = found->second->get_array();
        const size_t z = position.z() + OVERMAP_DEPTH;
        if( !layers.has_array( z ) ) {
            return std::nullopt;
        }
        const auto layer = layers.get_array( z );
        const int wanted = local.y() * OMAPX + local.x();
        int filled = 0;
        std::optional<oter_id> answer;
        // Native saved terrain is row-major RLE. Validate the chosen layer's
        // extent, not unrelated terrain/actors, and materialize no native grid.
        for( size_t i = 0; i < layer.size(); ++i ) {
            if( !layer.has_array( i ) ) {
                return std::nullopt;
            }
            const auto run = layer.get_array( i );
            if( run.size() != 2 || !run.has_string( 0 ) || !run.has_int( 1 ) ) {
                return std::nullopt;
            }
            const int64_t count = run[1].get_int64();
            if( count <= 0 || count > OMAPX * OMAPY - filled ) {
                return std::nullopt;
            }
            if( wanted >= filled && wanted < filled + count ) {
                const auto id = run.get_string( 0 );
                if( overmap::is_oter_id_obsolete( id ) || !oter_str_id( id ).is_valid() ||
                    oter_str_id( id ) == oter_str_id::NULL_ID() ) {
                    return std::nullopt;
                }
                answer = oter_id( id );
            }
            filled += count;
        }
        return filled == OMAPX * OMAPY ? answer : std::nullopt;
    } catch( const std::exception &error ) {
        debugmsg( "Invalid existing terrain metadata %s: %s", position.to_string(), error.what() );
        return std::nullopt;
    }
}

const oter_id &overmapbuffer::ter_existing( const tripoint_abs_omt &p )
{
    static const oter_id ot_null;
    const overmap_with_local_coords om_loc = get_existing_om_global( p );
    if( !om_loc.om ) {
        return ot_null;
    }
    return om_loc.om->ter( om_loc.local );
}

void overmapbuffer::ter_set( const tripoint_abs_omt &p, const oter_id &id )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    om_loc.om->ter_set( om_loc.local, id );
}

std::optional<mapgen_arguments> *overmapbuffer::mapgen_args( const tripoint_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    return om_loc.om->mapgen_args( om_loc.local );
}

std::vector<pp_resolved_generator> *overmapbuffer::pp_decisions( const tripoint_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    return om_loc.om->pp_decisions( om_loc.local );
}

std::string *overmapbuffer::join_used_at( const std::pair<tripoint_abs_omt, cube_direction> &p )
{
    const overmap_with_local_coords om_loc = get_om_global( p.first );
    return om_loc.om->join_used_at( { om_loc.local, p.second } );
}

std::vector<oter_id> overmapbuffer::predecessors( const tripoint_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    return om_loc.om->predecessors( om_loc.local );
}

int overmapbuffer::highest_omt_point( tripoint_abs_omt loc )
{
    for( int i = OVERMAP_HEIGHT; i >= OVERMAP_DEPTH * -1; i-- ) {
        loc.z() = i;
        if( !ter( loc )->can_see_down_through() ) {
            return i;
        }
    }

    return 0;
}

bool overmapbuffer::reveal( const point_abs_omt &center, int radius, int z )
{
    return reveal( tripoint_abs_omt( center, z ), radius );
}

bool overmapbuffer::reveal( const tripoint_abs_omt &center, int radius )
{
    return reveal( center, radius, []( const oter_id & ) {
        return true;
    } );
}

bool overmapbuffer::reveal( const tripoint_abs_omt &center, int radius,
                            const std::function<bool( const oter_id & )> &filter )
{
    int radius_squared = radius * radius;
    bool result = false;
    for( int i = -radius; i <= radius; i++ ) {
        for( int j = -radius; j <= radius; j++ ) {
            const tripoint_abs_omt p = center + point( i, j );
            if( seen( p ) == om_vision_level::full ) {
                continue;
            }
            if( trigdist && i * i + j * j > radius_squared ) {
                continue;
            }
            if( !filter( ter( p ) ) ) {
                continue;
            }
            result = true;
            set_seen( p, om_vision_level::full );
        }
    }
    return result;
}

overmap_path_params overmap_path_params::for_player()
{
    overmap_path_params ret;
    // 24 tiles = 24 seconds walking
    ret.set_cost( oter_travel_cost_type::highway, 24 );
    ret.set_cost( oter_travel_cost_type::road, 24 );
    ret.set_cost( oter_travel_cost_type::dirt_road, 24 );
    ret.set_cost( oter_travel_cost_type::field, 36 );
    ret.set_cost( oter_travel_cost_type::crop_field, 54 );
    ret.set_cost( oter_travel_cost_type::trail, 43 );
    ret.set_cost( oter_travel_cost_type::shore, 48 );
    ret.set_cost( oter_travel_cost_type::forest, 72 );
    ret.set_cost( oter_travel_cost_type::swamp, 240 );
    ret.set_cost( oter_travel_cost_type::other, 72 );
    ret.set_cost( oter_travel_cost_type::structure, 60 );
    ret.set_cost( oter_travel_cost_type::roof, 36 );
    ret.set_cost( oter_travel_cost_type::basement, 60 );
    ret.set_cost( oter_travel_cost_type::tunnel, 30 );
    ret.allow_diagonal = true;
    return ret;
}

overmap_path_params overmap_path_params::for_npc()
{
    overmap_path_params ret = overmap_path_params::for_player();
    ret.only_known_by_player = false;
    ret.avoid_danger = false;
    return ret;
}

overmap_path_params overmap_path_params::for_land_vehicle( float offroad_coeff, bool tiny,
        bool amphibious )
{
    const bool can_offroad = offroad_coeff >= 0.05;
    overmap_path_params ret;
    ret.set_cost( oter_travel_cost_type::highway, 3 );
    ret.set_cost( oter_travel_cost_type::road, 8 ); // limited by vehicle autodrive speed
    const int field_cost = can_offroad ? std::lround( 12 / std::min( 1.0f, offroad_coeff ) ) : -1;
    ret.set_cost( oter_travel_cost_type::field, field_cost );
    ret.set_cost( oter_travel_cost_type::crop_field,
                  can_offroad ? std::lround( 36 / std::min( 1.0f, offroad_coeff ) ) : -1 );
    ret.set_cost( oter_travel_cost_type::dirt_road, field_cost );
    ret.set_cost( oter_travel_cost_type::trail,
                  ( can_offroad && tiny ) ? field_cost + 8 : -1 );
    if( amphibious ) {
        const overmap_path_params boat_params = overmap_path_params::for_watercraft();
        ret.set_cost( oter_travel_cost_type::water, boat_params.get_cost( oter_travel_cost_type::water ) );
        ret.set_cost( oter_travel_cost_type::shore, boat_params.get_cost( oter_travel_cost_type::shore ) );
    }
    ret.allow_diagonal = false;
    return ret;
}

overmap_path_params overmap_path_params::for_watercraft()
{
    overmap_path_params ret;
    ret.set_cost( oter_travel_cost_type::water, 8 ); // limited by vehicle autodrive speed
    ret.set_cost( oter_travel_cost_type::shore, 16 );
    ret.allow_diagonal = true;
    return ret;
}

overmap_path_params overmap_path_params::for_aircraft()
{
    overmap_path_params ret;
    ret.set_cost( oter_travel_cost_type::air, 8 ); // limited by vehicle autodrive speed
    ret.allow_diagonal = false;
    return ret;
}

// For the for-loop in the below function.
using enum_traits_int = std::underlying_type_t<oter_travel_cost_type>;
static constexpr enum_traits_int max = static_cast<enum_traits_int>
                                       ( enum_traits<oter_travel_cost_type>::last );
overmap_path_params overmap_path_params::flatten_pathfinding_costs( overmap_path_params orig )
{
    overmap_path_params ret = std::move( orig );

    for( enum_traits_int i = 0; i < max; ++i ) {
        // In order to make a more direct path we take the logarithm (base 2) of the existing travel cost.
        // This allows the pathfinding to consider most passable terrains as 'close enough', while still
        // avoiding any really bad routes, and never pathing into impassable terrains.

        oter_travel_cost_type checked = static_cast<oter_travel_cost_type>( i );

        if( ret.travel_cost_per_type.find( checked ) == ret.travel_cost_per_type.end() ) {
            continue; // Value doesn't already exist in the map, skip.
        }
        if( ret.travel_cost_per_type[checked] < 1 ) {
            continue; // Impassable, skip.
        }
        ret.travel_cost_per_type[checked] = log2( ret.travel_cost_per_type[checked] );
    }

    return ret;
}

static int get_terrain_cost( const tripoint_abs_omt &omt_pos, const overmap_path_params &params )
{
    if( params.loaded_overmaps_only &&
        !overmap_buffer.find_loaded_overmap( project_to<coords::om>( omt_pos ).xy() ) ) {
        return -1;
    }
    if( params.only_known_by_player &&
        !overmap_buffer.seen_more_than( omt_pos, om_vision_level::vague ) ) {
        return -1;
    }
    if( params.avoid_danger && overmap_buffer.is_marked_dangerous( omt_pos ) ) {
        return -1;
    }
    const oter_id &oter = overmap_buffer.ter_existing( omt_pos );
    return params.get_cost( oter->get_travel_cost_type() );
}

static bool is_ramp( const tripoint_abs_omt &omt_pos )
{
    const oter_id &oter = overmap_buffer.ter_existing( omt_pos );
    return ( oter->get_type_id() == oter_type_bridgehead_ground ) ||
           ( oter->get_type_id() == oter_type_bridgehead_ramp ) ||
           ( oter->get_type_id() == oter_type_sub_ramp_above ) ||
           ( oter->get_type_id() == oter_type_sub_ramp_below ) ||
           oter->has_flag( oter_flags::known_up ) ||
           oter->has_flag( oter_flags::known_down );
}

bool overmap_travel_step_valid( const tripoint_abs_omt &from,
                                const tripoint_abs_omt &to, const overmap_path_params &params )
{
    if( from.is_invalid() || to.is_invalid() || get_terrain_cost( to, params ) < 0 ) {
        return false;
    }
    const tripoint delta = ( to - from ).raw();
    if( delta.z == 0 ) {
        return ( delta.x != 0 || delta.y != 0 ) &&
               std::abs( delta.x ) <= 1 && std::abs( delta.y ) <= 1 &&
               ( params.allow_diagonal || delta.x == 0 || delta.y == 0 );
    }
    if( delta.x != 0 || delta.y != 0 || std::abs( delta.z ) != 1 ) {
        return false;
    }
    const oter_id &origin = overmap_buffer.ter_existing( from );
    const oter_id &landing = overmap_buffer.ter_existing( to );
    const oter_type_id origin_type = origin->get_type_id();
    const oter_type_id landing_type = landing->get_type_id();
    const bool bridge_pair =
        ( origin_type == oter_type_bridgehead_ground &&
          landing_type == oter_type_bridgehead_ramp ) ||
        ( origin_type == oter_type_bridgehead_ramp &&
          landing_type == oter_type_bridgehead_ground );
    const bool subway_pair =
        ( delta.z < 0 && origin_type == oter_type_sub_ramp_above &&
          landing_type == oter_type_sub_ramp_below ) ||
        ( delta.z > 0 && origin_type == oter_type_sub_ramp_below &&
          landing_type == oter_type_sub_ramp_above );
    const bool flagged_pair = delta.z > 0 ?
                              origin->has_flag( oter_flags::known_up ) &&
                              landing->has_flag( oter_flags::known_down ) :
                              origin->has_flag( oter_flags::known_down ) &&
                              landing->has_flag( oter_flags::known_up );
    const bool matched_ramp_facing = oter_get_rotation( origin ) ==
                                     oter_get_rotation( landing );
    return ( ( bridge_pair || subway_pair ) && matched_ramp_facing ) || flagged_pair;
}

pf::simple_path<tripoint_abs_omt> overmapbuffer::get_travel_path(
    const tripoint_abs_omt &src, const tripoint_abs_omt &dest,
    const overmap_path_params &params,
    const std::unordered_set<tripoint_abs_omt> &excluded_omts,
    const std::function<bool( const tripoint_abs_omt & )> &additional_avoid )
{
    return get_travel_path( src, dest, params, excluded_omts, additional_avoid, 0 );
}

pf::simple_path<tripoint_abs_omt> overmapbuffer::get_travel_path(
    const tripoint_abs_omt &src, const tripoint_abs_omt &dest,
    const overmap_path_params &params,
    const std::unordered_set<tripoint_abs_omt> &excluded_omts,
    const std::function<bool( const tripoint_abs_omt & )> &additional_avoid,
    int surface_city_penalty )
{
    if( src.is_invalid() || dest.is_invalid() ) {
        return {};
    }

    const pf::omt_scoring_fn estimate = [&]( tripoint_abs_omt pos ) {
        if( ( params.loaded_overmaps_only && !find_loaded_overmap( project_to<coords::om>( pos ).xy() ) ) ||
            excluded_omts.count( pos ) > 0 || ( additional_avoid && additional_avoid( pos ) ) ) {
            return pf::omt_score::rejected;
        }
        int cur_cost = get_terrain_cost( pos, params );
        if( cur_cost < 0 ) {
            if( pos == src ) {
                cur_cost = 0;
            } else {
                return pf::omt_score::rejected;
            }
        }
        if( surface_city_penalty > 0 && pos.z() == 0 && pos != src ) {
            const auto city_region = get_existing_om_global( pos );
            if( city_region.om && city_region.om->is_in_city( city_region.local ) ) {
                cur_cost += surface_city_penalty;
            }
        }
        return pf::omt_score( cur_cost, is_ramp( pos ) );
    };

    constexpr int radius = 4 * OMAPX; // radius of search in OMTs = 4 overmaps
    const pf::simple_path<tripoint_abs_omt> &path = pf::find_overmap_path( src, dest, radius, estimate,
            params.loaded_overmaps_only ? +[]( size_t, size_t ) {} : game::display_om_pathfinding_progress,
            std::nullopt, params.allow_diagonal,
    [&params]( const tripoint_abs_omt & from, const tripoint_abs_omt & to ) {
        return overmap_travel_step_valid( from, to, params );
    } );
    return path;
}

bool overmapbuffer::reveal_route( const tripoint_abs_omt &source, const tripoint_abs_omt &dest,
                                  int radius, bool road_only )
{
    static const int RADIUS = 4;            // Maximal radius of search (in overmaps)
    static const point_rel_omt O( RADIUS * OMAPX,
                                  RADIUS * OMAPY );   // half-height of the area to search in

    if( source.is_invalid() || dest.is_invalid() ) {
        return false;
    }

    // Local source - center of the local area
    const point_rel_omt start( O );
    // To convert local coordinates to global ones
    const tripoint_abs_omt base = source - start;
    // Local destination - relative to base
    const point_rel_omt finish = ( dest - base ).xy();

    const auto get_ter_at = [&]( const point_rel_omt & p ) {
        return ter( base + p );
    };

    const oter_id oter = get_ter_at( start );
    const auto connection = overmap_connections::guess_for( oter );

    if( !connection ) {
        return false;
    }

    const pf::two_node_scoring_fn<point_rel_omt> estimate =
        [&]( pf::directed_node<point_rel_omt> cur,
    const std::optional<pf::directed_node<point_rel_omt>> & ) {
        int cost = 0;
        const oter_id oter = get_ter_at( cur.pos );
        if( !connection->has( oter ) ) {
            if( road_only ) {
                return pf::node_score::rejected;
            }
            if( is_river( oter ) ) {
                return pf::node_score::rejected; // Can't walk on water
            }
            // Allow going slightly off-road to overcome small obstacles (e.g. craters),
            // but heavily penalize that to make roads preferable
            cost = 250;
        }
        return pf::node_score( cost, manhattan_dist( finish, cur.pos ) );
    };

    // TODO: use overmapbuffer::get_travel_path() with appropriate params instead
    const auto path = pf::greedy_path( start, finish, 2 * O, estimate );

    for( const auto &node : path.nodes ) {
        reveal( base + node.pos, radius );
    }
    return !path.nodes.empty();
}

bool overmapbuffer::check_ot_existing( const std::string &type, ot_match_type match_type,
                                       const tripoint_abs_omt &loc )
{
    const overmap_with_local_coords om_loc = get_existing_om_global( loc );
    if( !om_loc ) {
        return false;
    }
    return om_loc.om->check_ot( type, match_type, om_loc.local );
}

bool overmapbuffer::check_overmap_special_type_existing(
    const overmap_special_id &id, const tripoint_abs_omt &loc )
{
    const overmap_with_local_coords om_loc = get_existing_om_global( loc );
    if( !om_loc ) {
        return false;
    }
    return om_loc.om->check_overmap_special_type( id, om_loc.local );
}

std::optional<overmap_special_id> overmapbuffer::overmap_special_at(
    const tripoint_abs_omt &loc )
{
    const overmap_with_local_coords om_loc = get_om_global( loc );
    return om_loc.om->overmap_special_at( om_loc.local );
}

std::optional<overmap_special_id> overmapbuffer::overmap_special_at_existing(
    const tripoint_abs_omt &loc )
{
    const overmap_with_local_coords om_loc = get_existing_om_global( loc );
    if( !om_loc ) {
        return std::nullopt;
    }
    return om_loc.om->overmap_special_at( om_loc.local );
}

std::optional<mapgen_arguments> overmapbuffer::get_existing_omt_stack_arguments(
    const point_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    return om_loc.om->get_existing_omt_stack_arguments( p );
}

bool overmapbuffer::check_ot( const std::string &type, ot_match_type match_type,
                              const tripoint_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_om_global( p );
    return om_loc.om->check_ot( type, match_type, om_loc.local );
}

bool overmapbuffer::check_overmap_special_type( const overmap_special_id &id,
        const tripoint_abs_omt &loc )
{
    const overmap_with_local_coords om_loc = get_om_global( loc );
    return om_loc.om->check_overmap_special_type( id, om_loc.local );
}

void overmapbuffer::add_unique_special( const overmap_special_id &id )
{
    if( contains_unique_special( id ) ) {
        debugmsg( "Globally unique overmap special placed more than once: %s", id.str() );
    }
    global_state.placed_unique_specials.emplace( id );
}

void overmapbuffer::log_unique_special( const overmap_special_id &id )
{
    global_state.unique_special_count[id]++;
}

bool overmapbuffer::contains_unique_special( const overmap_special_id &id ) const
{
    return global_state.placed_unique_specials.find( id ) != global_state.placed_unique_specials.end();
}

static omt_find_params assign_params(
    const std::string &type, int const radius, bool must_be_seen,
    ot_match_type match_type, bool existing_overmaps_only,
    const std::optional<overmap_special_id> &om_special )
{
    omt_find_params params;
    std::vector<std::pair<std::string, ot_match_type>> temp_types;
    std::pair<std::string, ot_match_type> temp_pair;
    temp_pair.first = type;
    temp_pair.second = match_type;
    temp_types.push_back( temp_pair );
    params.types = temp_types;
    params.search_range = radius;
    params.must_see = must_be_seen;
    params.existing_only = existing_overmaps_only;
    params.om_special = om_special;
    return params;
}

bool overmapbuffer::is_findable_location( const tripoint_abs_omt &location,
        const omt_find_params &params )
{
    bool type_matches = false;
    if( params.existing_only ) {
        for( const std::pair<std::string, ot_match_type> &elem : params.types ) {
            type_matches = check_ot_existing( elem.first, elem.second, location );
            if( type_matches ) {
                break;
            }
        }
    } else {
        for( const std::pair<std::string, ot_match_type> &elem : params.types ) {
            type_matches = check_ot( elem.first, elem.second, location );
            if( type_matches ) {
                break;
            }
        }
    }
    if( !type_matches ) {
        return false;
    }

    if( params.must_see && seen( location ) == om_vision_level::unseen ) {
        return false;
    }
    if( params.cant_see && seen( location ) != om_vision_level::unseen ) {
        return false;
    }

    if( params.om_special ) {
        bool meets_om_special = false;
        if( params.existing_only ) {
            meets_om_special = check_overmap_special_type_existing( *params.om_special, location );
        } else {
            meets_om_special = check_overmap_special_type( *params.om_special, location );
        }
        if( !meets_om_special ) {
            return false;
        }
    }

    return true;
}

tripoint_abs_omt overmapbuffer::find_closest(
    const tripoint_abs_omt &origin, const std::string &type, int const radius, bool must_be_seen,
    ot_match_type match_type, bool existing_overmaps_only,
    const std::optional<overmap_special_id> &om_special )
{
    const omt_find_params params = assign_params( type, radius, must_be_seen, match_type,
                                   existing_overmaps_only, om_special );
    return find_closest( origin, params );
}

tripoint_abs_omt overmapbuffer::find_closest( const tripoint_abs_omt &origin,
        const omt_find_params &params )
{
    // Check the origin before searching adjacent tiles!
    if( params.min_distance == 0 && is_findable_location( origin, params ) ) {
        return origin;
    }

    // By default search overmaps within a radius of 4,
    // i.e. C = current overmap, X = overmaps searched:
    // XXXXXXXXX
    // XXXXXXXXX
    // XXXXXXXXX
    // XXXXXXXXX
    // XXXXCXXXX
    // XXXXXXXXX
    // XXXXXXXXX
    // XXXXXXXXX
    // XXXXXXXXX
    //
    // See overmap::place_specials for how we attempt to insure specials are placed within this
    // range.  The actual number is 5 because 1 covers the current overmap,
    // and each additional one expends the search to the next concentric circle of overmaps.
    const int min_dist = params.min_distance;
    const int max_dist = params.search_range ? params.search_range : default_search_range;

    std::vector<tripoint_abs_omt> result;
    int found_dist = std::numeric_limits<int>::max();

    // If we're looking for an existing special we can make use of the OM's map of points with specials rather
    // than searching the whole OM.
    if( params.om_special.has_value() ) {
        const int om_range = max_dist / OMAPX + 1; // +1 because we may be close to OM borders.
        const tripoint_abs_om center = coords::project_to<coords::om>( origin );
        const overmap_special_id special_id = params.om_special.value();

        for( int i = 0; i <= om_range; i++ ) {
            for( const point_abs_om &om : closest_points_first( center.xy(), i, i ) ) {
                if( has( om ) ) {
                    overmap &om_data = get( om );
                    point_abs_omt om_base = coords::project_to<coords::omt>( om );

                    for( auto &element : om_data.overmap_special_placements ) {
                        if( element.second == special_id ) {
                            const tripoint_abs_omt loc = om_base + element.first.raw();
                            if( is_findable_location( loc, params ) ) {
                                const int dist_xy = square_dist( origin.xy(), loc.xy() );

                                if( dist_xy >= min_dist && dist_xy < max_dist ) {
                                    result.push_back( loc );
                                }
                            }
                        }
                    }
                }
            }

            if( !result.empty() ) {
                tripoint_abs_omt result_pos = result.front();
                int found_dist = square_dist( origin.xy(), result_pos.xy() );

                for( const tripoint_abs_omt &loc : result ) {
                    const int dist_xy = square_dist( origin.xy(), loc.xy() );

                    if( dist_xy < found_dist ) {
                        result_pos = loc;
                        found_dist = dist_xy;
                    }
                }

                // Note that this logic is less fancy than the non special one below. Here we just
                // return the first position with the shortest distance found in the unsorted map,
                // rather than collecting all positions with an equal distance and randomly select
                // one. The assumption is that an unsorted map provides the random element, while
                // the logic below removes the search order bias that would occur otherwise.
                return result_pos;
            }
        }

        return tripoint_abs_omt::invalid;
    } else {

        for( const point_abs_omt &loc_xy : closest_points_first( origin.xy(), min_dist, max_dist ) ) {
            const int dist_xy = square_dist( origin.xy(), loc_xy );

            if( found_dist < dist_xy ) {
                break;
            }

            for( int z = params.min_z; z <= params.max_z; z++ ) {
                const tripoint_abs_omt loc( loc_xy, z );
                const int dist = square_dist( origin, loc );

                if( found_dist < dist ) {
                    continue;
                }

                if( is_findable_location( loc, params ) ) {
                    found_dist = dist;
                    result.push_back( loc );
                }
            }
        }

        return random_entry( result, tripoint_abs_omt::invalid );
    }
}

tripoint_abs_omt overmapbuffer::find_existing_globally_unique( const tripoint_abs_omt &origin,
        const omt_find_params &params )
{
    // Should only be called if the target is present in the set of placed globally unique specials.

    //TODO: Update the globally unique set to contain positions and add code here
    // to return that position and only fall through to the search code below if the position is
    // invalid (because the entry is converted from an earlier version where the position wasn't
    // recorded).
    const tripoint_abs_om center = coords::project_to<coords::om>( origin );

    // Very long range which will take forever if filled. Max is an arbitrary number.
    const overmap_special_id special_id = params.om_special.value();
    for( point_abs_om om : closest_points_first( center.xy(), 0, 100 ) ) {
        if( has( om ) ) {
            overmap &om_data = get( om );
            point_abs_omt om_base = coords::project_to<coords::omt>( om );

            for( auto &element : om_data.overmap_special_placements ) {
                if( element.second == special_id ) {
                    const tripoint_abs_omt loc = om_base + element.first.raw();
                    if( is_findable_location( loc, params ) ) {
                        return loc;
                    }
                }
            }
        }
    }

    return tripoint_abs_omt::invalid;
}

std::vector<tripoint_abs_omt> overmapbuffer::find_all( const tripoint_abs_omt &origin,
        const omt_find_params &params )
{
    std::vector<tripoint_abs_omt> result;
    // dist == 0 means search a whole overmap diameter.
    const int min_dist = params.min_distance;
    const int max_dist = params.search_range ? params.search_range : OMAPX;

    // If we're looking for an existing special we can make use of the OM's map of points with specials rather
    // than searching the whole OM.
    if( params.om_special.has_value() ) {
        const int om_min_range = min_dist / OMAPX;
        const int om_max_range = max_dist / OMAPX + 1; // +1 because we may be close to OM borders.
        const tripoint_abs_om center = coords::project_to<coords::om>( origin );
        const overmap_special_id special_id = params.om_special.value();

        for( const point_abs_om &om : closest_points_first( center.xy(), om_min_range, om_max_range ) ) {
            if( has( om ) ) {
                overmap &om_data = get( om );
                point_abs_omt om_base = coords::project_to<coords::omt>( om );

                for( auto &element : om_data.overmap_special_placements ) {
                    if( element.second == special_id ) {
                        const tripoint_abs_omt loc = om_base + element.first.raw();
                        if( is_findable_location( loc, params ) ) {
                            const int dist_xy = square_dist( origin.xy(), loc.xy() );

                            if( dist_xy >= min_dist && dist_xy < max_dist ) {
                                result.push_back( loc );
                            }
                        }
                    }
                }
            }
        }
    } else {
        for( const tripoint_abs_omt &loc : closest_points_first( origin, min_dist, max_dist ) ) {
            if( is_findable_location( loc, params ) ) {
                result.push_back( loc );
            }
        }
    }

    return result;
}

std::vector<tripoint_abs_omt> overmapbuffer::find_all(
    const tripoint_abs_omt &origin, const std::string &type, int dist, bool must_be_seen,
    ot_match_type match_type, bool existing_overmaps_only,
    const std::optional<overmap_special_id> &om_special )
{
    const omt_find_params params = assign_params( type, dist, must_be_seen, match_type,
                                   existing_overmaps_only, om_special );
    return find_all( origin, params );
}

tripoint_abs_omt overmapbuffer::find_random( const tripoint_abs_omt &origin,
        const omt_find_params &params )
{
    return random_entry( find_all( origin, params ), tripoint_abs_omt::invalid );
}

tripoint_abs_omt overmapbuffer::find_random(
    const tripoint_abs_omt &origin, const std::string &type, int dist, bool must_be_seen,
    ot_match_type match_type, bool existing_overmaps_only,
    const std::optional<overmap_special_id> &om_special )
{
    const omt_find_params params = assign_params( type, dist, must_be_seen, match_type,
                                   existing_overmaps_only, om_special );
    return find_random( origin, params );
}

shared_ptr_fast<npc> overmapbuffer::find_npc( character_id id )
{
    for( auto &it : overmaps ) {
        if( auto p = it.second->find_npc( id ) ) {
            return p;
        }
    }
    return nullptr;
}

void overmapbuffer::populate_followers_vec( std::vector<npc *> &followers,
        bool only_following, bool ignore_hallu ) const
{
    followers.clear();
    for( const character_id &elem : g->get_follower_list() ) {
        shared_ptr_fast<npc> npc_to_get = overmap_buffer.find_npc( elem );
        if( !npc_to_get ||
            ( only_following && !npc_to_get->is_following() ) ||
            ( ignore_hallu && npc_to_get->is_hallucination() ) ) {
            continue;
        }
        npc *npc_to_add = npc_to_get.get();
        followers.push_back( npc_to_add );
    }
}

void overmapbuffer::foreach_npc( const std::function<void( npc & )> &callback )
{
    for( auto &it : overmaps ) {
        for( auto &guy : it.second->npcs ) {
            callback( *guy );
        }
    }
}

shared_ptr_fast<npc> overmapbuffer::find_npc_by_unique_id( const std::string &unique_id )
{
    point_abs_om loc = g->get_unique_npc_location( unique_id );
    return get( loc ).find_npc_by_unique_id( unique_id );
}

std::optional<basecamp *> overmapbuffer::find_camp( const point_abs_omt &p )
{
    for( auto &it : overmaps ) {
        const point_abs_omt p2( p );
        for( int x2 = p2.x() - 3; x2 < p2.x() + 3; x2++ ) {
            for( int y2 = p2.y() - 3; y2 < p2.y() + 3; y2++ ) {
                if( std::optional<basecamp *> camp = it.second->find_camp( point_abs_omt( x2, y2 ) ) ) {
                    return camp;
                }
            }
        }
    }
    return std::nullopt;
}

bool overmapbuffer::is_player_camp_omt( const tripoint_abs_omt &p )
{
    static constexpr int camp_center_search_radius_omt = 4;
    for( overmap *const om : get_overmaps_near(
             project_to<coords::sm>( p ), omt_to_sm_copy( camp_center_search_radius_omt ) ) ) {
        for( const auto &camp_entry : om->get_camps() ) {
            const basecamp &camp = camp_entry.second;
            if( camp.is_player_owned() &&
                ( camp.camp_omt_pos() == p || camp.point_within_camp( p ) ) ) {
                return true;
            }
        }
    }
    return false;
}

void overmapbuffer::clear_camps( const point_abs_omt &p )
{
    const overmap_with_local_coords om_loc = get_existing_om_global( p );
    if( !!om_loc.om ) {
        om_loc.om->clear_camps();
    }
}

void overmapbuffer::insert_npc( const shared_ptr_fast<npc> &who )
{
    cata_assert( who );
    const tripoint_abs_omt npc_omt_pos = who->pos_abs_omt();
    const point_abs_om npc_om_pos = project_to<coords::om>( npc_omt_pos.xy() );
    get( npc_om_pos ).insert_npc( who );
}

shared_ptr_fast<npc> overmapbuffer::remove_npc( const character_id &id )
{
    for( auto &it : overmaps ) {
        if( auto p = it.second->erase_npc( id ) ) {
            return p;
        }
    }
    debugmsg( "overmapbuffer::remove_npc: NPC (%d) not found.", id.get_value() );
    return nullptr;
}

std::vector<shared_ptr_fast<npc>> overmapbuffer::get_npcs_near_player( int radius )
{
    return get_npcs_near( get_player_character().pos_abs_sm(), radius );
}

std::vector<overmap *> overmapbuffer::get_overmaps_near( const tripoint_abs_sm &location,
        const int radius )
{
    return get_overmaps_near( location.xy(), radius );
}

std::vector<overmap *> overmapbuffer::get_loaded_overmaps_near( const point_abs_sm &p,
        const int radius )
{
    const point_abs_om start = project_to<coords::om>( p + point( -radius, -radius ) );
    const point_abs_om end = project_to<coords::om>( p + point( radius, radius ) );
    std::vector<overmap *> result;
    // Query the exact native rectangle, not every resident history entry.
    // Unlike get_existing, this lookup never probes disk or loads an owner.
    for( int x = start.x(); x <= end.x(); ++x ) {
        for( int y = start.y(); y <= end.y(); ++y ) {
            const auto found = overmaps.find( point_abs_om( x, y ) );
            if( found != overmaps.end() ) {
                result.push_back( found->second.get() );
            }
        }
    }
    const point_abs_om center = project_to<coords::om>( p );
    std::sort( result.begin(), result.end(), [&center]( const overmap * lhs, const overmap * rhs ) {
        return trig_dist( center, lhs->pos() ) < trig_dist( center, rhs->pos() );
    } );
    return result;
}

std::vector<overmap *> overmapbuffer::get_overmaps_near( const point_abs_sm &p,
        const int radius )
{
    // Grab the corners of a square around the target location at distance radius.
    // Convert to overmap coordinates and iterate from the minimum to the maximum.
    const point_abs_om start = project_to<coords::om>( p + point( -radius, -radius ) );
    const point_abs_om end = project_to<coords::om>( p + point( radius, radius ) );
    const point_rel_om offset = end - start;

    std::vector<overmap *> result;
    result.reserve( static_cast<size_t>( offset.x() + 1 ) * static_cast<size_t>( offset.y() + 1 ) );

    for( int x = start.x(); x <= end.x(); ++x ) {
        for( int y = start.y(); y <= end.y(); ++y ) {
            if( overmap *existing_om = get_existing( point_abs_om( x, y ) ) ) {
                result.emplace_back( existing_om );
            }
        }
    }

    // Sort the resulting overmaps so that the closest ones are first.
    const point_abs_om center = project_to<coords::om>( p );
    std::sort( result.begin(), result.end(), [&center]( const overmap * lhs,
    const overmap * rhs ) {
        return trig_dist( center, lhs->pos() ) < trig_dist( center, rhs->pos() );
    } );

    return result;
}

std::vector<shared_ptr_fast<npc>> overmapbuffer::get_companion_mission_npcs( int range )
{
    std::vector<shared_ptr_fast<npc>> available;
    // TODO: this is an arbitrary radius, replace with something sane.
    for( const auto &guy : get_npcs_near_player( range ) ) {
        if( guy->has_companion_mission() ) {
            available.push_back( guy );
        }
    }
    return available;
}

std::vector<shared_ptr_fast<npc>> overmapbuffer::get_npcs_near( const tripoint_abs_sm &p,
                               int radius )
{
    std::vector<shared_ptr_fast<npc>> result;
    for( overmap *&it : get_overmaps_near( p.xy(), radius ) ) {
        auto temp = it->get_npcs( [&]( const npc & guy ) {
            // Global position of NPC, in submap coordinates
            const tripoint_abs_sm pos = guy.pos_abs_sm();
            return square_dist( p.xy(), pos.xy() ) <= radius;
        } );
        result.insert( result.end(), temp.begin(), temp.end() );
    }
    return result;
}

std::vector<shared_ptr_fast<npc>> overmapbuffer::get_npcs_near_omt( const tripoint_abs_omt &p,
                               int radius )
{
    std::vector<shared_ptr_fast<npc>> result;
    // The enclosing overmap query takes submaps, while both this API's
    // radius and its final NPC predicate use OMTs. Convert before enumeration
    // too, otherwise a near NPC across an overmap seam can be omitted.
    for( overmap *&it : get_overmaps_near( project_to<coords::sm>( p.xy() ),
                                         omt_to_sm_copy( radius ) ) ) {
        auto temp = it->get_npcs( [&]( const npc & guy ) {
            // Global position of NPC, in overmap terrain coordinates
            tripoint_abs_omt pos = guy.pos_abs_omt();
            return square_dist( p.xy(), pos.xy() ) <= radius;
        } );
        result.insert( result.end(), temp.begin(), temp.end() );
    }
    return result;
}

static radio_tower_reference create_radio_tower_reference( const overmap &om, radio_tower &t,
        const tripoint_abs_sm &center )
{
    // global submap coordinates, same as center is
    const point_abs_sm pos = project_combine( om.pos(), t.pos );
    const int strength = t.strength - rl_dist( tripoint_abs_sm( pos, 0 ), center );
    return radio_tower_reference{ &t, pos, strength };
}

radio_tower_reference overmapbuffer::find_radio_station( const int frequency )
{
    const tripoint_abs_sm center = get_player_character().pos_abs_sm();
    for( overmap *&om : get_overmaps_near( center, RADIO_MAX_STRENGTH ) ) {
        for( radio_tower &tower : om->radios ) {
            const radio_tower_reference rref = create_radio_tower_reference( *om, tower, center );
            if( rref.signal_strength > 0 && tower.frequency == frequency ) {
                return rref;
            }
        }
    }
    return radio_tower_reference{ nullptr, point_abs_sm(), 0 };
}

std::vector<radio_tower_reference> overmapbuffer::find_all_radio_stations()
{
    std::vector<radio_tower_reference> result;
    const tripoint_abs_sm center = get_player_character().pos_abs_sm();
    // perceived signal strength is distance (in submaps) - signal strength, so towers
    // further than RADIO_MAX_STRENGTH submaps away can never be received at all.
    const int radius = RADIO_MAX_STRENGTH;
    for( overmap *&om : get_overmaps_near( center, radius ) ) {
        for( radio_tower &tower : om->radios ) {
            const radio_tower_reference rref = create_radio_tower_reference( *om, tower, center );
            if( rref.signal_strength > 0 ) {
                result.push_back( rref );
            }
        }
    }
    return result;
}

std::vector<camp_reference> overmapbuffer::get_camps_near( const tripoint_abs_sm &location,
        int radius )
{
    std::vector<camp_reference> result;
    for( overmap *om : get_overmaps_near( location, radius ) ) {
        for( const std::pair<const point_abs_omt, basecamp> &camp : om->get_camps() ) {
            const tripoint_abs_omt camp_pt = camp.second.camp_omt_pos();
            const tripoint_abs_sm camp_sm = project_to<coords::sm>( camp_pt );
            const int distance = rl_dist( camp_sm, location );
            if( distance <= radius ) {
                //This is very ugly but camp.second is const and camps should be private and the overmap can't pass back a camp_reference as it would be a circular include
                result.push_back( camp_reference{ om->find_camp( camp_pt.xy() ).value(), camp_sm, distance } );
            }
        }
    }
    std::sort( result.begin(), result.end(), []( const camp_reference & lhs,
    const camp_reference & rhs ) {
        return lhs.get_distance_from_bounds() < rhs.get_distance_from_bounds();
    } );
    return result;
}

std::vector<shared_ptr_fast<npc>> overmapbuffer::get_overmap_npcs()
{
    std::vector<shared_ptr_fast<npc>> result;
    for( auto &om : overmaps ) {
        const overmap &overmap = *om.second;
        for( const auto &guy : overmap.npcs ) {
            result.push_back( guy );
        }
    }
    return result;
}

std::vector<city_reference> overmapbuffer::get_cities_near( const tripoint_abs_sm &location,
        int radius )
{
    std::vector<city_reference> result;

    for( overmap *om : get_overmaps_near( location, radius ) ) {
        result.reserve( result.size() + om->cities.size() );
        std::transform( om->cities.begin(), om->cities.end(), std::back_inserter( result ),
        [&]( city & element ) {
            const auto rel_pos_city = project_to<coords::sm>( element.pos );
            const tripoint_abs_sm abs_pos_city =
                tripoint_abs_sm( project_combine( om->pos(), rel_pos_city ), 0 );
            const int distance = rl_dist( abs_pos_city, location );

            return city_reference{ &element, abs_pos_city, distance };
        } );
    }

    std::sort( result.begin(), result.end(), []( const city_reference & lhs,
    const city_reference & rhs ) {
        return lhs.get_distance_from_bounds() < rhs.get_distance_from_bounds();
    } );

    return result;
}

city_reference overmapbuffer::closest_city( const tripoint_abs_sm &center )
{
    const auto cities = get_cities_near( center, omt_to_sm_copy( OMAPX ) );

    if( !cities.empty() ) {
        return cities.front();
    }

    return city_reference::invalid;
}

city_reference overmapbuffer::closest_known_city( const tripoint_abs_sm &center )
{
    const auto cities = get_cities_near( center, omt_to_sm_copy( OMAPX ) );
    const auto it = std::find_if( cities.begin(), cities.end(),
    [this]( const city_reference & elem ) {
        const tripoint_abs_omt p = project_to<coords::omt>( elem.abs_sm_pos );
        return seen_more_than( p, om_vision_level::outlines );
    } );

    if( it != cities.end() ) {
        return *it;
    }

    return city_reference::invalid;
}

void overmap_feature_grid::clear()
{
    grid_origin = point_abs_om::invalid;
    feature_grid.clear();
}

void overmap_feature_grid::set_grid_origin( const point_abs_om &p )
{
    grid_origin = p;
}

point_abs_om overmap_feature_grid::get_grid_origin() const
{
    return grid_origin;
}

std::vector<overmap_feature_grid_node>
overmap_feature_grid::find_grid_adjacent_features( const point_abs_om &generated_om_pos )
{
    const int c_separation = column_separation;
    const int r_separation = row_separation;

    //generate adjacent intersection points
    std::vector<overmap_feature_grid_node> adjacent_features;
    for( const point &cardinal : four_adjacent_offsets ) {
        const point_abs_om p( generated_om_pos.x() + cardinal.x * c_separation,
                              generated_om_pos.y() + cardinal.y * r_separation );
        if( !feature_point_exists( p ) ) {
            generate_feature_point( p );
        }
        adjacent_features.emplace_back( get_feature_point( p ) );
    }

    //store adjacencies in calling intersection point
    overmap_feature_grid_node this_feature = get_feature_point( generated_om_pos );
    const int adjacencies = four_adjacent_offsets.size();
    for( int i = 0; i < adjacencies; i++ ) {
        if( this_feature.get_adjacent_pos( i ).is_invalid() ) {
            this_feature.set_adjacent_pos( adjacent_features[i].get_grid_pos(), i );
        }
    }
    set_feature_point( generated_om_pos, this_feature );

    return adjacent_features;
}

void overmap_feature_grid::serialize( JsonOut &out ) const
{
    out.start_object();
    out.member( "overmap_highway_offset", grid_origin );
    out.member( "overmap_highway_intersections", feature_grid );
    out.end_object();
}
void overmap_feature_grid::deserialize( const JsonObject &obj )
{
    obj.read( "overmap_highway_offset", grid_origin );
    obj.read( "overmap_highway_intersections", feature_grid );
}

int overmapbuffer::get_unique_special_count( const overmap_special_id &id )
{
    return global_state.unique_special_count[id];
}

int overmapbuffer::get_overmap_count() const
{
    return global_state.overmap_count;
}

int overmapbuffer::get_major_river_count() const
{
    return global_state.major_river_count;
}

void overmapbuffer::inc_major_river_count()
{
    global_state.major_river_count++;
}

unique_special_deck_state &overmapbuffer::get_deck_state(
    const overmap_special_id &id, int successes, int deck_size )
{
    auto [it, inserted] = global_state.unique_special_decks.try_emplace( id );
    unique_special_deck_state &deck = it->second;
    // Reset if: new entry, constraints changed (mod update), or saved
    // state has invalid invariants (corrupt save, manual edit, etc.).
    if( inserted || deck.successes != successes || deck.deck_size != deck_size ||
        deck.cards_remain <= 0 || deck.successes_remain > deck.cards_remain ||
        deck.successes_remain > successes || deck.to_place < 0 ) {
        deck.successes = successes;
        deck.deck_size = deck_size;
        deck.successes_remain = successes;
        deck.cards_remain = deck_size;
        if( inserted ) {
            deck.to_place = 0;
        }
        // On constraint change, keep to_place -- those draws already happened.
    }
    return deck;
}

void overmapbuffer::consume_deck_placement( const overmap_special_id &id )
{
    auto it = global_state.unique_special_decks.find( id );
    if( it != global_state.unique_special_decks.end() && it->second.to_place > 0 ) {
        it->second.to_place--;
    }
}

bool overmap_feature_grid::feature_point_exists( const point_abs_om &intersection_om ) const
{
    return feature_grid.find( intersection_om.to_string_writable() ) !=
           feature_grid.end();
}

void overmap_feature_grid::generate_feature_point( const point_abs_om &generated_om_pos )
{
    if( !feature_point_exists( generated_om_pos ) ) {
        overmap_feature_grid_node new_intersection( generated_om_pos );
        generate_offset( new_intersection );
        add_msg_debug( debugmode::DF_HIGHWAY, "Generated intersection at overmap %s.",
                       new_intersection.get_offset_pos().to_string_writable() );
        feature_grid.insert( { generated_om_pos.to_string_writable(), new_intersection } );
    }
}

std::vector<point_abs_om> overmap_feature_grid::find_feature_point_bounds( const point_abs_om
        & generated_om_pos )
{
    const int c_separation = column_separation;
    const int r_separation = row_separation;

    const point_abs_om center = grid_origin;
    const point_rel_om diff = generated_om_pos - center;

    const double col_diff = diff.x() / static_cast<double>( c_separation );
    const double row_diff = diff.y() / static_cast<double>( r_separation );
    const int colsign = std::copysign( 1.0, col_diff );
    const int rowsign = std::copysign( 1.0, row_diff );
    const bool col_aligned = diff.x() % c_separation == 0;
    const bool row_aligned = diff.y() % r_separation == 0;
    const int col = static_cast<int>( col_diff ) + ( colsign == -1 && !col_aligned ? -1 : 0 );
    const int row = static_cast<int>( row_diff ) + ( rowsign == -1 && !row_aligned ? -1 : 0 );

    point_abs_om top_left( center.x() + col * c_separation, center.y() + row * r_separation );
    std::vector<point_abs_om> bounds = { top_left + point_rel_om( c_separation, r_separation ),
                                         top_left + point_rel_om( 0, r_separation ),
                                         top_left + point_rel_om( c_separation, 0 ),
                                         top_left
                                       };
    for( const point_abs_om &p : bounds ) {
        if( !feature_point_exists( p ) ) {
            generate_feature_point( p );
        }
    }
    return bounds;
}


std::string overmapbuffer::get_description_at( const tripoint_abs_sm &where, bool draw_origin )
{
    const oter_id oter = ter( project_to<coords::omt>( where ) );
    om_vision_level vision = seen( project_to<coords::omt>( where ) );
    nc_color ter_color = oter->get_color( vision );
    std::string ter_name = colorize( oter->get_name( vision ), ter_color );
    if( oter->blends_adjacent( vision ) ) {
        oter_vision::blended_omt blended = oter_vision::get_blended_omt_info(
                                               project_to<coords::omt>( where ), vision );
        ter_color = blended.color;
        ter_name = colorize( blended.name, ter_color );
    }

    if( where.z() != 0 ) {
        return ter_name;
    }

    const city_reference closest_cref = closest_known_city( where );

    if( !closest_cref ) {
        if( draw_origin ) {
            return ter_name + "\n" + get_origin( oter->get_type_id()->src );
        } else {
            return ter_name;
        }
    }

    const struct city &closest_city = *closest_cref.city;
    const std::string closest_city_name = colorize( closest_city.name, c_yellow );
    const direction dir = direction_from( closest_cref.abs_sm_pos, where );
    const std::string dir_name = colorize( direction_name( dir ), c_light_gray );

    const int sm_size = omt_to_sm_copy( closest_cref.city->size );
    const int sm_dist = closest_cref.distance;

    //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
    std::string format_string = pgettext( "terrain description", "%1$s %2$s from %3$s" );
    if( sm_dist <= 3 * sm_size / 4 ) {
        if( sm_size >= 16 ) {
            // The city is big enough to be split in districts.
            if( sm_dist <= sm_size / 4 ) {
                //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
                format_string = pgettext( "terrain description", "%1$s in central %3$s" );
            } else {
                //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
                format_string = pgettext( "terrain description", "%1$s in %2$s %3$s" );
            }
        } else {
            //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
            format_string = pgettext( "terrain description", "%1$s in %3$s" );
        }
    } else if( sm_dist <= sm_size ) {
        if( sm_size >= 8 ) {
            // The city is big enough to have outskirts.
            //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
            format_string = pgettext( "terrain description", "%1$s on the %2$s outskirts of %3$s" );
        } else {
            //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
            format_string = pgettext( "terrain description", "%1$s in %3$s" );
        }
    }

    if( draw_origin ) {
        format_string += "\n" + get_origin( oter->get_type_id()->src );
    }
    return string_format( format_string, ter_name, dir_name, closest_city_name );
}

void overmapbuffer::display_description_at( const tripoint_abs_sm &where, bool draw_origin )
{
    const oter_id oter = ter( project_to<coords::omt>( where ) );
    om_vision_level vision = seen( project_to<coords::omt>( where ) );
    nc_color ter_color = oter->get_color( vision );
    std::string ter_name = colorize( oter->get_name( vision ), ter_color );

    auto draw_origin_line = [&draw_origin, &oter]() {
        if( draw_origin ) {
            ImGui::NewLine();
            cataimgui::TextColoredParagraph( c_light_gray, get_origin( oter->get_type_id()->src ) );
        }
    };

    if( oter->blends_adjacent( vision ) ) {
        oter_vision::blended_omt blended = oter_vision::get_blended_omt_info(
                                               project_to<coords::omt>( where ), vision );
        ter_color = blended.color;
        ter_name = colorize( blended.name, ter_color );
    }

    if( where.z() != 0 ) {
        cataimgui::TextColoredParagraph( ter_color, ter_name );
        return;
    }

    const city_reference closest_cref = closest_known_city( where );

    if( !closest_cref ) {
        cataimgui::TextColoredParagraph( ter_color, ter_name );
        draw_origin_line();
        return;
    }

    const struct city &closest_city = *closest_cref.city;
    const std::string closest_city_name = colorize( closest_city.name, c_yellow );
    const direction dir = direction_from( closest_cref.abs_sm_pos, where );
    const std::string dir_name = colorize( direction_name( dir ), c_light_gray );

    const int sm_size = omt_to_sm_copy( closest_cref.city->size );
    const int sm_dist = closest_cref.distance;

    //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
    std::string format_string = pgettext( "terrain description", "%1$s %2$s from %3$s" );
    if( sm_dist <= 3 * sm_size / 4 ) {
        if( sm_size >= 16 ) {
            // The city is big enough to be split in districts.
            if( sm_dist <= sm_size / 4 ) {
                //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
                format_string = pgettext( "terrain description", "%1$s in central %3$s" );
            } else {
                //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
                format_string = pgettext( "terrain description", "%1$s in %2$s %3$s" );
            }
        } else {
            //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
            format_string = pgettext( "terrain description", "%1$s in %3$s" );
        }
    } else if( sm_dist <= sm_size ) {
        if( sm_size >= 8 ) {
            // The city is big enough to have outskirts.
            //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
            format_string = pgettext( "terrain description", "%1$s on the %2$s outskirts of %3$s" );
        } else {
            //~ First parameter is a terrain name, second parameter is a direction, and third parameter is a city name.
            format_string = pgettext( "terrain description", "%1$s in %3$s" );
        }
    }

    cataimgui::TextColoredParagraph( ter_color, string_format( format_string, ter_name, dir_name,
                                     closest_city_name ) );
    draw_origin_line();
}

void overmapbuffer::spawn_monster( const tripoint_abs_sm &p, bool spawn_nonlocal )
{
    point_abs_om omp;
    tripoint_om_sm current_submap_loc;
    std::tie( omp, current_submap_loc ) = project_remain<coords::om>( p );
    overmap &om = get( omp );
    std::vector<std::unordered_multimap<tripoint_abs_ms, horde_entity>*> monster_bucket =
        om.hordes.entity_group_at( current_submap_loc );
    if( monster_bucket.empty() ) {
        return;
    }
    map &here = get_map();

    struct queued_node {
        tripoint_abs_ms pos;
        horde_map::node_type node;
    };
    std::vector<queued_node> to_spawn;
    for( std::unordered_multimap<tripoint_abs_ms, horde_entity> *monster_tree : monster_bucket ) {
        for( auto it = monster_tree->begin(); it != monster_tree->end(); ) {
            auto cur = it++;
            tripoint_abs_ms pos = cur->first;
            to_spawn.push_back( queued_node{ pos, monster_tree->extract( cur ) } );
        }
    }
    om.hordes.clear_chunk( current_submap_loc );

    // Deterministic order, preserving bucket sequence as tie-break.
    std::stable_sort( to_spawn.begin(), to_spawn.end(),
    []( const queued_node & a, const queued_node & b ) {
        return a.pos < b.pos;
    } );

    for( queued_node &entry : to_spawn ) {
        if( entry.node.mapped().monster_data ) {
            const monster &payload = *entry.node.mapped().monster_data;
            migo_population::reconcile_payload( payload, migo_population::representation::abstract );
            if( migo_population::superseded( payload ) ) {
                continue;
            }
            if( !migo_population::can_transfer( payload, migo_population::representation::abstract ) ) {
                om.hordes.insert( std::move( entry.node ) );
                continue;
            }
        }
        const auto &native_type = entry.node.mapped().get_type()->id.str();
        if( ( native_type == "mon_zombie_rider" || native_type == "mon_writhing_stalker" ) &&
            !predator_activity_at( entry.node.mapped(), entry.pos ) ) {
            om.hordes.insert( std::move( entry.node ) );
            continue;
        }
        const tripoint_bub_ms local = here.get_bub( entry.pos );
        if( !spawn_nonlocal ) {
            cata_assert( here.inbounds( local ) );
        }
        monster *placed = nullptr;
        const std::string &type_id = entry.node.mapped().get_type()->id.str();
        const bool predator_transfer = type_id == "mon_writhing_stalker" ||
                                       type_id == "mon_zombie_rider" ||
                                       ( entry.node.mapped().monster_data &&
                                         entry.node.mapped().monster_data->has_handoff_identity() );
        // Placement failure must reinsert the exact extracted owner.  Prepare
        // a predator's lazy payload/position only in this disposable handoff
        // copy; ordinary hordes retain their long-standing path below.
        std::optional<horde_entity> prepared_predator;
        horde_entity *handoff = &entry.node.mapped();
        if( predator_transfer ) {
            prepared_predator.emplace( entry.node.mapped() );
            handoff = &*prepared_predator;
        }
        handoff->ensure_predator_payload( entry.pos );
        if( handoff->monster_data && handoff->monster_data->is_caol_predator() &&
            !predator_activity_for( *handoff->monster_data,
                                   predator_activation::representation::abstract, entry.pos ) ) {
            om.hordes.insert( std::move( entry.node ) );
            continue;
        }
        if( handoff->monster_data ) {
            handoff->synchronize_payload( entry.pos );
            if( handoff->monster_data->is_caol_predator() ) {
                ++handoff->monster_data->predator_state().handoff_epoch;
            }
            // A predator handoff is deliberately exact.  The generic
            // place-around fallback may cross a sealed or too-narrow route;
            // failure instead leaves this same abstract node in place.
            if( handoff->monster_data->has_handoff_identity() &&
                g->has_loaded_handoff_actor( handoff->monster_data->handoff_actor_id() ) ) {
                DebugLog( D_WARNING, D_GAME ) << "Refused duplicate local actor ownership.";
            } else {
                const shared_ptr_fast<monster> occupant = get_creature_tracker().find( entry.pos );
                // Forced placement keeps saved terrain behavior, but a real local
                // occupant cannot share its tracker slot. Search nearby instead;
                // if no tile is available the exact abstract node is reinserted.
                const bool force_center = !occupant || occupant->is_hallucination();
                placed = handoff->monster_data->has_handoff_identity() ?
                         g->place_critter_at( make_shared_fast<monster>( *handoff->monster_data ),
                                              local ) :
                         g->place_critter_around( make_shared_fast<monster>( *handoff->monster_data ),
                                                  local, 1, force_center );
            }
            // TODO: make sure entity data such as destination is synched
        } else {
            placed = g->place_critter_around( handoff->type_id->id, local, 1 );
        }
        if( placed && !migo_population::transfer( *placed,
                migo_population::representation::abstract, migo_population::representation::local ) ) {
            g->remove_zombie( *placed );
            placed = nullptr;
        }
        if( placed && placed->is_caol_predator() &&
            !transfer_predator_owner( *placed, predator_activation::representation::abstract, entry.pos,
                                     predator_activation::representation::local, placed->pos_abs() ) ) {
            g->remove_zombie( *placed );
            placed = nullptr;
        }
        if( placed ) {
            if( entry.node.mapped().monster_data ) {
                entry.node.mapped().monster_data->transfer_owned_items_to( *placed );
            }
            if( handoff->monster_data ) {
                // Reapply after spawn has cleared its explicit destination.
                handoff->synchronize_navigation( *placed );
            }
            if( placed->is_caol_predator() ) {
                predator_lifecycle_state &state = placed->predator_state();
                state.last_advanced_turn = to_turn<int>( calendar::turn );
            }
            placed->on_load();
        } else {
            om.hordes.insert( std::move( entry.node ) );
        }
    }
}

void overmapbuffer::spawn_mongroup( const tripoint_abs_sm &p, const mongroup_id &type, int count )
{
    point_abs_om omp;
    tripoint_om_sm submap_loc;
    std::tie( omp, submap_loc ) = project_remain<coords::om>( p );
    overmap &om = get( omp );
    om.spawn_mongroup( submap_loc, type, count );
}

bool overmapbuffer::despawn_monster( monster &critter )
{
    if( critter.is_caol_predator() ) {
        if( get_creature_tracker().find( critter.pos_abs() ).get() != &critter ) {
            return false;
        }
        critter.ensure_predator_state();
        if( !confirm_predator_position( critter, predator_activation::representation::local,
                                        critter.pos_abs() ) ) {
            return false;
        }
    }
    if( !migo_population::reconcile_payload( critter, migo_population::representation::local ) ) {
        return false;
    }
    tripoint_abs_om omp = project_to<coords::om>( critter.pos_abs() );
    overmap &om = get( omp.xy() );
    // Store the monster using coordinates local to the overmap

    if( critter.is_nemesis() ) {
        //if the monster is the 'hunted' trait's nemesis, it becomes an overmap horde
        om.place_nemesis( critter.pos_abs_omt() );
        return true;
    } else {
        // Prepare a handoff copy first.  The local owner is untouched until
        // the abstract bucket accepts that exact snapshot.
        monster snapshot( critter );
        snapshot.on_unload();
        const std::optional<std::unordered_multimap<tripoint_abs_ms, horde_entity>::iterator> inserted =
            om.hordes.spawn_entity( critter.pos_abs(), snapshot, true );
        if( inserted && !migo_population::transfer( *( *inserted )->second.monster_data,
                migo_population::representation::local, migo_population::representation::abstract ) ) {
            point_abs_om ignored;
            tripoint_om_ms local;
            std::tie( ignored, local ) = project_remain<coords::om>( critter.pos_abs() );
            om.hordes.erase( om.hordes.find( local, &( *inserted )->second ) );
            return false;
        }
        if( inserted && ( *inserted )->second.monster_data->is_caol_predator() ) {
            predator_lifecycle_state &state = ( *inserted )->second.monster_data->predator_state();
            ++state.handoff_epoch;
            if( !transfer_predator_owner( *( *inserted )->second.monster_data,
                                         predator_activation::representation::local, critter.pos_abs(),
                                         predator_activation::representation::abstract, critter.pos_abs() ) ) {
                point_abs_om ignored;
                tripoint_om_ms local;
                std::tie( ignored, local ) = project_remain<coords::om>( critter.pos_abs() );
                om.hordes.erase( om.hordes.find( local, &( *inserted )->second ) );
                return false;
            }
            state.last_advanced_turn = to_turn<int>( calendar::turn );
        }
        if( inserted ) {
            critter.transfer_owned_items_to( *( *inserted )->second.monster_data );
            if( migo_tower::owns_intent( *( *inserted )->second.monster_data,
                                       migo_population::representation::abstract ) ) {
                // Classification preceded the lease commit. Reconcile only
                // the accepted native owner, after the last iterator use.
                om.hordes.refresh_entity_bucket( critter.pos_abs(), &( *inserted )->second );
            }
        }
        return inserted.has_value();
    }
}

horde_entity *overmapbuffer::entity_at( const tripoint_abs_ms &p )
{
    point_abs_om omp;
    tripoint_om_ms oms;
    std::tie( omp, oms ) = project_remain<coords::om>( p );
    overmap &om = get( omp );
    return om.entity_at( oms );
}

std::vector<std::unordered_multimap<tripoint_abs_ms, horde_entity>*> overmapbuffer::hordes_at(
    const tripoint_abs_omt &p, int filter )
{
    point_abs_om omp;
    tripoint_om_omt omt;
    std::tie( omp, omt ) = project_remain<coords::om>( p );
    overmap &om = get( omp );
    return om.hordes_at( omt, filter );
}

horde_entity &overmapbuffer::spawn_monster( const tripoint_abs_ms &p, mtype_id id )
{
    // Get the overmap coordinates and get the overmap, sm is now local to that overmap
    point_abs_om omp;
    tripoint_om_sm sm;
    std::tie( omp, sm ) = project_remain<coords::om>( project_to<coords::sm>( p ) );
    overmap &om = get( omp );
    return om.spawn_monster( p, id );
}

overmapbuffer::t_notes_vector overmapbuffer::get_notes( int z, std::string_view pattern )
{
    t_notes_vector result;
    for( auto &it : overmaps ) {
        const overmap &om = *it.second;
        for( int i = 0; i < OMAPX; i++ ) {
            for( int j = 0; j < OMAPY; j++ ) {
                tripoint_om_omt p( i, j, z );
                const std::string &note = om.note( p );
                if( note.empty() ) {
                    continue;
                }
                if( !lcmatch( note, pattern ) ) {
                    // pattern not found in note text
                    continue;
                }
                result.emplace_back(
                    project_combine( om.pos(), p.xy() ),
                    om.note( p )
                );
            }
        }
    }
    return result;
}

overmapbuffer::t_extras_vector overmapbuffer::get_extras( int z, std::string_view pattern )
{
    overmapbuffer::t_extras_vector result;
    for( auto &it : overmaps ) {
        const overmap &om = *it.second;
        for( int i = 0; i < OMAPX; i++ ) {
            for( int j = 0; j < OMAPY; j++ ) {
                tripoint_om_omt p( i, j, z );
                const map_extra_id &extra = om.extra( p );
                if( extra.is_null() ) {
                    continue;
                }
                const std::string &extra_text = extra.c_str();
                if( !lcmatch( extra_text, pattern ) ) {
                    // pattern not found in note text
                    continue;
                }
                result.emplace_back(
                    project_combine( om.pos(), p.xy() ),
                    om.extra( p )
                );
            }
        }
    }
    return result;
}

bool overmapbuffer::is_safe( const tripoint_abs_omt &p )
{
    for( mongroup *&mongrp : monsters_at( p ) ) {
        if( !mongrp->is_safe() ) {
            return false;
        }
    }
    return true;
}

bool overmapbuffer::is_in_city( const tripoint_abs_omt &p )
{
    point_abs_om overmap_pos;
    tripoint_om_omt potential_city_tile;
    std::tie( overmap_pos, potential_city_tile ) = project_remain<coords::om>( p );
    overmap &target_overmap = get( overmap_pos );
    return target_overmap.is_in_city( potential_city_tile );
}

std::optional<std::vector<tripoint_abs_omt>> overmapbuffer::place_special(
            const overmap_special &special, const tripoint_abs_omt &origin, om_direction::type dir,
            const bool must_be_unexplored, const bool force )
{
    const overmap_with_local_coords om_loc = get_om_global( origin );

    // Only place this special if we can actually place it per its criteria, or we're forcing
    // the placement, which is mostly a debug behavior, since a forced placement may not function
    // correctly (e.g. won't check correct underlying terrain).

    if( om_loc.om->can_place_special(
            special, om_loc.local, dir, must_be_unexplored ) || force ) {
        // Get the closest city that is within the overmap because
        // all of the overmap generation functions only function within
        // the single overmap. If future generation is hoisted up to the
        // buffer to spawn overmaps, then this can also be changed accordingly.
        const city c = om_loc.om->get_nearest_city( om_loc.local );
        std::vector<tripoint_abs_omt> result;
        for( const tripoint_om_omt &p : om_loc.om->place_special(
                 special, om_loc.local, dir, c, must_be_unexplored, force ) ) {
            result.push_back( project_combine( om_loc.om->pos(), p ) );
        }
        return result;
    }
    return std::nullopt;
}

bool overmapbuffer::place_special( const overmap_special_id &special_id,
                                   const tripoint_abs_omt &center, int radius )
{
    const int rad = radius ? radius : default_search_range;

    // First find the requested special. If it doesn't exist, we're done here.
    bool found = false;
    overmap_special special;
    for( const overmap_special &elem : overmap_specials::get_all() ) {
        if( elem.id == special_id ) {
            special = elem;
            found = true;
            break;
        }
    }
    if( !found ) {
        return false;
    }

    // Force our special to occur just once when we're spawning it here.
    special.force_one_occurrence();

    // If our longest side is greater than the OMSPEC_FREQ, just use that instead.
    const int longest_side = std::min( special.longest_side(), OMSPEC_FREQ );

    // Predefine our sectors to search in.
    om_special_sectors sectors = get_sectors( longest_side );

    // Get all of the overmaps within the defined radius of the center.
    for( overmap * const &om : get_overmaps_near(
             project_to<coords::sm>( center ), omt_to_sm_copy( rad ) ) ) {

        // Build an overmap_special_batch for the special on this overmap.
        std::vector<const overmap_special *> specials;
        specials.push_back( &special );
        overmap_special_batch batch( om->pos(), specials );

        // Filter the sectors to those which are in range of our center point, so
        // that we don't end up creating specials in areas that are outside of our radius,
        // since the whole point is to create a special that is within the parameters.
        std::vector<point_om_omt> sector_points_in_range;
        std::copy_if( sectors.sectors.begin(), sectors.sectors.end(),
        std::back_inserter( sector_points_in_range ), [&]( point_om_omt & p ) {
            const point_abs_omt global_sector_point = project_combine( om->pos(), p );
            // We'll include this sector if it's within our radius. We reduce the radius by
            // the length of the longest side of our special so that we don't end up in a
            // scenario where one overmap terrain of the special is within the radius but the
            // rest of it is outside the radius (due to size, rotation, etc), which would
            // then result in us placing the special but then not finding it later if we
            // search using the same radius value we used in placing it.
            return square_dist( global_sector_point, center.xy() ) <= rad - longest_side;
        } );
        om_special_sectors sectors_in_range {sector_points_in_range, sectors.sector_width};

        // Attempt to place the specials using our batch and sectors. We
        // require they be placed in unexplored terrain right now.
        om->place_specials_pass( batch, sectors_in_range, true, true, nullptr );

        // The place special pass will erase specials that have reached their
        // maximum number of instances so first check if its been erased.
        if( batch.empty() ) {
            return true;
        }

        // Hasn't been erased, so lets check placement counts.
        for( const overmap_special_placement &special_placement : batch ) {
            if( special_placement.instances_placed > 0 ) {
                // It was placed, lets get outta here.
                return true;
            }
        }
    }

    // If we got this far, we've failed to make the placement.
    return false;
}
