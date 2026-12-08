#include "overmap_debug.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "avatar.h"
#include "coordinates.h"
#include "game.h"
#include "line.h"
#include "mission.h"
#include "npc.h"
#include "output.h"
#include "overmapbuffer.h"
#include "overmap_noise.h"
#include "point.h"
#include "radio_contacts.h"
#include "radio_meeting.h"
#include "radio_meeting_travel.h"
#include "regional_settings.h"
#include "string_id.h"
#include "translations.h"
#include "uilist.h"

namespace om_debug
{

namespace
{
// The similarly named DEBUG_CLAIRVOYANCE_PLUS is the non-Super mutation.
const trait_id super_clairvoyance( "DEBUG_CLAIRVOYANCE" );
} // namespace

bool reveals_overmap_tile( const avatar &player, const tripoint_abs_omt &tile )
{
    const tripoint_abs_omt center = player.pos_abs_omt();
    if( !player.has_trait( super_clairvoyance ) || tile.z() != center.z() ||
        square_dist( center.xy(), tile.xy() ) > radio_contacts::radio_range_omt ) {
        return false;
    }
    const oter_id terrain = overmap_buffer.ter_existing( tile );
    return terrain.is_valid() && terrain != oter_str_id::NULL_ID().id();
}

om_vision_level displayed_terrain_vision( const avatar &player, const tripoint_abs_omt &tile )
{
    return reveals_overmap_tile( player, tile ) ? om_vision_level::full : overmap_buffer.seen( tile );
}

tripoint_abs_omt displayed_mission_target( const avatar &player )
{
    if( player.has_trait( super_clairvoyance ) ) {
        if( const mission *tracked = player.get_active_mission() ) {
            if( const auto &meeting = tracked->get_radio_meeting() ) {
                return meeting->waiting_tile.is_invalid() ? meeting->landmark : meeting->waiting_tile;
            }
        }
    }
    return player.get_active_mission_target();
}

bool shows_random_traveler( const avatar &player, const npc &who )
{
    return player.has_trait( super_clairvoyance ) && !who.marked_for_death &&
           ( radio_contacts::is_lone_traveler( who ) || radio_meeting::has_camp_order( who ) );
}

std::vector<shared_ptr_fast<npc>> npc_markers_for_view( const avatar &player,
        const tripoint_abs_omt &center, int viewport_radius, int sight_points )
{
    // Normal map visibility describes terrain, not nearby NPC positions.
    if( !player.has_trait( super_clairvoyance ) ) {
        return {};
    }
    auto nearby = overmap_buffer.get_npcs_near_player( sight_points );
    for( const auto &who : overmap_buffer.get_npcs_near_omt( center, viewport_radius ) ) {
        if( who->posz() == center.z() && shows_random_traveler( player, *who ) &&
            std::find( nearby.begin(), nearby.end(), who ) == nearby.end() ) {
            nearby.push_back( who );
        }
    }
    return nearby;
}

void print_noise_maps( const tripoint_abs_omt &curs )
{
    constexpr int WIDTH = 900;
    point_rel_omt offset( WIDTH / 2, WIDTH / 2 );
    const region_settings &settings = overmap_buffer.get_settings( curs );
    om_noise::om_noise_layer_forest forest( curs.xy() - offset, g->get_seed() );
    om_noise::om_noise_layer_floodplain floodplain( curs.xy() - offset, g->get_seed() );
    om_noise::om_noise_layer_lake lake( curs.xy() - offset, g->get_seed() );
    om_noise::om_noise_layer_ocean ocean( curs.xy() - offset, g->get_seed() );
    std::vector<std::pair<om_noise::om_noise_layer *, std::string>> layers{
        {&forest, _( "Forest" ) },
        {&floodplain, _( "Floodplain" ) },
        {&lake, _( "Lake" ) },
        {&ocean, _( "Ocean" ) }
    };
    uilist menu;
    menu.text = _( "Which noise map?  (Centered at the cursor)" );
    for( size_t i = 0; i < layers.size(); ++i ) {
        menu.addentry( i, true, -1, layers[i].second );
    }
    menu.query();

    if( menu.ret < 0 || menu.ret >= static_cast<int>( layers.size() ) ) {
        return;
    }

    float threshold = 0.f;
    bool invert = false;
    if( menu.ret == 0 && settings.overmap_forest ) {
        threshold = settings.overmap_forest->obj().noise_threshold_forest;
    } else if( menu.ret == 1 && settings.place_swamps ) {
        threshold = settings.overmap_forest->obj().noise_threshold_swamp_isolated;
    } else if( menu.ret == 2 && settings.overmap_lake ) {
        if( settings.overmap_lake->obj().invert_lakes ) {
            invert = true;
        }
        threshold = settings.overmap_lake->obj().noise_threshold_lake;
    } else if( menu.ret == 3 && settings.overmap_ocean ) {
        threshold = settings.overmap_ocean->obj().noise_threshold_ocean;
    }


    std::string raw_name = layers[menu.ret].second + "-noise.pgm";
    std::string interp_name = layers[menu.ret].second + "-interp.pgm";

    export_raw_noise( raw_name, *layers[menu.ret].first, 900, 900 );
    export_interpreted_noise( interp_name, *layers[menu.ret].first, 900, 900, threshold, invert );
    popup( _( "Exported noise to %s (raw) and %s." ), raw_name, interp_name );
}

void export_raw_noise( const std::string &filename, const om_noise::om_noise_layer &noise,
                       int width, int height )
{
    std::ofstream testfile;
    testfile.open( std::filesystem::u8path( filename ), std::ofstream::trunc );
    testfile << "P2" << std::endl;
    testfile << width << " " << height << std::endl;
    testfile << "255" << std::endl;

    for( int y = 0; y < height; y++ ) {
        for( int x = 0; x < width; x++ ) {
            if( x == width / 2 && y == width / 2 ) {
                testfile << 255 << " ";
            } else {
                testfile << static_cast<int>( noise.noise_at( {x, y} ) * 255 ) << " ";
            }
        }
        testfile << std::endl;
    }

    testfile.close();
}

void export_interpreted_noise(
    const std::string &filename, const om_noise::om_noise_layer &noise, int width, int height,
    float threshold, bool invert )
{
    std::ofstream testfile;
    testfile.open( std::filesystem::u8path( filename ), std::ofstream::trunc );
    testfile << "P2" << std::endl;
    testfile << width << " " << height << std::endl;
    testfile << "255" << std::endl;

    // invert swaps what is empty and what is full
    const int full = invert ? 0 : 255;
    const int empty = invert ? 255 : 0;
    for( int y = 0; y < height; y++ ) {
        for( int x = 0; x < width; x++ ) {
            if( invert ^ ( noise.noise_at( {x, y} ) > threshold ) ) {
                testfile << full << " ";
            } else {
                testfile << empty << " ";
            }
        }
        testfile << std::endl;
    }

    testfile.close();
}

} // namespace om_debug
