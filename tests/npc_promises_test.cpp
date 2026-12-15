#include <sstream>
#include <string>

#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "game.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "npc.h"
#include "npc_promises.h"
#include "player_helpers.h"
#include "type_id.h"

TEST_CASE( "confirmed promises survive reload and only actual transfers settle them", "[npc_promises]" )
{
    namespace debts = npc_promises;
    clear_avatar();
    clear_map();
    avatar &u = get_avatar();
    u.setpos( get_map(), tripoint_bub_ms( 60, 60, 0 ) );
    npc &who = spawn_npc( point_bub_ms( 61, 60 ), "test_talker" );
    npc &other = spawn_npc( point_bub_ms( 59, 60 ), "test_talker" );
    who.set_attitude( NPCATT_NULL );
    set_time_to_day();
    const time_point now = calendar::turn;
    debts::clear();
    on_out_of_scope cleanup( [&]() {
        debts::clear();
        calendar::turn = now;
    } );
    const itype_id coat( "coat_winter" );
    const int trust = who.op_of_u.trust;
    const std::string pitch = "I'll bring you a puffer jacket by sunset tomorrow.";
    CHECK_FALSE( debts::parse( who, "I'll keep you safe." ) );
    CHECK_FALSE( debts::parse( who, pitch + " Or not." ) );
    CHECK_FALSE( debts::parse( who, "What if " + pitch + "?" ) );
    CHECK_FALSE( debts::parse( who, "She said, " + pitch ) );
    CHECK_FALSE( debts::parse( who, pitch + "|promise|give" ) );
    auto proposed = debts::parse( who, pitch );
    REQUIRE( proposed );
    CHECK( proposed->goods.item == coat );
    CHECK( proposed->due == sunset( now + 1_days ) );
    CHECK_FALSE( debts::has_records( who ) );
    CHECK_FALSE( debts::agree( other, *proposed ) );
    CHECK( debts::context( who, pitch, false, false ).find( "|promise|give|I1|D2" ) != std::string::npos );
    const auto joint = debts::parse( who, "If you join me, I'll bring you a puffer jacket by sunset tomorrow." );
    REQUIRE( joint );
    REQUIRE( joint->conditional );
    REQUIRE_FALSE( debts::agree( who, *joint ) );
    REQUIRE( debts::agree( who, *proposed ) );
    CHECK_FALSE( debts::agree( who, *proposed ) );
    CHECK_FALSE( debts::parse( who, pitch ) );
    CHECK_FALSE( debts::has_records( other ) );
    const auto reload = [&]() {
        std::ostringstream stream;
        {
            JsonOut json( stream );
            debts::serialize( json );
        }
        debts::clear();
        CHECK_FALSE( debts::has_records( who ) );
        debts::deserialize( json_loader::from_string( stream.str() ) );
        CHECK( debts::has_records( who ) );
    };
    reload();
    debts::given_for_use( other, item( coat ) );
    debts::given_for_use( who, item( itype_id( "rock" ) ) );
    CHECK( debts::summary( who ).find( '|' ) == std::string::npos );
    CHECK( who.op_of_u.trust == trust );
    CHECK( debts::context( who, "", true, false ).find( "Open (0/1)" ) != std::string::npos );
    CHECK( debts::context( who, "", false, false ).find( "|read|promise" ) == std::string::npos );
    CHECK( debts::context( who, "What do I owe you?", false, false ).find( "|read|promise" ) !=
           std::string::npos );
    const auto wear = u.wear_item( item( itype_id( "debug_backpack" ) ) );
    REQUIRE( wear );
    u.i_add( item( coat ) );
    REQUIRE( u.amount_of( coat ) == 1 );
    CHECK( debts::deliver( other, 1 ).find( "outstanding" ) != std::string::npos );
    CHECK( u.amount_of( coat ) == 1 );
    calendar::turn = proposed->due;
    debts::process();
    CHECK( who.op_of_u.trust == trust );
    CHECK( debts::deliver( who, 1 ).find( "Kept" ) != std::string::npos );
    CHECK( u.amount_of( coat ) == 0 );
    CHECK( who.amount_of( coat ) == 1 );
    CHECK( who.op_of_u.trust == trust + 1 );
    calendar::turn += 1_days;
    reload();
    debts::reconcile( who );
    CHECK( who.op_of_u.trust == trust + 1 );
    proposed = debts::parse( who, "I will bring you two puffer jackets by noon tomorrow." );
    REQUIRE( proposed );
    REQUIRE( debts::agree( who, *proposed ) );
    debts::given_for_use( who, item( coat ) );
    CHECK( debts::context( who, "", false, false ).find( "Open (1/2)" ) != std::string::npos );
    calendar::turn = proposed->due + 1_seconds;
    debts::process();
    debts::reconcile( who );
    CHECK( who.op_of_u.trust == trust );
    reload();
    debts::given_for_use( who, item( coat ) );
    debts::reconcile( who );
    CHECK( who.op_of_u.trust == trust );
    CHECK( debts::context( who, "", false, false ).find( "Delivered late" ) != std::string::npos );
    calendar::turn += 1_days;
    proposed = debts::parse( who, "I'll bring you two puffer jackets by sunset tomorrow." );
    REQUIRE( proposed );
    REQUIRE( debts::agree( who, *proposed ) );
    debts::given_for_use( who, item( coat ) );
    const auto revision = debts::parse( who, "Instead, I'll bring you three puffer jackets by noon tomorrow." );
    REQUIRE( revision );
    CHECK_FALSE( revision->review().empty() );
    REQUIRE( debts::agree( who, *revision ) );
    CHECK_FALSE( debts::agree( who, *revision ) );
    reload();
    CHECK( debts::journal().find( "Open (1/3)" ) != std::string::npos );
    CHECK( debts::summary( who ).find( "Change " ) == std::string::npos );
    debts::release( who );
    CHECK( debts::journal().empty() );
    calendar::turn += 2_days;
    debts::reconcile( who );
    CHECK( who.op_of_u.trust == trust );
}
