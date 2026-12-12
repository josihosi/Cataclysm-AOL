#include "bandit_live_world.h"
#include "bandit_live_world_probe.h"
#include "bandit_pursuit_handoff.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <set>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "calendar.h"
#include "behavior.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character_oracle.h"
#include "avatar.h"
#include "clzones.h"
#include "coordinates.h"
#include "current_map.h"
#include "do_turn.h"
#include "faction.h"
#include "game.h"
#include "global_vars.h"
#include "horde_entity.h"
#include "item.h"
#include "item_group.h"
#include "item_location.h"
#include "json.h"
#include "json_loader.h"
#include "live_light.h"
#include "map.h"
#include "map_extras.h"
#include "mapbuffer.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "map_scale_constants.h"
#include "mission.h"
#include "npc.h"
#include "npc_turn_helpers.h"
#include "options.h"
#include "options_helpers.h"
#include "path_info.h"
#include "filesystem.h"
#include "omdata.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "point.h"
#include "player_helpers.h"
#include "radio_encounter_fixture_helpers.h"
#include "radio_contacts.h"
#include "radio_meeting.h"
#include "radio_meeting_handoff.h"
#include "radio_meeting_travel.h"
#include "radio_memory.h"
#include "rng.h"
#include "regional_settings.h"
#include "sdl_renderer_recovery.h"
#include "semantic_surface.h"
#include "sounds.h"
#include "talker.h"
#include "units.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "weather.h"
#include "weather_gen.h"
#include "worldfactory.h"

static const mtype_id mon_zombie( "mon_zombie" );
static const string_id<npc_template> npc_template_test_talker( "test_talker" );

namespace
{
std::vector<std::string> recent_meeting_events( const std::string &key )
{
    std::vector<std::string> events;
    for( const radio_memory::turn &line : radio_memory::prepare( key ).recent ) {
        if( line.meeting_event ) {
            events.push_back( line.text );
        }
    }
    return events;
}

TEST_CASE( "night raids prefer a distant rally and retain short and saved routes",
           "[bandit][live_world][raid_rally]" )
{
    using namespace bandit_live_world;
    site_record site;
    site.anchor = tripoint_abs_omt( 60, 60, 0 );
    const tripoint_abs_omt target = site.anchor + point( 24, 0 );
    std::vector<std::pair<tripoint_abs_omt, oter_id>> terrain;
    on_out_of_scope restore( [&terrain]() {
        for( const auto &[omt, before] : terrain ) {
            overmap_buffer.ter_set( omt, before );
        }
    } );
    for( int x = 0; x <= 24; ++x ) {
        for( int y = -2; y <= 2; ++y ) {
            const tripoint_abs_omt tile = site.anchor + point( x, y );
            terrain.emplace_back( tile, overmap_buffer.ter( tile ) );
            overmap_buffer.ter_set( tile, oter_id( "field" ) );
        }
    }

    site.camp_decision.target_omt = target;
    site.camp_decision.report_policy = camp_report_policy::bandit_shakedown;
    const auto bandits = live_bandit_hostile_operation_route_read_for_test( site );
    REQUIRE( bandits );
    CHECK( rl_dist( bandits->rally_omt, target ) == 3 );

    site.camp_decision.report_policy = camp_report_policy::cannibal_night_raid;
    const auto raid = live_bandit_hostile_operation_route_read_for_test( site );
    REQUIRE( raid );
    CHECK( raid->route == bandits->route );
    CHECK( rl_dist( raid->rally_omt, target ) == 5 );

    auto &op = site.active_hostile_operation;
    op.phase = hostile_operation_phase::outbound;
    op.has_rally = true;
    op.rally_omt = raid->rally_omt;
    op.reservation.shared_route = raid->route;
    op.operation_kind = hostile_operation_kind::raid;
    CHECK( live_bandit_hostile_travelling_to_rally( site ) );
    op.operation_kind = hostile_operation_kind::shakedown;
    CHECK_FALSE( live_bandit_hostile_travelling_to_rally( site ) );
    op.operation_kind = hostile_operation_kind::raid;
    op.rally_omt = bandits->rally_omt;
    CHECK( live_bandit_hostile_travelling_to_rally( site ) );

    site.camp_decision.target_omt = site.anchor + point( 4, 0 );
    const auto nearby = live_bandit_hostile_operation_route_read_for_test( site );
    REQUIRE( nearby );
    CHECK( rl_dist( nearby->rally_omt, site.camp_decision.target_omt ) == 3 );
}

TEST_CASE( "local reality safety preflight rejects thermal hostile contact", "[bandit][observer]" )
{
    clear_avatar();
    clear_map();
    map &here = get_map();
    avatar &observer = get_avatar();
    observer.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );

    monster &kreck = spawn_test_monster( "mon_kreck", tripoint_bub_ms( 61, 60, 0 ) );
    const std::string unsafe = live_bandit_local_reality_safety_record_for_test( here, observer,
                               kreck );
    CHECK( unsafe == live_bandit_local_reality_safety_record_for_test( here, observer, kreck ) );
    CHECK( unsafe.find( "identity=mon_kreck@(61,60,0)" ) != std::string::npos );
    CHECK( unsafe.find( "type=mon_kreck" ) != std::string::npos );
    CHECK( unsafe.find( "senses=infrared:yes" ) != std::string::npos );
    CHECK( unsafe.find( "contact=yes" ) != std::string::npos );
    CHECK( unsafe.find( "verdict=unsafe" ) != std::string::npos );

    monster &deer = spawn_test_monster( "mon_deer", tripoint_bub_ms( 70, 60, 0 ) );
    const std::string safe = live_bandit_local_reality_safety_record_for_test( here, observer, deer );
    CHECK( safe.find( "type=mon_deer" ) != std::string::npos );
    CHECK( safe.find( "contact=no" ) != std::string::npos );
    CHECK( safe.find( "hostile=no" ) != std::string::npos );
    CHECK( safe.find( "same_z_possible_reach=" ) != std::string::npos );
    CHECK( safe.find( "verdict=safe" ) != std::string::npos );
}

std::optional<std::string> existing_special_lookup( const tripoint_abs_omt &omt )
{
    if( const std::optional<overmap_special_id> special =
            overmap_buffer.overmap_special_at_existing( omt ) ) {
        return special->str();
    }
    return std::nullopt;
}

std::map<std::string, tripoint_abs_omt> find_natural_hostile_camps()
{
    std::map<std::string, tripoint_abs_omt> found;
    // Match the hidden fresh-world route: generate (1,0) through the ordinary default route
    // while no cardinal neighbor is loaded.
    const cata_path disk = PATH_INFO::current_dimension_save_path() / "overmaps/o.1.0.zzip";
    const cata_path plain = PATH_INFO::current_dimension_save_path() / "o.1.0";
    const bool region_present = get_options().has_option( "DEFAULT_REGION" );
    std::cout << "batch_worldgen_input catch_seed=" << Catch::getCurrentContext().getConfig()->rngSeed()
              << " game_seed=" << g->get_seed()
              << " absent_target_cardinals_asserted=1"
              << " disk_present=" << file_exist( disk )
              << " plain_present=" << file_exist( plain )
              << " compression=" << world_generator->active_world->has_compression_enabled()
              << " default_region_present=" << region_present
              << " default_region=" << ( region_present ?
                                         get_options().get_option( "DEFAULT_REGION" ).getValue() : "unavailable" )
              << '\n';
    std::cout << "batch_worldgen_lane"
#if defined(_MSC_VER)
              << " msvc=" << _MSC_VER
#else
              << " compiler=" << __VERSION__
#endif
#if defined(TILES)
              << " tiles=1"
#else
              << " tiles=0"
#endif
#if defined(_LIBCPP_VERSION)
              << " libcxx=" << _LIBCPP_VERSION
#elif defined(__GLIBCXX__)
              << " libstdcxx=" << __GLIBCXX__
#endif
              << '\n';
    bandit_live_world_probe::snapshot request_trace;
    overmap *requested = nullptr;
    {
        bandit_live_world_probe::session request_probe(
            bandit_live_world_probe::collection_mode::transition_events );
        requested = &overmap_buffer.get( point_abs_om( 1, 0 ) );
        request_trace = request_probe.result();
    }
    overmap &generated = *requested;
    for( const auto &event : request_trace.transition_events ) {
        if( event.transition == "overmap_request" ) {
            std::cout << "batch_worldgen_branch requested=(1,0) returned=" << generated.pos().to_string()
                      << " seed=" << g->get_seed() << " stage=" << event.outcome
                      << " " << event.reason << '\n';
        }
    }
    std::cout << "batch_worldgen_branch dropped=" << request_trace.dropped_transition_events << '\n';
    std::cout << "batch_worldgen_region id=" << generated.get_settings().id.str()
              << " city_size=" << generated.get_settings().get_settings_city().city_size
              << " city_spacing=" << generated.get_settings().get_settings_city().city_spacing << '\n';
    int scanned_tiles = 0;
    int bandit_tiles = 0;
    int cannibal_tiles = 0;
    std::map<std::string, int> terrain_counts;
    for( int x = 0; x < OMAPX; ++x ) {
        for( int y = 0; y < OMAPY; ++y ) {
            const tripoint_om_omt local( x, y, 0 );
            ++scanned_tiles;
            ++terrain_counts[generated.ter( local ).id().str()];
            const std::optional<overmap_special_id> special = generated.overmap_special_at( local );
            if( special && ( *special == overmap_special_id( "bandit_camp" ) ||
                             *special == overmap_special_id( "cannibal_camp" ) ) ) {
                bandit_tiles += *special == overmap_special_id( "bandit_camp" );
                cannibal_tiles += *special == overmap_special_id( "cannibal_camp" );
                found.emplace( special->str(), project_combine( generated.pos(), local ) );
            }
        }
    }
    std::cout << "batch_worldgen_camps scanned_tiles=" << scanned_tiles
              << " observed_bandit_tiles=" << bandit_tiles
              << " observed_cannibal_tiles=" << cannibal_tiles
              << " found_bandit=" << found.count( "bandit_camp" )
              << " found_cannibal=" << found.count( "cannibal_camp" )
              << " scan_complete=" << ( scanned_tiles == OMAPX * OMAPY ) << '\n';
    std::vector<std::pair<std::string, int>> top_terrain( terrain_counts.begin(),
                                          terrain_counts.end() );
    std::sort( top_terrain.begin(), top_terrain.end(), []( const auto & a, const auto & b ) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    } );
    std::cout << "batch_worldgen_content omt=" << generated.pos().to_string()
              << " z=0 tiles=" << scanned_tiles << " distinct_terrain=" << terrain_counts.size()
              << " cities=" << generated.cities.size() << " top=";
    for( std::size_t i = 0; i < std::min<std::size_t>( 8, top_terrain.size() ); ++i ) {
        std::cout << top_terrain[i].first << ':' << top_terrain[i].second << ',';
    }
    std::cout << '\n';
    return found;
}

const bandit_live_world::site_record *find_site_by_source(
    const bandit_live_world::world_state &state, const std::string &source_id )
{
    for( const bandit_live_world::site_record &site : state.sites ) {
        if( site.source_id == source_id ) {
            return &site;
        }
    }
    return nullptr;
}

bandit_live_world::world_state round_trip( const bandit_live_world::world_state &state )
{
    std::ostringstream buffer;
    JsonOut json( buffer, true );
    state.serialize( json );

    JsonValue json_in = json_loader::from_string( buffer.str() );
    bandit_live_world::world_state loaded;
    loaded.deserialize( json_in.get_object() );
    return loaded;
}

std::string serialize_state( const bandit_live_world::world_state &state )
{
    std::ostringstream buffer;
    JsonOut json( buffer, true );
    state.serialize( json );
    return buffer.str();
}

void generate_camp_footprint( const bandit_live_world::site_record &site )
{
    for( const tripoint_abs_omt &omt : site.footprint ) {
        if( omt.z() != 0 ) {
            continue;
        }
        smallmap generated;
        generated.generate( omt, calendar::turn, false );
        generated.delete_unmerged_submaps();
    }
}

std::optional<std::string> natural_terrain_lookup( const tripoint_abs_omt &omt )
{
    if( !overmap_buffer.ter_existing( omt ).is_valid() ) {
        return std::nullopt;
    }
    return overmap_buffer.ter( omt ).id().str();
}

void check_native_camp_registrations( bandit_live_world::world_state &state,
                                      const std::map<std::string, tripoint_abs_omt> &camps )
{
    for( const auto &camp : camps ) {
        CAPTURE( camp.first );
        const bandit_live_world::abstract_bootstrap_result registered =
            bandit_live_world::register_abstract_sites_near( state, camp.second, 3,
                    existing_special_lookup );
        CHECK( registered.created_sites == 1 );
        const bandit_live_world::site_record *site = find_site_by_source( state, camp.first );
        REQUIRE( site != nullptr );
        const auto surface_tiles = std::count_if( site->footprint.begin(), site->footprint.end(),
        []( const tripoint_abs_omt & tile ) {
            return tile.z() == 0;
        } );
        CHECK( registered.recognized_tiles == surface_tiles );
        CHECK( site->anchor == camp.second );
        CHECK( site->profile == ( camp.first == "cannibal_camp" ?
                                  bandit_live_world::hostile_site_profile::cannibal_camp :
                                  bandit_live_world::hostile_site_profile::camp_style ) );
        const bandit_live_world::abstract_bootstrap_result repeated =
            bandit_live_world::register_abstract_sites_near( state, camp.second, 3,
                    existing_special_lookup );
        CHECK( repeated.created_sites == 0 );
        CHECK( repeated.recognized_tiles == surface_tiles );
    }
    CHECK( state.sites.size() == camps.size() );
}
} // namespace

TEST_CASE( "nearby camp registration preserves casualties across save and reload",
           "[bandit][live_world][abstract_bootstrap]" )
{
    using namespace bandit_live_world;
    world_state state;
    const tripoint_abs_omt cabin( 130, 171, 0 );
    const auto lookup = [&]( const tripoint_abs_omt &point ) -> std::optional<std::string> {
        return point == cabin ? std::optional<std::string>( "bandit_cabin" ) : std::nullopt;
    };
    REQUIRE( register_abstract_sites_near( state, cabin, 3, lookup ).created_sites == 1 );
    REQUIRE( state.sites.size() == 1 );
    REQUIRE( state.sites.front().living_total == 2 );

    const tripoint_abs_ms ground = project_to<coords::ms>( cabin );
    for( int id = 1; id <= 2; ++id ) {
        REQUIRE( claim_tracked_spawn( state, "bandit", character_id( id ), ground + point( id, 0 ),
                                      std::string( "bandit_cabin" ), std::nullopt, lookup ) );
    }
    const character_id casualty( 2 );
    REQUIRE( update_member_state( state.sites.front(), casualty, member_state::dead, "test casualty" ) );

    const auto rescan_and_check = [&]( world_state &current ) {
        const auto scan = register_abstract_sites_near( current, cabin, 3, lookup );
        CHECK( scan.created_sites == 0 );
        CHECK( scan.recognized_tiles == 1 );
        REQUIRE( current.sites.size() == 1 );
        const site_record &site = current.sites.front();
        const roster_view roster = site.roster();
        CHECK( roster.valid );
        CHECK( roster.living_total == 1 );
        CHECK( roster.ready_concrete_total == 1 );
        CHECK( roster.unmaterialized_home_total == 0 );
        REQUIRE( site.find_member( casualty ) );
        CHECK( site.find_member( casualty )->state == member_state::dead );
    };
    rescan_and_check( state );
    world_state loaded = round_trip( state );
    rescan_and_check( loaded );
}

TEST_CASE( "naturally generated hostile camps register and reconcile their mapgen rosters",
           "[bandit][live_world][natural_worldgen][slow]" )
{
    std::vector<character_id> generated_npc_ids;
    zone_manager original_zones = zone_manager::get_manager();
    const unsigned int original_game_seed = g->get_seed();
    on_out_of_scope clear_generated_state( [&generated_npc_ids,
                                            original_zones = std::move( original_zones ),
    original_game_seed]() mutable {
        for( const character_id &id : generated_npc_ids )
        {
            shared_ptr_fast<npc> generated_npc = overmap_buffer.remove_npc( id );
            if( generated_npc && generated_npc->get_faction() ) {
                generated_npc->get_faction()->remove_member( id );
            }
        }
        zone_manager::get_manager() = std::move( original_zones );
        g->set_seed( original_game_seed );
        overmap_buffer.clear();
    } );

    overmap_buffer.clear();
    REQUIRE_FALSE( overmap_buffer.has( point_abs_om( 1, 0 ) ) );
    REQUIRE_FALSE( overmap_buffer.has( point_abs_om( 1, -1 ) ) );
    REQUIRE_FALSE( overmap_buffer.has( point_abs_om( 1, 1 ) ) );
    REQUIRE_FALSE( overmap_buffer.has( point_abs_om( 0, 0 ) ) );
    REQUIRE_FALSE( overmap_buffer.has( point_abs_om( 2, 0 ) ) );
    constexpr std::uint32_t raw_seed = 830205018;
    g->set_seed( raw_seed );
    rng_set_engine_seed( raw_seed );
    const std::map<std::string, tripoint_abs_omt> camps = find_natural_hostile_camps();
    CAPTURE( raw_seed );
    bandit_live_world::world_state &state = overmap_buffer.global_state.bandit_live_world;
    check_native_camp_registrations( state, camps );

    INFO( "ordinary default worldgen admitted " << camps.size()
          << " Native hostile camp special(s); zero admission is a valid outcome" );
    if( camps.size() != 2 ) {
        return;
    }

    REQUIRE( state.sites.size() == 2 );
    const bandit_live_world::site_record *bandit_site = find_site_by_source( state, "bandit_camp" );
    const bandit_live_world::site_record *cannibal_site = find_site_by_source( state, "cannibal_camp" );
    REQUIRE( bandit_site != nullptr );
    REQUIRE( cannibal_site != nullptr );
    CHECK( bandit_site->profile == bandit_live_world::hostile_site_profile::camp_style );
    CHECK( cannibal_site->profile == bandit_live_world::hostile_site_profile::cannibal_camp );
    CHECK( bandit_site->footprint.size() == 8 );
    CHECK( cannibal_site->footprint.size() == 8 );
    CHECK( bandit_site->living_total == 14 );
    CHECK( cannibal_site->living_total == 14 );

    for( const std::pair<const std::string, tripoint_abs_omt> &camp : camps ) {
        const bandit_live_world::abstract_bootstrap_result repeat =
            bandit_live_world::register_abstract_sites_near( state, camp.second, 3,
                    existing_special_lookup );
        CHECK( repeat.created_sites == 0 );
        CHECK( repeat.recognized_tiles == 4 );
    }
    CHECK( state.sites.size() == 2 );

    const tripoint_abs_omt bandit_anchor = bandit_site->anchor;
    const tripoint_abs_omt cannibal_anchor = cannibal_site->anchor;
    generate_camp_footprint( *bandit_site );
    generate_camp_footprint( *cannibal_site );

    bandit_site = find_site_by_source( state, "bandit_camp" );
    cannibal_site = find_site_by_source( state, "cannibal_camp" );
    REQUIRE( bandit_site != nullptr );
    REQUIRE( cannibal_site != nullptr );
    CHECK( bandit_site->living_total == 14 );
    CHECK( cannibal_site->living_total == 14 );
    CHECK( bandit_site->members.size() == 14 );
    CHECK( cannibal_site->members.size() == 14 );
    for( const bandit_live_world::site_record &site : state.sites ) {
        for( const bandit_live_world::member_record &member : site.members ) {
            generated_npc_ids.push_back( member.npc_id );
        }
    }

    const bandit_live_world::world_state loaded = round_trip( state );
    CHECK( loaded.sites.size() == 2 );
    const bandit_live_world::site_record *loaded_bandit = find_site_by_source( loaded, "bandit_camp" );
    const bandit_live_world::site_record *loaded_cannibal = find_site_by_source( loaded,
            "cannibal_camp" );
    REQUIRE( loaded_bandit != nullptr );
    REQUIRE( loaded_cannibal != nullptr );
    CHECK( loaded_bandit->members.size() == 14 );
    CHECK( loaded_cannibal->members.size() == 14 );
    CHECK( loaded_bandit->anchor == bandit_anchor );
    CHECK( loaded_cannibal->anchor == cannibal_anchor );

    // Exercise the production near-ring scan and planner against the unchanged generated
    // geometry, but keep every mutation in an in-memory copy.  The live route reader owns the
    // actual see-cost, watch-ring, and normalized 18-OMT route checks used by the game path.
    const std::string durable_state_before = serialize_state( state );
    bandit_live_world::world_state oracle;
    oracle.sites.push_back( *bandit_site );
    int watch_path_budget = 8;
    std::vector<bandit_live_world::structural_bounty_scan_result> scans;
    for( const int now_minutes : {
             0, 60, 120
         } ) {
        scans.push_back( bandit_live_world::advance_structural_bounty_scan(
                             oracle, now_minutes, 4, natural_terrain_lookup ) );
    }

    const bandit_live_world::site_record &oracle_site = oracle.sites.front();
    int total_candidates = 0;
    int total_leads = 0;
    for( const bandit_live_world::structural_bounty_scan_result &scan : scans ) {
        total_candidates += scan.candidates_sampled;
        total_leads += scan.leads_seeded;
    }
    const std::vector<bandit_live_world::structural_outing_plan> candidates =
        bandit_live_world::plan_structural_bounty_outing_candidates( oracle_site, 120, false );
    REQUIRE( candidates.size() == 6 );
    // The production candidate inventory is already capped before route analysis.
    const std::vector<bandit_live_world::structural_outing_plan> &production_candidates =
        candidates;
    const std::vector<bandit_live_world::structural_route_read> reads =
        live_bandit_structural_route_analyzer_reads_for_test( oracle_site, production_candidates,
                watch_path_budget );
    REQUIRE( reads.size() == production_candidates.size() );
    std::vector<std::string> route_records;
    route_records.reserve( production_candidates.size() );
    int selected = 0;
    int rejected = 0;
    for( std::size_t index = 0; index < production_candidates.size(); ++index ) {
        const std::string record = live_bandit_structural_route_analyzer_record_for_test(
                                       oracle_site, production_candidates[index], "non_frontier", reads[index] );
        route_records.push_back( record );
        if( record.find( " outcome=selected " ) != std::string::npos ) {
            selected++;
        } else {
            rejected++;
        }
    }
    CAPTURE( oracle_site.anchor, oracle_site.footprint.size(), total_candidates, total_leads,
             oracle_site.intelligence_map.leads.size(), candidates.size(), reads.size(),
             watch_path_budget, selected, rejected );
    CHECK( total_candidates == 12 );
    CHECK( total_leads == 12 );
    CHECK( route_records.size() == production_candidates.size() );
    CHECK( watch_path_budget >= 0 );
    CHECK( watch_path_budget <= 8 );
    CHECK( selected + rejected == static_cast<int>( production_candidates.size() ) );
    for( std::size_t index = 0; index < route_records.size(); ++index ) {
        const auto &record = route_records[index];
        CAPTURE( record );
        CHECK( record.find( "selector=non_frontier" ) != std::string::npos );
        const bool selected_record = record.find( " outcome=selected " ) != std::string::npos;
        const bool rejected_record = record.find( " outcome=rejected " ) != std::string::npos;
        REQUIRE( selected_record != rejected_record );
        // Generation admits camps, not an optical lookout. Consume the actual
        // reader result: unavailable native geometry must remain a refusal,
        // while an admitted route must satisfy the same canonical watch rules.
        auto candidate = production_candidates[index];
        const bool admitted = bandit_live_world::refine_structural_outing_route(
                                  oracle_site, 120, reads[index], candidate );
        REQUIRE( admitted == selected_record );
        if( admitted ) {
            auto selected_site = oracle_site;
            REQUIRE( bandit_live_world::apply_structural_bounty_outing_plan(
                         selected_site, candidate, 120 ) );
            const auto &selected_outing = selected_site.active_outing;
            CHECK( selected_outing.selected_watch_kind != bandit_live_world::structural_watch_kind::none );
            CHECK( selected_outing.selected_watch_route_cost >= 0 );
            CHECK( selected_outing.selected_watch_route_cost <= 18 );
            CHECK( bandit_live_world::structural_watch_shared_route_is_canonical(
                       selected_outing.shared_route, oracle_site.anchor, selected_outing.selected_watch_omt,
                       selected_outing.target_footprint ) );
        } else {
            CHECK_FALSE( reads[index].summary.empty() );
        }
    }
    INFO( "natural feasibility oracle route records:" );
    for( const std::string &record : route_records ) {
        INFO( record );
    }
    CHECK( durable_state_before == serialize_state( state ) );
}

TEST_CASE( "deterministic Native camp special placement matches all four camp rosters",
           "[bandit][live_world][natural_worldgen][registration]" )
{
    const bandit_live_world::world_state old_world =
        overmap_buffer.global_state.bandit_live_world;
    const unsigned int old_seed = g->get_seed();
    on_out_of_scope restore_world( [old_world, old_seed]() {
        // This isolated custom region owns every member it materialized,
        // including partial mapgen if a REQUIRE unwinds the fixture.
        for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
            for( const auto &member : site.members ) {
                auto actor = overmap_buffer.remove_npc( member.npc_id );
                if( actor && actor->get_faction() ) {
                    actor->get_faction()->remove_member( member.npc_id );
                }
            }
        }
        MAPBUFFER.clear_outside_reality_bubble();
        overmap_buffer.clear();
        overmap_buffer.global_state.bandit_live_world = old_world;
        g->set_seed( old_seed );
    } );
    overmap_buffer.clear();
    overmap_buffer.global_state.bandit_live_world.clear();
    constexpr std::uint32_t raw_seed = 830205018;
    g->set_seed( raw_seed );
    rng_set_engine_seed( raw_seed );
    // Generate ordinary base geography without the random special deck: a
    // naturally admitted OVERMAP_UNIQUE camp would correctly reject a second
    // explicit placement of that same special in this deterministic control.
    overmap_special_batch empty_batch( point_abs_om( 1, 0 ) );
    overmap_buffer.create_custom_overmap( point_abs_om( 1, 0 ), empty_batch );
    overmap &generated = overmap_buffer.get( point_abs_om( 1, 0 ) );
    bandit_live_world::world_state &state = overmap_buffer.global_state.bandit_live_world;
    const auto place_native_special = [&]( const overmap_special_id & special_id )
    -> std::optional<tripoint_abs_omt> {
        const overmap_special &special = special_id.obj();
        const city no_city;
        // Use a fixed, bounded set of ordinary placement attempts, separate
        // from the stochastic default-worldgen admission case.
        for( int attempt = 0; attempt < 100; ++attempt )
        {
            const tripoint_om_omt local( 10 + ( attempt % 10 ) * 16,
                                         10 + ( attempt / 10 ) * 16, 0 );
            if( !generated.can_place_special( special, local, om_direction::type::north, false ) ) {
                continue;
            }
            const std::vector<tripoint_om_omt> placed = generated.place_special(
                        special, local, om_direction::type::north, no_city, false, false );
            const auto anchor = std::min_element( placed.begin(), placed.end(),
            []( const tripoint_om_omt & lhs, const tripoint_om_omt & rhs ) {
                return std::make_tuple( lhs.z(), lhs.x(), lhs.y() ) <
                       std::make_tuple( rhs.z(), rhs.x(), rhs.y() );
            } );
            if( anchor != placed.end() && generated.overmap_special_at( *anchor ) == special_id ) {
                return project_combine( generated.pos(), *anchor );
            }
        }
        return std::nullopt;
    };

    const std::map<std::string, int> expected_headcounts = {
        { "bandit_cabin", 2 }, { "bandit_camp", 14 }, { "bandit_work_camp", 6 }, { "cannibal_camp", 14 }
    };
    std::map<std::string, tripoint_abs_omt> camps;
    for( const auto &entry : expected_headcounts ) {
        const auto anchor = place_native_special( overmap_special_id( entry.first ) );
        REQUIRE( anchor );
        camps.emplace( entry.first, *anchor );
    }
    check_native_camp_registrations( state, camps );
    REQUIRE( state.sites.size() == expected_headcounts.size() );
    std::set<character_id> all_members;
    for( const auto &camp : camps ) {
        CAPTURE( camp.first );
        const int expected = expected_headcounts.at( camp.first );
        const auto *site = find_site_by_source( state, camp.first );
        REQUIRE( site );
        CHECK( site->living_total == expected );
        CHECK( site->members.empty() );
        std::vector<character_id> cabin_residents;
        if( camp.first == "bandit_cabin" ) {
            REQUIRE( radio_contacts::materialize_camp_members( site->site_id, expected ) == expected );
            REQUIRE( site->members.size() == static_cast<std::size_t>( expected ) );
            for( const auto &member : site->members ) {
                REQUIRE( overmap_buffer.find_npc( member.npc_id ) );
                cabin_residents.push_back( member.npc_id );
            }
            smallmap visit;
            visit.generate( site->anchor, calendar::turn, true );
        } else {
            generate_camp_footprint( *site );
        }
        site = find_site_by_source( state, camp.first );
        REQUIRE( site );
        REQUIRE( site->members.size() == static_cast<std::size_t>( expected ) );
        CHECK( site->living_total == expected );
        CHECK( site->roster().valid );
        for( const character_id id : cabin_residents ) {
            CHECK( site->has_member( id ) );
        }
        for( const auto &member : site->members ) {
            REQUIRE( all_members.insert( member.npc_id ).second );
            const auto actor = overmap_buffer.find_npc( member.npc_id );
            REQUIRE( actor );
            CHECK( std::find( site->footprint.begin(), site->footprint.end(),
                              actor->pos_abs_omt() ) != site->footprint.end() );
        }
    }
    const auto loaded = round_trip( state );
    for( const auto &camp : camps ) {
        const auto *site = find_site_by_source( loaded, camp.first );
        REQUIRE( site );
        CHECK( site->members.size() == static_cast<std::size_t>( expected_headcounts.at( camp.first ) ) );
        CHECK( site->roster().valid );
        const auto repeated = bandit_live_world::register_abstract_sites_near(
                                  state, camp.second, 3, existing_special_lookup );
        CHECK( repeated.created_sites == 0 );
    }

    using namespace bandit_live_world;
    const tripoint_abs_omt work_camp = camps.at( "bandit_work_camp" );
    const tripoint_abs_omt old_corner = work_camp + point( 2, 2 );
    const auto partial_lookup = [&]( const tripoint_abs_omt &tile ) -> std::optional<std::string> {
        return tile == old_corner ? std::optional<std::string>( "bandit_work_camp" ) : std::nullopt;
    };
    world_state legacy;
    REQUIRE( register_abstract_site( legacy, anchor_source_kind::overmap_special, "bandit_work_camp",
                                     old_corner, partial_lookup, 3 ) );
    const std::string legacy_id = legacy.sites.front().site_id;
    legacy = round_trip( legacy );
    CHECK( register_abstract_sites_near( legacy, work_camp, 3,
                                        existing_special_lookup ).created_sites == 0 );
    const character_id legacy_member( 401 );
    REQUIRE( claim_tracked_spawn( legacy, "bandit", legacy_member,
                                  project_to<coords::ms>( work_camp ), std::string( "bandit_work_camp" ),
                                  std::nullopt, existing_special_lookup ) );
    REQUIRE( legacy.sites.size() == 1 );
    CHECK( legacy.sites.front().site_id == legacy_id );
    CHECK( legacy.sites.front().anchor == old_corner );
    CHECK( legacy.sites.front().living_total == 3 );
    CHECK( legacy.sites.front().has_member( legacy_member ) );
}

namespace
{
class camp_roster_review_fixture
{
    public:
        camp_roster_review_fixture() {
            overmap_buffer.clear();
            state.clear();
            constexpr unsigned int seed = 830205018;
            g->set_seed( seed );
            rng_set_engine_seed( seed );
            overmap_special_batch empty_batch( region );
            overmap_buffer.create_custom_overmap( region, empty_batch );
        }

        ~camp_roster_review_fixture() {
            for( const auto &site : state.sites ) {
                for( const auto &member : site.members ) {
                    auto actor = overmap_buffer.remove_npc( member.npc_id );
                    if( actor && actor->get_faction() ) {
                        actor->get_faction()->remove_member( member.npc_id );
                    }
                }
            }
            MAPBUFFER.clear_outside_reality_bubble();
            overmap_buffer.clear();
            state = std::move( old_world );
            g->set_seed( old_seed );
        }

    protected:
        tripoint_abs_omt place( const overmap_special_id &type,
                                om_direction::type direction = om_direction::type::north ) {
            const tripoint_om_omt local( 26, 10, 0 );
            overmap &om = overmap_buffer.get( region );
            om.place_special_forced( type, local, direction );
            REQUIRE( om.overmap_special_at( local ) == type );
            return project_combine( region, local );
        }

        bandit_live_world::world_state &state = overmap_buffer.global_state.bandit_live_world;

    private:
        bandit_live_world::world_state old_world = state;
        unsigned int old_seed = g->get_seed();
        const point_abs_om region{ 2, 1 };
};
} // namespace

TEST_CASE_METHOD( camp_roster_review_fixture, "a first partial visit seeds the whole bandit camp roster",
                  "[bandit][live_world][camp_roster]" )
{
    using namespace bandit_live_world;
    const bool work_camp = GENERATE( false, true );
    const std::string source = work_camp ? "bandit_work_camp" : "bandit_camp";
    const int expected = work_camp ? 6 : 14;
    const tripoint_abs_omt anchor = place( overmap_special_id( source ) );
    const tripoint_abs_omt first_tile = work_camp ? anchor + point( 1, 1 ) : anchor;
    {
        smallmap first_visit;
        first_visit.generate( first_tile, calendar::turn, true );
    }
    const tripoint_abs_sm next_tile = project_to<coords::sm>( work_camp ? anchor : anchor + point::east );
    REQUIRE_FALSE( MAPBUFFER.lookup_submap_cached( next_tile ) );
    const auto *site = find_site_by_source( state, source );
    REQUIRE( site );
    REQUIRE( site->roster().valid );
    CHECK( site->living_total == expected );
    if( work_camp ) {
        CHECK( site->members.empty() );
    }

    const auto scan = register_abstract_sites_near( state, anchor, 3, existing_special_lookup );
    CHECK( scan.created_sites == 0 );
    REQUIRE( scan.recognized_tiles == ( work_camp ? 9 : 4 ) );
    REQUIRE( state.sites.size() == 1 );
    CHECK( state.sites.front().living_total == expected );
}

TEST_CASE_METHOD( camp_roster_review_fixture, "a first visit after an offscreen response keeps the authored roster",
                  "[bandit][live_world][camp_roster]" )
{
    using namespace bandit_live_world;
    const bool cannibals = GENERATE( false, true );
    const std::string source = cannibals ? "cannibal_camp" : "bandit_camp";
    const std::string common_role = cannibals ? "cannibal_hunter" : "bandit";
    const tripoint_abs_omt anchor = place( overmap_special_id( source ) );
    REQUIRE( register_abstract_sites_near( state, anchor, 3, existing_special_lookup ).created_sites == 1 );
    auto &before = state.sites.front();
    REQUIRE( before.living_total == 14 );
    before.camp_decision.state = camp_decision_state::report_awaiting_assessment;
    REQUIRE( materialize_live_bandit_response_members_for_test( before.site_id ) > 0 );
    std::vector<character_id> residents;
    for( const auto &member : before.members ) {
        residents.push_back( member.npc_id );
    }
    const auto footprint = before.footprint;
    for( const tripoint_abs_omt &tile : footprint ) {
        if( tile.z() == 0 ) {
            smallmap visit;
            visit.generate( tile, calendar::turn, true );
        }
    }

    REQUIRE( state.sites.size() == 1 );
    const auto &after = state.sites.front();
    REQUIRE( after.roster().valid );
    CHECK( after.living_total == 14 );
    CHECK( after.roster().materialized_living_total == 14 );
    const auto common_residents = std::count_if( after.members.begin(), after.members.end(),
    [&]( const member_record & member ) {
        return member.npc_template_id == common_role;
    } );
    CHECK( common_residents == 8 );
    for( const character_id &id : residents ) {
        CHECK( after.has_member( id ) );
    }
}

TEST_CASE_METHOD( camp_roster_review_fixture, "a legacy split work camp keeps one roster and radio contact",
                  "[bandit][live_world][camp_roster]" )
{
    using namespace bandit_live_world;
    const int active_outings = GENERATE( 0, 1, 2 );
    const std::string source = "bandit_work_camp";
    const tripoint_abs_omt center = place( overmap_special_id( source ) );
    const std::array<character_id, 2> residents = { character_id( 401 ), character_id( 402 ) };
    std::vector<std::string> active_ids;
    for( std::size_t i = 0; i < residents.size(); ++i ) {
        const tripoint_abs_omt former_anchor = i == 0 ? center + point( -1, -1 ) : center;
        const auto partial_lookup = [&]( const tripoint_abs_omt &tile ) -> std::optional<std::string> {
            return tile == former_anchor ? std::optional<std::string>( source ) : std::nullopt;
        };
        REQUIRE( register_abstract_site( state, anchor_source_kind::overmap_special, source,
                                         former_anchor, partial_lookup, 4 ) );
        REQUIRE( claim_tracked_spawn( state, "bandit", residents[i], project_to<coords::ms>( former_anchor ),
                                      source, std::nullopt, partial_lookup ) );
        if( active_outings >= static_cast<int>( residents.size() - i ) ) {
            const tripoint_abs_ms spawn = project_to<coords::ms>( former_anchor );
            const int extra_id = 500 + static_cast<int>( i ) * 2;
            for( int id : { extra_id, extra_id + 1 } ) {
                REQUIRE( claim_tracked_spawn( state, "bandit", character_id( id ), spawn,
                                              source, std::nullopt, partial_lookup ) );
            }
            auto &active = state.sites.back();
            radio_camp_outing outing;
            outing.mission_uid = 900 + static_cast<int>( i );
            outing.members = { residents[i], character_id( extra_id ), character_id( extra_id + 1 ) };
            outing.split_tile = center + point( 5, 0 );
            outing.hiding_tile = center + point( 6, 1 );
            active.radio_outing = outing;
            for( const auto &id : outing.members ) {
                REQUIRE( update_member_state( active, id, member_state::outbound, "radio outing" ) );
            }
            REQUIRE( active.roster().valid );
            active_ids.push_back( active.site_id );
        }
    }
    REQUIRE( state.sites.size() == 2 );
    state = round_trip( state );
    REQUIRE( register_abstract_sites_near( state, center, 3, existing_special_lookup ).recognized_tiles == 9 );

    const auto contact_count = [&]() {
        const auto scan = radio_contacts::scan_nearby( center );
        int count = 0;
        for( const auto &channel : scan.humans ) {
            count += static_cast<int>( std::count_if( channel.begin(), channel.end(),
            []( const radio_contacts::human_contact & contact ) {
                return contact.role == radio_contacts::human_role::bandit;
            } ) );
        }
        return count;
    };
    CHECK( contact_count() == ( active_outings == 0 ? 1 : 0 ) );
    if( active_outings == 2 ) {
        REQUIRE( state.sites.size() == 2 );
        auto *returned = state.find_site( active_ids.front() );
        REQUIRE( returned );
        REQUIRE( returned->radio_outing );
        for( const auto &id : returned->radio_outing->members ) {
            REQUIRE( update_member_state( *returned, id, member_state::at_home, "returned" ) );
        }
        returned->radio_outing.reset();
        register_abstract_sites_near( state, center, 3, existing_special_lookup );
        CHECK( contact_count() == 0 );
    }
    REQUIRE( state.sites.size() == 1 );
    const auto &canonical = state.sites.front();
    for( const character_id &id : residents ) {
        CHECK( canonical.has_member( id ) );
    }
    if( active_outings > 0 ) {
        CHECK( canonical.site_id == active_ids.back() );
        REQUIRE( canonical.radio_outing );
        CHECK( canonical.radio_outing->mission_uid == 901 );
        CHECK( canonical.count_members_in_state( member_state::outbound ) == 3 );
    }
}

TEST_CASE_METHOD( camp_roster_review_fixture, "a fixed hostile compound has one shared roster and radio",
                  "[bandit][live_world][camp_roster][compound][slow]" )
{
    using namespace bandit_live_world;
    struct compound {
        const char *source;
        int residents;
        std::size_t tiles;
        tripoint corner;
    };
    const int index = GENERATE( 0, 1, 2, 3 );
    const std::array<compound, 4> compounds{ {
        { "bandit_garage", 9, 4, { 1, 0, 1 } },
        { "ws_biker_dump", 24, 18, { 3, 3, 0 } },
        { "o_container_yard_inland_bandit", 46, 51, { 6, 2, 0 } },
        { "cannibal_camp", 14, 8, { 1, 1, 1 } }
    } };
    const auto &spec = compounds[index];
    CAPTURE( spec.source );
    const auto direction = om_direction::type::east;
    const tripoint_abs_omt placement = place( overmap_special_id( spec.source ), direction );
    const tripoint_abs_omt first_observed = placement + om_direction::rotate( spec.corner, direction );
    REQUIRE( register_abstract_sites_near( state, first_observed, 0,
                                         existing_special_lookup ).created_sites == 1 );
    REQUIRE( state.sites.size() == 1 );
    auto &site = state.sites.front();
    CHECK( site.footprint.size() == spec.tiles );
    const std::string site_id = site.site_id;
    REQUIRE( site.living_total == spec.residents );
    CHECK( site.members.empty() );
    CHECK( register_abstract_sites_near( state, placement, 12,
                                        existing_special_lookup ).created_sites == 0 );
    REQUIRE( state.sites.size() == 1 );

    const auto scan = radio_contacts::scan_nearby( placement );
    int contacts = 0;
    int frequency = 0;
    for( const auto &channel : scan.humans ) {
        ++frequency;
        for( const auto &contact : channel ) {
            CHECK( contact.site_id == site_id );
            CHECK( contact.role == ( index == 3 ? radio_contacts::human_role::cannibal :
                                    radio_contacts::human_role::bandit ) );
            npc *speaker = radio_contacts::find_speaker( contact, placement, frequency );
            REQUIRE( speaker );
            CHECK( site.has_member( speaker->getID() ) );
            ++contacts;
        }
    }
    CHECK( contacts == 1 );

    site.camp_decision.state = camp_decision_state::report_awaiting_assessment;
    REQUIRE( materialize_live_bandit_response_members_for_test( site_id ) > 0 );
    const int remaining = site.roster().unmaterialized_home_total;
    REQUIRE( radio_contacts::materialize_camp_members( site_id, remaining ) == remaining );
    REQUIRE( site.members.size() == static_cast<std::size_t>( spec.residents ) );
    CHECK( std::count_if( site.members.begin(), site.members.end(), []( const member_record &member ) {
        return member.home_spawn_tile.z() > 0;
    } ) == ( index == 2 ? 1 : 0 ) );
    std::set<character_id> early_residents;
    for( const auto &member : site.members ) {
        REQUIRE( early_residents.insert( member.npc_id ).second );
    }
    const auto footprint = site.footprint;
    for( const tripoint_abs_omt &tile : footprint ) {
        if( tile.z() == 0 ) {
            smallmap visit;
            swap_map active_visit( *visit.cast_to_map() );
            visit.generate( tile, calendar::turn, true );
        }
    }
    const site_record *visited = state.find_site( site_id );
    REQUIRE( visited );
    REQUIRE( visited->roster().valid );
    CHECK( visited->living_total == spec.residents );
    CHECK( visited->members.size() == static_cast<std::size_t>( spec.residents ) );
    for( const auto &resident : early_residents ) {
        REQUIRE( visited->has_member( resident ) );
        CHECK_FALSE( visited->find_member( resident )->pending_native_spawn );
    }
    for( const site_record &encounter : state.sites ) {
        if( encounter.site_id != site_id ) {
            CHECK( encounter.source_kind == anchor_source_kind::map_extra );
            CHECK( encounter.source_id == "mx_looters" );
        }
    }
}

TEST_CASE_METHOD( camp_roster_review_fixture, "a container yard keeps map-extra looters off its roster",
                  "[bandit][live_world][camp_roster][compound]" )
{
    using namespace bandit_live_world;
    const std::string source = "o_container_yard_inland_bandit";
    const tripoint_abs_omt yard = place( overmap_special_id( source ) );
    const tripoint_abs_omt fence = yard + point( 0, 2 );
    smallmap visit;
    swap_map active_visit( *visit.cast_to_map() );
    visit.generate( fence, calendar::turn, true );
    // Give the looter extra passable squares regardless of the random yard fixtures.
    visit.cast_to_map()->draw_fill_background( ter_str_id( "t_pavement" ) );
    const auto count_looters = [&]() {
        const auto *encounter = find_site_by_source( state, "mx_looters" );
        return encounter ? encounter->members.size() : 0;
    };
    const auto before = count_looters();
    MapExtras::apply_function( map_extra_id( "mx_looters" ), *visit.cast_to_map(),
                              project_to<coords::sm>( fence ) );
    CHECK( count_looters() > before );
    const auto *camp = find_site_by_source( state, source );
    REQUIRE( camp );
    CHECK( camp->members.empty() );
    CHECK( camp->living_total == 46 );
}

TEST_CASE_METHOD( camp_roster_review_fixture, "an already visited garage adopts saved survivors",
                  "[bandit][live_world][camp_roster][compound]" )
{
    using namespace bandit_live_world;
    const tripoint_abs_omt garage = place( overmap_special_id( "bandit_garage" ) );
    for( const point &offset : { point::zero, point::east } ) {
        smallmap visit;
        swap_map active_visit( *visit.cast_to_map() );
        visit.generate( garage + offset, calendar::turn, true );
    }
    REQUIRE( state.sites.size() == 1 );
    const auto &members = state.sites.front().members;
    REQUIRE( members.size() == 9 );
    const character_id casualty = members.back().npc_id;
    std::set<character_id> survivors;
    for( const auto &member : members ) {
        if( member.npc_id != casualty ) {
            survivors.insert( member.npc_id );
        }
    }
    auto dead_npc = overmap_buffer.remove_npc( casualty );
    REQUIRE( dead_npc );
    if( dead_npc->get_faction() ) {
        dead_npc->get_faction()->remove_member( casualty );
    }
    // Simulate a save made before garage NPCs were tracked by the overmap.
    state.sites.clear();
    REQUIRE( register_abstract_sites_near( state, garage, 3, existing_special_lookup ).created_sites == 1 );
    REQUIRE( state.sites.size() == 1 );
    const auto &site = state.sites.front();
    CHECK( site.roster().valid );
    CHECK( site.living_total == 8 );
    CHECK( site.roster().unmaterialized_home_total == 0 );
    CHECK_FALSE( site.has_member( casualty ) );
    for( const auto &id : survivors ) {
        REQUIRE( site.has_member( id ) );
        const auto resident = overmap_buffer.find_npc( id );
        REQUIRE( resident );
        CHECK( site.find_member( id )->npc_template_id == resident->idz.str() );
    }
}

TEST_CASE_METHOD( camp_roster_review_fixture,
                  "a partial legacy biker dump keeps survivors and budgets untouched columns",
                  "[bandit][live_world][camp_roster][compound]" )
{
    using namespace bandit_live_world;
    const std::string source = "ws_biker_dump";
    const tripoint_abs_omt dump = place( overmap_special_id( source ) );
    const bool occupied_column_visited = GENERATE( false, true );
    const std::array<tripoint_abs_omt, 2> occupied_columns{
        dump + point( 2, 1 ), dump + point( 2, 2 )
    };
    {
        smallmap visit;
        swap_map active_visit( *visit.cast_to_map() );
        visit.generate( dump, calendar::turn, true );
    }
    REQUIRE( state.sites.size() == 1 );
    REQUIRE( state.sites.front().members.empty() );
    const int supply_per_resident = state.sites.front().supply_units / 24;
    REQUIRE( supply_per_resident > 0 );
    character_id casualty;
    std::set<character_id> survivors;
    if( occupied_column_visited ) {
        for( const tripoint_abs_omt &tile : occupied_columns ) {
            smallmap visit;
            swap_map active_visit( *visit.cast_to_map() );
            visit.generate( tile, calendar::turn, true );
        }
        REQUIRE( state.sites.front().members.size() > 1 );
        casualty = state.sites.front().members.back().npc_id;
        for( const member_record &member : state.sites.front().members ) {
            if( member.npc_id != casualty ) {
                survivors.insert( member.npc_id );
            }
        }
        auto dead = overmap_buffer.remove_npc( casualty );
        REQUIRE( dead );
        if( dead->get_faction() ) {
            dead->get_faction()->remove_member( casualty );
        }
    }

    // The old save has generated submaps and surviving NPCs, but no camp ledger.
    state.sites.clear();
    REQUIRE( register_abstract_sites_near( state, dump, 4, existing_special_lookup ).created_sites == 1 );
    REQUIRE( state.sites.size() == 1 );
    const int expected = occupied_column_visited ? 23 : 24;
    REQUIRE( state.sites.front().roster().valid );
    CHECK( state.sites.front().living_total == expected );
    CHECK( state.sites.front().supply_accounted_living_total == expected );
    CHECK( state.sites.front().supply_units == expected * supply_per_resident );
    CHECK( state.sites.front().members.size() == survivors.size() );
    for( const character_id &id : survivors ) {
        CHECK( state.sites.front().has_member( id ) );
    }
    const auto scan = radio_contacts::scan_nearby( dump );
    int contacts = 0;
    for( const auto &channel : scan.humans ) {
        for( const radio_contacts::human_contact &contact : channel ) {
            if( contact.site_id == state.sites.front().site_id ) {
                ++contacts;
            }
        }
    }
    CHECK( contacts == 1 );
    const auto footprint = state.sites.front().footprint;
    for( const tripoint_abs_omt &tile : footprint ) {
        if( tile.z() != 0 || tile == dump ||
            ( occupied_column_visited &&
              std::find( occupied_columns.begin(), occupied_columns.end(), tile ) != occupied_columns.end() ) ) {
            continue;
        }
        smallmap visit;
        swap_map active_visit( *visit.cast_to_map() );
        visit.generate( tile, calendar::turn, true );
    }
    REQUIRE( state.sites.size() == 1 );
    CHECK( state.sites.front().roster().valid );
    CHECK( state.sites.front().living_total == expected );
    CHECK( state.sites.front().roster().unmaterialized_home_total == 0 );
    CHECK_FALSE( state.sites.front().has_member( casualty ) );
}

TEST_CASE_METHOD( camp_roster_review_fixture,
                  "a partial legacy cannibal camp keeps its survivors and untouched roster",
                  "[bandit][live_world][camp_roster][compound]" )
{
    using namespace bandit_live_world;
    const std::string source = "cannibal_camp";
    const tripoint_abs_omt camp = place( overmap_special_id( source ) );
    {
        smallmap visit;
        swap_map active_visit( *visit.cast_to_map() );
        visit.generate( camp, calendar::turn, true );
    }
    REQUIRE( state.sites.size() == 1 );
    REQUIRE( state.sites.front().members.size() == 4 );
    std::vector<character_id> survivors;
    for( const auto &member : state.sites.front().members ) {
        survivors.push_back( member.npc_id );
    }
    const character_id casualty = survivors.back();
    survivors.pop_back();
    const auto dead = overmap_buffer.remove_npc( casualty );
    REQUIRE( dead );
    if( dead->get_faction() ) {
        dead->get_faction()->remove_member( casualty );
    }
    state.sites.clear();
    REQUIRE( register_abstract_sites_near( state, camp, 3, existing_special_lookup ).created_sites == 1 );
    state = round_trip( state );
    REQUIRE( state.sites.size() == 1 );
    const auto &site = state.sites.front();
    CHECK( site.roster().valid );
    CHECK( site.living_total == 13 );
    CHECK( site.roster().unmaterialized_home_total == 10 );
    CHECK( site.supply_accounted_living_total == 13 );
    CHECK_FALSE( site.has_member( casualty ) );
    for( const character_id &id : survivors ) {
        CHECK( site.has_member( id ) );
    }
}

TEST_CASE_METHOD( camp_roster_review_fixture, "a roof-first legacy placement keeps the garage ground floor",
                  "[bandit][live_world][camp_roster][compound]" )
{
    using namespace bandit_live_world;
    const tripoint_abs_omt garage = place( overmap_special_id( "bandit_garage" ) );
    const auto region = overmap_buffer.get_existing_om_global( garage );
    REQUIRE( region.om );
    region.om->clear_overmap_special_placements();
    region.om->unserialize( json_loader::from_string(
                                R"({"overmap_special_placements":[{"special":"bandit_garage","placements":[{"points":[{"p":[26,10,1]},{"p":[26,10,0]},{"p":[27,10,0]},{"p":[27,10,1]}]}]}]})" )
                            .get_object() );
    const tripoint_abs_omt roof( garage.xy(), 1 );
    REQUIRE( region.om->overmap_special_origin_at( region.local ) ==
             std::optional<tripoint_om_omt>( tripoint_om_omt( 26, 10, 1 ) ) );
    const bool existing_roof_roster = GENERATE( false, true );
    const std::string prior_id = "overmap_special:bandit_garage@" + roof.to_string_writable();
    if( existing_roof_roster ) {
        site_record legacy;
        legacy.site_id = prior_id;
        legacy.anchor = roof;
        legacy.footprint = { roof, roof + point::east };
        legacy.source_id = "bandit_garage";
        legacy.source_kind = anchor_source_kind::overmap_special;
        legacy.site_kind = owned_site_kind::bandit_camp;
        legacy.living_total = 8;
        state.sites.push_back( legacy );
    }
    CHECK( register_abstract_sites_near( state, roof, 0, existing_special_lookup ).created_sites ==
           ( existing_roof_roster ? 0 : 1 ) );
    REQUIRE( state.sites.size() == 1 );
    const auto &site = state.sites.front();
    CHECK( site.anchor == garage );
    CHECK( site.living_total == ( existing_roof_roster ? 8 : 9 ) );
    if( existing_roof_roster ) {
        CHECK( site.site_id == prior_id );
    }
    CHECK( site.footprint.size() == 4 );
    CHECK( std::count( site.footprint.begin(), site.footprint.end(), garage ) == 1 );
    CHECK( std::count( site.footprint.begin(), site.footprint.end(), garage + point::east ) == 1 );
    CHECK( register_abstract_sites_near( state, garage + point::east, 0,
                                        existing_special_lookup ).created_sites == 0 );
    CHECK( state.sites.size() == 1 );
}

TEST_CASE_METHOD( camp_roster_review_fixture,
                  "offscreen garage residents take their authored ground positions",
                  "[bandit][live_world][camp_roster][compound]" )
{
    using namespace bandit_live_world;
    const tripoint_abs_omt garage = place( overmap_special_id( "bandit_garage" ) );
    REQUIRE( register_abstract_sites_near( state, garage, 2, existing_special_lookup ).created_sites == 1 );
    REQUIRE( state.sites.size() == 1 );
    const std::string site_id = state.sites.front().site_id;
    REQUIRE( radio_contacts::materialize_camp_members( site_id, 9 ) == 9 );
    const std::map<point, std::string> expected{
        { { 4, 9 }, "bandit" }, { { 22, 13 }, "bandit" }, { { 34, 11 }, "thug" },
        { { 27, 17 }, "thug" }, { { 30, 7 }, "thug" }, { { 21, 6 }, "bandit_mechanic" },
        { { 22, 18 }, "bandit_mechanic" }, { { 38, 12 }, "bandit_trader" },
        { { 28, 7 }, "hells_raiders_boss" }
    };
    const tripoint_abs_ms origin = project_to<coords::ms>( garage );
    std::map<character_id, tripoint_abs_ms> positions;
    std::set<point> occupied;
    for( const member_record &member : state.sites.front().members ) {
        const auto resident = overmap_buffer.find_npc( member.npc_id );
        REQUIRE( resident );
        const tripoint_abs_ms pos = resident->pos_abs();
        CHECK( pos.z() == 0 );
        const point offset = ( pos - origin ).xy().raw();
        CHECK( occupied.insert( offset ).second );
        REQUIRE( expected.count( offset ) == 1 );
        CHECK( resident->idz.str() == expected.at( offset ) );
        positions.emplace( member.npc_id, pos );
    }
    REQUIRE( positions.size() == expected.size() );
    state = round_trip( state );
    for( const point &offset : { point::zero, point::east } ) {
        smallmap visit;
        swap_map active_visit( *visit.cast_to_map() );
        visit.generate( garage + offset, calendar::turn, true );
    }
    REQUIRE( state.sites.size() == 1 );
    CHECK( state.sites.front().living_total == 9 );
    REQUIRE( state.sites.front().members.size() == 9 );
    for( const auto &[id, pos] : positions ) {
        const member_record *member = state.sites.front().find_member( id );
        REQUIRE( member );
        CHECK_FALSE( member->pending_native_spawn );
        const auto resident = overmap_buffer.find_npc( id );
        REQUIRE( resident );
        CHECK( resident->pos_abs() == pos );
    }
}

TEST_CASE_METHOD( camp_roster_review_fixture,
                  "a two-bandit cabin can accept a radio meeting and split its dispatch",
                  "[bandit][live_world][camp_roster][radio_meeting]" )
{
    using namespace bandit_live_world;
    const tripoint_abs_omt cabin = place( overmap_special_id( "bandit_cabin" ) );
    const auto region = overmap_buffer.get_existing_om_global( cabin );
    REQUIRE( region.om );
    overmap_buffer.clear_mongroups();
    for( int x = -3; x <= 9; ++x ) {
        for( int y = -4; y <= 4; ++y ) {
            if( x != 0 || y != 0 ) {
                region.om->ter_set( region.local + point( x, y ), oter_id( "field" ) );
            }
        }
    }
    REQUIRE( register_abstract_sites_near( state, cabin, 0, existing_special_lookup ).created_sites == 1 );
    REQUIRE( state.sites.size() == 1 );
    const std::string site_id = state.sites.front().site_id;
    const tripoint_abs_omt meeting = cabin + point( 5, 0 );
    avatar &player = get_avatar();
    player.reset_all_missions();
    const tripoint_abs_ms previous_player_pos = player.pos_abs();
    player.set_pos_abs_only( project_to<coords::ms>( meeting ) );
    REQUIRE( player.pos_abs_omt() == meeting );
    const auto scan = radio_contacts::scan_nearby( meeting );
    int channel = 0;
    for( std::size_t i = 0; i < scan.humans.size(); ++i ) {
        for( const auto &contact : scan.humans[i] ) {
            if( contact.site_id == site_id ) {
                channel = static_cast<int>( i ) + 1;
            }
        }
    }
    REQUIRE( channel > 0 );
    const radio_contacts::human_contact contact{ radio_contacts::human_role::bandit, {}, site_id };
    const std::string memory_key = radio_memory::key_for( contact, player.getID() );
    const std::size_t old_meeting_events = recent_meeting_events( memory_key ).size();
    npc *speaker = radio_contacts::find_speaker( contact, meeting, channel );
    REQUIRE( speaker );
    const character_id speaker_id = speaker->getID();
    CHECK( state.sites.front().members.size() == 1 );
    REQUIRE( mission_type_id( "MISSION_RADIO_MEETING" ).is_valid() );
    REQUIRE( state.sites.front().roster().ready_total == 2 );
    REQUIRE( radio_contacts::find_speaker( contact, player.pos_abs_omt(), channel, speaker_id ) == speaker );
    REQUIRE( overmap_buffer.is_safe( meeting ) );
    REQUIRE_FALSE( overmap_buffer.get_travel_path( speaker->pos_abs_omt(), meeting,
                   overmap_path_params::for_npc() ).points.empty() );
    radio_meeting::offer offer;
    offer.landmark = meeting;
    const time_point previous_turn = calendar::turn;
    mission *quest = nullptr;
    on_out_of_scope restore( [&quest, &player, previous_player_pos, previous_turn]() {
        player.reset_all_missions();
        player.set_pos_abs_only( previous_player_pos );
        if( quest ) {
            for( const std::string prefix : { "result_", "contact_", "separation_" } ) {
                get_globals().remove_global_value( "radio_meeting_robbery_" + prefix +
                                                    std::to_string( quest->get_id() ) );
            }
            quest->remove_active_world_mission( *quest );
        }
        calendar::turn = previous_turn;
    } );

    REQUIRE( radio_meeting::accept( player, contact, speaker_id, channel, offer ) ==
             radio_meeting::acceptance::agreed );
    REQUIRE( player.get_active_missions().size() == 1 );
    quest = player.get_active_missions().front();
    state = round_trip( state );
    auto &site = state.sites.front();
    REQUIRE( site.roster().valid );
    REQUIRE( site.radio_outing );
    auto &dispatch = *site.radio_outing;
    REQUIRE( dispatch.members.size() == 2 );
    CHECK( dispatch.members.front() == speaker_id );
    CHECK( dispatch.mission_uid == quest->get_id() );
    CHECK( site.roster().physically_present_total == 0 );
    CHECK( dispatch.arrival_deadline_turn == to_turn<int>( previous_turn + 6_hours ) );
    const character_id lookout_id = dispatch.members.back();
    const auto lookout = overmap_buffer.find_npc( lookout_id );
    REQUIRE( lookout );
    CHECK( speaker->goal == dispatch.split_tile );
    CHECK( lookout->goal == dispatch.split_tile );
    CHECK( speaker->has_active_operation_duty() );
    CHECK( lookout->has_active_operation_duty() );

    SECTION( "the visible pair hails once and the split speaker offers a friendly handoff" ) {
        smallmap approach;
        map &here = *approach.cast_to_map();
        swap_map active_approach( here );
        approach.generate( dispatch.split_tile, calendar::turn, true );
        for( const tripoint_bub_ms &tile : here.points_in_rectangle(
                 tripoint_bub_ms( 0, 0, 0 ), tripoint_bub_ms( 23, 23, 0 ) ) ) {
            here.ter_set( tile, ter_id( "t_floor" ) );
        }
        player.set_pos_abs_only( here.get_abs( tripoint_bub_ms( 12, 12, 0 ) ) );
        speaker->spawn_at_precise( here.get_abs( tripoint_bub_ms( 20, 12, 0 ) ) );
        lookout->spawn_at_precise( here.get_abs( tripoint_bub_ms( 12, 8, 0 ) ) );
        g->load_npcs( &here );
        on_out_of_scope unload( [&]() {
            g->remove_npc( speaker_id );
            g->remove_npc( lookout_id );
        } );
        REQUIRE( speaker->is_active() );
        REQUIRE( lookout->is_active() );
        set_time_to_day();
        dispatch.arrival_deadline_turn = to_turn<int>( calendar::turn + 6_hours );
        REQUIRE( player.sees_without_clairvoyance( here, *speaker ) );
        REQUIRE( player.sees_without_clairvoyance( here, *lookout ) );
        CHECK( radio_meeting::take_camp_hail( player ) == nullptr );

        speaker->setpos( here, tripoint_bub_ms( 15, 12, 0 ), false );
        const tripoint_bub_ms blocker( 12, 10, 0 );
        here.ter_set( blocker, ter_id( "t_wall" ) );
        here.build_map_cache( 0 );
        CHECK_FALSE( player.sees_without_clairvoyance( here, *lookout ) );
        CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
        dispatch.split = true;
        CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
        REQUIRE( speaker->get_faction() );
        CHECK( speaker->get_faction()->id == faction_id( "hells_raiders" ) );
        CHECK_FALSE( lookout->guaranteed_hostile() );
        CHECK_FALSE( speaker->guaranteed_hostile() );
        CHECK( speaker->attitude_to( player ) == Creature::Attitude::NEUTRAL );
        CHECK( speaker->pick_talk_topic( player ) == speaker->chatbin.talk_stranger_friendly );
        REQUIRE( speaker->sees( here, player ) );
        speaker->set_moves( to_moves<int>( 1_seconds ) );
        speaker->move();
        CHECK_FALSE( speaker->is_enemy() );
        CHECK( radio_meeting::greet_handoff( player, *speaker ) );

        SECTION( "closing the friendly conversation recalls the lookout even after the handoff" ) {
            REQUIRE_FALSE( radio_meeting::settle_handoff( player, *speaker ).empty() );
            REQUIRE_FALSE( quest->in_progress() );
            const tripoint_abs_omt rendezvous = speaker->pos_abs_omt();
            lookout->spawn_at_precise( project_to<coords::ms>( dispatch.hiding_tile ) );
            REQUIRE( lookout->pos_abs_omt() != rendezvous );
            radio_meeting::note_bandit_conversation_closed( player, *speaker );
            CHECK( radio_meeting::bandit_regrouping( *speaker, quest->get_id() ) );
            CHECK( lookout->goal == rendezvous );
            radio_meeting::service_camp_outings();
            REQUIRE( site.radio_outing );
            CHECK_FALSE( dispatch.returning );
            CHECK( lookout->goal == rendezvous );
            CHECK_FALSE( lookout->guaranteed_hostile() );

            // Finish the strategic leg and run the actual NPC movement for the local approach.
            lookout->spawn_at_precise( here.get_abs( tripoint_bub_ms( 12, 8, 0 ) ) );
            player.set_pos_abs_only( here.get_abs( tripoint_bub_ms( 4, 12, 0 ) ) );
            here.ter_set( blocker, ter_id( "t_floor" ) );
            for( int y = 6; y <= 16; ++y ) {
                here.ter_set( tripoint_bub_ms( 7, y, 0 ), ter_id( "t_wall" ) );
            }
            here.build_map_cache( 0 );
            REQUIRE( rl_dist( lookout->pos_abs(), speaker->pos_abs() ) > 1 );
            REQUIRE_FALSE( lookout->sees( here, player ) );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            const tripoint_bub_ms corpse_pos = lookout->pos_bub( here );
            const item &corpse = here.add_item_or_charges(
                                     corpse_pos, item::make_corpse( mtype_id( "mon_zombie" ) ) );
            here.process_items();
            const int corpse_damage = corpse.damage();
            // Model a save made while the lookout was pulping on this order.
            lookout->pulp_location = here.get_abs( corpse_pos );
            const activity_id pulping( "ACT_PULP" );
            lookout->activity = player_activity( pulp_activity_actor( *lookout->pulp_location ) );
            REQUIRE( lookout->activity.id() == pulping );
            for( int step = 0; step < 20 && rl_dist( lookout->pos_abs(), speaker->pos_abs() ) > 1; ++step ) {
                calendar::turn += 1_turns;
                CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
                lookout->set_moves( to_moves<int>( 1_seconds ) );
                lookout->move();
                CHECK( lookout->activity.id() != pulping );
            }
            CHECK( corpse.damage() == corpse_damage );
            REQUIRE( rl_dist( lookout->pos_abs(), speaker->pos_abs() ) <= 1 );
            CHECK_FALSE( lookout->is_enemy() );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            player.set_pos_abs_only( here.get_abs( tripoint_bub_ms( 12, 12, 0 ) ) );
            here.build_map_cache( 0 );
            CHECK( radio_meeting::take_camp_hail( player ) == speaker );
            radio_meeting::note_bandit_conversation_closed( player, *speaker );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
        }

        SECTION( "the unsplit pair hails on sight and can still retaliate" ) {
            dispatch.split = false;
            here.ter_set( blocker, ter_id( "t_floor" ) );
            here.build_map_cache( 0 );
            REQUIRE( lookout->sees( here, player ) );
            lookout->set_moves( to_moves<int>( 1_seconds ) );
            lookout->move();
            CHECK_FALSE( lookout->is_enemy() );
            CHECK( radio_meeting::take_camp_hail( player ) == speaker );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            speaker->on_attacked( player );
            CHECK( speaker->is_enemy() );
        }

        SECTION( "a lookout demands payment on sight before combat" ) {
            REQUIRE( radio_meeting::recruit_bandit_under_cover( player, *speaker ) );
            radio_meeting::note_bandit_conversation_closed( player, *speaker );
            const tripoint_bub_ms walking_away( 12, 12, 0 );
            const tripoint_bub_ms out_of_sight( 12, 19, 0 );
            for( int y = 6; y <= 17; ++y ) {
                here.ter_set( tripoint_bub_ms( 16, y, 0 ), ter_id( "t_wall" ) );
            }
            for( int x = 0; x < 24; ++x ) {
                here.ter_set( tripoint_bub_ms( x, 16, 0 ), ter_id( "t_wall" ) );
            }
            speaker->setpos( here, tripoint_bub_ms( 18, 12, 0 ), false );
            here.build_map_cache( 0 );
            REQUIRE_FALSE( lookout->sees( here, player ) );
            radio_meeting::service_camp_combat( player );
            CHECK_FALSE( radio_meeting::camp_combat_active( quest->get_id() ) );

            here.ter_set( blocker, ter_id( "t_floor" ) );
            here.build_map_cache( 0 );
            REQUIRE( lookout->sees( here, player ) );
            const efftype_id running_away( "npc_run_away" );
            lookout->add_effect( running_away, 1_minutes );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            lookout->remove_effect( running_away );

            const tripoint_bub_ms beyond_talk_range( 12, 15, 0 );
            player.set_pos_abs_only( here.get_abs( beyond_talk_range ) );
            here.build_map_cache( 0 );
            REQUIRE( lookout->sees( here, player ) );
            REQUIRE( rl_dist( lookout->pos_abs(), player.pos_abs() ) > 6 );
            radio_meeting::service_camp_combat( player );
            CHECK_FALSE( radio_meeting::camp_combat_active( quest->get_id() ) );
            CHECK_FALSE( lookout->is_enemy() );
            CHECK( speaker->is_player_ally() );
            CHECK( lookout->attitude_to( *speaker ) == Creature::Attitude::FRIENDLY );
            CHECK( speaker->attitude_to( *lookout ) == Creature::Attitude::FRIENDLY );

            REQUIRE_FALSE( speaker->sees( here, *lookout ) );
            REQUIRE( radio_meeting::take_camp_hail( player ) == lookout.get() );
            CHECK_FALSE( radio_meeting::camp_combat_active( quest->get_id() ) );
            CHECK_FALSE( lookout->is_enemy() );
            CHECK_FALSE( speaker->is_player_ally() );
            CHECK_FALSE( quest->in_progress() );
            CHECK_FALSE( quest->has_failed() );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            REQUIRE( radio_meeting::settle_camp_reveal( player, *lookout, false ) );
            REQUIRE( radio_meeting::camp_combat_active( quest->get_id() ) );
            CHECK( lookout->get_attitude() == NPCATT_KILL );
            CHECK_FALSE( speaker->is_enemy() );

            for( int y = 6; y < 16; ++y ) {
                here.ter_set( tripoint_bub_ms( 16, y, 0 ), ter_id( "t_floor" ) );
            }
            speaker->setpos( here, blocker, false );
            here.build_map_cache( 0 );
            REQUIRE( speaker->sees( here, *lookout ) );
            REQUIRE( lookout->sees( here, *speaker ) );
            lookout->regen_ai_cache();
            CHECK_FALSE( lookout->wont_hit_friend( player.pos_bub( here ),
                                                   item( itype_id( "rock" ) ), true ) );
            radio_meeting::service_camp_combat( player );
            CHECK( speaker->get_attitude() == NPCATT_KILL );
            CHECK_FALSE( speaker->is_player_ally() );

            player.set_pos_abs_only( here.get_abs( out_of_sight ) );
            here.build_map_cache( 0 );
            REQUIRE_FALSE( lookout->sees( here, player ) );
            REQUIRE_FALSE( speaker->sees( here, player ) );
            radio_meeting::service_camp_combat( player );
            calendar::turn += 4_minutes;
            player.set_pos_abs_only( here.get_abs( walking_away ) );
            here.build_map_cache( 0 );
            REQUIRE( lookout->sees( here, player ) );
            radio_meeting::service_camp_combat( player );
            REQUIRE_FALSE( dispatch.returning );
            player.set_pos_abs_only( here.get_abs( out_of_sight ) );
            here.build_map_cache( 0 );
            radio_meeting::service_camp_combat( player );
            calendar::turn += 1_minutes;
            radio_meeting::service_camp_combat( player );
            CHECK_FALSE( dispatch.returning );

            g->remove_npc( lookout_id );
            REQUIRE_FALSE( lookout->is_active() );
            calendar::turn += 5_minutes;
            radio_meeting::service_camp_combat( player );
            CHECK_FALSE( dispatch.returning );
            g->load_npcs( &here );
            REQUIRE( lookout->is_active() );
            radio_meeting::service_camp_combat( player );
            calendar::turn += 5_minutes;
            radio_meeting::service_camp_combat( player );
            REQUIRE( dispatch.returning );
            CHECK_FALSE( radio_meeting::camp_combat_active( quest->get_id() ) );
            CHECK_FALSE( speaker->guaranteed_hostile() );
            CHECK_FALSE( lookout->guaranteed_hostile() );
            radio_meeting::service_camp_combat( player );
            const auto events = recent_meeting_events( memory_key );
            REQUIRE( events.size() == old_meeting_events + 1 );
            CHECK( events.back() == "You fought and they got away." );
        }

        SECTION( "a player attack skips the demand and crew flight is a separate outcome" ) {
            lookout->set_guard_pos( lookout->pos_abs() );
            lookout->set_mission( NPC_MISSION_GUARD );
            lookout->on_attacked( player );
            REQUIRE( radio_meeting::camp_combat_active( quest->get_id() ) );
            CHECK( lookout->is_enemy() );
            CHECK_FALSE( lookout->is_guarding() );
            CHECK_FALSE( lookout->get_guard_post() );
            CHECK( radio_meeting::has_camp_order( *lookout ) );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            lookout->set_attitude( NPCATT_FLEE_TEMP );
            radio_meeting::service_camp_combat( player );
            CHECK_FALSE( dispatch.returning );
            speaker->set_attitude( NPCATT_FLEE_TEMP );
            radio_meeting::service_camp_combat( player );
            REQUIRE( dispatch.returning );
            CHECK_FALSE( lookout->guaranteed_hostile() );
            const auto events = recent_meeting_events( memory_key );
            REQUIRE( events.size() == old_meeting_events + 1 );
            CHECK( events.back() == "You fought and had to retreat." );
        }

        SECTION( "leaving before the crew sees the player ends the visit without combat" ) {
            radio_meeting::note_bandit_conversation_closed( player, *speaker );
            radio_meeting::service_camp_combat( player );
            CHECK_FALSE( radio_meeting::camp_combat_active( quest->get_id() ) );
            dispatch.departure_turn = to_turn<int>( calendar::turn + 2_hours );
            calendar::turn += 2_hours;
            radio_meeting::service_camp_outings();
            REQUIRE( site.radio_outing );
            CHECK( dispatch.returning );
            const auto events = recent_meeting_events( memory_key );
            REQUIRE( events.size() == old_meeting_events + 1 );
            CHECK( events.back() == "You met them, but the ambush never happened." );
        }

        SECTION( "a recruited bandit drops cover once the crew arrives or both cross the OMT boundary" ) {
            const bool cross_boundary = GENERATE( false, true );
            const bool missing_saved_order = GENERATE( false, true );
            const std::string camp_order_key = "radio_meeting_camp_mission";
            const faction_id original_faction = speaker->get_fac_id();
            const std::string original_topic = speaker->chatbin.first_topic;
            const tripoint_abs_omt origin = speaker->pos_abs_omt();
            const int player_cash = player.cash;
            const int bandit_cash = speaker->cash;
            on_out_of_scope remove_follower( [&]() {
                g->remove_npc_follower( speaker_id );
            } );
            CHECK_FALSE( radio_meeting::recruit_bandit_under_cover( player, *lookout ) );
            REQUIRE( radio_meeting::recruit_bandit_under_cover( player, *speaker ) );
            CHECK( speaker->is_player_ally() );
            CHECK( speaker->is_following() );
            CHECK( g->get_follower_list().count( speaker_id ) == 1 );
            CHECK( player.cash == player_cash );
            CHECK( speaker->cash == bandit_cash );
            radio_meeting::note_bandit_conversation_closed( player, *speaker );
            radio_meeting::service_camp_outings();
            REQUIRE( site.radio_outing );
            CHECK( site.find_member( speaker_id )->state == member_state::outbound );
            auto travel_candidates = overmap_buffer.get_npcs_near_omt( player.pos_abs_omt(), 40 );
            REQUIRE( std::any_of( travel_candidates.begin(), travel_candidates.end(),
            [&]( const auto & who ) { return who.get() == speaker; } ) );
            radio_meeting::append_travel_candidates( player, travel_candidates );
            CHECK_FALSE( radio_meeting::has_camp_order( *speaker ) );
            CHECK( radio_meeting::camp_members_share_cover( *speaker, *lookout ) );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            const tripoint_abs_ms player_position = player.pos_abs();
            player.set_pos_abs_only( here.get_abs( tripoint_bub_ms( 6, 12, 0 ) ) );
            const int initial_distance = rl_dist( player.pos_abs(), speaker->pos_abs() );
            for( int step = 0; step < 5 && rl_dist( player.pos_abs(), speaker->pos_abs() ) >= initial_distance;
                 ++step ) {
                // Let the speaker process the turn before choosing an action, as in play.
                run_npc_turn( *speaker );
            }
            CHECK( rl_dist( player.pos_abs(), speaker->pos_abs() ) < initial_distance );
            player.set_pos_abs_only( player_position );
            const auto check_reveal = [&]() {
                REQUIRE( radio_meeting::take_camp_hail( player ) == speaker );
                CHECK_FALSE( speaker->is_player_ally() );
                CHECK_FALSE( speaker->is_following() );
                CHECK( radio_meeting::has_camp_order( *speaker ) );
                CHECK( g->get_follower_list().count( speaker_id ) == 0 );
                CHECK( speaker->get_fac_id() == original_faction );
                CHECK( speaker->chatbin.first_topic == original_topic );
                CHECK_FALSE( quest->in_progress() );
                CHECK_FALSE( quest->has_failed() );
                CHECK_FALSE( radio_meeting::recruit_bandit_under_cover( player, *speaker ) );
                CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            };
            if( cross_boundary ) {
                const tripoint_abs_omt destination( origin.x() + 1, origin.y(), origin.z() );
                smallmap next_tile;
                map &next = *next_tile.cast_to_map();
                swap_map active_next_tile( next );
                next_tile.generate( destination, calendar::turn, true );
                next.load( project_to<coords::sm>( destination ) - point( 1, 0 ), false );
                for( const tripoint_bub_ms &tile : next.points_in_rectangle(
                         tripoint_bub_ms( 0, 0, 0 ), tripoint_bub_ms( 23, 23, 0 ) ) ) {
                    next.ter_set( tile, ter_id( "t_floor" ) );
                    next.furn_set( tile, furn_str_id::NULL_ID() );
                }
                const tripoint_bub_ms player_pos( 14, 12, 0 );
                const tripoint_bub_ms speaker_pos( 13, 12, 0 );
                const tripoint_bub_ms lookout_pos( 8, 8, 0 );
                for( int y = 0; y < 24; ++y ) {
                    if( y != 11 ) {
                        next.ter_set( tripoint_bub_ms( 11, y, 0 ), ter_id( "t_wall" ) );
                    }
                }
                lookout->setpos( next, lookout_pos, false );
                speaker->setpos( next, tripoint_bub_ms( 10, 12, 0 ), false );
                player.set_pos_abs_only( next.get_abs( player_pos ) );
                next.build_map_cache( 0 );
                REQUIRE_FALSE( lookout->sees( next, player ) );
                REQUIRE( player.pos_abs_omt() == destination );
                CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
                CHECK( speaker->is_player_ally() );
                speaker->setpos( next, speaker_pos, false );
                REQUIRE( speaker->pos_abs_omt() == destination );
                REQUIRE( lookout->pos_abs_omt() == origin );
                next.build_map_cache( 0 );
                REQUIRE( player.sees_without_clairvoyance( next, *speaker ) );
                while( !calendar::once_every( 5_turns ) ) {
                    calendar::turn += 1_turns;
                }
                if( missing_saved_order ) {
                    speaker->remove_value( camp_order_key );
                }
                check_reveal();
                REQUIRE( lookout->get_guard_post() );
                CHECK( project_to<coords::omt>( *lookout->get_guard_post() ) == destination );
                CHECK( std::find( lookout->path.begin(), lookout->path.end(),
                                  tripoint_bub_ms( 11, 11, 0 ) ) != lookout->path.end() );
                for( int step = 0; step < 15 && lookout->pos_abs_omt() == origin; ++step ) {
                    calendar::turn += 1_turns;
                    lookout->set_moves( to_moves<int>( 1_seconds ) );
                    lookout->move();
                }
                CHECK( lookout->pos_abs_omt() == destination );
            } else {
                lookout->setpos( here, speaker->pos_bub( here ) + point( 0, -1 ), false );
                here.build_map_cache( 0 );
                check_reveal();
                REQUIRE( speaker->is_guarding() );
                REQUIRE( radio_meeting::settle_camp_reveal( player, *speaker, false ) );
                CHECK_FALSE( speaker->is_guarding() );
                CHECK_FALSE( speaker->get_guard_post() );
                CHECK( radio_meeting::has_camp_order( *speaker ) );

                // Recreate a save made before hostility canceled the waiting post.
                speaker->set_guard_pos( speaker->pos_abs() );
                speaker->set_mission( NPC_MISSION_GUARD );
                radio_meeting::service_camp_combat( player );
                CHECK_FALSE( speaker->is_guarding() );
                CHECK_FALSE( speaker->get_guard_post() );
                CHECK( radio_meeting::has_camp_order( *speaker ) );
                if( missing_saved_order ) {
                    speaker->remove_value( camp_order_key );
                }
                speaker->set_attitude( NPCATT_FLEE_TEMP );
                lookout->set_attitude( NPCATT_FLEE_TEMP );
                radio_meeting::service_camp_combat( player );
                REQUIRE( dispatch.returning );
                CHECK( radio_meeting::has_camp_order( *speaker ) );
                radio_meeting::service_camp_outings();
                REQUIRE( site.radio_outing );
                for( npc *who : { speaker, lookout.get() } ) {
                    const auto *member = site.find_member( who->getID() );
                    REQUIRE( member );
                    CHECK( who->is_travelling() );
                    CHECK( who->goal == project_to<coords::omt>( member->home_spawn_tile ) );
                    who->spawn_at_precise( member->home_spawn_tile );
                }
                radio_meeting::service_camp_outings();
                CHECK_FALSE( site.radio_outing );
                CHECK( site.find_member( speaker_id )->state == member_state::at_home );
                CHECK( site.find_member( lookout_id )->state == member_state::at_home );
            }
        }
        return;
    }

    SECTION( "a timed-out outing releases its reservation before the split" ) {
        calendar::turn = previous_turn + 6_hours;
        radio_meeting::service_camp_outings();
        CHECK_FALSE( site.radio_outing );
        CHECK( site.roster().ready_concrete_total == 2 );
        CHECK( quest->has_failed() );
        const auto events = recent_meeting_events( memory_key );
        REQUIRE( events.size() == old_meeting_events + 1 );
        CHECK( events.back() == "You never reached the spot." );
        return;
    }

    SECTION( "native death cleanup cannot leave a lookout permanently missing" ) {
        {
            smallmap visit;
            swap_map active_visit( *visit.cast_to_map() );
            visit.generate( dispatch.split_tile, calendar::turn, true );
            lookout->spawn_at_precise( project_to<coords::ms>( dispatch.split_tile ) + point( 12, 12 ) );
            g->load_npcs( visit.cast_to_map() );
            REQUIRE( lookout->is_active() );
            lookout->set_part_hp_cur( bodypart_id( "torso" ), 0 );
            g->cleanup_dead();
        }
        REQUIRE_FALSE( overmap_buffer.find_npc( lookout_id ) );
        speaker->spawn_at_precise( project_to<coords::ms>( dispatch.split_tile ) );
        radio_meeting::service_camp_outings();
        CHECK( site.find_member( lookout_id )->state == member_state::dead );
        CHECK( site.living_total == 1 );
        CHECK( dispatch.split );
        return;
    }

    SECTION( "a lost route is rebuilt and an inaccessible hide is replaced" ) {
        lookout->goal = npc::no_goal_point;
        lookout->omt_path.clear();
        radio_meeting::service_camp_outings();
        CHECK( lookout->goal == dispatch.split_tile );
        CHECK_FALSE( lookout->omt_path.empty() );
    }

    speaker->spawn_at_precise( project_to<coords::ms>( dispatch.split_tile ) );
    radio_meeting::service_camp_outings();
    CHECK_FALSE( dispatch.split );
    lookout->spawn_at_precise( project_to<coords::ms>( dispatch.split_tile ) );
    radio_meeting::service_camp_outings();
    REQUIRE( dispatch.split );
    CHECK( speaker->goal == meeting );
    if( lookout->pos_abs_omt() == dispatch.hiding_tile ) {
        CHECK_FALSE( lookout->has_omt_destination() );
    } else {
        CHECK( lookout->goal == dispatch.hiding_tile );
    }
    CHECK( dispatch.hiding_tile != meeting );

    const tripoint_abs_omt first_hide = dispatch.hiding_tile;
    const auto hide_region = overmap_buffer.get_existing_om_global( first_hide );
    REQUIRE( hide_region.om );
    hide_region.om->ter_set( hide_region.local, oter_id( "river_center" ) );
    if( lookout->pos_abs_omt() == first_hide ) {
        lookout->spawn_at_precise( project_to<coords::ms>( first_hide + point::south ) );
    }
    lookout->goal = npc::no_goal_point;
    lookout->omt_path.clear();
    radio_meeting::service_camp_outings();
    CHECK( dispatch.hiding_tile != first_hide );

    calendar::turn = previous_turn + 5_hours + 55_minutes;
    speaker->spawn_at_precise( project_to<coords::ms>( meeting ) );
    lookout->spawn_at_precise( project_to<coords::ms>( dispatch.hiding_tile ) );
    radio_meeting::service_camp_outings();
    CHECK( dispatch.departure_turn == to_turn<int>( calendar::turn + 2_hours ) );
    CHECK( speaker->has_active_operation_duty() );
    calendar::turn += 2_hours - 1_turns;
    radio_meeting::service_camp_outings();
    CHECK_FALSE( dispatch.returning );
    CHECK( quest->in_progress() );

    calendar::turn += 1_turns;
    radio_meeting::service_camp_outings();
    REQUIRE( site.radio_outing );
    CHECK( dispatch.returning );
    CHECK( quest->has_failed() );
    CHECK( player.get_active_missions().empty() );
    REQUIRE( player.get_failed_missions().size() == 1 );
    CHECK( player.get_failed_missions().front() == quest );
    const auto events = recent_meeting_events( memory_key );
    REQUIRE( events.size() == old_meeting_events + 1 );
    CHECK( events.back() == "You waited and they didn't show up." );
    CHECK( speaker->goal == project_to<coords::omt>( site.find_member( speaker_id )->home_spawn_tile ) );
    CHECK( radio_meeting::has_camp_order( *speaker ) );
    CHECK( radio_meeting::has_camp_order( *lookout ) );

    // A previous build can leave an ordinary sleeper on an expired outing.
    lookout->set_sleepiness( sleepiness_levels::TIRED );
    const behavior::character_oracle_t lookout_needs( lookout.get() );
    CHECK( lookout_needs.can_sleep( "" ) == behavior::status_t::failure );
    lookout->fall_asleep( 30_minutes );
    REQUIRE( lookout->in_sleep_state() );
    radio_meeting::service_camp_outings();
    CHECK_FALSE( lookout->in_sleep_state() );
    CHECK( lookout->get_sleepiness() == static_cast<int>( sleepiness_levels::TIRED ) );

    lookout->fall_asleep_involuntarily( 30_minutes );
    REQUIRE( lookout->is_involuntarily_asleep() );
    radio_meeting::service_camp_outings();
    CHECK( lookout->is_involuntarily_asleep() );

    speaker->spawn_at_precise( site.find_member( speaker_id )->home_spawn_tile );
    lookout->spawn_at_precise( site.find_member( lookout_id )->home_spawn_tile );
    radio_meeting::service_camp_outings();
    CHECK_FALSE( site.radio_outing );
    CHECK( site.roster().valid );
    CHECK( site.roster().ready_concrete_total == 2 );
    CHECK( quest->has_failed() );
    CHECK( player.get_failed_missions().size() == 1 );
    CHECK( recent_meeting_events( memory_key ) == events );
    CHECK_FALSE( lookout->has_active_operation_duty() );
    CHECK( lookout_needs.can_sleep( "" ) == behavior::status_t::running );

    calendar::turn = previous_turn;
    REQUIRE( update_member_state( site, lookout_id, member_state::dead, "casualty" ) );
    REQUIRE( site.roster().ready_total == 1 );
    REQUIRE( radio_contacts::find_speaker( contact, meeting, channel, speaker_id ) == speaker );
    offer.landmark += point::east;
    CHECK( radio_meeting::accept( player, contact, speaker_id, channel, offer ) ==
           radio_meeting::acceptance::unavailable );
    CHECK_FALSE( site.radio_outing );
    CHECK( player.get_active_missions().size() == 1 );
}

TEST_CASE_METHOD( camp_roster_review_fixture, "radio backup prefers forest and falls back to a building",
                  "[radio_meeting][radio_cover]" )
{
    using namespace bandit_live_world;
    const bool has_forest = GENERATE( true, false );
    const auto cabin = place( overmap_special_id( "bandit_cabin" ) );
    REQUIRE( register_abstract_sites_near( state, cabin, 0, existing_special_lookup ).created_sites == 1 );
    auto &site = state.sites.front();
    const radio_contacts::human_contact contact{ radio_contacts::human_role::bandit, {}, site.site_id };
    const auto meeting = cabin + point( 5, 0 );
    overmap_buffer.clear_mongroups();
    for( int x = 1; x <= 8; ++x ) {
        for( int y = -3; y <= 3; ++y ) {
            overmap_buffer.ter_set( cabin + point( x, y ), oter_id( "field" ) );
        }
    }
    const auto forest = meeting + point( 0, 2 );
    const auto building = meeting + point( 0, -2 );
    const oter_id woods( "forest" );
    const oter_id house( "house_09_north" );
    REQUIRE( woods->get_see_cost() == 4 );
    REQUIRE( house->get_see_cost() == 5 );
    overmap_buffer.ter_set( building, house );
    if( has_forest ) {
        overmap_buffer.ter_set( forest, woods );
    }

    avatar player;
    player.setID( character_id( 957005 ), true );
    player.set_pos_abs_only( project_to<coords::ms>( meeting ) );
    int channel = 1;
    while( channel <= radio_contacts::channel_count &&
           !radio_contacts::can_reach_camp( contact, meeting, channel ) ) {
        ++channel;
    }
    REQUIRE( channel <= radio_contacts::channel_count );
    npc *speaker = radio_contacts::find_speaker( contact, meeting, channel );
    REQUIRE( speaker );
    radio_meeting::offer offer;
    offer.landmark = meeting;
    REQUIRE( radio_meeting::accept( player, contact, speaker->getID(), channel, offer ) ==
             radio_meeting::acceptance::agreed );
    mission *quest = player.get_active_missions().front();
    on_out_of_scope cleanup( [&]() { quest->remove_active_world_mission( *quest ); } );
    REQUIRE( site.radio_outing );
    CHECK( site.radio_outing->hiding_tile == ( has_forest ? forest : building ) );
}

TEST_CASE_METHOD( camp_roster_review_fixture, "radio offers check the route before review and again at agreement",
                  "[radio_meeting][radio_proposal]" )
{
    using namespace bandit_live_world;
    const tripoint_abs_omt cabin = place( overmap_special_id( "bandit_cabin" ) );
    REQUIRE( register_abstract_sites_near( state, cabin, 0, existing_special_lookup ).created_sites == 1 );
    const auto &site = state.sites.front();
    const radio_contacts::human_contact contact{ radio_contacts::human_role::bandit, {}, site.site_id };
    overmap_buffer.clear_mongroups();
    avatar player;
    player.setID( character_id( 957004 ), true );
    player.set_pos_abs_only( project_to<coords::ms>( cabin ) );
    int channel = 1;
    while( channel <= radio_contacts::channel_count &&
           !radio_contacts::can_reach_camp( contact, cabin, channel ) ) {
        ++channel;
    }
    REQUIRE( channel <= radio_contacts::channel_count );
    npc *speaker = radio_contacts::find_speaker( contact, cabin, channel );
    REQUIRE( speaker );
    const auto source = speaker->pos_abs_omt();
    const auto landmark = source + point( 4, 0 );
    overmap_buffer.ter_set( source, oter_id( "field" ) );
    for( const tripoint &offset : eight_horizontal_neighbors ) {
        overmap_buffer.ter_set( source + offset, oter_id( "river_center" ) );
        overmap_buffer.ter_set( landmark + offset, oter_id( "field" ) );
    }
    overmap_buffer.ter_set( landmark, oter_id( "field" ) );
    overmap_buffer.ter_set( source + point( 2, 0 ), oter_id( "field" ) );

    // The letter resolves to real land, but the speaker is on an island.
    radio_contacts::overmap_sketch sketch;
    sketch.origin = source.xy();
    sketch.landmarks.push_back( { landmark.xy(), "field" } );
    const std::string promised = "See you there.";
    const auto reply = radio_contacts::check_meeting_reply( sketch, promised, "A", "Meet at the field?" );
    REQUIRE( reply.meeting_tile == landmark.xy() );
    std::optional<radio_meeting::offer> pending = radio_meeting::offer{}; // Superseded offer.
    std::size_t refusals = 0;
    const auto update = [&]() {
        return radio_meeting::update_offer( reply, pending, *speaker, contact, refusals );
    };
    const auto rng_before = rng_get_engine();
    const auto goal = speaker->goal;
    const auto path = speaker->omt_path;
    const std::vector<std::string> responses = {
        "I can't get there. Pick another spot?",
        "No way through for me. Where else can we meet?",
        "Can't make it to that spot. Got another place in mind?"
    };
    for( std::size_t i = 0; i <= responses.size(); ++i ) {
        CHECK( update() == responses[i % responses.size()] );
        REQUIRE_FALSE( pending );
    }

    // A single dry crossing allows exactly this proposal through to review.
    overmap_buffer.ter_set( source + point::east, oter_id( "field" ) );
    CHECK( update() == promised );
    REQUIRE( pending );
    CHECK( pending->landmark == landmark );
    CHECK( pending->waiting_tile.is_invalid() );
    CHECK( speaker->goal == goal );
    CHECK( speaker->omt_path == path );
    CHECK( rng_get_engine() == rng_before );
    CHECK( speaker->chatbin.missions_assigned.empty() );
    CHECK( player.get_active_missions().empty() );
    CHECK( site.members.size() == 1 );
    CHECK_FALSE( site.radio_outing );
    CHECK( site.queued_radio_mission_uid < 0 );

    overmap_buffer.ter_set( source + point::east, oter_id( "river_center" ) );
    CHECK( radio_meeting::accept( player, contact, speaker->getID(), channel, *pending ) ==
           radio_meeting::acceptance::unavailable );
    CHECK( player.get_active_missions().empty() );
    CHECK_FALSE( site.radio_outing );
}

TEST_CASE_METHOD( camp_roster_review_fixture,
                  "radio meetings distinguish nearby monster warnings from severe danger",
                  "[radio_meeting][radio_proposal][radio_single_danger]" )
{
    using namespace bandit_live_world;
    const std::string kind = GENERATE( "mon_zombie", "mon_zombie_brute", "mon_spider_web",
                                       "mon_zombie_hulk", "mon_mi_go", "mon_shoggoth" );
    CAPTURE( kind );
    const bool severe = kind != "mon_zombie" && kind != "mon_zombie_brute";
    const tripoint_abs_omt cabin = place( overmap_special_id( "bandit_cabin" ) );
    REQUIRE( register_abstract_sites_near( state, cabin, 0, existing_special_lookup ).created_sites == 1 );
    const auto &site = state.sites.front();
    const radio_contacts::human_contact contact{ radio_contacts::human_role::bandit, {}, site.site_id };
    overmap_buffer.clear_mongroups();
    avatar player;
    player.setID( character_id( 957006 ), true );
    player.set_pos_abs_only( project_to<coords::ms>( cabin ) );
    int channel = 1;
    while( channel <= radio_contacts::channel_count &&
           !radio_contacts::can_reach_camp( contact, cabin, channel ) ) {
        ++channel;
    }
    REQUIRE( channel <= radio_contacts::channel_count );
    npc *speaker = radio_contacts::find_speaker( contact, cabin, channel );
    REQUIRE( speaker );
    const tripoint_abs_omt source = speaker->pos_abs_omt();
    REQUIRE( source.z() == 0 );
    const tripoint_abs_omt crossing = source + point::east;
    const tripoint_abs_omt landmark = source + point( 4, 0 );
    map approach;
    swap_map active_approach( approach );
    approach.load( project_to<coords::sm>( source - point( 2, 2 ) ), false );
    REQUIRE_FALSE( speaker->is_active() );
    for( const tripoint &offset : eight_horizontal_neighbors ) {
        overmap_buffer.ter_set( source + offset, oter_id( "river_center" ) );
        overmap_buffer.ter_set( landmark + offset, oter_id( "field" ) );
    }
    for( int x = 0; x <= 4; ++x ) {
        overmap_buffer.ter_set( source + point( x, 0 ), oter_id( "field" ) );
    }
    const tripoint_abs_ms body_pos = project_to<coords::ms>( crossing ) + point( 4, 4 );
    const tripoint_abs_ms next_pos = body_pos + point::east;
    const tripoint_abs_ms distant_pos = project_to<coords::ms>( source + point( 2, 0 ) ) + point( 4, 4 );
    const tripoint_abs_ms above_pos( body_pos.xy(), body_pos.z() + 1 );
    const auto local_monster_position = []( const tripoint_abs_ms & position ) {
        return tripoint_om_ms( project_remain<coords::om>( position ).remainder, position.z() );
    };
    overmap *owner = overmap_buffer.find_loaded_overmap( project_to<coords::om>( body_pos ).xy() );
    REQUIRE( owner );
    REQUIRE( owner == overmap_buffer.find_loaded_overmap( project_to<coords::om>( distant_pos ).xy() ) );
    const tripoint_om_ms body_local = local_monster_position( body_pos );
    clear_creatures();
    on_out_of_scope cleanup( [&]() {
        clear_creatures();
        for( const tripoint_abs_ms &position : { body_pos, next_pos, distant_pos, above_pos } ) {
            const tripoint_om_ms local = local_monster_position( position );
            for( const horde_entity *entry : owner->entities_at( local ) ) {
                owner->hordes.erase( owner->hordes.find( local, entry ) );
            }
        }
    } );

    radio_contacts::overmap_sketch sketch;
    sketch.origin = source.xy();
    sketch.landmarks.push_back( { landmark.xy(), "field" } );
    const std::string promised = "See you there.";
    const auto reply = radio_contacts::check_meeting_reply( sketch, promised, "A", "Meet at the field?" );
    REQUIRE( reply.meeting_tile == landmark.xy() );
    std::optional<radio_meeting::offer> pending;
    std::size_t refusals = 0;
    const auto update = [&]() {
        return radio_meeting::update_offer( reply, pending, *speaker, contact, refusals );
    };

    const std::size_t members_before = site.members.size();
    REQUIRE( update() == promised );
    REQUIRE( pending );
    const radio_meeting::offer previous = *pending;
    // A short trip splits at home. Severe danger there must cause a refusal before
    // review, while a longer route lets the crew leave and split on safe ground.
    const tripoint_abs_ms at_home = project_to<coords::ms>( source ) + point( 4, 4 );
    const tripoint_om_ms home_local = local_monster_position( at_home );
    REQUIRE( owner->hordes.spawn_entity( at_home, mtype_id( kind ) ) );
    const auto near_reply = radio_contacts::check_meeting_reply( sketch, promised, "1E 0N", "Nearby?" );
    REQUIRE( near_reply.meeting_tile == crossing.xy() );
    CHECK( ( radio_meeting::update_offer( near_reply, pending, *speaker, contact, refusals ) !=
             promised ) == severe );
    CHECK( pending.has_value() != severe );
    CHECK( update() == promised );
    REQUIRE( pending );
    CHECK( site.members.size() == members_before );
    CHECK_FALSE( site.radio_outing );
    const auto at_source = owner->entities_at( home_local );
    REQUIRE( at_source.size() == 1 );
    owner->hordes.erase( owner->hordes.find( home_local, at_source.front() ) );

    // The local map was generated before the overmap corridor was set to fields.
    // Keep a tree or other obstacle from blocking the test monster's spawn.
    const tripoint_bub_ms spawn_pos = approach.get_bub( body_pos );
    approach.ter_set( spawn_pos, ter_id( "t_grass" ) );
    approach.furn_set( spawn_pos, furn_id( "f_null" ) );
    approach.trap_set( spawn_pos, trap_id( "tr_null" ) );
    monster &body = spawn_test_monster( kind, spawn_pos );
    REQUIRE( body.pos_abs_omt() == crossing );
    if( kind == "mon_spider_web" ) {
        // This ambusher normally ignores characters who are not ensnared yet.
        REQUIRE( body.attitude_to( *speaker ) != Creature::Attitude::HOSTILE );
    } else {
        REQUIRE( body.attitude_to( *speaker ) == Creature::Attitude::HOSTILE );
    }
    REQUIRE( overmap_buffer.is_safe( crossing ) ); // No traditional monster group here.
    const auto rng_before = rng_get_engine();
    CHECK( ( update() != promised ) == severe );
    CHECK( pending.has_value() != severe );
    CHECK( rng_get_engine() == rng_before );
    if( severe ) {
        CHECK( radio_meeting::accept( player, contact, speaker->getID(), channel, previous ) ==
               radio_meeting::acceptance::unavailable );
        CHECK( player.get_active_missions().empty() );
        CHECK_FALSE( site.radio_outing );
    }

    // The very same body becomes an individual native overmap record.
    REQUIRE( g->despawn_monster( body ) );
    auto stored = owner->entities_at( body_local );
    REQUIRE( stored.size() == 1 );
    REQUIRE( stored.front()->monster_data );
    CHECK( ( update() != promised ) == severe );
    CHECK( pending.has_value() != severe );

    // The same type as a friendly body must not make the route unsafe.
    stored.front()->monster_data->friendly = -1;
    CHECK( update() == promised );
    CHECK( pending.has_value() );

    const mtype_id monster_id( kind );
    // The same monster on a different level or beyond the immediate area
    // must not veto an otherwise valid proposal from here.
    REQUIRE( owner->hordes.spawn_entity( above_pos, monster_id ) );
    REQUIRE( owner->hordes.spawn_entity( distant_pos, monster_id ) );
    CHECK( update() == promised );
    CHECK( pending.has_value() );

    REQUIRE( owner->hordes.spawn_entity( next_pos, monster_id ) );
    CHECK( ( update() != promised ) == severe );
    CHECK( pending.has_value() != severe );

    if( !severe ) {
        // The camp may still agree, but its actual waiting tile should move
        // from the occupied landmark to a viable, cleaner neighbor.
        radio_meeting::offer at_crossing = previous;
        at_crossing.landmark = crossing;
        REQUIRE( radio_meeting::accept( player, contact, speaker->getID(), channel, at_crossing ) ==
                 radio_meeting::acceptance::agreed );
        REQUIRE( player.get_active_missions().size() == 1 );
        mission *quest = player.get_active_missions().front();
        on_out_of_scope remove_mission( [&]() { quest->remove_active_world_mission( *quest ); } );
        REQUIRE( quest->get_radio_meeting() );
        CHECK( quest->get_radio_meeting()->waiting_tile != crossing );
        CHECK( square_dist( quest->get_radio_meeting()->waiting_tile.xy(), crossing.xy() ) == 1 );
    }
}

TEST_CASE_METHOD( camp_roster_review_fixture,
                  "radio lookouts reconsider newly occupied cover together",
                  "[radio_meeting][radio_cover][radio_recheck]" )
{
    using namespace bandit_live_world;
    const std::string source = GENERATE( "bandit_cabin", "bandit_camp", "cannibal_camp" );
    CAPTURE( source );
    const tripoint_abs_omt camp = place( overmap_special_id( source ) );
    const overmap_with_local_coords home = overmap_buffer.get_existing_om_global( camp );
    REQUIRE( home.om );
    overmap_buffer.clear_mongroups();
    for( int x = 2; x <= 10; ++x ) {
        for( int y = -4; y <= 4; ++y ) {
            home.om->ter_set( home.local + point( x, y ), oter_id( "field" ) );
        }
    }
    REQUIRE( register_abstract_sites_near( state, camp, 0,
                                           existing_special_lookup ).created_sites == 1 );
    const radio_contacts::human_contact contact{
        source == "cannibal_camp" ? radio_contacts::human_role::cannibal :
        radio_contacts::human_role::bandit, {}, state.sites.front().site_id
    };
    const tripoint_abs_omt meeting = camp + point( 6, 0 );
    const tripoint_abs_omt woods = meeting + point( -2, -1 );
    const tripoint_abs_omt building = meeting + point( 2, 1 );
    overmap_buffer.ter_set( woods, oter_id( "forest" ) );
    overmap_buffer.ter_set( building, oter_id( "house_09_north" ) );
    int channel = 1;
    while( channel <= radio_contacts::channel_count &&
           !radio_contacts::can_reach_camp( contact, meeting, channel ) ) {
        ++channel;
    }
    REQUIRE( channel <= radio_contacts::channel_count );
    npc *speaker = radio_contacts::find_speaker( contact, meeting, channel );
    REQUIRE( speaker );
    avatar player;
    player.setID( character_id( 957017 ), true );
    player.set_pos_abs_only( project_to<coords::ms>( meeting ) );
    radio_meeting::offer offer;
    offer.landmark = meeting;
    REQUIRE( radio_meeting::accept( player, contact, speaker->getID(), channel, offer ) ==
             radio_meeting::acceptance::agreed );
    REQUIRE( player.get_active_missions().size() == 1 );
    mission *quest = player.get_active_missions().front();
    on_out_of_scope cleanup( [&]() {
        quest->remove_active_world_mission( *quest );
    } );
    REQUIRE( state.sites.front().radio_outing );
    radio_camp_outing &outing = *state.sites.front().radio_outing;
    REQUIRE( outing.members.size() == ( source == "bandit_cabin" ? 2 : 3 ) );
    REQUIRE( outing.hiding_tile == woods );
    REQUIRE( square_dist( outing.split_tile.xy(), woods.xy() ) == 1 );
    std::vector<npc *> lookouts;
    int offset = 2;
    for( const character_id id : outing.members ) {
        const auto who = overmap_buffer.find_npc( id );
        REQUIRE( who );
        who->spawn_at_precise( project_to<coords::ms>( outing.split_tile ) + point( offset, 4 ) );
        offset += 2;
        if( who.get() != speaker ) {
            lookouts.push_back( who.get() );
        }
    }
    const auto add_zombie = [&]() {
        const tripoint_abs_ms body = project_to<coords::ms>( woods ) + point( 18, 18 );
        REQUIRE( home.om->hordes.spawn_entity( body, mon_zombie ) );
        REQUIRE( overmap_buffer.is_safe( woods ) );
    };
    SECTION( "the lookout is already occupied at the split" ) {
        add_zombie();
    }
    SECTION( "the lookout becomes occupied after the split" ) {
        radio_meeting::service_camp_outings();
        REQUIRE( outing.split );
        for( const npc *who : lookouts ) {
            REQUIRE( who->goal == woods );
        }
        add_zombie();
    }
    SECTION( "a warning cannot strand the crew when only the original hide is reachable" ) {
        radio_meeting::service_camp_outings();
        REQUIRE( outing.split );
        for( npc *who : lookouts ) {
            who->spawn_at_precise( project_to<coords::ms>( woods ) + point( offset, 4 ) );
            offset += 2;
            REQUIRE( radio_meeting::handle_camp_arrival( *who ) );
        }
        for( const tripoint &dir : eight_horizontal_neighbors ) {
            overmap_buffer.ter_set( woods + dir, oter_id( "river_center" ) );
        }
        add_zombie();
        radio_meeting::service_camp_outings();
        CHECK( outing.hiding_tile == woods );
        for( const npc *who : lookouts ) {
            CHECK( who->is_guarding() );
        }
        return;
    }
    radio_meeting::service_camp_outings();
    REQUIRE( outing.split );
    CHECK( speaker->goal == meeting );
    CHECK( outing.hiding_tile == building );
    for( const npc *who : lookouts ) {
        CHECK( who->goal == building );
    }
    radio_meeting::service_camp_outings();
    CHECK( outing.hiding_tile == building );
}

TEST_CASE_METHOD( camp_roster_review_fixture, "a busy bandit cabin stays quiet and dispatches its queued meeting",
                  "[bandit][live_world][camp_roster][radio_meeting]" )
{
    using namespace bandit_live_world;
    const tripoint_abs_omt cabin = place( overmap_special_id( "bandit_cabin" ) );
    const auto region = overmap_buffer.get_existing_om_global( cabin );
    REQUIRE( region.om );
    overmap_buffer.clear_mongroups();
    for( int x = 1; x <= 8; ++x ) {
        region.om->ter_set( region.local + point( x, 0 ), oter_id( "field" ) );
    }
    REQUIRE( register_abstract_sites_near( state, cabin, 0, existing_special_lookup ).created_sites == 1 );
    auto &site = state.sites.front();
    const std::string site_id = site.site_id;
    const auto camp_channel = [&]() {
        const auto scan = radio_contacts::scan_nearby( cabin );
        for( std::size_t i = 0; i < scan.humans.size(); ++i ) {
            for( const auto &contact : scan.humans[i] ) {
                if( contact.site_id == site_id ) {
                    return static_cast<int>( i ) + 1;
                }
            }
        }
        return 0;
    };
    const int channel = camp_channel();
    REQUIRE( channel > 0 );
    CHECK( site.members.empty() );
    const radio_contacts::human_contact contact{ radio_contacts::human_role::bandit, {}, site_id };
    npc *speaker = radio_contacts::find_speaker( contact, cabin, channel );
    REQUIRE( speaker );
    const character_id speaker_id = speaker->getID();
    REQUIRE( radio_contacts::materialize_camp_members( site_id, 1 ) == 1 );

    // A real structural outing claims both bandits after the speaker makes the offer.
    const tripoint_abs_omt bounty = cabin + point( 0, 4 );
    const structural_bounty_read read = classify_structural_bounty_terrain( "forest" );
    REQUIRE( upsert_structural_bounty_lead( site, bounty, read, 0 ) );
    const auto *lead = site.intelligence_map.find_lead(
                           make_structural_bounty_lead_id( site_id, bounty, read.terrain_class ) );
    REQUIRE( lead );
    const auto plan = plan_structural_bounty_outing( site, *lead, 100 );
    REQUIRE( plan.valid );
    REQUIRE( apply_structural_bounty_outing_plan( site, plan, 100 ) );
    REQUIRE( site.active_outing.is_active() );
    REQUIRE( site.roster().ready_total == 0 );
    CHECK( camp_channel() == 0 );

    avatar player;
    player.setID( character_id( 957003 ), true );
    player.set_pos_abs_only( project_to<coords::ms>( cabin + point::east ) );
    radio_meeting::offer offer;
    offer.landmark = cabin + point( 5, 0 );
    const time_point accepted = calendar::turn;
    mission *quest = nullptr;
    on_out_of_scope restore( [&]() {
        if( quest && quest->in_progress() ) {
            quest->remove_active_world_mission( *quest );
        }
        calendar::turn = accepted;
    } );
    REQUIRE( radio_meeting::accept( player, contact, speaker_id, channel, offer ) ==
             radio_meeting::acceptance::queued );
    REQUIRE( player.get_active_missions().size() == 1 );
    quest = player.get_active_missions().front();
    CHECK( site.queued_radio_mission_uid == quest->get_id() );
    CHECK( radio_meeting::accept( player, contact, speaker_id, channel, offer ) ==
           radio_meeting::acceptance::queued );
    CHECK( player.get_active_missions().size() == 1 );
    state = round_trip( state );
    auto &loaded = state.sites.front();
    calendar::turn = accepted + 7_hours;
    radio_meeting::service_camp_outings();
    CHECK_FALSE( loaded.radio_outing );
    CHECK( loaded.queued_radio_mission_uid == quest->get_id() );
    CHECK( quest->in_progress() );

    const auto scouts = loaded.active_outing.member_ids;
    loaded.active_outing = {};
    for( const character_id &id : scouts ) {
        REQUIRE( update_member_state( loaded, id, member_state::at_home, "scout returned" ) );
    }
    CHECK( camp_channel() == 0 );
    radio_meeting::service_camp_outings();
    REQUIRE( loaded.radio_outing );
    CHECK( loaded.queued_radio_mission_uid < 0 );
    CHECK( loaded.radio_outing->mission_uid == quest->get_id() );
    CHECK( loaded.radio_outing->members.front() == speaker_id );
    CHECK( loaded.radio_outing->members.size() == 2 );
    CHECK( loaded.radio_outing->arrival_deadline_turn == to_turn<int>( calendar::turn + 6_hours ) );
    CHECK( camp_channel() == 0 );
}

TEST_CASE_METHOD( camp_roster_review_fixture, "a lone traveler keeps its radio deadlines beyond 40 OMTs",
                  "[bandit][live_world][camp_roster][radio_meeting]" )
{
    const tripoint_abs_omt origin = place( overmap_special_id( "bandit_cabin" ) ) + point::east;
    const tripoint_abs_omt meeting = origin + point( 3, 0 );
    const auto region = overmap_buffer.get_existing_om_global( origin );
    REQUIRE( region.om );
    overmap_buffer.clear_mongroups();
    for( int x = 0; x <= 3; ++x ) {
        region.om->ter_set( region.local + point( x, 0 ), oter_id( "field" ) );
    }
    auto traveler = make_shared_fast<npc>();
    traveler->normalize();
    traveler->load_npc_template( npc_template_test_talker );
    const character_id id = traveler->getID();
    const faction_id solo( "solo_radio_travel_test_" + std::to_string( id.get_value() ) );
    REQUIRE( g->faction_manager_ptr->add_new_faction( "Radio traveler", solo, faction_id( "no_faction" ) ) );
    traveler->set_fac( solo );
    traveler->set_wielded_item( item_group::item_from( item_group_id( "charged_two_way_radio" ),
                               calendar::turn ) );
    traveler->spawn_at_precise( project_to<coords::ms>( origin ) );
    overmap_buffer.insert_npc( traveler );
    radio_contacts::assign_traveler_channel( *traveler );

    avatar player;
    player.setID( character_id( 957002 ), true );
    player.set_pos_abs_only( project_to<coords::ms>( meeting ) );
    const auto scan = radio_contacts::scan_nearby( meeting );
    int channel = 0;
    for( std::size_t i = 0; i < scan.humans.size(); ++i ) {
        for( const auto &contact : scan.humans[i] ) {
            if( contact.traveler == id ) {
                channel = static_cast<int>( i ) + 1;
            }
        }
    }
    const time_point start = calendar::turn;
    mission *quest = nullptr;
    on_out_of_scope restore( [&]() {
        if( quest && quest->in_progress() ) {
            quest->remove_active_world_mission( *quest );
        }
        overmap_buffer.remove_npc( id );
        g->faction_manager_ptr->remove_faction( solo );
        calendar::turn = start;
    } );
    REQUIRE( channel > 0 );
    const radio_contacts::human_contact contact{ radio_contacts::human_role::traveler, id, {} };
    REQUIRE_FALSE( traveler->is_active() );
    radio_contacts::overmap_sketch sketch;
    sketch.origin = origin.xy();
    const auto reply = radio_contacts::check_meeting_reply( sketch, "Meet you there.", "3E 0N", "" );
    const auto rng_before = rng_get_engine();
    const int wind_before = weather_generator::current_winddir;
    std::size_t refusals = 0;
    std::optional<radio_meeting::offer> pending;
    CHECK( radio_meeting::update_offer( reply, pending, *traveler, contact, refusals ) == reply.speech );
    REQUIRE( pending );
    CHECK( pending->landmark == meeting );
    CHECK_FALSE( radio_meeting::has_traveler_order( *traveler ) );
    CHECK( player.get_active_missions().empty() );
    CHECK( rng_get_engine() == rng_before );
    CHECK( weather_generator::current_winddir == wind_before );

    REQUIRE( radio_meeting::accept( player, contact, id, channel, *pending ) ==
             radio_meeting::acceptance::agreed );
    REQUIRE( player.get_active_missions().size() == 1 );
    quest = player.get_active_missions().front();

    player.set_pos_abs_only( project_to<coords::ms>( meeting + point( 41, 0 ) ) );
    auto candidates = overmap_buffer.get_npcs_near_omt( player.pos_abs_omt(), 40 );
    CHECK( std::find( candidates.begin(), candidates.end(), traveler ) == candidates.end() );
    radio_meeting::append_travel_candidates( player, candidates );
    REQUIRE( std::find( candidates.begin(), candidates.end(), traveler ) != candidates.end() );
    CHECK( traveler->has_active_operation_duty() );
    traveler->set_sleepiness( sleepiness_levels::TIRED );
    traveler->fall_asleep( 30_minutes );
    REQUIRE( traveler->in_sleep_state() );
    SECTION( "expires in transit" ) {
        traveler->spawn_at_precise( project_to<coords::ms>( origin + point::east ) );
        calendar::turn = start + 6_hours;
    }
    SECTION( "gets a full wait after arriving near the deadline" ) {
        calendar::turn = start + 5_hours + 55_minutes;
        traveler->spawn_at_precise( project_to<coords::ms>( meeting ) );
        radio_meeting::service_traveler( *traveler );
        calendar::turn = start + 6_hours;
        radio_meeting::service_traveler( *traveler );
        CHECK_FALSE( traveler->has_omt_destination() );
        CHECK( quest->in_progress() );
        calendar::turn = start + 7_hours + 55_minutes;
    }
    radio_meeting::service_traveler( *traveler );
    CHECK( traveler->goal == origin );
    CHECK_FALSE( traveler->in_sleep_state() );
    CHECK( traveler->has_active_operation_duty() );
    traveler->spawn_at_precise( project_to<coords::ms>( origin ) );
    radio_meeting::service_traveler( *traveler );
    CHECK_FALSE( radio_meeting::has_traveler_order( *traveler ) );
    CHECK_FALSE( traveler->has_active_operation_duty() );
    CHECK( quest->has_failed() );
}

TEST_CASE_METHOD( camp_roster_review_fixture,
                  "an outbound radio squad prefers a city bypass and can still meet in town",
                  "[bandit][live_world][camp_roster][radio_meeting][radio_city]" )
{
    using namespace bandit_live_world;
    const bool meet_in_town = GENERATE( false, true );
    const tripoint_abs_omt camp = place( overmap_special_id( "cannibal_camp" ) );
    const auto region = overmap_buffer.get_existing_om_global( camp );
    REQUIRE( region.om );
    overmap_buffer.clear_mongroups();
    std::vector<point_om_omt> city_tiles;
    for( int x = -4; x <= 14; ++x ) {
        for( int y = -4; y <= 4; ++y ) {
            const auto tile = region.local + point( x, y );
            if( !region.om->overmap_special_at( tile ) ) {
                region.om->ter_set( tile, oter_id( y == 0 ? "road_ew" : "field" ) );
            }
            if( x >= 4 && x <= 8 && std::abs( y ) <= 1 ) {
                city_tiles.push_back( tile.xy() );
            }
        }
    }
    std::ostringstream town;
    JsonOut json( town );
    json.start_object();
    json.member( "city_tiles", city_tiles );
    json.end_object();
    region.om->unserialize( json_loader::from_string( town.str() ).get_object() );

    REQUIRE( register_abstract_sites_near( state, camp, 0, existing_special_lookup ).created_sites == 1 );
    REQUIRE( state.sites.size() == 1 );
    const tripoint_abs_omt meeting = camp + point( meet_in_town ? 6 : 12, 0 );
    avatar &player = get_avatar();
    const tripoint_abs_ms previous_player_pos = player.pos_abs();
    clear_avatar();
    mission *quest = nullptr;
    on_out_of_scope restore( [&]() {
        player.reset_all_missions();
        player.set_pos_abs_only( previous_player_pos );
        if( quest ) {
            quest->remove_active_world_mission( *quest );
        }
    } );
    player.set_pos_abs_only( project_to<coords::ms>( meeting ) );
    const radio_contacts::human_contact contact{
        radio_contacts::human_role::cannibal, {}, state.sites.front().site_id
    };
    const auto scan = radio_contacts::scan_nearby( meeting );
    const auto channel_it = std::find_if( scan.humans.begin(), scan.humans.end(),
    [&]( const auto & contacts ) {
        return std::any_of( contacts.begin(), contacts.end(), [&]( const auto & entry ) {
            return entry.site_id == contact.site_id;
        } );
    } );
    REQUIRE( channel_it != scan.humans.end() );
    const int channel = static_cast<int>( std::distance( scan.humans.begin(), channel_it ) ) + 1;
    npc *speaker = radio_contacts::find_speaker( contact, meeting, channel );
    REQUIRE( speaker );
    const auto in_town = []( const tripoint_abs_omt &tile ) {
        return overmap_buffer.is_in_city( tile );
    };
    const auto direct = overmap_buffer.get_travel_path( speaker->pos_abs_omt(), meeting,
                        overmap_path_params::for_npc() ).points;
    REQUIRE( std::any_of( direct.begin(), direct.end(), in_town ) );
    radio_meeting::offer offer;
    offer.landmark = meeting;
    REQUIRE( radio_meeting::accept( player, contact, speaker->getID(), channel, offer ) ==
             radio_meeting::acceptance::agreed );
    quest = player.get_active_mission();
    REQUIRE( quest );
    REQUIRE( quest->get_radio_meeting() );
    CHECK( quest->get_radio_meeting()->waiting_tile == meeting );
    if( meet_in_town ) {
        return;
    }
    auto &site = state.sites.front();
    REQUIRE( site.radio_outing );
    REQUIRE( site.radio_outing->members.size() == 3 );
    for( const character_id id : site.radio_outing->members ) {
        const auto member = overmap_buffer.find_npc( id );
        REQUIRE( member );
        REQUIRE_FALSE( member->omt_path.empty() );
        CHECK( std::none_of( member->omt_path.begin(), member->omt_path.end(), in_town ) );
    }

    speaker->spawn_at_precise( project_to<coords::ms>( meeting ) );
    const auto *speaker_record = site.find_member( speaker->getID() );
    REQUIRE( speaker_record );
    const tripoint_abs_omt home = project_to<coords::omt>( speaker_record->home_spawn_tile );
    const auto homeward = overmap_buffer.get_travel_path( meeting, home,
                          overmap_path_params::for_npc() ).points;
    REQUIRE( std::any_of( homeward.begin(), homeward.end(), in_town ) );
    quest->fail();
    radio_meeting::service_camp_outings();
    REQUIRE( site.radio_outing );
    CHECK( site.radio_outing->returning );
    CHECK( speaker->omt_path == homeward );
}

TEST_CASE_METHOD( camp_roster_review_fixture,
                  "a radio squad speaker takes a bypass around a newly visible crowd",
                  "[bandit][live_world][camp_roster][radio_meeting][radio_detour]" )
{
    using namespace bandit_live_world;
    const int count = GENERATE( HORDE_VISIBILITY_SIZE - 1, HORDE_VISIBILITY_SIZE );
    const bool across_edge = GENERATE( false, true );
    const tripoint_abs_omt camp = place( overmap_special_id( "cannibal_camp" ) );
    const auto region = overmap_buffer.get_existing_om_global( camp );
    REQUIRE( region.om );
    overmap_buffer.clear_mongroups();
    for( int x = -4; x <= 10; ++x ) {
        for( int y = -4; y <= 4; ++y ) {
            const auto tile = region.local + point( x, y );
            if( !region.om->overmap_special_at( tile ) ) {
                region.om->ter_set( tile, oter_id( y == 0 ? "road_ew" : "field" ) );
            }
        }
    }

    REQUIRE( register_abstract_sites_near( state, camp, 0, existing_special_lookup ).created_sites == 1 );
    REQUIRE( state.sites.size() == 1 );
    const tripoint_abs_omt start = camp + point( 3, 0 );
    const tripoint_abs_omt road = start + point::east;
    const tripoint_abs_omt meeting = camp + point( 8, 0 );
    restore_on_out_of_scope restore_time( calendar::turn );
    avatar &player = get_avatar();
    const tripoint_abs_ms previous_player_pos = player.pos_abs();
    clear_avatar();
    set_time_to_day();
    player.set_pos_abs_only( project_to<coords::ms>( meeting ) );
    const radio_contacts::human_contact contact{
        radio_contacts::human_role::cannibal, {}, state.sites.front().site_id
    };
    const auto scan = radio_contacts::scan_nearby( meeting );
    const auto channel_it = std::find_if( scan.humans.begin(), scan.humans.end(),
    [&]( const auto & contacts ) {
        return std::any_of( contacts.begin(), contacts.end(), [&]( const auto & entry ) {
            return entry.site_id == contact.site_id;
        } );
    } );
    REQUIRE( channel_it != scan.humans.end() );
    const int channel = static_cast<int>( std::distance( scan.humans.begin(), channel_it ) ) + 1;
    npc *speaker = radio_contacts::find_speaker( contact, meeting, channel );
    REQUIRE( speaker );
    radio_meeting::offer offer;
    offer.landmark = meeting;
    REQUIRE( radio_meeting::accept( player, contact, speaker->getID(), channel, offer ) ==
             radio_meeting::acceptance::agreed );
    REQUIRE( player.get_active_missions().size() == 1 );
    mission *quest = player.get_active_missions().front();
    REQUIRE( state.sites.front().radio_outing );
    const auto &outing = *state.sites.front().radio_outing;
    const tripoint_abs_omt split = outing.split_tile;
    REQUIRE( split.x() > road.x() );
    map approach;
    swap_map active_approach( approach );
    on_out_of_scope restore( [&]() {
        clear_creatures();
        for( const character_id id : outing.members ) {
            g->remove_npc( id );
        }
        player.reset_all_missions();
        player.set_pos_abs_only( previous_player_pos );
        quest->remove_active_world_mission( *quest );
    } );

    map &here = approach;
    here.load( project_to<coords::sm>( start - point( 2, 2 ) ), false );
    for( const tripoint_bub_ms &tile : here.points_in_rectangle(
             tripoint_bub_ms( 0, 0, 0 ), tripoint_bub_ms( here.getmapsize() * SEEX - 1,
                     here.getmapsize() * SEEY - 1, 0 ) ) ) {
        here.ter_set( tile, ter_id( "t_floor" ) );
        here.furn_set( tile, furn_str_id::NULL_ID() );
    }
    clear_creatures();
    player.set_pos_abs_only( project_to<coords::ms>( start ) + point( 5, 5 ) );
    const tripoint_abs_ms edge = project_to<coords::ms>( road ) + point( -1, SEEY );
    speaker->spawn_at_precise( edge );
    g->load_npcs( &here );
    REQUIRE( speaker->is_active() );
    REQUIRE( speaker->pos_abs_omt() == start );
    radio_meeting::service_camp_outings();
    REQUIRE( speaker->goal == split );
    REQUIRE( speaker->omt_path.size() >= 2 );
    CHECK( speaker->omt_path[speaker->omt_path.size() - 2] == road );
    REQUIRE( speaker->prepare_omt_destination_path() );
    REQUIRE_FALSE( speaker->path.empty() );
    REQUIRE( project_to<coords::omt>( here.get_abs( speaker->path.front() ) ) == road );

    // Load these as individual monsters after the road route and physical path were cached.
    // No overmap monster group can veto this road.
    for( int i = 0; i < count; ++i ) {
        const point offset = across_edge ? point( 9 + i, SEEY ) : point( 9, i - 1 );
        const tripoint_bub_ms location = here.get_bub( edge + offset );
        const monster &zombie = spawn_test_monster( "mon_zombie", location );
        REQUIRE( zombie.attitude_to( *speaker ) == Creature::Attitude::HOSTILE );
        REQUIRE( zombie.pos_abs_omt() == ( across_edge ? road + point::south : road ) );
    }
    here.build_map_cache( 0 );
    for( const monster &zombie : g->all_monsters() ) {
        REQUIRE( speaker->sees_without_clairvoyance( here, zombie ) );
    }
    REQUIRE( overmap_buffer.is_safe( road ) );
    // Exercise the movement owner before another five-minute overmap tick.
    speaker->set_moves( 100 );
    speaker->go_to_omt_destination();
    if( count < HORDE_VISIBILITY_SIZE ) {
        CHECK( speaker->pos_abs_omt() == road );
        return;
    }
    CHECK( speaker->pos_abs() == edge );
    CHECK( speaker->goal == split );
    CHECK( std::find( speaker->omt_path.begin(), speaker->omt_path.end(), road ) ==
           speaker->omt_path.end() );
    for( int step = 0; step < 100 && speaker->pos_abs_omt() == start; ++step ) {
        speaker->set_moves( 100 );
        speaker->go_to_omt_destination();
    }
    CHECK( speaker->pos_abs_omt() != start );
    CHECK( speaker->pos_abs_omt() != road );
    CHECK( quest->in_progress() );
}

TEST_CASE_METHOD( camp_roster_review_fixture, "bandit and cannibal radio reveals need only one visible support member",
                  "[bandit][live_world][camp_roster][radio_meeting]" )
{
    using namespace bandit_live_world;
    const bool cannibals = GENERATE( false, true );
    enum class encounter {
        first_lookout, second_lookout, intact_squad, lone_talker, arrived_lookout, crossing,
        lookout_intercept
    };
    const std::vector<std::pair<encounter, bool>> cases = {
        { encounter::first_lookout, false },
        { encounter::first_lookout, true },
        { encounter::second_lookout, false },
        { encounter::second_lookout, true },
#if defined(TILES)
        { encounter::intact_squad, false },
        { encounter::lone_talker, true },
        { encounter::arrived_lookout, true },
        { encounter::crossing, true },
        { encounter::lookout_intercept, true },
#endif
    };
    const auto [scene, split] = GENERATE_COPY( Catch::Generators::from_range( cases ) );
    const bool second_lookout_visible = scene == encounter::second_lookout;
    const bool bring_bandages = cannibals && ( scene == encounter::lone_talker ||
                               scene == encounter::intact_squad );
    const tripoint_abs_omt camp = place( overmap_special_id( cannibals ? "cannibal_camp" : "bandit_camp" ) );
    const auto region = overmap_buffer.get_existing_om_global( camp );
    REQUIRE( region.om );
    overmap_buffer.clear_mongroups();
    for( int x = -4; x <= 10; ++x ) {
        for( int y = -4; y <= 4; ++y ) {
            const auto tile = region.local + point( x, y );
            if( !region.om->overmap_special_at( tile ) ) {
                region.om->ter_set( tile, oter_id( "field" ) );
            }
        }
    }
    REQUIRE( register_abstract_sites_near( state, camp, 0, existing_special_lookup ).created_sites == 1 );
    const std::string site_id = state.sites.front().site_id;
    const tripoint_abs_omt meeting = camp + point( 6, 0 );
    avatar &player = get_avatar();
    restore_on_out_of_scope restore_time( calendar::turn );
    const tripoint_abs_ms previous_player_pos = player.pos_abs();
    clear_avatar();
    mission *quest = nullptr;
    on_out_of_scope restore( [&]() {
        player.reset_all_missions();
        player.set_pos_abs_only( previous_player_pos );
        if( quest ) {
            quest->remove_active_world_mission( *quest );
        }
    } );
    player.set_pos_abs_only( project_to<coords::ms>( meeting ) );
    const auto scan = radio_contacts::scan_nearby( meeting );
    const auto channel_it = std::find_if( scan.humans.begin(), scan.humans.end(),
    [&]( const auto & contacts ) {
        return std::any_of( contacts.begin(), contacts.end(), [&]( const auto & contact ) {
            return contact.site_id == site_id;
        } );
    } );
    REQUIRE( channel_it != scan.humans.end() );
    const int channel = static_cast<int>( std::distance( scan.humans.begin(), channel_it ) ) + 1;
    const radio_contacts::human_contact contact{
        cannibals ? radio_contacts::human_role::cannibal : radio_contacts::human_role::bandit, {}, site_id
    };
    const std::string memory_key = radio_memory::key_for( contact, player.getID() );
    const auto old_meeting_events = recent_meeting_events( memory_key );
    npc *speaker = radio_contacts::find_speaker( contact, meeting, channel );
    REQUIRE( speaker );
    radio_meeting::offer offer;
    offer.landmark = meeting;
    const itype_id bandages( "bandages" );
    if( bring_bandages ) {
        auto goods = radio_meeting::parse_goods( ";2 bandages" );
        REQUIRE( goods );
        offer.goods = std::move( *goods );
        REQUIRE( player.wear_item( item( itype_id( "backpack" ) ), false ) );
        REQUIRE( speaker->wear_item( item( itype_id( "backpack" ) ), false ) );
        player.i_add( item( bandages ) );
        player.i_add( item( bandages ) );
        REQUIRE( player.amount_of( bandages ) == 2 );
    }
    REQUIRE( radio_meeting::accept( player, contact, speaker->getID(), channel, offer ) ==
             radio_meeting::acceptance::agreed );
    REQUIRE( player.get_active_missions().size() == 1 );
    quest = player.get_active_missions().front();
    REQUIRE( state.sites.front().radio_outing );
    auto &outing = *state.sites.front().radio_outing;
    REQUIRE( outing.members.size() == 3 );
    auto first = overmap_buffer.find_npc( outing.members[1] );
    auto second = overmap_buffer.find_npc( outing.members[2] );
    REQUIRE( first );
    REQUIRE( second );

    if( split ) {
        const tripoint_abs_ms split_position = project_to<coords::ms>( outing.split_tile );
        speaker->spawn_at_precise( split_position );
        first->spawn_at_precise( split_position );
        REQUIRE( second->pos_abs_omt() != outing.split_tile );
        radio_meeting::service_camp_outings();
        REQUIRE_FALSE( outing.split );

        second->spawn_at_precise( split_position );
        radio_meeting::service_camp_outings();
        REQUIRE( outing.split );
        CHECK( speaker->goal == meeting );
        for( const npc *lookout : { first.get(), second.get() } ) {
            if( lookout->pos_abs_omt() == outing.hiding_tile ) {
                CHECK( lookout->is_guarding() );
            } else {
                CHECK( lookout->goal == outing.hiding_tile );
            }
        }
    }

    if( second_lookout_visible ) {
        std::swap( first, second );
    }

    smallmap approach;
    map &here = *approach.cast_to_map();
    swap_map active_approach( here );
    approach.generate( outing.split_tile, calendar::turn, true );
    for( const tripoint_bub_ms &tile : here.points_in_rectangle(
             tripoint_bub_ms( 0, 0, 0 ), tripoint_bub_ms( 23, 23, 0 ) ) ) {
        here.ter_set( tile, ter_id( "t_floor" ) );
        here.furn_set( tile, furn_str_id::NULL_ID() );
    }
    for( int x = 8; x <= 18; ++x ) {
        here.ter_set( tripoint_bub_ms( x, 10, 0 ), ter_id( "t_wall" ) );
    }
    player.set_pos_abs_only( here.get_abs( tripoint_bub_ms( 12, 14, 0 ) ) );
    speaker->spawn_at_precise( here.get_abs( tripoint_bub_ms( 15, 14, 0 ) ) );
    first->spawn_at_precise( here.get_abs( tripoint_bub_ms( 12, 7, 0 ) ) );
    second->spawn_at_precise( here.get_abs( tripoint_bub_ms( 13, 7, 0 ) ) );
    g->load_npcs( &here );
    on_out_of_scope unload( [&]() {
        for( const character_id id : outing.members ) {
            g->remove_npc_follower( id );
            g->remove_npc( id );
        }
    } );
    REQUIRE( speaker->is_active() );
    REQUIRE( first->is_active() );
    REQUIRE( second->is_active() );
    set_time_to_day();
    outing.arrival_deadline_turn = to_turn<int>( calendar::turn + 6_hours );
    REQUIRE( outing.split == split );
    REQUIRE( player.sees_without_clairvoyance( here, *speaker ) );
    REQUIRE_FALSE( player.sees_without_clairvoyance( here, *first ) );
    REQUIRE_FALSE( player.sees_without_clairvoyance( here, *second ) );
    CHECK( radio_meeting::bandit_under_cover( player, *speaker ) );
    CHECK( radio_meeting::take_camp_hail( player ) == nullptr );

#if defined(TILES)
    if( scene != encounter::first_lookout && scene != encounter::second_lookout ) {
        bool require_interrupted_wait = false;
        const auto expect_camp_window = [&]( bool demand, const auto &open_window ) {
            software_render_fixture renderer;
            REQUIRE( renderer.available() );
            renderer_recovery_test_support::setup_software_ui();
            int windows = 0;
            semantic_surface_manager manager( "radio-camp-encounter-test" );
            manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & frame ) {
                ++windows;
                REQUIRE( windows == 1 );
                REQUIRE( frame.kind == ( demand ? "shakedown_demand" : "dialogue" ) );
                if( demand ) {
                    if( require_interrupted_wait ) {
                        CHECK( player.activity.is_null() );
                    }
                    CHECK( frame.payload.at( "opening" ) == ( cannibals ? "radio_cannibal_ambush" : "radio_robbery" ) );
                    CHECK( frame.payload.at( "payment_surface" ) == ( cannibals ? "none" : "surrender" ) );
                    REQUIRE( frame.valid_actions.size() == ( cannibals ? 1 : 2 ) );
                    if( !cannibals ) {
                        CHECK( frame.valid_actions.front().id == "shakedown.pay" );
                    }
                    CHECK( frame.valid_actions.back().id == "shakedown.fight" );
                } else {
                    CHECK( frame.payload.at( "speaker_id" ) == std::to_string( speaker->getID().get_value() ) );
                    CHECK( std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
                    []( const semantic_action_descriptor & action ) {
                        return action.enabled && action.label.find( "Good to meet you" ) != std::string::npos;
                    } ) );
                    REQUIRE( std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
                    []( const semantic_action_descriptor & action ) {
                        return action.enabled && action.id == "dialogue.cancel";
                    } ) );
                }
                REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                                   "encounter-answer", demand ? "shakedown.fight" : "dialogue.cancel",
                                                   std::nullopt, {} } ) );
            } );
            semantic_surface_manager_session session( manager );
            open_window();
            CHECK( windows == 1 );
        };
        const bool test_combat_advance = scene == encounter::lookout_intercept;
        const auto check_demand = [&]( const auto &open_window, npc *collector = nullptr ) {
            const std::string result_key = "radio_meeting_robbery_result_" + std::to_string( quest->get_id() );
            const std::string contact_key = "radio_meeting_robbery_contact_" + std::to_string( quest->get_id() );
            on_out_of_scope reset_robbery( [&]() {
                get_globals().remove_global_value( result_key );
                get_globals().remove_global_value( contact_key );
                player.remove_value( "radio_meeting_arrival_vehicle" );
                player.remove_value( "radio_meeting_arrival_position" );
            } );
            expect_camp_window( true, open_window );
            npc &fighter = collector ? *collector : *speaker;
            CHECK_FALSE( fighter.is_player_ally() );
            CHECK( fighter.is_enemy() );
            CHECK( radio_meeting::camp_combat_active( quest->get_id() ) );
            REQUIRE_FALSE( quest->in_progress() );
            for( int turn = 0; turn < 3; ++turn ) {
                fighter.regen_ai_cache();
                CHECK( fighter.get_attitude() == NPCATT_KILL );
            }
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
            if( test_combat_advance ) {
                // A slow, unarmed player can step back out of hail range while still in sight.
                const int original_speed = player.get_speed_base();
                on_out_of_scope restore_speed( [&]() {
                    player.set_speed_base( original_speed );
                } );
                player.set_speed_base( 25 );
                fighter.personality.aggression = 20;
                fighter.remove_weapon();
                fighter.remove_items_with( [&]( const item &it ) {
                    return !fighter.is_worn( it );
                } );
                item machete( itype_id( "machete" ) );
                REQUIRE( fighter.wield( machete ) );
                fighter.setpos( here, tripoint_bub_ms( 20, 14, 0 ), false );
                here.build_map_cache( 0 );
                const int starting_distance = rl_dist( fighter.pos_abs(), player.pos_abs() );
                REQUIRE( starting_distance == 8 );
                REQUIRE( fighter.sees( here, player ) );

                for( int turn = 0; turn < 3 &&
                     rl_dist( fighter.pos_abs(), player.pos_abs() ) >= starting_distance; ++turn ) {
                    calendar::turn += 1_turns;
                    radio_meeting::service_camp_combat( player );
                    fighter.regen_ai_cache();
                    CHECK( fighter.current_target() == &player );
                    fighter.set_moves( to_moves<int>( 1_seconds ) );
                    fighter.move();
                }
                CHECK( rl_dist( fighter.pos_abs(), player.pos_abs() ) < starting_distance );
            }
        };
        const auto talk_to_lone_speaker = [&]() {
            expect_camp_window( false, [&]() {
                player.talk_to( get_talker_for( *speaker ) );
            } );
            CHECK( radio_meeting::bandit_under_cover( player, *speaker ) );
            CHECK_FALSE( speaker->is_enemy() );
            CHECK( quest->in_progress() );
            CHECK_FALSE( quest->get_radio_meeting()->delivered );
            CHECK( radio_meeting::bandit_regrouping( *speaker, quest->get_id() ) );
            CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
        };

        if( scene == encounter::intact_squad ) {
            SECTION( "spotting the intact squad before they split opens the demand" ) {
                first->setpos( here, tripoint_bub_ms( 15, 13, 0 ), false );
                second->setpos( here, tripoint_bub_ms( 16, 13, 0 ), false );
                here.build_map_cache( 0 );
                REQUIRE( player.sees_without_clairvoyance( here, *first ) );
                REQUIRE( player.sees_without_clairvoyance( here, *second ) );
                check_demand( [&]() {
                    player.talk_to( get_talker_for( *speaker ) );
                } );
                if( bring_bandages ) {
                    CHECK( player.amount_of( bandages ) == 2 );
                    CHECK_FALSE( quest->get_radio_meeting()->delivered );
                }
                return;
            }
        }

        if( scene == encounter::lone_talker ) {
            SECTION( "spotting the talker alone opens a friendly conversation under cover" ) {
                if( !bring_bandages ) {
                    talk_to_lone_speaker();
                    return;
                }
                const int initial_bandages = speaker->amount_of( bandages );
                software_render_fixture renderer;
                REQUIRE( renderer.available() );
                renderer_recovery_test_support::setup_software_ui();
                semantic_surface_manager manager( "radio-handoff-recruit-test" );
                const std::array<std::string_view, 4> replies = {
                    "I brought everything", "Continue.", "We should travel together", "I can keep you safe"
                };
                size_t step = 0;
                manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & frame ) {
                    REQUIRE( frame.kind == "dialogue" );
                    REQUIRE( step <= replies.size() );
                    const auto action = std::find_if( frame.valid_actions.begin(), frame.valid_actions.end(),
                    [&]( const semantic_action_descriptor & entry ) {
                        return entry.enabled && ( step == replies.size() ? entry.id == "dialogue.cancel" :
                                                  entry.id == "dialogue.choose" &&
                                                  entry.label.find( replies[step] ) != std::string::npos );
                    } );
                    REQUIRE( action != frame.valid_actions.end() );
                    REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                                       "handoff-" + std::to_string( step++ ), action->id,
                                                       action->stable_id, {} } ) );
                } );
                semantic_surface_manager_session session( manager );
                player.talk_to( get_talker_for( *speaker ) );
                CHECK( step == replies.size() + 1 );
                CHECK( player.amount_of( bandages ) == 0 );
                CHECK( speaker->amount_of( bandages ) == initial_bandages + 2 );
                REQUIRE( quest->get_radio_meeting()->delivered );
                CHECK( *quest->get_radio_meeting()->delivered == std::vector<int>{ 2 } );
                CHECK_FALSE( quest->in_progress() );
                CHECK_FALSE( quest->has_failed() );
                CHECK( speaker->is_player_ally() );
                CHECK( speaker->is_following() );
                CHECK( radio_meeting::bandit_under_cover( player, *speaker ) );
                CHECK( radio_meeting::bandit_regrouping( *speaker, quest->get_id() ) );
                CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
                return;
            }
        }

        if( scene == encounter::arrived_lookout ) {
            SECTION( "a lookout interrupts waiting as soon as the player is spotted" ) {
                talk_to_lone_speaker();
                REQUIRE( radio_meeting::recruit_bandit_under_cover( player, *speaker ) );
                REQUIRE_FALSE( first->sees( here, player ) );
                const activity_id wait( "ACT_WAIT" );
                player.assign_activity( wait_activity_actor( 5_minutes ) );
                radio_meeting::service_camp_hail( player );
                REQUIRE( player.activity.id() == wait );
                first->setpos( here, tripoint_bub_ms( 20, 14, 0 ), false );
                here.build_map_cache( 0 );
                REQUIRE( first->sees( here, player ) );
                REQUIRE( rl_dist( first->pos_abs(), player.pos_abs() ) > 6 );
                require_interrupted_wait = true;
                check_demand( [&]() {
                    radio_meeting::service_camp_hail( player );
                }, first.get() );
                CHECK( player.activity.is_null() );
                return;
            }
        }

        if( scene == encounter::lookout_intercept ) {
            SECTION( "a visible lookout can hail outside talking range, but a hidden one cannot" ) {
                speaker->setpos( here, tripoint_bub_ms( 15, 7, 0 ), false );
                first->setpos( here, tripoint_bub_ms( 20, 14, 0 ), false );
                here.build_map_cache( 0 );
                REQUIRE_FALSE( player.sees_without_clairvoyance( here, *speaker ) );
                REQUIRE( first->sees( here, player ) );
                REQUIRE( rl_dist( first->pos_abs(), player.pos_abs() ) > 6 );
                REQUIRE_FALSE( radio_meeting::bandit_regrouping( *speaker, quest->get_id() ) );
                const efftype_id blindness( "blind" );
                player.add_effect( blindness, 1_minutes );
                player.recalc_sight_limits();
                here.build_map_cache( 0 );
                REQUIRE( first->sees_without_clairvoyance_physical( here, player ) );
                REQUIRE_FALSE( player.sees_without_clairvoyance( here, *first ) );
                CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
                CHECK_FALSE( radio_meeting::bandit_hail_claimed( *first, quest->get_id() ) );
                player.remove_effect( blindness );
                player.recalc_sight_limits();
                here.build_map_cache( 0 );
                REQUIRE( player.sees_without_clairvoyance( here, *first ) );
                CHECK_FALSE( radio_meeting::camp_combat_active( quest->get_id() ) );
                CHECK_FALSE( first->is_enemy() );
                CHECK( quest->in_progress() );
                check_demand( [&]() {
                    radio_meeting::service_camp_hail( player );
                }, first.get() );
                CHECK_FALSE( speaker->is_enemy() );
                if( cannibals ) {
                    CHECK_FALSE( radio_meeting::bandit_hail_claimed( *speaker, quest->get_id() ) );
                }
                return;
            }
        }

        if( scene == encounter::crossing ) {
            SECTION( "a recruited talker opens the demand after crossing together" ) {
                REQUIRE( radio_meeting::recruit_bandit_under_cover( player, *speaker ) );
                radio_meeting::note_bandit_conversation_closed( player, *speaker );
                const tripoint_abs_omt origin = speaker->pos_abs_omt();
                const tripoint_abs_omt destination = origin + point::east;
                smallmap crossing;
                map &next = *crossing.cast_to_map();
                swap_map active_crossing( next );
                crossing.generate( destination, calendar::turn, true );
                next.load( project_to<coords::sm>( destination ) - point::east, false );
                for( const tripoint_bub_ms &tile : next.points_in_rectangle(
                         tripoint_bub_ms( 0, 0, 0 ), tripoint_bub_ms( 23, 23, 0 ) ) ) {
                    next.ter_set( tile, ter_id( tile.y() == 8 ? "t_wall" : "t_floor" ) );
                    next.furn_set( tile, furn_str_id::NULL_ID() );
                }
                first->setpos( next, tripoint_bub_ms( 9, 6, 0 ), false );
                second->setpos( next, tripoint_bub_ms( 10, 6, 0 ), false );
                speaker->setpos( next, tripoint_bub_ms( 11, 12, 0 ), false );
                player.set_pos_abs_only( next.get_abs( tripoint_bub_ms( 12, 12, 0 ) ) );
                next.build_map_cache( 0 );
                REQUIRE( player.pos_abs_omt() == destination );
                REQUIRE( speaker->pos_abs_omt() == origin );
                CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
                CHECK( speaker->is_player_ally() );

                speaker->setpos( next, tripoint_bub_ms( 13, 12, 0 ), false );
                next.build_map_cache( 0 );
                REQUIRE( speaker->pos_abs_omt() == destination );
                REQUIRE( player.sees_without_clairvoyance( next, *speaker ) );
                REQUIRE_FALSE( player.sees_without_clairvoyance( next, *first ) );
                REQUIRE_FALSE( player.sees_without_clairvoyance( next, *second ) );

                // Isolate NPC-initiated TALK from native urgent cold recovery.
                speaker->set_all_parts_temp_conv( BODYTEMP_NORM );
                speaker->set_all_parts_temp_cur( BODYTEMP_NORM );
                check_demand( [&]() {
                    speaker->set_attitude( NPCATT_TALK );
                    speaker->set_moves( to_moves<int>( 1_seconds ) );
                    speaker->move();
                } );
                return;
            }
        }
        return;
    }
#endif

    std::optional<override_option> no_npc_food;
    restore_on_out_of_scope restore_temperature( get_weather().forced_temperature );
    if( split ) {
        REQUIRE( radio_meeting::recruit_bandit_under_cover( player, *speaker ) );
        radio_meeting::note_bandit_conversation_closed( player, *speaker );
        for( npc *lookout : { first.get(), second.get() } ) {
            const auto prior_position = lookout->pos_bub( here );
            lookout->setpos( here, tripoint_bub_ms( 18, 14, 0 ), false );
            here.build_map_cache( 0 );
            lookout->set_attitude( NPCATT_KILL );
            CHECK( lookout->attitude_to( *speaker ) == Creature::Attitude::FRIENDLY );
            CHECK( speaker->attitude_to( *lookout ) == Creature::Attitude::FRIENDLY );
            CHECK( lookout->has_faction_relationship( *speaker,
                   npc_factions::relationship::watch_your_back ) );
            CHECK_FALSE( lookout->has_faction_relationship( *speaker,
                         npc_factions::relationship::kill_on_sight ) );
            REQUIRE( lookout->sees( here, *speaker ) );
            lookout->regen_ai_cache();
            CHECK_FALSE( lookout->wont_hit_friend( player.pos_bub( here ),
                                                   item( itype_id( "rock" ) ), true ) );
            lookout->set_attitude( NPCATT_NULL );
            lookout->setpos( here, prior_position, false );
        }
        here.build_map_cache( 0 );
        REQUIRE_FALSE( first->sees( here, player ) );
        CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
        CHECK( speaker->is_player_ally() );
        if( !cannibals ) {
            // The first lookout can trigger the demand while the other is still
            // walking to the temporary guard post beside the speaker.
            REQUIRE( second->get_guard_post() );
            // Keep meals and shelter needs from preempting either leg of the trip.
            no_npc_food.emplace( "NO_NPC_FOOD", "true" );
            get_weather().forced_temperature = units::from_celsius( 21 );
            second->set_all_parts_temp_conv( BODYTEMP_NORM );
            second->set_all_parts_temp_cur( BODYTEMP_NORM );
            run_npc_turn( *second );
            REQUIRE( second->get_committed_goal() == "return_to_guard_pos" );
            REQUIRE( second->get_guard_post() != second->pos_abs() );
        }
    }
    first->setpos( here, tripoint_bub_ms( 15, 13, 0 ), false );
    here.build_map_cache( 0 );
    REQUIRE( player.sees_without_clairvoyance( here, *first ) );
    REQUIRE_FALSE( player.sees_without_clairvoyance( here, *second ) );
    CHECK( radio_meeting::take_camp_hail( player ) == speaker );
    CHECK_FALSE( speaker->is_player_ally() );
    CHECK_FALSE( quest->in_progress() );
    CHECK_FALSE( quest->has_failed() );
    CHECK( speaker->is_enemy() == cannibals );
    CHECK( radio_meeting::take_camp_hail( player ) == nullptr );

    const std::string result_key = "radio_meeting_robbery_result_" + std::to_string( quest->get_id() );
    const std::string contact_key = "radio_meeting_robbery_contact_" + std::to_string( quest->get_id() );
    on_out_of_scope reset_robbery( [&]() {
        get_globals().remove_global_value( result_key );
        get_globals().remove_global_value( contact_key );
        player.remove_value( "radio_meeting_arrival_vehicle" );
        player.remove_value( "radio_meeting_arrival_position" );
    } );
    player.remove_items_with( []( const item & ) { return true; } );
    REQUIRE( player.wear_item( item( itype_id( "jeans" ) ), false ) );
    item weapon( itype_id( "hammer" ) );
    REQUIRE( player.wield( weapon ) );

    const auto choose_robbery_response = [&]( const std::string &response ) {
#if defined(TILES)
        software_render_fixture renderer;
        REQUIRE( renderer.available() );
        renderer_recovery_test_support::setup_software_ui();
        int demands = 0;
        semantic_surface_manager manager( "radio-robbery-test" );
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & frame ) {
            if( frame.kind != "shakedown_demand" ) {
                return;
            }
            ++demands;
            REQUIRE( frame.payload.at( "payment_surface" ) == ( cannibals ? "none" : "surrender" ) );
            CHECK( frame.payload.at( "opening" ) == ( cannibals ? "radio_cannibal_ambush" : "radio_robbery" ) );
            REQUIRE( frame.valid_actions.size() == ( cannibals ? 1 : 2 ) );
            if( !cannibals ) {
                CHECK( frame.valid_actions.front().id == "shakedown.pay" );
            }
            CHECK( frame.valid_actions.back().id == "shakedown.fight" );
            REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                               "robbery-answer", response, std::nullopt, {} } ) );
        } );
        semantic_surface_manager_session session( manager );
        radio_meeting::prompt_camp_reveal( player, *speaker );
        CHECK( demands == 1 );
#else
        if( !cannibals ) {
            REQUIRE( radio_meeting::settle_camp_reveal( player, *speaker,
                     response == "shakedown.pay" ) );
        }
#endif
    };
    if( cannibals || !split ) {
        choose_robbery_response( "shakedown.fight" );
        radio_meeting::service_camp_combat( player );
        CHECK( speaker->get_attitude() == NPCATT_KILL );
        REQUIRE( quest->is_complete( speaker->getID() ) );
        REQUIRE( std::find( speaker->chatbin.missions_assigned.begin(),
                            speaker->chatbin.missions_assigned.end(), quest ) !=
                 speaker->chatbin.missions_assigned.end() );
        REQUIRE( speaker->sees( here, player ) );
        REQUIRE_FALSE( speaker->is_stationary( true ) );
        speaker->regen_ai_cache();
        CHECK( speaker->get_attitude() == NPCATT_KILL );
        speaker->set_moves( to_moves<int>( 1_seconds ) );
        speaker->move();
        CHECK( speaker->get_moves() < to_moves<int>( 1_seconds ) );
        CHECK( speaker->get_attitude() == NPCATT_KILL );
        CHECK( first->get_attitude() == NPCATT_KILL );
        CHECK_FALSE( second->is_enemy() );
        CHECK( player.is_armed() );
        CHECK( player.is_wearing( itype_id( "jeans" ) ) );
        CHECK_FALSE( radio_meeting::settle_camp_reveal( player, *speaker, true ) );
        return;
    }

    const tripoint_bub_ms used_tile( 10, 14, 0 );
    const tripoint_bub_ms other_tile( 10, 15, 0 );
    vehicle *used = here.add_vehicle( vproto_id( "test_shopping_cart" ), used_tile, 0_degrees, 0,
                                     veh_spawn_status::UNDAMAGED );
    vehicle *other = here.add_vehicle( vproto_id( "test_shopping_cart" ), other_tile, 0_degrees, 0,
                                      veh_spawn_status::UNDAMAGED );
    REQUIRE( used );
    REQUIRE( other );
    on_out_of_scope remove_vehicles( [&]() {
        player.grab( object_type::NONE );
        here.destroy_vehicle( used );
        here.destroy_vehicle( other );
    } );
    const auto used_cargo = here.veh_at( used_tile ).cargo();
    const auto other_cargo = here.veh_at( other_tile ).cargo();
    REQUIRE( used_cargo );
    REQUIRE( other_cargo );
    item bag( itype_id( "backpack" ) );
    REQUIRE( bag.put_in( item( itype_id( "9mm" ), calendar::turn, 17 ), pocket_type::CONTAINER ).success() );
    const auto contents = used->add_item( here, used_cargo->part(), bag );
    REQUIRE( contents );
    const auto cargo_uid = ( **contents ).uid().get_value();
    const auto ammo_uid = ( **contents ).all_items_top().front()->uid().get_value();
    const auto part_uid = used_cargo->part().get_base().uid().get_value();
    used_cargo->part().locked = true;
    REQUIRE( other->add_item( here, other_cargo->part(), item( itype_id( "hammer" ) ) ) );
    here.add_item( tripoint_bub_ms( 11, 14, 0 ), item( itype_id( "hammer" ) ) );
    player.set_pos_abs_only( here.get_abs( tripoint_bub_ms( 11, 14, 0 ) ) );
    player.grab( object_type::VEHICLE, tripoint_rel_ms( -1, 0, 0 ) );
    radio_meeting::remember_arrival_vehicle( player );
    player.grab( object_type::NONE );
    CHECK( radio_meeting::bandit_robbery_vehicle( player, *speaker ) == used );

    tinymap stash;
    stash.load( camp, false );
    map &home = *stash.cast_to_map();
    for( const auto &tile : home.points_on_zlevel( camp.z() ) ) {
        home.ter_set( tile, ter_id( "t_wall" ) );
        home.furn_set( tile, furn_str_id::NULL_ID() );
    }
    const auto &site = state.sites.front();
    const auto heading_home = [&]( const npc & who ) {
        const auto *member = site.find_member( who.getID() );
        REQUIRE( member );
        return who.has_omt_destination() && who.goal == project_to<coords::omt>( member->home_spawn_tile );
    };
    CHECK_FALSE( radio_meeting::settle_camp_reveal( player, *speaker, true ) );
    CHECK_FALSE( outing.returning );
    CHECK_FALSE( heading_home( *speaker ) );
    CHECK_FALSE( heading_home( *first ) );
    CHECK_FALSE( heading_home( *second ) );
    CHECK( player.is_armed() );
    CHECK( player.is_wearing( itype_id( "jeans" ) ) );
    CHECK( used->get_items( used_cargo->part() ).size() == 1 );
    first->set_attitude( NPCATT_TALK );
#if defined(TILES)
    // Let the production radio caller establish its own harness session.  An
    // externally bound session would hide a missing owner during activity.
    const auto env_value = []( const char *name ) -> std::optional<std::string> {
        const char *value = std::getenv( name );
        return value ? std::optional<std::string>( value ) : std::nullopt;
    };
    const auto set_env = []( const char *name, const std::optional<std::string> &value ) {
#if defined(_WIN32)
        _putenv_s( name, value ? value->c_str() : "" );
#else
        if( value ) {
            setenv( name, value->c_str(), 1 );
        } else {
            unsetenv( name );
        }
#endif
    };
    const auto old_run = env_value( "OPENCLAW_HARNESS_RUN_ID" );
    const auto old_bound = env_value( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID" );
    const auto old_path = env_value( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH" );
    static int retry_run_sequence = 0;
    const std::string run = "radio-failed-surrender-retry-" + std::to_string( ++retry_run_sequence );
    set_env( "OPENCLAW_HARNESS_RUN_ID", run );
    set_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", run );
    set_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", std::nullopt );
    auto &manager = openclaw_harness_semantic_surface_manager();
    on_out_of_scope restore_semantic( [&]() {
        manager.set_descriptor_observer( {} );
        set_env( "OPENCLAW_HARNESS_RUN_ID", old_run );
        set_env( "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", old_bound );
        set_env( "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH", old_path );
    } );
    REQUIRE( active_semantic_surface_manager() == nullptr );
    REQUIRE( manager.stack().empty() );
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    int demands = 0;
    int failures = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor &frame ) {
        CHECK( active_semantic_surface_manager() == &manager );
        if( frame.kind == "shakedown_demand" ) {
            ++demands;
            REQUIRE( demands <= 2 );
            CHECK( frame.payload.at( "opening" ) == "radio_robbery" );
            CHECK( frame.payload.at( "payment_surface" ) == "surrender" );
            REQUIRE( std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor & action ) {
                return action.id == "shakedown.pay" && action.enabled;
            } ) );
            if( demands == 2 ) {
                REQUIRE( failures == 1 );
                home.ter_set( tripoint_bub_ms( 12, 12, camp.z() ), ter_id( "t_floor" ) );
            }
            REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                               "radio-pay-" + std::to_string( demands ), "shakedown.pay", std::nullopt, {} } ) );
        } else if( frame.kind == "prompt" ) {
            ++failures;
            REQUIRE( failures == 1 );
            CHECK( frame.payload.at( "text" ).find( "Nothing changed hands" ) != std::string::npos );
            CHECK( player.is_armed() );
            CHECK( player.is_wearing( itype_id( "jeans" ) ) );
            CHECK( used->get_items( used_cargo->part() ).size() == 1 );
            CHECK_FALSE( outing.returning );
            REQUIRE( std::any_of( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor & action ) {
                return action.id == "prompt.cancel" && action.enabled;
            } ) );
            REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                               "radio-failure-dismiss", "prompt.cancel", std::nullopt, {} } ) );
        } else {
            FAIL( "Unexpected semantic owner: " << frame.kind );
        }
    } );
    radio_meeting::prompt_camp_reveal( player, *speaker );
    CHECK( demands == 2 );
    CHECK( failures == 1 );
    CHECK( active_semantic_surface_manager() == nullptr );
#else
    home.ter_set( tripoint_bub_ms( 12, 12, camp.z() ), ter_id( "t_floor" ) );
    choose_robbery_response( "shakedown.pay" );
#endif
    CHECK_FALSE( player.is_armed() );
    CHECK_FALSE( player.is_wearing( itype_id( "jeans" ) ) );
    CHECK( used->get_items( used_cargo->part() ).empty() );
    CHECK( used_cargo->part().get_base().uid().get_value() == part_uid );
    CHECK( other->get_items( other_cargo->part() ).size() == 1 );
    CHECK_FALSE( here.i_at( tripoint_bub_ms( 11, 14, 0 ) ).empty() );
    CHECK( outing.returning );
    for( npc *who : { speaker, first.get(), second.get() } ) {
        CHECK( heading_home( *who ) );
        CHECK( who->is_travelling() );
        CHECK( who->get_attitude() == NPCATT_NULL );
        CHECK_FALSE( who->omt_path.empty() );
    }
    CHECK_FALSE( radio_meeting::settle_camp_reveal( player, *speaker, true ) );
    const auto events = recent_meeting_events( memory_key );
    REQUIRE( events.size() == old_meeting_events.size() + 1 );
    CHECK( events.back() == "You met and robbed them." );
    bool found_exact_cargo = false;
    for( const auto &tile : home.points_on_zlevel( camp.z() ) ) {
        for( const item &goods : home.i_at( tile ) ) {
            if( goods.uid().get_value() == cargo_uid ) {
                REQUIRE( goods.all_items_top().size() == 1 );
                CHECK( goods.all_items_top().front()->uid().get_value() == ammo_uid );
                CHECK( goods.all_items_top().front()->charges == 17 );
                found_exact_cargo = true;
            }
        }
    }
    CHECK( found_exact_cargo );

    // Prove ordinary paid departure independently of urgent native needs.
    // NPCs at risk of freezing can legitimately delay to recover warmth.
    speaker->set_hunger( 0 );
    speaker->set_stored_kcal( speaker->get_healthy_kcal() );
    speaker->set_thirst( 0 );
    speaker->set_all_parts_temp_conv( BODYTEMP_NORM );
    speaker->set_all_parts_temp_cur( BODYTEMP_NORM );
    const tripoint_abs_ms before_departure = speaker->pos_abs();
    speaker->set_moves( to_moves<int>( 1_seconds ) );
    speaker->move();
    CHECK( speaker->pos_abs() != before_departure );

    REQUIRE( second->get_committed_goal() != "return_to_guard_pos" );
    CHECK_FALSE( second->get_guard_post() );
    const auto *lookout = site.find_member( second->getID() );
    REQUIRE( lookout );
    const int distance = rl_dist( second->pos_abs(), lookout->home_spawn_tile );
    run_npc_turns( *second, 60, [&]( const npc &who ) {
        return rl_dist( who.pos_abs(), lookout->home_spawn_tile ) < distance;
    } );
    CAPTURE( second->get_committed_goal(), second->activity.id().str(), second->pos_abs() );
    CHECK( rl_dist( second->pos_abs(), lookout->home_spawn_tile ) < distance );
    CHECK( heading_home( *second ) );
}

TEST_CASE( "signal residents followed by native camp generation preserve ownership",
           "[bandit][live_world][natural_worldgen][signal_ownership]" )
{
    const bandit_live_world::world_state old_world = overmap_buffer.global_state.bandit_live_world;
    const unsigned int old_seed = g->get_seed();
    on_out_of_scope restore( [old_world, old_seed]() {
        for( const auto &site : overmap_buffer.global_state.bandit_live_world.sites ) {
            for( const auto &member : site.members ) {
                if( overmap_buffer.find_npc( member.npc_id ) ) {
                    auto actor = overmap_buffer.remove_npc( member.npc_id );
                    if( actor && actor->get_faction() ) {
                        actor->get_faction()->remove_member( member.npc_id );
                    }
                }
            }
        }
        overmap_buffer.clear();
        overmap_buffer.global_state.bandit_live_world = old_world;
        g->set_seed( old_seed );
    } );
    overmap_buffer.clear();
    auto &state = overmap_buffer.global_state.bandit_live_world;
    state.clear();
    constexpr std::uint32_t seed = 830205018;
    g->set_seed( seed );
    rng_set_engine_seed( seed );
    overmap_special_batch empty_batch( point_abs_om( 1, 0 ) );
    overmap_buffer.create_custom_overmap( point_abs_om( 1, 0 ), empty_batch );
    overmap &generated = overmap_buffer.get( point_abs_om( 1, 0 ) );
    const overmap_special_id special_id( "bandit_camp" );
    const overmap_special &special = special_id.obj();
    const city no_city;
    std::optional<tripoint_abs_omt> origin;
    for( int attempt = 0; attempt < 100 && !origin; ++attempt ) {
        const tripoint_om_omt local( 10 + ( attempt % 10 ) * 16,
                                     10 + ( attempt / 10 ) * 16, 0 );
        if( !generated.can_place_special( special, local, om_direction::type::north, false ) ) {
            continue;
        }
        const auto placed = generated.place_special( special, local, om_direction::type::north,
                            no_city, false, false );
        for( const tripoint_om_omt tile : placed ) {
            if( generated.overmap_special_at( tile ) == special_id ) {
                origin = project_combine( generated.pos(),
                                         generated.overmap_special_origin_at( tile ).value_or( tile ) );
                break;
            }
        }
    }
    REQUIRE( origin );
    bandit_live_world::register_abstract_sites_near( state, *origin, 3, existing_special_lookup );
    REQUIRE( state.sites.size() == 1 );
    auto &site = state.sites.front();
    REQUIRE( site.source_id == "bandit_camp" );
    const auto observer = resolve_live_bandit_staffed_observer_for_test( state, 0 );
    REQUIRE( observer.exclusion_reason.empty() );
    live_bandit_signal_observation smoke;
    smoke.mark.kind = "smoke";
    smoke.mark.mark_id = "ownership-control";
    smoke.source_omt = site.anchor;
    smoke.range_cap_omt = 4;
    observe_live_hostile_signal_sources_for_test( { smoke } );
    std::set<character_id> lazy_ids;
    for( const auto &member : site.members ) {
        lazy_ids.insert( member.npc_id );
    }
    REQUIRE( lazy_ids.size() > 1 );
    const tripoint_abs_omt anchor = site.anchor;
    {
        auto unrelated = round_trip( state );
        CHECK_FALSE( bandit_live_world::consume_pending_native_spawn( unrelated, "cannibal_camp",
                     anchor, "bandit" ) );
        CHECK_FALSE( bandit_live_world::consume_pending_native_spawn( unrelated, "bandit_camp",
                     anchor + point( 50, 0 ), "bandit" ) );
        CHECK_FALSE( bandit_live_world::consume_pending_native_spawn( unrelated, "bandit_camp",
                     anchor, "bandit_trader" ) );
        for( auto &member : unrelated.sites.front().members ) {
            REQUIRE( member.pending_native_spawn );
            member.pending_native_spawn = false; // Legacy provenance is unknown.
        }
        CHECK_FALSE( bandit_live_world::consume_pending_native_spawn( unrelated, "bandit_camp",
                     anchor, "bandit" ) );
        unrelated = round_trip( state );
        unrelated.sites.push_back( unrelated.sites.front() );
        CHECK_FALSE( bandit_live_world::consume_pending_native_spawn( unrelated, "bandit_camp",
                     anchor, "bandit" ) );
    }
    const character_id away_id = *lazy_ids.begin();
    const character_id dead_id = *std::next( lazy_ids.begin() );
    auto away = overmap_buffer.find_npc( away_id );
    REQUIRE( away );
    away->spawn_at_omt( anchor + point( 2, 0 ) );
    away->set_pain( 25 );
    away->set_part_hp_cur( bodypart_id( "arm_l" ), 20 );
    away->i_add( item( itype_id( "rock" ), calendar::turn ) );
    const tripoint_abs_ms away_position = away->pos_abs();
    const auto away_mission = away->mission;
    REQUIRE( bandit_live_world::update_member_state( site, dead_id,
             bandit_live_world::member_state::dead, "control casualty" ) );
    auto casualty = overmap_buffer.remove_npc( dead_id );
    REQUIRE( casualty );
    if( casualty->get_faction() ) {
        casualty->get_faction()->remove_member( dead_id );
    }
    // Persist both the overmap NPC bodies and the owning ledger before mapgen.
    const auto saved_before_mapgen = round_trip( state );
    overmap_buffer.save();
    overmap_buffer.reset();
    state = saved_before_mapgen;
    overmap_buffer.get( point_abs_om( 1, 0 ) );
    away = overmap_buffer.find_npc( away_id );
    REQUIRE( away );
    REQUIRE( away->pos_abs() == away_position );
    REQUIRE( away->get_pain() == 25 );
    REQUIRE( away->get_part_hp_cur( bodypart_id( "arm_l" ) ) == 20 );
    REQUIRE( away->has_amount( itype_id( "rock" ), 1 ) );
    CHECK( away->mission == away_mission );
    for( const tripoint_abs_omt &omt : state.sites.front().footprint ) {
        if( omt.z() == 0 ) {
            smallmap native_map;
            native_map.generate( omt, calendar::turn, true );
        }
    }
    const auto *after = find_site_by_source( state, "bandit_camp" );
    REQUIRE( after );
    const JsonArray definitions = json_loader::from_path( cata_path( cata_path::root_path::data,
                                  "json/mapgen/hells_raiders/bandit_camp.json" ) ).get_array();
    REQUIRE_FALSE( definitions.empty() );
    JsonObject definition = definitions.get_object( 0 );
    definition.allow_omitted_members();
    JsonObject map_object = definition.get_object( "object" );
    map_object.allow_omitted_members();
    const JsonArray placements = map_object.get_array( "place_npcs" );
    const std::size_t native_slots = placements.size();
    std::map<std::string, int> native_templates;
    for( JsonObject placement : placements ) {
        placement.allow_omitted_members();
        ++native_templates[placement.get_string( "class" )];
    }
    CHECK( after->members.size() == native_slots );
    CHECK( after->living_total == static_cast<int>( native_slots ) - 1 );
    std::set<character_id> ids;
    std::map<std::string, int> actual_templates;
    for( const auto &member : after->members ) {
        REQUIRE( ids.insert( member.npc_id ).second );
        ++actual_templates[member.npc_template_id];
        if( member.npc_id == dead_id ) {
            CHECK( member.state == bandit_live_world::member_state::dead );
            CHECK_FALSE( overmap_buffer.find_npc( member.npc_id ) );
        } else {
            REQUIRE( overmap_buffer.find_npc( member.npc_id ) );
        }
        CHECK_FALSE( member.pending_native_spawn );
    }
    CHECK( actual_templates == native_templates );
    for( const character_id id : lazy_ids ) {
        CHECK( ids.count( id ) == 1 );
    }
    CHECK( after->roster().valid );
    away = overmap_buffer.find_npc( away_id );
    REQUIRE( away );
    CHECK( away->pos_abs() == away_position );
    CHECK( away->get_pain() == 25 );
    CHECK( away->get_part_hp_cur( bodypart_id( "arm_l" ) ) == 20 );
    CHECK( away->has_amount( itype_id( "rock" ), 1 ) );
    CHECK( away->mission == away_mission );
    const auto saved = round_trip( state );
    REQUIRE( saved.sites.size() == 1 );
    CHECK( saved.sites.front().living_total == after->living_total );
    CHECK( saved.sites.front().members.size() == ids.size() );
    overmap_buffer.save();
    overmap_buffer.reset();
    state = saved;
    overmap_buffer.get( point_abs_om( 1, 0 ) );
    away = overmap_buffer.find_npc( away_id );
    REQUIRE( away );
    CHECK( away->pos_abs() == away_position );
    CHECK( away->get_part_hp_cur( bodypart_id( "arm_l" ) ) == 20 );
    CHECK( away->has_amount( itype_id( "rock" ), 1 ) );
    CHECK( away->mission == away_mission );
    CHECK_FALSE( overmap_buffer.find_npc( dead_id ) );
    bandit_live_world::register_abstract_sites_near( state, anchor, 3, existing_special_lookup );
    CHECK( state.sites.front().members.size() == ids.size() );
}

TEST_CASE( "pending native placement preserves an active local outing",
           "[bandit][live_world][signal_ownership]" )
{
    JsonObject document = json_loader::from_path( cata_path( cata_path::root_path::base,
                          "tests/data/r054_local_ownership_clock.json" ) ).get_object();
    document.allow_omitted_members();
    JsonObject fixture = document.get_array( "cases" ).get_object( 0 );
    fixture.allow_omitted_members();
    bandit_live_world::world_state world;
    world.deserialize( fixture.get_object( "world" ) );
    auto *site = world.find_site( "overmap_special:bandit_camp@129,149,0" );
    REQUIRE( site );
    REQUIRE( site->roster().valid );
    const auto *outing = site->active_external_outing();
    REQUIRE( outing );
    REQUIRE( outing->owner == bandit_live_world::simulation_owner::local );
    auto *member = site->find_member( character_id( 4 ) );
    REQUIRE( member );
    REQUIRE( member->state == bandit_live_world::member_state::local_contact );
    // The retained fixture predates provenance. Set the new marker explicitly
    // as a control; this does not infer it for that historical save.
    member->pending_native_spawn = true;
    const std::string before = serialize_state( world );
    REQUIRE( bandit_live_world::consume_pending_native_spawn( world, "bandit_camp",
             site->anchor, "bandit" ) );
    CHECK_FALSE( member->pending_native_spawn );
    member->pending_native_spawn = true;
    CHECK( serialize_state( world ) == before );
}

TEST_CASE( "natural hunting blind watch uses the production selector and exact pair handoff",
           "[bandit][live_world][natural_worldgen][structural_bounty][slow]" )
{
    const time_point saved_fixture_turn = calendar::turn;
    on_out_of_scope restore_fixture_turn( [saved_fixture_turn]() {
        set_time( saved_fixture_turn );
    } );
    map &main_map = get_map();
    const tripoint_abs_ms saved_player_position = get_avatar().pos_abs();
    const tripoint_abs_sm saved_map_origin = main_map.get_abs_sub();
    on_out_of_scope restore_location( [&main_map, saved_player_position, saved_map_origin]() {
        g->place_player_overmap( project_to<coords::omt>( saved_player_position ), false );
        main_map.load( saved_map_origin, false );
        get_avatar().setpos( saved_player_position, false );
    } );
    // The optical query uses native illumination at the same minute as the
    // maintenance transaction, rather than midnight before its later handoff.
    set_time( calendar::start_of_cataclysm + 1000_minutes );
    overmap_buffer.clear();
    on_out_of_scope clear_generated_world( []() {
        overmap_buffer.clear();
    } );

    const point_abs_om origin( 31, 31 );
    for( int dx = -1; dx <= 1; ++dx ) {
        for( int dy = -1; dy <= 1; ++dy ) {
            const point_abs_om address( origin.x() + dx, origin.y() + dy );
            overmap_special_batch custom_batch( address );
            overmap_buffer.create_custom_overmap( address, custom_batch );
        }
    }
    overmap &generated = overmap_buffer.get( origin );
    const overmap_special &blind = overmap_special_id( "Hunting Blind" ).obj();
    const city cit;
    std::optional<tripoint_abs_omt> blind_omt;
    for( int x = 8; x < OMAPX - 8 && !blind_omt; ++x ) {
        for( int y = 8; y < OMAPY - 8 && !blind_omt; ++y ) {
            const tripoint_om_omt local( x, y, 0 );
            for( int corridor_x = x - 6; corridor_x <= x + 2; ++corridor_x ) {
                for( int corridor_y = y - 3; corridor_y <= y + 4; ++corridor_y ) {
                    generated.ter_set( { corridor_x, corridor_y, 0 }, oter_id( "field" ) );
                }
            }
            generated.ter_set( { x, y + 1, 0 }, oter_id( "field" ) );
            generated.ter_set( { x, y + 2, 0 }, oter_id( "field" ) );
            generated.ter_set( { x, y + 3, 0 }, oter_id( "field" ) );
            if( generated.ter( { x, y + 1, 0 } ).id().str() != "field" ||
                generated.ter( { x, y + 2, 0 } ).id().str() != "field" ||
                generated.ter( { x, y + 3, 0 } ).id().str() != "field" ||
                !generated.can_place_special( blind, local, om_direction::type::north, false ) ) {
                continue;
            }
            const std::vector<tripoint_om_omt> placed = generated.place_special(
                        blind, local, om_direction::type::north, cit, false, false );
            if( placed.size() == 1 ) {
                blind_omt = project_combine( origin, placed.front() );
            }
        }
    }
    REQUIRE( blind_omt );
    const tripoint_abs_omt blind_pos = *blind_omt;
    const tripoint_abs_omt target( blind_pos.x(), blind_pos.y() + 3, blind_pos.z() );
    CHECK( overmap_buffer.ter( tripoint_abs_omt( blind_pos.x(), blind_pos.y() + 1,
                               blind_pos.z() ) ).id().str() == "field" );
    CHECK( overmap_buffer.ter( tripoint_abs_omt( blind_pos.x(), blind_pos.y() + 2,
                               blind_pos.z() ) ).id().str() == "field" );
    CHECK( overmap_buffer.ter( target ).id().str() == "field" );

    // Overmap placement alone does not create the physical ray geometry
    // required by the production optical reader. Prepare the blind and the
    // corridor through ordinary native loading; the reader still decides
    // visibility and route safety.
    {
        for( int y = blind_pos.y(); y <= target.y(); ++y ) {
            tinymap ray_geometry;
            ray_geometry.load( tripoint_abs_omt( blind_pos.x(), y, blind_pos.z() ), false );
        }
    }

    bandit_live_world::world_state world;
    bandit_live_world::site_record site;
    site.site_id = "overmap_special:bandit_camp@" +
                   std::to_string( blind_pos.x() + 1 ) + "," +
                   std::to_string( blind_pos.y() - 2 ) + ",0";
    site.source_kind = bandit_live_world::anchor_source_kind::overmap_special;
    site.site_kind = bandit_live_world::owned_site_kind::bandit_camp;
    site.profile = bandit_live_world::hostile_site_profile::camp_style;
    site.source_id = "bandit_camp";
    site.anchor = tripoint_abs_omt( blind_pos.x() + 1, blind_pos.y() - 2, 0 );
    site.footprint.push_back( site.anchor );
    site.routine_activated_minutes = 0;
    site.living_total = 3;
    site.supply_accounted_living_total = 3;
    const tripoint_abs_ms home = project_to<coords::ms>( site.anchor );
    for( int index = 0; index < 3; ++index ) {
        const tripoint_abs_ms tile( home.x() + index, home.y(), home.z() );
        site.members.push_back( { character_id( 710000 + index ), "bandit", tile,
                                  bandit_live_world::member_state::at_home, false, "" } );
        site.spawn_tiles.push_back( { tile, 1 } );
    }
    world.sites.push_back( site );
    world.sites.front().intelligence_map.terrain_scan_cursor = 6;

    const auto terrain_lookup = []( const tripoint_abs_omt & omt ) -> std::optional<std::string> {
        if( !overmap_buffer.ter_existing( omt ).is_valid() )
        {
            return std::nullopt;
        }
        return overmap_buffer.ter( omt ).id().str();
    };
    const auto route_lookup = []( const bandit_live_world::site_record & owned,
    const bandit_live_world::structural_outing_plan & plan ) {
        int budget = 64;
        return live_bandit_structural_route_read_for_test( owned, plan, budget );
    };
    bandit_live_world_probe::session optical_probe(
        bandit_live_world_probe::collection_mode::transition_events );
    const auto maintenance = bandit_live_world::advance_structural_bounty_maintenance(
                                 world, 1000, 1, 1, terrain_lookup,
    []( const bandit_live_world::site_record &, const bandit_live_world::camp_map_lead & ) {
        return bandit_live_world::structural_threat_read();
    }, route_lookup );
    const bandit_live_world::site_record &routed = world.sites.front();
    std::ostringstream optical_reads;
    const auto &optical_snapshot = optical_probe.result();
    for( const auto &event : optical_snapshot.transition_events ) {
        if( event.transition == "watch_geometry_read" ) {
            optical_reads << event.site_id << " generation=" << event.generation
                          << " " << event.reason << '\n';
        }
    }
    CAPTURE( optical_reads.str(), optical_snapshot.dropped_transition_events );
    CAPTURE( blind_pos, target, maintenance.scan.candidates_sampled, maintenance.scan.leads_seeded,
             maintenance.dispatches_planned, maintenance.dispatches_blocked,
             maintenance.scan.notes, maintenance.outing.notes,
             bandit_live_world::render_structural_bounty_maintenance_report( maintenance ) );
    REQUIRE( maintenance.scan.candidates_sampled == 1 );
    REQUIRE( maintenance.dispatches_planned == 1 );
    REQUIRE( maintenance.dispatches_applied == 1 );
    REQUIRE( routed.active_outing.is_active() );
    CHECK( routed.active_outing.selected_watch_kind != bandit_live_world::structural_watch_kind::none );
    CHECK( routed.active_outing.selected_watch_omt == blind_pos );
    CHECK( routed.active_outing.selected_watch_route_cost >= 0 );
    CHECK( routed.active_outing.selected_watch_route_cost <= 18 );
    CHECK( routed.active_outing.target_footprint.size() == 1 );
    CHECK( routed.active_outing.target_footprint.front() == target );
    CHECK( routed.active_outing.shared_route.front() == routed.anchor );
    const auto selected_watch_route_iter = std::find( routed.active_outing.shared_route.begin(),
                                           routed.active_outing.shared_route.end(), routed.active_outing.selected_watch_omt );
    REQUIRE( selected_watch_route_iter != routed.active_outing.shared_route.end() );
    CHECK( std::count( routed.active_outing.shared_route.begin(),
                       routed.active_outing.shared_route.end(),
                       routed.active_outing.selected_watch_omt ) == 1 );
    CHECK( bandit_live_world::structural_watch_shared_route_is_canonical(
               routed.active_outing.shared_route, routed.anchor,
               routed.active_outing.selected_watch_omt, routed.active_outing.target_footprint ) );
    CHECK( std::find( routed.active_outing.shared_route.begin(),
                      routed.active_outing.shared_route.end(), target ) ==
           routed.active_outing.shared_route.end() );

    const int dispatched_generation = routed.active_outing.generation;
    const std::string dispatched_activity_id = routed.active_outing.activity_id;
    const std::string dispatched_report_key = routed.active_outing.report_application_key;
    REQUIRE( dispatched_generation > 0 );
    REQUIRE_FALSE( dispatched_activity_id.empty() );
    REQUIRE_FALSE( dispatched_report_key.empty() );

    bandit_live_world::site_record &mutable_site = world.sites.front();
    mutable_site.active_outing.waypoint_index = static_cast<int>( std::distance(
                mutable_site.active_outing.shared_route.cbegin(), selected_watch_route_iter ) );
    CHECK( mutable_site.active_outing.shared_route[static_cast<std::size_t>(
                mutable_site.active_outing.waypoint_index )] == mutable_site.active_outing.selected_watch_omt );
    mutable_site.active_outing.phase = bandit_live_world::scout_phase::observing;
    mutable_site.active_outing.last_advanced_minutes = 1000;
    REQUIRE( mutable_site.active_outing.member_ids.size() == 2 );

    clear_avatar();
    clear_map();
    clear_creatures();
    const bandit_live_world::world_state saved_owner =
        overmap_buffer.global_state.bandit_live_world;
    const time_point saved_turn = calendar::turn;
    std::vector<character_id> generated_ids;
    on_out_of_scope restore_owner( [&saved_owner, &generated_ids, saved_turn]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
        clear_creatures();
        overmap_buffer.global_state.bandit_live_world = saved_owner;
        calendar::turn = saved_turn;
    } );
    const tripoint_abs_omt production_route_edge =
        mutable_site.active_outing.shared_route[static_cast<std::size_t>(
                    mutable_site.active_outing.waypoint_index )];
    g->place_player_overmap( production_route_edge );
    const tripoint_abs_ms player_position =
        project_to<coords::ms>( production_route_edge ) + point( SEEX, SEEY );
    REQUIRE( get_map().inbounds( player_position ) );
    get_avatar().setpos( player_position, false );
    wipe_map_terrain();
    for( const character_id old_id : mutable_site.active_outing.member_ids ) {
        shared_ptr_fast<npc> member = make_shared_fast<npc>();
        member->normalize();
        member->load_npc_template( npc_template_test_talker );
        member->spawn_at_precise( mutable_site.find_member( old_id )->home_spawn_tile );
        overmap_buffer.insert_npc( member );
        generated_ids.push_back( member->getID() );
        mutable_site.find_member( old_id )->npc_id = member->getID();
    }
    mutable_site.active_outing.member_ids = generated_ids;
    mutable_site.active_outing.leader_id = generated_ids.front();
    mutable_site.active_outing.owner = bandit_live_world::simulation_owner::abstract;
    overmap_buffer.global_state.bandit_live_world = std::move( world );
    bandit_live_world::site_record &live_site =
        overmap_buffer.global_state.bandit_live_world.sites.front();
    const int applied_return_before = live_site.applied_return_generation;
    const int applied_report_before = live_site.applied_report_generation;

    REQUIRE( materialize_live_bandit_structural_handoffs_for_test() );
    const int local_epoch_before = live_site.active_outing.handoff_epoch;
    CHECK( live_site.active_outing.owner == bandit_live_world::simulation_owner::local );
    REQUIRE( live_site.active_outing.local_handoff.members.size() == generated_ids.size() );
    for( std::size_t index = 0; index < generated_ids.size(); ++index ) {
        const auto &snapshot = live_site.active_outing.local_handoff.members[index];
        CHECK( snapshot.npc_id == generated_ids[index] );
        CHECK( project_to<coords::omt>( snapshot.entry_position ) ==
               production_route_edge );
        CHECK( project_to<coords::omt>( snapshot.staging_position ) ==
               production_route_edge );
        CHECK( snapshot.entry_position != snapshot.staging_position );
        REQUIRE( overmap_buffer.find_npc( generated_ids[index] ) );
        CHECK( overmap_buffer.find_npc( generated_ids[index] )->is_active() );
    }
    const auto report_staging_bodies = [&]( const char *stage ) {
        std::cout << "batch_blind_staging stage=" << stage << " seed=" <<
                  Catch::getCurrentContext().getConfig()->rngSeed() << " turn=" <<
                  to_turn<int>( calendar::turn ) << " owner=" <<
                  bandit_live_world::to_string( live_site.active_outing.owner ) <<
                  " epoch=" << live_site.active_outing.handoff_epoch << '\n';
        for( const auto id : generated_ids ) {
            const auto member = overmap_buffer.find_npc( id );
            const auto snapshot = std::find_if( live_site.active_outing.local_handoff.members.begin(),
                                                live_site.active_outing.local_handoff.members.end(),
            [id]( const auto & entry ) {
                return entry.npc_id == id;
            } );
            std::cout << "batch_blind_body id=" << id.get_value() << " present=" << bool( member );
            if( member ) {
                const auto &lease = member->get_bandit_live_world_projection_lease();
                std::cout << " pos=" << member->pos_abs().to_string() << " active=" << member->is_active()
                          << " dead=" << member->is_dead() << " moves=" << member->get_moves()
                          << " clock=" << to_turn<int>( member->get_last_updated() )
                          << " sleeping=" << member->in_sleep_state() << " incapable=" << member->duty_incapacitated()
                          << " goal=" << member->goal.to_string() << " path=" << member->path.size()
                          << " omt_path=" << member->omt_path.size()
                          << " attitude=" << static_cast<int>( member->get_attitude() )
                          << " alarm=" << member->faction_alarm.has_value()
                          << " target=" << ( member->current_target() != nullptr )
                          << " danger=" << member->get_ai_danger() << " lease=" << lease.present
                          << ':' << lease.generation << ':' << lease.handoff_epoch;
            }
            if( snapshot != live_site.active_outing.local_handoff.members.end() ) {
                std::cout << " staging=" << snapshot->staging_position.to_string();
            }
            std::cout << '\n';
        }
    };
    report_staging_bodies( "before" );
    std::map<std::string, bandit_live_world_probe::transition_event> motor_first_guards;
    std::uint64_t motor_probe_dropped = 0;
    bool motor_summary_full = false;
    const std::size_t movement_stop_bound = get_map().points_on_zlevel(
            production_route_edge.z() ).size();
    std::size_t movement_steps = 0;
    bool pair_reached_staging = false;
    while( movement_steps < movement_stop_bound && !pair_reached_staging ) {
        {
            // A fresh existing probe keeps the first refusal observable after many native steps.
            // Only the first instance of each actor/guard is retained, with a fixed output bound.
            bandit_live_world_probe::session motor_probe(
                bandit_live_world_probe::collection_mode::transition_events );
            process_monsters_and_npcs_turn_for_test();
            motor_probe_dropped += motor_probe.result().dropped_transition_events;
            for( const auto &event : motor_probe.result().transition_events ) {
                if( event.transition != "scout_ingress_motor" || event.actor_ids.empty() ) {
                    continue;
                }
                const auto actor = character_id( static_cast<int>( event.actor_ids.front() ) );
                if( std::find( generated_ids.begin(), generated_ids.end(), actor ) == generated_ids.end() ) {
                    continue;
                }
                const std::string key = std::to_string( event.actor_ids.front() ) + ':' + event.outcome;
                if( motor_first_guards.count( key ) == 0 ) {
                    if( motor_first_guards.size() < 16 ) {
                        motor_first_guards.emplace( key, event );
                    } else {
                        motor_summary_full = true;
                    }
                }
            }
        }
        pair_reached_staging = std::all_of( generated_ids.begin(), generated_ids.end(),
        [&live_site]( const character_id id ) {
            const shared_ptr_fast<npc> member = overmap_buffer.find_npc( id );
            const auto snapshot = std::find_if(
                                      live_site.active_outing.local_handoff.members.begin(),
                                      live_site.active_outing.local_handoff.members.end(),
            [id]( const bandit_live_world::local_handoff_member_snapshot & candidate ) {
                return candidate.npc_id == id;
            } );
            return member && snapshot != live_site.active_outing.local_handoff.members.end() &&
                   member->pos_abs() == snapshot->staging_position;
        } );
        movement_steps++;
    }
    report_staging_bodies( "after" );
    for( const auto &entry : motor_first_guards ) {
        const auto &event = entry.second;
        std::cout << "batch_blind_motor actor=" << event.actor_ids.front() << " turn=" << event.turn
                  << " guard=" << event.outcome << " " << event.reason << '\n';
    }
    std::cout << "batch_blind_staging steps=" << movement_steps << " bound=" << movement_stop_bound
              << " probe_dropped=" << motor_probe_dropped << " summary_full=" << motor_summary_full << '\n';
    REQUIRE( pair_reached_staging );
    process_monsters_and_npcs_turn_for_test();
    for( const character_id id : generated_ids ) {
        REQUIRE( overmap_buffer.find_npc( id ) );
        CHECK( overmap_buffer.find_npc( id )->is_active() );
    }

    g->place_player_overmap( live_site.anchor + point( 8, 8 ) );
    clear_map();
    clear_creatures();
    CHECK_FALSE( get_map().inbounds( project_to<coords::ms>( live_site.anchor ) +
                                     point( SEEX, SEEY ) ) );
    std::ostringstream unload_inputs;
    const auto capture_unload_inputs = [&]( const char *stage ) {
        const auto &unloading = live_site.active_outing;
        unload_inputs << stage << " minute=" << to_minutes<int>( calendar::turn -
                      calendar::start_of_cataclysm )
                      << " owner=" << bandit_live_world::to_string( unloading.owner )
                      << " phase=" << bandit_live_world::to_string( unloading.phase )
                      << " epoch=" << unloading.handoff_epoch << " advanced=" << unloading.last_advanced_minutes
                      << " committed=" << unloading.local_handoff.committed_minutes
                      << " cursor=" << static_cast<bool>( bandit_live_world::current_external_simulation_cursor(
                                  live_site ) )
                      << " assembled=" << unloading.local_handoff.cohesion_assembled
                      << " abort=" << unloading.local_handoff.cohesion_abort_return
                      << " deadline=" << unloading.local_handoff.cohesion_deadline_minutes
                      << " reroutes=" << unloading.local_handoff.cohesion_reroutes_used
                      << " alternate=" << unloading.alternate_watch_reposition_pending
                      << " route=" << unloading.local_handoff.route_position.to_string()
                      << " watch=" << unloading.selected_watch_omt.to_string()
                      << " alternate_omt=" << unloading.alternate_watch_omt.to_string() << '\n';
        for( const character_id id : generated_ids ) {
            const auto member = overmap_buffer.find_npc( id );
            unload_inputs << "actor=" << id.get_value() << " found=" << static_cast<bool>( member );
            if( member ) {
                const auto &lease = member->get_bandit_live_world_projection_lease();
                unload_inputs << " active=" << member->is_active() << " dead=" << member->is_dead()
                              << " inbounds=" << get_map().inbounds( member->pos_abs() )
                              << " pos=" << member->pos_abs().to_string()
                              << " body_min=" << to_minutes<int>( member->get_last_updated() - calendar::start_of_cataclysm )
                              << " moves=" << member->get_moves()
                              << " mission=" << static_cast<int>( member->mission )
                              << " goal=" << member->goal.to_string()
                              << " omt_path=" << member->omt_path.size()
                              << " local_path=" << member->path.size()
                              << " lease=" << lease.present << ':' << lease.owner << ':' << lease.generation
                              << ':' << lease.handoff_epoch << ':' << lease.last_advanced_minutes;
            }
            unload_inputs << '\n';
        }
    };
    capture_unload_inputs( "before" );
    const auto interruption_before_unload = live_site.active_outing.assessment.interruption;
    const std::size_t unload_event_start = optical_probe.result().transition_events.size();
    bool dematerialized = dematerialize_live_bandit_structural_handoffs_for_test();
    std::optional<int> reposition_deadline;
    bool serviced_alternate_arrival = false;
    while( !dematerialized && live_site.active_outing.alternate_watch_reposition_pending ) {
        // The ordinary inactive owner must move the real pair to a selected
        // alternate before its transfer adapter can accept their arrival.
        calendar::turn += 5_minutes;
        process_overmap_npc_move_for_test();
        dematerialized = live_site.active_outing.owner == bandit_live_world::simulation_owner::abstract &&
                         live_site.active_outing.handoff_epoch == local_epoch_before + 1;
        if( dematerialized ) {
            break;
        }
        const int deadline = live_site.active_outing.local_handoff.cohesion_deadline_minutes;
        if( !reposition_deadline && deadline >= 0 ) {
            reposition_deadline = deadline;
        }
        // Cohesion runs before generic overmap travel. An actual arrival in
        // this pass therefore gets its next ordinary cohesion opportunity before
        // requiring a published rendezvous bound. A refusal is not retried forever.
        if( !reposition_deadline ) {
            const bool at_alternate = std::all_of( generated_ids.begin(), generated_ids.end(),
            [&live_site]( const character_id id ) {
                const auto member = overmap_buffer.find_npc( id );
                return member && !member->is_dead() &&
                       member->pos_abs_omt() == live_site.active_outing.alternate_watch_omt;
            } );
            if( at_alternate && !serviced_alternate_arrival ) {
                serviced_alternate_arrival = true;
                continue;
            }
            break;
        }
        // Keep the first actual deadline, without extending it on later passes.
        if( to_minutes<int>( calendar::turn - calendar::start_of_cataclysm ) >= *reposition_deadline ) {
            break;
        }
    }
    if( !dematerialized &&
        live_site.active_outing.phase == bandit_live_world::scout_phase::returning_home ) {
        // A real bounded alternate-route abort can leave Local custody owning
        // the first homeward reunion. Give that existing owner its ordinary
        // cadence, bounded by the persisted return allocation, before requiring
        // an Abstract transfer. Do not manufacture a coherent pose or receipt.
        const int homeward_bound = live_site.active_outing.expected_return_minutes + 60;
        CAPTURE( homeward_bound );
        while( !dematerialized && live_site.active_outing.is_active() &&
               live_site.active_outing.owner == bandit_live_world::simulation_owner::local &&
               to_minutes<int>( calendar::turn - calendar::start_of_cataclysm ) <= homeward_bound ) {
            REQUIRE( bandit_live_world::current_external_simulation_cursor( live_site ) );
            calendar::turn += 5_minutes;
            process_overmap_npc_move_for_test();
            dematerialized = live_site.active_outing.owner == bandit_live_world::simulation_owner::abstract &&
                             live_site.active_outing.handoff_epoch == local_epoch_before + 1;
        }
    }
    capture_unload_inputs( "after" );
    std::ostringstream unload_trace;
    const auto &unload_snapshot = optical_probe.result();
    for( std::size_t index = unload_event_start; index < unload_snapshot.transition_events.size();
         ++index ) {
        const auto &event = unload_snapshot.transition_events[index];
        if( event.transition == "scout_homeward_dematerialization" ||
            event.transition == "alternate_watch_cohesion" ) {
            unload_trace << event.site_id << " generation=" << event.generation << " epoch=" <<
                         event.handoff_epoch
                         << " phase=" << event.new_phase << " outcome=" << event.outcome
                         << " reason=" << event.reason << '\n';
        }
    }
    CAPTURE( unload_inputs.str(), unload_trace.str(), unload_snapshot.dropped_transition_events );
    REQUIRE( dematerialized );
    CHECK( live_site.active_outing.owner == bandit_live_world::simulation_owner::abstract );
    CHECK( live_site.active_outing.local_handoff.is_abstract_resume() );
    CHECK( live_site.active_outing.local_handoff.members.size() == generated_ids.size() );
    for( const character_id id : generated_ids ) {
        CHECK( overmap_buffer.find_npc( id ) );
        CHECK_FALSE( overmap_buffer.find_npc( id )->is_active() );
    }
    CHECK( live_site.active_outing.member_ids == generated_ids );
    CHECK( live_site.active_outing.handoff_epoch == local_epoch_before + 1 );
    CHECK( live_site.applied_return_generation == applied_return_before );
    CHECK( live_site.applied_report_generation == applied_report_before );
    CHECK_FALSE( materialize_live_bandit_structural_handoffs_for_test() );

    // Keep the pair under the abstract owner long enough for the ordinary structural
    // cadence to consume the observation and report boundary.  Re-materializing immediately
    // would leave a resumed local pair in observing, where the local motor is correctly not
    // allowed to manufacture return receipts.
    const auto advance_abstract_structural_cadence = [&]() {
        const int current_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
        const int next_structural_cadence = current_minutes +
                                            ( 60 - current_minutes % 60 );
        calendar::turn += ( next_structural_cadence - current_minutes ) * 1_minutes;
        process_overmap_npc_move_for_test();
    };
    if( live_site.active_outing.phase == bandit_live_world::scout_phase::observing ) {
        while( live_site.active_outing.phase == bandit_live_world::scout_phase::observing ) {
            advance_abstract_structural_cadence();
        }
        REQUIRE( live_site.active_outing.owner == bandit_live_world::simulation_owner::abstract );
        REQUIRE( live_site.active_outing.phase == bandit_live_world::scout_phase::returning_report );
        CHECK( live_site.active_outing.member_ids == generated_ids );
        CHECK( live_site.active_outing.local_handoff.is_abstract_resume() );
        while( live_site.active_outing.phase == bandit_live_world::scout_phase::returning_report ) {
            advance_abstract_structural_cadence();
        }
    } else {
        // Native placement can leave the pair unable to reach a coherent
        // alternate. The bounded route-refusal policy must then return the same
        // party honestly, rather than inventing assembly or observation time.
        REQUIRE( live_site.active_outing.phase == bandit_live_world::scout_phase::returning_home );
        REQUIRE( live_site.active_outing.local_handoff.cohesion_abort_return );
        REQUIRE( live_site.active_outing.local_handoff.cohesion_reroutes_used > 0 );
        REQUIRE_FALSE( live_site.active_outing.alternate_watch_reposition_pending );
        REQUIRE( live_site.active_outing.assessment.interruption );
        CHECK( live_site.active_outing.assessment.interruption->cause ==
               ( interruption_before_unload ? interruption_before_unload->cause :
                 "pair cohesion could not safely complete its route" ) );
        CHECK_FALSE( live_site.active_outing.assessment.readiness_latched );
        CHECK( live_site.applied_report_generation == applied_report_before );
        CHECK( live_site.applied_return_generation == applied_return_before );
    }
    REQUIRE( live_site.active_outing.owner == bandit_live_world::simulation_owner::abstract );
    REQUIRE( live_site.active_outing.phase == bandit_live_world::scout_phase::returning_home );
    CHECK( live_site.active_outing.member_ids == generated_ids );
    CHECK( live_site.active_outing.local_handoff.is_abstract_resume() );

    const int persisted_resume_floor = std::max(
                                           live_site.active_outing.last_advanced_minutes,
                                           live_site.active_outing.local_handoff.committed_minutes );
    const int current_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    CAPTURE( persisted_resume_floor, current_minutes,
             live_site.active_outing.last_advanced_minutes,
             live_site.active_outing.local_handoff.committed_minutes );
    REQUIRE( persisted_resume_floor >= current_minutes );
    g->place_player_overmap( live_site.active_outing.local_handoff.route_position );
    CHECK( overmap_buffer.find_npc( generated_ids.front() ) );
    CHECK( overmap_buffer.find_npc( generated_ids.back() ) );
    calendar::turn += ( persisted_resume_floor - current_minutes + 1 ) * 1_minutes;
    REQUIRE( to_minutes<int>( calendar::turn - calendar::start_of_cataclysm ) >
             persisted_resume_floor );
    REQUIRE( materialize_live_bandit_structural_handoffs_for_test() );
    REQUIRE( live_site.active_outing.owner == bandit_live_world::simulation_owner::local );
    CHECK( live_site.active_outing.local_handoff.is_active() );
    CHECK( live_site.active_outing.local_handoff.committed_minutes >= persisted_resume_floor );

    const std::map<character_id, tripoint_abs_ms> positions_before_generic_travel = [&]() {
        std::map<character_id, tripoint_abs_ms> result;
        for( const character_id id : generated_ids ) {
            const shared_ptr_fast<npc> member = overmap_buffer.find_npc( id );
            REQUIRE( member );
            result.emplace( id, member->pos_abs() );
        }
        return result;
    }
    ();
    process_overmap_npc_move_for_test();
    CHECK( live_site.active_outing.owner == bandit_live_world::simulation_owner::local );
    for( const auto &entry : positions_before_generic_travel ) {
        const shared_ptr_fast<npc> member = overmap_buffer.find_npc( entry.first );
        REQUIRE( member );
        CHECK( member->is_active() );
        CHECK( member->pos_abs() == entry.second );
    }

    // The ordinary turn hook must roll back the whole candidate when its second
    // identity-bound receipt is already present.  Both physical members remain
    // active and at camp; only the candidate-side duplicate makes the second
    // receipt reject after the first one has succeeded on the candidate copy.
    REQUIRE( live_site.active_outing.member_return_receipts.empty() );
    const character_id duplicate_id = generated_ids.back();
    const auto owner_before_duplicate_receipt = live_site.active_outing.owner;
    const auto cursor_before_duplicate_receipt = live_site.active_outing.local_handoff;
    for( const character_id id : generated_ids ) {
        const shared_ptr_fast<npc> member = overmap_buffer.find_npc( id );
        REQUIRE( member );
        member->setpos( project_to<coords::ms>( live_site.anchor ), false );
        member->set_moves( 0 );
    }
    live_site.active_outing.member_return_receipts.push_back( {
        duplicate_id, bandit_pursuit_handoff::make_operation_component_key(
            live_site.active_outing.activity_id, live_site.active_outing.generation,
            "return", std::to_string( duplicate_id.get_value() ) ),
        to_minutes<int>( calendar::turn - calendar::start_of_cataclysm )
    } );
    const std::size_t seeded_receipt_count = live_site.active_outing.member_return_receipts.size();
    process_overmap_npc_move_for_test();
    CHECK( live_site.active_outing.owner == owner_before_duplicate_receipt );
    CHECK( live_site.active_outing.member_return_receipts.size() == seeded_receipt_count );
    CHECK( live_site.active_outing.resolved_member_ids.empty() );
    CHECK( live_site.active_outing.local_handoff.route_position ==
           cursor_before_duplicate_receipt.route_position );
    for( const character_id id : generated_ids ) {
        const shared_ptr_fast<npc> member = overmap_buffer.find_npc( id );
        REQUIRE( member );
        CHECK( member->is_active() );
        CHECK( member->pos_abs_omt() == live_site.anchor );
    }
    live_site.active_outing.member_return_receipts.clear();
    for( const auto &entry : positions_before_generic_travel ) {
        const shared_ptr_fast<npc> member = overmap_buffer.find_npc( entry.first );
        REQUIRE( member );
        member->setpos( entry.second, false );
    }

    // The physical-arrival recorder is one transaction for the exact pair.  An invalid
    // unresolved member must prevent even the partner already at the camp OMT from being
    // unloaded or receiving a receipt; the ordinary turn hook must leave ownership and the
    // receipt-specific state untouched.
    const bandit_live_world::simulation_owner owner_before_invalid_arrival =
        live_site.active_outing.owner;
    const character_id invalid_id = generated_ids.front();
    const character_id camp_id = generated_ids.back();
    REQUIRE( overmap_buffer.find_npc( invalid_id ) );
    REQUIRE( overmap_buffer.find_npc( camp_id ) );
    const tripoint_abs_omt invalid_arrival_omt = live_site.anchor + point( 1, 0 );
    REQUIRE( invalid_arrival_omt != live_site.anchor );
    const int invalid_moves_before = overmap_buffer.find_npc( invalid_id )->get_moves();
    const int camp_moves_before = overmap_buffer.find_npc( camp_id )->get_moves();
    overmap_buffer.find_npc( invalid_id )->setpos( project_to<coords::ms>( invalid_arrival_omt ),
            false );
    overmap_buffer.find_npc( camp_id )->setpos( project_to<coords::ms>( live_site.anchor ), false );
    overmap_buffer.find_npc( invalid_id )->set_moves( 0 );
    overmap_buffer.find_npc( camp_id )->set_moves( 0 );
    process_monsters_and_npcs_turn_for_test();
    CHECK( live_site.active_outing.owner == owner_before_invalid_arrival );
    CHECK( live_site.active_outing.member_return_receipts.empty() );
    CHECK( live_site.active_outing.resolved_member_ids.empty() );
    REQUIRE( overmap_buffer.find_npc( invalid_id ) );
    CHECK( overmap_buffer.find_npc( invalid_id )->is_active() );
    CHECK( overmap_buffer.find_npc( invalid_id )->pos_abs_omt() != live_site.anchor );
    CHECK( overmap_buffer.find_npc( camp_id )->is_active() );
    overmap_buffer.find_npc( invalid_id )->setpos( positions_before_generic_travel.at( invalid_id ),
            false );
    overmap_buffer.find_npc( camp_id )->setpos( positions_before_generic_travel.at( camp_id ), false );
    overmap_buffer.find_npc( invalid_id )->set_moves( invalid_moves_before );
    overmap_buffer.find_npc( camp_id )->set_moves( camp_moves_before );

    const std::size_t homeward_turn_bound = get_map().points_on_zlevel(
            live_site.active_outing.local_handoff.route_position.z() ).size() *
                                            live_site.active_outing.shared_route.size();
    std::size_t homeward_turns = 0;
    while( live_site.active_outing.owner == bandit_live_world::simulation_owner::local &&
           homeward_turns < homeward_turn_bound ) {
        process_monsters_and_npcs_turn_for_test();
        homeward_turns++;
    }
    CAPTURE( homeward_turns, homeward_turn_bound,
             live_site.active_outing.member_return_receipts.size(),
             live_site.active_outing.local_handoff.route_position,
             live_site.active_outing.phase );
    REQUIRE( live_site.active_outing.owner == bandit_live_world::simulation_owner::abstract );
    REQUIRE( live_site.active_outing.member_return_receipts.size() == generated_ids.size() );
    CHECK( live_site.active_outing.resolved_member_ids == generated_ids );
    for( const character_id id : generated_ids ) {
        const auto receipt = std::find_if(
                                 live_site.active_outing.member_return_receipts.begin(),
                                 live_site.active_outing.member_return_receipts.end(),
        [id]( const bandit_live_world::structural_member_return_receipt & candidate ) {
            return candidate.member_id == id;
        } );
        REQUIRE( receipt != live_site.active_outing.member_return_receipts.end() );
        const shared_ptr_fast<npc> unloaded_member = overmap_buffer.find_npc( id );
        REQUIRE( unloaded_member );
        CHECK_FALSE( unloaded_member->is_active() );
        CHECK( unloaded_member->pos_abs_omt() == live_site.anchor );
    }

    const int report_revision_before = live_site.current_scout_report.revision;
    const int current_minutes_before_report = to_minutes<int>(
                calendar::turn - calendar::start_of_cataclysm );
    const int expected_return = live_site.active_outing.expected_return_minutes;
    REQUIRE( expected_return >= 0 );
    REQUIRE( expected_return < live_site.active_outing.missing_deadline_minutes );
    const int settlement_bound = std::max( current_minutes_before_report, expected_return ) + 60;
    // Physical receipts do not bypass the ordinary persisted return deadline.
    // Continue actual due service until that boundary instead of assuming the
    // very first hourly callback must close every generated route.
    while( live_site.active_outing.is_active() &&
           to_minutes<int>( calendar::turn - calendar::start_of_cataclysm ) <= settlement_bound ) {
        advance_abstract_structural_cadence();
    }
    CAPTURE( expected_return, settlement_bound );
    // Completing the exact physical return and its due service releases the
    // outing. Its durable report remains bound to the dispatched identity.
    const auto &report = live_site.current_scout_report;
    REQUIRE( report.is_present() );
    CHECK_FALSE( live_site.active_outing.is_active() );
    CHECK( report.source_generation == dispatched_generation );
    CHECK( report.source_activity_id == dispatched_activity_id );
    CHECK( report.application_key == dispatched_report_key );
    CHECK( report.revision == report_revision_before + 1 );
    CHECK( report.carrier_ids == generated_ids );
    CHECK_FALSE( report.provisional );
    CHECK( live_site.applied_report_generation == dispatched_generation );
    CHECK( live_site.applied_return_generation == dispatched_generation );

    // This natural terrain-only fixture has no completed sensing assessment or
    // capable named home reserve for a response. A delivered report does not
    // authorize an attack; the decision owner must retain the exact pending report.
    const auto effective_report = bandit_live_world::evaluate_scout_report_at(
                                      report, to_minutes<int>( calendar::turn - calendar::start_of_cataclysm ) );
    CHECK( effective_report.valid );
    CHECK_FALSE( effective_report.assessment_ready );
    CHECK( live_site.camp_decision.state ==
           bandit_live_world::camp_decision_state::report_awaiting_assessment );
    CHECK( live_site.camp_decision.source_report_generation == report.source_generation );
    CHECK( live_site.camp_decision.source_report_revision == report.revision );
    CHECK( live_site.camp_decision.source_report_activity_id == report.source_activity_id );
    CHECK( live_site.camp_decision.source_report_application_key == report.application_key );
    CHECK_FALSE( live_site.active_hostile_operation.is_active() );
    CHECK( std::count_if( live_site.acted_reports.begin(), live_site.acted_reports.end(),
    [&report]( const bandit_live_world::acted_report_summary & acted ) {
        return acted.source_generation == report.source_generation &&
               acted.report_revision == report.revision &&
               acted.acted_minutes == report.delivered_minutes &&
               acted.target_id == report.target_id && acted.target_omt == report.target_omt;
    } ) == 1 );

    const int delivered_revision = report.revision;
    const int delivered_minutes = report.delivered_minutes;
    const std::size_t accepted_report_count = live_site.acted_reports.size();
    process_overmap_npc_move_for_test();
    CHECK( live_site.current_scout_report.revision == delivered_revision );
    CHECK( live_site.current_scout_report.delivered_minutes == delivered_minutes );
    CHECK( live_site.current_scout_report.source_generation == dispatched_generation );
    CHECK( live_site.current_scout_report.application_key == dispatched_report_key );
    CHECK( live_site.applied_return_generation == dispatched_generation );
    CHECK( live_site.acted_reports.size() == accepted_report_count );
    CHECK_FALSE( live_site.active_hostile_operation.is_active() );
}

TEST_CASE( "frontier scouts use a walking waypoint around deep water",
           "[bandit_live_world][structural_bounty][frontier][river_detour]" )
{
    using namespace bandit_live_world;
    enum class route_case { detour, old_flooded, casualty, bridge };
    const auto scenario = GENERATE( route_case::detour, route_case::old_flooded,
                                    route_case::casualty, route_case::bridge );
    const bool bridge = scenario == route_case::bridge;
    const bool casualty = scenario == route_case::casualty;
    const bool flooded = scenario == route_case::old_flooded || casualty;
    world_state world;
    const tripoint_abs_omt anchor = get_player_character().pos_abs_omt() + tripoint( 20, 20, 0 );
    const tripoint_abs_ms home = project_to<coords::ms>( anchor );
    for( int i = 0; i < 3; ++i ) {
        REQUIRE( claim_tracked_spawn( world, "bandit", character_id( 87010 + i ),
                                     home + point( i, 0 ), std::string( "bandit_camp" ), std::nullopt,
        [anchor]( const tripoint_abs_omt & omt ) {
            return omt == anchor ? std::optional<std::string>( "bandit_camp" ) : std::nullopt;
        } ) );
    }
    site_record &site = world.sites.front();
    site.supply_units = 0;
    site.supply_last_update_minutes = 100;
    site.routine_unmet_need_since_minutes = 0;
    auto plan = plan_frontier_outing( site, 100 );
    REQUIRE( plan.valid );
    REQUIRE( plan.shared_route.size() == 4 );
    const tripoint_abs_omt flooded_approach = plan.shared_route[1];
    const tripoint_abs_omt target = plan.target_omt;
    const tripoint_abs_omt far_bank = flooded_approach + point::north;
    std::vector<std::pair<tripoint_abs_omt, oter_id>> previous_terrain;
    const auto set_terrain = [&previous_terrain]( const tripoint_abs_omt &omt, const oter_id &terrain ) {
        previous_terrain.emplace_back( omt, overmap_buffer.ter( omt ) );
        overmap_buffer.ter_set( omt, terrain );
    };
    for( int y = target.y() - 2; y <= anchor.y() + 2; ++y ) {
        for( int x = anchor.x() - 3; x <= anchor.x() + 3; ++x ) {
            const tripoint_abs_omt omt( x, y, anchor.z() );
            if( bridge && ( x == anchor.x() - 3 || x == anchor.x() + 3 ||
                            y == target.y() - 2 || y == anchor.y() + 2 ) ) {
                set_terrain( omt, oter_id( "solid_earth" ) );
            } else if( bridge && y == flooded_approach.y() ) {
                set_terrain( omt, oter_id( "river_center" ) );
            } else {
                set_terrain( omt, oter_id( "road_nesw" ) );
            }
        }
    }
    on_out_of_scope restore_terrain( [&previous_terrain]() {
        for( const auto &entry : previous_terrain ) {
            overmap_buffer.ter_set( entry.first, entry.second );
        }
    } );
    overmap_buffer.ter_set( flooded_approach, oter_id( "river_center" ) );
    if( bridge ) {
        const tripoint up( 0, 0, 1 );
        const tripoint_abs_omt near_bank = flooded_approach + point::south;
        for( const auto &bank : { near_bank, far_bank } ) {
            overmap_buffer.ter_set( bank, oter_id( "bridgehead_ground_north" ) );
            set_terrain( bank + up, oter_id( "bridgehead_ramp_north" ) );
        }
        set_terrain( flooded_approach + up, oter_id( "bridge_road_north" ) );
        REQUIRE_FALSE( get_map().inbounds( project_to<coords::ms>( near_bank ) ) );
    }
    int watch_budget = 8;
    const auto read = live_bandit_structural_route_read_for_test( site, plan, watch_budget );
    CAPTURE( read.summary );
    REQUIRE( read.reachable );
    REQUIRE( refine_structural_outing_route( site, 100, read, plan ) );
    CHECK( plan.shared_route[1] != flooded_approach );
    CHECK( plan.shared_route[2] == target );
    CHECK( std::count( plan.preflight_outbound_path.begin(), plan.preflight_outbound_path.end(),
                       plan.shared_route[1] ) == 1 );
    CHECK( std::none_of( plan.preflight_outbound_path.begin(), plan.preflight_outbound_path.end(),
    [flooded_approach]( const tripoint_abs_omt & omt ) {
        return omt == flooded_approach;
    } ) );

    overmap_buffer.ter_set( target, oter_id( "river_center" ) );
    CHECK_FALSE( live_bandit_structural_route_read_for_test( site, plan, watch_budget ).reachable );
    overmap_buffer.ter_set( target, oter_id( "road_nesw" ) );
    REQUIRE( apply_structural_bounty_outing_plan( site, plan, 100 ) );

    if( !flooded ) {
        CHECK( round_trip( world ).sites.front().active_outing.shared_route == plan.shared_route );
    } else {
        site.active_outing.shared_route[1] = flooded_approach;
        site.active_outing.actor_route_waypoint = casualty ? -1 : 0;
    }

    const time_point old_turn = calendar::turn;
    calendar::turn = calendar::start_of_cataclysm + 105_minutes;
    auto &live_world = overmap_buffer.global_state.bandit_live_world;
    world_state previous_world = std::move( live_world );
    live_world = round_trip( world );
    std::vector<character_id> inserted;
    on_out_of_scope restore_world( [&]() {
        for( const character_id id : inserted ) {
            const auto body = overmap_buffer.remove_npc( id );
            if( body && body->get_faction() ) {
                body->get_faction()->remove_member( id );
            }
        }
        live_world = std::move( previous_world );
        calendar::turn = old_turn;
    } );
    site_record &live_site = live_world.sites.front();
    const auto member_ids = live_site.active_outing.member_ids;
    for( const character_id id : member_ids ) {
        REQUIRE_FALSE( overmap_buffer.find_npc( id ) );
        auto member = make_shared_fast<npc>();
        member->normalize();
        member->load_npc_template( npc_template_test_talker );
        member->setID( id, true );
        member->spawn_at_precise( live_site.find_member( id )->home_spawn_tile );
        if( casualty && id == member_ids.front() ) {
            member->spawn_at_precise( project_to<coords::ms>( target ) );
            member->set_part_hp_cur( bodypart_id( "torso" ), 0 );
            REQUIRE( member->is_dead() );
        }
        overmap_buffer.insert_npc( member );
        inserted.push_back( id );
    }

    prepare_live_bandit_abstract_scout_travel_for_test();
    if( casualty ) {
        REQUIRE( live_site.active_outing.is_active() );
        CHECK( live_site.active_outing.casualty_ids == std::vector<character_id>{ member_ids.front() } );
        CHECK( live_site.find_member( member_ids.front() )->state == member_state::dead );
        CHECK( live_site.find_member( member_ids.back() )->state == member_state::outbound );
        CHECK( live_site.intelligence_map.find_lead( plan.lead_id )->status == camp_lead_status::active );
        return;
    }
    CHECK( live_site.active_outing.is_active() == !flooded );
    for( const character_id id : member_ids ) {
        const auto member = overmap_buffer.find_npc( id );
        REQUIRE( member );
        if( flooded ) {
            CHECK( member->pos_abs_omt() == anchor );
            CHECK( live_site.find_member( id )->state == member_state::at_home );
        } else {
            CHECK( member->goal == plan.shared_route[1] );
            CHECK_FALSE( member->omt_path.empty() );
        }
    }
    if( flooded ) {
        CHECK( live_site.can_start_radio_dispatch() );
        CHECK_FALSE( live_site.current_scout_report.is_present() );
    }
    if( bridge ) {
        std::set<character_id> seen_on_bridge;
        bool crossed = false;
        for( int step = 0; step < 72 && !crossed; ++step ) {
            calendar::turn += 5_minutes;
            process_overmap_npc_move_for_test();
            crossed = true;
            for( const character_id id : member_ids ) {
                const auto member = overmap_buffer.find_npc( id );
                REQUIRE( member );
                const tripoint_abs_omt pos = member->pos_abs_omt();
                if( pos.z() == 1 ) {
                    seen_on_bridge.insert( id );
                }
                crossed &= pos.z() == 0 && pos.y() <= far_bank.y();
            }
        }
        CHECK( seen_on_bridge.size() == member_ids.size() );
        CHECK( crossed );
    }
}

TEST_CASE( "NPC overmap waypoints cross a loaded road ramp",
           "[bandit][pathfinding][bridge_waypoint]" )
{
    const int lower_z = GENERATE( -1, 0 );
    const int upper_z = lower_z + 1;
    const bool ascending = GENERATE( false, true );
    const int departure_z = ascending ? lower_z : upper_z;
    const int arrival_z = ascending ? upper_z : lower_z;
    CAPTURE( departure_z, arrival_z );
    small_fake_map bridge( ter_str_id( "t_pavement" ) );
    map &here = *bridge.cast_to_map();
    swap_map active_bridge( here );
    // Match the east bridgehead's ground ramp and the open air east of its deck.
    for( int y = 0; y < SEEY * 2; ++y ) {
        here.ter_set( tripoint_bub_ms( 9, y, lower_z ), ter_id( "t_ramp_up_high" ) );
        here.ter_set( tripoint_bub_ms( 10, y, lower_z ), ter_id( "t_ramp_up_low" ) );
        here.ter_set( tripoint_bub_ms( 9, y, upper_z ), ter_id( "t_ramp_down_high" ) );
        here.ter_set( tripoint_bub_ms( 10, y, upper_z ), ter_id( "t_ramp_down_low" ) );
        for( int x = 11; x < SEEX * 2; ++x ) {
            here.ter_set( tripoint_bub_ms( x, y, upper_z ), ter_id( "t_open_air" ) );
        }
    }

    npc scout;
    scout.normalize();
    scout.load_npc_template( npc_template_test_talker );
    const tripoint_bub_ms start( ascending ? 12 : 10, SEEY, departure_z );
    const tripoint_bub_ms center( SEEX, SEEY, arrival_z );
    scout.setpos( here, start, false );
    scout.goal = project_to<coords::omt>( here.get_abs( center ) );
    const tripoint_abs_omt goal = scout.goal;
    REQUIRE( goal.xy() == scout.pos_abs_omt().xy() );
    scout.omt_path = { goal, scout.pos_abs_omt() };
    scout.set_mission( NPC_MISSION_TRAVELLING );

    const auto target = pathfinding_target::radius( center, 2 );
    CHECK_FALSE( target.contains( start ) );
    const auto path = here.route( scout, target );
    REQUIRE_FALSE( path.empty() );
    CHECK( path.back().z() == arrival_z );
    CHECK( target.contains( path.back() ) );

    for( std::size_t i = 0; i < path.size(); ++i ) {
        scout.set_moves( 100 );
        scout.go_to_omt_destination();
    }
    CHECK( scout.pos_abs_omt() == goal );
}

TEST_CASE( "ordinary guards release their post when they become hostile",
           "[npc][radio_meeting]" )
{
    standard_npc guard( "Guard" );
    guard.set_guard_pos( guard.pos_abs() );
    guard.set_mission( NPC_MISSION_GUARD );
    REQUIRE( guard.get_guard_post() );
    REQUIRE( guard.get_ai_guard_pos() );

    guard.set_attitude( NPCATT_KILL );

    CHECK( guard.is_enemy() );
    CHECK_FALSE( guard.is_guarding() );
    CHECK_FALSE( guard.get_guard_post() );
    CHECK_FALSE( guard.get_ai_guard_pos() );
}

TEST_CASE( "radio meeting events age out with the chat log",
           "[radio_meeting][radio_memory]" )
{
    const auto snapshot = []() {
        std::ostringstream data;
        JsonOut json( data );
        radio_memory::serialize( json );
        return data.str();
    };
    const auto original = snapshot();
    on_out_of_scope restore( [&]() {
        radio_memory::clear();
        radio_memory::deserialize( json_loader::from_string( original ) );
    } );
    const radio_contacts::human_contact contact{ radio_contacts::human_role::bandit, {}, "radio-memory-test" };
    const std::string key = radio_memory::key_for( contact, character_id( 957001 ) );
    radio_memory::append( key, true, "See you there." );
    radio_memory::append( key, false, "I'll wait.", 19 );
    const std::string last_spoke = radio_memory::last_spoke( key, 27 );
    REQUIRE_FALSE( last_spoke.empty() );
    const std::string event = "You waited and they didn't show up.";
    radio_memory::append_meeting_event( key, event );

    const auto saved = snapshot();
    radio_memory::clear();
    radio_memory::deserialize( json_loader::from_string( saved ) );
    CHECK( radio_memory::last_spoke( key, 27 ) == last_spoke );
    auto memory = radio_memory::prepare( key );
    REQUIRE( memory.recent.size() == 3 );
    CHECK_FALSE( memory.recent.front().meeting_event );
    CHECK( memory.recent.back().meeting_event );
    CHECK( recent_meeting_events( key ) == std::vector<std::string>{ event } );

    for( int exchange = 0; exchange < 4; ++exchange ) {
        radio_memory::append( key, true, std::string( 500, 'a' ) );
        radio_memory::append( key, false, std::string( 500, 'b' ), 27 );
    }
    memory = radio_memory::prepare( key );
    REQUIRE( memory.compact );
    CHECK_THAT( memory.compact->old_dialogue, Catch::Contains( "Meeting event: " + event ) );
    radio_memory::apply( { *memory.compact, "Earlier calls discussed a meeting." } );
    CHECK( recent_meeting_events( key ).empty() );
}

#if defined(TILES)
// Run alone in a fresh process and user directory. This exercises the
// production hail service directly; it does not exercise turn-loop dispatch
// or a speaker-only crossing.
TEST_CASE_METHOD( camp_roster_review_fixture,
                  "direct radio hail service reveals a shared crossing",
                  "[.][isolated_radio_hail_service]" )
{
    using namespace bandit_live_world;
    restore_radio_fixture_memory restore_memory;
    restore_radio_fixture_zones restore_zones;
    const tripoint_abs_omt camp = place( overmap_special_id( "cannibal_camp" ) );
    const auto region = overmap_buffer.get_existing_om_global( camp );
    REQUIRE( region.om );
    overmap_buffer.clear_mongroups();
    for( int x = -4; x <= 10; ++x ) {
        for( int y = -4; y <= 4; ++y ) {
            const auto tile = region.local + point( x, y );
            if( !region.om->overmap_special_at( tile ) ) {
                region.om->ter_set( tile, oter_id( "field" ) );
            }
        }
    }
    REQUIRE( register_abstract_sites_near( state, camp, 0, existing_special_lookup ).created_sites == 1 );
    const std::string site_id = state.sites.front().site_id;
    const tripoint_abs_omt meeting = camp + point( 6, 0 );
    avatar &player = get_avatar();
    const time_point previous_time = calendar::turn;
    on_out_of_scope restore_time( [&]() { set_time( previous_time ); } );
    const tripoint_abs_ms previous_player_pos = player.pos_abs();
    clear_avatar();
    player.set_dodges_left( 1 );
    player.set_free_dodges_left( 0 );
    player.blocks_left = 1;
    player.set_pos_abs_only( project_to<coords::ms>( meeting ) );
    mission *quest = nullptr;
    on_out_of_scope restore( [&]() {
        player.reset_all_missions();
        player.set_pos_abs_only( previous_player_pos );
        if( quest ) {
            for( const std::string key : { "result", "contact", "separation" } ) {
                get_globals().remove_global_value( "radio_meeting_robbery_" + key + "_" +
                                                    std::to_string( quest->get_id() ) );
            }
            remove_radio_fixture_mission( quest );
        }
    } );
    const auto scan = radio_contacts::scan_nearby( meeting );
    int channel = 0;
    for( std::size_t i = 0; i < scan.humans.size(); ++i ) {
        for( const auto &contact : scan.humans[i] ) {
            if( contact.site_id == site_id ) {
                channel = static_cast<int>( i ) + 1;
            }
        }
    }
    REQUIRE( channel > 0 );
    const radio_contacts::human_contact contact{ radio_contacts::human_role::cannibal, {}, site_id };
    npc *speaker = radio_contacts::find_speaker( contact, meeting, channel );
    REQUIRE( speaker );
    radio_meeting::offer offer;
    offer.landmark = meeting;
    const radio_meeting::acceptance accepted = radio_meeting::accept( player, contact,
            speaker->getID(), channel, offer );
    const auto created_missions = player.get_active_missions();
    if( !created_missions.empty() ) {
        quest = created_missions.front();
    }
    REQUIRE( accepted == radio_meeting::acceptance::agreed );
    REQUIRE( created_missions.size() == 1 );
    REQUIRE( state.sites.front().radio_outing );
    auto &outing = *state.sites.front().radio_outing;
    REQUIRE( outing.members.size() == 3 );
    auto first = overmap_buffer.find_npc( outing.members[1] );
    auto second = overmap_buffer.find_npc( outing.members[2] );
    REQUIRE( first );
    REQUIRE( second );
    for( npc *who : { speaker, first.get(), second.get() } ) {
        who->spawn_at_precise( project_to<coords::ms>( outing.split_tile ) );
    }
    radio_meeting::service_camp_outings();
    site_record *const serviced_site = state.find_site( site_id );
    REQUIRE( serviced_site );
    REQUIRE( serviced_site->radio_outing );
    REQUIRE( serviced_site->radio_outing->split );
    const tripoint_abs_omt origin = serviced_site->radio_outing->split_tile;
    const auto outing_member_ids = serviced_site->radio_outing->members;
    const tripoint_abs_omt destination = origin + point::west;
    map approach;
    map &here = approach;
    swap_map active_approach( here );
    here.load( project_to<coords::sm>( origin ) - point( 6, 5 ), false );
    site_record *const live_site = state.find_site( site_id );
    REQUIRE( live_site );
    REQUIRE( live_site->radio_outing );
    auto &live_outing = *live_site->radio_outing;
    for( const tripoint_bub_ms &tile : here.points_in_rectangle(
             tripoint_bub_ms( 50, 50, 0 ), tripoint_bub_ms( 85, 80, 0 ) ) ) {
        here.ter_set( tile, ter_id( "t_floor" ) );
        here.furn_set( tile, furn_str_id::NULL_ID() );
    }
    for( int y = 50; y <= 80; ++y ) {
        here.ter_set( tripoint_bub_ms( 76, y, 0 ), ter_id( "t_wall" ) );
    }
    player.set_pos_abs_only( here.get_abs( tripoint_bub_ms( 72, 60, 0 ) ) );
    speaker->spawn_at_precise( here.get_abs( tripoint_bub_ms( 73, 60, 0 ) ) );
    first->spawn_at_precise( here.get_abs( tripoint_bub_ms( 79, 58, 0 ) ) );
    second->spawn_at_precise( here.get_abs( tripoint_bub_ms( 80, 62, 0 ) ) );
    std::set<character_id> prior_npcs;
    for( npc &existing : g->all_npcs() ) {
        prior_npcs.insert( existing.getID() );
    }
    g->load_npcs( &here );
    std::vector<character_id> admitted_npcs;
    for( npc &loaded : g->all_npcs() ) {
        if( !prior_npcs.count( loaded.getID() ) ) {
            admitted_npcs.push_back( loaded.getID() );
        }
    }
    on_out_of_scope unload( [&]() {
        player.clear_killer();
        clear_avatar();
        for( const character_id id : outing_member_ids ) {
            g->remove_npc_follower( id );
        }
        for( const character_id id : admitted_npcs ) {
            g->remove_npc( id );
        }
        sounds::reset_sounds();
        sounds::reset_markers();
    } );
    set_time_to_day();
    live_outing.arrival_deadline_turn = to_turn<int>( calendar::turn + 6_hours );
    here.build_map_cache( 0 );
    REQUIRE( speaker->is_active() );
    REQUIRE( first->is_active() );
    REQUIRE( second->is_active() );
    REQUIRE( player.pos_abs_omt() == origin );
    REQUIRE( speaker->pos_abs_omt() == origin );
    REQUIRE_FALSE( player.sees_without_clairvoyance( here, *first ) );
    REQUIRE_FALSE( player.sees_without_clairvoyance( here, *second ) );
    const faction_id original_faction = speaker->get_fac_id();
    REQUIRE( radio_meeting::recruit_bandit_under_cover( player, *speaker ) );
    radio_meeting::note_bandit_conversation_closed( player, *speaker );
    REQUIRE( speaker->is_player_ally() );
    CHECK_FALSE( radio_meeting::bandit_crossed_with_player( player, *speaker ) );
    CHECK( radio_meeting::take_camp_hail( player ) == nullptr );
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "cannibal-crossing-follow-through" );
    semantic_surface_manager_session session( manager );
    bool reveal_expected = false;
    int demands = 0;
    int dialogues = 0;
    bool fight_accepted = false;
    manager.set_receipt_observer( [&]( const semantic_action_receipt &receipt ) {
        INFO( receipt.rejection_reason );
        REQUIRE( receipt.accepted );
        if( receipt.request_id == "cannibal-fight" ) {
            fight_accepted = receipt.action_id == "shakedown.fight";
        }
    } );
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor &frame ) {
        INFO( frame.kind );
        REQUIRE( reveal_expected );
        REQUIRE( ( frame.kind == "shakedown_demand" || frame.kind == "dialogue" ) );
        if( frame.kind == "shakedown_demand" ) {
            ++demands;
            CHECK( frame.payload.at( "opening" ) == "radio_cannibal_ambush" );
            REQUIRE( frame.valid_actions.size() == 1 );
            REQUIRE( frame.valid_actions[0].id == "shakedown.fight" );
            REQUIRE( frame.valid_actions[0].enabled );
            REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                               "cannibal-fight", "shakedown.fight", std::nullopt, {} } ) );
        } else if( frame.kind == "dialogue" ) {
            ++dialogues;
            const auto cancel = std::find_if( frame.valid_actions.begin(), frame.valid_actions.end(),
            []( const semantic_action_descriptor &action ) {
                return action.id == "dialogue.cancel" && action.enabled;
            } );
            REQUIRE( cancel != frame.valid_actions.end() );
            REQUIRE( manager.submit_request( { frame.run_id, frame.surface_id, frame.frame_id,
                                               "cannibal-cancel", cancel->id, std::nullopt, {} } ) );
        }
    } );
    // Enter the central submap while crossing west, so update_map does not
    // recenter the real game's creature tracker on this temporary map.
    const auto map_origin = here.get_abs_sub();
    const std::vector<tripoint_abs_ms> steps = {
        here.get_abs( tripoint_bub_ms( 71, 60, 0 ) ), here.get_abs( tripoint_bub_ms( 70, 60, 0 ) ),
        here.get_abs( tripoint_bub_ms( 69, 60, 0 ) ), here.get_abs( tripoint_bub_ms( 68, 60, 0 ) ),
        here.get_abs( tripoint_bub_ms( 67, 60, 0 ) )
    };
    const itype_id rock( "rock" );
    const item_location held = player.i_add( item( rock ) );
    REQUIRE( held );
    const auto held_uid = held->uid().get_value();
    REQUIRE( player.has_amount( rock, 1 ) );
    npc *collector = nullptr;
    const auto dispatch_crossing = [&]() {
        REQUIRE( player.pos_abs_omt() == destination );
        REQUIRE( speaker->pos_abs_omt() == destination );
        reveal_expected = true;
        radio_meeting::service_camp_hail( player );
        REQUIRE( demands == 1 );
        REQUIRE( fight_accepted );
        collector = speaker;
    };
    speaker->set_moves( 0 );
    player.set_moves( 0 );
    bool player_crossed_first = false;
    for( const tripoint_abs_ms &step : steps ) {
        calendar::turn += 1_turns;
        player.process_turn();
        REQUIRE( player.get_moves() > 0 );
        REQUIRE( g->walk_move( here.get_bub( step ), false, false ) );
        REQUIRE( player.pos_abs() == step );
        REQUIRE( here.get_abs_sub() == map_origin );
        if( !player_crossed_first && player.pos_abs_omt() == destination ) {
            REQUIRE( speaker->pos_abs_omt() == origin );
            player_crossed_first = true;
        }
        const bool shared_position = player.pos_abs_omt() == destination &&
                                     speaker->pos_abs_omt() == destination;
        if( shared_position ) {
            REQUIRE( radio_meeting::bandit_crossed_with_player( player, *speaker ) );
            dispatch_crossing();
            break;
        }
        REQUIRE( radio_meeting::take_camp_hail( player ) == nullptr );
        radio_meeting::service_camp_hail( player );
        speaker->process_turn();
        for( int actions = 0; actions < 10 && speaker->get_moves() > 0; ++actions ) {
            speaker->move();
            if( player.pos_abs_omt() == destination && speaker->pos_abs_omt() == destination ) {
                REQUIRE( radio_meeting::bandit_crossed_with_player( player, *speaker ) );
                dispatch_crossing();
                break; // Observe the first qualifying follower action.
            }
            REQUIRE( radio_meeting::take_camp_hail( player ) == nullptr );
            radio_meeting::service_camp_hail( player );
        }
        if( collector ) {
            break;
        }
    }
    for( int turn = 0; !collector && turn < 20; ++turn ) {
        calendar::turn += 1_turns;
        player.process_turn();
        speaker->process_turn();
        for( int actions = 0; actions < 10 && speaker->get_moves() > 0; ++actions ) {
            speaker->move();
            if( player.pos_abs_omt() == destination && speaker->pos_abs_omt() == destination ) {
                REQUIRE( radio_meeting::bandit_crossed_with_player( player, *speaker ) );
                dispatch_crossing();
                break;
            }
            REQUIRE( radio_meeting::take_camp_hail( player ) == nullptr );
            radio_meeting::service_camp_hail( player );
        }
    }
    REQUIRE( collector == speaker );
    REQUIRE( player_crossed_first );
    REQUIRE( player.pos_abs_omt() == destination );
    REQUIRE( speaker->pos_abs_omt() == destination );
    REQUIRE_FALSE( player.sees_without_clairvoyance( here, *first ) );
    REQUIRE_FALSE( player.sees_without_clairvoyance( here, *second ) );
    CHECK_FALSE( speaker->is_player_ally() );
    CHECK( speaker->get_fac_id() == original_faction );
    CHECK( radio_meeting::camp_combat_active( quest->get_id() ) );
    CHECK( demands == 1 );
    REQUIRE( fight_accepted );
    CHECK( dialogues == 0 );
    REQUIRE( held );
    CHECK( held->uid().get_value() == held_uid );
    CHECK( player.has_item( *held ) );
    CHECK( speaker->is_enemy() );
    CHECK( demands == 1 );
}
#endif

#include "bubble_radio.inc"
