#include <algorithm>
#include <string>
#include <vector>

#include "activity_item_handling.h"
#include "avatar.h"
#include "basecamp.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "dialogue.h"
#include "faction.h"
#include "game.h"
#include "item.h"
#include "map.h"
#include "map_helpers.h"
#include "math_parser_diag_value.h"
#include "npc.h"
#include "npc_chat.h"
#include "npc_chat_actions.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "player_helpers.h"
#include "recipe.h"
#include "string_formatter.h"
#include "talker.h"
#include "type_id.h"

TEST_CASE( "personal_action_names_are_scoped_to_their_tool", "[npc_chat][npc_chat_actions][nogame]" )
{
    using npc_chat::actions::resolve;
    CHECK( resolve( "open", "give_use" ) == "give_use" );
    CHECK( resolve( "open", "hold" ) == "hold" );
    CHECK( resolve( "open", "care" ) == "care" );
    CHECK( resolve( "order", "sort" ) == "sort" );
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
    who.set_fac( faction_id( "your_followers" ) );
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
        d.by_radio = true;
        CHECK( available( d, greeting ).empty() );
        CHECK_FALSE( run( d, greeting, "sort" ).next );
        CHECK_FALSE( who.activity );
        d.by_radio = false;
        who.idz = npc_template_id( "test_talker" );
        CHECK( available( d, greeting ).empty() );
        CHECK_FALSE( run( d, greeting, "sort" ).next );
        CHECK_FALSE( who.activity );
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
        CHECK_FALSE( run( d, greeting, "mop" ).next );
        CHECK( who.activity.id() == activity_id( "ACT_MOVE_LOOT" ) );
        CHECK( who.job.get_priority_of_job( activity_id( "ACT_MOVE_LOOT" ) ) == original_job );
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

    SECTION( "a camp request is read and reviewed only within the assigned camp" ) {
        const tripoint_abs_omt origin( 1709, 1709, 0 );
        overmap_buffer.ter_set( origin, oter_id( "field" ) );
        here.add_camp( origin, "faction_camp", false );
        const auto site = overmap_buffer.find_camp( origin.xy() );
        REQUIRE( site.has_value() );
        REQUIRE( *site );
        on_out_of_scope cleanup( [&]() {
            who.assigned_camp.reset();
            overmap_buffer.remove_camp( origin.xy() );
        } );
        basecamp &camp = **site;
        camp.set_owner( faction_id( "your_followers" ) );
        who.assigned_camp = origin;
        who.set_attitude( NPCATT_NULL );
        who.set_mission( NPC_MISSION_CAMP_RESIDENT );
        const talk_topic resident( "TALK_FRIEND_CAMP_RESIDENT" );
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
        CHECK( camp.get_camp_requests().empty() );
        const int id = camp.queue_crafting_request( recipe_id( "bandages" ).obj(), 2, who,
                       order, "bandages", who.getID() );
        const std::string question = string_format( "How's order %d coming along?", id );
        const std::string retry = string_format( "Retry %d", id );
        CHECK( has( available( d, resident, question ), "camp_status" ) );
        CHECK_FALSE( has( available( d, resident, question ), "camp_review" ) );
        CHECK_FALSE( has( available( d, resident, retry + " and 23" ), "camp_review" ) );
        const auto report = run( d, resident, "camp_status", question, decline );
        CHECK( report.message.find( "bandages" ) != std::string::npos );
        REQUIRE( has( available( d, resident, retry ), "camp_review" ) );
        run( d, resident, "camp_review", retry, decline );
        CHECK( reviews == 2 );
        REQUIRE( camp.get_camp_requests().size() == 1 );
        CHECK( camp.get_camp_requests().front().status == "awaiting_approval" );
        run( d, resident, "camp_review", retry, [&]( const std::string & ) {
            ++reviews;
            who.set_attitude( NPCATT_FOLLOW );
            return true;
        } );
        CHECK( reviews == 3 );
        CHECK_FALSE( npc_chat::actions::camp_status( who, question ) );
        CHECK( camp.get_camp_requests().front().status == "awaiting_approval" );
        who.set_attitude( NPCATT_NULL );
        run( d, resident, "camp_review", retry, [&]( const std::string & ) {
            ++reviews;
            return true;
        } );
        CHECK( reviews == 4 );
        REQUIRE( camp.get_camp_requests().size() == 1 );
        CHECK( camp.get_camp_requests().front().status == "blocked" );
        const auto place_order = [&]( const std::string &text ) {
            ++reviews;
            CHECK( text.find( "bandages" ) != std::string::npos );
            return true;
        };
        const auto placed = run( d, resident, "camp_craft", order, place_order );
        CHECK( reviews == 5 );
        CAPTURE( placed.message );
        REQUIRE( camp.get_camp_requests().size() == 2 );
        const auto &last = camp.get_camp_requests().back();
        CHECK( last.source_utterance == order );
        CHECK( last.heard_by_npc_id == who.getID() );
        CHECK( last.requested_count == 2 );
        CHECK( last.status == "blocked" );
        CHECK( last.request_id != id );
        CHECK( placed.message.find( "bandages" ) != std::string::npos );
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

    SECTION( "item questions only read and never pick a recipient or movement target" ) {
        who.i_add( item( itype_id( "rock" ) ) );
        const auto count = who.amount_of( itype_id( "rock" ) );
        REQUIRE( count > 0 );
        const auto location = who.pos_abs();
        const int moves = who.get_moves();
        const auto reply = npc_chat::actions::inspect( who, "Do you have a rock?" );
        REQUIRE( reply );
        CHECK_FALSE( reply->empty() );
        CHECK_FALSE( npc_chat::actions::inspect( who, "Go get that rock." ) );
        CHECK( who.amount_of( itype_id( "rock" ) ) == count );
        CHECK( who.pos_abs() == location );
        CHECK( who.get_moves() == moves );
        CHECK_FALSE( who.fetching_item );
        CHECK_FALSE( who.activity );
    }
}
