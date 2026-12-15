#pragma once
#ifndef CATA_SRC_BASECAMP_H
#define CATA_SRC_BASECAMP_H

#include <array>
#include <cstddef>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "calendar.h"
#include "camp_radio.h"
#include "character_id.h"
#include "coordinates.h"
#include "craft_command.h"
#include "game_constants.h"
#include "item_components.h"
#include "item_location.h"
#include "map.h"
#include "mapgendata.h"
#include "memory_fast.h"
#include "mission_companion.h"
#include "point.h"
#include "requirements.h"
#include "temp_crafting_inventory.h"
#include "translation.h"
#include "type_id.h"
#include "units_fwd.h"
#include "value_ptr.h"

class Character;
class JsonObject;
class JsonOut;
class basecamp;
class basecamp_action_components;
class character_id;
class faction;
class inventory_filter_preset;
class item;
class npc;
class overmap;
class recipe;
enum class farm_ops;
struct MonsterGroupResult;
struct camp_food_portion;
struct nutrients;

// what becomes of a camp meal a worker does not eat
enum class camp_meal : int {
    // eaten now; an uneaten share goes back to the larder
    personal,
    // paid for a mission; spent whether eaten or not
    mission_cost
};

const int work_day_hours = 10;
const int work_day_rest_hours = 8;
const int work_day_idle_hours = 6;

struct expansion_data {
    std::string type;
    std::vector<itype_id> available_pseudo_items;
    std::map<std::string, int> provides;
    std::map<std::string, int> in_progress;
    tripoint_abs_omt pos;
    // legacy camp level, replaced by provides map and set to -1
    int cur_level = 0;
};

using npc_ptr = shared_ptr_fast<npc>;
using comp_list = std::vector<npc_ptr>;

namespace base_camps
{

enum tab_mode : int {
    TAB_MAIN,
    TAB_N,
    TAB_NE,
    TAB_E,
    TAB_SE,
    TAB_S,
    TAB_SW,
    TAB_W,
    TAB_NW
};

struct direction_data {
    // used for composing mission ids
    std::string id;
    // tab order
    tab_mode tab_order;
    // such as [B], [NW], etc
    translation bracket_abbr;
    // MAIN, [NW], etc
    translation tab_title;
};

// base_dir and the eight directional points
extern const std::map<point_rel_omt, direction_data> all_directions;

point_rel_omt direction_from_id( const std::string &id );

constexpr point_rel_omt base_dir;
const std::string prefix = "faction_base_";
const std::string id = "FACTION_CAMP";
const int prefix_len = 13;
std::string faction_encode_short( const std::string &type );
std::string faction_encode_abs( const expansion_data &e, int number );
std::string faction_decode( std::string_view full_type );
time_duration to_workdays( const time_duration &work_time );
int max_upgrade_by_type( const std::string &type );
} // namespace base_camps

// camp resource structures
struct basecamp_resource {
    itype_id fake_id;
    itype_id ammo_id;
    int available = 0;
    int consumed = 0;
};

struct basecamp_fuel {
    itype_id ammo_id;
    int available = 0;
};

struct basecamp_upgrade {
    std::string bldg;
    mapgen_arguments args;
    translation name;
    bool avail = false;
    bool in_progress = false;
};

struct expansion_salt_water_pipe_segment {
    tripoint_abs_omt point;
    bool started;
    bool finished;
};

struct expansion_salt_water_pipe {
    point_rel_omt expansion;
    point_rel_omt connection_direction;
    std::vector<expansion_salt_water_pipe_segment> segments;
};

struct camp_llm_note {
    std::string kind;
    std::string text;
    time_point created_turn = calendar::turn_zero;
};

struct camp_llm_request {
    int request_id = 0;
    std::string request_kind = "craft_request";
    std::string source_utterance;
    std::string requested_item_query;
    int requested_count = 0;
    recipe_id chosen_recipe_id;
    std::string chosen_recipe_name;
    std::string status = "heard";
    std::string approval_state = "not_needed";
    // Independent of the live job, which is cleared on receipt or recall.
    std::optional<mission_id> requested_mission;
    mission_id active_mission_id;
    character_id preferred_worker_npc_id;
    std::string preferred_worker_name;
    character_id heard_by_npc_id;
    character_id assigned_worker_npc_id;
    std::string assigned_worker_name;
    time_point created_turn = calendar::turn_zero;
    time_point updated_turn = calendar::turn_zero;
    time_point eta_turn = calendar::turn_zero;
    std::vector<std::string> blockers;
    std::vector<camp_llm_note> notes;
};

enum class camp_locker_slot : int {
    underwear,
    socks,
    gloves,
    shoes,
    pants,
    shirt,
    vest,
    body_armor,
    helmet,
    glasses,
    mask,
    belt,
    holster,
    bag,
    melee_weapon,
    ranged_weapon,
    num_slots,
};

struct camp_locker_policy {
    std::array<bool, static_cast<size_t>( camp_locker_slot::num_slots )>
    enabled_slots{};
    bool prefer_bulletproof = false;

    camp_locker_policy();
    bool is_enabled( camp_locker_slot slot ) const;
    void set_enabled( camp_locker_slot slot, bool enabled );
    bool prefers_bulletproof() const;
    void set_prefers_bulletproof( bool enabled );
    int enabled_count() const;
};

std::vector<camp_locker_slot> all_camp_locker_slots();
std::string camp_locker_slot_id( camp_locker_slot slot );
translation camp_locker_slot_name( camp_locker_slot slot );
std::optional<camp_locker_slot> camp_locker_slot_from_id( std::string_view id );

struct camp_locker_reservation {
    character_id worker_id;
    camp_locker_slot slot = camp_locker_slot::underwear;
    tripoint_abs_ms tile{};
    itype_id item_type;
    time_point expires = calendar::turn_zero;
};

using camp_locker_candidate_map =
    std::map<camp_locker_slot, std::vector<const item *>>;

struct camp_locker_service_metrics {
    int zone_item_collection_calls = 0;
    int zone_tile_visits = 0;
    int zone_top_level_items_seen = 0;
    int zone_reserved_items_skipped = 0;
    int zone_items_returned = 0;
    int candidate_item_checks = 0;
    int candidate_items_accepted = 0;
    int compatible_magazine_item_checks = 0;
    int compatible_ammo_item_checks = 0;
};

struct camp_locker_service_probe {
    camp_locker_service_metrics metrics;
    bool applied_changes = false;
    int locker_tile_count = 0;
    int current_item_count = 0;
    int worker_item_count = 0;
    int locker_item_count = 0;
    int candidate_item_count = 0;
    int changed_slot_count = 0;
    int cleanup_item_count = 0;
    int magazines_to_take = 0;
    int magazines_to_reload = 0;
    int medical_supplies_to_take = 0;
};

struct camp_locker_downtime_probe {
    bool reference_service_recollection = false;
    int collections = 0;
    int signatures = 0;
    int cooldown_skips = 0;
    int services = 0;
    int post_service_collections = 0;
    int service_initial_collections = 0;
    int service_initial_reuses = 0;
};

struct camp_locker_preparation;

std::string render_camp_locker_service_probe(
    const camp_locker_service_probe &probe );

using camp_patrol_cluster = std::vector<tripoint_abs_ms>;

enum class camp_patrol_shift : int {
    day = 0,
    night,
};

struct camp_patrol_worker {
    character_id worker_id;
    int priority = 0;
    int duty_percent = 100;
};

struct camp_patrol_guard_plan {
    character_id worker_id;
    std::vector<size_t> cluster_indices;
    int duty_percent = 100;
    size_t duty_slot = 0;
    size_t duty_slots = 1;
};

struct camp_patrol_cluster_plan {
    camp_patrol_cluster tiles;
    std::vector<character_id> assigned_guards;
};

struct camp_patrol_shift_plan {
    camp_patrol_shift shift = camp_patrol_shift::day;
    std::vector<character_id> roster;
    std::vector<camp_patrol_worker> roster_workers;
    std::vector<camp_patrol_guard_plan> active_guards;
    std::vector<character_id> reserve_guards;
    std::vector<camp_patrol_cluster_plan> clusters;
};

// A diagnostic-only view of the already-materialized patrol cache.  Unlike the
// gameplay accessor below, this never validates assignees or rebuilds the plan.
enum class camp_patrol_cache_freshness : int {
    unavailable = 0,
    stale,
    current,
};

struct camp_patrol_shift_cache_view {
    const camp_patrol_shift_plan *plan = nullptr;
    camp_patrol_cache_freshness freshness = camp_patrol_cache_freshness::unavailable;
};

struct camp_patrol_plan {
    camp_patrol_shift_plan day;
    camp_patrol_shift_plan night;
};

enum class camp_patrol_guard_behavior : int {
    hold = 0,
    loop,
};

struct camp_patrol_guard_runtime {
    character_id worker_id;
    camp_patrol_guard_behavior behavior = camp_patrol_guard_behavior::hold;
    std::vector<tripoint_abs_ms> route;
    tripoint_abs_ms target = tripoint_abs_ms::zero;
};

time_duration camp_patrol_loop_dwell();
std::optional<camp_patrol_guard_runtime>
describe_camp_patrol_guard_runtime( const camp_patrol_shift_plan &plan,
                                    const character_id &worker_id,
                                    const time_point &turn );

enum class camp_patrol_interrupt_reason : int {
    routine_chore = 0,
    combat_threat,
    severe_injury,
    collapse_need,
    explicit_reassignment,
};

bool camp_patrol_interrupt_is_whitelisted(
    camp_patrol_interrupt_reason reason );
bool apply_camp_patrol_guard_interrupt(
    camp_patrol_shift_plan &plan, const character_id &worker_id,
    camp_patrol_interrupt_reason reason );

struct camp_locker_slot_plan {
    const item *kept_current = nullptr;
    const item *selected_candidate = nullptr;
    std::vector<const item *> duplicate_current;
    bool missing_current = false;
    bool upgrade_selected = false;

    bool has_changes() const;
};

using camp_locker_plan = std::map<camp_locker_slot, camp_locker_slot_plan>;

std::optional<camp_locker_slot> classify_camp_locker_item( const item &it );
// Connected classification control: compare the former eager capacity read
// against the production path and count those reads, not elapsed time.
std::optional<camp_locker_slot> classify_camp_locker_item_for_test(
    const item &it, bool eager_capacity, int &capacity_reads );
int score_camp_locker_item(
    camp_locker_slot slot, const item &it, const camp_locker_policy &policy,
    const std::optional<units::temperature> &local_temperature = std::nullopt,
    bool wet_weather = false, const Character *fit_context = nullptr );
bool is_camp_locker_candidate_meaningfully_better(
    camp_locker_slot slot, const item &candidate, const item &current,
    const camp_locker_policy &policy,
    const std::optional<units::temperature> &local_temperature = std::nullopt,
    bool wet_weather = false, const Character *fit_context = nullptr );
camp_locker_candidate_map
collect_camp_locker_candidates( const std::vector<const item *> &items,
                                const camp_locker_policy &policy );
camp_locker_candidate_map collect_camp_locker_zone_candidates(
    const tripoint_abs_ms &origin, const faction_id &fac,
    const camp_locker_policy &policy, int range = MAX_VIEW_DISTANCE );
camp_locker_candidate_map collect_camp_locker_zone_candidates(
    const tripoint_abs_ms &origin, const faction_id &fac,
    const camp_locker_policy &policy,
    const std::vector<camp_locker_reservation> &reservations,
    const character_id &requesting_worker,
    int range = MAX_VIEW_DISTANCE );
camp_locker_plan
plan_camp_locker_loadout(
    const std::vector<const item *> &current_items,
    const camp_locker_candidate_map &locker_candidates,
    const camp_locker_policy &policy,
    const std::optional<units::temperature> &local_temperature = std::nullopt,
    bool wet_weather = false, const Character *fit_context = nullptr );
std::vector<tripoint_abs_ms>
collect_sorted_camp_patrol_tiles( const tripoint_abs_ms &origin,
                                  const faction_id &fac,
                                  int range = MAX_VIEW_DISTANCE );
std::vector<camp_patrol_cluster>
collect_camp_patrol_clusters( const tripoint_abs_ms &origin,
                              const faction_id &fac,
                              int range = MAX_VIEW_DISTANCE );
std::vector<camp_patrol_worker>
collect_camp_patrol_workers( const std::vector<npc_ptr> &assigned_npcs );
camp_patrol_plan
plan_camp_patrol( const std::vector<camp_patrol_worker> &workers,
                  const std::vector<camp_patrol_cluster> &clusters );

namespace basecamp_ai
{

struct parsed_camp_craft_order {
    std::string item_query;
    int count = 1;
};

struct parsed_camp_request_reference {
    std::string query;
    int request_id = 0;
    bool has_request_id = false;
    bool all_requests = false;
    bool all_blocked_requests = false;
};

enum class camp_job_token_kind {
    show_board,
    show_job,
    act_on_job,
    delete_job,
    launch_ready_jobs,
    retry_blocked_jobs,
    clear_archived_jobs,
};

struct parsed_camp_job_token {
    camp_job_token_kind kind = camp_job_token_kind::act_on_job;
    int request_id = 0;
};

struct parsed_overmap_movement_intent {
    point_rel_omt delta = point_rel_omt::zero;
    bool stay = true;
};

struct camp_request_match_result {
    int request_id = 0;
    bool found = false;
    int score = 0;
    std::vector<std::string> ambiguous_matches;
};

struct camp_craft_recipe_match {
    std::vector<recipe_id> recipe_ids;
    std::vector<std::string> subjects;
    std::vector<std::string> score_notes;
    std::string fallback_query;
    int score = 0;
};

struct camp_craft_recipe_candidate {
    npc_ptr worker;
    std::string resolution_note;
    std::vector<std::string> blockers;
    time_duration duration = 0_turns;
};

struct resolved_camp_craft_recipe {
    recipe_id recipe;
    std::string subject;
    camp_craft_recipe_candidate candidate;
};

enum class camp_craft_resolution_outcome {
    MATCH_START,
    MATCH_BLOCKED,
    MATCH_AMBIGUOUS,
    NO_MATCH,
};

enum class camp_job_report_kind {
    completion,
    missing_tool,
    no_progress,
    locker_exception,
    patrol_exception,
};

struct camp_craft_resolution {
    camp_craft_recipe_match match;
    std::optional<resolved_camp_craft_recipe> choice;
    camp_craft_resolution_outcome outcome =
        camp_craft_resolution_outcome::NO_MATCH;
};

std::optional<parsed_camp_craft_order>
parse_heard_camp_craft_order( std::string_view utterance );
std::optional<parsed_camp_craft_order>
parse_structured_camp_craft_order( std::string_view utterance );
std::optional<parsed_camp_job_token>
parse_structured_camp_job_token( std::string_view utterance );
std::optional<parsed_camp_request_reference>
parse_heard_camp_clear_query( std::string_view utterance );
std::optional<parsed_camp_request_reference>
parse_heard_camp_cancel_query( std::string_view utterance );
std::optional<parsed_camp_request_reference>
parse_heard_camp_approval_query( std::string_view utterance );
std::optional<parsed_camp_request_reference>
parse_heard_camp_status_query( std::string_view utterance );
bool uses_basecamp_request_routing( const npc &hearer );
std::vector<int>
collect_ready_camp_request_ids( const std::vector<camp_llm_request> &requests );
std::vector<int>
collect_blocked_camp_request_ids( const std::vector<camp_llm_request> &requests );
std::vector<int> collect_archived_camp_request_ids(
    const std::vector<camp_llm_request> &requests );
std::string
camp_request_subject_for_display( const camp_llm_request &request,
                                  bool include_resolved_recipe = false,
                                  bool include_request_id = false );
std::string camp_request_handoff_snapshot( const camp_llm_request &request );
std::string camp_request_spoken_status_bark( const camp_llm_request &request );
std::string
camp_board_status_bark( const std::vector<camp_llm_request> &requests );
std::string
camp_board_handoff_snapshot( const std::vector<camp_llm_request> &requests );
std::string
camp_board_handoff_snapshot( const tripoint_abs_omt &origin,
                             const std::vector<camp_llm_request> &requests );
std::string format_camp_reply_log_packet( std::string_view reply_kind,
        std::string_view heard_token,
        std::string_view speaker_name,
        int speaker_id,
        const std::string &reply_text );
camp_request_match_result match_camp_request_reference(
    const std::vector<camp_llm_request> &requests,
    const parsed_camp_request_reference &reference,
    const std::function<bool( const camp_llm_request & )> &predicate );
bool parse_relative_omt_delta( std::string_view dx_text,
                               std::string_view dy_text, point_rel_omt &delta,
                               std::string &error );
bool parse_overmap_movement_token( std::string_view token,
                                   parsed_overmap_movement_intent &intent,
                                   std::string &error );
tripoint_abs_omt
resolve_overmap_movement_target( const tripoint_abs_omt &origin,
                                 const parsed_overmap_movement_intent &intent );
bool format_overmap_movement_token( const tripoint_abs_omt &origin,
                                    const tripoint_abs_omt &target,
                                    std::string &token, std::string &error );
bool format_overmap_snapshot( const tripoint_abs_omt &origin, int radius,
                              std::string &snapshot, std::string &error );
bool matches_assigned_camp_request_worker( const camp_llm_request &request,
        const character_id &worker_id,
        std::string_view worker_name );
int score_camp_recipe_query( const recipe &making, std::string_view query );
camp_craft_recipe_match
match_camp_craft_query( const std::unordered_set<recipe_id> &available_recipes,
                        std::string_view query );
camp_craft_resolution resolve_camp_craft_query(
    const std::unordered_set<recipe_id> &available_recipes,
    std::string_view query,
    const std::function<camp_craft_recipe_candidate( const recipe & )>
    &evaluate_recipe );
std::string camp_job_report_kind_token( camp_job_report_kind kind );
bool should_show_camp_job_report( const npc &worker, camp_job_report_kind kind,
                                  std::string_view stable_cause );
void reset_camp_job_report_debounce();

} // namespace basecamp_ai

class basecamp_map
{
        friend basecamp;

    private:
        std::unique_ptr<map> map_;

    public:
        basecamp_map() = default;
        basecamp_map( const basecamp_map & );
        basecamp_map &operator=( const basecamp_map & );
};

class basecamp
{
    public:
        basecamp();
        basecamp( const std::string &name_, const tripoint_abs_omt &omt_pos );
        basecamp( const std::string &name_, const tripoint_abs_ms &bb_pos_,
                  const std::vector<point_rel_omt> &directions_,
                  const std::map<point_rel_omt, expansion_data> &expansions_ );
        inline bool is_valid() const {
            return !name.empty() && omt_pos != tripoint_abs_omt();
        }
        inline int board_x() const {
            return bb_pos.x();
        }
        inline int board_y() const {
            return bb_pos.y();
        }
        inline tripoint_abs_omt camp_omt_pos() const {
            return omt_pos;
        }
        inline const std::string &camp_name() const {
            return name;
        }
        tripoint_abs_ms get_bb_pos() const {
            return bb_pos;
        }
        tripoint_abs_ms get_bb_pos_abs() const {
            return bb_pos;
        }
        void validate_bb_pos( const tripoint_abs_ms &new_abs_pos ) {
            if( bb_pos.raw() == tripoint::zero ) {
                bb_pos = new_abs_pos;
            }
        }
        void set_bb_pos( const tripoint_abs_ms &new_abs_pos ) {
            bb_pos = new_abs_pos;
        }
        void set_by_radio( bool access_by_radio );
        bool accessed_by_radio() const {
            return by_radio;
        }
        const std::map<point_rel_omt, expansion_data> &facilities() const {
            return expansions;
        }
        const std::vector<camp_llm_request> &requests() const {
            return camp_requests;
        }

        std::string board_name() const;
        cata::value_ptr<item> installed_radio;
        std::map<std::string, tripoint_abs_omt> map_positions;
        std::optional<camp_radio::squad> radio_squad;
        std::vector<std::string> watch_log;
        int watch_started = -1;
        std::vector<point_rel_omt> directions; // NOLINT(cata-serialize)
        std::vector<std::vector<ui_mission_id>> hidden_missions;
        std::vector<tripoint_abs_omt> fortifications;
        std::vector<expansion_salt_water_pipe *> salt_water_pipes;

        //change name of camp
        void set_name( const std::string &new_name );
        void query_new_name( bool force = false );
        // remove the camp without safety checks; use abandon_camp() for in-game
        // normally always removes from overmap, but when mass-removing via
        // overmap::clear_camps() we don't so we can iterate it properly
        void remove_camp( bool remove_from_overmap = true ) const;
        // remove the camp from an in-game context
        void abandon_camp();
        void scan_pseudo_items();
        void add_expansion( const std::string &terrain,
                            const tripoint_abs_omt &new_pos );
        void add_expansion( const std::string &bldg, const tripoint_abs_omt &new_pos,
                            const point_rel_omt &dir );
        void define_camp( const tripoint_abs_omt &p, std::string_view camp_type,
                          bool player_founded = true, const overmap *placement_overmap = nullptr );

        std::string expansion_tab( const point_rel_omt &dir ) const;
        // check whether the point is the part of camp
        bool point_within_camp( const tripoint_abs_omt &p ) const;
        // upgrade levels
        bool has_provides( const std::string &req, const expansion_data &e_data,
                           int level = 0 ) const;
        bool has_provides( const std::string &req,
                           const std::optional<point_rel_omt> &dir = std::nullopt,
                           int level = 0 ) const;
        void update_resources( const std::string &bldg );
        void update_provides( const std::string &bldg, expansion_data &e_data );
        void update_in_progress( const std::string &bldg, const point_rel_omt &dir );

        // Returns a basecamp pointer if any basecamp exists in range to claim the specified OMT. Otherwise, returns nullptr
        static basecamp *any_claim_at( tripoint_abs_omt there );

        /// Returns the name of the building the current building @ref dir upgrades into,
        /// "null" if there isn't one
        std::string next_upgrade( const point_rel_omt &dir, int offset = 1 ) const;
        std::vector<basecamp_upgrade> available_upgrades( const point_rel_omt &dir );

        // camp utility functions
        int recruit_evaluation() const;
        int recruit_evaluation( int &sbase, int &sexpansions, int &sfaction,
                                int &sbonus ) const;
        // confirm there is at least 1 loot destination and 1 unsorted loot zone in
        // the camp
        bool validate_sort_points( bool offer_setup = true );
        // Validates the expansion data
        expansion_data parse_expansion( std::string_view terrain,
                                        const tripoint_abs_omt &new_pos );
        /**
         * Invokes the zone manager and validates that the necessary sort zones exist.
         */
        bool set_sort_points();

        // food utility
        /// Withdraws @ref change (a negative amount) from faction's larder and returns what was
        /// actually taken, by expiry; short larder costs faction's liking, respect and trust
        /// Handles vitamin consumption when only a kcal value is supplied
        camp_food_portion camp_food_supply( nutrients change );
        /// Constructs a new nutrients struct in place and forwards it. Passed argument should be in kilocalories.
        camp_food_portion camp_food_supply( int change );
        /// Calculates raw kcal cost from duration (including non-work hours) and work exercise, then forwards it to above
        camp_food_portion camp_food_supply( const time_duration &total_time,
                                            float exertion_level = NO_EXERCISE, const time_duration &travel_time = 0_hours );
        void return_food_supply( const camp_food_portion &portion );
        /// Shares food from a work project evenly among its assigned workers, in whole kcal.
        /// With NO_NPC_FOOD no NPC eats. What is not eaten goes back to the larder only for a
        /// personal meal. Returns kcal the meals gave
        int feed_workers( const std::vector<std::reference_wrapper <Character>> &workers,
                          camp_food_portion food, camp_meal meal );
        /// Helper, forwards to above
        int feed_workers( Character &worker, camp_food_portion food, camp_meal meal );
        void player_eats_meal();
        item make_fake_food( const nutrients &to_use ) const;
        /// Takes all the food from the camp_food zone and increases the faction
        /// food_supply
        bool distribute_food( bool player_command = true,
                              std::optional<bool> include_vitamins = std::nullopt );
        std::string name_display_of( const mission_id &miss_id );
        void handle_hide_mission( const point_rel_omt &dir );
        void handle_reveal_mission( const point_rel_omt &dir );
        bool has_water() const;
        /// The number of days the current camp supplies lasts at the given exertion
        /// level.
        int camp_food_supply_days( float exertion_level ) const;
        /// Returns the total charges of food time_duration @ref work costs
        int time_to_food( time_duration total_time,
                          float work_exertion_level = NO_EXERCISE,
                          time_duration travel_time = 0_hours ) const;
        /// Changes the faction respect for you by @ref change, returns respect
        int camp_discipline( int change = 0 ) const;
        /// Changes the faction opinion for you by @ref change, returns opinion
        int camp_morale( int change = 0 ) const;

        bool allowed_access_by( Character &guy, bool water_request = false ) const;
        /* Transfers ownership of a camp and send an event signalling it. If
         * violent_takeover, also applies relation maluses and transfers a
         * proportional amount of the previous owner's food/resources to the new
         * owner.
         */
        void handle_takeover_by( faction_id new_owner, bool violent_takeover );
        // recipes, gathering, and craft support functions
        // from a direction
        std::map<recipe_id, translation> recipe_deck( const point_rel_omt &dir ) const;
        // from a building
        std::map<recipe_id, translation> recipe_deck( const std::string &bldg ) const;
        // All recipes known by NPCs stationed here + all recipes provided by all
        // expansions
        std::unordered_set<recipe_id> recipe_deck_all() const;
        int recipe_batch_max( const recipe &making ) const;
        void form_crafting_inventory();
        void form_crafting_inventory( map &target_map );
        std::list<item> use_charges( const itype_id &fake_id, int &quantity );
        /**
         * spawn items or corpses based on search attempts
        * @param skill skill level of the search
        * @param group_id name of the item_group that provides the items
        * @param attempts number of skill checks to make
        * @param difficulty a random number from 0 to difficulty is created for each
        * attempt, and if skill is higher, an item or corpse is spawned
        */
        void search_results( int skill, const item_group_id &, int attempts,
                             int difficulty );
        /**
         * spawn items or corpses based on search attempts
         * @param skill skill level of the search
         * @param task string to identify what types of corpses to provide (
         * _faction_camp_hunting or _faction_camp_trapping )
         * @param attempts number of skill checks to make
         * @param difficulty a random number from 0 to difficulty is created for each
         * attempt, and if skill is higher, an item or corpse is spawned
         */
        void hunting_results( int skill, const mission_id &miss_id, int attempts,
                              int difficulty );
        void make_corpse_from_group( const std::vector<MonsterGroupResult> &group );
        inline const tripoint_abs_ms &get_dumping_spot() const {
            return dumping_spot;
        }
        inline const std::vector<tripoint_abs_ms> &get_liquid_dumping_spot() const {
            return liquid_dumping_spots;
        }
        // dumping spot in absolute co-ords
        inline void set_dumping_spot( const tripoint_abs_ms &spot ) {
            dumping_spot = spot;
        }
        inline void
        set_liquid_dumping_spot( const std::vector<tripoint_abs_ms> &liquid_dumps ) {
            // Nowhere qualified to dump liquid? Dump it wherever everything else goes.
            if( liquid_dumps.empty() ) {
                liquid_dumping_spots.clear();
                liquid_dumping_spots.emplace_back( dumping_spot );
                return;
            } //else
            liquid_dumping_spots.clear();
            liquid_dumping_spots = liquid_dumps;
        }
        void place_results( const item &result );

        // mission description functions
        void add_available_recipes( mission_data &mission_key, mission_kind kind,
                                    const point_rel_omt &dir );

        std::string recruit_description( int npc_count ) const;
        /// Provides a "guess" for some of the things your gatherers will return with
        /// to upgrade the camp
        std::vector<std::string> gathering_description() const;
        /// Returns a string for the number of plants that are harvestable, plots
        /// ready to plant, and ground that needs tilling
        std::vector<std::string> farm_description( const point_rel_omt &dir,
                size_t &plots_count,
                farm_ops operation );
        /// Returns the description of a camp crafting options. converts fire charges
        /// to charcoal, allows dark crafting
        std::string craft_description( const recipe_id &itm );

        // main mission description collection
        void get_available_missions( mission_data &mission_key, map &here );
        void get_available_missions_by_dir( mission_data &mission_key,
                                            const point_rel_omt &dir );
        void choose_new_leader();
        // available companion list manipulation
        void reset_camp_workers();
        comp_list get_mission_workers( const mission_id &miss_id,
                                       bool contains = false );
        // main mission start/return dispatch function
        bool handle_mission( const ui_mission_id &miss_id );

        // mission start functions
        /// generic mission start function that wraps individual mission
        npc_ptr start_mission( const mission_id &miss_id, time_duration total_time,
                               bool must_feed, const std::string &desc, bool group,
                               const std::vector<item *> &equipment,
                               const skill_id &skill_tested, int skill_level,
                               float exertion_level,
                               const time_duration &travel_time = 0_hours );
        npc_ptr start_mission( const mission_id &miss_id, time_duration total_time,
                               bool must_feed, const std::string &desc, bool group,
                               const std::vector<item *> &equipment,
                               const std::map<skill_id, int> &required_skills = {},
                               float exertion_level = 1.0f,
                               const time_duration &travel_time = 0_hours,
                               const npc_ptr &preselected_choice = nullptr,
                               const std::function<bool()> &before_departure = {} );
        comp_list start_multi_mission( const mission_id &miss_id, bool must_feed,
                                       const std::string &desc, const std::map<skill_id, int> &required_skills,
                                       basecamp_action_components &components );
        void start_upgrade( const mission_id &miss_id );
        std::string om_upgrade_description( const std::string &bldg,
                                            const mapgen_arguments &,
                                            bool trunc = false ) const;
        void start_menial_labor();
        void worker_assignment_ui();
        void job_assignment_ui();
        void locker_policy_ui();
        void camp_request_ui( int selected_request = 0 );
        std::string request_preview( int request_id );
        int repin_crafting_request( int request_id );
        bool receive_crafting_request( int request_id );
        bool can_settle_craft( const npc &worker, int request_id = 0 ) const;
        // Assembles a dummy NPC with all available recipes and uses player input on
        // the regular crafting GUI to determine what to make, batch size, who to
        // assign to making it, etc.
        void start_crafting( const mission_id &miss_id );
        int add_crafting_request(
            const recipe &making, int batch_size, const mission_id &miss_id,
            const npc &worker, const std::string &source_utterance = "",
            const std::string &requested_item_query = "",
            const character_id &heard_by_npc_id = character_id() );
        int queue_crafting_request(
            const recipe &making, int batch_size, const npc &worker,
            const std::string &source_utterance = "",
            const std::string &requested_item_query = "",
            const character_id &heard_by_npc_id = character_id(),
            const std::optional<mission_id> &provider = std::nullopt );
        bool handle_heard_camp_request( npc &listener, const std::string &utterance );
        bool approve_crafting_request( int request_id );
        bool complete_crafting_request( const mission_id &miss_id, const npc &worker,
                                        const std::string &note_text = "" );
        bool cancel_crafting_request( const mission_id &miss_id, const npc &worker,
                                      const std::string &note_text = "" );
        bool clear_camp_request( int request_id );

        /// Called when a companion is sent to cut logs
        void start_cut_logs( const mission_id &miss_id, float exertion_level );
        void start_clearcut( const mission_id &miss_id, float exertion_level );
        void start_setup_hide_site( const mission_id &miss_id, float exertion_level );
        void start_relay_hide_site( const mission_id &miss_id, float exertion_level );
        /// Called when a companion is sent to start fortifications
        void start_fortifications( const mission_id &miss_id, float exertion_level );
        /// Called when a companion is sent to start digging down salt water pipes
        bool common_salt_water_pipe_construction(
            const mission_id &miss_id, expansion_salt_water_pipe *pipe,
            int segment_number ); //  Code factored out from the two following
        //  operation, not intended to be used elsewhere.
        void start_salt_water_pipe( const mission_id &miss_id );
        void continue_salt_water_pipe( const mission_id &miss_id );
        void start_combat_mission( const mission_id &miss_id, float exertion_level );
        void start_farm_op( const point_rel_omt &dir, const mission_id &miss_id,
                            float exertion_level );
        /// Display items listed in @ref equipment to let the player pick what to give
        /// the departing NPC, loops until quit or empty.
        drop_locations give_basecamp_equipment( inventory_filter_preset &preset,
                                                const std::string &title,
                                                const std::string &column_title,
                                                const std::string &msg_empty ) const;
        drop_locations
        give_equipment( Character *pc, const inventory_filter_preset &preset,
                        const std::string &msg, const std::string &title,
                        units::volume &total_volume, units::mass &total_mass );
        drop_locations get_equipment( tinymap *target_bay,
                                      const tripoint_omt_ms &target, Character *pc,
                                      const inventory_filter_preset &preset,
                                      const std::string &msg, const std::string &title,
                                      units::volume &total_volume,
                                      units::mass &total_mass );

        // mission return functions
        /// called to select a companion to return to the base
        npc_ptr companion_choose_return( const mission_id &miss_id,
                                         time_duration min_duration );
        npc_ptr companion_crafting_choose_return( const mission_id &miss_id );
        /// called with a companion @ref comp who is not the camp manager, finishes
        /// updating their skills, consuming food, and returning them to the base.
        void finish_return( npc &comp, bool fixed_time, const std::string &return_msg,
                            const std::string &skill, int difficulty,
                            bool cancel = false );
        /// a wrapper function for @ref companion_choose_return and @ref finish_return
        npc_ptr mission_return( const mission_id &miss_id, time_duration min_duration,
                                bool fixed_time, const std::string &return_msg,
                                const std::string &skill, int difficulty );
        npc_ptr crafting_mission_return( const mission_id &miss_id,
                                         const std::string &return_msg,
                                         const std::string &skill, int difficulty );
        /// select a companion for any mission to return to base
        npc_ptr emergency_recall( const mission_id &miss_id );

        /// Called to close upgrade missions, @ref miss is the name of the mission id
        /// and @ref dir is the direction of the location to be upgraded
        bool upgrade_return( const mission_id &miss_id );

        /// Choose which expansion slot to check for field conversion
        bool survey_field_return( const mission_id &miss_id );

        /// Choose which expansion you should start, called when a survey mission is
        /// completed
        bool survey_return( const mission_id &miss_id );
        bool menial_return( const mission_id &miss_id );
        /// Called when a companion completes a gathering @ref task mission
        bool gathering_return( const mission_id &miss_id, time_duration min_time );
        void recruit_return( const mission_id &miss_id, int score );
        /**
        * Perform any mix of the three farm tasks.
        * @param task
        * @param omt_tgt the overmap pos3 of the farm_ops
        * @param op whether to plow, plant, or harvest
        */
        bool farm_return( const mission_id &miss_id, const point_rel_omt &dir );
        std::pair<size_t, std::string> farm_action( const point_rel_omt &dir,
                farm_ops op,
                const npc_ptr &comp = nullptr );
        void fortifications_return( const mission_id &miss_id );
        bool salt_water_pipe_swamp_return( const mission_id &miss_id,
                                           const comp_list &npc_list );
        bool salt_water_pipe_return( const mission_id &miss_id,
                                     const comp_list &npc_list );

        void combat_mission_return( const mission_id &miss_id );
        void validate_assignees();
        void add_assignee( character_id id );
        void remove_assignee( character_id id );
        std::vector<npc_ptr> get_npcs_assigned();
        void hide_mission( ui_mission_id id );
        void reveal_mission( ui_mission_id id );
        bool is_hidden( ui_mission_id id );
        // Save/load
        void serialize( JsonOut &json ) const;
        void deserialize( const JsonObject &data );
        void load_data( const std::string &data );
        inline const std::unordered_set<tripoint_abs_ms> &get_storage_tiles() const {
            return src_set;
        }
        inline void
        set_storage_tiles( const std::unordered_set<tripoint_abs_ms> &tiles ) {
            src_set = tiles;
        }
        bool has_locker_zone() const;
        bool has_patrol_zone() const;
        camp_patrol_shift_cache_view get_cached_current_patrol_shift_plan() const;
        const camp_patrol_shift_plan *get_current_patrol_shift_plan();
        std::optional<camp_patrol_guard_runtime> get_current_patrol_runtime(
            const character_id &worker_id, const time_point &turn = calendar::turn );
        bool is_worker_on_patrol_shift( const npc &worker );
        bool interrupt_patrol_worker(
            const character_id &worker_id,
            camp_patrol_interrupt_reason reason =
                camp_patrol_interrupt_reason::explicit_reassignment );
        bool raise_patrol_alarm( const character_id &spotter_id,
                                 time_duration duration = 30_minutes );
        bool is_patrol_alarm_active() const;
        void mark_camp_locker_dirty( npc &worker, bool high_priority = false );
        bool process_camp_locker_downtime( npc &worker );
        bool process_camp_locker_downtime( npc &worker, camp_locker_downtime_probe *probe,
                                           bool *handled = nullptr );
        bool service_camp_locker( npc &worker );
        camp_locker_service_probe measure_camp_locker_service( npc &worker );
        bool is_locker_slot_enabled( camp_locker_slot slot ) const;
        void set_locker_slot_enabled( camp_locker_slot slot, bool enabled );
        bool locker_prefers_bulletproof() const;
        void set_locker_prefers_bulletproof( bool enabled );
        const camp_locker_policy &get_locker_policy() const {
            return locker_policy;
        }
        void form_storage_zones( map &here, const tripoint_abs_ms &abspos );
        map &get_camp_map();
        // True when this inspection opened a temporary map. Its caller owns
        // unloading it before any action can write through the camp.
        bool begin_camp_inspection();
        void unload_camp_map();
        void set_owner( faction_id new_owner );
        faction_id get_owner();
        bool is_player_owned() const;

    private:
        friend class basecamp_action_components;

        camp_llm_request *find_camp_request( int request_id );
        camp_llm_request *find_active_crafting_request( const mission_id &miss_id,
                const character_id &worker_id );
        bool settle_craft( npc &worker, const std::string &message,
                           const std::string &skill, int difficulty );
        void add_camp_request_note( camp_llm_request &request, const std::string &kind,
                                    const std::string &text );
        bool can_assign_crafting_worker( const npc &worker, const recipe &making,
                                         bool require_available,
                                         std::string *reason = nullptr ) const;
        bool service_camp_locker_impl( npc &worker,
                                       camp_locker_service_probe *probe,
                                       bool verbose_logging = true,
                                       const camp_locker_preparation *preparation = nullptr,
                                       camp_locker_downtime_probe *downtime_probe = nullptr );
        npc_ptr resolve_crafting_worker(
            const recipe &making, int batch_size,
            const character_id &preferred_worker_id = character_id(),
            const std::string &preferred_worker_name = "",
            std::string *resolution_note = nullptr,
            std::vector<std::string> *blockers = nullptr );
        std::vector<std::string> release_crafting_tools( const recipe &making, int batch_size );
        tripoint_abs_ms patrol_origin() const;
        bool refresh_patrol_shift_cache();
        void clear_patrol_shift_cache();

        // Which faction owns this camp?
        mutable faction_id owner = faction_id::NULL_ID();
        // Returns the actual faction object which owns this camp
        faction *fac() const;
        // lazy re-evaluation of available camp resources
        void restore_legacy_provides( expansion_data &facility );
        void reset_camp_resources( map &here );
        // Returns true if an inspection was replaced by the live map.
        bool activate_camp_map();
        void add_resource( const itype_id &camp_resource );
        // Translated name w/ parse_tags evaluated
        std::string name;
        // omt pos
        tripoint_abs_omt omt_pos;
        std::vector<npc_ptr> assigned_npcs; // NOLINT(cata-serialize)
        // location of associated bulletin board
        tripoint_abs_ms bb_pos;
        std::map<point_rel_omt, expansion_data> expansions;
        comp_list camp_workers; // NOLINT(cata-serialize)
        basecamp_map camp_map; // NOLINT(cata-serialize)
        // dumping spot in absolute co-ords
        tripoint_abs_ms dumping_spot;
        // Tiles inside STORAGE-type zones that have LIQUIDCONT terrain
        std::vector<tripoint_abs_ms> liquid_dumping_spots;
        std::unordered_set<tripoint_abs_ms> src_set; // NOLINT(cata-serialize)
        std::set<itype_id> fuel_types; // NOLINT(cata-serialize)
        std::vector<basecamp_fuel> fuels;            // NOLINT(cata-serialize)
        std::vector<basecamp_resource> resources;    // NOLINT(cata-serialize)
        std::vector<camp_llm_request> camp_requests;
        camp_locker_policy locker_policy;
        bool patrol_shift_cache_valid = false;
        int patrol_shift_cache_day = -1;
        camp_patrol_shift patrol_shift_cache_kind = camp_patrol_shift::day;
        bool patrol_shift_cache_alarm_active = false;
        camp_patrol_shift_plan patrol_shift_cache;
        std::set<character_id> patrol_shift_cache_eligible_workers; // NOLINT(cata-serialize)
        time_point patrol_shift_exclusion_start = calendar::before_time_starts;
        std::set<character_id> patrol_shift_excluded_workers; // NOLINT(cata-serialize)
        time_point patrol_alarm_until = calendar::turn_zero;
        std::vector<character_id> locker_service_queue;
        time_point locker_next_service_turn = calendar::turn_zero;
        time_point locker_round_start = calendar::before_time_starts;
        time_point locker_head_progress = calendar::before_time_starts;
        std::vector<camp_locker_reservation> locker_reservations; // NOLINT(cata-serialize)
        int next_camp_request_id = 1;
        std::vector<std::vector<ui_mission_id>>
                                             temp_ui_mission_keys; // NOLINT(cata-serialize)
        temp_crafting_inventory _inv;           // NOLINT(cata-serialize)
        bool by_radio = false;    // NOLINT(cata-serialize)
};

class basecamp_action_components
{
    public:
        basecamp_action_components( const recipe &making, const mapgen_arguments &,
                                    int batch_size, basecamp & );

        enum class selection { chosen, unavailable, cancelled };
        // Only a craft launch can request tool handoff. A cancelled
        // alternative is never a shortage or a reason to retry.
        selection choose_components( std::vector<std::string> *released_tools = nullptr );
        bool prepare_to_consume() const;
        void consume_components();
        item_components &consumed_components() {
            return consumed_components_;
        }

    private:
        const recipe &making_;
        const mapgen_arguments &args_;
        int batch_size_;
        basecamp &base_;
        std::vector<comp_selection<item_comp>> item_selections_;
        std::vector<comp_selection<tool_comp>> tool_selections_;
        const requirement_data *chosen_requirements_ = nullptr;
        item_components consumed_components_;
};

#endif // CATA_SRC_BASECAMP_H
