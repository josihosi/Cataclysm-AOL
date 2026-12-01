#include "radio_ui.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <string>
#include <utility>
#include <vector>

#include "cata_imgui.h"
#include "avatar.h"
#include "calendar.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "imgui/imgui.h"
#include "imgui/imgui_stdlib.h"
#include "input_context.h"
#include "migo_tower_native.h"
#include "mission.h"
#include "npc.h"
#include "output.h"
#include "point.h"
#include "radio_contacts.h"
#include "radio_dialogue.h"
#include "radio_meeting.h"
#include "radio_memory.h"
#include "speech.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"

namespace
{
constexpr int channel_columns = 4;
constexpr int channels_per_column = radio_contacts::channel_count / channel_columns;

class radio_chat : public cataimgui::window
{
    public:
        radio_chat( int channel, std::string name, const tripoint_abs_omt &transmitter,
                    const std::vector<tripoint_abs_omt> &receivers,
                    const std::vector<radio_contacts::human_contact> &human_receivers ) :
            cataimgui::window( string_format( _( "Radio · Channel %02d" ), channel ),
                               ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoScrollbar ),
            player_name( std::move( name ) ), source( transmitter ), frequency( channel ),
            migo_receivers( receivers ), humans( human_receivers ) {
            draft_ctxt.register_action( "RADIO_CHAT_FOCUS" );
            draft_ctxt.register_action( "QUIT" );
            draft_ctxt.register_action( "ANY_INPUT" );
            ctxt.register_action( "RADIO_CHAT_FOCUS" );
            ctxt.register_action( "RADIO_CHAT_MAP" );
            ctxt.register_action( "RADIO_CHAT_AGREE" );
            ctxt.register_action( "CONFIRM", to_translation( "Activate control" ) );
            ctxt.register_action( "LEFT" );
            ctxt.register_action( "RIGHT" );
            ctxt.register_action( "PAGE_UP" );
            ctxt.register_action( "PAGE_DOWN" );
            ctxt.register_action( "QUIT" );
            ctxt.register_action( "HELP_KEYBINDINGS" );
        }

        void show() {
            while( get_is_open() ) {
                finish_reply();
                ui_manager::redraw();
                if( !get_is_open() ) {
                    break;
                }
                if( pending_button ) {
                    const footer_button button = *pending_button;
                    pending_button.reset();
                    activate( button );
                    continue;
                }
                input_context &active_ctxt = draft_focused ? draft_ctxt : ctxt;
                const std::string action = active_ctxt.handle_input( 25 );
                if( action == "QUIT" ) {
                    break;
                }
                handle_action( action );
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
            const float button_height = 2.4f * line;
            const float footer_padding = 0.45f * line;
            const float footer_height = button_height + 2.0f * footer_padding + 2.0f;
            const float transcript_height = std::max( 2.0f * line,
                                            ImGui::GetContentRegionAvail().y - draft_height -
                                            footer_height - 3.0f * line - 5.0f * spacing );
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

            ImGui::TextUnformatted( human_no_reply ? _( "Message · No reply received" ) : _( "Message" ) );
            if( focus_draft_next_frame ) {
                ImGui::SetKeyboardFocusHere();
                focus_draft_next_frame = false;
            }
            const auto flags = ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_CallbackAlways |
                               ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine |
                               ( draft_focused && !awaiting_reply() ? 0 : ImGuiInputTextFlags_ReadOnly );
            if( awaiting_reply() ) {
                ImGui::PushStyleColor( ImGuiCol_FrameBg, ImVec4( 0.44f, 0.46f, 0.47f, 1.0f ) );
                ImGui::PushStyleVar( ImGuiStyleVar_DisabledAlpha, 1.0f );
                ImGui::BeginDisabled();
            }
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 0.55f * line, 0.35f * line ) );
            const bool submitted = ImGui::InputTextMultiline( "##radio_draft", &draft,
                                   ImVec2( ImGui::GetContentRegionAvail().x, draft_height ),
                                   flags, track_caret, this );
            ImGui::PopStyleVar();
            if( awaiting_reply() ) {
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
                    if( !awaiting_reply() ) {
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
            const std::string map_label = button_label( _( "Map" ), "RADIO_CHAT_MAP" );
            const std::string agree_label = button_label( _( "Agree to meeting" ), "RADIO_CHAT_AGREE" );
            const float width = ImGui::GetContentRegionAvail().x;
            const float half = ( width - ImGui::GetStyle().ItemSpacing.x ) * 0.5f;
            const float label_width = std::max( ImGui::CalcTextSize( map_label.c_str() ).x,
                                                ImGui::CalcTextSize( agree_label.c_str() ).x );
            const float buttons_width = std::min( half, std::max( width * 0.25f,
                                                  label_width + 2.0f * line ) );
            const float right_button_x = ImGui::GetCursorPosX() + width - buttons_width;
            draw_button( footer_button::agree, agree_label, ImVec2( buttons_width, button_height ) );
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
                                     string_format( awaiting_reply() ? _( "Listening…    %1$s Controls    %2$s Exit" ) :
                                                    _( "Enter Send    %1$s Controls    %2$s Exit" ),
                                                    focus_key, close_key ) :
                                     string_format( _( "%1$s Message    Left / Right Select    Enter Activate    %2$s Exit" ),
                                                    focus_key, close_key );
            ImGui::TextDisabled( "%s", hint.c_str() );
        }

    private:
        enum class footer_button : int { map, agree };
        using message = radio_meeting::transcript_line;
        static constexpr ImVec4 focus_color = ImVec4( 0.88f, 0.68f, 0.25f, 1.0f );
        static constexpr ImVec4 selection_color = ImVec4( 1.0f, 0.82f, 0.34f, 1.0f );
        input_context ctxt{ "RADIO_CHAT", keyboard_mode::keychar };
        input_context draft_ctxt{ "RADIO_CHAT", keyboard_mode::keychar };
        const std::string player_name;
        const tripoint_abs_omt source;
        const int frequency;
        const std::vector<tripoint_abs_omt> &migo_receivers;
        const std::vector<radio_contacts::human_contact> &humans;
        const radio_contacts::human_contact *human_contact = nullptr;
        character_id human_speaker;
        std::future<radio_dialogue::reply> human_reply;
        std::optional<radio_meeting::offer> pending_offer;
        bool human_no_reply = false;
        std::string draft;
        std::vector<message> transcript;
        std::string last_spoke;
        std::optional<size_t> callback_divider;
        const SpeechBubble *last_migo_line = nullptr;
        using reply_clock = std::chrono::steady_clock;
        std::optional<reply_clock::time_point> reply_due;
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
            focus_draft_next_frame = !awaiting_reply();
            restore_caret = true;
        }

        std::string button_label( const char *label, const char *action ) const {
            return string_format( _( "%1$s  [%2$s]" ), label, ctxt.get_desc( action, 1 ) );
        }

        void send_draft() {
            if( awaiting_reply() ) {
                return;
            }
            if( draft.find_first_not_of( " \t\r\n" ) != std::string::npos ) {
                human_no_reply = false;
                start_human_reply();
                transcript.push_back( { std::move( draft ), true } );
                for( const tripoint_abs_omt &anchor : migo_receivers ) {
                    migo_tower::receive_radio( anchor, source, to_turn<int>( calendar::turn ) );
                }
                if( !human_contact && !migo_receivers.empty() ) {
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
                                         radio_memory::key_for( candidate, get_avatar().getID() ), frequency );
                        break;
                    }
                }
            }
            if( !speaker ) {
                return;
            }
            human_reply = radio_dialogue::request_reply( *speaker, *human_contact, frequency, draft,
                          last_spoke );
        }

        void finish_reply() {
            std::string speech;
            if( human_reply.valid() &&
                human_reply.wait_for( std::chrono::seconds( 0 ) ) == std::future_status::ready ) {
                radio_dialogue::reply reply = human_reply.get();
                if( reply.recap ) {
                    radio_memory::apply( std::move( *reply.recap ) );
                }
                if( npc *speaker = radio_contacts::find_speaker( *human_contact, source, frequency,
                                    human_speaker ) ) {
                    radio_dialogue::resolve_meeting_reply( reply );
                    if( reply.meeting ) {
                        const std::string previous = pending_offer ?
                                                     pending_offer->describe_exchange() + "\n" +
                                                     pending_offer->describe_goods() : "";
                        human_reply = radio_dialogue::request_meeting( *speaker, std::move( *reply.meeting ),
                                      previous );
                        return;
                    }
                    speech = radio_meeting::update_offer( std::move( reply.checked ), pending_offer );
                } else {
                    pending_offer.reset();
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
                radio_memory::append( radio_memory::key_for( *human_contact, get_avatar().getID() ),
                                      false, speech, frequency );
            }
            transcript.push_back( { std::move( speech ), false } );
            human_no_reply = false;
            pending_scroll = 0;
            scroll_to_latest = true;
        }

        void draw_message( const message &entry ) const {
            const std::string header = entry.from_player ? player_name : _( "Voice" );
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
            if( selected ) {
                ImGui::PushStyleColor( ImGuiCol_Button, selection_color );
                ImGui::PushStyleColor( ImGuiCol_ButtonHovered, selection_color );
                ImGui::PushStyleColor( ImGuiCol_ButtonActive, selection_color );
                ImGui::PushStyleColor( ImGuiCol_Text, ImVec4( 0.13f, 0.10f, 0.05f, 1.0f ) );
            }
            if( ImGui::Button( label.c_str(), size ) ) {
                selected_button = button;
                pending_button = button;
            }
            if( selected ) {
                ImGui::PopStyleColor( 4 );
            }
        }

        bool has_agreed_meeting() const {
            const auto &active = get_avatar().get_active_missions();
            return std::any_of( active.begin(), active.end(), [&]( const mission *quest ) {
                return quest->get_npc_id() == human_speaker && quest->get_radio_meeting();
            } );
        }

        void activate( footer_button button ) {
            cataimgui::client::clear_text_focus();
            if( button == footer_button::map ) {
                restore_on_out_of_scope<bool> restore_visibility( hide_ui );
                hide_ui = true;
                radio_ui::browse_overmap();
            } else if( awaiting_reply() ) {
                popup( _( "Wait for the reply before agreeing." ) );
            } else if( !pending_offer || !human_contact ) {
                popup( has_agreed_meeting() ? _( "You already agreed to a meeting with this voice. Check your journal." ) :
                       _( "You have not agreed to a meeting yet." ) );
            } else if( query_yn( _( "%s\n\nAgree to this meeting?" ), pending_offer->describe_goods() ) ) {
                pending_offer->transcript = transcript;
                const radio_meeting::acceptance result = radio_meeting::accept(
                            get_avatar(), *human_contact, human_speaker, frequency, std::move( *pending_offer ) );
                pending_offer.reset();
                switch( result ) {
                    case radio_meeting::acceptance::agreed:
                        popup( _( "Meeting agreed. Check your journal for the terms." ) );
                        break;
                    case radio_meeting::acceptance::queued:
                        popup( _( "Meeting agreed. The voice will head out when they’re ready." ) );
                        break;
                    case radio_meeting::acceptance::too_far:
                        add_voice_line( _( "That's farther than I can go. Can we meet somewhere closer?" ) );
                        break;
                    case radio_meeting::acceptance::unavailable:
                        popup( _( "The voice couldn't confirm a safe meeting. Ask for another place." ) );
                        break;
                }
            }
            focus_draft();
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
            } else if( action == "PAGE_UP" || action == "PAGE_DOWN" ) {
                pending_scroll = action == "PAGE_UP" ? -1 : 1;
            } else if( !draft_focused && ( action == "LEFT" || action == "RIGHT" ) ) {
                selected_button = action == "LEFT" ? footer_button::agree : footer_button::map;
            } else if( !draft_focused && action == "CONFIRM" ) {
                activate( selected_button );
            }
        }
};

class radio_dial : public cataimgui::window
{
    public:
        explicit radio_dial( const Character &player ) :
            cataimgui::window( _( "Scan channels" ),
                               ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_AlwaysAutoResize ),
            player_name( player.get_name() ), location( player.pos_abs_omt() ),
            contacts( radio_contacts::scan_nearby( location ) ) {
            ctxt.register_cardinal();
            ctxt.register_action( "CONFIRM", to_translation( "Tune" ) );
            ctxt.register_action( "QUIT", to_translation( "Close" ) );
            ctxt.register_action( "HELP_KEYBINDINGS" );
        }

        void show() {
            // Let ImGui measure the new window before drawing the first visible frame.
            ui_manager::redraw();
            while( get_is_open() ) {
                ui_manager::redraw();
                const std::string action = ctxt.handle_input();
                if( action == "QUIT" ) {
                    break;
                }
                if( action == "CONFIRM" ) {
                    tuned_channel = selected.x * channels_per_column + selected.y + 1;
                    restore_on_out_of_scope<bool> restore_visibility( hide_ui );
                    hide_ui = true;
                    radio_chat chat( *tuned_channel, player_name, location,
                                     contacts.migo_receivers[*tuned_channel - 1],
                                     contacts.humans[*tuned_channel - 1] );
                    chat.show();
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
                        const std::string label = string_format( "%02d  %-10s", channel,
                                                  contacts.voices.test( channel - 1 ) ? _( "Voice" ) : "" );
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
            const float status_width = std::max( {
                ImGui::CalcTextSize( string_format( voice_format, radio_contacts::channel_count ).c_str() ).x,
                ImGui::CalcTextSize( string_format( quiet_format, radio_contacts::channel_count ).c_str() ).x,
                ImGui::CalcTextSize( all_quiet ).x
            } );
            const ImVec2 status_position = ImGui::GetCursorScreenPos();
            // Reserve the full status row before tuning so the footer stays in place.
            ImGui::Dummy( ImVec2( status_width, blank_line.y ) );
            std::string status;
            if( tuned_channel ) {
                status = string_format( contacts.voices.test( *tuned_channel - 1 ) ? voice_format : quiet_format,
                                        *tuned_channel );
            } else if( contacts.voices.none() ) {
                status = all_quiet;
            }
            if( !status.empty() ) {
                ImGui::GetWindowDrawList()->AddText( status_position, ImGui::GetColorU32( ImGuiCol_Text ),
                                                     status.c_str() );
            }
            ImGui::PopFont();
            cataimgui::TextKeybinding( ctxt, "CONFIRM", _( "Tune" ), true, 1 );
            ImGui::SameLine();
            cataimgui::TextKeybinding( ctxt, "QUIT", _( "Close" ), true, 1 );
        }

    private:
        const std::string player_name;
        const tripoint_abs_omt location;
        const radio_contacts::scan_result contacts;
        input_context ctxt{ "RADIO_DIAL" };
        point selected = point::zero;
        std::optional<int> tuned_channel;
};
} // namespace

std::optional<int> radio_ui::scan_channels( Character *p, item *, const tripoint_bub_ms & )
{
    if( p && p->is_avatar() ) {
        radio_dial dial( *p );
        dial.show();
    }
    return std::nullopt;
}
