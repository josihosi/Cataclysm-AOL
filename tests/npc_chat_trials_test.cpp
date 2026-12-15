#include <algorithm>
#include <string>
#include <vector>

#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "character_id.h"
#include "coordinates.h"
#include "dialogue.h"
#include "game.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "memory_fast.h"
#include "mission.h"
#include "npc.h"
#include "npc_chat.h"
#include "npc_chat_trials.h"
#include "npc_opinion.h"
#include "overmapbuffer.h"
#include "player_helpers.h"
#include "radio_memory.h"
#include "talker.h"
#include "type_id.h"

namespace
{
namespace trials = npc_chat_trials;

// Exercise actual topic generation on a generated, present survivor. Template
// talkers and characters outside the conversation intentionally stay native.
npc &social_survivor()
{
    clear_avatar();
    clear_map();
    avatar &u = get_avatar();
    map &here = get_map();
    u.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    const auto actor = make_shared_fast<npc>();
    actor->randomize();
    actor->spawn_at_precise( here.get_abs( tripoint_bub_ms( 61, 60, 0 ) ) );
    overmap_buffer.insert_npc( actor );
    g->load_npcs();
    npc &who = *actor;
    clear_character( who, true );
    who.setpos( here, tripoint_bub_ms( 61, 60, 0 ), false );
    who.set_fac( faction_id( "no_faction" ) );
    who.chatbin.first_topic = "TALK_STRANGER_NEUTRAL";
    who.set_attitude( NPCATT_NULL );
    who.op_of_u = npc_opinion();
    who.personality.aggression = 0;
    who.personality.bravery = 0;
    set_time_to_day();
    here.build_map_cache( 0 );
    REQUIRE( who.is_active() );
    REQUIRE( npc_chat::random_actor( who ) );
    REQUIRE( u.sees( here, who.pos_bub() ) );
    return who;
}
} // namespace

TEST_CASE( "recruitment proposals preserve native arguments and never roll on preview",
           "[npc_chat_trials]" )
{
    npc &who = social_survivor();
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    const talk_topic topic( "TALK_SUGGEST_FOLLOW" );
    d.add_topic( topic );
    d.gen_responses( topic );
    REQUIRE_FALSE( d.responses.empty() );
    const std::string first_id = d.responses.front().semantic_stable_id;
    const auto allowed = trials::options( d, topic );
    REQUIRE( allowed.size() == 4 );
    for( const std::string key : { "protect", "need", "friend", "pressure" } ) {
        CAPTURE( key );
        const auto row = std::find_if( d.responses.begin(), d.responses.end(), [&]( const talk_response & r ) {
            return r.speech_action == key;
        } );
        REQUIRE( row != d.responses.end() );
        for( int modifier = -8; modifier <= 8; ++modifier ) {
            const std::string suffix = "recruit|" + key + "|" + ( modifier >= 0 ? "+" : "" ) +
                                       std::to_string( modifier );
            const auto proposed = trials::preview( d, topic, allowed, suffix );
            REQUIRE( proposed );
            talk_trial native = row->trial;
            native.difficulty += modifier;
            CHECK( proposed->chance == native.calc_chance( d ) );
            CHECK( proposed->modifier == modifier );
            CHECK( proposed->trial == native.name() );
            if( key == "pressure" && modifier == 0 ) {
                CHECK( proposed->label == "Pressure them to join you" );
                CHECK( proposed->dangerous );
            }
            CHECK_FALSE( proposed->consumed );
        }
    }
    for( const std::string invalid : { "-0", "0", "8", "+9", "-9", "+09", "4.0", "+1e0", "+1 ",
                                       "+4|react", "+8|", "+", "", "++1" } ) {
        CAPTURE( invalid );
        CHECK_FALSE( trials::preview( d, topic, allowed, "recruit|protect|" + invalid ) );
    }
    CHECK_FALSE( trials::preview( d, topic, allowed, "recruit|unknown|+8" ) );
    CHECK_FALSE( trials::preview( d, topic, allowed, "tense|reassure" ) );
    CHECK( d.responses.front().semantic_stable_id == first_id );
    CHECK_FALSE( who.has_effect( efftype_id( "asked_to_follow" ) ) );
    CHECK_FALSE( who.is_player_ally() );
}

TEST_CASE( "recruitment confirmation revalidates the speaker and spends one native attempt",
           "[npc_chat_trials]" )
{
    npc &who = social_survivor();
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    const talk_topic topic( "TALK_SUGGEST_FOLLOW" );
    d.add_topic( topic );
    const efftype_id denied( "asked_to_follow" );
    const std::string offer = "recruit|protect|+4";

    SECTION( "refusal, cooldown and a copied confirmation" ) {
        who.op_of_u.trust = -70;
        const auto allowed = trials::options( d, topic );
        auto attempt = trials::preview( d, topic, allowed, offer );
        REQUIRE( attempt );
        REQUIRE( attempt->chance == 0 );
        auto copy = *attempt;
        const auto next = trials::commit( d, topic, *attempt );
        REQUIRE( next );
        CHECK( next->id == "TALK_DENY_FOLLOW" );
        CHECK( who.op_of_u.anger == 1 );
        CHECK( who.op_of_u.value == -1 );
        CHECK( who.get_effect_dur( denied ) == 6_hours );
        CHECK( trials::options( d, topic ).empty() );
        who.remove_effect( denied );
        CHECK_FALSE( trials::commit( d, topic, copy ) );
        CHECK_FALSE( trials::preview( d, topic, allowed, offer ) );
        CHECK( who.op_of_u.anger == 1 );
        CHECK_FALSE( who.has_effect( denied ) );
    }

    SECTION( "acceptance writes one memory and preserves the actual follow-up topic" ) {
        who.op_of_u.trust = 70;
        auto attempt = trials::preview( d, topic, trials::options( d, topic ), offer );
        REQUIRE( attempt );
        REQUIRE( attempt->chance == 100 );
        const auto next = trials::commit( d, topic, *attempt );
        REQUIRE( next );
        CHECK( next->id == "TALK_AGREE_FOLLOW" );
        CHECK( who.is_player_ally() );
        CHECK( who.op_of_u.trust == 71 );
        CHECK_FALSE( trials::commit( d, topic, *attempt ) );
        const auto recent = radio_memory::prepare( npc_chat::memory_key( who ) ).recent;
        CHECK( std::count_if( recent.begin(), recent.end(), []( const radio_memory::turn & event ) {
            return event.meeting_event && event.text == "Joined the player's group.";
        } ) == 1 );
        g->remove_npc_follower( who.getID() );
    }

    SECTION( "changed invitation or odds invalidates the displayed proposal" ) {
        const auto allowed = trials::options( d, topic );
        auto attempt = trials::preview( d, topic, allowed, offer );
        REQUIRE( attempt );
        who.op_of_u.trust = attempt->chance == 100 ? -70 : 70;
        CHECK_FALSE( trials::commit( d, topic, *attempt ) );
        CHECK_FALSE( who.has_effect( denied ) );
        auto other = trials::preview( d, topic, trials::options( d, topic ), offer );
        REQUIRE( other );
        who.add_effect( efftype_id( "infection" ), 1_hours );
        CHECK( trials::options( d, topic ).empty() );
        CHECK_FALSE( trials::commit( d, topic, *other ) );
        CHECK_FALSE( who.is_player_ally() );
    }

    SECTION( "conversation identity, assignment and channel matter" ) {
        const auto allowed = trials::options( d, topic );
        dialogue different( get_talker_for( get_avatar() ), get_talker_for( who ) );
        different.add_topic( topic );
        CHECK_FALSE( trials::preview( different, topic, allowed, offer ) );
        d.by_radio = true;
        CHECK( trials::options( d, topic ).empty() );
        d.by_radio = false;
        who.assigned_camp = who.pos_abs_omt();
        CHECK( trials::options( d, topic ).empty() );
        who.assigned_camp.reset();
        who.idz = npc_template_id( "test_talker" );
        CHECK( trials::options( d, topic ).empty() );
    }
}

TEST_CASE( "tense proposals bind the native social trials and exclude physical responses",
           "[npc_chat_trials]" )
{
    npc &who = social_survivor();
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    for( const std::string id : { "TALK_STRANGER_SCARED", "TALK_STRANGER_WARY",
                                   "TALK_STRANGER_AGGRESSIVE", "TALK_MUG" } ) {
        CAPTURE( id );
        const bool demanded = id == "TALK_STRANGER_AGGRESSIVE" || id == "TALK_MUG";
        const talk_topic topic( id );
        d.add_topic( topic );
        const auto allowed = trials::options( d, topic );
        REQUIRE( allowed.size() == ( demanded ? 2 : 1 ) );
        const auto proposal = trials::preview( d, topic, allowed, "tense|reassure" );
        REQUIRE( proposal );
        CHECK( proposal->dangerous );
        CHECK( proposal->modifier == 0 );
        CHECK( trials::preview( d, topic, allowed, "tense|refuse" ).has_value() == demanded );
        CHECK_FALSE( trials::preview( d, topic, allowed, "tense|reassure|+8" ) );
        CHECK_FALSE( trials::preview( d, topic, allowed, "tense|surrender" ) );
        CHECK_FALSE( trials::preview( d, topic, allowed, "tense|drop" ) );
        CHECK_FALSE( trials::preview( d, topic, allowed, "recruit|friend|+2" ) );
    }
    CHECK( who.op_of_u.trust == 0 );
    const talk_topic topic( "TALK_MUG" );
    who.op_of_u.trust = 70;
    auto trial = trials::preview( d, topic, trials::options( d, topic ), "tense|reassure" );
    REQUIRE( trial );
    REQUIRE( trial->chance == 100 );
    const auto next = trials::commit( d, topic, *trial );
    REQUIRE( next );
    CHECK( next->id == "TALK_STRANGER_WARY" );
    CHECK( who.op_of_u.trust == 71 );
    CHECK( who.op_of_u.fear == -1 );
}

TEST_CASE( "same progress words bind to a different authored response after mission failure",
           "[npc_chat_trials]" )
{
    npc &who = social_survivor();
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    mission *quest = mission::reserve_new( mission_type_id( "MISSION_GET_FLAG" ), who.getID() );
    REQUIRE( quest );
    who.add_new_mission( quest );
    REQUIRE( npc_chat::accept( d, quest->get_id() ) );
    who.chatbin.mission_selected = quest;
    const talk_topic topic( "TALK_MISSION_INQUIRE" );
    d.add_topic( topic );
    const auto allowed = trials::options( d, topic );
    auto honest = trials::preview( d, topic, allowed, "claim|progress" );
    REQUIRE( honest );
    CHECK( honest->trial.empty() );
    CHECK( honest->label == "Report that the job is unfinished" );
    CHECK_FALSE( trials::preview( d, topic, allowed, "claim|complete" ) );
    quest->fail();
    CHECK_FALSE( trials::commit( d, topic, *honest ) );
    who.op_of_u.trust = 70;
    const auto failed = trials::options( d, topic );
    CHECK( trials::instructions( allowed ) == trials::instructions( failed ) );
    auto bluff = trials::preview( d, topic, failed, "claim|progress" );
    REQUIRE( bluff );
    CHECK( bluff->key == "conceal_failure" );
    CHECK( bluff->label == "Conceal the failure" );
    CHECK( bluff->chance == 100 );
    CHECK_FALSE( bluff->trial.empty() );
    const auto next = trials::commit( d, topic, *bluff );
    REQUIRE( next );
    CHECK( next->id == "TALK_NONE" );
    CHECK( quest->has_failed() );
    CHECK_FALSE( quest->has_succeeded() );
    who.chatbin.mission_selected = nullptr;
    CHECK( trials::options( d, topic ).empty() );
}

TEST_CASE( "local trial aliases cannot be resubmitted in a different topic", "[npc_chat_trials]" )
{
    npc &who = social_survivor();
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    const talk_topic supplies( "TALK_SHARE_EQUIPMENT" );
    d.add_topic( supplies );
    const auto allowed = trials::options( d, supplies );
    const auto offer = std::find_if( allowed.begin(), allowed.end(), []( const auto & entry ) {
        return entry.key == "equipment_return";
    } );
    REQUIRE( offer != allowed.end() );
    auto trial = trials::preview( d, supplies, allowed, offer->suffix );
    REQUIRE( trial );
    talk_trial lie;
    lie.type = TALK_TRIAL_LIE;
    CHECK( trial->trial == lie.name() );
    CHECK( trial->label == "Promise to return the equipment" );
    CHECK_FALSE( trials::preview( d, supplies, allowed, offer->suffix + "|+4" ) );
    const talk_topic lesson( "TALK_TRAIN_PERSUADE" );
    d.add_topic( lesson );
    CHECK_FALSE( trials::commit( d, supplies, *trial ) );
    CHECK_FALSE( trials::preview( d, lesson, allowed, "trial|A1" ) );
    who.op_of_u.trust = -70;
    auto appeal = trials::preview( d, lesson, trials::options( d, lesson ), "trial|A1" );
    REQUIRE( appeal );
    REQUIRE( appeal->chance == 0 );
    CHECK( appeal->label == "Ask a friend for a lesson" );
    const auto next = trials::commit( d, lesson, *appeal );
    REQUIRE( next );
    CHECK( next->id == "TALK_DENY_PERSONAL" );
    CHECK( who.has_effect( efftype_id( "asked_to_train" ) ) );
}

TEST_CASE( "indirect quotes and composite commands cannot spend an opinion beat",
           "[npc_chat_trials]" )
{
    npc &who = social_survivor();
    const std::string insult = "You are a liar.";
    for( const std::string invalid : { "\"You are a liar.\"", "'You are a liar.'", "You are a 'liar'.",
                                       "You are a liar?", "She said you are a liar.", "You are not a liar.",
                                       "You are a liar.\nYou are a liar.", "You are a liar.|trade",
                                       "“You are a liar.”", "You are a liar？" } ) {
        CAPTURE( invalid );
        const auto proposed = npc_chat::interpret( invalid, "What?|react|anger|" + invalid, {} );
        CHECK( npc_chat::react( who, invalid, proposed ).empty() );
        CHECK( npc_chat::react( who, invalid, { "", "", "anger", insult } ).empty() );
    }
    CHECK( npc_chat::react( who, insult, { "", "trade", "anger", insult } ).empty() );
    CHECK( npc_chat::interpret( insult, "What?|react|anger|" + insult + "|", {} ).reaction.empty() );
    CHECK( npc_chat::interpret( insult, "What?|react|anger|liar.", {} ).reaction.empty() );
    CHECK( who.op_of_u.anger == 0 );
    const auto direct = npc_chat::interpret( insult, "What?|react|anger|" + insult, {} );
    CHECK_FALSE( npc_chat::react( who, insult, direct ).empty() );
    CHECK( npc_chat::react( who, insult, direct ).empty() );
    CHECK( who.op_of_u.anger == 1 );
    CHECK( who.maybe_get_value( npc_chat::memory_key( who, true ) + ":reaction:insult" ) );
    CHECK_FALSE( who.maybe_get_value( npc_chat::memory_key( who, false ) + ":reaction:insult" ) );
    const std::string threat = "I'll rob you.";
    const auto danger = npc_chat::interpret( threat, "Easy.|react|fear|" + threat, {} );
    CHECK_FALSE( npc_chat::react( who, threat, danger ).empty() );
    CHECK( npc_chat::react( who, threat, danger ).empty() );
    CHECK( who.op_of_u.fear == 1 );
}

TEST_CASE( "the giver cannot read a hidden failure from quest context",
           "[npc_chat_trials]" )
{
    npc &who = social_survivor();
    dialogue d( get_talker_for( get_avatar() ), get_talker_for( who ) );
    mission *quest = mission::reserve_new( mission_type_id( "MISSION_GET_FLAG" ), who.getID() );
    REQUIRE( quest );
    who.add_new_mission( quest );
    REQUIRE( npc_chat::accept( d, quest->get_id() ) );
    who.chatbin.mission_selected = quest;
    const talk_topic inquiry( "TALK_MISSION_INQUIRE" );
    d.add_topic( inquiry );
    const std::string promise = "I promise to " + quest->get_type().tname();
    const auto offer = npc_chat::interpret( promise, "Really?|react|trust|" + promise, {} );
    const int trust = who.op_of_u.trust;
    CHECK( npc_chat::react( who, "\"" + promise + "\"", offer ).empty() );
    CHECK_FALSE( npc_chat::react( who, promise, offer ).empty() );
    CHECK( npc_chat::react( who, promise, offer ).empty() );
    CHECK( who.op_of_u.trust == trust + 1 );
    const auto actor_context = [&]( bool local ) {
        const auto prompt = npc_chat::prompt_for( who, inquiry, "How are things going?", {},
                            "A guarded survivor.", {}, "Not yet.", local, -1 );
        REQUIRE_FALSE( prompt.empty() );
        return prompt.front().second;
    };
    const auto prior_local = actor_context( true );
    const auto prior_hosted = actor_context( false );
    quest->fail();
    REQUIRE( quest->has_failed() );
    CHECK( actor_context( true ) == prior_local );
    CHECK( actor_context( false ) == prior_hosted );
    CHECK( prior_hosted.find( "accepted, still in progress" ) != std::string::npos );
    CHECK( prior_local.find( "No current job" ) == std::string::npos );
    CHECK( npc_chat::react( who, promise, offer ).empty() );
}
