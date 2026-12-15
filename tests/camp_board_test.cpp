#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "activity_handlers.h"
#include "avatar.h"
#include "avatar_action.h"
#include "basecamp.h"
#include "cached_options.h"
#include "calendar.h"
#include "camp_board.h"
#include "camp_board_model.h"
#include "camp_board_view.h"
#include "camp_radio.h"
#include "camp_work.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#if defined(TILES)
#include "cata_tiles.h"
#include "color.h"
#endif
#include "cata_variant.h"
#include "character_id.h"
#include "clzones.h"
#include "construction.h"
#include "coordinate_conversions.h"
#include "craft_command.h"
#include "craft_reservation.h"
#include "dialogue.h"
#include "do_turn.h"
#include "enums.h"
#include "faction.h"
#include "faction_camp.h"
#include "faction_ui.h"
#include "field_type.h"
#include "flag.h"
#include "game.h"
#include "game_constants.h"
#include "global_vars.h"
#include "iexamine.h"
#include "item.h"
#include "item_components.h"
#include "item_group.h"
#include "item_location.h"
#include "item_uid.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "llm_prompt_sections.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "map_scale_constants.h"
#include "map_selector.h"
#include "mapbuffer.h"
#include "mapdata.h"
#include "memory_fast.h"
#include "mission_companion.h"
#include "monster.h"
#include "npc.h"
#include "npc_chat.h"
#include "npc_inspection.h"
#include "npctalk.h"
#include "options_helpers.h"
#include "output.h"
#include "overmap.h"
#include "overmap_ui.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "pocket_type.h"
#include "radio_contacts.h"
#include "radio_dialogue.h"
#include "radio_memory.h"
#include "recipe.h"
#include "requirements.h"
#include "rng.h"
#include "sdl_renderer_recovery.h"
#include "semantic_surface.h"
#include "submap.h"
#include "talker.h"
#include "temp_crafting_inventory.h"
#include "type_id.h"
#include "ui_manager.h"
#include "uistate.h"
#include "units.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "worldfactory.h"

static const activity_id ACT_CAMP_PATROL( "ACT_CAMP_PATROL" );
static const activity_id ACT_FETCH_REQUIRED( "ACT_FETCH_REQUIRED" );
static const activity_id ACT_FISH( "ACT_FISH" );
static const activity_id ACT_FUTURE_JOB( "ACT_FUTURE_JOB" );
static const activity_id ACT_MOVE_LOOT( "ACT_MOVE_LOOT" );
static const activity_id ACT_MULTIPLE_BUTCHER( "ACT_MULTIPLE_BUTCHER" );
static const activity_id ACT_MULTIPLE_CHOP_PLANKS( "ACT_MULTIPLE_CHOP_PLANKS" );
static const activity_id ACT_MULTIPLE_CHOP_TREES( "ACT_MULTIPLE_CHOP_TREES" );
static const activity_id ACT_MULTIPLE_CONSTRUCTION( "ACT_MULTIPLE_CONSTRUCTION" );
static const activity_id ACT_MULTIPLE_DIS( "ACT_MULTIPLE_DIS" );
static const activity_id ACT_MULTIPLE_DISSECT( "ACT_MULTIPLE_DISSECT" );
static const activity_id ACT_MULTIPLE_FARM( "ACT_MULTIPLE_FARM" );
static const activity_id ACT_MULTIPLE_FISH( "ACT_MULTIPLE_FISH" );
static const activity_id ACT_VEHICLE_DECONSTRUCTION( "ACT_VEHICLE_DECONSTRUCTION" );
static const activity_id ACT_VEHICLE_REPAIR( "ACT_VEHICLE_REPAIR" );
static const construction_str_id construction_constr_remove_grass( "constr_remove_grass" );
static const faction_id faction_no_faction( "no_faction" );
static const faction_id faction_tacoma_commune( "tacoma_commune" );
static const faction_id faction_your_followers( "your_followers" );
static const furn_str_id furn_f_bulletin( "f_bulletin" );
static const furn_str_id furn_f_null( "f_null" );
static const furn_str_id furn_f_plant_harvest( "f_plant_harvest" );
static const furn_str_id furn_f_plant_seed( "f_plant_seed" );
static const furn_str_id furn_f_standing_tank( "f_standing_tank" );
static const furn_str_id furn_test_f_reserve_charged( "test_f_reserve_charged" );
static const item_group_id Item_spawn_data_charged_two_way_radio( "charged_two_way_radio" );
static const itype_id itype_2x4( "2x4" );
static const itype_id itype_UPS_off( "UPS_off" );
static const itype_id itype_apple( "apple" );
static const itype_id itype_backpack( "backpack" );
#if defined(TILES)
static const itype_id itype_banana( "banana" );
#endif
static const itype_id itype_battery( "battery" );
static const itype_id itype_battery_ups( "battery_ups" );
static const itype_id itype_bottle_plastic( "bottle_plastic" );
static const itype_id itype_cotton_patchwork( "cotton_patchwork" );
#if defined(TILES)
static const itype_id itype_craft( "craft" );
#endif
static const itype_id itype_fishing_rod_basic( "fishing_rod_basic" );
static const itype_id itype_hammer( "hammer" );
#if defined(TILES)
static const itype_id itype_juice( "juice" );
static const itype_id itype_juice_pulp( "juice_pulp" );
static const itype_id itype_mag_cooking( "mag_cooking" );
#endif
static const itype_id itype_pockknife( "pockknife" );
static const itype_id itype_pot( "pot" );
static const itype_id itype_rock( "rock" );
static const itype_id itype_saw( "saw" );
static const itype_id itype_seed_carrot( "seed_carrot" );
static const itype_id itype_seed_cucumber( "seed_cucumber" );
static const itype_id itype_shovel( "shovel" );
static const itype_id itype_soldering_iron_portable( "soldering_iron_portable" );
static const itype_id itype_stick( "stick" );
static const itype_id itype_test_100_kcal( "test_100_kcal" );
static const itype_id itype_test_200_kcal( "test_200_kcal" );
static const itype_id itype_test_500_kcal( "test_500_kcal" );
#if defined(TILES)
static const itype_id itype_test_battery_disposable( "test_battery_disposable" );
static const itype_id itype_test_ebook_reader( "test_ebook_reader" );
#endif
static const itype_id itype_test_reserve_pseudo_kiln_charged(
    "test_reserve_pseudo_kiln_charged" );
#if defined(TILES)
static const itype_id itype_test_textbook_fabrication( "test_textbook_fabrication" );
#endif
static const itype_id itype_tinder( "tinder" );
static const itype_id itype_two_way_radio( "two_way_radio" );
static const itype_id itype_water_clean( "water_clean" );
static const mtype_id mon_feral_human_pipe( "mon_feral_human_pipe" );
static const recipe_id
recipe_cudgel_test_charged_fast_stepless( "cudgel_test_charged_fast_stepless" );
static const recipe_id recipe_juice_fresh( "juice_fresh" );
static const recipe_id recipe_tinder( "tinder" );
static const skill_id skill_cooking( "cooking" );
static const skill_id skill_fabrication( "fabrication" );
#if defined(TILES)
static const skill_id skill_survival( "survival" );
#endif
static const ter_str_id ter_t_dirt( "t_dirt" );
static const ter_str_id ter_t_dirtmound( "t_dirtmound" );
static const ter_str_id ter_t_floor( "t_floor" );
static const ter_str_id ter_t_grass( "t_grass" );
static const ter_str_id ter_t_greenhouse_tilled( "t_greenhouse_tilled" );
static const ter_str_id ter_t_open_air( "t_open_air" );
static const ter_str_id ter_t_tree_pine( "t_tree_pine" );
static const ter_str_id ter_t_tree_young( "t_tree_young" );
static const ter_str_id ter_t_wall( "t_wall" );
static const ter_str_id ter_t_water_dp( "t_water_dp" );
static const vpart_id vpart_water_faucet( "water_faucet" );
static const vproto_id vehicle_prototype_test_rv( "test_rv" );
static const vproto_id vehicle_prototype_test_shopping_cart( "test_shopping_cart" );
static const zone_type_id zone_type_CAMP_FOOD( "CAMP_FOOD" );
static const zone_type_id zone_type_CAMP_LOCKER( "CAMP_LOCKER" );
static const zone_type_id zone_type_CAMP_PATROL( "CAMP_PATROL" );
static const zone_type_id zone_type_CAMP_STORAGE( "CAMP_STORAGE" );
static const zone_type_id zone_type_CHOP_TREES( "CHOP_TREES" );
static const zone_type_id zone_type_CONSTRUCTION_BLUEPRINT( "CONSTRUCTION_BLUEPRINT" );
static const zone_type_id zone_type_DISASSEMBLE( "DISASSEMBLE" );
static const zone_type_id zone_type_DISSECT( "DISSECT" );
static const zone_type_id zone_type_FARM_PLOT( "FARM_PLOT" );
static const zone_type_id zone_type_FISHING_SPOT( "FISHING_SPOT" );
static const zone_type_id zone_type_LOOT_CORPSE( "LOOT_CORPSE" );
static const zone_type_id zone_type_LOOT_UNSORTED( "LOOT_UNSORTED" );
static const zone_type_id zone_type_LOOT_WOOD( "LOOT_WOOD" );
static const zone_type_id zone_type_VEHICLE_DECONSTRUCT( "VEHICLE_DECONSTRUCT" );
static const zone_type_id zone_type_VEHICLE_REPAIR( "VEHICLE_REPAIR" );

namespace
{
using camp_board::tab;

std::string random_state()
{
    std::ostringstream stream;
    stream << rng_get_engine();
    return stream.str();
}

struct settlement {
    tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    restore_on_out_of_scope<time_point> turn{ calendar::turn };
    tripoint_abs_omt pos;
    std::vector<character_id> staff;

    settlement() {
        clear_avatar();
        clear_map_without_vision();
        get_avatar().camps.clear();
        zone_manager::get_manager().clear();
        map &here = get_map();
        // The map origin survives previous tests. A camp at OMT zero is never serialized.
        if( project_to<coords::omt>( here.get_abs( mid ) ) == tripoint_abs_omt::zero ) {
            mid += point( 0, 2 * SEEY );
        }
        get_avatar().setpos( here, mid );
        here.furn_set( mid + point::south, furn_f_bulletin );
        pos = project_to<coords::omt>( here.get_abs( mid ) );
        here.add_camp( pos, "faction_camp" );
        REQUIRE( camp_board::at_center( pos ) );
        basecamp &site = camp();
        site.set_owner( faction_your_followers );
        site.define_camp( pos, "faction_base_bare_bones_NPC_camp_0", false );
        site.set_bb_pos( here.get_abs( mid + point::south ) );
        site.set_name( "Orchard" );
        REQUIRE( site.is_valid() );
        get_avatar().get_faction()->empty_food_supply();
        std::map<time_point, nutrients> food;
        food[calendar::turn_zero].calories = 100000 * 1000;
        get_avatar().get_faction()->add_to_food_supply( food );
    }

    ~settlement() {
        for( const character_id id : staff ) {
            g->remove_npc_follower( id );
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
        get_avatar().get_faction()->empty_food_supply();
        zone_manager::get_manager().clear();
        overmap_buffer.clear_camps( pos.xy() );
    }

    basecamp &camp() const {
        return *camp_board::at_center( pos );
    }

    camp_board::access entry() const {
        return { pos, faction_your_followers, get_avatar().getID(), character_id(), false, false,
                 camp().get_bb_pos() };
    }

    npc &post( const point &delta ) {
        // Match the camp tests' non-merchant template. The doctor test NPC
        // can stock a shop on a neighboring worker's storage square at spawn.
        npc &worker = spawn_npc( mid.xy() + delta, "thug" );
        clear_character( worker, true );
        worker.setpos( get_map(), mid + delta );
        worker.set_fac( faction_your_followers );
        worker.set_mission( NPC_MISSION_CAMP_RESIDENT );
        g->add_npc_follower( worker.getID() );
        staff.push_back( worker.getID() );
        camp().add_assignee( worker.getID() );
        worker.job.clear_all_priorities();
        return worker;
    }

    void zone( const zone_type_id &type, const tripoint_bub_ms &loc, const std::string &name = "Here",
               bool enabled = true, const faction_id &owner = faction_your_followers ) const {
        const tripoint_abs_ms square = get_map().get_abs( loc );
        zone_manager::get_manager().add( name, type, owner, false, enabled, square, square, nullptr,
                                         false );
    }
};

std::string saved( const basecamp &camp )
{
    std::ostringstream stream;
    JsonOut out( stream );
    camp.serialize( out );
    REQUIRE( stream.tellp() > 0 );
    return stream.str();
}

void start( npc &worker, const tripoint_abs_omt &pos, const mission_id &mission,
            time_duration elapsed, time_duration remaining )
{
    worker.set_companion_mission( pos, base_camps::id, mission );
    worker.companion_mission_time = calendar::turn - elapsed;
    worker.companion_mission_time_ret = calendar::turn + remaining;
}
} // namespace

static item_location charged_handset()
{
    get_avatar().set_wielded_item( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                                   calendar::turn ) );
    item_location radio = get_avatar().get_wielded_item();
    REQUIRE( radio );
    REQUIRE( radio_contacts::powered( *radio ) );
    return radio;
}

TEST_CASE( "a camp installation keeps one actual set through a save", "[camp_board][camp_radio]" )
{
    settlement test;
    avatar &you = get_avatar();
    const auto other = test.pos + point_rel_omt( 2, 0 );
    get_map().add_camp( other, "second camp" );
    basecamp *second = camp_board::at_center( other );
    REQUIRE( second );
    second->set_owner( faction_your_followers );
    second->define_camp( other, "faction_base_bare_bones_NPC_camp_0", false );
    const std::string untouched = saved( *second );
    basecamp &home = test.camp();
    const std::string legacy = saved( home );
    const camp_board::access entry = test.entry();
    REQUIRE( entry.resolve() == &home );
    you.set_wielded_item( item( itype_hammer ) );
    CHECK_FALSE( camp_radio::install( entry, you.get_wielded_item(), 3 ) );
    you.set_wielded_item( item( itype_two_way_radio ) );
    CHECK_FALSE( camp_radio::install( entry, you.get_wielded_item(), 3 ) );
    CHECK_FALSE( home.installed_radio );
    item_location radio = charged_handset();
    const std::int64_t id = radio->uid().get_value();
    const std::int64_t cell = radio->magazine_current()->uid().get_value();
    const int charges = radio->ammo_remaining();
    camp_board::access remote = entry;
    remote.radio = true;
    CHECK_FALSE( camp_radio::install( remote, radio, 3 ) );
    remote = entry;
    remote.board.reset();
    CHECK_FALSE( camp_radio::install( remote, radio, 3 ) );
    remote = entry;
    remote.center = other;
    CHECK_FALSE( camp_radio::install( remote, radio, 3 ) );
    CHECK_FALSE( camp_radio::install( entry, radio, 41 ) );
    you.setpos( get_map(), test.mid + point( 4, 0 ) );
    CHECK_FALSE( camp_radio::install( entry, radio, 3 ) );
    you.setpos( get_map(), test.mid );
    REQUIRE( camp_radio::install( entry, radio, 3 ) );
    REQUIRE( home.installed_radio );
    CHECK_FALSE( you.get_wielded_item() );
    CHECK( home.installed_radio->uid().get_value() == id );
    CHECK( home.installed_radio->magazine_current()->uid().get_value() == cell );
    CHECK_FALSE( camp_radio::audible( home ) );
    item_location receiver = charged_handset();
    CHECK_FALSE( camp_radio::install( entry, receiver, 4 ) );
    CHECK( receiver.held_by( you ) );
    CHECK( camp_radio::tune( receiver, 3 ) );
    CHECK( camp_radio::audible( home ) );
    CHECK_FALSE( camp_radio::audible( *second ) );
    CHECK( saved( *second ) == untouched );
    calendar::turn += 1_days;
    basecamp restored;
    restored.deserialize( json_loader::from_string( saved( home ) ).get_object() );
    REQUIRE( restored.installed_radio );
    CHECK( restored.installed_radio->uid().get_value() == id );
    CHECK( restored.installed_radio->magazine_current()->uid().get_value() == cell );
    CHECK( restored.installed_radio->ammo_remaining() == charges );
    CHECK( camp_radio::channel( *restored.installed_radio ) == 3 );
    CHECK( camp_radio::audible( restored ) );
    restored.deserialize( json_loader::from_string( legacy ).get_object() );
    CHECK_FALSE( restored.installed_radio );
    CHECK_FALSE( restored.radio_squad );
    CHECK( restored.watch_log.empty() );

    // Both stations can be in reach. Neither the other channel nor a contact
    // combining the right station with the wrong speaker authorizes a call.
    npc &at_home = test.post( point::north );
    at_home.set_attitude( NPCATT_NULL );
    const point offset( 4 * SEEX, 0 );
    npc &away = test.post( offset + point::north );
    away.set_attitude( NPCATT_NULL );
    home.remove_assignee( away.getID() );
    second->add_assignee( away.getID() );
    you.setpos( get_map(), test.mid + offset );
    get_map().furn_set( test.mid + offset + point::south, furn_f_bulletin );
    second->set_bb_pos( get_map().get_abs( test.mid + offset + point::south ) );
    remote.board = second->get_bb_pos();
    REQUIRE( remote.resolve() == second );
    REQUIRE( camp_radio::install( remote, receiver, 4 ) );
    receiver = charged_handset();
    REQUIRE( camp_radio::tune( receiver, 3 ) );
    const auto stations = camp_radio::stations();
    REQUIRE( stations.size() == 2 );
    const auto &origin = stations.front().center == test.pos ? stations.front() : stations.back();
    const auto &outpost = stations.front().center == other ? stations.front() : stations.back();
    CHECK( origin.resolve() == &at_home );
    CHECK_FALSE( outpost.resolve() );
    REQUIRE( camp_radio::tune( receiver, 4 ) );
    CHECK( outpost.resolve() == &away );
    CHECK_FALSE( origin.resolve() );
    auto crossed = outpost;
    crossed.speaker = at_home.getID();
    CHECK_FALSE( crossed.resolve() );
    camp_radio::call wrong( crossed );
    CHECK( wrong.respond( "send one here" )->find( "lost" ) != std::string::npos );
    wrong.confirm( true );
    CHECK_FALSE( home.radio_squad );
    CHECK_FALSE( second->radio_squad );

    // Both operators can use the same short call sign. A name from the
    // other board must never become an implied fallback on this channel.
    test.post( point::west ).set_attitude( NPCATT_NULL );
    npc &helper = test.post( offset + point::east );
    helper.set_attitude( NPCATT_NULL );
    home.remove_assignee( helper.getID() );
    second->add_assignee( helper.getID() );
    const tripoint_abs_omt local_a = test.pos + point( 0, 2 );
    const tripoint_abs_omt remote_a = other + point( 0, 2 );
    std::map<tripoint_abs_omt, om_vision_level> vision;
    on_out_of_scope restore_vision( [&]() {
        for( const auto &[where, level] : vision ) {
            const overmap_with_local_coords om = overmap_buffer.get_om_global( where );
            om.om->set_seen( om.local, level, true );
        }
    } );
    for( const auto &where : {
             local_a, remote_a
         } ) {
        vision.emplace( where, overmap_buffer.seen( where ) );
        overmap_buffer.set_seen( where, om_vision_level::full );
    }
    home.map_positions.emplace( "A", local_a );
    second->map_positions.emplace( "A", remote_a );
    second->map_positions.emplace( "B", local_a );
    camp_radio::call there( outpost );
    CHECK( there.position_context( at_home ).empty() );
    CHECK( there.position_context( away ) == "\nPosition \"A\" = " + remote_a.to_string() +
           "\nPosition \"B\" = " + local_a.to_string() );
    ui::omap::point_markers map;
    camp_radio::add_map_pins( map );
    REQUIRE( map.camp_pin_at( local_a ) );
    CHECK( map.camp_pin_at( local_a )->symbol == '*' );
    CHECK( map.camp_pin_at( local_a )->captions.size() == 2 );
    REQUIRE( map.camp_pin_at( remote_a ) );
    CHECK( map.camp_pin_at( remote_a )->symbol == 'A' );
    CHECK( there.respond( "go to position a" )->find( remote_a.to_string() ) != std::string::npos );
    REQUIRE( camp_radio::tune( receiver, 3 ) );
    CHECK( there.position_context( away ).empty() );
    camp_radio::call here( origin );
    CHECK( here.respond( "go to position a" )->find( local_a.to_string() ) != std::string::npos );
    CHECK( here.respond( "send one to position B" )->find( "Which position" ) != std::string::npos );
    CHECK( here.proposal().empty() );
    CHECK( there.respond( "one" )->find( "lost" ) != std::string::npos );
    CHECK_FALSE( home.radio_squad );
    CHECK_FALSE( second->radio_squad );
}

TEST_CASE( "camp position names are local, exact and rechecked with the route",
           "[camp_positions][camp_board][camp_radio]" )
{
    settlement test;
    basecamp &camp = test.camp();
    const std::string legacy = saved( camp );
    CHECK( legacy.find( "map_positions" ) == std::string::npos );
    REQUIRE( camp_radio::install( test.entry(), charged_handset(), 17 ) );
    REQUIRE( camp_radio::tune( charged_handset(), 17 ) );
    for( const point &delta : {
             point::north, point::east, point::north_east
         } ) {
        test.post( delta ).set_attitude( NPCATT_NULL );
    }
    const auto stations = camp_radio::stations();
    REQUIRE( stations.size() == 1 );
    camp_radio::call voice( stations.front() );
    const npc *speaker = stations.front().resolve();
    REQUIRE( speaker );
    const tripoint_abs_omt a = test.pos + point( 2, 0 );
    const tripoint_abs_omt gate = test.pos + point( 0, 2 );
    const oter_id terrain_a = overmap_buffer.ter( a );
    const oter_id terrain_gate = overmap_buffer.ter( gate );
    const om_vision_level vision_a = overmap_buffer.seen( a );
    const om_vision_level vision_gate = overmap_buffer.seen( gate );
    const auto visibility = []( const tripoint_abs_omt & where, om_vision_level level ) {
        const overmap_with_local_coords om = overmap_buffer.get_om_global( where );
        om.om->set_seen( om.local, level, true );
    };
    on_out_of_scope restore( [&]() {
        overmap_buffer.ter_set( a, terrain_a );
        overmap_buffer.ter_set( gate, terrain_gate );
        visibility( a, vision_a );
        visibility( gate, vision_gate );
    } );
    for( const auto &where : {
             a, gate
         } ) {
        overmap_buffer.ter_set( where, oter_id( "field" ) );
        visibility( where, om_vision_level::full );
    }
    CHECK( voice.respond( "send two people to Position A" )->find( "No positions" ) !=
           std::string::npos );
    CHECK( voice.proposal().empty() );
    voice.confirm( true );
    REQUIRE_FALSE( camp.radio_squad );
    camp.map_positions.emplace( "A", a );
    camp.map_positions.emplace( "Hill 2", gate );
    const std::string before = saved( camp );
    basecamp copy;
    copy.deserialize( json_loader::from_string( before ).get_object() );
    CHECK( copy.map_positions == camp.map_positions );
    copy.deserialize( json_loader::from_string( legacy ).get_object() );
    CHECK( copy.map_positions.empty() );
    CHECK( voice.respond( "positions" )->find( "Hill 2 " + gate.to_string() ) != std::string::npos );
    CHECK( voice.respond( "send two to Position B" )->find( "Which position" ) != std::string::npos );
    CHECK( voice.respond( "send a squad to position HILL 2" )->find( "How many" ) !=
           std::string::npos );
    CHECK( voice.proposal().empty() );
    voice.respond( "two" );
    CHECK( voice.proposal().find( "Position Hill 2 " + gate.to_string() ) != std::string::npos );
    voice.confirm( false );
    CHECK( voice.respond( "go to Position Hill 2" )->find( "How many" ) != std::string::npos );
    camp.map_positions.erase( "Hill 2" );
    CHECK( voice.respond( "2" )->find( "changed" ) != std::string::npos );
    CHECK( voice.proposal().empty() );
    camp.map_positions.emplace( "Hill 2", gate );
    CHECK( voice.respond( "send two people" )->find( "Where" ) != std::string::npos );
    voice.respond( "position a." );
    CHECK( voice.proposal().find( "Position A " + a.to_string() ) != std::string::npos );
    CHECK( saved( camp ) == before );
    CHECK( voice.respond( "go to position A" )->find( "How many" ) != std::string::npos );
    CHECK( voice.respond( "send two to the clinic" )->find( "Where" ) != std::string::npos );
    CHECK( voice.proposal().empty() );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    for( const std::string request : {
             "send one to Position", "send two to position AB",
             "send two to Position A or Position Hill 2", "send two here or to Position A",
             "send two to Position A and Hill 2", "send one to Position Hill",
             "send two to Position Hill/2", "send two to Position A\nor Hill 2",
             "send one to the clinic or Position A", "send one to my Position A"
         } ) {
        CAPTURE( request );
        CHECK( voice.respond( request )->find( "Which position" ) != std::string::npos );
        CHECK( voice.proposal().empty() );
        voice.confirm( true );
        CHECK_FALSE( camp.radio_squad );
    }
    // The usual directions still work even with a named destination on file.
    get_avatar().setpos( project_to<coords::ms>( gate ) + point( 12, 12 ), false );
    voice.respond( "send one to my position." );
    CHECK( voice.proposal().find( gate.to_string() ) != std::string::npos );
    CHECK( voice.proposal().find( "Hill 2" ) == std::string::npos );
    voice.confirm( false );
    get_avatar().setpos( get_map(), test.mid );
    camp.map_positions.emplace( "a", gate );
    CHECK( voice.position_context( *speaker ) == "\nPosition \"Hill 2\" = " + gate.to_string() );
    CHECK( voice.respond( "send one to Position A" )->find( "Which position" ) != std::string::npos );
    CHECK( voice.proposal().empty() );
    camp.map_positions.erase( "a" );
    voice.respond( "send three to Position A" );
    CHECK( voice.proposal().empty() );
    voice.respond( "two" );
    REQUIRE_FALSE( voice.proposal().empty() );
    camp.map_positions.erase( "A" );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    CHECK( voice.proposal().empty() );
    camp.map_positions.emplace( "A", a );
    voice.respond( "send two to Position A" );
    REQUIRE_FALSE( voice.proposal().empty() );
    camp.map_positions.at( "A" ) = gate;
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    camp.map_positions.at( "A" ) = a;
    voice.respond( "send one to position a" );
    REQUIRE_FALSE( voice.proposal().empty() );
    visibility( a, om_vision_level::unseen );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    for( const auto &bad : {
             a, test.pos, a + tripoint_rel_omt( 0, 0, 1 ),
             a + point( 41, 0 ), tripoint_abs_omt::invalid
         } ) {
        CAPTURE( bad );
        camp.map_positions.at( "A" ) = bad;
        CHECK( voice.position_context( *speaker ) == "\nPosition \"Hill 2\" = " + gate.to_string() );
        voice.respond( "send one to position A" );
        CHECK( voice.proposal().empty() );
        voice.confirm( true );
        CHECK_FALSE( camp.radio_squad );
    }
    camp.map_positions.at( "A" ) = a;
    visibility( a, om_vision_level::full );
    voice.respond( "send one to position A" );
    REQUIRE_FALSE( voice.proposal().empty() );
    overmap_buffer.ter_set( a, oter_id( "river_center" ) );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    CHECK( voice.respond( "send two to Position A" )->find( "route" ) != std::string::npos );
    CHECK( voice.proposal().empty() );
    voice.select( gate );
    CHECK( voice.proposal().find( gate.to_string() ) != std::string::npos );
    CHECK( voice.proposal().find( "Position A" ) == std::string::npos );
    voice.confirm( false );
    CHECK( saved( camp ) == before );
    for( const character_id id : test.staff ) {
        CHECK_FALSE( g->find_npc( id )->is_travelling() );
    }
}

TEST_CASE( "radio orders must keep a guard and match the actual assignment at confirmation",
           "[camp_board][camp_radio]" )
{
    settlement test;
    REQUIRE( camp_radio::install( test.entry(), charged_handset(), 17 ) );
    item_location receiver = charged_handset();
    REQUIRE( camp_radio::tune( receiver, 17 ) );
    basecamp &camp = test.camp();
    npc &first = test.post( point::north );
    npc &second = test.post( point::east );
    npc &busy = test.post( point::north_east );
    npc &absent = test.post( point::west );
    for( npc *who : {
             &first, &second, &busy, &absent
         } ) {
        who->set_attitude( NPCATT_NULL );
    }
    busy.assign_activity( zone_sort_activity_actor() );
    start( absent, test.pos, { Camp_Gather_Materials, "", {}, base_camps::base_dir }, 1_hours,
           1_hours );
    const auto stations = camp_radio::stations();
    REQUIRE( stations.size() == 1 );
    const auto &contact = stations.front();
    REQUIRE( contact.resolve() );
    auto other = contact;
    other.center += point( 3, 0 );
    CHECK_FALSE( other.resolve() );
    other = contact;
    other.frequency = 16;
    CHECK_FALSE( other.resolve() );
    other = contact;
    ++other.installation;
    CHECK_FALSE( other.resolve() );
    const tripoint_abs_omt destination = test.pos + point( 2, 0 );
    const oter_id old = overmap_buffer.ter( destination );
    const om_vision_level vision = overmap_buffer.seen( destination );
    on_out_of_scope restore( [&]() {
        overmap_buffer.ter_set( destination, old );
        overmap_buffer.set_seen( destination, vision );
    } );
    overmap_buffer.ter_set( destination, oter_id( "river_center" ) );
    overmap_buffer.set_seen( destination, om_vision_level::full );
    camp_radio::call voice( contact );
    CHECK( voice.respond( "send two" )->find( "unguarded" ) != std::string::npos );
    CHECK( voice.respond( "one" )->find( "Where" ) != std::string::npos );
    CHECK( voice.select( destination ).find( "route" ) != std::string::npos );
    CHECK( voice.proposal().empty() );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    overmap_buffer.ter_set( destination, oter_id( "field" ) );
    voice.select( destination );
    CHECK( voice.proposal().empty() );
    voice.respond( "one" );
    REQUIRE_FALSE( voice.proposal().empty() );
    CHECK_FALSE( first.is_travelling() );
    CHECK_FALSE( second.is_travelling() );
    CHECK( voice.respond( "squad status" )->find( "No squad" ) != std::string::npos );
    CHECK( voice.proposal().empty() );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    voice.select( destination );
    voice.respond( "one" );
    REQUIRE_FALSE( voice.proposal().empty() );
    voice.respond( "don't send anyone" );
    CHECK( voice.proposal().empty() );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    voice.select( destination );
    voice.respond( "one" );
    REQUIRE_FALSE( voice.proposal().empty() );
    voice.select( tripoint_abs_omt::invalid );
    CHECK( voice.proposal().empty() );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    voice.select( destination );
    voice.respond( "one" );
    REQUIRE_FALSE( voice.proposal().empty() );
    REQUIRE( camp_radio::tune( receiver, 18 ) );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    REQUIRE( camp_radio::tune( receiver, 17 ) );
    // The safe path preview is only a proposal. A change to the actual
    // destination must invalidate it before anyone gets a travel order.
    voice.select( destination );
    voice.respond( "one" );
    REQUIRE_FALSE( voice.proposal().empty() );
    overmap_buffer.ter_set( destination, oter_id( "river_center" ) );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    CHECK_FALSE( first.is_travelling() );
    CHECK_FALSE( second.is_travelling() );
    overmap_buffer.ter_set( destination, oter_id( "field" ) );
    voice.select( destination );
    voice.respond( "one" );
    REQUIRE_FALSE( voice.proposal().empty() );
    second.assign_activity( zone_sort_activity_actor() );
    voice.confirm( true );
    CHECK_FALSE( camp.radio_squad );
    CHECK_FALSE( first.is_travelling() );
    CHECK_FALSE( second.is_travelling() );
    CHECK( busy.has_activity() );
    CHECK( absent.has_companion_mission() );
}

TEST_CASE( "the guard remains at camp when a delayed dispatch is recalled",
           "[camp_board][camp_radio]" )
{
    settlement test;
    REQUIRE( camp_radio::install( test.entry(), charged_handset(), 7 ) );
    REQUIRE( camp_radio::tune( charged_handset(), 7 ) );
    npc &guard = test.post( point::north );
    guard.set_attitude( NPCATT_NULL );
    guard.set_mission( NPC_MISSION_GUARD );
    npc &volunteer = test.post( point::east );
    volunteer.set_attitude( NPCATT_NULL );
    const tripoint_abs_omt destination = test.pos + point( 2, 0 );
    const oter_id old = overmap_buffer.ter( destination );
    on_out_of_scope restore( [&]() {
        overmap_buffer.ter_set( destination, old );
    } );
    overmap_buffer.ter_set( destination, oter_id( "field" ) );
    get_avatar().setpos( get_map(), test.mid + point( 4 * SEEX, 0 ) );
    REQUIRE( get_avatar().pos_abs_omt() == destination );
    const auto stations = camp_radio::stations();
    REQUIRE( stations.size() == 1 );
    camp_radio::call voice( stations.front() );
    CHECK( voice.respond( "send zero to me" )->find( "one number" ) != std::string::npos );
    CHECK( voice.proposal().empty() );
    voice.respond( "1" );
    REQUIRE_FALSE( voice.proposal().empty() );
    voice.confirm( true );
    basecamp &camp = test.camp();
    REQUIRE( camp.radio_squad );
    CHECK( camp.radio_squad->contains( volunteer.getID() ) );
    CHECK_FALSE( camp.radio_squad->contains( guard.getID() ) );
    CHECK( volunteer.is_travelling() );
    CHECK( guard.is_guarding() );
    CHECK( volunteer.has_active_operation_duty() );
    CHECK_FALSE( camp_board::can_dispatch( camp, volunteer ) );
    const std::string status = *voice.respond( "squad status" );
    CHECK( status.find( volunteer.get_name() ) != std::string::npos );
    CHECK( status.find( destination.to_string() ) != std::string::npos );
    // No motor steps have been paid. Timing out cannot credit an arrival.
    calendar::turn = camp.radio_squad->deadline;
    process_overmap_npc_move_for_test();
    REQUIRE( camp.radio_squad );
    CHECK( camp.radio_squad->returning );
    CHECK_FALSE( camp.radio_squad->waiting );
    CHECK( volunteer.pos_abs_omt() == test.pos );
    CHECK( voice.greeting().find( "couldn't gather" ) != std::string::npos );
    calendar::turn += 5_minutes;
    process_overmap_npc_move_for_test();
    CHECK_FALSE( camp.radio_squad );
    CHECK( volunteer.mission == NPC_MISSION_CAMP_RESIDENT );
    CHECK( guard.is_guarding() );
    CHECK( camp_board::can_dispatch( camp, volunteer ) );
}

TEST_CASE( "dispatched residents move on the overmap and resume their posts after the watch",
           "[.][camp_radio_travel][isolated_process]" )
{
    const override_option disable_llm( "LLM_INTENT_ENABLE", "false" );
    settlement test;
    set_time( std::max( calendar::turn, calendar::start_of_game ) + 1_hours );
    const tripoint_abs_ms original = get_avatar().pos_abs();
    REQUIRE( camp_radio::install( test.entry(), charged_handset(), 6 ) );
    const std::int64_t installed = test.camp().installed_radio->uid().get_value();
    REQUIRE( camp_radio::tune( charged_handset(), 6 ) );
    for( const point &delta : {
             point::north, point::east, point::north_east
         } ) {
        npc &person = test.post( delta );
        person.set_attitude( NPCATT_NULL );
        person.job.set_task_priority( ACT_MOVE_LOOT, 4 );
    }
    const tripoint_abs_omt destination = test.pos + point( 3, 0 );
    for( int x = 0; x <= 14; ++x ) {
        overmap_buffer.ter_set( test.pos + point( x, 0 ), oter_id( "field" ) );
    }
    overmap_buffer.set_seen( destination, om_vision_level::full );
    const tripoint_abs_omt away = test.pos + point( 13, 0 );
    g->place_player_overmap( away, false );
    get_avatar().setpos( project_to<coords::ms>( away ) + point( 12, 12 ), false );
    on_out_of_scope restore( [&]() {
        g->place_player_overmap( test.pos, false );
        get_avatar().setpos( original, false );
    } );
    const auto stations = camp_radio::stations();
    REQUIRE( stations.size() == 1 );
    camp_radio::call voice( stations.front() );
    voice.select( destination );
    const auto reply = voice.respond( "2" );
    REQUIRE( reply );
    INFO( *reply );
    REQUIRE_FALSE( voice.proposal().empty() );
    const std::string departing = voice.confirm( true );
    INFO( departing );
    REQUIRE( test.camp().radio_squad );
    const auto party = test.camp().radio_squad->members;
    REQUIRE( party.size() == 2 );
    CHECK_FALSE( test.camp().radio_squad->contains( stations.front().speaker ) );
    for( const character_id id : party ) {
        const npc &member = *g->find_npc( id );
        CHECK( member.goal == destination );
        CHECK( member.pos_abs_omt() == test.pos );
        CHECK_FALSE( camp_board::can_dispatch( test.camp(), member ) );
        CHECK( departing.find( member.get_name() ) != std::string::npos );
    }
    voice.select( destination + point::east );
    voice.respond( "1" );
    voice.confirm( true );
    REQUIRE( test.camp().radio_squad );
    CHECK( test.camp().radio_squad->members == party );
    CHECK( test.camp().radio_squad->destination == destination );
    const auto advance = []() {
        calendar::turn += 5_minutes;
        process_overmap_npc_move_for_test();
    };
    advance();
    const std::string world_name = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world_name ) );
    REQUIRE( camp_board::at_center( test.pos ) );
    REQUIRE( test.camp().installed_radio );
    CHECK( test.camp().installed_radio->uid().get_value() == installed );
    CHECK( camp_radio::audible( test.camp() ) );
    REQUIRE( test.camp().radio_squad );
    CHECK( test.camp().radio_squad->members == party );
    CHECK( test.camp().radio_squad->destination == destination );
    for( int i = 0; i < 12 && !test.camp().radio_squad->waiting; ++i ) {
        advance();
        REQUIRE( test.camp().radio_squad );
    }
    REQUIRE( test.camp().radio_squad->waiting );
    for( const character_id id : party ) {
        CHECK( g->find_npc( id )->pos_abs_omt() == destination );
        CHECK( g->find_npc( id )->is_guarding() );
    }
    basecamp reload;
    reload.deserialize( json_loader::from_string( saved( test.camp() ) ).get_object() );
    REQUIRE( reload.radio_squad );
    CHECK( reload.radio_squad->members == party );
    CHECK( reload.radio_squad->deadline == test.camp().radio_squad->deadline );
    CHECK( reload.radio_squad->waiting );
    calendar::turn = reload.radio_squad->deadline - 5_minutes;
    for( int i = 0; i < 12 && test.camp().radio_squad; ++i ) {
        advance();
    }
    REQUIRE_FALSE( test.camp().radio_squad );
    for( const character_id id : party ) {
        const npc &member = *g->find_npc( id );
        CHECK( member.pos_abs_omt() == test.pos );
        CHECK( member.assigned_camp == test.pos );
        CHECK( member.mission == NPC_MISSION_CAMP_RESIDENT );
        CHECK( member.job.get_priority_of_job( ACT_MOVE_LOOT ) == 4 );
        CHECK( camp_board::can_dispatch( test.camp(), member ) );
    }
}

TEST_CASE( "camp_board_keeps_the_seven_sections_and_all_existing_actions", "[camp][camp_board]" )
{
    const std::map<tab, std::vector<mission_kind>> homes = {
        { tab::people, { Camp_Assign_Workers } },
        { tab::duties, { Camp_Assign_Jobs } },
        {
            tab::missions, {
                Camp_Gather_Materials, Camp_Collect_Firewood, Camp_Menial, Camp_Cut_Logs,
                Camp_Clearcut, Camp_Setup_Hide_Site, Camp_Relay_Hide_Site, Camp_Foraging,
                Camp_Trapping, Camp_Hunting, Camp_Recruiting, Camp_Scouting, Camp_Combat_Patrol,
                Camp_Plow, Camp_Plant, Camp_Harvest, Camp_Crafting, Camp_Emergency_Recall
            }
        },
        {
            tab::construction, {
                Camp_Survey_Field, Camp_Survey_Expansion, Camp_Upgrade,
                Camp_OM_Fortifications
            }
        },
        { tab::stores, { Camp_Distribute_Food, Camp_Have_Meal, Camp_Requests, Camp_Locker_Policy } },
        {
            tab::administration, {
                Camp_Determine_Leadership, Camp_Abandon, Camp_Hide_Mission,
                Camp_Reveal_Mission
            }
        }
    };
    CHECK( camp_board::tab_count == 7 );
    std::set<mission_kind> covered;
    for( const auto &page : homes ) {
        for( const mission_kind kind : page.second ) {
            CAPTURE( kind );
            CHECK( camp_board::home( kind ) == page.first );
            CHECK( covered.insert( kind ).second );
        }
    }
    CHECK( covered.size() == 32 );
    for( int i = Camp_Distribute_Food; i < last_mission_kind; ++i ) {
        CHECK( covered.count( static_cast<mission_kind>( i ) ) == 1 );
    }

    settlement test;
    basecamp &camp = test.camp();
    const camp_board::content local = camp_board::read( camp );
    camp.set_by_radio( true );
    const camp_board::content remote = camp_board::read( camp );
    CHECK_FALSE( local.find( tab::administration, "map_positions" ) );
    CHECK_FALSE( remote.find( tab::administration, "map_positions" ) );
    size_t local_count = 0;
    for( mission_kind kind : covered ) {
        if( camp_board::local_only( kind ) ) {
            ++local_count;
            CAPTURE( kind );
            CHECK( local.choices( kind, false ).size() == 1 );
            CHECK( remote.choices( kind, false ).empty() );
            CHECK_FALSE( camp.handle_mission( { { kind, "", {}, base_camps::base_dir }, false } ) );
        }
    }
    CHECK( local_count == 8 );
    const auto *stock = local.find( tab::stores, "stock" );
    REQUIRE( stock );
    CHECK( stock->zone == zone_type_CAMP_STORAGE );
    CHECK( local.can_edit_zone( *stock ) );
    CHECK_FALSE( remote.can_edit_zone( *stock ) );
    for( const camp_board::row &r : local.page( tab::stores ) ) {
        CHECK_FALSE( remote.can_edit_zone( r ) );
        if( r.mission.id.id == Camp_Distribute_Food && r.run == camp_board::command::mission ) {
            CHECK( r.zone == zone_type_CAMP_FOOD );
            CHECK( local.can_edit_zone( r ) );
        } else if( r.mission.id.id == Camp_Locker_Policy ) {
            CHECK( r.zone == zone_type_CAMP_LOCKER );
            CHECK( local.can_edit_zone( r ) );
        } else if( r.run == camp_board::command::mission ) {
            CHECK_FALSE( local.can_edit_zone( r ) );
        }
    }
    CHECK( remote.page( tab::stores ).empty() );
    CHECK_FALSE( remote.find( tab::administration, "rename" ) );
    CHECK_FALSE( remote.find( tab::construction, "blueprint" ) );
    CHECK_FALSE( remote.choices( Camp_Gather_Materials, false ).empty() );
    CHECK_FALSE( remote.choices( Camp_Crafting, false ).empty() );
    CHECK_FALSE( remote.choices( Camp_Hide_Mission, false ).empty() );
    camp.unload_camp_map();
    camp.set_by_radio( false );
}

TEST_CASE( "camp_board_leadership_shows_the_inclusive_last_cooldown_turn",
           "[camp][camp_board][administration]" )
{
    settlement test;
    const global_variables::impl_t previous = get_globals().get_global_values();
    on_out_of_scope restore( [&]() {
        get_globals().set_global_values( previous );
        get_avatar().remove_value( "timer_time_of_last_succession" );
    } );
    get_globals().set_global_value( "time_between_succession", 60 );
    calendar::turn = calendar::turn_zero + 160_turns;
    get_avatar().set_value( "timer_time_of_last_succession", 100 );
    basecamp &camp = test.camp();
    const camp_board::content board = camp_board::read( camp );
    const camp_board::rows leadership = board.choices( Camp_Determine_Leadership, false );
    REQUIRE( leadership.size() == 1 );
    CHECK( leadership.front().detail.find( "1 second" ) != std::string::npos );
    CHECK( board.page( tab::administration ).back().mission.id.id == Camp_Abandon );
    const character_id id = get_avatar().getID();
    camp.choose_new_leader();
    CHECK( get_avatar().getID() == id );
    calendar::turn += 1_turns;
    const camp_board::rows choices = camp_board::read( camp ).choices( Camp_Determine_Leadership,
                                     false );
    REQUIRE( choices.size() == 1 );
    CHECK( choices.front().detail.find( "Next succession" ) == std::string::npos );
    CHECK( get_avatar().get_value( "timer_time_of_last_succession" ).dbl() == 100 );
}

TEST_CASE( "camp_board_selection_survives_reorder_but_never_confirms_a_replacement",
           "[camp][camp_board]" )
{
    camp_board::rows rows;
    camp_board::cursor focus;
    focus.refresh( rows );
    CHECK_FALSE( focus.current( rows ) );
    focus.move( rows, -1 );
    for( int i = 0; i < 80; ++i ) {
        camp_board::row row;
        row.key = std::to_string( i );
        row.label = "Same name";
        row.detail = i == 39 ? "Searched text" : "";
        rows.push_back( row );
    }
    focus.refresh( rows );
    focus.move( rows, 39 );
    REQUIRE( focus.current( rows ) );
    CHECK( focus.current( rows )->key == "39" );
    focus.scroll = 12;
    std::reverse( rows.begin(), rows.end() );
    CHECK_FALSE( focus.current( rows ) );
    focus.refresh( rows );
    CHECK( focus.index == 40 );
    CHECK( focus.scroll == 12 );
    focus.filter = "searched";
    focus.refresh( rows );
    REQUIRE( focus.matches.size() == 1 );
    CHECK( focus.current( rows )->key == "39" );
    focus.filter = "missing";
    focus.refresh( rows );
    CHECK_FALSE( focus.current( rows ) );
    focus.filter.clear();
    focus.refresh( rows );
    CHECK( focus.current( rows )->key == "39" );
    rows.erase( rows.begin() + focus.index );
    CHECK_FALSE( focus.current( rows ) );
    focus.refresh( rows );
    CHECK( focus.current( rows )->key == "38" );
    CHECK( focus.scroll == 0 );
}

TEST_CASE( "camp_board_assignment_batch_revalidates_post_actor_keys_and_old_values",
           "[camp][camp_board][jobs]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &first = test.post( point::east );
    npc &second = test.post( point::south_east );
    const character_id a = first.getID();
    const character_id b = second.getID();
    const camp_board::access here = test.entry();
    REQUIRE( here.resolve() == &camp );
    const time_point expiry = calendar::turn + 30_minutes;
    first.job.block_job_until( ACT_MOVE_LOOT, expiry );
    const std::vector<camp_board::priority_change> edit = {
        { a, ACT_MOVE_LOOT, 0, 100000 }, { b, ACT_MULTIPLE_FISH, 0, 3 }
    };
    CHECK( camp_board::apply_priorities( here, edit ) );
    CHECK( first.job.get_priority_of_job( ACT_MOVE_LOOT ) == 100000 );
    CHECK( second.job.get_priority_of_job( ACT_MULTIPLE_FISH ) == 3 );
    CHECK( first.job.is_job_blocked( ACT_MOVE_LOOT ) );
    CHECK_FALSE( camp_board::apply_priorities( here, edit ) );
    CHECK_FALSE( camp_board::apply_priorities( here, {
        { a, ACT_MOVE_LOOT, 100000, 0 }, { b, ACT_FUTURE_JOB, 0, 1 }
    } ) );
    CHECK_FALSE( camp_board::apply_priorities( here, { { b, ACT_MULTIPLE_FISH, 3, -1 } } ) );
    CHECK_FALSE( camp_board::apply_priorities( here, { { b, ACT_MULTIPLE_FISH, 3, 5 }, { b, ACT_MULTIPLE_FISH, 3, 1 } } ) );
    CHECK( second.job.get_priority_of_job( ACT_MULTIPLE_FISH ) == 3 );
    camp_board::access stale = here;
    stale.player = a;
    CHECK_FALSE( stale.resolve() );
    stale = here;
    stale.radio = true;
    CHECK_FALSE( camp_board::apply_priorities( stale, edit ) );
    talk_function::stop_guard( first );
    CHECK( first.is_following() );
    CHECK( first.assigned_camp == test.pos );
    talk_function::return_to_camp_duties( first );
    CHECK( first.mission == NPC_MISSION_CAMP_RESIDENT );
    CHECK( first.job.get_priority_of_job( ACT_MOVE_LOOT ) == 100000 );
    camp.remove_assignee( b );
    CHECK_FALSE( camp_board::apply_priorities( here, { { a, ACT_MOVE_LOOT, 100000, 0 }, { b, ACT_MULTIPLE_FISH, 3, 0 } } ) );
    CHECK( first.job.get_priority_of_job( ACT_MOVE_LOOT ) == 100000 );
    calendar::turn = expiry;
    CHECK_FALSE( first.job.is_job_blocked( ACT_MOVE_LOOT ) );
    CHECK( camp_board::apply_priorities( here, { { a, ACT_MOVE_LOOT, 100000, 0 } } ) );
    CHECK( first.job.get_priority_of_job( ACT_MOVE_LOOT ) == 0 );
    get_map().furn_set( test.mid + point::south, furn_f_null );
    CHECK_FALSE( here.resolve() );
    CHECK_FALSE( camp_board::apply_priorities( here, { { a, ACT_MOVE_LOOT, 0, 3 } } ) );
}

TEST_CASE( "camp_board_water_access_is_not_management_and_contact_requires_live_radios",
           "[camp][camp_board][faction]" )
{
    settlement test;
    basecamp &camp = test.camp();
    avatar &you = get_avatar();
    npc &speaker = test.post( point::east );
    const camp_board::access physical = test.entry();
    const camp_board::access local{ test.pos, faction_your_followers, you.getID(), speaker.getID(),
                                    false, true, std::nullopt };
    camp_board::access remote = local;
    remote.radio = true;
    REQUIRE( physical.resolve() == &camp );
    REQUIRE( local.resolve() == &camp );
    CHECK_FALSE( remote.resolve() );

    SECTION( "A new owner invalidates the old entry even if management is later shared" ) {
        faction &owner = *g->faction_manager_ptr->get( faction_tacoma_commune );
        const auto initial = owner.relations;
        on_out_of_scope restore( [&]() {
            owner.relations = initial;
            camp.set_owner( faction_your_followers );
        } );
        auto &permissions = owner.relations[you.get_faction()->id.str()];
        permissions.reset();
        permissions.set( static_cast<size_t>( npc_factions::relationship::share_public_goods ) );
        camp.set_owner( faction_tacoma_commune );
        CHECK( camp.allowed_access_by( you, true ) );
        CHECK_FALSE( camp.allowed_access_by( you ) );
        camp_board::access new_board = physical;
        new_board.owner = faction_tacoma_commune;
        camp_board::access new_contact = local;
        new_contact.owner = faction_tacoma_commune;
        CHECK_FALSE( new_board.resolve() );
        CHECK_FALSE( new_contact.resolve() );
        permissions.set( static_cast<size_t>( npc_factions::relationship::share_my_stuff ) );
        CHECK( new_board.resolve() == &camp );
        CHECK( new_contact.resolve() == &camp );
        CHECK_FALSE( physical.resolve() );
        CHECK_FALSE( local.resolve() );
    }
    SECTION( "Explicit radio contact stays remote even within speaking distance" ) {
        for( Character *endpoint : std::array<Character *, 2> { &you, &speaker } ) {
            CHECK_FALSE( remote.resolve() );
            endpoint->set_wielded_item( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                                        calendar::turn ) );
            endpoint->clear_inventory_search_cache();
        }
        REQUIRE( remote.resolve() == &camp );
        CHECK_FALSE( camp_board::apply_priorities( remote, {
            { speaker.getID(), ACT_MULTIPLE_FISH, 0, 7 }
        } ) );
        CHECK( speaker.job.get_priority_of_job( ACT_MULTIPLE_FISH ) == 0 );
        speaker.set_wielded_item( item( itype_rock ) );
        speaker.clear_inventory_search_cache();
        CHECK_FALSE( remote.resolve() );
        CHECK( local.resolve() == &camp );
        CHECK( physical.resolve() == &camp );
    }
}

TEST_CASE( "camp_board_stationing_the_speaker_keeps_the_same_site_open", "[camp][camp_board]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &speaker = test.post( point::east );
    const character_id id = speaker.getID();
    camp.remove_assignee( id );
    const camp_board::access local{ test.pos, faction_your_followers, get_avatar().getID(), id, false, false,
                                    std::nullopt };
    camp_board::access assigned = local;
    assigned.assigned_contact = true;
    REQUIRE( local.resolve() == &camp );
    CHECK_FALSE( assigned.resolve() );
    camp.add_assignee( id );
    CHECK( local.resolve() == &camp );
    CHECK( assigned.resolve() == &camp );
    camp.remove_assignee( id );
    CHECK_FALSE( assigned.resolve() );
    speaker.assigned_camp = test.pos + point_rel_omt( 2, 0 );
    CHECK_FALSE( local.resolve() );
    CHECK_FALSE( assigned.resolve() );
}

TEST_CASE( "camp_board_deployed_follower_uses_the_mission_camp_even_without_a_post",
           "[camp][camp_board][radio]" )
{
    settlement test;
    npc &speaker = test.post( point::east );
    avatar &you = get_avatar();
    const tripoint_abs_omt other = test.pos + point_rel_omt( 2, 0 );
    const mission_id job{ Camp_Gather_Materials, "", {}, base_camps::base_dir };
    basecamp site( "North", other );
    site.set_owner( faction_your_followers );
    site.add_expansion( "faction_base_bare_bones_NPC_camp_0", other, base_camps::base_dir );
    overmap_buffer.add_camp( site );
    basecamp *target = camp_board::at_center( other );
    REQUIRE( target );
    REQUIRE( camp_board::at_site( speaker.pos_abs_omt() ) == &test.camp() );
    const camp_board::access home{ test.pos, faction_your_followers, you.getID(), speaker.getID(),
                                   false, false, std::nullopt };
    camp_board::access away = home;
    away.center = other;
    REQUIRE( home.resolve() == &test.camp() );
    start( speaker, other, job, 3_hours, 0_turns );
    CHECK_FALSE( camp_board::contact_camp( speaker ) );
    CHECK_FALSE( home.resolve() );
    CHECK_FALSE( away.resolve() );
    test.camp().remove_assignee( speaker.getID() );
    REQUIRE_FALSE( speaker.assigned_camp );
    REQUIRE( speaker.has_companion_mission() );
    CHECK( camp_board::contact_camp( speaker ) == target );
    CHECK_FALSE( home.resolve() );
    CHECK( away.resolve() == target );
    speaker.assigned_camp = other;
    CHECK( away.resolve() == target );
    speaker.set_companion_mission( other, "FOREMAN", job );
    CHECK_FALSE( camp_board::contact_camp( speaker ) );
    CHECK_FALSE( away.resolve() );
    speaker.assigned_camp.reset();
    start( speaker, other + point_rel_omt( 1, 0 ), job, 3_hours, 0_turns );
    CHECK_FALSE( camp_board::contact_camp( speaker ) );
    CHECK_FALSE( home.resolve() );
    CHECK_FALSE( away.resolve() );
}

TEST_CASE( "camp_board_only_allows_an_unregistered_ally_for_a_direct_local_assignment",
           "[camp][camp_board][missions]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    g->remove_npc_follower( worker.getID() );
    worker.assigned_camp.reset();
    REQUIRE( worker.pos_abs_omt() == test.pos );
    REQUIRE( worker.is_player_ally() );
    CHECK_FALSE( camp_board::can_dispatch( camp, worker ) );
    CHECK( camp_board::can_dispatch( camp, worker, true ) );
    camp.set_by_radio( true );
    CHECK_FALSE( camp_board::can_dispatch( camp, worker, true ) );
    camp.set_by_radio( false );
    worker.assigned_camp = test.pos + point_rel_omt( 3, 0 );
    CHECK_FALSE( camp_board::can_dispatch( camp, worker, true ) );
    worker.assigned_camp.reset();
    worker.setpos( get_map(), test.mid + point( SEEX * 2, 0 ) );
    CHECK_FALSE( camp_board::can_dispatch( camp, worker, true ) );
}

TEST_CASE( "camp_board_field_survey_has_no_meal_and_can_be_recovered_next_turn",
           "[camp][camp_board][missions]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    const npc_ptr pick = overmap_buffer.find_npc( worker.getID() );
    const mission_id survey{ Camp_Survey_Field, "", {}, base_camps::base_dir };
    const int food = get_avatar().get_faction()->food_supply().kcal();
    REQUIRE( camp.start_mission( survey, 0_turns, true, "", false, {}, std::map<skill_id, int>(),
                                 MODERATE_EXERCISE, 0_turns, pick ) == pick );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == food );
    CHECK( worker.companion_mission_time_ret == calendar::turn );
    CHECK_FALSE( camp_board::ready( worker ) );
    CHECK( camp_board::read( camp ).choices( Camp_Survey_Field, true ).empty() );
    calendar::turn += 1_turns;
    CHECK( camp_board::ready( worker ) );
    CHECK( camp_board::read( camp ).choices( Camp_Survey_Field, true ).size() == 1 );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == food );
}

TEST_CASE( "camp_board_keeps_both_survey_returns_when_the_last_site_is_occupied",
           "[camp][camp_board][missions]" )
{
    const bool own_camp = GENERATE( true, false );
    const bool field = GENERATE( true, false );
    CAPTURE( own_camp, field );
    settlement test;
    const point_rel_omt east( 1, 0 );
    const tripoint_abs_omt last = test.pos + east;
    const tripoint_abs_omt other = last + east;
    get_map().add_camp( other, "faction_camp" );
    basecamp &camp = test.camp();
    basecamp *neighbor = camp_board::at_center( other );
    REQUIRE( neighbor );
    neighbor->set_owner( faction_your_followers );
    neighbor->define_camp( other, "faction_base_bare_bones_NPC_camp_0", false );
    const oter_id original = overmap_buffer.ter( last );
    on_out_of_scope restore( [&]() {
        overmap_buffer.ter_set( last, original );
    } );
    overmap_buffer.ter_set( last, oter_id( field ? "field" : "forest" ) );
    for( const auto &dir : base_camps::all_directions ) {
        if( dir.first != base_camps::base_dir && dir.first != east ) {
            camp.add_expansion( "faction_base_bare_bones_NPC_camp_0", test.pos + dir.first, dir.first );
        }
    }
    const mission_kind open = field ? Camp_Survey_Expansion : Camp_Survey_Field;
    REQUIRE( camp_board::read( camp ).choices( open, false ).size() == 1 );
    npc &land = test.post( point::north );
    npc &building = test.post( point::west );
    start( land, test.pos, { Camp_Survey_Field, "", {}, base_camps::base_dir }, 1_turns, -1_turns );
    start( building, test.pos, { Camp_Survey_Expansion, "", {}, base_camps::base_dir },
           3_hours + 1_turns, -1_turns );
    if( own_camp ) {
        camp.add_expansion( "faction_base_farm_0", last, east );
    } else {
        neighbor->add_expansion( "faction_base_farm_0", last, point_rel_omt( -1, 0 ) );
    }
    REQUIRE( camp_board::at_site( last ) == ( own_camp ? &camp : neighbor ) );
    const std::string before = saved( *neighbor );
    const camp_board::content view = camp_board::read( camp );
    for( const mission_kind kind : {
             Camp_Survey_Field, Camp_Survey_Expansion
         } ) {
        CHECK( view.choices( kind, true ).size() == 1 );
        CHECK( view.choices( kind, false ).empty() );
    }
    land.reset_companion_mission();
    building.reset_companion_mission();
    const camp_board::content after = camp_board::read( camp );
    CHECK( after.choices( Camp_Survey_Field, false ).empty() );
    CHECK( after.choices( Camp_Survey_Expansion, false ).empty() );
    CHECK( saved( *neighbor ) == before );
}

TEST_CASE( "camp_board_deadlines_are_checked_for_each_actual_worker", "[camp][camp_board]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &first = test.post( point::east );
    npc &second = test.post( point::south_east );
    const mission_id gather{ Camp_Gather_Materials, "", {}, base_camps::base_dir };
    start( first, test.pos, gather, 3_hours, 0_turns );
    start( second, test.pos, gather, 3_hours - 1_turns, 1_turns );
    CHECK( camp_board::ready( first ) );
    CHECK_FALSE( camp_board::ready( second ) );
    const camp_board::content busy = camp_board::read( camp );
    CHECK( busy.on_site == 0 );
    for( const camp_board::row &item : busy.page( tab::people ) ) {
        CHECK_FALSE( item.can_give );
    }
    CHECK( busy.choices( Camp_Gather_Materials, false ).size() == 1 );
    REQUIRE( busy.choices( Camp_Gather_Materials, true ).size() == 1 );
    const std::string key = busy.choices( Camp_Gather_Materials, true ).front().key;
    CHECK( busy.find( tab::overview, key ) );
    CHECK_FALSE( camp_board::recallable( first ) );
    first.companion_mission_time = calendar::turn - 24_hours + 1_turns;
    CHECK_FALSE( camp_board::recallable( first ) );
    first.companion_mission_time -= 1_turns;
    CHECK( camp_board::recallable( first ) );
    camp.hide_mission( { gather, false } );
    camp.hide_mission( { gather, true } );
    CHECK_FALSE( camp.is_hidden( { gather, true } ) );
    const camp_board::content hidden = camp_board::read( camp );
    CHECK( hidden.choices( Camp_Gather_Materials, false ).empty() );
    CHECK_FALSE( hidden.find( tab::overview, key ) );
    CHECK( hidden.choices( Camp_Gather_Materials, true ).size() == 1 );
    CHECK( hidden.choices( Camp_Emergency_Recall, true ).size() == 1 );
    CHECK( hidden.choices( Camp_Reveal_Mission, false ).size() == 1 );
    calendar::turn += 1_turns;
    CHECK( camp_board::ready( second ) );

    for( const mission_kind kind : {
             Camp_Crafting, Camp_Upgrade, Camp_Plow, Camp_Survey_Expansion,
             Camp_Setup_Hide_Site, Camp_Cut_Logs, Camp_Menial, Camp_Recruiting
         } ) {
        CAPTURE( kind );
        start( first, test.pos, { kind, "", {}, base_camps::base_dir }, 5_days, 1_turns );
        CHECK_FALSE( camp_board::ready( first ) );
        first.companion_mission_time_ret = calendar::turn;
        CHECK_FALSE( camp_board::ready( first ) );
        first.companion_mission_time_ret -= 1_turns;
        CHECK( camp_board::ready( first ) );
    }
    const mission_id relay{ Camp_Relay_Hide_Site, "", {}, base_camps::base_dir };
    start( first, test.pos, relay, 0_turns, 16_minutes );
    const time_point opens = calendar::turn + 3_hours;
    CHECK( camp_board::collection_time( first ) == opens );
    calendar::turn += 16_minutes + 1_turns;
    CHECK_FALSE( camp_board::ready( first ) );
    CHECK( camp_board::read( camp ).choices( Camp_Relay_Hide_Site, true ).empty() );
    calendar::turn = opens - 1_turns;
    CHECK_FALSE( camp_board::ready( first ) );
    calendar::turn += 1_turns;
    CHECK( camp_board::ready( first ) );
    CHECK( camp_board::read( camp ).choices( Camp_Relay_Hide_Site, true ).size() == 1 );
    first.companion_mission_time_ret = calendar::turn_max;
    CHECK_FALSE( camp_board::collection_time( first ) );
    CHECK_FALSE( camp_board::ready( first ) );
    start( first, test.pos, { Camp_Clearcut, "", {}, base_camps::base_dir }, 6_hours - 1_turns,
           -1_turns );
    CHECK_FALSE( camp_board::ready( first ) );
    calendar::turn += 1_turns;
    CHECK( camp_board::ready( first ) );
}

TEST_CASE( "camp_board_temporary_items_leave_real_and_legacy_identities_alone",
           "[camp][camp_board][item_uid]" )
{
    const item real( itype_stick );
    REQUIRE( real.uid().is_valid() );
    const int64_t real_id = real.uid().get_value();
    item loaded;
    const int64_t next = g->assign_item_uid();
    {
        const scoped_item_preview preview;
        const item prop( itype_stick );
        CHECK_FALSE( prop.uid().is_valid() );
        {
            const scoped_item_preview inner;
            CHECK_FALSE( item( real ).uid().is_valid() );
            loaded.deserialize( json_loader::from_string( R"({"typeid":"stick"})" ).get_object() );
        }
        REQUIRE( loaded.uid().is_valid() );
        CHECK( loaded.uid().get_value() == next + 1 );
        CHECK_FALSE( item( itype_stick ).uid().is_valid() );
    }
    const item after( itype_stick );
    CHECK( after.uid().get_value() == next + 2 );
    CHECK( real.uid().get_value() == real_id );
    CHECK( item( real ).uid().get_value() == next + 3 );
}

TEST_CASE( "camp_board_distant_stacks_only_take_item_ids_on_a_confirmed_transfer",
           "[camp][camp_board][item_uid]" )
{
    const int64_t marker = g->assign_item_uid();
    pending_item_uids ids;
    item legacy;
    item second;
    {
        const scoped_item_preview decoding( ids );
        legacy.deserialize( json_loader::from_string( R"({"typeid":"stick"})" ).get_object() );
        second = legacy;
    }
    // Loading an old item can first construct temporary default contents.
    // The persistent counter must stay put regardless of that internal cost.
    REQUIRE( legacy.uid().get_value() > marker );
    REQUIRE( second.uid().get_value() == legacy.uid().get_value() + 1 );
    // The next cold submap must pick up the same private sequence.
    item third;
    {
        const scoped_item_preview decoding( ids );
        third = legacy;
    }
    REQUIRE( third.uid().get_value() == second.uid().get_value() + 1 );

    SECTION( "A cancelled inspection does not spend the IDs" ) {
        CHECK( g->assign_item_uid() == marker + 1 );
    }
    SECTION( "An intervening live allocation prevents a conflicting transfer" ) {
        const item live( itype_stick );
        REQUIRE( live.uid().get_value() == marker + 1 );
        CHECK_FALSE( ids.activate() );
        CHECK( g->assign_item_uid() == marker + 2 );
    }
    SECTION( "An accepted transfer keeps every ID and advances the counter once" ) {
        REQUIRE( ids.activate() );
        CHECK( ids.activate() );
        CHECK( g->assign_item_uid() == third.uid().get_value() + 1 );
    }
}

TEST_CASE( "camp_board_reading_does_not_schedule_patrol_consume_resources_or_clear_alerts",
           "[camp][camp_board][jobs]" )
{
    settlement test;
    npc &worker = test.post( point::east );
    basecamp &camp = test.camp();
    REQUIRE( worker.job.set_task_priority( ACT_MULTIPLE_FISH, 42 ) );
    const time_point expiry = calendar::turn + 10_minutes;
    worker.job.block_job_until( ACT_MULTIPLE_FISH, expiry );
    const time_point scan = worker.last_job_scan;
    const camp_patrol_cache_freshness freshness = camp.get_cached_current_patrol_shift_plan().freshness;
    const int moves = get_avatar().get_moves();
    const time_point now = calendar::turn;
    const std::string random = random_state();
    const std::string state = saved( camp );
    const int64_t item_id = g->assign_item_uid();
    const camp_board::content first = camp_board::read( camp );
    CHECK( saved( camp ) == state );
    CHECK( ( random_state() == random ) );
    const camp_board::content again = camp_board::read( camp );
    CHECK( g->assign_item_uid() == item_id + 1 );
    REQUIRE( first.staff.size() == 1 );
    CHECK( first.on_site == 1 );
    REQUIRE( first.find( tab::overview, "coverage:ACT_MULTIPLE_FISH" ) );
    REQUIRE( again.find( tab::overview, "coverage:ACT_MULTIPLE_FISH" ) );
    CHECK( first.kcal == again.kcal );
    CHECK( first.patrol == again.patrol );
    CHECK( calendar::turn == now );
    CHECK( get_avatar().get_moves() == moves );
    CHECK( worker.last_job_scan == scan );
    CHECK( worker.job.activity_cooldowns.at( ACT_MULTIPLE_FISH.str() ) == expiry );
    CHECK( worker.job.get_priority_of_job( ACT_MULTIPLE_FISH ) == 42 );
    CHECK( camp.get_cached_current_patrol_shift_plan().freshness == freshness );
    CHECK_FALSE( worker.has_camp_patrol_order() );
    CHECK( ( random_state() == random ) );
    CHECK( saved( camp ) == state );
    const tripoint_bub_ms target = test.mid + point::west;
    test.zone( zone_type_FISHING_SPOT, target, "Disabled", false );
    CHECK( camp_board::read( camp ).find( tab::overview, "coverage:ACT_MULTIPLE_FISH" ) );
    test.zone( zone_type_FISHING_SPOT, target, "Dry" );
    CHECK( camp_board::read( camp ).find( tab::overview, "coverage:ACT_MULTIPLE_FISH" ) );
    get_map().ter_set( target, ter_t_water_dp );
    CHECK_FALSE( camp_board::read( camp ).find( tab::overview, "coverage:ACT_MULTIPLE_FISH" ) );
    worker.job.clear_all_priorities();
    const camp_board::content unstaffed = camp_board::read( camp );
    REQUIRE( unstaffed.find( tab::overview, "coverage:ACT_MULTIPLE_FISH" ) );
    CHECK( unstaffed.find( tab::overview, "coverage:ACT_MULTIPLE_FISH" )->run ==
           camp_board::command::coverage );
    zone_manager::get_manager().clear();
    CHECK_FALSE( camp_board::read( camp ).find( tab::overview, "coverage:ACT_MULTIPLE_FISH" ) );
}

TEST_CASE( "camp_board_zone_coverage_uses_each_enabled_local_source_and_its_owner",
           "[camp][camp_board][jobs][zone]" )
{
    const std::map<activity_id, zone_type_id> sources = {
        { ACT_MULTIPLE_BUTCHER, zone_type_LOOT_CORPSE },
        { ACT_MULTIPLE_DISSECT, zone_type_DISSECT },
        { ACT_MULTIPLE_CONSTRUCTION, zone_type_CONSTRUCTION_BLUEPRINT },
        { ACT_MULTIPLE_FARM, zone_type_FARM_PLOT },
        { ACT_MULTIPLE_CHOP_TREES, zone_type_CHOP_TREES },
        { ACT_MULTIPLE_CHOP_PLANKS, zone_type_LOOT_WOOD },
        { ACT_MULTIPLE_FISH, zone_type_FISHING_SPOT },
        { ACT_MULTIPLE_DIS, zone_type_DISASSEMBLE },
        { ACT_VEHICLE_REPAIR, zone_type_VEHICLE_REPAIR },
        { ACT_VEHICLE_DECONSTRUCTION, zone_type_VEHICLE_DECONSTRUCT },
        { ACT_MOVE_LOOT, zone_type_LOOT_UNSORTED },
        { ACT_CAMP_PATROL, zone_type_CAMP_PATROL }
    };
    settlement test;
    npc &worker = test.post( point::east );
    const tripoint_bub_ms target = test.mid + point::west;
    zone_manager &zones = zone_manager::get_manager();
    for( const auto &[duty, zone] : sources ) {
        CAPTURE( duty.str(), zone.str() );
        zones.clear();
        worker.job.clear_all_priorities();
        CHECK( camp_board::duty_zone( duty ) == zone );
        const std::string alert = "coverage:" + duty.str();
        const auto missing = [&]() {
            camp_board::content view;
            view.edit_duties = true;
            camp_board::add_duties( view, test.camp(), camp_board::posted_at( test.pos ) );
            return view.find( tab::overview, alert ) != nullptr;
        };
        CHECK_FALSE( missing() );
        REQUIRE( worker.job.set_task_priority( duty, 3 ) );
        REQUIRE( missing() );
        test.zone( zone, target, "Not ours", true, faction_no_faction );
        test.zone( zone, target, "Unused", false );
        test.zone( zone, tripoint_bub_ms( 1, 1, 0 ), "Distant" );
        CHECK( missing() );
        if( duty == ACT_MULTIPLE_FISH ) {
            get_map().ter_set( target, ter_t_water_dp );
            get_map().ter_set( target + point::north, ter_t_water_dp );
        }
        test.zone( zone, target, "First" );
        test.zone( zone, target + point::north, "Second" );
        CHECK_FALSE( missing() );
        auto own = zones.get_zones( faction_your_followers );
        REQUIRE( own.size() == 4 );
        own[2].get().set_enabled( false );
        zones.cache_data();
        CHECK_FALSE( missing() );
        own[3].get().set_enabled( false );
        zones.cache_data();
        CHECK( missing() );
    }
}

namespace
{
void work_one_turn( npc &worker, const activity_id &duty )
{
    worker.set_moves( 200 );
    REQUIRE( worker.find_job_to_perform() );
    REQUIRE( worker.activity.id() == duty );
    worker.activity.do_turn( worker );
    REQUIRE( worker.job.last_attempt.count( duty ) );
}
} // namespace

TEST_CASE( "camp_board_does_not_assign_the_last_fishers_zone_problem_to_everyone",
           "[camp][camp_board][jobs][zone]" )
{
    settlement test;
    npc &near = test.post( point::east );
    npc &far = test.post( point::west );
    near.name = "Robin East";
    far.name = "Lee West";
    REQUIRE( near.job.set_task_priority( ACT_MULTIPLE_FISH, 4 ) );
    REQUIRE( far.job.set_task_priority( ACT_MULTIPLE_FISH, 9 ) );
    const tripoint_bub_ms spot = test.mid + point( MAX_VIEW_DISTANCE, 0 );
    REQUIRE( get_map().inbounds( spot ) );
    get_map().ter_set( spot, ter_t_grass );
    test.zone( zone_type_FISHING_SPOT, spot );
    const camp_board::content mixed = camp_board::read( test.camp() );
    const auto *dry = mixed.find( tab::overview, "coverage:ACT_MULTIPLE_FISH:water" );
    const auto *absent = mixed.find( tab::overview, "coverage:ACT_MULTIPLE_FISH:absent" );
    REQUIRE( dry );
    REQUIRE( absent );
    CHECK( dry->label.find( near.get_name() ) != std::string::npos );
    CHECK( dry->label.find( far.get_name() ) == std::string::npos );
    CHECK( absent->label.find( far.get_name() ) != std::string::npos );
    CHECK( absent->label.find( near.get_name() ) == std::string::npos );
    CHECK( dry->status != absent->status );
    CHECK( dry->zone == zone_type_FISHING_SPOT );
    get_map().ter_set( spot, ter_t_water_dp );
    const camp_board::content repaired = camp_board::read( test.camp() );
    const auto *remaining = repaired.find( tab::overview, "coverage:ACT_MULTIPLE_FISH" );
    REQUIRE( remaining );
    CHECK( remaining->label == absent->label );
    CHECK( remaining->status == absent->status );
}

TEST_CASE( "camp_board_checks_other_work_sites_before_reporting_a_missing_zone",
           "[camp][camp_board][jobs][zone]" )
{
    settlement test;
    map &here = get_map();
    npc &worker = test.post( point::east );
    const tripoint_bub_ms target = test.mid + point::west;
    SECTION( "Removing a blueprint does not erase work in progress" ) {
        REQUIRE( worker.job.set_task_priority( ACT_MULTIPLE_CONSTRUCTION, 5 ) );
        const std::string alert = "coverage:ACT_MULTIPLE_CONSTRUCTION";
        REQUIRE( camp_board::read( test.camp() ).find( tab::overview, alert ) );
        here.partial_con_set( target, partial_con{} );
        CHECK_FALSE( camp_board::read( test.camp() ).find( tab::overview, alert ) );
        CHECK( here.partial_con_at( target ) );
        here.partial_con_remove_no_vision_for_testing( target );
        CHECK( camp_board::read( test.camp() ).find( tab::overview, alert ) );
    }
    SECTION( "Unsafe water alongside dry tiles is not a missing fishing spot" ) {
        REQUIRE( worker.job.set_task_priority( ACT_MULTIPLE_FISH, 5 ) );
        const std::string alert = "coverage:ACT_MULTIPLE_FISH";
        for( const point &offset : {
                 point::north, point::east, point::south, point::west
             } ) {
            here.ter_set( target + offset, ter_t_grass );
            test.zone( zone_type_FISHING_SPOT, target + offset );
        }
        REQUIRE( camp_board::read( test.camp() ).find( tab::overview, alert ) );
        here.ter_set( target, ter_t_water_dp );
        test.zone( zone_type_FISHING_SPOT, target );
        REQUIRE( here.add_field( target, fd_fire, 1 ) );
        REQUIRE( here.dangerous_field_at( target ) );
        const camp_board::content mixed = camp_board::read( test.camp() );
        CHECK_FALSE( mixed.find( tab::overview, alert ) );
        CHECK( here.dangerous_field_at( target ) );
    }
}

TEST_CASE( "camp_board_observes_real_fishing_scans_without_guessing_who_has_a_rod",
           "[camp][camp_board][jobs][zone]" )
{
    settlement test;
    set_time_to_day();
    map &here = get_map();
    npc &first = test.post( point::east );
    npc &second = test.post( point::north );
    REQUIRE( first.job.set_task_priority( ACT_MULTIPLE_FISH, 1 ) );
    REQUIRE( second.job.set_task_priority( ACT_MULTIPLE_FISH, 1 ) );
    const tripoint_bub_ms water = test.mid + point::north_east;
    const tripoint_abs_ms site = here.get_abs( water );
    here.ter_set( water, ter_t_water_dp );
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0, true );
    test.zone( zone_type_FISHING_SPOT, test.mid + point::west );
    second.set_wielded_item( item( itype_fishing_rod_basic ) );
    work_one_turn( first, ACT_MULTIPLE_FISH );
    CHECK( first.job.last_attempt.at( ACT_MULTIPLE_FISH ).result == camp_work::outcome::no_work );
    CHECK( second.job.last_attempt.empty() );

    // Edit in place. The number of zones, character and origin are unchanged.
    zone_manager &zones = zone_manager::get_manager();
    const std::size_t revision = zones.revision();
    const unsigned int count = zones.size();
    auto entries = zones.get_zones( faction_your_followers );
    const auto match = std::find_if( entries.begin(), entries.end(), []( const auto & entry ) {
        return entry.get().get_type() == zone_type_FISHING_SPOT;
    } );
    REQUIRE( match != entries.end() );
    match->get().set_position( { site, site } );
    CHECK( zones.size() == count );
    CHECK( zones.revision() != revision );
    work_one_turn( first, ACT_MULTIPLE_FISH );
    const camp_work::observation attempt = first.job.last_attempt.at( ACT_MULTIPLE_FISH );
    CHECK( attempt.result == camp_work::outcome::needs_supplies );
    CHECK_FALSE( attempt.missing.empty() );
    const std::string reason = camp_work::last_problem( first, ACT_MULTIPLE_FISH );
    CHECK( reason.find( "fishing" ) != std::string::npos );
    CHECK( reason.find( '\n' ) == std::string::npos );
    CHECK( attempt.location == site );
    CHECK( attempt.when == calendar::turn );
    const std::string report = camp_work::report( first, ACT_MULTIPLE_FISH );
    CHECK( report.find( second.get_name() ) == std::string::npos );
    work_one_turn( second, ACT_MULTIPLE_FISH );
    CHECK( second.job.last_attempt.at( ACT_MULTIPLE_FISH ).result == camp_work::outcome::working );
    CHECK( second.activity.id() == ACT_FISH );
    CHECK( camp_work::report( first, ACT_MULTIPLE_FISH ) == report );

    const int moves = first.get_moves();
    const auto history = first.job.fetch_history;
    const camp_board::content view = camp_board::read( test.camp() );
    const auto *line = view.find( tab::duties, "duty:ACT_MULTIPLE_FISH" );
    REQUIRE( line );
    CHECK( std::any_of( line->notes.begin(), line->notes.end(), [&]( std::string_view note ) {
        return note.find( report ) != std::string::npos;
    } ) );
    CHECK( first.get_moves() == moves );
    CHECK( first.job.fetch_history == history );
    CHECK_FALSE( first.activity );
    first.set_wielded_item( item( itype_fishing_rod_basic ) );
    work_one_turn( first, ACT_MULTIPLE_FISH );
    CHECK( first.job.last_attempt.at( ACT_MULTIPLE_FISH ).result == camp_work::outcome::working );
    CHECK( first.job.last_attempt.at( ACT_MULTIPLE_FISH ).missing.empty() );
    CHECK( first.activity.id() == ACT_FISH );

    std::ostringstream stream;
    JsonOut out( stream );
    first.job.serialize( out );
    first.job.deserialize( json_loader::from_string( stream.str() ) );
    CHECK( first.job.last_attempt.empty() );
    CHECK( first.job.get_priority_of_job( ACT_MULTIPLE_FISH ) == 1 );
    test.camp().remove_assignee( second.getID() );
    CHECK( second.job.last_attempt.empty() );
}

TEST_CASE( "camp_board_counts_real_sources_once_and_drops_moved_or_disabled_ones",
           "[camp][camp_board][zone][inventory]" )
{
    settlement test;
    map &here = get_map();
    zone_manager &mgr = zone_manager::get_manager();
    basecamp &camp = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    const tripoint_bub_ms empty = test.mid + point::north;
    const tripoint_abs_ms moved = here.get_abs( empty );
    item &claimed = here.add_item( shelf, item( itype_pot ) );
    here.add_item( shelf, item( itype_pot ) );
    item drink( itype_bottle_plastic );
    REQUIRE( drink.put_in( item( itype_water_clean, calendar::turn, 2 ),
                           pocket_type::CONTAINER ).success() );
    const std::string contents = item( itype_water_clean ).type_name();
    REQUIRE( drink.tname().find( contents ) != std::string::npos );
    CHECK( camp_board::item_label( drink ).find( contents ) == std::string::npos );
    here.add_item( shelf, drink );
    get_avatar().set_wielded_item( item( itype_pot ) );
    craft_reservation_index::record hold;
    hold.craft_uid = 4242;
    hold.provider_item_uids.push_back( claimed.uid().get_value() );
    hold.expires_at = calendar::turn + 1_hours;
    get_craft_reservations().set( hold );
    on_out_of_scope release( [&]() {
        get_craft_reservations().erase( hold.craft_uid );
    } );
    test.zone( zone_type_CAMP_STORAGE, shelf, "Shelf" );
    test.zone( zone_type_CAMP_STORAGE, shelf, "Tools" );
    test.zone( zone_type_CAMP_FOOD, shelf, "Pantry" );
    test.zone( zone_type_CAMP_STORAGE, shelf, "Disabled", false );
    test.zone( zone_type_CAMP_STORAGE, shelf, "Foreign", true, faction_no_faction );
    camp.form_storage_zones( here, camp.get_bb_pos() );
    CHECK( camp.get_storage_tiles().size() == 1 );
    CHECK_FALSE( camp_board::liquid_storage( camp ) );
    const int moves = get_avatar().get_moves();
    const auto goods = camp_board::stock( camp );
    REQUIRE( goods.size() == 4 );
    int pots = 0;
    int usable = 0;
    int charges = 0;
    for( const camp_board::stock_item &good : goods ) {
        CHECK( good.zones.find( "Shelf" ) != std::string::npos );
        CHECK( good.zones.find( "Tools" ) != std::string::npos );
        CHECK( good.zones.find( "Pantry" ) != std::string::npos );
        CHECK( good.zones.find( "Disabled" ) == std::string::npos );
        CHECK( good.zones.find( "Foreign" ) == std::string::npos );
        if( good.type == itype_pot ) {
            pots += good.amount;
            usable += good.usable;
        } else if( good.type == itype_bottle_plastic ) {
            CHECK( good.name.find( contents ) == std::string::npos );
        } else if( good.type == itype_water_clean ) {
            CHECK( good.charges );
            charges += good.amount;
        }
    }
    CHECK( pots == 2 );
    CHECK( usable == 1 );
    CHECK( charges == 2 );
    CHECK( here.i_at( shelf ).size() == 3 );
    CHECK( get_avatar().get_moves() == moves );

    // A pantry is visible in the search but cannot supply the crafting picker.
    const tripoint_bub_ms pantry = test.mid + point::south;
    test.zone( zone_type_CAMP_FOOD, pantry, "Food only" );
    here.add_item( pantry, item( itype_stick ) );
    const auto expanded = camp_board::stock( camp );
    const auto stick = std::find_if( expanded.begin(),
    expanded.end(), []( const camp_board::stock_item & it ) {
        return it.type == itype_stick;
    } );
    REQUIRE( stick != expanded.end() );
    CHECK_FALSE( stick->usable );
    auto areas = mgr.get_zones( faction_your_followers );
    areas.back().get().set_enabled( false );
    areas[0].get().set_position( { moved, moved } );
    areas[1].get().set_enabled( false );
    areas[2].get().set_enabled( false );
    mgr.cache_data();
    here.furn_set( empty, furn_f_standing_tank );
    camp.form_storage_zones( here, camp.get_bb_pos() );
    CHECK( camp.get_storage_tiles().count( moved ) == 1 );
    CHECK( camp.get_storage_tiles().size() == 1 );
    CHECK( camp_board::liquid_storage( camp ) == empty );
    CHECK( camp_board::stock( camp ).empty() );
    here.add_item( empty, item( itype_water_clean, calendar::turn, 2 ) );
    CHECK_FALSE( camp_board::liquid_storage( camp ) );
    mgr.clear();
    camp.form_storage_zones( here, camp.get_bb_pos() );
    CHECK( camp.get_storage_tiles().empty() );
    CHECK( camp_board::stock( camp ).empty() );
    CHECK( here.i_at( shelf ).size() == 3 );
}

TEST_CASE( "camp_board_food_distribution_keeps_private_contents_and_checks_both_vitamin_choices",
           "[camp][camp_board][zone][food]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    test.zone( zone_type_CAMP_STORAGE, shelf );
    test.zone( zone_type_CAMP_FOOD, shelf );
    const auto food = []() {
        return get_avatar().get_faction()->food_supply().kcal();
    };
    const int before = food();

    SECTION( "a shared bag holding suitable, spoiled and private food" ) {
        item bag( itype_backpack );
        bag.set_owner( faction_your_followers );
        item other( itype_test_100_kcal );
        other.set_owner( faction_tacoma_commune );
        item rotten( itype_test_100_kcal );
        rotten.set_relative_rot( 1.1 );
        REQUIRE( rotten.rotten() );
        REQUIRE( bag.put_in( item( itype_test_100_kcal ), pocket_type::CONTAINER ).success() );
        REQUIRE( bag.put_in( other, pocket_type::CONTAINER ).success() );
        REQUIRE( bag.put_in( rotten, pocket_type::CONTAINER ).success() );
        item &placed = here.add_item( shelf, bag );
        REQUIRE( placed.num_item_stacks() == 3 );
        const auto stock = camp_board::stock( camp );
        CHECK( stock.size() == 3 );
        // A shared bag can be opened to distribute its eligible food, but
        // the crafting picker cannot take that whole bag with private goods.
        CHECK( std::none_of( stock.begin(), stock.end(), []( const camp_board::stock_item & it ) {
            return it.usable;
        } ) );
        camp.form_storage_zones( here, camp.get_bb_pos() );
        CHECK( camp_board::excluded_sources( camp, here ).items.count( &placed ) == 1 );
        CHECK( food() == before );
        CHECK( placed.num_item_stacks() == 3 );
        REQUIRE( camp.distribute_food( true, false ) );
        CHECK( food() == before + 100 );
        CHECK( placed.num_item_stacks() == 2 );
        CHECK( placed.has_item_with( []( const item & it ) {
            return it.get_owner() == faction_tacoma_commune;
        } ) );
        CHECK_FALSE( camp.distribute_food( true, true ) );
        CHECK( food() == before + 100 );
        CHECK( here.i_at( shelf ).size() == 1 );
    }

    SECTION( "a clean drink at exactly zero kcal leaves the bottle behind" ) {
        item bottle( itype_bottle_plastic );
        REQUIRE( bottle.put_in( item( itype_water_clean, calendar::turn, 2 ),
                                pocket_type::CONTAINER ).success() );
        item &placed = here.add_item( shelf, bottle );
        REQUIRE( camp.distribute_food( true, false ) );
        CHECK( food() == before );
        CHECK( placed.empty() );
        CHECK( here.i_at( shelf ).size() == 1 );
    }

    SECTION( "negative energy from byproducts requires the vitamin choice" ) {
        item supplement( itype_test_200_kcal );
        item base( itype_test_500_kcal );
        supplement.components.add( base );
        item byproduct( itype_test_100_kcal );
        byproduct.set_flag( flag_BYPRODUCT );
        for( int i = 0; i < 6; ++i ) {
            supplement.components.add( byproduct );
        }
        const nutrients actual = get_avatar().compute_effective_nutrients( supplement );
        REQUIRE( actual.kcal() == -100 );
        REQUIRE_FALSE( actual.vitamins().empty() );
        here.add_item( shelf, supplement );
        CHECK_FALSE( camp.distribute_food( true, false ) );
        CHECK( food() == before );
        REQUIRE( here.i_at( shelf ).size() == 1 );
        REQUIRE( camp.distribute_food( true, true ) );
        CHECK( food() == before - 100 );
        CHECK( here.i_at( shelf ).empty() );
    }
}

TEST_CASE( "camp_board_recovers_only_a_unique_loaded_board_for_a_legacy_job",
           "[camp][camp_board][craft]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    const tripoint_abs_ms board = camp.get_bb_pos();
    const tripoint_abs_ms corner = project_to<coords::ms>( test.pos );
    const tripoint_bub_ms second = test.mid + point::east;
    REQUIRE( project_to<coords::omt>( here.get_abs( second ) ) == test.pos );
    camp.set_bb_pos( tripoint_abs_ms::zero );
    const std::string before = saved( camp );
    CHECK( camp_board::origin( camp, here ) == board );
    camp.set_by_radio( true );
    REQUIRE( camp.begin_camp_inspection() );
    CHECK( camp_board::origin( camp, camp.get_camp_map() ) == board );
    camp.unload_camp_map();
    camp.set_by_radio( false );
    CHECK( saved( camp ) == before );

    // A contact cannot choose arbitrarily between two boards.
    here.furn_set( second, furn_f_bulletin );
    CHECK( camp_board::origin( camp, here ) == corner );
    here.furn_set( second, furn_f_null );
    here.furn_set( here.get_bub( board ), furn_f_null );
    CHECK( camp_board::origin( camp, here ) == corner );
    CHECK( saved( camp ) == before );
    here.furn_set( here.get_bub( board ), furn_f_bulletin );
    camp.place_results( item( itype_tinder, calendar::turn, 50 ) );
    CHECK( camp.get_bb_pos() == board );
    CHECK( camp.get_dumping_spot() == board + point::north );
    CHECK( here.i_at( test.mid ).size() == 1 );
    here.furn_set( second, furn_f_bulletin );
    CHECK( camp_board::origin( camp, here ) == board );
}

TEST_CASE( "camp_board_delivery_cannot_claim_private_or_reserved_stacks",
           "[camp][camp_board][craft]" )
{
    settlement test;
    map &here = get_map();
    const tripoint_bub_ms shelf = test.mid + point::east;
    test.zone( zone_type_CAMP_STORAGE, shelf );
    item &neighbor = here.add_item( test.mid + point::west, item( itype_hammer ) );
    neighbor.set_owner( faction_tacoma_commune );
    item &personal = here.add_item( shelf, item( itype_tinder, calendar::turn, 37 ) );
    personal.set_owner( faction_tacoma_commune );
    item &held = here.add_item( shelf, item( itype_tinder, calendar::turn, 9 ) );
    held.set_owner( faction_your_followers );
    craft_reservation_index::record hold;
    hold.craft_uid = 4243;
    hold.provider_item_uids.push_back( held.uid().get_value() );
    hold.expires_at = calendar::turn + 1_hours;
    get_craft_reservations().set( hold );
    on_out_of_scope release( [&]() {
        get_craft_reservations().erase( hold.craft_uid );
    } );

    // A second delivery can merge with the first, but neither can change
    // the existing private or reserved stack. A nearby tool is unrelated.
    for( int i = 1; i <= 2; ++i ) {
        test.camp().place_results( item( itype_tinder, calendar::turn, 50 ) );
        CHECK( personal.get_owner() == faction_tacoma_commune );
        CHECK( personal.charges == 37 );
        CHECK( held.charges == 9 );
        CHECK_FALSE( craft_reservation::usable_by_automation( held ) );
        CHECK( neighbor.get_owner() == faction_tacoma_commune );
        const map_stack stack = here.i_at( shelf );
        REQUIRE( stack.size() == 3 );
        CHECK( std::any_of( stack.begin(), stack.end(), [&]( const item & it ) {
            return it.typeId() == itype_tinder && it.get_owner() == faction_your_followers &&
                   it.charges == 50 * i;
        } ) );
    }
}

TEST_CASE( "camp_board_releases_only_required_tools_for_an_actual_craft_attempt",
           "[camp][camp_board][craft]" )
{
    settlement test;
    npc &first = test.post( point::north );
    npc &second = test.post( point::west );
    for( npc *worker : std::array<npc *, 2> { &first, &second } ) {
        worker->set_skill_level( skill_cooking, 3 );
        worker->set_wielded_item( item( itype_hammer ) );
    }
    basecamp &camp = test.camp();
    map &here = get_map();
    const tripoint_bub_ms shelf = test.mid + point::east;
    REQUIRE( here.i_at( shelf ).empty() );
    test.zone( zone_type_CAMP_STORAGE, shelf );
    here.add_item( shelf, item( itype_pot ) );
    here.add_item( shelf, item( itype_cotton_patchwork ) );
    here.add_item( shelf, item( itype_apple ) );
    const int id = camp.queue_crafting_request( *recipe_juice_fresh, 1, first, "craft juice",
                   "juice", first.getID() );
    const int kcal = get_avatar().get_faction()->food_supply().kcal();
    const auto tools = [&]() {
        return static_cast<int>( !!first.get_wielded_item() ) +
               static_cast<int>( !!second.get_wielded_item() );
    };
    const auto try_preparing = [&]() {
        const std::string before = saved( camp );
        CHECK( camp.request_preview( id ).find( "do not cover" ) != std::string::npos );
        CHECK( tools() == 2 );
        CHECK( saved( camp ) == before );
        const mapgen_arguments args;
        basecamp_action_components choice( *recipe_juice_fresh, args, 1, camp );
        std::vector<std::string> notes;
        const basecamp_action_components::selection result = choice.choose_components( &notes );
        CHECK( get_avatar().get_faction()->food_supply().kcal() == kcal );
        CHECK_FALSE( first.has_companion_mission() );
        CHECK_FALSE( second.has_companion_mission() );
        return std::make_pair( result, notes.size() );
    };
    SECTION( "A missing ingredient leaves both tools alone" ) {
        const auto result = try_preparing();
        CHECK( result.first == basecamp_action_components::selection::unavailable );
        CHECK( result.second == 0 );
        CHECK( tools() == 2 );
    }
    SECTION( "With enough fruit exactly one real tool is released" ) {
        here.add_item( shelf, item( itype_apple ) );
        const auto result = try_preparing();
        CHECK( result.first == basecamp_action_components::selection::chosen );
        CHECK( result.second == 1 );
        CHECK( tools() == 1 );
        CHECK( here.i_at( shelf ).size() == 5 );
        CHECK( camp.request_preview( id ).find( "meet the requirements" ) != std::string::npos );
    }
    SECTION( "Another faction and a live reservation cannot lend their tools" ) {
        here.add_item( shelf, item( itype_apple ) );
        first.get_wielded_item()->set_owner( faction_tacoma_commune );
        craft_reservation_index::record hold;
        hold.craft_uid = 4244;
        hold.provider_item_uids.push_back( second.get_wielded_item()->uid().get_value() );
        hold.expires_at = calendar::turn + 1_hours;
        get_craft_reservations().set( hold );
        on_out_of_scope release( [&]() {
            get_craft_reservations().erase( hold.craft_uid );
        } );
        const auto result = try_preparing();
        CHECK( result.first == basecamp_action_components::selection::unavailable );
        CHECK( result.second == 0 );
        CHECK( tools() == 2 );
    }
}

TEST_CASE( "camp_board_vehicle_cargo_and_the_ground_under_it_have_separate_memberships",
           "[camp][camp_board][zone][vehicle]" )
{
    settlement test;
    map &here = get_map();
    const tripoint_bub_ms bay = test.mid + point::east;
    const tripoint_abs_ms where = here.get_abs( bay );
    here.ter_set( bay, ter_t_floor );
    here.add_item( bay, item( itype_rock ) );
    vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart, bay, 0_degrees,
                                      0, veh_spawn_status::UNDAMAGED );
    REQUIRE( cart );
    cart->set_owner( get_avatar() );
    auto cargo = here.veh_at( bay ).cargo();
    REQUIRE( cargo );
    REQUIRE( cart->add_item( here, cargo->part(), item( itype_pockknife ) ) );
    zone_manager::get_manager().add( "Cart", zone_type_CAMP_STORAGE, faction_your_followers, false,
                                     true, where, where, nullptr,
                                     true );
    const auto goods = camp_board::stock( test.camp() );
    REQUIRE( goods.size() == 1 );
    CHECK( goods.front().type == itype_pockknife );
    CHECK( goods.front().zones.find( "Cart" ) != std::string::npos );
    CHECK( here.i_at( bay ).size() == 1 );
    CHECK( cargo->items().size() == 1 );
    basecamp &camp = test.camp();
    camp.set_by_radio( true );
    CHECK( camp_board::stock( camp ).empty() );
    REQUIRE( camp.begin_camp_inspection() );
    map &remote = camp.get_camp_map();
    REQUIRE( &remote != &here );
    REQUIRE( remote.veh_at( remote.get_bub( where ) ).cargo() );
    camp_board::refresh_sources( camp, remote, camp_board::origin( camp, remote ) );
    CHECK( camp.get_storage_tiles().count( where ) == 1 );
    const crafting_source_exclusions excluded = camp_board::excluded_sources( camp, remote );
    CHECK( excluded.items.count( &*here.i_at( bay ).begin() ) == 1 );
    CHECK( excluded.items.count( &*cargo->items().begin() ) == 0 );
    camp.unload_camp_map();
    camp.set_by_radio( false );
    CHECK( here.i_at( bay ).size() == 1 );
    CHECK( cargo->items().size() == 1 );
}

TEST_CASE( "camp_board_charged_tools_debit_only_the_power_offered_by_storage",
           "[camp][camp_board][craft][vehicle]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    here.ter_set( shelf, ter_t_floor );
    test.zone( zone_type_CAMP_STORAGE, shelf );
    here.add_item( shelf, item( itype_2x4 ) );
    item iron( itype_soldering_iron_portable );
    REQUIRE( iron.put_in( item( itype_battery_ups ), pocket_type::MOD ).success() );
    here.add_item( shelf, iron );

    item ups( itype_UPS_off );
    item cell( ups.magazine_default() );
    cell.ammo_set( cell.ammo_default(), 50 );
    REQUIRE( ups.put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
    item &private_supply = here.add_item( shelf, ups );
    private_supply.set_owner( faction_tacoma_commune );
    const recipe &making = *recipe_cudgel_test_charged_fast_stepless;
    const mapgen_arguments args;
    camp_board::read( camp );
    basecamp_action_components unavailable( making, args, 1, camp );
    CHECK( unavailable.choose_components() == basecamp_action_components::selection::unavailable );

    item *public_supply = nullptr;
    SECTION( "A loose power supply next to a private one" ) {
        public_supply = &here.add_item( shelf, ups );
    }
    SECTION( "A power supply inside a pack" ) {
        item pack( itype_backpack );
        REQUIRE( pack.put_in( ups, pocket_type::CONTAINER ).success() );
        public_supply = &here.add_item( shelf, pack ).only_item();
    }
    SECTION( "A power supply inside designated vehicle storage" ) {
        const tripoint_bub_ms bay = test.mid + point::west;
        const tripoint_abs_ms where = here.get_abs( bay );
        here.ter_set( bay, ter_t_floor );
        vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart, bay, 0_degrees,
                                          0, veh_spawn_status::UNDAMAGED );
        REQUIRE( cart );
        cart->set_owner( get_avatar() );
        const auto cargo = here.veh_at( bay ).cargo();
        REQUIRE( cargo );
        REQUIRE( cart->add_item( here, cargo->part(), ups ) );
        public_supply = &*cargo->items().begin();
        zone_manager::get_manager().add( "Cart", zone_type_CAMP_STORAGE, faction_your_followers, false,
                                         true, where, where, nullptr, true );
    }
    REQUIRE( public_supply );
    camp_board::read( camp );
    basecamp_action_components order( making, args, 1, camp );
    REQUIRE( order.choose_components() == basecamp_action_components::selection::chosen );
    REQUIRE( order.prepare_to_consume() );
    REQUIRE( private_supply.ammo_remaining() == 50 );
    REQUIRE( public_supply->ammo_remaining() == 50 );
    order.consume_components();
    CHECK( private_supply.ammo_remaining() == 50 );
    CHECK( public_supply->ammo_remaining() == 20 );
}

TEST_CASE( "camp_board_a_facility_must_not_consume_someone_elses_fuel",
           "[camp][camp_board][craft]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    test.zone( zone_type_CAMP_STORAGE, shelf );
    here.furn_set( shelf, furn_test_f_reserve_charged );
    item &private_cell = here.add_item( shelf, item( itype_battery, calendar::turn, 100 ) );
    private_cell.set_owner( faction_tacoma_commune );
    camp_board::read( camp );
    const auto fuel = [&]() {
        temp_crafting_inventory stock;
        stock.form_from_zone( here, camp.get_storage_tiles(), nullptr,
                              camp_board::excluded_sources( camp, here ) );
        return stock.charges_of( itype_test_reserve_pseudo_kiln_charged );
    };
    CHECK( fuel() == 0 );
    item &public_cell = here.add_item( shelf, item( itype_battery, calendar::turn, 80 ) );
    REQUIRE( here.i_at( shelf ).size() == 2 );
    CHECK( fuel() == 80 );
    const comp_selection<tool_comp> kiln{ usage_from::map,
                                          tool_comp( itype_test_reserve_pseudo_kiln_charged, 30 ) };
    get_avatar().consume_tools( here, kiln, 1, std::vector<tripoint_bub_ms> { shelf }, &camp );
    CHECK( private_cell.charges == 100 );
    CHECK( public_cell.charges == 50 );
    CHECK( fuel() == 50 );
}

TEST_CASE( "camp_board_checks_the_vehicle_owner_before_using_its_tank",
           "[camp][camp_board][craft][vehicle]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    const tripoint_bub_ms tap = test.mid + point( 12, 0 );
    vehicle *rv = here.add_vehicle( vehicle_prototype_test_rv, tap, 0_degrees, 0,
                                    veh_spawn_status::UNDAMAGED );
    REQUIRE( rv );
    REQUIRE( rv->install_part( here, point_rel_ms::zero, vpart_water_faucet ) >= 0 );
    int charges = 50;
    for( const vpart_reference &tank : rv->get_avail_parts( VPFLAG_FLUIDTANK ) ) {
        tank.part().ammo_set( itype_water_clean, charges );
        charges = 0;
    }
    REQUIRE( rv->fuel_left( here, itype_water_clean ) == 50 );
    test.zone( zone_type_CAMP_STORAGE, tap );
    camp_board::read( camp );
    const auto draw = [&]( int expected ) {
        const crafting_source_exclusions excluded = camp_board::excluded_sources( camp, here );
        temp_crafting_inventory stock;
        stock.form_from_zone( here, camp.get_storage_tiles(), nullptr, excluded );
        CHECK( stock.charges_of( itype_water_clean ) == expected );
        const comp_selection<item_comp> choice{ usage_from::map, item_comp( itype_water_clean, 5 ) };
        const auto taken = get_avatar().consume_items( here, choice, 1, return_true<item>, { tap },
                           false, true, &excluded );
        const int used = expected ? 5 : 0;
        CHECK( static_cast<int>( taken.size() ) == ( used > 0 ? 1 : 0 ) );
        CHECK( rv->fuel_left( here, itype_water_clean ) == 50 - used );
    };
    rv->set_owner( faction_tacoma_commune );
    draw( 0 );
    rv->set_owner( get_avatar() );
    draw( 50 );
}

TEST_CASE( "camp_board_remote_liquid_requires_a_container_on_the_camp_map",
           "[camp][camp_board][craft][map]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    here.ter_set( shelf, ter_t_floor );
    here.furn_set( shelf, furn_f_null );
    here.add_item( shelf, item( itype_water_clean, calendar::turn, 50 ) );
    REQUIRE( here.i_at( shelf ).size() == 1 );
    camp.set_by_radio( true );
    on_out_of_scope close( [&]() {
        camp.unload_camp_map();
        camp.set_by_radio( false );
    } );
    REQUIRE( camp.begin_camp_inspection() );
    map &remote = camp.get_camp_map();
    const tripoint_bub_ms source = remote.get_bub( here.get_abs( shelf ) );
    REQUIRE( source != shelf );
    REQUIRE( here.inbounds( source ) );
    REQUIRE( remote.inbounds( source ) );
    // The same local coordinates identify two different world squares.
    here.furn_set( source, furn_f_standing_tank );
    int qty = 30;
    CHECK( remote.use_charges( { source }, itype_water_clean, qty ).empty() );
    CHECK( qty == 30 );
    CHECK( here.i_at( shelf ).begin()->charges == 50 );
    here.furn_set( source, furn_f_null );
    here.furn_set( shelf, furn_f_standing_tank );
    qty = 30;
    CHECK_FALSE( remote.use_charges( { source }, itype_water_clean, qty ).empty() );
    CHECK( qty == 0 );
    REQUIRE( here.i_at( shelf ).size() == 1 );
    CHECK( here.i_at( shelf ).begin()->charges == 20 );
}

TEST_CASE( "camp_board_local_and_radio_handoffs_recheck_the_chosen_component_and_tool",
           "[camp][camp_board][craft]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    test.zone( zone_type_CAMP_STORAGE, shelf );
    here.add_item( shelf, item( itype_stick ) );
    here.add_item( shelf, item( itype_pockknife ) );
    const int kcal = camp.get_owner()->food_supply().kcal();
    const bool remote = GENERATE( true, false );
    CAPTURE( remote );
    camp.set_by_radio( remote );
    on_out_of_scope close( [&]() {
        camp.unload_camp_map();
        camp.set_by_radio( false );
    } );
    if( remote ) {
        REQUIRE( camp.begin_camp_inspection() );
    }
    camp_board::read( camp );
    const mapgen_arguments arguments;
    basecamp_action_components choice( *recipe_tinder, arguments, 1, camp );
    REQUIRE( choice.choose_components() == basecamp_action_components::selection::chosen );
    REQUIRE( here.i_at( shelf ).size() == 2 );
    SECTION( "A different feasible ingredient is not the selected one" ) {
        here.i_clear( shelf );
        here.add_item( shelf, item( itype_2x4 ) );
        here.add_item( shelf, item( itype_pockknife ) );
        CHECK_FALSE( choice.prepare_to_consume() );
        CHECK( here.i_at( shelf ).size() == 2 );
        basecamp_action_components replacement( *recipe_tinder, arguments, 1, camp );
        CHECK( replacement.choose_components() == basecamp_action_components::selection::chosen );
    }
    SECTION( "Losing the quality cancels before launch" ) {
        here.i_clear( shelf );
        here.add_item( shelf, item( itype_stick ) );
        CHECK_FALSE( choice.prepare_to_consume() );
        CHECK( here.i_at( shelf ).size() == 1 );
    }
    SECTION( "A carried replacement cannot cover a missing camp component" ) {
        here.i_clear( shelf );
        here.add_item( shelf, item( itype_pockknife ) );
        get_avatar().set_wielded_item( item( itype_stick ) );
        CHECK_FALSE( choice.prepare_to_consume() );
        CHECK( get_avatar().has_amount( itype_stick, 1 ) );
        CHECK( here.i_at( shelf ).size() == 1 );
    }
    SECTION( "A confirmed selection consumes the camp stick and leaves the knife" ) {
        REQUIRE( choice.prepare_to_consume() );
        choice.consume_components();
        REQUIRE( here.i_at( shelf ).size() == 1 );
        CHECK( here.i_at( shelf ).begin()->typeId() == itype_pockknife );
    }
    CHECK( camp.get_owner()->food_supply().kcal() == kcal );
    CHECK( camp.requests().empty() );
}

TEST_CASE( "camp_board_keeps_the_crafters_personal_ingredient_separate_from_camp_stock",
           "[camp][camp_board][craft]" )
{
    settlement test;
    map &here = get_map();
    avatar &you = get_avatar();
    basecamp &camp = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    test.zone( zone_type_CAMP_STORAGE, shelf );
    here.add_item( shelf, item( itype_pockknife ) );
    here.add_item( shelf, item( itype_stick ) );
    you.set_wielded_item( item( itype_stick ) );
    REQUIRE( you.has_amount( itype_stick, 1 ) );

    // The local picker prefers the carried stick. It cannot change the
    // selected source during the final check, even for an identical item.
    camp_board::read( camp );
    const mapgen_arguments arguments;
    basecamp_action_components choice( *recipe_tinder, arguments, 1, camp );
    REQUIRE( choice.choose_components() == basecamp_action_components::selection::chosen );
    SECTION( "No substitution from storage after losing the personal item" ) {
        you.set_wielded_item( item() );
        CHECK_FALSE( choice.prepare_to_consume() );
    }
    SECTION( "Only the personal item is consumed" ) {
        REQUIRE( choice.prepare_to_consume() );
        choice.consume_components();
        CHECK_FALSE( you.has_amount( itype_stick, 1 ) );
    }
    CHECK( here.i_at( shelf ).size() == 2 );
}

TEST_CASE( "camp_board_order_rechecks_materials_and_consumes_only_the_selected_zone",
           "[camp][camp_board][craft][vehicle]" )
{
    settlement test;
    map &here = get_map();
    npc &worker = test.post( point::west );
    basecamp &camp = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    here.ter_set( shelf, ter_t_floor );
    test.zone( zone_type_CAMP_STORAGE, shelf, "Floor only" );
    here.add_item( shelf, item( itype_pockknife ) );
    vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart, shelf, 0_degrees,
                                      0, veh_spawn_status::UNDAMAGED );
    REQUIRE( cart );
    cart->set_owner( get_avatar() );
    const auto cargo = here.veh_at( shelf ).cargo();
    REQUIRE( cargo );
    REQUIRE( cart->add_item( here, cargo->part(), item( itype_stick ) ) );
    REQUIRE( cargo->items().size() == 1 );
    const int64_t id = cargo->items().begin()->uid().get_value();
    const int order = camp.queue_crafting_request( *recipe_tinder, 1, worker, "craft tinder",
                      "tinder", worker.getID() );
    REQUIRE( order > 0 );
    const std::string before = saved( camp );
    const int64_t next = g->assign_item_uid();
    const std::string rng = random_state();
    const std::string shortfall = camp.request_preview( order );
    CHECK( g->assign_item_uid() == next + 1 );
    CHECK( ( random_state() == rng ) );
    REQUIRE( shortfall.find( "do not cover" ) != std::string::npos );
    item private_stick( itype_stick );
    private_stick.set_owner( faction_tacoma_commune );
    here.add_item( shelf, private_stick );
    CHECK( camp.request_preview( order ) == shortfall );
    here.add_item( shelf, item( itype_stick ) );
    const std::string sufficient = camp.request_preview( order );
    CHECK( sufficient.find( "meet the requirements" ) != std::string::npos );
    CHECK( saved( camp ) == before );
    REQUIRE( here.i_at( shelf ).size() == 3 );

    // A real component choice followed by the normal handoff. The engine
    // searches a vehicle before the ground on the same square.
    const mapgen_arguments arguments;
    basecamp_action_components chosen( *recipe_tinder, arguments, 1, camp );
    REQUIRE( chosen.choose_components() == basecamp_action_components::selection::chosen );
    chosen.consume_components();
    REQUIRE( cargo->items().size() == 1 );
    CHECK( cargo->items().begin()->uid().get_value() == id );
    REQUIRE( here.i_at( shelf ).size() == 2 );
    const map_stack remaining = here.i_at( shelf );
    CHECK( std::any_of( remaining.begin(), remaining.end(), [&]( const item & it ) {
        return it.typeId() == itype_stick && it.get_owner() == faction_tacoma_commune;
    } ) );
    CHECK( camp.request_preview( order ) == shortfall );
    CHECK( camp.requests().front().status == "awaiting_approval" );
}

TEST_CASE( "camp_board_blocked_order_keeps_all_reasons_and_identifies_the_preferred_worker",
           "[camp][camp_board][craft]" )
{
    settlement test;
    npc &listener = test.post( point::north );
    npc &preferred = test.post( point::east );
    listener.name = "Robin Brook";
    preferred.name = "Willow Ford";
    basecamp &camp = test.camp();
    const int id = camp.queue_crafting_request( *recipe_tinder, 1, preferred, "craft tinder", "tinder",
                   listener.getID() );
    const mission_id visit{ Camp_Gather_Materials, "", {}, base_camps::base_dir };
    start( listener, test.pos, visit, 2_hours, 1_hours );
    start( preferred, test.pos, visit, 1_hours, 2_hours );
    const int food = get_avatar().get_faction()->food_supply().kcal();
    REQUIRE_FALSE( camp.approve_crafting_request( id ) );
    const camp_board::content board = camp_board::read( camp );
    const auto *alert = board.find( tab::overview, "request:" + std::to_string( id ) + ":blocked" );
    REQUIRE( alert );
    CHECK( alert->status.find( preferred.get_name() ) != std::string::npos );
    CHECK( alert->detail.find( listener.get_name() ) != std::string::npos );
    CHECK( alert->detail.find( preferred.get_name() ) != std::string::npos );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == food );
    CHECK( listener.get_companion_mission().miss_id.id == Camp_Gather_Materials );
    CHECK( preferred.get_companion_mission().miss_id.id == Camp_Gather_Materials );
}

TEST_CASE( "camp_board_distinguishes_the_listener_preference_and_substitute_with_one_name",
           "[camp][camp_board][craft]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &listener = test.post( point::north );
    npc &preferred = test.post( point::east );
    listener.name = preferred.name = "Robin Brook";
    listener.set_skill_level( recipe_tinder->skill_used, 3 );
    const std::string first = "(" + std::to_string( listener.getID().get_value() ) + ") " +
                              listener.name;
    const std::string second = "(" + std::to_string( preferred.getID().get_value() ) + ") " +
                               preferred.name;
    const int id = camp.queue_crafting_request( *recipe_tinder, 1, preferred, "craft tinder", "tinder",
                   listener.getID() );
    const mission_id visit{ Camp_Gather_Materials, "", {}, base_camps::base_dir };
    start( preferred, test.pos, visit, 4_hours, -1_turns );
    const std::string before = saved( camp );
    const std::string preview = camp.request_preview( id );
    CAPTURE( preview );
    CHECK( preview.find( "Heard by: " + first ) != std::string::npos );
    CHECK( preview.find( "Preferred worker: " + second ) != std::string::npos );
    CHECK( preview.find( first + " •", preview.find( "Current check" ) ) != std::string::npos );
    CHECK( saved( camp ) == before );
    const camp_board::content live = camp_board::read( camp );
    const camp_board::rows offers = live.choices( Camp_Gather_Materials, true );
    REQUIRE( offers.size() == 1 );
    const auto *alert = live.find( tab::overview, offers.front().key );
    REQUIRE( alert );
    CHECK( alert->label.find( second ) != std::string::npos );
    CHECK( alert->detail.find( second ) != std::string::npos );

    start( listener, test.pos, visit, 1_hours, 2_hours );
    REQUIRE_FALSE( camp.approve_crafting_request( id ) );
    const auto &reasons = camp.requests().front().blockers;
    REQUIRE( reasons.size() == 2 );
    CHECK( reasons[0].find( second ) != std::string::npos );
    CHECK( reasons[1].find( first ) != std::string::npos );
}

TEST_CASE( "camp_board_recipe_picker_reads_live_posts_without_validating_the_roster",
           "[camp][camp_board][craft]" )
{
    settlement test;
    basecamp &camp = test.camp();
    const auto provided = camp.recipe_deck_all();
    npc &worker = test.post( point::east );
    worker.set_skill_level( skill_cooking, 5 );
    worker.learn_recipe( &*recipe_juice_fresh, true );
    const auto combined = camp.recipe_deck_all();
    REQUIRE( combined.count( recipe_juice_fresh ) == 1 );
    REQUIRE( combined.size() > provided.size() );

    // A transfer can precede the next simulation update of assigned_npcs.
    worker.assigned_camp = test.pos + point_rel_omt( 3, 0 );
    const std::string before = saved( camp );
    CHECK( ( camp.recipe_deck_all() == provided ) );
    CHECK( saved( camp ) == before );
    REQUIRE( worker.assigned_camp == test.pos + point_rel_omt( 3, 0 ) );

    // Conversely, after a load the post can precede the cached roster.
    camp.validate_assignees();
    worker.assigned_camp = test.pos;
    CHECK( ( camp.recipe_deck_all() == combined ) );
}

TEST_CASE( "camp_board_queue_preserves_provider_and_keeps_review_passive",
           "[camp][camp_board][craft]" )
{
    settlement test;
    set_time_to_day();
    npc &listener = test.post( point::east );
    npc &crafter = test.post( point::north );
    basecamp &camp = test.camp();
    REQUIRE( recipe_tinder.is_valid() );
    const point_rel_omt east{ 1, 0 };
    mission_id provider{ Camp_Crafting, recipe_tinder.str(), {}, east };
    provider.mapgen_args.map.emplace( "material", cata_variant( std::string( "oak" ) ) );
    const int id = camp.queue_crafting_request( *recipe_tinder, 2, crafter, "two batches of tinder",
                   "tinder", listener.getID(), provider );
    REQUIRE( id == 1 );
    REQUIRE( camp.requests().size() == 1 );
    const camp_llm_request &request = camp.requests().front();
    REQUIRE( request.requested_mission );
    CHECK( is_equal( *request.requested_mission, provider ) );
    CHECK( request.heard_by_npc_id == listener.getID() );
    CHECK( request.preferred_worker_npc_id == crafter.getID() );
    CHECK( request.status == "awaiting_approval" );
    CHECK_FALSE( request.assigned_worker_npc_id.is_valid() );
    CHECK( request.assigned_worker_name.empty() );
    CHECK( request.active_mission_id.id == No_Mission );
    const int food = get_avatar().get_faction()->food_supply().kcal();
    const std::string before = saved( camp );
    CHECK_FALSE( camp.request_preview( id ).empty() );
    CHECK_FALSE( camp.request_preview( id ).empty() );
    CHECK_FALSE( camp.clear_camp_request( id ) );
    CHECK_FALSE( camp.receive_crafting_request( id ) );
    CHECK( camp.repin_crafting_request( id ) == 0 );
    CHECK( saved( camp ) == before );
    CHECK_FALSE( camp.approve_crafting_request( id ) );
    CHECK( request.status == "blocked" );
    CHECK_FALSE( request.blockers.empty() );
    CHECK_FALSE( crafter.has_companion_mission() );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == food );
    basecamp loaded;
    loaded.deserialize( json_loader::from_string( saved( camp ) ).get_object() );
    REQUIRE( loaded.requests().size() == 1 );
    const auto &restored = loaded.requests()[0];
    REQUIRE( restored.requested_mission );
    CHECK( is_equal( *restored.requested_mission, provider ) );
    CHECK( restored.status == "blocked" );
    CHECK( restored.requested_count == 2 );
    CHECK( restored.heard_by_npc_id == listener.getID() );
    CHECK( restored.preferred_worker_npc_id == crafter.getID() );
    CHECK( restored.notes.size() == request.notes.size() );
    REQUIRE( camp.handle_heard_camp_request( listener, "cancel request #1" ) );
    CHECK( request.status == "cancelled" );
    const int again = camp.repin_crafting_request( id );
    REQUIRE( again == 2 );
    const auto &next = camp.requests().back();
    CHECK( next.status == "awaiting_approval" );
    CHECK( next.approval_state == "waiting_player" );
    CHECK( next.active_mission_id.id == No_Mission );
    CHECK( next.requested_count == 2 );
    REQUIRE( next.requested_mission );
    CHECK( is_equal( *next.requested_mission, provider ) );
    CHECK_FALSE( camp.clear_camp_request( again ) );
    CHECK( camp.clear_camp_request( id ) );
    CHECK_FALSE( camp.clear_camp_request( id ) );
    REQUIRE( camp.requests().size() == 1 );
    CHECK( camp.requests()[0].request_id == again );
    crafter.assigned_camp = tripoint_abs_omt( test.pos.xy(), test.pos.z() + 1 );
    CHECK_FALSE( camp.handle_heard_camp_request( crafter, "cancel request #2" ) );
    CHECK( camp.requests()[0].status == "awaiting_approval" );
}

TEST_CASE( "camp_board_collects_identical_orders_by_worker_in_either_surface_once",
           "[camp][camp_board][craft]" )
{
    settlement test;
    set_time_to_day();
    test.zone( zone_type_CAMP_STORAGE, test.mid + point::west );
    basecamp &camp = test.camp();
    npc &first = test.post( point::east );
    npc &second = test.post( point::north );
    first.name = second.name = "Robin Brook";
    const mission_id work{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    start( first, test.pos, work, 5_minutes, -1_turns );
    start( second, test.pos, work, 4_minutes, 0_turns );
    const int first_id = camp.add_crafting_request( *recipe_tinder, 1, work, first );
    const int second_id = camp.add_crafting_request( *recipe_tinder, 2, work, second );
    first.companion_mission_inv.insert( item( recipe_tinder->result(), calendar::turn, 50 ) );
    second.companion_mission_inv.insert( item( recipe_tinder->result(), calendar::turn, 100 ) );
    REQUIRE( first_id != second_id );
    CHECK( camp.can_settle_craft( first, first_id ) );
    CHECK_FALSE( camp.can_settle_craft( first, second_id ) );
    CHECK_FALSE( camp.can_settle_craft( second, first_id ) );
    CHECK( camp.can_settle_craft( second, second_id ) );
    const auto count = [&]() {
        int charges = 0;
        for( const camp_board::stock_item &good : camp_board::stock( camp ) ) {
            if( good.type == recipe_tinder->result() ) {
                charges += good.amount;
            }
        }
        return charges;
    };
    REQUIRE( count() == 0 );
    const std::string before = saved( camp );
    CHECK_FALSE( camp.receive_crafting_request( second_id ) );
    CHECK_FALSE( camp.clear_camp_request( first_id ) );
    CHECK( saved( camp ) == before );
    const camp_board::content live = camp_board::read( camp );
    const camp_board::rows offers = live.choices( Camp_Crafting, true );
    REQUIRE( offers.size() == 1 );
    CHECK( is_equal( offers.front().mission.id, work ) );
    const auto *alert = live.find( tab::overview, offers.front().key );
    REQUIRE( alert );
    const std::string first_number = "(" + std::to_string( first.getID().get_value() ) + ")";
    const std::string second_number = "(" + std::to_string( second.getID().get_value() ) + ")";
    CHECK( alert->label.find( first_number ) != std::string::npos );
    CHECK( alert->label.find( second_number ) == std::string::npos );
    CHECK( alert->detail.find( "(#" + std::to_string( first_id ) + ")" ) != std::string::npos );
    REQUIRE( live.staff.size() == 2 );
    CHECK( live.staff[0].name != live.staff[1].name );
    // A compact Duties column has only eleven cells before truncation.
    // The part that distinguishes two workers must survive that cut.
    for( const camp_board::member &member : live.staff ) {
        CHECK( member.name.find( "(" + std::to_string( member.id.get_value() ) + ")" ) == 0 );
    }
    CHECK( std::any_of( live.page( tab::overview ).begin(), live.page( tab::overview ).end(),
    [&]( const camp_board::row & r ) {
        return r.person == second.getID() && r.label.find( second_number ) != std::string::npos &&
               r.group.find( "(#" + std::to_string( second_id ) + ")" ) != std::string::npos;
    } ) );
    SECTION( "Stores first" ) {
        CHECK( camp.receive_crafting_request( first_id ) );
        CHECK_FALSE( camp.receive_crafting_request( first_id ) );
    }
    SECTION( "Missions first" ) {
        CHECK( camp.handle_mission( offers.front().mission ) );
        CHECK_FALSE( camp.receive_crafting_request( first_id ) );
    }
    REQUIRE( camp.requests().size() == 2 );
    CHECK( camp.requests()[0].status == "completed" );
    CHECK( camp.requests()[0].active_mission_id.id == No_Mission );
    CHECK( camp.requests()[1].status == "in_progress" );
    CHECK( first.companion_mission_inv.empty() );
    CHECK_FALSE( first.has_companion_mission() );
    CHECK( second.has_companion_mission() );
    CHECK( count() == 50 );
    CHECK_FALSE( camp.receive_crafting_request( second_id ) );
    calendar::turn += 1_turns;
    CHECK( camp.receive_crafting_request( second_id ) );
    CHECK( count() == 150 );
    const int food = get_avatar().get_faction()->food_supply().kcal();
    CHECK_FALSE( camp.receive_crafting_request( second_id ) );
    CHECK_FALSE( camp.receive_crafting_request( first_id ) );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == food );
    CHECK( count() == 150 );
    CHECK( camp.requests()[1].status == "completed" );
    CHECK( camp_board::read( camp ).choices( Camp_Crafting, true ).empty() );
}

TEST_CASE( "camp_board_waits_for_room_for_the_entire_craft_before_receipt",
           "[camp][camp_board][craft]" )
{
    settlement test;
    map &here = get_map();
    const tripoint_bub_ms shelf = test.mid + point( -8, -8 );
    test.zone( zone_type_CAMP_STORAGE, shelf );
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    const mission_id work{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    start( worker, test.pos, work, 5_minutes, -1_turns );
    const int id = camp.add_crafting_request( *recipe_tinder, 1, work, worker );
    worker.companion_mission_inv.insert( item( itype_tinder, calendar::turn, 50 ) );
    const int food = camp.get_owner()->food_supply().kcal();
    const std::string before = saved( camp );
    for( const tripoint_bub_ms &pt : here.points_in_radius( shelf, 3 ) ) {
        here.ter_set( pt, ter_t_wall );
    }
    camp_board::cursor focus;
    SECTION( "A storage zone on impassable terrain is moved after dispatch" ) {
        REQUIRE( worker.job.set_task_priority( ACT_CAMP_PATROL, 1 ) );
        const int64_t item_id = g->assign_item_uid();
        const camp_board::content view = camp_board::read( camp );
        CHECK( g->assign_item_uid() == item_id + 1 );
        CHECK( view.choices( Camp_Crafting, true ).empty() );
        const camp_board::rows &missions = view.page( tab::missions );
        const auto offer = std::find_if( missions.begin(), missions.end(), []( const auto & r ) {
            return r.mission.ret && r.mission.id.id == Camp_Crafting;
        } );
        REQUIRE( offer != missions.end() );
        CHECK_FALSE( offer->enabled );
        CHECK( offer->detail.find( "storage" ) != std::string::npos );
        CHECK( offer->detail.find( "Delivery blocked" ) != std::string::npos );
        CHECK( offer->detail.find( "Ready" ) == std::string::npos );
        REQUIRE( offer->detail.find( worker.get_name() ) != std::string::npos );
        CHECK( offer->detail.find( worker.get_name() ) == offer->detail.rfind( worker.get_name() ) );
        const camp_board::rows &alerts = view.page( tab::overview );
        const auto warning = std::find_if( alerts.begin(), alerts.end(), [&]( const auto & r ) {
            return r.run == camp_board::command::zone && r.zone == zone_type_CAMP_STORAGE &&
                   r.person == worker.getID();
        } );
        REQUIRE( warning != alerts.end() );
        focus.key = warning->key;
        focus.refresh( alerts );
        REQUIRE( focus.index > 0 );
        CHECK_FALSE( camp.receive_crafting_request( id ) );
        CHECK_FALSE( camp.handle_mission( offer->mission ) );
    }
    SECTION( "A byproduct and the output each fit on their own but not together" ) {
        here.ter_set( shelf, ter_t_floor );
        const units::volume each = item( itype_2x4 ).volume();
        const int room = here.free_volume( shelf ) / each;
        REQUIRE( room > 0 );
        here.add_item( shelf, item( itype_2x4 ), room - 1 );
        REQUIRE( here.free_volume( shelf ) >= each );
        REQUIRE( here.free_volume( shelf ) < each * 2 );
        worker.companion_mission_inv.insert( item( itype_2x4 ) );
        worker.companion_mission_inv.insert( item( itype_2x4 ) );
        const size_t count = here.i_at( shelf ).size();
        CHECK_FALSE( camp.receive_crafting_request( id ) );
        CHECK( here.i_at( shelf ).size() == count );
        CHECK( worker.companion_mission_inv.size() == 3 );
    }
    CHECK( ( saved( camp ) == before ) );
    CHECK( worker.has_companion_mission() );
    CHECK_FALSE( worker.companion_mission_inv.empty() );
    CHECK( camp.get_owner()->food_supply().kcal() == food );
    zone_manager::get_manager().clear();
    const tripoint_bub_ms clear = test.mid + point::west;
    test.zone( zone_type_CAMP_STORAGE, clear );
    if( !focus.key.empty() ) {
        const camp_board::content updated = camp_board::read( camp );
        // Repairing storage should focus the matching receipt, but the
        // old confirm action must never collect goods on a second click.
        CHECK_FALSE( updated.find( tab::overview, focus.key ) );
        const camp_board::rows &alerts = updated.page( tab::overview );
        focus.refresh( alerts );
        const auto *selected = focus.current( alerts );
        REQUIRE( selected );
        CHECK( selected->run == camp_board::command::mission );
        CHECK( selected->mission.ret );
        CHECK( selected->mission.id.id == Camp_Crafting );
    }
    REQUIRE( camp.receive_crafting_request( id ) );
    CHECK( camp.requests().front().status == "completed" );
    CHECK( worker.companion_mission_inv.empty() );
    CHECK_FALSE( worker.has_companion_mission() );
    CHECK_FALSE( camp.receive_crafting_request( id ) );
    const map_stack stock = here.i_at( clear );
    CHECK( std::count_if( stock.begin(), stock.end(), []( const item & it ) {
        return it.typeId() == itype_tinder && it.charges == 50;
    } ) == 1 );
}

TEST_CASE( "camp_board_distinguishes_a_blocked_delivery_from_a_second_ready_batch",
           "[camp][camp_board][craft]" )
{
    settlement test;
    map &here = get_map();
    const tripoint_bub_ms shelf = test.mid + point( -8, -8 );
    test.zone( zone_type_CAMP_STORAGE, shelf );
    basecamp &camp = test.camp();
    npc &first = test.post( point::east );
    npc &second = test.post( point::west );
    first.name = second.name = "Robin Brook";
    const mission_id work{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    for( npc *person : {
             &first, &second
         } ) {
        start( *person, test.pos, work, 5_minutes, -1_turns );
        person->companion_mission_inv.insert( item( itype_tinder, calendar::turn, 50 ) );
        camp.add_crafting_request( *recipe_tinder, 1, work, *person );
    }
    for( const tripoint_bub_ms &pt : here.points_in_radius( shelf, 3 ) ) {
        here.ter_set( pt, ter_t_wall );
    }
    here.ter_set( shelf, ter_t_floor );
    const int room = here.free_volume( shelf ) / item( itype_2x4 ).volume();
    REQUIRE( room > 0 );
    here.add_item( shelf, item( itype_2x4 ), room - 1 );
    first.companion_mission_inv.insert( item( itype_2x4 ) );
    first.companion_mission_inv.insert( item( itype_2x4 ) );

    const camp_board::content view = camp_board::read( camp );
    const camp_board::rows offers = view.choices( Camp_Crafting, true );
    REQUIRE( offers.size() == 1 );
    const std::string &detail = offers.front().detail;
    const comp_list crew = camp.get_mission_workers( work );
    const std::string blocked = camp_board::worker_name( first, crew );
    const std::string ready = camp_board::worker_name( second, crew );
    CHECK( detail.find( blocked + "  ·  Delivery blocked" ) != std::string::npos );
    CHECK( detail.find( ready + "  ·  Ready" ) != std::string::npos );
    CHECK( detail.find( "No room" ) != std::string::npos );
    CHECK( detail.find( "(#1)" ) != std::string::npos );
    CHECK( detail.find( "(#2)" ) != std::string::npos );
    const auto *alert = view.find( tab::overview, offers.front().key );
    REQUIRE( alert );
    CHECK( alert->label.find( ready ) != std::string::npos );
    CHECK( alert->label.find( blocked ) == std::string::npos );
    CHECK( alert->status.find( "(#2)" ) != std::string::npos );
    CHECK( alert->status.find( "(#1)" ) == std::string::npos );
    const npc_ptr due = camp.companion_crafting_choose_return( work );
    REQUIRE( due );
    CHECK( due->getID() == second.getID() );
    CHECK_FALSE( camp.receive_crafting_request( 1 ) );
    REQUIRE( camp.receive_crafting_request( 2 ) );
    CHECK( camp.requests()[0].status == "in_progress" );
    CHECK( camp.requests()[1].status == "completed" );
    CHECK( first.companion_mission_inv.size() == 3 );
    CHECK( second.companion_mission_inv.empty() );
}

TEST_CASE( "camp_board_plans_the_maps_real_overflow_without_copying_or_dropping_cargo",
           "[camp][camp_board][craft][item_uid]" )
{
    settlement test;
    map &here = get_map();
    const tripoint_bub_ms shelf = test.mid + point( -8, -8 );
    test.zone( zone_type_CAMP_STORAGE, shelf );
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    const mission_id work{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    start( worker, test.pos, work, 5_minutes, -1_turns );
    const int id = camp.add_crafting_request( *recipe_tinder, 1, work, worker );
    worker.companion_mission_inv.insert( item( itype_tinder, calendar::turn, 50 ) );
    const item &cargo = *worker.companion_mission_inv.begin();
    here.ter_set( shelf, ter_t_floor );
    const int amount = here.free_volume( shelf ) / item( itype_2x4 ).volume();
    REQUIRE( amount > 0 );
    here.add_item( shelf, item( itype_2x4 ), amount + 1 );
    REQUIRE( here.free_volume( shelf ) < cargo.volume() );
    const int64_t item_id = g->assign_item_uid();
    map::drop_plan plan;
    const tripoint_bub_ms nearby = here.plan_item_drop( shelf, cargo, plan );
    REQUIRE_FALSE( nearby.is_invalid() );
    CHECK( nearby != shelf );
    CHECK( here.i_at( nearby ).empty() );
    CHECK( cargo.charges == 50 );
    CHECK( g->assign_item_uid() == item_id + 1 );
    CHECK( camp_board::craft_return_problem( camp, worker ).empty() );
    REQUIRE( camp.receive_crafting_request( id ) );
    const map_stack received = here.i_at( nearby );
    REQUIRE( received.size() == 1 );
    CHECK( received.begin()->typeId() == itype_tinder );
    CHECK( received.begin()->charges == 50 );
    CHECK_FALSE( camp.receive_crafting_request( id ) );
}

TEST_CASE( "camp_board_overview_identifies_each_finished_batch_and_its_facility",
           "[camp][camp_board][craft]" )
{
    settlement test;
    basecamp &camp = test.camp();
    const point_rel_omt east{ 1, 0 };
    const point_rel_omt northeast{ 1, -1 };
    for( const point_rel_omt &dir : {
             east, northeast
         } ) {
        camp.add_expansion( "faction_base_farm_0", test.pos + dir, dir );
        npc &worker = test.post( dir.raw() );
        worker.name = "Robin Brook";
        const mission_id batch{ Camp_Crafting, recipe_tinder.str(), {}, dir };
        start( worker, test.pos, batch, 3_minutes, -1_turns );
        camp.add_crafting_request( *recipe_tinder, 2, batch, worker );
    }
    const camp_board::content live = camp_board::read( camp );
    const camp_board::rows offers = live.choices( Camp_Crafting, true );
    REQUIRE( offers.size() == 2 );
    for( const camp_board::row &offer : offers ) {
        const auto *alert = live.find( tab::overview, offer.key );
        REQUIRE( alert );
        REQUIRE( offer.mission.id.dir );
        CHECK( alert->status.find( camp_board::provider( *offer.mission.id.dir ) ) != std::string::npos );
        CHECK( alert->status.find( "2 × " ) != std::string::npos );
        for( const camp_llm_request &request : camp.requests() ) {
            const std::string id = "(#" + std::to_string( request.request_id ) + ")";
            const bool shows_id = alert->status.find( id ) != std::string::npos;
            CHECK( shows_id == is_equal( request.active_mission_id, offer.mission.id ) );
            const std::string worker_id = "(" + std::to_string( request.assigned_worker_npc_id.get_value() ) +
                                          ")";
            CHECK( ( alert->label.find( worker_id ) != std::string::npos ) == shows_id );
            CHECK( camp.request_preview( request.request_id ).find( worker_id ) != std::string::npos );
        }
    }
}

TEST_CASE( "camp_board_conflicting_orders_cannot_be_collected_as_legacy_goods",
           "[camp][camp_board][craft]" )
{
    settlement test;
    npc &worker = test.post( point::east );
    const mission_id work{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    basecamp &camp = test.camp();
    start( worker, test.pos, work, 5_minutes, -1_turns );
    CHECK( camp.can_settle_craft( worker ) );
    const int id = camp.add_crafting_request( *recipe_tinder, 1, work, worker );
    CHECK( camp.can_settle_craft( worker, id ) );
    const int other = camp.add_crafting_request( *recipe_tinder, 1, work, worker );
    CHECK_FALSE( camp.can_settle_craft( worker, id ) );
    CHECK_FALSE( camp.can_settle_craft( worker, other ) );
    CHECK_FALSE( camp.can_settle_craft( worker ) );
    CHECK_FALSE( camp.receive_crafting_request( id ) );
    CHECK_FALSE( camp.clear_camp_request( id ) );
    CHECK( worker.has_companion_mission() );
    CHECK( camp_board::read( camp ).choices( Camp_Crafting, true ).empty() );
}

TEST_CASE( "camp_board_reports_the_actor_result_not_an_earlier_bad_square",
           "[camp][camp_board][jobs][zone]" )
{
    settlement test;
    set_time_to_day();
    map &here = get_map();
    npc &worker = test.post( point::east );
    const tripoint_bub_ms near = worker.pos_bub() + point::east;
    const tripoint_bub_ms far = near + point( 9, 0 );
    const tripoint_bub_ms other = near + point( 0, 13 );
    const auto wall_off = [&]( const tripoint_bub_ms & center ) {
        for( const tripoint_bub_ms &pt : here.points_in_radius( center, 1 ) ) {
            if( pt != center ) {
                here.ter_set( pt, ter_t_wall );
            }
        }
    };
    const auto illuminate = [&]() {
        here.invalidate_map_cache( 0 );
        here.build_map_cache( 0, true );
    };
    SECTION( "An explicit refusal is different from missing equipment" ) {
        REQUIRE( worker.job.set_task_priority( ACT_MULTIPLE_BUTCHER, 1 ) );
        test.zone( zone_type_LOOT_CORPSE, near );
        here.add_item( near, item::make_corpse( mon_feral_human_pipe ) );
        illuminate();
        work_one_turn( worker, ACT_MULTIPLE_BUTCHER );
        const auto &last = worker.job.last_attempt.at( ACT_MULTIPLE_BUTCHER );
        CHECK( last.result == camp_work::outcome::refused );
        CHECK( last.location == here.get_abs( near ) );
        CHECK_FALSE( camp_work::last_problem( worker, ACT_MULTIPLE_BUTCHER ).empty() );
        test.zone( zone_type_LOOT_CORPSE, other );
        CHECK( camp_work::last_problem( worker, ACT_MULTIPLE_BUTCHER ).empty() );
    }
    SECTION( "Fishing routes and equipment" ) {
        REQUIRE( worker.job.set_task_priority( ACT_MULTIPLE_FISH, 1 ) );
        worker.worn.wear_item( worker, item( itype_backpack ), false, false );
        REQUIRE( worker.free_space() >= item( itype_fishing_rod_basic ).volume() );
        here.ter_set( far, ter_t_water_dp );
        wall_off( far );
        SECTION( "The worker can fish but cannot get to the only water" ) {
            test.zone( zone_type_FISHING_SPOT, far );
            worker.set_wielded_item( item( itype_fishing_rod_basic ) );
            illuminate();
            work_one_turn( worker, ACT_MULTIPLE_FISH );
            CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).result ==
                   camp_work::outcome::no_work_route );
            CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).location == here.get_abs( far ) );
        }
        SECTION( "The nearest spot is walled off but a more distant one works" ) {
            test.zone( zone_type_FISHING_SPOT, far );
            test.zone( zone_type_FISHING_SPOT, other );
            here.ter_set( other, ter_t_water_dp );
            worker.set_wielded_item( item( itype_fishing_rod_basic ) );
            illuminate();
            work_one_turn( worker, ACT_MULTIPLE_FISH );
            CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).result == camp_work::outcome::travelling );
            CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).location == here.get_abs( other ) );
            CHECK( camp_work::last_problem( worker, ACT_MULTIPLE_FISH ).empty() );
            CHECK( worker.has_destination() );
        }
        SECTION( "Another job takes the tool during a fetch" ) {
            test.zone( zone_type_FISHING_SPOT, near );
            here.ter_set( near, ter_t_water_dp );
            test.zone( zone_type_LOOT_UNSORTED, other );
            here.add_item( other, item( itype_fishing_rod_basic ) );
            illuminate();
            work_one_turn( worker, ACT_MULTIPLE_FISH );
            REQUIRE( worker.activity.id() == ACT_FETCH_REQUIRED );
            here.i_clear( other );
            worker.set_moves( 200 );
            worker.activity.do_turn( worker );
            CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).result ==
                   camp_work::outcome::supply_failed );
            const auto history = worker.job.fetch_history;
            REQUIRE_FALSE( history.empty() );
            here.add_item( other, item( itype_fishing_rod_basic ) );
            // A new work attempt in the same turn must respect fetch_history.
            const auto scan = [&]() {
                worker.set_moves( 200 );
                worker.assign_activity( multi_fish_activity_actor() );
                worker.activity.do_turn( worker );
                return worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).result;
            };
            CHECK( scan() == camp_work::outcome::retry_suppressed );
            CHECK_FALSE( camp_work::last_problem( worker, ACT_MULTIPLE_FISH ).empty() );
            camp_board::read( test.camp() );
            CHECK( worker.job.fetch_history == history );
            CHECK( here.i_at( other ).size() == 1 );
            calendar::turn += 1_turns;
            CHECK( scan() == camp_work::outcome::fetching );
            CHECK( camp_work::last_problem( worker, ACT_MULTIPLE_FISH ).empty() );
        }
        SECTION( "The water is accessible but a needed tool is behind a wall" ) {
            test.zone( zone_type_FISHING_SPOT, near );
            here.ter_set( near, ter_t_water_dp );
            here.ter_set( far, ter_t_grass );
            test.zone( zone_type_LOOT_UNSORTED, far );
            here.add_item( far, item( itype_fishing_rod_basic ) );
            illuminate();
            work_one_turn( worker, ACT_MULTIPLE_FISH );
            REQUIRE( worker.activity.id() == ACT_FETCH_REQUIRED );
            CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).result == camp_work::outcome::fetching );
            CHECK( camp_work::last_problem( worker, ACT_MULTIPLE_FISH ).empty() );
            worker.set_moves( 200 );
            worker.activity.do_turn( worker );
            CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).result ==
                   camp_work::outcome::no_supply_route );
            CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_FISH ).location == here.get_abs( far ) );
            CHECK_FALSE( camp_work::last_problem( worker, ACT_MULTIPLE_FISH ).empty() );
            CHECK( here.i_at( far ).size() == 1 );
        }
    }
}

TEST_CASE( "camp_board_distinguishes_a_claimed_site_from_a_missing_tool",
           "[camp][camp_board][jobs][zone]" )
{
    settlement test;
    set_time_to_day();
    map &here = get_map();
    npc &worker = test.post( point::east );
    REQUIRE( worker.job.set_task_priority( ACT_MULTIPLE_CONSTRUCTION, 1 ) );
    const tripoint_bub_ms target = worker.pos_bub() + point::east;
    const tripoint_abs_ms site = here.get_abs( target );
    here.ter_set( target, ter_t_grass );
    const construction &grass = construction_constr_remove_grass.obj();
    zone_manager::get_manager().add( "Grass", zone_type_CONSTRUCTION_BLUEPRINT, faction_your_followers,
                                     false, true, site, site,
                                     make_shared_fast<blueprint_options>( ter_t_dirt.str(), grass.group, grass.id ) );
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0, true );
    craft_reservation_index::record hold;
    hold.craft_uid = 4242;
    hold.expires_at = calendar::turn + 1_hours;
    using camp_work::outcome;
    outcome expected = outcome::reserved;
    SECTION( "A reserved shovel cannot identify the person holding it" ) {
        expected = outcome::needs_supplies;
        item &tool = here.add_item( test.mid + point::north, item( itype_shovel ) );
        hold.provider_item_uids.push_back( tool.uid().get_value() );
        test.zone( zone_type_LOOT_UNSORTED, test.mid + point::north );
    }
    SECTION( "An actual reservation on the site" ) {
        worker.set_wielded_item( item( itype_shovel ) );
        hold.craft_tile = site;
    }
    SECTION( "An actual reservation on a terrain provider" ) {
        worker.set_wielded_item( item( itype_shovel ) );
        hold.provider_tiles.push_back( site );
    }
    SECTION( "An ordinary obstruction is not evidence of a claim" ) {
        worker.set_wielded_item( item( itype_shovel ) );
        here.ter_set( target, ter_t_wall );
        expected = outcome::blocked;
    }
    const std::string alert = "attempt:ACT_MULTIPLE_CONSTRUCTION:" +
                              std::to_string( worker.getID().get_value() );
    {
        if( !hold.empty() ) {
            get_craft_reservations().set( hold );
        }
        on_out_of_scope release( [&]() {
            if( !hold.empty() ) {
                get_craft_reservations().erase( hold.craft_uid );
            }
        } );
        const ter_id before = here.ter( target );
        work_one_turn( worker, ACT_MULTIPLE_CONSTRUCTION );
        const auto &last = worker.job.last_attempt.at( ACT_MULTIPLE_CONSTRUCTION );
        CHECK( last.location == site );
        CHECK( last.result == expected );
        CHECK( last.missing.empty() == ( expected != outcome::needs_supplies ) );
        CHECK( camp_board::read( test.camp() ).find( tab::overview, alert ) );
        CHECK_FALSE( camp_work::last_problem( worker, ACT_MULTIPLE_CONSTRUCTION ).empty() );
        CHECK_FALSE( here.partial_con_at( target ) );
        CHECK( here.ter( target ) == before );
    }
    if( expected == outcome::reserved ) {
        worker.set_moves( 200 );
        worker.assign_activity( multi_build_construction_activity_actor() );
        worker.activity.do_turn( worker );
        CHECK( worker.job.last_attempt.at( ACT_MULTIPLE_CONSTRUCTION ).result ==
               camp_work::outcome::working );
        CHECK( here.partial_con_at( target ) );
        CHECK_FALSE( camp_board::read( test.camp() ).find( tab::overview, alert ) );
        here.partial_con_remove_no_vision_for_testing( target );
    }
}

TEST_CASE( "camp_board_craft_capacity_is_per_provider_and_receipts_use_the_exact_recipe",
           "[camp][camp_board][crafting]" )
{
    settlement test;
    basecamp &camp = test.camp();
    const point_rel_omt east{ 1, 0 };
    camp.add_expansion( "faction_base_farm_0", test.pos + east, east );
    npc &first = test.post( point::east );
    npc &second = test.post( point::north );
    npc &third = test.post( point::west );
    const mission_id batch{ Camp_Crafting, "tinder", {}, base_camps::base_dir };
    mission_id different = batch;
    different.parameters = "rock";
    start( first, test.pos, batch, 2_minutes, -1_turns );
    start( second, test.pos, different, 2_minutes, -1_turns );
    start( third, test.pos, batch, 1_minutes, 0_turns );
    const camp_board::content full = camp_board::read( camp );
    const camp_board::rows options = full.choices( Camp_Crafting, false );
    REQUIRE( options.size() == 1 );
    CHECK( options.front().mission.id.dir == east );
    const camp_board::rows &missions = full.page( tab::missions );
    CHECK( std::any_of( missions.begin(), missions.end(), []( const camp_board::row & r ) {
        return !r.mission.ret && r.mission.id.id == Camp_Crafting &&
               r.mission.id.dir == base_camps::base_dir && !r.enabled && !r.detail.empty();
    } ) );
    const camp_board::rows returns = full.choices( Camp_Crafting, true );
    REQUIRE( returns.size() == 2 );
    CHECK( returns[0].key != returns[1].key );
    const npc_ptr due = camp.companion_crafting_choose_return( batch );
    REQUIRE( due );
    CHECK( due->getID() == first.getID() );
    CHECK_FALSE( camp_board::ready( third ) );
    CHECK( camp.get_mission_workers( batch ).size() == 2 );
    CHECK( camp.get_mission_workers( different ).size() == 1 );
    third.reset_companion_mission();
    CHECK( camp_board::read( camp ).choices( Camp_Crafting, false ).size() == 2 );
}

TEST_CASE( "camp_board_recovers_the_exact_saved_pipe_segment_once",
           "[camp][camp_board][savegame]" )
{
    settlement test;
    basecamp &camp = test.camp();
    const point_rel_omt east{ 1, 0 };
    camp.add_expansion( "faction_base_workshop_2_0", test.pos + east, east );
    npc &worker = test.post( point::east );
    const mission_id project{ Camp_Upgrade, "fbmw_2_salt_water_pipe_1", {}, east };
    start( worker, test.pos, project, 5_days, -1_turns );
    expansion_salt_water_pipe pipe{ east, east, {
            { test.pos + point_rel_omt{ 3, 0 }, true, true },
            { test.pos + point_rel_omt{ 2, 0 }, true, false }
        } };
    camp.salt_water_pipes.push_back( &pipe );
    on_out_of_scope detach( [&]() {
        camp.salt_water_pipes.clear();
    } );
    const auto &provides = camp.facilities().at( east ).provides;
    const auto blocked = [&]() {
        const std::string before = saved( camp );
        const camp_board::content view = camp_board::read( camp );
        CHECK( view.choices( Camp_Upgrade, true ).empty() );
        const camp_board::rows &rows = view.page( tab::construction );
        CHECK( std::any_of( rows.begin(), rows.end(), [&]( const camp_board::row & r ) {
            return r.mission.ret && is_equal( r.mission.id, project ) && !r.enabled && !r.detail.empty();
        } ) );
        CHECK( view.choices( Camp_Emergency_Recall, true ).size() == 1 );
        CHECK_FALSE( camp.handle_mission( { project, true } ) );
        CHECK( worker.has_companion_mission() );
        CHECK( saved( camp ) == before );
    };
    SECTION( "Truncated, stale or disconnected routes cannot write to the map" ) {
        pipe.segments.back().finished = true;
        blocked();
        pipe.segments.back().finished = false;
        pipe.segments.front().point = test.pos + point_rel_omt{ 4, 0 };
        blocked();
        pipe.segments.pop_back();
        blocked();
        camp.salt_water_pipes.clear();
        blocked();
    }
    SECTION( "Only the last segment releases the pump" ) {
        CHECK_FALSE( provides.count( "salt_water_pipe_0_scheduled" ) );
        const camp_board::rows ready = camp_board::read( camp ).choices( Camp_Upgrade, true );
        REQUIRE( ready.size() == 1 );
        REQUIRE( is_equal( ready.front().mission.id, project ) );
        REQUIRE( camp.handle_mission( ready.front().mission ) );
        CHECK( pipe.segments.front().finished );
        CHECK( pipe.segments.back().finished );
        CHECK_FALSE( worker.has_companion_mission() );
        REQUIRE( provides.count( "salt_water_pipe_0_scheduled" ) == 1 );
        CHECK( provides.at( "salt_water_pipe_0_scheduled" ) == 1 );
        const std::string complete = saved( camp );
        CHECK( camp_board::read( camp ).choices( Camp_Upgrade, true ).empty() );
        CHECK_FALSE( camp.handle_mission( ready.front().mission ) );
        CHECK( saved( camp ) == complete );
    }
}

TEST_CASE( "camp_board_fortification_returns_keep_the_recorded_route_and_legacy_role",
           "[camp][camp_board][savegame]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &first = test.post( point::east );
    npc &second = test.post( point::west );
    const mission_id line{ Camp_OM_Fortifications, "faction_wall_level_N_0", {}, base_camps::base_dir };
    const mission_id old{ Camp_OM_Fortifications, "", {}, base_camps::base_dir };
    const tripoint_abs_omt west = test.pos + point_rel_omt{ -4, 0 };
    const tripoint_abs_omt east = test.pos + point_rel_omt{ -3, 0 };
    start( first, test.pos, line, 3_hours - 1_turns, -5_turns );
    first.companion_mission_points = { west, east };
    start( second, test.pos, old, 25_hours, -10_turns );
    second.companion_mission_role_id = "faction_wall_level_N_1";
    second.companion_mission_points = { west };
    camp_board::content view = camp_board::read( camp );
    const camp_board::rows starts = view.choices( Camp_OM_Fortifications, false );
    REQUIRE( starts.size() == 1 );
    CHECK( starts.front().mission.id.parameters == second.companion_mission_role_id );
    CHECK( view.choices( Camp_OM_Fortifications, true ).empty() );
    CHECK( view.choices( Camp_Emergency_Recall, true ).size() == 1 );
    CHECK_FALSE( camp.handle_mission( { old, true } ) );
    CHECK( second.has_companion_mission() );
    calendar::turn += 1_turns;
    view = camp_board::read( camp );
    REQUIRE( view.choices( Camp_OM_Fortifications, true ).size() == 1 );
    CHECK( is_equal( view.choices( Camp_OM_Fortifications, true ).front().mission.id, line ) );
    second.companion_mission_points.push_back( east );
    view = camp_board::read( camp );
    const camp_board::rows returns = view.choices( Camp_OM_Fortifications, true );
    REQUIRE( returns.size() == 2 );
    for( const camp_board::row &row : returns ) {
        CHECK( row.detail.find( west.to_string() ) != std::string::npos );
        CHECK( row.detail.find( east.to_string() ) != std::string::npos );
        CHECK( view.find( tab::overview, row.key ) );
    }
    const npc_ptr chosen = talk_function::companion_choose_return( test.pos, base_camps::id, old,
                           calendar::turn - 3_hours );
    REQUIRE( chosen );
    CHECK( chosen->getID() == second.getID() );
    second.companion_mission_role_id = "faction_wall_level_N_0";
    const camp_board::content changed = camp_board::read( camp );
    for( const camp_board::row &row : returns ) {
        CHECK( ( changed.find( tab::overview, row.key ) != nullptr ) == is_equal( row.mission.id, line ) );
    }
}

TEST_CASE( "camp_board_retains_missing_providers_and_hidden_parameter_variants",
           "[camp][camp_board][savegame]" )
{
    settlement test;
    basecamp &camp = test.camp();
    const point_rel_omt east{ 1, 0 };
    mission_id fence{ Camp_Upgrade, "retired_blueprint", {}, east };
    fence.mapgen_args.map.emplace( "material", cata_variant( std::string( "oak" ) ) );
    mission_id variant = fence;
    variant.mapgen_args.map.at( "material" ) = cata_variant( std::string( "pine" ) );
    const mission_id management{ Camp_Assign_Jobs, "", {}, base_camps::base_dir };
    camp.hide_mission( { fence, false } );
    camp.hide_mission( { management, false } );
    camp.hide_mission( { variant, true } );
    camp.hide_mission( { { Camp_Reveal_Mission, "", {}, east }, false } );
    basecamp restored;
    restored.deserialize( json_loader::from_string( saved( camp ) ).get_object() );
    CHECK( restored.is_hidden( { fence, false } ) );
    CHECK_FALSE( restored.is_hidden( { variant, false } ) );
    CHECK_FALSE( restored.is_hidden( { fence, true } ) );
    CHECK( restored.is_hidden( { management, false } ) );
    CHECK_FALSE( restored.is_hidden( { { Camp_Reveal_Mission, "", {}, east }, false } ) );
    camp_board::content hidden = camp_board::read( restored );
    CHECK( hidden.choices( Camp_Reveal_Mission, false ).size() == 2 );
    CHECK_FALSE( hidden.edit_duties );
    restored.reveal_mission( { fence, false } );
    restored.reveal_mission( { management, false } );
    hidden = camp_board::read( restored );
    CHECK( hidden.choices( Camp_Reveal_Mission, false ).empty() );
    CHECK( hidden.edit_duties );
    for( const camp_board::row &listing : hidden.choices( Camp_Upgrade, false ) ) {
        CHECK_FALSE( is_equal( listing.mission.id, fence ) );
    }

    npc &first = test.post( point::east );
    npc &second = test.post( point::north );
    npc &third = test.post( point::west );
    const mission_id old{ Camp_Gather_Materials, "older", {}, std::nullopt };
    const mission_id other{ Camp_Gather_Materials, "older", {}, east };
    start( first, test.pos, old, 25_hours, -1_hours );
    start( second, test.pos, other, 25_hours, -1_hours );
    start( third, test.pos, fence, 25_hours, -1_hours );
    const camp_board::content view = camp_board::read( camp );
    const camp_board::rows gather = view.choices( Camp_Gather_Materials, true );
    REQUIRE( gather.size() == 2 );
    CHECK( gather[0].key != gather[1].key );
    CHECK( view.find( tab::overview, gather[0].key ) );
    CHECK( view.find( tab::overview, gather[1].key ) );
    CHECK( view.choices( Camp_Emergency_Recall, true ).size() == 1 );
    CHECK( view.choices( Camp_Upgrade, true ).empty() );
    const camp_board::rows &projects = view.page( tab::construction );
    CHECK( std::any_of( projects.begin(), projects.end(), [&]( const camp_board::row & r ) {
        return !r.enabled && r.mission.ret && is_equal( r.mission.id, fence );
    } ) );
    CHECK_FALSE( camp.handle_mission( { fence, true } ) );
    CHECK( third.has_companion_mission() );
    const npc_ptr chosen = talk_function::companion_choose_return( test.pos, base_camps::id, old,
                           calendar::turn - 3_hours );
    REQUIRE( chosen );
    CHECK( chosen->getID() == first.getID() );
    CHECK( second.has_companion_mission() );
}

TEST_CASE( "camp_board_keeps_local_work_visible_during_the_walk_to_its_zone",
           "[camp][camp_board][jobs]" )
{
    settlement test;
    npc &worker = test.post( point::east );
    worker.assign_activity( zone_sort_activity_actor() );
    REQUIRE( worker.has_activity() );
    REQUIRE( worker.activity.id() == ACT_MOVE_LOOT );
    const std::string person = "person:" + std::to_string( worker.getID().get_value() );
    const std::string work = "activity:" + person + ":" + ACT_MOVE_LOOT.str();
    const camp_board::content sorting = camp_board::read( test.camp() );
    REQUIRE( sorting.find( tab::overview, work ) );
    worker.set_destination( { test.mid + point( 2, 0 ) }, worker.activity );
    worker.activity = player_activity();
    REQUIRE( worker.peek_destination_activity().id() == ACT_MOVE_LOOT );
    const camp_board::content moving = camp_board::read( test.camp() );
    REQUIRE( moving.find( tab::overview, work ) );
    REQUIRE( moving.find( tab::people, person ) );
    CHECK( moving.find( tab::overview, work )->group == sorting.find( tab::overview, work )->group );
    CHECK( moving.find( tab::overview, work )->status != sorting.find( tab::overview, work )->status );
    CHECK( moving.on_site == 1 );
    CHECK( worker.has_destination() );
    CHECK( worker.activity.is_null() );
    CHECK( worker.peek_destination_activity().id() == ACT_MOVE_LOOT );
    CHECK( worker.job.get_priority_of_job( ACT_MOVE_LOOT ) == 0 );
    worker.revert_after_activity();
    CHECK_FALSE( camp_board::read( test.camp() ).find( tab::overview, work ) );
}

TEST_CASE( "camp_board_expanded_camp_keeps_every_native_listing_and_reason",
           "[camp][camp_board][missions]" )
{
    settlement test;
    basecamp &camp = test.camp();
    const point_rel_omt east{ 1, 0 };
    const point_rel_omt north{ 0, -1 };
    const point_rel_omt west{ -1, 0 };
    const oter_id north_before = overmap_buffer.ter( test.pos + north );
    const oter_id west_before = overmap_buffer.ter( test.pos + west );
    on_out_of_scope restore_terrain( [&]() {
        overmap_buffer.ter_set( test.pos + north, north_before );
        overmap_buffer.ter_set( test.pos + west, west_before );
    } );
    overmap_buffer.ter_set( test.pos + north, oter_id( "forest" ) );
    overmap_buffer.ter_set( test.pos + west, oter_id( "field" ) );
    camp.add_expansion( "faction_base_farm_0", test.pos + east, east );
    npc &worker = test.post( point::north );
    start( worker, test.pos, { Camp_Gather_Materials, "", {}, base_camps::base_dir }, 3_hours,
           0_turns );
    mission_data native;
    // The native gather description samples six possible finds on each build.
    const std::string random = random_state();
    const int64_t next_uid = g->assign_item_uid();
    camp.get_available_missions( native, get_map() );
    CHECK( ( random_state() == random ) );
    CHECK( g->assign_item_uid() == next_uid + 1 );
    const std::string before = saved( camp );
    const camp_board::content view = camp_board::read( camp );
    CHECK( saved( camp ) == before );
    CHECK( ( random_state() == random ) );

    std::set<mission_kind> covered;
    std::set<std::string> keys;
    for( size_t i = 1; i <= base_camps::TAB_NW + 1; ++i ) {
        for( const mission_entry &entry : native.entries[i] ) {
            CAPTURE( entry.name_display );
            const camp_board::rows &section = view.page( camp_board::home( entry.id.id.id ) );
            const auto found = std::find_if( section.begin(), section.end(), [&]( const camp_board::row & r ) {
                return r.run == camp_board::command::mission && is_equal( r.mission, entry.id );
            } );
            REQUIRE( found != section.end() );
            CHECK( !found->label.empty() );
            CHECK( found->enabled == entry.possible );
            CHECK( found->priority == entry.priority );
            CHECK( found->detail.find( entry.text ) != std::string::npos );
            CHECK( keys.insert( found->key ).second );
            covered.insert( entry.id.id.id );
        }
    }
    for( int i = Camp_Distribute_Food; i < last_mission_kind; ++i ) {
        CAPTURE( i );
        CHECK( covered.count( static_cast<mission_kind>( i ) ) == 1 );
    }
    REQUIRE( view.choices( Camp_Gather_Materials, true ).size() == 1 );
    CHECK( view.choices( Camp_Emergency_Recall, true ).empty() );
    CHECK( view.choices( Camp_OM_Fortifications, false ).size() == 2 );
    const auto *farm = view.find( tab::construction, "facility:" + east.to_string() );
    REQUIRE( farm );
    const camp_board::rows &missions = view.page( tab::missions );
    for( const mission_kind kind : {
             Camp_Plow, Camp_Plant, Camp_Harvest
         } ) {
        auto plot = std::find_if( missions.begin(), missions.end(), [&]( const camp_board::row & r ) {
            return r.mission.id.id == kind;
        } );
        REQUIRE( plot != missions.end() );
        CHECK( plot->mission.id.dir == east );
        CHECK( farm->detail.find( plot->label ) != std::string::npos );
        CHECK_FALSE( plot->detail.empty() );
    }
    CHECK( camp_board::at_site( test.pos + east ) == &camp );
    CHECK_FALSE( camp_board::at_center( test.pos + east ) );
    CHECK_FALSE( camp_board::at_site( test.pos + west ) );
}

TEST_CASE( "camp_board_does_not_generate_the_next_overmap_when_reading_a_remote_boundary",
           "[camp][camp_board][missions][radio]" )
{
    settlement test;
    const point_rel_omt east( 1, 0 );
    tripoint_abs_omt edge = project_to<coords::omt>( project_to<coords::om>( test.pos ) ) +
                            point( OMAPX - 1, OMAPY / 2 );
    // Use an already generated overmap. The neighbor across this boundary
    // must stay absent even if all known tiles are open fields.
    while( overmap_buffer.get_existing_om_global( edge + east ) ) {
        edge += point( OMAPX, 0 );
    }
    REQUIRE( overmap_buffer.get_existing_om_global( edge ) );
    const bool farm = GENERATE( false, true );
    CAPTURE( farm );
    const tripoint_abs_omt center = farm ? edge - east : edge;
    REQUIRE_FALSE( camp_board::at_center( center ) );
    std::map<tripoint_abs_omt, oter_id> old;
    for( const auto &dir : base_camps::all_directions ) {
        const tripoint_abs_omt where = center + dir.first;
        if( overmap_buffer.get_existing_om_global( where ) ) {
            old.emplace( where, overmap_buffer.ter( where ) );
            overmap_buffer.ter_set( where, oter_id( "field" ) );
        }
    }
    on_out_of_scope cleanup( [&]() {
        overmap_buffer.clear_camps( center.xy() );
        for( const auto &original : old ) {
            overmap_buffer.ter_set( original.first, original.second );
        }
    } );
    basecamp site( "Riverside", center );
    site.set_owner( faction_your_followers );
    site.add_expansion( "faction_base_bare_bones_NPC_camp_0", center, base_camps::base_dir );
    if( farm ) {
        site.add_expansion( "faction_base_farm_0", edge, east );
    }
    overmap_buffer.add_camp( site );
    REQUIRE( camp_board::at_center( center ) );
    basecamp &camp = *camp_board::at_center( center );
    camp.set_by_radio( true );
    const std::string before = saved( camp );
    const std::string random = random_state();
    const int64_t next_uid = g->assign_item_uid();
    REQUIRE_FALSE( overmap_buffer.get_existing_om_global( edge + east ) );
    ui::omap::point_markers markers;
    markers.add_range( edge, 1 );
    CHECK( markers.note_at( edge + east ) == "Y;X: MAX RANGE" );
    markers.add_path( { edge + east, edge + east + east } );
    CHECK( markers.note_at( edge + east ) == "Y;X: MAX RANGE" );
    CHECK( markers.note_at( edge + east + east ) == "R;X: PATH" );
    CHECK_FALSE( overmap_buffer.has_note( edge + east ) );
    CHECK_FALSE( overmap_buffer.has_note( edge + east + east ) );
    const camp_board::content view = camp_board::read( camp );
    CHECK_FALSE( overmap_buffer.get_existing_om_global( edge + east ) );
    CHECK( saved( camp ) == before );
    CHECK( ( random_state() == random ) );
    CHECK( g->assign_item_uid() == next_uid + 1 );
    CHECK( view.choices( Camp_Survey_Expansion, false ).size() == 1 );
    const mission_kind check = farm ? Camp_Plow : Camp_Survey_Field;
    const camp_board::rows &list = view.page( camp_board::home( check ) );
    const auto unavailable = std::find_if( list.begin(),
    list.end(), [check]( const camp_board::row & r ) {
        return r.run == camp_board::command::mission && r.mission.id.id == check && !r.mission.ret;
    } );
    REQUIRE( unavailable != list.end() );
    CHECK_FALSE( unavailable->enabled );
    CHECK( unavailable->detail.find( "Visit the" ) != std::string::npos );
    CHECK( unavailable->detail.find( "All slots in use" ) == std::string::npos );
    CHECK( unavailable->detail.find( "No suitable plots" ) == std::string::npos );
}

TEST_CASE( "camp_board_a_retained_post_cannot_deliver_into_another_camps_map",
           "[camp][camp_board][craft][faction]" )
{
    settlement test;
    map &here = get_map();
    const tripoint_abs_omt distant = test.pos + point_rel_omt( 5, 0 );
    here.add_camp( distant, "faction_camp" );
    REQUIRE( camp_board::at_center( distant ) );
    basecamp &other = *camp_board::at_center( distant );
    other.set_owner( faction_your_followers );
    other.define_camp( distant, "faction_base_bare_bones_NPC_camp_0", false );
    other.set_bb_pos( project_to<coords::ms>( distant ) );
    REQUIRE_FALSE( here.inbounds( other.get_bb_pos() ) );
    npc &speaker = test.post( point::east );
    npc &crafter = test.post( point::west );
    for( npc *person : {
             &speaker, &crafter
         } ) {
        test.camp().remove_assignee( person->getID() );
        other.add_assignee( person->getID() );
    }
    talk_function::stop_guard( speaker );
    REQUIRE( speaker.is_following() );
    REQUIRE( speaker.assigned_camp == distant );
    const mission_id work{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    start( crafter, distant, work, 5_minutes, -1_turns );
    const int id = other.add_crafting_request( *recipe_tinder, 2, work, crafter );
    crafter.companion_mission_inv.insert( item( itype_tinder, calendar::turn, 100 ) );
    test.zone( zone_type_CAMP_STORAGE, test.mid + point::north );
    const std::string original = saved( other );
    avatar &you = get_avatar();
    const int food = you.get_faction()->food_supply().kcal();
    const camp_board::access local{ distant, faction_your_followers, you.getID(), speaker.getID(),
                                    false, true, std::nullopt };
    CHECK_FALSE( local.resolve() );
    CHECK_FALSE( other.receive_crafting_request( id ) );
    CHECK_FALSE( other.handle_mission( { work, true } ) );
    CHECK( saved( other ) == original );
    CHECK( crafter.has_companion_mission() );
    CHECK_FALSE( crafter.companion_mission_inv.empty() );
    CHECK( here.i_at( test.mid + point::north ).empty() );
    CHECK( you.get_faction()->food_supply().kcal() == food );
    CHECK( test.entry().resolve() == &test.camp() );
    camp_board::access remote = local;
    remote.radio = true;
    CHECK_FALSE( remote.resolve() );
    for( Character *endpoint : std::array<Character *, 2> { &you, &speaker } ) {
        endpoint->set_wielded_item( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                                    calendar::turn ) );
        endpoint->clear_inventory_search_cache();
    }
    CHECK( remote.resolve() == &other );
    CHECK_FALSE( local.resolve() );
    CHECK( saved( other ) == original );
}

TEST_CASE( "camp_board_nearby_camps_cannot_ship_from_each_others_stores",
           "[camp][camp_board][zone][food]" )
{
    settlement test;
    map &here = get_map();
    const tripoint_abs_omt second = test.pos + point_rel_omt( 2, 0 );
    here.add_camp( second, "faction_camp" );
    REQUIRE( camp_board::at_center( second ) );
    basecamp &other = *camp_board::at_center( second );
    other.set_owner( faction_your_followers );
    other.define_camp( second, "faction_base_bare_bones_NPC_camp_0", false );
    other.set_bb_pos( project_to<coords::ms>( second ) );
    basecamp &first = test.camp();
    const tripoint_bub_ms shelf = test.mid + point::east;
    const tripoint_bub_ms there = here.get_bub( other.get_bb_pos() ) + point::east;
    REQUIRE( here.inbounds( there ) );
    REQUIRE( square_dist( here.get_abs( shelf ), other.get_bb_pos() ) < MAX_VIEW_DISTANCE );
    // Both stores are in range and have the same owner. Register the
    // neighbour's zones first so a first-match drop point is visibly wrong.
    for( const zone_type_id &type : {
             zone_type_CAMP_STORAGE, zone_type_CAMP_FOOD
         } ) {
        test.zone( type, there, "Other" );
        test.zone( type, shelf, "Here" );
    }
    here.add_item( shelf, item( itype_test_100_kcal ) );
    here.add_item( there, item( itype_test_200_kcal ) );
    CHECK( camp_board::stock( first ).size() == 1 );
    CHECK( camp_board::stock( other ).size() == 1 );
    first.form_storage_zones( here, first.get_bb_pos() );
    other.form_storage_zones( here, other.get_bb_pos() );
    CHECK( first.get_storage_tiles().count( here.get_abs( there ) ) == 0 );
    CHECK( other.get_storage_tiles().count( here.get_abs( shelf ) ) == 0 );
    CHECK( first.get_dumping_spot() == here.get_abs( shelf ) );
    CHECK( other.get_dumping_spot() == here.get_abs( there ) );
    const int food = get_avatar().get_faction()->food_supply().kcal();
    REQUIRE( first.distribute_food( true, false ) );
    CHECK( here.i_at( shelf ).empty() );
    CHECK( here.i_at( there ).size() == 1 );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == food + 100 );
    first.place_results( item( itype_tinder, calendar::turn, 50 ) );
    REQUIRE( here.i_at( shelf ).size() == 1 );
    CHECK( here.i_at( shelf ).begin()->typeId() == itype_tinder );
    CHECK( here.i_at( shelf ).begin()->charges == 50 );
    REQUIRE( here.i_at( there ).size() == 1 );
    CHECK( here.i_at( there ).begin()->typeId() == itype_test_200_kcal );
}

TEST_CASE( "camp_board_neighbours_keep_separate_rosters_visibility_and_mission_custody",
           "[camp][camp_board][missions]" )
{
    settlement test;
    const point_rel_omt east( 1, 0 );
    const point_rel_omt west( -1, 0 );
    const tripoint_abs_omt second = test.pos + point_rel_omt( 2, 0 );
    get_map().add_camp( second, "faction_camp" );
    REQUIRE( camp_board::at_center( second ) );
    basecamp &other = *camp_board::at_center( second );
    other.set_owner( faction_your_followers );
    other.set_name( "Orchard" );
    other.define_camp( second, "faction_base_bare_bones_NPC_camp_0", false );
    other.set_bb_pos( project_to<coords::ms>( second ) );
    basecamp &first = test.camp();
    CHECK( &first != &other );
    npc &local = test.post( point::east );
    npc &neighbour = test.post( point::west );
    first.remove_assignee( neighbour.getID() );
    other.add_assignee( neighbour.getID() );
    const mission_id gather{ Camp_Gather_Materials, "", {}, base_camps::base_dir };
    start( local, test.pos, gather, 3_hours, 0_turns );
    start( neighbour, second, gather, 25_hours, -22_hours );
    other.hide_mission( { gather, false } );
    const camp_board::content a = camp_board::read( first );
    const camp_board::content b = camp_board::read( other );
    REQUIRE( a.staff.size() == 1 );
    REQUIRE( b.staff.size() == 1 );
    CHECK( a.staff.front().id == local.getID() );
    CHECK( b.staff.front().id == neighbour.getID() );
    CHECK( a.choices( Camp_Gather_Materials, false ).size() == 1 );
    CHECK( b.choices( Camp_Gather_Materials, false ).empty() );
    CHECK( a.choices( Camp_Emergency_Recall, true ).empty() );
    CHECK( b.choices( Camp_Emergency_Recall, true ).size() == 1 );
    REQUIRE( a.choices( Camp_Gather_Materials, true ).size() == 1 );
    REQUIRE( b.choices( Camp_Gather_Materials, true ).size() == 1 );
    CHECK( a.choices( Camp_Gather_Materials, true ).front().key !=
           b.choices( Camp_Gather_Materials, true ).front().key );
    REQUIRE( first.get_mission_workers( gather ).size() == 1 );
    const npc_ptr chosen = talk_function::companion_choose_return( test.pos, base_camps::id, gather,
                           calendar::turn - 3_hours );
    REQUIRE( chosen );
    CHECK( chosen->getID() == local.getID() );
    CHECK( neighbour.has_companion_mission() );
    const auto here = npc_inspection_current_camp_actions( get_avatar() );
    REQUIRE( here.size() == 1 );
    CHECK( here.front().stable_id == npc_inspection_actor_id( local ) );
    get_avatar().setpos( get_map(), get_map().get_bub( other.get_bb_pos() ) );
    const auto there = npc_inspection_current_camp_actions( get_avatar() );
    get_avatar().setpos( get_map(), test.mid );
    REQUIRE( there.size() == 1 );
    CHECK( there.front().stable_id == npc_inspection_actor_id( neighbour ) );
    CHECK_FALSE( camp_board::at_center( tripoint_abs_omt( second.x(), second.y(), 1 ) ) );
    first.add_expansion( "faction_base_farm_0", test.pos + east, east );
    CHECK( camp_board::at_site( test.pos + east ) == &first );
    other.add_expansion( "faction_base_farm_0", second + west, west );
    CHECK_FALSE( camp_board::at_site( test.pos + east ) );
    CHECK( test.entry().resolve() == &first );
    other.remove_camp();
    CHECK_FALSE( camp_board::at_center( second ) );
    CHECK( camp_board::at_site( test.pos + east ) == &first );
}

TEST_CASE( "camp_board_entry_and_farm_previews_leave_loaded_submaps_untouched",
           "[camp][camp_board][missions]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    const point_rel_omt east{ 1, 0 };
    camp.add_expansion( "faction_base_farm_0", test.pos + east, east );
    const tripoint_bub_ms origin = here.get_bub( project_to<coords::ms>( test.pos + east ) );
    submap *home = MAPBUFFER.lookup_submap_cached( project_to<coords::sm>( here.get_abs( test.mid ) ) );
    submap *field = MAPBUFFER.lookup_submap_cached( project_to<coords::sm>( here.get_abs( origin ) ) );
    REQUIRE( home );
    REQUIRE( field );
    restore_on_out_of_scope<time_point> home_stamp( home->last_touched );
    restore_on_out_of_scope<time_point> field_stamp( field->last_touched );
    const time_point then = calendar::turn - 1_hours;
    home->last_touched = then;
    field->last_touched = then;
    SECTION( "Inspect workstations" ) {
        camp.scan_pseudo_items();
    }
    SECTION( "Browse farm listings" ) {
        camp_board::read( camp );
    }
    SECTION( "Radio listings at an existing camp" ) {
        camp.set_by_radio( true );
        camp_board::read( camp );
        camp.unload_camp_map();
        camp.set_by_radio( false );
    }
    SECTION( "The same farm has the same sunlight over the radio" ) {
        // Greenhouse soil bypasses seasonal temperature, but still needs
        // sunlight. The plot beside it is eligible for planting.
        here.ter_set( origin, ter_t_greenhouse_tilled );
        here.ter_set( origin + point::east, ter_t_dirtmound );
        here.ter_set( origin + point::west, ter_t_floor );
        here.ter_set( origin + tripoint::above, ter_t_open_air );
        here.build_outside_cache( origin.z() );
        const auto offered = [&]( bool by_radio ) {
            camp.set_by_radio( by_radio );
            return !camp_board::read( camp ).choices( Camp_Plant, false ).empty();
        };
        REQUIRE( offered( false ) );
        CHECK( offered( true ) );
        here.ter_set( origin + tripoint::above, ter_t_floor );
        here.build_outside_cache( origin.z() );
        REQUIRE_FALSE( offered( false ) );
        CHECK_FALSE( offered( true ) );
        camp.set_by_radio( false );
    }
    SECTION( "Preview an actual plot" ) {
        here.ter_set( origin, ter_t_dirtmound );
        here.furn_set( origin, furn_f_null );
        CHECK( camp.farm_action( east, farm_ops::plant ).first == 1 );
    }
    CHECK( home->last_touched == then );
    CHECK( field->last_touched == then );
}

TEST_CASE( "camp_board_farm_uses_current_plots_and_only_the_seeds_that_were_planted",
           "[camp][camp_board][missions]" )
{
    settlement test;
    const point_rel_omt east{ 1, 0 };
    basecamp &camp = test.camp();
    camp.add_expansion( "faction_base_farm_0", test.pos + east, east );
    const tripoint_bub_ms origin = get_map().get_bub( project_to<coords::ms>( test.pos + east ) );
    map &here = get_map();
    for( int x = 1; x <= 3; ++x ) {
        const tripoint_bub_ms square = origin + point( x, 1 );
        here.ter_set( square, ter_t_dirtmound );
        here.furn_set( square, furn_str_id::NULL_ID() );
        here.i_clear( square );
    }
    const auto worker = overmap_buffer.find_npc( test.post( point::north ).getID() );
    REQUIRE( worker );
    auto &cargo = worker->companion_mission_inv;
    cargo.insert( item( itype_seed_carrot ) );
    cargo.insert( item( itype_seed_carrot ) );
    cargo.insert( item( itype_seed_cucumber ) );
    REQUIRE( camp.farm_action( east, farm_ops::plant ).first == 3 );
    CHECK( cargo.size() == 3 );
    // One plot becomes unavailable between the departure and the return.
    here.ter_set( origin + point( 3, 1 ), ter_t_dirt );
    CHECK( camp.farm_action( east, farm_ops::plant, worker ).first == 2 );
    REQUIRE( cargo.size() == 1 );
    CHECK( cargo.begin()->typeId() == itype_seed_carrot );
    CHECK( camp.farm_action( east, farm_ops::plant ).first == 0 );
    const tripoint_bub_ms first = origin + point::south_east;
    const tripoint_bub_ms second = origin + point( 2, 1 );
    REQUIRE( here.i_at( first ).size() == 1 );
    REQUIRE( here.i_at( second ).size() == 1 );
    CHECK( here.i_at( first ).begin()->typeId() == itype_seed_cucumber );
    CHECK( here.i_at( second ).begin()->typeId() == itype_seed_carrot );
    CHECK( here.furn( first ) == furn_f_plant_seed.id() );
    CHECK( here.furn( second ) == furn_f_plant_seed.id() );
    here.furn_set( first, furn_f_plant_harvest );
    CHECK( camp.farm_action( east, farm_ops::harvest ).first == 1 );
    CHECK( camp.farm_action( east, farm_ops::harvest, worker ).first == 1 );
    CHECK( camp.farm_action( east, farm_ops::harvest ).first == 0 );
    CHECK( here.i_at( first ).empty() );
    CHECK_FALSE( here.has_furn( first ) );
    CHECK( here.i_at( second ).size() == 1 );
    CHECK( here.furn( second ) == furn_f_plant_seed.id() );
    CHECK( cargo.size() == 1 );
    CHECK_FALSE( here.i_at( get_avatar().pos_bub() ).empty() );
}

TEST_CASE( "camp_board_hide_site_relay_moves_partial_and_whole_stacks_between_the_correct_maps",
           "[camp][camp_board][missions]" )
{
    settlement test;
    npc &worker = test.post( point::north );
    const auto dest = test.pos + point_rel_omt( 12, 0 );
    const oter_id before = overmap_buffer.ter( dest );
    on_out_of_scope restore( [&]() {
        overmap_buffer.ter_set( dest, before );
    } );
    const tripoint_omt_ms stash( 11, 10, 0 );
    const tripoint_abs_ms remote = project_to<coords::ms>( dest ) + stash.raw();
    const tripoint_bub_ms from = test.mid + point::east;
    map &here = get_map();
    REQUIRE_FALSE( here.inbounds( here.get_bub( remote ) ) );
    tinymap bay;
    bay.load( dest, false );
    bay.furn_set( stash, furn_str_id::NULL_ID() );
    bay.i_clear( stash );
    item &stack = here.add_item( from, item( itype_tinder, calendar::turn, 17 ) );
    const item_location local( map_cursor( from ), &stack );
    CHECK_FALSE( om_set_hide_site( worker, dest, { { local, 18 } } ) );
    CHECK_FALSE( om_set_hide_site( worker, dest, { { local, 2 }, { local, 1 } } ) );
    CHECK_FALSE( om_set_hide_site( worker, dest, {}, { { local, 4 } } ) );
    CHECK( stack.charges == 17 );
    CHECK( bay.i_at( stash ).empty() );
    CHECK( worker.companion_mission_inv.empty() );
    CHECK( overmap_buffer.ter( dest ) == before );
    start( worker, test.pos, mission_id{ Camp_Relay_Hide_Site, "", {}, base_camps::base_dir },
           1_turns, 3_hours );
    stack.set_owner( faction_tacoma_commune );
    REQUIRE_FALSE( om_set_hide_site( worker, dest, { { local, 6 } } ) );
    stack.set_owner( faction_your_followers );
    craft_reservation_index::record hold;
    hold.craft_uid = 4242;
    hold.provider_item_uids.push_back( stack.uid().get_value() );
    hold.expires_at = calendar::turn + 1_hours;
    get_craft_reservations().set( hold );
    {
        on_out_of_scope release( [&]() {
            get_craft_reservations().erase( hold.craft_uid );
        } );
        REQUIRE_FALSE( om_set_hide_site( worker, dest, { { local, 6 } } ) );
        CHECK( stack.charges == 17 );
        CHECK( bay.i_at( stash ).empty() );
        CHECK( overmap_buffer.ter( dest ) == before );
    }
    REQUIRE( om_set_hide_site( worker, dest, { { local, 6 } } ) );
    REQUIRE( is_hide_site_stash( remote ) );
    REQUIRE( here.i_at( from ).size() == 1 );
    REQUIRE( bay.i_at( stash ).size() == 1 );
    CHECK( stack.charges == 11 );
    item &stored = *bay.i_at( stash ).begin();
    CHECK( stored.charges == 6 );
    const item_location distant( map_cursor( remote ), &stored );
    // The inbound picker looks at the same stack without bringing its
    // submap forward to the current turn. A cancelled trip leaves it alone.
    submap *remote_sm = MAPBUFFER.lookup_submap_cached( project_to<coords::sm>( remote ) );
    REQUIRE( remote_sm );
    {
        restore_on_out_of_scope<time_point> restore_stamp( remote_sm->last_touched );
        const time_point then = calendar::turn - 1_hours;
        remote_sm->last_touched = then;
        detailed_map_entry_counts entries;
        scoped_detailed_map_entry_counter count( entries );
        inspection_submaps terrain;
        tinymap preview;
        REQUIRE( preview.load_for_inspection( dest, terrain ) );
        REQUIRE( preview.i_at( stash ).size() == 1 );
        CHECK( &*preview.i_at( stash ).begin() == &stored );
        CHECK( stored.charges == 6 );
        CHECK( remote_sm->last_touched == then );
        CHECK( entries.loads == 0 );
        CHECK( entries.generations == 0 );
        CHECK( entries.saves == 0 );
    }
    stored.set_owner( faction_tacoma_commune );
    REQUIRE_FALSE( om_set_hide_site( worker, dest, { { local, 5 } }, { { distant, 2 } } ) );
    stored.set_owner( faction_your_followers );
    CHECK_FALSE( om_set_hide_site( worker, dest, { { local, 5 } }, { { distant, 7 } } ) );
    CHECK_FALSE( om_set_hide_site( worker, dest, { { distant, 1 } }, { { distant, 2 } } ) );
    CHECK( stack.charges == 11 );
    CHECK( stored.charges == 6 );
    CHECK( worker.companion_mission_inv.empty() );
    item &tool = here.add_item( from, item( itype_saw ) );
    REQUIRE( om_set_hide_site( worker, dest, { { item_location( map_cursor( from ), &tool ), 1 } },
    { { item_location( map_cursor( remote ), &stored ), 2 } } ) );
    CHECK( &get_map() == &here );
    REQUIRE( here.i_at( from ).size() == 1 );
    CHECK( here.i_at( from ).begin()->charges == 11 );
    REQUIRE( worker.companion_mission_inv.size() == 1 );
    CHECK( worker.companion_mission_inv.begin()->charges == 2 );
    CHECK( stored.charges == 4 );
    CHECK( bay.i_at( stash ).size() == 2 );
    const map_stack supplies = bay.i_at( stash );
    CHECK( std::count_if( supplies.begin(), supplies.end(), [&]( const item & it ) {
        return it.typeId() == itype_saw;
    } ) == 1 );
    bay.i_clear( stash );
}

#if defined(TILES)
TEST_CASE( "camp_board_return_to_visible_stock_should_not_allocate_world_items",
           "[.][camp_board_redraw_ui][isolated_process]" )
{
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    settlement test;
    map &here = get_map();
    const tripoint_bub_ms shelf = test.mid + point::east;
    test.zone( zone_type_CAMP_STORAGE, shelf );
    item &stock = here.add_item_or_charges( shelf, item( itype_stick ) );
    const int64_t stock_id = stock.uid().get_value();
    set_time_to_day();
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0, true );
    here.invalidate_visibility_cache();
    here.update_visibility_cache( 0 );
    REQUIRE( here.sees_some_items( shelf, get_avatar() ) );
    // The fallback symbol for stock without artwork is fetched again when
    // a dialog closes and the game draws the surrounding map.
    const std::shared_ptr<const tileset> ts =
        renderer_recovery_test_support::install_synthetic_bundle_with_highlight(
            "stock", "color_pixel_darken", 1, 1 );
    REQUIRE( ts );
    const std::unique_ptr<cata_tiles> tiles = renderer_recovery_test_support::make_test_tiles( ts );
    restore_on_out_of_scope<int> restore_x( POSX );
    restore_on_out_of_scope<int> restore_y( POSY );
    POSX = POSY = 2;
    const auto draw = [&]() {
        tiles->set_draw_cache_dirty();
        renderer_recovery_test_support::draw_test_map( *tiles, test.mid, 5, 5 );
    };
    draw();
    const int64_t next_uid = g->assign_item_uid();
    const std::string before = random_state();
    const camp_board::content view = camp_board::read( test.camp() );
    REQUIRE_FALSE( view.page( tab::stores ).empty() );
    draw();
    draw();
    CHECK( stock.uid().get_value() == stock_id );
    CHECK( g->assign_item_uid() == next_uid + 1 );
    CHECK( ( random_state() == before ) );
}

TEST_CASE( "camp_board_claims_only_the_unprotected_site_and_confirms_its_share_separately",
           "[.][camp_board_claim_ui][isolated_process]" )
{
    const bool plunder = GENERATE( false, true );
    CAPTURE( plunder );
    settlement test;
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms square = test.mid + point::south;
    const tripoint_abs_omt second = test.pos + point_rel_omt( 2, 0 );
    here.add_camp( second, "faction_camp" );
    basecamp *other = camp_board::at_center( second );
    REQUIRE( other );
    other->define_camp( second, "faction_base_bare_bones_NPC_camp_0", false );
    other->set_owner( faction_tacoma_commune );
    const std::string neighbour = saved( *other );
    basecamp &camp = test.camp();
    camp.set_owner( faction_tacoma_commune );
    faction &owner = *g->faction_manager_ptr->get( faction_tacoma_commune );
    restore_on_out_of_scope<faction> restore( owner );
    owner.relations[you.get_faction()->id.str()].reset();
    owner.consumes_food = true;
    owner.empty_food_supply();
    std::map<time_point, nutrients> food;
    food[calendar::turn_zero].calories = 20000 * 1000;
    owner.add_to_food_supply( food );
    const int likes = owner.likes_u;
    const int trust = owner.trusts_u;
    const int kcal = you.get_faction()->food_supply().kcal();
    const int moves = you.get_moves();
    const time_point now = calendar::turn;
    const camp_board::access entry = test.entry();
    REQUIRE_FALSE( entry.resolve() );
    npc &resident = spawn_npc( test.mid.xy() + point::east, "test_talker" );
    test.staff.push_back( resident.getID() );
    resident.set_fac( faction_tacoma_commune );

    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-claim" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int step = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( f.kind, step );
        REQUIRE( f.kind == "prompt" );
        REQUIRE( step < 4 );
        const std::string &text = f.payload.at( "text" );
        if( step < 2 ) {
            CHECK( text.find( "claim ownership" ) != std::string::npos );
        } else if( step == 2 ) {
            CHECK( text.find( "stores" ) != std::string::npos );
        } else {
            CHECK( text.find( "looting" ) != std::string::npos );
        }
        const bool yes = step == 1 || ( step == 2 && plunder );
        const auto choice = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
        [&]( const semantic_action_descriptor & a ) {
            return a.enabled && ( step == 3 ? a.id == "prompt.cancel" :
                                  a.id == "prompt.choose" && a.label.find( yes ? "YES" : "NO" ) == 0 );
        } );
        REQUIRE( choice != f.valid_actions.end() );
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                           std::to_string( ++step ), choice->id, choice->stable_id, {} } ) );
    } );
    iexamine::bulletin_board( you, square );
    REQUIRE( step == 0 );
    CHECK( camp.get_owner() == faction_tacoma_commune );
    resident.set_fac( faction_no_faction );
    iexamine::bulletin_board( resident, square );
    REQUIRE( step == 0 );
    iexamine::bulletin_board( you, square );
    REQUIRE( step == 1 );
    CHECK( camp.get_owner() == faction_tacoma_commune );
    CHECK( owner.food_supply().kcal() == 20000 );
    CHECK( you.get_faction()->food_supply().kcal() == kcal );
    iexamine::bulletin_board( you, square );
    manager.set_descriptor_observer( {} );
    CHECK( step == ( plunder ? 4 : 3 ) );
    CHECK( entry.resolve() == &camp );
    CHECK( camp.get_owner() == faction_your_followers );
    CHECK( owner.likes_u == likes - ( plunder ? 100 : 0 ) );
    CHECK( owner.trusts_u == trust - ( plunder ? 100 : 0 ) );
    CHECK( owner.food_supply().kcal() == ( plunder ? 10000 : 20000 ) );
    CHECK( you.get_faction()->food_supply().kcal() == kcal + ( plunder ? 10000 : 0 ) );
    CHECK( saved( *other ) == neighbour );
    CHECK( you.get_moves() == moves );
    CHECK( calendar::turn == now );
}

TEST_CASE( "camp_board_pointer_matches_the_visible_worker_and_rejects_a_stale_release",
           "[.][camp_board_pointer_ui][isolated_process]" )
{
    settlement test;
    const character_id first = test.post( point::east ).getID();
    const character_id second = test.post( point::west ).getID();
    const std::string before = saved( test.camp() );
    const int moves = get_avatar().get_moves();
    const time_point now = calendar::turn;

    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    camp_board::board_window screen;
    screen.data = camp_board::read( test.camp() );
    screen.select_tab( tab::duties );
    const std::string fishing = "duty:" + ACT_MULTIPLE_FISH.str();
    REQUIRE( screen.select( fishing ) );
    screen.show();
    REQUIRE( screen.fits() );
    REQUIRE( screen.keys.is_registered_action( "CLICK_AND_DRAG" ) );
    REQUIRE( screen.keys.is_registered_action( "SELECT" ) );
    const auto find = [&]( const std::string & action, character_id id = character_id() ) {
        const auto button = std::find_if( screen.targets.begin(), screen.targets.end(),
        [&]( const camp_board::hit & target ) {
            return target.action == action && target.worker == id &&
                   ( action != "ROW" || target.key == fishing );
        } );
        REQUIRE( button != screen.targets.end() );
        return button->start;
    };
    const point a = find( "ROW", first );
    const point b = find( "ROW", second );
    screen.worker = first;
    CHECK( screen.pointer_action( "CLICK_AND_DRAG", b ).empty() );
    CHECK( screen.pointer_action( "SELECT", a ).empty() );
    CHECK( screen.worker == first );
    CHECK( screen.pointer_action( "CLICK_AND_DRAG", std::nullopt ).empty() );
    CHECK( screen.pointer_action( "SELECT", a ).empty() );
    CHECK( screen.pointer_action( "CLICK_AND_DRAG", b ).empty() );
    CHECK( screen.pointer_action( "SELECT", b ).empty() );
    CHECK( screen.worker == second );
    CHECK( screen.pointer_action( "CLICK_AND_DRAG", b ).empty() );
    CHECK( screen.pointer_action( "SELECT", b + point::east ) == "CONFIRM" );
    CHECK( screen.pointer_action( "CLICK_AND_DRAG", b ).empty() );
    screen.focus().filter = "no matching duty";
    screen.refresh();
    screen.show();
    CHECK_FALSE( screen.selected() );
    CHECK( screen.targets.end() == std::find_if( screen.targets.begin(), screen.targets.end(),
    []( const camp_board::hit & target ) {
        return target.action == "ROW" || target.action == "CONFIRM";
    } ) );
    screen.focus().filter.clear();
    screen.refresh();
    screen.show();
    CHECK( screen.pointer_action( "SELECT", b ).empty() );
    // A terminal can deliver a click as a single event.
    CHECK( screen.pointer_action( "SELECT", b ) == "CONFIRM" );
    CHECK( screen.pointer_action( "SELECT", find( "CAMP_ZONE" ) ) == "CAMP_ZONE" );
    CHECK( screen.pointer_action( "SELECT", find( "CAMP_BULK" ) ) == "CAMP_BULK" );
    CHECK( screen.pointer_action( "SCROLL_DOWN", a ) == "DOWN" );
    CHECK( screen.pointer_action( "SCROLL_DOWN", screen.info ) == "SCROLL_MISSION_INFO_DOWN" );
    CHECK( screen.worker == second );
    CHECK( saved( test.camp() ) == before );
    CHECK( get_avatar().get_moves() == moves );
    CHECK( calendar::turn == now );
}

TEST_CASE( "camp_board_native_selector_reopens_after_cancel_without_touching_a_legacy_save",
           "[.][camp_board_ui][isolated_process]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    const tripoint_abs_ms board = camp.get_bb_pos();
    test.zone( zone_type_CAMP_STORAGE, test.mid + point::north );
    test.zone( zone_type_CAMP_FOOD, test.mid + point::west );
    REQUIRE( camp.queue_crafting_request( *recipe_tinder, 1, worker, "", "", character_id() ) == 1 );
    camp.set_bb_pos( tripoint_abs_ms::zero );
    const tripoint_abs_ms old_drop = get_map().get_abs( test.mid + point::west );
    camp.set_dumping_spot( old_drop );
    const std::string before = saved( camp );
    const auto liquid = camp.get_liquid_dumping_spot();
    const time_point turn = calendar::turn;
    const int moves = get_avatar().get_moves();
    const int kcal = camp.get_owner()->food_supply().kcal();

    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    // A wide game viewport can extend past the board. Its HUD can
    // construct real items on redraw, even when the map is unchanged.
    int world_redraws = 0;
    ui_adaptor world;
    world.position_absolute( point::zero, point( 2048, 1440 ) );
    world.on_redraw( [&]( ui_adaptor & ) {
        ++world_redraws;
    } );
    semantic_surface_manager manager( "camp-actions" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int step = 0;
    std::string first_job;
    int64_t before_review = 0;
    std::string review_rng;
    const int64_t next_uid = g->assign_item_uid();
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        INFO( f.kind );
        INFO( step );
        std::string action;
        std::optional<std::string> target;
        std::map<std::string, std::string> parameters;
        if( f.kind == "basecamp_mission_selector" ) {
            REQUIRE( f.payload.at( "camp_id" ) == test.pos.to_string() );
            REQUIRE( f.payload.at( "radio" ) == "false" );
            if( step < 7 ) {
                world.invalidate_ui();
                CHECK( f.payload.at( "page" ) == camp_board::title( static_cast<tab>( step ) ) );
                action = "camp.tab";
                target = std::to_string( step == 6 ? 4 : step + 2 );
            } else if( step == 7 ) {
                first_job = f.payload.at( "selected" );
                action = "camp.page_down";
            } else if( step == 8 ) {
                action = "camp.page_up";
            } else if( step == 9 ) {
                CHECK( f.payload.at( "selected" ) == first_job );
                CHECK( world_redraws == 0 );
                CHECK( g->assign_item_uid() == next_uid + 1 );
                action = "camp.start_gather_materials";
                target = test.pos.to_string();
            } else if( step == 12 ) {
                CHECK( f.payload.at( "page" ) == camp_board::title( tab::missions ) );
                CHECK( f.payload.at( "selected" ).find( "Camp_Gather_Materials" ) != std::string::npos );
                action = "camp.tab";
                target = "6";
            } else if( step == 13 ) {
                const auto requests = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
                []( const semantic_action_descriptor & a ) {
                    return a.id == "camp.select" && a.stable_id.find( "Camp_Requests" ) != std::string::npos;
                } );
                REQUIRE( requests != f.valid_actions.end() );
                action = requests->id;
                target = requests->stable_id;
            } else if( step == 14 ) {
                before_review = g->assign_item_uid();
                review_rng = random_state();
                action = "camp.confirm";
                target = f.payload.at( "selected" );
            } else {
                REQUIRE( step == 25 );
                CHECK( f.payload.at( "selected" ).find( "Camp_Requests" ) != std::string::npos );
                CHECK( world_redraws == 0 );
                CHECK( g->assign_item_uid() == before_review + 1 );
                CHECK( ( review_rng == random_state() ) );
                action = "camp.close";
            }
        } else if( step == 15 || step == 17 || step == 19 || step == 20 ) {
            REQUIRE( f.kind == "menu" );
            // Review the order, then inspect the facilities through the sibling
            // Craft a batch entry. Neither picker has committed anything.
            const std::string prefix = step == 15 ? "#1 " : step == 20 ? "Center" : "Craft a batch";
            if( step == 20 ) {
                CHECK( g->assign_item_uid() == before_review + 1 );
                CHECK( ( review_rng == random_state() ) );
                before_review = g->assign_item_uid();
                review_rng = random_state();
            }
            const auto order = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
            [&]( const semantic_action_descriptor & a ) {
                return a.id == "menu.choose" && a.label.find( prefix ) == 0;
            } );
            REQUIRE( order != f.valid_actions.end() );
            action = order->id;
            target = order->stable_id;
        } else if( step >= 21 && step <= 23 ) {
            REQUIRE( f.kind == "crafting" );
            action = step == 21 ? "craft.filter" : "craft.cancel";
            if( step == 21 ) {
                parameters.emplace( "text", "tinder" );
            } else {
                CHECK( f.payload.at( "filter" ) == ( step == 22 ? "tinder" : "" ) );
            }
        } else if( step == 10 || step == 16 || step == 18 || step == 24 ) {
            REQUIRE( f.kind == "menu" );
            action = "menu.cancel";
        } else {
            REQUIRE( step == 11 );
            REQUIRE( f.kind == "prompt" );
            action = "prompt.cancel";
        }
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                           std::to_string( ++step ), action, target, parameters } ) );
    } );
    REQUIRE( camp_board::open( camp, nullptr, false, board ) );
    CHECK( step == 26 );
    ui_manager::redraw();
    CHECK( world_redraws > 0 );
    CHECK_FALSE( worker.has_companion_mission() );
    CHECK( calendar::turn == turn );
    CHECK( get_avatar().get_moves() == moves );
    CHECK( camp.get_owner()->food_supply().kcal() == kcal );
    CHECK( camp.get_bb_pos() == tripoint_abs_ms::zero );
    CHECK( camp.get_dumping_spot() == old_drop );
    CHECK( camp.get_liquid_dumping_spot() == liquid );
    CHECK( ( saved( camp ) == before ) );
}

TEST_CASE( "camp_board_first_delivery_uses_the_examined_board_without_writing_on_open",
           "[.][camp_board_delivery_ui][isolated_process]" )
{
    settlement test;
    map &here = get_map();
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    const tripoint_abs_ms board = camp.get_bb_pos();
    const tripoint_abs_ms expected = board + point::north;
    const tripoint_abs_ms corner = project_to<coords::ms>( test.pos );
    REQUIRE( board != corner );
    // A physical visit identifies this particular board even on a site with two.
    here.furn_set( test.mid + point::west, furn_f_bulletin );
    camp.set_bb_pos( tripoint_abs_ms::zero );
    CHECK( camp_board::origin( camp, here ) == corner );
    const mission_id work{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    start( worker, test.pos, work, 5_minutes, -1_turns );
    const int id = camp.add_crafting_request( *recipe_tinder, 1, work, worker );
    worker.companion_mission_inv.insert( item( itype_tinder, calendar::turn, 50 ) );
    const std::string before = saved( camp );
    const time_point now = calendar::turn;
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-first-delivery" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int step = 0;
    bool receive = false;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( step, f.kind );
        REQUIRE( ++step < 8 );
        std::string action;
        std::optional<std::string> target;
        if( f.kind == "basecamp_mission_selector" ) {
            action = "camp.close";
            if( worker.has_companion_mission() ) {
                CHECK( camp.get_bb_pos() == tripoint_abs_ms::zero );
                CHECK( camp_board::origin( camp, here ) == board );
                CHECK( here.i_at( here.get_bub( expected ) ).empty() );
                if( receive ) {
                    action = "camp.confirm";
                    target = f.payload.at( "selected" );
                    REQUIRE( target->find( "Camp_Crafting" ) != std::string::npos );
                }
            }
        } else {
            REQUIRE( f.kind == "prompt" );
            action = "prompt.cancel";
        }
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id, std::to_string( step ),
                                           action, target, {} } ) );
    } );
    REQUIRE( camp_board::open( camp, nullptr, false, board ) );
    REQUIRE( saved( camp ) == before );
    REQUIRE( worker.has_companion_mission() );
    receive = true;
    REQUIRE( camp_board::open( camp, nullptr, false, board ) );
    CHECK_FALSE( worker.has_companion_mission() );
    CHECK_FALSE( camp.receive_crafting_request( id ) );
    CHECK( calendar::turn == now );
    CHECK( camp.get_bb_pos() == board );
    CHECK( camp.get_dumping_spot() == expected );
    CHECK( here.i_at( here.get_bub( corner + point::north ) ).empty() );
    const map_stack stock = here.i_at( here.get_bub( expected ) );
    REQUIRE( stock.size() == 1 );
    CHECK( stock.begin()->typeId() == itype_tinder );
    CHECK( stock.begin()->charges == 50 );
}

TEST_CASE( "camp_board_stations_only_the_selected_follower_and_refreshes_both_rosters",
           "[.][camp_board_station_ui][isolated_process]" )
{
    settlement test;
    set_time_to_day();
    basecamp &camp = test.camp();
    npc &other = test.post( point::north );
    npc &worker = test.post( point::east );
    other.name = worker.name = "Robin Brook";
    for( npc *person : {
             &other, &worker
         } ) {
        camp.remove_assignee( person->getID() );
        talk_function::stop_guard( *person );
    }
    get_map().invalidate_map_cache( 0 );
    get_map().build_map_cache( 0, true );
    REQUIRE( camp_board::can_station( camp, worker ) );
    REQUIRE( camp_board::can_station( camp, other ) );
    const std::string id = "character:" + std::to_string( worker.getID().get_value() );
    const time_point now = calendar::turn;
    const int kcal = get_avatar().get_faction()->food_supply().kcal();
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    restore_on_out_of_scope<int> width( FULL_SCREEN_WIDTH );
    restore_on_out_of_scope<int> height( FULL_SCREEN_HEIGHT );
    FULL_SCREEN_WIDTH = EVEN_MINIMUM_TERM_WIDTH;
    FULL_SCREEN_HEIGHT = EVEN_MINIMUM_TERM_HEIGHT;
    semantic_surface_manager manager( "camp-station" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int step = 0;
    bool refused = false;
    std::string station;
    manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
        if( receipt.request_id == "stale" ) {
            REQUIRE_FALSE( receipt.accepted );
            REQUIRE( receipt.rejection_reason == "stale_worker" );
            refused = true;
            REQUIRE( manager.top() );
            const auto &picker = *manager.top();
            worker.set_attitude( NPCATT_FOLLOW );
            REQUIRE( manager.submit_request( { manager.run_id(), picker.surface_id, picker.frame_id,
                                               "cancel", "camp_assignment.close", std::nullopt, {} } ) );
        }
    } );
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( step, f.kind );
        std::string action;
        std::optional<std::string> target;
        if( f.kind == "basecamp_mission_selector" ) {
            REQUIRE( f.payload.at( "camp_id" ) == test.pos.to_string() );
            if( step == 0 ) {
                action = "camp.tab";
                target = "2";
            } else if( step == 1 ) {
                const auto row = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
                []( const semantic_action_descriptor & a ) {
                    return a.id == "camp.select" && a.stable_id.find( "Camp_Assign_Workers" ) != std::string::npos;
                } );
                REQUIRE( row != f.valid_actions.end() );
                action = row->id;
                station = row->stable_id;
                target = station;
            } else {
                CHECK( f.payload.at( "selected" ) == station );
                if( step == 8 ) {
                    action = "camp.close";
                } else {
                    REQUIRE( ( step == 2 || step == 4 ) );
                    CHECK_FALSE( worker.assigned_camp );
                    CHECK_FALSE( other.assigned_camp );
                    action = "camp.confirm";
                    target = station;
                }
            }
        } else if( f.kind == "basecamp_follower_assignment" ) {
            REQUIRE( f.payload.at( "camp_site" ) == test.pos.to_string() );
            if( step == 7 ) {
                CHECK( f.payload.at( "available_follower_count" ) == "1" );
                CHECK( std::none_of( f.valid_actions.begin(), f.valid_actions.end(),
                [&]( const semantic_action_descriptor & a ) {
                    return a.stable_id == id;
                } ) );
                action = "camp_assignment.close";
            } else {
                REQUIRE( ( step == 3 || step == 5 ) );
                REQUIRE( f.payload.at( "available_follower_count" ) == "2" );
                action = "camp_assignment.station_follower";
                target = id;
                if( step == 3 ) {
                    worker.set_attitude( NPCATT_NULL );
                }
            }
        } else {
            REQUIRE( step == 6 );
            REQUIRE( f.kind == "basecamp_worker_assignment" );
            CHECK( f.payload.at( "assigned_worker_count" ) == "1" );
            CHECK( std::any_of( f.valid_actions.begin(), f.valid_actions.end(),
            [&]( const semantic_action_descriptor & a ) {
                return a.id == "camp_assignment.edit_worker_jobs" && a.stable_id == id;
            } ) );
            action = "camp_assignment.close";
        }
        const std::string request = step == 3 ? "stale" : std::to_string( step );
        ++step;
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id, request, action, target, {} } ) );
    } );
    REQUIRE( camp_board::open( camp, nullptr, false, camp.get_bb_pos() ) );
    CHECK( step == 9 );
    CHECK( refused );
    CHECK( worker.assigned_camp == test.pos );
    CHECK( worker.chatbin.first_topic == "TALK_FRIEND_CAMP_RESIDENT" );
    CHECK( worker.mission == NPC_MISSION_CAMP_RESIDENT );
    CHECK_FALSE( other.assigned_camp );
    CHECK( other.is_following() );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == kcal );
    CHECK( calendar::turn == now );
}

TEST_CASE( "camp_board_follower_manager_keeps_a_nearby_speaker_without_radios_local",
           "[.][camp_board_contact_ui][isolated_process]" )
{
    settlement test;
    npc &speaker = test.post( point::east );
    avatar &you = get_avatar();
    const std::string id = std::to_string( speaker.getID().get_value() );
    const std::string before = saved( test.camp() );
    const time_point now = calendar::turn;
    const int moves = you.get_moves();
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-contact" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    restore_on_out_of_scope<bool> radio( you.dialogue_by_radio );
    test_mode = false;
    int step = 0;
    for( bool equipped : {
             false, true
         } ) {
        CAPTURE( equipped );
        if( equipped ) {
            for( Character *endpoint : std::array<Character *, 2> { &you, &speaker } ) {
                endpoint->set_wielded_item( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                                            calendar::turn ) );
                endpoint->clear_inventory_search_cache();
            }
        }
        REQUIRE( can_contact( you, speaker ) );
        REQUIRE( ( can_radio_contact( you, speaker ) == radio_contact_result::YES ) == equipped );
        bool entered = false;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( f.kind, step );
            REQUIRE( step < 8 );
            std::string action;
            std::optional<std::string> target;
            if( f.kind == "faction_manager" ) {
                action = "faction_manager.contact";
                target = id;
            } else if( f.kind == "dialogue" ) {
                REQUIRE( f.payload.at( "speaker_id" ) == id );
                const auto work = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
                []( const semantic_action_descriptor & a ) {
                    return a.id == "dialogue.choose" && a.enabled &&
                           a.label.find( "Show me what needs to be done at the camp" ) != std::string::npos;
                } );
                REQUIRE( work != f.valid_actions.end() );
                action = work->id;
                target = work->stable_id;
            } else if( f.kind == "prompt" ) {
                FAIL_CHECK( f.payload.at( "text" ) );
                action = "prompt.cancel";
            } else {
                REQUIRE( f.kind == "basecamp_mission_selector" );
                CHECK( f.payload.at( "radio" ) == ( equipped ? "true" : "false" ) );
                CHECK( f.payload.at( "camp_id" ) == test.pos.to_string() );
                CHECK( f.payload.at( "job_assignment_available" ) == ( equipped ? "false" : "true" ) );
                entered = true;
                action = "camp.close";
            }
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               std::to_string( ++step ), action, target, {} } ) );
        } );
        you.dialogue_by_radio = !equipped;
        faction_ui ui;
        CHECK( ui.execute() );
        CHECK( entered );
        CHECK( you.dialogue_by_radio == !equipped );
        CHECK_FALSE( test.camp().accessed_by_radio() );
        CHECK( saved( test.camp() ) == before );
        CHECK( calendar::turn == now );
        CHECK( you.get_moves() == moves );
    }
}

TEST_CASE( "camp_board_follower_manager_checks_the_map_before_reviewing_a_deployed_job",
           "[.][camp_board_deployed_ui][isolated_process]" )
{
    settlement test;
    avatar &you = get_avatar();
    npc &speaker = test.post( point::east );
    const std::string id = std::to_string( speaker.getID().get_value() );
    const mission_id job{ Camp_Gather_Materials, "", {}, base_camps::base_dir };
    const tripoint_abs_omt other = test.pos + point_rel_omt( 3, 0 );
    basecamp site( "North", other );
    site.set_owner( faction_your_followers );
    site.add_expansion( "faction_base_bare_bones_NPC_camp_0", other, base_camps::base_dir );
    site.set_bb_pos( project_to<coords::ms>( other ) + point( SEEX + 1, SEEY ) );
    overmap_buffer.add_camp( site );
    basecamp *target = camp_board::at_center( other );
    REQUIRE( target );
    REQUIRE_FALSE( camp_board::local_map_available( *target ) );
    test.camp().remove_assignee( speaker.getID() );
    start( speaker, other, job, 3_hours, 0_turns );
    for( Character *endpoint : std::array<Character *, 2> { &you, &speaker } ) {
        endpoint->set_wielded_item( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                                    calendar::turn ) );
        endpoint->clear_inventory_search_cache();
    }
    REQUIRE( can_contact( you, speaker ) );
    REQUIRE( can_radio_contact( you, speaker ) == radio_contact_result::YES );
    const std::string before = saved( *target );
    const int kcal = you.get_faction()->food_supply().kcal();
    const time_point now = calendar::turn;
    const int moves = you.get_moves();
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-deployed-contact" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int opened = 0;
    int sequence = 0;
    for( int attempt = 0; attempt < 3; ++attempt ) {
        CAPTURE( attempt );
        std::vector<semantic_action_receipt> receipts;
        manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
            receipts.push_back( receipt );
        } );
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( f.kind );
            const auto request = [&]( const std::string & action,
            const std::optional<std::string> &target_id ) {
                REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                                   std::to_string( ++sequence ), action, target_id, {} } ) );
            };
            if( f.kind == "faction_manager" ) {
                const auto pick = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
                [&]( const semantic_action_descriptor & a ) {
                    return a.id == "faction_manager.contact" && a.stable_id == id;
                } );
                REQUIRE( pick != f.valid_actions.end() );
                CHECK( pick->enabled == ( attempt != 2 ) );
                if( attempt != 2 ) {
                    CHECK( pick->label.find( "(radio)" ) != std::string::npos );
                }
                if( attempt == 1 ) {
                    you.set_wielded_item( item() );
                    you.clear_inventory_search_cache();
                }
                request( "faction_manager.contact", id );
                if( attempt != 0 ) {
                    request( "faction_manager.close", std::nullopt );
                }
            } else {
                REQUIRE( f.kind == "basecamp_mission_selector" );
                REQUIRE( attempt == 0 );
                ++opened;
                CHECK( f.payload.at( "radio" ) == "true" );
                CHECK( f.payload.at( "camp_id" ) == other.to_string() );
                CHECK( f.payload.at( "job_assignment_available" ) == "false" );
                request( "camp.close", std::nullopt );
            }
        } );
        faction_ui ui;
        ui.execute();
        manager.set_descriptor_observer( {} );
        manager.set_receipt_observer( {} );
        // The previous camp.close can also be acknowledged on this frame.
        const auto call = std::find_if( receipts.begin(), receipts.end(),
        []( const semantic_action_receipt & receipt ) {
            return receipt.action_id == "faction_manager.contact";
        } );
        REQUIRE( call != receipts.end() );
        CHECK( call->accepted == ( attempt == 0 ) );
        if( attempt == 1 ) {
            CHECK( call->rejection_reason == "stale_or_unavailable_follower" );
        }
        CHECK( opened == 1 );
        CHECK_FALSE( target->accessed_by_radio() );
        CHECK( saved( *target ) == before );
        CHECK( calendar::turn == now );
        CHECK( you.get_moves() == moves );
        CHECK( you.get_faction()->food_supply().kcal() == kcal );
        CHECK( speaker.has_companion_mission() );
    }
}

TEST_CASE( "camp_board_remote_survey_returns_center_on_the_camp_and_leave_another_farm_alone",
           "[.][camp_board_survey_ui][isolated_process]" )
{
    settlement test;
    const point_rel_omt east( 1, 0 );
    const tripoint_abs_omt farm = test.pos + east;
    const tripoint_abs_omt other = farm + east;
    get_map().add_camp( other, "faction_camp" );
    basecamp *neighbor = camp_board::at_center( other );
    REQUIRE( neighbor );
    neighbor->set_owner( faction_your_followers );
    neighbor->define_camp( other, "faction_base_bare_bones_NPC_camp_0", false );
    neighbor->add_expansion( "faction_base_farm_0", farm, point_rel_omt( -1, 0 ) );
    const oter_id terrain = overmap_buffer.ter( farm );
    const om_vision_level vision = overmap_buffer.seen( farm );
    on_out_of_scope restore( [&]() {
        overmap_buffer.ter_set( farm, terrain );
        overmap_buffer.set_seen( farm, vision );
    } );
    overmap_buffer.ter_set( farm, oter_id( "field" ) );
    overmap_buffer.set_seen( farm, om_vision_level::full );
    const std::string before = saved( *neighbor );
    basecamp &camp = test.camp();
    npc &speaker = test.post( point::north );
    npc &worker = test.post( point::west );
    avatar &you = get_avatar();
    you.setpos( get_map(), test.mid + point( -2 * SEEX, 0 ) );
    REQUIRE( you.pos_abs_omt() != test.pos );
    for( Character *endpoint : std::array<Character *, 2> { &you, &speaker } ) {
        endpoint->set_wielded_item( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                                    calendar::turn ) );
        endpoint->clear_inventory_search_cache();
    }
    REQUIRE( can_radio_contact( you, speaker ) == radio_contact_result::YES );
    const int kcal = you.get_faction()->food_supply().kcal();
    const time_point now = calendar::turn;
    const int moves = you.get_moves();
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    restore_on_out_of_scope<bool> overmap_tiles( use_tiles_overmap );
    use_tiles_overmap = false;
    semantic_surface_manager manager( "camp-surveys" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int sequence = 0;
    for( const mission_kind kind : {
             Camp_Survey_Field, Camp_Survey_Expansion
         } ) {
        const mission_id job{ kind, "", {}, base_camps::base_dir };
        start( worker, test.pos, job, 3_hours + 1_turns, -1_turns );
        const camp_board::rows returns = camp_board::read( camp ).choices( kind, true );
        REQUIRE( returns.size() == 1 );
        const std::string &key = returns.front().key;
        int step = 0;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( kind, step, f.kind );
            std::string action;
            std::string target;
            if( step == 0 || step == 1 || step == 6 ) {
                REQUIRE( f.kind == "basecamp_mission_selector" );
                CHECK( f.payload.at( "radio" ) == "true" );
                CHECK( f.payload.at( "camp_id" ) == test.pos.to_string() );
                if( step != 0 ) {
                    CHECK( f.payload.at( "selected" ) == key );
                }
                action = step == 0 ? "camp.select" : step == 1 ? "camp.confirm" : "camp.close";
                target = step == 6 ? "" : key;
            } else if( step == 4 ) {
                REQUIRE( f.kind == "prompt" );
                CHECK( f.payload.at( "text" ).find( "already occupies" ) != std::string::npos );
                action = "prompt.choose";
                target = "NO";
            } else {
                REQUIRE( step < 6 );
                REQUIRE( f.kind == "overmap" );
                REQUIRE( f.payload.at( "cursor_position" ) == ( step == 3 ? farm : test.pos ).to_string() );
                action = step == 2 ? "overmap.move_cursor" : step == 3 ? "overmap.select" : "overmap.close";
                target = step == 2 ? "east" : step == 3 ? f.payload.at( "selected_stable_id" ) : "";
            }
            const auto choice = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
            [&]( const semantic_action_descriptor & a ) {
                return a.enabled && a.id == action && ( a.stable_id == target || a.label == target );
            } );
            REQUIRE( choice != f.valid_actions.end() );
            ++step;
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               std::to_string( ++sequence ), action, choice->stable_id, {} } ) );
        } );
        REQUIRE( camp_board::open( camp, &speaker, true ) );
        manager.set_descriptor_observer( {} );
        REQUIRE( step == 7 );
        CHECK( saved( *neighbor ) == before );
        CHECK( overmap_buffer.ter( farm ) == oter_id( "field" ) );
        CHECK( camp_board::at_site( farm ) == neighbor );
        CHECK( camp_board::ready( worker ) );
        CHECK( worker.get_companion_mission().miss_id.id == kind );
        CHECK( you.get_faction()->food_supply().kcal() == kcal );
        CHECK( calendar::turn == now );
        CHECK( you.get_moves() == moves );
        worker.reset_companion_mission();
    }

    // A player's note can have the same text as the range overlay.
    const std::string min_note = "Y;X: MIN RANGE";
    const std::string old_note = overmap_buffer.note( farm );
    on_out_of_scope restore_note( [&]() {
        overmap_buffer.delete_note( farm );
        if( !old_note.empty() ) {
            overmap_buffer.add_note( farm, old_note );
        }
    } );
    const tripoint_abs_omt forest = test.pos + point_rel_omt( 0, 1 );
    const oter_id original = overmap_buffer.ter( forest );
    const om_vision_level prior = overmap_buffer.seen( forest );
    on_out_of_scope restore_forest( [&]() {
        overmap_buffer.ter_set( forest, original );
        overmap_buffer.set_seen( forest, prior );
    } );
    overmap_buffer.ter_set( forest, oter_id( "forest" ) );
    overmap_buffer.set_seen( forest, om_vision_level::full );
    const tripoint_abs_sm start_sm = project_to<coords::sm>( forest );
    const tripoint_bub_ms young = get_map().get_bub( project_to<coords::ms>( forest ) );
    const tripoint_bub_ms pine = young + tripoint::above;
    get_map().ter_set( young, ter_t_tree_young );
    get_map().ter_set( pine, ter_t_tree_pine );
    submap *lower = MAPBUFFER.lookup_submap_cached( start_sm );
    submap *upper = MAPBUFFER.lookup_submap_cached( start_sm + tripoint::above );
    REQUIRE( lower );
    REQUIRE( upper );
    restore_on_out_of_scope<time_point> restore_lower( lower->last_touched );
    restore_on_out_of_scope<time_point> restore_upper( upper->last_touched );
    const time_point then = now - 1_hours;
    lower->last_touched = upper->last_touched = then;
    worker.set_skill_level( skill_fabrication, 3 );
    {
        inspection_submaps terrain;
        smallmap preview;
        REQUIRE( preview.load_for_inspection( forest, terrain ) );
        CHECK( preview.ter( tripoint_omt_ms( 0, 0, 0 ) ) == ter_t_tree_young );
        CHECK( preview.ter( tripoint_omt_ms( 0, 0, 1 ) ) == ter_t_tree_pine );
    }
    for( const mission_kind kind : {
             Camp_Cut_Logs, Camp_Clearcut
         } ) {
        CAPTURE( kind );
        overmap_buffer.add_note( farm, min_note );
        REQUIRE( overmap_buffer.note( farm ) == min_note );
        const camp_board::rows jobs = camp_board::read( camp ).choices( kind, false );
        REQUIRE( jobs.size() == 1 );
        const std::string &key = jobs.front().key;
        // Back out at the destination, the estimate and the worker picker.
        for( const int cancel : {
                 3, 5, 6
             } ) {
            CAPTURE( cancel );
            detailed_map_entry_counts entries;
            scoped_detailed_map_entry_counter count( entries );
            std::string random;
            const int64_t next_uid = g->assign_item_uid();
            int step = 0;
            manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
                CAPTURE( kind, step, f.kind );
                std::string action;
                std::string target;
                if( step == 3 && f.kind == "prompt" ) {
                    REQUIRE( kind == Camp_Clearcut );
                    action = "prompt.cancel";
                } else if( step == 3 ) {
                    REQUIRE( f.kind == "overmap" );
                    CHECK( f.payload.at( "cursor_position" ) == test.pos.to_string() );
                    CHECK( overmap_buffer.note( farm ) == min_note );
                    CHECK_FALSE( overmap_buffer.has_note( forest ) );
                    CHECK( g->overmap_data.markers.note_at( forest ) == min_note );
                    action = cancel == 3 ? "overmap.close" : "overmap.move_cursor";
                    target = cancel == 3 ? "" : "south";
                    ++step;
                } else if( step == 4 && cancel >= 5 ) {
                    REQUIRE( f.kind == "overmap" );
                    CHECK( f.payload.at( "cursor_position" ) == forest.to_string() );
                    random = random_state();
                    action = "overmap.select";
                    target = f.payload.at( "selected_stable_id" );
                    ++step;
                } else if( step == 5 && cancel >= 5 ) {
                    REQUIRE( f.kind == "prompt" );
                    CHECK( f.payload.at( "text" ).find( "Trip Estimate" ) != std::string::npos );
                    action = "prompt.choose";
                    target = cancel == 5 ? "NO" : "YES";
                    ++step;
                } else if( step == 6 && cancel == 6 ) {
                    REQUIRE( f.kind == "menu" );
                    action = "menu.cancel";
                    ++step;
                } else if( step == 7 && cancel == 6 && f.kind == "prompt" ) {
                    CHECK( f.payload.at( "text" ).find( "send no one" ) != std::string::npos );
                    action = "prompt.cancel";
                } else {
                    REQUIRE( f.kind == "basecamp_mission_selector" );
                    REQUIRE( step <= cancel + 1 );
                    CHECK( f.payload.at( "radio" ) == "true" );
                    if( step == 0 ) {
                        action = "camp.tab";
                        target = "4";
                    } else if( step < 3 ) {
                        action = step == 1 ? "camp.select" : "camp.confirm";
                        target = key;
                    } else {
                        CHECK( f.payload.at( "selected" ) == key );
                        action = "camp.close";
                    }
                    ++step;
                }
                const auto choice = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
                [&]( const semantic_action_descriptor & a ) {
                    return a.enabled && a.id == action && ( a.stable_id == target || a.label == target );
                } );
                REQUIRE( choice != f.valid_actions.end() );
                REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                                   std::to_string( ++sequence ), action, choice->stable_id, {} } ) );
            } );
            REQUIRE( camp_board::open( camp, &speaker, true ) );
            manager.set_descriptor_observer( {} );
            REQUIRE( step == cancel + 2 );
            if( !random.empty() ) {
                CHECK( ( random_state() == random ) );
            }
            CHECK( g->assign_item_uid() == next_uid + 1 );
            CHECK( lower->last_touched == then );
            CHECK( upper->last_touched == then );
            CHECK( get_map().ter( young ) == ter_t_tree_young );
            CHECK( get_map().ter( pine ) == ter_t_tree_pine );
            CHECK( entries.loads == 0 );
            CHECK( entries.generations == 0 );
            CHECK( entries.saves == 0 );
            CHECK_FALSE( worker.has_companion_mission() );
            CHECK_FALSE( speaker.has_companion_mission() );
            CHECK( overmap_buffer.note( farm ) == min_note );
            CHECK( g->overmap_data.markers.note_at( test.pos + point_rel_omt( 0, 1 ) ).empty() );
            CHECK( you.get_faction()->food_supply().kcal() == kcal );
            CHECK( calendar::turn == now );
            CHECK( you.get_moves() == moves );
        }
    }
}

namespace
{
void choose_camp_action( semantic_surface_manager &manager, const semantic_surface_descriptor &f,
                         int &sequence, const std::string &action, const std::string &target = "" )
{
    CAPTURE( action, target, f.kind );
    const auto choice = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
    [&]( const semantic_action_descriptor & a ) {
        return a.enabled && a.id == action && ( a.stable_id == target || a.label == target ||
                                                ( action == "menu.choose" && a.label.find( target ) != std::string::npos ) );
    } );
    REQUIRE( choice != f.valid_actions.end() );
    REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                       std::to_string( ++sequence ), action, choice->stable_id, {} } ) );
}
} // namespace

static void reload_position_world()
{
    const std::string world_name = world_generator->active_world->world_name;
    REQUIRE( g->save() );
    REQUIRE( turn_handler::cleanup_at_end() );
    world_generator->set_active_world( nullptr );
    REQUIRE( g->load( world_name ) );
}

// Draw a real tiles overmap frame from the same open map as the text renderer.
// The software fixture uses a one-pixel atlas, scaled to 16-pixel squares here.
static void check_tiled_camp_pin( const tripoint_abs_omt &a )
{
    using renderer = renderer_recovery_test_support;
    const auto ts = renderer::install_synthetic_bundle_with_highlight(
                        "camp_pin", "color_pixel_darken", 1, 1 );
    REQUIRE( ts );
    const auto tiles = renderer::make_test_tiles( ts );
    tiles->set_draw_scale( 16 * 16 );
    restore_on_out_of_scope<int> width( OVERMAP_WINDOW_TERM_WIDTH );
    restore_on_out_of_scope<int> height( OVERMAP_WINDOW_TERM_HEIGHT );
    OVERMAP_WINDOW_TERM_WIDTH = 96;
    OVERMAP_WINDOW_TERM_HEIGHT = 20;
    tiles->draw_om( point::zero, a, true );
    const point p = tiles->player_to_screen( a.xy() );
    const auto stripe = renderer::read_display_pixels( { p.x, p.y, tiles->get_tile_width(), 1 } );
    const auto cyan = []( uint32_t pixel ) {
        return ( ( pixel >> 8 ) & 255 ) > ( ( pixel >> 16 ) & 255 ) &&
               ( pixel & 255 ) > ( ( pixel >> 16 ) & 255 );
    };
    CHECK( std::all_of( stripe.begin(), stripe.end(), cyan ) );
    // The panel beside the cursor contains the note, danger warning and camp caption.
    const auto panel = renderer::read_display_pixels( { p.x + tiles->get_tile_width(), p.y, 350, 80 } );
    CHECK( std::any_of( panel.begin(), panel.end(), cyan ) );
    CHECK( std::any_of( panel.begin(), panel.end(), []( uint32_t pixel ) {
        return ( ( pixel >> 16 ) & 255 ) > ( ( pixel >> 8 ) & 255 );
    } ) );
}

TEST_CASE( "regular overmap edits a dangerous personal note without touching the camp pin",
           "[.][camp_positions_map_ui][isolated_process]" )
{
    const override_option disable_llm( "LLM_INTENT_ENABLE", "false" );
    settlement test;
    const tripoint_abs_omt a = test.pos + point( 2, 0 );
    overmap_buffer.set_seen( a, om_vision_level::full );
    test.camp().map_positions.emplace( "A", a );
    const std::string personal = "Y;N: Old trail";
    const std::string edited = "C;N: New trail";
    struct step {
        std::string action;
        std::string value;
        int radius = -1;
    };
    const auto play = [&]( const std::vector<step> &script ) {
        software_render_fixture renderer;
        REQUIRE( renderer.available() );
        renderer_recovery_test_support::setup_software_ui();
        restore_on_out_of_scope<int> width( FULL_SCREEN_WIDTH );
        restore_on_out_of_scope<int> height( FULL_SCREEN_HEIGHT );
        FULL_SCREEN_WIDTH = EVEN_MINIMUM_TERM_WIDTH;
        FULL_SCREEN_HEIGHT = EVEN_MINIMUM_TERM_HEIGHT;
        // The text note editor sizes its preview without a terrain window.
        // This fixture has fonts, but no terrain tileset.
        restore_on_out_of_scope<bool> terrain_tiles( use_tiles );
        restore_on_out_of_scope<bool> tiles( use_tiles_overmap );
        restore_on_out_of_scope<bool> notes( uistate.overmap_show_map_notes );
        restore_on_out_of_scope<bool> overlays( uistate.overmap_show_overlays );
        use_tiles = false;
        use_tiles_overmap = false;
        uistate.overmap_show_map_notes = true;
        uistate.overmap_show_overlays = true;
        semantic_surface_manager manager( "camp-regular-map" );
        semantic_surface_manager_session session( manager );
        restore_on_out_of_scope<bool> mode( test_mode );
        test_mode = false;
        int sequence = 0;
        int edits = 0;
        size_t index = 0;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( index, f.kind );
            if( f.kind == "overmap" && f.payload.at( "completed_editor_actions" ) != std::to_string( edits ) ) {
                return; // the note prompt is still closing
            }
            REQUIRE( test.camp().map_positions.size() == 1 );
            REQUIRE( test.camp().map_positions.at( "A" ) == a );
            if( f.kind == "overmap" && f.payload.at( "cursor_position" ) != a.to_string() ) {
                REQUIRE( sequence < 2 );
                choose_camp_action( manager, f, sequence, "overmap.move_cursor", "east" );
                return;
            }
            REQUIRE( index < script.size() );
            const auto &[action, value, radius] = script[index++];
            CAPTURE( action, value, radius );
            if( f.kind == "overmap" ) {
                const ui::omap::point_markers &markers = g->overmap_data.markers;
                CHECK( markers.note_at( a ) == value );
                CHECK( overmap_buffer.note( a ) == value );
                CHECK( overmap_buffer.note_danger_radius( a ) == radius );
                CHECK( overmap_buffer.is_marked_dangerous( a + point::east ) == ( radius >= 1 ) );
                REQUIRE( markers.camp_pin_at( a ) );
                CHECK( markers.camp_pin_at( a )->symbol == 'A' );
                std::vector<std::pair<nc_color, std::string>> lines;
                markers.append_note_text( a, lines );
                REQUIRE( lines.size() == 1 + !value.empty() + ( radius >= 0 ) );
                CHECK( lines.back().first == c_cyan );
                CHECK( lines.back().second.find( "Orchard" ) != std::string::npos );
                CHECK( lines.back().second.find( "Position A " + a.to_string() ) != std::string::npos );
                if( !value.empty() ) {
                    CHECK( lines.front().second == value.substr( 4 ) );
                }
                oter_display_args args( om_vision_level::full );
                const auto glyph = oter_symbol_and_color( a, args, oter_display_options( a, 0 ) );
                if( radius >= 0 ) {
                    CHECK( lines[1].second == "DANGEROUS AREA!" );
                    CHECK( glyph.first == "X" );
                    CHECK( glyph.second == cyan_background( c_red ) );
                    if( value == personal ) {
                        check_tiled_camp_pin( a );
                    }
                } else if( !value.empty() ) {
                    CHECK( glyph.first == "N" );
                    CHECK( glyph.second == ( value == edited ? c_black_cyan : cyan_background( c_yellow ) ) );
                } else {
                    CHECK( glyph.first == "A" );
                    CHECK( glyph.second == c_cyan );
                    CHECK( std::none_of( f.valid_actions.begin(), f.valid_actions.end(),
                    []( const semantic_action_descriptor & a ) {
                        return a.id == "overmap.delete_note" || a.id == "overmap.mark_danger";
                    } ) );
                }
                if( action != "overmap.close" ) {
                    ++edits;
                    choose_camp_action( manager, f, sequence, action, f.payload.at( "selected_stable_id" ) );
                    return;
                }
            } else if( action == "prompt.choose" ) {
                choose_camp_action( manager, f, sequence, action, value );
                return;
            }
            std::map<std::string, std::string> params;
            if( action == "prompt.submit" ) {
                REQUIRE( f.kind == "string_prompt" );
                if( value != "2" ) {
                    CHECK( f.payload.at( "text" ) == overmap_buffer.note( a ) );
                }
                params["text"] = value;
            }
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               std::to_string( ++sequence ), action, std::nullopt, params } ) );
        } );
        ui::omap::display();
        manager.set_descriptor_observer( {} );
        REQUIRE( index == script.size() );
        CHECK_FALSE( g->overmap_data.markers.camp_pin_at( a ) );
    };
    play( {
        { "overmap.add_note", "" }, { "prompt.submit", personal },
        { "overmap.mark_danger", personal }, { "prompt.submit", "2" },
        { "overmap.close", personal, 2 }
    } );
    reload_position_world();
    REQUIRE( camp_board::at_center( test.pos ) );
    play( {
        { "overmap.add_note", personal, 2 }, { "prompt.submit", edited },
        { "overmap.mark_danger", edited, 2 }, { "prompt.choose", "YES" },
        { "overmap.mark_danger", edited }, { "prompt.submit", "2" },
        { "overmap.delete_note", edited, 2 }, { "prompt.choose", "YES" },
        { "overmap.close", "" }
    } );
    CHECK_FALSE( overmap_buffer.has_note( a ) );
    CHECK( test.camp().map_positions.at( "A" ) == a );
}

TEST_CASE( "two physical boards and their own radio prompts and dispatch after a world reload",
           "[.][camp_positions_ui][isolated_process]" )
{
    const override_option disable_llm( "LLM_INTENT_ENABLE", "false" );
    const override_option backend( "LLM_INTENT_BACKEND", "ollama" );
    const override_option model( "LLM_INTENT_OLLAMA_MODEL", "synthetic" );
    const override_option url( "LLM_INTENT_OLLAMA_URL", "http://127.0.0.1:11434" );
#if defined(_WIN32)
    const override_option python( "LLM_INTENT_PYTHON", "tests/.build/chat/npc_chat_providers.exe" );
#else
    const override_option python( "LLM_INTENT_PYTHON", "tests/npc_chat_providers.py" );
#endif
    settlement test;
    set_time( std::max( calendar::turn, calendar::start_of_game ) + 1_hours );
    for( const point &delta : {
             point::north, point::east, point::north_east
         } ) {
        test.post( delta ).set_attitude( NPCATT_NULL );
    }
    const tripoint_abs_omt a = test.pos + point( 2, 0 );
    const tripoint_abs_omt b = test.pos + point( 0, 2 );
    const tripoint_abs_omt moved = b + point::east;
    const tripoint_abs_omt away = test.pos + point( 13, 0 );
    const tripoint_abs_omt mill = test.pos + point( 0, -2 );
    const tripoint_abs_omt mill_a = mill + point( 2, 0 );
    for( int x = 0; x <= 14; ++x ) {
        overmap_buffer.ter_set( test.pos + point( x, 0 ), oter_id( "field" ) );
    }
    for( const auto &where : {
             test.pos, a, b, moved
         } ) {
        overmap_buffer.set_seen( where, om_vision_level::full );
    }
    const std::string personal = "Y;B: Position B";
    overmap_buffer.add_note( b, personal );
    const std::string named = "Position A " + a.to_string();
    std::string confirmed;
    // Each action can specify a menu choice or input and text expected before acting.
    using step = std::array<std::string, 3>;
    const auto play = [&]( const std::vector<step> &script, bool radio,
    const tripoint_abs_omt & site ) {
        const basecamp *camp = camp_board::at_center( site );
        REQUIRE( camp );
        const tripoint_abs_omt dest = site == mill ? mill_a : a;
        const tripoint_abs_omt other = site == mill ? a : mill_a;
        software_render_fixture renderer;
        REQUIRE( renderer.available() );
        renderer_recovery_test_support::setup_software_ui();
        restore_on_out_of_scope<bool> overmap_tiles( use_tiles_overmap );
        use_tiles_overmap = false;
        semantic_surface_manager manager( "camp-positions" );
        semantic_surface_manager_session session( manager );
        restore_on_out_of_scope<bool> mode( test_mode );
        test_mode = false;
        int sequence = 0;
        size_t index = 0;
        const auto timeout = std::chrono::steady_clock::now() + std::chrono::seconds( 30 );
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( index, f.kind );
            REQUIRE( std::chrono::steady_clock::now() < timeout );
            if( f.kind == "radio_chat" && f.payload.at( "status" ) == "waiting_for_reply" ) {
                return;
            }
            REQUIRE( index < script.size() );
            const auto &[action, target, expected] = script[index];
            if( radio && f.kind == "menu" && action == "radio_chat.draft" ) {
                // A channel can also have another local contact.
                choose_camp_action( manager, f, sequence, "menu.choose", camp->camp_name() );
                return;
            }
            ++index;
            CAPTURE( action, target, expected );
            if( f.kind == "overmap" ) {
                const ui::omap::point_markers &markers = g->overmap_data.markers;
                CHECK_FALSE( markers.camp_pin_at( other ) );
                CHECK( markers.note_at( b ) == personal );
                if( camp->map_positions.count( "A" ) ) {
                    const auto *pin = markers.camp_pin_at( dest );
                    REQUIRE( pin );
                    CHECK( pin->symbol == 'A' );
                    REQUIRE( pin->captions.size() == 1 );
                    CHECK( pin->captions.front().find( "Position A " + dest.to_string() ) != std::string::npos );
                    CHECK( markers.note_at( dest ).empty() );
                    CHECK_FALSE( overmap_buffer.has_note( dest ) );
                }
            }
            if( action != "radio_chat.close" && action != "radio_dial.close" ) {
                CHECK_FALSE( camp->radio_squad );
            }
            if( !expected.empty() ) {
                const std::string &text = f.payload.at( f.kind == "radio_chat" ? "latest_reply" :
                                                        f.kind == "overmap" ? "cursor_position" : "text" );
                CAPTURE( text );
                CHECK( text.find( expected ) != std::string::npos );
                if( expected.find( "Board " ) == 0 ) {
                    const std::string prompt = llm_prompt::last_rendered( llm_prompt::conversation::radio );
                    CHECK( prompt.find( "CHECK_CAMP_PINS" ) != std::string::npos );
                    CHECK( prompt.find( "current bulletin board positions" ) != std::string::npos );
                    CHECK( prompt.find( other.to_string() ) == std::string::npos );
                    CHECK( prompt.find( personal ) == std::string::npos );
                    CHECK( ( prompt.find( "Position \"A\" = " + dest.to_string() ) != std::string::npos ) ==
                           ( expected != "Board empty." ) );
                }
                if( radio && action == "prompt.choose" ) {
                    CHECK( text.find( other.to_string() ) == std::string::npos );
                    CHECK( text.find( camp->camp_name() ) != std::string::npos );
                }
                if( radio && action == "prompt.choose" && target == "YES" ) {
                    confirmed = text;
                }
            }
            if( action == "overmap.select" ) {
                REQUIRE( f.payload.at( "cursor_discovered" ) == "true" );
                choose_camp_action( manager, f, sequence, action, f.payload.at( "selected_stable_id" ) );
            } else if( action == "prompt.submit" || action == "radio_chat.draft" || target.empty() ) {
                std::map<std::string, std::string> params;
                if( !target.empty() ) {
                    params["text"] = target;
                }
                REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                                   std::to_string( ++sequence ), action, std::nullopt, params } ) );
            } else {
                choose_camp_action( manager, f, sequence, action, target );
            }
        } );
        if( radio ) {
            // The item-use menu measures text before its first draw.
            ui_adaptor root;
            root.on_redraw( []( ui_adaptor & ) {} );
            ui_manager::redraw();
            item_location receiver = get_avatar().get_wielded_item();
            REQUIRE( receiver );
            avatar_action::use_item( get_avatar(), receiver );
        } else {
            const tripoint_bub_ms board = get_avatar().pos_bub() + point::south;
            REQUIRE( get_map().furn( board )->can_examine( board ) );
            get_map().furn( board )->examine( get_avatar(), board );
        }
        manager.set_descriptor_observer( {} );
        REQUIRE( index == script.size() );
        CHECK_FALSE( g->overmap_data.markers.camp_pin_at( dest ) );
        CHECK_FALSE( overmap_buffer.has_note( moved ) );
        CHECK( overmap_buffer.note( b ) == personal );
    };

    REQUIRE( camp_radio::tune( charged_handset(), 13 ) );
    play( {
        { "camp.tab", "7" }, { "camp.select", "map_positions" }, { "camp.confirm", "map_positions" },
        { "menu.choose", "Add position" }, { "overmap.close" },
        { "menu.choose", "Add position" }, { "overmap.select", "", test.pos.to_string() },
        { "prompt.cancel", "", "known place" },
        { "menu.choose", "Add position" }, { "overmap.move_cursor", "east" },
        { "overmap.move_cursor", "east" }, { "overmap.select", "", a.to_string() },
        { "prompt.submit", "A", "A" },
        { "menu.choose", "Position A" }, { "menu.choose", "Rename position" },
        { "prompt.cancel", "", "A" },
        { "menu.choose", "Add position" }, { "overmap.move_cursor", "east" },
        { "overmap.move_cursor", "east" }, { "overmap.select" },
        { "prompt.submit", "B", "B" }, { "prompt.cancel", "", "already in use" },
        { "menu.choose", "Add position" }, { "overmap.move_cursor", "south" },
        { "overmap.move_cursor", "south" }, { "overmap.select", "", b.to_string() },
        { "prompt.submit", " a ", "B" }, { "prompt.cancel", "", "already in use" },
        { "menu.choose", "Add position" }, { "overmap.move_cursor", "south" },
        { "overmap.move_cursor", "south" }, { "overmap.select" },
        { "prompt.submit", "  ", "B" }, { "prompt.cancel", "", "short name" },
        { "menu.choose", "Add position" }, { "overmap.move_cursor", "south" },
        { "overmap.move_cursor", "south" }, { "overmap.select" }, { "prompt.submit", "B", "B" },
        { "menu.choose", "Position B" }, { "menu.choose", "Rename position" },
        { "prompt.submit", "East Gate", "B" },
        { "menu.choose", "Position East Gate" }, { "menu.choose", "Move position" },
        { "overmap.move_cursor", "east", b.to_string() }, { "overmap.select", "", moved.to_string() },
        { "menu.choose", "Position East Gate" }, { "menu.choose", "Remove position" },
        { "prompt.choose", "NO", moved.to_string() },
        { "menu.choose", "Position East Gate" }, { "menu.choose", "Remove position" },
        { "prompt.choose", "YES", moved.to_string() }, { "menu.cancel" },
        { "camp.select", "camp_radio" }, { "camp.confirm", "camp_radio" },
        { "prompt.choose", "YES", "Orchard" }, { "camp.close" }
    }, false, test.pos );
    REQUIRE( test.camp().installed_radio );
    REQUIRE( test.camp().map_positions.size() == 1 );
    CHECK( test.camp().map_positions.at( "A" ) == a );
    const point offset( 0, -4 * SEEY );
    for( int x = 0; x <= 2; ++x ) {
        overmap_buffer.ter_set( mill + point( x, 0 ), oter_id( "field" ) );
        overmap_buffer.set_seen( mill + point( x, 0 ), om_vision_level::full );
    }
    get_map().add_camp( mill, "second camp" );
    on_out_of_scope cleanup( [&]() {
        overmap_buffer.clear_camps( mill.xy() );
    } );
    basecamp *second = camp_board::at_center( mill );
    REQUIRE( second );
    second->set_owner( faction_your_followers );
    second->define_camp( mill, "faction_base_bare_bones_NPC_camp_0", false );
    second->set_name( "Mill" );
    get_avatar().setpos( get_map(), test.mid + offset );
    get_map().furn_set( test.mid + offset + point::south, furn_f_bulletin );
    second->set_bb_pos( get_map().get_abs( test.mid + offset + point::south ) );
    for( const point &delta : {
             point::north, point::east, point::north_east
         } ) {
        npc &worker = test.post( offset + delta );
        worker.set_attitude( NPCATT_NULL );
        test.camp().remove_assignee( worker.getID() );
        second->add_assignee( worker.getID() );
    }
    REQUIRE( camp_radio::tune( charged_handset(), 14 ) );
    play( {
        { "camp.tab", "7" }, { "camp.select", "map_positions" }, { "camp.confirm", "map_positions" },
        { "menu.choose", "Add position" }, { "overmap.move_cursor", "east" },
        { "overmap.move_cursor", "east" }, { "overmap.select", "", mill_a.to_string() },
        { "prompt.submit", "A", "A" }, { "menu.cancel" },
        { "camp.select", "camp_radio" }, { "camp.confirm", "camp_radio" },
        { "prompt.choose", "YES", "Mill" }, { "camp.close" }
    }, false, mill );
    REQUIRE( second->installed_radio );
    REQUIRE( second->map_positions.at( "A" ) == mill_a );
    charged_handset();
    reload_position_world();
    REQUIRE( camp_board::at_center( test.pos ) );
    REQUIRE( test.camp().installed_radio );
    REQUIRE( test.camp().map_positions.size() == 1 );
    REQUIRE( test.camp().map_positions.at( "A" ) == a );
    second = camp_board::at_center( mill );
    REQUIRE( second );
    REQUIRE( second->installed_radio );
    REQUIRE( second->map_positions.at( "A" ) == mill_a );
    const std::string channel = std::to_string( camp_radio::channel( *second->installed_radio ) );
    const std::string mill_named = "Position A " + mill_a.to_string();
    play( {
        { "menu.choose", "Scan channels" }, { "radio_dial.tune", channel },
        { "radio_chat.draft", "CHECK_CAMP_PINS", "Position A" }, { "radio_chat.send" },
        { "radio_chat.draft", "send two people to Position A", "Board A " + mill_a.to_string() + "." },
        { "radio_chat.send" }, { "radio_chat.review_offer", "", mill_named },
        { "prompt.choose", "NO", mill_named }, { "radio_chat.map" }, { "overmap.close" },
        { "radio_chat.close" }, { "radio_dial.close" }
    }, true, mill );
    REQUIRE_FALSE( second->radio_squad );
    // Both local runners get the current board. The hosted settings keep the
    // native camp dialogue and never enqueue a request with the board attached.
    for( const std::string provider : {
             "openvino", "api", "chatgpt"
         } ) {
        CAPTURE( provider );
        const override_option runner( "LLM_INTENT_BACKEND", provider );
        const override_option directory( "LLM_INTENT_MODEL_DIR", PATH_INFO::user_dir() );
        const override_option cpu( "LLM_INTENT_DEVICE", "CPU" );
        const override_option api_env( "LLM_INTENT_API_KEY_ENV", "CAOL_NO_FIXTURE_KEY" );
        const override_option api_model( "LLM_INTENT_API_MODEL", "synthetic" );
        const override_option profile_model( "LLM_INTENT_CHATGPT_MODEL", "synthetic" );
        llm_prompt::clear_previews();
        const std::string response = provider == "openvino" ? "Board A " + mill_a.to_string() + "." :
                                     "Need a squad?";
        play( {
            { "menu.choose", "Scan channels" }, { "radio_dial.tune", channel },
            { "radio_chat.draft", "CHECK_CAMP_PINS" }, { "radio_chat.send" },
            { "radio_chat.draft", "send two people to Position A", response }, { "radio_chat.send" },
            { "radio_chat.review_offer", "", mill_named }, { "prompt.choose", "NO", mill_named },
            { "radio_chat.close" }, { "radio_dial.close" }
        }, true, mill );
        if( provider != "openvino" ) {
            CHECK( llm_prompt::last_rendered( llm_prompt::conversation::radio ).empty() );
        }
        CHECK_FALSE( second->radio_squad );
    }
    // The operator's own handset must never inherit the station prompt or its replies.
    const auto stations = camp_radio::stations();
    const auto found = std::find_if( stations.begin(), stations.end(), [&]( const auto & station ) {
        return station.center == mill;
    } );
    REQUIRE( found != stations.end() );
    npc *speaker = found->resolve();
    REQUIRE( speaker );
    {
        const override_option enable( "LLM_INTENT_ENABLE", "true" );
        const std::string key = radio_memory::two_way_key( get_avatar().getID(), speaker->getID(), true );
        CHECK( radio_memory::prepare( key ).recent.empty() );
        const auto check_private = [&]( llm_prompt::conversation kind ) {
            const std::string prompt = llm_prompt::last_rendered( kind );
            CHECK( prompt.find( "CHECK_CAMP_PINS" ) != std::string::npos );
            CHECK( prompt.find( "current bulletin board positions" ) == std::string::npos );
            CHECK( prompt.find( "Board A " ) == std::string::npos );
            CHECK( prompt.find( "Position \"A\"" ) == std::string::npos );
        };
        CHECK( radio_dialogue::request_check_in( *speaker, key, "CHECK_CAMP_PINS",
                false ).get().checked.speech ==
               "Personal channel." );
        check_private( llm_prompt::conversation::radio );
        const radio_contacts::human_contact traveler{ radio_contacts::human_role::traveler, speaker->getID(), {} };
        CHECK( radio_dialogue::request_reply( *speaker, traveler, 7, "CHECK_CAMP_PINS",
                                              "" ).get().checked.speech ==
               "Personal channel." );
        check_private( llm_prompt::conversation::radio );
        dialogue d( get_talker_for( get_avatar() ), get_talker_for( *speaker ) );
        const auto chat = npc_chat::request( d, talk_topic( "TALK_ALLY_SOCIAL" ), "", "CHECK_CAMP_PINS" );
        CHECK( chat->result.get().text == "Personal channel." );
        check_private( llm_prompt::conversation::in_person );
    }
    play( {
        { "camp.tab", "7" }, { "camp.select", "map_positions" }, { "camp.confirm", "map_positions" },
        { "menu.choose", "Position A" }, { "menu.choose", "Remove position" },
        { "prompt.choose", "YES", mill_named }, { "menu.cancel" }, { "camp.close" }
    }, false, mill );
    REQUIRE( second->map_positions.empty() );
    play( {
        { "menu.choose", "Scan channels" }, { "radio_dial.tune", channel },
        { "radio_chat.draft", "CHECK_CAMP_PINS" }, { "radio_chat.send" },
        { "radio_chat.draft", "send two people to Position A", "Board empty." }, { "radio_chat.send" },
        { "radio_chat.close", "", "Which position" }, { "radio_dial.close" }
    }, true, mill );
    REQUIRE_FALSE( second->radio_squad );
    REQUIRE( test.camp().map_positions.at( "A" ) == a );
    g->place_player_overmap( away, false );
    get_avatar().setpos( project_to<coords::ms>( away ) + point( 12, 12 ), false );
    reload_position_world();
    REQUIRE( camp_board::at_center( mill ) );
    CHECK( camp_board::at_center( mill )->map_positions.empty() );
    REQUIRE( camp_board::at_center( test.pos ) );
    REQUIRE( test.camp().installed_radio );
    REQUIRE( test.camp().map_positions.at( "A" ) == a );
    play( {
        { "menu.choose", "Scan channels" },
        { "radio_dial.tune", std::to_string( camp_radio::channel( *test.camp().installed_radio ) ) },
        { "radio_chat.draft", "CHECK_CAMP_PINS", "Position A" }, { "radio_chat.send" },
        { "radio_chat.draft", "positions", "Board A " + a.to_string() + "." }, { "radio_chat.send" },
        { "radio_chat.draft", "send two to Position B", named }, { "radio_chat.send" },
        { "radio_chat.draft", "send a squad to Position A", "Which position" }, { "radio_chat.send" },
        { "radio_chat.draft", "2", "How many" }, { "radio_chat.send" },
        { "radio_chat.review_offer", "", named }, { "prompt.choose", "NO", named },
        { "radio_chat.map" }, { "overmap.close" },
        { "radio_chat.draft", "send two people to Position A" }, { "radio_chat.send" },
        { "radio_chat.review_offer", "", named }, { "prompt.choose", "YES", named },
        { "radio_chat.close", "", named }, { "radio_dial.close" }
    }, true, test.pos );
    REQUIRE( test.camp().radio_squad );
    REQUIRE( test.camp().radio_squad->members.size() == 2 );
    CHECK( test.camp().radio_squad->destination == a );
    for( const character_id id : test.staff ) {
        const npc *person = g->find_npc( id );
        REQUIRE( person );
        const bool sent = test.camp().radio_squad->contains( id );
        CHECK( ( confirmed.find( person->get_name() ) != std::string::npos ) == sent );
        CHECK( person->is_travelling() == sent );
    }
    for( int i = 0; i < 12 && !test.camp().radio_squad->waiting; ++i ) {
        calendar::turn += 5_minutes;
        process_overmap_npc_move_for_test();
        REQUIRE( test.camp().radio_squad );
    }
    REQUIRE( test.camp().radio_squad->waiting );
    for( const character_id id : test.camp().radio_squad->members ) {
        REQUIRE( g->find_npc( id ) );
        CHECK( g->find_npc( id )->pos_abs_omt() == a );
        CHECK( g->find_npc( id )->is_guarding() );
    }
}

TEST_CASE( "install at the bulletin board then call the same station from the radio dial",
           "[.][camp_radio_ui][isolated_process]" )
{
    const override_option disable_llm( "LLM_INTENT_ENABLE", "false" );
    // The existing runner fixture replaces every network transport locally.
    const override_option backend( "LLM_INTENT_BACKEND", "ollama" );
    const override_option model( "LLM_INTENT_OLLAMA_MODEL", "synthetic" );
#if defined(_WIN32)
    const override_option python( "LLM_INTENT_PYTHON", "tests/.build/chat/npc_chat_providers.exe" );
#else
    const override_option python( "LLM_INTENT_PYTHON", "tests/npc_chat_providers.py" );
#endif
    settlement test;
    avatar &you = get_avatar();
    npc &first = test.post( point::east );
    npc &second = test.post( point::north );
    first.set_attitude( NPCATT_NULL );
    second.set_attitude( NPCATT_NULL );
    first.name = "Robin Brook";
    second.name = "Harper Hill";
    basecamp &camp = test.camp();
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    restore_on_out_of_scope<bool> overmap_tiles( use_tiles_overmap );
    use_tiles_overmap = false;
    semantic_surface_manager manager( "camp-radio-board" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int sequence = 0;
    std::int64_t donated = 0;
    item_location spare;
    for( const std::string attempt : {
             "wrong", "empty", "decline", "cancel", "install"
         } ) {
        if( attempt == "wrong" ) {
            you.set_wielded_item( item( itype_hammer ) );
        } else if( attempt == "empty" ) {
            you.set_wielded_item( item( itype_two_way_radio ) );
        } else if( attempt == "decline" ) {
            REQUIRE( camp_radio::tune( charged_handset(), 13 ) );
        } else if( attempt == "cancel" ) {
            you.worn.wear_item( you, item( itype_backpack ), false, false );
            spare = you.i_add( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                               calendar::turn ) );
            REQUIRE( camp_radio::tune( spare, 27 ) );
            donated = spare->uid().get_value();
        }
        REQUIRE( you.get_wielded_item() );
        const std::int64_t offered = you.get_wielded_item()->uid().get_value();
        const bool confirm = attempt == "install";
        int step = 0;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( step, attempt, f.kind );
            if( step == 0 ) {
                choose_camp_action( manager, f, sequence, "camp.tab", "7" );
            } else if( step < 3 ) {
                choose_camp_action( manager, f, sequence, step == 1 ? "camp.select" : "camp.confirm",
                                    "camp_radio" );
            } else if( step == 3 && f.kind == "menu" ) {
                if( confirm ) {
                    choose_camp_action( manager, f, sequence, "menu.choose", "listening on channel 27" );
                    return;
                }
                REQUIRE( attempt == "cancel" );
                choose_camp_action( manager, f, sequence, "menu.cancel" );
            } else if( step == 3 ) {
                REQUIRE( f.kind == "prompt" );
                CHECK_FALSE( camp.installed_radio );
                if( attempt == "wrong" || attempt == "empty" ) {
                    CHECK( f.payload.at( "text" ).find( "charged battery" ) != std::string::npos );
                    choose_camp_action( manager, f, sequence, "prompt.cancel" );
                } else {
                    CHECK( f.payload.at( "text" ).find( "Orchard" ) != std::string::npos );
                    CHECK( f.payload.at( "text" ).find( confirm ? "channel 27" : "channel 13" ) != std::string::npos );
                    choose_camp_action( manager, f, sequence, "prompt.choose", confirm ? "YES" : "NO" );
                }
            } else {
                REQUIRE( step == 4 );
                CHECK( static_cast<bool>( camp.installed_radio ) == confirm );
                choose_camp_action( manager, f, sequence, "camp.close" );
            }
            ++step;
        } );
        iexamine::bulletin_board( you, test.mid + point::south );
        manager.set_descriptor_observer( {} );
        REQUIRE( step == 5 );
        REQUIRE( you.get_wielded_item() );
        CHECK( you.get_wielded_item()->uid().get_value() == offered );
        if( attempt == "cancel" ) {
            REQUIRE( spare );
            CHECK( spare->uid().get_value() == donated );
        }
    }
    REQUIRE( camp.installed_radio );
    CHECK( camp.installed_radio->uid().get_value() == donated );
    CHECK_FALSE( spare );
    item_location receiver = you.get_wielded_item();
    CHECK( camp_radio::channel( *receiver ) == 13 );
    const int channel = camp_radio::channel( *camp.installed_radio );
    REQUIRE( channel > 0 );
    const tripoint_bub_ms location = test.mid + point( SEEX * 4, 0 );
    you.setpos( get_map(), location );
    const tripoint_abs_omt here = you.pos_abs_omt();
    const tripoint_abs_omt destination = here + point::east;
    for( int x = 0; x <= 3; ++x ) {
        overmap_buffer.ter_set( test.pos + point( x, 0 ), oter_id( "field" ) );
    }
    overmap_buffer.set_seen( destination, om_vision_level::full );
    REQUIRE( camp_radio::stations().size() == 1 );
    int step = 0;
    int greeting = 0;
    const auto timeout = std::chrono::steady_clock::now() + std::chrono::seconds( 30 );
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( step, f.kind );
        REQUIRE( std::chrono::steady_clock::now() < timeout );
        const auto send = [&]( const std::string & action, const std::string &text = "" ) {
            std::map<std::string, std::string> params;
            if( !text.empty() ) {
                params["text"] = text;
            }
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               std::to_string( ++sequence ), action, std::nullopt, params } ) );
        };
        if( f.kind == "menu" ) {
            choose_camp_action( manager, f, sequence, "menu.choose", "Orchard" );
            return;
        }
        if( f.kind == "radio_chat" ) {
            if( f.payload.at( "status" ) == "waiting_for_reply" ) {
                return;
            }
            INFO( f.payload.at( "latest_reply" ) );
            CHECK( f.payload.at( "status" ) == "ready" );
            if( greeting < 2 ) {
                if( greeting++ == 0 ) {
                    CHECK( f.payload.at( "latest_reply" ).find( "squad" ) != std::string::npos );
                    send( "radio_chat.draft", "Good morning." );
                } else {
                    send( "radio_chat.send" );
                }
                return;
            }
        }
        REQUIRE( step <= 17 );
        if( step < 15 ) {
            CHECK_FALSE( camp.radio_squad );
        }
        switch( step++ ) {
            case 0:
                REQUIRE( f.kind == "radio_dial" );
                choose_camp_action( manager, f, sequence, "radio_dial.tune", std::to_string( channel ) );
                break;
            case 1:
                REQUIRE( f.kind == "radio_chat" );
                CHECK( f.payload.at( "latest_reply" ).find( "ollama heard you." ) != std::string::npos );
                send( "radio_chat.draft", "Send help here" );
                break;
            case 2:
            case 4:
            case 6:
            case 13:
                send( "radio_chat.send" );
                break;
            case 3:
                CHECK( f.payload.at( "latest_reply" ).find( "How many" ) != std::string::npos );
                send( "radio_chat.draft", "two" );
                break;
            case 5:
                CHECK( f.payload.at( "latest_reply" ).find( "unguarded" ) != std::string::npos );
                send( "radio_chat.draft", "1" );
                break;
            case 7:
                CHECK( f.payload.at( "latest_reply" ).find( here.to_string() ) != std::string::npos );
                send( "radio_chat.review_offer" );
                break;
            case 8:
                choose_camp_action( manager, f, sequence, "prompt.choose", "NO" );
                break;
            case 9:
                CHECK_FALSE( first.is_travelling() );
                CHECK_FALSE( second.is_travelling() );
                send( "radio_chat.map" );
                break;
            case 10:
                REQUIRE( f.kind == "overmap" );
                choose_camp_action( manager, f, sequence, "overmap.move_cursor", "east" );
                break;
            case 11:
                CHECK( f.payload.at( "cursor_position" ) == destination.to_string() );
                choose_camp_action( manager, f, sequence, "overmap.select", f.payload.at( "selected_stable_id" ) );
                break;
            case 12:
                CHECK( f.payload.at( "latest_reply" ).find( "How many" ) != std::string::npos );
                send( "radio_chat.draft", "one" );
                break;
            case 14:
                CHECK( f.payload.at( "latest_reply" ).find( destination.to_string() ) != std::string::npos );
                send( "radio_chat.review_offer" );
                break;
            case 15:
                REQUIRE_FALSE( camp.radio_squad );
                CHECK( f.payload.at( "text" ).find( "Orchard" ) != std::string::npos );
                choose_camp_action( manager, f, sequence, "prompt.choose", "YES" );
                break;
            case 16:
                REQUIRE( camp.radio_squad );
                CHECK( camp.radio_squad->destination == destination );
                CHECK( first.is_travelling() != second.is_travelling() );
                send( "radio_chat.close" );
                break;
            case 17:
                REQUIRE( f.kind == "radio_dial" );
                send( "radio_dial.close" );
                break;
        }
    } );
    receiver->type->invoke( &you, receiver, location, "RADIO_SCAN_CHANNELS" );
    manager.set_descriptor_observer( {} );
    CHECK( step == 18 );
    CHECK( camp_radio::audible( camp ) );
    CHECK( camp_board::read( camp ).find( tab::overview, "watch_log" ) );
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        REQUIRE( f.kind == "radio_dial" );
        REQUIRE( step <= 19 );
        CHECK( f.payload.at( "tuned_channel" ) == ( step == 18 ? std::to_string( channel ) : "" ) );
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id, std::to_string( ++sequence ),
                                           step++ == 18 ? "radio_dial.off" : "radio_dial.close", std::nullopt, {} } ) );
    } );
    receiver->type->invoke( &you, receiver, location, "RADIO_SCAN_CHANNELS" );
    manager.set_descriptor_observer( {} );
    CHECK( step == 20 );
    CHECK_FALSE( camp_radio::audible( camp ) );
    // The local tile motor, not a coarse overmap hop, owns a loaded volunteer.
    REQUIRE( camp.radio_squad );
    npc *volunteer = g->find_npc( camp.radio_squad->members.front() );
    REQUIRE( volunteer );
    REQUIRE( volunteer->is_active() );
    const tripoint_abs_ms origin = volunteer->pos_abs();
    get_map().build_map_cache( 0 );
    for( int i = 0; i < 12 && volunteer->pos_abs() == origin; ++i ) {
        volunteer->set_moves( 100 );
        volunteer->move();
    }
    CHECK( rl_dist( volunteer->pos_abs(), origin ) == 1 );
    CHECK( volunteer->goal == destination );
    CHECK( volunteer->is_travelling() );
    const auto walk_to = [&]( const tripoint_abs_omt & where ) {
        int longest_step = 0;
        for( int i = 0; i < 180 && volunteer->is_travelling(); ++i ) {
            const tripoint_abs_ms before = volunteer->pos_abs();
            calendar::turn += 1_turns;
            volunteer->set_moves( 100 );
            volunteer->move();
            longest_step = std::max( longest_step, rl_dist( before, volunteer->pos_abs() ) );
        }
        CAPTURE( where, volunteer->pos_abs(), volunteer->goal, volunteer->omt_path.size() );
        REQUIRE( longest_step == 1 );
        REQUIRE( volunteer->pos_abs_omt() == where );
        REQUIRE( volunteer->is_guarding() );
    };
    walk_to( destination );
    calendar::turn += 5_minutes;
    process_overmap_npc_move_for_test();
    REQUIRE( camp.radio_squad );
    REQUIRE( camp.radio_squad->waiting );
    CHECK_FALSE( camp_board::can_dispatch( camp, *volunteer ) );
    calendar::turn = camp.radio_squad->deadline;
    process_overmap_npc_move_for_test();
    REQUIRE( camp.radio_squad );
    REQUIRE( camp.radio_squad->returning );
    REQUIRE( volunteer->is_travelling() );
    walk_to( test.pos );
    calendar::turn += 5_minutes;
    process_overmap_npc_move_for_test();
    CHECK_FALSE( camp.radio_squad );
    CHECK( volunteer->mission == NPC_MISSION_CAMP_RESIDENT );
    CHECK( camp_board::can_dispatch( camp, *volunteer ) );
}

TEST_CASE( "camp_board_mission_pickers_cannot_commit_a_replacement_or_lost_contact",
           "[.][camp_board_pending_ui][isolated_process]" )
{
    settlement test;
    basecamp &camp = test.camp();
    avatar &you = get_avatar();
    npc &speaker = test.post( point::east );
    npc &worker = test.post( point::north );
    npc &other = test.post( point::west );
    worker.name = "Robin Brook";
    other.name = "Harper Hill";
    speaker.name = "Taylor Marsh";
    const mission_id gather{ Camp_Gather_Materials, "", {}, base_camps::base_dir };
    const int kcal = you.get_faction()->food_supply().kcal();
    const time_point now = calendar::turn;
    const int moves = you.get_moves();
    const tripoint_abs_ms board = camp.get_bb_pos();
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-pending" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int sequence = 0;
    for( Character *endpoint : std::array<Character *, 2> { &you, &speaker } ) {
        endpoint->set_wielded_item( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                                    calendar::turn ) );
        endpoint->clear_inventory_search_cache();
    }
    REQUIRE( can_radio_contact( you, speaker ) == radio_contact_result::YES );
    int step = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( step );
        if( step == 0 ) {
            choose_camp_action( manager, f, sequence, "camp.start_gather_materials", test.pos.to_string() );
        } else {
            REQUIRE( step == 1 );
            REQUIRE( f.kind == "menu" );
            you.set_wielded_item( item() );
            you.clear_inventory_search_cache();
            choose_camp_action( manager, f, sequence, "menu.choose", worker.get_name() );
        }
        ++step;
    } );
    REQUIRE( camp_board::open( camp, &speaker, true ) );
    manager.set_descriptor_observer( {} );
    REQUIRE( step == 2 );
    REQUIRE_FALSE( worker.has_companion_mission() );
    CHECK( you.get_faction()->food_supply().kcal() == kcal );
    CHECK_FALSE( camp.accessed_by_radio() );

    start( worker, test.pos, gather, 25_hours, -22_hours );
    start( other, test.pos, gather, 25_hours, -22_hours );
    for( bool recall : {
             false, true
         } ) {
        CAPTURE( recall );
        const mission_kind kind = recall ? Camp_Emergency_Recall : Camp_Gather_Materials;
        const camp_board::rows jobs = camp_board::read( camp ).choices( kind, true );
        REQUIRE( jobs.size() == 1 );
        const std::string key = jobs.front().key;
        const time_point prior = worker.companion_mission_time;
        const auto replace = [&]() {
            // Same person, site, role, provider, job and deadline. Different departure.
            worker.companion_mission_time -= 1_turns;
        };
        step = 0;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( step );
            if( step == 0 ) {
                choose_camp_action( manager, f, sequence, "camp.tab", "4" );
            } else if( step == 1 || step == 2 ) {
                choose_camp_action( manager, f, sequence, step == 1 ? "camp.select" : "camp.confirm", key );
            } else if( step == 3 ) {
                REQUIRE( f.kind == "menu" );
                if( !recall ) {
                    replace();
                }
                choose_camp_action( manager, f, sequence, "menu.choose", worker.get_name() );
            } else if( step == 4 && recall ) {
                REQUIRE( f.kind == "prompt" );
                replace();
                choose_camp_action( manager, f, sequence, "prompt.choose", "YES" );
            } else {
                REQUIRE( step == ( recall ? 5 : 4 ) );
                REQUIRE( f.kind == "basecamp_mission_selector" );
                choose_camp_action( manager, f, sequence, "camp.close" );
            }
            ++step;
        } );
        REQUIRE( camp_board::open( camp, nullptr, false, board ) );
        manager.set_descriptor_observer( {} );
        CHECK( step == ( recall ? 6 : 5 ) );
        REQUIRE( worker.has_companion_mission() );
        CHECK( worker.companion_mission_time == prior - 1_turns );
        CHECK( other.companion_mission_time == now - 25_hours );
        CHECK( other.has_companion_mission() );
        CHECK( you.get_faction()->food_supply().kcal() == kcal );
        CHECK( calendar::turn == now );
        CHECK( you.get_moves() == moves );
    }
    worker.reset_companion_mission();
    other.reset_companion_mission();
}

TEST_CASE( "camp_board_administration_rechecks_the_site_and_preserves_succession_rules",
           "[.][camp_board_administration_ui][isolated_process]" )
{
    settlement test;
    const global_variables::impl_t previous = get_globals().get_global_values();
    on_out_of_scope restore( [&]() {
        get_globals().set_global_values( previous );
        get_avatar().remove_value( "timer_time_of_last_succession" );
    } );
    get_globals().set_global_value( "time_between_succession", 60 );
    calendar::turn = calendar::turn_zero + 161_turns;
    avatar &you = get_avatar();
    const character_id id = you.getID();
    const int moves = you.get_moves();
    const int kcal = you.get_faction()->food_supply().kcal();
    basecamp &camp = test.camp();
    const tripoint_abs_ms board = camp.get_bb_pos();
    REQUIRE( camp_board::follower_roster().empty() );
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-administration" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int sequence = 0;
    const auto select = [&]( const semantic_surface_descriptor & f, int step,
    const std::string & key ) {
        if( step == 0 ) {
            choose_camp_action( manager, f, sequence, "camp.tab", "7" );
        } else {
            choose_camp_action( manager, f, sequence, step == 1 ? "camp.select" : "camp.confirm", key );
        }
    };
    for( const std::string &method : std::vector<std::string> { "autocratic", "sortition", "democratic" } ) {
        for( bool confirm : {
                 false, true
             } ) {
            CAPTURE( method, confirm );
            you.set_value( "timer_time_of_last_succession", 100 );
            const camp_board::rows jobs = camp_board::read( camp ).choices( Camp_Determine_Leadership, false );
            REQUIRE( jobs.size() == 1 );
            const std::string key = jobs.front().key;
            int step = 0;
            manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
                CAPTURE( step );
                if( step < 3 ) {
                    select( f, step, key );
                } else if( step == 3 ) {
                    choose_camp_action( manager, f, sequence, "menu.choose", method );
                } else if( step == 4 ) {
                    choose_camp_action( manager, f, sequence, "prompt.choose", confirm ? "YES" : "NO" );
                } else if( step == 5 && confirm ) {
                    REQUIRE( f.kind == "prompt" );
                    const std::string message = method == "autocratic" ? "no one to take control" :
                                                method == "sortition" ? "remain" : "win the election";
                    CHECK( f.payload.at( "text" ).find( message ) != std::string::npos );
                    choose_camp_action( manager, f, sequence, "prompt.cancel" );
                } else {
                    REQUIRE( f.kind == "basecamp_mission_selector" );
                    CHECK( f.payload.at( "selected" ) == key );
                    choose_camp_action( manager, f, sequence, "camp.close" );
                }
                ++step;
            } );
            REQUIRE( camp_board::open( camp, nullptr, false, board ) );
            manager.set_descriptor_observer( {} );
            CHECK( step == ( confirm ? 7 : 6 ) );
            CHECK( you.getID() == id );
            CHECK( you.get_value( "timer_time_of_last_succession" ).dbl() == ( confirm ? 161 : 100 ) );
        }
    }

    test_mode = true;
    npc &worker = test.post( point::north );
    worker.name = "Robin Brook";
    test_mode = false;
    const camp_board::rows actions = camp_board::read( camp ).choices( Camp_Abandon, false );
    REQUIRE( actions.size() == 1 );
    const std::string key = actions.front().key;
    for( int attempt = 0; attempt < 3; ++attempt ) {
        CAPTURE( attempt );
        int step = 0;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( step );
            if( step < 3 ) {
                select( f, step, key );
            } else if( step == 3 ) {
                REQUIRE( f.kind == "prompt" );
                CHECK( f.payload.at( "text" ).find( "Orchard" ) != std::string::npos );
                if( attempt == 1 ) {
                    get_map().furn_set( test.mid + point::south, furn_f_null );
                }
                choose_camp_action( manager, f, sequence, "prompt.choose", attempt == 0 ? "NO" : "YES" );
            } else {
                REQUIRE( attempt == 0 );
                choose_camp_action( manager, f, sequence, "camp.close" );
            }
            ++step;
        } );
        REQUIRE( camp_board::open( camp, nullptr, false, board ) );
        manager.set_descriptor_observer( {} );
        CHECK( step == ( attempt == 0 ? 5 : 4 ) );
        if( attempt < 2 ) {
            REQUIRE( camp_board::at_center( test.pos ) == &camp );
            CHECK( worker.assigned_camp == test.pos );
            get_map().furn_set( test.mid + point::south, furn_f_bulletin );
        }
    }
    CHECK_FALSE( camp_board::at_center( test.pos ) );
    CHECK_FALSE( worker.assigned_camp );
    CHECK( you.getID() == id );
    CHECK( calendar::turn == calendar::turn_zero + 161_turns );
    CHECK( you.get_moves() == moves );
    CHECK( you.get_faction()->food_supply().kcal() == kcal );
}

TEST_CASE( "camp_board_explicit_radio_navigation_rejects_local_and_stale_shortcuts",
           "[.][camp_board_radio_ui][isolated_process]" )
{
    settlement test;
    basecamp &camp = test.camp();
    npc &speaker = test.post( point::east );
    avatar &you = get_avatar();
    for( Character *endpoint : std::array<Character *, 2> { &you, &speaker } ) {
        endpoint->set_wielded_item( item_group::item_from( Item_spawn_data_charged_two_way_radio,
                                    calendar::turn ) );
        endpoint->clear_inventory_search_cache();
    }
    const point_rel_omt east{ 1, 0 };
    camp.add_expansion( "faction_base_farm_0", test.pos + east, east );
    camp.map_positions.emplace( "A", test.pos + point( 2, 0 ) );
    submap *home = MAPBUFFER.lookup_submap_cached( project_to<coords::sm>( you.pos_abs() ) );
    REQUIRE( home );
    restore_on_out_of_scope<time_point> home_stamp( home->last_touched );
    const time_point then = calendar::turn - 1_hours;
    home->last_touched = then;
    const time_point turn = calendar::turn;
    const int moves = you.get_moves();
    const int kcal = you.get_faction()->food_supply().kcal();
    const std::string before = saved( camp );

    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-radio" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int page = 0;
    int accepted = 0;
    std::set<std::string> declined;
    int cancel_step = 0;
    std::string craft;
    const int64_t next_uid = g->assign_item_uid();
    manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
        if( receipt.accepted ) {
            ++accepted;
        } else {
            CHECK_FALSE( receipt.rejection_reason.empty() );
            declined.insert( receipt.request_id );
        }
    } );
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( page, cancel_step, f.kind );
        if( page == camp_board::tab_count ) {
            // Merely opening the assignment picker must not load a writable
            // copy of the remote terrain and advance it to the current turn.
            const std::vector<std::pair<std::string, std::string>> cancel = {
                { "menu", "menu.cancel" }, { "prompt", "prompt.cancel" },
                { "basecamp_mission_selector", "camp.select" },
                { "basecamp_mission_selector", "camp.confirm" },
                { "crafting", "craft.cancel" },
                { "basecamp_mission_selector", "camp.close" }
            };
            REQUIRE( static_cast<size_t>( cancel_step ) < cancel.size() );
            const auto &next = cancel[cancel_step];
            REQUIRE( f.kind == next.first );
            std::optional<std::string> target;
            if( cancel_step == 2 ) {
                CHECK( f.payload.at( "radio" ) == "true" );
                CHECK( f.payload.at( "selected" ).find( "Camp_Gather_Materials" ) != std::string::npos );
                const auto found = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
                []( const semantic_action_descriptor & a ) {
                    return a.id == "camp.select" && a.stable_id.find( "Camp_Crafting" ) != std::string::npos;
                } );
                REQUIRE( found != f.valid_actions.end() );
                craft = found->stable_id;
                target = craft;
            } else if( cancel_step == 3 ) {
                CHECK( f.payload.at( "selected" ) == craft );
                target = craft;
            } else if( cancel_step == 5 ) {
                CHECK( f.payload.at( "selected" ) == craft );
            }
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               "cancel" + std::to_string( ++cancel_step ),
                                               next.second, target, {} } ) );
            return;
        }
        REQUIRE( f.kind == "basecamp_mission_selector" );
        REQUIRE( page < camp_board::tab_count );
        CHECK( f.payload.at( "camp_id" ) == test.pos.to_string() );
        CHECK( f.payload.at( "radio" ) == "true" );
        CHECK( f.payload.at( "page" ) == camp_board::title( static_cast<tab>( page ) ) );
        CHECK( std::none_of( f.valid_actions.begin(), f.valid_actions.end(),
        []( const semantic_action_descriptor & a ) {
            return a.stable_id == "map_positions";
        } ) );
        if( page == static_cast<int>( tab::administration ) ) {
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id, "remote_positions",
                                               "camp.confirm", "map_positions", {} } ) );
        }
        const std::vector<std::string> withheld = {
            "camp.distribute_food", "camp.edit_locker_policy", "camp.open_job_assignment",
            "camp.give", "camp.bulk", "camp.zone"
        };
        for( const std::string &action : withheld ) {
            const auto found = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
            [&]( const semantic_action_descriptor & a ) {
                return a.id == action;
            } );
            CHECK( found == f.valid_actions.end() );
            if( page == 0 ) {
                REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id, action, action,
                                                   test.pos.to_string(), {} } ) );
            }
        }
        if( page == 0 ) {
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id, "wrong",
                                               "camp.start_gather_materials", ( test.pos + east ).to_string(), {} } ) );
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, "old", "stale",
                                               "camp.close", std::nullopt, {} } ) );
        }
        ++page;
        const bool done = page == camp_board::tab_count;
        if( done ) {
            CHECK( g->assign_item_uid() == next_uid + 1 );
        }
        const std::string target = done ? test.pos.to_string() : std::to_string( page + 1 );
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id, std::to_string( page ),
                                           done ? "camp.start_gather_materials" : "camp.tab", target, {} } ) );
    } );
    REQUIRE( camp_board::open( camp, &speaker, true ) );
    CHECK( page == camp_board::tab_count );
    // The final Close receipt is delivered with the successor frame.
    manager.set_descriptor_observer( {} );
    CHECK( cancel_step == 6 );
    CHECK( accepted == page + cancel_step - 1 );
    semantic_surface_scope world( manager, "world", "World" );
    CHECK( accepted == page + cancel_step );
    CHECK( declined.count( "remote_positions" ) == 1 );
    CHECK( declined.size() == 9 );
    CHECK_FALSE( camp.accessed_by_radio() );
    CHECK_FALSE( speaker.has_companion_mission() );
    CHECK( home->last_touched == then );
    CHECK( calendar::turn == turn );
    CHECK( you.get_moves() == moves );
    CHECK( you.get_faction()->food_supply().kcal() == kcal );
    CHECK( ( saved( camp ) == before ) );
    manager.set_receipt_observer( {} );
}

TEST_CASE( "camp_board_approval_rechecks_the_selected_ingredient_after_the_price_prompt",
           "[.][camp_board_ingredient_ui][isolated_process]" )
{
    settlement test;
    set_time_to_day();
    map &here = get_map();
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    worker.set_skill_level( recipe_tinder->skill_used, 3 );
    const tripoint_bub_ms shelf = test.mid + point::west;
    test.zone( zone_type_CAMP_STORAGE, shelf );
    test.zone( zone_type_CAMP_FOOD, test.mid + point::south_west );
    here.add_item( shelf, item( itype_pockknife ) );
    here.add_item( shelf, item( itype_stick ) );
    const int kcal = get_avatar().get_faction()->food_supply().kcal();
    REQUIRE( camp.queue_crafting_request( *recipe_tinder, 1, worker, "", "", character_id() ) == 1 );
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-ingredient" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    int step = 0;
    int sequence = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( step, f.kind );
        if( step == 0 || step == 1 ) {
            choose_camp_action( manager, f, sequence, step == 0 ? "camp.select" : "camp.confirm",
                                "request:1:awaiting_approval" );
        } else if( step == 2 ) {
            choose_camp_action( manager, f, sequence, "menu.choose", "Start crafting request" );
        } else if( step == 3 ) {
            REQUIRE( f.kind == "prompt" );
            // Another task removed the chosen ingredient. A plank can also
            // make tinder, but it was never offered or agreed to.
            here.i_clear( shelf );
            here.add_item( shelf, item( itype_pockknife ) );
            here.add_item( shelf, item( itype_2x4 ) );
            choose_camp_action( manager, f, sequence, "prompt.choose", "YES" );
        } else if( f.kind == "prompt" ) {
            REQUIRE( step == 4 );
            CHECK( f.payload.at( "text" ).find( "supplies" ) != std::string::npos );
            choose_camp_action( manager, f, sequence, "prompt.cancel" );
        } else {
            REQUIRE( step <= 5 );
            choose_camp_action( manager, f, sequence, "camp.close" );
        }
        ++step;
    } );
    REQUIRE( camp_board::open( camp, nullptr, false, camp.get_bb_pos() ) );
    manager.set_descriptor_observer( {} );
    CHECK( step == 6 );
    REQUIRE( camp.requests().size() == 1 );
    CHECK( camp.requests().front().status == "blocked" );
    CHECK_FALSE( camp.requests().front().blockers.empty() );
    CHECK_FALSE( worker.has_companion_mission() );
    CHECK( worker.companion_mission_inv.empty() );
    CHECK( here.i_at( shelf ).size() == 2 );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == kcal );

    // A reloaded order with the same ID and recipe may lack the provider
    // recorded in the displayed order. It needs its own review, even though
    // the legacy center default happens to be the same here.
    basecamp legacy;
    legacy.deserialize( json_loader::from_string( saved( camp ) ).get_object() );
    const mission_id provider{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    REQUIRE( legacy.queue_crafting_request( *recipe_tinder, 1, worker, "", "", character_id() ) == 2 );
    REQUIRE( camp.queue_crafting_request( *recipe_tinder, 1, worker, "", "", character_id(),
                                          provider ) == 2 );
    REQUIRE( camp.requests().back().requested_mission );
    const std::string replacement = saved( legacy );
    bool replaced = false;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        REQUIRE( f.kind == "prompt" );
        if( !replaced ) {
            camp.deserialize( json_loader::from_string( replacement ).get_object() );
            REQUIRE( camp.requests().size() == 2 );
            REQUIRE_FALSE( camp.requests().back().requested_mission );
            replaced = true;
            choose_camp_action( manager, f, sequence, "prompt.choose", "YES" );
        } else {
            choose_camp_action( manager, f, sequence, "prompt.cancel" );
        }
    } );
    CHECK_FALSE( camp.approve_crafting_request( 2 ) );
    manager.set_descriptor_observer( {} );
    CHECK( replaced );
    CHECK( camp.requests().back().status == "awaiting_approval" );
    CHECK_FALSE( worker.has_companion_mission() );
    CHECK( here.i_at( shelf ).size() == 2 );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == kcal );
}

TEST_CASE( "camp_board_bulk_results_follow_the_chosen_ids_across_a_queued_order",
           "[.][camp_board_bulk_ui][isolated_process]" )
{
    settlement test;
    set_time_to_day();
    map &here = get_map();
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    npc &other = test.post( point::north );
    other.name = worker.name = "Robin Brook";
    worker.set_skill_level( recipe_tinder->skill_used, 3 );
    const tripoint_bub_ms shelf = test.mid + point::west;
    test.zone( zone_type_CAMP_STORAGE, shelf );
    test.zone( zone_type_CAMP_FOOD, test.mid + point::south_west );
    here.add_item( shelf, item( itype_pockknife ) );
    here.add_item( shelf, item( itype_stick ) );
    const int kcal = get_avatar().get_faction()->food_supply().kcal();
    const auto queue = [&]() {
        return camp.queue_crafting_request( *recipe_tinder, 1, worker, "", "", character_id() );
    };
    for( int i = 1; i <= 8; ++i ) {
        REQUIRE( queue() == i );
    }

    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-bulk" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;

    const std::string label = camp_board::worker_name( worker, camp_board::posted_at( test.pos ) );
    int step = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( step, f.kind );
        const std::vector<std::pair<std::string, std::string>> actions = {
            { "camp.tab", "Stores" }, { "camp.select", "Crafting Requests" },
            { "camp.confirm", "Crafting Requests" },
            { "menu.choose", "Start all ready" }, { "prompt.choose", "NO" },
            { "prompt.choose", "YES" }, { "prompt.cancel", "" },
            { "prompt.cancel", "" }, { "menu.cancel", "" }, { "camp.close", "" }
        };
        REQUIRE( static_cast<size_t>( step ) < actions.size() );
        const auto &expected = actions[step];
        if( step == 4 || step == 5 ) {
            CHECK( f.payload.at( "text" ).find( label ) != std::string::npos );
        }
        if( step == 3 ) {
            // The bulk command only covers the eight orders on this menu.
            REQUIRE( queue() == 9 );
        }
        if( step == 4 ) {
            // Simulate fresh orders arriving while a confirmation owns input.
            // Reallocation must not strand the first note or broaden the batch.
            const size_t capacity = camp.requests().capacity();
            do {
                queue();
            } while( camp.requests().size() <= capacity );
        }
        if( step == 7 ) {
            const std::string &text = f.payload.at( "text" );
            CAPTURE( text );
            CHECK( text.find( "Started 1: #2 " ) != std::string::npos );
            CHECK( text.find( "Blocked 6: #3 " ) != std::string::npos );
            CHECK( text.find( "#8 " ) != std::string::npos );
            CHECK( text.find( "Still pinned 1: #1 " ) != std::string::npos );
            CHECK( text.find( "#9 " ) == std::string::npos );
        }
        const auto choice = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
        [&]( const semantic_action_descriptor & a ) {
            return a.enabled && a.id == expected.first && a.label.find( expected.second ) == 0;
        } );
        REQUIRE( choice != f.valid_actions.end() );
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                           std::to_string( ++step ), choice->id, choice->stable_id, {} } ) );
    } );
    REQUIRE( camp_board::open( camp, nullptr, false, camp.get_bb_pos() ) );
    manager.set_descriptor_observer( {} );
    REQUIRE( step == 10 );
    const auto &orders = camp.requests();
    REQUIRE( orders.size() >= 9 );
    CHECK( orders.front().status == "awaiting_approval" );
    REQUIRE( !orders.front().notes.empty() );
    CHECK( orders.front().notes.back().text.find( "not to spend" ) != std::string::npos );
    CHECK( orders[1].status == "in_progress" );
    CHECK( orders[1].assigned_worker_npc_id == worker.getID() );
    for( size_t i = 2; i < orders.size(); ++i ) {
        CHECK( orders[i].status == ( i < 8 ? "blocked" : "awaiting_approval" ) );
    }
    REQUIRE( worker.has_companion_mission() );
    CHECK_FALSE( other.has_companion_mission() );
    CHECK( worker.companion_mission_inv.size() == 1 );
    CHECK( here.i_at( shelf ).size() == 1 );
    CHECK( here.i_at( shelf ).begin()->typeId() == itype_pockknife );
    CHECK( get_avatar().get_faction()->food_supply().kcal() < kcal );

    // Clearing a group of archived orders must not reach an order that
    // finished only after the player was asked to confirm.
    const mission_id work{ Camp_Crafting, recipe_tinder.str(), {}, base_camps::base_dir };
    const int old_id = camp.add_crafting_request( *recipe_tinder, 1, work, other );
    REQUIRE( camp.cancel_crafting_request( work, other ) );
    const int new_id = camp.add_crafting_request( *recipe_tinder, 1, work, other );
    REQUIRE( new_id > old_id );
    const camp_board::rows stores = camp_board::read( camp ).choices( Camp_Requests, false );
    REQUIRE( stores.size() == 1 );
    int sequence = step;
    step = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( step );
        if( step == 0 ) {
            choose_camp_action( manager, f, sequence, "camp.tab", "6" );
        } else if( step == 1 || step == 2 ) {
            choose_camp_action( manager, f, sequence, step == 1 ? "camp.select" : "camp.confirm",
                                stores.front().key );
        } else if( step == 3 ) {
            choose_camp_action( manager, f, sequence, "menu.choose", "Clear archived" );
        } else if( step == 4 ) {
            REQUIRE( camp.complete_crafting_request( work, other ) );
            choose_camp_action( manager, f, sequence, "prompt.choose", "YES" );
        } else {
            REQUIRE( step < 7 );
            choose_camp_action( manager, f, sequence, step == 5 ? "menu.cancel" : "camp.close" );
        }
        ++step;
    } );
    REQUIRE( camp_board::open( camp, nullptr, false, camp.get_bb_pos() ) );
    manager.set_descriptor_observer( {} );
    CHECK( step == 7 );
    CHECK_FALSE( camp.clear_camp_request( old_id ) );
    CHECK( camp.requests().back().request_id == new_id );
    CHECK( camp.requests().back().status == "completed" );
    CHECK( worker.has_companion_mission() );
}

TEST_CASE( "camp_board_cancelling_a_fruit_choice_preserves_the_order_then_delivers_juice_and_pulp",
           "[.][camp_board_craft_ui][isolated_process]" )
{
    settlement test;
    set_time_to_day();
    map &here = get_map();
    basecamp &camp = test.camp();
    npc &worker = test.post( point::east );
    worker.set_skill_level( skill_cooking, 3 );
    const tripoint_bub_ms shelf = test.mid + point::west;
    const tripoint_bub_ms tank = test.mid + point::north;
    test.zone( zone_type_CAMP_STORAGE, shelf, "Kitchen" );
    test.zone( zone_type_CAMP_STORAGE, tank, "Tank" );
    test.zone( zone_type_CAMP_FOOD, test.mid + point::south_west, "Food" );
    here.furn_set( tank, furn_f_standing_tank );
    for( const itype_id &id : {
             itype_pot, itype_cotton_patchwork, itype_hammer,
             itype_apple, itype_apple, itype_banana, itype_banana
         } ) {
        here.add_item( shelf, item( id, calendar::turn ) );
    }
    const int id = camp.queue_crafting_request( *recipe_juice_fresh, 1, worker, "craft juice",
                   "juice", worker.getID() );
    const int kcal = get_avatar().get_faction()->food_supply().kcal();
    const auto count = [&]( const itype_id & type ) {
        int n = 0;
        for( const camp_board::stock_item &good : camp_board::stock( camp ) ) {
            if( good.type == type ) {
                n += good.amount;
            }
        }
        return n;
    };
    REQUIRE( camp_board::liquid_storage( camp ) == tank );
    REQUIRE( count( itype_banana ) == 2 );
    REQUIRE( count( itype_apple ) == 2 );
    const std::string before = saved( camp );
    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-fruit" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;

    // Cancel an actual, feasible choice. An unavailable recipe has a
    // different outcome. It must not be inferred from this cancellation.
    int step = 0;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
        CAPTURE( step, f.kind );
        const std::vector<std::pair<std::string, std::string>> actions = {
            { "camp.select", "Review #" }, { "camp.confirm", "Review #" },
            { "menu.choose", "Start crafting" }, { "menu.cancel", "" }, { "camp.close", "" },
            { "camp.select", "Review #" }, { "camp.confirm", "Review #" },
            { "menu.choose", "Start crafting" }, { "menu.choose", "banana" },
            { "prompt.choose", "YES" }, { "prompt.cancel", "" }, { "camp.close", "" },
            { "prompt.cancel", "" }
        };
        REQUIRE( static_cast<size_t>( step ) < actions.size() );
        const auto &expected = actions[step];
        const auto choice = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
        [&]( const semantic_action_descriptor & a ) {
            return a.enabled && a.id == expected.first && a.label.find( expected.second ) == 0;
        } );
        REQUIRE( choice != f.valid_actions.end() );
        REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                           std::to_string( ++step ), choice->id, choice->stable_id, {} } ) );
    } );
    REQUIRE( camp_board::open( camp, nullptr, false, camp.get_bb_pos() ) );
    REQUIRE( step == 5 );
    CHECK( saved( camp ) == before );
    CHECK_FALSE( worker.has_companion_mission() );
    CHECK( count( itype_banana ) == 2 );
    CHECK( count( itype_apple ) == 2 );
    CHECK( get_avatar().get_faction()->food_supply().kcal() == kcal );

    REQUIRE( camp_board::open( camp, nullptr, false, camp.get_bb_pos() ) );
    REQUIRE( step == 12 );
    CHECK( count( itype_banana ) == 0 );
    CHECK( count( itype_apple ) == 2 );
    CHECK( here.i_at( tank ).empty() );
    CHECK( count( itype_juice_pulp ) == 0 );
    REQUIRE( worker.has_companion_mission() );
    CHECK( worker.companion_mission_inv.size() == 3 );
    CHECK( get_avatar().get_faction()->food_supply().kcal() < kcal );
    calendar::turn = worker.companion_mission_time_ret;
    CHECK_FALSE( camp.receive_crafting_request( id ) );
    calendar::turn += 1_turns;
    REQUIRE( camp.receive_crafting_request( id ) );
    CHECK( step == 13 );
    REQUIRE( here.i_at( tank ).size() == 1 );
    CHECK( here.i_at( tank ).begin()->typeId() == itype_juice );
    CHECK( here.i_at( tank ).begin()->charges == 1 );
    CHECK( count( itype_juice_pulp ) == 2 );
    CHECK( count( itype_apple ) == 2 );
    CHECK_FALSE( camp.receive_crafting_request( id ) );
    CHECK( camp.requests().front().status == "completed" );
    CHECK( worker.companion_mission_inv.empty() );
    manager.set_descriptor_observer( {} );
}

TEST_CASE( "camp_board_offers_and_travel_preserve_the_other_worker_and_cancelled_route",
           "[.][camp_board_people_ui][isolated_process]" )
{
    settlement test;
    set_time_to_day();
    avatar &you = get_avatar();
    npc &other = test.post( point::north );
    npc &worker = test.post( point::east );
    other.name = worker.name = "Robin Brook";
    REQUIRE( worker.job.set_task_priority( ACT_MULTIPLE_FISH, 4 ) );
    worker.worn.wear_item( worker, item( itype_backpack ), false, false );
    you.worn.wear_item( you, item( itype_backpack ), false, false );
    item locked( itype_pockknife );
    locked.set_flag( flag_NO_UNWIELD );
    you.set_wielded_item( locked );
    const item_location held = you.get_wielded_item();
    const item_location stone = you.i_add( item( itype_rock ) );
    REQUIRE( held );
    REQUIRE( stone );
    const std::string held_id = std::to_string( held->uid().get_value() );
    const std::string stone_id = std::to_string( stone->uid().get_value() );
    const int moves = you.get_moves();
    const time_point now = calendar::turn;
    const int kcal = you.get_faction()->food_supply().kcal();
    const tripoint_abs_omt destination = test.pos + point_rel_omt( 1, 0 );
    const oter_id terrain = overmap_buffer.ter( destination );
    on_out_of_scope restore_terrain( [&]() {
        overmap_buffer.ter_set( destination, terrain );
    } );
    overmap_buffer.ter_set( destination, oter_id( "field" ) );
    get_map().invalidate_map_cache( 0 );
    get_map().build_map_cache( 0, true );

    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    // The isolated renderer has fonts but does not load an overmap tileset.
    restore_on_out_of_scope<bool> overmap_tiles( use_tiles_overmap );
    use_tiles_overmap = false;
    semantic_surface_manager manager( "camp-people" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    const std::string person = "person:" + std::to_string( worker.getID().get_value() );
    int sequence = 0;
    using step = std::pair<std::string, std::string>;
    const auto visit = [&]( const std::vector<step> &actions, bool lose_contact = false ) {
        size_t next = 0;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( f.kind, next, sequence );
            REQUIRE( next < actions.size() );
            const step &expected = actions[next++];
            const std::string &action = expected.first;
            const std::string &value = expected.second;
            CAPTURE( action, value );
            if( f.kind == "basecamp_mission_selector" && next > 2 ) {
                CHECK( f.payload.at( "selected" ) == person );
            }
            const auto choice = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
            [&]( const semantic_action_descriptor & a ) {
                return a.enabled && a.id == action && ( a.stable_id == value || a.label == value );
            } );
            REQUIRE( choice != f.valid_actions.end() );
            if( lose_contact && action == "inventory.select" ) {
                worker.setpos( get_map(), test.mid + point( SEEX * 2 + 1, 0 ) );
            }
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               std::to_string( ++sequence ), action, choice->stable_id, {} } ) );
        } );
        REQUIRE( camp_board::open( test.camp(), nullptr, false, test.camp().get_bb_pos() ) );
        manager.set_descriptor_observer( {} );
        REQUIRE( next == actions.size() );
        CHECK( calendar::turn == now );
        CHECK( you.get_faction()->food_supply().kcal() == kcal );
        CHECK( worker.assigned_camp == test.pos );
        CHECK( worker.job.get_priority_of_job( ACT_MULTIPLE_FISH ) == 4 );
        CHECK( other.mission == NPC_MISSION_CAMP_RESIDENT );
        CHECK_FALSE( other.has_amount( itype_rock, 1 ) );
    };

    // Contact was lost while choosing the item. Neither the absent
    // worker nor the one with the same name can take the rock.
    visit( { { "camp.tab", "2" }, { "camp.select", person }, { "camp.confirm", person },
        { "menu.choose", "Hold this" }, { "inventory.select", stone_id },
        { "prompt.cancel", "" }, { "camp.close", "" }
    }, true );
    REQUIRE( you.has_amount( itype_rock, 1 ) );
    CHECK_FALSE( worker.has_amount( itype_rock, 1 ) );
    CHECK( you.get_moves() == moves );
    worker.setpos( get_map(), test.mid + point::east );

    // Refusal must reopen the real offer picker. Cancel, then transfer one
    // different item to the same worker through Hold this.
    visit( { { "camp.tab", "2" }, { "camp.select", person }, { "camp.give", person },
        { "inventory.select", held_id }, { "prompt.cancel", "" }, { "inventory.cancel", "" },
        { "camp.confirm", person }, { "menu.choose", "Hold this" }, { "inventory.select", stone_id },
        { "prompt.cancel", "" }, { "camp.close", "" }
    } );
    CHECK( you.get_wielded_item() == held );
    CHECK_FALSE( you.has_amount( itype_rock, 1 ) );
    CHECK( worker.has_amount( itype_rock, 1 ) );
    CHECK( you.get_moves() == moves - to_moves<int>( 1_seconds ) );

    visit( { { "camp.tab", "2" }, { "camp.select", person }, { "camp.confirm", person },
        { "menu.choose", "Find a mount" }, { "camp.close", "" }
    } );
    CHECK_FALSE( worker.is_mounted() );
    CHECK_FALSE( worker.has_activity() );

    // Reopen the same worker's menu after riding. Dismount must release
    // both sides of the link, including the rider ID used after reloading.
    worker.set_skill_level( skill_survival, 5 );
    monster &horse = spawn_test_monster( "mon_horse", test.mid + point( 2, 0 ) );
    on_out_of_scope cleanup_horse( [&]() {
        g->remove_zombie( horse );
    } );
    horse.friendly = -1;
    REQUIRE( worker.can_mount( horse ) );
    visit( { { "camp.tab", "2" }, { "camp.select", person }, { "camp.confirm", person },
        { "menu.choose", "Find a mount" }, { "camp.close", "" }
    } );
    REQUIRE( worker.has_activity() );
    worker.activity.do_turn( worker );
    REQUIRE( worker.is_mounted() );
    CHECK( horse.mounted_player == &worker );
    CHECK( horse.mounted_player_id == worker.getID() );
    CHECK_FALSE( other.is_mounted() );
    visit( { { "camp.tab", "2" }, { "camp.select", person }, { "camp.confirm", person },
        { "menu.choose", "Dismount" }, { "camp.close", "" }
    } );
    REQUIRE_FALSE( worker.is_mounted() );
    CHECK( horse.mounted_player == nullptr );
    CHECK_FALSE( horse.mounted_player_id.is_valid() );
    CHECK( worker.pos_abs() != horse.pos_abs() );
    CHECK( worker.assigned_camp == test.pos );
    CHECK( worker.job.get_priority_of_job( ACT_MULTIPLE_FISH ) == 4 );

    // A worker who has arrived may still have the final step of that
    // journey. Neither a cancelled picker nor a declined trip may erase it.
    restore_on_out_of_scope<std::vector<tripoint_abs_omt>> restore_path( you.omt_path );
    you.omt_path = { destination };
    worker.goal = test.pos;
    const std::vector<tripoint_abs_omt> arrival{ test.pos };
    worker.omt_path = arrival;
    visit( { { "camp.tab", "2" }, { "camp.select", person }, { "camp.confirm", person },
        { "menu.choose", "Go to location" }, { "menu.cancel", "" }, { "camp.close", "" }
    } );
    CHECK( worker.goal == test.pos );
    CHECK( worker.omt_path == arrival );
    for( const bool accept : {
             false, true
         } ) {
        visit( { { "camp.tab", "2" }, { "camp.select", person }, { "camp.confirm", person },
            { "menu.choose", "Go to location" }, { "menu.choose", "My destination" },
            { "overmap.close", "" }, { "prompt.choose", accept ? "YES" : "NO" }, { "camp.close", "" }
        } );
        CHECK( g->follower_path_to_show == nullptr );
        CHECK( worker.goal == ( accept ? destination : test.pos ) );
        CHECK( worker.is_travelling() == accept );
        REQUIRE_FALSE( worker.omt_path.empty() );
        if( accept ) {
            CHECK( worker.omt_path.front() == destination );
        } else {
            CHECK( worker.omt_path == arrival );
        }
    }
}

TEST_CASE( "camp_board_personal_orders_and_stop_use_the_selected_posted_worker",
           "[.][camp_board_orders_ui][isolated_process]" )
{
    settlement test;
    set_time_to_day();
    npc &other = test.post( point::north );
    npc &worker = test.post( point::east );
    other.name = worker.name = "Robin Brook";
    REQUIRE( worker.job.set_task_priority( ACT_MULTIPLE_FISH, 7 ) );
    other.assign_activity( multi_fish_activity_actor() );
    worker.worn.wear_item( worker, item( itype_backpack ), false, false );
    const item_location paper = worker.i_add( item( itype_test_textbook_fabrication ) );
    REQUIRE( paper );
    item device( itype_test_ebook_reader );
    item battery( itype_test_battery_disposable );
    battery.ammo_set( battery.ammo_default(), 100 );
    device.put_in( battery, pocket_type::MAGAZINE_WELL );
    device.put_in( item( itype_mag_cooking ), pocket_type::E_FILE_STORAGE );
    device.put_in( item( itype_test_textbook_fabrication ), pocket_type::E_FILE_STORAGE );
    device.set_browsed( true );
    REQUIRE( device.is_estorage_usable( worker ) );
    const item_location reader = worker.i_add( device );
    REQUIRE( reader );
    REQUIRE( reader->efiles().size() == 2 );
    const auto files = reader->efiles();
    const auto ebook = std::find_if( files.begin(), files.end(), []( const item * file ) {
        return file->typeId() == itype_test_textbook_fabrication;
    } );
    REQUIRE( ebook != files.end() );
    const std::string ebook_id = std::to_string( ( *ebook )->uid().get_value() );
    item material( itype_stick, calendar::turn );
    item_components components;
    components.add( material );
    item &craft = get_map().add_item( worker.pos_bub(), item( &*recipe_tinder, 1,
                                      std::move( components ), { item_comp( itype_stick, 1 ) } ) );
    REQUIRE( craft.typeId() == itype_craft );
    REQUIRE( craft.get_making().ident() == recipe_tinder );
    get_map().invalidate_map_cache( 0 );
    get_map().build_map_cache( 0, true );

    software_render_fixture renderer;
    REQUIRE( renderer.available() );
    renderer_recovery_test_support::setup_software_ui();
    semantic_surface_manager manager( "camp-orders" );
    semantic_surface_manager_session session( manager );
    restore_on_out_of_scope<bool> mode( test_mode );
    test_mode = false;
    const time_point now = calendar::turn;
    const int food = get_avatar().get_faction()->food_supply().kcal();
    const std::string person = "person:" + std::to_string( worker.getID().get_value() );
    const std::vector<std::pair<std::string, std::string>> orders = {
        { "Sort loot", "ACT_MOVE_LOOT" }, { "Construct blueprints", "ACT_MULTIPLE_CONSTRUCTION" },
        { "Mine", "ACT_MULTIPLE_MINE" }, { "Mop", "ACT_MULTIPLE_MOP" },
        { "Read carried books", "ACT_MULTIPLE_READ" }, { "Study in a zone", "ACT_MULTIPLE_STUDY" },
        { "Strip vehicles", "ACT_VEHICLE_DECONSTRUCTION" }, { "Repair vehicles", "ACT_VEHICLE_REPAIR" },
        { "Chop planks", "ACT_MULTIPLE_CHOP_PLANKS" }, { "Cut trees", "ACT_MULTIPLE_CHOP_TREES" },
        { "Butcher", "ACT_MULTIPLE_BUTCHER" }, { "Dissect", "ACT_MULTIPLE_DISSECT" },
        { "Fish", "ACT_MULTIPLE_FISH" }, { "Farm", "ACT_MULTIPLE_FARM" },
        { "Disassemble", "ACT_MULTIPLE_DIS" }, { "Read a book", "ACT_READ" },
        { "Read an e-book", "ACT_READ" }, { "Craft", "ACT_MULTIPLE_CRAFT" }
    };
    int sequence = 0;
    for( const auto &order : orders ) {
        CAPTURE( order.first );
        std::vector<std::string> choices = { "One-time order", order.first };
        if( order.first == "Craft" ) {
            choices.insert( choices.end(), { "Work on craft", "Select all", "Start crafting" } );
        }
        choices.emplace_back( "Stop current activity" );
        size_t next = 0;
        int visits = 0;
        int pickers = 0;
        manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & f ) {
            CAPTURE( f.kind, next, visits );
            std::string action;
            std::optional<std::string> target;
            if( f.kind == "basecamp_mission_selector" ) {
                switch( visits++ ) {
                    case 0:
                        action = "camp.tab";
                        target = "2";
                        break;
                    case 1:
                        action = "camp.select";
                        target = person;
                        break;
                    case 2:
                    case 3:
                        REQUIRE( f.payload.at( "selected" ) == person );
                        if( visits == 4 ) {
                            REQUIRE( worker.activity.id().str() == order.second );
                            if( order.second == "ACT_READ" ) {
                                REQUIRE( reader->efiles().size() == 2 );
                            }
                            CHECK( other.activity.id() == ACT_MULTIPLE_FISH );
                            CHECK_FALSE( worker.has_companion_mission() );
                        }
                        action = "camp.confirm";
                        target = person;
                        break;
                    default:
                        REQUIRE( f.payload.at( "selected" ) == person );
                        action = "camp.close";
                        break;
                }
            } else if( f.kind == "inventory" ) {
                ++pickers;
                REQUIRE( pickers <= 2 );
                action = "inventory.select";
                if( order.first == "Read a book" ) {
                    target = std::to_string( paper->uid().get_value() );
                } else {
                    REQUIRE( order.first == "Read an e-book" );
                    target = pickers == 1 ? std::to_string( reader->uid().get_value() ) : ebook_id;
                }
            } else {
                if( f.kind == "prompt" ) {
                    INFO( f.payload.at( "text" ) );
                    FAIL( "Unexpected prompt during order" );
                }
                REQUIRE( f.kind == "menu" );
                REQUIRE( next < choices.size() );
                action = "menu.choose";
                const auto pick = std::find_if( f.valid_actions.begin(), f.valid_actions.end(),
                [&]( const semantic_action_descriptor & a ) {
                    return a.id == action && a.enabled && a.label == choices[next];
                } );
                CAPTURE( choices[next] );
                REQUIRE( pick != f.valid_actions.end() );
                target = pick->stable_id;
                ++next;
            }
            REQUIRE( manager.submit_request( { f.run_id, f.surface_id, f.frame_id,
                                               std::to_string( ++sequence ), action, target, {} } ) );
        } );
        REQUIRE( camp_board::open( test.camp(), nullptr, false, test.camp().get_bb_pos() ) );
        REQUIRE( visits == 5 );
        CHECK( next == choices.size() );
        CHECK( pickers == ( order.first == "Read a book" ? 1 : order.first == "Read an e-book" ? 2 : 0 ) );
        CHECK( worker.activity.is_null() );
        CHECK( worker.backlog.empty() );
        CHECK( worker.assigned_camp == test.pos );
        CHECK( worker.job.get_priority_of_job( ACT_MULTIPLE_FISH ) == 7 );
        CHECK( other.activity.id() == ACT_MULTIPLE_FISH );
        CHECK( calendar::turn == now );
        CHECK( get_avatar().get_faction()->food_supply().kcal() == food );
    }
    CHECK( craft.get_var( "crafter", "" ) == worker.name );
    CHECK( test.camp().requests().empty() );
}
#endif
