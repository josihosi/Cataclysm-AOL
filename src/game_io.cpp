/**
* game-scale core saving/loading only.
* See savegame.cpp for game component IO
*/

#include "game.h"

#include "llm_prompt_sections.h"
#include "radio_memory.h"
#include "npc_promises.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <functional>
#include <iostream>
#include <iterator>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <ratio>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "achievement.h"
#include "auto_note.h"
#include "auto_pickup.h"
#include "avatar.h"
#include "do_turn.h"
#include "bandit_live_world.h"
#include "bandit_live_world_probe.h"
#include "cached_options.h"
#include "calendar.h"
#include "cata_path.h"
#include "cata_scope_helpers.h"
#include "cata_utility.h"
#include "cata_variant.h"
#include "catacharset.h"
#include "character.h"
#include "character_id.h"
#include "char_validity_check.h"
#include "clzones.h"
#include "coordinates.h"
#include "debug.h"
#include "dependency_tree.h"
#include "diary.h"
#include "effect_on_condition.h"
#include "enums.h"
#include "event.h"
#include "event_bus.h"
#include "effect.h"
#include "filesystem.h"
#include "flexbuffer_json.h"
#include "gamemode.h"
#include "get_version.h"
#include "hash_utils.h"
#include "init.h"
#include "input.h"
#include "item.h"
#include "json.h"
#include "loading_ui.h"
#include "magic_enchantment.h"
#include "main_menu.h"
#include "map.h"
#include "mapbuffer.h"
#include "npc.h"
#include "memorial_logger.h"
#include "messages.h"
#include "mod_manager.h"
#include "options.h"
#include "output.h"
#include "semantic_surface.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "perf.h"
#include "pimpl.h"
#include "popup.h"
#include "safemode_ui.h"
#include "save_continuity.h"
#if defined(TILES)
#include "sdltiles.h"
#endif
#include "stats_tracker.h"
#include "string_formatter.h"
#include "translations.h"
#include "type_id.h"
#include "ui_manager.h"
#include "uistate.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "worldfactory.h"
#include "zzip.h"

#if defined(_WIN32)
#if 1 // HACK: Hack to prevent reordering of #include "platform_win.h" by IWYU
#   include "platform_win.h"
#endif
#   include <tchar.h>
#endif

static const dimension_id dimension_world_default( "default" );

namespace
{

// Validate the actual save owners, not a lease inferred from the world state.
// Abstract resumes carry exact physical exit snapshots; local movement carries
// current identity/epoch/cursor leases on every copy instead.
bool crossing_actor_copies_match( const bandit_live_world::site_record &site )
{
    const auto *outing = site.active_external_outing();
    if( outing == nullptr || !bandit_live_world::current_external_simulation_cursor( site ) ||
        !bandit_live_world::crossing_receipt_has_current_owner( *outing ) ) {
        return false;
    }
    for( const character_id id : outing->member_ids ) {
        if( outing->member_is_resolved( id ) ) {
            continue;
        }
        const auto actor = overmap_buffer.find_npc( id );
        const auto persistent = overmap_buffer.get_overmap_npcs();
        if( std::count_if( persistent.begin(), persistent.end(), [id]( const auto & copy ) {
        return copy && copy->getID() == id;
        } ) != 1 ) {
            return false;
        }
        if( !actor || actor->is_dead() ||
            bandit_live_world::active_operation_duty_site_for(
                overmap_buffer.global_state.bandit_live_world, id ) != &site ) {
            return false;
        }
        const auto &admitted = outing->structural_admission.staged;
        const bool staged = std::any_of( admitted.begin(), admitted.end(),
        [id]( const auto &member ) {
            return member.npc_id == id;
        } );
        for( const npc *copy : bandit_live_world_projection_lease_copies( *actor ) ) {
            const auto &lease = copy->get_bandit_live_world_projection_lease();
            if( copy->getID() != id || copy->is_dead() || copy->pos_abs() != actor->pos_abs() ||
                copy->hp_percentage() != actor->hp_percentage() ) {
                return false;
            }
            if( outing->owner == bandit_live_world::simulation_owner::local ) {
                if( !lease.present || lease.site_id != site.site_id ||
                    lease.activity_id != outing->activity_id || lease.owner != "local" ||
                    lease.generation != outing->generation || lease.handoff_epoch != outing->handoff_epoch ||
                    lease.last_advanced_minutes != outing->last_advanced_minutes ) {
                    return false;
                }
            } else if( staged ) {
                if( !lease.present || lease.site_id != site.site_id || lease.owner != "admission" ||
                    !bandit_live_world::structural_admission_lease_matches(
                        site, id, lease.activity_id, lease.generation, lease.handoff_epoch,
                        lease.last_advanced_minutes ) ) {
                    return false;
                }
            } else if( lease.present ) {
                return false;
            }
        }
        if( outing->owner == bandit_live_world::simulation_owner::abstract &&
            outing->local_handoff.is_abstract_resume() && !staged ) {
            const auto &members = outing->local_handoff.members;
            const auto snapshot = std::find_if( members.begin(), members.end(),
            [id]( const auto & member ) {
                return member.npc_id == id;
            } );
            if( snapshot == members.end() || snapshot->dead ||
                snapshot->exit_position != actor->pos_abs() ||
                snapshot->hp_percent != actor->hp_percentage() ) {
                return false;
            }
        }
    }
    return true;
}

// The admission record locates the persistent body on reload.  Capture the
// actual position after native movement; the NPC remains its position owner.
void refresh_structural_admission_save_locations()
{
    auto &world = overmap_buffer.global_state.bandit_live_world;
    if( std::none_of( world.sites.begin(), world.sites.end(), []( const auto &site ) {
        const auto *outing = site.active_external_outing();
        return outing && !outing->structural_admission.staged.empty();
    } ) ) {
        return;
    }
    const auto persistent = overmap_buffer.get_overmap_npcs();
    std::vector<std::pair<bandit_live_world::structural_admission_member *, tripoint_abs_ms>> updates;
    for( auto &site : world.sites ) {
        auto *outing = site.active_external_outing();
        if( outing == nullptr || !outing->structural_admission.is_active() ) {
            continue;
        }
        for( auto &staged : outing->structural_admission.staged ) {
            const auto actor = overmap_buffer.find_npc( staged.npc_id );
            if( !actor || actor->is_dead() || actor->pos_abs().is_invalid() ||
                bandit_live_world::active_operation_duty_site_for( world, staged.npc_id ) != &site ||
                std::count_if( persistent.begin(), persistent.end(), [&]( const auto &copy ) {
                    return copy && copy->getID() == staged.npc_id;
                } ) != 1 ) {
                throw std::runtime_error( "structural admission save has no unique living body" );
            }
            for( const npc *copy : bandit_live_world_projection_lease_copies( *actor ) ) {
                const auto &lease = copy->get_bandit_live_world_projection_lease();
                if( copy->is_dead() || copy->pos_abs() != actor->pos_abs() ||
                    copy->hp_percentage() != actor->hp_percentage() || !lease.present ||
                    lease.owner != "admission" || lease.site_id != site.site_id ||
                    !bandit_live_world::structural_admission_lease_matches(
                        site, staged.npc_id, lease.activity_id, lease.generation,
                        lease.handoff_epoch, lease.last_advanced_minutes ) ) {
                    throw std::runtime_error( "structural admission save has incompatible body copies" );
                }
            }
            updates.emplace_back( &staged, actor->pos_abs() );
        }
    }
    for( const auto &update : updates ) {
        update.first->holding_position = update.second;
    }
}

bandit_live_world::local_projection_reconciliation_result
reconcile_loaded_bandit_live_world_projections()
{
    // A saved Local pair can be outside the avatar's newly loaded overmaps.
    // Resolve only existing overmaps named by its bounded, authenticated
    // handoff before collecting claims; absence still fails reconciliation.
    std::set<point_abs_om> handoff_overmaps;
    for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        const auto *outing = site.active_external_outing();
        if( outing != nullptr && outing->structural_admission.is_active() &&
            bandit_live_world::current_external_simulation_cursor( site ) ) {
            for( const auto &member : outing->structural_admission.staged ) {
                if( !member.holding_position.is_invalid() ) {
                    handoff_overmaps.insert( project_to<coords::om>( member.holding_position.xy() ) );
                }
            }
        }
        if( outing == nullptr || outing->kind != bandit_live_world::outing_kind::structural_sortie ||
            outing->owner != bandit_live_world::simulation_owner::local ||
            !outing->local_handoff.is_active() ||
            !site.roster().valid || !bandit_live_world::current_external_simulation_cursor( site ) ) {
            continue;
        }
        for( const auto &member : outing->local_handoff.members ) {
            if( member.dead || std::find( outing->member_ids.begin(), outing->member_ids.end(),
                                         member.npc_id ) == outing->member_ids.end() ) {
                continue;
            }
            for( const tripoint_abs_ms &position : { member.prior_position, member.entry_position,
                                                     member.staging_position, member.exit_position } ) {
                if( !position.is_invalid() ) {
                    handoff_overmaps.insert( project_to<coords::om>( position.xy() ) );
                }
            }
        }
    }
    for( const point_abs_om &position : handoff_overmaps ) {
        overmap_buffer.get_existing( position );
    }
    std::map<character_id, std::vector<const npc *>> copies;
    const auto collect_copy = [&copies]( const npc & member ) {
        auto &group = copies[member.getID()];
        if( std::find( group.begin(), group.end(), &member ) == group.end() ) {
            group.push_back( &member );
        }
    };
    for( const shared_ptr_fast<npc> &member : overmap_buffer.get_overmap_npcs() ) {
        if( member ) {
            collect_copy( *member );
        }
    }
    const auto active = g->all_npcs();
    for( const auto &reference : active.items ) {
        if( const auto member = reference.lock() ) {
            collect_copy( *member );
        }
    }
    const auto read_claim = []( const npc & member ) {
        const auto &lease =
            member.get_bandit_live_world_projection_lease();
        return bandit_live_world::local_projection_claim { member.getID(), lease.site_id,
                lease.activity_id, lease.owner, lease.generation, lease.handoff_epoch,
                lease.last_advanced_minutes, member.pos_abs(), !member.is_active(), true,
                !member.is_dead() };
    };
    std::vector<bandit_live_world::local_projection_claim> claims;
    for( const auto &entry : copies ) {
        const auto &group = entry.second;
        if( std::none_of( group.begin(), group.end(), []( const npc * member ) {
        return member->get_bandit_live_world_projection_lease().present;
        } ) ) {
            continue;
        }
        auto claim = read_claim( *group.front() );
        // A living local projection must have its persistent save owner, even
        // when a distinct loaded copy also claims the identity.
        bool coherent = group.size() <= 2 && overmap_buffer.find_npc( entry.first );
        for( const npc *member : group ) {
            const auto copy = read_claim( *member );
            coherent &= member->get_bandit_live_world_projection_lease().present &&
                        claim.site_id == copy.site_id && claim.activity_id == copy.activity_id &&
                        claim.owner == copy.owner && claim.generation == copy.generation &&
                        claim.handoff_epoch == copy.handoff_epoch &&
                        claim.last_advanced_minutes == copy.last_advanced_minutes &&
                        claim.physical_position == copy.physical_position;
            claim.all_copies_unloaded &= copy.all_copies_unloaded;
            claim.all_copies_alive &= copy.all_copies_alive;
        }
        if( coherent ) {
            claims.push_back( claim );
        } else {
            // Keep both raw identities.  The operation reconciler rejects the
            // complete implicated owner, while independent sites still reconcile.
            for( const npc *member : group ) {
                claims.push_back( read_claim( *member ) );
            }
            if( group.size() == 1 ) {
                claims.push_back( claim );
            }
        }
    }
    std::vector<character_id> retired_old_leases;
    std::vector<character_id> refreshed_local_leases;
    auto result = bandit_live_world::reconcile_loaded_local_projections(
                      overmap_buffer.global_state.bandit_live_world, claims,
                      &retired_old_leases, &refreshed_local_leases );
    // Output IDs belong only to fully validated, committed operations, even
    // when another operation failed.  Propagate those repairs to all save copies.
    for( const character_id id : refreshed_local_leases ) {
        const auto member = overmap_buffer.find_npc( id );
        if( !member ) {
            continue;
        }
        const auto &old = member->get_bandit_live_world_projection_lease();
        const auto *site = overmap_buffer.global_state.bandit_live_world.find_site( old.site_id );
        const auto *outing = site == nullptr ? nullptr : site->active_external_outing();
        if( outing != nullptr ) {
            sync_bandit_live_world_projection_lease_copies( *member, {
                true, site->site_id, outing->activity_id, "local", outing->generation,
                outing->handoff_epoch, outing->last_advanced_minutes
            } );
        }
    }
    // The acknowledged crossing owns the abstract pair now.  Retire the
    // attested old lease from both save owners so a second load is quiet.
    for( const character_id id : retired_old_leases ) {
        if( const shared_ptr_fast<npc> member = overmap_buffer.find_npc( id ) ) {
            sync_bandit_live_world_projection_lease_copies(
                *member, bandit_live_world_projection_lease() );
        }
    }
    for( auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        auto *outing = site.active_external_outing();
        if( outing == nullptr || !outing->crossing.persistence_acknowledged ||
            outing->owner != bandit_live_world::simulation_owner::abstract ||
            !outing->local_handoff.is_abstract_resume() ) {
            continue;
        }
        // Resolve the persisted containing overmap even when it is beyond the
        // new reality bubble. This loads the NPC's existing save, not a body.
        for( const auto &member : outing->local_handoff.members ) {
            if( !member.dead ) {
                overmap_buffer.get( project_to<coords::om>( member.exit_position.xy() ) );
            }
        }
        if( !crossing_actor_copies_match( site ) ) {
            outing->local_projection_reconciliation_rejected = true;
            result = bandit_live_world::local_projection_reconciliation_result::rejected;
        }
    }
    return result;
}

} // namespace

void game::validate_bandit_crossing_save() const
{
    for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        const auto *outing = site.active_external_outing();
        const bool persists_current_abstract_snapshot = outing != nullptr &&
                outing->crossing.persistence_acknowledged &&
                outing->owner == bandit_live_world::simulation_owner::abstract &&
                outing->local_handoff.is_abstract_resume();
        if( outing != nullptr && ( outing->crossing.pending() || persists_current_abstract_snapshot ) &&
            !crossing_actor_copies_match( site ) ) {
            throw std::runtime_error( "crossing save has incompatible actor or operation copies" );
        }
    }
}

static const mod_id MOD_INFORMATION_dda( "dda" );

#define dbg(x) DebugLog((x),D_GAME) << __FILE__ << ":" << __LINE__ << ": "

// Load everything that will not depend on any mods
void game::load_static_data()
{
    // UI stuff, not mod-specific per definition
    inp_mngr.init();            // Load input config JSON
    // Init mappings for loading the json stuff
    DynamicDataLoader::get_instance();
    fullscreen = false;
    was_fullscreen = false;
    show_panel_adm = false;

    // These functions do not load stuff from json.
    // The content they load/initialize is hardcoded into the program.
    // Therefore they can be loaded here.
    // If this changes (if they load data from json), they have to
    // be moved to game::load_mod or game::load_core_data

    get_auto_pickup().load_global();
    get_auto_notes_settings().load( false );
    get_safemode().load_global();
}

bool game::check_mod_data( const std::vector<mod_id> &opts )
{
    dependency_tree &tree = world_generator->get_mod_manager().get_tree();

    // deduplicated list of mods to check
    std::set<mod_id> check( opts.begin(), opts.end() );

    // if no specific mods specified check all non-obsolete mods
    if( check.empty() ) {
        for( const mod_id &e : world_generator->get_mod_manager().all_mods() ) {
            if( !e->obsolete ) {
                check.emplace( e );
            }
        }
    }

    if( check.empty() ) {
        world_generator->set_active_world( nullptr );
        world_generator->init();
        const std::vector<mod_id> mods_empty;
        WORLD *test_world = world_generator->make_new_world( mods_empty );
        world_generator->set_active_world( test_world );

        // if no loadable mods then test core data only
        try {
            load_core_data();
            DynamicDataLoader::get_instance().finalize_loaded_data();
        } catch( const std::exception &err ) {
            std::cerr << "Error loading data from json: " << err.what() << std::endl;
        }

        std::string world_name = world_generator->active_world->world_name;
        world_generator->delete_world( world_name, true );

        MAPBUFFER.clear();
        overmap_buffer.clear();
    }

    for( const auto &e : check ) {
        world_generator->set_active_world( nullptr );
        world_generator->init();
        const std::vector<mod_id> mods_empty;
        WORLD *test_world = world_generator->make_new_world( mods_empty );
        world_generator->set_active_world( test_world );

        if( !e.is_valid() ) {
            std::cerr << "Unknown mod: " << e.str() << std::endl;
            return false;
        }

        const MOD_INFORMATION &mod = *e;

        if( !tree.is_available( mod.ident ) ) {
            std::cerr << "Missing dependencies: " << mod.name() << "\n"
                      << tree.get_node( mod.ident )->s_errors() << std::endl;
            return false;
        }

        std::cout << "Checking mod " << mod.name() << " [" << mod.ident.str() << "]" << std::endl;

        try {
            load_core_data();

            // Load any dependencies and de-duplicate them
            std::vector<mod_id> dep_vector = tree.get_dependencies_of_X_as_strings( mod.ident );
            std::set<mod_id> dep_set( dep_vector.begin(), dep_vector.end() );
            for( const auto &dep : dep_set ) {
                load_data_from_dir( dep->path, dep->ident.str() );
            }

            // Load mod itself
            load_data_from_dir( mod.path, mod.ident.str() );
            DynamicDataLoader::get_instance().finalize_loaded_data();
        } catch( const std::exception &err ) {
            std::cerr << "Error loading data: " << err.what() << std::endl;
        }

        std::string world_name = world_generator->active_world->world_name;
        world_generator->delete_world( world_name, true );

        MAPBUFFER.clear();
        overmap_buffer.clear();
    }
    return true;
}

bool game::is_core_data_loaded() const
{
    return DynamicDataLoader::get_instance().is_data_finalized();
}

void game::load_core_data()
{
    // core data can be loaded only once and must be first
    // anyway.
    DynamicDataLoader::get_instance().unload_data();

    load_data_from_dir( PATH_INFO::jsondir(), "core" );
}

void game::load_data_from_dir( const cata_path &path, const std::string &src )
{
    DynamicDataLoader::get_instance().load_data_from_path( path, src );
}

void game::load_mod_data_from_dir( const cata_path &path, const std::string &src )
{
    DynamicDataLoader::get_instance().load_mod_data_from_path( path, src );
}
void game::load_mod_interaction_data_from_dir( const cata_path &path, const std::string &src )
{
    DynamicDataLoader::get_instance().load_mod_interaction_files_from_path( path, src );
}

void game::load_map( const tripoint_abs_sm &pos_sm,
                     const bool pump_events )
{
    map &here = get_map();

    here.load( pos_sm, true, pump_events );
}

bool game::move_save_to_graveyard()
{
    try {
        save_continuity::archive_retirement( PATH_INFO::world_base_save_path().get_unrelative_path() );
        return true;
    } catch( const std::exception &error ) {
        last_save_result_ = "failed_character_archive_or_exclusion";
        popup( _( "Character retirement failed. The living save will not be restored. %s" ), error.what() );
        return false;
    }
}

bool game::can_load_world_after_retirement( const std::string &world ) const
{
    // This also handles inability to persist the initial refusal marker while
    // the process still owns the actual death. It is not crash durability.
    const auto failed = incomplete_retirement_worlds_.find( world );
    if( failed == incomplete_retirement_worlds_.end() ) {
        return true;
    }
    if( failed->second.empty() || !world_generator->has_world( world ) ) {
        return false; // Unavailable identity cannot discharge the refusal.
    }
    const std::string &current = world_generator->get_world( world )->timestamp;
    // Intentional deletion and a new world's ordinary creation are a new
    // identity, even if its displayed name is reused. Durable pending metadata
    // is still checked independently by prepare_load.
    return !current.empty() && current != failed->second;
}

bool game::admit_world( const std::string &world, bool &restored )
{
    // World registry refresh invalidates callers' WORLD/name references.
    const std::string selected_world = world;
    restored = false;
    if( !world_generator->has_world( selected_world ) ) {
        return false;
    }
    if( !can_load_world_after_retirement( selected_world ) ) {
        popup( _( "Death retirement did not complete. Entering this world was canceled; a living fallback will not be restored." ) );
        return false;
    }
    if( !save_continuity::prepare_load( world_generator->get_world(
                                            selected_world )->folder_path().get_unrelative_path(),
                                        restored ) ) {
        return false;
    }
    if( restored ) {
        MAPBUFFER.clear();
        overmap_buffer.clear();
        world_generator->set_active_world( nullptr );
        world_generator->init();
    }
    return world_generator->has_world( selected_world );
}

void game::await_retirement_protection()
{
    if( !world_generator->active_world ) {
        return;
    }
    const std::string world = world_generator->active_world->world_name;
    if( can_load_world_after_retirement( world ) ) {
        return;
    }
    const auto path = world_generator->active_world->folder_path().get_unrelative_path();
    std::optional<semantic_surface_manager_session> session;
    if( active_semantic_surface_manager() == nullptr && openclaw_harness_semantic_session_active() ) {
        session.emplace( openclaw_harness_semantic_surface_manager() );
    }
    while( !save_continuity::retirement_refusal_persisted( path ) ) {
        if( query_yn(
                _( "Death retirement failed and no durable refusal could be written. Closing now could restore this character's living save. Resolve the storage failure, then retry retirement? No keeps this pending without advancing play." ) ) ) {
            turn_handler::cleanup_at_end();
            if( can_load_world_after_retirement( world ) ) {
                return; // Actual completed retirement, not refusal credit.
            }
        } else {
            popup( _( "Retry canceled. The unresolved retirement remains in memory; ordinary menu disposal and successful close are unavailable until refusal or retirement is persisted." ) );
        }
    }
    popup( _( "Death retirement is still incomplete (%s), but its refusal is persisted. Closing is now safe; no saved turn or retirement success was confirmed. The living fallback remains unavailable." ),
           last_save_result_ );
}

void game::load_master()
{
    llm_prompt::clear_previews();
    radio_memory::clear();
    npc_promises::clear();
    const cata_path datafile = PATH_INFO::world_base_save_path() / SAVE_MASTER;
    read_from_file_optional( datafile, [this, &datafile]( std::istream & is ) {
        unserialize_master( datafile, is );
    } );
}

bool game::load_dimension_data()
{
    const cata_path datafile = PATH_INFO::current_dimension_save_path() / SAVE_DIMENSION_DATA;
    // If dimension_data.gsav doesn't exist, return false
    return read_from_file_optional( datafile, [this, &datafile]( std::istream & is ) {
        unserialize_dimension_data( datafile, is );
    } );
}

bool game::load( const std::string &world )
{
    // The caller may hold a registry-owned name; init replaces that storage.
    const std::string world_name = world;
    bool restored = false;
    if( !admit_world( world_name, restored ) ) {
        return false;
    }
    world_generator->init();
    WORLD *const wptr = world_generator->get_world( world_name );
    if( !wptr ) {
        return false;
    }
    if( wptr->world_saves.empty() ) {
        debugmsg( "world '%s' contains no saves", world_name );
        return false;
    }

    try {
        world_generator->set_active_world( wptr );
        g->setup();
        if( !g->load( wptr->world_saves.front() ) ) {
            return false;
        }
    } catch( const std::exception &err ) {
        debugmsg( "cannot load world '%s': %s", world_name, err.what() );
        return false;
    }

    return true;
}

bool game::load( const save_t &name )
{
    const save_t selected_save = name;
    // Only the normal menu/public world loader owns admission and setup.
    // Refuse a changed boundary rather than asking a second recovery question
    // after setup has already consumed this world's options/mod definitions.
    if( !can_load_world_after_retirement( world_generator->active_world->world_name ) ||
        save_continuity::incomplete(
            world_generator->active_world->folder_path().get_unrelative_path() ) ) {
        return false;
    }
    if( !world_generator->active_world->save_exists( selected_save ) ) {
        return false;
    }
    map &here = get_map();
    last_save_result_ = "unattempted";
    last_confirmed_save_turn_.reset();

    const cata_path worldpath = PATH_INFO::world_base_save_path();
    const cata_path save_file_path = PATH_INFO::world_base_save_path() /
                                     ( selected_save.base_path() + SAVE_EXTENSION );

    bool abort = false;
    std::optional<int> loaded_character_turn;

    using named_entry = std::pair<std::string, std::function<void()>>;
    const std::vector<named_entry> entries = {{
            {
                _( "Master save" ), [&]()
                {
                    // Now load up the master game data; factions (and more?)
                    load_master();
                }
            },
            {
                _( "Dimension data" ), [&]()
                {
                    // Load up dimension specific data (ie; weather, overmapstate)
                    load_dimension_data();
                }
            },
            {
                _( "Character save" ), [&]()
                {
                    u = avatar();
                    u.set_save_id( selected_save.decoded_name() );

                    if( world_generator->active_world->has_compression_enabled() ) {
                        std::optional<zzip> z = zzip::load( ( save_file_path + zzip_suffix ).get_unrelative_path() );
                        abort = !z.has_value() ||
                        !read_from_zzip_optional( z.value(), save_file_path.get_unrelative_path().filename(),
                        [this]( std::string_view sv ) {
                            unserialize( std::string{ sv } );
                        } );
                    } else {
                        abort = !read_from_file(
                                    save_file_path,
                        [this, &save_file_path]( std::istream & is ) {
                            unserialize( is, save_file_path );
                        } );
                    }
                    if( !abort ) {
                        loaded_character_turn = to_turns<int>( calendar::turn - calendar::turn_zero );
                    }
                }
            },
            {
                _( "Map memory" ), [&]()
                {
                    u.load_map_memory();
                }
            },
            {
                _( "Diary" ), [&]()
                {
                    u.get_avatar_diary()->load();
                }
            },
            {
                _( "Memorial" ), [&]()
                {
                    const cata_path log_filename =
                    worldpath / ( selected_save.base_path() + SAVE_EXTENSION_LOG );
                    read_from_file_optional(
                        log_filename.get_unrelative_path(),
                    [this]( std::istream & is ) {
                        memorial().load( is );
                    } );
                }
            },
            {
                _( "Finalizing" ), [&]()
                {

#if defined(__ANDROID__)
                    const cata_path shortcuts_filename =
                    worldpath / ( selected_save.base_path() + SAVE_EXTENSION_SHORTCUTS );
                    if( file_exist( shortcuts_filename ) ) {
                        load_shortcuts( shortcuts_filename );
                    }
#endif

                    // Now that the player's worn items are updated, their sight limits need to be
                    // recalculated. (This would be cleaner if u.worn were private.)
                    u.recalc_sight_limits();

                    if( !gamemode ) {
                        gamemode = std::make_unique<special_game>();
                    }

                    mostseen = 0; // ...and mostseen is 0, we haven't seen any monsters yet.

                    init_autosave();
                    get_auto_pickup().load_character(); // Load character auto pickup rules
                    get_auto_notes_settings().load( true ); // Load character auto notes settings
                    get_safemode().load_character(); // Load character safemode rules
                    zone_manager::get_manager().load_zones(); // Load character world zones
                    read_from_file_optional_json(
                        PATH_INFO::world_base_save_path() / "uistate.json",
                    []( const JsonValue & jsin ) {
                        uistate.deserialize( jsin.get_object() );
                    } );
                    reload_npcs();
                    const bandit_live_world::local_projection_reconciliation_result
                    projection_reconciliation = reconcile_loaded_bandit_live_world_projections();
                    if( projection_reconciliation ==
                        bandit_live_world::local_projection_reconciliation_result::rejected ) {
                        DebugLog( D_ERROR, DC_ALL )
                                << "bandit_live_world rejected loaded local projection claims";
                    }
                    validate_npc_followers();
                    validate_mounted_npcs();
                    validate_camps();
                    validate_linked_vehicles();
                    update_map( u );
                    for( item *&e : u.inv_dump() ) {
                        e->set_owner( get_player_character() );
                    }
                    // legacy, needs to be here as we access the map.
                    if( !u.getID().is_valid() ) {
                        // player does not have a real id, so assign a new one,
                        u.setID( assign_npc_id() );
                        // The vehicle stores the IDs of the boarded players, so update it, too.
                        if( u.in_vehicle ) {
                            if( const std::optional<vpart_reference> vp = here.veh_at(
                                        u.pos_bub() ).part_with_feature( "BOARDABLE", true ) ) {
                                vp->part().passenger_id = u.getID();
                            }
                        }
                    }

                    // populate calendar caches now, after active world is set, but before we do
                    // anything else, to ensure they pick up the correct value from the save's
                    // worldoptions
                    calendar::set_eternal_season( ::get_option<bool>( "ETERNAL_SEASON" ) );
                    calendar::set_season_length( ::get_option<int>( "SEASON_LENGTH" ) );

                    calendar::set_eternal_night(
                        ::get_option<std::string>( "ETERNAL_TIME_OF_DAY" ) == "night" );
                    calendar::set_eternal_day(
                        ::get_option<std::string>( "ETERNAL_TIME_OF_DAY" ) == "day" );

                    u.reset();
                    u.recalculate_enchantment_cache();
                    u.enchantment_cache->activate_passive( u );
                    events().send<event_type::game_load>( getVersionString() );
                    time_of_last_load = std::chrono::steady_clock::now();
                    time_played_at_last_load = std::chrono::seconds( 0 );
                    std::optional<event_multiset::summaries_type::value_type> last_save =
                        stats().get_events( event_type::game_save ).last();
                    if( last_save ) {
                        auto time_played_it = last_save->first.find( "total_time_played" );
                        if( time_played_it != last_save->first.end() &&
                            time_played_it->second.type() == cata_variant_type::chrono_seconds ) {
                            time_played_at_last_load =
                                time_played_it->second.get<std::chrono::seconds>();
                        }
                    }

                    effect_on_conditions::load_existing_character( u );
                    // recalculate light level for correctly resuming crafting and disassembly
                    here.build_map_cache( here.get_abs_sub().z() );
                    DebugLog( D_INFO, DC_ALL ) << "game::load: Finalizing end";
                    set_zoom( uistate.tileset_zoom );
                    set_overmap_zoom( uistate.overmap_tileset_zoom );
#if defined(TILES)
                    // Ensure tileset display is synced with loaded zoom level
                    rescale_tileset( uistate.tileset_zoom );
                    if( overmap_tilecontext ) {
                        overmap_tilecontext->set_draw_scale( uistate.overmap_tileset_zoom );
                    }
#endif

                }
            },
        }
    };

    for( const named_entry &e : entries ) {
        loading_ui::show( _( "Loading the save…" ), e.first );
        e.second();
        if( abort ) {
            loading_ui::done();
            return false;
        }
    }

    loading_ui::done();
    // The character save just loaded supplies the last turn known to be on disk.
    // Later simulation can advance without another counted player action.
    last_confirmed_save_turn_ = loaded_character_turn;
    return true;
}

void game::load_world_modfiles()
{
    auto &mods = world_generator->active_world->active_mod_order;

    // remove any duplicates whilst preserving order (fixes #19385)
    std::set<mod_id> found;
    mods.erase( std::remove_if( mods.begin(), mods.end(), [&found]( const mod_id & e ) {
        if( found.count( e ) ) {
            return true;
        } else {
            found.insert( e );
            return false;
        }
    } ), mods.end() );

    // require at least one core mod (saves before version 6 may implicitly require dda pack)
    if( std::none_of( mods.begin(), mods.end(), []( const mod_id & e ) {
    return e->core;
} ) ) {
        mods.insert( mods.begin(), MOD_INFORMATION_dda );
    }

    // this code does not care about mod dependencies,
    // it assumes that those dependencies are static and
    // are resolved during the creation of the world.
    // That means world->active_mod_order contains a list
    // of mods in the correct order.
    load_packs( _( "Loading files" ), mods );

    // Load additional mods from that world-specific folder
    load_mod_data_from_dir( PATH_INFO::world_base_save_path() / "mods", "custom" );
    load_mod_interaction_data_from_dir( PATH_INFO::world_base_save_path() / "mods" /
                                        "mod_interactions", "custom" );

    DynamicDataLoader::get_instance().finalize_loaded_data();
}

void game::load_packs( const std::string &msg, const std::vector<mod_id> &packs )
{
    for( const auto &mod : packs ) {
        // Suppress missing mods the player chose to leave in the modlist
        if( !mod.is_valid() ) {
            continue;
        }
        loading_ui::show( msg, mod->name() );
        restore_on_out_of_scope restore_check_plural( check_plural );
        if( mod.str() == "test_data" ) {
            check_plural = check_plural_t::none;
        }
        cata_timer pack_timer( string_format( "%s pack load time:", mod->name() ) );
        load_mod_data_from_dir( mod->path, mod.str() );
    }
    cata_timer::print_stats();

    for( const auto &mod : packs ) {
        if( !mod.is_valid() ) {
            continue;
        }
        loading_ui::show( msg, mod->name() );
        load_mod_interaction_data_from_dir( mod->path / "mod_interactions", mod.str() );
    }
}

//Saves all factions and missions and npcs.
bool game::save_factions_missions_npcs()
{
    cata_path masterfile = PATH_INFO::world_base_save_path() / SAVE_MASTER;
    return write_to_file( masterfile, [&]( std::ostream & fout ) {
        serialize_master( fout );
    }, _( "factions data" ) );
}
//Saves per-dimension data like Weather and overmapbuffer state
bool game::save_dimension_data()
{
    cata_path data_file = PATH_INFO::current_dimension_save_path() / SAVE_DIMENSION_DATA;
    return write_to_file( data_file, [&]( std::ostream & fout ) {
        save_continuity::begin_write( PATH_INFO::world_base_save_path().get_unrelative_path() );
        serialize_dimension_data( fout );
    }, _( "dimension data" ) );
}
bool game::save_maps()
{
    map &here = get_map();

    try {
        save_continuity::begin_write( PATH_INFO::world_base_save_path().get_unrelative_path() );
        here.save();
        overmap_buffer.save(); // can throw
        MAPBUFFER.save(); // can throw
        return true;
    } catch( const std::exception &err ) {
        popup( _( "Failed to save the maps: %s" ), err.what() );
        return false;
    }
}

bool game::save_player_data()
{
    const cata_path playerfile = PATH_INFO::player_base_save_path();

    bool saved_data;
    if( world_generator->active_world->has_compression_enabled() ) {
        std::stringstream save;
        serialize_json( save );
        std::filesystem::path save_path = ( playerfile + SAVE_EXTENSION +
                                            zzip_suffix ).get_unrelative_path();
        std::filesystem::path tmp_path = save_path;
        tmp_path.concat( ".tmp" ); // NOLINT(cata-u8-path)
        std::optional<zzip> z = zzip::load( save_path );
        if( !z ) {
            throw std::runtime_error( "Unable to open compressed player save" );
        }
        saved_data = z->add_file( ( playerfile + SAVE_EXTENSION ).get_unrelative_path().filename(),
                                  save.str() );
        if( saved_data && z->compact_to( tmp_path, 2.0 ) ) {
            z.reset();
            saved_data = rename_file( tmp_path, save_path );
        }
    } else {
        saved_data = write_to_file( playerfile + SAVE_EXTENSION, [&]( std::ostream & fout ) {
            serialize_json( fout );
        }, _( "player data" ) );
    }
    const bool saved_map_memory = u.save_map_memory();
    const bool saved_log = write_to_file( playerfile + SAVE_EXTENSION_LOG, [&](
    std::ostream & fout ) {
        memorial().save( fout );
    }, _( "player memorial" ) );
#if defined(__ANDROID__)
    const bool saved_shortcuts = write_to_file( playerfile + SAVE_EXTENSION_SHORTCUTS, [&](
    std::ostream & fout ) {
        save_shortcuts( fout );
    }, _( "quick shortcuts" ) );
#endif
    const bool saved_diary = u.get_avatar_diary()->store();
    return saved_data && saved_map_memory && saved_log && saved_diary
#if defined(__ANDROID__)
           && saved_shortcuts
#endif
           ;
}

bool game::save_achievements()
{
    const std::string &achievement_dir = PATH_INFO::achievementdir();

    //Check if achievement dir exists
    if( !assure_dir_exist( achievement_dir ) ) {
        dbg( D_ERROR ) << "game:save_achievements: Unable to make achievement directory.";
        debugmsg( "Could not make '%s' directory", achievement_dir );
        return false;
    }

    // This sets the maximum length for the filename
    constexpr size_t suffix_len = 24 + 1;
    constexpr size_t max_name_len = FILENAME_MAX - suffix_len;

    const size_t name_len = u.name.size();
    // Here -1 leaves space for the ~
    const size_t truncated_name_len = ( name_len >= max_name_len ) ? ( max_name_len - 1 ) : name_len;

    std::ostringstream achievement_file_path;

    achievement_file_path << achievement_dir;

    if( get_options().has_option( "ENCODING_CONV" ) && !get_option<bool>( "ENCODING_CONV" ) ) {
        // Use the default locale to replace non-printable characters with _ in the player name.
        std::locale locale{ "C" };
        std::replace_copy_if( std::begin( u.name ), std::begin( u.name ) + truncated_name_len,
                              std::ostream_iterator<char>( achievement_file_path ),
        [&]( const char c ) {
            return !std::isgraph( c, locale ) || !is_char_allowed( c );
        }, '_' );
    } else {
        std::replace_copy_if( std::begin( u.name ), std::end( u.name ),
                              std::ostream_iterator<char>( achievement_file_path ),
        [&]( const char c ) {
            return !is_char_allowed( c );
        }, '_' );
    }

    // Add a ~ if the player name was actually truncated.
    achievement_file_path << ( ( truncated_name_len != name_len ) ? "~-" : "-" );

    // Add world timestamp to distinguish characters from different worlds with the same name
    achievement_file_path << world_generator->active_world->timestamp << "-";

    const int character_id = get_player_character().getID().get_value();
    const std::string json_path_string = achievement_file_path.str() + std::to_string(
            character_id ) + ".json";

    return write_to_file( json_path_string, [&]( std::ostream & fout ) {
        get_achievements().write_json_achievements( fout, u.name );
    }, _( "player achievements" ) );

}

bool game::save_external_options_record()
{
    const cata_path externals = PATH_INFO::world_base_save_path() / PATH_INFO::external_options();
    const bool saved_externals = write_to_file( externals, [&]( std::ostream & fout ) {
        JsonOut jout( fout );
        fout << "# This is saved for debugging purposes only.  Nothing in this file is ever read by the game."
             << std::endl;

        fout << "# This includes the values of all options, including externals, at the exact time of saving.  The purpose of this is to store a record of the game state as it existed."
             << std::endl;

        fout << "# Externals 'forced on' by mods or user edits to data/core/external_options.json would not normally be visible in the save."
             << std::endl;

        jout.start_array();

        const options_manager::options_container &options = get_options().get_raw_options();

        for( const auto &elem : options ) {
            jout.start_object();

            jout.member( "info", elem.second.getTooltip() );
            jout.member( "default", elem.second.getDefaultText( false ) );
            jout.member( "name", elem.first );
            jout.member( "value", elem.second.getValue( true ) );

            jout.end_object();
        }

        jout.end_array();
    }, _( "external options record" ) );

    return saved_externals;
}

bool game::save()
{
    flush_native_slow_turn_receipts();
    if( save_is_dirty ) {
        last_save_result_ = "failed_dirty_state";
        popup( _( "The game is in an unsupported state after using debug tools and cannot be saved." ) );
        return false;
    }
    // Saving writes several files.  Until all succeed, an earlier confirmed
    // turn cannot safely describe the possibly partial state left on disk.
    last_confirmed_save_turn_.reset();
    last_save_result_ = "in_progress";
    std::chrono::seconds time_since_load =
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - time_of_last_load );
    std::chrono::seconds total_time_played = time_played_at_last_load + time_since_load;
    events().send<event_type::game_save>( time_since_load, total_time_played );
    try {
        if( !can_load_world_after_retirement( world_generator->active_world->world_name ) ) {
            throw std::runtime_error( "ordinary save cannot replace the process-owned incomplete retirement" );
        }
        save_continuity::require_ordinary_save( PATH_INFO::world_base_save_path().get_unrelative_path() );
        save_continuity::begin_write( PATH_INFO::world_base_save_path().get_unrelative_path() );
        refresh_structural_admission_save_locations();
        validate_bandit_crossing_save();
        const auto acknowledged_crossings =
            overmap_buffer.global_state.bandit_live_world.acknowledge_persisted_crossings();
        bool complete_published = false;
        on_out_of_scope restore_unpublished_acknowledgments( [&]() {
            if( !complete_published ) {
                overmap_buffer.global_state.bandit_live_world.rollback_persisted_crossings(
                    acknowledged_crossings );
            }
        } );
        if( !save_player_data() ) {
            last_save_result_ = "failed_player_data";
            return false;
        }
        if( !save_achievements() ) {
            last_save_result_ = "failed_achievements";
            return false;
        }
        if( !save_factions_missions_npcs() ) {
            last_save_result_ = "failed_factions_missions_npcs";
            return false;
        }
        if( !save_external_options_record() ) {
            last_save_result_ = "failed_external_options";
            return false;
        }
        if( !save_dimension_data() ) {
            last_save_result_ = "failed_dimension_data";
            return false;
        }
        if( !save_maps() ) {
            last_save_result_ = "failed_maps";
            return false;
        }
        if( !get_auto_pickup().save_character() ) {
            last_save_result_ = "failed_auto_pickup";
            return false;
        }
        if( !get_auto_notes_settings().save( true ) ) {
            last_save_result_ = "failed_auto_notes";
            return false;
        }
        if( !get_safemode().save_character() ) {
            last_save_result_ = "failed_safemode";
            return false;
        }
        if( !zone_manager::get_manager().save_zones() ) {
            last_save_result_ = "failed_zones";
            return false;
        }
        if( !write_to_file( PATH_INFO::world_base_save_path() / "uistate.json", [&](
        std::ostream & fout ) {
        JsonOut jsout( fout );
            uistate.serialize( jsout );
        }, _( "uistate data" ) ) ) {
            last_save_result_ = "failed_uistate";
            return false;
        }
        world_generator->last_world_name = world_generator->active_world->world_name;
        world_generator->last_character_name = u.name;
        world_generator->save_last_world_info();
        world_generator->active_world->add_save( save_t::from_save_id( u.get_save_id() ) );
        write_to_file( PATH_INFO::world_base_save_path() / ( base64_encode(
        u.get_save_id() ) + ".pt" ), [&total_time_played]( std::ostream & fout ) {
            fout.imbue( std::locale::classic() );
            fout << total_time_played.count();
        } );
        // Global state and NPCs were written with the same acknowledgment.
        // Existing complete-generation publication is their single commit point.
        save_continuity::publish_complete( PATH_INFO::world_base_save_path().get_unrelative_path(),
                                           to_turns<int>( calendar::turn - calendar::turn_zero ), u.get_save_id() );
        complete_published = true;
        // The certification digest must describe the completed ordinary
        // save, including any persisted crossing acknowledgement above.
        bandit_live_world_probe::record_certification_save_receipt(
            to_turns<int>( calendar::turn - calendar::turn_zero ),
            from_u8string( PATH_INFO::world_base_save_path().get_unrelative_path().u8string() ) );
#if defined(EMSCRIPTEN)
        // This will allow the window to be closed without a prompt, until do_turn()
        // is called.
        EM_ASM( window.game_unsaved = false; );
#endif
        last_save_result_ = "saved";
        last_confirmed_save_turn_ = to_turns<int>( calendar::turn - calendar::turn_zero );
        return true;
    } catch( std::ios::failure & ) {
        last_save_result_ = "failed_io_exception";
        popup( _( "Failed to save game data" ) );
        return false;
    } catch( const std::exception &err ) {
        last_save_result_ = "failed_exception";
        DebugLog( D_INFO, DC_ALL ) << "Save exception: " << err.what();
        popup( _( "Failed to save game data: %s" ), err.what() );
        return false;
    }
}

const std::string &game::last_save_result() const
{
    return last_save_result_;
}

const std::optional<int> &game::last_confirmed_save_turn() const
{
    return last_confirmed_save_turn_;
}

std::vector<std::string> game::list_active_saves()
{
    std::vector<std::string> saves;
    for( save_t &worldsave : world_generator->active_world->world_saves ) {
        saves.push_back( worldsave.decoded_name() );
    }
    return saves;
}

/**
 * Writes information about the character out to a text file timestamped with
 * the time of the file was made. This serves as a record of the character's
 * state at the time the memorial was made (usually upon death) and
 * accomplishments in a human-readable format.
 */
void game::write_memorial_file( std::string sLastWords )
{
    const std::string &memorial_dir = PATH_INFO::memorialdir();
    const std::string &memorial_active_world_dir = memorial_dir +
            world_generator->active_world->world_name + "/";

    //Check if both dirs exist. Nested assure_dir_exist fails if the first dir of the nested dir does not exist.
    if( !assure_dir_exist( memorial_dir ) ) {
        dbg( D_ERROR ) << "game:write_memorial_file: Unable to make memorial directory.";
        debugmsg( "Could not make '%s' directory", memorial_dir );
        return;
    }

    if( !assure_dir_exist( memorial_active_world_dir ) ) {
        dbg( D_ERROR ) <<
                       "game:write_memorial_file: Unable to make active world directory in memorial directory.";
        debugmsg( "Could not make '%s' directory", memorial_active_world_dir );
        return;
    }

    // <name>-YYYY-MM-DD-HH-MM-SS.txt
    //       123456789012345678901234 ~> 24 chars + a null
    constexpr size_t suffix_len   = 24 + 1;
    constexpr size_t max_name_len = FILENAME_MAX - suffix_len;

    const size_t name_len = u.name.size();
    // Here -1 leaves space for the ~
    const size_t truncated_name_len = ( name_len >= max_name_len ) ? ( max_name_len - 1 ) : name_len;

    std::ostringstream memorial_file_path;
    memorial_file_path << memorial_active_world_dir;

    if( get_options().has_option( "ENCODING_CONV" ) && !get_option<bool>( "ENCODING_CONV" ) ) {
        // Use the default locale to replace non-printable characters with _ in the player name.
        std::locale locale {"C"};
        std::replace_copy_if( std::begin( u.name ), std::begin( u.name ) + truncated_name_len,
                              std::ostream_iterator<char>( memorial_file_path ),
        [&]( const char c ) {
            return !std::isgraph( c, locale ) || !is_char_allowed( c );
        }, '_' );
    } else {
        std::replace_copy_if( std::begin( u.name ), std::end( u.name ),
                              std::ostream_iterator<char>( memorial_file_path ),
        [&]( const char c ) {
            return !is_char_allowed( c );
        }, '_' );
    }

    // Add a ~ if the player name was actually truncated.
    memorial_file_path << ( ( truncated_name_len != name_len ) ? "~-" : "-" );

    // Add a timestamp for uniqueness.

#if defined(_WIN32)
    SYSTEMTIME current_time;
    GetLocalTime( &current_time );
    memorial_file_path << string_format( "%d-%02d-%02d-%02d-%02d-%02d",
                                         current_time.wYear, current_time.wMonth, current_time.wDay,
                                         current_time.wHour, current_time.wMinute, current_time.wSecond );
#else
    // NOLINTNEXTLINE(modernize-avoid-c-arrays)
    char buffer[suffix_len] {};
    std::time_t t = std::time( nullptr );
    tm current_time;
    localtime_r( &t, &current_time );
    size_t result = std::strftime( buffer, suffix_len, "%Y-%m-%d-%H-%M-%S", &current_time );
    if( result == 0 ) {
        cata_fatal( "Could not construct filename" );
    }
    memorial_file_path << buffer;
#endif

    const std::string text_path_string = memorial_file_path.str() + ".txt";
    const std::string json_path_string = memorial_file_path.str() + ".json";

    write_to_file( text_path_string, [&]( std::ostream & fout ) {
        memorial().write_text_memorial( fout, sLastWords );
    }, _( "player memorial" ) );

    write_to_file( json_path_string, [&]( std::ostream & fout ) {
        memorial().write_json_memorial( fout );
    }, _( "player memorial" ) );
}

void game::init_autosave()
{
    moves_since_last_save = 0;
    last_save_timestamp = std::time( nullptr );
}

bool game::quicksave()
{
    // The R-027 fixture repair is permitted solely in its disposable bootstrap
    // manifest.  Apply it immediately before the ordinary save so no turn can
    // reintroduce the already diagnosed condition between cleanup and disk.
    const char *const r027_cleanup = std::getenv( "OPENCLAW_HARNESS_R027_ONFIRE_CLEANUP_REQUEST" );
    const char *const r027_scenario = std::getenv( "OPENCLAW_HARNESS_SCENARIO" );
    const bool r027_onfire_cleanup = r027_cleanup != nullptr && r027_scenario != nullptr &&
                                     std::string_view( r027_cleanup ) == "remove_onfire" &&
                                     std::string_view( r027_scenario ) ==
                                     "bandit.r027_avatar_onfire_cleanup_bootstrap_v001_mcw";
    if( r027_onfire_cleanup ) {
        u.remove_effect( efftype_id( "onfire" ) );
    }
    //Don't autosave if the player hasn't done anything since the last autosave/quicksave,
    // except for the sealed R-027 cleanup.  Its sole purpose is to persist
    // the just-removed effect without adding an otherwise unrelated turn.
    if( !moves_since_last_save && last_confirmed_save_turn_ &&
        !world_generator->active_world->world_saves.empty() &&
        !r027_onfire_cleanup ) {
        last_save_result_ = "not_needed";
        return true;
    }
    add_msg( m_info, _( "Saving game, this may take a while." ) );

    static_popup popup;
    popup.message( "%s", _( "Saving game, this may take a while." ) );
    ui_manager::redraw();
    ui_manager::redraw();
    refresh_display();

    time_t now = std::time( nullptr ); //timestamp for start of saving procedure

    //perform save
    if( !save() ) {
        return false;
    }
    //Now reset counters for autosaving, so we don't immediately autosave after a quicksave or autosave.
    moves_since_last_save = 0;
    last_save_timestamp = now;
    return true;
}

void game::quickload()
{
    const WORLD *active_world = world_generator->active_world;
    if( active_world == nullptr ) {
        return;
    }
    std::string const world_name = active_world->world_name;
    std::string const &save_id = u.get_save_id();

    if( active_world->save_exists( save_t::from_save_id( save_id ) ) ) {
        if( moves_since_last_save != 0 ) { // See if we need to reload anything
            moves_since_last_save = 0;
            last_save_timestamp = std::time( nullptr );

            u.set_moves( 0 );
            uquit = QUIT_NOSAVED;

            main_menu::queued_world_to_load = world_name;
            main_menu::queued_save_id_to_load = save_id;

        }

    } else {
        popup_getkey( _( "No saves for current character yet." ) );
    }
}

void game::autosave()
{
    //Don't autosave if the min-autosave interval has not passed since the last autosave/quicksave.
    if( std::time( nullptr ) < last_save_timestamp + 60 * get_option<int>( "AUTOSAVE_MINUTES" ) ) {
        return;
    }
    quicksave();    //Driving checks are handled by quicksave()
}

cata_path PATH_INFO::player_base_save_path()
{
    return PATH_INFO::world_base_save_path() / base64_encode( get_avatar().get_save_id() );
}

cata_path PATH_INFO::world_base_save_path()
{
    if( world_generator->active_world == nullptr ) {
        return PATH_INFO::savedir_path();
    }
    return world_generator->active_world->folder_path();
}

cata_path PATH_INFO::dimensions_save_path()
{
    return PATH_INFO::world_base_save_path() / "dimensions";
}

cata_path PATH_INFO::current_dimension_save_path()
{
    dimension_id dimension_prefix = g->get_dimension_prefix();
    if( dimension_prefix != dimension_world_default ) {
        return PATH_INFO::dimensions_save_path() / dimension_prefix.str();
    }
    return PATH_INFO::world_base_save_path();
}


cata_path PATH_INFO::current_dimension_player_save_path()
{
    return PATH_INFO::current_dimension_save_path() / base64_encode( get_avatar().get_save_id() );
}

bandit_live_world::local_projection_reconciliation_result
reconcile_loaded_bandit_live_world_projections_for_test();

bandit_live_world::local_projection_reconciliation_result
reconcile_loaded_bandit_live_world_projections_for_test()
{
    return reconcile_loaded_bandit_live_world_projections();
}
