#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "avatar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "game.h"
#include "item.h"
#include "json.h"
#include "json_loader.h"
#include "mission.h"
#include "npc.h"
#include "player_helpers.h"
#include "radio_contacts.h"
#include "radio_meeting.h"
#include "radio_meeting_handoff.h"
#include "radio_memory.h"
#include "type_id.h"

TEST_CASE( "radio pemmican offers persist and deliver named alternatives by count",
           "[radio_meeting][pemmican]" )
{
    const itype_id regular( "pemmican" );
    const itype_id vegetarian( "pemmican_veggy" );
    const itype_id unrelated( "egg_chicken" );

    radio_contacts::checked_reply reply;
    reply.meeting_tile = get_avatar().pos_abs_omt().xy();
    reply.attempted_offer = true;
    reply.goods = ";4 pemmican";
    std::optional<radio_meeting::offer> pending;
    radio_meeting::update_offer( reply, pending );
    REQUIRE( pending );
    REQUIRE( pending->goods.size() == 1 );
    CHECK( pending->goods.front().amount == 4 );
    CHECK( pending->goods.front().food_kcal == 0 );
    const std::vector<itype_id> alternatives{ regular, vegetarian };
    CHECK( pending->goods.front().accepted_items == alternatives );
    CHECK( pending->describe_goods().find( "any mix" ) != std::string::npos );

    const auto retry = radio_meeting::parse_goods( ";4 pieces pemmican" );
    REQUIRE( retry );
    CHECK( retry->front().accepted_items == alternatives );
    CHECK_FALSE( radio_meeting::parse_goods( ";4 liters pemmican" ) );
    CHECK_FALSE( radio_meeting::parse_goods( ";0 pemmican" ) );
    const auto explicit_item = radio_meeting::parse_goods( ";1 pemmican (meat onyl)" );
    REQUIRE( explicit_item );
    REQUIRE( explicit_item->front().accepted_items.size() == 1 );
    CHECK( explicit_item->front().accepted_items.front() == itype_id( "pemmican_meat" ) );
    const auto eggs = radio_meeting::parse_goods( ";4 eggs" );
    REQUIRE( eggs );
    CHECK( eggs->front().food_kcal > 0 );

    std::ostringstream stream;
    JsonOut json( stream );
    pending->serialize( json );
    radio_meeting::offer loaded;
    loaded.deserialize( json_loader::from_string( stream.str() ).get_object() );
    REQUIRE( loaded.goods.size() == 1 );
    CHECK( loaded.goods.front().accepted_items == alternatives );

    avatar &player = get_avatar();
    clear_avatar();
    standard_npc art( "Art" );
    REQUIRE( player.wear_item( item( itype_id( "backpack" ) ), false ) );
    REQUIRE( art.wear_item( item( itype_id( "backpack" ) ), false ) );
    bool full = true;
    std::vector<int> expected{ 4 };
    SECTION( "a mix of both types completes the quest" ) {
        for( int i = 0; i < 2; ++i ) {
            player.i_add( item( regular ) );
            player.i_add( item( vegetarian ) );
        }
    }
    SECTION( "unrelated calories cannot cover a missing piece" ) {
        full = false;
        expected = { 3 };
        for( int i = 0; i < 3; ++i ) {
            player.i_add( item( regular ) );
        }
    }
    SECTION( "the specific line reserves its share before the flexible line" ) {
        const auto lines = radio_meeting::parse_goods( ";1 vegetarian pemmican" );
        REQUIRE( lines );
        loaded.goods.push_back( lines->front() );
        expected = { 4, 1 };
        for( int i = 0; i < 4; ++i ) {
            player.i_add( item( regular ) );
        }
        player.i_add( item( vegetarian ) );
    }
    player.i_add( item( unrelated ) );
    mission *quest = mission::reserve_new( mission_type_id( "MISSION_RADIO_MEETING" ), art.getID() );
    REQUIRE( quest );
    quest->set_radio_meeting( std::move( loaded ) );
    quest->assign( player );
    std::ostringstream active_quest;
    JsonOut quest_json( active_quest );
    quest->serialize( quest_json );
    std::ostringstream memory;
    JsonOut memory_json( memory );
    radio_memory::serialize( memory_json );
    on_out_of_scope cleanup( [&]() {
        player.reset_all_missions();
        quest->deserialize( json_loader::from_string( active_quest.str() ).get_object() );
        quest->remove_active_world_mission( *quest );
        radio_memory::clear();
        radio_memory::deserialize( json_loader::from_string( memory.str() ) );
        clear_avatar();
    } );

    const auto greeting = radio_meeting::greet_handoff( player, art );
    REQUIRE( greeting );
    CHECK( greeting->supplies == ( full ? radio_meeting::supplies_brought::all :
                                   radio_meeting::supplies_brought::some ) );
    CHECK_FALSE( radio_meeting::settle_handoff( player, art ).empty() );
    REQUIRE( quest->get_radio_meeting()->delivered );
    CHECK( *quest->get_radio_meeting()->delivered == expected );
    CHECK_FALSE( quest->in_progress() );
    CHECK( quest->has_failed() == !full );
    CHECK( player.amount_of( unrelated ) == 1 );
    CHECK( art.amount_of( regular ) + art.amount_of( vegetarian ) ==
           std::accumulate( expected.begin(), expected.end(), 0 ) );
    CHECK( radio_meeting::settle_handoff( player, art ).empty() );
}
