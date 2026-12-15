#include "clzones.h" // IWYU pragma: associated

#include <algorithm>

#include "avatar.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "color.h"
#include "cursesdef.h"
#include "debug.h"
#include "faction.h"
#include "game.h"
#include "line.h"
#include "input_context.h"
#include "json.h"
#include "map.h"
#include "messages.h"
#include "options.h"
#include "output.h"
#include "overmap_ui.h"
#include "panels.h"
#include "popup.h"
#include "semantic_surface.h"
#include "string_formatter.h"
#include "string_input_popup.h"
#include "translations.h"
#include "uilist.h"
#include "ui_manager.h"

#include <cstdlib>

static const zone_type_id zone_type_CAMP_STORAGE( "CAMP_STORAGE" );
static const zone_type_id zone_type_LOOT_CUSTOM( "LOOT_CUSTOM" );

namespace
{
bool openclaw_harness_zone_trace_enabled()
{
    const char *enabled = std::getenv( "OPENCLAW_HARNESS_UI_TRACE" );
    return enabled != nullptr && enabled[0] != '\0' && enabled[0] != '0';
}

std::string openclaw_harness_quote_zone_value( const std::string &value )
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

std::string openclaw_harness_tripoint_abs_ms( const tripoint_abs_ms &point )
{
    return string_format( "%d,%d,%d", point.x(), point.y(), point.z() );
}

void openclaw_harness_trace_smart_zone_prompt( const tripoint_abs_ms &start,
        const tripoint_abs_ms &end, const faction_id &fac, const bool accepted )
{
    if( !openclaw_harness_zone_trace_enabled() ) {
        return;
    }

    DebugLog( D_INFO, DC_ALL )
            << "openclaw_harness_ui_trace: component=zone_manager_smart_zone"
            << " event=prompt"
            << " accepted=" << ( accepted ? "yes" : "no" )
            << " fac=" << openclaw_harness_quote_zone_value( fac.str() )
            << " start_abs=" << openclaw_harness_quote_zone_value(
                openclaw_harness_tripoint_abs_ms( start ) )
            << " end_abs=" << openclaw_harness_quote_zone_value(
                openclaw_harness_tripoint_abs_ms( end ) );

    if( accepted ) {
        DebugLog( D_INFO, DC_ALL )
                << "[harness][smart_zone] prompt accepted"
                << " fac=" << openclaw_harness_quote_zone_value( fac.str() )
                << " start_abs=" << openclaw_harness_quote_zone_value(
                    openclaw_harness_tripoint_abs_ms( start ) )
                << " end_abs=" << openclaw_harness_quote_zone_value(
                    openclaw_harness_tripoint_abs_ms( end ) );
    }
}

void openclaw_harness_trace_smart_zone_result( const tripoint_abs_ms &start,
        const tripoint_abs_ms &end, const faction_id &fac,
        const basecamp_smart_zone_result &result )
{
    if( !openclaw_harness_zone_trace_enabled() ) {
        return;
    }

    DebugLog( D_INFO, DC_ALL )
            << "openclaw_harness_ui_trace: component=zone_manager_smart_zone"
            << " event=result"
            << " success=" << ( result.success ? "yes" : "no" )
            << " placed_zones=" << result.placed_zones
            << " fac=" << openclaw_harness_quote_zone_value( fac.str() )
            << " start_abs=" << openclaw_harness_quote_zone_value(
                openclaw_harness_tripoint_abs_ms( start ) )
            << " end_abs=" << openclaw_harness_quote_zone_value(
                openclaw_harness_tripoint_abs_ms( end ) )
            << " message=" << openclaw_harness_quote_zone_value( result.message );

    if( result.success ) {
        DebugLog( D_INFO, DC_ALL )
                << "[harness][smart_zone] result success=1"
                << " placed_zones=" << result.placed_zones
                << " message=" << openclaw_harness_quote_zone_value( result.message );
    }
}

void openclaw_harness_trace_zone_manager_row( const int row_index, const int active_index,
        const zone_data &zone, const tripoint_abs_ms &player_absolute_pos )
{
    if( !openclaw_harness_zone_trace_enabled() ) {
        return;
    }

    const tripoint_abs_ms start = zone.get_start_point();
    const tripoint_abs_ms end = zone.get_end_point();
    const tripoint_abs_ms center = zone.get_center_point();
    const int distance = static_cast<int>( trig_dist( player_absolute_pos, center ) );
    const std::string direction = direction_name_short( direction_from( player_absolute_pos, center ) );
    const std::string visible_label = string_format( "%d %s", distance, direction );
    const std::string compact_label = string_format( "%d%s", distance, direction );

    DebugLog( D_INFO, DC_ALL )
            << "openclaw_harness_ui_trace: component=zone_manager_row"
            << " event=redraw"
            << " row_index=" << row_index
            << " active=" << ( row_index == active_index ? "yes" : "no" )
            << " name=" << openclaw_harness_quote_zone_value( zone.get_name() )
            << " type=" << openclaw_harness_quote_zone_value( zone.get_type().str() )
            << " enabled=" << ( zone.get_enabled() ? "yes" : "no" )
            << " personal=" << ( zone.get_is_personal() ? "yes" : "no" )
            << " vehicle=" << ( zone.get_is_vehicle() ? "yes" : "no" )
            << " displayed=" << ( zone.get_is_displayed() ? "yes" : "no" )
            << " ui_distance=" << distance
            << " ui_direction=" << openclaw_harness_quote_zone_value( direction )
            << " visible_label=" << openclaw_harness_quote_zone_value( visible_label )
            << " compact_label=" << openclaw_harness_quote_zone_value( compact_label )
            << " start_abs=" << openclaw_harness_quote_zone_value(
                openclaw_harness_tripoint_abs_ms( start ) )
            << " end_abs=" << openclaw_harness_quote_zone_value(
                openclaw_harness_tripoint_abs_ms( end ) )
            << " center_abs=" << openclaw_harness_quote_zone_value(
                openclaw_harness_tripoint_abs_ms( center ) );
}

void maybe_offer_basecamp_smart_zoning( const tripoint_abs_ms &start,
                                        const tripoint_abs_ms &end,
                                        const faction_id &fac )
{
    const bool accepted = query_yn(
                              _( "Run Smart Zone Manager v1 for this Basecamp inventory zone now?" ) );
    openclaw_harness_trace_smart_zone_prompt( start, end, fac, accepted );
    if( !accepted ) {
        return;
    }
    const basecamp_smart_zone_result result = auto_place_basecamp_smart_zones( start, end, fac );
    openclaw_harness_trace_smart_zone_result( start, end, fac, result );
    if( result.success ) {
        add_msg( m_good, "%s", result.message );
    } else {
        popup( result.message, PF_NONE );
    }
}
}

shared_ptr_fast<game::draw_callback_t> zone_manager_ui::create_zone_callback(
    const std::optional<tripoint_bub_ms> &zone_start,
    const std::optional<tripoint_bub_ms> &zone_end,
    const bool &zone_blink,
    const bool &zone_cursor,
    const bool &is_moving_zone
)
{
    map &here = get_map();

    return make_shared_fast<game::draw_callback_t>(
    [&]() {
        if( zone_cursor ) {
            if( is_moving_zone ) {
                g->draw_cursor( tripoint_bub_ms( ( zone_start.value().raw() + zone_end.value().raw() ) / 2 ) );
            } else {
                if( zone_end ) {
                    g->draw_cursor( zone_end.value() );
                } else if( zone_start ) {
                    g->draw_cursor( zone_start.value() );
                }
            }
        }
        if( zone_blink && zone_start && zone_end ) {
            avatar &player_character = get_avatar();
            const tripoint_bub_ms pos = player_character.pos_bub( here );
            const point_rel_ms offset2( player_character.view_offset.xy() +
                                        point( pos.x() - getmaxx( g->w_terrain ) / 2,
                                               pos.y() - getmaxy( g->w_terrain ) / 2 ) );

            tripoint_rel_ms offset;
#if defined(TILES)
            if( use_tiles ) {
                offset = tripoint_rel_ms::zero; //TILES
            } else {
#endif
                offset = { offset2, 0 }; //CURSES
#if defined(TILES)
            }
#endif

            const tripoint_bub_ms start( std::min( zone_start->x(), zone_end->x() ),
                                         std::min( zone_start->y(), zone_end->y() ),
                                         zone_end->z() );
            const tripoint_bub_ms end( std::max( zone_start->x(), zone_end->x() ),
                                       std::max( zone_start->y(), zone_end->y() ),
                                       zone_end->z() );
            g->draw_zones( start, end, offset );
        }
    } );
}

void zone_manager_ui::zones_manager_shortcuts( const catacurses::window &w_info,
        faction_id const &faction,
        bool show_all_zones, const input_context &ctxt, const int width )
{
    werase( w_info );

    std::vector<std::string> keybinding_tips;
    std::vector<std::string> act_descs;
    std::string show_zones_text = show_all_zones ? "Showing all zones" : "Hiding distant zones";
    std::string zone_faction = string_format( _( "Shown faction: %s" ), faction.str() );
    const auto add_action_desc = [&]( const std::string & act, const std::string & txt ) {
        act_descs.emplace_back( ctxt.get_desc( act, txt, input_context::allow_all_keys ) );
    };

    add_action_desc( "ADD_ZONE", pgettext( "zones manager", "Add" ) );
    add_action_desc( "ADD_PERSONAL_ZONE", pgettext( "zones manager", "Personal" ) );
    add_action_desc( "REMOVE_ZONE", pgettext( "zones manager", "Remove" ) );
    add_action_desc( "ENABLE_ZONE", pgettext( "zones manager", "Enable" ) );
    add_action_desc( "DISABLE_ZONE", pgettext( "zones manager", "Disable" ) );
    add_action_desc( "TOGGLE_ZONE_DISPLAY", pgettext( "zones manager", "Toggle zone display" ) );
    add_action_desc( "ENABLE_PERSONAL_ZONES", pgettext( "zones manager", "Enable personal" ) );
    add_action_desc( "DISABLE_PERSONAL_ZONES", pgettext( "zones manager", "Disable personal" ) );
    add_action_desc( "ENABLE_VEHICLE_ZONES", pgettext( "zones manager", "Enable vehicle" ) );
    add_action_desc( "DISABLE_VEHICLE_ZONES", pgettext( "zones manager", "Disable vehicle" ) );
    add_action_desc( "MOVE_ZONE_UP", pgettext( "zones manager", "Move up" ) );
    add_action_desc( "MOVE_ZONE_DOWN", pgettext( "zones manager", "Move down" ) );
    add_action_desc( "CONFIRM", pgettext( "zones manager", "Edit" ) );
    add_action_desc( "SHOW_ALL_ZONES", pgettext( "zones manager", show_zones_text.c_str() ) );
    add_action_desc( "SHOW_ZONE_ON_MAP", pgettext( "zones manager", "Map" ) );
    if( debug_mode ) {
        add_action_desc( "CHANGE_FACTION", pgettext( "zones manager", zone_faction.c_str() ) );
    }
    keybinding_tips = foldstring( enumerate_as_string( act_descs, enumeration_conjunction::none ),
                                  width - 2 );
    for( size_t i = 0; i < keybinding_tips.size(); ++i ) {
        nc_color dummy = c_white;
        print_colored_text( w_info, point( 1, 1 + i ), dummy, c_white, keybinding_tips[i] );
    }

    wnoutrefresh( w_info );
}

void zone_manager_ui::zones_manager_draw_borders( const catacurses::window &w_border,
        const catacurses::window &w_info_border,
        const int iInfoHeight, const int width )
{
    wattron( w_border, c_light_gray );
    // NOLINTNEXTLINE(cata-use-named-point-constants)
    mvwhline( w_border, point( 1, 0 ), LINE_OXOX, width - 1 ); // -
    mvwhline( w_border, point( 1, TERMY - iInfoHeight - 1 ), LINE_OXOX, width - 1 ); // -
    // NOLINTNEXTLINE(cata-use-named-point-constants)
    mvwvline( w_border, point( 0, 1 ), LINE_XOXO, TERMY - iInfoHeight - 1 ); // |
    mvwvline( w_border, point( width - 1, 1 ), LINE_XOXO, TERMY - iInfoHeight - 1 ); // |

    mvwaddch( w_border, point::zero, LINE_OXXO ); // |^
    mvwaddch( w_border, point( width - 1, 0 ), LINE_OOXX ); // ^|

    mvwaddch( w_border, point( 0, TERMY - iInfoHeight - 1 ), LINE_XXXO ); // |-
    mvwaddch( w_border, point( width - 1, TERMY - iInfoHeight - 1 ), LINE_XOXX ); // -|
    wattroff( w_border, c_light_gray );

    mvwprintz( w_border, point( 2, 0 ), c_white, _( "Zones manager" ) );

    wnoutrefresh( w_border );

    wattron( w_info_border, c_light_gray );
    // NOLINTNEXTLINE(cata-use-named-point-constants)
    mvwvline( w_info_border, point( 0, 0 ), LINE_XOXO, iInfoHeight - 1 );
    mvwvline( w_info_border, point( width - 1, 0 ), LINE_XOXO, iInfoHeight - 1 );
    mvwhline( w_info_border, point( 0, iInfoHeight - 1 ), LINE_OXOX, width - 1 );

    mvwaddch( w_info_border, point( 0, iInfoHeight - 1 ), LINE_XXOO );
    mvwaddch( w_info_border, point( width - 1, iInfoHeight - 1 ), LINE_XOOX );
    wattroff( w_info_border, c_light_gray );

    wnoutrefresh( w_info_border );
}

void zone_manager_ui::display_zone_manager( const zone_type_id &focus )
{
    map &here = get_map();
    avatar &u = get_avatar();

    const tripoint_bub_ms pos = u.pos_bub();

    const tripoint_rel_ms stored_view_offset = u.view_offset;

    u.view_offset = tripoint_rel_ms::zero;

    const int zone_ui_height = 14;
    const int zone_options_height = debug_mode ? 6 : 7;

    const bool sidebar_on_right = get_option<std::string>( "SIDEBAR_POSITION" ) == "right";
    const int sidebar_width = sidebar_on_right ?
                              panel_manager::get_manager().get_width_right() :
                              panel_manager::get_manager().get_width_left();
    const int minimum_zone_ui_width = 45;
    const int zone_ui_width = std::max( sidebar_width, minimum_zone_ui_width );

    int offsetX = 0;
    int max_rows = 0;

    catacurses::window w_zones;
    catacurses::window w_zones_border;
    catacurses::window w_zones_info;
    catacurses::window w_zones_info_border;
    catacurses::window w_zones_options;

    bool show = true;

    ui_adaptor ui;
    ui.on_screen_resize( [&]( ui_adaptor & ui ) {
        if( !show ) {
            ui.position( point::zero, point::zero );
            return;
        }
        offsetX = get_option<std::string>( "SIDEBAR_POSITION" ) != "left" ?
                  TERMX - zone_ui_width : 0;
        const int w_zone_height = TERMY - zone_ui_height;
        max_rows = w_zone_height - 2;
        w_zones = catacurses::newwin( w_zone_height - 2, zone_ui_width - 2,
                                      point( offsetX + 1, 1 ) );
        w_zones_border = catacurses::newwin( w_zone_height, zone_ui_width,
                                             point( offsetX, 0 ) );
        w_zones_info = catacurses::newwin( zone_ui_height - zone_options_height - 1,
                                           zone_ui_width - 2, point( offsetX + 1, w_zone_height ) );
        w_zones_info_border = catacurses::newwin( zone_ui_height, zone_ui_width,
                              point( offsetX, w_zone_height ) );
        w_zones_options = catacurses::newwin( zone_options_height - 1, zone_ui_width - 2,
                                              point( offsetX + 1, TERMY - zone_options_height ) );

        ui.position( point( offsetX, 0 ), point( zone_ui_width, TERMY ) );
    } );
    ui.mark_resize();

    input_context ctxt( "ZONES_MANAGER" );
    ctxt.register_navigate_ui_list();
    ctxt.register_action( "CONFIRM" );
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "ADD_ZONE" );
    ctxt.register_action( "ADD_PERSONAL_ZONE" );
    ctxt.register_action( "REMOVE_ZONE" );
    ctxt.register_action( "MOVE_ZONE_UP" );
    ctxt.register_action( "MOVE_ZONE_DOWN" );
    ctxt.register_action( "SHOW_ZONE_ON_MAP" );
    ctxt.register_action( "ENABLE_ZONE" );
    ctxt.register_action( "DISABLE_ZONE" );
    ctxt.register_action( "TOGGLE_ZONE_DISPLAY" );
    ctxt.register_action( "ENABLE_PERSONAL_ZONES" );
    ctxt.register_action( "DISABLE_PERSONAL_ZONES" );
    ctxt.register_action( "ENABLE_VEHICLE_ZONES" );
    ctxt.register_action( "DISABLE_VEHICLE_ZONES" );
    ctxt.register_action( "SHOW_ALL_ZONES" );
    ctxt.register_action( "HELP_KEYBINDINGS" );
    if( debug_mode ) {
        ctxt.register_action( "CHANGE_FACTION" );
    }

    zone_manager &mgr = zone_manager::get_manager();
    int start_index = 0;
    int active_index = 0;
    bool blink = false;
    bool stuff_changed = false;
    bool show_all_zones = false;
    int zone_cnt = 0;
    faction_id zones_faction( your_fac );

    // reset any zones that were temporarily disabled for an activity
    mgr.reset_disabled();

    // cache the players location for person zones
    if( mgr.has_personal_zones() ) {
        mgr.cache_avatar_location();
    }

    // get zones with distance between player and
    // zone center point <= MAX_VIEW_DISTANCE or all zones, if show_all_zones is true
    auto get_zones = [&]() {
        mgr.ensure_unique_zone_identities();
        std::vector<zone_manager::ref_zone_data> zones;
        if( show_all_zones ) {
            zones = mgr.get_zones( zones_faction );
        } else {
            const tripoint_abs_ms u_abs_pos = u.pos_abs();
            for( zone_manager::ref_zone_data &ref : mgr.get_zones( zones_faction ) ) {
                const tripoint_abs_ms &zone_abs_pos = ref.get().get_center_point();
                if( rl_dist( u_abs_pos, zone_abs_pos ) <= MAX_VIEW_DISTANCE ) {
                    zones.emplace_back( ref );
                }
            }
        }
        zones.erase( std::remove_if( zones.begin(), zones.end(),
        []( zone_manager::ref_zone_data const & it ) {
            zone_type_id const type = it.get().get_type();
            return !debug_mode && type.is_valid() && type->hidden;
        } ),
        zones.end() );
        zone_cnt = static_cast<int>( zones.size() );
        return zones;
    };

    auto zones = get_zones();
    bool offer_add = false;
    if( !focus.is_empty() ) {
        const auto match = std::find_if( zones.begin(), zones.end(),
        [&focus]( const zone_manager::ref_zone_data & entry ) {
            return entry.get().get_type() == focus;
        } );
        if( match != zones.end() ) {
            active_index = std::distance( zones.begin(), match );
        } else {
            // Offer the normal type picker with this row selected. Nothing is
            // created until the player accepts the type, options and bounds.
            offer_add = mgr.has_type( focus );
        }
    }

    auto zones_manager_options = [&]() {
        werase( w_zones_options );

        if( zone_cnt > 0 ) {
            const zone_data &zone = zones[active_index].get();

            // NOLINTNEXTLINE(cata-use-named-point-constants)
            mvwprintz( w_zones_options, point( 1, 0 ), c_white, mgr.get_name_from_type( zone.get_type() ) );

            if( zone.has_options() ) {
                const auto &descriptions = zone.get_options().get_descriptions();

                // NOLINTNEXTLINE(cata-use-named-point-constants)
                mvwprintz( w_zones_options, point( 1, 1 ), c_white, _( "Options" ) );

                int y = 2;
                wattron( w_zones_options, c_white );
                for( const auto &desc : descriptions ) {
                    mvwprintw( w_zones_options, point( 3, y ), desc.first );
                    mvwprintw( w_zones_options, point( 20, y ), desc.second );
                    y++;
                }
                wattroff( w_zones_options, c_white );
            }
        }

        wnoutrefresh( w_zones_options );
    };

    std::optional<tripoint_bub_ms> zone_start;
    std::optional<tripoint_bub_ms> zone_end;
    bool zone_blink = false;
    bool zone_cursor = false;
    shared_ptr_fast<game::draw_callback_t> zone_cb = create_zone_callback(
                zone_start, zone_end, zone_blink, zone_cursor );
    g->add_draw_callback( zone_cb );

    // This lambda returns either absolute coordinates or relative-to-player
    // coordinates, depending on whether personal is false or true respectively.
    // In C++20 we could have the return type depend on the parameter using
    // if constexpr( personal ) but for now it will just return tripoints.
    auto query_position =
    [&]() -> std::optional<std::pair<tripoint_abs_ms, tripoint_abs_ms>> {
        on_out_of_scope invalidate_current_ui( [&]()
        {
            ui.mark_resize();
        } );
        restore_on_out_of_scope show_prev( show );
        restore_on_out_of_scope zone_start_prev( zone_start );
        restore_on_out_of_scope zone_end_prev( zone_end );
        show = false;
        zone_start = std::nullopt;
        zone_end = std::nullopt;
        ui.mark_resize();

        static_popup popup;
        popup.on_top( true );
        popup.message( "%s", _( "Select first point." ) );

        tripoint_bub_ms center = pos + u.view_offset;

        const look_around_result first =
        g->look_around( /*show_window=*/false, center, center, false, true, false );
        if( first.position )
        {
            popup.message( "%s", _( "Select second point." ) );

            const look_around_result second = g->look_around( /*show_window=*/false, center, *first.position,
                    true, true, false );
            if( second.position ) {
                tripoint_abs_ms first_abs =
                here.get_abs(
                    tripoint_bub_ms(
                        std::min( first.position->x(), second.position->x() ),
                        std::min( first.position->y(), second.position->y() ),
                        std::min( first.position->z(), second.position->z() ) ) );
                tripoint_abs_ms second_abs =
                here.get_abs(
                    tripoint_bub_ms(
                        std::max( first.position->x(), second.position->x() ),
                        std::max( first.position->y(), second.position->y() ),
                        std::max( first.position->z(), second.position->z() ) ) );

                return { { first_abs, second_abs } };
            }
        }

        return std::nullopt;
    };

    auto query_personal_position =
    [&]() -> std::optional<std::pair<tripoint_rel_ms, tripoint_rel_ms>> {
        on_out_of_scope invalidate_current_ui( [&]()
        {
            ui.mark_resize();
        } );
        restore_on_out_of_scope show_prev( show );
        restore_on_out_of_scope zone_start_prev( zone_start );
        restore_on_out_of_scope zone_end_prev( zone_end );
        show = false;
        zone_start = std::nullopt;
        zone_end = std::nullopt;
        ui.mark_resize();

        static_popup popup;
        popup.on_top( true );
        popup.message( "%s", _( "Select first point." ) );

        tripoint_bub_ms center = pos + u.view_offset;

        const look_around_result first =
        g->look_around( /*show_window=*/false, center, center, false, true, false );
        if( first.position )
        {
            popup.message( "%s", _( "Select second point." ) );

            const look_around_result second = g->look_around( /*show_window=*/false, center, *first.position,
                    true, true, false );
            if( second.position ) {
                tripoint_rel_ms first_rel(
                    std::min( first.position->x() - pos.x(), second.position->x() - pos.x() ),
                    std::min( first.position->y() - pos.y(), second.position->y() - pos.y() ),
                    std::min( first.position->z() - pos.z(), second.position->z() - pos.z() ) );
                tripoint_rel_ms second_rel(
                    std::max( first.position->x() - pos.x(), second.position->x() - pos.x() ),
                    std::max( first.position->y() - pos.y(), second.position->y() - pos.y() ),
                    std::max( first.position->z() - pos.z(), second.position->z() - pos.z() ) );
                return { { first_rel, second_rel } };
            }
        }

        return std::nullopt;
    };

    ui.on_redraw( [&]( const ui_adaptor & ) {
        if( !show ) {
            return;
        }
        zones_manager_draw_borders( w_zones_border, w_zones_info_border, zone_ui_height, zone_ui_width );
        zones_manager_shortcuts( w_zones_info, zones_faction, show_all_zones, ctxt, zone_ui_width );

        if( zone_cnt == 0 ) {
            werase( w_zones );
            mvwprintz( w_zones, point( 2, 5 ), c_white, _( "No Zones defined." ) );

        } else {
            werase( w_zones );

            calcStartPos( start_index, active_index, max_rows, zone_cnt );

            draw_scrollbar( w_zones_border, active_index, max_rows, zone_cnt, point::south );
            wnoutrefresh( w_zones_border );

            int iNum = 0;

            tripoint_abs_ms player_absolute_pos = u.pos_abs();

            //Display saved zones
            for( auto &i : zones ) {
                if( iNum >= start_index &&
                    iNum < start_index + ( ( max_rows > zone_cnt ) ? zone_cnt : max_rows ) ) {
                    const zone_data &zone = i.get();

                    nc_color colorLine = zone.get_enabled() ? c_white : c_light_gray;

                    if( iNum == active_index ) {
                        mvwprintz( w_zones, point( 0, iNum - start_index ), c_yellow, "%s", ">>" );
                        colorLine = zone.get_enabled() ? c_light_green : c_green;
                    }

                    //Draw Zone name
                    mvwprintz( w_zones, point( 3, iNum - start_index ), colorLine,
                               //~ "P: <Zone Name>" represents a personal zone
                               trim_by_length( ( zone.get_is_personal() ? _( "P: " ) : "" ) + zone.get_name(),
                                               zone_ui_width - 17 ) );

                    tripoint_abs_ms center = zone.get_center_point();

                    //Draw direction + distance
                    mvwprintz( w_zones, point( zone_ui_width - 13, iNum - start_index ), colorLine, "%*d %s",
                               5, static_cast<int>( trig_dist( player_absolute_pos, center ) ),
                               direction_name_short( direction_from( player_absolute_pos,
                                                     center ) ) );

                    openclaw_harness_trace_zone_manager_row( iNum, active_index, zone, player_absolute_pos );

                    //Draw Vehicle Indicator
                    mvwprintz( w_zones, point( zone_ui_width - 4, iNum - start_index ), colorLine,
                               zone.get_is_vehicle() ? "*" : "" );
                }
                iNum++;
            }

            // Display zone options
            zones_manager_options();
        }

        wnoutrefresh( w_zones );
    } );

    const int scroll_rate = zone_cnt > 20 ? 10 : 3;
    bool quit = false;
    bool save = false;
    std::string semantic_native_action;
    // The consumer outlives an input iteration. Keep its expected state in
    // sync with each published frame, including native edits and selection.
    std::string zone_identity;
    faction_id expected_faction;
    bool expected_enabled = false;
    std::optional<int64_t> expected_revision;
    std::map<std::string, std::optional<int64_t>> listed_revisions;
    std::optional<semantic_surface_scope> semantic_scope;
    bool recreate_semantic_scope = false;
    g->set_zones_manager_open( true );
    zone_manager::get_manager().save_zones( "zmgr-temp" );
    while( !quit ) {
        if( recreate_semantic_scope ) {
            semantic_scope.reset();
            recreate_semantic_scope = false;
        }
        if( zone_cnt > 0 ) {
            blink = !blink;
            const zone_data &zone = zones[active_index].get();
            zone_start = here.get_bub( zone.get_start_point() );
            zone_end = here.get_bub( zone.get_end_point() );
            ctxt.set_timeout( get_option<int>( "BLINK_SPEED" ) );
        } else {
            blink = false;
            zone_start = zone_end = std::nullopt;
            ctxt.reset_timeout();
        }

        // Actually accessed from the terrain overlay callback `zone_cb` in the
        // call to `ui_manager::redraw`.
        //NOLINTNEXTLINE(clang-analyzer-deadcode.DeadStores)
        zone_blink = blink;
        g->invalidate_main_ui_adaptor();

        ui_manager::redraw();

        std::string action;
        semantic_native_action.clear();
        if( semantic_surface_manager *manager = active_semantic_surface_manager() ) {
            std::ostringstream rows;
            JsonOut row_json( rows );
            row_json.start_array();
            listed_revisions.clear();
            std::vector<semantic_action_descriptor> semantic_actions = {
                { "zone.close", "", _( "Close Zone Manager" ), true },
                { "zone.create", "", _( "Create zone" ), true },
                { "zone.filter_faction", "", _( "Show zones for faction" ), debug_mode },
                { "zone.show_all", "", _( "Toggle distant zones" ), true }
            };
            for( int index = 0; index < zone_cnt; ++index ) {
                const zone_data &zone = zones[index].get();
                const std::string id = zone.get_identity();
                listed_revisions[id] = zone.get_semantic_revision();
                row_json.start_object();
                row_json.member( "id", id );
                row_json.member( "name", zone.get_name() );
                row_json.member( "type", zone.get_type().str() );
                row_json.member( "faction", zone.get_faction().str() );
                row_json.member( "start", zone.get_start_point().raw() );
                row_json.member( "end", zone.get_end_point().raw() );
                row_json.member( "enabled", zone.get_enabled() );
                row_json.member( "selected", index == active_index );
                row_json.end_object();
                semantic_actions.push_back( { "zone.select", id, zone.get_name(), index != active_index } );
            }
            row_json.end_array();
            zone_identity.clear();
            expected_faction = zones_faction;
            if( zone_cnt > 0 ) {
                const zone_data &active_zone = zones[active_index].get();
                zone_identity = active_zone.get_identity();
                expected_enabled = active_zone.get_enabled();
                expected_revision = active_zone.get_semantic_revision();
                semantic_actions.push_back( { "zone.enable", zone_identity, _( "Enable zone" ), !expected_enabled } );
                semantic_actions.push_back( { "zone.disable", zone_identity, _( "Disable zone" ), expected_enabled } );
                semantic_actions.push_back( { "zone.edit", zone_identity, _( "Edit zone" ), true } );
                semantic_actions.push_back( { "zone.delete", zone_identity, _( "Delete zone" ), true } );
            }
            const std::map<std::string, std::string> semantic_payload = {
                { "zone_id", zone_identity }, { "faction", expected_faction.str() },
                { "faction_role", "display_filter; new zones belong to player faction" },
                { "zones", rows.str() }, { "show_all", show_all_zones ? "true" : "false" },
                { "enabled", zone_cnt > 0 && expected_enabled ? "true" : "false" },
                { "revision", zone_cnt > 0 && expected_revision ? std::to_string( *expected_revision ) : "unknown" }
            };
            if( !semantic_scope ) {
                semantic_scope.emplace( *manager, "zone_manager", _( "Zone Manager" ), semantic_payload,
                semantic_actions, [&]( const semantic_action_request & request ) {
                    const std::map<std::string, std::string> global_actions = {
                        { "zone.close", "QUIT" }, { "zone.create", "ADD_ZONE" },
                        { "zone.filter_faction", "CHANGE_FACTION" }, { "zone.show_all", "SHOW_ALL_ZONES" }
                    };
                    const auto global = global_actions.find( request.action_id );
                    if( global != global_actions.end() ) {
                        if( !request.stable_id.value_or( "" ).empty() ) {
                            return semantic_action_dispatch_result{ false, "invalid_target", "" };
                        }
                        if( request.action_id == "zone.filter_faction" && !debug_mode ) {
                            return semantic_action_dispatch_result{ false, "unavailable", "" };
                        }
                        semantic_native_action = global->second;
                        return semantic_action_dispatch_result{ true, "", "" };
                    }
                    const std::string target = request.stable_id.value_or( "" );
                    const auto listed = listed_revisions.find( target );
                    const auto current = std::find_if( zones.begin(), zones.end(),
                    [&]( const zone_manager::ref_zone_data & entry ) {
                        return entry.get().get_identity() == target;
                    } );
                    if( listed == listed_revisions.end() || current == zones.end() ) {
                        return semantic_action_dispatch_result{ false, "invalid_zone_id", "" };
                    }
                    const zone_data &zone = current->get();
                    if( zone.get_faction() != expected_faction ) {
                        return semantic_action_dispatch_result{ false, "wrong_faction", "" };
                    }
                    if( zone.get_semantic_revision() != listed->second ) {
                        return semantic_action_dispatch_result{ false, "stale_revision", "" };
                    }
                    if( request.action_id == "zone.select" ) {
                        const int selected = std::distance( zones.begin(), current );
                        if( selected == active_index ) {
                            return semantic_action_dispatch_result{ false, "selection_unchanged", "" };
                        }
                        active_index = selected;
                        semantic_native_action = "SEMANTIC_SELECTION";
                        return semantic_action_dispatch_result{ true, "", "" };
                    }
                    if( target != zone_identity ) {
                        return semantic_action_dispatch_result{ false, "zone_not_selected", "" };
                    }
                    if( zone.get_enabled() != expected_enabled ) {
                        return semantic_action_dispatch_result{ false, "stale_enabled_state", "" };
                    }
                    if( request.action_id == "zone.enable" && !expected_enabled ) {
                        semantic_native_action = "ENABLE_ZONE";
                    } else if( request.action_id == "zone.disable" && expected_enabled ) {
                        semantic_native_action = "DISABLE_ZONE";
                    } else if( request.action_id == "zone.edit" ) {
                        semantic_native_action = "CONFIRM";
                    } else if( request.action_id == "zone.delete" ) {
                        semantic_native_action = "REMOVE_ZONE";
                    } else {
                        return semantic_action_dispatch_result{ false, "unavailable", "" };
                    }
                    return semantic_action_dispatch_result{ true, "", "" };
                } );
            } else {
                semantic_scope->publish( semantic_payload, semantic_actions );
            }
        }

        // The actual Zone Manager owner alone consumes a semantic request;
        // accepted actions still traverse its ordinary native branches below.
        const bool initial_add = offer_add;
        if( offer_add ) {
            offer_add = false;
            action = "ADD_ZONE";
        } else if( semantic_scope && semantic_scope->consume_request() &&
                   !semantic_native_action.empty() ) {
            action = semantic_native_action;
        } else {
            action = ctxt.handle_input();
            if( !semantic_native_action.empty() ) {
                action = semantic_native_action;
            }
        }

        if( semantic_scope && ( action == "ADD_ZONE" || action == "ADD_PERSONAL_ZONE" ||
                                action == "CONFIRM" || action == "CHANGE_FACTION" ||
                                ( action == "QUIT" && stuff_changed ) ) ) {
            // Child dialogs can return only to open another child.  The list
            // does not own input again until its native branch has completed.
            active_semantic_surface_manager()->withhold_parent_authority_until_recreated(
                semantic_scope->surface_id() );
            recreate_semantic_scope = true;
        }

        if( action == "ADD_ZONE" ) {
            do { // not a loop, just for quick bailing out if canceled
                const auto maybe_id = mgr.query_type( false, focus );
                if( !maybe_id.has_value() ) {
                    break;
                }

                const zone_type_id &id = maybe_id.value();
                auto options = zone_options::create( id );

                if( !options->query_at_creation() ) {
                    break;
                }

                std::string default_name = options->get_zone_name_suggestion();
                if( default_name.empty() ) {
                    default_name = mgr.get_name_from_type( id );
                }
                const auto maybe_name = mgr.query_name( default_name );
                if( !maybe_name.has_value() ) {
                    break;
                }
                const std::string &name = maybe_name.value();

                const auto position = query_position();
                if( !position ) {
                    break;
                }

                int vehicle_zones_pre = 0;
                for( zone_manager::ref_zone_data zone : get_zones() ) {
                    if( zone.get().get_is_vehicle() ) {
                        vehicle_zones_pre++;
                    }
                }

                mgr.add( name, id, get_player_character().get_faction()->id, false, true,
                         position->first, position->second, options );
                if( id == zone_type_CAMP_STORAGE ) {
                    // Adding a zone may reallocate the manager's vector and
                    // invalidate the cached reference_wrappers.  The Smart
                    // Zone prompt redraws this adaptor before the normal loop
                    // refresh below, so refresh before entering the prompt.
                    zones = get_zones();
                    maybe_offer_basecamp_smart_zoning( position->first, position->second,
                                                       get_player_character().get_faction()->id );
                }

                zones = get_zones();
                active_index = zone_cnt - 1;

                int vehicle_zones_post = 0;
                for( zone_manager::ref_zone_data zone : zones ) {
                    if( zone.get().get_is_vehicle() ) {
                        vehicle_zones_post++;
                    }
                }

                if( vehicle_zones_post == vehicle_zones_pre ) {
                    active_index -= vehicle_zones_post;
                }

                stuff_changed = true;
            } while( false );

            if( initial_add && !stuff_changed ) {
                quit = true;
            }
            blink = false;
        } else if( action == "ADD_PERSONAL_ZONE" ) {
            do { // not a loop, just for quick bailing out if canceled
                const auto maybe_id = mgr.query_type( true );
                if( !maybe_id.has_value() ) {
                    break;
                }

                const zone_type_id &id = maybe_id.value();
                auto options = zone_options::create( id );

                if( !options->query_at_creation() ) {
                    break;
                }

                std::string default_name = options->get_zone_name_suggestion();
                if( default_name.empty() ) {
                    default_name = mgr.get_name_from_type( id );
                }
                const auto maybe_name = mgr.query_name( default_name );
                if( !maybe_name.has_value() ) {
                    break;
                }
                const std::string &name = maybe_name.value();

                const std::optional<std::pair<tripoint_rel_ms, tripoint_rel_ms>> position =
                            query_personal_position();
                if( !position ) {
                    break;
                }

                //add a zone that is relative to the avatar position
                mgr.add( name, id, get_player_character().get_faction()->id, false, true,
                         position->first, position->second, options );
                zones = get_zones();
                active_index = zone_cnt - 1;

                int vehicle_zones = 0;
                for( zone_manager::ref_zone_data zone : zones ) {
                    if( zone.get().get_is_vehicle() ) {
                        vehicle_zones++;
                    }
                }

                active_index -= vehicle_zones;

                stuff_changed = true;
            } while( false );

            blink = false;
        } else if( action == "SHOW_ALL_ZONES" ) {
            show_all_zones = !show_all_zones;
            zones = get_zones();
            active_index = 0;
        } else if( action == "CHANGE_FACTION" ) {
            ui.invalidate_ui();
            std::string facname = zones_faction.str();
            string_input_popup()
            .description( _( "Show zones for faction:" ) )
            .width( 55 )
            .max_length( 256 )
            .edit( facname );
            zones_faction = faction_id( facname );
            zones = get_zones();
            active_index = 0;
        } else if( action == "QUIT" ) {
            if( stuff_changed ) {
                const query_ynq_result res = query_ynq( _( "Save changes?" ) );
                switch( res ) {
                    case query_ynq_result::quit:
                        break;
                    case query_ynq_result::no:
                        save = false;
                        quit = true;
                        break;
                    case query_ynq_result::yes:
                        save = true;
                        quit = true;
                        break;
                }
            } else {
                save = false;
                quit = true;
            }
        } else if( zone_cnt > 0 ) {
            if( navigate_ui_list( action, active_index, scroll_rate, zone_cnt, true ) ) {
                blink = false;
            } else if( action == "REMOVE_ZONE" ) {
                if( active_index < zone_cnt ) {
                    mgr.remove( zones[active_index] );
                    zones = get_zones();
                    active_index--;

                    if( active_index < 0 ) {
                        active_index = 0;
                    }
                }
                blink = false;
                stuff_changed = true;

            } else if( action == "CONFIRM" ) {
                zone_data &zone = zones[active_index].get();

                uilist as_m;
                as_m.text = _( "What do you want to change:" );
                as_m.entries.emplace_back( 1, true, '1', _( "Edit name" ) );
                as_m.entries.emplace_back( 2, true, '2', _( "Edit type" ) );
                as_m.entries.emplace_back( 3, zone.get_options().has_options(), '3',
                                           zone.get_type() == zone_type_LOOT_CUSTOM ? _( "Edit filter" ) : _( "Edit options" ) );
                as_m.entries.emplace_back( 4, !zone.get_is_vehicle(), '4', _( "Edit position" ) );
                as_m.entries.emplace_back( 5, !zone.get_is_vehicle(), '5', _( "Move position" ) );
                as_m.query();

                switch( as_m.ret ) {
                    case 1:
                        if( zone.set_name() ) {
                            stuff_changed = true;
                        }
                        break;
                    case 2:
                        if( zone.set_type() ) {
                            stuff_changed = true;
                        }
                        break;
                    case 3:
                        if( zone.get_options().query() ) {
                            stuff_changed = true;
                        }
                        break;
                    case 4: {
                        if( zone.get_is_personal() ) {
                            const std::optional<std::pair<tripoint_rel_ms, tripoint_rel_ms>> pos = query_personal_position();
                            if( pos && ( u.pos_abs() + pos->first != zone.get_start_point() ||
                                         u.pos_abs() + pos->second != zone.get_end_point() ) ) {
                                zone.set_position( { pos->first, pos->second } );
                                stuff_changed = true;

                            }
                        } else {
                            const std::optional<std::pair<tripoint_abs_ms, tripoint_abs_ms>> pos = query_position();
                            if( pos && ( pos->first != zone.get_start_point() ||
                                         pos->second != zone.get_end_point() ) ) {
                                zone.set_position( { pos->first, pos->second } );
                                stuff_changed = true;
                            }
                        }
                        break;
                    }
                    case 5: {
                        on_out_of_scope invalidate_current_ui( [&]() {
                            ui.mark_resize();
                        } );
                        restore_on_out_of_scope show_prev( show );
                        restore_on_out_of_scope zone_start_prev( zone_start );
                        restore_on_out_of_scope zone_end_prev( zone_end );
                        show = false;
                        zone_start = std::nullopt;
                        zone_end = std::nullopt;
                        ui.mark_resize();
                        static_popup message_pop;
                        message_pop.on_top( true );
                        message_pop.message( "%s", _( "Moving zone." ) );
                        const tripoint_bub_ms zone_local_start_point = here.get_bub( zone.get_start_point() );
                        const tripoint_bub_ms zone_local_end_point = here.get_bub( zone.get_end_point() );
                        // local position of the zone center, used to calculate the u.view_offset,
                        // could center the screen to the position it represents
                        tripoint_bub_ms view_center = here.get_bub( zone.get_center_point() );
                        const look_around_result result_local = g->look_around( false, view_center,
                                                                zone_local_start_point, false, false,
                                                                false, true, zone_local_end_point );
                        if( result_local.position ) {
                            const tripoint_abs_ms new_start_point = here.get_abs( *result_local.position );
                            const tripoint_abs_ms new_end_point = zone.get_end_point() - zone.get_start_point() +
                                                                  new_start_point;
                            if( new_start_point == zone.get_start_point() ) {
                                break; // Nothing changed, don't save
                            }
                            if( zone.get_is_personal() ) {
                                const tripoint_rel_ms new_start_point_rl = new_start_point - u.pos_abs();
                                const tripoint_rel_ms new_end_point_rl = new_end_point - u.pos_abs();
                                zone.set_position( std::make_pair( new_start_point_rl, new_end_point_rl ) );
                            } else {
                                zone.set_position( std::make_pair( new_start_point, new_end_point ) );
                            }
                            if( zone.get_type() == zone_type_CAMP_STORAGE ) {
                                maybe_offer_basecamp_smart_zoning( zone.get_start_point(),
                                                                   zone.get_end_point(),
                                                                   zone.get_faction() );
                            }
                            stuff_changed = true;
                        }
                    }
                    break;
                    default:
                        break;
                }

                blink = false;
            } else if( action == "MOVE_ZONE_DOWN" && zone_cnt > 1 ) {
                if( active_index < zone_cnt - 1 ) {
                    mgr.swap( zones[active_index], zones[active_index + 1] );
                    zones = get_zones();
                    active_index++;
                }
                blink = false;
                stuff_changed = true;

            } else if( action == "MOVE_ZONE_UP" && zone_cnt > 1 ) {
                if( active_index > 0 ) {
                    mgr.swap( zones[active_index], zones[active_index - 1] );
                    zones = get_zones();
                    active_index--;
                }
                blink = false;
                stuff_changed = true;

            } else if( action == "SHOW_ZONE_ON_MAP" ) {
                //show zone position on overmap;
                tripoint_abs_omt player_overmap_position = u.pos_abs_omt();
                tripoint_abs_omt zone_overmap =
                    project_to<coords::omt>( zones[active_index].get().get_center_point() );

                ui::omap::display_zones( player_overmap_position, zone_overmap, active_index );
            } else if( action == "ENABLE_ZONE" ) {
                zones[active_index].get().set_enabled( true );

                stuff_changed = true;

            } else if( action == "DISABLE_ZONE" ) {
                zones[active_index].get().set_enabled( false );

                stuff_changed = true;

            } else if( action == "TOGGLE_ZONE_DISPLAY" ) {
                zones[active_index].get().toggle_display();
                stuff_changed = true;

            } else if( action == "ENABLE_PERSONAL_ZONES" ) {
                bool zones_changed = false;

                for( const auto &i : zones ) {
                    zone_data &zone = i.get();
                    if( zone.get_enabled() ) {
                        continue;
                    }
                    if( zone.get_is_personal() ) {
                        zone.set_enabled( true );
                        zones_changed = true;
                    }
                }

                stuff_changed = zones_changed;
            } else if( action == "DISABLE_PERSONAL_ZONES" ) {
                bool zones_changed = false;

                for( const auto &i : zones ) {
                    zone_data &zone = i.get();
                    if( !zone.get_enabled() ) {
                        continue;
                    }
                    if( zone.get_is_personal() ) {
                        zone.set_enabled( false );
                        zones_changed = true;
                    }
                }

                stuff_changed = zones_changed;
            } else if( action == "ENABLE_VEHICLE_ZONES" ) {
                bool zones_changed = false;

                for( const auto &i : zones ) {
                    zone_data &zone = i.get();
                    if( zone.get_enabled() ) {
                        continue;
                    }
                    if( zone.get_is_vehicle() ) {
                        zone.set_enabled( true );
                        zones_changed = true;
                    }
                }

                stuff_changed = zones_changed;
            } else if( action == "DISABLE_VEHICLE_ZONES" ) {
                bool zones_changed = false;

                for( const auto &i : zones ) {
                    zone_data &zone = i.get();
                    if( !zone.get_enabled() ) {
                        continue;
                    }
                    if( zone.get_is_vehicle() ) {
                        zone.set_enabled( false );
                        zones_changed = true;
                    }
                }

                stuff_changed = zones_changed;
            }
        }
    }
    // The confirmation child may republish its parent while returning.  Release
    // this owner before native teardown so the semantic successor is World.
    semantic_scope.reset();
    g->set_zones_manager_open( false );
    ctxt.reset_timeout();
    zone_cb = nullptr;

    if( stuff_changed ) {
        zone_manager &zones = zone_manager::get_manager();
        if( !save ) {
            zones.load_zones( "zmgr-temp" );
        }

        zones.cache_data();
    }

    u.view_offset = stored_view_offset;
}
