#pragma once
#ifndef CATA_SRC_CAMP_WORK_H
#define CATA_SRC_CAMP_WORK_H

#include <cstddef>
#include <optional>
#include <string>

#include "calendar.h"
#include "character_id.h"
#include "coordinates.h"
#include "type_id.h"

class Character;
class npc;

namespace camp_work
{
// These observations are local to the worker. They never decide eligibility,
// start a fetch or extend a cooldown. They are intentionally not saved.
enum class outcome {
    no_work, unknown, refused, no_skill, occupied, reserved, blocked, too_dark,
    needs_supplies, fetching, supplied, supply_failed, no_drop_space, retry_suppressed,
    no_supply_route, no_work_route, no_capacity, no_destination, working, travelling
};

struct observation {
    character_id worker;
    tripoint_abs_omt camp;
    time_point when;
    std::size_t zone_revision;
    outcome result;
    std::optional<tripoint_abs_ms> location;
    std::string missing;
};

void record( Character &who, const activity_id &duty, outcome result,
             std::optional<tripoint_abs_ms> location = std::nullopt, std::string missing = {} );
void supplies_changed( npc &who );
std::string report( const npc &who, const activity_id &duty );
std::string last_problem( const npc &who, const activity_id &duty );
} // namespace camp_work

#endif // CATA_SRC_CAMP_WORK_H
