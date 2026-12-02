#include <sstream>

#include "achievement.h"
#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "effect.h"
#include "event.h"
#include "global_vars.h"
#include "item.h"
#include "json.h"
#include "json_loader.h"
#include "radio_storm.h"
#include "type_id.h"
#include "veh_type.h"

TEST_CASE( "portal storm radio follows the active moving storm", "[radio_storm]" )
{
    avatar listener;
    listener.normalize();
    auto &globals = get_globals().get_global_values();
    restore_on_out_of_scope restore_globals( globals );
    const tripoint_abs_omt here( 100, 100, 0 );
    listener.set_pos_abs_only( project_to<coords::ms>( here ) );
    const auto set_center = [&]( const point &offset ) {
        get_globals().set_global_value( "portal_storm_center", project_to<coords::ms>( here + offset ) );
    };
    set_center( point( 40, 40 ) );
    get_globals().set_global_value( "cause_early_portal_storm", 1 );
    get_globals().set_global_value( "cause_portal_storm", 0 );
    CHECK_FALSE( radio_storm::audible_signal( listener, here ) );
    get_globals().set_global_value( "cause_portal_storm", 1 );
    get_globals().set_global_value( "portal_storm_radio_start", 812391 );
    const auto signal = radio_storm::audible_signal( listener, here );
    REQUIRE( signal );
    CHECK( signal->channel >= 1 );
    CHECK( signal->channel <= 40 );
    set_center( point( 41, 40 ) );
    CHECK_FALSE( radio_storm::audible_signal( listener, here ) );
    set_center( point( 39, 39 ) );
    REQUIRE( radio_storm::audible_signal( listener, here ) );
    CHECK( radio_storm::audible_signal( listener, here )->channel == signal->channel );

    SECTION( "a worn working dimensional anchor blocks contact" ) {
        item anchor( itype_id( "dimensional_anchor_on" ) );
        REQUIRE( listener.worn.wear_item( listener, anchor, false, false ) );
        CHECK_FALSE( radio_storm::audible_signal( listener, here ) );
    }

    SECTION( "each deliberate send advances exactly one stage" ) {
        const auto transmit = [&]( std::size_t heard, const std::string &text ) {
            return radio_storm::transmit( listener, signal->channel, signal->instance, heard, text );
        };
        CHECK_FALSE( transmit( 0, " " ) );
        REQUIRE( transmit( 0, "Who are you?!" ) );
        CHECK_FALSE( transmit( 0, "duplicate" ) );
        CHECK_FALSE( radio_storm::resolve_ending( listener, signal->instance ) );
        const auto answer = transmit( 1, "What did you say?" );
        REQUIRE( answer );
        CHECK( radio_storm::reply_at( *answer, 0 ) == std::vector<std::string>{ "I remember saying that." } );
        REQUIRE( radio_storm::reply_at( *answer, 1 ).size() == 2 );
        CHECK( radio_storm::reply_at( *answer, 1 ).front() == "Who are you?!" );
        CHECK_FALSE( radio_storm::warning( 2 ).empty() );
        const auto resumed = radio_storm::resume( listener, signal->channel );
        REQUIRE( resumed );
        CHECK( resumed->transmissions == answer->transmissions );
        CHECK( resumed->sequence == answer->sequence );
        std::ostringstream saved;
        JsonOut json( saved );
        listener.serialize( json );
        avatar reloaded;
        reloaded.deserialize( json_loader::from_string( saved.str() ).get_object() );
        const auto restored = radio_storm::resume( reloaded, signal->channel );
        REQUIRE( restored );
        CHECK( restored->transmissions == resumed->transmissions );
        CHECK( restored->sequence == resumed->sequence );
        REQUIRE( transmit( 2, "Hello?" ) );
        CHECK_FALSE( radio_storm::warning( 3 ).empty() );
        CHECK( radio_storm::warning( 2 ) != radio_storm::warning( 3 ) );

        SECTION( "breaking contact prevents a stale final send" ) {
            radio_storm::break_contact( listener, signal->instance );
            CHECK_FALSE( transmit( 3, "Are you there?" ) );
            CHECK_FALSE( radio_storm::resume( listener, signal->channel ) );
        }
        SECTION( "the storm ending prevents a stale final send" ) {
            get_globals().set_global_value( "cause_portal_storm", 0 );
            CHECK_FALSE( transmit( 3, "Are you there?" ) );
            CHECK_FALSE( radio_storm::resume( listener, signal->channel ) );
        }
        SECTION( "the fourth answer hands off to the native ending once" ) {
            achievements_tracker &achievements = get_achievements();
            std::ostringstream saved_achievements;
            JsonOut achievement_json( saved_achievements );
            achievements.serialize( achievement_json );
            on_out_of_scope restore_achievements( [&]() {
                achievements.clear();
                achievements.deserialize( json_loader::from_string( saved_achievements.str() ).get_object() );
            } );
            achievements.clear();
            achievements.notify( cata::event::make<event_type::game_start>( "radio test" ) );
            const auto final = transmit( 3, "Are you there?" );
            REQUIRE( final );
            CHECK_FALSE( radio_storm::reply_at( *final, 3 ).front().empty() );
            CHECK_FALSE( transmit( 3, "duplicate" ) );
            CHECK_FALSE( listener.is_dead_state() );
            CHECK( radio_storm::resolve_ending( listener, signal->instance ) );
            CHECK( listener.is_dead_state() );
            CHECK( listener.has_effect( efftype_id( "a_winner_is_u" ) ) );
            CHECK( achievements.is_completed( achievement_id( "escaped_the_cataclysm" ) ) ==
                   achievement_completion::completed );
            CHECK_FALSE( radio_storm::resolve_ending( listener, signal->instance ) );
        }
    }
}

TEST_CASE( "all three storm radio sequences resolve authored dialogue", "[radio_storm]" )
{
    const int sequence = GENERATE( 0, 1, 2 );
    const radio_storm::exchange exchange{ 1, sequence, { "Original?", "Second", "Third", "Fourth" } };
    const auto second = radio_storm::reply_at( exchange, 1 );
    REQUIRE( second.size() == 2 );
    CHECK( second.front() == "Original?" );
    CHECK_FALSE( second.back().empty() );
    REQUIRE( radio_storm::reply_at( exchange, 2 ).size() == 1 );
    CHECK_FALSE( radio_storm::reply_at( exchange, 2 ).front().empty() );
    REQUIRE( radio_storm::reply_at( exchange, 3 ).size() == 1 );
    CHECK_FALSE( radio_storm::reply_at( exchange, 3 ).front().empty() );
}

TEST_CASE( "the mounted radio is a distinct installable transceiver", "[radio_storm]" )
{
    const vpart_id transceiver( "voice_transceiver" );
    REQUIRE( transceiver.is_valid() );
    CHECK( transceiver->base_item == itype_id( "two_way_radio" ) );
    CHECK( transceiver->has_flag( "VOICE_TRANSCEIVER" ) );
    CHECK_FALSE( vpart_id( "stereo" )->has_flag( "VOICE_TRANSCEIVER" ) );
}
