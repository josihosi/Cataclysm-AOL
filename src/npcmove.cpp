#include "npc_decision_category.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iterator>
#include <list>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <ostream>
#include <sstream>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "active_item_cache.h"
#include "activity_actor.h"
#include "activity_actor_definitions.h"
#include "activity_type.h"
#include "avatar.h"
#include "semantic_surface.h"
#include "bandit_live_world.h"
#include "bandit_live_world_probe.h"
#include "basecamp.h"
#include "behavior.h"
#include "bionics.h"
#include "body_part_set.h"
#include "bodypart.h"
#include "calendar.h"
#include "cata_algo.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "character_attire.h"
#include "character_id.h"
#include "character_oracle.h"
#include "clone_ptr.h"
#include "clzones.h"
#include "coordinates.h"
#include "craft_reservation.h"
#include "creature.h"
#include "creature_tracker.h"
#include "debug.h"
#include "do_turn.h"
#include "dialogue_chatbin.h"
#include "dispersion.h"
#include "effect.h"
#include "enums.h"
#include "event.h"
#include "event_bus.h"
#include "explosion.h"
#include "faction.h"
#include "field.h"
#include "field_type.h"
#include "fire.h"
#include "flag.h"
#include "flat_set.h"  // IWYU pragma: keep // iwyu is being silly here
#include "game.h"
#include "game_constants.h"
#include "gates.h"
#include "gun_mode.h"
#include "harvest.h"
#include "iexamine.h"
#include "item.h"
#include "item_contents.h"
#include "item_location.h"
#include "item_transformation.h"
#include "itype.h"
#include "iuse.h"
#include "iuse_actor.h"
#include "lightmap.h"
#include "line.h"
#include "llm_intent.h"
#include "llm_runner_status.h"
#include "lru_cache.h"
#include "magic.h"
#include "map.h"
#include "map_iterator.h"
#include "map_scale_constants.h"
#include "map_selector.h"
#include "mapdata.h"
#include "memory_fast.h"
#include "messages.h"
#include "mission.h"
#include "monster.h"
#include "mtype.h"
#include "npc.h"
#include "npc_arbitration.h"
#include "npc_attack.h"
#include "npc_combat.h"
#include "npc_combat_probe.h"
#include "npc_fire_control.h"
#include "npc_tactics.h"
#include "npc_class.h"
#include "character_oracle.h"
#include "npc_opinion.h"
#include "npc_sleep.h"
#include "npc_trip.h"
#include "npctalk.h"
#include "omdata.h"
#include "options.h"
#include "output.h"
#include "overmap_location.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "pimpl.h"
#include "player_activity.h"
#include "point.h"
#include "radio_meeting_handoff.h"
#include "radio_meeting_travel.h"
#include "projectile.h"
#include "ranged.h"
#include "raid_decision_trace.h"
#include "ret_val.h"
#include "pulp.h"
#include "rng.h"
#include "simple_pathfinding.h"
#include "sleep.h"
#include "sounds.h"
#include "stomach.h"
#include "string_formatter.h"
#include "talker.h"  // IWYU pragma: keep
#include "translation.h"
#include "translations.h"
#include "trap.h"
#include "type_id.h"
#include "units.h"
#include "value_ptr.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "viewer.h"
#include "visitable.h"
#include "vpart_position.h"
#include "vpart_range.h"

namespace raid_decision_trace
{

namespace
{
thread_local const Creature *damage_victim = nullptr;
thread_local std::string_view damage_kind;

std::unique_ptr<recorder> &native_storage()
{
    static std::unique_ptr<recorder> active;
    return active;
}
}

damage_kind_scope::damage_kind_scope( const Creature &victim, const std::string_view kind ) :
    previous_victim( damage_victim ), previous_kind( damage_kind )
{
    damage_victim = &victim;
    damage_kind = kind;
}

damage_kind_scope::~damage_kind_scope()
{
    damage_victim = previous_victim;
    damage_kind = previous_kind;
}

bool binding::valid() const
{
    return !opt_in_run_id.empty() && opt_in_run_id == run_id && run_id == semantic_run_id &&
           !path.empty();
}

bool binding::operator==( const binding &other ) const
{
    return opt_in_run_id == other.opt_in_run_id && run_id == other.run_id &&
           semantic_run_id == other.semantic_run_id && path == other.path;
}

bool selected_npc_scope::valid() const
{
    return !group_id.empty() && !actor_ids.empty();
}

bool selected_npc_scope::includes( const int numeric_npc_id ) const
{
    return valid() && std::binary_search( actor_ids.begin(), actor_ids.end(), numeric_npc_id );
}

bool selected_npc_scope::includes_turn( const int turn ) const
{
    return valid() && ( !from_turn || turn >= *from_turn ) &&
           ( !to_turn || turn <= *to_turn );
}

std::string quote( const std::string_view value )
{
    std::string result = "\"";
    for( const char c : value ) {
        switch( c ) {
            case '\\':
                result += "\\\\";
                break;
            case '"':
                result += "\\\"";
                break;
            case '\n':
                result += "\\n";
                break;
            case '\r':
                result += "\\r";
                break;
            case '\t':
                result += "\\t";
                break;
            default:
                if( static_cast<unsigned char>( c ) < 0x20 ) {
                    result += string_format( "\\u%04x", static_cast<unsigned char>( c ) );
                } else {
                    result += c;
                }
        }
    }
    return result + '"';
}

bool reserved_local_actor( const bandit_live_world::site_record &site,
                           const int numeric_npc_id )
{
    const bandit_live_world::hostile_operation_state &operation = site.active_hostile_operation;
    const bandit_live_world::active_outing_state &reservation = operation.reservation;
    if( !operation.is_active() ||
        operation.phase != bandit_live_world::hostile_operation_phase::committed_contact ||
        reservation.owner != bandit_live_world::simulation_owner::local ||
        ( operation.operation_kind != bandit_live_world::hostile_operation_kind::raid &&
          !bandit_live_world::hostile_shakedown_combat_is_ongoing( site ) ) ) {
        return false;
    }
    for( const character_id id : reservation.member_ids ) {
        if( id.get_value() == numeric_npc_id && !reservation.member_is_resolved( id ) ) {
            return true;
        }
    }
    return false;
}

binding environment_binding()
{
    const auto value = []( const char *name ) {
        const char *const found = std::getenv( name );
        return found == nullptr ? std::string() : std::string( found );
    };
    return { value( "OPENCLAW_HARNESS_RAID_ACTOR_TRACE" ),
             value( "OPENCLAW_HARNESS_RUN_ID" ),
             value( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID" ),
             value( "OPENCLAW_HARNESS_SEMANTIC_TRACE_PATH" ) };
}

selected_npc_scope environment_selected_npcs()
{
    const char *const group = std::getenv( "OPENCLAW_HARNESS_DECISION_TRACE_GROUP_ID" );
    const char *const ids = std::getenv( "OPENCLAW_HARNESS_DECISION_TRACE_NPC_IDS" );
    if( group == nullptr || *group == '\0' || ids == nullptr || *ids == '\0' ) {
        return {};
    }
    selected_npc_scope result;
    result.group_id = group;
    const std::string_view input( ids );
    std::size_t start = 0;
    while( start < input.size() ) {
        const std::size_t end = input.find( ',', start );
        const std::string_view part = input.substr( start, end == std::string_view::npos ?
                                      input.size() - start : end - start );
        int id = 0;
        const auto parsed = std::from_chars( part.data(), part.data() + part.size(), id );
        if( part.empty() || parsed.ec != std::errc() || parsed.ptr != part.data() + part.size() ||
            id <= 0 ) {
            return {};
        }
        result.actor_ids.push_back( id );
        if( end == std::string_view::npos ) {
            break;
        }
        start = end + 1;
    }
    if( input.back() == ',' ) {
        return {};
    }
    std::sort( result.actor_ids.begin(), result.actor_ids.end() );
    result.actor_ids.erase( std::unique( result.actor_ids.begin(), result.actor_ids.end() ),
                            result.actor_ids.end() );
    const auto parse_bound = []( const char *name, std::optional<int> &value ) {
        const char *const raw = std::getenv( name );
        if( raw == nullptr || *raw == '\0' ) {
            return true;
        }
        const std::string_view input( raw );
        int parsed_turn = 0;
        const auto parsed = std::from_chars( input.data(), input.data() + input.size(), parsed_turn );
        if( parsed.ec != std::errc() || parsed.ptr != input.data() + input.size() ||
            parsed_turn < 0 ) {
            return false;
        }
        value = parsed_turn;
        return true;
    };
    if( !parse_bound( "OPENCLAW_HARNESS_DECISION_TRACE_FROM_TURN", result.from_turn ) ||
        !parse_bound( "OPENCLAW_HARNESS_DECISION_TRACE_TO_TURN", result.to_turn ) ||
        ( result.from_turn && result.to_turn && *result.from_turn > *result.to_turn ) ) {
        return {};
    }
    return result;
}

recorder::recorder( binding source, const std::size_t row_budget ) :
    source( std::move( source ) ), row_budget( row_budget ) {}

recorder::~recorder()
{
    closeout();
}

bool recorder::enabled() const
{
    return source.valid() && !closed && !critical_truncated;
}

counts recorder::totals() const
{
    return tally;
}

void recorder::write( const std::string &row, const bool critical )
{
    if( critical ? critical_truncated : normal_truncated ) {
        return;
    }
    raid_perf_scope diagnostic_scope( raid_perf_stage::npc_decision_publish );
    const auto publish = [&]( const std::string & event ) {
        const binding native = environment_binding();
        if( native.valid() && native.path == source.path && native.run_id == source.run_id ) {
            // The diagnostic recorder shares the native journal in a harness
            // run. Keep its raw-JSON format and existing row/edge policy, but
            // let the owning producer bound bytes and replace generations.
            const bool published = write_native_diagnostic_event( event );
            if( published && native_storage().get() == this ) {
                // Register after the first publish constructs the journal.
                // Pending repeats must flush before its mutex is destroyed.
                static const on_out_of_scope close_before_journal( []() {
                    if( native_storage() ) {
                        native_storage()->closeout();
                    }
                } );
            }
            return published;
        }
        // Explicit stand-alone diagnostic scopes retain their existing bound
        // row policy. They do not publish native input authority.
        std::ofstream out( source.path, std::ios::app | std::ios::binary );
        out << event << '\n';
        out.close();
        return bool( out );
    };
    const std::size_t reserved = row_budget >= 16 ? std::min<std::size_t>( 256, row_budget / 4 ) : 0;
    const bool exhausted = critical ? tally.written_rows >= row_budget :
                           normal_rows >= row_budget - reserved;
    if( exhausted ) {
        std::ostringstream marker;
        marker << "{\"event\":\"raid_trace_truncated\",\"run_id\":" << quote( source.run_id )
               << ",\"row_budget\":" << row_budget << ",\"decisions\":" << tally.decisions
               << ",\"written_rows\":" << tally.written_rows << ",\"scope\":"
               << quote( critical ? "critical" : "action" ) << "}";
        if( publish( marker.str() ) ) {
            ++tally.written_rows;
        }
        tally.truncated = true;
        if( critical ) {
            critical_truncated = true;
        } else {
            normal_truncated = true;
        }
        return;
    }
    if( publish( row ) ) {
        ++tally.written_rows;
        if( !critical ) {
            ++normal_rows;
        }
    }
}

void recorder::flush_repeats( const std::string &key, last_decision &entry )
{
    if( entry.repeats == 0 ) {
        return;
    }
    std::ostringstream row;
    row << "{\"event\":\"raid_trace_repeat\",\"run_id\":" << quote( source.run_id )
        << ",\"key\":" << quote( key ) << ",\"of_event\":" << quote( entry.event )
        << ",\"base_turn\":" << entry.base_turn
        << ",\"count\":" << entry.repeats << ",\"first_turn\":" << entry.first_repeat_turn
        << ",\"last_turn\":" << entry.last_repeat_turn << '}';
    write( row.str(), normal_truncated );
    entry.repeats = 0;
    entry.first_repeat_turn = -1;
    entry.last_repeat_turn = -1;
}

void recorder::record( const std::string &key, const std::string &event, const int turn,
                       const std::string &payload, const std::string_view change_signature )
{
    if( !enabled() || normal_truncated ) {
        return;
    }
    ++tally.decisions;
    last_decision &entry = last[key];
    const std::string signature = change_signature.empty() ? payload : std::string( change_signature );
    if( entry.event == event && entry.signature == signature ) {
        ++entry.repeats;
        ++tally.suppressed_repeats;
        if( entry.first_repeat_turn < 0 ) {
            entry.first_repeat_turn = turn;
        }
        entry.last_repeat_turn = turn;
        if( entry.repeats >= 128 ) {
            flush_repeats( key, entry );
        }
        return;
    }
    flush_repeats( key, entry );
    if( normal_truncated ) {
        return;
    }
    entry = { event, payload, signature, turn, -1, -1, 0 };
    std::ostringstream row;
    row << "{\"event\":" << quote( event ) << ",\"run_id\":" << quote( source.run_id )
        << ",\"game_turn\":" << turn << "," << payload << '}';
    write( row.str() );
}

void recorder::record_edge( const std::string &event, const int turn,
                            const std::string &payload )
{
    if( !enabled() ) {
        return;
    }
    ++tally.decisions;
    std::ostringstream row;
    row << "{\"event\":" << quote( event ) << ",\"run_id\":" << quote( source.run_id )
        << ",\"game_turn\":" << turn << ',' << payload << '}';
    write( row.str(), true );
}

void recorder::closeout()
{
    if( closed || !source.valid() ) {
        return;
    }
    for( auto &[key, entry] : last ) {
        flush_repeats( key, entry );
    }
    closed = true;
}

recorder &native_recorder()
{
    static recorder disabled( {} );
    if( std::getenv( "OPENCLAW_HARNESS_RAID_ACTOR_TRACE" ) == nullptr ) {
        return disabled;
    }
    auto &active = native_storage();
    static binding bound;
    binding current = environment_binding();
    if( !current.valid() ) {
        return disabled;
    }
    if( !active || !( current == bound ) ) {
        active = std::make_unique<recorder>( current );
        bound = std::move( current );
        const selected_npc_scope scope = environment_selected_npcs();
        if( scope.valid() ) {
            std::ostringstream payload;
            payload << "\"trace_group_id\":" << quote( scope.group_id )
                    << ",\"actor_type\":\"npc\",\"selected_npc_ids\":[";
            for( std::size_t index = 0; index < scope.actor_ids.size(); ++index ) {
                if( index > 0 ) {
                    payload << ',';
                }
                payload << scope.actor_ids[index];
            }
            payload << "],\"selection\":\"scenario_numeric_ids\",\"capture_from_turn\":";
            if( scope.from_turn ) {
                payload << *scope.from_turn;
            } else {
                payload << "null";
            }
            payload << ",\"capture_to_turn\":";
            if( scope.to_turn ) {
                payload << *scope.to_turn;
            } else {
                payload << "null";
            }
            active->record( "scenario@" + scope.group_id + ":scope", "raid_trace_scope",
                            to_turns<int>( calendar::turn - calendar::turn_zero ), payload.str() );
        }
    }
    return *active;
}

namespace
{
int selected_npc_id( const Creature *creature, const selected_npc_scope &scope )
{
    const npc *person = dynamic_cast<const npc *>( creature );
    const int id = person == nullptr ? 0 : person->getID().get_value();
    return scope.includes( id ) ? id : 0;
}

void append_identity( std::ostringstream &out, const Creature *creature )
{
    if( creature == nullptr ) {
        out << "null";
        return;
    }
    const tripoint_abs_ms pos = creature->pos_abs();
    out << "{\"type\":" << quote( creature->is_avatar() ? "avatar" :
                                  creature->is_npc() ? "npc" : creature->is_monster() ? "monster" : "other" )
        << ",\"position_abs\":[" << pos.x() << ',' << pos.y() << ',' << pos.z() << ']'
        << ",\"id\":";
    if( const Character *person = creature->as_character() ) {
        out << person->getID().get_value();
    } else {
        out << "null";
    }
    out << ",\"monster_type\":";
    if( const monster *mon = creature->as_monster() ) {
        out << quote( mon->type->id.str() );
    } else {
        out << "null";
    }
    out << '}';
}

void append_selected_operation( std::ostringstream &out, const int selected_id )
{
    for( const bandit_live_world::site_record &site :
         overmap_buffer.global_state.bandit_live_world.sites ) {
        const bandit_live_world::hostile_operation_state &operation = site.active_hostile_operation;
        const auto &ids = operation.reservation.member_ids;
        if( !operation.is_active() || std::none_of( ids.begin(), ids.end(),
        [selected_id]( const character_id id ) {
        return id.get_value() == selected_id;
        } ) ) {
            continue;
        }
        out << ",\"site_id\":" << quote( site.site_id )
            << ",\"operation_id\":" << quote( operation.reservation.activity_id )
            << ",\"generation\":" << operation.reservation.generation
            << ",\"operation_phase\":" << quote( bandit_live_world::to_string( operation.phase ) )
            << ",\"operation_owner\":" << quote( bandit_live_world::to_string( operation.reservation.owner ) )
            << ",\"route_waypoint_index\":" << operation.reservation.waypoint_index
            << ",\"actor_route_waypoint\":" << operation.reservation.actor_route_waypoint
            << ",\"site_search_waypoint\":" << operation.site_search_waypoint
            << ",\"shakedown_pending_branch\":" << quote( operation.shakedown_pending_branch );
        return;
    }
    out << ",\"site_id\":null,\"operation_id\":null,\"generation\":null"
        << ",\"operation_phase\":null,\"operation_owner\":null"
        << ",\"route_waypoint_index\":null,\"actor_route_waypoint\":null"
        << ",\"site_search_waypoint\":null,\"shakedown_pending_branch\":null";
}

bool selected_edge( const Creature *source, const Creature &victim,
                    selected_npc_scope &scope, int &source_id, int &victim_id )
{
    scope = environment_selected_npcs();
    const int turn = to_turns<int>( calendar::turn - calendar::turn_zero );
    if( !scope.includes_turn( turn ) ) {
        return false;
    }
    source_id = selected_npc_id( source, scope );
    victim_id = selected_npc_id( &victim, scope );
    return source_id != 0 || victim_id != 0;
}
} // namespace

std::optional<attack_callback_snapshot> record_attack_callback_entry(
    const npc &victim, const Creature &attacker )
{
    recorder &trace = native_recorder();
    if( !trace.enabled() ) {
        return std::nullopt;
    }
    selected_npc_scope scope;
    int attacker_id = 0;
    int victim_id = 0;
    if( !selected_edge( &attacker, victim, scope, attacker_id, victim_id ) ) {
        return std::nullopt;
    }
    std::ostringstream payload;
    payload << "\"trace_group_id\":" << quote( scope.group_id )
            << ",\"selected_source_npc_id\":" << ( attacker_id ? std::to_string( attacker_id ) : "null" )
            << ",\"selected_victim_npc_id\":" << ( victim_id ? std::to_string( victim_id ) : "null" )
            << ",\"source\":";
    append_identity( payload, &attacker );
    payload << ",\"victim\":";
    append_identity( payload, &victim );
    payload << ",\"attacker_player_ally\":"
            << ( attacker.is_npc() && attacker.as_npc()->is_player_ally() ? "true" : "false" )
            << ",\"attitude_before\":" << static_cast<int>( victim.get_attitude() )
            << ",\"hit_by_player_before\":" << ( victim.hit_by_player ? "true" : "false" );
    // Keep both endpoint contexts: a selected guard can attack an unselected
    // party member, or a selected party member can attack an unselected guard.
    payload << ",\"victim_operation\":{\"npc_id\":" << victim.getID().get_value();
    append_selected_operation( payload, victim.getID().get_value() );
    payload << "},\"source_operation\":{\"npc_id\":";
    const int actual_attacker_id = attacker.is_npc() ? attacker.as_npc()->getID().get_value() : 0;
    payload << ( actual_attacker_id ? std::to_string( actual_attacker_id ) : "null" );
    append_selected_operation( payload, actual_attacker_id );
    payload << '}';
    append_selected_operation( payload, victim_id ? victim_id : attacker_id );
    attack_callback_snapshot result;
    result.payload = payload.str();
    trace.record_edge( "npc_attack_callback", to_turns<int>( calendar::turn - calendar::turn_zero ),
                       result.payload + ",\"edge\":\"entry\"" );
    return result;
}

void record_attack_callback_outcome( const std::optional<attack_callback_snapshot> &entry,
                                     const npc &victim, const bool shakedown_released,
                                     const bool active_covert_scout, const std::string_view anger_branch,
                                     const bool alarm_invoked, const bool alarm_raised )
{
    if( !entry ) {
        return;
    }
    std::ostringstream payload;
    payload << entry->payload << ",\"edge\":\"outcome\""
            << ",\"attitude_after\":" << static_cast<int>( victim.get_attitude() )
            << ",\"hit_by_player_after\":" << ( victim.hit_by_player ? "true" : "false" )
            << ",\"shakedown_released\":" << ( shakedown_released ? "true" : "false" )
            << ",\"active_covert_scout\":" << ( active_covert_scout ? "true" : "false" )
            << ",\"anger_branch\":" << quote( anger_branch )
            << ",\"alarm_invoked\":" << ( alarm_invoked ? "true" : "false" )
            << ",\"alarm_raised\":" << ( alarm_raised ? "true" : "false" )
            << ",\"victim_operation_after\":{\"npc_id\":" << victim.getID().get_value();
    append_selected_operation( payload, victim.getID().get_value() );
    payload << '}';
    native_recorder().record_edge( "npc_attack_callback",
                                   to_turns<int>( calendar::turn - calendar::turn_zero ), payload.str() );
}

void record_applied_damage( const Creature *source, const Creature &victim,
                            const std::string_view body_part, const int hp_before, const int hp_after )
{
    recorder &trace = native_recorder();
    if( !trace.enabled() || hp_after >= hp_before ) {
        return;
    }
    selected_npc_scope scope;
    int source_id = 0;
    int victim_id = 0;
    if( !selected_edge( source, victim, scope, source_id, victim_id ) ) {
        return;
    }
    std::ostringstream payload;
    payload << "\"trace_group_id\":" << quote( scope.group_id )
            << ",\"selected_source_npc_id\":" << ( source_id ? std::to_string( source_id ) : "null" )
            << ",\"selected_victim_npc_id\":" << ( victim_id ? std::to_string( victim_id ) : "null" )
            << ",\"source\":";
    append_identity( payload, source );
    payload << ",\"victim\":";
    append_identity( payload, &victim );
    payload << ",\"body_part\":" << ( body_part.empty() ? "null" : quote( body_part ) )
            << ",\"hp_before\":" << hp_before << ",\"hp_after\":" << hp_after
            << ",\"applied_damage\":" << hp_before - hp_after
            << ",\"damage_kind\":" << quote( damage_victim == &victim && !damage_kind.empty() ?
                    damage_kind : "unspecified_direct" );
    append_selected_operation( payload, source_id ? source_id : victim_id );
    trace.record_edge( "raid_actor_damage", to_turns<int>( calendar::turn - calendar::turn_zero ),
                       payload.str() );
}

void record_confirmed_death( const Creature &victim, const Creature *killer )
{
    recorder &trace = native_recorder();
    if( !trace.enabled() ) {
        return;
    }
    selected_npc_scope scope;
    int killer_id = 0;
    int victim_id = 0;
    if( !selected_edge( killer, victim, scope, killer_id, victim_id ) ) {
        return;
    }
    std::ostringstream payload;
    payload << "\"trace_group_id\":" << quote( scope.group_id )
            << ",\"selected_killer_npc_id\":" << ( killer_id ? std::to_string( killer_id ) : "null" )
            << ",\"selected_victim_npc_id\":" << ( victim_id ? std::to_string( victim_id ) : "null" )
            << ",\"killer\":";
    append_identity( payload, killer );
    payload << ",\"victim\":";
    append_identity( payload, &victim );
    payload << ",\"confirmed\":true";
    append_selected_operation( payload, killer_id ? killer_id : victim_id );
    trace.record_edge( "raid_actor_death", to_turns<int>( calendar::turn - calendar::turn_zero ),
                       payload.str() );
}

void record_sleep_edge( const Character &actor, const std::string_view edge,
                        const std::string_view available_reason )
{
    recorder &trace = native_recorder();
    if( !trace.enabled() ) {
        return;
    }
    const selected_npc_scope scope = environment_selected_npcs();
    const int turn = to_turns<int>( calendar::turn - calendar::turn_zero );
    const int id = selected_npc_id( &actor, scope );
    if( !id || !scope.includes_turn( turn ) ) {
        return;
    }
    std::ostringstream payload;
    payload << "\"trace_group_id\":" << quote( scope.group_id )
            << ",\"npc_id\":" << id << ",\"actor\":";
    append_identity( payload, &actor );
    payload << ",\"edge\":" << quote( edge )
            << ",\"available_reason\":" << quote( available_reason )
            << ",\"cause\":null,\"narcosis\":"
            << ( actor.has_effect( efftype_id( "narcosis" ) ) ? "true" : "false" )
            << ",\"sleep_effect\":"
            << ( actor.has_effect( efftype_id( "sleep" ) ) ? "true" : "false" )
            << ",\"sleepiness\":" << actor.get_sleepiness();
    if( const npc *member = dynamic_cast<const npc *>( &actor ) ) {
        payload << ",\"patrol_order\":" << ( member->has_camp_patrol_order() ? "true" : "false" )
                << ",\"npc_suspend\":" << ( member->has_effect( efftype_id( "npc_suspend" ) ) ? "true" : "false" );
    }
    append_selected_operation( payload, id );
    trace.record_edge( "raid_actor_sleep", turn, payload.str() );
}

void record_alarm_edge( const npc &actor, const npc_alarm &alarm,
                        const std::string_view reason, bool was_sleeping )
{
    recorder &trace = native_recorder();
    if( !trace.enabled() ) {
        return;
    }
    const selected_npc_scope scope = environment_selected_npcs();
    const int turn = to_turns<int>( calendar::turn - calendar::turn_zero );
    if( !scope.includes_turn( turn ) || !selected_npc_id( &actor, scope ) ) {
        return;
    }
    std::ostringstream payload;
    payload << "\"npc_id\":" << actor.getID().get_value()
            << ",\"source_id\":" << alarm.source_id.get_value()
            << ",\"group\":" << quote( alarm.group )
            << ",\"incident\":[" << alarm.incident.x() << ',' << alarm.incident.y() << ','
            << alarm.incident.z() << "]"
            << ",\"until\":" << to_turns<int>( alarm.until - calendar::turn_zero )
            << ",\"reason\":" << quote( reason )
            << ",\"sleep_before\":" << ( was_sleeping ? "true" : "false" )
            << ",\"sleep_after\":" << ( actor.in_sleep_state() ? "true" : "false" )
            << ",\"incapacitated\":" << ( actor.duty_incapacitated() ? "true" : "false" );
    payload << ",\"received_attack\":" << ( alarm.received_attack ?
                                            ( *alarm.received_attack ? "true" : "false" ) : "null" );
    trace.record_edge( "npc_alarm", turn, payload.str() );
}

void record_scout_threat_read( const npc &observer, const Creature &creature,
                               const bandit_live_world::site_record &site,
                               const std::string_view caller, const scout_threat_read &read )
{
    recorder &trace = native_recorder();
    if( !trace.enabled() ) {
        return;
    }
    const selected_npc_scope scope = environment_selected_npcs();
    const int turn = to_turn<int>( calendar::turn );
    if( !scope.includes_turn( turn ) || !selected_npc_id( &observer, scope ) ) {
        return;
    }
    std::ostringstream bytes;
    JsonOut json( bytes );
    json.start_object();
    json.member( "npc_id", observer.getID() );
    json.member( "observer_position", observer.pos_abs() );
    json.member( "creature_position", creature.pos_abs() );
    json.member( "creature_kind", creature.is_monster() ? creature.as_monster()->type->id.str() :
                 "character" );
    json.member( "caller", std::string( caller ) );
    json.member( "native_attitude", read.native_attitude );
    json.member( "threatened_member", read.threatened_member );
    json.member( "distance", read.distance );
    json.member( "approaching_party", read.approaching );
    json.member( "melee_reach", read.melee_reach );
    json.member( "special_range", read.special_range );
    json.member( "route_reachable", read.route_reachable );
    json.member( "requires_response", read.response );
    json.member( "reason", std::string( read.reason ) );
    const auto &outing = site.active_outing;
    json.member( "site_id", site.site_id );
    json.member( "operation_id", outing.activity_id );
    json.member( "generation", outing.generation );
    json.member( "operation_phase", bandit_live_world::to_string( outing.phase ) );
    json.member( "operation_owner", bandit_live_world::to_string( outing.owner ) );
    json.member( "route_waypoint_index", outing.waypoint_index );
    json.member( "actor_route_waypoint", outing.actor_route_waypoint );
    json.member( "handoff_epoch", outing.handoff_epoch );
    json.member( "source_revision", outing.target_lead_revision );
    json.member( "watch_omt", outing.selected_watch_omt );
    json.member( "watch_started_minutes", outing.assessment.observation_started_minutes );
    json.end_object();
    std::ostringstream payload;
    const std::string object = bytes.str();
    payload << object.substr( 1, object.size() - 2 );
    trace.record( std::to_string( observer.getID().get_value() ) + ":scout_threat:" +
                  std::string( caller ) + ":" + creature.pos_abs().to_string(),
                  "scout_perceived_threat", turn, payload.str() );
}

void record_scout_alarm_response( const npc &observer, const npc_alarm &alarm,
                                  const bandit_live_world::site_record &site,
                                  const npc *source, const scout_alarm_response_read &read )
{
    recorder &trace = native_recorder();
    if( !trace.enabled() ) {
        return;
    }
    const selected_npc_scope scope = environment_selected_npcs();
    const int turn = to_turn<int>( calendar::turn );
    if( !scope.includes_turn( turn ) || !selected_npc_id( &observer, scope ) ) {
        return;
    }
    std::ostringstream bytes;
    JsonOut json( bytes );
    json.start_object();
    json.member( "npc_id", observer.getID() );
    json.member( "source_id", alarm.source_id );
    json.member( "incident", alarm.incident );
    json.member( "until", to_turn<int>( alarm.until ) );
    json.member( "received_attack", alarm.received_attack );
    json.member( "source_position",
                 source == nullptr ? std::optional<tripoint_abs_ms>() : source->pos_abs() );
    json.member( "source_available", read.source_available );
    json.member( "source_incapacitated", read.source_incapacitated );
    json.member( "source_flight", read.source_flight );
    json.member( "incident_visible", read.incident_visible );
    json.member( "incident_field", read.incident_field );
    json.member( "source_field", read.source_field );
    json.member( "requires_response", read.response );
    json.member( "reason", std::string( read.reason ) );
    const auto &outing = site.active_outing;
    json.member( "site_id", site.site_id );
    json.member( "operation_id", outing.activity_id );
    json.member( "generation", outing.generation );
    json.member( "operation_phase", bandit_live_world::to_string( outing.phase ) );
    json.member( "operation_owner", bandit_live_world::to_string( outing.owner ) );
    json.member( "route_waypoint_index", outing.waypoint_index );
    json.member( "actor_route_waypoint", outing.actor_route_waypoint );
    json.member( "handoff_epoch", outing.handoff_epoch );
    json.member( "source_revision", outing.target_lead_revision );
    json.member( "watch_omt", outing.selected_watch_omt );
    json.member( "watch_started_minutes", outing.assessment.observation_started_minutes );
    json.end_object();
    std::ostringstream payload;
    const std::string object = bytes.str();
    payload << object.substr( 1, object.size() - 2 );
    trace.record( std::to_string( observer.getID().get_value() ) + ":scout_alarm_response",
                  "scout_alarm_response", turn, payload.str() );
}

} // namespace raid_decision_trace

enum class side : int;

static const activity_id ACT_CAMP_MEAL( "ACT_CAMP_MEAL" );
static const activity_id ACT_CLOSE_TILE( "ACT_CLOSE_TILE" );
static const activity_id ACT_CONSUME( "ACT_CONSUME" );
static const activity_id ACT_CRAFT( "ACT_CRAFT" );
static const activity_id ACT_FIRSTAID( "ACT_FIRSTAID" );
static const activity_id ACT_RELOAD( "ACT_RELOAD" );
static const activity_id ACT_FORAGE( "ACT_FORAGE" );
static const activity_id ACT_HARVEST( "ACT_HARVEST" );
static const activity_id ACT_CAMP_PATROL( "ACT_CAMP_PATROL" );
static const activity_id ACT_MOVE_LOOT( "ACT_MOVE_LOOT" );
static const activity_id ACT_PULP( "ACT_PULP" );
static const activity_id ACT_MULTIPLE_BUTCHER( "ACT_MULTIPLE_BUTCHER" );
static const activity_id ACT_MULTIPLE_CHOP_PLANKS( "ACT_MULTIPLE_CHOP_PLANKS" );
static const activity_id ACT_MULTIPLE_CHOP_TREES( "ACT_MULTIPLE_CHOP_TREES" );
static const activity_id ACT_MULTIPLE_CONSTRUCTION( "ACT_MULTIPLE_CONSTRUCTION" );
static const activity_id ACT_MULTIPLE_CRAFT( "ACT_MULTIPLE_CRAFT" );
static const activity_id ACT_MULTIPLE_DIS( "ACT_MULTIPLE_DIS" );
static const activity_id ACT_MULTIPLE_DISSECT( "ACT_MULTIPLE_DISSECT" );
static const activity_id ACT_MULTIPLE_FARM( "ACT_MULTIPLE_FARM" );
static const activity_id ACT_MULTIPLE_FISH( "ACT_MULTIPLE_FISH" );
static const activity_id ACT_MULTIPLE_READ( "ACT_MULTIPLE_READ" );
static const activity_id ACT_MULTIPLE_STUDY( "ACT_MULTIPLE_STUDY" );
static const activity_id ACT_OPERATION( "ACT_OPERATION" );
static const activity_id ACT_SPELLCASTING( "ACT_SPELLCASTING" );
static const activity_id ACT_START_FIRE( "ACT_START_FIRE" );
static const activity_id ACT_TRY_SLEEP( "ACT_TRY_SLEEP" );
static const activity_id
ACT_VEHICLE_DECONSTRUCTION( "ACT_VEHICLE_DECONSTRUCTION" );
static const activity_id ACT_VEHICLE_REPAIR( "ACT_VEHICLE_REPAIR" );
static const string_id<behavior::node_t> behavior_node_t_npc_decision( "npc_decision" );

static const bionic_id bio_ads( "bio_ads" );
static const bionic_id bio_blade( "bio_blade" );
static const bionic_id bio_chain_lightning( "bio_chain_lightning" );
static const bionic_id bio_claws( "bio_claws" );
static const bionic_id bio_faraday( "bio_faraday" );
static const bionic_id bio_heat_absorb( "bio_heat_absorb" );
static const bionic_id bio_heatsink( "bio_heatsink" );
static const bionic_id bio_hydraulics( "bio_hydraulics" );
static const bionic_id bio_laser( "bio_laser" );
static const bionic_id bio_leukocyte( "bio_leukocyte" );
static const bionic_id bio_nanobots( "bio_nanobots" );
static const bionic_id bio_ods( "bio_ods" );
static const bionic_id bio_painkiller( "bio_painkiller" );
static const bionic_id bio_plutfilter( "bio_plutfilter" );
static const bionic_id bio_radscrubber( "bio_radscrubber" );
static const bionic_id bio_shock( "bio_shock" );
static const bionic_id bio_soporific( "bio_soporific" );

static const damage_type_id damage_bash( "bash" );
static const damage_type_id damage_bullet( "bullet" );
static const damage_type_id damage_cut( "cut" );
static const damage_type_id damage_stab( "stab" );

static const efftype_id effect_asthma( "asthma" );
static const efftype_id effect_bandaged( "bandaged" );
static const efftype_id effect_bite( "bite" );
static const efftype_id effect_bleed( "bleed" );
static const efftype_id effect_bouldering( "bouldering" );
static const efftype_id effect_catch_up( "catch_up" );
static const efftype_id effect_cramped_space( "cramped_space" );
static const efftype_id effect_downed( "downed" );
static const efftype_id effect_disinfected( "disinfected" );
static const efftype_id effect_hit_by_player( "hit_by_player" );
static const efftype_id effect_hypovolemia( "hypovolemia" );
static const efftype_id effect_infected( "infected" );
static const efftype_id effect_lying_down( "lying_down" );
static const efftype_id effect_narcosis( "narcosis" );
static const efftype_id effect_no_sight( "no_sight" );
static const efftype_id effect_npc_fire_bad( "npc_fire_bad" );
static const efftype_id effect_npc_flee_player( "npc_flee_player" );
static const efftype_id
effect_npc_player_still_looking( "npc_player_still_looking" );
static const efftype_id effect_npc_run_away( "npc_run_away" );
static const efftype_id effect_npc_suspend( "npc_suspend" );
static const efftype_id effect_psi_stunned( "psi_stunned" );
static const efftype_id effect_sleep( "sleep" );
static const efftype_id
effect_stumbled_into_invisible( "stumbled_into_invisible" );
static const efftype_id effect_stunned( "stunned" );

static const field_type_str_id field_fd_last_known( "fd_last_known" );

static const flag_id json_flag_FIRESTARTER( "FIRESTARTER" );
static const flag_id json_flag_MARLOSS( "MARLOSS" );

static const item_category_id item_category_food( "food" );

static const itype_id itype_inhaler( "inhaler" );
static const itype_id itype_lsd( "lsd" );
static const itype_id itype_oxygen_tank( "oxygen_tank" );
static const itype_id itype_smoxygen_tank( "smoxygen_tank" );
static const itype_id itype_thorazine( "thorazine" );
static const itype_id itype_water( "water" );
static const itype_id itype_water_clean( "water_clean" );

static const json_character_flag json_flag_CANNOT_ATTACK( "CANNOT_ATTACK" );
static const json_character_flag json_flag_CANNOT_MOVE( "CANNOT_MOVE" );
static const json_character_flag json_flag_GRAB( "GRAB" );
static const json_character_flag json_flag_CANNOT_SLEEP( "CANNOT_SLEEP" );

static const npc_class_id NC_EVAC_SHOPKEEP( "NC_EVAC_SHOPKEEP" );

static const skill_id skill_firstaid( "firstaid" );

static const trait_id trait_IGNORE_SOUND( "IGNORE_SOUND" );
static const trait_id trait_NPC_STASIS( "NPC_STASIS" );
static const trait_id trait_RETURN_TO_START_POS( "RETURN_TO_START_POS" );
static const trait_id trait_SAPROPHAGE( "SAPROPHAGE" );
static const trait_id trait_SAPROVORE( "SAPROVORE" );

static const zone_type_id zone_type_NO_NPC_PICKUP( "NO_NPC_PICKUP" );
static const zone_type_id zone_type_NPC_NO_GO( "NPC_NO_GO" );
static const zone_type_id zone_type_NPC_RETREAT( "NPC_RETREAT" );

static constexpr float MAX_FLOAT = 5000000000.0f;

// TODO: These would be much better using common code or constants from
// character.cpp, which handles the player formatting of thirst/hunger levels.
// Right now we have magic numbers all over the place. ;(

static constexpr int NPC_THIRST_CONSUME  = 40;  // "Thirsty"
static constexpr int NPC_THIRST_COMPLAIN = 80;  // "Very thirsty"
static constexpr int NPC_HUNGER_CONSUME  = 80;  // 50% of what's needed to refuse training.
static constexpr int NPC_HUNGER_COMPLAIN = 160; // The level at which we refuse to do some tasks.
// least a camp serves a hungry NPC, whatever its weight
static constexpr int camp_routine_meal_kcal = 500;

enum npc_action : int {
    npc_undecided = 0,
    npc_pause,
    npc_reload,
    npc_sleep,
    npc_pickup,
    npc_heal,
    npc_use_painkiller,
    npc_drop_items,
    npc_flee,
    npc_melee,
    npc_shoot,
    npc_look_for_player,
    npc_heal_player,
    npc_follow_player,
    npc_follow_embarked,
    npc_talk_to_player,
    npc_mug_player,
    npc_goto_to_this_pos,
    npc_goto_destination,
    npc_avoid_friendly_fire,
    npc_escape_explosion,
    npc_noop,
    npc_reach_attack,
    npc_do_attack,
    npc_approach_enemy,
    npc_check_sighting,
    npc_aim,
    npc_investigate_sound,
    npc_return_to_guard_pos,
    npc_player_activity,
    npc_worker_downtime,
    npc_disengage,
    num_npc_actions
};

namespace
{
const std::vector<bionic_id> defense_cbms = {
    {bio_ads, bio_faraday, bio_heat_absorb, bio_heatsink, bio_ods, bio_shock}
};

const std::vector<bionic_id> health_cbms = {{bio_leukocyte, bio_plutfilter}};

// lightning, laser, blade, claws in order of use priority
const std::vector<bionic_id> weapon_cbms = {
    {bio_chain_lightning, bio_laser, bio_blade, bio_claws}
};

const int avoidance_vehicles_radius = 5;

// A reserved physical departure owns navigation independently of its social
// relationship. Fight remains hostile; payment alone grants paid protection.
bool has_hostile_home_return_order( const npc &who )
{
    const auto &world = overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::site_record *site = nullptr;
    const auto relationship = bandit_live_world::hostile_operation_player_relationship_for(
                                  world, who.getID(), &site );
    if( who.is_dead() || site == nullptr ||
        ( relationship != bandit_live_world::hostile_operation_player_relationship::paid_departure &&
          relationship != bandit_live_world::hostile_operation_player_relationship::combat_released ) ||
        site->active_hostile_operation.phase !=
        bandit_live_world::hostile_operation_phase::returning_home ||
        site->active_hostile_operation.reservation.owner !=
        bandit_live_world::simulation_owner::abstract ||
        !bandit_live_world::current_external_simulation_cursor( *site ) ||
        bandit_live_world::active_operation_duty_site_for( world, who.getID() ) != site ) {
        return false;
    }
    const auto *member = site->find_member( who.getID() );
    return member != nullptr && member->state == bandit_live_world::member_state::outbound &&
           who.is_travelling() && who.has_omt_destination() && who.goal == site->anchor &&
           !who.omt_path.empty() && who.omt_path.front() == site->anchor;
}

// A loaded raider can see the avatar well before it has a target. Preserve
// the issued rally order through that idle decision. Only the later approach
// owns the separate boundary routing rules.
enum class hostile_travel_leg {
    raid_rally,
    approach
};

bool has_hostile_travel_order( const npc &who, const hostile_travel_leg leg )
{
    const auto &world = overmap_buffer.global_state.bandit_live_world;
    const auto *site = bandit_live_world::active_operation_duty_site_for( world, who.getID() );
    if( who.is_dead() || !site || !site->active_hostile_operation.is_active() ) {
        return false;
    }
    const bandit_live_world::hostile_operation_state &op = site->active_hostile_operation;
    const bandit_live_world::active_outing_state &reservation = op.reservation;
    if( leg == hostile_travel_leg::raid_rally ) {
        if( op.operation_kind != bandit_live_world::hostile_operation_kind::raid ||
            !live_bandit_hostile_travelling_to_rally( *site ) || who.goal != op.rally_omt ||
            who.goto_to_this_pos || !reservation.activation.active ) {
            return false;
        }
    } else if( op.phase != bandit_live_world::hostile_operation_phase::approaching ||
               reservation.shared_route.empty() || who.goal != reservation.shared_route.back() ) {
        return false;
    }
    const auto *member = site->find_member( who.getID() );
    return reservation.owner == bandit_live_world::simulation_owner::abstract &&
           bandit_live_world::current_external_simulation_cursor( *site ).has_value() &&
           member && member->state == bandit_live_world::member_state::outbound &&
           !reservation.member_is_resolved( who.getID() ) && who.is_travelling() &&
           who.has_omt_destination() && !who.omt_path.empty() && who.omt_path.front() == who.goal;
}

// An alert remains credible while a scout disengages. Validate only the loaded
// homeward route and its next physical step; this grants no future safety credit.
bool prepare_scout_alarm_homeward_step( npc &who,
                                        const std::optional<tripoint_abs_ms> &homeward_departure )
{
    const auto &world = overmap_buffer.global_state.bandit_live_world;
    const auto relationship = bandit_live_world::read_active_covert_scout_homeward_member(
                                  world, who.getID() );
    const auto *site = bandit_live_world::active_operation_duty_site_for( world, who.getID() );
    map &here = get_map();
    if( !relationship || !site || site->active_outing.kind !=
        bandit_live_world::outing_kind::structural_sortie || site->active_outing.job_type != "scout" ||
        !bandit_live_world::scout_phase_requires_homeward_only(
            relationship->phase ) || !who.has_active_faction_alarm() ||
        !who.is_travelling() || who.goal != relationship->egress_omt ||
        who.omt_path.empty() || who.get_ai_guard_pos() == who.pos_abs() ||
        who.duty_incapacitated() ||
        who.has_flag( json_flag_CANNOT_MOVE ) || who.in_sleep_state() ||
        who.has_effect( effect_downed ) || who.has_effect( effect_stunned ) ||
        who.has_effect( effect_psi_stunned ) ) {
        return false;
    }
    const npc *source = g->find_npc( who.faction_alarm->source_id );
    const auto fleeing = []( const npc & member ) {
        return member.get_attitude() == NPCATT_FLEE || member.get_attitude() == NPCATT_FLEE_TEMP ||
               member.has_effect( effect_npc_flee_player ) || member.has_effect( effect_npc_run_away );
    };
    // A loaded authenticated source preserves a received warning even when
    // the incident is out of sight. Move away from that known location rather
    // than declaring it clear; native current combat/flight/fields still win.
    if( !source || !source->is_active() || source->is_dead() || source->duty_incapacitated() ||
        fleeing( who ) || fleeing( *source ) ||
        !here.inbounds( who.faction_alarm->incident ) ||
        !here.inbounds( source->pos_abs() ) ||
        source->sees_dangerous_field( source->pos_bub() ) ||
        source->sees_dangerous_field( here.get_bub( who.faction_alarm->incident ) ) ||
        who.sees_dangerous_field( who.pos_bub() ) ||
        ( source->current_target() && source->get_ai_danger() > 0 ) ) {
        return false;
    }
    const auto valid_homeward_path = [&]( const std::vector<tripoint_bub_ms> &route ) {
        const tripoint_abs_ms next = here.get_abs( route.front() );
        // Retained knowledge does not make a safe sideways or inward detour
        // an immediate threat. Current creatures and hazards are checked below.
        if( !who.can_move_to_ignoring_danger( route.front(), false ) ) {
            return false;
        }
        for( const npc *observer : {
                 static_cast<const npc *>( &who ), source
             } ) {
            for( const Creature *creature : observer->get_visible_creatures( MAX_VIEW_DISTANCE ) ) {
                if( creature != observer && !creature->is_dead_state() &&
                    observer->attitude_to( *creature ) == Creature::Attitude::HOSTILE &&
                    ( rl_dist( who.pos_abs(), creature->pos_abs() ) <= 1 ||
                      trig_dist( next.raw(), creature->pos_abs().raw() ) <=
                      trig_dist( who.pos_abs().raw(), creature->pos_abs().raw() ) ) ) {
                    return false;
                }
            }
        }
        // Keep the existing pair ownership/cohesion and target non-reentry limits.
        for( const character_id id : site->active_outing.member_ids ) {
            if( id == who.getID() || site->active_outing.member_is_resolved( id ) ) {
                continue;
            }
            const npc *partner = g->find_npc( id );
            const bool reunion_endpoint = partner && homeward_departure &&
                                          project_to<coords::omt>( *homeward_departure ) == partner->pos_abs_omt() &&
                                          rl_dist( *homeward_departure, partner->pos_abs() ) <=
                                          bandit_live_world::local_pair_cohesion_radius();
            if( !partner || !partner->is_active() || partner->is_dead() ||
                !bandit_live_world::read_active_covert_scout_homeward_member( world, id ) ||
                ( !reunion_endpoint &&
                  rl_dist( next, partner->pos_abs() ) > bandit_live_world::local_pair_cohesion_radius() &&
                  rl_dist( next, partner->pos_abs() ) >= rl_dist( who.pos_abs(), partner->pos_abs() ) ) ) {
                return false;
            }
        }
        const auto avoid = who.get_path_avoid();
        const tripoint_bub_ms step = route.front();
        const trap &candidate = here.tr_at( step );
        if( avoid( step ) || who.sees_dangerous_field( step ) ||
            ( candidate.can_see( step, who ) && !candidate.is_benign() ) ) {
            return false;
        }
        // Non-reentry is a route identity constraint. Sensed physical hazards are
        // checked only at the next step, then reassessed at the next native action.
        return std::all_of( route.begin(), route.end(), [&]( const tripoint_bub_ms & point ) {
            const auto omt = project_to<coords::omt>( here.get_abs( point ) );
            const auto distance = bandit_live_world::target_footprint_watch_distance(
                                      omt, relationship->target_footprint );
            return here.inbounds( point ) && distance &&
                   *distance >= relationship->minimum_target_distance &&
                   ( omt == who.pos_abs_omt() ||
                     std::find( relationship->forbidden_route_omts.begin(),
                                relationship->forbidden_route_omts.end(), omt ) ==
                     relationship->forbidden_route_omts.end() );
        } );
    };
    if( homeward_departure ) {
        if( !here.inbounds( *homeward_departure ) || who.pos_abs() == *homeward_departure ) {
            return false;
        }
        auto route = here.route( who.pos_bub(),
                                 pathfinding_target::point( here.get_bub( *homeward_departure ) ),
                                 who.get_pathfinding_settings( false ), who.get_path_avoid() );
        while( !route.empty() && route.front() == who.pos_bub() ) {
            route.erase( route.begin() );
        }
        if( route.empty() || !valid_homeward_path( route ) ) {
            return false;
        }
        who.path = std::move( route );
        return true;
    }
    return who.prepare_omt_destination_path( valid_homeward_path );
}

bool live_bandit_hot_defended_doorstep_pickup_blocked( const npc &who )
{
    if( who.is_player_ally() || who.is_dead() ) {
        return false;
    }

    const avatar &u = get_avatar();
    const bool near_player_camp = overmap_buffer.find_camp( u.pos_abs_omt().xy() ).has_value() ||
                                  !overmap_buffer.get_camps_near( u.pos_abs_sm(), 24 ).empty();
    if( !near_player_camp ) {
        return false;
    }

    const bandit_live_world::world_state &world = overmap_buffer.global_state.bandit_live_world;
    if( world.sites.empty() ) {
        return false;
    }

    const character_id who_id = who.getID();
    for( const bandit_live_world::site_record &site : world.sites ) {
        if( !site.active_outing.is_active() ||
            site.active_outing.owner != bandit_live_world::simulation_owner::local ||
            site.active_outing.member_ids.empty() ) {
            continue;
        }
        const bandit_live_world::member_record *member = site.find_member( who_id );
        if( member == nullptr ) {
            continue;
        }
        if( std::find( site.active_outing.member_ids.begin(), site.active_outing.member_ids.end(),
                       who_id ) == site.active_outing.member_ids.end() ) {
            continue;
        }
        if( site.active_outing.member_is_resolved( who_id ) ) {
            continue;
        }

        map &here = get_map();
        bandit_live_world::local_gate_input input;
        input.basecamp_or_camp_scene = true;
        input.local_threat = 3;
        input.local_opportunity = 2;
        input.standoff_distance = rl_dist( who.pos_abs_omt(), u.pos_abs_omt() );
        input.current_exposure = get_player_view().sees( here, who.pos_bub( here ) );
        input.recent_exposure = input.current_exposure;
        input.local_contact_established = input.standoff_distance <= 1 ||
                                          member->state == bandit_live_world::member_state::local_contact;
        const bandit_live_world::local_gate_decision decision =
            bandit_live_world::choose_local_gate_posture( site, input );
        if( bandit_live_world::hot_defended_doorstep_blocks_pickup( site, input, decision, who_id ) ) {
            add_msg_debug( debugmode::DF_NPC_ITEMAI,
                           "%s skips item pickup on hot defended doorstep: site=%s posture=%s standoff=%d exposed=%s",
                           who.get_name(), site.site_id,
                           bandit_live_world::to_string( decision.posture ), input.standoff_distance,
                           input.current_exposure ? "yes" : "no" );
            return true;
        }
    }

    return false;
}

bool good_for_pickup( const item &it, npc &who, const tripoint_bub_ms &there )
{
    return ( who.can_take_that( it ) || who.can_empty_for_pickup( it ) ) &&
           who.wants_take_that( it ) &&
           who.would_take_that( it, there );
}

bool good_for_llm_targeted_pickup( const item &it, npc &who,
                                   const tripoint_bub_ms &there )
{
    if( craft_reservation::contains_reserved( it ) || craft_reservation::contains_live_craft( it ) ) {
        return false;
    }
    const bool can_carry_wear_or_wield = who.can_take_that( it ) ||
                                         who.can_wear( it ).success() ||
                                         who.can_wield( it ).success();
    return can_carry_wear_or_wield && who.would_take_that( it, there );
}

} // namespace

static std::string npc_action_name( npc_action action );

static void print_action( const char *prepend, npc_action action );

static bool compare_sound_alert( const dangerous_sound &sound_a,
                                 const dangerous_sound &sound_b );

static const vehicle *player_moving_vehicle_for_follow()
{
    const Character &player = get_player_character();
    if( !player.in_vehicle ) {
        return nullptr;
    }
    const optional_vpart_position vp = get_map().veh_at( player.pos_bub() );
    if( !vp ) {
        return nullptr;
    }
    const vehicle &veh = vp->vehicle();
    return veh.velocity != 0 ? &veh : nullptr;
}

static bool scheduled_npc_is_off_shift( const npc &who )
{
    if( who.myclass.is_null() ) {
        return false;
    }
    const auto &[shift_start, shift_end] = who.myclass.obj().get_work_hours();
    if( shift_start == 0 && shift_end == 24 ) {
        return false;
    }
    const int hour = to_hours<int>( time_past_midnight( calendar::turn ) );
    return !is_within_work_hours( hour, shift_start, shift_end );
}

static bool npc_has_active_camp_patrol_runtime( const npc &who )
{
    if( !who.assigned_camp || who.job.get_priority_of_job( ACT_CAMP_PATROL ) <= 0 ) {
        return false;
    }
    if( const std::optional<basecamp *> camp =
            overmap_buffer.find_camp( who.assigned_camp->xy() );
        camp && *camp ) {
        return ( *camp )->get_current_patrol_runtime( who.getID(), calendar::turn ).has_value();
    }
    return false;
}

bool compare_sound_alert( const dangerous_sound &sound_a,
                          const dangerous_sound &sound_b )
{
    if( sound_a.type != sound_b.type ) {
        return sound_a.type < sound_b.type;
    }
    return sound_a.volume < sound_b.volume;
}

// Threat assessment only checks intervening obstacles. The attack itself
// checks occupants and friendly fire against the live scene.
static bool clear_threat_line( const map &here, const tripoint_bub_ms &from,
                               const tripoint_bub_ms &to, tripoint_bub_ms *obstacle = nullptr )
{
    bool clear = true;
    bresenham( from, to, 0, 0, [&]( const tripoint_bub_ms & p ) {
        clear = p == to || here.passable( p );
        if( !clear && obstacle ) {
            *obstacle = p;
        }
        return clear;
    } );
    return clear;
}

static float directional_threat( const std::array<float, npc_threat_dir.size()> &threat_map,
                                 direction dir );

// A direct scout's emergency step may separate the pair, but it does not
// authorize entry into the protected footprint or a forbidden return OMT.
static bool scout_escape_allowed( const npc &who, const tripoint_bub_ms &step,
                                  const std::optional<bandit_live_world::covert_scout_relationship_read> &route )
{
    const auto to = project_to<coords::omt>( get_map().get_abs( step ) );
    if( !route || to == who.pos_abs_omt() ) {
        return true;
    }
    const auto from_distance = bandit_live_world::target_footprint_watch_distance(
                                   who.pos_abs_omt(), route->target_footprint );
    const auto distance = bandit_live_world::target_footprint_watch_distance( to,
                          route->target_footprint );
    return from_distance && distance &&
           *distance >= std::min( *from_distance, route->minimum_target_distance ) &&
           std::find( route->forbidden_route_omts.begin(), route->forbidden_route_omts.end(), to ) ==
           route->forbidden_route_omts.end();
}

// A distant safe endpoint can still begin with a step *toward* an imminent
// blast. Prefer an immediately improving, unoccupied exit when one exists.
// Retain the native escape planner for obstructions and indirect routes.
static std::optional<tripoint_bub_ms> immediate_escape_step( const npc &who,
        const std::vector<sphere> &hazards )
{
    if( hazards.empty() ) {
        return std::nullopt;
    }
    map &here = get_map();
    const auto origin = who.pos_bub();
    const auto avoid = who.get_path_avoid();
    const auto route = who.get_bandit_live_world_projection_lease().present ?
                       bandit_live_world::read_active_covert_scout_homeward_member(
                           overmap_buffer.global_state.bandit_live_world, who.getID() ) : std::nullopt;
    std::optional<tripoint_bub_ms> best;
    int best_cost = std::numeric_limits<int>::max();
    for( const auto &step : here.points_in_radius( origin, 1 ) ) {
        if( step == origin || step.z() != origin.z() || !here.inbounds( step ) ||
            !here.passable_through( step ) || avoid( step ) || who.sees_dangerous_field( step ) ||
            !who.can_move_to_ignoring_danger( step, true ) || !scout_escape_allowed( who, step, route ) ) {
            continue;
        }
        const trap &risk = here.tr_at( step );
        if( !risk.is_benign() && risk.can_see( step, who ) ) {
            continue;
        }
        if( std::any_of( hazards.begin(), hazards.end(), [&]( const sphere &s ) {
            return rl_dist( step.raw(), s.center ) <= rl_dist( origin.raw(), s.center );
        } ) ) {
            continue;
        }
        const int cost = here.combined_movecost( origin, step );
        if( cost > 0 && cost < best_cost ) {
            best = step;
            best_cost = cost;
        }
    }
    return best;
}

// Tracking the leader can continue during self-assigned work. This exception
// does not make an occupied actor available for a movement or attack.
bool npc_tactics::following_leader( const npc &who, bool observing )
{
    return who.get_attitude() == NPCATT_FOLLOW &&
           !who.rules.has_flag( ally_rule::hold_the_line ) && who.mission == NPC_MISSION_NULL &&
           who.is_player_ally() && who.can_follow_player_now() && !who.in_vehicle &&
           !who.is_mounted() && !who.is_stationary() && !who.get_guard_post() &&
           ( !who.activity || ( observing && who.activity.id() == ACT_PULP && who.pulp_location ) ) &&
           !who.assigned_camp && !who.has_omt_destination() && !who.goto_to_this_pos &&
           !who.has_destination() && !who.has_destination_activity() && !who.has_companion_mission() &&
           !who.has_active_operation_duty() && !who.has_active_llm_action_status();
}

// Voluntary formation is only appropriate outside contact. In particular,
// a Free Fire veto is not evidence that an occupied escape route can wait.
static bool quiet_formation( const npc &who, const npc_short_term_cache &cache )
{
    return cache.hostile_guys.empty() && who.mem_combat.assess_enemy == 0 &&
           who.mem_combat.panic == 0 && !who.current_target() &&
           cache.dangerous_explosives.empty() && !who.has_effect( effect_npc_fire_bad ) &&
           !who.sees_dangerous_field( who.pos_bub() );
}

static bool following_close( const npc &who )
{
    return who.rules.has_flag( ally_rule::follow_close ) && npc_tactics::following_leader( who, false );
}

static bool wielding_firearm( const npc &who )
{
    const auto weapon = who.get_wielded_item();
    return weapon && weapon->is_gun();
}

// Hold Fire still permits an actual melee attack when in reach.
static bool holding_fire_with_gun( const npc &who )
{
    return !who.rules.has_flag( ally_rule::use_guns ) && wielding_firearm( who );
}

// Use only personally observed contacts. A voluntary regroup can
// change formation but must never become a melee pursuit.
static int contacts_at( const npc_short_term_cache &cache, const tripoint_bub_ms &p )
{
    return std::count_if( cache.hostile_guys.begin(), cache.hostile_guys.end(),
    [&]( const weak_ptr_fast<Creature> &weak ) {
        const auto foe = weak.lock();
        return foe && rl_dist( p, foe->pos_bub() ) <= 1;
    } );
}

static bool open_escort_step( const npc &who, const tripoint_bub_ms &p )
{
    const map &here = get_map();
    return rl_dist( who.pos_bub(), p ) == 1 && npc_local_combat::legal_step( who, p ) &&
           here.has_floor_or_water( p ) && !here.has_flag( ter_furn_flag::TFLAG_DOOR, p ) &&
           !who.sees_dangerous_field( p );
}

// A regroup beside the leader must leave their cardinal exits open
// and must not put a follower into a new melee.
static std::optional<tripoint_bub_ms> free_escort_flank( const npc &who,
        const npc_short_term_cache &cache, const tripoint_bub_ms &dest )
{
    for( const auto &p : get_map().points_in_radius( dest, 1 ) ) {
        if( p.x() != dest.x() && p.y() != dest.y() && open_escort_step( who, p ) &&
            contacts_at( cache, p ) == 0 ) {
            return p;
        }
    }
    return std::nullopt;
}

// Choose a square on the threat side of the formation. Return the current
// square to hold, or nullopt to let the normal combat decision run.
static std::optional<tripoint_bub_ms> withdrawal_position( const npc &who,
        const npc_short_term_cache &cache, const Creature *target, const tripoint_bub_ms &dest )
{
    const map &here = get_map();
    const auto &local = *who.local_combat;
    const auto &seen = *local.approach_seen;
    const bool stopped = local.leader_step == point::zero;
    const auto origin = who.pos_bub();
    const auto foe = here.get_bub( seen.at );
    const int distance = rl_dist( origin, foe );
    const int gap = rl_dist( origin, dest );
    const int leader_distance = rl_dist( dest, foe );
    // A held follower can spend an otherwise idle turn trying to break
    // free. Stay beside the leader, avoid all visible contacts and leave
    // guns and reach weapons to the normal attack decision.
    if( seen.nearest == 1 && gap == 1 && stopped && !seen.shooter &&
        local.leader_since < calendar::turn && target && !who.is_adjacent( target, true ) &&
        who.has_flag( json_flag_GRAB ) && !get_player_character().has_flag( json_flag_GRAB ) &&
        who.rules.engagement == combat_engagement::FREE_FIRE &&
        !who.rules.has_flag( ally_rule::forbid_engage ) && contacts_at( cache, origin ) > 1 ) {
        const auto weapon = who.get_wielded_item();
        if( !weapon || ( !weapon->is_gun() && !weapon->active && weapon->reach_range( who ).first == 1 ) ) {
            for( const tripoint_bub_ms &p : here.points_in_radius( origin, 1 ) ) {
                if( rl_dist( dest, p ) == 1 && open_escort_step( who, p ) && contacts_at( cache, p ) == 0 ) {
                    return p;
                }
            }
        }
    }
    // A slower follower can come into contact while still paying
    // for the previous step. If the leader has pulled ahead and
    // our target is still out of reach, allow a clean break.
    const bool in_contact = seen.nearest <= 1;
    if( in_contact && ( gap <= 1 || who.has_flag( json_flag_GRAB ) ||
                        ( target && who.is_adjacent( target, true ) ) ) ) {
        return std::nullopt;
    }
    // The last pursuer may be gone while an earlier voluntary
    // retreat is still in effect. Do not walk away from a stopped
    // leader on the strength of stationary, distant contacts.
    if( !seen.closing && !seen.shooter && seen.nearest > 2 * rest_watch_radius &&
        gap <= 2 && stopped && who.has_effect( effect_npc_run_away ) ) {
        return origin;
    }
    // Once contact is imminent a flank beside the leader is
    // preferable to letting the whole front close on us alone.
    const bool flank = seen.nearest <= rest_watch_radius && stopped &&
                       ( !seen.shooter || distance >= leader_distance );
    // Stay beside the leader during a lone approach. The crowd
    // may still be a long way behind this particular pursuer.
    if( gap == 1 && stopped && !seen.shooter &&
        distance <= leader_distance && distance <= 2 * rest_watch_radius &&
        who.hp_percentage() > 50 && !who.rules.has_flag( ally_rule::forbid_engage ) ) {
        int immediate = 0;
        for( const auto &weak : cache.hostile_guys ) {
            const auto body = weak.lock();
            if( body && rl_dist( body->pos_bub(), origin ) <= distance + 2 &&
                ++immediate == 2 ) {
                break;
            }
        }
        if( immediate == 1 ) {
            return origin;
        }
    }
    // While the leader pauses, keep some room to intercept an
    // attacker. Don't collapse both fighters onto the same square.
    if( stopped && gap <= 2 &&
        distance < leader_distance && seen.nearest > 3 && gap > 0 &&
        ( gap == 1 || !seen.shooter ) &&
        local.stepped + 2_turns >= calendar::turn ) {
        return origin;
    }
    std::optional<tripoint_bub_ms> best;
    int best_cost = INT_MAX;
    for( const tripoint_bub_ms &p : here.points_in_radius( origin, 1 ) ) {
        const int next = rl_dist( p, dest );
        const int separation = rl_dist( p, foe );
        // When falling behind, compare actual separation before
        // discarding a clear step that catches up with the leader.
        const bool closing_gap = gap > 2 && next < gap && separation == distance &&
                                 distance > 1 && trigdist &&
                                 trig_dist( p, foe ) > trig_dist( origin, foe ) &&
                                 contacts_at( cache, p ) == 0;
        if( next == 0 || next > std::max( 2, gap ) ||
            ( separation <= distance && !closing_gap ) || separation > leader_distance ||
            ( separation == leader_distance && ( !flank || next != 1 ) ) ||
            p == dest + local.leader_step || !open_escort_step( who, p ) ||
            ( in_contact && ( next >= gap || contacts_at( cache, p ) != 0 ) ) ) {
            continue;
        }
        const int cost = here.combined_movecost( origin, p ) + 100 * next;
        if( cost < best_cost ) {
            best = p;
            best_cost = cost;
        }
    }
    if( !best && !in_contact && gap <= 2 && distance <= leader_distance &&
        local.stepped + 4_turns >= calendar::turn ) {
        // There is no better step on the threat side of the
        // formation. Don't leave the leader between us and it.
        return origin;
    }
    return best;
}

// Under gunfire a melee escort can leave the leader a straight way out.
// Only trade among steps tied by the normal retreat safety assessment.
static tripoint_bub_ms leave_exit_open( const npc &who, const npc_short_term_cache &cache,
                                        const tripoint_bub_ms &leader, const std::vector<tripoint_bub_ms> &choices,
                                        const tripoint_bub_ms &chosen )
{
    if( who.rules.engagement != combat_engagement::FREE_FIRE ||
        who.rules.has_flag( ally_rule::forbid_engage ) || who.has_flag( json_flag_GRAB ) ||
        !cache.dangerous_explosives.empty() || contacts_at( cache, who.pos_bub() ) > 0 ||
        contacts_at( cache, leader ) > 0 ) {
        return chosen;
    }
    if( wielding_firearm( who ) ) {
        return chosen;
    }
    std::optional<tripoint_bub_ms> shooter;
    for( const auto &weak : cache.hostile_guys ) {
        const auto body = weak.lock();
        if( const auto *foe = body ? body->as_character() : nullptr ) {
            npc_tactics::note_shooter( who.pos_bub(), *foe, shooter );
        }
    }
    if( shooter ) {
        for( const auto &p : choices ) {
            if( p.x() != leader.x() && p.y() != leader.y() && rl_dist( leader, p ) <= 2 &&
                rl_dist( p, *shooter ) >= rl_dist( chosen, *shooter ) &&
                open_escort_step( who, p ) && contacts_at( cache, p ) == 0 ) {
                return p;
            }
        }
    }
    return chosen;
}

static bool partner_in_contact( const npc &who, const Character &leader,
                                const npc_short_term_cache &cache, const Creature *covered = nullptr )
{
    if( !who.local_combat || who.local_combat->leader_seen != calendar::turn ||
        who.local_combat->leader_step != point::zero ||
        cache.friends.size() > npc_tactics::max_contacts ) {
        return false;
    }
    // If both the leader and the other escort face contact, the
    // unengaged escort can finish regrouping on a clear diagonal.
    // Never use a distant partner to justify leaving the leader.
    const bool relieve = !covered && !wielding_firearm( who ) &&
                         rl_dist( who.pos_bub(), leader.pos_bub() ) == 2 &&
                         leader.has_flag( json_flag_GRAB ) && contacts_at( cache, leader.pos_bub() ) > 0;
    for( const auto &weak : cache.friends ) {
        const auto body = weak.lock();
        const npc *other = body ? body->as_npc() : nullptr;
        if( !other || other == &who ||
            ( !leader.is_adjacent( other, false ) &&
              ( !relieve || rl_dist( other->pos_bub(), leader.pos_bub() ) > 2 ) ) ||
            !who.sees( get_map(), *other ) || !following_close( *other ) ) {
            continue;
        }
        // A pressed partner can need help under any order. Count them
        // as cover for a withdrawal only when they can meet this foe.
        if( covered ) {
            // The scheduler grants speed immediately before each
            // actor moves. A partner at zero can still act this turn.
            // Don't count on one recovering from a previous action.
            if( other->get_moves() >= 0 && !other->rules.has_flag( ally_rule::forbid_engage ) &&
                other->rules.engagement == combat_engagement::FREE_FIRE &&
                other->is_adjacent( covered, true ) && !other->has_flag( json_flag_CANNOT_ATTACK ) &&
                !other->is_dead_state() && !other->in_sleep_state() && !other->duty_incapacitated() &&
                other->sees( get_map(), *covered ) ) {
                return true;
            }
            continue;
        }
        for( const auto &contact : cache.hostile_guys ) {
            const auto foe = contact.lock();
            if( foe && other->is_adjacent( foe.get(), false ) ) {
                return true;
            }
        }
    }
    return false;
}

// Fear carries across assessments, the current balance of danger does not.
// Use the odds already evaluated by this actor, only for actual panic.
// A voluntary reposition or an unrelated effect is not an emergency sprint.
static float flight_intensity( const npc &who )
{
    const npc_combat_memory_cache &m = who.mem_combat;
    if( m.repositioning || m.panic <= 0 || m.assessment_before_repos <= 0 ||
        !who.has_effect( effect_npc_run_away ) ) {
        return m.panic;
    }
    // An alarm can add at most one point. Only accumulated fear beyond
    // that initial reaction is amplified by the current odds. Never feed
    // this motor estimate back into the clock or the next assessment.
    const float odds = m.assess_enemy / ( m.assess_ally + 0.5f );
    return 1.0f + ( m.panic - 1 ) * std::max( 1.0f, odds );
}

// A lone melee escort has reached the edge of the formation. While
// the leader remains there, keep a free flank facing the pursuit. Never
// advance to get this position or wait here under observed ranged fire.
static bool keep_open_flank( const npc &who, const Character &leader,
                             const npc_short_term_cache &cache, int gap )
{
    const auto &local = who.local_combat;
    const auto at = who.pos_bub();
    const auto dest = leader.pos_bub();
    if( leader.activity || gap > who.follow_distance() || at.x() == dest.x() || at.y() == dest.y() ||
        !local || local->leader_seen != calendar::turn || local->leader_step != point::zero ||
        local->leader_since + 2_turns > calendar::turn || wielding_firearm( who ) ||
        !cache.dangerous_explosives.empty() || cache.friends.size() > npc_tactics::max_contacts ) {
        return false;
    }
    const Creature *foe = who.current_target();
    const monster *threat = foe ? foe->as_monster() : nullptr;
    const map &here = get_map();
    if( !threat || threat->is_ranged_attacker() || !who.sees( here, *threat ) ||
        rl_dist( at, threat->pos_bub() ) >= rl_dist( dest, threat->pos_bub() ) ) {
        return false;
    }
    for( const auto &weak : cache.hostile_guys ) {
        const auto body = weak.lock();
        const monster *other = body ? body->as_monster() : nullptr;
        if( !other || other->is_ranged_attacker() ) {
            return false;
        }
    }
    for( const auto &weak : cache.friends ) {
        const auto body = weak.lock();
        const npc *other = body ? body->as_npc() : nullptr;
        // The last companion through a door can still be paying
        // for it. They remain part of the group while catching up.
        if( other && other != &who && other->is_player_ally() &&
            ( other->get_attitude() == NPCATT_FOLLOW || other->activity.id() == ACT_CLOSE_TILE ) &&
            other->rules.has_flag( ally_rule::follow_close ) &&
            !other->is_dead_state() && who.sees( here, *other ) ) {
            return false;
        }
    }
    return true;
}

// The highest-rated threat can be well behind an attacker at the
// leader. Decide whether this interruption calls for nearby help.
static bool cover_during_stop( const npc &who, const Character &leader,
                               const npc_short_term_cache &cache, int gap )
{
    if( leader.activity.id() == ACT_FIRSTAID ) {
        return true;
    }
    // A close melee escort can reach a pinned leader in one step.
    if( leader.activity.id() == ACT_RELOAD ) {
        return gap <= 2 && leader.has_flag( json_flag_GRAB ) && !wielding_firearm( who );
    }
    // A missed sighting alone does not establish a stop.
    const auto &local = who.local_combat;
    if( leader.activity || !local || local->leader_seen != calendar::turn ||
        local->leader_step != point::zero || local->leader_since >= calendar::turn ||
        gap > who.follow_distance() || !cache.dangerous_explosives.empty() ) {
        return false;
    }
    // A loud gun under silent orders cannot cover the leader from afar.
    // After a sustained stop other gunners can keep the follow distance.
    const auto weapon = who.get_wielded_item();
    return weapon && weapon->is_gun() &&
           ( ( who.rules.has_flag( ally_rule::use_silent ) && !weapon->is_silent() ) ||
             ( gap == who.follow_distance() && local->leader_since + 2_turns <= calendar::turn ) );
}

tripoint_bub_ms npc::good_escape_direction( bool include_pos )
{
    map &here = get_map();
    // if NPC is repositioning rather than fleeing, they do smarter things
    add_msg_debug( debugmode::DF_NPC_MOVEAI,
                   "<color_brown>good_escape_direction</color> activated by %s",
                   name );

    // To do: Eventually careful_retreat should determine if NPC will go to
    // previously identified safe locations.  For now it just sends them to a
    // retreat zone if one exists.
    const float intensity = flight_intensity( *this );
    bool careful_retreat = mem_combat.repositioning || intensity == 0;
    if( !careful_retreat ) {
        careful_retreat = intensity < 10 + personality.bravery + get_int();
        if( !careful_retreat ) {
            add_msg_debug( debugmode::DF_NPC_MOVEAI,
                           "%s is panicking too much to use retreat zones and stuff.",
                           name );
        } else {
            add_msg_debug( debugmode::DF_NPC_MOVEAI,
                           "%s is running away but still being smart about it.", name );
        }
    }
    // if not, consider regrouping on the player if they're getting far away.
    // in the future this should run to the strongest nearby ally, remembered in
    // mem_combat or cached.
    bool run_to_friend = mem_combat.repositioning || intensity == 0;
    if( !run_to_friend ) {
        run_to_friend = intensity < 10 + personality.bravery + op_of_u.trust;
    }
    if( path.empty() && careful_retreat ) {
        add_msg_debug(
            debugmode::DF_NPC_MOVEAI,
            "%s doesn't already have an escape path.  Checking for retreat zone.",
            name );
        zone_type_id retreat_zone = zone_type_NPC_RETREAT;
        const tripoint_abs_ms abs_pos = pos_abs();
        const zone_manager &mgr = zone_manager::get_manager();
        std::optional<tripoint_abs_ms> retreat_target =
            mgr.get_nearest( retreat_zone, abs_pos, MAX_VIEW_DISTANCE, fac_id );
        // if there is a retreat zone in range, go there

        if( retreat_target && *retreat_target != abs_pos ) {
            add_msg_debug( debugmode::DF_NPC_MOVEAI,
                           "<color_light_gray>%s is "
                           "</color><color_brown>repositioning</color> to %s",
                           name, here.get_bub( *retreat_target ).to_string_writable() );
            update_path( here.get_bub( *retreat_target ) );
        }
        if( !path.empty() ) {
            return path[0];
        } else {
            add_msg_debug(
                debugmode::DF_NPC_MOVEAI,
                "<color_light_gray>%s did not detect a zone to reposition to, or is "
                "too panicked.  Checking to see if there's an ally.</color>",
                name );
        }
    } else if( path.empty() && run_to_friend && is_player_ally() ) {
        Character &player_character = get_player_character();
        int dist = rl_dist( pos_bub(), player_character.pos_bub() );
        int def_radius =
            rules.has_flag( ally_rule::follow_close ) ? follow_distance() : 6;
        if( dist > def_radius ) {
            add_msg_debug(
                debugmode::DF_NPC_MOVEAI,
                "<color_light_gray>%s is repositioning closer to</color> you", name );
            tripoint_bub_ms destination = get_player_character().pos_bub();
            int loop_avoider = 0;
            while( !can_move_to( destination ) && loop_avoider < 10 ) {
                destination.x() += rng( -2, 2 );
                destination.y() += rng( -2, 2 );
                loop_avoider += 1;
            }
            update_path( destination );
            if( loop_avoider == 10 ) {
                add_msg_debug(
                    debugmode::DF_NPC_MOVEAI,
                    "<color_red>%s had to break out of an infinite loop when looking "
                    "for a good escape destination</color>.  This might not be that "
                    "big a deal but if you're seeing this a lot, there might be "
                    "something wrong in good_escape_direction().",
                    name );
            }
        }
    } else {
        add_msg_debug( debugmode::DF_NPC_MOVEAI,
                       "<color_light_gray>%s couldn't find anywhere preset to "
                       "reposition to.  Looking for a random location.</color>",
                       name );
    }

    std::vector<tripoint_bub_ms> candidates;

    // A controlled withdrawal should still converge on a visible leader.
    // Prefer a step that closes the gap without giving up separation from
    // any close pursuer. Explicit retreat routes and panic take priority.
    const Character &leader = get_player_character();
    const bool lost = local_combat && local_combat->leader_seen == calendar::before_time_starts &&
                      local_combat->leader_at != tripoint_abs_ms::invalid;
    const auto dest = lost ? here.get_bub( local_combat->leader_at ) : leader.pos_bub();
    const int gap = rl_dist( pos_bub(), dest );
    const bool regroup = !include_pos && path.empty() && run_to_friend && mem_combat.panic == 0 &&
                         posz() == dest.z() && following_close( *this ) &&
                         !has_effect( effect_npc_fire_bad ) && !sees_dangerous_field( pos_bub() ) &&
                         ai_cache.hostile_guys.size() <= npc_tactics::max_contacts &&
                         ( lost ? mem_combat.repositioning && rules.engagement != combat_engagement::NO_MOVE &&
                           here.inbounds( dest ) && sees( here, dest ) && here.passable( dest ) :
                           sees( here, leader ) );
    const bool with_leader = regroup && !lost && mem_combat.repositioning;
    // A voluntary regroup can finish here when the leader is
    // dressing our wound. Keep within reach for the final moments
    // of treatment if the current square is clear.
    if( with_leader && gap == 1 &&
        leader.activity.id() == ACT_FIRSTAID && leader.activity.moves_left > 0 &&
        leader.activity.moves_left <= 2 * leader.get_speed() &&
        ai_cache.dangerous_explosives.empty() && !has_flag( json_flag_GRAB ) &&
        contacts_at( ai_cache, pos_bub() ) == 0 ) {
        const auto *aid = dynamic_cast<const firstaid_activity_actor *>( leader.activity.actor.get() );
        if( aid && aid->patient_id() == getID() ) {
            return pos_bub();
        }
    }
    const bool covering_stop = with_leader && cover_during_stop( *this, leader, ai_cache, gap ) &&
                               contacts_at( ai_cache, dest ) > 0;
    // Finish a voluntary regroup beside a pinned leader or a partner
    // defending them. Leave the cardinal exits open and stay clear of
    // attackers. The existing retreat route and actual flight win.
    if( with_leader &&
        rules.engagement == combat_engagement::FREE_FIRE && !rules.has_flag( ally_rule::forbid_engage ) &&
        hp_percentage() > 50 && !has_flag( json_flag_GRAB ) &&
        !holding_fire_with_gun( *this ) && contacts_at( ai_cache, pos_bub() ) == 0 ) {
        // Rejoin a held leader without closing any adjacent exit.
        // After a recent step we may have missed a turn of travel.
        // In that case a zero direction alone cannot confirm a stop.
        if( !current_target() && gap == 3 && follow_distance() == gap - 1 &&
            !wielding_firearm( *this ) && ai_cache.dangerous_explosives.empty() &&
            local_combat && local_combat->leader_seen == calendar::turn &&
            local_combat->leader_step == point::zero && leader.has_flag( json_flag_GRAB ) &&
            !leader.activity && contacts_at( ai_cache, dest ) > 0 &&
            ( local_combat->leader_since < calendar::turn ||
              local_combat->stepped + 4_turns < calendar::turn ) ) {
            const auto step = pos_bub() + displace_XY( direction_from( pos_bub(), dest ) );
            if( rl_dist( step, dest ) == gap - 1 && open_escort_step( *this, step ) &&
                contacts_at( ai_cache, step ) == 0 ) {
                return step;
            }
        }
        const bool pinned = leader.has_flag( json_flag_GRAB ) && current_target() &&
                            leader.is_adjacent( current_target(), false );
        if( keep_open_flank( *this, leader, ai_cache, gap ) ) {
            return pos_bub();
        }
        if( pinned || covering_stop || partner_in_contact( *this, leader, ai_cache ) ) {
            const bool at_limit = covering_stop && !leader.activity && gap == follow_distance() &&
                                  !rules.has_flag( ally_rule::use_silent );
            if( ( gap == 1 || at_limit ) && posx( here ) != dest.x() && posy( here ) != dest.y() ) {
                return pos_bub();
            }
            if( gap > 2 ) {
                for( const tripoint_bub_ms &p : here.points_in_radius( pos_bub(), 1 ) ) {
                    if( rl_dist( dest, p ) < gap && open_escort_step( *this, p ) &&
                        contacts_at( ai_cache, p ) == 0 ) {
                        return p;
                    }
                }
            }
            if( const auto flank = free_escort_flank( *this, ai_cache, dest ) ) {
                return *flank;
            }
            // The other companion may occupy the only clear diagonal.
            if( covering_stop && gap == 2 && leader.activity.id() == ACT_FIRSTAID ) {
                return pos_bub();
            }
        }
    }
    const auto rate_pt = [&]( const tripoint_bub_ms & pt, const float threat_val ) {
        if( !can_move_to( pt, !rules.has_flag( ally_rule::allow_bash ) ) ) {
            add_msg_debug( debugmode::DF_NPC_MOVEAI,
                           "<color_dark_gray>%s can't move to %s. Rate_pt returning "
                           "absurdly high rating.</color>",
                           name, pt.to_string_writable() );
            return MAX_FLOAT;
        }
        float rating = threat_val;
        for( const auto &e : here.field_at( pt ) ) {
            if( is_dangerous_field( e.second ) ) {
                // Note, field danger should be rated more specifically than this,
                // to distinguish eg fire vs smoke. Probably needs to be handled by
                // field code, not here.
                add_msg_debug( debugmode::DF_NPC_MOVEAI,
                               "<color_dark_gray>%s spotted field %s at %s; adding %f "
                               "to rating</color>",
                               name, e.second.name(), pt.to_string_writable(),
                               e.second.get_field_intensity() );
                rating += e.second.get_field_intensity();
            }
        }
        if( regroup && rl_dist( pt, dest ) <= ( lost ? gap - 1 : std::max( gap - 1, follow_distance() ) ) &&
            sees( here, pt ) && here.passable( pt ) &&
            !path_avoids( pt, true ) && !sees_dangerous_field( pt ) ) {
            const Creature *at = get_creature_tracker().creature_at( pt );
            const auto closer = [&]( const weak_ptr_fast<Creature> &weak ) {
                const auto body = weak.lock();
                return body && rl_dist( pt, body->pos_bub() ) < 3 &&
                       rl_dist( pt, body->pos_bub() ) < rl_dist( pos_bub(), body->pos_bub() );
            };
            if( ( !at || !sees( here, *at ) ) &&
                std::none_of( ai_cache.hostile_guys.begin(), ai_cache.hostile_guys.end(), closer ) ) {
                rating -= 1.0f;
            }
        }
        return rating;
    };

    float best_rating = include_pos ? rate_pt( pos_bub(), 0.0f ) : FLT_MAX;
    candidates.emplace_back( pos_bub() );

    std::map<direction, float> adj_map;
    int num_points_searched = 1;
    for( direction pt_dir : npc_threat_dir ) {
        const tripoint_bub_ms pt = pos_bub() + displace_XY( pt_dir );
        float cur_rating = rate_pt( pt, directional_threat( ai_cache.threat_map, pt_dir ) );
        adj_map[pt_dir] = cur_rating;
        if( cur_rating == best_rating ) {
            add_msg_debug(
                debugmode::DF_NPC_MOVEAI,
                "<color_light_gray>%s thinks "
                "</color><color_light_blue>%s</color><color_light_gray> is the best "
                "retreat spot they've seen so far</color><color_light_blue> rated "
                "%1.2f</color><color_light_gray>after checking %i candidates</color>",
                name, pt.to_string_writable(), best_rating, num_points_searched );
            candidates.emplace_back( pos_bub() + displace_XY( pt_dir ) );
        } else if( cur_rating < best_rating ) {
            if( one_in( 5 ) ) {
                add_msg_debug(
                    debugmode::DF_NPC_MOVEAI,
                    "<color_dark_gray>%s just wants to let you know, esteemed "
                    "debugger, that they're still checking escape points but haven't "
                    "found any new good ones.  Checked %i.</color>",
                    name, num_points_searched );
            }
            candidates.clear();
            candidates.emplace_back( pos_bub() + displace_XY( pt_dir ) );
            best_rating = cur_rating;
        }
        num_points_searched += 1;
    }
    ( void )num_points_searched;
    tripoint_bub_ms redirect_goal = random_entry( candidates );
    if( with_leader && gap <= 2 &&
        local_combat && local_combat->leader_seen == calendar::turn &&
        local_combat->leader_step == point::zero && candidates.size() > 1 &&
        ( redirect_goal.x() == dest.x() || redirect_goal.y() == dest.y() ) ) {
        redirect_goal = leave_exit_open( *this, ai_cache, dest, candidates, redirect_goal );
    }
    add_msg_debug( debugmode::DF_NPC_MOVEAI, "%s is repositioning to %s", name,
                   redirect_goal.to_string_writable() );
    return redirect_goal;
}

bool npc::sees_dangerous_field( const tripoint_bub_ms &p ) const
{
    return is_dangerous_fields( get_map().field_at( p ) );
}

bool npc::could_move_onto( const tripoint_bub_ms &p ) const
{
    map &here = get_map();
    if( !here.passable_through( p ) ) {
        return false;
    }

    if( !sees_dangerous_field( p ) ) {
        return true;
    }

    const field fields_here = here.field_at( pos_bub() );
    for( const auto &e : here.field_at( p ) ) {
        if( !is_dangerous_field( e.second ) ) {
            continue;
        }

        const auto *entry_here = fields_here.find_field( e.first );
        if( entry_here == nullptr ||
            entry_here->get_field_intensity() < e.second.get_field_intensity() ) {
            return false;
        }
    }

    return true;
}

std::vector<sphere> npc::find_dangerous_explosives() const
{
    map &here = get_map();

    std::vector<sphere> result;

    const auto active_items = here.get_active_items_in_radius(
                                  pos_bub(), MAX_VIEW_DISTANCE, special_item_type::explosive );

    for( const item_location &elem : active_items ) {
        const explosion_iuse *actor = active_item_explosion( *elem );
        if( !actor || !elem->active || actor->explosion.power <= 0 ) {
            continue;
        }
        const int safe_range = actor->explosion.safe_range();

        if( rl_dist( pos_abs(), elem.pos_abs() ) >= safe_range ) {
            continue;   // Far enough.
        }

        if( elem->type->countdown_action && elem->countdown_point == calendar::turn_max ) {
            continue;
        }
        const int fuse = elem->type->countdown_action ?
                         to_turns<int>( elem->countdown_point - calendar::turn ) : elem->charges;
        if( fuse * speed_rating() > 2 * safe_range ) {
            continue;   // Consider only imminent dangers.
        }
        // The index is a spatial lookup, not a sensor. Require a visible,
        // exposed item, excluding contents of bags on the same square.
        const auto pos = elem.pos_bub( here );
        if( !sees( here, pos ) || !here.sees_some_items( pos, *this ) ) {
            continue;
        }
        const auto stack = here.i_at( pos );
        if( std::any_of( stack.begin(), stack.end(), [&]( const item &it ) {
            return &it == elem.get_item();
        } ) ) {
            result.emplace_back( pos.raw(), safe_range );
        }
    }

    return result;
}

float npc::evaluate_monster( const monster &target, int dist ) const
{
    float speed = target.speed_rating();
    float scaled_distance = std::max( 1.0f, dist * dist / ( speed * 250.0f ) );
    float hp_percent = static_cast<float>( target.get_hp() ) / target.get_hp_max();
    float diff = std::max( static_cast<float>( target.type->get_total_difficulty() ),
                           NPC_DANGER_VERY_LOW );
    add_msg_debug(
        debugmode::DF_NPC_COMBATAI,
        "<color_yellow>evaluate_monster </color><color_dark_gray>%s thinks %s "
        "threat level is <color_light_gray>%1.2f</color><color_dark_gray> before "
        "considering situation.  Speed rating: %1.2f; dist: %i; scaled_distance: "
        "%1.0f; HP: %1.0f%%</color>",
        name, target.type->nname(), diff, speed, dist, scaled_distance,
        hp_percent * 100 );
    // Note that the danger can pass below "very low" if the monster is weak and
    // far away.
    diff *= ( hp_percent * 0.5f + 0.5f ) / scaled_distance;
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s puts final %s threat level at "
                   "</color>%1.2f<color_light_gray> after counting speed, "
                   "distance, hp</color>",
                   name, target.type->nname(), diff );
    return std::min( diff, NPC_MONSTER_DANGER_MAX );
}

float npc::evaluate_character_threat_without_perception_fuzz( const Character &candidate,
        bool my_gun, bool enemy ) const
{
    float threat = 0.0f;
    bool candidate_gun =
        candidate.get_wielded_item() && candidate.get_wielded_item()->is_gun();
    const item &candidate_weap = candidate.get_wielded_item()
                                 ? *candidate.get_wielded_item()
                                 : null_item_reference();
    double candidate_weap_val = candidate.evaluate_weapon( candidate_weap );
    float candidate_health = candidate.hp_percentage() / 100.0f;
    float armour = estimate_armour( candidate );
    float speed = std::max( 0.25f, candidate.get_speed() / 100.0f );
    bool is_fleeing = candidate.has_effect( effect_npc_run_away );
    int perception_inverted = std::max( ( 20 - get_per() ), 0 );
    if( candidate.has_effect( effect_bleed ) ) {
        int bleed_intensity = 0;
        for( const bodypart_id &bp : candidate.get_all_body_parts() ) {
            const effect &bleediness = candidate.get_effect( effect_bleed, bp );
            if( !bleediness.is_null() &&
                bleediness.get_intensity() > perception_inverted / 2 ) {
                // unlike in evaluate self, NPCs can't notice bleeding in others unless
                // it's pretty high.
                bleed_intensity += bleediness.get_intensity();
            }
        }
        candidate_health *= std::max( 1.0f - bleed_intensity / 10.0f, 0.25f );
        add_msg_debug( debugmode::DF_NPC_COMBATAI,
                       "<color_red>%s is bleeeeeeding…</color>, intensity %i",
                       candidate.disp_name(), bleed_intensity );
    }
    if( !my_gun ) {
        speed = std::max( speed, 0.5f );
    };

    threat +=
        my_gun && enemy ? candidate.get_dodge() / 2.0f : candidate.get_dodge();
    threat += armour;
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_cyan>evaluate_character </color><color_light_gray>%s assesses %s's defense value as %1.2f.</color>",
                   name, candidate.disp_name(), threat );

    if( enemy && candidate_gun && !my_gun ) {
        add_msg_debug( debugmode::DF_NPC_COMBATAI,
                       "<color_light_gray>%s has a gun and %s doesn't; %s adjusts "
                       "threat accordingly.</color>",
                       candidate.disp_name(), name, name );
        candidate_weap_val *= 1.5f;
    }
    threat += candidate_weap_val;
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s assesses %s's weapon value as %1.2f.</color>",
                   name, candidate.disp_name(), candidate_weap_val );
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s assesses</color> %s's threat: %1.2f <color_light_gray>before personality and situation changes.</color>",
                   name,
                   candidate.disp_name(), threat );
    if( enemy ) {
        threat -= static_cast<float>( personality.aggression );
    } else {
        threat +=  static_cast<float>( personality.bravery );
    }

    threat *= speed;
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s scales %s's threat by %1.0f%% based on speed.</color>",
                   name, candidate.disp_name(), speed * 100.0f );
    threat *= candidate_health;
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s scales %s's threat by %1.0f%% based on remaining health.</color>", name,
                   candidate.disp_name(), candidate_health * 100.0f );

    if( is_fleeing ) {
        threat *= 0.5f;
        add_msg_debug( debugmode::DF_NPC_COMBATAI,
                       "<color_light_gray>%s scales %s's threat by 50%% because they're running away.</color>", name,
                       candidate.disp_name() );
    }
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s sets </color>%s threat: %1.2f "
                   "<color_light_gray>before perception randomization.</color>",
                   name, candidate.disp_name( true ), threat );
    return threat;
}

float npc::evaluate_character( const Character &candidate, bool my_gun,
                               bool enemy = true )
{
    bool candidate_gun =
        candidate.get_wielded_item() && candidate.get_wielded_item()->is_gun();
    if( !enemy ) {
        if( candidate_gun || ( is_player_ally() && candidate.is_avatar() ) ) {
            // later we should evaluate if the NPC trusts the player enough to stick
            // to them so reliably
            int dist = rl_dist( pos_bub(), candidate.pos_bub() );
            if( dist > mem_combat.formation_distance ) {
                mem_combat.formation_distance =
                    std::max( dist, mem_combat.engagement_distance );
            }
        }
    }

    float threat = evaluate_character_threat_without_perception_fuzz( candidate, my_gun, enemy );
    int perception_inverted = std::max( ( 20 - get_per() ), 0 );
    // the math for perception fuzz is this way to make it more human readable
    // because I kept making silly errors. I hope this helps you too. If not,
    // well, sorry bud. Anyway the higher your perception gets the more accurate
    // and predictable your rating is. this will become more valuable the more
    // skilled we make NPCs at assessing enemies. At time of writing they're bad
    // at it so this is mostly just me patting myself on the back for adding a
    // cool looking feature.
    int perception_factor = rng( -10, 10 ) * perception_inverted;

    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s randomizes %s's threat by %1.1f%% based on perception factor %i.</color>  Final threat %1.2f",
                   name, candidate.disp_name(), threat * perception_factor / 1000.0f, perception_factor,
                   threat +  threat * perception_factor / 1000.0f );
    threat += threat * perception_factor / 1000.0f;

    add_msg_debug( debugmode::DF_NPC, "<color_light_gray>%s assesses </color>%s's final threat: %1.2f",
                   name,
                   candidate.disp_name(),
                   threat );
    return std::min( threat, NPC_CHARACTER_DANGER_MAX );
}

float npc::evaluate_self( bool my_gun )
{
    float threat = 0.0f;
    const double &my_weap_val = ai_cache.my_weapon_value;
    // the worse pain the NPC is in, the more likely they are to overestimate the
    // severity of their injuries. the more perceptive they are, the more they're
    // able to see how bad it really is. Randomize it such that it becomes more
    // swingy as their emotions and pain grow higher.
    float pain_factor =
        rng( 0.0f, static_cast<float>( get_pain() ) / static_cast<float>( get_per() ) );
    mem_combat.my_health = ( hp_percentage() - pain_factor ) / 100.0f;
    float armour = estimate_armour( dynamic_cast<const Character &>( *this ) );
    float speed = std::max( 0.5f, get_speed() / 100.0f );
    if( my_gun ) {
        // Your speed is less important if you can shoot people.  Pew pew.
        speed = std::max( speed, 0.75f );
    }
    if( has_effect( effect_bleed ) ) {
        int bleed_intensity = 0;
        for( const bodypart_id &bp : get_all_body_parts() ) {
            const effect &bleediness = get_effect( effect_bleed, bp );
            if( !bleediness.is_null() ) {
                bleed_intensity += bleediness.get_intensity();
            }
        }
        mem_combat.my_health *= std::max( 1.0f - bleed_intensity / 10.0f, 0.25f );
        add_msg_debug( debugmode::DF_NPC_COMBATAI,
                       "<color_red>%s is bleeeeeeding…</color>, intensity %i", name,
                       bleed_intensity );
        if( mem_combat.my_health < 0.25f ) {
            mem_combat.panic += 1;
        }
    }

    float personality_factor =
        ( personality.bravery + personality.aggression ) / 10.0f;

    threat += get_dodge();
    threat += armour;
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_green>evaluate_self </color><color_light_gray>%s "
                   "assesses own defense value as %1.2f.</color>",
                   name, threat );
    mem_combat.my_defence_assess = threat * mem_combat.my_health;

    threat += my_weap_val;
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s assesses own weapon value as %1.2f.",
                   name, my_weap_val );

    if( personality_factor > 0 ) {
        threat *= 1 + personality_factor;
    } else {
        threat /= 1 + abs( personality_factor );
    }

    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_gray>%s updates own threat to %1.2f based on "
                   "personality factor %i.",
                   name, threat,
                   ( personality.bravery + personality.aggression ) / 10 );

    threat *= speed;
    add_msg_debug(
        debugmode::DF_NPC_COMBATAI,
        "<color_light_gray>%s scales own threat by %1.0f%% based on speed.", name,
        speed * 100.0f );
    threat *= mem_combat.my_health;
    add_msg_debug(
        debugmode::DF_NPC_COMBATAI,
        "<color_light_gray>%s scales own threat by %1.0f%% based on remaining "
        "health (reduced by %1.2f%% due to pain).</color>  Final value: %1.2f",
        name, mem_combat.my_health * 100.0f, pain_factor, threat );
    add_msg_debug( debugmode::DF_NPC, "%s assesses own threat as %1.2f", name,
                   threat );
    return std::min( threat, NPC_CHARACTER_DANGER_MAX );
}

float npc::estimate_armour( const Character &candidate ) const
{
    float armour = 0.0f;
    int armour_step;
    int number_of_parts = 0;

    for( bodypart_id part_id :
         candidate.get_all_body_parts( get_body_part_flags::only_main ) ) {
        armour_step = 0;
        number_of_parts += 1;
        armour_step += candidate.get_armor_type( damage_bash, part_id );
        armour_step += candidate.get_armor_type( damage_cut, part_id );
        armour_step += candidate.get_armor_type( damage_stab, part_id );
        armour_step += candidate.get_armor_type( damage_bullet, part_id );
        add_msg_debug( debugmode::DF_NPC_ITEMAI,
                       "<color_light_gray>%s: %s's armour value for %s rated as %i.</color>", name,
                       candidate.disp_name(), body_part_name( part_id ), armour_step );
        if( part_id == bodypart_id( "head" ) || part_id == bodypart_id( "torso" ) ) {
            armour_step *= 4;
            number_of_parts += 3;
        }
        // obtain an average value of the 4 armour types we checked.
        armour += static_cast<float>( armour_step ) / 4.0f;
    }
    armour /= number_of_parts;

    add_msg_debug( debugmode::DF_NPC_ITEMAI,
                   "<color_light_gray>%s rates </color>%s's total armour value: %1.2f.", name,
                   candidate.disp_name(), armour );
    // this is a value we could easily cache.
    // I don't know how to do that, I'm supposed to be a writer.
    return armour;
}

static bool too_close( const tripoint_bub_ms &critter_pos,
                       const tripoint_bub_ms &ally_pos, const int def_radius )
{
    return rl_dist( critter_pos, ally_pos ) <= def_radius;
}

static size_t npc_threat_index( const direction dir )
{
    for( size_t i = 0; i < npc_threat_dir.size(); ++i ) {
        if( npc_threat_dir[i] == dir ) {
            return i;
        }
    }
    return npc_threat_dir.size();
}

static float directional_threat( const std::array<float, npc_threat_dir.size()> &threat_map,
                                 const direction dir )
{
    const size_t index = npc_threat_index( dir );
    return index < threat_map.size() ? threat_map[index] : 0.0f;
}

static void add_directional_threat( std::array<float, npc_threat_dir.size()> &threat_map,
                                    const direction dir, const float value )
{
    const size_t index = npc_threat_index( dir );
    if( index < threat_map.size() ) {
        threat_map[index] += value;
    }
}

std::optional<int>
npc_short_term_cache::closest_enemy_to_friendly_distance() const
{
    int distance = INT_MAX;
    for( const weak_ptr_fast<Creature> &buddy : friends ) {
        if( buddy.expired() ) {
            continue;
        }
        for( const weak_ptr_fast<Creature> &enemy : hostile_guys ) {
            if( enemy.expired() ) {
                continue;
            }
            distance = std::min(
                           distance, rl_dist( buddy.lock()->pos_bub(), enemy.lock()->pos_bub() ) );
        }
    }
    if( distance == INT_MAX ) {
        return std::nullopt;
    }
    return distance;
}

namespace
{
// Decision-local diagnostic operands for the existing opt-in actor trace.
// No perception, path, or random calculation is repeated for this snapshot.
struct avatar_target_assessment_trace {
    bool valid = false;
    int npc_id = -1;
    int turn = -1;
    std::optional<tripoint_abs_ms> actor_position;
    std::optional<tripoint_abs_ms> avatar_position;
    std::optional<bool> creature_sight;
    std::optional<bool> tile_sight;
    std::optional<bool> won_comparison;
    std::optional<bool> defensive;
    std::optional<int> attack_value;
    bool evaluated = false;
    std::optional<bool> hostile;
    std::optional<bool> clear_attack_line;
    std::optional<float> threat;
    std::optional<int> distance;
    std::optional<int> scaled_distance;
    std::optional<float> priority;
    std::optional<float> incumbent_priority;
};
thread_local avatar_target_assessment_trace avatar_assessment_trace;
} // namespace

void npc::assess_danger()
{
    const map &here = get_map();

    if( npc_combat_probe::active ) {
        ++npc_combat_probe::active->assessments;
    }
    avatar_assessment_trace = {};
    raid_decision_trace::recorder &assessment_recorder = raid_decision_trace::native_recorder();
    if( assessment_recorder.enabled() ) {
        const auto scope = raid_decision_trace::environment_selected_npcs();
        const int turn = to_turns<int>( calendar::turn - calendar::turn_zero );
        if( !scope.valid() || ( scope.includes( getID().get_value() ) && scope.includes_turn( turn ) ) ) {
            avatar_assessment_trace.valid = true;
            avatar_assessment_trace.npc_id = getID().get_value();
            avatar_assessment_trace.turn = turn;
            avatar_assessment_trace.actor_position = pos_abs();
            avatar_assessment_trace.avatar_position = get_player_character().pos_abs();
        }
    }

    ai_cache.unresolved = shared_ptr_fast<Creature>();
    float highest_priority = 1.0f;
    int hostile_count = 0;  // for tallying nearby threatening enemies
    int friendly_count = 1; // count yourself as a friendly
    int def_radius =
        rules.has_flag( ally_rule::follow_close ) ? follow_distance() : 6;
    bool npc_ranged = get_wielded_item() && get_wielded_item()->is_gun();

    if( !confident_range_cache ) {
        invalidate_range_cache();
    }
    // Radius we can attack without moving
    int max_range = *confident_range_cache;
    // Radius in which enemy threats are multiplied to avoid surrounding
    int preferred_medium_range = 6;
    // Radius in which enemy threats are hugely multiplied to encourage
    // repositioning
    int preferred_close_range = 3;
    if( npc_ranged ) {
        // ranged NPCs will always be a little more squirrely about crowds
        preferred_medium_range = std::max( max_range, 8 );
        preferred_medium_range = std::min( preferred_medium_range, 15 );
        preferred_close_range = std::max( max_range, 3 );
        preferred_close_range =
            std::min( preferred_close_range, preferred_medium_range / 2 );
    }

    Character &player_character = get_player_character();
    llm_intent_state &llm_state = llm_intent_state_for( *this );
    const bool llm_attack_override = llm_state.target_attacks_remaining > 0 &&
                                     llm_state.target_turns_remaining > 0 &&
                                     !llm_state.target_hint.empty();
    bool sees_player = sees( here, player_character.pos_bub( here ) );
    if( avatar_assessment_trace.valid ) {
        avatar_assessment_trace.tile_sight = sees_player;
    }
    basecamp *camp_patrol_response_camp = nullptr;
    if( assigned_camp && job.get_priority_of_job( ACT_CAMP_PATROL ) > 0 ) {
        if( std::optional<basecamp *> camp = overmap_buffer.find_camp( assigned_camp->xy() );
            camp && *camp && ( *camp )->get_current_patrol_runtime( getID(), calendar::turn ) ) {
            camp_patrol_response_camp = *camp;
        }
    }
    const bool camp_patrol_response = camp_patrol_response_camp != nullptr;

    const bool self_defense_only =
        !llm_attack_override && !camp_patrol_response &&
        ( rules.engagement == combat_engagement::NO_MOVE ||
          rules.engagement == combat_engagement::NONE );
    const bool no_fighting =
        !llm_attack_override && !camp_patrol_response &&
        rules.has_flag( ally_rule::forbid_engage );
    const bool active_assault = bandit_live_world::active_local_assault_site_for(
                                    overmap_buffer.global_state.bandit_live_world, getID() ) != nullptr;
    const bool must_retreat =
        !active_assault && !llm_attack_override && !camp_patrol_response &&
        is_player_ally() &&
        rules.has_flag( ally_rule::follow_close ) &&
        !too_close( pos_bub(), player_character.pos_bub(), follow_distance() ) &&
        !is_guarding();

    const auto raise_camp_patrol_alarm = [&]( const tripoint_abs_ms & incident ) {
        if( camp_patrol_response_camp != nullptr &&
            camp_patrol_response_camp->raise_patrol_alarm( getID() ) ) {
            const npc_alarm alert{ "basecamp:" + assigned_camp->to_string(), getID(), incident,
                                   calendar::turn + 30_minutes };
            raid_decision_trace::record_alarm_edge( *this, alert, "patrol_perceived_hostile",
                                                    in_sleep_state() );
        }
    };

    if( is_player_ally() ) {
        if( llm_attack_override ) {
            def_radius = std::max( def_radius, std::max( 6, max_range ) );
        } else if( rules.engagement == combat_engagement::FREE_FIRE ) {
            def_radius = std::max( 6, max_range );
        } else if( self_defense_only ) {
            def_radius = max_range;
        } else if( no_fighting ) {
            def_radius = 1;
        }
    }
    mem_combat.engagement_distance = def_radius;

    const auto ok_by_rules = [max_range, def_radius, this, &player_character](
    const Creature & c, int dist, int scaled_dist ) {
        // If we're forbidden to attack, no need to check engagement rules
        if( rules.has_flag( ally_rule::forbid_engage ) ) {
            return false;
        }
        switch( rules.engagement ) {
            case combat_engagement::NONE:
                return false;
            case combat_engagement::CLOSE:
                // Either close to player or close enough that we can reach it and close
                // to us
                return ( dist <= max_range && scaled_dist <= def_radius * 0.5 ) ||
                       too_close( c.pos_bub(), player_character.pos_bub(), def_radius );
            case combat_engagement::WEAK:
                return c.get_hp() <= average_damage_dealt();
            case combat_engagement::HIT:
                return c.has_effect( effect_hit_by_player );
            case combat_engagement::NO_MOVE:
            case combat_engagement::FREE_FIRE:
                return dist <= max_range;
            case combat_engagement::ALL:
                return true;
        }

        return true;
    };
    std::array<float, npc_threat_dir.size()> cur_threat_map = {};
    // start with a decayed version of last turn's map
    for( size_t i = 0; i < npc_threat_dir.size(); ++i ) {
        cur_threat_map[i] = 0.25f * ai_cache.threat_map[i];
    }
    // cache string_id -> int_id conversion before hot loop
    const field_type_id fd_fire = ::fd_fire;
    // first, check if we're about to be consumed by fire
    // `map::get_field` uses `field_cache`, so in general case (no fire) it
    // provides an early exit
    for( const tripoint_bub_ms &pt : here.points_in_radius( pos_bub(), 6 ) ) {
        if( pt == pos_bub() || !here.get_field( pt, fd_fire ) ||
            here.has_flag( ter_furn_flag::TFLAG_FIRE_CONTAINER, pt ) || !sees( here, pt ) ) {
            continue;
        }
        int dist = rl_dist( pos_bub(), pt );
        add_directional_threat( cur_threat_map, direction_from( pos_bub(), pt ),
                                2.0f * ( NPC_MONSTER_DANGER_MAX - dist ) );
        if( dist < 3 && !has_effect( effect_npc_fire_bad ) ) {
            warn_about( "fire_bad", 1_minutes );
            add_effect( effect_npc_fire_bad, 5_turns );
            path.clear();
        }
    }

    // At a firing position, reserve the one low-obstacle check below for
    // the nearest identified shooter. Otherwise a farther contact behind
    // a window can consume it purely by being earlier in the roster.
    const bool firing_step = npc_ranged && local_combat &&
                             local_combat->shifted != calendar::before_time_starts &&
                             local_combat->stepped == local_combat->shifted;
    std::optional<tripoint_bub_ms> bearing;
    const auto note_shooter = [&]( const Character & foe ) {
        if( firing_step && ai_cache.hostile_guys.size() <= npc_tactics::max_contacts ) {
            npc_tactics::note_shooter( pos_bub(), foe, bearing );
        }
    };
    // find our Character friends and enemies
    const bool clairvoyant = clairvoyance();
    for( const npc &guy : g->all_npcs() ) {
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->contenders;
        }
        if( &guy == this ) {
            continue;
        }
        if( !clairvoyant && !here.has_potential_los( pos_bub(), guy.pos_bub() ) ) {
            continue;
        }

        if( attitude_to( guy ) == Attitude::HOSTILE && sees( here, guy ) ) {
            const bool shakedown_parley_member = camp_patrol_response &&
                                                 !knows_property_theft_by( guy.getID() ) &&
                                                 bandit_live_world::is_active_shakedown_parley_member(
                                                         overmap_buffer.global_state.bandit_live_world, guy.getID() );
            if( shakedown_parley_member ) {
                ai_cache.neutral_guys.emplace_back( g->shared_from( guy ) );
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "%s watches active shakedown contact %s without escalating patrol alarm to combat.",
                               name, guy.disp_name() );
            } else {
                raise_camp_patrol_alarm( guy.pos_abs() );
                raise_faction_alarm( guy.pos_abs() );
                ai_cache.hostile_guys.emplace_back( g->shared_from( guy ) );
                note_shooter( guy );
            }
        } else if( has_faction_relationship( guy,
                                             npc_factions::relationship::watch_your_back ) ) {
            ai_cache.friends.emplace_back( g->shared_from( guy ) );
        }
    }
    const bool identifies_player = sees_player && sees( here, player_character );
    if( identifies_player && npc_tactics::following_leader( *this, true ) ) {
        npc_local_combat::see_leader( *this, player_character );
    } else if( local_combat ) {
        // A slower follower can lose sight while recovering from a step.
        // Keep only the square seen on that step, for this assessment.
        // Preserve a closing course: compare the gap across our paid step
        // and the leader's last observed step, never a hidden position.
        // Use the same freshness limit as a local combat sighting.
        const time_point seen = local_combat->leader_seen;
        if( seen == calendar::before_time_starts || seen != local_combat->stepped ||
            seen > calendar::turn || seen + 4_turns < calendar::turn ||
            !mem_combat.repositioning || !following_close( *this ) ||
            rl_dist( pos_abs(), local_combat->leader_at ) <
            rl_dist( local_combat->previous_step, local_combat->leader_at - local_combat->leader_step ) ) {
            local_combat->leader_at = tripoint_abs_ms::invalid;
        }
        local_combat->leader_step = point::zero;
        local_combat->leader_seen = calendar::before_time_starts;
    }
    if( avatar_assessment_trace.valid ) {
        avatar_assessment_trace.creature_sight = identifies_player;
    }
    if( is_friendly( player_character ) && sees_player ) {
        ai_cache.friends.emplace_back( g->shared_from( player_character ) );
    } else if( identifies_player && guaranteed_hostile() ) {
        ai_cache.hostile_guys.emplace_back( g->shared_from( player_character ) );
        note_shooter( player_character );
    }

    const auto &live_world = overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::site_record *duty_site =
        bandit_live_world::active_operation_duty_site_for( live_world, getID() );
    const bool camp_member = bandit_live_world::active_local_camp_member_profile(
                                 live_world, getID() ).has_value() ||
                             ( duty_site != nullptr &&
                               duty_site->active_outing.kind == bandit_live_world::outing_kind::structural_sortie &&
                               duty_site->active_outing.job_type == "scout" );
    // A close Free Fire escort cannot advance for a swing. Prefer a
    // reachable threat when the leader stops. Preserve the full threat
    // assessment and all of the existing engagement checks below.
    const bool covering = !npc_ranged && identifies_player && !no_fighting && !llm_attack_override &&
                          ( !has_effect( effect_npc_run_away ) ||
                            ( mem_combat.panic == 0 && mem_combat.repositioning ) ) &&
                          rules.engagement == combat_engagement::FREE_FIRE && local_combat &&
                          local_combat->leader_seen == calendar::turn && local_combat->leader_step == point::zero &&
                          following_close( *this ) &&
                          ( is_adjacent( &player_character, false ) ||
                            ( path.empty() && rl_dist( pos_bub(), player_character.pos_bub() ) <= follow_distance() ) );
    // A leader still paying for a step hasn't chosen to stop. Keep
    // ordinary threat scores for the escort's own contacts. Enemies
    // within reach of both allies still get the defensive preference.
    const bool cover_beside = covering && is_adjacent( &player_character, false ) &&
                              ( local_combat->leader_recovery != calendar::turn ||
                                player_character.has_flag( json_flag_GRAB ) || player_character.activity );
    bool in_contact = false;
    // A follower on the normal loose spacing can stand six squares
    // away and still be in formation. Watch the most imminent pursuer
    // in the entire assessment, not just the first few contacts.
    const bool at_post = is_guarding() && get_guard_post() == pos_abs() &&
                         rules.engagement == combat_engagement::NO_MOVE &&
                         rules.has_flag( ally_rule::hold_the_line );
    bool watch = !npc_ranged && is_player_ally() && !llm_attack_override &&
                 ai_cache.hostile_guys.empty() &&
                 ( at_post || ( identifies_player && !rules.has_flag( ally_rule::follow_close ) &&
                                rules.engagement == combat_engagement::FREE_FIRE &&
                                npc_tactics::following_leader( *this, false ) ) );
    const auto *prior = watch && local_combat && local_combat->approach_seen ?
                        &*local_combat->approach_seen : nullptr;
    // These identities are used only during this assessment. A
    // creature must be visible again to count as approaching.
    using sighting = npc_local_combat::sighting;
    std::unordered_map<const Creature *, const sighting *> observed;
    std::vector<sighting> visible;
    if( prior && prior->when <= calendar::turn && prior->when + 4_turns >= calendar::turn ) {
        observed.reserve( prior->visible.size() );
        visible.reserve( prior->visible.size() );
        for( const sighting &old : prior->visible ) {
            if( const auto body = old.subject.lock() ) {
                observed.emplace( body.get(), &old );
            }
        }
    }
    const monster *front = nullptr;
    bool shooter_present = false;
    bool approaching = false;
    int arrival = INT_MAX;
    int nearest = INT_MAX;
    for( const monster &critter : g->all_monsters() ) {
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->contenders;
        }
        if( !clairvoyant && !here.has_potential_los( pos_bub(), critter.pos_bub() ) ) {
            continue;
        }
        Creature::Attitude att = camp_member ? attitude_to( critter ) : critter.attitude_to( *this );
        if( att == Attitude::FRIENDLY ) {
            ai_cache.friends.emplace_back( g->shared_from( critter ) );
            friendly_count += 1;
            continue;
        }
        if( att != Attitude::HOSTILE && ( camp_member || critter.friendly || !is_enemy() ) ) {
            ai_cache.neutral_guys.emplace_back( g->shared_from( critter ) );
            continue;
        }
        if( !sees( here, critter ) ) {
            continue;
        }

        raise_camp_patrol_alarm( critter.pos_abs() );
        raise_faction_alarm( critter.pos_abs() );
        if( !scouting_creature_requires_response( critter, "perception" ) ) {
            ai_cache.neutral_guys.emplace_back( g->shared_from( critter ) );
            continue;
        }
        ai_cache.hostile_guys.emplace_back( g->shared_from( critter ) );
        // warn and consider the odds for distant enemies
        int dist = rl_dist( pos_bub(), critter.pos_bub() );
        float critter_threat = evaluate_monster( critter, dist );

        // The barrier blocks attacks as before. Judge a possible breach
        // using the visible attacker's own strength, without the path
        // planner's speculative bonus for group bashing.
        tripoint_bub_ms obstruction;
        if( !clear_threat_line( here, pos_bub(), critter.pos_bub(), &obstruction ) ) {
            if( attitude == NPCATT_FOLLOW && rules.has_flag( ally_rule::allow_pulp ) &&
                dist <= rest_watch_radius && critter.posz() == posz() &&
                rl_dist( obstruction, critter.pos_bub() ) == 1 && !here.veh_at( obstruction ) &&
                !critter.is_hallucination() && !critter.has_flag( json_flag_CANNOT_ATTACK ) &&
                !critter.type->bash_skill.empty() && sees( here, obstruction ) &&
                here.bash_rating( critter.type->bash_skill, obstruction ) > 0 ) {
                npc_local_combat::watch_barrier( *this, obstruction );
            }
            if( is_enemy() || !critter.friendly ) {
                // still warn about enemies behind impassable glass walls, but not as
                // often.
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "%s ignored %s because there's an obstacle in between.  "
                               "Might warn about it.",
                               name, critter.type->nname() );
                if( critter_threat > 2 * ( 8.0f + personality.bravery + rng( 0, 5 ) ) ) {
                    warn_about( "monster", 10_minutes, critter.type->nname(), dist,
                                critter.pos_bub() );
                }
            } else {
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "%s ignored %s because there's an obstacle in between, "
                               "and it's not worth warning about.",
                               name, critter.type->nname() );
            }
            continue;
        }

        if( watch ) {
            if( critter.posz() != posz() ) {
                watch = false;
            } else {
                nearest = std::min( nearest, dist );
                shooter_present = shooter_present || critter.is_ranged_attacker();
                // Compare positions against the same observer. A step by
                // the follower alone cannot turn waiting into pursuit.
                const auto found = observed.find( &critter );
                const bool closing = found != observed.end() &&
                                     ( prior->when == calendar::turn ? found->second->closing :
                                       dist < rl_dist( pos_abs(), found->second->at ) );
                visible.push_back( { ai_cache.hostile_guys.back(), critter.pos_abs(), closing } );
                // During a withdrawal keep pace with the closest
                // front. When the leader stops, an advancing contact
                // beyond a stationary front matters in its own right.
                const bool advance = closing && ( found->second->at == prior->at ||
                                                  local_combat->leader_step == point::zero );
                approaching = approaching || advance;
                const int eta = dist * 100 / std::max( 1, critter.get_speed() );
                if( !front || eta < arrival ||
                    ( eta == arrival && critter.pos_abs() < front->pos_abs() ) ) {
                    front = &critter;
                    arrival = eta;
                }
            }
        }
        // Create a tally of how many worthwhile hostiles are in the area,
        // ignoring them if your defense is much higher than their total threat.

        if( is_enemy() || !critter.friendly ) {
            mem_combat.assess_enemy += critter_threat;
            if( critter_threat > ( 8.0f + personality.bravery + rng( 0, 5 ) ) ) {
                warn_about( "monster", 10_minutes, critter.type->nname(), dist,
                            critter.pos_bub() );
            }
            if( preferred_close_range < dist && dist <= preferred_medium_range &&
                critter_threat > mem_combat.my_defence_assess / 5.0f ) {
                hostile_count += 1;
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "<color_light_gray>%s added %s to midrange hostile "
                               "count.  Threat %1.1f > %1.1f.  Total: %i</color>",
                               name, critter.type->nname(), critter_threat,
                               mem_combat.my_defence_assess / 5.0f, hostile_count );
            }
            if( 1 < dist && dist <= preferred_close_range &&
                critter_threat > mem_combat.my_defence_assess / 7.0f ) {
                hostile_count += 1;
                mem_combat.swarm_count += 1;
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "<color_light_gray>%s added %s to swarm count.  Threat "
                               "%1.1f > %1.1f.  Total: %i</color>",
                               name, critter.type->nname(), critter_threat,
                               mem_combat.my_defence_assess / 7.0f,
                               mem_combat.swarm_count );
            } else if( dist <= 1 &&
                       critter_threat > mem_combat.my_defence_assess / 10.0f ) {
                hostile_count += 1;
                mem_combat.swarm_count += 1;
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "<color_light_gray>%s added %s to urgent swarm count.  "
                               "Threat %1.1f > %1.1f.  Total: %i</color>",
                               name, critter.type->nname(), critter_threat,
                               mem_combat.my_defence_assess / 10.0f,
                               mem_combat.swarm_count );
            }
        }
        // A grabbed close follower cannot simply walk back to the leader.
        // Keep only immediate melee defense available until the hold ends.
        if( no_fighting || ( must_retreat && ( dist != 1 || npc_ranged ||
                                               !has_flag( json_flag_GRAB ) || !following_close( *this ) ) ) ) {
            // Suppressing target selection must not erase the direction
            // of a visible pursuer from a withdrawing follower's threat map.
            if( dist <= def_radius + 2 && attitude == NPCATT_FOLLOW &&
                rules.has_flag( ally_rule::follow_close ) ) {
                add_directional_threat( cur_threat_map, direction_from( pos_bub(), critter.pos_bub() ),
                                        critter_threat );
            }
            continue;
        }

        add_msg_debug( debugmode::DF_NPC,
                       "%s assessed threat of critter %s as %1.2f.", name,
                       critter.type->nname(), critter_threat );
        ai_cache.total_danger += critter_threat;
        float scaled_distance = std::max( 1.0f, dist / critter.speed_rating() );

        // don't ignore monsters that are too close or too close to an ally if we
        // can move
        bool is_too_close = dist <= def_radius;
        for( const weak_ptr_fast<Creature> &guy : ai_cache.friends ) {
            if( is_too_close || self_defense_only ) {
                break;
            }
            // HACK: Bit of a dirty hack - sometimes shared_from, returns nullptr or
            // bad weak_ptr for friendly NPC when the NPC is riding a creature - I
            // don't know why. so this skips the bad weak_ptrs, but this doesn't
            // functionally change the AI Priority because the horse the NPC is riding
            // is still in the ai_cache.friends vector, so either one would count as a
            // friendly for this purpose.
            if( guy.lock() ) {
                is_too_close |=
                    too_close( critter.pos_bub(), guy.lock()->pos_bub(), def_radius );
            }
        }
        // ignore distant monsters that our rules prevent us from attacking
        if( !camp_patrol_response && !is_too_close && is_player_ally() &&
            !ok_by_rules( critter, dist, scaled_distance ) ) {
            continue;
        }
        // prioritize the biggest, nearest threats, or the biggest threats that are
        // threatening us or an ally
        float priority = std::max( critter_threat - 2.0f * ( scaled_distance - 1.0f ),
                                   is_too_close ? critter_threat : 0.0f );
        if( camp_patrol_response ) {
            priority = std::max( priority, critter_threat );
        }
        add_directional_threat( cur_threat_map, direction_from( pos_bub(), critter.pos_bub() ),
                                priority );
        // A close pursuer can lose the distance-weighted attack comparison
        // between steps. Keep the existing observation for disengagement only.
        if( attitude == NPCATT_NULL && mission == NPC_MISSION_NULL && !is_player_ally() &&
            !self_defense_only && dist <= preferred_close_range && critter.posz() == posz() &&
            attitude_to( critter ) == Attitude::HOSTILE ) {
            const auto prior = ai_cache.unresolved.lock();
            if( !prior || dist < rl_dist( pos_bub(), prior->pos_bub() ) ) {
                ai_cache.unresolved = g->shared_from( critter );
            }
        }
        const bool available = covering && dist == 1 && is_adjacent( &critter, true ) &&
                               ( cover_beside || player_character.is_adjacent( &critter, false ) );
        if( priority > 1.0f &&
            std::tie( available, priority ) > std::tie( in_contact, highest_priority ) ) {
            in_contact = available;
            highest_priority = priority;
            ai_cache.target = g->shared_from( critter );
            ai_cache.danger = critter_threat;
        }
    }

    if( watch && front ) {
        if( !local_combat ) {
            local_combat = std::make_unique<npc_local_combat>();
        }
        local_combat->approach_seen = npc_local_combat::approach_sample{
            std::move( visible ), front->pos_abs(), calendar::turn, nearest, approaching, shooter_present
        };
    } else if( local_combat ) {
        local_combat->approach_seen.reset();
    }
    if( mem_combat.assess_enemy == 0.0 && ai_cache.hostile_guys.empty() ) {
        if( mem_combat.panic > 0 ) {
            mem_combat.panic -= 1;
        }
        ai_cache.danger_assessment = mem_combat.assess_enemy;
        return;
    }

    // Warn about sufficiently risky nearby hostiles
    bool inspected_cover = false;
    const auto handle_hostile = [&]( const Character & foe, float foe_threat,
                                     const std::string & bogey,
    const std::string & warning ) {
        int dist = rl_dist( pos_bub(), foe.pos_bub() );
        // A poor attack line or a low immediate threat does not erase
        // a perceived objective. Keep only the nearest such contact and
        // leave all normal danger weights and defensive winners intact.
        if( !must_retreat && !no_fighting && !self_defense_only &&
            attitude == NPCATT_KILL && dist <= 12 && foe.posz() == posz() ) {
            const auto prior = ai_cache.unresolved.lock();
            if( !prior || !prior->as_character() || std::make_pair( dist, foe.getID() ) <
                std::make_pair( rl_dist( pos_bub(), prior->pos_bub() ), prior->as_character()->getID() ) ) {
                ai_cache.unresolved = g->shared_from( foe );
            }
        }
        // A visible target behind an obstacle needs a viable attack lane.
        bool clear_attack_line = clear_threat_line( here, pos_bub(), foe.pos_bub() );
        // A low obstacle can interrupt a walk while leaving a legal firing
        // lane. Ask the same owner that will recheck the actual shot.
        if( !clear_attack_line && !inspected_cover && ( !bearing || *bearing == foe.pos_bub() ) &&
            npc_ranged && !no_fighting && !self_defense_only &&
            !must_retreat && rules.has_flag( ally_rule::use_guns ) && dist > 1 &&
            dist <= npc_tactics::shooter_range && foe.posz() == posz() &&
            get_wielded_item()->ammo_sufficient( this ) &&
            here.obstacle_coverage( foe.pos_bub(), pos_bub() ) > 0 ) {
            inspected_cover = true;
            clear_attack_line = npc_fire::inspect( *this, *get_wielded_item(), pos_bub(),
                                                   foe.pos_bub() ).result == npc_fire::lane::clear;
        }
        if( avatar_assessment_trace.valid && foe.is_avatar() ) {
            avatar_assessment_trace.clear_attack_line = clear_attack_line;
            avatar_assessment_trace.threat = foe_threat;
            avatar_assessment_trace.distance = dist;
        }
        if( !clear_attack_line ) {
            add_msg_debug( debugmode::DF_NPC_COMBATAI,
                           "%s ignored %s because there's an obstacle in between.",
                           name, bogey );
            // still warn about enemies behind impassable glass walls, but not as
            // often. since NPC threats have a higher chance of ignoring soft
            // obstacles, we'll ignore them here.
            if( foe_threat > 2 * ( 8.0f + personality.bravery + rng( 0, 5 ) ) ) {
                warn_about( "monster", 10_minutes, bogey, dist, foe.pos_bub() );
            }
            return 0.0f;
        }
        if( foe_threat > ( 8.0f + personality.bravery + rng( 0, 5 ) ) ) {
            warn_about( "monster", 10_minutes, bogey, dist, foe.pos_bub() );
        }

        int scaled_distance = std::max( 1, ( 100 * dist ) / foe.get_speed() );
        if( avatar_assessment_trace.valid && foe.is_avatar() ) {
            avatar_assessment_trace.scaled_distance = scaled_distance;
        }
        ai_cache.total_danger += foe_threat / scaled_distance;
        if( must_retreat || no_fighting ) {
            return 0.0f;
        }
        bool is_too_close = dist <= def_radius;
        for( const weak_ptr_fast<Creature> &guy : ai_cache.friends ) {
            if( self_defense_only ) {
                break;
            }
            is_too_close |=
                too_close( foe.pos_bub(), guy.lock()->pos_bub(), def_radius );
            if( is_too_close ) {
                break;
            }
        }

        if( camp_patrol_response || !is_player_ally() || is_too_close ||
            ok_by_rules( foe, dist, scaled_distance ) ) {
            float priority = std::max(
                                 foe_threat - 2.0f * ( scaled_distance - 1 ),
                                 is_too_close ? std::max( foe_threat, NPC_DANGER_VERY_LOW ) : 0.0f );
            if( camp_patrol_response ) {
                priority = std::max( priority, foe_threat );
            }
            if( foe.is_avatar() && radio_meeting::camp_member_fighting( foe, *this ) ) {
                // A crew that committed to Fight still targets a visible, reachable victim
                // when distance and low threat would otherwise drop them from combat.
                priority = std::max( priority, NPC_DANGER_VERY_LOW );
            }
            if( avatar_assessment_trace.valid && foe.is_avatar() ) {
                avatar_assessment_trace.defensive = is_too_close;
                avatar_assessment_trace.won_comparison = priority > highest_priority;
                avatar_assessment_trace.priority = priority;
                avatar_assessment_trace.incumbent_priority = highest_priority;
            }
            add_directional_threat( cur_threat_map, direction_from( pos_bub(), foe.pos_bub() ),
                                    priority );
            if( priority > highest_priority ) {
                warn_about( warning, 1_minutes );
                highest_priority = priority;
                ai_cache.danger = foe_threat;
                ai_cache.target = g->shared_from( foe );
            }
        }
        add_msg_debug( debugmode::DF_NPC_COMBATAI,
                       "<color_light_gray>%s assessed threat of enemy %s as %1.2f.  "
                       "With distance vs speed ratio %i, final relative threat is "
                       "</color><color_red>%1.2f</color>",
                       name, bogey, foe_threat, scaled_distance,
                       foe_threat / scaled_distance );
        return foe_threat;
    };

    for( const weak_ptr_fast<Creature> &guy : ai_cache.hostile_guys ) {
        Character *foe = dynamic_cast<Character *>( guy.lock().get() );
        if( foe && foe->is_npc() ) {
            mem_combat.assess_enemy +=
                handle_hostile( *foe, evaluate_character( *foe, npc_ranged ),
                                translate_marker( "bandit" ), "kill_npc" );
        }
    }
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "Before checking allies+player, %s assesses danger level as "
                   "<color_light_red>%1.2f</color>.",
                   name, mem_combat.assess_enemy );
    for( const weak_ptr_fast<Creature> &guy : ai_cache.friends ) {
        if( !( guy.lock() && guy.lock()->is_npc() ) ) {
            continue;
        }
        float guy_threat = std::max(
                               evaluate_character( dynamic_cast<const Character &>( *guy.lock() ),
                                       npc_ranged, false ),
                               NPC_DANGER_VERY_LOW );
        mem_combat.assess_ally += guy_threat * 0.5f;
        add_msg_debug( debugmode::DF_NPC_COMBATAI,
                       "<color_light_gray>%s assessed friendly %s at threat level "
                       "</color><color_light_blue>%1.2f.</color>",
                       name, guy.lock()->disp_name(), guy_threat );
    }
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "Total of <color_green>%s NPC ally threat</color>: "
                   "<color_light_green>%1.2f</color>.",
                   name, mem_combat.assess_ally );

    if( identifies_player ) {
        const bool player_is_hostile =
            attitude_to( player_character ) == Attitude::HOSTILE || guaranteed_hostile();
        if( avatar_assessment_trace.valid ) {
            avatar_assessment_trace.hostile = player_is_hostile;
        }
        // Mod for the player's danger level, weight it higher if player is very
        // close When the player is almost adjacent, it can exceed max danger
        // ratings, so the NPC will try hard not to break and run while in
        // formation. This code should eventually remove the 'player' special case
        // and be applied to whoever the NPC perceives as their closest leader.
        float player_diff =
            std::max( evaluate_character( player_character, npc_ranged, player_is_hostile ),
                      NPC_DANGER_VERY_LOW );
        int dist = rl_dist( pos_bub(), player_character.pos_bub() );
        if( player_is_hostile ) {
            if( !bandit_live_world::is_active_shakedown_parley_member(
                    overmap_buffer.global_state.bandit_live_world, getID() ) ) {
                raise_faction_alarm( player_character.pos_abs() );
            }
            add_msg_debug( debugmode::DF_NPC_COMBATAI,
                           "<color_light_gray>%s identified player as an</color> "
                           "<color_red>enemy</color> <color_light_gray>of threat "
                           "level %1.2f</color>",
                           name, player_diff );
            mem_combat.assess_enemy +=
                handle_hostile( player_character, player_diff,
                                translate_marker( "maniac" ), "kill_player" );
        } else if( is_friendly( player_character ) ) {
            add_msg_debug( debugmode::DF_NPC_COMBATAI,
                           "<color_light_gray>%s identified player as a "
                           "</color><color_green>friend</color><color_light_gray> of "
                           "threat level %1.2f (ily babe)",
                           name, player_diff );
            if( dist <= 3 ) {
                mem_combat.turns_next_to_leader += 1;
                player_diff = ( player_diff + op_of_u.trust ) * ( 4 - dist ) /
                              std::max( 5 - mem_combat.turns_next_to_leader, 2 );
                if( mem_combat.turns_next_to_leader >= dist ) {
                    mem_combat.swarm_count =
                        std::max( mem_combat.swarm_count - ( 4 - dist ), 0 );
                }
                mem_combat.assess_ally += player_diff;
                add_msg_debug(
                    debugmode::DF_NPC_COMBATAI,
                    "<color_green>Player is %i tiles from %s for %i "
                    "turns.</color><color_light_gray>  Adding "
                    "</color><color_light_green>%1.2f to ally "
                    "strength</color><color_light_gray> and bolstering morale.</color>",
                    dist, name, mem_combat.turns_next_to_leader, player_diff );
                // don't try to fall back with your ranged weapon if you're in formation
                // with the player for a while.
                if( mem_combat.turns_next_to_leader > mem_combat.panic &&
                    mem_combat.panic > 0 && one_in( dist ) ) {
                    mem_combat.panic -= 1;
                }
                friendly_count +=
                    4 - dist; // when close to the player, weight enemy groups less.
            } else {
                add_msg_debug(
                    debugmode::DF_NPC_COMBATAI,
                    "<color_light_gray>%s sees friendly player,</color> "
                    "<color_light_green>adding %1.2f</color><color_light_gray> to ally "
                    "strength.</color>",
                    name, player_diff * 0.5f );
                mem_combat.assess_ally += player_diff * 0.5f;
                mem_combat.turns_next_to_leader = 0;
            }
            ai_cache.friends.emplace_back( g->shared_from( player_character ) );
        }
    }
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "<color_light_blue>After checking "
                   "player</color><color_light_gray>, %s assesses enemy level as "
                   "</color><color_yellow>%1.2f</color><color_light_gray>, ally "
                   "level at </color><color_light_green>%1.2f</color>",
                   name, mem_combat.assess_enemy, mem_combat.assess_ally );

    // gotta rename cowardice modifier now.
    // This bit scales the assessments of enemies and allies so that the NPC
    // weights their own skills a little higher. It's likely to get deprecated in
    // a while?
    mem_combat.assess_enemy *= NPC_COWARDICE_MODIFIER;
    // Figure our own health more heavily here, because it doens't matter how
    // tough our friends are if we're dying.
    mem_combat.assess_ally *= mem_combat.my_health * NPC_COWARDICE_MODIFIER;

    // Swarm assessment.  Do a flat scale up your assessment if you're
    // outnumbered. Hostile_count counts enemies within a range of 8 who exceed
    // the NPC's bravery, mitigated how much pain they're currently experiencing.
    // This means a very brave NPC might ignore large crowds of minor creatures,
    // until they start getting hurt.
    if( hostile_count > friendly_count ) {
        mem_combat.assess_enemy *=
            std::max( hostile_count / static_cast<float>( friendly_count ), 1.0f );
        add_msg_debug(
            debugmode::DF_NPC_COMBATAI,
            "Crowd adjustment: <color_light_gray>%s set danger level to "
            "</color>%1.2f<color_light_gray> after counting "
            "</color><color_yellow>%i major hostiles</color><color_light_gray> vs "
            "</color><color_light_green>%i friendlies.</color>",
            name, mem_combat.assess_enemy, hostile_count, friendly_count );
    }

    if( !has_effect( effect_npc_run_away ) && !has_effect( effect_npc_fire_bad ) ) {
        float my_diff = evaluate_self( npc_ranged ) * 0.5f;
        add_msg_debug( debugmode::DF_NPC_COMBATAI,
                       "%s assesses own final strength as %1.2f.", name, my_diff );
        mem_combat.assess_ally += my_diff;
        add_msg_debug( debugmode::DF_NPC_COMBATAI,
                       "%s rates total <color_yellow>enemy strength %1.2f</color>, "
                       "<color_light_green>ally strength %1.2f</color>.",
                       name, mem_combat.assess_enemy, mem_combat.assess_ally );
        add_msg_debug( debugmode::DF_NPC, "Enemy Danger: %1f, Ally Strength: %2f.",
                       mem_combat.assess_enemy, mem_combat.assess_ally );
    }
    // update the threat cache
    for( size_t i = 0; i < npc_threat_dir.size(); i++ ) {
        ai_cache.threat_map[i] =
            cur_threat_map[i] +
            0.1f * ( cur_threat_map[( i + 1 ) % npc_threat_dir.size()] +
                     cur_threat_map[( i + npc_threat_dir.size() - 1 ) % npc_threat_dir.size()] );
    }
    if( mem_combat.assess_enemy <= 2.0f ) {
        ai_cache.danger_assessment =
            -10.0f +
            5.0f * mem_combat.assess_enemy; // Low danger if no monsters around
    } else {
        ai_cache.danger_assessment = mem_combat.assess_enemy;
    }
}

void npc::act_on_danger_assessment()
{
    // Keep the warning, but don't start a voluntary displacement just
    // because a distant crowd is visible. An order to guard a post also
    // outlasts motion well beyond immediate defensive range.
    if( local_combat && local_combat->approach_seen && mem_combat.panic == 0 &&
        !has_effect( effect_npc_run_away ) && !has_effect( effect_npc_fire_bad ) ) {
        const auto &seen = *local_combat->approach_seen;
        if( seen.when == calendar::turn && seen.nearest > rest_watch_radius && !seen.shooter &&
            ( !seen.closing || is_guarding() ) ) {
            return;
        }
    }
    const map &here = get_map();

    bool npc_ranged = get_wielded_item() && get_wielded_item()->is_gun();
    double flight_pressure = mem_combat.panic;
    bool failed_reposition = false;
    Character &player_character = get_player_character();
    if( has_effect( effect_npc_run_away ) ) {
        // this check runs each turn that the NPC is repositioning and assesses if
        // the situation is getting any better. The longer they try to move without
        // improving, the more likely they become to stop and stand their ground.
        const bool melee_reposition_fail =
            !npc_ranged && mem_combat.assessment_before_repos + rng( 0, 5 ) <=
            mem_combat.assess_enemy;
        const bool range_reposition_fail =
            npc_ranged &&
            mem_combat.assessment_before_repos * mem_combat.swarm_count +
            rng( 0, 5 ) <=
            mem_combat.assess_enemy * mem_combat.swarm_count;
        if( melee_reposition_fail || range_reposition_fail ) {
            add_msg_debug( debugmode::DF_NPC_COMBATAI,
                           "<color_light_red>%s tried to reposition last turn, and "
                           "the situation has not improved.</color>",
                           name );
            failed_reposition = true;
            mem_combat.failing_to_reposition += 1;
        } else {
            add_msg_debug( debugmode::DF_NPC_COMBATAI,
                           "<color_light_green>%s tried to reposition last turn, and "
                           "it worked out!</color>",
                           name );
            mem_combat.failing_to_reposition = 0;
        }
    }
    if( !has_effect( effect_npc_run_away ) && !has_effect( effect_npc_fire_bad ) ) {
        mem_combat.assessment_before_repos = std::round( mem_combat.assess_enemy );
        if( mem_combat.assess_ally < mem_combat.assess_enemy ) {
            // Each time NPC decides to run away, their panic increases, which
            // increases likelihood and duration of running away. if they run to a
            // more advantageous position, they'll reassess and rally.
            time_duration run_away_for =
                std::max( 2_turns + 1_turns * mem_combat.panic, 20_turns );

            if( mem_combat.reposition_countdown <= 0 ) {
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "%s decides to reposition.  Has not yet decided to flee.",
                               name );
                mem_combat.repositioning = true;
                add_effect( effect_npc_run_away, run_away_for );
                path.clear();
            } else {
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "%s still wants to reposition, but they just tried.",
                               name );
            }
            // The odds apply to this decision, including its cancellation check.
            // Only the fear increment carries into the next assessment and its timer.
            const int change = std::min( rng( 1, 3 ) + get_pain() / 5 - personality.bravery, 1 );
            flight_pressure = std::trunc( mem_combat.panic *
                                          ( mem_combat.assess_enemy / ( mem_combat.assess_ally + 0.5f ) ) ) + change;
            mem_combat.panic += change;

            if( flight_pressure - personality.bravery >=
                mem_combat.failing_to_reposition ) {
                // NPC hasn't yet failed to get away
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "%s upgrades reposition to flat out retreat.", name );
                mem_combat.repositioning =
                    false; // we're not just moving, we're running.
                warn_about( "run_away", run_away_for );
                if( !is_player_ally() ) {
                    set_attitude( NPCATT_FLEE_TEMP );
                }
                if( flight_pressure > 5 && is_player_ally() &&
                    sees( here, player_character.pos_bub( here ) ) ) {
                    // consider warning player about panic
                    int panic_alert = rl_dist( pos_bub(), player_character.pos_bub() ) -
                                      player_character.get_per();
                    if( flight_pressure - personality.bravery > panic_alert ) {
                        if( one_in( 4 ) && flight_pressure < 10 + personality.bravery ) {
                            add_msg( m_bad, _( "%s is starting to panic a bit." ), name );
                        } else if( flight_pressure >= 10 + personality.bravery ) {
                            add_msg( m_bad, _( "%s is panicking!" ), name );
                        }
                    }
                }
            }
        } else if( failed_reposition ||
                   ( mem_combat.assess_ally / 3.0f + mem_combat.my_defence_assess <
                     mem_combat.assess_enemy * mem_combat.swarm_count ) ) {
            add_msg_debug( debugmode::DF_NPC_COMBATAI,
                           "<color_light_gray>%s considers "
                           "</color>repositioning<color_light_gray> from swarming "
                           "enemies.</color>",
                           name );
            if( failed_reposition ) {
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "%s failed repositioning, trying again.", name );
                mem_combat.failing_to_reposition++;
            } else {
                add_msg_debug( debugmode::DF_NPC_COMBATAI,
                               "%s decided to reposition/kite due to %i nearby enemies.",
                               name, mem_combat.swarm_count );
            }
            mem_combat.repositioning = true;
            // you chose not to run, but there are enough of them coming in that you
            // should probably back away a bit.

            time_duration run_away_for = 2_turns;
            add_effect( effect_npc_run_away, run_away_for );
            path.clear();
        } else {
            // Things seem to be going okay, reset/reduce "worry" memories.
            if( mem_combat.panic > 0 ) {
                mem_combat.panic -= 1;
            }
            mem_combat.failing_to_reposition = 0;
        }
    }
    mem_combat.panic = std::max( 0, mem_combat.panic );
    add_msg_debug( debugmode::DF_NPC_COMBATAI,
                   "%s <color_magenta>panic level</color> is up to %i.", name,
                   mem_combat.panic );
    if( mem_combat.failing_to_reposition > 2 && has_effect( effect_npc_run_away ) &&
        !has_effect( effect_npc_fire_bad ) ) {
        // Lack of improvement can end a discretionary reposition. It is not
        // evidence that an ongoing emergency has passed. Let its existing
        // effect count down, without extending it or granting another action.
        const bool still_fleeing = failed_reposition && !mem_combat.repositioning &&
                                    mem_combat.assessment_before_repos > 0 && mem_combat.assess_enemy > 0;
        if( !still_fleeing && std::max( 0.0, flight_pressure ) - personality.bravery <
            mem_combat.failing_to_reposition ) {
            add_msg_debug( debugmode::DF_NPC_COMBATAI,
                           "%s decided running away was futile.", name );
            mem_combat.reposition_countdown = 4;
            remove_effect( effect_npc_run_away );
            path.clear();
        }
    }
}

bool npc::is_safe() const
{
    return ai_cache.total_danger <= 0;
}

void npc::regen_ai_cache()
{
    map &here = get_map();
    auto i = std::begin( ai_cache.sound_alerts );
    creature_tracker &creatures = get_creature_tracker();
    if( has_trait( trait_RETURN_TO_START_POS ) &&
        mission != NPC_MISSION_CAMP_RESIDENT ) {
        if( !guard_pos ) {
            guard_pos = pos_abs();
        }
    }
    if( !ai_cache.guard_pos && guard_pos ) {
        ai_cache.guard_pos = guard_pos;
    }
    while( i != std::end( ai_cache.sound_alerts ) ) {
        if( sees( here, here.get_bub( tripoint_abs_ms( i->abs_pos ) ) ) ) {
            // if they were responding to a call for guards because of thievery
            npc *const sound_source =
                creatures.creature_at<npc>( here.get_bub( tripoint_abs_ms( i->abs_pos ) ) );
            if( sound_source ) {
                if( my_fac == sound_source->my_fac && sound_source->known_stolen_item ) {
                    sound_source->known_stolen_item = nullptr;
                    set_attitude( NPCATT_RECOVER_GOODS );
                }
            }
            i = ai_cache.sound_alerts.erase( i );
            if( ai_cache.sound_alerts.size() == 1 ) {
                path.clear();
            }
        } else {
            ++i;
        }
    }
    float old_assessment = ai_cache.danger_assessment;
    ai_cache.friends.clear();
    ai_cache.hostile_guys.clear();
    ai_cache.neutral_guys.clear();
    ai_cache.target = shared_ptr_fast<Creature>();
    ai_cache.ordered_subject = shared_ptr_fast<Creature>();
    ai_cache.ally = shared_ptr_fast<Creature>();
    ai_cache.can_heal.clear_all();
    ai_cache.danger = 0.0f;
    ai_cache.total_danger = 0.0f;
    item &weapon =
        get_wielded_item() ? *get_wielded_item() : null_item_reference();
    ai_cache.my_weapon_value = evaluate_weapon( weapon );
    ai_cache.dangerous_explosives = find_dangerous_explosives();
    mem_combat.formation_distance = -1;

    mem_combat.assess_enemy = 0.0f;
    mem_combat.assess_ally = 0.0f;
    mem_combat.swarm_count = 0;
    if( mem_combat.reposition_countdown > 0 ) {
        mem_combat.reposition_countdown --;
    }

    if( mem_combat.repositioning && !has_effect( effect_npc_run_away ) &&
        !has_effect( effect_npc_fire_bad ) ) {
        // if NPC no longer has the run away effect and isn't fleeing in panic,
        // they can stop moving away.
        mem_combat.repositioning = false;
        mem_combat.reposition_countdown = 1;
        path.clear();
    }

    assess_danger();
    if( old_assessment > NPC_DANGER_VERY_LOW && ai_cache.danger_assessment <= 0 ) {
        warn_about( "relax", 30_minutes );
    } else if( old_assessment <= 0.0f &&
               ai_cache.danger_assessment > NPC_DANGER_VERY_LOW ) {
        warn_about( "general_danger" );
    }
    // Hostility and flight take precedence over reporting a completed mission.
    // Peaceful non-allies can still approach unless leaving a settled encounter.
    if( !is_player_ally() && !is_enemy() && !is_stationary( true ) ) {
        Character &player_character = get_player_character();
        for( ::mission *miss : chatbin.missions_assigned ) {
            // Radio meetings have their own greeting, reveal, and departure.
            if( !miss->get_radio_meeting() && miss->is_complete( getID() ) &&
                !radio_meeting::camp_member_leaving( player_character, *this ) ) {
                // unless the player found an item and already told the NPC he wanted to
                // keep it
                const mission_goal &mgoal = miss->get_type().goal;
                if( ( mgoal == MGOAL_FIND_ITEM || mgoal == MGOAL_FIND_ANY_ITEM ||
                      mgoal == MGOAL_FIND_ITEM_GROUP ) &&
                    has_effect( effect_npc_player_still_looking ) ) {
                    continue;
                }
                if( pos_abs_omt() != player_character.pos_abs_omt() ) {
                    goal = player_character.pos_abs_omt();
                }
                set_attitude( NPCATT_TALK );
                break;
            }
        }
    }
}

static bool is_meal( const activity_id &id )
{
    return id == ACT_CONSUME || id == ACT_CAMP_MEAL;
}

bool npc::in_harms_way() const
{
    return get_ai_danger() > NPC_DANGER_VERY_LOW || sees_hostile_within( rest_watch_radius ) ||
           sees_dangerous_field( pos_bub() ) || has_effect( effect_npc_fire_bad ) ||
           !ai_cache.dangerous_explosives.empty();
}

// NPC drinks from a container on the ground only while this holds
bool npc::may_drink_here() const
{
    return !in_harms_way() && may_occupy_here();
}

void npc::retire_pulp_detour()
{
    if( activity.id() == ACT_PULP ) {
        activity = player_activity();
        current_activity_id = peek_destination_activity().id();
    }
    if( pulp_location && !fetching_item && !path.empty() && goto_to_this_pos != pulp_location &&
        get_map().get_abs( path.back() ) == *pulp_location ) {
        path.clear();
    }
    pulp_location.reset();
}

void npc::resume_interrupted_activity()
{
    activity = backlog.front();
    backlog.pop_front();
    // A follower's own cleanup began under Follow (see address_needs).
    // First aid temporarily took the activity slot. Resuming that cleanup
    // must not turn it into a player job exempt from movement and danger.
    if( current_activity_id == ACT_FIRSTAID && activity.id() == ACT_PULP && pulp_location &&
        has_activity() && previous_mission == NPC_MISSION_NULL && previous_attitude == NPCATT_FOLLOW &&
        !suspended_task && !has_destination() && peek_destination_activity().is_null() ) {
        mission = previous_mission;
        attitude = previous_attitude;
    }
    current_activity_id = activity.id();
}

void npc::abandon_activity()
{
    const bool treatment = activity.id() == ACT_FIRSTAID;
    // not cancel_activity(): that keeps the activity for resuming and drops the task behind it
    activity.canceled( *this );
    activity = player_activity();
    if( !backlog.empty() ) {
        resume_interrupted_activity();
    } else {
        current_activity_id = activity_id::NULL_ID();
        end_cancelled_task();
    }
    if( !treatment ) {
        fetching_item = false;
        wanted_item = {};
    }
}

void npc::revert_ended_task()
{
    revert_after_activity();
    if( is_ally( get_player_character() ) && !assigned_camp && !is_guarding() ) {
        attitude = NPCATT_FOLLOW;
        mission = NPC_MISSION_NULL;
    }
}

void npc::show_destination_task()
{
    current_activity_id = peek_destination_activity().id();
}

void npc::end_cancelled_task()
{
    if( has_activity() && !activity && !has_stashed_activity() && !has_destination() &&
        get_destination_activity().is_null() && !task_on_mission && !suspended_task ) {
        revert_ended_task();
    } else if( has_destination() ) {
        show_destination_task();
    }
}

void npc::execute_llm_intent_action( llm_intent_action action )
{
    if( get_option<bool>( "DEBUG_LLM_INTENT_LOG" ) ) {
        const llm_intent_state &state = llm_intent_state_for( *this );
        llm_intent::log_event( string_format(
                                   "intent execute npc=\"%s\" id=%d request=%s action=%d queued=%d panic_turns=%d calm_turns=%d",
                                   get_name(), getID().get_value(), state.request_id, static_cast<int>( action ),
                                   state.queue.size(), state.panic_forced_turns_remaining, state.calm_turns_remaining ) );
    }
    switch( action ) {
        case llm_intent_action::wait_here: {
            llm_intent_state &state = llm_intent_state_for( *this );
            state.hold_position_active = false;
            talk_function::assign_guard( *this );
            execute_action( npc_pause );
            break;
        }
        case llm_intent_action::hold_position: {
            llm_intent_state &state = llm_intent_state_for( *this );
            state.hold_position_active = true;
            talk_function::assign_guard( *this );
            execute_action( npc_pause );
            break;
        }
        case llm_intent_action::follow_close: {
            llm_intent_state &state = llm_intent_state_for( *this );
            state.hold_position_active = false;
            talk_function::stop_guard( *this );
            rules.set_flag( ally_rule::follow_close );
            rules.set_specific_override_state( ally_rule::follow_close, true );
            execute_action( npc_follow_player );
            break;
        }
        case llm_intent_action::follow_far: {
            llm_intent_state &state = llm_intent_state_for( *this );
            state.hold_position_active = false;
            talk_function::stop_guard( *this );
            rules.clear_flag( ally_rule::follow_close );
            rules.set_specific_override_state( ally_rule::follow_close, false );
            execute_action( npc_follow_player );
            break;
        }
        case llm_intent_action::equip_gun: {
            rules.set_flag( ally_rule::use_guns );
            rules.clear_flag( ally_rule::use_silent );
            rules.set_specific_override_state( ally_rule::use_guns, true );
            rules.set_specific_override_state( ally_rule::use_silent, false );
            if( item *best_gun = evaluate_best_gun() ) {
                wield( *best_gun );
            }
            break;
        }
        case llm_intent_action::equip_melee: {
            rules.clear_flag( ally_rule::use_guns );
            rules.set_specific_override_state( ally_rule::use_guns, false );
            if( item *best_melee = evaluate_best_melee() ) {
                wield( *best_melee );
            } else if( get_wielded_item() && get_wielded_item()->is_gun() ) {
                unwield();
            }
            break;
        }
        case llm_intent_action::equip_bow: {
            rules.set_flag( ally_rule::use_guns );
            rules.set_flag( ally_rule::use_silent );
            rules.set_specific_override_state( ally_rule::use_guns, true );
            rules.set_specific_override_state( ally_rule::use_silent, true );
            item *best_gun = evaluate_best_silent_gun();
            if( best_gun == nullptr ) {
                best_gun = evaluate_best_gun();
            }
            if( best_gun != nullptr ) {
                wield( *best_gun );
            }
            break;
        }
        case llm_intent_action::panic_on: {
            llm_intent_state &state = llm_intent_state_for( *this );
            state.panic_forced_turns_remaining = 20;
            state.calm_turns_remaining = 0;
            state.calm_start_panic = 0;
            state.hold_position_active = false;
            state.move_arrival_state = llm_intent_action::none;
            goto_to_this_pos = std::nullopt;
            add_effect( effect_npc_run_away, 1_turns );
            break;
        }
        case llm_intent_action::panic_off: {
            llm_intent_state &state = llm_intent_state_for( *this );
            state.panic_forced_turns_remaining = 0;
            state.calm_turns_remaining = 30;
            state.calm_start_panic = mem_combat.panic;
            remove_effect( effect_npc_run_away );
            break;
        }
        case llm_intent_action::none:
            break;
    }
    if( get_option<bool>( "DEBUG_LLM_INTENT_LOG" ) ) {
        const llm_intent_state &state = llm_intent_state_for( *this );
        llm_intent::log_event( string_format(
                                   "intent executed npc=\"%s\" id=%d request=%s action=%d panic_turns=%d calm_turns=%d wielded=\"%s\" pos=%s",
                                   get_name(), getID().get_value(), state.request_id, static_cast<int>( action ),
                                   state.panic_forced_turns_remaining, state.calm_turns_remaining,
                                   get_wielded_item() ? get_wielded_item()->tname() : "none", pos_abs().to_string_writable() ) );
    }
}

void npc::apply_llm_intent_target()
{
    llm_intent_state &state = llm_intent_state_for( *this );
    if( state.target_attacks_remaining <= 0 ||
        state.target_turns_remaining <= 0 || state.target_hint.empty() ) {
        return;
    }
    if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
        add_msg( _( "LLM intent target hint: %s (attacks %d, turns %d)" ),
                 state.target_hint, state.target_attacks_remaining,
                 state.target_turns_remaining );
    }

    auto normalize_name = []( std::string text ) -> std::string {
        auto is_space = []( unsigned char c )
        {
            return std::isspace( c ) != 0;
        };
        size_t start = 0;
        while( start < text.size() &&
               is_space( static_cast<unsigned char>( text[start] ) ) )
        {
            ++start;
        }
        size_t end = text.size();
        while( end > start && is_space( static_cast<unsigned char>( text[end - 1] ) ) )
        {
            --end;
        }
        text = text.substr( start, end - start );
        std::transform( text.begin(), text.end(), text.begin(), []( unsigned char c )
        {
            return static_cast<char>( std::tolower( c ) );
        } );
        if( text.rfind( "the ", 0 ) == 0 )
        {
            text = text.substr( 4 );
        }
        return text;
    };
    auto normalize_key = [&]( const std::string & text ) -> std::string {
        std::string out = normalize_name( text );
        bool last_underscore = false;
        for( char &c : out )
        {
            if( std::isspace( static_cast<unsigned char>( c ) ) ) {
                c = '_';
            }
            if( c == '_' ) {
                if( last_underscore ) {
                    c = '\0';
                }
                last_underscore = true;
            } else {
                last_underscore = false;
            }
        }
        out.erase( std::remove( out.begin(), out.end(), '\0' ), out.end() );
        return out;
    };

    std::string target_hint = normalize_key( state.target_hint );
    if( target_hint.empty() ) {
        if( state.active_status.kind == llm_action_kind::attack_target ) {
            finish_llm_action( llm_action_phase::blocked, "attack.target_invalid" );
        }
        state.target_hint.clear();
        state.target_attacks_remaining = 0;
        state.target_turns_remaining = 0;
        return;
    }
    if( state.active_status.kind != llm_action_kind::attack_target ) {
        begin_llm_action( llm_action_kind::attack_target, state.target_hint,
                          state.target_hint );
    }

    Creature *best = nullptr;
    int best_match = 0;
    int best_dist = 0;
    bool matched_legend = false;
    bool bound_handle = false;
    map &here = get_map();
    if( target_hint.size() == 1 ) {
        const auto legend_it = state.legend_targets.find( target_hint[0] );
        if( legend_it != state.legend_targets.end() ) {
            bound_handle = true;
            if( Creature *candidate = legend_it->second.lock().get() ) {
                const int dist = rl_dist( pos_bub(), candidate->pos_bub() );
                const bool visible = candidate != this && !candidate->is_dead_state() &&
                                     dist <= MAX_VIEW_DISTANCE &&
                                     sees( here, *candidate );
                if( visible ) {
                    best = candidate;
                    best_match = 2;
                    best_dist = dist;
                    matched_legend = true;
                }
            }
        }
    }
    // A letter bound to an absent body cannot become a substring search.
    if( !bound_handle ) {
        for( Creature &critter : g->all_creatures() ) {
            if( &critter == this ) {
                continue;
            }
            if( pos_abs() == critter.pos_abs() ) {
                continue;
            }
            const int dist = rl_dist( pos_bub(), critter.pos_bub() );
            if( dist > MAX_VIEW_DISTANCE ) {
                continue;
            }
            if( !sees( here, critter ) ) {
                continue;
            }
            std::vector<std::string> names;
            names.reserve( 4 );
            const std::string disp_name = normalize_name( critter.disp_name() );
            if( !disp_name.empty() ) {
                names.push_back( disp_name );
                const std::string disp_key = normalize_key( disp_name );
                if( disp_key != disp_name ) {
                    names.push_back( disp_key );
                }
            }
            if( critter.is_avatar() ) {
                const std::string player_name = normalize_name( critter.get_name() );
                if( !player_name.empty() ) {
                    names.push_back( player_name );
                    const std::string player_key = normalize_key( player_name );
                    if( player_key != player_name ) {
                        names.push_back( player_key );
                    }
                }
                names.emplace_back( "player" );
                names.emplace_back( "you" );
            }
            if( names.empty() ) {
                continue;
            }
            int match = 0;
            for( const std::string &name : names ) {
                if( name == target_hint ) {
                    match = 2;
                    break;
                } else if( name.find( target_hint ) != std::string::npos ) {
                    match = std::max( match, 1 );
                }
            }
            if( match == 0 && target_hint.size() == 1 ) {
                const std::string &sym = critter.symbol();
                if( sym.size() == 1 && sym[0] == target_hint[0] ) {
                    match = 1;
                }
            }
            if( match == 0 ) {
                continue;
            }
            if( best == nullptr || match > best_match ||
                ( match == best_match && dist < best_dist ) ) {
                best = &critter;
                best_match = match;
                best_dist = dist;
            }
        }
    }

    if( best != nullptr ) {
        ai_cache.target = g->shared_from( *best );
        ai_cache.ordered_subject = ai_cache.target;
        const bool already_hostile =
            std::any_of( ai_cache.hostile_guys.begin(), ai_cache.hostile_guys.end(),
        [&]( const weak_ptr_fast<Creature> &entry ) {
            return entry.lock().get() == best;
        } );
        if( !already_hostile ) {
            ai_cache.hostile_guys.emplace_back( ai_cache.target );
        }
        const item_location weapon = get_wielded_item();
        const bool npc_ranged = weapon && weapon->is_gun();
        if( best->is_monster() ) {
            ai_cache.danger = std::max(
                                  evaluate_monster( static_cast<const monster &>( *best ), best_dist ),
                                  NPC_DANGER_VERY_LOW );
        } else if( best->is_npc() || best->is_avatar() ) {
            ai_cache.danger =
                std::max( evaluate_character( static_cast<const Character &>( *best ),
                                              npc_ranged, true ),
                          NPC_DANGER_VERY_LOW );
        } else {
            ai_cache.danger = NPC_DANGER_VERY_LOW;
        }
        update_llm_action_phase(
        llm_action_phase::precheck, "", {
            string_format( "resolved_target=%s", best->disp_name() ),
            string_format( "dist=%d", best_dist ),
            matched_legend ? "matched_legend=true" : "matched_legend=false"
        } );
        if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
            add_msg( _( "LLM intent target resolved to %s at dist %d" ),
                     best->disp_name(), best_dist );
        }
    } else {
        if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
            add_msg( _( "LLM intent target '%s' not found" ), state.target_hint );
        }
    }

    state.target_turns_remaining -= 1;
    if( state.target_turns_remaining <= 0 ) {
        if( state.active_status.kind == llm_action_kind::attack_target ) {
            finish_llm_action( llm_action_phase::cancelled, "attack.expired" );
        }
        state.target_hint.clear();
        state.target_attacks_remaining = 0;
        state.target_turns_remaining = 0;
    }
}

bool npc::apply_llm_give( bool safe )
{
    llm_intent_state &state = llm_intent_state_for( *this );
    if( !state.giving ) {
        return false;
    }
    auto stop = [&]( const std::string & reason ) {
        state.giving.reset();
        path.clear();
        finish_llm_action( llm_action_phase::blocked, reason );
    };
    if( !safe || attitude == NPCATT_FLEE || attitude == NPCATT_FLEE_TEMP ||
        has_effect( effect_npc_run_away ) || state.panic_forced_turns_remaining > 0 ) {
        stop( "give.danger" );
        return false; // ordinary danger response retains priority
    }
    llm_intent_state::gift &gift = *state.giving;
    Character *recipient = gift.avatar ? &get_player_character() : g->find_npc( gift.recipient );
    map &here = get_map();
    if( !is_player_ally() || is_dead_state() || recipient == nullptr ||
        recipient == this || recipient->getID() != gift.recipient ||
        recipient->is_dead_state() || recipient->is_hallucination() || recipient->in_sleep_state() ||
        ( recipient->is_npc() && !static_cast<npc *>( recipient )->is_player_ally() ) ||
        !is_ally( *recipient ) || attitude_to( *recipient ) == Attitude::HOSTILE ||
        recipient->attitude_to( *this ) == Attitude::HOSTILE || posz() != recipient->posz() ||
        !here.inbounds( recipient->pos_bub() ) || !here.passable( recipient->pos_bub() ) ||
        !sees( here, *recipient ) ) {
        stop( "give.recipient_changed" );
        mod_moves( -100 );
        return true;
    }
    item *selected = gift.selected.get_item();
    if( selected == nullptr || !has_item( *selected ) ) {
        stop( "give.item_missing" );
        mod_moves( -100 );
        return true;
    }
    if( llm_intent::gift_tree_identity( *selected ) != gift.tree ) {
        stop( "give.item_changed" );
        mod_moves( -100 );
        return true;
    }
    if( rl_dist( pos_bub(), recipient->pos_bub() ) == 1 &&
        here.passable( pos_bub() ) &&
        here.clear_path( pos_bub(), recipient->pos_bub(), 1, 1, 100 ) ) {
        // Check recipient consent separately from native capacity and ownership.
        if( const npc *receiver = dynamic_cast<const npc *>( recipient );
            receiver && ( !receiver->is_player_ally() ||
                          !receiver->will_accept_from_player( *selected ) ) ) {
            stop( "give.refused" );
            mod_moves( -100 );
            return true;
        }
        update_llm_action_phase( llm_action_phase::executing );
        // Consume before ownership callbacks can reenter native NPC processing.
        state.giving.reset();
        const auto result = recipient->receive_gift( *this, *selected );
        path.clear();
        if( result.success() ) {
            finish_llm_action( llm_action_phase::completed );
        } else {
            finish_llm_action( llm_action_phase::blocked, result.str() );
        }
        mod_moves( -100 );
        return true;
    }
    std::vector<tripoint_bub_ms> approach;
    for( const tripoint_bub_ms &p : here.points_in_radius( recipient->pos_bub(), 1 ) ) {
        if( p.z() != posz() || p == recipient->pos_bub() || !here.passable( p ) ||
            get_creature_tracker().creature_at( p ) ||
            !here.clear_path( p, recipient->pos_bub(), 1, 1, 100 ) ) {
            continue;
        }
        auto candidate = here.route( pos_bub(), pathfinding_target::point( p ),
                                     get_pathfinding_settings( true ), get_path_avoid() );
        if( !candidate.empty() && ( approach.empty() || candidate.size() < approach.size() ) ) {
            approach = std::move( candidate );
        }
    }
    if( approach.empty() || has_flag( json_flag_CANNOT_MOVE ) ) {
        stop( "give.no_path" );
        mod_moves( -100 );
        return true;
    }
    update_llm_action_phase( llm_action_phase::waiting, "give.approaching" );
    path = std::move( approach );
    move_to_next();
    return true;
}

bool npc::apply_llm_intent_item_targets()
{
    llm_intent_state &state = llm_intent_state_for( *this );
    if( state.look_around_targets.empty() ) {
        return false;
    }
    if( attitude == NPCATT_FLEE || attitude == NPCATT_FLEE_TEMP ||
        has_effect( effect_npc_flee_player ) ) {
        llm_intent::log_event( string_format(
                                   "look_around apply skipped npc=\"%s\" id=%d primary=%s secondary=%s reason=flee_guard attitude=%d flee_effect=%s",
                                   get_name(), getID().get_value(), state.request_id,
                                   state.look_around_request_id, static_cast<int>( attitude ),
                                   has_effect( effect_npc_flee_player ) ? "true" : "false" ) );
        return false;
    }
    if( fetching_item ) {
        llm_intent::log_event( string_format(
                                   "look_around apply skipped npc=\"%s\" id=%d primary=%s secondary=%s reason=already_fetching",
                                   get_name(), getID().get_value(), state.request_id,
                                   state.look_around_request_id ) );
        return true;
    }

    map &here = get_map();
    static constexpr int look_radius = 5;
    while( !state.look_around_targets.empty() ) {
        const llm_item_target target = state.look_around_targets.front();
        llm_intent::log_event( string_format(
                                   "look_around apply begin npc=\"%s\" id=%d primary=%s secondary=%s target=%s queued=%d",
                                   get_name(), getID().get_value(), state.request_id,
                                   state.look_around_request_id, target.name,
                                   static_cast<int>( state.look_around_targets.size() ) ) );
        item_location best_item;
        tripoint_bub_ms best_pos = tripoint_bub_ms::invalid;
        int best_dist = 0;
        bool found = false;
        int zone_skipped_points = 0;

        const auto consider = [&]( const tripoint_bub_ms & p, item_location loc,
        item & node ) {
            if( llm_intent::normalize_item_label( node.tname( 1, false ) ) != target.name ) {
                return;
            }
            if( !::good_for_llm_targeted_pickup( node, *this, p ) ) {
                return;
            }
            const int dist = rl_dist( pos_bub(), p );
            if( !found || dist < best_dist ) {
                best_item = std::move( loc );
                best_pos = p;
                best_dist = dist;
                found = true;
            }
        };

        for( const tripoint_bub_ms &p :
             closest_points_first( pos_bub(), look_radius ) ) {
            if( is_player_ally() && g->check_zone( zone_type_NO_NPC_PICKUP, p ) ) {
                ++zone_skipped_points;
                continue;
            }
            if( !here.sees_some_items( p, *this ) || !sees( here, p ) ) {
                continue;
            }
            for( item &it : here.i_at( p ) ) {
                item_location base_loc{ map_cursor{ tripoint_bub_ms( p ) }, &it };
                it.visit_items( [&]( item * node, item * ) {
                    if( node == nullptr || node->is_corpse() ) {
                        return VisitResponse::NEXT;
                    }
                    consider( p, node == &it ? base_loc : item_location( base_loc, node ),
                              *node );
                    return VisitResponse::NEXT;
                } );
            }
            const optional_vpart_position vp = here.veh_at( p );
            if( !vp ) {
                continue;
            }
            const std::optional<vpart_reference> cargo = vp.cargo();
            if( !cargo || cargo->has_feature( "LOCKED" ) || !would_take_that( cargo->vehicle(), p ) ) {
                continue;
            }
            for( item &it : cargo->items() ) {
                item_location base_loc{
                    vehicle_cursor{
                        cargo->vehicle(),
                        static_cast<ptrdiff_t>( cargo->part_index() )},
                    &it};
                it.visit_items( [&]( item * node, item * ) {
                    if( node == nullptr || node->is_corpse() ) {
                        return VisitResponse::NEXT;
                    }
                    consider( p, node == &it ? base_loc : item_location( base_loc, node ),
                              *node );
                    return VisitResponse::NEXT;
                } );
            }
        }

        if( found && best_pos != tripoint_bub_ms::invalid ) {
            llm_intent::log_event( string_format(
                                       "look_around apply selected npc=\"%s\" id=%d primary=%s secondary=%s target=%s zone_skips=%d",
                                       get_name(), getID().get_value(), state.request_id,
                                       state.look_around_request_id, target.name,
                                       zone_skipped_points ) );
            wanted_item_pos = best_pos;
            wanted_item = best_item;
            fetching_item = true;
            state.look_around_active_target = target;
            state.look_around_targets.pop_front();
            begin_llm_action( llm_action_kind::look_around_pickup, target.name,
                              target.name, here.get_abs( best_pos ), state.look_around_request_id );
            return true;
        }
        begin_llm_action( llm_action_kind::look_around_pickup, target.name,
                          target.name, std::nullopt, state.look_around_request_id );
        finish_llm_action( llm_action_phase::blocked, "pickup.item_missing" );
        llm_intent::log_event( string_format(
                                   "look_around apply blocked npc=\"%s\" id=%d primary=%s secondary=%s target=%s reason=pickup.item_missing zone_skips=%d",
                                   get_name(), getID().get_value(), state.request_id,
                                   state.look_around_request_id, target.name,
                                   zone_skipped_points ) );
        state.look_around_targets.pop_front();
    }

    return false;
}

// A personal return belongs to the resident. Keep its one native path and
// recheck the first unconsumed strategic edge after an interruption.
static bool prepare_camp_return( npc &who )
{
    if( !who.assigned_camp ) {
        return false;
    }
    const tripoint_abs_omt target = *who.assigned_camp;
    tripoint_abs_omt origin = who.pos_abs_omt();
    if( origin == target ) {
        return true;
    }
    origin.z() = 0;
    const overmap_path_params params = overmap_path_params::for_npc();
    if( who.goal == target && !who.omt_path.empty() && who.omt_path.front() == target ) {
        const auto next = std::find_if( who.omt_path.rbegin(), who.omt_path.rend(),
        [&]( const tripoint_abs_omt & p ) {
            return p != origin;
        } );
        if( next != who.omt_path.rend() && overmap_travel_step_valid( origin, *next, params ) ) {
            return true;
        }
    }
    who.goal = target;
    who.omt_path.clear();
    who.path.clear();
    if( !who.local_combat ) {
        who.local_combat = std::make_unique<npc_local_combat>();
    }
    std::optional<npc_local_combat::camp_delay> &delay = who.local_combat->camp;
    const auto exits = [&]() {
        unsigned mask = 0;
        for( const tripoint &offset : eight_horizontal_neighbors ) {
            mask = mask * 2 + overmap_travel_step_valid( origin, origin + offset, params );
        }
        return mask;
    };
    if( delay && ( delay->origin != origin || delay->goal != target || delay->edges != exits() ) ) {
        delay.reset();
    }
    if( delay && calendar::turn < delay->retry ) {
        return false;
    }
    if( npc_combat_probe::active ) {
        ++npc_combat_probe::active->personal_routes;
    }
    who.omt_path = overmap_buffer.get_travel_path( origin, target, params ).points;
    if( !who.omt_path.empty() ) {
        delay.reset();
        return true;
    }
    const int failures = delay ? std::min( 3, delay->failures + 1 ) : 1;
    delay = npc_local_combat::camp_delay{ origin, target, exits(), failures,
                                          calendar::turn + ( 1 << failures ) * 1_turns };
    return false;
}

// Keep a close leader's return lane open. Move once to a diagonal,
// never across the leader or towards an approaching enemy.
static bool yield_to_leader( npc &who, const Creature *foe )
{
    const Character &leader = get_player_character();
    const auto at = who.pos_bub();
    const auto from = leader.pos_bub();
    const point d = ( at - from ).xy().raw();
    if( std::abs( d.x ) + std::abs( d.y ) != 1 || at.z() != from.z() ||
        !following_close( who ) || !who.sees( get_map(), leader ) ) {
        return false;
    }
    // A passing leader already has a clear lane. Yielding again from
    // beside them would spend a move walking against their progress.
    if( who.local_combat && who.local_combat->leader_seen == calendar::turn &&
        who.local_combat->leader_at == leader.pos_abs() ) {
        const point step = who.local_combat->leader_step;
        if( step != point::zero && d.x * step.x + d.y * step.y <= 0 &&
            !leader.has_flag( json_flag_GRAB ) ) {
            return false;
        }
    }
    if( foe && ( !who.sees( get_map(), *foe ) ||
                 rl_dist( at, foe->pos_bub() ) <= rl_dist( from, foe->pos_bub() ) ||
                 rl_dist( at, foe->pos_bub() ) <= 1 ) ) {
        return false;
    }
    map &here = get_map();
    for( const point &side : { point( d.y, -d.x ), point( -d.y, d.x ) } ) {
        const auto p = at + side;
        if( npc_local_combat::legal_step( who, p ) && here.has_floor_or_water( p ) &&
            !here.has_flag( ter_furn_flag::TFLAG_DOOR, p ) &&
            ( !foe || rl_dist( p, foe->pos_bub() ) >= rl_dist( at, foe->pos_bub() ) ) ) {
            who.path.clear();
            who.move_to( p, true );
            return true;
        }
    }
    return false;
}

// Only self-selected cleanup borrows time from Follow. Assigned activities
// and their suspended parent jobs keep their own interruption rules.
static bool defer_companion_cleanup( npc &who, const npc_short_term_cache &cache )
{
    const avatar &leader = get_avatar();
    if( !leader.follower_ids.count( who.getID() ) || who.has_player_activity() ||
        who.has_destination_activity() || who.has_active_operation_duty() || who.has_companion_mission() ) {
        return false;
    }
    // A resumed claim may refer to a corpse the companion has left behind.
    if( who.activity.id() == ACT_PULP && !who.can_do_pulp() ) {
        return true;
    }
    if( !who.rules.has_flag( ally_rule::allow_pulp ) || who.rules.has_flag( ally_rule::hold_the_line ) ||
        who.goto_to_this_pos ) {
        return true;
    }
    if( who.get_attitude() != NPCATT_FOLLOW || who.mission != NPC_MISSION_NULL ) {
        return false;
    }
    // A withdrawn or forbidden attack target doesn't mean the coast is clear.
    // Use this assessment, including close weak contacts discounted by it.
    if( who.danger_assessment() > 0 || who.current_target() ||
        ( who.local_combat && who.local_combat->breach_risk( who ) ) ||
        !cache.dangerous_explosives.empty() || who.has_effect( effect_npc_fire_bad ) ||
        who.has_effect( effect_npc_run_away ) || who.sees_dangerous_field( who.pos_bub() ) ) {
        return true;
    }
    if( who.mem_combat.assess_enemy > 0 ) {
        for( const auto &contact : cache.hostile_guys ) {
            const auto other = contact.lock();
            if( other && rl_dist( other->pos_bub(), who.pos_bub() ) <= rest_watch_radius ) {
                return true;
            }
        }
    }
    return leader.in_vehicle || !who.may_occupy_here() ||
           ( who.local_combat && who.local_combat->leader_seen == calendar::turn &&
             who.local_combat->leader_step != point::zero );
}

void npc::move( const std::optional<tripoint_abs_ms> &homeward_departure )
{
    move_impl( homeward_departure, false );
}

void npc::move_impl( const std::optional<tripoint_abs_ms> &homeward_departure, bool assessed )
{
    const int moves_at_decision = get_moves();
    ai_cache.decisions++;
    reconcile_sleep_session();
    reconcile_active_operation_sleep();
    const map &here = get_map();

    const bandit_live_world::site_record *assault_site =
        bandit_live_world::active_local_assault_site_for(
            overmap_buffer.global_state.bandit_live_world, getID() );
    const bandit_live_world::site_record *withdrawal_site =
        bandit_live_world::active_hostile_withdrawal_site_for(
            overmap_buffer.global_state.bandit_live_world, getID() );
    const bool fight_withdrawal = withdrawal_site != nullptr &&
                                  withdrawal_site->active_hostile_operation.operation_kind ==
                                  bandit_live_world::hostile_operation_kind::shakedown;
    const bool fight_withdrawal_order = fight_withdrawal &&
                                       ( ( goto_to_this_pos && !path.empty() ) ||
                                         ( has_omt_destination() && goal == withdrawal_site->anchor &&
                                           !omt_path.empty() && omt_path.front() == withdrawal_site->anchor ) );
    // An authenticated hostile home return owns its actual travel order ahead of
    // incidental camp pickup and guarding, independently of the signal target's
    // altitude. The shared predicate validates the current reserved survivor.
    const bool hostile_home_return = has_hostile_home_return_order( *this );
    const bool hostile_approach = has_hostile_travel_order( *this, hostile_travel_leg::approach );
    if( assault_site != nullptr ) {
        const auto &reservation = assault_site->active_hostile_operation.reservation;
        reconcile_active_assault_routine( assault_site->site_id + ":" +
                                          reservation.activity_id + "#" +
                                          std::to_string( reservation.generation ) );
    }

    // A worker can still be executing an issued patrol guard order after its
    // priority was disabled.  Reconcile that stale order before guard behavior
    // can select another turn, rather than waiting for worker_downtime (which a
    // GUARD_PATROL mission does not necessarily reach).
    if( has_camp_patrol_order() &&
        job.get_priority_of_job( ACT_CAMP_PATROL ) <= 0 ) {
        clear_camp_patrol_order();
    }

    // don't just return from this function without doing something
    // that will eventually subtract moves, or change the NPC to a different type
    // of action. because this will result in an infinite loop
    if( attitude == NPCATT_FLEE ) {
        set_attitude( NPCATT_FLEE_TEMP ); // Only run for so many hours
    } else if( attitude == NPCATT_FLEE_TEMP &&
               !has_effect( effect_npc_flee_player ) ) {
        // Restore only the native expiry of an interrupted sorting job. Explicit
        // orders/reset callers of set_attitude(NULL) keep their original meaning.
        const bool resume_sorting = mission == NPC_MISSION_ACTIVITY &&
                                    previous_attitude == NPCATT_ACTIVITY &&
                                    peek_destination_activity().id() == ACT_MOVE_LOOT;
        set_attitude( resume_sorting ? NPCATT_ACTIVITY : NPCATT_NULL );
    }
    if( !assessed ) {
        regen_ai_cache();
    }
    {
        llm_intent_state &state = llm_intent_state_for( *this );
        if( state.panic_forced_turns_remaining > 0 ) {
            add_effect( effect_npc_run_away, 1_turns );
            mem_combat.panic = std::max( mem_combat.panic, 20 );
            state.panic_forced_turns_remaining--;
            state.calm_turns_remaining = 0;
            state.calm_start_panic = 0;
        } else if( state.calm_turns_remaining > 0 ) {
            if( state.calm_start_panic < mem_combat.panic ) {
                state.calm_start_panic = mem_combat.panic;
            }
            const int cap =
                ( state.calm_start_panic * state.calm_turns_remaining ) / 30;
            mem_combat.panic = std::min( mem_combat.panic, cap );
            if( has_effect( effect_npc_run_away ) ) {
                remove_effect( effect_npc_run_away );
            }
            state.calm_turns_remaining--;
            if( state.calm_turns_remaining == 0 ) {
                state.calm_start_panic = 0;
            }
        }
    }
    // NPCs under operation or casting spells should just stay still
    if( activity.id() == ACT_OPERATION || activity.id() == ACT_SPELLCASTING ) {
        cancel_llm_give( "give.interrupted_activity" );
        execute_action( npc_player_activity );
        return;
    }
    // close the door it just walked through: finish it before deciding anything, or a
    // need executor keeps the activity attitude and a follower stops following
    if( activity.id() == ACT_CLOSE_TILE ) {
        const bool emergency = has_effect( effect_npc_fire_bad ) ||
                               !ai_cache.dangerous_explosives.empty() ||
                               ( has_effect( effect_npc_run_away ) && !mem_combat.repositioning );
        if( !emergency || !is_player_ally() || has_destination() || has_destination_activity() ||
            has_companion_mission() || has_active_operation_duty() ) {
            execute_action( npc_player_activity );
            return;
        }
        // Don't resume this obsolete close when the emergency ends.
        activity.canceled( *this );
        activity = player_activity();
        if( backlog.empty() ) {
            revert_after_activity();
        } else {
            resume_interrupted_activity();
        }
    }
    // Stasis NPCs are completely inert until activated via dialogue.
    if( has_trait( trait_NPC_STASIS ) ) {
        move_pause();
        return;
    }
    act_on_danger_assessment();
    // Reaching the ordered formation after breaking contact completes
    // a voluntary regroup. Don't turn its remaining timer into a new
    // random walk. Panic, explicit exits and immediate hazards keep control.
    if( mem_combat.repositioning && has_effect( effect_npc_run_away ) &&
        path.empty() && following_close( *this ) && local_combat &&
        local_combat->leader_seen == calendar::turn &&
        rl_dist( pos_abs(), local_combat->leader_at ) <= follow_distance() &&
        quiet_formation( *this, ai_cache ) &&
        !here.straight_route( pos_bub(), get_avatar().pos_bub() ).empty() ) {
        remove_effect( effect_npc_run_away );
    }

    // Treatment belongs to the original patient. A saved ID alone does
    // not keep them within reach after either participant has moved.
    if( activity.id() == ACT_FIRSTAID ) {
        const auto *aid = dynamic_cast<const firstaid_activity_actor *>( activity.actor.get() );
        if( aid && aid->patient_id() != getID() ) {
            const Character *patient = aid->patient_id() == get_avatar().getID() ?
                                       static_cast<const Character *>( &get_avatar() ) : g->find_npc( aid->patient_id() );
            if( !patient || patient->is_dead_state() || !is_adjacent( patient, true ) ) {
                abandon_activity();
            }
        }
    }

    const bool camp_order = ( activity.id() == ACT_PULP || pulp_location ) &&
                            radio_meeting::has_camp_order( *this );
    if( camp_order || ( pulp_location && ( !activity || activity.id() == ACT_PULP ) &&
                        defer_companion_cleanup( *this, ai_cache ) ) ) {
        if( camp_order ) {
            path.clear();
        }
        retire_pulp_detour();
    } else if( activity.id() == ACT_PULP && !peek_destination_activity().is_null() &&
               !can_do_pulp() ) {
        // Escape or combat may have moved us away from the interrupted corpse.
        revert_after_activity();
        pulp_location.reset();
    }
    // meal ends when food is gone or out of reach; obligations and harm judged below
    if( activity.id() == ACT_CONSUME ) {
        const consume_activity_actor *meal =
            dynamic_cast<const consume_activity_actor *>( activity.actor.get() );
        const item_location source = meal == nullptr ? item_location() : meal->location();
        const bool food_gone = meal != nullptr && !meal->has_food();
        if( food_gone || ( source && !source.held_by( *this ) &&
                           rl_dist( pos_abs(), source.pos_abs() ) > 1 ) ) {
            abandon_activity();
        }
    }
    if( is_self_care_activity() ) {
        review_self_care_activity();
    }
    // self-care activities skip the decision tree, which would flood the backlog, but yield
    // to danger so NPC can fight or flee
    if( is_self_care_activity() ) {
        if( !in_harms_way() ) {
            execute_action( npc_player_activity );
            return;
        }
        abandon_activity();
        clear_committed_goal();
    }
    npc_action action = npc_undecided;

    apply_llm_intent_target();

    item_location weapon = get_wielded_item();
    static const std::string no_target_str = "none";
    const Creature *target = current_target();
    const auto unresolved = ai_cache.unresolved.lock();
    const bool assault_search = assault_site != nullptr && attitude != NPCATT_FLEE &&
                                attitude != NPCATT_FLEE_TEMP &&
                                !has_effect( effect_npc_run_away ) &&
                                !has_effect( effect_npc_flee_player );
    const std::string &target_name =
        target != nullptr ? target->disp_name() : no_target_str;
    if( !confident_range_cache ) {
        invalidate_range_cache();
    }
    add_msg_debug( debugmode::DF_NPC,
                   "NPC %s: target = %s, danger = %.1f, range = %d", get_name(),
                   target_name, ai_cache.danger, *confident_range_cache );

    /* This bypasses the logic to determine the npc action, but this all needs to
     * be rewritten anyway. NPC won't avoid dangerous terrain while accompanying
     * the player inside a vehicle to keep them from inadvertently getting
     * themselves run over and/or cause vehicle related errors. NPCs flee from
     * uncontained fires within 3 tiles
     */
    if( !in_vehicle &&
        ( sees_dangerous_field( pos_bub() ) || has_effect( effect_npc_fire_bad ) ) &&
        !has_flag( json_flag_CANNOT_MOVE ) ) {
        const bool underfoot = sees_dangerous_field( pos_bub() );
        if( underfoot ) {
            path.clear();
        } else {
            std::vector<sphere> fires;
            for( const auto &pt : here.points_in_radius( pos_bub(), 2 ) ) {
                if( here.get_field( pt, fd_fire ) &&
                    !here.has_flag( ter_furn_flag::TFLAG_FIRE_CONTAINER, pt ) && sees( here, pt ) ) {
                    fires.emplace_back( pt.raw() );
                }
            }
            if( const auto step = immediate_escape_step( *this, fires ) ) {
                path.clear();
                trace_hostile_decision_for_harness( "move_to", "fire_escape" );
                move_to( *step );
                return;
            }
        }
        const tripoint_bub_ms escape_dir = good_escape_direction( underfoot );
        if( escape_dir != pos_bub() ) {
            trace_hostile_decision_for_harness( "move_to", "fire_escape" );
            move_to( escape_dir );
            return;
        }
    }

    llm_intent_state &state = llm_intent_state_for( *this );
    if( llm_intent::enabled() && !target && ai_cache.dangerous_explosives.empty() &&
        !has_effect( effect_npc_run_away ) && !has_effect( effect_npc_flee_player ) &&
        ( state.response_pending || state.look_around_request_pending ) ) {
        execute_action( npc_pause );
        return;
    }
    const bool llm_item_safe = ai_cache.danger <= 0 && target == nullptr &&
                               !sees_dangerous_field( pos_bub() ) &&
                               !has_effect( effect_npc_fire_bad ) &&
                               !has_effect( effect_npc_flee_player );
    if( state.giving ) {
        if( !llm_intent::enabled() ) {
            cancel_llm_give( "give.disabled" );
        } else if( apply_llm_give( llm_item_safe ) ) {
            return;
        }
    }
    if( llm_intent::enabled() && !fetching_item &&
        !state.look_around_targets.empty() ) {
        llm_intent::log_event( string_format(
                                   "look_around consumer npc=\"%s\" id=%d primary=%s secondary=%s pending=%s queued=%d safe=%s",
                                   get_name(), getID().get_value(), state.request_id,
                                   state.look_around_request_id,
                                   state.look_around_request_pending ? "true" : "false",
                                   static_cast<int>( state.look_around_targets.size() ),
                                   llm_item_safe ? "true" : "false" ) );
        if( !llm_item_safe ) {
            const bool panic_block = attitude == NPCATT_FLEE ||
                                     attitude == NPCATT_FLEE_TEMP ||
                                     has_effect( effect_npc_flee_player ) ||
                                     has_effect( effect_npc_run_away ) ||
                                     state.panic_forced_turns_remaining > 0;
            const llm_item_target blocked_target = state.look_around_targets.front();
            begin_llm_action( llm_action_kind::look_around_pickup, blocked_target.name,
                              blocked_target.name );
            finish_llm_action( llm_action_phase::blocked,
                               panic_block ? "pickup.panic_override"
                               : "pickup.hostile_threat_nearby",
                               panic_block ? std::vector<std::string> {string_format(
                                           "panic=%d", mem_combat.panic )
                                                                      }
                               : std::vector<std::string> {} );
            state.look_around_targets.clear();
            state.look_around_active_target = llm_item_target{};
        } else {
            const bool fetching_before_apply = fetching_item;
            const bool apply_result = apply_llm_intent_item_targets();
            llm_intent::log_event( string_format(
                                       "look_around consumer apply-result npc=\"%s\" id=%d primary=%s secondary=%s before_fetching=%s after_fetching=%s result=%s queued=%d",
                                       get_name(), getID().get_value(), state.request_id,
                                       state.look_around_request_id,
                                       fetching_before_apply ? "true" : "false",
                                       fetching_item ? "true" : "false",
                                       apply_result ? "true" : "false",
                                       static_cast<int>( state.look_around_targets.size() ) ) );
            if( apply_result ) {
                execute_action( npc_pickup );
                return;
            }
        }
    }
    const bool llm_attack_override = state.target_attacks_remaining > 0 &&
                                     state.target_turns_remaining > 0 &&
                                     !state.target_hint.empty();
    auto attempt_llm_forced_attack = [&]() -> bool {
        if( state.target_attacks_remaining <= 0 ||
            state.target_turns_remaining <= 0 || state.target_hint.empty() )
        {
            state.target_loss_grace_turns_remaining = 0;
            return false;
        }
        const bool panic_block =
        attitude == NPCATT_FLEE || attitude == NPCATT_FLEE_TEMP ||
        has_effect( effect_npc_flee_player ) || has_effect( effect_npc_run_away ) ||
        state.panic_forced_turns_remaining > 0;
        if( panic_block )
        {
            finish_llm_action( llm_action_phase::blocked,
                               "attack.morale_or_panic_block",
            {string_format( "panic=%d", mem_combat.panic )} );
            state.target_hint.clear();
            state.target_attacks_remaining = 0;
            state.target_turns_remaining = 0;
            state.target_loss_grace_turns_remaining = 0;
            execute_action( npc_pause );
            return true;
        }
        Creature *forced_target = ai_cache.ordered_subject.lock().get();
        if( !forced_target && current_target() && ai_cache.danger > 0 )
        {
            // Ordinary defense remains possible, without fulfilling the order.
            return false;
        }
        if( forced_target == nullptr )
        {
            if( state.target_loss_grace_turns_remaining > 0 ) {
                state.target_loss_grace_turns_remaining -= 1;
                update_llm_action_phase(
                llm_action_phase::waiting, "attack.reacquire_grace", {
                    string_format( "grace=%d",
                                   state.target_loss_grace_turns_remaining )
                } );
                if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
                    add_msg( _( "LLM intent target lost; grace %d" ),
                             state.target_loss_grace_turns_remaining );
                }
                execute_action( npc_pause );
                return true;
            }
            finish_llm_action( llm_action_phase::blocked, "attack.target_missing" );
            if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
                add_msg( _( "LLM intent target '%s' lost; reverting" ), state.target_hint );
            }
            state.target_hint.clear();
            state.target_attacks_remaining = 0;
            state.target_turns_remaining = 0;
            state.target_loss_grace_turns_remaining = 0;
            return false;
        }

        state.target_loss_grace_turns_remaining = 3;
        npc_action forced = method_of_attack();
        if( forced == npc_do_attack )
        {
            if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
                add_msg( _( "LLM intent forced immediate attack" ) );
            }
            execute_action( forced );
            return true;
        }

        const item_location forced_weapon = get_wielded_item();
        if( forced_weapon && forced_weapon->is_gun() )
        {
            const int dist = rl_dist( pos_bub(), forced_target->pos_bub() );
            const int conf = confident_shoot_range( *forced_weapon, recoil_total() );
            if( dist <= conf ) {
                update_llm_action_phase( llm_action_phase::waiting, "attack.aiming", {
                    string_format( "dist=%d", dist ),
                    string_format( "confident_range=%d", conf )
                } );
                execute_action( npc_aim );
                if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
                    add_msg( _( "LLM intent aiming at %s" ), forced_target->disp_name() );
                }
                return true;
            }
        }

        if( !has_flag( json_flag_CANNOT_MOVE ) && !in_vehicle &&
            rules.engagement != combat_engagement::NO_MOVE &&
            rules.engagement != combat_engagement::FREE_FIRE )
        {
            update_llm_action_phase(
            llm_action_phase::waiting, "attack.advancing", {
                string_format( "target=%s", forced_target->disp_name() ),
                string_format( "dist=%d",
                               rl_dist( pos_bub(), forced_target->pos_bub() ) )
            } );
            update_path( forced_target->pos_bub() );
            move_to_next();
            if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
                add_msg( _( "LLM intent advancing toward %s" ),
                         forced_target->disp_name() );
            }
            return true;
        }
        finish_llm_action( llm_action_phase::blocked, "attack.cannot_move" );
        execute_action( npc_pause );
        return true;
    };
    if( llm_intent::enabled() &&
        state.active != llm_intent_action::none &&
        state.last_applied_turn != calendar::turn ) {
        if( !is_player_ally() ) {
            clear_llm_intent_actions();
        } else {
            const bool llm_safe = ai_cache.danger <= 0 && target == nullptr &&
                                  !sees_dangerous_field( pos_bub() ) &&
                                  !has_effect( effect_npc_fire_bad );
            const bool allow_in_danger =
                state.active == llm_intent_action::equip_gun ||
                state.active == llm_intent_action::equip_melee ||
                state.active == llm_intent_action::equip_bow;
            const bool llm_item_pending =
                fetching_item || !state.look_around_targets.empty() ||
                !state.look_around_active_target.name.empty();
            const bool defer_follow_for_item =
                llm_item_pending &&
                ( state.active == llm_intent_action::follow_close ||
                  state.active == llm_intent_action::follow_far );
            if( !defer_follow_for_item && ( llm_safe || allow_in_danger ) ) {
                execute_llm_intent_action( state.active );
                if( !state.queue.empty() ) {
                    state.queue.pop_front();
                }
                state.active = llm_intent_action::none;
                state.active_turn = calendar::before_time_starts;
                state.last_applied_turn = calendar::turn;
                trace_hostile_decision_for_harness( "llm_intent", "direct_llm_action" );
                return;
            }
        }
    }
    Character &player_character = get_player_character();
    const auto fight_receiver = [&]() {
        if( !assault_search ||
            !bandit_live_world::hostile_shakedown_combat_is_ongoing( *assault_site ) ) {
            return false;
        }
        const auto &visit = assault_site->active_hostile_operation;
        return visit.shakedown_contact_established && visit.shakedown_receiver_is_avatar &&
               visit.shakedown_receiver_id == player_character.getID();
    };
    const auto search_action = [&]() {
        // Physical search retains the assignment. Urgent needs still come
        // before responding to an otherwise unranked, observed receiver.
        const npc_action need = address_needs( NPC_DANGER_VERY_LOW + 1.0f );
        if( need != npc_undecided ) {
            return need;
        }
        if( !target && unresolved.get() == &player_character && fight_receiver() &&
            !has_flag( json_flag_CANNOT_ATTACK ) &&
            clear_threat_line( here, pos_bub(), player_character.pos_bub() ) ) {
            ai_cache.target = unresolved;
            const npc_action response = method_of_attack();
            if( response != npc_undecided ) {
                return response;
            }
            ai_cache.target.reset();
        }
        return goto_to_this_pos && !has_flag( json_flag_CANNOT_MOVE ) ?
               npc_goto_to_this_pos : npc_pause;
    };
    if( state.hold_position_active &&
        rl_dist( pos_bub(), player_character.pos_bub() ) > 15 ) {
        state.hold_position_active = false;
        talk_function::stop_guard( *this );
        if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
            add_msg( _( "LLM hold_position released; resuming follow" ) );
        }
    }
    // Hostility is compatible with retreat. Flight expiry was handled
    // above. Seeing the same opponent must not cancel an active escape.
    if( !is_enemy() && attitude != NPCATT_FLEE_TEMP &&
        guaranteed_hostile() && sees( here, player_character ) ) {
        if( is_player_ally() ) {
            mutiny();
        }
        add_msg_debug( debugmode::DF_NPC,
                       "NPC %s turning hostile because is guaranteed_hostile()",
                       get_name() );
        if( op_of_u.fear > 10 + personality.aggression + personality.bravery ) {
            set_attitude( NPCATT_FLEE_TEMP ); // We don't want to take u on!
        } else {
            set_attitude( NPCATT_KILL );    // Yeah, we think we could take you!
        }
    }

    // Advice is consumed inside the funded native decision. A declined step
    // cannot spend moves and then fall through to a second executor.
    const auto tactical_step = [&]( bool fleeing ) {
        if( assessed || assault_site || withdrawal_site || state.hold_position_active ||
            llm_attack_override || has_flag( json_flag_CANNOT_MOVE ) ) {
            return false;
        }
        const bool leader_seen = local_combat && local_combat->leader_seen == calendar::turn;
        const bool moving = leader_seen && local_combat->leader_step != point::zero;
        const bool covering_reload = leader_seen && !moving && !fleeing && mem_combat.repositioning &&
                                     player_character.activity.id() == ACT_RELOAD &&
                                     player_character.has_flag( json_flag_GRAB );
        const bool escort = ( moving || covering_reload ) && target && path.empty() &&
                            !has_effect( effect_asthma ) &&
                            ( !fleeing || mem_combat.repositioning ) &&
                            rules.engagement == combat_engagement::FREE_FIRE &&
                            !rules.has_flag( ally_rule::forbid_engage ) &&
                            mem_combat.panic == 0 && !has_effect( effect_npc_fire_bad ) &&
                            !has_flag( json_flag_GRAB ) &&
                            ai_cache.hostile_guys.size() <= npc_tactics::max_contacts &&
                            !sees_dangerous_field( pos_bub() ) && following_close( *this );
        const bool moving_together = escort && moving;
        // The voluntary retreat can end just short of the leader.
        // Finish regrouping instead of trying an out-of-reach swing.
        if( escort && covering_reload && rl_dist( pos_bub(), player_character.pos_bub() ) == 2 &&
            weapon && !weapon->is_gun() && !weapon->active && weapon->reach_range( *this ).first == 1 &&
            !is_adjacent( target, true ) && ai_cache.dangerous_explosives.empty() &&
            contacts_at( ai_cache, pos_bub() ) == 0 &&
            contacts_at( ai_cache, player_character.pos_bub() ) > 0 &&
            !zone_manager::get_manager().has_near( zone_type_NPC_RETREAT, pos_abs(), MAX_VIEW_DISTANCE,
                    fac_id ) ) {
            if( const auto flank = free_escort_flank( *this, ai_cache, player_character.pos_bub() ) ) {
                // Leave time for an actual defense before the player
                // finishes. The movement itself pays the normal cost.
                const auto from = pos_bub();
                const bool diagonal = trigdist && from.x() != flank->x() && from.y() != flank->y();
                const int cost = run_cost( here.combined_movecost( from, *flank ), diagonal );
                const int debt = cost - get_moves();
                const int wait = debt < 0 ? 0 : 1 + debt / std::max( 1, get_speed() );
                if( player_character.activity.moves_left > wait * player_character.get_speed() ) {
                    trace_hostile_decision_for_harness( "move_to", "cover_reload" );
                    move_to( *flank, true );
                    return true;
                }
            }
        }
        // A melee follower may still have a clear step alongside
        // a moving leader. Keep their next square free. Don't let an
        // out-of-reach swing end the withdrawal.
        if( moving_together && !player_character.has_flag( json_flag_GRAB ) &&
            rl_dist( pos_bub(), player_character.pos_bub() ) == 2 &&
            ai_cache.dangerous_explosives.empty() && weapon && !weapon->is_gun() &&
            !weapon->active && weapon->reach_range( *this ).first == 1 && !is_adjacent( target, true ) &&
            mem_combat.repositioning && contacts_at( ai_cache, pos_bub() ) == 0 &&
            contacts_at( ai_cache, player_character.pos_bub() ) > 0 &&
            !zone_manager::get_manager().has_near( zone_type_NPC_RETREAT, pos_abs(), MAX_VIEW_DISTANCE,
                    fac_id ) ) {
            const auto dest = player_character.pos_bub();
            const auto p = pos_bub() + local_combat->leader_step;
            if( p != dest && p != dest + local_combat->leader_step && rl_dist( p, dest ) <= 2 &&
                rl_dist( p, target->pos_bub() ) >= rl_dist( pos_bub(), target->pos_bub() ) &&
                open_escort_step( *this, p ) && contacts_at( ai_cache, p ) == 0 ) {
                trace_hostile_decision_for_harness( "move_to", "keep_pace" );
                move_to( p, true );
                return true;
            }
        }
        // An adjacent companion can also step clear of a surround.
        if( moving_together && is_adjacent( &player_character, false ) &&
            contacts_at( ai_cache, pos_bub() ) > 1 &&
            !zone_manager::get_manager().has_near( zone_type_NPC_RETREAT, pos_abs(), MAX_VIEW_DISTANCE,
                    fac_id ) ) {
            const auto dest = player_character.pos_bub();
            for( const auto &p : here.points_in_radius( dest, 1 ) ) {
                if( p != dest && p != dest + local_combat->leader_step &&
                    open_escort_step( *this, p ) && contacts_at( ai_cache, p ) == 0 ) {
                    trace_hostile_decision_for_harness( "move_to", "follow_withdrawal" );
                    move_to( p, true );
                    return true;
                }
            }
        }
        const auto step = npc_tactics::next_step( *this, ai_cache.hostile_guys, fleeing );
        if( !step ) {
            return false;
        }
        trace_hostile_decision_for_harness( *step == pos_bub() ? "pause" : "move_to",
                                            fleeing ? "tactical_escape" : "tactical_position" );
        if( *step == pos_bub() ) {
            move_pause();
        } else {
            path.clear();
            move_to( *step, true );
        }
        return true;
    };

    // A paid step back toward the leader should gain separation.
    // The usual formation radius alone is too loose for a closing mob.
    const auto withdraw_together = [&]() {
        if( !local_combat || !local_combat->approach_seen || assessed || assault_site ||
            withdrawal_site || state.hold_position_active || llm_attack_override ||
            local_combat->leader_seen != calendar::turn || mem_combat.panic != 0 ||
            mem_combat.assess_enemy <= mem_combat.assess_ally ||
            rules.engagement == combat_engagement::NO_MOVE || has_flag( json_flag_CANNOT_MOVE ) ||
            ( has_effect( effect_npc_run_away ) && !mem_combat.repositioning ) ||
            has_effect( effect_npc_fire_bad ) || sees_dangerous_field( pos_bub() ) ||
            has_effect( effect_asthma ) || !ai_cache.dangerous_explosives.empty() ||
            ( weapon && weapon->active && weapon->has_flag( flag_NPC_THROW_NOW ) ) ||
            !npc_tactics::following_leader( *this, false ) ) {
            return false;
        }
        const auto &seen = *local_combat->approach_seen;
        const auto dest = player_character.pos_bub();
        if( seen.when != calendar::turn || ( !seen.closing && !mem_combat.repositioning ) ||
            ( !path.empty() && path.back() != dest && path.back() != dest - local_combat->leader_step ) ||
            zone_manager::get_manager().has_near( zone_type_NPC_RETREAT, pos_abs(), MAX_VIEW_DISTANCE,
                    fac_id ) ) {
            return false;
        }
        const auto best = withdrawal_position( *this, ai_cache, target, dest );
        if( !best ) {
            return false;
        }
        if( *best == pos_bub() ) {
            trace_hostile_decision_for_harness( "pause", "guard_withdrawal" );
            move_pause();
            return true;
        }
        trace_hostile_decision_for_harness( "move_to", seen.nearest == 1 && has_flag( json_flag_GRAB ) ?
                                            "escape_grab" : "approaching_crowd" );
        path.clear();
        move_to( *best, true );
        return true;
    };

    const auto imminent_contact = [&]() {
        const auto &contacts = ai_cache.hostile_guys;
        // A large group can include a single closing threat far down
        // the street. Use the complete personal assessment at the post.
        if( contacts.size() > npc_tactics::max_contacts && local_combat && local_combat->approach_seen &&
            local_combat->approach_seen->when == calendar::turn && !local_combat->approach_seen->shooter ) {
            return local_combat->approach_seen->nearest <= 2;
        }
        return contacts.size() > npc_tactics::max_contacts || std::any_of( contacts.begin(), contacts.end(),
        [&]( const weak_ptr_fast<Creature> &weak ) {
            const auto foe = weak.lock();
            return foe && rl_dist( pos_bub(), foe->pos_bub() ) <= 2;
        } );
    };

    /* NPCs are fairly suicidal so at this point we will do a quick check to see
     * if something nasty is going to happen.
     */

    if( !ai_cache.dangerous_explosives.empty() &&
        !has_flag( json_flag_CANNOT_MOVE ) ) {
        action = npc_escape_explosion;
    } else if( withdrawal_site != nullptr && !fight_withdrawal && goto_to_this_pos &&
               !has_flag( json_flag_CANNOT_MOVE ) ) {
        // The owned raid withdrawal has a real local path to a lower-floor exit.
        // Preserve native explosion/fire escapes above, then take that path even
        // while the ordinary flee attitude would otherwise circle locally.
        action = npc_goto_to_this_pos;
    } else if( withdrawal_site != nullptr && !fight_withdrawal && has_omt_destination() &&
               !has_flag( json_flag_CANNOT_MOVE ) ) {
        action = npc_goto_destination;
    } else if( is_enemy() && vehicle_danger( avoidance_vehicles_radius ) >= 0 &&
               !has_flag( json_flag_CANNOT_MOVE ) ) {
        // TODO: Think about how this actually needs to work, for now assume flee
        // from player
        ai_cache.target = g->shared_from( player_character );
        action = method_of_fleeing();
    } else if( ( is_crouching() || is_prone() ) && !has_effect( effect_asthma ) &&
               !( weapon && weapon->active && weapon->has_flag( flag_NPC_THROW_NOW ) ) &&
               npc_tactics::recover_from_cover( *this, ai_cache.hostile_guys ) ) {
        trace_hostile_decision_for_harness( "walk", "leave_cover" );
        return;
    } else if( is_guarding() && get_guard_post() &&
               ( get_guard_post() == pos_abs() ||
                 ( mission == NPC_MISSION_GUARD_ALLY && !assault_site && !withdrawal_site &&
                   !has_active_operation_duty() && !has_active_llm_action_status() &&
                   !in_vehicle && !is_mounted() ) ) &&
               rules.engagement == combat_engagement::NO_MOVE &&
               rules.has_flag( ally_rule::hold_the_line ) && rules.has_flag( ally_rule::forbid_engage ) &&
               has_effect( effect_npc_run_away ) && mem_combat.repositioning &&
               mem_combat.panic == 0 && hp_percentage() > 50 && !imminent_contact() ) {
        // End a discretionary displacement once it is safe to return.
        // Leave genuine flight and imminent contact with the survival motor.
        const auto post = *get_guard_post();
        const auto near_post = [&]( const weak_ptr_fast<Creature> &weak ) {
            const auto body = weak.lock();
            return body && rl_dist( post, body->pos_abs() ) <= 2;
        };
        if( pos_abs() == post || std::any_of( ai_cache.hostile_guys.begin(),
                                             ai_cache.hostile_guys.end(), near_post ) ) {
            action = npc_pause;
        } else {
            ai_cache.guard_pos = post;
            action = npc_return_to_guard_pos;
        }
    } else if( withdraw_together() ) {
        return;
    } else if( ( ( target == &player_character && attitude == NPCATT_FLEE_TEMP ) ||
                 has_effect( effect_npc_run_away ) ) &&
               ( !fight_withdrawal_order || ( target != nullptr && ai_cache.danger > 0 ) ||
                 ( hp_percentage() > 30 && target != nullptr &&
                   rl_dist( pos_bub(), target->pos_bub() ) <= 1 &&
                   !has_flag( json_flag_CANNOT_ATTACK ) ) ) ) {
        if( tactical_step( true ) ) {
            return;
        }
        // A voluntary withdrawal need not put two escorts in the
        // same fight. Let the engaged partner cover this step unless
        // the leader also has to break free.
        const bool relieved = target && mem_combat.repositioning && mem_combat.panic == 0 &&
                              rules.engagement == combat_engagement::FREE_FIRE &&
                              !rules.has_flag( ally_rule::forbid_engage ) &&
                              !has_flag( json_flag_CANNOT_MOVE ) && !has_flag( json_flag_GRAB ) &&
                              is_adjacent( &player_character, false ) &&
                              !player_character.has_flag( json_flag_GRAB ) &&
                              !player_character.is_adjacent( target, false ) &&
                              is_adjacent( target, true ) && following_close( *this ) &&
                              partner_in_contact( *this, player_character, ai_cache, target );
        if( !relieved && hp_percentage() > 30 && target &&
            ( rl_dist( pos_bub(), target->pos_bub() ) <= 1 || npc_tactics::can_screen( *this ) ) &&
            !has_flag( json_flag_CANNOT_ATTACK ) ) {
            action = method_of_attack();
            if( action == npc_undecided && !has_flag( json_flag_CANNOT_MOVE ) ) {
                action = method_of_fleeing();
            }
        } else if( !has_flag( json_flag_CANNOT_MOVE ) ) {
            action = method_of_fleeing();
        }
    } else if( has_effect( effect_asthma ) &&
               ( has_charges( itype_inhaler, 1 ) ||
                 has_charges( itype_oxygen_tank, 1 ) ||
                 has_charges( itype_smoxygen_tank, 1 ) ) ) {
        action = npc_heal;
    } else if( weapon && weapon->active && weapon->has_flag( flag_NPC_THROW_NOW ) &&
               !has_flag( json_flag_CANNOT_ATTACK ) && !weapon->has_flag( flag_NO_UNWIELD ) &&
               !craft_reservation::contains_reserved( *weapon ) && !is_hallucination() ) {
        // A live item already in hand is its own emergency, even without
        // a combat target. Do not let the ordinary equipment scan stow it.
        auto release = std::make_shared<npc_attack_throw>( *weapon, nullptr, speed_rating() );
        ai_cache.current_attack_evaluation = release->evaluate( *this, nullptr );
        ai_cache.attack_subject.reset();
        if( ai_cache.current_attack_evaluation.value() ) {
            ai_cache.current_attack = std::move( release );
            action = npc_do_attack;
        } else {
            ai_cache.current_attack.reset();
            action = npc_pause;
        }
    } else if( llm_intent::enabled() && attempt_llm_forced_attack() ) {
        trace_hostile_decision_for_harness( "llm_forced_attack", "direct_llm_attack" );
        return;
    } else if( target && !assessed && !llm_attack_override && !assault_site && !withdrawal_site &&
               !state.hold_position_active && yield_to_leader( *this, target ) ) {
        return;
    } else if( tactical_step( false ) ) {
        return;
    } else if( target != nullptr &&
               ( ai_cache.danger > 0 ||
                 ( assault_site != nullptr && sees( here, *target ) &&
                   attitude_to( *target ) == Creature::Attitude::HOSTILE ) ) &&
               !has_flag( json_flag_CANNOT_ATTACK ) ) {
        // Combat is dispatched before the ordinary behavior tree. Record
        // that choice here, so a completed or interrupted fight is reviewed
        // by the same native commitment rules as the next peaceful goal.
        if( !assault_site && !withdrawal_site && !has_active_operation_duty() ) {
            adopt_goal( "fight" );
        }
        action = method_of_attack();
        if( action == npc_undecided && target == &player_character && fight_receiver() ) {
            // Search service reads current_target(). An unusable response
            // must neither suspend that search nor invent a travel arrival.
            ai_cache.target.reset();
            action = search_action();
        } else if( action == npc_undecided && !assault_site && !withdrawal_site &&
                   npc_local_combat::eligible( *this, *target ) ) {
            action = npc_approach_enemy;
        }
    } else if( fight_withdrawal_order ) {
        // Immediate field/explosion/vehicle survival, actual combat and asthma
        // above retain native priority. An owned Fight escape then replaces
        // directionless flight and routine needs, without changing hostility.
        action = address_needs( NPC_DANGER_VERY_LOW + 1.0f );
        if( action == npc_undecided ) {
            action = has_flag( json_flag_CANNOT_MOVE ) ? npc_pause :
                     goto_to_this_pos ? npc_goto_to_this_pos : npc_goto_destination;
        }
    } else if( ( hostile_home_return || hostile_approach ) &&
               attitude != NPCATT_FLEE && attitude != NPCATT_FLEE_TEMP &&
               !has_effect( effect_npc_run_away ) && !has_effect( effect_npc_flee_player ) ) {
        // Fire, explosives, visible combat and flight above retain priority. Urgent
        // needs remain effective; routine pickup/sleep cannot consume the owned route.
        action = address_needs( NPC_DANGER_VERY_LOW + 1.0f );
        if( action == npc_undecided ) {
            action = has_flag( json_flag_CANNOT_MOVE ) ? npc_pause : npc_goto_destination;
        }
    } else if( assault_search ) {
        action = search_action();
    } else if( !target && unresolved && !assault_site && !withdrawal_site &&
               npc_local_combat::eligible( *this, *unresolved ) ) {
        action = address_needs( NPC_DANGER_VERY_LOW + 1.0f );
        if( action == npc_undecided ) {
            adopt_goal( "fight" );
            ai_cache.target = unresolved;
            action = method_of_attack();
            if( action == npc_undecided ) {
                action = npc_approach_enemy;
            }
        }
    } else if( !target && !unresolved && !assault_site && !withdrawal_site &&
               npc_local_combat::review_loss( *this ) ) {
        action = address_needs( NPC_DANGER_VERY_LOW + 1.0f );
        if( action == npc_undecided ) {
            action = npc_check_sighting;
        }
    } else if( faction_alarm_requires_response() ) {
        // A heard incident is finite information, not a target pointer. Survival
        // and visible combat above retain priority, including party separation.
        action = address_needs( NPC_DANGER_VERY_LOW + 1.0f );
        if( action == npc_undecided ) {
            if( homeward_departure && pos_abs() == *homeward_departure ) {
                action = npc_pause;
            } else if( prepare_scout_alarm_homeward_step( *this, homeward_departure ) ) {
                // Consume only a preflighted native home step. The alert remains
                // active; the next cache/action cycle reassesses combat and retreat.
                action = npc_goto_destination;
            } else {
                ai_cache.s_abs_pos = faction_alarm->incident;
                action = sees( here, here.get_bub( faction_alarm->incident ) ) ||
                         has_flag( json_flag_CANNOT_MOVE ) ? npc_pause : npc_investigate_sound;
                // A distant sighting can keep renewing the alarm even though
                // the actor has no target. Do not spend the whole raid pausing
                // on an already visible incident. Keep the alarm and reassess
                // after one native step. Actual attacks still own the response.
                if( action == npc_pause && !has_flag( json_flag_CANNOT_MOVE ) &&
                    target == nullptr && ai_cache.danger <= 0 &&
                    faction_alarm->received_attack == false && !duty_incapacitated() &&
                    attitude != NPCATT_FLEE && attitude != NPCATT_FLEE_TEMP &&
                    !has_effect( effect_npc_run_away ) && !has_effect( effect_npc_flee_player ) &&
                    has_hostile_travel_order( *this, hostile_travel_leg::raid_rally ) ) {
                    action = npc_goto_destination;
                }
            }
        }
    } else if( !ai_cache.sound_alerts.empty() && !is_walking_with() &&
               !has_flag( json_flag_CANNOT_MOVE ) ) {
        tripoint_abs_ms cur_s_abs_pos = ai_cache.s_abs_pos;
        if( !ai_cache.guard_pos ) {
            ai_cache.guard_pos = pos_abs();
        }
        if( ai_cache.sound_alerts.size() > 1 ) {
            std::sort( ai_cache.sound_alerts.begin(), ai_cache.sound_alerts.end(),
                       compare_sound_alert );
            if( ai_cache.sound_alerts.size() > 10 ) {
                ai_cache.sound_alerts.resize( 10 );
            }
        }
        if( has_trait( trait_IGNORE_SOUND ) ) { // Do not investigate sounds - clear
            // sound alerts as below
            ai_cache.sound_alerts.clear();
            action = npc_return_to_guard_pos;
        } else {
            action = npc_investigate_sound;
        }
        if( action == npc_investigate_sound &&
            ai_cache.sound_alerts.front().abs_pos != cur_s_abs_pos ) {
            ai_cache.stuck = 0;
            ai_cache.s_abs_pos = ai_cache.sound_alerts.front().abs_pos;
        } else if( action == npc_investigate_sound && ai_cache.stuck > 10 ) {
            ai_cache.stuck = 0;
            if( ai_cache.sound_alerts.size() == 1 ) {
                ai_cache.sound_alerts.clear();
                action = npc_return_to_guard_pos;
            } else {
                ai_cache.s_abs_pos = ai_cache.sound_alerts.at( 1 ).abs_pos;
            }
        }
        if( action == npc_investigate_sound ) {
            add_msg_debug( debugmode::DF_NPC,
                           "NPC %s: investigating sound at x(%d) y(%d)", get_name(),
                           ai_cache.s_abs_pos.x(), ai_cache.s_abs_pos.y() );
        }
    } else {
        // No present danger
        cleanup_on_no_danger();

        const bool scheduled_off_shift = scheduled_npc_is_off_shift( *this );
        const vehicle *moving_leader_vehicle = is_walking_with() ? player_moving_vehicle_for_follow() :
                                               nullptr;
        const optional_vpart_position my_vehicle = moving_leader_vehicle && in_vehicle ?
                here.veh_at( pos_bub() ) : optional_vpart_position( std::nullopt );
        // A moving vehicle prevents following and boarding. Its passengers
        // and the waiting follower still have ordinary needs and obligations.
        const bool wait_for_parking = moving_leader_vehicle &&
                                      ( !my_vehicle || &my_vehicle->vehicle() != moving_leader_vehicle );
        {
            const npc_attitude saved_att = attitude;
            const npc_mission saved_mis = mission;
            behavior::character_oracle_t oracle( this );
            behavior::tree decision_tree;
            decision_tree.add( &behavior_node_t_npc_decision.obj() );
            auto [new_goal, new_score] = decision_tree.tick_full( &oracle );
            if( goal_is_idle( new_goal ) && !sleep_on_hold() && !has_flag( json_flag_CANNOT_SLEEP ) &&
                ( ( sleep_stalled() && get_sleepiness() >= sleepiness_levels::TIRED ) ||
                  sleep_session.wants_resume( get_sleepiness() ) ) &&
                best_need_view( need_goal_id::go_to_sleep ).may_consider() ) {
                // a sleep that stepped aside for work, or was woken early, comes back when
                // nothing else is on offer
                new_goal = "go_to_sleep";
                new_score = oracle.sleepiness_urgency( "" );
            }

            // Goal commitment: prevent flip-flopping between goals.
            const std::string committed = ai_cache.intention.goal;
            if( !committed.empty() ) {
                // Check if committed goal is completed.
                bool completed_goal = false;
                if( committed == "return_to_guard_pos" ) {
                    std::optional<tripoint_abs_ms> gp = get_effective_guard_pos();
                    completed_goal = gp && pos_abs() == *gp;
                } else if( committed == "hold_position" ) {
                    // Persists only while BT keeps returning hold_position.
                    // Off-shift (BT returns idle) or displaced (return_to_guard_pos):
                    // the commitment clears and the fresh goal takes over.
                    completed_goal = ( new_goal != "hold_position" );
                } else if( committed == "follow_player" ) {
                    const Character &pc = get_player_character();
                    completed_goal = ( rl_dist( pos_bub(), pc.pos_bub() ) <= follow_distance()
                                       && posz() == pc.posz() );
                    if( !completed_goal ) {
                        completed_goal = ( new_goal != "follow_player" );
                    }
                } else if( bt_goal_to_category( committed ) == decision_category::combat ) {
                    // only as long as behavior tree keeps choosing it
                    completed_goal = ( new_goal != committed );
                } else if( committed == "follow_embarked" ) {
                    completed_goal = ( new_goal != "follow_embarked" );
                } else if( committed == "goto_ordered_position" ) {
                    completed_goal = !goto_to_this_pos || pos_abs() == *goto_to_this_pos;
                    if( !completed_goal ) {
                        completed_goal = ( new_goal != "goto_ordered_position" );
                    }
                } else if( auto gid = goal_id_for( committed ); gid ) {
                    behavior::character_oracle_t oracle( this );
                    bool satisfied = false;
                    switch( *gid ) {
                        case need_goal_id::eat_food:
                        case need_goal_id::drink_water:
                            // meal ends when it's enough, not when the body has caught up
                            satisfied = !intake_useful( *gid );
                            break;
                        case need_goal_id::regulate_temperature:
                            satisfied = oracle.needs_temperature_regulation( "" ) != behavior::status_t::running;
                            break;
                        case need_goal_id::go_to_sleep:
                            // leaving for another goal goes through should_interrupt() below;
                            // woken half way to tired, it lies back down first
                            satisfied = has_effect( effect_sleep ) ||
                                        ( oracle.needs_sleep_badly( "" ) != behavior::status_t::running &&
                                          !sleep_session.wants_resume( get_sleepiness() ) );
                            break;
                    }
                    bool exec_impossible = plan_for( *gid ).last_result == need_result::impossible;
                    completed_goal = satisfied || exec_impossible;
                    if( completed_goal ) {
                        end_need_pursuit( *gid );
                    }
                } else if( committed == "start_fire" ) {
                    // Legacy warmth fallback: no executor, completes via
                    // BT-fallthrough (fire lit and warmth resolves, or
                    // predicate fails and BT picks something else).
                    behavior::character_oracle_t oracle( this );
                    bool satisfied = oracle.needs_temperature_regulation( "" ) != behavior::status_t::running;
                    completed_goal = satisfied || ( new_goal != committed );
                } else if( committed == "camp_work" ) {
                    completed_goal = ( new_goal != "camp_work" );
                } else if( committed == "return_to_camp" ) {
                    completed_goal = ( new_goal != "return_to_camp" );
                } else if( committed == "free_time" ) {
                    completed_goal = ( new_goal != "free_time" );
                }
                if( completed_goal ) {
                    ai_cache.intention = {};
                } else {
                    const npc_pursuit current = committed_pursuit();
                    // start_fire has no executor and never displaces a goal that has one
                    const bool lacks_executor = goal_id_for( committed ) && !goal_id_for( new_goal ) &&
                                                bt_goal_to_category( new_goal ) == decision_category::needs;
                    if( !lacks_executor && should_interrupt( current, { new_goal, new_score, goal_is_idle( new_goal ) } ) ) {
                        if( const std::optional<need_goal_id> old_gid = goal_id_for( committed ) ) {
                            end_need_pursuit( *old_gid );
                        }
                        ai_cache.intention = {};
                    } else {
                        new_goal = committed;
                    }
                }
            }
            if( new_goal == "go_to_sleep" && has_active_operation_duty() ) {
                new_goal = "idle";
            }
            // adopted on every path, including a completion or interrupt this turn
            adopt_goal( new_goal );

            // Dispatch based on the (possibly committed) goal.
            if( wait_for_parking && !is_executor_goal( new_goal ) ) {
                complain();
                action = npc_pause;
            } else if( new_goal == "return_to_guard_pos" ) {
                if( !ai_cache.guard_pos && !scheduled_off_shift ) {
                    ai_cache.guard_pos = get_effective_guard_pos();
                }
                if( !scheduled_off_shift ) {
                    action = npc_return_to_guard_pos;
                }
            } else if( new_goal == "follow_player" ) {
                action = npc_follow_player;
            } else if( new_goal == "follow_embarked" ) {
                action = npc_follow_embarked;
                path.clear();
            } else if( new_goal == "goto_ordered_position" ) {
                action = npc_goto_to_this_pos;
            } else if( new_goal == "hold_position" ) {
                action = address_needs( NPC_DANGER_VERY_LOW + 1 );
                if( action == npc_undecided ) {
                    // Otherwise legacy cascade overrides BT's duty decision.
                    action = npc_pause;
                }
            } else if( new_goal == "camp_work" ) {
                last_job_scan = calendar::turn;
                if( find_job_to_perform() ) {
                    action = npc_player_activity;
                } else {
                    action = npc_worker_downtime;
                }
            } else if( new_goal == "return_to_camp" ) {
                action = prepare_camp_return( *this ) ? npc_goto_destination : npc_pause;
            } else if( new_goal == "free_time" ) {
                action = address_needs();
                if( action == npc_undecided ) {
                    action = npc_worker_downtime;
                }
            } else if( new_goal == "idle" ) {
                if( guard_pos && is_guarding() && !has_player_activity() ) {
                    // Persistent duty post: stay put, tend minor needs.
                    // Only for NPCs actively on guard mission, not NPCs
                    // with stale guard_pos from a previous assignment.
                    action = address_needs( NPC_DANGER_VERY_LOW + 1 );
                    if( action == npc_undecided ) {
                        action = npc_pause;
                    }
                } else if( ai_cache.guard_pos && !guard_pos ) {
                    // Temp anchor (sound investigation): return to origin.
                    // Excluded when guard_pos is set -- that means
                    // ai_cache was filled from a stale persistent post.
                    action = npc_return_to_guard_pos;
                } else {
                    // no anchor: address_needs() covers what a failed BT predicate left as idle
                    action = address_needs();
                    if( is_walking_with() ) {
                        // voices needs even when it needn't move; complain() rate-limits
                        complain();
                    }
                }
            } else if( is_executor_goal( new_goal ) ) {
                if( new_goal == "go_to_sleep" ) {
                    suspend_task_for_rest();
                }
                const need_result result = execute_need_goal( new_goal );
                if( result == need_result::impossible && suspended_task ) {
                    // no rest after all, back to the task this turn
                    resume_suspended_task();
                }
                if( result == need_result::progressed && activity ) {
                    // Undo attitude/mission change from assign_activity.
                    attitude = saved_att;
                    mission = saved_mis;
                    action = npc_player_activity;
                } else if( result == need_result::progressed ||
                           result == need_result::satisfied ) {
                    action = npc_noop;
                } else if( result == need_result::impossible ) {
                    // Clear the plan but preserve failed-target history
                    // so the same bad target is not reacquired next tick.
                    // Failed targets clear naturally on satisfaction or
                    // when all candidates are exhausted.
                    if( auto gid = goal_id_for( new_goal ); gid ) {
                        plan_for( *gid ).clear();
                    }
                    ai_cache.intention = {};
                    action = npc_undecided;
                } else {
                    // blocked/deferred: pause this turn, don't yield to follow/goto
                    // which would pull the NPC away and cause oscillation
                    action = npc_pause;
                }
            } else {
                // Non-executor needs goal. Legacy address_needs fallback.
                action = address_needs();
            }

            // Debug: executor state for needs goals.
            if( auto dbg_gid = goal_id_for( new_goal ); dbg_gid ) {
                const need_plan &np = plan_for( *dbg_gid );
                static const std::array<const char *, 7> result_names = {{
                        "idle", "progressed", "satisfied", "holding",
                        "blocked", "deferred", "impossible"
                    }
                };
                add_msg_debug( debugmode::DF_NPC_NEEDS,
                               "NPC %s: %s target=%s result=%s no_progress=%d",
                               get_name(), new_goal,
                               np.active() ? np.target.to_string_writable().c_str() : "none",
                               result_names[static_cast<int>( np.last_result )],
                               np.no_progress_turns );
            }
        }

        if( wait_for_parking && action == npc_undecided ) {
            // A rejected need must not fall through to the legacy boarding motor.
            action = npc_pause;
        }
        print_action( "address_needs %s", action );
        if( action == npc_undecided ) {
            action = address_player();
            print_action( "address_player %s", action );
        }
        // A persistent post is also cached while the guard is carrying
        // out a player's job. Only resume that post after the job ends.
        if( action == npc_undecided && ai_cache.sound_alerts.empty() &&
            ai_cache.guard_pos && !has_flag( json_flag_CANNOT_MOVE ) &&
            !has_activity() && !scheduled_off_shift ) {
            tripoint_abs_ms return_guard_pos = *ai_cache.guard_pos;
            add_msg_debug( debugmode::DF_NPC,
                           "NPC %s: returning to guard spot at x(%d) y(%d)",
                           get_name(), return_guard_pos.x(), return_guard_pos.y() );
            action = npc_return_to_guard_pos;
        }
    }

    if( action == npc_undecided && goto_to_this_pos &&
        !has_flag( json_flag_CANNOT_MOVE ) ) {
        action = npc_goto_to_this_pos;
    }

    // check if in vehicle before doing any other follow activities
    if( action == npc_undecided && is_walking_with() &&
        player_character.in_vehicle && !in_vehicle ) {
        action = npc_follow_embarked;
        path.clear();
    }

    const bool llm_item_override = fetching_item ||
                                   !state.look_around_targets.empty() ||
                                   !state.look_around_active_target.name.empty();
    if( action == npc_undecided && !llm_attack_override && !llm_item_override &&
        is_walking_with() && rules.has_flag( ally_rule::follow_close ) &&
        rl_dist( pos_bub(), player_character.pos_bub() ) > follow_distance() &&
        !( player_character.in_vehicle && in_vehicle ) &&
        !has_flag( json_flag_CANNOT_MOVE ) ) {
        action = npc_follow_player;
    }

    if( action == npc_undecided && attitude == NPCATT_ACTIVITY &&
        !has_flag( json_flag_CANNOT_MOVE ) ) {
        if( suspended_task && !in_sleep_state() && get_committed_goal() != "go_to_sleep" ) {
            resume_suspended_task();
        }
        if( has_stashed_activity() ) {
            if( !check_outbounds_activity( get_stashed_activity(), true ) ) {
                assign_stashed_activity();
            } else {
                // wait a turn, because next turn, the object of our activity
                // may have been loaded in.
                set_moves( 0 );
            }
            trace_hostile_decision_for_harness( "activity", "stashed_activity" );
            return;
        }
        std::vector<tripoint_bub_ms> activity_route = get_auto_move_route();
        if( !activity_route.empty() && !has_destination_activity() ) {
            tripoint_bub_ms final_destination;
            if( destination_point ) {
                final_destination = here.get_bub( *destination_point );
            } else {
                final_destination = activity_route.back();
            }
            update_path( final_destination );
            if( !path.empty() ) {
                trace_hostile_decision_for_harness( "move_to_next", "activity_route" );
                move_to_next();
                return;
            }
        }
        if( has_destination_activity() ) {
            start_destination_activity();
            action = npc_player_activity;
        } else if( has_player_activity() ) {
            action = npc_player_activity;
        }
    }
    if( action == npc_undecided ) {
        // an interrupted activity can cause this situation. stops allied NPCs
        // zooming off like random NPCs
        if( attitude == NPCATT_ACTIVITY && !activity && !suspended_task ) {
            revert_ended_task();
        }
        if( assigned_camp && !is_walking_with() ) {
            const bool locker_probe_active =
                get_value( "camp_locker_wake_dirty" ).str() == "true";
            auto log_locker_probe_action = [&]( const std::string & reason ) {
                if( !locker_probe_active ||
                    get_value( "camp_locker_probe_action_reason" ).str() == reason ) {
                    return;
                }
                DebugLog( D_INFO, DC_ALL )
                        << string_format(
                            "camp locker: action %s reason=%s attitude=%d has_job=%s in_sleep=%s mounted=%s pos=%s",
                            get_name(), reason, attitude, has_job() ? "true" : "false",
                            in_sleep_state() ? "true" : "false",
                            is_mounted() ? "true" : "false",
                            pos_abs().to_string_writable() );
                set_value( "camp_locker_probe_action_reason", reason );
            };
            if( attitude != NPCATT_ACTIVITY ) {
                if( has_job() && calendar::once_every( 10_minutes ) &&
                    find_job_to_perform() ) {
                    action = npc_player_activity;
                    log_locker_probe_action( "player-activity" );
                } else {
                    action = npc_worker_downtime;
                    goal = pos_abs_omt();
                    log_locker_probe_action( "worker-downtime" );
                }
            } else {
                log_locker_probe_action( "attitude-activity" );
            }
        }
        if( is_stationary( true ) && !assigned_camp &&
            !has_flag( json_flag_CANNOT_MOVE ) ) {
            // if we're in a vehicle, stay in the vehicle
            if( in_vehicle ) {
                action = npc_pause;
                goal = pos_abs_omt();
            } else {
                action = goal == pos_abs_omt() ?  npc_pause : npc_goto_destination;
            }
        } else if( has_new_items && scan_new_items() ) {
            trace_hostile_decision_for_harness( "scan_new_items", "item_scan" );
            return;
        } else if( !fetching_item ) {
            if( !apply_llm_intent_item_targets() ) {
                find_item();
                print_action( "find_item %s", action );
            }
        } else if( assigned_camp ) {
            // this should be covered above, but justincase to stop them zooming away.
            action = npc_pause;
        }

        // check if in vehicle before rushing off to fetch things
        if( is_walking_with() && player_character.in_vehicle &&
            !has_flag( json_flag_CANNOT_MOVE ) ) {
            action = npc_follow_embarked;
            path.clear();
        } else if( fetching_item ) {
            // Set to true if find_item() found something
            action = npc_pickup;
        } else if( is_following() && !has_flag( json_flag_CANNOT_MOVE ) ) {
            // No items, so follow the player?
            action = npc_follow_player;
        }
        // Friendly NPCs who are followers/ doing tasks for the player should never
        // get here. This will revert them to a dynamic NPC state.
        if( action == npc_undecided ) {
            // Declining combat doesn't authorize a new routine trip. An
            // exhausted actor can still see the contact after its attack
            // score drops out of target selection. Never chase that contact.
            // Attitude to the avatar controls pursuit, not a local fight with a monster.
            const bool fighting = target && get_committed_goal() == "fight" &&
                                  attitude_to( *target ) == Attitude::HOSTILE;
            const bool exhausted = unresolved && get_attitude() == NPCATT_KILL &&
                                   get_sleepiness() >= sleepiness_levels::MASSIVE_SLEEPINESS;
            const bool pursued = !target && unresolved && unresolved->as_monster();
            if( ( fighting || exhausted || pursued ) &&
                npc_local_combat::unassigned_combatant( *this ) &&
                !rules.has_flag( ally_rule::hold_the_line ) && !has_active_llm_action_status() ) {
                action = npc_disengage;
                print_action( "local response %s", action );
            } else {
                action = long_term_goal_action();
                print_action( "long_term_goal_action %s", action );
            }
        }
    }

    const int desired_follow_distance =
        rules.has_flag( ally_rule::follow_close ) ? follow_distance() : 6;

    /* Sometimes we'll be following the player at this point, but close enough
     * that "following" means standing still.  If that's the case, if there are
     * any monsters around, we should attack them after all!
     *
     * If we are following a embarked player and we are in a vehicle then shoot
     * anyway as we are most likely riding shotgun
     */
    if( ai_cache.danger > 0 && target != nullptr &&
        ( ( action == npc_follow_embarked && in_vehicle ) ||
          ( action == npc_follow_player &&
            ( rl_dist( pos_bub(), player_character.pos_bub() ) <=
              desired_follow_distance ||
              posz() != player_character.posz() ) ) ) &&
        !has_flag( json_flag_CANNOT_ATTACK ) ) {
        action = method_of_attack();
    }

    if( action == npc_noop && get_moves() != moves_at_decision ) {
        // decision paid its cost: pause tends the body but keeps the surplus or debt
        if( !pause_upkeep() ) {
            const int carried = get_moves();
            pause();
            set_moves( carried );
        }
        return;
    }
    add_msg_debug( debugmode::DF_NPC, "%s chose action %s.", get_name(),
                   npc_action_name( action ) );
    execute_action( action );
}

void npc::trace_hostile_decision_for_harness( const std::string &action,
        const std::string &reason )
{
    raid_decision_trace::recorder &trace = raid_decision_trace::native_recorder();
    if( !trace.enabled() || is_dead() ) {
        return;
    }
    raid_perf_scope diagnostic_scope( raid_perf_stage::npc_decision_trace );
    const int numeric_id = getID().get_value();
    const raid_decision_trace::selected_npc_scope selected =
        raid_decision_trace::environment_selected_npcs();
    const bool scenario_selected = selected.includes( numeric_id ) &&
                                   selected.includes_turn(
                                       to_turns<int>( calendar::turn - calendar::turn_zero ) );
    if( selected.valid() && !scenario_selected ) {
        return;
    }
    const bandit_live_world::site_record *hostile_site = nullptr;
    const bandit_live_world::site_record *member_site = nullptr;
    for( const bandit_live_world::site_record &candidate :
         overmap_buffer.global_state.bandit_live_world.sites ) {
        if( raid_decision_trace::reserved_local_actor( candidate, numeric_id ) ) {
            hostile_site = &candidate;
            break;
        }
        if( scenario_selected && member_site == nullptr &&
            candidate.find_member( getID() ) != nullptr ) {
            member_site = &candidate;
        }
    }
    if( hostile_site == nullptr && !scenario_selected ) {
        return;
    }
    const bandit_live_world::site_record *site = hostile_site != nullptr ? hostile_site : member_site;
    const bandit_live_world::hostile_operation_state *operation_for_actor = nullptr;
    if( site != nullptr && site->active_hostile_operation.is_active() ) {
        const auto &members = site->active_hostile_operation.reservation.member_ids;
        if( std::find( members.begin(), members.end(), getID() ) != members.end() ) {
            operation_for_actor = &site->active_hostile_operation;
        }
    }
    const bandit_live_world::active_outing_state *outing = nullptr;
    bool outing_member = false;
    if( site != nullptr && site->active_outing.is_active() ) {
        const auto &members = site->active_outing.member_ids;
        outing_member = std::find( members.begin(), members.end(), getID() ) != members.end() &&
                        !site->active_outing.member_is_resolved( getID() );
        if( outing_member ) {
            outing = &site->active_outing;
        }
    }
    const char *role = assigned_camp ? "camp_resident" : "selected_npc";
    if( site != nullptr ) {
        if( site->site_kind == bandit_live_world::owned_site_kind::cannibal_camp ) {
            role = outing_member ? "cannibal_scout" : "cannibal_member";
        } else if( site->site_kind == bandit_live_world::owned_site_kind::bandit_camp ||
                   site->site_kind == bandit_live_world::owned_site_kind::bandit_work_camp ||
                   site->site_kind == bandit_live_world::owned_site_kind::bandit_cabin ||
                   site->site_kind == bandit_live_world::owned_site_kind::bandits_block ) {
            role = "bandit_member";
        }
    }
    if( hostile_site != nullptr ) {
        role = "hostile_operation_member";
    }
    const auto q = raid_decision_trace::quote;
    const map &here = get_map();
    const tripoint_abs_ms position = pos_abs();
    const Creature *target = current_target();
    std::ostringstream payload;
    if( hostile_site != nullptr ) {
        const bandit_live_world::hostile_operation_state &operation =
            hostile_site->active_hostile_operation;
        payload << "\"operation_id\":" << q( operation.reservation.activity_id )
                << ",\"generation\":" << operation.reservation.generation
                << ",\"operation_kind\":" << q( bandit_live_world::to_string( operation.operation_kind ) )
                << ',';
    }
    if( scenario_selected ) {
        payload << "\"trace_group_id\":" << q( selected.group_id ) << ',';
    }
    if( const auto task = npc_tactics::current_assignment( *this ) ) {
        payload << "\"squad_leader\":" << task->leader.get_value()
                << ",\"squad_generation\":" << task->generation
                << ",\"squad_role\":" << q( task->role ) << ',';
        const auto square = [&]( const char *key, const tripoint_abs_ms &p ) {
            if( p != tripoint_abs_ms::invalid ) {
                payload << q( key ) << ':' << q( p.to_string() ) << ',';
            }
        };
        square( "squad_rally", task->rally );
        square( "squad_slot", task->destination );
        square( "squad_next", task->reservation );
    }
    payload << "\"capture_scope\":" << q( hostile_site != nullptr ?
                                          "hostile_reservation" : "scenario_selected" )
            << ",\"actor_type\":\"npc\",\"actor_role\":" << q( role )
            << ",\"site_id\":" << ( site != nullptr ? q( site->site_id ) : "null" )
            << ",\"site_kind\":" << ( site != nullptr ?
                                      q( bandit_live_world::to_string( site->site_kind ) ) : "null" )
            << ",\"npc_id\":" << numeric_id
            << ",\"npc_name\":" << q( disp_name() )
            << ",\"position_abs\":[" << position.x() << ',' << position.y() << ',' << position.z()
            << "],\"attitude\":" << static_cast<int>( get_attitude() )
            << ",\"mission\":" << static_cast<int>( mission )
            << ",\"action\":" << q( action ) << ",\"reason\":" << q( reason )
            << ",\"target\":";
    if( target == nullptr ) {
        payload << "null,\"target_visible\":null";
    } else {
        payload << "{\"type\":" << q( target->is_avatar() ? "avatar" :
                                      dynamic_cast<const npc *>( target ) != nullptr ? "npc" : "monster" )
                << ",\"position_abs\":[" << target->pos_abs().x() << ',' << target->pos_abs().y()
                << ',' << target->pos_abs().z() << "],\"id\":";
        if( const Character *person = dynamic_cast<const Character *>( target ) ) {
            payload << person->getID().get_value();
        } else {
            payload << "null";
        }
        payload << ",\"monster_type\":";
        if( const monster *mon = target->as_monster() ) {
            payload << q( mon->type->id.str() );
        } else {
            payload << "null";
        }
        payload << "},\"target_visible\":" << ( sees( here, *target ) ? "true" : "false" );
    }
    payload << ",\"avatar_visible\":" << ( sees( here, get_avatar() ) ? "true" : "false" )
            << ",\"goto_abs\":";
    if( goto_to_this_pos ) {
        payload << '[' << goto_to_this_pos->x() << ',' << goto_to_this_pos->y() << ','
                << goto_to_this_pos->z() << ']';
    } else {
        payload << "null";
    }
    payload << ",\"path_length\":" << path.size() << ",\"path_next_local\":";
    if( path.empty() ) {
        payload << "null,\"path_next_passable\":null";
    } else {
        const tripoint_bub_ms next = path.front();
        payload << '[' << next.x() << ',' << next.y() << ',' << next.z() << ']'
                << ",\"path_next_passable\":" << ( here.passable( next ) ? "true" : "false" );
    }
    payload << ",\"bravery\":" << static_cast<int>( personality.bravery )
            << ",\"panic\":" << mem_combat.panic
            << ",\"assess_ally\":";
    if( std::isfinite( mem_combat.assess_ally ) ) {
        payload << mem_combat.assess_ally;
    } else {
        payload << "null";
    }
    payload << ",\"assess_enemy\":";
    if( std::isfinite( mem_combat.assess_enemy ) ) {
        payload << mem_combat.assess_enemy;
    } else {
        payload << "null";
    }
    payload << ",\"flee\":" << ( has_effect( effect_npc_run_away ) ? "true" : "false" )
            << ",\"fire_danger\":" << ( has_effect( effect_npc_fire_bad ) ||
                                        sees_dangerous_field( pos_bub() ) ? "true" : "false" );
    payload << ",\"danger\":";
    if( std::isfinite( ai_cache.danger ) ) {
        payload << ai_cache.danger;
    } else {
        payload << "null";
    }
    payload << ",\"sound_alerts\":" << ai_cache.sound_alerts.size()
            << ",\"assigned_camp\":" << ( assigned_camp ? "true" : "false" )
            << ",\"has_job\":" << ( has_job() ? "true" : "false" )
            << ",\"patrol_priority\":" << job.get_priority_of_job( ACT_CAMP_PATROL )
            << ",\"patrol_order\":" << ( has_camp_patrol_order() ? "true" : "false" )
            << ",\"guard_pos_abs\":";
    if( const std::optional<tripoint_abs_ms> guard = get_effective_guard_pos() ) {
        payload << '[' << guard->x() << ',' << guard->y() << ',' << guard->z() << ']';
    } else {
        payload << "null";
    }
    payload << ",\"operation_phase\":" << ( operation_for_actor != nullptr ?
                                            q( bandit_live_world::to_string( operation_for_actor->phase ) ) : "null" )
            << ",\"operation_owner\":" << ( operation_for_actor != nullptr ?
                                            q( bandit_live_world::to_string( operation_for_actor->reservation.owner ) ) : "null" )
            << ",\"route_waypoint_index\":" << ( operation_for_actor != nullptr ?
                    operation_for_actor->reservation.waypoint_index : -1 )
            << ",\"actor_route_waypoint\":" << ( operation_for_actor != nullptr ?
                    operation_for_actor->reservation.actor_route_waypoint : -1 )
            << ",\"site_search_waypoint\":" << ( operation_for_actor != nullptr ?
                    operation_for_actor->site_search_waypoint : -1 )
            << ",\"outing_member\":" << ( outing_member ? "true" : "false" )
            << ",\"outing_id\":" << ( outing != nullptr ? q( outing->activity_id ) : "null" )
            << ",\"outing_kind\":" << ( outing != nullptr ?
                                        q( bandit_live_world::to_string( outing->kind ) ) : "null" )
            << ",\"outing_phase\":" << ( outing != nullptr ?
                                         q( bandit_live_world::to_string( outing->phase ) ) : "null" )
            << ",\"outing_owner\":" << ( outing != nullptr ?
                                         q( bandit_live_world::to_string( outing->owner ) ) : "null" )
            << ",\"outing_waypoint_index\":" << ( outing != nullptr ?
                    outing->waypoint_index : -1 );
    // Reuse only operands produced by this actor's current-turn assessment.
    // A null field means that the native decision did not reach that gate.
    std::ostringstream assessment;
    assessment << std::setprecision( std::numeric_limits<float>::max_digits10 );
    const auto &read = avatar_assessment_trace;
    const bool assessment_valid = read.valid && read.npc_id == numeric_id &&
                                  read.turn == to_turns<int>( calendar::turn - calendar::turn_zero ) &&
                                  read.actor_position && *read.actor_position == position &&
                                  read.avatar_position && *read.avatar_position == get_avatar().pos_abs();
    if( assessment_valid ) {
        const auto position_json = [&assessment]( const std::optional<tripoint_abs_ms> &p ) {
            if( p ) {
                assessment << '[' << p->x() << ',' << p->y() << ',' << p->z() << ']';
            } else {
                assessment << "null";
            }
        };
        const auto boolean_json = [&assessment]( const std::optional<bool> &v ) {
            assessment << ( v ? ( *v ? "true" : "false" ) : "null" );
        };
        const auto number_json = [&assessment]( const auto & v ) {
            if( v && std::isfinite( static_cast<double>( *v ) ) ) {
                assessment << *v;
            } else {
                assessment << "null";
            }
        };
        assessment << "{\"actor_position_abs\":";
        position_json( read.actor_position );
        assessment << ",\"avatar_position_abs\":";
        position_json( read.avatar_position );
        assessment << ",\"tile_sight\":";
        boolean_json( read.tile_sight );
        assessment << ",\"creature_sight\":";
        boolean_json( read.creature_sight );
        assessment << ",\"defensive\":";
        boolean_json( read.defensive );
        assessment << ",\"won_comparison\":";
        boolean_json( read.won_comparison );
        assessment << ",\"evaluated\":" << ( read.evaluated ? "true" : "false" );
        assessment << ",\"attack_value\":";
        number_json( read.attack_value );
        assessment << ",\"hostile\":";
        boolean_json( read.hostile );
        assessment << ",\"clear_attack_line\":";
        boolean_json( read.clear_attack_line );
        assessment << ",\"threat\":";
        number_json( read.threat );
        assessment << ",\"distance\":";
        number_json( read.distance );
        assessment << ",\"scaled_distance\":";
        number_json( read.scaled_distance );
        assessment << ",\"priority\":";
        number_json( read.priority );
        assessment << ",\"incumbent_priority\":";
        number_json( read.incumbent_priority );
        assessment << '}';
    } else {
        assessment << "null";
    }
    payload << ",\"avatar_target_assessment\":" << assessment.str();
    const std::string key = hostile_site != nullptr ?
                            hostile_site->active_hostile_operation.reservation.activity_id + '#' +
                            std::to_string( hostile_site->active_hostile_operation.reservation.generation ) +
                            ':' + std::to_string( numeric_id ) :
                            "scenario@" + selected.group_id + ':' + std::to_string( numeric_id );
    std::ostringstream change;
    change << action << '|' << reason << '|' << position.z() << '|';
    if( target != nullptr ) {
        if( const Character *person = target->as_character() ) {
            change << "character:" << person->getID().get_value();
        } else if( const monster *mon = target->as_monster() ) {
            change << "monster:" << mon->type->id.str() << ':' << mon->pos_abs().to_string();
        }
    }
    change << '|';
    if( goto_to_this_pos ) {
        change << goto_to_this_pos->to_string();
    }
    if( operation_for_actor != nullptr ) {
        change << '|' << bandit_live_world::to_string( operation_for_actor->phase )
               << '|' << bandit_live_world::to_string( operation_for_actor->reservation.owner )
               << '|' << operation_for_actor->reservation.waypoint_index
               << '|' << operation_for_actor->reservation.actor_route_waypoint
               << '|' << operation_for_actor->site_search_waypoint;
    }
    change << '|' << assessment.str();
    trace.record( key, "raid_actor_action",
                  to_turns<int>( calendar::turn - calendar::turn_zero ), payload.str(), change.str() );
}

static bool npc_walkable_step( const map &here, const tripoint_bub_ms &p )
{
    return here.passable_through( p ) && !here.has_flag( ter_furn_flag::TFLAG_DOOR, p );
}

static bool npc_can_board( const optional_vpart_position &part )
{
    return part.part_with_feature( VPFLAG_BOARDABLE, true ).has_value();
}

static bool npc_vehicle_allows_step( const map &here, const tripoint_bub_ms &from,
                                     const tripoint_bub_ms &to )
{
    const optional_vpart_position origin = here.veh_at( from );
    if( !origin || !origin->vehicle().is_moving() ) {
        return true;
    }
    const optional_vpart_position destination = here.veh_at( to );
    return veh_pointer_or_null( destination ) == veh_pointer_or_null( origin ) &&
           npc_can_board( destination );
}

static bool separate_hostile_rally_guard_post( npc &who, const tripoint_bub_ms &post )
{
    // Let the ordinary return route bring a guard back from a different level
    // or from beyond the local search area.
    if( who.mission != NPC_MISSION_GUARD || who.get_ai_guard_pos() != who.get_guard_post() ||
        who.posz() != post.z() || square_dist( who.pos_bub(), post ) > SEEX ) {
        return false;
    }
    const npc *peer = get_creature_tracker().creature_at<npc>( post );
    if( !peer || peer == &who || peer->mission != NPC_MISSION_GUARD ||
        peer->get_guard_post() != who.get_guard_post() || peer->is_dead() ||
        who.attitude_to( *peer ) == Creature::Attitude::HOSTILE ) {
        return false;
    }
    const auto &world = overmap_buffer.global_state.bandit_live_world;
    const auto *site = bandit_live_world::active_operation_duty_site_for( world, who.getID() );
    if( !site ) {
        return false;
    }
    const auto &operation = site->active_hostile_operation;
    if( !operation.is_active() || peer->pos_abs_omt() != operation.rally_omt ||
        ( operation.phase != bandit_live_world::hostile_operation_phase::outbound &&
          operation.phase != bandit_live_world::hostile_operation_phase::rallying &&
          operation.phase != bandit_live_world::hostile_operation_phase::waiting_night ) ||
        bandit_live_world::active_operation_duty_site_for( world, peer->getID() ) != site ||
        !who.has_active_operation_duty() || !peer->has_active_operation_duty() ) {
        return false;
    }
    // Local admission shares the overmap body. A second object with the same
    // ID cannot own a new persistent post.
    if( g->find_npc( who.getID() ) != &who || g->find_npc( peer->getID() ) != peer ) {
        return false;
    }

    // Arrival can give two members the same post after an ordinary pass.
    // Keep the incumbent and find the returning guard a safe post at the rally.
    if( who.is_involuntarily_asleep() || who.has_flag( json_flag_CANNOT_MOVE ) ||
        who.has_effect( effect_stunned ) || who.has_effect( effect_psi_stunned ) ) {
        who.move_pause();
        return true;
    }
    map &here = get_map();
    std::set<tripoint_abs_ms> reserved_posts;
    auto loaded_npcs = g->all_npcs();
    const auto current_body = [&]( const character_id id ) -> const npc * {
        for( const npc &actor : loaded_npcs ) {
            if( actor.getID() == id ) {
                return &actor;
            }
        }
        return g->find_npc( id );
    };
    for( const character_id id : operation.reservation.member_ids ) {
        const npc *member = current_body( id );
        if( member && member != &who && member->mission == NPC_MISSION_GUARD &&
            member->get_guard_post() && !operation.reservation.member_is_resolved( id ) &&
            member->has_active_operation_duty() ) {
            reserved_posts.insert( *member->get_guard_post() );
        }
    }
    const auto &settings = who.get_pathfinding_settings( true );
    const auto walkable = [&]( const tripoint_bub_ms &p ) {
        const bool exposed_trap = settings.avoid_traps && !here.tr_at( p ).is_benign() &&
                                  !npc_can_board( here.veh_at( p ) );
        const bool exposed_sharp = settings.avoid_sharp &&
                                   here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_SHARP, p ) &&
                                   !here.has_vehicle_floor( p );
        const bool too_large = settings.size > creature_size::medium &&
                               here.has_flag( ter_furn_flag::TFLAG_SMALL_PASSAGE, p );
        return npc_walkable_step( here, p ) && !exposed_trap && !exposed_sharp && !too_large;
    };
    const auto unreserved_rally_square = [&]( const tripoint_bub_ms &p ) {
        const tripoint_abs_ms abs = here.get_abs( p );
        return project_to<coords::omt>( abs ) == operation.rally_omt &&
               reserved_posts.count( abs ) == 0;
    };
    const tripoint_bub_ms current = who.pos_bub();
    const auto claim_current_post = [&]() {
        const tripoint_bub_ms reached = who.pos_bub();
        static const flag_id grabbed( "GRAB" );
        if( !unreserved_rally_square( reached ) || !walkable( reached ) || who.has_flag( grabbed ) ||
            who.has_effect_with_flag( flag_EFFECT_IMPEDING ) ||
            who.sees_dangerous_field( reached ) ) {
            return false;
        }
        const auto effects = who.get_effects();
        if( std::any_of( effects.begin(), effects.end(), []( const effect & eff ) {
            return eff.impairs_movement();
        } ) ) {
            return false;
        }
        who.path.clear();
        who.set_guard_pos( who.pos_abs() );
        return true;
    };
    if( claim_current_post() ) {
        who.move_pause();
        return true;
    }

    const auto npc_avoid = who.get_path_avoid();
    const auto can_walk = [&]( const tripoint_bub_ms &from, const tripoint_bub_ms &to ) {
        return to.z() == post.z() && square_dist( to, post ) <= SEEX &&
               rl_dist( from, to ) == 1 && here.inbounds( to ) && !npc_avoid( to ) &&
               walkable( to ) && npc_vehicle_allows_step( here, from, to );
    };
    const auto follow_path = [&]() {
        // Movement effects belong to the attempted step.
        who.move_to_next();
        claim_current_post();
    };
    const auto reusable_path = [&]() {
        if( who.path.empty() || !unreserved_rally_square( who.path.back() ) ) {
            return false;
        }
        tripoint_bub_ms from = current;
        for( const tripoint_bub_ms &next : who.path ) {
            if( !can_walk( from, next ) ) {
                return false;
            }
            from = next;
        }
        return true;
    };
    if( reusable_path() ) {
        follow_path();
        return true;
    }
    who.path.clear();
    // Search open walking steps once, stopping at the first reachable post.
    // Ordinary travel still owns opening doors and traversing stairs.
    std::vector<tripoint_bub_ms> reachable{ current };
    std::map<tripoint_bub_ms, tripoint_bub_ms> parent{ { current, current } };
    for( size_t i = 0; i < reachable.size(); ++i ) {
        const tripoint_bub_ms from = reachable[i];
        for( const tripoint_bub_ms &next : here.points_in_radius( from, 1 ) ) {
            if( parent.count( next ) || !can_walk( from, next ) ) {
                continue;
            }
            parent.emplace( next, from );
            if( unreserved_rally_square( next ) ) {
                for( tripoint_bub_ms p = next; p != current; p = parent.at( p ) ) {
                    who.path.push_back( p );
                }
                std::reverse( who.path.begin(), who.path.end() );
                follow_path();
                return true;
            }
            reachable.push_back( next );
        }
    }
    who.move_pause();
    return true;
}


void npc::execute_action( npc_action action )
{
    trace_hostile_decision_for_harness( npc_action_name( action ), "execute_action" );
    int oldmoves = moves;
    tripoint_bub_ms tar = pos_bub();
    Creature *cur = current_target();
    if( action == npc_flee ) {
        tar = good_escape_direction( false );
    } else if( cur != nullptr ) {
        tar = cur->pos_bub();
    }
    /*
      debugmsg("%s ran execute_action() with target = %d! Action %s",
               name, target, npc_action_name(action));
    */

    Character &player_character = get_player_character();
    map &here = get_map();
    switch( action ) {
        case npc_check_sighting:
            npc_local_combat::investigate( *this );
            break;
        case npc_approach_enemy: {
            const Creature *foe = current_target();
            if( foe && foe->as_character() ) {
                npc_local_combat::approach( *this, *foe->as_character() );
            } else {
                move_pause();
            }
            break;
        }
        case npc_do_attack: {
            if( has_flag( json_flag_CANNOT_ATTACK ) ) {
                llm_intent_state &state = llm_intent_state_for( *this );
                if( state.target_attacks_remaining > 0 && !state.target_hint.empty() &&
                    state.active_status.kind == llm_action_kind::attack_target ) {
                    finish_llm_action( llm_action_phase::blocked, "attack.cannot_attack" );
                }
                move_pause();
                break;
            }
            const tripoint_bub_ms eval_target = ai_cache.current_attack_evaluation.target();
            const shared_ptr_fast<Creature> subject = ai_cache.attack_subject.lock();
            const shared_ptr_fast<Creature> ordered = ai_cache.ordered_subject.lock();
            const bool gun = get_wielded_item() && get_wielded_item()->is_gun();
            llm_intent_state &state = llm_intent_state_for( *this );
            const bool directed = state.target_attacks_remaining > 0 && !state.target_hint.empty() &&
                                  state.active_status.kind == llm_action_kind::attack_target;
            const int serial = state.active_status.serial;
            if( directed ) {
                update_llm_action_phase( llm_action_phase::executing, "",
                {string_format( "dist=%d", rl_dist( pos_bub(), eval_target ) )} );
            }
            const int before = get_moves();
            bool attempted = false;
            const bool identified = subject && !subject->is_dead_state() &&
                                    get_creature_tracker().creature_at( eval_target ) == subject.get() &&
                                    sees( here, *subject ) && attitude_to( *subject ) == Attitude::HOSTILE;
            if( ai_cache.current_attack && ( !ai_cache.current_attack->targets_creature() ||
                                             identified ) ) {
                attempted = ai_cache.current_attack->use( *this, eval_target );
            }
            ai_cache.current_attack.reset();
            ai_cache.current_attack_evaluation = npc_attack_rating{};
            ai_cache.attack_subject = shared_ptr_fast<Creature>();
            if( get_moves() == before && before > 0 && !is_dead() && is_active() ) {
                move_pause();
            }
            if( directed && state.active_status.serial == serial &&
                state.active_status.kind == llm_action_kind::attack_target ) {
                if( attempted && ordered && subject == ordered ) {
                    --state.target_attacks_remaining;
                    finish_llm_action( llm_action_phase::completed, "", {
                        string_format( "remaining_attacks=%d", state.target_attacks_remaining )
                    } );
                    if( state.target_attacks_remaining <= 0 ) {
                        state.target_hint.clear();
                        state.target_turns_remaining = 0;
                        state.target_loss_grace_turns_remaining = 0;
                    }
                } else {
                    update_llm_action_phase( llm_action_phase::waiting,
                                             !ordered ? "attack.reacquire_grace" :
                                             gun ? "attack.aiming" : "attack.advancing" );
                }
            }
            break;
        }
        case npc_pause:
            move_pause();
            break;
        case npc_worker_downtime:
            worker_downtime();
            break;
        case npc_reload: {
            if( !get_wielded_item() ) {
                debugmsg( "NPC tried to reload without weapon" );
            }
            do_reload( get_wielded_item() );
        }
        break;

        case npc_investigate_sound: {
            tripoint_bub_ms cur_pos = pos_bub();
            update_path( here.get_bub( tripoint_abs_ms( ai_cache.s_abs_pos ) ) );
            move_to_next();
            if( pos_bub() == cur_pos ) {
                ai_cache.stuck += 1;
            }
        }
        break;

        case npc_return_to_guard_pos: {
            const tripoint_bub_ms local_guard_pos = here.get_bub( *ai_cache.guard_pos );
            if( separate_hostile_rally_guard_post( *this, local_guard_pos ) ) {
                break;
            }
            if( !update_path( local_guard_pos ) || path.empty() ) {
                move_pause();
                ai_cache.guard_pos = std::nullopt;
                path.clear();
            } else {
                move_to_next();
            }
        }
        break;

        case npc_sleep: {
            if( has_active_operation_duty() ) {
                reconcile_active_operation_sleep();
                move_pause();
                break;
            }
            // same executor, search bounds and permission as the behavior tree's sleep goal
            const need_result result = execute_go_to_sleep();
            if( result != need_result::progressed && result != need_result::holding &&
                result != need_result::satisfied ) {
                move_pause();
            }
        }
        break;

        case npc_pickup:
            pick_up_item();
            break;

        case npc_heal:
            heal_self();
            break;

        case npc_use_painkiller:
            use_painkiller();
            break;

        case npc_drop_items:
            /* NPCs can't choose this action anymore, but at least it works */
            drop_invalid_inventory();
            /* drop_items is still broken
             * drop_items( weight_carried() - weight_capacity(),
             *             volume_carried() - volume_capacity() );
             */
            move_pause();
            break;

        case npc_disengage: {
            // Ordinary flight can bash or swing at a blocker. Here the attack
            // was declined. Only take an open step that increases separation.
            const auto contact = ai_cache.unresolved.lock();
            const Creature *foe = cur ? cur : contact.get();
            if( foe && !foe->is_dead_state() && sees( here, *foe ) &&
                attitude_to( *foe ) == Attitude::HOSTILE ) {
                const auto step = immediate_escape_step( *this, { sphere( foe->pos_bub().raw() ) } );
                if( step ) {
                    move_to( *step, true );
                    break;
                }
            }
            move_pause();
            break;
        }
        case npc_flee:
            if( path.empty() ) {
                move_to( tar );
            } else {
                move_to_next();
            }
            break;

        case npc_reach_attack:
            if( can_use_offensive_cbm() ) {
                activate_bionic_by_id( bio_hydraulics );
            }
            reach_attack( tar );
            break;
        case npc_melee:
            update_path( tar );
            if( path.size() > 1 ) {
                move_to_next();
            } else if( path.size() == 1 ) {
                if( cur != nullptr ) {
                    if( can_use_offensive_cbm() ) {
                        activate_bionic_by_id( bio_hydraulics );
                    }
                    melee_attack( *cur, true );
                }
            } else {
                move_pause();
            }
            break;

        case npc_aim: {
            const int before = get_moves();
            aim( Target_attributes( pos_bub(), tar ) );
            if( get_moves() == before && before > 0 ) {
                move_pause();
            }
            break;
        }

        case npc_shoot: {
            if( !get_wielded_item() ) {
                debugmsg( "NPC tried to shoot without weapon" );
            }
            gun_mode mode = get_wielded_item()->gun_current_mode();
            if( !mode ) {
                debugmsg( "NPC tried to shoot without valid mode" );
                break;
            }
            aim( Target_attributes( pos_bub(), tar ) );
            if( is_hallucination() ) {
                pretend_fire( this, mode.qty, *mode );
            } else {
                fire_gun( here, tar, mode.qty, *mode );
                // "discard" the fake bio weapon after shooting it
                if( is_using_bionic_weapon() ) {
                    discharge_cbm_weapon();
                }
            }
            break;
        }

        case npc_look_for_player:
            if( saw_player_recently() && last_player_seen_pos &&
                sees( here, here.get_bub( *last_player_seen_pos ) ) ) {
                update_path( here.get_bub( *last_player_seen_pos ) );
                move_to_next();
            } else {
                look_for_player( player_character );
            }
            break;

        case npc_heal_player: {
            Character *patient = dynamic_cast<Character *>( current_ally() );
            if( patient ) {
                update_path( patient->pos_bub() );
                if( path.size() == 1 ) { // We're adjacent to u, and thus can heal u
                    heal_player( *patient );
                } else if( !path.empty() ) {
                    std::string talktag = chat_snippets().snip_heal_player.translated();
                    parse_tags( talktag, get_player_character(), *this );
                    say( string_format( talktag, patient->disp_name() ) );
                    move_to_next();
                } else {
                    move_pause();
                }
            }
            break;
        }
        case npc_follow_player:
            if( !path.empty() && path.back() == player_character.pos_bub() &&
                rl_dist( pos_bub(), path.front() ) == 1 &&
                here.ter( path.front() ).obj().close && !here.veh_at( path.front() ) ) {
                // A former file member may have stopped or taken a post since
                // this path was made. Restore ordinary occupancy on replan.
                const npc *front = get_creature_tracker().creature_at<npc>( path.front() );
                if( front && front != this && front->is_player_ally() && sees( here, *front ) &&
                    ( !quiet_formation( *this, ai_cache ) ||
                      !npc_tactics::crossing_ahead( *this, path.front() ) ) ) {
                    path.clear();
                }
            }
            update_path( player_character.pos_bub() );
            if( path.empty() ||
                ( npc_tactics::crossing_ahead( *this, path.front() ) &&
                  quiet_formation( *this, ai_cache ) ) ||
                ( static_cast<int>( path.size() ) <=
                  ( rules.has_flag( ally_rule::follow_close ) ? follow_distance()
                    : 6 ) &&
                  player_character.posz() == posz() ) ) {
                if( !yield_to_leader( *this, cur ) ) {
                    move_pause();
                }
            } else {
                npc_tactics::following_route( *this );
                move_to_next();
            }
            // TODO: Make it only happen when it's safe
            complain();
            break;

        case npc_follow_embarked: {
            const optional_vpart_position vp = here.veh_at( player_character.pos_bub() );
            if( !vp ) {
                debugmsg(
                    "Following an embarked player with no vehicle at their location?" );
                // TODO: change to wait? - for now pause
                move_pause();
                break;
            }
            vehicle *const veh = &vp->vehicle();

            // Don't change spots if ours is nice
            int my_spot = -1;
            std::vector<std::pair<int, int> > seats;
            for( const vpart_reference &vp : veh->get_avail_parts( VPFLAG_BOARDABLE ) ) {
                const Character *passenger = veh->get_passenger( vp.part_index() );
                if( passenger != this && passenger != nullptr ) {
                    continue;
                }
                // A seat is available if we can move there and it's either unassigned or
                // assigned to us
                auto available_seat = [&]( const vehicle_part & pt ) {
                    tripoint_bub_ms target = veh->bub_part_pos( here, pt );
                    if( !pt.is_seat() ) {
                        return false;
                    }
                    if( !could_move_onto( target ) ) {
                        return false;
                    }
                    const npc *who = pt.crew();
                    return !who || who->getID() == getID();
                };

                const vehicle_part &pt = vp.part();

                int priority = 0;

                if( available_seat( pt ) ) {
                    // Assuming player "owns" a sensible vehicle seats should be in good spots to occupy
                    // Prefer our assigned seat if we have one, then one with a belt
                    const npc *who = pt.crew();
                    if( who && who->getID() == getID() ) {
                        priority = 4;
                    } else if( veh->part_with_feature( vp.mount_pos(), "SEATBELT", true ) >= 0 ) {
                        priority = 3;
                    } else {
                        priority = 2;
                    }

                } else if( vp.is_inside() ) {
                    priority = 1;
                }

                if( passenger == this ) {
                    my_spot = priority;
                }

                seats.emplace_back( priority, static_cast<int>( vp.part_index() ) );
            }

            if( my_spot >= 4 ) {
                // We won't get any better, so don't try
                move_pause();
                break;
            }

            std::sort( seats.begin(), seats.end(),
            []( const std::pair<int, int> &l, const std::pair<int, int> &r ) {
                return l.first > r.first;
            } );

            if( seats.empty() ) {
                // TODO: be angry at player, switch to wait or leave - for now pause
                move_pause();
                break;
            }

            // Only check few best seats - pathfinding can get expensive
            const size_t try_max = std::min<size_t>( 4, seats.size() );
            for( size_t i = 0; i < try_max; i++ ) {
                if( seats[i].first <= my_spot ) {
                    // We have a nicer spot than this
                    // Note: this will make NPCs steal player's seat...
                    break;
                }

                const int cur_part = seats[i].second;

                tripoint_bub_ms pp = veh->bub_part_pos( here, cur_part );
                update_path( pp, true );
                if( !path.empty() ) {
                    // All is fine
                    move_to_next();
                    break;
                }
            }

            // TODO: Check the rest
            move_pause();
        }

        break;
        case npc_talk_to_player:
            get_avatar().talk_to( get_talker_for( this ) );
            set_moves( 0 );
            break;

        case npc_mug_player:
            mug_player( player_character );
            break;

        case npc_goto_to_this_pos: {
            if( !update_path( here.get_bub( *goto_to_this_pos ), false, false ) ) {
                path.clear();
                set_llm_intent_move_target( std::nullopt, llm_intent_action::none );
                move_pause();
                break;
            }
            move_to_next();

            if( pos_abs() == *goto_to_this_pos ) {
                llm_intent_state &state = llm_intent_state_for( *this );
                const llm_intent_action arrival_state = state.move_arrival_state;
                goto_to_this_pos = std::nullopt;
                state.move_arrival_state = llm_intent_action::none;
                if( arrival_state == llm_intent_action::wait_here ||
                    arrival_state == llm_intent_action::hold_position ) {
                    execute_llm_intent_action( arrival_state );
                }
            }
            break;
        }

        case npc_goto_destination:
            if( !live_bandit_hostile_boundary_step( *this, get_map() ) &&
                !radio_meeting::step_out_of_bubble( *this, get_map() ) &&
                !follower_boundary_step( *this, get_map() ) ) {
                if( mission == NPC_MISSION_CAMP_RESIDENT && assigned_camp && goal == *assigned_camp ) {
                    go_to_omt_destination( [this]( const std::vector<tripoint_bub_ms> &steps ) {
                        return !steps.empty() && rl_dist( pos_bub(), steps.front() ) == 1 &&
                               !path_avoids( steps.front(), true );
                    } );
                } else {
                    go_to_omt_destination();
                }
            }
            break;

        case npc_avoid_friendly_fire:
            avoid_friendly_fire();
            break;

        case npc_escape_explosion:
            escape_explosion();
            break;

        case npc_player_activity:
            do_player_activity();
            break;

        case npc_undecided:
            complain();
            move_pause();
            break;

        case npc_noop:
            add_msg_debug( debugmode::DF_NPC, "%s skips turn (noop)", disp_name() );
            return;

        default:
            debugmsg( "Unknown NPC action (%d)", action );
    }

    if( oldmoves == moves ) {
        add_msg_debug( debugmode::DF_NPC,
                       "NPC didn't use its moves.  Action %s (%d).",
                       npc_action_name( action ), action );
    }
}

void npc::witness_thievery( item *it )
{
    known_stolen_item = it;
    // Shopkeep is behind glass
    if( myclass == NC_EVAC_SHOPKEEP ) {
        return;
    }
    set_attitude( NPCATT_RECOVER_GOODS );
}

npc_action npc::method_of_fleeing()
{
    if( in_vehicle ) {
        return npc_undecided;
    }
    return npc_flee;
}

npc_action npc::method_of_attack()
{
    Creature *critter = current_target();
    if( critter == nullptr ) {
        // This function shouldn't be called...
        debugmsg( "Ran npc::method_of_attack without a target!" );
        return npc_pause;
    }

    npc_local_combat::observe( *this, critter );

    // if there's enough of a threat to be here, power up the combat CBMs and any
    // combat items.
    prepare_for_combat();

    evaluate_best_attack( critter );

    std::optional<int> potential = ai_cache.current_attack_evaluation.value();
    if( avatar_assessment_trace.valid ) {
        avatar_assessment_trace.evaluated = true;
        avatar_assessment_trace.attack_value = potential;
    }
    if( potential && *potential > 0 ) {
        return npc_do_attack;
    } else {
        // With no immediate defense, hold the formation. A pinned
        // leader may still need the ordinary assistance fallback.
        if( rules.engagement == combat_engagement::FREE_FIRE &&
            !rules.has_flag( ally_rule::forbid_engage ) && local_combat &&
            local_combat->leader_seen == calendar::turn &&
            is_adjacent( &get_player_character(), false ) &&
            ( !get_player_character().has_flag( json_flag_GRAB ) || holding_fire_with_gun( *this ) ) &&
            following_close( *this ) ) {
            return npc_pause;
        }
        llm_intent_state &state = llm_intent_state_for( *this );
        if( state.target_attacks_remaining > 0 &&
            state.target_turns_remaining > 0 && !state.target_hint.empty() &&
            state.active_status.kind == llm_action_kind::attack_target ) {
            update_llm_action_phase( llm_action_phase::precheck,
                                     "attack.no_viable_attack" );
        }
        add_msg_debug( debugmode::debug_filter::DF_NPC,
                       "%s can't figure out what to do", disp_name() );
        return npc_undecided;
    }
}

void npc::evaluate_best_attack( const Creature *target )
{
    // Required because evaluation includes electricity via linked cables.
    const map &here = get_map();

    std::shared_ptr<npc_attack> best_attack;
    npc_attack_rating best_evaluated_attack;
    // item's name is only built when the debug message is logged
    const auto compare = [&best_attack, &best_evaluated_attack, this, &target]
    ( const std::shared_ptr<npc_attack> &potential_attack, const char *kind, const item * it ) {
        if( npc_combat_probe::active ) {
            ++npc_combat_probe::active->attacks;
        }
        const npc_attack_rating evaluated = potential_attack->evaluate( *this, target );
        if( evaluated.value() ) {
            add_msg_debug( debugmode::DF_NPC_ITEMAI, "%s: Item %s%s has effectiveness %d",
                           this->get_name(), kind, it ? it->display_name() : std::string(),
                           *evaluated.value() );
            if( evaluated > best_evaluated_attack ) {
                best_attack = potential_attack;
                best_evaluated_attack = evaluated;
            }
        }
    };

    // punching things is always available
    compare( std::make_shared<npc_attack_melee>( null_item_reference() ), "barehanded", nullptr );
    // evaluate_best_weapon walks the whole inventory, so per-candidate call would be quadratic
    const item *best_weapon = evaluate_best_weapon();
    const bool keep_in_hand = npc_attack_throw::would_drop_best_weapon( *this, best_weapon );
    const float own_speed_rating = speed_rating();
    // identical items rate the same, so only the first of each is scored
    std::unordered_map<itype_id, std::vector<item_location>> scored;
    visit_items( [&compare, this, &here, best_weapon, keep_in_hand, own_speed_rating,
              &scored]( item_location it ) {
        if( craft_reservation::contains_reserved( *it ) ) {
            return VisitResponse::SKIP;
        }
        // wielding changes the ratings, and best weapon mustn't be swapped for a copy
        if( it.get_item() != best_weapon && !is_wielding( *it ) ) {
            std::vector<item_location> &same_type = scored[it->typeId()];
            for( const item_location &other : same_type ) {
                if( it->stacks_with( *other ) ) {
                    return VisitResponse::NEXT;
                }
            }
            same_type.push_back( it );
        }
        if( can_wield( *it ).success() ) {
            // you can theoretically melee with anything.
            compare( std::make_shared<npc_attack_melee>( *it ), "(as MELEE) ", it.get_item() );
            if( is_wielding( *it ) ? !it->has_flag( flag_NO_UNWIELD ) :
                !keep_in_hand || it->has_flag( flag_NPC_THROW_NOW ) || !has_wield_conflicts( *it ) ) {
                compare( std::make_shared<npc_attack_throw>( *it, best_weapon, own_speed_rating ),
                         "(as THROWN) ", it.get_item() );
            }
            if( !it->type->use_methods.empty() ) {
                compare( std::make_shared<npc_attack_activate_item>( *it ), "(as ACTIVATED) ", it.get_item() );
            }
            if( rules.has_flag( ally_rule::use_guns ) ) {
                for( const std::pair<const gun_mode_id, gun_mode> &mode :
                     it->gun_all_modes() ) {
                    if( !( mode.second.melee() || mode.second.flags.count( "NPC_AVOID" ) ||
                           !can_use( *mode.second.target ) ||
                           ( rules.has_flag( ally_rule::use_silent ) && is_player_ally() &&
                             !mode.second->is_silent() ) ) ) {
                        if( it->shots_remaining( here, this ) > 0 || can_reload_current() ) {
                            compare( std::make_shared<npc_attack_gun>( *it, mode.second ), "(as FIRED) ", it.get_item() );
                        } else {
                            compare( std::make_shared<npc_attack_melee>( *it ), "(as MELEE) ", it.get_item() );
                        }
                    }
                }
            }
        }
        return VisitResponse::NEXT;
    } );
    if( magic->spells().empty() ) {
        magic->clear_opens_spellbook_data();
        get_event_bus().send<event_type::opens_spellbook>( getID() );
        magic->evaluate_opens_spellbook_data();
    }
    for( const spell_id &sp : magic->spells() ) {
        compare( std::make_shared<npc_attack_spell>( sp ), sp.c_str(), nullptr );
    }

    ai_cache.current_attack = best_attack;
    ai_cache.current_attack_evaluation = best_evaluated_attack;
    ai_cache.attack_subject = shared_ptr_fast<Creature>();
    if( best_attack && best_evaluated_attack.value() ) {
        if( Creature *picked = get_creature_tracker().creature_at( best_evaluated_attack.target() ) ) {
            ai_cache.attack_subject = g->shared_from( *picked );
        }
    }
}

npc_action npc::address_needs()
{
    return address_needs( ai_cache.danger );
}

int npc::evaluate_sleep_spot( tripoint_bub_ms p )
{
    return get_comfort_at( p ).comfort;
}

static bool wants_to_reload( const npc &guy, const item &candidate )
{
    if( !candidate.is_reloadable() ) {
        if( !candidate.is_magazine() || !candidate.is_gun() ) {
            add_msg_debug( debugmode::DF_NPC_ITEMAI,
                           "%s considered reloading %s, but decided it was silly.",
                           guy.name, candidate.tname() );
        } else {
            add_msg_debug(
                debugmode::DF_NPC_ITEMAI,
                "%s considered reloading %s, but feels it is inappropriate.",
                guy.name, candidate.tname() );
        }

        return false;
    }

    if( !guy.can_reload( candidate ) ) {
        add_msg_debug( debugmode::DF_NPC_ITEMAI,
                       "%s doesn't think they can reload %s.", guy.name,
                       candidate.tname() );
        return false;
    }

    const int required = candidate.ammo_required();
    // TODO: Add bandolier check here, once they can be reloaded
    if( required < 1 && !candidate.is_magazine() ) {
        add_msg_debug( debugmode::DF_NPC_ITEMAI,
                       "%s couldn't find requirements to reload %s.", guy.name,
                       candidate.tname() );
        return false;
    }
    add_msg_debug( debugmode::DF_NPC_ITEMAI, "%s might try reloading %s.",
                   guy.name, candidate.tname() );
    return true;
}

static bool wants_to_reload_with( const item &weap, const item &ammo )
{
    return !ammo.is_magazine() || ammo.ammo_remaining() > weap.ammo_remaining();
}

item_location npc::find_reloadable()
{
    auto cached_value = cached_info.find( "reloadables" );
    if( cached_value != cached_info.end() ) {
        return item_location();
    }
    // Check wielded gun, non-wielded guns, mags and tools
    // TODO: Build a proper gun->mag->ammo DAG (Directed Acyclic Graph)
    // to avoid checking same properties over and over
    // TODO: Make this understand bandoliers, pouches etc.
    // TODO: Cache items checked for reloading to avoid re-checking same items
    // every turn
    // TODO: Make it understand smaller and bigger magazines
    item_location reloadable;
    visit_items( [this, &reloadable]( item_location node ) {
        if( !craft_reservation::usable_by_automation( *node ) ||
            !wants_to_reload( *this, *node ) ) {
            return VisitResponse::NEXT;
        }

        const item_location it_loc = select_ammo( node ).ammo;
        if( it_loc && wants_to_reload_with( *node, *it_loc ) ) {
            reloadable = node;
            add_msg_debug( debugmode::DF_NPC_ITEMAI, "%s has decided to reload %s!", name, node->tname() );
            return VisitResponse::ABORT;
        }

        return VisitResponse::NEXT;
    } );

    if( reloadable ) {
        return reloadable;
    }

    cached_info.emplace( "reloadables", 0.0 );
    return item_location();
}

bool npc::can_reload_current()
{
    const item_location weapon = get_wielded_item();
    if( !weapon || !weapon->is_gun() || !wants_to_reload( *this, *weapon ) ) {
        return false;
    }

    return static_cast<bool>( find_usable_ammo( weapon ) );
}

item_location npc::find_usable_ammo( const item_location &weap )
{
    if( !can_reload( *weap ) ) {
        return item_location();
    }

    item_location loc = select_ammo( weap ).ammo;
    if( !loc || !wants_to_reload_with( *weap, *loc ) ) {
        return item_location();
    }

    return loc;
}

item_location npc::find_usable_ammo( const item_location &weap ) const
{
    return const_cast<npc *>( this )->find_usable_ammo( weap );
}

item::reload_option npc::select_ammo( const item_location &base, bool,
                                      bool empty )
{
    if( !base ) {
        return item::reload_option();
    }

    std::vector<item::reload_option> ammo_list;
    list_ammo( base, ammo_list, empty );
    // Ammunition can be a bound provider on its own, and chambering it just consumes
    // the round, not a subtree. The avatar has its own override, so no manual reload
    // is touched here.
    ammo_list.erase( std::remove_if( ammo_list.begin(), ammo_list.end(),
    []( const item::reload_option & opt ) {
        return opt.ammo && !craft_reservation::usable_by_automation( *opt.ammo );
    } ), ammo_list.end() );

    if( ammo_list.empty() ) {
        return item::reload_option();
    }

    // sort in order of move cost (ascending), then remaining ammo (descending)
    // with empty magazines always last
    std::stable_sort(
        ammo_list.begin(), ammo_list.end(),
    []( const item::reload_option & lhs, const item::reload_option & rhs ) {
        if( lhs.ammo->ammo_remaining() == 0 ||
            rhs.ammo->ammo_remaining() == 0 ) {
            return ( lhs.ammo->ammo_remaining() != 0 ) >
                   ( rhs.ammo->ammo_remaining() != 0 );
        }

        if( lhs.moves() != rhs.moves() ) {
            return lhs.moves() < rhs.moves();
        }

        return lhs.ammo->ammo_remaining( ) > rhs.ammo->ammo_remaining( );
    } );

    if( ammo_list[0].ammo.get_item()->ammo_remaining( ) > 0 ) {
        return ammo_list[0];
    } else {
        return item::reload_option();
    }
}

void npc::activate_combat_cbms()
{
    for( const bionic_id &cbm_id : defense_cbms ) {
        activate_bionic_by_id( cbm_id );
    }
    if( can_use_offensive_cbm() ) {
        for( const bionic_id &cbm_id : weapon_cbms ) {
            check_or_use_weapon_cbm( cbm_id );
        }
    }
}

void npc::deactivate_combat_cbms()
{
    for( const bionic_id &cbm_id : defense_cbms ) {
        deactivate_bionic_by_id( cbm_id );
    }
    deactivate_bionic_by_id( bio_hydraulics );
    for( const bionic_id &cbm_id : weapon_cbms ) {
        deactivate_bionic_by_id( cbm_id );
    }
    deactivate_or_discharge_bionic_weapon();
    weapon_bionic_uid = 0;
}

bool npc::activate_bionic_by_id( const bionic_id &cbm_id, bool eff_only )
{
    for( bionic &i : *my_bionics ) {
        if( i.id == cbm_id ) {
            if( !i.powered ) {
                return activate_bionic( i, eff_only );
            } else {
                return false;
            }
        }
    }
    return false;
}

bool npc::use_bionic_by_id( const bionic_id &cbm_id, bool eff_only )
{
    for( bionic &i : *my_bionics ) {
        if( i.id == cbm_id ) {
            if( !i.powered ) {
                return activate_bionic( i, eff_only );
            } else {
                return true;
            }
        }
    }
    return false;
}

bool npc::deactivate_bionic_by_id( const bionic_id &cbm_id, bool eff_only )
{
    for( bionic &i : *my_bionics ) {
        if( i.id == cbm_id ) {
            if( i.powered ) {
                return deactivate_bionic( i, eff_only );
            } else {
                return false;
            }
        }
    }
    return false;
}

bool npc::wants_to_recharge_cbm()
{
    const units::energy curr_power = get_power_level();
    const float allowed_ratio = static_cast<int>( rules.cbm_recharge ) / 100.0f;
    const units::energy max_pow_allowed = get_max_power_level() * allowed_ratio;

    if( curr_power < max_pow_allowed ) {
        for( const bionic_id &bid : get_fueled_bionics() ) {
            if( !has_active_bionic( bid ) ) {
                return true;
            }
        }
        return get_fueled_bionics().empty(); // NPC might have power CBM that
        // doesn't use the json fuel_opts entry
    }
    return false;
}

bool npc::can_use_offensive_cbm() const
{
    const float allowed_ratio = static_cast<int>( rules.cbm_reserve ) / 100.0f;
    return get_power_level() > get_max_power_level() * allowed_ratio;
}

bool npc::recharge_cbm()
{
    // non-allied NPCs don't consume resources to recharge
    if( !is_player_ally() ) {
        mod_power_level( get_max_power_level() );
        return true;
    }

    for( bionic_id &bid : get_fueled_bionics() ) {
        if( has_active_bionic( bid ) ) {
            continue;
        }

        if( !get_bionic_fuels( bid ).empty() ) {
            use_bionic_by_id( bid );
            return true;
        }
    }

    return false;
}

void outfit::activate_combat_items( npc &guy ) const
{
    for( item_location &candidate : worn_locations( guy ) ) {
        if( candidate->has_flag( flag_COMBAT_TOGGLEABLE ) && candidate->is_transformable() &&
            !candidate->active ) {

            const iuse_transform *transform = dynamic_cast<const iuse_transform *>
                                              ( candidate->type->get_use( "transform" )->get_actor_ptr() );

            // Due to how UPS works, there can be no charges_needed for UPS items.
            // Energy consumption is thus not checked at activation.
            // To prevent "flickering", this is a hard check for UPS charges > 0.
            if( transform->transform.target->has_flag( flag_USE_UPS ) &&
                guy.available_ups() == 0_kJ ) {
                continue;
            }
            if( transform->can_use( guy, candidate, &get_map(), tripoint_bub_ms::zero )
                .success() ) {
                transform->use( &guy, candidate, &get_map(), tripoint_bub_ms::zero );
                guy.add_msg_if_npc( _( "<npcname> activates their %s." ), candidate->display_name() );
            }
        }
    }
}

void npc::activate_combat_items()
{
    worn.activate_combat_items( *this );
}

void outfit::deactivate_combat_items( npc &guy ) const
{
    for( item_location &candidate : worn_locations( guy ) ) {
        if( candidate->has_flag( flag_COMBAT_TOGGLEABLE ) && candidate->is_transformable() &&
            candidate->active ) {
            const iuse_transform *transform = dynamic_cast<const iuse_transform *>
                                              ( candidate->type->get_use( "transform" )->get_actor_ptr() );
            if( transform->can_use( guy, candidate, &get_map(), tripoint_bub_ms::zero ).success() ) {
                transform->use( &guy, candidate, &get_map(), tripoint_bub_ms::zero );
                guy.add_msg_if_npc( _( "<npcname> deactivates their %s." ), candidate->display_name() );
            }
        }
    }
}

void npc::deactivate_combat_items()
{
    worn.deactivate_combat_items( *this );
}

void npc::prepare_for_combat()
{
    activate_combat_cbms();
    activate_combat_items();
}

void npc::cleanup_on_no_danger()
{
    deactivate_combat_cbms();
    deactivate_combat_items();
}

healing_options npc::patient_assessment( const Character &c )
{
    healing_options try_to_fix;
    try_to_fix.clear_all();

    for( bodypart_id part_id :
         c.get_all_body_parts( get_body_part_flags::only_main ) ) {
        if( c.has_effect( effect_bleed, part_id ) ) {
            try_to_fix.bleed = true;
        }
        if( c.has_effect( effect_bite, part_id ) ) {
            try_to_fix.bite = true;
        }
        if( c.has_effect( effect_infected, part_id ) ) {
            try_to_fix.infect = true;
        }

        int part_threshold = 75;
        if( part_id.id() == body_part_head ) {
            part_threshold += 20;
        } else if( part_id.id() == body_part_torso ) {
            part_threshold += 10;
        }
        part_threshold = std::min( 80, part_threshold );
        part_threshold = part_threshold * c.get_part_hp_max( part_id ) / 100;

        if( c.get_part_hp_cur( part_id ) <= part_threshold ) {
            if( !c.has_effect( effect_bandaged, part_id ) ) {
                try_to_fix.bandage = true;
            }
            if( !c.has_effect( effect_disinfected, part_id ) ) {
                try_to_fix.disinfect = true;
            }
        }
    }
    return try_to_fix;
}

npc_action npc::address_needs( float danger )
{
    // Activities assigned here are self-initiated (the NPC addressing its own
    // needs), not player-assigned tasks. assign_activity() unconditionally sets
    // NPCATT_ACTIVITY, which causes "completed the assigned task" spam and
    // disrupts the BT. Save and restore around any activity we pick up.
    const npc_attitude saved_attitude = attitude;
    const npc_mission saved_mission = mission;
    const auto self_activity = [&]() -> npc_action {
        attitude = saved_attitude;
        mission = saved_mission;
        return npc_player_activity;
    };
    // meal starts this turn; sip has already spent its moves
    const auto consumed = [&]() -> npc_action {
        return activity ? self_activity() : npc_noop;
    };

    bool needs_warmth = false;
    {
        behavior::character_oracle_t oracle( this );
        needs_warmth = oracle.needs_temperature_regulation( "" ) == behavior::status_t::running;
        if( needs_warmth ) {
            add_msg_debug( debugmode::DF_NPC_NEEDS,
                           "NPC %s: needs warmth (trying wear, ground wear, shelter)",
                           get_name() );
        }
    }

    map &here = get_map();

    Character &player_character = get_player_character();
    // rng because NPCs are not meant to be hypervigilant hawks that notice
    // everything and swing into action with alarming alacrity. no sometimes they
    // are just looking the other way, sometimes they hestitate. ( also we can get
    // huge performance boosts )
    // First aid already owns a patient and a tool. Selecting another heal
    // returns without spending moves and retries this same decision.
    if( !Character::has_activity( ACT_FIRSTAID ) && one_in( 3 ) ) {
        healing_options try_to_fix_me = patient_assessment( *this );
        if( try_to_fix_me.any_true() ) {
            if( !use_bionic_by_id( bio_nanobots ) ) {
                ai_cache.can_heal = has_healing_options( try_to_fix_me );
                if( ai_cache.can_heal.any_true() ) {
                    return npc_heal;
                }
            }
        } else {
            deactivate_bionic_by_id( bio_nanobots );
        }
        if( static_cast<int>( get_skill_level( skill_firstaid ) ) > 0 ) {
            if( is_player_ally() ) {
                healing_options try_to_fix_other = patient_assessment( player_character );
                if( try_to_fix_other.any_true() ) {
                    ai_cache.can_heal = has_healing_options( try_to_fix_other );
                    if( ai_cache.can_heal.any_true() ) {
                        ai_cache.ally = g->shared_from( player_character );
                        return npc_heal_player;
                    }
                }
            }
            for( const npc &guy : g->all_npcs() ) {
                if( &guy == this || !guy.is_ally( *this ) || guy.posz() != posz() ||
                    !sees( here, guy ) ) {
                    continue;
                }
                healing_options try_to_fix_other = patient_assessment( guy );
                if( try_to_fix_other.any_true() ) {
                    ai_cache.can_heal = has_healing_options( try_to_fix_other );
                    if( ai_cache.can_heal.any_true() ) {
                        ai_cache.ally = g->shared_from( guy );
                        return npc_heal_player;
                    }
                }
            }
        }
    }

    if( one_in( 3 ) ) {
        if( get_perceived_pain() >= 15 ) {
            if( !activate_bionic_by_id( bio_painkiller ) && has_painkiller() &&
                !took_painkiller() ) {
                return npc_use_painkiller;
            }
        } else {
            deactivate_bionic_by_id( bio_painkiller );
        }
    }

    if( one_in( 3 ) && can_reload_current() ) {
        return npc_reload;
    }

    if( one_in( 3 ) ) {
        add_msg_debug( debugmode::DF_NPC_ITEMAI,
                       "%s decided to look into reloading items.", name );
        item_location reloadable = find_reloadable();
        if( reloadable ) {
            do_reload( reloadable );
            return npc_noop;
        }
    }

    // TODO: remove warmth from address_needs once hold_position and idle
    // route through the executor path.  Currently kept as a safety net for
    // NPCs that reach address_needs through hold_position / idle dispatch.
    // Warmth: wearing clothes costs a turn but hypothermia is life-threatening.
    // Before danger gate, like extreme food.
    if( needs_warmth && wear_warmest_item() ) {
        return npc_noop;
    }
    // Warmth: adjacent ground clothing, instant (no movement).
    if( needs_warmth ) {
        for( scored_item &c : find_nearby_warm_clothing() ) {
            if( square_dist( pos_bub(), c.loc.pos_bub( here ) ) <= 1 ) {
                if( wear_item_at( c.loc ) ) {
                    return npc_noop;
                }
            }
        }
    }

    // extreme thirst or hunger: food and water within reach, even where walking off is barred;
    // start_meal() refuses in harm's way
    if( needs_food() && ( get_thirst() > 80 ||
                          get_stored_kcal() + stomach.get_calories() < get_healthy_kcal() * 0.75 ) ) {
        if( consume_food_from_camp() ) {
            return consumed();
        }
        if( consume_food() ) {
            return consumed();
        }
        // Adjacent ground food.
        for( scored_item &c : find_nearby_food() ) {
            if( square_dist( pos_bub(), c.loc.pos_bub( here ) ) <= 1 ) {
                if( consume_food_at( c.loc ) ) {
                    return consumed();
                }
            }
        }
        // Adjacent water terrain, a sip.
        for( scored_water_source &ws : find_nearby_water_sources() ) {
            if( square_dist( pos_bub(), ws.pos ) <= 1 ) {
                if( drink_from_water_source( ws.pos ) ) {
                    return npc_noop;
                }
            }
        }
    }
    //Hallucinations have a chance of disappearing each turn
    if( is_hallucination() && one_in( 25 ) ) {
        die( &here, nullptr );
    }

    if( danger > NPC_DANGER_VERY_LOW ) {
        return npc_undecided;
    }

    // Warmth: shelter requires movement, only safe at low danger.
    if( needs_warmth && take_shelter_nearby() ) {
        return npc_noop;
    }
    // Warmth: path to distant ground clothing.
    if( needs_warmth ) {
        for( scored_item &c : find_nearby_warm_clothing() ) {
            if( move_to_and_verify( npc_trip_spec::legacy_nearest_passable( c.loc.pos_bub( here ), false ) ) ) {
                return npc_noop;
            }
        }
    }

    // Extreme food/water pathing: the pre-gate block only consumed adjacent
    // resources. If extreme need persists and we passed the danger gate,
    // path to distant ground food or water deterministically.
    if( needs_food() && ( get_thirst() > 80 ||
                          get_stored_kcal() + stomach.get_calories() < get_healthy_kcal() * 0.75 ) ) {
        for( scored_item &c : find_nearby_food() ) {
            if( square_dist( pos_bub(), c.loc.pos_bub( here ) ) <= 1 ) {
                if( consume_food_at( c.loc ) ) {
                    return consumed();
                }
            } else {
                const npc_trip_spec walk = npc_trip_spec::within_range( c.loc.pos_bub( here ), 1, false );
                if( may_walk_to( walk ) && move_to_and_verify( walk ) ) {
                    return npc_noop;
                }
            }
        }
        for( scored_water_source &ws : find_nearby_water_sources() ) {
            if( square_dist( pos_bub(), ws.pos ) <= 1 ) {
                if( drink_from_water_source( ws.pos ) ) {
                    return npc_noop;
                }
            } else {
                const npc_trip_spec walk = npc_trip_spec::within_range( ws.pos, 1, false );
                if( may_walk_to( walk ) && move_to_and_verify( walk ) ) {
                    return npc_noop;
                }
            }
        }
        // Last resort: harvest scavenging (forage underbrush, harvest plants).
        for( const scored_water_source &h : find_nearby_harvestable( true ) ) {
            if( square_dist( pos_bub(), h.pos ) <= 1 ) {
                if( !may_occupy_here() ) {
                    continue;
                }
                here.examine( *this, h.pos );
                return activity ? self_activity() : npc_noop;
            } else if( may_walk_to( npc_trip_spec::within_range( h.pos, 1, false ) ) &&
                       move_to_and_verify( npc_trip_spec::within_range( h.pos, 1, false ) ) ) {
                return npc_noop;
            }
        }
    }

    if( needs_food() && one_in( 3 ) && ( get_thirst() > NPC_THIRST_CONSUME ||
                                         get_hunger() > NPC_HUNGER_CONSUME ) ) {
        if( consume_food_from_camp() ) {
            return consumed();
        }
        if( consume_food() ) {
            return consumed();
        }
        for( scored_item &c : find_nearby_food() ) {
            if( square_dist( pos_bub(), c.loc.pos_bub( here ) ) <= 1 ) {
                if( consume_food_at( c.loc ) ) {
                    return consumed();
                }
            } else {
                const npc_trip_spec walk = npc_trip_spec::within_range( c.loc.pos_bub( here ), 1, false );
                if( may_walk_to( walk ) && move_to_and_verify( walk ) ) {
                    return npc_noop;
                }
            }
        }
        for( scored_water_source &ws : find_nearby_water_sources() ) {
            if( square_dist( pos_bub(), ws.pos ) <= 1 ) {
                if( drink_from_water_source( ws.pos ) ) {
                    return npc_noop;
                }
            } else {
                const npc_trip_spec walk = npc_trip_spec::within_range( ws.pos, 1, false );
                if( may_walk_to( walk ) && move_to_and_verify( walk ) ) {
                    return npc_noop;
                }
            }
        }
        // Last resort: harvest scavenging (same as extreme path).
        for( const scored_water_source &h : find_nearby_harvestable( true ) ) {
            if( square_dist( pos_bub(), h.pos ) <= 1 ) {
                if( !may_occupy_here() ) {
                    continue;
                }
                here.examine( *this, h.pos );
                return activity ? self_activity() : npc_noop;
            } else if( may_walk_to( npc_trip_spec::within_range( h.pos, 1, false ) ) &&
                       move_to_and_verify( npc_trip_spec::within_range( h.pos, 1, false ) ) ) {
                return npc_noop;
            }
        }
    }

    if( one_in( 3 ) && wants_to_recharge_cbm() && recharge_cbm() ) {
        return npc_noop;
    }

    if( ( !activity || activity.id() == ACT_PULP ) && !radio_meeting::has_camp_order( *this ) &&
        !npc_tactics::defer_routine_work( *this ) ) {
        const bool at_work = can_do_pulp();
        if( at_work || find_corpse_to_pulp() ) {
            if( !at_work ) {
                // Acquiring a claim is not a reason to walk onto the corpse.
                // A follower already in working range can start from here.
                if( !is_following() || !is_player_ally() || path.size() > 1 || !can_do_pulp() ) {
                    move_to_next();
                    return npc_noop;
                }
                path.clear();
            }
            if( !activity ) {
                // Self-assignment temporarily changes mission and attitude.
                // Keep the live roster claim and spent tickets across that
                // bookkeeping only. Real outside orders still invalidate both.
                auto prior = std::move( local_combat );
                assign_activity( pulp_activity_actor( *pulp_location ) );
                local_combat = std::move( prior );
            }
            return self_activity();
        }
    }

    if( one_in( 3 ) && adjust_worn() ) {
        return npc_noop;
    }

    // same obligations as the behavior tree's sleep goal, but only an allowed verdict sleeps here
    const bool tired = get_sleepiness() >= sleepiness_levels::TIRED ||
                       ( is_walking_with() && player_character.in_sleep_state() &&
                         get_sleepiness() > sleepiness_levels::TIRED / 2 );
    if( !has_active_operation_duty() &&
        ( ( !npc_has_active_camp_patrol_runtime( *this ) && !has_active_alarm_response() ) ||
          get_sleepiness() >= sleepiness_levels::MASSIVE_SLEEPINESS ) &&
        danger <= 0.01 && tired && !sleep_on_hold() && !has_flag( json_flag_CANNOT_SLEEP ) &&
        judge_option( rest_option_best_case() ).permission == npc_permission::allowed ) {
        return npc_sleep;
    }
    // TODO: Mutation & trait related needs
    // e.g. finding glasses; getting out of sunlight if we're an albino; etc.

    return npc_undecided;
}

npc_action npc::address_player()
{
    const map &here = get_map();

    Character &player_character = get_player_character();
    if( ( attitude == NPCATT_TALK || attitude == NPCATT_RECOVER_GOODS ) &&
        sees( here, player_character ) ) {
        if( player_character.in_sleep_state() ) {
            // Leave sleeping characters alone.
            return npc_undecided;
        }
        if( rl_dist( pos_abs(), player_character.pos_abs() ) <= 6 ) {
            return npc_talk_to_player;    // Close enough to talk to you
        } else {
            if( one_in( 10 ) ) {
                say( chat_snippets().snip_lets_talk.translated() );
            }
            return npc_follow_player;
        }
    }

    if( attitude == NPCATT_MUG && sees( here, player_character ) ) {
        if( radio_meeting::bandit_under_cover( player_character, *this ) ||
            radio_meeting::traveler_handoff_for( get_avatar(), *this ) ==
            radio_meeting::traveler_handoff::pending ) {
            set_attitude( NPCATT_NULL );
            return npc_undecided;
        }
        if( one_in( 3 ) ) {
            say( chat_snippets().snip_mug_dontmove.translated() );
        }
        return npc_mug_player;
    }

    if( attitude == NPCATT_WAIT_FOR_LEAVE ) {
        patience--;
        if( patience <= 0 ) {
            patience = 0;
            set_attitude( NPCATT_KILL );
            return npc_noop;
        }
        return npc_undecided;
    }

    if( attitude == NPCATT_FLEE_TEMP ) {
        return npc_flee;
    }

    if( attitude == NPCATT_LEAD ) {
        if( rl_dist( pos_abs(), player_character.pos_abs() ) >= 12 ||
            !sees( here, player_character ) ) {
            int intense = get_effect_int( effect_catch_up );
            if( intense < 10 ) {
                say( chat_snippets().snip_keep_up.translated() );
                add_effect( effect_catch_up, 5_turns );
                return npc_pause;
            } else {
                say( chat_snippets().snip_im_leaving_you.translated() );
                set_attitude( NPCATT_NULL );
                return npc_pause;
            }
        } else if( has_omt_destination() && !has_flag( json_flag_CANNOT_MOVE ) ) {
            return npc_goto_destination;
        } else { // At goal. Now, waiting on nearby player
            return npc_pause;
        }
    }
    return npc_undecided;
}

npc_action npc::long_term_goal_action()
{
    add_msg_debug( debugmode::DF_NPC, "long_term_goal_action()" );

    if( mission == NPC_MISSION_SHOPKEEP || mission == NPC_MISSION_SHELTER ||
        ( is_player_ally() && mission != NPC_MISSION_TRAVELLING ) ) {
        return npc_pause; // Shopkeepers just stay put.
    }

    if( !has_omt_destination() ) {
        // A brief loss of a target is not a reason to start a new trip
        // in the middle of a group alert or withdrawal. Keep existing
        // orders and let ordinary combat and urgent needs interrupt.
        if( mission == NPC_MISSION_NULL && npc_tactics::defer_routine_work( *this ) ) {
            return npc_pause;
        }
        set_omt_destination();
    }

    if( has_omt_destination() && !has_flag( json_flag_CANNOT_MOVE ) ) {
        if( mission != NPC_MISSION_TRAVELLING ) {
            set_mission( NPC_MISSION_TRAVELLING );
            set_attitude( attitude );
        }
        return npc_goto_destination;
    }

    return npc_undecided;
}

double npc::confidence_mult() const
{
    if( !is_player_ally() ) {
        return 1.0f;
    }

    switch( rules.aim ) {
        case aim_rule::WHEN_CONVENIENT:
            return emergency() ? 1.5f : 1.0f;
        case aim_rule::SPRAY:
            return 2.0f;
        case aim_rule::PRECISE:
            return emergency() ? 1.0f : 0.75f;
        case aim_rule::STRICTLY_PRECISE:
            return 0.5f;
    }

    return 1.0f;
}

int npc::confident_shoot_range( const item &it, int recoil ) const
{
    int res = 0;
    if( !it.is_gun() ) {
        return res;
    }

    for( const auto &m : it.gun_all_modes() ) {
        res = std::max( res, confident_gun_mode_range( m.second, recoil ) );
    }
    return res;
}

int npc::confident_gun_mode_range( const gun_mode &gun, int at_recoil ) const
{
    if( !gun || gun.melee() ) {
        return 0;
    }

    // Same calculation as in @ref item::info
    // TODO: Extract into common method
    double max_dispersion =
        get_weapon_dispersion( *( gun.target ) ).max() + at_recoil;
    double even_chance_range = range_with_even_chance_of_good_hit( max_dispersion );
    double confident_range = even_chance_range * confidence_mult();
    add_msg_debug( debugmode::DF_NPC,
                   "%s: Even Chance Dist / Max Dispersion: %.1f / %.1f",
                   gun.tname(), even_chance_range, max_dispersion );
    return std::max<int>( confident_range, 1 );
}

int npc::confident_throw_range( const item &thrown, Creature *target ) const
{
    double average_dispersion = throwing_dispersion( thrown, target ) / 2.0;
    double even_chance_range =
        ( target == nullptr ? 0.5 : target->ranged_target_size() ) /
        average_dispersion;
    double confident_range = even_chance_range * confidence_mult();
    add_msg_debug( debugmode::DF_NPC, "confident_throw_range == %d",
                   static_cast<int>( confident_range ) );
    return static_cast<int>( confident_range );
}

// Index defaults to -1, i.e., wielded weapon
bool npc::wont_hit_friend( const tripoint_bub_ms &tar, const item &it,
                           bool throwing ) const
{
    if( !throwing && it.is_gun() && it.empty() ) {
        return true; // Prevent calling nullptr ammo_data
    }

    if( throwing && rl_dist( pos_bub(), tar ) == 1 ) {
        return true;    // If we're *really* sure that our aim is dead-on
    }

    map &here = get_map();
    std::vector<tripoint_bub_ms> trajectory =
        here.find_clear_path( pos_bub(), tar );

    units::angle target_angle = coord_to_angle( pos_bub(), tar );
    double dispersion =
        throwing ? throwing_dispersion( it, nullptr )
        : total_gun_dispersion( it, recoil_total(),
                                it.ammo_data()->ammo->shot_spread )
        .max();
    units::angle safe_angle = units::from_arcmin( dispersion );

    for( const auto &fr : ai_cache.friends ) {
        const shared_ptr_fast<Creature> ally_p = fr.lock();
        if( !ally_p || !sees( here, *ally_p ) ) {
            continue;
        }
        const Creature &ally = *ally_p;

        // TODO: When lines are straight again, optimize for small distances
        for( tripoint_bub_ms &p : trajectory ) {
            if( ally.pos_bub() == p ) {
                return false;
            }
        }

        // TODO: Extract common functions with turret target selection
        units::angle safe_angle_ally = safe_angle;
        units::angle ally_angle = coord_to_angle( pos_bub(), ally.pos_bub() );
        units::angle angle_diff = units::abs( ally_angle - target_angle );
        angle_diff = std::min( 360_degrees - angle_diff, angle_diff );
        if( angle_diff < safe_angle_ally ) {
            // TODO: Disable NPC whining is it's other NPC who prevents aiming
            add_msg_debug( debugmode::DF_NPC_COMBATAI, "%s was in %s line of fire",
                           ally.get_name(), get_name() );
            return false;
        }
    }

    return true;
}

void npc::aim( const Target_attributes &target_attributes )
{
    const item_location weapon = get_wielded_item();
    if( !weapon ) {
        return;
    }
    const aim_mods_cache aim_cache = gen_aim_mods_cache( *weapon );
    int hold_moves = moves;
    double hold_recoil = recoil;
    while( recoil > 0 && moves > 0 ) {
        const double aim_amount = aim_per_move( *weapon, recoil, target_attributes, aim_cache );
        if( aim_amount <= MIN_RECOIL_IMPROVEMENT ) {
            break;
        }
        moves--;
        recoil = std::max( 0.0, recoil - aim_amount );
    }
    add_msg_debug( debugmode::debug_filter::DF_NPC_COMBATAI,
                   "%s reduced recoil from %f to %f in %d moves", this->get_name(),
                   hold_recoil, recoil, hold_moves - moves );
}

bool npc::update_path( const tripoint_bub_ms &p, const bool no_bashing,
                       bool force )
{
    if( p == pos_bub() ) {
        path.clear();
        return true;
    }

    while( !path.empty() && path[0] == pos_bub() ) {
        path.erase( path.begin() );
    }

    if( !path.empty() ) {
        const tripoint_bub_ms &last = path[path.size() - 1];
        if( last == p &&
            ( path[0].z() != posz() || rl_dist( path[0], pos_bub() ) <= 1 ) ) {
            // Our path already leads to that point, no need to recalculate
            return true;
        }
    }

    bandit_live_world_probe::scoped_loaded_covert_local_path_solve path_solve_probe;
    auto avoid = get_path_avoid();
    if( p == get_avatar().pos_bub() && get_committed_goal() == "follow_player" &&
        quiet_formation( *this, ai_cache ) &&
        npc_tactics::following_leader( *this, false ) ) {
        // The ordinary solver can still name the opening while the next
        // follower pays to leave it. All other occupancy stays impassable.
        avoid = [this, blocked = avoid]( const tripoint_bub_ms &step ) {
            return blocked( step ) && !npc_tactics::crossing_ahead( *this, step );
        };
    }
    std::vector<tripoint_bub_ms> new_path =
        get_map().route( pos_bub(), pathfinding_target::point( p ),
                         get_pathfinding_settings( no_bashing ), avoid );
    if( new_path.empty() ) {
        if( !ai_cache.sound_alerts.empty() ) {
            ai_cache.sound_alerts.erase( ai_cache.sound_alerts.begin() );
            add_msg_debug( debugmode::DF_NPC, "failed to path to sound alert %s->%s",
                           pos_bub().to_string_writable(), p.to_string_writable() );
        }
        add_msg_debug( debugmode::DF_NPC, "Failed to path %s->%s",
                       pos_bub().to_string_writable(), p.to_string_writable() );
    }

    while( !new_path.empty() && new_path[0] == pos_bub() ) {
        new_path.erase( new_path.begin() );
    }

    if( !new_path.empty() || force ) {
        path = std::move( new_path );
        return true;
    }

    return false;
}

void npc::set_guard_pos( const tripoint_abs_ms &p )
{
    camp_patrol_order_active = false;
    guard_pos = p;
    ai_cache.guard_pos = p;
}

bool npc::is_no_go_position( const tripoint_abs_ms &p ) const
{
    return zone_manager::get_manager().has( zone_type_NPC_NO_GO, p, fac_id );
}

bool npc::is_valid_sleep_candidate( const tripoint_bub_ms &p ) const
{
    const map &here = get_map();
    if( is_no_go_position( here.get_abs( p ) ) ) {
        return false;
    }
    // Only allow allies to sleep in your vehicle
    if( !is_player_ally() ) {
        const optional_vpart_position vp = here.veh_at( p );
        if( vp && vp->vehicle().is_owned_by( get_player_character() ) ) {
            return false;
        }
    }
    bandit_live_world_probe::scoped_loaded_covert_local_path_solve path_solve_probe;
    return resolve_trip( npc_trip_spec::stand_on( p, true ) ).has_value();
}

bool npc::can_open_door( const tripoint_bub_ms &p, const bool inside ) const
{
    return !is_hallucination() && !rules.has_flag( ally_rule::avoid_doors ) &&
           get_map().open_door( *this, p, inside, true );
}

bool npc::can_move_to( const tripoint_bub_ms &p, bool no_bashing ) const
{
    return !g->is_dangerous_tile( p ) && can_move_to_ignoring_danger( p, no_bashing );
}

bool npc::can_move_to_ignoring_danger( const tripoint_bub_ms &p,
                                       const bool no_bashing ) const
{
    map &here = get_map();

    // Allow moving into any bashable spots, but penalize them during pathing
    // Doors are not passable for hallucinations
    return( rl_dist( pos_bub(), p ) <= 1 && here.has_floor_or_water( p ) &&
            ( here.passable_through( p ) || ( can_open_door( p, !here.is_outside( pos_bub() ) ) &&
                    !is_hallucination() ) ||
              ( !no_bashing && here.bash_rating( smash_ability(), p ) > 0 &&
                !craft_reservation::bashing_would_break_reservation( here, *this, p ) ) )
          );
}

// matches close_tile_activity_actor::start; a close that ends at once drops the running task
static bool can_close_behind( map &here, Character &who, const tripoint_bub_ms &closep )
{
    if( const optional_vpart_position vp = here.veh_at( closep ) ) {
        vehicle &veh = vp->vehicle();
        const int part = veh.next_part_to_close( vp->part_index(),
                         veh_pointer_or_null( here.veh_at( who.pos_bub() ) ) != &veh );
        return part >= 0 && veh.can_close( part, who );
    }
    return here.close_door( closep, !here.is_outside( who.pos_bub() ), true );
}

void npc::move_to( const tripoint_bub_ms &pt, bool no_bashing,
                   std::set<tripoint_bub_ms> *nomove, bool force_dangerous )
{
    // A recursive request to make room isn't the occupant's decision.
    // Only the initiator waits on refusal. A real struggle, step, or other
    // action still incurs its native cost on the body doing the work.
    const auto refuse_step = [&]() {
        if( !nomove ) {
            move_pause();
        }
    };
    if( has_flag( json_flag_CANNOT_MOVE ) ) {
        refuse_step();
        return;
    }
    tripoint_bub_ms p = pt;
    map &here = get_map();
    const tripoint_bub_ms pos = pos_bub( here );

    if( ( !force_dangerous && sees_dangerous_field( p ) ) ||
        ( nomove != nullptr && nomove->find( p ) != nomove->end() ) ) {
        // Move to a neighbor field instead, if possible.
        // Maybe this code already exists somewhere?
        std::vector<tripoint_bub_ms> other_points = here.get_dir_circle( pos, p );
        for( const tripoint_bub_ms &ot : other_points ) {
            if( could_move_onto( ot ) &&
                ( nomove == nullptr || nomove->find( ot ) == nomove->end() ) ) {

                p = ot;
                break;
            }
        }
    }

    recoil = MAX_RECOIL;

    if( has_effect( effect_stunned ) || has_effect( effect_psi_stunned ) ) {
        p.x() = rng( pos.x() - 1, pos.x() + 1 );
        p.y() = rng( pos.y() - 1, pos.y() + 1 );
        p.z() = pos.z();
    }

    // nomove is used to resolve recursive invocation, so reset destination no
    // matter it was changed by stunned effect or not.
    if( nomove != nullptr && nomove->find( p ) != nomove->end() ) {
        p = pos;
    }
    if( get_bandit_live_world_projection_lease().present &&
        project_to<coords::omt>( here.get_abs( p ) ) != pos_abs_omt() &&
        ( has_effect( effect_npc_fire_bad ) || has_effect( effect_npc_run_away ) ||
          has_effect( effect_npc_flee_player ) || !ai_cache.dangerous_explosives.empty() ||
          sees_dangerous_field( pos ) ) &&
        !scout_escape_allowed( *this, p, bandit_live_world::read_active_covert_scout_homeward_member(
                                   overmap_buffer.global_state.bandit_live_world, getID() ) ) ) {
        path.clear();
        refuse_step();
        return;
    }

    // "Long steps" are allowed when crossing z-levels
    // Stairs teleport the player too
    if( rl_dist( pos, p ) > 1 && p.z() == pos.z() ) {
        // On the same level? Not so much. Something weird happened
        path.clear();
        refuse_step();
        return;
    }
    creature_tracker &creatures = get_creature_tracker();
    bool attacking = false;
    if( creatures.creature_at<monster>( p ) ) {
        attacking = true;
    }
    if( !move_effects( attacking ) ) {
        mod_moves( -get_speed() );
        return;
    }

    Creature *critter = creatures.creature_at( p );
    if( critter != nullptr ) {
        if( critter == this ||
            has_flag( json_flag_CANNOT_ATTACK ) ) { // We're just pausing!
            refuse_step();
            return;
        }
        const Creature::Attitude att = attitude_to( *critter );
        if( att == Attitude::HOSTILE ) {
            // A blocked escape is not permission to attack through
            // an explicit order to stand down.
            if( !no_bashing && !( is_player_ally() && rules.has_flag( ally_rule::forbid_engage ) ) ) {
                warn_about( "cant_flee", 5_turns + rng( 0, 5 ) * 1_turns );
                // A failed bump may have committed a posture transition
                // (broken legs). Charge that transition, never a second swing.
                const int before = get_moves();
                const move_mode_id previous = current_movement_mode();
                if( !melee_attack( *critter, true ) && get_moves() == before && before > 0 ) {
                    if( previous != current_movement_mode() ) {
                        mod_moves( -move_mode_switch_cost( previous, current_movement_mode() ) );
                    } else {
                        refuse_step();
                    }
                }
            } else {
                refuse_step();
            }

            return;
        }

        if( critter->is_avatar() ) {
            if( sees( here, *critter ) ) {
                say( chat_snippets().snip_let_me_pass.translated() );
            } else {
                stumble_invis( *critter );
            }
        }

        // Let NPCs push each other when non-hostile
        // TODO: Have them attack each other when hostile
        npc *np = dynamic_cast<npc *>( critter );
        if( np != nullptr && !np->in_sleep_state() ) {
            std::unique_ptr<std::set<tripoint_bub_ms>> newnomove;
            std::set<tripoint_bub_ms> *realnomove;
            if( nomove != nullptr ) {
                realnomove = nomove;
            } else {
                // create the no-move list
                newnomove = std::make_unique<std::set<tripoint_bub_ms>>();
                realnomove = newnomove.get();
            }
            // other npcs should not try to move into this npc anymore,
            // so infinite loop can be avoided.
            realnomove->insert( pos );
            say( chat_snippets().snip_let_me_pass.translated() );
            np->move_away_from( pos, true, realnomove );
            // if we moved NPC, readjust their path, so NPCs don't jostle each other
            // out of their activity paths.
            if( np->pos_bub( here ) != p && np->attitude == NPCATT_ACTIVITY ) {
                std::vector<tripoint_bub_ms> activity_route = np->get_auto_move_route();
                if( !activity_route.empty() && !np->has_destination_activity() ) {
                    tripoint_bub_ms final_destination;
                    if( destination_point ) {
                        final_destination = here.get_bub( *destination_point );
                    } else {
                        final_destination = activity_route.back();
                    }
                    np->update_path( final_destination );
                }
            }
        }

        if( critter->pos_bub( here ) == p ) {
            refuse_step();
            return;
        }
    }

    // Boarding moving vehicles is fine, unboarding isn't
    bool moved = false;
    if( !npc_vehicle_allows_step( here, pos, p ) ) {
        refuse_step();
        return;
    }

    Character &player_character = get_player_character();
    std::optional<move_mode_id> pre_sprint_mode;
    if( p.z() != pos.z() ) {
        // Z-level move
        // For now just teleport to the destination
        // TODO: Make it properly find the tile to move to
        if( is_mounted() ) {
            refuse_step();
            return;
        }
        mod_moves( -get_speed() );
        moved = true;
    } else if( has_effect( effect_stumbled_into_invisible ) &&
               here.has_field_at( p, field_fd_last_known ) &&
               !sees( here, player_character ) &&
               attitude_to( player_character ) == Attitude::HOSTILE ) {
        attack_air( p );
        move_pause();
    } else if( npc_walkable_step( here, p ) ) {
        bool diag = trigdist && pos.x() != p.x() && pos.y() != p.y();
        if( is_mounted() ) {
            const double base_moves = run_cost( here.combined_movecost( pos, p ), diag ) *
                                      100.0 / mounted_creature->get_speed();
            const double encumb_moves = get_weight() / 4800.0_gram;
            mod_moves( -static_cast<int>( std::ceil( base_moves + encumb_moves ) ) );
            if( mounted_creature->has_flag( mon_flag_RIDEABLE_MECH ) ) {
                mounted_creature->use_mech_power( 1_kJ );
            }
        } else {
            // Real panic can fund a running step. Both the chosen exit and
            // subsequent native flight pay the same movement and stamina
            // costs. Leave shoves, deliberate stances and low reserves alone.
            const bool sprint = !nomove && has_effect( effect_npc_run_away ) &&
                                flight_intensity( *this ) >= 30 &&
                                !in_vehicle && is_walking() && can_run() &&
                                get_stamina() > get_stamina_max() / 2;
            if( sprint ) {
                pre_sprint_mode = current_movement_mode();
                set_movement_mode( move_mode_id( "run" ) );
            }
            const int cost = run_cost( here.combined_movecost( pos, p ), diag );
            mod_moves( -cost );
            // A recursive shove moves the displaced body, but is not
            // another voluntary step by that actor.
            if( !nomove && !is_hallucination() ) {
                burn_move_stamina( cost );
            }
        }
        moved = true;
    } else if( here.open_door( *this, p, !here.is_outside( pos ), true ) ) {
        if( !is_hallucination() ) { // hallucinations don't open doors
            here.open_door( *this, p, !here.is_outside( pos ) );
            mod_moves( -get_speed() );
        } else { // hallucinations teleport through doors
            mod_moves( -get_speed() );
            moved = true;
        }
    } else if( doors::can_unlock_door( here, *this, tripoint_bub_ms( pt ) ) ) {
        if( !is_hallucination() ) {
            doors::unlock_door( here, *this, tripoint_bub_ms( pt ) );
        } else {
            mod_moves( -get_speed() );
            moved = true;
        }
    } else if( get_dex() > 1 &&
               here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_CLIMBABLE, p ) ) {
        ///\EFFECT_DEX_NPC increases chance to climb CLIMBABLE furniture or terrain
        int climb = get_dex();
        if( one_in( climb ) ) {
            add_msg_if_npc( m_neutral, _( "%1$s tries to climb the %2$s but slips." ),
                            get_name(), here.tername( p ) );
            mod_moves( -get_speed() * 4 );
        } else {
            add_msg_if_npc( m_neutral, _( "%1$s climbs over the %2$s." ), get_name(),
                            here.tername( p ) );
            mod_moves( ( -get_speed() * 5 ) - ( rng( 0, climb ) * 20 ) );
            moved = true;
        }
    } else if( !no_bashing && !smash_ability().empty() && here.is_bashable( p ) &&
               here.bash_rating( smash_ability(), p ) > 0 &&
               !craft_reservation::bashing_would_break_reservation( here, *this, p ) ) {
        mod_moves( -get_speed() * 0.8 );
        here.bash( p, smash_ability() );
    } else {
        if( attitude == NPCATT_MUG || attitude == NPCATT_KILL ||
            attitude == NPCATT_WAIT_FOR_LEAVE ) {
            set_attitude( NPCATT_FLEE_TEMP );
        }

        set_moves( 0 );
    }

    if( moved ) {
        make_footstep_noise();
        if( pre_sprint_mode ) {
            set_movement_mode( *pre_sprint_mode );
        }
        const bool doubled_back = local_combat && local_combat->previous_step == here.get_abs( p );
        const tripoint_bub_ms old_pos = pos;
        setpos( here, p );
        if( old_pos.x() - p.x() < 0 ) {
            facing = FacingDirection::RIGHT;
        } else {
            facing = FacingDirection::LEFT;
        }
        if( is_mounted() ) {
            if( mounted_creature->pos_abs() != pos_abs() ) {
                mounted_creature->setpos( pos_abs() );
                mounted_creature->facing = facing;
                mounted_creature->process_triggers();
                here.creature_in_field( *mounted_creature );
                here.creature_on_trap( *mounted_creature );
            }
        }
        if( here.has_flag( ter_furn_flag::TFLAG_UNSTABLE, pos ) &&
            !here.has_vehicle_floor( pos ) ) {
            add_effect( effect_bouldering, 1_turns, true );
        } else if( has_effect( effect_bouldering ) ) {
            remove_effect( effect_bouldering );
        }

        if( here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_NO_SIGHT, pos ) ) {
            add_effect( effect_no_sight, 1_turns, true );
        } else if( has_effect( effect_no_sight ) ) {
            remove_effect( effect_no_sight );
        }

        if( in_vehicle ) {
            here.unboard_vehicle( old_pos );
        }

        // Close doors behind self (if you can)
        if( ( rules.has_flag( ally_rule::close_doors ) && is_player_ally() ) && !is_hallucination() &&
            !nomove && !doubled_back && can_close_behind( here, *this, old_pos ) &&
            !npc_tactics::leave_open( *this, old_pos ) ) {
            const bool quiet_exit = get_moves() <= 0 && !activity && backlog.empty() &&
                                    !here.veh_at( old_pos ) && npc_tactics::following_leader( *this, false ) &&
                                    quiet_formation( *this, ai_cache );
            assign_activity( close_tile_activity_actor( old_pos ) );
            if( quiet_exit && activity.id() == ACT_CLOSE_TILE ) {
                npc_tactics::closing_behind( *this );
            }
        }
        // Lock doors as well
        if( ( rules.has_flag( ally_rule::lock_doors ) && is_player_ally() ) &&
            !is_hallucination() ) {
            doors::lock_door( here, *this, old_pos );
        }

        if( npc_can_board( here.veh_at( p ) ) ) {
            here.board_vehicle( p, this );
        }
        here.creature_on_trap( *this );
        here.creature_in_field( *this );

        if( will_be_cramped_in_vehicle_tile( here, here.get_abs( p ) ) ) {
            if( !has_effect( effect_cramped_space ) ) {
                add_msg_if_player_sees(
                    *this, m_warning,
                    string_format( _( "%s has to really cram their huge body to fit." ),
                                   disp_name() ) );
            }
            add_effect( effect_cramped_space, 2_turns, true );
        }
    }
}

void npc::move_to_next()
{
    while( !path.empty() && pos_bub() == path[0] ) {
        path.erase( path.begin() );
    }

    if( path.empty() ) {
        add_msg_debug( debugmode::DF_NPC,
                       "npc::move_to_next() called with an empty path or path "
                       "containing only current position" );
        move_pause();
        return;
    }

    move_to( path[0] );
    if( !path.empty() && pos_bub() == path[0] ) { // Move was successful
        path.erase( path.begin() );
    }
}

void npc::avoid_friendly_fire()
{
    // TODO: To parameter
    const tripoint_bub_ms tar = current_target()->pos_bub();
    // Calculate center of weight of friends and move away from that
    std::vector<tripoint_bub_ms> fr_pts;
    fr_pts.reserve( ai_cache.friends.size() );
    for( const auto &fr : ai_cache.friends ) {
        if( shared_ptr_fast<Creature> fr_p = fr.lock() ) {
            fr_pts.push_back( fr_p->pos_bub() );
        }
    }

    tripoint_bub_ms center = midpoint_round_to_nearest( fr_pts );

    std::vector<tripoint_bub_ms> candidates =
        closest_points_first( pos_bub(), 1, 1 );
    std::sort(
        candidates.begin(), candidates.end(),
    [&tar, &center]( const tripoint_bub_ms & l, const tripoint_bub_ms & r ) {
        return ( rl_dist( l, tar ) - rl_dist( l, center ) ) <
               ( rl_dist( r, tar ) - rl_dist( r, center ) );
    } );

    for( const tripoint_bub_ms &pt : candidates ) {
        if( can_move_to( pt ) ) {
            move_to( pt );
            return;
        }
    }

    /* If we're still in the function at this point, maneuvering can't help us.
     * So, might as well address some needs. We pass a <danger> value of
     * NPC_DANGER_VERY_LOW + 1 so that we won't start eating food (or, god help
     * us, sleeping).
     */
    npc_action action = address_needs( NPC_DANGER_VERY_LOW + 1 );
    if( action == npc_undecided ) {
        move_pause();
    }
    execute_action( action );
}

void npc::escape_explosion()
{
    if( ai_cache.dangerous_explosives.empty() ) {
        return;
    }

    warn_about( "explosion", 1_minutes );
    if( const auto step = immediate_escape_step( *this, ai_cache.dangerous_explosives ) ) {
        path.clear();
        move_to( *step, true );
        return;
    }
    move_away_from( ai_cache.dangerous_explosives, true );
}

void npc::move_away_from( const tripoint_bub_ms &pt, bool no_bash_atk,
                          std::set<tripoint_bub_ms> *nomove )
{
    tripoint_bub_ms best_pos = pos_bub();
    int best = -1;
    int chance = 2;
    map &here = get_map();
    for( const tripoint_bub_ms &p : here.points_in_radius( pos_bub(), 1 ) ) {
        if( nomove != nullptr && nomove->find( p ) != nomove->end() ) {
            continue;
        }

        if( p == pos_bub() ) {
            continue;
        }

        if( p == get_player_character().pos_bub() ) {
            continue;
        }

        const int cost = here.combined_movecost( pos_bub(), p );
        if( cost <= 0 ) {
            continue;
        }

        const int dst = std::abs( p.x() - pt.x() ) + std::abs( p.y() - pt.y() ) +
                        std::abs( p.z() - pt.z() );
        const int val = dst * 1000 / cost;
        if( val > best && can_move_to( p, no_bash_atk ) ) {
            best_pos = p;
            best = val;
            chance = 2;
        } else if( ( val == best && one_in( chance ) ) && can_move_to( p, no_bash_atk ) ) {
            best_pos = p;
            best = val;
            chance++;
        }
    }

    // No adjacent exit means no movement was attempted by this body.
    // In particular, do not move_to(self) and clear its remaining debt.
    if( nomove && best_pos == pos_bub() ) {
        return;
    }
    move_to( best_pos, no_bash_atk, nomove );
}

bool npc::find_job_to_perform()
{
    // cleanup history
    auto fetch_itr = job.fetch_history.begin();
    while( fetch_itr != job.fetch_history.end() ) {
        if( fetch_itr->second != calendar::turn ) {
            fetch_itr = job.fetch_history.erase( fetch_itr );
        } else {
            fetch_itr++;
        }
    }
    auto cooldown_itr = job.activity_cooldowns.begin();
    while( cooldown_itr != job.activity_cooldowns.end() ) {
        if( cooldown_itr->second <= calendar::turn ) {
            cooldown_itr = job.activity_cooldowns.erase( cooldown_itr );
        } else {
            cooldown_itr++;
        }
    }

    for( activity_id &elem : job.get_prioritised_vector() ) {
        if( job.get_priority_of_job( elem ) == 0 || job.is_job_blocked( elem ) ) {
            continue;
        }
        if( elem != ACT_CAMP_PATROL && assigned_camp ) {
            if( std::optional<basecamp *> camp =
                    overmap_buffer.find_camp( assigned_camp->xy() );
                camp && *camp &&
                ( *camp )->get_current_patrol_runtime( getID(), calendar::turn ) ) {
                continue;
            }
        }
        player_activity scan_act = player_activity( elem );
        // TODO: remove if-else blocks once player_activity is obsoleted
        if( elem == ACT_MOVE_LOOT ) {
            assign_activity( zone_sort_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_CHOP_TREES ) {
            assign_activity( multi_chop_trees_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_CHOP_PLANKS ) {
            assign_activity( multi_chop_planks_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_FARM ) {
            assign_activity( multi_farm_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_FISH ) {
            assign_activity( multi_fish_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_READ ) {
            assign_activity( multi_read_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_STUDY ) {
            assign_activity( multi_study_activity_actor() );
            return true;
        } else if( elem == ACT_VEHICLE_DECONSTRUCTION ) {
            assign_activity( multi_vehicle_deconstruct_activity_actor() );
            return true;
        } else if( elem == ACT_VEHICLE_REPAIR ) {
            assign_activity( multi_vehicle_repair_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_CRAFT ) {
            assign_activity( multi_craft_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_DIS ) {
            assign_activity( multi_disassemble_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_CONSTRUCTION ) {
            assign_activity( multi_build_construction_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_BUTCHER ) {
            assign_activity( multi_butchery_activity_actor() );
            return true;
        } else if( elem == ACT_MULTIPLE_DISSECT ) {
            assign_activity( multi_dissection_activity_actor() );
            return true;
        }
    }
    return false;
}

void npc::worker_downtime()
{
    map &here = get_map();
    creature_tracker &creatures = get_creature_tracker();
    if( assigned_camp ) {
        const bool locker_probe_active =
            get_value( "camp_locker_wake_dirty" ).str() == "true";
        if( locker_probe_active &&
            get_value( "camp_locker_probe_reached_worker_downtime" ).str() != "true" ) {
            DebugLog( D_INFO, DC_ALL )
                    << string_format(
                        "camp locker: reached worker_downtime for %s pos=%s in_sleep=%s mounted=%s",
                        get_name(), pos_abs().to_string_writable(),
                        in_sleep_state() ? "true" : "false",
                        is_mounted() ? "true" : "false" );
            set_value( "camp_locker_probe_reached_worker_downtime", "true" );
        }
        if( std::optional<basecamp *> camp =
                overmap_buffer.find_camp( assigned_camp->xy() );
            camp && *camp ) {
            const bool patrol_enabled =
                job.get_priority_of_job( ACT_CAMP_PATROL ) > 0 &&
                ( *camp )->has_patrol_zone();
            // An issued patrol order must be reconciled even after its priority is
            // disabled, so the ordinary AI update can release the worker.
            if( patrol_enabled || has_camp_patrol_order() ) {
                const bool had_camp_patrol_order = has_camp_patrol_order();
                const std::optional<camp_patrol_guard_runtime> patrol_runtime =
                    ( *camp )->get_current_patrol_runtime( getID(), calendar::turn );
                if( patrol_runtime && has_camp_patrol_order() ) {
                    chair_pos = std::nullopt;
                    wander_pos = std::nullopt;
                    const tripoint_abs_ms patrol_target = patrol_runtime->target;

                    std::ostringstream route_summary;
                    for( size_t route_index = 0; route_index < patrol_runtime->route.size(); ++route_index ) {
                        if( route_index > 0 ) {
                            route_summary << ", ";
                        }
                        route_summary << patrol_runtime->route[route_index].to_string_writable();
                    }
                    const std::string patrol_trace = string_format(
                                                         "%s|target=%s|route=%s",
                                                         patrol_runtime->behavior == camp_patrol_guard_behavior::loop ? "loop" : "hold",
                                                         patrol_target.to_string_writable(), route_summary.str() );
                    if( get_value( "camp_patrol_probe_last" ).str() != patrol_trace ) {
                        DebugLog( D_INFO, DC_ALL )
                                << string_format(
                                    "camp patrol: runtime worker=%s behavior=%s pos=%s target=%s route=[%s]",
                                    get_name(),
                                    patrol_runtime->behavior == camp_patrol_guard_behavior::loop ? "loop" : "hold",
                                    pos_abs().to_string_writable(), patrol_target.to_string_writable(),
                                    route_summary.str() );
                        set_value( "camp_patrol_probe_last", patrol_trace );
                    }

                    const tripoint_bub_ms local_patrol_target = here.get_bub( patrol_target );
                    update_path( local_patrol_target );
                    if( pos_abs() == patrol_target || path.empty() ) {
                        move_pause();
                        path.clear();
                    } else {
                        move_to_next();
                    }
                    return;
                }

                if( !patrol_runtime && had_camp_patrol_order ) {
                    if( get_value( "camp_patrol_probe_last" ).str() != "inactive" ) {
                        DebugLog( D_INFO, DC_ALL )
                                << string_format( "camp patrol: runtime worker=%s behavior=inactive pos=%s",
                                                  get_name(), pos_abs().to_string_writable() );
                        set_value( "camp_patrol_probe_last", "inactive" );
                    }
                }
            }
            bool locker_handled = false;
            ( *camp )->process_camp_locker_downtime( *this, nullptr, &locker_handled );
            if( locker_handled ) {
                return;
            }
        }
    }
    // are we already in a chair
    if( here.has_flag_furn( ter_furn_flag::TFLAG_CAN_SIT, pos_bub() ) ) {
        // just chill here
        move_pause();
        return;
    }
    //  already know of a chair, go there - if there isn't already another
    //  creature there. this is a bit of behind the scene omniscience for the npc,
    //  since ideally the npc should walk to the chair and then change their
    //  destination due to the seat being taken.
    tripoint_bub_ms local_chair_pos =
        chair_pos ? here.get_bub( *chair_pos ) : tripoint_bub_ms::zero;
    if( chair_pos && !creatures.creature_at( local_chair_pos ) ) {
        if( here.has_flag_furn( ter_furn_flag::TFLAG_CAN_SIT, local_chair_pos ) ) {
            update_path( local_chair_pos );
            if( pos_abs() == *chair_pos || path.empty() ) {
                move_pause();
                path.clear();
            } else {
                move_to_next();
            }
            wander_pos = std::nullopt;
            return;
        } else {
            chair_pos = std::nullopt;
        }
    } else {
        // find a chair
        if( !is_mounted() ) {
            for( const tripoint_bub_ms &elem : here.points_in_radius( pos_bub(), 30 ) ) {
                if( here.has_flag_furn( ter_furn_flag::TFLAG_CAN_SIT, elem ) &&
                    !creatures.creature_at( elem ) && could_move_onto( elem ) &&
                    !!assigned_camp ) {
                    std::optional<basecamp *> camp =
                        overmap_buffer.find_camp( assigned_camp->xy() );
                    if( !!camp && !!( *camp ) &&
                        ( *camp )->point_within_camp(
                            project_to<coords::omt>( here.get_abs( elem ) ) ) ) {
                        // this one will do
                        chair_pos = here.get_abs( elem );
                        return;
                    }
                }
            }
        }
    }
    // we got here if there are no chairs available.
    // wander back to near the bulletin board of the camp.
    if( wander_pos ) {
        update_path( here.get_bub( *wander_pos ) );
        if( pos_abs() == *wander_pos || path.empty() ) {
            move_pause();
            path.clear();
            if( one_in( 30 ) ) {
                wander_pos = std::nullopt;
            }
        } else {
            move_to_next();
        }
        return;
    }
    if( assigned_camp ) {
        std::optional<basecamp *> bcp =
            overmap_buffer.find_camp( ( *assigned_camp ).xy() );
        if( !bcp ) {
            assigned_camp = std::nullopt;
            move_pause();
            return;
        }
        basecamp *temp_camp = *bcp;
        std::vector<tripoint_bub_ms> pts;
        for( const tripoint_bub_ms &elem : here.points_in_radius(
                 here.get_bub( tripoint_abs_ms( temp_camp->get_bb_pos() ) ), 10 ) ) {
            if( creatures.creature_at( elem ) || !could_move_onto( elem ) ||
                here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, elem ) ||
                !here.has_floor_or_water( elem ) || g->is_dangerous_tile( elem ) ) {
                continue;
            }
            pts.push_back( elem );
        }
        if( !pts.empty() ) {
            wander_pos = here.get_abs( random_entry( pts ) );
            return;
        }
    }
    move_pause();
}

bool npc::pause_upkeep()
{
    if( !calendar::once_every( 1_hours ) ) {
        return false;
    }
    deactivate_bionic_by_id( bio_soporific );
    for( const bionic_id &bio_id : health_cbms ) {
        activate_bionic_by_id( bio_id );
    }
    // make sure we're using the best weapon
    return wield_better_weapon();
}

void npc::move_pause()
{
    if( pause_upkeep() ) {
        return;
    }
    pause();
}

void npc::move_away_from( const std::vector<sphere> &spheres, bool no_bashing )
{
    if( spheres.empty() ) {
        return;
    }

    tripoint_bub_ms minp( pos_bub() );
    tripoint_bub_ms maxp( pos_bub() );

    for( const sphere &elem : spheres ) {
        minp.x() = std::min( minp.x(), elem.center.x - elem.radius );
        minp.y() = std::min( minp.y(), elem.center.y - elem.radius );
        maxp.x() = std::max( maxp.x(), elem.center.x + elem.radius );
        maxp.y() = std::max( maxp.y(), elem.center.y + elem.radius );
    }

    const tripoint_range<tripoint_bub_ms> range( minp, maxp );

    std::vector<tripoint_bub_ms> escape_points;

    map &here = get_map();
    std::copy_if( range.begin(), range.end(), std::back_inserter( escape_points ),
    [&here]( const tripoint_bub_ms & elem ) {
        return here.passable( elem ) && here.has_floor_or_water( elem );
    } );

    cata::sort_by_rating(
        escape_points.begin(), escape_points.end(),
    [&]( const tripoint_bub_ms & elem ) {
        const int danger = std::accumulate(
                               spheres.begin(), spheres.end(), 0,
        [&]( const int sum, const sphere & s ) {
            return sum +
                   std::max( s.radius - rl_dist( elem.raw(), s.center ), 0 );
        } );

        const int distance = rl_dist( pos_bub(), elem );
        const int move_cost = here.move_cost( elem );

        return std::make_tuple( danger, distance, move_cost );
    } );

    for( const tripoint_bub_ms &elem : escape_points ) {
        update_path( elem, no_bashing );

        if( elem == pos_bub() || !path.empty() ) {
            break;
        }
    }

    if( !path.empty() ) {
        move_to_next();
    } else {
        move_pause();
    }
}

void npc::see_item_say_smth( const itype_id &object, const std::string &smth )
{
    map &here = get_map();
    for( const tripoint_bub_ms &p : closest_points_first( pos_bub(), 6 ) ) {
        if( here.sees_some_items( p, *this ) && sees( here, p ) ) {
            for( const item &it : here.i_at( p ) ) {
                if( one_in( 100 ) && ( it.typeId() == object ) ) {
                    say( smth );
                }
            }
        }
    }
}

// only followers are limited: follow goal pulls them back before they reach a far item
static std::optional<npc_reach> pickup_reach( const npc &guy )
{
    if( !guy.is_player_ally() || !guy.is_walking_with() ) {
        return std::nullopt;
    }
    return guy.obligation_reach();
}

// Empty hands can recover a weapon underfoot even when no pocket can hold it.
// Keep this inside normal pickup admission and recheck the same item on execution.
static bool direct_melee_pickup( npc &who, const item &it, const tripoint_bub_ms &p )
{
    const map &here = get_map();
    return p == who.pos_bub() && !who.get_wielded_item() && it.is_melee() && !it.is_gun() &&
           it.empty() && !it.made_of_from_type( phase_id::LIQUID ) &&
           !it.is_broken() && !it.active && it.get_owner().is_null() &&
           !craft_reservation::contains_reserved( it ) && !craft_reservation::contains_live_craft( it ) &&
           ( !who.has_item_whitelist() || who.item_whitelisted( it ) ) &&
           it.weight() <= who.weight_capacity() - who.weight_carried() &&
           here.sees_some_items( p, who ) && who.sees( here, p ) &&
           who.can_wield( it ).success() && who.would_take_that( it, p );
}

void npc::find_item()
{
    raid_perf_scope diagnostic_scope( raid_perf_stage::npc_find_item );
    if( is_hallucination() ) {
        see_item_say_smth( itype_thorazine,
                           chat_snippets().snip_no_to_thorazine.translated() );
        see_item_say_smth( itype_lsd, chat_snippets().snip_yes_to_lsd.translated() );
        return;
    }

    if( is_player_ally() && !rules.has_flag( ally_rule::allow_pick_up ) ) {
        // Grabbing stuff not allowed by our "owner"
        add_msg_debug( debugmode::DF_NPC_ITEMAI,
                       "%s considered picking something up but player said not to.",
                       name );
        return;
    }

    if( live_bandit_hot_defended_doorstep_pickup_blocked( *this ) ) {
        fetching_item = false;
        wanted_item = {};
        return;
    }

    fetching_item = false;
    wanted_item = {};
    int best_value = minimum_item_value();
    // Not perfect, but has to mirror pickup code
    units::volume volume_allowed = free_space();
    units::mass   weight_allowed = weight_capacity() - weight_carried();
    constexpr int range = 6;
    if( volume_allowed <= 0_ml || weight_allowed <= 0_gram ) {
        if( weight_allowed > 0_gram && !get_wielded_item() && current_target() != nullptr &&
            get_map().has_items( pos_bub() ) ) {
            // Do not evaluate carried equipment when the square offers no usable item.
            std::optional<double> best;
            for( item &it : get_map().i_at( pos_bub() ) ) {
                if( !direct_melee_pickup( *this, it, pos_bub() ) ) {
                    continue;
                }
                if( !best ) {
                    const auto reach = pickup_reach( *this );
                    if( ( reach && !reach->contains( pos_abs() ) ) ||
                        ( is_player_ally() && g->check_zone( zone_type_NO_NPC_PICKUP, pos_bub() ) ) ) {
                        return;
                    }
                    best = weapon_search_score();
                    if( !best ) {
                        return;
                    }
                }
                if( !wants_take_that( it ) ) {
                    continue;
                }
                const double score = evaluate_weapon( it );
                if( score > *best && score > evaluate_weapon( null_item_reference() ) ) {
                    best = score;
                    wanted_item_pos = pos_bub();
                    wanted_item = item_location{ map_cursor{ pos_bub() }, &it };
                    fetching_item = true;
                }
            }
        }
        if( !fetching_item ) {
            add_msg_debug( debugmode::DF_NPC_ITEMAI,
                           "%s considered picking something up, but no storage left.",
                           name );
        }
        return;
    }

    bool declined_dynamically = false;
    const item_location held = get_wielded_item();
    const auto consider_item =
        [&best_value, this, &declined_dynamically, &held]
    ( const item & it, const tripoint_bub_ms & p ) {
        // Targets whole stack entries, so an exact-uid test would send the NPC after a
        // container holding a reserved provider.
        if( craft_reservation::contains_reserved( it ) ||
            craft_reservation::contains_live_craft( it ) ) {
            declined_dynamically = true;
            return false;
        }
        // An ordinary loot trip can pass through the same store. Do not
        // divert for a resale copy of the melee weapon already in hand.
        if( held && held->typeId() == it.typeId() && !is_player_ally() &&
            !has_item_whitelist() && it.is_melee() && !it.is_gun() &&
            it.damage() >= held->damage() && evaluate_weapon( it ) <= evaluate_weapon( *held ) ) {
            return false;
        }
        if( ::good_for_pickup( it, *this, p ) ) {
            wanted_item_pos = p;
            best_value = has_item_whitelist() ? 1000 : value( it );
            return true;
        } else {
            // whether an open container can be emptied first depends on NPC, not tile
            if( it.is_bucket_nonempty() ) {
                declined_dynamically = true;
            }
            return false;
        }
    };

    map &here = get_map();
    // Harvest item doesn't exist, so we'll be checking by its name
    std::string wanted_name;
    const auto consider_terrain = [this, volume_allowed, &wanted_name,
          &here]( const tripoint_bub_ms & p ) {
        // We only want to pick plants when there are no items to pick
        if( !has_item_whitelist() || wanted_item.get_item() != nullptr ||
            !wanted_name.empty() || volume_allowed < 250_ml ) {
            return;
        }

        const auto &harvest = here.get_harvest_names( p );
        for( const auto &entry : harvest ) {
            if( item_name_whitelisted( entry ) ) {
                wanted_name = entry;
                wanted_item_pos = p;
                break;
            }
        }
    };

    const std::optional<npc_reach> reach = pickup_reach( *this );
    for( const tripoint_bub_ms &p : closest_points_first( pos_bub(), range ) ) {
        if( reach && !reach->contains( here.get_abs( p ) ) ) {
            continue;
        }
        // TODO: Make this sight check not overdraw nearby tiles
        // TODO: Optimize that zone check
        if( is_player_ally() && g->check_zone( zone_type_NO_NPC_PICKUP, p ) ) {
            add_msg_debug(
                debugmode::DF_NPC_ITEMAI,
                "%s didn't pick up an item because it's in a no-pickup zone.", name );
            continue;
        }

        const tripoint_abs_ms abs_p = pos_abs() + ( p - pos_bub() );
        const int prev_num_items = ai_cache.searched_tiles.get( abs_p, -1 );
        // Prefetch the number of items present so we can bail out if we already
        // checked here.
        map_stack m_stack = here.i_at( p );
        int num_items = m_stack.size();
        const optional_vpart_position vp = here.veh_at( p );
        if( vp ) {
            if( const std::optional<vpart_reference> vp_cargo = vp.cargo() ) {
                num_items += vp_cargo->items().size();
            }
        }
        if( prev_num_items == num_items ) {
            continue;
        }
        // Both reservation release and craft completion don't change item count, so a
        // tile declined for either reason shouldn't be remembered as empty.
        declined_dynamically = false;
        auto cache_tile = [this, &abs_p, num_items, &declined_dynamically]() {
            if( wanted_item.get_item() == nullptr && !declined_dynamically ) {
                ai_cache.searched_tiles.insert( 1000, abs_p, num_items );
            }
        };
        bool can_see = false;
        if( here.sees_some_items( p, *this ) && sees( here, p ) ) {
            can_see = true;
            for( item &it : m_stack ) {
                if( consider_item( it, p ) ) {
                    wanted_item = item_location{ map_cursor{tripoint_bub_ms( p )}, &it };
                }
            }
        }

        // Not cached because it gets checked once and isn't expected to change.
        if( can_see || sees( here, p ) ) {
            can_see = true;
            consider_terrain( p );
        }

        if( !vp || vp->vehicle().is_moving() || !( can_see || sees( here, p ) ) ) {
            cache_tile();
            continue;
        }
        const std::optional<vpart_reference> cargo = vp.cargo();
        static const std::string locked_string( "LOCKED" );
        // TODO: Let player know what parts are safe from NPC thieves
        if( !cargo || cargo->has_feature( locked_string ) ) {
            cache_tile();
            continue;
        }

        static const std::string cargo_locking_string( "CARGO_LOCKING" );
        if( vp.part_with_feature( cargo_locking_string, true ) ) {
            cache_tile();
            continue;
        }

        for( item &it : cargo->items() ) {
            if( consider_item( it, p ) ) {
                wanted_item = {
                    vehicle_cursor{
                        cargo->vehicle(),
                        static_cast<ptrdiff_t>( cargo->part_index() )},
                    &it
                };
            }
        }
        cache_tile();
    }

    // The following travel action will settle us as a guard at the OMT
    // boundary. Give an unfulfilled weapon trip one look inside that tile
    // before then. Preserve ordinary loot choices and native pickup costs.
    if( is_travelling() && goal == pos_abs_omt() && !wanted_item && wanted_name.empty() ) {
        const auto *trip = maybe_get_value( weapon_trip_goal );
        if( trip && trip->str() == goal.to_string() && !is_player_ally() && !assigned_camp &&
            !has_companion_mission() && !current_target() && !has_active_operation_duty() ) {
            // Keep the purpose until travel ends. Reload discards the local pickup path.
            const auto score = weapon_search_score();
            if( !score ) {
                return;
            }
            for( const tripoint_bub_ms &p : closest_points_first( pos_bub(), SEEX ) ) {
                if( square_dist( p, pos_bub() ) <= range || !here.inbounds( p ) ||
                    project_to<coords::omt>( here.get_abs( p ) ) != goal || !here.has_items( p ) ||
                    !here.sees_some_items( p, *this ) || !sees( here, p ) ) {
                    continue;
                }
                for( item &it : here.i_at( p ) ) {
                    if( ( it.is_melee() || it.is_gun() ) && can_wield( it ).success() &&
                        evaluate_weapon( it ) > *score && consider_item( it, p ) ) {
                        wanted_item = item_location{ map_cursor{ p }, &it };
                        break;
                    }
                }
                if( wanted_item ) {
                    break;
                }
            }
        }
    }

    if( wanted_item.get_item() != nullptr ) {
        wanted_name = wanted_item->tname();
    }

    if( wanted_name.empty() ) {
        return;
    }

    fetching_item = true;

    // TODO: Move that check above, make it multi-target pathing and use it
    // to limit tiles available for choice of items
    const int dist_to_item = rl_dist( wanted_item_pos, pos_bub() );
    if( const std::optional<tripoint_bub_ms> dest =
            nearest_passable( wanted_item_pos, pos_bub() ) ) {
        update_path( *dest );
    }

    if( path.empty() && dist_to_item > 1 ) {
        // Item not reachable, let's just totally give up for now
        fetching_item = false;
        wanted_item = {};
    }

    if( fetching_item && rl_dist( wanted_item_pos, pos_bub() ) > 1 &&
        is_walking_with() ) {
        say( _( "Hold on, I want to pick up that %s." ), wanted_name );
    }
}

template <typename T, typename F>
std::list<item> npc_pickup_from_stack_filtered( npc &who, T &items, F filter,
        bool require_wants );

template <typename T, typename F>
std::list<item>
npc_pickup_from_stack_llm_targeted( npc &who, T &items, F filter,
                                    const tripoint_bub_ms &where );


void npc::pick_up_item()
{
    raid_perf_scope diagnostic_scope( raid_perf_stage::npc_pick_up_item );
    if( is_hallucination() ) {
        return;
    }

    llm_intent_state &state = llm_intent_state_for( *this );
    const bool llm_targeted = !state.look_around_active_target.name.empty();
    auto log_look_around_pickup = [&]( const std::string & result,
    bool clear_target = true ) {
        if( state.look_around_active_target.name.empty() ) {
            return;
        }
        llm_intent::log_event(
            string_format( "look_around pickup %s (%s): %s", get_name(),
                           state.look_around_active_target.name, result ) );
        if( clear_target ) {
            state.look_around_active_target = npc::llm_item_target{};
        }
    };

    if( llm_targeted ) {
        if( !has_active_llm_action_status() ) {
            begin_llm_action( llm_action_kind::look_around_pickup,
                              state.look_around_active_target.name,
                              state.look_around_active_target.name );
        }
        update_llm_action_phase(
            llm_action_phase::precheck, "",
        {string_format( "target_pos=%s", wanted_item_pos.to_string_writable() )} );
    }

    if( !rules.has_flag( ally_rule::allow_pick_up ) && is_player_ally() &&
        !llm_targeted ) {
        add_msg_debug( debugmode::DF_NPC,
                       "%s::pick_up_item(); Canceling on player's request",
                       get_name() );
        fetching_item = false;
        wanted_item = {};
        log_look_around_pickup( "canceled by ally rule" );
        mod_moves( -1 );
        return;
    }

    if( !llm_targeted && live_bandit_hot_defended_doorstep_pickup_blocked( *this ) ) {
        fetching_item = false;
        wanted_item = {};
        move_pause();
        log_look_around_pickup( "canceled by hot defended doorstep" );
        return;
    }

    map &here = get_map();
    const std::optional<vpart_reference> vp =
        here.veh_at( wanted_item_pos ).part_with_feature( VPFLAG_CARGO, false );
    const bool has_cargo = vp && !vp->has_feature( "LOCKED" );
    const std::optional<npc_reach> reach = pickup_reach( *this );

    const bool zone_forbidden_now =
        is_player_ally() && g->check_zone( zone_type_NO_NPC_PICKUP, wanted_item_pos );
    if( ( !here.has_items( wanted_item_pos ) && !has_cargo &&
          !here.is_harvestable( wanted_item_pos ) && sees( here, wanted_item_pos ) ) ||
        zone_forbidden_now ||
        ( reach && !reach->contains( here.get_abs( wanted_item_pos ) ) ) ) {
        // Items we wanted no longer exist and we can see it
        // Or player who is leading us doesn't want us to pick it up
        // Or the item is outside the reach the follow goal keeps us in
        fetching_item = false;
        wanted_item = {};
        move_pause();
        add_msg_debug( debugmode::DF_NPC, "Canceling pickup - no items or new zone" );
        if( llm_targeted ) {
            finish_llm_action( llm_action_phase::blocked, zone_forbidden_now
                               ? "pickup.zone_forbidden"
                               : "pickup.item_missing" );
        }
        log_look_around_pickup( "canceled (no items or zone)" );
        return;
    }

    // Check: Is the item owned? Has the situation changed since we last moved? Am
    // 'I' now standing in front of the shopkeeper/player that I am about to steal
    // from?
    if( wanted_item ) {
        if( !llm_targeted && wanted_item.where() == item_location::type::map &&
            wanted_item_pos == pos_bub() && wanted_item.pos_bub( here ) == pos_bub() &&
            current_target() != nullptr && free_space() <= 0_ml &&
            direct_melee_pickup( *this, *wanted_item, wanted_item_pos ) ) {
            const auto score = weapon_search_score();
            if( score && wants_take_that( *wanted_item ) &&
                evaluate_weapon( *wanted_item ) > std::max( *score, evaluate_weapon( null_item_reference() ) ) ) {
                item_location selected = wanted_item;
                fetching_item = false;
                wanted_item = {};
                if( !wield( selected ) ) {
                    move_pause();
                }
                return;
            }
        }
        const bool allowed_cargo = wanted_item.where_recursive() != item_location::type::vehicle ||
                                   ( has_cargo && would_take_that( vp->vehicle(), wanted_item_pos ) );
        const bool still_pickup_ok = allowed_cargo && (
            llm_targeted ? ::good_for_llm_targeted_pickup( *wanted_item, *this,
                    wanted_item_pos )
            : ::good_for_pickup( *wanted_item, *this, wanted_item_pos ) );
        if( !still_pickup_ok ) {
            add_msg_debug( debugmode::DF_NPC_ITEMAI,
                           "%s canceling pickup - situation changed since they "
                           "decided to take item",
                           get_name() );
            fetching_item = false;
            wanted_item = {};
            move_pause();
            if( llm_targeted ) {
                finish_llm_action( llm_action_phase::blocked,
                                   "pickup.situation_changed" );
            }
            log_look_around_pickup( "canceled (situation changed)" );
            return;
        }
    }

    if( llm_targeted && !wanted_item ) {
        fetching_item = false;
        finish_llm_action( llm_action_phase::blocked, "pickup.item_missing" );
        log_look_around_pickup( "canceled (item missing)" );
        move_pause();
        return;
    }
    if( llm_targeted ) {
        const bool can_store = can_take_that( *wanted_item );
        const bool can_wear_item = can_wear( *wanted_item ).success();
        const bool can_wield_item = can_wield( *wanted_item ).success();
        if( !can_store && !can_wear_item && !can_wield_item ) {
            const units::mass weight_allowed = weight_capacity() - weight_carried();
            const bool too_heavy =
                !wanted_item->made_of_from_type( phase_id::LIQUID ) &&
                wanted_item->weight() > weight_allowed;
            fetching_item = false;
            wanted_item = {};
            move_pause();
            finish_llm_action( llm_action_phase::blocked,
                               too_heavy ? "pickup.too_heavy"
                               : "pickup.no_inventory_space" );
            log_look_around_pickup( too_heavy ? "canceled (too heavy)"
                                    : "canceled (no inventory space)" );
            return;
        }
    }

    add_msg_debug( debugmode::DF_NPC, "%s::pick_up_item(); [%s] => [%s]",
                   get_name(), pos_bub().to_string_writable(),
                   wanted_item_pos.to_string_writable() );
    if( const std::optional<tripoint_bub_ms> dest =
            nearest_passable( wanted_item_pos, pos_bub() ) ) {
        update_path( *dest );
    }

    const int dist_to_pickup = rl_dist( pos_bub(), wanted_item_pos );
    if( dist_to_pickup > 1 && !path.empty() ) {
        add_msg_debug( debugmode::DF_NPC, "Moving; [%s] => [%s]",
                       pos_bub().to_string_writable(), path[0].to_string_writable() );
        if( llm_targeted ) {
            update_llm_action_phase(
            llm_action_phase::waiting, "", {
                string_format( "dist=%d", dist_to_pickup ),
                string_format( "target_pos=%s",
                               wanted_item_pos.to_string_writable() )
            } );
        }

        move_to_next();
        return;
    } else if( dist_to_pickup > 1 && path.empty() ) {
        add_msg_debug( debugmode::DF_NPC, "Can't find path" );
        // This can happen, always do something
        fetching_item = false;
        wanted_item = {};
        if( llm_targeted ) {
            finish_llm_action( llm_action_phase::blocked, "pickup.no_path" );
        }
        log_look_around_pickup( "canceled (no path)" );
        move_pause();
        return;
    }

    // We're adjacent to the item; grab it!

    if( wanted_item && wanted_item->is_bucket_nonempty() ) {
        if( !empty_before_pickup() ) {
            fetching_item = false;
            wanted_item = {};
            move_pause();
        }
        return;
    }

    const std::string target_name = state.look_around_active_target.name;
    int target_quantity = state.look_around_active_target.quantity;
    if( llm_targeted ) {
        std::vector<std::string> exec_facts;
        if( target_quantity > 0 ) {
            exec_facts.push_back(
                string_format( "wanted_quantity=%d", target_quantity ) );
        }
        update_llm_action_phase( llm_action_phase::executing, "",
                                 std::move( exec_facts ) );
    }
    std::list<item> picked_up;
    if( llm_targeted ) {
        const int qty = target_quantity > 0 ? target_quantity : -1;
        mod_moves( -wanted_item.obtain_cost( *this, qty ) );
        wanted_item.on_contents_changed();
        item moved = wanted_item->split( qty );
        if( moved.is_null() ) {
            moved = *wanted_item;
            wanted_item.remove_item();
        }
        bool stored = false;
        bool worn = false;
        bool wielded = false;
        if( can_stash( moved ) ) {
            stored =
                try_add( moved, nullptr, nullptr, false ) != item_location::nowhere;
        }
        if( !stored && can_wear( moved ).success() ) {
            worn = wear_item( moved, false ).has_value();
        }
        if( !stored && !worn && can_wield( moved ).success() ) {
            wielded = wield( moved );
        }
        if( !stored && !worn && !wielded ) {
            i_add( moved, true, nullptr, nullptr, true, false );
        }
        if( stored || worn || wielded || !moved.is_null() ) {
            picked_up.push_back( moved );
        }
    } else {
        picked_up = pick_up_item_map( wanted_item_pos );
    }
    if( picked_up.empty() && has_cargo ) {
        if( !llm_targeted ) {
            picked_up = pick_up_item_vehicle( vp->vehicle(), vp->part_index() );
        }
    }

    if( picked_up.empty() ) {
        // Last chance: plant harvest
        if( here.is_harvestable( wanted_item_pos ) ) {
            here.examine( *this, wanted_item_pos );
            // Note: we didn't actually pick up anything, just spawned items
            // but we want the item picker to find new items
            fetching_item = false;
            wanted_item = {};
            if( llm_targeted ) {
                finish_llm_action( llm_action_phase::completed, "", {"harvested=true"} );
            }
            log_look_around_pickup( "harvested (no items picked)" );
            return;
        }
        // A remaining stack can outlive the selected item.  Nothing was acquired
        // from the ground or cargo, so finish the attempt like a missing tile.
        fetching_item = false;
        wanted_item = {};
        move_pause();
        if( llm_targeted ) {
            finish_llm_action( llm_action_phase::failed, "pickup.obtain_failed" );
            log_look_around_pickup( "picked up 0 item(s), canceling" );
        }
        return;
    }
    viewer &player_view = get_player_view();
    // Describe the pickup to the player
    bool u_see =
        player_view.sees( here, *this ) || player_view.sees( here, wanted_item_pos );
    if( u_see ) {
        if( picked_up.size() == 1 ) {
            add_msg( _( "%1$s picks up a %2$s." ), get_name(),
                     picked_up.front().tname() );
        } else if( picked_up.size() == 2 ) {
            add_msg( _( "%1$s picks up a %2$s and a %3$s." ), get_name(),
                     picked_up.front().tname(), picked_up.back().tname() );
        } else if( picked_up.size() > 2 ) {
            add_msg( _( "%s picks up several items." ), get_name() );
        } else {
            add_msg( _( "%s looks around nervously, as if searching for something." ),
                     get_name() );
        }
    }

    for( item &it : picked_up ) {
        int itval = value( it );
        if( itval < worst_item_value ) {
            worst_item_value = itval;
        }
        if( !llm_targeted ) {
            i_add( it );
            mod_moves( -get_speed() );
        }
    }

    has_new_items = true;

    if( llm_targeted && !picked_up.empty() ) {
        const npc::llm_item_target continued_target =
            state.look_around_active_target;
        fetching_item = false;
        wanted_item = {};
        npc::llm_item_target next_target = continued_target;
        if( next_target.quantity > 0 ) {
            int picked_count = 0;
            for( const item &it : picked_up ) {
                picked_count += std::max( 1, it.count() );
            }
            next_target.quantity -= picked_count;
        }
        if( next_target.quantity != 0 ) {
            state.look_around_targets.push_front( next_target );
        }
        if( apply_llm_intent_item_targets() ) {
            finish_llm_action(
            llm_action_phase::completed, "", {
                string_format( "picked_up=%d", static_cast<int>( picked_up.size() ) ),
                "continuing=true"
            } );
            log_look_around_pickup( string_format( "picked up %d item(s), continuing",
                                                   static_cast<int>( picked_up.size() ) ),
                                    false );
            return;
        }
    }

    if( llm_targeted ) {
        finish_llm_action(
            llm_action_phase::completed, "",
        {string_format( "picked_up=%d", static_cast<int>( picked_up.size() ) )} );
    }
    log_look_around_pickup( string_format( "picked up %d item(s)",
                                           static_cast<int>( picked_up.size() ) ) );

    fetching_item = false;
    wanted_item = {};
}

// first liquid in the open pockets; nullptr if none, or if an open pocket holds a solid
template<typename Item>
static Item *liquid_to_empty( Item &container )
{
    Item *liquid = nullptr;
    for( auto *pocket : container.get_container_pockets() ) {
        if( !pocket->will_spill() ) {
            continue;
        }
        for( Item *it : pocket->all_items_top() ) {
            if( !it->made_of( phase_id::LIQUID ) ) {
                return nullptr;
            }
            if( liquid == nullptr ) {
                liquid = it;
            }
        }
    }
    return liquid;
}

bool npc::can_empty_for_pickup( const item &it )
{
    if( !it.is_bucket_nonempty() ) {
        return false;
    }
    item emptied( it );
    emptied.get_contents().clear_items();
    if( !can_take_that( emptied ) ) {
        return false;
    }
    const item *liquid = liquid_to_empty( it );
    return liquid != nullptr && ( carried_container_for( *liquid ) ||
                                  ( wants_to_consume_now( *liquid ) && may_drink_here() ) );
}

bool npc::empty_before_pickup()
{
    item *liquid = wanted_item ? liquid_to_empty( *wanted_item ) : nullptr;
    if( liquid == nullptr ) {
        return false;
    }
    item_location liquid_loc( wanted_item, liquid );
    item_location target = carried_container_for( *liquid );
    const int before = liquid->charges;
    if( target && pour_into( target, *liquid, true, true ) && liquid->charges < before ) {
        // same cost as player's pour
        target.make_active();
        mod_moves( -100 );
        if( liquid->charges <= 0 ) {
            liquid_loc.remove_item();
        }
        wanted_item->on_contents_changed();
        return true;
    }
    if( wants_to_consume_now( *liquid ) && may_drink_here() ) {
        return start_eating( liquid_loc );
    }
    return false;
}

template <typename T, typename F>
std::list<item> npc_pickup_from_stack_filtered( npc &who, T &items, F filter,
        bool require_wants )
{
    std::list<item> picked_up;

    for( auto iter = items.begin(); iter != items.end(); ) {
        const item &it = *iter;
        if( !filter( it ) || craft_reservation::contains_reserved( it ) ||
            craft_reservation::contains_live_craft( it ) ) {
            ++iter;
            continue;
        }
        if( who.can_take_that( it ) && ( !require_wants || who.wants_take_that( it ) ) ) {
            picked_up.push_back( it );
            iter = items.erase( iter );
        } else {
            ++iter;
        }
    }

    return picked_up;
}

template <typename T, typename F>
std::list<item>
npc_pickup_from_stack_llm_targeted( npc &who, T &items, F filter,
                                    const tripoint_bub_ms &where )
{
    std::list<item> picked_up;

    for( auto iter = items.begin(); iter != items.end(); ) {
        const item &it = *iter;
        if( !filter( it ) ) {
            ++iter;
            continue;
        }
        const bool can_take_wear_or_wield = who.can_take_that( it ) ||
                                            who.can_wear( it ).success() ||
                                            who.can_wield( it ).success();
        if( can_take_wear_or_wield && who.would_take_that( it, where ) ) {
            picked_up.push_back( it );
            iter = items.erase( iter );
        } else {
            ++iter;
        }
    }

    return picked_up;
}



bool npc::can_take_that( const item &it )
{
    // open container would spill once carried
    if( it.is_bucket_nonempty() ) {
        return false;
    }
    bool good = false;

    auto weight_allowed = weight_capacity() - weight_carried();

    if( !it.made_of_from_type( phase_id::LIQUID ) &&
        ( it.weight() <= weight_allowed ) && can_stash( it ) ) {
        good = true;
    }

    return good;
}

bool npc::wants_take_that( const item &it )
{
    bool good = false;
    int min_value = minimum_item_value();
    const bool whitelisting = has_item_whitelist();

    item &weap = get_wielded_item() ? *get_wielded_item() : null_item_reference();
    if( ( ( !whitelisting && value( it ) > min_value ) || item_whitelisted( it ) ) ||
        evaluate_weapon( it ) > evaluate_weapon( weap ) ) {
        good = true;
    }

    return good;
}

bool npc::would_take_that( const item &it, const tripoint_bub_ms &p,
                           const take_kind take ) const
{
    if( it.is_owned_by( *this, true ) ) {
        return true;
    }
    // Actual numeric relations are only relative to player faction
    if( it.is_owned_by( get_player_character() ) ) {
        return would_steal_from_player( p, [&it]() {
            return it.tname();
        } );
    }
    return would_take_faction_goods( it.get_owner(), take );
}

bool npc::would_take_that( const vehicle &veh, const tripoint_bub_ms &p,
                           const take_kind take ) const
{
    if( veh.is_owned_by( *this, true ) ) {
        return true;
    }
    if( veh.is_owned_by( get_player_character() ) ) {
        return would_steal_from_player( p, [&veh]() {
            return veh.name;
        } );
    }
    return would_take_faction_goods( veh.get_owner(), take );
}

bool npc::would_steal_from_player( const tripoint_bub_ms &p,
                                   const std::function<std::string()> &what ) const
{
    const map &here = get_map();
    const Character &player = get_player_character();
    bool would_always_steal = false;
    int stealing_threshold = 10;
    // Trust = less likely to steal. Distrust? more likely!
    stealing_threshold += ( get_faction()->trusts_u / 5 );
    // We've already decided we want the item. So the primary motivator for stealing is aggression, not hoarding.
    stealing_threshold -= personality.aggression;
    stealing_threshold -= static_cast<int>( personality.collector / 3 );
    if( stealing_threshold < 0 ) {
        would_always_steal = true;
    }
    // Anyone willing to kill you no longer cares for your property rights
    if( has_faction_relationship( player, npc_factions::relationship::kill_on_sight ) ) {
        would_always_steal = true;
    }
    if( would_always_steal ) {
        add_msg_debug( debugmode::DF_NPC_ITEMAI, "%s attempting to steal %s (owned by player).", get_name(),
                       what() );
        return true;
    }

    /*Handle player and follower vision*/
    const viewer &player_view = get_player_view();
    if( player_view.sees( here, this->pos_bub( here ) ) || player_view.sees( here,  p ) ) {
        return false;
    }
    std::vector<npc *> followers;
    overmap_buffer.populate_followers_vec( followers );
    for( npc *&elem : followers ) {
        if( elem->sees( here, this->pos_bub( here ) ) || elem->sees( here,  p ) ) {
            return false;
        }
    }
    //Fallthrough, no consequences if you won't be caught!
    add_msg_debug( debugmode::DF_NPC_ITEMAI,
                   "%s attempting to steal %s (owned by player) because it isn't guarded.",
                   get_name(), what() );
    return true;
}

bool npc::would_take_faction_goods( const faction_id &owner, const take_kind take ) const
{
    const faction *owner_fac = g->faction_manager_ptr->get( owner, false );
    if( owner_fac == nullptr ) {
        return true;
    }
    if( my_fac != nullptr ) {
        if( owner_fac->has_relationship( my_fac->id, npc_factions::relationship::share_my_stuff ) ||
            ( take == take_kind::drink_extract &&
              owner_fac->has_relationship( my_fac->id, npc_factions::relationship::share_public_goods ) ) ) {
            return true;
        }
        if( my_fac->has_relationship( owner, npc_factions::relationship::kill_on_sight ) ) {
            return true;
        }
    }
    return is_player_ally() && owner_fac->guaranteed_hostile();
}

std::list<item> npc::pick_up_item_map( const tripoint_bub_ms &where )
{
    map_stack stack = get_map().i_at( where );
    return npc_pickup_from_stack_filtered( *this, stack, [this, &where]( const item & it ) {
        return would_take_that( it, where );
    }, true );
}

std::list<item> npc::pick_up_item_vehicle( vehicle &veh, int part_index )
{
    vehicle_stack stack = veh.get_items( veh.part( part_index ) );
    const tripoint_bub_ms where = veh.bub_part_pos( get_map(), part_index );
    const bool may_take_cargo = would_take_that( veh, where );
    return npc_pickup_from_stack_filtered( *this, stack, [this, &where, may_take_cargo]( const item & it ) {
        return may_take_cargo && would_take_that( it, where );
    }, true );
}

bool npc::find_corpse_to_pulp()
{
    map &here = get_map();

    Character &player_character = get_player_character();
    if( is_player_ally() ) {
        if( !rules.has_flag( ally_rule::allow_pulp ) || player_character.in_vehicle ||
            is_hallucination() ) {
            return false;
        }
        if( rl_dist( pos_bub(), player_character.pos_bub() ) >=
            mem_combat.engagement_distance ) {
            // don't start to pulp corpses if you're already far from the player.
            return false;
        }
    }

    // The whole search would be for the same voluntary job. Decide once,
    // before inspecting corpses or changing the route.
    if( defer_companion_cleanup( *this, ai_cache ) ) {
        return false;
    }

    // Pathing with overdraw can get expensive, limit it
    int path_counter = 4;
    const auto check_tile = [this, &path_counter,
          &here]( const tripoint_bub_ms & p ) -> const item * {
        if( !here.sees_some_items( p, *this ) || !sees( here, p ) ||
            npc_tactics::claimed_corpse( *this, here.get_abs( p ) ) )
        {
            return nullptr;
        }

        const map_stack items = here.i_at( p );
        const item *found = nullptr;
        for( const item &it : items )
        {
            if( can_auto_pulp( *this, it ) ) {
                found = &it;
                break;
            }
        }

        if( found != nullptr )
        {
            // An adjacent square suffices. Don't begin a detour that would
            // immediately have to yield to the existing Follow obligation.
            if( const auto reach = pickup_reach( *this ) ) {
                if( sees_dangerous_field( p ) ||
                    rl_dist( here.get_abs( p ), reach->center ) > reach->radius + 1 ) {
                    return nullptr;
                }
            }
            path_counter--;
            // Only return corpses we can path to
            return update_path( p, false, false ) ? found : nullptr;
        }

        return nullptr;
    };

    const int range = mem_combat.engagement_distance;

    const item *corpse = nullptr;
    if( pulp_location && square_dist( pos_abs(), *pulp_location ) <= range ) {
        corpse = check_tile( here.get_bub( *pulp_location ) );
    }

    // Find the old target to avoid spamming
    const item *old_target = corpse;

    if( corpse == nullptr ) {
        // If we're following the player, don't wander off to pulp corpses
        const tripoint_bub_ms around =
            is_walking_with() ? player_character.pos_bub( here ) : pos_bub( here );
        for( const item_location &location : here.get_active_items_in_radius(
                 around, range, special_item_type::corpse ) ) {
            corpse = check_tile( location.pos_bub( here ) );

            if( corpse != nullptr ) {
                pulp_location = location.pos_abs();
                break;
            }

            if( path_counter <= 0 ) {
                break;
            }
        }
    }

    if( corpse != nullptr && corpse != old_target && is_walking_with() ) {
        std::string talktag = chat_snippets().snip_pulp_zombie.translated();
        parse_tags( talktag, get_player_character(), *this );
        say( string_format( talktag, corpse->tname() ) );
    }

    return corpse != nullptr;
}

bool npc::can_do_pulp()
{
    if( !pulp_location ) {
        return false;
    }

    if( rl_dist( *pulp_location, pos_abs() ) > 1 || pulp_location->z() != posz() ) {
        return false;
    }
    if( activity.id() == ACT_PULP ) {
        return true;
    }
    if( npc_tactics::claimed_corpse( *this, *pulp_location ) ) {
        pulp_location.reset();
        return false;
    }
    map &here = get_map();
    const map_stack pile = here.i_at( here.get_bub( *pulp_location ) );
    return std::any_of( pile.begin(), pile.end(), [this]( const item & it ) {
        return can_auto_pulp( *this, it );
    } );
}

bool npc::do_player_activity()
{
    if( activity.id() == ACT_PULP && npc_tactics::defer_routine_work( *this ) ) {
        move_pause();
        return true;
    }
    const bool mute_activity = activity.is_null() ? false :
                               activity.id()->mute_npc_completion_message();
    int old_moves = moves;
    // the multi-activity types can sometimes cancel the activity, and return
    // without using up any moves. ( when they are setting a destination etc. )
    // normally this isn't a problem, but in the main game loop, if the NPC has a
    // huge backlog of moves; then each of these occurrences will nudge the
    // infinite loop counter up by one. ( even if other move-using things occur
    // inbetween ) so here - if no moves are used in a multi-type activity
    // do_turn(), then subtract a nominal amount to satisfy the infinite loop
    // counter.
    const bool multi_type = activity ? activity.is_multi_type() : false;
    const int moves_before = moves;
    // A real substep can charge moves or finish the job. Permit one free
    // change of phase, then yield with the remaining work still assigned.
    bool changed_phase = false;
    // a picked-up activity, such as closing a door, runs before the walk goes on
    while( moves > 0 && activity &&
           ( activity.id() != ACT_PULP || !has_destination() || !peek_destination_activity().is_null() ) ) {
        const int before = moves;
        const activity_id phase = activity.id();
        const int remaining = activity.moves_left;
        activity.do_turn( *this );
        if( !is_active() ) {
            return true;
        }
        if( !activity || moves < before ) {
            changed_phase = false;
        } else if( !changed_phase && ( activity.id() != phase || activity.moves_left < remaining ) ) {
            changed_phase = true;
        } else {
            if( moves == moves_before && moves > 0 ) {
                move_pause();
            }
            return moves != old_moves;
        }
    }
    if( multi_type && moves == moves_before ) {
        mod_moves( -1 );
    }
    if( has_destination() && !activity ) {
        show_destination_task();
    }
    /* if the activity is finished, grab any backlog or change the mission */
    if( !has_destination() && !activity ) {
        // workaround: auto resuming craft activity may cause infinite loop
        // meal is never taken up again: whatever displaced it ended it
        while( !backlog.empty() && ( backlog.front().id() == ACT_CRAFT ||
                                     is_meal( backlog.front().id() ) ) ) {
            backlog.pop_front();
        }
        if( !backlog.empty() ) {
            resume_interrupted_activity();
        } else {
            if( is_player_ally() && attitude == NPCATT_ACTIVITY && !mute_activity && !suspended_task ) {
                const std::string completion_message = string_format( _( "%s completed the assigned task." ),
                                                       disp_name() );
                if( !assigned_camp || basecamp_ai::should_show_camp_job_report(
                        *this, basecamp_ai::camp_job_report_kind::completion,
                        string_format( "activity=%s", current_activity_id.str() ) ) ) {
                    add_msg( m_info, "%s", completion_message );
                }
            }
            current_activity_id = activity_id::NULL_ID();
            revert_after_activity();
            // if we loaded after being out of the bubble for a while, we might have
            // more moves than we need, so clear them
            set_moves( 0 );
        }
    }
    return moves != old_moves;
}

item *npc::evaluate_best_weapon() const
{
    item_location weapon = get_wielded_item();
    item &weap = weapon ? *weapon : null_item_reference();

    // Check if there's something better to wield
    item *best = &weap;
    double best_value = evaluate_weapon( weap );

    // To prevent changing to barely better stuff
    best_value *= std::max<float>(
                      1.0f, std::min<float>( 2.0, ai_cache.danger_assessment / 10.0f ) );

    // Fists aren't checked below
    double fist_value = evaluate_weapon( null_item_reference() );

    if( fist_value > best_value ) {
        best = &null_item_reference();
        best_value = fist_value;
    }

    //Now check through the NPC's inventory for melee weapons, guns, or holstered items
    visit_items( [this, &weap, &best_value, &best]( item_location node ) {
        if( craft_reservation::contains_reserved( *node ) ) {
            return VisitResponse::SKIP;
        }
        if( node.get_item() == &weap ) {
            // Weapon is already evaluated above with danger multiplier.
            // Return NEXT to visit its contents (items inside containers
            // that might be better weapons). CONTAINER pockets only -
            // gun mags/mods are in non-CONTAINER pockets, not visited.
            return VisitResponse::NEXT;
        }
        // only weapons get scored, everything else (including holsters) is descended into.
        // test that before can_wield, which is much more expensive and runs per node
        if( !node->is_melee() && !node->is_gun() ) {
            return VisitResponse::NEXT;
        }
        if( can_wield( *node ).success() ) {
            bool using_same_type_bionic_weapon = is_using_bionic_weapon()
                                                 && &*node != &weap
                                                 && node->type->get_id() == weap.type->get_id();

            const double weapon_value = evaluate_weapon( *node );
            if( weapon_value > best_value && !using_same_type_bionic_weapon ) {
                best = node.get_item();
                best_value = weapon_value;
            }
            return VisitResponse::SKIP;
        }
        return VisitResponse::NEXT;
    } );

    return best;
}

item *npc::evaluate_best_gun() const
{
    item_location weapon = get_wielded_item();
    item *best = weapon && weapon->is_gun() ? &*weapon : nullptr;
    double best_value = best ? evaluate_weapon( *best ) : 0.0;

    visit_items( [this, &best_value, &best]( item_location node ) {
        if( craft_reservation::contains_reserved( *node ) ) {
            return VisitResponse::SKIP;
        }
        if( node->is_gun() && can_wield( *node ).success() ) {
            const double weapon_value = evaluate_weapon( *node );
            if( weapon_value > best_value ) {
                best = node.get_item();
                best_value = weapon_value;
            }
            return VisitResponse::SKIP;
        }
        return VisitResponse::NEXT;
    } );

    return best;
}

item *npc::evaluate_best_silent_gun() const
{
    auto has_silent_mode = [this]( const item & candidate ) -> bool {
        if( !candidate.is_gun() )
        {
            return false;
        }
        for( const std::pair<const gun_mode_id, gun_mode> &mode :
             candidate.gun_all_modes() )
        {
            if( mode.second.melee() || mode.second.flags.count( "NPC_AVOID" ) ) {
                continue;
            }
            if( !can_use( *mode.second.target ) ) {
                continue;
            }
            if( mode.second->is_silent() ) {
                return true;
            }
        }
        return false;
    };

    item_location weapon = get_wielded_item();
    item *best = weapon && weapon->is_gun() && has_silent_mode( *weapon ) ? &*weapon
                 : nullptr;
    double best_value = best ? evaluate_weapon( *best ) : 0.0;

    visit_items( [this, &best_value, &best, &has_silent_mode]( item_location node ) {
        if( craft_reservation::contains_reserved( *node ) ) {
            return VisitResponse::SKIP;
        }
        if( node->is_gun() && can_wield( *node ).success() &&
            has_silent_mode( *node ) ) {
            const double weapon_value = evaluate_weapon( *node );
            if( weapon_value > best_value ) {
                best = node.get_item();
                best_value = weapon_value;
            }
            return VisitResponse::SKIP;
        }
        return VisitResponse::NEXT;
    } );

    return best;
}

item *npc::evaluate_best_melee() const
{
    item_location weapon = get_wielded_item();
    item *best =
        weapon && weapon->is_melee() && !weapon->is_gun() ? &*weapon : nullptr;
    double best_value = best ? evaluate_weapon( *best ) : 0.0;

    visit_items( [this, &best_value, &best]( item_location node ) {
        if( craft_reservation::contains_reserved( *node ) ) {
            return VisitResponse::SKIP;
        }
        if( node->is_melee() && !node->is_gun() && can_wield( *node ).success() ) {
            const double weapon_value = evaluate_weapon( *node );
            if( weapon_value > best_value ) {
                best = node.get_item();
                best_value = weapon_value;
            }
            return VisitResponse::SKIP;
        }
        return VisitResponse::NEXT;
    } );

    return best;
}

bool npc::wield_better_weapon()
{
    item_location weapon = get_wielded_item();
    item &weap = weapon ? *weapon : null_item_reference();
    item *best = &weap;

    item *better_weapon = evaluate_best_weapon();

    if( best == better_weapon ) {
        add_msg_debug( debugmode::DF_NPC,
                       "Wielded %s is best at %.1f, not switching",
                       best->type->get_id().str(), evaluate_weapon( *better_weapon ) );
        return false;
    }

    add_msg_debug( debugmode::DF_NPC, "Wielding %s at value %.1f",
                   better_weapon->type->get_id().str(),
                   evaluate_weapon( *better_weapon ) );

    // Always returns true, but future proof
    bool wield_success = wield( *better_weapon );
    if( !wield_success ) {
        debugmsg( "NPC failed to wield better weapon %s", better_weapon->tname() );
        return false;
    }
    return true;
}

bool npc::scan_new_items()
{
    add_msg_debug( debugmode::DF_NPC, "%s scanning new items", get_name() );
    if( wield_better_weapon() ) {
        return true;
    } else {
        // Stop "having new items" when you no longer do anything with them
        has_new_items = false;
    }

    return false;
    // TODO: Armor?
}

static void npc_throw( npc &np, item &it, const tripoint_bub_ms &pos )
{
    add_msg_if_player_sees( np, _( "%1$s throws a %2$s." ), np.get_name(),
                            it.tname() );

    int stack_size = -1;
    if( it.count_by_charges() ) {
        stack_size = it.charges;
        it.charges = 1;
    }
    if( !np.is_hallucination() ) { // hallucinations only pretend to throw
        np.throw_item( pos, it );
    }
    // Throw a single charge of a stacking object.
    if( stack_size == -1 || stack_size == 1 ) {
        np.i_rem( &it );
    } else {
        it.charges = stack_size - 1;
    }
}

bool npc::alt_attack()
{
    if( ( is_player_ally() && !rules.has_flag( ally_rule::use_grenades ) ) ||
        is_hallucination() ) {
        return false;
    }

    Creature *critter = current_target();
    if( critter == nullptr ) {
        // This function shouldn't be called...
        debugmsg( "npc::alt_attack() called with no target" );
        move_pause();
        return false;
    }

    tripoint_bub_ms tar = critter->pos_bub();

    const int dist = rl_dist( pos_bub(), tar );
    item *used = nullptr;
    // Remember if we have an item that is dangerous to hold
    bool used_dangerous = false;

    // TODO: The active bomb with shortest fuse should be thrown first
    const auto check_alt_item = [&used, &used_dangerous, dist, this]( item * it ) {
        if( !it ) {
            return;
        }

        const bool dangerous = it->has_flag( flag_NPC_THROW_NOW );
        if( !dangerous && used_dangerous ) {
            return;
        }

        // Not alt attack
        if( !dangerous && !it->has_flag( flag_NPC_ALT_ATTACK ) ) {
            return;
        }

        // TODO: Non-thrown alt items
        if( !dangerous && throw_range( *it ) < dist ) {
            return;
        }

        // Low priority items
        if( !dangerous && used != nullptr ) {
            return;
        }

        used = it;
        used_dangerous = used_dangerous || dangerous;
    };

    check_alt_item( &*get_wielded_item() );
    const auto inv_all = items_with( [&]( const item & itm ) {
        return !craft_reservation::contains_reserved( itm );
    } );
    for( item *it : inv_all ) {
        // TODO: Cached values - an itype slot maybe?
        check_alt_item( it );
    }

    if( used == nullptr ) {
        return false;
    }

    // Are we going to throw this item?
    if( !used->active && used->has_flag( flag_NPC_ACTIVATE ) ) {
        activate_item( *used );
        // Note: intentional lack of return here
        // We want to ignore player-centric rules to avoid carrying live explosives
        // TODO: Non-grenades
    }

    // We are throwing it!
    int conf = confident_throw_range( *used, critter );
    const bool wont_hit = wont_hit_friend( tar, *used, true );
    if( dist <= conf && wont_hit ) {
        npc_throw( *this, *used, tar );
        return true;
    }

    if( wont_hit ) {
        // Within this block, our chosen target is outside of our range
        update_path( tar );
        move_to_next(); // Move towards the target
    }

    // Danger of friendly fire
    if( !wont_hit && !used_dangerous ) {
        // Safe to hold on to, for now
        // Maneuver around player
        avoid_friendly_fire();
        return true;
    }

    map &here = get_map();
    creature_tracker &creatures = get_creature_tracker();
    // We need to throw this live (grenade, etc) NOW! Pick another target?
    for( int dist = 2; dist <= conf; dist++ ) {
        for( const tripoint_bub_ms &pt : here.points_in_radius( pos_bub(), dist ) ) {
            const monster *const target_ptr = creatures.creature_at<monster>( pt );
            int newdist = rl_dist( pos_bub(), pt );
            // TODO: Change "newdist >= 2" to "newdist >= safe_distance(used)"
            if( newdist <= conf && newdist >= 2 && target_ptr &&
                wont_hit_friend( pt, *used, true ) ) {
                // Friendlyfire-safe!
                ai_cache.target = g->shared_from( *target_ptr );
                if( !one_in( 100 ) ) {
                    // Just to prevent infinite loops...
                    if( alt_attack() ) {
                        return true;
                    }
                }
                return false;
            }
        }
    }
    /* If we have reached THIS point, there's no acceptable monster to throw our
     * grenade or whatever at.  Since it's about to go off in our hands, better to
     * just chuck it as far away as possible--while being friendly-safe.
     */
    int best_dist = 0;
    for( int dist = 2; dist <= conf; dist++ ) {
        for( const tripoint_bub_ms &pt : here.points_in_radius( pos_bub(), dist ) ) {
            int new_dist = rl_dist( pos_bub(), pt );
            if( new_dist > best_dist && wont_hit_friend( pt, *used, true ) ) {
                best_dist = new_dist;
                tar = pt;
            }
        }
    }
    /* Even if tar.x/tar.y didn't get set by the above loop, throw it anyway. They
     * should be equal to the original location of our target, and risking
     * friendly fire is better than holding on to a live grenade / whatever.
     */
    npc_throw( *this, *used, tar );
    return true;
}

void npc::activate_item( item &it )
{
    const int oldmoves = moves;
    if( it.is_tool() || it.is_food() ) {
        item_location loc( *as_character(), &it );
        it.type->invoke( this, loc, pos_bub() );
    }

    if( moves == oldmoves ) {
        // HACK: A hack to prevent debugmsgs when NPCs activate 0 move items
        // while not removing the debugmsgs for other 0 move actions
        moves--;
    }
}

void npc::heal_player( Character &patient )
{
    const map &here = get_map();

    // Avoid more than one first aid activity at a time.
    if( Character::has_activity( ACT_FIRSTAID ) ) {
        return;
    }

    int dist = rl_dist( pos_abs(), patient.pos_abs() );

    if( dist > 1 ) {
        // We need to move to the player
        update_path( patient.pos_bub() );
        move_to_next();
        return;
    }

    viewer &player_view = get_player_view();
    // Close enough to heal!
    bool u_see = player_view.sees( here, *this ) || player_view.sees( here, patient );
    if( u_see ) {
        add_msg( _( "%1$s starts healing %2$s." ), disp_name(), patient.disp_name() );
    }

    item_location used = get_healing_item( ai_cache.can_heal );
    if( used->is_null() ) {
        debugmsg( "%s tried to heal you but has no healing item", disp_name() );
        return;
    }
    if( !is_hallucination() ) {
        int charges_used = used->type->invoke( this, used, patient.pos_bub(), "heal" ).value_or( 0 );
        consume_charges( *used, charges_used );
    } else {
        pretend_heal( patient, *used );
    }
}

void npc::pretend_heal( Character &patient, item used )
{
    // you can tell that it's not real by looking at your HP though
    add_msg_if_player_sees( *this, _( "%1$s heals %2$s." ), disp_name(),
                            patient.disp_name() );
    consume_charges( used,
                     1 );     // empty hallucination's inventory to avoid spammming
    mod_moves( -get_speed() ); // consumes moves to avoid infinite loop
}

void npc::heal_self()
{
    if( has_effect( effect_asthma ) ) {
        item *treatment = nullptr;
        std::string iusage = "INHALER";

        const auto filter_use =
        [this]( const std::string & filter ) -> std::vector<item *> {
            std::vector<item *> inv_filtered = items_with( [&filter]( const item & itm )
            {
                return craft_reservation::usable_by_automation( itm ) &&
                ( itm.type->get_use( filter ) != nullptr ) && itm.ammo_sufficient( nullptr );
            } );
            return inv_filtered;
        };

        const std::vector<item *> inv_inhalers = filter_use( iusage );

        for( item *inhaler : inv_inhalers ) {
            if( treatment == nullptr ||
                treatment->ammo_remaining() > inhaler->ammo_remaining() ) {
                treatment = inhaler;
            }
        }

        if( treatment == nullptr ) {
            iusage = "OXYGEN_BOTTLE";
            const std::vector<item *> inv_oxybottles = filter_use( iusage );

            for( item *oxy_bottle : inv_oxybottles ) {
                if( treatment == nullptr ||
                    treatment->ammo_remaining( ) > oxy_bottle->ammo_remaining( ) ) {
                    treatment = oxy_bottle;
                }
            }
        }

        if( treatment != nullptr ) {
            item_location loc( *as_character(), treatment );
            treatment->get_use( iusage )->call( this, loc, pos_bub() );
            treatment->ammo_consume( treatment->ammo_required(), pos_bub(), this );
            return;
        }
    }

    // Avoid more than one first aid activity at a time.
    if( Character::has_activity( ACT_FIRSTAID ) ) {
        return;
    }

    item_location used = get_healing_item( ai_cache.can_heal );
    if( used->is_null() ) {
        debugmsg( "%s tried to heal self but has no healing item", disp_name() );
        return;
    }

    add_msg_if_player_sees( *this, _( "%1$s starts applying a %2$s." ), disp_name(), used->tname() );
    warn_about( "heal_self", 1_turns );

    int charges_used = used->type->invoke( this, used, pos_bub(), "heal" ).value_or( 0 );
    if( used->is_medication() && charges_used > 0 ) {
        consume_charges( *used, charges_used );
    }
}

void npc::use_painkiller()
{
    // First, find the best painkiller for our pain level
    item *it = most_appropriate_painkiller();

    if( it->is_null() ) {
        debugmsg( "NPC tried to use painkillers, but has none!" );
        move_pause();
    } else {
        add_msg_if_player_sees( *this, _( "%1$s takes some %2$s." ), disp_name(),
                                it->tname() );
        item_location loc = item_location( *this, it );
        const time_duration &consume_time = get_consume_time( *loc );
        mod_moves( -to_moves<int>( consume_time ) );
        consume( loc );
    }
}

// We want our food to:
// Provide enough nutrition and quench
// Not provide too much of either (don't waste food)
// Not be unhealthy
// Not have side effects
// Be eaten before it rots (favor soon-to-rot perishables)
//
// TODO: Cache the results of this, *especially* if there's nothing we want to eat.
static float rate_food( const Character &who, const item &it, int want_nutr,
                        int want_quench )
{
    const auto &food = it.get_comestible();
    if( !food ) {
        return 0.0f;
    }

    const bool can_consume_rot = who.has_trait( trait_SAPROPHAGE ) ||
                                 who.has_trait( trait_SAPROVORE );

    // Don't eat it if it's filled with parasites (saprophages/saprovores are fine with it)
    if( food->parasites && !it.has_flag( flag_NO_PARASITES ) && !can_consume_rot ) {
        return 0.0;
    }

    // TODO: Use the actual nutrition for this food, rather than the default?
    int nutr = food->get_default_nutr();
    int quench = food->quench;

    if( nutr <= 0 && quench <= 0 ) {
        // Not food - may be salt, drugs etc.
        return 0.0f;
    }

    // Don't eat medicine as food (NPC self-medication is handled in use_painkiller)
    if( food->comesttype == "MED" ) {
        return 0.0f;
    }

    // Let the player decide whether to use Marloss or Mycus foods.
    if( it.has_flag( flag_MYCUS_OK ) || it.has_flag( json_flag_MARLOSS ) ) {
        return 0.0f;
    }

    // Reject tainted/poisonous items (saprophages/saprovores can handle it)
    if( it.type->use_methods.count( "POISON" ) && !can_consume_rot ) {
        return 0.0f;
    }

    double relative_rot = it.get_relative_rot();
    float weight = 0.0f;

    if( relative_rot >= 1.0f ) {
        if( !can_consume_rot ) {
            return 0.0f;
        }
        // Saprophages/saprovores prefer rotten food
        weight = 15.0f;
    } else {
        // For non-rotten food, weight in range 1-10.
        // The closer it is to expiring, the more we should aim to eat it.
        weight = std::max( 1.0f, static_cast<float>( 10.0 * relative_rot ) );
    }

    // TODO: I feel like we should exclude *really* un-fun foods (flour, hot sauce, etc)
    //       rather than discount them. Eating cooked liver is fine, eating raw flour... :/
    //       Likewise, *fun* foods should be boosted in attractiveness.
    if( it.get_comestible_fun() < 0 ) {
        // This helps to avoid eating stuff like flour
        weight /= ( -it.get_comestible_fun() ) + 1;
    }

    // NPCs will avoid unhealthy foods.
    if( food->healthy < 0 ) {
        weight /= ( -food->healthy ) + 1;
    }

    // Avoid wasting quench values unless it's about to rot away
    if( relative_rot < 0.9f && quench > want_quench ) {
        // TODO: This can remove a food as a candidate entirely, which means
        //       an NPC could avoid eating a slightly hydrating but calorie-dense
        //       food because they're "not thirsty".
        weight -= ( 1.0f - relative_rot ) * ( quench - want_quench );
    }

    if( quench < 0 && want_quench > 0 && want_nutr < want_quench ) {
        // Avoid stuff that makes us thirsty when we're more thirsty than hungry
        weight = weight * want_nutr / want_quench;
    }

    if( nutr > want_nutr ) {

        // Discount fresh foods that are bigger than our hunger.
        if( relative_rot < 0.9f ) {
            weight /= nutr - want_nutr;
        }
    }

    // NPCs won't eat poison food unless it's only a little poisoned
    if( it.poison > 0 ) {
        weight -= it.poison;
    }

    // Quench surplus and other penalties can make weight negative for
    // calorie-positive food. Floor at a small positive value so the NPC
    // still eats it as a last resort instead of starving.
    if( nutr > 0 && weight < 0.01f ) {
        weight = 0.01f;
    }

    return weight;
}

// cup's volume over its consume time; one sip a turn leaves the NPC free to react
units::volume npc::sip_of_water() const
{
    const item cup( itype_water_clean, calendar::turn, 1 );
    return cup.volume() / std::max( 1, to_seconds<int>( get_consume_time( cup ) ) );
}

static int sip_moves()
{
    return to_moves<int>( 1_turns );
}

units::volume npc::drinkable_part( const units::volume &serving ) const
{
    if( can_stomach( serving ) ) {
        return serving;
    }
    // drink without a container is cut to what still fits; an item's charge is whole or
    // nothing, which will_eat decides
    const units::volume room = stomach.room_before_engorged( *this, has_calorie_deficit() );
    return room > 0_ml && can_stomach( room ) ? room : 0_ml;
}

void npc::refuse_camp_meal()
{
    complaints.insert_or_assign( "camp_meal_refused", calendar::turn );
}

bool npc::consume_food_from_camp( consume_filter filter )
{
    Character &player_character = get_player_character();
    std::optional<basecamp *> potential_bc;
    for( const tripoint_abs_omt &camp_pos : player_character.camps ) {
        if( rl_dist( camp_pos.xy(), pos_abs_omt().xy() ) < 3 ) {
            potential_bc = overmap_buffer.find_camp( camp_pos.xy() );
            if( potential_bc ) {
                break;
            }
        }
    }
    if( !potential_bc ) {
        return false;
    }
    basecamp *bcp = *potential_bc;

    // Handle water -- route through stomach so thirst decreases naturally.
    // Skipped when food_only is set (eat_food executor must not satisfy thirst).
    if( filter != consume_filter::food_only &&
        get_thirst() > 40 && bcp->has_water() && bcp->allowed_access_by( *this, true ) ) {
        const units::volume want = std::max( 0_ml,
                                             units::from_milliliter( get_thirst() * 5 ) );
        const units::volume intake = std::min( want, drinkable_part( sip_of_water() ) );
        if( intake > 0_ml ) {
            stomach.ingest( { intake, 0_ml, {} } );
            mod_moves( -sip_moves() );
            complain_about( "camp_water_thanks", 1_hours,
                            chat_snippets().snip_camp_water_thanks.translated(), false );
            return true;
        }
    }

    // Handle food (skipped in drink_only mode, and once no more food fits, as at a meal's end).
    if( filter == consume_filter::drink_only || !intake_fits( need_goal_id::eat_food ) ) {
        return false;
    }
    int current_kcals = get_stored_kcal() + stomach.get_calories() + guts.get_calories();
    int kcal_threshold = get_healthy_kcal() * 19 / 20;
    const bool routine_meal = get_hunger() > NPC_HUNGER_CONSUME;
    if( ( routine_meal || ( ( get_hunger() > 0 || has_calorie_deficit() ) &&
                            current_kcals < kcal_threshold ) ) && bcp->allowed_access_by( *this ) ) {
        // Try to eat a bit more than the bare minimum so that we're not eating every 5 minutes
        // but also don't try to eat a week's worth of food in one sitting
        int desired_kcals = std::min( static_cast<int>( base_metabolic_rate ), std::max( 0,
                                      kcal_threshold + 100 - current_kcals ) );
        if( routine_meal ) {
            desired_kcals = std::max( desired_kcals, camp_routine_meal_kcal );
        }
        int kcals_to_eat = std::min( desired_kcals, bcp->get_owner()->food_supply().kcal() );

        if( kcals_to_eat > 0 ) {
            // refused meal isn't served again for a while; NPC turns to its other food
            if( !complaint_due( "camp_meal_refused", 1_hours ) ) {
                return false;
            }
            // portion the NPC would refuse is never taken from the larder
            nutrients portion;
            portion.calories = kcals_to_eat * 1000;
            if( !will_eat( bcp->make_fake_food( portion ) ).success() ) {
                return false;
            }
            return start_meal( camp_meal_activity_actor( bcp->camp_omt_pos(), kcals_to_eat ) );
        } else {
            // We need food but there's none to eat :(
            complain_about( "camp_larder_empty", 1_hours,
                            chat_snippets().snip_camp_larder_empty.translated(), false );
            return false;
        }
    }

    return false;
}

// need's own filter, cheap enough to run before any scoring
static bool need_accepts( const item &it, const npc::need_goal_id id )
{
    if( !it.is_food() ) {
        return false;
    }
    const cata::value_ptr<islot_comestible> &com = it.get_comestible();
    if( !com ) {
        return false;
    }
    switch( id ) {
        case npc::need_goal_id::eat_food:
            return com->get_default_nutr() > 0;
        case npc::need_goal_id::drink_water:
            return com->quench > 0;
        case npc::need_goal_id::regulate_temperature:
        case npc::need_goal_id::go_to_sleep:
            break;
    }
    return false;
}

bool npc::can_satisfy( const item &it, const need_goal_id id ) const
{
    return need_accepts( it, id ) && will_eat( it ).success();
}

namespace
{
// filter's needs that more intake still fits
struct fitting_needs {
    bool food = false;
    bool drink = false;

    bool any() const {
        return food || drink;
    }
    bool accept( const item &it ) const {
        return ( food && need_accepts( it, npc::need_goal_id::eat_food ) ) ||
               ( drink && need_accepts( it, npc::need_goal_id::drink_water ) );
    }
};
} // namespace

static fitting_needs fitting_needs_of( const npc &guy, const npc::consume_filter filter )
{
    fitting_needs needs;
    needs.food = filter != npc::consume_filter::drink_only &&
                 guy.intake_fits( npc::need_goal_id::eat_food );
    needs.drink = filter != npc::consume_filter::food_only &&
                  guy.intake_fits( npc::need_goal_id::drink_water );
    return needs;
}

std::pair<int, int> npc::consume_wants( const consume_filter filter ) const
{
    int want_hunger = std::max( 0, get_hunger() );
    // When calorically starving but not short-term hungry (just ate but still
    // underweight), force a minimum hunger signal so rate_food scores food > 0.
    if( want_hunger == 0 && has_calorie_deficit() ) {
        want_hunger = 100;
    }
    // food_only: hunger at least 100, thirst ignored. drink_only: hunger ignored.
    if( filter == consume_filter::food_only ) {
        want_hunger = std::max( want_hunger, 100 );
    } else if( filter == consume_filter::drink_only ) {
        want_hunger = 0;
    }
    const int want_quench = filter == consume_filter::food_only ? 0 : std::max( 0, get_thirst() );
    return { want_hunger, want_quench };
}

npc::take_kind npc::take_kind_for( const item_location &loc )
{
    return loc.has_parent() && loc->made_of( phase_id::LIQUID ) ? take_kind::drink_extract :
           take_kind::whole;
}

bool npc::may_take( const item_location &loc ) const
{
    return may_use_source( loc, take_kind_for( loc ) );
}

bool npc::intake_fits( const need_goal_id id ) const
{
    if( !needs_food() || !can_stomach( 1_ml ) ) {
        return false;
    }
    switch( id ) {
        case need_goal_id::drink_water:
            return get_thirst() > 0 && drinkable_part( sip_of_water() ) > 0_ml;
        case need_goal_id::eat_food:
            // meal in the stomach ends it, whatever hunger says before the next body update
            return !stomach.holds_a_meal( *this );
        case need_goal_id::regulate_temperature:
        case need_goal_id::go_to_sleep:
            break;
    }
    return false;
}

bool npc::intake_useful( const need_goal_id id ) const
{
    if( !intake_fits( id ) ) {
        return false;
    }
    switch( id ) {
        case need_goal_id::drink_water:
            // adjusted thirst already subtracts water waiting in the stomach
            return get_thirst() > npc_thirst_act_level;
        case need_goal_id::eat_food:
            return get_hunger() > NPC_HUNGER_CONSUME || calories_short( *this );
        case need_goal_id::regulate_temperature:
        case need_goal_id::go_to_sleep:
            break;
    }
    return false;
}

bool npc::may_use_source( const item_location &loc, const take_kind take ) const
{
    if( !loc || !craft_reservation::usable_by_automation( *loc ) ) {
        return false;
    }
    if( loc.where_recursive() == item_location::type::character ) {
        return true;
    }
    const map &here = get_map();
    const tripoint_bub_ms p = loc.pos_bub( here );
    if( is_no_go_position( here.get_abs( p ) ) ) {
        return false;
    }
    if( is_player_ally() && g->check_zone( zone_type_NO_NPC_PICKUP, p ) ) {
        return false;
    }
    item_location top = loc;
    while( true ) {
        if( !would_take_that( *top, p, take ) ) {
            return false;
        }
        if( !top.has_parent() ) {
            break;
        }
        top = top.parent_item();
    }
    // ground items under a vehicle aren't its cargo
    const vehicle_cursor *cargo = top.where() == item_location::type::vehicle ? top.veh_cursor() :
                                  nullptr;
    return cargo == nullptr || would_take_that( cargo->veh, p, take );
}

bool npc::may_eat_from( const item_location &loc ) const
{
    return may_take( loc ) &&
           ( can_satisfy( *loc, need_goal_id::eat_food ) || can_satisfy( *loc, need_goal_id::drink_water ) );
}

bool npc::consume_food( consume_filter filter )
{
    // meal's worth ends a meal on every path, not only under the executor
    const fitting_needs fitting = fitting_needs_of( *this, filter );
    if( !fitting.any() ) {
        return false;
    }
    const std::pair<int, int> wants = consume_wants( filter );
    const int want_hunger = wants.first;
    const int want_quench = wants.second;
    std::vector<item_location> inv_food = cache_get_items_with( "is_food", &item::is_food );
    // Eating consumes the item it names, so per-item predicate is the right one
    inv_food.erase( std::remove_if( inv_food.begin(), inv_food.end(),
    [this, &fitting]( const item_location & loc ) {
        return !fitting.accept( *loc ) || !may_take( loc );
    } ), inv_food.end() );

    // will_eat is costly: rate all, then ask it best first
    std::vector<std::pair<float, item_location>> rated;
    for( const item_location &food_item : inv_food ) {
        const float weight = rate_food( *this, *food_item, want_hunger, want_quench );
        if( weight > 0.0f ) {
            rated.emplace_back( weight, food_item );
        }
    }
    std::stable_sort( rated.begin(), rated.end(), []( const auto & a, const auto & b ) {
        return a.first > b.first;
    } );
    for( const std::pair<float, item_location> &candidate : rated ) {
        if( will_eat( *candidate.second ).success() ) {
            return start_eating( candidate.second );
        }
    }
    return false;
}

void npc::mug_player( Character &mark )
{
    const map &here = get_map();

    if( mark.is_armed() ) {
        make_angry();
    }

    if( rl_dist( pos_bub(), mark.pos_bub() ) > 1 ) { // We have to travel
        update_path( mark.pos_bub() );
        move_to_next();
        return;
    }

    Character &player_character = get_player_character();
    const bool u_see =
        player_character.sees( here, *this ) || player_character.sees( here, mark );
    if( mark.cash > 0 ) {
        if( !is_hallucination() ) { // hallucinations can't take items
            cash += mark.cash;
            mark.cash = 0;
        }
        set_moves( 0 );
        // Describe the action
        if( mark.is_npc() ) {
            if( u_see ) {
                add_msg( _( "%1$s takes %2$s's money!" ), get_name(), mark.get_name() );
            }
        } else {
            add_msg( m_bad, _( "%s takes your money!" ), get_name() );
        }
        return;
    }

    // We already have their money; take some goodies!
    // value_mod affects at what point we "take the money and run"
    // A lower value means we'll take more stuff
    double value_mod = 1 - ( ( 10 - personality.bravery ) * .05 ) -
                       ( ( 10 - personality.aggression ) * .04 ) -
                       ( ( 10 - personality.collector ) * .06 );
    if( !mark.is_npc() ) {
        value_mod += ( op_of_u.fear * .08 );
        value_mod -= ( ( 8 - op_of_u.value ) * .07 );
    }
    double best_value = minimum_item_value() * value_mod;
    item *to_steal = nullptr;
    std::vector<const item *> pseudo_items = mark.get_pseudo_items();
    const auto inv_valuables = mark.items_with( [this, pseudo_items]( const item & itm ) {
        return std::find( pseudo_items.begin(), pseudo_items.end(), &itm ) == pseudo_items.end() &&
               !craft_reservation::contains_reserved( itm ) &&
               !itm.has_flag( flag_INTEGRATED ) && !itm.has_flag( flag_NO_TAKEOFF ) && value( itm ) > 0;
    } );
    for( item *it : inv_valuables ) {
        item &front_stack = *it; // is this safe?
        if( value( front_stack ) >= best_value && can_pickVolume( front_stack, true ) &&
            can_pickWeight( front_stack, true ) ) {
            best_value = value( front_stack );
            to_steal = &front_stack;
        }
    }
    if( to_steal == nullptr ) { // Didn't find anything worthwhile!
        set_attitude( NPCATT_FLEE_TEMP );
        if( !one_in( 3 ) ) {
            say( chat_snippets().snip_done_mugging.translated() );
        }
        mod_moves( -get_speed() );
        return;
    }
    item stolen;
    if( !is_hallucination() ) {
        stolen = mark.i_rem( to_steal );
        i_add( stolen );
    }
    if( mark.is_npc() ) {
        if( u_see ) {
            add_msg( _( "%1$s takes %2$s's %3$s." ), get_name(), mark.get_name(),
                     stolen.tname() );
        }
    } else {
        add_msg( m_bad, _( "%1$s takes your %2$s." ), get_name(), stolen.tname() );
    }
    mod_moves( -get_speed() );
    if( !mark.is_npc() ) {
        op_of_u.value -= rng( 0, 1 );  // Decrease the value of the player
    }
}

void npc::look_for_player( const Character &sought )
{
    complain_about( "look_for_player", 5_minutes,
                    chat_snippets().snip_wait.translated(), false );
    update_path( sought.pos_bub() );
    move_to_next();
    // The part below is not implemented properly
    /*
    if( sees( sought ) ) {
        move_pause();
        return;
    }

    if (!path.empty()) {
        const tripoint &dest = path[path.size() - 1];
        if( !sees( dest ) ) {
            move_to_next();
            return;
        }
        path.clear();
    }
    std::vector<point> possibilities;
    for (int x = 1; x < MAPSIZE_X; x += 11) { // 1, 12, 23, 34
        for (int y = 1; y < MAPSIZE_Y; y += 11) {
            if( sees( x, y ) ) {
                possibilities.push_back(point(x, y));
            }
        }
    }
    if (possibilities.empty()) { // We see all the spots we'd like to check!
        say("<wait>");
        move_pause();
    } else {
        if (one_in(6)) {
            say("<wait>");
        }
        update_path( tripoint( random_entry( possibilities ), posz() ) );
        move_to_next();
    }
    */
}

bool npc::saw_player_recently() const
{
    return last_player_seen_pos && get_map().inbounds( *last_player_seen_pos ) &&
           last_seen_player_turn > 0;
}

bool npc::has_omt_destination() const
{
    return goal != no_goal_point;
}

void npc::reach_omt_destination()
{
    if( radio_meeting::handle_traveler_arrival( *this ) ||
        radio_meeting::handle_camp_arrival( *this ) ) {
        return;
    }
    if( !omt_path.empty() ) {
        omt_path.clear();
    }
    map &here = get_map();
    if( is_travelling() ) {
        const bool radio_arrival = std::any_of( chatbin.missions_assigned.begin(),
        chatbin.missions_assigned.end(), [&]( const ::mission *quest ) {
            return quest && quest->in_progress() && quest->get_radio_meeting() &&
                   quest->get_radio_meeting()->waiting_tile == goal;
        } );
        guard_pos = pos_abs();
        goal = no_goal_point;
        if( is_player_ally() ) {
            Character &player_character = get_player_character();
            talk_function::assign_guard( *this );
            if( rl_dist( player_character.pos_bub(), pos_bub() ) > SEEX * 2 ) {
                if( player_character.cache_has_item_with_flag( flag_TWO_WAY_RADIO,
                        true ) &&
                    cache_has_item_with_flag( flag_TWO_WAY_RADIO, true ) ) {
                    add_msg_if_player_sees(
                        pos_bub(), m_info,
                        _( "From your two-way radio you hear %s reporting in, "
                           "'I've arrived, boss!'" ),
                        disp_name() );
                }
            }
        } else {
            // for now - they just travel to a nearby place they want as a base
            // and chill there indefinitely, the plan is to add systems for them to
            // build up their base, then go out on looting missions, then return to
            // base afterwards.
            set_mission( NPC_MISSION_GUARD );
            if( !radio_arrival && !needs.empty() && needs[0] == need_safety ) {
                // we found our base.
                base_location = pos_abs_omt();
            }
        }
        return;
    }
    // Guarding NPCs want a specific point, not just an overmap tile
    // Rest stops having a goal after reaching it
    if( !( is_guarding() || is_patrolling() ) ) {
        goal = no_goal_point;
        return;
    }
    // If we are guarding, remember our position in case we get forcibly moved
    goal = pos_abs_omt();
    if( guard_pos && *guard_pos == pos_abs() ) {
        // This is the specific point
        return;
    }

    if( path.size() > 1 ) {
        // No point recalculating the path to get home
        move_to_next();
    } else if( guard_pos ) {
        update_path( here.get_bub( *guard_pos ) );
        move_to_next();
    } else {
        guard_pos = pos_abs();
    }
}

void npc::set_omt_destination()
{
    if( radio_meeting::has_traveler_order( *this ) || radio_meeting::has_camp_order( *this ) ) {
        return;
    }
    /* TODO: Make NPCs' movement more intelligent.
     * Right now this function just makes them attempt to address their needs:
     *  if we need ammo, go to a gun store, if we need food, go to a grocery
     * store, and if we don't have any needs, pick a random spot. What it SHOULD
     * do is that, if there's time; but also look at our mission and our faction
     * to determine more meaningful actions, such as attacking a rival faction's
     * base, or meeting up with someone friendly.  NPCs should also attempt to
     * reach safety before nightfall, and possibly similar goals. Also, NPCs
     * should be able to assign themselves missions like "break into that lab" or
     * "map that river bank."
     */
    if( is_stationary( true ) ) {
        guard_current_pos();
        return;
    }

    tripoint_abs_omt surface_omt_loc = pos_abs_omt();
    // We need that, otherwise find_closest won't work properly
    surface_omt_loc.z() = 0;

    remove_value( weapon_trip_goal );
    decide_needs();
    if( needs.empty() ) { // We don't need anything in particular.
        needs.push_back( need_none );

        // also, don't bother looking if the CITY_SIZE is 0, just go somewhere at
        // random
        const int city_size = get_option<int>( "CITY_SIZE" );
        if( city_size == 0 ) {
            goal = surface_omt_loc + point( rng( -90, 90 ), rng( -90, 90 ) );
            return;
        }
    }

    std::string dest_type;
    for( const npc_need &fulfill : needs ) {
        auto cache_iter = goal_cache.find( fulfill );
        if( cache_iter != goal_cache.end() &&
            cache_iter->second.omt_loc == surface_omt_loc ) {
            goal = cache_iter->second.goal;
        } else {
            // look for the closest occurrence of any of that locations terrain types
            omt_find_params find_params;
            for( const oter_type_str_id &elem :
                 get_location_for( fulfill )->get_all_terrains() ) {
                std::pair<std::string, ot_match_type> temp_pair;
                temp_pair.first = elem.str();
                temp_pair.second = ot_match_type::type;
                find_params.types.push_back( temp_pair );
            }
            // note: no shuffle of `find_params.types` is needed, because
            // `find_closest` disregards `types` order anyway, and already returns
            // random result among those having equal minimal distance
            find_params.search_range = 75;
            find_params.existing_only = false;
            // force finding goal on the same zlevel (for random spawned NPCs that's
            // z=0), otherwise we may target unreachable overmap tiles (no ramp
            // up/down) which makes overmap_buffer.get_travel_path waste a lot of time
            find_params.min_z = surface_omt_loc.z();
            find_params.max_z = surface_omt_loc.z();
            goal = overmap_buffer.find_closest( surface_omt_loc, find_params );
            npc_need_goal_cache &cache = goal_cache[fulfill];
            cache.goal = goal;
            cache.omt_loc = surface_omt_loc;
        }
        omt_path.clear();
        if( !goal.is_invalid() ) {
            omt_path = overmap_buffer
                       .get_travel_path( surface_omt_loc, goal,
                                         overmap_path_params::for_npc() )
                       .points;
        }
        if( !omt_path.empty() ) {
            if( fulfill == need_weapon && mission == NPC_MISSION_NULL && !is_player_ally() &&
                !assigned_camp && !has_active_operation_duty() ) {
                set_value( weapon_trip_goal, goal.to_string() );
            }
            dest_type = overmap_buffer.ter( goal )->get_type_id().str();
            break;
        }
    }

    // couldn't find any places to go, so go somewhere.
    if( goal.is_invalid() || omt_path.empty() ) {
        goal = surface_omt_loc + point( rng( -90, 90 ), rng( -90, 90 ) );
        omt_path = overmap_buffer
                   .get_travel_path( surface_omt_loc, goal,
                                     overmap_path_params::for_npc() )
                   .points;
        // try one more time
        if( omt_path.empty() ) {
            goal = surface_omt_loc + point( rng( -90, 90 ), rng( -90, 90 ) );
            omt_path = overmap_buffer
                       .get_travel_path( surface_omt_loc, goal,
                                         overmap_path_params::for_npc() )
                       .points;
        }
        if( omt_path.empty() ) {
            goal = no_goal_point;
        }
        return;
    }

    DebugLog( D_INFO, DC_ALL ) << "npc::set_omt_destination - new goal for NPC ["
                               << get_name() << "] with ["
                               << get_need_str_id( needs.front() ) << "] is ["
                               << dest_type << "] in " << goal.to_string() << ".";
}

void npc::go_to_omt_destination( const std::function<bool(
                                     const std::vector<tripoint_bub_ms> & )> &path_validator )
{
    if( ai_cache.guard_pos && pos_abs() == *ai_cache.guard_pos &&
        !has_hostile_home_return_order( *this ) ) {
        path.clear();
        ai_cache.guard_pos = std::nullopt;
        move_pause();
        return;
    }
    if( goal == no_goal_point || omt_path.empty() ) {
        add_msg_debug( debugmode::DF_NPC, "npc::go_to_destination with no goal" );
        move_pause();
        reach_omt_destination();
        return;
    }
    const tripoint_abs_omt omt_pos = pos_abs_omt();
    if( goal == omt_pos ) {
        // We're at our desired map square!  Pause to keep the NPC infinite loop
        // counter happy
        move_pause();
        reach_omt_destination();
        return;
    }
    if( radio_meeting::move_between_floors( *this ) ) {
        return;
    }
    if( prepare_omt_destination_path( path_validator ) ) {
        if( radio_meeting::detour_outbound_camp_step( *this ) ) {
            move_pause();
        } else {
            if( !path_validator && !path.empty() &&
                has_hostile_travel_order( *this, hostile_travel_leg::approach ) ) {
                npc_tactics::skirt_window( *this, path.back() );
            }
            move_to_next();
        }
        return;
    }
    if( !omt_path.empty() ) {
        const point_rel_omt difference = omt_path.back().xy() - omt_pos.xy();
        if( difference.x() > 3 || difference.x() < -3 ||
            difference.y() > 3 || difference.y() < -3 ) {
            // Preserve the ordinary owner's wandering recovery. A caller
            // merely preparing a validated step cannot replace its order.
            if( !is_player_ally() ) {
                set_omt_destination();
            } else {
                talk_function::assign_guard( *this );
            }
            return;
        }
    }
    move_pause();
}

bool npc::prepare_omt_destination_path( const std::function<bool(
        const std::vector<tripoint_bub_ms> & )> &path_validator )
{
    map &here = get_map();
    const tripoint_abs_omt omt_pos = pos_abs_omt();
    if( goal == no_goal_point || goal == omt_pos || omt_path.empty() ) {
        return false;
    }
    if( !path_validator && !path.empty() ) {
        // Preserve ordinary cached navigation without imposing a new contract.
        return true;
    }
    if( omt_path.back() == omt_pos ) {
        omt_path.pop_back();
    }
    if( omt_path.empty() ) {
        return false;
    }
    const point_rel_omt difference = omt_path.back().xy() - omt_pos.xy();
    if( difference.x() > 3 || difference.x() < -3 ||
        difference.y() > 3 || difference.y() < -3 ) {
        return false;
    }
    tripoint_bub_ms centre =
        here.get_bub( project_to<coords::ms>( omt_path.back() ) ) + point( SEEX, SEEY );
    const bool outside = !here.inbounds( centre );
    // map::route clips out-of-bounds targets. Apply its same boundary when
    // checking whether a validated cached route belongs to this waypoint.
    here.clip_to_bounds( centre );
    const bool exact_boundary = outside && ( has_follower_travel_order( *this ) ||
                                radio_meeting::owns_travel_goal( *this ) ||
                                has_hostile_travel_order( *this,
                                        hostile_travel_leg::approach ) ||
                                has_hostile_home_return_order( *this ) ||
                                bandit_live_world::active_hostile_withdrawal_site_for(
                                    overmap_buffer.global_state.bandit_live_world, getID() ) );
    const pathfinding_target destination = pathfinding_target::radius( centre, exact_boundary ? 0 : 2 );
    if( path_validator && !path.empty() && !destination.contains( path.back() ) ) {
        path.clear();
    }
    if( path.empty() ) {
        bandit_live_world_probe::scoped_loaded_covert_local_path_solve path_solve_probe;
        path = here.route( *this, destination );
        add_msg_debug( debugmode::DF_NPC, "%s going %s->%s", get_name(),
                       omt_pos.to_string_writable(), goal.to_string_writable() );
    }
    if( path_validator ) {
        // As in move_to_next, validate the next physical tile, not the origin.
        while( !path.empty() && path.front() == pos_bub() ) {
            path.erase( path.begin() );
        }
        if( !path.empty() && !path_validator( path ) ) {
            path.clear();
        }
    }
    return !path.empty();
}

void npc::guard_current_pos()
{
    goal = pos_abs_omt();
    set_guard_pos( pos_abs() );
}

std::string npc_action_name( npc_action action )
{
    switch( action ) {
        case npc_undecided:
            return "Undecided";
        case npc_pause:
            return "Pause";
        case npc_worker_downtime:
            return "Relaxing";
        case npc_reload:
            return "Reload";
        case npc_investigate_sound:
            return "Investigate sound";
        case npc_return_to_guard_pos:
            return "Returning to guard position";
        case npc_sleep:
            return "Sleep";
        case npc_pickup:
            return "Pick up items";
        case npc_heal:
            return "Heal self";
        case npc_use_painkiller:
            return "Use painkillers";
        case npc_drop_items:
            return "Drop items";
        case npc_disengage:
            return "Disengage";
        case npc_flee:
            return "Flee";
        case npc_melee:
            return "Melee";
        case npc_reach_attack:
            return "Reach attack";
        case npc_aim:
            return "Aim";
        case npc_shoot:
            return "Shoot";
        case npc_look_for_player:
            return "Look for player";
        case npc_heal_player:
            return "Heal player or ally";
        case npc_follow_player:
            return "Follow player";
        case npc_follow_embarked:
            return "Follow player (embarked)";
        case npc_talk_to_player:
            return "Talk to player";
        case npc_mug_player:
            return "Mug player";
        case npc_goto_destination:
            return "Go to destination";
        case npc_avoid_friendly_fire:
            return "Avoid friendly fire";
        case npc_escape_explosion:
            return "Escape explosion";
        case npc_player_activity:
            return "Performing activity";
        case npc_noop:
            return "Do nothing";
        case npc_check_sighting:
            return "Check last sighting";
        case npc_approach_enemy:
            return "Approach enemy";
        case npc_do_attack:
            return "Attack";
        case npc_goto_to_this_pos:
            return "Go to position";
        case num_npc_actions:
            return "Unnamed action";
    }

    return "Unnamed action";
}

void print_action( const char *prepend, npc_action action )
{
    if( action != npc_undecided ) {
        add_msg_debug( debugmode::DF_NPC, prepend, npc_action_name( action ) );
    }
}

const Creature *npc::current_target() const
{
    // TODO: Arguably we should return a shared_ptr to ensure that the returned
    // object stays alive while the caller uses it.  Not doing that for now.
    return ai_cache.target.lock().get();
}

// NOLINTNEXTLINE(readability-make-member-function-const)
Creature *npc::current_target()
{
    // TODO: As above.
    return ai_cache.target.lock().get();
}

const Creature *npc::current_ally() const
{
    // TODO: Arguably we should return a shared_ptr to ensure that the returned
    // object stays alive while the caller uses it.  Not doing that for now.
    return ai_cache.ally.lock().get();
}

// NOLINTNEXTLINE(readability-make-member-function-const)
Creature *npc::current_ally()
{
    // TODO: As above.
    return ai_cache.ally.lock().get();
}

// Maybe TODO: Move to Character method and use map methods
static bodypart_id bp_affected( npc &who, const efftype_id &effect_type )
{
    bodypart_id ret;
    int highest_intensity = INT_MIN;
    for( const bodypart_id &bp : who.get_all_body_parts() ) {
        const effect &eff = who.get_effect( effect_type, bp );
        if( !eff.is_null() && eff.get_intensity() > highest_intensity ) {
            ret = bp;
            highest_intensity = eff.get_intensity();
        }
    }

    return ret;
}

std::string npc::distance_string( int range ) const
{
    if( range < 6 ) {
        return chat_snippets().snip_danger_close_distance.translated();
    } else if( range < 11 ) {
        return chat_snippets().snip_close_distance.translated();
    } else if( range < 26 ) {
        return chat_snippets().snip_medium_distance.translated();
    } else {
        return chat_snippets().snip_far_distance.translated();
    }
}

void npc::warn_about( const std::string &type, const time_duration &d,
                      const std::string &name, int range,
                      const tripoint_bub_ms &danger_pos )
{
    std::string snip;
    sounds::sound_t spriority = sounds::sound_t::alert;
    if( type == "monster" ) {
        snip = is_enemy() ? chat_snippets().snip_monster_warning_h.translated()
               : chat_snippets().snip_monster_warning.translated();
    } else if( type == "explosion" ) {
        snip = is_enemy() ? chat_snippets().snip_fire_in_the_hole_h.translated()
               : chat_snippets().snip_fire_in_the_hole.translated();
    } else if( type == "general_danger" ) {
        snip = is_enemy() ? chat_snippets().snip_general_danger_h.translated()
               : chat_snippets().snip_general_danger.translated();
        spriority = sounds::sound_t::speech;
    } else if( type == "relax" ) {
        snip = is_enemy() ? chat_snippets().snip_its_safe_h.translated()
               : chat_snippets().snip_its_safe.translated();
        spriority = sounds::sound_t::speech;
    } else if( type == "kill_npc" ) {
        snip = is_enemy() ? chat_snippets().snip_kill_npc_h.translated()
               : chat_snippets().snip_kill_npc.translated();
    } else if( type == "kill_player" ) {
        snip = is_enemy() ? chat_snippets().snip_kill_player_h.translated() : "";
    } else if( type == "run_away" ) {
        snip = chat_snippets().snip_run_away.translated();
    } else if( type == "cant_flee" ) {
        snip = chat_snippets().snip_cant_flee.translated();
    } else if( type == "fire_bad" ) {
        snip = chat_snippets().snip_fire_bad.translated();
    } else if( type == "speech_noise" && !has_trait( trait_IGNORE_SOUND ) ) {
        snip = chat_snippets().snip_speech_warning.translated();
        spriority = sounds::sound_t::speech;
    } else if( type == "combat_noise" && !has_trait( trait_IGNORE_SOUND ) ) {
        snip = chat_snippets().snip_combat_noise_warning.translated();
        spriority = sounds::sound_t::speech;
    } else if( type == "movement_noise" && !has_trait( trait_IGNORE_SOUND ) ) {
        snip = chat_snippets().snip_movement_noise_warning.translated();
        spriority = sounds::sound_t::speech;
    } else if( type == "heal_self" ) {
        snip = chat_snippets().snip_heal_self.translated();
        spriority = sounds::sound_t::speech;
    } else {
        return;
    }
    const std::string warning_name = "warning_" + type + name;
    if( name.empty() ) {
        complain_about( warning_name, d, snip, is_enemy(), spriority );
    } else {
        const std::string range_str =
            range < 1 ? "<punc>"
            : string_format(
                _( " %s, %s" ),
                direction_name( direction_from( pos_bub(), danger_pos ) ),
                distance_string( range ) );
        const std::string speech =
            string_format( _( "%s %s%s" ), snip, _( name ), range_str );
        complain_about( warning_name, d, speech, is_enemy(), spriority );
    }
}

bool npc::complain_about( const std::string &issue, const time_duration &dur,
                          const std::string &speech, const bool force,
                          const sounds::sound_t priority )
{
    // Don't wake player up with non-serious complaints
    // Stop complaining while asleep
    const bool do_complain =
        force || ( rules.has_flag( ally_rule::allow_complain ) &&
                   !get_player_character().in_sleep_state() && !in_sleep_state() );

    if( complaint_due( issue, dur ) && do_complain ) {
        say( speech, priority );
        complaints.insert_or_assign( issue, calendar::turn );
        return true;
    }
    return false;
}

bool npc::complain()
{
    const map &here = get_map();

    static const std::string infected_string = "infected";
    static const std::string sleepiness_string = "sleepiness";
    static const std::string bite_string = "bite";
    static const std::string bleed_string = "bleed";
    static const std::string hypovolemia_string = "hypovolemia";
    static const std::string radiation_string = "radiation";
    static const std::string hunger_string = "hunger";
    static const std::string thirst_string = "thirst";
    static const std::string water_out_of_reach_string = "water_out_of_reach";
    static const std::string food_out_of_reach_string = "food_out_of_reach";

    if( !is_player_ally() || !get_player_view().sees( here, *this ) ) {
        return false;
    }

    // When infected, complain every (4-intensity) hours
    // At intensity 3, ignore player wanting us to shut up
    if( has_effect( effect_infected ) ) {
        const bodypart_id &bp =  bp_affected( *this, effect_infected );
        const effect &eff = get_effect( effect_infected, bp );
        int intensity = eff.get_intensity();
        std::string talktag = chat_snippets().snip_wound_infected.translated();
        parse_tags( talktag, get_player_character(), *this );
        const std::string speech = string_format( talktag, body_part_name( bp ) );
        if( complain_about( infected_string,
                            time_duration::from_hours( 4 - intensity ), speech,
                            intensity >= 3 ) ) {
            // Only one complaint per turn
            return true;
        }
    }

    // When bitten, complain every hour, but respect restrictions
    if( has_effect( effect_bite ) ) {
        const bodypart_id &bp =  bp_affected( *this, effect_bite );
        std::string talktag = chat_snippets().snip_wound_bite.translated();
        parse_tags( talktag, get_player_character(), *this );
        const std::string speech = string_format( talktag, body_part_name( bp ) );
        if( complain_about( bite_string, 1_hours, speech ) ) {
            return true;
        }
    }

    // When tired, complain every 30 minutes
    // If massively tired, ignore restrictions
    if( get_sleepiness() > sleepiness_levels::TIRED &&
        complain_about(
            sleepiness_string, 30_minutes, chat_snippets().snip_yawn.translated(),
            get_sleepiness() > sleepiness_levels::MASSIVE_SLEEPINESS - 100 ) ) {
        return true;
    }

    // Radiation every 10 minutes
    if( get_rad() > 90 ) {
        activate_bionic_by_id( bio_radscrubber );
        std::string speech = chat_snippets().snip_radiation_sickness.translated();
        if( complain_about( radiation_string, 10_minutes, speech, get_rad() > 150 ) ) {
            return true;
        }
    } else if( !get_rad() ) {
        deactivate_bionic_by_id( bio_radscrubber );
    }

    // Hunger and thirst complaints only fire when NPC has food needs
    if( needs_food() ) {
        // food in sight, but obligations keep NPC from going: it says it's hungry
        if( complaint_due( food_out_of_reach_string, 30_minutes ) ) {
            behavior::character_oracle_t oracle( this );
            if( oracle.needs_food_badly( "" ) == behavior::status_t::running ) {
                const npc_need_view food = best_need_view( need_goal_id::eat_food );
                if( food.kind == npc_option_kind::actual && !food.eligible() &&
                    complain_about( food_out_of_reach_string, 30_minutes,
                                    chat_snippets().snip_hungry.translated() ) ) {
                    complaints.insert_or_assign( hunger_string, calendar::turn );
                    return true;
                }
            }
        }

        // Hunger every 3-6 hours
        // Complaint frequency scales with hunger level
        if( get_hunger() > NPC_HUNGER_COMPLAIN &&
            complain_about( hunger_string,
                            std::max( 3_hours, time_duration::from_minutes( 60 * 8 - get_hunger() ) ),
                            chat_snippets().snip_hungry.translated() ) ) {
            return true;
        }

        // water in sight, but obligations keep the NPC from going: ask for a stop
        if( complaint_due( water_out_of_reach_string, 30_minutes ) ) {
            behavior::character_oracle_t oracle( this );
            if( oracle.needs_water_badly( "" ) == behavior::status_t::running ) {
                const npc_need_view water = best_need_view( need_goal_id::drink_water );
                if( water.kind == npc_option_kind::actual && !water.eligible() &&
                    complain_about( water_out_of_reach_string, 30_minutes,
                                    chat_snippets().snip_thirsty.translated() ) ) {
                    // plea counts as the thirst complaint, which waits out its interval
                    complaints.insert_or_assign( thirst_string, calendar::turn );
                    return true;
                }
            }
        }

        // Thirst every 2 hours
        if( get_thirst() > NPC_THIRST_COMPLAIN &&
            complain_about( thirst_string, 2_hours, chat_snippets().snip_thirsty.translated() ) ) {
            return true;
        }
    }

    //Bleeding every 5 minutes
    if( has_effect( effect_bleed ) ) {
        const bodypart_id &bp =  bp_affected( *this, effect_bleed );
        std::string speech;
        time_duration often;
        if( get_effect( effect_bleed, bp ).get_intensity() < 10 ) {
            std::string talktag = chat_snippets().snip_bleeding.translated();
            parse_tags( talktag, get_player_character(), *this );
            speech = string_format( talktag, body_part_name( bp ) );
            often = 5_minutes;
        } else {
            std::string talktag = chat_snippets().snip_bleeding_badly.translated();
            parse_tags( talktag, get_player_character(), *this );
            speech = string_format( talktag, body_part_name( bp ) );
            often = 1_minutes;
        }
        if( complain_about( bleed_string, often, speech ) ) {
            return true;
        }
    }

    if( has_effect( effect_hypovolemia ) ) {
        std::string speech = chat_snippets().snip_lost_blood.translated();
        if( complain_about( hypovolemia_string, 10_minutes, speech ) ) {
            return true;
        }
    }

    return false;
}

void npc::do_reload( const item_location &it )
{
    const map &here = get_map();

    if( !it ) {
        debugmsg( "do_reload failed: %s tried to reload a none", name );
        return;
    }

    item::reload_option reload_opt = select_ammo( it );

    if( !reload_opt ) {
        debugmsg( "do_reload failed: no usable ammo for %s", it->tname() );
        return;
    }

    // Note: we may be reloading the magazine inside, not the gun itself
    // Maybe TODO: allow reload functions to understand such reloads instead of
    // const casts
    item &target = const_cast<item &>( *reload_opt.target );
    item_location &usable_ammo = reload_opt.ammo;

    int qty = std::max(
                  1, std::min( usable_ammo->charges,
                               it->ammo_capacity( usable_ammo->ammo_data()->ammo->type ) -
                               it->ammo_remaining() ) );
    int reload_time = item_reload_cost( *it, *usable_ammo, qty );
    // TODO: Consider printing this info to player too
    const std::string ammo_name = usable_ammo->tname();
    if( !target.reload( *this, std::move( usable_ammo ), qty ) ) {
        debugmsg( "do_reload failed: item %s could not be reloaded with %ld "
                  "charge(s) of %s",
                  it->tname(), qty, ammo_name );
        return;
    }

    cached_info.erase( "weapon_value" );
    mod_moves( -reload_time );
    recoil = MAX_RECOIL;

    if( get_player_view().sees( here, *this ) ) {
        add_msg( _( "%1$s reloads their %2$s." ), get_name(), it->tname() );
        sfx::play_variant_sound( "reload", it->typeId().str(),
                                 sfx::get_heard_volume( pos_bub() ),
                                 sfx::get_heard_angle( pos_bub() ) );
    }

    // Otherwise the NPC may not equip the weapon until they see danger
    has_new_items = true;
}

bool npc::wear_warmest_item()
{
    // Find unworn item with highest warmth that we can wear.
    item *best = nullptr;
    int best_warmth = 0;
    has_item_with( [this, &best, &best_warmth]( const item & candidate ) {
        if( !is_worn( candidate ) && candidate.get_warmth() > best_warmth &&
            can_wear( candidate ).success() ) {
            best = const_cast<item *>( &candidate );
            best_warmth = candidate.get_warmth();
        }
        return false;
    } );
    if( !best ) {
        return false;
    }
    item_location loc( *this, best );
    return wear_item_at( loc );
}

bool npc::take_shelter_nearby()
{
    const auto shelters = find_nearby_shelters();
    for( const scored_shelter &s : shelters ) {
        if( square_dist( pos_bub(), s.pos ) <= 1 ) {
            move_to( s.pos );
            if( pos_bub() == s.pos ) {
                return true;
            }
        } else {
            update_path( s.pos );
            if( path.empty() ) {
                continue;
            }
            const tripoint_bub_ms before = pos_bub();
            move_to_next();
            if( pos_bub() != before ) {
                return true;
            }
        }
    }
    return false;
}

static bool is_allowed_water_source( const ter_t &t )
{
    static const std::set<itype_id> allowed = {
        itype_water, itype_water_clean
    };
    return !t.liquid_source_item_id.is_null() &&
           t.liquid_source_count == std::make_pair( 0, 0 ) &&
           allowed.count( t.liquid_source_item_id ) > 0;
}

std::vector<npc::scored_water_source> npc::find_nearby_water_sources() const
{
    std::vector<scored_water_source> results;
    const map &here = get_map();
    for( const tripoint_bub_ms &p : closest_points_first( pos_bub(), 6 ) ) {
        if( is_no_go_position( here.get_abs( p ) ) ) {
            continue;
        }
        if( !sees( here, p ) ) {
            continue;
        }
        if( !is_allowed_water_source( here.ter( p ).obj() ) ) {
            continue;
        }
        results.push_back( { p, rl_dist( pos_bub(), p ) } );
    }
    std::sort( results.begin(), results.end(),
    []( const scored_water_source & a, const scored_water_source & b ) {
        return a.dist < b.dist;
    } );
    return results;
}

std::vector<npc::scored_item> npc::find_nearby_food( consume_filter filter )
{
    std::vector<scored_item> results;
    // Note: allow_pick_up is not checked here. All callers of this function
    // consume food in place (via consume_food_at), not pick up for storage.
    // The NO_NPC_PICKUP zone check and ownership filters below still apply.
    // food consume_food_at() would refuse on arrival is not worth walking to
    const fitting_needs fitting = fitting_needs_of( *this, filter );
    if( !fitting.any() ) {
        return results;
    }
    const std::pair<int, int> wants = consume_wants( filter );
    const int want_hunger = wants.first;
    const int want_quench = wants.second;
    map &here = get_map();

    static const std::string locked_string( "LOCKED" );
    static const std::string cargo_locking_string( "CARGO_LOCKING" );

    // No thirst-dominant filter: rate_food() already penalizes dry food when
    // thirsty via the quench-vs-hunger ratio, so hydrating items rank higher.
    const auto score_item = [&]( const item_location & loc ) -> bool {
        const item &it = *loc;
        if( !fitting.accept( it ) || !may_take( loc ) )
        {
            return false;
        }
        float w = rate_food( *this, it, want_hunger, want_quench );
        return w > 0.0f && will_eat( it ).success();
    };

    for( const tripoint_bub_ms &p : closest_points_first( pos_bub(), 6 ) ) {
        if( is_no_go_position( here.get_abs( p ) ) ) {
            continue;
        }
        if( is_player_ally() && g->check_zone( zone_type_NO_NPC_PICKUP, p ) ) {
            continue;
        }
        const bool can_see_tile = sees( here, p );
        if( !can_see_tile ) {
            continue;
        }
        // Ground items (need sees_some_items for visibility gate).
        if( here.sees_some_items( p, *this ) ) {
            for( item &it : here.i_at( p ) ) {
                item_location loc( map_cursor( p ), &it );
                if( score_item( loc ) ) {
                    results.push_back( { loc, rate_food( *this, it, want_hunger, want_quench ) } );
                }
            }
        }
        // Vehicle cargo (tile visible is enough, ground items not required).
        const optional_vpart_position vp = here.veh_at( p );
        if( !vp || vp->vehicle().is_moving() ) {
            continue;
        }
        const std::optional<vpart_reference> cargo = vp.cargo();
        if( !cargo || cargo->has_feature( locked_string ) ) {
            continue;
        }
        if( vp.part_with_feature( cargo_locking_string, true ) ) {
            continue;
        }
        for( item &it : cargo->items() ) {
            item_location loc( vehicle_cursor( cargo->vehicle(),
                                               static_cast<ptrdiff_t>( cargo->part_index() ) ),
                               &it );
            if( score_item( loc ) ) {
                results.push_back( { loc, rate_food( *this, it, want_hunger, want_quench ) } );
            }
        }
    }

    std::sort( results.begin(), results.end(),
    []( const scored_item & a, const scored_item & b ) {
        return a.score > b.score;
    } );
    return results;
}

std::vector<npc::scored_item> npc::find_nearby_warm_clothing()
{
    std::vector<scored_item> results;
    // Note: allow_pick_up is not checked here. All callers wear clothing
    // in place (via wear_item_at), not pick up for storage.
    // NO_NPC_PICKUP zone and ownership filters below still apply.
    map &here = get_map();

    static const std::string locked_string( "LOCKED" );
    static const std::string cargo_locking_string( "CARGO_LOCKING" );

    const auto score_clothing = [&]( const item_location & loc ) -> bool {
        return loc->get_warmth() > 0 && can_wear( *loc ).success() &&
        may_use_source( loc, take_kind::whole );
    };

    for( const tripoint_bub_ms &p : closest_points_first( pos_bub(), 6 ) ) {
        if( is_no_go_position( here.get_abs( p ) ) ) {
            continue;
        }
        if( is_player_ally() && g->check_zone( zone_type_NO_NPC_PICKUP, p ) ) {
            continue;
        }
        const bool can_see_tile = sees( here, p );
        if( !can_see_tile ) {
            continue;
        }
        // Ground items.
        if( here.sees_some_items( p, *this ) ) {
            for( item &it : here.i_at( p ) ) {
                item_location loc( map_cursor( p ), &it );
                if( score_clothing( loc ) ) {
                    results.push_back( { loc, static_cast<float>( it.get_warmth() ) } );
                }
            }
        }
        // Vehicle cargo.
        const optional_vpart_position vp = here.veh_at( p );
        if( !vp || vp->vehicle().is_moving() ) {
            continue;
        }
        const std::optional<vpart_reference> cargo = vp.cargo();
        if( !cargo || cargo->has_feature( locked_string ) ) {
            continue;
        }
        if( vp.part_with_feature( cargo_locking_string, true ) ) {
            continue;
        }
        for( item &it : cargo->items() ) {
            item_location loc( vehicle_cursor( cargo->vehicle(),
                                               static_cast<ptrdiff_t>( cargo->part_index() ) ), &it );
            if( score_clothing( loc ) ) {
                results.push_back( { loc, static_cast<float>( it.get_warmth() ) } );
            }
        }
    }
    std::sort( results.begin(), results.end(),
    []( const scored_item & a, const scored_item & b ) {
        return a.score > b.score;
    } );
    return results;
}

bool npc::drink_from_water_source( const tripoint_bub_ms &water_pos )
{
    if( get_thirst() <= 0 ) {
        return false;
    }
    const units::volume want = std::max( 0_ml,
                                         units::from_milliliter( get_thirst() * 5 ) );
    const units::volume intake = std::min( want, drinkable_part( sip_of_water() ) );
    if( intake <= 0_ml ) {
        return false;
    }
    stomach.ingest( { intake, 0_ml, {} } );
    mod_moves( -sip_moves() );
    add_msg_debug( debugmode::DF_NPC_NEEDS,
                   "NPC %s: drank from terrain at %s", get_name(),
                   water_pos.to_string_writable() );
    return true;
}

bool npc::is_eating() const
{
    return is_meal( activity.id() );
}

bool npc::start_meal( const activity_actor &meal )
{
    // move() abandons meals in harm's way, so none starts there
    if( in_harms_way() ) {
        return false;
    }
    const npc_attitude att = attitude;
    const npc_mission mis = mission;
    assign_activity( meal );
    // meal isn't a job: keep the attitude and mission assign_activity() replaced
    attitude = att;
    mission = mis;
    return activity.id() == meal.get_type();
}

bool npc::start_eating( const item_location &loc )
{
    return start_meal( consume_activity_actor( loc ) );
}

bool npc::consume_food_at( item_location loc )
{
    if( !loc.get_item() || !may_take( loc ) ) {
        return false;
    }
    // stomach and diet check made when food was found, asked again
    if( !fitting_needs_of( *this, consume_filter::any ).accept( *loc ) ||
        !will_eat( *loc ).success() ) {
        return false;
    }
    return start_eating( loc );
}

bool npc::wear_item_at( item_location loc )
{
    if( !loc.get_item() ) {
        return false;
    }
    // wear() moves the item before it can fail and copies it back: refuse first
    if( !can_wear( *loc ).success() ) {
        return false;
    }
    // wear() charges only an interactive wearer
    const int cost = item_wear_cost( *loc );
    if( !wear( loc, false ).has_value() ) {
        return false;
    }
    mod_moves( -cost );
    return true;
}

// walk to within reach of the source, then a stay there to eat or drink
std::optional<npc_option_cost> npc::source_trip_cost( const need_candidate &c ) const
{
    std::optional<npc_option_cost> cost =
        trip_cost( npc_trip_spec::within_range( get_map().get_bub( c.target ), 1, true ), true );
    if( cost ) {
        cost->hold = npc_option_hold::occupy;
    }
    return cost;
}

std::optional<npc_option_cost> npc::water_option_cost( const need_candidate &c ) const
{
    if( c.source_kind == need_source::camp_water ) {
        return npc_option_cost::stay( pos_abs() );
    }
    return source_trip_cost( c );
}

std::optional<npc_option_cost> npc::food_option_cost( const need_candidate &c ) const
{
    if( c.source_kind == need_source::camp_food ) {
        return npc_option_cost::stay( pos_abs() );
    }
    return source_trip_cost( c );
}

std::optional<npc_option_cost> npc::rest_option_cost( const tripoint_abs_ms &spot ) const
{
    return trip_cost( npc_trip_spec::stand_on( get_map().get_bub( spot ), true ), false );
}

// whether to even consider sleep
npc_option_cost npc::rest_option_best_case() const
{
    return npc_option_cost::best_case( pos_abs(), false );
}

std::vector<npc::scored_shelter> npc::find_nearby_shelters() const
{
    std::vector<scored_shelter> results;
    const map &here = get_map();
    const tripoint_bub_ms &cur = pos_bub();
    if( here.has_flag( ter_furn_flag::TFLAG_INDOORS, cur ) ) {
        return results;
    }
    const creature_tracker &creatures = get_creature_tracker();
    for( const tripoint_bub_ms &p : closest_points_first( cur, 6 ) ) {
        if( p == cur ) {
            continue;
        }
        if( is_no_go_position( here.get_abs( p ) ) ) {
            continue;
        }
        if( !here.has_flag( ter_furn_flag::TFLAG_INDOORS, p ) ) {
            continue;
        }
        if( !here.passable( p ) ) {
            continue;
        }
        if( creatures.creature_at( p ) ) {
            continue;
        }
        if( !sees( here, p ) ) {
            continue;
        }
        results.push_back( { p, rl_dist( cur, p ) } );
    }
    std::sort( results.begin(), results.end(),
    []( const scored_shelter & a, const scored_shelter & b ) {
        return a.dist < b.dist;
    } );
    return results;
}

// Check whether a harvest at a position yields items with positive quench.
static bool harvest_yields_water( const map &here, const tripoint_bub_ms &p )
{
    // Wildveggies forage can yield various items; some have quench.
    if( here.ter( p ).obj().has_examine( iexamine::shrub_wildveggies ) ) {
        return true;
    }
    const harvest_id &harvest = here.get_harvest( p );
    if( harvest.is_null() || harvest->empty() ) {
        return false;
    }
    for( const harvest_entry &entry : harvest->entries() ) {
        const itype *drop_type = item::find_type( itype_id( entry.drop ) );
        if( drop_type && drop_type->comestible && drop_type->comestible->quench > 0 ) {
            return true;
        }
    }
    return false;
}

// Check whether a harvest at a position yields food (has caloric or food-category drops).
static bool harvest_yields_food( const map &here, const tripoint_bub_ms &p )
{
    if( here.ter( p ).obj().has_examine( iexamine::shrub_wildveggies ) ) {
        return true;
    }
    const harvest_id &harvest = here.get_harvest( p );
    if( harvest.is_null() || harvest->empty() ) {
        return false;
    }
    for( const harvest_entry &entry : harvest->entries() ) {
        const itype *drop_type = item::find_type( itype_id( entry.drop ) );
        if( drop_type && ( ( drop_type->comestible && drop_type->comestible->has_calories() ) ||
                           drop_type->category_force == item_category_food ) ) {
            return true;
        }
    }
    return false;
}

std::vector<npc::scored_water_source> npc::find_nearby_harvestable( bool food_only ) const
{
    std::vector<scored_water_source> results;
    const map &here = get_map();
    for( const tripoint_bub_ms &p : closest_points_first( pos_bub(), 6 ) ) {
        if( is_no_go_position( here.get_abs( p ) ) ) {
            continue;
        }
        // Detect both harvest-system terrain (fruit trees, berry bushes)
        // and examine-action foraging (underbrush -> shrub_wildveggies).
        const bool harvestable = here.is_harvestable( p ) ||
                                 here.ter( p ).obj().has_examine( iexamine::shrub_wildveggies );
        if( !harvestable ) {
            continue;
        }
        if( food_only && !harvest_yields_food( here, p ) ) {
            continue;
        }
        if( !sees( here, p ) ) {
            continue;
        }
        results.push_back( { p, rl_dist( pos_bub(), p ) } );
    }
    std::sort( results.begin(), results.end(),
    []( const scored_water_source & a, const scored_water_source & b ) {
        return a.dist < b.dist;
    } );
    return results;
}

std::vector<npc::need_candidate> npc::find_food_candidates()
{
    std::vector<need_candidate> candidates;
    map &here = get_map();

    // Ground food items: same filter chain as the executor's consumption
    // path (would_take_that, rate_food, will_eat). Already sorted by
    // descending score from find_nearby_food().
    for( const scored_item &si : find_nearby_food( consume_filter::food_only ) ) {
        candidates.push_back( {
            need_source::ground_item,
            here.get_abs( si.loc.pos_bub( here ) ),
            si.score
        } );
    }

    // Harvestable terrain (food-yielding only). Score by negative distance
    // so closer sources rank higher, but all rank below scored ground items.
    for( const scored_water_source &h : find_nearby_harvestable( true ) ) {
        candidates.push_back( {
            need_source::harvestable,
            here.get_abs( h.pos ),
            -static_cast<float>( h.dist )
        } );
    }

    // Camp food: optimistic availability check (supply > 0 + access).
    // Real consumption in consume_food_from_camp has stricter thresholds
    // (hunger, stomach room, calorie balance). This is intentional: the
    // candidate exists for predicate reporting, not for sticky planning.
    const Character &pc = get_player_character();
    for( const tripoint_abs_omt &camp_pos : pc.camps ) {
        if( rl_dist( camp_pos.xy(), pos_abs_omt().xy() ) < 3 ) {
            std::optional<basecamp *> bcp = overmap_buffer.find_camp( camp_pos.xy() );
            if( bcp && ( *bcp )->get_owner()->food_supply().kcal() > 0 &&
                ( *bcp )->allowed_access_by( *this ) ) {
                candidates.push_back( { need_source::camp_food, tripoint_abs_ms{}, 0.0f } );
                break;
            }
        }
    }

    return candidates;
}

std::vector<npc::need_candidate> npc::find_water_candidates()
{
    std::vector<need_candidate> candidates;
    map &here = get_map();

    // Ground drink items: same filter chain as find_nearby_food.
    for( const scored_item &si : find_nearby_food( consume_filter::drink_only ) ) {
        candidates.push_back( {
            need_source::ground_item,
            here.get_abs( si.loc.pos_bub( here ) ),
            si.score
        } );
    }

    // Water terrain sources (wells, rivers). Score by negative distance.
    for( const scored_water_source &ws : find_nearby_water_sources() ) {
        candidates.push_back( {
            need_source::water_terrain,
            here.get_abs( ws.pos ),
            -static_cast<float>( ws.dist )
        } );
    }

    // Harvestable terrain with quench-positive drops (fruits, berries).
    // Last-resort fallback, scored below direct water sources.
    for( const scored_water_source &h : find_nearby_harvestable( false ) ) {
        if( harvest_yields_water( here, h.pos ) ) {
            candidates.push_back( {
                need_source::harvestable,
                here.get_abs( h.pos ),
                -static_cast<float>( h.dist ) - 100.0f
            } );
        }
    }

    // Camp water: same optimistic-availability pattern as camp food above.
    const Character &pc = get_player_character();
    for( const tripoint_abs_omt &camp_pos : pc.camps ) {
        if( rl_dist( camp_pos.xy(), pos_abs_omt().xy() ) < 3 ) {
            std::optional<basecamp *> bcp = overmap_buffer.find_camp( camp_pos.xy() );
            if( bcp && ( *bcp )->has_water() &&
                ( *bcp )->allowed_access_by( *this, true ) ) {
                candidates.push_back( { need_source::camp_water, tripoint_abs_ms{}, 0.0f } );
                break;
            }
        }
    }

    return candidates;
}

std::vector<npc::need_candidate> npc::find_temperature_candidates()
{
    std::vector<need_candidate> candidates;
    map &here = get_map();

    // Ground clothing items: scored by warmth value.
    for( const scored_item &si : find_nearby_warm_clothing() ) {
        candidates.push_back( {
            need_source::ground_clothing,
            here.get_abs( si.loc.pos_bub( here ) ),
            si.score
        } );
    }

    // Shelter: scored by negative distance (always below clothing).
    for( const scored_shelter &s : find_nearby_shelters() ) {
        candidates.push_back( {
            need_source::shelter,
            here.get_abs( s.pos ),
            -static_cast<float>( s.dist )
        } );
    }

    // Fire: last-resort warmth strategy. Scored below all shelter
    // (preserves current BT ordering: clothes > shelter > fire).
    if( auto spot = find_fire_spot(); spot ) {
        candidates.push_back( {
            need_source::fire_spot,
            here.get_abs( *spot ),
            -1000.0f
        } );
    }

    // Sort descending by score so step 3 picks the best candidate.
    std::sort( candidates.begin(), candidates.end(),
    []( const need_candidate & a, const need_candidate & b ) {
        return a.score > b.score;
    } );

    return candidates;
}

bool npc::has_adjacent_fire() const
{
    const map &here = get_map();
    for( const tripoint_bub_ms &adj : here.points_in_radius( pos_bub(), 1 ) ) {
        if( adj != pos_bub() && here.get_field( adj, fd_fire ) ) {
            return true;
        }
    }
    return false;
}

// Shared helper: is this item a usable firestarter for the NPC right now?
// Delegates core validation (charges, sunlight, underwater, qualities)
// to firestarter_actor::can_use(), then checks tinder availability in
// the same scope as npc_start_fire() (inventory + adjacent ground).
static bool is_usable_npc_firestarter( const npc &who, const item_location &it )
{
    if( !it->has_flag( json_flag_FIRESTARTER ) ) {
        return false;
    }
    const use_function *usef = it->type->get_use( "firestarter" );
    if( !usef || !usef->get_actor_ptr() ) {
        return false;
    }
    const auto *actor = dynamic_cast<const firestarter_actor *>( usef->get_actor_ptr() );
    if( !actor ) {
        return false;
    }
    // Delegate to real validation: ammo, sunlight, underwater, qualities.
    map &here = get_map();
    if( !actor->can_use( who, it, &here, who.pos_bub() ).success() ) {
        return false;
    }
    // Tinder: inventory + adjacent ground (same scope as npc_start_fire).
    if( it->has_flag( flag_REQUIRES_TINDER ) ) {
        bool has_tinder = who.has_item_with( []( const item & candidate ) {
            return candidate.has_flag( flag_TINDER );
        } );
        if( !has_tinder ) {
            for( const tripoint_bub_ms &adj : here.points_in_radius( who.pos_bub(), 1 ) ) {
                for( const item &ground_item : here.i_at( adj ) ) {
                    if( ground_item.has_flag( flag_TINDER ) ) {
                        has_tinder = true;
                        break;
                    }
                }
                if( has_tinder ) {
                    break;
                }
            }
        }
        if( !has_tinder ) {
            return false;
        }
    }
    return true;
}

// whether contained fire would burn or break this item
static bool burns_in_hearth( const item &it )
{
    fire_data probe( 1, true );
    return it.burn_amount( probe ) > 0.0f;
}

// leaves carry both fuel flags but give no fuel
static bool gives_fuel( const item &it )
{
    return it.flammable();
}

npc::fire_spot_verdict npc::check_fire_spot( const tripoint_bub_ms &p ) const
{
    map &here = get_map();
    // the furniture decides when there is one, so a kiln on a fire pit is still a kiln
    const map_data_common_t &top = here.has_furn( p ) ?
                                   static_cast<const map_data_common_t &>( here.furn( p ).obj() ) :
                                   static_cast<const map_data_common_t &>( here.ter( p ).obj() );
    // regen_ai_cache ignores fires on FIRE_CONTAINER, so the NPC never runs from its own fire
    if( !here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_FIRE_CONTAINER, p ) ||
        !top.has_examine( iexamine::fireplace ) ) {
        return { fire_spot_check::not_a_hearth, item_location() };
    }
    if( square_dist( pos_bub(), p ) != 1 ) {
        return { fire_spot_check::not_adjacent, item_location() };
    }
    // a hearth may be impassable: the NPC lights it from where it stands
    if( !here.can_put_items_ter_furn( p ) ||
        here.has_flag_ter( ter_furn_flag::TFLAG_DEEP_WATER, p ) ||
        here.has_flag_ter( ter_furn_flag::TFLAG_SHALLOW_WATER, p ) ) {
        return { fire_spot_check::unusable_tile, item_location() };
    }
    if( here.get_field( p, fd_fire ) || get_creature_tracker().creature_at( p ) ||
        here.veh_at( p ) ) {
        return { fire_spot_check::occupied, item_location() };
    }
    if( is_no_go_position( here.get_abs( p ) ) ) {
        return { fire_spot_check::no_go, item_location() };
    }
    if( firestarter_actor::is_firewood_source( here, p ) ) {
        return { fire_spot_check::firewood_source, item_location() };
    }
    bool fuel_here = false;
    for( item &it : here.i_at( p ) ) {
        if( !may_take( item_location( map_cursor( p ), &it ) ) || it.will_explode_in_fire() ) {
            return { fire_spot_check::items_not_fuel, item_location() };
        }
        if( it.has_flag( flag_FIREWOOD ) || it.has_flag( flag_TINDER ) ) {
            fuel_here = fuel_here || gives_fuel( it );
        } else if( burns_in_hearth( it ) ) {
            // TODO: move non-fuel items aside before lighting a fire
            return { fire_spot_check::items_not_fuel, item_location() };
        }
    }
    if( fuel_here ) {
        return { fire_spot_check::tile_fuel, item_location() };
    }
    item_location firewood;
    const item *wielded_ptr = get_wielded_item().get_item();
    visit_items( [&firewood, wielded_ptr]( const item_location & it ) -> VisitResponse {
        if( it.get_item() == wielded_ptr )
        {
            return VisitResponse::NEXT;
        }
        if( craft_reservation::contains_reserved( *it ) )
        {
            return VisitResponse::SKIP;
        }
        // only firewood: npc_start_fire may burn plain tinder before the fire takes,
        // and a drop action could consume an item when it is dropped
        if( it->has_flag( flag_FIREWOOD ) && gives_fuel( *it ) && !it->type->drop_action )
        {
            firewood = it;
            return VisitResponse::ABORT;
        }
        return VisitResponse::NEXT;
    } );
    if( !firewood ) {
        return { fire_spot_check::no_fuel, item_location() };
    }
    // same limits add_item_or_charges applies before it overflows to a neighbour
    if( here.has_flag( ter_furn_flag::TFLAG_DESTROY_ITEM, p ) ||
        here.free_volume( p ) < firewood->volume() ||
        static_cast<int>( here.i_at( p ).size() ) >= MAX_ITEM_IN_SQUARE ) {
        return { fire_spot_check::no_room, item_location() };
    }
    return { fire_spot_check::own_fuel, firewood };
}

std::optional<tripoint_bub_ms> npc::find_fire_spot()
{
    // Check that the NPC has a usable firestarter tool.
    bool found_tool = false;
    visit_items( [this, &found_tool]( item_location it ) -> VisitResponse {
        if( craft_reservation::usable_by_automation( *it ) &&
            is_usable_npc_firestarter( *this, it ) )
        {
            found_tool = true;
            return VisitResponse::ABORT;
        }
        return VisitResponse::NEXT;
    } );
    if( !found_tool ) {
        return std::nullopt;
    }

    map &here = get_map();
    for( const tripoint_bub_ms &adj : here.points_in_radius( pos_bub(), 1 ) ) {
        if( check_fire_spot( adj ).usable() ) {
            return adj;
        }
    }
    return std::nullopt;
}

npc::need_result npc::execute_regulate_temperature()
{
    const bool low_danger = ai_cache.danger <= NPC_DANGER_VERY_LOW;

    need_plan &plan = ai_cache.temperature_plan;
    std::set<tripoint_abs_ms> &failed = ai_cache.temperature_failed_targets;
    map &here = get_map();

    // Helper: check if warmth need is resolved after an action.
    const auto warmth_resolved = [this]() -> bool {
        behavior::character_oracle_t oracle( this );
        return oracle.needs_temperature_regulation( "" ) != behavior::status_t::running;
    };

    // 1. Immediate responses (no danger gate):
    //    inventory wear, then adjacent ground clothing.
    //    These return progressed (not satisfied) because wearing one
    //    item may not resolve the cold. Only return satisfied when
    //    the warmth predicate clears.
    if( wear_warmest_item() ) {
        // Reset plan state so stale impossible / accumulated no_progress
        // from a prior target do not poison the commitment or timeout.
        plan.last_result = need_result::progressed;
        plan.no_progress_turns = 0;
        if( warmth_resolved() ) {
            plan.clear();
            failed.clear();
            ai_cache.warmth_indoor_hold_turns = 0;
            return need_result::satisfied;
        }
        return need_result::progressed;
    }
    for( scored_item &c : find_nearby_warm_clothing() ) {
        if( square_dist( pos_bub(), c.loc.pos_bub( here ) ) <= 1 ) {
            if( wear_item_at( c.loc ) ) {
                plan.last_result = need_result::progressed;
                plan.no_progress_turns = 0;
                if( warmth_resolved() ) {
                    plan.clear();
                    failed.clear();
                    ai_cache.warmth_indoor_hold_turns = 0;
                    return need_result::satisfied;
                }
                return need_result::progressed;
            }
        }
    }

    // 1b. Active fire-starting activity: let it continue.
    if( activity && activity.id() == ACT_START_FIRE ) {
        plan.last_result = need_result::progressed;
        plan.no_progress_turns = 0;
        return need_result::progressed;
    }

    // 1c. Adjacent fire exists: hold for warmth recovery.
    if( has_adjacent_fire() ) {
        if( warmth_resolved() ) {
            plan.clear();
            failed.clear();
            ai_cache.warmth_indoor_hold_turns = 0;
            return need_result::satisfied;
        }
        plan.last_result = need_result::holding;
        return need_result::holding;
    }

    using need_source = npc_short_term_cache::need_source;

    const auto candidates = find_temperature_candidates();

    // 2. Validate existing target against the candidate scan.
    if( plan.active() ) {
        bool still_valid = false;
        for( const need_candidate &c : candidates ) {
            if( c.target == plan.target && c.source_kind == plan.source_kind ) {
                still_valid = true;
                break;
            }
        }
        if( !still_valid ) {
            plan.clear();
        }
    }

    // 3. Acquire target from scored candidates, skipping failed targets.
    if( !plan.active() && !candidates.empty() ) {
        for( const need_candidate &c : candidates ) {
            if( failed.count( c.target ) == 0 ) {
                plan.goal = "regulate_temperature";
                plan.source_kind = c.source_kind;
                plan.target = c.target;
                plan.last_result = need_result::idle;
                plan.no_progress_turns = 0;
                ai_cache.warmth_indoor_hold_turns = 0;
                break;
            }
        }
        if( !plan.active() ) {
            failed.clear();
        }
    }
    if( !plan.active() ) {
        // Indoors but still cold: hold position with timeout.
        // After the threshold, return impossible so the BT can assign
        // follow/duty instead of suppressing them forever.
        if( here.has_flag( ter_furn_flag::TFLAG_INDOORS, pos_bub() ) &&
            !warmth_resolved() ) {
            ai_cache.warmth_indoor_hold_turns++;
            if( ai_cache.warmth_indoor_hold_turns >= 60 ) {
                return need_result::impossible;
            }
            plan.last_result = need_result::holding;
            return need_result::holding;
        }
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }

    // 4. Execute based on source kind. All movement is behind the danger gate.
    const tripoint_bub_ms target_bub = here.get_bub( plan.target );

    if( plan.source_kind == need_source::ground_clothing ) {
        if( square_dist( pos_bub(), target_bub ) <= 1 ) {
            for( scored_item &c : find_nearby_warm_clothing() ) {
                if( here.get_abs( c.loc.pos_bub( here ) ) == plan.target &&
                    wear_item_at( c.loc ) ) {
                    plan.last_result = need_result::progressed;
                    plan.no_progress_turns = 0;
                    if( warmth_resolved() ) {
                        plan.clear();
                        failed.clear();
                        ai_cache.warmth_indoor_hold_turns = 0;
                        return need_result::satisfied;
                    }
                    return need_result::progressed;
                }
            }
        } else if( low_danger &&
                   move_to_and_verify( npc_trip_spec::legacy_nearest_passable( target_bub, true ) ) ) {
            plan.last_result = need_result::progressed;
            plan.no_progress_turns = 0;
            return need_result::progressed;
        }
    } else if( plan.source_kind == need_source::shelter ) {
        if( low_danger ) {
            if( square_dist( pos_bub(), target_bub ) <= 1 ) {
                move_to( target_bub );
                if( pos_bub() == target_bub ) {
                    plan.last_result = need_result::progressed;
                    plan.no_progress_turns = 0;
                    if( warmth_resolved() ) {
                        plan.clear();
                        failed.clear();
                        ai_cache.warmth_indoor_hold_turns = 0;
                        return need_result::satisfied;
                    }
                    return need_result::progressed;
                }
            } else if( move_to_and_verify( npc_trip_spec::legacy_nearest_passable( target_bub, true ) ) ) {
                plan.last_result = need_result::progressed;
                plan.no_progress_turns = 0;
                return need_result::progressed;
            }
        } else {
            // Danger blocked movement. Don't blacklist; defer.
            plan.last_result = need_result::deferred;
            return need_result::deferred;
        }
    } else if( plan.source_kind == need_source::fire_spot ) {
        // Fire spot is always adjacent. Find a usable tool via the
        // shared helper, then call the real firestarter hook.
        item_location fire_tool;
        const firestarter_actor *actor = nullptr;
        visit_items( [this, &fire_tool, &actor]( item_location it ) -> VisitResponse {
            if( !craft_reservation::usable_by_automation( *it ) ||
                !is_usable_npc_firestarter( *this, it ) )
            {
                return VisitResponse::NEXT;
            }
            const use_function *usef = it->type->get_use( "firestarter" );
            const auto *a = dynamic_cast<const firestarter_actor *>( usef->get_actor_ptr() );
            fire_tool = it;
            actor = a;
            return VisitResponse::ABORT;
        } );
        if( !fire_tool || !actor ) {
            plan.clear();
            return need_result::blocked;
        }
        // the check that chose the spot, asked again before any fuel goes in
        const fire_spot_verdict spot = check_fire_spot( target_bub );
        if( !spot.usable() ) {
            failed.insert( plan.target );
            plan.clear();
            plan.last_result = need_result::impossible;
            return need_result::impossible;
        }
        if( spot.check == fire_spot_check::own_fuel ) {
            // no_room was ruled out, so the item stays on the hearth
            here.add_item_or_charges( target_bub, i_rem( spot.firewood.get_item() ), false );
        }
        if( actor->npc_start_fire( *this, fire_tool, target_bub ) ) {
            plan.last_result = need_result::progressed;
            plan.no_progress_turns = 0;
            return need_result::progressed;
        }
        // npc_start_fire failed (e.g., empty lighter, bad conditions).
        // Count toward no-progress so the plan eventually becomes impossible.
        plan.no_progress_turns++;
        if( plan.no_progress_turns >= 5 ) {
            failed.insert( plan.target );
            plan.clear();
            plan.last_result = need_result::impossible;
            return need_result::impossible;
        }
        plan.last_result = need_result::blocked;
        return need_result::blocked;
    }

    // 5. No progress this turn.
    if( !low_danger && square_dist( pos_bub(), target_bub ) > 1 ) {
        plan.last_result = need_result::deferred;
        return need_result::deferred;
    }
    plan.no_progress_turns++;
    if( plan.no_progress_turns >= 5 ) {
        failed.insert( plan.target );
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }
    plan.last_result = need_result::blocked;
    return need_result::blocked;
}

std::optional<npc::need_goal_id> npc::goal_id_for( std::string_view goal )
{
    if( goal == "eat_food" ) {
        return need_goal_id::eat_food;
    }
    if( goal == "drink_water" ) {
        return need_goal_id::drink_water;
    }
    if( goal == "regulate_temperature" ) {
        return need_goal_id::regulate_temperature;
    }
    if( goal == "go_to_sleep" ) {
        return need_goal_id::go_to_sleep;
    }
    return std::nullopt;
}

bool npc::is_executor_goal( std::string_view goal )
{
    return goal_id_for( goal ).has_value();
}

npc::need_plan &npc::plan_for( need_goal_id id )
{
    return const_cast<need_plan &>( std::as_const( *this ).plan_for( id ) );
}

const npc::need_plan &npc::plan_for( need_goal_id id ) const
{
    switch( id ) {
        case need_goal_id::eat_food:
            return ai_cache.food_plan;
        case need_goal_id::drink_water:
            return ai_cache.water_plan;
        case need_goal_id::regulate_temperature:
            return ai_cache.temperature_plan;
        case need_goal_id::go_to_sleep:
            return ai_cache.sleep_plan;
    }
    // unreachable, but satisfies compiler
    return ai_cache.food_plan;
}

std::set<tripoint_abs_ms> &npc::failed_targets_for( need_goal_id id )
{
    switch( id ) {
        case need_goal_id::eat_food:
            return ai_cache.food_failed_targets;
        case need_goal_id::drink_water:
            return ai_cache.water_failed_targets;
        case need_goal_id::regulate_temperature:
            return ai_cache.temperature_failed_targets;
        case need_goal_id::go_to_sleep:
            return ai_cache.sleep_failed_targets;
    }
    return ai_cache.food_failed_targets;
}

void npc::clear_need_state( need_goal_id id )
{
    plan_for( id ).clear();
    failed_targets_for( id ).clear();
}

npc_interrupt_cost npc::interrupt_cost( const need_goal_id id ) const
{
    if( id == need_goal_id::go_to_sleep ) {
        if( has_effect( effect_sleep ) ) {
            return npc_interrupt_cost::wake_only;
        }
        if( has_effect( effect_lying_down ) ) {
            return npc_interrupt_cost::cheap;
        }
    }
    switch( plan_for( id ).last_result ) {
        case need_result::holding:
            return npc_interrupt_cost::cheap;
        case need_result::blocked:
        case need_result::deferred:
            return npc_interrupt_cost::stalled;
        case need_result::idle:
        case need_result::progressed:
        case need_result::satisfied:
        case need_result::impossible:
            break;
    }
    return npc_interrupt_cost::costly;
}

bool npc::is_self_care_activity() const
{
    return activity.id() == ACT_FORAGE || activity.id() == ACT_HARVEST ||
           activity.id() == ACT_START_FIRE || is_eating();
}

void npc::suspend_task_for_rest()
{
    if( suspended_task || !activity || attitude != NPCATT_ACTIVITY || is_self_care_activity() ) {
        return;
    }
    add_msg_debug( debugmode::DF_NPC_NEEDS, "NPC %s: puts %s aside to rest", get_name(),
                   activity.id().str() );
    // moved, not cancelled: cancelling would end a craft the NPC means to resume
    suspended_task = npc_suspended_task{ activity, backlog };
    activity = player_activity();
    backlog.clear();
}

void npc::resume_suspended_task()
{
    add_msg_debug( debugmode::DF_NPC_NEEDS, "NPC %s: goes back to %s", get_name(),
                   suspended_task->task.id().str() );
    activity = suspended_task->task;
    backlog.splice( backlog.begin(), suspended_task->backlog );
    current_activity_id = activity.id();
    suspended_task.reset();
}

void npc::end_need_pursuit( const need_goal_id id )
{
    clear_need_state( id );
    switch( id ) {
        case need_goal_id::go_to_sleep:
            // lying down ends here; real sleep ends through Character::wake_up()
            remove_effect( effect_lying_down );
            sleep_session.end();
            break;
        case need_goal_id::drink_water:
        case need_goal_id::eat_food:
            // the harvest, forage or meal it started ends with it
            if( activity.id() == ACT_FORAGE || activity.id() == ACT_HARVEST ||
                is_eating() ) {
                abandon_activity();
            }
            break;
        case need_goal_id::regulate_temperature:
            if( activity.id() == ACT_START_FIRE ) {
                abandon_activity();
            }
            break;
    }
}

// TODO: regulate_temperature is judged in place, so obligations never end its walks or activities
std::optional<npc_option_cost> npc::pursued_option_cost( const need_goal_id id ) const
{
    const need_plan &plan = plan_for( id );
    if( id == need_goal_id::drink_water && plan.active() ) {
        return water_option_cost( { plan.source_kind, plan.target, 0.0f } );
    }
    if( id == need_goal_id::eat_food && plan.active() ) {
        return food_option_cost( { plan.source_kind, plan.target, 0.0f } );
    }
    if( id == need_goal_id::go_to_sleep ) {
        if( plan.active() ) {
            return rest_option_cost( plan.target );
        }
        // lying/asleep on own tile, or no spot chosen yet
        return has_effect( effect_lying_down ) || has_effect( effect_sleep ) ?
               rest_option_cost( pos_abs() ) : std::optional<npc_option_cost>( rest_option_best_case() );
    }
    // meal, harvest or fire in progress keeps the NPC where it stands
    if( is_self_care_activity() ) {
        return npc_option_cost::stay( pos_abs() );
    }
    return npc_option_cost::in_place( pos_abs() );
}

void npc::stop_settling()
{
    if( get_committed_goal() == "go_to_sleep" ) {
        clear_committed_goal();
    } else {
        // lay down through address_needs(), without a commitment
        end_need_pursuit( need_goal_id::go_to_sleep );
    }
}

void npc::clear_committed_goal()
{
    if( const std::optional<need_goal_id> gid = goal_id_for( ai_cache.intention.goal ) ) {
        end_need_pursuit( *gid );
    }
    // drops any self-care activity, whichever goal started it
    if( is_self_care_activity() ) {
        abandon_activity();
    }
    ai_cache.intention = {};
}

void npc::reconcile_active_assault_routine( const std::string &operation_key )
{
    static const std::string marker = "active_assault_routine_reconciled";
    if( operation_key.empty() || get_value( marker ).str() == operation_key ) {
        return;
    }

    // A contact order replaces an ordinary guard or self-care commitment.  Do
    // this once per persisted operation identity, so a later forced collapse
    // is never cleared by the next strategic cadence.
    clear_committed_goal();
    guard_pos.reset();
    ai_cache.guard_pos.reset();
    set_mission( NPC_MISSION_NULL );
    if( activity.id() == ACT_TRY_SLEEP ) {
        activity.set_to_null();
    }
    reconcile_active_operation_sleep();
    set_value( marker, operation_key );
}

bool npc::has_active_operation_duty() const
{
    if( is_dead() ) {
        return false;
    }
    if( radio_meeting::has_camp_order( *this ) || radio_meeting::has_traveler_order( *this ) ) {
        return true;
    }
    const auto *site = bandit_live_world::active_operation_duty_site_for(
                           overmap_buffer.global_state.bandit_live_world, getID() );
    if( site == nullptr ) {
        return false;
    }
    const auto &lease = get_bandit_live_world_projection_lease();
    if( !lease.present ) {
        return true;
    }
    const auto &outing = *site->active_external_outing();
    const bool admission = lease.owner == "admission" &&
                           bandit_live_world::structural_admission_lease_matches(
                               *site, getID(), lease.activity_id, lease.generation,
                               lease.handoff_epoch, lease.last_advanced_minutes );
    return lease.site_id == site->site_id && lease.activity_id == outing.activity_id &&
           lease.generation == outing.generation && lease.handoff_epoch == outing.handoff_epoch &&
           ( lease.owner == bandit_live_world::to_string( outing.owner ) || admission );
}

void npc::reconcile_active_operation_sleep()
{
    if( has_active_operation_duty() && !is_involuntarily_asleep() ) {
        interrupt_ordinary_sleep_for_duty();
    }
}

bool npc::duty_incapacitated() const
{
    return has_flag( json_flag_CANNOT_MOVE ) ||
           has_effect( effect_narcosis ) || has_effect( effect_npc_suspend ) ||
           has_effect( effect_downed ) || has_effect( effect_stunned ) ||
           has_effect( effect_psi_stunned ) || has_bionic( bionic_id( "bio_sleep_shutdown" ) ) ||
           get_sleepiness() >= sleepiness_levels::MASSIVE_SLEEPINESS;
}

void npc::interrupt_ordinary_sleep_for_duty()
{
    // A current operation wakes voluntary sleep even during flight, without
    // clearing flight or changing the survival action. Alarm-only wake keeps
    // its existing flight exclusions.
    if( duty_incapacitated() ||
        ( !has_active_operation_duty() && ( get_attitude() == NPCATT_FLEE ||
                                            get_attitude() == NPCATT_FLEE_TEMP || has_effect( effect_npc_run_away ) ||
                                            has_effect( effect_npc_flee_player ) ) ) ) {
        return;
    }
    if( get_committed_goal() == "go_to_sleep" ) {
        clear_committed_goal();
    }
    if( activity.id() == ACT_TRY_SLEEP ) {
        activity.set_to_null();
    }
    if( has_effect( effect_sleep ) ) {
        wake_up();
        // Called outside effect iteration, before scheduler action admission.
        remove_effect( effect_sleep );
    }
    remove_effect( effect_lying_down );
}

float npc::current_need_urgency( need_goal_id id ) const
{
    // TODO: this comparison assumes BT need scores are identity urgency
    // values (direct pass-through with no parent-level override on
    // npc_needs).  If BT scoring later adds weighting or normalization,
    // the tick_full score and this recomputed urgency will diverge and
    // the preemption margin becomes meaningless.
    behavior::character_oracle_t oracle( this );
    switch( id ) {
        case need_goal_id::eat_food:
            return oracle.hunger_urgency( "" );
        case need_goal_id::drink_water:
            return oracle.thirst_urgency( "" );
        case need_goal_id::regulate_temperature:
            return oracle.temperature_urgency( "" );
        case need_goal_id::go_to_sleep:
            return oracle.sleepiness_urgency( "" );
    }
    return 0.0f;
}

npc::need_result npc::execute_need_goal( const std::string_view goal )
{
    const std::optional<need_goal_id> gid = goal_id_for( goal );
    if( !gid ) {
        return need_result::idle;
    }
    ai_cache.executor_calls++;
    switch( *gid ) {
        case need_goal_id::eat_food:
            return execute_eat_food();
        case need_goal_id::drink_water:
            return execute_drink_water();
        case need_goal_id::regulate_temperature:
            return execute_regulate_temperature();
        case need_goal_id::go_to_sleep:
            return execute_go_to_sleep();
    }
    return need_result::idle;
}

bool npc::sleep_spot_rank::operator>( const sleep_spot_rank &other ) const
{
    return std::tie( comfort, other.sun_penalty, warmth ) >
           std::tie( other.comfort, sun_penalty, other.warmth );
}

npc::sleep_spot_rank npc::score_sleep_spot( const tripoint_bub_ms &p )
{
    const float light = get_map().ambient_light_at( p );
    const int sun_penalty = light <= LIGHT_AMBIENT_LIT ? 0 :
                            std::min( 5, 1 + static_cast<int>( ( light - LIGHT_AMBIENT_LIT ) / 20.0f ) );
    return { evaluate_sleep_spot( p ), sun_penalty, floor_warmth( p ) };
}

std::vector<npc::need_candidate> npc::find_sleep_candidates()
{
    std::vector<need_candidate> candidates;
    map &here = get_map();
    std::optional<npc_reach> reach = obligation_reach();
    if( reach && reach->aboard == nullptr && !here.inbounds( here.get_bub( reach->center ) ) ) {
        reach.reset();
    }
    // only spots the NPC may use now enter the comfort comparison, so a better bed
    // it can't use never hides a worse one it can
    const auto eligible_here = [&]( const tripoint_bub_ms & p ) {
        const tripoint_abs_ms abs = here.get_abs( p );
        return ai_cache.sleep_failed_targets.count( abs ) == 0 && is_valid_sleep_candidate( p ) &&
               need_view( need_goal_id::go_to_sleep, rest_option_cost( abs ) ).eligible();
    };

    // own tile first: g->is_empty() skips tiles with creatures, so the scan below never sees it
    std::optional<sleep_spot_rank> best;
    if( eligible_here( pos_bub() ) ) {
        best = score_sleep_spot( pos_bub() );
        candidates.push_back( { need_source::sleep_spot, pos_abs(), static_cast<float>( best->comfort ) } );
    }

    const Character &player_character = get_player_character();
    vehicle *seats = nullptr;
    if( reach && reach->aboard != nullptr ) {
        seats = reach->aboard;
    } else if( is_walking_with() && player_character.in_vehicle ) {
        const optional_vpart_position player_part_pos = here.veh_at( player_character.pos_bub() );
        if( player_part_pos && ( player_character.in_sleep_state() ||
                                 player_part_pos->vehicle().velocity != 0 ) ) {
            seats = &player_part_pos->vehicle();
        }
    }
    std::vector<tripoint_bub_ms> search_positions;
    if( seats != nullptr ) {
        for( const vpart_reference &part : seats->get_avail_parts( VPFLAG_BOARDABLE ) ) {
            search_positions.push_back( seats->bub_part_pos( here, part.part() ) );
        }
    }
    if( search_positions.empty() ) {
        search_positions = reach ?
                           closest_points_first( here.get_bub( reach->center ), reach->radius ) :
                           closest_points_first( pos_bub(), MAX_VIEW_DISTANCE );
    }

    for( const tripoint_bub_ms &p : search_positions ) {
        // very comfortable spot in the shade ends the scan
        if( best && best->comfort >= comfort_data::COMFORT_VERY_COMFORTABLE - 1 &&
            best->sun_penalty == 0 ) {
            break;
        }
        if( p == pos_bub() || !could_move_onto( p ) || !g->is_empty( p ) ) {
            continue;
        }
        // rank first, it needs no route
        const sleep_spot_rank rank = score_sleep_spot( p );
        if( ( !best || rank > *best ) && eligible_here( p ) ) {
            best = rank;
            candidates.push_back( {
                need_source::sleep_spot,
                here.get_abs( p ),
                static_cast<float>( rank.comfort )
            } );
        }
    }

    // each kept spot outranks earlier ones; the free scan around the NPC goes
    // nearest first, so there the nearest of equally ranked spots is kept
    std::reverse( candidates.begin(), candidates.end() );

    return candidates;
}

npc::need_result npc::execute_go_to_sleep()
{
    if( has_active_operation_duty() ) {
        reconcile_active_operation_sleep();
        return need_result::impossible;
    }
    // Actually asleep: goal accomplished.
    if( has_effect( effect_sleep ) ) {
        return need_result::satisfied;
    }

    // lying down but not asleep yet; review_rest() handles getting up
    // Note: in_sleep_state() includes effect_lying_down, so we must
    // check effect_sleep specifically above.
    if( has_effect( effect_lying_down ) ) {
        return need_result::holding;
    }

    need_plan &plan = ai_cache.sleep_plan;
    // on hold (rest cooldown, grace or noise): a sleep goal from before the hold doesn't lie down
    if( sleep_on_hold() ) {
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }
    // can't fall asleep at all right now: no spot helps, so there is nothing to wait for
    if( has_flag( json_flag_CANNOT_SLEEP ) ) {
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }

    const bool low_danger = ai_cache.danger <= NPC_DANGER_VERY_LOW;
    std::set<tripoint_abs_ms> &failed = ai_cache.sleep_failed_targets;
    map &here = get_map();

    const auto may_sleep_at = [this]( const tripoint_abs_ms & spot ) {
        return need_view( need_goal_id::go_to_sleep, rest_option_cost( spot ) ).eligible();
    };
    if( sleep_session.phase == npc_sleep_phase::woken && is_valid_sleep_candidate( pos_bub() ) &&
        may_sleep_at( pos_abs() ) ) {
        // woken where it lies, wherever that is now: lie back down, no new search
        plan.goal = "go_to_sleep";
        plan.source_kind = need_source::sleep_spot;
        plan.target = pos_abs();
        plan.last_result = need_result::idle;
    }
    // drop a target that is no longer empty and reachable (own tile exempt), or no longer permitted
    if( plan.active() ) {
        const tripoint_bub_ms t = here.get_bub( plan.target );
        if( t != pos_bub() ) {
            if( !is_valid_sleep_candidate( t ) || !g->is_empty( t ) ) {
                plan.clear();
            }
        }
        if( plan.active() && !may_sleep_at( plan.target ) ) {
            plan.clear();
        }
    }

    // acquire target from candidates; failed spots are already left out
    if( !plan.active() ) {
        const std::vector<need_candidate> candidates = find_sleep_candidates();
        if( candidates.empty() ) {
            if( failed.empty() ) {
                // no spot the NPC may use: don't search again every turn
                arm_rest_cooldown();
            } else {
                // every spot the NPC may use was tried this cycle: let other work through,
                // and try the best spot again from scratch
                sleep_session.stall();
                failed.clear();
            }
            plan.last_result = need_result::impossible;
            return need_result::impossible;
        }
        const need_candidate &c = candidates.front();
        plan.goal = "go_to_sleep";
        plan.source_kind = c.source_kind;
        plan.target = c.target;
        plan.last_result = need_result::idle;
        plan.no_progress_turns = 0;
    }

    const tripoint_bub_ms target_bub = here.get_bub( plan.target );
    const Character &player_character = get_player_character();
    if( const std::optional<npc_option_cost> cost = rest_option_cost( plan.target ) ) {
        record_selected_option( need_goal_id::go_to_sleep, *cost );
    }

    // at target: lie down and settle
    if( pos_bub() == target_bub ) {
        if( !low_danger ) {
            plan.last_result = need_result::deferred;
            return need_result::deferred;
        }
        move_pause();
        if( is_walking_with() ) {
            complain_about( "napping", 30_minutes,
                            chat_snippets().snip_warn_sleep.translated() );
        }
        activate_bionic_by_id( bio_soporific );
        if( !player_character.in_sleep_state() ) {
            add_msg_if_player_sees( *this, _( "%s lies down to sleep." ), get_name() );
        }
        return settle_here();
    }

    // Not at target: move toward it.
    if( !low_danger && square_dist( pos_bub(), target_bub ) > 1 ) {
        plan.last_result = need_result::deferred;
        return need_result::deferred;
    }
    if( move_to_and_verify( npc_trip_spec::stand_on( target_bub, true ) ) ) {
        plan.last_result = need_result::progressed;
        plan.no_progress_turns = 0;
        return need_result::progressed;
    }

    // No progress this turn.
    plan.no_progress_turns++;
    if( plan.no_progress_turns >= 5 ) {
        failed.insert( plan.target );
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }
    plan.last_result = need_result::blocked;
    return need_result::blocked;
}

npc::need_result npc::execute_eat_food()
{
    // Mirror the legacy danger gate: non-adjacent food seeking is
    // only safe at low danger (same threshold as address_needs).
    const bool low_danger = ai_cache.danger <= NPC_DANGER_VERY_LOW;
    const consume_filter cf = consume_filter::food_only;

    need_plan &plan = ai_cache.food_plan;
    map &here = get_map();

    std::set<tripoint_abs_ms> &failed = ai_cache.food_failed_targets;

    if( !intake_useful( need_goal_id::eat_food ) ) {
        plan.clear();
        return need_result::satisfied;
    }

    // 1. Try camp food (calories only, skip the water path),
    //    inventory food, then adjacent ground food.
    // a meal is an activity that holds the NPC here: progress, not satisfaction; obligations
    // gate it
    const npc_option_cost meal_here = npc_option_cost::stay( pos_abs() );
    if( need_view( need_goal_id::eat_food, meal_here ).eligible() ) {
        bool started = consume_food_from_camp( cf ) || consume_food( cf );
        if( !started ) {
            for( scored_item &c : find_nearby_food( cf ) ) {
                if( square_dist( pos_bub(), c.loc.pos_bub( here ) ) <= 1 && consume_food_at( c.loc ) ) {
                    started = true;
                    break;
                }
            }
        }
        if( started ) {
            record_selected_option( need_goal_id::eat_food, meal_here );
            plan.clear();
            failed.clear();
            return need_result::progressed;
        }
    }

    using need_source = npc_short_term_cache::need_source;

    const auto candidates = find_food_candidates();
    // as in execute_drink_water()
    const auto eligible = [this]( const need_candidate & c ) {
        return need_view( need_goal_id::eat_food, food_option_cost( c ) ).eligible();
    };

    // 2. Validate existing target against the candidate scan.
    if( plan.active() ) {
        bool still_valid = false;
        for( const need_candidate &c : candidates ) {
            if( c.target == plan.target && c.source_kind == plan.source_kind ) {
                still_valid = eligible( c );
                break;
            }
        }
        if( !still_valid ) {
            plan.clear();
        }
    }

    // 3. Acquire target from scored candidates, skipping any that
    //    previously hit the no-progress timeout.  Camp sources are
    //    immediate-only (handled in step 1) and must not become sticky
    //    plan targets -- they have no stable spatial identity.
    if( !plan.active() && !candidates.empty() ) {
        for( const need_candidate &c : candidates ) {
            if( c.source_kind == need_source::camp_food ||
                c.source_kind == need_source::camp_water ) {
                continue;
            }
            if( failed.count( c.target ) == 0 && eligible( c ) ) {
                plan.goal = "eat_food";
                plan.source_kind = c.source_kind;
                plan.target = c.target;
                plan.last_result = need_result::idle;
                plan.no_progress_turns = 0;
                break;
            }
        }
        if( !plan.active() ) {
            // All candidates exhausted this generation. Clear the
            // blacklist so the next attempt retries everything fresh.
            failed.clear();
        }
    }
    if( !plan.active() ) {
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }

    const npc_option_cost unrouted = npc_option_cost::unrouted( plan.target );
    record_selected_option( need_goal_id::eat_food,
                            food_option_cost( { plan.source_kind, plan.target, 0.0f } ).value_or( unrouted ) );

    // 4. Execute based on source kind.
    const tripoint_bub_ms target_bub = here.get_bub( plan.target );

    if( plan.source_kind == need_source::ground_item ) {
        // food in reach is eaten in place or not at all
        if( square_dist( pos_bub(), target_bub ) > 1 && low_danger &&
            move_to_and_verify( npc_trip_spec::within_range( target_bub, 1, true ) ) ) {
            plan.last_result = need_result::progressed;
            plan.no_progress_turns = 0;
            return need_result::progressed;
        }
    } else if( plan.source_kind == need_source::harvestable ) {
        if( square_dist( pos_bub(), target_bub ) <= 1 ) {
            here.examine( *this, target_bub );
            if( activity ) {
                plan.last_result = need_result::progressed;
                plan.no_progress_turns = 0;
                return need_result::progressed;
            }
        } else if( low_danger &&
                   move_to_and_verify( npc_trip_spec::within_range( target_bub, 1, true ) ) ) {
            plan.last_result = need_result::progressed;
            plan.no_progress_turns = 0;
            return need_result::progressed;
        }
    }

    // 5. No progress this turn.
    // If the target is distant and danger blocked movement, that's a policy
    // deferral, not an executor failure. Don't count toward no_progress_turns.
    if( !low_danger && square_dist( pos_bub(), target_bub ) > 1 ) {
        plan.last_result = need_result::deferred;
        return need_result::deferred;
    }
    plan.no_progress_turns++;
    if( plan.no_progress_turns >= 5 ) {
        failed.insert( plan.target );
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }
    plan.last_result = need_result::blocked;
    return need_result::blocked;
}

npc::need_result npc::execute_drink_water()
{
    const bool low_danger = ai_cache.danger <= NPC_DANGER_VERY_LOW;
    const consume_filter cf = consume_filter::drink_only;

    need_plan &plan = ai_cache.water_plan;
    std::set<tripoint_abs_ms> &failed = ai_cache.water_failed_targets;
    map &here = get_map();

    if( !intake_useful( need_goal_id::drink_water ) ) {
        plan.clear();
        return need_result::satisfied;
    }

    // 1. Try camp water, inventory drinks, adjacent ground drinks,
    //    then adjacent water terrain sources.
    // a sip or a drink holds the NPC here, as a meal does; recorded only after drinking, so a
    // failed try can't hide a walk's verdict
    const npc_option_cost drink_here = npc_option_cost::stay( pos_abs() );
    if( need_view( need_goal_id::drink_water, drink_here ).eligible() ) {
        if( consume_food_from_camp( cf ) ) {
            record_selected_option( need_goal_id::drink_water, drink_here );
            plan.clear();
            failed.clear();
            return need_result::satisfied;
        }
        bool started = consume_food( cf );
        if( !started ) {
            for( scored_item &c : find_nearby_food( cf ) ) {
                if( square_dist( pos_bub(), c.loc.pos_bub( here ) ) <= 1 && consume_food_at( c.loc ) ) {
                    started = true;
                    break;
                }
            }
        }
        if( started ) {
            record_selected_option( need_goal_id::drink_water, drink_here );
            plan.clear();
            failed.clear();
            return need_result::progressed;
        }
        for( scored_water_source &ws : find_nearby_water_sources() ) {
            if( square_dist( pos_bub(), ws.pos ) <= 1 && drink_from_water_source( ws.pos ) ) {
                // sipping by the turn: the source stays the plan, so obligations judge each sip
                // as a stay
                plan.goal = "drink_water";
                plan.source_kind = need_source::water_terrain;
                plan.target = here.get_abs( ws.pos );
                plan.last_result = need_result::satisfied;
                plan.no_progress_turns = 0;
                record_selected_option( need_goal_id::drink_water,
                                        water_option_cost( { plan.source_kind, plan.target, 0.0f } ).value_or( drink_here ) );
                failed.clear();
                return need_result::satisfied;
            }
        }
    }

    using need_source = npc_short_term_cache::need_source;

    const std::vector<need_candidate> candidates = find_water_candidates();
    // a disallowed source never becomes a sticky plan; judged lazily, as each judgment routes
    // a trip
    const auto eligible = [this]( const need_candidate & c ) {
        return need_view( need_goal_id::drink_water, water_option_cost( c ) ).eligible();
    };

    // 2. Validate existing target against the candidate scan.
    if( plan.active() ) {
        bool still_valid = false;
        for( const need_candidate &c : candidates ) {
            if( c.target == plan.target && c.source_kind == plan.source_kind ) {
                still_valid = eligible( c );
                break;
            }
        }
        if( !still_valid ) {
            plan.clear();
        }
    }

    // 3. Acquire target from scored candidates, skipping any that
    //    previously hit the no-progress timeout.  Camp sources are
    //    immediate-only (handled in step 1) and must not become sticky
    //    plan targets.
    if( !plan.active() && !candidates.empty() ) {
        for( const need_candidate &c : candidates ) {
            if( c.source_kind == need_source::camp_food ||
                c.source_kind == need_source::camp_water ) {
                continue;
            }
            if( failed.count( c.target ) == 0 && eligible( c ) ) {
                plan.goal = "drink_water";
                plan.source_kind = c.source_kind;
                plan.target = c.target;
                plan.last_result = need_result::idle;
                plan.no_progress_turns = 0;
                break;
            }
        }
        if( !plan.active() ) {
            // All candidates exhausted this generation. Clear the
            // blacklist so the next attempt retries everything fresh.
            failed.clear();
        }
    }
    if( !plan.active() ) {
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }

    const npc_option_cost unrouted = npc_option_cost::unrouted( plan.target );
    record_selected_option( need_goal_id::drink_water,
                            water_option_cost( { plan.source_kind, plan.target, 0.0f } ).value_or( unrouted ) );

    // 4. Execute based on source kind.
    const tripoint_bub_ms target_bub = here.get_bub( plan.target );

    if( plan.source_kind == need_source::ground_item ) {
        // a drink in reach is drunk in place or not at all
        if( square_dist( pos_bub(), target_bub ) > 1 && low_danger &&
            move_to_and_verify( npc_trip_spec::within_range( target_bub, 1, true ) ) ) {
            plan.last_result = need_result::progressed;
            plan.no_progress_turns = 0;
            return need_result::progressed;
        }
    } else if( plan.source_kind == need_source::water_terrain ) {
        if( square_dist( pos_bub(), target_bub ) <= 1 ) {
            if( drink_from_water_source( target_bub ) ) {
                plan.clear();
                failed.clear();
                return need_result::satisfied;
            }
        } else if( low_danger &&
                   move_to_and_verify( npc_trip_spec::within_range( target_bub, 1, true ) ) ) {
            plan.last_result = need_result::progressed;
            plan.no_progress_turns = 0;
            return need_result::progressed;
        }
    } else if( plan.source_kind == need_source::harvestable ) {
        if( square_dist( pos_bub(), target_bub ) <= 1 ) {
            here.examine( *this, target_bub );
            if( activity ) {
                plan.last_result = need_result::progressed;
                plan.no_progress_turns = 0;
                return need_result::progressed;
            }
        } else if( low_danger &&
                   move_to_and_verify( npc_trip_spec::within_range( target_bub, 1, true ) ) ) {
            plan.last_result = need_result::progressed;
            plan.no_progress_turns = 0;
            return need_result::progressed;
        }
    }

    // 5. No progress this turn.
    if( !low_danger && square_dist( pos_bub(), target_bub ) > 1 ) {
        plan.last_result = need_result::deferred;
        return need_result::deferred;
    }
    plan.no_progress_turns++;
    if( plan.no_progress_turns >= 5 ) {
        failed.insert( plan.target );
        plan.clear();
        plan.last_result = need_result::impossible;
        return need_result::impossible;
    }
    plan.last_result = need_result::blocked;
    return need_result::blocked;
}

bool npc::adjust_worn()
{
    bool any_broken = false;
    for( const bodypart_id &bp : get_all_body_parts() ) {
        if( is_limb_broken( bp ) ) {
            any_broken = true;
            break;
        }
    }

    if( !any_broken ) {
        return false;
    }

    return worn.adjust_worn( *this );
}

bool outfit::adjust_worn( npc &guy )
{
    const auto covers_broken = [&guy]( const item & it, side s ) {
        const body_part_set covered = it.get_covered_body_parts( s );
        for( const std::pair<const bodypart_str_id, bodypart> &elem :
             guy.get_body() ) {
            if( elem.second.get_hp_cur() <= 0 && covered.test( elem.first ) ) {
                return true;
            }
        }
        return false;
    };

    for( item &elem : worn ) {
        if( !elem.has_flag( flag_SPLINT ) ) {
            continue;
        }

        if( !covers_broken( elem, elem.get_side() ) ) {
            const bool needs_change =
                covers_broken( elem, opposite_side( elem.get_side() ) );
            // create an item_location for takeoff() to handle.
            item_location loc_for_takeoff = item_location( guy, &elem );
            // Try to change side (if it makes sense), or take off.
            if( needs_change && guy.change_side( elem ) ) {
                return true;
            }
            std::list<item> taken_off;
            if( takeoff( loc_for_takeoff, &taken_off, guy ) ) {
                // NPC owns what it takes off, stowed, wielded or dropped at its feet
                for( item &it : taken_off ) {
                    it.set_owner( guy );
                    guy.i_add_or_drop( it );
                }
                return true;
            }
        }
    }
    return false;
}

void npc::set_movement_mode( const move_mode_id &new_mode )
{
    // A fall or another activity takes ownership of its own movement mode.
    if( is_crouching() || is_prone() ) {
        remove_value( "npc_cover_mode" );
    }
    move_mode = new_mode;
    // Recalculate bonuses against the new mode, as for the avatar.
    recalculate_enchantment_cache();
}
