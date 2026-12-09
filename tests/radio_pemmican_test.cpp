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
#include "pocket_type.h"
#include "player_helpers.h"
#include "radio_contacts.h"
#include "radio_meeting.h"
#include "radio_meeting_handoff.h"
#include "radio_memory.h"
#include "type_id.h"

TEST_CASE( "radio agreements convert food to calories without changing water or item demands",
           "[radio_meeting][pemmican]" )
{
    const itype_id regular( "pemmican" );
    const itype_id vegetarian( "pemmican_veggy" );
    const itype_id meat( "pemmican_meat" );
    const itype_id lentils( "lentils_cooked" );
    const itype_id water( "water_clean" );
    const itype_id bandages( "bandages" );

    const auto request = radio_meeting::parse_goods( ";4 pemmican" );
    const auto retry = radio_meeting::parse_goods( ";4 pieces pemmican" );
    REQUIRE( request );
    REQUIRE( retry );
    const int kcal = request->front().food_kcal;
    CHECK( kcal == 1760 );
    CHECK( retry->front().food_kcal == kcal );
    CHECK( request->front().accepted_items.empty() );
    CHECK_FALSE( radio_meeting::parse_goods( ";4 liters pemmican" ) );
    CHECK_FALSE( radio_meeting::parse_goods( ";0 pemmican" ) );
    CHECK_FALSE( radio_meeting::parse_goods( ";4000000 pemmican;4000000 pemmican" ) );

    const auto meat_request = radio_meeting::parse_goods( ";1 pemmican (meat onyl)" );
    REQUIRE( meat_request );
    CHECK( meat_request->front().food_kcal == 400 );
    CHECK( meat_request->front().accepted_items.empty() );
    const auto pooled = radio_meeting::parse_goods( ";4 pemmican;250 ml water;1 meat-only pemmican;2 bandages" );
    REQUIRE( pooled );
    REQUIRE( pooled->size() == 3 );
    CHECK( ( *pooled )[0].food_kcal == kcal + 400 );
    CHECK( ( *pooled )[1].water_ml == 250 );
    CHECK( ( *pooled )[1].food_kcal == 0 );
    CHECK( ( *pooled )[2].item == bandages );
    CHECK( ( *pooled )[2].amount == 2 );
    CHECK( ( *pooled )[2].food_kcal == 0 );

    radio_contacts::checked_reply reply;
    reply.meeting_tile = get_avatar().pos_abs_omt().xy();
    reply.attempted_offer = true;
    reply.goods = ";4 pemmican;250 ml water";
    std::optional<radio_meeting::offer> pending;
    standard_npc art( "Art" );
    art.spawn_at_precise( get_avatar().pos_abs() );
    const radio_contacts::human_contact contact{ radio_contacts::human_role::traveler, art.getID(), {} };
    std::size_t refusals = 0;
    radio_meeting::update_offer( reply, pending, art, contact, refusals );
    REQUIRE( pending );
    REQUIRE( pending->goods.size() == 2 );
    CHECK( pending->describe_goods().find( "1760 kcal" ) != std::string::npos );
    CHECK( pending->describe_goods().find( "250 mL of drinking water" ) != std::string::npos );

    std::ostringstream stream;
    JsonOut json( stream );
    pending->serialize( json );
    radio_meeting::offer loaded;
    loaded.deserialize( json_loader::from_string( stream.str() ).get_object() );
    REQUIRE( loaded.goods.size() == 2 );
    CHECK( loaded.goods[0].food_kcal == kcal );
    CHECK( loaded.goods[1].water_ml == 250 );

    avatar &player = get_avatar();
    clear_avatar();
    REQUIRE( player.wear_item( item( itype_id( "backpack" ) ), false ) );
    REQUIRE( art.wear_item( item( itype_id( "backpack" ) ), false ) );
    bool bring_water = true;
    bool use_lentils = true;
    bool bring_food = true;
    SECTION( "cooked lentils and water complete the offer" ) {
    }
    SECTION( "extra food cannot substitute for water" ) {
        bring_water = false;
    }
    SECTION( "water cannot substitute for food" ) {
        bring_food = false;
    }
    SECTION( "all edible pemmican types count by their own calories" ) {
        use_lentils = false;
    }
    if( bring_food && use_lentils ) {
        for( int i = 0; i < 9; ++i ) {
            player.i_add( item( lentils ) );
        }
    } else if( bring_food ) {
        player.i_add( item( regular ) );
        player.i_add( item( vegetarian ) );
        for( int i = 0; i < 3; ++i ) {
            player.i_add( item( meat ) );
        }
    }
    if( bring_water ) {
        item bottle( itype_id( "bottle_plastic" ) );
        REQUIRE( bottle.put_in( item( water ), pocket_type::CONTAINER ).success() );
        player.i_add( std::move( bottle ) );
    }
    const bool full = bring_food && bring_water;
    const std::vector<int> expected{ bring_food ? kcal : 0, bring_water ? 250 : 0 };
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
    CHECK( art.amount_of( lentils ) == ( bring_food && use_lentils ? 8 : 0 ) );
    CHECK( art.amount_of( meat ) == ( use_lentils ? 0 : 3 ) );
    CHECK( art.charges_of( water ) == ( bring_water ? 1 : 0 ) );
    CHECK( radio_meeting::settle_handoff( player, art ).empty() );
}
