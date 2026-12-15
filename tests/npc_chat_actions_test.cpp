#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "activity_item_handling.h"
#include "avatar.h"
#include "basecamp.h"
#include "bodypart.h"
#include "calendar.h"
#include "camp_board.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "dialogue.h"
#include "effect.h"
#include "faction.h"
#include "game.h"
#include "item.h"
#include "llm_intent.h"
#include "map.h"
#include "map_helpers.h"
#include "math_parser_diag_value.h"
#include "npc.h"
#include "npc_chat.h"
#include "npc_chat_actions.h"
#include "options_helpers.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "player_helpers.h"
#include "radio_memory.h"
#include "recipe.h"
#include "string_formatter.h"
#include "talker.h"
#include "type_id.h"

static const faction_id faction_your_followers( "your_followers" );
static const recipe_id recipe_bandages( "bandages" );

TEST_CASE( "personal_action_names_are_scoped_to_their_tool", "[npc_chat][npc_chat_actions][nogame]" )
{
    using npc_chat::actions::resolve;
    CHECK( resolve( "open", "give_use" ) == "give_use" );
    CHECK( resolve( "open", "hold" ) == "hold" );
    CHECK( resolve( "open", "care" ) == "care" );
    CHECK( resolve( "order", "sort" ) == "sort" );
    CHECK( resolve( "open", "stop" ) == "stop" );
    CHECK( resolve( "open", "orders" ) == "orders" );
    CHECK( resolve( "order", "stop" ).empty() );
    CHECK( resolve( "read", "work" ) == "work" );
    CHECK( resolve( "read", "own_pack" ) == "own_pack" );
    CHECK( resolve( "camp_request", "craft" ) == "camp_craft" );
    CHECK( resolve( "camp_status", "C1" ) == "camp_status" );
    CHECK( resolve( "camp_review", "C1" ) == "camp_review" );
    CHECK( resolve( "camp_review", "17" ).empty() );
    CHECK( resolve( "camp_review", "C1|order|sort" ).empty() );
    CHECK( resolve( "read", "sort" ).empty() );
    CHECK( resolve( "order", "give_use" ).empty() );
    CHECK( resolve( "open", "abandon_camp" ).empty() );
    CHECK( resolve( "order", "npc_rules_menu" ).empty() );
    CHECK( resolve( "order", "TALK_FRIEND" ).empty() );
}

TEST_CASE( "personal_chat_actions_preserve_native_gates_and_state", "[npc_chat][npc_chat_actions]" )
{
    using npc_chat::actions::available;
    using npc_chat::actions::run;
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
    who.setpos( here, tripoint_bub_ms( 61, 60, 0 ), false );
    who.set_fac( faction_your_followers );
    who.set_attitude( NPCATT_FOLLOW );
    who.chatbin.first_topic = "TALK_FRIEND";
    REQUIRE( npc_chat::random_actor( who ) );
    REQUIRE( who.is_player_ally() );
    dialogue d( get_talker_for( u ), get_talker_for( who ) );
    const talk_topic greeting( "TALK_FRIEND" );
    d.add_topic( greeting );
    d.gen_responses( greeting );
    REQUIRE_FALSE( d.responses.empty() );
    const std::string first = d.responses.front().semantic_stable_id;
    const auto choices = available( d, greeting );
    const auto has = []( const std::vector<std::string> &ids, const std::string &key ) {
        return std::find( ids.begin(), ids.end(), key ) != ids.end();
    };
    CHECK( d.responses.front().semantic_stable_id == first );
    CHECK( d.topic_stack.back().id == greeting.id );
    CHECK_FALSE( who.activity );
    for( const char *verb : { "give_use", "hold", "trade", "orders", "more", "rules", "care",
                             "sort", "build", "mine", "mop", "read", "eread", "read_series",
                             "study", "vehicle_dismantle", "vehicle_repair", "planks", "butcher",
                             "trees", "fish", "farm", "disassemble", "craft" } ) {
        CAPTURE( verb );
        CHECK( has( choices, verb ) );
    }
    CHECK_FALSE( has( choices, "stop" ) );
    CHECK_FALSE( has( choices, "duties" ) );
    CHECK_FALSE( has( choices, "camp_craft" ) );
    CHECK_FALSE( npc_chat::actions::camp_status( who, "How's order 17?" ) );

    SECTION( "the caller cannot invent an order for a special actor or remote contact" ) {
        const std::string list = "Show me the orders I could give you right now.";
        CHECK( npc_chat::actions::prompt( d, greeting, list ).find( "|open|orders" ) != std::string::npos );
        d.by_radio = true;
        CHECK( npc_chat::actions::prompt( d, greeting, list ).empty() );
        CHECK( available( d, greeting ).empty() );
        CHECK_FALSE( run( d, greeting, "sort" ).next );
        CHECK_FALSE( who.activity );
        d.by_radio = false;
        who.idz = npc_template_id( "test_talker" );
        CHECK( available( d, greeting ).empty() );
        CHECK_FALSE( run( d, greeting, "sort" ).next );
        CHECK_FALSE( who.activity );
    }

    SECTION( "a guard without an activity is still on duty" ) {
        REQUIRE_FALSE( who.activity );
        REQUIRE( who.is_following() );
        const auto following = run( d, greeting, "work", "What are you doing now?" );
        CHECK( following.message.find( who.get_current_status() ) != std::string::npos );
        who.set_attitude( NPCATT_NULL );
        who.set_mission( NPC_MISSION_GUARD_ALLY );
        REQUIRE( who.is_guarding() );
        const talk_topic guard( "TALK_FRIEND_GUARD" );
        const auto watch = run( d, guard, "work", "What are you up to?" );
        CHECK( watch.message.find( who.get_current_status() ) != std::string::npos );
        CHECK( watch.message != following.message );
        CHECK( who.is_guarding() );
        CHECK_FALSE( who.activity );
        who.set_mission( NPC_MISSION_GUARD_PATROL );
        CHECK( run( d, guard, "work", "What now?" ).message.find( who.get_current_status() ) !=
               std::string::npos );
    }

    SECTION( "a reopened conversation sees the effective spacing rule" ) {
        const auto status = [&]() {
            return npc_chat::actions::prompt( d, greeting, "How close are you meant to follow?" );
        };
        who.rules.set_flag( ally_rule::follow_close );
        CHECK( status().find( "When following them, you currently stay close." ) != std::string::npos );
        who.rules.clear_flag( ally_rule::follow_close );
        CHECK( status().find( "When following them, you currently give them room." ) != std::string::npos );
        CHECK_FALSE( who.rules.has_flag( ally_rule::follow_close ) );
    }

    SECTION( "a care request is distinct from a bandage the NPC actually has" ) {
        const auto status = [&]() {
            return npc_chat::actions::prompt( d, greeting, "Did I get a bandage on it?" );
        };
        const efftype_id bandaged( "bandaged" );
        const bodypart_id left = bodypart_str_id( "arm_l" ).id();
        CHECK( status().find( "Currently bandaged" ) == std::string::npos );
        who.add_effect( bandaged, 1_hours, left );
        CHECK( status().find( "Currently bandaged: " + body_part_name( left ) ) != std::string::npos );
        {
            const override_option hidden( "LLM_PROMPT_IN_PERSON_CONDITION", "false" );
            CHECK( status().find( "Currently bandaged" ) == std::string::npos );
            CHECK( status().find( "|open|care" ) != std::string::npos );
        }
        who.remove_effect( bandaged, left );
        CHECK( status().find( "Currently bandaged" ) == std::string::npos );
    }

    SECTION( "inspection cannot schedule or supersede work" ) {
        const int moves = who.get_moves();
        const auto location = who.pos_abs();
        const auto original_job = who.job.get_priority_of_job( activity_id( "ACT_MOVE_LOOT" ) );
        CHECK_FALSE( run( d, greeting, "work", "What stopped you?" ).message.empty() );
        CHECK_FALSE( run( d, greeting, "sort", "Why haven't you sorted this?" ).next );
        CHECK_FALSE( who.activity );
        CHECK( who.pos_abs() == location );
        CHECK( who.get_moves() == moves );
        const auto started = run( d, greeting, "sort" );
        REQUIRE( started.next );
        CHECK( started.next->id == "TALK_DONE" );
        REQUIRE( who.activity.id() == activity_id( "ACT_MOVE_LOOT" ) );
        const auto busy = available( d, greeting );
        CHECK_FALSE( has( busy, "sort" ) );
        CHECK( has( busy, "stop" ) );
        const std::string context = npc_chat::actions::prompt( d, greeting, "Take a break." );
        CHECK( context.find( "|open|stop" ) != std::string::npos );
        CHECK( context.find( who.get_current_activity() ) != std::string::npos );
        CHECK_FALSE( run( d, greeting, "mop" ).next );
        CHECK( who.activity.id() == activity_id( "ACT_MOVE_LOOT" ) );
        CHECK( who.job.get_priority_of_job( activity_id( "ACT_MOVE_LOOT" ) ) == original_job );
    }

    SECTION( "only a confirmed interruption is remembered when chat reopens" ) {
        radio_memory::clear();
        on_out_of_scope cleanup( []() {
            radio_memory::clear();
        } );
        const std::string here = npc_chat::memory_key( who );
        const std::string air = npc_chat::memory_key( who, false );
        REQUIRE( run( d, greeting, "sort" ).next );
        REQUIRE( who.activity.id() == activity_id( "ACT_MOVE_LOOT" ) );
        run( d, greeting, "stop", "Hold on a moment.", []( const std::string & ) {
            return false;
        } );
        REQUIRE( who.activity.id() == activity_id( "ACT_MOVE_LOOT" ) );
        CHECK( radio_memory::prepare( here ).recent.empty() );
        CHECK( radio_memory::prepare( air ).recent.empty() );
        run( d, greeting, "stop", "Stop sorting. PRIVATE_DETAIL", []( const std::string & ) {
            return true;
        } );
        REQUIRE_FALSE( who.activity );
        // Retrying an unavailable action cannot create a second receipt.
        run( d, greeting, "stop", "Stop again.", []( const std::string & ) {
            return true;
        } );
        for( const std::string &key : {
                 here, air
             } ) {
            const auto context = radio_memory::prepare( key );
            REQUIRE( context.recent.size() == 1 );
            const auto &event = context.recent.front();
            CHECK( event.meeting_event );
            CHECK( event.text.find( "stopped" ) != std::string::npos );
            CHECK( event.text.find( "PRIVATE_DETAIL" ) == std::string::npos );
        }
    }

    SECTION( "stopping work leaves a recurring camp duty in place" ) {
        const activity_id sorting( "ACT_MOVE_LOOT" );
        REQUIRE( run( d, greeting, "sort" ).next );
        who.assigned_camp = tripoint_abs_omt( 1709, 1709, 0 );
        who.job.set_task_priority( sorting, 5 );
        std::string warning;
        const auto cancelled = run( d, greeting, "stop", "Stop sorting.",
        [&]( const std::string & text ) {
            warning = text;
            return false;
        } );
        who.assigned_camp.reset();
        CHECK_FALSE( cancelled.next );
        CHECK( warning.find( "priority 5" ) != std::string::npos );
        CHECK( who.activity.id() == sorting );
        CHECK( who.job.get_priority_of_job( sorting ) == 5 );
    }

    SECTION( "inferred orders are reviewed against the current actor state" ) {
        int reviews = 0;
        const auto cancelled = run( d, greeting, "sort", "Sort the loot now.",
        [&]( const std::string &text ) {
            ++reviews;
            CHECK_FALSE( text.empty() );
            return false;
        } );
        CHECK_FALSE( cancelled.next );
        CHECK_FALSE( who.activity );
        const auto stale = run( d, greeting, "sort", "Sort the loot now.",
        [&]( const std::string & ) {
            ++reviews;
            who.set_attitude( NPCATT_KILL );
            return true;
        } );
        CHECK( reviews == 2 );
        CHECK_FALSE( stale.next );
        CHECK_FALSE( who.activity );
    }

    SECTION( "an off-map post can report a request but cannot dispatch it on this map" ) {
        const tripoint_abs_omt origin( 1709, 1709, 0 );
        overmap_buffer.add_camp( basecamp( "Outpost", origin ) );
        on_out_of_scope cleanup( [&]() {
            who.assigned_camp.reset();
            overmap_buffer.remove_camp( origin.xy() );
        } );
        basecamp *site = camp_board::at_center( origin );
        REQUIRE( site );
        REQUIRE_FALSE( camp_board::local_map_available( *site ) );
        site->set_owner( faction_your_followers );
        who.assigned_camp = origin;
        who.set_attitude( NPCATT_NULL );
        who.set_mission( NPC_MISSION_CAMP_RESIDENT );
        const talk_topic resident( "TALK_FRIEND_CAMP_RESIDENT" );
        const int id = site->queue_crafting_request( recipe_bandages.obj(), 2, who,
                       "craft two bandages", "bandages", who.getID() );
        const std::string question = string_format( "How's order %d coming along?", id );
        const auto before = npc_chat::actions::radio_camp_answer( who, question );
        REQUIRE( before );
        CHECK( before == npc_chat::actions::camp_status( who, question ) );
        run( d, resident, "camp_review", string_format( "Retry %d", id ), []( std::string_view ) {
            return true;
        } );
        REQUIRE( site->requests().size() == 1 );
        CHECK( site->requests().front().status == "awaiting_approval" );
        CHECK( npc_chat::actions::radio_camp_answer( who, question ) == before );
        CHECK_FALSE( who.has_companion_mission() );
    }

    SECTION( "a camp request is read and reviewed only within the assigned camp" ) {
        const tripoint_abs_omt origin = who.pos_abs_omt();
        overmap_buffer.add_camp( basecamp( "Home", origin ) );
        on_out_of_scope cleanup( [&]() {
            who.assigned_camp.reset();
            overmap_buffer.remove_camp( origin.xy() );
        } );
        basecamp *site = camp_board::at_center( origin );
        REQUIRE( site );
        basecamp &camp = *site;
        REQUIRE( camp_board::local_map_available( camp ) );
        camp.set_owner( faction_your_followers );
        who.assigned_camp = origin;
        who.set_attitude( NPCATT_NULL );
        who.set_mission( NPC_MISSION_CAMP_RESIDENT );
        const talk_topic resident( "TALK_FRIEND_CAMP_RESIDENT" );
        const activity_id sorting( "ACT_MOVE_LOOT" );
        who.job.set_task_priority( sorting, 4 );
        const std::string check = "Why aren't you sorting the loot? Did the priority change?";
        CHECK( npc_chat::actions::factual_check( d, resident, check ) == "work" );
        CHECK( run( d, resident, "work", check ).message.find( "priority 4" ) != std::string::npos );
        CHECK( npc_chat::actions::factual_check( d, resident, "What is your priority in life?" ).empty() );
        CHECK( npc_chat::actions::factual_check( d, resident, "Set sorting priority to 3." ).empty() );
        const std::string followup = "I backed out. What's your actual sorting priority now?";
        CHECK( npc_chat::actions::factual_check( d, resident, followup ) == "work" );
        CHECK( run( d, resident, "work", followup ).message.find( "priority 4" ) != std::string::npos );
        CHECK( npc_chat::actions::factual_check( d, resident,
                "What sort of priority is friendship?" ).empty() );
        const std::string request = "Could we change your sorting priority to six, please?";
        CHECK( npc_chat::actions::factual_check( d, resident, request ).empty() );
        const auto edit = npc_chat::actions::prompt( d, resident, request );
        CHECK( edit.find( "|open|duties" ) != std::string::npos );
        CHECK( edit.find( "activities" ) == std::string::npos );
        CHECK( edit.find( "Suggested priority 6" ) != std::string::npos );
        const auto suggested = [&]( const std::string & text ) {
            return npc_chat::actions::prompt( d, resident, "Set your priority for sorting loot to " + text );
        };
        CHECK( suggested( "four." ).find( "Suggested priority 4" ) != std::string::npos );
        CHECK( suggested( "zero." ).find( "Suggested priority 0" ) != std::string::npos );
        CHECK( suggested( "9." ).find( "Suggested priority 9" ) != std::string::npos );
        CHECK( suggested( "something else." ).find( "Suggested priority" ) == std::string::npos );
        CHECK( who.job.get_priority_of_job( sorting ) == 4 );
        who.job.set_task_priority( sorting, 0 );
        CHECK( run( d, resident, "work", check ).message.find( "priority 0" ) != std::string::npos );
        CHECK( who.job.get_priority_of_job( sorting ) == 0 );
        const std::string order = "craft two bandages";
        REQUIRE( has( available( d, resident, order ), "camp_craft" ) );
        CHECK_FALSE( has( available( d, resident, "Can we craft two bandages?" ), "camp_craft" ) );
        CHECK_FALSE( has( available( d, resident, "craft 99999999999999999999 bandages" ),
                          "camp_craft" ) );
        int reviews = 0;
        const auto decline = [&]( const std::string &text ) {
            ++reviews;
            CHECK_FALSE( text.empty() );
            return false;
        };
        run( d, resident, "camp_craft", order, decline );
        REQUIRE( reviews == 1 );
        CHECK( camp.requests().empty() );
        const int id = camp.queue_crafting_request( recipe_bandages.obj(), 2, who,
                       order, "bandages", who.getID() );
        const std::string question = string_format( "How's order %d coming along?", id );
        const std::string retry = string_format( "Retry %d", id );
        const auto status_prompt = npc_chat::actions::prompt( d, resident, question );
        CHECK( status_prompt.find( "|camp_status|C1" ) != std::string::npos );
        CHECK( status_prompt.find( "|camp_review|C1" ) == std::string::npos );
        CHECK( npc_chat::actions::prompt( d, resident, retry ).find( "|camp_review|C1" ) !=
               std::string::npos );
        CHECK( has( available( d, resident, question ), "camp_status" ) );
        const std::string named = "How's that order for bandages coming along?";
        const auto report_by_name = npc_chat::actions::camp_status( who, named );
        REQUIRE( report_by_name );
        CHECK( report_by_name == npc_chat::actions::camp_status( who, question ) );
        CHECK( run( d, resident, "work", named ).message == *report_by_name );
        REQUIRE( id == 1 );
        CHECK( npc_chat::actions::camp_answer( who, "How's order #1?" ) == report_by_name );
        CHECK( npc_chat::actions::camp_status( who, "How is camp order one coming along?" ) ==
               report_by_name );
        CHECK_FALSE( npc_chat::actions::camp_answer( who, "Are you carrying 1 bandage?" ) );
        CHECK_FALSE( npc_chat::actions::camp_answer( who, "How do you feel about taking orders?" ) );
        CHECK_FALSE( npc_chat::actions::camp_answer( who, "What if I were to cancel order 1?" ) );
        CHECK( npc_chat::actions::camp_answer( who, named ) == report_by_name );
        CHECK_FALSE( npc_chat::actions::camp_status( who, "How are order 1 and order 2?" ) );
        CHECK_FALSE( npc_chat::actions::camp_status( who, "How's that order for 1 bandage going?" ) );
        CHECK_FALSE( has( available( d, resident, "Don't place a camp order for two bandages." ),
                          "camp_craft" ) );
        CHECK_FALSE( has( available( d, resident, "Could we place a camp order for bandages?" ),
                          "camp_craft" ) );
        const std::string explicit_order = "We're running low. Put in a camp order for two bandages.";
        CHECK( has( available( d, resident, explicit_order ), "camp_craft" ) );
        CHECK_FALSE( has( available( d, resident, explicit_order ), "craft" ) );
        CHECK( npc_chat::actions::prompt( d, resident, explicit_order ).find( "|open|" ) ==
               std::string::npos );
        CHECK( npc_chat::actions::prompt( d, resident, explicit_order ).find( "|camp_request|craft" ) !=
               std::string::npos );
        CHECK( available( d, resident, "Until we know, don't approve order 1." ).empty() );
        CHECK( available( d, resident,
                          "Is it possible to put in a camp order for two bandages?" ).empty() );
        CHECK( available( d, resident, "Could we craft two bandages if somebody needed them?" ).empty() );
        CHECK( has( available( d, resident ), "rules" ) );
        CHECK( has( available( d, resident, "Please craft a bandage yourself." ), "craft" ) );
        const auto boundary = npc_chat::actions::radio_camp_answer( who, "Please approve order 1." );
        REQUIRE( boundary );
        CHECK( boundary->find( "in person" ) != std::string::npos );
        CHECK( npc_chat::actions::radio_camp_answer( who, explicit_order ) == boundary );
        CHECK( npc_chat::actions::radio_camp_answer( who, "How is order one?" ) == report_by_name );
        CHECK_FALSE( npc_chat::actions::radio_camp_answer( who,
                     "Please start by telling me your story." ) );
        CHECK_FALSE( npc_chat::actions::camp_answer( who, "Please approve order 1." ) );
        CHECK_FALSE( has( available( d, resident, named ), "camp_review" ) );
        CHECK_FALSE( has( available( d, resident, question ), "camp_review" ) );
        CHECK_FALSE( has( available( d, resident, retry + " and 23" ), "camp_review" ) );
        const auto report = run( d, resident, "camp_status", question, decline );
        CHECK( report.message.find( "bandages" ) != std::string::npos );
        REQUIRE( has( available( d, resident, retry ), "camp_review" ) );
        run( d, resident, "camp_review", retry, decline );
        CHECK( reviews == 2 );
        REQUIRE( camp.requests().size() == 1 );
        CHECK( camp.requests().front().status == "awaiting_approval" );
        run( d, resident, "camp_review", retry, [&]( const std::string & ) {
            ++reviews;
            who.set_attitude( NPCATT_FOLLOW );
            return true;
        } );
        CHECK( reviews == 3 );
        CHECK_FALSE( npc_chat::actions::camp_status( who, question ) );
        CHECK_FALSE( npc_chat::actions::camp_answer( who, question ) );
        CHECK( npc_chat::actions::prompt( d, resident, question ).find( "|camp_status|C1" ) ==
               std::string::npos );
        CHECK( camp.requests().front().status == "awaiting_approval" );
        who.set_attitude( NPCATT_NULL );
        run( d, resident, "camp_review", retry, [&]( const std::string & ) {
            ++reviews;
            return true;
        } );
        CHECK( reviews == 4 );
        REQUIRE( camp.requests().size() == 1 );
        CHECK( camp.requests().front().status == "blocked" );
        const auto place_order = [&]( const std::string &text ) {
            ++reviews;
            CHECK( text.find( "bandages" ) != std::string::npos );
            return true;
        };
        const auto placed = run( d, resident, "camp_craft", order, place_order );
        CHECK( reviews == 5 );
        CAPTURE( placed.message );
        REQUIRE( camp.requests().size() == 2 );
        const auto &last = camp.requests().back();
        CHECK( last.source_utterance == order );
        CHECK( last.heard_by_npc_id == who.getID() );
        CHECK( last.requested_count == 2 );
        CHECK( last.status == "blocked" );
        CHECK( last.request_id != id );
        CHECK( placed.message.find( "bandages" ) != std::string::npos );
        CHECK_FALSE( npc_chat::actions::camp_status( who, named ) );
        const auto unclear = npc_chat::actions::camp_answer( who, named );
        REQUIRE( unclear );
        CHECK( unclear->find( "number" ) != std::string::npos );
        CHECK( unclear->find( "blocked" ) == std::string::npos );
        CHECK_FALSE( has( available( d, resident, named ), "camp_status" ) );
        CHECK( run( d, resident, "work", named ).message.find( "number" ) != std::string::npos );
        run( d, resident, "camp_craft", explicit_order, decline );
        CHECK( reviews == 6 );
        CHECK( camp.requests().size() == 2 );
        run( d, resident, "camp_craft", explicit_order, place_order );
        CHECK( reviews == 7 );
        REQUIRE( camp.requests().size() == 3 );
        CHECK( camp.requests().back().requested_count == 2 );
    }

    SECTION( "report an observed failed attempt without trying again" ) {
        requirement_failure_reasons cause;
        cause.no_path = true;
        const activity_id job( "ACT_MULTIPLE_FISH" );
        multi_activity_actor::activity_failure_message( who, job, cause, false );
        CHECK( who.get_value( "npc_last_work_activity" ).str() == job.str() );
        CHECK( who.get_value( "npc_last_work_reason" ).str() == "no_path" );
        const auto report = run( d, greeting, "work", "What stopped you?" );
        CHECK_FALSE( report.message.empty() );
        CHECK( run( d, greeting, "work" ).message == report.message );
        CHECK_FALSE( who.activity );
    }

    SECTION( "carrying and wearing are different facts" ) {
        const itype_id coat( "coat_winter" );
        REQUIRE( who.wear_item( item( coat ) ) );
        const auto worn = npc_chat::actions::inspect( who, "Are you wearing the jacket?" );
        REQUIRE( worn );
        CHECK( worn->find( "wearing" ) != std::string::npos );
        const std::string question = "Are you holding the puffer jacket now?";
        CHECK( npc_chat::actions::factual_check( d, greeting, question ) == "own_pack" );
        CHECK( npc_chat::actions::inspect( who, question ) == worn );
        CHECK( npc_chat::actions::inspect( who, "Are you wearing the jacket right now?" ) == worn );
        CHECK( npc_chat::actions::factual_check( d, greeting, "Are you still wearing the jacket?" ) ==
               "own_pack" );
        CHECK( run( d, greeting, "own_pack",
                    "Are you wearing the jacket or just carrying it for me?" ).message ==
               *worn );
    }

    SECTION( "a local pack check can reach beyond the provider's candidate list" ) {
        REQUIRE( who.wear_item( item( itype_id( "debug_backpack" ) ) ) );
        const itype_id spoon( "spoon" );
        REQUIRE_FALSE( item( spoon ).count_by_charges() );
        for( int i = 0; i < 105; ++i ) {
            who.i_add( item( spoon ) );
        }
        REQUIRE( who.amount_of( spoon ) == 105 );
        who.i_add( item( itype_id( "hammer" ) ) );
        const auto pack = llm_intent::item_sightings( who, true );
        CHECK( pack.size() >= 106 );
        CHECK( npc_chat::actions::factual_check( d, greeting, "Do you have the hammer?" ) == "own_pack" );
    }

    SECTION( "item questions only read and never pick a recipient or movement target" ) {
        who.i_add( item( itype_id( "rock" ) ) );
        const auto count = who.amount_of( itype_id( "rock" ) );
        REQUIRE( count > 0 );
        const auto location = who.pos_abs();
        const int moves = who.get_moves();
        const auto reply = npc_chat::actions::inspect( who, "Do you have a rock?" );
        REQUIRE( reply );
        CHECK_FALSE( reply->empty() );
        CHECK( npc_chat::actions::inspect( who, "Can you check your bag for a rock?" ) == reply );
        const std::string followup = "And what about the rock? Do you have it in your pack?";
        CHECK( npc_chat::actions::inspect( who, followup ) == reply );
        CHECK( npc_chat::actions::factual_check( d, greeting, followup ) == "own_pack" );
        const std::string no_trade = "Are you holding the puffer jacket?";
        CHECK( npc_chat::actions::factual_check( d, greeting, no_trade ) == "own_pack" );
        CHECK( run( d, greeting, "own_pack", no_trade ).message == "I don't see that in my things." );
        CHECK( npc_chat::actions::factual_check( d, greeting, "Are you wearing my puffer jacket?" ) ==
               "own_pack" );
        CHECK( npc_chat::actions::factual_check( d, greeting,
                "Are you carrying the weight of the world?" ).empty() );
        const std::string missing = "What about the puffer jacket? Is it in your bag?";
        CHECK( npc_chat::actions::factual_check( d, greeting, missing ) == "own_pack" );
        CHECK( run( d, greeting, "own_pack", missing ).message == "I don't see that in my things." );
        CHECK( npc_chat::actions::factual_check( d, greeting,
                "What about the rock? Do you remember where we met?" ).empty() );
        const std::string question = "Could you check your own pack for a rock? I need a weight.";
        CHECK( npc_chat::actions::factual_check( d, greeting, question ) == "own_pack" );
        CHECK( npc_chat::actions::inspect( who, question ) == reply );
        CHECK( npc_chat::actions::factual_check( d, greeting, "Are you still holding the rock?" ) ==
               "own_pack" );
        CHECK( npc_chat::actions::factual_check( d, greeting, "Do you have a minute?" ).empty() );
        CHECK( npc_chat::actions::factual_check( d, greeting,
                "Do you have a story about a rock?" ).empty() );
        CHECK( npc_chat::actions::factual_check( d, greeting, "Can you see a rock?" ).empty() );
        CHECK( npc_chat::actions::factual_check( d, greeting, "Do you have a hammer?" ).empty() );
        d.by_radio = true;
        CHECK( npc_chat::actions::factual_check( d, greeting, question ).empty() );
        d.by_radio = false;
        const auto unclear = run( d, greeting, "own_pack", "What if I hid it in your bag?" );
        CHECK( unclear.message == "Which item do you mean?" );
        here.add_item_or_charges( tripoint_bub_ms( 61, 61, 0 ), item( itype_id( "hammer" ) ) );
        here.build_map_cache( 0 );
        const auto nearby = npc_chat::actions::inspect( who, "Can you see a hammer lying around?" );
        REQUIRE( nearby );
        CHECK( nearby->find( "hammer" ) != std::string::npos );
        CHECK( npc_chat::actions::factual_check( d, greeting,
                "Can you see a hammer lying around here? Don't get it." ) == "nearby" );
        CHECK( npc_chat::actions::factual_check( d, greeting,
                "Can you see why my dad carried a hammer?" ).empty() );
        CHECK_FALSE( npc_chat::actions::inspect( who, "Go get that rock." ) );
        CHECK( who.amount_of( itype_id( "rock" ) ) == count );
        CHECK( who.pos_abs() == location );
        CHECK( who.get_moves() == moves );
        CHECK_FALSE( who.fetching_item );
        CHECK_FALSE( who.activity );
    }
}
