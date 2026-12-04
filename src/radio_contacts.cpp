#include "radio_contacts.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>

#include "avatar.h"
#include "bandit_live_world.h"
#include "bandit_camp_population.h"
#include "calendar.h"
#include "catacharset.h"
#include "city.h"
#include "enums.h"
#include "item.h"
#include "line.h"
#include "math_parser_diag_value.h"
#include "migo_population.h"
#include "radio_storm.h"
#include "npc.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "point.h"
#include "rng.h"
#include "translations.h"
#include "type_id.h"

namespace
{
using radio_contacts::human_role;
using radio_contacts::radio_range_omt;
constexpr int sketch_cell_size = 3;
constexpr int sketch_width = ( 2 * radio_range_omt + sketch_cell_size ) / sketch_cell_size;
constexpr int radio_range_sm = radio_range_omt * coords::map_squares_per( coords::omt ) /
                               coords::map_squares_per( coords::sm );
const itype_id itype_two_way_radio( "two_way_radio" );
const std::string radio_channel_key = "radio_channel";
const std::string radio_schedule_start_key = "radio_schedule_start";

unsigned int contact_seed( const std::string &contact_id )
{
    const auto *id = reinterpret_cast<const unsigned char *>( contact_id.c_str() );
    return static_cast<unsigned int>( djb2_hash( id ) );
}

unsigned int scheduled_channel_index( unsigned int seed, unsigned int channel,
                                      time_point start, time_point now )
{
    constexpr auto day_turns = to_turns<std::int64_t>( 1_days );
    constexpr auto minute_turns = to_turns<std::int64_t>( 1_minutes );
    constexpr auto minutes_per_day = to_minutes<unsigned int>( 1_days );
    const auto elapsed = to_turn<std::int64_t>( now ) - to_turn<std::int64_t>( start );
    cata_default_random_engine schedule( seed );
    const auto first_opportunity = static_cast<std::int64_t>( 1 + schedule() % minutes_per_day ) *
                                   minute_turns;
    // Replaying the contact's own rolls gives the same schedule after reload or time skips.
    for( auto opportunity = first_opportunity; opportunity <= elapsed; opportunity += day_turns ) {
        const auto roll = schedule() - schedule.min();
        if( roll % 3 == 0 ) {
            const auto offset = 1 + ( roll / 3 ) % ( radio_contacts::channel_count - 1 );
            channel = ( channel + offset ) % radio_contacts::channel_count;
        }
    }
    return channel;
}

unsigned int site_channel_index( const std::string &site_id, time_point now )
{
    const unsigned int seed = contact_seed( site_id );
    return scheduled_channel_index( seed, seed % radio_contacts::channel_count,
                                    calendar::start_of_game, now );
}

bool has_powered_radio( const npc &who )
{
    return who.has_item_with( []( const item & it ) {
        return it.typeId() == itype_two_way_radio && !it.is_broken() && it.ammo_remaining() > 0;
    } );
}

std::optional<int> saved_integer( const npc &who, const std::string &key, int minimum, int maximum )
{
    if( const diag_value *value = who.maybe_get_value( key ); value && value->is_dbl() ) {
        const double number = value->dbl();
        if( number >= minimum && number <= maximum && number == static_cast<int>( number ) ) {
            return static_cast<int>( number );
        }
    }
    return std::nullopt;
}

std::optional<int> saved_channel( const npc &who )
{
    return saved_integer( who, radio_channel_key, 1, radio_contacts::channel_count );
}

unsigned int traveler_channel_index( const npc &who, int channel, time_point now )
{
    const auto start = saved_integer( who, radio_schedule_start_key, std::numeric_limits<int>::min(),
                                      std::numeric_limits<int>::max() );
    const auto seed = contact_seed( "traveler:" + std::to_string( who.getID().get_value() ) );
    return scheduled_channel_index( seed, channel - 1,
                                    start ? time_point::from_turn( *start ) : calendar::start_of_game, now );
}
std::optional<human_role> camp_role( const bandit_live_world::site_record &site )
{
    if( site.retired_empty_site || site.site_id.empty() ) {
        return std::nullopt;
    }
    const auto profile = bandit_live_world::profile_for_site_kind( site.site_kind );
    if( profile == bandit_live_world::hostile_site_profile::camp_style ) {
        return human_role::bandit;
    }
    if( profile == bandit_live_world::hostile_site_profile::cannibal_camp ) {
        return human_role::cannibal;
    }
    return std::nullopt;
}

bool can_answer( const npc &who )
{
    return !who.is_dead_state() && !who.in_sleep_state() && !who.is_mute();
}

bool in_range( const tripoint_abs_omt &center, const tripoint_abs_omt &position )
{
    return square_dist( center.xy(), position.xy() ) <= radio_range_omt;
}
} // namespace

bool radio_contacts::is_lone_traveler( const npc &who )
{
    // The native random overmap spawn gives each traveler a solo faction.
    return who.get_fac_id().str().compare( 0, 5, "solo_" ) == 0 && !who.is_dead() &&
           !who.is_hallucination() && !who.has_companion_mission();
}

void radio_contacts::assign_traveler_channel( npc &who )
{
    if( is_lone_traveler( who ) && !saved_channel( who ) && has_powered_radio( who ) ) {
        who.set_value( radio_channel_key, rng( 1, channel_count ) );
        who.set_value( radio_schedule_start_key, to_turn<int>( calendar::turn ) );
    }
}

void radio_contacts::assign_nearby_traveler_channels( const tripoint_abs_omt &center )
{
    for( const auto &who : overmap_buffer.get_npcs_near_omt( center, radio_range_omt ) ) {
        assign_traveler_channel( *who );
    }
}

radio_contacts::human_channels radio_contacts::nearby_humans( const tripoint_abs_omt &center )
{
    human_channels result;
    const time_point now = calendar::turn;
    for( const overmap *region : overmap_buffer.get_loaded_overmaps_near(
             project_to<coords::sm>( center.xy() ), radio_range_sm ) ) {
        for( const auto &who : region->get_npcs() ) {
            const std::optional<int> channel = saved_channel( *who );
            if( channel && is_lone_traveler( *who ) && can_answer( *who ) &&
                in_range( center, who->pos_abs_omt() ) &&
                has_powered_radio( *who ) ) {
                const unsigned int frequency = traveler_channel_index( *who, *channel, now );
                result[frequency].push_back( { human_role::traveler, who->getID(), {} } );
            }
        }
    }
    for( const bandit_live_world::site_record &site :
         overmap_buffer.global_state.bandit_live_world.sites ) {
        const std::optional<human_role> role = camp_role( site );
        if( !role || !in_range( center, site.anchor ) ) {
            continue;
        }
        if( site.queued_radio_mission_uid <= 0 && site.can_start_radio_dispatch() &&
            bandit_live_world::owns_camp_radio( overmap_buffer.global_state.bandit_live_world, site ) ) {
            const unsigned int frequency = site_channel_index( site.site_id, now );
            result[frequency].push_back( { *role, {}, site.site_id } );
        }
    }
    for( auto &human_contacts : result ) {
        std::sort( human_contacts.begin(), human_contacts.end(),
        []( const human_contact & lhs, const human_contact & rhs ) {
            return std::tie( lhs.traveler, lhs.site_id ) < std::tie( rhs.traveler, rhs.site_id );
        } );
    }
    return result;
}

radio_contacts::scan_result radio_contacts::scan_nearby( const tripoint_abs_omt &center )
{
    scan_result result;
    result.humans = nearby_humans( center );
    for( std::size_t channel = 0; channel < result.humans.size(); ++channel ) {
        result.voices.set( channel, !result.humans[channel].empty() );
    }
    if( const auto storm = radio_storm::audible_signal( get_avatar(), center ) ) {
        result.voices.set( storm->channel - 1 );
    }
    const time_point now = calendar::turn;
    omt_find_params towers;
    towers.types.emplace_back( "mi-go_scout_tower_1", ot_match_type::type );
    towers.search_range = radio_range_omt;
    towers.existing_only = true;
    const migo_population::world_state &populations = overmap_buffer.global_state.migo_populations;
    for( const tripoint_abs_omt &anchor :
         overmap_buffer.find_all( tripoint_abs_omt( center.xy(), 0 ), towers ) ) {
        // The tower can broadcast before its residents are initialized. A cleared tower is quiet.
        const std::string site_id = "mi-go-tower:" + anchor.to_string_writable();
        const migo_population::site_record *site = populations.find( site_id );
        if( site && site->seed_committed && site->living_count() == 0 ) {
            continue;
        }
        const unsigned int channel = site_channel_index( site_id, now );
        result.voices.set( channel );
        result.migo_receivers[channel].push_back( anchor );
    }
    return result;
}

bool radio_contacts::can_reach_camp( const human_contact &contact, const tripoint_abs_omt &center,
                                    int channel )
{
    const auto *site = overmap_buffer.global_state.bandit_live_world.find_site( contact.site_id );
    return site && camp_role( *site ) == contact.role && in_range( center, site->anchor ) &&
           site_channel_index( contact.site_id, calendar::turn ) + 1 ==
           static_cast<unsigned int>( channel );
}

npc *radio_contacts::find_speaker( const human_contact &contact, const tripoint_abs_omt &center,
                                  int channel, character_id current_speaker )
{
    if( contact.role == human_role::traveler ) {
        if( current_speaker.is_valid() && contact.traveler != current_speaker ) {
            return nullptr;
        }
        const auto traveler = overmap_buffer.find_npc( contact.traveler );
        const auto assigned = traveler ? saved_channel( *traveler ) : std::nullopt;
        return assigned && is_lone_traveler( *traveler ) && can_answer( *traveler ) &&
               has_powered_radio( *traveler ) && in_range( center, traveler->pos_abs_omt() ) &&
               traveler_channel_index( *traveler, *assigned, calendar::turn ) + 1 ==
               static_cast<unsigned int>( channel ) ? traveler.get() : nullptr;
    }

    auto &world = overmap_buffer.global_state.bandit_live_world;
    if( !can_reach_camp( contact, center, channel ) ) {
        return nullptr;
    }
    const bandit_live_world::site_record *site = world.find_site( contact.site_id );
    const auto ready_speaker = [&]( const bandit_live_world::roster_view & roster ) -> npc * {
        if( !roster.valid ) {
            return nullptr;
        }
        for( const character_id id : roster.ready_concrete_ids ) {
            if( current_speaker.is_valid() && id != current_speaker ) {
                continue;
            }
            const auto who = overmap_buffer.find_npc( id );
            if( who && can_answer( *who ) &&
                ( who->pos_abs_omt() == site->anchor ||
                  std::find( site->footprint.begin(), site->footprint.end(),
                             who->pos_abs_omt() ) != site->footprint.end() ) ) {
                return who.get();
            }
        }
        return nullptr;
    };
    const bandit_live_world::roster_view roster = site->roster();
    npc *speaker = ready_speaker( roster );
    if( !speaker && !current_speaker.is_valid() && roster.valid && roster.unmaterialized_home_total > 0 &&
        materialize_camp_members( contact.site_id, 1 ) == 1 ) {
        speaker = ready_speaker( site->roster() );
    }
    return speaker;
}

radio_contacts::overmap_sketch radio_contacts::familiar_overmap( const tripoint_abs_omt &speaker )
{
    struct landmark_place {
        sketch_place place;
        std::optional<point_abs_omt> site_origin = std::nullopt;
    };
    struct sketch_cell {
        bool urban = false;
        bool deep_water = false;
        bool road = false;
        bool east_west = false;
        bool north_south = false;
        std::string label;
    };

    constexpr int width = sketch_width;
    const auto in_sketch = []( const point & offset ) {
        return offset.x * offset.x + offset.y * offset.y <= radio_range_omt * radio_range_omt;
    };
    const point_abs_omt center = speaker.xy();
    std::array<std::array<sketch_cell, width>, width> sketch;
    const auto cell_at = [&]( const point_abs_omt &position ) -> sketch_cell & {
        const point offset = ( position - center ).raw() + point( radio_range_omt, radio_range_omt );
        return sketch[offset.y / sketch_cell_size][offset.x / sketch_cell_size];
    };
    const point_abs_om first = project_to<coords::om>( center +
                               point( -radio_range_omt, -radio_range_omt ) );
    const point_abs_om last = project_to<coords::om>( center +
                              point( radio_range_omt, radio_range_omt ) );
    std::map<point_abs_om, const overmap *> regions;
    overmap_sketch result;
    result.first_tile = center - point( radio_range_omt, radio_range_omt );
    std::vector<sketch_place> towns;
    for( int y = first.y(); y <= last.y(); ++y ) {
        for( int x = first.x(); x <= last.x(); ++x ) {
            const point_abs_om position( x, y );
            const overmap *region = overmap_buffer.get_existing( position );
            regions.emplace( position, region );
            if( region ) {
                for( const city &town : region->cities ) {
                    const point_abs_omt location = project_combine( position, town.pos );
                    if( !town.name.empty() && in_sketch( ( location - center ).raw() ) ) {
                        towns.push_back( { location, town.name } );
                    }
                }
            }
        }
    }
    const auto nearby_first = [&]( const sketch_place & lhs, const sketch_place & rhs ) {
        return std::make_tuple( square_dist( center, lhs.position ), lhs.position ) <
               std::make_tuple( square_dist( center, rhs.position ), rhs.position );
    };
    std::sort( towns.begin(), towns.end(), nearby_first );

    std::vector<landmark_place> landmarks;
    for( int y = -radio_range_omt; y <= radio_range_omt; ++y ) {
        for( int x = -radio_range_omt; x <= radio_range_omt; ++x ) {
            const point offset( x, y );
            if( !in_sketch( offset ) ) {
                continue;
            }
            const point_abs_omt position = center + offset;
            point_abs_om region_pos;
            tripoint_om_omt local;
            std::tie( region_pos, local ) = project_remain<coords::om>( tripoint_abs_omt( position, 0 ) );
            const overmap *region = regions.at( region_pos );
            if( !region ) {
                continue;
            }
            const oter_id &terrain = region->ter( local );
            sketch_cell &cell = cell_at( position );
            using om_direction::type;
            if( terrain->get_travel_cost_type() == oter_travel_cost_type::water ) {
                cell.deep_water = true;
                const oter_id &overhead = region->ter( local + tripoint::above );
                if( overhead->has_flag( oter_flags::bridge ) &&
                    overhead->get_travel_cost_type() == oter_travel_cost_type::road ) {
                    const type direction = overhead->get_dir();
                    cell.road = true;
                    cell.east_west |= direction == type::east || direction == type::west;
                    cell.north_south |= direction == type::north || direction == type::south;
                }
            }
            if( is_road( terrain ) ) {
                cell.road = true;
                cell.east_west |= terrain->has_connection( type::east ) ||
                                  terrain->has_connection( type::west );
                cell.north_south |= terrain->has_connection( type::north ) ||
                                    terrain->has_connection( type::south );
            } else if( !cell.road && !cell.urban ) {
                cell.urban = region->is_in_city( local );
            }

            const std::string &terrain_type = terrain->get_type_id().str();
            if( terrain_type.compare( 0, 11, "campground_" ) == 0 || terrain_type == "trailhead" ||
                terrain_type.compare( 0, 14, "motel_entrance" ) == 0 || terrain_type == "bridgehead_ground" ||
                terrain_type == "radio_tower" || terrain_type == "s_gas_rural" ||
                terrain_type == "pump_station_1" || terrain_type == "pump_station_2" ) {
                landmark_place landmark{ { position, terrain->get_name( om_vision_level::full ) } };
                if( const auto origin = region->overmap_special_origin_at( local ) ) {
                    landmark.site_origin = project_combine( region_pos, origin->xy() );
                }
                landmarks.push_back( std::move( landmark ) );
            }
        }
    }
    std::sort( landmarks.begin(), landmarks.end(),
    [&]( const landmark_place & lhs, const landmark_place & rhs ) {
        return nearby_first( lhs.place, rhs.place );
    } );
    std::vector<landmark_place> keys;
    for( const landmark_place &landmark : landmarks ) {
        const bool duplicate = std::any_of( keys.begin(), keys.end(), [&]( const landmark_place &other ) {
            return landmark.place.name == other.place.name && ( landmark.site_origin || other.site_origin ?
                    landmark.site_origin == other.site_origin :
                    square_dist( landmark.place.position, other.place.position ) <= 2 );
        } );
        if( !duplicate ) {
            keys.push_back( landmark );
            if( keys.size() == 12 ) {
                break;
            }
        }
    }
    const auto mark_position = [&]( const point_abs_omt &position, const std::string &label ) {
        std::string &labels = cell_at( position ).label;
        if( !labels.empty() ) {
            labels += '/';
        }
        labels += label;
    };
    mark_position( center, "@" );
    for( size_t i = 0; i < towns.size(); ++i ) {
        mark_position( towns[i].position, "C" + std::to_string( i + 1 ) );
    }
    for( size_t i = 0; i < keys.size(); ++i ) {
        mark_position( keys[i].place.position, std::string( 1, static_cast<char>( 'A' + i ) ) );
    }

    // Expand columns that contain city labels without shifting their alignment between rows.
    std::array<size_t, width> column_widths;
    column_widths.fill( 1 );
    for( const auto &row : sketch ) {
        for( size_t i = 0; i < row.size(); ++i ) {
            column_widths[i] = std::max( column_widths[i], row[i].label.size() );
        }
    }

    std::ostringstream out;
    out << "North up.\n";
    std::ostringstream coordinate_map;
    coordinate_map << "North up. Columns increase east. Rows increase south.\n";
    for( int divisor : { 10, 1 } ) {
        coordinate_map << "   ";
        for( int x = 0; x < width; ++x ) {
            coordinate_map << ( x + 1 ) / divisor % 10 << std::string( column_widths[x] - 1, ' ' );
        }
        coordinate_map << '\n';
    }
    for( int y = 0; y < width; ++y ) {
        const auto &row = sketch[y];
        std::string line;
        for( size_t i = 0; i < row.size(); ++i ) {
            const sketch_cell &cell = row[i];
            if( !cell.label.empty() ) {
                line += cell.label;
                line.append( column_widths[i] - cell.label.size(), ' ' );
            } else if( !cell.road && cell.deep_water ) {
                line += 'X';
                line.append( column_widths[i] - 1, ' ' );
            } else if( !cell.road ) {
                line.append( column_widths[i], cell.urban ? ':' : ' ' );
            } else if( cell.east_west && !cell.north_south ) {
                line.append( column_widths[i], '-' );
            } else {
                line += cell.north_south && !cell.east_west ? '|' : '+';
                line.append( column_widths[i] - 1, ' ' );
            }
        }
        if( const size_t last_mark = line.find_last_not_of( ' ' ); last_mark != std::string::npos ) {
            out << line.substr( 0, last_mark + 1 );
        }
        out << '\n';
        coordinate_map << ( y < 9 ? "0" : "" ) << y + 1 << ' ' << line << '\n';
    }
    std::ostringstream legend;
    legend << "\nLegend\n"
           << "@       Your position. The caller's position is unknown.\n";
    if( !towns.empty() ) {
        legend << "City centers\n";
        for( size_t i = 0; i < towns.size(); ++i ) {
            legend << 'C' << i + 1 << "   " << towns[i].name << '\n';
        }
    }
    legend << ":       Urban area. Cities are dangerous.\n"
        << "-       East-west road.\n"
        << "|       North-south road.\n"
        << "+       Road bend, junction, or road segments sharing one cell.\n"
        << "X       Deep water. Impassable on foot.\n"
        << "blank   Open terrain, meadow, field.\n"
        << "\nFamiliar landmarks\n";
    if( keys.empty() ) {
        legend << "No known public meeting landmarks.\n";
    }
    for( size_t i = 0; i < keys.size(); ++i ) {
        legend << static_cast<char>( 'A' + i ) << "   " << keys[i].place.name << '\n';
        result.landmarks.push_back( std::move( keys[i].place ) );
    }
    result.text = out.str() + legend.str();
    result.coordinate_text = coordinate_map.str() + legend.str();
    return result;
}

radio_contacts::checked_reply radio_contacts::check_meeting_reply( const overmap_sketch &sketch,
        std::string speech, std::string_view proposal, const std::string &caller_message )
{
    const auto trim = []( std::string_view field ) {
        const size_t first = field.find_first_not_of( " \t\r\n" );
        return first == std::string_view::npos ? std::string_view{} :
               field.substr( first, field.find_last_not_of( " \t\r\n" ) - first + 1 );
    };
    proposal = trim( proposal );
    const size_t goods_start = proposal.find( ';' );
    std::string_view destination = trim( proposal.substr( 0, goods_start ) );
    if( destination.size() > 1 && destination.back() == '.' ) {
        destination.remove_suffix( 1 );
    }
    if( destination.size() >= 3 && ( ( destination.front() == destination.back() &&
                                       ( destination.front() == '"' || destination.front() == '\'' ) ) ||
                                     ( destination.front() == '[' && destination.back() == ']' ) ) ) {
        destination = trim( destination.substr( 1, destination.size() - 2 ) );
    }

    std::optional<point_abs_omt> tile;
    if( destination.size() == 1 ) {
        const int index = std::toupper( static_cast<unsigned char>( destination.front() ) ) - 'A';
        if( index >= 0 && static_cast<size_t>( index ) < sketch.landmarks.size() ) {
            tile = sketch.landmarks[index].position;
        }
    } else {
        if( destination.size() > 2 && destination.front() == '(' && destination.back() == ')' ) {
            destination = destination.substr( 1, destination.size() - 2 );
        }
        static const std::regex coordinates( R"(^[ \t]*([0-9]{1,2})[ \t]*,[ \t]*([0-9]{1,2})[ \t]*$)" );
        std::match_results<std::string_view::const_iterator> match;
        if( std::regex_match( destination.begin(), destination.end(), match, coordinates ) ) {
            const int column = std::stoi( match[1].str() );
            const int row = std::stoi( match[2].str() );
            if( column >= 1 && column <= sketch_width && row >= 1 && row <= sketch_width ) {
                const point offset( ( column - 1 ) * sketch_cell_size + sketch_cell_size / 2,
                                    ( row - 1 ) * sketch_cell_size + sketch_cell_size / 2 );
                tile = sketch.first_tile + offset;
            }
        }
    }
    if( !tile ) {
        return { _( "Where exactly? Can you give me a nearby reference?" ), {}, {}, true, {} };
    }
    return { std::move( speech ), tile,
             goods_start == std::string_view::npos ? std::string{} :
             std::string( proposal.substr( goods_start ) ), true, caller_message };
}
