#include "camp_board_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "camp_board.h"
#include "camp_board_model.h"
#include "catacharset.h"
#include "color.h"
#include "cursesdef.h"
#include "input_context.h"
#include "output.h"
#include "point.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"

namespace camp_board
{

board_window::board_window()
{
    for( int i = 1; i <= tab_count; ++i ) {
        keys.register_action( "CAMP_PAGE_" + std::to_string( i ) );
    }
    keys.register_action( "CLICK_AND_DRAG", to_translation( "Press on a control" ) );
    keys.register_action( "UP", to_translation( "Previous row" ) );
    keys.register_action( "DOWN", to_translation( "Next row" ) );
    keys.register_action( "LEFT", to_translation( "Previous worker or tab" ) );
    keys.register_action( "RIGHT", to_translation( "Next worker or tab" ) );
    for( const char *action : {
             "NEXT_TAB", "PREV_TAB", "PAGE_UP", "PAGE_DOWN", "HOME", "END",
             "CONFIRM", "QUIT", "HELP_KEYBINDINGS", "CAMP_FILTER", "INSPECT_NPC",
             "SCROLL_MISSION_INFO_UP", "SCROLL_MISSION_INFO_DOWN", "CAMP_GIVE",
             "CAMP_BULK", "CAMP_ZONE", "COORDINATE", "SELECT", "SCROLL_UP", "SCROLL_DOWN"
         } ) {
        keys.register_action( action );
    }
#if defined(TILES)
    keys.register_action( "CAMP_CAPTURE" );
#endif
}

cursor &board_window::focus()
{
    return tabs[static_cast<int>( page )];
}

const row *board_window::selected() const
{
    return tabs[static_cast<int>( page )].current( data.page( page ) );
}

int board_window::column() const
{
    const auto it = std::find_if( data.staff.begin(),
    data.staff.end(), [this]( const member & person ) {
        return person.id == worker;
    } );
    return it == data.staff.end() ? -1 : std::distance( data.staff.begin(), it );
}

void board_window::change_worker( int delta )
{
    const int count = data.staff.size();
    if( count > 0 ) {
        const int chosen = std::max( 0, column() );
        worker = data.staff[( chosen + delta + count ) % count].id;
        focus().scroll = 0;
    }
}

void board_window::select_tab( tab next )
{
    page = next;
    refresh();
}

bool board_window::select( const std::string &key )
{
    cursor &state = focus();
    const rows &source = data.page( page );
    for( size_t i = 0; i < state.matches.size(); ++i ) {
        if( source[state.matches[i]].key == key ) {
            state.move( source, static_cast<int>( i ) - state.index );
            return true;
        }
    }
    return false;
}

rows board_window::choices( mission_kind kind, bool returning ) const
{
    rows choices = data.choices( kind, returning );
    const cursor &state = tabs[static_cast<int>( home( kind ) )];
    if( !state.filter.empty() ) {
        cursor filtered;
        filtered.filter = state.filter;
        filtered.refresh( choices );
        rows visible;
        for( int index : filtered.matches ) {
            visible.push_back( choices[index] );
        }
        return visible;
    }
    return choices;
}

void board_window::refresh()
{
    cancel_press();
    focus().refresh( data.page( page ) );
    if( column() < 0 && !data.staff.empty() ) {
        worker = data.staff.front().id;
    }
}

std::string board_window::description() const
{
    const row *r = selected();
    if( !r ) {
        return {};
    }
    std::string result = r->detail;
    const int col = column();
    if( r->run == command::duty && col >= 0 && static_cast<size_t>( col ) < r->notes.size() ) {
        const member &person = data.staff[col];
        result = person.name + "  ·  " + person.status + "\n" + r->notes[col] + "\n" + result;
    }
    return result;
}

// Keep one modal window while browsing. Recreating it on every key
// invalidates the game HUD, which can create items while it redraws.
void board_window::show()
{
    if( !ui ) {
        ui.emplace( ui_adaptor::disable_uis_below{} );
        ui->on_screen_resize( [this]( ui_adaptor & a ) {
            resize();
            a.position_from_window( win );
        } );
        ui->on_redraw( [this]( const ui_adaptor & ) {
            draw();
        } );
        ui->mark_resize();
    }
    ui_manager::redraw();
}

// Some terminals send only a click. If we also saw the button go down,
// require the same control and the same worker on release. A blank hit
// consumes the release after a resize, keyboard input or a new listing.
void board_window::cancel_press()
{
    if( pressed ) {
        pressed = hit{};
    }
}

std::string board_window::pointer_action( const std::string &event,
        const std::optional<point> &pos )
{
    if( event == "SCROLL_UP" || event == "SCROLL_DOWN" ) {
        cancel_press();
        const bool panel = pos && pos->x >= info.x && pos->y >= info.y && pos->y < bottom;
        return event == "SCROLL_UP" ? ( panel ? "SCROLL_MISSION_INFO_UP" : "UP" ) :
               ( panel ? "SCROLL_MISSION_INFO_DOWN" : "DOWN" );
    }
    const auto target = std::find_if( targets.begin(), targets.end(), [&]( const hit & h ) {
        return pos && pos->y == h.start.y && pos->x >= h.start.x && pos->x < h.start.x + h.width;
    } );
    if( event == "CLICK_AND_DRAG" ) {
        pressed = target != targets.end() ? *target : hit{};
        return {};
    }
    const std::optional<hit> down = std::exchange( pressed, std::nullopt );
    if( target == targets.end() || ( down && ( down->action != target->action ||
                                     down->key != target->key || down->worker != target->worker ) ) ) {
        return {};
    }
    const bool same = !target->worker.is_valid() || target->worker == worker;
    if( !same ) {
        worker = target->worker;
        focus().scroll = 0;
    }
    if( target->action == "ROW" ) {
        if( same && selected() && selected()->key == target->key ) {
            return selected()->enabled ? "CONFIRM" : "";
        }
        select( target->key );
        return {};
    }
    return target->action == "COLUMN" ? "" : target->action;
}

void board_window::hide()
{
    ui.reset();
}

void board_window::resize()
{
    cancel_press();
    w = std::min( TERMX, 148 );
    h = std::min( TERMY, 50 );
    win = catacurses::newwin( h, w, point( ( TERMX - w ) / 2, ( TERMY - h ) / 2 ) );
    targets.clear();
}

void board_window::text( point pos, int width, nc_color color, const std::string &value ) const
{
    if( pos.x >= 0 && pos.y >= 0 && pos.y < h && pos.x < w && width > 0 ) {
        trim_and_print( win, pos, std::min( width, w - pos.x ), color, "%s", value );
    }
}

void board_window::bar( point pos, int width, nc_color color ) const
{
    if( width > 0 ) {
        text( pos, width, color, std::string( width, ' ' ) );
    }
}

void board_window::rule( point pos, int width ) const
{
    if( pos.y >= 0 && pos.y < h && width > 0 ) {
        mvwhline( win, pos, c_dark_gray, LINE_OXOX, width );
    }
}

void board_window::box( point pos, int width, int height, const std::string &heading ) const
{
    if( width < 4 || height < 2 ) {
        return;
    }
    draw_custom_border( win, 1, 1, 1, 1, 1, 1, 1, 1, c_dark_gray, pos, height, width );
    text( pos + point( 2, 0 ), width - 4, c_light_cyan, " " + heading + " " );
}

void board_window::header()
{
    const std::string mode = data.radio ? _( "BY RADIO" ) : _( "BULLETIN BOARD" );
    const int right = w - 3 - utf8_width( mode );
    text( point( 2, 1 ), 5, c_yellow, "[ # ]" );
    text( point( 9, 1 ), right - 10, c_white, data.name );
    text( point( right, 1 ), w - right - 1, data.radio ? c_yellow : c_light_gray, mode );
    rule( point( 1, 2 ), w - 2 );
    std::array<std::string, tab_count> labels;
    int total = 0;
    for( int i = 0; i < tab_count; ++i ) {
        const std::string id = "CAMP_PAGE_" + std::to_string( i + 1 );
        labels[i] = keys.get_desc( id, 1 ) + " " + title( static_cast<tab>( i ) );
        total += utf8_width( labels[i] ) + 2;
    }
    const int per_line = total <= w - 2 ? tab_count : w >= 62 ? 4 : 3;
    int y = 3;
    for( int start = 0; start < tab_count; start += per_line, ++y ) {
        const int count = std::min( per_line, tab_count - start );
        int needed = 0;
        for( int i = start; i < start + count; ++i ) {
            needed += utf8_width( labels[i] ) + 1;
        }
        int x = 1;
        for( int i = start; i < start + count; ++i ) {
            const int len = utf8_width( labels[i] );
            const int width = i == start + count - 1 ? w - x - 1 :
                              needed > w - 2 ? ( w - 2 ) / count :
                              len + 1 + ( w - 2 - needed ) / count;
            const bool active = i == static_cast<int>( page );
            const nc_color color = active ? c_black_cyan : c_light_gray;
            if( active ) {
                bar( point( x, y ), width, color );
            }
            const int padding = std::max( 0, ( width - len ) / 2 );
            text( point( x + padding, y ), width - padding, color, labels[i] );
            targets.push_back( { point( x, y ), width, "CAMP_PAGE_" + std::to_string( i + 1 ), {}, {} } );
            x += width;
        }
    }
    rule( point( 1, y ), w - 2 );
    top = y + 1;
    if( !focus().filter.empty() ) {
        text( point( 3, top ), w - 6, c_yellow, string_format( _( "Filter • %s" ), focus().filter ) );
        ++top;
    }
    bottom = h - 4;
}

void board_window::footer()
{
    const row *r = selected();
    rule( point( 1, bottom ), w - 2 );
    // Reserve Back before optional hints, even with long translated bindings.
    const std::string exit = keys.get_desc( "QUIT", 1 ) + " " + _( "Back" );
    const int end = std::max( 1, w - 2 - utf8_width( exit ) );
    text( point( end, h - 2 ), w - end - 1, c_yellow, exit );
    targets.push_back( { point( end, h - 2 ), w - end - 1, "QUIT", {}, {} } );
    point hint_pos( 2, h - 2 );
    int limit = end;
    const auto hint = [&]( const std::string & action, const std::string & label ) {
        const std::string key = keys.get_desc( action, 1 );
        const int width = utf8_width( key ) + 1 + utf8_width( label );
        if( hint_pos.x + width >= limit ) {
            return;
        }
        text( hint_pos, width, hint_pos.y == h - 2 ? c_yellow : c_light_cyan, key );
        text( hint_pos + point( utf8_width( key ) + 1, 0 ), width, c_light_gray, label );
        targets.push_back( { hint_pos, width, action, {}, {} } );
        hint_pos.x += width + ( w >= 105 ? 4 : 2 );
    };
    if( fits() && r && r->enabled ) {
        hint( "CONFIRM", r->run == command::duty ? _( "Edit" ) : _( "Open" ) );
    }
    if( fits() && r && page == tab::stores && data.can_edit_zone( *r ) ) {
        hint( "CAMP_ZONE", _( "Zone" ) );
    }
    hint( "NEXT_TAB", _( "Tab" ) );
    hint( "CAMP_FILTER", _( "Filter" ) );
    if( fits() && r ) {
        hint( "INSPECT_NPC", _( "Inspect" ) );
    }
    hint( "HELP_KEYBINDINGS", _( "Help" ) );
    hint_pos = point( 2, h - 3 );
    limit = w - 14;
    if( fits() && r && r->run == command::duty && data.edit_duties ) {
        if( data.can_edit_zone( *r ) ) {
            hint( "CAMP_ZONE", _( "Zone" ) );
        }
        if( r->enabled ) {
            hint( "CAMP_BULK", _( "Bulk edit" ) );
        }
        if( data.staff.size() > 1 ) {
            hint( "LEFT", _( "Previous worker" ) );
            hint( "RIGHT", _( "Next worker" ) );
        }
    } else if( fits() && r && r->can_give ) {
        hint( "CAMP_GIVE", _( "Give to use" ) );
    } else if( page == tab::overview ) {
        std::string context = string_format( _( "Food • %d days of rations at rest" ), data.food_days );
        if( data.alarm ) {
            context = _( "Patrol alarm  •  " ) + context;
        }
        text( hint_pos, w - 17, c_light_gray, context );
    } else if( fits() && r ) {
        hint( "SCROLL_MISSION_INFO_UP", _( "Scroll up" ) );
        hint( "SCROLL_MISSION_INFO_DOWN", _( "Scroll down" ) );
    }
    if( r ) {
        const std::string pos = string_format( "%d / %d", focus().index + 1, focus().matches.size() );
        text( point( w - 2 - utf8_width( pos ), h - 3 ), 14, c_light_cyan, pos );
    }
}

void board_window::picture( point pos, int width, int height ) const
{
    // Decorative only. Remove it before sacrificing actionable rows.
    static const std::array<std::string, 12> art = {{
            "             .--.                  \\ | /",
            "       .-.__/    '-.__     (       - O -",
            "          +        )               / | \\",
            "    ^     |       (     __               ^",
            R"(   /|\   /|\     [ ]   /  \______    ^  /|\)",
            R"(  //|\\ / | \  __|_|__/____\_____\  /|\//|\\)",
            R"( / /| \\  |   /______/| [] |  [] | //|\\ |)",
            "    |     |   | []  | | __ |     |   |   |",
            " ___|_____|___|_____|_|_||_|_____|___|___|___",
            "   .    .      .      /    \\      .      .",
            " ~~~  ~~~~~  ~~~~~~  |======| ~~~   ~~~~~ ~~~",
            " ~  ~~~   ~~~~  ~~~  |======|  ~~~~   ~~~~  ~"
        }
    };
    if( width < 46 || height < static_cast<int>( art.size() ) ) {
        return;
    }
    pos.x += ( width - 46 ) / 2;
    pos.y += ( height - art.size() ) / 2;
    for( size_t line = 0; line < art.size(); ++line ) {
        for( size_t col = 0; col < art[line].size(); ++col ) {
            const char ch = art[line][col];
            if( ch == ' ' ) {
                continue;
            }
            nc_color color = c_light_gray;
            if( line < 3 ) {
                color = col >= 32 ? c_yellow : c_light_blue;
            } else if( line >= 10 ) {
                color = col >= 21 && col <= 28 ? c_brown : c_cyan;
            } else if( line >= 8 ) {
                color = c_brown;
            } else if( col < 8 || col >= 35 ) {
                color = c_green;
            } else if( ch == '[' || ch == ']' ) {
                color = c_yellow;
            } else if( line < 6 ) {
                color = c_light_blue;
            }
            mvwputch( win, pos + point( col, line ), color, ch );
        }
    }
}

void board_window::overview()
{
    const rows &source = data.page( page );
    const cursor &state = focus();
    const int ht = bottom - top;
    int alerts = 0;
    for( int idx : state.matches ) {
        alerts += source[idx].run != command::progress;
    }
    const int jobs = static_cast<int>( state.matches.size() ) - alerts;
    // Share unused space before scrolling either panel. At 80x24 the
    // extra line can keep both builders in sight below three alerts.
    const int for_alerts = std::clamp( alerts + 2, 4, ht - 7 );
    const int for_jobs = std::clamp( ht - 6 - jobs, 4, ht - 7 );
    const int upper = std::clamp( ht / 2, std::min( for_alerts, for_jobs ),
                                  std::max( for_alerts, for_jobs ) );
    const bool art = upper >= 12 && w >= 100;
    const int left = art ? std::min( w - 50, w * 56 / 100 ) : w - 4;
    const int all_alerts = std::count_if( source.begin(), source.end(), []( const row & option ) {
        return option.run != command::progress;
    } );
    box( point( 2, top ), left, upper, alerts == all_alerts ?
         string_format( _( "Needs attention  /  %d" ), alerts ) :
         string_format( _( "Needs attention  /  %1$d of %2$d" ), alerts, all_alerts ) );
    if( art ) {
        picture( point( 3 + left, top ), w - left - 5, upper );
    }
    const int stride = upper >= 11 && alerts ? std::clamp( ( upper - 2 ) / alerts, 1, 3 ) : 1;
    const int slots = std::max( 1, ( upper - 2 ) / stride );
    const int first = state.index < alerts ? std::max( 0, state.index - slots + 1 ) : 0;
    if( alerts == 0 ) {
        text( point( 5, top + 2 ), left - 6, c_light_green,
              state.filter.empty() ? _( "Nothing pending." ) : _( "No matching alerts." ) );
    }
    for( int i = first; i < std::min( first + slots, alerts ); ++i ) {
        const row &r = source[state.matches[i]];
        const int split = ( left - 8 ) / 2;
        const bool stacked = stride > 1 && ( utf8_width( r.label ) > split ||
                                             utf8_width( r.status ) > left - split - 8 );
        // Long, saved failure reasons can use the blank line above their
        // row. Keep the extra line clickable, inside that same row's slot.
        const bool wrap = stacked && stride == 3 && utf8_width( r.status ) > left - 6;
        const int y = top + 1 + ( i - first ) * stride + ( stride == 3 && !wrap ? 1 : 0 );
        const bool active = state.index == i;
        if( active ) {
            bar( point( 3, y ), left - 2, h_white );
        }
        text( point( 4, y ), 2, active ? h_yellow : r.priority ? c_light_green : c_yellow,
              r.priority ? "+" : "!" );
        text( point( 6, y ), stacked ? left - 6 : split, active ? h_white : c_white, r.label );
        if( stacked ) {
            const auto lines = wrap ? foldstring( r.status, left - 6 ) :
                               std::vector<std::string> { r.status };
            const int count = std::min<int>( lines.size(), stride - 1 );
            for( int line = 0; line < count; ++line ) {
                const int line_y = y + 1 + line;
                text( point( 6, line_y ), left - 6, active ? c_light_cyan : c_light_gray,
                      lines[line] + ( line + 1 == count && static_cast<int>( lines.size() ) > count ? "…" : "" ) );
                targets.push_back( { point( 3, line_y ), left - 2, "ROW", r.key, {} } );
            }
        } else {
            text( point( 7 + split, y ), left - split - 8, active ? h_white : c_light_gray, r.status );
        }
        text( point( left - 1, y ), 1, active ? h_white : c_light_cyan, ">" );
        targets.push_back( { point( 3, y ), left - 2, "ROW", r.key, {} } );
    }

    const int mid = top + upper;
    const std::array<std::pair<std::string, std::string>, 4> metrics = {{
            { _( "Assigned" ), std::to_string( data.staff.size() ) },
            { _( "On site" ), std::to_string( data.on_site ) },
            { _( "Patrol plan" ), data.patrol },
            { _( "Food" ), string_format( _( "%d kcal" ), data.kcal ) }
        }
    };
    const int unit = ( w - 4 ) / 4;
    for( int i = 0; i < 4; ++i ) {
        const int x = 3 + i * unit;
        const int value_width = std::min( unit - 2, utf8_width( metrics[i].second ) );
        const std::string label = i == 2 && unit < 26 ? _( "Plan" ) : metrics[i].first;
        text( point( x, mid + 1 ), unit - value_width - 3, c_light_gray, label );
        text( point( x + unit - value_width - 2, mid + 1 ), value_width,
              i == 1 ? c_light_green : c_white, metrics[i].second );
    }
    const int low = mid + 3;
    box( point( 2, low ), w - 4, bottom - low, string_format( _( "In progress  /  %d" ), jobs ) );
    const int task = 4 + w / 3;
    const int eta = w - std::max( 21, w / 4 );
    const int room = std::max( 1, bottom - low - 3 );
    if( !jobs ) {
        text( point( 5, low + 1 ), w - 10, c_light_gray, _( "No work in progress." ) );
    } else {
        text( point( 5, low + 1 ), task - 6, c_cyan, _( "Worker" ) );
        text( point( task, low + 1 ), eta - task - 1, c_cyan, _( "Task" ) );
        text( point( eta, low + 1 ), w - eta - 4, c_cyan, _( "Return" ) );
        const int start = std::max( alerts, state.index - room + 1 );
        for( int i = start; i < std::min( alerts + jobs, start + room ); ++i ) {
            const int y = low + 2 + i - start;
            const row &r = source[state.matches[i]];
            const bool active = state.index == i;
            if( active ) {
                bar( point( 3, y ), w - 6, h_white );
            }
            text( point( 5, y ), task - 6, active ? h_white : c_white, r.label );
            text( point( task, y ), eta - task - 1, active ? h_white : c_light_gray, r.group );
            const int width = w - eta - 4;
            const bool compact = !r.secondary.empty() && utf8_width( r.status ) > width;
            text( point( eta, y ), width, active ? h_white : c_light_cyan,
                  compact ? r.secondary : r.status );
            targets.push_back( { point( 3, y ), w - 6, "ROW", r.key, {} } );
        }
    }
    page_size = state.index < alerts ? slots : room;
}

void board_window::details( point pos, int width, int height )
{
    const row *r = selected();
    info = pos;
    if( !r || width < 9 || height < 3 ) {
        return;
    }
    const int room = height - 2;
    // A material or placement variant can be the last word of a long title.
    const bool wrap_title = utf8_width( r->label ) > width - 6;
    const std::string heading = wrap_title ? colorize( r->label, c_light_cyan ) + "\n\n" : "";
    const auto lines = foldstring( heading + description(), width - 5 );
    int &offset = focus().scroll;
    offset = std::clamp( offset, 0, std::max( 0, static_cast<int>( lines.size() ) - room ) );
    box( pos, width, height, wrap_title ? _( "Details" ) : r->label );
    int i = 0;
    for( ; i < room && i + offset < static_cast<int>( lines.size() ); ++i ) {
        nc_color color = c_light_gray;
        print_colored_text( win, pos + point( 2, 1 + i ), color, c_light_gray,
                            lines[i + offset] );
    }
    if( offset > 0 ) {
        const point arrow = pos + point( width - 2, 1 );
        text( arrow, 1, c_light_cyan, "^" );
        targets.push_back( { arrow, 1, "SCROLL_MISSION_INFO_UP", {}, {} } );
    }
    if( i + offset < static_cast<int>( lines.size() ) ) {
        const point arrow = pos + point( width - 2, height - 2 );
        text( arrow, 1, c_light_cyan, "v" );
        targets.push_back( { arrow, 1, "SCROLL_MISSION_INFO_DOWN", {}, {} } );
    }
}

void board_window::list()
{
    const int height = bottom - top;
    const bool stacked = w < 75;
    const int width = stacked ? w - 4 : ( w - 4 ) * 54 / 100;
    const int room = stacked ? height / 2 : height;
    const rows &source = data.page( page );
    const cursor &state = focus();
    const int count = state.matches.size();
    page_size = std::max( 1, room - 1 );
    if( !count ) {
        text( point( 3, top + 1 ), w - 6, c_light_gray, state.filter.empty() ?
              _( "No entries here." ) : _( "No matches.  Clear the filter to show all." ) );
        return;
    }

    // Reserve room for group captions as we walk back from the selection.
    int first = state.index;
    int space = room - 2;
    while( first > 0 ) {
        const int cost = 1 + ( source[state.matches[first - 1]].group !=
                               source[state.matches[first]].group );
        if( cost > space ) {
            break;
        }
        space -= cost;
        --first;
    }
    int y = top;
    for( int i = first; i < count && y < top + room; ++i ) {
        const row &r = source[state.matches[i]];
        if( i == first || source[state.matches[i - 1]].group != r.group ) {
            if( y + 1 >= top + room ) {
                break;
            }
            text( point( 3, y++ ), width - 2, c_light_cyan, r.group );
        }
        const bool active = state.index == i;
        if( active ) {
            bar( point( 2, y ), width, h_white );
        }
        const std::string mark = !r.enabled ? "-" : r.priority ? "+" : active ? ">" : " ";
        const int right = std::min( width * 2 / 5, utf8_width( r.status ) );
        text( point( 3, y ), 1, active ? h_yellow : r.priority ? c_light_green : c_light_gray, mark );
        const int skill = width - right > 40 && !r.secondary.empty() ?
                          std::min( ( width - right ) / 2, utf8_width( r.secondary ) + 2 ) : 0;
        const nc_color normal = r.mission.id.id == Camp_Abandon ? c_light_red :
                                r.priority ? c_light_green : c_white;
        text( point( 5, y ), width - right - skill - 5, active ? h_white : !r.enabled ? c_light_gray :
              normal, r.label );
        if( skill ) {
            text( point( 1 + width - right - skill, y ), skill - 1, active ? h_white : c_light_cyan,
                  r.secondary );
        }
        text( point( 1 + width - right, y ), right, active ? h_white : c_light_gray, r.status );
        targets.push_back( { point( 2, y++ ), width, "ROW", r.key, {} } );
    }
    if( stacked ) {
        details( point( 2, top + room ), width, height - room );
    } else {
        details( point( 3 + width, top ), w - 5 - width, height );
    }
}

void board_window::grid()
{
    const rows &source = data.page( page );
    const cursor &state = focus();
    if( state.matches.empty() ) {
        list();
        return;
    }
    const int height = bottom - top;
    // Leave the selected worker, priority and the first work or zone
    // problem visible together on a standard 24-line terminal.
    const int room = std::max( 1, std::min( height - 8, static_cast<int>( state.matches.size() ) ) );
    const int left = std::min( w / 2, 29 );
    const int count = data.staff.size();
    const int visible = std::max( 1, std::min( ( w - left - 3 ) / 12, count ) );
    const int stride = std::min( 25, ( w - left - 3 ) / visible );
    const int col = column();
    const int begin = std::max( 0, col - visible + 1 );
    text( point( 3, top ), left - 4, c_light_cyan, _( "Duty" ) );
    if( !count ) {
        text( point( left, top ), w - left - 2, c_light_gray, _( "No one stationed here" ) );
    }
    for( int j = begin; j < std::min( count, begin + visible ); ++j ) {
        const int x = left + ( j - begin ) * stride;
        text( point( x, top ), stride - 1, j == col ? c_yellow : c_light_gray, data.staff[j].name );
        targets.push_back( { point( x, top ), stride, "COLUMN", {}, data.staff[j].id } );
    }
    if( begin > 0 ) {
        const point arrow( left - 2, top );
        text( arrow, 1, c_light_cyan, "<" );
        targets.push_back( { arrow, 1, "COLUMN", {}, data.staff[begin - 1].id } );
    }
    if( begin + visible < count ) {
        const point arrow( w - 3, top );
        text( arrow, 1, c_light_cyan, ">" );
        targets.push_back( { arrow, 1, "COLUMN", {}, data.staff[begin + visible].id } );
    }
    rule( point( 2, top + 1 ), w - 4 );
    const int first = std::max( 0, state.index - room + 1 );
    page_size = room;
    for( int i = first; i < std::min<int>( state.matches.size(), first + room ); ++i ) {
        const row &r = source[state.matches[i]];
        const int y = top + 2 + i - first;
        const bool active = i == state.index;
        if( active ) {
            bar( point( 2, y ), w - 4, h_white );
        }
        text( point( 3, y ), 1, active ? h_yellow : c_yellow, r.priority ? "!" : active ? ">" : " " );
        text( point( 5, y ), left - 6, active ? h_white : c_white, r.label );
        targets.push_back( { point( 2, y ), left - 2, "ROW", r.key, {} } );
        for( int j = begin; j < std::min( count, begin + visible ); ++j ) {
            if( static_cast<size_t>( j ) >= r.values.size() ) {
                break;
            }
            const int x = left + ( j - begin ) * stride;
            const bool cell = active && j == col;
            const std::string number = !r.values[j] ? "-" : *r.values[j] == 0 ? _( "Off" ) :
                                       std::to_string( *r.values[j] );
            if( cell ) {
                bar( point( x, y ), stride - 1, c_black_cyan );
            }
            text( point( x, y ), stride - 1, cell ? c_black_cyan : active ? h_white :
                  r.values[j].value_or( 0 ) ? c_light_green : c_light_gray, number );
            targets.push_back( { point( x, y ), stride, "ROW", r.key, data.staff[j].id } );
        }
    }
    details( point( 2, top + room + 2 ), w - 4, height - room - 2 );
}

void board_window::draw()
{
    targets.clear();
    info = point( w, h );
    werase( win );
    draw_border( win, c_dark_gray );
    header();
    if( !fits() ) {
        text( point( 2, top ), w - 4, c_yellow, _( "Enlarge the window to view the board." ) );
    } else if( page == tab::overview ) {
        overview();
    } else if( page == tab::duties ) {
        grid();
    } else {
        list();
    }
    footer();
    wnoutrefresh( win );
}

} // namespace camp_board
