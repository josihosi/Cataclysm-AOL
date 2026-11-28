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

#include "bandit_live_world.h"
#include "calendar.h"
#include "catacharset.h"
#include "city.h"
#include "enums.h"
#include "item.h"
#include "line.h"
#include "math_parser_diag_value.h"
#include "migo_population.h"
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

bool is_lone_traveler( const npc &who )
{
    // The native random overmap spawn gives each traveler a solo faction.
    return who.get_fac_id().str().compare( 0, 5, "solo_" ) == 0 && !who.is_dead() &&
           !who.is_hallucination() && !who.has_companion_mission();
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

radio_contacts::scan_result radio_contacts::scan_nearby( const tripoint_abs_omt &center )
{
    scan_result result;
    const time_point now = calendar::turn;
    for( const overmap *region : overmap_buffer.get_loaded_overmaps_near(
             project_to<coords::sm>( center.xy() ), radio_range_sm ) ) {
        for( const auto &who : region->get_npcs() ) {
            const std::optional<int> channel = saved_channel( *who );
            if( channel && is_lone_traveler( *who ) && can_answer( *who ) &&
                in_range( center, who->pos_abs_omt() ) &&
                has_powered_radio( *who ) ) {
                const unsigned int frequency = traveler_channel_index( *who, *channel, now );
                result.voices.set( frequency );
                result.humans[frequency].push_back( { human_role::traveler, who->getID(), {} } );
            }
        }
    }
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
    for( const bandit_live_world::site_record &site :
         overmap_buffer.global_state.bandit_live_world.sites ) {
        const std::optional<human_role> role = camp_role( site );
        if( !role || !in_range( center, site.anchor ) ) {
            continue;
        }
        // Ready abstract residents already belong to the camp's roster.
        const bandit_live_world::roster_view roster = site.roster();
        if( roster.valid && roster.ready_total > 0 ) {
            const unsigned int frequency = site_channel_index( site.site_id, now );
            result.voices.set( frequency );
            result.humans[frequency].push_back( { *role, {}, site.site_id } );
        }
    }
    for( auto &human_contacts : result.humans ) {
        std::sort( human_contacts.begin(), human_contacts.end(),
        []( const human_contact & lhs, const human_contact & rhs ) {
            return std::tie( lhs.traveler, lhs.site_id ) < std::tie( rhs.traveler, rhs.site_id );
        } );
    }
    return result;
}

npc *radio_contacts::find_speaker( const human_contact &contact, const tripoint_abs_omt &center,
                                  int channel, character_id current_speaker )
{
    if( contact.role == human_role::traveler ) {
        const auto traveler = overmap_buffer.find_npc( contact.traveler );
        const auto assigned = traveler ? saved_channel( *traveler ) : std::nullopt;
        return assigned && is_lone_traveler( *traveler ) && can_answer( *traveler ) &&
               has_powered_radio( *traveler ) && in_range( center, traveler->pos_abs_omt() ) &&
               traveler_channel_index( *traveler, *assigned, calendar::turn ) + 1 ==
               static_cast<unsigned int>( channel ) ? traveler.get() : nullptr;
    }

    auto &world = overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::site_record *site = world.find_site( contact.site_id );
    if( !site || camp_role( *site ) != contact.role || !in_range( center, site->anchor ) ||
        site_channel_index( contact.site_id, calendar::turn ) + 1 !=
        static_cast<unsigned int>( channel ) ) {
        return nullptr;
    }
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
        materialize_camp_speaker( contact.site_id ) ) {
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
        bool road = false;
        bool east_west = false;
        bool north_south = false;
        std::string label;
    };

    constexpr int cell_size = 3;
    constexpr int width = ( 2 * radio_range_omt + cell_size ) / cell_size;
    const auto in_sketch = []( const point & offset ) {
        return offset.x * offset.x + offset.y * offset.y <= radio_range_omt * radio_range_omt;
    };
    const point_abs_omt center = speaker.xy();
    std::array<std::array<sketch_cell, width>, width> sketch;
    const auto cell_at = [&]( const point_abs_omt &position ) -> sketch_cell & {
        const point offset = ( position - center ).raw() + point( radio_range_omt, radio_range_omt );
        return sketch[offset.y / cell_size][offset.x / cell_size];
    };
    const point_abs_om first = project_to<coords::om>( center +
                               point( -radio_range_omt, -radio_range_omt ) );
    const point_abs_om last = project_to<coords::om>( center +
                              point( radio_range_omt, radio_range_omt ) );
    std::map<point_abs_om, const overmap *> regions;
    overmap_sketch result;
    std::vector<sketch_place> &towns = result.towns;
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
            if( is_road( terrain ) ) {
                using om_direction::type;
                cell.road = true;
                cell.east_west |= terrain->has_connection( type::east ) ||
                                  terrain->has_connection( type::west );
                cell.north_south |= terrain->has_connection( type::north ) ||
                                    terrain->has_connection( type::south );
            } else if( !cell.road && !cell.urban ) {
                cell.urban = region->is_in_city( local );
            }

            const std::string &type = terrain->get_type_id().str();
            if( type.compare( 0, 11, "campground_" ) == 0 || type == "trailhead" ||
                type.compare( 0, 14, "motel_entrance" ) == 0 || type == "bridgehead_ground" ||
                type == "radio_tower" || type == "s_gas_rural" ||
                type == "pump_station_1" || type == "pump_station_2" ) {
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
    out << "North up. Radius 40 overmap tiles. One diagram cell spans 3 x 3 tiles.\n";
    for( const auto &row : sketch ) {
        std::string line;
        for( size_t i = 0; i < row.size(); ++i ) {
            const sketch_cell &cell = row[i];
            if( !cell.label.empty() ) {
                line += cell.label;
                line.append( column_widths[i] - cell.label.size(), ' ' );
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
    }
    out << "\nLegend\n"
        << "@       Your position. The caller's position is unknown.\n";
    if( !towns.empty() ) {
        out << "City centers\n";
        for( size_t i = 0; i < towns.size(); ++i ) {
            out << 'C' << i + 1 << "   " << towns[i].name << '\n';
        }
    }
    out << ":       Urban area. Cities are dangerous.\n"
        << "-       East-west road.\n"
        << "|       North-south road.\n"
        << "+       Road bend, junction, or road segments sharing one cell.\n"
        << "blank   Other or unshown terrain. The sketch does not establish a walkable route.\n"
        << "\nFamiliar landmarks\n";
    if( keys.empty() ) {
        out << "No known public meeting landmarks.\n";
    }
    for( size_t i = 0; i < keys.size(); ++i ) {
        out << static_cast<char>( 'A' + i ) << "   " << keys[i].place.name << '\n';
        result.landmarks.push_back( std::move( keys[i].place ) );
    }
    result.text = out.str();
    return result;
}

namespace
{
// Pad phrases so a short name cannot match part of a different word.
std::string place_words( const std::string &text )
{
    std::string words = " ";
    const char *next = text.c_str();
    int remaining = static_cast<int>( text.size() );
    while( remaining > 0 ) {
        const char *start = next;
        const uint32_t ch = UTF8_getch( &next, &remaining );
        if( ch < 128 && std::isalnum( static_cast<unsigned char>( ch ) ) ) {
            words += static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );
        } else if( ch >= 128 && ch != 0x00a0 && ( ch < 0x2000 || ch > 0x206f ) ) {
            words.append( start, next );
        } else if( words.back() != ' ' ) {
            words += ' ';
        }
    }
    if( words.back() != ' ' ) {
        words += ' ';
    }
    return words;
}

std::string landmark_words( const std::string &name )
{
    // The terrain legend can include qualifiers such as "bridgehead (ground)".
    return place_words( name.substr( 0, name.find( '(' ) ) );
}

std::optional<point_abs_omt> resolve_meeting_place( const radio_contacts::overmap_sketch &sketch,
        const std::string &speech, char key )
{
    using radio_contacts::sketch_place;
    if( key < 'A' || static_cast<size_t>( key - 'A' ) >= sketch.landmarks.size() ) {
        return std::nullopt;
    }

    struct named_place {
        std::string words;
        point_abs_omt position;
    };
    std::vector<named_place> landmarks;
    std::vector<named_place> anchors;
    for( const sketch_place &town : sketch.towns ) {
        anchors.push_back( { place_words( town.name ), town.position } );
    }
    for( const sketch_place &landmark : sketch.landmarks ) {
        landmarks.push_back( { landmark_words( landmark.name ), landmark.position } );
        anchors.push_back( landmarks.back() );
    }
    std::stable_sort( anchors.begin(), anchors.end(),
    []( const named_place & lhs, const named_place & rhs ) {
        return lhs.words.size() > rhs.words.size();
    } );
    static const std::regex bearing(
        R"(\b(north ?east|north ?west|south ?east|south ?west|north|south|east|west) (?:of|from) (?:(?:the )?town of |the )?)" );
    static const std::map<std::string, direction> bearings = {
        { "north", direction::NORTH }, { "northeast", direction::NORTHEAST },
        { "east", direction::EAST }, { "southeast", direction::SOUTHEAST },
        { "south", direction::SOUTH }, { "southwest", direction::SOUTHWEST },
        { "west", direction::WEST }, { "northwest", direction::NORTHWEST }
    };

    const point_abs_omt claimed = sketch.landmarks[key - 'A'].position;
    bool identified = false;
    size_t start = 0;
    while( start < speech.size() ) {
        const size_t end = speech.find_first_of( ".!?;\n", start );
        const std::string clause = place_words( speech.substr( start, end - start ) );
        std::string destinations = clause;
        std::vector<std::pair<point_abs_omt, direction>> references;
        bool unresolved_reference = false;
        for( auto it = std::sregex_iterator( clause.begin(), clause.end(), bearing );
             it != std::sregex_iterator(); ++it ) {
            const size_t anchor_start = it->position() + it->length() - 1;
            const auto anchor = std::find_if( anchors.begin(), anchors.end(), [&]( const named_place & p ) {
                return clause.compare( anchor_start, p.words.size(), p.words ) == 0;
            } );
            if( anchor == anchors.end() || std::any_of( std::next( anchor ), anchors.end(),
            [&]( const named_place & p ) {
                return p.words == anchor->words && p.position != anchor->position;
            } ) ) {
                unresolved_reference = true;
                continue;
            }
            std::string direction_words = ( *it )[1].str();
            direction_words.erase( std::remove( direction_words.begin(), direction_words.end(), ' ' ),
                                   direction_words.end() );
            references.emplace_back( anchor->position, bearings.at( direction_words ) );
            destinations.replace( anchor_start, anchor->words.size(), anchor->words.size(), ' ' );
        }

        std::optional<point_abs_omt> match;
        std::string destination_name;
        for( const named_place &landmark : landmarks ) {
            if( destinations.find( landmark.words ) == std::string::npos ) {
                continue;
            }
            if( !destination_name.empty() && destination_name != landmark.words ) {
                return std::nullopt;
            }
            destination_name = landmark.words;
            if( std::any_of( references.begin(), references.end(), [&]( const auto & reference ) {
                return direction_from( reference.first, landmark.position ) != reference.second;
            } ) ) {
                continue;
            }
            if( match && *match != landmark.position ) {
                return std::nullopt;
            }
            match = landmark.position;
        }
        if( !destination_name.empty() ) {
            if( unresolved_reference || !match || *match != claimed ) {
                return std::nullopt;
            }
            identified = true;
        }
        if( end == std::string::npos ) {
            break;
        }
        start = end + 1;
    }
    return identified ? std::optional<point_abs_omt>( claimed ) : std::nullopt;
}
} // namespace

radio_contacts::checked_reply radio_contacts::check_meeting_reply( const overmap_sketch &sketch,
        std::string speech, std::string_view private_suffix, const std::string &caller_message )
{
    static const std::regex spoken_key( R"(\b(?:[Tt]ile|[Ll]andmark|[Kk]ey) ["']?[A-Z]\b)" );
    const auto ask_where = []() -> checked_reply {
        return { _( "Which place do you mean? Can you name a nearby town or landmark?" ), {}, {}, true, {} };
    };
    static const std::regex command_only( R"(^\s*`?propose_meeting\b)", std::regex_constants::icase );
    if( std::regex_search( speech, spoken_key ) || std::regex_search( speech, command_only ) ) {
        return ask_where();
    }
    const auto trim = []( std::string_view field ) {
        const size_t first = field.find_first_not_of( " \t\r\n" );
        return first == std::string_view::npos ? std::string_view{} :
               field.substr( first, field.find_last_not_of( " \t\r\n" ) - first + 1 );
    };
    const size_t delimiter = private_suffix.find_first_of( "=:" );
    if( place_words( std::string( trim( private_suffix.substr( 0, delimiter ) ) ) ) !=
        " propose meeting " ) {
        return { std::move( speech ), {}, {}, false, {} };
    }
    if( delimiter == std::string_view::npos || private_suffix[delimiter] != '=' ) {
        return ask_where();
    }
    const std::string_view payload = private_suffix.substr( delimiter + 1 );
    const size_t goods_start = payload.find( ';' );
    std::string_view key = trim( payload.substr( 0, goods_start ) );
    if( key.size() > 1 && key.back() == '.' ) {
        key.remove_suffix( 1 );
    }
    if( key.size() == 3 && key.front() == key.back() && ( key.front() == '"' || key.front() == '\'' ) ) {
        key = key.substr( 1, 1 );
    }
    if( key.size() == 1 && !speech.empty() ) {
        const char letter = static_cast<char>( std::toupper( static_cast<unsigned char>( key.front() ) ) );
        const std::string goods( goods_start == std::string_view::npos ?
                                 std::string_view{} : payload.substr( goods_start ) );
        if( const auto tile = resolve_meeting_place( sketch, speech, letter ) ) {
            return { std::move( speech ), tile, goods, true, {} };
        }
        // An acceptance can refer to the place the caller just named.
        static const std::regex referring_back(
            R"(\b(?:(?:i ll|i will|we ll|we will|i can|we can|let s) meet(?: you)?|i ll see you) there\b)" );
        const std::string words = place_words( speech );
        if( std::regex_search( words, referring_back ) &&
            std::none_of( sketch.landmarks.begin(), sketch.landmarks.end(), [&]( const sketch_place & p ) {
                return words.find( landmark_words( p.name ) ) != std::string::npos;
            } ) ) {
            if( const auto tile = resolve_meeting_place( sketch, caller_message, letter ) ) {
                return { std::move( speech ), tile, goods, true, caller_message };
            }
        }
    }
    return ask_where();
}
