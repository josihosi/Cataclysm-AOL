#pragma once
#ifndef CATA_SRC_FACTORY_SCOUT_H
#define CATA_SRC_FACTORY_SCOUT_H

#include <cstdlib>
#include <fstream>
#include <string>

#include "avatar.h"
#include "bandit_live_world.h"
#include "calendar.h"
#include "current_map.h"
#include "json.h"
#include "map.h"
#include "npc.h"
#include "overmapbuffer.h"

// Private evidence for a disposable harness run. This must not load a map,
// materialize a party, issue an action, or save. find_npc searches only the
// overmaps already in memory. An absent actor stays absent in the record.
namespace factory_scout
{
inline void observe( const char *event, const bandit_live_world::site_record *only = nullptr )
{
    const char *path = std::getenv( "OPENCLAW_FACTORY_SCOUT_TRACE" );
    if( !path || !*path ) {
        return;
    }
    std::ofstream out( path, std::ios::app );
    if( !out ) {
        return;
    }
    JsonOut row( out );
    row.start_object();
    row.member( "event", std::string( event ) );
    row.member( "turn", to_turn<int>( calendar::turn ) );
    row.member( "player", get_avatar().pos_abs() );
    row.member( "origin", get_map().get_abs_sub() );
    const auto &sites = overmap_buffer.global_state.bandit_live_world.sites;
    row.member( "sites" );
    row.start_array();
    for( const auto &site : sites ) {
        row.write( site.site_id );
    }
    row.end_array();
    row.member( "parties" );
    row.start_array();
    for( const auto &site : sites ) {
        const auto &outing = site.active_outing;
        if( ( only && only != &site ) || outing.job_type != "scout" ) {
            continue;
        }
        row.start_object();
        row.member( "site", site.site_id );
        row.member( "job", outing.job_type );
        row.member( "mission", outing.activity_id );
        row.member( "generation", outing.generation );
        row.member( "target", outing.target_id );
        row.member( "phase", bandit_live_world::to_string( outing.phase ) );
        row.member( "owner", bandit_live_world::to_string( outing.owner ) );
        row.member( "epoch", outing.handoff_epoch );
        row.member( "waypoint", outing.waypoint_index );
        row.member( "physical", outing.actor_route_waypoint );
        row.member( "watch", outing.selected_watch_omt );
        row.member( "observing_since", outing.assessment.observation_started_minutes );
        row.member( "actors" );
        row.start_array();
        for( const character_id id : outing.member_ids ) {
            row.start_object();
            row.member( "id", id.get_value() );
            if( const auto actor = overmap_buffer.find_npc( id ) ) {
                row.member( "pos", actor->pos_abs() );
                row.member( "goal", actor->goal );
                row.member( "active", actor->is_active() );
                row.member( "dead", actor->is_dead() );
                row.member( "sleep", actor->in_sleep_state() );
                row.member( "combat", actor->current_target() != nullptr && actor->get_ai_danger() > 0 );
                row.member( "alarm", actor->faction_alarm_requires_response() );
                row.member( "flee", actor->get_attitude() == NPCATT_FLEE ||
                            actor->get_attitude() == NPCATT_FLEE_TEMP );
            }
            row.end_object();
        }
        row.end_array();
        row.end_object();
    }
    row.end_array();
    row.end_object();
    out << '\n';
}
} // namespace factory_scout

#endif // CATA_SRC_FACTORY_SCOUT_H
