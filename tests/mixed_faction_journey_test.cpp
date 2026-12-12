// Connected load and play regression for the McWilliams mixed-faction fixture.
// Use a disposable installed world. The native UI and the gameplay owners consume
// every request. An unexpected encounter remains observable as a failed journey.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "avatar.h"
#include "avatar_action.h"
#include "bandit_live_world.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "current_map.h"
#include "do_turn.h"
#include "game.h"
#include "game_constants.h"
#include "imgui/imgui.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "mapbuffer.h"
#include "npc.h"
#include "options_helpers.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "point.h"
#include "raid_decision_trace.h"
#include "rng.h"
#include "semantic_surface.h"
#include "translations.h"
#include "type_id.h"
#include "worldfactory.h"

static const string_id<npc_template> npc_template_bandit( "bandit" );
static const trait_id trait_DEBUG_NODMG( "DEBUG_NODMG" );

namespace
{

using namespace bandit_live_world;

void issue_party( site_record *bandit, const std::vector<character_id> &original_ids )
{
    const int count = static_cast<int>( original_ids.size() );
    const hostile_operation_state staged = bandit->active_hostile_operation;
    const int minute = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    REQUIRE( minute == 8159 );
    REQUIRE( staged.phase == hostile_operation_phase::outbound );
    REQUIRE( bandit->living_total == 12 );
    REQUIRE( bandit->supply_units == 84 );
    // Reissue just the variant party from the same physical home roster. The
    // transform's supplied operation only identifies the common source and route.
    bandit->active_hostile_operation = {};
    bandit->next_outing_generation = staged.reservation.generation;
    bandit->camp_decision.last_transition_minutes = minute - 1;
    for( const character_id id : staged.reservation.member_ids ) {
        auto *member = bandit->find_member( id );
        REQUIRE( member );
        member->state = member_state::at_home;
    }
    const auto reads = live_response_member_power_reads( *bandit );
    REQUIRE( reads.size() == 12 );
    int &danger = bandit->current_scout_report.assessment.danger_high;
    const int common_danger = danger;
    const camp_report_policy policy = bandit->current_scout_report.action_policy;
    response_party_selection_result selection;
    for( danger = common_danger; danger <= 200; ++danger ) {
        selection = select_capable_response_party( *bandit, policy, danger, reads );
        if( selection.eligible && selection.party_size == count ) {
            break;
        }
    }
    CAPTURE( count, danger );
    REQUIRE( selection.eligible );
    REQUIRE( selection.party_size == count );
    std::cout << "MIXED_SELECTION size=" << count << " danger=" << danger
              << " power=" << selection.party_power << " required=" << selection.required_power
              << " reserve=" << selection.required_local_reserve << '\n';
    const authorized_hostile_operation_plan plan = plan_hostile_operation_with_authorized_response(
                *bandit,
                staged.operation_kind, selection, staged.reservation.shared_route, staged.rally_omt,
                minute - 1 );
    const auto plan_note = plan.plan.notes.empty() ? std::string() : plan.plan.notes.front();
    INFO( plan_note );
    REQUIRE( plan.plan.valid );
    REQUIRE( apply_hostile_operation_plan_with_authorized_response( *bandit, plan ) );
    bandit->current_scout_report.assessment.danger_high = common_danger;
    const auto cursor = current_external_simulation_cursor( *bandit );
    REQUIRE( cursor );
    REQUIRE( transition_hostile_operation_phase( *bandit, *cursor, hostile_operation_phase::assembling,
             hostile_operation_phase::outbound, minute, "matched issued roster setup" ) ==
             hostile_operation_transition_result::applied );
    const active_outing_state &issued = bandit->active_hostile_operation.reservation;
    REQUIRE( issued.member_ids == selection.member_ids );
    REQUIRE( issued.activity_id == staged.reservation.activity_id );
    REQUIRE( issued.target_lead_id == staged.reservation.target_lead_id );
    REQUIRE( issued.shared_route == staged.reservation.shared_route );
    REQUIRE( selection.member_ids == original_ids );

}

struct population_control {
    const std::string remote_id = "overmap_special:bandit_camp@20,20,0";
    std::vector<std::pair<character_id, tripoint_abs_ms>> residents;
    std::optional<std::int64_t> frozen_clock;

    void check( const world_state &world, int extra, std::string_view label ) const {
        const auto *remote_site = world.find_site( remote_id );
        REQUIRE( ( remote_site != nullptr ) == ( extra != 0 ) );
        if( remote_site ) {
            REQUIRE( remote_site->members.size() == residents.size() );
            REQUIRE( remote_site->living_total == extra );
            REQUIRE( remote_site->home_activation.initialized() );
            REQUIRE_FALSE( remote_site->home_activation.active );
            REQUIRE( remote_site->home_activation.active_delta_turns == 0 );
            REQUIRE( remote_site->home_activation.active_turns == *frozen_clock );
            REQUIRE_FALSE( remote_site->active_outing.is_active() );
            REQUIRE_FALSE( remote_site->active_hostile_operation.is_active() );
        }
        for( const auto &[id, pos] : residents ) {
            const auto body = overmap_buffer.find_npc( id );
            REQUIRE( body );
            REQUIRE( body->pos_abs() == pos );
            REQUIRE_FALSE( body->is_active() );
            REQUIRE_FALSE( body->is_dead() );
            REQUIRE_FALSE( get_map().inbounds( pos ) );
            REQUIRE_FALSE( active_operation_duty_site_for( world, id ) );
            REQUIRE( remote_site->find_member( id )->state == member_state::at_home );
            std::cout << "REMOTE_ACTOR " << label << " id=" << id.get_value() << " pos=" << pos
                      << " hp=" << body->hp_percentage() << " mission=" << static_cast<int>( body->mission )
                      << " goal=" << body->goal << " last_updated=" << to_turn<int>( body->get_last_updated() )
                      << '\n';
        }
        std::cout << "REMOTE " << label << " sites=" << world.sites.size() << " extra_residents="
                  << residents.size() << " clock=" << frozen_clock.value_or( -1 ) << '\n';
    }

    void prepare( world_state &world, int extra, const std::string &original_bandit,
                  const std::string &other, unsigned int seed ) {
        const tripoint_abs_omt remote( 20, 20, 0 );
        const auto special = [&]( const tripoint_abs_omt & pos ) -> std::optional<std::string> {
            return pos == remote ? std::optional<std::string>( "bandit_camp" ) : std::nullopt;
        };
        const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        if( extra ) {
            REQUIRE( rl_dist( remote, get_avatar().pos_abs_omt() ) > 40 );
            REQUIRE( overmap_buffer.find_loaded_overmap( project_to<coords::om>( remote.xy() ) ) );
            REQUIRE( register_abstract_site( world, anchor_source_kind::overmap_special,
                                             "bandit_camp", remote, special, extra ) );
            for( int i = 0; i < extra; ++i ) {
                const auto actor = make_shared_fast<npc>();
                actor->normalize();
                actor->load_npc_template( npc_template_bandit );
                const tripoint_abs_ms square = project_to<coords::ms>( remote ) + point( 5 + i, 5 );
                actor->spawn_at_precise( square );
                overmap_buffer.insert_npc( actor );
                REQUIRE( claim_tracked_spawn( world, "bandit", actor->getID(), square,
                                              "bandit_camp", std::nullopt, special ) );
                residents.emplace_back( actor->getID(), square );
            }
        }
        // Use the same site order in both arms. Common cannibal travel then
        // consumes its landing draws before the larger bandit roster can.
        REQUIRE( world.sites.size() == ( extra ? 3 : 2 ) );
        REQUIRE( world.sites.front().site_id == original_bandit );
        REQUIRE( world.sites[1].site_id == other );
        std::swap( world.sites.front(), world.sites[1] );
        for( const site_record &site : world.sites ) {
            std::cout << "SOURCE_ORDER site=" << site.site_id << '\n';
        }
        rng_set_engine_seed( seed );
        refresh_live_bandit_activation();
        if( extra ) {
            const auto *site = world.find_site( remote_id );
            REQUIRE( site );
            frozen_clock = site->home_activation.active_turns;
        }
        std::cout << "POP_SETUP ns=" << std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now() - start ).count() << '\n';
        check( world, extra, "first" );
    }
};

struct demand_driver {
    int demands = 0;
    bool offered = false;
    int seq = 0;
    bool paid = false;

    void respond( semantic_surface_manager &manager, const semantic_surface_descriptor &d,
                  const world_state &world, const std::string &original_bandit, const std::string &party,
                  const std::vector<character_id> &original_ids, bool night ) {
        if( d.kind == "world" ) {
            return;
        }
        const auto submit = [&]( const std::string & action, const std::string &target = "" ) {
            REQUIRE( seq < 50 );
            std::cout << "MIXED_INPUT surface=" << d.kind << " action=" << action
                      << " turn=" << to_turn<int>( calendar::turn ) << std::endl;
            REQUIRE( manager.submit_request( { manager.run_id(), d.surface_id, d.frame_id,
                                               std::to_string( ++seq ), action, target.empty() ? std::nullopt :
                                               std::optional<std::string>( target ), {} } ) );
        };
        if( d.kind == "shakedown_demand" ) {
            REQUIRE( ++demands == 1 );
            REQUIRE( d.payload.at( "operation_id" ) == party );
            REQUIRE( d.payload.at( "receiver_is_avatar" ) == "true" );
            REQUIRE( d.payload.at( "responses" ) == "pay/fight" );
            if( night ) {
                const auto *contact = world.find_site( original_bandit );
                REQUIRE( contact );
                const hostile_operation_state &demand = contact->active_hostile_operation;
                REQUIRE( demand.phase == hostile_operation_phase::committed_contact );
                REQUIRE( demand.reservation.member_ids == original_ids );
                REQUIRE( demand.reservation.owner == simulation_owner::local );
                REQUIRE( demand.reservation.handoff_epoch == 1 );
                REQUIRE_FALSE( is_night( calendar::turn ) );
                submit( "shakedown.pay" );
            }
        } else if( night && demands == 1 && d.kind == "inventory" ) {
            REQUIRE_FALSE( offered );
            REQUIRE( d.payload.at( "payment_destination" ) == "bandit_home_stash" );
            if( d.payload.at( "active_party" ) == "npc" ) {
                submit( "trade.switch_pane" );
                return;
            }
            REQUIRE( d.payload.at( "active_party" ) == "player" );
            REQUIRE( d.payload.at( "active_actor_id" ) == d.payload.at( "player_actor_id" ) );
            std::cout << "MIXED_OFFER debt=" << d.payload.at( "demand_amount" )
                      << " offered=" << d.payload.at( "player_offer_value" ) << std::endl;
            if( d.payload.at( "balance_label" ) == _( "Credit" ) ) {
                offered = true;
                submit( "inventory.commit" );
                return;
            }
            // Offer existing selectable groups from the payer's own inventory.
            // Re-read the native balance and selection after each input.
            const JsonValue data = json_loader::from_string( d.payload.at( "trade_rows" ) );
            for( const JsonObject row : data.get_array() ) {
                row.allow_omitted_members();
                if( row.get_bool( "enabled" ) && row.get_int( "selected" ) == 0 ) {
                    std::cout << "MIXED_GOODS item=" << row.get_string( "name" ) << std::endl;
                    submit( "inventory.toggle", row.get_string( "group_uid" ) );
                    return;
                }
            }
            FAIL( "No further selectable groups to settle the demand" );
        } else if( night && offered && !paid && d.kind == "prompt" ) {
            const auto yes = std::find_if( d.valid_actions.begin(), d.valid_actions.end(),
            []( const auto & act ) {
                return act.label == "YES";
            } );
            INFO( d.payload.at( "text" ) );
            REQUIRE( yes != d.valid_actions.end() );
            submit( yes->id, yes->stable_id );
        } else {
            FAIL( "Unexpected input surface " << d.kind );
        }
    }
};

// The longer replay can watch the same turns and take over after departure.
enum class night_event { input, turn, departed };
using night_observer = std::function<void( const std::string &, bool, night_event )>;

void mixed_journey( bool night, const night_observer &observe = {} )
{
    // A trace can still have pending repeat rows at the end of the case.
    on_out_of_scope close_trace( []() {
        raid_decision_trace::native_recorder().closeout();
    } );
    const unsigned int seed = Catch::getCurrentContext().getConfig()->rngSeed();
    REQUIRE( seed != 0 );
    REQUIRE( world_generator->active_world == nullptr );
    REQUIRE( world_generator->has_world( "McWilliams" ) );
    REQUIRE( g->load( "McWilliams" ) );
    REQUIRE( to_turn<int>( calendar::turn ) == 5241593 );
    const int count = night ? 4 : 2;
    const char *inactive = observe ? nullptr : std::getenv( "CAOL_MIXED_INACTIVE" );
    const int extra = inactive ? std::stoi( inactive ) : 0;
    REQUIRE( ( extra == 0 || extra == 4 ) );
    REQUIRE_FALSE( ( night && extra != 0 ) );
    override_option autosave( "AUTOSAVE", "false" );
    override_option diagnostic( "RAID_PERFORMANCE_DIAGNOSTIC", "off" );
    bandit_live_world::world_state &world = overmap_buffer.global_state.bandit_live_world;
    REQUIRE( world.sites.size() == 2 );
    auto *bandit = world.find_site( "overmap_special:bandit_camp@140,51,0" );
    REQUIRE( bandit );
    const std::vector<character_id> original_ids = night ?
            std::vector<character_id> { character_id( 4 ), character_id( 5 ), character_id( 10 ), character_id( 11 ) } :
            std::vector<character_id> { character_id( 4 ), character_id( 5 ) };
    issue_party( bandit, original_ids );
    const active_outing_state &issued = bandit->active_hostile_operation.reservation;
    const int generation = issued.generation;
    const std::string original_bandit = bandit->site_id;
    const std::string other = world.sites.front().site_id == original_bandit ?
                              world.sites.back().site_id : world.sites.front().site_id;
    const std::string party = issued.activity_id;
    const std::vector<character_id> patrol{ character_id( 8 ), character_id( 9 ) };
    REQUIRE( world.find_site( other ) );
    const std::string patrol_id = world.find_site(
                                      other )->active_hostile_operation.reservation.activity_id;
    avatar &player = get_avatar();
    if( !player.has_trait( trait_DEBUG_NODMG ) ) {
        player.toggle_trait( trait_DEBUG_NODMG );
    }
    const tripoint_abs_ms start_pos = player.pos_abs();
    rng_set_engine_seed( seed );
    refresh_live_bandit_activation();
    population_control population;
    const bool owns_imgui = ImGui::GetCurrentContext() == nullptr;
    if( owns_imgui ) {
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.DisplaySize = ImVec2( 800, 600 );
        io.DeltaTime = 1.0f / 60.0f;
        io.Fonts->AddFontDefault();
        io.Fonts->Build();
        ImGui::NewFrame();
    }
    on_out_of_scope imgui( [&]() {
        if( owns_imgui ) {
            ImGui::EndFrame();
            ImGui::DestroyContext();
        }
    } );

    demand_driver demand;
    bool reached = false;
    int now = to_turn<int>( calendar::turn );
    const int dusk = to_turn<int>( night_time( calendar::turn ) );
    const int cadence = to_turns<int>( time_between_npc_OM_moves );
    const int first_night = ( dusk + cadence - 1 ) / cadence * cadence;
    const int limit = night ? first_night + cadence * 3 : 5245800;
    semantic_surface_manager manager( "mixed-journey" );
    semantic_surface_manager_session session( manager );
    semantic_surface_scope owner( manager, "world", "World" );
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & d ) {
        demand.respond( manager, d, world, original_bandit, party, original_ids, night );
    } );

    std::vector<character_id> ids = original_ids;
    ids.insert( ids.end(), patrol.begin(), patrol.end() );
    std::vector<shared_ptr_fast<npc>> actors;
    for( const character_id &id : ids ) {
        actors.push_back( overmap_buffer.find_npc( id ) );
        REQUIRE( actors.back() );
    }
    const auto ownership = [&]() {
        unsigned result = 0;
        for( size_t i = 0; i < ids.size(); ++i ) {
            const auto &body = *actors[i];
            if( body.is_active() && get_map().inbounds( body.pos_abs() ) &&
                g->find_npc( body.getID() ) == &body ) {
                result |= 1U << i;
            }
        }
        return result;
    };
    const unsigned party_mask = ( 1U << count ) - 1;
    unsigned mask = 0;
    bool split = false;
    bool step = false;
    bool partner_step = false;
    bool both_loaded = false;
    bool patrol_unloaded = false;
    bool rally = false;
    int services = 0;
    int departure_turn = 0;
    unsigned departed = 0;
    int walk_steps = 0;
    const tripoint_abs_ms walk_target( 3396, 937, 0 );
    std::vector<long long> elapsed;
    while( now < limit && !reached ) {
        if( observe ) {
            observe( other, demand.paid, night_event::input );
        }
        if( !night && now >= 5244900 && player.pos_abs() != walk_target ) {
            g->set_safe_mode( SAFE_MODE_OFF );
            map &here = get_map();
            const auto planned = here.route( player,
                                             pathfinding_target::radius( here.get_bub( walk_target ), 0 ) );
            const tripoint_abs_ms old = player.pos_abs();
            if( planned.empty() || !here.passable( planned.front() ) ||
            g->get_creature_if( [&]( const Creature & c ) {
            return c.pos_bub() == planned.front();
            } ) ) {
                std::cout << "WALK_MISS turn=" << now << " pos=" << old
                          << " route=" << planned.size() << '\n';
                break;
            }
            const tripoint_abs_ms intended = here.get_abs( planned.front() );
            bool melee = false;
            player.set_moves( player.get_speed() );
            const std::chrono::steady_clock::time_point walk_wall_start = std::chrono::steady_clock::now();
            const std::clock_t walk_cpu_start = std::clock();
            const bool acted = avatar_action::move( player, here, intended - old, &melee );
            const long long walk_cpu = ( std::clock() - walk_cpu_start ) * 1000000000LL / CLOCKS_PER_SEC;
            const std::chrono::nanoseconds::rep walk_wall =
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now() - walk_wall_start ).count();
            std::cout << "WALK turn=" << now << " old=" << old << " new=" << player.pos_abs()
                      << " intended=" << intended << " acted=" << acted << " melee=" << melee
                      << " origin=" << here.get_abs_sub() << " wall_ns=" << walk_wall
                      << " cpu_ns=" << walk_cpu << '\n';
            if( !acted || melee || player.pos_abs() != intended ) {
                std::cout << "WALK_MISS turn=" << now << " ownership=" << ownership() << '\n';
                break;
            }
            ++walk_steps;
        }

        if( !observe ) {
            player.set_moves( 0 );
        } else if( player.get_moves() > 0 ) {
            player.pause();
        }
        const tripoint_abs_ms old = actors[0]->pos_abs();
        const tripoint_abs_ms partner_before = actors[1]->pos_abs();
        const auto *before = world.find_site( other );
        REQUIRE( before );
        const bool waiting = before->active_hostile_operation.phase == hostile_operation_phase::rallying;
        const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        bool ended = false;
        try {
            ended = g->do_turn();
        } catch( const std::runtime_error &error ) {
            if( night || demand.demands != 1 ||
                std::string( error.what() ) != "input_manager::get_input_event called in test mode" ) {
                throw;
            }
            const auto *site = world.find_site( original_bandit );
            REQUIRE( site );
            const hostile_operation_state &op = site->active_hostile_operation;
            REQUIRE( op.shakedown_contact_established );
            REQUIRE( op.phase == hostile_operation_phase::committed_contact );
            REQUIRE( op.reservation.owner == simulation_owner::local );
            REQUIRE( op.reservation.handoff_epoch == 1 );
            REQUIRE( op.reservation.member_ids == original_ids );
            reached = true;
            break;
        }
        if( observe ) {
            observe( other, demand.paid, night_event::turn );
        }
        REQUIRE_FALSE( ended );
        const int after = to_turn<int>( calendar::turn );
        REQUIRE( ( ( elapsed.empty() && now == after ) || now + 1 == after ) );
        now = after;
        elapsed.push_back( std::chrono::duration_cast<std::chrono::microseconds>(
                               std::chrono::steady_clock::now() - start ).count() );
        if( !night && now == 5241600 ) {
            population.prepare( world, extra, original_bandit, other, seed );
        }
        const unsigned prior = mask;
        mask = ownership();
        const auto *c = world.find_site( other );
        const auto *b = world.find_site( original_bandit );
        REQUIRE( c );
        REQUIRE( b );
        const hostile_operation_state &op = c->active_hostile_operation;
        if( ( mask & party_mask ) != 0 && ( mask & party_mask ) != party_mask ) {
            split = true;
        }
        if( !night && ( mask & prior & 2 ) && split && actors[1]->pos_abs() != partner_before ) {
            partner_step = true;
        }
        // The same northward walk can unload a party that reached its rally.
        // Observe the real handoff and require uninterrupted identity and duty.
        if( !night && ( mask & 12 ) == 12 ) {
            both_loaded = true;
        }
        if( !night && both_loaded && ( mask & 12 ) == 0 && !patrol_unloaded ) {
            for( size_t i = count; i < ids.size(); ++i ) {
                REQUIRE( actors[i] == overmap_buffer.find_npc( ids[i] ) );
                REQUIRE_FALSE( actors[i]->is_active() );
                REQUIRE_FALSE( get_map().inbounds( actors[i]->pos_abs() ) );
                REQUIRE( active_operation_duty_site_for( world, ids[i] ) == c );
            }
            patrol_unloaded = true;
            std::cout << "MIXED_UNLOAD turn=" << now << std::endl;
        }
        if( split && ( mask & prior & 1 ) && actors[0]->pos_abs() != old ) {
            step = true;
        }
        if( night && demand.offered && !demand.paid ) {
            REQUIRE( b->active_hostile_operation.reservation.member_ids == original_ids );
            REQUIRE( b->active_hostile_operation.reservation.activity_id == party );
            std::cout << "MIXED_TRADE outcome=" << b->active_hostile_operation.shakedown_pending_branch <<
                      " phase="
                      << to_string( b->active_hostile_operation.phase ) << std::endl;
            demand.paid = b->active_hostile_operation.shakedown_pending_branch == "paid" &&
                          b->active_hostile_operation.phase == hostile_operation_phase::returning_home;
            REQUIRE( b->active_hostile_operation.shakedown_pending_demanded_value > 0 );
            REQUIRE( b->active_hostile_operation.shakedown_pending_surrendered_value >=
                     b->active_hostile_operation.shakedown_pending_demanded_value );
            REQUIRE( demand.paid );
        }
        if( departure_turn ) {
            REQUIRE( op.reservation.activity_id == patrol_id );
            REQUIRE( op.reservation.member_ids == patrol );
            REQUIRE( op.phase == hostile_operation_phase::approaching );
            for( size_t i = count; i < actors.size(); ++i ) {
                const auto &body = actors[i];
                REQUIRE_FALSE( body->is_dead() );
                REQUIRE( body == overmap_buffer.find_npc( ids[i] ) );
                REQUIRE( active_operation_duty_site_for( world, ids[i] ) == c );
                if( body->pos_abs_omt() != op.rally_omt ) {
                    departed |= 1U << ( i - count );
                }
            }
            if( departed == 3 ) {
                REQUIRE( is_night( calendar::turn ) );
                std::cout << "MIXED_DEPARTURE turn=" << now << " ordered=" << departure_turn
                          << " guards=" << actors[count]->pos_abs() << actors[count + 1]->pos_abs()
                          << std::endl;
                reached = true;
                break;
            }
        }
        if( now % cadence || now < 5241600 ) {
            continue;
        }
        REQUIRE( op.reservation.activity_id == patrol_id );
        REQUIRE( op.reservation.member_ids == patrol );
        for( size_t i = 0; i < ids.size(); ++i ) {
            CAPTURE( now, i );
            REQUIRE( actors[i] == overmap_buffer.find_npc( ids[i] ) );
            const auto local = g->get_npcs_if( [&]( const npc & candidate ) {
                return candidate.getID() == ids[i];
            } );
            REQUIRE( local.size() == ( actors[i]->is_active() ? 1 : 0 ) );
            REQUIRE( ( local.empty() || local.front() == actors[i].get() ) );
        }
        if( !night ) {
            population.check( world, extra, std::to_string( now ) );
        }
        const bool joint = actors[count]->pos_abs_omt() == op.rally_omt &&
                           actors[count + 1]->pos_abs_omt() == op.rally_omt;
        if( joint && op.phase == hostile_operation_phase::rallying && !is_night( calendar::turn ) ) {
            rally = true;
        }
        std::cout << "MIXED_SERVICE turn=" << now << " owner_mask=" << mask
                  << " phase=" << to_string( op.phase ) << " joint=" << joint
                  << " night=" << is_night( calendar::turn )
                  << " bandits=" << to_string( b->active_hostile_operation.phase )
                  << " applied=" << b->applied_return_generation << " guards="
                  << actors[count]->pos_abs() << actors[count + 1]->pos_abs() << std::endl;
        if( night && now >= first_night && waiting && is_night( calendar::turn ) ) {
            ++services;
            if( op.phase == hostile_operation_phase::approaching ) {
                REQUIRE( joint );
                const auto service = current_external_simulation_cursor( *c );
                REQUIRE( service );
                REQUIRE( service->last_advanced_minutes ==
                         to_minutes<int>( calendar::turn - calendar::start_of_cataclysm ) );
                REQUIRE( op.reservation.owner == simulation_owner::abstract );
                REQUIRE( b->applied_return_generation == generation );
                REQUIRE( op.reservation.activation.active );
                REQUIRE_FALSE( op.reservation.shared_route.empty() );
                for( size_t i = count; i < actors.size(); ++i ) {
                    REQUIRE( actors[i]->goal == op.reservation.shared_route.back() );
                    REQUIRE_FALSE( actors[i]->omt_path.empty() );
                    REQUIRE( actors[i]->omt_path.front() == actors[i]->goal );
                    REQUIRE( actors[i]->mission == NPC_MISSION_TRAVELLING );
                }
                departure_turn = now;
            }
        }
    }
    REQUIRE_FALSE( elapsed.empty() );
    std::sort( elapsed.begin(), elapsed.end() );
    std::cout << "MIXED_TIMING turns=" << elapsed.size() << " p50_us=" << elapsed[elapsed.size() / 2]
              << " p95_us=" << elapsed[elapsed.size() * 95 / 100]
              << " p99_us=" << elapsed[elapsed.size() * 99 / 100]
              << " max_us=" << elapsed.back() << " above_100ms="
    << std::count_if( elapsed.begin(), elapsed.end(), []( long long t ) {
        return t > 100000;
    } )
            << std::endl;
    if( night ) {
        std::cout << "MIXED_NIGHT rally=" << rally << " paid=" << demand.paid << " services=" << services
                  << " approach=" << ( departure_turn > 0 ) << " first_due=" << first_night << " last_complete=" <<
                  now
                  << std::endl;
        REQUIRE( player.pos_abs() == start_pos );
        REQUIRE( rally );
        REQUIRE( demand.paid );
        REQUIRE( services > 0 );
        REQUIRE( departure_turn >= first_night );
        REQUIRE( departed == 3 );
    } else {
        std::cout << "MIXED_JOURNEY split=" << split << " partner_step=" << partner_step
                  << " contact=" << ( demand.demands == 1 ) << " native_demand=" << reached
                  << " last_complete=" << now << std::endl;
        REQUIRE( walk_steps > 0 );
        REQUIRE( player.pos_abs() == walk_target );
        REQUIRE( both_loaded );
        REQUIRE( partner_step );
        REQUIRE( split );
        REQUIRE( step );
    }
    REQUIRE( demand.demands == 1 );
    REQUIRE( reached );
    if( observe ) {
        actors.clear();
        observe( other, demand.paid, night_event::departed );
    }
}

} // namespace

TEST_CASE( "Two mixed parties earn a split crossing and reach a demand",
           "[.][saved_world_replay][mixed_faction_journey]" )
{
    mixed_journey( false );
}

TEST_CASE( "Pay a daytime demand and observe the other patrol depart at night",
           "[.][saved_world_replay][mixed_night_journey]" )
{
    mixed_journey( true );
}

#include "bubble_night.inc"
