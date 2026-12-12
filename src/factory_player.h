#pragma once
#ifndef CATA_SRC_FACTORY_PLAYER_H
#define CATA_SRC_FACTORY_PLAYER_H

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <locale>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "avatar.h"
#include "bandit_live_world.h"
#include "calendar.h"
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

namespace factory_player
{
inline std::set<std::string> active_debug_traits( const avatar &player )
{
    std::set<std::string> result;
    for( const trait_id &trait : player.get_functioning_mutations() ) {
        if( trait->debug ) {
            result.insert( trait.str() );
        }
    }
    return result;
}

inline bool camp_member( const npc &actor )
{
    if( actor.assigned_camp || actor.mission == NPC_MISSION_CAMP_RESIDENT ) {
        return true;
    }
    for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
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

inline std::string visible_identity( avatar &player, const distraction &target )
{
    std::string match;
    const auto visible = player.get_visible_creatures( SEEX );
    for( Creature *actor : visible ) {
        if( !actor || actor == &player || actor->is_dead_state() ||
            actor->pos_abs() != target.position || actor->disp_name() != target.name ) {
            continue;
        }
        if( const npc *person = actor->as_npc() ) {
            if( target.npc_id == 0 || target.npc_id != person->getID().get_value() ||
                person->getID() == player.getID() || camp_member( *person ) ) {
                continue;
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
        throw std::runtime_error( "No eligible visible setup target with that identity and position" );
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
inline std::vector<distraction> targets( avatar &player )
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

inline void setup()
{
    const char *scenario = std::getenv( "OPENCLAW_HARNESS_SCENARIO" );
    const char *path = std::getenv( "OPENCLAW_FACTORY_PLAYER_RESULT" );
    if( !scenario || std::string( scenario ) != "caol.scratch_world" || !path || !*path ) {
        return;
    }
    // A scratch attempt owns one fresh receipt. A reload must never replay
    // interventions, and a pre-existing path must never be overwritten.
    const std::unique_ptr<std::FILE, decltype( &std::fclose )> file(
        std::fopen( path, "wbx" ), &std::fclose );
    if( !file ) {
        return;
    }
    avatar &player = get_avatar();
    const char *run = std::getenv( "OPENCLAW_HARNESS_RUN_ID" );
    const std::string run_id = run ? run : "";
    const auto turn = calendar::turn;
    const auto position = player.pos_abs();
    const auto before = active_debug_traits( player );
    const auto safe_before = g->safe_mode;
    const bool auto_before = get_option<bool>( "AUTOSAFEMODE" );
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
            const auto receipt = harness_debug_kill_creature( player, target.identity,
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
        const auto expected = mode == "preserve" ? safe_before :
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
    if( std::fwrite( encoded.data(), 1, encoded.size(), file.get() ) != encoded.size() ) {
        return;
    }
}
} // namespace factory_player

#endif // CATA_SRC_FACTORY_PLAYER_H
