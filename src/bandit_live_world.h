#pragma once

#include "raid_sweep.h"
#include "bandit_dry_run.h"
#include "bandit_pursuit_handoff.h"
#include "camp_raid.h"
#include "overmap_party_travel.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "character_id.h"
#include "coordinates.h"

class JsonObject;
class JsonOut;
class npc;

namespace bandit_live_world
{
// Existing world timestamps remain facts. These bounded marks record only the
// suspended portion of each live execution timer; no pause history is retained.
enum class activation_timer : std::size_t {
    started, contact, progress, advance, expected_return, missing_deadline,
    watch_started, watch_progress, watch_next, cohesion_deadline, cohesion_commit,
    supply, routine_unmet, routine_activated, routine_resolved, routine_next,
    near_tick, mid_tick, far_tick, frontier_tick, decision_next, frontier_resolved, count
};
constexpr std::size_t activation_timer_count = static_cast<std::size_t>( activation_timer::count );

struct activation_clock {
    struct mark {
        std::int64_t world_turn = -1;
        std::int64_t suspended_turns = 0;
        void serialize( JsonOut &json ) const;
        void deserialize( const JsonObject &jo );
    };
    int last_world_turn = -1;
    bool active = true;
    std::int64_t active_turns = 0;
    // Current evaluated interval only; the durable elapsed total and marks
    // above/below remain authoritative after save/load.
    std::int64_t active_delta_turns = 0;
    std::array<mark, activation_timer_count> timers{};
    std::map<character_id, mark> bodies;
    std::map<character_id, mark> member_deadlines;

    bool initialized() const {
        return last_world_turn >= 0;
    }
    // Timer inputs are world turns, -1 for absent. Body marks are exact native
    // last_updated turns. Legacy adoption credits no untracked absence.
    void evaluate( int world_turn, bool eligible,
                   const std::array<std::int64_t, activation_timer_count> &anchors,
                   const std::map<character_id, int> &body_anchors, int adopted_through_turn,
                   const std::map<character_id, int> &member_deadline_minutes = {} );
    // Native/transaction owners consume only their changed mark. These do not
    // discover eligibility, advance time or grant work to any other entity.
    void settle_timer( activation_timer timer, int anchor_minutes );
    void settle_timers( const std::array<std::int64_t, activation_timer_count> &anchors );
    void settle_body( character_id id, int last_updated_turn );
    std::int64_t elapsed_turns( activation_timer timer, int anchor_minutes,
                                int now_minutes ) const;
    int elapsed_minutes( activation_timer timer, int anchor_minutes, int now_minutes ) const;
    std::int64_t suspended_body_turns( character_id id, int last_updated_turn ) const;
    bool member_deadline_pending( character_id id, int deadline_minutes, int now_minutes ) const;
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

enum class anchor_source_kind {
    none,
    overmap_special,
    map_extra,
};

enum class owned_site_kind {
    none,
    bandit_camp,
    bandit_work_camp,
    bandit_cabin,
    cannibal_camp,
    looters,
    bandits_block,
};

enum class hostile_site_profile {
    none,
    camp_style,
    cannibal_camp,
    small_hostile_site,
};

enum class member_state {
    at_home,
    outbound,
    local_contact,
    orphaned,
    dead,
    missing,
};

enum class origin_disposition {
    active_hostile,
    captured_non_hostile,
    deleted,
    invalidated,
};

struct origin_loss_resolution_effect {
    bool valid = false;
    bool changed = false;
    bool reservation_released = false;
    int orphaned_survivors = 0;
    int dead_members = 0;
    int missing_members = 0;
};

enum class active_member_observation_state {
    unresolved,
    local_contact,
    returning_home,
    home,
    dead,
    missing,
};

enum class local_gate_posture {
    stalk,
    hold_off,
    probe,
    open_shakedown,
    attack_now,
    abort,
};

enum class camp_lead_kind {
    structural_bounty,
    terrain_opportunity,
    harvested_site,
    human_activity,
    basecamp_activity,
    moving_actor,
    route_activity,
    smoke_signal,
    light_signal,
    sound_signal,
    threat_memory,
    loss_site,
    false_lead,
    frontier_probe,
};

enum class camp_lead_origin {
    legacy_radar,
    observer,
    signal,
    returned_report,
    structural_routine,
};

enum class camp_lead_status {
    suspected,
    scout_confirmed,
    active,
    harvested,
    stale,
    invalidated,
    dangerous,
};

enum class outing_kind {
    none,
    scout_sortie,
    hostile_operation,
    structural_sortie,
};

enum class structural_watch_kind {
    none,
    exact,
    fallback,
};

enum class simulation_owner {
    abstract,
    local,
};

enum class simulation_owner_transition_result {
    rejected,
    unchanged,
    applied,
};

enum class local_projection_reconciliation_result {
    rejected,
    unchanged,
    repaired,
};

struct local_projection_claim {
    local_projection_claim( character_id npc, std::string site, std::string activity,
                            std::string claimed_owner, int claimed_generation,
                            int claimed_epoch, int claimed_minutes,
                            std::optional<tripoint_abs_ms> position = std::nullopt,
                            bool unloaded = false, bool positions_agree = true,
                            bool alive = false ) :
        npc_id( npc ), site_id( std::move( site ) ), activity_id( std::move( activity ) ),
        owner( std::move( claimed_owner ) ), generation( claimed_generation ),
        handoff_epoch( claimed_epoch ), last_advanced_minutes( claimed_minutes ),
        physical_position( position ), all_copies_unloaded( unloaded ),
        copies_agree_on_position( positions_agree ), all_copies_alive( alive ) {}
    character_id npc_id;
    std::string site_id;
    std::string activity_id;
    std::string owner;
    int generation = -1;
    int handoff_epoch = -1;
    int last_advanced_minutes = -1;
    // Load-only evidence for retiring a lease after a persisted local-to-abstract
    // crossing.  Ordinary local lease reconciliation does not need these reads.
    std::optional<tripoint_abs_ms> physical_position;
    bool all_copies_unloaded = false;
    bool copies_agree_on_position = true;
    bool all_copies_alive = false;
};

struct simulation_advance_cursor {
    std::string activity_id;
    int generation = 0;
    simulation_owner owner = simulation_owner::abstract;
    int handoff_epoch = -1;
    int last_advanced_minutes = -1;
    int covert_egress_revision = 0;
};

enum class scout_phase {
    assembling,
    outbound,
    searching,
    observing,
    harvesting,
    burned_withdrawal,
    returning_exposed,
    returning_report,
    returning_home,
    lost,
};

enum class scout_phase_transition_result {
    rejected,
    unchanged,
    applied,
};

enum class scout_assessment_threshold_class {
    none,
    normal,
    site_signal,
    burned,
};

enum class scout_assessment_result {
    rejected,
    unchanged,
    updated,
    alternate_watch_reposition_required,
    alternate_watch_started,
    normal_success,
    inconclusive,
};

enum class sortie_observation_kind {
    routine,
    certainty,
    bounds,
    route_state,
    alert,
    target_revision,
    hard_danger,
    contradiction,
    casualty,
    burn,
};

enum class sortie_observation_sense {
    visual,
    smoke,
    light,
    sound,
};

enum class sortie_observation_share_state {
    observer_private,
    shared,
    reported,
};

enum class camp_decision_state {
    idle,
    report_awaiting_assessment,
    preparing_follow_on,
    cooldown,
    abandoned,
};

enum class camp_decision_transition_result {
    rejected,
    unchanged,
    applied,
};

enum class camp_report_policy {
    none,
    bandit_shakedown,
    cannibal_night_raid,
};

enum class hostile_operation_kind {
    none,
    shakedown,
    raid,
};

enum class hostile_operation_phase {
    assembling,
    outbound,
    rallying,
    waiting_night,
    approaching,
    committed_contact,
    returning_home,
    lost,
};

enum class hostile_operation_transition_result {
    rejected,
    unchanged,
    applied,
};

struct active_member_observation {
    character_id npc_id;
    active_member_observation_state state = active_member_observation_state::unresolved;
    std::string summary;
};

struct member_record {
    character_id npc_id;
    std::string npc_template_id;
    tripoint_abs_ms home_spawn_tile;
    member_state state = member_state::at_home;
    bool wounded_or_unready = false;
    std::string last_writeback_summary;
    int abstract_wound_until_minutes = -1;
    // A concrete actor allocated from an abstract seed before native mapgen.
    // Its compatible initial mapgen placement is still owed to this identity,
    // even if the actor is away or has since died.  Legacy absence is unknown.
    bool pending_native_spawn = false;
    bool pending_native_spawn_at_home_tile = false;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct spawn_tile_record {
    tripoint_abs_ms tile;
    int assigned_living_total = 0;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct camp_map_lead {
    std::string lead_id;
    int revision = 1;
    camp_lead_kind kind = camp_lead_kind::human_activity;
    camp_lead_origin origin = camp_lead_origin::legacy_radar;
    camp_lead_status status = camp_lead_status::suspected;
    std::string target_id;
    tripoint_abs_omt omt;
    int radius_omt = 0;
    std::string source_key;
    // Identity of the immutable physical sample that produced this lead.
    // Empty is retained for legacy/non-physical leads.
    std::string source_sample_id;
    std::string source_summary;
    int first_seen_minutes = -1;
    int last_seen_minutes = -1;
    int last_checked_minutes = -1;
    int last_scouted_minutes = -1;
    int bounty = 0;
    int threat = 0;
    int confidence = 0;
    bool threat_confirmed = false;
    bool target_alert = false;
    bool scout_seen = false;
    bool generated_by_this_camp_routine = false;
    int prior_bandit_losses = 0;
    int prior_defender_losses = 0;
    int times_checked_empty = 0;
    int times_harvested = 0;
    std::string last_outcome;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

// Durable knowledge of a place, not a fresh observation of its occupants or goods.
struct sortie_observation {
    sortie_observation() = default;
    sortie_observation( const std::string &fact_key, const std::string &summary, int confidence,
                        int observed_minutes, bool critical, sortie_observation_kind kind,
                        const std::string &state_key ) :
        fact_key( fact_key ), summary( summary ), confidence( confidence ),
        observed_minutes( observed_minutes ), critical( critical ), kind( kind ),
        state_key( state_key ) {}

    std::string fact_key;
    std::string summary;
    int confidence = 0;
    int observed_minutes = -1;
    bool critical = false;
    sortie_observation_kind kind = sortie_observation_kind::routine;
    std::string state_key;
    int record_schema_version = 0;
    std::string source_id;
    sortie_observation_sense sense = sortie_observation_sense::visual;
    character_id observer_id;
    tripoint_abs_omt source_omt;
    // Optional actual smoke geometry; old records remain unavailable. The
    // exterior component never replaces emitter/site identity or sample time.
    std::optional<tripoint_abs_ms> emitter_ms;
    std::optional<tripoint_abs_ms> observable_ms;
    tripoint_abs_omt receiver_omt;
    int bucket_start_minutes = -1;
    int strength = 0;
    int visual_quality = 0;
    std::vector<std::string> defender_ids;
    std::vector<tripoint_abs_ms> defender_positions;
    std::string observed_site_id;
    int observed_defender_count = -1;
    int simultaneity_start_minutes = -1;
    int simultaneity_end_minutes = -1;
    int observed_power_low = 0;
    int observed_power_high = 0;
    int equipment_detail = 0;
    int target_revision = 0;
    int authoritative_opportunity_revision = 0;
    int uncertainty_radius_omt = 0;
    int expiry_minutes = -1;
    sortie_observation_share_state share_state =
        sortie_observation_share_state::observer_private;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};


struct robbery_physical_evidence {
    sortie_observation observation;
    std::string report_key;
    int report_generation = 0;
    int report_revision = 0;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

// Undefined 0/0 and unknown values never establish a strict improvement.
bool robbery_ratio_is_strictly_better( int power, int danger, int old_power, int old_danger );

struct scout_report_record;

struct robbery_place_memory {
    std::string target_id;
    tripoint_abs_omt target_omt;
    std::string last_operation_id;
    std::string last_report_key;
    int last_generation = 0;
    std::string last_outcome;
    std::string last_admission_refusal;
    std::int64_t last_settled_active_turn = 0;
    std::int64_t next_eligible_active_turn = 0;
    // Preflight retry is separate from the protection for a settled visit.
    std::int64_t admission_retry_active_turn = 0;
    int caution = 0;
    bool eligible = false;
    bool suspended_by_caution = false;
    int verified_party_power = -1;
    int verified_danger = -1;
    int verified_minutes = -1;
    // Time of the original report evaluation, not a new observation time.
    int danger_evaluated_minutes = -1;
    // Original reported physical evidence and a later comparable receipt.
    // Neither record alone asserts that current danger has improved.
    std::optional<robbery_physical_evidence> original_physical_evidence;
    std::optional<robbery_physical_evidence> later_physical_evidence;
    // Authenticated same-place tactical inputs, evaluated at admission time.
    std::shared_ptr<const scout_report_record> reopening_report;
    // The first costly failure owns this baseline until caution is cleared.
    // Missing legacy provenance remains unknown rather than being rebuilt
    // from a later report.
    std::optional<robbery_physical_evidence> failed_physical_evidence;
    std::string failed_operation_id;
    int failed_generation = 0;
    int failed_party_power = -1;
    int failed_danger = -1;
    int failed_verified_minutes = -1;
    int failed_visit_event_minutes = -1;
    std::vector<int> failed_party_ids;
    std::vector<int> failed_casualty_ids;
    int last_visit_event_minutes = -1;
    std::vector<int> party_ids;
    std::vector<int> casualty_ids;
    std::string active_operation_id;
    int active_generation = 0;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct camp_intelligence_map {
    int schema_version = 6;
    int last_daily_cleanup_minutes = -1;
    int next_near_tick_minutes = -1;
    int next_mid_tick_minutes = -1;
    int next_far_tick_minutes = -1;
    int next_frontier_tick_minutes = -1;
    int known_radius_omt = 0;
    int terrain_scan_cursor = 0;
    std::string last_routine_target_lead_id;
    std::string previous_routine_target_lead_id;
    int frontier_radius_omt = 0;
    int frontier_sector_cursor = 0;
    int frontier_search_cursor = 0;
    std::vector<int> frontier_last_resolved_minutes = std::vector<int>( 8, -1 );
    std::vector<camp_map_lead> leads;
    std::vector<robbery_place_memory> robbery_places;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );

    camp_map_lead *find_lead( const std::string &lead_id );
    const camp_map_lead *find_lead( const std::string &lead_id ) const;
};


struct sortie_observation_effect {
    bool valid = false;
    bool changed = false;
    bool progress = false;
    int inserted = 0;
    int replaced = 0;
    int evicted = 0;
};

struct sortie_cargo {
    int supply_units = 0;
    int trade_value = 0;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct local_handoff_member_snapshot {
    character_id npc_id;
    tripoint_abs_ms prior_position;
    tripoint_abs_ms entry_position;
    tripoint_abs_ms staging_position;
    tripoint_abs_ms exit_position;
    int hp_percent = 0;
    bool dead = false;
    // Last route OMT physically reached by this member during a local
    // homeward handoff; absent in older saves until real movement proves it.
    std::optional<tripoint_abs_omt> local_route_cursor = std::nullopt;
    std::optional<tripoint_abs_omt> local_route_goal = std::nullopt;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct local_handoff_snapshot {
    int schema_version = 4;
    std::string activity_id;
    int activity_generation = 0;
    int handoff_epoch = -1;
    int waypoint_index = 0;
    scout_phase phase = scout_phase::assembling;
    tripoint_abs_omt route_position;
    tripoint_abs_omt approach_from;
    tripoint_abs_omt egress_omt;
    // The last native vertical edge which put this retained homeward pair on
    // its current height.  It is populated only by a preflighted motor step.
    bool has_native_vertical_edge = false;
    tripoint_abs_omt native_vertical_from;
    tripoint_abs_omt native_vertical_to;
    sortie_cargo cargo;
    std::vector<character_id> casualty_ids;
    std::vector<local_handoff_member_snapshot> members;
    character_id cohesion_leader_id;
    int cohesion_deadline_minutes = -1;
    int cohesion_reroutes_used = 0;
    std::vector<int> cohesion_best_staging_distances;
    bool cohesion_assembled = false;
    bool cohesion_abort_return = false;
    int committed_minutes = -1;

    void clear();
    bool is_active() const;
    bool is_abstract_resume() const;
    // The saved route position is a real point between mission waypoints.
    bool has_intermediate_route_position() const { return schema_version == 6; }
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct abstract_encounter_state {
    int schema_version = 1;
    int episode = 0;
    int last_applied_episode = 0;
    bool active = false;
    tripoint_abs_omt overlap_omt;
    std::vector<std::string> stable_threat_ids;
    int danger_low = 0;
    int danger_high = 0;
    int absent_segment_advances = 0;
    int detour_attempts = 0;
    bool has_selected_detour = false;
    tripoint_abs_omt selected_detour_omt;
    bool local_claimed = false;
    bool outcome_applied = false;
    std::string outcome;

    void clear_active();
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct local_handoff_member_read {
    character_id npc_id;
    bool bindable = false;
    bool dead = false;
    int hp_percent = 0;
    tripoint_abs_ms current_position;
    tripoint_abs_ms entry_position;
    tripoint_abs_ms staging_position;
};

struct local_handoff_preflight {
    bool valid = false;
    std::vector<std::string> failed_prerequisites;
};

struct local_pair_casualty_read {
    character_id npc_id;
    member_state state = member_state::dead;
    tripoint_abs_ms last_position;
};

struct structural_member_return_receipt {
    character_id member_id;
    std::string application_key;
    int returned_minutes = -1;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct local_handoff_plan {
    bool valid = false;
    simulation_advance_cursor expected_cursor;
    local_handoff_snapshot snapshot;
    std::vector<std::string> notes;
};

struct local_dematerialization_member_read {
    character_id npc_id;
    bool readable = false;
    bool dead = false;
    bool homeward_route_confirmed = false;
    int hp_percent = 0;
    tripoint_abs_ms current_position;
};

struct local_abstract_resume_progress_read {
    character_id npc_id;
    bool readable = false;
    bool dead = false;
    int hp_percent = 0;
    tripoint_abs_ms current_position;
};

struct local_dematerialization_plan {
    bool valid = false;
    simulation_advance_cursor expected_cursor;
    local_handoff_snapshot resume_snapshot;
    std::vector<std::string> notes;
};

struct local_alternate_watch_member_read {
    character_id npc_id;
    bool readable = false;
    bool dead = false;
    bool alternate_route_confirmed = false;
    int hp_percent = 0;
    tripoint_abs_ms current_position;
};

struct local_route_arrival_member_read {
    character_id npc_id;
    bool readable = false;
    bool dead = false;
    bool route_confirmed = false;
    int hp_percent = 0;
    tripoint_abs_ms current_position;
};

struct local_alternate_watch_reposition_plan {
    bool valid = false;
    simulation_advance_cursor expected_cursor;
    int expected_target_revision = 0;
    std::vector<character_id> expected_member_ids;
    structural_watch_kind expected_selected_watch_kind = structural_watch_kind::none;
    tripoint_abs_omt expected_selected_watch_omt;
    int expected_selected_watch_route_cost = -1;
    structural_watch_kind expected_alternate_watch_kind = structural_watch_kind::none;
    tripoint_abs_omt expected_alternate_watch_omt;
    int expected_alternate_watch_route_cost = -1;
    std::vector<tripoint_abs_omt> expected_shared_route;
    std::vector<tripoint_abs_omt> expected_alternate_watch_shared_route;
    local_handoff_snapshot resume_snapshot;
    std::vector<std::string> notes;
};

struct local_cohesion_member_read {
    character_id npc_id;
    bool present = false;
    bool dead = false;
    tripoint_abs_ms current_position;
};

struct local_cohesion_plan {
    bool valid = false;
    simulation_advance_cursor expected_cursor;
    local_handoff_snapshot snapshot;
    character_id leader_id;
    character_id follower_id;
    std::vector<std::pair<character_id, tripoint_abs_ms>> movement_orders;
    bool share_private_observations = false;
    int observations_shared = 0;
    bool reroute_needed = false;
    bool abort_return = false;
    std::vector<std::string> notes;
};

enum class local_handoff_commit_result {
    rejected,
    unchanged,
    applied,
    rolled_back,
};

// Route experience belongs to the assessment, not its optical fact ledger.
// A recovery time closes this interruption without erasing where/why it happened.
struct scout_watch_interruption {
    tripoint_abs_omt lookout;
    int minutes = -1;
    std::string cause;
    int watch_started_minutes = -1;
    int resumed_minutes = -1;

    bool pending() const {
        return resumed_minutes < 0;
    }
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

// Bounded reducer inputs and retained witnesses; absent means unavailable.
struct scout_assessment_provenance {
    std::string activity_id;
    int generation = 0;
    int captured_minutes = -1;
    bool reducer_known = false;
    std::vector<sortie_observation> target_inputs;
    std::vector<sortie_observation> route_inputs;
    // Absent on older receipts: the reducer had not recorded which optical
    // inputs actually passed the watch's geometry and binding checks.
    std::optional<std::vector<sortie_observation>> shared_optical_inputs;
    bool bounty_known = false;
    int bounty_value = 0;
    std::vector<sortie_observation> bounty_inputs;
    bool returned_optical_known = false;
    int habitation_before = 0;
    int habitation_delta = 0;
    int habitation_shared = 0;
    int habitation_private_delta = 0;
    std::vector<sortie_observation> returned_optical_inputs;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

// Untraceable dated legacy aggregates retain their durable place and channel
// facts, but cannot authenticate these separate tactical components.
constexpr int scout_unknown_certainty = 1 << 0;
constexpr int scout_unknown_defenders = 1 << 1;
constexpr int scout_unknown_danger = 1 << 2;
constexpr int scout_unknown_bounty = 1 << 3;
constexpr int scout_unknown_route_danger = 1 << 4;
constexpr int scout_unknown_tactical_all = scout_unknown_certainty | scout_unknown_defenders |
        scout_unknown_danger | scout_unknown_bounty | scout_unknown_route_danger;

struct scout_assessment_state {
    int schema_version = 3;
    // Only a producer or explicit legacy migration may establish this marker.
    bool tactical_completeness_recorded = false;
    int legacy_unknown_components = 0;
    // A comparison boundary only: never an observation time or age anchor.
    int legacy_unknown_through_minutes = -1;
    int observation_started_minutes = -1;
    int last_progress_minutes = -1;
    int burned_minutes = -1;
    tripoint_abs_omt burn_origin_omt;
    int certainty = 0;
    int habitation_certainty = 0;
    // A legacy assessment has optical credit in certainty but no separate ledger.
    // Preserve that distinction through reload until its facts are reassessed.
    bool habitation_certainty_known = true;
    bool readiness_latched = false;
    scout_assessment_threshold_class threshold_class =
        scout_assessment_threshold_class::none;
    int strong_visual_windows = 0;
    int defenders_low = 0;
    int defenders_high = 0;
    int danger_low = 0;
    int danger_high = 0;
    int bounty_estimate = 0;
    int route_danger_high = 0;
    int site_signal_observed_minutes = -1;
    std::string site_signal_source_id;
    int target_alert = 0;
    int pinned_target_revision = 0;
    int next_eligible_minutes = -1;
    std::string exit_reason;
    std::optional<scout_watch_interruption> interruption;
    std::optional<scout_assessment_provenance> provenance;

    void clear();
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct scout_report_record {
    int schema_version = 5;
    int revision = 0;
    camp_report_policy action_policy = camp_report_policy::none;
    std::string source_activity_id;
    int source_generation = 0;
    std::string source_job_type;
    std::string target_id;
    tripoint_abs_omt target_omt;
    std::string target_lead_id;
    int target_lead_revision = 0;
    std::string application_key;
    std::vector<character_id> carrier_ids;
    std::vector<sortie_observation> observations;
    scout_assessment_state assessment;
    std::vector<character_id> casualty_ids;
    int delivered_minutes = -1;
    bool provisional = false;

    void clear();
    bool is_present() const;
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

std::string raid_source_evidence( const scout_report_record &report, std::uint64_t episode = 1 );

struct scout_report_effective_state {
    bool valid = false;
    int age_minutes = -1;
    int latest_contact_minutes = -1;
    int contact_age_minutes = -1;
    int certainty = 0;
    bool certainty_known = false;
    bool defenders_known = false;
    bool danger_known = false;
    bool bounty_known = false;
    bool route_danger_known = false;
    bool assessment_ready = false;
    int defenders_low = 0;
    int defenders_high = 0;
    int danger_low = 0;
    int danger_high = 0;
    int normalized_risk = -1;
    int bounty_estimate = 0;
    int route_danger_high = -1;
    int target_alert = 0;
    int scout_losses = 0;
    bool attack_authorization_usable = false;
};

scout_report_effective_state evaluate_scout_report_at(
    const scout_report_record &report, int current_minutes );

struct acted_report_summary {
    std::string target_id;
    tripoint_abs_omt target_omt;
    camp_report_policy policy = camp_report_policy::none;
    int source_generation = 0;
    int report_revision = 0;
    int acted_minutes = -1;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct camp_decision_record {
    int schema_version = 2;
    camp_decision_state state = camp_decision_state::idle;
    camp_report_policy report_policy = camp_report_policy::none;
    int source_report_revision = 0;
    int source_report_generation = 0;
    std::string source_report_activity_id;
    std::string source_report_application_key;
    std::string target_id;
    tripoint_abs_omt target_omt;
    std::string target_lead_id;
    int target_lead_revision = 0;
    int last_transition_minutes = -1;
    int next_eligible_minutes = -1;
    std::string transition_reason;

    void clear();
    bool has_pinned_report() const;
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

// Unloaded work belongs to the party, not the deadline or an individual NPC.
// A bound edge holds unfinished work; an unbound value is post-step surplus.
using coarse_party_travel_work = overmap_party_travel::work;

// The forecast's selected OMT prices, not a second progress cursor.  Entries
// behind all remaining legs are ignored when comparing current terrain.
struct coarse_route_price {
    tripoint_abs_omt omt;
    int weight = 0;
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

// Claims at most one service from the existing active-time owner. Unknown or
// frozen ownership earns nothing; an old save first adopts the current mark.
std::optional<int> claim_coarse_party_active_millis( coarse_party_travel_work &work,
        const activation_clock &activation );

// Returns false for unavailable terrain, invalid speed or invalid service.
// The caller commits the proposed work together with its actual party action.
inline bool service_coarse_party_travel_work( coarse_party_travel_work &work,
        const tripoint_abs_omt &from, const tripoint_abs_omt &to,
        int terrain_weight, int slowest_speed, int active_millis, bool &move ) {
    return overmap_party_travel::service( work, from, to, terrain_weight, slowest_speed,
                                         active_millis, move );
}
inline bool service_coarse_party_travel_work_set( coarse_party_travel_work &work,
        const std::vector<tripoint_abs_omt> &from, const std::vector<tripoint_abs_omt> &to,
        int terrain_weight, int slowest_speed, int active_millis, bool &move ) {
    return overmap_party_travel::service_set( work, from, to, terrain_weight, slowest_speed,
            active_millis, move );
}

// A structural pair retains one mission owner while individual bodies cross
// the loaded boundary. These values bind staged actors to that exact outing;
// positions and movement remain owned by the canonical NPCs.
struct structural_admission_member {
    character_id npc_id;
    tripoint_abs_ms holding_position;
    int lease_minutes = -1;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct structural_admission_state {
    std::string activity_id;
    int generation = 0;
    int handoff_epoch = -1;
    std::vector<structural_admission_member> staged;

    bool is_active() const {
        return !activity_id.empty();
    }
    void clear();
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct active_outing_state {
    activation_clock activation;
    std::array<std::int64_t, activation_timer_count> activation_anchors() const;
    activation_clock canonical_activation() const;
    struct local_return_eligibility_receipt {
        int schema_version = 1;
        std::string activity_id;
        std::vector<character_id> actor_ids;
        int generation = 0;
        simulation_owner owner = simulation_owner::local;
        int handoff_epoch = -1;
        character_id cohesion_leader_id;
        bool cohesion_assembled = false;
        int contact_minutes = -1;
        int eligible_minutes = -1;

        bool is_present() const {
            return !activity_id.empty();
        }
        void clear() {
            *this = local_return_eligibility_receipt();
        }
        void serialize( JsonOut &json ) const;
        void deserialize( const JsonObject &jo );
    };

    struct crossing_receipt {
        std::vector<character_id> actor_ids;
        std::string run_id;
        std::string activity_id;
        int generation = 0;
        simulation_owner prior_owner = simulation_owner::abstract;
        simulation_owner next_owner = simulation_owner::abstract;
        int handoff_epoch = -1;
        int cursor_minutes = -1;
        int cursor_waypoint = -1;
        std::string outcome;
        bool persistence_acknowledged = false;

        // Pending describes disk publication, not an incomplete physical transfer.
        bool pending() const {
            return !activity_id.empty() && !persistence_acknowledged;
        }
        bool empty() const {
            return actor_ids.empty() && run_id.empty() && activity_id.empty() && generation == 0 &&
                   prior_owner == simulation_owner::abstract && next_owner == simulation_owner::abstract &&
                   handoff_epoch == -1 && cursor_minutes == -1 && cursor_waypoint == -1 &&
                   outcome.empty() && !persistence_acknowledged;
        }
        void clear() {
            *this = crossing_receipt();
        }
        void serialize( JsonOut &json ) const;
        void deserialize( const JsonObject &jo );
    };

    int schema_version = 5;
    outing_kind kind = outing_kind::none;
    std::string activity_id;
    std::string camp_id;
    int generation = 0;
    std::vector<character_id> member_ids;
    character_id leader_id;
    std::vector<tripoint_abs_omt> shared_route;
    int waypoint_index = 0;
    // Last shared waypoint reached by the assigned concrete NPC identities.
    // -1 is a legacy/unbound outing; elapsed time cannot establish this value.
    int actor_route_waypoint = -1;
    bool actor_departure_observed = false;
    std::string target_id;
    tripoint_abs_omt target_omt;
    std::string job_type;
    std::string target_lead_id;
    int target_lead_revision = 0;
    scout_phase phase = scout_phase::assembling;
    std::vector<sortie_observation> observations;
    sortie_cargo cargo;
    std::vector<character_id> casualty_ids;
    std::vector<character_id> resolved_member_ids;
    int started_minutes = -1;
    int local_contact_minutes = -1;
    int last_progress_minutes = -1;
    int expected_return_minutes = -1;
    int missing_deadline_minutes = -1;
    // Optional coarse forecast provenance; -1 means no qualified route read.
    // This is a prediction, not a physical progress or arrival cursor.
    bool route_clock_enrolled = false;
    int route_clock_anchor_minutes = -1;
    int route_clock_remaining_minutes = -1;
    int route_clock_travel_minutes = -1;
    int route_clock_homeward_minutes = -1;
    int route_clock_speed = 0;
    bool route_clock_stale = false;
    bool route_clock_outbound_unavailable = false;
    bool route_clock_homeward_actual = false;
    std::vector<coarse_route_price> route_clock_prices;
    std::vector<tripoint_abs_omt> route_clock_downstream_path;
    std::vector<tripoint_abs_omt> route_clock_homeward_path;
    coarse_party_travel_work coarse_work;
    // Hostile party work belongs to these exact surviving identities, not
    // merely whichever bodies later occupy the same edge coordinates.
    std::vector<character_id> coarse_hostile_member_ids;
    // Each hostile body owns its own eligible interval and paid edge. Legacy
    // party work is adopted only through its saved identity binding.
    std::map<character_id, coarse_party_travel_work> coarse_member_work;
    // Disposable per-identity route decisions. The authenticated outing and
    // canonical NPC own membership and positions; this carries no work.
    std::map<character_id, overmap_party_travel::route_state> travel_routes;
    structural_admission_state structural_admission;
    simulation_owner owner = simulation_owner::abstract;
    int handoff_epoch = 0;
    int last_advanced_minutes = -1;
    bool local_projection_reconciliation_rejected = false;
    std::string return_application_key;
    std::string report_application_key;
    std::string cargo_application_key;
    std::vector<structural_member_return_receipt> member_return_receipts;
    local_return_eligibility_receipt local_return_eligibility;
    crossing_receipt crossing;
    local_handoff_snapshot local_handoff;
    abstract_encounter_state abstract_encounter;
    int abstract_detour_attempts = 0;
    bool has_withdrawal_detour = false;
    tripoint_abs_omt withdrawal_detour_omt;
    std::vector<tripoint_abs_omt> target_footprint;
    structural_watch_kind selected_watch_kind = structural_watch_kind::none;
    tripoint_abs_omt selected_watch_omt;
    int selected_watch_route_cost = -1;
    structural_watch_kind alternate_watch_kind = structural_watch_kind::none;
    tripoint_abs_omt alternate_watch_omt;
    int alternate_watch_route_cost = -1;
    std::vector<tripoint_abs_omt> alternate_watch_shared_route;
    bool alternate_watch_attempted = false;
    bool alternate_watch_reposition_pending = false;
    int covert_egress_chain_version = 0;
    int covert_egress_attempts = 0;
    int covert_egress_revision = 0;
    std::vector<tripoint_abs_omt> failed_covert_egress_omts;
    std::vector<tripoint_abs_omt> current_covert_egress_route_omts;
    std::vector<tripoint_abs_omt> failed_covert_egress_route_omts;
    scout_assessment_state assessment;

    void clear();
    bool is_active() const;
    bool member_is_resolved( character_id npc_id ) const;
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct hostile_operation_state {
    int schema_version = 5;
    hostile_operation_kind operation_kind = hostile_operation_kind::none;
    hostile_operation_phase phase = hostile_operation_phase::assembling;
    active_outing_state reservation;
    camp_raid::response camp_response;
    // -1 retains legacy/unrelated policy; a freshly authorized response pins
    // its explicit preferred or fallback decision through assembly/reload.
    int response_home_reserve = -1;
    // Populated only by the scheduler after its final authoritative recheck.
    int verified_response_power = -1;
    int verified_response_danger = -1;
    int verified_response_minutes = -1;
    std::optional<robbery_physical_evidence> verified_physical_evidence;
    bool repeat_place = false;
    std::string repeat_origin_operation_id;
    int repeat_origin_generation = 0;
    int source_report_revision = 0;
    int source_report_generation = 0;
    std::string source_report_activity_id;
    std::string source_report_application_key;
    std::string shakedown_pending_branch;
    // Identity of a Pay choice waiting on physical return preflight. The
    // existing branch owns the intent; this snapshot only rejects stale reuse.
    std::string shakedown_pending_pay_identity;
    int shakedown_pending_demanded_value = 0;
    int shakedown_pending_surrendered_value = 0;
    int shakedown_pending_reachable_value = 0;
    bool shakedown_pending_basecamp_scene = false;
    // Communication belongs to this reservation, not to simulation ownership.
    // A camp receiver authorizes player control of the camp response, never
    // knowledge of a distant avatar or use of that avatar's inventory.
    // The last successful native emission is bounded to this exact reservation.
    // The receiver fields below also retain an actually heard, not-yet-awake
    // recipient while normal sleep effect expiry completes.
    int shakedown_demand_emitted_turn = -1;
    int shakedown_demand_volume = 0;
    character_id shakedown_demand_speaker_id;
    bool shakedown_contact_established = false;
    character_id shakedown_receiver_id;
    bool shakedown_receiver_is_avatar = false;
    bool shakedown_contact_by_shout = false;
    bool shakedown_waiting_local = false;
    // Snapshotted living participants at Fight admission, owned by this exact
    // reservation. Absence is unknown; only authenticated native deaths enter
    // the receipt set. Legacy aggregate saves intentionally have no roster.
    int defender_observation_started_minutes = -1;
    std::vector<character_id> defender_ids;
    std::vector<character_id> defender_death_ids;
    raid_sweep::progress sweep;
    std::string sweep_outcome;
    std::string sweep_source_evidence;
    std::optional<tripoint_abs_ms> sweep_source_ms;
    std::string sweep_source_kind;
    int site_search_waypoint = 0;
    int site_search_initial_goods_value = -1;
    bool site_search_waypoint_attempted = false;
    // A skipped or unreachable waypoint cannot prove an empty site.
    bool site_search_inaccessible = false;
    bool site_search_interrupted = false;
    int site_search_retry_after_turn = 0;
    // Members physically withdrawing after fear or completed search while
    // companions can still own committed contact.
    std::vector<character_id> withdrawing_member_ids;
    bool has_rally = false;
    tripoint_abs_omt rally_omt;
    std::string last_transition_reason;
    bool legacy_unpinned = false;

    void clear();
    bool is_active() const;
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct hostile_operation_plan {
    bool valid = false;
    hostile_operation_state operation;
    std::vector<std::string> notes;
};

struct scout_resolution_effect {
    bool valid = false;
    bool changed = false;
    bool completed = false;
    int newly_resolved = 0;
    int newly_returned = 0;
    bool provisional_report_applied = false;
    bool cargo_credited = false;
};

struct finite_resource_record {
    int remaining_units = 0;
    int revision = 0;
};

struct hostile_target_opportunity_record {
    std::string target_id;
    tripoint_abs_omt target_omt;
    int goods_value = 0;
    int population = 0;
    int activity = 0;
    int revision = 0;
    std::string consumed_operation_id;
    std::string consumed_report_key;
    int consumed_generation = 0;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct hostile_target_opportunity_evidence {
    int reachable_goods_value = 0;
    int loaded_population = 0;
    int activity = 0;
};

enum class hostile_target_claim_result {
    rejected,
    applied,
    already_applied,
};

enum class terminal_hostile_shakedown_replay_disposition {
    rejected,
    exact_duplicate,
    stale_replay,
};

struct terminal_hostile_shakedown_replay_identity {
    std::string target_id;
    tripoint_abs_omt target_omt;
    int target_revision = 0;
    std::string operation_id;
    std::string report_key;
    int generation = 0;
};

enum class finite_resource_claim_status {
    rejected,
    stale,
    already_applied,
    depleted,
    applied,
};

struct finite_resource_claim_result {
    finite_resource_claim_status status = finite_resource_claim_status::rejected;
    int claimed_units = 0;
    int remaining_units = 0;
    int revision = 0;
    std::string application_key;
};

struct roster_view {
    bool valid = false;
    int living_total = 0;
    int materialized_living_total = 0;
    int unmaterialized_home_total = 0;
    std::vector<character_id> physically_present_ids;
    int physically_present_total = 0;
    std::vector<character_id> away_ids;
    std::vector<character_id> orphaned_ids;
    std::vector<character_id> reserved_unresolved_ids;
    std::vector<character_id> ready_concrete_ids;
    int ready_concrete_total = 0;
    int ready_total = 0;
};

struct routine_scout_policy_result {
    bool applies = false;
    bool eligible = false;
    int party_size = 0;
    int required_local_reserve = 0;
    int concrete_ready_goal = 0;
    std::string rejection_reason;
};

struct routine_member_readiness_snapshot {
    bool present = true;
    bool dead = false;
    int hp_percent = 100;
    bool sleeping = false;
    bool incapacitated = false;
};

struct routine_scout_pair_selection_result {
    bool eligible = false;
    character_id observer_id;
    character_id escort_id;
    int observer_capability = 0;
    int escort_capability = 0;
    bool return_safe_escort = false;
    std::vector<character_id> member_ids;
    std::string rejection_reason;
};

struct response_party_policy_result {
    bool applies = false;
    bool eligible = false;
    int party_size = 0;
    int required_local_reserve = 0;
    std::string rejection_reason;
};

struct response_power_evaluation {
    bool valid = false;
    int target_power = 0;
    int margin_percent = 0;
    int party_power = 0;
    int required_power = 0;
    bool clears_margin = false;
};

struct response_member_power_read {
    character_id npc_id;
    bool authoritative_present = false;
    bool at_source_camp = false;
    bool ready = false;
    int normalized_power = 0;
};

struct response_party_selection_result {
    bool eligible = false;
    bool threat_derived = false;
    bandit_dry_run::job_template job = bandit_dry_run::job_template::hold_chill;
    int party_size = 0;
    int required_local_reserve = 0;
    int party_power = 0;
    int required_power = 0;
    std::vector<character_id> member_ids;
    std::vector<character_id> reserve_member_ids;
    std::string rejection_reason;
};

struct response_authorization_evaluation {
    bool valid = false;
    bool authorized = false;
    bool report_current = false;
    bool report_revision_available = false;
    bool report_unexpired = false;
    bool assessment_ready = false;
    bool opportunity_sufficient = false;
    bool reserve_ready = false;
    bool power_sufficient = false;
    int normalized_opportunity = 0;
    int party_power = 0;
    int required_power = 0;
    std::string rejection_reason;
};

struct authorized_hostile_operation_plan {
    hostile_operation_plan plan;
    response_party_selection_result selection;
};

struct canonical_hostile_operation_route {
    std::vector<tripoint_abs_omt> route;
    tripoint_abs_omt rally_omt;
};

enum class response_denial_resolution {
    rejected,
    held,
    rescout_ready,
    abandoned,
};

struct radio_camp_outing {
    int mission_uid = -1;
    int arrival_deadline_turn = -1;
    // The speaker comes first, followed by the crew assigned to the hiding tile.
    std::vector<character_id> members;
    tripoint_abs_omt split_tile = tripoint_abs_omt::invalid;
    tripoint_abs_omt hiding_tile = tripoint_abs_omt::invalid;
    int departure_turn = -1;
    bool split = false;
    bool returning = false;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &jo );
};

struct site_record {
        activation_clock home_activation;
        std::array<std::int64_t, activation_timer_count> home_activation_anchors() const;
        activation_clock canonical_home_activation() const;
        int schema_version = 12;
        int queued_radio_mission_uid = -1;
        std::string site_id;
        anchor_source_kind source_kind = anchor_source_kind::none;
        owned_site_kind site_kind = owned_site_kind::none;
        hostile_site_profile profile = hostile_site_profile::none;
        std::string source_id;
        tripoint_abs_omt anchor;
        int living_total = 0;
        int supply_units = 0;
        int supply_last_update_minutes = -1;
        int supply_accounted_living_total = 0;
        int supply_member_minute_remainder = 0;
        int routine_unmet_need_since_minutes = -1;
        int routine_activated_minutes = -1;
        int last_routine_resolved_minutes = -1;
        int next_routine_dispatch_eligible_minutes = -1;
        int routine_no_candidate_streak = 0;
        std::vector<tripoint_abs_omt> footprint;
        std::vector<member_record> members;
        std::optional<raid_sweep::home_rally> response_home_rally;
        std::vector<spawn_tile_record> spawn_tiles;
        int next_outing_generation = 1;
        int applied_return_generation = 0;
        int applied_report_generation = 0;
        int applied_cargo_generation = 0;
        std::string last_cargo_application_key;
        std::string last_hostile_shakedown_aftermath_key;
        std::string last_hostile_shakedown_operation_id;
        std::string last_hostile_shakedown_report_key;
        int last_hostile_shakedown_generation = 0;
        int applied_resource_generation = 0;
        std::string last_resource_application_key;
        int last_resource_claimed_units = 0;
        scout_report_record current_scout_report;
        camp_decision_record camp_decision;
        std::vector<acted_report_summary> acted_reports;
        raid_sweep::source_memory raid_sources;
        sortie_cargo returned_cargo_stock;
        active_outing_state active_outing;
        hostile_operation_state active_hostile_operation;
        std::optional<radio_camp_outing> radio_outing;
        std::string remembered_target_or_mark;
        int remembered_threat_estimate = 0;
        int remembered_bounty_estimate = 0;
        int remembered_retreat_bias = 0;
        int remembered_return_clock = 0;
        bandit_pursuit_handoff::remaining_return_pressure_state remembered_pressure =
            bandit_pursuit_handoff::remaining_return_pressure_state::ample;
        std::vector<std::string> known_recent_marks;
        camp_intelligence_map intelligence_map;
        std::string last_shakedown_outcome;
        int shakedown_last_demanded_value = 0;
        int shakedown_last_surrendered_value = 0;
        int shakedown_last_reachable_value = 0;
        int shakedown_loot_value = 0;
        int shakedown_defender_losses = 0;
        int shakedown_bandit_losses = 0;
        int shakedown_anger = 0;
        int shakedown_caution = 0;
        bool shakedown_reopen_available = false;
        bool shakedown_reopen_used = false;
        origin_disposition origin = origin_disposition::active_hostile;
        int origin_changed_minutes = -1;
        std::string origin_summary;
        bool retired_empty_site = false;
        std::string retirement_summary;

        void serialize( JsonOut &json ) const;
        void deserialize( const JsonObject &jo );

    private:
        friend struct world_state;
        void deserialize( const JsonObject &jo,
                          const std::vector<hostile_target_opportunity_record> &claims );

    public:
        bool has_member( character_id npc_id ) const;
        member_record *find_member( character_id npc_id );
        const member_record *find_member( character_id npc_id ) const;
        spawn_tile_record *find_spawn_tile( const tripoint_abs_ms &tile );
        const spawn_tile_record *find_spawn_tile( const tripoint_abs_ms &tile ) const;
        int count_members_in_state( member_state state ) const;
        int count_live_members() const;
        roster_view roster() const;
        int radio_dispatch_size() const;
        bool can_start_radio_dispatch() const;
        int active_outing_survivor_count() const;
        int count_home_side_signals() const;
        int dispatchable_member_capacity() const;
        bool has_active_outside_pressure() const;
        bool eligible_for_empty_site_retirement() const;
        active_outing_state *active_external_outing();
        const active_outing_state *active_external_outing() const;
};

// A crossing is historical evidence for this exact operation/owner epoch.
// Its clock may precede current progress, but never belong to another owner.
bool crossing_receipt_has_current_owner( const active_outing_state &outing );
// Runtime callers still own body/container/lease validation. A committed owner
// may progress before saving; only the complete-save owner acknowledges durability.
bool crossing_receipt_allows_runtime_progress( const active_outing_state &outing );

// Only world actions explicitly selected for offscreen home catch-up.
enum class home_world_event_kind : int {
    fungal_spore,
    tindalos_rift
};
struct home_world_event {
    std::string id;
    home_world_event_kind kind = home_world_event_kind::fungal_spore;
    tripoint_abs_ms origin = tripoint_abs_ms::zero;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &data );
};

struct world_state {
    struct crossing_receipt_identity {
        std::string site_id;
        std::string run_id;
        std::string activity_id;
        int generation = 0;
        int handoff_epoch = -1;
        int cursor_minutes = -1;
        int cursor_waypoint = -1;
        simulation_owner prior_owner = simulation_owner::abstract;
        simulation_owner next_owner = simulation_owner::abstract;
    };
    int schema_version = 7;
    std::string owner_id = "hells_raiders_live_owner_v0";
    int routine_scheduler_cursor = 0;
    int routine_terrain_scan_cursor = 0;
    int routine_scheduler_last_hour = -1;
    std::vector<site_record> sites;
    std::map<tripoint_abs_omt, finite_resource_record> finite_resources;
    std::vector<hostile_target_opportunity_record> hostile_target_opportunities;
    std::vector<home_world_event> pending_home_world_events;

    // Caller supplies a stable identity for the already-selected outcome.
    bool enqueue_home_world_event( const home_world_event &event );
    void clear();
    void serialize( JsonOut &json ) const;
    // A canonical read-only representation for harness audits.  It deliberately
    // shares the persistent serializer so an audit cannot normalize or repair
    // the live state it is meant to inspect.
    std::string canonical_snapshot() const;
    void deserialize( const JsonObject &jo );
    std::vector<crossing_receipt_identity> acknowledge_persisted_crossings();
    void rollback_persisted_crossings( const std::vector<crossing_receipt_identity> &tokens );

    site_record *find_site( const std::string &site_id );
    const site_record *find_site( const std::string &site_id ) const;
    const finite_resource_record *find_finite_resource( const tripoint_abs_omt &omt ) const;
    const hostile_target_opportunity_record *find_hostile_target_opportunity(
        const std::string &target_id, const tripoint_abs_omt &target_omt ) const;
};

struct footprint_snapshot {
    tripoint_abs_omt anchor;
    std::vector<tripoint_abs_omt> footprint;
};

struct dispatch_plan {
    bool valid = false;
    std::string site_id;
    hostile_site_profile profile = hostile_site_profile::none;
    std::string target_id;
    tripoint_abs_omt target_omt;
    std::string target_lead_id;
    int target_lead_revision = 0;
    std::vector<character_id> member_ids;
    bandit_dry_run::evaluation_result evaluation;
    bandit_pursuit_handoff::abstract_group_state group;
    bandit_pursuit_handoff::entry_payload entry;
    std::vector<std::string> notes;
};

struct camp_map_dispatch_pressure {
    int stockpile_pressure = 0;
    bool opening_available = true;
    std::string opening_state = "opening_present";
};

struct camp_map_dispatch_decision {
    bool valid = false;
    bandit_dry_run::job_template intent = bandit_dry_run::job_template::hold_chill;
    int selected_member_count = 0;
    int living_roster = 0;
    int ready_at_home = 0;
    int wounded_or_unready = 0;
    int active_outside = 0;
    int hard_home_reserve = 0;
    int dispatchable = 0;
    int reward_score = 0;
    int risk_score = 0;
    int margin = 0;
    std::vector<std::string> notes;
};

struct structural_bounty_read {
    std::string terrain_class;
    std::string terrain_fit_class;
    int bounty = 0;
    int confidence = 0;
    int latent_threat = 0;
    int radius_omt = 0;
    bool eligible = false;
    std::string summary;
};

struct structural_bounty_scan_result {
    int scan_budget = 0;
    int budget_used = 0;
    bool budget_exhausted = false;
    int sites_considered = 0;
    int sites_skipped_not_camp = 0;
    int sites_skipped_retired = 0;
    int sites_skipped_no_ready_home = 0;
    int sites_skipped_active_outside = 0;
    int sites_deferred_by_cadence = 0;
    int candidates_sampled = 0;
    int leads_seeded = 0;
    int leads_suppressed_by_memory = 0;
    std::vector<std::string> notes;
};

struct watch_selection_candidate {
    tripoint_abs_omt omt;
    bool reachable = false;
    bool concealed = false;
    bool two_intervening_omts_clear = false;
    int route_cost = -1;
    int lookout_score = 0;

    bool operator==( const watch_selection_candidate &rhs ) const {
        return omt == rhs.omt && reachable == rhs.reachable && concealed == rhs.concealed &&
               two_intervening_omts_clear == rhs.two_intervening_omts_clear &&
               route_cost == rhs.route_cost && lookout_score == rhs.lookout_score;
    }
    bool operator!=( const watch_selection_candidate &rhs ) const {
        return !( *this == rhs );
    }
};

enum class watch_selection_outcome {
    selected_exact,
    selected_fallback,
    abandoned_empty_target_footprint,
    abandoned_no_safe_candidate,
};

enum class structural_watch_route_apply_result {
    rejected,
    unchanged,
    applied,
};

struct watch_selection_result {
    bool valid = false;
    tripoint_abs_omt omt;
    int footprint_distance = -1;
    int route_cost = -1;
    watch_selection_outcome outcome = watch_selection_outcome::abandoned_no_safe_candidate;
};

struct structural_watch_terrain_read {
    bool concealed = false;
    bool intervening_omts_clear = false;
    std::vector<int> intervening_see_costs;
    int lookout_score = 0;
};

struct structural_watch_route_read {
    bool reachable = false;
    int route_cost = -1;
};

struct structural_watch_geography_read {
    bool valid_input = false;
    bool candidate_enumeration_truncated = false;
    int candidate_omts_considered = 0;
    int terrain_reads = 0;
    int concealed_candidates = 0;
    int clear_intervening_candidates = 0;
    int visible_intervening_candidates = 0;
    int qualified_candidates = 0;
    int nonadjacent_qualified_candidates = 0;
    int route_reads = 0;
    std::vector<tripoint_abs_omt> target_footprint;
    std::vector<watch_selection_candidate> routed_candidates;
    watch_selection_result selection;
};

struct structural_outing_plan {
    bool valid = false;
    std::string site_id;
    std::string activity_id;
    int generation = 0;
    std::string lead_id;
    int lead_revision = 0;
    tripoint_abs_omt target_omt;
    bandit_dry_run::job_template job = bandit_dry_run::job_template::hold_chill;
    std::vector<character_id> member_ids;
    std::vector<tripoint_abs_omt> shared_route;
    // Native preflight path is a forecast input, not the outing's waypoint route.
    std::vector<tripoint_abs_omt> preflight_outbound_path;
    int frontier_sector = -1;
    int frontier_search_option_index = -1;
    int frontier_prior_resolved_minutes = -1;
    int frontier_cursor = 0;
    int effective_interest = 0;
    int known_threat = 0;
    int terrain_fit = 0;
    int static_risk = 0;
    int estimate_freshness = 0;
    int repetition_penalty = 0;
    int cheap_route_quality = 0;
    int final_route_quality = 0;
    int full_route_cost = -1;
    int max_route_segment_risk = 0;
    int cheap_score = 0;
    int final_score = 0;
    bool route_solved = false;
    bool watch_geography_supplied = false;
    std::vector<tripoint_abs_omt> target_footprint;
    std::vector<watch_selection_candidate> watch_candidates;
    std::vector<tripoint_abs_omt> alternate_watch_shared_route;
    int expected_stalking_minutes = -1;
    int expected_arrival_minutes = -1;
    int expected_return_minutes = -1;
    std::vector<std::string> notes;
};

struct structural_route_read {
    bool reachable = false;
    int complete_route_cost = -1;
    int max_segment_risk = 0;
    std::string summary;
    bool watch_geography_supplied = false;
    std::vector<tripoint_abs_omt> target_footprint;
    std::vector<watch_selection_candidate> watch_candidates;
    std::vector<tripoint_abs_omt> watch_shared_route;
    std::vector<tripoint_abs_omt> alternate_watch_shared_route;
    std::vector<tripoint_abs_omt> preflight_outbound_path;

    structural_route_read() = default;
    structural_route_read( bool reachable_, int complete_route_cost_, int max_segment_risk_,
                           std::string summary_, bool watch_geography_supplied_ = false,
                           std::vector<tripoint_abs_omt> target_footprint_ = {},
                           std::vector<watch_selection_candidate> watch_candidates_ = {},
                           std::vector<tripoint_abs_omt> watch_shared_route_ = {},
                           std::vector<tripoint_abs_omt> alternate_watch_shared_route_ = {} ) :
        reachable( reachable_ ), complete_route_cost( complete_route_cost_ ),
        max_segment_risk( max_segment_risk_ ), summary( std::move( summary_ ) ),
        watch_geography_supplied( watch_geography_supplied_ ),
        target_footprint( std::move( target_footprint_ ) ),
        watch_candidates( std::move( watch_candidates_ ) ),
        watch_shared_route( std::move( watch_shared_route_ ) ),
        alternate_watch_shared_route( std::move( alternate_watch_shared_route_ ) ) {}
};

// Both paths are native overmap solves; an unavailable or unqualified party
// has no clock read. Paths run from destination to origin, like the executor.
struct structural_coarse_clock_read {
    bool party_qualified = false;
    std::vector<tripoint_abs_omt> homeward_path;
    // Optional executor-waypoint route, in destination-to-origin order.
    std::vector<tripoint_abs_omt> outbound_path;
    // Per-path OMT weights in the same order, from the existing NPC route
    // reader. No weight or capable-body speed means an unknown forecast.
    std::vector<int> outbound_weights;
    std::vector<int> homeward_weights;
    int slowest_speed = 0;
};

struct structural_coarse_route_model {
    int slowest_speed = 0;
    std::function<std::optional<int>( const tripoint_abs_omt & )> terrain_weight;
};

// Unknown includes a legacy clock without price provenance or a route whose
// current terrain cannot be read.  It is never treated as an unchanged price.
std::optional<bool> structural_coarse_route_prices_changed(
    const active_outing_state &outing,
    const std::vector<std::vector<tripoint_abs_omt>> &paths,
    const structural_coarse_route_model &model );

bool bind_structural_coarse_route_clock( site_record &site,
        const structural_outing_plan &plan, const structural_coarse_clock_read &read,
        int now_minutes );
bool revise_structural_coarse_outbound_clock( site_record &site,
        const simulation_advance_cursor &cursor, const std::vector<character_id> &member_ids,
        const std::vector<std::vector<tripoint_abs_omt>> &old_paths,
        const std::vector<std::vector<tripoint_abs_omt>> &new_paths,
        const std::vector<tripoint_abs_omt> &downstream_path,
        const std::vector<tripoint_abs_omt> &homeward_path, int now_minutes,
        const structural_coarse_route_model &model,
        bool observed_party_progress = false );

// Refresh once from an authenticated current homeward route, or after a
// material change marked the previous estimate stale.
bool refresh_structural_coarse_homeward_clock( site_record &site,
        const simulation_advance_cursor &cursor, const std::vector<character_id> &member_ids,
        const std::vector<std::vector<tripoint_abs_omt>> &homeward_paths,
        int now_minutes, const structural_coarse_route_model &model,
        bool material_price_change = false );

bool mark_structural_coarse_route_stale( site_record &site,
        const simulation_advance_cursor &cursor, bool outbound_unavailable = false );

// The lead and outing keep the observed source z; a watch is selected on the
// traversable plane used by the scouts.
std::optional<tripoint_abs_omt> structural_watch_physical_target(
    const site_record &site, const structural_outing_plan &plan );

struct routine_dispatch_evaluation {
    int need = 0;
    int knowledge_gap = 0;
    int best_cheap_target = 0;
    int cadence = 0;
    int drive = 0;
    bool force_due = false;
};

struct structural_threat_read {
    int threat = 0;
    bool observed = false;
    std::string summary;
};

struct abstract_threat_detour_read {
    tripoint_abs_omt omt;
    bool passable = false;
};

struct structural_threat_observer_request {
    tripoint_abs_omt current_omt;
    int observation_window_start_minutes = -1;
    // Stationary light/smoke samples have their own fresh window; sound/movement keep the cursor.
    int signal_window_start_minutes = -1;
    std::vector<tripoint_abs_omt> visible_forward_omts;
    // Only an established exact watch binds its complete site footprint for optics.
    std::vector<tripoint_abs_omt> stationary_watch_footprint;
    std::optional<tripoint_abs_omt> retained_threat_omt;
    std::vector<std::string> retained_threat_ids;
    int retained_threat_age_minutes = -1;
    int party_power = 0;
};

struct structural_observer_visibility_read {
    int ordinary_sight_range_ms = 0;
    float weather_sight_penalty = 1.0f;
    int elevation_omt = 0;
    bool has_optic = false;
};

int structural_observer_omt_sight_range( const structural_observer_visibility_read &read );
bool structural_observer_route_is_visible( int sight_points,
        const std::vector<int> &terrain_see_costs );
int structural_observer_last_known_max_age_minutes();
bool structural_observer_route_is_retained( int sight_points,
        const std::vector<int> &terrain_see_costs, int last_known_age_minutes );
bool structural_observer_retained_threat_matches(
    const structural_threat_observer_request &request, const tripoint_abs_omt &threat_omt,
    const std::vector<std::string> &stable_threat_ids );

struct abstract_threat_read {
    // A native observer refusal is not an empty threat read. It preempts fresh
    // acquisition and assessment while the existing body owner still recovers.
    std::string observer_refusal;
    bool observed = false;
    bool overlap = false;
    bool local_reality = false;
    tripoint_abs_omt threat_omt;
    int danger_low = 0;
    int danger_high = 0;
    int visual_quality = 1;
    int uncertainty_radius_omt = 1;
    int equipment_detail = 0;
    std::vector<std::string> stable_threat_ids;
    std::vector<abstract_threat_detour_read> detours;
    std::string summary;
};

struct structural_local_zombie_read {
    character_id observer_id;
    tripoint_abs_omt source_omt;
    int inspected_monsters = 0;
    int visible_count = 0;
    int danger_low = 0;
    int danger_high = 0;
    int visual_quality = 1;
    std::vector<std::string> stable_threat_ids;
};

std::optional<structural_local_zombie_read> read_live_structural_local_zombie_observation(
    const site_record &site );
bool live_structural_observer_has_optic( const npc &observer );
int burn_live_covert_scouts();
int record_live_covert_visible_defenders();
int record_live_covert_vehicle_wealth_cues();
int record_live_covert_generation_infrastructure_cues();
int record_live_covert_cargo_handling_cues();
std::vector<response_member_power_read> live_response_member_power_reads(
    const site_record &site );
response_party_selection_result select_live_capable_response_party(
    const site_record &site, camp_report_policy policy, int danger_high );
bool fail_live_covert_scout_burned_egress( character_id member_id );
bool structural_local_zombie_candidate_is_eligible( bool alive, bool hallucination,
        bool zombie_species, bool zombie_rider, bool hostile, bool visible,
        bool source_on_route );
sortie_observation_effect record_structural_local_zombie_observation(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const structural_local_zombie_read &read, int now_minutes );

enum class structural_sound_kind {
    none,
    gunfire,
    alarm,
    explosion,
};

struct structural_signal_read {
    sortie_observation_sense sense = sortie_observation_sense::smoke;
    structural_sound_kind sound_kind = structural_sound_kind::none;
    tripoint_abs_omt source_omt;
    // Optional actual smoke geometry; old records remain unavailable. The
    // exterior component never replaces emitter/site identity or sample time.
    std::optional<tripoint_abs_ms> emitter_ms;
    std::optional<tripoint_abs_ms> observable_ms;
    // A physical stationary watch reader supplies the actual capable member.
    // Unset preserves the ordinary travel/camp reader's existing leader basis.
    character_id observer_id;
    bool physical_pair_can_share = false;
    // Producer-local source token used only to keep separately evaluated
    // emitters distinct during scoring.  It is not a player/camp identity and
    // the public observation remains the uncertain source_omt.
    std::string source_id;
    // Optical samples carry their original detection time.  The scheduler may
    // consume one later, but may not relabel it as a current observation.
    int observed_minutes = -1;
    int emitted_minutes = -1;
    int range_cap_omt = 0;
    int strength = 0;
    int confidence = 0;
    int uncertainty_radius_omt = 1;
    bool local_reality = false;
    // The producer carries the evaluated observation basis through to the
    // receipt; these are not inferred later from aggregate counters.
    int observer_sight_points = -1;
    bool line_of_sight = false;
    // A rejected physical candidate reaches the recorder solely for its
    // run-bound bounded-read receipt.  It is never eligible for lead update.
    bool rejected = false;
    std::string rejection_reason;
    std::string summary;
};

struct structural_signal_record_result {
    int sites_considered = 0;
    int active_outings_considered = 0;
    int callbacks_invoked = 0;
    int sites_recorded = 0;
    int facts_recorded = 0;
};

struct camp_signal_observer_request {
    character_id observer_id;
    tripoint_abs_omt camp_omt;
    simulation_owner owner = simulation_owner::abstract;
};

struct camp_signal_observer_resolution {
    camp_signal_observer_request request;
    std::string exclusion_reason;
};

struct camp_signal_observation_result {
    int sites_considered = 0;
    int eligible_camps = 0;
    int callbacks_invoked = 0;
    int leads_created = 0;
    int leads_refreshed = 0;
    int unchanged_reads = 0;
};

enum class abstract_threat_resolution_kind {
    none,
    deferred_to_local,
    observed_below_gate,
    withdrawal,
    wounded_pair,
    one_missing,
    all_missing,
};

struct abstract_threat_resolution {
    bool valid = false;
    bool changed = false;
    bool encounter_started = false;
    bool encounter_cleared = false;
    bool outcome_applied = false;
    abstract_threat_resolution_kind kind = abstract_threat_resolution_kind::none;
    int detour_attempts = 0;
    std::vector<std::string> notes;
};

struct structural_outing_result {
    int sites_considered = 0;
    int active_outings_considered = 0;
    int stalking_checks_processed = 0;
    int lost_interest_returns = 0;
    int arrivals_processed = 0;
    int members_returned = 0;
    std::vector<std::string> notes;
};

struct camp_intelligence_aging_result {
    int sites_considered = 0;
    int sites_cleaned = 0;
    int leads_considered = 0;
    int leads_aged = 0;
    int leads_pruned = 0;
};

struct structural_bounty_maintenance_result {
    camp_intelligence_aging_result intelligence_aging;
    structural_outing_result outing;
    structural_bounty_scan_result scan;
    int scheduler_hour = -1;
    int scheduler_cursor_before = 0;
    int scheduler_cursor_after = 0;
    int terrain_scan_cursor_before = 0;
    int terrain_scan_cursor_after = 0;
    int terrain_scan_sites_selected = 0;
    int scheduler_consider_cap = 16;
    int full_route_solve_cap = 8;
    int full_route_solves = 0;
    bool scheduler_replay_suppressed = false;
    // Diagnostic-only scheduler exits.  These are never lifecycle evidence.
    std::vector<std::string> scheduler_exit_reasons;
    int sites_considered_for_dispatch = 0;
    int dispatches_planned = 0;
    int dispatches_applied = 0;
    int dispatches_blocked = 0;
    int materialization_attempts = 0;
    int members_materialized = 0;
    int response_denials_held = 0;
    int response_rescouts_ready = 0;
    int response_decisions_abandoned = 0;
    int response_denial_rejections = 0;
    int response_materialization_attempts = 0;
    int response_members_materialized = 0;
    int response_operations_planned = 0;
    int response_operations_applied = 0;
    int response_operation_rejections = 0;
    int hostile_departures_applied = 0;
    int hostile_departure_rejections = 0;
    int dispatch_cap = 0;
    bool dispatch_cap_reached = false;
    std::vector<std::string> notes;
};

struct local_gate_input {
    int local_threat = 0;
    int local_opportunity = 0;
    int standoff_distance = 0;
    bool darkness_or_concealment = false;
    bool basecamp_or_camp_scene = false;
    bool rolling_travel_scene = false;
    bool current_exposure = false;
    bool recent_exposure = false;
    bool smoke_obscured_lead = false;
    bool smoke_on_watcher_tile = false;
    bool smoke_between_watcher_and_camp = false;
    bool local_contact_established = false;
    // Read-only provenance for the first-sight gate; these do not affect posture selection.
    bool player_contact = false;
    bool follower_sight = false;
};

struct local_gate_decision {
    bool valid = false;
    local_gate_posture posture = local_gate_posture::abort;
    int dispatch_strength = 0;
    int pressure_margin = 0;
    bool shakedown_capable = false;
    bool opens_shakedown_surface = false;
    bool combat_forward = false;
    std::vector<std::string> notes;
};

struct sight_avoid_candidate {
    tripoint_abs_ms tile;
    bool passable = true;
    bool visible_to_player = false;
    bool visible_to_camp = false;
    int cover_score = 0;
    bool smoke_obscured = false;
};

struct sight_avoid_decision {
    bool valid = false;
    bool repositions = false;
    tripoint_abs_ms destination;
    std::string reason;
    std::vector<std::string> notes;
};

struct shakedown_goods_pool {
    int player_carried_value = 0;
    int companion_carried_value = 0;
    int vehicle_carried_value = 0;
    int reachable_basecamp_value = 0;
    bool basecamp_or_camp_scene = false;
};

struct shakedown_surface {
    bool valid = false;
    std::string opening_id;
    std::string opening_summary;
    std::string bark;
    int reachable_goods_value = 0;
    int demanded_value = 0;
    bool pay_available = false;
    bool fight_available = false;
    bool includes_basecamp_inventory = false;
    bool includes_vehicle_inventory = false;
    std::vector<std::string> notes;
};

struct shakedown_outcome {
    bool paid = false;
    bool fought = false;
    bool robbed = false;
    bool searched_empty = false;
    // A completed visit can remain inconclusive without asserting emptiness.
    std::string unresolved_reason;
    bool basecamp_or_camp_scene = false;
    bool extraction_failed = false;
    int demanded_value = 0;
    int surrendered_value = 0;
    int reachable_goods_value = 0;
    int defender_losses = 0;
    int bandit_losses = 0;
};

struct shakedown_aftermath_effect {
    bool valid = false;
    bool stronger_reopen = false;
    bool cools_later_pressure = false;
    int demand_modifier_percent = 100;
    std::vector<std::string> notes;
};

struct live_signal_mark {
    std::string mark_id;
    std::string kind;
    tripoint_abs_omt source_omt;
    int observed_range_omt = 0;
    int range_cap_omt = 0;
    int strength = 0;
    int confidence = 0;
    int bounty_add = 0;
    int threat_add = 0;
    std::vector<std::string> notes;
};

struct abstract_bootstrap_result {
    int created_sites = 0;
    int recognized_tiles = 0;
};

bool is_tracked_hostile_template( const std::string &npc_template_id );
std::optional<owned_site_kind> classify_tracked_source( anchor_source_kind source_kind,
        const std::string &source_id );
hostile_site_profile profile_for_site_kind( owned_site_kind site_kind );
footprint_snapshot make_special_footprint( const std::string &special_id,
        const tripoint_abs_omt &origin,
        const std::function<std::optional<std::string>( const tripoint_abs_omt & )> &special_lookup );
std::string make_site_id( anchor_source_kind source_kind, const std::string &source_id,
                          const tripoint_abs_omt &anchor );
int abstract_roster_seed_for_site_kind( owned_site_kind site_kind );
bool register_abstract_site( world_state &state, anchor_source_kind source_kind,
                             const std::string &source_id, const tripoint_abs_omt &origin,
                             const std::function<std::optional<std::string>( const tripoint_abs_omt & )> &special_lookup,
                             int abstract_headcount = 0 );
abstract_bootstrap_result register_abstract_sites_near(
    world_state &state, const tripoint_abs_omt &center, int radius_omt,
    const std::function<std::optional<std::string>( const tripoint_abs_omt & )> &special_lookup );
bool claim_tracked_spawn( world_state &state, const std::string &npc_template_id,
                          character_id npc_id, const tripoint_abs_ms &spawn_tile,
                          const std::optional<std::string> &overmap_special_id,
                          const std::optional<std::string> &map_extra_id,
                          const std::function<std::optional<std::string>( const tripoint_abs_omt & )> &special_lookup );
bool consume_pending_native_spawn( world_state &state, const std::string &source_id,
                                   const tripoint_abs_omt &omt, const std::string &npc_template_id,
                                   const std::optional<tripoint_abs_ms> &authored_spawn = std::nullopt );
finite_resource_claim_result claim_finite_resource_units( world_state &state,
        const std::string &claimant_site_id, const tripoint_abs_omt &omt,
        const finite_resource_record &expected,
        int requested_units, const std::string &operation_id, int operation_generation,
        const std::string &application_key );
finite_resource_record finite_resource_snapshot( const world_state &state,
        const tripoint_abs_omt &omt, int undiscovered_units );
std::string finite_resource_claim_application_key( const std::string &operation_id,
        int operation_generation, const tripoint_abs_omt &omt );
bool authoritative_player_target_observation_is_local_to_basecamp(
    const tripoint_abs_omt &player_omt, const std::optional<tripoint_abs_omt> &basecamp_omt );
bool observe_authoritative_hostile_target_opportunity( world_state &state,
        const std::string &target_id, const tripoint_abs_omt &target_omt,
        const hostile_target_opportunity_evidence &evidence );
int adopt_observed_hostile_player_opportunities( world_state &state, int now_minutes,
        const std::function<bool( const site_record &,
                                  const hostile_target_opportunity_record & )> &route_available );
hostile_target_claim_result claim_hostile_target_opportunity( world_state &state,
        const std::string &target_id, const tripoint_abs_omt &target_omt, int revision,
        const std::string &operation_id, const std::string &report_key, int generation );
terminal_hostile_shakedown_replay_disposition observe_terminal_hostile_shakedown_replay(
    const world_state &state, const site_record &site,
    const terminal_hostile_shakedown_replay_identity &identity );
int camp_supply_living_total( const site_record &site );
int camp_supply_cap( const site_record &site );
bool advance_camp_supply( site_record &site, int now_minutes );
int advance_world_camp_supplies( world_state &state, int now_minutes );
routine_scout_policy_result routine_scout_policy( const site_record &site );
int routine_scout_materialization_count( const site_record &site );
bool routine_member_is_unready( const routine_member_readiness_snapshot &snapshot );
bool member_has_abstract_wound_recovery( const member_record &member, int now_minutes );
routine_scout_pair_selection_result select_routine_scout_pair( const site_record &site );
response_party_policy_result response_party_policy( const site_record &site,
        bandit_dry_run::job_template job, int requested_party_size = 0 );
response_party_selection_result select_fresh_response_party( const site_record &site,
        hostile_operation_kind operation_kind );
dispatch_plan plan_site_dispatch( const site_record &site, const tripoint_abs_omt &target_omt,
                                  const std::string &target_id );
dispatch_plan plan_site_dispatch_from_camp_map_lead( const site_record &site,
        const camp_map_lead &lead,
        const camp_map_dispatch_pressure &pressure = camp_map_dispatch_pressure() );
tripoint_abs_omt reachable_ground_dispatch_target( const site_record &site,
        const tripoint_abs_omt &target_omt );
camp_map_dispatch_decision choose_camp_map_dispatch( const site_record &site,
        const camp_map_lead &lead,
        const camp_map_dispatch_pressure &pressure = camp_map_dispatch_pressure() );
const camp_map_lead *find_camp_map_dispatch_lead_for_target( const site_record &site,
        const tripoint_abs_omt &target_omt,
        const std::string &target_id );
void normalize_camp_intelligence( site_record &site );
bool structural_lead_check_cooldown_active_for_test( const camp_map_lead &lead, int now_minutes );
camp_intelligence_aging_result advance_camp_intelligence_aging( site_record &site,
        int now_minutes );
camp_intelligence_aging_result advance_camp_intelligence_aging( world_state &state,
        int now_minutes );
structural_bounty_read classify_structural_bounty_terrain( const std::string &overmap_terrain_id );
int hostile_camp_terrain_fit( hostile_site_profile profile,
                              const std::string &terrain_fit_class );
int structural_terrain_static_risk( const std::string &terrain_fit_class );
int normalize_hostile_camp_danger_risk( int danger_high );
int normalize_hostile_camp_character_power( float deterministic_character_threat );
int hostile_response_home_reserve( int living_total );
int response_home_rally_allowance_turns( const tripoint_abs_omt &home,
                                       const tripoint_abs_omt &position, int native_speed );
int hostile_response_materialization_count( const site_record &site,
        int ready_concrete_source_members );
response_power_evaluation evaluate_response_party_power(
    camp_report_policy policy, int danger_high,
    const std::vector<int> &normalized_member_powers );
response_party_selection_result select_capable_response_party(
    const site_record &site, camp_report_policy policy, int danger_high,
    const std::vector<response_member_power_read> &member_reads );
// Current typed report evidence, shared by operation and home-rally episodes.
int raid_signal_world( const scout_report_record &report );
response_authorization_evaluation evaluate_response_authorization(
    const site_record &site, int current_minutes,
    const response_party_selection_result &selection,
    const std::vector<response_member_power_read> &member_reads );
response_denial_resolution resolve_response_authorization_denial(
    site_record &site, int current_minutes,
    const response_party_selection_result &selection,
    const std::vector<response_member_power_read> &member_reads );
int normalize_ground_bounty_opportunity( int bounty_units );
int hostile_camp_dispatch_drive( int need, int knowledge_gap, int best_cheap_target,
                                 int cadence );
int hostile_camp_routine_dispatch_threshold();
bool hostile_camp_routine_score_eligible( int score, bool retained_target );
bool hostile_camp_routine_risk_blocked( int risk );
bool hostile_camp_routine_route_risk_eligible( int risk, int max_segment_risk );
int normalize_structural_live_round_trip_cost_omt( int raw_path_cost,
        int source_node_cost, bool diagonal_departure );
routine_dispatch_evaluation evaluate_hostile_camp_routine_dispatch(
    const site_record &site, int now_minutes, int best_cheap_target );
int hostile_camp_routine_unmet_need_days( const site_record &site, int now_minutes );
int hostile_camp_routine_route_budget_omt( const site_record &site, int now_minutes );
std::string make_structural_bounty_lead_id( const std::string &site_id,
        const tripoint_abs_omt &omt, const std::string &terrain_class );
std::string make_terrain_opportunity_lead_id( const std::string &site_id,
        const tripoint_abs_omt &omt, const std::string &terrain_fit_class );
bool structural_bounty_memory_suppresses_refresh( const camp_intelligence_map &intelligence_map,
        const tripoint_abs_omt &omt, const std::string &terrain_class );
bool upsert_structural_bounty_lead( site_record &site, const tripoint_abs_omt &omt,
                                    const structural_bounty_read &read, int now_minutes );
bool upsert_terrain_opportunity_lead( site_record &site, const tripoint_abs_omt &omt,
                                      const structural_bounty_read &read, int now_minutes );
bool record_camp_resource_estimate( site_record &site, const std::string &lead_id,
                                    int estimated_units, int confidence, int observed_minutes );
structural_bounty_scan_result advance_structural_bounty_scan( world_state &state,
        int now_minutes, int scan_budget,
        const std::function<std::optional<std::string>( const tripoint_abs_omt & )> &terrain_lookup );
structural_outing_plan plan_structural_bounty_outing( const site_record &site,
        const camp_map_lead &lead, int now_minutes );
std::vector<structural_outing_plan> plan_structural_bounty_outing_candidates(
    const site_record &site, int now_minutes, bool require_exact_pair = true );
structural_outing_plan plan_structural_bounty_outing( const site_record &site, int now_minutes );
structural_outing_plan plan_frontier_outing( const site_record &site, int now_minutes );
// Refine the canonical plan with actual production route and watch geography.
bool refine_structural_outing_route( const site_record &site, int now_minutes,
                                     const structural_route_read &read, structural_outing_plan &plan );
bool apply_structural_bounty_outing_plan( site_record &site, const structural_outing_plan &plan,
        int now_minutes );
std::optional<int> release_matching_external_reservation( site_record &site,
        const std::string &expected_activity_id, int expected_generation,
        const std::string &summary );
bool invalidate_site_origin( site_record &site, origin_disposition disposition,
                             int current_minutes, const std::string &summary );
bool request_origin_recall( site_record &site,
                            const simulation_advance_cursor &expected_cursor,
                            bool physical_signal, int current_minutes,
                            const std::string &summary );
bool is_unconfirmed_legacy_player_sortie( const site_record &site );
bool return_unconfirmed_legacy_player_sortie( site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes );
origin_loss_resolution_effect resolve_origin_loss_return( site_record &site,
        const std::string &expected_activity_id, int expected_generation,
        const std::vector<active_member_observation> &observations,
        int current_minutes, const std::string &summary );
std::optional<int> release_structural_outing_reservation( site_record &site,
        const std::string &expected_activity_id, int expected_generation,
        const std::string &summary );
int structural_outing_party_power( const site_record &site );
// Terrain exploration visits its outer target directly; it has no surveillance ring.
bool structural_outing_uses_frontier_route( const active_outing_state &outing );
bool structural_outing_is_physical_scavenge( const active_outing_state &outing );
bool structural_outing_travels_to_target( const active_outing_state &outing );
// Validate the owning route/cursor before either native order retention or pair arrival.
bool structural_direct_arrival_order_is_current(
    const site_record &site, const simulation_advance_cursor &expected_cursor, int current_minutes );
// Read-only provenance for an unconsumed signal watch, including its current lead.
bool structural_watch_arrival_order_is_current(
    const site_record &site, const simulation_advance_cursor &expected_cursor, int current_minutes );
local_handoff_commit_result complete_structural_direct_arrival(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    int current_minutes, const std::vector<local_route_arrival_member_read> &member_reads );
local_handoff_commit_result complete_structural_frontier_arrival(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    int current_minutes, const std::vector<local_route_arrival_member_read> &member_reads );
abstract_threat_resolution resolve_structural_abstract_threat( site_record &site,
        const tripoint_abs_omt &current_omt, const abstract_threat_read &read,
        int now_minutes );
structural_outing_result advance_structural_bounty_outings( world_state &state, int now_minutes,
        const std::function<structural_threat_read( const site_record &, const camp_map_lead & )>
        &threat_lookup,
        const std::function<abstract_threat_read( const site_record &, const active_outing_state &,
                const structural_threat_observer_request & )> &abstract_threat_lookup = {},
        const std::function<std::vector<structural_signal_read>( const site_record &,
                const active_outing_state &,
                const structural_threat_observer_request & )> &signal_lookup = {},
        const std::function<bool( const site_record &, const site_record & )> &projection_commit = {} );
structural_signal_record_result record_structural_signal_observations( world_state &state,
        int now_minutes,
        const std::function<std::vector<structural_signal_read>( const site_record &,
                const active_outing_state &,
                const structural_threat_observer_request & )> &signal_lookup );
// Significant physical signals are one-shot.  When a structural pair is loaded at its
// observation position, preserve a valid read on that pair before the ordinary abstract
// cadence decides whether it changes travel or dispatch.
structural_signal_record_result record_local_structural_signal_observations( world_state &state,
        int now_minutes,
        const std::function<std::vector<structural_signal_read>( const site_record &,
                const active_outing_state &,
                const structural_threat_observer_request & )> &signal_lookup,
        const std::function<bool( const site_record &, const site_record & )> &projection_commit = {} );
camp_signal_observation_result record_staffed_camp_signal_observations( world_state &state,
        int now_minutes,
        const std::function<std::vector<structural_signal_read>( const site_record &,
                const camp_signal_observer_request & )> &signal_lookup,
        const std::function<camp_signal_observer_resolution( world_state &,
                std::size_t )> &observer_resolver = {} );
sortie_observation_effect record_physically_observed_player_opportunity(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const character_id &observer_id, const std::string &target_id,
    const tripoint_abs_omt &observer_omt, const tripoint_abs_omt &target_omt,
    int opportunity_revision, int now_minutes );
structural_bounty_maintenance_result advance_structural_bounty_maintenance( world_state &state,
        int now_minutes, int scan_budget, int dispatch_cap,
        const std::function<std::optional<std::string>( const tripoint_abs_omt & )> &terrain_lookup,
        const std::function<structural_threat_read( const site_record &, const camp_map_lead & )>
        &threat_lookup,
        const std::function<structural_route_read( const site_record &,
                const structural_outing_plan & )> &route_lookup = {},
        const std::function<abstract_threat_read( const site_record &, const active_outing_state &,
                const structural_threat_observer_request & )> &abstract_threat_lookup = {},
        const std::function<std::vector<structural_signal_read>( const site_record &,
                const active_outing_state &,
                const structural_threat_observer_request & )> &signal_lookup = {},
        const std::function<int( world_state &, std::size_t )> &materialize_for_dispatch = {},
        const std::function<std::vector<response_member_power_read>( const site_record & )>
        &response_member_read_lookup = {},
        const std::function<int( world_state &, std::size_t )> &materialize_for_response = {},
        const std::function<std::optional<canonical_hostile_operation_route>(
            const site_record & )> &hostile_route_lookup = {},
        const std::function<bool( site_record &, const authorized_hostile_operation_plan & )>
        &hostile_operation_apply = {},
        const std::function<bool( const site_record &, const site_record & )> &projection_commit = {},
        const std::set<std::string> &deferred_dispatch_site_ids = {},
        const std::function<structural_coarse_clock_read( const site_record &,
                const structural_outing_plan & )> &coarse_clock_lookup = {},
        const std::function<bool( world_state &, std::size_t )> &prepare_home_admission = {} );
std::string render_structural_bounty_maintenance_report(
    const structural_bounty_maintenance_result &result );
std::string render_evidence_debug_report( const world_state &state, int current_minutes );
bool apply_dispatch_plan( site_record &site, const dispatch_plan &plan );
local_gate_decision choose_local_gate_posture( const site_record &site,
        const local_gate_input &input );
// A normal shakedown negotiates on the first eligible sight of either the
// player or a nearby follower.  Rolling travel remains the explicit ambush
// exception.
bool normal_shakedown_first_sight_requires_parley( bool player_contact,
        bool follower_sight, bool rolling_travel_scene );
std::optional<int> target_footprint_watch_distance(
    const tripoint_abs_omt &observer_omt,
    const std::vector<tripoint_abs_omt> &target_footprint );
// Ordinary route footing stays at least two OMT from the target, including
// travel to a farther fallback watch.  Watch geometry is independent.
// An exposed scout still uses the full watch distance for withdrawal.
std::optional<int> covert_scout_travel_minimum_target_distance(
    const active_outing_state &outing );
std::optional<tripoint_abs_omt> nearest_target_footprint_omt(
    const tripoint_abs_omt &observer_omt,
    const std::vector<tripoint_abs_omt> &target_footprint );
watch_selection_result select_exact_watch_ring_candidate(
    const std::vector<tripoint_abs_omt> &target_footprint,
    const std::vector<watch_selection_candidate> &candidates );
watch_selection_result select_watch_ring_candidate(
    const std::vector<tripoint_abs_omt> &target_footprint,
    const std::vector<watch_selection_candidate> &candidates );
watch_selection_result select_alternate_watch_ring_candidate(
    const std::vector<tripoint_abs_omt> &target_footprint,
    const std::vector<watch_selection_candidate> &candidates,
    const tripoint_abs_omt &selected_watch_omt );
bool structural_watch_route_avoids_target_footprint(
    const std::vector<tripoint_abs_omt> &route,
    const std::vector<tripoint_abs_omt> &target_footprint );
std::vector<tripoint_abs_omt> make_structural_watch_shared_route(
    const tripoint_abs_omt &anchor, const tripoint_abs_omt &watch_omt,
    const std::vector<tripoint_abs_omt> &reverse_path,
    const std::vector<tripoint_abs_omt> &target_footprint );
bool structural_watch_shared_route_is_canonical(
    const std::vector<tripoint_abs_omt> &route,
    const tripoint_abs_omt &anchor, const tripoint_abs_omt &watch_omt,
    const std::vector<tripoint_abs_omt> &target_footprint );
structural_watch_geography_read read_structural_watch_geography(
    const std::vector<tripoint_abs_omt> &target_footprint,
    const tripoint_abs_omt &route_origin,
    const std::function<structural_watch_terrain_read( const tripoint_abs_omt &,
            const std::vector<tripoint_abs_omt> & )> &terrain_lookup,
    const std::function<structural_watch_route_read( const tripoint_abs_omt & )> &route_lookup );
structural_watch_route_apply_result apply_structural_watch_route_selection(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const std::vector<tripoint_abs_omt> &target_footprint,
    const std::vector<watch_selection_candidate> &candidates,
    const std::vector<tripoint_abs_omt> &alternate_watch_shared_route = {} );
bool remember_scout_watch_interruption(
    site_record &site, const simulation_advance_cursor &cursor,
    const std::string &cause, int current_minutes );
bool refresh_interrupted_scout_watch_route(
    site_record &site, const simulation_advance_cursor &cursor,
    const structural_route_read &read, int current_minutes );
watch_selection_result select_scout_watch_candidate(
    const site_record &site, const std::string &lead_id,
    const std::vector<tripoint_abs_omt> &footprint,
    const std::vector<watch_selection_candidate> &candidates, int current_minutes );
bool local_elevated_signal_watch_recovery_needed( const site_record &site );
structural_watch_route_apply_result recover_local_elevated_signal_watch(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const structural_route_read &read,
    const std::vector<local_route_arrival_member_read> &member_reads,
    int current_minutes );
int ordinary_scout_watch_standoff_omt();
int minimum_hold_off_standoff_omt();
tripoint_abs_omt choose_hold_off_standoff_goal( const tripoint_abs_omt &site_anchor,
        const tripoint_abs_omt &player_omt, int requested_distance );
bool hot_defended_doorstep_blocks_pickup( const site_record &site,
        const local_gate_input &input, const local_gate_decision &decision,
        const character_id &member_id );
int ordinary_scout_sortie_limit_minutes();
sight_avoid_decision choose_sight_avoid_reposition( const tripoint_abs_ms &current_tile,
        bool current_exposure, bool recent_exposure,
        const std::vector<sight_avoid_candidate> &candidates, bool current_smoke_obscured = false );
// Current unresolved member duty, independent of local/abstract motor ownership.
// A cursor alone, a historical reservation or an arbitrary destination is not duty.
const site_record *active_operation_duty_site_for( const world_state &state,
        character_id npc_id );
bool structural_admission_lease_matches( const site_record &site, character_id npc_id,
                                         const std::string &activity_id, int generation,
                                         int handoff_epoch, int lease_minutes );
std::optional<simulation_advance_cursor> current_external_simulation_cursor(
    const site_record &site );
// Begin an identity-bound per-body physical admission without transferring
// the pair's mission lease. The caller must authenticate actual native bodies.
bool begin_structural_admission( site_record &site,
                                 const simulation_advance_cursor &expected_cursor );
local_handoff_commit_result stage_structural_admission_member(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    character_id id, const tripoint_abs_ms &holding_position,
    const std::function<bool( const structural_admission_member & )> &bind,
    const std::function<void( const structural_admission_member & )> &rollback );
local_projection_reconciliation_result reconcile_loaded_local_projections(
    world_state &state, const std::vector<local_projection_claim> &claims,
    std::vector<character_id> *retired_stale_leases = nullptr,
    std::vector<character_id> *refreshed_local_leases = nullptr );
// A rejected saved claim blocks only operations identified by its site or actor.
// An unattributable claim keeps the conservative whole-world quarantine.
void quarantine_loaded_local_projection_claims( world_state &state,
        const std::vector<local_projection_claim> &claims );
bool note_active_sortie_started( site_record &site,
                                 const simulation_advance_cursor &expected_cursor,
                                 int current_minutes );
// Per-turn proximity observation: unchanged committed contacts do not request a transition.
bool observe_active_sortie_local_contact( site_record &site,
        const simulation_advance_cursor &expected_cursor,
        character_id contact_member_id, int current_minutes );
bool note_active_sortie_local_contact( site_record &site,
                                       const simulation_advance_cursor &expected_cursor,
                                       character_id contact_member_id, int current_minutes );
sortie_observation_effect record_active_sortie_observations( site_record &site,
        const simulation_advance_cursor &expected_cursor,
        const std::vector<sortie_observation> &observations, int current_minutes );
sortie_observation_effect record_active_typed_observations( site_record &site,
        const simulation_advance_cursor &expected_cursor, character_id observer_id,
        int expected_target_revision, const std::vector<sortie_observation> &observations,
        int current_minutes );
scout_assessment_state summarize_normal_scout_assessment(
    const active_outing_state &outing );
int scout_assessment_unknown_slots( int certainty );
scout_assessment_result advance_structural_scout_assessment(
    site_record &site, const std::string &expected_activity_id,
    int expected_generation, int expected_target_revision, int current_minutes );
bool scout_assessment_readiness_after_certainty(
    scout_assessment_threshold_class threshold_class, bool readiness_latched,
    int certainty );
simulation_owner_transition_result transition_external_simulation_owner( site_record &site,
        const std::string &expected_activity_id, int expected_generation,
        simulation_owner expected_owner, simulation_owner next_owner,
        int expected_handoff_epoch, int expected_last_advanced_minutes,
        int current_minutes );
simulation_owner_transition_result advance_external_simulation( site_record &site,
        const std::string &expected_activity_id, int expected_generation,
        simulation_owner expected_owner, int expected_handoff_epoch,
        int expected_last_advanced_minutes, int expected_covert_egress_revision,
        int current_minutes );
local_handoff_plan plan_local_pair_handoff( const site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes,
        const std::vector<local_handoff_member_read> &member_reads );
local_handoff_preflight preflight_local_pair_handoff( const site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes,
        const std::vector<local_handoff_member_read> &member_reads );
local_handoff_commit_result commit_local_pair_handoff( site_record &site,
        const local_handoff_plan &plan,
        const std::function<bool( const local_handoff_member_snapshot & )> &bind_member,
        const std::function<void( const local_handoff_member_snapshot & )> &rollback_member );
local_dematerialization_plan plan_local_pair_dematerialization( const site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes,
        const std::vector<local_dematerialization_member_read> &member_reads,
        const sortie_cargo &cargo );
local_handoff_commit_result commit_local_pair_dematerialization( site_record &site,
        const local_dematerialization_plan &plan,
        const std::function<bool( const local_handoff_member_snapshot & )> &quiesce_member,
        const std::function<void( const local_handoff_member_snapshot & )> &rollback_member );
bool begin_abstract_pair_homeward_resume( site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes,
        const std::vector<local_abstract_resume_progress_read> &member_reads );
// The next canonical arrival point still owned by a retained physical sortie.
std::optional<tripoint_abs_omt> retained_abstract_arrival_destination(
    const active_outing_state &outing );
// Validate the complete next snapshot before invoking the preflighted native
// motor. Its callback must commit all surviving actors without refusal.
bool record_local_pair_abstract_resume_progress( site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes,
        const std::vector<local_abstract_resume_progress_read> &member_reads,
        const std::function<void()> &commit_members = {} );
bool structural_return_receipt_is_authenticated( const site_record &site,
        const structural_member_return_receipt &receipt, int now_minutes );
bool record_structural_member_physical_return( site_record &site,
        const simulation_advance_cursor &expected_cursor, character_id member_id,
        const tripoint_abs_omt &returned_omt, int current_minutes,
        const std::optional<tripoint_abs_ms> &returned_position = std::nullopt );
local_handoff_commit_result start_local_pair_alternate_watch_reposition(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    int current_minutes );
local_handoff_commit_result abort_local_pair_alternate_watch_reposition(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    int current_minutes,
    std::string_view reason = "alternate watch route aborted" );
local_alternate_watch_reposition_plan plan_local_pair_alternate_watch_reposition(
    const site_record &site, const simulation_advance_cursor &expected_cursor,
    int current_minutes, const std::vector<local_alternate_watch_member_read> &member_reads );
local_handoff_commit_result commit_local_pair_alternate_watch_reposition(
    site_record &site, const local_alternate_watch_reposition_plan &plan,
    const std::function<bool( const local_handoff_member_snapshot & )> &quiesce_member,
    const std::function<void( const local_handoff_member_snapshot & )> &rollback_member );
local_handoff_commit_result commit_loaded_local_pair_alternate_watch_reposition(
    site_record &site, const local_alternate_watch_reposition_plan &plan );
// Commit actual assigned pair arrival for local or abstract ownership. This
// reconciles route mirrors and starts assessment at the validated current minute.
local_handoff_commit_result commit_scout_pair_watch_arrival(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    int current_minutes, const std::vector<local_route_arrival_member_read> &member_reads );
bool record_local_pair_member_death( site_record &site,
                                     const simulation_advance_cursor &expected_cursor,
                                     character_id member_id,
                                     const tripoint_abs_ms &death_position,
                                     int current_minutes );
// Native cleanup commits the casualty and its surviving NPC projection copies
// together, before the dead physical actor is removed from the game.
bool record_live_local_pair_member_death( site_record &site,
        const simulation_advance_cursor &expected_cursor,
        character_id member_id,
        const tripoint_abs_ms &death_position,
        int current_minutes );
bool reconcile_local_pair_casualties( site_record &site,
                                      const simulation_advance_cursor &expected_cursor,
                                      const std::vector<local_pair_casualty_read> &reads,
                                      int current_minutes );
local_cohesion_plan plan_local_pair_cohesion( const site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes,
        const std::vector<local_cohesion_member_read> &member_reads );
bool commit_local_pair_cohesion( site_record &site, const local_cohesion_plan &plan,
                                 bool route_attempted, bool route_failed );
bool claim_local_pair_site_ownership( const site_record &site,
                                      std::set<character_id> &claimed_members );
std::map<character_id, tripoint_abs_ms> local_pair_assembly_orders(
    const active_outing_state &outing );
// A loaded pair owns native travel from its actual home positions; no route
// arrival or field observation has been earned at this boundary.
bool local_pair_initial_departure_is_bound( const active_outing_state &outing );
int local_pair_cohesion_radius();
std::set<character_id> local_pair_homeward_travel_ids( const world_state &state );
std::map<character_id, tripoint_abs_omt> local_pair_alternate_watch_travel_destinations(
    const world_state &state );
std::map<character_id, tripoint_abs_omt> local_pair_ingress_travel_destinations(
    const world_state &state );
bool is_valid_scout_phase_transition( scout_phase previous_phase, scout_phase next_phase );
scout_phase scout_phase_after_burned_evacuation( bool concealed_rally_reached );
bool scout_phase_requires_homeward_only( scout_phase phase );
bool active_outing_requires_homeward_routing( const active_outing_state &outing );
scout_phase_transition_result transition_active_scout_phase( site_record &site,
        const simulation_advance_cursor &expected_cursor, scout_phase expected_phase,
        scout_phase next_phase, int current_minutes,
        std::string_view reason = "explicit phase transition" );
bool is_valid_camp_decision_transition( camp_decision_state previous_state,
                                        camp_decision_state next_state );
camp_decision_transition_result accept_current_scout_report_for_assessment( site_record &site );
camp_decision_transition_result transition_camp_decision_state( site_record &site,
        camp_decision_state expected_state, camp_decision_state next_state,
        int expected_report_revision, int expected_report_generation, int current_minutes,
        int next_eligible_minutes, const std::string &reason );
bool is_valid_hostile_operation_phase_transition( hostile_operation_phase previous_phase,
        hostile_operation_phase next_phase );
hostile_operation_transition_result transition_hostile_operation_phase( site_record &site,
        const simulation_advance_cursor &expected_cursor,
        hostile_operation_phase expected_phase, hostile_operation_phase next_phase,
        int current_minutes, const std::string &reason,
        bool allow_same_minute_committed_return = false );
bool record_hostile_operation_approach_progress( site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes );
hostile_operation_plan plan_hostile_operation( const site_record &site,
        hostile_operation_kind operation_kind, const std::vector<tripoint_abs_omt> &route,
        const tripoint_abs_omt &rally_omt, int current_minutes );
authorized_hostile_operation_plan plan_hostile_operation_with_authorized_response(
    const site_record &site,
    hostile_operation_kind operation_kind, const response_party_selection_result &selection,
    const std::vector<tripoint_abs_omt> &route, const tripoint_abs_omt &rally_omt,
    int current_minutes );
std::optional<canonical_hostile_operation_route> canonicalize_hostile_operation_route(
    const std::vector<tripoint_abs_omt> &target_to_origin_path,
    const tripoint_abs_omt &anchor, const tripoint_abs_omt &target_omt );
std::optional<canonical_hostile_operation_route> canonicalize_hostile_operation_route(
    const std::vector<tripoint_abs_omt> &approach_to_origin_path,
    const tripoint_abs_omt &anchor, const tripoint_abs_omt &approach_omt,
    const tripoint_abs_omt &reported_target_omt );
bool apply_hostile_operation_plan( site_record &site, const hostile_operation_plan &plan );
bool apply_hostile_operation_plan_with_authorized_response( site_record &site,
        const authorized_hostile_operation_plan &authorized_plan );
bool scout_sortie_should_return_home( const site_record &site, int current_minutes,
                                      int sortie_limit_minutes );
shakedown_surface build_shakedown_surface( const site_record &site, const local_gate_input &input,
        const local_gate_decision &decision, const shakedown_goods_pool &goods_pool );
shakedown_aftermath_effect apply_shakedown_outcome( site_record &site,
        const shakedown_outcome &outcome );
bool apply_terminal_hostile_shakedown_aftermath( world_state &state, site_record &site,
        const std::string &expected_activity_id, int expected_generation );
// Supported ongoing Fight outcomes, with the current operation/phase identity.
bool hostile_shakedown_combat_is_ongoing( const site_record &site );
bool begin_shakedown_basecamp_defender_observation( site_record &site,
        const simulation_advance_cursor &expected_cursor,
        const std::vector<character_id> &defender_ids, int current_minutes );
shakedown_aftermath_effect apply_shakedown_basecamp_defender_observation( site_record &site,
        const simulation_advance_cursor &expected_cursor,
        const std::vector<character_id> &confirmed_death_ids, int current_minutes );
bool mark_shakedown_reopen_used( site_record &site );
enum class hostile_operation_player_relationship {
    none,
    shakedown_parley,
    combat_released,
    paid_departure,
};
hostile_operation_player_relationship hostile_operation_player_relationship_for(
    const world_state &state, character_id npc_id );
hostile_operation_player_relationship hostile_operation_player_relationship_for(
    const world_state &state, character_id npc_id, const site_record **matched_site );
bool release_shakedown_combat_on_player_attack( world_state &state, character_id npc_id );
bool is_active_shakedown_parley_member( const world_state &state, character_id npc_id );
// A local committed raid, or a shakedown whose Fight branch has been activated,
// owns this unresolved NPC's immediate action choices.
bool is_active_local_assault_member( const site_record &site, character_id npc_id );
const site_record *active_local_assault_site_for( const world_state &state, character_id npc_id );
const site_record *active_hostile_withdrawal_site_for( const world_state &state,
        character_id npc_id );
struct covert_scout_relationship_read {
    scout_phase phase = scout_phase::assembling;
    std::vector<tripoint_abs_omt> target_footprint;
    tripoint_abs_omt egress_omt;
    int minimum_target_distance = -1;
    std::vector<tripoint_abs_omt> forbidden_route_omts;
    bool ordinary_homeward_local_reentry = false;
};
struct covert_scout_member_acquire_read {
    character_id npc_id;
    tripoint_abs_omt position;
    bool position_known = false;
    bool returning_home = false;
    bool mutual_target_visibility = false;
    bool mutual_target_visibility_evaluated = false;
};
struct covert_scout_burn_read {
    character_id npc_id;
    tripoint_abs_omt position;
    bool present = false;
    std::string target_observer_id;
    tripoint_abs_omt target_observer_position;
    bool target_saw_scout = false;
    bool scout_saw_target = false;
    std::vector<tripoint_abs_omt> perceived_target_observer_positions;
    struct visible_defender_read {
        std::string stable_id;
        tripoint_abs_omt position;
        int normalized_power = 0;
        int equipment_detail = 0;
        std::optional<tripoint_abs_ms> actual_position = std::nullopt;
    };
    std::vector<visible_defender_read> visible_defenders;
};
sortie_observation_effect record_covert_visible_defender_observations(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    character_id observer_id, const tripoint_abs_omt &observer_position,
    const std::vector<covert_scout_burn_read::visible_defender_read> &visible_defenders,
    int current_minutes, bool physical_pair_can_share = false );
struct covert_vehicle_wealth_read {
    tripoint_abs_ms origin;
    std::vector<tripoint_abs_ms> ordinarily_visible_occupied_points;
};
int covert_vehicle_wealth_cue_cap();
sortie_observation_effect record_covert_vehicle_wealth_observations(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    character_id observer_id, const tripoint_abs_omt &observer_position,
    const std::vector<covert_vehicle_wealth_read> &vehicles, int current_minutes );
struct covert_generation_infrastructure_read {
    tripoint_abs_ms appliance_origin;
    tripoint_abs_ms generation_part_position;
};
int covert_generation_infrastructure_cue_cap();
sortie_observation_effect record_covert_generation_infrastructure_observations(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    character_id observer_id, const tripoint_abs_omt &observer_position,
    const std::vector<covert_generation_infrastructure_read> &installations,
    int current_minutes );
struct covert_cargo_handling_read {
    character_id handler_id;
    tripoint_abs_omt position;
};
int covert_cargo_handling_cue_cap();
sortie_observation_effect record_covert_cargo_handling_observations(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    character_id observer_id, const tripoint_abs_omt &observer_position,
    const std::vector<covert_cargo_handling_read> &handlers, int current_minutes );
int covert_scout_burn_observer_cap();
int covert_visible_defender_read_cap();
int covert_scout_egress_route_omt_cap();
struct covert_scout_egress_candidate {
    tripoint_abs_omt omt;
    bool reachable = false;
    bool concealed = false;
    bool hard_danger = false;
    int soft_danger = 0;
    int route_cost = -1;
    std::vector<tripoint_abs_omt> route_omts;

    covert_scout_egress_candidate() = default;
    covert_scout_egress_candidate( const tripoint_abs_omt &candidate_omt,
                                   bool candidate_reachable, bool candidate_concealed,
                                   bool candidate_hard_danger, int candidate_soft_danger,
                                   int candidate_route_cost,
                                   const std::vector<tripoint_abs_omt> &candidate_route_omts = {} ) :
        omt( candidate_omt ), reachable( candidate_reachable ), concealed( candidate_concealed ),
        hard_danger( candidate_hard_danger ), soft_danger( candidate_soft_danger ),
        route_cost( candidate_route_cost ),
        route_omts( candidate_route_omts.empty() && candidate_reachable ?
                    std::vector<tripoint_abs_omt> {
        candidate_omt
    } : candidate_route_omts ) {}
};
enum class covert_scout_burn_result {
    rejected,
    unchanged,
    applied,
};
struct covert_scout_burn_effect {
    covert_scout_burn_result result = covert_scout_burn_result::rejected;
    character_id observer_id;
    std::string target_observer_id;
    tripoint_abs_omt burn_origin_omt;
    tripoint_abs_omt egress_omt;
    tripoint_abs_omt rally_omt;
};
enum class local_structural_watch_exit_kind {
    none,
    hard_danger_return,
    hard_danger_unreachable,
};
struct local_structural_watch_exit_plan {
    bool applicable = false;
    bool valid = false;
    local_structural_watch_exit_kind kind = local_structural_watch_exit_kind::none;
    simulation_advance_cursor expected_cursor;
    std::string expected_site_id;
    int expected_target_revision = 0;
    std::vector<character_id> expected_member_ids;
    tripoint_abs_omt expected_watch_omt;
    active_outing_state next_outing;
    std::vector<active_member_observation> unreachable_observations;
    int committed_minutes = -1;
};
enum class covert_scout_egress_failure_result {
    rejected,
    retried,
    exhausted,
};
struct covert_scout_egress_failure_effect {
    covert_scout_egress_failure_result result = covert_scout_egress_failure_result::rejected;
    tripoint_abs_omt failed_egress_omt;
    tripoint_abs_omt egress_omt;
};
std::optional<covert_scout_relationship_read> read_active_covert_scout_member(
    const world_state &state, character_id npc_id );
// Active local camp membership for native perception; never grants a movement action.
std::optional<hostile_site_profile> active_local_camp_member_profile(
    const world_state &state, character_id npc_id );
std::optional<covert_scout_relationship_read> read_active_covert_scout_homeward_member(
    const world_state &state, character_id npc_id );
bool is_active_covert_scout_member( const world_state &state, character_id npc_id );
std::optional<covert_scout_egress_candidate> select_covert_scout_egress(
    const tripoint_abs_omt &burn_origin,
    const std::vector<tripoint_abs_omt> &target_footprint,
    const std::vector<covert_scout_egress_candidate> &candidates,
    const std::optional<tripoint_abs_omt> &route_floor_origin = std::nullopt );
bool covert_scout_egress_route_respects_retry_memory(
    const active_outing_state &outing, const tripoint_abs_omt &member_start,
    const std::vector<tripoint_abs_omt> &route, bool current_route_failed );
covert_scout_burn_effect apply_covert_scout_burn(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const std::vector<covert_scout_burn_read> &member_reads,
    const std::vector<covert_scout_egress_candidate> &egress_candidates,
    int current_minutes,
    const std::optional<structural_local_zombie_read> &danger_read = std::nullopt );
local_structural_watch_exit_plan plan_local_structural_watch_exit(
    const site_record &site, const simulation_advance_cursor &expected_cursor,
    const std::vector<covert_scout_burn_read> &member_reads,
    const std::vector<covert_scout_egress_candidate> &egress_candidates,
    const structural_local_zombie_read &danger_read, int current_minutes,
    bool home_routes_ready,
    const std::vector<active_member_observation> &unreachable_observations = {} );
local_handoff_commit_result commit_local_structural_watch_exit(
    site_record &site, const local_structural_watch_exit_plan &plan,
    const std::function<bool( character_id )> &prepare_member,
    const std::function<void( character_id )> &rollback_member );
bool complete_covert_scout_burned_egress(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const std::vector<covert_scout_member_acquire_read> &member_reads,
    int current_minutes );
covert_scout_egress_failure_effect resolve_covert_scout_burned_egress_failure(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const std::vector<covert_scout_egress_candidate> &egress_candidates,
    int current_minutes );
bool abandon_covert_scout_unreachable_return(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const std::vector<active_member_observation> &observations,
    int current_minutes );
bool covert_scout_party_cleared_target_acquire_range(
    const active_outing_state &outing,
    const std::vector<covert_scout_member_acquire_read> &member_reads );
bool release_covert_cohesion_abort_after_target_clear(
    site_record &site, const simulation_advance_cursor &expected_cursor,
    const std::vector<covert_scout_member_acquire_read> &member_reads );
std::string render_empty_site_retirement_report( const site_record &site );
int retire_empty_hostile_sites( world_state &state, std::vector<std::string> *reports = nullptr );
bool apply_return_packet( site_record &site, const bandit_pursuit_handoff::return_packet &packet );
scout_resolution_effect apply_active_scout_observations( site_record &site,
        const simulation_advance_cursor &expected_cursor,
        const std::vector<active_member_observation> &observations, int current_minutes );
std::optional<bandit_pursuit_handoff::return_packet> resolve_active_group_aftermath(
    const site_record &site, const std::vector<active_member_observation> &observations );
bool update_member_state( site_record &site, character_id npc_id, member_state new_state,
                          const std::string &summary );
bool record_matching_external_outing_casualty( site_record &site,
        const std::string &expected_activity_id, int expected_generation,
        character_id npc_id, member_state casualty_state, int current_minutes,
        const std::string &summary,
        std::optional<tripoint_abs_ms> observed_position = std::nullopt );
bool reconcile_matching_hostile_operation_deaths( site_record &site,
        const simulation_advance_cursor &expected_cursor,
        const std::vector<character_id> &dead_member_ids, int current_minutes,
        const std::string &summary );
bool begin_matching_hostile_shakedown_combat( site_record &site,
        const simulation_advance_cursor &expected_cursor, int current_minutes,
        const std::string &summary );
bool record_active_outing_casualty( site_record &site,
                                    const simulation_advance_cursor &expected_cursor,
                                    character_id npc_id,
                                    member_state casualty_state, int current_minutes,
                                    const std::string &summary );
bool upsert_camp_map_lead( site_record &site, camp_map_lead lead );

std::string to_string( anchor_source_kind source_kind );
std::string to_string( owned_site_kind site_kind );
std::string to_string( hostile_site_profile profile );
std::string to_string( member_state state );
std::string to_string( origin_disposition disposition );
std::string to_string( active_member_observation_state state );
std::string to_string( local_gate_posture posture );
std::string to_string( camp_lead_kind kind );
std::string to_string( camp_lead_origin origin );
std::string to_string( camp_lead_status status );
std::string to_string( outing_kind kind );
std::string to_string( structural_watch_kind kind );
std::string to_string( simulation_owner owner );
std::string to_string( scout_phase phase );
std::string to_string( sortie_observation_kind kind );
std::string to_string( camp_decision_state state );
std::string to_string( camp_report_policy policy );
std::string to_string( hostile_operation_kind kind );
std::string to_string( hostile_operation_phase phase );
std::string render_local_gate_report( const site_record &site, const local_gate_input &input,
                                      const local_gate_decision &decision );

// Read-only native semantic evidence for the local gate.  This is intentionally
// separate from gameplay mutation so the harness can bind the decision to the
// exact operation and actor identities that produced it.
std::string render_local_gate_semantic_event( const site_record &site,
        const local_gate_input &input, const local_gate_decision &decision,
        const std::string &run_id, int game_minutes, int game_turn );
void record_local_gate_semantic_event( const site_record &site,
                                       const local_gate_input &input, const local_gate_decision &decision );
std::string render_shakedown_surface_report( const site_record &site,
        const shakedown_surface &surface );
} // namespace bandit_live_world
