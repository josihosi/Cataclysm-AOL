#include "camp_board.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "avatar.h"
#include "basecamp.h"
#include "camp_board_model.h"
#include "camp_board_view.h"
#include "camp_radio.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "clzones.h"
#include "game.h"
#include "map.h"
#include "npc.h"
#include "output.h"
#include "overmapbuffer.h"
#include "semantic_surface.h"
#include "string_formatter.h"
#include "string_input_popup.h"
#include "translations.h"
#include "uilist.h"

namespace camp_board
{

namespace
{
struct board_session {
    const access &entry;
    board_window screen;
};
board_session *active_board = nullptr;

struct shortcut {
    std::string action;
    std::string flag;
    std::string label;
    mission_kind kind;
    bool returning;
};

std::vector<shortcut> shortcuts()
{
    return {
        { "camp.distribute_food", "distribute_food", _( "Distribute camp food" ), Camp_Distribute_Food, false },
        { "camp.start_looting_sorting", "looting_sorting", _( "Start camp looting and sorting" ), Camp_Menial, false },
        { "camp.edit_locker_policy", "locker_policy", _( "Edit camp locker policy" ), Camp_Locker_Policy, false },
        { "camp.open_job_assignment", "job_assignment", _( "Assign camp worker job priorities" ), Camp_Assign_Jobs, false },
        { "camp.start_survey_expansion", "survey_expansion", _( "Start expansion survey" ), Camp_Survey_Expansion, false },
        { "camp.return_survey_expansion", "survey_expansion_return", _( "Recover expansion surveyor" ), Camp_Survey_Expansion, true },
        { "camp.start_gather_materials", "gather_materials", _( "Gather materials" ), Camp_Gather_Materials, false },
        { "camp.return_gather_materials", "gather_materials_return", _( "Recover materials gatherer" ), Camp_Gather_Materials, true },
        { "camp.return_crafting", "crafting_return", _( "Finish camp crafting" ), Camp_Crafting, true }
    };
}

struct selection {
    std::string action;
    std::string target;
};

} // namespace

// The native selector is the only board input owner. A semantic choice names
// an advertised row or an existing shortcut, never an index into a new list.
static selection input( const access &entry, basecamp &camp, board_window &screen )
{
    semantic_surface_manager *manager = active_semantic_surface_manager();
    if( !manager ) {
        return { screen.keys.handle_input(), {} };
    }
    const content &view = screen.data;
    const std::string id = entry.center.to_string();
    const row *chosen = screen.selected();
    const std::string key = chosen ? chosen->key : "";
    std::map<std::string, std::string> payload = {
        { "camp_id", id }, { "camp_name", view.name }, { "faction", entry.owner.str() },
        { "radio", view.radio ? "true" : "false" }, { "page", title( screen.page ) },
        { "selected", key }, { "filter", screen.focus().filter },
        { "detail", screen.description() }, { "scroll", std::to_string( screen.focus().scroll ) },
        { "food_kcal", std::to_string( view.kcal ) },
        { "food_days_no_exercise", std::to_string( view.food_days ) },
        { "locker_policy_enabled_slots", std::to_string( camp.get_locker_policy().enabled_count() ) },
        { "locker_zone_defined", camp.has_locker_zone() ? "true" : "false" },
        { "patrol_zone_defined", camp.has_patrol_zone() ? "true" : "false" }
    };
    selection result;
    std::vector<semantic_action_descriptor> actions;
    std::map<std::pair<std::string, std::string>, std::string> bindings;
    const auto bind = [&]( const std::string & name, const std::string & target,
    const std::string & label, bool enabled, const std::string & native ) {
        actions.push_back( { name, target, label, enabled } );
        if( enabled ) {
            bindings.emplace( std::make_pair( name, target ), native );
        }
    };
    for( const shortcut &link : shortcuts() ) {
        const bool available = screen.fits() && !screen.choices( link.kind, link.returning ).empty();
        payload[link.flag + "_available"] = available ? "true" : "false";
        if( link.kind == Camp_Distribute_Food || link.kind == Camp_Menial ) {
            payload[link.flag + "_unavailable_reason"] = available ? "" :
                    link.kind == Camp_Menial ?
                    _( "The visible camp board currently does not offer looting and sorting." ) :
                    _( "The visible camp board currently does not offer food distribution." );
        }
        if( !entry.radio || !local_only( link.kind ) ) {
            bind( link.action, id, link.label, available, link.action );
        }
    }
    bind( "camp.close", "", _( "Close Base Missions" ), true, "QUIT" );
    for( int i = 0; i < tab_count; ++i ) {
        const std::string number = std::to_string( i + 1 );
        bind( "camp.tab", number, title( static_cast<tab>( i ) ), true, "CAMP_PAGE_" + number );
    }
    for( int index : screen.focus().matches ) {
        const row &r = view.page( screen.page )[index];
        bind( "camp.select", r.key, r.label + "  " + r.status, true, "ROW_SELECT" );
    }
    if( screen.page == tab::duties ) {
        for( const member &person : view.staff ) {
            bind( "camp.worker", std::to_string( person.id.get_value() ), person.name, true, "COLUMN" );
        }
        if( screen.fits() && view.edit_duties && chosen && chosen->run == command::duty ) {
            bind( "camp.bulk", key, _( "Bulk edit" ), true, "CAMP_BULK" );
        }
    }
    if( screen.fits() && chosen ) {
        if( view.can_edit_zone( *chosen ) ) {
            bind( "camp.zone", key, _( "Zone Manager" ), true, "CAMP_ZONE" );
        }
        bind( "camp.confirm", key, chosen->label, chosen->enabled, "CONFIRM" );
        bind( "camp.inspect", key, _( "Inspect" ), true, "INSPECT_NPC" );
        if( !entry.radio && chosen->run == command::person ) {
            bind( "camp.give", key, _( "Give to use" ), chosen->can_give, "CAMP_GIVE" );
        }
    }
    bind( "camp.filter", "", _( "Filter" ), true, "CAMP_FILTER" );
    bind( "camp.page_down", "", _( "Page down" ), true, "PAGE_DOWN" );
    bind( "camp.page_up", "", _( "Page up" ), true, "PAGE_UP" );
    bind( "camp.scroll_down", "", _( "Scroll details down" ), true, "SCROLL_MISSION_INFO_DOWN" );
    bind( "camp.scroll_up", "", _( "Scroll details up" ), true, "SCROLL_MISSION_INFO_UP" );
#if defined(TILES)
    bind( "camp.screenshot", "", _( "Save screenshot" ), true, "CAMP_CAPTURE" );
#endif
    semantic_surface_scope owner( *manager, "basecamp_mission_selector", _( "Base Missions" ),
    payload, actions, [&]( const semantic_action_request & request ) {
        const std::string target = request.stable_id.value_or( "" );
        auto it = bindings.find( { request.action_id, target } );
        if( it == bindings.end() || !result.action.empty() ) {
            return semantic_action_dispatch_result{ false, "invalid_target", "" };
        }
        if( entry.resolve() != &camp ) {
            return semantic_action_dispatch_result{ false, "stale_camp", "" };
        }
        result = { it->second, target };
        return semantic_action_dispatch_result{ true, "", "" };
    } );
    while( result.action.empty() && manager->has_pending_request() ) {
        owner.consume_request();
    }
    if( result.action.empty() ) {
        const std::string native = screen.keys.handle_input();
        if( result.action.empty() ) {
            result.action = native;
        }
    }
    manager->withhold_parent_authority_until_recreated( owner.surface_id() );
    return result;
}

static bool navigate( board_window &screen, const selection &choice )
{
    const std::string &action = choice.action;
    const rows &source = screen.data.page( screen.page );
    cursor &state = screen.focus();
    if( action.compare( 0, 10, "CAMP_PAGE_" ) == 0 ) {
        screen.select_tab( static_cast<tab>( action.back() - '1' ) );
    } else if( action == "ROW_SELECT" ) {
        screen.select( choice.target );
    } else if( action == "COLUMN" ) {
        for( const member &person : screen.data.staff ) {
            if( choice.target == std::to_string( person.id.get_value() ) ) {
                screen.worker = person.id;
                state.scroll = 0;
            }
        }
    } else if( action == "NEXT_TAB" || action == "PREV_TAB" || action == "LEFT" || action == "RIGHT" ) {
        const int offset = action == "PREV_TAB" || action == "LEFT" ? -1 : 1;
        if( screen.page == tab::duties && ( action == "LEFT" || action == "RIGHT" ) ) {
            screen.change_worker( offset );
        } else {
            const int page = static_cast<int>( screen.page );
            screen.select_tab( static_cast<tab>( ( page + tab_count + offset ) % tab_count ) );
        }
    } else if( action == "UP" || action == "DOWN" ) {
        state.move( source, action == "UP" ? -1 : 1 );
    } else if( action == "HOME" || action == "END" || action == "PAGE_UP" || action == "PAGE_DOWN" ) {
        const int last = std::max( 0, static_cast<int>( state.matches.size() ) - 1 );
        const int index = action == "HOME" ? 0 : action == "END" ? last :
                          action == "PAGE_UP" ? std::max( 0, state.index - screen.page_size ) :
                          std::min( last, state.index + screen.page_size );
        state.move( source, index - state.index );
    } else if( action == "SCROLL_MISSION_INFO_UP" || action == "SCROLL_MISSION_INFO_DOWN" ) {
        state.scroll = std::max( 0, state.scroll + ( action == "SCROLL_MISSION_INFO_UP" ? -1 : 1 ) );
    } else if( action == "CAMP_FILTER" ) {
        string_input_popup filter;
        filter.title( _( "Filter board" ) ).text( state.filter ).width( 40 ).query();
        if( !filter.canceled() ) {
            state.filter = filter.text();
            screen.refresh();
        }
#if defined(TILES)
    } else if( action == "CAMP_CAPTURE" ) {
        g->take_screenshot();
#endif
    } else {
        return false;
    }
    return true;
}

static bool choose_shortcut( board_window &screen, const std::string &name )
{
    for( const shortcut &link : shortcuts() ) {
        if( link.action != name ) {
            continue;
        }
        const rows candidates = screen.choices( link.kind, link.returning );
        if( candidates.empty() ) {
            return false;
        }
        int index = 0;
        if( candidates.size() > 1 ) {
            uilist menu;
            menu.title = link.label;
            menu.desc_enabled = true;
            for( const row &option : candidates ) {
                menu.addentry_desc( index++, true, MENU_AUTOASSIGN,
                                    option.label + "  " + option.status, option.detail );
            }
            menu.query();
            index = menu.ret;
            if( index < 0 || static_cast<size_t>( index ) >= candidates.size() ) {
                return false;
            }
        }
        screen.select_tab( home( link.kind ) );
        return screen.select( candidates[index].key );
    }
    return false;
}

static void dispatch( const access &entry, basecamp &camp, const content &live, const row &r,
                      character_id worker, const std::string &action )
{
    if( action == "INSPECT_NPC" ) {
        const character_id who = r.run == command::duty ? worker : r.person;
        const npc_ptr person = who.is_valid() ? overmap_buffer.find_npc( who ) : nullptr;
        if( !entry.radio && person && ( r.run == command::person || r.run == command::duty ) ) {
            person->disp_info();
        } else {
            popup( "%s\n\n%s", r.label, r.detail );
        }
        return;
    }
    if( action == "CAMP_ZONE" ) {
        if( !entry.radio && live.can_edit_zone( r ) ) {
            edit_zones( r.zone );
        }
        return;
    }
    if( !r.enabled ) {
        return;
    }
    if( ( action == "CAMP_BULK" && r.run != command::duty ) ||
        ( action == "CAMP_GIVE" && !r.can_give ) ) {
        return;
    }
    if( r.run == command::mission ) {
        if( !entry.radio || !local_only( r.mission.id.id ) ) {
            camp.handle_mission( r.mission );
        }
        return;
    }
    if( r.run == command::progress || r.run == command::facility ) {
        popup( "%s\n\n%s", r.label, r.detail );
        return;
    }
    if( entry.radio ) {
        return;
    }
    switch( r.run ) {
        case command::person:
            person_actions( entry, r, live.station, live.edit_duties, action == "CAMP_GIVE" );
            break;
        case command::duty:
            if( live.edit_duties ) {
                edit_duty( entry, live, r, worker, action == "CAMP_BULK" );
            }
            break;
        case command::review:
            camp.camp_request_ui( r.request_id );
            break;
        case command::rename:
            camp.query_new_name();
            break;
        case command::install_radio:
            camp_radio::offer_installation( entry );
            break;
        case command::map_positions:
            camp_radio::manage_positions( entry );
            break;
        case command::zone:
            edit_zones( r.zone );
            break;
        case command::inventory:
            show_stock( camp );
            break;
        case command::mission:
        case command::facility:
        case command::coverage:
        case command::progress:
            break;
    }
}

bool may_commit( const basecamp *expected )
{
    if( !active_board ) {
        return true;
    }
    const access &entry = active_board->entry;
    basecamp *camp = entry.resolve();
    if( !camp || ( expected && camp != expected ) || entry.radio != camp->accessed_by_radio() ) {
        return false;
    }
    const row *chosen = active_board->screen.selected();
    return chosen && ( chosen->run != command::mission || !chosen->mission.ret ||
                       current_return( *camp, *chosen ) );
}

bool may_select_leader( const npc &candidate )
{
    return !active_board || ( may_commit() && !candidate.is_dead() &&
                              g->get_follower_list().count( candidate.getID() ) &&
                              overmap_buffer.find_npc( candidate.getID() ).get() == &candidate );
}

std::optional<tripoint_abs_ms> examined_board( const tripoint_abs_omt &site )
{
    return active_board && active_board->entry.center == site ? active_board->entry.board :
           std::nullopt;
}

void edit_zones( const zone_type_id &focus )
{
    if( active_board ) {
        active_board->screen.hide();
    }
    zone_manager_ui::display_zone_manager( focus );
}

bool open( basecamp &camp, npc *contact, bool radio, std::optional<tripoint_abs_ms> board )
{
    if( active_board ) {
        popup( _( "The camp board is already open." ) );
        return false;
    }
    const access entry{ camp.camp_omt_pos(), camp.get_owner(), get_avatar().getID(),
                        contact ? contact->getID() : character_id(), radio,
                        contact != nullptr &&contact->assigned_camp.has_value(), board };
    if( entry.resolve() != &camp ) {
        popup( _( "You can no longer reach this camp." ) );
        return false;
    }
    const bool previous = camp.accessed_by_radio();
    board_session session{ entry, {} };
    board_window &screen = session.screen;
    active_board = &session;
    on_out_of_scope close( [&]() {
        active_board = nullptr;
        // Abandonment can destroy the camp while the native dialog is open.
        if( basecamp *remaining = at_center( entry.center ) ) {
            if( radio ) {
                remaining->unload_camp_map();
            }
            remaining->set_by_radio( previous );
        }
    } );
    camp.set_by_radio( radio );

    screen.data = read( camp );
    screen.refresh();
    while( basecamp *current = entry.resolve() ) {
        screen.show();
        selection choice = input( entry, *current, screen );
        std::string &action = choice.action;
        if( action == "CLICK_AND_DRAG" || action == "SELECT" ||
            action == "SCROLL_UP" || action == "SCROLL_DOWN" ) {
            action = screen.pointer_action( action, screen.keys.get_coordinates_text( screen.win ) );
            if( action == "HELP_KEYBINDINGS" ) {
                screen.keys.display_menu();
            }
        } else {
            screen.cancel_press();
        }
        if( action == "QUIT" ) {
            break;
        }
        if( navigate( screen, choice ) ) {
            continue;
        }
        if( !screen.fits() ) {
            continue;
        }
        if( action.compare( 0, 5, "camp." ) == 0 ) {
            if( !choose_shortcut( screen, action ) ) {
                continue;
            }
            action = "CONFIRM";
        }
        if( action != "CONFIRM" && action != "INSPECT_NPC" && action != "CAMP_ZONE" &&
            action != "CAMP_BULK" && action != "CAMP_GIVE" ) {
            continue;
        }
        const row *selected = screen.selected();
        if( !selected || ( !selected->enabled && action == "CONFIRM" ) ) {
            continue;
        }
        if( selected->run == command::coverage && action == "CONFIRM" ) {
            const std::string key = "duty:" + selected->duty.str();
            if( selected->person.is_valid() ) {
                screen.worker = selected->person;
            }
            screen.select_tab( tab::duties );
            if( !screen.select( key ) ) {
                screen.focus().filter.clear();
                screen.refresh();
                screen.select( key );
            }
            continue;
        }
        current = entry.resolve();
        if( !current ) {
            break;
        }
        // A remote picker can still be cancelled. Keep its inventory and
        // plots on the inspection map until a worker actually departs.
        bool borrowed = false;
        if( radio && action == "CONFIRM" && selected->run == command::mission &&
            !selected->mission.ret ) {
            const mission_kind kind = selected->mission.id.id;
            if( kind == Camp_Crafting || kind == Camp_Upgrade || kind == Camp_OM_Fortifications ||
                kind == Camp_Plow || kind == Camp_Plant || kind == Camp_Harvest || kind == Camp_Menial ) {
                borrowed = current->begin_camp_inspection();
            }
        }
        const content live = read( *current );
        const row *target = live.find( screen.page, selected->key );
        if( target && target->run == selected->run && target->enabled == selected->enabled ) {
            // A change of player or ownership can invalidate the whole view.
            if( action == "CONFIRM" && target->run == command::mission &&
                ( target->mission.id.id == Camp_Determine_Leadership || target->mission.id.id == Camp_Abandon ) ) {
                screen.hide();
            }
            dispatch( entry, *current, live, *target, screen.worker, action );
        } else {
            popup( _( "This listing has changed." ) );
        }
        current = entry.resolve();
        if( !current ) {
            break;
        }
        if( borrowed ) {
            current->unload_camp_map();
        }
        current->set_by_radio( radio );
        screen.data = read( *current );
        screen.refresh();
    }
    return true;
}

} // namespace camp_board
