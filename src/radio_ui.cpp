#include "radio_ui.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cata_imgui.h"
#include "avatar.h"
#include "calendar.h"
#include "camp_radio.h"
#include "cata_scope_helpers.h"
#include "catacharset.h"
#include "character.h"
#include "do_turn.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_stdlib.h"
#include "input_context.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "migo_tower_native.h"
#include "mission.h"
#include "npc.h"
#include "npc_chat_actions.h"
#include "output.h"
#include "point.h"
#include "radio_contacts.h"
#include "radio_dialogue.h"
#include "radio_floor.h"
#include "radio_meeting.h"
#include "radio_memory.h"
#include "llm_intent.h"
#include "radio_storm.h"
#include "rng.h"
#include "semantic_surface.h"
#include "speech.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"
#include "uilist.h"

namespace
{
constexpr int channel_columns = 4;
constexpr int channels_per_column = radio_contacts::channel_count / channel_columns;
constexpr std::size_t semantic_draft_max_bytes = 4096;

const std::string &radio_floor_trace_run()
{
    static const std::string bound_run = []() -> std::string {
        const char *opt_in = std::getenv( "OPENCLAW_HARNESS_RADIO_FLOOR_TRACE" );
        const char *run = std::getenv( "OPENCLAW_HARNESS_RUN_ID" );
        const char *semantic_run = std::getenv( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID" );
        const char *sink = std::getenv( "OPENCLAW_HARNESS_SEMANTIC_TRACE_PATH" );
        if( opt_in && std::string_view( opt_in ) == "1" && run && *run && semantic_run &&
            std::string_view( run ) == semantic_run && sink && *sink ) {
            return run;
        }
        return {};
    }();
    return bound_run;
}

std::string transmission_key( int channel )
{
    return "radio_spoke_on_" + std::to_string( channel );
}

bool radio_control_byte( unsigned char ch )
{
    return ( ch < 0x20 && ch != '\n' && ch != '\t' ) || ch == 0x7f;
}

void reset_radio_draft_widget( ImGuiID widget_id )
{
    ImGuiContext *context = ImGui::GetCurrentContext();
    if( !context || !widget_id ) {
        return;
    }
    if( context->ActiveId == widget_id ) {
        cataimgui::client::clear_text_focus();
    }
    // Drop this editor's undo history and deactivated writeback before
    // replacing its text. Reuse its multiline widget.
    if( context->InputTextState.ID == widget_id ) {
        context->InputTextState.ID = 0;
    }
    if( context->InputTextDeactivatedState.ID == widget_id ) {
        context->InputTextDeactivatedState.ID = 0;
    }
}

std::string semantic_audible_text( const std::string &heard, bool single_line = false )
{
    constexpr std::size_t max_characters = 4096;
    std::string text = heard;
    if( text.size() > max_characters ) {
        const utf8_wrapper utf8( text );
        if( utf8.length() > max_characters ) {
            text = utf8.substr( 0, max_characters ).str() + "…";
        }
    }
    std::replace_if( text.begin(), text.end(), [single_line]( unsigned char ch ) {
        return radio_control_byte( ch ) || ( single_line && ( ch == '\n' || ch == '\t' ) );
    }, ' ' );
    return text;
}

class radio_chat : public cataimgui::window
{
    public:
        radio_chat( int channel, std::string name, const tripoint_abs_omt &transmitter,
                    const std::vector<tripoint_abs_omt> &receivers,
                    const std::vector<radio_contacts::human_contact> &human_receivers,
                    const std::string &known_name = {}, std::function<npc *()> reachable = {},
                    const camp_radio::contact *station = nullptr ) :
            cataimgui::window( reachable ? string_format( _( "Radio · %s" ), known_name ) :
                               string_format( _( "Radio · Channel %02d" ), channel ),
                               ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoScrollbar ),
            player_name( std::move( name ) ), source( transmitter ), frequency( channel ),
            migo_receivers( receivers ), humans( human_receivers ),
            shared( humans.size() > 1 ),
            check_contact( std::move( reachable ) ), check_name( known_name ),
            storm( check_contact ? std::nullopt : radio_storm::resume( get_avatar(), frequency ) ) {
            draft_ctxt.register_action( "RADIO_CHAT_FOCUS" );
            draft_ctxt.register_action( "QUIT" );
            draft_ctxt.register_action( "ANY_INPUT" );
            ctxt.register_action( "RADIO_CHAT_FOCUS" );
            ctxt.register_action( "RADIO_CHAT_MAP" );
            ctxt.register_action( "RADIO_CHAT_AGREE" );
            ctxt.register_action( "RADIO_CHAT_LISTEN" );
            ctxt.register_action( "RADIO_CHAT_TRANSMIT" );
            ctxt.register_action( "CONFIRM", to_translation( "Activate control" ) );
            ctxt.register_action( "LEFT" );
            ctxt.register_action( "RIGHT" );
            ctxt.register_action( "PAGE_UP" );
            ctxt.register_action( "PAGE_DOWN" );
            ctxt.register_action( "QUIT" );
            ctxt.register_action( "HELP_KEYBINDINGS" );
            if( station ) {
                draft_ctxt.register_action( "RADIO_CHAT_MAP" );
                draft_ctxt.register_action( "RADIO_CHAT_AGREE" );
                camp_call.emplace( *station );
                transcript.push_back( { camp_call->greeting(), false, check_name } );
            }
            for( const contact &who : humans ) {
                const std::string key = contact_key( who );
                if( const std::string name = radio_memory::known_name( key, key ); !name.empty() ) {
                    audible_names.emplace( key, name );
                }
                if( const std::string name = radio_memory::known_name( key, "player" ); !name.empty() ) {
                    audible_names.emplace( "player", name );
                }
            }
            if( storm ) {
                floor.hold();
                for( std::size_t i = 0; i < storm->transmissions.size(); ++i ) {
                    transcript.push_back( { storm->transmissions[i], true } );
                    show_storm_reply( i );
                }
            }
        }

        void show() {
            std::optional<semantic_surface_scope> semantic_scope;
            bool semantic_close = false;
            semantic_surface_manager *manager = active_semantic_surface_manager();
            while( !semantic_close && ( get_is_open() || ending_due ) ) {
                if( ( check_contact || !humans.empty() ) && local_scope != llm_intent::private_dialogue() ) {
                    break;
                }
                if( std::exchange( review_requested, false ) ) {
                    activate( footer_button::agree );
                }
                if( std::exchange( recreate_chat_scope, false ) ) {
                    semantic_scope.reset();
                }
                finish_reply();
                if( shared && !floor.holds() && !awaiting_reply() && !ending_due ) {
                    advance_floor();
                }
                ui_manager::redraw();
                if( manager && !semantic_scope ) {
                    semantic_scope.emplace( *manager, "radio_chat",
                                            check_contact ? string_format( _( "Radio · %s" ), check_name ) :
                                            string_format( _( "Radio · Channel %02d" ), frequency ),
                                            semantic_payload(), semantic_actions(),
                    [&]( const semantic_action_request &request ) {
                        return dispatch_semantic_action( request, semantic_close );
                    } );
                } else if( semantic_scope ) {
                    semantic_scope->publish( semantic_payload(), semantic_actions() );
                }
                if( ending_due ) {
                    if( reply_clock::now() >= *ending_due ) {
                        radio_storm::resolve_ending( get_avatar(), storm->instance );
                        return;
                    }
                    ctxt.handle_input( 25 );
                    continue;
                }
                if( !get_is_open() ) {
                    break;
                }
                if( pending_button ) {
                    const footer_button button = *pending_button;
                    pending_button.reset();
                    activate( button );
                    continue;
                }
                if( semantic_scope && semantic_scope->consume_request() ) {
                    if( std::exchange( publish_listen_release, false ) ) {
                        // Bind the receipt to the release before the next floor visit.
                        semantic_scope->publish( semantic_payload(), semantic_actions() );
                    }
                    continue;
                }
                input_context &active_ctxt = draft_focused ? draft_ctxt : ctxt;
                std::string action;
                {
                    openclaw_harness_native_input_scope input_phase;
                    action = active_ctxt.handle_input( 25 );
                }
                if( action == "QUIT" ) {
                    break;
                }
                handle_action( action );
            }
            if( storm ) {
                radio_storm::break_contact( get_avatar(), storm->instance );
            }
        }

        void draw() override {
            if( hide_ui ) {
                return;
            }
#if defined(TILES)
            ImGui::PushFont( nullptr, ImGui::GetStyle().FontSizeBase * 1.125f );
#endif
            const float line = ImGui::GetTextLineHeight();
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( line, line ) );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, 6.0f );
            ImGui::PushStyleVar( ImGuiStyleVar_ChildRounding, 4.0f );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 4.0f );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 1.0f );
            ImGui::PushStyleColor( ImGuiCol_WindowBg, ImVec4( 0.071f, 0.085f, 0.091f, 0.99f ) );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, ImVec4( 0.045f, 0.055f, 0.061f, 1.0f ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBg, ImVec4( 0.10f, 0.125f, 0.13f, 1.0f ) );
            ImGui::PushStyleColor( ImGuiCol_Button, ImVec4( 0.16f, 0.20f, 0.21f, 1.0f ) );
            ImGui::PushStyleColor( ImGuiCol_TitleBg, ImVec4( 0.13f, 0.17f, 0.18f, 1.0f ) );
            ImGui::PushStyleColor( ImGuiCol_TitleBgActive, ImVec4( 0.17f, 0.22f, 0.23f, 1.0f ) );
            ImGui::PushStyleColor( ImGuiCol_Border, ImVec4( 0.27f, 0.33f, 0.34f, 1.0f ) );
            cataimgui::window::draw();
            ImGui::PopStyleColor( 7 );
            ImGui::PopStyleVar( 5 );
#if defined(TILES)
            ImGui::PopFont();
#endif
        }

    protected:
        cataimgui::bounds get_bounds() override {
            const ImVec2 viewport = ImGui::GetMainViewport()->Size;
            const float reading_width = 56.0f * ImGui::GetTextLineHeight();
            return { -1.0f, -1.0f, std::min( 0.89f * viewport.x, reading_width ), 0.88f * viewport.y };
        }

        void draw_controls() override {
            const float line = ImGui::GetTextLineHeight();
            const float spacing = ImGui::GetStyle().ItemSpacing.y;
            const float draft_height = 4.0f * line;
            const std::string warning = storm ? radio_storm::warning( storm->transmissions.size() ) :
                                        std::string();
            const float warning_height = warning.empty() ? 0.0f : 2.0f * line + spacing;
            const float button_height = 2.4f * line;
            const float footer_padding = 0.45f * line;
            const float footer_height = button_height + 2.0f * footer_padding + 2.0f;
            const float transcript_height = std::max( 2.0f * line,
                                            ImGui::GetContentRegionAvail().y - draft_height -
                                            footer_height - warning_height - 3.0f * line - 5.0f * spacing );
            ImGui::TextUnformatted( _( "Transcript" ) );
            ImGui::BeginChild( "##radio_transcript", ImVec2( 0.0f, transcript_height ),
                               ImGuiChildFlags_Borders );
            for( size_t i = 0; i < transcript.size(); ++i ) {
                if( callback_divider && *callback_divider == i ) {
                    ImGui::TextDisabled( "%s", last_spoke.c_str() );
                }
                draw_message( transcript[i] );
            }
            if( scroll_to_latest ) {
                ImGui::SetScrollHereY( 1.0f );
                scroll_to_latest = false;
            } else if( pending_scroll != 0 ) {
                ImGui::SetScrollY( ImGui::GetScrollY() + pending_scroll * ImGui::GetWindowHeight() );
                pending_scroll = 0;
            }
            ImGui::EndChild();

            if( !warning.empty() ) {
                const ImVec4 warning_color = storm_is_warned() ? danger_color : selection_color;
                ImGui::PushStyleColor( ImGuiCol_Text, warning_color );
                ImGui::TextWrapped( "%s", warning.c_str() );
                ImGui::PopStyleColor();
            }
            ImGui::TextUnformatted( human_no_reply ? _( "Message · No reply received" ) : _( "Message" ) );
            if( focus_draft_next_frame ) {
                ImGui::SetKeyboardFocusHere();
                focus_draft_next_frame = false;
            }
            const auto flags = ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_CallbackAlways |
                               ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine |
                               ( draft_focused && can_transmit() ? 0 : ImGuiInputTextFlags_ReadOnly );
            if( !can_transmit() ) {
                ImGui::PushStyleColor( ImGuiCol_FrameBg, ImVec4( 0.44f, 0.46f, 0.47f, 1.0f ) );
                ImGui::PushStyleVar( ImGuiStyleVar_DisabledAlpha, 1.0f );
                ImGui::BeginDisabled();
            }
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 0.55f * line, 0.35f * line ) );
            draft_widget_id = ImGui::GetID( "##radio_draft" );
            const bool submitted = ImGui::InputTextMultiline( "##radio_draft", &draft,
                                   ImVec2( ImGui::GetContentRegionAvail().x, draft_height ),
                                   flags, track_caret, this );
            if( ImGui::IsItemEdited() ) {
                ++draft_revision;
            }
            ImGui::PopStyleVar();
            if( !can_transmit() ) {
                ImGui::EndDisabled();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor();
            }
            if( ImGui::IsItemActivated() ) {
                draft_focused = true;
            }
            if( draft_focused ) {
                outline_focus_area();
                if( submitted ) {
                    send_draft();
                    if( can_transmit() ) {
                        ImGui::SetKeyboardFocusHere( -1 );
                        focus_draft_next_frame = false;
                    }
                }
            }

            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( footer_padding, footer_padding ) );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, ImVec4( 0.10f, 0.12f, 0.13f, 1.0f ) );
            ImGui::BeginChild( "##radio_controls", ImVec2( 0.0f, footer_height ),
                               ImGuiChildFlags_Borders,
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
            const std::string map_label = button_label( camp_call ? _( "Destination" ) : _( "Map" ),
                                          "RADIO_CHAT_MAP" );
            const std::string agree_label = button_label( camp_call ? _( "Confirm dispatch" ) :
                                            _( "Agree to meeting" ), "RADIO_CHAT_AGREE" );
            const float width = ImGui::GetContentRegionAvail().x;
            const int button_count = ( storm_is_warned() || ( shared && !storm ) ) ? 3 : 2;
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            const float slot_width = ( width - ( button_count - 1 ) * gap ) / button_count;
            const float label_width = std::max( ImGui::CalcTextSize( map_label.c_str() ).x,
                                                ImGui::CalcTextSize( agree_label.c_str() ).x );
            const float buttons_width = std::min( slot_width, std::max( width * 0.25f,
                                                  label_width + 2.0f * line ) );
            const float right_button_x = ImGui::GetCursorPosX() + width - buttons_width;
            const float middle_x = ImGui::GetCursorPosX() + buttons_width + gap;
            if( check_contact && !camp_call ) {
                ImGui::TextDisabled( "%s", check_name.c_str() );
            } else if( storm ) {
                draw_button( footer_button::listen, button_label( _( "Break contact" ), "RADIO_CHAT_LISTEN" ),
                             ImVec2( buttons_width, button_height ) );
            } else {
                ImGui::BeginDisabled( !can_review_offer() && ( camp_call || !has_agreed_meeting() ) );
                draw_button( footer_button::agree, agree_label, ImVec2( buttons_width, button_height ) );
                ImGui::EndDisabled();
            }
            if( storm_is_warned() || ( shared && !storm ) ) {
                ImGui::SameLine();
                ImGui::SetCursorPosX( middle_x );
                const bool final_send = storm_is_warned();
                draw_button( final_send ? footer_button::transmit : footer_button::listen,
                             final_send ? button_label( _( "Transmit again" ), "RADIO_CHAT_TRANSMIT" ) :
                             button_label( _( "Listen" ), "RADIO_CHAT_LISTEN" ),
                             ImVec2( std::max( 1.0f, right_button_x - middle_x - gap ),
                                     button_height ) );
            }
            ImGui::SameLine();
            ImGui::SetCursorPosX( right_button_x );
            draw_button( footer_button::map, map_label, ImVec2( buttons_width, button_height ) );
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            if( !draft_focused ) {
                outline_focus_area();
            }

            const std::string focus_key = ctxt.get_desc( "RADIO_CHAT_FOCUS", 1 );
            const std::string close_key = ctxt.get_desc( "QUIT", 1 );
            const std::string hint = draft_focused ?
                                     string_format( !can_transmit() ? _( "Listening…    %1$s Controls    %2$s Exit" ) :
                                                    _( "Enter Send    %1$s Controls    %2$s Exit" ),
                                                    focus_key, close_key ) :
                                     string_format( _( "%1$s Message    Left / Right Select    Enter Activate    %2$s Exit" ),
                                                    focus_key, close_key );
            ImGui::TextDisabled( "%s", hint.c_str() );
        }

    private:
        enum class footer_button : int { agree, listen, transmit, map };
        struct message {
            std::string text;
            bool from_player;
            std::string speaker = {};
        };
        // A provider change invalidates drafts, heard names and outstanding proposals together.
        const bool local_scope = llm_intent::private_dialogue();
        const std::function<bool()> session_current = llm_intent::current_session();
        static constexpr ImVec4 focus_color = ImVec4( 0.88f, 0.68f, 0.25f, 1.0f );
        static constexpr ImVec4 selection_color = ImVec4( 1.0f, 0.82f, 0.34f, 1.0f );
        static constexpr ImVec4 danger_color = ImVec4( 1.0f, 0.35f, 0.31f, 1.0f );
        input_context ctxt{ "RADIO_CHAT", keyboard_mode::keychar };
        input_context draft_ctxt{ "RADIO_CHAT", keyboard_mode::keychar };
        const std::string player_name;
        const tripoint_abs_omt source;
        const int frequency;
        const std::vector<tripoint_abs_omt> &migo_receivers;
        using contact = radio_contacts::human_contact;
        std::vector<contact> humans;
        bool shared;
        const std::function<npc *()> check_contact;
        const std::string check_name;
        std::optional<camp_radio::call> camp_call;
        std::string check_key;
        std::optional<std::string> requested_report;
        std::optional<tripoint_abs_omt> requested_camp;
        radio_dialogue::floor_cursor floor;
        std::size_t floor_trace_chat = 0;
        std::size_t floor_trace_lap = 0;
        contact active_contact{};
        struct proposal {
            contact speaker;
            character_id id;
            std::optional<radio_meeting::offer> offer;
        };
        std::map<std::string, proposal> proposals;
        std::map<std::string, std::string> audible_names;
        std::map<std::string, radio_memory::turn> latest_heard;
        std::string reply_target;
        std::optional<radio_storm::exchange> storm;
        const radio_contacts::human_contact *human_contact = nullptr;
        character_id human_speaker;
        std::future<radio_dialogue::reply> human_reply;
        std::optional<radio_meeting::offer> pending_offer;
        std::size_t route_refusals = 0;
        bool human_no_reply = false;
        std::string draft;
        std::size_t draft_revision = 0;
        ImGuiID draft_widget_id = 0;
        bool publish_listen_release = false;
        bool review_requested = false;
        bool recreate_chat_scope = false;
        std::vector<message> transcript;
        std::string last_spoke;
        std::optional<size_t> callback_divider;
        const SpeechBubble *last_migo_line = nullptr;
        using reply_clock = std::chrono::steady_clock;
        std::optional<reply_clock::time_point> reply_due;
        std::optional<reply_clock::time_point> ending_due;
        int caret = 0;
        int pending_scroll = 0;
        bool draft_focused = true;
        bool focus_draft_next_frame = true;
        bool restore_caret = false;
        bool scroll_to_latest = false;
        footer_button selected_button = footer_button::map;
        std::optional<footer_button> pending_button;

        bool awaiting_reply() const {
            return reply_due.has_value() || human_reply.valid();
        }

        bool can_transmit() const {
            return !awaiting_reply() && !ending_due && ( floor.holds() || !shared );
        }

        bool can_listen() const {
            return shared && !storm && can_transmit();
        }

        bool has_draft() const {
            return draft.find_first_not_of( " \t\r\n" ) != std::string::npos;
        }

        bool can_review_offer() const {
            if( storm || ending_due || awaiting_reply() ) {
                return false;
            }
            if( camp_call ) {
                return !camp_call->proposal().empty() && !has_draft();
            }
            if( !shared ) {
                return pending_offer && human_contact;
            }
            // The native chooser revalidates the speaker when review opens.
            return std::any_of( proposals.begin(), proposals.end(), []( const auto &entry ) {
                return entry.second.offer.has_value();
            } );
        }

        semantic_action_dispatch_result dispatch_semantic_action( const semantic_action_request &request,
                bool &semantic_close ) {
            if( request.stable_id ) {
                return { false, "invalid_stable_id" };
            }
            if( request.action_id == "radio_chat.draft" ) {
                const auto text = request.parameters.find( "text" );
                if( request.parameters.size() != 1 || text == request.parameters.end() ||
                    text->second.size() > semantic_draft_max_bytes ||
                    std::any_of( text->second.begin(), text->second.end(), radio_control_byte ) ) {
                    return { false, "invalid_parameters" };
                }
                if( !can_transmit() ) {
                    return { false, "radio_not_ready" };
                }
                if( draft != text->second ) {
                    reset_radio_draft_widget( draft_widget_id );
                    draft = text->second;
                    caret = static_cast<int>( draft.size() );
                    focus_draft();
                }
                // Every accepted edit grants a fresh frame, including an
                // identical replacement or clearing an empty draft.
                ++draft_revision;
                return { true };
            }
            if( !request.parameters.empty() ) {
                return { false, "invalid_parameters" };
            }
            if( request.action_id == "radio_chat.send" && can_transmit() && has_draft() && !storm_is_warned() ) {
                reset_radio_draft_widget( draft_widget_id );
                send_draft();
                return { true };
            }
            if( request.action_id == "radio_chat.transmit_again" && storm_is_warned() &&
                can_transmit() && has_draft() ) {
                // Invoke the same explicit footer choice as the native button.
                activate( footer_button::transmit );
                return { true };
            }
            if( request.action_id == "radio_chat.listen" && can_listen() ) {
                activate( footer_button::listen );
                publish_listen_release = true;
                return { true };
            }
            if( request.action_id == "radio_chat.map" && !ending_due ) {
                // Open the ordinary footer outside transport dispatch so the
                // overmap owns input and chat can recreate its surface on return.
                pending_button = footer_button::map;
                return { true, "", "", true };
            }
            if( request.action_id == "radio_chat.review_offer" && can_review_offer() ) {
                // Open the normal review outside transport dispatch. Its
                // native child owns the explicit decision.
                review_requested = true;
                return { true };
            }
            if( request.action_id == "radio_chat.close" && !ending_due ) {
                semantic_close = true;
                return { true };
            }
            return { false, "radio_not_ready" };
        }

        std::map<std::string, std::string> semantic_payload() const {
            std::map<std::string, std::string> payload = {
                { "channel", std::to_string( frequency ) },
                { "draft_ready", has_draft() ? "true" : "false" },
                { "draft_revision", std::to_string( draft_revision ) },
                { "transcript_lines", std::to_string( transcript.size() ) },
                { "status", ending_due ? "ending" : storm_is_warned() ? "final_send_requires_explicit_action" :
                  awaiting_reply() ? "waiting_for_reply" :
                  human_no_reply ? "no_reply" : can_transmit() ? "ready" : "listening" }
            };
            if( shared && !storm ) {
                payload["shared_floor"] = floor.holds() ? "player" : "released";
                payload["draft_bytes"] = std::to_string( draft.size() );
                payload["draft_caret"] = std::to_string( caret );
                payload["player_transmissions"] = std::to_string( std::count_if( transcript.begin(),
                transcript.end(), []( const message &line ) {
                    return line.from_player;
                } ) );
            }
            if( storm ) {
                const std::string warning = radio_storm::warning( storm->transmissions.size() );
                if( !warning.empty() ) {
                    payload["storm_warning"] = warning;
                }
            }
            const auto heard = std::find_if( transcript.rbegin(), transcript.rend(),
            []( const message &line ) {
                return !line.from_player;
            } );
            if( heard != transcript.rend() ) {
                payload["latest_reply"] = semantic_audible_text( heard->text );
                payload["latest_reply_speaker"] = heard->speaker.empty() ? _( "Voice" ) :
                                                  semantic_audible_text( heard->speaker );
                payload["latest_reply_line"] = std::to_string( std::distance( heard, transcript.rend() ) );
            }
            return payload;
        }

        std::vector<semantic_action_descriptor> semantic_actions() const {
            std::vector<semantic_action_descriptor> actions = {
                { "radio_chat.draft", "", _( "Set radio draft" ), can_transmit() },
                { "radio_chat.send", "", _( "Send radio draft" ), can_transmit() && has_draft() && !storm_is_warned() },
                { "radio_chat.map", "", _( "Map" ), !ending_due },
                {
                    "radio_chat.review_offer", "", camp_call ? _( "Confirm dispatch" ) :
                    _( "Review meeting offer" ), can_review_offer()
                },
                { "radio_chat.close", "", _( "Close conversation" ), !ending_due }
            };
            if( shared && !storm ) {
                actions.push_back( { "radio_chat.listen", "", _( "Listen" ), can_listen() } );
            }
            if( storm_is_warned() ) {
                actions.push_back( { "radio_chat.transmit_again", "", _( "Transmit again" ), can_transmit() && has_draft() } );
            }
            return actions;
        }

        bool storm_is_warned() const {
            return storm && storm->transmissions.size() == 3;
        }

        static int track_caret( ImGuiInputTextCallbackData *data ) {
            auto &chat = *static_cast<radio_chat *>( data->UserData );
            if( chat.restore_caret ) {
                data->CursorPos = std::clamp( chat.caret, 0, data->BufTextLen );
                data->SelectionStart = data->SelectionEnd = data->CursorPos;
                chat.restore_caret = false;
            }
            chat.caret = data->CursorPos;
            return 0;
        }

        void focus_draft() {
            draft_focused = true;
            focus_draft_next_frame = can_transmit();
            restore_caret = true;
        }

        std::string button_label( const char *label, const char *action ) const {
            return string_format( _( "%1$s  [%2$s]" ), label, ctxt.get_desc( action, 1 ) );
        }

        std::string contact_key( const contact &who ) const {
            return radio_memory::key_for( who, get_avatar().getID(), local_scope );
        }

        static std::string announced_name( const std::string &text ) {
            for( const std::string_view prefix : { "I'm ", "I’m ", "My name is ", "Call me ",
                                                 "This is " } ) {
                if( text.compare( 0, prefix.size(), prefix ) == 0 &&
                    text.size() > prefix.size() && text[prefix.size()] >= 'A' &&
                    text[prefix.size()] <= 'Z' ) {
                    return text.substr( prefix.size(), text.find_first_of( " ,.!?\n", prefix.size() ) -
                                        prefix.size() );
                }
            }
            return {};
        }

        std::string named_addressee( const std::string &text, const std::string &speaker ) const {
            std::string result;
            for( const auto &[key, name] : audible_names ) {
                if( key != speaker && text.compare( 0, name.size() + 1, name + ',' ) == 0 ) {
                    if( !result.empty() ) {
                        return {};
                    }
                    result = key;
                }
            }
            if( result.empty() && speaker != "player" && text.compare( 0, 7, "Caller," ) == 0 ) {
                return "player";
            }
            return result;
        }

        void publish_shared( const std::string &sender, const std::string &recipient,
                             const std::string &speech ) {
            const std::string declared = announced_name( speech );
            if( !declared.empty() ) {
                audible_names[sender] = declared;
            }
            const auto listeners = radio_contacts::nearby_humans( source )[frequency - 1];
            const uint64_t event_id = radio_memory::publication();
            for( const contact &listener : listeners ) {
                const std::string key = contact_key( listener );
                const radio_memory::air_identity heard{ sender, recipient,
                    declared.empty() ? radio_memory::known_name( key, sender ) : declared,
                    radio_memory::known_name( key, recipient )
                };
                radio_memory::append_heard( key, heard, speech, frequency, event_id );
                latest_heard[key] = { 0, sender == "player", speech, false, heard };
            }
            const auto sender_name = audible_names.find( sender );
            transcript.push_back( { speech, sender == "player",
                                    sender_name == audible_names.end() ? std::string() : sender_name->second } );
            human_no_reply = false;
            pending_scroll = 0;
            scroll_to_latest = true;
        }

        // The native diagnostic journal binds these rows to the harness run.
        // Budget is process-wide so reopening or retuning cannot reset it.
        void trace_floor( const char *event, std::optional<std::size_t> slot = std::nullopt,
                          const std::string &key = {}, character_id speaker = {} ) {
            const std::string &run = radio_floor_trace_run();
            if( run.empty() ) {
                return;
            }
            constexpr std::size_t record_limit = 128;
            static std::size_t sequence = 0;
            static std::size_t chats = 0;
            if( sequence > record_limit ) {
                return;
            }
            if( floor_trace_chat == 0 ) {
                floor_trace_chat = ++chats;
            }
            const bool truncated = sequence == record_limit;
            std::ostringstream stream;
            JsonOut json( stream );
            json.start_object();
            json.member( "kind", "radio_floor" );
            json.member( "run_id", run );
            json.member( "event", truncated ? "truncated" : event );
            json.member( "sequence", ++sequence );
            json.member( "chat", floor_trace_chat );
            json.member( "channel", frequency );
            json.member( "game_turn", to_turn<int>( calendar::turn ) );
            json.member( "lap", floor_trace_lap );
            if( !truncated && slot ) {
                json.member( "slot", *slot );
                json.member( "contact", key );
                if( speaker.is_valid() ) {
                    json.member( "npc_id", speaker.get_value() );
                }
            }
            if( !truncated && !slot ) {
                json.member( "contacts", humans.size() );
            }
            json.end_object();
            write_native_diagnostic_event( stream.str(), false );
        }

        void advance_floor() {
            const bool tracing = !radio_floor_trace_run().empty();
            if( floor.lap_ended( humans.size() ) ) {
                trace_floor( "lap_end" );
                humans = radio_contacts::nearby_humans( source )[frequency - 1];
                floor.restart_lap();
                if( humans.size() < 2 ) {
                    trace_floor( "shared_end" );
                    shared = false;
                    human_contact = nullptr;
                    pending_offer.reset();
                    if( !humans.empty() ) {
                        const auto remaining = proposals.find( contact_key( humans.front() ) );
                        if( remaining != proposals.end() ) {
                            active_contact = remaining->second.speaker;
                            human_contact = &active_contact;
                            human_speaker = remaining->second.id;
                            pending_offer = std::move( remaining->second.offer );
                        }
                    }
                    if( draft_focused ) {
                        focus_draft();
                    }
                    return;
                }
            }
            const std::size_t slot = floor.next_slot();
            if( tracing && slot == 0 ) {
                ++floor_trace_lap;
                trace_floor( "lap_start" );
            }
            const auto visit = floor.visit( one_in( 2 ) );
            if( tracing ) {
                trace_floor( visit ? "visit_selected" : "visit_silent", slot,
                             slot == 0 ? "player" : contact_key( humans[slot - 1] ) );
            }
            if( !visit ) {
                return;
            }
            if( *visit == 0 ) {
                if( draft_focused ) {
                    focus_draft();
                }
                return;
            }
            const contact &candidate = humans[*visit - 1];
            const std::string key = contact_key( candidate );
            npc *speaker = radio_contacts::find_speaker( candidate, source, frequency );
            if( !speaker ) {
                trace_floor( "speaker_unavailable", slot, key );
                return;
            }
            active_contact = candidate;
            human_contact = &active_contact;
            human_speaker = speaker->getID();
            proposal &entry = proposals[key];
            if( entry.id != human_speaker ) {
                entry = { candidate, human_speaker, std::nullopt };
            }
            radio_dialogue::shared_context context;
            reply_target.clear();
            const auto last = latest_heard.find( key );
            if( last != latest_heard.end() ) {
                context.latest = last->second;
                const auto &air = context.latest->air;
                if( air.speaker != key && ( air.addressee.empty() || air.addressee == key ) ) {
                    reply_target = air.speaker;
                    context.reply_to = air.speaker_name.empty() ?
                                       ( reply_target == "player" ? "the caller" : "the voice who just spoke" ) :
                                       air.speaker_name;
                }
            }
            last_spoke = radio_memory::last_spoke( key, frequency );
            human_reply = radio_dialogue::request_reply( *speaker, candidate, frequency, {},
                          last_spoke, context, entry.offer ? &*entry.offer : nullptr );
            trace_floor( "reply_requested", slot, key, human_speaker );
        }

        void show_storm_reply( std::size_t stage ) {
            for( std::string &speech : radio_storm::reply_at( *storm, stage ) ) {
                transcript.push_back( { std::move( speech ), false } );
            }
            scroll_to_latest = true;
            if( stage == 3 ) {
                ending_due = reply_clock::now() + std::chrono::seconds( 3 );
            }
        }

        void send_draft() {
            if( !session_current() ) {
                return;
            }
            if( !can_transmit() ) {
                return;
            }
            if( has_draft() ) {
                human_no_reply = false;
                if( check_contact ) {
                    if( npc *who = check_contact() ) {
                        human_speaker = who->getID();
                        // Personal check-ins are recalled face to face. Keep station
                        // speech in this call so old positions cannot follow the operator.
                        if( !camp_call ) {
                            check_key = radio_memory::two_way_key( get_avatar().getID(), human_speaker, local_scope );
                        }
                        requested_report = npc_chat::actions::radio_camp_answer( *who, draft );
                        requested_camp = who->assigned_camp;
                        std::optional<std::string> native;
                        if( camp_call ) {
                            transmit_on_channel();
                            native = camp_call->respond( draft );
                            // Never send the camp conversation to a remote runner.
                            if( !native && !local_scope ) {
                                native = requested_report.value_or( camp_call->greeting() );
                            }
                        }
                        if( !native ) {
                            human_reply = radio_dialogue::request_check_in( *who, check_key, draft,
                                          requested_report.has_value(), camp_call ? &*camp_call : nullptr );
                        }
                        transcript.push_back( { draft, true } );
                        if( native ) {
                            transcript.push_back( { *native, false, check_name } );
                        }
                        draft.clear();
                        caret = 0;
                        pending_scroll = 0;
                        scroll_to_latest = true;
                    } else {
                        human_no_reply = true;
                    }
                    focus_draft();
                    return;
                }
                transmit_on_channel();
                const auto signal = radio_storm::audible_signal( get_avatar(), source );
                const std::string addressee = named_addressee( draft, "player" );
                const bool starts_storm = signal && signal->channel == frequency &&
                                          addressee.empty() && ( humans.empty() ||
                                                  ( ( shared || !human_contact ) && one_in( 2 ) ) );
                bool storm_answered = false;
                if( ( storm && addressee.empty() ) || ( !storm && starts_storm ) ) {
                    const int instance = storm ? storm->instance : signal->instance;
                    const std::size_t stage = storm ? storm->transmissions.size() : 0;
                    storm = radio_storm::transmit( get_avatar(), frequency, instance, stage, draft );
                    storm_answered = storm.has_value();
                    if( !storm ) {
                        radio_storm::break_contact( get_avatar(), instance );
                    }
                }
                if( shared ) {
                    publish_shared( "player", addressee, draft );
                    if( storm_answered ) {
                        floor.hold();
                    } else {
                        floor.release();
                        trace_floor( "release_transmit" );
                    }
                } else {
                    if( !storm_answered && ( !storm || !addressee.empty() ) ) {
                        start_human_reply();
                    }
                    transcript.push_back( { draft, true } );
                }
                if( storm_answered ) {
                    show_storm_reply( storm->transmissions.size() - 1 );
                } else if( !shared && !human_contact && !migo_receivers.empty() ) {
                    reply_due = reply_clock::now() + std::chrono::milliseconds( 500 );
                }
                draft.clear();
                caret = 0;
                pending_scroll = 0;
                scroll_to_latest = true;
            }
            focus_draft();
        }

        void start_human_reply() {
            npc *speaker = nullptr;
            if( human_contact ) {
                speaker = radio_contacts::find_speaker( *human_contact, source, frequency, human_speaker );
            } else {
                for( const radio_contacts::human_contact &candidate : humans ) {
                    speaker = radio_contacts::find_speaker( candidate, source, frequency );
                    if( speaker ) {
                        human_contact = &candidate;
                        human_speaker = speaker->getID();
                        last_spoke = radio_memory::last_spoke(
                                         contact_key( candidate ), frequency );
                        break;
                    }
                }
            }
            if( !speaker ) {
                return;
            }
            human_reply = radio_dialogue::request_reply( *speaker, *human_contact, frequency, draft,
                          last_spoke, std::nullopt, pending_offer ? &*pending_offer : nullptr );
        }

        void transmit_on_channel() {
            get_avatar().set_value( transmission_key( frequency ), 1 );
            for( const tripoint_abs_omt &anchor : migo_receivers ) {
                migo_tower::receive_radio( anchor, source, to_turn<int>( calendar::turn ) );
            }
        }

        void finish_reply() {
            std::string speech;
            if( human_reply.valid() &&
                human_reply.wait_for( std::chrono::seconds( 0 ) ) == std::future_status::ready ) {
                radio_dialogue::reply reply = human_reply.get();
                if( !session_current() ) {
                    human_no_reply = true;
                    return;
                }
                if( check_contact ) {
                    npc *who = check_contact();
                    if( !who || who->getID() != human_speaker || transcript.empty() ) {
                        human_no_reply = true;
                        return;
                    }
                    if( reply.recap ) {
                        radio_memory::apply( std::move( *reply.recap ) );
                    }
                    speech = reply.checked.speech;
                    if( requested_report || reply.read_camp_status ) {
                        // The handle belongs to a single question. Re-read the same
                        // camp record even when the model fails and we use native text.
                        const auto report = npc_chat::actions::radio_camp_answer( *who, transcript.back().text );
                        if( requested_camp != who->assigned_camp || !report || report != requested_report ) {
                            speech = _( "I can't confirm that report. Ask again." );
                        } else if( report != npc_chat::actions::camp_status( *who, transcript.back().text ) ) {
                            // Only the status of an actual order needs a timestamp.
                            speech = *report;
                        } else {
                            speech = string_format( _( "As of %1$s — %2$s" ), to_string( calendar::turn ), *report );
                        }
                    }
                    human_no_reply = speech.empty();
                    if( !human_no_reply ) {
                        radio_memory::append( check_key, false, speech );
                        transcript.push_back( { speech, false, check_name } );
                        pending_scroll = 0;
                        scroll_to_latest = true;
                    }
                    if( draft_focused ) {
                        focus_draft();
                    }
                    return;
                }
                if( npc *speaker = radio_contacts::find_speaker( *human_contact, source, frequency,
                                    human_speaker ) ) {
                    if( speaker->getID() != human_speaker ) {
                        human_no_reply = true;
                        return;
                    }
                    if( reply.recap ) {
                        radio_memory::apply( std::move( *reply.recap ) );
                    }
                    auto &offer = shared ? proposals.at( contact_key( *human_contact ) ).offer : pending_offer;
                    if( shared && !reply.focused ) {
                        const std::string spoken = reply.meeting ? reply.meeting->spoken_reply : reply.checked.speech;
                        if( const std::string addressed = named_addressee( spoken, contact_key( *human_contact ) );
                            !addressed.empty() ) {
                            reply_target = addressed;
                        }
                        if( reply_target != "player" ) {
                            if( !spoken.empty() ) {
                                add_voice_line( spoken );
                            }
                            return;
                        }
                    }
                    radio_dialogue::resolve_meeting_reply( reply );
                    if( reply.meeting ) {
                        const std::string previous = offer ?
                                                     offer->describe_exchange() + "\n" +
                                                     offer->describe_goods() : "";
                        human_reply = radio_dialogue::request_meeting( *speaker, std::move( *reply.meeting ),
                                      previous );
                        return;
                    }
                    speech = radio_meeting::update_offer( std::move( reply.checked ), offer, *speaker,
                                                         *human_contact, route_refusals );
                } else {
                    if( !shared ) {
                        pending_offer.reset();
                    }
                }
                human_no_reply = speech.empty();
            } else if( reply_due && reply_clock::now() >= *reply_due ) {
                reply_due.reset();
                last_migo_line = &get_speech( last_migo_line ? "radio_migo_reply" : "radio_migo_opener",
                                              last_migo_line );
                speech = last_migo_line->text.translated();
            } else {
                return;
            }
            if( !speech.empty() ) {
                add_voice_line( std::move( speech ) );
            }
            if( draft_focused ) {
                focus_draft();
            }
        }

        void add_voice_line( std::string speech ) {
            if( human_contact ) {
                if( !callback_divider && !last_spoke.empty() ) {
                    callback_divider = transcript.size();
                }
                if( shared ) {
                    const std::string key = contact_key( *human_contact );
                    publish_shared( key, reply_target, speech );
                    trace_floor( "reply_published", floor.next_slot() - 1, key, human_speaker );
                    return;
                }
                radio_memory::append( contact_key( *human_contact ),
                                      false, speech, frequency );
                if( const std::string declared = announced_name( speech ); !declared.empty() ) {
                    audible_names[contact_key( *human_contact )] = declared;
                }
            }
            transcript.push_back( { std::move( speech ), false } );
            human_no_reply = false;
            pending_scroll = 0;
            scroll_to_latest = true;
        }

        void draw_message( const message &entry ) const {
            const std::string header = entry.from_player ? player_name :
                                       ( entry.speaker.empty() ? _( "Voice" ) : entry.speaker );
            const float line = ImGui::GetTextLineHeight();
            const float padding_x = 0.65f * line;
            const float padding_y = 0.45f * line;
            const float available = ImGui::GetContentRegionAvail().x;
            const float wrap = std::max( 1.0f, available * 0.68f - 2.0f * padding_x );
            const ImVec2 header_size = ImGui::CalcTextSize( header.c_str(), nullptr, false, wrap );
            const ImVec2 text_size = ImGui::CalcTextSize( entry.text.c_str(), nullptr, false, wrap );
            const float width = std::max( header_size.x, text_size.x ) + 2.0f * padding_x;
            const float height = header_size.y + text_size.y + 2.0f * padding_y + 0.25f * line;
            ImVec2 min = ImGui::GetCursorScreenPos();
            if( !entry.from_player ) {
                min.x += available - width;
            }
            ImGui::Dummy( ImVec2( available, height ) );
            if( !ImGui::IsItemVisible() ) {
                return;
            }
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const ImVec2 max( min.x + width, min.y + height );
            const ImVec4 background = entry.from_player ? ImVec4( 0.10f, 0.19f, 0.22f, 1.0f ) :
                                      ImVec4( 0.22f, 0.17f, 0.11f, 1.0f );
            const ImVec4 header_color = entry.from_player ? ImVec4( 0.50f, 0.85f, 0.94f, 1.0f ) :
                                        ImVec4( 1.0f, 0.79f, 0.46f, 1.0f );
            const float header_x = entry.from_player ? min.x + padding_x :
                                   max.x - padding_x - header_size.x;
            draw->AddRectFilled( min, max, ImGui::GetColorU32( background ), 4.0f );
            draw->AddText( nullptr, 0.0f, ImVec2( header_x, min.y + padding_y ),
                           ImGui::GetColorU32( header_color ), header.c_str(), nullptr, wrap );
            draw->AddText( nullptr, 0.0f,
                           ImVec2( min.x + padding_x, min.y + padding_y + header_size.y + 0.25f * line ),
                           ImGui::GetColorU32( ImGuiCol_Text ), entry.text.c_str(), nullptr, wrap );
        }

        static void outline_focus_area() {
            constexpr float inset = 3.0f;
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            // Keep the stroke away from the widget and child-window clip edges.
            ImGui::GetWindowDrawList()->AddRect( ImVec2( min.x + inset, min.y + inset ),
                                                ImVec2( max.x - inset, max.y - inset ),
                                                ImGui::GetColorU32( focus_color ), 3.0f, 2.5f );
        }

        void draw_button( footer_button button, const std::string &label, ImVec2 size ) {
            const bool selected = !draft_focused && selected_button == button;
            const bool warned = button == footer_button::transmit;
            if( selected || warned ) {
                const ImVec4 color = warned ? danger_color : selection_color;
                ImGui::PushStyleColor( ImGuiCol_Button, color );
                ImGui::PushStyleColor( ImGuiCol_ButtonHovered, color );
                ImGui::PushStyleColor( ImGuiCol_ButtonActive, color );
                ImGui::PushStyleColor( ImGuiCol_Text, ImVec4( 0.13f, 0.10f, 0.05f, 1.0f ) );
            }
            if( ImGui::Button( label.c_str(), size ) ) {
                selected_button = button;
                pending_button = button;
            }
            if( selected || warned ) {
                ImGui::PopStyleColor( 4 );
            }
        }

        bool has_agreed_meeting() const {
            const auto &active = get_avatar().get_active_missions();
            return std::any_of( active.begin(), active.end(), [&]( const mission *quest ) {
                return quest->get_npc_id() == human_speaker && quest->get_radio_meeting();
            } );
        }

        proposal *choose_proposal() {
            std::vector<proposal *> choices;
            uilist menu;
            menu.title = _( "Which voice's offer?" );
            int voice_index = 0;
            for( auto &[key, entry] : proposals ) {
                ++voice_index;
                if( entry.offer && radio_contacts::find_speaker( entry.speaker, source, frequency,
                        entry.id ) ) {
                    const auto name = audible_names.find( key );
                    const std::string label = name == audible_names.end() ?
                                              string_format( _( "Voice %d" ), voice_index ) : name->second;
                    menu.addentry( choices.size(), true, MENU_AUTOASSIGN,
                                   label + " · " + entry.offer->describe_goods() + "\n" +
                                   entry.offer->transmission );
                    menu.entries.back().semantic_label = semantic_audible_text( menu.entries.back().txt,
                                                         /* single_line = */ true );
                    choices.push_back( &entry );
                }
            }
            if( choices.size() < 2 ) {
                return choices.empty() ? nullptr : choices.front();
            }
            menu.query();
            return menu.ret >= 0 && static_cast<std::size_t>( menu.ret ) < choices.size() ?
                   choices[menu.ret] : nullptr;
        }

        void refresh_chat_after_modal() {
            semantic_surface_manager *manager = active_semantic_surface_manager();
            if( manager && manager->top() && manager->top()->kind == "radio_chat" ) {
                // Service replies that became ready while the child owned input
                // before publishing the restored chat.
                recreate_chat_scope = manager->withhold_parent_authority_until_recreated( manager->top()->surface_id );
            }
        }

        void activate( footer_button button ) {
            if( camp_call ) {
                if( !session_current() || awaiting_reply() || !check_contact() ||
                    ( button != footer_button::map && ( button != footer_button::agree || !can_review_offer() ) ) ) {
                    return;
                }
                cataimgui::client::clear_text_focus();
                refresh_chat_after_modal();
                std::string speech;
                if( button == footer_button::map ) {
                    restore_on_out_of_scope<bool> restore_visibility( hide_ui );
                    hide_ui = true;
                    const tripoint_abs_omt destination = camp_call->choose_destination();
                    if( !destination.is_invalid() ) {
                        transmit_on_channel();
                        transcript.push_back( { destination.to_string(), true } );
                    }
                    speech = camp_call->select( destination );
                } else {
                    const bool yes = query_yn( "%s", camp_call->proposal() );
                    speech = camp_call->confirm( yes && session_current() && check_contact() );
                }
                transcript.push_back( { speech, false, check_name } );
                scroll_to_latest = true;
                focus_draft();
                return;
            }
            if( check_contact && button != footer_button::map ) {
                return;
            }
            cataimgui::client::clear_text_focus();
            if( button == footer_button::map ) {
                restore_on_out_of_scope<bool> restore_visibility( hide_ui );
                hide_ui = true;
                refresh_chat_after_modal();
                radio_ui::browse_overmap();
            } else if( button == footer_button::listen ) {
                if( storm ) {
                    radio_storm::break_contact( get_avatar(), storm->instance );
                    storm.reset();
                }
                if( shared ) {
                    floor.release();
                    trace_floor( "release_listen" );
                }
            } else if( button == footer_button::transmit ) {
                if( storm_is_warned() ) {
                    send_draft();
                }
            } else if( awaiting_reply() ) {
                refresh_chat_after_modal();
                popup( _( "Wait for the reply before agreeing." ) );
            } else {
                refresh_chat_after_modal();
                proposal *chosen = shared ? choose_proposal() : nullptr;
                auto &offer = chosen ? chosen->offer : pending_offer;
                const contact *recipient = chosen ? &chosen->speaker : ( shared ? nullptr : human_contact );
                const character_id recipient_id = chosen ? chosen->id : human_speaker;
                if( offer && recipient &&
                    query_yn( _( "%s\n\nAgree to this meeting?" ), offer->describe_goods() ) ) {
                    accept_offer( *recipient, recipient_id, offer );
                } else if( !offer || !recipient ) {
                    popup( has_agreed_meeting() ? _( "You already agreed to a meeting with this voice. Check your journal." ) :
                           _( "You have not agreed to a meeting yet." ) );
                }
            }
            focus_draft();
        }

        void accept_offer( const contact &recipient, character_id id,
                           std::optional<radio_meeting::offer> &offer ) {
            offer->transcript.clear();
            offer->transcript.reserve( transcript.size() );
            for( const message &line : transcript ) {
                offer->transcript.push_back( {
                    line.from_player || line.speaker.empty() ? line.text : "[" + line.speaker + "] " + line.text,
                    line.from_player
                } );
            }
            const radio_meeting::acceptance result = radio_meeting::accept(
                        get_avatar(), recipient, id, frequency, std::move( *offer ) );
            offer.reset();
            switch( result ) {
                case radio_meeting::acceptance::agreed:
                    popup( _( "Meeting agreed. Check your journal for the terms." ) );
                    break;
                case radio_meeting::acceptance::queued:
                    popup( _( "Meeting agreed. The voice will head out when they’re ready." ) );
                    break;
                case radio_meeting::acceptance::too_far: {
                    const char *speech = _( "That's farther than I can go. Can we meet somewhere closer?" );
                    if( shared ) {
                        publish_shared( contact_key( recipient ), "player", speech );
                    } else {
                        add_voice_line( speech );
                    }
                    break;
                }
                case radio_meeting::acceptance::unavailable:
                    popup( _( "The voice couldn't confirm a safe meeting. Ask for another place." ) );
                    break;
            }
        }

        void handle_action( const std::string &action ) {
            if( action == "RADIO_CHAT_FOCUS" ) {
                if( draft_focused ) {
                    draft_focused = false;
                    focus_draft_next_frame = false;
                    cataimgui::client::clear_text_focus();
                } else {
                    focus_draft();
                }
            } else if( action == "RADIO_CHAT_MAP" ) {
                activate( footer_button::map );
            } else if( action == "RADIO_CHAT_AGREE" ) {
                activate( footer_button::agree );
            } else if( action == "RADIO_CHAT_LISTEN" ) {
                activate( footer_button::listen );
            } else if( action == "RADIO_CHAT_TRANSMIT" ) {
                activate( footer_button::transmit );
            } else if( action == "PAGE_UP" || action == "PAGE_DOWN" ) {
                pending_scroll = action == "PAGE_UP" ? -1 : 1;
            } else if( !draft_focused && ( action == "LEFT" || action == "RIGHT" ) ) {
                const std::vector<footer_button> controls = storm_is_warned() ?
                        std::vector<footer_button>{ footer_button::listen, footer_button::transmit, footer_button::map } :
                        storm ? std::vector<footer_button>{ footer_button::listen, footer_button::map } :
                        shared ? std::vector<footer_button>{ footer_button::agree, footer_button::listen, footer_button::map } :
                        std::vector<footer_button>{ footer_button::agree, footer_button::map };
                const auto shown = std::find( controls.begin(), controls.end(), selected_button );
                const int size = static_cast<int>( controls.size() );
                const int index = shown == controls.end() ? 0 : static_cast<int>( shown - controls.begin() );
                selected_button = controls[( index + size + ( action == "LEFT" ? -1 : 1 ) ) % size];
            } else if( !draft_focused && action == "CONFIRM" ) {
                activate( selected_button );
            }
        }
};

class radio_dial : public cataimgui::window
{
    public:
        explicit radio_dial( const Character &player, item_location receiver ) :
            cataimgui::window( _( "Scan channels" ),
                               ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_AlwaysAutoResize ),
            player_name( player.get_name() ), location( player.pos_abs_omt() ),
            contacts( radio_contacts::scan_nearby( location ) ),
            handset( receiver && receiver.held_by( player ) && radio_contacts::powered( *receiver ) ?
                     std::move( receiver ) : item_location() ) {
            ctxt.register_cardinal();
            ctxt.register_action( "CONFIRM", to_translation( "Tune" ) );
            ctxt.register_action( "QUIT", to_translation( "Close" ) );
            ctxt.register_action( "HELP_KEYBINDINGS" );
            if( handset ) {
                ctxt.register_action( "RADIO_MONITOR_OFF" );
                stations = camp_radio::stations();
                const int saved = camp_radio::channel( *handset );
                if( saved ) {
                    tuned_channel = saved;
                    selected = point( ( saved - 1 ) / channels_per_column, ( saved - 1 ) % channels_per_column );
                }
            }
        }

        void show() {
            // Let ImGui measure the new window before drawing the first visible frame.
            ui_manager::redraw();
            semantic_surface_manager *manager = active_semantic_surface_manager();
            std::optional<semantic_surface_scope> semantic_scope;
            bool semantic_close = false;
            bool semantic_tune = false;
            bool semantic_off = false;
            while( get_is_open() ) {
                ui_manager::redraw();
                if( !get_is_open() ) {
                    break;
                }
                if( manager && !semantic_scope ) {
                    semantic_scope.emplace( *manager, "radio_dial", _( "Scan channels" ),
                                            semantic_payload(), semantic_actions(),
                    [&]( const semantic_action_request &request ) -> semantic_action_dispatch_result {
                        if( !request.parameters.empty() ) {
                            return { false, "invalid_parameters" };
                        }
                        if( request.action_id == "radio_dial.close" && !request.stable_id ) {
                            semantic_close = true;
                            return { true };
                        }
                        if( request.action_id == "radio_dial.off" && !request.stable_id && handset && tuned_channel ) {
                            semantic_off = true;
                            return { true };
                        }
                        if( request.action_id != "radio_dial.tune" || !request.stable_id ) {
                            return { false, "invalid_stable_id" };
                        }
                        const std::string &target = *request.stable_id;
                        int channel = 0;
                        const auto parsed = std::from_chars( target.data(), target.data() + target.size(), channel );
                        if( parsed.ec != std::errc{} || parsed.ptr != target.data() + target.size() ||
                            channel < 1 || channel > radio_contacts::channel_count || target != std::to_string( channel ) ) {
                            return { false, "invalid_stable_id" };
                        }
                        selected = point( ( channel - 1 ) / channels_per_column,
                                          ( channel - 1 ) % channels_per_column );
                        semantic_tune = true;
                        return { true };
                    } );
                } else if( semantic_scope ) {
                    semantic_scope->publish( semantic_payload(), semantic_actions() );
                }
                std::string action;
                if( !semantic_scope || !semantic_scope->consume_request() ) {
                    openclaw_harness_native_input_scope input_phase;
                    action = ctxt.handle_input( semantic_scope ? 25 : -1 );
                }
                if( semantic_close || action == "QUIT" ) {
                    break;
                }
                if( std::exchange( semantic_off, false ) || action == "RADIO_MONITOR_OFF" ) {
                    if( camp_radio::tune( handset, 0 ) ) {
                        tuned_channel.reset();
                    }
                } else if( semantic_tune || action == "CONFIRM" ) {
                    semantic_tune = false;
                    tuned_channel = selected_channel();
                    if( handset ) {
                        camp_radio::tune( handset, *tuned_channel );
                    }
                    if( semantic_scope ) {
                        // Recreate the dial with the post-conversation status
                        // before it can receipt a close or accept another tune.
                        manager->withhold_parent_authority_until_recreated( semantic_scope->surface_id() );
                    }
                    restore_on_out_of_scope<bool> restore_visibility( hide_ui );
                    hide_ui = true;
                    call_channel( *tuned_channel );
                    semantic_scope.reset();
                    if( get_avatar().is_dead_state() ) {
                        break;
                    }
                } else if( const auto direction = ctxt.get_direction_rel_ms( action ) ) {
                    selected.x = ( selected.x + direction->x() + channel_columns ) % channel_columns;
                    selected.y = std::clamp( selected.y + direction->y(), 0, channels_per_column - 1 );
                }
            }
        }

        void draw() override {
            if( !hide_ui ) {
                cataimgui::window::draw();
            }
        }

    protected:
        void draw_controls() override {
            cataimgui::PushMonoFont();
            const ImVec2 blank_line( 0.0f, ImGui::GetTextLineHeight() );
            ImGui::Dummy( blank_line );
            if( ImGui::BeginTable( "channels", channel_columns,
                                   ImGuiTableFlags_SizingFixedSame | ImGuiTableFlags_NoPadInnerX |
                                   ImGuiTableFlags_NoPadOuterX ) ) {
                for( int row = 0; row < channels_per_column; ++row ) {
                    ImGui::TableNextRow();
                    for( int column = 0; column < channel_columns; ++column ) {
                        ImGui::TableNextColumn();
                        const int channel = column * channels_per_column + row + 1;
                        // Reserve twelve characters beside the channel for scan activity.
                        const std::string label = string_format( "%02d  %-9s%s", channel,
                                                  has_station( channel ) ? _( "Camp" ) :
                                                  contacts.voices.test( channel - 1 ) ? _( "Voice" ) : "",
                                                  get_avatar().maybe_get_value( transmission_key( channel ) ) ? "★" : " " );
                        if( ImGui::Selectable( label.c_str(), selected == point( column, row ) ) ) {
                            selected = point( column, row );
                        }
                    }
                }
                ImGui::EndTable();
            }
            ImGui::Dummy( blank_line );
            const char *voice_format = _( "Voice on channel %02d." );
            const char *quiet_format = _( "Channel %02d is quiet." );
            const char *all_quiet = _( "All channels are quiet." );
            const char *listening = _( "Listening on channel %02d after closing." );
            const float status_width = std::max( {
                handset ? ImGui::CalcTextSize( string_format( listening, radio_contacts::channel_count ).c_str() ).x : 0.0f,
                ImGui::CalcTextSize( string_format( voice_format, radio_contacts::channel_count ).c_str() ).x,
                ImGui::CalcTextSize( string_format( quiet_format, radio_contacts::channel_count ).c_str() ).x,
                ImGui::CalcTextSize( all_quiet ).x
            } );
            const ImVec2 status_position = ImGui::GetCursorScreenPos();
            // Reserve the full status row before tuning so the footer stays in place.
            ImGui::Dummy( ImVec2( status_width, blank_line.y ) );
            std::string status;
            if( handset && tuned_channel ) {
                status = string_format( listening, *tuned_channel );
            } else if( tuned_channel ) {
                status = string_format( contacts.voices.test( *tuned_channel - 1 ) ? voice_format : quiet_format,
                                        *tuned_channel );
            } else if( contacts.voices.none() && stations.empty() ) {
                status = all_quiet;
            }
            if( !status.empty() ) {
                ImGui::GetWindowDrawList()->AddText( status_position, ImGui::GetColorU32( ImGuiCol_Text ),
                                                     status.c_str() );
            }
            ImGui::PopFont();
            cataimgui::TextKeybinding( ctxt, "CONFIRM", _( "Tune" ), true, 1 );
            ImGui::SameLine();
            if( handset && tuned_channel ) {
                cataimgui::TextKeybinding( ctxt, "RADIO_MONITOR_OFF", _( "Stop listening" ), true, 1 );
                ImGui::SameLine();
            }
            cataimgui::TextKeybinding( ctxt, "QUIT", _( "Close" ), true, 1 );
        }

    private:
        const std::string player_name;
        const tripoint_abs_omt location;
        const radio_contacts::scan_result contacts;
        const item_location handset;
        std::vector<camp_radio::contact> stations;
        input_context ctxt{ "RADIO_DIAL" };
        point selected = point::zero;
        std::optional<int> tuned_channel;

        bool has_station( int frequency ) const {
            return std::any_of( stations.begin(), stations.end(), [frequency]( const auto & station ) {
                return station.frequency == frequency;
            } );
        }

        void call_channel( int frequency ) {
            const auto &towers = contacts.migo_receivers[frequency - 1];
            std::vector<camp_radio::contact> available;
            for( const camp_radio::contact &station : stations ) {
                if( station.frequency == frequency && station.resolve() ) {
                    available.push_back( station );
                }
            }
            int choice = 0;
            if( !available.empty() && ( available.size() > 1 || contacts.voices.test( frequency - 1 ) ) ) {
                uilist pick;
                pick.title = _( "Who are you calling?" );
                for( const camp_radio::contact &station : available ) {
                    pick.addentry( station.name + " " + station.center.to_string() );
                }
                pick.addentry( _( "Open channel" ) );
                pick.query();
                if( pick.ret < 0 ) {
                    return;
                }
                choice = pick.ret;
            }
            if( static_cast<size_t>( choice ) < available.size() ) {
                const auto &station = available[choice];
                radio_chat chat( frequency, player_name, location, towers, {}, station.name, [&]() {
                    return handset && handset.held_by( get_avatar() ) && camp_radio::channel( *handset ) == frequency ?
                           station.resolve() : nullptr;
                }, &station );
                chat.show();
            } else {
                radio_chat chat( frequency, player_name, location, towers, contacts.humans[frequency - 1] );
                chat.show();
            }
        }

        int selected_channel() const {
            return selected.x * channels_per_column + selected.y + 1;
        }

        std::map<std::string, std::string> semantic_payload() const {
            return {
                { "channel_count", std::to_string( radio_contacts::channel_count ) },
                { "selected_channel", std::to_string( selected_channel() ) },
                { "tuned_channel", tuned_channel ? std::to_string( *tuned_channel ) : "" }
            };
        }

        std::vector<semantic_action_descriptor> semantic_actions() const {
            std::vector<semantic_action_descriptor> actions;
            for( int channel = 1; channel <= radio_contacts::channel_count; ++channel ) {
                const bool voice = contacts.voices.test( channel - 1 );
                const bool transmitted = get_avatar().maybe_get_value( transmission_key( channel ) ) != nullptr;
                actions.push_back( { "radio_dial.tune", std::to_string( channel ),
                                     string_format( has_station( channel ) ? _( "Channel %02d · Camp%s" ) :
                                                    voice ? _( "Channel %02d · Voice%s" ) : _( "Channel %02d · Quiet%s" ),
                                                    channel, transmitted ? " ★" : "" ), true } );
            }
            if( handset && tuned_channel ) {
                actions.push_back( { "radio_dial.off", "", _( "Stop listening" ), true } );
            }
            actions.push_back( { "radio_dial.close", "", _( "Close dial" ), true } );
            return actions;
        }
};
} // namespace

void radio_ui::check_in( const std::string &name, const std::function<npc *()> &reachable )
{
    if( !reachable || !reachable() ) {
        return;
    }
    const std::vector<tripoint_abs_omt> towers;
    radio_chat call( 0, get_avatar().get_name(), get_avatar().pos_abs_omt(), towers, {}, name, reachable );
    call.show();
}

static void open_dial( Character &player, item_location receiver )
{
    if( !player.is_avatar() ) {
        return;
    }
    std::optional<semantic_surface_manager_session> semantic_session;
    if( !active_semantic_surface_manager() && openclaw_harness_semantic_session_active() ) {
        semantic_session.emplace( openclaw_harness_semantic_surface_manager() );
    }
    radio_dial dial( player, std::move( receiver ) );
    dial.show();
}

std::optional<int> radio_ui::scan_channels( Character *p, item_location &it,
        const tripoint_bub_ms & )
{
    if( p ) {
        open_dial( *p, it );
    }
    return std::nullopt;
}

void radio_ui::scan_channels( Character &player )
{
    open_dial( player, {} );
}
