#include "npc.h"
#include "npc_combat.h"
#include "npc_tactics.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <utility>

#include "activity_actor_definitions.h"
#include "activity_handlers.h"
#include "activity_type.h"
#include "auto_pickup.h"
#include "avatar.h"
#include "bandit_live_world.h"
#include "basecamp.h"
#include "bodypart.h"
#include "cached_options.h"
#include "camp_patrol.h"
#include "catacharset.h"
#include "character.h"
#include "character_attire.h"
#include "character_id.h"
#include "do_turn.h"
#include "character_martial_arts.h"
#include "clzones.h"
#include "craft_reservation.h"
#include "creature.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "cursesdef.h"
#include "damage.h"
#include "debug.h"
#include "debug_capture.h"
#include "do_turn.h"
#include "dialogue.h"
#include "dialogue_chatbin.h"
#include "effect.h"
#include "effect_on_condition.h"
#include "enum_conversions.h"
#include "enum_traits.h"
#include "enums.h"
#include "event.h"
#include "event_bus.h"
#include "faction.h"
#include "flag.h"
#include "flat_set.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "game_constants.h"
#include "game_inventory.h"
#include "gates.h"
#include "item.h"
#include "item_group.h"
#include "itype.h"
#include "iuse.h"
#include "iuse_actor.h"
#include "llm_intent.h"
#include "llm_runner_status.h"
#include "magic.h"
#include "map.h"
#include "map_iterator.h"
#include "mapdata.h"
#include "mattack_actors.h"
#include "messages.h"
#include "mission.h"
#include "monster.h"
#include "mtype.h"
#include "mutation.h"
#include "npc_class.h"
#include "npc_home_body.h"
#include "npc_promises.h"
#include "npctalk.h"
#include "npctrade.h"
#include "npctrade_utils.h"
#include "omdata.h"
#include "options.h"
#include "output.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "player_activity.h"
#include "ret_val.h"
#include "rng.h"
#include "raid_decision_trace.h"
#include "radio_meeting_handoff.h"
#include "radio_meeting_travel.h"
#include "shop_cons_rate.h"
#include "skill.h"
#include "sounds.h"
#include "stomach.h"
#include "string_formatter.h"
#include "talker.h"
#include "talker_npc.h"
#include "text_snippets.h"
#include "trait_group.h"
#include "translations.h"
#include "units.h"
#include "value_ptr.h"
#include "veh_type.h"
#include "vehicle.h"
#include "viewer.h"
#include "visitable.h"
#include "vpart_position.h"
#include "weather.h"
#include "weather_type.h"

#if defined(TILES)
#include "sdltiles.h"
#endif

static const activity_id ACT_FIRSTAID( "ACT_FIRSTAID" );
static const activity_id ACT_MIGRATION_CANCEL( "ACT_MIGRATION_CANCEL" );
static const activity_id ACT_OPERATION( "ACT_OPERATION" );
static const activity_id ACT_TRY_SLEEP( "ACT_TRY_SLEEP" );

static const efftype_id effect_bouldering( "bouldering" );
static const efftype_id effect_controlled( "controlled" );
static const efftype_id effect_drunk( "drunk" );
static const efftype_id effect_high( "high" );
static const efftype_id effect_infection( "infection" );
static const efftype_id effect_lying_down( "lying_down" );
static const efftype_id effect_mending( "mending" );
static const efftype_id effect_narcosis( "narcosis" );
static const efftype_id effect_npc_flee_player( "npc_flee_player" );
static const efftype_id effect_npc_suspend( "npc_suspend" );
static const efftype_id effect_pkill1_acetaminophen( "pkill1_acetaminophen" );
static const efftype_id effect_pkill1_generic( "pkill1_generic" );
static const efftype_id effect_pkill1_nsaid( "pkill1_nsaid" );
static const efftype_id effect_pkill2( "pkill2" );
static const efftype_id effect_pkill3( "pkill3" );
static const efftype_id effect_pkill_l( "pkill_l" );
static const efftype_id effect_ridden( "ridden" );
static const efftype_id effect_riding( "riding" );
static const efftype_id effect_sleep( "sleep" );

static const faction_id faction_amf( "amf" );
static const faction_id faction_cannibal_camp( "cannibal_camp" );
static const faction_id faction_hells_raiders( "hells_raiders" );
static const faction_id faction_no_faction( "no_faction" );
static const faction_id faction_your_followers( "your_followers" );

static const item_group_id Item_spawn_data_guns_pistol_common( "guns_pistol_common" );
static const item_group_id Item_spawn_data_guns_rifle_common( "guns_rifle_common" );
static const item_group_id Item_spawn_data_guns_shotgun_common( "guns_shotgun_common" );
static const item_group_id Item_spawn_data_guns_smg_common( "guns_smg_common" );
static const item_group_id Item_spawn_data_npc_eyes( "npc_eyes" );
static const item_group_id Item_spawn_data_survivor_bashing( "survivor_bashing" );
static const item_group_id Item_spawn_data_survivor_cutting( "survivor_cutting" );
static const item_group_id Item_spawn_data_survivor_stabbing( "survivor_stabbing" );

static const itype_id itype_acetaminophen( "acetaminophen" );
static const itype_id itype_aspirin( "aspirin" );
static const itype_id itype_codeine( "codeine" );
static const itype_id itype_heroin( "heroin" );
static const itype_id itype_ibuprofen( "ibuprofen" );
static const itype_id itype_molotov( "molotov" );
static const itype_id itype_oxycodone( "oxycodone" );
static const itype_id itype_tramadol( "tramadol" );

static const json_character_flag json_flag_CANNOT_MOVE( "CANNOT_MOVE" );
static const json_character_flag json_flag_CANNOT_ATTACK( "CANNOT_ATTACK" );
static const json_character_flag json_flag_FREEZE_EFFECTS( "FREEZE_EFFECTS" );
static const json_character_flag json_flag_READ_IN_DARKNESS( "READ_IN_DARKNESS" );
static const json_character_flag json_flag_SAPIOVORE( "SAPIOVORE" );

static const mfaction_str_id monfaction_bee( "bee" );
static const mfaction_str_id monfaction_human( "human" );
static const mfaction_str_id monfaction_player( "player" );

static const npc_class_id NC_ARSONIST( "NC_ARSONIST" );
static const npc_class_id NC_BOUNTY_HUNTER( "NC_BOUNTY_HUNTER" );
static const npc_class_id NC_COWBOY( "NC_COWBOY" );
static const npc_class_id NC_EVAC_SHOPKEEP( "NC_EVAC_SHOPKEEP" );
static const npc_class_id NC_NONE( "NC_NONE" );
static const npc_class_id NC_NONE_HARDENED( "NC_NONE_HARDENED" );

static const overmap_location_str_id overmap_location_source_of_ammo( "source_of_ammo" );
static const overmap_location_str_id overmap_location_source_of_anything( "source_of_anything" );
static const overmap_location_str_id overmap_location_source_of_drink( "source_of_drink" );
static const overmap_location_str_id overmap_location_source_of_food( "source_of_food" );
static const overmap_location_str_id overmap_location_source_of_guns( "source_of_guns" );
static const overmap_location_str_id overmap_location_source_of_safety( "source_of_safety" );
static const overmap_location_str_id overmap_location_source_of_weapons( "source_of_weapons" );

static const skill_id skill_archery( "archery" );
static const skill_id skill_bashing( "bashing" );
static const skill_id skill_cutting( "cutting" );
static const skill_id skill_dodge( "dodge" );
static const skill_id skill_gun( "gun" );
static const skill_id skill_launcher( "launcher" );
static const skill_id skill_melee( "melee" );
static const skill_id skill_pistol( "pistol" );
static const skill_id skill_rifle( "rifle" );
static const skill_id skill_shotgun( "shotgun" );
static const skill_id skill_smg( "smg" );
static const skill_id skill_stabbing( "stabbing" );
static const skill_id skill_throw( "throw" );
static const skill_id skill_unarmed( "unarmed" );

static const trait_id trait_BEE( "BEE" );
static const trait_id trait_DEBUG_MIND_CONTROL( "DEBUG_MIND_CONTROL" );
static const trait_id trait_HALLUCINATION( "HALLUCINATION" );
static const trait_id trait_INTERCOM_OPERATOR( "INTERCOM_OPERATOR" );
static const trait_id trait_NO_BASH( "NO_BASH" );
static const trait_id trait_PROF_DICEMASTER( "PROF_DICEMASTER" );
static const trait_id trait_TERRIFYING( "TERRIFYING" );
static const trait_id trait_TRADE_BACKEND( "TRADE_BACKEND" );

static void starting_clothes( npc &who, const npc_class_id &type, bool male );
static void starting_inv( npc &who, const npc_class_id &type );
static void starting_inv_ammo( npc &who, std::list<item> &res, int multiplier );

template <typename T> struct enum_traits;

template<>
struct enum_traits<npc_mission> {
    static constexpr npc_mission last = npc_mission::NPC_MISSION_LAST;
};

namespace io
{
template<>
std::string enum_to_string<npc_mission>( npc_mission data )
{
    switch( data ) {
            // *INDENT-OFF*
        case npc_mission::NPC_MISSION_NULL: return "NULL";
        case npc_mission::NPC_MISSION_LEGACY_1: return "LEGACY_1";
        case npc_mission::NPC_MISSION_SHELTER: return "SHELTER";
        case npc_mission::NPC_MISSION_SHOPKEEP: return "SHOPKEEP";
        case npc_mission::NPC_MISSION_LEGACY_2: return "LEGACY_2";
        case npc_mission::NPC_MISSION_LEGACY_3: return "LEGACY_3";
        case npc_mission::NPC_MISSION_GUARD_ALLY: return "GUARD_ALLY";
        case npc_mission::NPC_MISSION_GUARD: return "GUARD";
        case npc_mission::NPC_MISSION_GUARD_PATROL: return "GUARD_PATROL";
        case npc_mission::NPC_MISSION_ACTIVITY: return "ACTIVITY";
        case npc_mission::NPC_MISSION_TRAVELLING: return "TRAVELLING";
        case npc_mission::NPC_MISSION_CAMP_RESIDENT: return "CAMP_RESIDENT";
        case npc_mission::NPC_MISSION_LAST: break;
            // *INDENT-ON*
    }
    cata_fatal( "Invalid npc_mission" );
}
} // namespace io

bool job_data::set_task_priority( const activity_id &task, int new_priority )
{
    auto it = task_priorities.find( task );
    if( it != task_priorities.end() ) {
        if( it->second != new_priority ) {
            last_attempt.erase( task );
            it->second = new_priority;
        }
        return true;
    }
    return false;
}
void job_data::set_all_priorities( int new_priority )
{
    for( auto &elem : task_priorities ) {
        set_task_priority( elem.first, new_priority );
    }
}
void job_data::clear_all_priorities()
{
    set_all_priorities( 0 );
}
bool job_data::has_job() const
{
    for( const auto &elem : task_priorities ) {
        if( elem.second > 0 ) {
            return true;
        }
    }
    return false;
}
int job_data::get_priority_of_job( const activity_id &req_job ) const
{
    auto it = task_priorities.find( req_job );
    if( it != task_priorities.end() ) {
        return it->second;
    } else {
        return 0;
    }
}

bool job_data::is_job_blocked( const activity_id &req_job ) const
{
    const auto it = activity_cooldowns.find( req_job.str() );
    return it != activity_cooldowns.end() && it->second > calendar::turn;
}

void job_data::block_job_until( const activity_id &req_job, const time_point &until )
{
    activity_cooldowns[req_job.str()] = until;
}

void job_data::clear_job_block( const activity_id &req_job )
{
    activity_cooldowns.erase( req_job.str() );
}

std::vector<activity_id> job_data::get_prioritised_vector() const
{
    std::vector<std::pair<activity_id, int>> pairs( begin( task_priorities ), end( task_priorities ) );

    std::vector<activity_id> ret;
    sort( begin( pairs ), end( pairs ), []( const std::pair<activity_id, int> &a,
    const std::pair<activity_id, int> &b ) {
        return a.second > b.second;
    } );
    ret.reserve( pairs.size() );
    for( const std::pair<activity_id, int> &elem : pairs ) {
        ret.push_back( elem.first );
    }
    return ret;
}

npc::npc()
    : restock( calendar::turn_zero )
    , companion_mission_time( calendar::before_time_starts )
    , companion_mission_time_ret( calendar::before_time_starts )
{
    last_updated = calendar::turn;
    last_player_seen_pos = std::nullopt;
    last_seen_player_turn = 999;
    wanted_item_pos = tripoint_bub_ms::invalid;
    guard_pos = std::nullopt;
    goal = tripoint_abs_omt::invalid;
    fetching_item = false;
    has_new_items = true;
    worst_item_value = 0;
    marked_for_death = false;
    death_drops = true;
    dead = false;
    hit_by_player = false;
    hallucination = false;
    moves = 100;
    mission = NPC_MISSION_NULL;
    myclass = npc_class_id::NULL_ID();
    idz = string_id<npc_template>::NULL_ID();
    fac_id = faction_id::NULL_ID();
    patience = 0;
    attitude = NPCATT_NULL;

    *path_settings = pathfinding_settings( {}, 1000, 1000, 10, true, true, true, true, false, true,
                                           get_size() );
    ai_cache.threat_map.fill( 0.0f );
}

std::map<character_id, npc::llm_intent_state> &npc::llm_intent_state_map()
{
    // Keep the state map alive until process exit. NPC teardown can still touch this during
    // global destruction, and a normal function-local static risks dying before the final npc
    // destructors run (which showed up as a post-success cata_test teardown crash on macOS).
    static std::map<character_id, llm_intent_state> *state_map =
        new std::map<character_id, llm_intent_state>();
    return *state_map;
}

namespace
{
constexpr size_t max_recent_llm_action_statuses = 8;

std::string llm_action_kind_name( npc::llm_action_kind kind )
{
    switch( kind ) {
        case npc::llm_action_kind::none:
            return "none";
        case npc::llm_action_kind::look_around_pickup:
            return "look_around_pickup";
        case npc::llm_action_kind::look_inventory:
            return "look_inventory";
        case npc::llm_action_kind::attack_target:
            return "attack_target";
        case npc::llm_action_kind::give:
            return "give";
    }
    return "unknown";
}

std::string llm_action_phase_name( npc::llm_action_phase phase )
{
    switch( phase ) {
        case npc::llm_action_phase::none:
            return "none";
        case npc::llm_action_phase::requested:
            return "requested";
        case npc::llm_action_phase::precheck:
            return "precheck";
        case npc::llm_action_phase::executing:
            return "executing";
        case npc::llm_action_phase::waiting:
            return "waiting";
        case npc::llm_action_phase::completed:
            return "completed";
        case npc::llm_action_phase::blocked:
            return "blocked";
        case npc::llm_action_phase::failed:
            return "failed";
        case npc::llm_action_phase::cancelled:
            return "cancelled";
    }
    return "unknown";
}

std::string join_debug_facts( const std::vector<std::string> &facts )
{
    std::ostringstream out;
    for( size_t i = 0; i < facts.size(); ++i ) {
        if( i > 0 ) {
            out << "; ";
        }
        out << facts[i];
    }
    return out.str();
}

bool is_terminal_llm_action_phase( npc::llm_action_phase phase )
{
    switch( phase ) {
        case npc::llm_action_phase::completed:
        case npc::llm_action_phase::blocked:
        case npc::llm_action_phase::failed:
        case npc::llm_action_phase::cancelled:
            return true;
        case npc::llm_action_phase::none:
        case npc::llm_action_phase::requested:
        case npc::llm_action_phase::precheck:
        case npc::llm_action_phase::executing:
        case npc::llm_action_phase::waiting:
            return false;
    }
    return false;
}
} // namespace

npc::llm_intent_state &npc::llm_intent_state_for( const npc &guy )
{
    static llm_intent_state *invalid_state = new llm_intent_state();
    if( !guy.getID().is_valid() ) {
        return *invalid_state;
    }
    return llm_intent_state_map()[guy.getID()];
}

void npc::begin_llm_action( llm_action_kind kind,
                            const std::string &target_hint,
                            const std::string &target_name,
                            const std::optional<tripoint_abs_ms> &target_pos,
                            const std::string &request_id_override ) const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    if( state.active_status.kind != llm_action_kind::none ) {
        if( !is_terminal_llm_action_phase( state.active_status.phase ) ) {
            state.active_status.phase = llm_action_phase::cancelled;
            if( state.active_status.reason_code.empty() ) {
                state.active_status.reason_code = "intent.superseded";
            }
        }
        state.active_status.updated_turn = calendar::turn;
        state.recent_statuses.push_back( state.active_status );
        while( state.recent_statuses.size() > max_recent_llm_action_statuses ) {
            state.recent_statuses.pop_front();
        }
    }

    state.active_status = llm_action_status{};
    if( kind == llm_action_kind::none ) {
        return;
    }
    state.active_status.kind = kind;
    state.active_status.phase = llm_action_phase::requested;
    state.active_status.request_id = request_id_override.empty() ? state.request_id :
                                     request_id_override;
    state.active_status.serial = state.next_action_serial++;
    state.active_status.target_hint = target_hint;
    state.active_status.target_name = target_name;
    state.active_status.target_pos = target_pos ? *target_pos : tripoint_abs_ms::invalid;
    state.active_status.started_turn = calendar::turn;
    state.active_status.updated_turn = calendar::turn;
    emit_llm_action_status( state.active_status );
}

void npc::update_llm_action_phase( llm_action_phase phase,
                                   const std::string &reason_code,
                                   std::vector<std::string> debug_facts ) const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    if( state.active_status.kind == llm_action_kind::none || phase == llm_action_phase::none ) {
        return;
    }
    const bool changed = state.active_status.phase != phase ||
                         ( !reason_code.empty() && state.active_status.reason_code != reason_code );
    state.active_status.phase = phase;
    if( !reason_code.empty() ) {
        state.active_status.reason_code = reason_code;
    }
    state.active_status.updated_turn = calendar::turn;
    if( !debug_facts.empty() ) {
        state.active_status.debug_facts = std::move( debug_facts );
    }
    ++state.active_status.attempts;
    if( changed ) {
        emit_llm_action_status( state.active_status );
    }
}

void npc::finish_llm_action( llm_action_phase terminal_phase,
                             const std::string &reason_code,
                             std::vector<std::string> debug_facts ) const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    if( state.active_status.kind == llm_action_kind::none ||
        !is_terminal_llm_action_phase( terminal_phase ) ) {
        return;
    }
    state.active_status.phase = terminal_phase;
    if( !reason_code.empty() ) {
        state.active_status.reason_code = reason_code;
    }
    state.active_status.updated_turn = calendar::turn;
    if( !debug_facts.empty() ) {
        state.active_status.debug_facts = std::move( debug_facts );
    }
    ++state.active_status.attempts;
    emit_llm_action_status( state.active_status );
    state.recent_statuses.push_back( state.active_status );
    while( state.recent_statuses.size() > max_recent_llm_action_statuses ) {
        state.recent_statuses.pop_front();
    }
    state.active_status = llm_action_status{};
}

void npc::clear_llm_action_status() const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    state.active_status = llm_action_status{};
    state.recent_statuses.clear();
    state.next_action_serial = 1;
}

bool npc::has_active_llm_action_status() const
{
    const llm_intent_state &state = llm_intent_state_for( *this );
    return state.active_status.kind != llm_action_kind::none;
}

std::string npc::llm_action_bark_for_reason( const std::string &reason_code )
{
    if( reason_code == "give.no_space" ) {
        return _( "You'll need to make room first." );
    }
    if( reason_code == "give.too_heavy" ) {
        return _( "That's too much weight to carry." );
    }
    if( reason_code == "give.refused" ) {
        return _( "They won't accept that." );
    }
    if( reason_code == "give.item_missing" || reason_code == "give.item_changed" ) {
        return _( "I don't have that same item anymore." );
    }
    if( reason_code == "give.recipient_changed" ) {
        return _( "I can't hand it to them now." );
    }
    if( reason_code == "give.no_path" ) {
        return _( "I can't get close enough to hand it over." );
    }
    if( reason_code == "give.danger" ) {
        return _( "Can't hand it over while we're in danger." );
    }
    if( reason_code == "give.cannot_remove" ) {
        return _( "I can't take that off." );
    }
    if( reason_code == "give.invalid_selection" ) {
        return _( "I need one listed item and recipient for that handoff." );
    }
    if( reason_code == "pickup.no_inventory_space" ) {
        return _( "No room for that." );
    }
    if( reason_code == "pickup.too_heavy" ) {
        return _( "Too heavy." );
    }
    if( reason_code == "pickup.no_path" ) {
        return _( "Can't reach it." );
    }
    if( reason_code == "pickup.hostile_threat_nearby" ) {
        return _( "Not while we're under threat." );
    }
    if( reason_code == "pickup.panic_override" ) {
        return _( "Nope, not doing that." );
    }
    if( reason_code == "pickup.item_missing" ) {
        return _( "It's gone." );
    }
    if( reason_code == "pickup.rule_disallows" ) {
        return _( "You told me not to." );
    }
    if( reason_code == "pickup.zone_forbidden" ) {
        return _( "Not from there." );
    }
    if( reason_code == "pickup.situation_changed" ) {
        return _( "Situation changed." );
    }
    if( reason_code == "inventory.item_missing" ) {
        return _( "Don't have it." );
    }
    if( reason_code == "inventory.cannot_wield" ) {
        return _( "Can't wield that." );
    }
    if( reason_code == "inventory.cannot_wear" ) {
        return _( "Can't wear that." );
    }
    if( reason_code == "inventory.cannot_activate" ) {
        return _( "Can't use that." );
    }
    if( reason_code == "inventory.wear_failed" ) {
        return _( "Wouldn't go on." );
    }
    if( reason_code == "inventory.wield_failed" ) {
        return _( "Wouldn't stay in hand." );
    }
    if( reason_code == "attack.target_not_visible" ) {
        return _( "Can't see the target." );
    }
    if( reason_code == "attack.target_missing" ) {
        return _( "Lost the target." );
    }
    if( reason_code == "attack.no_clear_shot" ) {
        return _( "No clear shot." );
    }
    if( reason_code == "attack.no_viable_attack" ) {
        return _( "Can't make that attack." );
    }
    if( reason_code == "attack.morale_or_panic_block" ) {
        return _( "Nope, not doing that." );
    }
    if( reason_code == "attack.target_invalid" ) {
        return _( "That target makes no sense." );
    }
    if( reason_code == "attack.cannot_attack" ) {
        return _( "Can't fight like this." );
    }
    if( reason_code == "attack.cannot_move" ) {
        return _( "Can't get there." );
    }
    if( reason_code == "pickup.obtain_failed" ) {
        return _( "Couldn't get it." );
    }
    return std::string();
}

void npc::emit_llm_action_status( llm_action_status &status ) const
{
    if( status.kind == llm_action_kind::none || status.phase == llm_action_phase::none ) {
        return;
    }
    const std::string facts = join_debug_facts( status.debug_facts );
    llm_intent::log_event( string_format(
                               "action_status npc=\"%s\" kind=\"%s\" phase=\"%s\" reason=\"%s\" request=\"%s\" target_hint=\"%s\" target=\"%s\" facts=\"%s\"",
                               debug_menu::capture_json_escape( get_name() ),
                               debug_menu::capture_json_escape( llm_action_kind_name( status.kind ) ),
                               debug_menu::capture_json_escape( llm_action_phase_name( status.phase ) ),
                               debug_menu::capture_json_escape( status.reason_code ),
                               debug_menu::capture_json_escape( status.request_id ),
                               debug_menu::capture_json_escape( status.target_hint ),
                               debug_menu::capture_json_escape( status.target_name ),
                               debug_menu::capture_json_escape( facts ) ) );

    if( get_option<bool>( "DEBUG_LLM_INTENT_UI" ) ) {
        std::string ui = string_format( "LLM %s %s", llm_action_kind_name( status.kind ),
                                        llm_action_phase_name( status.phase ) );
        if( !status.reason_code.empty() ) {
            ui += string_format( ": %s", status.reason_code );
        }
        if( !status.target_name.empty() ) {
            ui += string_format( " (%s)", status.target_name );
        } else if( !status.target_hint.empty() ) {
            ui += string_format( " (%s)", status.target_hint );
        }
        add_msg( "%s", ui );
    }

    if( ( status.phase == llm_action_phase::blocked || status.phase == llm_action_phase::failed ) &&
        !status.bark_sent ) {
        const std::string bark = llm_action_bark_for_reason( status.reason_code );
        if( !bark.empty() ) {
            say( bark );
            if( llm_intent::enabled() ) {
                llm_intent::heard_nearby( *this, bark, danger_assessment() > NPC_DANGER_VERY_LOW ?
                                          get_shout_volume() : indoor_voice() );
            }
            status.bark_sent = true;
        }
    }
}

standard_npc::standard_npc( const std::string &name, const tripoint_bub_ms &pos,
                            const std::vector<itype_id> &clothing,
                            int sk_lvl, int s_str, int s_dex, int s_int, int s_per )
{
    map &here = get_map();

    this->name = name;
    set_pos_bub_only( here, pos );
    if( !getID().is_valid() ) {
        setID( g->assign_npc_id() );
    }

    set_str_base( s_str );
    set_dex_base( s_dex );
    set_per_base( s_per );
    set_int_base( s_int );

    set_body();
    recalc_hp();

    for( const Skill &e : Skill::skills ) {
        set_skill_level( e.ident(), std::max( sk_lvl, 0 ) );
    }

    for( const itype_id &e : clothing ) {
        wear_item( item( e ), false );
    }

    worn.set_fitted();
}

npc::npc( npc && ) noexcept( map_is_noexcept ) = default;
npc &npc::operator=( npc && ) noexcept( list_is_noexcept ) = default;

static std::map<string_id<npc_template>, npc_template> npc_templates;

std::map<npc_template_id, npc_template> &npc_template::get_npc_templates()
{
    return npc_templates;
}

void npc_template::load( const JsonObject &jsobj, std::string_view src )
{
    npc_template tem;
    npc &guy = tem.guy;
    jsobj.get_member( "id" ).read( guy.idz );
    guy.name.clear();
    jsobj.read( "name_unique", tem.name_unique );
    jsobj.read( "name_suffix", tem.name_suffix );
    if( jsobj.has_string( "gender" ) ) {
        if( jsobj.get_string( "gender" ) == "male" ) {
            tem.gender_override = gender::male;
        } else {
            tem.gender_override = gender::female;
        }
    }
    if( jsobj.has_string( "portrait_filename" ) ) {
        tem.unique_portrait_filename = character_portrait_id( jsobj.get_string( "portrait_filename" ) );
    }
    if( jsobj.has_string( "faction" ) ) {
        guy.set_fac_id( jsobj.get_string( "faction" ) );
    }
    if( jsobj.has_string( "class" ) ) {
        guy.myclass = npc_class_id( jsobj.get_string( "class" ) );
    }
    if( jsobj.has_string( "temp_suffix" ) ) {
        jsobj.read( "temp_suffix", tem.temp_suffix );
    }
    std::set allowed_attitudes = {
        NPCATT_NULL,
        NPCATT_TALK,
        NPCATT_FOLLOW,
        NPCATT_LEAD,
        NPCATT_WAIT,
        NPCATT_MUG,
        NPCATT_WAIT_FOR_LEAVE,
        NPCATT_KILL,
        NPCATT_FLEE,
        NPCATT_HEAL
    };
    const npc_attitude to_set = static_cast<npc_attitude>( jsobj.get_int( "attitude" ) );
    if( allowed_attitudes.count( to_set ) > 0 ) {
        guy.set_attitude( to_set );
    } else {
        debugmsg( "NPC class %s has invalid attitude enum %d", guy.idz.c_str(),
                  static_cast<int>( to_set ) );
        guy.set_attitude( NPCATT_NULL );
    }
    guy.set_attitude( static_cast<npc_attitude>( jsobj.get_int( "attitude" ) ) );
    if( jsobj.has_string( "mission" ) ) {
        guy.mission = io::string_to_enum<npc_mission>( jsobj.get_string( "mission" ) );
    }
    guy.chatbin.first_topic = jsobj.get_string( "chat" );
    if( jsobj.has_string( "mission_offered" ) ) {
        guy.miss_ids.emplace_back( jsobj.get_string( "mission_offered" ) );
    } else if( jsobj.has_array( "mission_offered" ) ) {
        for( const std::string line : jsobj.get_array( "mission_offered" ) ) {
            guy.miss_ids.emplace_back( line );
        }
    }
    if( jsobj.has_string( "talk_radio" ) ) {
        guy.chatbin.talk_radio = jsobj.get_string( "talk_radio" );
    }
    if( jsobj.has_string( "talk_leader" ) ) {
        guy.chatbin.talk_leader = jsobj.get_string( "talk_leader" );
    }
    if( jsobj.has_string( "talk_friend" ) ) {
        guy.chatbin.talk_friend = jsobj.get_string( "talk_friend" );
    }
    if( jsobj.has_string( "talk_stole_item" ) ) {
        guy.chatbin.talk_stole_item = jsobj.get_string( "talk_stole_item" );
    }
    if( jsobj.has_string( "talk_wake_up" ) ) {
        guy.chatbin.talk_wake_up = jsobj.get_string( "talk_wake_up" );
    }
    if( jsobj.has_string( "talk_mug" ) ) {
        guy.chatbin.talk_mug = jsobj.get_string( "talk_mug" );
    }
    if( jsobj.has_string( "talk_stranger_aggressive" ) ) {
        guy.chatbin.talk_stranger_aggressive = jsobj.get_string( "talk_stranger_aggressive" );
    }
    if( jsobj.has_string( "talk_stranger_scared" ) ) {
        guy.chatbin.talk_stranger_scared = jsobj.get_string( "talk_stranger_scared" );
    }
    if( jsobj.has_string( "talk_stranger_wary" ) ) {
        guy.chatbin.talk_stranger_wary = jsobj.get_string( "talk_stranger_wary" );
    }
    if( jsobj.has_string( "talk_stranger_friendly" ) ) {
        guy.chatbin.talk_stranger_friendly = jsobj.get_string( "talk_stranger_friendly" );
    }
    if( jsobj.has_string( "talk_stranger_neutral" ) ) {
        guy.chatbin.talk_stranger_neutral = jsobj.get_string( "talk_stranger_neutral" );
    }
    if( jsobj.has_string( "talk_friend_guard" ) ) {
        guy.chatbin.talk_friend_guard = jsobj.get_string( "talk_friend_guard" );
    }
    if( jsobj.has_string( "talk_mission_inquire" ) ) {
        guy.chatbin.talk_mission_inquire = jsobj.get_string( "talk_mission_inquire" );
    }
    if( jsobj.has_string( "talk_mission_describe_urgent" ) ) {
        guy.chatbin.talk_mission_describe_urgent = jsobj.get_string( "talk_mission_describe_urgent" );
    }
    jsobj.read( "<acknowledged>", tem.snippets.snip_acknowledged );
    jsobj.read( "<camp_food_thanks>", tem.snippets.snip_camp_food_thanks );
    jsobj.read( "<camp_larder_empty>", tem.snippets.snip_camp_larder_empty );
    jsobj.read( "<camp_water_thanks>", tem.snippets.snip_camp_water_thanks );
    jsobj.read( "<cant_flee>", tem.snippets.snip_cant_flee );
    jsobj.read( "<close_distance>", tem.snippets.snip_close_distance );
    jsobj.read( "<combat_noise_warning>", tem.snippets.snip_combat_noise_warning );
    jsobj.read( "<danger_close_distance>", tem.snippets.snip_danger_close_distance );
    jsobj.read( "<done_mugging>", tem.snippets.snip_done_mugging );
    jsobj.read( "<far_distance>", tem.snippets.snip_far_distance );
    jsobj.read( "<fire_bad>", tem.snippets.snip_fire_bad );
    jsobj.read( "<fire_in_the_hole_h>", tem.snippets.snip_fire_in_the_hole_h );
    jsobj.read( "<fire_in_the_hole>", tem.snippets.snip_fire_in_the_hole );
    jsobj.read( "<general_danger_h>", tem.snippets.snip_general_danger_h );
    jsobj.read( "<general_danger>", tem.snippets.snip_general_danger );
    jsobj.read( "<heal_self>", tem.snippets.snip_heal_self );
    jsobj.read( "<hungry>", tem.snippets.snip_hungry );
    jsobj.read( "<im_leaving_you>", tem.snippets.snip_im_leaving_you );
    jsobj.read( "<its_safe_h>", tem.snippets.snip_its_safe_h );
    jsobj.read( "<its_safe>", tem.snippets.snip_its_safe );
    jsobj.read( "<keep_up>", tem.snippets.snip_keep_up );
    jsobj.read( "<kill_npc_h>", tem.snippets.snip_kill_npc_h );
    jsobj.read( "<kill_npc>", tem.snippets.snip_kill_npc );
    jsobj.read( "<kill_player_h>", tem.snippets.snip_kill_player_h );
    jsobj.read( "<let_me_pass>", tem.snippets.snip_let_me_pass );
    jsobj.read( "<lets_talk>", tem.snippets.snip_lets_talk );
    jsobj.read( "<medium_distance>", tem.snippets.snip_medium_distance );
    jsobj.read( "<monster_warning_h>", tem.snippets.snip_monster_warning_h );
    jsobj.read( "<monster_warning>", tem.snippets.snip_monster_warning );
    jsobj.read( "<movement_noise_warning>", tem.snippets.snip_movement_noise_warning );
    jsobj.read( "<need_batteries>", tem.snippets.snip_need_batteries );
    jsobj.read( "<need_booze>", tem.snippets.snip_need_booze );
    jsobj.read( "<need_fuel>", tem.snippets.snip_need_fuel );
    jsobj.read( "<no_to_thorazine>", tem.snippets.snip_no_to_thorazine );
    jsobj.read( "<run_away>", tem.snippets.snip_run_away );
    jsobj.read( "<speech_warning>", tem.snippets.snip_speech_warning );
    jsobj.read( "<thirsty>", tem.snippets.snip_thirsty );
    jsobj.read( "<wait>", tem.snippets.snip_wait );
    jsobj.read( "<warn_sleep>", tem.snippets.snip_warn_sleep );
    jsobj.read( "<yawn>", tem.snippets.snip_yawn );
    jsobj.read( "<yes_to_lsd>", tem.snippets.snip_yes_to_lsd );
    jsobj.read( "snip_pulp_zombie", tem.snippets.snip_pulp_zombie );
    jsobj.read( "snip_heal_player", tem.snippets.snip_heal_player );
    jsobj.read( "snip_mug_dontmove", tem.snippets.snip_mug_dontmove );
    jsobj.read( "snip_wound_infected", tem.snippets.snip_wound_infected );
    jsobj.read( "snip_wound_bite", tem.snippets.snip_wound_bite );
    jsobj.read( "snip_radiation_sickness", tem.snippets.snip_radiation_sickness );
    jsobj.read( "snip_bleeding", tem.snippets.snip_bleeding );
    jsobj.read( "snip_bleeding_badly", tem.snippets.snip_bleeding_badly );
    jsobj.read( "snip_lost_blood", tem.snippets.snip_lost_blood );
    jsobj.read( "snip_bye", tem.snippets.snip_bye );
    jsobj.read( "snip_consume_cant_accept", tem.snippets.snip_consume_cant_accept );
    jsobj.read( "snip_consume_cant_consume", tem.snippets.snip_consume_cant_consume );
    jsobj.read( "snip_consume_rotten", tem.snippets.snip_consume_rotten );
    jsobj.read( "snip_consume_eat", tem.snippets.snip_consume_eat );
    jsobj.read( "snip_consume_need_item", tem.snippets.snip_consume_need_item );
    jsobj.read( "snip_consume_med", tem.snippets.snip_consume_med );
    jsobj.read( "snip_consume_nocharge", tem.snippets.snip_consume_nocharge );
    jsobj.read( "snip_consume_use_med", tem.snippets.snip_consume_use_med );
    jsobj.read( "snip_give_nope", tem.snippets.snip_give_nope );
    jsobj.read( "snip_give_to_hallucination", tem.snippets.snip_give_to_hallucination );
    jsobj.read( "snip_give_cancel", tem.snippets.snip_give_cancel );
    jsobj.read( "snip_give_dangerous", tem.snippets.snip_give_dangerous );
    jsobj.read( "snip_give_wield", tem.snippets.snip_give_wield );
    jsobj.read( "snip_give_weapon_weak", tem.snippets.snip_give_weapon_weak );
    jsobj.read( "snip_give_carry", tem.snippets.snip_give_carry );
    jsobj.read( "snip_give_carry_cant", tem.snippets.snip_give_carry_cant );
    jsobj.read( "snip_give_carry_cant_few_space", tem.snippets.snip_give_carry_cant_few_space );
    jsobj.read( "snip_give_carry_cant_no_space", tem.snippets.snip_give_carry_cant_no_space );
    jsobj.read( "snip_give_carry_too_heavy", tem.snippets.snip_give_carry_too_heavy );
    jsobj.read( "snip_wear", tem.snippets.snip_wear );
    jsobj.read( "age", tem.age );
    jsobj.read( "height", tem.height );
    jsobj.read( "str", tem.str );
    jsobj.read( "dex", tem.dex );
    jsobj.read( "int", tem.intl );
    jsobj.read( "per", tem.per );
    if( jsobj.has_object( "personality" ) ) {
        const JsonObject personality = jsobj.get_object( "personality" );
        tem.personality = npc_personality();
        tem.personality->aggression = personality.get_int( "aggression" );
        tem.personality->bravery = personality.get_int( "bravery" );
        tem.personality->collector = personality.get_int( "collector" );
        tem.personality->altruism = personality.get_int( "altruism" );
    }
    for( JsonValue jv : jsobj.get_array( "death_eocs" ) ) {
        guy.death_eocs.emplace_back( effect_on_conditions::load_inline_eoc( jv, src ) );
    }

    npc_templates.emplace( guy.idz, std::move( tem ) );
}

void npc_template::reset()
{
    npc_templates.clear();
}

void npc_template::check_consistency()
{
    for( const auto &e : npc_templates ) {
        const npc &guy = e.second.guy;
        if( !guy.myclass.is_valid() ) {
            debugmsg( "Invalid NPC class %s", guy.myclass.c_str() );
        }
        std::string first_topic = guy.chatbin.first_topic;
        if( const json_talk_topic *topic = talk_topic_all::get_talk_topic( first_topic ) ) {
            cata::flat_set<std::string> reachable_topics =
                topic->get_directly_reachable_topics( true );
            if( reachable_topics.count( "TALK_MISSION_OFFER" ) ) {
                debugmsg(
                    "NPC template \"%s\" has dialogue \"%s\" which leads unconditionally to "
                    "\"TALK_MISSION_OFFER\", which doesn't check for an available mission.  "
                    "You should probably prefer \"TALK_MISSION_LIST\"",
                    e.first.str(), first_topic );
            }
        }
    }
}

template<>
bool string_id<npc_template>::is_valid() const
{
    return npc_templates.count( *this ) > 0;
}

template<>
const npc_template &string_id<npc_template>::obj() const
{
    const auto found = npc_templates.find( *this );
    if( found == npc_templates.end() ) {
        debugmsg( "Tried to get invalid npc: %s", c_str() );
        static const npc_template dummy{};
        return dummy;
    }
    return found->second;
}

void npc::load_npc_template( const string_id<npc_template> &ident )
{
    auto found = npc_templates.find( ident );
    if( found == npc_templates.end() ) {
        debugmsg( "Tried to get invalid npc: %s", ident.c_str() );
        return;
    }
    const npc_template &tem = found->second;
    const npc &tguy = tem.guy;

    idz = ident;
    myclass = npc_class_id( tguy.myclass );
    randomize( myclass, ident );
    if( tem.gender_override != npc_template::gender::random ) {
        male = tem.gender_override == npc_template::gender::male;
    }
    name = SNIPPET.expand( male ? "<male_full_name>" : "<female_full_name>" );
    if( !tem.name_unique.empty() ) {
        name = tem.name_unique.translated();
    }
    if( !tem.name_suffix.empty() ) {
        play_name_suffix = tem.name_suffix.translated();
    }
    if( !tem.temp_suffix.empty() ) {
        custom_profession = tem.temp_suffix.translated();
    }
    fac_id = tguy.fac_id;
    set_fac( fac_id );
    attitude = tguy.attitude;
    mission = tguy.mission;
    chatbin.first_topic = tguy.chatbin.first_topic;
    chatbin.talk_radio = tguy.chatbin.talk_radio;
    chatbin.talk_leader = tguy.chatbin.talk_leader;
    chatbin.talk_friend = tguy.chatbin.talk_friend;
    chatbin.talk_stole_item = tguy.chatbin.talk_stole_item;
    chatbin.talk_wake_up = tguy.chatbin.talk_wake_up;
    chatbin.talk_mug = tguy.chatbin.talk_mug;
    chatbin.talk_stranger_aggressive = tguy.chatbin.talk_stranger_aggressive;
    chatbin.talk_stranger_scared = tguy.chatbin.talk_stranger_scared;
    chatbin.talk_stranger_wary = tguy.chatbin.talk_stranger_wary;
    chatbin.talk_stranger_friendly = tguy.chatbin.talk_stranger_friendly;
    chatbin.talk_stranger_neutral = tguy.chatbin.talk_stranger_neutral;
    chatbin.talk_friend_guard = tguy.chatbin.talk_friend_guard;
    chatbin.talk_mission_inquire = tguy.chatbin.talk_mission_inquire;
    chatbin.talk_mission_describe_urgent = tguy.chatbin.talk_mission_describe_urgent;

    for( const mission_type_id &miss_id : tguy.miss_ids ) {
        add_new_mission( mission::reserve_new( miss_id, getID() ) );
    }
    death_eocs = tguy.death_eocs;
}

npc::~npc()
{
    if( getID().is_valid() ) {
        llm_intent_state_map().erase( getID() );
    }
}

void npc::randomize( const npc_class_id &type, const npc_template_id &tem_id )
{
    if( !getID().is_valid() ) {
        setID( g->assign_npc_id() );
    }
    if( type.is_null() || type == NC_NONE ) {
        Character::randomize( false );
        starting_inv_passtime();
        return;
    }

    set_wielded_item( item( itype_id::NULL_ID(), calendar::turn_zero ) );
    randomize_personality();
    moves = 100;
    mission = NPC_MISSION_NULL;
    male = one_in( 2 );
    pick_name();
    randomize_height();
    set_base_age( rng( NPC_RAND_AGE_MIN, NPC_RAND_AGE_MAX ) );
    int str_base = dice( 4, 3 );
    int dex_base = dice( 4, 3 );
    int int_base = dice( 4, 3 );
    int per_base = dice( 4, 3 );

    if( tem_id.is_valid() ) {
        const npc_template &tem = tem_id.obj();
        portrait_filename = tem.unique_portrait_filename;
        if( tem.personality.has_value() ) {
            personality.aggression = tem.personality->aggression;
            personality.bravery = tem.personality->bravery;
            personality.collector = tem.personality->collector;
            personality.altruism = tem.personality->altruism;
        }
        if( tem.str.has_value() ) {
            str_base = tem.str.value();
        }
        if( tem.dex.has_value() ) {
            dex_base = tem.dex.value();
        }
        if( tem.intl.has_value() ) {
            int_base = tem.intl.value();
        }
        if( tem.per.has_value() ) {
            per_base = tem.per.value();
        }
        if( tem.height.has_value() ) {
            set_base_height( tem.height.value() );
        }
        if( tem.age.has_value() ) {
            set_base_age( tem.age.value() );
        }
    }

    if( !type.is_valid() ) {
        debugmsg( "Invalid NPC class %s", type.c_str() );
        myclass = npc_class_id::NULL_ID();
    } else {
        myclass = type;
    }

    set_str_base( str_base + myclass->roll_strength() );
    set_dex_base( dex_base + myclass->roll_dexterity() );
    set_int_base( int_base + myclass->roll_intelligence() );
    set_per_base( per_base + myclass->roll_perception() );

    personality.aggression += myclass->roll_aggression();
    personality.bravery += myclass->roll_bravery();
    personality.collector += myclass->roll_collector();
    personality.altruism += myclass->roll_altruism();

    personality.aggression = std::clamp<int8_t>( personality.aggression,
                             NPC_PERSONALITY_MIN, NPC_PERSONALITY_MAX );
    personality.bravery = std::clamp<int8_t>( personality.bravery,
                          NPC_PERSONALITY_MIN, NPC_PERSONALITY_MAX );
    personality.collector = std::clamp<int8_t>( personality.collector,
                            NPC_PERSONALITY_MIN, NPC_PERSONALITY_MAX );
    personality.altruism = std::clamp<int8_t>( personality.altruism,
                           NPC_PERSONALITY_MIN, NPC_PERSONALITY_MAX );

    for( Skill &skill : Skill::skills ) {
        int level = myclass->roll_skill( skill.ident() );

        set_skill_level( skill.ident(), level );
    }

    catchup_skills();
    set_body();
    recalc_hp();
    int days_since_cata = to_days<int>( calendar::turn - calendar::start_of_cataclysm );
    double time_influence = days_since_cata >= 180 ? 3.0 : 6.0 - 3.0 * days_since_cata / 180.0;
    double weight_percent = std::clamp<double>( chi_squared_roll( time_influence ) / 5.0,
                            0.2, 5.0 );
    set_stored_kcal( weight_percent * get_healthy_kcal() );
    if( !needs_food() ) {
        set_stored_kcal( get_healthy_kcal() );
    }
    starting_weapon( myclass );
    starting_clothes( *this, myclass, male );
    starting_inv( *this, myclass );
    has_new_items = true;
    clear_mutations();

    // Add fixed traits
    for( const trait_and_var &cur : trait_group::traits_from( myclass->traits ) ) {
        const trait_id &tid = cur.trait;
        const std::string &var = cur.variant;
        set_mutation( tid, tid->variant( var ) );
    }

    // Add personality traits
    generate_personality_traits();

    // Run mutation rounds
    for( const auto &mr : myclass->mutation_rounds ) {
        int rounds = mr.second.roll();
        for( int i = 0; i < rounds; ++i ) {
            mutate_category( mr.first );
        }
    }
    // Add bionics
    for( const auto &bl : myclass->bionic_list ) {
        int chance = bl.second;
        if( rng( 0, 100 ) <= chance ) {
            add_bionic( bl.first );
        }
    }
    // Add proficiencies
    for( const proficiency_id &prof : myclass->_starting_proficiencies ) {
        add_proficiency( prof, false, true );
    }
    if( myclass->is_common() ) {
        add_default_background();
        set_skills_from_hobbies( true ); // Only trains skills that are still at 0 at this point
        set_proficiencies_from_hobbies();
        set_recipes_from_hobbies();
        set_bionics_from_hobbies(); // Just in case, for mods
    }

    // Add martial arts
    learn_ma_styles_from_traits();
    // Add spells for magiclysm mod
    for( const std::pair<const spell_id, int> &spell_pair : myclass->_starting_spells ) {
        this->magic->learn_spell( spell_pair.first, *this, true );
        spell &sp = this->magic->get_spell( spell_pair.first );
        while( sp.get_level() < spell_pair.second && !sp.is_max_level( *this ) ) {
            sp.gain_level( *this );
        }
    }

    // Initialize the previously unset rate without reordering the existing
    // body/equipment generation draws. Creation EOCs see the completed body.
    randomize_heartrate();
    // Add eocs
    effect_on_conditions::load_new_character( *this );
}

void npc::catchup_skills()
{
    const int cataclysm_days = to_days<int>( calendar::turn - calendar::start_of_cataclysm );
    const int level_cap = get_option<int>( "EXTRA_NPC_SKILL_LEVEL_CAP" );
    const SkillLevelMap &skills_map = get_all_skills();
    // Exp actually multiplied by 100 in Character::practice
    const int min_exp = get_option<int>( "MIN_CATCHUP_EXP_PER_POST_CATA_DAY" );
    const int max_exp = get_option<int>( "MAX_CATCHUP_EXP_PER_POST_CATA_DAY" );

    for( int i = 0; i < cataclysm_days; i++ ) {
        const int npc_exp_gained = rng( min_exp, max_exp );
        const std::pair<const skill_id, SkillLevel> &pair = random_entry( skills_map );

        // This resets focus to equilibrium before every practice, so NPCs with bonus learning/focus
        // will have that reflected by the *actual* gained exp.
        mod_focus( calc_focus_equilibrium( true ) - get_focus() );

        practice( pair.first, npc_exp_gained, level_cap, false, true );
    }
}

void npc::clear_personality_traits()
{
    for( const trait_id &trait : get_functioning_mutations() ) {
        if( trait.obj().personality_score ) {
            unset_mutation( trait );
        }
    }
}

void npc::generate_personality_traits()
{
    npc_personality &ur = personality;
    for( const mutation_branch &mdata : mutation_branch::get_all() ) {
        if( mdata.personality_score ) {
            const auto &required = mdata.personality_score;
            // This looks intimidating, but it's really just a bounds check, repeated for every personality score.
            if( ( required->min_aggression <= ur.aggression && ur.aggression <= required->max_aggression ) &&
                ( required->min_bravery <= ur.bravery && ur.bravery <= required->max_bravery ) &&
                ( required->min_collector <= ur.collector && ur.collector <= required->max_collector ) &&
                ( required->min_altruism <= ur.altruism && ur.altruism <= required->max_altruism ) ) {
                set_mutation( mdata.id );
            }
        }
    }
}

void npc::randomize_personality()
{
    personality.aggression = rng( NPC_PERSONALITY_MIN, NPC_PERSONALITY_MAX );
    personality.bravery = rng( -3, NPC_PERSONALITY_MAX );
    personality.collector = rng( -1, NPC_PERSONALITY_MAX );
    // Normal distribution. Mean = 0, stddev = 3, clamp at NPC_PERSONALITY_MIN and NPC_PERSONALITY_MAX. Rounded to return integer value.
    personality.altruism = std::round( std::clamp( normal_roll( 0, 3 ),
                                       static_cast<double>( NPC_PERSONALITY_MIN ), static_cast<double>( NPC_PERSONALITY_MAX ) ) );
}

void npc::learn_ma_styles_from_traits()
{
    for( const trait_id &iter : get_functioning_mutations() ) {
        if( !iter->initial_ma_styles.empty() ) {
            std::vector<matype_id> shuffled_trait_styles = iter->initial_ma_styles;
            std::shuffle( shuffled_trait_styles.begin(), shuffled_trait_styles.end(), rng_get_engine() );

            for( const matype_id &style : shuffled_trait_styles ) {
                if( !martial_arts_data->has_martialart( style ) ) {
                    martial_arts_data->learn_style( style, false );
                    break;
                }
            }
        }
    }
}

void npc::randomize_from_faction( faction *fac )
{
    // Personality = aggression, bravery, altruism, collector
    set_fac( fac->id );
    randomize( npc_class_id::NULL_ID() );
}

void npc::set_fac( const faction_id &id )
{
    if( my_fac ) {
        my_fac->remove_member( getID() );
    }
    my_fac = g->faction_manager_ptr->get( id );
    if( my_fac ) {
        if( !is_fake() && !is_hallucination() ) {
            my_fac->add_to_membership( getID(), disp_name(), known_to_u );
        }
        fac_id = my_fac->id;
    } else {
        return;
    }
    apply_ownership_to_inv();
}

void npc::apply_ownership_to_inv()
{
    for( item *&e : inv_dump() ) {
        e->set_owner( *this );
    }
}

faction_id npc::get_fac_id() const
{
    return fac_id;
}

faction *npc::get_faction() const
{
    if( !my_fac ) {
        return g->faction_manager_ptr->get( faction_no_faction );
    }
    return my_fac;
}

// item id from group "<class-name>_<what>" or from fallback group
// may still be a null item!
static item random_item_from( const npc_class_id &type, const std::string &what,
                              const item_group_id &fallback )
{
    item result = item_group::item_from( item_group_id( type.str() + "_" + what ), calendar::turn );
    if( result.is_null() ) {
        result = item_group::item_from( fallback, calendar::turn );
    }
    return result;
}

// item id from "<class-name>_<what>" or from "npc_<what>"
static item random_item_from( const npc_class_id &type, const std::string &what )
{
    return random_item_from( type, what, item_group_id( "npc_" + what ) );
}

// item id from "<class-name>_<what>_<gender>" or from "npc_<what>_<gender>"
static item get_clothing_item( const npc_class_id &type, const std::string &what, bool male )
{
    item result;
    //Check if class has gendered clothing
    //Then check if it has an ungendered version
    //Only if all that fails, grab from the default class.
    if( male ) {
        result = random_item_from( type, what + "_male", item_group_id::NULL_ID() );
    } else {
        result = random_item_from( type, what + "_female", item_group_id::NULL_ID() );
    }
    if( result.is_null() ) {
        if( male ) {
            result = random_item_from( type, what, item_group_id( "npc_" + what + "_male" ) );
        } else {
            result = random_item_from( type, what, item_group_id( "npc_" + what + "_female" ) );
        }
    }

    return result;
}

void starting_clothes( npc &who, const npc_class_id &type, bool male )
{
    std::vector<item> ret;
    if( item_group::group_is_defined( type->worn_override ) ) {
        ret = item_group::items_from( type->worn_override );
    } else {
        ret.reserve( 18 );
        ret.push_back( get_clothing_item( type, "pants", male ) );
        ret.push_back( get_clothing_item( type, "shirt", male ) );
        ret.push_back( get_clothing_item( type, "underwear_top", male ) );
        ret.push_back( get_clothing_item( type, "underwear_bottom", male ) );
        ret.push_back( get_clothing_item( type, "underwear_feet", male ) );
        ret.push_back( get_clothing_item( type, "shoes", male ) );
        ret.push_back( random_item_from( type, "gloves" ) );
        ret.push_back( random_item_from( type, "coat" ) );
        ret.push_back( random_item_from( type, "vest" ) );
        ret.push_back( random_item_from( type, "masks" ) );
        // Why is the alternative group not named "npc_glasses" but "npc_eyes"?
        ret.push_back( random_item_from( type, "glasses", Item_spawn_data_npc_eyes ) );
        ret.push_back( random_item_from( type, "hat" ) );
        ret.push_back( random_item_from( type, "scarf" ) );
        ret.push_back( random_item_from( type, "storage" ) );
        ret.push_back( random_item_from( type, "holster" ) );
        ret.push_back( random_item_from( type, "belt" ) );
        ret.push_back( random_item_from( type, "wrist" ) );
        ret.push_back( random_item_from( type, "extra" ) );
    }

    who.worn.on_takeoff( who );
    who.clear_worn();
    for( item &it : ret ) {
        if( it.has_flag( flag_VARSIZE ) ) {
            it.set_flag( flag_FIT );
        }
        if( who.can_wear( it ).success() ) {
            it.on_wear( who );
            who.worn.wear_item( who, it, false, false, true, true );
            it.set_owner( who );
        }
    }
}

// vector or list, they both have iterators so just template it so i can reuse
template <typename T>
static bool add_or_stash_item_list( npc &who, const T &item_list )
{
    bool ret = false;
    for( const item &it : item_list ) {
        item_location loc = who.i_add( it, true, nullptr, nullptr, false, false );
        if( loc.where() == item_location::type::invalid ) {
            ret = true;
            who.stash_temporary_load_item( it );
        }
    }
    return ret;
}

void starting_inv( npc &who, const npc_class_id &type )
{
    std::list<item> res;
    if( item_group::group_is_defined( type->carry_override ) ) {
        add_or_stash_item_list( who, item_group::items_from( type->carry_override ) );
        return;
    }

    // TODO: Move to npc_class
    // NC_COWBOY and NC_BOUNTY_HUNTER get double
    int multiplier = ( type == NC_COWBOY || type == NC_BOUNTY_HUNTER ) ? 2 : 1;
    starting_inv_ammo( who, res, multiplier );

    if( type == NC_ARSONIST ) {
        res.emplace_back( itype_molotov );
    }

    int qty = ( type == NC_EVAC_SHOPKEEP ) ? 5 : 2;
    qty = rng( qty, qty * 3 );

    while( qty-- != 0 ) {
        item tmp = random_item_from( type, "misc" ).in_its_container();
        if( !tmp.is_null() ) {
            if( !one_in( 3 ) && tmp.has_flag( flag_VARSIZE ) ) {
                tmp.set_flag( flag_FIT );
            }
            if( who.can_pickVolume( tmp ) ) {
                res.push_back( tmp );
            }
        }
    }

    res.erase( std::remove_if( res.begin(), res.end(), [&]( const item & e ) {
        return e.has_flag( flag_TRADER_AVOID );
    } ), res.end() );
    for( item &it : res ) {
        it.set_owner( who );
    }

    add_or_stash_item_list( who, res );
}

/**
Give npc ammo for ranged weapon
@param res - list of items to return
@param multiplier - magazine/ammo quantity multiplier
*/
void starting_inv_ammo( npc &who, std::list<item> &res, int multiplier )
{
    // If wielding a gun, get some additional ammo for it
    const item_location weapon = who.get_wielded_item();
    int ammo_quantity;
    item ammo = item();
    ammo_quantity = rng( 1, 2 ) * multiplier;
    if( weapon && weapon->is_gun() ) {
        const std::vector<itype_id> well_defaults = weapon->magazines_default();
        std::vector<itype_id> non_null_defaults;
        for( const itype_id &mag_id : well_defaults ) {
            if( !mag_id.is_null() ) {
                non_null_defaults.push_back( mag_id );
            }
        }
        if( !non_null_defaults.empty() ) {
            // One filled mag per well, cycling until count met or no carry space.
            for( int i = 0; i < ammo_quantity; ++i ) {
                ammo = item( non_null_defaults[i % non_null_defaults.size()] );
                ammo.ammo_set( ammo.ammo_default() );
                if( !who.can_stash( ammo ) ) {
                    break;
                }
                res.push_back( ammo );
            }
        } else if( !weapon->ammo_default().is_null() ) {
            ammo = item( weapon->ammo_default() );
            while( ammo_quantity-- != 0 && who.can_stash( ammo ) ) {
                res.push_back( ammo );
            }
        }
    }
}

void npc::starting_inv_passtime()
{
    static int max_time = to_days<int>( 180_days );
    auto found_good_item = []( int day ) {
        return ( x_in_y( day, max_time ) ? NC_NONE_HARDENED : NC_NONE );
    };

    std::map<const bodypart_id, int> starting_coverage;
    for( const bodypart_id &part : get_all_body_parts() ) {
        starting_coverage.emplace( part, worn.get_coverage( part ) );
    }

    int days_since_cata = std::min( to_days<int>( calendar::turn - calendar::start_of_cataclysm ),
                                    max_time );
    //give storage item if too little volume
    if( worn.volume_capacity() < 10000_ml ) {
        item storage = random_item_from( found_good_item( days_since_cata ), "storage" );
        starting_inv_wear_item( this, storage );
    }
    //damage worn starting equipment
    starting_inv_damage_worn( days_since_cata );
    //replace equipment for basic coverage
    for( const bodypart_id &part : get_all_body_parts() ) {
        int cov = worn.get_coverage( part );
        if( cov < starting_coverage[part] || cov == 0 ) {
            item clothing = random_item_from( found_good_item( days_since_cata ),
                                              io::enum_to_string( part->primary_limb_type() ) );
            if( one_in( 2 ) ) {
                clothing.inc_damage(); //lightly used equipment
            }
            starting_inv_wear_item( this, clothing );
        }
    }
    //if no weapon on person, give one based on best weapon skill
    npc_class_id found_weapon_quality = found_good_item( days_since_cata );
    bool found_great_weapon = found_weapon_quality == NC_NONE_HARDENED;
    bool has_ranged_weapon = false;
    bool has_melee_weapon = false;
    visit_items( [&found_great_weapon, &has_ranged_weapon,
                         &has_melee_weapon]( const item_location & loc ) {
        if( loc->is_melee() && !loc->is_armor() ) {
            //if a great weapon was selected, poor weapons don't count
            if( !found_great_weapon || loc->base_damage_melee().total_damage() >= MELEE_STAT * 2 ) {
                has_melee_weapon = true;
            }
            return VisitResponse::ABORT;
        } else if( loc->is_gun() ) {
            has_ranged_weapon = true;
            return VisitResponse::ABORT;
        }
        return VisitResponse::NEXT;
    } );
    if( !has_melee_weapon && !has_ranged_weapon ) {
        starting_weapon( found_weapon_quality );
        //additional ammo guaranteed if given a weapon
        std::list<item> res;
        starting_inv_ammo( *this, res, 1 );
        for( item &ammo : res ) {
            try_add( ammo, nullptr, nullptr, false );
        }
    }

    //extra items if storage allows
    int items_added = 0;
    int items_limit = 2 + rng_normal( 4 * ( static_cast<double>( std::min( days_since_cata,
                                            max_time ) ) / static_cast<double>( max_time ) ) );
    if( one_in( 16 ) ) {
        items_limit += rng( 8, 12 );
    } else if( one_in( 16 ) ) {
        items_limit = rng( 1, 2 );
    }
    do {
        item next_to_add = random_item_from( found_good_item( days_since_cata ), "extra" );
        if( can_stash( next_to_add ) ) {
            if( !next_to_add.has_flag( flag_TRADER_AVOID ) ) {
                next_to_add.set_owner( *this );
                try_add( next_to_add, nullptr, nullptr, false );
            }
        } else {
            break;
        }
        items_added++;
    } while( items_added <= items_limit );
}

void npc::starting_inv_wear_item( npc *who, item &it )
{
    if( it.has_flag( flag_VARSIZE ) ) {
        it.set_flag( flag_FIT );
    }
    if( who->can_wear( it ).success() ) {
        it.on_wear( *who );
        who->worn.wear_item( *who, it, false, false );
        it.set_owner( *who );
    }
}

void npc::revert_after_activity()
{
    // Self-initiated pulp may temporarily run while an ordinary job's route
    // remains parked in destination_activity. Finishing or abandoning pulp must
    // preserve that job and its backlog; move() replans its route from here.
    if( activity.id() == activity_id( "ACT_PULP" ) &&
        !peek_destination_activity().is_null() ) {
        activity = player_activity();
        current_activity_id = peek_destination_activity().id();
        return;
    }
    // task put aside to rest keeps the NPC's mission and attitude
    if( !suspended_task ) {
        mission = previous_mission;
        attitude = previous_attitude;
    }
    activity = player_activity();
    current_activity_id = activity_id::NULL_ID();
    clear_destination();
    backlog.clear();
    activity_handlers::clean_may_activity_occupancy_items_var( *this );
}

void npc::drop_suspended_task()
{
    suspended_task.reset();
}

npc_mission npc::get_previous_mission() const
{
    return previous_mission;
}

npc_attitude npc::get_previous_attitude()
{
    return previous_attitude;
}

bool npc::get_known_to_u() const
{
    return known_to_u;
}

void npc::set_known_to_u( bool known )
{
    known_to_u = known;
    if( my_fac ) {
        my_fac->add_to_membership( getID(), disp_name(), known_to_u );
    }
}

void npc::on_move( const tripoint_abs_ms &old_pos )
{
    Character::on_move( old_pos );
    npc_tactics::moved( *this, old_pos );
    const point_abs_om pos_om_old = project_to<coords::om>( old_pos.xy() );
    const point_abs_om pos_om_new = project_to<coords::om>( pos_abs().xy() );
    if( !is_fake() && pos_om_old != pos_om_new ) {
        overmap &om_old = overmap_buffer.get( pos_om_old );
        overmap &om_new = overmap_buffer.get( pos_om_new );
        if( !unique_id.empty() ) {
            g->update_unique_npc_location( unique_id, pos_om_new );
        }
        if( const auto ptr = om_old.erase_npc( getID() ) ) {
            om_new.insert_npc( ptr );
        } else {
            // Don't move the npc pointer around to avoid having two overmaps
            // with the same npc pointer
            debugmsg( "could not find npc %s on its old overmap", get_name() );
        }
    }
}

void npc::travel_overmap( const tripoint_abs_omt &pos )
{
    const int max_coord = coords::map_squares_per( coords::omt ) - 1;
    const point_rel_ms offset( rng( 0, max_coord ), rng( 0, max_coord ) );
    travel_overmap( project_to<coords::ms>( pos ) + offset );
}

void npc::travel_overmap( const tripoint_abs_ms &position )
{
    const tripoint_abs_omt pos = project_to<coords::omt>( position );
    const point_abs_om pos_om_old = project_to<coords::om>( pos_abs_omt().xy() );
    const bool completes_assigned_route = is_travelling() && pos == goal &&
                                          pos != pos_abs_omt() && !omt_path.empty() && omt_path.front() == goal &&
                                          omt_path.back() == pos;
    spawn_at_precise( position );
    const point_abs_om pos_om_new = project_to<coords::om>( pos_abs_omt().xy() );
    if( pos_abs_omt() == goal ) {
        if( completes_assigned_route && live_bandit_scout_watch_order_pending( *this ) ) {
            // The motor completed this live order, but the pair owner has not
            // consumed it yet. Keep the assigned goal, not a new arrival flag.
            omt_path.clear();
        } else {
            reach_omt_destination();
        }
    }
    if( !is_fake() && pos_om_old != pos_om_new ) {
        overmap &om_old = overmap_buffer.get( pos_om_old );
        overmap &om_new = overmap_buffer.get( pos_om_new );
        if( const auto ptr = om_old.erase_npc( getID() ) ) {
            om_new.insert_npc( ptr );
        } else {
            // Don't move the npc pointer around to avoid having two overmaps
            // with the same npc pointer
            debugmsg( "could not find npc %s on its old overmap", get_name() );
        }
    }
}

void npc::spawn_at_omt( const tripoint_abs_omt &p )
{
    const int max_coord = coords::map_squares_per( coords::omt ) - 1;
    const point_rel_ms local_pos( rng( 0, max_coord ), rng( 0, max_coord ) );
    spawn_at_precise( project_to<coords::ms>( p ) + local_pos );
}

void npc::spawn_at_precise( const tripoint_abs_ms &p )
{
    set_pos_abs_only( p );
}

void npc::place_on_map( map *here )
{
    if( g->is_empty( here, pos_abs() ) || is_mounted() ) {
        return;
    }

    const tripoint_bub_ms pos = pos_bub( *here );

    for( const tripoint_bub_ms &p : closest_points_first( pos, 1, SEEX + 1 ) ) {
        if( g->is_empty( p ) ) {
            setpos( *here, p );
            return;
        }
    }

    debugmsg( "Failed to place NPC in a valid location near %s", pos.to_string() );
}

std::pair<skill_id, int> npc::best_combat_skill( combat_skills subset, bool randomize ) const
{
    std::vector<std::pair<skill_id, SkillLevel>> skill_subset;
    std::pair<skill_id, int> default_skill( skill_stabbing, 0 );
    int highest_level;

    for( const std::pair<const skill_id, SkillLevel> &p : *_skills ) {
        if( p.first.obj().is_combat_skill() ) {
            switch( subset ) {
                case combat_skills::ALL:
                    break;
                case combat_skills::NO_GENERAL:
                    if( p.first == skill_dodge || p.first == skill_gun || p.first == skill_melee ) {
                        continue;
                    }
                    break;
                case combat_skills::WEAPONS_ONLY:
                    if( p.first == skill_dodge || p.first == skill_gun || p.first == skill_melee ||
                        p.first == skill_unarmed || p.first == skill_launcher ) {
                        continue;
                    }
                    break;
                case combat_skills::WEAPONS_ONLY_NO_THROW:
                    if( p.first == skill_dodge || p.first == skill_gun || p.first == skill_melee ||
                        p.first == skill_unarmed || p.first == skill_launcher || p.first == skill_throw ) {
                        continue;
                    }
                    break;
            }

            skill_subset.emplace_back( p );
        }
    }
    // The follower panel can inspect a post with no recorded skill in this subset.
    if( skill_subset.empty() ) {
        return default_skill;
    }
    std::sort( skill_subset.begin(), skill_subset.end(), []( std::pair<skill_id, SkillLevel> &s1,
    std::pair<skill_id, SkillLevel> &s2 ) {
        return s1.second.level() > s2.second.level();
    } );
    highest_level = skill_subset.front().second.level();

    std::list<std::pair<skill_id, SkillLevel>> tied_skills;
    for( const std::pair<skill_id, SkillLevel> &p : skill_subset ) {
        if( p.second == highest_level ) {
            tied_skills.emplace_back( p );
        }
    }

    if( tied_skills.size() == skill_subset.size() ) {
        default_skill.second = highest_level;
        if( randomize ) {
            default_skill.first = random_entry( tied_skills ).first;
        }
        return default_skill;
    }

    skill_id return_skill = randomize ? random_entry( tied_skills ).first :
                            tied_skills.front().first;
    return std::pair<skill_id, int>( return_skill, highest_level );
}

void npc::starting_weapon( const npc_class_id &type )
{
    if( item_group::group_is_defined( type->weapon_override ) ) {
        set_wielded_item( item_group::item_from( type->weapon_override, calendar::turn ) );
        return;
    }

    const skill_id best = best_combat_skill( combat_skills::WEAPONS_ONLY_NO_THROW, true ).first;

    if( best == skill_stabbing ) {
        set_wielded_item( random_item_from( type, "stabbing", Item_spawn_data_survivor_stabbing ) );
    } else if( best == skill_bashing ) {
        set_wielded_item( random_item_from( type, "bashing", Item_spawn_data_survivor_bashing ) );
    } else if( best == skill_cutting ) {
        set_wielded_item( random_item_from( type, "cutting", Item_spawn_data_survivor_cutting ) );
    } else if( best == skill_throw ) {
        set_wielded_item( random_item_from( type, "throw" ) );
    } else if( best == skill_archery ) {
        set_wielded_item( random_item_from( type, "archery" ) );
        item quiver = random_item_from( type, "quiver" );
        starting_inv_wear_item( this, quiver );
    } else if( best == skill_pistol ) {
        set_wielded_item( random_item_from( type, "pistol", Item_spawn_data_guns_pistol_common ) );
    } else if( best == skill_shotgun ) {
        set_wielded_item( random_item_from( type, "shotgun", Item_spawn_data_guns_shotgun_common ) );
    } else if( best == skill_smg ) {
        set_wielded_item( random_item_from( type, "smg", Item_spawn_data_guns_smg_common ) );
    } else if( best == skill_rifle ) {
        set_wielded_item( random_item_from( type, "rifle", Item_spawn_data_guns_rifle_common ) );
    }
    item_location weapon = get_wielded_item();
    if( weapon ) {
        if( weapon->is_gun() ) {
            const std::vector<itype_id> well_defaults = weapon->magazines_default();
            const bool is_multi_well = well_defaults.size() > 1;
            bool any_well_default = false;
            for( const itype_id &mag_id : well_defaults ) {
                if( !mag_id.is_null() ) {
                    any_well_default = true;
                    break;
                }
            }
            if( is_multi_well && any_well_default ) {
                weapon->dress_magazine_wells( /*insert_default_mag=*/true, /*fill_with_default_ammo=*/true );
            } else if( !weapon->magazine_default().is_null() ) {
                weapon->ammo_set( weapon->magazine_default()->magazine->default_ammo );
            } else if( !weapon->ammo_default().is_null() ) {
                weapon->ammo_set( weapon->ammo_default() );
            } else {
                debugmsg( "tried setting ammo for %s which has no magazine or ammo", weapon->typeId().c_str() );
            }
            //You should be able to wield your starting weapon
            if( !meets_stat_requirements( *weapon ) ) {
                if( weapon->get_min_str() > get_str() ) {
                    set_str_base( weapon->get_min_str() );
                }
                if( weapon->type->min_dex > get_dex() ) {
                    set_dex_base( weapon->type->min_dex );
                }
                if( weapon->type->min_int > get_int() ) {
                    set_int_base( weapon->type->min_int );
                }
                if( weapon->type->min_per > get_per() ) {
                    set_per_base( weapon->type->min_per );
                }
            }
        }

        cata::event e = cata::event::make<event_type::character_wields_item>( getID(), weapon->typeId() );
        get_event_bus().send_with_talker( this, &weapon, e );

        weapon->set_owner( get_faction()->id );
    }
}

bool npc::can_read( const item &book, std::vector<std::string> &fail_reasons )
{
    Character *pl = dynamic_cast<Character *>( this );
    if( !pl ) {
        return false;
    }
    read_condition_result condition = check_read_condition( book );
    if( condition & read_condition_result::NOT_BOOK ) {
        fail_reasons.push_back( string_format( _( "This %s is not good reading material." ),
                                               book.tname() ) );
        return false;
    }
    if( condition & read_condition_result::CANT_UNDERSTAND ) {
        fail_reasons.push_back( string_format( _( "I'm not smart enough to read this book." ) ) );
        return false;
    }
    if( condition & read_condition_result::MASTERED ) {
        fail_reasons.push_back( string_format( _( "I won't learn anything from this book." ) ) );
        return false;
    }

    // Check for conditions that disqualify us
    if( condition & read_condition_result::ILLITERATE ) {
        fail_reasons.emplace_back( _( "I can't read!" ) );
    } else if( condition & read_condition_result::NEED_GLASSES ) {
        fail_reasons.emplace_back( _( "I can't read without my glasses." ) );
    } else if( condition & read_condition_result::TOO_DARK  &&
               !has_flag( json_flag_READ_IN_DARKNESS ) ) {
        // Too dark to read only applies if the player can read to himself
        fail_reasons.emplace_back( _( "It's too dark to read!" ) );
        return false;
    }
    return true;
}

time_duration npc::time_to_read( const item &book, const Character &reader ) const
{
    const auto &type = book.type->book;
    const skill_id &skill = type->skill;
    // The reader's reading speed has an effect only if they're trying to understand the book as they read it
    // Reading speed is assumed to be how well you learn from books (as opposed to hands-on experience)
    const bool try_understand = reader.fun_to_read( book ) ||
                                reader.get_knowledge_level( skill ) < type->level;
    int reading_speed = try_understand ? std::max( reader.read_speed(), read_speed() ) : read_speed();

    time_duration retval = type->time * reading_speed / 100;
    retval *= std::min( fine_detail_vision_mod(), reader.fine_detail_vision_mod() );

    if( type->intel > reader.get_int() && !reader.has_trait( trait_PROF_DICEMASTER ) ) {
        retval += type->time * ( time_duration::from_seconds( type->intel - reader.get_int() ) /
                                 1_minutes );
    }
    return retval;
}

void npc::do_npc_read( bool ebook )
{
    // Can read items from inventory or within one tile (including in vehicles)
    Character *npc_player = as_character();
    if( !npc_player ) {
        return;
    }

    item_location book;
    item_location ereader;

    if( !ebook ) {
        book = game_menus::inv::read( *npc_player );
    } else {
        ereader = game_menus::inv::ereader_to_use( *npc_player );
        if( !ereader ) {
            add_msg( _( "Never mind." ) );
            return;
        }
        book = game_menus::inv::ebookread( *npc_player, ereader );
    }

    if( !book ) {
        add_msg( _( "Never mind." ) );
        return;
    }

    std::vector<std::string> fail_reasons;
    Character *npc_character = as_character();
    if( !npc_character ) {
        return;
    }

    book = book.obtain( *npc_character );
    if( can_read( *book, fail_reasons ) ) {
        add_msg_if_player_sees( pos_bub(), _( "%s starts reading." ), disp_name() );

        // NPCs can't read to other NPCs yet
        const time_duration time_taken = time_to_read( *book, *this );

        // NPCs read until they gain a level
        read_activity_actor actor( time_taken, book, ereader, true, getID().get_value() );
        assign_activity( actor );

    } else {
        for( const std::string &reason : fail_reasons ) {
            say( reason );
        }
    }
}

bool npc::wear_if_wanted( const item &it, std::string &reason )
{
    // Note: this function isn't good enough to use with NPC AI alone
    // Restrict it to player's orders for now
    if( !it.is_armor() ) {
        reason = _( "This can't be worn." );
        return false;
    }

    // Splints ignore limits, but only when being equipped on a broken part
    // TODO: Drop splints when healed
    if( it.has_flag( flag_SPLINT ) ) {
        for( const bodypart_id &bp : get_all_body_parts( get_body_part_flags::only_main ) ) {
            if( is_limb_broken( bp ) && !has_effect( effect_mending, bp.id() ) &&
                it.covers( bp ) ) {
                reason = chat_snippets().snip_wear.translated();
                return !!wear_item( it, false );
            }
        }
    }

    while( !worn.empty() ) {
        size_t size_before = worn.size();
        // Strip until we can put the new item on
        // This is one of the reasons this command is not used by the AI
        if( can_wear( it ).success() ) {
            // TODO: Hazmat/power armor makes this not work due to 1 boots/headgear limit

            if( !!wear_item( it, false ) ) {
                reason = chat_snippets().snip_wear.translated();
                return true;
            } else {
                reason = _( "I tried but couldn't wear it." );
                return false;
            }
        }
        // Otherwise, maybe we should take off one or more items and replace them
        bool took_off = false;
        for( const bodypart_id &bp : get_all_body_parts() ) {
            if( !it.covers( bp ) ) {
                continue;
            }
            // Find an item that covers the same body part as the new item
            item_location armor_covering = worn.first_item_covering_bp( *this, bp );
            if( armor_covering && !( is_limb_broken( bp ) && armor_covering->has_flag( flag_SPLINT ) ) ) {
                //create an item_location for player::takeoff to handle.
                took_off = takeoff( armor_covering );
                break;
            }
        }

        if( !took_off || worn.size() >= size_before ) {
            // Shouldn't happen, but does
            reason = _( "I tried but couldn't wear it." );
            return false;
        }
    }
    reason = chat_snippets().snip_wear.translated();
    return worn.empty() && wear_item( it, false );
}

void npc::stow_item( item &it )
{
    map &here = get_map();

    bool stow_bionic_weapon = is_using_bionic_weapon()
                              && get_wielded_item().get_item() == &it;
    if( stow_bionic_weapon ) {
        deactivate_or_discharge_bionic_weapon( true );
        return;
    }

    bool avatar_sees = get_player_view().sees( here, pos_bub( here ) );
    if( wear_item( it, false ) ) {
        // Wearing the item was successful, remove weapon and post message.
        if( avatar_sees ) {
            add_msg_if_npc( m_info, _( "<npcname> wears the %s." ), it.tname() );
        }
        remove_item( it );
        mod_moves( -item_wear_cost( it ) );
        // Weapon cannot be worn or wearing was not successful. Store it in inventory if possible,
        // otherwise drop it.
    } else if( can_stash( it ) ) {
        item_location ret = i_add( remove_item( it ), true, nullptr, nullptr, true, false );
        if( avatar_sees ) {
            add_msg_if_npc( m_info, _( "<npcname> puts away the %s." ), ret->tname() );
        }
        mod_moves( -item_handling_cost( it ) );
    } else { // No room for weapon, so we drop it
        if( avatar_sees ) {
            add_msg_if_npc( m_info, _( "<npcname> drops the %s." ), it.tname() );
        }
        here.add_item_or_charges( pos_bub( here ), remove_item( it ) );
    }
}

static void choose_best_MA_style( npc *you )
{
    // Evaluate either the weapon we have, or fake weapon(fists)
    item_location wpn_location = you->get_wielded_item();
    const item &weapon = wpn_location ? *wpn_location : null_item_reference();
    double best_wpn_value = you->evaluate_weapon( weapon );

    // And then see if switching style will improve our evaluation
    const pimpl<character_martial_arts> &MA_data = you->martial_arts_data;
    const matype_id starting_style = MA_data->selected_style();
    matype_id best_style = starting_style;
    for( const matype_id &style : MA_data->get_known_styles( false ) ) {
        MA_data->clear_all_effects( *you );
        MA_data->set_style( style );
        MA_data->ma_static_effects( *you );
        // We need to reset weapon_value before each comparison or else it will return the same stale value
        you->cached_info.erase( "weapon_value" );
        const double compared_wpn_value = you->evaluate_weapon( weapon );
        if( compared_wpn_value > best_wpn_value ) {
            best_wpn_value = compared_wpn_value;
            best_style = style;
        }
    }

    MA_data->clear_all_effects( *you );
    MA_data->set_style( best_style );
    MA_data->ma_static_effects( *you );

    if( starting_style != best_style ) {
        //~Position 1: Character's name. Position 2: Formal name of a martial arts style (e.g. "Karate")
        add_msg_if_player_sees( *you, m_info, _( "%1$s switches to using %2$s!" ),
                                you->disp_name(), MA_data->selected_style_name( *you ) );
    }
}

bool npc::wield( item &it )
{
    if( is_wielding( it ) ) {
        return true;
    }

    item extracted;

    item_location wielded = get_wielded_item();
    if( has_wield_conflicts( it ) ) {
        if( wielded && wielded.has_item( it ) ) {
            // Item is inside the wielded container. Check wieldability
            // before extracting - once extracted, reinsertion is not
            // guaranteed (container may be stowed into a different pocket).
            if( !can_wield( it ).success() ) {
                return false;
            }
            // Compute retrieval cost while we still have the container
            // reference. Uses item_retrieve_cost for skill-scaled draw
            // speed, matching wield_contents semantics.
            int retrieve_mv = item_retrieve_cost( it, *wielded );
            extracted = it;
            wielded.remove_item( it );
            stow_item( *get_wielded_item() );
            if( !Character::wield( extracted, retrieve_mv ) ) {
                // can_wield passed above, so this should not happen.
                // If it does, put the item into inventory or drop it.
                map &here = get_map();
                if( can_stash( extracted ) ) {
                    i_add( extracted, true, nullptr, nullptr, true, false );
                } else {
                    here.add_item_or_charges( pos_bub( here ), extracted );
                }
                return false;
            }
        } else {
            stow_item( *get_wielded_item() );
            if( !Character::wield( it ) ) {
                return false;
            }
        }
    } else {
        if( !Character::wield( it ) ) {
            return false;
        }
    }

    if( get_wielded_item() ) {
        add_msg_if_player_sees( *this, m_info,
                                replace_with_npc_name( _( "<npcname> wields a %s." ) ),
                                get_wielded_item()->tname() );
    }
    choose_best_MA_style( this );
    invalidate_range_cache();
    return true;
}

bool npc::wield( item_location loc, bool remove_old )
{
    if( !Character::wield( std::move( loc ), remove_old ) ) {
        return false;
    }
    if( get_wielded_item() ) {
        // add_msg_if_player_sees does no internal npc name replacement
        add_msg_if_player_sees( *this, m_info, replace_with_npc_name( _( "<npcname> wields a %s." ) ),
                                get_wielded_item()->tname() );
    }

    choose_best_MA_style( this );
    invalidate_range_cache();
    return true;
}

void npc::drop( const drop_locations &what, const tripoint_bub_ms &target,
                bool stash )
{
    Character::drop( what, target, stash );
    // TODO: Remove the hack. Its here because npcs didn't process activities, but they do now
    // so is this necessary?
    activity.do_turn( *this );
}

void npc::invalidate_range_cache()
{
    const item_location weapon = get_wielded_item();

    if( !weapon ) {
        confident_range_cache = 1;
    } else if( weapon->is_gun() ) {
        confident_range_cache = confident_shoot_range( *weapon,
                                most_accurate_aiming_method_limit( *weapon ) );
    } else {
        confident_range_cache = weapon->reach_range( *this ).first;
    }
}

void npc::form_opinion( const Character &you )
{
    op_of_u = get_opinion_values( you );

    decide_needs();
    for( const npc_need &i : needs ) {
        if( i == need_food || i == need_drink ) {
            op_of_u.value += 2;
        }
    }

    if( op_of_u.fear < personality.bravery + 10 &&
        op_of_u.fear - personality.aggression > -10 && op_of_u.trust > -8 ) {
        set_attitude( NPCATT_TALK );
    } else if( op_of_u.fear - 2 * personality.aggression - personality.bravery < -30 ) {
        set_attitude( NPCATT_KILL );
    } else if( my_fac && my_fac->guaranteed_hostile() ) {
        if( is_player_ally() ) {
            mutiny();
        }
        set_attitude( NPCATT_KILL );
    } else {
        set_attitude( NPCATT_FLEE_TEMP );
    }

    add_msg_debug( debugmode::DF_NPC, "%s formed an opinion of you: %s", get_name(),
                   npc_attitude_id( attitude ) );
}

npc_opinion npc::get_opinion_values( const Character &you ) const
{
    npc_opinion npc_values = op_of_u;

    const item_location weapon = you.get_wielded_item();
    // FEAR
    if( !you.is_armed() ) {
        // Unarmed, but actually unarmed ("unarmed weapons" are not unarmed)
        npc_values.fear -= 3;
    } else if( weapon->is_gun() ) {
        // TODO: Make bows not guns
        if( weapon->has_flag( flag_PRIMITIVE_RANGED_WEAPON ) ) {
            npc_values.fear += 2;
        } else {
            npc_values.fear += 6;
        }
    } else if( you.evaluate_weapon( *weapon ) > 20 ) {
        npc_values.fear += 2;
    }

    ///\EFFECT_STR increases NPC fear of the player
    npc_values.fear += ( you.get_str_base() / 4 ) - 2;

    // is your health low
    for( const std::pair<const bodypart_str_id, bodypart> &elem : you.get_body() ) {
        const int hp_max = elem.second.get_hp_max();
        const int hp_cur = elem.second.get_hp_cur();
        if( hp_cur <= hp_max / 2 ) {
            npc_values.fear--;
        }
    }

    // is my health low
    for( const std::pair<const bodypart_str_id, bodypart> &elem : get_body() ) {
        const int hp_max = elem.second.get_hp_max();
        const int hp_cur = elem.second.get_hp_cur();
        if( hp_cur <= hp_max / 2 ) {
            npc_values.fear++;
        }
    }

    if( you.has_flag( json_flag_SAPIOVORE ) ) {
        npc_values.fear += 10; // Sapiovores = Scary
    }
    if( you.has_trait( trait_TERRIFYING ) ) {
        npc_values.fear += 6;
    }

    int u_ugly = you.ugliness();

    npc_values.fear += u_ugly / 2;
    npc_values.trust -= u_ugly / 3;

    if( you.get_stim() > 20 ) {
        npc_values.fear++;
    }

    if( you.has_effect( effect_drunk ) ) {
        npc_values.fear -= 2;
    }

    // TRUST
    if( op_of_u.fear > 0 ) {
        npc_values.trust -= 3;
    } else {
        npc_values.trust += 1;
    }

    if( weapon && weapon->is_gun() ) {
        npc_values.trust -= 2;
    } else if( !you.is_armed() ) {
        npc_values.trust += 2;
    }

    // TODO: More effects
    if( you.has_effect( effect_high ) ) {
        npc_values.trust -= 1;
    }
    if( you.has_effect( effect_drunk ) ) {
        npc_values.trust -= 2;
    }
    if( you.get_stim() > 20 || you.get_stim() < -20 ) {
        npc_values.trust -= 1;
    }
    if( you.get_painkiller() > 30 ) {
        npc_values.trust -= 1;
    }

    if( op_of_u.trust > 0 ) {
        // Trust is worth a lot right now
        npc_values.trust /= 2;
    }

    // VALUE
    npc_values.value = 0;
    for( const std::pair<const bodypart_str_id, bodypart> &elem : get_body() ) {
        if( elem.second.get_hp_cur() < elem.second.get_hp_max() * 0.8f ) {
            npc_values.value++;
        }
    }

    return npc_values;
}

const struct bandit_live_world_projection_lease &npc::get_bandit_live_world_projection_lease()
const {
    return bandit_live_world_projection_lease;
}

void npc::set_bandit_live_world_projection_lease(
    const struct bandit_live_world_projection_lease &lease )
{
    bandit_live_world_projection_lease = lease;
}

void npc::clear_bandit_live_world_projection_lease()
{
    bandit_live_world_projection_lease.clear();
}

std::vector<npc *> bandit_live_world_projection_lease_copies( npc &member )
{
    std::vector<npc *> copies = { &member };
    const auto add = [&copies]( npc * copy ) {
        if( copy != nullptr && std::find( copies.begin(), copies.end(), copy ) == copies.end() ) {
            copies.push_back( copy );
        }
    };
    add( overmap_buffer.find_npc( member.getID() ).get() );
    if( g ) {
        // Include dead copies awaiting removal: retiring their claim is still
        // part of the same casualty/owner transaction.
        const auto active = g->all_npcs();
        for( const auto &reference : active.items ) {
            const auto copy = reference.lock();
            if( copy && copy->getID() == member.getID() ) {
                add( copy.get() );
            }
        }
    }
    return copies;
}

void sync_bandit_live_world_projection_lease_copies(
    npc &member, const bandit_live_world_projection_lease &lease )
{
    const auto apply = [&lease]( npc & target ) {
        if( lease.present ) {
            target.set_bandit_live_world_projection_lease( lease );
        } else {
            target.clear_bandit_live_world_projection_lease();
        }
    };
    for( npc *copy : bandit_live_world_projection_lease_copies( member ) ) {
        apply( *copy );
    }
}

void npc::mutiny()
{
    const map &here = get_map();

    if( !my_fac || !is_player_ally() ) {
        return;
    }
    const bool seen = get_player_view().sees( here, pos_bub( here ) );
    if( seen ) {
        add_msg( m_bad, _( "%s is tired of your incompetent leadership and abuse!" ), disp_name() );
    }
    // NPCs leaving your faction due to mistreatment further reduce their opinion of you
    if( my_fac->guaranteed_hostile() ) {
        op_of_u.trust += my_fac->respects_u / 10;
        op_of_u.anger += my_fac->likes_u / 10;
    }
    // NPCs leaving your faction for abuse reduce the hatred your (remaining) followers
    // feel for you, but also reduces their respect for you.
    my_fac->likes_u = std::max( 0, my_fac->likes_u / 2 + 10 );
    my_fac->respects_u -= 5;
    my_fac->trusts_u -= 5;
    g->remove_npc_follower( getID() );
    set_fac( faction_amf );
    rules = npc_follower_rules(); // Mutinous NPCs no longer follower your rules
    job.clear_all_priorities();
    if( assigned_camp ) {
        assigned_camp = std::nullopt;
    }
    chatbin.first_topic = chatbin.talk_stranger_neutral;
    set_attitude( NPCATT_NULL );
    say( _( "<follower_mutiny>  Adios, motherfucker!" ), sounds::sound_t::order );
    if( seen ) {
        my_fac->known_by_u = true;
    }
}

float npc::vehicle_danger( int radius ) const
{
    map &here = get_map();
    const tripoint_bub_ms pos = pos_bub( here );

    const tripoint_bub_ms from( pos.x() - radius, pos.y() - radius, pos.z() );
    const tripoint_bub_ms to( pos.x() + radius, pos.y() + radius, pos.z() );
    VehicleList vehicles = here.get_vehicles( from, to );

    int danger = -1;

    // TODO: check for most dangerous vehicle?
    for( size_t i = 0; i < vehicles.size(); ++i ) {
        const wrapped_vehicle &wrapped_veh = vehicles[i];
        if( wrapped_veh.v->is_moving() ) {
            const auto &points_to_check = wrapped_veh.v->immediate_path( &here );
            point_abs_ms p( pos_abs().xy() );
            if( points_to_check.find( p ) != points_to_check.end() ) {
                danger = i;
            }
        }
    }
    return danger;
}

bool npc::turned_hostile() const
{
    return op_of_u.anger >= hostile_anger_level();
}

int npc::hostile_anger_level() const
{
    return 20 + op_of_u.fear - personality.aggression;
}

void npc::make_angry()
{
    if( is_enemy() ) {
        return; // We're already angry!
    }

    // player allies that become angry should stop being player allies
    if( is_player_ally() ) {
        mutiny();
    }

    // Make associated faction, if any, angry at the player too.
    if( my_fac && !my_fac->lone_wolf_faction && my_fac->id != faction_amf ) {
        my_fac->likes_u = std::min( -15, my_fac->likes_u - 5 );
        my_fac->respects_u = std::min( -15, my_fac->respects_u - 5 );
        my_fac->trusts_u = std::min( -15, my_fac->trusts_u - 5 );
    }
    if( op_of_u.fear > 10 + personality.aggression + personality.bravery ) {
        set_attitude( NPCATT_FLEE_TEMP ); // We don't want to take u on!
    } else {
        set_attitude( NPCATT_KILL ); // Yeah, we think we could take you!
    }
}

void npc::on_attacked( const Creature &attacker )
{
    const auto trace_entry = raid_decision_trace::record_attack_callback_entry( *this, attacker );
    map &here = get_map();

    hallucination_die( &here, nullptr );

    const bool theft_conflict_attack = attacker.is_npc() &&
                                       attacker.as_npc()->knows_property_theft_by( getID() );
    if( theft_conflict_attack && !is_dead() ) {
        property_conflict_attackers.insert( attacker.as_npc()->getID() );
    }
    const bool defender_attacked_shakedown =
        ( attacker.is_avatar() || ( attacker.is_npc() && attacker.as_npc()->is_player_ally() ) ) &&
        bandit_live_world::release_shakedown_combat_on_player_attack(
            overmap_buffer.global_state.bandit_live_world, getID() );

    const bool player_camp_attacker = attacker.is_avatar() ||
                                      ( attacker.is_npc() &&
                                        !attacker.as_npc()->is_fake() &&
                                        attacker.as_npc()->is_player_ally() );
    const bool active_covert_scout = player_camp_attacker &&
                                     has_ecology_covert_player_camp_assignment();
    // This callback represents a launched melee/projectile attack even when damage is avoided.
    // Ranged shot commitment may already have set hit_by_player, so qualify the exact assignment
    // without consulting that flag.  Player-allied defenders break the same relationship.
    std::string_view anger_branch = theft_conflict_attack ? "property_conflict" : "none";
    const bool attacked_radio_bandit = player_camp_attacker &&
                                       radio_meeting::note_camp_member_attacked( *this, *attacker.as_character() );
    if( !is_dead() && ( active_covert_scout || defender_attacked_shakedown || attacked_radio_bandit ) ) {
        anger_branch = attacked_radio_bandit ? "radio_meeting" : "covert_or_shakedown";
        make_angry();
        hit_by_player = hit_by_player || attacker.is_avatar() ||
                        ( attacker.is_npc() && attacker.as_npc()->is_player_ally() );
    } else if( attacker.is_avatar() && !is_enemy() && !is_dead() && !guaranteed_hostile() ) {
        anger_branch = "avatar_nonhostile";
        make_angry();
        hit_by_player = true;
    }
    bool alarm_invoked = false;
    bool alarm_raised = false;
    if( !is_dead() && !attacker.is_hallucination() && attitude_to( attacker ) != Attitude::FRIENDLY ) {
        alarm_invoked = true;
        // A received attack establishes an incident here, even without sight
        // of the attacker. It does not establish the attacker's coordinates.
        alarm_raised = raise_faction_alarm( pos_abs(), true );
    }
    raid_decision_trace::record_attack_callback_outcome( trace_entry, *this,
            defender_attacked_shakedown, active_covert_scout, anger_branch, alarm_invoked, alarm_raised );
}

void npc_taken_property::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "source_uid", source_uid );
    json.member( "type", type );
    json.member( "quantity", quantity );
    json.member( "owner", owner );
    json.member( "position", position );
    json.end_object();
}

void npc_taken_property::deserialize( const JsonObject &json )
{
    json.read( "source_uid", source_uid );
    json.read( "type", type );
    json.read( "quantity", quantity );
    json.read( "owner", owner );
    json.read( "position", position );
}

bool npc_property_theft::valid() const
{
    std::set<character_id> unique;
    return !incident_key.empty() && !wronged_faction.is_null() && wronged_faction.is_valid() &&
           !property.empty() && !culprit_ids.empty() &&
           ( voluntary_pickup || ( !site_id.empty() && !operation_id.empty() && generation > 0 &&
                                   collector_id.is_valid() && receiver_id.is_valid() ) ) &&
    std::all_of( culprit_ids.begin(), culprit_ids.end(), [&]( character_id id ) {
        return id.is_valid() && unique.insert( id ).second;
    } ) &&std::all_of( property.begin(), property.end(), [&]( const auto & goods ) {
        return goods.source_uid != 0 && goods.type.is_valid() && goods.quantity > 0 &&
               goods.owner == wronged_faction;
    } );
}

void npc_property_theft::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "incident_key", incident_key );
    json.member( "site_id", site_id );
    json.member( "operation_id", operation_id );
    json.member( "generation", generation );
    json.member( "collector_id", collector_id );
    json.member( "receiver_id", receiver_id );
    json.member( "wronged_faction", wronged_faction );
    json.member( "culprit_ids", culprit_ids );
    json.member( "property", property );
    json.member( "when", when );
    json.member( "voluntary_pickup", voluntary_pickup );
    json.end_object();
}

void npc_property_theft::deserialize( const JsonObject &json )
{
    json.read( "incident_key", incident_key );
    json.read( "site_id", site_id );
    json.read( "operation_id", operation_id );
    json.read( "generation", generation );
    json.read( "collector_id", collector_id );
    json.read( "receiver_id", receiver_id );
    json.read( "wronged_faction", wronged_faction );
    json.read( "culprit_ids", culprit_ids );
    json.read( "property", property );
    json.read( "when", when );
    json.read( "voluntary_pickup", voluntary_pickup );
    if( !valid() ) {
        json.throw_error( "Invalid witnessed property theft" );
    }
}

void npc::remember_witnessed_pickup( const item &goods, const Character &thief )
{
    if( is_blind() || in_sleep_state() || has_effect( efftype_id( "narcosis" ) ) ||
        has_effect( effect_npc_suspend ) ) {
        return;
    }
    npc_property_theft fact;
    fact.incident_key = "pickup:" + std::to_string( goods.uid().get_value() );
    fact.wronged_faction = goods.get_owner();
    fact.culprit_ids = { thief.getID() };
    fact.property = { {
            goods.uid().get_value(), goods.typeId(),
            goods.count_by_charges() ? goods.charges : 1, goods.get_owner(), thief.pos_abs()
        }
    };
    fact.when = calendar::turn;
    fact.voluntary_pickup = true;
    learn_property_theft( fact );
}

bool npc::learn_property_theft( const npc_property_theft &theft )
{
    if( !theft.valid() || theft.wronged_faction != get_fac_id() || is_dead() || is_fake() ||
        is_hallucination() ) {
        return false;
    }
    auto existing = std::find_if( known_property_thefts.begin(),
    known_property_thefts.end(), [&]( const auto & known ) {
        return known.incident_key == theft.incident_key && known.wronged_faction == theft.wronged_faction;
    } );
    if( existing == known_property_thefts.end() ) {
        known_property_thefts.push_back( theft );
        return true;
    }
    if( existing->site_id != theft.site_id || existing->operation_id != theft.operation_id ||
        existing->generation != theft.generation || existing->collector_id != theft.collector_id ||
        existing->receiver_id != theft.receiver_id || existing->when != theft.when ||
        existing->voluntary_pickup != theft.voluntary_pickup ) {
        return false;
    }
    npc_property_theft merged = *existing;
    bool changed = false;
    for( const auto &source : theft.property ) {
        const auto previous = std::find_if( merged.property.begin(),
        merged.property.end(), [&]( const auto & known ) {
            return known.source_uid == source.source_uid;
        } );
        if( previous == merged.property.end() ) {
            merged.property.push_back( source );
            changed = true;
        } else if( previous->owner != source.owner || previous->quantity != source.quantity ||
                   previous->position != source.position || previous->type != source.type ) {
            return false;
        }
    }
    for( const auto id : theft.culprit_ids ) {
        if( std::find( merged.culprit_ids.begin(), merged.culprit_ids.end(),
                       id ) == merged.culprit_ids.end() ) {
            merged.culprit_ids.push_back( id );
            changed = true;
        }
    }
    if( changed ) {
        *existing = std::move( merged );
    }
    return changed;
}

bool npc::knows_property_theft_by( character_id culprit ) const
{
    return std::any_of( known_property_thefts.begin(),
    known_property_thefts.end(), [&]( const auto & known ) {
        return !known.voluntary_pickup && known.wronged_faction == get_fac_id() &&
               std::find( known.culprit_ids.begin(), known.culprit_ids.end(), culprit ) != known.culprit_ids.end();
    } );
}

void npc::announce_property_theft( const std::string &incident_key )
{
    if( is_dead() || is_fake() || is_mute() || is_hallucination() || in_sleep_state() ||
        has_effect( efftype_id( "narcosis" ) ) || has_effect( effect_npc_suspend ) ) {
        return;
    }
    const auto fact = std::find_if( known_property_thefts.begin(), known_property_thefts.end(),
    [&]( const auto & known ) {
        return known.incident_key == incident_key && !known.voluntary_pickup &&
               known.wronged_faction == get_fac_id() && known.valid();
    } );
    if( fact == known_property_thefts.end() ) {
        return;
    }
    const auto utterance = std::make_shared<const npc_property_theft>( *fact );
    // say owns the actual native voice event. Only an emitted event carries
    // this immutable utterance through ordinary hearing, independent of later
    // speaker death, unloading or additional knowledge.
    say( std::string( _( "Those bandits are stealing our property!" ) ), sounds::sound_t::alert );
    sounds::attach_property_theft_report( pos_bub(), { getID(), utterance } );
}

bool npc::receive_property_theft_report( const sounds::property_theft_report &report )
{
    return report.reporter_id.is_valid() && report.reporter_id != getID() && report.fact &&
           !report.fact->voluntary_pickup && learn_property_theft( *report.fact );
}

void npc_alarm::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "group", group );
    json.member( "source_id", source_id );
    json.member( "incident", incident );
    json.member( "until", until );
    if( received_attack ) {
        json.member( "received_attack", *received_attack );
    }
    json.end_object();
}

void npc_alarm::deserialize( const JsonObject &json )
{
    json.read( "group", group );
    json.read( "source_id", source_id );
    json.read( "incident", incident );
    json.read( "until", until );
    received_attack.reset();
    json.read( "received_attack", received_attack );
}

std::string npc::faction_alarm_group() const
{
    if( is_dead() || is_fake() ) {
        return {};
    }
    std::string group;
    for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
        using namespace bandit_live_world;
        if( site.retired_empty_site || ( site.site_kind != owned_site_kind::bandit_camp &&
                                         site.site_kind != owned_site_kind::bandit_work_camp &&
                                         site.site_kind != owned_site_kind::bandit_cabin &&
                                         site.site_kind != owned_site_kind::cannibal_camp ) ) {
            continue;
        }
        const member_record *member = site.find_member( getID() );
        if( !member || member->state == member_state::dead || member->state == member_state::missing ) {
            continue;
        }
        const active_outing_state *party = site.active_external_outing();
        std::string candidate;
        if( party && party->is_active() && !party->member_is_resolved( getID() ) &&
            std::find( party->member_ids.begin(), party->member_ids.end(), getID() ) !=
            party->member_ids.end() ) {
            candidate = site.site_id + ":party:" + party->activity_id + ":" +
                        std::to_string( party->generation );
        } else if( member->state == member_state::at_home &&
                   std::find( site.active_outing.member_ids.begin(), site.active_outing.member_ids.end(),
                              getID() ) == site.active_outing.member_ids.end() &&
                   std::find( site.active_hostile_operation.reservation.member_ids.begin(),
                              site.active_hostile_operation.reservation.member_ids.end(), getID() ) ==
                   site.active_hostile_operation.reservation.member_ids.end() ) {
            candidate = site.site_id + ":home";
        }
        if( !candidate.empty() ) {
            if( !group.empty() ) {
                return {}; // Contradictory claims cannot authorize an order.
            }
            group = std::move( candidate );
        }
    }
    return group;
}

bool npc::has_active_faction_alarm() const
{
    if( !faction_alarm || faction_alarm->until <= calendar::turn ||
        faction_alarm->group.empty() || faction_alarm->group != faction_alarm_group() ) {
        return false;
    }
    const auto source = overmap_buffer.find_npc( faction_alarm->source_id );
    return source && !source->is_dead() && source->faction_alarm_group() == faction_alarm->group &&
           is_ally( *source );
}

bool npc::faction_alarm_requires_response() const
{
    if( !has_active_faction_alarm() ) {
        return false;
    }
    const bandit_live_world::site_record *site = bandit_live_world::active_operation_duty_site_for(
                overmap_buffer.global_state.bandit_live_world, getID() );
    if( site == nullptr ||
        site->active_outing.kind != bandit_live_world::outing_kind::structural_sortie ||
        site->active_outing.job_type != "scout" ) {
        return true;
    }
    const npc *source = nullptr;
    raid_decision_trace::scout_alarm_response_read read;
    const auto finish = [&]( const bool response, const std::string_view reason ) {
        read.response = response;
        read.reason = reason;
        raid_decision_trace::record_scout_alarm_response( *this, *faction_alarm, *site, source, read );
        return response;
    };
    if( faction_alarm->received_attack.value_or( false ) ) {
        // A real launched attack remains a finite credible incident, including
        // when its attacker is no longer visible. Hearing copies this fact.
        return finish( true, "authenticated received attack" );
    }
    source = g->find_npc( faction_alarm->source_id );
    map &here = get_map();
    // A receiver need not see the incident. An unavailable source or hidden
    // incident cannot certify that its authenticated warning is now clear.
    read.source_available = source != nullptr && source->is_active() && !source->is_dead() &&
                            here.inbounds( source->pos_abs() ) && here.inbounds( faction_alarm->incident );
    if( !*read.source_available ) {
        return finish( true, "source or incident unavailable for current assessment" );
    }
    read.source_incapacitated = source->duty_incapacitated();
    if( *read.source_incapacitated ) {
        return finish( true, "source is incapacitated" );
    }
    read.source_flight = source->get_attitude() == NPCATT_FLEE ||
                         source->get_attitude() == NPCATT_FLEE_TEMP ||
                         source->has_effect( effect_npc_flee_player ) ||
                         source->has_effect( efftype_id( "npc_run_away" ) );
    if( *read.source_flight ) {
        return finish( true, "source is in native flight" );
    }
    read.incident_visible = source->sees( here, here.get_bub( faction_alarm->incident ) );
    if( !*read.incident_visible ) {
        return finish( true, "source cannot currently inspect the incident" );
    }
    read.incident_field = source->sees_dangerous_field( here.get_bub( faction_alarm->incident ) );
    if( *read.incident_field ) {
        return finish( true, "incident has a dangerous field" );
    }
    read.source_field = source->sees_dangerous_field( source->pos_bub() );
    if( *read.source_field ) {
        return finish( true, "source occupies a dangerous field" );
    }
    for( const Creature *creature : source->get_visible_creatures( MAX_VIEW_DISTANCE ) ) {
        if( creature != source && !creature->is_dead_state() &&
            source->attitude_to( *creature ) == Creature::Attitude::HOSTILE &&
            source->scouting_creature_requires_response( *creature, "alarm_response" ) ) {
            return finish( true, "current perceived creature requires a response" );
        }
    }
    // Actual current source perception cleared the visible incident, not merely
    // a null target, zero danger or absence of an attack. Keep the alert itself.
    return finish( false, "current source assessment permits scouting with alert retained" );
}

bool npc::scouting_creature_requires_response( const Creature &creature,
        const std::string_view caller ) const
{
    return scouting_creature_requires_response( creature, caller, get_map() );
}

bool npc::scouting_creature_requires_response( const Creature &creature,
        const std::string_view caller, const map &here ) const
{
    const auto *site = bandit_live_world::active_operation_duty_site_for(
                           overmap_buffer.global_state.bandit_live_world, getID() );
    if( !site || site->active_outing.kind != bandit_live_world::outing_kind::structural_sortie ||
        site->active_outing.job_type != "scout" ) {
        return true; // Other operation policies are unchanged.
    }
    if( !creature.is_monster() ) {
        // Hostile classification alone is not a new attack. Native combat
        // intent and authenticated received incidents retain their own priority.
        return is_active() && current_target() == &creature && get_ai_danger() > 0;
    }
    const monster &critter = *creature.as_monster();
    raid_decision_trace::scout_threat_read read;
    const auto finish = [&]( bool response, std::string_view reason ) {
        read.response = response;
        read.reason = reason;
        raid_decision_trace::record_scout_threat_read( *this, creature, *site, caller, read );
        return response;
    };
    const monster_attitude behavior = critter.attitude( this );
    read.native_attitude = static_cast<int>( behavior );
    if( behavior != MATT_ATTACK && behavior != MATT_FOLLOW ) {
        // HIT_AND_RUN coarsens IGNORE/FLEE to HOSTILE. That is alert knowledge,
        // not evidence that this currently perceived animal is attacking us.
        return finish( behavior == MATT_NULL, "native behavior is not attacking or approaching" );
    }
    read.approaching = false;
    for( const auto id : site->active_outing.member_ids ) {
        const npc *member = overmap_buffer.find_npc( id ).get();
        if( member && !member->is_dead() && critter.has_dest() &&
            rl_dist( critter.get_dest(), member->pos_abs() ) <
            rl_dist( critter.pos_abs(), member->pos_abs() ) ) {
            read.approaching = true;
            break;
        }
    }
    if( behavior == MATT_FOLLOW && !*read.approaching ) {
        return finish( false, "native follow behavior has no approach to this party" );
    }
    if( critter.has_flag( json_flag_CANNOT_ATTACK ) ) {
        return finish( false, "creature cannot attack" );
    }
    // Native reach/path predicates are tied to the active map. A genuinely
    // perceived attacking/approaching creature outside it is not certified safe
    // by querying unrelated bubble geometry. Its unknown reach remains a
    // tactical interruption; unavailable optics never enter this method.
    if( &here != &get_map() ) {
        return finish( true, "perceived attack or approach outside native reach geometry" );
    }
    // Qualify reach to the actual living party, not only the scout whose
    // perception first raised the alert. A creature beside the partner is real
    // danger even when this observer is farther away.
    read.route_reachable = false;
    for( const auto id : site->active_outing.member_ids ) {
        const npc *member = overmap_buffer.find_npc( id ).get();
        if( !member || member->is_dead() ) {
            continue;
        }
        const int distance = rl_dist( critter.pos_abs(), member->pos_abs() );
        read.threatened_member = id;
        read.distance = distance;
        read.melee_reach = distance <= 1 && critter.type->melee_dice > 0 &&
                           critter.can_reach_to( member->pos_bub() );
        if( *read.melee_reach ) {
            return finish( true, "native melee reach" );
        }
        for( const auto &[name, special] : critter.type->special_attacks ) {
            if( !critter.has_special( name ) ) {
                continue;
            }
            if( const auto *gun = dynamic_cast<const gun_actor *>( special.get() ) ) {
                read.special_range = gun->get_max_range();
                const auto ammunition = critter.ammo.find( gun->ammo_type );
                const bool in_range = std::any_of( gun->ranges.begin(), gun->ranges.end(),
                [distance]( const auto & range ) {
                    return distance >= range.first.first && distance <= range.first.second;
                } );
                if( in_range && critter.sees( here, *member ) &&
                    ammunition != critter.ammo.end() && ammunition->second > 0 ) {
                    return finish( true, "native ranged capability and visible reach" );
                }
            } else if( const auto *melee = dynamic_cast<const melee_actor *>( special.get() ) ) {
                read.special_range = melee->range;
                const int reach_distance = rl_dist( critter.pos_bub().xy(), member->pos_bub().xy() ) +
                                           4 * std::abs( critter.pos_bub().z() - member->pos_bub().z() );
                if( ( melee->range == 1 && critter.is_adjacent( member, false ) ) ||
                    ( melee->range > 1 && reach_distance <= melee->range && critter.sees( here, *member ) ) ) {
                    // Use the native reach attack's thin-obstacle and occupied
                    // ray rules; visibility alone does not certify attack reach.
                    auto ray = line_to( critter.pos_bub(), member->pos_bub(), 0, 0 );
                    if( !ray.empty() ) {
                        ray.pop_back();
                    }
                    const bool blocked = std::any_of( ray.begin(), ray.end(), [&]( const auto & point ) {
                        return ( point != critter.pos_bub() && get_creature_tracker().creature_at( point ) ) ||
                               ( here.impassable( point ) &&
                                 !here.has_flag( ter_furn_flag::TFLAG_THIN_OBSTACLE, point ) );
                    } );
                    if( !blocked && !( melee->no_adjacent && critter.is_adjacent( member, false ) ) ) {
                        return finish( true, "native special melee reach" );
                    }
                }
            } else {
                // Legacy function/spell/leap actors do not share a pure reach
                // query. Do not execute them or certify an attacking creature safe.
                return finish( true, "attacking or approaching with unclassified special capability" );
            }
        }
        if( !critter.has_flag( mon_flag_IMMOBILE ) && !critter.has_flag( json_flag_CANNOT_MOVE ) &&
            critter.can_reach_to( member->pos_bub() ) && critter.type->melee_dice > 0 ) {
            read.route_reachable = !here.route( critter,
                                                pathfinding_target::point( member->pos_bub() ) ).empty();
            if( *read.route_reachable ) {
                return finish( true, "native attack approach has a physical route" );
            }
        }
    }
    return finish( false, "no applicable current attack reach or route" );
}

bool npc::raise_faction_alarm( const tripoint_abs_ms &incident, const bool received_attack )
{
    const std::string group = faction_alarm_group();
    if( group.empty() || duty_incapacitated() ) {
        return false;
    }
    const bool active = has_active_faction_alarm();
    if( active && ( !received_attack || faction_alarm->received_attack.value_or( false ) ) ) {
        return false;
    }
    // Match the existing patrol alarm's finite response duration. Only an
    // actual new perception/attack can renew it after expiry.
    const time_point until = active ? faction_alarm->until : calendar::turn + 30_minutes;
    faction_alarm = npc_alarm{ group, getID(), incident, until, received_attack };
    raid_decision_trace::record_alarm_edge( *this, *faction_alarm,
                                            received_attack ? "received_attack" : "perceived",
                                            in_sleep_state() );
    sounds::sound( pos_bub(), get_shout_volume(), sounds::sound_t::alert,
                   _( "To arms!" ), *faction_alarm );
    return true;
}

bool npc::receive_faction_alarm( const npc_alarm &alarm, int heard_volume )
{
    const bool was_sleeping = in_sleep_state();
    if( heard_volume <= 0 || alarm.until <= calendar::turn || alarm.group.empty() ||
        alarm.group != faction_alarm_group() ) {
        raid_decision_trace::record_alarm_edge( *this, alarm, "unrelated_or_expired", was_sleeping );
        return false;
    }
    const auto source = overmap_buffer.find_npc( alarm.source_id );
    if( !source || source->is_dead() || !is_ally( *source ) ||
        source->faction_alarm_group() != alarm.group ) {
        raid_decision_trace::record_alarm_edge( *this, alarm, "invalid_source", was_sleeping );
        return false;
    }
    faction_alarm = alarm;
    interrupt_ordinary_sleep_for_duty();
    raid_decision_trace::record_alarm_edge( *this, alarm, "heard_exact_unit", was_sleeping );
    return true;
}

bool npc::has_active_alarm_response() const
{
    if( has_active_faction_alarm() ) {
        return true;
    }
    if( assigned_camp && job.get_priority_of_job( activity_id( "ACT_CAMP_PATROL" ) ) > 0 ) {
        const auto camp = overmap_buffer.find_camp( assigned_camp->xy() );
        return camp && *camp && ( *camp )->is_patrol_alarm_active() &&
               ( *camp )->get_current_patrol_runtime( getID(), calendar::turn ).has_value();
    }
    return false;
}

void npc::reconcile_alarm_response()
{
    if( faction_alarm && !has_active_faction_alarm() ) {
        faction_alarm.reset();
    }
    // Runtime reconciliation also releases an expired off-shift patrol order.
    if( assigned_camp && job.get_priority_of_job( activity_id( "ACT_CAMP_PATROL" ) ) > 0 ) {
        if( const auto camp = overmap_buffer.find_camp( assigned_camp->xy() ); camp && *camp ) {
            ( *camp )->get_current_patrol_runtime( getID(), calendar::turn );
        }
    }
    if( has_active_alarm_response() ) {
        const bool was_sleeping = in_sleep_state();
        interrupt_ordinary_sleep_for_duty();
        if( was_sleeping && !in_sleep_state() ) {
            raid_decision_trace::record_sleep_edge( *this, "duty_alarm_wake",
                                                    has_active_faction_alarm() ? faction_alarm->group :
                                                    "basecamp:" + assigned_camp->to_string() );
        }
    }
}

int npc::assigned_missions_value() const
{
    int ret = 0;
    for( ::mission *m : chatbin.missions_assigned ) {
        ret += m->get_value();
    }
    return ret;
}

// Legacy need ranking. Scores each need 0-20, sorts by urgency.
// The behavior tree (npc_behavior.json + character_oracle.cpp)
// is the intended replacement for survival needs. See #28681.
// Use the same wieldable, unreserved choice as wield_better_weapon. The
// legacy need scale is not a weapon quality scale: even a sound knife
// can score well below ten DPS. Retain the score for ranking shortages.
std::optional<double> npc::weapon_search_score()
{
    item &best = *evaluate_best_weapon();
    if( !best.is_broken() && best.is_gun() && can_use( best ) &&
        ( best.shots_remaining( get_map(), this ) > 0 ||
          find_usable_ammo( item_location( *this, &best ) ) ) ) {
        return std::nullopt;
    }
    const double score = evaluate_weapon( best );
    // Same poor-weapon cutoff as starting inventory, with current damage.
    // The final wear band can still clear that cutoff just before breaking.
    if( !best.is_broken() && best.damage_level() < 4 && best.is_melee() &&
        best.base_damage_melee().total_damage() >= MELEE_STAT * 2 &&
        score > evaluate_weapon( null_item_reference() ) ) {
        return std::nullopt;
    }
    return score;
}

void npc::decide_needs()
{
    const item_location weapon = get_wielded_item();
    std::array<double, num_needs> needrank;
    for( double &elem : needrank ) {
        elem = 20;
    }
    if( weapon && weapon->is_gun() ) {
        units::energy energy_drain = weapon->get_gun_energy_drain();
        if( energy_drain > 0_kJ ) {
            units::energy energy_charges = weapon->energy_remaining( this );
            needrank[need_ammo] = static_cast<double>( energy_charges / energy_drain );
        } else {
            const ammotype ammo_type = weapon->ammo_type();
            if( ammo_type != ammotype::NULL_ID() ) {
                needrank[need_ammo] = get_ammo( ammo_type ).size();
            }
        }
        needrank[need_ammo] *= 5;
    }
    if( !base_location ) {
        needrank[need_safety] = 1;
    }

    needrank[need_weapon] = weapon_search_score().value_or( 20 );
    needrank[need_food] = 15 - get_hunger();
    needrank[need_drink] = 15 - get_thirst();
    cache_visit_items_with( "is_food", &item::is_food, [&]( const item_location & it ) {
        needrank[ need_food ] += nutrition_for( *it ) / 4.0;
        needrank[ need_drink ] += it->get_comestible()->quench / 4.0;
    } );
    needs.clear();
    size_t j;
    bool serious = false;
    for( int i = 1; i < num_needs; i++ ) {
        if( needrank[i] < 10 ) {
            serious = true;
        }
    }
    if( !serious ) {
        needs.push_back( need_none );
        needrank[0] = 10;
    }
    for( int i = 1; i < num_needs; i++ ) {
        if( needrank[i] < 20 ) {
            for( j = 0; j < needs.size(); j++ ) {
                if( needrank[i] < needrank[needs[j]] ) {
                    needs.insert( needs.begin() + j, static_cast<npc_need>( i ) );
                    j = needs.size() + 1;
                }
            }
            if( j == needs.size() ) {
                needs.push_back( static_cast<npc_need>( i ) );
            }
        }
    }
}

void npc::say( const std::string &line, const sounds::sound_t spriority ) const
{
    std::string formatted_line = line;
    Character &player_character = get_player_character();
    parse_tags( formatted_line, player_character, *this );
    if( is_mute() ) {
        return;
    }

    if( player_character.is_deaf() && !player_character.is_blind() ) {
        add_msg_if_player_sees( *this, m_warning, _( "%1$s says something but you can't hear it!" ),
                                get_name() );
    }
    if( player_character.is_mute() ) {
        add_msg_if_player_sees( *this, m_warning, _( "%1$s says something but you can't reply to it!" ),
                                get_name() );
    }
    // Hallucinations don't make noise when they speak
    if( is_hallucination() ) {
        add_msg( _( "%1$s saying \"%2$s\"" ), get_name(), formatted_line );
        return;
    }

    std::string sound = string_format( _( "%1$s saying \"%2$s\"" ), get_name(), formatted_line );

    // Sound happens even if we can't hear it
    if( spriority == sounds::sound_t::order || spriority == sounds::sound_t::alert ) {
        sounds::sound( pos_bub(), get_shout_volume(), spriority, sound, false, "speech",
                       male ? "NPC_m" : "NPC_f" );
    } else {
        // Always shouting when in danger or short time since being in danger
        sounds::sound( pos_bub(), danger_assessment() > NPC_DANGER_VERY_LOW ?
                       get_shout_volume() : indoor_voice(),
                       sounds::sound_t::speech,
                       sound, false, "speech",
                       male ? "NPC_m_loud" : "NPC_f_loud" );
    }
}

int npc::indoor_voice() const
{
    const map &here = get_map();

    const int max_volume = get_shout_volume();
    const int min_volume = 1;
    // Actual hearing distance is incredibly dependent on ambient noise and our noise propagation model is... rather binary.
    // Keep ordinary speech in roughly the 8-10 tile range instead of the old 6-tile whisper.
    int wanted_volume = 8;
    Character &player = get_player_character();
    const int distance_to_player = rl_dist( pos_abs(), player.pos_abs() );
    if( is_following() || is_ally( player ) ) {
        // heard only when volume beats distance plus the weather's sound_attn
        wanted_volume = std::max( wanted_volume, distance_to_player + get_weather().weather_id->sound_attn + 1 );
    } else if( is_enemy() && sees( here, player ) ) {
        // Battle cry! Bandits have no concept of indoor voice, even when not threatened.
        wanted_volume = max_volume;
    }
    // Possible fallthrough: neutral or unaware enemy NPCs talk at default wanted_volume

    // Don't wake up friends when using our indoor voice
    for( const auto &bunk_buddy : get_cached_friends() ) {
        Character *char_buddy = nullptr;
        if( auto buddy = bunk_buddy.lock() ) {
            char_buddy = dynamic_cast<Character *>( buddy.get() );
        }
        if( !char_buddy ) {
            continue;
        }
        if( char_buddy->has_effect( effect_sleep ) ) {
            int distance_to_sleeper = rl_dist( pos_bub(), char_buddy->pos_bub() );
            if( wanted_volume >= distance_to_sleeper ) {
                // Speak just quietly enough to not disturb anyone
                wanted_volume = distance_to_sleeper - 1;
            }
        }
    }

    return std::clamp( wanted_volume, min_volume, max_volume );
}

bool npc::wants_to_sell( const item_location &it ) const
{
    if( !it->is_owned_by( *this ) ) {
        return false;
    }
    return wants_to_sell( it, value( *it ) ).success();
}

ret_val<void> npc::wants_to_sell( const item_location &it, int at_price ) const
{
    if( will_exchange_items_freely() ) {
        return ret_val<void>::make_success();
    }

    // Keep items that we never want to trade and the ones we don't want to trade while in use.
    if( it->has_flag( flag_TRADER_KEEP ) ||
        is_worn( *it ) ||
        ( ( !myclass->sells_belongings || it->has_flag( flag_TRADER_KEEP_EQUIPPED ) ) &&
          it.held_by( *this ) ) ) {
        return ret_val<void>::make_failure( _( "Won't sell their own equipment" ) );
    }

    for( const shopkeeper_item_group &ig : myclass->get_shopkeeper_items() ) {
        if( ig.can_sell( *this ) ) {
            continue;
        }
        item const *const check_it = it->this_or_single_content();
        if( item_group::group_contains_item( ig.id, check_it->typeId() ) ) {
            return ret_val<void>::make_failure( ig.get_refusal() );
        }
    }

    // TODO: Base on inventory
    return at_price >= 0 ? ret_val<void>::make_success() : ret_val<void>::make_failure();
}

bool npc::wants_to_buy( const item &it ) const
{

    return wants_to_buy( it, value( it ) ).success();
}

ret_val<void> npc::wants_to_buy( const item &it, int at_price ) const
{
    if( it.has_flag( flag_DANGEROUS ) || ( it.has_flag( flag_BOMB ) && it.active ) ) {
        return ret_val<void>::make_failure();
    }

    if( will_exchange_items_freely() ) {
        return ret_val<void>::make_success();
    }


    if( it.has_flag( flag_TRADER_AVOID ) || it.has_var( VAR_TRADE_IGNORE ) ) {
        return ret_val<void>::make_failure( _( "Will never buy this" ) );
    }

    if( it.is_filthy() ) {
        return ret_val<void>::make_failure( _( "Will not buy filthy items" ) );
    }

    if( myclass->has_whitelist() ) {
        const shopkeeper_whitelist &wl = myclass->get_shopkeeper_whitelist();
        icg_entry const *wl_icg = myclass->get_shopkeeper_whitelist().matches( it, *this );
        if( wl_icg != nullptr ) {
            return ret_val<void>::make_success();
        } else {
            return ret_val<void>::make_failure( wl.message.translated() );
        }
    }

    icg_entry const *bl = myclass->get_shopkeeper_blacklist().matches( it, *this );
    if( bl != nullptr ) {
        return ret_val<void>::make_failure( bl->message.translated() );
    }

    // TODO: Base on inventory
    return at_price >= 0 ? ret_val<void>::make_success() : ret_val<void>::make_failure();
}

// Will the NPC freely exchange items with the player?
bool npc::will_exchange_items_freely() const
{
    return is_player_ally();
}

// What's the maximum credit the NPC is willing to extend to the player?
// This is currently very scrooge-like; NPCs are only likely to extend a few dollars
// of credit at most.
int npc::max_credit_extended() const
{
    if( is_player_ally() ) {
        return INT_MAX;
    }

    const int credit_trust    = 50;
    const int credit_value    = 50;
    const int credit_fear     = 50;
    const int credit_altruism = 100;
    const int credit_anger    = -200;

    return std::max( 0,
                     op_of_u.trust * credit_trust +
                     op_of_u.value * credit_value +
                     op_of_u.fear  * credit_fear  +
                     personality.altruism * credit_altruism +
                     op_of_u.anger * credit_anger
                   );
}

// How much is the NPC willing to owe the player?
// This is much more generous, as it's the essentially the player holding the risk here.
int npc::max_willing_to_owe() const
{
    if( is_player_ally() ) {
        return INT_MAX;
    }

    const int credit_trust    = 10000;
    const int credit_value    = 10000;
    const int credit_fear     = 10000;
    const int credit_altruism = 10000;
    const int credit_anger    = -10000;
    const int credit_default  = 10000;

    // NPCs will usually be happy to owe at least credit_default, but may be willing to owe
    // more if they trust, value, are fearful, or altruistic.
    // Angry NPCs could conceiveably refuse to owe you money, out of spite.
    return std::max( 0,
                     credit_default +
                     std::max( 0, op_of_u.trust ) * credit_trust +
                     std::max( 0, op_of_u.value ) * credit_value +
                     std::max( 0, op_of_u.fear )  * credit_fear  +
                     std::max( 0, static_cast<int>( personality.altruism ) ) * credit_altruism +
                     op_of_u.anger * credit_anger
                   );

}

void npc::shop_restock()
{
    // Shops restock once every restock_interval
    time_duration elapsed = calendar::turn - restock;
    if( restock != calendar::turn_zero &&
        elapsed < myclass->get_shop_restock_interval() ) {
        return;
    }

    if( is_player_ally() || !is_shopkeeper() ) {
        return;
    }
    restock = calendar::turn;

    std::vector<item_group_id> rigid_groups;
    std::vector<item_group_id> value_groups;
    for( const shopkeeper_item_group &ig : myclass->get_shopkeeper_items() ) {
        if( ig.can_restock( *this ) ) {
            if( ig.rigid ) {
                rigid_groups.emplace_back( ig.id );
            } else {
                value_groups.emplace_back( ig.id );
            }
        }
    }

    std::list<item> ret;
    int shop_value = 75000;
    if( my_fac ) {
        shop_value = my_fac->wealth * 0.0075;
        if( !my_fac->currency.is_empty() ) {
            item my_currency( my_fac->currency );
            if( !my_currency.is_null() ) {
                my_currency.set_owner( *this );
                int my_amount = rng( 5, 15 ) * shop_value / 100 / my_currency.price( true );
                for( int lcv = 0; lcv < my_amount; lcv++ ) {
                    ret.push_back( my_currency );
                }
            }
        }
    }

    // First, populate trade goods using rigid groups.
    // Rigid groups are always processed a single time, regardless of the shopkeeper's inventory size or desired total value of goods.
    for( const item_group_id &rg : rigid_groups ) {
        item_group::ItemList rigid_items = item_group::items_from( rg, calendar::turn );
        if( !rigid_items.empty() ) {
            for( item &tmpit : rigid_items ) {
                if( !tmpit.is_null() ) {
                    tmpit.set_owner( *this );
                    ret.push_back( tmpit );
                }
            }
        }
    }

    // Then, populate with valued groups.
    // Value groups will run many times until the shopkeeper's total space is full or "shop_value"  is completely spent.
    if( !value_groups.empty() ) {
        int count = 0;
        bool last_item = false;
        while( shop_value > 0 && !last_item ) {
            item tmpit = item_group::item_from( random_entry( value_groups ), calendar::turn );
            if( !tmpit.is_null() ) {
                tmpit.set_owner( *this );
                ret.push_back( tmpit );
                shop_value -= tmpit.price( true );
                count += 1;
                last_item = count > 10 && one_in( 100 );
            }
        }

        // This removes some items according to item spawn scaling factor
        const float spawn_rate = get_option<float>( "ITEM_SPAWNRATE" );
        if( spawn_rate < 1 ) {
            ret.remove_if( [spawn_rate]( auto & ) {
                return !( rng_float( 0, 1 ) < spawn_rate );
            } );
        }
    }

    add_fallback_zone( *this );
    consume_items_in_zones( *this, elapsed );
    distribute_items_to_npc_zones( ret, *this );
}

time_point npc::restock_time() const
{
    return restock + myclass->get_shop_restock_interval();
}

std::string npc::get_restock_interval() const
{
    time_duration const restock_remaining =
        restock + myclass->get_shop_restock_interval() - calendar::turn;
    std::string restock_rem = to_string( restock_remaining );
    return restock_rem;
}

bool npc::is_shopkeeper() const
{
    return !is_player_ally() && !myclass->get_shopkeeper_items().empty();
}

npc &npc::get_trade_delegate()
{
    if( !has_trait( trait_INTERCOM_OPERATOR ) ) {
        return *this;
    }
    const faction_id fac = get_fac_id();
    for( npc *guy : g->get_npcs_if( [&fac]( const npc & n ) {
    return n.has_trait( trait_TRADE_BACKEND ) &&
               n.get_fac_id() == fac;
    } ) ) {
        return *guy;
    }
    return *this;
}

const npc &npc::get_trade_delegate() const
{
    if( !has_trait( trait_INTERCOM_OPERATOR ) ) {
        return *this;
    }
    const faction_id fac = get_fac_id();
    for( const npc *guy : g->get_npcs_if( [&fac]( const npc & n ) {
    return n.has_trait( trait_TRADE_BACKEND ) &&
               n.get_fac_id() == fac;
    } ) ) {
        return *guy;
    }
    return *this;
}

void npc::reconcile_schedule()
{
    if( has_active_operation_duty() ) {
        reconcile_active_operation_sleep();
        return;
    }
    if( myclass.is_null() ) {
        return;
    }
    const auto &[shift_start, shift_end] = myclass.obj().get_work_hours();
    if( shift_start == 0 && shift_end == 24 ) {
        return;
    }
    const int hour = to_hours<int>( time_past_midnight( calendar::turn ) );
    const bool on_shift = is_within_work_hours( hour, shift_start, shift_end );

    if( on_shift && in_sleep_state() ) {
        remove_effect( effect_sleep );
        remove_effect( effect_lying_down );
        remove_effect( effect_npc_suspend );
        if( activity.id() == ACT_TRY_SLEEP ) {
            activity.set_to_null();
        }
        if( !needs_food() ) {
            set_sleepiness( 0 );
        }
        clear_committed_goal();
    } else if( !on_shift && !in_sleep_state() && !needs_food() ) {
        if( get_sleepiness() < static_cast<int>( sleepiness_levels::TIRED ) ) {
            set_sleepiness( sleepiness_levels::TIRED );
        }
    }
}

void npc::reconcile_schedule_on_load()
{
    reconcile_schedule();

    if( has_active_operation_duty() || needs_food() || myclass.is_null() ) {
        return;
    }
    const auto &[shift_start, shift_end] = myclass.obj().get_work_hours();
    if( shift_start == 0 && shift_end == 24 ) {
        return;
    }
    const int hour = to_hours<int>( time_past_midnight( calendar::turn ) );
    const int minute = to_minutes<int>( time_past_midnight( calendar::turn ) ) % 60;
    const int now_mins = hour * 60 + minute;
    const int start_mins = shift_start * 60;
    const int end_mins = shift_end * 60;
    const bool wraps = shift_start > shift_end;
    const bool on_shift = wraps ? ( now_mins >= start_mins || now_mins < end_mins )
                          : ( now_mins >= start_mins && now_mins < end_mins );
    const int shift_len = wraps ? ( 24 * 60 - start_mins + end_mins )
                          : ( end_mins - start_mins );

    if( on_shift && shift_len > 0 ) {
        int mins_in = wraps && now_mins < start_mins
                      ? ( 24 * 60 - start_mins + now_mins )
                      : ( now_mins - start_mins );
        int expected = mins_in * static_cast<int>( sleepiness_levels::TIRED ) / shift_len;
        set_sleepiness( expected );
    }
}

int npc::minimum_item_value() const
{
    // TODO: Base on inventory
    int ret = 20;
    ret -= personality.collector;
    return ret;
}

double npc::value( const item &it ) const
{
    if( it.is_dangerous() || ( it.has_flag( flag_BOMB ) && it.active ) ) {
        return -1000;
    }

    int market_price = it.price( true );
    return value( it, market_price );
}

double npc::value( const item &it, double market_price ) const
{
    if( is_shopkeeper() ||
        // faction currency trades at market price
        ( my_fac != nullptr && my_fac->currency == it.typeId() ) ) {
        return market_price;
    }

    const item_location weapon = get_wielded_item();
    float ret = 1;
    if( it.is_maybe_melee_weapon() || it.is_gun() ) {
        // todo: remove when weapon_value takes an item_location
        double wield_val = weapon ? evaluate_weapon( *weapon ) : evaluate_weapon( null_item_reference() );
        double weapon_val = evaluate_weapon( it ) - wield_val;

        if( weapon_val > 0 ) {
            ret += weapon_val * 0.0002;
        }
    }

    if( it.is_food() && will_eat( it ).success() ) {
        int const kcal_need = get_healthy_kcal() - get_stored_kcal() + stomach.get_calories();
        int const quench_need = get_thirst();
        if( kcal_need > compute_effective_nutrients( it ).kcal() * 2 ) {
            ret += std::min( 3.0, 0.00005 * kcal_need );
        }
        if( quench_need > it.get_comestible()->quench * 2 ) {
            ret += std::min( 3.0, 0.0055 * quench_need );
        }
    } else if( it.is_ammo() ) {
        // TODO: magazines - don't count ammo as usable if the weapon isn't.
        if( ( weapon && weapon->is_gun() && weapon->ammo_types().count( it.ammo_type() ) ) ||
            has_gun_for_ammo( it.ammo_type() ) ) {
            ret += 0.2;
        }
    } else if( it.is_book() ) {
        islot_book &book = *it.type->book;
        ret += book.fun * 0.01;
        int const skill = get_knowledge_level( book.skill );
        if( book.skill && skill < book.level && skill >= book.req ) {
            ret += ( book.level - skill ) * 0.1;
        }
    } else if( it.is_tool() && !has_amount( it.typeId(), 1 ) ) {
        // TODO: Sometimes we want more than one tool?  Also we don't want EVERY tool.
        ret += 0.1;
    }
    return std::round( ret * market_price );
}

faction_price_rule const *npc::get_price_rules( item const &it ) const
{
    faction_price_rule const *ret = myclass->get_price_rules( it, *this );
    if( ret == nullptr && get_faction() != nullptr ) {
        ret = get_faction()->get_price_rules( it, *this );
    }
    return ret;
}

void healing_options::clear_all()
{
    bandage = false;
    disinfect = false;
    bleed = false;
    bite = false;
    infect = false;
}

bool healing_options::all_false() const
{
    return !any_true();
}

bool healing_options::any_true() const
{
    return bandage || bleed || bite || infect || disinfect;
}

void healing_options::set_all()
{
    bandage = true;
    bleed = true;
    bite = true;
    infect = true;
    disinfect = true;
}

bool npc::has_healing_item( healing_options try_to_fix )
{
    return !get_healing_item( try_to_fix, true )->is_null();
}

healing_options npc::has_healing_options()
{
    healing_options try_to_fix;
    try_to_fix.set_all();
    return has_healing_options( try_to_fix );
}

healing_options npc::has_healing_options( healing_options try_to_fix )
{
    healing_options can_fix;
    can_fix.clear_all();
    healing_options *fix_p = &can_fix;

    visit_items( [&fix_p, try_to_fix]( item_location node ) {
        const use_function *use = node->type->get_use( "heal" );
        if( use == nullptr ) {
            return VisitResponse::NEXT;
        }

        const heal_actor &actor = dynamic_cast<const heal_actor &>( *use->get_actor_ptr() );
        if( try_to_fix.bandage && !fix_p->bandage && actor.bandages_power > 0.0f ) {
            fix_p->bandage = true;
        }
        if( try_to_fix.disinfect && !fix_p->disinfect && actor.disinfectant_power > 0.0f ) {
            fix_p->disinfect = true;
        }
        if( try_to_fix.bleed && !fix_p->bleed && actor.bleed > 0 ) {
            fix_p->bleed = true;
        }
        if( try_to_fix.bite && !fix_p->bite && actor.bite > 0 ) {
            fix_p->bite = true;
        }
        if( try_to_fix.infect && !fix_p->infect && actor.infect > 0 ) {
            fix_p->infect = true;
        }
        // if we've found items for everything we're looking for, we're done
        if( ( !try_to_fix.bandage || fix_p->bandage ) &&
            ( !try_to_fix.disinfect || fix_p->disinfect ) &&
            ( !try_to_fix.bleed || fix_p->bleed ) &&
            ( !try_to_fix.bite || fix_p->bite ) &&
            ( !try_to_fix.infect || fix_p->infect ) ) {
            return VisitResponse::ABORT;
        }

        return VisitResponse::NEXT;
    } );
    return can_fix;
}

item_location npc::get_healing_item( healing_options try_to_fix, bool first_best )
{
    item_location best;
    visit_items( [&best, try_to_fix, first_best]( item_location node ) {
        const use_function *use = node->type->get_use( "heal" );
        if( use == nullptr ) {
            return VisitResponse::NEXT;
        }

        const heal_actor &actor = dynamic_cast<const heal_actor &>( *use->get_actor_ptr() );
        if( ( try_to_fix.bandage && actor.bandages_power > 0.0f ) ||
            ( try_to_fix.disinfect && actor.disinfectant_power > 0.0f ) ||
            ( try_to_fix.bleed && actor.bleed > 0 ) ||
            ( try_to_fix.bite && actor.bite > 0 ) ||
            ( try_to_fix.infect && actor.infect > 0 ) ) {
            best = node;
            if( first_best ) {
                return VisitResponse::ABORT;
            }
        }

        return VisitResponse::NEXT;
    } );

    return best;
}

bool npc::has_painkiller() const
{
    const int pain = get_pain();
    bool has_enough = false;
    visit_items(
    [&pain, &has_enough]( item_location node ) {
        const itype_id id = node->typeId();
        if( ( pain <= 35 && ( id == itype_aspirin || id == itype_acetaminophen ||
                              id == itype_ibuprofen ) ) ||
            ( pain >= 50 && id == itype_oxycodone ) ||
            id == itype_tramadol || id == itype_codeine ) {
            has_enough = true;
            return VisitResponse::ABORT;
        }
        return VisitResponse::NEXT;
    }
    );
    return has_enough;
}

item *npc::most_appropriate_painkiller()
{
    const int pain = get_pain();

    int difference = INT_MAX;
    item *ret = &null_item_reference();
    visit_items(
    [&pain, &difference, &ret]( item_location node ) {
        int diff = INT_MAX;
        itype_id type = node->typeId();
        if( type == itype_aspirin || type == itype_acetaminophen || type == itype_ibuprofen ) {
            diff = std::abs( pain - 15 );
        } else if( type == itype_codeine ) {
            diff = std::abs( pain - 30 );
        } else if( type == itype_oxycodone ) {
            diff = std::abs( pain - 60 );
        } else if( type == itype_heroin ) {
            diff = std::abs( pain - 100 );
        } else if( type == itype_tramadol ) {
            diff = std::abs( pain - 40 ) / 2; // Bonus since it's long-acting
        }

        if( diff < difference ) {
            difference = diff;
            ret = node.get_item();
        }
        return VisitResponse::NEXT;
    }
    );
    return ret;
}

bool npc::took_painkiller() const
{
    return has_effect( effect_pkill1_generic )  || has_effect( effect_pkill1_acetaminophen ) ||
           has_effect( effect_pkill1_nsaid ) || has_effect( effect_pkill2 ) ||
           has_effect( effect_pkill3 ) || has_effect( effect_pkill_l );
}

int npc::get_faction_ver() const
{
    return faction_api_version;
}

void npc::set_faction_ver( int new_version )
{
    faction_api_version = new_version;
}

bool npc::has_faction_relationship( const Character &you,
                                    const npc_factions::relationship flag ) const
{
    if( ( flag == npc_factions::relationship::watch_your_back ||
          flag == npc_factions::relationship::kill_on_sight ) && you.is_npc() &&
        radio_meeting::camp_members_share_cover( *this, *you.as_npc() ) ) {
        return flag == npc_factions::relationship::watch_your_back;
    }
    faction *p_fac = you.get_faction();
    if( !my_fac || !p_fac ) {
        return false;
    }

    return my_fac->has_relationship( p_fac->id, flag );
}

bool npc::is_ally( const Character &p ) const
{
    if( p.getID() == getID() ) {
        return true;
    }
    if( p.is_avatar() ) {
        if( my_fac && my_fac->id == faction_your_followers ) {
            return true;
        }
        if( faction_api_version < 2 ) {
            // legacy attitude support so let's be specific here
            if( attitude == NPCATT_FOLLOW || attitude == NPCATT_LEAD ||
                attitude == NPCATT_WAIT || mission == NPC_MISSION_ACTIVITY ||
                mission == NPC_MISSION_TRAVELLING || mission == NPC_MISSION_GUARD_ALLY ||
                mission == NPC_MISSION_CAMP_RESIDENT || has_companion_mission() ) {
                return true;
            }
        }
    } else {
        const npc &guy = dynamic_cast<const npc &>( p );
        if( my_fac && guy.get_faction() && my_fac->id == guy.get_faction()->id ) {
            return true;
        }
        if( faction_api_version < 2 ) {
            Character &player_character = get_player_character();
            if( is_ally( player_character ) && guy.is_ally( player_character ) ) {
                return true;
            }
            if( get_attitude_group( get_attitude() ) ==
                guy.get_attitude_group( guy.get_attitude() ) ) {
                return true;
            }
        }
    }
    return false;
}

bool npc::is_player_ally() const
{
    return is_ally( get_player_character() );
}

void npc::set_llm_intent_actions( const std::vector<llm_intent_action> &actions,
                                  const std::string &request_id,
                                  const std::string &target_hint ) const
{
    cancel_llm_give( "intent.superseded" );
    if( has_active_llm_action_status() ) {
        finish_llm_action( llm_action_phase::cancelled, "intent.superseded" );
    }
    llm_intent_state &state = llm_intent_state_for( *this );
    state.queue.clear();
    for( llm_intent_action action : actions ) {
        if( action != llm_intent_action::none ) {
            state.queue.push_back( action );
        }
    }
    state.active = llm_intent_action::none;
    state.active_turn = calendar::before_time_starts;
    state.last_applied_turn = calendar::before_time_starts;
    state.request_id = request_id;
    auto legend_it = state.legend_targets_by_request.find( request_id );
    if( legend_it != state.legend_targets_by_request.end() ) {
        state.legend_targets = std::move( legend_it->second );
        state.legend_targets_by_request.erase( legend_it );
    } else {
        state.legend_targets.clear();
    }
    state.target_hint = target_hint;
    if( !state.target_hint.empty() ) {
        state.target_attacks_remaining = 4;
        state.target_turns_remaining = 30;
        state.target_loss_grace_turns_remaining = 3;
    } else {
        state.target_attacks_remaining = 0;
        state.target_turns_remaining = 0;
        state.target_loss_grace_turns_remaining = 0;
    }
}

void npc::clear_llm_intent_actions()
{
    cancel_llm_give( "intent.cleared" );
    if( has_active_llm_action_status() ) {
        finish_llm_action( llm_action_phase::cancelled, "intent.cleared" );
    }
    llm_intent_state &state = llm_intent_state_for( *this );
    state.queue.clear();
    state.active = llm_intent_action::none;
    state.active_turn = calendar::before_time_starts;
    state.last_applied_turn = calendar::before_time_starts;
    state.request_id.clear();
    state.target_hint.clear();
    state.target_attacks_remaining = 0;
    state.target_turns_remaining = 0;
    state.target_loss_grace_turns_remaining = 0;
    state.panic_forced_turns_remaining = 0;
    state.calm_turns_remaining = 0;
    state.calm_start_panic = 0;
    state.legend_targets.clear();
    state.legend_targets_by_request.clear();
    state.move_arrival_state = llm_intent_action::none;
    state.hold_position_active = false;
    goto_to_this_pos = std::nullopt;
    state.response_pending = false;
    state.look_around_request_pending = false;
    state.look_around_request_id.clear();
    state.look_around_targets.clear();
    state.look_around_active_target = npc::llm_item_target{};
}

uint64_t npc::llm_intent_order_revision() const
{
    return llm_intent_state_for( *this ).order_revision;
}

void npc::cancel_llm_give( const std::string &reason ) const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    // A secondary selection may still be in flight before an approach exists.
    // Every owning order/cancellation boundary invalidates that selection too.
    ++state.order_revision;
    if( state.giving ) {
        state.giving.reset();
        finish_llm_action( llm_action_phase::cancelled, reason );
    }
}

void npc::set_llm_give( item_location selected, character_id recipient, bool avatar,
                        const std::string &tree, const std::string &request_id )
{
    clear_llm_intent_actions();
    begin_llm_action( llm_action_kind::give, "", selected ? selected->tname() : "",
                      std::nullopt, request_id );
    llm_intent_state_for( *this ).giving = llm_intent_state::gift{
        std::move( selected ), recipient, avatar, tree
    };
}

void npc::set_llm_intent_move_target( const std::optional<tripoint_abs_ms> &target,
                                      llm_intent_action arrival_state )
{
    llm_intent_state &state = llm_intent_state_for( *this );
    goto_to_this_pos = target;
    state.move_arrival_state = arrival_state;
    if( target ) {
        state.hold_position_active = false;
        talk_function::stop_guard( *this );
    } else {
        state.hold_position_active = false;
    }
}

void npc::set_llm_intent_legend_map( const std::string &request_id,
                                     std::map<char, weak_ptr_fast<Creature>> legend ) const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    if( request_id.empty() ) {
        state.legend_targets = std::move( legend );
        return;
    }
    state.legend_targets_by_request[request_id] = std::move( legend );
}

void npc::set_llm_intent_item_targets( const std::vector<llm_item_target> &targets,
                                       const std::string &secondary_request_id ) const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    state.look_around_request_pending = false;
    state.look_around_request_id = secondary_request_id;
    if( state.active_status.kind == llm_action_kind::look_around_pickup &&
        !is_terminal_llm_action_phase( state.active_status.phase ) ) {
        finish_llm_action( llm_action_phase::cancelled, "intent.targets_reset" );
    }
    state.look_around_targets.clear();
    state.look_around_active_target = npc::llm_item_target{};
    for( const llm_item_target &target : targets ) {
        if( !target.name.empty() ) {
            state.look_around_targets.push_back( target );
        }
    }
    llm_intent::log_event( string_format(
                               "look_around targets installed npc=\"%s\" id=%d primary=%s secondary=%s pending=false queued=%d",
                               get_name(), getID().get_value(), state.request_id,
                               state.look_around_request_id,
                               static_cast<int>( state.look_around_targets.size() ) ) );
}

void npc::set_llm_intent_response_pending( const bool pending ) const
{
    llm_intent_state_for( *this ).response_pending = pending;
}

void npc::set_llm_intent_item_request_pending( const bool pending ) const
{
    llm_intent_state_for( *this ).look_around_request_pending = pending;
}

std::map<std::string, std::string> npc::get_llm_intent_diagnostic_state() const
{
    const llm_intent_state &state = llm_intent_state_for( *this );
    std::string queued_targets;
    for( const llm_item_target &target : state.look_around_targets ) {
        if( !queued_targets.empty() ) {
            queued_targets += ", ";
        }
        queued_targets += target.name;
        if( target.quantity >= 0 ) {
            queued_targets += string_format( ":%d", target.quantity );
        }
    }
    return {
        { "primary_request_id", state.request_id },
        { "secondary_request_id", state.look_around_request_id },
        { "response_pending", state.response_pending ? "true" : "false" },
        { "look_around_request_pending", state.look_around_request_pending ? "true" : "false" },
        { "queued_target_count", std::to_string( state.look_around_targets.size() ) },
        { "queued_targets", queued_targets },
        { "active_target", state.look_around_active_target.name },
        { "fetching_item", fetching_item ? "true" : "false" }
    };
}

void npc::add_llm_intent_memory( const std::string &player_utterance,
                                 const std::string &npc_response,
                                 const std::vector<std::string> &actions ) const
{
    if( player_utterance.empty() && npc_response.empty() && actions.empty() ) {
        return;
    }
    llm_intent_state &state = llm_intent_state_for( *this );
    llm_intent_memory_entry entry;
    entry.turn = calendar::turn;
    entry.player_utterance = player_utterance;
    entry.npc_response = npc_response;
    entry.actions = actions;
    state.conversation_memory.push_back( std::move( entry ) );
    const size_t max_entries = actions.empty() ? 5 : 2;
    while( state.conversation_memory.size() > max_entries ) {
        state.conversation_memory.pop_front();
    }
}

std::vector<npc::llm_intent_memory_entry> npc::get_llm_intent_memory() const
{
    const llm_intent_state &state = llm_intent_state_for( *this );
    return std::vector<llm_intent_memory_entry>( state.conversation_memory.begin(),
            state.conversation_memory.end() );
}

void npc::add_llm_overheard_memory( const std::string &npc_name,
                                    const std::string &npc_response,
                                    const std::vector<std::string> &actions ) const
{
    if( npc_name.empty() && npc_response.empty() && actions.empty() ) {
        return;
    }
    llm_intent_state &state = llm_intent_state_for( *this );
    llm_overheard_memory_entry entry;
    entry.turn = calendar::turn;
    entry.npc_name = npc_name;
    entry.npc_response = npc_response;
    entry.actions = actions;
    state.overheard_memory.push_back( std::move( entry ) );
    const size_t max_entries = actions.empty() ? 4 : 2;
    while( state.overheard_memory.size() > max_entries ) {
        state.overheard_memory.pop_front();
    }
}

std::vector<npc::llm_overheard_memory_entry> npc::get_llm_overheard_memory() const
{
    const llm_intent_state &state = llm_intent_state_for( *this );
    return std::vector<llm_overheard_memory_entry>( state.overheard_memory.begin(),
            state.overheard_memory.end() );
}

void npc::schedule_next_llm_random_call( int base_turns ) const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    if( base_turns <= 0 ) {
        state.random_call_base_turns = 0;
        state.random_call_next_turn = calendar::before_time_starts;
        return;
    }
    const int jitter = std::max( 1, base_turns / 6 );
    const int wait_turns = std::max( 1, base_turns + rng( -jitter, jitter ) );
    state.random_call_base_turns = base_turns;
    state.random_call_next_turn = calendar::turn + time_duration::from_turns( wait_turns );
}

bool npc::llm_random_call_due( int base_turns ) const
{
    if( base_turns <= 0 ) {
        return false;
    }
    llm_intent_state &state = llm_intent_state_for( *this );
    if( state.random_call_base_turns != base_turns ||
        state.random_call_next_turn == calendar::before_time_starts ) {
        schedule_next_llm_random_call( base_turns );
        return false;
    }
    return calendar::turn >= state.random_call_next_turn;
}

bool npc::has_llm_intent_actions() const
{
    llm_intent_state &state = llm_intent_state_for( *this );
    return state.active != llm_intent_action::none || !state.queue.empty();
}

std::vector<llm_intent_action> npc::get_llm_intent_actions_for_test() const
{
    const llm_intent_state &state = llm_intent_state_for( *this );
    std::vector<llm_intent_action> actions;
    actions.reserve( state.queue.size() + ( state.active != llm_intent_action::none ? 1 : 0 ) );
    if( state.active != llm_intent_action::none ) {
        actions.push_back( state.active );
    }
    for( const llm_intent_action action : state.queue ) {
        actions.push_back( action );
    }
    return actions;
}

bool npc::is_friendly( const Character &p ) const
{
    return is_ally( p ) || ( p.is_avatar() && ( is_walking_with() || is_player_ally() ) );
}

bool npc::is_minion() const
{
    return is_player_ally() && op_of_u.trust >= 5;
}

bool npc::guaranteed_hostile() const
{
    const bandit_live_world::hostile_operation_player_relationship operation_relationship =
        bandit_live_world::hostile_operation_player_relationship_for(
            overmap_buffer.global_state.bandit_live_world, getID() );
    if( operation_relationship ==
        bandit_live_world::hostile_operation_player_relationship::shakedown_parley ||
        operation_relationship ==
        bandit_live_world::hostile_operation_player_relationship::paid_departure ) {
        return false;
    }
    if( attitude_to( get_player_character() ) == Attitude::HOSTILE ) {
        return true;
    }
    if( radio_meeting::bandit_under_cover( get_avatar(), *this ) ||
        radio_meeting::camp_member_leaving( get_avatar(), *this ) ||
        has_ecology_covert_noncombat_relationship( get_player_character() ) ) {
        return false;
    }
    return is_enemy() || ( my_fac && my_fac->guaranteed_hostile() );
}

bool npc::is_walking_with() const
{
    return attitude == NPCATT_FOLLOW || attitude == NPCATT_LEAD || attitude == NPCATT_WAIT;
}

bool npc::can_follow_player_now() const
{
    if( !is_following() ) {
        return false;
    }
    if( has_flag( json_flag_CANNOT_MOVE ) ) {
        return false;
    }
    const Character &player = get_player_character();
    if( player.in_vehicle && !in_vehicle ) {
        return false;
    }
    if( player.in_vehicle && in_vehicle ) {
        return false;
    }
    return true;
}

int npc::desired_follow_radius() const
{
    return rules.has_flag( ally_rule::follow_close ) ? follow_distance() : 6;
}

bool npc::is_obeying( const Character &p ) const
{
    return is_ally( p ) && ( ( p.is_avatar() && is_walking_with() ) || is_stationary( true ) );
}

bool npc::is_following() const
{
    return attitude == NPCATT_FOLLOW || attitude == NPCATT_WAIT;
}

bool npc::is_leader() const
{
    return attitude == NPCATT_LEAD;
}

bool npc::is_enemy() const
{
    return attitude == NPCATT_KILL || attitude == NPCATT_FLEE;
}

bool npc::has_ecology_covert_noncombat_relationship( const Character &other ) const
{
    if( hit_by_player || ( !other.is_avatar() &&
                           !( other.is_npc() && other.as_npc()->is_player_ally() ) ) ) {
        return false;
    }
    return has_ecology_covert_player_camp_assignment();
}

bool npc::has_ecology_covert_player_camp_assignment() const
{
    if( attitude != NPCATT_NULL || my_fac == nullptr ||
        ( my_fac->id != faction_hells_raiders && my_fac->id != faction_cannibal_camp ) ) {
        return false;
    }
    const std::optional<bandit_live_world::covert_scout_relationship_read> read =
        bandit_live_world::read_active_covert_scout_member(
            overmap_buffer.global_state.bandit_live_world, getID() );
    if( !read ) {
        return false;
    }
    return std::any_of( read->target_footprint.begin(), read->target_footprint.end(),
    []( const tripoint_abs_omt & target_omt ) {
        return overmap_buffer.is_player_camp_omt( target_omt );
    } );
}

bool npc::is_stationary( bool include_guards ) const
{
    if( include_guards && is_guarding() ) {
        return true;
    }
    return ( !is_following() && mission == NPC_MISSION_SHELTER ) || mission == NPC_MISSION_SHOPKEEP ||
           has_effect( effect_infection );
}

bool npc::has_player_guard_order() const
{
    return mission == NPC_MISSION_GUARD_ALLY ||
           ( previous_mission == NPC_MISSION_GUARD_ALLY && guard_pos &&
             has_player_activity() && activity.id() == ACT_FIRSTAID );
}

void npc::follow_from_guard()
{
    if( has_player_activity() && has_player_guard_order() ) {
        // Change the order to resume, as for a recalled camp patrol.
        // Overwriting the activity mission here strands the paid treatment.
        previous_mission = NPC_MISSION_NULL;
        previous_attitude = NPCATT_FOLLOW;
        npc_local_combat::reset( *this );
    } else {
        set_attitude( NPCATT_FOLLOW );
        set_mission( NPC_MISSION_NULL );
    }
}

bool npc::is_guarding() const
{
    return mission == NPC_MISSION_GUARD || has_player_guard_order() || is_patrolling();
}

bool npc::is_patrolling() const
{
    return mission == NPC_MISSION_GUARD_PATROL;
}

bool npc::has_player_activity() const
{
    return activity && mission == NPC_MISSION_ACTIVITY && attitude == NPCATT_ACTIVITY;
}

bool npc::is_travelling() const
{
    return mission == NPC_MISSION_TRAVELLING;
}

Creature::Attitude npc::attitude_to( const Creature &other ) const
{
    if( ( other.is_avatar() || other.is_npc() ) &&
        ( knows_property_theft_by( other.as_character()->getID() ) ||
          property_conflict_attackers.count( other.as_character()->getID() ) ) ) {
        // Specific, actually learned culprit knowledge is a real cause that
        // can end peaceful contact. It does not make an entire faction an enemy.
        return Attitude::HOSTILE;
    }
    if( other.is_avatar() ) {
        if( radio_meeting::bandit_under_cover( *other.as_character(), *this ) ||
            radio_meeting::camp_member_leaving( *other.as_character(), *this ) ) {
            return Attitude::NEUTRAL;
        }
        const bandit_live_world::hostile_operation_player_relationship operation_relationship =
            bandit_live_world::hostile_operation_player_relationship_for(
                overmap_buffer.global_state.bandit_live_world, getID() );
        if( operation_relationship ==
            bandit_live_world::hostile_operation_player_relationship::shakedown_parley ||
            operation_relationship ==
            bandit_live_world::hostile_operation_player_relationship::paid_departure ) {
            return Creature::Attitude::NEUTRAL;
        }
    }
    if( other.is_npc() ) {
        const npc &other_npc = *other.as_npc();
        if( radio_meeting::camp_members_share_cover( *this, other_npc ) ) {
            return Attitude::FRIENDLY;
        }
        const bool this_ally = is_player_ally();
        const bool other_ally = other_npc.is_player_ally();
        if( this_ally != other_ally ) {
            const npc &bandit = this_ally ? other_npc : *this;
            if( radio_meeting::bandit_under_cover( get_avatar(), bandit ) ||
                radio_meeting::camp_member_leaving( get_avatar(), bandit ) ) {
                return Attitude::NEUTRAL;
            }
            const character_id bandit_id = this_ally ? other_npc.getID() : getID();
            const auto relationship = bandit_live_world::hostile_operation_player_relationship_for(
                                          overmap_buffer.global_state.bandit_live_world, bandit_id );
            if( relationship == bandit_live_world::hostile_operation_player_relationship::shakedown_parley ||
                relationship == bandit_live_world::hostile_operation_player_relationship::paid_departure ) {
                return Attitude::NEUTRAL;
            }
        }
    }
    if( llm_intent::enabled() ) {
        const llm_intent_state &state = llm_intent_state_for( *this );
        if( state.target_attacks_remaining > 0 && state.target_turns_remaining > 0 &&
            !state.target_hint.empty() ) {
            const Creature *forced = ai_cache.ordered_subject.lock().get();
            if( forced != nullptr && forced == &other ) {
                return Creature::Attitude::HOSTILE;
            }
        }
    }

    if( other.is_npc() || other.is_avatar() ) {
        const Character &other_character = dynamic_cast<const Character &>( other );
        if( has_ecology_covert_noncombat_relationship( other_character ) ||
            ( other.is_npc() &&
              other.as_npc()->has_ecology_covert_noncombat_relationship( *this ) ) ) {
            return Creature::Attitude::NEUTRAL;
        }
    }

    const auto camp_profile = bandit_live_world::active_local_camp_member_profile(
                                  overmap_buffer.global_state.bandit_live_world, getID() );
    if( camp_profile == bandit_live_world::hostile_site_profile::cannibal_camp ) {
        if( other.is_npc() || other.is_avatar() ) {
            const Character &human = dynamic_cast<const Character &>( other );
            if( ( other.is_npc() && other.as_npc()->get_fac_id() == get_fac_id() ) ||
                has_faction_relationship( human, npc_factions::relationship::watch_your_back ) ) {
                return Attitude::FRIENDLY;
            }
            return Attitude::HOSTILE;
        }
        if( other.is_monster() && other.as_monster()->type->in_species( species_id( "ZOMBIE" ) ) ) {
            return Attitude::HOSTILE;
        }
    }

    const auto same_as = []( const Creature * lhs, const Creature * rhs ) {
        return &lhs == &rhs;
    };

    for( const weak_ptr_fast<Creature> &buddy : ai_cache.friends ) {
        if( same_as( &other, buddy.lock().get() ) ) {
            return Creature::Attitude::FRIENDLY;
        }
    }
    for( const weak_ptr_fast<Creature> &enemy : ai_cache.hostile_guys ) {
        if( same_as( &other, enemy.lock().get() ) ) {
            return Creature::Attitude::HOSTILE;
        }
    }
    for( const weak_ptr_fast<Creature> &neutral : ai_cache.neutral_guys ) {
        if( same_as( &other, neutral.lock().get() ) ) {
            return Creature::Attitude::NEUTRAL;
        }
    }

    if( other.is_npc() || other.is_avatar() ) {
        const Character &guy = dynamic_cast<const Character &>( other );
        // check faction relationships first
        if( has_faction_relationship( guy, npc_factions::relationship::kill_on_sight ) ) {
            return Attitude::HOSTILE;
        } else if( has_faction_relationship( guy, npc_factions::relationship::watch_your_back ) ) {
            return Attitude::FRIENDLY;
        }
    }

    Character &player_character = get_player_character();
    if( is_player_ally() ) {
        // Friendly NPCs share player's alliances
        return player_character.attitude_to( other );
    }

    if( other.is_npc() ) {
        // Hostile NPCs are also hostile towards player's allies
        if( is_enemy() && other.attitude_to( player_character ) == Attitude::FRIENDLY ) {
            return Attitude::HOSTILE;
        }

        return Attitude::NEUTRAL;
    } else if( other.is_avatar() ) {
        // A personal enemy can retreat without forgetting who drove them
        // back. Respect current truces, cover and allied relationships above.
        // Fear alone gives a civilian no permission to attack.
        if( attitude == NPCATT_FLEE_TEMP && previous_attitude == NPCATT_KILL &&
            has_effect( effect_npc_flee_player ) ) {
            return Attitude::HOSTILE;
        }
        // For now, make it symmetric.
        return other.attitude_to( *this );
    }

    // TODO: Get rid of the ugly cast without duplicating checks
    const monster &m = dynamic_cast<const monster &>( other );
    switch( m.attitude( this ) ) {
        case MATT_FOLLOW:
        case MATT_FPASSIVE:
        case MATT_IGNORE:
        case MATT_FLEE:
            if( m.has_flag( mon_flag_HIT_AND_RUN ) ) {
                return Attitude::HOSTILE;
            } else {
                return Attitude::NEUTRAL;
            }
        case MATT_FRIEND:
            return Attitude::FRIENDLY;
        case MATT_ATTACK:
            return Attitude::HOSTILE;
        case MATT_NULL:
        case NUM_MONSTER_ATTITUDES:
            break;
    }

    return Attitude::NEUTRAL;
}

void npc::npc_dismount()
{
    map &here = get_map();

    if( !mounted_creature || !has_effect( effect_riding ) ) {
        add_msg_debug( debugmode::DF_NPC,
                       "NPC %s tried to dismount, but they have no mount, or they are not riding",
                       disp_name() );
        return;
    }
    std::optional<tripoint_bub_ms> pnt;
    for( const tripoint_bub_ms &elem : here.points_in_radius( pos_bub( here ), 1 ) ) {
        if( g->is_empty( elem ) ) {
            pnt = elem;
            break;
        }
    }
    if( !pnt ) {
        add_msg_debug( debugmode::DF_NPC, "NPC %s could not find a place to dismount.", disp_name() );
        return;
    }
    remove_effect( effect_riding );
    if( mounted_creature->has_flag( mon_flag_RIDEABLE_MECH ) &&
        !mounted_creature->type->mech_weapon.is_empty() ) {
        get_wielded_item().remove_item();
    }
    mounted_creature->remove_effect( effect_ridden );
    mounted_creature->add_effect( effect_controlled, 5_turns );
    mounted_creature->mounted_player = nullptr;
    mounted_creature->mounted_player_id = character_id();
    mounted_creature = nullptr;
    setpos( here, *pnt );
    mod_moves( -get_speed() );
}

std::map<damage_type_id, int> npc::smash_ability() const
{
    if( is_hallucination() || ( is_player_ally() && !rules.has_flag( ally_rule::allow_bash ) ) ) {
        // Not allowed to bash
        return {};
    }

    return Character::smash_ability();
}

float npc::danger_assessment() const
{
    return ai_cache.danger_assessment;
}

float npc::average_damage_dealt()
{
    item &weap = get_wielded_item() ? *get_wielded_item() : null_item_reference();
    return static_cast<float>( melee_value( weap ) );
}

bool npc::bravery_check( int diff ) const
{
    return dice( 10 + personality.bravery, 6 ) >= dice( diff, 4 );
}

bool npc::emergency() const
{
    return emergency( ai_cache.danger_assessment );
}

bool npc::emergency( float danger ) const
{
    return danger > ( personality.bravery * 3 * hp_percentage() ) / 100.0;
}

//Check if this npc is currently in the list of active npcs.
//Active npcs are the npcs near the player that are actively simulated.
bool npc::is_active() const
{
    return get_creature_tracker().creature_at<npc>( pos_bub() ) == this;
}

int npc::follow_distance() const
{
    Character &player_character = get_player_character();
    map &here = get_map();
    // HACK: If the player is standing on stairs, follow closely
    // This makes the stair hack less painful to use
    if( is_walking_with() &&
        ( here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, player_character.pos_bub() ) ||
          here.has_flag( ter_furn_flag::TFLAG_GOES_UP, player_character.pos_bub() ) ) ) {
        return 1;
    }
    // Uses ally_rule follow_distance_2 to determine if should follow by 2 or 4 tiles
    if( rules.has_flag( ally_rule::follow_distance_2 ) ) {
        return 2;
    }
    // If NPC doesn't see player, change follow distance to 2
    if( !sees( here,  player_character ) ) {
        return 2;
    }
    return 4;
}

nc_color npc::basic_symbol_color() const
{
    if( has_ecology_covert_noncombat_relationship( get_player_character() ) ) {
        return c_pink;
    } else if( attitude == NPCATT_KILL ) { // NOLINT(bugprone-branch-clone)
        return c_red;
    } else if( attitude == NPCATT_FLEE || attitude == NPCATT_FLEE_TEMP ) {
        return c_light_red;
    } else if( is_player_ally() ) {
        return c_green;
    } else if( is_walking_with() ) {
        return c_light_green;
    } else if( guaranteed_hostile() ) {
        return c_red;
    }
    return c_pink;
}

int npc::print_info( const catacurses::window &w, int line, int vLines, int column ) const
{
    const map &here = get_map();

    const int last_line = line + vLines;
    const int iWidth = getmaxx( w ) - 1 - column;
    // First line of w is the border; the next 4 are terrain info, and after that
    // is a blank line. w is 13 characters tall, and we can't use the last one
    // because it's a border as well; so we have lines 6 through 11.
    // w is also 53 characters wide - 2 characters for border = 51 characters for us

    // Header.
    mvwprintz( w, point( column, line++ ), c_light_blue, _( "-----CHARACTER-----" ) );

    // Print health bar and NPC name on the first line.
    std::pair<std::string, nc_color> bar = get_hp_bar( hp_percentage(), 100 );
    mvwprintz( w, point( column, line ), bar.second, bar.first );
    const int bar_max_width = 5;
    const int bar_width = utf8_width( bar.first );
    mvwhline( w, point( column + 3, line ), c_white, '.', bar_max_width - bar_width );
    line += fold_and_print( w, point( column + bar_max_width + 1, line ),
                            iWidth - bar_max_width - 1, basic_symbol_color(), get_name() );

    Character &player_character = get_player_character();
    // Hostility and current attitude indicator on the second line.
    Attitude att = attitude_to( player_character );
    const std::pair<translation, nc_color> res = Creature::get_attitude_ui_data( att );
    mvwprintz( w, point( column, line++ ), res.second, res.first.translated() );
    wprintz( w, c_light_gray, ";" );
    wprintz( w, symbol_color(), " %s", get_current_status() );

    // Awareness indicator on the third line.
    std::string senses_str = sees( here, player_character ) ? _( "Aware of your presence" ) :
                             _( "Unaware of you" );
    line += fold_and_print( w, point( column, line ), iWidth,
                            sees( here, player_character ) ? c_yellow : c_green,
                            senses_str );

    // Print what item the NPC is holding if any on the fourth line.
    if( is_armed() ) {
        line += fold_and_print( w, point( column, line ), iWidth, c_red,
                                std::string( "<color_light_gray>" ) + _( "Wielding: " ) + std::string( "</color>" ) +
                                get_wielded_item()->tname() );
    }

    // Worn gear list on following lines.
    const std::list<item_location> visible_worn_items = get_visible_worn_items();
    const std::string worn_str = enumerate_as_string( visible_worn_items.begin(),
    visible_worn_items.end(), []( const item_location & it ) {
        return it.get_item()->tname();
    } );
    if( !worn_str.empty() ) {
        std::vector<std::string> worn_lines = foldstring( _( "Wearing: " ) + worn_str, iWidth );
        int worn_numlines = worn_lines.size();
        for( int i = 0; i < worn_numlines && line < last_line; i++ ) {
            if( line + 1 == last_line ) {
                worn_lines[i].append( "…" );
            }
            trim_and_print( w, point( column, line++ ), iWidth, c_light_gray, worn_lines[i] );
        }
    }

    if( line == last_line ) {
        return line;
    }

    int visibility_cap = player_character.get_mutation_visibility_cap( this );
    const std::string trait_str = visible_mutations( visibility_cap );
    if( !trait_str.empty() ) {
        std::vector<std::string> trait_lines = foldstring( _( "Traits: " ) + trait_str, iWidth );
        int trait_numlines = trait_lines.size();
        for( int i = 0; i < trait_numlines && line < last_line; i++ ) {
            if( line + 1 == last_line ) {
                trait_lines[i].append( "…" );
            }
            trim_and_print( w, point( column, line++ ), iWidth, c_light_gray, trait_lines[i] );
        }
    }

    return line;
}

std::string npc::opinion_text() const
{
    std::string ret;
    std::string desc;

    if( op_of_u.trust <= -10 ) {
        desc = _( "Completely untrusting" );
    } else if( op_of_u.trust <= -6 ) {
        desc = _( "Very untrusting" );
    } else if( op_of_u.trust <= -3 ) {
        desc = _( "Untrusting" );
    } else if( op_of_u.trust <= 2 ) {
        desc = _( "Uneasy" );
    } else if( op_of_u.trust <= 4 ) {
        desc = _( "Trusting" );
    } else if( op_of_u.trust < 10 ) {
        desc = _( "Very trusting" );
    } else {
        desc = _( "Completely trusting" );
    }

    ret += string_format( _( "Trust: %d (%s);\n" ), op_of_u.trust, desc );

    if( op_of_u.fear <= -10 ) {
        desc = _( "Thinks you're laughably harmless" );
    } else if( op_of_u.fear <= -6 ) {
        desc = _( "Thinks you're harmless" );
    } else if( op_of_u.fear <= -3 ) {
        desc = _( "Unafraid" );
    } else if( op_of_u.fear <= 2 ) {
        desc = _( "Wary" );
    } else if( op_of_u.fear <= 5 ) {
        desc = _( "Afraid" );
    } else if( op_of_u.fear < 10 ) {
        desc = _( "Very afraid" );
    } else {
        desc = _( "Terrified" );
    }

    ret += string_format( _( "Fear: %d (%s);\n" ), op_of_u.fear, desc );

    if( op_of_u.value <= -10 ) {
        desc = _( "Considers you a major liability" );
    } else if( op_of_u.value <= -6 ) {
        desc = _( "Considers you a burden" );
    } else if( op_of_u.value <= -3 ) {
        desc = _( "Considers you an annoyance" );
    } else if( op_of_u.value <= 2 ) {
        desc = _( "Doesn't care about you" );
    } else if( op_of_u.value <= 5 ) {
        desc = _( "Values your presence" );
    } else if( op_of_u.value < 10 ) {
        desc = _( "Treasures you" );
    } else {
        desc = _( "Best Friends Forever!" );
    }

    ret += string_format( _( "Value: %d (%s);\n" ), op_of_u.value, desc );

    if( op_of_u.anger <= -10 ) {
        desc = _( "You can do no wrong!" );
    } else if( op_of_u.anger <= -6 ) {
        desc = _( "You're good people" );
    } else if( op_of_u.anger <= -3 ) {
        desc = _( "Thinks well of you" );
    } else if( op_of_u.anger <= 2 ) {
        desc = _( "Ambivalent" );
    } else if( op_of_u.anger <= 5 ) {
        desc = _( "Pissed off" );
    } else if( op_of_u.anger < 10 ) {
        desc = _( "Angry" );
    } else {
        desc = _( "About to kill you" );
    }

    ret += string_format( _( "Anger: %d (%s)." ), op_of_u.anger, desc );

    return ret;
}

static void maybe_shift( tripoint_bub_ms &pos, const point_rel_ms &d )
{
    if( !pos.is_invalid() ) {
        pos += d.raw();  // TODO: Make += etc. available to corresponding relative coordinates.
    }
}

void npc::shift( const point_rel_sm &s )
{
    const point_rel_ms shift = coords::project_to<coords::ms>( s );
    // TODO: convert these to absolute coords and get rid of shift()
    maybe_shift( wanted_item_pos, -shift );
    path.clear();
}

bool npc::is_dead() const
{
    return dead || is_dead_state();
}

void npc::reboot()
{
    npc_local_combat::reset( *this );
    //The NPC got into an infinite loop, in game.cpp  -monmove() - a debugmsg just popped up
    // informing player of this.
    // put them to sleep and reboot their brain.
    // they can be woken up by the player, and if their brain is fixed, great,
    // if not, they will faint again, and the NPC can be kept asleep until the bug is fixed.
    cancel_activity();
    sleep_session.end();
    path.clear();
    last_player_seen_pos = std::nullopt;
    last_seen_player_turn = 999;
    wanted_item_pos = tripoint_bub_ms::invalid;
    guard_pos = std::nullopt;
    goal = no_goal_point;
    fetching_item = false;
    has_new_items = true;
    worst_item_value = 0;
    mission = NPC_MISSION_NULL;
    patience = 0;
    ai_cache.danger = 0;
    ai_cache.total_danger = 0;
    ai_cache.danger_assessment = 0;
    ai_cache.target.reset();
    ai_cache.ally.reset();
    ai_cache.can_heal.clear_all();
    ai_cache.sound_alerts.clear();
    ai_cache.s_abs_pos = tripoint_abs_ms::zero;
    ai_cache.stuck = 0;
    ai_cache.guard_pos = std::nullopt;
    ai_cache.my_weapon_value = 0;
    ai_cache.friends.clear();
    ai_cache.dangerous_explosives.clear();
    ai_cache.threat_map.fill( 0.0f );
    ai_cache.searched_tiles.clear();
    activity = player_activity();
    clear_destination();
    activity_handlers::clean_may_activity_occupancy_items_var( *this );
    add_effect( effect_npc_suspend, 24_hours, true, 1 );
}

void npc::die( map *here, Creature *nkiller )
{
    die_impl( here, nkiller, nullptr );
}

bool npc_home_pending_death::has_physiological_causes() const
{
    auto previous = npc_physiological_death_from_id( cause );
    if( !previous ) {
        return false;
    }
    for( const auto &id : additional_physiological_causes ) {
        const auto next = npc_physiological_death_from_id( id );
        // A body step can select one overdose, then starvation and thirst.
        if( !next || *next < npc_physiological_death_cause::starvation || *next <= *previous ) {
            return false;
        }
        previous = next;
    }
    return true;
}

void npc::resolve_pending_home_death( map *here )
{
    const auto &pending = *pending_home_death;
    die_impl( here, pending.source.resolve_creature(),
              pending.effect_phase == "body_completed" && pending.has_physiological_causes() ?
              &pending : nullptr );
}

void npc::die_impl( map *here, Creature *nkiller, const npc_home_pending_death *physiology )
{
    if( dead ) {
        // We are already dead, don't die again, note that npc::dead is
        // *only* set to true in this function!
        return;
    }
    prevent_death_reminder = false;
    dialogue d( get_talker_for( this ), nkiller == nullptr ? nullptr : get_talker_for( nkiller ) );
    for( effect_on_condition_id &eoc : death_eocs ) {
        if( eoc->type == eoc_type::NPC_DEATH ) {
            eoc->activate( d );
        } else {
            debugmsg( "Tried to use non NPC_DEATH eoc_type %s for an NPC death.", eoc.c_str() );
        }
    }
    const bool resolving_home_death = pending_home_death.has_value();
    if( !resolving_home_death ) {
        get_event_bus().send<event_type::character_dies>( getID() );
    }
    // Check if npc doesn't die due to EoC as a result
    if( prevent_death_reminder ) {
        prevent_death_reminder = false;
        if( !is_dead() ) {
            return;
        }
    }
    if( resolving_home_death ) {
        if( physiology ) {
            report_physiological_death( *npc_physiological_death_from_id( physiology->cause ) );
            for( const auto &id : physiology->additional_physiological_causes ) {
                report_physiological_death( *npc_physiological_death_from_id( id ) );
            }
        }
        get_event_bus().send<event_type::character_dies>( getID() );
    }

    if( assigned_camp ) {
        std::optional<basecamp *> bcp = overmap_buffer.find_camp( ( *assigned_camp ).xy() );
        if( bcp ) {
            ( *bcp )->remove_assignee( getID() );
        }
    }
    assigned_camp = std::nullopt;
    // Need to unboard from vehicle before dying, otherwise
    // the vehicle code cannot find us
    if( in_vehicle ) {
        here->unboard_vehicle( pos_bub( *here ), true );
    }
    if( is_mounted() ) {
        monster *critter = mounted_creature.get();
        critter->remove_effect( effect_ridden );
        critter->mounted_player = nullptr;
        critter->mounted_player_id = character_id();
    }
    // if this NPC was the only member of a micro-faction, clean it up.
    if( my_fac ) {
        if( !is_fake() && !is_hallucination() ) {
            if( my_fac->members.size() == 1 ) {
                for( const item *elem : inv_dump() ) {
                    elem->remove_owner();
                    elem->remove_old_owner();
                }
            }
            my_fac->remove_member( getID() );
            my_fac = nullptr;
        }
    }
    dead = true;
    npc_tactics::departed( *this );
    npc_promises::release( *this );
    Character::die( here, nkiller );

    if( !quiet_death ) {
        if( is_hallucination() || lifespan_end ) {
            add_msg_if_player_sees( *this, _( "%s disappears." ), get_name().c_str() );
            return;
        }

        add_msg_if_player_sees( *this, _( "%s dies!" ), get_name() );
    }

    if( Character *ch = dynamic_cast<Character *>( killer ) ) {
        get_event_bus().send<event_type::character_kills_character>( ch->getID(), getID(), get_name(),
                myclass.c_str() );
    }
    Character &player_character = get_player_character();
    if( killer == &player_character ) {
        player_character.apply_murder_penalties( this );
    }

    if( spawn_corpse ) {
        place_corpse( here );
    }
}

void npc::prevent_death()
{
    marked_for_death = false;
    prevent_death_reminder = true;
    Character::prevent_death();
}

std::string npc_attitude_id( npc_attitude att )
{
    static const std::map<npc_attitude, std::string> npc_attitude_ids = {
        { NPCATT_NULL, "NPCATT_NULL" },
        { NPCATT_TALK, "NPCATT_TALK" },
        { NPCATT_FOLLOW, "NPCATT_FOLLOW" },
        { NPCATT_LEAD, "NPCATT_LEAD" },
        { NPCATT_WAIT, "NPCATT_WAIT" },
        { NPCATT_MUG, "NPCATT_MUG" },
        { NPCATT_WAIT_FOR_LEAVE, "NPCATT_WAIT_FOR_LEAVE" },
        { NPCATT_KILL, "NPCATT_KILL" },
        { NPCATT_FLEE, "NPCATT_FLEE" },
        { NPCATT_FLEE_TEMP, "NPCATT_FLEE_TEMP" },
        { NPCATT_HEAL, "NPCATT_HEAL" },
        { NPCATT_ACTIVITY, "NPCATT_ACTIVITY" },
        { NPCATT_RECOVER_GOODS, "NPCATT_RECOVER_GOODS" },
        { NPCATT_LEGACY_1, "NPCATT_LEGACY_1" },
        { NPCATT_LEGACY_2, "NPCATT_LEGACY_2" },
        { NPCATT_LEGACY_3, "NPCATT_LEGACY_3" },
        { NPCATT_LEGACY_4, "NPCATT_LEGACY_4" },
        { NPCATT_LEGACY_5, "NPCATT_LEGACY_5" },
        { NPCATT_LEGACY_6, "NPCATT_LEGACY_6" },
    };
    const auto &iter = npc_attitude_ids.find( att );
    if( iter == npc_attitude_ids.end() ) {
        debugmsg( "Invalid attitude: %d", att );
        return "NPCATT_INVALID";
    }

    return iter->second;
}

std::optional<int> npc::closest_enemy_to_friendly_distance() const
{
    return ai_cache.closest_enemy_to_friendly_distance();
}

const std::vector<weak_ptr_fast<Creature>> &npc::get_cached_friends() const
{
    return ai_cache.friends;
}

std::string npc_attitude_name( npc_attitude att )
{
    switch( att ) {
        // Don't care/ignoring player
        case NPCATT_NULL:
            return _( "Ignoring" );
        // Move to and talk to player
        case NPCATT_TALK:
            return _( "Wants to talk" );
        // Follow the player
        case NPCATT_FOLLOW:
            return _( "Following" );
        // Lead the player, wait for them if they're behind
        case NPCATT_LEAD:
            return _( "Leading" );
        // Waiting for the player
        case NPCATT_WAIT:
            return _( "Waiting for you" );
        // Mug the player
        case NPCATT_MUG:
            return _( "Mugging you" );
        // Attack the player if our patience runs out
        case NPCATT_WAIT_FOR_LEAVE:
            return _( "Waiting for you to leave" );
        // Kill the player
        case NPCATT_KILL:
            return _( "Attacking to kill" );
        // Get away from the player
        case NPCATT_FLEE:
        case NPCATT_FLEE_TEMP:
            return _( "Fleeing" );
        // Get to the player and heal them
        case NPCATT_HEAL:
            return _( "Healing you" );
        case NPCATT_ACTIVITY:
            return _( "Performing a task" );
        case NPCATT_RECOVER_GOODS:
            return _( "Trying to recover stolen goods" );
        case NPCATT_LEGACY_1:
        case NPCATT_LEGACY_2:
        case NPCATT_LEGACY_3:
        case NPCATT_LEGACY_4:
        case NPCATT_LEGACY_5:
        case NPCATT_LEGACY_6:
            return _( "ERROR!  Legacy Attitude" );
        default:
            break;
    }

    debugmsg( "Invalid attitude: %d", att );
    return _( "Unknown attitude" );
}

//message related stuff

//message related stuff
void npc::add_msg_if_npc( const std::string &msg ) const
{
    add_msg( replace_with_npc_name( msg ) );
}

void npc::add_msg_player_or_npc( const std::string &/*player_msg*/,
                                 const std::string &npc_msg ) const
{
    add_msg_if_player_sees( *this, replace_with_npc_name( npc_msg ) );
}

void npc::add_msg_if_npc( const game_message_params &params, const std::string &msg ) const
{
    add_msg( params, replace_with_npc_name( msg ) );
}

void npc::add_msg_player_or_npc( const game_message_params &params,
                                 const std::string &/*player_msg*/,
                                 const std::string &npc_msg ) const
{
    const map &here = get_map();

    if( get_player_view().sees( here, *this ) ) {
        add_msg( params, replace_with_npc_name( npc_msg ) );
    }
}

void npc::add_msg_player_or_say( const std::string &/*player_msg*/,
                                 const std::string &npc_speech ) const
{
    say( npc_speech );
}

void npc::add_msg_player_or_say( const game_message_params &/*params*/,
                                 const std::string &/*player_msg*/, const std::string &npc_speech ) const
{
    say( npc_speech );
}

void npc::add_new_mission( class mission *miss )
{
    chatbin.add_new_mission( miss );
}

namespace
{
thread_local scoped_npc_home_effects *current_home_effects = nullptr;
thread_local character_id home_effect_test_actor;
thread_local void ( *prepare_home_effect_test_turn )( const npc & ) = nullptr;
}

void set_first_npc_home_effect_turn_for_test( character_id id, void ( *prepare )( const npc & ) )
{
    if( test_mode ) {
        home_effect_test_actor = id;
        prepare_home_effect_test_turn = prepare;
    }
}

scoped_npc_home_effects::scoped_npc_home_effects( const Character &who, std::string key,
        bool capture_fatal, npc_home_body_context *home ) : actor( &who ), causal_key( std::move( key ) ),
    capture_fatal_effect( capture_fatal ), body( home ), previous( current_home_effects )
{
    current_home_effects = this;
}

scoped_npc_home_effects::~scoped_npc_home_effects()
{
    current_home_effects = previous;
}

bool npc_home_effects_active( const Character &who )
{
    return current_home_effects && current_home_effects->actor == &who;
}

npc_home_body_context *npc_home_effect_context( const Character &who )
{
    return npc_home_effects_active( who ) ? current_home_effects->body : nullptr;
}

float npc_home_body_context::estimated_light( const Character &who ) const
{
    return environment.sheltered ? 0.0f : g->natural_light_level( who.pos_abs().z() );
}

bool npc_home_body_effect_supported( const efftype_id &id, bool expedition )
{
    static const std::set<efftype_id> supported = {
        efftype_id( "test_fatalism" ), efftype_id( "test_vitamineff" ), efftype_id( "adrenaline" ),
        efftype_id( "jetinjector" ), efftype_id( "sleep" ), efftype_id( "lack_sleep" ),
        efftype_id( "sleep_deprived" ), efftype_id( "disrupted_sleep" ),
        efftype_id( "drunk" ), efftype_id( "nausea" ), efftype_id( "foodpoison" ),
        efftype_id( "fungus" ), efftype_id( "antifungal" ), efftype_id( "bleed" ),
        efftype_id( "hunger_blank" ), efftype_id( "hunger_engorged" ), efftype_id( "hunger_famished" ),
        efftype_id( "hunger_full" ), efftype_id( "hunger_hungry" ), efftype_id( "hunger_near_starving" ),
        efftype_id( "hunger_satisfied" ), efftype_id( "hunger_starving" ), efftype_id( "hunger_very_hungry" )
    };
    static const std::set<efftype_id> expedition_effects = {
        effect_npc_flee_player, efftype_id( "npc_run_away" ), efftype_id( "narcosis" ),
        efftype_id( "stunned" ), efftype_id( "downed" ), efftype_id( "winded" )
    };
    return supported.count( id ) != 0 || ( expedition && expedition_effects.count( id ) != 0 );
}

bool npc_home_pending_death::has_supported_queued_effects() const
{
    if( queued_additions.empty() && queued_removals.empty() ) {
        return true;
    }
    const bool local = needs_local_effects();
    if( !from_body_interval || ( !local && effect_phase != "body_completed" ) ) {
        return false;
    }
    const auto supported = [local]( const auto &entry ) {
        return entry.eff_id.is_valid() && ( local || ( npc_home_body_effect_supported( entry.eff_id, true ) &&
                                            entry.eff_id != efftype_id( "test_fatalism" ) ) );
    };
    return std::all_of( queued_additions.begin(), queued_additions.end(), supported ) &&
           std::all_of( queued_removals.begin(), queued_removals.end(), supported );
}

void npc::restore_home_effect_queue( const npc_home_pending_death &pending )
{
    const auto prepend = []( auto &queue, const auto &saved ) {
        if( saved.empty() ) {
            return;
        }
        auto newer = std::move( queue );
        queue = {};
        for( const auto &entry : saved ) {
            queue.push( entry );
        }
        while( !newer.empty() ) {
            queue.push( std::move( newer.front() ) );
            newer.pop();
        }
    };
    prepend( scheduled_effects, pending.queued_additions );
    prepend( terminating_effects, pending.queued_removals );
}

bool npc_home_capture_fatal_effect( const Character &who )
{
    return npc_home_effects_active( who ) && current_home_effects->capture_fatal_effect;
}

static void queue_npc_home_world_event( const Character &who,
        bandit_live_world::home_world_event_kind kind, const tripoint_abs_ms &origin )
{
    if( !npc_home_effects_active( who ) ) {
        return;
    }
    auto &capture = *current_home_effects;
    const std::string key = std::to_string( who.getID().get_value() ) + ":" + capture.causal_key +
                            ":" + std::to_string( capture.sequence++ );
    const bool queued = overmap_buffer.global_state.bandit_live_world.enqueue_home_world_event(
                            { key, kind, origin } );
    map &bubble = reality_bubble();
    if( queued && kind == bandit_live_world::home_world_event_kind::fungal_spore &&
        bubble.is_tile_loaded( bubble.get_bub( origin ) ) ) {
        // A neighbor can be local even though the resident is outside the
        // bubble. Service it with the local loader on the next turn.
        g->set_npcs_dirty();
    }
}

void npc_home_queue_fungal_spore( const Character &who, const tripoint_abs_ms &origin )
{
    queue_npc_home_world_event( who, bandit_live_world::home_world_event_kind::fungal_spore, origin );
}

void npc_home_queue_tindalos_rift( const Character &who, const tripoint_abs_ms &origin )
{
    queue_npc_home_world_event( who, bandit_live_world::home_world_event_kind::tindalos_rift, origin );
}

std::optional<npc_home_body_environment> estimate_npc_home_body_environment(
    const bandit_live_world::hostile_site_profile profile, const oter_id &terrain )
{
    if( profile == bandit_live_world::hostile_site_profile::none ) {
        return std::nullopt;
    }
    const bool terrain_known = terrain.is_valid();
    bool sheltered = false;
    if( terrain_known ) {
        const std::string &type = terrain->get_type_id().str();
        const auto starts_with = [&type]( const std::string_view prefix ) {
            return type.compare( 0, prefix.size(), prefix ) == 0;
        };
        sheltered = starts_with( "bandit_camp_" ) || starts_with( "bandit_farm_" ) ||
                    starts_with( "cannibal_camp_" ) || type == "bandit_cabin" ||
                    type == "bandit_cabin_roof";
    }
    // The authenticated camp supplies the assumed bed even on an unusual or
    // unavailable terrain. Unknown terrain is not asserted to be sheltered.
    // A normal bed has comfort 5 and 1 K bedding warmth (rest 0.5).
    return npc_home_body_environment{ 5, 0.5f, sheltered, true, terrain_known };
}

// Compute the body's still-unsettled active interval without changing its
// owner or consuming pause debt.  Both native and offscreen callers can use
// the same calculation before deciding which simulation owns the work.
static time_duration pending_npc_body_interval( const npc &body,
        const live_bandit_body_interval &activation )
{
    const time_duration suspended = activation ? time_duration::from_turns(
                                        activation.suspended_body_turns( body.getID(),
                                                to_turns<int>( body.get_last_updated() -
                                                        calendar::start_of_cataclysm ) ) ) : 0_turns;
    return std::max( 0_turns, calendar::turn - body.get_last_updated() - suspended );
}

void npc::on_unload()
{
    npc_tactics::departed( *this );
    npc_local_combat::reset( *this );
    cancel_llm_give( "give.interrupted_unload" );
    refresh_live_bandit_activation();
    auto activation = live_bandit_body_interval_for( *this );
    if( is_active() ) {
        // game::unload_npcs/map-shift call us before releasing the tracker
        // owner. Inactive physiology service must not consume movement time.
        activation.finish_loaded_interval( *this );
    }
    const auto active_interval = pending_npc_body_interval( *this, activation );
    // Active effects have already run each turn. Finish only the throttled body
    // interval so a later native catch-up cannot replay those active turns.
    if( !is_dead() && active_interval > 0_turns ) {
        const auto finish_body_interval = [&]() {
            update_body( calendar::turn - active_interval, calendar::turn );
            last_updated = calendar::turn;
            if( activation ) {
                activation.settle_body( getID(),
                                         to_turns<int>( last_updated - calendar::start_of_cataclysm ) );
            }
            check_dead_state( &get_map() );
        };
        if( get_map().inbounds( pos_abs() ) ) {
            finish_body_interval();
        } else {
            // Map shifts can precede unloading the old active NPC list.
            tinymap body_map;
            body_map.load( pos_abs_omt(), false );
            swap_map current( *body_map.cast_to_map() );
            finish_body_interval();
            body_map.save();
        }
    }

    // Offscreen travel can re-enter the map before the next local AI update.
    // The last target (especially the avatar) may still exist far from this NPC.
    ai_cache.target.reset();
    ai_cache.danger = 0.0f;
}

void npc::update_bodytemp_and_wetness()
{
    if( needs_food() ) {
        update_bodytemp();
        update_body_wetness( *get_weather().weather_precise );
    }
}

// A throtled version of player::update_body since npc's don't need to-the-turn updates.
void npc::npc_update_body()
{
    // Both local schedulers reach this boundary after the action loop, even
    // when the actor was sleeping or in debt. No part of this interval can
    // subsequently pay for offscreen activity or another pass of effects.
    last_local_turn = calendar::turn;
    if( calendar::once_every( 10_seconds ) ) {
        auto activation = live_bandit_body_interval_for( *this );
        if( activation && !activation.active() ) {
            return;
        }
        if( activation ) {
            const auto interval = pending_npc_body_interval( *this, activation );
            update_body( calendar::turn - interval, calendar::turn );
        } else {
            update_body( last_updated, calendar::turn );
        }
        last_updated = calendar::turn;
        if( activation ) {
            activation.settle_body( getID(),
                                     to_turns<int>( last_updated - calendar::start_of_cataclysm ) );
        }
        update_bodytemp_and_wetness();
        reconcile_schedule();
    }
}

// Keep native and scoped home catch-up on the same interval boundaries.
// Callbacks retain ownership of effect processing and may suspend work.
template<typename Body, typename Bulk, typename Turn, typename Continue>
static bool run_npc_body_interval( time_point cur, time_point end, Body body, Bulk bulk,
                                   Turn turn, Continue keep_going )
{
    for( ; keep_going() && cur < end - 30_minutes; cur += 30_minutes + 1_turns ) {
        if( !body( cur, cur + 30_minutes ) ) {
            return false;
        }
        if( !bulk( cur + 30_minutes, 30_minutes ) ) {
            return false;
        }
    }
    for( ; keep_going() && cur < end - 5_minutes; cur += 5_minutes + 1_turns ) {
        if( !body( cur, cur + 5_minutes ) ) {
            return false;
        }
        if( !bulk( cur + 5_minutes, 5_minutes ) ) {
            return false;
        }
    }
    for( ; keep_going() && cur < end; cur += 1_turns ) {
        if( !body( cur, cur + 1_turns ) ) {
            return false;
        }
        if( !turn( cur ) ) {
            return false;
        }
    }
    return true;
}

static int npc_body_focus_after( int focus, int equilibrium, int minutes )
{
    const double ratio = std::pow( 0.99, minutes );
    return static_cast<int>( ratio * focus + ( 1 - ratio ) * equilibrium );
}

bool npc::catch_up_offscreen_body( const npc_home_body_environment &environment,
                                  units::temperature area_temperature, bool resting_at_home )
{
    const bool lethal_stim = get_stim() > 250 || get_stim() < -200;
    const bool lethal_painkiller = get_painkiller() > 240;
    const bool physiological_death_possible = lethal_stim || lethal_painkiller || needs_food() ||
            has_effect( efftype_id( "adrenaline" ) ) || has_effect( efftype_id( "jetinjector" ) ) ||
            has_effect( efftype_id( "drunk" ) ) || has_effect( efftype_id( "fungus" ) );
    const item_location wielded = get_wielded_item();
    // Native damage can place a newly unwieldable weapon on the ground. The
    // offscreen effect path has no owner for that item transfer yet.
    const bool may_drop_weapon = wielded && can_drop( *wielded ).success();
    const auto supported_effect = [&]( const efftype_id &id ) {
        return npc_home_body_effect_supported( id, !resting_at_home ) &&
               !( may_drop_weapon && id == efftype_id( "fungus" ) ) &&
               !( physiological_death_possible && id == efftype_id( "test_fatalism" ) );
    };
    const auto supported_effects = [&]() {
        const auto current = get_effects();
        return std::all_of( current.begin(), current.end(), [&]( const effect &entry ) {
            return supported_effect( entry.get_id() );
        } );
    };
    const auto supported_queue = [&]( auto queue ) {
        while( !queue.empty() ) {
            if( !supported_effect( queue.front().eff_id ) ) {
                return false;
            }
            queue.pop();
        }
        return true;
    };
    auto activation = live_bandit_body_interval_for( *this );
    const time_duration dt = std::min( pending_npc_body_interval( *this, activation ), 2_days );
    const auto body_parts = get_all_body_parts();
    const bool broken_limb = std::any_of( body_parts.begin(), body_parts.end(),
    [&]( const bodypart_id &part ) {
        return is_limb_broken( part );
    } );
    std::vector<npc_physiological_death_cause> selected_causes;
    npc_home_body_context home{ environment, area_temperature,
                               resting_at_home || in_sleep_state(), &selected_causes };
    home.expedition = !resting_at_home;
    if( ( activation ? !activation.active() : resting_at_home ) || last_updated > calendar::turn ||
        is_dead() || pending_home_death || in_vehicle || broken_limb ||
        ( resting_at_home && ( hp_percentage() < 100 || attitude == NPCATT_FLEE_TEMP ) ) ||
        ( activity && activity.id() != ACT_TRY_SLEEP ) ||
        has_flag( json_character_flag( "SEESLEEP" ) ) || has_trait( trait_id( "CHLOROMORPH" ) ) ||
        has_trait( trait_id( "M_SKIN3" ) ) || has_trait( trait_id( "WATERSLEEP" ) ) ||
        has_trait( trait_id( "UNDINE_SLEEP_WATER" ) ) || has_trait( trait_id( "THRESH_MYCUS" ) ) ||
        ( ( get_stim() < -100 || get_stim() > 100 ) && !lethal_stim ) ||
        ( get_painkiller() > 100 && !lethal_painkiller ) ||
        healing_rate( resting_at_home ? environment.sleeping_rest_quality :
                      rest_quality( &home ) ) < 0.0f ||
        !supported_effects() || !supported_queue( scheduled_effects ) ||
        !supported_queue( terminating_effects ) ) {
        return false;
    }
    const time_point end = calendar::turn;
    const char *causal_prefix = resting_at_home ? "dispatch-home:" : "expedition-body:";
    const scoped_npc_home_effects capture( *this, causal_prefix + std::to_string( to_turn<int>( end ) ),
                                          true, &home );
    const auto save_queues = [&]( npc_home_pending_death &pending ) {
        const auto take_queue = []( auto &queue, auto &saved ) {
            while( !queue.empty() ) {
                saved.push_back( std::move( queue.front() ) );
                queue.pop();
            }
        };
        take_queue( scheduled_effects, pending.queued_additions );
        take_queue( terminating_effects, pending.queued_removals );
    };
    const auto suspend = [&]( const char *phase, time_point applied_until, time_point resume_at ) {
        auto &pending = pending_home_death.emplace();
        pending.position = pos_abs();
        pending.applied_until = applied_until;
        pending.resume_at = std::min( resume_at, end );
        pending.effect_phase = phase;
        save_queues( pending );
        return false;
    };
    const auto settle_partial = [&]() {
        auto &pending = *pending_home_death;
        pending.work_end = end;
        pending.from_body_interval = true;
        last_updated = pending.applied_until;
        // The saved continuation owns the remaining work through this end.
        activation.settle_body( getID(), to_turns<int>( end - calendar::start_of_cataclysm ) );
    };
    const auto finish_body_step = [&]( time_point applied_until, time_point resume_at ) {
        if( selected_causes.empty() && !is_dead() && !home.lethal_fungal_damage ) {
            return true;
        }
        auto &pending = pending_home_death.emplace();
        pending.position = pos_abs();
        pending.applied_until = applied_until;
        pending.resume_at = std::min( resume_at, end );
        if( selected_causes.empty() ) {
            pending.cause = home.lethal_fungal_damage ? "fungal_infection" : "native_body_damage";
        } else {
            pending.cause = npc_physiological_death_id( selected_causes.front() );
            for( auto it = std::next( selected_causes.begin() ); it != selected_causes.end(); ++it ) {
                pending.additional_physiological_causes.emplace_back( npc_physiological_death_id( *it ) );
            }
        }
        pending.effect_phase = "body_completed";
        pending.source = effect_source( get_killer() );
        save_queues( pending );
        return false;
    };
    const bool completed = run_npc_body_interval( end - dt, end,
    [&]( time_point from, time_point to ) {
        home.asleep = resting_at_home || in_sleep_state();
        update_body( from, to, &home );
        return true;
    }, [&]( time_point to, time_duration elapsed ) {
        age_body_effects( elapsed );
        advance_body_focus( to_minutes<int>( elapsed ) );
        return finish_body_step( to, to + 1_turns ) &&
               ( supported_effects() || suspend( "local_effect_queue", to, to + 1_turns ) );
    }, [&]( time_point cur ) {
        const time_point next = cur + 1_turns;
        if( prepare_home_effect_test_turn && home_effect_test_actor == getID() ) {
            const auto prepare = std::exchange( prepare_home_effect_test_turn, nullptr );
            prepare( *this );
        }
        if( !supported_effects() ) {
            return finish_body_step( next, next ) && suspend( "local_effect_turn", next, next );
        }
        process_effects();
        if( pending_home_death ) {
            pending_home_death->applied_until = next;
            return false;
        }
        if( home.deferred_effect_queue ) {
            return finish_body_step( next, next ) && suspend( "local_effect_decay", next, next );
        }
        if( ( cur - calendar::turn_zero ) % 1_minutes == 0_turns ) {
            update_mental_focus();
        }
        return finish_body_step( next, next ) &&
               ( supported_effects() || suspend( "local_effect_queue", next, next ) );
    }, []() {
        return true;
    } );
    if( !completed ) {
        settle_partial();
        return false;
    }
    // A bulk step can end the interval without the native per-turn effect
    // pass. Commit already queued transitions without aging or running new
    // effect turns, since the native queues do not survive a save.
    if( !scheduled_effects.empty() || !terminating_effects.empty() ) {
        apply_queued_effect_transitions();
        if( home.deferred_effect_queue ) {
            suspend( "local_effect_queue", end, end );
            settle_partial();
            return false;
        }
    }
    last_updated = calendar::turn;
    if( activation ) {
        activation.settle_body( getID(),
                                to_turns<int>( last_updated - calendar::start_of_cataclysm ) );
    }
    release_expired_flee_attitude();
    return true;
}

void npc::age_body_effects( time_duration elapsed )
{
    for( auto &elem : *effects ) {
        for( auto &entry : elem.second ) {
            effect &e = entry.second;
            // The final native turns own removal. Preserve permanence and freeze rules.
            if( e.is_permanent() || ( has_flag( json_flag_FREEZE_EFFECTS ) &&
                                      !e.has_flag( json_flag_FREEZE_EFFECTS ) ) ) {
                continue;
            }
            const time_duration left = e.get_duration();
            if( left > 1_turns ) {
                e.set_duration( left < elapsed ? 1_turns : left - elapsed );
            }
        }
    }
}

void npc::advance_body_focus( int minutes )
{
    const int equilibrium = 1000 * focus_equilibrium_sleepiness_cap( calc_focus_equilibrium() );
    focus_pool = npc_body_focus_after( focus_pool, equilibrium, minutes );
}

void npc::advance_native_body_interval( time_point start, time_point end )
{
    run_npc_body_interval( start, end,
    [&]( time_point from, time_point to ) {
        update_body( from, to );
        return true;
    }, [&]( time_point, time_duration elapsed ) {
        age_body_effects( elapsed );
        advance_body_focus( to_minutes<int>( elapsed ) );
        return true;
    }, [&]( time_point cur ) {
        process_effects();
        if( ( cur - calendar::turn_zero ) % 1_minutes == 0_turns ) {
            update_mental_focus();
        }
        return true;
    }, [&]() {
        return !is_dead();
    } );
}

void npc::resume_pending_home_body( const npc_home_pending_death &pending )
{
    if( pending.effect_phase == "local_effect_turn" ) {
        process_effects();
    } else if( pending.effect_phase == "local_effect_decay" ) {
        apply_queued_effect_transitions();
        Creature::process_effects();
    } else if( pending.effect_phase == "local_effect_queue" ) {
        apply_queued_effect_transitions();
    }
    if( pending.effect_phase == "effect_kill" || pending.effect_phase == "local_effect_turn" ||
        pending.effect_phase == "local_effect_decay" ) {
        // This effect turn paused before its focus update.
        const time_point interrupted_turn = pending.applied_until - 1_turns;
        if( ( interrupted_turn - calendar::turn_zero ) % 1_minutes == 0_turns ) {
            update_mental_focus();
        }
    }
    advance_native_body_interval( pending.resume_at.value_or( pending.applied_until ), pending.work_end );
    if( !is_dead() && ( !pending.queued_additions.empty() || !pending.queued_removals.empty() ) ) {
        apply_queued_effect_transitions();
    }
    last_updated = pending.work_end;
    check_dead_state( &get_map() );
    release_expired_flee_attitude();
}

time_duration npc::catch_up_body()
{
    if( pending_home_death ) {
        return 0_turns;
    }
    refresh_live_bandit_activation();
    auto activation = live_bandit_body_interval_for( *this );
    if( activation && !activation.active() ) {
        return 0_turns;
    }
    if( last_updated >= calendar::turn ) {
        return 0_turns;
    }

    const time_duration pending = std::min( pending_npc_body_interval( *this, activation ), 2_days );
    time_point start = calendar::turn - pending;
    if( last_local_turn > start && last_local_turn <= calendar::turn ) {
        // Delayed admission after a save can span both kinds of time. Finish
        // the loaded body's pending work just as on_unload() would have.
        update_body( start, last_local_turn );
        start = last_local_turn;
    }
    add_msg_debug( debugmode::DF_NPC, "on_load() by %s, %d turns", get_name(), to_turns<int>( pending ) );
    advance_native_body_interval( start, calendar::turn );

    // Stamp completion after catch-up. Stamping first makes update_body skip
    // and rewind the first interval, so repeated loads replay needs and injury.
    last_updated = calendar::turn;
    if( activation ) {
        activation.settle_body( getID(),
                                 to_turns<int>( last_updated - calendar::start_of_cataclysm ) );
    }
    check_dead_state( &get_map() );
    release_expired_flee_attitude();
    return pending;
}

void npc::release_expired_flee_attitude()
{
    // The loaded move owner releases this temporary attitude when its native
    // effect expires. Off-bubble bodies need the same expiry consequence.
    if( !is_dead() && attitude == NPCATT_FLEE_TEMP &&
        !has_effect( effect_npc_flee_player ) ) {
        const bool resume_sorting = mission == NPC_MISSION_ACTIVITY &&
                                    previous_attitude == NPCATT_ACTIVITY &&
                                    peek_destination_activity().id() == activity_id( "ACT_MOVE_LOOT" );
        set_attitude( resume_sorting ? NPCATT_ACTIVITY : NPCATT_NULL );
    }
}

void npc::on_load( map *here )
{
    npc_tactics::admitted( *this );
    // Restoring a saved local roster is not an unload. Leave the unfinished
    // body interval for its original ten-second tick, including stamina.
    time_duration dt = 0_turns;
    if( last_local_turn == calendar::turn ) {
        refresh_live_bandit_activation();
    } else {
        dt = catch_up_body();
        // catch_up_body reports all physiology serviced. Only the inactive
        // suffix is eligible for item processing and the activity grant.
        if( last_local_turn > calendar::turn - dt && last_local_turn < calendar::turn ) {
            dt = calendar::turn - last_local_turn;
        }
    }
    const auto activation = live_bandit_body_interval_for( *this );
    if( activation && !activation.active() ) {
        return;
    }

    // Reconcile body temperature and wetness with current weather.
    // The shared catch-up ran update_body() but not update_bodytemp();
    // one recompute at current conditions is enough since temp converges fast.
    update_bodytemp_and_wetness();

    if( dt > 0_turns ) {
        // This ensures food is properly rotten at load
        // Otherwise NPCs try to eat rotten food and fail
        process_items( here );
        // give NPCs that are doing activities a pile of moves
        if( has_destination() || activity ) {
            mod_moves( to_moves<int>( dt ) );
        }
    }
    // restored after the move grant: mission hours mustn't go to the task
    if( task_on_mission && !has_companion_mission() ) {
        activity = task_on_mission->task;
        backlog = task_on_mission->backlog;
        current_activity_id = activity.id();
        task_on_mission.reset();
    }

    // Not necessarily true, but it's not a bad idea to set this
    has_new_items = true;

    // for spawned npcs
    gravity_check( here );
    if( here->has_flag( ter_furn_flag::TFLAG_UNSTABLE, pos_bub( *here ) ) &&
        !here->has_vehicle_floor( pos_bub( *here ) ) ) {
        add_effect( effect_bouldering, 1_turns,  true );
    } else if( has_effect( effect_bouldering ) ) {
        remove_effect( effect_bouldering );
    }
    if( here->veh_at( pos_abs() ).part_with_feature( VPFLAG_BOARDABLE, true ) && !in_vehicle ) {
        here->board_vehicle( pos_bub( *here ), this );
    }
    if( has_effect( effect_riding ) && !mounted_creature ) {
        if( const monster *const mon = get_creature_tracker().creature_at<monster>( pos_abs() ) ) {
            mounted_creature = g->shared_from( *mon );
        } else {
            add_msg_debug( debugmode::DF_NPC,
                           "NPC is meant to be riding, though the mount is not found when %s is loaded",
                           disp_name() );
        }
    }
    if( has_trait( trait_HALLUCINATION ) ) {
        hallucination = true;
    }
    effect_on_conditions::load_existing_character( *this );

    // Old camp assignees used GUARD_ALLY for ordinary camp duties.  An
    // explicit guard order at a camp uses the same mission, but assign_guard
    // records its distinct dialogue topic (also while an activity interrupts
    // the order).  Do not erase that current order on every load.
    const bool explicit_camp_guard = chatbin.first_topic == "TALK_FRIEND_GUARD_CAMP";
    const bool migrate_current =
        mission == NPC_MISSION_GUARD_ALLY && assigned_camp && !explicit_camp_guard;
    const bool migrate_previous =
        previous_mission == NPC_MISSION_GUARD_ALLY && assigned_camp && !explicit_camp_guard;
    // Older patrols could lose ownership while closing a door, then restore the
    // loop as both missions. Only recover a resident on a real patrol tile.
    const bool orphaned_loop = assigned_camp && !camp_patrol_order_active &&
                               mission == NPC_MISSION_GUARD_PATROL && previous_mission == mission &&
                               chatbin.first_topic == "TALK_FRIEND_CAMP_RESIDENT" && guard_pos &&
                               zone_manager::get_manager().has( zone_type_id( "CAMP_PATROL" ), *guard_pos, fac_id );
    if( migrate_current || migrate_previous || orphaned_loop ) {
        if( migrate_current || orphaned_loop ) {
            mission = NPC_MISSION_CAMP_RESIDENT;
        }
        if( migrate_previous || orphaned_loop ) {
            previous_mission = NPC_MISSION_CAMP_RESIDENT;
        }
        guard_pos = std::nullopt;
        clear_ai_guard_pos();
        if( mission != NPC_MISSION_ACTIVITY ) {
            goal = no_goal_point;
            omt_path.clear();
            path.clear();
            chair_pos = std::nullopt;
            wander_pos = std::nullopt;
            clear_destination();
            clear_committed_goal();
            chatbin.first_topic = "TALK_FRIEND_CAMP_RESIDENT";
        }
    }

    reconcile_schedule_on_load();
    shop_restock();
}

bool npc::query_yn( const std::string &msg ) const
{
    add_msg_debug( debugmode::DF_NPC,
                   "%s declines this query_yn because they are an NPC (automatic, always declines).\n %s",
                   disp_name(), msg );
    // NPCs don't like queries - most of them are in the form of "Do you want to get hurt?".
    return false;
}

float npc::speed_rating() const
{
    float ret = get_speed() / 100.0f;
    ret *= 100.0f / run_cost( 100, false );

    return ret;
}

bool npc::dispose_item( item_location &&obj, const std::string & )
{
    stow_item( *obj.get_item() );
    return true;
}

bool npc::can_act_while_asleep() const
{
    return activity.id() == ACT_OPERATION || activity.id() == ACT_MIGRATION_CANCEL;
}

void npc::process_turn()
{
    reconcile_active_operation_sleep();
    const int prior_moves = get_moves();
    Character::process_turn();
    // Sleep normally resets moves during effect processing. Narcosis can
    // outlast it. Let elapsed time pay down debt without banking a burst of
    // actions until sedation ends. Preserve a previously funded balance.
    if( has_effect( effect_narcosis ) && !in_sleep_state() && !can_act_while_asleep() ) {
        set_moves( std::min( get_moves(), std::max( 0, prior_moves ) ) );
    }
    // Effects may select sleep. Preserve actual physiological collapse as well
    // as explicit incapacity; never remove effects while iterating them.
    reconcile_active_operation_sleep();
    if( in_sleep_state() || duty_incapacitated() ) {
        cancel_llm_give( "give.interrupted_incapacity" );
    }

    if( llm_intent::enabled() ) {
        llm_intent_state &state = llm_intent_state_for( *this );
        if( state.active == llm_intent_action::none &&
            state.last_applied_turn != calendar::turn && !state.queue.empty() ) {
            state.active = state.queue.front();
            state.active_turn = calendar::turn;
        }
    }

    if( is_player_ally() && calendar::once_every( 1_hours ) &&
        get_hunger() < 200 && get_thirst() < 100 && op_of_u.trust < 5 ) {
        // Friends who are well fed will like you more
        // 24 checks per day, best case chance at trust 0 is 1 in 48 for +1 trust per 2 days
        float trust_chance = 5 - op_of_u.trust;
        // Penalize for bad impression
        // TODO: Penalize for traits and actions (especially murder, unless NPC is psycho)
        int op_penalty = std::max( 0, op_of_u.anger ) +
                         std::max( 0, -op_of_u.value ) +
                         std::max( 0, op_of_u.fear );
        // Being barely hungry and thirsty, not in pain and not wounded means good care
        int state_penalty = get_hunger() + get_thirst() + ( 100 - hp_percentage() ) + get_pain();
        if( x_in_y( trust_chance, 240 + 10 * op_penalty + state_penalty ) ) {
            op_of_u.trust++;
        }

        // TODO: Similar checks for fear and anger
    }

    // TODO: Add decreasing trust/value/etc. here when player doesn't provide food
    // TODO: Make NPCs leave the player if there's a path out of map and player is sleeping/unseen/etc.
}

bool npc::invoke_item( item_location &used, const tripoint_bub_ms &pt, int )
{
    const auto &use_methods = used->type->use_methods;

    if( use_methods.empty() ) {
        return false;
    } else if( use_methods.size() == 1 ) {
        return Character::invoke_item( used, use_methods.begin()->first, pt );
    }
    return false;
}

bool npc::invoke_item( item_location &used, const std::string &method )
{
    return Character::invoke_item( used, method );
}

bool npc::invoke_item( item_location &used )
{
    return Character::invoke_item( used );
}

std::array<std::pair<std::string, overmap_location_str_id>, npc_need::num_needs> npc::need_data = {
    {
        { "need_none", overmap_location_source_of_anything },
        { "need_ammo", overmap_location_source_of_ammo },
        { "need_weapon", overmap_location_source_of_weapons},
        { "need_gun", overmap_location_source_of_guns },
        { "need_food", overmap_location_source_of_food},
        { "need_drink", overmap_location_source_of_drink },
        { "need_safety", overmap_location_source_of_safety }
    }
};

std::string npc::get_need_str_id( const npc_need &need )
{
    return need_data[static_cast<size_t>( need )].first;
}

overmap_location_str_id npc::get_location_for( const npc_need &need )
{
    return need_data[static_cast<size_t>( need )].second;
}

std::ostream &operator<< ( std::ostream &os, const npc_need &need )
{
    return os << npc::get_need_str_id( need );
}

bool npc::will_accept_from_player( const item &it ) const
{
    if( is_hallucination() ) {
        return false;
    }

    if( is_minion() || get_player_character().has_trait( trait_DEBUG_MIND_CONTROL ) ||
        it.has_flag( flag_NPC_SAFE ) ) {
        return true;
    }

    if( !it.type->use_methods.empty() ) {
        return false;
    }

    if( it.is_comestible() ) {
        if( it.get_comestible_fun() < 0 || it.poison > 0 ) {
            return false;
        }
    }

    return true;
}

const pathfinding_settings &npc::get_pathfinding_settings() const
{
    return get_pathfinding_settings( false );
}

const pathfinding_settings &npc::get_pathfinding_settings( bool no_bashing ) const
{
    path_settings->bash_strength = !no_bashing ? smash_ability() : std::map<damage_type_id, int>();
    if( has_trait( trait_NO_BASH ) ) {
        path_settings->bash_strength = {};
    }
    // TODO: Extract climb skill
    const int climb = std::min( 20, get_dex() );
    if( climb > 1 ) {
        // Success is !one_in(dex), so 0%, 50%, 66%, 75%...
        // Penalty for failure chance is 1/success = 1/(1-failure) = 1/(1-(1/dex)) = dex/(dex-1)
        path_settings->climb_cost = ( 10 - climb / 5.0f ) * climb / ( climb - 1 );
    } else {
        // Climbing at this dexterity will always fail
        path_settings->climb_cost = 0;
    }

    return *path_settings;
}

std::function<bool( const tripoint_bub_ms & )> npc::get_path_avoid() const
{
    return get_path_avoid( {} );
}

std::function<bool( const tripoint_bub_ms & )> npc::get_path_avoid(
    const path_avoid_diagnostic &diagnostic ) const
{
    return [this, diagnostic]( const tripoint_bub_ms & p ) {
        const Creature *const occupant = get_creature_tracker().creature_at( p );
        const auto reject = [&]( const std::string_view reason, const Creature *blocked_by = nullptr ) {
            if( diagnostic ) {
                diagnostic( p, reason, blocked_by );
            }
            return true;
        };
        if( occupant != nullptr ) {
            return reject( "occupied", occupant );
        }
        map &here = get_map();
        if( rules.has_flag( ally_rule::avoid_doors ) && here.open_door( *this, p, true, true ) ) {
            return reject( "avoid_doors" );
        }
        if( rules.has_flag( ally_rule::avoid_locks ) &&
            doors::can_unlock_door( here, *this, p ) ) {
            return reject( "avoid_locks" );
        }
        if( here.is_open_air( p ) ) {
            return reject( "open_air" );
        }
        if( rules.has_flag( ally_rule::hold_the_line ) &&
            rl_dist( p, get_avatar().pos_bub() ) == 1 &&
            ( here.close_door( p, true, true ) ||
              ( here.move_cost( p ) > 2  &&
                // Ignore if target location is on same vehicle as the avatar occupies
                !( here.veh_at( p ).has_value() && here.veh_at( get_avatar().pos_abs() ) &&
                   here.veh_at( p ).value().vehicle().pos_abs() == here.veh_at(
                       get_avatar().pos_abs() ).value().vehicle().pos_abs() ) ) ) ) {
            return reject( "hold_the_line" );
        }
        if( sees_dangerous_field( p ) ) {
            return reject( "dangerous_field" );
        }
        return false;
    };
}

bool npc::path_avoids( const tripoint_bub_ms &p, const bool ignore_creatures ) const
{
    if( !ignore_creatures && get_creature_tracker().creature_at( p ) ) {
        return true;
    }
    map &here = get_map();
    if( rules.has_flag( ally_rule::avoid_doors ) && here.open_door( *this, p, true, true ) ) {
        return true;
    }
    if( rules.has_flag( ally_rule::avoid_locks ) &&
        doors::can_unlock_door( here, *this, p ) ) {
        return true;
    }
    if( here.is_open_air( p ) ) {
        return true;
    }
    if( rules.has_flag( ally_rule::hold_the_line ) &&
        rl_dist( p, get_avatar().pos_bub() ) == 1 &&
        ( here.close_door( p, true, true ) ||
          ( here.move_cost( p ) > 2  &&
            // Ignore if target location is on same vehicle as the avatar occupies
            !( here.veh_at( p ).has_value() && here.veh_at( get_avatar().pos_abs() ) &&
               here.veh_at( p ).value().vehicle().pos_abs() == here.veh_at(
                   get_avatar().pos_abs() ).value().vehicle().pos_abs() ) ) ) ) {
        return true;
    }
    if( sees_dangerous_field( p ) ) {
        return true;
    }
    // pathfinder prices bashing itself. guarding only movement functions would
    // repath into the same wall every turn.
    if( craft_reservation::bashing_would_break_reservation( here, *this, p ) ) {
        return true;
    }
    return false;
}

mfaction_id npc::get_monster_faction() const
{
    if( my_fac ) {
        if( my_fac->mon_faction.is_valid() ) {
            return my_fac->mon_faction;
        }
    }

    // legacy checks
    if( is_player_ally() ) {
        return monfaction_player.id();
    }

    if( has_trait( trait_BEE ) ) {
        return monfaction_bee.id();
    }

    return monfaction_human.id();
}

std::vector<std::string> npc::extended_description() const
{
    const map &here = get_map();

    std::vector<std::string> tmp = Character::extended_description();

    tmp.emplace_back( "--" );

    Character &player_character = get_player_character();
    Attitude att = attitude_to( player_character );
    const std::pair<translation, nc_color> res = Creature::get_attitude_ui_data( att );
    tmp.emplace_back( string_format( "%s; %s", colorize( res.first, res.second ),
                                     colorize( get_current_status(), symbol_color() ) ) );

    tmp.emplace_back( sees( here, player_character ) ? colorize( _( "Aware of your presence" ),
                      c_yellow ) :
                      colorize( _( "Unaware of you" ), c_green ) );

    if( hit_by_player ) {
        tmp.emplace_back( "--" );
        tmp.emplace_back( _( "Is still innocent and killing them will be considered murder." ) );
        // TODO: "But you don't care because you're an edgy psycho"
    }

    std::vector<std::string> ret;
    ret.reserve( tmp.size() );
    for( const std::string &s : tmp ) {
        ret.emplace_back( replace_colors( s ) );
    }

    return ret;
}

std::string npc::get_epilogue() const
{
    return SNIPPET.random_from_category(
               male ? "epilogue_npc_male" : "epilogue_npc_female"
           ).value_or( translation() ).translated();
}

void npc::set_companion_mission( npc &p, const mission_id &miss_id )
{
    const tripoint_abs_omt omt_pos = p.pos_abs_omt();
    set_companion_mission( omt_pos, p.companion_mission_role_id, miss_id );
}

std::pair<std::string, nc_color> npc::hp_description() const
{
    int cur_hp = hp_percentage();
    std::string damage_info;
    std::string pronoun;
    if( male ) {
        pronoun = _( "He " );
    } else {
        pronoun = _( "She " );
    }
    nc_color col;
    if( cur_hp == 100 ) {
        damage_info = pronoun + _( "is uninjured." );
        col = c_green;
    } else if( cur_hp >= 80 ) {
        damage_info = pronoun + _( "is lightly injured." );
        col = c_light_green;
    } else if( cur_hp >= 60 ) {
        damage_info = pronoun + _( "is moderately injured." );
        col = c_yellow;
    } else if( cur_hp >= 30 ) {
        damage_info = pronoun + _( "is heavily injured." );
        col = c_yellow;
    } else if( cur_hp >= 10 ) {
        damage_info = pronoun + _( "is severely injured." );
        col = c_light_red;
    } else {
        damage_info = pronoun + _( "is nearly dead!" );
        col = c_red;
    }
    return std::make_pair( damage_info, col );
}
void npc::set_companion_mission( const tripoint_abs_omt &omt_pos, const std::string &role_id,
                                 const mission_id &miss_id )
{
    put_task_aside_for_mission();
    comp_mission.position = omt_pos;
    comp_mission.miss_id = miss_id;
    comp_mission.role_id = role_id;
}

void npc::set_companion_mission( const tripoint_abs_omt &omt_pos, const std::string &role_id,
                                 const mission_id &miss_id, const tripoint_abs_omt &destination )
{
    put_task_aside_for_mission();
    comp_mission.position = omt_pos;
    comp_mission.miss_id = miss_id;
    comp_mission.role_id = role_id;
    comp_mission.destination = destination;
}

void npc::put_task_aside_for_mission()
{
    job.last_attempt.clear();
    if( task_on_mission ) {
        return;
    }
    if( is_self_care_activity() ) {
        // self-care activity isn't kept for after the mission; the task it interrupted is
        activity.canceled( *this );
        activity = player_activity();
        if( !backlog.empty() ) {
            activity = backlog.front();
            backlog.pop_front();
        }
    }
    // the walk to the task is planned again when the task resumes
    const player_activity pending = activity ? activity : get_destination_activity();
    clear_destination();
    if( !pending && backlog.empty() ) {
        return;
    }
    // moved, not cancelled: cancel would end a craft the NPC goes back to
    task_on_mission = npc_suspended_task{ pending, backlog };
    activity = player_activity();
    backlog.clear();
}

void npc::reset_companion_mission()
{
    comp_mission.position = tripoint_abs_omt::invalid;
    reset_miss_id( comp_mission.miss_id );
    comp_mission.role_id.clear();
    if( comp_mission.destination ) {
        comp_mission.destination = std::nullopt;
    }
}

std::optional<tripoint_abs_omt> npc::get_mission_destination() const
{
    if( comp_mission.destination ) {
        return comp_mission.destination;
    } else {
        return std::nullopt;
    }
}

bool npc::has_companion_mission() const
{
    return comp_mission.miss_id.id != No_Mission;
}

npc_companion_mission npc::get_companion_mission() const
{
    return comp_mission;
}

attitude_group npc::get_attitude_group( npc_attitude att ) const
{
    switch( att ) {
        case NPCATT_MUG:
        case NPCATT_WAIT_FOR_LEAVE:
        case NPCATT_KILL:
            return attitude_group::hostile;
        case NPCATT_FLEE:
        case NPCATT_FLEE_TEMP:
            return attitude_group::fearful;
        case NPCATT_FOLLOW:
        case NPCATT_ACTIVITY:
        case NPCATT_LEAD:
            return attitude_group::friendly;
        default:
            break;
    }
    return attitude_group::neutral;
}

void npc::set_unique_id( const std::string &id )
{
    if( !unique_id.empty() ) {
        debugmsg( "Tried to set unique_id of npc with one already of value: ", unique_id );
    } else {
        unique_id = id;
        g->update_unique_npc_location( id, project_to<coords::om>( pos_abs().xy() ) );
    }
}

std::string npc::get_unique_id() const
{
    return unique_id;
}

void npc::set_mission( npc_mission new_mission )
{
    if( new_mission != mission ) {
        npc_local_combat::reset( *this );
        if( mission == NPC_MISSION_TRAVELLING ) {
            remove_value( weapon_trip_goal );
        }
        if( new_mission == NPC_MISSION_TRAVELLING ) {
            job.last_attempt.clear();
        }
        previous_mission = mission;
        mission = new_mission;
    }
    if( mission == NPC_MISSION_ACTIVITY ) {
        current_activity_id = activity.id();
    }
}

bool npc::set_camp_patrol_order( const tripoint_abs_ms &target,
                                 const npc_mission patrol_mission )
{
    if( patrol_mission != NPC_MISSION_GUARD &&
        patrol_mission != NPC_MISSION_GUARD_PATROL ) {
        return false;
    }
    if( camp_patrol_order_active && !is_camp_patrol_duty( *this ) ) {
        clear_camp_patrol_order();
    }
    if( !camp_patrol_order_active && mission != NPC_MISSION_CAMP_RESIDENT ) {
        return false;
    }
    if( get_guard_post() != target ) {
        path.clear();
    }
    set_guard_pos( target );
    if( mission == NPC_MISSION_ACTIVITY ) {
        // Refresh the order to resume, without interrupting the door close.
        previous_mission = patrol_mission;
    } else {
        set_mission( patrol_mission );
    }
    camp_patrol_order_active = true;
    return true;
}

void npc::clear_camp_patrol_order()
{
    if( !camp_patrol_order_active ) {
        return;
    }
    camp_patrol_order_active = false;
    const bool interrupted = mission == NPC_MISSION_ACTIVITY &&
                             ( previous_mission == NPC_MISSION_GUARD || previous_mission == NPC_MISSION_GUARD_PATROL );
    if( !interrupted && mission != NPC_MISSION_GUARD && mission != NPC_MISSION_GUARD_PATROL ) {
        return;
    }
    guard_pos = std::nullopt;
    clear_ai_guard_pos();
    const npc_mission after_patrol = assigned_camp ? NPC_MISSION_CAMP_RESIDENT : NPC_MISSION_NULL;
    if( interrupted ) {
        // The activity still owns its path. Never resume an expired guard post.
        previous_mission = after_patrol;
    } else {
        path.clear();
        set_mission( after_patrol );
    }
}

bool npc::has_camp_patrol_order() const
{
    return camp_patrol_order_active;
}

bool npc::camp_patrol_owns_sound_rule() const
{
    if( !camp_patrol_order_active || !assigned_camp ||
        ( mission != NPC_MISSION_GUARD && mission != NPC_MISSION_GUARD_PATROL ) ||
        job.get_priority_of_job( activity_id( "ACT_CAMP_PATROL" ) ) <= 0 ) {
        return false;
    }
    const auto camp = overmap_buffer.find_camp( assigned_camp->xy() );
    return camp && *camp &&
           ( *camp )->get_current_patrol_runtime( getID(), calendar::turn ).has_value() &&
           camp_patrol_order_active;
}

bool npc::effective_follower_rule( const ally_rule rule ) const
{
    if( rule == ally_rule::ignore_noise && camp_patrol_owns_sound_rule() ) {
        return false;
    }
    return rules.has_flag( rule );
}

bool npc::has_activity() const
{
    return mission == NPC_MISSION_ACTIVITY && attitude == NPCATT_ACTIVITY;
}

npc_attitude npc::get_attitude() const
{
    return attitude;
}

void npc::set_attitude( npc_attitude new_attitude )
{
    if( new_attitude == NPCATT_KILL && is_guarding() ) {
        // The guard post belongs to the old duty. Let native combat choose movement.
        camp_patrol_order_active = false;
        guard_pos.reset();
        clear_ai_guard_pos();
        goal = no_goal_point;
        omt_path.clear();
        path.clear();
        set_mission( NPC_MISSION_NULL );
    }
    const map &here = get_map();

    if( new_attitude == attitude ) {
        return;
    }
    npc_local_combat::reset( *this );
    previous_attitude = attitude;
    if( new_attitude == NPCATT_FLEE ) {
        new_attitude = NPCATT_FLEE_TEMP;
    }
    if( new_attitude == NPCATT_FLEE_TEMP && !has_effect( effect_npc_flee_player ) ) {
        add_effect( effect_npc_flee_player, 24_hours );
    }

    add_msg_debug( debugmode::DF_NPC, "%s changes attitude from %s to %s",
                   get_name(), npc_attitude_id( attitude ), npc_attitude_id( new_attitude ) );
    attitude_group new_group = get_attitude_group( new_attitude );
    attitude_group old_group = get_attitude_group( attitude );
    if( new_group == attitude_group::fearful && old_group != attitude_group::fearful ) {
        // An approach/job path is not an escape path. Preserve the order for
        // later replanning, but let native flight choose its first safe step.
        path.clear();
    }
    if( new_group != old_group && !is_fake() && get_player_view().sees( here, *this ) ) {
        switch( new_group ) {
            case attitude_group::hostile:
                add_msg_if_npc( m_bad, _( "<npcname> gets angry!" ) );
                break;
            case attitude_group::fearful:
                add_msg_if_npc( m_warning, _( "<npcname> gets scared!" ) );
                break;
            default:
                if( old_group == attitude_group::hostile ) {
                    add_msg_if_npc( m_good, _( "<npcname> calms down." ) );
                } else if( old_group == attitude_group::fearful ) {
                    add_msg_if_npc( _( "<npcname> is no longer afraid." ) );
                }
                break;
        }
    }
    attitude = new_attitude;
}

bool npc::theft_witness_compare( const npc *lhs, const npc *rhs )
{
    const auto class_score = []( const npc * const guy ) {
        // Apparently a guard?
        if( guy->myclass == NC_BOUNTY_HUNTER ) {
            return 0;
            // If the guard? doesn't notice, the shopkeep will complain
            // Because they're probably the person who you have to talk to
            // and so will ensure the theft is noticed
        } else if( guy->mission == NPC_MISSION_SHOPKEEP ) {
            return 1;
            // Patrolling NPCs more likely to notice/be guards?
        } else if( guy->mission == NPC_MISSION_GUARD_PATROL ) {
            return 2;
        }
        return 3;
    };
    return class_score( lhs ) < class_score( rhs );
}

npc_follower_rules::npc_follower_rules()
{
    engagement = combat_engagement::CLOSE;
    aim = aim_rule::WHEN_CONVENIENT;
    overrides = ally_rule::DEFAULT;
    override_enable = ally_rule::DEFAULT;

    set_flag( ally_rule::use_guns );
    clear_flag( ally_rule::use_grenades );
    set_flag( ally_rule::use_silent );
    set_flag( ally_rule::avoid_friendly_fire );

    clear_flag( ally_rule::allow_pick_up );
    clear_flag( ally_rule::allow_bash );
    set_flag( ally_rule::allow_sleep );
    set_flag( ally_rule::allow_complain );
    set_flag( ally_rule::allow_pulp );
    set_flag( ally_rule::close_doors );
    set_flag( ally_rule::follow_close );
    clear_flag( ally_rule::avoid_doors );
    clear_flag( ally_rule::hold_the_line );
    set_flag( ally_rule::ignore_noise );
    clear_flag( ally_rule::forbid_engage );
    clear_flag( ally_rule::follow_distance_2 );
}

bool npc_follower_rules::has_flag( ally_rule test, bool check_override ) const
{
    if( check_override && ( static_cast<int>( test ) & static_cast<int>( override_enable ) ) ) {
        // if the override is set and false, return false
        if( static_cast<int>( test ) & ~static_cast<int>( overrides ) ) {
            return false;
            // if the override is set and true, return true
        } else if( static_cast<int>( test ) & static_cast<int>( overrides ) ) {
            return true;
        }
    }
    return static_cast<int>( test ) & static_cast<int>( flags );
}

void npc_follower_rules::set_flag( ally_rule setit )
{
    flags = static_cast<ally_rule>( static_cast<int>( flags ) | static_cast<int>( setit ) );
}

void npc_follower_rules::clear_flag( ally_rule clearit )
{
    flags = static_cast<ally_rule>( static_cast<int>( flags ) & ~static_cast<int>( clearit ) );
}

void npc_follower_rules::toggle_flag( ally_rule toggle )
{
    if( has_flag( toggle ) ) {
        clear_flag( toggle );
    } else {
        set_flag( toggle );
    }
}

void npc_follower_rules::set_specific_override_state( ally_rule rule, bool state )
{
    if( state ) {
        set_override( rule );
    } else {
        clear_override( rule );
    }
    enable_override( rule );
}

void npc_follower_rules::toggle_specific_override_state( ally_rule rule, bool state )
{
    if( has_override_enable( rule ) && has_override( rule ) == state ) {
        clear_override( rule );
        disable_override( rule );
    } else {
        set_specific_override_state( rule, state );
    }
}

bool npc_follower_rules::has_override_enable( ally_rule test ) const
{
    return static_cast<int>( test ) & static_cast<int>( override_enable );
}

void npc_follower_rules::enable_override( ally_rule setit )
{
    override_enable = static_cast<ally_rule>( static_cast<int>( override_enable ) |
                      static_cast<int>( setit ) );
}

void npc_follower_rules::disable_override( ally_rule clearit )
{
    override_enable = static_cast<ally_rule>( static_cast<int>( override_enable ) &
                      ~static_cast<int>( clearit ) );
}

bool npc_follower_rules::has_override( ally_rule test ) const
{
    return static_cast<int>( test ) & static_cast<int>( overrides );
}

void npc_follower_rules::set_override( ally_rule setit )
{
    overrides = static_cast<ally_rule>( static_cast<int>( overrides ) | static_cast<int>( setit ) );
}

void npc_follower_rules::clear_override( ally_rule clearit )
{
    overrides = static_cast<ally_rule>( static_cast<int>( overrides ) &
                                        ~static_cast<int>( clearit ) );
}

void npc_follower_rules::set_danger_overrides()
{
    overrides = ally_rule::DEFAULT;
    override_enable = ally_rule::DEFAULT;
    set_override( ally_rule::follow_close );
    set_override( ally_rule::avoid_doors );
    set_override( ally_rule::hold_the_line );
    enable_override( ally_rule::follow_close );
    enable_override( ally_rule::allow_sleep );
    enable_override( ally_rule::close_doors );
    enable_override( ally_rule::avoid_doors );
    enable_override( ally_rule::hold_the_line );
}

void npc_follower_rules::clear_overrides()
{
    overrides = ally_rule::DEFAULT;
    override_enable = ally_rule::DEFAULT;
}

void npc_follower_rules::clear_flags()
{
    flags = ally_rule::DEFAULT;
}

int npc::get_thirst() const
{
    return Character::get_thirst() - units::to_milliliter<int>( stomach.get_water() ) / 5;
}

std::string npc::describe_mission() const
{
    switch( mission ) {
        case NPC_MISSION_SHELTER:
            return string_format( _( "I'm holing up here for safety.  Long term, %s" ),
                                  myclass.obj().get_job_description() );
        case NPC_MISSION_SHOPKEEP:
            return _( "I run the shop here." );
        case NPC_MISSION_GUARD:
        case NPC_MISSION_GUARD_ALLY:
        case NPC_MISSION_GUARD_PATROL:
            return string_format( _( "Currently, I'm guarding this location.  Overall, %s" ),
                                  myclass.obj().get_job_description() );
        case NPC_MISSION_ACTIVITY:
            return string_format( _( "Right now, I'm <current_activity>.  In general, %s" ),
                                  myclass.obj().get_job_description() );
        case NPC_MISSION_CAMP_RESIDENT:
            return string_format( _( "I'm working at the camp.  Overall, %s" ),
                                  myclass.obj().get_job_description() );
        case NPC_MISSION_TRAVELLING:
        case NPC_MISSION_NULL:
            return myclass.obj().get_job_description();
        default:
            debugmsg( "ERROR: Someone forgot to code an npc_mission text for mission: %d.",
                      static_cast<int>( mission ) );
            return "";
    } // switch (mission)
}

std::string npc::display_name() const
{
    const std::string profession = disp_profession();
    if( profession.empty() ) {
        return get_name();
    }
    return string_format( _( "%1$s, %2$s" ), get_name(), profession );
}

std::string npc::name_and_activity() const
{
    if( current_activity_id ) {
        //~ %1$s - npc name, %2$s - npc current activity name.
        return string_format( _( "%1$s (%2$s)" ), disp_name(), get_current_activity() );
    } else {
        return disp_name();
    }
}

std::string npc::name_and_maybe_activity() const
{
    return name_and_activity();
}

std::string npc::get_current_activity() const
{
    if( current_activity_id ) {
        return current_activity_id.obj().verb().translated();
    } else {
        return _( "nothing" );
    }
}

#if defined(TILES)
static void pick_random_portrait( npc *guy )
{
    std::unordered_set<std::string> all = portrait_tilecontext->get_all_portrait_tile_ids( guy->male );
    guy->portrait_filename = character_portrait_id( random_entry( all ) );
}

void npc::ensure_portrait_valid()
{
    if( !portrait_filename.is_valid() ) {
        DebugLog( D_INFO, DC_ALL ) << disp_name() << " invalid portrait " << portrait_filename.c_str();
        if( idz.is_valid() && idz->unique_portrait_filename.is_valid() ) {
            portrait_filename = idz->unique_portrait_filename;
        } else {
            pick_random_portrait( this );
        }
    }
}
#else
void npc::ensure_portrait_valid()
{
    // Dummied out function for the compiler's sake.
}
#endif

std::string npc::get_current_status() const
{
    npc_attitude att = get_attitude();

    // Attempt to be specific about a follower's current activity.
    if( att == NPCATT_FOLLOW || att == NPCATT_WAIT || att == NPCATT_ACTIVITY || att == NPCATT_NULL ) {
        if( current_target() != nullptr ) {
            return _( "In Combat!" );
        } else if( has_effect( effect_lying_down ) && !has_effect( effect_sleep ) ) {
            return _( "Trying to sleep" );
        } else if( in_sleep_state() ) {
            return _( "Sleeping" );
        } else if( att == NPCATT_ACTIVITY && current_activity_id ) {
            return get_current_activity();
        } else if( is_travelling() ) {
            return _( "Travelling" );
        } else if( is_shopkeeper() ) {
            return _( "Trading" );
        } else if( is_patrolling() ) {
            return _( "Patrolling" );
        } else if( is_guarding() && is_player_ally() ) {
            return _( "Guarding" );
        } else if( mission == NPC_MISSION_CAMP_RESIDENT ) {
            return _( "At camp" );
        }
    }
    // This covers healing and most states for non-follower NPCs.
    return npc_attitude_name( att );
}

void npc::update_missions_target( character_id old_character, character_id new_character )
{
    for( ::mission *&temp : chatbin.missions_assigned ) {
        if( temp->get_assigned_player_id() == old_character ||
            temp->get_assigned_player_id() == character_id( - 1 ) ) {
            temp->set_assigned_player_id( new_character );
        }
    }
}

const dialogue_chatbin_snippets &npc::chat_snippets() const
{
    if( idz.is_null() ) {
        static dialogue_chatbin_snippets dummy;
        return dummy;
    }
    return idz->snippets;
}

std::unique_ptr<talker> get_talker_for( npc &guy )
{
    return std::make_unique<talker_npc>( &guy );
}
std::unique_ptr<talker> get_talker_for( npc *guy )
{
    return std::make_unique<talker_npc>( guy );
}
