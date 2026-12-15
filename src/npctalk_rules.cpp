#include "npctalk_rules.h"

#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "auto_pickup.h"
#include "cata_imgui.h"
#include "character.h"
#include "character_id.h"
#include "color.h"
#include "debug.h"
#include "game.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "input_context.h"
#include "input_enums.h"
#include "json.h"
#include "npc.h"
#include "pimpl.h"
#include "semantic_surface.h"
#include "string_formatter.h"
#include "translation.h"
#include "ui_manager.h"

static std::map<cbm_recharge_rule, std::string> recharge_map = {
    {cbm_recharge_rule::CBM_RECHARGE_ALL, "<ally_rule_cbm_recharge_all_text>" },
    {cbm_recharge_rule::CBM_RECHARGE_MOST, "<ally_rule_cbm_recharge_most_text>" },
    {cbm_recharge_rule::CBM_RECHARGE_SOME, "<ally_rule_cbm_recharge_some_text>" },
    {cbm_recharge_rule::CBM_RECHARGE_LITTLE, "<ally_rule_cbm_recharge_little_text>" },
    {cbm_recharge_rule::CBM_RECHARGE_NONE, "<ally_rule_cbm_recharge_none_text>" },
};

static std::map<cbm_reserve_rule, std::string> reserve_map = {
    {cbm_reserve_rule::CBM_RESERVE_ALL, "<ally_rule_cbm_reserve_all_text>" },
    {cbm_reserve_rule::CBM_RESERVE_MOST, "<ally_rule_cbm_reserve_most_text>" },
    {cbm_reserve_rule::CBM_RESERVE_SOME, "<ally_rule_cbm_reserve_some_text>" },
    {cbm_reserve_rule::CBM_RESERVE_LITTLE, "<ally_rule_cbm_reserve_little_text>" },
    {cbm_reserve_rule::CBM_RESERVE_NONE, "<ally_rule_cbm_reserve_none_text>" },
};

static std::map<combat_engagement, std::string> engagement_rules = {
    {combat_engagement::NONE, "<ally_rule_engagement_none>" },
    {combat_engagement::CLOSE, "<ally_rule_engagement_close>" },
    {combat_engagement::WEAK, "<ally_rule_engagement_weak>" },
    {combat_engagement::HIT, "<ally_rule_engagement_hit>" },
    {combat_engagement::ALL, "<ally_rule_engagement_all>" },
    {combat_engagement::FREE_FIRE, "<ally_rule_engagement_free_fire>" },
    {combat_engagement::NO_MOVE, "<ally_rule_engagement_no_move>" },
};

static std::map<aim_rule, std::string> aim_rule_map = {
    {aim_rule::WHEN_CONVENIENT, "<ally_rule_aim_when_convenient>" },
    {aim_rule::SPRAY, "<ally_rule_aim_spray>" },
    {aim_rule::PRECISE, "<ally_rule_aim_precise>" },
    {aim_rule::STRICTLY_PRECISE, "<ally_rule_aim_strictly_precise>" },
};

namespace
{

std::string follower_rule_text( npc &guy, std::string text )
{
    parse_tags( text, get_player_character(), guy );
    return text;
}

void toggle_follower_rule( npc &guy, const ally_rule rule )
{
    const bool enabled = !guy.rules.has_flag( rule );
    guy.rules.toggle_flag( rule );
    guy.rules.toggle_specific_override_state( rule, enabled );
}

void reset_follower_rule( npc &guy, const ally_rule rule )
{
    guy.rules.clear_flag( rule );
    guy.rules.clear_override( rule );
    guy.rules.disable_override( rule );
}

} // namespace

std::map<std::string, std::string> follower_rules_ui::semantic_labels( npc &guy )
{
    std::map<std::string, std::string> labels;
    for( const auto &entry : ally_rule_strs ) {
        labels.emplace( entry.second.rule_true_text, follower_rule_text( guy,
                        entry.second.rule_true_text ) );
        labels.emplace( entry.second.rule_false_text, follower_rule_text( guy,
                        entry.second.rule_false_text ) );
    }
    for( const auto &entry : engagement_rules ) {
        labels.emplace( entry.second, follower_rule_text( guy, entry.second ) );
    }
    for( const auto &entry : aim_rule_map ) {
        labels.emplace( entry.second, follower_rule_text( guy, entry.second ) );
    }
    for( const auto &entry : recharge_map ) {
        labels.emplace( entry.second, follower_rule_text( guy, entry.second ) );
    }
    for( const auto &entry : reserve_map ) {
        labels.emplace( entry.second, follower_rule_text( guy, entry.second ) );
    }
    return labels;
}

std::map<std::string, std::string> follower_rules_ui::semantic_payload(
    npc &guy, const std::map<std::string, std::string> &labels )
{
    std::ostringstream rows;
    JsonOut json( rows );
    json.start_array();
    const std::map<std::string, ally_rule_data> rules( ally_rule_strs.begin(), ally_rule_strs.end() );
    for( const auto &entry : rules ) {
        const bool enabled = guy.effective_follower_rule( entry.second.rule );
        json.start_object();
        json.member( "id", entry.first );
        json.member( "enabled", enabled );
        json.member( "base_enabled", guy.rules.has_flag( entry.second.rule, false ) );
        json.member( "personal_enabled", guy.rules.has_flag( entry.second.rule ) );
        json.member( "override_enabled", guy.rules.has_override_enable( entry.second.rule ) );
        json.member( "patrol_owned", entry.second.rule == ally_rule::ignore_noise &&
                     guy.camp_patrol_owns_sound_rule() );
        json.member( "label", labels.at( enabled ? entry.second.rule_true_text :
                                         entry.second.rule_false_text ) );
        json.end_object();
    }
    json.end_array();
    return {
        { "title", _( "Rules for your follower" ) },
        { "speaker_id", std::to_string( guy.getID().get_value() ) },
        { "speaker_name", guy.disp_name() },
        { "rules", rows.str() },
        { "engagement", labels.at( engagement_rules.at( guy.rules.engagement ) ) },
        { "aim", labels.at( aim_rule_map.at( guy.rules.aim ) ) },
        { "cbm_recharge", labels.at( recharge_map.at( guy.rules.cbm_recharge ) ) },
        { "cbm_reserve", labels.at( reserve_map.at( guy.rules.cbm_reserve ) ) }
    };
}

std::vector<semantic_action_descriptor> follower_rules_ui::semantic_actions(
    npc &guy, const std::map<std::string, std::string> &labels )
{
    std::vector<semantic_action_descriptor> actions = { { "menu.cancel", "", _( "Done" ), true } };
    const std::map<std::string, ally_rule_data> rules( ally_rule_strs.begin(), ally_rule_strs.end() );
    for( const auto &entry : rules ) {
        const bool enabled = guy.effective_follower_rule( entry.second.rule );
        const bool patrol_owned = entry.second.rule == ally_rule::ignore_noise &&
                                  guy.camp_patrol_owns_sound_rule();
        actions.push_back( { "npc_rules.toggle", entry.first,
                             patrol_owned ? _( "Toggle personal preference (patrol duty active)" ) :
                             labels.at( enabled ? entry.second.rule_false_text :
                                        entry.second.rule_true_text ), true } );
        actions.push_back( { "npc_rules.reset", entry.first, _( "Default" ),
                             guy.rules.has_flag( entry.second.rule, false ) ||
                             guy.rules.has_override_enable( entry.second.rule ) ||
                             guy.rules.has_override( entry.second.rule ) } );
    }
    return actions;
}

semantic_action_dispatch_result follower_rules_ui::handle_semantic_request(
    npc &guy, const semantic_action_request &request )
{
    const auto speaker = request.parameters.find( "speaker_id" );
    if( speaker != request.parameters.end() && speaker->second !=
        std::to_string( guy.getID().get_value() ) ) {
        return { false, "wrong_speaker", "" };
    }
    const auto rule = ally_rule_strs.find( request.stable_id.value_or( "" ) );
    if( rule == ally_rule_strs.end() ) {
        return { false, "invalid_rule_id", "" };
    }
    if( request.action_id == "npc_rules.toggle" ) {
        toggle_follower_rule( guy, rule->second.rule );
    } else if( request.action_id == "npc_rules.reset" ) {
        if( !guy.rules.has_flag( rule->second.rule, false ) &&
            !guy.rules.has_override_enable( rule->second.rule ) &&
            !guy.rules.has_override( rule->second.rule ) ) {
            return { false, "already_default", "" };
        }
        reset_follower_rule( guy, rule->second.rule );
    } else {
        return { false, "unadvertised_action", "" };
    }
    return { true, "", "" };
}

void follower_rules_ui::draw_follower_rules_ui( npc *guy )
{
    if( guy == nullptr ) {
        return;
    }
    input_context ctxt;
    follower_rules_ui_impl p_impl;
    p_impl.set_npc_pointer_to( guy );
    p_impl.input_ptr = &ctxt;

    ctxt.register_navigate_ui_list();
    ctxt.register_leftright();
    ctxt.register_action( "MOUSE_MOVE" );
    ctxt.register_action( "CONFIRM", to_translation( "Set, toggle, or reset selected rule" ) );
    ctxt.register_action( "HELP_KEYBINDINGS" );
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "ANY_INPUT" );
    // This is still bizarrely necessary for imgui
    ctxt.set_timeout( 10 );

    // Snippet rendering can vary. Resolve labels once for this owner so an
    // unchanged redraw cannot manufacture a new semantic frame.
    const auto labels = semantic_labels( *guy );
    std::optional<bool> semantic_close_requested;
    std::optional<semantic_surface_scope> semantic_scope;
    if( semantic_surface_manager *manager = active_semantic_surface_manager() ) {
        semantic_scope.emplace( *manager, "npc_rules_menu", _( "Rules for your follower" ),
                                semantic_payload( *guy, labels ), semantic_actions( *guy, labels ),
        [guy, &semantic_close_requested]( const semantic_action_request & request ) {
            if( request.action_id == "menu.cancel" ) {
                semantic_close_requested = true;
                return semantic_action_dispatch_result{ true, "", "" };
            }
            return handle_semantic_request( *guy, request );
        } );
    }

    while( true ) {
        ui_manager::redraw_invalidated();

        if( semantic_scope ) {
            semantic_scope->publish( semantic_payload( *guy, labels ), semantic_actions( *guy, labels ) );
            if( semantic_scope->consume_request() && !semantic_close_requested ) {
                // Publish the actual changed rule state before waiting for
                // another request; native semantic input needs no keypress.
                semantic_scope->publish( semantic_payload( *guy, labels ), semantic_actions( *guy, labels ) );
                p_impl.last_action.clear();
                continue;
            }
        }
        if( semantic_close_requested ) {
            p_impl.last_action = "QUIT";
            semantic_close_requested.reset();
        } else {
            p_impl.last_action = ctxt.handle_input();
        }

        if( p_impl.last_action == "QUIT" || !p_impl.get_is_open() ) {
            break;
        }
    }
}

template<typename T>
void follower_rules_ui_impl::multi_rule_header( const std::string &id, T &rule,
        const std::map<T, std::string> &rule_map, bool should_advance )
{
    if( ImGui::InvisibleButton( id.c_str(), ImVec2( 1.0, 1.0 ) ) || should_advance ) {
        if( rule_map.upper_bound( rule ) == rule_map.end() ) {
            // Then we have the *last* entry the map, so wrap to the first element
            rule = rule_map.begin()->first;
        } else {
            // Assign the next possible value contained in the map.
            rule = rule_map.upper_bound( rule )->first;
        }
        int offset = distance( rule_map.begin(), rule_map.find( rule ) );
        ImGui::SetKeyboardFocusHere( offset );
    }
}

bool follower_rules_ui_impl::rule_button( const char *label ) const
{
    // Curses sends CONFIRM through the input context. ImGui receives
    // navigation, but does not activate the focused button by itself.
    return ImGui::Button( label ) || ( last_action == "CONFIRM" && ImGui::IsItemFocused() );
}

bool follower_rules_ui_impl::setup_button( int &button_num, std::string &label, bool should_color )
{
    bool was_clicked = false;
    ImGui::PushID( button_num );
    button_num++;
    if( should_color ) {
        ImGui::PushStyleColor( ImGuiCol_Button, c_green );
    }
    if( rule_button( label.c_str() ) ) {
        was_clicked = true;
    }
    ImGui::PopID();
    if( should_color ) {
        ImGui::PopStyleColor();
    }
    return was_clicked;
}

bool follower_rules_ui_impl::setup_table_button( int &button_num, std::string &label,
        bool should_color )
{
    ImGui::TableNextColumn();
    return setup_button( button_num, label, should_color );
}

void follower_rules_ui_impl::set_npc_pointer_to( npc *new_guy )
{
    guy = new_guy;
}

std::string follower_rules_ui_impl::get_parsed( std::string initial_string )
{
    std::string string_reference = std::move( initial_string );
    parse_tags( string_reference, get_player_character(), *guy );
    return string_reference;

}

void follower_rules_ui_impl::print_hotkey( input_event &hotkey )
{
    // Padding spaces intentional, so it's obvious that the fake "Hotkey:" header refers to these.
    // TODO: Just reimplement everything as a table...? Would avoid this sort of thing.
    // But surely not *everything* needs to be a table...
    cataimgui::draw_colored_text( string_format( "  %c  ",
                                  static_cast<char>( hotkey.sequence.front() ) ),
                                  c_green );
    ImGui::SameLine();
}

void follower_rules_ui_impl::rules_transfer_popup( bool &exporting_rules, bool &still_in_popup )
{
    std::string toggle_label;
    if( exporting_rules ) {
        cataimgui::draw_colored_text( string_format( _( "Exporting rules from <color_white>%s</color>" ),
                                      guy->disp_name() ), c_blue );
        //~Label for a button used to copy NPC follower rules to another NPC
        toggle_label = _( "Export" );
    } else {
        cataimgui::draw_colored_text( string_format( _( "Importing rules to <color_white>%s</color>" ),
                                      guy->disp_name() ), c_yellow );
        //~Label for a button used to copy NPC follower rules from another NPC
        toggle_label = _( "Import" );
    }
    // Not ideal but leaves plenty of room for even verbose languages. Really anywhere top-right-ish is fine
    ImGui::SameLine( ImGui::GetWindowWidth() * 0.7 );
    if( rule_button( _( "Return to rules settings" ) ) ) {
        still_in_popup = false;
        return;
    }
    if( g->get_follower_list().size() < 2 ) {
        cataimgui::draw_colored_text( string_format(
                                          _( "Functions unavailable.  %s is your only follower." ),
                                          guy->disp_name() ), c_red );
        return;
    }
    if( rule_button( _( "Toggle export/import" ) ) ) {
        exporting_rules = !exporting_rules;
    }
    ImGui::NewLine();
    cataimgui::draw_colored_text( string_format(
                                      _( "Individual settings are colored if they already match to %s." ),
                                      guy->disp_name() ) );
    if( ImGui::BeginTable( "##SETTINGS_SWAP_TABLE", 8, ImGuiTableFlags_None,
                           ImVec2( window_width, window_height ) ) ) {
        ImGui::TableSetupColumn( _( "Name" ), ImGuiTableColumnFlags_WidthStretch,
                                 static_cast<float>( window_width / 8.0f ) );
        ImGui::TableSetupColumn( _( "Behaviors" ), ImGuiTableColumnFlags_WidthStretch,
                                 static_cast<float>( window_width / 8.0f ) );
        ImGui::TableSetupColumn( _( "Aiming" ), ImGuiTableColumnFlags_WidthStretch,
                                 static_cast<float>( window_width / 8.0f ) );
        ImGui::TableSetupColumn( _( "Engagement" ), ImGuiTableColumnFlags_WidthStretch,
                                 static_cast<float>( window_width / 8.0f ) );
        ImGui::TableSetupColumn( _( "CBM recharge" ), ImGuiTableColumnFlags_WidthStretch,
                                 static_cast<float>( window_width / 8.0f ) );
        ImGui::TableSetupColumn( _( "CBM reserve" ), ImGuiTableColumnFlags_WidthStretch,
                                 static_cast<float>( window_width / 8.0f ) );
        ImGui::TableSetupColumn( _( "Pickup list" ), ImGuiTableColumnFlags_WidthStretch,
                                 static_cast<float>( window_width / 8.0f ) );
        ImGui::TableSetupColumn( _( "ALL" ), ImGuiTableColumnFlags_WidthStretch,
                                 static_cast<float>( window_width / 8.0f ) );
        ImGui::TableHeadersRow();
        int button_number = 0;
        for( npc &role_model : g->all_npcs() ) {
            if( &role_model == guy ) {
                continue; // No copying settings to/from yourself
            }
            if( role_model.is_player_ally() ) {
                bool do_flags_overrides = false;
                bool do_aim = false;
                bool do_engagement = false;
                bool do_cbm_recharge = false;
                bool do_cbm_reserve = false;
                bool do_pickup = false;
                bool do_all = false;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                cataimgui::draw_colored_text( role_model.disp_name() );
                /*Flags and overrides*/
                do_flags_overrides = setup_table_button( button_number, toggle_label,
                                     role_model.rules.flags == guy->rules.flags );
                /*Aim rule*/
                do_aim = setup_table_button( button_number, toggle_label,
                                             role_model.rules.aim == guy->rules.aim );
                /*Engagement rule*/
                do_engagement = setup_table_button( button_number, toggle_label,
                                                    role_model.rules.engagement == guy->rules.engagement );
                /*CBM recharge rule*/
                do_cbm_recharge = setup_table_button( button_number, toggle_label,
                                                      role_model.rules.cbm_recharge == guy->rules.cbm_recharge );
                /*CBM reserve rule*/
                do_cbm_reserve = setup_table_button( button_number, toggle_label,
                                                     role_model.rules.cbm_reserve == guy->rules.cbm_reserve );
                /*Pickup whitelist rule*/

                // This is not correct if both have rules and both have *different* rules, but comparison is expensive
                // if( role_model.rules.pickup_whitelist->empty() == guy->rules.pickup_whitelist->empty() )
                do_pickup = setup_table_button( button_number, toggle_label,
                                                role_model.rules.pickup_whitelist->empty() == guy->rules.pickup_whitelist->empty() );
                /*The ALL button*/
                do_all = setup_table_button( button_number, toggle_label,
                                             role_model.rules.flags == guy->rules.flags &&
                                             role_model.rules.aim == guy->rules.aim &&
                                             role_model.rules.engagement == guy->rules.engagement &&
                                             role_model.rules.cbm_recharge == guy->rules.cbm_recharge &&
                                             role_model.rules.cbm_reserve == guy->rules.cbm_reserve &&
                                             role_model.rules.pickup_whitelist->empty() == guy->rules.pickup_whitelist->empty() );
                /*The great swap*/
                // To make this slightly easier...
                npc *guy_with_same = exporting_rules ? guy : &role_model;
                npc *guy_with_new = exporting_rules ? &role_model : guy;
                if( do_flags_overrides || do_all ) {
                    guy_with_new->rules.flags = guy_with_same->rules.flags;
                    guy_with_new->rules.overrides = guy_with_same->rules.overrides;
                    guy_with_new->rules.override_enable = guy_with_same->rules.override_enable;
                }
                if( do_aim || do_all ) {
                    guy_with_new->rules.aim = guy_with_same->rules.aim;
                }
                if( do_engagement || do_all ) {
                    guy_with_new->rules.engagement = guy_with_same->rules.engagement;
                }
                if( do_cbm_recharge || do_all ) {
                    guy_with_new->rules.cbm_recharge = guy_with_same->rules.cbm_recharge;
                }
                if( do_cbm_reserve || do_all ) {
                    guy_with_new->rules.cbm_reserve = guy_with_same->rules.cbm_reserve;
                }
                if( do_pickup || do_all ) {
                    guy_with_new->rules.pickup_whitelist = guy_with_same->rules.pickup_whitelist;
                }
            }
        }
        ImGui::EndTable();
    }
}

template<typename T>
void follower_rules_ui_impl::checkbox( int rule_number, const T &this_rule,
                                       input_event &assigned_hotkey, const input_event &pressed_key, bool confirm_toggle )
{
    ImGui::PushID( rule_number );
    print_hotkey( assigned_hotkey );
    bool rule_enabled = guy->effective_follower_rule( this_rule.rule );
    std::string rules_text = rule_enabled ? this_rule.rule_true_text : this_rule.rule_false_text;
    rules_text = string_format( "%s###CHECK", get_parsed( rules_text ) );
    bool clicked = ImGui::Checkbox( rules_text.c_str(), &rule_enabled );
    bool typed = ( pressed_key == assigned_hotkey ) ||
                 ( confirm_toggle && ImGui::IsItemFocused() );
    bool changed = typed || clicked;
    if( typed ) {
        ImGui::SetKeyboardFocusHere( -1 );
        rule_enabled = !rule_enabled;
    }
    if( changed ) {
        toggle_follower_rule( *guy, this_rule.rule );
    }
    if( this_rule.rule == ally_rule::ignore_noise && guy->camp_patrol_owns_sound_rule() ) {
        ImGui::SameLine();
        ImGui::TextUnformatted( _( "(patrol duty)" ) );
    }
    ImGui::SameLine();
    auto label = _( "Default" );
    auto x = ImGui::GetWindowWidth() - ImGui::GetStyle().ScrollbarSize -
             ImGui::GetStyle().WindowPadding.x - ImGui::CalcTextSize( label, nullptr, true ).x;
    ImGui::SetCursorPosX( x );
    if( rule_button( label ) ) {
        reset_follower_rule( *guy, this_rule.rule );
    }
    if( this_rule.rule == ally_rule::ignore_noise && guy->camp_patrol_owns_sound_rule() ) {
        const bool personal_enabled = guy->rules.has_flag( this_rule.rule );
        const std::string personal_text = get_parsed( personal_enabled ? this_rule.rule_true_text :
                                          this_rule.rule_false_text );
        ImGui::TextUnformatted( string_format( _( "Personal setting: %s" ), personal_text ).c_str() );
    }
    ImGui::PopID();
}

template<typename T>
void follower_rules_ui_impl::radio_group( const std::string &header_id, const char *title, T *rule,
        std::map<T, std::string> &values, input_event &assigned_hotkey, const input_event &pressed_key )
{
    ImGui::Separator();
    ImGui::NewLine();
    multi_rule_header( header_id, * &*rule, values,
                       pressed_key == assigned_hotkey );
    print_hotkey( assigned_hotkey );
    ImGui::SameLine();
    float x = ImGui::GetCursorPosX();
    cataimgui::draw_colored_text( title, c_white );
    for( const std::pair<const T, std::string> &value : values ) {
        std::string rule_text = get_parsed( value.second );
        ImGui::SetCursorPosX( x );
        if( ImGui::RadioButton( rule_text.c_str(), *rule == value.first ) ||
            ( last_action == "CONFIRM" && ImGui::IsItemFocused() ) ) {
            *rule = value.first;
        }
    }
}

void follower_rules_ui_impl::draw_controls()
{
    if( !guy ) {
        debugmsg( "Something has gone very wrong, can't find NPC to set rules for.  Aborting." );
        last_action = "QUIT";
        return;
    }

    bool confirm_toggle = false;
    // ImGui only captures arrow keys by default, we want to also capture the numpad and hjkl
    if( last_action == "QUIT" ) {
        return;
    } else if( last_action == "UP" ) {
        ImGui::NavMoveRequestSubmit( ImGuiDir_Up, ImGuiDir_Up, ImGuiNavMoveFlags_None,
                                     ImGuiScrollFlags_None );
    } else if( last_action == "DOWN" ) {
        ImGui::NavMoveRequestSubmit( ImGuiDir_Down, ImGuiDir_Down, ImGuiNavMoveFlags_None,
                                     ImGuiScrollFlags_None );
    } else if( last_action == "LEFT" ) {
        ImGui::NavMoveRequestSubmit( ImGuiDir_Left, ImGuiDir_Left, ImGuiNavMoveFlags_None,
                                     ImGuiScrollFlags_None );
    } else if( last_action == "RIGHT" ) {
        ImGui::NavMoveRequestSubmit( ImGuiDir_Right, ImGuiDir_Right, ImGuiNavMoveFlags_None,
                                     ImGuiScrollFlags_None );
    } else if( last_action == "CONFIRM" ) {
        confirm_toggle = true;
    }

    ImGui::SetWindowSize( ImVec2( window_width, window_height ), ImGuiCond_Once );

    if( transfer_open ) {
        rules_transfer_popup( exporting, transfer_open );
        return;
    }

    ImGui::InvisibleButton( "TOP_OF_WINDOW_KB_SCROLL_SELECTABLE", ImVec2( 1.0, 1.0 ) );

    const hotkey_queue &hotkeys = hotkey_queue::alphabets();
    input_event assigned_hotkey = input_ptr->first_unassigned_hotkey( hotkeys );
    input_event pressed_key = input_ptr->get_raw_input();

    cataimgui::draw_colored_text( string_format( _( "Rules for your follower, %s" ),
                                  guy->disp_name() ) );
    ImGui::Separator();

    if( rule_button( _( "Import settings from follower" ) ) ) {
        exporting = false;
        transfer_open = true;
        return;
    }
    if( rule_button( _( "Export settings to follower" ) ) ) {
        exporting = true;
        transfer_open = true;
        return;
    }

    cataimgui::draw_colored_text( _( "Hotkey:" ) );
    ImGui::NewLine();


    print_hotkey( assigned_hotkey );
    if( rule_button( _( "Default ALL" ) ) || pressed_key == assigned_hotkey ) {
        ImGui::SetKeyboardFocusHere( -1 );
        // TODO: use query_yn here as a safeguard against fatfingering. Can't use it right now,
        // it destructs the imgui instance(?!) which obviously causes us to crash
        npc_follower_rules default_values; //Call the constructor and let *it* tell us what the default is
        guy->rules = default_values;
    }
    ImGui::NewLine();

    int rule_number = 0;
    /* Handle all of our regular, boolean rules */
    for( const std::pair<const std::string, ally_rule_data> &rule_data : ally_rule_strs ) {
        assigned_hotkey = input_ptr->next_unassigned_hotkey( hotkeys, assigned_hotkey );
        checkbox( rule_number, rule_data.second, assigned_hotkey, pressed_key, confirm_toggle );
        rule_number += 1;
    }

    // Engagement rules require their own set of buttons, each instruction is unique
    assigned_hotkey = input_ptr->next_unassigned_hotkey( hotkeys, assigned_hotkey );
    radio_group( "ENGAGEMENT_RULES", _( "Engagement rules:" ), &guy->rules.engagement, engagement_rules,
                 assigned_hotkey, pressed_key );

    // Aiming rule also has a non-boolean set of values
    assigned_hotkey = input_ptr->next_unassigned_hotkey( hotkeys, assigned_hotkey );
    radio_group( "AIMING_RULES", _( "Aiming rules:" ), &guy->rules.aim, aim_rule_map, assigned_hotkey,
                 pressed_key );

    /* Shows CBM rules, but only if the character has bionics. Must be last because it will
    only appear sometimes and we don't want hotkeys to be different depending on whether
    the character has bionics. That's bad for muscle memory! */
    if( !guy->get_bionics().empty() ) {
        assigned_hotkey = input_ptr->next_unassigned_hotkey( hotkeys, assigned_hotkey );
        radio_group( "RECHARGE_RULES", _( "CBM recharging rules:" ), &guy->rules.cbm_recharge, recharge_map,
                     assigned_hotkey, pressed_key );

        assigned_hotkey = input_ptr->next_unassigned_hotkey( hotkeys, assigned_hotkey );
        radio_group( "RESERVE_RULES", _( "CBM reserve rules" ), &guy->rules.cbm_reserve, reserve_map,
                     assigned_hotkey, pressed_key );
    }

    ImGui::InvisibleButton( "BOTTOM_OF_WINDOW_KB_SCROLL_SELECTABLE", ImVec2( 1.0, 1.0 ) );
}
