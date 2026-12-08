#include <sstream>

#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "json.h"
#include "json_loader.h"
#include "radio_floor.h"
#include "radio_memory.h"
#include "rng.h"

TEST_CASE( "the shared radio floor rerolls silently and waits for the player", "[radio_floor]" )
{
    radio_dialogue::floor_cursor floor;
    CHECK_FALSE( floor.visit( false ) );
    CHECK( floor.visit( true ) == 1 );
    CHECK( floor.visit( true ) == 2 );
    CHECK( floor.lap_ended( 2 ) );
    CHECK_FALSE( floor.holds() );
    floor.restart_lap();
    CHECK( floor.visit( true ) == 0 );
    CHECK( floor.holds() );
    CHECK_FALSE( floor.visit( true ) );
    floor.release();
    CHECK_FALSE( floor.visit( false ) );
    CHECK_FALSE( floor.visit( false ) );
    CHECK( floor.lap_ended( 2 ) );
    floor.restart_lap();
    CHECK_FALSE( floor.visit( false ) );
    CHECK_FALSE( floor.visit( false ) );
    CHECK_FALSE( floor.visit( false ) );
    CHECK( floor.lap_ended( 2 ) );
    floor.restart_lap();
    CHECK( floor.visit( true ) == 0 );
}

TEST_CASE( "observing shared radio slots preserves floor decisions and random state",
           "[radio_floor]" )
{
    const auto original_engine = rng_get_engine();
    on_out_of_scope restore( [&]() {
        rng_get_engine() = original_engine;
    } );
    radio_dialogue::floor_cursor ordinary;
    radio_dialogue::floor_cursor observed;
    auto ordinary_engine = original_engine;
    auto observed_engine = original_engine;
    constexpr std::size_t contact_count = 2;
    for( std::size_t lap = 0; lap < 12; ++lap ) {
        for( std::size_t slot = 0; slot <= contact_count; ++slot ) {
            rng_get_engine() = ordinary_engine;
            const auto expected = ordinary.visit( one_in( 2 ) );
            ordinary_engine = rng_get_engine();
            rng_get_engine() = observed_engine;
            CHECK( observed.next_slot() == slot );
            const auto actual = observed.visit( one_in( 2 ) );
            observed_engine = rng_get_engine();
            CHECK( actual == expected );
            CHECK( observed.holds() == ordinary.holds() );
            CHECK( observed_engine == ordinary_engine );
            if( ordinary.holds() ) {
                CHECK( observed.next_slot() == 1 );
                ordinary.release();
                observed.release();
            }
        }
        REQUIRE( ordinary.lap_ended( contact_count ) );
        REQUIRE( observed.lap_ended( contact_count ) );
        ordinary.restart_lap();
        observed.restart_lap();
    }
}

TEST_CASE( "shared radio memory persists the audible speaker, recipient and names", "[radio_floor]" )
{
    const auto snapshot = []() {
        std::ostringstream stream;
        JsonOut json( stream );
        radio_memory::serialize( json );
        return stream.str();
    };
    const auto original = snapshot();
    on_out_of_scope restore( [&]() {
        radio_memory::clear();
        radio_memory::deserialize( json_loader::from_string( original ) );
    } );
    const std::string first = "shared-radio:first";
    const std::string second = "shared-radio:second";
    radio_memory::append_heard( first, { first, {}, "Finch", {} }, "I'm Finch. Who's listening?", 10 );
    radio_memory::append_heard( second, { first, {}, "Finch", {} }, "I'm Finch. Who's listening?", 10 );
    radio_memory::append_heard( first, { second, first, "Robin", "Finch" }, "Finch, this is Robin.", 10 );
    radio_memory::append_heard( second, { second, first, "Robin", "Finch" }, "Finch, this is Robin.", 10 );

    const auto saved = snapshot();
    radio_memory::clear();
    radio_memory::deserialize( json_loader::from_string( saved ) );
    const auto heard = radio_memory::prepare( second );
    REQUIRE( heard.recent.size() == 2 );
    CHECK_FALSE( heard.recent.front().from_player );
    CHECK_FALSE( heard.recent.back().from_player );
    CHECK( heard.recent.back().air.speaker == second );
    CHECK( heard.recent.back().air.addressee == first );
    CHECK( radio_memory::heard_line( heard.recent.back() ) == "Robin to Finch: Finch, this is Robin." );
    CHECK( radio_memory::known_name( second, first ) == "Finch" );
    CHECK( radio_memory::known_name( first, second ) == "Robin" );
    CHECK( radio_memory::known_name( "shared-radio:absent", first ).empty() );
}
