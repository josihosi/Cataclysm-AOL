#include "radio_meeting.h"
#include "npc_promises.h"

#include "radio_meeting_handoff.h"
#include "radio_meeting_travel.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "avatar.h"
#include "bandit_live_world.h"
#include "calendar.h"
#include "cata_scope_helpers.h"
#include "dialogue_chatbin.h"
#include "effect.h"
#include "game.h"
#include "game_constants.h"
#include "global_vars.h"
#include "horde_entity.h"
#include "item.h"
#include "item_factory.h"
#include "item_location.h"
#include "json.h"
#include "line.h"
#include "map.h"
#include "map_scale_constants.h"
#include "mapbuffer.h"
#include "messages.h"
#include "math_parser_diag_value.h"
#include "mission.h"
#include "monster.h"
#include "mtype.h"
#include "npc.h"
#include "npctalk.h"
#include "npctrade.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "physical_navigation.h"
#include "point.h"
#include "radio_contacts.h"
#include "radio_memory.h"
#include "rng.h"
#include "scout_observation.h"
#include "semantic_surface.h"
#include "simple_pathfinding.h"
#include "spoken_quantity.h"
#include "string_formatter.h"
#include "translation.h"
#include "translations.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "veh_type.h"
#include "vitamin.h"
#include "vpart_position.h"
#include "weather_gen.h"

namespace
{
const mission_type_id mission_radio_meeting( "MISSION_RADIO_MEETING" );
const itype_id clean_water( "water_clean" );
const itype_id spring_water( "water_spring" );
const itype_id mineral_water( "water_mineral" );
const itype_id pemmican( "pemmican" );
const itype_id pemmican_veggy( "pemmican_veggy" );
const itype_id pemmican_meat( "pemmican_meat" );

const std::string order_mission = "radio_meeting_travel_mission";
const std::string order_origin = "radio_meeting_travel_origin";
const std::string order_waiting_tile = "radio_meeting_travel_tile";
const std::string order_arrival_deadline = "radio_meeting_arrival_deadline";
const std::string order_deadline = "radio_meeting_travel_departure";
const std::string order_returning = "radio_meeting_travel_returning";
const std::string camp_order = "radio_meeting_camp_mission";
const std::string camp_regroup = "radio_meeting_regroup_mission";
const std::string camp_hail = "radio_meeting_hail_mission";
const std::string cover_origin = "radio_meeting_cover_origin";
const std::string cover_faction = "radio_meeting_cover_faction";
const std::string cover_topic = "radio_meeting_cover_topic";
const std::string arrival_vehicle = "radio_meeting_arrival_vehicle";
const std::string arrival_position = "radio_meeting_arrival_position";
constexpr int hiding_radius = 3;
constexpr int preferred_hiding_distance = 2;
// Zombies just across the edge of an overmap tile can reach the same approach.
constexpr int crowd_edge_distance = 6;
// A nearby monster can leave obvious signs even when not in direct sight.
constexpr int meetup_sign_radius = 1;
const species_id meetup_spider_species( "SPIDER" );
// Four road tiles' worth of travel cost per city tile. City destinations and
// necessary crossings are still reachable.
constexpr int radio_city_penalty = 96;
constexpr time_duration travel_window = 6_hours;
constexpr time_duration meeting_wait = 2_hours;

using omt_set = std::unordered_set<tripoint_abs_omt>;

enum class route_policy { ordinary, outbound_camp, proposal };

bool surface_city_tile( const tripoint_abs_omt &tile )
{
    if( tile.z() != 0 ) {
        return false;
    }
    const auto region = overmap_buffer.get_existing_om_global( tile );
    return region.om && region.om->is_in_city( region.local );
}

struct local_camp_threats {
    omt_set occupied;
    omt_set approaches;
};

local_camp_threats read_local_camp_threats( const npc &who )
{
    local_camp_threats result;
    const map &here = get_map();
    if( !who.is_active() || who.is_dead_state() || who.in_sleep_state() || who.is_blind() ||
        who.has_effect( efftype_id( "no_sight" ) ) || who.has_effect( efftype_id( "narcosis" ) ) ||
        !here.inbounds( who.pos_abs() ) ) {
        return result;
    }

    std::unordered_map<tripoint_abs_omt, int> occupants;
    std::unordered_map<tripoint_abs_omt, int> nearby;
    for( const monster &critter : g->all_monsters() ) {
        if( critter.is_dead_state() || critter.is_hallucination() ||
            critter.attitude_to( who ) != Creature::Attitude::HOSTILE ||
            !scout_observation::sees_loaded_creature( who, critter, here ) ) {
            continue;
        }
        const tripoint_abs_ms pos = critter.pos_abs();
        if( ++occupants[critter.pos_abs_omt()] == HORDE_VISIBILITY_SIZE ) {
            result.occupied.insert( critter.pos_abs_omt() );
        }
        const tripoint_abs_omt northwest = project_to<coords::omt>(
                pos + point( -crowd_edge_distance, -crowd_edge_distance ) );
        const tripoint_abs_omt southeast = project_to<coords::omt>(
                pos + point( crowd_edge_distance, crowd_edge_distance ) );
        for( int y = northwest.y(); y <= southeast.y(); ++y ) {
            for( int x = northwest.x(); x <= southeast.x(); ++x ) {
                const tripoint_abs_omt tile( x, y, pos.z() );
                if( ++nearby[tile] == HORDE_VISIBILITY_SIZE ) {
                    result.approaches.insert( tile );
                }
            }
        }
    }
    return result;
}

bool likely_web_ambusher( const mtype &type )
{
    // An adult giant web spider waits for ensnared prey, so it need not show
    // HOSTILE attitude to an untrapped human to make its territory dangerous.
    return type.in_species( meetup_spider_species ) && type.has_flag( mon_flag_WEBWALK ) &&
           type.agro >= 10 && type.morale >= 0;
}

enum class meetup_monster_danger {
    none,
    advisory,
    severe
};

// TODO: Share monster classification with smoke and light scouts after signal playtests.
// Keep the long watch's veto on occupied hostile tiles. A brief ambush can tolerate
// an ordinary hostile when the crew has no safer option.
meetup_monster_danger meetup_danger( const mtype &type, bool hostile )
{
    // Match the "Extremely dangerous" tier in mtype::get_difficulty_description().
    if( likely_web_ambusher( type ) || ( hostile && type.get_total_difficulty() >= 30 ) ) {
        return meetup_monster_danger::severe;
    }
    return hostile ? meetup_monster_danger::advisory : meetup_monster_danger::none;
}

meetup_monster_danger classify_meetup_monster( const monster &body, const npc &who )
{
    if( body.is_dead_state() || body.is_hallucination() || body.friendly != 0 ) {
        return meetup_monster_danger::none;
    }
    return meetup_danger( *body.type, body.attitude_to( who ) == Creature::Attitude::HOSTILE );
}

meetup_monster_danger classify_meetup_monster( const horde_entity &entity, const npc &who )
{
    if( entity.monster_data ) {
        return classify_meetup_monster( *entity.monster_data, who );
    }
    // Lightweight records only know the type. Don't materialize them to learn more.
    const mtype *type = entity.get_type();
    if( !type ) {
        return meetup_monster_danger::none;
    }
    return meetup_danger( *type, type->aggro_character && type->agro >= 10 && type->morale >= 0 );
}

struct meetup_monster_signs {
    omt_set severe;
    std::unordered_map<tripoint_abs_omt, std::size_t> advisory;

    void add( const tripoint_abs_omt &where, meetup_monster_danger danger ) {
        if( danger == meetup_monster_danger::severe ) {
            severe.insert( where );
        } else if( danger == meetup_monster_danger::advisory ) {
            ++advisory[where];
        }
    }

    std::size_t danger_at( const tripoint_abs_omt &where ) const {
        const auto it = advisory.find( where );
        return it == advisory.end() ? 0 : it->second;
    }
};

meetup_monster_signs nearby_meetup_monsters( const npc &who )
{
    meetup_monster_signs signs;
    const tripoint_abs_omt origin = who.pos_abs_omt();
    if( origin.is_invalid() ) {
        return signs;
    }
    for( const monster &body : g->all_monsters() ) {
        const tripoint_abs_omt where = body.pos_abs_omt();
        if( where.z() == origin.z() && square_dist( where.xy(), origin.xy() ) <= meetup_sign_radius ) {
            signs.add( where, classify_meetup_monster( body, who ) );
        }
    }
    // Read resident native buckets only: no disk load, generation, or LOS.
    for( int y = -meetup_sign_radius; y <= meetup_sign_radius; ++y ) {
        for( int x = -meetup_sign_radius; x <= meetup_sign_radius; ++x ) {
            const tripoint_abs_omt where = origin + point( x, y );
            const auto location = project_remain<coords::om>( where );
            overmap *owner = overmap_buffer.find_loaded_overmap( location.quotient_tripoint.xy() );
            if( !owner ) {
                continue;
            }
            constexpr int all_buckets = horde_map_flavors::active | horde_map_flavors::idle |
                                        horde_map_flavors::dormant | horde_map_flavors::immobile;
            const tripoint_om_omt local( location.remainder, where.z() );
            for( const auto *bucket : owner->hordes_at( local, all_buckets ) ) {
                for( const auto &entry : *bucket ) {
                    signs.add( where, classify_meetup_monster( entry.second, who ) );
                }
            }
        }
    }
    return signs;
}

void remember_meeting_event( const mission &quest, const std::string &text )
{
    const auto &sites = overmap_buffer.global_state.bandit_live_world.sites;
    const auto camp = std::find_if( sites.begin(), sites.end(), [&]( const auto & site ) {
        return site.queued_radio_mission_uid == quest.get_id() ||
               ( site.radio_outing && site.radio_outing->mission_uid == quest.get_id() );
    } );
    radio_contacts::human_contact contact{ radio_contacts::human_role::traveler, quest.get_npc_id(), {} };
    if( camp != sites.end() ) {
        contact.role = camp->profile == bandit_live_world::hostile_site_profile::cannibal_camp ?
                       radio_contacts::human_role::cannibal : radio_contacts::human_role::bandit;
        contact.site_id = camp->site_id;
    }
    for( bool local : { true, false } ) {
        radio_memory::append_meeting_event(
            radio_memory::key_for( contact, quest.get_assigned_player_id(), local ), text );
    }
}

tripoint_abs_omt order_position( const Character &who, const std::string &key )
{
    const auto value = who.maybe_get_value( key );
    return value && value->is_tripoint() ? project_to<coords::omt>( value->tripoint() ) :
           tripoint_abs_omt::invalid;
}

mission *owned_traveler_mission( const npc &who )
{
    const auto uid = who.maybe_get_value( order_mission );
    if( !uid || !uid->is_dbl() ) {
        return nullptr;
    }
    mission *quest = mission::find( static_cast<int>( uid->dbl() ), true );
    return quest && quest->get_npc_id() == who.getID() && quest->in_progress() &&
           quest->get_radio_meeting() ? quest : nullptr;
}

int traveler_sight_points( const npc &who, route_policy policy = route_policy::ordinary )
{
    if( who.is_active() ) {
        return -1;
    }
    if( policy == route_policy::proposal ) {
        // Sampling remote weather for sight normally advances the wind and game RNG.
        restore_on_out_of_scope restore_rng( rng_get_engine() );
        restore_on_out_of_scope restore_wind( weather_generator::current_winddir );
        return scout_observation::overmap_sight_points( who );
    }
    return scout_observation::overmap_sight_points( who );
}

bool traveler_avoids( const npc &who, const tripoint_abs_omt &tile, int sight_points )
{
    return !overmap_buffer.is_safe( tile ) ||
           ( sight_points >= 0 && scout_observation::sees_overmap_horde( who, tile, sight_points ) );
}

bool resident_floor( const tripoint_abs_omt &tile )
{
    const tripoint_abs_sm corner = project_to<coords::sm>( tile );
    return MAPBUFFER.lookup_submap_cached( corner ) &&
           MAPBUFFER.lookup_submap_cached( corner + point::east ) &&
           MAPBUFFER.lookup_submap_cached( corner + point::south ) &&
           MAPBUFFER.lookup_submap_cached( corner + point::south_east );
}

std::vector<tripoint_abs_omt> floor_leg( const npc &who, const tripoint_abs_omt &from, int z,
        route_policy policy )
{
    std::vector<tripoint_abs_omt> leg{ from };
    while( leg.back().z() != z ) {
        const tripoint_abs_omt current = leg.back();
        const tripoint_abs_omt next( current.xy(), current.z() + ( z > current.z() ? 1 : -1 ) );
        // Confirmation can generate missing stairs. Leave that step undecided in the
        // preview, but still require a viable ground route within the travel budget.
        if( ( policy != route_policy::proposal || ( resident_floor( current ) && resident_floor( next ) ) ) &&
            !physical_navigation::npc_can_change_floor( who, current, next ) ) {
            return {};
        }
        leg.push_back( next );
    }
    return leg;
}

std::vector<tripoint_abs_omt> safe_radio_route( const npc &who, const tripoint_abs_omt &source,
        const tripoint_abs_omt &destination, int sight_points, const omt_set *local = nullptr,
        route_policy policy = route_policy::ordinary )
{
    const auto avoid = [&]( const tripoint_abs_omt &tile ) {
        return tile != source && ( ( local && local->count( tile ) ) ||
                                   traveler_avoids( who, tile, sight_points ) );
    };
    auto params = overmap_path_params::for_npc();
    params.loaded_overmaps_only = policy == route_policy::proposal;
    const auto coarse_route = [&]( const tripoint_abs_omt &from, const tripoint_abs_omt &to ) {
        if( policy == route_policy::outbound_camp ) {
            auto bypass = overmap_buffer.get_travel_path( from, to, params,
                          {}, avoid, radio_city_penalty ).points;
            if( !bypass.empty() && bypass.size() <= radio_contacts::radio_range_omt + 1 ) {
                return bypass;
            }
        }
        return overmap_buffer.get_travel_path( from, to, params, {}, avoid ).points;
    };
    auto route = coarse_route( source, destination );
    if( !route.empty() || source.is_invalid() || destination.is_invalid() ||
        ( source.z() == 0 && destination.z() == 0 ) ) {
        return route;
    }
    if( source.xy() == destination.xy() ) {
        const auto direct = floor_leg( who, source, destination.z(), policy );
        if( !direct.empty() ) {
            return { direct.rbegin(), direct.rend() };
        }
    }
    const auto departure = floor_leg( who, source, 0, policy );
    auto arrival = floor_leg( who, destination, 0, policy );
    if( departure.empty() || arrival.empty() ) {
        return {};
    }
    const auto ground_route = departure.back() == arrival.back() ?
                              std::vector<tripoint_abs_omt>{ arrival.back() } :
                              coarse_route( departure.back(), arrival.back() );
    if( ground_route.empty() ) {
        return {};
    }
    arrival.insert( arrival.end(), std::next( ground_route.begin() ), ground_route.end() );
    arrival.insert( arrival.end(), std::next( departure.rbegin() ), departure.rend() );
    return arrival;
}

tripoint_abs_omt camp_split_tile( const tripoint_abs_omt &source, const tripoint_abs_omt &meeting,
                                 const std::vector<tripoint_abs_omt> &route )
{
    for( const tripoint_abs_omt &tile : route ) {
        if( tile.z() == 0 && square_dist( meeting.xy(), tile.xy() ) == preferred_hiding_distance ) {
            return tile;
        }
    }
    return source;
}

struct meeting_route {
    tripoint_abs_omt waiting_tile = tripoint_abs_omt::invalid;
    std::vector<tripoint_abs_omt> steps;
    bool too_far = false;
};

meeting_route plan_meeting_route( const npc &speaker, const tripoint_abs_omt &source,
                                  const tripoint_abs_omt &landmark, bool traveler, route_policy policy,
                                  const meetup_monster_signs &signs )
{
    meeting_route plan;
    const int sight_points = traveler ? traveler_sight_points( speaker, policy ) : -1;
    const omt_set &danger = signs.severe;
    const auto try_waiting_tile = [&]( const tripoint_abs_omt &point ) {
        if( ( policy == route_policy::proposal &&
              !overmap_buffer.find_loaded_overmap( project_to<coords::om>( point ).xy() ) ) ||
            !overmap_buffer.is_safe( point ) || danger.count( point ) != 0 ) {
            return false;
        }
        if( source != point ) {
            plan.steps = safe_radio_route( speaker, source, point, sight_points, &danger, policy );
            if( plan.steps.empty() ) {
                return false;
            }
            // The native path includes its source tile as well as every step.
            if( plan.steps.size() > radio_contacts::radio_range_omt + 1 ) {
                plan.too_far = true;
                plan.steps.clear();
                return false;
            }
        }
        plan.waiting_tile = point;
        return true;
    };
    const bool landmark_usable = try_waiting_tile( landmark );
    const std::size_t landmark_danger = signs.danger_at( landmark );
    if( ( landmark_usable && landmark_danger == 0 ) || plan.too_far ) {
        return plan;
    }

    std::vector<tripoint_abs_omt> alternatives;
    for( const tripoint &offset : eight_horizontal_neighbors ) {
        const tripoint_abs_omt point = landmark + offset;
        if( !landmark_usable || signs.danger_at( point ) < landmark_danger ) {
            alternatives.push_back( point );
        }
    }
    std::stable_sort( alternatives.begin(), alternatives.end(), [&]( const tripoint_abs_omt & lhs,
    const tripoint_abs_omt & rhs ) {
        return signs.danger_at( lhs ) < signs.danger_at( rhs );
    } );
    meeting_route fallback = plan;
    for( const tripoint_abs_omt &point : alternatives ) {
        plan = meeting_route{};
        if( try_waiting_tile( point ) ) {
            return plan;
        }
        // Keep the original route result (including a distance-limit failure).
        if( !landmark_usable ) {
            fallback.too_far = fallback.too_far || plan.too_far;
        }
    }
    return fallback;
}

std::vector<tripoint_abs_omt> safe_traveler_route( const npc &who,
        const tripoint_abs_omt &destination, int sight_points )
{
    return safe_radio_route( who, who.pos_abs_omt(), destination, sight_points );
}

void load_radio_floor_geometry( const tripoint_abs_omt &tile )
{
    if( tile.z() == 0 ) {
        return;
    }
    for( int z = std::min( 0, tile.z() ); z <= std::max( 0, tile.z() ); ++z ) {
        physical_navigation::load_npc_floor_geometry( tripoint_abs_omt( tile.xy(), z ) );
    }
}

void release_traveler( npc &who )
{
    const tripoint_abs_omt tile = order_position( who, order_waiting_tile );
    const tripoint_abs_omt origin = order_position( who, order_origin );
    const auto guard = who.get_guard_post();
    const bool holding_for_meeting = who.maybe_get_value( order_deadline ) &&
                                     !who.maybe_get_value( order_returning ) &&
                                     !who.has_omt_destination() && guard &&
                                     project_to<coords::omt>( *guard ) == tile;
    const bool owns_movement = ( who.has_omt_destination() &&
                                 ( who.goal == tile || who.goal == origin ) ) || holding_for_meeting ||
                               ( who.maybe_get_value( order_arrival_deadline ) &&
                                 !who.has_omt_destination() && guard && *guard == who.pos_abs() );
    who.remove_value( order_mission );
    who.remove_value( order_origin );
    who.remove_value( order_waiting_tile );
    who.remove_value( order_arrival_deadline );
    who.remove_value( order_deadline );
    who.remove_value( order_returning );
    if( owns_movement && !who.is_player_ally() ) {
        who.goal = npc::no_goal_point;
        who.omt_path.clear();
        who.path.clear();
        who.guard_pos.reset();
        who.clear_ai_guard_pos();
        who.set_mission( NPC_MISSION_NULL );
    }
}

void route_traveler( npc &who, const tripoint_abs_omt &destination,
                     std::vector<tripoint_abs_omt> route )
{
    // A lookout can receive a new route before reaching the regrouping
    // post. Once the post is gone the old guard goal can never complete.
    if( who.get_committed_goal() == "return_to_guard_pos" && radio_meeting::has_camp_order( who ) ) {
        who.clear_committed_goal();
    }
    who.goal = destination;
    who.omt_path = std::move( route );
    who.guard_pos.reset();
    if( radio_meeting::has_traveler_order( who ) || radio_meeting::has_camp_order( who ) ) {
        who.path.clear();
        who.clear_ai_guard_pos();
    }
    who.set_mission( NPC_MISSION_TRAVELLING );
}

void hold_camp_member( npc &who )
{
    who.goal = npc::no_goal_point;
    who.omt_path.clear();
    who.path.clear();
    who.set_guard_pos( who.pos_abs() );
    who.clear_ai_guard_pos();
    who.set_mission( NPC_MISSION_GUARD );
}

bool follows_safe_radio_route( const npc &who, const tripoint_abs_omt &target, int sight_points,
                               const omt_set *local = nullptr )
{
    const tripoint_abs_omt current = who.pos_abs_omt();
    if( current == target ) {
        return true;
    }
    const auto next = std::find_if( who.omt_path.rbegin(), who.omt_path.rend(),
    [&current]( const tripoint_abs_omt &tile ) {
        return tile != current;
    } );
    return who.goal == target && next != who.omt_path.rend() && square_dist( *next, current ) == 1 &&
           ( !local || local->count( *next ) == 0 ) && !traveler_avoids( who, *next, sight_points );
}

using camp_members = std::vector<npc *>;
using camp_routes = std::vector<std::vector<tripoint_abs_omt>>;

std::optional<camp_routes> plan_camp_routes( const camp_members &actors,
        const tripoint_abs_omt &destination, const std::optional<tripoint_abs_omt> &from = std::nullopt,
        route_policy policy = route_policy::outbound_camp )
{
    camp_routes routes;
    for( const npc *who : actors ) {
        const tripoint_abs_omt origin = from.value_or( who->pos_abs_omt() );
        const omt_set danger = nearby_meetup_monsters( *who ).severe;
        if( danger.count( destination ) != 0 ) {
            return std::nullopt;
        }
        if( origin == destination ) {
            routes.emplace_back();
            continue;
        }
        const int sight = scout_observation::overmap_sight_points( *who );
        auto route = safe_radio_route( *who, origin, destination, sight, &danger, policy );
        if( route.empty() ) {
            return std::nullopt;
        }
        routes.push_back( std::move( route ) );
    }
    return routes;
}

void send_camp_members( const camp_members &actors, const tripoint_abs_omt &destination,
                        camp_routes routes )
{
    for( size_t i = 0; i < actors.size(); ++i ) {
        npc &who = *actors[i];
        if( who.pos_abs_omt() == destination ) {
            hold_camp_member( who );
        } else {
            route_traveler( who, destination, std::move( routes[i] ) );
        }
    }
}

bool service_camp_route( npc &who, const tripoint_abs_omt &target,
                         const omt_set *local = nullptr, route_policy policy = route_policy::ordinary )
{
    const int sight = scout_observation::overmap_sight_points( who );
    if( follows_safe_radio_route( who, target, sight, local ) ) {
        return true;
    }
    auto route = safe_radio_route( who, who.pos_abs_omt(), target, sight, local, policy );
    if( !route.empty() ) {
        route_traveler( who, target, std::move( route ) );
        return true;
    }
    hold_camp_member( who );
    return false;
}

bool service_outbound_camp_route( npc &who, const tripoint_abs_omt &target,
                                  bool *warned = nullptr )
{
    local_camp_threats threats = read_local_camp_threats( who );
    meetup_monster_signs signs = nearby_meetup_monsters( who );
    if( warned && signs.danger_at( target ) > 0 ) {
        *warned = true;
    }
    if( signs.severe.count( target ) != 0 ) {
        hold_camp_member( who );
        return false;
    }
    threats.approaches.merge( signs.severe );
    return service_camp_route( who, target, &threats.approaches, route_policy::outbound_camp );
}

bool matches_mission_value( const npc &who, const std::string &key, int uid )
{
    const auto value = who.maybe_get_value( key );
    return value && value->is_dbl() && value->dbl() == uid;
}

bool camp_horde_observed( const camp_members &actors, const tripoint_abs_omt &tile,
                         const omt_set &local_hordes )
{
    if( local_hordes.count( tile ) ) {
        return true;
    }
    return std::any_of( actors.begin(), actors.end(), [&]( const npc * who ) {
        return scout_observation::sees_overmap_horde( *who, tile,
                scout_observation::overmap_sight_points( *who ) );
    } );
}

omt_set occupied_camp_horde_tiles( const camp_members &actors )
{
    omt_set occupied;
    for( const npc *who : actors ) {
        local_camp_threats threats = read_local_camp_threats( *who );
        occupied.merge( threats.occupied );
    }
    return occupied;
}

struct hiding_plan {
    tripoint_abs_omt tile;
    camp_routes routes;
};

std::optional<hiding_plan> choose_hiding_spot( const camp_members &crew,
        const tripoint_abs_omt &meeting, const std::optional<tripoint_abs_omt> &start,
        const tripoint_abs_omt &excluded = tripoint_abs_omt::invalid,
        route_policy policy = route_policy::outbound_camp, bool only_safer = false )
{
    struct candidate {
        tripoint_abs_omt tile;
        std::size_t danger;
        int concealment;
        int distance_preference;
        int tiebreak;
    };
    std::vector<candidate> candidates;
    meetup_monster_signs signs;
    for( const npc *actor : crew ) {
        meetup_monster_signs observed = nearby_meetup_monsters( *actor );
        signs.severe.merge( observed.severe );
        for( const auto &entry : observed.advisory ) {
            // Different crew members can notice the same body.
            auto &known = signs.advisory[entry.first];
            known = std::max( known, entry.second );
        }
    }
    // Keep a viable assignment on ties. A blocked assignment needs any usable
    // replacement, even if the new spot also has an ordinary hostile.
    const std::size_t current_danger = only_safer ? signs.danger_at( excluded ) : 0;
    if( only_safer && current_danger == 0 ) {
        return std::nullopt;
    }
    const int hiding_z = start ? start->z() : excluded.z();
    for( int y = -hiding_radius; y <= hiding_radius; ++y ) {
        for( int x = -hiding_radius; x <= hiding_radius; ++x ) {
            const tripoint_abs_omt tile( meeting.xy() + point( x, y ), hiding_z );
            if( tile.xy() == meeting.xy() || tile == excluded || signs.severe.count( tile ) != 0 ||
                ( only_safer && signs.danger_at( tile ) >= current_danger ) ) {
                continue;
            }
            const oter_id &terrain = overmap_buffer.ter_existing( tile );
            if( terrain == oter_str_id::NULL_ID().id() ) {
                continue;
            }
            const int distance = square_dist( meeting.xy(), tile.xy() );
            int concealment = static_cast<int>( terrain->get_see_cost() );
            const auto terrain_type = terrain->get_travel_cost_type();
            if( terrain_type == oter_travel_cost_type::forest && concealment == 4 ) {
                concealment = 5;
            } else if( terrain_type == oter_travel_cost_type::structure && concealment == 5 ) {
                concealment = 4;
            }
            candidates.push_back( { tile, signs.danger_at( tile ), concealment,
                                    std::abs( distance - preferred_hiding_distance ),
                                    rng( 0, std::numeric_limits<int>::max() - 1 ) } );
        }
    }
    std::sort( candidates.begin(), candidates.end(), []( const candidate & lhs,
    const candidate & rhs ) {
        return std::make_tuple( lhs.danger, -lhs.concealment, lhs.distance_preference, lhs.tiebreak ) <
               std::make_tuple( rhs.danger, -rhs.concealment, rhs.distance_preference, rhs.tiebreak );
    } );
    const omt_set local_hordes = occupied_camp_horde_tiles( crew );
    for( const candidate &option : candidates ) {
        if( !overmap_buffer.is_safe( option.tile ) ||
            camp_horde_observed( crew, option.tile, local_hordes ) ) {
            continue;
        }
        if( auto routes = plan_camp_routes( crew, option.tile, start, policy ) ) {
            return hiding_plan{ option.tile, std::move( *routes ) };
        }
    }
    return std::nullopt;
}

struct camp_departure {
    camp_members actors;
    camp_routes routes;
    bandit_live_world::radio_camp_outing outing;
};

std::optional<camp_departure> prepare_camp_departure( bandit_live_world::site_record &site,
        npc &speaker, const tripoint_abs_omt &meeting, const std::vector<tripoint_abs_omt> &speaker_route )
{
    const bandit_live_world::roster_view roster = site.roster();
    const int party_size = site.radio_dispatch_size();
    if( !roster.valid || site.has_active_outside_pressure() ||
        roster.ready_total < party_size ) {
        return std::nullopt;
    }
    const int to_materialize = std::min( roster.unmaterialized_home_total,
                                        party_size - roster.ready_concrete_total );
    if( to_materialize > 0 ) {
        radio_contacts::materialize_camp_members( site.site_id, to_materialize );
    }
    auto available = bandit_live_world::live_response_member_power_reads( site );
    std::sort( available.begin(), available.end(), []( const auto &lhs, const auto &rhs ) {
        return std::make_tuple( -lhs.normalized_power, lhs.npc_id ) <
               std::make_tuple( -rhs.normalized_power, rhs.npc_id );
    } );
    camp_members actors{ &speaker };
    bool speaker_ready = false;
    for( const auto &member : available ) {
        if( !member.authoritative_present || !member.at_source_camp || !member.ready ) {
            continue;
        }
        const auto who = overmap_buffer.find_npc( member.npc_id );
        if( !who || who->is_player_ally() || who->has_companion_mission() ||
            who->has_flag( json_character_flag( "CANNOT_MOVE" ) ) ) {
            continue;
        }
        if( member.npc_id == speaker.getID() ) {
            speaker_ready = true;
        } else if( actors.size() < static_cast<std::size_t>( party_size ) ) {
            actors.push_back( who.get() );
        }
    }
    if( !speaker_ready || actors.size() != static_cast<std::size_t>( party_size ) ) {
        return std::nullopt;
    }

    const auto plan_departure = [&]( const std::vector<tripoint_abs_omt> &route,
    route_policy policy ) -> std::optional<camp_departure> {
        const tripoint_abs_omt split_tile = camp_split_tile( speaker.pos_abs_omt(), meeting, route );
        auto routes = plan_camp_routes( actors, split_tile, std::nullopt, policy );
        const camp_members crew( actors.begin() + 1, actors.end() );
        auto hiding = choose_hiding_spot( crew, meeting, split_tile, tripoint_abs_omt::invalid, policy );
        if( !routes || !hiding || !plan_camp_routes( { &speaker }, meeting, split_tile, policy ) ) {
            return std::nullopt;
        }
        bandit_live_world::radio_camp_outing outing;
        outing.split_tile = split_tile;
        outing.hiding_tile = hiding->tile;
        for( const npc *who : actors ) {
            outing.members.push_back( who->getID() );
        }
        return camp_departure{ actors, std::move( *routes ), std::move( outing ) };
    };

    const bool crosses_city = std::any_of( speaker_route.begin(), speaker_route.end(), surface_city_tile );
    if( crosses_city ) {
        const auto preferred = safe_radio_route( speaker, speaker.pos_abs_omt(), meeting, -1,
                               nullptr, route_policy::outbound_camp );
        if( !preferred.empty() && preferred != speaker_route ) {
            if( auto departure = plan_departure( preferred, route_policy::outbound_camp ) ) {
                return departure;
            }
        }
    }
    if( auto departure = plan_departure( speaker_route, route_policy::outbound_camp ) ) {
        return departure;
    }
    return plan_departure( speaker_route, route_policy::ordinary );
}

bool camp_can_eventually_dispatch( const bandit_live_world::site_record &site )
{
    const auto roster = site.roster();
    return !site.retired_empty_site && roster.valid &&
           roster.living_total - static_cast<int>( roster.orphaned_ids.size() ) >=
           site.radio_dispatch_size();
}

bool can_keep_camp_speaker( const bandit_live_world::site_record &site, const npc &who )
{
    const auto *member = site.find_member( who.getID() );
    return member && member->state != bandit_live_world::member_state::dead &&
           member->state != bandit_live_world::member_state::missing &&
           member->state != bandit_live_world::member_state::orphaned && !who.is_dead_state() &&
           !who.is_player_ally() && !who.has_companion_mission() &&
           !who.has_flag( json_character_flag( "CANNOT_MOVE" ) );
}

void start_camp_departure( bandit_live_world::site_record &site, int mission_uid,
                           camp_departure departure )
{
    departure.outing.mission_uid = mission_uid;
    departure.outing.arrival_deadline_turn = to_turn<int>( calendar::turn + travel_window );
    site.queued_radio_mission_uid = -1;
    site.radio_outing = std::move( departure.outing );
    for( npc *who : departure.actors ) {
        bandit_live_world::update_member_state( site, who->getID(),
                                               bandit_live_world::member_state::outbound,
                                               "departed on radio outing" );
        who->set_value( camp_order, mission_uid );
        who->set_attitude( NPCATT_NULL );
    }
    send_camp_members( departure.actors, site.radio_outing->split_tile, std::move( departure.routes ) );
}

void service_queued_camp_meetings()
{
    auto &world = overmap_buffer.global_state.bandit_live_world;
    std::vector<std::string> queued;
    for( const auto &site : world.sites ) {
        if( site.queued_radio_mission_uid > 0 ) {
            queued.push_back( site.site_id );
        }
    }
    for( const std::string &site_id : queued ) {
        auto *site = world.find_site( site_id );
        if( !site || site->queued_radio_mission_uid <= 0 ) {
            continue;
        }
        const int mission_uid = site->queued_radio_mission_uid;
        mission *quest = mission::find( mission_uid, true );
        if( !quest || !quest->in_progress() || !quest->get_radio_meeting() ) {
            site->queued_radio_mission_uid = -1;
            continue;
        }
        const auto *member = site->find_member( quest->get_npc_id() );
        if( !camp_can_eventually_dispatch( *site ) || !member ||
            member->state == bandit_live_world::member_state::dead ||
            member->state == bandit_live_world::member_state::missing ||
            member->state == bandit_live_world::member_state::orphaned ) {
            site->queued_radio_mission_uid = -1;
            quest->fail();
            continue;
        }
        if( !site->can_start_radio_dispatch() ||
            member->state != bandit_live_world::member_state::at_home || member->wounded_or_unready ) {
            continue;
        }
        const auto speaker = overmap_buffer.find_npc( quest->get_npc_id() );
        if( !speaker && !radio_meeting::confirmed_camp_member_death( quest->get_npc_id() ) ) {
            continue;
        }
        if( !speaker || !can_keep_camp_speaker( *site, *speaker ) ) {
            site->queued_radio_mission_uid = -1;
            quest->fail();
            continue;
        }
        if( speaker->in_sleep_state() || speaker->duty_incapacitated() ) {
            continue;
        }
        const tripoint_abs_omt waiting = quest->get_radio_meeting()->waiting_tile;
        std::vector<tripoint_abs_omt> floors{ waiting };
        for( const character_id id : site->roster().ready_concrete_ids ) {
            if( const auto body = overmap_buffer.find_npc( id ) ) {
                floors.push_back( body->pos_abs_omt() );
            }
        }
        for( const auto &floor : floors ) {
            load_radio_floor_geometry( floor );
        }
        site = world.find_site( site_id );
        if( !site || site->queued_radio_mission_uid != mission_uid ||
            !site->can_start_radio_dispatch() ) {
            continue;
        }
        const auto route = safe_traveler_route( *speaker, waiting, -1 );
        if( !waiting.is_invalid() && overmap_buffer.is_safe( waiting ) &&
            ( speaker->pos_abs_omt() == waiting || !route.empty() ) &&
            route.size() <= radio_contacts::radio_range_omt + 1 ) {
            if( auto departure = prepare_camp_departure( *site, *speaker, waiting, route ) ) {
                start_camp_departure( *site, mission_uid, std::move( *departure ) );
            }
        }
    }
}

void finish_traveler_return( npc &who )
{
    mission *quest = owned_traveler_mission( who );
    release_traveler( who );
    if( quest ) {
        quest->fail();
    }
}

void return_traveler( npc &who )
{
    const tripoint_abs_omt origin = order_position( who, order_origin );
    const tripoint_abs_omt current = who.pos_abs_omt();
    if( current != origin ) {
        std::vector<tripoint_abs_omt> route = safe_traveler_route( who, origin, traveler_sight_points( who ) );
        if( !route.empty() ) {
            who.set_value( order_returning, 1 );
            route_traveler( who, origin, std::move( route ) );
            return;
        }
    }
    finish_traveler_return( who );
}

int requested_quantity( const radio_meeting::term &line )
{
    if( line.water_ml > 0 ) {
        return line.water_ml;
    }
    return line.food_kcal > 0 ? line.food_kcal : line.amount;
}

int credit_per_portion( const radio_meeting::term &line, const item &goods, const npc &speaker )
{
    if( line.water_ml > 0 ) {
        if( goods.typeId() != clean_water && goods.typeId() != spring_water &&
            goods.typeId() != mineral_water ) {
            return 0;
        }
        item portion = goods;
        portion.charges = 1;
        return units::to_milliliter( portion.volume() );
    }
    if( line.food_kcal > 0 ) {
        if( !goods.is_food() || goods.rotten() || !speaker.can_eat( goods ).success() ) {
            return 0;
        }
        return default_character_compute_effective_nutrients( goods ).kcal();
    }
    if( !line.accepted_items.empty() ) {
        return std::find( line.accepted_items.begin(), line.accepted_items.end(), goods.typeId() ) !=
               line.accepted_items.end() && goods.is_food() && !goods.rotten() &&
               speaker.can_eat( goods ).success() ? 1 : 0;
    }
    return goods.typeId() == line.item ? 1 : 0;
}

void add_cargo_contents( item_location source, std::vector<item_location> &items )
{
    for( item *entry : source->all_items_top( pocket_type::CONTAINER ) ) {
        add_cargo_contents( item_location( source, entry ), items );
    }
    items.push_back( std::move( source ) );
}

std::vector<item_location> carried_handoff_sources( Character &carrier )
{
    std::vector<item_location> result;
    if( item_location wielded = carrier.get_wielded_item() ) {
        add_cargo_contents( std::move( wielded ), result );
    }
    for( item_location &root : carrier.top_items_loc() ) {
        add_cargo_contents( std::move( root ), result );
    }
    return result;
}

std::vector<item_location> handoff_sources( avatar &player )
{
    std::vector<item_location> items = carried_handoff_sources( player );
    map &here = get_map();
    const tripoint_bub_ms origin = player.pos_bub( here );
    for( const tripoint_bub_ms &tile : closest_points_first( origin, PICKUP_RANGE ) ) {
        if( !here.inbounds( tile ) ) {
            continue;
        }
        const optional_vpart_position at = here.veh_at( tile );
        const auto cargo = at.cargo();
        if( !cargo || cargo->items().empty() || !cargo->vehicle().is_owned_by( player, true ) ||
            cargo->has_feature( "LOCKED" ) || at.part_with_feature( "CARGO_LOCKING", true ) ||
            ( origin != tile && !here.clear_path( origin, tile, rl_dist( origin, tile ), 1, 100 ) ) ) {
            continue;
        }
        const vehicle_cursor cursor( cargo->vehicle(), cargo->part_index() );
        for( item &entry : cargo->items() ) {
            if( entry.is_owned_by( player, true ) ) {
                add_cargo_contents( item_location( cursor, &entry ), items );
            }
        }
    }
    return items;
}

template<typename Transfer>
std::vector<int> allocate_handoff_goods( avatar &player, const npc &speaker,
                                        const std::vector<radio_meeting::term> &goods,
                                        Transfer transfer )
{
    std::vector<std::pair<item_location, int>> carried;
    for( item_location &source : handoff_sources( player ) ) {
        if( !source || !source->is_owned_by( player, true ) ||
            source->is_frozen_liquid() || !source->all_items_top( pocket_type::CONTAINER ).empty() ||
            ( source->count_by_charges() && source->charges == item::INFINITE_CHARGES ) ||
            ( player.is_wielding( *source ) && !player.can_unwield( *source ).success() ) ||
            ( player.is_worn( *source ) && !player.can_takeoff( *source ).success() ) ) {
            continue;
        }
        const int portions = source->count_by_charges() ? source->charges : 1;
        carried.emplace_back( std::move( source ), portions );
    }

    std::vector<int> credited( goods.size(), 0 );
    // Reserve exact items, then named substitutes, then generic food and water.
    for( int priority = 0; priority < 3; ++priority ) {
        for( std::size_t i = 0; i < goods.size(); ++i ) {
            const radio_meeting::term &line = goods[i];
            const int line_priority = line.food_kcal > 0 || line.water_ml > 0 ? 2 :
                                      line.accepted_items.size() > 1 ? 1 : 0;
            if( priority != line_priority ) {
                continue;
            }
            const int wanted = requested_quantity( line );
            for( auto &[source, remaining] : carried ) {
                const int left = wanted - credited[i];
                if( left <= 0 ) {
                    break;
                }
                if( remaining <= 0 || !source ) {
                    continue;
                }
                const int per_portion = credit_per_portion( line, *source, speaker );
                if( per_portion <= 0 ) {
                    continue;
                }
                const int portions = std::min( remaining, 1 + ( left - 1 ) / per_portion );
                const int moved = transfer( source, portions );
                remaining -= moved;
                credited[i] += std::min<int64_t>( left, static_cast<int64_t>( moved ) * per_portion );
            }
        }
    }
    return credited;
}

radio_meeting::supplies_brought measure_handoff_goods( const std::vector<radio_meeting::term> &goods,
        const std::vector<int> &credited )
{
    using radio_meeting::supplies_brought;
    if( goods.empty() ) {
        return supplies_brought::none_promised;
    }
    bool full = true;
    bool any = false;
    for( std::size_t i = 0; i < goods.size(); ++i ) {
        full = full && credited[i] >= requested_quantity( goods[i] );
        any = any || credited[i] > 0;
    }
    return full ? supplies_brought::all : any ? supplies_brought::some : supplies_brought::none;
}

void consume_transferred( item_location &source, int quantity )
{
    if( !source->count_by_charges() || quantity == source->charges ) {
        source.remove_item();
        return;
    }
    source->charges -= quantity;
    source.on_contents_changed();
}

// Trade's generic transfer can remove a different stack or drop the recipient's
// goods. Here capacity and custody are checked against the exact selected item.
int transfer_handoff_goods( avatar &player, item_location &source, npc &speaker, int quantity )
{
    item portion = *source;
    const bool counted = portion.count_by_charges();
    if( counted ) {
        portion.charges = quantity;
    }
    portion.set_owner( speaker );
    if( !speaker.can_pickWeight( portion ) ) {
        if( !counted ) {
            return 0;
        }
        int fitting = 0;
        int too_heavy = quantity;
        while( too_heavy - fitting > 1 ) {
            portion.charges = fitting + ( too_heavy - fitting ) / 2;
            if( speaker.can_pickWeight( portion ) ) {
                fitting = portion.charges;
            } else {
                too_heavy = portion.charges;
            }
        }
        quantity = fitting;
        portion.charges = fitting;
        if( quantity == 0 ) {
            return 0;
        }
    }

    int moved = 0;
    if( portion.made_of( phase_id::LIQUID ) ) {
        for( item_location &container : carried_handoff_sources( speaker ) ) {
            if( container && container->is_watertight_container() ) {
                speaker.pour_into( container, portion, false, true );
                if( portion.charges == 0 ) {
                    break;
                }
            }
        }
        moved = quantity - portion.charges;
        // With no receiving vessel, a source bottle can travel with its water.
        // Keep the vessel when giving only part of its contents.
        if( moved == 0 && source.has_parent() && quantity == source->charges ) {
            item_location vessel = source.parent_item();
            const auto contents = vessel->all_items_top( pocket_type::CONTAINER );
            if( vessel->is_watertight_container() && contents.size() == 1 &&
                contents.front() == source.get_item() && vessel->is_owned_by( player, true ) &&
                !player.is_worn( *vessel ) &&
                ( !player.is_wielding( *vessel ) || player.can_unwield( *vessel ).success() ) &&
                speaker.can_pickWeight( *vessel ) ) {
                item gift = *vessel;
                gift.set_owner( speaker );
                if( speaker.i_add( std::move( gift ), true, nullptr, nullptr, false,
                                   !speaker.is_armed() ) ) {
                    vessel.remove_item();
                    speaker.invalidate_weight_carried_cache();
                    return quantity;
                }
            }
        }
    } else if( counted && quantity > 1 ) {
        speaker.i_add_or_fill( portion, true, nullptr, nullptr, false, false );
        moved = quantity - portion.charges;
    } else if( speaker.i_add( std::move( portion ), true, nullptr, nullptr, false,
                              !speaker.is_armed() ) ) {
        moved = quantity;
    }
    if( moved > 0 ) {
        consume_transferred( source, moved );
        speaker.invalidate_weight_carried_cache();
    }
    return moved;
}

std::string_view trim_view( std::string_view text )
{
    const size_t first = text.find_first_not_of( " \t\n\r" );
    return first == std::string_view::npos ? std::string_view{} :
           text.substr( first, text.find_last_not_of( " \t\n\r" ) - first + 1 );
}

std::string item_words( std::string_view text )
{
    std::string result;
    for( unsigned char ch : trim_view( text ) ) {
        if( std::isspace( ch ) || ch == '-' || ch == '_' ) {
            if( !result.empty() && result.back() != ' ' ) {
                result += ' ';
            }
        } else {
            result += static_cast<char>( std::tolower( ch ) );
        }
    }
    return std::string( trim_view( result ) );
}

// Permit one typo, including swapped adjacent letters. Ties stay unresolved.
bool one_typo( std::string_view a, std::string_view b )
{
    if( a.size() < 4 || b.size() < 4 ) {
        return false;
    }
    if( a.size() > b.size() ) {
        std::swap( a, b );
    }
    if( b.size() - a.size() > 1 ) {
        return false;
    }
    const auto difference = std::mismatch( a.begin(), a.end(), b.begin(), b.end() );
    const size_t at = difference.first - a.begin();
    if( a.size() < b.size() ) {
        return a.substr( at ) == b.substr( at + 1 );
    }
    return at < a.size() && ( a.substr( at + 1 ) == b.substr( at + 1 ) ||
                             ( at + 1 < a.size() && a[at] == b[at + 1] &&
                               a[at + 1] == b[at] && a.substr( at + 2 ) == b.substr( at + 2 ) ) );
}

std::optional<itype_id> resolve_item( const std::string &words )
{
    static const std::map<std::string, itype_id> aliases = {
        { "egg", itype_id( "egg_chicken" ) }, { "eggs", itype_id( "egg_chicken" ) },
        // Regular and vegetarian pemmican share a name and a per-piece calorie value.
        { "pemmican", pemmican }, { "pieces pemmican", pemmican },
        { "pieces of pemmican", pemmican }, { "regular pemmican", pemmican },
        { "vegetarian pemmican", pemmican_veggy }, { "veggie pemmican", pemmican_veggy },
        { "pemmican veggy", pemmican_veggy }, { "pemmican (meat only)", pemmican_meat },
        { "pemmican meat", pemmican_meat }, { "meat only pemmican", pemmican_meat },
        { "water", clean_water }, { "drinking water", clean_water },
        { "clean water", clean_water }, { "clean drinking water", clean_water },
        { "potable water", clean_water }, { "spring water", spring_water },
        { "mineral water", mineral_water }, { "antibiotic", itype_id( "antibiotics" ) },
        { "antibiotics", itype_id( "antibiotics" ) },
        { "bandage", itype_id( "bandages" ) }, { "bandages", itype_id( "bandages" ) },
        { "tin of peaches", itype_id( "can_peach" ) }, { "tins of peaches", itype_id( "can_peach" ) }
    };
    if( const auto alias = aliases.find( words ); alias != aliases.end() ) {
        return alias->second.is_valid() && !item_is_blacklisted( alias->second ) ?
               std::optional<itype_id>( alias->second ) : std::nullopt;
    }
    std::optional<itype_id> exact;
    std::optional<itype_id> near_match;
    bool exact_tie = false;
    bool near_tie = false;
    const auto add_match = []( std::optional<itype_id> & match, bool &tie, const itype_id &id ) {
        tie |= match && *match != id;
        match = id;
    };
    for( const itype *type : item_controller->all() ) {
        if( item_is_blacklisted( type->id ) ) {
            continue;
        }
        const std::string single = item_words( type->nname( 1 ) );
        const std::string plural = item_words( type->nname( 2 ) );
        if( words == single || words == plural || words == item_words( type->id.str() ) ) {
            add_match( exact, exact_tie, type->id );
        } else if( one_typo( words, single ) || one_typo( words, plural ) ) {
            add_match( near_match, near_tie, type->id );
        }
    }
    for( const auto &[alias, id] : aliases ) {
        if( one_typo( words, alias ) && id.is_valid() && !item_is_blacklisted( id ) ) {
            add_match( near_match, near_tie, id );
        }
    }
    return exact ? ( exact_tie ? std::nullopt : exact ) : ( near_tie ? std::nullopt : near_match );
}

// Parse into integer game units directly, so fractions never round or overflow.
std::optional<int> parse_amount( std::string_view text, int decimal_places )
{
    const auto dot = text.find( '.' );
    const std::string_view whole = text.substr( 0, dot );
    int amount = parse_spoken_count_word( text );
    if( amount == 0 ) {
        if( whole.empty() || whole.front() < '0' || whole.front() > '9' ) {
            return std::nullopt;
        }
        const auto result = std::from_chars( whole.data(), whole.data() + whole.size(), amount );
        if( result.ec != std::errc() || result.ptr != whole.data() + whole.size() ) {
            return std::nullopt;
        }
    }
    if( dot != std::string_view::npos && dot + 1 == text.size() ) {
        return std::nullopt;
    }
    std::string_view fraction = dot == std::string_view::npos ? std::string_view{} :
                                text.substr( dot + 1 );
    while( !fraction.empty() && fraction.back() == '0' ) {
        fraction.remove_suffix( 1 );
    }
    if( fraction.size() > static_cast<size_t>( decimal_places ) ) {
        return std::nullopt;
    }
    for( int i = 0; i < decimal_places; ++i ) {
        const char digit = static_cast<size_t>( i ) < fraction.size() ? fraction[i] : '0';
        if( digit < '0' || digit > '9' || amount > ( std::numeric_limits<int>::max() -
                ( digit - '0' ) ) / 10 ) {
            return std::nullopt;
        }
        amount = amount * 10 + ( digit - '0' );
    }
    return amount > 0 ? std::optional<int>( amount ) : std::nullopt;
}

std::optional<radio_meeting::term> parse_term( std::string_view wording )
{
    const size_t space = wording.find_first_of( " \t" );
    if( space == std::string_view::npos || wording.size() > 200 ) {
        return std::nullopt;
    }
    const std::string_view number = wording.substr( 0, space );
    const std::string words = item_words( wording.substr( space + 1 ) );
    std::string_view name = words;
    if( !name.empty() && name.back() == '.' ) {
        name.remove_suffix( 1 );
    }
    bool milliliters = false;
    bool explicit_unit = false;
    for( std::string_view unit : { "milliliters ", "millilitres ", "milliliter ", "millilitre ", "ml ",
                                   "liters ", "litres ", "liter ", "litre ", "l " } ) {
        if( name.substr( 0, unit.size() ) == unit ) {
            explicit_unit = true;
            milliliters = unit.front() == 'm';
            name.remove_prefix( unit.size() );
            if( name.substr( 0, 3 ) == "of " ) {
                name.remove_prefix( 3 );
            }
            break;
        }
    }
    const auto id = resolve_item( std::string( name ) );
    if( !id ) {
        return std::nullopt;
    }
    const bool water = *id == clean_water || *id == spring_water || *id == mineral_water;
    if( explicit_unit && !water ) {
        return std::nullopt;
    }
    const auto amount = parse_amount( number, water && !milliliters ? 3 : 0 );
    if( !amount ) {
        return std::nullopt;
    }
    radio_meeting::term result{ *id, *amount, 0, 0, std::string( wording ), {} };
    if( water ) {
        result.amount = 0;
        result.water_ml = *amount;
    } else {
        const item reference( *id, calendar::turn );
        if( reference.is_food() ) {
            const int kcal = default_character_compute_effective_nutrients( reference ).kcal();
            if( kcal > 0 ) {
                if( *amount > std::numeric_limits<int>::max() / kcal ) {
                    return std::nullopt;
                }
                result.food_kcal = *amount * kcal;
            }
        }
    }
    return result;
}
} // namespace

std::optional<std::vector<radio_meeting::term>> radio_meeting::parse_goods( std::string_view fields )
{
    fields = trim_view( fields );
    std::vector<term> result;
    if( fields.empty() ) {
        return result;
    }
    if( fields.front() != ';' || fields.find_first_of( "|\r\n`" ) != std::string_view::npos ) {
        return std::nullopt;
    }
    std::optional<std::size_t> food_line;
    do {
        fields.remove_prefix( 1 );
        const size_t next = fields.find( ';' );
        auto line = parse_term( trim_view( fields.substr( 0, next ) ) );
        if( !line ) {
            return std::nullopt;
        }
        if( line->food_kcal > 0 && food_line ) {
            // One calorie target avoids wasting a whole portion's excess on each food line.
            term &food = result[*food_line];
            if( food.food_kcal > std::numeric_limits<int>::max() - line->food_kcal ) {
                return std::nullopt;
            }
            food.food_kcal += line->food_kcal;
            food.wording += ", " + line->wording;
        } else {
            if( line->food_kcal > 0 ) {
                food_line = result.size();
            }
            result.push_back( std::move( *line ) );
        }
        if( next == std::string_view::npos ) {
            return result;
        }
        fields.remove_prefix( next );
    } while( !fields.empty() );
    return std::nullopt;
}

std::string radio_meeting::update_offer( radio_contacts::checked_reply reply,
                                        std::optional<offer> &pending, const npc &speaker,
                                        const radio_contacts::human_contact &contact, std::size_t &refusals )
{
    if( reply.attempted_offer ) {
        pending.reset();
    }
    if( reply.meeting_tile ) {
        if( auto goods = parse_goods( reply.goods ) ) {
            const tripoint_abs_omt landmark( *reply.meeting_tile, 0 );
            const bool traveler = contact.role == radio_contacts::human_role::traveler;
            const auto *camp = traveler ? nullptr :
                               overmap_buffer.global_state.bandit_live_world.find_site( contact.site_id );
            const bool queued = camp && !camp->can_start_radio_dispatch();
            const tripoint_abs_omt source = queued ? camp->anchor : speaker.pos_abs_omt();
            const meetup_monster_signs signs = nearby_meetup_monsters( speaker );
            const meeting_route plan = plan_meeting_route( speaker, source, landmark, traveler,
                                       route_policy::proposal, signs );
            // A route may leave a dangerous origin, but the crew cannot gather there to split.
            // Check the same split as dispatch without materializing the rest of the crew.
            const bool unsafe_split = camp && !queued && !plan.waiting_tile.is_invalid() &&
                                      signs.severe.count( source ) != 0 &&
                                      camp_split_tile( source, plan.waiting_tile, plan.steps ) == source;
            if( plan.waiting_tile.is_invalid() || unsafe_split ) {
                static const translation replies[] = {
                    to_translation( "I can't get there. Pick another spot?" ),
                    to_translation( "No way through for me. Where else can we meet?" ),
                    to_translation( "Can't make it to that spot. Got another place in mind?" )
                };
                return replies[refusals++ % std::size( replies )].translated();
            }
            pending = offer{ landmark, tripoint_abs_omt::invalid,
                             reply.speech, std::move( reply.caller_reference ), std::move( *goods ), {},
                             std::nullopt };
        } else {
            reply.speech += '\n';
            reply.speech += _( "Can you confirm exactly what you'd bring and how much?" );
        }
    }
    return std::move( reply.speech );
}

std::string radio_meeting::offer::describe_goods() const
{
    if( goods.empty() ) {
        return delivered ? _( "No goods were promised." ) : _( "Bring nothing." );
    }
    std::string text;
    for( std::size_t i = 0; i < goods.size(); ++i ) {
        const term &line = goods[i];
        if( !text.empty() ) {
            text += '\n';
        }
        if( delivered && delivered->size() == goods.size() ) {
            const int amount = ( *delivered )[i];
            if( line.water_ml ) {
                text += string_format( _( "Delivered %1$d of %2$d mL of drinking water (requested: %3$s)." ),
                                       amount, line.water_ml, line.wording );
            } else if( line.food_kcal ) {
                text += string_format( _( "Delivered %1$d of %2$d kcal of edible food (requested: %3$s)." ),
                                       amount, line.food_kcal, line.wording );
            } else {
                text += string_format( _( "Delivered %1$d of %2$d (requested: %3$s)." ),
                                       amount, line.amount, line.wording );
            }
        } else if( line.water_ml ) {
            text += line.water_ml % 1000 == 0 ?
                    string_format( _( "Bring %d L of drinking water (requested: %s)." ),
                                   line.water_ml / 1000, line.wording ) :
                    string_format( _( "Bring %d mL of drinking water (requested: %s)." ),
                                   line.water_ml, line.wording );
        } else if( line.accepted_items.size() > 1 ) {
            text += string_format( _( "Bring %d pemmican (regular or vegetarian, any mix)." ),
                                   line.amount );
        } else if( !line.accepted_items.empty() ) {
            text += string_format( _( "Bring the requested item: %s." ), line.wording );
        } else if( line.food_kcal ) {
            text += string_format( _( "Bring at least %d kcal of edible food (requested: %s)." ),
                                   line.food_kcal, line.wording );
        } else {
            text += string_format( _( "Bring %d × %s (requested: %s)." ), line.amount,
                                   line.item.is_valid() ? line.item->nname( line.amount ) : line.item.str(),
                                   line.wording );
        }
    }
    return text;
}

std::string radio_meeting::offer::describe_exchange() const
{
    std::string text;
    if( !caller_reference.empty() ) {
        text = string_format( _( "You said: “%s”" ), caller_reference ) + '\n';
    }
    return text + string_format( _( "On the radio: “%s”" ), transmission );
}

std::string radio_meeting::offer::describe_transcript() const
{
    if( transcript.empty() ) {
        return describe_exchange();
    }
    std::string text;
    for( const transcript_line &line : transcript ) {
        if( !text.empty() ) {
            text += "\n\n";
        }
        text += string_format( line.from_player ? _( "You: %s" ) : _( "Voice: %s" ), line.text );
    }
    return text;
}

void radio_meeting::transcript_line::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "text", text );
    json.member( "from_player", from_player );
    json.end_object();
}

void radio_meeting::transcript_line::deserialize( const JsonObject &json )
{
    json.read( "text", text );
    json.read( "from_player", from_player );
}

void radio_meeting::term::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "item", item );
    json.member( "amount", amount );
    json.member( "water_ml", water_ml );
    json.member( "food_kcal", food_kcal );
    if( !accepted_items.empty() ) {
        json.member( "accepted_items", accepted_items );
    }
    json.member( "wording", wording );
    json.end_object();
}

void radio_meeting::term::deserialize( const JsonObject &json )
{
    json.read( "item", item );
    json.read( "amount", amount );
    json.read( "water_ml", water_ml );
    json.read( "food_kcal", food_kcal );
    accepted_items.clear();
    json.read( "accepted_items", accepted_items );
    json.read( "wording", wording );
}

void radio_meeting::offer::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "landmark", landmark );
    json.member( "waiting_tile", waiting_tile );
    json.member( "transmission", transmission );
    json.member( "caller_reference", caller_reference );
    json.member( "goods", goods );
    if( !transcript.empty() ) {
        json.member( "transcript", transcript );
    }
    if( delivered ) {
        json.member( "delivered", *delivered );
    }
    json.end_object();
}

void radio_meeting::offer::deserialize( const JsonObject &json )
{
    json.read( "landmark", landmark );
    json.read( "waiting_tile", waiting_tile );
    json.read( "transmission", transmission );
    json.read( "caller_reference", caller_reference );
    json.read( "goods", goods );
    json.read( "transcript", transcript );
    delivered.reset();
    json.read( "delivered", delivered );
}

std::string radio_meeting::status_for( const avatar &player, const npc &speaker, bool local )
{
    const mission *selected = nullptr;
    const auto consider = [&]( const std::vector<mission *> &missions ) {
        for( const mission *quest : missions ) {
            if( !quest || !quest->get_radio_meeting() || quest->get_npc_id() != speaker.getID() ||
                quest->get_assigned_player_id() != player.getID() ) {
                continue;
            }
            if( !selected || quest->get_id() > selected->get_id() ) {
                selected = quest;
            }
        }
    };
    consider( player.get_active_missions() );
    if( !selected ) {
        consider( player.get_completed_missions() );
        consider( player.get_failed_missions() );
    }
    if( !selected ) {
        return {};
    }
    const offer &meeting = *selected->get_radio_meeting();
    std::string status;
    if( selected->in_progress() && !meeting.delivered ) {
        status = _( "Radio meeting agreed. No handoff yet." );
    } else if( selected->has_succeeded() ) {
        status = meeting.goods.empty() ? _( "You met as agreed. No goods were promised." ) :
                 _( "You met and the agreed goods were delivered." );
    } else if( meeting.delivered ) {
        const bool some = std::any_of( meeting.delivered->begin(), meeting.delivered->end(),
        []( int count ) {
            return count > 0;
        } );
        status = some ? _( "You met. Only part of the promised goods arrived." ) :
                 _( "You met. None of the promised goods arrived." );
    } else {
        return _( "The radio meeting ended without a handoff." );
    }
    if( local ) {
        return status + "\n" + meeting.describe_goods();
    }
    // Neither the old caller's line nor the original wording of a saved term
    // carries provider provenance. Export only canonical game quantities.
    for( const term &line : meeting.goods ) {
        if( line.water_ml > 0 ) {
            status += "\nAgreed water (ml): " + std::to_string( line.water_ml );
        } else if( line.food_kcal > 0 ) {
            status += "\nAgreed edible food (kcal): " + std::to_string( line.food_kcal );
        } else if( line.item.is_valid() ) {
            status += "\nAgreed items: " + std::to_string( line.amount ) + " " + line.item->nname( line.amount );
        }
    }
    return status;
}

radio_meeting::traveler_handoff radio_meeting::traveler_handoff_for( const avatar &player,
        const npc &speaker )
{
    if( !radio_contacts::is_lone_traveler( speaker ) || speaker.is_enemy() ||
        speaker.get_attitude() == NPCATT_WAIT_FOR_LEAVE || speaker.get_attitude() == NPCATT_RECOVER_GOODS ) {
        return traveler_handoff::none;
    }
    if( const mission *quest = owned_traveler_mission( speaker );
        quest && quest->get_assigned_player_id() == player.getID() ) {
        return traveler_handoff::pending;
    }
    const auto has_agreement = [&]( const std::vector<mission *> &missions, bool settled ) {
        return std::any_of( missions.begin(), missions.end(), [&]( const mission *quest ) {
            return quest->get_npc_id() == speaker.getID() &&
                   quest->get_assigned_player_id() == player.getID() && quest->get_radio_meeting() &&
                   ( settled ? quest->get_radio_meeting()->delivered.has_value() : quest->in_progress() );
        } );
    };
    if( has_agreement( player.get_active_missions(), false ) ) {
        return traveler_handoff::pending;
    }
    return has_agreement( player.get_completed_missions(), true ) ||
           has_agreement( player.get_failed_missions(), true ) ? traveler_handoff::settled :
           traveler_handoff::none;
}

bool radio_meeting::uses_camp_reveal( const bandit_live_world::site_record &site )
{
    using bandit_live_world::hostile_site_profile;
    const auto profile = bandit_live_world::profile_for_site_kind( site.site_kind );
    return profile == hostile_site_profile::camp_style || profile == hostile_site_profile::cannibal_camp;
}

bool radio_meeting::camp_members_share_cover( const npc &first, const npc &second )
{
    if( !first.maybe_get_value( cover_faction ) && !second.maybe_get_value( cover_faction ) ) {
        return false;
    }
    const auto *order = first.maybe_get_value( camp_order );
    return order && order->is_dbl() &&
           matches_mission_value( second, camp_order, static_cast<int>( order->dbl() ) );
}

bool radio_meeting::bandit_under_cover( const Character &player, const npc &who )
{
    const auto uid = who.maybe_get_value( camp_order );
    if( !player.is_avatar() || !uid || !uid->is_dbl() || who.is_enemy() ) {
        return false;
    }
    const mission *quest = mission::find( static_cast<int>( uid->dbl() ), true );
    if( !quest || !quest->get_radio_meeting() ||
        quest->get_assigned_player_id() != player.getID() ) {
        return false;
    }
    const auto &sites = overmap_buffer.global_state.bandit_live_world.sites;
    return std::any_of( sites.begin(), sites.end(), [&]( const bandit_live_world::site_record &site ) {
        if( !site.radio_outing || site.radio_outing->returning ||
            site.radio_outing->mission_uid != quest->get_id() ||
            !uses_camp_reveal( site ) ) {
            return false;
        }
        const auto &outing = *site.radio_outing;
        if( std::find( outing.members.begin(), outing.members.end(), who.getID() ) ==
            outing.members.end() ) {
            return false;
        }
        // Keep the split crew neutral to the caller until a hail or an attack
        // starts the encounter. Native NPC turns run before the hail check.
        if( !camp_combat_active( outing.mission_uid ) || !outing.split ||
            who.getID() == quest->get_npc_id() ||
            bandit_live_world::profile_for_site_kind( site.site_kind ) ==
            bandit_live_world::hostile_site_profile::camp_style ) {
            return true;
        }
        const auto speaker = overmap_buffer.find_npc( quest->get_npc_id() );
        return speaker && bandit_regrouping( *speaker, quest->get_id() );
    } );
}

bool radio_meeting::bandit_regrouping( const npc &speaker, int mission_uid )
{
    return matches_mission_value( speaker, camp_regroup, mission_uid );
}

bool radio_meeting::bandit_hail_claimed( const npc &speaker, int mission_uid )
{
    return matches_mission_value( speaker, camp_hail, mission_uid );
}

// Older saves can have a reserved speaker whose order was cleared during recruitment.
static void restore_camp_speaker_order( npc &who, const mission &quest )
{
    if( who.getID() == quest.get_npc_id() && !who.maybe_get_value( camp_order ) &&
        ( who.maybe_get_value( cover_faction ) ||
          radio_meeting::bandit_hail_claimed( who, quest.get_id() ) ) ) {
        who.set_value( camp_order, quest.get_id() );
    }
}

static const bandit_live_world::radio_camp_outing *split_camp_outing( const avatar &player,
        const npc &speaker )
{
    const auto uid = speaker.maybe_get_value( camp_order );
    if( !uid || !uid->is_dbl() || speaker.is_enemy() || speaker.is_dead_state() ) {
        return nullptr;
    }
    const int mission_uid = static_cast<int>( uid->dbl() );
    const mission *quest = mission::find( mission_uid, true );
    if( !quest || !quest->get_radio_meeting() || quest->get_npc_id() != speaker.getID() ||
        quest->get_assigned_player_id() != player.getID() ||
        radio_meeting::bandit_hail_claimed( speaker, mission_uid ) ) {
        return nullptr;
    }
    for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        if( !site.radio_outing || !site.radio_outing->split || site.radio_outing->returning ||
            site.radio_outing->mission_uid != mission_uid || site.radio_outing->members.size() < 2 ||
            site.radio_outing->members.front() != speaker.getID() ||
            !radio_meeting::uses_camp_reveal( site ) ) {
            continue;
        }
        const auto &outing = *site.radio_outing;
        const int deadline = outing.departure_turn >= 0 ? outing.departure_turn :
                             outing.arrival_deadline_turn;
        if( deadline < 0 || to_turn<int>( calendar::turn ) < deadline ) {
            return &outing;
        }
    }
    return nullptr;
}

bool radio_meeting::can_talk_under_cover( const avatar &player, const npc &speaker )
{
    const auto *outing = split_camp_outing( player, speaker );
    return outing && !camp_combat_active( outing->mission_uid );
}

bool radio_meeting::recruit_bandit_under_cover( const avatar &player, npc &speaker )
{
    if( speaker.is_player_ally() || !speaker.is_active() || !split_camp_outing( player, speaker ) ) {
        return false;
    }
    static const faction_id followers( "your_followers" );
    speaker.set_value( cover_origin, speaker.pos_abs() );
    speaker.set_value( cover_faction, speaker.get_fac_id().str() );
    speaker.set_value( cover_topic, speaker.chatbin.first_topic );
    g->add_npc_follower( speaker.getID() );
    speaker.set_fac( followers );
    // Use ordinary follower movement without transferring cash or changing the bandit's identity.
    talk_function::stop_guard( speaker );
    speaker.clear_destination();
    speaker.omt_path.clear();
    speaker.path.clear();
    return true;
}

bool radio_meeting::bandit_crossed_with_player( const avatar &player, const npc &speaker )
{
    if( !speaker.is_player_ally() ) {
        return false;
    }
    const tripoint_abs_omt origin = order_position( speaker, cover_origin );
    const tripoint_abs_omt present = speaker.pos_abs_omt();
    return !origin.is_invalid() && present != origin && player.pos_abs_omt() == present;
}

static void end_bandit_cover( npc &speaker )
{
    const auto original_faction = speaker.maybe_get_value( cover_faction );
    if( !original_faction || !original_faction->is_str() ) {
        return;
    }
    g->remove_npc_follower( speaker.getID() );
    speaker.set_fac( faction_id( original_faction->str() ) );
    const auto original_topic = speaker.maybe_get_value( cover_topic );
    if( original_topic && original_topic->is_str() ) {
        speaker.chatbin.first_topic = original_topic->str();
    }
    speaker.remove_value( cover_origin );
    speaker.remove_value( cover_faction );
    speaker.remove_value( cover_topic );
    if( !speaker.is_enemy() ) {
        speaker.set_attitude( NPCATT_NULL );
    }
    speaker.rules = npc_follower_rules();
    speaker.job.clear_all_priorities();
    speaker.assigned_camp.reset();
    speaker.clear_destination();
    speaker.clear_committed_goal();
    hold_camp_member( speaker );
}

void radio_meeting::reveal_camp_speaker( npc &speaker, mission &quest )
{
    speaker.set_value( camp_hail, quest.get_id() );
    restore_camp_speaker_order( speaker, quest );
    end_bandit_cover( speaker );
    if( quest.in_progress() ) {
        quest.wrap_up();
    }
}

static bandit_live_world::site_record *revealed_camp_site( const avatar &player,
        const npc &speaker )
{
    auto &sites = overmap_buffer.global_state.bandit_live_world.sites;
    for( auto &site : sites ) {
        if( !site.radio_outing || site.radio_outing->returning || site.radio_outing->members.empty() ||
            std::find( site.radio_outing->members.begin(), site.radio_outing->members.end(),
                       speaker.getID() ) == site.radio_outing->members.end() ||
            !radio_meeting::bandit_hail_claimed( speaker, site.radio_outing->mission_uid ) ) {
            continue;
        }
        const mission *quest = mission::find( site.radio_outing->mission_uid, true );
        if( quest && quest->get_assigned_player_id() == player.getID() ) {
            return &site;
        }
    }
    return nullptr;
}

static std::string bandit_robbery_result_key( int mission_uid )
{
    return "radio_meeting_robbery_result_" + std::to_string( mission_uid );
}

static std::string bandit_robbery_contact_key( int mission_uid )
{
    return "radio_meeting_robbery_contact_" + std::to_string( mission_uid );
}

static std::string bandit_robbery_separation_key( int mission_uid )
{
    return "radio_meeting_robbery_separation_" + std::to_string( mission_uid );
}

bool radio_meeting::camp_combat_active( int mission_uid )
{
    const auto *result = get_globals().maybe_get_global_value( bandit_robbery_result_key( mission_uid ) );
    return result && result->is_str() && result->str() == "fight";
}

bool radio_meeting::camp_member_fighting( const Character &player, const npc &who )
{
    if( !player.is_avatar() || who.get_attitude() != NPCATT_KILL ) {
        return false;
    }
    const auto *order = who.maybe_get_value( camp_order );
    if( !order || !order->is_dbl() ) {
        return false;
    }
    const int uid = static_cast<int>( order->dbl() );
    const mission *quest = mission::find( uid, true );
    return quest && quest->get_assigned_player_id() == player.getID() && camp_combat_active( uid );
}

bool radio_meeting::camp_member_leaving( const Character &player, const npc &who )
{
    const auto *order = who.maybe_get_value( camp_order );
    if( !player.is_avatar() || who.is_enemy() || !order || !order->is_dbl() ) {
        return false;
    }
    const int uid = static_cast<int>( order->dbl() );
    const auto *result = get_globals().maybe_get_global_value( bandit_robbery_result_key( uid ) );
    if( !result || !result->is_str() || result->str() == "fight" ) {
        return false;
    }
    const mission *quest = mission::find( uid, true );
    return quest && quest->get_assigned_player_id() == player.getID();
}

static void record_camp_contact( int mission_uid )
{
    get_globals().set_global_value( bandit_robbery_contact_key( mission_uid ),
                                    to_turn<int>( calendar::turn ) );
    get_globals().remove_global_value( bandit_robbery_separation_key( mission_uid ) );
}

static void trace_camp_combat_start( const mission &quest, std::string_view predicate,
                                    const Character &initiator, const Character &target )
{
    const char *opt_in = std::getenv( "OPENCLAW_HARNESS_RADIO_COMBAT_TRACE" );
    if( !opt_in || std::string_view( opt_in ) != "1" ) {
        return;
    }
    const char *run = std::getenv( "OPENCLAW_HARNESS_RUN_ID" );
    const char *bound = std::getenv( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID" );
    const char *sink = std::getenv( "OPENCLAW_HARNESS_SEMANTIC_TRACE_PATH" );
    if( !run || !*run || !bound || std::string_view( run ) != bound || !sink || !*sink ) {
        return;
    }
    static const std::string instance = std::to_string(
                                            std::chrono::system_clock::now().time_since_epoch().count() );
    std::ostringstream stream;
    JsonOut json( stream );
    const auto write_actor = [&]( std::string_view key, const Character &actor ) {
        json.member( key );
        json.start_object();
        json.member( "id", actor.getID().get_value() );
        json.member( "kind", actor.is_avatar() ? "avatar" : "npc" );
        json.member( "absolute_ms", actor.pos_abs().raw() );
        json.end_object();
    };
    json.start_object();
    json.member( "schema", "caol-radio-camp-combat-start-v1" );
    json.member( "event", "radio_camp_combat_started" );
    json.member( "run_id", run );
    json.member( "native_process_instance", instance );
    json.member( "game_turn", to_turn<int>( calendar::turn ) );
    json.member( "mission_uid", quest.get_id() );
    json.member( "speaker_id", quest.get_npc_id().get_value() );
    json.member( "predicate", predicate );
    write_actor( "initiator", initiator );
    write_actor( "target", target );
    json.end_object();
    write_native_diagnostic_event( stream.str(), false );
}

// Each caller has already checked that this encounter has not entered combat.
static void begin_camp_combat( mission &quest, std::string_view predicate,
                               const Character &initiator, const Character &target )
{
    get_globals().set_global_value( bandit_robbery_result_key( quest.get_id() ), "fight" );
    trace_camp_combat_start( quest, predicate, initiator, target );
    record_camp_contact( quest.get_id() );
    if( quest.in_progress() ) {
        quest.wrap_up();
    }
}

static void finish_camp_encounter( bandit_live_world::radio_camp_outing &outing,
                                  const char *result, const std::string &memory = {} )
{
    const int uid = outing.mission_uid;
    get_globals().set_global_value( bandit_robbery_result_key( uid ), result );
    get_globals().remove_global_value( bandit_robbery_contact_key( uid ) );
    get_globals().remove_global_value( bandit_robbery_separation_key( uid ) );
    outing.returning = true;
    for( const character_id id : outing.members ) {
        const auto who = overmap_buffer.find_npc( id );
        if( who && !who->is_dead_state() ) {
            end_bandit_cover( *who );
            if( who->is_enemy() ) {
                who->set_attitude( NPCATT_NULL );
            }
        }
    }
    if( !memory.empty() ) {
        if( const mission *quest = mission::find( uid, true ) ) {
            remember_meeting_event( *quest, memory );
        }
    }
}

static bool camp_member_fleeing( const npc &who )
{
    return who.get_attitude() == NPCATT_FLEE || who.get_attitude() == NPCATT_FLEE_TEMP;
}

static void engage_camp_member( npc &who, mission &quest )
{
    if( who.getID() == quest.get_npc_id() &&
        !radio_meeting::bandit_hail_claimed( who, quest.get_id() ) ) {
        radio_meeting::reveal_camp_speaker( who, quest );
    }
    if( !camp_member_fleeing( who ) ) {
        who.set_attitude( NPCATT_KILL );
    }
}

bool radio_meeting::note_camp_member_attacked( npc &who, const Character &attacker )
{
    const auto *order = who.maybe_get_value( camp_order );
    if( !order || !order->is_dbl() ) {
        return false;
    }
    const int uid = static_cast<int>( order->dbl() );
    mission *quest = mission::find( uid, true );
    if( !quest || !quest->get_radio_meeting() || quest->get_assigned_player_id() != get_avatar().getID() ) {
        return false;
    }
    const auto &sites = overmap_buffer.global_state.bandit_live_world.sites;
    const auto site = std::find_if( sites.begin(), sites.end(), [&]( const auto & camp ) {
        return camp.radio_outing && camp.radio_outing->mission_uid == uid && !camp.radio_outing->returning &&
               uses_camp_reveal( camp ) && std::find( camp.radio_outing->members.begin(),
                       camp.radio_outing->members.end(), who.getID() ) != camp.radio_outing->members.end();
    } );
    if( site == sites.end() ) {
        return false;
    }
    if( camp_combat_active( uid ) ) {
        record_camp_contact( uid );
    } else {
        begin_camp_combat( *quest, "camp_member_attacked", attacker, who );
    }
    if( who.getID() == quest->get_npc_id() && !bandit_hail_claimed( who, uid ) ) {
        reveal_camp_speaker( who, *quest );
    }
    return true;
}

void radio_meeting::remember_arrival_vehicle( avatar &player )
{
    map &here = get_map();
    vehicle *used = nullptr;
    if( player.in_vehicle ) {
        const auto seat = here.veh_at( player.pos_bub( here ) ).part_with_feature( VPFLAG_BOARDABLE,
                          false );
        if( seat && seat->get_passenger() == &player ) {
            used = &seat->vehicle();
        }
    } else if( player.get_grab_type() == object_type::VEHICLE ) {
        used = veh_pointer_or_null( here.veh_at( player.pos_bub( here ) + player.grab_point ) );
    }
    if( !used ) {
        return;
    }
    if( !used->maybe_get_value( arrival_vehicle ) ) {
        used->set_value( arrival_vehicle, std::to_string( generate_next_item_uid() ) );
    }
    player.set_value( arrival_vehicle, used->get_value( arrival_vehicle ).str() );
    player.set_value( arrival_position, player.pos_abs() );
}

vehicle *radio_meeting::bandit_robbery_vehicle( const avatar &player, const npc &speaker )
{
    const auto *site = revealed_camp_site( player, speaker );
    const auto id = player.maybe_get_value( arrival_vehicle );
    if( !site || !id || !id->is_str() ) {
        return nullptr;
    }
    const auto *quest = mission::find( site->radio_outing->mission_uid, true );
    if( !quest->get_radio_meeting() ) {
        return nullptr;
    }
    const tripoint_abs_omt arrived = order_position( player, arrival_position );
    if( arrived != player.pos_abs_omt() && arrived != quest->get_radio_meeting()->waiting_tile ) {
        return nullptr;
    }
    map &here = get_map();
    const int z = player.posz();
    const int size = here.getmapsize();
    vehicle *matched = nullptr;
    for( const wrapped_vehicle &entry : here.get_vehicles( tripoint_bub_ms( 0, 0, z ),
            tripoint_bub_ms( size * SEEX - 1, size * SEEY - 1, z ) ) ) {
        const auto *identity = entry.v->maybe_get_value( arrival_vehicle );
        if( identity && identity->is_str() && identity->str() == id->str() ) {
            if( matched ) {
                return nullptr; // A copied or split vehicle must not redirect the surrender.
            }
            matched = entry.v;
        }
    }
    return matched;
}

bool radio_meeting::settle_camp_reveal( avatar &player, npc &speaker, bool pay )
{
    auto *site = revealed_camp_site( player, speaker );
    if( !site || speaker.is_dead_state() ) {
        return false;
    }
    auto &outing = *site->radio_outing;
    const std::string result_key = bandit_robbery_result_key( outing.mission_uid );
    if( get_globals().maybe_get_global_value( result_key ) ) {
        return false;
    }
    if( pay ) {
        if( bandit_live_world::profile_for_site_kind( site->site_kind ) !=
            bandit_live_world::hostile_site_profile::camp_style ||
            !npc_trading::complete_robbery_to_stash( speaker, player,
                bandit_robbery_vehicle( player, speaker ), site->anchor ) ) {
            return false;
        }
        finish_camp_encounter( outing, "paid", _( "You met and robbed them." ) );
        // Give the crew their homeward orders before the next local NPC turn.
        for( const character_id id : outing.members ) {
            const auto *member = site->find_member( id );
            const auto who = overmap_buffer.find_npc( id );
            if( member && member->state == bandit_live_world::member_state::outbound &&
                who && !who->is_dead_state() && !who->is_player_ally() ) {
                who->set_attitude( NPCATT_NULL );
                service_camp_route( *who, project_to<coords::omt>( member->home_spawn_tile ) );
            }
        }
        return true;
    }
    mission *quest = mission::find( outing.mission_uid, true );
    begin_camp_combat( *quest, "reveal_settlement", speaker, player );
    speaker.set_attitude( NPCATT_KILL );
    return true;
}

void radio_meeting::service_camp_combat( avatar &player )
{
    const map &here = get_map();
    const int now = to_turn<int>( calendar::turn );
    for( auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        if( !site.radio_outing || site.radio_outing->returning || site.radio_outing->members.empty() ||
            !uses_camp_reveal( site ) ) {
            continue;
        }
        auto &outing = *site.radio_outing;
        const int uid = outing.mission_uid;
        if( !camp_combat_active( uid ) ) {
            continue;
        }
        mission *quest = mission::find( uid, true );
        if( !quest || quest->get_assigned_player_id() != player.getID() ) {
            continue;
        }
        const auto locally_observed = [&]( const npc &who ) {
            return who.is_active() && here.inbounds( who.pos_abs() );
        };
        const auto sees_player = [&]( const npc &who ) {
            return locally_observed( who ) && !who.in_sleep_state() && who.sees( here, player );
        };
        npc *speaker = g->find_npc( outing.members.front() );
        camp_members local_members;
        camp_members visible_fighters;
        bool contact = false;
        bool uncertain_contact = false;
        bool survivors = false;
        bool all_fleeing = true;
        for( const character_id id : outing.members ) {
            const auto *member = site.find_member( id );
            if( member && ( member->state == bandit_live_world::member_state::dead ||
                            member->state == bandit_live_world::member_state::orphaned ) ) {
                continue;
            }
            const auto who = overmap_buffer.find_npc( id );
            if( who && member && member->state == bandit_live_world::member_state::outbound &&
                !who->is_dead_state() ) {
                restore_camp_speaker_order( *who, *quest );
            }
            if( who && ( who->is_dead_state() || !matches_mission_value( *who, camp_order, uid ) ) ) {
                continue;
            }
            survivors = true;
            if( !who || !locally_observed( *who ) ) {
                // Unloading an actor does not establish that they lost contact.
                uncertain_contact |= !who || rl_dist( who->pos_abs(), player.pos_abs() ) <= MAX_VIEW_DISTANCE;
                all_fleeing = false;
                continue;
            }
            local_members.push_back( who.get() );
            all_fleeing &= camp_member_fleeing( *who );
            if( who->get_attitude() == NPCATT_KILL ) {
                if( who->is_guarding() ) {
                    // Saves made before Fight released guard posts can still have both states.
                    who->set_attitude( NPCATT_KILL );
                }
                visible_fighters.push_back( who.get() );
            }
            if( who.get() == speaker && who->is_player_ally() &&
                who->pos_abs_omt() == player.pos_abs_omt() ) {
                contact = true;
            } else {
                contact |= sees_player( *who );
            }
        }
        if( !survivors ) {
            finish_camp_encounter( outing, "crew_lost" );
            continue;
        }
        if( all_fleeing ) {
            finish_camp_encounter( outing, "crew_fled", _( "You fought and had to retreat." ) );
            continue;
        }
        for( npc *who : local_members ) {
            if( who->in_sleep_state() ) {
                continue;
            }
            const bool saw_confrontation = std::any_of( visible_fighters.begin(), visible_fighters.end(),
            [&]( const npc * fighter ) {
                return fighter != who && who->sees( here, *fighter );
            } );
            if( saw_confrontation || ( who != speaker && sees_player( *who ) ) ) {
                engage_camp_member( *who, *quest );
            } else if( speaker && who != speaker && !speaker->is_dead_state() &&
                       locally_observed( *speaker ) ) {
                bring_bandit_to_speaker( *who, *speaker );
            }
        }
        const std::string separation_key = bandit_robbery_separation_key( uid );
        if( contact ) {
            record_camp_contact( uid );
        } else if( uncertain_contact ) {
            get_globals().remove_global_value( separation_key );
        } else if( const auto *since = get_globals().maybe_get_global_value( separation_key );
                   since && since->is_dbl() ) {
            if( now - since->dbl() >= to_turns<int>( 5_minutes ) ) {
                finish_camp_encounter( outing, "escaped", _( "You fought and they got away." ) );
            }
        } else {
            get_globals().set_global_value( separation_key, now );
        }
    }
}

void radio_meeting::note_bandit_conversation_closed( const avatar &player, npc &speaker )
{
    const auto *outing = split_camp_outing( player, speaker );
    if( !outing || bandit_regrouping( speaker, outing->mission_uid ) ) {
        return;
    }
    speaker.set_value( camp_regroup, outing->mission_uid );
    for( size_t i = 1; i < outing->members.size(); ++i ) {
        const auto crew = overmap_buffer.find_npc( outing->members[i] );
        if( crew && !crew->is_dead_state() && !crew->is_player_ally() ) {
            service_camp_route( *crew, speaker.pos_abs_omt() );
        }
    }
}

static void approach_radio_contact( npc &who, const tripoint_bub_ms &target )
{
    const map &here = get_map();
    const auto position = who.pos_bub( here );
    if( !calendar::once_every( 5_turns ) || !here.inbounds( position ) || !here.inbounds( target ) ) {
        return;
    }
    const auto post = who.get_guard_post();
    if( post && rl_dist( here.get_bub( *post ), target ) <= 1 && here.get_bub( *post ) != target &&
        !who.path.empty() ) {
        return;
    }
    const auto npc_avoid = who.get_path_avoid();
    const auto avoid = [&]( const tripoint_bub_ms &tile ) {
        return here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, tile ) || npc_avoid( tile );
    };
    // Choose a reachable square next to the contact and let native guard movement walk there.
    for( const tripoint_bub_ms &tile : here.points_in_radius( target, 1 ) ) {
        if( tile == target || !here.inbounds( tile ) || !here.passable( tile ) || avoid( tile ) ) {
            continue;
        }
        auto route = here.route( position, pathfinding_target::point( tile ),
                                 who.get_pathfinding_settings( true ), avoid );
        if( !route.empty() ) {
            hold_camp_member( who );
            who.set_guard_pos( here.get_abs( tile ) );
            who.path = std::move( route );
            return;
        }
    }
}

bool radio_meeting::bring_bandit_to_speaker( npc &who, const npc &speaker )
{
    if( !who.is_active() || who.is_dead_state() || who.is_enemy() || !speaker.is_active() ) {
        return false;
    }
    const map &here = get_map();
    const auto target = speaker.pos_bub( here );
    const auto position = who.pos_bub( here );
    if( position.z() == target.z() && rl_dist( position, target ) <= 1 && who.sees( here, speaker ) ) {
        if( who.has_omt_destination() || who.get_guard_post() != who.pos_abs() ) {
            hold_camp_member( who );
        }
        return true;
    }
    if( position.z() == target.z() ) {
        approach_radio_contact( who, target );
    }
    return false;
}

static bool is_cannibal_camp_member( const npc &speaker )
{
    const auto &sites = overmap_buffer.global_state.bandit_live_world.sites;
    return std::any_of( sites.begin(), sites.end(), [&]( const bandit_live_world::site_record &site ) {
        return !site.retired_empty_site && site.find_member( speaker.getID() ) &&
               bandit_live_world::profile_for_site_kind( site.site_kind ) ==
               bandit_live_world::hostile_site_profile::cannibal_camp;
    } );
}

static mission *pending_handoff( const avatar &player, const npc &speaker )
{
    if( speaker.is_dead_state() || speaker.is_hallucination() || speaker.is_enemy() ||
        speaker.get_attitude() == NPCATT_WAIT_FOR_LEAVE || speaker.get_attitude() == NPCATT_RECOVER_GOODS ||
        speaker.in_sleep_state() || speaker.is_mute() || player.is_dead_state() ||
        player.is_deaf() || player.is_mute() ) {
        return nullptr;
    }
    const auto missions = player.get_active_missions();
    const auto agreement = std::find_if( missions.begin(), missions.end(), [&]( const mission *quest ) {
        return quest->in_progress() && quest->get_npc_id() == speaker.getID() &&
               quest->get_assigned_player_id() == player.getID() && quest->get_radio_meeting() &&
               !quest->get_radio_meeting()->delivered;
    } );
    if( agreement == missions.end() ) {
        return nullptr;
    }
    if( is_cannibal_camp_member( speaker ) ) {
        const auto *outing = split_camp_outing( player, speaker );
        if( !outing || outing->mission_uid != ( *agreement )->get_id() ||
            radio_meeting::camp_combat_active( outing->mission_uid ) ) {
            return nullptr;
        }
    }
    return *agreement;
}

std::optional<radio_meeting::handoff_greeting> radio_meeting::greet_handoff(
    avatar &player, const npc &speaker )
{
    const mission *quest = pending_handoff( player, speaker );
    if( !quest ) {
        return std::nullopt;
    }
    static const std::vector<translation> goods_greetings = {
        to_translation( "You're the voice from the radio? I'm glad you're human. Did you bring what we talked about?" ),
        to_translation( "It's good to put a face to the voice. Have you got what we agreed on?" ),
        to_translation( "You made it. I was starting to think I'd be out here all day. Did you find the supplies?" ),
        to_translation( "Hey. It was me on the radio. Were you able to bring anything?" )
    };
    static const std::vector<translation> company_greetings = {
        to_translation( "You're the voice from the radio? It's good to finally meet you." ),
        to_translation( "You made it. I'm glad there's a real person on the other end of that thing." )
    };
    const auto &goods = quest->get_radio_meeting()->goods;
    if( goods.empty() ) {
        return handoff_greeting{ random_entry( company_greetings ).translated(),
                                 supplies_brought::none_promised };
    }
    const bool named_pemmican = std::any_of( goods.begin(), goods.end(), []( const term &line ) {
        return !line.accepted_items.empty();
    } );
    std::map<itype_id, int64_t> planned;
    const auto carried = allocate_handoff_goods( player, speaker, goods,
    [&]( const item_location &source, int portions ) {
        if( named_pemmican ) {
            const itype_id &id = source->typeId();
            if( id == pemmican || id == pemmican_veggy || id == pemmican_meat ) {
                planned[id] += portions;
            }
        }
        return portions;
    } );
    std::string greeting = random_entry( goods_greetings ).translated();
    for( const auto &[id, count] : planned ) {
        const std::string name = id == pemmican ? _( "regular pemmican" ) :
                                 id == pemmican_veggy ? _( "vegetarian pemmican" ) :
                                 _( "meat-only pemmican" );
        greeting += '\n' + string_format( _( "Ready to offer: %1$d × %2$s." ), count, name );
    }
    return handoff_greeting{ std::move( greeting ), measure_handoff_goods( goods, carried ) };
}

int npc_promises::unit_credit( const npc &who, const item &goods,
                              const radio_meeting::term &terms )
{
    return credit_per_portion( terms, goods, who );
}

int npc_promises::handover( npc &who, const radio_meeting::term &goods )
{
    avatar &player = get_avatar();
    const auto credit = allocate_handoff_goods( player, who, { goods },
    [&]( item_location &source, int portions ) {
        return transfer_handoff_goods( player, source, who, portions );
    } );
    if( credit.front() > 0 ) {
        player.invalidate_weight_carried_cache();
        player.invalidate_inventory_validity_cache();
        player.invalidate_crafting_inventory();
        who.invalidate_inventory_validity_cache();
    }
    return credit.front();
}

std::string radio_meeting::settle_handoff( avatar &player, npc &speaker, bool give_goods )
{
    mission *pending = pending_handoff( player, speaker );
    if( !pending ) {
        return {};
    }
    mission &quest = *pending;
    offer meeting = *quest.get_radio_meeting();
    if( give_goods && !meeting.goods.empty() ) {
        meeting.delivered = allocate_handoff_goods( player, speaker, meeting.goods,
        [&]( item_location & source, int portions ) {
            return transfer_handoff_goods( player, source, speaker, portions );
        } );
    } else {
        meeting.delivered.emplace( meeting.goods.size(), 0 );
    }
    const supplies_brought delivered = measure_handoff_goods( meeting.goods, *meeting.delivered );
    if( delivered == supplies_brought::all || delivered == supplies_brought::some ) {
        player.invalidate_weight_carried_cache();
        player.invalidate_inventory_validity_cache();
        player.invalidate_crafting_inventory();
        speaker.invalidate_inventory_validity_cache();
    }
    quest.set_radio_meeting( std::move( meeting ) );
    if( owned_traveler_mission( speaker ) == &quest ) {
        // Reaching the real handoff establishes the voice. A shared camp station
        // can change operators and never identifies a person by itself.
        radio_memory::identify_traveler( player.getID(), speaker.getID() );
        release_traveler( speaker );
    }
    auto &assigned = speaker.chatbin.missions_assigned;
    assigned.erase( std::remove( assigned.begin(), assigned.end(), &quest ), assigned.end() );
    if( speaker.chatbin.mission_selected == &quest ) {
        speaker.chatbin.mission_selected = nullptr;
    }
    // An old stranger greeting can be saved before the handoff. Start the
    // post-delivery greeting from neutral and let the new opinion guide it.
    if( speaker.get_attitude() == NPCATT_MUG && radio_contacts::is_lone_traveler( speaker ) ) {
        speaker.set_attitude( NPCATT_NULL );
    }
    if( delivered == supplies_brought::all || delivered == supplies_brought::none_promised ) {
        quest.wrap_up();
        if( delivered == supplies_brought::none_promised ) {
            return _( "Glad you made it." );
        }
        remember_meeting_event( quest, _( "You met and got the goods." ) );
        speaker.op_of_u.trust += 2;
        speaker.op_of_u.value += 1;
        return _( "You brought everything. Thanks for coming through." );
    }
    quest.fail();
    if( delivered == supplies_brought::some ) {
        remember_meeting_event( quest, _( "You met and got some of the goods." ) );
        speaker.op_of_u.trust -= 1;
        speaker.op_of_u.value += 1;
        return _( "I was counting on the rest, but this helps." );
    }
    remember_meeting_event( quest, _( "You met and they wasted your time." ) );
    speaker.op_of_u.trust -= 2;
    speaker.op_of_u.anger += 1;
    return _( "I came all this way for nothing?" );
}

bool radio_meeting::has_traveler_order( const npc &who )
{
    return !who.is_player_ally() && who.maybe_get_value( order_mission );
}

bool radio_meeting::has_camp_order( const npc &who )
{
    const auto uid = who.maybe_get_value( camp_order );
    if( who.is_player_ally() || !uid || !uid->is_dbl() ) {
        return false;
    }
    const mission *quest = mission::find( static_cast<int>( uid->dbl() ), true );
    if( quest && quest->in_progress() ) {
        return true;
    }
    // The quest can close while the outing still owns the crew's return.
    const auto &sites = overmap_buffer.global_state.bandit_live_world.sites;
    return std::any_of( sites.begin(), sites.end(), [&]( const bandit_live_world::site_record &site ) {
        return site.radio_outing && site.radio_outing->mission_uid == uid->dbl() &&
               std::find( site.radio_outing->members.begin(), site.radio_outing->members.end(),
                          who.getID() ) != site.radio_outing->members.end();
    } );
}

bool radio_meeting::owns_travel_goal( const npc &who )
{
    if( !who.is_travelling() || !who.has_omt_destination() || who.omt_path.empty() ||
        who.omt_path.front() != who.goal || who.is_player_ally() ) {
        return false;
    }
    if( owned_traveler_mission( who ) ) {
        return who.goal == order_position( who, who.maybe_get_value( order_returning ) ?
                                           order_origin : order_waiting_tile );
    }
    const auto *order = who.maybe_get_value( camp_order );
    if( !order || !order->is_dbl() ) {
        return false;
    }
    for( const bandit_live_world::site_record &site :
         overmap_buffer.global_state.bandit_live_world.sites ) {
        const auto &outing = site.radio_outing;
        if( !outing || outing->mission_uid != order->dbl() ||
            std::find( outing->members.begin(), outing->members.end(), who.getID() ) ==
            outing->members.end() ) {
            continue;
        }
        const auto *member = site.find_member( who.getID() );
        if( !member ) {
            return false;
        }
        if( outing->returning ) {
            return who.goal == project_to<coords::omt>( member->home_spawn_tile );
        }
        const mission *quest = mission::find( outing->mission_uid, true );
        if( !quest || !quest->in_progress() || !quest->get_radio_meeting() ||
            camp_combat_active( outing->mission_uid ) ) {
            return false;
        }
        return who.goal == ( !outing->split ? outing->split_tile :
                             quest->get_npc_id() == who.getID() ?
                             quest->get_radio_meeting()->waiting_tile : outing->hiding_tile );
    }
    return false;
}

bool radio_meeting::detour_outbound_camp_step( npc &who )
{
    const auto *order = who.maybe_get_value( camp_order );
    if( !order || !order->is_dbl() || who.is_player_ally() || who.omt_path.empty() ) {
        return false;
    }
    const auto next = std::find_if( who.path.begin(), who.path.end(), [&]( const tripoint_bub_ms &step ) {
        return step != who.pos_bub();
    } );
    if( next == who.path.end() ) {
        return false;
    }
    const map &here = get_map();
    const tripoint_abs_omt origin = who.pos_abs_omt();
    const tripoint_abs_omt landing = project_to<coords::omt>( here.get_abs( *next ) );
    if( landing == origin || landing.z() != origin.z() ) {
        return false;
    }
    const int uid = static_cast<int>( order->dbl() );
    const mission *quest = mission::find( uid, true );
    if( !quest || !quest->in_progress() || camp_combat_active( uid ) ) {
        return false;
    }
    const auto &sites = overmap_buffer.global_state.bandit_live_world.sites;
    const auto site = std::find_if( sites.begin(), sites.end(), [&]( const auto & camp ) {
        return camp.radio_outing && camp.radio_outing->mission_uid == uid;
    } );
    if( site == sites.end() || site->radio_outing->returning ) {
        return false;
    }
    const auto speaker = overmap_buffer.find_npc( quest->get_npc_id() );
    if( !speaker || bandit_regrouping( *speaker, uid ) ) {
        return false;
    }
    local_camp_threats threats = read_local_camp_threats( who );
    omt_set danger = nearby_meetup_monsters( who ).severe;
    threats.approaches.merge( danger );
    const bool threat_in_way = threats.approaches.count( landing ) > 0;
    const tripoint_bub_ms endpoint = who.path.back();
    const tripoint_abs_omt endpoint_omt = project_to<coords::omt>( here.get_abs( endpoint ) );
    const bool city_shortcut = surface_city_tile( landing ) && !surface_city_tile( origin ) &&
                               !surface_city_tile( who.omt_path.back() ) && !surface_city_tile( endpoint_omt );
    if( !threat_in_way && !city_shortcut ) {
        return false;
    }

    // A diagonal coarse leg can cut a corner. Try the same waypoint using the
    // actual walking path around the threat or city.
    if( threats.approaches.count( endpoint_omt ) == 0 ) {
        const auto native_avoid = who.get_path_avoid();
        auto route = here.route( who.pos_bub(), pathfinding_target::point( endpoint ),
                                 who.get_pathfinding_settings(), [&]( const tripoint_bub_ms &point ) {
            const tripoint_abs_omt tile = project_to<coords::omt>( here.get_abs( point ) );
            return ( tile != origin && ( threats.approaches.count( tile ) ||
                                         ( city_shortcut && surface_city_tile( tile ) ) ) ) ||
                   native_avoid( point );
        } );
        if( !route.empty() ) {
            who.path = std::move( route );
            return true;
        }
    }
    // City avoidance is a preference. A necessary local crossing remains usable.
    if( !threat_in_way ) {
        return false;
    }

    // The old physical leg cannot avoid the threat. Exclude its waypoint so a
    // coarse replan will not immediately issue the same leg.
    threats.approaches.insert( who.omt_path.back() );
    const tripoint_abs_omt destination = who.goal;
    service_camp_route( who, destination, &threats.approaches, route_policy::outbound_camp );
    return true;
}

bool radio_meeting::move_between_floors( npc &who, int funded_moves )
{
    if( ( !has_camp_order( who ) && !has_traveler_order( who ) ) || who.omt_path.empty() ) {
        return false;
    }
    const tripoint_abs_omt from = who.pos_abs_omt();
    auto next = who.omt_path.rbegin();
    if( *next == from ) {
        ++next;
    }
    if( next == who.omt_path.rend() || next->xy() != from.xy() ||
        std::abs( next->z() - from.z() ) != 1 ||
        overmap_travel_step_valid( from, *next, overmap_path_params::for_npc() ) ) {
        return false;
    }
    const tripoint_abs_omt destination = *next;
    if( who.omt_path.back() == from ) {
        who.omt_path.pop_back();
    }
    who.path.clear();
    physical_navigation::move_npc_toward_floor( who, destination, funded_moves );
    if( who.pos_abs_omt() == who.goal ) {
        who.reach_omt_destination();
    }
    return true;
}

bool radio_meeting::approach_floor_connection( npc &who )
{
    if( ( !has_traveler_order( who ) && !has_camp_order( who ) ) || who.omt_path.size() < 2 ) {
        return false;
    }
    const tripoint_abs_omt &approach = who.omt_path.back();
    const tripoint_abs_omt &landing = who.omt_path[who.omt_path.size() - 2];
    if( approach.z() != who.posz() || approach.xy() != landing.xy() ||
        std::abs( approach.z() - landing.z() ) != 1 ||
        overmap_travel_step_valid( approach, landing, overmap_path_params::for_npc() ) ) {
        return false;
    }
    if( const auto entry = physical_navigation::npc_floor_approach_entry( who, approach, landing ) ) {
        who.travel_overmap( *entry );
    }
    return true;
}

bool radio_meeting::handle_camp_arrival( npc &who )
{
    if( !has_camp_order( who ) || who.goal != who.pos_abs_omt() ) {
        return false;
    }
    hold_camp_member( who );
    for( auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        auto &outing = site.radio_outing;
        if( outing && outing->split && !outing->returning && outing->departure_turn < 0 &&
            outing->members.front() == who.getID() ) {
            const mission *quest = mission::find( outing->mission_uid, true );
            if( quest && quest->in_progress() && quest->get_radio_meeting() &&
                quest->get_radio_meeting()->waiting_tile == who.pos_abs_omt() &&
                ( outing->arrival_deadline_turn < 0 ||
                  to_turn<int>( calendar::turn ) <= outing->arrival_deadline_turn ) ) {
                outing->departure_turn = to_turn<int>( calendar::turn + meeting_wait );
            }
            break;
        }
    }
    return true;
}

void radio_meeting::append_travel_candidates( const avatar &player,
        std::vector<shared_ptr_fast<npc>> &candidates )
{
    const auto add = [&candidates]( const shared_ptr_fast<npc> &who ) {
        if( std::find( candidates.begin(), candidates.end(), who ) == candidates.end() ) {
            candidates.push_back( who );
        }
    };
    for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        if( !site.radio_outing ) {
            continue;
        }
        for( const character_id id : site.radio_outing->members ) {
            const auto who = overmap_buffer.find_npc( id );
            if( who && has_camp_order( *who ) ) {
                add( who );
            }
        }
    }
    for( const mission *quest : player.get_active_missions() ) {
        if( !quest->in_progress() || !quest->get_radio_meeting() ) {
            continue;
        }
        auto traveler = overmap_buffer.find_npc( quest->get_npc_id() );
        if( !traveler && !quest->get_radio_meeting()->waiting_tile.is_invalid() ) {
            overmap_buffer.get_npcs_near_omt( quest->get_radio_meeting()->waiting_tile,
                                            radio_contacts::radio_range_omt );
            traveler = overmap_buffer.find_npc( quest->get_npc_id() );
        }
        if( traveler && owned_traveler_mission( *traveler ) == quest ) {
            add( traveler );
        }
    }
    for( const auto &who : candidates ) {
        if( who && who->maybe_get_value( camp_order ) && !has_camp_order( *who ) ) {
            if( !who->is_player_ally() ) {
                hold_camp_member( *who );
            } else if( who->maybe_get_value( cover_faction ) && split_camp_outing( player, *who ) ) {
                // Native follower movement owns the actor until the reveal. Keep their camp order.
                continue;
            }
            who->remove_value( camp_order );
        }
    }
}

void radio_meeting::service_camp_outings()
{
    using bandit_live_world::member_state;
    service_queued_camp_meetings();
    for( auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        if( !site.radio_outing ) {
            continue;
        }
        auto &outing = *site.radio_outing;
        mission *quest = mission::find( outing.mission_uid, true );
        const auto *meeting = quest && quest->in_progress() && quest->get_radio_meeting() ?
                              &*quest->get_radio_meeting() :
                              nullptr;
        const int now = to_turn<int>( calendar::turn );
        if( outing.arrival_deadline_turn < 0 ) {
            outing.arrival_deadline_turn = to_turn<int>( calendar::turn + travel_window );
        }
        // Cold regions may contain members en route between the two known ends.
        if( std::any_of( outing.members.begin(), outing.members.end(), []( character_id id ) {
        return !overmap_buffer.find_npc( id );
        } ) ) {
            overmap_buffer.get_npcs_near_omt( site.anchor, radio_contacts::radio_range_omt +
                                             hiding_radius );
        }
        camp_members actors;
        npc *speaker = nullptr;
        std::vector<character_id> missing;
        for( const character_id id : outing.members ) {
            const auto *member = site.find_member( id );
            if( !member || member->state != member_state::outbound ) {
                continue;
            }
            const auto who = overmap_buffer.find_npc( id );
            if( !who ) {
                if( confirmed_camp_member_death( id ) ) {
                    bandit_live_world::update_member_state( site, id, member_state::dead,
                                                           "died on radio outing" );
                } else {
                    missing.push_back( id );
                }
                continue;
            }
            if( who->is_dead() ) {
                bandit_live_world::update_member_state( site, id, member_state::dead,
                                                       "died on radio outing" );
                who->remove_value( camp_order );
                continue;
            }
            if( who->is_player_ally() &&
                ( id != outing.members.front() || !bandit_regrouping( *who, outing.mission_uid ) ) ) {
                bandit_live_world::update_member_state( site, id, member_state::orphaned,
                                                       "joined the player during radio outing" );
                who->remove_value( camp_order );
                continue;
            }
            if( quest ) {
                restore_camp_speaker_order( *who, *quest );
            }
            who->reconcile_active_operation_sleep();
            actors.push_back( who.get() );
            if( id == outing.members.front() ) {
                speaker = who.get();
            }
        }
        const bool regrouping = speaker && bandit_regrouping( *speaker, outing.mission_uid );
        if( !outing.returning && meeting && speaker && outing.split && outing.departure_turn < 0 &&
            now <= outing.arrival_deadline_turn && speaker->pos_abs_omt() == meeting->waiting_tile ) {
            outing.departure_turn = to_turn<int>( calendar::turn + meeting_wait );
        }
        const int deadline = outing.departure_turn >= 0 ? outing.departure_turn :
                             outing.arrival_deadline_turn;
        if( !outing.returning && camp_combat_active( outing.mission_uid ) ) {
            if( actors.empty() && missing.empty() ) {
                finish_camp_encounter( outing, "crew_lost" );
            } else {
                npc *rally = speaker ? speaker : ( actors.empty() ? nullptr : actors.front() );
                for( npc *who : actors ) {
                    if( who != rally && !who->is_enemy() && !who->is_player_ally() ) {
                        service_camp_route( *who, rally->pos_abs_omt() );
                    }
                }
                continue;
            }
        }
        if( !outing.returning && regrouping && now >= deadline &&
            !bandit_hail_claimed( *speaker, outing.mission_uid ) ) {
            finish_camp_encounter( outing, "abandoned_before_combat",
                                   _( "You met them, but the ambush never happened." ) );
        }
        if( meeting && now >= deadline ) {
            if( !outing.returning && speaker ) {
                if( outing.departure_turn >= 0 ) {
                    finish_camp_encounter( outing, "missed", _( "You waited and they didn't show up." ) );
                } else {
                    finish_camp_encounter( outing, "unreached", _( "You never reached the spot." ) );
                }
            }
            quest->fail();
        }
        if( !outing.returning && ( ( !meeting && !regrouping ) ||
                                    ( !speaker && missing.empty() ) || now >= deadline ) ) {
            finish_camp_encounter( outing, "abandoned" );
        }
        if( outing.returning ) {
            for( const character_id id : missing ) {
                bandit_live_world::update_member_state( site, id, member_state::orphaned,
                                                       "unavailable when radio outing ended" );
            }
            for( npc *who : actors ) {
                const auto *member = site.find_member( who->getID() );
                end_bandit_cover( *who );
                if( who->is_player_ally() ) {
                    bandit_live_world::update_member_state( site, who->getID(), member_state::orphaned,
                                                           "joined the player during radio outing" );
                    who->remove_value( camp_order );
                    continue;
                }
                const tripoint_abs_omt home = project_to<coords::omt>( member->home_spawn_tile );
                if( who->pos_abs_omt() == home ) {
                    hold_camp_member( *who );
                    who->remove_value( camp_order );
                    bandit_live_world::update_member_state( site, who->getID(), member_state::at_home,
                                                           "returned from radio outing" );
                } else if( !service_camp_route( *who, home ) ) {
                    who->remove_value( camp_order );
                    bandit_live_world::update_member_state( site, who->getID(), member_state::orphaned,
                                                           "no safe route home after radio outing" );
                }
            }
            if( std::none_of( actors.begin(), actors.end(), []( const npc * who ) {
                return has_camp_order( *who );
            } ) ) {
                site.radio_outing.reset();
                if( quest && quest->in_progress() ) {
                    quest->fail();
                }
            }
            continue;
        }
        if( !missing.empty() || !speaker ) {
            continue;
        }
        camp_members crew;
        std::copy_if( actors.begin(), actors.end(), std::back_inserter( crew ),
        [speaker]( const npc * who ) {
            return who != speaker;
        } );
        if( regrouping ) {
            for( npc *who : crew ) {
                service_camp_route( *who, speaker->pos_abs_omt() );
            }
            continue;
        }
        const tripoint_abs_omt destination = meeting->waiting_tile;
        if( !outing.split ) {
            for( npc *who : actors ) {
                service_outbound_camp_route( *who, outing.split_tile );
            }
            if( !std::all_of( actors.begin(), actors.end(), [&]( const npc * who ) {
            return who->pos_abs_omt() == outing.split_tile;
            } ) ) {
                continue;
            }
            auto speaker_route = plan_camp_routes( { speaker }, destination );
            auto hiding_route = crew.empty() ? std::optional<camp_routes>( std::in_place ) : std::nullopt;
            if( !crew.empty() && overmap_buffer.is_safe( outing.hiding_tile ) &&
                !camp_horde_observed( crew, outing.hiding_tile, occupied_camp_horde_tiles( crew ) ) ) {
                hiding_route = plan_camp_routes( crew, outing.hiding_tile );
            }
            if( !crew.empty() ) {
                if( auto replacement = choose_hiding_spot( crew, destination, std::nullopt,
                                       outing.hiding_tile, route_policy::outbound_camp, hiding_route.has_value() ) ) {
                    outing.hiding_tile = replacement->tile;
                    hiding_route = std::move( replacement->routes );
                }
            }
            if( speaker_route && hiding_route ) {
                outing.split = true;
                send_camp_members( { speaker }, destination, std::move( *speaker_route ) );
                send_camp_members( crew, outing.hiding_tile, std::move( *hiding_route ) );
            }
            continue;
        }
        if( outing.departure_turn < 0 ) {
            service_outbound_camp_route( *speaker, destination );
        }
        if( crew.empty() ) {
            continue;
        }
        const omt_set local_hordes = occupied_camp_horde_tiles( crew );
        const bool hide_safe = overmap_buffer.is_safe( outing.hiding_tile ) &&
                               !camp_horde_observed( crew, outing.hiding_tile, local_hordes );
        bool warned = false;
        const bool can_stay = hide_safe && std::all_of( crew.begin(), crew.end(), [&]( npc * who ) {
            return service_outbound_camp_route( *who, outing.hiding_tile, &warned );
        } );
        if( can_stay && !warned ) {
            continue;
        }
        if( auto replacement = choose_hiding_spot( crew, destination, std::nullopt,
                               outing.hiding_tile, route_policy::outbound_camp, can_stay ) ) {
            outing.hiding_tile = replacement->tile;
            send_camp_members( crew, outing.hiding_tile, std::move( replacement->routes ) );
        } else if( !can_stay ) {
            for( npc *who : crew ) {
                hold_camp_member( *who );
            }
        }
    }
}

bool radio_meeting::handle_traveler_arrival( npc &who )
{
    if( !has_traveler_order( who ) || !owned_traveler_mission( who ) ) {
        return false;
    }
    if( who.maybe_get_value( order_returning ) ) {
        if( who.pos_abs_omt() == order_position( who, order_origin ) ) {
            finish_traveler_return( who );
        }
        return true;
    }
    const auto arrival_deadline = who.maybe_get_value( order_arrival_deadline );
    if( who.pos_abs_omt() == order_position( who, order_waiting_tile ) &&
        ( !arrival_deadline || !arrival_deadline->is_dbl() ||
          to_turn<int>( calendar::turn ) <= arrival_deadline->dbl() ) &&
        !who.maybe_get_value( order_deadline ) ) {
        who.set_value( order_deadline, to_turn<int>( calendar::turn + meeting_wait ) );
        who.omt_path.clear();
        who.path.clear();
        who.goal = npc::no_goal_point;
        who.guard_pos = who.pos_abs();
        who.clear_ai_guard_pos();
        who.set_mission( NPC_MISSION_GUARD );
    }
    // Native callers can also arrive here because they ran out of path.
    // Keep the order until the cadence can replan from the real position.
    return true;
}

void radio_meeting::service_traveler( npc &who )
{
    if( !who.maybe_get_value( order_mission ) ) {
        return;
    }
    const mission *quest = owned_traveler_mission( who );
    if( who.is_player_ally() || !quest ) {
        release_traveler( who );
        return;
    }

    who.reconcile_active_operation_sleep();
    const bool returning = who.maybe_get_value( order_returning ) != nullptr;
    const int now = to_turn<int>( calendar::turn );
    const auto deadline = who.maybe_get_value( order_deadline );
    if( !returning && deadline && deadline->is_dbl() ) {
        if( now >= deadline->dbl() ) {
            remember_meeting_event( *quest, _( "You waited and they didn't show up." ) );
            return_traveler( who );
        }
        return;
    }

    const tripoint_abs_omt target = order_position( who, returning ? order_origin : order_waiting_tile );
    const tripoint_abs_omt current = who.pos_abs_omt();
    if( !returning ) {
        const auto saved_arrival = who.maybe_get_value( order_arrival_deadline );
        const int arrival_deadline = saved_arrival && saved_arrival->is_dbl() ?
                                     static_cast<int>( saved_arrival->dbl() ) :
                                     to_turn<int>( calendar::turn + travel_window );
        if( !saved_arrival || !saved_arrival->is_dbl() ) {
            who.set_value( order_arrival_deadline, arrival_deadline );
        }
        if( now > arrival_deadline || ( now == arrival_deadline && current != target ) ) {
            remember_meeting_event( *quest, _( "You never reached the spot." ) );
            return_traveler( who );
            return;
        }
    }
    const omt_set danger = returning ? omt_set{} : nearby_meetup_monsters( who ).severe;
    if( danger.count( target ) != 0 ) {
        hold_camp_member( who );
        return;
    }
    if( current == target ) {
        handle_traveler_arrival( who );
        return;
    }
    const int sight_points = traveler_sight_points( who );
    if( follows_safe_radio_route( who, target, sight_points, &danger ) ) {
        return;
    }
    std::vector<tripoint_abs_omt> route = safe_radio_route( who, current, target, sight_points, &danger );
    if( !route.empty() ) {
        route_traveler( who, target, std::move( route ) );
    } else if( returning ) {
        finish_traveler_return( who );
    } else {
        hold_camp_member( who );
    }
}

radio_meeting::acceptance radio_meeting::accept( avatar &player,
        const radio_contacts::human_contact &contact, const character_id &speaker_id,
        int channel, offer proposal )
{
    if( !player.getID().is_valid() || !speaker_id.is_valid() || proposal.landmark.is_invalid() ) {
        return acceptance::unavailable;
    }
    const bool traveler = contact.role == radio_contacts::human_role::traveler;
    auto *camp = traveler ? nullptr :
                 overmap_buffer.global_state.bandit_live_world.find_site( contact.site_id );
    npc *speaker = radio_contacts::find_speaker( contact, player.pos_abs_omt(), channel, speaker_id );
    mission *existing = nullptr;
    for( mission *active : player.get_active_missions() ) {
        if( active->in_progress() && active->get_npc_id() == speaker_id && active->get_radio_meeting() ) {
            existing = active;
            break;
        }
    }
    if( existing ) {
        const offer &current = *existing->get_radio_meeting();
        const bool same_goods = std::equal( current.goods.begin(), current.goods.end(),
        proposal.goods.begin(), proposal.goods.end(), []( const term & lhs, const term & rhs ) {
            if( lhs.food_kcal > 0 || rhs.food_kcal > 0 ) {
                return lhs.food_kcal == rhs.food_kcal;
            }
            return lhs.item == rhs.item && lhs.amount == rhs.amount &&
                   lhs.water_ml == rhs.water_ml &&
                   lhs.accepted_items == rhs.accepted_items;
        } );
        const bool already_dispatched = camp && camp->radio_outing &&
                                        camp->radio_outing->mission_uid == existing->get_id();
        const bool already_queued = camp && camp->queued_radio_mission_uid == existing->get_id();
        if( current.landmark == proposal.landmark && same_goods ) {
            if( already_queued ) {
                return acceptance::queued;
            }
            if( speaker || already_dispatched ) {
                return acceptance::agreed;
            }
        }
        if( already_dispatched ) {
            return acceptance::unavailable;
        }
    }
    if( !mission_radio_meeting.is_valid() || ( !traveler &&
            ( !camp || !camp_can_eventually_dispatch( *camp ) ||
              ( camp->queued_radio_mission_uid > 0 &&
                ( !existing || camp->queued_radio_mission_uid != existing->get_id() ) ) ) ) ) {
        return acceptance::unavailable;
    }

    // The original speaker may have left home between making the offer and the player accepting.
    const auto find_confirmed_speaker = [&]() -> npc * {
        npc *ready = radio_contacts::find_speaker( contact, player.pos_abs_omt(), channel, speaker_id );
        if( ready || !camp ||
            !radio_contacts::can_reach_camp( contact, player.pos_abs_omt(), channel ) ) {
            return ready;
        }
        const auto who = overmap_buffer.find_npc( speaker_id );
        return who && can_keep_camp_speaker( *camp, *who ) ? who.get() : nullptr;
    };
    if( !speaker ) {
        speaker = find_confirmed_speaker();
    }
    if( !speaker || speaker->is_player_ally() ) {
        return acceptance::unavailable;
    }

    std::vector<tripoint_abs_omt> floor_geometry{ speaker->pos_abs_omt(), proposal.landmark };
    if( camp ) {
        const auto roster = camp->roster();
        for( const character_id id : roster.ready_concrete_ids ) {
            if( const auto body = overmap_buffer.find_npc( id ) ) {
                floor_geometry.push_back( body->pos_abs_omt() );
            }
        }
    }
    for( const tripoint_abs_omt &tile : floor_geometry ) {
        load_radio_floor_geometry( tile );
    }
    // Building mapgen can update the concrete camp roster.
    camp = traveler ? nullptr : overmap_buffer.global_state.bandit_live_world.find_site( contact.site_id );
    speaker = find_confirmed_speaker();
    if( !speaker || speaker->is_player_ally() ||
        ( !traveler && ( !camp || !can_keep_camp_speaker( *camp, *speaker ) ) ) ) {
        return acceptance::unavailable;
    }

    const bool queue_meeting = camp && ( !camp->can_start_radio_dispatch() ||
                               !radio_contacts::find_speaker( contact, player.pos_abs_omt(), channel,
                                       speaker_id ) );
    const tripoint_abs_omt source = queue_meeting ? camp->anchor : speaker->pos_abs_omt();
    meeting_route plan = plan_meeting_route( *speaker, source, proposal.landmark, traveler,
                         route_policy::ordinary, nearby_meetup_monsters( *speaker ) );
    if( plan.waiting_tile.is_invalid() ) {
        return plan.too_far ? acceptance::too_far : acceptance::unavailable;
    }
    proposal.waiting_tile = plan.waiting_tile;

    std::optional<camp_departure> departure;
    if( camp && !queue_meeting ) {
        if( !( departure = prepare_camp_departure( *camp, *speaker, proposal.waiting_tile, plan.steps ) ) ) {
            return acceptance::unavailable;
        }
    }
    mission *quest = existing ? existing : mission::reserve_new( mission_radio_meeting, speaker_id );
    const tripoint_abs_omt waiting_tile = proposal.waiting_tile;
    proposal.delivered.reset();
    quest->set_radio_meeting( std::move( proposal ) );
    if( !existing ) {
        quest->assign( player );
        speaker->chatbin.missions_assigned.push_back( quest );
    }
    if( departure ) {
        start_camp_departure( *camp, quest->get_id(), std::move( *departure ) );
        return acceptance::agreed;
    }
    if( queue_meeting ) {
        camp->queued_radio_mission_uid = quest->get_id();
        return acceptance::queued;
    }
    if( traveler ) {
        const bool preserve_wait = source == waiting_tile &&
                                   order_position( *speaker, order_waiting_tile ) == waiting_tile &&
                                   speaker->maybe_get_value( order_deadline ) &&
                                   !speaker->maybe_get_value( order_returning );
        // A renegotiated visit resumes the same trip from its original departure.
        if( !has_traveler_order( *speaker ) ) {
            speaker->set_value( order_origin, project_to<coords::ms>( source ) );
        }
        speaker->set_value( order_mission, quest->get_id() );
        speaker->set_value( order_waiting_tile, project_to<coords::ms>( waiting_tile ) );
        if( !preserve_wait ) {
            speaker->remove_value( order_deadline );
            speaker->set_value( order_arrival_deadline, to_turn<int>( calendar::turn + travel_window ) );
        }
        speaker->remove_value( order_returning );
        if( preserve_wait ) {
            return acceptance::agreed;
        }
    }
    route_traveler( *speaker, waiting_tile, std::move( plan.steps ) );
    speaker->set_attitude( NPCATT_NULL );
    if( waiting_tile == source ) {
        speaker->reach_omt_destination();
    }
    return acceptance::agreed;
}
