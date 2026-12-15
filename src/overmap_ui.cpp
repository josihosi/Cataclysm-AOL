#include "overmap_ui.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ratio>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "all_enum_values.h"
#include "avatar.h"
#include "basecamp.h"
#include "calendar.h"
#include "camp_radio.h"
#include "cata_assert.h"
#include "cata_imgui.h"
#include "cata_utility.h"
#include "cata_variant.h"
#include "catacharset.h"
#include "character.h"
#include "city.h"
#include "clzones.h"
#include "color.h"
#include "coordinates.h"
#include "cuboid_rectangle.h"
#include "cursesdef.h"
#include "debug.h"
#include "debug_capture.h"
#include "debug_menu.h"
#include "display.h"
#include "ecology_debug_snapshot.h"
#include "ecology_debug_intervention.h"
#include "enum_conversions.h"
#include "game.h"
#include "game_constants.h"
#include "game_ui.h"
#include "generic_factory.h"
#include "get_version.h"
#include "horde_entity.h"
#include "horde_map.h"
#include "imgui/imgui.h"
#include "input_context.h"
#include "input_enums.h"
#include "json.h"
#include "line.h"
#include "localized_comparator.h"
#include "map.h"
#include "map_iterator.h"
#include "mapbuffer.h"
#include "mapdata.h"
#include "mapgen_parameter.h"
#include "mapgendata.h"
#include "messages.h"
#include "mission.h"
#include "mongroup.h"
#include "mtype.h"
#include "npc.h"
#include "omdata.h"
#include "options.h"
#include "output.h"
#include "overmap.h"
#include "overmap_debug.h"
#include "overmap_types.h"
#include "path_info.h"
#include "overmapbuffer.h"
#include "point.h"
#include "radio_ui.h"
#include "regional_settings.h"
#include "rng.h"
#include "sdltiles.h" // IWYU pragma: keep
#include "semantic_surface.h"
#include "simple_pathfinding.h"
#include "sounds.h"
#include "string_formatter.h"
#include "string_input_popup.h"
#include "text.h"
#include "translation.h"
#include "translations.h"
#include "type_id.h"
#include "ui_manager.h"
#include "uilist.h"
#include "uistate.h"
#include "units.h"
#include "units_utility.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "weather_gen.h"
#include "weather_type.h"
#include "worldfactory.h"

#ifdef TILES
#include "cached_options.h"
#include "cata_tiles.h"
#endif // TILES

enum class cube_direction : int;
class JsonObject;

static const activity_id ACT_TRAVELLING( "ACT_TRAVELLING" );

static const flag_id json_flag_LEVITATION( "LEVITATION" );

static const mongroup_id GROUP_FOREST( "GROUP_FOREST" );
static const mongroup_id GROUP_NEMESIS( "GROUP_NEMESIS" );

static const oter_str_id oter_forest( "forest" );
static const oter_str_id oter_unexplored( "unexplored" );

static const oter_type_str_id oter_type_forest_trail( "forest_trail" );

static const trait_id trait_DEBUG_CLAIRVOYANCE( "DEBUG_CLAIRVOYANCE" );
static const trait_id trait_DEBUG_NIGHTVISION( "DEBUG_NIGHTVISION" );

static bool openclaw_harness_overmap_input_trace_enabled()
{
    const char *enabled = std::getenv( "OPENCLAW_HARNESS_UI_TRACE" );
    return enabled != nullptr && enabled[0] != '\0' && enabled[0] != '0';
}

static std::optional<tripoint_abs_omt> openclaw_harness_parse_omt( const std::string &value )
{
    std::istringstream input( value );
    int x = 0;
    int y = 0;
    int z = 0;
    char first_separator = '\0';
    char second_separator = '\0';
    if( !( input >> x >> first_separator >> y >> second_separator >> z ) ||
        first_separator != ',' || second_separator != ',' ) {
        return std::nullopt;
    }
    input >> std::ws;
    if( !input.eof() ) {
        return std::nullopt;
    }
    return tripoint_abs_omt( x, y, z );
}

static std::optional<tripoint_abs_omt> openclaw_harness_native_preview_start(
    const tripoint_abs_omt &destination )
{
    if( !openclaw_harness_overmap_input_trace_enabled() ) {
        return std::nullopt;
    }
    const char *serialized_requests = std::getenv(
                                          "OPENCLAW_HARNESS_NATIVE_PREVIEW_SEGMENT_REQUESTS" );
    if( serialized_requests == nullptr || serialized_requests[0] == '\0' ) {
        return std::nullopt;
    }

    std::optional<tripoint_abs_omt> result;
    std::istringstream requests( serialized_requests );
    std::string request;
    while( std::getline( requests, request, ';' ) ) {
        const size_t separator = request.find( '>' );
        if( separator == std::string::npos || request.find( '>', separator + 1 ) != std::string::npos ) {
            return std::nullopt;
        }
        const std::optional<tripoint_abs_omt> start = openclaw_harness_parse_omt(
                    request.substr( 0, separator ) );
        const std::optional<tripoint_abs_omt> end = openclaw_harness_parse_omt(
                    request.substr( separator + 1 ) );
        if( !start || !end ) {
            return std::nullopt;
        }
        if( *end == destination ) {
            if( result ) {
                // Destination-only routing would make the requested segment start
                // ambiguous.  Fall back to ordinary UI behavior so the harness
                // receipt cannot accidentally claim a requested preview.
                return std::nullopt;
            }
            result = start;
        }
    }
    return result;
}

static std::string openclaw_harness_quote_overmap_input( const std::string &value )
{
    std::string out = "\"";
    for( const char c : value ) {
        if( c == '\\' || c == '"' ) {
            out += '\\';
        }
        out += c;
    }
    out += '"';
    return out;
}

static void openclaw_harness_trace_overmap_input_resolution( const input_event &raw_input,
        const std::string &resolved_action )
{
    if( !openclaw_harness_overmap_input_trace_enabled() || raw_input.type == input_event_t::timeout ) {
        return;
    }
    DebugLog( D_INFO, DC_ALL )
            << "openclaw_harness_ui_trace: component=overmap_route_input"
            << " event=resolved"
            << " raw_type=" << static_cast<int>( raw_input.type )
            << " raw_code=" << raw_input.get_first_input()
            << " raw_text=" << openclaw_harness_quote_overmap_input( raw_input.text )
            << " raw_description=" << openclaw_harness_quote_overmap_input(
                raw_input.long_description() )
            << " resolved_action=" << openclaw_harness_quote_overmap_input( resolved_action );
}

static void openclaw_harness_trace_overmap_route( const char *event,
        const tripoint_abs_omt &dest, const std::size_t path_size, const bool travel_result = false,
        const std::vector<tripoint_abs_omt> *path = nullptr,
        const std::optional<tripoint_abs_omt> &native_preview_start = std::nullopt )
{
    if( !openclaw_harness_overmap_input_trace_enabled() ) {
        return;
    }
    std::ostringstream trace;
    trace << "openclaw_harness_ui_trace: component=overmap_route"
          << " event=" << event
          << " destination=" << dest.x() << "," << dest.y() << "," << dest.z()
          << " path_size=" << path_size
          << " path_nonempty=" << ( path_size > 0 ? "true" : "false" )
          << " travel_result=" << ( travel_result ? "true" : "false" );
    if( path != nullptr ) {
        trace << " path_omts=\"";
        for( size_t index = 0; index < path->size(); ++index ) {
            const tripoint_abs_omt &omt = ( *path )[index];
            trace << ( index == 0 ? "" : ";" ) << omt.x() << "," << omt.y() << "," << omt.z();
        }
        trace << "\"";
    }
    if( native_preview_start ) {
        trace << " native_preview_request=true"
              << " requested_start=" << native_preview_start->x() << ","
              << native_preview_start->y() << "," << native_preview_start->z()
              << " requested_end=" << dest.x() << "," << dest.y() << "," << dest.z()
              << " actual_first=";
        if( path != nullptr && !path->empty() ) {
            trace << path->front().x() << "," << path->front().y() << "," << path->front().z();
        } else {
            trace << "none";
        }
        trace << " actual_terminal=";
        if( path != nullptr && !path->empty() ) {
            trace << path->back().x() << "," << path->back().y() << "," << path->back().z();
        } else {
            trace << "none";
        }
        trace << " world_mutation=false";
    }
    DebugLog( D_INFO, DC_ALL ) << trace.str();
}

static void openclaw_harness_trace_overmap_cursor( const char *event,
        const tripoint_abs_omt &cursor, const std::string &action = "" )
{
    if( !openclaw_harness_overmap_input_trace_enabled() ) {
        return;
    }
    DebugLog( D_INFO, DC_ALL )
            << "openclaw_harness_ui_trace: component=overmap_route_cursor"
            << " event=" << event
            << " position=" << cursor.x() << "," << cursor.y() << "," << cursor.z()
            << " action=" << openclaw_harness_quote_overmap_input( action );
}

#if defined(__ANDROID__)
#include <SDL_keyboard.h>
#endif

static constexpr int UILIST_MAP_NOTE_DELETED = -2047;
static constexpr int UILIST_MAP_NOTE_EDITED = -2048;

static constexpr int max_note_length = 450;
static constexpr int max_note_display_length = 45;

/** Note preview map width without borders. Odd number. */
static const int npm_width = 3;
/** Note preview map height without borders. Odd number. */
static const int npm_height = 3;

std::pair<std::string, nc_color> overmap_ui::ecology_marker_display(
    ecology_debug::entity_kind kind )
{
    switch( kind ) {
        case ecology_debug::entity_kind::bandit_camp:
            return { "B", c_light_red };
        case ecology_debug::entity_kind::cannibal_camp:
            return { "C", c_red };
        case ecology_debug::entity_kind::bandit_dispatch:
            return { "b", c_yellow };
        case ecology_debug::entity_kind::cannibal_dispatch:
            return { "c", c_pink };
        case ecology_debug::entity_kind::migo_tower:
            return { "M", c_magenta };
        case ecology_debug::entity_kind::migo_dispatch:
            return { "m", c_pink };
        case ecology_debug::entity_kind::zombie_horde:
            return { "H", c_light_green };
        case ecology_debug::entity_kind::writhing_stalker:
            return { "S", c_dark_gray };
    }
    return { "?", c_white };
}

std::pair<std::string, nc_color> overmap_ui::ecology_marker_display(
    const ecology_debug::entity_marker &marker )
{
    if( marker.position_basis == "checkpoint" || marker.position_basis == "destination" ) {
        return { "?", c_yellow };
    }
    return ecology_marker_display( marker.kind );
}

const ecology_debug::entity_marker *overmap_ui::ecology_marker_at(
    const overmap_draw_data_t &data, const tripoint_abs_omt &omt )
{
    const ecology_debug::entity_marker *first = nullptr;
    for( const ecology_debug::entity_marker &entity : data.ecology_view.entities ) {
        if( entity.omt != omt ) {
            continue;
        }
        if( first == nullptr ) {
            first = &entity;
        }
        if( entity.id == data.ecology_selected_id ) {
            return &entity;
        }
    }
    return first;
}

void overmap_ui::reconcile_ecology_selection( overmap_draw_data_t &data )
{
    const auto selected = std::find_if( data.ecology_view.entities.begin(),
    data.ecology_view.entities.end(), [&data]( const ecology_debug::entity_marker & entity ) {
        return entity.id == data.ecology_selected_id;
    } );
    if( selected == data.ecology_view.entities.end() ||
        ( !data.ecology_pinned && selected->omt != data.cursor_pos ) ) {
        data.ecology_selected_id.clear();
        data.ecology_pinned = false;
    } else if( data.ecology_pinned && selected->omt != data.cursor_pos ) {
        data.cursor_pos = selected->omt;
    }
}

static std::string ecology_filter_name( overmap_ui::ecology_filter_mode filter )
{
    switch( filter ) {
        case overmap_ui::ecology_filter_mode::all:
            return _( "all" );
        case overmap_ui::ecology_filter_mode::camps:
            return _( "camps" );
        case overmap_ui::ecology_filter_mode::dispatches:
            return _( "dispatches" );
    }
    return _( "all" );
}

static std::string ecology_faction_filter_name(
    overmap_ui::ecology_faction_filter_mode filter )
{
    switch( filter ) {
        case overmap_ui::ecology_faction_filter_mode::all:
            return _( "all factions" );
        case overmap_ui::ecology_faction_filter_mode::bandits:
            return _( "bandits" );
        case overmap_ui::ecology_faction_filter_mode::cannibals:
            return _( "cannibals" );
        case overmap_ui::ecology_faction_filter_mode::migos:
            return _( "Mi-go" );
    }
    return _( "all factions" );
}

std::map<std::string, std::string> overmap_ui::ecology_semantic_facts(
    const overmap_draw_data_t &data, const tripoint_abs_omt &cursor )
{
    std::map<std::string, std::string> payload;
    payload.emplace( "ecology_enabled", data.ecology_enabled ? "true" : "false" );
    if( !data.ecology_enabled ) {
        return payload;
    }
    payload.emplace( "ecology_filter", ecology_filter_name( data.ecology_filter ) );
    payload.emplace( "ecology_faction_filter",
                     ecology_faction_filter_name( data.ecology_faction_filter ) );
    payload.emplace( "ecology_loaded_only", data.ecology_loaded_only ? "true" : "false" );
    payload.emplace( "ecology_count", std::to_string( data.ecology_view.entities.size() ) );
    if( const auto *marker = ecology_marker_at( data, cursor ) ) {
        payload.emplace( "ecology_cursor_id", marker->id );
        payload.emplace( "ecology_cursor_kind", ecology_debug::to_string( marker->kind ) );
        payload.emplace( "ecology_cursor_state", marker->state );
        payload.emplace( "ecology_cursor_owner", marker->owner );
        if( !marker->position_basis.empty() ) {
            payload.emplace( "ecology_cursor_position_basis", marker->position_basis );
        }
        if( marker->representative_npc_id ) {
            payload.emplace( "ecology_cursor_representative_npc_id",
                             std::to_string( *marker->representative_npc_id ) );
        }
    }
    if( data.ecology_view.selected &&
        data.ecology_view.selected->entity_id == data.ecology_selected_id ) {
        const auto &detail = *data.ecology_view.selected;
        payload.emplace( "ecology_selected_id", detail.entity_id );
        payload.emplace( "ecology_source", detail.source_camp_id );
        payload.emplace( "ecology_phase", detail.phase );
        if( detail.population ) {
            payload.emplace( "ecology_population", std::to_string( *detail.population ) );
        }
        if( detail.target ) {
            payload.emplace( "ecology_target", detail.target->to_string() );
        }
        if( detail.signal_source ) {
            payload.emplace( "ecology_signal_source", detail.signal_source->to_string() );
        }
    }
    return payload;
}

ecology_debug::query_filters overmap_ui::ecology_query_filters( ecology_filter_mode filter,
        ecology_faction_filter_mode faction_filter, bool loaded_only )
{
    ecology_debug::query_filters filters;
    filters.camps = filter != ecology_filter_mode::dispatches;
    filters.dispatches = filter != ecology_filter_mode::camps;
    filters.bandits = faction_filter == ecology_faction_filter_mode::all ||
                      faction_filter == ecology_faction_filter_mode::bandits;
    filters.cannibals = faction_filter == ecology_faction_filter_mode::all ||
                        faction_filter == ecology_faction_filter_mode::cannibals;
    filters.migos = faction_filter == ecology_faction_filter_mode::all ||
                    faction_filter == ecology_faction_filter_mode::migos;
    filters.loaded_only = loaded_only;
    return filters;
}

std::vector<std::string> overmap_ui::ecology_filter_labels( ecology_filter_mode filter,
        ecology_faction_filter_mode faction_filter, bool loaded_only )
{
    std::vector<std::string> labels;
    if( filter != ecology_filter_mode::dispatches ) {
        labels.emplace_back( "camps" );
    }
    if( filter != ecology_filter_mode::camps ) {
        labels.emplace_back( "dispatches" );
    }
    const ecology_debug::query_filters filters = ecology_query_filters( filter, faction_filter, loaded_only );
    if( filters.bandits ) {
        labels.emplace_back( "bandits" );
    }
    if( filters.cannibals ) {
        labels.emplace_back( "cannibals" );
    }
    if( filters.migos ) {
        labels.emplace_back( "Mi-go" );
    }
    labels.emplace_back( loaded_only ? "loaded" : "loaded+unloaded" );
    return labels;
}

namespace
{
struct ecology_observer_control_state {
    overmap_ui::ecology_filter_mode filter = overmap_ui::ecology_filter_mode::all;
    overmap_ui::ecology_faction_filter_mode faction_filter =
        overmap_ui::ecology_faction_filter_mode::all;
    bool loaded_only = false;
    std::string world_id;
    const WORLD *world_instance = nullptr;
    std::string selected_id;
    std::optional<size_t> selected_authority_index;
    bool pinned = false;
    uint64_t revision = 0;
};

ecology_observer_control_state &ecology_observer_controls()
{
    static ecology_observer_control_state controls;
    return controls;
}

std::string current_ecology_world_id()
{
    return world_generator && world_generator->active_world ?
           world_generator->active_world->world_name + "\n" +
           world_generator->active_world->timestamp : std::string();
}

void reconcile_ecology_observer_world( ecology_observer_control_state &controls )
{
    const std::string current_world = current_ecology_world_id();
    const WORLD *current_instance = world_generator ? world_generator->active_world : nullptr;
    if( controls.world_instance != current_instance || controls.world_id != current_world ) {
        controls.world_instance = current_instance;
        controls.world_id = current_world;
        controls.selected_id.clear();
        controls.selected_authority_index.reset();
        controls.pinned = false;
        ++controls.revision;
    }
}
} // namespace

void overmap_ui::remember_ecology_observer_controls( const overmap_draw_data_t &data )
{
    ecology_observer_control_state &controls = ecology_observer_controls();
    reconcile_ecology_observer_world( controls );
    std::optional<size_t> selected_authority_index;
    const auto selected = std::find_if( data.ecology_view.entities.begin(),
    data.ecology_view.entities.end(), [&data]( const ecology_debug::entity_marker & entity ) {
        return entity.id == data.ecology_selected_id;
    } );
    if( selected != data.ecology_view.entities.end() ) {
        selected_authority_index = selected->authority_index;
    }
    if( controls.filter != data.ecology_filter ||
        controls.faction_filter != data.ecology_faction_filter ||
        controls.loaded_only != data.ecology_loaded_only ||
        controls.selected_id != data.ecology_selected_id ||
        controls.selected_authority_index != selected_authority_index ||
        controls.pinned != data.ecology_pinned ) {
        ++controls.revision;
    }
    controls.filter = data.ecology_filter;
    controls.faction_filter = data.ecology_faction_filter;
    controls.loaded_only = data.ecology_loaded_only;
    controls.selected_id = data.ecology_selected_id;
    controls.selected_authority_index = selected_authority_index;
    controls.pinned = data.ecology_pinned;
}

void overmap_ui::restore_ecology_observer_controls( overmap_draw_data_t &data )
{
    ecology_observer_control_state &controls = ecology_observer_controls();
    reconcile_ecology_observer_world( controls );
    data.ecology_filter = controls.filter;
    data.ecology_faction_filter = controls.faction_filter;
    data.ecology_loaded_only = controls.loaded_only;
    data.ecology_selected_id = controls.selected_id;
    data.ecology_selected_authority_index = controls.selected_authority_index;
    data.ecology_pinned = controls.pinned;
}

point overmap_ui::ecology_viewport_tile_counts( const point &pixel_size,
        const point &tile_size, bool isometric )
{
    const int tile_width = std::max( 1, tile_size.x );
    const int tile_height = std::max( 1, tile_size.y );
    if( isometric ) {
        return point( ( pixel_size.x * 2 + tile_width - 1 ) / tile_width + 1,
                      ( pixel_size.y * 4 + tile_width - 1 ) / tile_width + 1 );
    }
    return point( ( pixel_size.x + tile_width - 1 ) / tile_width,
                  ( pixel_size.y + tile_height - 1 ) / tile_height );
}

static ecology_debug::query_region ecology_query_region( const tripoint_abs_omt &center )
{
    int visible_columns = OVERMAP_WINDOW_WIDTH;
    int visible_rows = OVERMAP_WINDOW_HEIGHT;
#if defined(TILES)
    if( use_tiles && use_tiles_overmap && overmap_tilecontext ) {
        const int pixel_width = OVERMAP_WINDOW_TERM_WIDTH * fontwidth;
        const int pixel_height = OVERMAP_WINDOW_TERM_HEIGHT * fontheight;
        const point visible = overmap_ui::ecology_viewport_tile_counts(
                                  point( pixel_width, pixel_height ),
                                  point( overmap_tilecontext->get_tile_width(),
                                         overmap_tilecontext->get_tile_height() ),
                                  overmap_tilecontext->is_isometric() );
        visible_columns = visible.x;
        visible_rows = visible.y;
    }
#endif
    const int horizontal_radius = std::max( 1, visible_columns / 2 ) + 1;
    const int vertical_radius = std::max( 1, visible_rows / 2 ) + 1;
    ecology_debug::query_region region;
    region.enabled = true;
    region.minimum = tripoint_abs_omt( center.x() - horizontal_radius,
                                       center.y() - vertical_radius, center.z() );
    region.maximum = tripoint_abs_omt( center.x() + horizontal_radius,
                                       center.y() + vertical_radius, center.z() );
    return region;
}

static bool same_ecology_region( const ecology_debug::query_region &lhs,
                                 const ecology_debug::query_region &rhs )
{
    return lhs.enabled == rhs.enabled && lhs.minimum == rhs.minimum && lhs.maximum == rhs.maximum;
}

static bool ecology_region_contains( const ecology_debug::query_region &region,
                                     const tripoint_abs_omt &point )
{
    return !region.enabled ||
           ( point.x() >= region.minimum.x() && point.x() <= region.maximum.x() &&
             point.y() >= region.minimum.y() && point.y() <= region.maximum.y() &&
             point.z() >= region.minimum.z() && point.z() <= region.maximum.z() );
}

static tripoint_abs_omt ecology_effective_query_center(
    const overmap_ui::overmap_draw_data_t &data )
{
    if( data.overmap_only_auto_travel ) {
#if defined(TILES)
        if( use_tiles && use_tiles_overmap ) {
            return get_avatar().pos_abs_omt();
        }
#endif
        if( !get_avatar().omt_path.empty() ) {
            return get_avatar().omt_path.back();
        }
    }
    return data.cursor_pos;
}

bool overmap_ui::overmap_draw_data_t::ecology_cache_matches(
    long long current_turn, const tripoint_abs_omt &query_center,
    const ecology_debug::query_region &region ) const
{
    return ecology_last_query_turn == current_turn && query_center == ecology_last_query_cursor &&
           ecology_filter == ecology_last_query_filter &&
           ecology_faction_filter == ecology_last_query_faction_filter &&
           ecology_loaded_only == ecology_last_query_loaded_only &&
           same_ecology_region( region, ecology_last_query_region ) &&
           ecology_selected_id == ecology_last_query_selected_id;
}

static ecology_debug::view_snapshot query_live_ecology( ecology_debug::query_request request,
        const std::optional<size_t> selected_authority_index = std::nullopt )
{
    const auto query_started = std::chrono::steady_clock::now();
    request.migo_population = &overmap_buffer.global_state.migo_populations;
    request.migo_towers = &overmap_buffer.global_state.migo_towers;
    request.member_position = []( character_id npc_id ) -> std::optional<tripoint_abs_ms> {
        const npc *guy = g->find_npc( npc_id );
        return guy && !guy->is_dead_state() ? std::optional<tripoint_abs_ms>( guy->pos_abs() ) :
               std::nullopt;
    };
    if( !request.provenance_for_entity ) {
        const std::string world_identity = current_ecology_world_id();
        const int current_turn = to_turns<int>( calendar::turn - calendar::turn_zero );
        request.provenance_for_entity = [world_identity, current_turn]( const std::string & entity_id ) {
            return ecology_debug::process_intervention_ledger().contains_at(
                       world_identity, entity_id, current_turn ) ?
                   ecology_debug::entity_provenance::debug_intervention :
                   ecology_debug::entity_provenance::natural;
        };
    }
    if( selected_authority_index ) {
        const auto find_loaded_npc = []( character_id npc_id ) {
            npc *guy = g->find_npc( npc_id );
            return guy != nullptr && guy->is_active() ? guy : nullptr;
        };
        request.member_is_loaded = [&find_loaded_npc]( character_id npc_id ) {
            return find_loaded_npc( npc_id ) != nullptr;
        };
        request.read_selected_member = []( character_id npc_id ) {
            const npc *guy = g->find_npc( npc_id );
            if( guy == nullptr ) {
                return std::optional<ecology_debug::runtime_member_read>();
            }
            ecology_debug::runtime_member_read result;
            result.name = guy->get_name();
            result.hp_percent = guy->hp_percentage();
            result.loaded = guy->is_active();
            result.position_ms = guy->pos_abs();
            result.moves = guy->get_moves();
            result.goal_omt = guy->goal;
            result.local_path_size = guy->path.size();
            result.omt_path_size = guy->omt_path.size();
            result.movement_state = guy->mission == NPC_MISSION_TRAVELLING ? "travelling" : "other";
            if( guy->mission != NPC_MISSION_TRAVELLING ) {
                result.movement_blocker = "not_travelling";
            } else if( guy->goal.is_invalid() ) {
                result.movement_blocker = "missing_goal";
            } else if( guy->path.empty() ) {
                result.movement_blocker = "missing_local_path";
            }
            return std::optional<ecology_debug::runtime_member_read>( std::move( result ) );
        };
        ecology_debug::view_snapshot result = ecology_debug::query_selected_bandit_ecology(
                overmap_buffer.global_state.bandit_live_world, request, *selected_authority_index );
        result.metadata.query_microseconds =
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - query_started ).count();
        return result;
    }

    // Snapshot resident positions once for the overview. Looking up every
    // dispatch member separately would rescan all resident overmaps on redraw.
    std::map<character_id, tripoint_abs_ms> resident_positions;
    overmap_buffer.foreach_npc( [&resident_positions]( const npc &guy ) {
        if( !guy.is_dead_state() ) {
            resident_positions.emplace( guy.getID(), guy.pos_abs() );
        }
    } );
    request.member_position = [&resident_positions]( character_id id ) -> std::optional<tripoint_abs_ms> {
        const auto found = resident_positions.find( id );
        return found == resident_positions.end() ? std::nullopt :
               std::optional<tripoint_abs_ms>( found->second );
    };
    std::map<character_id, npc *> active_npcs;
    for( npc &guy : g->all_npcs() ) {
        active_npcs.emplace( guy.getID(), &guy );
    }
    const auto find_loaded_npc = [&active_npcs]( character_id npc_id ) {
        const auto found = active_npcs.find( npc_id );
        return found == active_npcs.end() ? nullptr : found->second;
    };
    request.member_is_loaded = [&find_loaded_npc]( character_id npc_id ) {
        return find_loaded_npc( npc_id ) != nullptr;
    };
    request.read_selected_member = []( character_id npc_id ) {
        const npc *guy = g->find_npc( npc_id );
        if( guy == nullptr ) {
            return std::optional<ecology_debug::runtime_member_read>();
        }
        ecology_debug::runtime_member_read result;
        result.name = guy->get_name();
        result.hp_percent = guy->hp_percentage();
        result.loaded = guy->is_active();
        result.position_ms = guy->pos_abs();
        result.moves = guy->get_moves();
        result.goal_omt = guy->goal;
        result.local_path_size = guy->path.size();
        result.omt_path_size = guy->omt_path.size();
        result.movement_state = guy->mission == NPC_MISSION_TRAVELLING ? "travelling" : "other";
        if( guy->mission != NPC_MISSION_TRAVELLING ) {
            result.movement_blocker = "not_travelling";
        } else if( guy->goal.is_invalid() ) {
            result.movement_blocker = "missing_goal";
        } else if( guy->path.empty() ) {
            result.movement_blocker = "missing_local_path";
        }
        return std::optional<ecology_debug::runtime_member_read>( std::move( result ) );
    };
    ecology_debug::view_snapshot result = ecology_debug::query_bandit_ecology(
            overmap_buffer.global_state.bandit_live_world, request );
    result.metadata.query_microseconds = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - query_started ).count();
    return result;
}

static std::string ecology_authority_token( size_t authority_index )
{
    return "bandit_live_world/site/" + std::to_string( authority_index );
}

static std::optional<size_t> ecology_authority_index( std::string_view token )
{
    constexpr std::string_view prefix = "bandit_live_world/site/";
    if( token.substr( 0, prefix.size() ) != prefix ) {
        return std::nullopt;
    }
    size_t result = 0;
    const std::string_view digits = token.substr( prefix.size() );
    const std::from_chars_result parsed = std::from_chars( digits.data(),
                                          digits.data() + digits.size(), result );
    if( digits.empty() || parsed.ec != std::errc() || parsed.ptr != digits.data() + digits.size() ) {
        return std::nullopt;
    }
    return result;
}

static std::optional<ecology_debug::selected_projection> ecology_projection_from_view(
    const ecology_debug::view_snapshot &view, const std::string &world_id,
    size_t authority_index )
{
    if( world_id.empty() || view.entities.size() != 1 || !view.selected ||
        view.entities.front().id != view.selected->entity_id ) {
        return std::nullopt;
    }
    ecology_debug::selected_projection result;
    result.marker = view.entities.front();
    result.detail = view.selected;
    result.token.world_identity = world_id;
    result.token.canonical_id = result.marker.id;
    result.token.generation = result.marker.generation;
    result.token.owner = result.marker.owner;
    result.token.authority_token = ecology_authority_token( authority_index );
    return result;
}

bool overmap_ui::ecology_observer_gate_enabled()
{
    return get_avatar().has_trait( trait_DEBUG_CLAIRVOYANCE );
}

std::string overmap_ui::ecology_observer_world_identity()
{
    return current_ecology_world_id();
}

uint64_t overmap_ui::ecology_observer_control_revision()
{
    ecology_observer_control_state &controls = ecology_observer_controls();
    reconcile_ecology_observer_world( controls );
    return controls.revision;
}

std::optional<ecology_debug::selected_projection>
overmap_ui::ecology_observer_selected_projection()
{
    ecology_observer_control_state &controls = ecology_observer_controls();
    reconcile_ecology_observer_world( controls );
    if( !ecology_observer_gate_enabled() || controls.world_id.empty() ||
        controls.selected_id.empty() || !controls.selected_authority_index ) {
        return std::nullopt;
    }
    ecology_debug::query_request request;
    request.enabled = true;
    request.now_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    request.selected_id = controls.selected_id;
    const ecology_debug::view_snapshot view = query_live_ecology(
                request, controls.selected_authority_index );
    return ecology_projection_from_view( view, controls.world_id,
                                         *controls.selected_authority_index );
}

std::optional<ecology_debug::selected_projection> overmap_ui::ecology_observer_resolve_projection(
    const ecology_debug::immutable_entity_token &token )
{
    const std::string world_id = current_ecology_world_id();
    const std::optional<size_t> authority_index = ecology_authority_index( token.authority_token );
    if( !ecology_observer_gate_enabled() || world_id.empty() ||
        world_id != token.world_identity || token.canonical_id.empty() || !authority_index ) {
        return std::nullopt;
    }
    ecology_debug::query_request request;
    request.enabled = true;
    request.now_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    request.selected_id = token.canonical_id;
    const ecology_debug::view_snapshot view = query_live_ecology( request, authority_index );
    return ecology_projection_from_view( view, world_id, *authority_index );
}

std::string overmap_ui::ecology_observer_binary_name( std::string_view translation_catalog,
        bool tiles_build )
{
    std::string result = translation_catalog.find( "cataclysm-tlg" ) != std::string_view::npos ?
                         "cataclysm-tlg" : "cataclysm";
    if( tiles_build ) {
        result += "-tiles";
    }
    return result;
}

static std::string ecology_observer_json( bool monitor )
{
    const avatar &player_character = get_avatar();
    const tripoint_abs_omt player_omt = player_character.pos_abs_omt();
    ecology_debug::query_request request;
    request.enabled = player_character.has_trait( trait_DEBUG_CLAIRVOYANCE );
    request.now_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    request.region.enabled = true;
    request.region.minimum = tripoint_abs_omt( player_omt.x() - 60, player_omt.y() - 60,
                             -OVERMAP_DEPTH );
    request.region.maximum = tripoint_abs_omt( player_omt.x() + 60, player_omt.y() + 60,
                             OVERMAP_HEIGHT );
    overmap_ui::overmap_draw_data_t observer_data;
    overmap_ui::restore_ecology_observer_controls( observer_data );
    request.selected_id = observer_data.ecology_selected_id;
    request.filters = overmap_ui::ecology_query_filters( observer_data.ecology_filter,
                      observer_data.ecology_faction_filter, observer_data.ecology_loaded_only );

    ecology_debug::view_snapshot view;
    if( request.enabled && !monitor ) {
        view = query_live_ecology( request );
    } else if( request.enabled && !request.selected_id.empty() ) {
        view = query_live_ecology( request, observer_data.ecology_selected_authority_index );
    }
    ecology_debug::snapshot_context context;
    context.commit = getVersionString();
#if defined(TILES)
    constexpr bool tiles_build = true;
#else
    constexpr bool tiles_build = false;
#endif
    context.binary = overmap_ui::ecology_observer_binary_name( PATH_INFO::lang_file(), tiles_build );
    context.calendar_turn = std::to_string(
                                to_turns<long long>( calendar::turn - calendar::turn_zero ) );
    context.timestamp = to_string( calendar::turn );
    context.player_omt = player_omt;
    context.region = request.region;
    const auto selected_marker = std::find_if( view.entities.begin(), view.entities.end(),
    [&request]( const ecology_debug::entity_marker & entity ) {
        return entity.id == request.selected_id;
    } );
    context.selected_outside_region_included = selected_marker != view.entities.end() &&
            !ecology_region_contains( request.region, selected_marker->omt );
    context.filters = request.filters;
    context.filter_labels = overmap_ui::ecology_filter_labels( observer_data.ecology_filter,
                            observer_data.ecology_faction_filter, observer_data.ecology_loaded_only );
    context.selected_id = request.selected_id;
    const ecology_debug::view_snapshot monitor_view = monitor ?
            ecology_debug::selected_monitor_projection( view, request.selected_id ) :
            ecology_debug::view_snapshot();
    return monitor ? ecology_debug::serialize_monitor_snapshot( monitor_view, context ) :
           ecology_debug::serialize_sized_snapshot( view, context );
}

std::string overmap_ui::ecology_observer_snapshot_json()
{
    return ecology_observer_json( false );
}

std::string overmap_ui::ecology_observer_monitor_json()
{
    return ecology_observer_json( true );
}

static void refresh_ecology_view( overmap_ui::overmap_draw_data_t &data )
{
    avatar &player_character = get_avatar();
    const bool enabled = data.ecology_observer_controls && !data.overmap_only_auto_travel &&
                         player_character.has_trait( trait_DEBUG_CLAIRVOYANCE );
    data.ecology_enabled = enabled;
    if( !enabled ) {
        data.ecology_view = ecology_debug::view_snapshot();
        return;
    }

    tripoint_abs_omt query_center = ecology_effective_query_center( data );
    const bool center_changed = query_center != data.ecology_last_query_cursor;
    if( center_changed && !data.ecology_pinned ) {
        data.ecology_selected_id.clear();
    }

    ecology_debug::query_request request;
    request.enabled = true;
    request.now_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    request.region = ecology_query_region( query_center );
    request.filters = overmap_ui::ecology_query_filters( data.ecology_filter,
                      data.ecology_faction_filter, data.ecology_loaded_only );
    request.selected_id = data.ecology_selected_id;

    const long long current_turn = to_turns<long long>( calendar::turn - calendar::turn_zero );
    if( data.ecology_cache_matches( current_turn, query_center, request.region ) ) {
        return;
    }

    data.ecology_view = query_live_ecology( request );
    const tripoint_abs_omt previous_query_center = query_center;
    overmap_ui::reconcile_ecology_selection( data );
    query_center = ecology_effective_query_center( data );
    if( query_center != previous_query_center ) {
        request.region = ecology_query_region( query_center );
        request.selected_id = data.ecology_selected_id;
        data.ecology_view = query_live_ecology( request );
        overmap_ui::reconcile_ecology_selection( data );
    }
    if( data.ecology_selected_id.empty() && !data.overmap_only_auto_travel ) {
        const ecology_debug::entity_marker *at_cursor = overmap_ui::ecology_marker_at(
                    data, data.cursor_pos );
        if( at_cursor != nullptr ) {
            data.ecology_selected_id = at_cursor->id;
            request.selected_id = data.ecology_selected_id;
            data.ecology_view = query_live_ecology( request );
        }
    }

    data.ecology_last_query_turn = current_turn;
    data.ecology_last_query_cursor = query_center;
    data.ecology_last_query_region = request.region;
    data.ecology_last_query_filter = data.ecology_filter;
    data.ecology_last_query_faction_filter = data.ecology_faction_filter;
    data.ecology_last_query_loaded_only = data.ecology_loaded_only;
    data.ecology_last_query_selected_id = data.ecology_selected_id;
    overmap_ui::remember_ecology_observer_controls( data );
}

//forwards to cataimgui::draw_colored_text with automatic wrapping
void overmap_sidebar::draw_sidebar_text( const std::string_view &original_text,
        const nc_color &color )
{
    cataimgui::TextColoredParagraph( color, original_text );
    ImGui::NewLine();
}

overmap_sidebar::overmap_sidebar( overmap_ui::overmap_draw_data_t &data,
                                  const input_context &ictxt ) :
    cataimgui::window( _( "OVERMAP_SIDEBAR" ),
                       ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoNav ),
    draw_data( data ), ictxt( ictxt )
{
    init();
}

void overmap_sidebar::init()
{
}

void overmap_sidebar::draw_controls()
{
    // This info is always shown at the top of the sidebar
    draw_tile_info();
    ImGui::Separator();
    draw_settings_info();
    ImGui::Separator();
    draw_mission_info();
    ImGui::Separator();

    // This info can be scrolled through
    overmap_sidebar_uistate &om_sidebar_state = uistate.overmap_sidebar_state;
    ImGui::BeginChild( "Overmap Sidebar Scrolling Content", {0, 0}, 0, ImGuiWindowFlags_NoNav );
    if( draw_data.ecology_enabled ) {
        ImGui::Separator();
        draw_ecology();
    }
    bool &quickref = om_sidebar_state.quickref_header;
    ImGui::SetNextItemOpen( quickref );
    quickref = ImGui::CollapsingHeader( _( "Quick Reference" ) );
    if( quickref ) {
        draw_quick_reference();
    };
    bool &layers = om_sidebar_state.layers_header;
    ImGui::SetNextItemOpen( layers );
    layers = ImGui::CollapsingHeader( _( "Layers" ) );
    if( layers ) {
        draw_layer_info();
    }

    if( debug_mode || draw_data.debug_editor ) {
        bool &debug_info = om_sidebar_state.debug_header;
        ImGui::SetNextItemOpen( debug_info );
        debug_info = ImGui::CollapsingHeader( _( "Debug" ) );
        if( debug_info ) {
            draw_debug();
        }
    }
    ImGui::EndChild();
}

void overmap_sidebar::print_hint( const std::string &action, nc_color color )
{
    draw_sidebar_text( string_format( _( "%s - %s" ),
                                      ictxt.get_desc( action ), ictxt.get_action_name( action ) ), color );
}

void overmap_sidebar::draw_tile_info()
{
    const tripoint_abs_omt &cursor_pos = draw_data.cursor_pos;

    avatar &player_character = get_avatar();
    // Debug vision allows seeing everything
    const bool has_debug_vision = player_character.has_trait( trait_DEBUG_NIGHTVISION );
    const bool clairvoyant_tile = om_debug::reveals_overmap_tile( player_character, cursor_pos );
    const om_vision_level saved_vision = overmap_buffer.seen( cursor_pos );
    const om_vision_level center_vision = has_debug_vision || clairvoyant_tile ?
                                         om_vision_level::full : saved_vision;
    const bool viewing_weather = uistate.overmap_debug_weather || uistate.overmap_visible_weather;
    // If we're debugging hordes, find the monsters we've selected
    const int sight_points = !has_debug_vision ?
                             player_character.overmap_modified_sight_range( g->light_level( player_character.posz() ) ) :
                             100;

    // Draw text describing the overmap tile at the cursor position.
    if( center_vision != om_vision_level::unseen ) {
        const oter_t &ter = overmap_buffer.ter( cursor_pos ).obj();
        const auto sm_pos = project_to<coords::sm>( cursor_pos );

        if( ter.blends_adjacent( center_vision ) ) {
            oter_vision::blended_omt info = oter_vision::get_blended_omt_info( cursor_pos, center_vision );
            draw_sidebar_text( info.sym, info.color );
        } else {
            draw_sidebar_text( ter.get_symbol( center_vision ), ter.get_color( center_vision ) );
        }

        ImGui::SameLine();
        if( clairvoyant_tile && saved_vision != om_vision_level::full ) {
            draw_sidebar_text( ter.get_name( center_vision ), ter.get_color( center_vision ) );
        } else {
            overmap_buffer.display_description_at( sm_pos, debug_mode );
        }
        ImGui::NewLine();
        if( center_vision != om_vision_level::full ) {
            std::string vision_level_string;
            switch( center_vision ) {
                case om_vision_level::vague:
                    vision_level_string = _( "You can only make out vague details of what's here." );
                    break;
                case om_vision_level::outlines:
                    vision_level_string = _( "You can only make out outlines of what's here." );
                    break;
                case om_vision_level::details:
                    vision_level_string = _( "You can make out some details of what's here." );
                    break;
                default:
                    vision_level_string = _( "This is a bug!" );
                    break;
            }
            draw_sidebar_text( vision_level_string, c_light_gray );
        }
    } else {
        const oter_t &ter = oter_unexplored.obj();

        draw_sidebar_text( ter.get_symbol( om_vision_level::full ) + " ",
                           ter.get_color( om_vision_level::full ) );
        ImGui::SameLine();
        draw_sidebar_text( ter.get_name( om_vision_level::full ),
                           ter.get_color( om_vision_level::full ) );
    }

    // Describe the weather conditions on the following line, if weather is visible
    if( viewing_weather ) {
        const bool weather_is_visible = uistate.overmap_debug_weather ||
                                        player_character.overmap_los( cursor_pos, sight_points * 2 );
        if( weather_is_visible ) {
            draw_sidebar_text( _( "Weather: " ), c_white );
            ImGui::SameLine();
            draw_sidebar_text( overmap_ui::get_weather_at_point( cursor_pos )->name.translated(),
                               overmap_ui::get_weather_at_point( cursor_pos )->color );
        } else {
            draw_sidebar_text( _( "# Weather unknown" ), c_dark_gray );
        }
    } else {
        draw_sidebar_text( _( "Not viewing weather" ), c_dark_gray );
    }

    const std::string coords = display::overmap_position_text( cursor_pos );
    draw_sidebar_text( coords, c_red );
}

void overmap_sidebar::draw_settings_info()
{
    print_hint( "TOGGLE_FAST_SCROLL", uistate.overmap_fast_scroll ? c_pink : c_magenta );
    if( ictxt.is_registered_action( "TOGGLE_OVERMAP_ONLY_TRAVEL" ) ) {
        print_hint( "TOGGLE_OVERMAP_ONLY_TRAVEL", uistate.overmap_only_auto_travel ? c_pink : c_magenta );
    }
}

void overmap_sidebar::draw_quick_reference()
{
    draw_sidebar_text( _( "Use movement keys to pan." ), c_magenta );
    if( !ictxt.is_registered_action( "CHOOSE_DESTINATION" ) ) {
        print_hint( "LEVEL_UP" );
        print_hint( "LEVEL_DOWN" );
        print_hint( "CENTER" );
        print_hint( "QUIT" );
        return;
    }
    draw_sidebar_text( string_format( _( "Press %s to preview efficient route." ),
                                      ictxt.get_desc( "CHOOSE_DESTINATION" ) ), c_magenta );
    draw_sidebar_text( string_format( _( "Press %s to preview direct route." ),
                                      ictxt.get_desc( "CHOOSE_DESTINATION_DIRECT" ) ), c_magenta );
    draw_sidebar_text( _( "Press route button again to confirm." ), c_magenta );
    print_hint( "LEVEL_UP" );
    print_hint( "LEVEL_DOWN" );
    print_hint( "look" );
    print_hint( "CENTER" );
    print_hint( "CENTER_ON_DESTINATION" );
    print_hint( "GO_TO_DESTINATION" );
    print_hint( "SEARCH" );
    print_hint( "CREATE_NOTE" );
    print_hint( "DELETE_NOTE" );
    print_hint( "MARK_DANGER" );
    print_hint( "LIST_NOTES" );
    print_hint( "CREATE_POINT_OF_INTEREST" );
    print_hint( "MISSIONS" );
}

void overmap_sidebar::draw_layer_info()
{

    const tripoint_abs_omt &cursor_pos = draw_data.cursor_pos;
    const bool show_overlays = uistate.overmap_show_overlays || uistate.overmap_blinking;
    const bool is_explored = overmap_buffer.is_explored( cursor_pos );

    print_hint( "TOGGLE_MAP_NOTES", uistate.overmap_show_map_notes ? c_pink : c_magenta );
    print_hint( "TOGGLE_BLINKING", uistate.overmap_blinking ? c_pink : c_magenta );
    print_hint( "TOGGLE_OVERLAYS", show_overlays ? c_pink : c_magenta );
    print_hint( "TOGGLE_CITY_LABELS", uistate.overmap_show_city_labels ? c_pink : c_magenta );
    print_hint( "TOGGLE_HORDES", uistate.overmap_show_hordes ? c_pink : c_magenta );
    print_hint( "TOGGLE_MAP_REVEALS", uistate.overmap_show_revealed_omts ? c_pink : c_magenta );
    print_hint( "TOGGLE_EXPLORED", is_explored ? c_pink : c_magenta );
    print_hint( "TOGGLE_FOREST_TRAILS", uistate.overmap_show_forest_trails ? c_pink : c_magenta );
    print_hint( "TOGGLE_OVERMAP_WEATHER",
                !get_map().is_outside( get_player_character().pos_bub() ) ? c_dark_gray :
                uistate.overmap_visible_weather ? c_pink : c_magenta );
}

void overmap_sidebar::draw_debug()
{
    const tripoint_abs_omt &cursor_pos = draw_data.cursor_pos;
    avatar &player_character = get_avatar();
    // Debug vision allows seeing everything
    const bool has_debug_vision = player_character.has_trait( trait_DEBUG_NIGHTVISION );
    om_vision_level center_vision = has_debug_vision ? om_vision_level::full :
                                    overmap_buffer.seen( cursor_pos );

    if( debug_mode ) {
        print_hint( "TOGGLE_LAND_USE_CODES", uistate.overmap_show_land_use_codes ? c_pink : c_magenta );
    }
    if( draw_data.debug_editor ) {
        print_hint( "REVEAL_MAP", c_light_blue );
        print_hint( "LONG_TELEPORT", c_light_blue );
        print_hint( "PLACE_SPECIAL", c_light_blue );
        print_hint( "PLACE_TERRAIN", c_light_blue );
        print_hint( "SET_SPECIAL_ARGS", c_light_blue );
        print_hint( "MODIFY_HORDE", c_light_blue );
        print_hint( "PRINT_NOISE_MAPS", c_light_blue );
    }

    if( ( draw_data.debug_editor && center_vision != om_vision_level::unseen ) ||
        draw_data.debug_info ) {
        draw_sidebar_text( string_format( "current dimension: %s",
                                          g->get_dimension_prefix().str() ), c_white );
        draw_sidebar_text( string_format( "abs_omt: %s", cursor_pos.to_string() ), c_white );
        const oter_t &oter = overmap_buffer.ter( cursor_pos ).obj();
        draw_sidebar_text( string_format( "oter: %s (rot %d)", oter.id.str(),
                                          oter.get_rotation() ), c_white );
        draw_sidebar_text( string_format( "oter_type: %s", oter.get_type_id().str() ), c_white );
        // tileset ids come with a prefix that must be stripped
        draw_sidebar_text( string_format( "tileset id: '%s'",
                                          oter.get_tileset_id( center_vision ).substr( 3 ) ), c_white );
        std::vector<oter_id> predecessors = overmap_buffer.predecessors( cursor_pos );
        if( !predecessors.empty() ) {
            draw_sidebar_text( "predecessors:", c_white );
            for( auto pred = predecessors.rbegin(); pred != predecessors.rend(); ++pred ) {
                draw_sidebar_text( string_format( "- %s", pred->id().str() ), c_white );
            }
        }

        auto print_arguments = [&]( std::unordered_map<std::string, cata_variant> &map ) {
            for( const std::pair<const std::string, cata_variant> &arg : map ) {
                draw_sidebar_text( string_format( "%s = %s", arg.first, arg.second.get_string() ),
                                   c_white );
            }
        };
        std::optional<mapgen_arguments> *args = overmap_buffer.mapgen_args( cursor_pos );
        if( args ) {
            if( *args ) {
                print_arguments( ( **args ).map );
            } else {
                draw_sidebar_text( "Special scoped parameter values not set yet", c_yellow );
            }
        }
        std::optional<mapgen_arguments> args_omt_stack =
            overmap_buffer.get_existing_omt_stack_arguments( cursor_pos.xy() );
        if( args_omt_stack ) {
            print_arguments( args_omt_stack->map );
        }

        for( cube_direction dir : all_enum_values<cube_direction>() ) {
            if( std::string *join = overmap_buffer.join_used_at( { cursor_pos, dir } ) ) {
                draw_sidebar_text( string_format( "join %s: %s", io::enum_to_string( dir ), *join ),
                                   c_white );
            }
        }

        std::vector<std::unordered_multimap<tripoint_abs_ms, horde_entity>*> hordes =
            overmap_buffer.hordes_at( cursor_pos );

        if( !hordes.empty() ) {
            int horde_size = 0;
            for( std::unordered_multimap<tripoint_abs_ms, horde_entity> *horde : hordes ) {
                horde_size += horde->size();
                for( std::pair<const tripoint_abs_ms, horde_entity> &entity : *horde ) {
                    const mtype *horde_type = entity.second.get_type();
                    ImGui::Indent();
                    draw_sidebar_text( string_format( "Species: %s", horde_type->nname() ), c_blue );
                    draw_sidebar_text( string_format( "Interest: %d", entity.second.tracking_intensity ),
                                       c_blue );
                    draw_sidebar_text( string_format( "Target: %s",
                                                      entity.second.destination.to_string() ), c_blue );
                    ImGui::Unindent();
                    //mvwprintz(wbar, desc_pos + point(0, line_number++), c_red, "x"); ???
                }
            }
            draw_sidebar_text( string_format( "Horde, population: %d", horde_size ), c_white );
        }
    }
}

void overmap_sidebar::draw_ecology()
{
    draw_sidebar_text( _( "Ecology observer" ), c_white );
    draw_sidebar_text( string_format( _( "Filter: %s / %s / %s" ),
                                      ecology_filter_name( draw_data.ecology_filter ),
                                      ecology_faction_filter_name( draw_data.ecology_faction_filter ),
                                      draw_data.ecology_loaded_only ? _( "loaded" ) : _( "any load state" ) ),
                       c_light_gray );
    const auto draw_help = [this]() {
        draw_sidebar_text( _( "B bandit camp" ), c_light_red );
        draw_sidebar_text( _( "C cannibal camp" ), c_red );
        draw_sidebar_text( _( "b bandit dispatch" ), c_yellow );
        draw_sidebar_text( _( "c cannibal dispatch" ), c_pink );
        draw_sidebar_text( _( "? dispatch checkpoint/destination; current position unknown" ), c_yellow );
        draw_sidebar_text( _( "M Mi-go tower or camp" ), c_magenta );
        draw_sidebar_text( _( "m Mi-go dispatch member" ), c_pink );
        print_hint( "ECOLOGY_FILTER", c_light_blue );
        print_hint( "ECOLOGY_FACTION_FILTER", c_light_blue );
        print_hint( "ECOLOGY_LOADED_FILTER", draw_data.ecology_loaded_only ? c_pink : c_light_blue );
        print_hint( "ECOLOGY_SELECT", c_light_blue );
        print_hint( "ECOLOGY_FOLLOW", draw_data.ecology_pinned ? c_pink : c_light_blue );
        print_hint( "ECOLOGY_EDIT", c_light_blue );

    };

    const ecology_debug::query_metadata &metadata = draw_data.ecology_view.metadata;
    draw_sidebar_text( string_format( _( "Observer: %d considered, %d shown, %lld us" ),
                                      static_cast<int>( metadata.considered_count ),
                                      static_cast<int>( metadata.emitted_count ),
                                      metadata.query_microseconds ),
                       metadata.truncated ? c_yellow : c_dark_gray );
    if( metadata.truncated ) {
        draw_sidebar_text( string_format( _( "Truncated: %d dropped" ),
                                          static_cast<int>( metadata.dropped_count ) ),
                           c_yellow );
    }

    const auto selected_marker = std::find_if( draw_data.ecology_view.entities.begin(),
    draw_data.ecology_view.entities.end(), [this]( const ecology_debug::entity_marker & entity ) {
        return entity.id == draw_data.ecology_selected_id;
    } );
    if( selected_marker == draw_data.ecology_view.entities.end() ) {
        draw_sidebar_text( _( "No ecology entity selected." ), c_dark_gray );
        draw_help();
        return;
    }

    draw_sidebar_text( string_format( "%s  %s", selected_marker->alias, selected_marker->id ),
                       c_white );
    draw_sidebar_text( string_format( _( "%s / %s / %s" ),
                                      selected_marker->kind == ecology_debug::entity_kind::migo_tower ?
                                      _( "Mi-go site" ) : ecology_debug::to_string( selected_marker->kind ),
                                      selected_marker->owner,
                                      selected_marker->loaded ? _( "loaded" ) : _( "unloaded" ) ),
                       c_light_gray );
    draw_sidebar_text( string_format( _( "State: %s; provenance: %s" ), selected_marker->state,
                                      ecology_debug::to_string( selected_marker->provenance ) ),
                       c_light_gray );
    if( selected_marker->representative_npc_id ) {
        draw_sidebar_text( string_format( _( "Position: current npc #%d%s" ),
                                          *selected_marker->representative_npc_id,
                                          selected_marker->members_split ? _( "; members at different positions" ) : "" ),
                           c_light_gray );
    } else if( selected_marker->position_basis == "checkpoint" ) {
        draw_sidebar_text( _( "Position: historical route checkpoint" ), c_yellow );
    } else if( selected_marker->position_basis == "destination" ) {
        draw_sidebar_text( _( "Position: destination; current position unavailable" ), c_yellow );
    }
    if( selected_marker->unknown_member_positions > 0 ) {
        draw_sidebar_text( string_format( _( "Member positions unavailable: %d" ),
                                          selected_marker->unknown_member_positions ), c_yellow );
    }
    if( !draw_data.ecology_view.selected ) {
        draw_help();
        return;
    }
    const ecology_debug::selected_detail &detail = *draw_data.ecology_view.selected;
    if( detail.population ) {
        draw_sidebar_text( string_format( _( "Population: %d" ), *detail.population ), c_light_gray );
    }
    if( !detail.source_camp_id.empty() ) {
        draw_sidebar_text( string_format( _( "Source: %s" ), detail.source_camp_id ), c_light_gray );
    }
    draw_sidebar_text( string_format( _( "Phase: %s" ), detail.phase ), c_light_gray );
    if( detail.last_transition_minutes >= 0 ) {
        draw_sidebar_text( string_format( _( "Last transition: %d (%s)" ),
                                          detail.last_transition_minutes,
                                          detail.last_transition_reason ), c_light_gray );
    }
    if( !detail.blocked_reason.empty() ) {
        draw_sidebar_text( string_format( _( "Blocked: %s" ), detail.blocked_reason ), c_yellow );
    }
    if( !detail.evidence_reason.empty() ) {
        draw_sidebar_text( string_format( _( "Evidence: %s; age %d min" ), detail.evidence_reason,
                                          detail.evidence_age_minutes ), c_light_gray );
    }
    if( detail.next_deadline_minutes >= 0 ) {
        draw_sidebar_text( string_format( _( "Next deadline: %d" ), detail.next_deadline_minutes ),
                           c_light_gray );
    }
    if( selected_marker->kind == ecology_debug::entity_kind::migo_dispatch ) {
        if( detail.signal_source ) {
            draw_sidebar_text( string_format( _( "Signal area: %s" ),
                                              detail.signal_source->to_string() ), c_light_gray );
        }
        if( detail.target ) {
            draw_sidebar_text( string_format( detail.phase == "returning" ? _( "Home: %s" ) :
                                              _( "Shared sweep goal: %s" ),
                                              detail.target->to_string() ), c_light_gray );
        } else {
            draw_sidebar_text( _( "Shared sweep goal: unavailable" ), c_dark_gray );
        }
    } else if( selected_marker->kind != ecology_debug::entity_kind::migo_tower ) {
        draw_sidebar_text( string_format( _( "Destination: %s; route %d OMTs" ),
                                          detail.destination.to_string(),
                                          static_cast<int>( detail.route.size() ) ), c_light_gray );
    }
    for( const ecology_debug::member_detail &member : detail.members ) {
        const std::string name = member.name.empty() ?
                                 string_format( "npc#%d", member.npc_id.get_value() ) : member.name;
        const std::string hp = member.hp_percent ? std::to_string( *member.hp_percent ) + "%" : "?";
        draw_sidebar_text( string_format( _( "- %s [%d] HP %s; %s%s" ), name,
                                          member.npc_id.get_value(), hp, member.status,
                                          member.loaded ? _( "; loaded" ) : "" ), c_light_gray );
        if( member.position_ms ) {
            draw_sidebar_text( string_format( _( "  Current OMT: %s" ),
                                              project_to<coords::omt>( *member.position_ms ).to_string() ),
                               c_light_gray );
        }
    }
    draw_help();
}

void overmap_sidebar::draw_mission_info()
{
    const tripoint_abs_omt &cursor_pos = draw_data.cursor_pos;
    avatar &player_character = get_avatar();
    const tripoint_abs_omt target = om_debug::displayed_mission_target( player_character );
    const bool has_target = !target.is_invalid();

    if( has_target ) {
        const int distance = rl_dist( cursor_pos, target );
        std::string mission_name;
        mission *current_mission = player_character.get_active_mission();

        if( current_mission != nullptr ) {
            mission_name = player_character.get_active_mission()->name();

            draw_sidebar_text( _( "Current objective:" ), c_white );
        } else {
            mission_name = player_character.get_active_point_of_interest().text;

            draw_sidebar_text( _( "Current Point of Interest:" ), c_white );
        }
        draw_sidebar_text( mission_name, c_light_blue );
        const int above_below = target.z() - cursor_pos.z();
        std::string msg;
        if( above_below > 0 ) {
            msg = _( "Above us" );
        } else if( above_below < 0 ) {
            msg = _( "Below us" );
        }
        // One OMT is 24 tiles across, at 1x1 meters each, so we can simply do number of OMTs * 24
        units::length actual_distance = distance * 24_meter;
        const std::string dir_arrow = direction_arrow( direction_from( cursor_pos.xy(), target.xy() ) );
        //~Parenthesis is a real-world value for distance. Example string: "223 tiles (5.35km) ⇗"
        const std::string distance_str = string_format( _( "%1$d tiles (%2$s) %3$s" ),
                                         distance, length_to_string_approx( actual_distance ), dir_arrow );
        draw_sidebar_text( string_format( _( "Distance: %s" ), distance_str ), c_white );
        if( !msg.empty() ) {
            draw_sidebar_text( msg, c_white );
        }
    } else {
        draw_sidebar_text( _( "No mission selected." ), c_white );
    }
}

cataimgui::bounds overmap_sidebar::get_bounds()
{
#ifdef TILES
    float character_cell_width = static_cast<float>( fontwidth );
#else
    float character_cell_width = 1.0;
#endif
    ImVec2 viewport = ImGui::GetMainViewport()->WorkSize;
    // OVERMAP_LEGEND_WIDTH is our width in character cells in the
    // old-school terminal emulation, even though the overmap tiles
    // are a different size entirely.
    float width = static_cast<float>( OVERMAP_LEGEND_WIDTH ) * character_cell_width;
    float window_x_position = viewport.x - width;
    return { window_x_position,
             0,
             viewport.x - window_x_position,
             viewport.y
           };
}

void overmap_sidebar_uistate::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "overmap_sidebar_quickref", quickref_header );
    json.member( "overmap_sidebar_layers", layers_header );
    json.member( "overmap_sidebar_debug", debug_header );
    json.end_object();
}

void overmap_sidebar_uistate::deserialize( const JsonObject &jo )
{
    mandatory( jo, false, "overmap_sidebar_quickref", quickref_header );
    mandatory( jo, false, "overmap_sidebar_layers", layers_header );
    mandatory( jo, false, "overmap_sidebar_debug", debug_header );
}

namespace overmap_ui
{
// returns true if a note was created or edited, false otherwise
static bool create_note( const tripoint_abs_omt &curs,
                         std::optional<std::string> context = std::nullopt );

// returns true if a point of interest was created, false otherwise
static bool create_point_of_interest( const tripoint_abs_omt &curs );

// {note symbol, note color, offset to text}
std::tuple<char, nc_color, size_t> get_note_display_info( std::string_view note )
{
    std::tuple<char, nc_color, size_t> result {'N', c_yellow, 0};
    bool set_color  = false;
    bool set_symbol = false;

    size_t pos = 0;
    for( int i = 0; i < 2; ++i ) {
        // find the first non-whitespace non-delimiter
        pos = note.find_first_not_of( " :;", pos, 3 );
        if( pos == std::string::npos ) {
            return result;
        }

        // find the first following delimiter
        const size_t end = note.find_first_of( " :;", pos, 3 );
        if( end == std::string::npos ) {
            return result;
        }

        // set color or symbol
        if( !set_symbol && note[end] == ':' ) {
            std::get<0>( result ) = note[end - 1];
            std::get<2>( result ) = end + 1;
            set_symbol = true;
        } else if( !set_color && note[end] == ';' ) {
            std::get<1>( result ) = get_note_color( note.substr( pos, end - pos ) );
            std::get<2>( result ) = end + 1;
            set_color = true;
        }

        pos = end + 1;
    }

    return result;
}

static std::array<std::pair<nc_color, std::string>, npm_width *npm_height> get_overmap_neighbors(
    const tripoint_abs_omt &current )
{
    const bool has_debug_vision = get_player_character().has_trait( trait_DEBUG_NIGHTVISION );

    std::array<std::pair<nc_color, std::string>, npm_width *npm_height> map_around;
    int index = 0;
    const point shift( npm_width / 2, npm_height / 2 );
    for( const tripoint_abs_omt &dest :
         tripoint_range<tripoint_abs_omt>( current - shift, current + shift ) ) {
        nc_color ter_color = c_black;
        std::string ter_sym = " ";
        om_vision_level vision = has_debug_vision ? om_vision_level::full :
                                 overmap_buffer.seen( dest );
        if( vision != om_vision_level::unseen ) {
            // Only load terrain if we can actually see it
            oter_id cur_ter = overmap_buffer.ter( dest );
            ter_color = cur_ter->get_color( vision );
            ter_sym = cur_ter->get_symbol( vision );
        } else {
            ter_color = oter_unexplored.obj().get_color( om_vision_level::full );
            ter_sym = oter_unexplored.obj().get_symbol( om_vision_level::full );
        }
        map_around[index++] = std::make_pair( ter_color, ter_sym );
    }
    return map_around;
}

static void update_note_preview( std::string_view note,
                                 const std::array<std::pair<nc_color, std::string>, npm_width *npm_height> &map_around,
                                 const std::tuple<catacurses::window *, catacurses::window *, catacurses::window *>
                                 &preview_windows )
{
    auto om_symbol = get_note_display_info( note );
    const nc_color note_color = std::get<1>( om_symbol );
    const char symbol = std::get<0>( om_symbol );
    const std::string_view note_text = note.substr( std::get<2>( om_symbol ), std::string::npos );

    catacurses::window *w_preview = std::get<0>( preview_windows );
    catacurses::window *w_preview_title = std::get<1>( preview_windows );
    catacurses::window *w_preview_map   = std::get<2>( preview_windows );

    draw_border( *w_preview );
    // NOLINTNEXTLINE(cata-use-named-point-constants)
    mvwprintz( *w_preview, point( 1, 1 ), c_white, _( "Note preview" ) );
    wnoutrefresh( *w_preview );

    werase( *w_preview_title );
    nc_color default_color = c_unset;
    print_colored_text( *w_preview_title, point::zero, default_color, note_color, note_text,
                        report_color_error::no );
    int note_text_width = utf8_width( note_text );
    wattron( *w_preview_title, c_white );
    mvwaddch( *w_preview_title, point( note_text_width, 0 ), LINE_XOXO );
    // NOLINTNEXTLINE(cata-use-named-point-constants)
    mvwhline( *w_preview_title, point( 0, 1 ), LINE_OXOX, note_text_width );
    mvwaddch( *w_preview_title, point( note_text_width, 1 ), LINE_XOOX );
    wattroff( *w_preview_title, c_white );
    wnoutrefresh( *w_preview_title );

    const point npm_offset( point::south_east );
    werase( *w_preview_map );
    draw_border( *w_preview_map, c_yellow );
    for( int i = 0; i < npm_height; i++ ) {
        for( int j = 0; j < npm_width; j++ ) {
            const auto &ter = map_around[i * npm_width + j];
            mvwputch( *w_preview_map, npm_offset + point( j, i ), ter.first, ter.second );
        }
    }
    mvwputch( *w_preview_map, npm_offset + point( npm_width / 2, npm_height / 2 ),
              note_color, symbol );
    wnoutrefresh( *w_preview_map );
}

weather_type_id get_weather_at_point( const tripoint_abs_omt &pos )
{
    // Weather calculation is a bit expensive, so it's cached here.
    static std::map<tripoint_abs_omt, weather_type_id> weather_cache;
    static time_point last_weather_display = calendar::before_time_starts;
    if( last_weather_display != calendar::turn ) {
        last_weather_display = calendar::turn;
        weather_cache.clear();
    }
    auto iter = weather_cache.find( pos );
    if( iter == weather_cache.end() ) {
        const tripoint_abs_ms abs_ms_pos = project_to<coords::ms>( pos );
        const weather_generator_id &wgen = overmap_buffer.get_settings( pos ).weather;
        const weather_type_id weather = wgen->get_weather_conditions( abs_ms_pos, calendar::turn,
                                        g->get_seed() );
        iter = weather_cache.insert( std::make_pair( pos, weather ) ).first;
    }
    return iter->second;
}

static bool get_scent_glyph( const tripoint_abs_omt &pos, nc_color &ter_color,
                             std::string &ter_sym )
{
    scent_trace possible_scent = overmap_buffer.scent_at( pos );
    if( possible_scent.creation_time != calendar::before_time_starts ) {
        color_manager &color_list = get_all_colors();
        int i = 0;
        time_duration scent_age = calendar::turn - possible_scent.creation_time;
        while( i < num_colors && scent_age > 0_turns ) {
            i++;
            scent_age /= 10;
        }
        ter_color = color_list.get( static_cast<color_id>( i ) );
        int scent_strength = possible_scent.initial_strength;
        char c = '0';
        while( c <= '9' && scent_strength > 0 ) {
            c++;
            scent_strength /= 10;
        }
        ter_sym = std::string( 1, c );
        return true;
    }
    // but it makes no scents!
    return false;
}

static void draw_city_labels( const catacurses::window &w, const tripoint_abs_omt &center )
{
    const int win_x_max = getmaxx( w );
    const int win_y_max = getmaxy( w );
    const int sm_radius = std::max( win_x_max, win_y_max );

    const point screen_center_pos( win_x_max / 2, win_y_max / 2 );

    for( const city_reference &element : overmap_buffer.get_cities_near(
             project_to<coords::sm>( center ), sm_radius ) ) {
        const point_abs_omt city_pos =
            project_to<coords::omt>( element.abs_sm_pos.xy() );
        const point_rel_omt screen_pos( city_pos - center.xy() + screen_center_pos );

        const int text_width = utf8_width( element.city->name, true );
        const int text_x_min = screen_pos.x() - text_width / 2;
        const int text_x_max = text_x_min + text_width;
        const int text_y = screen_pos.y();

        if( text_x_min < 0 ||
            text_x_max > win_x_max ||
            text_y < 0 ||
            text_y > win_y_max ) {
            continue;   // outside of the window bounds.
        }

        if( screen_center_pos.x >= ( text_x_min - 1 ) &&
            screen_center_pos.x <= text_x_max &&
            screen_center_pos.y >= ( text_y - 1 ) &&
            screen_center_pos.y <= ( text_y + 1 ) ) {
            continue;   // right under the cursor.
        }

        const tripoint_abs_omt city_tile( city_pos, center.z() );
        if( om_debug::displayed_terrain_vision( get_avatar(), city_tile ) <= om_vision_level::outlines ) {
            continue;   // haven't seen it.
        }

        mvwprintz( w, point( text_x_min, text_y ), i_yellow, element.city->name );
    }
}

static void draw_camp_labels( const catacurses::window &w, const tripoint_abs_omt &center )
{
    const int win_x_max = getmaxx( w );
    const int win_y_max = getmaxy( w );
    const int sm_radius = std::max( win_x_max, win_y_max );

    const point screen_center_pos( win_x_max / 2, win_y_max / 2 );

    for( const camp_reference &element : overmap_buffer.get_camps_near(
             project_to<coords::sm>( center ), sm_radius ) ) {
        const point_abs_omt camp_pos( element.camp->camp_omt_pos().xy() );
        const point screen_pos( ( camp_pos - center.xy() ).raw() + screen_center_pos );
        const int text_width = utf8_width( element.camp->camp_name(), true );
        const int text_x_min = screen_pos.x - text_width / 2;
        const int text_x_max = text_x_min + text_width;
        const int text_y = screen_pos.y;
        const std::string camp_name = element.camp->camp_name();
        if( text_x_min < 0 ||
            text_x_max > win_x_max ||
            text_y < 0 ||
            text_y > win_y_max ) {
            continue;   // outside of the window bounds.
        }

        if( screen_center_pos.x >= ( text_x_min - 1 ) &&
            screen_center_pos.x <= text_x_max &&
            screen_center_pos.y >= ( text_y - 1 ) &&
            screen_center_pos.y <= ( text_y + 1 ) ) {
            continue;   // right under the cursor.
        }

        if( !overmap_buffer.seen_more_than( tripoint_abs_omt( camp_pos, center.z() ),
                                            om_vision_level::outlines ) ) {
            continue;   // haven't seen it.
        }

        mvwprintz( w, point( text_x_min, text_y ), i_white, camp_name );
    }
}

namespace
{
class map_notes_callback : public uilist_callback
{
    private:
        overmapbuffer::t_notes_vector _notes;
        int _z;
        int _selected = 0;

        catacurses::window w_preview;
        catacurses::window w_preview_title;
        catacurses::window w_preview_map;
        std::tuple<catacurses::window *, catacurses::window *, catacurses::window *> preview_windows;
        ui_adaptor ui;

        point_abs_omt point_selected() {
            return _notes[_selected].first;
        }
        tripoint_abs_omt note_location() {
            return tripoint_abs_omt( point_selected(), _z );
        }
    public:
        map_notes_callback( const overmapbuffer::t_notes_vector &notes, int z )
            : _notes( notes ), _z( z ) {
            ui.on_screen_resize( [this]( ui_adaptor & ui ) {
                w_preview = catacurses::newwin( npm_height + 2, max_note_display_length - npm_width - 1,
                                                point( npm_width + 2, 2 ) );
                w_preview_title = catacurses::newwin( 2, max_note_display_length + 1, point::zero );
                w_preview_map = catacurses::newwin( npm_height + 2, npm_width + 2, point( 0, 2 ) );
                preview_windows = std::make_tuple( &w_preview, &w_preview_title, &w_preview_map );

                ui.position( point::zero, point( max_note_display_length + 1, npm_height + 4 ) );
            } );
            ui.mark_resize();

            ui.on_redraw( [this]( const ui_adaptor & ) {
                if( _selected >= 0 && static_cast<size_t>( _selected ) < _notes.size() ) {
                    const tripoint_abs_omt note_pos = note_location();
                    const auto map_around = get_overmap_neighbors( note_pos );
                    update_note_preview( overmap_buffer.note( note_pos ), map_around, preview_windows );
                } else {
                    update_note_preview( {}, {}, preview_windows );
                }
            } );
        }
        bool key( const input_context &ctxt, const input_event &event, int, uilist *menu ) override {
            _selected = menu->selected;
            if( _selected >= 0 && _selected < static_cast<int>( _notes.size() ) ) {
                const std::string &action = ctxt.input_to_action( event );
                if( action == "DELETE_NOTE" ) {
                    if( overmap_buffer.has_note( note_location() ) &&
                        query_yn( _( "Really delete note?" ) ) ) {
                        overmap_buffer.delete_note( note_location() );
                    }
                    menu->ret = UILIST_MAP_NOTE_DELETED;
                    return true;
                }
                if( action == "EDIT_NOTE" ) {
                    if( create_note( note_location() ) ) {
                        menu->ret = UILIST_MAP_NOTE_EDITED;
                    }
                    return true;
                }
                if( action == "MARK_DANGER" ) {
                    const int danger_radius = overmap_buffer.note_danger_radius( note_location() );
                    if( danger_radius >= 0 &&
                        query_yn( _( "Remove dangerous mark?" ) ) ) {
                        overmap_buffer.mark_note_dangerous( note_location(), 0, false );
                        menu->ret = UILIST_MAP_NOTE_EDITED;
                        return true;
                    } else {
                        bool has_note = overmap_buffer.has_note( note_location() );
                        if( !has_note ) {
                            has_note = create_note( note_location(), _( "Create a danger note." ) );
                        }
                        if( !has_note ) {
                            return true;
                        }
                        const int max_amount = 20;
                        int amount = clamp( danger_radius, 0, max_amount );
                        // NOLINTNEXTLINE(cata-text-style): No need for two whitespaces
                        if( query_int( amount, true, _( "Danger radius in overmap squares? (0-%d)" ), max_amount )
                            && amount >= 0 && amount <= max_amount ) {
                            overmap_buffer.mark_note_dangerous( note_location(), amount, true );
                            menu->ret = UILIST_MAP_NOTE_EDITED;
                            return true;
                        }
                    }
                }
            }
            return false;
        }
        void select( uilist *menu ) override {
            _selected = menu->selected;
            ui.invalidate_ui();
        }
};
} // namespace

static point_abs_omt draw_notes( const tripoint_abs_omt &origin )
{
    point_abs_omt result = point_abs_omt::invalid;

    bool refresh = true;
    bool first = true;
    uilist nmenu;
    while( refresh ) {
        refresh = false;
        nmenu.color_error( false );
        int selected = nmenu.selected;
        nmenu.init();
        nmenu.selected = selected;
        nmenu.desc_enabled = true;
        nmenu.input_category = "OVERMAP_NOTES";
        nmenu.additional_actions.emplace_back( "DELETE_NOTE", translation() );
        nmenu.additional_actions.emplace_back( "EDIT_NOTE", translation() );
        nmenu.additional_actions.emplace_back( "MARK_DANGER", translation() );
        const input_context ctxt( nmenu.input_category, keyboard_mode::keycode );
        nmenu.text = string_format(
                         _( "<%s> - center on note, <%s> - edit note, <%s> - mark as dangerous, <%s> - delete note, <%s> - close window" ),
                         colorize( ctxt.get_desc( "CONFIRM", 1 ), c_yellow ),
                         colorize( ctxt.get_desc( "EDIT_NOTE", 1 ), c_yellow ),
                         colorize( ctxt.get_desc( "MARK_DANGER", 1 ), c_red ),
                         colorize( ctxt.get_desc( "DELETE_NOTE", 1 ), c_yellow ),
                         colorize( ctxt.get_desc( "QUIT", 1 ), c_yellow )
                     );
        int row = 0;
        overmapbuffer::t_notes_vector notes = overmap_buffer.get_all_notes( origin.z() );
        nmenu.title = string_format( _( "Map notes (%d)" ), notes.size() );
        for( const auto &point_with_note : notes ) {
            const point_abs_omt p = point_with_note.first;
            if( first && p == origin.xy() ) {
                nmenu.selected = row;
            }
            const std::string &note = point_with_note.second;
            auto om_symbol = get_note_display_info( note );
            const nc_color note_color = std::get<1>( om_symbol );
            const std::string note_symbol = std::string( 1, std::get<0>( om_symbol ) );
            const std::string note_text = note.substr( std::get<2>( om_symbol ), std::string::npos );
            point_abs_omt p_omt( p );
            const point_abs_omt p_player = get_player_character().pos_abs_omt().xy();
            const int distance_player = rl_dist( p_player, p_omt );
            const point_abs_sm sm_pos = project_to<coords::sm>( p_omt );
            const point_abs_om p_om = project_to<coords::om>( p_omt );
            const std::string location_desc =
                overmap_buffer.get_description_at( tripoint_abs_sm( sm_pos, origin.z() ) );
            const bool is_dangerous =
                overmap_buffer.is_marked_dangerous( tripoint_abs_omt( p, origin.z() ) );
            const int note_danger_radius = overmap_buffer.note_danger_radius( tripoint_abs_omt( p,
                                           origin.z() ) );
            nc_color bracket_color = note_danger_radius >= 0 ? c_red : c_light_gray;
            std::string danger_desc_text = note_danger_radius >= 0 ? string_format(
                                               _( "DANGEROUS AREA!  (R=%d)" ),
                                               note_danger_radius ) : is_dangerous ? _( "IN DANGEROUS AREA!" ) : "";
            nmenu.addentry_desc(
                string_format( colorize( _( "[%s] %s" ), bracket_color ), colorize( note_symbol, note_color ),
                               note_text ),
                string_format(
                    _( "<color_red>LEVEL %i, %d'%d, %d'%d</color>: %s "
                       "(Distance: <color_white>%d</color>) <color_red>%s</color>" ),
                    origin.z(), p_om.x(), p_omt.x(), p_om.y(), p_omt.y(), location_desc,
                    distance_player, danger_desc_text ) );
            nmenu.entries[row].ctxt =
                string_format( _( "<color_light_gray>Distance: </color><color_white>%d</color>" ),
                               distance_player );
            row++;
        }
        map_notes_callback cb( notes, origin.z() );
        nmenu.callback = &cb;
        nmenu.query();
        if( nmenu.ret == UILIST_MAP_NOTE_DELETED || nmenu.ret == UILIST_MAP_NOTE_EDITED ) {
            refresh = true;
        } else if( nmenu.ret >= 0 && nmenu.ret < static_cast<int>( notes.size() ) ) {
            result = notes[nmenu.ret].first;
            refresh = false;
        }
        first = false;
    }
    return result;
}

static bool get_and_assign_los( int &los, avatar &player_character, const tripoint_abs_omt &omp,
                                const int &sight_points )
{
    if( los == -1 ) {
        los = player_character.overmap_los( omp, sight_points );
    }

    return los;
}

static std::unordered_map<point_abs_omt, bool> generated_omts;

bool is_generated_omt( const point_abs_omt &omp )
{
    if( const auto it = generated_omts.find( omp ); it != generated_omts.end() ) {
        return it->second;
    }
    const bool generated = MAPBUFFER.submap_exists_approx( { project_to<coords::sm>( omp ), 0 } );
    generated_omts.insert( { omp, generated } );
    return generated;
}

static void draw_ascii( const catacurses::window &w, overmap_draw_data_t &data )
{
    const tripoint_abs_omt &orig = data.origin_pos;
    const tripoint_abs_omt &cursor_pos = data.cursor_pos;
    const std::vector<tripoint_abs_omt> &display_path = data.display_path;
    bool blink = uistate.overmap_show_overlays;

    const int om_map_width = OVERMAP_WINDOW_WIDTH;
    const int om_map_height = OVERMAP_WINDOW_HEIGHT;
    const int om_half_width = om_map_width / 2;
    const int om_half_height = om_map_height / 2;

    avatar &player_character = get_avatar();
    // Target of current objective
    const tripoint_abs_omt target = om_debug::displayed_mission_target( player_character );
    const bool has_target = !target.is_invalid();
    // Debug vision allows seeing everything
    const bool has_debug_vision = player_character.has_trait( trait_DEBUG_NIGHTVISION );
    // sight_points is hoisted for speed reasons.
    const int sight_points = !has_debug_vision ?
                             player_character.overmap_modified_sight_range( g->light_level( player_character.posz() ) ) :
                             100;

    oter_display_lru lru_cache;
    oter_display_options oter_opts( orig, sight_points );
    oter_opts.show_weather = ( uistate.overmap_debug_weather || uistate.overmap_visible_weather ) &&
                             cursor_pos.z() == OVERMAP_HEIGHT;
    oter_opts.show_pc = true;
    oter_opts.debug_scent = data.debug_scent;
    oter_opts.show_map_revealed = uistate.overmap_show_revealed_omts;
    oter_opts.showhordes = uistate.overmap_show_hordes;
    oter_opts.show_explored = data.show_explored;

    std::string &sZoneName = oter_opts.sZoneName;
    tripoint_abs_omt &tripointZone = oter_opts.tripointZone;
    const zone_manager &zones = zone_manager::get_manager();

    oter_opts.mission_target = target;

    std::vector<std::pair<nc_color, std::string>> corner_text;

    if( data.overmap_only_auto_travel ) {
        tripoint_abs_omt &next_path = player_character.omt_path.back();
        data.cursor_pos = next_path;
        oter_opts.center = next_path;
        blink = true;
        corner_text.emplace_back( c_yellow, _( "AUTO TRAVELING" ) );
    }
    oter_opts.blink = blink;

    if( data.iZoneIndex != -1 ) {
        const zone_data &zone = zones.get_zones()[data.iZoneIndex].get();
        sZoneName = zone.get_name();
        tripointZone = project_to<coords::omt>(
                           zone.get_center_point() );
    }

    const tripoint_abs_omt corner = cursor_pos - point( om_half_width, om_half_height );

    // For use with place_special: cache the color and symbol of each submap
    // and record the bounds to optimize lookups below
    std::unordered_map<point_rel_omt, std::pair<std::string, nc_color>> special_cache;

    point_rel_omt s_begin;
    point_rel_omt s_end;
    if( blink && uistate.place_special ) {
        for( const overmap_special_terrain &s_ter : uistate.place_special->preview_terrains() ) {
            // Preview should only yield the terrains on the zero z-level
            cata_assert( s_ter.p.z() == 0 );

            const point_rel_omt rp( om_direction::rotate( s_ter.p.xy(), uistate.omedit_rotation ) );
            const oter_id oter = s_ter.terrain->get_rotated( uistate.omedit_rotation );

            special_cache.insert( std::make_pair( rp, std::make_pair( oter->get_symbol( om_vision_level::full ),
                                                  oter->get_color( om_vision_level::full ) ) ) );

            s_begin.x() = std::min( s_begin.x(), rp.x() );
            s_begin.y() = std::min( s_begin.y(), rp.y() );
            s_end.x() = std::max( s_end.x(), rp.x() );
            s_end.y() = std::max( s_end.y(), rp.y() );
        }
    }

    // Cache NPCs since time to draw them is linear (per seen tile) with their count
    std::unordered_set<tripoint_abs_omt> &npc_path_route = oter_opts.npc_path_route;
    std::unordered_map<point_abs_omt, int> &player_path_route = oter_opts.player_path_route;
    std::unordered_map<tripoint_abs_omt, oter_display_options::npc_coloring> &npc_color =
        oter_opts.npc_color;
    auto npcs_near_player = om_debug::npc_markers_for_view( player_character, cursor_pos,
                            std::max( om_half_width, om_half_height ) + 1, sight_points );
    if( blink ) {
        // get seen NPCs
        for( const auto &np : npcs_near_player ) {
            if( np->posz() != cursor_pos.z() ) {
                continue;
            }

            // Since most hostiles are "bandits", including *ambushes*, being able to see them in advance makes them largely impotent.
            // This can be revisited when/if we get NPC overmap behavior to act in a more directed hostile fashion.
            const bool debug_traveler = om_debug::shows_random_traveler( player_character, *np );
            if( np->guaranteed_hostile() && !debug_traveler ) {
                continue;
            }

            const tripoint_abs_omt pos = np->pos_abs_omt();
            if( debug_traveler || has_debug_vision ||
                overmap_buffer.seen_more_than( pos, om_vision_level::details ) ) {
                auto iter = npc_color.find( pos );
                nc_color np_color = np->basic_symbol_color();
                if( iter == npc_color.end() ) {
                    npc_color[pos] = { np_color, 1 };
                } else {
                    iter->second.count++;
                    // Randomly change to new NPC's color
                    if( iter->second.color != np_color && one_in( iter->second.count ) ) {
                        iter->second.color = np_color;
                    }
                }
            }
        }
        std::vector<npc *> followers;
        overmap_buffer.populate_followers_vec( followers );
        if( !display_path.empty() ) {
            for( const tripoint_abs_omt &elem : display_path ) {
                npc_path_route.insert( elem );
            }
        }
        // get all traveling NPCs for the debug menu to show pathfinding routes.
        if( g->debug_pathfinding ) {
            for( auto &elem : overmap_buffer.get_npcs_near_player( 200 ) ) {
                if( !elem ) {
                    continue;
                }
                npc *npc_to_add = elem.get();
                if( npc_to_add->mission == NPC_MISSION_TRAVELLING && !npc_to_add->omt_path.empty() ) {
                    for( auto &elem : npc_to_add->omt_path ) {
                        npc_path_route.insert( elem );
                    }
                }
            }
        }
        for( auto &elem : player_character.omt_path ) {
            player_path_route[ elem.xy() ] = elem.z();
        }
        for( npc * const &np : followers ) {
            const tripoint_abs_omt pos = np->pos_abs_omt();
            if( pos.z() != cursor_pos.z() ||
                ( !has_debug_vision && overmap_buffer.seen( pos ) == om_vision_level::unseen ) ) {
                continue;
            }
            auto iter = npc_color.find( pos );
            nc_color np_color = np->basic_symbol_color();
            if( iter == npc_color.end() ) {
                npc_color[pos] = { np_color, 1 };
            } else {
                iter->second.count++;
                // Randomly change to new NPC's color
                if( iter->second.color != np_color && one_in( iter->second.count ) ) {
                    iter->second.color = np_color;
                }
            }
        }
    }

    for( int i = 0; i < om_map_width; ++i ) {
        for( int j = 0; j < om_map_height; ++j ) {
            const tripoint_abs_omt omp = corner + point( i, j );
            nc_color ter_color = c_black;
            std::string ter_sym = " ";

            const om_vision_level vision = has_debug_vision ? om_vision_level::full :
                                           om_debug::displayed_terrain_vision( player_character, omp );

            oter_display_args oter_args( vision );
            std::tie( ter_sym, ter_color ) = oter_symbol_and_color( omp, oter_args, oter_opts, &lru_cache );

            if( data.ecology_enabled && omp != player_character.pos_abs_omt() ) {
                const ecology_debug::entity_marker *ecology_marker =
                    overmap_ui::ecology_marker_at( data, omp );
                if( ecology_marker != nullptr ) {
                    std::tie( ter_sym, ter_color ) =
                        overmap_ui::ecology_marker_display( *ecology_marker );
                }
            }

            // Are we debugging monster groups?
            if( blink && uistate.overmap_debug_mongroup ) {
                // TODO Check if this tile is a target of the currently highlighted horde.
                std::vector<std::unordered_multimap<tripoint_abs_ms, horde_entity>*> hordes = overmap_buffer.hordes_at(
                            omp );
                if( !hordes.empty() ) {
                    ter_sym = "+";
                } else {
                    const auto &groups = overmap_buffer.monsters_at( omp );
                    for( const mongroup *mgp : groups ) {
                        if( mgp->type == GROUP_FOREST ) {
                            // Don't flood the map with forest creatures.
                            continue;
                        }
                        if( mgp->horde && mgp->type == GROUP_NEMESIS ) {
                            // nemesis horde shows as &
                            ter_sym = "&";
                            ter_color = c_red;
                            break;
                        }
                        // Regular groups show as -
                        ter_sym = "-";
                    }
                }
                // Set the color only if we encountered an eligible group.
                if( ter_sym == "+" || ter_sym == "-" ) {
                    if( get_and_assign_los( oter_args.los, player_character, omp, sight_points ) ) {
                        ter_color = c_light_blue;
                    } else {
                        ter_color = c_blue;
                    }
                }
            }

            // Preview for place_terrain or place_special
            if( uistate.place_terrain || uistate.place_special ) {
                if( blink && uistate.place_terrain && omp.xy() == cursor_pos.xy() ) {
                    ter_color = uistate.place_terrain->get_color( om_vision_level::full );
                    ter_sym = uistate.place_terrain->get_symbol( om_vision_level::full );
                } else if( blink && uistate.place_special ) {
                    const point_rel_omt from_center = omp.xy() - cursor_pos.xy();
                    if( from_center.x() >= s_begin.x() && from_center.x() <= s_end.x() &&
                        from_center.y() >= s_begin.y() && from_center.y() <= s_end.y() ) {
                        const auto sm = special_cache.find( from_center );

                        if( sm != special_cache.end() ) {
                            ter_color = sm->second.second;
                            ter_sym = sm->second.first;
                        }
                    }
                }
                // Highlight areas that already have been generated
                if( is_generated_omt( omp.xy() ) ) {
                    ter_color = red_background( ter_color );
                }
            }

            if( omp.xy() == cursor_pos.xy() && !uistate.place_special ) {
                mvwputch_hi( w, point( i, j ), ter_color, ter_sym );
            } else {
                mvwputch( w, point( i, j ), ter_color, ter_sym );
            }
        }
    }

    if( cursor_pos.z() == 0 && uistate.overmap_show_city_labels ) {
        draw_city_labels( w, cursor_pos );
        draw_camp_labels( w, cursor_pos );
    }

    half_open_rectangle<point_abs_omt> screen_bounds(
        corner.xy(), corner.xy() + point( om_map_width, om_map_height ) );

    if( has_target && blink && !screen_bounds.contains( target.xy() ) ) {
        point_rel_omt marker = clamp( target.xy(), screen_bounds ) - corner.xy();
        std::string marker_sym = " ";

        switch( direction_from( cursor_pos.xy(), target.xy() ) ) {
            case direction::NORTH:
                marker_sym = "^";
                break;
            case direction::NORTHEAST:
                marker_sym = LINE_OOXX_S;
                break;
            case direction::EAST:
                marker_sym = ">";
                break;
            case direction::SOUTHEAST:
                marker_sym = LINE_XOOX_S;
                break;
            case direction::SOUTH:
                marker_sym = "v";
                break;
            case direction::SOUTHWEST:
                marker_sym = LINE_XXOO_S;
                break;
            case direction::WEST:
                marker_sym = "<";
                break;
            case direction::NORTHWEST:
                marker_sym = LINE_OXXO_S;
                break;
            default:
                break; //Do nothing
        }
        mvwputch( w, marker.raw(), c_red, marker_sym );
    }

    if( !data.message.empty() ) {
        corner_text.emplace_back( c_white, data.message );
    }

    if( oter_opts.show_weather ) {
        corner_text.emplace_back( c_yellow, _( "WEATHER MODE" ) );
    }

    data.markers.append_note_text( cursor_pos, corner_text );

    const bool sees_cursor = has_debug_vision ||
                             overmap_buffer.seen_more_than( cursor_pos, om_vision_level::details );
    for( const auto &npc : npcs_near_player ) {
        if( !npc->marked_for_death && npc->pos_abs_omt() == cursor_pos &&
            ( om_debug::shows_random_traveler( player_character, *npc ) ||
              ( sees_cursor && !npc->guaranteed_hostile() ) ) ) {
            corner_text.emplace_back( npc->basic_symbol_color(), npc->get_name() );
        }
    }

    for( om_vehicle &v : overmap_buffer.get_vehicle( cursor_pos ) ) {
        corner_text.emplace_back( c_white, v.name );
    }

    if( !corner_text.empty() ) {
        int maxlen = 0;
        for( const auto &line : corner_text ) {
            maxlen = std::max( maxlen, utf8_width( line.second, true ) );
        }

        mvwrectf( w, point( 2, 2 ), c_yellow, ' ', maxlen, corner_text.size() );
        for( size_t i = 0; i < corner_text.size(); i++ ) {
            const auto &pr = corner_text[i];
            nc_color default_color = c_unset;
            print_colored_text( w, point( 2, i + 2 ), default_color, pr.first, pr.second,
                                report_color_error::no );
        }
        wattron( w, c_white );
        mvwaddch( w, point::south_east, LINE_OXXO ); // .-
        mvwhline( w, point( 2, 1 ), LINE_OXOX, maxlen ); // -
        mvwaddch( w, point( 1, corner_text.size() + 2 ), LINE_XXOO ); // '-
        mvwvline( w, point( 1, 2 ), LINE_XOXO, corner_text.size() ); // |
        mvwvline( w, point( maxlen + 2, 2 ), LINE_XOXO, corner_text.size() ); // |
        mvwaddch( w, point( maxlen + 2, 1 ), LINE_OOXX ); // -.
        mvwhline( w, point( 2, corner_text.size() + 2 ), LINE_OXOX, maxlen + 1 ); // -
        mvwaddch( w, point( maxlen + 2, corner_text.size() + 2 ), LINE_XOOX ); // -'
        wattroff( w, c_white );
    }

    if( !sZoneName.empty() && tripointZone.xy() == cursor_pos.xy() ) {
        std::string sTemp = _( "Zone:" );
        sTemp += " " + sZoneName;

        const int length = utf8_width( sTemp );
        mvwprintz( w, point( 0, om_map_height - 1 ), c_yellow, sTemp );
        wattron( w, c_white );
        mvwhline( w, point( 0, om_map_height - 2 ), LINE_OXOX, length + 1 );
        mvwaddch( w, point( length, om_map_height - 2 ), LINE_OOXX );
        mvwaddch( w, point( length, om_map_height - 1 ), LINE_XOXO );
        wattroff( w, c_white );
    }

    // draw nice crosshair around the cursor
    if( blink && !uistate.place_terrain && !uistate.place_special ) {
        wattron( w, c_light_gray );
        mvwaddch( w, point( om_half_width - 1, om_half_height - 1 ), LINE_OXXO );
        mvwaddch( w, point( om_half_width + 1, om_half_height - 1 ), LINE_OOXX );
        mvwaddch( w, point( om_half_width - 1, om_half_height + 1 ), LINE_XXOO );
        mvwaddch( w, point( om_half_width + 1, om_half_height + 1 ), LINE_XOOX );
        wattroff( w, c_light_gray );
    }
    // Done with all drawing!
    wnoutrefresh( w );
}

#if defined(TILES)
tiles_redraw_info redraw_info;
#endif

static void draw( overmap_draw_data_t &data )
{
    cata_assert( static_cast<bool>( data.ui ) );
    refresh_ecology_view( data );
#if defined( TILES )
    if( use_tiles && use_tiles_overmap ) {
        redraw_info = tiles_redraw_info { data.cursor_pos, uistate.overmap_show_overlays };
        werase( g->w_overmap );
        // trigger the actual redraw code in sdltiles.cpp
        wnoutrefresh( g->w_overmap );
        return;
    }
#endif // TILES
    draw_ascii( g->w_overmap, data );
}

static bool create_note( const tripoint_abs_omt &curs, std::optional<std::string> context )
{
    const std::string old_note = overmap_buffer.note( curs );
    if( !context ) {
        if( old_note.empty() ) {
            context = _( "Add a note to the map." );
        } else {
            context = _( "Edit an existing note." );
        }
    }
    std::string color_notes = string_format( "%s\n%s\n\n",
                              *context,
                              _( "For a custom GLYPH or COLOR follow the examples below.  "
                                 "Default GLYPH and COLOR looks like this: "
                                 "<color_yellow>N</color>" ) );

    color_notes += _( "Color codes: " );
    for( const std::pair<const std::string, note_color> &color_pair : get_note_color_names() ) {
        // The color index is not translatable, but the name is.
        //~ %1$s: note color abbreviation, %2$s: note color name
        color_notes += string_format( pgettext( "note color", "%1$s:%2$s, " ), color_pair.first,
                                      colorize( color_pair.second.name, color_pair.second.color ) );
    }

    std::string helper_text = string_format( ".\n\n%s\n%s\n%s\n\n",
                              _( "Type GLYPH<color_yellow>:</color>TEXT to set a custom glyph." ),
                              _( "Type COLOR<color_yellow>;</color>TEXT to set a custom color." ),
                              // NOLINTNEXTLINE(cata-text-style): literal exclamation mark
                              _( "Examples: B:Base | g;Loot | !:R;Minefield" ) );
    color_notes = color_notes.replace( color_notes.end() - 2, color_notes.end(),
                                       helper_text );
    std::string title = _( "Note:" );

    std::string new_note = old_note;
    auto map_around = get_overmap_neighbors( curs );

    catacurses::window w_preview;
    catacurses::window w_preview_title;
    catacurses::window w_preview_map;
    std::tuple<catacurses::window *, catacurses::window *, catacurses::window *> preview_windows;

    ui_adaptor ui;
    ui.on_screen_resize( [&]( ui_adaptor & ui ) {
        w_preview = catacurses::newwin( npm_height + 2,
                                        max_note_display_length - npm_width - 1,
                                        point( npm_width + 2, 2 ) );
        w_preview_title = catacurses::newwin( 2, max_note_display_length + 1,
                                              point::zero );
        w_preview_map = catacurses::newwin( npm_height + 2, npm_width + 2,
                                            point( 0, 2 ) );
        preview_windows = std::make_tuple( &w_preview, &w_preview_title, &w_preview_map );

        ui.position( point::zero, point( max_note_display_length + 1, npm_height + 4 ) );
    } );
    ui.mark_resize();

    ui.on_redraw( [&]( const ui_adaptor & ) {
        update_note_preview( new_note, map_around, preview_windows );
    } );

    bool esc_pressed = false;
    string_input_popup input_popup;
    input_popup
    .title( title )
    .width( max_note_length )
    .text( new_note )
    .description( color_notes )
    .title_color( c_white )
    .desc_color( c_light_gray )
    .string_color( c_yellow )
    .identifier( "map_note" );

    do {
        new_note = input_popup.query_string( false );
        if( input_popup.canceled() ) {
            new_note = old_note;
            esc_pressed = true;
            break;
        } else if( input_popup.confirmed() ) {
            break;
        }
        ui.invalidate_ui();
    } while( true );

    if( !esc_pressed && new_note.empty() && !old_note.empty() ) {
        if( query_yn( _( "Really delete note?" ) ) ) {
            overmap_buffer.delete_note( curs );
            return true;
        }
    } else if( !esc_pressed && old_note != new_note ) {
        overmap_buffer.add_note( curs, new_note );
        return true;
    }
    return false;
}

static bool create_point_of_interest( const tripoint_abs_omt &curs )
{
    std::string context = _( "Add a Point of Interest entry to the Mission UI" );
    std::string title = _( "Description:" );
    std::string new_note;

    catacurses::window w_preview;
    catacurses::window w_preview_title;
    catacurses::window w_preview_map;
    std::tuple<catacurses::window *, catacurses::window *, catacurses::window *> preview_windows;

    ui_adaptor ui;
    ui.on_screen_resize( [&]( ui_adaptor & ui ) {
        w_preview = catacurses::newwin( npm_height + 2,
                                        max_note_display_length - npm_width - 1,
                                        point( npm_width + 2, 2 ) );
        w_preview_title = catacurses::newwin( 2, max_note_display_length + 1,
                                              point::zero );
        w_preview_map = catacurses::newwin( npm_height + 2, npm_width + 2,
                                            point( 0, 2 ) );
        preview_windows = std::make_tuple( &w_preview, &w_preview_title, &w_preview_map );

        ui.position( point::zero, point( max_note_display_length + 1, npm_height + 4 ) );
    } );
    ui.mark_resize();

    bool esc_pressed = false;
    string_input_popup input_popup;
    input_popup
    .title( title )
    .width( max_note_length )
    .text( new_note )
    .description( context )
    .title_color( c_white )
    .desc_color( c_light_gray )
    .string_color( c_yellow )
    .identifier( "map_note" );

    do {
        new_note = input_popup.query_string( false );
        if( input_popup.canceled() ) {
            new_note = "";
            esc_pressed = true;
            break;
        } else if( input_popup.confirmed() ) {
            break;
        }
        ui.invalidate_ui();
    } while( true );

    if( !esc_pressed && !new_note.empty() ) {
        get_avatar().add_point_of_interest( {curs, new_note} );
        return true;
    }
    return false;
}

// if false, search yielded no results
static bool search( const ui_adaptor &om_ui, tripoint_abs_omt &curs,
                    const tripoint_abs_omt &orig )
{
    input_context ctxt( "STRING_INPUT" );
    std::vector<std::string> act_descs;
    const auto add_action_desc = [&]( const std::string & act, const std::string & txt ) {
        act_descs.emplace_back( ctxt.get_desc( act, txt, input_context::allow_all_keys ) );
    };
    add_action_desc( "HISTORY_UP", pgettext( "string input", "History" ) );
    add_action_desc( "TEXT.CLEAR", pgettext( "string input", "Clear text" ) );
    add_action_desc( "TEXT.QUIT", pgettext( "string input", "Abort" ) );
    add_action_desc( "TEXT.CONFIRM", pgettext( "string input", "Save" ) );
    std::string term = string_input_popup()
                       .title( _( "Search term:" ) )
                       .description( string_format( "%s\n%s",
                                     _( "Multiple entries separated with comma (,). Excludes starting with hyphen (-)." ),
                                     colorize( enumerate_as_string( act_descs, enumeration_conjunction::none ), c_green ) ) )
                       .desc_color( c_white )
                       .identifier( "overmap_search" )
                       .query_string();
    if( term.empty() ) {
        return false;
    }

    std::vector<point_abs_omt> locations;
    std::vector<point_abs_om> overmap_checked;

    const int radius = OMAPX * 5; // arbitrary
    for( const tripoint_abs_omt &p : points_in_radius( curs, radius ) ) {
        overmap_with_local_coords om_loc = overmap_buffer.get_existing_om_global( p );

        if( om_loc ) {
            tripoint_om_omt om_relative = om_loc.local;
            point_abs_om om_cache = project_to<coords::om>( p.xy() );

            if( std::find( overmap_checked.begin(), overmap_checked.end(),
                           om_cache ) == overmap_checked.end() ) {
                overmap_checked.push_back( om_cache );
                std::vector<point_abs_omt> notes = om_loc.om->find_notes( curs.z(), term );
                locations.insert( locations.end(), notes.begin(), notes.end() );
            }

            om_vision_level vision = om_loc.om->seen( om_relative );
            if( vision != om_vision_level::unseen &&
                match_include_exclude( om_loc.om->ter( om_relative )->get_name( vision ), term ) ) {
                locations.push_back( project_combine( om_loc.om->pos(), om_relative.xy() ) );
            }
        }
    }

    if( locations.empty() ) {
        sfx::play_variant_sound( "menu_error", "default", 100 );
        popup( _( "No results found within %d tiles." ), radius );
        return false;
    }

    std::sort( locations.begin(), locations.end(),
    [&]( const point_abs_omt & lhs, const point_abs_omt & rhs ) {
        return trig_dist( curs, tripoint_abs_omt( lhs, curs.z() ) ) <
               trig_dist( curs, tripoint_abs_omt( rhs, curs.z() ) );
    } );

    int i = 0;
    //Navigate through results
    const tripoint_abs_omt prev_curs = curs;

    catacurses::window w_search;

    ui_adaptor ui;
    int search_width = OVERMAP_LEGEND_WIDTH - 1;
    ui.on_screen_resize( [&]( ui_adaptor & ui ) {
        w_search = catacurses::newwin( 13, search_width, point( TERMX - search_width, 3 ) );

        ui.position_from_window( w_search );
    } );
    ui.mark_resize();

    ctxt.register_action( "NEXT_TAB", to_translation( "Next result" ) );
    ctxt.register_action( "PREV_TAB", to_translation( "Previous result" ) );
    ctxt.register_action( "CONFIRM" );
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "HELP_KEYBINDINGS" );
    ctxt.register_action( "ANY_INPUT" );

    ui.on_redraw( [&]( const ui_adaptor & ) {
        //Draw search box

        int a = utf8_width( _( "Search:" ) );
        int b = utf8_width( _( "Result:" ) );
        int c = utf8_width( _( "Results:" ) );
        int d = utf8_width( _( "Direction:" ) );
        int align_width = 0;
        std::array<int, 4> align_w_value = { a, b, c, d};
        for( int n : align_w_value ) {
            if( n > align_width ) {
                align_width = n + 2;
            }
        }

        // NOLINTNEXTLINE(cata-use-named-point-constants)
        mvwprintz( w_search, point( 1, 1 ), c_light_blue, _( "Search:" ) );
        mvwprintz( w_search, point( align_width, 1 ), c_light_red, "%s", term );

        mvwprintz( w_search, point( 1, 2 ), c_light_blue,
                   locations.size() == 1 ? _( "Result:" ) : _( "Results:" ) );
        mvwprintz( w_search, point( align_width, 2 ), c_light_red, "%d/%d     ", i + 1,
                   locations.size() );

        mvwprintz( w_search, point( 1, 3 ), c_light_blue, _( "Direction:" ) );
        mvwprintz( w_search, point( align_width, 3 ), c_light_red, "%d %s",
                   static_cast<int>( trig_dist( orig, tripoint_abs_omt( locations[i], orig.z() ) ) ),
                   direction_name_short( direction_from( orig, tripoint_abs_omt( locations[i], orig.z() ) ) ) );

        if( locations.size() > 1 ) {
            fold_and_print( w_search, point( 1, 6 ), search_width, c_white,
                            _( "Press [<color_yellow>%s</color>] or [<color_yellow>%s</color>] "
                               "to cycle through search results." ),
                            ctxt.get_desc( "NEXT_TAB" ), ctxt.get_desc( "PREV_TAB" ) );
        }
        fold_and_print( w_search, point( 1, 10 ), search_width, c_white,
                        _( "Press [<color_yellow>%s</color>] to confirm." ), ctxt.get_desc( "CONFIRM" ) );
        fold_and_print( w_search, point( 1, 11 ), search_width, c_white,
                        _( "Press [<color_yellow>%s</color>] to quit." ), ctxt.get_desc( "QUIT" ) );
        draw_border( w_search );
        wnoutrefresh( w_search );
    } );

    std::string action;
    do {
        curs.x() = locations[i].x();
        curs.y() = locations[i].y();
        om_ui.invalidate_ui();
        ui_manager::redraw();
        action = ctxt.handle_input( get_option<int>( "BLINK_SPEED" ) );
        if( uistate.overmap_blinking ) {
            uistate.overmap_show_overlays = !uistate.overmap_show_overlays;
        }
        if( action == "NEXT_TAB" ) {
            i = ( i + 1 ) % locations.size();
        } else if( action == "PREV_TAB" ) {
            i = ( i + locations.size() - 1 ) % locations.size();
        } else if( action == "QUIT" ) {
            curs = prev_curs;
            om_ui.invalidate_ui();
        }
    } while( action != "CONFIRM" && action != "QUIT" );
    return true;
}

static void place_ter_or_special( const ui_adaptor &om_ui, tripoint_abs_omt &curs,
                                  const std::string &om_action )
{
    uilist pmenu;
    pmenu.semantic_await_child_successor = true;
    // This simplifies overmap_special selection using uilist
    std::vector<const overmap_special *> oslist;
    const bool terrain = om_action == "PLACE_TERRAIN";

    if( terrain ) {
        pmenu.title = _( "Select terrain to place:" );
        for( const oter_t &oter : overmap_terrains::get_all() ) {
            const std::string entry_text =
                string_format(
                    _( "sym: [ %s %s ], color: [ %s %s], name: [ %s ], id: [ %s ]" ),
                    colorize( oter.get_symbol( om_vision_level::full ),
                              oter.get_color( om_vision_level::full ) ),
                    colorize( oter.get_symbol( om_vision_level::full, true ),
                              oter.get_color( om_vision_level::full, true ) ),
                    colorize( string_from_color( oter.get_color( om_vision_level::full ) ),
                              oter.get_color( om_vision_level::full ) ),
                    colorize( string_from_color( oter.get_color( om_vision_level::full, true ) ),
                              oter.get_color( om_vision_level::full, true ) ),
                    colorize( oter.get_name( om_vision_level::full ),
                              oter.get_color( om_vision_level::full ) ),
                    colorize( oter.id.str(), c_white ) );
            pmenu.addentry( oter.id.id().to_i(), true, 0, entry_text );
            pmenu.entries.back().semantic_stable_id = "terrain:" + oter.id.str();
        }
    } else {
        pmenu.title = _( "Select special to place:" );
        for( const overmap_special &elem : overmap_specials::get_all() ) {
            oslist.push_back( &elem );
            const std::string entry_text = elem.id.str();
            pmenu.addentry( oslist.size() - 1, true, 0, entry_text );
            pmenu.entries.back().semantic_stable_id = "special:" + elem.id.str();
        }
    }
    pmenu.query();

    if( pmenu.ret >= 0 ) {
        catacurses::window w_editor;

        ui_adaptor ui;
        ui.on_screen_resize( [&]( ui_adaptor & ui ) {
            w_editor = catacurses::newwin( 15, OVERMAP_LEGEND_WIDTH - 1,
                                           point( TERMX - OVERMAP_LEGEND_WIDTH + 1, 10 ) );

            ui.position_from_window( w_editor );
        } );
        ui.mark_resize();

        input_context ctxt( "OVERMAP_EDITOR" );
        ctxt.register_directions();
        ctxt.register_action( "SELECT" );
        ctxt.register_action( "LEVEL_UP" );
        ctxt.register_action( "LEVEL_DOWN" );
        ctxt.register_action( "zoom_in" );
        ctxt.register_action( "zoom_out" );
        ctxt.register_action( "CONFIRM" );
        ctxt.register_action( "CONFIRM_MULTIPLE" );
        ctxt.register_action( "ROTATE" );
        ctxt.register_action( "QUIT" );
        ctxt.register_action( "HELP_KEYBINDINGS" );
        ctxt.register_action( "ANY_INPUT" );

        if( terrain ) {
            uistate.place_terrain = &oter_id( pmenu.ret ).obj();
        } else {
            uistate.place_special = oslist[pmenu.ret];
        }
        // TODO: Unify these things.
        const bool can_rotate = terrain ? uistate.place_terrain->is_rotatable() :
                                uistate.place_special->is_rotatable();

        uistate.omedit_rotation = om_direction::type::none;
        // If user chose an already rotated submap, figure out its direction
        if( terrain && can_rotate ) {
            for( om_direction::type r : om_direction::all ) {
                if( uistate.place_terrain->id.id() == uistate.place_terrain->get_rotated( r ) ) {
                    uistate.omedit_rotation = r;
                    break;
                }
            }
        }

        ui.on_redraw( [&]( const ui_adaptor & ) {
            draw_border( w_editor );
            if( terrain ) {
                // NOLINTNEXTLINE(cata-use-named-point-constants)
                mvwprintz( w_editor, point( 1, 1 ), c_white, _( "Place overmap terrain:" ) );
                mvwprintz( w_editor, point( 1, 2 ), c_light_blue, "                         " );
                mvwprintz( w_editor, point( 1, 2 ), c_light_blue, uistate.place_terrain->id.c_str() );
            } else {
                mvwprintz( w_editor, point::south_east, c_white, _( "Place overmap special:" ) );
                mvwprintz( w_editor, point( 1, 2 ), c_light_blue, "                         " );
                mvwprintz( w_editor, point( 1, 2 ), c_light_blue, uistate.place_special->id.c_str() );
            }
            const std::string &rotation = om_direction::name( uistate.omedit_rotation );

            mvwprintz( w_editor, point( 1, 3 ), c_light_gray, "                         " );
            mvwprintz( w_editor, point( 1, 3 ), c_light_gray, _( "Rotation: %s %s" ), rotation,
                       can_rotate ? "" : _( "(fixed)" ) );
            fold_and_print( w_editor, point( 1, 5 ), getmaxx( w_editor ) - 2, c_red,
                            _( "Highlighted regions already have map content generated.  Their overmap id will change, but not their contents." ) );
            if( ( terrain && uistate.place_terrain->is_rotatable() ) ||
                ( !terrain && uistate.place_special->is_rotatable() ) ) {
                mvwprintz( w_editor, point( 1, 10 ), c_white, _( "[%s] Rotate" ),
                           ctxt.get_desc( "ROTATE" ) );
            }
            mvwprintz( w_editor, point( 1, 11 ), c_white, _( "[%s] Place" ),
                       ctxt.get_desc( "CONFIRM_MULTIPLE" ) );
            mvwprintz( w_editor, point( 1, 12 ), c_white, _( "[%s] Place and close" ),
                       ctxt.get_desc( "CONFIRM" ) );
            mvwprintz( w_editor, point( 1, 13 ), c_white, _( "[ESCAPE/Q] Cancel" ) );
            wnoutrefresh( w_editor );
        } );

        std::string action;
        std::optional<std::string> semantic_native_action;
        uint64_t completed_semantic_actions = 0;
        std::string last_placement_result = "not_attempted";
        const auto placement_id = [terrain]() {
            return terrain ? uistate.place_terrain->id.str() : uistate.place_special->id.str();
        };
        const auto placement_target = [&]() {
            return ( terrain ? "terrain:" : "special:" ) + placement_id() +
                   "@" + curs.to_string() + ":" + om_direction::name( uistate.omedit_rotation );
        };
        const auto semantic_payload = [&]() {
            return std::map<std::string, std::string> {
                { "editor_mode", "placement" },
                { "placement_kind", terrain ? "terrain" : "special" },
                { "placement_id", placement_id() },
                { "cursor_position", curs.to_string() },
                { "level", std::to_string( curs.z() ) },
                { "rotation", om_direction::name( uistate.omedit_rotation ) },
                { "selected_stable_id", placement_target() },
                { "completed_actions", std::to_string( completed_semantic_actions ) },
                { "last_placement_result", last_placement_result }
            };
        };
        const auto semantic_actions = [&]() {
            std::vector<semantic_action_descriptor> actions = {
                { "overmap.move_cursor", "north", "Move cursor north", true },
                { "overmap.move_cursor", "south", "Move cursor south", true },
                { "overmap.move_cursor", "west", "Move cursor west", true },
                { "overmap.move_cursor", "east", "Move cursor east", true },
                { "overmap.change_level", "up", "Move cursor up a level", curs.z() < OVERMAP_HEIGHT },
                { "overmap.change_level", "down", "Move cursor down a level", curs.z() > -OVERMAP_DEPTH },
                { "overmap.place", placement_target(), "Place and continue", true },
                { "overmap.place_and_close", placement_target(), "Place and close", true },
                { "overmap.close", "", "Cancel placement", true }
            };
            if( can_rotate ) {
                actions.push_back( { "overmap.rotate", placement_target(), "Rotate placement", true } );
            }
            return actions;
        };
        semantic_surface_manager *const semantic_manager = active_semantic_surface_manager();
        std::optional<semantic_surface_scope> semantic_scope;
        if( semantic_manager != nullptr ) {
            semantic_scope.emplace( *semantic_manager, "overmap", "Overmap placement", semantic_payload(),
            semantic_actions(), [&]( const semantic_action_request & request ) {
                if( !request.parameters.empty() ) {
                    return semantic_action_dispatch_result{ false, "invalid_parameters", "" };
                }
                const std::string target = request.stable_id.value_or( "" );
                if( request.action_id == "overmap.move_cursor" ) {
                    static const std::map<std::string, std::string> directions = {
                        { "north", "UP" }, { "south", "DOWN" }, { "west", "LEFT" }, { "east", "RIGHT" }
                    };
                    const auto direction = directions.find( target );
                    if( direction == directions.end() ) {
                        return semantic_action_dispatch_result{ false, "invalid_target", "" };
                    }
                    semantic_native_action = direction->second;
                } else if( request.action_id == "overmap.change_level" && target == "up" &&
                           curs.z() < OVERMAP_HEIGHT ) {
                    semantic_native_action = "LEVEL_UP";
                } else if( request.action_id == "overmap.change_level" && target == "down" &&
                           curs.z() > -OVERMAP_DEPTH ) {
                    semantic_native_action = "LEVEL_DOWN";
                } else if( request.action_id == "overmap.close" && target.empty() ) {
                    semantic_native_action = "QUIT";
                } else if( target == placement_target() ) {
                    if( request.action_id == "overmap.place" ) {
                        semantic_native_action = "CONFIRM_MULTIPLE";
                    } else if( request.action_id == "overmap.place_and_close" ) {
                        semantic_native_action = "CONFIRM";
                    } else if( request.action_id == "overmap.rotate" && can_rotate ) {
                        semantic_native_action = "ROTATE";
                    } else {
                        return semantic_action_dispatch_result{ false, "unadvertised_action", "" };
                    }
                } else {
                    return semantic_action_dispatch_result{ false, "invalid_target", "" };
                }
                // Closing returns through the editor's native completion
                // below. Do not receipt a transient, pre-completion parent.
                const bool closing = *semantic_native_action == "QUIT" ||
                                     *semantic_native_action == "CONFIRM";
                return semantic_action_dispatch_result{ true, "", "", closing };
            } );
        }
        do {
            if( semantic_scope ) {
                semantic_scope->publish( semantic_payload(), semantic_actions() );
                semantic_scope->consume_request();
            }
            om_ui.invalidate_ui();
            ui_manager::redraw();

            const bool completing_semantic_action = semantic_native_action.has_value();
            if( semantic_native_action ) {
                action = std::move( *semantic_native_action );
                semantic_native_action.reset();
            } else {
                action = ctxt.handle_input( get_option<int>( "BLINK_SPEED" ) );
            }

            if( const std::optional<tripoint_rel_omt> vec = ctxt.get_direction_rel_omt( action ) ) {
                curs += *vec;
            } else if( action == "LEVEL_DOWN" && curs.z() > -OVERMAP_DEPTH ) {
                curs.z()--;
            } else if( action == "LEVEL_UP" && curs.z() < OVERMAP_HEIGHT ) {
                curs.z()++;
            } else if( action == "SELECT" ) {
                if( std::optional<tripoint_rel_omt> mouse_pos = ctxt.get_coordinates_rel_omt( g->w_overmap,
                        point::zero, true ); mouse_pos ) {
                    curs = curs + mouse_pos->xy();
                }
            } else if( action == "zoom_out" ) {
                g->zoom_out_overmap();
                om_ui.mark_resize();
            } else if( action == "zoom_in" ) {
                g->zoom_in_overmap();
                om_ui.mark_resize();
            } else if( action == "CONFIRM" || action == "CONFIRM_MULTIPLE" ) { // Actually modify the overmap
                if( terrain ) {
                    overmap_buffer.ter_set( curs, uistate.place_terrain->id.id() );
                    overmap_buffer.set_seen( curs, om_vision_level::full );
                    last_placement_result = "applied";
                } else {
                    last_placement_result = "refused";
                    if( std::optional<std::vector<tripoint_abs_omt>> used_points =
                            overmap_buffer.place_special( *uistate.place_special, curs,
                                                          uistate.omedit_rotation, false, true ) ) {
                        last_placement_result = used_points->empty() ? "no_tiles_placed" : "applied";
                        for( const tripoint_abs_omt &pos : *used_points ) {
                            overmap_buffer.set_seen( pos, om_vision_level::full );
                        }
                    }
                }
            } else if( action == "ROTATE" && can_rotate ) {
                uistate.omedit_rotation = om_direction::turn_right( uistate.omedit_rotation );
                if( terrain ) {
                    uistate.place_terrain = &uistate.place_terrain->get_rotated( uistate.omedit_rotation ).obj();
                }
            }
            if( completing_semantic_action ) {
                // A native placement can legitimately be a no-op. Complete
                // only after its handler runs, never on polling or a wake.
                ++completed_semantic_actions;
            }
            if( uistate.overmap_blinking ) {
                uistate.overmap_show_overlays = !uistate.overmap_show_overlays;
            }
        } while( action != "CONFIRM" && action != "QUIT" );

        uistate.place_terrain = nullptr;
        uistate.place_special = nullptr;
    }
}

static void set_special_args( tripoint_abs_omt &curs )
{
    std::optional<mapgen_arguments> *maybe_args = overmap_buffer.mapgen_args( curs );
    if( !maybe_args ) {
        popup( _( "No overmap special args at this location." ) );
        return;
    }
    if( *maybe_args ) {
        popup( _( "Overmap special args at this location have already been set." ) );
        return;
    }
    std::optional<overmap_special_id> s = overmap_buffer.overmap_special_at( curs );
    if( !s ) {
        popup( _( "No overmap special at this location from which to fetch parameters." ) );
        return;
    }
    const overmap_special &special = **s;
    const mapgen_parameters &params = special.get_params();
    mapgen_arguments args;
    for( const std::pair<const std::string, mapgen_parameter> &p : params.map ) {
        const std::string param_name = p.first;
        const mapgen_parameter &param = p.second;
        std::vector<std::string> possible_values = param.all_possible_values( params );
        uilist arg_menu;
        arg_menu.title = string_format( _( "Select value for mapgen argument %s: " ), param_name );
        for( size_t i = 0; i != possible_values.size(); ++i ) {
            const std::string &v = possible_values[i];
            arg_menu.addentry( i, true, 0, v );
        }
        arg_menu.query();

        if( arg_menu.ret < 0 ) {
            return;
        }
        args.map[param_name] =
            cata_variant::from_string( param.type(), std::move( possible_values[arg_menu.ret] ) );
    }
    *maybe_args = args;
}

static void modify_horde_func( tripoint_abs_omt &curs )
{
    overmap &map_at_cursor = overmap_buffer.get( project_to<coords::om>( curs ).xy() );
    std::vector<std::reference_wrapper<mongroup>> hordes =
                map_at_cursor.debug_unsafe_get_groups_at( curs );
    if( hordes.empty() ) {
        if( !query_yn( _( "No hordes there.  Would you like to make a new horde?" ) ) ) {
            return;
        } else {
            debug_menu::wishmonstergroup( curs );
            return;
        }
    }
    uilist horde_list;
    int entry_num = 0;
    for( auto &horde_wrapper : hordes ) {
        mongroup &mg = horde_wrapper.get();
        // We do some special handling here to provide the information in as simple a way as possible
        // emulates horde behavior
        int displayed_monster_num = mg.monsters.empty() ? mg.population : mg.monsters.size();
        std::string horde_description = string_format( _( "group(type: %s) with %d monsters" ),
                                        mg.type.c_str(), displayed_monster_num );
        horde_list.addentry( entry_num, true, -1, horde_description );
    }
    horde_list.query();
    int &selected_group = horde_list.ret;
    if( selected_group < 0 || static_cast<size_t>( selected_group ) > hordes.size() ) {
        return;
    }
    mongroup &chosen_group = hordes[selected_group];

    uilist smenu;
    smenu.addentry( 0, true, 'I', _( "Set horde's interest (in %%)" ) );
    smenu.addentry( 1, true, 'D', _( "Set horde's destination" ) );
    smenu.addentry( 2, true, 'P', _( "Modify horde's population" ) );
    smenu.addentry( 3, true, 'M', _( "Add a new monster to the horde" ) );
    smenu.addentry( 4, true, 'B', _( "Set horde behavior" ) );
    smenu.addentry( 5, true, 'T', _( "Set horde's boolean values" ) );
    smenu.addentry( 6, true, 'A', _( "Add another horde to this location" ) );
    smenu.query();
    int new_value = 0;
    tripoint_abs_omt horde_destination = tripoint_abs_omt::zero;
    switch( smenu.ret ) {
        case 0:
            new_value = chosen_group.interest;
            if( query_int( new_value, true, _( "Set interest to what value?" ) ) ) {
                chosen_group.set_interest( new_value );
            }
            break;
        case 1:
            horde_destination = ui::omap::choose_point( _( "Select a target destination for the horde." ),
                                true );
            if( horde_destination.is_invalid() || horde_destination == tripoint_abs_omt::zero ) {
                break;
            }
            chosen_group.target = project_to<coords::sm>( horde_destination ).xy();
            break;
        case 2:
            new_value = chosen_group.population;
            if( query_int( new_value, true, _( "Set population to what value?" ) ) ) {
                chosen_group.population = new_value;
            }
            break;
        case 3:
            debug_menu::wishmonstergroup_mon_selection( chosen_group );
            break;
        case 4:
            new_value = static_cast<int>( chosen_group.behaviour );
            // Screw it we hardcode a popup, if you really want to use this you're welcome to improve it
            query_int( new_value, true,
                       _( "Set behavior to which enum value?\nAccepted values:\n0 = none,\n1 = city,\n2=roam,\n3=nemesis" ) );
            chosen_group.behaviour = static_cast<mongroup::horde_behaviour>( new_value );
            break;
        case 5:
            // One day we'll be able to simply convert booleans to strings...
            chosen_group.horde = query_yn(
                                     _( "Set group's \"horde\" value to true?  (Select no to set to false)  \nCurrently %s" ),
                                     chosen_group.horde ? _( "true" ) : _( "false" ) );
            chosen_group.dying = query_yn(
                                     _( "Set group's \"dying\" value to true?  (Select no to set to false)  \nCurrently %s" ),
                                     chosen_group.dying ? _( "true" ) : _( "false" ) );
            break;
        case 6:
            debug_menu::wishmonstergroup( curs );
            break;
        default:
            break;
    }
}

static void edit_selected_ecology_dispatch_impl( overmap_ui::overmap_draw_data_t *data )
{
    if( !overmap_ui::ecology_observer_gate_enabled() ) {
        popup( _( "The ecology inspector requires DEBUG_CLAIRVOYANCE." ) );
        return;
    }
    const std::optional<ecology_debug::selected_projection> selected =
        overmap_ui::ecology_observer_selected_projection();
    if( !selected || !selected->detail ) {
        popup( _( "Select an ecology entity before opening the inspector." ) );
        return;
    }
    if( selected->marker.kind != ecology_debug::entity_kind::bandit_dispatch &&
        selected->marker.kind != ecology_debug::entity_kind::cannibal_dispatch ) {
        popup( string_format( _( "%s (%s) is read-only.  V0 mutations apply only to loaded "
                                 "members of structural local dispatches." ),
                              selected->marker.alias, ecology_debug::to_string( selected->marker.kind ) ) );
        return;
    }

    uilist member_menu;
    member_menu.title = string_format( _( "Inspect %s members" ), selected->marker.alias );
    for( size_t index = 0; index < selected->detail->members.size(); ++index ) {
        const ecology_debug::member_detail &member = selected->detail->members[index];
        const std::string name = member.name.empty() ? _( "unnamed" ) : member.name;
        const std::string hp = member.hp_percent ? std::to_string( *member.hp_percent ) + "%" : "?";
        member_menu.addentry( static_cast<int>( index ), true, MENU_AUTOASSIGN,
                              string_format( "%s [npc:%d] hp=%s status=%s loaded=%s",
                                             name, member.npc_id.get_value(), hp, member.status,
                                             member.loaded ? "yes" : "no" ) );
    }
    member_menu.query();
    if( member_menu.ret < 0 ||
        static_cast<size_t>( member_menu.ret ) >= selected->detail->members.size() ) {
        return;
    }
    const ecology_debug::member_detail &selected_member =
        selected->detail->members[member_menu.ret];

    uilist action_menu;
    action_menu.title = string_format( _( "Ecology member npc:%d" ),
                                       selected_member.npc_id.get_value() );
    action_menu.addentry( 0, true, 'I', _( "Inspect only" ) );
    action_menu.addentry( 1, selected_member.loaded, 'W', _( "Set HP percentage (wound)" ) );
    action_menu.addentry( 2, selected_member.loaded, 'H', _( "Heal fully" ) );
    action_menu.addentry( 3, selected_member.loaded, 'K',
                          _( "Kill through NPC death and outing cleanup" ) );
    action_menu.query();
    if( action_menu.ret < 0 ) {
        return;
    }
    if( action_menu.ret == 0 ) {
        popup( string_format( "%s [npc:%d]\nHP: %s\nStatus: %s\nLoaded: %s\n"
                              "Dispatch: %s\nGeneration: %d\nOwner: %s\nOMT: %s",
                              selected_member.name.empty() ? _( "unnamed" ) : selected_member.name,
                              selected_member.npc_id.get_value(),
                              selected_member.hp_percent ?
                              std::to_string( *selected_member.hp_percent ) + "%" : "?",
                              selected_member.status, selected_member.loaded ? "yes" : "no",
                              selected->token.canonical_id, selected->token.generation,
                              selected->token.owner, selected->marker.omt.to_string() ) );
        return;
    }

    const std::optional<size_t> authority_index =
        ecology_authority_index( selected->token.authority_token );
    bandit_live_world::world_state &world = overmap_buffer.global_state.bandit_live_world;
    if( !authority_index || *authority_index >= world.sites.size() ) {
        popup( _( "This dispatch selection no longer has an authoritative owner." ) );
        return;
    }
    bandit_live_world::site_record &site = world.sites[*authority_index];
    const std::optional<bandit_live_world::simulation_advance_cursor> cursor =
        bandit_live_world::current_external_simulation_cursor( site );
    npc *member = g->find_npc( selected_member.npc_id );
    const bool editable_outing = &site.active_outing == site.active_external_outing() &&
                                 site.active_outing.kind ==
                                 bandit_live_world::outing_kind::structural_sortie &&
                                 site.active_outing.schema_version >= 7 &&
                                 site.active_outing.owner == bandit_live_world::simulation_owner::local &&
                                 site.active_outing.local_handoff.is_active();
    if( !editable_outing || !cursor || member == nullptr || !member->is_active() ||
        member->is_dead() ) {
        popup( _( "This member is inspect-only: V0 requires a live loaded member of a structural "
                  "local handoff." ) );
        return;
    }

    ecology_debug::dispatch_member_edit_guard guard;
    guard.entity = selected->token;
    guard.member_id = selected_member.npc_id;
    guard.entity_omt = selected->marker.omt;
    guard.member_omt = member->pos_abs_omt();
    guard.hp_percent = member->hp_percentage();
    guard.cursor = *cursor;

    ecology_debug::dispatch_member_edit_action edit_action =
        ecology_debug::dispatch_member_edit_action::wound;
    int target_hp = guard.hp_percent;
    if( action_menu.ret == 1 ) {
        target_hp = std::min( 50, guard.hp_percent - 1 );
        if( target_hp < 1 || !query_int( target_hp, true,
                                         _( "Set every body part to which HP percentage (1-99)?" ) ) ||
            target_hp < 1 || target_hp > 99 || target_hp >= guard.hp_percent ) {
            popup( _( "Wound cancelled: target HP must be from 1 to 99 and below current HP." ) );
            return;
        }
    } else if( action_menu.ret == 2 ) {
        edit_action = ecology_debug::dispatch_member_edit_action::heal;
    } else if( action_menu.ret == 3 ) {
        edit_action = ecology_debug::dispatch_member_edit_action::kill;
    } else {
        return;
    }

    const std::string member_name = member->get_name();
    const std::string target_summary = edit_action ==
                                       ecology_debug::dispatch_member_edit_action::wound ?
                                       std::to_string( target_hp ) + "%" :
                                       ecology_debug::to_string( edit_action );
    const std::string confirmation = string_format(
                                         _( "Confirm DEBUG intervention?\n\nDispatch: %s\nGeneration: %d\nMember: %s "
                                            "[npc:%d]\nMember OMT: %s\nCurrent HP: %d%%\nAction: %s\n\n"
                                            "This uses the authoritative NPC and outing cleanup path and cannot be undone." ),
                                         guard.entity.canonical_id, guard.entity.generation, member_name,
                                         guard.member_id.get_value(), guard.member_omt.to_string(), guard.hp_percent,
                                         target_summary );
    if( !query_yn( confirmation ) ) {
        return;
    }

    const std::optional<ecology_debug::selected_projection> current_projection =
        overmap_ui::ecology_observer_resolve_projection( guard.entity );
    if( !current_projection ) {
        popup( _( "Intervention rejected: the dispatch moved, completed, died, or changed identity." ) );
        return;
    }
    bandit_live_world::site_record &current_site = world.sites[*authority_index];
    const std::optional<bandit_live_world::simulation_advance_cursor> current_cursor =
        bandit_live_world::current_external_simulation_cursor( current_site );
    npc *current_member = g->find_npc( guard.member_id );
    ecology_debug::authoritative_dispatch_member_read current;
    current.entity = current_projection->token;
    current.kind = current_projection->marker.kind;
    current.entity_omt = current_projection->marker.omt;
    current.structural_sortie = &current_site.active_outing ==
                                current_site.active_external_outing() &&
                                current_site.active_outing.kind ==
                                bandit_live_world::outing_kind::structural_sortie &&
                                current_site.active_outing.schema_version >= 7;
    current.local_handoff_active = current_site.active_outing.owner ==
                                   bandit_live_world::simulation_owner::local &&
                                   current_site.active_outing.local_handoff.is_active();
    if( current_cursor ) {
        current.cursor = *current_cursor;
    }
    current.member_id = guard.member_id;
    if( current_member != nullptr ) {
        current.member_omt = current_member->pos_abs_omt();
        current.hp_percent = current_member->hp_percentage();
        current.loaded = current_member->is_active();
        current.alive = !current_member->is_dead();
    }
    const std::string stale_reason = ecology_debug::validate_dispatch_member_edit( guard, current );
    if( !stale_reason.empty() ) {
        popup( string_format( _( "Intervention rejected; reselect the entity (%s)." ), stale_reason ) );
        return;
    }

    if( edit_action == ecology_debug::dispatch_member_edit_action::wound ) {
        for( const bodypart_id &part : current_member->get_all_body_parts() ) {
            const int maximum = current_member->get_part_hp_max( part );
            if( maximum > 0 ) {
                current_member->set_part_hp_cur( part, std::max( 1, maximum * target_hp / 100 ) );
            }
        }
    } else if( edit_action == ecology_debug::dispatch_member_edit_action::heal ) {
        current_member->healall( 9999 );
    } else {
        map &here = get_map();
        current_member->die( &here, nullptr );
        g->cleanup_dead();
    }

    int after_hp = 0;
    std::string after_status = "dead";
    bool authoritative_result = true;
    if( edit_action == ecology_debug::dispatch_member_edit_action::kill ) {
        const bandit_live_world::site_record &after_site = world.sites[*authority_index];
        if( std::find( after_site.active_outing.casualty_ids.begin(),
                       after_site.active_outing.casualty_ids.end(), guard.member_id ) ==
            after_site.active_outing.casualty_ids.end() ) {
            authoritative_result = false;
            npc *after_member = g->find_npc( guard.member_id );
            if( after_member != nullptr ) {
                after_hp = after_member->hp_percentage();
                after_status = after_member->is_dead() ? "dead_without_writeback" :
                               "death_prevented";
            } else {
                after_status = "missing_without_writeback";
            }
        }
    } else {
        npc *after_member = g->find_npc( guard.member_id );
        if( after_member == nullptr || after_member->is_dead() ) {
            authoritative_result = false;
            after_status = "unavailable_after_edit";
        } else {
            after_hp = after_member->hp_percentage();
            after_status = "alive";
        }
    }

    ecology_debug::intervention_receipt receipt;
    receipt.entity = guard.entity;
    receipt.incident.turn = to_turns<int>( calendar::turn - calendar::turn_zero );
    receipt.incident.timestamp = to_string( calendar::turn );
    receipt.incident.entity_id = guard.entity.canonical_id;
    receipt.incident.action = ecology_debug::to_string( edit_action ) +
                              " member=" + std::to_string( guard.member_id.get_value() );
    if( edit_action == ecology_debug::dispatch_member_edit_action::wound ) {
        receipt.incident.action += " target_hp=" + std::to_string( target_hp );
    }
    receipt.incident.action += authoritative_result ? " outcome=applied" : " outcome=failed";
    receipt.incident.before_summary = "member=" + std::to_string( guard.member_id.get_value() ) +
                                      " hp=" + std::to_string( guard.hp_percent ) +
                                      " omt=" + guard.member_omt.to_string();
    receipt.incident.after_summary = "member=" + std::to_string( guard.member_id.get_value() ) +
                                     " hp=" + std::to_string( after_hp ) +
                                     " status=" + after_status;
    receipt.incident.debug_intervention = true;
    const uint64_t intervention_sequence =
        ecology_debug::process_intervention_ledger().append( std::move( receipt ) );
    if( intervention_sequence == 0 ) {
        popup( _( "Intervention applied, but its debug receipt was rejected.  Stop and preserve this save." ) );
        return;
    }
    const std::string trace_message = string_format(
                                          "ecology intervention seq=%d id=%s action=%s before_hp=%d after_hp=%d "
                                          "debug_intervention=true", static_cast<int>( intervention_sequence ),
                                          guard.entity.canonical_id, ecology_debug::to_string( edit_action ),
                                          guard.hp_percent, after_hp );
    if( debug_menu::debug_capture::is_initialized() ) {
        debug_menu::debug_capture::instance().push_debug_log( debugmode::DF_MONITOR,
                trace_message );
    }
    DebugLog( D_INFO, DC_ALL ) << trace_message;

    if( data != nullptr ) {
        data->ecology_last_query_turn = -1;
        refresh_ecology_view( *data );
    }
    popup( string_format( _( "DEBUG intervention %s (sequence %d).\n%s\n%s" ),
                          authoritative_result ? _( "recorded" ) : _( "failed but was recorded" ),
                          static_cast<int>( intervention_sequence ),
                          "before: hp=" + std::to_string( guard.hp_percent ),
                          "after: hp=" + std::to_string( after_hp ) + " status=" + after_status ) );
}

void edit_selected_ecology_dispatch()
{
    edit_selected_ecology_dispatch_impl( nullptr );
}

static std::vector<tripoint_abs_omt> get_overmap_path_to( const tripoint_abs_omt &dest,
        bool driving, bool direct_travel = false,
        const std::optional<tripoint_abs_omt> &native_preview_start = std::nullopt )
{
    if( overmap_buffer.seen( dest ) == om_vision_level::unseen ) {
        openclaw_harness_trace_overmap_route( "constructed", dest, 0, false, nullptr,
                                              native_preview_start );
        return {};
    }
    const Character &player_character = get_player_character();
    map &here = get_map();
    const tripoint_abs_omt player_omt_pos = player_character.pos_abs_omt();
    overmap_path_params params;
    vehicle *player_veh = nullptr;
    if( driving ) {
        if( native_preview_start ) {
            // A synthetic source must not inherit vehicle state from the avatar.
            // The zero-credit request is deliberately limited to player travel
            // parameters and never creates an avatar route.
            openclaw_harness_trace_overmap_route( "constructed", dest, 0, false, nullptr,
                                                  native_preview_start );
            return {};
        }
        const optional_vpart_position vp = here.veh_at( player_character.pos_bub() );
        if( !vp.has_value() ) {
            debugmsg( "Failed to find driven vehicle" );
            openclaw_harness_trace_overmap_route( "constructed", dest, 0 );
            return {};
        }
        player_veh = &vp->vehicle();
        // for now we can only handle flyers if already in the air
        const bool can_fly = player_veh->is_rotorcraft( here ) && player_veh->is_flying_in_air();
        const bool can_float = player_veh->can_float( here );
        const bool can_drive = player_veh->valid_wheel_config( here );
        // TODO: check engines/fuel
        if( can_fly ) {
            params = overmap_path_params::for_aircraft();
        } else if( can_float && !can_drive ) {
            params = overmap_path_params::for_watercraft();
        } else if( can_drive ) {
            const float offroad_coeff = player_veh->k_traction( here, player_veh->wheel_area() *
                                        player_veh->average_offroad_rating() );
            const bool tiny = player_veh->get_points().size() <= 3;
            params = overmap_path_params::for_land_vehicle( offroad_coeff, tiny, can_float );
        } else {
            openclaw_harness_trace_overmap_route( "constructed", dest, 0 );
            return {};
        }
    } else {
        params = overmap_path_params::for_player();
        const oter_id dest_ter = overmap_buffer.ter_existing( dest );
        // already in water or going to a water tile
        if( here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, player_character.pos_bub() ) ||
            is_water_body( dest_ter ) ) {
            params.set_cost( oter_travel_cost_type::water, 100 );
        }
        if( player_character.has_flag( json_flag_LEVITATION ) ) {
            params.set_cost( oter_travel_cost_type::air, 8 );
        }
    }

    if( direct_travel ) {
        params = overmap_path_params::flatten_pathfinding_costs( params );
    }
    // literal "edge" case: the vehicle may be in a different OMT than the player
    const tripoint_abs_omt start_omt_pos = native_preview_start ? *native_preview_start :
                                           ( driving ? player_veh->pos_abs_omt() : player_omt_pos );
    if( dest == player_omt_pos || dest == start_omt_pos ) {
        openclaw_harness_trace_overmap_route( "constructed", dest, 0, false, nullptr,
                                              native_preview_start );
        return {};
    } else {
        std::vector<tripoint_abs_omt> path = overmap_buffer.get_travel_path( start_omt_pos,
                                             dest, params ).points;
        openclaw_harness_trace_overmap_route( "constructed", dest, path.size(), false, &path,
                                              native_preview_start );
        return path;
    }
}

static bool try_travel_to_destination( avatar &player_character, const tripoint_abs_omt curs,
                                       const tripoint_abs_omt dest, const bool driving )
{
    std::vector<tripoint_abs_omt> path = player_character.omt_path;
    // No existing path or path does not contain our destination, get a new one!
    if( path.empty() || std::find( path.begin(), path.end(), dest ) == path.end() ) {
        path = get_overmap_path_to( dest, driving );
    }

    // Still empty, we just don't know how to get there.
    if( path.empty() ) {
        openclaw_harness_trace_overmap_route( "confirmed", dest, 0, false );
        std::string popupmsg;
        if( dest.z() == player_character.posz() ) {
            popupmsg = _( "Unable to find a path from the current location:" );
        } else {
            popupmsg = _( "Auto travel requires source and destination on same Z level:" );
        }
        string_input_popup pop;
        const std::string ok = _( "OK" );
        pop
        .title( popupmsg )
        .width( ok.length() )
        .text( ok )
        .only_digits( false )
        .query();
        return false;
    }

    bool dest_is_curs = curs == dest;
    bool path_changed = false;
    if( path.front() == player_character.omt_path.front() && path != player_character.omt_path ) {
        // the player is trying to go to their existing destination but the path has changed
        path_changed = true;
        player_character.omt_path.swap( path );
        ui_manager::redraw();
    }
    std::string confirm_msg;
    if( !driving && player_character.weight_carried() > player_character.weight_capacity() ) {
        confirm_msg = _( "You are overburdened, are you sure you want to travel (it may be painful)?" );
    } else if( !driving && player_character.in_vehicle ) {
        confirm_msg = _( "You are in a vehicle but not driving.  Are you sure you want to walk?" );
    } else if( driving ) {
        if( dest_is_curs ) {
            confirm_msg = _( "Drive to this point?" );
        } else {
            confirm_msg = _( "Drive to your destination?" );
        }
    } else {
        if( dest_is_curs ) {
            confirm_msg = _( "Travel to this point?" );
        } else {
            confirm_msg = _( "Travel to your destination?" );
        }
    }
    if( query_yn( confirm_msg ) ) {
        if( !path_changed ) {
            player_character.omt_path.swap( path );
        }
        if( driving ) {
            player_character.assign_activity( autodrive_activity_actor() );
        } else {
            player_character.reset_move_mode();
            player_character.assign_activity( ACT_TRAVELLING );
            openclaw_harness_semantic_native_travel_started( player_character, dest );
        }
        openclaw_harness_trace_overmap_route( "confirmed", dest, path.size(), true );
        return true;
    }
    if( path_changed ) {
        player_character.omt_path.swap( path );
    }
    openclaw_harness_trace_overmap_route( "confirmed", dest, path.size(), false );
    return false;
}

bool map_redraw_needed( const std::string &action, const map_view_state &drawn,
                        const map_view_state &now, const bool animated_tiles )
{
    return action != "TIMEOUT" || animated_tiles || drawn.cursor != now.cursor ||
           drawn.show_overlays != now.show_overlays;
}

// animated overmap tiles cycle frames by wall clock, so every pass draws
static bool overmap_tiles_animated()
{
#if defined(TILES)
    return use_tiles && use_tiles_overmap && overmap_tilecontext &&
           overmap_tilecontext->has_animated_tiles();
#else
    return false;
#endif
}

static tripoint_abs_omt display( bool browse_only = false )
{
    // HACK: Remove saved land use code uistate for people who might have accidentally turned it on previously, before it was debug-only
    // Remove after 0.J.
    if( uistate.overmap_show_land_use_codes && !debug_mode ) {
        uistate.overmap_show_land_use_codes = !uistate.overmap_show_land_use_codes;
    }

    map &here = get_map();

    overmap_draw_data_t &data = g->overmap_data;
    tripoint_abs_omt &orig = data.origin_pos;
    std::vector<tripoint_abs_omt> &display_path = data.display_path;
    tripoint_abs_omt &select = data.select;
    input_context ictxt( "OVERMAP" );

    background_pane bg_pane;

    data.ui = std::make_shared<ui_adaptor>();
    std::shared_ptr<ui_adaptor> ui = data.ui;

    overmap_sidebar om_sidebar( data, ictxt );

    ui->on_screen_resize( []( ui_adaptor & ui ) {
        /**
         * Handle possibly different overmap font size
         */
        OVERMAP_LEGEND_WIDTH = clamp( TERMX / 5, 28, 55 );
        OVERMAP_WINDOW_HEIGHT = TERMY;
        OVERMAP_WINDOW_WIDTH = TERMX - OVERMAP_LEGEND_WIDTH;
        OVERMAP_WINDOW_TERM_WIDTH = OVERMAP_WINDOW_WIDTH;
        OVERMAP_WINDOW_TERM_HEIGHT = OVERMAP_WINDOW_HEIGHT;

        to_overmap_font_dimension( OVERMAP_WINDOW_WIDTH, OVERMAP_WINDOW_HEIGHT );

        g->w_overmap = catacurses::newwin( OVERMAP_WINDOW_HEIGHT, OVERMAP_WINDOW_WIDTH, point::zero );

        ui.position_from_window( catacurses::stdscr );
    } );
    ui->mark_resize();

    tripoint_abs_omt ret = tripoint_abs_omt::invalid;
    data.cursor_pos = data.origin_pos;
    tripoint_abs_omt &curs = data.cursor_pos;

    if( select != tripoint_abs_omt( -1, -1, -1 ) ) {
        curs = select;
    }
    if( data.ecology_observer_controls ) {
        overmap_ui::restore_ecology_observer_controls( data );
    }
    openclaw_harness_trace_overmap_cursor( "entered", curs );
    data.ecology_enabled = data.ecology_observer_controls &&
                           get_avatar().has_trait( trait_DEBUG_CLAIRVOYANCE );
    // Configure input context for navigating the map.
    ictxt.register_action( "ANY_INPUT" );
    ictxt.register_directions();
    ictxt.register_action( "LEVEL_UP" );
    ictxt.register_action( "LEVEL_DOWN" );
    ictxt.register_action( "zoom_in" );
    ictxt.register_action( "zoom_out" );
    ictxt.register_action( "HELP_KEYBINDINGS" );
    ictxt.register_action( "MOUSE_MOVE" );
    ictxt.register_action( "SELECT" );
    ictxt.register_action( "CENTER" );
    if( !browse_only ) {
        ictxt.register_action( "CONFIRM" );
        ictxt.register_action( "CHOOSE_DESTINATION" );
        ictxt.register_action( "CHOOSE_DESTINATION_DIRECT" );
        ictxt.register_action( "CENTER_ON_DESTINATION" );
        ictxt.register_action( "GO_TO_DESTINATION" );
        ictxt.register_action( "look" );
        ictxt.register_action( "CREATE_NOTE" );
        ictxt.register_action( "DELETE_NOTE" );
        ictxt.register_action( "MARK_DANGER" );
        ictxt.register_action( "SEARCH" );
        ictxt.register_action( "LIST_NOTES" );
        ictxt.register_action( "CREATE_POINT_OF_INTEREST" );
        ictxt.register_action( "TOGGLE_OVERMAP_ONLY_TRAVEL" );
        ictxt.register_action( "MISSIONS" );
    }
    ictxt.register_action( "TOGGLE_MAP_NOTES" );
    ictxt.register_action( "TOGGLE_BLINKING" );
    ictxt.register_action( "TOGGLE_OVERLAYS" );
    ictxt.register_action( "TOGGLE_HORDES" );
    ictxt.register_action( "TOGGLE_LAND_USE_CODES" );
    ictxt.register_action( "TOGGLE_CITY_LABELS" );
    ictxt.register_action( "TOGGLE_MAP_REVEALS" );
    ictxt.register_action( "TOGGLE_EXPLORED" );
    ictxt.register_action( "TOGGLE_FAST_SCROLL" );
    ictxt.register_action( "TOGGLE_OVERMAP_WEATHER" );
    ictxt.register_action( "TOGGLE_FOREST_TRAILS" );
    ictxt.register_action( "COLLAPSE_OVERMAP_SIDEBAR_HEADERS" );
    ictxt.register_action( "EXPAND_OVERMAP_SIDEBAR_HEADERS" );
    if( data.ecology_enabled ) {
        ictxt.register_action( "ECOLOGY_FILTER" );
        ictxt.register_action( "ECOLOGY_FACTION_FILTER" );
        ictxt.register_action( "ECOLOGY_LOADED_FILTER" );
        ictxt.register_action( "ECOLOGY_SELECT" );
        ictxt.register_action( "ECOLOGY_FOLLOW" );
        ictxt.register_action( "ECOLOGY_EDIT" );
    }

    if( data.debug_editor ) {
        ictxt.register_action( "PLACE_TERRAIN" );
        ictxt.register_action( "PLACE_SPECIAL" );
        ictxt.register_action( "PRINT_NOISE_MAPS" );
        ictxt.register_action( "SET_SPECIAL_ARGS" );
        ictxt.register_action( "LONG_TELEPORT" );
        ictxt.register_action( "MODIFY_HORDE" );
        ictxt.register_action( "REVEAL_MAP" );
    }
    ictxt.register_action( "QUIT" );
    std::string action;
    std::optional<std::string> semantic_native_action;
    uint64_t completed_editor_actions = 0;
    uint64_t completed_ecology_actions = 0;
    data.show_explored = true;
    int fast_scroll_offset = get_option<int>( "FAST_SCROLL_OFFSET" );
    std::optional<tripoint_rel_omt> mouse_pos;
    std::chrono::time_point<std::chrono::steady_clock> last_blink = std::chrono::steady_clock::now();
    std::chrono::time_point<std::chrono::steady_clock> last_advance = std::chrono::steady_clock::now();
    auto display_path_iter = display_path.rbegin();
    std::chrono::milliseconds cursor_advance_time = std::chrono::milliseconds( 0 );
    bool keep_overmap_ui = false;

    semantic_surface_manager *const semantic_manager = active_semantic_surface_manager();
    const auto cursor_stable_id = [&curs]() {
        return "omt:" + curs.to_string();
    };
    const auto semantic_payload = [&curs, &cursor_stable_id, &data, &completed_editor_actions,
           &completed_ecology_actions]() {
        std::map<std::string, std::string> payload;
        const avatar &player_character = get_avatar();
        payload.emplace( "player_position", player_character.pos_abs_omt().to_string() );
        payload.emplace( "cursor_position", curs.to_string() );
        payload.emplace( "level", std::to_string( curs.z() ) );
        payload.emplace( "debug_editor", data.debug_editor ? "true" : "false" );
        const auto ecology = overmap_ui::ecology_semantic_facts( data, curs );
        payload.insert( ecology.begin(), ecology.end() );
        payload.emplace( "completed_editor_actions", std::to_string( completed_editor_actions ) );
        if( data.ecology_enabled ) {
            payload.emplace( "ecology_following", data.ecology_pinned ? "true" : "false" );
            payload.emplace( "completed_ecology_actions", std::to_string( completed_ecology_actions ) );
        }
        payload.emplace( "cursor_discovered",
                         overmap_buffer.seen( curs ) == om_vision_level::unseen ? "false" : "true" );
        if( overmap_buffer.seen( curs ) != om_vision_level::unseen ) {
            payload.emplace( "selected_stable_id", cursor_stable_id() );
            payload.emplace( "selected_terrain",
                             overmap_buffer.ter( curs )->get_name( overmap_buffer.seen( curs ) ) );
        }
        if( !player_character.omt_path.empty() ) {
            payload.emplace( "route_destination", player_character.omt_path.front().to_string() );
        }
        return payload;
    };
    const auto semantic_actions = [&curs, &cursor_stable_id, &data, browse_only]() {
        std::vector<semantic_action_descriptor> actions = {
            { "overmap.move_cursor", "north", "Move cursor north", true },
            { "overmap.move_cursor", "south", "Move cursor south", true },
            { "overmap.move_cursor", "west", "Move cursor west", true },
            { "overmap.move_cursor", "east", "Move cursor east", true },
            { "overmap.change_level", "up", "Move cursor up a level", true },
            { "overmap.change_level", "down", "Move cursor down a level", true }
        };
        if( !browse_only ) {
            actions.push_back( { "overmap.add_note", cursor_stable_id(), "Add note", true } );
            if( overmap_buffer.has_note( curs ) ) {
                actions.push_back( { "overmap.mark_danger", cursor_stable_id(), "Mark note danger", true } );
                actions.push_back( { "overmap.delete_note", cursor_stable_id(), "Delete note", true } );
            }
        }
        actions.push_back( { "overmap.close", "", "Close overmap", true } );
        if( browse_only ) {
            return actions;
        }
        if( data.ecology_enabled ) {
            actions.emplace_back( semantic_action_descriptor{ "overmap.ecology_filter", "", "Cycle ecology type filter", true } );
            actions.emplace_back( semantic_action_descriptor{ "overmap.ecology_faction", "", "Cycle ecology faction filter", true } );
            actions.emplace_back( semantic_action_descriptor{ "overmap.ecology_loaded", "", "Toggle ecology loaded filter", true } );
            actions.emplace_back( semantic_action_descriptor{ "overmap.ecology_select", "", "Select ecology entity", true } );
            actions.emplace_back( semantic_action_descriptor{ "overmap.ecology_follow", "", "Follow selected ecology entity", true } );
        }
        if( data.debug_editor && !curs.is_invalid() ) {
            actions.push_back( { "overmap.place_terrain", cursor_stable_id(), "Place overmap terrain", true } );
            actions.push_back( { "overmap.place_special", cursor_stable_id(), "Place overmap special", true } );
        }
        if( overmap_buffer.seen( curs ) != om_vision_level::unseen ) {
            actions.emplace_back( semantic_action_descriptor{
                "overmap.select", cursor_stable_id(), "Select location", true
            } );
            actions.emplace_back( semantic_action_descriptor{
                "overmap.choose_destination", cursor_stable_id(), "Choose destination", true
            } );
        }
        return actions;
    };
    std::optional<semantic_surface_scope> semantic_scope;
    if( semantic_manager != nullptr ) {
        semantic_scope.emplace( *semantic_manager, "overmap", "Overmap", semantic_payload(),
                                semantic_actions(), [&semantic_native_action,
        &cursor_stable_id, &data, &curs, browse_only]( const semantic_action_request & request ) {
            const std::string stable_id = request.stable_id.value_or( "" );
            if( request.action_id == "overmap.move_cursor" ) {
                if( stable_id == "north" ) {
                    semantic_native_action = "UP";
                } else if( stable_id == "south" ) {
                    semantic_native_action = "DOWN";
                } else if( stable_id == "west" ) {
                    semantic_native_action = "LEFT";
                } else if( stable_id == "east" ) {
                    semantic_native_action = "RIGHT";
                } else {
                    return semantic_action_dispatch_result{ false, "invalid_target", "" };
                }
            } else if( request.action_id == "overmap.change_level" ) {
                if( stable_id == "up" ) {
                    semantic_native_action = "LEVEL_UP";
                } else if( stable_id == "down" ) {
                    semantic_native_action = "LEVEL_DOWN";
                } else {
                    return semantic_action_dispatch_result{ false, "invalid_target", "" };
                }
            } else if( request.action_id == "overmap.close" && stable_id.empty() ) {
                semantic_native_action = "QUIT";
            } else if( data.ecology_enabled && stable_id.empty() &&
                       request.action_id == "overmap.ecology_filter" ) {
                semantic_native_action = "ECOLOGY_FILTER";
            } else if( data.ecology_enabled && stable_id.empty() &&
                       request.action_id == "overmap.ecology_faction" ) {
                semantic_native_action = "ECOLOGY_FACTION_FILTER";
            } else if( data.ecology_enabled && stable_id.empty() &&
                       request.action_id == "overmap.ecology_loaded" ) {
                semantic_native_action = "ECOLOGY_LOADED_FILTER";
            } else if( data.ecology_enabled && stable_id.empty() &&
                       request.action_id == "overmap.ecology_select" ) {
                semantic_native_action = "ECOLOGY_SELECT";
            } else if( data.ecology_enabled && stable_id.empty() &&
                       request.action_id == "overmap.ecology_follow" ) {
                semantic_native_action = "ECOLOGY_FOLLOW";
            } else if( !browse_only && stable_id == cursor_stable_id() ) {
                if( data.debug_editor && !request.parameters.empty() &&
                    ( request.action_id == "overmap.place_terrain" || request.action_id == "overmap.place_special" ) ) {
                    return semantic_action_dispatch_result{ false, "invalid_parameters", "" };
                }
                if( request.action_id == "overmap.place_terrain" && data.debug_editor ) {
                    semantic_native_action = "PLACE_TERRAIN";
                } else if( request.action_id == "overmap.place_special" && data.debug_editor ) {
                    semantic_native_action = "PLACE_SPECIAL";
                } else if( request.action_id == "overmap.select" ) {
                    semantic_native_action = "CONFIRM";
                } else if( request.action_id == "overmap.choose_destination" ) {
                    semantic_native_action = "CHOOSE_DESTINATION";
                    // Choosing a route can leave the overmap descriptor
                    // byte-for-byte unchanged (the route was already
                    // selected), or synchronously enter its confirmation
                    // prompt.  In neither case is a same-owner republish a
                    // reliable successor for this request.  Receipt the
                    // accepted native dispatch now; any prompt publishes its
                    // own authoritative surface immediately afterwards.
                    return semantic_action_dispatch_result{ true, "", "", false, false };
                } else if( request.action_id == "overmap.add_note" ) {
                    semantic_native_action = "CREATE_NOTE";
                } else if( request.action_id == "overmap.mark_danger" && overmap_buffer.has_note( curs ) ) {
                    semantic_native_action = "MARK_DANGER";
                } else if( request.action_id == "overmap.delete_note" && overmap_buffer.has_note( curs ) ) {
                    semantic_native_action = "DELETE_NOTE";
                } else {
                    return semantic_action_dispatch_result{ false, "unadvertised_action", "" };
                }
            } else {
                return semantic_action_dispatch_result{ false, "invalid_target", "" };
            }
            return semantic_action_dispatch_result{ true, "", "" };
        } );
    }

    ui->on_redraw( [&]( ui_adaptor & ui ) {
        ( void )ui;
        draw( g->overmap_data );
    } );

    bool map_dirty = true;
    do {
        if( semantic_scope ) {
            // Publish the same current projection that the map will render.
            refresh_ecology_view( data );
            semantic_scope->publish( semantic_payload(), semantic_actions() );
            semantic_scope->consume_request();
        }
        if( map_dirty ) {
            ui->invalidate_ui();
        }
        ui_manager::redraw();
        const map_view_state drawn{ curs, uistate.overmap_show_overlays };
        // a pass that leaves through `continue` redraws the map next time
        map_dirty = true;
#if (defined TILES || defined _WIN32 || defined WINDOWS )
        int scroll_timeout = get_option<int>( "EDGE_SCROLL" );
        // If EDGE_SCROLL is disabled, it will have a value of -1.
        // blinking won't work if handle_input() is passed a negative integer.
        if( scroll_timeout < 0 ) {
            scroll_timeout = 33;
        }
        if( semantic_native_action ) {
            action = std::move( *semantic_native_action );
            semantic_native_action.reset();
        } else {
            action = ictxt.handle_input( scroll_timeout );
        }
#else
        if( semantic_native_action ) {
            action = std::move( *semantic_native_action );
            semantic_native_action.reset();
        } else {
            action = ictxt.handle_input( get_option<int>( "BLINK_SPEED" ) );
        }
#endif
        openclaw_harness_trace_overmap_input_resolution( ictxt.get_raw_input(), action );
        if( !display_path.empty() ) {
            std::chrono::time_point<std::chrono::steady_clock> now = std::chrono::steady_clock::now();
            // We go faster per-tile the more we have to go
            cursor_advance_time = std::chrono::milliseconds( 1000 ) / display_path.size();
            cursor_advance_time = std::max( cursor_advance_time, std::chrono::milliseconds( 1 ) );
            if( now > last_advance + cursor_advance_time ) {
                if( display_path_iter != display_path.rend() ) {
                    curs = *display_path_iter;
                    last_advance = now;
                    display_path_iter++;
                } else if( now > last_advance + cursor_advance_time * 10 ) {
                    action = "QUIT";
                    break;
                }
            }
        }
        if( const std::optional<tripoint_rel_omt> vec = ictxt.get_direction_rel_omt( action ) ) {
            int scroll_d = uistate.overmap_fast_scroll ? fast_scroll_offset : 1;

            curs += vec->xy().raw() *
                    scroll_d; // TODO: Make += etc. available with corresponding relative coordinates.
        } else if( action == "MOUSE_MOVE" || action == "TIMEOUT" ) {
            tripoint_rel_omt edge_scroll = g->mouse_edge_scrolling_overmap( ictxt );
            if( edge_scroll != tripoint_rel_omt::zero ) {
                if( action == "MOUSE_MOVE" ) {
                    edge_scroll.raw() *= 2; // TODO: Make *= etc. available to relative coordinates
                }
                curs += edge_scroll;
            }
        } else if( action == "SELECT" &&
                   ( mouse_pos = ictxt.get_coordinates_rel_omt( g->w_overmap, point::zero, true ) ) ) {
            curs += mouse_pos->xy().raw();
        } else if( action == "look" ) {
            tripoint_abs_ms pos = project_combine( curs, g->overmap_data.origin_remainder );
            tripoint_bub_ms pos_rel = here.get_bub( pos );
            uistate.open_menu = [pos_rel]() {
                tripoint_bub_ms pos_cpy = pos_rel;
                g->look_around( true, pos_cpy, pos_rel, false, false, false, false, pos_rel );
            };
            action = "QUIT";
        } else if( action == "CENTER" ) {
            curs = orig;
        } else if( action == "LEVEL_DOWN" && curs.z() > -OVERMAP_DEPTH ) {
            curs.z() -= 1;
        } else if( action == "LEVEL_UP" && curs.z() < OVERMAP_HEIGHT ) {
            curs.z() += 1;
        } else if( action == "zoom_out" ) {
            g->zoom_out_overmap();
            ui->mark_resize();
        } else if( action == "zoom_in" ) {
            g->zoom_in_overmap();
            ui->mark_resize();
        } else if( action == "CONFIRM" ) {
            ret = curs;
        } else if( action == "QUIT" ) {
            ret = tripoint_abs_omt::invalid;
        } else if( action == "CREATE_NOTE" ) {
            create_note( curs );
            // Prompt teardown restores the parent before the edited note has
            // been applied. Publish the completed edit even if the cursor stays put.
            ++completed_editor_actions;
        } else if( action == "DELETE_NOTE" ) {
            if( overmap_buffer.has_note( curs ) && query_yn( _( "Really delete note?" ) ) ) {
                overmap_buffer.delete_note( curs );
            }
            ++completed_editor_actions;
        } else if( action == "MARK_DANGER" ) {
            const int danger_radius = overmap_buffer.note_danger_radius( curs );
            if( danger_radius >= 0 &&
                query_yn( _( "Remove dangerous mark?" ) ) ) {
                overmap_buffer.mark_note_dangerous( curs, 0, false );
            } else {
                bool has_note = overmap_buffer.has_note( curs );
                if( !has_note ) {
                    has_note = create_note( curs, _( "Create a danger note." ) );
                }
                if( has_note ) {
                    const int max_amount = 20;
                    int amount = clamp( danger_radius, 0, max_amount );
                    // NOLINTNEXTLINE(cata-text-style): No need for two whitespaces
                    if( query_int( amount, true, _( "Danger radius in overmap squares? (0-%d)" ),
                                   max_amount ) && amount >= 0 && amount <= max_amount ) {
                        overmap_buffer.mark_note_dangerous( curs, amount, true );
                    }
                }
            }
            ++completed_editor_actions;
        } else if( action == "LIST_NOTES" ) {
            const point_abs_omt p = draw_notes( curs );
            if( !p.is_invalid() ) {
                curs.x() = p.x();
                curs.y() = p.y();
            }
        } else if( action == "CREATE_POINT_OF_INTEREST" ) {
            create_point_of_interest( curs );
        } else if( action == "GO_TO_DESTINATION" ) {
            avatar &player_character = get_avatar();
            if( !player_character.omt_path.empty() ) {
                const bool driving = player_character.in_vehicle && player_character.controlling_vehicle;
                if( try_travel_to_destination( player_character, curs, player_character.omt_path.front(),
                                               driving ) ) {
                    action = "QUIT";
                    if( uistate.overmap_only_auto_travel ) {
                        keep_overmap_ui = true;
                    }
                }
            }
        } else if( action == "CENTER_ON_DESTINATION" ) {
            avatar &player_character = get_avatar();
            if( !player_character.omt_path.empty() ) {
                tripoint_abs_omt p = player_character.omt_path[0];
                curs.x() = p.x();
                curs.y() = p.y();
            }
        } else if( action == "CHOOSE_DESTINATION" || action == "CHOOSE_DESTINATION_DIRECT" ) {
            avatar &player_character = get_avatar();
            const bool driving = player_character.in_vehicle && player_character.controlling_vehicle;
            bool direct = action == "CHOOSE_DESTINATION_DIRECT";
            const std::optional<tripoint_abs_omt> native_preview_start =
                openclaw_harness_native_preview_start( curs );
            std::vector<tripoint_abs_omt> path = get_overmap_path_to( curs, driving, direct,
                                                 native_preview_start );
            if( native_preview_start ) {
                // This harness-only request calls the production pathfinder from
                // the declared segment start but never swaps player omt_path,
                // confirms travel, or advances world state.
                continue;
            }
            bool same_path_selected = false;
            if( path == player_character.omt_path ) {
                same_path_selected = true;
            } else {
                player_character.omt_path.swap( path );
            }
            if( same_path_selected && !player_character.omt_path.empty() ) {
                if( try_travel_to_destination( player_character, curs, curs, driving ) ) {
                    action = "QUIT";
                    if( uistate.overmap_only_auto_travel ) {
                        keep_overmap_ui = true;
                    }
                }
            }
        } else if( action == "TOGGLE_BLINKING" ) {
            uistate.overmap_blinking = !uistate.overmap_blinking;
            // if we turn off overmap blinking, show overlays and explored status
            if( !uistate.overmap_blinking ) {
                uistate.overmap_show_overlays = true;
            } else {
                data.show_explored = true;
            }
        } else if( action == "TOGGLE_OVERLAYS" ) {
            // if we are currently blinking, turn blinking off.
            if( uistate.overmap_blinking ) {
                uistate.overmap_blinking = false;
                uistate.overmap_show_overlays = false;
                data.show_explored = false;
            } else {
                uistate.overmap_show_overlays = !uistate.overmap_show_overlays;
                data.show_explored = !data.show_explored;
            }
        } else if( action == "TOGGLE_LAND_USE_CODES" && debug_mode ) {
            uistate.overmap_show_land_use_codes = !uistate.overmap_show_land_use_codes;
        } else if( action == "TOGGLE_MAP_NOTES" ) {
            uistate.overmap_show_map_notes = !uistate.overmap_show_map_notes;
        } else if( action == "TOGGLE_HORDES" ) {
            uistate.overmap_show_hordes = !uistate.overmap_show_hordes;
        } else if( action == "ECOLOGY_FILTER" && data.ecology_enabled ) {
            switch( data.ecology_filter ) {
                case overmap_ui::ecology_filter_mode::all:
                    data.ecology_filter = overmap_ui::ecology_filter_mode::camps;
                    break;
                case overmap_ui::ecology_filter_mode::camps:
                    data.ecology_filter = overmap_ui::ecology_filter_mode::dispatches;
                    break;
                case overmap_ui::ecology_filter_mode::dispatches:
                    data.ecology_filter = overmap_ui::ecology_filter_mode::all;
                    break;
            }
            overmap_ui::remember_ecology_observer_controls( data );
        } else if( action == "ECOLOGY_FACTION_FILTER" && data.ecology_enabled ) {
            switch( data.ecology_faction_filter ) {
                case overmap_ui::ecology_faction_filter_mode::all:
                    data.ecology_faction_filter = overmap_ui::ecology_faction_filter_mode::bandits;
                    break;
                case overmap_ui::ecology_faction_filter_mode::bandits:
                    data.ecology_faction_filter = overmap_ui::ecology_faction_filter_mode::cannibals;
                    break;
                case overmap_ui::ecology_faction_filter_mode::cannibals:
                    data.ecology_faction_filter = overmap_ui::ecology_faction_filter_mode::migos;
                    break;
                case overmap_ui::ecology_faction_filter_mode::migos:
                    data.ecology_faction_filter = overmap_ui::ecology_faction_filter_mode::all;
                    break;
            }
            overmap_ui::remember_ecology_observer_controls( data );
        } else if( action == "ECOLOGY_LOADED_FILTER" && data.ecology_enabled ) {
            data.ecology_loaded_only = !data.ecology_loaded_only;
            overmap_ui::remember_ecology_observer_controls( data );
        } else if( action == "ECOLOGY_SELECT" && data.ecology_enabled ) {
            ++completed_ecology_actions;
            std::vector<const ecology_debug::entity_marker *> at_cursor;
            for( const ecology_debug::entity_marker &entity : data.ecology_view.entities ) {
                if( entity.omt == curs ) {
                    at_cursor.push_back( &entity );
                }
            }
            if( !at_cursor.empty() ) {
                const auto current = std::find_if( at_cursor.begin(), at_cursor.end(),
                [&data]( const ecology_debug::entity_marker * entity ) {
                    return entity->id == data.ecology_selected_id;
                } );
                const size_t next = current == at_cursor.end() ? 0 :
                                    ( static_cast<size_t>( std::distance( at_cursor.begin(), current ) ) + 1 ) %
                                    at_cursor.size();
                data.ecology_selected_id = at_cursor[next]->id;
                overmap_ui::remember_ecology_observer_controls( data );
            }
        } else if( action == "ECOLOGY_FOLLOW" && data.ecology_enabled ) {
            ++completed_ecology_actions;
            const auto selected_entity = std::find_if( data.ecology_view.entities.begin(),
            data.ecology_view.entities.end(), [&data]( const ecology_debug::entity_marker & entity ) {
                return entity.id == data.ecology_selected_id;
            } );
            if( selected_entity != data.ecology_view.entities.end() ) {
                data.ecology_pinned = !data.ecology_pinned;
                if( data.ecology_pinned ) {
                    curs = selected_entity->omt;
                }
                overmap_ui::remember_ecology_observer_controls( data );
            }
        } else if( action == "ECOLOGY_EDIT" && data.ecology_enabled ) {
            edit_selected_ecology_dispatch_impl( &data );
        } else if( action == "TOGGLE_CITY_LABELS" ) {
            uistate.overmap_show_city_labels = !uistate.overmap_show_city_labels;
        } else if( action == "TOGGLE_MAP_REVEALS" ) {
            uistate.overmap_show_revealed_omts = !uistate.overmap_show_revealed_omts;
        } else if( action == "TOGGLE_EXPLORED" ) {
            overmap_buffer.toggle_explored( curs );
        } else if( action == "TOGGLE_OVERMAP_WEATHER" ) {
            if( here.is_outside( get_player_character().pos_bub() ) ) {
                uistate.overmap_visible_weather = !uistate.overmap_visible_weather;
            }
        } else if( action == "TOGGLE_FAST_SCROLL" ) {
            uistate.overmap_fast_scroll = !uistate.overmap_fast_scroll;
        } else if( action == "TOGGLE_FOREST_TRAILS" ) {
            uistate.overmap_show_forest_trails = !uistate.overmap_show_forest_trails;
        } else if( action == "TOGGLE_OVERMAP_ONLY_TRAVEL" ) {
            uistate.overmap_only_auto_travel = !uistate.overmap_only_auto_travel;
        } else if( action == "SEARCH" ) {
            if( !search( *ui, curs, orig ) ) {
                continue;
            }
        } else if( ( action == "PLACE_TERRAIN" || action == "PLACE_SPECIAL" ) && data.debug_editor ) {
            place_ter_or_special( *ui, curs, action );
            // The picker can cancel without creating a placement child. Its
            // receipt still needs this completed native return to the editor.
            ++completed_editor_actions;
        } else if( action == "SET_SPECIAL_ARGS" ) {
            set_special_args( curs );
        } else if( action == "LONG_TELEPORT" && !curs.is_invalid() ) {
            g->place_player_overmap( curs );
            add_msg( _( "You teleport to submap %s." ), curs.to_string() );
            action = "QUIT";
        } else if( action == "MODIFY_HORDE" ) {
            modify_horde_func( curs );
        } else if( action == "PRINT_NOISE_MAPS" ) {
            om_debug::print_noise_maps( curs );
        } else if( action == "REVEAL_MAP" ) {
            debug_menu::prompt_map_reveal( curs );
        } else if( action == "MISSIONS" ) {
            g->list_missions();
        } else if( action == "COLLAPSE_OVERMAP_SIDEBAR_HEADERS" ) {
            uistate.overmap_sidebar_state.set_all( false );
        } else if( action == "EXPAND_OVERMAP_SIDEBAR_HEADERS" ) {
            uistate.overmap_sidebar_state.set_all( true );
        }

        if( action != "TIMEOUT" ) {
            openclaw_harness_trace_overmap_cursor( "position", curs, action );
        }

        std::chrono::time_point<std::chrono::steady_clock> now = std::chrono::steady_clock::now();
        if( now > last_blink + std::chrono::milliseconds( get_option<int>( "BLINK_SPEED" ) ) ) {
            if( uistate.overmap_blinking ) {
                uistate.overmap_show_overlays = !uistate.overmap_show_overlays;
            }
            last_blink = now;
        }
        map_dirty = map_redraw_needed( action, drawn,
                                       map_view_state{ curs, uistate.overmap_show_overlays },
                                       overmap_tiles_animated() );
    } while( action != "QUIT" && action != "CONFIRM" );
    if( !keep_overmap_ui ) {
        ui::omap::force_quit();
    } else {
        data.overmap_only_auto_travel = true;
    }
    if( data.ecology_observer_controls && !data.overmap_only_auto_travel ) {
        overmap_ui::remember_ecology_observer_controls( data );
    }
    if( overmap_buffer.distance_limit( g->overmap_data.distance, g->overmap_data.origin_pos, ret ) ) {
        return ret;
    } else {
        return tripoint_abs_omt::invalid;
    }
}

} // namespace overmap_ui

namespace
{
struct blended_omt {
    oter_id id;
    std::string sym;
    nc_color color;
    std::string name;
};
} // namespace

oter_vision::blended_omt oter_vision::get_blended_omt_info( const tripoint_abs_omt &omp,
        om_vision_level vision )
{
    std::vector<std::pair<oter_id, om_vision_level>> neighbors;
    const auto add_to_neighbors = [&vision, &neighbors, &omp]( const tripoint_abs_omt & next ) {
        if( next == omp ) {
            return;
        }
        const om_vision_level local_vision = om_debug::displayed_terrain_vision( get_avatar(), next );
        if( local_vision == om_vision_level::unseen ) {
            return;
        }
        oter_id ter = overmap_buffer.ter( next );
        // If the target tile is next to a tile that blends adjacent at the vision level the target tile is at,
        // but not at the vision level it is at, the SDL overmap will be fed the id for the vision level of the
        // tile at the vision level of the target tile, resulting in it drawing the placeholder symbol and color
        // for the adjacent-blending tile.
        if( ter->blends_adjacent( vision ) ) {
            return;
        }
        neighbors.emplace_back( ter, vision );
    };
    for( const tripoint_abs_omt &next : tripoint_range<tripoint_abs_omt>( omp + point::north_west,
            omp + point::south_east ) ) {
        add_to_neighbors( next );
    }
    // if nothing's immediately adjacent, reach out further
    if( neighbors.empty() ) {
        for( const tripoint_abs_omt &next : tripoint_range<tripoint_abs_omt>( omp + point( -2, -2 ),
                omp + point( 2, 2 ) ) ) {
            add_to_neighbors( next );
        }
    }
    // Okay, it didn't work, we can't see this tile
    if( neighbors.empty() ) {
        oter_vision::blended_omt ret;
        ret.id = oter_unexplored;
        ret.sym = oter_unexplored->get_symbol( om_vision_level::full );
        ret.color = oter_unexplored->get_color( om_vision_level::full );
        ret.name = oter_unexplored->get_name( om_vision_level::full );
        return ret;
    }
    std::vector<std::pair<size_t, int>> counts;
    for( size_t i = 0; i < neighbors.size(); ++i ) {
        const auto refers_to_same = [i, &neighbors]( const std::pair<size_t, int> &entry ) {
            return neighbors[entry.first] == neighbors[i];
        };
        auto it = std::find_if( counts.begin(), counts.end(), refers_to_same );
        if( it == counts.end() ) {
            counts.emplace_back( i, 1 );
            continue;
        }
        it->second += 1;
    }
    const auto sort_counts = [&neighbors]( const std::pair<size_t, int> &l,
    const std::pair<size_t, int> &r ) {
        // Put in descending order
        if( l.second != r.second ) {
            return l.second > r.second;
        }
        // And do something stable so it doesn't shift if they're all equal
        const std::pair<oter_id, om_vision_level> left = neighbors[l.first];
        const std::pair<oter_id, om_vision_level> right = neighbors[r.first];
        return localized_compare( left.first->get_name( left.second ),
                                  right.first->get_name( right.second ) );
    };
    std::sort( counts.begin(), counts.end(), sort_counts );
    oter_vision::blended_omt ret;
    size_t idx = counts[0].first;
    ret.id = neighbors[idx].first;
    ret.sym = ret.id->get_symbol( neighbors[idx].second );
    ret.color = ret.id->get_color( neighbors[idx].second );
    ret.name = ret.id->get_name( neighbors[idx].second );
    return ret;
}

std::pair<std::string, nc_color> oter_display_lru::get_symbol_and_color( const oter_id &cur_ter,
        om_vision_level vision )
{
    std::pair<std::string, nc_color> ret = {"?", c_red};
    // First see if we have the oter_t cached
    oter_t const *info = nullptr;
    for( const auto &c : cache ) {
        if( c.first == cur_ter ) {
            info = c.second;
            break;
        }
    }
    // Nope, look in the hash map next
    if( !info ) {
        info = &cur_ter.obj();
        cache[cache_next] = std::make_pair( cur_ter, info );
        cache_next = ( cache_next + 1 ) % cache_size;
    }
    // Ok, we found something
    if( info ) {
        ret.second = info->get_color( vision, uistate.overmap_show_land_use_codes );
        ret.first = info->get_symbol( vision, uistate.overmap_show_land_use_codes );
    }
    return ret;
}

std::pair<std::string, nc_color> oter_symbol_and_color( const tripoint_abs_omt &omp,
        oter_display_args &args, const oter_display_options &opts, oter_display_lru *lru )
{
    std::pair<std::string, nc_color> ret;

    oter_id cur_ter = oter_str_id::NULL_ID();
    avatar &player_character = get_avatar();
    std::vector<point_abs_omt> plist;
    const bool blink = opts.blink || g->overmap_data.overmap_only_auto_travel;
    const ui::omap::point_markers::camp_pin *pin = blink && uistate.overmap_show_map_notes ?
            g->overmap_data.markers.camp_pin_at( omp ) : nullptr;

    if( blink && !opts.mission_inbounds && opts.mission_target ) {
        plist = line_to( opts.center.xy(), opts.mission_target->xy() );
    }

    // Only load terrain if we can see it
    if( args.vision != om_vision_level::unseen ) {
        cur_ter = overmap_buffer.ter( omp );
    }

    // TODO unify and encapsulate to a single check
    const bool debug_horde = uistate.overmap_debug_mongroup ||
                             player_character.has_trait( trait_DEBUG_CLAIRVOYANCE );
    const bool can_see_horde = overmap_ui::get_and_assign_los( args.los, player_character, omp,
                               opts.sight_points ) || debug_horde ;
    const bool show_hordes = blink && opts.showhordes && can_see_horde;
    const int horde_size = show_hordes ? overmap_buffer.get_horde_size( omp,
                           horde_map_flavors::active | horde_map_flavors::idle ) : 0;

    if( blink && opts.show_pc && !opts.hilite_pc && omp == get_avatar().pos_abs_omt() ) {
        // Display player pos, should always be visible
        ret.second = player_character.symbol_color();
        ret.first = "@";
    } else if( opts.show_weather && ( uistate.overmap_debug_weather ||
                                      overmap_ui::get_and_assign_los( args.los_sky, player_character, omp, opts.sight_points * 2 ) ) ) {
        const weather_type_id type = overmap_ui::get_weather_at_point( omp );
        ret.second = type->map_color;
        ret.first = type->get_symbol();
    } else if( opts.debug_scent && overmap_ui::get_scent_glyph( omp, ret.second, ret.first ) ) {
        // get_scent_glyph has changed ret.second and ret.first if omp has a scent
    } else if( blink &&
               overmap_buffer.distance_limit_line( g->overmap_data.distance, g->overmap_data.origin_pos, omp ) ) {
        ret.second = c_light_red;
        ret.first = "X";
    } else if( blink && overmap_buffer.is_marked_dangerous( omp ) ) {
        ret.second = pin ? cyan_background( c_red ) : c_red;
        ret.first = "X";
    } else if( blink && opts.mission_inbounds && opts.mission_target && !opts.hilite_mission &&
               omp.xy() == opts.mission_target->xy() ) {
        // Mission target, display always, player should know where it is anyway.
        ret.second = c_red;
        ret.first = "*";
        if( opts.mission_target->z() > opts.center.z() ) {
            ret.first = "^";
        } else if( opts.mission_target->z() < opts.center.z() ) {
            ret.first = "v";
        }
    } else if( !opts.mission_inbounds && !opts.drawn_mission && args.edge_tile &&
               std::find( plist.begin(), plist.end(), omp.xy() ) != plist.end() ) {
        ret.first = "*";
        ret.second = c_red;
        opts.drawn_mission = true;
    } else if( blink && uistate.overmap_show_map_notes &&
               !g->overmap_data.markers.note_at( omp ).empty() ) {
        // Display notes in all situations, even when not seen
        std::tie( ret.first, ret.second,
                  std::ignore ) = overmap_ui::get_note_display_info( g->overmap_data.markers.note_at( omp ) );
        if( pin ) {
            // A cyan personal glyph still needs contrast on this background.
            ret.second = ret.second == c_cyan || ret.second == c_light_cyan ?
                         c_black_cyan : cyan_background( ret.second );
        }
    } else if( pin ) {
        ret.first = pin->symbol;
        ret.second = c_cyan;
    } else if( blink && opts.npc_color.count( omp ) != 0 ) {
        // The cache includes Super Clairvoyance travelers on unseen terrain.
        ret.second = opts.npc_color.at( omp ).color;
        ret.first = "@";
    } else if( args.vision == om_vision_level::unseen ) {
        ret.second = oter_unexplored.obj().get_color( om_vision_level::full );
        ret.first = oter_unexplored.obj().get_symbol( om_vision_level::full );
    } else if( blink && opts.player_path_route.find( omp.xy() ) != opts.player_path_route.end() ) {
        // player path
        ret.second = c_blue;
        const int player_path_z = opts.player_path_route.at( omp.xy() );
        if( player_path_z == omp.z() ) {
            ret.first = "!";
        } else if( player_path_z > omp.z() ) {
            ret.first = "^";
        } else {
            ret.first = "v";
        }
    } else if( blink && opts.npc_path_route.find( omp ) != opts.npc_path_route.end() ) {
        // npc path
        ret.second = c_red;
        ret.first = "!";
    } else if( blink && opts.show_map_revealed &&
               player_character.map_revealed_omts.find( omp ) != player_character.map_revealed_omts.end() ) {
        // Revealed map tiles
        ret.second = c_magenta;
        ret.first = "&";
    } else if( horde_size >= HORDE_VISIBILITY_SIZE ) {
        // Display Hordes only when within player line-of-sight
        if( horde_size < 5 ) {
            ret.second = c_light_green;
            ret.first = "z";
        } else if( horde_size < 13 ) {
            ret.second = c_light_green;
            ret.first = "Z";
        } else if( horde_size < 27 ) {
            ret.second = c_green;
            ret.first = "z";
        } else if( horde_size < 47 ) {
            ret.second = c_green;
            ret.first = "Z";
        } else if( horde_size < 73 ) {
            ret.second = c_yellow;
            ret.first = "z";
        } else if( horde_size < 106 ) {
            ret.second = c_yellow;
            ret.first = "Z";
        } else if( horde_size < 147 ) {
            ret.second = c_light_red;
            ret.first = "z";
        } else if( horde_size < 195 ) {
            ret.second = c_light_red;
            ret.first = "Z";
        } else if( horde_size < 251 ) {
            ret.second = c_red;
            ret.first = "z";
        } else {
            ret.second = c_red;
            ret.first = "Z";
        }
    } else if( blink && overmap_buffer.has_vehicle( omp ) ) {
        ret.second = c_cyan;
        ret.first = overmap_buffer.get_vehicle_ter_sym( omp );
    } else if( !opts.sZoneName.empty() && opts.tripointZone.xy() == omp.xy() ) {
        ret.second = c_yellow;
        ret.first = "Z";
    } else if( cur_ter->blends_adjacent( args.vision ) ) {
        oter_vision::blended_omt here = oter_vision::get_blended_omt_info( omp, args.vision );
        ret.first = here.sym;
        ret.second = here.color;
    } else if( !uistate.overmap_show_forest_trails && cur_ter &&
               ( cur_ter->get_type_id() == oter_type_forest_trail ) ) {
        // If forest trails shouldn't be displayed, and this is a forest trail, then
        // instead render it like a forest.
        ret = lru ? lru->get_symbol_and_color( oter_forest.id(),
        args.vision ) : std::pair<std::string, nc_color> {
            oter_forest->get_symbol( args.vision, uistate.overmap_show_land_use_codes ),
            oter_forest->get_color( args.vision, uistate.overmap_show_land_use_codes )
        };
        if( opts.show_explored && overmap_buffer.is_explored( omp ) ) {
            ret.second = c_dark_gray;
        }
    } else {
        // Nothing special, but is visible to the player.
        ret = lru ? lru->get_symbol_and_color( cur_ter, args.vision ) : std::pair<std::string, nc_color> {
            cur_ter->get_symbol( args.vision, uistate.overmap_show_land_use_codes ),
            cur_ter->get_color( args.vision, uistate.overmap_show_land_use_codes )
        };
        if( opts.show_explored && overmap_buffer.is_explored( omp ) ) {
            ret.second = c_dark_gray;
        }
    }

    if( opts.hilite_mission && opts.mission_target && opts.mission_target->xy() == omp.xy() ) {
        ret.second = red_background( ret.second );
    }
    if( opts.hilite_pc && opts.show_pc && opts.center.xy() == omp.xy() ) {
        ret.second = hilite( ret.second );
    }

    return ret;
}

void ui::omap::display()
{
    g->overmap_data = overmap_ui::overmap_draw_data_t(); //reset data
    camp_radio::add_map_pins( g->overmap_data.markers );
    g->overmap_data.ecology_observer_controls = true;
    g->overmap_data.origin_pos = get_player_character().pos_abs_omt();
    g->overmap_data.debug_editor = debug_mode; // always display debug editor if game is in debug mode
    overmap_ui::display();
}

void radio_ui::browse_overmap()
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    g->overmap_data.origin_pos = get_player_character().pos_abs_omt();
    overmap_ui::display( true );
}

void ui::omap::look_around_map( tripoint_abs_ms starting_pos )
{
    g->overmap_data = overmap_ui::overmap_draw_data_t(); //reset data
    std::tie( g->overmap_data.origin_pos,
              g->overmap_data.origin_remainder ) = project_remain<coords::omt>( starting_pos );
    overmap_ui::display();
}

void ui::omap::display_npc_path( tripoint_abs_omt starting_pos,
                                 const std::vector<tripoint_abs_omt> &display_path )
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    g->overmap_data.origin_pos = starting_pos;
    g->overmap_data.display_path = display_path;
    overmap_ui::display();
}

void ui::omap::display_hordes()
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    g->overmap_data.origin_pos = get_player_character().pos_abs_omt();
    uistate.overmap_debug_mongroup = true;
    overmap_ui::display();
    uistate.overmap_debug_mongroup = false;
}

void ui::omap::display_weather()
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    tripoint_abs_omt pos = get_player_character().pos_abs_omt();
    pos.z() = OVERMAP_HEIGHT;
    g->overmap_data.origin_pos = pos;
    uistate.overmap_debug_weather = true;
    overmap_ui::display();
    uistate.overmap_debug_weather = false;
}

void ui::omap::display_visible_weather()
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    tripoint_abs_omt pos = get_player_character().pos_abs_omt();
    pos.z() = OVERMAP_HEIGHT;
    g->overmap_data.origin_pos = pos;
    uistate.overmap_visible_weather = true;
    overmap_ui::display();
    uistate.overmap_visible_weather = false;
}

void ui::omap::display_scents()
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    g->overmap_data.origin_pos = get_player_character().pos_abs_omt();
    g->overmap_data.debug_scent = true;
    overmap_ui::display();
}

void ui::omap::display_editor()
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    g->overmap_data.origin_pos = get_player_character().pos_abs_omt();
    g->overmap_data.debug_editor = true;
    overmap_ui::display();
}

void ui::omap::display_zones( const tripoint_abs_omt &center, const tripoint_abs_omt &select,
                              const int iZoneIndex )
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    g->overmap_data.origin_pos = center;
    g->overmap_data.select = select;
    g->overmap_data.iZoneIndex = iZoneIndex;
    overmap_ui::display();
}

tripoint_abs_omt ui::omap::choose_point( const std::string &message, bool show_debug_info,
        const int distance )
{
    return choose_point( message, get_player_character().pos_abs_omt(), show_debug_info,
                         distance );
}

tripoint_abs_omt ui::omap::choose_point( const std::string &message, const tripoint_abs_omt &origin,
        bool show_debug_info, const int distance, point_markers markers )
{
    g->overmap_data = overmap_ui::overmap_draw_data_t();
    g->overmap_data.message = message;
    g->overmap_data.origin_pos = origin;
    g->overmap_data.debug_info = show_debug_info;
    g->overmap_data.distance = distance;
    g->overmap_data.markers = std::move( markers );
    const tripoint_abs_omt result = overmap_ui::display();
    g->overmap_data.markers = {};
    return result;
}

tripoint_abs_omt ui::omap::choose_point( const std::string &message, int z, bool show_debug_info,
        const int distance )
{
    tripoint_abs_omt pos = get_player_character().pos_abs_omt();
    pos.z() = z;
    return choose_point( message, pos, show_debug_info, distance );
}

void ui::omap::setup_cities_menu( uilist &cities_menu, std::vector<city> &cities_container )
{
    if( get_option<bool>( "SELECT_STARTING_CITY" ) ) {
        uilist_entry entry_random_city( RANDOM_CITY_ENTRY, true, '*',
                                        _( "<color_red>* Random city *</color>" ),
                                        _( "Location: <color_white>(?,?)</color>:<color_white>(?,?)</color>" ),
                                        //~ "pop" refers to population count
                                        _( "(pop <color_white>?</color>)" )
                                      );
        cities_menu.entries.emplace_back( entry_random_city );
        cities_menu.desc_enabled = true;
        cities_menu.title = _( "Select a starting city" );
        for( const city &c : cities_container ) {
            uilist_entry entry( c.database_id, true, -1, string_format( _( "%s (size: %d)" ), c.name, c.size ),
                                string_format(
                                    _( "Location: <color_white>%s</color>:<color_white>%s</color>" ),
                                    c.pos_om.to_string(), c.pos.to_string() ),
                                //~ "pop" refers to population count
                                string_format( _( "(pop <color_white>%d</color>)" ), c.population ) );
            cities_menu.entries.emplace_back( entry );
        }
    }
}

std::optional<city> ui::omap::select_city( uilist &cities_menu,
        std::vector<city> &cities_container, bool random )
{
    std::optional<city> ret_val = std::nullopt;
    if( random ) {
        ret_val = random_entry( cities_container );
    } else {
        cities_menu.query();
        if( cities_menu.ret == RANDOM_CITY_ENTRY ) {
            ret_val = random_entry( cities_container );
        } else if( cities_menu.ret == UILIST_CANCEL ) {
            ret_val = std::nullopt;
        } else {
            if( cities_menu.entries.size() > 1 ) {
                ret_val = cities_container[cities_menu.selected - 1];
            }
        }
    }
    return ret_val;
}

void ui::omap::point_markers::add_range( const tripoint_abs_omt &origin, int range,
        const std::string &message )
{
    std::vector<tripoint_abs_omt> note_pts;

    if( trigdist ) {
        note_pts.reserve( range * 7 ); // actual multiplier varies from 5.33 to 8, mostly 6 to 7
        for( const tripoint_abs_omt &pos : points_on_radius_circ( origin, range ) ) {
            note_pts.emplace_back( pos );
        }
    } else {
        note_pts.reserve( range * 8 );
        //North Limit
        for( int x = origin.x() - range; x < origin.x() + range + 1; x++ ) {
            note_pts.emplace_back( x, origin.y() - range, origin.z() );
        }
        //South
        for( int x = origin.x() - range; x < origin.x() + range + 1; x++ ) {
            note_pts.emplace_back( x, origin.y() + range, origin.z() );
        }
        //West
        for( int y = origin.y() - range; y < origin.y() + range + 1; y++ ) {
            note_pts.emplace_back( origin.x() - range, y, origin.z() );
        }
        //East
        for( int y = origin.y() - range; y < origin.y() + range + 1; y++ ) {
            note_pts.emplace_back( origin.x() + range, y, origin.z() );
        }
    }

    for( const tripoint_abs_omt &pt : note_pts ) {
        marks.emplace( pt, message );
    }
}

void ui::omap::point_markers::add_path( const std::vector<tripoint_abs_omt> &points )
{
    for( const tripoint_abs_omt &pt : points ) {
        marks.emplace( pt, "R;X: PATH" );
    }
}

void ui::omap::point_markers::add_camp_pin( const tripoint_abs_omt &where, char symbol,
        const std::string &caption )
{
    camp_pin &pin = camp_pins[where];
    pin.symbol = pin.captions.empty() ? symbol : '*';
    pin.captions.push_back( caption );
}

const ui::omap::point_markers::camp_pin *ui::omap::point_markers::camp_pin_at(
    const tripoint_abs_omt &where ) const
{
    const auto found = camp_pins.find( where );
    return found == camp_pins.end() ? nullptr : &found->second;
}

void ui::omap::point_markers::append_note_text( const tripoint_abs_omt &where,
        std::vector<std::pair<nc_color, std::string>> &lines ) const
{
    if( !uistate.overmap_show_map_notes ) {
        return;
    }
    const std::string &note = note_at( where );
    if( !note.empty() ) {
        const auto info = overmap_ui::get_note_display_info( note );
        lines.emplace_back( std::get<1>( info ), note.substr( std::get<2>( info ) ) );
    }
    const camp_pin *pin = camp_pin_at( where );
    if( ( pin || !note.empty() ) && overmap_buffer.is_marked_dangerous( where ) ) {
        lines.emplace_back( c_red, _( "DANGEROUS AREA!" ) );
    }
    if( pin ) {
        for( const std::string &caption : pin->captions ) {
            lines.emplace_back( c_cyan, caption );
        }
    }
}

const std::string &ui::omap::point_markers::note_at( const tripoint_abs_omt &where ) const
{
    const std::string &note = overmap_buffer.note( where );
    if( !note.empty() ) {
        return note;
    }
    const auto it = marks.find( where );
    return it == marks.end() ? note : it->second;
}

void ui::omap::force_quit()
{
    overmap_ui::generated_omts.clear();
    g->overmap_data.markers = {};
    g->overmap_data.ui = nullptr;
    g->overmap_data.overmap_only_auto_travel = false;
}
