#include "camp_raid.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "avatar.h"
#include "basecamp.h"
#include "bodypart.h"
#include "calendar.h"
#include "camp_board.h"
#include "camp_radio.h"
#include "clzones.h"
#include "enums.h"
#include "field.h"
#include "game.h"
#include "item.h"
#include "item_location.h"
#include "item_pocket.h"
#include "json.h"
#include "mapbuffer.h"
#include "mapdata.h"
#include "messages.h"
#include "npc.h"
#include "overmap.h"
#include "overmap_party_travel.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "string_formatter.h"
#include "submap.h"
#include "translations.h"
#include "trap.h"
#include "type_id.h"

static const faction_id faction_no_faction( "no_faction" );
static const faction_id faction_your_followers( "your_followers" );
static const ter_str_id ter_t_floor_resin( "t_floor_resin" );
static const zone_type_id zone_type_CAMP_STORAGE( "CAMP_STORAGE" );

namespace camp_raid
{

void response::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "center", center );
    json.member( "watch_started", watch_started );
    json.member( "deadline", deadline );
    json.end_object();
}

void response::deserialize( const JsonObject &data )
{
    data.read( "center", center );
    data.read( "watch_started", watch_started );
    data.read( "deadline", deadline );
}

basecamp *target( const tripoint_abs_omt &place )
{
    const auto &camps = get_avatar().camps;
    const auto near = [&]( const tripoint_abs_omt & center ) {
        return center.z() == place.z() && square_dist( place, center ) <= 1;
    };
    if( std::none_of( camps.begin(), camps.end(), near ) ) {
        return nullptr;
    }
    basecamp *camp = camp_board::at_site( place );
    return camp && camp->is_valid() && camps.count( camp->camp_omt_pos() ) &&
           camp->get_owner() == faction_your_followers ? camp : nullptr;
}

static comp_list residents( const basecamp &camp )
{
    comp_list people = camp_board::posted_at( camp.camp_omt_pos() );
    people.erase( std::remove_if( people.begin(), people.end(), [&]( const npc_ptr & who ) {
        return who->is_active() || who->is_fake() || who->is_enemy() || who->is_following() ||
               !who->is_player_ally() ||
               who->in_vehicle || who->is_mounted() || !camp_board::can_dispatch( camp, *who ) ||
               camp_board::at_site( who->pos_abs_omt() ) != &camp ||
               overmap_party_travel::omt_intersects_loaded_map( who->pos_abs_omt() ) ||
               overmap_buffer.find_npc( who->getID() ) != who;
    } ), people.end() );
    return people;
}

static bool ready( const npc_ptr &who )
{
    return !who->in_sleep_state() && !who->duty_incapacitated() && who->get_speed() > 0;
}

static void warn( basecamp &camp, threat kind, const tripoint_abs_omt &approach, int deadline )
{
    const std::string enemy = kind == threat::bandits ? _( "Bandits" ) :
                              kind == threat::cannibals ? _( "Cannibals" ) : _( "Mi-gos" );
    const std::string where = camp.camp_name() + " " + camp.camp_omt_pos().to_string();
    const std::string warning = approach == camp.camp_omt_pos() ?
                                string_format( _( "%1$s at %2$s!" ), enemy, where ) :
                                string_format( _( "%1$s approaching %2$s from %3$s!" ), enemy, where,
                                        approach.to_string() );
    const std::string until = to_string( time_point::from_turn( deadline ) );
    camp_radio::record( camp, string_format( _( "%1$s  Expected attack by %2$s." ), warning, until ) );
    if( !camp_radio::audible( camp ) ) {
        return;
    }
    const comp_list people = residents( camp );
    const auto caller = std::find_if( people.begin(), people.end(), []( const npc_ptr & who ) {
        return ready( who ) && !who->is_mute();
    } );
    if( caller == people.end() ) {
        return;
    }
    const std::string speech = string_format(
                                   _( "Radio, channel %1$02d — %2$s says, \"%3$s  We need help before %4$s!\"" ),
                                   camp_radio::channel( *camp.installed_radio ), ( *caller )->get_name(), warning, until );
    add_msg( m_warning, "%s", speech );
    if( get_avatar().has_destination() ) {
        // Auto-move echoes the prompt on cancellation. Keep the spoken line
        // unique in the message log.
        g->cancel_activity_query( string_format( _( "%1$s needs help before %2$s!" ),
                                  camp.camp_name(), until ) );
    } else {
        g->cancel_activity_or_ignore_query( distraction_type::noise, speech );
    }
}

action observe( response &alarm, basecamp *camp, threat kind, const tripoint_abs_omt &approach,
                int now, bool local )
{
    if( alarm.deadline == 0 ) {
        return action::native;
    }
    if( alarm.pending() && ( !camp || alarm.center != camp->camp_omt_pos() ||
                             alarm.watch_started != camp->watch_started ) ) {
        return action::withdraw;
    }
    if( !camp ) {
        return action::native;
    }
    if( local || overmap_party_travel::omt_intersects_loaded_map( camp->camp_omt_pos() ) ||
        overmap_party_travel::omt_intersects_loaded_map( approach ) ) {
        alarm.deadline = 0;
        return action::native;
    }
    if( !alarm.pending() ) {
        if( camp->watch_started < 0 ) {
            camp->watch_started = now;
        }
        alarm.center = camp->camp_omt_pos();
        alarm.watch_started = camp->watch_started;
        alarm.deadline = now + to_turns<int>( 15_minutes );
        warn( *camp, kind, approach, alarm.deadline );
    }
    return now < alarm.deadline ? action::wait : action::resolve;
}

// Only move a single accessible whole package into a real, accepting pocket.
// A refusal leaves the floor stack in place. No vehicle cargo, sealed tiles,
// active items, mission property or reserved crafting components.
static int rob( basecamp &camp, const std::vector<npc *> &attackers )
{
    const auto protected_item = []( const item & child ) {
        return child.active || !child.has_no_links() || child.mission_id >= 0;
    };
    const tripoint_abs_ms center = project_to<coords::ms>( camp.camp_omt_pos() ) + point( SEEX, SEEY );
    const auto zones = zone_manager::get_manager().get_near_zones( zone_type_CAMP_STORAGE, center,
                       MAX_VIEW_DISTANCE, camp.get_owner() );
    camp_board::supply_scope scope( camp );
    for( const zone_data *zone : zones ) {
        if( !zone->get_enabled() || zone->get_is_vehicle() || zone->get_invert() ||
            !scope.includes( zone->get_center_point() ) ) {
            continue;
        }
        for( const tripoint_abs_ms &p : tripoint_range<tripoint_abs_ms>(
                 zone->get_start_point(), zone->get_end_point() ) ) {
            const tripoint_abs_omt omt = project_to<coords::omt>( p );
            if( !scope.includes( p ) || camp_board::at_site( omt ) != &camp ||
                overmap_party_travel::omt_intersects_loaded_map( omt ) ) {
                continue;
            }
            const auto part = project_remain<coords::sm>( p );
            submap *sm = MAPBUFFER.lookup_submap_existing( part.quotient_tripoint );
            const point_sm_ms local = part.remainder;
            if( !sm || sm->get_ter( local ).obj().has_flag( ter_furn_flag::TFLAG_SEALED ) ||
                sm->get_furn( local ).obj().has_flag( ter_furn_flag::TFLAG_SEALED ) ||
                sm->get_furn( local ).obj().has_flag( ter_furn_flag::TFLAG_PLANT ) ) {
                continue;
            }
            auto &stack = sm->get_items( local );
            for( auto it = stack.begin(); it != stack.end(); ++it ) {
                if( it->made_of( phase_id::LIQUID ) || it->is_emissive() ||
                    !camp_board::available_package( *it, camp.get_owner() ) ||
                    it->has_item_with( protected_item ) ) {
                    continue;
                }
                const int value = it->price( true );
                if( value <= 0 ) {
                    continue;
                }
                for( npc *thief : attackers ) {
                    if( !thief->can_pickWeight( *it, true ) ) {
                        continue;
                    }
                    auto pocket = thief->best_pocket( *it );
                    if( !pocket.second ) {
                        continue;
                    }
                    const auto transfer = pocket.second->insert_item( std::move( *it ), false, false );
                    if( !transfer.success() ) {
                        continue;
                    }
                    stack.erase( it );
                    item *loot = transfer.value();
                    loot->invalidate_references();
                    loot->set_owner( *thief );
                    for( item *child : loot->all_items_ptr() ) {
                        child->invalidate_references();
                        child->set_owner( *thief );
                    }
                    const std::string name = loot->tname();
                    pocket.first.on_contents_changed();
                    thief->invalidate_inventory_validity_cache();
                    thief->invalidate_weight_carried_cache();
                    thief->invalidate_leak_level_cache();
                    camp_radio::record( camp, string_format( _( "Bandits took %s from camp storage." ), name ) );
                    return value;
                }
            }
        }
    }
    return 0;
}

static int defenders( const comp_list &people )
{
    // Guards already on watch have the advantage of prepared positions.
    int strength = 0;
    for( const npc_ptr &person : people ) {
        if( ready( person ) ) {
            strength += person->is_guarding() || person->is_patrolling() ? 2 : 1;
        }
    }
    return strength;
}

aftermath raid( basecamp &camp, threat kind, const std::vector<npc *> &attackers )
{
    const comp_list people = residents( camp );
    const bool held = defenders( people ) >= static_cast<int>( attackers.size() );
    if( !held && kind == threat::bandits ) {
        const int loot = rob( camp, attackers );
        if( loot ) {
            return { loot, false };
        }
    }
    if( people.empty() ) {
        camp_radio::record( camp, kind == threat::bandits ?
                            _( "The bandits left without finding anything to take." ) :
                            _( "The cannibals found nobody here and left." ) );
        return {};
    }
    const auto defender = std::find_if( people.begin(), people.end(), ready );
    npc &hurt = held ? *attackers.front() : **( defender == people.end() ? people.begin() : defender );
    const int injury = std::min( 15, std::max( 0, hurt.get_part_hp_cur( body_part_torso ) - 1 ) );
    hurt.mod_part_hp_cur( body_part_torso, -injury );
    const std::string enemy = kind == threat::bandits ? _( "bandits" ) : _( "cannibals" );
    camp_radio::record( camp, held ?
                        string_format( _( "The watch fought off the %s." ), enemy ) :
                        string_format( _( "%1$s fought the %2$s and lost %3$d torso HP.  The raiders withdrew." ),
                                       hurt.get_name(), enemy, injury ) );
    return { 0, true };
}

// The native prisoner template only creates strangers. Find an actual dry,
// unoccupied tile at this expedition's tower and move the existing follower.
static std::optional<tripoint_abs_ms> prison( const tripoint_abs_omt &tower )
{
    if( overmap_party_travel::omt_intersects_loaded_map( tower ) ) {
        return std::nullopt;
    }
    const auto others = overmap_buffer.get_npcs_near_omt( tower, 0 );
    const tripoint_abs_ms origin = project_to<coords::ms>( tower );
    const overmap_with_local_coords om = overmap_buffer.get_existing_om_global( tower );
    if( !om ) {
        return std::nullopt;
    }
    for( const tripoint_abs_ms &p : tripoint_range<tripoint_abs_ms>(
             origin + point::south_east, origin + point( SEEX * 2 - 2, SEEY * 2 - 2 ) ) ) {
        const auto part = project_remain<coords::sm>( p );
        const submap *sm = MAPBUFFER.lookup_submap_existing( part.quotient_tripoint );
        const point_sm_ms local = part.remainder;
        if( !sm || !sm->vehicles.empty() || sm->get_furn( local ) ||
            sm->get_ter( local ) != ter_t_floor_resin || sm->is_open_air( local ) ||
            sm->get_field( local ).field_count() || sm->get_trap( local ) != tr_null ) {
            continue;
        }
        const ter_t &tile = sm->get_ter( local ).obj();
        const auto occupied = [&]( const npc_ptr & who ) {
            return who->pos_abs() == p;
        };
        const auto reserved = [&]( const spawn_point & spawn ) {
            return spawn.pos == local;
        };
        if( tile.movecost <= 0 || tile.trap != tr_null ||
            tile.has_flag( ter_furn_flag::TFLAG_DEEP_WATER ) ||
            !om.om->entities_at( project_remain<coords::om>( p ).remainder_tripoint ).empty() ||
            std::any_of( sm->spawns.begin(), sm->spawns.end(), reserved ) ||
            std::any_of( others.begin(), others.end(), occupied ) ) {
            continue;
        }
        return p;
    }
    return std::nullopt;
}

void abduct( basecamp &camp, int attackers, const tripoint_abs_omt &tower )
{
    const comp_list people = residents( camp );
    if( defenders( people ) >= attackers ) {
        camp_radio::record( camp, _( "The watch drove the mi-gos away." ) );
        return;
    }
    const auto victim = std::find_if( people.begin(), people.end(), [&]( const npc_ptr & who ) {
        return camp_radio::free_resident( camp, *who );
    } );
    const auto cell = victim == people.end() ? std::nullopt : prison( tower );
    if( !cell ) {
        camp_radio::record( camp, _( "The mi-gos left without a captive." ) );
        return;
    }
    npc &person = **victim;
    camp.remove_assignee( person.getID() );
    g->remove_npc_follower( person.getID() );
    person.set_attitude( NPCATT_NULL );
    person.set_fac( faction_no_faction );
    person.set_mission( NPC_MISSION_GUARD );
    person.set_value( "camp_captive_topic", person.chatbin.first_topic );
    person.chatbin.first_topic = "TALK_MI-GO_PRISONER1";
    person.goal = npc::no_goal_point;
    person.path.clear();
    person.omt_path.clear();
    person.clear_committed_goal();
    person.clear_ai_guard_pos();
    person.travel_overmap( *cell );
    person.set_guard_pos( *cell );
    camp_radio::record( camp, string_format(
                            _( "Mi-gos took %1$s to their stronghold at %2$s.  Find them there and talk to them to bring them back." ),
                            person.get_name(), tower.to_string() ) );
}

} // namespace camp_raid
