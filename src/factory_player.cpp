#include "factory_player.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <limits>
#include <locale>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "avatar.h"
#include "bandit_live_world.h"
#include "bodypart.h"
#include "calendar.h"
#include "character_id.h"
#include "cata_utility.h"
#include "coordinates.h"
#include "creature.h"
#include "game.h"
#include "harness_creature_debug.h"
#include "json.h"
#include "json_loader.h"
#include "map_scale_constants.h"
#include "mutation.h"
#include "npc.h"
#include "options.h"
#include "overmapbuffer.h"
#include "type_id.h"

static const json_character_flag json_flag_CANNOT_TAKE_DAMAGE( "CANNOT_TAKE_DAMAGE" );
static const trait_id trait_DEBUG_NODMG( "DEBUG_NODMG" );

namespace factory_player
{
namespace
{
std::set<std::string> active_debug_traits( const avatar &player )
{
    std::set<std::string> result;
    for( const trait_id &trait : player.get_functioning_mutations() ) {
        if( trait->debug ) {
            result.insert( trait.str() );
        }
    }
    return result;
}

// A player-camp assignment alone does not make an explicitly selected
// bystander a member of one of the simulated hostile camps or its outings.
bool hostile_camp_member( const npc &actor )
{
    for( const bandit_live_world::site_record &site :
         overmap_buffer.global_state.bandit_live_world.sites ) {
        const auto &outing = site.active_outing.member_ids;
        if( site.find_member( actor.getID() ) ||
            std::find( outing.begin(), outing.end(), actor.getID() ) != outing.end() ) {
            return true;
        }
    }
    return false;
}

struct distraction {
    std::string name;
    tripoint_abs_ms position;
    int npc_id;
    std::string identity;
};

std::string visible_identity( avatar &player, const distraction &target )
{
    std::string match;
    const auto visible = player.get_visible_creatures( SEEX );
    for( Creature *actor : visible ) {
        if( !actor || actor == &player || actor->is_dead_state() ||
            actor->pos_abs() != target.position || actor->disp_name() != target.name ) {
            continue;
        }
        if( const npc *person = actor->as_npc() ) {
            if( target.npc_id == 0 || target.npc_id != person->getID().get_value() ) {
                continue;
            }
            if( person->getID() == player.getID() || hostile_camp_member( *person ) ) {
                throw std::runtime_error( "Protected player, hostile camp or outing member: " + target.name );
            }
        } else if( !actor->as_monster() || target.npc_id != 0 ) {
            continue;
        }
        if( !match.empty() ) {
            throw std::runtime_error( "Ambiguous setup target" );
        }
        match = harness_creature_identity( *actor );
    }
    if( match.empty() ) {
        throw std::runtime_error( "No matching visible setup target: " + target.name );
    }
    // The native handler selects by identity alone. Reject an ambiguous
    // identity even if just one instance matched the expected coordinates.
    int matches = 0;
    for( Creature *actor : visible ) {
        if( actor && actor != &player && !actor->is_dead_state() &&
            harness_creature_identity( *actor ) == match ) {
            ++matches;
        }
    }
    if( matches != 1 ) {
        throw std::runtime_error( "Ambiguous setup identity" );
    }
    return match;
}

// Resolve the entire list before the first intervention. Retain identities,
// never pointers that could go stale after a native death and cleanup.
std::vector<distraction> targets( avatar &player )
{
    std::vector<distraction> result;
    const char *input = std::getenv( "OPENCLAW_FACTORY_DISTRACTIONS" );
    if( !input ) {
        return result;
    }
    std::set<std::string> seen;
    for( const JsonObject entry : json_loader::from_string( input ).get_array() ) {
        entry.allow_omitted_members();
        const std::string kind = entry.get_string( "kind" );
        const bool human = kind == "npc";
        const JsonArray pos = entry.get_array( "pos" );
        const std::string name = entry.get_string( "name" );
        if( ( !human && kind != "monster" ) || name.empty() || entry.size() != ( human ? 4u : 3u ) ||
            pos.size() != 3 || !pos.has_int( 0 ) || !pos.has_int( 1 ) || !pos.has_int( 2 ) ||
            ( human && ( !entry.has_int( "id" ) || entry.get_int( "id" ) <= 0 ) ) ) {
            throw std::runtime_error( "Invalid factory distraction" );
        }
        distraction target{ name, tripoint_abs_ms( pos.get_int( 0 ), pos.get_int( 1 ), pos.get_int( 2 ) ),
                            human ? entry.get_int( "id" ) : 0, {} };
        target.identity = visible_identity( player, target );
        if( !seen.insert( target.identity ).second ) {
            throw std::runtime_error( "Duplicate factory distraction" );
        }
        result.push_back( target );
    }
    return result;
}

// GCC diagnoses glibc's function attributes on decltype( &std::fclose ) as a template argument.
using file_handle = std::unique_ptr<std::FILE, int ( * )( std::FILE * )>;

// Only a successfully written scratch setup receipt arms this in-memory watch.
// A fresh game (even a reload in the same process) clears it.
struct damage_watch {
    file_handle trace{ nullptr, &std::fclose };
    std::string run_id;
    character_id avatar_id;
    int release_turn = 0;
    bool released = false;
};

damage_watch &exposure()
{
    static damage_watch watch;
    return watch;
}

damage_watch prepare_damage( const avatar &player, const std::string &run_id,
                             const std::set<std::string> &traits )
{
    const char *path = std::getenv( "OPENCLAW_FACTORY_DAMAGE_TRACE" );
    const char *after = std::getenv( "OPENCLAW_FACTORY_DAMAGE_AFTER" );
    if( !path && !after ) {
        return {};
    }
    if( !path || !after || !std::filesystem::u8path( path ).is_absolute() ||
        !string_ends_with( path, ".jsonl" ) || run_id.empty() ) {
        throw std::runtime_error( "Damage exposure needs a run, delay and absolute .jsonl path" );
    }
    const std::string_view delay( after );
    unsigned int turns = 0;
    const std::from_chars_result parsed = std::from_chars( delay.data(), delay.data() + delay.size(),
                                          turns );
    const int now = to_turn<int>( calendar::turn );
    const long long release = static_cast<long long>( now ) + turns;
    if( parsed.ec != std::errc{} || parsed.ptr != delay.data() + delay.size() ||
        release > std::numeric_limits<int>::max() ) {
        throw std::runtime_error( "Invalid factory damage delay" );
    }
    if( !traits.count( "DEBUG_NODMG" ) || !traits.count( "DEBUG_LS" ) ) {
        throw std::runtime_error( "Damage exposure requires DEBUG_NODMG and DEBUG_LS at setup" );
    }
    damage_watch watch;
    watch.trace.reset( std::fopen( path, "wbx" ) );
    if( !watch.trace ) {
        throw std::runtime_error( "Cannot create a fresh factory damage trace" );
    }
    watch.run_id = run_id;
    watch.avatar_id = player.getID();
    watch.release_turn = static_cast<int>( release );
    return watch;
}

} // namespace

// Called at the same pre-action boundary on every turn, so the release row
// is an HP baseline and each following row describes the previous action.
void observe_damage()
{
    damage_watch &watch = exposure();
    if( !watch.trace ) {
        return;
    }
    const int turn = to_turn<int>( calendar::turn );
    if( turn < watch.release_turn ) {
        return;
    }
    avatar &player = get_avatar();
    const tripoint_abs_ms position = player.pos_abs();
    const bool release = !watch.released;
    auto traits = active_debug_traits( player );
    std::string error;
    std::ostringstream stream;
    stream.imbue( std::locale::classic() );
    JsonOut row( stream );
    row.start_object();
    row.member( "run_id", watch.run_id );
    row.member( "turn", turn );
    row.member( "player", position );
    if( player.getID() != watch.avatar_id ) {
        error = "Factory damage avatar changed";
    } else if( release ) {
        row.member( "traits_before", traits );
        if( turn != watch.release_turn || !traits.count( "DEBUG_LS" ) ||
            !traits.count( "DEBUG_NODMG" ) || !player.has_flag( json_flag_CANNOT_TAKE_DAMAGE ) ) {
            error = "Missing verified protection at damage release";
        } else {
            watch.released = true;
            player.unset_mutation( trait_DEBUG_NODMG );
            traits.erase( "DEBUG_NODMG" );
            const auto actual = active_debug_traits( player );
            if( actual != traits || player.pos_abs() != position || to_turn<int>( calendar::turn ) != turn ) {
                error = "Damage release changed unexpected state";
            }
            traits = actual;
        }
    }
    if( error.empty() && ( !traits.count( "DEBUG_LS" ) || traits.count( "DEBUG_NODMG" ) ||
                           player.has_flag( json_flag_CANNOT_TAKE_DAMAGE ) ) ) {
        error = "Unverified factory damage exposure";
    }
    row.member( "ok", error.empty() );
    if( !error.empty() ) {
        row.member( "error", error );
    }
    row.member( "traits", traits );
    row.member( "hp" );
    row.start_object();
    for( const bodypart_id &part : player.get_all_body_parts( get_body_part_flags::only_main ) ) {
        row.member( part.id().str(), player.get_part_hp_cur( part ) );
    }
    row.end_object();
    row.end_object();
    stream << '\n';
    const std::string line = stream.str();
    if( std::fwrite( line.data(), 1, line.size(), watch.trace.get() ) != line.size() ||
        std::fflush( watch.trace.get() ) != 0 || !error.empty() ) {
        watch.trace.reset();
    }
}

void setup()
{
    exposure() = {};
    const char *scenario = std::getenv( "OPENCLAW_HARNESS_SCENARIO" );
    const char *path = std::getenv( "OPENCLAW_FACTORY_PLAYER_RESULT" );
    if( !scenario || std::string( scenario ) != "caol.scratch_world" || !path || !*path ) {
        return;
    }
    // A scratch attempt owns one fresh receipt. A reload must never replay
    // interventions, and a pre-existing path must never be overwritten.
    const file_handle file(
        std::fopen( path, "wbx" ), &std::fclose );
    if( !file ) {
        return;
    }
    avatar &player = get_avatar();
    const char *run = std::getenv( "OPENCLAW_HARNESS_RUN_ID" );
    const std::string run_id = run ? run : "";
    const time_point turn = calendar::turn;
    const tripoint_abs_ms position = player.pos_abs();
    const auto before = active_debug_traits( player );
    const safe_mode_type safe_before = g->safe_mode;
    const bool auto_before = get_option<bool>( "AUTOSAFEMODE" );
    damage_watch pending;
    std::vector<std::string> receipts;
    std::string error;
    try {
        const char *choice = std::getenv( "OPENCLAW_FACTORY_SAFE_MODE" );
        const std::string mode = choice ? choice : "preserve";
        if( mode != "preserve" && mode != "off" && mode != "on" ) {
            throw std::runtime_error( "Invalid factory safe mode" );
        }
        const char *list = std::getenv( "OPENCLAW_FACTORY_PLAYER_TRAITS" );
        const auto requested = string_split( list ? list : "", ',' );
        for( const std::string &name : requested ) {
            const trait_id trait( name );
            if( ( !string_starts_with( name, "DEBUG_" ) && name != "MUT_DEBUG_FREE_DODGES" ) ||
                !trait.is_valid() || !trait->debug ) {
                throw std::runtime_error( "Invalid debug mutation " + name );
            }
        }
        const auto selected = targets( player );
        auto planned = before;
        planned.insert( requested.begin(), requested.end() );
        pending = prepare_damage( player, run_id, planned );
        for( const std::string &name : requested ) {
            const trait_id trait( name );
            if( !player.has_trait( trait ) ) {
                player.set_mutation( trait );
            }
        }
        if( mode == "off" ) {
            get_options().get_option( "AUTOSAFEMODE" ).setValue( "false" );
            g->set_safe_mode( SAFE_MODE_OFF );
        } else if( mode == "on" ) {
            g->set_safe_mode( SAFE_MODE_ON );
        }
        for( const distraction &target : selected ) {
            if( visible_identity( player, target ) != target.identity ) {
                throw std::runtime_error( "Setup target changed" );
            }
            const std::string receipt = harness_debug_kill_creature( player, target.identity,
                                        "factory-setup-" + std::to_string( receipts.size() ), run_id );
            if( receipt.empty() ) {
                throw std::runtime_error( "Native setup target unavailable" );
            }
            receipts.push_back( receipt );
            const JsonObject record = json_loader::from_string( receipt ).get_object();
            record.allow_omitted_members();
            const JsonObject after = record.get_object( "after" );
            after.allow_omitted_members();
            if( record.get_bool( "gameplay_credit" ) || !after.get_bool( "dead" ) ) {
                throw std::runtime_error( "Native setup death unconfirmed" );
            }
        }
        const auto actual = active_debug_traits( player );
        const safe_mode_type expected = mode == "preserve" ? safe_before :
                                        mode == "on" ? SAFE_MODE_ON : SAFE_MODE_OFF;
        const bool expected_auto = mode != "off" && auto_before;
        for( const std::string &name : requested ) {
            if( !actual.count( name ) ) {
                throw std::runtime_error( "Mutation did not take effect: " + name );
            }
        }
        if( player.pos_abs() != position || calendar::turn != turn || player.is_dead_state() ||
            g->safe_mode != expected || get_option<bool>( "AUTOSAFEMODE" ) != expected_auto ||
            !std::includes( actual.begin(), actual.end(), before.begin(), before.end() ) ) {
            throw std::runtime_error( "Factory player setup verification failed" );
        }
    } catch( const std::exception &e ) {
        error = e.what();
    }

    std::ostringstream stream;
    stream.imbue( std::locale::classic() );
    JsonOut row( stream );
    row.start_object();
    row.member( "ok", error.empty() );
    row.member( "run_id", run_id );
    row.member( "turn", to_turn<int>( calendar::turn ) );
    row.member( "player", player.pos_abs() );
    row.member( "traits_before", before );
    row.member( "traits_after", active_debug_traits( player ) );
    row.member( "safe_mode_before", safe_before != SAFE_MODE_OFF );
    row.member( "safe_mode_after", g->safe_mode != SAFE_MODE_OFF );
    row.member( "auto_safe_mode_before", auto_before );
    row.member( "auto_safe_mode_after", get_option<bool>( "AUTOSAFEMODE" ) );
    if( !error.empty() ) {
        row.member( "error", error );
    }
    row.member( "interventions" );
    row.start_array();
    // These are complete JSON objects from the native handler, never input.
    for( std::size_t i = 0; i < receipts.size(); ++i ) {
        if( i ) {
            stream << ',';
        }
        stream << receipts[i];
    }
    row.end_array();
    row.end_object();
    const std::string encoded = stream.str();
    if( std::fwrite( encoded.data(), 1, encoded.size(), file.get() ) == encoded.size() &&
        std::fflush( file.get() ) == 0 && error.empty() ) {
        exposure() = std::move( pending );
    }
}
} // namespace factory_player
