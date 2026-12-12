#include "overmap_signal.h"

#include <numeric>

#include "bandit_live_world.h"
#include "bandit_mark_generation.h"
#include "line.h"
#include "live_light.h"
#include "omdata.h"
#include "overmapbuffer.h"

namespace live_light
{
overmap_signal_read read_overmap_signal( const live_bandit_signal_observation &sample,
        const tripoint_abs_ms &observer, const terrain_lookup lookup )
{
    overmap_signal_read result;
    if( !within_range( sample, observer ) ) {
        result.outside_exact_range = true;
        return result;
    }

    const bool smoke = sample.mark.kind == "smoke";
    const auto origin = coords::project_to<coords::omt>( observer );
    const auto target = smoke && sample.smoke_observable_ms ?
                        coords::project_to<coords::omt>( *sample.smoke_observable_ms ) : sample.source_omt;
    auto &path = result.path;
    path.distance_omt = smoke ? rl_dist( origin.xy(), sample.source_omt.xy() ) :
                        rl_dist( origin, sample.source_omt );
    path.vertical_offset = target.z() - origin.z();
    path.brightness_range_omt = sample.range_cap_omt;
    path.brightness_range_ms = sample.range_cap_ms;
    if( sample.range_cap_omt <= 0 || path.distance_omt > sample.range_cap_omt ) {
        return result;
    }
    if( smoke ) {
        // Legacy same-level smoke reports lack an exact emitter. Current
        // samples and cross-level plumes need actual exposure to open air.
        path.source_exposed = sample.smoke_observable_ms || sample.smoke_source_exposed_to_sky ||
                              ( !sample.source_ms && path.vertical_offset == 0 );
    } else {
        if( ( sample.mark.kind != "light" && sample.mark.kind != "searchlight" ) ||
            !sample.has_light_projection ) {
            return result;
        }
        path.source_exposed = sample.light_projection.packet.exposure !=
                              bandit_mark_generation::light_exposure_band::contained;
    }
    path.vertical_sightline = path.vertical_offset == 0 || path.source_exposed;
    if( !path.source_exposed ) {
        return result;
    }
    if( sample.source_ms ) {
        path.distance_ms = rl_dist( observer.xy(), sample.source_ms->xy() );
    }
    for( const auto &omt : line_to( origin, target ) ) {
        const oter_id &terrain = lookup == terrain_lookup::existing_only ?
                                 overmap_buffer.ter_existing( omt ) : overmap_buffer.ter( omt );
        if( !terrain.is_valid() || terrain == oter_str_id::NULL_ID().id() ) {
            result.unknown_terrain = omt;
            return result;
        }
        path.terrain_see_costs.push_back( static_cast<int>( terrain->get_see_cost() ) );
    }
    if( smoke ) {
        // A plume has independent distance and terrain limits. The range
        // checks above already charged distance. Light attenuates along the route.
        const auto &costs = path.terrain_see_costs;
        if( bandit_live_world::structural_observer_route_is_visible( sample.range_cap_omt, costs ) &&
            physical_light::within_exact_budget( sample.range_cap_ms, 0, costs ) ) {
            result.detection.visible = true;
            result.detection.remaining_brightness = sample.range_cap_omt -
                                                    std::accumulate( costs.begin(), costs.end(), 0 );
        }
    } else {
        result.detection = physical_light::detect( path );
    }
    return result;
}
} // namespace live_light
