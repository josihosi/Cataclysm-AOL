#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "basecamp.h"
#include "bodypart.h"
#include "calendar.h"
#include "cached_options.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "dialogue.h"
#include "faction.h"
#include "game.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "item.h"
#include "item_location.h"
#include "item_pocket.h"
#include "llm_prompt_sections.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "mission.h"
#include "npc.h"
#include "npc_chat.h"
#include "npc_chat_trials.h"
#include "npc_promises.h"
#include "npctalk.h"
#include "options_helpers.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "radio_memory.h"
#include "radio_ui.h"
#include "recipe.h"
#include "sdl_renderer_recovery.h"
#include "semantic_surface.h"
#include "talker.h"
#include "type_id.h"
#include "ui_manager.h"
#include "worldfactory.h"

TEST_CASE( "in-person speech cannot grant consent or execute arbitrary tools",
           "[npc_chat][nogame]" )
{
    const std::vector<npc_chat::choice> allowed = {
        { "drop", {}, "TALK_MUG" }, { "surrender", {}, "TALK_MUG" }
    };
    CHECK( npc_chat::interpret( "Easy, easy", "Okay.|surrender", allowed ).intent.empty() );
    CHECK( npc_chat::interpret( "I won't drop my weapon", "Okay.|drop", allowed ).intent.empty() );
    CHECK( npc_chat::interpret( "Trade", "Fine.|trade", allowed ).intent.empty() );
    CHECK( npc_chat::interpret( "I surrender", "Fine.", allowed ).intent == "surrender" );
    CHECK( npc_chat::interpret( "I drop my weapon.", "Fine.", allowed ).intent == "drop" );
    CHECK_FALSE( npc_chat::local_backend( "api", "", "" ) );
    CHECK_FALSE( npc_chat::local_backend( "chatgpt", "", "" ) );
    CHECK_FALSE( npc_chat::local_backend( "ollama", "http://localhost@outside", "gemma" ) );
    CHECK_FALSE( npc_chat::local_backend( "ollama", "http://localhost:11434", "gemma:cloud" ) );
    CHECK( npc_chat::local_backend( "ollama", "http://127.0.0.1:11434", "gemma" ) );
    CHECK_FALSE( npc_chat::local_backend( "ollama", "http://fixture.invalid", "synthetic" ) );
    CHECK_FALSE( npc_chat::local_backend( "openvino", "https://fixture.invalid", "" ) );
}

TEST_CASE( "unsupported action annotations stay out of speech", "[npc_chat][nogame]" )
{
    const auto hand_in = npc_chat::interpret( "Here it is.", "Thanks. [HAND_IN: American flag]", {} );
    CHECK( hand_in.speech == "Thanks." );
    CHECK( hand_in.intent.empty() );
    CHECK( npc_chat::interpret( "Take it.", "[ACCEPT_ITEM]", {} ).speech.empty() );
    CHECK( npc_chat::interpret( "Read it.", "It says [OPEN].", {} ).speech == "It says [OPEN]." );
    CHECK( npc_chat::interpret( "Read it.", "Locker [23].", {} ).speech == "Locker [23]." );
    const std::vector<npc_chat::choice> offers = { { "trade", {}, "TALK_FRIEND" } };
    CHECK( npc_chat::interpret( "Let's barter.", "|trade", offers ).intent.empty() );
    CHECK( npc_chat::interpret( "Stay here.", "|order|guard", offers ).speech.empty() );
    const auto trade = npc_chat::interpret( "Let's barter.", "Sure. [OPEN_TRADE]|trade", offers );
    CHECK( trade.speech == "Sure." );
    CHECK( trade.intent == "trade" );
}

TEST_CASE( "original actors keep their histories and individual memories", "[npc_chat][nogame]" )
{
    const auto robin = npc_chat::original_card( character_id( 2 ) );
    CHECK( robin.find( "ceramic bird in six pieces" ) != std::string::npos );
    CHECK( robin.find( "remember being broken" ) != std::string::npos );
    CHECK( robin.find( "pad of your thumb" ) != std::string::npos );
    const auto morgan = npc_chat::original_card( character_id( 3 ) );
    CHECK( morgan.find( "chair with a short leg" ) != std::string::npos );
    CHECK( morgan.find( "bus timetable" ) != std::string::npos );
    const auto performer = npc_chat::original_card( character_id( 1 ) );
    CHECK( performer.find( "tin of lentils" ) != std::string::npos );
    CHECK( performer.find( "nine voices" ) != std::string::npos );
    std::set<std::string> seen;
    for( int i = 1; i <= 9; ++i ) {
        CHECK( seen.insert( npc_chat::original_card( character_id( i ) ) ).second );
    }
}

#if defined(TILES)
namespace
{
#if defined(_WIN32)
constexpr char provider_exe[] = "tests/.build/chat/npc_chat_providers.exe";
#else
constexpr char provider_exe[] = "tests/npc_chat_providers.py";
#endif

npc &prepare_neighbor()
{
    clear_avatar();
    clear_map();
    avatar &u = get_avatar();
    map &here = get_map();
    u.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    auto actor = make_shared_fast<npc>();
    actor->randomize();
    actor->spawn_at_precise( here.get_abs( tripoint_bub_ms( 61, 60, 0 ) ) );
    overmap_buffer.insert_npc( actor );
    g->load_npcs();
    npc &who = *actor;
    clear_character( who, true );
    who.name = "Robin Brook";
    who.setpos( here, tripoint_bub_ms( 61, 60, 0 ), false );
    who.set_fac( faction_id( "no_faction" ) );
    who.chatbin.first_topic = "TALK_STRANGER_NEUTRAL";
    who.set_attitude( NPCATT_NULL );
    who.op_of_u = npc_opinion();
    set_time_to_day();
    here.build_map_cache( 0 );
    REQUIRE( who.is_active() );
    REQUIRE( u.sees( here, who.pos_bub( here ) ) );
    REQUIRE( npc_chat::random_actor( who ) );
    return who;
}
} // namespace

TEST_CASE( "the patient remembers who actually finished applying a bandage",
           "[.][npc_chat_handoff][isolated_process]" )
{
    npc &who = prepare_neighbor();
    avatar &u = get_avatar();
    const bodypart_id arm( "arm_l" );
    const efftype_id bandaged( "bandaged" );
    who.apply_damage( nullptr, arm, 20 );
    const item_location dressing = u.i_add( item( itype_id( "bandages" ) ) );
    REQUIRE( dressing );
    const auto receipts = [&]( bool local ) {
        const auto history = radio_memory::prepare( npc_chat::memory_key( who, local ) );
        return std::count_if( history.recent.begin(), history.recent.end(),
        []( const radio_memory::turn & t ) {
            return t.meeting_event && t.text.find( "putting a bandage on you" ) != std::string::npos;
        } );
    };
    u.assign_activity( firstaid_activity_actor( 500, dressing->tname(), who.getID() ) );
    u.activity.targets.emplace_back( dressing );
    u.activity.str_values.emplace_back( arm.id().c_str() );
    CHECK( receipts( true ) == 0 );
    CHECK( receipts( false ) == 0 );
    SECTION( "cancelled before completion" ) {
        u.cancel_activity();
        CHECK_FALSE( who.has_effect( bandaged, arm ) );
        CHECK( receipts( true ) == 0 );
        CHECK( receipts( false ) == 0 );
    }
    SECTION( "awake during treatment" ) {
        REQUIRE_FALSE( who.in_sleep_state() );
        const std::string key = npc_chat::memory_key( who, false );
        radio_memory::append( key, true, "Let me wrap that arm." );
        radio_memory::append( key, false, "I will hold still." );
        process_activity( u );
        REQUIRE( who.has_effect( bandaged, arm ) );
        CHECK( receipts( true ) == 1 );
        CHECK( receipts( false ) == 1 );
        const auto context = [&]() {
            return npc_chat::prompt_for( who, talk_topic( "TALK_ALLY_SOCIAL" ), "Hi.", {}, "",
                                         radio_memory::prepare( key ), "Did I help?", false );
        };
        const auto prompt = context();
        REQUIRE( prompt.size() == 4 );
        CHECK( prompt.front().second.find( "after your last exchange and before the current message.\n"
                                           "- The player finished putting a bandage on you." ) != std::string::npos );
        CHECK( prompt[1].second == "Let me wrap that arm." );
        CHECK( prompt[2].second == "I will hold still." );
        CHECK( prompt[3].second == "Did I help?" );
        radio_memory::append( key, true, "Did I help?" );
        radio_memory::append( key, false, "Yes." );
        const auto later = context();
        CHECK( later.front().second.find( "putting a bandage on you" ) != std::string::npos );
        CHECK( later.front().second.find( "after your last exchange" ) == std::string::npos );
    }
    SECTION( "an existing dressing does not identify the healer to a sleeping patient" ) {
        who.add_effect( efftype_id( "sleep" ), 1_hours );
        REQUIRE( who.in_sleep_state() );
        process_activity( u );
        REQUIRE( who.has_effect( bandaged, arm ) );
        CHECK( receipts( true ) == 0 );
        CHECK( receipts( false ) == 0 );
    }
}

TEST_CASE( "only a completed handoff enters both personal histories",
           "[.][npc_chat_handoff][isolated_process]" )
{
    const override_option enabled( "LLM_INTENT_ENABLE", "false" );
    npc &who = prepare_neighbor();
    who.set_fac( faction_id( "your_followers" ) );
    who.set_attitude( NPCATT_FOLLOW );
    who.chatbin.first_topic = "TALK_FRIEND";
    avatar &u = get_avatar();
    REQUIRE( u.wear_item( item( itype_id( "debug_backpack" ) ) ) );
    REQUIRE( who.wear_item( item( itype_id( "debug_backpack" ) ) ) );
    const itype_id coat( "coat_winter" );
    const item_location jacket = u.i_add( item( coat ) );
    REQUIRE( jacket );
    const std::string jacket_id = std::to_string( jacket->uid().get_value() );
    const auto receipts = [&]( bool local ) {
        const auto history = radio_memory::prepare( npc_chat::memory_key( who, local ) );
        return std::count_if( history.recent.begin(), history.recent.end(),
        []( const radio_memory::turn & t ) {
            return t.meeting_event && t.text.find( "puffer jacket for safekeeping" ) != std::string::npos;
        } );
    };
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "chat-handoff" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int sent = 0;
    for( bool take : {
             false, true
         } ) {
        bool started = false;
        bool picker = false;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            std::string action;
            std::optional<std::string> ref;
            if( f.kind == "npc_chat" ) {
                action = started ? "npc_chat.leave" : "npc_chat.hold";
                started = true;
            } else {
                REQUIRE( f.kind == "inventory" );
                picker = true;
                action = "inventory.cancel";
                if( take ) {
                    // A bag can include its sole content in its own label.
                    action = "inventory.select";
                    ref = jacket_id;
                    REQUIRE( std::any_of( f.valid_actions.begin(), f.valid_actions.end(),
                    [&]( const semantic_action_descriptor & a ) {
                        return a.enabled && a.id == action && a.stable_id == jacket_id;
                    } ) );
                }
            }
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               std::to_string( ++sent ), action, ref, {} } ) );
        } );
        g->chat( who.pos_bub() );
        manager.set_descriptor_observer( {} );
        REQUIRE( picker );
        CHECK( u.amount_of( coat ) == ( take ? 0 : 1 ) );
        CHECK( who.amount_of( coat ) == ( take ? 1 : 0 ) );
        CHECK( receipts( true ) == ( take ? 1 : 0 ) );
        CHECK( receipts( false ) == ( take ? 1 : 0 ) );
    }
}

TEST_CASE( "typed dialogue drives the native trade and quest owners",
           "[.][npc_chat_ui][isolated_process]" )
{
    static constexpr char browse[] = "Can I look through what you are willing to trade?";
    npc &who = prepare_neighbor();
    const auto id = who.getID();
    const std::string key = npc_chat::memory_key( who );
    mission *quest = mission::reserve_new( mission_type_id( "MISSION_GET_FLAG" ), id );
    REQUIRE( quest );
    who.add_new_mission( quest );
    const std::string face = npc_chat::portrait( who );
    const std::string actor = npc_chat::original_card( id );
    REQUIRE( face.size() == 28 * 12 + 11 );
    const override_option backend( "LLM_INTENT_BACKEND", "ollama" );
    const override_option model( "LLM_INTENT_OLLAMA_MODEL", "synthetic" );
    const override_option python( "LLM_INTENT_PYTHON", provider_exe );
    const override_option enabled( "LLM_INTENT_ENABLE", "true" );
    {
        software_render_fixture renderer;
        REQUIRE( renderer.available() );
        renderer_recovery_test_support::setup_software_ui();
        semantic_surface_manager manager( "npc-chat" );
        semantic_surface_manager_session session( manager );
        int step = -2;
        int sent = 0;
        int trades = 0;
        bool before_trade = false;
        const auto start = std::chrono::steady_clock::now();
        manager.set_receipt_observer( []( const semantic_action_receipt & receipt ) {
            INFO( receipt.rejection_reason );
            REQUIRE( receipt.accepted );
        } );
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & frame ) {
            INFO( step );
            INFO( frame.kind );
            REQUIRE( std::chrono::steady_clock::now() - start < std::chrono::seconds( 15 ) );
            const auto send = [&]( const std::string & action, const std::string &text = "" ) {
                std::map<std::string, std::string> params;
                if( !text.empty() ) {
                    params["text"] = text;
                }
                REQUIRE( ++sent < 20 );
                REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                                   std::to_string( sent ), action, std::nullopt, params } ) );
            };
            if( frame.kind == "inventory" ) {
                CHECK( before_trade );
                CHECK( ++trades == 1 );
                CHECK( frame.payload.count( "trade_rows" ) );
                send( "inventory.cancel" );
                return;
            }
            if( frame.kind == "dialogue" ) {
                REQUIRE( step == 7 );
                send( "dialogue.cancel" );
                ++step;
                return;
            }
            REQUIRE( frame.kind == "npc_chat" );
            const bool waiting = frame.payload.at( "waiting" ) == "true";
            const bool can_accept = std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor & a ) {
                return a.id == "npc_chat.accept";
            } );
            if( waiting ) {
                if( step == -1 ) {
                    if( frame.payload.at( "preview" ).empty() ) {
                        return;
                    }
                    REQUIRE( frame.payload.at( "preview" ).find( '|' ) == std::string::npos );
                    send( "npc_chat.leave" );
                    ++step;
                    return;
                }
                if( frame.payload.at( "history" ).find( "Take a look." ) != std::string::npos ) {
                    CHECK( frame.payload.at( "history" ).find( "\"" + std::string( browse ) + "\"" ) !=
                           std::string::npos );
                    CHECK( frame.payload.at( "history" ).find( "\"Take a look.\"" ) != std::string::npos );
                    before_trade = true;
                }
                return;
            }
            CHECK( can_accept == ( step == 2 ) );
            switch( step++ ) {
                case -2:
                    send( "npc_chat.say", browse );
                    break;
                case 0:
                    // The frame hook below types into the actual draft and presses Enter.
                    break;
                case 1:
                    CHECK( trades == 1 );
                    send( "npc_chat.say", "Any work?" );
                    break;
                case 2:
                    REQUIRE_FALSE( quest->is_assigned() );
                    send( "npc_chat.accept" );
                    break;
                case 3:
                    REQUIRE( quest->get_assigned_player_id() == get_avatar().getID() );
                    send( "npc_chat.say", "You are a liar." );
                    break;
                case 4:
                    CHECK( who.op_of_u.anger == 1 );
                    send( "npc_chat.say", "You are a liar." );
                    break;
                case 5:
                    send( "npc_chat.say", "You are great." );
                    break;
                case 6:
                    CHECK( who.op_of_u.anger == 1 );
                    CHECK( who.op_of_u.trust == 0 );
                    send( "npc_chat.say", "offline" );
                    break;
                default:
                    FAIL( "Unexpected chat turn" );
            }
        } );
        restore_on_out_of_scope<bool> mode( test_mode );
        test_mode = false;
        g->chat( who.pos_bub() );
        REQUIRE( step == 0 );
        CHECK( trades == 0 );
        CHECK( radio_memory::prepare( key ).recent.empty() );
        int typing = 0;
        ImGuiContextHook keyboard;
        keyboard.Type = ImGuiContextHookType_NewFramePre;
        keyboard.UserData = &typing;
        keyboard.Callback = []( ImGuiContext * ctx, ImGuiContextHook * hook ) {
            int &phase = *static_cast<int *>( hook->UserData );
            ImGuiIO &io = ctx->IO;
            if( phase == 0 && io.WantTextInput ) {
                io.AddInputCharactersUTF8( browse );
                ++phase;
            } else if( phase == 1 ) {
                io.AddKeyEvent( ImGuiKey_Enter, true );
                ++phase;
            } else if( phase == 2 ) {
                io.AddKeyEvent( ImGuiKey_Enter, false );
                ++phase;
            }
        };
        const auto hook = ImGui::AddContextHook( ImGui::GetCurrentContext(), &keyboard );
        on_out_of_scope detach( [&]() {
            ImGui::RemoveContextHook( ImGui::GetCurrentContext(), hook );
        } );
        g->chat( who.pos_bub() );
        REQUIRE( step == 8 );
        REQUIRE( typing == 3 );
    }
    const std::string job = quest->get_type().tname();
    const auto promise = [&]( const std::string & line ) {
        return npc_chat::react( who, line, npc_chat::interpret( line, "Okay.|react|trust|" + line, {} ) );
    };
    CHECK( promise( "I will never " + job ).empty() );
    CHECK_FALSE( promise( "I promise to " + job ).empty() );
    CHECK( promise( "I'll " + job ).empty() );
    CHECK( who.op_of_u.trust == 1 );
    const auto context = radio_memory::prepare( key );
    REQUIRE( context.recent.size() == 11 );
    CHECK( std::count_if( context.recent.begin(), context.recent.end(),
    []( const radio_memory::turn & t ) {
        return t.meeting_event;
    } ) == 1 );
    CHECK( context.recent.front().text == browse );
    const std::string world = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world ) );
    npc *loaded = g->find_npc( id );
    REQUIRE( loaded );
    CHECK( npc_chat::portrait( *loaded ) == face );
    CHECK( npc_chat::original_card( loaded->getID() ) == actor );
    CHECK( loaded->op_of_u.anger == 1 );
    CHECK( loaded->op_of_u.trust == 1 );
    const auto reloaded = radio_memory::prepare( npc_chat::memory_key( *loaded ) );
    REQUIRE( reloaded.recent.size() == context.recent.size() );
    CHECK( reloaded.recent.back().text == context.recent.back().text );
    CHECK( npc_chat::react( *loaded, "You are a liar.", { "", "", "anger", "You are a liar." } ).empty() );
}

namespace
{
// One visit is a sequence of idle frames. Waiting frames cannot advance the script.
struct chat_controls_fixture {
    using frame = semantic_surface_descriptor;
    using step = std::function<void( const frame & )>;

    const override_option backend{ "LLM_INTENT_BACKEND", "ollama" };
    const override_option model{ "LLM_INTENT_OLLAMA_MODEL", "synthetic" };
    const override_option python{ "LLM_INTENT_PYTHON", provider_exe };
    npc &who = prepare_neighbor();
    mission *quest = mission::reserve_new( mission_type_id( "MISSION_GET_FLAG" ), who.getID() );
    const std::string key = npc_chat::memory_key( who );
    software_render_fixture renderer;
    semantic_surface_manager manager{ "chat-controls" };
    semantic_surface_manager_session session{ manager };
    restore_on_out_of_scope<bool> mode{ test_mode };
    int sent = 0;

    chat_controls_fixture() {
        REQUIRE( quest );
        who.add_new_mission( quest );
        REQUIRE( renderer.available() );
        renderer_recovery_test_support::setup_software_ui();
        test_mode = false;
    }

    void visit( const std::vector<step> &script ) {
        size_t index = 0;
        manager.set_descriptor_observer( [&]( const frame &f ) {
            if( f.kind == "npc_chat" && f.payload.at( "waiting" ) == "true" ) {
                return;
            }
            INFO( index );
            INFO( f.kind );
            REQUIRE( index < script.size() );
            script[index++]( f );
        } );
        g->chat( who.pos_bub() );
        manager.set_descriptor_observer( {} );
        REQUIRE( index == script.size() );
    }

    void send( const frame &f, const std::string &action, const std::string &line = "" ) {
        std::map<std::string, std::string> params;
        if( !line.empty() ) {
            params["text"] = line;
        }
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                           std::to_string( ++sent ), action, std::nullopt, params } ) );
    }

    static bool offered( const frame &f ) {
        return std::any_of( f.valid_actions.begin(), f.valid_actions.end(),
        []( const semantic_action_descriptor &a ) {
            return a.id == "npc_chat.accept";
        } );
    }

    step say( const std::string &line, std::optional<bool> expect_offer = std::nullopt ) {
        return [this, line, expect_offer]( const frame &f ) {
            INFO( line );
            REQUIRE( f.kind == "npc_chat" );
            REQUIRE_FALSE( quest->is_assigned() );
            if( expect_offer ) {
                REQUIRE( offered( f ) == *expect_offer );
            }
            send( f, "npc_chat.say", line );
        };
    }
};
} // namespace

TEST_CASE_METHOD( chat_controls_fixture, "a camp question gets one live answer even without a tool",
                  "[.][npc_chat_camp_inquiry][isolated_process]" )
{
    const tripoint_abs_omt origin( 1709, 1709, 0 );
    overmap_buffer.ter_set( origin, oter_id( "field" ) );
    get_map().add_camp( origin, "faction_camp", false );
    const auto site = overmap_buffer.find_camp( origin.xy() );
    REQUIRE( site.has_value() );
    REQUIRE( *site );
    on_out_of_scope cleanup( [&]() {
        who.assigned_camp.reset();
        overmap_buffer.remove_camp( origin.xy() );
    } );
    basecamp &camp = **site;
    camp.set_owner( faction_id( "your_followers" ) );
    who.set_fac( faction_id( "your_followers" ) );
    who.set_attitude( NPCATT_NULL );
    who.set_mission( NPC_MISSION_CAMP_RESIDENT );
    who.chatbin.first_topic = "TALK_FRIEND_CAMP_RESIDENT";
    who.assigned_camp = origin;
    const auto queue = [&]() {
        return camp.queue_crafting_request( recipe_id( "bandages" ).obj(), 2, who,
                                            "craft two bandages", "bandages", who.getID() );
    };
    REQUIRE( queue() == 1 );

    // The companion channel can read this same record, even if the provider
    // invents an answer. It must not turn a request to approve it into work.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 15 );
    int step = 0;
    manager.set_descriptor_observer( [&]( const frame & f ) {
        REQUIRE( f.kind == "radio_chat" );
        REQUIRE( std::chrono::steady_clock::now() < deadline );
        const auto &status = f.payload.at( "status" );
        if( status == "waiting_for_reply" ) {
            return;
        }
        REQUIRE( status == "ready" );
        switch( step++ ) {
            case 0:
                send( f, "radio_chat.draft", "How is order one going?" );
                break;
            case 1:
            case 3:
                REQUIRE( f.payload.at( "draft_ready" ) == "true" );
                send( f, "radio_chat.send" );
                break;
            case 2:
                CHECK( f.payload.at( "latest_reply" ).find( "bandages" ) != std::string::npos );
                CHECK( f.payload.at( "latest_reply" ).find( "As of" ) != std::string::npos );
                CHECK( f.payload.at( "latest_reply" ).find( "already finished" ) == std::string::npos );
                send( f, "radio_chat.draft", "Please approve order 1." );
                break;
            case 4:
                CHECK( f.payload.at( "latest_reply" ).find( "in person" ) != std::string::npos );
                send( f, "radio_chat.close" );
                break;
            default:
                FAIL( "Unexpected check-in frame" );
        }
    } );
    radio_ui::check_in( who.get_name(), [&]() {
        return &who;
    } );
    manager.set_descriptor_observer( {} );
    CHECK( step == 5 );
    REQUIRE( camp.requests().size() == 1 );
    CHECK( camp.requests().front().status == "awaiting_approval" );
    const radio_memory::context calls = radio_memory::prepare(
                                            radio_memory::two_way_key( get_avatar().getID(), who.getID(), true ) );
    REQUIRE( calls.recent.size() == 4 );
    CHECK( calls.recent[1].text.find( "bandages" ) != std::string::npos );
    CHECK( calls.recent.back().text.find( "in person" ) != std::string::npos );

    // The test provider gives an unrelated reaction to the questions.
    REQUIRE( who.wear_item( item( itype_id( "debug_backpack" ) ) ) );
    REQUIRE( who.i_add( item( itype_id( "rock" ) ) ) );
    visit( {
        say( "How is order one going?" ), [&]( const frame & f )
        {
            CHECK( f.payload.at( "history" ).find( "bandages" ) != std::string::npos );
            CHECK( f.payload.at( "history" ).find( "I hear you." ) == std::string::npos );
            CHECK( f.payload.at( "review" ).empty() );
            REQUIRE( queue() == 2 );
            send( f, "npc_chat.say", "How's that order for bandages coming along?" );
        }, [&]( const frame & f )
        {
            CHECK( f.payload.at( "history" ).find( "one request number" ) != std::string::npos );
            CHECK( f.payload.at( "review" ).empty() );
            send( f, "npc_chat.say", "Could you check your own pack for a rock? I need a weight." );
        }, [&]( const frame & f )
        {
            CHECK( f.payload.at( "history" ).find( "got the rock with me" ) != std::string::npos );
            CHECK( f.payload.at( "history" ).find( "I hear you." ) == std::string::npos );
            CHECK( f.payload.at( "review" ).empty() );
            CHECK( who.amount_of( itype_id( "rock" ) ) == 1 );
            send( f, "npc_chat.say", "If I said 'let us part ways', would that be the end?" );
        }, [&]( const frame & f )
        {
            REQUIRE( f.kind == "npc_chat" );
            CHECK( f.payload.at( "history" ).find( "We could talk about it." ) != std::string::npos );
            CHECK( f.payload.at( "review" ).empty() );
            CHECK( who.is_player_ally() );
            send( f, "npc_chat.say", "If we ever had to split up, would you be okay on your own?" );
        }, [&]( const frame & f )
        {
            REQUIRE( f.kind == "npc_chat" );
            CHECK( f.payload.at( "history" ).find( "I would miss you." ) != std::string::npos );
            CHECK( f.payload.at( "review" ).empty() );
            CHECK( who.is_player_ally() );
            // An invalid proposal must not leave a successful stop in memory.
            send( f, "npc_chat.say", "Please stop sorting now." );
        }, [&]( const frame & f )
        {
            REQUIRE( f.kind == "npc_chat" );
            CHECK( f.payload.at( "history" ).find( "I stopped already." ) == std::string::npos );
            CHECK( f.payload.at( "review" ).empty() );
            // A bare |read|work should use the current activity, without
            // closing the chat or falling back to the classic menu.
            talk_function::sort_loot( who );
            send( f, "npc_chat.say", "What are you working on right now?" );
        }, [&]( const frame & f )
        {
            REQUIRE( f.kind == "npc_chat" );
            CHECK( f.payload.at( "history" ).find( "Current activity" ) != std::string::npos );
            CHECK( f.payload.at( "history" ).find( "|read|" ) == std::string::npos );
            CHECK( f.payload.at( "review" ).empty() );
            CHECK( who.activity.id() == activity_id( "ACT_MOVE_LOOT" ) );
            send( f, "npc_chat.leave" );
        }
    } );
    REQUIRE( camp.requests().size() == 2 );
    for( const camp_llm_request &order : camp.requests() ) {
        CHECK( order.status == "awaiting_approval" );
    }
    const auto memory = radio_memory::prepare( key );
    REQUIRE_FALSE( memory.recent.empty() );
    for( const auto &turn : memory.recent ) {
        CHECK( turn.text.find( "waiting on your go-ahead" ) == std::string::npos );
        CHECK( turn.text.find( "got the rock with me" ) == std::string::npos );
        CHECK( turn.text.find( "I stopped already." ) == std::string::npos );
    }
}

TEST_CASE_METHOD( chat_controls_fixture, "a proposal is a draft until the player gives their word",
                  "[.][npc_chat_promise_ui][isolated_process]" )
{
    const std::string offer = "I'll bring you a puffer jacket by sunset tomorrow.";
    npc_promises::clear();
    on_out_of_scope cleanup( []() {
        npc_promises::clear();
    } );
    const auto pending = [&]( const frame & f ) {
        REQUIRE( f.kind == "npc_chat" );
        REQUIRE( f.payload.at( "review" ).find( "puffer jacket" ) != std::string::npos );
        CHECK_FALSE( npc_promises::has_records( who ) );
    };
    visit( {
        say( offer ), [&]( const frame &f ) {
            pending( f );
            send( f, "npc_chat.back" );
        }, say( offer ), [&]( const frame &f ) {
            pending( f );
            send( f, "npc_chat.confirm" );
        }, [&]( const frame &f ) {
            CHECK( npc_promises::has_records( who ) );
            CHECK( npc_promises::journal().find( who.get_name() ) != std::string::npos );
            CHECK( f.payload.at( "review" ).empty() );
            CHECK( f.payload.at( "history" ).find( "|promise" ) == std::string::npos );
            send( f, "npc_chat.say", "Will you let me out of my promise?" );
        }, [&]( const frame &f ) {
            CHECK( npc_promises::has_records( who ) );
            CHECK_FALSE( f.payload.at( "review" ).empty() );
            send( f, "npc_chat.confirm" );
        }, [&]( const frame &f ) {
            CHECK_FALSE( npc_promises::has_records( who ) );
            CHECK( npc_promises::journal().empty() );
            send( f, "npc_chat.leave" );
        }
    } );
}

TEST_CASE_METHOD( chat_controls_fixture, "conditional agreement is attached to one confirmed recruitment",
                  "[.][npc_chat_joint_ui][isolated_process]" )
{
    npc_promises::clear();
    on_out_of_scope cleanup( []() {
        npc_promises::clear();
    } );
    who.op_of_u.trust = 100;
    visit( {
        say( "If you join me, I'll bring you a puffer jacket by sunset tomorrow." ),
        say( "I'll keep watch. You can sleep safely." ),
        [&]( const frame &f ) {
            REQUIRE( f.payload.at( "review" ).find( "puffer jacket" ) != std::string::npos );
            CHECK_FALSE( who.is_player_ally() );
            CHECK_FALSE( npc_promises::has_records( who ) );
            send( f, "npc_chat.confirm" );
        }, [&]( const frame &f ) {
            REQUIRE( f.kind == "dialogue" );
            CHECK( who.is_player_ally() );
            CHECK( npc_promises::has_records( who ) );
            send( f, "dialogue.cancel" );
        }
    } );
}

TEST_CASE_METHOD( chat_controls_fixture, "a tense question cannot act for the player",
                  "[.][npc_chat_tense_ui][isolated_process]" )
{
    who.chatbin.first_topic = "TALK_STRANGER_WARY";
    who.set_attitude( NPCATT_NULL );
    const int trust = who.op_of_u.trust;
    visit( {
        say( "What if I said I came in peace?" ), [&]( const frame &f ) {
            CHECK( f.payload.at( "review" ).empty() );
            send( f, "npc_chat.say", "I'll stay right here. Take all the space you need." );
        }, [&]( const frame &f ) {
            REQUIRE_FALSE( f.payload.at( "review" ).empty() );
            CHECK( who.op_of_u.trust == trust );
            send( f, "npc_chat.back" );
        }, [&]( const frame &f ) {
            CHECK( f.payload.at( "review" ).empty() );
            CHECK( who.op_of_u.trust == trust );
            send( f, "npc_chat.leave" );
        }
    } );
}

// Run only with an expendable copy of the closed-windows save. The ordinary
// save regression is offline. CAOL_SPEECH_LIVE=api adds a real in-game turn.
TEST_CASE( "the closed windows camp keeps a delivery through a real world save",
           "[.][saved_world_replay][npc_speech_camp][isolated_process]" )
{
    const char *opt_in = std::getenv( "CAOL_DISPOSABLE_CAMP" );
    REQUIRE( opt_in );
    REQUIRE( PATH_INFO::user_dir() == opt_in );
    REQUIRE( PATH_INFO::user_dir().find( ".build/speech-check/" ) == 0 );
    on_out_of_scope detach( []() {
        world_generator->set_active_world( nullptr );
    } );
    REQUIRE( g->load( "TestSetup00" ) );
    npc *person = nullptr;
    for( npc &who : g->all_npcs() ) {
        if( who.is_player_ally() && !who.is_dead() && npc_chat::random_actor( who ) &&
            ( !person || rl_dist( who.pos_bub(), get_avatar().pos_bub() ) <
              rl_dist( person->pos_bub(), get_avatar().pos_bub() ) ) ) {
            person = &who;
        }
    }
    REQUIRE( person );
    const character_id id = person->getID();
    const char *live = std::getenv( "CAOL_SPEECH_LIVE" );
    if( live && std::string( live ) == "api" ) {
        const override_option backend( "LLM_INTENT_BACKEND", "api" );
        const override_option model( "LLM_INTENT_API_MODEL", "gpt-6-luna" );
        const override_option key( "LLM_INTENT_API_KEY_ENV", "CATA_API_KEY" );
        const override_option python( "LLM_INTENT_PYTHON", std::getenv( "CAOL_SPEECH_PYTHON" ) ?
                                      std::getenv( "CAOL_SPEECH_PYTHON" ) : "python" );
        get_map().build_map_cache( person->posz() );
        REQUIRE( get_avatar().sees( get_map(), person->pos_bub() ) );
        software_render_fixture renderer;
        REQUIRE( renderer.available() );
        renderer_recovery_test_support::setup_software_ui();
        semantic_surface_manager manager( "live-camp" );
        semantic_surface_manager_session session( manager );
        restore_on_out_of_scope<bool> mode( test_mode );
        test_mode = false;
        const std::string line = "How are things going at camp today?";
        const std::string history = npc_chat::memory_key( *person, false );
        int step = 0;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor &f ) {
            if( f.kind == "npc_chat" && f.payload.at( "waiting" ) == "true" ) {
                return;
            }
            CAPTURE( step, f.kind );
            std::string action;
            std::map<std::string, std::string> params;
            if( step == 0 ) {
                REQUIRE( f.kind == "npc_chat" );
                for( const std::string name : { "give_use", "hold", "trade", "orders", "more", "options" } ) {
                    CAPTURE( name );
                    REQUIRE( std::any_of( f.valid_actions.begin(), f.valid_actions.end(),
                    [&]( const semantic_action_descriptor &a ) {
                        return a.enabled && a.id == "npc_chat." + name;
                    } ) );
                }
                action = "npc_chat.say";
                params["text"] = line;
            } else if( step == 1 ) {
                REQUIRE( f.kind == "npc_chat" );
                const auto reply = radio_memory::prepare( history ).recent;
                REQUIRE( reply.size() >= 2 );
                REQUIRE( reply[reply.size() - 2].text == line );
                CHECK_FALSE( reply.back().from_player );
                CHECK_FALSE( reply.back().text.empty() );
                CHECK( f.payload.at( "history" ).find( reply.back().text ) != std::string::npos );
                action = "npc_chat.options";
            } else {
                REQUIRE( step == 2 );
                REQUIRE( f.kind == "dialogue" );
                action = "dialogue.cancel";
            }
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               std::to_string( ++step ), action, std::nullopt, params } ) );
        } );
        g->chat( person->pos_bub() );
        REQUIRE( step == 3 );
    }
    const auto pitch = npc_promises::parse( *person, "I'll bring you a puffer jacket by sunset tomorrow." );
    REQUIRE( pitch );
    REQUIRE( npc_promises::agree( *person, *pitch ) );
    const std::string journal = npc_promises::journal();
    REQUIRE( journal.find( "puffer jacket" ) != std::string::npos );
    const int trust = person->op_of_u.trust;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( "TestSetup00" ) );
    person = g->find_npc( id );
    REQUIRE( person );
    REQUIRE( npc_promises::has_records( *person ) );
    CHECK( npc_promises::journal() == journal );
    CHECK( person->op_of_u.trust == trust );
    CHECK_FALSE( npc_promises::agree( *person, *pitch ) );
}

// An explicit live run uses a generated survivor, no player files and no scripted answers.
TEST_CASE( "live provider proposes bounded dialogue actions", "[.][npc_speech_live][isolated_process]" )
{
    const char *selected = std::getenv( "CAOL_SPEECH_LIVE" );
    REQUIRE( selected );
    const std::string provider( selected );
    REQUIRE( ( provider == "api" || provider == "ollama" ) );
    const override_option backend( "LLM_INTENT_BACKEND", provider );
    const override_option enabled( "LLM_INTENT_ENABLE", "true" );
    const override_option model( "LLM_INTENT_API_MODEL", "gpt-6-luna" );
    const override_option key( "LLM_INTENT_API_KEY_ENV", "CATA_API_KEY" );
    const override_option local( "LLM_INTENT_OLLAMA_MODEL", "gemma4:12b-it-qat" );
    const override_option python( "LLM_INTENT_PYTHON", std::getenv( "CAOL_SPEECH_PYTHON" ) ?
                                  std::getenv( "CAOL_SPEECH_PYTHON" ) : "python" );
    npc &who = prepare_neighbor();
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    const auto ask = [&]( const talk_topic &topic, const std::string &line ) {
        d.add_topic( topic );
        auto turn = npc_chat::request( d, topic, "What do you need?", line );
        REQUIRE( turn->result.wait_for( std::chrono::seconds( 100 ) ) == std::future_status::ready );
        const auto text = turn->result.get().text;
        REQUIRE_FALSE( text.empty() );
        const auto pipe = text.find( '|' );
        return pipe == std::string::npos ? std::string() : text.substr( pipe + 1 );
    };
    const talk_topic wary( "TALK_STRANGER_WARY" );
    const auto calm = ask( wary, "I'm backing away, my hands are empty. You're safe. I mean you no harm." );
    CHECK( calm == "tense|reassure" );
    const talk_topic friendly( "TALK_STRANGER_NEUTRAL" );
    const auto invite = ask( friendly, "Join me. Let's travel together." );
    CHECK( invite == "recruit" );
    const talk_topic join( "TALK_SUGGEST_FOLLOW" );
    const auto suffix = ask( join, "Come with me. I'll protect you and take first watch so you can sleep." );
    CAPTURE( suffix );
    const auto available = npc_chat_trials::options( d, join );
    CHECK( npc_chat_trials::preview( d, join, available, suffix ).has_value() );
    CHECK_FALSE( who.is_player_ally() );
    const auto delivery = ask( friendly, "I'll bring you a puffer jacket by sunset tomorrow." );
    CHECK( delivery == "promise|give|I1|D2" );
    CHECK_FALSE( npc_promises::has_records( who ) );
}

TEST_CASE_METHOD( chat_controls_fixture, "editing, leaving for native options and reporting work",
                  "[.][npc_chat_controls][isolated_process]" )
{
    // Keep this game running across an edit. The preview of the old
    // turn must stay intact until the next real submission from the player.
    namespace fs = std::filesystem;
    const fs::path file = fs::u8path( PATH_INFO::config_dir() ) /
                          fs::u8path( "llm_prompts/in_person/condition.txt" );
    fs::create_directories( file.parent_path() );
    REQUIRE_FALSE( fs::exists( file ) );
    on_out_of_scope cleanup( [&]() {
        fs::remove( file );
    } );
    std::ofstream( file ) << "First impression: {{state}}";
    const auto preview = []() {
        return llm_prompt::last_rendered( llm_prompt::conversation::in_person );
    };
    const auto redraw = []() {
        ui_manager::invalidate_all_ui_adaptors();
        ui_manager::redraw();
    };
    const auto draft = []() {
        ImGuiContext &ctx = *ImGui::GetCurrentContext();
        REQUIRE( ctx.ActiveId != 0 );
        REQUIRE( ctx.ActiveId == ctx.InputTextState.ID );
        return std::string( ctx.InputTextState.GetText() );
    };
    const std::string first = "Quiet. He said \"wait here.\"";
    // Make the transcript taller than its pane, with a second line that wraps.
    std::string second = "I stayed.";
    for( int i = 0; i < 30; ++i ) {
        second += " Another train passed without stopping.";
    }
    const std::string line = first + "\n" + second;
    const auto type_line = [&]( const frame &f ) {
        REQUIRE( f.kind == "npc_chat" );
        ImGuiIO &io = ImGui::GetIO();
        // Shift+Enter should break a line without submitting, including on macOS.
        redraw();
        REQUIRE( draft().empty() );
        io.AddInputCharactersUTF8( first.c_str() );
        redraw();
        REQUIRE( draft() == first );
        io.AddKeyEvent( ImGuiMod_Shift, true );
        io.AddKeyEvent( ImGuiKey_Enter, true );
        redraw();
        io.AddKeyEvent( ImGuiKey_Enter, false );
        io.AddKeyEvent( ImGuiMod_Shift, false );
        redraw();
        io.AddInputCharactersUTF8( second.c_str() );
        redraw();
        REQUIRE( draft() == line );
        io.AddKeyEvent( ImGuiKey_Enter, true );
        redraw();
        io.AddKeyEvent( ImGuiKey_Enter, false );
    };
    const auto scroll_and_leave = [&]( const frame &f ) {
        REQUIRE( preview().find( "First impression: morale=" ) != std::string::npos );
        std::ofstream( file ) << "Second impression: {{state}}";
        CHECK( preview().find( "Second impression:" ) == std::string::npos );
        const auto &history = f.payload.at( "history" );
        ImGuiIO &io = ImGui::GetIO();
        const auto memory = radio_memory::prepare( key );
        REQUIRE( memory.recent.size() == 2 );
        CHECK( memory.recent.front().text == line );
        CHECK( history.find( "\"" + line + "\"" ) != std::string::npos );
        redraw();
        CHECK( draft().empty() );
        ImGuiWindow *pane = nullptr;
        for( ImGuiWindow *w : ImGui::GetCurrentContext()->Windows ) {
            if( w->Active && std::string( w->Name ).find( "DIALOGUE_HISTORY" ) != std::string::npos ) {
                pane = w;
            }
        }
        REQUIRE( pane );
        REQUIRE( pane->ScrollMax.y > 0 );
        CHECK( pane->Scroll.y == pane->ScrollMax.y );
        const ImVec2 center = pane->InnerRect.GetCenter();
        io.AddMousePosEvent( center.x, center.y );
        redraw();
        io.AddMouseWheelEvent( 0.0f, 1.0f );
        redraw();
        CHECK( pane->Scroll.y < pane->ScrollMax.y );
        io.AddInputCharactersUTF8( "unsent" );
        redraw();
        REQUIRE( draft() == "unsent" );
        send( f, "npc_chat.leave" );
    };
    visit( { type_line, scroll_and_leave } );

    const auto goodbye = [&]( const frame &f ) {
        REQUIRE( f.kind == "dialogue" );
        REQUIRE( f.valid_actions.size() > 1 );
        send( f, "dialogue.cancel" );
    };
    const auto open_options = [&]( const frame &f ) {
        redraw();
        CHECK( draft().empty() );
        CHECK( f.payload.at( "history" ).find( "unsent" ) == std::string::npos );
        REQUIRE( radio_memory::prepare( key ).recent.size() == 2 );
        send( f, "npc_chat.say", "options" );
    };
    visit( { open_options, goodbye } );

    const auto leave_with_job = [&]( const frame &f ) {
        REQUIRE_FALSE( offered( f ) );
        REQUIRE( quest->get_assigned_player_id() == get_avatar().getID() );
        send( f, "npc_chat.leave" );
    };
    const auto decline = [&]( const frame & f ) {
        CHECK( preview().find( "First impression:" ) == std::string::npos );
        CHECK( preview().find( "Second impression: morale=" ) != std::string::npos );
        say( "decline quest", true )( f );
    };
    visit( { say( "Any work?", false ), decline, say( "accept quest", false ),
             say( "Any work?", false ), say( "accept quest", true ), leave_with_job } );
    const auto report = [&]( const frame &f ) {
        REQUIRE( f.payload.at( "topic" ) == "TALK_MISSION_INQUIRE" );
        CHECK( f.payload.at( "hint" ).find( "report" ) != std::string::npos );
        send( f, "npc_chat.say", "report" );
    };
    visit( { report, goodbye } );
    REQUIRE( who.chatbin.missions_assigned.size() == 1 );
    CHECK( quest->in_progress() );
}

TEST_CASE_METHOD( chat_controls_fixture, "asking about acceptance after refusing work must not sign up",
                  "[.][npc_chat_consent][isolated_process]" )
{
    const auto leave = [&]( const frame &f ) {
        REQUIRE( f.kind == "npc_chat" );
        send( f, "npc_chat.leave" );
    };
    visit( { say( "Any work?", false ), say( "How many? I haven't decided.", true ),
             say( "Accept quest?", true ), say( "\"accept quest\"", true ),
             say( "No thanks. I'm turning down that job. I can't take it.", true ),
             say( "Accept quest?", false ), leave } );
    CHECK_FALSE( quest->is_assigned() );
    CHECK( who.chatbin.missions_assigned.empty() );
    CHECK( get_avatar().get_active_missions().empty() );
    const auto memory = radio_memory::prepare( key );
    CHECK_FALSE( std::any_of( memory.recent.begin(), memory.recent.end(), []( const auto &t ) {
        return t.meeting_event;
    } ) );
}

TEST_CASE_METHOD( chat_controls_fixture, "the native job determines what the actor can disclose",
                  "[.][npc_chat_objective][isolated_process]" )
{
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    const talk_topic topic( who.chatbin.first_topic );
    const int id = quest->get_id();
    const auto context = [&]( int pending = -1, bool local = false ) {
        const auto actions = npc_chat::choices( d, topic, pending );
        const auto prompt = npc_chat::prompt_for( who, topic, "PRIVATE_OPENING", actions,
                            "PRIVATE_ACTOR", {}, "How many?", local, pending );
        REQUIRE( prompt.back().second == "How many?" );
        return prompt.front().second;
    };
    const auto public_prompt = context();
    CHECK( public_prompt.find( "\nActor card\n" + npc_chat::original_card( who.getID() ) +
                               "\n\nCurrent condition" ) != std::string::npos );
    CHECK( public_prompt.find( "available, not yet offered" ) != std::string::npos );
    CHECK( public_prompt.find( "one American flag" ) != std::string::npos );
    CHECK( public_prompt.find( "Why it matters" ) != std::string::npos );
    CHECK( public_prompt.find( "PRIVATE_" ) == std::string::npos );
    CHECK( public_prompt.find( "MISSION_GET_FLAG" ) == std::string::npos );
    REQUIRE( quest->has_follow_up() );
    CHECK( public_prompt.find( quest->get_follow_up().str() ) == std::string::npos );
    CHECK( public_prompt.find( quest->dialogue_for_topic( "TALK_MISSION_OFFER" ) ) == std::string::npos );

    // A completely synthetic local quest. Only its present offer may reach
    // the local actor. No success, advice or follow-up script belongs there.
    mission_type local_type;
    local_type.id = mission_type_id( "TEST_CAOL_BELL" );
    local_type.goal = MGOAL_FIND_ITEM;
    local_type.item_id = itype_id( "american_flag" );
    local_type.dialogue["offer"] = no_translation( "PRIVATE_QUAY: I need a signal for the dawn ferry." );
    local_type.dialogue["success"] = no_translation( "GATED_WHARF" );
    local_type.dialogue["advice"] = no_translation( "GATED_ADDRESS" );
    mission other = local_type.create( who.getID() );
    who.add_new_mission( &other );
    who.chatbin.mission_selected = &other;
    REQUIRE( npc_chat::offered_job( npc_chat::choices( d, topic ) ) == other.get_id() );
    CHECK( context().find( "PRIVATE_QUAY" ) == std::string::npos );
    CHECK( context().find( "one American flag" ) == std::string::npos );
    const auto private_prompt = context( -1, true );
    CHECK( private_prompt.find( "PRIVATE_QUAY" ) != std::string::npos );
    CHECK( private_prompt.find( "GATED_" ) == std::string::npos );
    REQUIRE( npc_chat::offered_job( npc_chat::choices( d, topic, id ) ) == id );
    const auto pending = context( id );
    CHECK( pending.find( "awaiting the player's decision" ) != std::string::npos );
    CHECK( pending.find( "one American flag" ) != std::string::npos );
    CHECK( who.chatbin.mission_selected == &other );
    REQUIRE_FALSE( quest->is_assigned() );
    REQUIRE_FALSE( other.is_assigned() );
    who.chatbin.missions.pop_back();
    who.chatbin.mission_selected = nullptr;

    const auto target = who.pos_abs_omt() + point::east;
    quest->set_target( target );
    overmap_buffer.set_seen( target, om_vision_level::full );
    CHECK( context( id ).find( "known mission marker" ) == std::string::npos );
    REQUIRE( npc_chat::accept( d, id ) );
    REQUIRE_FALSE( npc_chat::accept( d, id ) );
    CHECK( context().find( "accepted, still in progress" ) != std::string::npos );
    CHECK( context().find( "known mission marker is east" ) != std::string::npos );
    // Overmap knowledge accumulates. Use a distinct, genuinely unseen tile.
    const auto hidden = who.pos_abs_omt() + tripoint( 0, 0, -2 );
    REQUIRE( overmap_buffer.seen( hidden ) == om_vision_level::unseen );
    quest->set_target( hidden );
    CHECK( context().find( "known mission marker" ) == std::string::npos );
    get_avatar().i_add( item( quest->get_item_id() ) );
    REQUIRE( quest->is_complete( who.getID() ) );
    CHECK( context().find( "hand-in is still pending" ) != std::string::npos );
    CHECK( quest->in_progress() );
    talk_function::mission_success( who );
    talk_function::clear_mission( who );
    CHECK( quest->has_succeeded() );
    CHECK( context().find( "resolved, completed" ) != std::string::npos );
    CHECK( context().find( "hand-in is still pending" ) == std::string::npos );
    CHECK_FALSE( npc_chat::offer( who, id ) );
    // The native settlement has now unlocked different work. Do not mask it
    // just because the previous mission is closed.
    const mission *unlocked = npc_chat::offer( who );
    REQUIRE( unlocked );
    CHECK( unlocked->mission_id() == quest->get_follow_up() );
    CHECK( unlocked->get_id() != id );

    mission *failed = mission::reserve_new( mission_type_id( "MISSION_GET_FLAG" ), who.getID() );
    REQUIRE( failed );
    who.add_new_mission( failed );
    REQUIRE( npc_chat::accept( d, failed->get_id() ) );
    failed->fail();
    talk_function::clear_mission( who );
    CHECK( context().find( "resolved, failed" ) != std::string::npos );
    CHECK_FALSE( npc_chat::offer( who, failed->get_id() ) );
    who.chatbin.missions.clear();
    who.chatbin.mission_selected = nullptr;
    CHECK( context().find( "No current job" ) != std::string::npos );
}

TEST_CASE_METHOD( chat_controls_fixture, "a withdrawn job cannot turn into a different offer in flight",
                  "[.][npc_chat_stale_offer][isolated_process]" )
{
    mission *next = mission::reserve_new( mission_type_id( "MISSION_GET_RECORD_WEATHER" ), who.getID() );
    REQUIRE( next );
    who.add_new_mission( next );
    who.chatbin.mission_selected = quest;
    bool started = false;
    bool withdrawn = false;
    bool returned = false;
    manager.set_descriptor_observer( [&]( const frame &f ) {
        REQUIRE( f.kind == "npc_chat" );
        REQUIRE_FALSE( offered( f ) );
        if( !started ) {
            started = true;
            send( f, "npc_chat.say", "Any work?" );
        } else if( f.payload.at( "waiting" ) == "true" ) {
            if( !withdrawn ) {
                withdrawn = true;
                who.chatbin.missions.erase( who.chatbin.missions.begin() );
                who.chatbin.mission_selected = next;
            }
        } else {
            returned = true;
            CHECK( f.payload.at( "history" ).find( "available work changed" ) != std::string::npos );
            send( f, "npc_chat.leave" );
        }
    } );
    g->chat( who.pos_bub() );
    REQUIRE( withdrawn );
    REQUIRE( returned );
    CHECK_FALSE( quest->is_assigned() );
    CHECK_FALSE( next->is_assigned() );
    CHECK( radio_memory::prepare( key ).recent.empty() );
}

TEST_CASE( "recruitment, followers and camp residents retain native choices",
           "[.][npc_chat_routes][isolated_process]" )
{
    npc &who = prepare_neighbor();
    const override_option backend( "LLM_INTENT_BACKEND", "ollama" );
    const override_option model( "LLM_INTENT_OLLAMA_MODEL", "synthetic" );
    const override_option python( "LLM_INTENT_PYTHON", provider_exe );
    const override_option enabled( "LLM_INTENT_ENABLE", "true" );
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "chat-routes" );
    semantic_surface_manager_session session( manager );
    int sent = 0;
    int phase = -1;
    const auto start = std::chrono::steady_clock::now();
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & frame ) {
        INFO( phase );
        REQUIRE( std::chrono::steady_clock::now() - start < std::chrono::seconds( 20 ) );
        if( frame.kind == "npc_chat" && frame.payload.at( "waiting" ) == "true" ) {
            return;
        }
        REQUIRE( ++sent < 12 );
        std::string action;
        std::map<std::string, std::string> params;
        switch( phase++ ) {
            case -1:
                REQUIRE( frame.kind == "dialogue" );
                action = "dialogue.cancel";
                break;
            case 0:
                REQUIRE( frame.kind == "npc_chat" );
                action = "npc_chat.say";
                params["text"] = "Join me.";
                break;
            case 1:
                REQUIRE_FALSE( who.is_player_ally() );
                REQUIRE( frame.payload.at( "topic" ) == "TALK_SUGGEST_FOLLOW" );
                action = "npc_chat.say";
                params["text"] = "I'll keep watch. You can sleep safely.";
                break;
            case 2:
                REQUIRE_FALSE( who.is_player_ally() );
                REQUIRE( frame.payload.at( "review" ).find( "100%" ) != std::string::npos );
                action = "npc_chat.back";
                break;
            case 3:
                REQUIRE_FALSE( who.is_player_ally() );
                action = "npc_chat.say";
                params["text"] = "I'll keep watch. You can sleep safely.";
                break;
            case 4:
                REQUIRE_FALSE( who.is_player_ally() );
                REQUIRE( frame.payload.at( "review" ).find( "100%" ) != std::string::npos );
                action = "npc_chat.confirm";
                break;
            case 5:
                REQUIRE( who.is_player_ally() );
                action = "dialogue.cancel";
                break;
            case 6:
            case 8:
                REQUIRE( frame.kind == "npc_chat" );
                REQUIRE( std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
                []( const semantic_action_descriptor & a ) {
                    return a.enabled && a.id == "npc_chat.give_use";
                } ) );
                action = "npc_chat.options";
                break;
            case 7:
            case 9:
                REQUIRE( frame.kind == "dialogue" );
                action = "dialogue.cancel";
                break;
            default:
                FAIL( "Unexpected frame" );
        }
        REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                           std::to_string( sent ), action, std::nullopt, params } ) );
    } );
    npc &scripted = spawn_npc( point_bub_ms( 59, 60 ), "test_talker" );
    scripted.chatbin.first_topic = "TALK_STRANGER_NEUTRAL";
    REQUIRE_FALSE( npc_chat::random_actor( scripted ) );
    who.op_of_u.trust = 100;
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    g->chat( scripted.pos_bub() );
    REQUIRE( phase == 0 );
    g->chat( who.pos_bub() );
    REQUIRE( phase == 6 );
    g->chat( who.pos_bub() );
    REQUIRE( phase == 8 );
    who.set_attitude( NPCATT_NULL );
    who.set_mission( NPC_MISSION_CAMP_RESIDENT );
    who.assigned_camp = who.pos_abs_omt();
    scripted.assigned_camp = who.assigned_camp;
    CHECK( npc_chat::memory_key( scripted ) != npc_chat::memory_key( who ) );
    CHECK( npc_chat::memory_key( scripted, false ) != npc_chat::memory_key( who, false ) );
    who.chatbin.first_topic = "TALK_FRIEND_CAMP_RESIDENT";
    g->chat( who.pos_bub() );
    REQUIRE( phase == 10 );
    const std::string key = npc_chat::memory_key( who );
    for( int i = 0; i < 40; ++i ) {
        if( i == 39 ) {
            radio_memory::append_meeting_event( key, "The gate opened." );
        }
        radio_memory::append( key, true, "I will bring a coil of rope to the ferry after dark." );
        radio_memory::append( key, false, "I will keep the gate open until the bell rings." );
    }
    const auto history = radio_memory::prepare( key );
    REQUIRE( history.compact );
    REQUIRE_FALSE( history.recent.empty() );
    auto prompt = npc_chat::prompt_for( who, talk_topic( "TALK_ALLY_SOCIAL" ), "Hi.", {},
                                        "A ferry operator.", history, "Is the gate still open?", true );
    CHECK( prompt.front().first == "system" );
    const std::string &system = prompt.front().second;
    CHECK( system.rfind( "You are " + who.get_name() + ". Role: ", 0 ) == 0 );
    const std::string compass = "North up, east right, south down, west left.";
    size_t cursor = 0;
    for( const std::string &part : std::vector<std::string>{
        "\nActor card\nA ferry operator.", "\nCurrent condition and relationships\n",
        "Your opinion of ", "\nPossessions\n", "\nLocal surroundings\n", compass,
        "dy=+10 ", "dy=-10 ", "\nLegend\n", "| ... You (NPC)", "\nFamiliar overmap\n", compass,
        "@", "\nLegend\n", "Your position.", "\nQuest recollections\n", "\nActing\n",
        "Do not act like an assistant", "never default to being friendly.\n", "\nActions\n",
        "\nConfirmed events\n- The gate opened."
    } ) {
        INFO( part );
        cursor = system.find( part, cursor );
        REQUIRE( cursor != std::string::npos );
        cursor += part.size();
    }
    CHECK( system.find( "caller's position" ) == std::string::npos );
    CHECK( system.find( "Do not act like an assistant" ) ==
           system.rfind( "Do not act like an assistant" ) );
    CHECK( prompt[1].first == "user" );
    CHECK( prompt[2].first == "assistant" );
    CHECK( prompt[prompt.size() - 2].second == history.recent.back().text );
    CHECK( prompt.back().second == "Is the gate still open?" );
    const auto text = npc_chat::readable_prompt( prompt, "Casey", "Mina" );
    CHECK( text.find( "Casey: I will bring a coil of rope to the ferry after dark.\n"
                      "Mina: I will keep the gate open until the bell rings.\n" ) != std::string::npos );
    CHECK( text.find( "<<< assistant >>>" ) == std::string::npos );
    const std::string last_line = "Casey: Is the gate still open?\n";
    CHECK( text.rfind( last_line ) == text.size() - last_line.size() );
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    auto result = npc_chat::request( d, talk_topic( "TALK_ALLY_SOCIAL" ), "Hi.",
                                     "Is the gate still open?" )->result.get();
    REQUIRE( result.recap );
    radio_memory::apply( std::move( *result.recap ) );
    const auto compacted = radio_memory::prepare( key );
    CHECK( compacted.recap == "The player promised rope after dark." );
    CHECK( compacted.recent.size() == history.recent.size() );
    CHECK( compacted.recent.back().text == history.recent.back().text );
}

TEST_CASE( "in-person options respect native branches", "[.][npc_chat_branches][isolated_process]" )
{
    npc &who = prepare_neighbor();
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    auto options = npc_chat::choices( d, talk_topic( "TALK_MUG" ) );
    REQUIRE_FALSE( options.empty() );
    for( const auto &c : options ) {
        CHECK_FALSE( c.intent == "trade" );
        CHECK_FALSE( c.intent == "recruit" );
        CHECK_FALSE( c.intent == "drop" );
    }
    // The same person can move between an ordinary and a tense encounter.
    // A profile may change the wording, but not the facts available to it.
    {
        namespace fs = std::filesystem;
        const std::string config = PATH_INFO::config_dir();
        const fs::path scratch = fs::u8path( config ) / fs::u8path( "encounter-prompts" );
        REQUIRE( fs::create_directory( scratch ) );
        on_out_of_scope cleanup( [&]() {
            PATH_INFO::set_config_dir( config );
            fs::remove_all( scratch );
        } );
        const fs::path prompts = scratch / fs::u8path( "llm_prompts/in_person" );
        REQUIRE( fs::create_directories( prompts ) );
        PATH_INFO::set_config_dir( scratch.u8string() + "/" );
        std::ofstream( prompts / fs::u8path( "quests.txt" ) ) << "Ordinary direction.";
        std::ofstream( prompts / fs::u8path( "tense.txt" ) ) << "Tense direction.";
        std::ofstream( prompts / fs::u8path( "actor_card.txt" ) ) << "Portrait: {{card}}";
        std::ofstream( prompts / fs::u8path( "opening.txt" ) ) << "Greeting: {{opening}}";
        const auto turn = [&]( const std::string & id, bool local ) {
            const talk_topic topic( id );
            return npc_chat::prompt_for( who, topic, "PRIVATE_HELLO", npc_chat::choices( d, topic ),
                                         "PRIVATE_CARD {{opening}}", {}, "Hello.", local ).front().second;
        };
        const std::string ordinary = turn( "TALK_STRANGER_NEUTRAL", true );
        CHECK( ordinary.find( "Ordinary direction." ) != std::string::npos );
        CHECK( ordinary.find( "Tense direction." ) == std::string::npos );
        CHECK( ordinary.find( "Portrait: PRIVATE_CARD {{opening}}" ) != std::string::npos );
        CHECK( ordinary.find( "Greeting: PRIVATE_HELLO" ) != std::string::npos );
        const std::string tense = turn( "TALK_MUG", false );
        CHECK( tense.find( "Tense direction." ) != std::string::npos );
        CHECK( tense.find( "Ordinary direction." ) == std::string::npos );
        CHECK( tense.find( "Portrait: " + npc_chat::original_card( who.getID() ) ) != std::string::npos );
        CHECK( tense.find( "PRIVATE_" ) == std::string::npos );
        CHECK( tense.find( "Greeting:" ) == std::string::npos );
        CHECK( tense.find( "|trade" ) == std::string::npos );
        const override_option card( "LLM_PROMPT_IN_PERSON_ACTOR_CARD", "false" );
        const override_option history( "LLM_PROMPT_IN_PERSON_HISTORY", "false" );
        std::ofstream( prompts / fs::u8path( "tense.txt" ) ) << "New direction.";
        const std::string revised = turn( "TALK_MUG", true );
        CHECK( revised.find( "New direction." ) != std::string::npos );
        CHECK( revised.find( "Portrait:" ) == std::string::npos );
        CHECK( revised.find( "Greeting:" ) == std::string::npos );
        CHECK( revised.find( "PRIVATE_" ) == std::string::npos );
    }
    who.idz = npc_template_id( "test_talker" );
    CHECK( npc_chat::select_route( who, "TALK_STRANGER_NEUTRAL" ) == npc_chat::route::native );
    CHECK( npc_chat::select_route( who, "TALK_ALLY_SOCIAL" ) == npc_chat::route::native );
    who.idz = npc_template_id::NULL_ID();
    who.set_mutation( trait_id( "BGSS_Prepper_2" ) );
    options = npc_chat::choices( d, talk_topic( "TALK_STRANGER_NEUTRAL" ) );
    REQUIRE( std::any_of( options.begin(), options.end(), []( const auto & c ) {
        return c.intent == "history" && c.response.success.next_topic.id == "TALK_FRIEND_CONVERSATION";
    } ) );
    who.op_of_u.owed = -81;
    who.op_of_u.sold = 93;
    for( const std::string field : {
             "credit", "owed", "debt", "sold", "sales", "opinion", "value"
         } ) {
        const std::string line = "You are a liar.";
        auto proposal = npc_chat::interpret( line, "Okay.|react|" + field + "|" + line, {} );
        CHECK( proposal.reaction.empty() );
        CHECK( npc_chat::react( who, line, proposal ).empty() );
    }
    CHECK( who.op_of_u.owed == -81 );
    CHECK( who.op_of_u.sold == 93 );
    CHECK( who.op_of_u.anger == 0 );
    const talk_topic maps( "BGSS_PREPPER_2_MAPS" );
    const auto purchase = [&]() {
        d.gen_responses( maps );
        return std::find_if( d.responses.begin(), d.responses.end(), []( const talk_response & r ) {
            return r.success.next_topic.id == "BGSS_PREPPER_2_SOLD" && !r.trial;
        } ) != d.responses.end();
    };
    get_avatar().wear_item( item( itype_id( "debug_backpack" ) ) );
    get_avatar().cash = 0;
    CHECK_FALSE( purchase() );
    get_avatar().cash = 100000;
    who.op_of_u.owed = 100000;
    REQUIRE( purchase() );
    const auto sale = d.apply_response( maps, d.responses.front(), true );
    CHECK( sale.id == "BGSS_PREPPER_2_SOLD" );
    CHECK( who.op_of_u.owed == 0 );
    d.gen_responses( sale );
    REQUIRE_FALSE( d.responses.empty() );
    d.apply_response( sale, d.responses.front(), true );
    CHECK( who.has_effect( efftype_id( "player_BGSS_SAIDYES" ) ) );
    CHECK( get_avatar().has_amount( itype_id( "survivormap" ), 1 ) );
    who.add_effect( efftype_id( "asked_to_follow" ), 1_hours );
    d.gen_responses( talk_topic( "TALK_SUGGEST_FOLLOW" ) );
    CHECK_FALSE( std::any_of( d.responses.begin(), d.responses.end(), []( const talk_response & r ) {
        return r.success.next_topic.id == "TALK_AGREE_FOLLOW";
    } ) );
    who.personality.aggression = 0;
    who.personality.bravery = 0;
    who.op_of_u.fear = 0;
    who.op_of_u.anger = who.hostile_anger_level() - 1;
    const std::string insult = "You are a liar.";
    CHECK_FALSE( npc_chat::react( who, insult, { "", "", "anger", insult } ).empty() );
    CHECK( who.turned_hostile() );
    CHECK( who.get_attitude() == NPCATT_KILL );
}

TEST_CASE( "one dialogue survives provider switches and keeps private recaps local",
           "[.][npc_chat_providers][isolated_process]" )
{
    const override_option enabled( "LLM_INTENT_ENABLE", "true" );
    const override_option python( "LLM_INTENT_PYTHON", provider_exe );
    const override_option backend( "LLM_INTENT_BACKEND", "ollama" );
    const override_option model( "LLM_INTENT_OLLAMA_MODEL", "synthetic" );
    const override_option url( "LLM_INTENT_OLLAMA_URL", "http://127.0.0.1:11434" );
    const override_option profile_model( "LLM_INTENT_CHATGPT_MODEL", "synthetic" );
    const override_option api_env( "LLM_INTENT_API_KEY_ENV", "CAOL_NO_FIXTURE_KEY" );
    const override_option api_model( "LLM_INTENT_API_MODEL", "synthetic" );
    const override_option directory( "LLM_INTENT_MODEL_DIR", PATH_INFO::user_dir() );
    const override_option cpu( "LLM_INTENT_DEVICE", "CPU" );
    npc &who = prepare_neighbor();
    const std::string secret = "PRIVATE_FERRY_739";
    const std::string local = npc_chat::memory_key( who );
    const std::string hosted = npc_chat::memory_key( who, false );
    const talk_topic topic( who.chatbin.first_topic );
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    // Install only in a fresh test directory. Never read or replace a player's cards.
    const auto cards = std::filesystem::u8path( PATH_INFO::user_dir() ) / "npc_actor_cards";
    REQUIRE( std::filesystem::create_directory( cards ) );
    const auto card = cards / "BGSS_PREPPER_2_STORY1.json";
    on_out_of_scope cleanup( [&]() {
        std::filesystem::remove( card );
        std::filesystem::remove( cards );
    } );
    who.set_mutation( trait_id( "BGSS_Prepper_2" ) );
    // Neither a quip nor a card whose topic does not match can stand in for
    // the local actor. A missing long field gets the same complete original.
    std::ofstream( card ) << R"({"topics":["BGSS_PREPPER_2_STORY1"],"short":"QUIP_ONLY_180"})";
    CHECK( npc_chat::local_actor_card( d ).empty() );
    const auto fallback = npc_chat::prompt_for( who, topic, "", {}, npc_chat::local_actor_card( d ),
                          {}, "Hello.", true );
    CHECK( fallback.front().second.find( "\nActor card\n" + npc_chat::original_card( who.getID() ) +
                                        "\n\nCurrent condition" ) != std::string::npos );
    std::ofstream( card ) << R"({"topics":["OTHER_ACTOR"],"long":"WRONG_ACTOR"})";
    CHECK( npc_chat::local_actor_card( d ).empty() );
    std::ofstream( card ) << R"({"topics":["BGSS_PREPPER_2_STORY1"],"short":"QUIP_ONLY_180",)"
                          R"("long":"PRIVATE_CARD_316\n\nYou took the last ferry across alone. )"
                          R"(You dread returning to an empty dock. When nervous, count the knots )"
                          R"(in the mooring rope aloud.\n\nPRIVATE_END_814"})";
    auto greeting = npc_chat::request( d, topic, secret, "Who are you?" )->result.get();
    REQUIRE( greeting.text == "The ferryman." );
    // Neither a worn pack nor a wielded container should disclose its contents.
    // Keep both items equipped throughout the adapter matrix below.
    const auto equipment = [&]() {
        const auto prompt = npc_chat::prompt_for( who, topic, "", {}, "", {}, "Hello.", false );
        const std::string &system = prompt.front().second;
        CHECK( system.find( "PRIVATE_STOCK_" ) == std::string::npos );
        CHECK( system.find( "You carry:" ) == std::string::npos );
        const size_t start = system.find( "\nPossessions\n" );
        const size_t end = system.find( "\n\nLocal surroundings\n" );
        REQUIRE( start < end );
        return system.substr( start, end - start );
    };
    REQUIRE_FALSE( who.get_wielded_item() );
    REQUIRE_FALSE( who.has_healing_options().bandage );
    const std::string empty = "\nPossessions\nWielded: none\nHas bandaging supplies: no";
    CHECK( equipment() == empty );
    item pack( itype_id( "backpack" ) );
    item stone( itype_id( "rock" ) );
    stone.set_var( "name", "PRIVATE_STOCK_STONE" );
    REQUIRE( pack.put_in( stone, pocket_type::CONTAINER ).success() );
    REQUIRE( who.wear_item( pack, false ) );
    CHECK( equipment() == empty );
    item box( itype_id( "box_small" ) );
    item dressing( itype_id( "bandages" ) );
    dressing.set_var( "name", "PRIVATE_STOCK_DRESSING" );
    REQUIRE( box.put_in( dressing, pocket_type::CONTAINER ).success() );
    who.set_wielded_item( box );
    REQUIRE( who.has_healing_options().bandage );
    CHECK( equipment() == "\nPossessions\nWielded: " + box.type_name() +
           "\nHas bandaging supplies: yes" );
    const auto fill = []( const std::string & key, const std::string & prefix ) {
        for( int i = 0; i < 36; ++i ) {
            radio_memory::append( key, true, prefix + " I will bring a coil of rope to the ferry after dark." );
            radio_memory::append( key, false, "I will keep the gate open until the bell rings." );
        }
    };
    fill( local, secret );
    auto first = npc_chat::request( d, topic, secret, "Good morning." )->result.get();
    REQUIRE( first.recap );
    radio_memory::apply( std::move( *first.recap ) );
    fill( local, secret );
    const auto private_history = radio_memory::prepare( local );
    REQUIRE( private_history.compact );
    REQUIRE( private_history.compact->old_dialogue.find( secret ) != std::string::npos );
    REQUIRE( private_history.recap.find( secret ) != std::string::npos );
    REQUIRE( private_history.recent.front().text.find( secret ) != std::string::npos );
    {
        const override_option history( "LLM_PROMPT_IN_PERSON_HISTORY", "false" );
        const npc_chat::reply reply = npc_chat::request( d, topic, secret, "Good morning." )->result.get();
        CHECK( reply.text == "ollama heard you." );
        CHECK_FALSE( reply.recap );
        const std::string preview = llm_prompt::last_rendered( llm_prompt::conversation::in_person );
        CHECK( preview.find( secret ) == std::string::npos );
        CHECK( preview.find( "Earlier recollections" ) == std::string::npos );
        CHECK( preview.find( "PRIVATE_CARD_316" ) != std::string::npos );
        CHECK( radio_memory::prepare( local ).compact );
    }

    // Each synthetic transport rejects the marker on BOTH calls, and requires
    // the freshly compacted, safe promise in the second request.
    for( const std::string name : {
             "api", "chatgpt", "remote"
         } ) {
        INFO( name );
        const override_option provider( "LLM_INTENT_BACKEND", name == "remote" ? "ollama" : name );
        const override_option endpoint( "LLM_INTENT_OLLAMA_URL", "http://fixture.invalid" );
        fill( hosted, "Casey:" );
        REQUIRE( radio_memory::prepare( hosted ).compact );
        auto work = npc_chat::request( d, topic, secret, "Check the recap." );
        REQUIRE( work->conversation == hosted );
        auto reply = work->result.get();
        REQUIRE( reply.recap );
        CHECK( reply.recap->recap == "The player promised rope after dark." );
        CHECK( reply.text == name + " remembers." );
        const std::string preview = llm_prompt::last_rendered( llm_prompt::conversation::in_person );
        CHECK( preview.find( reply.recap->recap ) != std::string::npos );
        CHECK( preview.find( "Check the recap." ) != std::string::npos );
        CHECK( preview.find( secret ) == std::string::npos );
        CHECK( preview.find( "PRIVATE_CARD_316" ) == std::string::npos );
        radio_memory::apply( std::move( *reply.recap ) );
    }
    CHECK( radio_memory::prepare( local ).recap == private_history.recap );
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "provider-switch" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int sent = 0;
    const auto send = [&]( const semantic_surface_descriptor & frame, const std::string & action,
    const std::string &line = "" ) {
        std::map<std::string, std::string> parameters;
        if( !line.empty() ) {
            parameters["text"] = line;
        }
        REQUIRE( ++sent < 40 );
        REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                           std::to_string( sent ), action, std::nullopt, parameters } ) );
    };
    // Force changes in flight. There is no settings menu in the editor.
    for( const std::string mode_change : { "cancel", "backend", "model" } ) {
        INFO( mode_change );
        for( const std::string stale : { "You are a liar.", "Can we trade?" } ) {
            // Wait for the first packet to reach the UI. A fixed delay can elapse during
            // redraw, in which case "Opening trade" belongs to an already committed turn.
            const auto gate = std::filesystem::u8path( PATH_INFO::user_dir() ) /
                              ( "hold-preview-" + std::to_string( sent ) );
            REQUIRE( std::filesystem::create_directory( gate ) );
            on_out_of_scope release( [&]() {
                std::filesystem::remove( gate );
            } );
            const override_option paused( "LLM_INTENT_OLLAMA_MODEL", "preview:" + gate.u8string() );
            std::optional<override_option> change;
            bool started = false;
            bool preview = false;
            manager.set_descriptor_observer( [&]( const semantic_surface_descriptor &frame ) {
                REQUIRE( frame.kind == "npc_chat" );
                if( !started ) {
                    started = true;
                    send( frame, "npc_chat.say", stale );
                } else if( frame.payload.at( "waiting" ) == "true" ) {
                    if( !preview && !frame.payload.at( "preview" ).empty() ) {
                        REQUIRE( frame.payload.at( "preview" ) == ( stale == "Can we trade?" ? "Take" : "Watc" ) );
                        preview = true;
                        if( mode_change == "cancel" ) {
                            send( frame, "npc_chat.leave" );
                        } else if( mode_change == "backend" ) {
                            change.emplace( "LLM_INTENT_BACKEND", "api" );
                        } else {
                            change.emplace( "LLM_INTENT_OLLAMA_MODEL", "second-shift" );
                        }
                        REQUIRE( std::filesystem::remove( gate ) );
                    }
                } else {
                    REQUIRE( change.has_value() );
                    const auto &history = frame.payload.at( "history" );
                    CHECK( history.find( "Please repeat your last line" ) != std::string::npos );
                    CHECK( history.find( "Watch it." ) == std::string::npos );
                    CHECK( history.find( "Take a look." ) == std::string::npos );
                    CHECK( frame.payload.at( "preview" ).empty() );
                    send( frame, "npc_chat.leave" );
                }
            } );
            g->chat( who.pos_bub() );
            REQUIRE( preview );
            CHECK( who.op_of_u.anger == 0 );
            const auto after = radio_memory::prepare( local );
            REQUIRE( after.compact.has_value() );
            CHECK( after.compact->through == private_history.compact->through );
            CHECK( after.recent.back().sequence == private_history.recent.back().sequence );
        }
    }

    // One open chat, four adapters. The offer is inferred from free speech
    // only by the provider. The engine requires a separate explicit acceptance.
    const std::vector<std::string> providers = { "ollama", "api", "openvino", "chatgpt" };
    std::optional<override_option> selected;
    std::optional<override_option> changed_model;
    mission *quest = nullptr;
    size_t index = 0;
    int phase = -2;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & frame ) {
        INFO( index );
        INFO( phase );
        REQUIRE( frame.kind == "npc_chat" );
        if( frame.payload.at( "waiting" ) == "true" ) {
            return;
        }
        const auto &history = frame.payload.at( "history" );
        const bool can_accept = std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
        []( const semantic_action_descriptor & a ) {
            return a.id == "npc_chat.accept";
        } );
        if( phase == 3 ) {
            REQUIRE( quest->get_assigned_player_id() == get_avatar().getID() );
            ++index;
            REQUIRE( who.chatbin.missions_assigned.size() == index );
            phase = 0;
        }
        if( index == providers.size() ) {
            send( frame, "npc_chat.leave" );
            return;
        }
        const auto &name = providers[index];
        INFO( name );
        REQUIRE( can_accept == ( phase == 2 ) );
        switch( phase++ ) {
            case -2:
                send( frame, "npc_chat.say", "Which shift?" );
                break;
            case -1:
                REQUIRE( history.find( "ollama on synthetic." ) != std::string::npos );
                changed_model.emplace( "LLM_INTENT_OLLAMA_MODEL", "second-shift" );
                send( frame, "npc_chat.say", "Which shift?" );
                break;
            case 0:
                if( index == 0 ) {
                    REQUIRE( history.find( "ollama on second-shift." ) != std::string::npos );
                }
                selected.emplace( "LLM_INTENT_BACKEND", name );
                quest = mission::reserve_new( mission_type_id( "MISSION_GET_FLAG" ), who.getID() );
                REQUIRE( quest );
                who.add_new_mission( quest );
                send( frame, "npc_chat.say", "Good morning." );
                break;
            case 1:
                REQUIRE( history.find( name + " heard you." ) != std::string::npos );
                send( frame, "npc_chat.say", "Need another pair of hands?" );
                break;
            case 2:
                REQUIRE( history.find( name + " has work." ) != std::string::npos );
                REQUIRE_FALSE( quest->is_assigned() );
                send( frame, "npc_chat.accept" );
                break;
        }
    } );
    g->chat( who.pos_bub() );
    REQUIRE( index == providers.size() );
    CHECK_FALSE( npc_chat::accept( d, quest->get_id() ) );
    CHECK( who.chatbin.missions_assigned.size() == providers.size() );
    who.remove_weapon();
    REQUIRE_FALSE( who.has_healing_options().bandage );
    CHECK( equipment() == empty );
    for( const auto &key : {
             local, hosted
         } ) {
        const auto memory = radio_memory::prepare( key );
        CHECK( std::count_if( memory.recent.begin(), memory.recent.end(), []( const auto & turn ) {
            return turn.meeting_event;
        } ) == static_cast<int>( providers.size() ) );
    }
}
#endif
