#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "cata_catch.h"
#include "city.h"
#include "coordinates.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "point.h"
#include "radio_contacts.h"
#include "type_id.h"

TEST_CASE( "radio_landmarks_keep_the_proposed_trailhead_and_describe_rural_risk", "[radio][overmap]" )
{
    const point_abs_om region( 14, 17 );
    const tripoint_om_omt here( 15, 82, 0 );
    const tripoint_abs_omt speaker = project_combine( region, here );
    const tripoint_om_omt store( 15, 75, 0 );
    const tripoint_om_omt plant( 15, 90, 0 );
    const tripoint_om_omt town( 22, 98, 0 );
    const auto fixture = std::make_unique<overmap>( region );
    fixture->cities.emplace_back( "Trescott", town.xy(), 2 );
    fixture->ter_set( here, oter_str_id( "radio_tower_north" ).id() );
    fixture->ter_set( here + tripoint::south, oter_str_id( "trailhead_north" ).id() );
    fixture->ter_set( here + tripoint( 3, 0, 0 ), oter_str_id( "wasp_tower_north" ).id() );
    fixture->place_special_forced( overmap_special_id( "supermarket" ), store - tripoint( 1, 1, 0 ),
                                   om_direction::type::north );
    fixture->place_special_forced( overmap_special_id( "Sewage Treatment Plant" ), plant,
                                   om_direction::type::east );
    fixture->ter_set( town, oter_str_id( "supermarket_x1_y1_z0_north" ).id() );
    // Fill an isolated sketch cell so the water glyph cannot be displaced
    // by a road, bridge, or landmark combined into the same cell.
    for( int y = 2; y <= 4; ++y ) {
        for( int x = 11; x <= 13; ++x ) {
            const tripoint_om_omt water = here + tripoint( x, y, 0 );
            fixture->ter_set( water, oter_str_id( "river_center" ).id() );
            fixture->ter_set( water + tripoint::above, oter_str_id( "open_air" ).id() );
        }
    }
    fixture->save();
    overmap *loaded = overmap_buffer.get_existing( region );
    REQUIRE( loaded != nullptr );
    REQUIRE( loaded->is_in_city( town ) );
    const auto count = overmap_buffer.global_state.overmap_count;
    const auto sketch = radio_contacts::familiar_overmap( speaker );
    CHECK( overmap_buffer.global_state.overmap_count == count );
    CHECK( loaded->seen( store ) == om_vision_level::unseen );
    CHECK( loaded->seen( plant ) == om_vision_level::unseen );
    CHECK_FALSE( loaded->is_explored( store ) );
    CHECK_FALSE( loaded->has_note( plant ) );
    REQUIRE( sketch.landmarks.size() >= 5 );
    const auto offer = radio_contacts::check_meeting_reply( sketch, "the trailhead", "B;5 water", "" );
    REQUIRE( offer.meeting_tile == ( speaker + tripoint::south ).xy() );
    CHECK( offer.goods == ";5 water" );
    CHECK( sketch.text.find( "B   trailhead | low risk | 0E 1S" ) != std::string::npos );
    CHECK( sketch.text.find( "supermarket | high risk | 0E 7N | bounds NW 1W 8N, SE 1E 6N" ) !=
           std::string::npos );
    CHECK( sketch.text.find( "sewage treatment plant | high risk | 0E 8S" ) != std::string::npos );
    CHECK( sketch.text.find( "radio tower | medium risk | 3E 0S" ) != std::string::npos );
    CHECK( sketch.text.find( "Trescott | high risk" ) != std::string::npos );

    // Two nearby businesses can have the same name, even without placement metadata.
    const tripoint_om_omt second = store + tripoint( 2, 0, 0 );
    const oter_id original = loaded->ter( second );
    loaded->ter_set( second, oter_str_id( "supermarket_x1_y1_z0_north" ).id() );
    const auto two = radio_contacts::familiar_overmap( speaker );
    loaded->ter_set( second, original );
    CHECK( std::count_if( two.landmarks.begin(), two.landmarks.end(), []( const auto & place ) {
        return place.name == "supermarket";
    } ) == std::count_if( sketch.landmarks.begin(), sketch.landmarks.end(), []( const auto & place ) {
        return place.name == "supermarket";
    } ) + 1 );

    loaded->set_seen( store, om_vision_level::full );
    CHECK( radio_contacts::familiar_overmap( speaker ).text == sketch.text );
    loaded->set_seen( store, om_vision_level::unseen, true );

    const tripoint_om_omt bleachers = town + tripoint::east;
    const oter_id original_bleachers = loaded->ter( bleachers );
    loaded->ter_set( bleachers, oter_str_id( "speedway_1_6_north" ).id() );
    const auto near_track = radio_contacts::familiar_overmap( speaker );
    const auto stand = std::find_if( near_track.landmarks.begin(), near_track.landmarks.end(),
    [&]( const auto &p ) { return p.position == project_combine( region, bleachers ).xy(); } );
    REQUIRE( stand != near_track.landmarks.end() );
    const std::string letter( 1, 'A' + std::distance( near_track.landmarks.begin(), stand ) );
    CHECK( near_track.text.find( letter + "   bleachers | high risk | " ) != std::string::npos );
    CHECK( near_track.text.substr( 0, near_track.text.find( "Legend" ) ).find( letter ) != std::string::npos );
    CHECK( radio_contacts::check_meeting_reply( near_track, "", letter, "" ).meeting_tile == stand->position );
    loaded->ter_set( bleachers, original_bleachers );

    std::vector<oter_id> previous;
    for( int x = 1; x <= 26; ++x ) {
        const tripoint_om_omt tile( x, 69, 0 );
        previous.push_back( loaded->ter( tile ) );
        loaded->ter_set( tile, oter_str_id( "billboard_0_north" ).id() );
    }
    const auto crowded = radio_contacts::familiar_overmap( speaker );
    for( int x = 1; x <= 26; ++x ) {
        loaded->ter_set( tripoint_om_omt( x, 69, 0 ), previous[x - 1] );
    }
    REQUIRE( crowded.landmarks.size() == 26 );
    CHECK( crowded.text.substr( 0, crowded.text.find( "Legend" ) ).find( '~' ) != std::string::npos );
    CHECK( radio_contacts::check_meeting_reply( crowded, "", "X", "" ).meeting_tile ==
           crowded.landmarks[23].position );
    CHECK( radio_contacts::check_meeting_reply( crowded, "", "B", "" ).meeting_tile == offer.meeting_tile );
    CHECK( radio_contacts::check_meeting_reply( crowded, "", "Z", "" ).meeting_tile ==
           crowded.landmarks.back().position );
}

TEST_CASE( "radio_meeting_offsets_use_the_landmark_legend_units", "[radio][overmap]" )
{
    radio_contacts::overmap_sketch sketch;
    sketch.origin = point_abs_omt( 515, 437 );
    for( const point &delta : { point::zero, point( -4, -2 ), point( 40, -1 ),
                                point( -1, 40 ), point( 7, 3 ) } ) {
        const point_abs_omt expected = sketch.origin + delta;
        const auto reply = radio_contacts::check_meeting_reply( sketch, "", sketch.offset_text( expected ), "" );
        CHECK( reply.meeting_tile == expected );
    }
    const auto south = radio_contacts::check_meeting_reply( sketch, "", "7E 3S;5 water", "" );
    CHECK( south.meeting_tile == point_abs_omt( 522, 440 ) );
    CHECK( south.goods == ";5 water" );
    for( const char *invalid : { "(07,03)", "41W 0S", "0E 41N", "7N 3S", "7E 3", "7E 3S extra" } ) {
        CAPTURE( invalid );
        CHECK_FALSE( radio_contacts::check_meeting_reply( sketch, "", invalid, "" ).meeting_tile );
    }
}

TEST_CASE( "radio landmark owner overrides keep approach risk separate from city background",
           "[radio][overmap]" )
{
    const std::map<std::string, std::pair<std::string, std::string>> expected = {
        { "billboard_0", { "low", "high" } }, { "billboard_2", { "low", "high" } },
        { "bridge_road", { "medium", "medium" } }, { "bunker", { "medium", "medium" } },
        { "cabin_isherwood", { "low", "low" } }, { "cabin_lakeside", { "medium", "medium" } },
        { "cave", { "medium", "medium" } }, { "hw_road", { "medium", "medium" } },
        { "robofachq_surface_entrance", { "medium", "medium" } },
        { "lodge_ground2", { "low", "low" } }, { "irradiator_1_1", { "medium", "medium" } },
        { "pwr_sub_s", { "medium", "medium" } }, { "pwr_large_2", { "medium", "medium" } },
        { "meadow_core", { "low", "low" } }, { "wind_turbine_ground", { "low", "low" } },
        { "alien_meadow_core", { "high", "high" } }, { "speedway_1_6", { "high", "high" } }
    };
    for( const auto &entry : expected ) {
        const auto &id = entry.first;
        const auto &grades = entry.second;
        CAPTURE( id );
        const auto &terrains = overmap_terrains::get_all();
        const auto variant = std::find_if( terrains.begin(), terrains.end(), [&]( const oter_t & terrain ) {
            return terrain.get_type_id().str() == id;
        } );
        REQUIRE( variant != terrains.end() );
        CHECK( radio_contacts::assess_landmark( variant->id.id(), false ).risk == grades.first );
        CHECK( radio_contacts::assess_landmark( variant->id.id(), true ).risk == grades.second );
    }
}
