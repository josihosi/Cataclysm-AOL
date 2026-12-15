#include <sstream>

#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "json.h"
#include "json_loader.h"
#include "llm_intent.h"
#include "npc.h"
#include "radio_contacts.h"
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

TEST_CASE( "one named ally remains addressed and ambiguous short names stay ambiguous",
           "[radio_floor][speech_memory]" )
{
    npc mara;
    npc other;
    mara.name = "Mara Wells";
    other.name = "Mara West";
    const auto one = llm_intent::addressed_candidates( { &mara }, "Mara, wait here." );
    REQUIRE( one.size() == 1 );
    CHECK( one.front() == &mara );
    CHECK( llm_intent::addressed_candidates( { &mara }, "Marathon" ).empty() );
    CHECK( llm_intent::addressed_candidates( { &mara, &other }, "Mara, wait." ).size() == 2 );
    const auto specific = llm_intent::addressed_candidates( { &mara, &other }, "mara west: wait." );
    REQUIRE( specific.size() == 1 );
    CHECK( specific.front() == &other );
    CHECK( llm_intent::addressed_candidates( { &mara }, "Everyone, wait." ).empty() );
}

TEST_CASE( "remember only witnessed lines and link a recognized traveler without exposing private text",
           "[radio_floor][speech_memory]" )
{
    using radio_memory::audience;
    const auto snapshot = []() {
        std::ostringstream stream;
        JsonOut json( stream );
        radio_memory::serialize( json );
        return stream.str();
    };
    const std::string original = snapshot();
    on_out_of_scope restore( [&]() {
        radio_memory::deserialize( json_loader::from_string( original ) );
    } );
    radio_memory::clear();
    const character_id player( 9401 );
    const character_id mara( 9402 );
    const character_id bystander( 9403 );
    const radio_contacts::human_contact voice{ radio_contacts::human_role::traveler, mara, {} };
    const std::string local = radio_memory::personal_key( player, mara, true );
    const std::string hosted = radio_memory::personal_key( player, mara, false );
    const std::string local_air = radio_memory::key_for( voice, player );
    const std::string hosted_air = radio_memory::key_for( voice, player, false );
    REQUIRE( local != hosted );
    REQUIRE( local_air != hosted_air );
    radio_memory::append( radio_memory::two_way_key( player, mara, true ), true, "check-in marker" );
    CHECK( radio_memory::recall( player, mara, true, audience::face_to_face ).find( "check-in marker" ) !=
           std::string::npos );
    CHECK( radio_memory::recall( player, mara, true, audience::nearby ).empty() );
    radio_memory::append( local, true, "not for transmission" );
    radio_memory::append_heard( local_air, { local_air, "player", "Finch", {} },
                                "private frequency marker", 3 );
    radio_memory::append( hosted_air, true, "public frequency marker" );
    const auto first = radio_memory::publication();
    const auto second = radio_memory::publication();
    const radio_memory::air_identity reply{ "9402", "player", "Mara", {} };
    radio_memory::witness( local, first, { "player", "9402", "Player", "Mara" }, "quiet question" );
    radio_memory::witness( local, second, reply, "heard answer" );
    const auto witness = radio_memory::personal_key( player, bystander, true );
    radio_memory::witness( witness, second, reply, "heard answer" );
    radio_memory::witness( witness, second, reply, "duplicate" );
    const auto before = radio_memory::recall( player, mara, true, audience::face_to_face );
    CHECK( before.find( "private frequency marker" ) == std::string::npos );
    CHECK( before.find( "quiet question" ) != std::string::npos );
    CHECK( radio_memory::recall( player, mara, false, audience::face_to_face ).empty() );
    CHECK( radio_memory::recall( player, mara, true, audience::scanner ).empty() );
    radio_memory::identify_traveler( player, mara );
    radio_memory::append_meeting_event( hosted, "Confirmed transfer." );
    const std::string saved = snapshot();
    const auto revision = radio_memory::revision();
    radio_memory::deserialize( json_loader::from_string( saved ) );
    CHECK( radio_memory::revision() != revision );
    CHECK( radio_memory::publication() > second );
    const auto heard = radio_memory::recall( player, bystander, true, audience::nearby );
    CHECK( heard.find( "heard answer" ) != std::string::npos );
    CHECK( heard.find( "quiet question" ) == std::string::npos );
    CHECK( heard.find( "duplicate" ) == std::string::npos );
    CHECK( heard.find( "frequency marker" ) == std::string::npos );
    const auto ambient = radio_memory::recall( player, mara, true, audience::nearby );
    CHECK( ambient.find( "frequency marker" ) == std::string::npos );
    CHECK( ambient.find( "check-in marker" ) == std::string::npos );
    CHECK( ambient.find( "heard answer" ) != std::string::npos );
    CHECK( radio_memory::recall( player, mara, true, audience::face_to_face ).find( "private frequency marker" ) !=
           std::string::npos );
    CHECK( radio_memory::recall( player, mara, true, audience::scanner ).find( "not for transmission" ) ==
           std::string::npos );
    CHECK( radio_memory::recall( player, mara, false, audience::scanner ).find( "Confirmed transfer." ) !=
           std::string::npos );
    CHECK( radio_memory::recall( character_id( 9500 ), mara, true, audience::face_to_face ).empty() );
    const auto safe = radio_memory::recall( player, mara, false, audience::face_to_face );
    CHECK( safe.find( "check-in marker" ) == std::string::npos );
    CHECK( safe.find( "public frequency marker" ) != std::string::npos );
    CHECK( safe.find( "private frequency marker" ) == std::string::npos );
    CHECK( safe.find( "quiet question" ) == std::string::npos );
    CHECK( radio_memory::known_name( hosted_air, local_air ).empty() );
    auto history = radio_memory::prepare( local_air );
    REQUIRE( history.recent.size() == 1 );
    CHECK( history.recent.front().frequency == 3 );
}
