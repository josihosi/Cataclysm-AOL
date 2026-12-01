#pragma once
#ifndef CATA_SRC_OVERMAP_DEBUG_H
#define CATA_SRC_OVERMAP_DEBUG_H

#include <cstdint>
#include <string>
#include <vector>

#include "coords_fwd.h"
#include "memory_fast.h"

class avatar;
class npc;
enum class om_vision_level : int8_t;

namespace om_noise
{
class om_noise_layer;
} // namespace om_noise

namespace om_debug
{

tripoint_abs_omt displayed_mission_target( const avatar &player );
bool reveals_overmap_tile( const avatar &player, const tripoint_abs_omt &tile );
om_vision_level displayed_terrain_vision( const avatar &player, const tripoint_abs_omt &tile );
bool shows_random_traveler( const avatar &player, const npc &who );
std::vector<shared_ptr_fast<npc>> npc_markers_for_view( const avatar &player,
        const tripoint_abs_omt &center, int viewport_radius, int sight_points );

void print_noise_maps( const tripoint_abs_omt &cursor );

void export_raw_noise( const std::string &filename, const om_noise::om_noise_layer &noise,
                       int width, int height );

void export_interpreted_noise( const std::string &filename, const om_noise::om_noise_layer &noise,
                               int width, int height, float threshold, bool invert );

} // namespace om_debug

#endif // CATA_SRC_OVERMAP_DEBUG_H
