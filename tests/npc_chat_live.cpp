#if defined(TILES) && defined(__APPLE__)
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <optional>
#include <string>

#include "avatar.h"
#include "cached_options.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "game.h"
#include "map.h"
#include "mission.h"
#include "npc.h"
#include "npc_chat.h"
#include "options.h"
#include "options_helpers.h"
#include "output.h"
#include "panels.h"
#include "path_info.h"
#include "radio_memory.h"
#include "sdl_renderer_recovery.h"
#include "sdltiles.h"
#include "semantic_surface.h"
#include "ui_manager.h"
#include "worldfactory.h"

namespace
{
void capture_dialogue( const std::string &path )
{
    display_buffer_draw_scope buffer;
    REQUIRE( buffer.should_draw() );
    SDL_Renderer *target = get_sdl_renderer().get();
    SDL_Rect original;
    REQUIRE( SDL_GetRenderViewport( target, &original ) );
    // Restrict the game's screenshot helper to the dialogue window.
    const auto &panels = panel_manager::get_manager();
    SDL_Rect dialog = original;
    dialog.w -= fontwidth * ( panels.get_width_left() + panels.get_width_right() );
    REQUIRE( dialog.w > 0 );
    REQUIRE( SDL_SetRenderViewport( target, &dialog ) );
    on_out_of_scope restore_viewport( [&]() {
        SDL_SetRenderViewport( target, &original );
    } );
    REQUIRE( save_screenshot( path ) );
}
} // namespace

// Opt-in real providers only. Exercise the saved encounter without saving changes,
// echoing dialogue or granting a successful inference for the native fallback.
TEST_CASE( "Crossroads conversation and native barter", "[.][saved_world_replay][live_crossroads]" )
{
    // test_main normally deletes the active test world on success.
    on_out_of_scope detach( []() {
        world_generator->set_active_world( nullptr );
    } );
    const char *quest_dir = std::getenv( "CROSSROADS_QUEST_DIR" );
    if( quest_dir ) {
        REQUIRE( PATH_INFO::user_dir().find( ".userdata/npc-chat/experience/quest." ) == 0 );
    } else {
        REQUIRE( PATH_INFO::user_dir() == ".userdata/npc-chat/" );
    }
    const char *selected = std::getenv( "CROSSROADS_LIVE" );
    REQUIRE( selected );
    const std::string provider( selected );
    const bool local = provider == "ollama" || provider == "openvino";
    REQUIRE( ( local || provider == "api" || provider == "chatgpt" ) );
    REQUIRE( g->load( "Crossroads" ) );
    const override_option backend( "LLM_INTENT_BACKEND", provider );
    REQUIRE( get_option<std::string>( "LLM_INTENT_BACKEND" ) == provider );
    const char *capture = std::getenv( "CROSSROADS_PNG" );
    if( capture || quest_dir ) {
        REQUIRE( provider == "api" );
        REQUIRE( get_option<std::string>( "LLM_INTENT_API_MODEL" ) == "gpt-6-luna" );
    }
    REQUIRE_FALSE( get_option<bool>( "DEBUG_LLM_INTENT_LOG" ) );
    REQUIRE( get_option<std::string>( "LLM_INTENT_PYTHON" ).find( "runtime/dialogue/bin/python" ) !=
             std::string::npos );
    if( provider == "ollama" ) {
        REQUIRE( npc_chat::local_backend( provider, get_option<std::string>( "LLM_INTENT_OLLAMA_URL" ),
                                          get_option<std::string>( "LLM_INTENT_OLLAMA_MODEL" ) ) );
    }
    get_map().build_map_cache( 0 );
    npc *who = nullptr;
    for( npc &n : g->all_npcs() ) {
        if( n.name == "Robin Brook" && n.pos_bub() == get_avatar().pos_bub() + point::east ) {
            who = &n;
        }
    }
    REQUIRE( who );
    REQUIRE( npc_chat::random_actor( *who ) );
    REQUIRE( npc_chat::portrait( *who ).size() == 28 * 12 + 11 );
    const std::string key = npc_chat::memory_key( *who, local );
    const auto initial = radio_memory::prepare( key );
    REQUIRE_FALSE( initial.recent.empty() );
    const uint64_t previous = initial.recent.back().sequence;
    const auto original_anger = who->op_of_u.anger;
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    if( capture || quest_dir ) {
        renderer_recovery_test_support::set_scaling_and_resize_window( 1, quest_dir ? 1104 : 976,
                quest_dir ? 832 : 768 );
        renderer_coordinator.drain_pending();
    }
    semantic_surface_manager manager( "crossroads" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int sent = 0;
    const auto send = [&]( const semantic_surface_descriptor & frame, const std::string & action,
    const std::string &line = "" ) {
        std::map<std::string, std::string> params;
        if( !line.empty() ) {
            params["text"] = line;
        }
        REQUIRE( ++sent < 20 );
        REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                           std::to_string( sent ), action, std::nullopt, params } ) );
    };
    if( quest_dir ) {
        // Only the CAOL public voice and the saved, item-based Crossroads job.
        REQUIRE( get_option<std::string>( "LLM_INTENT_API_PROVIDER" ) == "openai" );
        mission *job = npc_chat::offer( *who );
        REQUIRE( job );
        REQUIRE( job->get_type().goal == MGOAL_FIND_ITEM );
        REQUIRE( job->get_item_id() == itype_id( "american_flag" ) );
        REQUIRE( job->get_item_count() == 1 );
        REQUIRE_FALSE( job->has_target() );
        REQUIRE( who->chatbin.missions_assigned.empty() );
        REQUIRE( get_avatar().get_active_missions().empty() );
        int phase = 0;
        uint64_t seq = previous;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor &frame ) {
            REQUIRE( frame.kind == "npc_chat" );
            if( frame.payload.at( "waiting" ) == "true" ) {
                return;
            }
            const bool offered = std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor &a ) {
                return a.id == "npc_chat.accept" && a.enabled;
            } );
            REQUIRE( offered == ( phase == 1 || phase == 2 ) );
            const auto memory = radio_memory::prepare( key );
            REQUIRE_FALSE( memory.recent.empty() );
            const auto &last = memory.recent.back();
            if( phase < 3 ) {
                REQUIRE_FALSE( job->is_assigned() );
                REQUIRE( who->chatbin.missions_assigned.empty() );
                REQUIRE( get_avatar().get_active_missions().empty() );
                REQUIRE( npc_chat::offer( *who ) == job );
            }
            if( phase > 0 ) {
                REQUIRE( last.sequence > seq );
                seq = last.sequence;
                REQUIRE_FALSE( last.from_player );
                REQUIRE( last.meeting_event == ( phase == 3 ) );
                if( !last.meeting_event ) {
                    REQUIRE( frame.payload.at( "history" ).find( last.text ) != std::string::npos );
                }
                ui_manager::invalidate_all_ui_adaptors();
                ui_manager::redraw();
                refresh_display();
                const char *name = phase == 1 ? "offer" : phase == 2 ? "followup" : "accepted";
                capture_dialogue( std::string( quest_dir ) + "/" + name + ".png" );
                std::cerr << "\nLIVE " << name << " job #" << job->get_id() << " pending " << offered
                          << " active " << get_avatar().get_active_missions().size() << "\n";
            }
            switch( phase++ ) {
                case 0:
                    send( frame, "npc_chat.say", "Any work? Tell me what you need and why. I haven't said yes." );
                    break;
                case 1:
                    send( frame, "npc_chat.say",
                          "Where should I look? And how many do you need? I'm still thinking it over." );
                    break;
                case 2:
                    send( frame, "npc_chat.accept" );
                    break;
                case 3:
                    REQUIRE( job->get_assigned_player_id() == get_avatar().getID() );
                    REQUIRE( job->in_progress() );
                    REQUIRE( who->chatbin.missions_assigned.size() == 1 );
                    REQUIRE( who->chatbin.missions_assigned.front() == job );
                    REQUIRE( get_avatar().get_active_missions().size() == 1 );
                    REQUIRE( get_avatar().get_active_missions().front() == job );
                    send( frame, "npc_chat.leave" );
                    break;
                default:
                    FAIL( "Unexpected quest turn" );
            }
        } );
        g->chat( who->pos_bub() );
        REQUIRE( phase == 4 );
        std::cerr << "LIVE Crossroads quest confirmed, save unchanged\n";
        return;
    }
    if( provider == "ollama" ) {
        for( const bool cancel : {
                 true, false
             } ) {
            std::optional<override_option> changed;
            bool began = false;
            bool preview = false;
            manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & frame ) {
                REQUIRE( frame.kind == "npc_chat" );
                if( !began ) {
                    began = true;
                    send( frame, "npc_chat.say", cancel ? "You are a liar." : "Can we trade?" );
                } else if( frame.payload.at( "waiting" ) == "true" ) {
                    if( !preview && !frame.payload.at( "preview" ).empty() ) {
                        preview = true;
                        if( cancel ) {
                            send( frame, "npc_chat.leave" );
                        } else {
                            changed.emplace( "LLM_INTENT_BACKEND", "api" );
                        }
                    }
                } else {
                    REQUIRE( changed.has_value() );
                    send( frame, "npc_chat.leave" );
                }
            } );
            g->chat( who->pos_bub() );
            REQUIRE( preview );
            REQUIRE( who->op_of_u.anger == original_anger );
            REQUIRE( radio_memory::prepare( key ).recent.back().sequence == previous );
            std::cerr << "\nLIVE " << ( cancel ? "cancelled" : "stale" ) << " preview discarded\n";
        }
    }
    const std::string remark = "I set out my sister's chipped blue mug again this morning. "
                               "Buried her three weeks ago. Still poured hers first.";
    const std::string barter = "Mind if I take a look through what you'd be willing to swap with me?";
    const std::string confession = "About my sister. There was room for her in the truck. "
                                   "I looked her in the eye and told her there wasn't.";
    std::string surface;
    int turn = 0;
    int trades = 0;
    bool before = false;
    bool returned = false;
    uint64_t sequence = previous;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & frame ) {
        if( frame.kind == "dialogue" ) {
            std::cerr << "LIVE native fallback on turn " << turn << "\n";
            send( frame, "dialogue.cancel" );
            return;
        }
        if( frame.kind == "inventory" ) {
            REQUIRE( before );
            REQUIRE( ++trades == 1 );
            REQUIRE( frame.payload.count( "trade_rows" ) );
            std::cerr << "LIVE native trade opened once after reply\n";
            send( frame, "inventory.cancel" );
            return;
        }
        REQUIRE( frame.kind == "npc_chat" );
        if( surface.empty() ) {
            surface = frame.surface_id;
        }
        REQUIRE( surface == frame.surface_id );
        const bool waiting = frame.payload.at( "waiting" ) == "true";
        if( waiting && ( turn != 2 || before || frame.payload.at( "preview" ) != "Opening trade…" ) ) {
            return;
        }
        if( turn == 0 ) {
            ++turn;
            send( frame, "npc_chat.say", remark );
            return;
        }
        const auto history = radio_memory::prepare( key );
        REQUIRE( history.recent.size() >= 2 );
        const auto &last = history.recent.back();
        REQUIRE_FALSE( last.from_player );
        REQUIRE_FALSE( last.meeting_event );
        REQUIRE_FALSE( last.text.empty() );
        REQUIRE( last.text.find( '|' ) == std::string::npos );
        REQUIRE( frame.payload.at( "history" ).find( last.text ) != std::string::npos );
        const auto &line = turn == 1 ? remark : turn == 2 ? barter : confession;
        REQUIRE( history.recent[history.recent.size() - 2].text == line );
        if( turn == 1 ) {
            for( const auto &action : frame.valid_actions ) {
                CHECK( action.id != "npc_chat.accept" );
            }
            REQUIRE( last.sequence > sequence );
            sequence = last.sequence;
            std::cerr << "LIVE reply to in-character remark displayed\n";
            ++turn;
            send( frame, "npc_chat.say", barter );
        } else if( waiting ) {
            REQUIRE( last.sequence > sequence );
            sequence = last.sequence;
            before = true;
            std::cerr << "LIVE barter reply displayed\n";
            if( capture ) {
                // The game just presented the completed line. No inventory has opened yet.
                REQUIRE( trades == 0 );
                capture_dialogue( capture );
                std::cerr << "LIVE save_screenshot captured native dialogue before barter\n";
            }
        } else if( turn == 2 ) {
            REQUIRE( last.sequence == sequence );
            REQUIRE( trades == 1 );
            returned = true;
            ++turn;
            send( frame, "npc_chat.say", confession );
        } else {
            REQUIRE( last.sequence > sequence );
            for( const auto &action : frame.valid_actions ) {
                CHECK( action.id != "npc_chat.accept" );
            }
            std::cerr << "LIVE reply to confession after barter displayed\n";
            ++turn;
            send( frame, "npc_chat.leave" );
        }
    } );
    std::cerr << "\nLIVE checking " << provider << "\n";
    g->chat( who->pos_bub() );
    REQUIRE( returned );
    REQUIRE( turn == 4 );
    REQUIRE( trades == 1 );
    std::cerr << "LIVE returned to same conversation, save unchanged\n";
}
#endif
