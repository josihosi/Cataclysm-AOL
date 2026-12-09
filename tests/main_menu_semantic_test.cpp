#if !defined(TILES)
// Native curses input and renderer, including transport wakes.  No game is
// launched: opening_screen's normal no-game/quit result returns to Catch.
#include "input.h"
// Avoid ncurses macros/global names colliding with gameplay headers.
extern "C" int ungetch( int );

#include <algorithm>
#include <chrono>
#include <clocale>
#if defined(_WIN32)
#include <windows.h>
#endif
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <sstream>
#include <vector>

#include "cached_options.h"
#include "enums.h"
#include "activity_actor_definitions.h"
#include "player_activity.h"
#include "uistate.h"
#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "compatibility.h"
#include "cursesdef.h"
#include "game.h"
#include "do_turn.h"
#include "diary.h"
#include "inventory_ui.h"
#include "item.h"
#include "item_location.h"
#include "ui_manager.h"
#include "faction.h"
#include "npc.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "map.h"
#include "options_helpers.h"
#include "player_helpers.h"
#include "recipe.h"
#include "weather.h"
#include "weather_type.h"
#include "scores_ui.h"
#include "output.h"
#include "input_context.h"
#include <imgui/imgui.h>
#include "main_menu.h"
#include "loading_ui.h"
#include "semantic_surface.h"
#include "worldfactory.h"
#include "json.h"
#include "json_loader.h"
#include "mutation.h"

namespace
{
void assign_environment( const char *name, const std::optional<std::string> &value )
{
#if defined(_WIN32)
    _putenv_s( name, value ? value->c_str() : "" );
#else
    if( value ) {
        setenv( name, value->c_str(), 1 );
    } else {
        unsetenv( name );
    }

#endif
}

class scoped_environment
{
    public:
        scoped_environment( const char *name, const std::string &value ) : name( name ) {
            if( const char *old = std::getenv( name ) ) {
                previous = old;
            }
            assign_environment( name, value );
        }
        ~scoped_environment() {
            assign_environment( name.c_str(), previous );
        }
    private:
        std::string name;
        std::optional<std::string> previous;
};
// MainMenu reloads definition storage. A moved avatar retains raw variant/type
// pointers into that old storage, so restore through native deserialization.
std::string snapshot_avatar()
{
    std::ostringstream out;
    JsonOut json( out );
    get_avatar().serialize( json );
    return out.str();
}

void restore_avatar_snapshot( const std::string &snapshot )
{
    get_avatar() = avatar();
    get_avatar().deserialize( json_loader::from_string( snapshot ).get_object() );
}
} // namespace

TEST_CASE( "main menu keeps a logical owner through native polling and retires real transitions",
           "[semantic_surface][main_menu_closeout_067]" )
{
    const std::string mode = GENERATE( std::string( "idle_guards" ), std::string( "selection" ),
                                       std::string( "no_then_yes" ) );
    INFO( mode );
    DYNAMIC_SECTION( mode ) {
        const std::string run = "main-menu-" + mode;
        const std::filesystem::path transport = std::filesystem::temp_directory_path() /
                                                ( run + std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) +
                                                        ".jsonl" );
        std::ofstream( transport ).close();
        scoped_environment run_env( "OPENCLAW_HARNESS_RUN_ID", run );
        scoped_environment bound_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", run );
        scoped_environment transport_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", transport.string() );
        on_out_of_scope remove_transport( [&] { std::filesystem::remove( transport ); } );
        semantic_surface_manager &manager = openclaw_harness_semantic_surface_manager();
        REQUIRE( manager.stack().empty() );
        semantic_surface_manager outer( "unrelated-outer" );
        semantic_surface_manager_session outer_session( outer );

        // Menu entry resets the player as well as world metadata.  Keep the
        // actual test avatar alive and restore it before Catch weather cleanup.
        const std::string previous_avatar = snapshot_avatar();

        // opening_screen deliberately releases and reloads world metadata.
        // Restore the test world/options before Catch's weather cleanup runs.
        REQUIRE( world_generator->active_world );
        const std::string world_name = world_generator->active_world->world_name;
        const auto world_options = world_generator->active_world->WORLD_OPTIONS;
        const auto world_mods = world_generator->active_world->active_mod_order;
        on_out_of_scope restore_world( [&] {
            WORLD *world = world_generator->get_world( world_name );
            world->WORLD_OPTIONS = world_options;
            world->active_mod_order = world_mods;
            world_generator->set_active_world( world );
            // init_strings loads core data only.  Restore the test world's
            // finalized mod data (including regional/weather definitions).
            g->load_world_modfiles();
            restore_avatar_snapshot( previous_avatar );
        } );

        // Catch initializes gameplay data in the C locale; this renderer fixture
        // requires a real Unicode terminal, rather than acknowledging a setup modal.
        const std::string old_locale = std::setlocale( LC_CTYPE, nullptr );
        REQUIRE( std::setlocale( LC_CTYPE, "en_US.UTF-8" ) != nullptr );
        on_out_of_scope restore_locale( [&] { std::setlocale( LC_CTYPE, old_locale.c_str() ); } );
#if defined(_WIN32)
        const UINT old_codepage = GetConsoleOutputCP();
        REQUIRE( SetConsoleOutputCP( CP_UTF8 ) );
        on_out_of_scope restore_codepage( [&] { SetConsoleOutputCP( old_codepage ); } );
#endif

        // Initialize once: a later case reuses the same curses/ImGui client.
        static bool initialized = false;
        if( !initialized ) {
            catacurses::init_interface();
            catacurses::resizeterm();
            initialized = true;
        }
        restore_on_out_of_scope<bool> restore_test_mode( test_mode );
        test_mode = false;
        const int previous_timeout = inp_mngr.get_timeout();
        inp_mngr.set_timeout( 1 );
        on_out_of_scope cleanup( [&] {
            manager.set_descriptor_observer( {} );
            manager.set_receipt_observer( {} );
            inp_mngr.set_timeout( previous_timeout );
            catacurses::endwin();
        } );
        std::vector<semantic_surface_descriptor> descriptors;
        std::vector<semantic_action_receipt> receipts;
        semantic_surface_descriptor first;
        std::optional<semantic_action_request> chosen;
        bool duplicate_checked = false;
        bool stale_sent = false;
        int rejected_wakes = 0;
        int confirmations = 0;
        bool sent_no = false;
        int sequence = 0;
        const auto append = [&]( semantic_action_request request ) {
            std::ofstream file( transport, std::ios::app );
            file << "{\"run_id\":\"" << request.run_id << "\",\"surface_id\":\"" << request.surface_id
                 << "\",\"frame_id\":\"" << request.frame_id << "\",\"request_id\":\"" << request.request_id
                 << "\",\"action_id\":\"" << request.action_id << "\"";
            if( request.stable_id ) {
                file << ",\"stable_id\":\"" << *request.stable_id << "\"";
            }
            file << "}\n";
        };
        const auto quit = [&]( const semantic_surface_descriptor & descriptor ) {
            semantic_action_request request{ run, descriptor.surface_id, descriptor.frame_id,
                                             "quit-" + std::to_string( ++sequence ), "main_menu.quit", std::nullopt, {} };
            chosen = request;
            append( request );
        };
        const auto inert_wake = [&]( int index ) {
            semantic_action_request request{ run, first.surface_id, first.frame_id,
                                             "inert-" + std::to_string( index ), "main_menu.quit", std::nullopt, {} };
            if( index == 0 ) {
                request.run_id = "wrong-run";
            } else if( index == 1 ) {
                request.surface_id = "foreign-owner";
            } else if( index == 2 ) {
                request.frame_id = "stale-frame";
            } else {
                request.action_id = "unadvertised";
            }
            append( request );
        };
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & descriptor ) {
            descriptors.push_back( descriptor );
            if( descriptor.kind == "main_menu" ) {
                if( first.surface_id.empty() ) {
                    first = descriptor;
                    input_context idle( "MAIN_MENU" );
                    idle.register_action( "ANY_INPUT" );
                    CHECK( idle.handle_input( 1 ) == "TIMEOUT" );
                    REQUIRE( manager.top() );
                    CHECK( manager.top()->surface_id == first.surface_id );
                    CHECK( manager.top()->frame_id == first.frame_id );
                    if( mode == "selection" ) {
                        // Real native key mapping/selection, not a semantic fake
                        // or adjusted production menu state.
                        const auto &keys = inp_mngr.get_input_for_action( "RIGHT", "MAIN_MENU" );
                        const auto key = std::find_if( keys.begin(), keys.end(), []( const input_event & event ) {
                            return event.type == input_event_t::keyboard_char && event.sequence.size() == 1 &&
                                   event.get_first_input() >= 0 && event.get_first_input() < 128;
                        } );
                        REQUIRE( key != keys.end() );
                        REQUIRE( ::ungetch( key->get_first_input() ) != -1 );
                    } else {
                        inert_wake( 0 );
                    }
                } else if( mode == "selection" && !stale_sent ) {
                    stale_sent = true;
                    append( { run, first.surface_id, first.frame_id, "stale-selection", "main_menu.quit",
                              std::nullopt, {} } );
                } else if( sent_no && confirmations == 1 ) {
                    REQUIRE( descriptor.surface_id != first.surface_id );
                    quit( descriptor );
                }
            } else if( descriptor.kind == "prompt" ) {
                CHECK( manager.stack().size() == 1 ); // Parent is gone before query_yn.
                CHECK( descriptor.payload.at( "text" ).rfind( "Really quit?", 0 ) == 0 );
                ++confirmations;
                const bool say_no = mode == "no_then_yes" && confirmations == 1;
                const auto option = std::find_if( descriptor.valid_actions.begin(), descriptor.valid_actions.end(),
                [&]( const semantic_action_descriptor & action ) {
                    return action.id == "prompt.choose" && action.label == ( say_no ? "NO" : "YES" );
                } );
                REQUIRE( option != descriptor.valid_actions.end() );
                sent_no = say_no || sent_no;
                append( { run, descriptor.surface_id, descriptor.frame_id,
                          "answer-" + std::to_string( confirmations ), "prompt.choose", option->stable_id, {} } );
            }
        } );
        manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
            receipts.push_back( receipt );
            if( receipt.request_id.rfind( "inert-", 0 ) == 0 ) {
                CHECK_FALSE( receipt.accepted );
                ++rejected_wakes;
                if( rejected_wakes < 4 ) {
                    inert_wake( rejected_wakes );
                } else {
                    quit( first );
                }
            } else if( receipt.request_id == "stale-selection" ) {
                CHECK_FALSE( receipt.accepted );
                CHECK( receipt.rejection_reason == "wrong_surface" );
                REQUIRE( manager.top() );
                quit( *manager.top() );
            } else if( chosen && receipt.request_id == chosen->request_id ) {
                if( !receipt.accepted ) {
                    // Let the original producer exit after recording its churn
                    // failure; never retry silently to make the check pass.
                    CHECK( receipt.accepted );
                    REQUIRE( manager.top() );
                    // Do not recursively dispatch from a receipt observer.
                    // A native test-only Quit exits the failing old producer;
                    // the refused advertised intent remains failed evidence.
                    const auto &keys = inp_mngr.get_input_for_action( "QUIT", "MAIN_MENU" );
                    const auto key = std::find_if( keys.begin(), keys.end(), []( const input_event & event ) {
                        return event.type == input_event_t::keyboard_char && event.sequence.size() == 1 &&
                               event.get_first_input() >= 0 && event.get_first_input() < 128;
                    } );
                    REQUIRE( key != keys.end() );
                    REQUIRE( ::ungetch( key->get_first_input() ) != -1 );
                } else if( !duplicate_checked ) {
                    duplicate_checked = true;
                    CHECK_FALSE( manager.submit_request( *chosen ) );
                }
            }
        } );
        main_menu menu;
        CHECK_FALSE( menu.opening_screen() ); // Native Yes returns normal quit/no game.
        CHECK( active_semantic_surface_manager() == &outer );
        CHECK( manager.stack().empty() );
        CHECK_FALSE( manager.has_pending_request() );
        CHECK( duplicate_checked );
        CHECK( confirmations == ( mode == "no_then_yes" ? 2 : 1 ) );
        const auto count_menus = std::count_if( descriptors.begin(), descriptors.end(),
        []( const semantic_surface_descriptor & descriptor ) {
            return descriptor.kind == "main_menu";
        } );
        CHECK( count_menus == ( mode == "idle_guards" ? 1 : 2 ) );
        if( mode != "selection" ) {
            CHECK( rejected_wakes == 4 );
            for( const semantic_action_receipt &receipt : receipts ) {
                if( receipt.request_id.rfind( "inert-", 0 ) == 0 ) {
                    CHECK( receipt.consuming_surface_id == first.surface_id );
                    CHECK( receipt.consuming_frame_id == first.frame_id );
                }
            }
        } else {
            REQUIRE( descriptors.size() >= 2 );
            const auto selected = descriptors[1].payload.find( "selected_menu" );
            const auto initial = first.payload.find( "selected_menu" );
            CHECK( selected != descriptors[1].payload.end() );
            CHECK( initial != first.payload.end() );
            if( selected != descriptors[1].payload.end() && initial != first.payload.end() ) {
                CHECK( selected->second != initial->second );
            }
        }
    }
}
TEST_CASE( "Scores close uses native QUIT and retires before death epilogues",
           "[semantic_surface][scores_closeout_067]" )
{
    const std::string mode = GENERATE( "semantic", "keyboard", "death_chain", "death_no",
                                       "watch_semantic", "watch_keyboard", "diary_semantic", "diary_keyboard" );
    const bool watching = mode == "watch_semantic" || mode == "watch_keyboard";
    const bool death_chain = mode != "semantic" && mode != "keyboard";
    const bool open_diary = mode == "diary_semantic" || mode == "diary_keyboard";
    CAPTURE( mode );
    const std::string run = "scores-" + mode;
    const std::filesystem::path transport = std::filesystem::temp_directory_path() /
                                            ( run + std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) +
                                                    ".jsonl" );
    std::ofstream( transport, std::ios::binary ).close();
    scoped_environment run_env( "OPENCLAW_HARNESS_RUN_ID", run );
    scoped_environment bound_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", run );
    scoped_environment transport_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", transport.string() );
    on_out_of_scope remove_transport( [&] { std::filesystem::remove( transport ); } );
    semantic_surface_manager &manager = openclaw_harness_semantic_surface_manager();
    REQUIRE( manager.stack().empty() );
    semantic_surface_manager_session session( manager );
    const std::string old_locale = std::setlocale( LC_CTYPE, nullptr );
    REQUIRE( std::setlocale( LC_CTYPE, "en_US.UTF-8" ) != nullptr );
    on_out_of_scope restore_locale( [&] { std::setlocale( LC_CTYPE, old_locale.c_str() ); } );
#if defined(_WIN32)
    const UINT old_codepage = GetConsoleOutputCP();
    REQUIRE( SetConsoleOutputCP( CP_UTF8 ) );
    on_out_of_scope restore_codepage( [&] { SetConsoleOutputCP( old_codepage ); } );
#endif
    if( ImGui::GetCurrentContext() == nullptr ) {
        catacurses::init_interface();
        catacurses::resizeterm();
    }
    restore_on_out_of_scope<bool> restore_test_mode( test_mode );
    test_mode = false;
    const int previous_timeout = inp_mngr.get_timeout();
    // This direct JSONL fixture has no broker wake source. Use the same
    // bounded native polling as the MainMenu fixture, including epilogues.
    inp_mngr.set_timeout( 1 );
    on_out_of_scope cleanup( [&] {
        manager.set_descriptor_observer( {} );
        manager.set_receipt_observer( {} );
        manager.set_transport_observer( {} );
        inp_mngr.set_timeout( previous_timeout );
        catacurses::endwin();
    } );
    const auto native_quit = []( const std::string & category ) {
        const auto &keys = inp_mngr.get_input_for_action( "QUIT", category );
        const auto key = std::find_if( keys.begin(), keys.end(), []( const input_event & event ) {
            return event.type == input_event_t::keyboard_char && event.sequence.size() == 1 &&
                   event.get_first_input() >= 0 && event.get_first_input() < 128;
        } );
        REQUIRE( key != keys.end() );
        REQUIRE( ::ungetch( key->get_first_input() ) != -1 );
    };
    const auto append = [&]( const semantic_action_request & request ) {
        std::ofstream file( transport, std::ios::binary | std::ios::app );
        file << "{\"run_id\":\"" << request.run_id << "\",\"surface_id\":\"" << request.surface_id
             << "\",\"frame_id\":\"" << request.frame_id << "\",\"request_id\":\"" << request.request_id
             << "\",\"action_id\":\"" << request.action_id << "\"}\n";
    };
    semantic_surface_descriptor scores;
    std::vector<semantic_action_receipt> receipts;
    int diary_publications = 0;
    int diary_rejections = 0;
    bool diary_duplicate_checked = false;
    semantic_surface_descriptor diary_owner;
    const auto diary_request = [&]( const std::string & id ) {
        return semantic_action_request{ run, diary_owner.surface_id, diary_owner.frame_id, id,
                                        "diary.close", std::nullopt, {} };
    };
    int score_publications = 0;
    int camera_publications = 0;
    int camera_rejections = 0;
    bool camera_duplicate_checked = false;
    bool camera_blocked_dispatch = false;
    semantic_surface_descriptor camera;
    std::optional<std::thread> camera_delivery;
    on_out_of_scope join_camera_delivery( [&] {
        if( camera_delivery )
        {
            camera_delivery->join();
        }
    } );
    const auto camera_request = [&]( const std::string & id ) {
        return semantic_action_request{ run, camera.surface_id, camera.frame_id, id,
                                        "death_camera.close", std::nullopt, {} };
    };
    const auto reject_camera = [&]( int index ) {
        auto request = camera_request( "camera-reject-" + std::to_string( index ) );
        if( index == 0 ) {
            request.run_id = "foreign-run";
        } else if( index == 1 ) {
            request.frame_id = "stale-frame";
        } else if( index == 2 ) {
            request.surface_id = "foreign-owner";
        } else {
            request.action_id = "world.pause";
        }
        REQUIRE( manager.submit_request( request ) );
        CHECK_FALSE( manager.consume_top_request() );
    };
    int epilogues = 0;
    int rejected = 0;
    bool duplicate_checked = false;
    bool stale_successor_sent = false;
    const auto close_request = [&]( const std::string & id ) {
        return semantic_action_request{ run, scores.surface_id, scores.frame_id, id, "scores.close",
                                        std::nullopt, {} };
    };
    const auto reject_request = [&]( int index ) {
        semantic_action_request request = close_request( "reject-" + std::to_string( index ) );
        if( index == 0 ) {
            request.run_id = "foreign-run";
        } else if( index == 1 ) {
            request.frame_id = "stale-frame";
        } else if( index == 2 ) {
            request.surface_id = "foreign-owner";
        } else {
            request.action_id = "unadvertised";
        }
        append( request );
    };
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & descriptor ) {
        if( ( !descriptor.breadcrumbs.empty() && descriptor.breadcrumbs.back() == "Diary" ) ||
            ( descriptor.kind == "unsupported" && descriptor.payload.at( "owner" ) == "DIARY" ) ) {
            ++diary_publications;
            diary_owner = descriptor;
            CHECK( open_diary );
            CHECK( descriptor.kind == "diary" );
            if( descriptor.kind != "diary" ) {
                native_quit( "DIARY" ); // Bounded old-source failure, ordinary native cleanup.
                return;
            }
            REQUIRE( descriptor.valid_actions.size() == 1 );
            CHECK( descriptor.valid_actions.front().id == "diary.close" );
            CHECK( descriptor.payload.at( "native_owner" ) == "DIARY" );
            ui_manager::redraw();
            input_context idle( "DIARY" );
            CHECK( idle.handle_input( 1 ) == "TIMEOUT" );
            REQUIRE( manager.top() );
            CHECK( manager.top()->frame_id == descriptor.frame_id );
            CHECK( manager.top()->surface_id == descriptor.surface_id );
            if( mode == "diary_keyboard" ) {
                native_quit( "DIARY" );
            } else {
                for( int index = 0; index < 4; ++index ) {
                    auto request = diary_request( "diary-reject-" + std::to_string( index ) );
                    if( index == 0 ) {
                        request.run_id = "foreign-run";
                    } else if( index == 1 ) {
                        request.frame_id = "stale-frame";
                    } else if( index == 2 ) {
                        request.surface_id = "foreign-owner";
                    } else {
                        request.action_id = "scores.close";
                    }
                    REQUIRE( manager.submit_request( request ) );
                    CHECK_FALSE( manager.consume_top_request() );
                }
                append( diary_request( "diary-close" ) );
            }
        } else if( !descriptor.breadcrumbs.empty() && descriptor.breadcrumbs.back() == "Death camera" ) {
            ++camera_publications;
            camera = descriptor;
            REQUIRE( watching );
            CHECK( descriptor.kind == "death_camera" );
            if( descriptor.kind != "death_camera" ) {
                // Keep the before-repair control bounded: the missing semantic
                // capability fails, then ordinary native QUIT closes the fixture.
                native_quit( "DEFAULTMODE" );
                return;
            }
            REQUIRE( descriptor.valid_actions.size() == 1 );
            CHECK( descriptor.valid_actions.front().id == "death_camera.close" );
            CHECK( descriptor.payload.at( "native_owner" ) == "DEFAULTMODE" );
            ui_manager::redraw();
            input_context idle( "DEFAULTMODE" );
            CHECK( idle.handle_input( 1 ) == "TIMEOUT" );
            REQUIRE( manager.top() );
            CHECK( manager.top()->frame_id == camera.frame_id );
            CHECK( manager.top()->surface_id == camera.surface_id );
            if( mode == "watch_keyboard" ) {
                native_quit( "DEFAULTMODE" );
            } else {
                for( int index = 0; index < 4; ++index ) {
                    reject_camera( index );
                }
                const auto request = camera_request( "camera-close" );
                camera_delivery.emplace( [ &, request] {
                    std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
                    append( request );
                } );
            }
        } else if( descriptor.kind == "scores" ) {
            ++score_publications;
            scores = descriptor;
            REQUIRE( descriptor.valid_actions.size() == 1 );
            CHECK( descriptor.valid_actions.front().id == "scores.close" );
            CHECK( descriptor.payload.at( "native_owner" ) == "SCORES_UI" );
            // Actual redraw and native timeout leave the one close capability current.
            ui_manager::redraw();
            input_context idle( "SCORES_UI" );
            CHECK( idle.handle_input( 1 ) == "TIMEOUT" );
            REQUIRE( manager.top() );
            CHECK( manager.top()->frame_id == descriptor.frame_id );
            CHECK( manager.top()->surface_id == descriptor.surface_id );
            if( mode == "keyboard" ) {
                native_quit( "SCORES_UI" );
            } else if( mode == "semantic" ) {
                reject_request( 0 );
            } else {
                if( watching ) {
                    append( camera_request( "stale-camera-successor" ) );
                }
                if( mode == "diary_semantic" ) {
                    append( diary_request( "diary-stale-successor" ) );
                }
                append( close_request( "close" ) );
            }
        } else if( descriptor.kind == "terminal" ) {
            CHECK( descriptor.payload.at( "actual_death" ) == "true" );
            REQUIRE( manager.submit_request( { run, descriptor.surface_id, descriptor.frame_id,
                                               "end-confirm", "terminal.confirm", std::nullopt, {} } ) );
        } else if( descriptor.kind == "message_log" ) {
            append( { run, descriptor.surface_id, descriptor.frame_id, "messages-close",
                      "message_log.close", std::nullopt, {} } );
        } else if( descriptor.kind == "prompt" ) {
            INFO( "Actual prompt: " << descriptor.payload.at( "text" ) );
            const bool diary = descriptor.payload.at( "text" ).find( "Open diary" ) != std::string::npos;
            const bool watch = descriptor.payload.at( "text" ).find( "Watch the last moments" ) == 0;
            const bool switch_character = descriptor.payload.at( "text" ).find(
                                              "You have died.  Continue as one of your followers?" ) == 0;
            CHECK( ( diary || watch || switch_character ||
                     descriptor.payload.at( "text" ).find( "Really quit?" ) == 0 ) );
            const auto no = std::find_if( descriptor.valid_actions.begin(), descriptor.valid_actions.end(),
            [&]( const semantic_action_descriptor & action ) {
                return action.id == "prompt.choose" && action.label == ( ( diary && !open_diary ) ||
                        switch_character || ( watch && !watching ) ? "NO" : "YES" );
            } );
            REQUIRE( no != descriptor.valid_actions.end() );
            REQUIRE( manager.submit_request( { run, descriptor.surface_id, descriptor.frame_id,
                                               diary ? "diary-choice" : switch_character ? "death-followers-no" : watch ? "watch-choice" : "menu-yes", no->id, no->stable_id, {} } ) );
        } else if( descriptor.kind == "scrollable_text" ) {
            CHECK( descriptor.payload.at( "native_owner" ) == "SCROLLABLE_TEXT" );
            const auto stack = manager.stack();
            CHECK( std::none_of( stack.begin(), stack.end(),
            []( const semantic_surface_descriptor & entry ) {
                return entry.kind == "scores";
            } ) );
            input_context idle( "SCROLLABLE_TEXT" );
            CHECK( idle.handle_input( 1 ) == "TIMEOUT" );
            CHECK( manager.top()->frame_id == descriptor.frame_id );
            if( mode == "keyboard" ) {
                // Native DOWN then QUIT exercise the unchanged paging route.
                native_quit( "SCROLLABLE_TEXT" );
                const auto &keys = inp_mngr.get_input_for_action( "DOWN", "SCROLLABLE_TEXT" );
                REQUIRE_FALSE( keys.empty() );
                REQUIRE( ::ungetch( keys.front().get_first_input() ) != -1 );
            } else {
                CHECK( death_chain );
                ++epilogues;
                if( !stale_successor_sent ) {
                    stale_successor_sent = true;
                    append( close_request( "stale-successor" ) );
                }
                append( { run, descriptor.surface_id, descriptor.frame_id,
                          "epilogue-" + std::to_string( epilogues ), "scrollable_text.close", std::nullopt, {} } );
            }
        } else if( descriptor.kind == "main_menu" ) {
            CHECK( death_chain );
            append( { run, descriptor.surface_id, descriptor.frame_id, "menu-quit",
                      "main_menu.quit", std::nullopt, {} } );
        }
    } );
    manager.set_transport_observer( [&]( const semantic_request_transport_event & event ) {
        if( event.event == "request_consumed" && event.request_id == "camera-close" ) {
            camera_blocked_dispatch = true;
            CHECK( g->uquit == QUIT_WATCH );
            CHECK( inp_mngr.get_timeout() == 125 );
            std::cout << "R067_CAMERA_NATIVE_CONSUME watch=" << ( g->uquit == QUIT_WATCH )
                      << " timeout=" << inp_mngr.get_timeout() << '\n';
        }
    } );
    manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
        receipts.push_back( receipt );
        if( receipt.request_id.rfind( "diary-reject-", 0 ) == 0 ) {
            CHECK_FALSE( receipt.accepted );
            CHECK( receipt.consuming_surface_id == diary_owner.surface_id );
            ++diary_rejections;
        } else if( receipt.request_id == "diary-close" && !diary_duplicate_checked ) {
            CHECK( receipt.accepted );
            diary_duplicate_checked = true;
            CHECK_FALSE( manager.submit_request( diary_request( "diary-close" ) ) );
        } else if( receipt.request_id == "diary-stale-successor" ) {
            CHECK_FALSE( receipt.accepted );
            CHECK( receipt.rejection_reason == "wrong_surface" );
        } else if( receipt.request_id.rfind( "camera-reject-", 0 ) == 0 ) {
            CHECK_FALSE( receipt.accepted );
            CHECK( receipt.consuming_surface_id == camera.surface_id );
            ++camera_rejections;
        } else if( receipt.request_id == "camera-close" && !camera_duplicate_checked ) {
            camera_duplicate_checked = true;
            CHECK( receipt.accepted );
            // The deferred receipt is published on the actual successor,
            // after ordinary QUIT has committed and input timeout was restored.
            CHECK( g->uquit == QUIT_DIED );
            CHECK_FALSE( manager.submit_request( camera_request( "camera-close" ) ) );
        } else if( receipt.request_id == "stale-camera-successor" ) {
            CHECK_FALSE( receipt.accepted );
            CHECK( receipt.rejection_reason == "wrong_surface" );
        } else if( receipt.request_id.rfind( "reject-", 0 ) == 0 ) {
            CHECK_FALSE( receipt.accepted );
            CHECK( receipt.consuming_surface_id == scores.surface_id );
            CHECK( receipt.consuming_frame_id == scores.frame_id );
            if( ++rejected < 4 ) {
                reject_request( rejected );
            } else {
                append( close_request( "close" ) );
            }
        } else if( receipt.request_id == "close" && !duplicate_checked ) {
            CHECK( receipt.accepted );
            duplicate_checked = true;
            CHECK_FALSE( manager.submit_request( close_request( "close" ) ) );
        } else if( receipt.request_id == "stale-successor" ) {
            CHECK_FALSE( receipt.accepted );
            CHECK( receipt.rejection_reason == "wrong_surface" );
        }
    } );
    if( death_chain ) {
        // Catch has no running game mode.  The real save/load finalization
        // installs the ordinary mode required by death_screen's first caller.
        REQUIRE( world_generator->active_world );
        const std::string world_name = world_generator->active_world->world_name;
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world_name ) );
        clear_character( get_avatar(), true );
        clear_map();
        clear_npcs();
        npc &follower = spawn_npc( { 60, 60 }, "test_talker" );
        g->add_npc_follower( follower.getID() );
        faction *with_epilogue = nullptr;
        for( const auto &entry : g->faction_manager_ptr->all() ) {
            faction *fac = g->faction_manager_ptr->get( entry.first );
            fac->known_by_u = false;
            if( !with_epilogue && !fac->epilogue().empty() ) {
                with_epilogue = fac;
            }
        }
        REQUIRE( with_epilogue );
        with_epilogue->known_by_u = true;
        override_option retain_world( "WORLD_END", "keep" );
        override_option animations( "ANIMATIONS", "false" );
        override_option deathcam( "DEATHCAM", mode == "death_chain" || open_diary ? "never" : "ask" );
        restore_on_out_of_scope<quit_status> restore_quit( g->uquit );

        const tripoint_abs_sm previous_map_origin = get_map().get_abs_sub();
        get_avatar().set_part_hp_cur( bodypart_id( "head" ), 0 );
        on_out_of_scope restore_head( [&] {
            get_avatar().set_part_hp_cur( bodypart_id( "head" ),
                                          get_avatar().get_part_hp_max( bodypart_id( "head" ) ) );
        } );
        REQUIRE( g->do_turn() ); // Actual Watch choice, input, and death cleanup chain.
        CHECK( g->uquit == QUIT_DIED );
        CHECK( camera_publications == ( watching ? 1 : 0 ) );
        CHECK( camera_rejections == ( mode == "watch_semantic" ? 4 : 0 ) );
        CHECK( epilogues == 2 );
        CHECK( stale_successor_sent );
        // Death cleanup unloaded the map.  Restore only the HP changed by
        // this fixture, without a full character reset that calls setpos.
        get_avatar().set_part_hp_cur( bodypart_id( "head" ),
                                      get_avatar().get_part_hp_max( bodypart_id( "head" ) ) );
        const auto world_options = world_generator->active_world->WORLD_OPTIONS;
        const auto world_mods = world_generator->active_world->active_mod_order;
        const std::string previous_avatar = snapshot_avatar();
        on_out_of_scope restore_world( [&] {
            WORLD *world = world_generator->get_world( world_name );
            world->WORLD_OPTIONS = world_options;
            world->active_mod_order = world_mods;
            world_generator->set_active_world( world );
            // Restore the whole unloaded test world, including tracker/map
            // ownership, before another generator saves. The dead save itself
            // was moved to the graveyard by the real cleanup chain.
            g->setup();
            restore_avatar_snapshot( previous_avatar );
            g->load_map( previous_map_origin );
            loading_ui::done();
        } );
        main_menu menu;
        CHECK_FALSE( menu.opening_screen() );
        CHECK( std::any_of( receipts.begin(),
        receipts.end(), []( const semantic_action_receipt & receipt ) {
            return receipt.request_id == "menu-yes" && receipt.accepted;
        } ) );
    } else {
        show_scores_ui();
        if( mode == "keyboard" ) {
            std::string long_text;
            for( int i = 0; i < 100; ++i ) {
                long_text += "Native scroll line " + std::to_string( i ) + "\n";
            }
            scrollable_text( [] { return catacurses::newwin( 10, 40, point::zero ); },
                             "Paging control", long_text );
        }
    }
    CHECK( diary_publications == ( open_diary ? 1 : 0 ) );
    CHECK( diary_rejections == ( mode == "diary_semantic" ? 4 : 0 ) );
    CHECK( diary_duplicate_checked == ( mode == "diary_semantic" ) );
    CHECK( score_publications == 1 );
    CHECK( camera_publications == ( watching ? 1 : 0 ) );
    CHECK( camera_duplicate_checked == ( mode == "watch_semantic" ) );
    CHECK( camera_blocked_dispatch == ( mode == "watch_semantic" ) );
    CHECK( manager.stack().empty() );
    CHECK_FALSE( manager.has_pending_request() );
    CHECK( rejected == ( mode == "semantic" ? 4 : 0 ) );
    CHECK( duplicate_checked == ( mode != "keyboard" ) );
    CHECK( active_semantic_surface_manager() == &manager );
}

TEST_CASE( "Diary direct caller preserves native off mode and owns a bound close session",
           "[semantic_surface][diary_closeout_067]" )
{
    const bool bound = GENERATE( false, true );
    scoped_environment run_env( "OPENCLAW_HARNESS_RUN_ID", bound ? "diary-direct" : "" );
    scoped_environment bound_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", bound ? "diary-direct" : "" );
    scoped_environment transport_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", "" );
    semantic_surface_manager &manager = openclaw_harness_semantic_surface_manager();
    REQUIRE( active_semantic_surface_manager() == nullptr );
    REQUIRE( manager.stack().empty() );
    if( ImGui::GetCurrentContext() == nullptr ) {
        catacurses::init_interface();
        catacurses::resizeterm();
    }
    restore_on_out_of_scope<bool> restore_test_mode( test_mode );
    test_mode = false;
    const int previous_timeout = inp_mngr.get_timeout();
    inp_mngr.set_timeout( 1 );
    on_out_of_scope cleanup( [&] {
        manager.set_descriptor_observer( {} );
        manager.set_receipt_observer( {} );
        inp_mngr.set_timeout( previous_timeout );
        catacurses::endwin();
    } );
    const auto native_quit = [&] {
        const auto &keys = inp_mngr.get_input_for_action( "QUIT", "DIARY" );
        const auto key = std::find_if( keys.begin(), keys.end(), []( const input_event & event )
        {
            return event.type == input_event_t::keyboard_char && event.sequence.size() == 1 &&
            event.get_first_input() >= 0 && event.get_first_input() < 128;
        } );
        REQUIRE( key != keys.end() );
        REQUIRE( ::ungetch( key->get_first_input() ) != -1 );
    };
    int publications = 0;
    int accepted = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & descriptor ) {
        ++publications;
        CHECK( bound );
        CHECK( active_semantic_surface_manager() == &manager );
        CHECK( descriptor.kind == "diary" );
        if( descriptor.kind != "diary" ) {
            native_quit();
            return;
        }
        REQUIRE( manager.submit_request( { "diary-direct", descriptor.surface_id, descriptor.frame_id,
                                           "direct-close", "diary.close", std::nullopt, {} } ) );
    } );
    manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
        CHECK( receipt.accepted );
        ++accepted;
    } );
    if( !bound ) {
        native_quit();
    }
    diary::show_diary_ui( get_avatar().get_avatar_diary() );
    CHECK( publications == ( bound ? 1 : 0 ) );
    CHECK( accepted == ( bound ? 1 : 0 ) );
    CHECK( active_semantic_surface_manager() == nullptr );
    CHECK( manager.stack().empty() );
    CHECK_FALSE( manager.has_pending_request() );
}

TEST_CASE( "menu fixture restores avatar variant identity after real definition reload",
           "[semantic_surface][main_menu_avatar_reload_067]" )
{
    REQUIRE( world_generator->active_world );
    const auto original = snapshot_avatar();
    on_out_of_scope restore( [&] { restore_avatar_snapshot( original ); } );
    trait_id selected;
    std::string variant_id;
    for( const auto &trait : mutation_branch::get_all() ) {
        if( !trait.variants.empty() ) {
            selected = trait.id;
            variant_id = trait.variants.begin()->first;
            break;
        }
    }
    REQUIRE( selected.is_valid() );
    REQUIRE_FALSE( variant_id.empty() );
    get_avatar().set_mutation( selected, selected->variant( variant_id ) );
    const auto snapshot = snapshot_avatar();
    // This is MainMenu's actual definition reload, followed by the fixture's
    // real mod restoration. Do not read the old avatar's variant afterward.
    g->load_core_data();
    g->load_world_modfiles();
    restore_avatar_snapshot( snapshot );
    const auto restored = get_avatar().get_mutations_variants();
    CHECK( std::any_of( restored.begin(), restored.end(), [&]( const trait_and_var & entry ) {
        return entry.trait == selected && entry.variant == variant_id;
    } ) );
    // Exercise the serialization caller that faulted on Windows, with current
    // registry-owned variants rather than a stale-pointer probe.
    const auto saved = json_loader::from_string( snapshot_avatar() ).get_object();
    saved.allow_omitted_members();
    const auto mutations = saved.get_object( "mutations" );
    mutations.allow_omitted_members();
    const auto mutation = mutations.get_object( selected.str() );
    mutation.allow_omitted_members();
    CHECK( mutation.get_string( "variant-id" ) == variant_id );
    CHECK( mutation.get_string( "variant-parent" ) == selected.str() );
}

TEST_CASE( "public activity Manager closes through native QUIT and returns to its actual caller",
           "[semantic_surface][distraction_manager_close_067]" )
{
    const std::string mode = GENERATE( "semantic", "keyboard", "direct_manage", "no", "ignore" );
    DYNAMIC_SECTION( mode ) {
        CAPTURE( mode );
        const bool manages = mode != "no" && mode != "ignore";
        const std::string run = "distraction-manager-" + mode;
        const auto transport = std::filesystem::temp_directory_path() /
                               ( run + std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) + ".jsonl" );
        std::ofstream( transport, std::ios::binary ).close();
        scoped_environment run_env( "OPENCLAW_HARNESS_RUN_ID", run );
        scoped_environment bound_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", run );
        scoped_environment transport_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", transport.string() );
        on_out_of_scope remove_transport( [&] { std::filesystem::remove( transport ); } );
        semantic_surface_manager &manager = openclaw_harness_semantic_surface_manager();
        REQUIRE( manager.stack().empty() );
        semantic_surface_manager outer( "unrelated-outer" );
        semantic_surface_manager_session outer_session( outer );
        const std::string old_locale = std::setlocale( LC_CTYPE, nullptr );
        REQUIRE( std::setlocale( LC_CTYPE, "en_US.UTF-8" ) != nullptr );
        on_out_of_scope restore_locale( [&] { std::setlocale( LC_CTYPE, old_locale.c_str() ); } );
#if defined(_WIN32)
        const UINT old_codepage = GetConsoleOutputCP();
        REQUIRE( SetConsoleOutputCP( CP_UTF8 ) );
        on_out_of_scope restore_codepage( [&] { SetConsoleOutputCP( old_codepage ); } );
#endif
        if( ImGui::GetCurrentContext() == nullptr ) {
            catacurses::init_interface();
            catacurses::resizeterm();
        }
        restore_on_out_of_scope<bool> restore_test_mode( test_mode );
        test_mode = true;
        const int previous_timeout = inp_mngr.get_timeout();
        inp_mngr.set_timeout( 125 );
        const bool previous_noise = uistate.distraction_noise;
        on_out_of_scope cleanup( [&] {
            manager.set_descriptor_observer( {} );
            manager.set_receipt_observer( {} );
            manager.set_transport_observer( {} );
            inp_mngr.set_timeout( previous_timeout );
            uistate.distraction_noise = previous_noise;
            catacurses::endwin();
        } );
        clear_map();
        clear_avatar();
        // Catch has no running game mode; native save/load installs the ordinary
        // mode needed by the real caller's next do_turn/World action.
        REQUIRE( world_generator->active_world );
        const std::string world_name = world_generator->active_world->world_name;
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world_name ) );
        clear_avatar();
        clear_map();
        override_option llm( "LLM_INTENT_ENABLE", "false" );
        avatar &u = get_avatar();
        u.assign_activity( wait_activity_actor( 1_minutes ) );
        const int activity_moves = u.activity.moves_left;
        test_mode = false;
        restore_on_out_of_scope<time_point> restore_turn( calendar::turn );
        g->uquit = QUIT_NO;
        uistate.distraction_noise = true;
        std::vector<semantic_surface_descriptor> descriptors;
        std::vector<semantic_action_receipt> receipts;
        std::optional<semantic_action_request> close_request;
        std::thread sender;
        on_out_of_scope join_sender( [&] { if( sender.joinable() )
    {
        sender.join();
        }
                                         } );
        const auto append = [&]( const semantic_action_request & request ) {
            std::ofstream file( transport, std::ios::binary | std::ios::app );
            file << "{\"run_id\":\"" << request.run_id << "\",\"surface_id\":\"" << request.surface_id
                 << "\",\"frame_id\":\"" << request.frame_id << "\",\"request_id\":\"" << request.request_id
                 << "\",\"action_id\":\"" << request.action_id << "\"";
            if( request.stable_id ) {
                file << ",\"stable_id\":\"" << *request.stable_id << "\"";
            }
            file << "}\n";
        };
        const auto native_key = []( const std::string & action ) {
            const auto &keys = inp_mngr.get_input_for_action( action, "DISTRACTION_MANAGER" );
            const auto key = std::find_if( keys.begin(), keys.end(), []( const input_event & event ) {
                return event.type == input_event_t::keyboard_char && event.sequence.size() == 1 &&
                       event.get_first_input() >= 0 && event.get_first_input() < 128;
            } );
            REQUIRE( key != keys.end() );
            REQUIRE( ::ungetch( key->get_first_input() ) != -1 );
        };
        bool manager_seen = false;
        bool consumed_blocked = false;
        bool world_seen = false;
        bool world_consumed = false;
        bool send_world = false;
        bool duplicate_checked = false;
        bool manage_requested = false;
        manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
            receipts.push_back( receipt );
            if( receipt.action_id == "distraction_manager.close" && receipt.accepted && !duplicate_checked ) {
                duplicate_checked = true;
                CHECK_FALSE( manager.submit_request( *close_request ) );
            }
        } );
        manager.set_transport_observer( [&]( const semantic_request_transport_event & event ) {
            if( event.event == "request_consumed" && event.request_id == "close-current" ) {
                consumed_blocked = true;
                CHECK_FALSE( u.activity ); // MANAGER cancelled before entering global configuration.
                CHECK( inp_mngr.get_timeout() == 125 );
            }
            if( event.event == "request_consumed" && event.request_id == "caller-world-pause" ) {
                world_consumed = true;
            }
        } );
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & descriptor ) {
            descriptors.push_back( descriptor );
            if( descriptor.kind == "activity_distraction" && mode == "direct_manage" && !manage_requested ) {
                manage_requested = true;
                REQUIRE( manager.submit_request( { run, descriptor.surface_id, descriptor.frame_id,
                                                   "manage-direct", "activity.manage", std::nullopt, {} } ) );
            } else if( descriptor.kind == "prompt" && descriptor.payload.count( "title" ) &&
                       descriptor.payload.at( "title" ) == "CANCEL_ACTIVITY_OR_IGNORE_QUERY" ) {
                const std::string choice = manages ? "MANAGER" : mode == "no" ? "NO" : "IGNORE";
                const auto action = std::find_if( descriptor.valid_actions.begin(), descriptor.valid_actions.end(),
                [&]( const semantic_action_descriptor & item ) {
                    return item.label == choice;
                } );
                REQUIRE( action != descriptor.valid_actions.end() );
                append( { run, descriptor.surface_id, descriptor.frame_id, "prompt-" + choice,
                          action->id, action->stable_id, {} } );
            } else if( descriptor.kind == "unsupported" && descriptor.payload.count( "owner" ) &&
                       descriptor.payload.at( "owner" ) == "DISTRACTION_MANAGER" ) {
                // Bounded old-source control exits through native keyboard QUIT;
                // an unsupported owner is still an assertion failure, never a pass.
                CHECK( descriptor.kind == "distraction_manager" );
                native_key( "QUIT" );
            } else if( descriptor.kind == "distraction_manager" && !manager_seen ) {
                manager_seen = true;
                CHECK_FALSE( u.activity );
                REQUIRE( descriptor.valid_actions.size() == 1 );
                CHECK( descriptor.valid_actions.front().id == "distraction_manager.close" );
                CHECK( descriptor.payload.at( "native_owner" ) == "DISTRACTION_MANAGER" );
                CHECK( descriptor.payload.at( "configuration_scope" ) == "global" );
                ui_manager::redraw();
                input_context poll( "DISTRACTION_MANAGER" );
                poll.register_action( "QUIT" );
                CHECK( poll.handle_input( 1 ) == "TIMEOUT" );
                REQUIRE( manager.top() );
                CHECK( manager.top()->frame_id == descriptor.frame_id );
                CHECK( manager.top()->surface_id == descriptor.surface_id );
                if( mode == "keyboard" ) {
                    // LIFO native keys: toggle the selected Noise setting, then QUIT.
                    native_key( "QUIT" );
                    native_key( "CONFIRM" );
                } else {
                    close_request = semantic_action_request{ run, descriptor.surface_id, descriptor.frame_id,
                                                             "close-current", "distraction_manager.close", std::nullopt, {} };
                    for( int i = 0; i < 4; ++i ) {
                        auto bad = *close_request;
                        bad.request_id = "bad-" + std::to_string( i );
                        if( i == 0 ) {
                            bad.run_id = "wrong-run";
                        }
                        if( i == 1 ) {
                            bad.frame_id = "stale-frame";
                        }
                        if( i == 2 ) {
                            bad.surface_id = "foreign-owner";
                        }
                        if( i == 3 ) {
                            bad.action_id = "not-advertised";
                        }
                        REQUIRE( manager.submit_request( bad ) );
                        CHECK_FALSE( manager.consume_top_request() );
                    }
                    CHECK( uistate.distraction_noise );
                    sender = std::thread( [ &, request = *close_request] {
                        std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
                        append( request );
                    } );
                }
            } else if( descriptor.kind == "world" && send_world && !world_seen ) {
                world_seen = true;
                if( close_request ) {
                    auto stale = *close_request;
                    stale.request_id = "close-after-return";
                    REQUIRE( manager.submit_request( stale ) );
                    CHECK_FALSE( manager.consume_top_request() );
                }
                append( { run, descriptor.surface_id, descriptor.frame_id, "caller-world-pause",
                          "world.pause", std::nullopt, {} } );
            }
        } );
        CHECK( g->cancel_activity_or_ignore_query( distraction_type::noise,
                "Actual test noise" ) == manages );
        CHECK( active_semantic_surface_manager() == &outer );
        CHECK( manager.stack().empty() );
        CHECK( manager_seen == manages );
        CHECK( static_cast<bool>( u.activity ) == !manages );
        CHECK( uistate.distraction_noise == ( mode != "keyboard" ) );
        if( manages ) {
            if( sender.joinable() ) {
                sender.join();
            }
            CHECK( consumed_blocked == ( mode != "keyboard" ) );
            CHECK( duplicate_checked == ( mode != "keyboard" ) );
            send_world = true;
            u.set_moves( 100 );
            CHECK_FALSE( g->do_turn() );
            CHECK( world_seen );
            CHECK( active_semantic_surface_manager() == &outer );
            CHECK( manager.stack().empty() );
            CHECK_FALSE( manager.has_pending_request() );
            if( close_request ) {
                CHECK( std::any_of( receipts.begin(), receipts.end(), []( const semantic_action_receipt & r ) {
                    return r.request_id == "close-after-return" && !r.accepted && r.rejection_reason == "wrong_surface";
                } ) );
            }
            // Native World dispatch happened; its successor-bound receipt needs
            // a subsequent ordinary frame, not a synthetic fixture publication.
            CHECK( world_consumed );
        } else {
            CHECK( u.activity.moves_left == activity_moves );
            CHECK( u.activity.is_distraction_ignored( distraction_type::noise ) == ( mode == "ignore" ) );
        }
    }
}


TEST_CASE( "inventory contents selection settles at its real parent and leaves child-opening controls intact",
           "[semantic_surface][inventory_contents_settlement_067]" )
{
    const std::string mode = GENERATE( std::string( "contents_select" ),
                                       std::string( "contents_commit" ),
                                       std::string( "details_child" ), std::string( "off_mode" ) );
    DYNAMIC_SECTION( mode ) {
        clear_avatar();
        avatar &u = get_avatar();
        item pack( itype_id( "backpack" ) );
        REQUIRE( pack.put_in( item( itype_id( "rock" ) ), pocket_type::CONTAINER ).success() );
        REQUIRE( u.wield( pack ) );
        item_location parent_item = u.get_wielded_item();
        REQUIRE( parent_item );
        std::vector<item_location> locations;
        u.visit_carried( [&]( const item_location &entry ) {
            locations.push_back( entry );
            return VisitResponse::NEXT;
        } );
        const auto child = std::find_if( locations.begin(),
        locations.end(), []( const item_location & loc ) {
            return loc && loc->typeId() == itype_id( "rock" );
        } );
        REQUIRE( child != locations.end() );
        const int64_t parent_uid = parent_item->uid().get_value();
        const int64_t child_uid = ( *child )->uid().get_value();
        const std::string parent_id = std::to_string( parent_uid );
        const std::string child_id = std::to_string( child_uid );
        const int moves_before = u.get_moves();
        if( ImGui::GetCurrentContext() == nullptr ) {
            catacurses::init_interface();
            catacurses::resizeterm();
        }
        restore_on_out_of_scope<bool> restore_test_mode( test_mode );
        test_mode = false;
        const int previous_timeout = inp_mngr.get_timeout();
        inp_mngr.set_timeout( 1 );
        on_out_of_scope restore_input( [&] {
            inp_mngr.set_timeout( previous_timeout );
            catacurses::endwin();
        } );
        semantic_surface_manager manager( "contents-settlement" );
        std::optional<semantic_surface_manager_session> session;
        if( mode != "off_mode" ) {
            session.emplace( manager );
        }
        std::vector<semantic_surface_descriptor> descriptors;
        std::vector<semantic_action_receipt> receipts;
        std::optional<semantic_surface_descriptor> original_parent;
        std::optional<semantic_surface_descriptor> child_frame;
        std::optional<semantic_surface_descriptor> resumed_parent;
        int stage = 0;
        bool duplicate_checked = false;
        int child_consumptions = 0;
        manager.set_transport_observer( [&]( const semantic_request_transport_event & event ) {
            if( event.event == "request_consumed" && event.request_id == "close-child" ) {
                ++child_consumptions;
            }
        } );
        const bool diagnostic_cleanup = std::getenv( "CAOL_R067_OLD_CONTENTS_CLEANUP" ) != nullptr &&
                                        mode == "contents_select";
        const auto native_key = [&]( const std::string & action ) {
            const auto &keys = inp_mngr.get_input_for_action( action, "INVENTORY" );
            const auto key = std::find_if( keys.begin(), keys.end(), []( const input_event & event ) {
                return event.type == input_event_t::keyboard_char && event.sequence.size() == 1 &&
                       event.get_first_input() >= 0 && event.get_first_input() < 128;
            } );
            REQUIRE( key != keys.end() );
            REQUIRE( ::ungetch( key->get_first_input() ) != -1 );
        };
        const auto submit = [&]( const semantic_surface_descriptor & descriptor,
                                 const std::string & id, const std::string & action,
                                 const std::optional<std::string> &stable = std::nullopt,
        const std::map<std::string, std::string> &parameters = {} ) {
            CAPTURE( mode, id, action, parent_id, child_id );
            std::ostringstream advertised_controls;
            for( const auto &advertised : descriptor.valid_actions ) {
                advertised_controls << advertised.id << ":" << advertised.stable_id << ":" << advertised.enabled <<
                                    ";";
            }
            INFO( advertised_controls.str() );
            REQUIRE( std::any_of( descriptor.valid_actions.begin(), descriptor.valid_actions.end(),
            [&]( const semantic_action_descriptor & a ) {
                return a.id == action && a.enabled && ( !stable || a.stable_id == *stable );
            } ) );
            REQUIRE( manager.submit_request( { manager.run_id(), descriptor.surface_id,
                                               descriptor.frame_id, id, action, stable, parameters } ) );
        };
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & descriptor ) {
            descriptors.push_back( descriptor );
            if( descriptor.kind == "inventory" && descriptor.payload.at( "title" ) == "Parent inventory" ) {
                if( stage == 0 ) {
                    original_parent = descriptor;
                    stage = 1;
                    submit( descriptor, "open-child", mode == "details_child" ? "inventory.details" :
                            "inventory.contents", parent_id );
                } else if( stage == 2 ) {
                    resumed_parent = descriptor;
                    stage = 3;
                    REQUIRE( child_frame );
                    REQUIRE( manager.submit_request( { manager.run_id(), child_frame->surface_id,
                                                       child_frame->frame_id, "stale-child", "inventory.select", child_id, {} } ) );
                } else if( stage == 3 && descriptor.payload.at( "filter" ) == "backpack" ) {
                    stage = 4;
                    submit( descriptor, "parent-cancel", "inventory.cancel" );
                }
            } else if( stage == 1 && ( descriptor.kind == "inventory" ||
                                       descriptor.kind == "item_info" ) ) {
                child_frame = descriptor;
                stage = 2;
                if( mode == "details_child" ) {
                    submit( descriptor, "close-child", "item_info.close" );
                } else {
                    submit( descriptor, "close-child", mode == "contents_select" ? "inventory.select" :
                            "inventory.commit", mode == "contents_select" ?
                            std::optional<std::string>( child_id ) : std::nullopt );
                    // Diagnostic-only old-source escape collects failed assertions instead
                    // of hanging Catch. Passing repaired controls never use native fallback.
                    if( diagnostic_cleanup ) {
                        native_key( "QUIT" );
                    }
                }
            }
        } );
        manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
            receipts.push_back( receipt );
            if( receipt.request_id == "stale-child" ) {
                CHECK_FALSE( receipt.accepted );
                CHECK( receipt.rejection_reason == "wrong_surface" );
                REQUIRE( manager.top() );
                submit( *manager.top(), "parent-filter", "inventory.filter", std::nullopt,
                { { "text", "backpack" } } );
            }
            if( receipt.request_id == "close-child" && receipt.accepted && !duplicate_checked ) {
                duplicate_checked = true;
                REQUIRE( child_frame );
                REQUIRE_FALSE( manager.submit_request( { manager.run_id(), child_frame->surface_id,
                                                       child_frame->frame_id, "close-child", receipt.action_id,
                                                       mode == "contents_select" ? std::optional<std::string>( child_id ) :
                                                       std::nullopt, {} } ) );
            }
        } );
        inventory_pick_selector selector( u );
        selector.set_title( "Parent inventory" );
        selector.add_character_items( u );
        REQUIRE( selector.highlight( parent_item ) );
        if( mode == "off_mode" ) {
            native_key( "QUIT" );
            native_key( "CONFIRM" );
            native_key( "EXAMINE_CONTENTS" );
        }
        CHECK_FALSE( selector.execute() );
        if( mode != "off_mode" ) {
            REQUIRE( original_parent );
            REQUIRE( child_frame );
            CHECK( stage == 4 );
            REQUIRE( resumed_parent );
            CHECK( resumed_parent->surface_id == original_parent->surface_id );
            CHECK( resumed_parent->frame_id != original_parent->frame_id );
            CHECK( selector.get_filter() == "backpack" );
            CHECK( duplicate_checked );
            CHECK( child_consumptions == 1 );
            const auto accepted_close = std::find_if( receipts.begin(), receipts.end(),
            []( const semantic_action_receipt & r ) {
                return r.request_id == "close-child" && r.accepted;
            } );
            REQUIRE( accepted_close != receipts.end() );
            CHECK( accepted_close->consuming_surface_id == child_frame->surface_id );
            CHECK( accepted_close->resulting_frame_id == resumed_parent->frame_id );
            CHECK( std::count_if( receipts.begin(), receipts.end(), []( const semantic_action_receipt & r ) {
                return r.request_id == "parent-filter" && r.accepted;
            } ) == 1 );
            CHECK( std::count_if( receipts.begin(), receipts.end(), []( const semantic_action_receipt & r ) {
                return r.request_id == "parent-cancel" && r.accepted;
            } ) == 1 );
            if( mode == "details_child" ) {
                const auto opened = std::find_if( receipts.begin(), receipts.end(),
                []( const semantic_action_receipt & r ) {
                    return r.request_id == "open-child";
                } );
                REQUIRE( opened != receipts.end() );
                CHECK( opened->resulting_frame_id == child_frame->frame_id );
            }
        } else {
            CHECK( descriptors.empty() );
            CHECK( receipts.empty() );
        }
        CHECK( manager.stack().empty() );
        CHECK_FALSE( manager.has_pending_request() );
        CHECK( parent_item->uid().get_value() == parent_uid );
        CHECK( ( *child )->uid().get_value() == child_uid );
        CHECK( u.get_moves() == moves_before );
    }
}

TEST_CASE( "public debug check closes its NPC viewer and recreates World authority",
           "[semantic_surface][npc_viewer_close_067]" )
{
    const std::string mode = GENERATE( "semantic", "keyboard" );
    CAPTURE( mode );
    const std::string run = "npc-viewer-" + mode;
    const auto transport = std::filesystem::temp_directory_path() /
                           ( run + std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) + ".jsonl" );
    std::ofstream( transport, std::ios::binary ).close();
    scoped_environment run_env( "OPENCLAW_HARNESS_RUN_ID", run );
    scoped_environment bound_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", run );
    scoped_environment transport_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", transport.string() );
    on_out_of_scope remove_transport( [&] { std::filesystem::remove( transport ); } );
    semantic_surface_manager &manager = openclaw_harness_semantic_surface_manager();
    REQUIRE( manager.stack().empty() );
    const std::string old_locale = std::setlocale( LC_CTYPE, nullptr );
    REQUIRE( std::setlocale( LC_CTYPE, "en_US.UTF-8" ) != nullptr );
    on_out_of_scope restore_locale( [&] { std::setlocale( LC_CTYPE, old_locale.c_str() ); } );
#if defined(_WIN32)
    const UINT old_codepage = GetConsoleOutputCP();
    REQUIRE( SetConsoleOutputCP( CP_UTF8 ) );
    on_out_of_scope restore_codepage( [&] { SetConsoleOutputCP( old_codepage ); } );

#endif
    if( ImGui::GetCurrentContext() == nullptr ) {
        catacurses::init_interface();
        catacurses::resizeterm();
    }
    restore_on_out_of_scope<bool> restore_test_mode( test_mode );
    test_mode = true;
    const int previous_timeout = inp_mngr.get_timeout();
    inp_mngr.set_timeout( 125 );
    on_out_of_scope cleanup( [&] {
        manager.set_descriptor_observer( {} );
        manager.set_receipt_observer( {} );
        manager.set_transport_observer( {} );
        inp_mngr.set_timeout( previous_timeout );
        catacurses::endwin();
    } );
    clear_avatar();
    clear_map();
    // Install the ordinary game mode through the same native save/load route
    // used by the existing public-turn renderer controls.
    REQUIRE( world_generator->active_world );
    const std::string world_name = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world_name ) );
    clear_avatar();
    clear_map();
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    restore_on_out_of_scope<time_point> restore_turn( calendar::turn );
    g->uquit = QUIT_NO;
    test_mode = false;
    // The ordinary running game has painted its main UI before input. Keep
    // that native renderer owner alive when entering debug's ImGui menus.
    const auto main_ui = g->create_or_get_main_ui_adaptor();
    ui_manager::redraw();
    semantic_surface_manager outer( "unrelated-outer" );
    semantic_surface_manager_session outer_session( outer );
    std::vector<semantic_action_receipt> receipts;
    std::vector<semantic_surface_descriptor> worlds;
    std::optional<semantic_action_request> close_request;
    semantic_surface_descriptor viewer;
    int popups = 0;
    int menus = 0;
    int viewer_publications = 0;
    int close_consumptions = 0;
    int successor_consumptions = 0;
    bool duplicate_checked = false;
    std::thread sender;
    on_out_of_scope join_sender( [&] { if( sender.joinable() )
{
    sender.join();
    }
                                     } );
    const auto append = [&]( const semantic_action_request & request ) {
        std::ofstream file( transport, std::ios::binary | std::ios::app );
        JsonOut json( file );
        json.start_object();
        json.member( "run_id", request.run_id );
        json.member( "surface_id", request.surface_id );
        json.member( "frame_id", request.frame_id );
        json.member( "request_id", request.request_id );
        json.member( "action_id", request.action_id );
        if( request.stable_id ) {
            json.member( "stable_id", *request.stable_id );
        }
        json.end_object();
        file << '\n';
    };
    const auto native_quit = [] {
        const auto &keys = inp_mngr.get_input_for_action( "QUIT", "DISP_NPCS" );
        const auto key = std::find_if( keys.begin(), keys.end(), []( const input_event & event )
        {
            return event.type == input_event_t::keyboard_char && event.sequence.size() == 1 &&
            event.get_first_input() >= 0 && event.get_first_input() < 128;
        } );
        REQUIRE( key != keys.end() );
        REQUIRE( ::ungetch( key->get_first_input() ) != -1 );
    };
    manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
        receipts.push_back( receipt );
        if( receipt.request_id == "viewer-close" && receipt.accepted && !duplicate_checked ) {
            duplicate_checked = true;
            CHECK_FALSE( manager.submit_request( *close_request ) );
        }
    } );
    manager.set_transport_observer( [&]( const semantic_request_transport_event & event ) {
        if( event.event == "request_consumed" && event.request_id == "viewer-close" ) {
            ++close_consumptions;
            CHECK( inp_mngr.get_timeout() == 125 );
        }
        if( event.event == "request_consumed" && event.request_id == "fresh-world-pause" ) {
            ++successor_consumptions;
        }
    } );
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & descriptor ) {
        if( descriptor.kind == "world" ) {
            worlds.push_back( descriptor );
            if( worlds.size() == 1 ) {
                append( { run, descriptor.surface_id, descriptor.frame_id, "debug-check",
                          "world.debug_menu", std::nullopt, {} } );
            } else {
                if( close_request ) {
                    auto stale = *close_request;
                    stale.request_id = "viewer-after-return";
                    REQUIRE( manager.submit_request( stale ) );
                    CHECK_FALSE( manager.consume_top_request() );
                }
                append( { run, descriptor.surface_id, descriptor.frame_id, "fresh-world-pause",
                          "world.pause", std::nullopt, {} } );
            }
        } else if( descriptor.kind == "menu" ) {
            const std::string target = descriptor.payload.at( "text" ) == "Debug Functions" ?
                                       "Info…" : "Check game state";
            const auto action = std::find_if( descriptor.valid_actions.begin(), descriptor.valid_actions.end(),
            [&]( const semantic_action_descriptor & candidate ) {
                return candidate.id == "menu.choose" && candidate.label == target;
            } );
            REQUIRE( action != descriptor.valid_actions.end() );
            append( { run, descriptor.surface_id, descriptor.frame_id, "debug-menu-" + std::to_string( ++menus ),
                      action->id, action->stable_id, {} } );
        } else if( descriptor.kind == "prompt" ) {
            REQUIRE( std::any_of( descriptor.valid_actions.begin(), descriptor.valid_actions.end(),
            []( const semantic_action_descriptor & action ) {
                return action.id == "prompt.cancel";
            } ) );
            CHECK( descriptor.payload.at( "title" ) == "POPUP_WAIT" );
            append( { run, descriptor.surface_id, descriptor.frame_id, "debug-popup-" + std::to_string( ++popups ),
                      "prompt.cancel", std::nullopt, {} } );
        } else if( descriptor.kind == "unsupported" && descriptor.payload.at( "owner" ) == "DISP_NPCS" ) {
            // Bounded unchanged-source countercontrol only. A keyboard escape
            // keeps the failed automated case recoverable; it is never a pass.
            CHECK( descriptor.kind == "npc_viewer" );
            native_quit();
        } else if( descriptor.kind == "npc_viewer" ) {
            ++viewer_publications;
            viewer = descriptor;
            REQUIRE( descriptor.valid_actions.size() == 1 );
            CHECK( descriptor.valid_actions.front().id == "npc_viewer.close" );
            CHECK( descriptor.payload.at( "native_owner" ) == "DISP_NPCS" );
            CHECK( popups == 2 );
            CHECK( worlds.size() == 1 );
            ui_manager::redraw();
            input_context poll( "DISP_NPCS" );
            poll.register_action( "QUIT" );
            CHECK( poll.handle_input( 1 ) == "TIMEOUT" );
            REQUIRE( manager.top() );
            CHECK( manager.top()->surface_id == descriptor.surface_id );
            CHECK( manager.top()->frame_id == descriptor.frame_id );
            if( mode == "keyboard" ) {
                native_quit();
            } else {
                close_request = semantic_action_request{ run, descriptor.surface_id, descriptor.frame_id,
                                                         "viewer-close", "npc_viewer.close", std::nullopt, {} };
                for( int i = 0; i < 5; ++i ) {
                    auto bad = *close_request;
                    bad.request_id = "viewer-bad-" + std::to_string( i );
                    if( i == 0 ) {
                        bad.run_id = "wrong-run";
                    }
                    if( i == 1 ) {
                        bad.frame_id = "stale-frame";
                    }
                    if( i == 2 ) {
                        bad.surface_id = "foreign-owner";
                    }
                    if( i == 3 ) {
                        bad.action_id = "world.move.north";
                    }
                    if( i == 4 ) {
                        bad.stable_id = "not-a-target";
                    }
                    REQUIRE( manager.submit_request( bad ) );
                    CHECK_FALSE( manager.consume_top_request() );
                    CHECK( manager.top()->surface_id == viewer.surface_id );
                }
                sender = std::thread( [ &, request = *close_request] {
                    std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
                    append( request );
                } );
            }
        }
    } );
    get_avatar().set_moves( 100 );
    CHECK_FALSE( g->do_turn() );
    if( sender.joinable() ) {
        sender.join();
    }
    CHECK( popups == 2 );
    CHECK( menus == 2 );
    CHECK( viewer_publications == 1 );
    CHECK( close_consumptions == ( mode == "semantic" ? 1 : 0 ) );
    CHECK( duplicate_checked == ( mode == "semantic" ) );
    CHECK( manager.stack().empty() );
    CHECK( active_semantic_surface_manager() == &outer );
    // The debug check costs no turn: the same public do_turn continues into
    // a fresh World input, whose ordinary pause completes that turn.
    REQUIRE( worlds.size() == 2 );
    CHECK( worlds.back().surface_id != worlds.front().surface_id );
    CHECK( worlds.back().frame_id != worlds.front().frame_id );
    CHECK( successor_consumptions == 1 );
    CHECK( manager.stack().empty() );
    CHECK_FALSE( manager.has_pending_request() );
    if( close_request ) {
        CHECK( std::count_if( receipts.begin(), receipts.end(), []( const semantic_action_receipt & r ) {
            return r.request_id == "viewer-after-return" && !r.accepted &&
                   r.rejection_reason == "wrong_surface";
        } ) == 1 );
        for( int i = 0; i < 5; ++i ) {
            CHECK( std::any_of( receipts.begin(), receipts.end(), [&]( const semantic_action_receipt & r ) {
                return r.request_id == "viewer-bad-" + std::to_string( i ) && !r.accepted;
            } ) );
        }
    }
}


TEST_CASE( "NPC viewer direct entry retains native off mode and bound session lifetime",
           "[semantic_surface][npc_viewer_direct_067]" )
{
    const bool bound = GENERATE( false, true );
    CAPTURE( bound );
    scoped_environment run_env( "OPENCLAW_HARNESS_RUN_ID", bound ? "npc-viewer-direct" : "" );
    scoped_environment bound_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID",
                                  bound ? "npc-viewer-direct" : "" );
    scoped_environment transport_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", "" );
    semantic_surface_manager &manager = openclaw_harness_semantic_surface_manager();
    REQUIRE( active_semantic_surface_manager() == nullptr );
    REQUIRE( manager.stack().empty() );
    if( ImGui::GetCurrentContext() == nullptr ) {
        catacurses::init_interface();
        catacurses::resizeterm();
    }
    restore_on_out_of_scope<bool> restore_test_mode( test_mode );
    test_mode = false;
    const int previous_timeout = inp_mngr.get_timeout();
    inp_mngr.set_timeout( 1 );
    on_out_of_scope cleanup( [&] {
        manager.set_descriptor_observer( {} );
        manager.set_receipt_observer( {} );
        inp_mngr.set_timeout( previous_timeout );
        catacurses::endwin();
    } );
    int publications = 0;
    int accepted = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & descriptor ) {
        ++publications;
        CHECK( bound );
        CHECK( active_semantic_surface_manager() == &manager );
        REQUIRE( descriptor.kind == "npc_viewer" );
        REQUIRE( manager.submit_request( { "npc-viewer-direct", descriptor.surface_id, descriptor.frame_id,
                                           "direct-close", "npc_viewer.close", std::nullopt, {} } ) );
    } );
    manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
        CHECK( receipt.accepted );
        ++accepted;
    } );
    if( !bound ) {
        const auto &keys = inp_mngr.get_input_for_action( "QUIT", "DISP_NPCS" );
        const auto key = std::find_if( keys.begin(), keys.end(), []( const input_event & event ) {
            return event.type == input_event_t::keyboard_char && event.sequence.size() == 1 &&
                   event.get_first_input() >= 0 && event.get_first_input() < 128;
        } );
        REQUIRE( key != keys.end() );
        REQUIRE( ::ungetch( key->get_first_input() ) != -1 );
    }
    g->disp_NPCs();
    CHECK( publications == ( bound ? 1 : 0 ) );
    CHECK( accepted == ( bound ? 1 : 0 ) );
    CHECK( active_semantic_surface_manager() == nullptr );
    CHECK( manager.stack().empty() );
    CHECK_FALSE( manager.has_pending_request() );
}


TEST_CASE( "tended fire query stops or continues real reading and crafts",
           "[activity][fire][semantic_surface]" )
{
    const std::string activity = GENERATE( "reading", "crafting", "cooking" );
    const bool stop = GENERATE( false, true );
    DYNAMIC_SECTION( activity << ( stop ? " stop" : " continue" ) ) {
        const std::string run = "tended-fire-query-" + activity + ( stop ? "-stop" : "-continue" );
        const auto transport = std::filesystem::temp_directory_path() /
                               ( run + std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) + ".jsonl" );
        std::ofstream( transport, std::ios::binary ).close();
        scoped_environment run_env( "OPENCLAW_HARNESS_RUN_ID", run );
        scoped_environment bound_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", run );
        scoped_environment transport_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", transport.string() );
        on_out_of_scope remove_transport( [&] { std::filesystem::remove( transport ); } );
        semantic_surface_manager &manager = openclaw_harness_semantic_surface_manager();
        REQUIRE( manager.stack().empty() );
        const std::string old_locale = std::setlocale( LC_CTYPE, nullptr );
        REQUIRE( std::setlocale( LC_CTYPE, "en_US.UTF-8" ) != nullptr );
        on_out_of_scope restore_locale( [&] { std::setlocale( LC_CTYPE, old_locale.c_str() ); } );
        if( ImGui::GetCurrentContext() == nullptr ) {
            catacurses::init_interface();
            catacurses::resizeterm();
        }
        on_out_of_scope cleanup( [&] {
            manager.set_descriptor_observer( {} );
            manager.set_receipt_observer( {} );
            catacurses::endwin();
        } );
        restore_on_out_of_scope<bool> restore_test_mode( test_mode );
        test_mode = true;
        clear_avatar();
        clear_map_with_vision( -1, 3, false );
        set_time_to_day();
        scoped_weather_override clear_weather( weather_type_id( "clear" ) );
        avatar &u = get_avatar();
        map &here = get_map();
        const tripoint_bub_ms fire = u.pos_bub() + tripoint( 1, 0, 0 );
        const tripoint_bub_ms fuel = u.pos_bub() + tripoint( 0, 1, 0 );
        here.add_field( fire, field_type_id( "fd_fire" ), 1 );
        here.trap_set( fuel, trap_id( "tr_firewood_source" ) );
        here.add_item_or_charges( fuel, item( itype_id( "2x4" ), calendar::turn ) );
        u.wear_item( item( itype_id( "test_backpack" ), calendar::turn ), false );
        if( activity == "reading" ) {
            item_location book = u.i_add( item( itype_id( "novel_western" ), calendar::turn ) );
            REQUIRE( u.read( book ) );
            REQUIRE( u.activity.id() == activity_id( "ACT_READ" ) );
        } else {
            const recipe_id id( activity == "cooking" ? "meat_cooked_test_no_tools" :
                                "makeshift_crowbar_test_no_tools" );
            u.learn_recipe( &id.obj() );
            item component( itype_id( "2x4" ), calendar::turn );
            u.i_add_or_drop( component );
            u.make_craft( id, 1 );
            REQUIRE( u.activity.id() == activity_id( "ACT_CRAFT" ) );
            REQUIRE( u.get_wielded_item() );
        }
        u.acknowledged_tended_fire.reset();
        const auto found = u.activity.get_distractions();
        REQUIRE( found.count( distraction_type::tended_fire ) == 1 );
        const int moves_before = u.activity.moves_left;
        const int avatar_moves_before = u.get_moves();
        int item_before = activity == "reading" ? 0 : u.get_wielded_item()->item_counter;
        const std::string request_id = run + "-answer";
        int accepted = 0;
        bool submitted = false;
        manager.set_receipt_observer( [&]( const semantic_action_receipt &receipt ) {
            if( receipt.request_id == request_id && receipt.accepted ) {
                ++accepted;
            }
        } );
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor &descriptor ) {
            if( descriptor.kind == "activity_distraction" && !submitted ) {
                submitted = true;
                CHECK( descriptor.payload.at( "distraction_type" ) == "tended_fire" );
                CHECK( manager.submit_request( { run, descriptor.surface_id, descriptor.frame_id,
                                                 request_id, stop ? "activity.stop" : "activity.continue",
                                                 std::nullopt, {} } ) );
            }
        } );
        test_mode = false;
        CHECK( g->cancel_activity_or_ignore_query( distraction_type::tended_fire,
                found.at( distraction_type::tended_fire ) ) == stop );
        CHECK( submitted );
        CHECK( accepted == 1 );
        CHECK( here.get_field_intensity( fire, field_type_id( "fd_fire" ) ) == 1 );
        if( stop ) {
            CHECK_FALSE( u.activity );
            CHECK_FALSE( u.acknowledged_tended_fire );
            CHECK( u.get_moves() == avatar_moves_before );
            if( activity != "reading" ) {
                REQUIRE( u.get_wielded_item() );
                CHECK( u.get_wielded_item()->item_counter == item_before );
            }
        } else {
            REQUIRE( u.activity );
            CHECK( u.acknowledged_tended_fire == here.get_abs( fire ) );
            CHECK( u.activity.get_distractions().count( distraction_type::tended_fire ) == 0 );
            u.set_moves( 100 );
            u.activity.do_turn( u );
            REQUIRE( u.activity );
            if( activity == "reading" ) {
                CHECK( u.activity.moves_left < moves_before );
            } else {
                REQUIRE( u.get_wielded_item() );
                CHECK( u.get_wielded_item()->item_counter > item_before );
            }
        }
        u.cancel_activity();
        here.trap_set( fuel, trap_id( "tr_null" ) );
    }
}


#endif
