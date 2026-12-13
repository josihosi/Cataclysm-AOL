#pragma once
#ifndef CATA_SRC_DIALOGUE_IMGUI_H
#define CATA_SRC_DIALOGUE_IMGUI_H

#include <functional>
#include <string>
#include <vector>

#include "cata_imgui.h"
#include "color.h"
#include "dialogue.h"
#include "imgui/imgui.h"
#include "panels.h"
#include "translations.h"

namespace npc_chat
{
struct panel;
}

class dialogue_imgui
{
        friend class dialogue_imgui_impl;
    public:
        explicit dialogue_imgui( dialogue *conversation ) : conversation( conversation ) {
        }
        bool in_person = false;
        void draw_dialogue_imgui( bool is_computer, bool is_not_conversation,
                                  const std::string &remote_name,
                                 const std::function<bool( const talk_topic & )> &transition = {} );
    private:
        dialogue *conversation;
};

class dialogue_imgui_impl : public cataimgui::window
{
    public:
        explicit dialogue_imgui_impl( dialogue *conversation, bool is_computer, bool is_not_conversation,
                                      const std::string &remote_name ) : cataimgui::window( _( "Dialogue" ),
                                                  ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav |
                                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollWithMouse |
                                                  ImGuiWindowFlags_NoFocusOnAppearing ),
            is_computer( is_computer ),
            is_not_conversation( is_not_conversation ),
            remote_name( remote_name ),
            conversation( conversation ) {
            if( !remote_name.empty() ) {
                is_remote = true;
            }
        }

    private:
        float window_width = 0.0f;
        float window_height = 0.0f;

        struct history_message {
            inline history_message( nc_color c, const std::string &t ) : color( c ), text( t ) {}

            nc_color color; // Text color when highlighted
            std::string text;
        };

        std::vector<history_message> history;

        std::vector<talk_data> response_list;

        std::vector<std::string> responses_debug;

    public:
        /** Adds a message to the conversation history. */
        void add_to_history( const std::string &text );
        std::string history_text() const;
        /** Adds a message to the conversation history for a given speaker. */
        void add_to_history( const std::string &text, const std::string &speaker_name,
                             nc_color speaker_color );
        void add_to_history( const std::string &text, nc_color color );

        std::string debug_topic_name;

        bool is_computer = false;
        bool is_not_conversation = false;
        // Remote conversation (intercom, radio). Hides physical-presence
        // actions (Look at, Assess, etc.) but keeps normal dialogue style.
        // If remote_name is set, it replaces the NPC name in the header.
        bool is_remote = false;
        std::string remote_name;
        void set_responses( const std::vector<talk_data> &responses );
        void set_responses_debug( const std::vector<std::string> &responses );

        bool show_dynamic_line_conditionals = true;
        bool show_dynamic_line_effects = true;
        bool show_response_conditionals = true;
        bool show_response_effects = true;
        //copy of dialogue::show_all_responses
        bool show_all_responses = false;

        int sel_response = 0;

        cataimgui::scroll scroll_to = cataimgui::scroll::none;

        bool hide_ui = false;
        bool in_person = false;
        bool native_only = false;
        npc_chat::panel *chat = nullptr;
        std::string last_player_line;
        // Pending only for the current invitation. No contract until explicit agreement.
        std::string conditional_offer;

        bool user_clicked_response_button = false;

    private:
        void draw_history() const;
        void draw_responses();
        nc_color default_color() const;

        void draw_dialogue_sidebar() const;
        void draw_dialogue_history();
        void draw_dialogue_responses();
        dialogue *conversation;

        float sidebar_width() const;
        float dialogue_window_width() const;

    protected:
        cataimgui::bounds get_bounds() override;
        void draw_controls() override;
};
#endif // CATA_SRC_DIALOGUE_IMGUI_H
