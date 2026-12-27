#include "projectile_obstacle.h"

#include <algorithm>

#include "creature.h"
#include "line.h"
#include "map.h"
#include "mapdata.h"
#include "vpart_position.h"

// The sight profile and the physical profile use the same height units. A ledge
// and a barricade obscure overlapping parts of that profile, not two targets.
double projectile_exposure::exposed_fraction() const
{
    return profile > 0 ? 1.0 - static_cast<double>( std::max( covered, ledge_cover ) ) / profile : 1.0;
}

static void find_ledge( const map &here, const tripoint_bub_ms &source,
                        const std::vector<tripoint_bub_ms> &path, size_t index,
                        const Creature *shooter, projectile_exposure &result )
{
    const tripoint_bub_ms &target = path[index];
    const bool uphill = source.z() < target.z();
    const int high = std::max( source.z(), target.z() );
    // As in ledge_coverage, look from low to high. Use the already chosen
    // horizontal offsets, including a dispersed pellet's actual approach.
    const size_t steps = path.front() == source ? index : index + 1;
    for( size_t i = 1; i <= steps; ++i ) {
        const size_t offset = uphill ? steps - i : i;
        const tripoint_bub_ms &p = offset == steps ? source : path[index - offset];
        if( p.xy() == ( uphill ? source : target ).xy() ) {
            continue;
        }
        const tripoint_bub_ms edge( p.xy(), high );
        if( !here.inbounds( edge ) ) {
            result.kind = projectile_exposure::obstacle::unknown;
            return;
        }
        if( here.dont_draw_lower_floor( edge ) ) {
            const float eye = ( shooter ? here.eye_level( *shooter, false ) : 1.0f ) +
                              here.furn( source )->coverage * 0.01f;
            result.ledge = edge;
            result.ledge_offset = offset;
            result.ledge_cover = std::min( result.profile,
                                           here.ledge_coverage_at( source, target, edge, eye ) );
            return;
        }
    }
}

// bash_ter_furn changes furniture first. Some panes and doors have another
// impassable stage even after a successful hit. A null terrain replacement
// lets the map choose the underlying ground.
static bool break_can_open_tile( const map &here, const tripoint_bub_ms &p )
{
    const furn_t &furn = here.furn( p ).obj();
    const ter_t &ter = here.ter( p ).obj();
    if( furn.id && furn.bash ) {
        return ter.movecost > 0 && furn.bash->furn_set->movecost >= 0;
    }
    return furn.movecost >= 0 && ter.bash &&
           ( !ter.bash->ter_set || ter.bash->ter_set->movecost > 0 );
}

projectile_exposure projectile_exposure_at( const map &here, const tripoint_bub_ms &source,
        const Creature &body, const std::vector<tripoint_bub_ms> &path, size_t index,
        const Creature *shooter, bool can_penetrate )
{
    projectile_exposure result;
    if( index >= path.size() || !here.inbounds( source ) || !here.inbounds( path[index] ) ||
        source == path[index] ) {
        return result;
    }
    const tripoint_bub_ms &target = path[index];
    const tripoint_bub_ms &edge = index == 0 ? source : path[index - 1];
    if( !here.inbounds( edge ) || square_dist( edge, target ) != 1 ) {
        return result;
    }
    result.approach = edge;
    result.kind = projectile_exposure::obstacle::clear;
    result.profile = body.cover_profile();
    if( source.z() != target.z() ) {
        find_ledge( here, source, path, index, shooter, result );
    }
    if( edge == source || result.kind == projectile_exposure::obstacle::unknown ) {
        return result;
    }

    // Mirror native traversal precedence. Sight coverage alone (e.g. tall
    // grass or an open vehicle door) is not evidence of solid material.
    const bool impassable = here.impassable( edge );
    const optional_vpart_position vp = here.veh_at( edge );
    // map::shoot resolves the material before ballistics tests passability.
    // A slow shot may open the tile and retain enough impact to continue.
    if( const map_data_common_t *material = vp ? nullptr : projectile_obstacle( here, edge ) ) {
        result.kind = projectile_exposure::obstacle::shoot;
        result.material = material;
        result.requires_break = !can_penetrate && impassable;
        if( result.requires_break && !break_can_open_tile( here, edge ) ) {
            result.covered = result.profile;
        }
    } else if( !can_penetrate && impassable ) {
        result.kind = projectile_exposure::obstacle::solid;
        result.covered = result.profile;
    } else if( vp ) {
        if( vp->obstacle_at_part() ) {
            result.kind = projectile_exposure::obstacle::vehicle;
            result.covered = std::min( result.profile, here.coverage( edge ) );
        }
    } else if( impassable && !here.is_transparent( edge ) ) {
        result.kind = projectile_exposure::obstacle::solid;
        result.covered = result.profile;
    } else if( edge.z() == target.z() ) {
        const furn_id &furn = here.furn( edge );
        const map_data_common_t &tile = furn ? static_cast<const map_data_common_t &>( furn.obj() ) :
                                        here.ter( edge ).obj();
        // Require a physical rest or climbable barrier with a damage owner.
        // Do not turn generic concealment or an open gate into a shield.
        if( tile.coverage > 0 && !tile.has_flag( ter_furn_flag::TFLAG_FLAT ) &&
            !tile.has_flag( ter_furn_flag::TFLAG_HIDE_PLACE ) &&
            ( tile.has_flag( ter_furn_flag::TFLAG_MOUNTABLE ) ||
              ( impassable && tile.has_flag( ter_furn_flag::TFLAG_CLIMBABLE ) ) ) &&
            ( furn ? here.is_bashable_furn( edge ) : here.is_bashable_ter( edge ) ) &&
            here.can_use_adjacent_cover( target ) ) {
            result.kind = projectile_exposure::obstacle::barrier;
            result.material = &tile;
            result.covered = std::min( result.profile, tile.coverage );
        }
    }
    return result;
}
