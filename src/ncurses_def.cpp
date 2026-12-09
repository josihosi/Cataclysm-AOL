#if !(defined(TILES))
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wold-style-cast"

// input.h must be include *before* the ncurses header. The latter has some macro
// defines that clash with the constants defined in input.h (e.g. KEY_UP).
#include "input.h"
#include "point.h"
#include "translations.h"
#include "cata_imgui.h"
#if defined(SDL_SOUND)
#include "sound_backend.h"
#endif

// ncurses can define some functions as macros, but we need those identifiers
// to be unchanged by the preprocessor, as we use them as function names.
#define NCURSES_NOMACROS
#if !defined(__APPLE__)
#define NCURSES_WIDECHAR 1
#endif
#if defined(__CYGWIN__)
#include <ncurses/curses.h>
#else
#include <curses.h>
#endif

#include <cstddef>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <iosfwd>
#include <memory>
#include <limits>
#include <stdexcept>
#include <string>

#include "cached_options.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "color.h"
#include "cursesdef.h"
#include "game_constants.h"
#include "game_ui.h"
#include "output.h"
#include "semantic_surface.h"
#include "perf.h"
#include "ui_manager.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <langinfo.h>
#include <sys/select.h>
#include <unistd.h>
#endif

#if defined(SDL_SOUND)
#include "sdlsound.h"
#endif

std::unique_ptr<cataimgui::client> imclient;

namespace
{
#if !defined(_WIN32)

class semantic_wake_source
{
    public:
        int fd() {
            const char *const descriptor = std::getenv( "OPENCLAW_HARNESS_SEMANTIC_WAKE_READ_FD" );
            const std::string requested_descriptor = descriptor == nullptr ? "" : descriptor;
            if( requested_descriptor == descriptor_ ) {
                return fd_;
            }
            fd_ = -1;
            descriptor_ = requested_descriptor;
            if( descriptor_.empty() ) {
                return -1;
            }
            char *end = nullptr;
            errno = 0;
            const long parsed = std::strtol( descriptor_.c_str(), &end, 10 );
            if( errno != 0 || end == descriptor_.c_str() || *end != '\0' || parsed < 0 ||
                parsed > std::numeric_limits<int>::max() ) {
                return -1;
            }
            fd_ = static_cast<int>( parsed );
            const int flags = fcntl( fd_, F_GETFL );
            if( flags < 0 || fcntl( fd_, F_SETFL, flags | O_NONBLOCK ) != 0 ) {
                fd_ = -1;
            }
            return fd_;
        }

        bool drain() const {
            char buffer[64];
            // Bound each drain so a stream of inert wakes cannot postpone a
            // native input timeout indefinitely. A wake carries no action.
            const ssize_t count = read( fd_, buffer, sizeof( buffer ) );
            if( count > 0 ) {
                return true;
            }
            if( count == 0 ) {
                throw std::runtime_error( "semantic wake pipe closed" );
            }
            if( errno == EINTR ) {
                return false;
            }
#if EAGAIN != EWOULDBLOCK
            if( errno == EAGAIN || errno == EWOULDBLOCK ) {
#else
            if( errno == EAGAIN ) {
#endif
                return false;
            }
            throw std::runtime_error( std::string( "semantic wake read failed: " ) +
                                      std::strerror( errno ) );
        }

    private:
        int fd_ = -1;
        std::string descriptor_;
};

semantic_wake_source &active_semantic_wake_source()
{
    static semantic_wake_source source;
    return source;
}

#endif

enum class curses_wait_result {
    use_curses_input,
    input_ready,
    semantic_wake,
    retry,
    timed_out,
};

curses_wait_result wait_for_curses_input_or_semantic_wake( const int timeout_ms )
{
#if defined(_WIN32)
    // The broker creates the per-run event before launching this child.  It
    // carries no game input and wakes only durable semantic-request polling.
    static const auto wake_handle = []() {
        const char *name = std::getenv( "OPENCLAW_HARNESS_SEMANTIC_WAKE_EVENT" );
        if( name == nullptr || std::strncmp( name, "Local\\caol-semantic-wake-", 25 ) != 0 ) {
            return static_cast<HANDLE>( nullptr );
        }
        return OpenEventA( SYNCHRONIZE, FALSE, name );
    }
    ();
    if( wake_handle == nullptr ) {
        return curses_wait_result::use_curses_input;
    }
    // A detached ConPTY child can have redirected/invalid standard handles.
    // Ncurses owns its own console streams; the wait observes this console's
    // input buffer explicitly rather than assuming stdin is a console HANDLE.
    static const HANDLE console_input = CreateFileW( L"CONIN$", GENERIC_READ,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                        OPEN_EXISTING, 0, nullptr );
    if( console_input == INVALID_HANDLE_VALUE ) {
        throw std::runtime_error( "native terminal console input handle unavailable" );
    }
    // Lowest ready index wins. As on POSIX, service an already-ready native
    // key before another inert wake; the native path still polls requests.
    const HANDLE handles[] = { console_input, wake_handle };
    const DWORD timeout = timeout_ms < 0 ? INFINITE : static_cast<DWORD>( timeout_ms );
    const DWORD result = WaitForMultipleObjects( 2, handles, FALSE, timeout );
    if( result == WAIT_OBJECT_0 + 1 ) {
        return curses_wait_result::semantic_wake;
    }
    if( result == WAIT_TIMEOUT ) {
        return curses_wait_result::timed_out;
    }
    if( result != WAIT_OBJECT_0 ) {
        throw std::runtime_error( "native terminal input/wake wait failed" );
    }
    return curses_wait_result::input_ready;
#else
    semantic_wake_source &wake_source = active_semantic_wake_source();
    const int wake_fd = wake_source.fd();
    if( wake_fd < 0 ) {
        return curses_wait_result::use_curses_input;
    }

    fd_set readable;
    FD_ZERO( &readable );
    FD_SET( STDIN_FILENO, &readable );
    FD_SET( wake_fd, &readable );
    timeval timeout;
    timeval *timeout_pointer = nullptr;
    if( timeout_ms >= 0 ) {
        timeout.tv_sec = timeout_ms / 1000;
        timeout.tv_usec = ( timeout_ms % 1000 ) * 1000;
        timeout_pointer = &timeout;
    }
    const int select_nfds = ( STDIN_FILENO > wake_fd ? STDIN_FILENO : wake_fd ) + 1;
    errno = 0;
    const int selected = select( select_nfds, &readable, nullptr, nullptr, timeout_pointer );
    if( selected == 0 ) {
        return curses_wait_result::timed_out;
    }
    if( selected < 0 ) {
        if( errno == EINTR ) {
            return curses_wait_result::retry;
        }
        throw std::runtime_error( std::string( "native input/wake select failed: " ) +
                                  std::strerror( errno ) );
    }
    // Do not let a busy wake writer starve a physical key. The native input
    // path also polls durable semantic requests before returning its event.
    if( FD_ISSET( STDIN_FILENO, &readable ) ) {
        return curses_wait_result::input_ready;
    }
    return wake_source.drain() ? curses_wait_result::semantic_wake : curses_wait_result::retry;
#endif
}
} // namespace

static void curses_check_result( const int result, const int expected, const char *const /*name*/ )
{
    if( result != expected ) {
        // TODO: debug message
    }
}

int get_window_width()
{
    return TERMX;
}

int get_window_height()
{
    return TERMY;
}

catacurses::window catacurses::newwin( const int nlines, const int ncols, const point &begin )
{
    // TODO: check for errors
    ::WINDOW *const w = ::newwin( nlines, ncols, begin.y, begin.x );
    return catacurses::window( std::shared_ptr<void>( w, []( void *const w ) {
        ::curses_check_result( ::delwin( static_cast<::WINDOW *>( w ) ), OK, "delwin" );
    } ) );
}

void catacurses::wnoutrefresh( const window &win )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wnoutrefresh( win.get<::WINDOW>() ), OK, "wnoutrefresh" );
}

void catacurses::wrefresh( const window &win )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wrefresh( win.get<::WINDOW>() ), OK, "wrefresh" );
}

void catacurses::werase( const window &win )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::werase( win.get<::WINDOW>() ), OK, "werase" );
}

int catacurses::getmaxx( const window &win )
{
    if( !win ) {
        return 0;
    }
    return ::getmaxx( win.get<::WINDOW>() );
}

int catacurses::getmaxy( const window &win )
{
    if( !win ) {
        return 0;
    }
    return ::getmaxy( win.get<::WINDOW>() );
}

int catacurses::getbegx( const window &win )
{
    if( !win ) {
        return 0;
    }
    return ::getbegx( win.get<::WINDOW>() );
}

int catacurses::getbegy( const window &win )
{
    if( !win ) {
        return 0;
    }
    return ::getbegy( win.get<::WINDOW>() );
}

int catacurses::getcurx( const window &win )
{
    if( !win ) {
        return 0;
    }
    return ::getcurx( win.get<::WINDOW>() );
}

int catacurses::getcury( const window &win )
{
    if( !win ) {
        return 0;
    }
    return ::getcury( win.get<::WINDOW>() );
}

void catacurses::wattroff( const window &win, const nc_color attrs )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wattroff( win.get<::WINDOW>(), attrs.to_int() ), OK, "wattroff" );
}

void catacurses::wattron( const window &win, const nc_color &attrs )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wattron( win.get<::WINDOW>(), attrs.to_int() ), OK, "wattron" );
}

void catacurses::wmove( const window &win, const point &p )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wmove( win.get<::WINDOW>(), p.y, p.x ), OK, "wmove" );
}

void catacurses::mvwprintw( const window &win, const point &p, const std::string &text )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::mvwprintw( win.get<::WINDOW>(), p.y, p.x, "%s", text.c_str() ),
                         OK, "mvwprintw" );
}

void catacurses::wprintw( const window &win, const std::string &text )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wprintw( win.get<::WINDOW>(), "%s", text.c_str() ),
                         OK, "wprintw" );
}

void catacurses::refresh()
{
    curses_check_result( ::refresh(), OK, "refresh" );
}

void refresh_display()
{
#if defined(SDL_SOUND)
    sound_backend::poll();
#endif
    catacurses::doupdate();
}

void drain_renderer_recovery()
{
}

void refresh_mouse_config()
{
}

void catacurses::doupdate()
{
    curses_check_result( ::doupdate(), OK, "doupdate" );
}

void catacurses::clear()
{
    curses_check_result( ::clear(), OK, "clear" );
}

void catacurses::erase()
{
    curses_check_result( ::erase(), OK, "erase" );
}

void catacurses::endwin()
{
    ui_manager::reset();
    curses_check_result( ::endwin(), OK, "endwin" );
}

void catacurses::wborder( const window &win, const chtype ls, const chtype rs, const chtype ts,
                          const chtype bs, const chtype tl, const chtype tr, const chtype bl, const chtype br )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wborder( win.get<::WINDOW>(), ls, rs, ts, bs, tl, tr, bl, br ), OK,
                         "wborder" );
}

void catacurses::mvwhline( const window &win, const point &p, const chtype ch, const int n )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::mvwhline( win.get<::WINDOW>(), p.y, p.x, ch, n ), OK,
                         "mvwhline" );
}

void catacurses::mvwvline( const window &win, const point &p, const chtype ch, const int n )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::mvwvline( win.get<::WINDOW>(), p.y, p.x, ch, n ), OK,
                         "mvwvline" );
}

void catacurses::mvwaddch( const window &win, const point &p, const chtype ch )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::mvwaddch( win.get<::WINDOW>(), p.y, p.x, ch ), OK, "mvwaddch" );
}

void catacurses::waddch( const window &win, const chtype ch )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::waddch( win.get<::WINDOW>(), ch ), OK, "waddch" );
}

void catacurses::wredrawln( const window &win, const int beg_line, const int num_lines )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wredrawln( win.get<::WINDOW>(), beg_line, num_lines ), OK,
                         "wredrawln" );
}

void catacurses::wclear( const window &win )
{
    if( !win ) {
        return;
    }
    curses_check_result( ::wclear( win.get<::WINDOW>() ), OK, "wclear" );
}

void catacurses::curs_set( const int visibility )
{
    curses_check_result( ::curs_set( visibility ), OK, "curs_set" );
}

// As long as these assertions hold, we can just case base_color into short and
// forward the result to ncurses init_pair. Otherwise we would have to translate them.
static_assert( catacurses::black == COLOR_BLACK,
               "black must have the same value as COLOR_BLACK (from ncurses)" );
static_assert( catacurses::red == COLOR_RED,
               "red must have the same value as COLOR_RED (from ncurses)" );
static_assert( catacurses::green == COLOR_GREEN,
               "green must have the same value as COLOR_GREEN (from ncurses)" );
static_assert( catacurses::yellow == COLOR_YELLOW,
               "yellow must have the same value as COLOR_YELLOW (from ncurses)" );
static_assert( catacurses::blue == COLOR_BLUE,
               "blue must have the same value as COLOR_BLUE (from ncurses)" );
static_assert( catacurses::magenta == COLOR_MAGENTA,
               "magenta must have the same value as COLOR_MAGENTA (from ncurses)" );
static_assert( catacurses::cyan == COLOR_CYAN,
               "cyan must have the same value as COLOR_CYAN (from ncurses)" );
static_assert( catacurses::white == COLOR_WHITE,
               "base_color::white must have the same value as COLOR_WHITE (from ncurses)" );

void catacurses::init_pair( const short pair, const base_color f, const base_color b )
{
    if( imclient ) {
        imclient->upload_color_pair( pair, static_cast<int>( f ), static_cast<int>( b ) );
    }
    curses_check_result( ::init_pair( pair, static_cast<short>( f ), static_cast<short>( b ) ),
                         OK, "init_pair" );
}

catacurses::window catacurses::stdscr;
#if !defined(USE_PDCURSES)
catacurses::window catacurses::newscr;
#endif

void catacurses::resizeterm()
{
#if !defined(USE_PDCURSES)
    const point new_size( ::getmaxx( stdscr.get<::WINDOW>() ), ::getmaxy( stdscr.get<::WINDOW>() ) );
    if( ::is_term_resized( new_size.x, new_size.y ) )
#endif
    {
        game_ui::init_ui();
        ui_manager::screen_resized();
        catacurses::doupdate();
    }
}

// init_interface is defined in another cpp file, depending on build type:
// wincurse.cpp for Windows builds without SDL and sdltiles.cpp for SDL builds.
void catacurses::init_interface()
{
    // ::endwin will free the pointer returned by ::initscr
    stdscr = window( std::shared_ptr<void>( ::initscr(), []( void *const ) { } ) );
    if( !stdscr ) {
        throw std::runtime_error( "initscr failed" );
    }
#if !defined(USE_PDCURSES)
    newscr = window( std::shared_ptr<void>( ::newscr, []( void *const ) { } ) );
    if( !newscr ) {
        throw std::runtime_error( "null newscr" );
    }
#endif
    // our curses wrapper does not support changing this behavior, ncurses must
    // behave exactly like the wrapper, therefore:
    noecho();  // Don't echo keypresses
    cbreak();  // C-style breaks (e.g. ^C to SIGINT)
    keypad( stdscr.get<::WINDOW>(), true ); // Numpad is numbers
#if !defined(USE_PDCURSES)
    set_escdelay( 10 ); // Make Escape actually responsive
#endif
    // TODO: error checking
    start_color();
    imclient = std::make_unique<cataimgui::client>();
    init_colors();
#if !defined(__CYGWIN__)
    // ncurses mouse registration
    mouseinterval( 0 );
    mousemask( ALL_MOUSE_EVENTS | REPORT_MOUSE_POSITION, nullptr );
    // Sometimes the TERM variable is not set properly and mousemask won't turn on mouse pointer events.
    // The below line tries to force the mouse pointer events to be turned on anyway. ImTui misbehaves without them.
    printf( "\033[?1003h\n" );
#endif

#if defined(SDL_SOUND)
    initSDLAudioOnly();
    init_sound();
    if( sound_init_success ) {
        load_soundset();
    }
#endif
}

bool catacurses::supports_256_colors()
{
    return COLORS >= 256;
}

void input_manager::pump_events()
{
    if( test_mode ) {
        return;
    }

    // Handle all events, but ignore any keypress
    int key = ERR;
    bool resize = false;
    const int prev_timeout = input_timeout;
    set_timeout( 0 );
    do {
        key = getch();
        if( key == KEY_RESIZE ) {
            resize = true;
        }
    } while( key != ERR );
    set_timeout( prev_timeout );
    if( resize ) {
        catacurses::resizeterm();
    }

    previously_pressed_key = 0;
}

// there isn't a portable way to get raw key code on curses,
// ignoring preferred keyboard mode
input_event input_manager::get_input_event( const keyboard_mode /*preferred_keyboard_mode*/ )
{
    if( test_mode ) {
        // input should be skipped in caller's code
        throw std::runtime_error( "input_manager::get_input_event called in test mode" );
    }

    int key = ERR;
    input_event rval;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds( input_timeout < 0 ? 0 : input_timeout );
    bool first_wait = true;
    while( true ) {
        previously_pressed_key = 0;
        // flush any output
        catacurses::doupdate();
        // Inert wakes and interrupted waits share this one native timeout
        // budget; restarting the full timeout on each retry can starve idle UI.
        const auto now = std::chrono::steady_clock::now();
        const bool expired = !first_wait && input_timeout >= 0 && now >= deadline;
        int remaining = input_timeout;
        if( input_timeout > 0 && !expired ) {
            const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
                                          deadline - now ).count();
            remaining = milliseconds > 0 ? static_cast<int>( milliseconds ) : 1;
        }
        first_wait = false;
        const curses_wait_result wait_result = expired ? curses_wait_result::timed_out :
                                               wait_for_curses_input_or_semantic_wake( remaining );
        if( wait_result == curses_wait_result::retry ) {
            continue;
        }
        if( wait_result == curses_wait_result::semantic_wake ) {
            bool request_polled = poll_active_semantic_surface_request();
            // The request file is durable before the harness writes the wake
            // byte, but a freshly opened stream can still observe its former
            // extent.  A wake never authorizes a blocking getch(): retry the
            // same transport observation once, then resume select if it was
            // only an inert/malformed record.
            if( !request_polled ) {
                request_polled = poll_active_semantic_surface_request();
            }
            if( request_polled ) {
                return input_event();
            }
            continue;
        }
        if( wait_result == curses_wait_result::timed_out ) {
            key = ERR;
        } else if( wait_result == curses_wait_result::input_ready ) {
            // A PTY can report stdin readable without a curses character.
            // Probe it non-blockingly so that false readiness cannot hide the
            // semantic wake source behind a second blocking getch().
            const int previous_timeout = input_timeout;
            set_timeout( 0 );
            key = getch();
            set_timeout( previous_timeout );
        } else {
            key = getch();
        }
        const bool request_polled = poll_active_semantic_surface_request();
        if( request_polled ) {
            return input_event();
        }
        if( key != ERR ) {
            int newch;
            // Clear the buffer of characters that match the one we're going to act on.
            const int prev_timeout = input_timeout;
            set_timeout( 0 );
            do {
                newch = wgetch( stdscr );
            } while( newch != ERR && newch == key );
            set_timeout( prev_timeout );
            // If we read a different character than the one we're going to act on, re-queue it.
            if( newch != ERR && newch != key ) {
                ungetch( newch );
            }
        }
        rval = input_event();
        if( key == ERR ) {
            if( input_timeout > 0 ) {
                rval.type = input_event_t::timeout;
            } else {
                rval.type = input_event_t::error;
            }
            // ncurses mouse handling
        } else if( key == KEY_RESIZE ) {
            catacurses::resizeterm();
        } else if( key == KEY_MOUSE ) {
            MEVENT event;
            if( getmouse( &event ) == OK ) {
                rval.type = input_event_t::mouse;
                rval.mouse_pos = point( event.x, event.y );
                if( event.bstate & BUTTON1_CLICKED || event.bstate & BUTTON1_RELEASED ) {
                    rval.add_input( MouseInput::LeftButtonReleased );
                } else if( event.bstate & BUTTON1_PRESSED ) {
                    rval.add_input( MouseInput::LeftButtonPressed );
                } else if( event.bstate & BUTTON3_CLICKED || event.bstate & BUTTON3_RELEASED ) {
                    rval.add_input( MouseInput::RightButtonReleased );
                    // If curses version is prepared for a 5-button mouse, enable mousewheel
#if defined(BUTTON5_PRESSED)
                } else if( event.bstate & BUTTON4_PRESSED ) {
                    rval.add_input( MouseInput::ScrollWheelUp );
                } else if( event.bstate & BUTTON5_PRESSED ) {
                    rval.add_input( MouseInput::ScrollWheelDown );
#endif
                } else {
                    rval.add_input( MouseInput::Move );
                    if( input_timeout > 0 ) {
                        // Mouse movement seems to clear ncurses timeout
                        set_timeout( input_timeout );
                    }
                }
            } else {
                rval.type = input_event_t::error;
            }
        } else {
            if( key == 127 ) { // == Unicode DELETE
                previously_pressed_key = KEY_BACKSPACE;
                return input_event( KEY_BACKSPACE, input_event_t::keyboard_char );
            }
            rval.type = input_event_t::keyboard_char;
            rval.text.append( 1, static_cast<char>( key ) );
            // Read the UTF-8 sequence (if any)
            if( key < 127 ) {
                // Single byte sequence
            } else if( 194 <= key && key <= 223 ) {
                rval.text.append( 1, static_cast<char>( getch() ) );
            } else if( 224 <= key && key <= 239 ) {
                rval.text.append( 1, static_cast<char>( getch() ) );
                rval.text.append( 1, static_cast<char>( getch() ) );
            } else if( 240 <= key && key <= 244 ) {
                rval.text.append( 1, static_cast<char>( getch() ) );
                rval.text.append( 1, static_cast<char>( getch() ) );
                rval.text.append( 1, static_cast<char>( getch() ) );
            } else {
                // Other control character, etc. - no text at all, return an event
                // without the text property
                previously_pressed_key = key;
                input_event tmp_event( key, input_event_t::keyboard_char );
                imclient->process_input( &tmp_event );
                return tmp_event;
            }
            // Now we have loaded an UTF-8 sequence (possibly several bytes)
            // but we should only return *one* key, so return the code point of it.
            const uint32_t cp = UTF8_getch( rval.text );
            if( cp == UNKNOWN_UNICODE ) {
                // Invalid UTF-8 sequence, this should never happen, what now?
                // Maybe return any error instead?
                previously_pressed_key = key;
                return input_event( key, input_event_t::keyboard_char );
            }
            previously_pressed_key = cp;
            // for compatibility only add the first byte, not the code point
            // as it would  conflict with the special keys defined by ncurses
            rval.add_input( key );
        }
        imclient->process_input( &rval );
        if( key != KEY_RESIZE ) {
            return rval;
        }
    }
}

void input_manager::set_timeout( const int delay )
{
    timeout( delay );
    // Use this to determine when curses should return a input_event_t::timeout event.
    input_timeout = delay;
}

nc_color nc_color::from_color_pair_index( const int index )
{
    return nc_color( COLOR_PAIR( index ), index );
}

int nc_color::to_color_pair_index() const
{
    return ( attribute_value & 0x03fe0000 ) >> 17;
}

nc_color nc_color::bold() const
{
    return nc_color( attribute_value | A_BOLD, index );
}

bool nc_color::is_bold() const
{
    return attribute_value & A_BOLD;
}

nc_color nc_color::blink() const
{
    return nc_color( attribute_value | A_BLINK, index );
}

bool nc_color::is_blink() const
{
    return attribute_value & A_BLINK;
}

void ensure_term_size(); // NOLINT(cata-static-declarations,misc-use-internal-linkage)
void check_encoding(); // NOLINT(cata-static-declarations,misc-use-internal-linkage)

void ensure_term_size()
{
    // do not use ui_adaptor here to avoid re-entry
    const int minHeight = EVEN_MINIMUM_TERM_HEIGHT;
    const int minWidth = EVEN_MINIMUM_TERM_WIDTH;

    while( TERMY < minHeight || TERMX < minWidth ) {
        catacurses::erase();
        if( TERMY < minHeight && TERMX < minWidth ) {
            fold_and_print( catacurses::stdscr, point::zero, TERMX, c_white,
                            _( "Whoa!  Your terminal is tiny!  This game requires a minimum terminal size of "
                               "%dx%d to work properly.  %dx%d just won't do.  Maybe a smaller font would help?" ),
                            minWidth, minHeight, TERMX, TERMY );
        } else if( TERMX < minWidth ) {
            fold_and_print( catacurses::stdscr, point::zero, TERMX, c_white,
                            _( "Oh!  Hey, look at that.  Your terminal is just a little too narrow.  This game "
                               "requires a minimum terminal size of %dx%d to function.  It just won't work "
                               "with only %dx%d.  Can you stretch it out sideways a bit?" ),
                            minWidth, minHeight, TERMX, TERMY );
        } else {
            fold_and_print( catacurses::stdscr, point::zero, TERMX, c_white,
                            _( "Woah, woah, we're just a little short on space here.  The game requires a "
                               "minimum terminal size of %dx%d to run.  %dx%d isn't quite enough!  Can you "
                               "make the terminal just a smidgen taller?" ),
                            minWidth, minHeight, TERMX, TERMY );
        }
        catacurses::refresh();
        // do not use input_manager or input_context here to avoid re-entry
        getch();
        TERMY = getmaxy( catacurses::stdscr );
        TERMX = getmaxx( catacurses::stdscr );
    }
}

// NOLINTNEXTLINE(cata-static-declarations)
void check_encoding()
{
    // Check whether LC_CTYPE supports the UTF-8 encoding
    // and show a warning if it doesn't
#if defined(_WIN32)
    if( CP_UTF8 != GetConsoleOutputCP() ) {
#else
    if( std::strcmp( nl_langinfo( CODESET ), "UTF-8" ) != 0 ) {
#endif
        // do not use ui_adaptor here to avoid re-entry
        int key = ERR;
        do {
            const char *unicode_error_msg =
                _( "You don't seem to have a valid Unicode locale.  You may see some weird "
                   "characters (e.g. empty boxes or question marks).  You have been warned." );
            catacurses::erase();
            const int maxx = getmaxx( catacurses::stdscr );
            fold_and_print( catacurses::stdscr, point::zero, maxx, c_white, unicode_error_msg );
            catacurses::refresh();
            // do not use input_manager or input_context here to avoid re-entry
            key = getch();
        } while( key == KEY_RESIZE || key == KEY_MOUSE );
    }
}

// NOLINTNEXTLINE(cata-use-string_view): signature mirrors sdltiles/wincurse impls
void set_title( const std::string & )
{
    // curses does not seem to have a portable way of setting the window title.
}

#pragma GCC diagnostic pop
#endif
