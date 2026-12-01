#pragma once

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "coordinates.h"
#include "type_id.h"

namespace bandit_live_world
{
enum class owned_site_kind;
struct site_record;
struct world_state;

int abstract_camp_population( owned_site_kind kind, std::string_view source_id );
bool has_authored_camp_slots( std::string_view source_id );
// Other camp types use their existing role-based allocation.
std::optional<std::vector<std::pair<tripoint_abs_ms, npc_template_id>>>
        unmaterialized_camp_spawns( const site_record &site );
// The next authored role whose resident has not been materialized.
std::string_view available_camp_template( const site_record &site );
bool owns_camp_radio( const world_state &state, const site_record &site );
} // namespace bandit_live_world
