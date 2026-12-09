#include "physical_light.h"

#include "character.h"
#include "debug.h"
#include "field.h"
#include "vehicle.h"
#include "item.h"
#include "item_pocket.h"
#include "itype.h"
#include "lightmap.h"
#include "map.h"
#include "mapbuffer.h"
#include "mapdata.h"
#include "game.h"
#include "monster.h"
#include "mtype.h"
#include "veh_type.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <string_view>
#include <vector>

namespace physical_light
{
namespace
{
static const field_type_str_id field_fd_fire( "fd_fire" );
static const field_type_str_id field_fd_smoke( "fd_smoke" );

bool gun_root_forwards_to_light_mod( const item &it )
{
    if( !it.is_gun() ) {
        return false;
    }
    // gunmods() returns a vector by value.  Retain that vector for the whole
    // traversal; begin() and end() from separate temporaries leave the first
    // iterator dangling and can crash the advancing-turn source pass.
    const std::vector<const item *> mods = it.gunmods();
    return std::any_of( mods.begin(), mods.end(), []( const item * mod ) {
        return mod != nullptr && mod->type->light_emission > 0;
    } );
}

void append_item( std::vector<emitter> &out, const item &it, const Character *carrier,
                  const tripoint_abs_ms &pos, const source_kind kind )
{
    float luminance = 0.0f;
    units::angle width = 0_degrees;
    units::angle direction = 0_degrees;
    it.getlight( luminance, width, direction );
    // The native query is authoritative for whether a source is powered;
    // getlight() cannot account for a carrier's UPS/bionic power.
    luminance = static_cast<float>( it.getlight_emit( carrier ) );
    if( luminance <= 0 ) {
        return;
    }
    emitter result;
    result.position = pos;
    result.kind = kind;
    result.luminance = std::max( 0, static_cast<int>( luminance ) );
    result.directional = width > 0_degrees;
    result.provenance = it.typeId().str();
    if( result.luminance > 0 ) {
        out.push_back( std::move( result ) );
    }
}

void append_container_tree( std::vector<emitter> &out, const item &root,
                            const Character *carrier, const tripoint_abs_ms &pos,
                            const source_kind kind, const bool root_can_escape )
{
    if( !root_can_escape ) {
        return;
    }
    const bool forwarding_ground_gun = kind == source_kind::ground_item &&
                                       gun_root_forwards_to_light_mod( root );
    if( !forwarding_ground_gun ) {
        append_item( out, root, carrier, pos, kind );
    }
    // MOD pockets are not part of the generic CONTAINER tree.  A ground gun
    // forwards its emission to a mounted light too, so index that actual
    // source instead of silently dropping it along with the forwarding root.
    if( forwarding_ground_gun ) {
        const std::vector<const item *> mods = root.gunmods();
        for( const item *mod : mods ) {
            if( mod != nullptr ) {
                append_container_tree( out, *mod, carrier, pos, kind, true );
            }
        }
    }
    for( const item *nested : root.all_items_top( pocket_type::CONTAINER ) ) {
        if( nested == nullptr ) {
            continue;
        }
        const item_pocket *pocket = root.contained_where( *nested );
        append_container_tree( out, *nested, carrier, pos, kind,
                               pocket != nullptr && pocket->transparent() );
    }
}

void append_stationary_tile_emitters( std::vector<emitter> &out, map &here,
                                      const tripoint_bub_ms &p )
{
    const tripoint_abs_ms pos = here.get_abs( p );
    const auto add = [&out, &pos]( const source_kind kind, const int luminance,
    const bool directional, std::string provenance ) {
        if( luminance > 0 ) {
            out.push_back( { pos, kind, luminance, directional, std::move( provenance ) } );
        }
    };
    if( here.ter( p )->light_emitted > 0 ) {
        add( source_kind::terrain, here.ter( p )->light_emitted, false,
             "terrain:" + here.ter( p )->id.str() );
    }
    if( here.furn( p )->light_emitted > 0 ) {
        add( source_kind::furniture, here.furn( p )->light_emitted, false,
             "furniture:" + here.furn( p )->id.str() );
    }
    for( const auto &entry : here.field_at( p ) ) {
        if( !entry.second.is_field_alive() ) {
            continue;
        }
        add( source_kind::field, static_cast<int>( entry.second.get_intensity_level().light_emitted ),
             false, "field:" + entry.first.obj().id.str() );
    }
}

void append_stationary_vehicle_emitters( std::vector<emitter> &out, map &here,
        const std::function<bool( const tripoint_bub_ms & )> &selected )
{
    for( wrapped_vehicle &wrapped : here.get_vehicles() ) {
        vehicle *veh = wrapped.v;
        if( veh == nullptr ) {
            continue;
        }
        for( vehicle_part *part : veh->lights() ) {
            if( part == nullptr ) {
                continue;
            }
            const tripoint_bub_ms p = veh->bub_part_pos( here, *part );
            if( !here.inbounds( p ) || !selected( p ) ) {
                continue;
            }
            const vpart_info &info = part->info();
            if( info.bonus > 0 ) {
                out.push_back( { here.get_abs( p ), source_kind::vehicle_part, info.bonus,
                                 info.has_flag( VPFLAG_CONE_LIGHT ) ||
                                 info.has_flag( VPFLAG_WIDE_CONE_LIGHT ),
                                 "vehicle:" + info.id.str() } );
            }
        }
    }
}

void append_stationary_monster_emitters( std::vector<emitter> &out, map &here,
        const std::function<bool( const tripoint_bub_ms & )> &selected )
{
    if( g == nullptr ) {
        return;
    }
    for( monster &critter : g->all_monsters() ) {
        const tripoint_bub_ms p = critter.pos_bub();
        if( critter.is_hallucination() || !here.inbounds( p ) || !selected( p ) ) {
            continue;
        }
        const int luminance = static_cast<int>( critter.calculate_by_enchantment(
                critter.type->luminance, enchant_vals::mod::LUMINATION, true ) );
        if( luminance > 0 ) {
            out.push_back( { here.get_abs( p ), source_kind::luminous_monster, luminance, false,
                             "monster:" + critter.type->id.str() } );
        }
    }
}

bool append_tile_sources( loaded_z_source_index &result, map &here,
                          const tripoint_bub_ms &p, const tripoint_bub_ms &carrier_pos )
{
    ++result.tiles_examined;
    result.examined_positions.push_back( here.get_abs( p ) );
    const std::size_t item_count = result.item_emitters.size();
    const std::size_t stationary_count = result.stationary_emitters.size();
    if( p != carrier_pos ) {
        for( const item &it : here.i_at( p ) ) {
            append_container_tree( result.item_emitters, it, nullptr, here.get_abs( p ),
                                   source_kind::ground_item, true );
        }
    }
    append_stationary_tile_emitters( result.stationary_emitters, here, p );
    const int fire = here.get_field_intensity( p, field_fd_fire );
    const int smoke = here.get_field_intensity( p, field_fd_smoke );
    if( fire > 0 || smoke > 0 ) {
        result.field_sources.push_back( { here.get_abs( p ), fire, smoke } );
    }
    // Radius-zero collection already included ground items under the carrier.
    const tripoint_abs_ms position = here.get_abs( p );
    const bool ground_under_carrier = p == carrier_pos &&
                                      std::any_of( result.item_emitters.begin(), result.item_emitters.end(),
    [&position]( const emitter & source ) {
        return source.kind == source_kind::ground_item && source.position == position;
    } );
    return result.item_emitters.size() != item_count || ground_under_carrier ||
           result.stationary_emitters.size() != stationary_count || fire > 0 || smoke > 0;
}

int positive_remainder( const std::int64_t value, const int divisor )
{
    return static_cast<int>( ( value % divisor + divisor ) % divisor );
}
}

std::vector<emitter> collect_item_emitters( const Character &carrier, map &here,
        const int radius )
{
    std::vector<emitter> result;
    const tripoint_bub_ms origin = carrier.pos_bub();
    std::map<const item *, bool> visible;
    carrier.visit_items( [&result, &carrier, &here, &visible]( const item_location &loc ) {
        const item *it = loc.get_item();
        const item *parent = loc.has_parent() ? loc.parent_item().get_item() : nullptr;
        if( it != nullptr ) {
            bool can_escape = parent == nullptr;
            if( parent != nullptr ) {
                const item_pocket *pocket = parent->contained_where( *it );
                can_escape = visible[parent] && pocket != nullptr && pocket->transparent();
            }
            visible[it] = can_escape;
            if( !can_escape ) {
                return VisitResponse::NEXT;
            }
            // getlight_emit() forwards a gun's light to its mounted mod.  The
            // mounted mod is visited separately, so retain its provenance and
            // avoid reporting the forwarding gun root a second time.
            if( parent == nullptr && gun_root_forwards_to_light_mod( *it ) ) {
                return VisitResponse::NEXT;
            }
            source_kind kind = source_kind::carried_item;
            if( parent != nullptr && parent->is_gun() ) {
                kind = source_kind::weapon_mounted;
            } else if( carrier.is_worn( *it ) ) {
                kind = source_kind::worn_item;
            }
            append_item( result, *it, &carrier, here.get_abs( carrier.pos_bub() ), kind );
        }
        return VisitResponse::NEXT;
    } );

    // Gun mods live in MOD pockets, which are intentionally excluded from the
    // generic container visitor.  Visit them explicitly so a mounted source
    // is retained while its forwarding gun root is not double-counted.
    carrier.visit_items( [&result, &carrier, &here]( const item_location &loc ) {
        const item *it = loc.get_item();
        if( it != nullptr && !loc.has_parent() && it->is_gun() ) {
            for( const item *mod : it->gunmods() ) {
                if( mod != nullptr ) {
                    append_container_tree( result, *mod, &carrier,
                                           here.get_abs( carrier.pos_bub() ),
                                           source_kind::weapon_mounted, true );
                }
            }
        }
        return VisitResponse::SKIP;
    } );

    for( const tripoint_bub_ms &p : here.points_in_radius( origin, radius ) ) {
        for( const item &it : here.i_at( p ) ) {
            append_container_tree( result, it, nullptr, here.get_abs( p ),
                                   source_kind::ground_item, true );
        }
    }
    return result;
}

std::vector<emitter> collect_stationary_emitters( map &here, const tripoint_bub_ms &origin,
        const int radius )
{
    std::vector<emitter> result;
    for( const tripoint_bub_ms &p : here.points_in_radius( origin, radius ) ) {
        append_stationary_tile_emitters( result, here, p );
    }
    const auto in_radius = [&origin, radius]( const tripoint_bub_ms & p ) {
        return rl_dist( origin, p ) <= radius;
    };
    append_stationary_vehicle_emitters( result, here, in_radius );
    append_stationary_monster_emitters( result, here, in_radius );
    return result;
}

loaded_z_source_index index_loaded_z_sources( const Character &carrier, map &here )
{
    loaded_z_source_index result;
    // Keep carried equipment in the index even though it has no map tile.
    // Radius zero also retains a ground item directly under the carrier; the
    // full map pass below deliberately skips that one tile to avoid a duplicate.
    result.item_emitters = collect_item_emitters( carrier, here, 0 );
    const tripoint_bub_ms carrier_pos = carrier.pos_bub();

    for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
        for( const tripoint_bub_ms &p : here.points_on_zlevel( z ) ) {
            append_tile_sources( result, here, p, carrier_pos );
        }
    }
    const auto all_loaded = []( const tripoint_bub_ms & ) {
        return true;
    };
    append_stationary_vehicle_emitters( result.stationary_emitters, here, all_loaded );
    append_stationary_monster_emitters( result.stationary_emitters, here, all_loaded );
    return result;
}

void loaded_source_sampler::reset()
{
    active_tiles.clear();
    last_turn = -1;
}

loaded_z_source_index loaded_source_sampler::sample( const Character &carrier, map &here,
        const int turn )
{
    static const bool trace_discovery = []() {
        const char *value = std::getenv( "OPENCLAW_HARNESS_SOURCE_DISCOVERY_TRACE" );
        return value != nullptr && std::string_view( value ) == "1";
    }();
    if( turn < last_turn ) {
        reset();
    }
    last_turn = turn;
    loaded_z_source_index result;
    result.item_emitters = collect_item_emitters( carrier, here, 0 );
    const tripoint_bub_ms carrier_pos = carrier.pos_bub();
    std::set<tripoint_abs_ms> selected;
    selected.swap( active_tiles );
    // The opt-in receipt records existing sampler decisions, without changing
    // which tiles are selected or how long discovered sources remain active.
    std::set<tripoint_abs_ms> previously_active;
    if( trace_discovery ) {
        previously_active = selected;
    }
    selected.insert( here.get_abs( carrier_pos ) );

    // Select directly from absolute-coordinate phases, rather than walking
    // every tile to decide whether it is due.  A bubble shift cannot restart
    // a sweep or starve the edge, and negative map coordinates work too.
    const int width = here.getmapsize() * SEEX;
    const int height = here.getmapsize() * SEEY;
    const int phase = positive_remainder( turn, discovery_interval_turns );
    for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
        for( int y = 0; y < height; ++y ) {
            const tripoint_abs_ms row = here.get_abs( tripoint_bub_ms( 0, y, z ) );
            const std::int64_t row_phase = row.x() + static_cast<std::int64_t>( width ) *
                                           ( row.y() + static_cast<std::int64_t>( height ) * row.z() );
            const int first_x = positive_remainder( phase - row_phase, discovery_interval_turns );
            for( int x = first_x; x < width; x += discovery_interval_turns ) {
                selected.insert( here.get_abs( tripoint_bub_ms( x, y, z ) ) );
            }
        }
    }
    for( const tripoint_abs_ms &pos : selected ) {
        const tripoint_bub_ms p = here.get_bub( pos );
        if( here.inbounds( p ) && append_tile_sources( result, here, p, carrier_pos ) ) {
            active_tiles.insert( pos );
            if( trace_discovery && previously_active.count( pos ) == 0 ) {
                DebugLog( D_INFO, DC_ALL ) << "physical_light source_discovery turn=" << turn
                                          << " phase=" << phase << " source=" << pos.to_string()
                                          << " carrier_tile=" << ( p == carrier_pos ? "yes" : "no" )
                                          << " fire=" << here.get_field_intensity( p, field_fd_fire )
                                          << " smoke=" << here.get_field_intensity( p, field_fd_smoke )
                                          << '\n';
            }
        }
    }
    // Moving owners already have compact native collections.  Do not search
    // the map for them or lose a carried/vehicle light at a sector boundary.
    const auto all_loaded = []( const tripoint_bub_ms & ) {
        return true;
    };
    append_stationary_vehicle_emitters( result.stationary_emitters, here, all_loaded );
    append_stationary_monster_emitters( result.stationary_emitters, here, all_loaded );
    return result;
}

escape evaluate_escape( map &here, const tripoint_bub_ms &source, bool fire_light )
{
    escape result;
    result.exposed_to_sky = here.is_outside( source );

    // Do not treat an arbitrary opening in a large building as an escape
    // route.  This is a local aperture test, not a replacement lightmap.
    constexpr int aperture_radius = 3;
    for( int dx = -aperture_radius; dx <= aperture_radius; ++dx ) {
        for( int dy = -aperture_radius; dy <= aperture_radius; ++dy ) {
            if( dx == 0 && dy == 0 ) {
                continue;
            }
            const int distance = std::max( std::abs( dx ), std::abs( dy ) );
            const tripoint_bub_ms candidate( source.x() + dx, source.y() + dy, source.z() );
            if( !here.inbounds( candidate ) || !here.is_outside( candidate ) ||
                !here.sees( source, candidate, distance, false ) ) {
                continue;
            }
            result.side_leakage = 2;
        }
    }
    // A real fire can illuminate an opening farther away than the local
    // aperture check. Search only transparent connected tiles within the
    // native range of this fire's own emission, and require a direct ray to
    // an exterior tile: a winding passage is not a line of sight. Ordinary
    // lamps keep their existing local-aperture calibration.
    const field_entry *fire = here.get_field( source, field_fd_fire );
    if( fire_light && !result.exposed_to_sky && result.side_leakage == 0 && fire &&
        fire->is_field_alive() ) {
        const int radius = std::min( MAX_VIEW_DISTANCE,
                                     LIGHT_RANGE( fire->get_intensity_level().light_emitted ) );
        if( radius > aperture_radius ) {
            const int width = 2 * radius + 1;
            std::vector<bool> visited( width * width, false );
            std::vector<point> pending = { point( 0, 0 ) };
            visited[radius * width + radius] = true;
            for( std::size_t i = 0; i < pending.size() && result.side_leakage == 0; ++i ) {
                for( int dx = -1; dx <= 1 && result.side_leakage == 0; ++dx ) {
                    for( int dy = -1; dy <= 1; ++dy ) {
                        if( dx == 0 && dy == 0 ) {
                            continue;
                        }
                        const point next = pending[i] + point( dx, dy );
                        if( std::abs( next.x ) > radius || std::abs( next.y ) > radius ) {
                            continue;
                        }
                        const int index = ( next.y + radius ) * width + next.x + radius;
                        if( visited[index] ) {
                            continue;
                        }
                        visited[index] = true;
                        const tripoint_bub_ms candidate = source + tripoint( next, 0 );
                        if( !here.inbounds( candidate ) || rl_dist( source, candidate ) > radius ||
                            !here.is_transparent_wo_fields( candidate ) ) {
                            continue;
                        }
                        if( here.is_outside( candidate ) && here.sees( source, candidate, radius, false ) ) {
                            result.side_leakage = 2;
                            break;
                        }
                        pending.push_back( next );
                    }
                }
            }
        }
    }
    const ter_id terrain = here.ter( source );
    // Explicit roof decks, not generic FLAT tiles such as upper floors.
    // Skylights and open air are excluded; they are not roof decks.
    static const std::vector<ter_str_id> roof_decks = {
        ter_str_id( "t_flat_roof" ), ter_str_id( "t_tar_flat_roof" ),
        ter_str_id( "t_shingle_flat_roof" ), ter_str_id( "t_thatch_roof" ),
        ter_str_id( "t_metal_flat_roof" ), ter_str_id( "t_tile_flat_roof" ),
        ter_str_id( "t_rock_roof" ), ter_str_id( "t_drystone_roof" ),
        ter_str_id( "t_warped_roof" ), ter_str_id( "t_roof_paper" ),
        ter_str_id( "t_roof_paper_hard" ), ter_str_id( "t_concrete_roof" ),
        ter_str_id( "t_wood_roof" ), ter_str_id( "t_wood_treated_roof" ),
        ter_str_id( "t_metal_roof" ), ter_str_id( "t_metal_roof_red" ),
        ter_str_id( "t_metal_roof_sloped" ), ter_str_id( "t_log_sod_roof" ),
        ter_str_id( "t_brick_roof" ), ter_str_id( "t_canvas_roof" )
    };
    const bool roof = std::any_of( roof_decks.begin(), roof_decks.end(),
    [&]( const ter_str_id &id ) { return terrain == id; } );
    result.elevated_exposed = result.exposed_to_sky && source.z() > 0 && roof;
    return result;
}

bool is_vented_fire_fixture( const map &here, const tripoint_bub_ms &source )
{
    static const furn_str_id woodstove( "f_woodstove" );
    static const furn_str_id clay_oven( "f_clay_oven" );
    static const furn_str_id fireplace( "f_fireplace" );
    static const furn_str_id stone_fireplace( "f_fireplace_stone" );
    const furn_id fixture = here.furn( source );
    return fixture == woodstove || fixture == clay_oven ||
           fixture == fireplace || fixture == stone_fireplace;
}

smoke_support evaluate_smoke_support( map &here, const tripoint_bub_ms &source )
{
    const auto known = [&here]( const tripoint_bub_ms & p ) {
        return here.inbounds( p ) &&
               MAPBUFFER.lookup_submap_cached( project_to<coords::sm>( here.get_abs( p ) ) ) &&
               here.ter( p ) != ter_str_id::NULL_ID();
    };
    if( !known( source ) ) {
        return { std::nullopt, "source_geometry_unavailable" };
    }
    if( source.z() >= 0 && here.is_outside( source ) ) {
        return { here.get_abs( source ), "exposed_emitter" };
    }
    // Vented fixtures can feed the overmap plume without creating local smoke fields.
    const bool vented_fixture = is_vented_fire_fixture( here, source );
    const bool building_plume = source.z() >= 0 && here.ter( source )->roof &&
                                ( ( vented_fixture && here.ter( source )->movecost > 0 ) ||
                                  ( !here.has_flag( ter_furn_flag::TFLAG_SUPPRESS_SMOKE, source ) &&
                                    here.move_cost( source ) > 0 ) );
    tripoint_bub_ms below = source;
    for( int z = source.z() + 1; z <= OVERMAP_HEIGHT; ++z ) {
        const tripoint_bub_ms above( source.x(), source.y(), z );
        if( !known( above ) ) {
            return { std::nullopt, "roof_geometry_unavailable" };
        }
        if( !building_plume && !here.valid_move( below, above, false, true ) ) {
            return { std::nullopt, "no_supported_outlet" };
        }
        const bool exterior = z >= 0 && here.is_outside( above );
        if( exterior && here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, above ) &&
            here.move_cost( above ) > 0 ) {
            return { here.get_abs( above ), building_plume ? "above_building_roof" : "open_outlet" };
        }
        // Follow only the actual building column. A roof variant need not
        // equal the lower terrain's default roof, but solid rock/walls are not
        // ordinary building floors or roof decks. Never search for a LOS win.
        if( building_plume && ( !here.ter( below )->roof ||
                                here.move_cost( above ) <= 0 || !here.is_transparent( above ) ) ) {
            return { std::nullopt, "unsupported_roof_geometry" };
        }
        if( building_plume && exterior ) {
            // The first actual roof deck terminates the building: the next
            // cell must be exterior air, not another unrelated enclosure.
            const tripoint_bub_ms air( source.x(), source.y(), z + 1 );
            if( !known( air ) ) {
                return { std::nullopt, "roof_geometry_unavailable" };
            }
            if( here.is_outside( air ) && here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, air ) &&
                here.move_cost( air ) > 0 ) {
                return { here.get_abs( air ), "above_building_roof" };
            }
            return { std::nullopt, "exterior_air_unavailable" };
        }
        below = above;
    }
    return { std::nullopt, "roof_geometry_unavailable" };
}

bool within_exact_budget( int range_ms, int distance_ms, const std::vector<int> &terrain_see_costs )
{
    if( range_ms < 0 ) {
        return true;
    }
    if( distance_ms < 0 || distance_ms > range_ms ) {
        return false;
    }
    long long remaining = range_ms - distance_ms;
    for( const int cost : terrain_see_costs ) {
        if( cost < 0 ) {
            return false;
        }
        remaining -= static_cast<long long>( cost ) * ( 2 * SEEX );
        if( remaining < 0 ) {
            return false;
        }
    }
    return true;
}

detection detect( const route &path )
{
    detection result;
    if( !path.source_exposed || path.brightness_range_omt <= 0 || path.distance_omt < 0 ||
        path.distance_omt > path.brightness_range_omt ||
        ( path.vertical_offset != 0 && !path.vertical_sightline ) ||
        !within_exact_budget( path.brightness_range_ms, path.distance_ms, path.terrain_see_costs ) ) {
        return result;
    }
    int remaining = path.brightness_range_omt - path.distance_omt;
    for( const int see_cost : path.terrain_see_costs ) {
        if( see_cost < 0 ) {
            return result;
        }
        remaining -= see_cost;
        if( remaining < 0 ) {
            return result;
        }
    }
    result.visible = true;
    result.remaining_brightness = remaining;
    return result;
}

bool turn_sample_gate::begin_advancing_turn( const int turn, const bool advancing )
{
    if( !advancing || turn < 0 || turn == last_sampled_turn ) {
        return false;
    }
    // A load/debug time rewind starts a distinct simulation timeline.  It
    // does not fabricate an observation; the next advancing turn may sample.
    last_sampled_turn = turn;
    return true;
}
}
