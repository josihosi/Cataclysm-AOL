#pragma once
#ifndef CATA_SRC_OVERMAP_SIGNAL_H
#define CATA_SRC_OVERMAP_SIGNAL_H

#include <optional>

#include "coordinates.h"
#include "physical_light.h"

struct live_bandit_signal_observation;

namespace live_light
{
enum class terrain_lookup { existing_only, allow_generation };

struct overmap_signal_read {
    physical_light::route path;
    physical_light::detection detection;
    std::optional<tripoint_abs_omt> unknown_terrain;
    bool outside_exact_range = false;
};

// A distant signal gives a location cue. Seeing occupants requires a separate
// observation at the site. Callers own observer eligibility and response policy.
overmap_signal_read read_overmap_signal( const live_bandit_signal_observation &sample,
        const tripoint_abs_ms &observer, terrain_lookup lookup );
} // namespace live_light

#endif // CATA_SRC_OVERMAP_SIGNAL_H
