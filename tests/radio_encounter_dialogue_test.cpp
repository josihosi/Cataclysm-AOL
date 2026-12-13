#include <algorithm>
#include <string>

#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "faction.h"
#include "game.h"
#include "item.h"
#include "item_group.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "mission.h"
#include "npc.h"
#include "overmapbuffer.h"
#include "player_helpers.h"
#include "radio_encounter_fixture_helpers.h"
#include "radio_contacts.h"
#include "radio_meeting.h"
#include "radio_meeting_handoff.h"
#include "radio_meeting_travel.h"
#include "radio_memory.h"
#include "sdl_renderer_recovery.h"
#include "semantic_surface.h"
#include "talker.h"
#include "type_id.h"

#if defined(TILES)
// This case deliberately owns a fresh process and user directory: clear_map and
// clear_avatar do not preserve an incoming world. Run it individually.
TEST_CASE( "radio traveler delivery uses the loaded dialogue exactly once",
           "[.][radio][encounter_regression][isolated_process]" )
{
    restore_radio_fixture_memory restore_memory;
    restore_radio_fixture_zones restore_zones;
    avatar &player = get_avatar();
    REQUIRE( player.get_active_missions().empty() );
    REQUIRE( player.get_completed_missions().empty() );
    REQUIRE( player.get_failed_missions().empty() );
    int active_npcs = 0;
    for( npc &existing : g->all_npcs() ) {
        static_cast<void>( existing );
        ++active_npcs;
    }
    REQUIRE( active_npcs == 0 );
    const time_point previous_time = calendar::turn;
    on_out_of_scope restore_time( [&]() { set_time( previous_time ); } );
    clear_avatar();
    clear_map();
    map &here = get_map();
    player.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    npc &speaker = spawn_npc( point_bub_ms( 61, 60 ), "NPC_debug" );
    const character_id id = speaker.getID();
    const faction_id solo( "solo_radio_dialogue_" + std::to_string( id.get_value() ) );
    REQUIRE( g->faction_manager_ptr->add_new_faction( "Radio traveler", solo, faction_id( "no_faction" ) ) );
    on_out_of_scope remove_faction( [&]() { g->faction_manager_ptr->remove_faction( solo ); } );
    on_out_of_scope remove_speaker( [&]() {
        player.clear_killer();
        g->remove_npc( id );
        const auto actor = overmap_buffer.remove_npc( id );
        if( actor && actor->get_faction() ) {
            actor->get_faction()->remove_member( id );
        }
    } );
    clear_character( speaker, true );
    REQUIRE( speaker.wear_item( item( itype_id( "debug_backpack" ) ), false ).has_value() );
    speaker.setpos( here, tripoint_bub_ms( 61, 60, 0 ), false );
    speaker.set_fac( solo );
    speaker.chatbin.first_topic = "TALK_NONE";
    speaker.personality.aggression = 0;
    speaker.personality.bravery = 0;
    speaker.personality.altruism = 0;
    speaker.op_of_u.fear = 0;
    speaker.op_of_u.trust = 0;
    speaker.set_attitude( NPCATT_NULL );
    REQUIRE( radio_contacts::is_lone_traveler( speaker ) );
    set_time_to_day();
    here.build_map_cache( 0 );
    REQUIRE( speaker.is_active() );
    REQUIRE( rl_dist( player.pos_abs(), speaker.pos_abs() ) == 1 );
    REQUIRE( player.sees( here, speaker.pos_bub( here ) ) );
    speaker.set_wielded_item( item_group::item_from( item_group_id( "charged_two_way_radio" ),
                              calendar::turn ) );
    radio_contacts::assign_traveler_channel( speaker );
    const auto scan = radio_contacts::scan_nearby( player.pos_abs_omt() );
    int channel = 0;
    for( std::size_t index = 0; index < scan.humans.size(); ++index ) {
        for( const auto &contact : scan.humans[index] ) {
            if( contact.traveler == id ) {
                channel = static_cast<int>( index ) + 1;
            }
        }
    }
    REQUIRE( channel > 0 );
    mission *quest = nullptr;
    on_out_of_scope cleanup( [&]() {
        player.reset_all_missions();
        if( quest ) {
            auto &assigned = speaker.chatbin.missions_assigned;
            assigned.erase( std::remove( assigned.begin(), assigned.end(), quest ), assigned.end() );
            remove_radio_fixture_mission( quest );
        }
        clear_avatar();
    } );
    const itype_id rock( "rock" );
    radio_meeting::term term;
    term.item = rock;
    term.amount = 1;
    term.wording = "rock";
    radio_meeting::offer offer;
    offer.landmark = speaker.pos_abs_omt();
    offer.goods.push_back( term );
    const radio_contacts::human_contact contact{ radio_contacts::human_role::traveler, id, {} };
    const auto accepted = radio_meeting::accept( player, contact, id, channel, offer );
    const auto missions = player.get_active_missions();
    if( !missions.empty() ) {
        quest = missions.front();
    }
    REQUIRE( accepted == radio_meeting::acceptance::agreed );
    REQUIRE( missions.size() == 1 );
    REQUIRE( radio_meeting::has_traveler_order( speaker ) );
    const std::string before = radio_meeting::status_for( player, speaker, true );
    CHECK_FALSE( before.empty() );
    const auto recall = [&]( bool local ) {
        return radio_memory::recall( player.getID(), id, local, radio_memory::audience::face_to_face );
    };
    radio_memory::append( radio_memory::key_for( contact, player.getID() ), true,
                          "private meeting marker", channel );
    CHECK( recall( true ).find( "private meeting marker" ) == std::string::npos );
    REQUIRE( std::find( speaker.chatbin.missions_assigned.begin(),
                        speaker.chatbin.missions_assigned.end(), quest ) != speaker.chatbin.missions_assigned.end() );
    player.i_add( item( rock ) );
    player.i_add( item( rock ) );
    const int initial_rocks = speaker.charges_of( rock );
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "radio-traveler-dialogue" );
    semantic_surface_manager_session session( manager );
    int phase = 0;
    int submissions = 0;
    bool first_choice = false;
    bool reply_seen = false;
    bool ordinary_after = false;
    bool repeated_handoff = false;
    bool repeated_reply = false;
    bool ordinary_on_repeat = false;
    manager.set_receipt_observer( [&]( const semantic_action_receipt &receipt ) {
        INFO( receipt.rejection_reason );
        REQUIRE( receipt.accepted );
    } );
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor &frame ) {
        INFO( frame.kind );
        REQUIRE( frame.kind == "dialogue" );
        REQUIRE( ++submissions < 12 );
        const auto current_prompt = frame.payload.find( "prompt" );
        REQUIRE( current_prompt != frame.payload.end() );
        if( phase == 0 ) {
            REQUIRE( player.charges_of( rock ) == 2 );
            REQUIRE( speaker.charges_of( rock ) == initial_rocks );
            REQUIRE( quest->in_progress() );
            CHECK( current_prompt->second.find( "You brought everything. Thanks for coming through." ) == std::string::npos );
        }
        if( phase == 1 && current_prompt->second.find( "You brought everything. Thanks for coming through." ) != std::string::npos ) {
            CHECK( player.charges_of( rock ) == 1 );
            CHECK( speaker.charges_of( rock ) == initial_rocks + 1 );
            CHECK( quest->is_complete( id ) );
            reply_seen = true;
        }
        if( phase == 2 ) {
            const auto prompt = frame.payload.find( "prompt" );
            REQUIRE( prompt != frame.payload.end() );
            CHECK( prompt->second.find( "You brought everything. Thanks for coming through." ) == std::string::npos );
            CHECK_FALSE( std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor &entry ) {
                return entry.id == "dialogue.choose" &&
                       ( entry.label.find( "I brought everything" ) != std::string::npos ||
                         entry.label.find( "I managed to bring some" ) != std::string::npos ||
                         entry.label.find( "No, I'm sorry" ) != std::string::npos );
            } ) );
            ordinary_after = std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor &entry ) {
                return entry.enabled && entry.id == "dialogue.choose" && entry.label.find( "What are you doing?" ) != std::string::npos;
            } );
        }
        const auto choice = std::find_if( frame.valid_actions.begin(), frame.valid_actions.end(),
        [&]( const semantic_action_descriptor &entry ) {
            if( !entry.enabled ) {
                return false;
            }
            if( phase == 0 ) {
                return entry.id == "dialogue.choose" && entry.label.find( "I brought everything" ) != std::string::npos;
            }
            if( phase == 1 ) {
                return entry.id == "dialogue.choose" && entry.label.find( "Continue." ) != std::string::npos;
            }
            return entry.id == "dialogue.cancel";
        } );
        if( phase == 3 ) {
            repeated_reply = repeated_reply || current_prompt->second.find( "You brought everything. Thanks for coming through." ) != std::string::npos;
            ordinary_on_repeat = ordinary_on_repeat || std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor &entry ) {
                return entry.enabled && entry.id == "dialogue.choose" && entry.label.find( "What are you doing?" ) != std::string::npos;
            } );
            repeated_handoff = repeated_handoff || std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor &entry ) {
                return entry.id == "dialogue.choose" &&
                       ( entry.label.find( "I brought everything" ) != std::string::npos ||
                         entry.label.find( "I managed to bring some" ) != std::string::npos ||
                         entry.label.find( "No, I'm sorry" ) != std::string::npos );
            } );
        }
        REQUIRE( choice != frame.valid_actions.end() );
        if( phase == 0 ) {
            first_choice = true;
        }
        if( phase < 2 ) {
            ++phase;
        }
        REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                           "traveler-" + std::to_string( submissions ), choice->id,
                                           choice->stable_id, {} } ) );
    } );
    player.talk_to( get_talker_for( speaker ) );
    CHECK( first_choice );
    CHECK( reply_seen );
    CHECK( ordinary_after );
    REQUIRE( quest->is_complete( id ) );
    CHECK_FALSE( radio_meeting::has_traveler_order( speaker ) );
    const std::string after = radio_meeting::status_for( player, speaker, true );
    CHECK_FALSE( after.empty() );
    CHECK( after != before );
    CHECK( recall( true ).find( "private meeting marker" ) != std::string::npos );
    CHECK( recall( false ).find( "private meeting marker" ) == std::string::npos );
    CHECK( std::find( speaker.chatbin.missions_assigned.begin(),
                      speaker.chatbin.missions_assigned.end(), quest ) == speaker.chatbin.missions_assigned.end() );
    CHECK( player.charges_of( rock ) == 1 );
    CHECK( speaker.charges_of( rock ) == initial_rocks + 1 );
    phase = 3;
    const int before_repeat = submissions;
    player.talk_to( get_talker_for( speaker ) );
    CHECK( submissions > before_repeat );
    CHECK_FALSE( repeated_handoff );
    CHECK_FALSE( repeated_reply );
    CHECK( ordinary_on_repeat );
    CHECK( player.charges_of( rock ) == 1 );
    CHECK( speaker.charges_of( rock ) == initial_rocks + 1 );
}
#endif
